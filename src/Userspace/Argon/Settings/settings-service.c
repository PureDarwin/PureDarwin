// settings-service.c - the root helper that changes system-wide settings for Settings
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// launchd starts this as root for one client (Info.plist asks for _RoleAccount root, launchd/pd_role_root.c).
// Nobody is trusted for who they are, so the service trusts one thing: an authorization an administrator granted
// with a password for PDSYS_RIGHT, which pdauthd alone decides. With it the service does one operation:
//
//   set <file> <key> <value>   sets KEY=value in a system preferences file, where the file and the key are one
//                              row of the table below and the value passes that row's check. The value that
//                              means the default removes the line instead. Any other file or key is refused
//                              (EPERM) whatever the authorization says.
//
// The files are KEY=value lines that shell scripts read (argon-session). The new contents are built under a hidden
// name in the same folder, then renamed over the old file, so a failure leaves the old one. The folder must be a
// real directory only root can change, the file a regular file or absent, and nothing is followed through a link.

#include <Security/Authorization.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xpc/xpc.h>

#include "pdsys.h"

#define MAX_FILE 65536
#define MAX_VALUE 128

// ---- what may be set ----

// GPU= for argon-session: auto (the default), soft, virpipe, a vendor:device pair or a render node
static int
gpu_ok(const char *v)
{
	unsigned n;
	char tail;

	if (strcmp(v, "auto") == 0 || strcmp(v, "soft") == 0 || strcmp(v, "virpipe") == 0)
		return 1;
	if (strlen(v) == 9 && v[4] == ':') {
		for (int i = 0; i < 9; i++)
			if (i != 4 && !((v[i] >= '0' && v[i] <= '9') || (v[i] >= 'a' && v[i] <= 'f')))
				return 0;
		return 1;
	}
	if (strncmp(v, "/dev/dri/renderD", 16) == 0 && strlen(v) <= 19 && v[16] >= '1' && v[16] <= '9' &&
	    sscanf(v + 16, "%u%c", &n, &tail) == 1 && n >= 128 && n <= 255)
		return 1;
	return 0;
}

// POINTER_SPEED= for neuswc: a plain decimal from 0.1 to 10, 1 is the default
static int
speed_ok(const char *v)
{
	char *end;
	double d;

	if (*v == 0 || strlen(v) > 8 || strspn(v, "0123456789.") != strlen(v))
		return 0;
	d = strtod(v, &end);
	return *end == 0 && d >= 0.1 && d <= 10.0;
}

// a display mode for displaymode: WIDTHxHEIGHT@MILLIHZ, digits only around the x and the @
static int
display_mode_ok(const char *v)
{
	unsigned w, h, mhz;
	char tail;

	return strlen(v) <= 24 && strspn(v, "0123456789x@") == strlen(v) &&
	    sscanf(v, "%ux%u@%u%c", &w, &h, &mhz, &tail) == 3 && w > 0 && h > 0 && w <= 16384 && h <= 16384 &&
	    mhz > 0 && mhz <= 1000000;
}

// a display key as displaymode files it: MFG-pppp-ssssssss from the EDID, or driver:connector
static int
display_key_ok(const char *k)
{
	return *k != 0 && strlen(k) < 64 &&
	    strspn(k, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789:-_") == strlen(k);
}

// an IANA time zone name under /var/db/timezone/zoneinfo, no traversal
static int
tz_ok(const char *v)
{
	char path[PATH_MAX];
	struct stat st;

	if (*v == 0 || *v == '/' || strlen(v) > 64 || strstr(v, "..") != NULL)
		return 0;
	if (strspn(v, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_/+.-") != strlen(v))
		return 0;
	snprintf(path, sizeof(path), "/var/db/timezone/zoneinfo/%s", v);
	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

// what pdpowerd does at a press of the power button
static int
power_ok(const char *v)
{
	return strcmp(v, "ask") == 0 || strcmp(v, "shutdown") == 0 || strcmp(v, "nothing") == 0;
}

static int save_power(const char *key, const char *value);
static int save_display_mode(const char *key, const char *value);
static int save_timezone(const char *key, const char *value);

static const struct pref {
	const char *file;
	const char *key;	// NULL: any key display_key_ok takes
	const char *fallback; // the value that removes the line
	int (*valid)(const char *value);
	int (*set)(const char *key, const char *value);	// in place of a KEY=value line
} prefs[] = {
	{ "/Library/Preferences/org.puredarwin.argon.conf", "GPU", "auto", gpu_ok, NULL },
	{ "/Library/Preferences/org.puredarwin.argon.conf", "POINTER_SPEED", "1", speed_ok, NULL },
	{ "/Library/Preferences/org.puredarwin.displaymode.plist", NULL, "", display_mode_ok, save_display_mode },
	{ "/Library/Preferences/org.puredarwin.power.plist", "PowerButton", "", power_ok, save_power },
	{ "/etc/localtime", "TZ", "", tz_ok, save_timezone },
};

static const struct pref *
find_pref(const char *file, const char *key)
{
	for (size_t i = 0; i < sizeof(prefs) / sizeof(prefs[0]); i++)
		if (strcmp(prefs[i].file, file) == 0 &&
		    (prefs[i].key != NULL ? strcmp(prefs[i].key, key) == 0 : display_key_ok(key)))
			return &prefs[i];
	return NULL;
}

// a tool that writes a plist, run with fixed arguments and no environment
static int
run_tool(char *const argv[])
{
	char *envp[] = { "PATH=/usr/bin:/bin:/usr/sbin:/sbin", "HOME=/var/root", NULL };
	pid_t pid;
	int status;

	if (posix_spawn(&pid, argv[0], NULL, NULL, argv, envp) != 0)
		return ENOENT;
	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return errno;
	return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : EIO;
}

// the display mode plist belongs to displaymode, which writes it
static int
save_display_mode(const char *key, const char *value)
{
	return run_tool((char *[]){ "/usr/sbin/displaymode", "save", (char *)key, (char *)value, NULL });
}

static int
save_power(const char *key, const char *value)
{
	return run_tool((char *[]){ "/usr/bin/defaults", "write", "/Library/Preferences/org.puredarwin.power", (char *)key,
	    "-string", (char *)value, NULL });
}

// atomically repoint /etc/localtime at /var/db/timezone/zoneinfo/<value>
static int
save_timezone(const char *key, const char *value)
{
	char target[PATH_MAX], temp[NAME_MAX + 1];
	int dfd, err = 0;

	(void)key;
	snprintf(target, sizeof(target), "/var/db/timezone/zoneinfo/%s", value);
	if ((dfd = open("/etc", O_RDONLY | O_DIRECTORY | O_NOFOLLOW)) < 0)
		return errno;
	struct stat st;
	if (fstat(dfd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022) != 0) {
		close(dfd);
		return EPERM;
	}
	snprintf(temp, sizeof(temp), ".localtime.%d", (int)getpid());
	unlinkat(dfd, temp, 0);
	if (symlinkat(target, dfd, temp) != 0)
		err = errno;
	else if (renameat(dfd, temp, dfd, "localtime") != 0) {
		err = errno;
		unlinkat(dfd, temp, 0);
	}
	close(dfd);
	return err;
}

// ---- the write ----

// the folder of a table path, made if missing, as a descriptor when only root can change it
static int
open_folder(const char *path)
{
	char dir[PATH_MAX];
	const char *slash = strrchr(path, '/');
	struct stat st;
	int fd;

	snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
	if ((fd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW)) < 0 && errno == ENOENT) {
		if (mkdir(dir, 0755) != 0 && errno != EEXIST)
			return -errno;
		fd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
	}
	if (fd < 0)
		return -errno;
	if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022) != 0) {
		close(fd);
		return -EPERM;
	}
	return fd;
}

static int
write_all(int fd, const char *buf, size_t n)
{
	while (n > 0) {
		ssize_t w = write(fd, buf, n);

		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return errno ? errno : EIO;
		buf += w;
		n -= (size_t)w;
	}
	return 0;
}

static int
set_pref(const struct pref *p, const char *value)
{
	const char *name = strrchr(p->file, '/') + 1;
	static char old[MAX_FILE + 1], out[MAX_FILE + MAX_VALUE + 64];
	char temp[NAME_MAX + 1];
	size_t klen = strlen(p->key), olen = 0, n = 0;
	struct stat st;
	int dfd, fd, err = 0;

	if ((dfd = open_folder(p->file)) < 0)
		return -dfd;
	// what is there now, kept apart from this key's lines
	if ((fd = openat(dfd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK)) >= 0) {
		if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > MAX_FILE)
			err = EFTYPE;
		while (err == 0) {
			ssize_t r = read(fd, old + olen, MAX_FILE - olen);

			if (r < 0 && errno == EINTR)
				continue;
			if (r < 0)
				err = errno;
			if (r <= 0)
				break;
			olen += (size_t)r;
		}
		close(fd);
	} else if (errno != ENOENT) {
		err = errno;
	}
	if (err != 0) {
		close(dfd);
		return err;
	}
	old[olen] = 0;
	for (char *line = old, *next; line < old + olen; line = next) {
		char *nl = memchr(line, '\n', (size_t)(old + olen - line));
		size_t len = nl ? (size_t)(nl - line) : (size_t)(old + olen - line);

		next = line + len + 1;
		if (len == 0 || (len > klen && strncmp(line, p->key, klen) == 0 && line[klen] == '='))
			continue;
		memcpy(out + n, line, len);
		n += len;
		out[n++] = '\n';
	}
	if (strcmp(value, p->fallback) != 0)
		n += (size_t)snprintf(out + n, sizeof(out) - n, "%s=%s\n", p->key, value);

	if (n == 0) {
		err = unlinkat(dfd, name, 0) == 0 || errno == ENOENT ? 0 : errno;
		close(dfd);
		return err;
	}
	snprintf(temp, sizeof(temp), ".%s.pdsettings", name);
	unlinkat(dfd, temp, 0);
	if ((fd = openat(dfd, temp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644)) < 0) {
		err = errno;
		close(dfd);
		return err;
	}
	err = write_all(fd, out, n);
	if (err == 0 && (fchown(fd, 0, 0) != 0 || fchmod(fd, 0644) != 0 || fsync(fd) != 0))
		err = errno;
	close(fd);
	if (err == 0 && renameat(dfd, temp, dfd, name) != 0)
		err = errno;
	if (err != 0)
		unlinkat(dfd, temp, 0);
	close(dfd);
	return err;
}

// ---- the service ----

// 0 when the form carries an authorization an administrator granted for the right
static OSStatus
authorized(const unsigned char *bytes, size_t len)
{
	AuthorizationExternalForm form;
	AuthorizationRef ref = NULL;
	AuthorizationItem item = { PDSYS_RIGHT, 0, NULL, 0 };
	AuthorizationRights rights = { 1, &item };

	if (bytes == NULL || len != sizeof(form))
		return errAuthorizationInvalidRef;
	memcpy(&form, bytes, sizeof(form));
	OSStatus status = AuthorizationCreateFromExternalForm(&form, &ref);
	memset(&form, 0, sizeof(form));
	if (status != errAuthorizationSuccess)
		return status;
	status = AuthorizationCopyRights(ref, &rights, NULL, kAuthorizationFlagDefaults, NULL);
	AuthorizationFree(ref, kAuthorizationFlagDefaults);
	return status;
}

struct job {
	xpc_connection_t peer;
	xpc_object_t reply;
	audit_token_t token;
	unsigned char form[sizeof(AuthorizationExternalForm)];
	size_t formlen;
	char op[16], file[PATH_MAX], key[64], value[MAX_VALUE + 1];
};

// what was asked, by whom and what came of it: one line each in a file only root reads, anything not printable
// shown as ?
static void
record(const struct job *j, uid_t uid, pid_t pid, OSStatus auth, int err)
{
	char line[PATH_MAX + 256];
	int n = snprintf(line, sizeof(line), "uid %u pid %d %s auth %d errno %d %s %s=%s\n", uid, pid, j->op,
	    (int)auth, err, j->file, j->key, j->value);
	int fd = open("/var/log/pdsettings.log", O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW, 0600);

	if (n < 0 || fd < 0)
		return;
	if ((size_t)n >= sizeof(line))
		n = (int)sizeof(line) - 1;
	for (int i = 0; i < n - 1; i++)
		if ((unsigned char)line[i] < 0x20 || line[i] == 0x7f)
			line[i] = '?';
	(void)!write(fd, line, (size_t)n);
	close(fd);
}

static void
handle(struct job *j)
{
	int err = EPERM;
	uid_t uid = (uid_t)j->token.val[1];
	pid_t pid = (pid_t)j->token.val[5];
	const struct pref *p = strcmp(j->op, "set") == 0 ? find_pref(j->file, j->key) : NULL;
	OSStatus auth = errAuthorizationInvalidRef;

	// what is not in the table is refused before anyone is asked, a value that fails its check likewise
	if (p == NULL)
		err = EPERM;
	else if (!p->valid(j->value))
		err = EINVAL;
	else if ((auth = pid > 0 ? authorized(j->form, j->formlen) : errAuthorizationInvalidRef) == errAuthorizationSuccess)
		err = p->set != NULL ? p->set(j->key, j->value) : set_pref(p, j->value);
	record(j, uid, pid, auth, err);
	xpc_dictionary_set_int64(j->reply, "errno", err);
	xpc_dictionary_set_int64(j->reply, "auth", p != NULL && p->valid(j->value) ? auth : 0);
	xpc_connection_send_message(j->peer, j->reply);
	xpc_release(j->reply);
	xpc_release(j->peer);
	memset(j, 0, sizeof(*j));
	free(j);
}

static dispatch_queue_t g_queue;

void xpc_dictionary_get_audit_token(xpc_object_t, audit_token_t *);

// a string field copied whole, or the job is refused: a cut value must not pass as a shorter one
static int
field(xpc_object_t msg, const char *name, char *out, size_t len)
{
	const char *s = xpc_dictionary_get_string(msg, name);

	return s != NULL && strlcpy(out, s, len) < len;
}

static void
peer_event(xpc_connection_t peer)
{
	xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
		if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
			return;
		struct job *j = calloc(1, sizeof(*j));
		size_t len = 0;
		const void *bytes;

		if (j == NULL)
			return;
		j->reply = xpc_dictionary_create_reply(msg);
		if (j->reply == NULL) {
			free(j);
			return;
		}
		// who is asking: the kernel's audit token of this message, not anything the message says
		xpc_dictionary_get_audit_token(msg, &j->token);
		if ((bytes = xpc_dictionary_get_data(msg, "auth", &len)) != NULL && len == sizeof(j->form)) {
			memcpy(j->form, bytes, len);
			j->formlen = len;
		}
		if (!field(msg, "op", j->op, sizeof(j->op)) || !field(msg, "file", j->file, sizeof(j->file)) ||
		    !field(msg, "key", j->key, sizeof(j->key)) || !field(msg, "value", j->value, sizeof(j->value)))
			j->op[0] = 0;
		j->peer = peer;
		xpc_retain(peer);
		dispatch_async(g_queue, ^{
			handle(j);
		});
	});
	xpc_connection_resume(peer);
}

int
main(void)
{
	umask(022);
	g_queue = dispatch_queue_create("org.puredarwin.settings.system.work", DISPATCH_QUEUE_SERIAL);
	xpc_main((xpc_connection_handler_t)peer_event);
	return 0;
}
