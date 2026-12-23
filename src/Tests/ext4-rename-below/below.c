// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// below cases|race DIR - moves directories around in the empty DIR of a running system. None may end up below itself,
// it would be gone from the tree with all its files, and e2fsck does not see that. xnu refuses only the first two levels
// race lets two threads move x below y and y below x at the same time
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#ifndef RENAME_SWAP
#define RENAME_SWAP 2
#define RENAME_EXCL 4
#endif
int renamex_np(const char *, const char *, unsigned);
static int bad;
static void put(const char *p) { int f = open(p, O_CREAT | O_WRONLY | O_TRUNC, 0644); if (f < 0 || write(f, "content\n", 8) != 8) { printf("BAD make %s: %s\n", p, strerror(errno)); bad++; } close(f); }
static int has(const char *p) { char b[16]; int f = open(p, O_RDONLY), n = f < 0 ? -1 : (int)read(f, b, sizeof b); if (f >= 0) close(f); return n == 8 && !memcmp(b, "content\n", 8); }
static void dir(const char *p) { if (mkdir(p, 0755)) { printf("BAD mkdir %s: %s\n", p, strerror(errno)); bad++; } }
static ino_t ino(const char *p) { struct stat s; return stat(p, &s) ? 0 : s.st_ino; }
static int links(const char *p) { struct stat s; return stat(p, &s) ? -1 : (int)s.st_nlink; }
static void want(const char *what, int r, int e, int good)
{
	int got = r ? errno : 0;
	printf("%s %s: %s\n", got == e && good ? "OK " : "BAD", what, got ? strerror(got) : "done");
	if (got != e || !good) bad++;
}
#define REN(what, a, b, e, good) do { int r_ = rename(a, b), s_ = errno; int g_ = (good); errno = s_; want(what, r_, e, g_); } while (0)
static int rounds = 4000, won[2], both, none;
static volatile int turn, done_[2];
static int res[2];
static void *racer(void *v)
{
	int me = (int)(long)v, i;
	for (i = 1; i <= rounds; i++) {
		while (turn < i) ;
		res[me] = me ? rename("r/y", "r/x/in/y") : rename("r/x", "r/y/in/x");
		__sync_synchronize(); done_[me] = i;
	}
	return 0;
}
int main(int argc, char **argv)
{
	if (argc < 3 || chdir(argv[2])) { perror("usage"); return 2; }
	if (!strcmp(argv[1], "cases")) {
		char p[4000]; int i;
		dir("s"); dir("s/x"); dir("s/y"); dir("s/x/d"); dir("s/x/d/sub"); put("s/x/d/f");
		REN("to a sibling", "s/x/d", "s/y/d", 0, has("s/y/d/f") && ino("s/y/d/..") == ino("s/y") && links("s/x") == 2 && links("s/y") == 3);
		REN("up one", "s/y/d", "s/d", 0, has("s/d/f") && ino("s/d/..") == ino("s") && links("s/y") == 2);
		dir("s/x/k"); dir("s/x/k/e"); put("s/x/k/e/f");
		REN("up to the top", "s/x/k/e", "e", 0, has("e/f") && ino("e/..") == ino("."));
		REN("in the same directory", "s/d", "s/d2", 0, has("s/d2/f"));
		dir("s/y/empty");
		REN("over an empty directory", "s/d2", "s/y/empty", 0, has("s/y/empty/f") && links("s/y") == 3 && ino("s/y/empty/..") == ino("s/y"));
		dir("n");
		REN("over a full directory", "n", "s/y/empty", ENOTEMPTY, has("s/y/empty/f"));
		dir("a"); dir("a/b"); dir("a/b/c"); put("a/file"); put("a/b/file");
		REN("onto itself", "a", "a", 0, has("a/file"));
		REN("directly below, new name", "a", "a/new", EINVAL, has("a/file"));
		REN("directly below, existing name", "a", "a/b", EINVAL, has("a/file"));
		REN("two below, new name", "a", "a/b/new", EINVAL, has("a/file") && has("a/b/file"));
		REN("two below, existing name", "a", "a/b/c", EINVAL, has("a/file") && has("a/b/file"));
		REN("three below", "a", "a/b/c/new", EINVAL, has("a/file") && has("a/b/file"));
		REN("a directory over its parent", "a/b", "a", ENOTEMPTY, has("a/b/file"));
		REN("a file below its own directory", "a/file", "a/b/c/file", 0, has("a/b/c/file"));
		strcpy(p, "deep"); dir(p);
		for (i = 0; i < 100; i++) { strcat(p, "/l"); dir(p); }
		strcat(p, "/new");
		REN("100 below", "deep", p, EINVAL, ino("deep/l/l/l") != 0);
		REN("a directory to 100 below another", "n", p, 0, ino(p) != 0);
		{ int r = renamex_np("a", "a/b/x", RENAME_EXCL); int e = errno; int g = has("a/b/file"); errno = e; want("exclusive, two below", r, EINVAL, g);
		  r = renamex_np("a", "s", RENAME_SWAP); e = errno; g = has("a/b/file") && ino("s/y") != 0; printf("NOTE swap of two directories: %s\n", r ? strerror(e) : "done"); if (r && !g) bad++;
		  if (r == 0) (void)renamex_np("a", "s", RENAME_SWAP);
		  r = renamex_np("a", "a/b", RENAME_SWAP); e = errno; printf("%s swap with its own child: %s\n", r && has("a/b/file") ? "OK " : "BAD", r ? strerror(e) : "done"); if (!r) bad++; }
	} else {
		pthread_t t[2]; int i;
		dir("r"); dir("r/x"); dir("r/x/in"); dir("r/y"); dir("r/y/in"); put("r/x/f"); put("r/y/f");
		ino_t x = ino("r/x"), y = ino("r/y");
		for (i = 0; i < 2; i++) pthread_create(&t[i], 0, racer, (void *)(long)i);
		for (i = 1; i <= rounds; i++) {
			turn = i; while (done_[0] < i || done_[1] < i) usleep(50);
			if (!res[0]) won[0]++;
			if (!res[1]) won[1]++;
			if (!res[0] && !res[1]) both++;
			if (res[0] && res[1]) none++;
			if (!res[0] && rename("r/y/in/x", "r/x")) { printf("BAD round %d: moving x back: %s\n", i, strerror(errno)); bad++; break; }
			if (!res[1] && rename("r/x/in/y", "r/y")) { printf("BAD round %d: moving y back: %s\n", i, strerror(errno)); bad++; break; }
			if (ino("r/x") != x || ino("r/y") != y || !has("r/x/f") || !has("r/y/f")) { printf("BAD round %d: a directory is gone\n", i); bad++; break; }
		}
		printf("race: %d rounds, x won %d, y won %d, both %d, none %d\n", i - 1, won[0], won[1], both, none);
		if (both || !won[0] || !won[1]) { printf("BAD race\n"); bad++; }
		if (bad) _exit(1);
	}
	sync();
	printf("RESULT %s: %d bad\n", argv[1], bad);
	return bad != 0;
}
