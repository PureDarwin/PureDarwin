/*
 * sandbox-exec - run a command under a sandbox profile.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 *
 * sandbox-exec [-t] [-f profile-file] [-n profile-name] [-p profile-string] [-D key=value ...] [--]
 *     command [arguments ...]
 *
 * Like macOS's sandbox-exec, the command runs in the caller's session, on its terminal. -t is a
 * PureDarwin addition: the command is detached from the terminal first (a new session, and
 * stdin, stdout and stderr that are terminals become /dev/null), so it has no terminal to read
 * or take over at all. Under any profile the kernel refuses TIOCSTI, TIOCSPGRP and TIOCSCTTY.
 *
 * The profile is compiled in strict mode (see sbpl.h): anything in it Sandbox.kext could not
 * enforce is an error, and so is a kernel that does not take the profile. In every failure the
 * command is not run, sandbox-exec never falls back to running it unsandboxed.
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

#include "sandbox_profile.h"
#include "sbpl.h"

#ifndef ENOPOLICY
#define ENOPOLICY 92
#endif

/* exit statuses: usage, a sandbox that could not be set up, the command not run */
#define EXIT_USAGE    64
#define EXIT_SANDBOX  71
#define EXIT_NOEXEC   126
#define EXIT_NOTFOUND 127

extern int __mac_syscall(const char *policy, int call, void *arg);

static const struct {
	const char *name;
	const char *source;
} builtin_profiles[] = {
	{ "no-internet", "(version 1) (allow default)"
	  " (deny network-outbound (remote ip)) (deny network-inbound (local ip))" },
	{ "no-network", "(version 1) (allow default) (deny network*)" },
	{ "no-write", "(version 1) (allow default) (deny file-write*)" },
	{ "no-write-except-temporary", "(version 1) (allow default) (deny file-write*)"
	  " (allow file-write* (subpath \"/tmp\") (subpath \"/var/tmp\")"
	  " (subpath \"/private/tmp\") (subpath \"/private/var/tmp\"))" },
	{ "pure-computation", "(version 1) (deny default)" },
};

static void
usage(void)
{
	fprintf(stderr, "usage: sandbox-exec [-t] [-f profile-file] [-n profile-name] [-p profile-string] "
	    "[-D key=value ...] command [arguments ...]\n");
	exit(EXIT_USAGE);
}

static void __attribute__((noreturn))
die(const char *format, const char *detail)
{
	fprintf(stderr, "sandbox-exec: ");
	fprintf(stderr, format, detail);
	fprintf(stderr, "\n");
	exit(EXIT_SANDBOX);
}

static char *
named_profile(const char *name)
{
	char *path, *source;

	for (size_t i = 0; i < sizeof(builtin_profiles) / sizeof(builtin_profiles[0]); i++) {
		if (strcmp(builtin_profiles[i].name, name) == 0) {
			return strdup(builtin_profiles[i].source);
		}
	}
	if (name[0] == '\0' || strchr(name, '/') != NULL || strcmp(name, "..") == 0) {
		return NULL;
	}
	if (asprintf(&path, "%s/%s.sb", SBPL_PROFILE_DIR, name) < 0) {
		return NULL;
	}
	source = sbpl_read_file(path);
	free(path);
	return source;
}

/*
 * -t: a session of its own, and no terminal on the standard descriptors. A process group leader
 * (a shell's foreground job) cannot start a session, so then the command runs in a child and this
 * process waits for it and exits the way it did.
 */
static void
detach_tty(void)
{
	int null = open("/dev/null", O_RDWR);

	if (null < 0) {
		die("cannot open /dev/null: %s", strerror(errno));
	}
	for (int fd = 0; fd <= 2; fd++) {
		if (isatty(fd) && dup2(null, fd) < 0) {
			die("cannot detach from the terminal: %s", strerror(errno));
		}
	}
	if (null > 2) {
		close(null);
	}
	if (setsid() >= 0) {
		return;
	}
	pid_t child = fork();
	int status;

	if (child < 0) {
		die("fork: %s", strerror(errno));
	}
	if (child == 0) {
		if (setsid() < 0) {
			die("setsid: %s", strerror(errno));
		}
		return;
	}
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	while (waitpid(child, &status, 0) < 0) {
		if (errno != EINTR) {
			die("waitpid: %s", strerror(errno));
		}
	}
	exit(WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
}

// asks the kernel whether this process now has a profile: one more check that the sandbox took
static int
sandboxed(void)
{
	int64_t answer = 0;
	uint64_t args[6] = { (uint64_t)(uintptr_t)&answer, (uint64_t)getpid(), 0, 0, 0, 0 };

	if (__mac_syscall(SB_POLICY_NAME, SB_CALL_APPLE_CHECK, args) != 0) {
		return -1;
	}
	return answer != 0;
}

int
main(int argc, char *argv[])
{
	const char *file = NULL, *name = NULL, *string = NULL;
	const char **params = NULL;
	size_t nparams = 0;
	char *source = NULL, *error = NULL;
	struct sb_set_profile_args args;
	void *blob;
	size_t size;
	int ch, sources = 0;
	int detach = 0;

	while ((ch = getopt(argc, argv, "+tf:n:p:D:")) != -1) {
		switch (ch) {
		case 't':
			detach = 1;
			break;
		case 'f':
			file = optarg;
			sources++;
			break;
		case 'n':
			name = optarg;
			sources++;
			break;
		case 'p':
			string = optarg;
			sources++;
			break;
		case 'D': {
			char *eq = strchr(optarg, '=');
			const char **grown;

			if (eq == NULL || eq == optarg) {
				fprintf(stderr, "sandbox-exec: -D expects key=value, got '%s'\n", optarg);
				exit(EXIT_USAGE);
			}
			grown = realloc(params, (nparams + 3) * sizeof(*params));
			if (grown == NULL) {
				die("%s", "out of memory");
			}
			params = grown;
			*eq = '\0';
			params[nparams++] = optarg;
			params[nparams++] = eq + 1;
			params[nparams] = NULL;
			break;
		}
		default:
			usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (sources != 1 || argc < 1) {
		usage();
	}

	if (file != NULL) {
		source = sbpl_read_file(file);
		if (source == NULL) {
			fprintf(stderr, "sandbox-exec: %s: %s\n", file, strerror(errno));
			exit(EXIT_SANDBOX);
		}
	} else if (name != NULL) {
		source = named_profile(name);
		if (source == NULL) {
			die("unknown profile name '%s'", name);
		}
	} else {
		source = strdup(string);
		if (source == NULL) {
			die("%s", "out of memory");
		}
	}

	if (sbpl_compile_flags(source, params, NULL, SBPL_STRICT, &blob, &size, &error) != 0) {
		die("profile refused: %s", error != NULL ? error : "out of memory");
	}
	free(source);

	if (detach) {
		detach_tty();
	}

	args.profile = (uint64_t)(uintptr_t)blob;
	args.size = size;
	if (__mac_syscall(SB_POLICY_NAME, SB_CALL_SET_PROFILE, &args) != 0) {
		int saved = errno;

		if (saved == ENOPOLICY || saved == ENOSYS) {
			die("%s", "the Sandbox kernel policy is not loaded, not running the command unsandboxed");
		}
		if (saved == EPERM) {
			die("%s", "this process is already sandboxed, a nested sandbox is not supported");
		}
		if (saved == EINVAL) {
			die("%s", "the kernel refused the compiled profile (a Sandbox.kext without strict profiles?)");
		}
		die("applying the profile failed: %s", strerror(saved));
	}
	free(blob);
	if (sandboxed() != 1) {
		die("%s", "the kernel does not report this process as sandboxed, not running the command");
	}

	execvp(argv[0], argv);
	fprintf(stderr, "sandbox-exec: %s: %s\n", argv[0], strerror(errno));
	return errno == ENOENT ? EXIT_NOTFOUND : EXIT_NOEXEC;
}
