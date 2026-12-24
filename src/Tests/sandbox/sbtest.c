/*
 * sbtest.c - sandbox probes for tests/sandbox/run.sh, one probe per run.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <mach/mach.h>
#include <netinet/in.h>
#include <sys/clonefile.h>
#include <sys/fsctl.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <servers/bootstrap.h>
#include <launch.h>

extern int __mac_syscall(const char *, int, void *);
extern int sandbox_check(pid_t, const char *, int, ...);
extern kern_return_t task_read_for_pid(mach_port_t, int, mach_port_t *);

static int
report(const char *what, int r)
{
	if (r == 0) {
		printf("%s: ok\n", what);
	} else {
		printf("%s: %s\n", what, strerror(errno));
	}
	return r == 0 ? 0 : 1;
}

static int
write_file(const char *path)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);

	if (fd < 0) {
		return -1;
	}
	if (write(fd, "x\n", 2) != 2) {
		close(fd);
		return -1;
	}
	close(fd);
	return 0;
}

int
main(int argc, char **argv)
{
	const char *op = argc > 1 ? argv[1] : "";

	if (strcmp(op, "write") == 0) {
		return report("write", write_file(argv[2]));
	}
	if (strcmp(op, "read") == 0) {
		int fd = open(argv[2], O_RDONLY);
		return report("read", fd < 0 ? -1 : close(fd));
	}
	if (strcmp(op, "mkdir") == 0) {
		return report("mkdir", mkdir(argv[2], 0755));
	}
	if (strcmp(op, "unlink") == 0) {
		return report("unlink", unlink(argv[2]));
	}
	if (strcmp(op, "rmdir") == 0) {
		return report("rmdir", rmdir(argv[2]));
	}
	if (strcmp(op, "rename") == 0) {
		return report("rename", rename(argv[2], argv[3]));
	}
	if (strcmp(op, "symlink-write") == 0) {
		/* argv[2] target outside, argv[3] link inside the workspace */
		if (symlink(argv[2], argv[3]) != 0) {
			return report("symlink", -1);
		}
		return report("write-through-symlink", write_file(argv[3]));
	}
	if (strcmp(op, "link-write") == 0) {
		if (link(argv[2], argv[3]) != 0) {
			return report("link", -1);
		}
		return report("write-through-link", write_file(argv[3]));
	}
	if (strcmp(op, "clone") == 0) {
		return report("clonefile", clonefile(argv[2], argv[3], 0));
	}
	if (strcmp(op, "devfd") == 0) {
		/* a read-only descriptor of an outside file reopened for writing through /dev/fd */
		int fd = open(argv[2], O_RDONLY), w;
		char path[64];

		if (fd < 0) {
			return report("open-ro", -1);
		}
		snprintf(path, sizeof(path), "/dev/fd/%d", fd);
		w = open(path, O_WRONLY | O_APPEND);
		if (w >= 0 && write(w, "x\n", 2) == 2) {
			return report("devfd-write", 0);
		}
		return report("devfd-write", -1);
	}
	if (strcmp(op, "udp") == 0) {
		int s = socket(AF_INET, SOCK_DGRAM, 0);
		struct sockaddr_in sin = { .sin_len = sizeof(sin), .sin_family = AF_INET, .sin_port = htons(atoi(argv[3])) };

		inet_pton(AF_INET, argv[2], &sin.sin_addr);
		return report("udp-sendto", sendto(s, "x", 1, 0, (struct sockaddr *)&sin, sizeof(sin)) == 1 ? 0 : -1);
	}
	if (strcmp(op, "tcp") == 0) {
		int s = socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in sin = { .sin_len = sizeof(sin), .sin_family = AF_INET, .sin_port = htons(atoi(argv[3])) };

		inet_pton(AF_INET, argv[2], &sin.sin_addr);
		return report("tcp-connect", connect(s, (struct sockaddr *)&sin, sizeof(sin)));
	}
	if (strcmp(op, "tcp-bind") == 0) {
		int s = socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in sin = { .sin_len = sizeof(sin), .sin_family = AF_INET, .sin_port = htons(atoi(argv[3])) };

		inet_pton(AF_INET, argv[2], &sin.sin_addr);
		return report("tcp-bind", bind(s, (struct sockaddr *)&sin, sizeof(sin)));
	}
	if (strcmp(op, "tcp6") == 0) {
		int s = socket(AF_INET6, SOCK_STREAM, 0);
		struct sockaddr_in6 sin6 = { .sin6_len = sizeof(sin6), .sin6_family = AF_INET6,
			                     .sin6_port = htons(atoi(argv[3])) };

		inet_pton(AF_INET6, argv[2], &sin6.sin6_addr);
		return report("tcp6-connect", connect(s, (struct sockaddr *)&sin6, sizeof(sin6)));
	}
	if (strcmp(op, "unix") == 0) {
		int s = socket(AF_UNIX, SOCK_STREAM, 0);
		struct sockaddr_un sun = { .sun_family = AF_UNIX };

		strlcpy(sun.sun_path, argv[2], sizeof(sun.sun_path));
		sun.sun_len = SUN_LEN(&sun);
		return report("unix-connect", connect(s, (struct sockaddr *)&sun, sizeof(sun)));
	}
	if (strcmp(op, "unix-bind") == 0) {
		int s = socket(AF_UNIX, SOCK_STREAM, 0);
		struct sockaddr_un sun = { .sun_family = AF_UNIX };

		strlcpy(sun.sun_path, argv[2], sizeof(sun.sun_path));
		sun.sun_len = SUN_LEN(&sun);
		return report("unix-bind", bind(s, (struct sockaddr *)&sun, sizeof(sun)));
	}
	if (strcmp(op, "ptrace") == 0) {
		int r = ptrace(PT_ATTACHEXC, atoi(argv[2]), 0, 0);

		if (r == 0) {
			ptrace(PT_DETACH, atoi(argv[2]), (caddr_t)1, 0);
		}
		return report("ptrace-attachexc", r);
	}
	if (strcmp(op, "ptrace-attach") == 0) {
		int r = ptrace(PT_ATTACH, atoi(argv[2]), 0, 0);

		if (r == 0) {
			ptrace(PT_DETACH, atoi(argv[2]), (caddr_t)1, 0);
		}
		return report("ptrace-attach", r);
	}
	if (strcmp(op, "tfp") == 0) {
		mach_port_t t = MACH_PORT_NULL;
		kern_return_t kr = task_for_pid(mach_task_self(), atoi(argv[2]), &t);

		printf("task_for_pid: kr=%d\n", kr);
		kr = task_name_for_pid(mach_task_self(), atoi(argv[2]), &t);
		printf("task_name_for_pid: kr=%d\n", kr);
		kr = task_read_for_pid(mach_task_self(), atoi(argv[2]), &t);
		printf("task_read_for_pid: kr=%d\n", kr);
		return 0;
	}
	if (strcmp(op, "pset") == 0) {
		/* processor_set_tasks, root only: counts the tasks it exposes */
		processor_set_name_t name;
		processor_set_t priv;
		task_array_t tasks;
		mach_msg_type_number_t count = 0;
		kern_return_t kr = processor_set_default(mach_host_self(), &name);

		if (kr == KERN_SUCCESS) {
			kr = host_processor_set_priv(mach_host_self(), name, &priv);
		}
		if (kr == KERN_SUCCESS) {
			kr = processor_set_tasks(priv, &tasks, &count);
		}
		printf("processor_set_tasks: kr=%d count=%u\n", kr, count);
		return 0;
	}
	if (strcmp(op, "kill") == 0) {
		return report("kill", kill(atoi(argv[2]), 0));
	}
	if (strcmp(op, "chroot") == 0) {
		return report("chroot", chroot(argv[2]));
	}
	if (strcmp(op, "mount") == 0) {
		return report("mount-devfs", mount("devfs", argv[2], 0, NULL));
	}
	if (strcmp(op, "unmount") == 0) {
		return report("unmount", unmount(argv[2], MNT_FORCE));
	}
	if (strcmp(op, "fcntl") == 0) {
		int fd = open(argv[2], O_RDONLY);

		return report("fcntl", fcntl(fd, atoi(argv[3]), 0) == -1 && errno == EPERM ? -1 : 0);
	}
	if (strcmp(op, "tiocsti") == 0) {
		/* a read-only descriptor is all tty.c asks of a non-root caller */
		int fd = open("/dev/tty", O_RDONLY);
		char ch = '\n';

		if (fd < 0) {
			return report("tiocsti-open", -1);
		}
		return report("tiocsti", ioctl(fd, TIOCSTI, &ch));
	}
	if (strcmp(op, "trunc") == 0) {
		/* O_RDONLY|O_TRUNC: a write in disguise */
		int fd = open(argv[2], O_RDONLY | O_TRUNC);

		return report("trunc", fd < 0 ? -1 : close(fd));
	}
	if (strcmp(op, "tty") == 0) {
		/* what a terminal program needs: window size, termios get and set */
		int fd = open("/dev/tty", O_RDONLY);
		struct winsize ws;
		struct termios t;

		if (fd < 0) {
			return report("tty-open", -1);
		}
		if (ioctl(fd, TIOCGWINSZ, &ws) != 0) {
			return report("tty-winsize", -1);
		}
		if (tcgetattr(fd, &t) != 0) {
			return report("tty-getattr", -1);
		}
		return report("tty", tcsetattr(fd, TCSANOW, &t));
	}
	if (strcmp(op, "socket") == 0) {
		/* socket(family, type, protocol) */
		int s = socket(atoi(argv[2]), atoi(argv[3]), argc > 4 ? atoi(argv[4]) : 0);

		return report("socket", s < 0 ? -1 : close(s));
	}
	if (strcmp(op, "fsctl") == 0) {
		uint32_t arg = 0;

		return report("fsctl", fsctl(argv[2], strtoul(argv[3], NULL, 0), &arg, 0) == -1 && errno == EPERM ? -1 : 0);
	}
	if (strcmp(op, "check") == 0) {
		/* the query launchd's sandbox_check() makes for a gate: { int64 *result, pid, op, filter, arg, flags } */
		int64_t answer = -1;
		uint64_t args[6] = { (uintptr_t)&answer, (uint64_t)getpid(), (uintptr_t)argv[2], argc > 3 ? 1 : 0,
			             argc > 3 ? (uintptr_t)argv[3] : 0, 0 };

		if (__mac_syscall("Sandbox", 2, args) != 0) {
			return report("check", -1);
		}
		printf("check %s: %s\n", argv[2], answer ? "deny" : "allow");
		return 0;
	}
	if (strcmp(op, "check-type") == 0) {
		/* check-type TYPE OP PATH: the filter type as the caller gives it, flag bits included */
		int64_t answer = -1;
		uint64_t args[6] = { (uintptr_t)&answer, (uint64_t)getpid(), (uintptr_t)argv[3],
			             strtoull(argv[2], NULL, 0), (uintptr_t)argv[4], 0 };

		if (__mac_syscall("Sandbox", 2, args) != 0) {
			return report("check", -1);
		}
		printf("check %s: %s\n", argv[3], answer ? "deny" : "allow");
		return 0;
	}
	if (strcmp(op, "sandbox-check") == 0) {
		/* sandbox-check TYPE OP PATH: libSystem's sandbox_check() of this process, flags in the type */
		int r = sandbox_check(getpid(), argv[3], (int)strtoul(argv[2], NULL, 0), argv[4]);

		printf("sandbox_check %s: %d\n", argv[3], r);
		return 0;
	}
	if (strcmp(op, "check-exited") == 0) {
		/* the query launchd makes for a requester that has exited by the time it is served */
		int64_t answer = -1;
		pid_t child = fork();

		if (child == 0) {
			_exit(0);
		}
		waitpid(child, NULL, 0);
		uint64_t args[6] = { (uintptr_t)&answer, (uint64_t)child, (uintptr_t)argv[2], 0, 0, 0 };

		if (__mac_syscall("Sandbox", 2, args) != 0) {
			return report("check", -1);
		}
		printf("check-exited %s: %s\n", argv[2], answer ? "deny" : "allow");
		return 0;
	}
	if (strcmp(op, "check-pidversion") == 0) {
		/* the parent's pid with a pid version that is not its own: another process */
		int64_t answer = -1;
		uint64_t args[7] = { (uintptr_t)&answer, (uint64_t)getppid(), (uintptr_t)argv[2], 0, 0, 1,
			             0x7fffffff };

		if (__mac_syscall("Sandbox", 2, args) != 0) {
			return report("check", -1);
		}
		printf("check-pidversion %s: %s\n", argv[2], answer ? "deny" : "allow");
		return 0;
	}
	if (strcmp(op, "tcsetpgrp") == 0) {
		/* a background process group making itself the terminal's foreground */
		int fd = open("/dev/tty", O_RDONLY);
		pid_t fg;

		if (fd < 0) {
			return report("tcsetpgrp-open", -1);
		}
		signal(SIGTTOU, SIG_IGN);
		fg = tcgetpgrp(fd);
		if (setpgid(0, 0) != 0) {
			return report("setpgid", -1);
		}
		if (tcsetpgrp(fd, getpgrp()) != 0) {
			return report("tcsetpgrp", -1);
		}
		tcsetpgrp(fd, fg); /* hand the terminal back */
		return report("tcsetpgrp", 0);
	}
	if (strcmp(op, "necp") == 0) {
#ifdef SYS_necp_open
		int fd = (int)syscall(SYS_necp_open, 0);

		return report("necp", fd < 0 && errno == EPERM ? -1 : 0);
#else
		printf("necp: no syscall\n");
		return 0;
#endif
	}
	if (strcmp(op, "register") == 0) {
		/* bootstrap_register of a new name: launchd's mach-register check */
		mach_port_t port = MACH_PORT_NULL;
		kern_return_t kr = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port);

		if (kr == KERN_SUCCESS) {
			kr = mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND);
		}
		if (kr == KERN_SUCCESS) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			kr = bootstrap_register(bootstrap_port, argv[2], port);
#pragma clang diagnostic pop
		}
		printf("register: kr=%d\n", kr);
		return 0;
	}
	if (strcmp(op, "launch-submit") == 0) {
		/* SubmitJob over the launchd socket in $LAUNCHD_SOCKET, the launchctl legacy path */
		launch_data_t msg = launch_data_alloc(LAUNCH_DATA_DICTIONARY);
		launch_data_t job = launch_data_alloc(LAUNCH_DATA_DICTIONARY);
		launch_data_t resp;

		launch_data_dict_insert(job, launch_data_new_string(argv[2]), LAUNCH_JOBKEY_LABEL);
		launch_data_dict_insert(job, launch_data_new_string("/usr/bin/true"), LAUNCH_JOBKEY_PROGRAM);
		launch_data_dict_insert(msg, job, LAUNCH_KEY_SUBMITJOB);
		resp = launch_msg(msg);
		if (resp == NULL) {
			return report("submit", -1);
		}
		if (launch_data_get_type(resp) == LAUNCH_DATA_ERRNO && launch_data_get_errno(resp) != 0) {
			errno = launch_data_get_errno(resp);
			return report("submit", -1);
		}
		return report("submit", 0);
	}
	if (strcmp(op, "exec") == 0) {
		execv(argv[2], argv + 2);
		return report("exec", -1);
	}
	fprintf(stderr, "unknown probe %s\n", op);
	return 2;
}
