// domain.c - launchctl domain targets and the modern subcommands
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include <mach/mach.h>
#include <CoreFoundation/CoreFoundation.h>

#include "launch.h"
#include "launch_priv.h"
#include "vproc.h"
#include "vproc_priv.h"
#include "bootstrap.h"
#include "bootstrap_priv.h"

extern kern_return_t _vprocmgr_getsocket(name_t sockpath);

#define LAUNCHD_SOCKET_ENV_NAME "LAUNCHD_SOCKET"

// Error numbers launchctl prints and exits with, as on macOS
#define PD_ESRCH_SERVICE 113
#define PD_ENOTSUP_DOMAIN 125
#define PD_EUSAGE 64

extern int launchctl_legacy_load(int argc, char *const argv[]);
extern int launchctl_job_error;
extern size_t launchctl_jobs_submitted;
extern char *pd_launchctl_version_string(void);

enum pd_domain_type { PD_DOM_SYSTEM, PD_DOM_USER, PD_DOM_GUI, PD_DOM_SESSION, PD_DOM_PID };

struct pd_target {
	enum pd_domain_type type;
	long handle;
	char domain[64];
	const char *label;
};

static const char *pd_type_names[] = { "system", "user", "gui", "session", "pid" };

static int
pd_target_usage(const char *cmd, const char *form)
{
	fprintf(stderr, "Unrecognized target specifier.\n");
	fprintf(stderr, "Usage: launchctl %s %s\n", cmd, form);
	fprintf(stderr, "<service-target> takes a form of <domain-target>/<service-id>.\n");
	fprintf(stderr, "Please refer to `man launchctl` for explanation of the <domain-target> specifiers.\n");
	return PD_EUSAGE;
}

// system[/label], user/<uid>[/label], gui/<uid>[/label], session/<asid>, pid/<pid>
static bool
pd_target_parse(const char *s, struct pd_target *t)
{
	memset(t, 0, sizeof(*t));
	const char *rest;
	size_t i;
	for (i = 0; i < 5; i++) {
		size_t n = strlen(pd_type_names[i]);
		if (strncmp(s, pd_type_names[i], n) == 0 && (s[n] == '/' || s[n] == '\0')) {
			break;
		}
	}
	if (i == 5) {
		return false;
	}
	t->type = (enum pd_domain_type)i;
	rest = s + strlen(pd_type_names[i]);
	if (*rest == '/') {
		rest++;
	}
	if (t->type != PD_DOM_SYSTEM) {
		char *end;
		if (*rest == '\0') {
			return false;
		}
		t->handle = strtol(rest, &end, 10);
		if (end == rest || (*end != '\0' && *end != '/')) {
			return false;
		}
		rest = *end == '/' ? end + 1 : end;
		snprintf(t->domain, sizeof(t->domain), "%s/%ld", pd_type_names[i], t->handle);
	} else {
		snprintf(t->domain, sizeof(t->domain), "system");
	}
	t->label = *rest ? rest : NULL;
	return true;
}

// gui/<uid> is the Aqua session inside the user's launchd, made on first use
static launch_data_t pd_msg_label(const char *key, const char *label);

// the Aqua session's loader job exists once something bootstrapped it
static bool
pd_gui_exists(void)
{
	launch_data_t resp = pd_msg_label(LAUNCH_KEY_GETJOB, "com.apple.launchctl." VPROCMGR_SESSION_AQUA);
	bool found = resp && launch_data_get_type(resp) == LAUNCH_DATA_DICTIONARY;
	if (resp) {
		launch_data_free(resp);
	}
	return found;
}

static int
pd_gui_enter(bool create)
{
	if (!create && !pd_gui_exists()) {
		return PD_ENOTSUP_DOMAIN;
	}
	if (_vprocmgr_switch_to_session(VPROCMGR_SESSION_AQUA, 0) != NULL) {
		return PD_ENOTSUP_DOMAIN;
	}
	return 0;
}

// Points launch_msg and the vproc calls at the launchd that owns the domain
static int
pd_domain_enter_mode(const struct pd_target *t, bool create);

static int
pd_domain_enter(const struct pd_target *t)
{
	return pd_domain_enter_mode(t, false);
}

static int
pd_domain_enter_mode(const struct pd_target *t, bool create)
{
	if (t->type == PD_DOM_SESSION || t->type == PD_DOM_PID) {
		return PD_ENOTSUP_DOMAIN;
	}
	if (t->type == PD_DOM_SYSTEM) {
		// root's own bootstrap is the system domain
		return 0;
	}
	if ((uid_t)t->handle == getuid() && getuid() != 0) {
		return t->type == PD_DOM_GUI ? pd_gui_enter(create) : 0;
	}
	if (geteuid() != 0) {
		return EPERM;
	}
	// a per-user launchd for a uid with no account exits at once and the lookup would wait on it
	if (getpwuid((uid_t)t->handle) == NULL) {
		return PD_ENOTSUP_DOMAIN;
	}

	mach_port_t root = MACH_PORT_NULL, bp = MACH_PORT_NULL;
	if (bootstrap_get_root(bootstrap_port, &root) != BOOTSTRAP_SUCCESS) {
		return PD_ENOTSUP_DOMAIN;
	}
	if (bootstrap_look_up_per_user(root, NULL, (uid_t)t->handle, &bp) != BOOTSTRAP_SUCCESS) {
		return PD_ENOTSUP_DOMAIN;
	}
	bootstrap_port = bp;
	(void)task_set_bootstrap_port(mach_task_self(), bp);

	name_t sockpath;
	sockpath[0] = '\0';
	if (_vprocmgr_getsocket(sockpath) != BOOTSTRAP_SUCCESS || sockpath[0] == '\0') {
		return PD_ENOTSUP_DOMAIN;
	}
	setenv(LAUNCHD_SOCKET_ENV_NAME, sockpath, 1);
	return t->type == PD_DOM_GUI ? pd_gui_enter(create) : 0;
}

static const char *
pd_error_string(int err)
{
	switch (err) {
	case PD_ESRCH_SERVICE: return "Could not find specified service";
	case PD_ENOTSUP_DOMAIN: return "Domain does not support specified action";
	case 107: return "Malformed bundle";
	case 117: return "Service is disabled";
	case 119: return "Service cannot be loaded on this hardware";
	case 133: return "Path had bad ownership/permissions";
	case 134: return "Bad request";
	default: return strerror(err);
	}
}

static launch_data_t
pd_msg_label(const char *key, const char *label)
{
	launch_data_t msg = launch_data_alloc(LAUNCH_DATA_DICTIONARY);
	launch_data_dict_insert(msg, launch_data_new_string(label), key);
	launch_data_t resp = launch_msg(msg);
	launch_data_free(msg);
	return resp;
}

// 0 on success, else an errno style code
static int
pd_resp_errno(launch_data_t resp)
{
	if (resp == NULL) {
		return errno ? errno : EIO;
	}
	if (launch_data_get_type(resp) == LAUNCH_DATA_ERRNO) {
		return launch_data_get_errno(resp);
	}
	return 0;
}

static launch_data_t
pd_get_job(const char *label, int *err)
{
	launch_data_t resp = pd_msg_label(LAUNCH_KEY_GETJOB, label);
	int e = pd_resp_errno(resp);
	if (e != 0 || launch_data_get_type(resp) != LAUNCH_DATA_DICTIONARY) {
		if (resp) {
			launch_data_free(resp);
		}
		*err = (e == ESRCH || e == 0) ? PD_ESRCH_SERVICE : e;
		return NULL;
	}
	*err = 0;
	return resp;
}

static void
pd_not_found(const struct pd_target *t)
{
	if (t->type == PD_DOM_SYSTEM) {
		fprintf(stderr, "Could not find service \"%s\" in domain for system\n", t->label);
	} else {
		fprintf(stderr, "Could not find service \"%s\" in domain for uid: %ld\n", t->label, t->handle);
	}
}

static long long
pd_job_int(launch_data_t job, const char *key, long long dflt)
{
	launch_data_t v = launch_data_dict_lookup(job, key);
	if (v && launch_data_get_type(v) == LAUNCH_DATA_INTEGER) {
		return launch_data_get_integer(v);
	}
	return dflt;
}

static bool
pd_job_bool(launch_data_t job, const char *key, bool dflt)
{
	launch_data_t v = launch_data_dict_lookup(job, key);
	if (v && launch_data_get_type(v) == LAUNCH_DATA_BOOL) {
		return launch_data_get_bool(v);
	}
	return dflt;
}

static const char *
pd_job_str(launch_data_t job, const char *key)
{
	launch_data_t v = launch_data_dict_lookup(job, key);
	if (v && launch_data_get_type(v) == LAUNCH_DATA_STRING) {
		return launch_data_get_string(v);
	}
	return NULL;
}

// ---- overrides database (enable, disable, print-disabled)

static char *
pd_overrides_path(void)
{
	char *path = NULL;
	if (vproc_swap_string(NULL, VPROC_GSK_JOB_OVERRIDES_DB, NULL, &path) == NULL && path) {
		return path;
	}
	if (geteuid() != 0) {
		return NULL;
	}
	// same database the boot-time loader reads for the system domain
	mkdir("/var/db", 0755);
	mkdir("/var/db/launchd", 0755);
	mkdir("/var/db/launchd/org.puredarwin.launchd", 0755);
	return strdup("/var/db/launchd/org.puredarwin.launchd/overrides.plist");
}

static CFMutableDictionaryRef
pd_overrides_load(const char *path)
{
	CFMutableDictionaryRef db = NULL;
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), false);
	CFReadStreamRef rs = url ? CFReadStreamCreateWithFile(NULL, url) : NULL;
	if (rs && CFReadStreamOpen(rs)) {
		CFPropertyListRef pl = CFPropertyListCreateWithStream(NULL, rs, 0,
			kCFPropertyListMutableContainersAndLeaves, NULL, NULL);
		if (pl && CFGetTypeID(pl) == CFDictionaryGetTypeID()) {
			db = (CFMutableDictionaryRef)pl;
		} else if (pl) {
			CFRelease(pl);
		}
		CFReadStreamClose(rs);
	}
	if (rs) {
		CFRelease(rs);
	}
	if (url) {
		CFRelease(url);
	}
	if (db == NULL) {
		db = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
	}
	return db;
}

static int
pd_overrides_store(const char *path, CFDictionaryRef db)
{
	CFDataRef data = CFPropertyListCreateData(NULL, db, kCFPropertyListXMLFormat_v1_0, 0, NULL);
	if (data == NULL) {
		return EIO;
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_EXLOCK, 0644);
	int err = 0;
	if (fd < 0) {
		err = errno;
	} else {
		if (write(fd, CFDataGetBytePtr(data), (size_t)CFDataGetLength(data)) != CFDataGetLength(data)) {
			err = errno ? errno : EIO;
		}
		close(fd);
	}
	CFRelease(data);
	return err;
}

static int
pd_set_disabled(const struct pd_target *t, bool disabled)
{
	char *path = pd_overrides_path();
	if (path == NULL) {
		return PD_ENOTSUP_DOMAIN;
	}
	// every parent directory, the database may not exist yet
	for (char *p = path + 1; (p = strchr(p, '/')) != NULL; p++) {
		*p = '\0';
		mkdir(path, 0755);
		*p = '/';
	}
	CFMutableDictionaryRef db = pd_overrides_load(path);
	CFStringRef label = CFStringCreateWithCString(NULL, t->label, kCFStringEncodingUTF8);
	CFMutableDictionaryRef entry = CFDictionaryCreateMutable(NULL, 0,
		&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionaryRef old = CFDictionaryGetValue(db, label);
	if (old && CFGetTypeID(old) == CFDictionaryGetTypeID()) {
		CFRelease(entry);
		entry = CFDictionaryCreateMutableCopy(NULL, 0, old);
	}
	CFDictionarySetValue(entry, CFSTR(LAUNCH_JOBKEY_DISABLED), disabled ? kCFBooleanTrue : kCFBooleanFalse);
	CFDictionarySetValue(db, label, entry);
	int err = pd_overrides_store(path, db);
	CFRelease(entry);
	CFRelease(label);
	CFRelease(db);
	free(path);
	return err;
}

static void
pd_print_disabled_entry(const void *key, const void *value, void *ctx)
{
	(void)ctx;
	if (CFGetTypeID(key) != CFStringGetTypeID() || CFGetTypeID(value) != CFDictionaryGetTypeID()) {
		return;
	}
	CFBooleanRef d = CFDictionaryGetValue(value, CFSTR(LAUNCH_JOBKEY_DISABLED));
	if (d == NULL) {
		return;
	}
	char label[256];
	if (!CFStringGetCString(key, label, sizeof(label), kCFStringEncodingUTF8)) {
		return;
	}
	printf("\t\t\"%s\" => %s\n", label, CFBooleanGetValue(d) ? "disabled" : "enabled");
}

static void
pd_print_disabled_block(const char *indent_open)
{
	char *path = pd_overrides_path();
	CFMutableDictionaryRef db = path ? pd_overrides_load(path) : NULL;
	printf("%sdisabled services = {\n", indent_open);
	if (db) {
		CFDictionaryApplyFunction(db, pd_print_disabled_entry, NULL);
		CFRelease(db);
	}
	printf("%s}\n", indent_open);
	free(path);
}

// ---- print

static void
pd_print_string_array(const char *name, launch_data_t arr)
{
	printf("\t%s = {\n", name);
	for (size_t i = 0; arr && i < launch_data_array_get_count(arr); i++) {
		launch_data_t s = launch_data_array_get_index(arr, i);
		if (launch_data_get_type(s) == LAUNCH_DATA_STRING) {
			printf("\t\t%s\n", launch_data_get_string(s));
		}
	}
	printf("\t}\n\n");
}

struct pd_print_ctx {
	pid_t pid;
	int count;
};

static void
pd_print_endpoint(launch_data_t v, const char *name, void *ctxp)
{
	struct pd_print_ctx *ctx = ctxp;
	(void)v;
	printf("\t\t\"%s\" = {\n", name);
	printf("\t\t\tactive = %d\n", ctx->pid > 0);
	printf("\t\t\tmanaged = 1\n");
	printf("\t\t}\n");
	ctx->count++;
}

static void
pd_print_socket(launch_data_t v, const char *name, void *ctxp)
{
	(void)ctxp;
	printf("\t\t\"%s\" = {\n", name);
	printf("\t\t\tsockets = {\n");
	for (size_t i = 0; launch_data_get_type(v) == LAUNCH_DATA_ARRAY && i < launch_data_array_get_count(v); i++) {
		launch_data_t fd = launch_data_array_get_index(v, i);
		if (launch_data_get_type(fd) == LAUNCH_DATA_FD) {
			printf("\t\t\t\t%d\n", launch_data_get_fd(fd));
		}
	}
	printf("\t\t\t}\n");
	printf("\t\t}\n");
}

static void
pd_print_service(const struct pd_target *t, launch_data_t job)
{
	long long pid = pd_job_int(job, LAUNCH_JOBKEY_PID, 0);
	launch_data_t les = launch_data_dict_lookup(job, LAUNCH_JOBKEY_LASTEXITSTATUS);
	const char *program = pd_job_str(job, LAUNCH_JOBKEY_PROGRAM);
	launch_data_t args = launch_data_dict_lookup(job, LAUNCH_JOBKEY_PROGRAMARGUMENTS);
	bool ondemand = pd_job_bool(job, LAUNCH_JOBKEY_ONDEMAND, true);
	const char *s;

	printf("%s/%s = {\n", t->domain, t->label);
	printf("\ttype = %s\n", t->type == PD_DOM_SYSTEM ? "LaunchDaemon" : "LaunchAgent");
	printf("\tstate = %s\n\n", pid > 0 ? "running" : "not running");
	if (program == NULL && args && launch_data_array_get_count(args) > 0) {
		program = launch_data_get_string(launch_data_array_get_index(args, 0));
	}
	if (program) {
		printf("\tprogram = %s\n", program);
	}
	if (args) {
		pd_print_string_array("arguments", args);
	}
	if ((s = pd_job_str(job, LAUNCH_JOBKEY_STANDARDINPATH))) {
		printf("\tstdin path = %s\n", s);
	}
	if ((s = pd_job_str(job, LAUNCH_JOBKEY_STANDARDOUTPATH))) {
		printf("\tstdout path = %s\n", s);
	}
	if ((s = pd_job_str(job, LAUNCH_JOBKEY_STANDARDERRORPATH))) {
		printf("\tstderr path = %s\n", s);
	}
	printf("\tdomain = %s\n", t->domain);
	if (pid > 0) {
		printf("\tpid = %lld\n", pid);
	}
	if (les && launch_data_get_type(les) == LAUNCH_DATA_INTEGER) {
		printf("\tlast exit code = %lld\n", launch_data_get_integer(les));
	} else {
		printf("\tlast exit code = (never exited)\n");
	}

	struct pd_print_ctx ctx = { (pid_t)pid, 0 };
	launch_data_t mach = launch_data_dict_lookup(job, LAUNCH_JOBKEY_MACHSERVICES);
	if (mach && launch_data_get_type(mach) == LAUNCH_DATA_DICTIONARY) {
		printf("\n\tendpoints = {\n");
		launch_data_dict_iterate(mach, pd_print_endpoint, &ctx);
		printf("\t}\n");
	}
	launch_data_t socks = launch_data_dict_lookup(job, LAUNCH_JOBKEY_SOCKETS);
	if (socks && launch_data_get_type(socks) == LAUNCH_DATA_DICTIONARY) {
		printf("\n\tsockets = {\n");
		launch_data_dict_iterate(socks, pd_print_socket, NULL);
		printf("\t}\n");
	}

	printf("\n\tproperties =");
	const char *sep = " ";
	if (!ondemand) {
		printf("%skeepalive", sep);
		sep = " | ";
	}
	if (launch_data_dict_lookup(job, LAUNCH_JOBKEY_INETDCOMPATIBILITY)) {
		printf("%sinetd-compatible", sep);
		sep = " | ";
	}
	if (pd_job_bool(job, LAUNCH_JOBKEY_ENABLETRANSACTIONS, false)) {
		printf("%ssupports transactions", sep);
	}
	printf("\n}\n");
}

struct pd_domain_ctx {
	int services;
	int active;
	launch_data_t endpoints;
};

static void
pd_domain_service_line(launch_data_t job, const char *label, void *ctxp)
{
	struct pd_domain_ctx *ctx = ctxp;
	if (launch_data_get_type(job) != LAUNCH_DATA_DICTIONARY) {
		return;
	}
	long long pid = pd_job_int(job, LAUNCH_JOBKEY_PID, 0);
	launch_data_t les = launch_data_dict_lookup(job, LAUNCH_JOBKEY_LASTEXITSTATUS);
	char status[16] = "-";
	if (les && launch_data_get_type(les) == LAUNCH_DATA_INTEGER) {
		int st = (int)launch_data_get_integer(les);
		snprintf(status, sizeof(status), "%d", WIFEXITED(st) ? WEXITSTATUS(st) : st);
	}
	printf("\t\t%8lld %6s \t%s\n", pid, status, label);
	ctx->services++;
	if (pid > 0) {
		ctx->active++;
	}
}

struct pd_ep_ctx {
	pid_t pid;
};

static void
pd_domain_endpoint_line(launch_data_t v, const char *name, void *ctxp)
{
	struct pd_ep_ctx *ctx = ctxp;
	(void)v;
	printf("\t\t%8s    M   %s   %s\n", "", ctx->pid > 0 ? "A" : "D", name);
}

static void
pd_domain_endpoints(launch_data_t job, const char *label, void *ctxp)
{
	(void)label;
	(void)ctxp;
	if (launch_data_get_type(job) != LAUNCH_DATA_DICTIONARY) {
		return;
	}
	launch_data_t mach = launch_data_dict_lookup(job, LAUNCH_JOBKEY_MACHSERVICES);
	if (mach && launch_data_get_type(mach) == LAUNCH_DATA_DICTIONARY) {
		struct pd_ep_ctx ep = { (pid_t)pd_job_int(job, LAUNCH_JOBKEY_PID, 0) };
		launch_data_dict_iterate(mach, pd_domain_endpoint_line, &ep);
	}
}

static int
pd_print_domain(const struct pd_target *t)
{
	launch_data_t msg = launch_data_new_string(LAUNCH_KEY_GETJOBS);
	launch_data_t jobs = launch_msg(msg);
	launch_data_free(msg);
	int e = pd_resp_errno(jobs);
	if (e != 0 || launch_data_get_type(jobs) != LAUNCH_DATA_DICTIONARY) {
		if (jobs) {
			launch_data_free(jobs);
		}
		return e ? e : PD_ENOTSUP_DOMAIN;
	}

	char *mgr = NULL;
	(void)vproc_swap_string(NULL, VPROC_GSK_MGR_NAME, NULL, &mgr);
	int64_t mpid = 0;
	(void)vproc_swap_integer(NULL, VPROC_GSK_MGR_PID, NULL, &mpid);

	printf("%s = {\n", t->domain);
	printf("\ttype = %s\n", pd_type_names[t->type]);
	printf("\thandle = %ld\n", t->handle);
	printf("\tservice count = %zu\n", launch_data_dict_get_count(jobs));
	printf("\tcreator = launchd[%lld]\n", (long long)mpid);
	if (t->type != PD_DOM_SYSTEM && mgr) {
		printf("\tsession = %s\n", mgr);
	}
	printf("\n\tservices = {\n");
	struct pd_domain_ctx ctx = { 0, 0, NULL };
	launch_data_dict_iterate(jobs, pd_domain_service_line, &ctx);
	printf("\t}\n\n");
	printf("\tendpoints = {\n");
	launch_data_dict_iterate(jobs, pd_domain_endpoints, NULL);
	printf("\t}\n\n");
	pd_print_disabled_block("\t");
	printf("\n\tactive service count = %d\n", ctx.active);
	printf("}\n");
	free(mgr);
	launch_data_free(jobs);
	return 0;
}

// ---- subcommands

static int
pd_fail(const char *what, int err)
{
	fprintf(stderr, "%s: %d: %s\n", what, err, pd_error_string(err));
	return err;
}

static int
pd_cmd_print(int argc, char *const argv[])
{
	struct pd_target t;
	if (argc != 2 || !pd_target_parse(argv[1], &t)) {
		return pd_target_usage("print", "<domain-target> | <service-target>");
	}
	int err = pd_domain_enter(&t);
	if (err) {
		return pd_fail("Could not print domain", err);
	}
	if (t.label == NULL) {
		err = pd_print_domain(&t);
		return err ? pd_fail("Could not print domain", err) : 0;
	}
	launch_data_t job = pd_get_job(t.label, &err);
	if (job == NULL) {
		if (err == PD_ESRCH_SERVICE) {
			pd_not_found(&t);
			return err;
		}
		return pd_fail("Could not print service", err);
	}
	pd_print_service(&t, job);
	launch_data_free(job);
	return 0;
}

static int
pd_cmd_print_disabled(int argc, char *const argv[])
{
	struct pd_target t;
	if (argc != 2 || !pd_target_parse(argv[1], &t) || t.label) {
		return pd_target_usage("print-disabled", "<domain-target>");
	}
	int err = pd_domain_enter(&t);
	if (err) {
		return pd_fail("Could not print disabled services", err);
	}
	pd_print_disabled_block("");
	return 0;
}

// Loads plists through the legacy loader, which knows Disabled and sessions
static int
pd_load_paths(const struct pd_target *t, bool load, int npaths, char *const paths[])
{
	char **av = calloc((size_t)npaths + 4, sizeof(char *));
	int ac = 0;
	av[ac++] = load ? "load" : "unload";
	if (t->type == PD_DOM_GUI) {
		av[ac++] = "-S";
		av[ac++] = VPROCMGR_SESSION_AQUA;
	} else if (t->type == PD_DOM_USER) {
		av[ac++] = "-S";
		av[ac++] = VPROCMGR_SESSION_BACKGROUND;
	}
	for (int i = 0; i < npaths; i++) {
		av[ac++] = paths[i];
	}
	av[ac] = NULL;
	launchctl_job_error = 0;
	launchctl_jobs_submitted = 0;
	int r = launchctl_legacy_load(ac, av);
	free(av);
	// macOS answers 5 for any service it would not take, the reason is logged above
	if (!load) {
		return r ? EIO : 0;
	}
	if ((r && npaths > 0 && paths[0][0] != '-') || launchctl_job_error || (npaths > 0 && paths[0][0] != '-' && launchctl_jobs_submitted == 0)) {
		return EIO;
	}
	return 0;
}

static int
pd_cmd_bootstrap(int argc, char *const argv[])
{
	struct pd_target t;
	if (argc < 2 || !pd_target_parse(argv[1], &t) || t.label || (argc < 3 && t.type == PD_DOM_SYSTEM)) {
		fprintf(stderr, "Usage: launchctl bootstrap <domain-target> [service-path, service-path2, ...]\n");
		return PD_EUSAGE;
	}
	int err = pd_domain_enter_mode(&t, true);
	if (err == 0 && argc < 3) {
		// the whole domain: every LaunchAgent its session may run
		char *all[] = { "-D", "all" };
		err = pd_load_paths(&t, true, 2, all);
	} else if (err == 0) {
		err = pd_load_paths(&t, true, argc - 2, argv + 2);
	}
	return err ? pd_fail("Bootstrap failed", err) : 0;
}

static int
pd_cmd_bootout(int argc, char *const argv[])
{
	struct pd_target t;
	if (argc < 2 || !pd_target_parse(argv[1], &t) || (t.label && argc > 2)) {
		fprintf(stderr, "Usage: launchctl bootout <domain-target> [service-path1, service-path2, ...] | <service-target>\n");
		return PD_EUSAGE;
	}
	int err = pd_domain_enter(&t);
	if (err == 0) {
		if (t.label) {
			launch_data_t resp = pd_msg_label(LAUNCH_KEY_REMOVEJOB, t.label);
			err = pd_resp_errno(resp);
			if (resp) {
				launch_data_free(resp);
			}
		} else if (argc > 2) {
			err = pd_load_paths(&t, false, argc - 2, argv + 2);
		} else {
			err = PD_ENOTSUP_DOMAIN;
		}
	}
	return err ? pd_fail("Boot-out failed", err) : 0;
}

static int
pd_cmd_enable_disable(int argc, char *const argv[])
{
	bool disable = strcmp(argv[0], "disable") == 0;
	struct pd_target t;
	if (argc != 2 || !pd_target_parse(argv[1], &t) || t.label == NULL) {
		return pd_target_usage(argv[0], "<service-target>");
	}
	int err = pd_domain_enter(&t);
	if (err == 0) {
		err = pd_set_disabled(&t, disable);
	}
	if (err) {
		fprintf(stderr, "Could not %s service: %d: %s\n", disable ? "disable" : "enable", err, pd_error_string(err));
	}
	return err;
}

static pid_t
pd_job_pid(const char *label)
{
	int err;
	launch_data_t job = pd_get_job(label, &err);
	if (job == NULL) {
		return -1;
	}
	pid_t p = (pid_t)pd_job_int(job, LAUNCH_JOBKEY_PID, 0);
	launch_data_free(job);
	return p;
}

static int
pd_cmd_kickstart(int argc, char *const argv[])
{
	bool kill_first = false, print_pid = false;
	int i = 1;
	for (; i < argc && argv[i][0] == '-'; i++) {
		for (const char *f = argv[i] + 1; *f; f++) {
			if (*f == 'k') {
				kill_first = true;
			} else if (*f == 'p') {
				print_pid = true;
			}
		}
	}
	struct pd_target t;
	if (i != argc - 1 || !pd_target_parse(argv[i], &t) || t.label == NULL) {
		return pd_target_usage("kickstart", "[-kp] <service-target>");
	}
	int err = pd_domain_enter(&t);
	if (err) {
		return pd_fail("Could not kickstart service", err);
	}
	pid_t old = pd_job_pid(t.label);
	if (old < 0) {
		pd_not_found(&t);
		return PD_ESRCH_SERVICE;
	}
	if (old > 0 && kill_first) {
		(void)_vproc_send_signal_by_label(t.label, SIGKILL);
		for (int n = 0; n < 200 && pd_job_pid(t.label) == old; n++) {
			usleep(10000);
		}
	}
	pid_t pid = 0;
	if (pd_job_pid(t.label) <= 0) {
		if (_vproc_kickstart_by_label(t.label, &pid, NULL, NULL, 0) != NULL) {
			launch_data_t resp = pd_msg_label(LAUNCH_KEY_STARTJOB, t.label);
			err = pd_resp_errno(resp);
			if (resp) {
				launch_data_free(resp);
			}
			if (err) {
				fprintf(stderr, "Could not kickstart service \"%s\": %d: %s\n", t.label, err, pd_error_string(err));
				return err;
			}
			pid = pd_job_pid(t.label);
		}
	} else {
		pid = pd_job_pid(t.label);
	}
	if (print_pid) {
		printf("service spawned with pid: %d\n", pid);
	}
	return 0;
}

static int
pd_signal_number(const char *s)
{
	char *end;
	long n = strtol(s, &end, 10);
	if (*end == '\0' && n > 0 && n < NSIG) {
		return (int)n;
	}
	if (strncasecmp(s, "SIG", 3) == 0) {
		s += 3;
	}
	for (int i = 1; i < NSIG; i++) {
		if (strcasecmp(s, sys_signame[i]) == 0) {
			return i;
		}
	}
	return -1;
}

static int
pd_cmd_kill(int argc, char *const argv[])
{
	struct pd_target t;
	int sig;
	if (argc != 3 || (sig = pd_signal_number(argv[1])) < 0 || !pd_target_parse(argv[2], &t) || t.label == NULL) {
		fprintf(stderr, "Usage: launchctl kill <signal-number|signal-name> <service-target>\n");
		return PD_EUSAGE;
	}
	int err = pd_domain_enter(&t);
	if (err) {
		return pd_fail("Could not kill service", err);
	}
	if (pd_job_pid(t.label) < 0) {
		fprintf(stderr, "Could not find service \"%s\" in domain for port\n", t.label);
		return PD_ESRCH_SERVICE;
	}
	if (_vproc_send_signal_by_label(t.label, sig) != NULL) {
		return pd_fail("Could not kill service", ESRCH);
	}
	return 0;
}

// launchd records why it started the job, older launchds get a guess
static int
pd_cmd_blame(int argc, char *const argv[])
{
	struct pd_target t;
	if (argc != 2 || !pd_target_parse(argv[1], &t) || t.label == NULL) {
		return pd_target_usage("blame", "<service-target>");
	}
	int err = pd_domain_enter(&t);
	if (err) {
		return pd_fail("Could not blame service", err);
	}
	launch_data_t job = pd_get_job(t.label, &err);
	if (job == NULL) {
		pd_not_found(&t);
		return err;
	}
	long long pid = pd_job_int(job, LAUNCH_JOBKEY_PID, 0);
	const char *why = pd_job_str(job, LAUNCH_JOBKEY_PRIVATE_START_REASON);
	if (pid <= 0) {
		printf("(not running)\n");
	} else if (why) {
		printf("%s\n", why);
	} else if (!pd_job_bool(job, LAUNCH_JOBKEY_ONDEMAND, true)) {
		printf("speculative\n");
	} else if (launch_data_dict_lookup(job, LAUNCH_JOBKEY_SOCKETS)) {
		printf("ipc (socket)\n");
	} else if (launch_data_dict_lookup(job, LAUNCH_JOBKEY_MACHSERVICES)) {
		printf("ipc (mach)\n");
	} else {
		printf("speculative\n");
	}
	launch_data_free(job);
	return 0;
}

static int
pd_cmd_error(int argc, char *const argv[])
{
	if (argc != 2) {
		fprintf(stderr, "Usage: launchctl error <code>\n");
		return PD_EUSAGE;
	}
	int code = atoi(argv[1]);
	printf("%d: %s\n", code, pd_error_string(code));
	return 0;
}

static int
pd_cmd_version(int argc, char *const argv[])
{
	(void)argc;
	(void)argv;
	printf("%s\n", pd_launchctl_version_string());
	return 0;
}

static int
pd_cmd_variant(int argc, char *const argv[])
{
	(void)argc;
	(void)argv;
	printf("RELEASE\n");
	return 0;
}

static const struct {
	const char *name;
	int (*func)(int argc, char *const argv[]);
	const char *desc;
} pd_domain_cmds[] = {
	{ "bootstrap", pd_cmd_bootstrap, "Bootstraps a domain or a service into a domain." },
	{ "bootout", pd_cmd_bootout, "Tears down a domain or removes a service from a domain." },
	{ "enable", pd_cmd_enable_disable, "Enables an existing service." },
	{ "disable", pd_cmd_enable_disable, "Disables an existing service." },
	{ "kickstart", pd_cmd_kickstart, "Forces an existing service to start." },
	{ "kill", pd_cmd_kill, "Sends a signal to the service instance." },
	{ "blame", pd_cmd_blame, "Prints the reason a service is running." },
	{ "print", pd_cmd_print, "Prints a description of a domain or service." },
	{ "print-disabled", pd_cmd_print_disabled, "Prints which services are disabled." },
	{ "error", pd_cmd_error, "Prints a description of an error." },
	{ "variant", pd_cmd_variant, "Prints the launchd variant." },
	{ "version", pd_cmd_version, "Prints the launchd version." },
};

// Legacy forms keep working: bootstrap -S, kill <sig> <label>
static bool
pd_is_legacy_form(int argc, char *const argv[])
{
	if (strcmp(argv[0], "bootstrap") == 0) {
		return argc < 2 || argv[1][0] == '-';
	}
	if (strcmp(argv[0], "kill") == 0) {
		return argc == 3 && strchr(argv[2], '/') == NULL;
	}
	return false;
}

bool
launchctl_domain_demux(int argc, char *const argv[], int *result)
{
	if (pd_is_legacy_form(argc, argv)) {
		return false;
	}
	for (size_t i = 0; i < sizeof(pd_domain_cmds) / sizeof(pd_domain_cmds[0]); i++) {
		if (strcmp(pd_domain_cmds[i].name, argv[0]) == 0) {
			*result = pd_domain_cmds[i].func(argc, argv);
			return true;
		}
	}
	return false;
}

void
launchctl_domain_help(void)
{
	for (size_t i = 0; i < sizeof(pd_domain_cmds) / sizeof(pd_domain_cmds[0]); i++) {
		fprintf(stdout, "\t%-15s %s\n", pd_domain_cmds[i].name, pd_domain_cmds[i].desc);
	}
}
