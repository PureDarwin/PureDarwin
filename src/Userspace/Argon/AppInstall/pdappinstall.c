// pdappinstall.c - the relay between a program and the root install service, started by pdai.c
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// stdin: the 32 byte authorization external form, then commands "C\0src\0dest\0", "R\0path\0" and
// "P\0package\0sha256\0". stdout: one line "R <errno> <authorization status>" for each, and before a package's any
// number of "O <length>" lines, each followed by that many bytes the installer printed. This program trusts nobody and is trusted by
// nobody: the service, which launchd runs as root, checks the authorization and every path itself.

#include <dispatch/dispatch.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <xpc/xpc.h>

#define SERVICE "org.puredarwin.appinstall"
#define FORM_LEN 32

static int
readfull(void *buf, size_t n)
{
	size_t got = 0;

	while (got < n) {
		ssize_t r = read(0, (char *)buf + got, n - got);

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		got += (size_t)r;
	}
	return 0;
}

// a NUL terminated string from stdin
static int
readstr(char *buf, size_t max)
{
	for (size_t i = 0; i < max; i++) {
		if (readfull(buf + i, 1) != 0)
			return -1;
		if (buf[i] == 0)
			return 0;
	}
	return -1;
}

static xpc_connection_t conn;

// sends msg and gives the reply's errno, the reply itself is kept when keep is set
static int
call(xpc_object_t msg, int *auth, xpc_object_t *keep)
{
	__block int r_err = ENXIO, r_auth = 0;
	__block xpc_object_t kept = NULL;
	dispatch_semaphore_t done = dispatch_semaphore_create(0);

	xpc_connection_send_message_with_reply(conn, msg, NULL, ^(xpc_object_t r) {
		if (xpc_get_type(r) == XPC_TYPE_DICTIONARY) {
			r_err = (int)xpc_dictionary_get_int64(r, "errno");
			r_auth = (int)xpc_dictionary_get_int64(r, "auth");
			if (keep != NULL)
				kept = xpc_retain(r);
		}
		dispatch_semaphore_signal(done);
	});
	// libxpc here reads the message after the call returns (an early release sent empty ones): it is let go
	// once the answer is in
	// a large bundle takes a while, a dead service answers with an error at once
	if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 3600LL * NSEC_PER_SEC)) != 0)
		return ETIMEDOUT;
	xpc_release(msg);
	*auth = r_auth;
	if (keep != NULL)
		*keep = kept;
	return r_err;
}

// the install runs on in the service: asks for what it printed until it is done, and gives its result
static int
follow_install(void)
{
	for (;;) {
		xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0), r = NULL;
		size_t len = 0;
		int auth = 0;

		xpc_dictionary_set_string(msg, "op", "progress");
		int err = call(msg, &auth, &r);
		if (r == NULL)
			return err ? err : ENXIO;
		const void *text = xpc_dictionary_get_data(r, "output", &len);
		bool done = xpc_dictionary_get_bool(r, "done");
		if (text != NULL && len > 0) {
			printf("O %zu\n", len);
			fwrite(text, 1, len, stdout);
			fflush(stdout);
		}
		xpc_release(r);
		if (done)
			return err;
	}
}

int
main(void)
{
	unsigned char form[FORM_LEN];
	char op, nul, a[PATH_MAX], b[PATH_MAX];

	if (readfull(form, sizeof(form)) != 0)
		return 1;
	conn = xpc_connection_create(SERVICE, NULL);
	xpc_connection_set_event_handler(conn, ^(xpc_object_t e) { (void)e; });
	xpc_connection_resume(conn);

	while (readfull(&op, 1) == 0 && readfull(&nul, 1) == 0 && nul == 0) {
		int err = EINVAL, auth = 0;

		if (readstr(a, sizeof(a)) != 0 || (op != 'R' && readstr(b, sizeof(b)) != 0))
			break;
		if (op == 'C' || op == 'R' || op == 'P') {
			xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0);
			xpc_dictionary_set_data(msg, "auth", form, sizeof(form));
			xpc_dictionary_set_string(msg, "op", op == 'C' ? "copy" : op == 'P' ? "install" : "remove");
			xpc_dictionary_set_string(msg, op == 'R' ? "path" : "src", a);
			if (op == 'C')
				xpc_dictionary_set_string(msg, "dest", b);
			if (op == 'P')
				xpc_dictionary_set_string(msg, "sha256", b);
			err = call(msg, &auth, NULL);
			if (op == 'P' && err == 0 && auth == 0)
				err = follow_install();
		}
		printf("R %d %d\n", err, auth);
		fflush(stdout);
	}
	memset(form, 0, sizeof(form));
	return 0;
}
