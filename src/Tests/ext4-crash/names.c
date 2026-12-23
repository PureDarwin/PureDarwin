// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// names SCENARIO DIR PROCESSES SECONDS - several programs working on the same names, as they do in normal use.
// Every process also keeps private files nobody else touches and checks them: a damaged one means mixed up data
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>
enum { OWN = 24, OWNSIZE = 6000, MAXID = 400000 };
static struct shared { _Atomic long ops, own_bad, own_gone, bad, lost, twice, odd; _Atomic int err[128]; _Atomic int id; unsigned char made[MAXID], seen[MAXID]; } *sh;
static int me, gen[OWN]; static unsigned rs;
static unsigned rnd(void) { return (unsigned)rand_r(&rs); }
static void note(int r) { if (r < 0 && errno < 128) sh->err[errno]++; }
static int put(const char *p, int flags, const char *b, int n) { int f = open(p, flags | O_CREAT | O_WRONLY, 0644), r; if (f < 0) return -1; r = write(f, b, n) == n ? 0 : -1; close(f); return r; }
static int get(const char *p, char *b, int n) { int f = open(p, O_RDONLY), r; if (f < 0) return -1; r = (int)read(f, b, n); close(f); return r; }
static void own_fill(int k, char *b) { for (int i = 0; i < OWNSIZE; i++) b[i] = 0; for (int i = 0; i + 16 <= OWNSIZE; i += 16) snprintf(b + i, 16, "%d.%d.%d.%d", me, k, gen[k], i); }
static void own_check(int k, const char *when) {
	char p[64], b[OWNSIZE + 100], w[OWNSIZE]; int n; if (!gen[k]) return;
	snprintf(p, sizeof p, "own-%d-%d", me, k); own_fill(k, w); n = get(p, b, sizeof b);
	if (n < 0) { if (sh->own_gone++ < 3) printf("  %s: %s errno %d\n", when, p, errno); } else if (n != OWNSIZE || memcmp(b, w, OWNSIZE)) { if (sh->own_bad++ < 3) printf("  %s: %s size %d differs, starts '%.12s'\n", when, p, n, b); }
}
static void own_step(void) {
	int k = rnd() % OWN; char p[64], b[OWNSIZE]; snprintf(p, sizeof p, "own-%d-%d", me, k); own_check(k, "own");
	unlink(p); gen[k]++; own_fill(k, b); if (put(p, O_EXCL, b, OWNSIZE)) { if (sh->odd++ < 3) printf("  own create %s errno %d\n", p, errno); gen[k] = 0; }
}
static void rmtree(const char *d) { char e[600]; struct dirent *x; DIR *f = opendir(d); if (!f) return; while ((x = readdir(f))) if (strcmp(x->d_name, ".") && strcmp(x->d_name, "..")) { snprintf(e, sizeof e, "%s/%s", d, x->d_name); if (unlink(e)) rmdir(e); } closedir(f); note(rmdir(d)); }
static char big[20000];
static void check_doc(const char *p) { // every line names the version, and its size follows from it
	char b[20000]; int r = get(p, b, sizeof b), id, i; if (r <= 0) { if (r == 0) sh->bad++; return; }
	id = atoi(b); for (i = 0; i + 16 <= r && !memcmp(b + i, b, 16); i += 16); if (!id || i + 16 <= r || r != 4096 + id % 5 * 3000) { if (sh->bad++ < 3) printf("  %s: version %d size %d differs at %d\n", p, id, r, i); }
}
static void step(const char *s, int n) {
	char p[64], q[64], b[8192]; int i, r;
	if (!strcmp(s, "save")) { // write a new version aside, then rename it over the document
		snprintf(p, sizeof p, "doc.tmp%d", me); memset(b, 'a' + me, sizeof b); note(put(p, O_TRUNC, b, sizeof b)); note(rename(p, "doc"));
		if ((r = get("doc", b, sizeof b)) >= 0) { for (i = 1; i < r && b[i] == b[0]; i++); if (r != sizeof b || i < r) { if (sh->bad++ < 5) printf("  doc: size %d first %d differs at %d\n", r, r > 0 ? b[0] : 0, i); } } else sh->lost++;
	} else if (!strcmp(s, "backup")) { // an editor that keeps the old version: move it aside, rename the new one in place
		int id = ++sh->id, size = 4096 + id % 5 * 3000; if (id >= MAXID) return; snprintf(p, sizeof p, "doc.tmp%d", me); snprintf(q, sizeof q, "doc.bak.%d.%d", me, n % 200);
		for (i = 0; i + 16 <= size; i += 16) snprintf(b, 16, "%08d", id), memcpy(big + i, b, 16);
		note(put(p, O_TRUNC, big, size)); if (n % 2) rename("doc", q); note(rename(p, "doc"));
		snprintf(q, sizeof q, "doc.bak.%d.%d", me, (int)(rnd() % 200)); check_doc(q);
	} else if (!strcmp(s, "unlink")) { // two programs with the same temporary file name
		note(put("u", 0, b, 3000)); note(unlink("u"));
	} else if (!strcmp(s, "rotate")) { // one writes logs, the others rotate them away
		if (me == 0) { int id = ++sh->id; if (id >= MAXID) return; snprintf(b, sizeof b, "%d\n", id); if (put("log.new", O_TRUNC, b, 100) == 0 && link("log.new", "log") == 0) sh->made[id] = 1; unlink("log.new"); }
		else { snprintf(q, sizeof q, "log.%d.%d", me, n); if (rename("log", q) && errno != ENOENT) note(-1); }
	} else if (!strcmp(s, "tree")) { // one unpacks into a folder, another deletes it
		if (me % 2 == 0) { mkdir("d", 0755); for (i = 0; i < 6; i++) { snprintf(p, sizeof p, "d/f%d", i); note(put(p, 0, b, 5000)); } mkdir("d/sub", 0755); symlink("/tmp", "d/ln"); } else rmtree("d");
	} else if (!strcmp(s, "meta")) { // one replaces a file, others set its mode, times and attributes by name
		if (me == 0) { note(put("x", O_TRUNC, b, 3000)); note(unlink("x")); } else { note(chmod("x", 0600 | (rnd() & 077))); utimes("x", 0); setxattr("x", "user.a", b, 40 + rnd() % 800, 0, 0); }
	} else if (!strcmp(s, "lock")) { // the lock file dance: link, unlink
		snprintf(p, sizeof p, "lk%d", me); note(put(p, 0, "x", 1)); if (link(p, "lock") == 0) note(unlink("lock")); else note(-1); if (rnd() % 2) link("lock", "lock2"); else unlink("lock2"); unlink(p);
	}
}
static void look(int id) { if (id > 0 && id < MAXID) sh->seen[id]++; }
int main(int c, char **v) {
	const char *s = v[1]; int np = atoi(v[3]), sec = atoi(v[4]), st, i, crashed = 0; char b[8192]; struct dirent *x; DIR *f;
	sh = mmap(0, sizeof *sh, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0); if (sh == MAP_FAILED || chdir(v[2])) { perror("setup"); return 1; }
	setvbuf(stdout, 0, _IOLBF, 0);
	if (!strcmp(s, "append")) { // two programs with the same log file open for appending
		int per = sec * 100;
		for (i = 0; i < np; i++) if (!fork()) { int a = open("log", O_CREAT | O_APPEND | O_WRONLY, 0644); memset(b, 'A' + i, 99); b[99] = '\n'; for (int k = 0; k < per; k++) if (write(a, b, 100) != 100) _exit(1); _exit(0); }
		while (wait(&st) > 0); long got = 0, bad = 0; FILE *l = fopen("log", "r"); while (fgets(b, sizeof b, l)) { if (strlen(b) == 100 && b[0] == b[98]) got++; else bad++; }
		printf("RESULT append: written %d lost %ld torn %ld\n", np * per, np * per - got, bad); return 0;
	}
	for (i = 0; i < np; i++) if (!fork()) {
		me = i; rs = (unsigned)i * 7919 + 1; time_t end = time(0) + sec;
		for (int n = 0; time(0) < end; n++) { step(s, n); if (n % 4 == 0) own_step(); sh->ops++; }
		for (i = 0; i < OWN; i++) own_check(i, "end"); exit(0);
	}
	while (wait(&st) > 0) if (st) crashed++;
	if (!strcmp(s, "backup")) { f = opendir("."); while ((x = readdir(f))) if (!strncmp(x->d_name, "doc", 3) && strncmp(x->d_name, "doc.tmp", 7)) check_doc(x->d_name); closedir(f); }
	if (!strcmp(s, "rotate")) { f = opendir("."); while ((x = readdir(f))) if (!strncmp(x->d_name, "log", 3)) { memset(b, 0, 100); if (get(x->d_name, b, 100) > 0) look(atoi(b)); else sh->bad++; } for (i = 1; i < MAXID; i++) { if (sh->made[i] && !sh->seen[i]) sh->lost++; if (sh->seen[i] > 1) sh->twice++; } }
	printf("RESULT %s: ops %ld, private files damaged %ld gone %ld, shared damaged %ld lost %ld twice %ld, odd %ld, crashed %d, errno", s, (long)sh->ops, (long)sh->own_bad, (long)sh->own_gone, (long)sh->bad, (long)sh->lost, (long)sh->twice, (long)sh->odd, crashed);
	for (i = 0; i < 128; i++) if (sh->err[i]) printf(" %d:%d", i, sh->err[i]); printf("\n"); return 0;
}
