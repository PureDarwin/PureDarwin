// ctl.c - the daemon's XPC service: one command per message from btutil, its output lines sent back
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dispatch/dispatch.h>
#include <xpc/xpc.h>

#include "pdbt.h"

#define MAX_CLIENTS 8

// the peers with a command running, used from the host's thread only
static xpc_connection_t clients[MAX_CLIENTS];
static volatile bool host_running;

void
ctl_host_running(void)
{
	host_running = true;
}

struct request {
	xpc_connection_t peer;
	xpc_object_t msg;
};

static void
send_line(xpc_connection_t peer, const char *line, bool done)
{
	xpc_object_t m = xpc_dictionary_create(NULL, NULL, 0);

	if (line != NULL)
		xpc_dictionary_set_string(m, PDBT_KEY_LINE, line);
	if (done)
		xpc_dictionary_set_bool(m, PDBT_KEY_DONE, true);
	xpc_connection_send_message(peer, m);
	xpc_release(m);
}

void
ctl_reply(int client, const char *fmt, ...)
{
	char *b = NULL;
	va_list ap;

	if (client < 0 || client >= MAX_CLIENTS || clients[client] == NULL)
		return;
	// a line as long as it is: a cut one could say something else
	va_start(ap, fmt);
	int n = vasprintf(&b, fmt, ap);
	va_end(ap);
	if (n > 0)
		send_line(clients[client], b, false);
	free(b);
}

void
ctl_done(int client)
{
	if (client < 0 || client >= MAX_CLIENTS || clients[client] == NULL)
		return;
	send_line(clients[client], NULL, true);
	xpc_release(clients[client]);
	clients[client] = NULL;
}

static int
address(xpc_object_t msg, ble_addr_t *a)
{
	const char *s = xpc_dictionary_get_string(msg, PDBT_KEY_ADDRESS);

	return s != NULL ? pdbt_addr_parse(s, a) : -1;
}

// on the host's thread
static void
handle(void *arg)
{
	struct request *r = arg;
	const char *cmd = xpc_dictionary_get_string(r->msg, PDBT_KEY_COMMAND);
	ble_addr_t a;
	int c, rc;

	for (c = 0; c < MAX_CLIENTS && clients[c] != NULL; c++)
		;
	if (c == MAX_CLIENTS) {
		send_line(r->peer, "error: busy\n", true);
		xpc_release(r->peer);
		goto out;
	}
	clients[c] = r->peer;
	if (cmd == NULL) {
		ctl_reply(c, "error: no command\n");
		ctl_done(c);
	} else if (strcmp(cmd, PDBT_CMD_SCAN) == 0) {
		// seconds: 10 when not given, 1 to 120 when given
		int64_t sec = xpc_dictionary_get_value(r->msg, PDBT_KEY_SECONDS) != NULL ?
		    xpc_dictionary_get_int64(r->msg, PDBT_KEY_SECONDS) : 10;
		if (sec < 1 || sec > 120) {
			ctl_reply(c, "error: scan for 1 to 120 seconds\n");
			ctl_done(c);
		} else if ((rc = gap_scan((int)sec, c)) != 0) {
			ctl_reply(c, "error: busy (%d)\n", rc);
			ctl_done(c);
		}
	} else if (strcmp(cmd, PDBT_CMD_PAIR) == 0 && address(r->msg, &a) == 0) {
		// a passkey given here is the one to type, chosen before the keyboard asks
		int64_t pk = xpc_dictionary_get_value(r->msg, PDBT_KEY_PASSKEY) != NULL ?
		    xpc_dictionary_get_int64(r->msg, PDBT_KEY_PASSKEY) : -1;
		if (xpc_dictionary_get_value(r->msg, PDBT_KEY_PASSKEY) != NULL && (pk < 0 || pk > 999999)) {
			ctl_reply(c, "error: a passkey is 0 to 999999\n");
			ctl_done(c);
		} else if ((rc = gap_pair(&a, (long)pk, c)) != 0) {
			ctl_reply(c, "error: busy (%d)\n", rc);
			ctl_done(c);
		}
	} else if (strcmp(cmd, PDBT_CMD_REMOVE) == 0 && address(r->msg, &a) == 0) {
		rc = gap_remove(&a, c);
		ctl_reply(c, rc == 0 ? "removed\n" : "error: not bonded (%d)\n", rc);
		ctl_done(c);
	} else if (strcmp(cmd, PDBT_CMD_LIST) == 0) {
		gap_list(c);
		ctl_done(c);
	} else if (strcmp(cmd, PDBT_CMD_STATUS) == 0) {
		gap_status(c);
		ctl_done(c);
	} else {
		ctl_reply(c, "error: unknown command or bad address\n");
		ctl_done(c);
	}
out:
	xpc_release(r->msg);
	free(r);
}

static void
peer_message(xpc_connection_t peer, xpc_object_t msg)
{
	struct request *r;

	if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
		return;
	// the controller and the bonds are the system's: root only
	if (xpc_connection_get_euid(peer) != 0) {
		send_line(peer, "error: only root may use pdbluetoothd\n", true);
		return;
	}
	// the host's thread runs only once a controller is there
	if (!host_running) {
		send_line(peer, "error: no controller\n", true);
		return;
	}
	if ((r = calloc(1, sizeof(*r))) == NULL)
		return;
	r->peer = xpc_retain(peer);
	r->msg = xpc_retain(msg);
	pdbt_post(handle, r);
}

// the Mach service launchd holds for us (MachServices in the LaunchDaemon plist)
void
ctl_start(void)
{
	dispatch_queue_t q = dispatch_queue_create("org.puredarwin.pdbluetoothd.xpc", DISPATCH_QUEUE_SERIAL);
	xpc_connection_t listener = xpc_connection_create_mach_service(PDBT_SERVICE, q,
	    XPC_CONNECTION_MACH_SERVICE_LISTENER);

	if (listener == NULL) {
		pdbt_log("ctl: %s: %s\n", PDBT_SERVICE, strerror(errno));
		return;
	}
	xpc_connection_set_event_handler(listener, ^(xpc_object_t peer) {
		if (xpc_get_type(peer) != XPC_TYPE_CONNECTION)
			return;
		xpc_connection_set_target_queue(peer, q);
		xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
			peer_message(peer, msg);
		});
		xpc_connection_resume(peer);
	});
	xpc_connection_resume(listener);
}
