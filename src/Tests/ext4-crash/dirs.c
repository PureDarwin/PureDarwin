// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// dirs THREADS SECONDS [MIX] - threads make directories and remove the one made last, whoever made it.
// MIX adds renames, hard links and fsync. Exit 3 when nothing moved for 15 s
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static char last[128]; static _Atomic long made, failed; static _Atomic int why; static int mix; static const char *top = "/tmp";
static void clean(void) { char l[128], e[512]; struct dirent *d; DIR *f; strcpy(l, last); if (!l[0]) return; f = opendir(l); while (f && (d = readdir(f))) if (d->d_name[0] != '.') { snprintf(e, sizeof e, "%s/%s", l, d->d_name); unlink(e); } if (f) closedir(f); rmdir(l); last[0] = 0; }
static void *work(void *a) {
	unsigned r = (unsigned)(long)a * 7919 + 1;
	for (;;) {
		char p[64], e[128], g[192];
		snprintf(p, sizeof p, "%s/dirs-XXXXXX", top);
		if (!mkdtemp(p)) { failed++; why = errno; continue; }
		for (int i = 0; i < 4; i++) { snprintf(e, sizeof e, "%s/%d", p, 1000 + i); int f = open(e, O_CREAT | O_WRONLY, 0600); if (mix && f >= 0) { write(f, p, sizeof p); if (rand_r(&r) % 16 == 0) fsync(f); } close(f); }
		if (mix) {
			snprintf(g, sizeof g, "%s/shared-%d", top, rand_r(&r) % 4); rename(e, g);
			snprintf(e, sizeof e, "%s/1000", p); snprintf(g, sizeof g, "%s/hard-%d", top, rand_r(&r) % 4); if (link(e, g)) unlink(g);
			snprintf(e, sizeof e, "%s/1001", p); snprintf(g, sizeof g, "%s/1002", p); rename(e, g);
			snprintf(g, sizeof g, "%s/moved-%d", top, rand_r(&r) % 4); if (rand_r(&r) % 4 == 0) { if (rename(p, g)) rmdir(g); }
		}
		close(open(p, O_RDONLY)); clean(); strcpy(last, p); made++;
	}
	return a;
}
int main(int c, char **v) {
	pthread_t t; int n = c > 1 ? atoi(v[1]) : 4, s = c > 2 ? atoi(v[2]) : 20, still = 0; long was = -1;
	mix = c > 3 && atoi(v[3]); if (c > 4) top = v[4];
	for (long i = 0; i < n; i++) pthread_create(&t, 0, work, (void *)i);
	for (int i = 0; i < s; i++) { sleep(1); long m = made; if (i % 10 == 0 || m == was) { printf("%d s %ld mkdtemp failed %ld errno %d\n", i + 1, m, (long)failed, (int)why); fflush(stdout); } still = m == was ? still + 1 : 0; was = m; if (still == 15) { printf("HUNG at %ld\n", m); fflush(stdout); _exit(3); } }
	printf("DONE %ld\n", (long)made); fflush(stdout); _exit(0);
}
