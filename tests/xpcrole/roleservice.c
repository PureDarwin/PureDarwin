// roleservice.c - the bundled service of the xpcrole test, it asks launchd for root (Info.plist)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Every request may carry "auth", an AuthorizationExternalForm. The service answers with the uids it runs as
// and acts (writes /Library/Preferences/org.puredarwin.roletest.plist) only when the form carries the right
// org.puredarwin.roletest.write, granted by an administrator's password through pdauthd. That check is the
// whole of what makes a root service safe without code signing: the client is never trusted for who it is.

#include <Security/Authorization.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <xpc/xpc.h>

#define RIGHT "org.puredarwin.roletest.write"
#define RECORD "/Library/Preferences/org.puredarwin.roletest.plist"

static OSStatus authorized(xpc_object_t msg)
{
	size_t len = 0;
	const void *bytes = xpc_dictionary_get_data(msg, "auth", &len);
	AuthorizationExternalForm form;
	AuthorizationRef ref = NULL;
	AuthorizationItem item = { RIGHT, 0, NULL, 0 };
	AuthorizationRights rights = { 1, &item };

	if (bytes == NULL || len != sizeof(form))
		return errAuthorizationInvalidRef;
	memcpy(&form, bytes, sizeof(form));
	OSStatus status = AuthorizationCreateFromExternalForm(&form, &ref);
	if (status != errAuthorizationSuccess)
		return status;
	status = AuthorizationCopyRights(ref, &rights, NULL, kAuthorizationFlagDefaults, NULL);
	AuthorizationFree(ref, kAuthorizationFlagDefaults);
	return status;
}

static void peer_event(xpc_connection_t peer)
{
	xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
		if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
			return;
		xpc_object_t reply = xpc_dictionary_create_reply(msg);
		OSStatus status = authorized(msg);
		int wrote = 0;
		if (status == errAuthorizationSuccess) {
			int fd = open(RECORD, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
			if (fd >= 0) {
				char line[128];
				int n = snprintf(line, sizeof(line), "accepted by uid %d\n", (int)geteuid());
				wrote = write(fd, line, (size_t)n) == n;
				close(fd);
			}
		}
		xpc_dictionary_set_int64(reply, "uid", getuid());
		xpc_dictionary_set_int64(reply, "euid", geteuid());
		xpc_dictionary_set_int64(reply, "auth", status);
		xpc_dictionary_set_bool(reply, "wrote", wrote);
		// what the service was born with, to show launchd's clean start
		xpc_dictionary_set_string(reply, "dyld", getenv("DYLD_INSERT_LIBRARIES") ? getenv("DYLD_INSERT_LIBRARIES") : "");
		xpc_dictionary_set_int64(reply, "umask", (int64_t)umask(022));
		int open_fds = 0;
		for (int fd = 0; fd < 256; fd++)
			if (fcntl(fd, F_GETFD) != -1)
				open_fds++;
		xpc_dictionary_set_int64(reply, "fds", open_fds);
		xpc_connection_send_message(peer, reply);
		xpc_release(reply);
	});
	xpc_connection_resume(peer);
}

int main(void)
{
	xpc_main((xpc_connection_handler_t)peer_event);
	return 0;
}
