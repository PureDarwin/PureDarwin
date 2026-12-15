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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mach/mach.h>

#include "bootstrap.h"
#include "bootstrap_priv.h"
#include "vproc.h"
#include "vproc_priv.h"

extern kern_return_t _vprocmgr_getsocket(name_t sockpath);

static pid_t session_pid;
// the person, looked up before the switch to their bootstrap, so a missing account stops before launchd makes
// anything for it
static char *user_name, *user_home;
static gid_t user_gid;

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

static int gui_session_become(uid_t uid);

static const char *
gui_session_status(int status, char *buf, size_t len)
{
	if (WIFEXITED(status)) {
		snprintf(buf, len, "exited with %d", WEXITSTATUS(status));
	} else {
		snprintf(buf, len, "killed by signal %d", WTERMSIG(status));
	}
	return buf;
}

// launchctl bootstrap gui/<uid>, the LaunchAgents of the session, run as the user as on macOS: their own
// ~/Library/LaunchAgents load, and nothing in their per-user launchd directory is opened as root
static void
gui_session_load_agents(uid_t uid)
{
	char target[32];
	snprintf(target, sizeof(target), "gui/%u", uid);
	char *argv[] = { "/bin/launchctl", "bootstrap", target, NULL };
	int status;
	pid_t pid = fork();
	if (pid < 0) {
		fprintf(stderr, "gui-session: fork: %s\n", strerror(errno));
		return;
	}
	if (pid == 0) {
		if (gui_session_become(uid) < 0) {
			_exit(1);
		}
		execv(argv[0], argv);
		fprintf(stderr, "gui-session: launchctl: %s\n", strerror(errno));
		_exit(127);
	}
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR) {
			fprintf(stderr, "gui-session: launchctl: %s\n", strerror(errno));
			return;
		}
	}
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
		char why[48];
		fprintf(stderr, "gui-session: launchctl bootstrap %s %s, the session's LaunchAgents may not have loaded\n",
		    target, gui_session_status(status, why, sizeof(why)));
	}
}

static int
gui_session_become(uid_t uid)
{
	// already that user, as under pdlinux where the guest id is the host user mapped: only the environment differs
	if (uid != getuid()) {
		if (initgroups(user_name, (int)user_gid) < 0 || setgid(user_gid) < 0 || setuid(uid) < 0) {
			fprintf(stderr, "gui-session: becoming %s: %s\n", user_name, strerror(errno));
			return -1;
		}
		// root's way back is checked closed: the session must not get it
		if (getuid() != uid || geteuid() != uid || getgid() != user_gid || getegid() != user_gid ||
		    (uid != 0 && setuid(0) == 0) || (user_gid != 0 && setgid(0) == 0)) {
			fprintf(stderr, "gui-session: becoming %s: root's ids are still reachable\n", user_name);
			return -1;
		}
	}
	// as the person, so a home only they can enter is the working directory too
	if (chdir(user_home) != 0) {
		(void)chdir("/");
	}
	setenv("HOME", user_home, 1);
	setenv("USER", user_name, 1);
	setenv("LOGNAME", user_name, 1);
	return 0;
}

int
main(int argc, char *argv[])
{
	uid_t uid = getuid();
	int ch;
	while ((ch = getopt(argc, argv, "u:")) != -1) {
		if (ch == 'u') {
			// the whole argument a decimal uid, and a login session is never root's
			char *end;
			errno = 0;
			unsigned long v = strtoul(optarg, &end, 10);
			if (optarg[0] < '0' || optarg[0] > '9' || *end != '\0' || errno != 0 || v == 0 ||
			    v >= (unsigned long)(uid_t)-1 || (unsigned long)(uid_t)v != v) {
				fprintf(stderr, "gui-session: -u %s: not a user id a session can run as\n", optarg);
				return 64;
			}
			uid = (uid_t)v;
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

	struct passwd *pw = getpwuid(uid);
	if (pw == NULL) {
		fprintf(stderr, "gui-session: no user %u\n", uid);
		return 1;
	}
	user_name = strdup(pw->pw_name);
	user_home = strdup(pw->pw_dir);
	user_gid = pw->pw_gid;
	if (user_name == NULL || user_home == NULL) {
		fprintf(stderr, "gui-session: %s\n", strerror(ENOMEM));
		return 1;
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
