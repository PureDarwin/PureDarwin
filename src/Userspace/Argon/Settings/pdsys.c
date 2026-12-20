// pdsys.c - the client side of the settings helper: authorization, then the relay in the helper app
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The relay (pdsettings) gets the 32 byte external form of the authorization on stdin, then one command
// "S\0file\0key\0value\0", and answers "R <errno> <authorization status>". No password passes through here: the
// dialog is pdauthd's, and this process only holds the handle of what was granted.

#include "pdsys.h"

#include <Security/Authorization.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

int
pdsys_set(const char *file, const char *key, const char *value)
{
	return pdsys_set_as(file, key, value, NULL, NULL);
}

static int
answer(int fd)
{
	char line[128];
	size_t got = 0;
	int err = 0, auth = 0;

	while (got < sizeof(line) - 1) {
		ssize_t r = read(fd, line + got, 1);

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return ENXIO;
		if (line[got] == '\n')
			break;
		got++;
	}
	line[got] = 0;
	if (sscanf(line, "R %d %d", &err, &auth) != 2)
		return ENXIO;
	return auth != 0 ? EAUTH : err;
}

int
pdsys_set_as(const char *file, const char *key, const char *value, const char *user, const char *password)
{
	AuthorizationRef ref = NULL;
	AuthorizationItem item = { PDSYS_RIGHT, 0, NULL, 0 };
	AuthorizationRights rights = { 1, &item };
	AuthorizationItem env[2] = { { kAuthorizationEnvironmentUsername, user ? strlen(user) : 0, (void *)user, 0 },
	                             { kAuthorizationEnvironmentPassword, password ? strlen(password) : 0, (void *)password, 0 } };
	AuthorizationEnvironment environment = { user && password ? 2 : 0, env };
	AuthorizationExternalForm form;
	size_t lf = strlen(file), lk = strlen(key), lv = strlen(value), n = 0;
	char buf[2048];
	int inp[2], outp[2], status, err;
	posix_spawn_file_actions_t fa;
	pid_t pid = 0;
	OSStatus st;

	if (lf + lk + lv + 8 > sizeof(buf))
		return ENAMETOOLONG;
	// the dialog shows this program and the right, an administrator's password is typed there, nowhere else
	st = AuthorizationCreate(NULL, NULL, kAuthorizationFlagDefaults, &ref);
	if (st == errAuthorizationSuccess)
		st = AuthorizationCopyRights(ref, &rights, &environment,
		    kAuthorizationFlagExtendRights | kAuthorizationFlagPreAuthorize | kAuthorizationFlagInteractionAllowed, NULL);
	if (st != errAuthorizationSuccess) {
		if (ref)
			AuthorizationFree(ref, kAuthorizationFlagDefaults);
		return st == errAuthorizationCanceled ? ECANCELED : EAUTH;
	}
	err = AuthorizationMakeExternalForm(ref, &form) == errAuthorizationSuccess ? 0 : EAUTH;
	if (err == 0 && access(PDSYS_TOOL, X_OK) != 0)
		err = ENXIO;
	if (err == 0 && pipe(inp) != 0)
		err = errno;
	if (err == 0 && pipe(outp) != 0) {
		err = errno;
		close(inp[0]);
		close(inp[1]);
	}
	if (err != 0) {
		memset(&form, 0, sizeof(form));
		AuthorizationFree(ref, kAuthorizationFlagDefaults);
		return err;
	}
	fcntl(inp[1], F_SETFD, FD_CLOEXEC);
	fcntl(outp[0], F_SETFD, FD_CLOEXEC);
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_adddup2(&fa, inp[0], 0);
	posix_spawn_file_actions_adddup2(&fa, outp[1], 1);
	char *argv[] = { (char *)PDSYS_TOOL, NULL };
	err = posix_spawn(&pid, PDSYS_TOOL, &fa, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	close(inp[0]);
	close(outp[1]);
	if (err == 0) {
		signal(SIGPIPE, SIG_IGN);
		buf[n++] = 'S';
		buf[n++] = 0;
		memcpy(buf + n, file, lf + 1), n += lf + 1;
		memcpy(buf + n, key, lk + 1), n += lk + 1;
		memcpy(buf + n, value, lv + 1), n += lv + 1;
		if (write(inp[1], &form, sizeof(form)) != (ssize_t)sizeof(form) || write(inp[1], buf, n) != (ssize_t)n)
			err = EPIPE;
		else
			err = answer(outp[0]);
	}
	memset(&form, 0, sizeof(form));
	close(inp[1]);
	close(outp[0]);
	while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
	AuthorizationFree(ref, kAuthorizationFlagDefaults);
	return err;
}
