// store.c - fingerprintd's records: small strict text files, written whole and renamed into place
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "store.h"
#include "fp_crypto.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FILE 4096

static const char user_magic[] = "fingerprintd user 1\n";
static const char machine_magic[] = "fingerprintd machine 1\n";
static int dirfd_ = -1;

int
store_label_ok(const char *s)
{
	size_t n = strlen(s);

	if (n == 0 || n > FP_LABEL_MAX)
		return 0;
	for (size_t i = 0; i < n; i++) {
		char c = s[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' ||
		    c == '-' || c == '_'))
			return 0;
	}
	return 1;
}

int
store_name_ok(const char *s)
{
	size_t n = strlen(s);

	if (n == 0 || n > FP_NAME_MAX)
		return 0;
	for (size_t i = 0; i < n; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9')))
			return 0;
	return 1;
}

static int
unhex(const char *s, size_t len, uint8_t *out, size_t n)
{
	if (len != 2 * n)
		return -1;
	for (size_t i = 0; i < n; i++) {
		int v = 0;
		for (int j = 0; j < 2; j++) {
			char c = s[2 * i + j];
			v <<= 4;
			if (c >= '0' && c <= '9')
				v |= c - '0';
			else if (c >= 'a' && c <= 'f')
				v |= c - 'a' + 10;
			else
				return -1;
		}
		out[i] = (uint8_t)v;
	}
	return 0;
}

static void
tohex(const uint8_t *b, size_t n, char *out)
{
	static const char d[] = "0123456789abcdef";

	for (size_t i = 0; i < n; i++) {
		out[2 * i] = d[b[i] >> 4];
		out[2 * i + 1] = d[b[i] & 15];
	}
	out[2 * n] = 0;
}

// the next line without its newline; every line must end in one
static int
next_line(const char **p, const char *end, const char **line, size_t *len)
{
	const char *nl = memchr(*p, '\n', (size_t)(end - *p));

	if (nl == NULL)
		return -1;
	*line = *p;
	*len = (size_t)(nl - *p);
	*p = nl + 1;
	return 0;
}

static int
starts(const char *line, size_t len, const char *key, const char **rest, size_t *rlen)
{
	size_t k = strlen(key);

	if (len <= k || memcmp(line, key, k) != 0)
		return 0;
	*rest = line + k;
	*rlen = len - k;
	return 1;
}

static int
number(const char *s, size_t n, uint32_t *v)
{
	uint32_t x = 0;

	if (n == 0 || n > 9)
		return -1;
	for (size_t i = 0; i < n; i++) {
		if (s[i] < '0' || s[i] > '9')
			return -1;
		x = x * 10 + (uint32_t)(s[i] - '0');
	}
	*v = x;
	return 0;
}

// hex of 1 to max bytes, its length in *n
static int
unhex_var(const char *s, size_t len, uint8_t *out, size_t max, size_t *n)
{
	if (len == 0 || len % 2 != 0 || len / 2 > max)
		return -1;
	*n = len / 2;
	return unhex(s, len, out, *n);
}

int
store_parse_user(const char *text, size_t n, struct fp_user *u)
{
	const char *p = text, *end = text + n, *line, *rest;
	size_t len, rlen;

	memset(u, 0, sizeof(*u));
	if (n > MAX_FILE || n < sizeof(user_magic) - 1 || memcmp(text, user_magic, sizeof(user_magic) - 1) != 0)
		return -1;
	p += sizeof(user_magic) - 1;
	if (next_line(&p, end, &line, &len) != 0 || !starts(line, len, "backend ", &rest, &rlen) ||
	    rlen > FP_NAME_MAX)
		return -1;
	memcpy(u->backend, rest, rlen);
	u->backend[rlen] = 0;
	if (!store_name_ok(u->backend))
		return -1;
	if (next_line(&p, end, &line, &len) != 0 || !starts(line, len, "userid ", &rest, &rlen) ||
	    unhex(rest, rlen, u->userid, FP_USER_LEN) != 0)
		return -1;
	if (next_line(&p, end, &line, &len) != 0 || !starts(line, len, "fails ", &rest, &rlen) ||
	    number(rest, rlen, &u->fails) != 0)
		return -1;
	while (p < end) {
		struct fp_finger *f;
		const char *sp;
		size_t hl;

		if (u->count >= FP_MAX_FINGERS || next_line(&p, end, &line, &len) != 0 ||
		    !starts(line, len, "finger ", &rest, &rlen) || (sp = memchr(rest, ' ', rlen)) == NULL)
			return -1;
		f = &u->f[u->count];
		hl = (size_t)(sp - rest);
		if (unhex_var(rest, hl, f->ref, FP_REF_MAX, &f->ref_len) != 0 || rlen - hl - 1 > FP_LABEL_MAX)
			return -1;
		memcpy(f->label, sp + 1, rlen - hl - 1);
		f->label[rlen - hl - 1] = 0;
		if (!store_label_ok(f->label))
			return -1;
		u->count++;
	}
	return 0;
}

int
store_format_user(const struct fp_user *u, char *out, size_t cap)
{
	char id[2 * FP_USER_LEN + 1], ref[2 * FP_REF_MAX + 1];
	size_t off;
	int n;

	if (!store_name_ok(u->backend))
		return -1;
	tohex(u->userid, FP_USER_LEN, id);
	n = snprintf(out, cap, "%sbackend %s\nuserid %s\nfails %u\n", user_magic, u->backend, id, u->fails);
	if (n < 0 || (size_t)n >= cap)
		return -1;
	off = (size_t)n;
	for (int i = 0; i < u->count && i < FP_MAX_FINGERS; i++) {
		if (!store_label_ok(u->f[i].label) || u->f[i].ref_len == 0 || u->f[i].ref_len > FP_REF_MAX)
			return -1;
		tohex(u->f[i].ref, u->f[i].ref_len, ref);
		n = snprintf(out + off, cap - off, "finger %s %s\n", ref, u->f[i].label);
		if (n < 0 || (size_t)n >= cap - off)
			return -1;
		off += (size_t)n;
	}
	return (int)off;
}

int
store_parse_machine(const char *text, size_t n, uint8_t secret[FP_SECRET_LEN], uint8_t pin[FP_PIN_MAX],
    size_t *pin_len)
{
	const char *p = text, *end = text + n, *line, *rest;
	size_t len, rlen;

	*pin_len = 0;
	if (n > MAX_FILE || n < sizeof(machine_magic) - 1 || memcmp(text, machine_magic, sizeof(machine_magic) - 1) != 0)
		return -1;
	p += sizeof(machine_magic) - 1;
	if (next_line(&p, end, &line, &len) != 0 || !starts(line, len, "secret ", &rest, &rlen) ||
	    unhex(rest, rlen, secret, FP_SECRET_LEN) != 0)
		return -1;
	if (p == end)
		return 0;
	if (next_line(&p, end, &line, &len) != 0 || !starts(line, len, "pin ", &rest, &rlen) ||
	    unhex_var(rest, rlen, pin, FP_PIN_MAX, pin_len) != 0) {
		*pin_len = 0;
		return -1;
	}
	if (p != end) {
		*pin_len = 0;
		return -1;
	}
	return 0;
}

int
store_open(const char *dir, uid_t owner, gid_t group)
{
	struct stat st;

	if (mkdir(dir, 0700) != 0 && errno != EEXIST)
		return -1;
	dirfd_ = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (dirfd_ < 0)
		return -1;
	if (owner != (uid_t)-1 && fchown(dirfd_, owner, group) != 0)
		return -1;
	if (fchmod(dirfd_, 0700) != 0 || fstat(dirfd_, &st) != 0 || !S_ISDIR(st.st_mode))
		return -1;
	return 0;
}

// a file of ours: regular, ours, nobody else may read it, small
static int
read_file(const char *name, char *buf, size_t cap, size_t *n)
{
	struct stat st;
	ssize_t got;
	int fd = openat(dirfd_, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);

	if (fd < 0)
		return errno == ENOENT ? 1 : -1;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077) != 0 ||
	    st.st_size <= 0 || (size_t)st.st_size >= cap) {
		close(fd);
		return -1;
	}
	got = read(fd, buf, (size_t)st.st_size);
	close(fd);
	if (got != st.st_size)
		return -1;
	*n = (size_t)got;
	return 0;
}

static int
write_file(const char *name, const char *buf, size_t n)
{
	char tmp[64];
	int fd, ok;

	if (snprintf(tmp, sizeof(tmp), ".%s.new", name) >= (int)sizeof(tmp))
		return -1;
	unlinkat(dirfd_, tmp, 0);
	fd = openat(dirfd_, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0)
		return -1;
	ok = write(fd, buf, n) == (ssize_t)n && fsync(fd) == 0;
	ok &= close(fd) == 0;
	if (!ok || renameat(dirfd_, tmp, dirfd_, name) != 0) {
		unlinkat(dirfd_, tmp, 0);
		return -1;
	}
	return 0;
}

static int
machine_name(const char *backend, char *name, size_t cap)
{
	if (!store_name_ok(backend))
		return -1;
	return snprintf(name, cap, "machine.%s", backend) < (int)cap ? 0 : -1;
}

static int
write_machine(const char *name, const uint8_t secret[FP_SECRET_LEN], const uint8_t *pin, size_t pin_len)
{
	char buf[MAX_FILE], s[2 * FP_SECRET_LEN + 1], k[2 * FP_PIN_MAX + 1];
	int r, len;

	if (pin_len > FP_PIN_MAX)
		return -1;
	tohex(secret, FP_SECRET_LEN, s);
	if (pin_len) {
		tohex(pin, pin_len, k);
		len = snprintf(buf, sizeof(buf), "%ssecret %s\npin %s\n", machine_magic, s, k);
	} else {
		len = snprintf(buf, sizeof(buf), "%ssecret %s\n", machine_magic, s);
	}
	r = len > 0 && (size_t)len < sizeof(buf) ? write_file(name, buf, (size_t)len) : -1;
	fpc_wipe(buf, sizeof(buf));
	fpc_wipe(s, sizeof(s));
	return r;
}

int
store_machine(const char *backend, uint8_t secret[FP_SECRET_LEN], uint8_t pin[FP_PIN_MAX], size_t *pin_len)
{
	char buf[MAX_FILE], name[64];
	size_t n;
	int r;

	*pin_len = 0;
	if (machine_name(backend, name, sizeof(name)) != 0)
		return -1;
	r = read_file(name, buf, sizeof(buf), &n);
	if (r == 0) {
		r = store_parse_machine(buf, n, secret, pin, pin_len);
		fpc_wipe(buf, sizeof(buf));
		return r;
	}
	if (r < 0 || fpc_random(secret, FP_SECRET_LEN) != 0)
		return -1;
	return write_machine(name, secret, NULL, 0);
}

int
store_pin(const char *backend, const uint8_t *pin, size_t len)
{
	uint8_t secret[FP_SECRET_LEN], old[FP_PIN_MAX];
	size_t old_len;
	char name[64];
	int r;

	if (len == 0 || len > FP_PIN_MAX || machine_name(backend, name, sizeof(name)) != 0)
		return -1;
	r = store_machine(backend, secret, old, &old_len);
	if (r == 0)
		r = old_len ? -1 : write_machine(name, secret, pin, len);
	fpc_wipe(secret, sizeof(secret));
	return r;
}

static void
user_name(uid_t uid, char *name, size_t cap)
{
	snprintf(name, cap, "user.%u", (unsigned)uid);
}

int
store_load(uid_t uid, struct fp_user *u)
{
	char name[32], buf[MAX_FILE];
	size_t n;
	int r;

	user_name(uid, name, sizeof(name));
	r = read_file(name, buf, sizeof(buf), &n);
	if (r != 0)
		return r;
	return store_parse_user(buf, n, u);
}

int
store_save(uid_t uid, const struct fp_user *u)
{
	char name[32], buf[MAX_FILE];
	int n;

	user_name(uid, name, sizeof(name));
	n = store_format_user(u, buf, sizeof(buf));
	return n < 0 ? -1 : write_file(name, buf, (size_t)n);
}

int
store_remove(uid_t uid)
{
	char name[32];

	user_name(uid, name, sizeof(name));
	return unlinkat(dirfd_, name, 0) == 0 || errno == ENOENT ? 0 : -1;
}

int
store_new(struct fp_user *u, const char *backend)
{
	memset(u, 0, sizeof(*u));
	if (!store_name_ok(backend))
		return -1;
	snprintf(u->backend, sizeof(u->backend), "%s", backend);
	return fpc_random(u->userid, FP_USER_LEN);
}
