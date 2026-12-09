// xpc_service.c - XPC service bundles inside an app, the client lookup and xpc_main
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A service in <app>/Contents/XPCServices/<name>.xpc, or in the XPCServices
// folder of a framework the app has loaded, runs once per app instance, as on
// macOS. The client submits it to its launchd as an on-demand
// job with one Mach service, <name>.xpc.<app pid>, and looks that name up.
// launchd starts the service on the first message and removes the job when
// the app exits. The service learns its Mach name from XPC_SERVICE_MACH_NAME
// and checks in under it in xpc_main.
//
// A service whose Info.plist asks for XPCService _RoleAccount root is instead
// asked of launchd (PID 1) over Mach, XPC_PROCESS_PD_ROLE_ROOT: launchd makes
// every check itself (launchd/pd_role_root.c) and answers with a send right to
// the root instance it made for this client. If launchd refuses, the service
// runs as the user, as it always did, and finds out on its own that it lacks
// root. Nothing the client says here is trusted by launchd but the path, which
// it checks.

#include <sys/types.h>
#include <sys/param.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <servers/bootstrap.h>
#include <dispatch/dispatch.h>
#include <xpc/xpc.h>
#include <launch.h>
#include <launch_priv.h>
#include <bootstrap_priv.h>
#include <xpc/private.h>
#include <vproc_priv.h>
#include "xpc_internal.h"

#define XPC_SERVICE_MACH_NAME_ENV "XPC_SERVICE_MACH_NAME"

// The <string> after <key>CFBundleExecutable</key>, CF is above libSystem
static char *
_xpc_service_bundle_executable(const char *info_plist)
{
	char buf[16384];
	int fd = open(info_plist, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return NULL;
	}
	ssize_t n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0) {
		return NULL;
	}
	buf[n] = '\0';
	const char *k = strstr(buf, "<key>CFBundleExecutable</key>");
	const char *start = k ? strstr(k, "<string>") : NULL;
	const char *end = start ? strstr(start, "</string>") : NULL;
	if (end == NULL) {
		return NULL;
	}
	start += strlen("<string>");
	return strndup(start, (size_t)(end - start));
}

// <dir>/XPCServices/<name>.xpc/Contents/MacOS/<executable>, dir is an app's Contents or a framework version
static bool
_xpc_service_in(const char *dir, const char *name, char *exe, size_t exelen)
{
	char svc[PATH_MAX], info[PATH_MAX];
	snprintf(svc, sizeof(svc), "%s/XPCServices/%s.xpc/Contents", dir, name);
	snprintf(info, sizeof(info), "%s/Info.plist", svc);
	char *bin = _xpc_service_bundle_executable(info);
	snprintf(exe, exelen, "%s/MacOS/%s", svc, bin ? bin : name);
	free(bin);
	return access(exe, X_OK) == 0;
}

// a framework keeps its services next to its binary, in Foo.framework/Versions/A or a flat Foo.framework
static bool
_xpc_service_in_frameworks(const char *name, char *exe, size_t exelen)
{
	uint32_t count = _dyld_image_count();
	for (uint32_t i = 0; i < count; i++) {
		const char *image = _dyld_get_image_name(i);
		char dir[PATH_MAX];
		if (image == NULL || strstr(image, ".framework/") == NULL || strlen(image) >= sizeof(dir)) {
			continue;
		}
		strlcpy(dir, image, sizeof(dir));
		char *slash = strrchr(dir, '/');
		if (slash == NULL) {
			continue;
		}
		*slash = '\0';
		if (_xpc_service_in(dir, name, exe, exelen)) {
			return true;
		}
	}
	return false;
}

// the app's own services first, then those of the frameworks it loaded
static bool
_xpc_service_find(const char *name, char *exe, size_t exelen)
{
	char path[PATH_MAX], real[PATH_MAX];
	uint32_t len = sizeof(path);
	if (_NSGetExecutablePath(path, &len) != 0 || realpath(path, real) == NULL) {
		return false;
	}
	// .../Contents/MacOS/app, two levels up is Contents
	for (int i = 0; i < 2; i++) {
		char *slash = strrchr(real, '/');
		if (slash == NULL || slash == real) {
			return false;
		}
		*slash = '\0';
	}

	return _xpc_service_in(real, name, exe, exelen) || _xpc_service_in_frameworks(name, exe, exelen);
}

static bool
_xpc_service_submit(const char *name, const char *machname, const char *exe)
{
	launch_data_t job = launch_data_alloc(LAUNCH_DATA_DICTIONARY);
	launch_data_dict_insert(job, launch_data_new_string(machname), LAUNCH_JOBKEY_LABEL);

	launch_data_t args = launch_data_alloc(LAUNCH_DATA_ARRAY);
	launch_data_array_set_index(args, launch_data_new_string(exe), 0);
	launch_data_dict_insert(job, args, LAUNCH_JOBKEY_PROGRAMARGUMENTS);

	launch_data_t ms = launch_data_alloc(LAUNCH_DATA_DICTIONARY);
	launch_data_dict_insert(ms, launch_data_new_bool(true), machname);
	launch_data_dict_insert(job, ms, LAUNCH_JOBKEY_MACHSERVICES);

	launch_data_t env = launch_data_alloc(LAUNCH_DATA_DICTIONARY);
	launch_data_dict_insert(env, launch_data_new_string(name), "XPC_SERVICE_NAME");
	launch_data_dict_insert(env, launch_data_new_string(machname), XPC_SERVICE_MACH_NAME_ENV);
	launch_data_dict_insert(job, env, LAUNCH_JOBKEY_ENVIRONMENTVARIABLES);
	// launchd removes the job when this process exits
	launch_data_dict_insert(job, launch_data_new_integer(getpid()), LAUNCH_JOBKEY_PRIVATE_OWNER_PID);

	launch_data_t msg = launch_data_alloc(LAUNCH_DATA_DICTIONARY);
	launch_data_dict_insert(msg, job, LAUNCH_KEY_SUBMITJOB);
	launch_data_t resp = launch_msg(msg);
	launch_data_free(msg);
	bool ok = resp != NULL;
	if (resp && launch_data_get_type(resp) == LAUNCH_DATA_ERRNO) {
		int e = launch_data_get_errno(resp);
		ok = e == 0 || e == EEXIST;
	}
	if (resp) {
		launch_data_free(resp);
	}
	return ok;
}

// the service's .xpc folder, resolved, when its Info.plist mentions _RoleAccount: a hint only, launchd decides
static bool
_xpc_service_wants_root(const char *exe, char *bundle, size_t len)
{
	char path[PATH_MAX], info[PATH_MAX];
	strlcpy(path, exe, sizeof(path));
	char *contents = strstr(path, ".xpc/Contents/MacOS/");
	if (contents == NULL) {
		return false;
	}
	contents[4] = '\0';
	snprintf(info, sizeof(info), "%s/Contents/Info.plist", path);
	int fd = open(info, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return false;
	}
	char buf[65536];
	ssize_t n = read(fd, buf, sizeof(buf));
	close(fd);
	if (n <= 0 || memmem(buf, (size_t)n, "_RoleAccount", strlen("_RoleAccount")) == NULL) {
		return false;
	}
	return realpath(path, bundle) != NULL && strlen(bundle) < len;
}

// launchd's root instance of the service in bundle, MACH_PORT_NULL when launchd refused
static mach_port_t
_xpc_service_root_port(const char *bundle)
{
	mach_port_t port = MACH_PORT_NULL, root = MACH_PORT_NULL;
	// the request goes to the system launchd: an app in a login session has a per-user launchd as its bootstrap,
	// which cannot start anything as root, so ask for the root bootstrap (a send right of our own)
	if (bootstrap_get_root(bootstrap_port, &root) != KERN_SUCCESS || !MACH_PORT_VALID(root)) {
		return MACH_PORT_NULL;
	}
	xpc_pipe_t pipe = xpc_pipe_create_from_port(root, 0);
	if (pipe == NULL) {
		mach_port_deallocate(mach_task_self(), root);
		return MACH_PORT_NULL;
	}
	xpc_object_t request = xpc_dictionary_create(NULL, NULL, 0), reply = NULL;
	xpc_dictionary_set_uint64(request, XPC_PROCESS_ROUTINE_KEY_OP, XPC_PROCESS_PD_ROLE_ROOT);
	xpc_dictionary_set_string(request, XPC_PROCESS_ROUTINE_KEY_PATH, bundle);
	int error = xpc_pipe_routine(pipe, request, &reply);
	xpc_release(request);
	xpc_pipe_invalidate(pipe);
	xpc_release(pipe);
	if (error == 0 && reply != NULL && xpc_get_type(reply) == XPC_TYPE_DICTIONARY &&
	    xpc_dictionary_get_value(reply, XPC_PROCESS_ROUTINE_KEY_HANDLE) != NULL) {
		port = xpc_dictionary_copy_mach_send(reply, XPC_PROCESS_ROUTINE_KEY_HANDLE);
		if (MACH_PORT_VALID(port) && mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_SEND, 1) != KERN_SUCCESS) {
			port = MACH_PORT_NULL;
		}
	} else {
		uint64_t why = reply && xpc_get_type(reply) == XPC_TYPE_DICTIONARY ?
		    xpc_dictionary_get_uint64(reply, XPC_PROCESS_ROUTINE_KEY_ERROR) : (uint64_t)error;
		fprintf(stderr, "xpc: launchd did not start %s as root (error %llu), running it as this user\n", bundle,
		    (unsigned long long)why);
	}
	if (reply != NULL) {
		xpc_release(reply);
	}
	return port;
}

bool
_xpc_service_resolve(const char *name, mach_port_t *port)
{
	char exe[PATH_MAX], machname[NAME_MAX + 32];
	// a service of the system is a launchd job with a Mach service of the same name. The flag marks the lookups as
	// XPC services, which is what a sandbox profile's xpc-service-name filters match
	if (!_xpc_service_find(name, exe, sizeof(exe))) {
		return bootstrap_look_up2(bootstrap_port, name, port, 0, PD_XPC_LOOKUP_FLAG) == KERN_SUCCESS;
	}
	char bundle[PATH_MAX];
	if (_xpc_service_wants_root(exe, bundle, sizeof(bundle))) {
		*port = _xpc_service_root_port(bundle);
		if (MACH_PORT_VALID(*port)) {
			return true;
		}
	}
	snprintf(machname, sizeof(machname), "%s.xpc.%d", name, getpid());
	if (bootstrap_look_up2(bootstrap_port, machname, port, 0, PD_XPC_LOOKUP_FLAG) == KERN_SUCCESS) {
		return true;
	}
	if (!_xpc_service_submit(name, machname, exe)) {
		return false;
	}
	return bootstrap_look_up2(bootstrap_port, machname, port, 0, PD_XPC_LOOKUP_FLAG) == KERN_SUCCESS;
}

void
xpc_main(xpc_connection_handler_t handler)
{
	const char *name = getenv(XPC_SERVICE_MACH_NAME_ENV);
	if (name == NULL) {
		name = getenv("XPC_SERVICE_NAME");
	}
	if (name == NULL) {
		xpc_api_misuse("xpc_main() called outside an XPC service");
	}
	xpc_connection_t listener = xpc_connection_create_mach_service(name, NULL,
	    XPC_CONNECTION_MACH_SERVICE_LISTENER);
	if (listener == NULL) {
		xpc_api_misuse("xpc_main() could not check in %s", name);
	}
	xpc_connection_set_event_handler(listener, ^(xpc_object_t peer) {
		if (xpc_get_type(peer) == XPC_TYPE_CONNECTION) {
			handler(peer);
		}
	});
	xpc_connection_resume(listener);
	dispatch_main();
}
