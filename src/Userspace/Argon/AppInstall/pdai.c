// pdai.c - the client side of the install helper: authorization, then the relay in the helper app
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The relay (pdappinstall) is a plain program under /Applications, where launchd may start the root service for
// it. It gets the 32 byte external form of the authorization on stdin, then commands: a letter, then NUL
// terminated strings. It answers each command with one line, "R <errno> <authorization status>". No password
// passes through here: the dialog is pdauthd's, and this process only holds the handle of what was granted.

#include "pdai.h"

#include <Security/Authorization.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

struct pdai_session {
	AuthorizationRef ref;
	pid_t pid;
	int in, out;
};

int
pdai_needs_helper(const char *dir)
{
	char real[PATH_MAX];

	if (dir == NULL || realpath(dir, real) == NULL || strcmp(real, PDAI_ROOT) != 0)
		return 0;
	return access(real, W_OK) != 0;
}

void
pdai_temp_path(const char *dest, char *out, size_t len)
{
	const char *slash = strrchr(dest, '/');

	snprintf(out, len, "%.*s/.%s.pdinstall", slash ? (int)(slash - dest) : 0, dest, slash ? slash + 1 : dest);
}

static void
setcloexec(int fd)
{
	fcntl(fd, F_SETFD, FD_CLOEXEC);
}

int
pdai_open(pdai_session **out)
{
	return pdai_open_as(out, NULL, NULL);
}

static int
open_right(pdai_session **out, const char *right, const char *user, const char *password)
{
	struct pdai_session *s = calloc(1, sizeof(*s));
	AuthorizationItem item = { right, 0, NULL, 0 };
	AuthorizationRights rights = { 1, &item };
	AuthorizationItem env[2] = { { kAuthorizationEnvironmentUsername, user ? strlen(user) : 0, (void *)user, 0 },
	                             { kAuthorizationEnvironmentPassword, password ? strlen(password) : 0, (void *)password, 0 } };
	AuthorizationEnvironment environment = { user && password ? 2 : 0, env };
	AuthorizationExternalForm form;
	int inp[2], outp[2];
	posix_spawn_file_actions_t fa;
	OSStatus st;
	int err = 0;

	if (s == NULL)
		return ENOMEM;
	s->in = s->out = -1;
	// the dialog shows this program and the right, an administrator's password is typed there, nowhere else
	st = AuthorizationCreate(NULL, NULL, kAuthorizationFlagDefaults, &s->ref);
	if (st == errAuthorizationSuccess)
		st = AuthorizationCopyRights(s->ref, &rights, &environment,
		    kAuthorizationFlagExtendRights | kAuthorizationFlagPreAuthorize | kAuthorizationFlagInteractionAllowed, NULL);
	if (st != errAuthorizationSuccess) {
		err = st == errAuthorizationCanceled ? ECANCELED : EAUTH;
		goto fail;
	}
	if (AuthorizationMakeExternalForm(s->ref, &form) != errAuthorizationSuccess) {
		err = EAUTH;
		goto fail;
	}
	if (access(PDAI_TOOL, X_OK) != 0) {
		err = ENXIO;
		goto fail;
	}
	if (pipe(inp) != 0) {
		err = errno;
		goto fail;
	}
	if (pipe(outp) != 0) {
		err = errno;
		close(inp[0]);
		close(inp[1]);
		goto fail;
	}
	setcloexec(inp[1]);
	setcloexec(outp[0]);
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_adddup2(&fa, inp[0], 0);
	posix_spawn_file_actions_adddup2(&fa, outp[1], 1);
	char *argv[] = { (char *)PDAI_TOOL, NULL };
	err = posix_spawn(&s->pid, PDAI_TOOL, &fa, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	close(inp[0]);
	close(outp[1]);
	if (err != 0) {
		close(inp[1]);
		close(outp[0]);
		goto fail;
	}
	s->in = inp[1];
	s->out = outp[0];
	signal(SIGPIPE, SIG_IGN);
	if (write(s->in, &form, sizeof(form)) != (ssize_t)sizeof(form)) {
		err = EPIPE;
		pdai_close(s);
		return err;
	}
	memset(&form, 0, sizeof(form));
	*out = s;
	return 0;
fail:
	memset(&form, 0, sizeof(form));
	if (s->ref)
		AuthorizationFree(s->ref, kAuthorizationFlagDefaults);
	free(s);
	return err;
}

int
pdai_open_as(pdai_session **out, const char *user, const char *password)
{
	return open_right(out, PDAI_RIGHT, user, password);
}

int
pdai_open_package_as(pdai_session **out, const char *digest, const char *user, const char *password)
{
	char right[sizeof(PDAI_PKG_RIGHT) + PDAI_DIGEST_LEN];

	if (strlen(digest) != PDAI_DIGEST_LEN)
		return EINVAL;
	snprintf(right, sizeof(right), "%s%s", PDAI_PKG_RIGHT, digest);
	return open_right(out, right, user, password);
}

int
pdai_open_package(pdai_session **out, const char *digest)
{
	return pdai_open_package_as(out, digest, NULL, NULL);
}

// one line of the relay's answer, without its newline
static int
read_line(int fd, char *line, size_t len)
{
	size_t got = 0;

	while (got < len - 1) {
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
	return 0;
}

static int
send_op(struct pdai_session *s, char op, const char *a, const char *b,
    void (*output)(void *, const char *, size_t), void *ctx)
{
	char buf[2 * PATH_MAX + 4], line[128];
	size_t n = 0, la = strlen(a), lb = b ? strlen(b) : 0;

	if (la >= PATH_MAX || lb >= PATH_MAX)
		return ENAMETOOLONG;
	buf[n++] = op;
	buf[n++] = 0;
	memcpy(buf + n, a, la + 1);
	n += la + 1;
	if (b) {
		memcpy(buf + n, b, lb + 1);
		n += lb + 1;
	}
	if (write(s->in, buf, n) != (ssize_t)n)
		return EPIPE;
	// an install sends what it prints first, "O <length>" and that many bytes each time. The answer is one line,
	// however long the operation takes
	for (;;) {
		size_t len;

		if (read_line(s->out, line, sizeof(line)) != 0)
			return ENXIO;
		if (sscanf(line, "O %zu", &len) != 1)
			break;
		while (len > 0) {
			char text[4096];
			ssize_t r = read(s->out, text, len < sizeof(text) ? len : sizeof(text));

			if (r < 0 && errno == EINTR)
				continue;
			if (r <= 0)
				return ENXIO;
			if (output)
				output(ctx, text, (size_t)r);
			len -= (size_t)r;
		}
	}
	int err = 0, auth = 0;
	if (sscanf(line, "R %d %d", &err, &auth) != 2)
		return ENXIO;
	if (auth != 0)
		return EAUTH;
	return err;
}

// the folder part resolved, so a link named Applications in a disk image's window gives /Applications
static int
physical(const char *path, char *out, size_t len)
{
	char dir[PATH_MAX], real[PATH_MAX];
	const char *slash = strrchr(path, '/');

	if (slash == NULL || slash == path || strlen(path) >= PATH_MAX)
		return EINVAL;
	snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
	if (realpath(dir, real) == NULL)
		return errno;
	if (snprintf(out, len, "%s/%s", real, slash + 1) >= (int)len)
		return ENAMETOOLONG;
	return 0;
}

int
pdai_copy(pdai_session *s, const char *src, const char *dest)
{
	char real[PATH_MAX], to[PATH_MAX];
	int err;

	// the service takes only clean absolute paths, the physical name of the source is the one it opens
	if (realpath(src, real) == NULL)
		return errno;
	if ((err = physical(dest, to, sizeof(to))) != 0)
		return err;
	return send_op(s, 'C', real, to, NULL, NULL);
}

int
pdai_remove(pdai_session *s, const char *path)
{
	char to[PATH_MAX];
	int err = physical(path, to, sizeof(to));

	return err ? err : send_op(s, 'R', to, NULL, NULL, NULL);
}

int
pdai_install(pdai_session *s, const char *path, const char *digest,
    void (*output)(void *ctx, const char *text, size_t len), void *ctx)
{
	char real[PATH_MAX];

	if (realpath(path, real) == NULL)
		return errno;
	return send_op(s, 'P', real, digest, output, ctx);
}

void
pdai_close(pdai_session *s)
{
	int status;

	if (s == NULL)
		return;
	if (s->in >= 0)
		close(s->in);
	if (s->out >= 0)
		close(s->out);
	if (s->pid > 0)
		while (waitpid(s->pid, &status, 0) < 0 && errno == EINTR)
			;
	if (s->ref)
		AuthorizationFree(s->ref, kAuthorizationFlagDefaults);
	free(s);
}
