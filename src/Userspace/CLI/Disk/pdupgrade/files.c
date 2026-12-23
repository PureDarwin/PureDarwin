// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// files.c - which files on an old system are the person's, and how they get into the new one
#include <dirent.h>
#include <fcntl.h>
#include <sys/time.h>
#include <sys/xattr.h>
#include "helper.h"

// --- SHA-256, FIPS 180-4

struct sha { uint32_t h[8]; uint8_t buf[64]; uint64_t len; };

static const uint32_t K[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void sha_block(struct sha *s, const uint8_t *p)
{
	uint32_t w[64], v[8];

	for (int i = 0; i < 16; i++)
		w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
	for (int i = 16; i < 64; i++)
		w[i] = w[i - 16] + w[i - 7] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) +
		    (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
	memcpy(v, s->h, sizeof v);
	for (int i = 0; i < 64; i++) {
		uint32_t a = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
		uint32_t b = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));

		memmove(v + 1, v, 7 * sizeof *v);
		v[4] += a;
		v[0] = a + b;
	}
	for (int i = 0; i < 8; i++)
		s->h[i] += v[i];
}

static void sha_add(struct sha *s, const uint8_t *p, size_t n)
{
	while (n > 0) {
		size_t at = s->len % 64, k = 64 - at < n ? 64 - at : n;

		memcpy(s->buf + at, p, k);
		s->len += k;
		p += k;
		n -= k;
		if (s->len % 64 == 0)
			sha_block(s, s->buf);
	}
}

// 0 when it can't be read
static int sha_file(const char *path, char hex[65])
{
	struct sha s = { { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 }, { 0 }, 0 };
	static uint8_t buf[1 << 17], end[8];
	uint64_t bits;
	ssize_t n;
	int fd = open(path, O_RDONLY | O_NOFOLLOW);

	hex[0] = 0;
	if (fd < 0)
		return 0;
	while ((n = read(fd, buf, sizeof buf)) > 0)
		sha_add(&s, buf, (size_t)n);
	close(fd);
	if (n < 0)
		return 0;
	bits = s.len * 8;
	sha_add(&s, (const uint8_t *)"\x80", 1);
	while (s.len % 64 != 56)
		sha_add(&s, (const uint8_t *)"", 1);
	for (int i = 0; i < 8; i++)
		end[i] = (uint8_t)(bits >> (56 - 8 * i));
	sha_add(&s, end, 8);
	for (int i = 0; i < 8; i++)
		snprintf(hex + i * 8, 9, "%08x", s.h[i]);
	return 1;
}

// --- the manifest of the old release, tools/pd-install-manifest.py writes it

struct entry { char type; long long size; const char *sha, *path, *target; };
static struct entry *entries;
static size_t nentries;

static int by_path(const void *a, const void *b)
{
	return strcmp(((const struct entry *)a)->path, ((const struct entry *)b)->path);
}

static void read_manifest(const char *file)
{
	FILE *f = fopen(file, "r");
	char *line = NULL;
	size_t cap = 0, room = 0;
	ssize_t n;

	if (f == NULL)
		die("open", file);
	while ((n = getline(&line, &cap, f)) > 0) {
		char *field[8] = { 0 }, *p, *copy;
		int k = 0;

		if (line[n - 1] == '\n')
			line[--n] = 0;
		if (line[0] == '#' || n == 0)
			continue;
		if ((copy = strdup(line)) == NULL)
			die("read", file);
		for (p = copy; k < 8 && p != NULL; k++) {
			field[k] = p;
			if ((p = strchr(p, '\t')) != NULL)
				*p++ = 0;
		}
		if (k < 7 || field[6][0] != '/')
			fail("a line is not as expected in", file);
		if (nentries == room) {
			room = room ? room * 2 : 65536;
			if ((entries = realloc(entries, room * sizeof *entries)) == NULL)
				die("read", file);
		}
		entries[nentries++] = (struct entry){ field[0][0], atoll(field[4]), field[5], field[6] + 1, field[7] ? field[7] : "" };
	}
	if (ferror(f) || nentries < 1000)
		fail("this is not a whole manifest:", file);
	fclose(f);
	free(line);
	qsort(entries, nentries, sizeof *entries, by_path);
}

static const struct entry *shipped(const char *rel)
{
	struct entry key = { .path = rel };

	return bsearch(&key, entries, nentries, sizeof *entries, by_path);
}

// --- files

// PATH is PREFIX or below it
static int under(const char *path, const char *prefix)
{
	size_t n = strlen(prefix);

	return strncmp(path, prefix, n) == 0 && (path[n] == 0 || path[n] == '/');
}

// the root the person's files come from, and where they go
static const char *root, *stage;
// to another filesystem: what can't be read is reported and left out, and LIST gets every path that was made
static FILE *pairs;

static const char *below(const char *path, const char *dir)
{
	return path + strlen(dir) + 1;
}

// 0 when a file that can't be read may be left out, else this does not return
static int lost(const char *what, const char *from)
{
	if (pairs == NULL)
		die(what, from);
	fprintf(stderr, "pdupgradehelper: %s %s: %s\n", what, from, strerror(errno));
	report("lost", below(from, root));
	return 0;
}

static void made(const char *from, const char *to)
{
	if (pairs != NULL && (fputs(below(from, root), pairs) < 0 || putc(0, pairs) < 0 || fputs(below(to, stage), pairs) < 0 ||
	    putc(0, pairs) < 0))
		die("write", "the list");
}

#ifdef __APPLE__
#define list_xattr(p, b, n)       listxattr(p, b, n, XATTR_NOFOLLOW)
#define get_xattr(p, k, b, n)     getxattr(p, k, b, n, 0, XATTR_NOFOLLOW)
#define set_xattr(p, k, b, n)     setxattr(p, k, b, n, 0, XATTR_NOFOLLOW)
#define MTIME(st)                 (st).st_mtimespec
#define ATIME(st)                 (st).st_atimespec
#else
#define list_xattr(p, b, n)       llistxattr(p, b, n)
#define get_xattr(p, k, b, n)     lgetxattr(p, k, b, n)
#define set_xattr(p, k, b, n)     lsetxattr(p, k, b, n, 0)
#define MTIME(st)                 (st).st_mtim
#define ATIME(st)                 (st).st_atim
#endif

#define XATTR_MAX (1 << 20)
static char xnames[1 << 16], xvalue[XATTR_MAX], xother[XATTR_MAX];

static void copy_xattrs(const char *from, const char *to)
{
	ssize_t n = list_xattr(from, xnames, sizeof xnames), k;

	if (n < 0 && (errno == ENOTSUP || errno == EPERM))
		return;
	if (n < 0) {
		lost("read the attributes of", from);
		return;
	}
	for (char *p = xnames; p < xnames + n; p += strlen(p) + 1)
		if ((k = get_xattr(from, p, xvalue, sizeof xvalue)) < 0 || set_xattr(to, p, xvalue, (size_t)k) != 0)
			lost("copy an attribute of", from);
}

// owner, mode, attributes, times and flags of ST, in the order in which one does not undo the other
static void own(const char *from, const char *to, const struct stat *st)
{
	struct timespec tv[2] = { ATIME(*st), MTIME(*st) };

	if (lchown(to, st->st_uid, st->st_gid) != 0 && geteuid() == 0)
		die("chown", to);
	copy_xattrs(from, to);
	if (!S_ISLNK(st->st_mode) && chmod(to, st->st_mode & 07777) != 0)
		die("chmod", to);
	if (utimensat(AT_FDCWD, to, tv, AT_SYMLINK_NOFOLLOW) != 0)
		die("set the time of", to);
#ifdef __APPLE__
	if (st->st_flags != 0 && lchflags(to, st->st_flags) != 0)
		lost("copy the flags of", from);
#endif
}

static int copy_link(const char *from, const char *to, const struct stat *st)
{
	char target[PATH_MAX];
	ssize_t n = readlink(from, target, sizeof target - 1);

	if (n < 0)
		return lost("readlink", from);
	target[n] = 0;
	// a link's mode comes from the umask, chmod would change what it points to
	mode_t was = umask(~st->st_mode & 0777);
	if (symlink(target, to) != 0)
		die("symlink", to);
	umask(was);
	own(from, to, st);
	return 1;
}

#define HOLE 4096
static const uint8_t zeros[HOLE];

// 1 when TO is there now. A sparse file's empty blocks stay holes
static int copy_file(const char *from, const char *to, const struct stat *st)
{
	static uint8_t buf[1 << 17];
	int in = open(from, O_RDONLY | O_NOFOLLOW), out;
	int sparse = (off_t)st->st_blocks * 512 < st->st_size;
	off_t at = 0;
	ssize_t n;

	if (in < 0)
		return lost("open", from);
	if ((out = open(to, O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0)
		die("create", to);
	while ((n = read(in, buf, sizeof buf)) > 0) {
		for (ssize_t i = 0; i < n; ) {
			ssize_t k = sparse && n - i > HOLE ? HOLE : n - i;

			if (!(sparse && k == HOLE && memcmp(buf + i, zeros, HOLE) == 0) && pwrite(out, buf + i, (size_t)k, at + i) != k)
				die("write", to);
			i += k;
		}
		at += n;
	}
	if (n < 0 || at != st->st_size) {
		if (n == 0)
			errno = EIO;
		lost("read", from);
		close(in);
		close(out);
		if (unlink(to) != 0)
			die("remove", to);
		return 0;
	}
	if (ftruncate(out, at) != 0 || close(out) != 0)
		die("write", to);
	close(in);
	own(from, to, st);
	return 1;
}

// files with more than one name: where the first one went
struct linked { dev_t dev; ino_t ino; char *to; struct linked *next; };
static struct linked *links[4096];

static struct linked **linked(const struct stat *st)
{
	struct linked **l = &links[(st->st_ino ^ st->st_dev) % 4096];

	while (*l != NULL && ((*l)->ino != st->st_ino || (*l)->dev != st->st_dev))
		l = &(*l)->next;
	return l;
}

static void remember(const struct stat *st, const char *to)
{
	struct linked **l = linked(st), *n = calloc(1, sizeof *n);

	if (n == NULL || (n->to = strdup(to)) == NULL)
		die("remember", to);
	n->dev = st->st_dev;
	n->ino = st->st_ino;
	*l = n;
}

// what lives only while a system runs
static int fleeting(const char *rel)
{
	static const char *const dirs[] = { "private/tmp/", "private/var/run/", "private/var/tmp/", "private/var/vm/", NULL };

	for (int i = 0; dirs[i]; i++)
		if (strncmp(rel, dirs[i], strlen(dirs[i])) == 0)
			return 1;
	return 0;
}

// put: FROM, a file, link or whole tree, at TO, which is free. A file is a second name for the same file, or with COPY
// a file of its own, for what a system rewrites in place and for another filesystem
static void put(const char *from, const char *to, int copy)
{
	char a[PATH_MAX], b[PATH_MAX];
	struct stat st;
	struct dirent *e;
	DIR *d;

	if (pairs != NULL && fleeting(below(from, root)))
		return;
	if (lstat(from, &st) != 0) {
		lost("stat", from);
		return;
	}
	if (S_ISLNK(st.st_mode)) {
		if (!copy_link(from, to, &st))
			return;
	} else if (S_ISREG(st.st_mode)) {
		struct linked *l = pairs != NULL && st.st_nlink > 1 ? *linked(&st) : NULL;

		if (!copy || l != NULL) {
			if (link(l != NULL ? l->to : from, to) != 0)
				die("link", to);
		} else {
			if (!copy_file(from, to, &st))
				return;
			if (pairs != NULL && st.st_nlink > 1)
				remember(&st, to);
		}
	} else if (S_ISDIR(st.st_mode)) {
		if (mkdir(to, 0700) != 0)
			die("mkdir", to);
		if ((d = opendir(from)) == NULL) {
			lost("open", from);
		} else {
			while (errno = 0, (e = readdir(d)) != NULL)
				if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
					put(join(a, from, e->d_name), join(b, to, e->d_name), copy);
			if (errno != 0)
				lost("read", from);
			closedir(d);
		}
		own(from, to, &st);
	} else if (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode)) {
		// whoever made it makes it again
		return;
	} else {
		report("previous", below(from, root));
		return;
	}
	made(from, to);
}

// --- carry: what is the person's

// what stays where it is, at the top of the disk. What the old release does not know there stays too
static const char *const stays[] = { "Users", "private", "opt", "nix", "dev", "Volumes", "tmp", "var", "lost+found", "boot",
	PREVIOUS, WORK, NULL };
// the folders the new system shares with people, nix/image/activate.sh calls them merged, and /etc
static const char *const shared[] = { "etc", "Applications", "Library", "usr/local", NULL };

static int in_list(const char *const *list, const char *rel, int below)
{
	for (; *list; list++)
		if (below ? under(rel, *list) : strcmp(rel, *list) == 0)
			return 1;
	return 0;
}

static int same_as_shipped(const char *path, const struct stat *st, const struct entry *was)
{
	char hex[65], target[PATH_MAX];
	ssize_t n;

	if (S_ISLNK(st->st_mode)) {
		if (was->type != 'l' || (n = readlink(path, target, sizeof target - 1)) < 0)
			return 0;
		target[n] = 0;
		return strcmp(target, was->target) == 0;
	}
	if (!S_ISREG(st->st_mode) || was->type != 'f' || st->st_size != was->size)
		return 0;
	// one that can't be read goes on as changed, where its loss is reported
	return sha_file(path, hex) && strcmp(hex, was->sha) == 0;
}

static int same_files(const char *a, const char *b)
{
	struct stat sa, sb;
	char ha[65], hb[65];

	if (lstat(a, &sa) != 0 || lstat(b, &sb) != 0 || !S_ISREG(sa.st_mode) || !S_ISREG(sb.st_mode) || sa.st_size != sb.st_size)
		return 0;
	return sha_file(a, ha) && sha_file(b, hb) && strcmp(ha, hb) == 0;
}

// the folder of REL in the stage. The new system may have it as a link into its store, where nothing can be added
static int stage_parent(const char *rel)
{
	char to[PATH_MAX], from[PATH_MAX], part[PATH_MAX];
	struct stat st;

	snprintf(part, sizeof part, "%s", rel);
	for (char *p = strchr(part, '/'); p != NULL; p = strchr(p + 1, '/')) {
		*p = 0;
		if (lstat(join(to, stage, part), &st) == 0) {
			if (!S_ISDIR(st.st_mode))
				return 0;
		} else {
			// a folder the new release has no more, made again for what is the person's in it
			if (!in_list(shared, part, 1) || lstat(join(from, root, part), &st) != 0)
				return 0;
			if (mkdir(to, 0700) != 0)
				die("mkdir", to);
			own(from, to, &st);
		}
		*p = '/';
	}
	return 1;
}

// the lines of the person's account file, then the system accounts of the new one that it does not have. An account
// for people is never added: a missing one was deleted, and the default one has a password everybody knows
static void merge_accounts(const char *rel)
{
	char mine[PATH_MAX], theirs[PATH_MAX], out[PATH_MAX], *line = NULL, *names = NULL;
	size_t cap = 0, len = 0;
	int last = '\n';
	ssize_t n;
	FILE *in, *to;
	struct stat st;       // of the new system's file, 2026.12 let everybody read the password hashes

	join(mine, root, rel);
	join(theirs, stage, rel);
	if (snprintf(out, sizeof out, "%s.pd-merge", theirs) >= (int)sizeof out)
		fail("the path is too long:", rel);
	if (lstat(theirs, &st) != 0)
		die("stat", theirs);
	if ((in = fopen(mine, "r")) == NULL)
		die("open", mine);
	(void)unlink(out);
	if ((to = fopen(out, "w")) == NULL)
		die("create", out);
	if ((names = strdup("\n")) == NULL)
		die("read", mine);
	len = 1;
	while ((n = getline(&line, &cap, in)) > 0) {
		size_t k = strcspn(line, ":\n");

		if ((names = realloc(names, len + k + 2)) == NULL)
			die("read", mine);
		memcpy(names + len, line, k);
		memcpy(names + len + k, "\n", 2);
		len += k + 1;
		last = line[n - 1];
		fputs(line, to);
	}
	if (last != '\n')
		fputc('\n', to);
	fclose(in);
	if ((in = fopen(theirs, "r")) == NULL)
		die("open", theirs);
	while ((n = getline(&line, &cap, in)) > 0) {
		size_t k = strcspn(line, ":\n");
		char key[256], *id;

		if (line[0] == '#' || k == 0 || k > sizeof key - 3 || line[k] != ':')
			continue;
		snprintf(key, sizeof key, "\n%.*s\n", (int)k, line);
		if (strstr(names, key) != NULL)
			continue;
		// name:password:id in all three files
		id = strchr(line + k + 1, ':');
		if (id == NULL || atol(id + 1) >= 500)
			continue;
		fputs(line, to);
		key[k + 1] = 0;
		printf("account %s in /%s\n", key + 1, rel);
	}
	if (ferror(in) || fclose(to) != 0)
		die("write", out);
	fclose(in);
	own(theirs, out, &st);
	if (rename(out, theirs) != 0)
		die("rename", theirs);
	free(line);
	free(names);
}

static int is_accounts(const char *rel)
{
	return strcmp(rel, "etc/passwd") == 0 || strcmp(rel, "etc/master.passwd") == 0 || strcmp(rel, "etc/group") == 0;
}

// what a system rewrites in place gets its own copy, so that the old system keeps what it had
static int copied(const char *rel)
{
	return under(rel, "etc") || under(rel, "Library/Preferences") || under(rel, "Library/Logs");
}

static void added(const char *rel);

static void added_children(const char *rel)
{
	char dir[PATH_MAX], sub[PATH_MAX];
	struct dirent *e;
	DIR *d;

	if ((d = opendir(join(dir, root, rel))) == NULL) {
		lost("open", dir);
		return;
	}
	while (errno = 0, (e = readdir(d)) != NULL)
		if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0) {
			added(join(sub, rel, e->d_name));
			errno = 0;
		}
	if (errno != 0)
		die("read", dir);
	closedir(d);
}

// a file, link or folder the person put there
static void added(const char *rel)
{
	char from[PATH_MAX], to[PATH_MAX], aside[PATH_MAX];
	struct stat a, b;

	join(from, root, rel);
	join(to, stage, rel);
	if (lstat(from, &a) != 0) {
		lost("stat", from);
		return;
	}
	// made for the old kernel, the person decides about them
	if (under(rel, "Library/Extensions")) {
		report("kext", rel);
		return;
	}
	if (!stage_parent(rel)) {
		report("previous", rel);
		return;
	}
	if (lstat(to, &b) == 0) {
		if (S_ISDIR(a.st_mode) && S_ISDIR(b.st_mode)) {
			added_children(rel);
			return;
		}
		if (!in_list(shared, rel, 1)) {
			report("previous", rel);
			return;
		}
		if (S_ISDIR(b.st_mode)) {
			report("previous", rel);
			return;
		}
		// the person's file wins in the shared folders, in /etc the system's lies beside it
		if (under(rel, "etc") && !same_files(from, to)) {
			if (snprintf(aside, sizeof aside, "%s.pd-new", to) >= (int)sizeof aside)
				fail("the path is too long:", rel);
			if (rename(to, aside) != 0)
				die("rename", to);
			report("new", rel);
		} else if (unlink(to) != 0) {
			die("remove", to);
		}
	}
	put(from, to, pairs != NULL || copied(rel));
	report("kept", rel);
}

// a shipped file that is not as it was shipped
static void changed(const char *rel, const struct entry *was)
{
	char from[PATH_MAX], to[PATH_MAX], aside[PATH_MAX], hex[65];
	struct stat a, b;

	join(from, root, rel);
	join(to, stage, rel);
	if (!copied(rel) || !stage_parent(rel)) {
		report("replaced", rel);
		return;
	}
	if (lstat(from, &a) != 0) {
		lost("stat", from);
		return;
	}
	if (is_accounts(rel) && lstat(to, &b) == 0) {
		merge_accounts(rel);
		return;
	}
	if (lstat(to, &b) == 0) {
		int news = 1;

		if (S_ISDIR(b.st_mode) || S_ISDIR(a.st_mode)) {
			report("previous", rel);
			return;
		}
		// the system's version is worth a look only when it is not the one the person started from
		if (S_ISREG(b.st_mode) && was->type == 'f' && b.st_size == was->size) {
			news = !sha_file(to, hex) || strcmp(hex, was->sha) != 0;
		}
		if (news && under(rel, "etc") && !same_files(from, to)) {
			if (snprintf(aside, sizeof aside, "%s.pd-new", to) >= (int)sizeof aside)
				fail("the path is too long:", rel);
			if (rename(to, aside) != 0)
				die("rename", to);
			report("new", rel);
		} else if (unlink(to) != 0) {
			die("remove", to);
		}
	}
	put(from, to, 1);
	report("kept", rel);
}

static void walk(const char *rel)
{
	char dir[PATH_MAX], path[PATH_MAX], sub[PATH_MAX];
	const struct entry *was;
	struct dirent *e;
	struct stat st;
	DIR *d;

	if (*rel)
		join(dir, root, rel);
	else
		snprintf(dir, sizeof dir, "%s", root);
	if ((d = opendir(dir)) == NULL) {
		lost("open", dir);
		return;
	}
	while (errno = 0, (e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		join(path, dir, e->d_name);
		if (*rel)
			join(sub, rel, e->d_name);
		else
			snprintf(sub, sizeof sub, "%s", e->d_name);
		was = shipped(sub);
		if (*rel == 0 && (in_list(stays, sub, 0) || was == NULL))
			continue;
		if (lstat(path, &st) != 0) {
			lost("stat", path);
			errno = 0;
			continue;
		}
		if (was == NULL)
			added(sub);
		else if (was->type == 'd' && S_ISDIR(st.st_mode))
			walk(sub);
		else if (!same_as_shipped(path, &st, was))
			changed(sub, was);
	}
	if (errno != 0)
		die("read", dir);
	closedir(d);
}

// shipped files in /etc that are gone. The new system's stay in the stage: a person may have removed one, but the old
// ext4 driver lost files too, and nobody can tell which it was
static void restored(void)
{
	char a[PATH_MAX], b[PATH_MAX];
	struct stat st;

	for (size_t i = 0; i < nentries; i++)
		if (entries[i].type != 'd' && under(entries[i].path, "etc") && lstat(join(a, root, entries[i].path), &st) != 0 &&
		    lstat(join(b, stage, entries[i].path), &st) == 0)
			report("restored", entries[i].path);
}

// --- seed: the state a new system expects in /private

static void seed(const char *rel)
{
	char dir[PATH_MAX], from[PATH_MAX], to[PATH_MAX], sub[PATH_MAX];
	struct dirent *e;
	struct stat a, b;
	DIR *d;

	if ((d = opendir(join(dir, stage, rel))) == NULL)
		die("open", dir);
	while (errno = 0, (e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		join(sub, rel, e->d_name);
		join(from, stage, sub);
		join(to, root, sub);
		if (lstat(from, &a) != 0)
			die("stat", from);
		if (lstat(to, &b) != 0) {
			// the old release had it: it was removed on purpose, a deleted default account must not come back
			if (shipped(sub) != NULL || under(sub, "private/var/db/dslocal/nodes/Default/users")) {
				if (under(sub, "private/var/db/dslocal"))
					report("removed", sub);
			} else {
				put(from, to, 1);
			}
		} else if (S_ISDIR(a.st_mode) && S_ISDIR(b.st_mode)) {
			seed(sub);
		}
		errno = 0;
	}
	if (errno != 0)
		die("read", dir);
	closedir(d);
}

// --- to a new root: what is the person's outside the folders both systems share

static int copied_top(const char *name)
{
	static const char *const never[] = { "nix", "dev", "Volumes", "tmp", "var", "lost+found", PREVIOUS, WORK, NULL };
	const struct entry *was = shipped(name);

	if (in_list(never, name, 0))
		return 0;
	return was == NULL || strcmp(name, "private") == 0 || strcmp(name, "Users") == 0 || strcmp(name, "opt") == 0;
}

static void copy_tops(void)
{
	char from[PATH_MAX], to[PATH_MAX];
	struct dirent *e;
	struct stat st;
	DIR *d = opendir(root);

	if (d == NULL)
		die("open", root);
	while (errno = 0, (e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0 || !copied_top(e->d_name))
			continue;
		join(from, root, e->d_name);
		if (lstat(join(to, stage, e->d_name), &st) == 0) {
			report("previous", e->d_name);
		} else {
			put(from, to, 1);
			if (strcmp(e->d_name, "private") != 0 && strcmp(e->d_name, "Users") != 0)
				report("kept", e->d_name);
		}
		errno = 0;
	}
	if (errno != 0)
		die("read", root);
	closedir(d);
}

// --- size: what that comes to, files counted as whole blocks

static unsigned long long bytes, files;

static void size_of(const char *path, const char *rel)
{
	char a[PATH_MAX], b[PATH_MAX];
	struct dirent *e;
	struct stat st;
	DIR *d;

	if (fleeting(rel) || lstat(path, &st) != 0)
		return;
	files++;
	// a file with more than one name counts once
	if (S_ISREG(st.st_mode) && st.st_nlink > 1) {
		if (*linked(&st) != NULL)
			return;
		remember(&st, "");
	}
	bytes += (unsigned long long)st.st_blocks * 512 + (S_ISDIR(st.st_mode) ? 4096 : 0);
	if (!S_ISDIR(st.st_mode) || (d = opendir(path)) == NULL)
		return;
	while ((e = readdir(d)) != NULL)
		if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
			size_of(join(a, path, e->d_name), join(b, rel, e->d_name));
	closedir(d);
}

static void size_walk(const char *rel)
{
	char dir[PATH_MAX], path[PATH_MAX], sub[PATH_MAX];
	const struct entry *was;
	struct dirent *e;
	DIR *d;

	if (*rel)
		join(dir, root, rel);
	else
		snprintf(dir, sizeof dir, "%s", root);
	if ((d = opendir(dir)) == NULL)
		return;
	while ((e = readdir(d)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		join(path, dir, e->d_name);
		if (*rel)
			join(sub, rel, e->d_name);
		else
			snprintf(sub, sizeof sub, "%s", e->d_name);
		was = shipped(sub);
		if (*rel == 0 && (copied_top(sub) || strcmp(sub, "nix") == 0))
			size_of(path, sub);
		else if (*rel == 0 && in_list(stays, sub, 0))
			continue;
		else if (was == NULL)
			size_of(path, sub);
		else if (was->type == 'd')
			size_walk(sub);
		else if (copied(sub))
			size_of(path, sub);
	}
	closedir(d);
}

// --- compare

static int same_xattrs(const char *a, const char *b)
{
	static char other[sizeof xnames];
	ssize_t n = list_xattr(a, xnames, sizeof xnames), m = list_xattr(b, other, sizeof other), k;

	if (n < 0 && (errno == ENOTSUP || errno == EPERM))
		return 1;
	// the order may be another one, so the lengths and each value
	if (n != m)
		return 0;
	for (char *p = xnames; p < xnames + n; p += strlen(p) + 1)
		if ((k = get_xattr(a, p, xvalue, sizeof xvalue)) < 0 || get_xattr(b, p, xother, sizeof xother) != k ||
		    memcmp(xvalue, xother, (size_t)k) != 0)
			return 0;
	return 1;
}

static int same_data(const char *a, const char *b)
{
	static uint8_t x[1 << 17], y[1 << 17];
	int fa = open(a, O_RDONLY | O_NOFOLLOW), fb = open(b, O_RDONLY | O_NOFOLLOW), same = fa >= 0 && fb >= 0;

	while (same) {
		ssize_t n = read(fa, x, sizeof x), got = 0, k = 1;

		if (n < 0)
			same = 0;
		while (same && got < n && (k = read(fb, y + got, (size_t)(n - got))) > 0)
			got += k;
		if (same && n == 0) {
			same = read(fb, y, 1) == 0;
			break;
		}
		same = same && got == n && memcmp(x, y, (size_t)n) == 0;
	}
	if (fa >= 0)
		close(fa);
	if (fb >= 0)
		close(fb);
	return same;
}

static int same_node(const char *from, const char *to)
{
	char ta[PATH_MAX], tb[PATH_MAX], ino[32];
	struct stat a, b;
	ssize_t n;

	if (lstat(from, &a) != 0 || lstat(to, &b) != 0 || a.st_mode != b.st_mode || !same_xattrs(from, to))
		return 0;
	if (geteuid() == 0 && (a.st_uid != b.st_uid || a.st_gid != b.st_gid))
		return 0;
#ifdef __APPLE__
	if (a.st_flags != b.st_flags)
		return 0;
#endif
	// the new system adds files to folders, which moves their time
	if (S_ISDIR(a.st_mode))
		return 1;
	if (MTIME(a).tv_sec != MTIME(b).tv_sec || MTIME(a).tv_nsec != MTIME(b).tv_nsec)
		return 0;
	if (S_ISLNK(a.st_mode))
		return (n = readlink(from, ta, sizeof ta)) >= 0 && readlink(to, tb, sizeof tb) == n && memcmp(ta, tb, (size_t)n) == 0;
	if (a.st_size != b.st_size)
		return 0;
	if (a.st_nlink > 1) {
		struct linked *l = *linked(&a);

		snprintf(ino, sizeof ino, "%llu", (unsigned long long)b.st_ino);
		if (l != NULL)
			return strcmp(l->to, ino) == 0;
		remember(&a, ino);
	}
	return same_data(from, to);
}

static int compare(const char *list)
{
	char from[PATH_MAX], to[PATH_MAX], *a = NULL, *b = NULL;
	size_t ca = 0, cb = 0;
	unsigned long long n = 0, bad = 0;
	FILE *f = fopen(list, "r");

	if (f == NULL)
		die("open", list);
	while (getdelim(&a, &ca, 0, f) > 0) {
		if (getdelim(&b, &cb, 0, f) <= 0)
			fail("the list is not whole:", list);
		n++;
		if (!same_node(join(from, root, a), join(to, stage, b))) {
			report("differs", b);
			bad++;
		}
	}
	if (ferror(f))
		die("read", list);
	fclose(f);
	printf("compared %llu, different %llu\n", n, bad);
	return bad != 0 || n == 0;
}

static void open_list(const char *list, const char *mode)
{
	if ((pairs = fopen(list, mode)) == NULL)
		die("open", list);
}

static void close_list(const char *list)
{
	if (fclose(pairs) != 0)
		die("write", list);
	pairs = NULL;
}

int cmd_files(int argc, char **argv)
{
	const char *cmd = argc > 0 ? argv[0] : "";

	if (argc == 3 && strcmp(cmd, "size") == 0) {
		root = argv[1];
		read_manifest(argv[2]);
		size_walk("");
		printf("%llu %llu\n", bytes, files);
	} else if (argc == 4 && strcmp(cmd, "nix") == 0) {
		char from[PATH_MAX], to[PATH_MAX];
		struct stat st;

		root = argv[1];
		stage = argv[2];
		open_list(argv[3], "w");
		if (lstat(join(from, root, "nix"), &st) == 0 && S_ISDIR(st.st_mode))
			put(from, join(to, stage, "nix"), 1);
		close_list(argv[3]);
	} else if (argc == 5 && strcmp(cmd, "copy") == 0) {
		root = argv[1];
		stage = argv[3];
		read_manifest(argv[2]);
		open_list(argv[4], "w");
		copy_tops();
		walk("");
		restored();
		close_list(argv[4]);
	} else if (argc == 4 && strcmp(cmd, "compare") == 0) {
		root = argv[1];
		stage = argv[2];
		return compare(argv[3]);
	} else if (argc == 4 && (strcmp(cmd, "carry") == 0 || strcmp(cmd, "seed") == 0)) {
		root = argv[1];
		stage = argv[3];
		read_manifest(argv[2]);
		if (cmd[0] == 'c') {
			walk("");
			restored();
		} else {
			seed("private");
		}
	} else {
		return 2;
	}
	return 0;
}
