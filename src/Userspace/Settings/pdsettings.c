// pdsettings.c - the relay between Settings and the root settings service, started by pdsys.c
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// stdin: the 32 byte authorization external form, then commands "S\0file\0key\0value\0".
// stdout: one line "R <errno> <authorization status>" for each. This program trusts nobody and is trusted by
// nobody: the service, which launchd runs as root, checks the authorization, the file, the key and the value.

#include <dispatch/dispatch.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <xpc/xpc.h>

#include "pdsys.h"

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

int
main(void)
{
	unsigned char form[FORM_LEN];
	char op, nul, file[PATH_MAX], key[256], value[256];

	if (readfull(form, sizeof(form)) != 0)
		return 1;
	xpc_connection_t conn = xpc_connection_create(PDSYS_SERVICE, NULL);
	xpc_connection_set_event_handler(conn, ^(xpc_object_t e) { (void)e; });
	xpc_connection_resume(conn);

	while (readfull(&op, 1) == 0 && readfull(&nul, 1) == 0 && nul == 0 && op == 'S') {
		if (readstr(file, sizeof(file)) != 0 || readstr(key, sizeof(key)) != 0 || readstr(value, sizeof(value)) != 0)
			break;
		xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0);
		xpc_dictionary_set_data(msg, "auth", form, sizeof(form));
		xpc_dictionary_set_string(msg, "op", "set");
		xpc_dictionary_set_string(msg, "file", file);
		xpc_dictionary_set_string(msg, "key", key);
		xpc_dictionary_set_string(msg, "value", value);
		__block int r_err = ENXIO, r_auth = 0;
		dispatch_semaphore_t done = dispatch_semaphore_create(0);
		xpc_connection_send_message_with_reply(conn, msg, NULL, ^(xpc_object_t r) {
			if (xpc_get_type(r) == XPC_TYPE_DICTIONARY) {
				r_err = (int)xpc_dictionary_get_int64(r, "errno");
				r_auth = (int)xpc_dictionary_get_int64(r, "auth");
			}
			dispatch_semaphore_signal(done);
		});
		// libxpc here reads the message after the call returns: it is let go once the answer is in
		if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 60LL * NSEC_PER_SEC)) != 0)
			r_err = ETIMEDOUT;
		else
			xpc_release(msg);
		printf("R %d %d\n", r_err, r_auth);
		fflush(stdout);
	}
	memset(form, 0, sizeof(form));
	return 0;
}
