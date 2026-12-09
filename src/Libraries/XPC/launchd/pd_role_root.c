// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * pd_role_root.c - the checks launchd (PID 1) makes before it starts an app's bundled XPC service as root,
 * and the clean exec of that service.
 *
 * Threat model, in short (the full list is in ROOT-XPC-DESIGN.txt next to the Xcode notes):
 * PureDarwin has no kernel-enforced code signing, so launchd cannot tell a genuine app from a copy of it with
 * injected code. Running a bundled service as root therefore only says "an administrator installed this code
 * where only root can change it". It does not trust the client. Each privileged request the service then acts
 * on must carry an authorization that an administrator granted with their password, checked by the service
 * against authd (Security framework, pdauthd). This file makes sure:
 *   - the code that runs as root is the code root installed: the service bundle lives under /Applications or
 *     /System/Applications, every directory from / down is root-owned and not group- or world-writable and is
 *     not a symlink, and the whole app folder (the first directory below /Applications) holds only root-owned,
 *     not group- or world-writable files, directories and relative symlinks that resolve inside it (followed
 *     physically, link by link), so dyld cannot
 *     load anything from that app a user could have changed;
 *   - the service asks for it: its Info.plist is a binary plist with XPCService/_RoleAccount = "root";
 *   - nothing of the client reaches the root process: the service is forked from launchd, not the client, it gets
 *     a fresh environment, /dev/null on fds 0-2 and no other descriptors, umask 022, launchd's own resource
 *     limits reset to the defaults, an empty signal mask and default handlers;
 *   - the file launchd checked is the file that runs: the child walks the path again with O_NOFOLLOW right
 *     before exec and compares device and inode; no one but root can change any directory on that path.
 * The client's identity comes only from the audit token of the Mach message, never from the payload.
 */

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "pd_role_root.h"

// fstat_extended has no libSystem stub here, xnu has the call (fstat64_extended, 343, matching the 64-bit-inode struct stat)
#include <sys/syscall.h>
extern int syscall(int, ...);
static int
fstat_extended(int fd, struct stat *sb, void *sec, size_t *size)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	return syscall(SYS_fstat64_extended, fd, sb, sec, size);
#pragma clang diagnostic pop
}

#define PD_ROLE_PLIST_MAX (256 * 1024)
#define PD_ROLE_TREE_MAX_DEPTH 64
#define PD_ROLE_TREE_MAX_ENTRIES 2000000

static void
pd_role_why(char *why, size_t len, const char *fmt, const char *arg)
{
	if (why != NULL && len > 0) {
		snprintf(why, len, fmt, arg ? arg : "");
	}
}

// an extended ACL could hand write access to someone the mode bits do not show, so any ACL entry refuses.
// fstat_extended returns a kauth_filesec: magic (4), owner guid (16), group guid (16), then the ACL's entry
// count (4, ~0 for no ACL), flags (4) and the entries. The struct is kernel-private, so it is read by offset.
#define PD_FILESEC_COUNT_OFFSET 36
#define PD_FILESEC_NOACL 0xffffffffu

static bool
pd_role_no_acl(int fd)
{
	struct stat sb;
	uint8_t buf[PD_FILESEC_COUNT_OFFSET + 8 + 16 * 24];
	size_t size = sizeof(buf);
	uint32_t count;

	memset(buf, 0, sizeof(buf));
	if (fstat_extended(fd, &sb, buf, &size) != 0) {
		// no extended security on this file system: the mode bits are the whole story
		return errno == ENOTSUP || errno == EOPNOTSUPP;
	}
	// the kernel reports the size it needs and copies nothing when the buffer is too small: more ACL entries
	// than fit is an ACL
	if (size > sizeof(buf)) {
		return false;
	}
	if (size < PD_FILESEC_COUNT_OFFSET + 4) {
		return true;
	}
	memcpy(&count, buf + PD_FILESEC_COUNT_OFFSET, sizeof(count));
	return count == PD_FILESEC_NOACL || count == 0;
}

// root-owned, and not writable by its group or by everyone, on a volume that keeps owners
static bool
pd_role_root_only(int fd, const struct stat *sb)
{
	struct statfs fs;

	if (sb->st_uid != 0 || (sb->st_mode & (S_IWGRP | S_IWOTH)) != 0) {
		return false;
	}
	if (fstatfs(fd, &fs) != 0 || (fs.f_flags & (MNT_IGNORE_OWNERSHIP | MNT_NOSUID)) != 0) {
		return false;
	}
	return pd_role_no_acl(fd);
}

// a path launchd takes: absolute, no empty, "." or ".." component, no trailing slash
static bool
pd_role_path_clean(const char *path)
{
	size_t len = strlen(path);

	if (len < 2 || len >= PATH_MAX || path[0] != '/' || path[len - 1] == '/') {
		return false;
	}
	for (const char *p = path; *p != '\0'; ) {
		const char *c = p + 1, *e = strchr(c, '/');
		size_t n = e ? (size_t)(e - c) : strlen(c);
		if (n == 0 || n > NAME_MAX || (n == 1 && c[0] == '.') || (n == 2 && c[0] == '.' && c[1] == '.')) {
			return false;
		}
		p = c + n;
	}
	return true;
}

/*
 * Opens path component by component from /, each with O_NOFOLLOW so no symlink is followed anywhere, checking
 * every directory on the way, and returns the descriptor of the last one. The last component is opened with
 * last_flags (O_DIRECTORY or 0). -1 with why filled in on any refusal.
 */
static int
pd_role_walk(const char *path, int last_flags, char *why, size_t whylen)
{
	char comp[NAME_MAX + 1];
	struct stat sb;
	int fd = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	if (fd < 0 || fstat(fd, &sb) != 0 || !pd_role_root_only(fd, &sb)) {
		pd_role_why(why, whylen, "/ is not root-only%s", "");
		if (fd >= 0) {
			close(fd);
		}
		return -1;
	}
	for (const char *p = path; *p != '\0'; ) {
		const char *c = p + 1, *e = strchr(c, '/');
		size_t n = e ? (size_t)(e - c) : strlen(c);
		bool last = e == NULL;
		memcpy(comp, c, n);
		comp[n] = '\0';
		// O_NONBLOCK: a fifo or device at the end must not stall launchd (fstat then refuses it)
		int next = openat(fd, comp, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | (last ? last_flags : O_DIRECTORY));
		close(fd);
		fd = next;
		if (fd < 0) {
			pd_role_why(why, whylen, "can't open %s without following a symlink", comp);
			return -1;
		}
		if (fstat(fd, &sb) != 0 || !pd_role_root_only(fd, &sb)) {
			pd_role_why(why, whylen, "%s is not root-owned or is writable by others", comp);
			close(fd);
			return -1;
		}
		p = c + n;
	}
	return fd;
}

// reads a whole regular, root-only file opened by the walk, at most max bytes
static uint8_t *
pd_role_read_file(int fd, size_t max, size_t *lenp)
{
	struct stat sb;
	if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_size <= 0 || (size_t)sb.st_size > max) {
		return NULL;
	}
	uint8_t *buf = malloc((size_t)sb.st_size);
	if (buf == NULL) {
		return NULL;
	}
	size_t got = 0;
	while (got < (size_t)sb.st_size) {
		ssize_t n = pread(fd, buf + got, (size_t)sb.st_size - got, (off_t)got);
		if (n <= 0) {
			free(buf);
			return NULL;
		}
		got += (size_t)n;
	}
	*lenp = got;
	return buf;
}

/*
 * A small binary plist (bplist00) reader: enough to find string values in dictionaries, with every offset and
 * count checked against the buffer. XML plists are not read; a service that wants root ships a binary one, as
 * Xcode's do. Nothing here allocates per object or recurses on data, so a hostile plist can only be refused.
 */
struct pd_bplist {
	const uint8_t *buf;
	size_t len;
	unsigned offsize, refsize;
	uint64_t count, top, table;
};

static bool
pd_bplist_uint(const uint8_t *p, unsigned size, uint64_t *out)
{
	uint64_t v = 0;
	if (size == 0 || size > 8) {
		return false;
	}
	for (unsigned i = 0; i < size; i++) {
		v = (v << 8) | p[i];
	}
	*out = v;
	return true;
}

static bool
pd_bplist_open(struct pd_bplist *pl, const uint8_t *buf, size_t len)
{
	if (len < 8 + 32 || memcmp(buf, "bplist00", 8) != 0) {
		return false;
	}
	const uint8_t *t = buf + len - 32;
	pl->buf = buf;
	pl->len = len;
	pl->offsize = t[6];
	pl->refsize = t[7];
	if (!pd_bplist_uint(t + 8, 8, &pl->count) || !pd_bplist_uint(t + 16, 8, &pl->top) ||
	    !pd_bplist_uint(t + 24, 8, &pl->table)) {
		return false;
	}
	if (pl->offsize == 0 || pl->offsize > 8 || pl->refsize == 0 || pl->refsize > 8 || pl->count == 0 ||
	    pl->top >= pl->count || pl->table < 8 || pl->table > len - 32 ||
	    pl->count > (len - 32 - pl->table) / pl->offsize) {
		return false;
	}
	return true;
}

// the byte offset of object ref, inside the object area
static bool
pd_bplist_object(const struct pd_bplist *pl, uint64_t ref, uint64_t *off)
{
	if (ref >= pl->count || !pd_bplist_uint(pl->buf + pl->table + ref * pl->offsize, pl->offsize, off)) {
		return false;
	}
	return *off >= 8 && *off < pl->table;
}

// an object's marker, its length (for the containers and strings), and where its payload starts
static bool
pd_bplist_header(const struct pd_bplist *pl, uint64_t off, uint8_t *type, uint64_t *count, uint64_t *payload)
{
	uint8_t m = pl->buf[off];
	*type = m >> 4;
	*count = m & 0xf;
	*payload = off + 1;
	if (*count == 0xf) {
		// the length follows as an int object: 0x1n, then 2^n bytes
		if (off + 2 > pl->table || (pl->buf[off + 1] >> 4) != 1) {
			return false;
		}
		unsigned size = 1u << (pl->buf[off + 1] & 0xf);
		if (size > 8 || off + 2 + size > pl->table || !pd_bplist_uint(pl->buf + off + 2, size, count)) {
			return false;
		}
		*payload = off + 2 + size;
	}
	return *payload <= pl->table;
}

// an ASCII string object equal to s
static bool
pd_bplist_string_is(const struct pd_bplist *pl, uint64_t ref, const char *s)
{
	uint64_t off, count, payload;
	uint8_t type;
	if (!pd_bplist_object(pl, ref, &off) || !pd_bplist_header(pl, off, &type, &count, &payload) || type != 0x5) {
		return false;
	}
	return count == strlen(s) && count <= pl->table - payload && memcmp(pl->buf + payload, s, count) == 0;
}

// copies an ASCII string object into out, false for anything else
static bool
pd_bplist_string(const struct pd_bplist *pl, uint64_t ref, char *out, size_t outlen)
{
	uint64_t off, count, payload;
	uint8_t type;
	if (!pd_bplist_object(pl, ref, &off) || !pd_bplist_header(pl, off, &type, &count, &payload) || type != 0x5 ||
	    count >= outlen || count > pl->table - payload) {
		return false;
	}
	memcpy(out, pl->buf + payload, count);
	out[count] = '\0';
	return memchr(out, '\0', count) == NULL;
}

// the value ref for key in the dictionary object dict
static bool
pd_bplist_dict_get(const struct pd_bplist *pl, uint64_t dict, const char *key, uint64_t *value)
{
	uint64_t off, count, payload;
	uint8_t type;
	if (!pd_bplist_object(pl, dict, &off) || !pd_bplist_header(pl, off, &type, &count, &payload) || type != 0xd) {
		return false;
	}
	if (count > (pl->table - payload) / (2 * pl->refsize)) {
		return false;
	}
	for (uint64_t i = 0; i < count; i++) {
		uint64_t k, v;
		if (!pd_bplist_uint(pl->buf + payload + i * pl->refsize, pl->refsize, &k) ||
		    !pd_bplist_uint(pl->buf + payload + (count + i) * pl->refsize, pl->refsize, &v)) {
			return false;
		}
		if (pd_bplist_string_is(pl, k, key)) {
			*value = v;
			return true;
		}
	}
	return false;
}

// the service's executable name, when the plist asks for XPCService/_RoleAccount = root
static bool
pd_role_plist(const uint8_t *buf, size_t len, char *exe, size_t exelen, char *why, size_t whylen)
{
	struct pd_bplist pl;
	uint64_t xpc, role, e;

	if (!pd_bplist_open(&pl, buf, len)) {
		pd_role_why(why, whylen, "Info.plist is not a well-formed binary plist%s", "");
		return false;
	}
	if (!pd_bplist_dict_get(&pl, pl.top, "XPCService", &xpc) || !pd_bplist_dict_get(&pl, xpc, "_RoleAccount", &role) ||
	    !pd_bplist_string_is(&pl, role, "root")) {
		pd_role_why(why, whylen, "Info.plist does not ask for XPCService _RoleAccount root%s", "");
		return false;
	}
	if (!pd_bplist_dict_get(&pl, pl.top, "CFBundleExecutable", &e) || !pd_bplist_string(&pl, e, exe, exelen) ||
	    exe[0] == '\0' || strchr(exe, '/') != NULL || strcmp(exe, ".") == 0 || strcmp(exe, "..") == 0) {
		pd_role_why(why, whylen, "Info.plist names no plain CFBundleExecutable%s", "");
		return false;
	}
	return true;
}

/*
 * The whole check launchd makes when asked, in launchd itself: the bundle path, its ancestors, the Info.plist
 * and the executable. On success out holds the executable's path, its device and inode, and the app folder
 * the child walks before exec.
 */
bool
pd_role_verify(const char *bundle, struct pd_role_target *out, char *why, size_t whylen)
{
	static const char *const roots[] = { "/Applications/", "/System/Applications/" };
	const char *rest = NULL;
	char path[PATH_MAX], exe[NAME_MAX + 1];
	size_t plen = 0;

	memset(out, 0, sizeof(*out));
	if (bundle == NULL || !pd_role_path_clean(bundle)) {
		pd_role_why(why, whylen, "the service path is not a clean absolute path%s", "");
		return false;
	}
	for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
		if (strncmp(bundle, roots[i], strlen(roots[i])) == 0) {
			rest = bundle + strlen(roots[i]);
			plen = strlen(roots[i]);
		}
	}
	size_t blen = strlen(bundle);
	if (rest == NULL || strchr(rest, '/') == NULL || blen < 5 || strcmp(bundle + blen - 4, ".xpc") != 0) {
		pd_role_why(why, whylen, "%s is not a .xpc bundle inside /Applications or /System/Applications", bundle);
		return false;
	}
	// the app folder: the directory right under /Applications, everything dyld may load from the app is in it
	snprintf(out->tree, sizeof(out->tree), "%.*s", (int)(plen + (size_t)(strchr(rest, '/') - rest)), bundle);

	snprintf(path, sizeof(path), "%s/Contents/Info.plist", bundle);
	int fd = pd_role_walk(path, 0, why, whylen);
	if (fd < 0) {
		return false;
	}
	size_t len = 0;
	uint8_t *plist = pd_role_read_file(fd, PD_ROLE_PLIST_MAX, &len);
	close(fd);
	if (plist == NULL) {
		pd_role_why(why, whylen, "the service Info.plist is not a regular file of sane size%s", "");
		return false;
	}
	bool ok = pd_role_plist(plist, len, exe, sizeof(exe), why, whylen);
	free(plist);
	if (!ok) {
		return false;
	}
	if ((size_t)snprintf(out->exe, sizeof(out->exe), "%s/Contents/MacOS/%s", bundle, exe) >= sizeof(out->exe)) {
		pd_role_why(why, whylen, "the executable path is too long%s", "");
		return false;
	}
	fd = pd_role_walk(out->exe, 0, why, whylen);
	if (fd < 0) {
		return false;
	}
	struct stat sb;
	ok = fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode) && (sb.st_mode & S_IXUSR) != 0;
	close(fd);
	if (!ok) {
		pd_role_why(why, whylen, "%s is not an executable regular file", out->exe);
		return false;
	}
	out->dev = sb.st_dev;
	out->ino = sb.st_ino;
	return true;
}

#define PD_ROLE_LINK_HOPS 32

/*
 * Resolves a symlink's target the way the kernel would, component by component from the link's own folder, and
 * says whether it stays inside the app folder. dir is the link's folder relative to the app folder ("" at the top).
 * ".." pops the real path walked so far, so a link to a link and then ".." is followed physically, not counted;
 * every link met on the way is read and spliced in, at most PD_ROLE_LINK_HOPS of them. An absolute target, or one
 * that climbs above the app folder, refuses. A component that does not exist ends the walk inside the folder.
 */
static bool
pd_role_link_inside(int rootfd, const char *dir, const char *target)
{
	char stack[PATH_MAX] = "", rest[PATH_MAX * 2], link[PATH_MAX];
	int hops = 0;

	if (target[0] == '/') {
		return false;
	}
	strlcpy(stack, dir, sizeof(stack));
	strlcpy(rest, target, sizeof(rest));
	while (rest[0] != '\0') {
		char comp[NAME_MAX + 1];
		char *slash = strchr(rest, '/');
		size_t n = slash ? (size_t)(slash - rest) : strlen(rest);
		if (n > NAME_MAX) {
			return false;
		}
		memcpy(comp, rest, n);
		comp[n] = '\0';
		memmove(rest, slash ? slash + 1 : rest + n, strlen(slash ? slash + 1 : rest + n) + 1);
		if (n == 0 || strcmp(comp, ".") == 0) {
			continue;
		}
		if (strcmp(comp, "..") == 0) {
			if (stack[0] == '\0') {
				return false;
			}
			char *last = strrchr(stack, '/');
			if (last) {
				*last = '\0';
			} else {
				stack[0] = '\0';
			}
			continue;
		}
		char path[PATH_MAX];
		if ((size_t)snprintf(path, sizeof(path), "%s%s%s", stack, stack[0] ? "/" : "", comp) >= sizeof(path)) {
			return false;
		}
		struct stat sb;
		if (fstatat(rootfd, path, &sb, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(sb.st_mode)) {
			ssize_t len = readlinkat(rootfd, path, link, sizeof(link) - 1);
			if (len <= 0 || ++hops > PD_ROLE_LINK_HOPS) {
				return false;
			}
			link[len] = '\0';
			if (link[0] == '/') {
				return false;
			}
			// the link's target replaces it, read from the link's own folder (stack stays as it is)
			char spliced[PATH_MAX * 2];
			if ((size_t)snprintf(spliced, sizeof(spliced), "%s%s%s", link, rest[0] ? "/" : "", rest) >= sizeof(rest)) {
				return false;
			}
			strlcpy(rest, spliced, sizeof(rest));
			continue;
		}
		strlcpy(stack, path, sizeof(stack));
	}
	return true;
}

/*
 * Every entry below the app folder: root-owned, not group- or world-writable, no ACL; symlinks relative and
 * staying inside the folder. depth is how far dirfd is below the app folder, for the symlink check.
 */
static bool
pd_role_tree_ok(int rootfd, int dirfd, const char *rel, int depth, unsigned long *entries, char *why, size_t whylen)
{
	if (depth > PD_ROLE_TREE_MAX_DEPTH) {
		pd_role_why(why, whylen, "the app folder nests too deep%s", "");
		return false;
	}
	int dfd = dup(dirfd);
	DIR *d = dfd >= 0 ? fdopendir(dfd) : NULL;
	if (d == NULL) {
		if (dfd >= 0) {
			close(dfd);
		}
		pd_role_why(why, whylen, "can't list a folder in the app%s", "");
		return false;
	}
	bool ok = true;
	struct dirent *de;
	while (ok && (de = readdir(d)) != NULL) {
		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
			continue;
		}
		if (++*entries > PD_ROLE_TREE_MAX_ENTRIES) {
			pd_role_why(why, whylen, "the app folder holds too many files%s", "");
			ok = false;
			break;
		}
		struct stat sb;
		if (fstatat(dirfd, de->d_name, &sb, AT_SYMLINK_NOFOLLOW) != 0) {
			pd_role_why(why, whylen, "can't stat %s in the app", de->d_name);
			ok = false;
		} else if (S_ISLNK(sb.st_mode)) {
			char target[PATH_MAX];
			ssize_t n = readlinkat(dirfd, de->d_name, target, sizeof(target) - 1);
			if (sb.st_uid != 0 || n <= 0) {
				ok = false;
			} else {
				target[n] = '\0';
				ok = pd_role_link_inside(rootfd, rel, target);
			}
			if (!ok) {
				pd_role_why(why, whylen, "symlink %s in the app is not root's or leaves the app", de->d_name);
			}
		} else if (S_ISDIR(sb.st_mode) || S_ISREG(sb.st_mode)) {
			int fd = openat(dirfd, de->d_name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | (S_ISDIR(sb.st_mode) ? O_DIRECTORY : 0));
			struct stat fsb;
			if (fd < 0 || fstat(fd, &fsb) != 0 || fsb.st_ino != sb.st_ino || !pd_role_root_only(fd, &fsb)) {
				pd_role_why(why, whylen, "%s in the app is not root-owned or is writable by others", de->d_name);
				ok = false;
			} else if (S_ISDIR(fsb.st_mode)) {
				char sub[PATH_MAX];
				if ((size_t)snprintf(sub, sizeof(sub), "%s%s%s", rel, rel[0] ? "/" : "", de->d_name) >= sizeof(sub)) {
					pd_role_why(why, whylen, "a path in the app is too long%s", "");
					ok = false;
				} else {
					ok = pd_role_tree_ok(rootfd, fd, sub, depth + 1, entries, why, whylen);
				}
			}
			if (fd >= 0) {
				close(fd);
			}
		} else {
			pd_role_why(why, whylen, "%s in the app is neither a file, a folder nor a symlink", de->d_name);
			ok = false;
		}
	}
	closedir(d);
	return ok;
}

// the child half, in the process launchd forked for the job, before anything of the job has run
void
pd_role_child_exec(const struct pd_role_target *t, const char *service_name, const char *mach_name, void (*fail)(const char *))
{
	char why[PATH_MAX + 128] = "";
	unsigned long entries = 0;

	// its own session and process group, not launchd's
	(void)setsid();

	// a clean process: default signal handlers, nothing blocked, umask 022, default resource limits
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	for (int s = 1; s < NSIG; s++) {
		if (s != SIGKILL && s != SIGSTOP) {
			signal(s, SIG_DFL);
		}
	}
	umask(022);
	static const struct { int which; rlim_t cur, max; } limits[] = {
		{ RLIMIT_CORE, 0, RLIM_INFINITY },
		{ RLIMIT_CPU, RLIM_INFINITY, RLIM_INFINITY },
		{ RLIMIT_DATA, RLIM_INFINITY, RLIM_INFINITY },
		{ RLIMIT_FSIZE, RLIM_INFINITY, RLIM_INFINITY },
		{ RLIMIT_NOFILE, 256, RLIM_INFINITY },
		{ RLIMIT_STACK, 8 * 1024 * 1024, 64 * 1024 * 1024 },
	};
	for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
		struct rlimit rl = { limits[i].cur, limits[i].max };
		(void)setrlimit(limits[i].which, &rl);
	}

	// the app folder, all of it, then the executable once more: the inode launchd checked is the one that runs
	int top = pd_role_walk(t->tree, O_DIRECTORY, why, sizeof(why));
	if (top < 0 || !pd_role_tree_ok(top, top, "", 0, &entries, why, sizeof(why))) {
		fail(why[0] ? why : "the app folder did not pass");
		_exit(EXIT_FAILURE);
	}
	close(top);
	int fd = pd_role_walk(t->exe, 0, why, sizeof(why));
	struct stat sb;
	if (fd < 0 || fstat(fd, &sb) != 0 || sb.st_dev != t->dev || sb.st_ino != t->ino || !S_ISREG(sb.st_mode)) {
		fail("the executable changed after launchd checked it");
		_exit(EXIT_FAILURE);
	}
	close(fd);

	// stdin, stdout and stderr are /dev/null, posix_spawn closes every other descriptor
	int null = open("/dev/null", O_RDWR);
	if (null < 0 || dup2(null, 0) < 0 || dup2(null, 1) < 0 || dup2(null, 2) < 0) {
		fail("can't open /dev/null");
		_exit(EXIT_FAILURE);
	}
	if (null > 2) {
		close(null);
	}

	char svc[512], mach[512];
	snprintf(svc, sizeof(svc), "XPC_SERVICE_NAME=%s", service_name);
	snprintf(mach, sizeof(mach), "XPC_SERVICE_MACH_NAME=%s", mach_name);
	char *const envp[] = {
		"PATH=/usr/bin:/bin:/usr/sbin:/sbin",
		"HOME=/var/root",
		"USER=root",
		"LOGNAME=root",
		"SHELL=/bin/sh",
		"TMPDIR=/private/tmp/",
		svc,
		mach,
		NULL,
	};
	char *const argv[] = { (char *)t->exe, NULL };

	posix_spawnattr_t attr;
	posix_spawnattr_init(&attr);
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETEXEC | POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGDEF |
	    POSIX_SPAWN_SETSIGMASK);
	sigset_t all;
	sigfillset(&all);
	posix_spawnattr_setsigdefault(&attr, &all);
	posix_spawnattr_setsigmask(&attr, &none);
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	// with CLOEXEC_DEFAULT only descriptors named here survive
	posix_spawn_file_actions_addinherit_np(&fa, 0);
	posix_spawn_file_actions_addinherit_np(&fa, 1);
	posix_spawn_file_actions_addinherit_np(&fa, 2);
	errno = posix_spawn(NULL, t->exe, &fa, &attr, argv, envp);
	fail("exec of the service failed");
	_exit(EXIT_FAILURE);
}
