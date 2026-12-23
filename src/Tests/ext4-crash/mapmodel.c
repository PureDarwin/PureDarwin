// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// mapmodel DIR SEED ROUNDS - read() and write() on a file that is mapped, every byte compared with a model in memory:
// two processes on neighbouring parts, growing by O_APPEND, holes, user buffers that end in the middle, a full disk
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
#ifndef MAP_ANON
#define MAP_ANON MAP_ANONYMOUS
#endif
enum { MAX = 24 << 20, PART = 150001, BUF = 400000 };
static unsigned long rs; static long rounds; static int bad; static char *model, *buf, *edge; static const char *what; static long pg;
static unsigned long rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static void fail(const char *s, long a, long b) { if (bad++ < 5) printf("  BAD %s: %s %ld %ld errno %d\n", what, s, a, b, errno); }
static void fill(char *b, long n) { for (long i = 0; i < n; i++) b[i] = (char)(rnd() >> 11 | 1); }
static char *shared(long n) { char *p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0); if (p == MAP_FAILED) { perror("mmap"); exit(1); } return p; }
static long fsize(int f) { struct stat s; fstat(f, &s); return (long)s.st_size; }
static void check(int f, long size) { // by read, by the mapping, and by a new mapping once the pages were dropped
	static char b[70001]; if (fsize(f) != size) fail("size", fsize(f), size);
	for (long o = 0; o < size;) { long r = pread(f, b, sizeof b, o); if (r <= 0) { fail("read", o, r); return; } if (memcmp(b, model + o, r)) { long i = 0; while (b[i] == model[o + i]) i++; fail("read differs", o + i, size); break; } o += r; }
	if (!size) return; char *m = mmap(0, size, PROT_READ, MAP_SHARED, f, 0); if (memcmp(m, model, size)) fail("mapping differs", 0, size);
	fsync(f); msync(m, size, MS_SYNC | MS_INVALIDATE); if (memcmp(m, model, size)) { long i = 0; while (m[i] == model[i]) i++; fail("disk differs", i, size); } munmap(m, size);
}
static int file(const char *n, long size) { int f = open(n, O_CREAT | O_TRUNC | O_RDWR, 0644); fill(model, size); for (long o = 0; o < size;) { long r = write(f, model + o, size - o); if (r <= 0) { perror(n); exit(1); } o += r; } return f; }
static int rd(int f, long o, long n) { // read in one go or in pieces, compared with the model
	struct iovec v[3]; long a = rnd() % (n + 1), b = rnd() % (n - a + 1), r; v[0].iov_base = buf; v[0].iov_len = a; v[1].iov_base = buf + a; v[1].iov_len = b; v[2].iov_base = buf + a + b; v[2].iov_len = n - a - b;
	if (rnd() & 1) { lseek(f, o, SEEK_SET); r = readv(f, v, 3); } else r = pread(f, buf, n, o); return r != n || memcmp(buf, model + o, n);
}
static void parts(void) { // one process writes the even parts, one stores into the odd ones, both check their own both ways
	long size = MAX / 2; int f = file(what, size); char *m = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0); pid_t p = fork(); int st, g = open(what, O_RDWR); if (p == 0) { rs ^= 0x5bd1e995; bad = 0; }
	for (long i = 0; i < rounds; i++) {
		long k = rnd() % (size / PART / 2) * 2 + (p == 0), a = rnd() % PART, n = 1 + rnd() % (PART - a), o = k * PART + a;
		if (i % 3) { fill(buf, n); memcpy(model + o, buf, n); if (p == 0) memcpy(m + o, buf, n); else if (pwrite(g, buf, n, o) != n) fail("pwrite", o, n); }
		else if (memcmp(m + o, model + o, n)) fail("own part by mapping", o, n); else if (rd(g, o, n)) fail("own part by read", o, n);
	}
	if (p == 0) _exit(bad != 0); waitpid(p, &st, 0); if (st) fail("the storing process", st, 0); check(f, size); munmap(m, size); close(g); close(f);
}
static void grow(void) { // appends, while another process reads what is there already through a mapping of the whole range
	volatile long *done = (volatile long *)shared(4096); int f = file(what, 5000), a = open(what, O_WRONLY | O_APPEND), st; long size = 5000; *done = size; ftruncate(f, size); char *m = mmap(0, MAX, PROT_READ, MAP_SHARED, f, 0); pid_t p = fork();
	if (p == 0) { bad = 0; rs ^= 77; long s; while ((s = *done) > 0) { long o = rnd() % s, n = 1 + rnd() % (s - o); if (n > 100000) n = 100000; if (memcmp(m + o, model + o, n)) { fail("mapped part", o, n); break; } } _exit(bad != 0); }
	while (1) { long n = 1 + rnd() % (rnd() % 4 ? 9000 : BUF); if (size + n > MAX) break; fill(buf, n); memcpy(model + size, buf, n); if (write(a, buf, n) != n) { fail("append", size, n); break; } size += n; __sync_synchronize(); *done = size; }
	usleep(100000); *done = 0; waitpid(p, &st, 0); if (st) fail("the reading process", st, 0); check(f, size); munmap(m, MAX); close(a); close(f);
}
static void holes(void) { // writes far apart in an empty mapped file, also over its end, and truncation
	int f = file(what, 0); char *m = mmap(0, MAX, PROT_READ, MAP_SHARED, f, 0); long size = 0; memset(model, 0, MAX);
	for (long i = 0; i < rounds; i++) { long o = rnd() % (MAX - BUF), n = 1 + rnd() % (rnd() % 3 ? 5000 : BUF);
		if (i % 40 == 39) { long s = rnd() % MAX; if (ftruncate(f, s)) fail("truncate", s, 0); if (s < size) memset(model + s, 0, size - s); size = s; continue; }
		fill(buf, n); memcpy(model + o, buf, n); if (pwrite(f, buf, n, o) != n) fail("pwrite", o, n); if (o + n > size) size = o + n; if (i % 100 == 0) { check(f, size); if (size && m[size / 2] != model[size / 2]) fail("old mapping", size / 2, 0); } }
	check(f, size); munmap(m, MAX); close(f);
}
// after a write that got only part of its way: what it counted is there, the rest is the old or the new data, nothing else
static long after(int f, long o, long n, const char *src, long r, long size, long usable) {
	static char *b; if (!b) b = malloc(BUF); long now = fsize(f), want = r > 0 && o + r > size ? o + r : size, end = o + n < now ? o + n : now;
	if (r < 0 && errno != EFAULT && errno != ENOSPC) fail("errno of a write", r, errno); if (r > usable) fail("wrote more than the buffer had", r, usable); if (now != want) { fail("size after a part", now, want); }
	if (r > 0) memcpy(model + o, src, r); if (end > o && pread(f, b, end - o, o) != end - o) { fail("read after a part", o, end); return now; }
	for (long i = 0; i < end - o; i++) if (b[i] != model[o + i]) { if (i < usable && b[i] == src[i] && o + i < size) model[o + i] = b[i]; else { fail(i < r ? "counted byte differs" : "byte that is neither old nor new", o + i, r); break; } }
	return now;
}
static void broken(void) { // the user buffer ends in memory that cannot be touched
	long size = 3 << 20; int f = file(what, size); char *m = mmap(0, MAX, PROT_READ, MAP_SHARED, f, 0), t[16]; int n1 = 0, n2 = 0; if (m[1] != model[1]) fail("map", 0, 0);
	for (long i = 0; i < rounds; i++) { long good = rnd() % (rnd() % 3 ? 5000 : BUF / 2), n = good + 1 + rnd() % 100000, o = rnd() % 4 ? rnd() % (size - n) : size - rnd() % 3000; char *p = edge - good; if (size > MAX - 2 * BUF) break;
		fill(p, good); lseek(f, o, SEEK_SET); errno = 0; long r = write(f, p, n); if (r >= 0) n1++; else n2++; long s = after(f, o, n, p, r, size, good); size = s;
		if (r >= 0 && lseek(f, 0, SEEK_CUR) != o + r) fail("position", lseek(f, 0, SEEK_CUR), o + r);
		errno = 0; r = pread(f, p, n, o); if (r > good) fail("read more than the buffer holds", r, good); if (r > 0 && memcmp(p, model + o, r)) fail("part read", o, r); if (pread(f, t, 16, 0) != 16 || memcmp(t, model, 16)) fail("start", 0, 0); if (bad > 5) break; }
	printf("  broken buffers: %d short, %d refused\n", n1, n2); check(f, size); munmap(m, MAX); close(f);
}
static void full(void) { // the disk fills up in the middle of a write, space comes back, again
	int f = file(what, 100000), b, k = 0; long size = 100000, r; char *m = mmap(0, MAX, PROT_READ, MAP_SHARED, f, 0); static char z[1 << 20]; int shorts = 0, refused = 0; if (m[1] != model[1]) fail("map", 0, 0);
	b = open("ballast", O_CREAT | O_TRUNC | O_RDWR, 0644); while ((r = write(b, z, sizeof z)) > 0) k++; fsync(b);
	for (int i = 0; i < 40 && size < MAX - 3 * BUF && !bad; i++) { long s = fsize(b); ftruncate(b, s - 200000 - rnd() % 200000); fsync(b);
		for (int j = 0; j < 40; j++) { long n = 1 + rnd() % BUF; fill(buf, n); lseek(f, size, SEEK_SET); errno = 0; r = write(f, buf, n); if (r != n) r < 0 ? refused++ : shorts++; size = after(f, size, n, buf, r, size, n); if (r < 0) break; if (size > MAX - 2 * BUF) break; } }
	printf("  full disk: ballast %d MB, %d short writes, %d refused\n", k, shorts, refused); close(b); unlink("ballast"); check(f, size); munmap(m, MAX); close(f);
}
int main(int c, char **v) {
	static const struct { const char *n; void (*f)(void); } t[] = { { "parts", parts }, { "grow", grow }, { "holes", holes }, { "broken", broken }, { "full", full } }; int bads = 0;
	setvbuf(stdout, 0, _IOLBF, 0); if (chdir(v[1])) return 1; pg = getpagesize(); rounds = atol(v[3]); model = shared(MAX); buf = malloc(BUF); edge = shared(BUF + pg); edge += BUF / pg * pg; if (mprotect(edge, pg, PROT_NONE)) perror("mprotect");
	for (int i = 0; i < 5; i++) { what = t[i].n; bad = 0; rs = atol(v[2]) * 2654435761u + i + 1; t[i].f(); printf("MAPMODEL %s: %s\n", what, bad ? "FAILED" : "ok"); bads += bad != 0; }
	return bads != 0;
}
