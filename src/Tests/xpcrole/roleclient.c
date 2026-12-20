// roleclient.c - client of the xpcrole test
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// roleclient [-u user -p password | -i] [-R right]... [-n] [-f] [-s file] [-l file] [-w]
//   -u/-p  get the right org.puredarwin.roletest.write with this name and password (environment items, which
//          pdauthd accepts only from a client that is root)
//   -i     get it through the SecurityAgent dialog pdauthd shows
//   -R     ask for this right as well (repeatable), to see every right in the dialog or a bad name refused
//   -n     send no authorization at all
//   -f     send a forged external form (random bytes)
//   -s     also save the external form sent to file, -l send the one saved in file instead (replay)
//   -w     stay up for 60 s after the reply
// Prints what the service answered: the uids it runs as, the authorization status and whether it wrote.

#include <Security/Authorization.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xpc/xpc.h>

#define RIGHT "org.puredarwin.roletest.write"

int main(int argc, char *argv[])
{
	const char *user = NULL, *password = NULL, *save = NULL, *load = NULL;
	int interactive = 0, none = 0, forged = 0, stay = 0, c, nextra = 0;
	const char *extra[8];
	AuthorizationExternalForm form;
	int have_form = 0;

	while ((c = getopt(argc, argv, "u:p:inft:s:l:wR:")) != -1) {
		switch (c) {
		case 'u': user = optarg; break;
		case 'p': password = optarg; break;
		case 'i': interactive = 1; break;
		case 'n': none = 1; break;
		case 'f': forged = 1; break;
		case 's': save = optarg; break;
		case 'l': load = optarg; break;
		case 'w': stay = 1; break;
		case 'R': if (nextra < 8) extra[nextra++] = optarg; break;
		default: return 2;
		}
	}
	if (forged) {
		arc4random_buf(&form, sizeof(form));
		have_form = 1;
	} else if (load) {
		int fd = open(load, O_RDONLY);
		have_form = fd >= 0 && read(fd, &form, sizeof(form)) == sizeof(form);
		if (fd >= 0)
			close(fd);
	} else if (!none) {
		AuthorizationRef ref = NULL;
		AuthorizationItem item[9] = { { RIGHT, 0, NULL, 0 } };
		for (int i = 0; i < nextra; i++)
			item[i + 1] = (AuthorizationItem){ extra[i], 0, NULL, 0 };
		AuthorizationRights rights = { (UInt32)(1 + nextra), item };
		AuthorizationItem env[2] = { { kAuthorizationEnvironmentUsername, user ? strlen(user) : 0, (void *)user, 0 },
		                             { kAuthorizationEnvironmentPassword, password ? strlen(password) : 0, (void *)password, 0 } };
		AuthorizationEnvironment environment = { user && password ? 2 : 0, env };
		OSStatus status = AuthorizationCreate(NULL, NULL, kAuthorizationFlagDefaults, &ref);
		if (status == errAuthorizationSuccess)
			status = AuthorizationCopyRights(ref, &rights, &environment,
			    kAuthorizationFlagExtendRights | kAuthorizationFlagPreAuthorize |
			    (interactive ? kAuthorizationFlagInteractionAllowed : 0), NULL);
		printf("client authorization status %d\n", (int)status);
		if (ref && AuthorizationMakeExternalForm(ref, &form) == errAuthorizationSuccess)
			have_form = 1;
	}
	if (save && have_form) {
		int fd = open(save, O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (fd >= 0) {
			(void)write(fd, &form, sizeof(form));
			close(fd);
		}
	}

	xpc_connection_t conn = xpc_connection_create("org.puredarwin.roletest", NULL);
	xpc_connection_set_event_handler(conn, ^(xpc_object_t e) { (void)e; });
	xpc_connection_resume(conn);
	printf("client pid %d uid %d\n", getpid(), getuid());
	xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0);
	if (have_form)
		xpc_dictionary_set_data(msg, "auth", &form, sizeof(form));
	dispatch_semaphore_t done = dispatch_semaphore_create(0);
	xpc_connection_send_message_with_reply(conn, msg, NULL, ^(xpc_object_t r) {
		if (xpc_get_type(r) == XPC_TYPE_DICTIONARY) {
			printf("reply uid %lld euid %lld auth %lld wrote %d umask %03llo fds %lld dyld '%s'\n",
			    xpc_dictionary_get_int64(r, "uid"), xpc_dictionary_get_int64(r, "euid"),
			    xpc_dictionary_get_int64(r, "auth"), xpc_dictionary_get_bool(r, "wrote"),
			    xpc_dictionary_get_int64(r, "umask"), xpc_dictionary_get_int64(r, "fds"),
			    xpc_dictionary_get_string(r, "dyld"));
		} else {
			printf("reply error %s\n", r == XPC_ERROR_CONNECTION_INVALID ? "connection invalid" :
			    r == XPC_ERROR_CONNECTION_INTERRUPTED ? "connection interrupted" : "other");
		}
		fflush(stdout);
		dispatch_semaphore_signal(done);
	});
	if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC)) != 0)
		printf("no reply in 20 s\n");
	fflush(stdout);
	if (stay)
		sleep(60);
	return 0;
}
