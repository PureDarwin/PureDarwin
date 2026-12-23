// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// selfmap DIR - writes whose source is a mapping of a file on the same disk, of the same file or of one another thread
// writes to meanwhile. The pages are dropped first, so the copy inside write() has to page in. Exit 3 when stuck
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
static _Atomic long ticks; static const char *what = "start"; static int bad;
static void *watch(void *a) { long w = -1; int n = 0; for (;;) { sleep(1); long t = ticks; n = t == w ? n + 1 : 0; w = t; if (n == 25) { printf("HUNG in %s\n", what); fflush(stdout); _exit(3); } } return a; }
static void fail(const char *s, long a, long b) { printf("  BAD %s: %s %ld %ld errno %d\n", what, s, a, b, errno); bad++; }
static unsigned char pat(long i, int seed) { return (unsigned char)(i * 7 + i / 4096 * 13 + seed); }
static int make(const char *n, long size, int seed) { char *b = malloc(size); for (long i = 0; i < size; i++) b[i] = (char)pat(i, seed); int f = open(n, O_CREAT | O_TRUNC | O_RDWR | O_APPEND, 0644); if (write(f, b, size) != size) fail("make", size, 0); free(b); fsync(f); return f; }
static char *map(int f, long size) { char *m = mmap(0, size, PROT_READ, MAP_SHARED, f, 0); if (m == MAP_FAILED) fail("mmap", size, 0); return m; }
static int resident(char *m, long size) { long n = (size + 4095) / 4096, r = 0; char *v = malloc(n); mincore(m, size, v); for (long i = 0; i < n; i++) r += v[i] & 1; free(v); return (int)r; }
static void drop(char *m, long size) { msync(m, size, MS_SYNC | MS_INVALIDATE); }
static void self(const char *n, long size) {
	int f = make(n, size, 1); char *m = map(f, size); what = n; drop(m, size); int before = resident(m, size);
	long r = write(f, m, size); struct stat s; fstat(f, &s); if (r != size || s.st_size != 2 * size) fail("append", r, (long)s.st_size);
	char *w = map(f, 2 * size); drop(w, 2 * size); for (long i = 0; i < 2 * size; i++) if ((unsigned char)w[i] != pat(i % size, 1)) { fail("content", i, w[i]); break; }
	printf("%s: size %ld, resident before the write %d of %ld pages\n", n, size, before, (size + 4095) / 4096); munmap(w, 2 * size); munmap(m, size); close(f); ticks++;
}
struct pair { int f; char *from; int seed; long total; }; enum { CH = 300000, SZ = 6000000, ROUNDS = 120 };
static void *cross(void *a) { struct pair *p = a; for (int i = 0; i < ROUNDS; i++) { long o = (long)i * 49157 % (SZ - CH); if (i % 3 == 0) drop(p->from, SZ); long r = write(p->f, p->from + o, CH); if (r != CH) fail("cross write", r, i); else p->total += r; ticks++; } return 0; }
static void check(int f, int own, int other) {
	long total = SZ + (long)ROUNDS * CH; char *w = map(f, total); drop(w, total); for (long i = 0; i < SZ; i++) if ((unsigned char)w[i] != pat(i, own)) { fail("own part", i, 0); break; }
	for (int k = 0; k < ROUNDS; k++) { long o = (long)k * 49157 % (SZ - CH); for (long i = 0; i < CH; i++) if ((unsigned char)w[SZ + (long)k * CH + i] != pat(o + i, other)) { fail("copied part", k, i); goto out; } } out: munmap(w, total);
}
static void inside(void) { // the same page is source and target
	int f = make("inside", 1 << 20, 3); char *m = map(f, 1 << 20); int g = open("inside", O_RDWR);
	for (int i = 0; i < 50; i++) { drop(m, 1 << 20); long o = (long)i * 4096; if (pwrite(g, m + o + 100, 1000, o + 2000) != 1000) fail("pwrite", i, 0); ticks++; }
	for (int i = 0; i < 50; i++) if (memcmp(m + i * 4096 + 100, m + i * 4096 + 2000, 1000)) { fail("content", i, 0); break; }
}
static void rd(int flags, const char *n) { // read() into a mapping of the file it reads
	int f = make(n, 1 << 20, 3); char *m = mmap(0, 1 << 20, PROT_READ | PROT_WRITE, flags, f, 0), *w = map(f, 1 << 20); drop(w, 1 << 20);
	for (int i = 0; i < 50; i++) { long o = (long)i * 4096; if (pread(f, m + o + 100, 1000, o + 2000) != 1000) fail("pread", i, 0); for (int k = 0; k < 1000; k++) if ((unsigned char)m[o + 100 + k] != pat(o + 2000 + k, 3)) { fail("content", i, k); return; } ticks++; }
}
static void two(void) {
	pthread_t a, b; int x = make("x", SZ, 5), y = make("y", SZ, 9); struct pair p = { x, map(y, SZ), 0, 0 }, q = { y, map(x, SZ), 0, 0 };
	pthread_create(&a, 0, cross, &p); pthread_create(&b, 0, cross, &q); pthread_join(a, 0); pthread_join(b, 0); check(x, 5, 9); check(y, 9, 5);
}
static void one(int k) {
	pthread_t t; pthread_create(&t, 0, watch, 0);
	switch (k) { case 0: self("append-pages", 8 << 20); break; case 1: self("append-odd", (8 << 20) + 1234); break; case 2: self("append-small", 700); break; case 3: inside(); break; case 4: two(); break; case 5: rd(MAP_SHARED, "read-shared"); break; case 6: rd(MAP_PRIVATE, "read-private"); break; }
	_exit(bad != 0);
}
int main(int c, char **v) { // every case in a process of its own, a stuck one cannot be killed
	static const char *n[] = { "append-pages", "append-odd", "append-small", "inside", "two-files", "read-shared", "read-private" }; int bads = 0;
	if (chdir(v[1])) return 1; setvbuf(stdout, 0, _IOLBF, 0);
	for (int k = 0; k < 7; k++) { what = n[k]; pid_t p = fork(); if (p == 0) one(k); int st = -1, i; for (i = 0; i < 600 && waitpid(p, &st, WNOHANG) == 0; i++) usleep(50000); printf("CASE %s: %s\n", n[k], i == 600 ? "HUNG" : st == 0 ? "ok" : "FAILED"); bads += st != 0; }
	printf("RESULT selfmap: %d of 7 bad\n", bads); return bads != 0;
}
