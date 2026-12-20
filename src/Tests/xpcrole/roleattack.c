// roleattack.c - talks to launchd's root-service request directly, for the xpcrole attack tests
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// roleattack <path to .xpc> [claimed pid]   asks launchd for a root instance of that bundle, adding a "pid" key
//                                           that claims to be another process; prints launchd's answer, and
//                                           when it got a port, what the service answers over it
// roleattack -L <mach name>                 tries a plain bootstrap lookup of a root instance's name
// roleattack -hold <path to .xpc> <seconds>  asks launchd for a root instance, then stays alive that long
// roleattack -two <xpc> <xpc> <seconds>   asks for two root services from one process, then stays alive
// roleattack -evilui                       hostile dialog client: fake display and bootstrap port, then asks
// roleattack -taskfor <pid>                tries task_for_pid on a pid (the dialog's) as the caller's uid
// roleattack -create                       makes one authorization, to see pdauthd still answers
// roleattack -trickle <seconds>            connects to pdauthd and sends one byte every 3 s for that long
// roleattack -rawpass <user> <password>    sends a name and password to pdauthd itself, as a client would
//                                           have to if it held them
// roleattack -check <form file>            as any user: makes an authorization from the saved external form
//                                           and asks pdauthd for org.puredarwin.roletest.write with it
// roleattack -as <user> <program> [args]    run by root: drops to that user (initgroups, setgid, setuid) and execs,
//                                           so a test script can act as each user without a setuid program

#include <Security/Authorization.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <grp.h>
#include <signal.h>
#include <pwd.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xpc/xpc.h>

typedef struct _xpc_pipe_s *xpc_pipe_t;
xpc_pipe_t xpc_pipe_create_from_port(mach_port_t port, uint64_t flags);
int xpc_pipe_routine(xpc_pipe_t pipe, xpc_object_t request, xpc_object_t *reply);
mach_port_t xpc_dictionary_copy_mach_send(xpc_object_t, const char *);
xpc_connection_t xpc_connection_create_from_endpoint(xpc_endpoint_t);

// asks launchd for a root instance of the bundle at path, with a "pid" key claiming to be someone else if given
static void
ask(const char *path, const char *claimed)
{
	mach_port_mod_refs(mach_task_self(), bootstrap_port, MACH_PORT_RIGHT_SEND, 1);
	xpc_pipe_t pipe = xpc_pipe_create_from_port(bootstrap_port, 0);
	xpc_object_t req = xpc_dictionary_create(NULL, NULL, 0), reply = NULL;
	xpc_dictionary_set_uint64(req, "process-routine-operation", 0x50440001);
	xpc_dictionary_set_string(req, "path", path);
	if (claimed)
		xpc_dictionary_set_int64(req, "pid", atoi(claimed));
	int err = xpc_pipe_routine(pipe, req, &reply);
	if (err != 0 || reply == NULL) {
		printf("launchd: pipe error %d\n", err);
	} else {
		printf("launchd: error %llu name %s\n", xpc_dictionary_get_uint64(reply, "error"),
		    xpc_dictionary_get_string(reply, "name") ? xpc_dictionary_get_string(reply, "name") : "-");
	}
	fflush(stdout);
}

static int accepts;

// a fake display: a socket a hostile client points the dialog at, counting the connections it gets
static void
fake_display(const char *dir)
{
	struct sockaddr_un sun = { .sun_family = AF_UNIX };
	mkdir(dir, 0700);
	snprintf(sun.sun_path, sizeof(sun.sun_path), "%s/wayland-0", dir);
	unlink(sun.sun_path);
	int s = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s < 0 || bind(s, (struct sockaddr *)&sun, sizeof(sun)) != 0 || listen(s, 8) != 0) {
		perror("fake display");
		return;
	}
	fcntl(s, F_SETFL, O_NONBLOCK);
	dispatch_source_t src = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)s, 0,
	    dispatch_get_global_queue(0, 0));
	dispatch_source_set_event_handler(src, ^{
		int c = accept(s, NULL, NULL);
		if (c >= 0) {
			__sync_fetch_and_add(&accepts, 1);
			close(c);
		}
	});
	dispatch_resume(src);
}

int main(int argc, char *argv[])
{
	if (argc >= 4 && strcmp(argv[1], "-as") == 0) {
		struct passwd *pw = getpwnam(argv[2]);
		if (pw == NULL || initgroups(pw->pw_name, (int)pw->pw_gid) != 0 || setgid(pw->pw_gid) != 0 ||
		    setuid(pw->pw_uid) != 0 || getuid() != pw->pw_uid || geteuid() != pw->pw_uid) {
			perror("roleattack -as");
			return 1;
		}
		setenv("HOME", pw->pw_dir, 1);
		setenv("USER", pw->pw_name, 1);
		execv(argv[3], argv + 3);
		perror("execv");
		return 1;
	}
	if (argc == 3 && strcmp(argv[1], "-trickle") == 0) {
		struct sockaddr_un sun = { .sun_family = AF_UNIX };
		int fd = socket(AF_UNIX, SOCK_STREAM, 0);
		strlcpy(sun.sun_path, "/var/run/pdauthd.sock", sizeof(sun.sun_path));
		if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0) {
			perror("connect");
			return 1;
		}
		signal(SIGPIPE, SIG_IGN);
		time_t end = time(NULL) + atoi(argv[2]);
		int sent = 0;
		while (time(NULL) < end && write(fd, "\x01", 1) == 1) {
			sent++;
			sleep(3);
		}
		printf("trickle: sent %d bytes before pdauthd hung up or time ran out\n", sent);
		return 0;
	}
	if (argc == 4 && strcmp(argv[1], "-rawpass") == 0) {
		// speaks pdauthd's protocol directly: create, then authorize with a name and password of our own
		const char *create[2] = { "op", "create" };
		unsigned char handle[32];
		int got = 0;
		for (int round = 0; round < 2; round++) {
			struct sockaddr_un sun = { .sun_family = AF_UNIX };
			int fd = socket(AF_UNIX, SOCK_STREAM, 0);
			strlcpy(sun.sun_path, "/var/run/pdauthd.sock", sizeof(sun.sun_path));
			if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0)
				return 1;
			const char *k[5] = { "op", "handle", "right", "user", "password" };
			const void *v[5] = { round ? "authorize" : create[1], handle, "org.puredarwin.roletest.write", argv[2], argv[3] };
			uint32_t l[5] = { round ? 9 : 6, 32, 29, (uint32_t)strlen(argv[2]), (uint32_t)strlen(argv[3]) };
			uint32_t n = round ? 5 : 1;
			write(fd, &n, 4);
			for (uint32_t i = 0; i < n; i++) {
				uint32_t kl = (uint32_t)strlen(k[i]);
				write(fd, &kl, 4); write(fd, k[i], kl); write(fd, &l[i], 4); write(fd, v[i], l[i]);
			}
			uint32_t items;
			if (read(fd, &items, 4) != 4)
				return 1;
			for (uint32_t i = 0; i < items && i < 4; i++) {
				char key[32] = "", val[256] = "";
				uint32_t kl, vl;
				read(fd, &kl, 4); if (kl >= sizeof(key)) return 1; read(fd, key, kl);
				read(fd, &vl, 4); if (vl >= sizeof(val)) return 1; read(fd, val, vl);
				if (strcmp(key, "handle") == 0 && vl == 32) { memcpy(handle, val, 32); got = 1; }
				if (round && (strcmp(key, "status") == 0 || strcmp(key, "message") == 0))
					printf("pdauthd %s: %s\n", key, val);
			}
			close(fd);
			if (!got)
				return 1;
		}
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "-check") == 0) {
		AuthorizationExternalForm form;
		AuthorizationRef ref = NULL;
		AuthorizationItem item = { "org.puredarwin.roletest.write", 0, NULL, 0 };
		AuthorizationRights rights = { 1, &item };
		int fd = open(argv[2], O_RDONLY);
		if (fd < 0 || read(fd, &form, sizeof(form)) != sizeof(form))
			return 1;
		OSStatus status = AuthorizationCreateFromExternalForm(&form, &ref);
		if (status == 0)
			status = AuthorizationCopyRights(ref, &rights, NULL, 0, NULL);
		printf("check of the saved form as uid %d: %d\n", getuid(), (int)status);
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "-evilui") == 0) {
		/* a hostile client during the dialog: it points every display variable at a socket of its own, puts a
		 * port of its own in as its bootstrap port, then asks for a right with interaction. The dialog must come
		 * up on the real session anyway, as pdauthd's own user, and nothing may reach the fake display or port. */
		fake_display("/tmp/evil");
		setenv("XDG_RUNTIME_DIR", "/tmp/evil", 1);
		setenv("WAYLAND_DISPLAY", "wayland-0", 1);
		setenv("DISPLAY", ":99", 1);
		setenv("XAUTHORITY", "/tmp/evil/xauth", 1);
		mach_port_t fake = MACH_PORT_NULL;
		mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &fake);
		mach_port_insert_right(mach_task_self(), fake, fake, MACH_MSG_TYPE_MAKE_SEND);
		task_set_special_port(mach_task_self(), TASK_BOOTSTRAP_PORT, fake);
		AuthorizationRef ref = NULL;
		AuthorizationItem item = { "org.puredarwin.roletest.write", 0, NULL, 0 };
		AuthorizationRights rights = { 1, &item };
		OSStatus st = AuthorizationCreate(NULL, NULL, 0, &ref);
		if (st == 0)
			st = AuthorizationCopyRights(ref, &rights, NULL, kAuthorizationFlagExtendRights |
			    kAuthorizationFlagInteractionAllowed | kAuthorizationFlagPreAuthorize, NULL);
		int msgs = 0;
		for (;;) {
			struct { mach_msg_header_t h; char body[4096]; } m;
			if (mach_msg(&m.h, MACH_RCV_MSG | MACH_RCV_TIMEOUT | MACH_RCV_LARGE, 0, sizeof(m), fake, 0,
			    MACH_PORT_NULL) != MACH_MSG_SUCCESS)
				break;
			msgs++;
		}
		printf("evilui: authorization status %d, fake display connections %d, fake bootstrap messages %d\n",
		    (int)st, accepts, msgs);
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "-taskfor") == 0) {
		mach_port_t t = MACH_PORT_NULL;
		kern_return_t kr = task_for_pid(mach_task_self(), atoi(argv[2]), &t);
		printf("task_for_pid(%s) as uid %d: kr %d%s\n", argv[2], getuid(), kr, kr == KERN_SUCCESS ? " (GOT THE TASK)" : "");
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "-create") == 0) {
		AuthorizationRef ref = NULL;
		AuthorizationExternalForm f;
		OSStatus st = AuthorizationCreate(NULL, NULL, 0, &ref);
		st = st ? st : AuthorizationMakeExternalForm(ref, &f);
		printf("create as uid %d: %d (%s)\n", getuid(), (int)st, st == 0 ? "pdauthd gave a handle" : "no handle");
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "-L") == 0) {
		mach_port_t p = MACH_PORT_NULL;
		kern_return_t kr = bootstrap_look_up(bootstrap_port, argv[2], &p);
		printf("lookup of %s: kr %d port %u\n", argv[2], kr, p);
		return kr == KERN_SUCCESS ? 1 : 0;
	}
	if (argc == 5 && strcmp(argv[1], "-two") == 0) {
		// one client, two root services: both jobs must go when this process exits
		ask(argv[2], NULL);
		ask(argv[3], NULL);
		sleep(atoi(argv[4]));
		return 0;
	}
	int hold = 0;
	if (argc == 4 && strcmp(argv[1], "-hold") == 0) {
		hold = atoi(argv[3]);
		argv++;
		argc = 2;
	}
	if (argc < 2)
		return 2;
	ask(argv[1], argc > 2 ? argv[2] : NULL);
	if (hold)
		sleep(hold);
	return 0;
}
