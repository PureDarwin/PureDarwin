// gui_session.c - starts a user's gui domain and runs the login session in it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Usage: gui-session [-u uid] program [args...]
// Does what loginwindow does on macOS once a user is in: makes gui/<uid>,
// loads its LaunchAgents, and execs the session program inside it, so every
// app the session starts can reach the agents' Mach services.
// It stays as the session's parent: the Aqua session lives as long as the task
// that made it, and exec gives a process a new task port.

#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mach/mach.h>

#include "bootstrap.h"
#include "bootstrap_priv.h"
#include "vproc.h"
#include "vproc_priv.h"

extern char **environ;
extern kern_return_t _vprocmgr_getsocket(name_t sockpath);

static pid_t session_pid;

// launchd stops the session through us
static void
gui_session_forward(int sig)
{
	if (session_pid > 0) {
		kill(session_pid, sig);
		// a program that keeps running through an interrupt, as an app that hides its window on close does, is killed
		alarm(3);
	}
}

static void
gui_session_kill(int sig)
{
	(void)sig;
	if (session_pid > 0) {
		kill(session_pid, SIGKILL);
	}
}

static int
gui_session_enter(uid_t uid)
{
	mach_port_t root = MACH_PORT_NULL, bp = MACH_PORT_NULL;
	kern_return_t kr = bootstrap_get_root(bootstrap_port, &root);
	if (kr != BOOTSTRAP_SUCCESS) {
		fprintf(stderr, "gui-session: bootstrap_get_root: 0x%x\n", kr);
		return -1;
	}
	kr = bootstrap_look_up_per_user(root, NULL, uid, &bp);
	if (kr != BOOTSTRAP_SUCCESS) {
		fprintf(stderr, "gui-session: no launchd for uid %u: 0x%x\n", uid, kr);
		return -1;
	}
	bootstrap_port = bp;
	(void)task_set_bootstrap_port(mach_task_self(), bp);
	if (_vprocmgr_switch_to_session(VPROCMGR_SESSION_AQUA, 0) != NULL) {
		fprintf(stderr, "gui-session: could not make the Aqua session for uid %u\n", uid);
		return -1;
	}
	// launch_msg from the session goes to the user's launchd, not to PID 1's socket we inherited
	name_t sock;
	sock[0] = '\0';
	if (_vprocmgr_getsocket(sock) == BOOTSTRAP_SUCCESS && sock[0] != '\0') {
		setenv("LAUNCHD_SOCKET", sock, 1);
	} else {
		unsetenv("LAUNCHD_SOCKET");
	}
	return 0;
}

// launchctl bootstrap gui/<uid>, the LaunchAgents of the session
static void
gui_session_load_agents(uid_t uid)
{
	char target[32];
	snprintf(target, sizeof(target), "gui/%u", uid);
	char *argv[] = { "/bin/launchctl", "bootstrap", target, NULL };
	pid_t pid;
	int status;
	if (posix_spawn(&pid, argv[0], NULL, NULL, argv, environ) != 0) {
		fprintf(stderr, "gui-session: launchctl: %s\n", strerror(errno));
		return;
	}
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
	}
}

static int
gui_session_become(uid_t uid)
{
	struct passwd *pw = getpwuid(uid);
	if (pw == NULL) {
		fprintf(stderr, "gui-session: no user %u\n", uid);
		return -1;
	}
	// already that user, as under pdlinux where the guest id is the host user mapped: only the environment differs
	if (uid != getuid() && (initgroups(pw->pw_name, (int)pw->pw_gid) < 0 || setgid(pw->pw_gid) < 0 || setuid(uid) < 0)) {
		fprintf(stderr, "gui-session: becoming %s: %s\n", pw->pw_name, strerror(errno));
		return -1;
	}
	setenv("HOME", pw->pw_dir, 1);
	setenv("USER", pw->pw_name, 1);
	setenv("LOGNAME", pw->pw_name, 1);
	return 0;
}

int
main(int argc, char *argv[])
{
	uid_t uid = getuid();
	int ch;
	while ((ch = getopt(argc, argv, "u:")) != -1) {
		if (ch == 'u') {
			uid = (uid_t)strtoul(optarg, NULL, 10);
		} else {
			fprintf(stderr, "usage: gui-session [-u uid] program [args...]\n");
			return 64;
		}
	}
	argv += optind;
	if (argv[0] == NULL) {
		fprintf(stderr, "usage: gui-session [-u uid] program [args...]\n");
		return 64;
	}

	// a session without its domain still beats no desktop
	if (gui_session_enter(uid) == 0) {
		gui_session_load_agents(uid);
	}
	session_pid = fork();
	if (session_pid < 0) {
		fprintf(stderr, "gui-session: fork: %s\n", strerror(errno));
		return 1;
	}
	if (session_pid == 0) {
		if (gui_session_become(uid) < 0) {
			_exit(1);
		}
		execv(argv[0], argv);
		fprintf(stderr, "gui-session: exec %s: %s\n", argv[0], strerror(errno));
		_exit(127);
	}

	signal(SIGTERM, gui_session_forward);
	signal(SIGHUP, gui_session_forward);
	signal(SIGINT, gui_session_forward);
	signal(SIGALRM, gui_session_kill);
	int status;
	while (waitpid(session_pid, &status, 0) < 0) {
		if (errno != EINTR) {
			return 1;
		}
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
