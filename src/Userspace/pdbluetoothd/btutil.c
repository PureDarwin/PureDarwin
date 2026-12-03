// btutil.c - talks to pdbluetoothd over XPC: scan, pair, list, remove, status
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dispatch/dispatch.h>
#include <xpc/xpc.h>

#include "pdbt_xpc.h"

static void
usage(void)
{
	fprintf(stderr, "usage: btutil scan [seconds] | pair <address> [passkey] | remove <address> | list | status\n");
	exit(64);
}

// a whole decimal number, or usage
static int64_t
number(const char *s)
{
	char *end;
	long long v = strtoll(s, &end, 10);

	if (*s == 0 || *end != 0)
		usage();
	return v;
}

int
main(int argc, char **argv)
{
	xpc_object_t req;
	__block int rc = 0;

	if (argc < 2)
		usage();
	req = xpc_dictionary_create(NULL, NULL, 0);
	xpc_dictionary_set_string(req, PDBT_KEY_COMMAND, argv[1]);
	if (strcmp(argv[1], PDBT_CMD_SCAN) == 0) {
		if (argc > 2)
			xpc_dictionary_set_int64(req, PDBT_KEY_SECONDS, number(argv[2]));
	} else if (strcmp(argv[1], PDBT_CMD_PAIR) == 0) {
		if (argc < 3)
			usage();
		xpc_dictionary_set_string(req, PDBT_KEY_ADDRESS, argv[2]);
		if (argc > 3)
			xpc_dictionary_set_int64(req, PDBT_KEY_PASSKEY, number(argv[3]));
	} else if (strcmp(argv[1], PDBT_CMD_REMOVE) == 0) {
		if (argc < 3)
			usage();
		xpc_dictionary_set_string(req, PDBT_KEY_ADDRESS, argv[2]);
	} else if (strcmp(argv[1], PDBT_CMD_LIST) != 0 && strcmp(argv[1], PDBT_CMD_STATUS) != 0) {
		usage();
	}

	dispatch_queue_t q = dispatch_queue_create("org.puredarwin.btutil", DISPATCH_QUEUE_SERIAL);
	dispatch_semaphore_t over = dispatch_semaphore_create(0);
	xpc_connection_t conn = xpc_connection_create_mach_service(PDBT_SERVICE, q, 0);
	if (conn == NULL) {
		perror("btutil: " PDBT_SERVICE);
		return 69;
	}
	xpc_connection_set_event_handler(conn, ^(xpc_object_t m) {
		if (xpc_get_type(m) == XPC_TYPE_ERROR) {
			const char *why = xpc_dictionary_get_string(m, XPC_ERROR_KEY_DESCRIPTION);
			fprintf(stderr, "btutil: %s: %s\n", PDBT_SERVICE, why != NULL ? why : "no connection");
			rc = 69;
			dispatch_semaphore_signal(over);
			return;
		}
		if (xpc_get_type(m) != XPC_TYPE_DICTIONARY)
			return;
		const char *line = xpc_dictionary_get_string(m, PDBT_KEY_LINE);
		if (line != NULL) {
			if (strncmp(line, "error:", 6) == 0)
				rc = 1;
			fputs(line, stdout);
			fflush(stdout);
		}
		if (xpc_dictionary_get_bool(m, PDBT_KEY_DONE))
			dispatch_semaphore_signal(over);
	});
	xpc_connection_resume(conn);
	xpc_connection_send_message(conn, req);
	xpc_release(req);
	dispatch_semaphore_wait(over, DISPATCH_TIME_FOREVER);
	return rc;
}
