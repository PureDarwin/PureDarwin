// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * host.c - libc side of the ext4 crash harness: a disk with a volatile write
 * cache (only writes before a DKIOCSYNCHRONIZECACHE are durable), an event log,
 * and crash images built from durable state plus any subset of volatile writes
 * in any order.
 *
 *   e4h run IMG LOGDIR [writers ops wdelay_us fdelay_us unmount]
 *   e4h crash IMG LOGDIR OUTDIR npoints trials seed
 *   e4h replay IMG
 *   e4h verify IMG LOGDIR POINT WRITERS    the tree of the model load after a crash at POINT (loads.c)
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <dirent.h>
#include "host.h"

int kpi_run(int mode, int writers, int ops);

unsigned char *dev;               /* current view: what reads see */
size_t devsize;
static pthread_mutex_t devmtx = PTHREAD_MUTEX_INITIALIZER;
static unsigned wdelay, fdelay;
int host_quiet;

enum { EV_W, EV_F, EV_M };
struct ev { int kind; unsigned long long off; unsigned len; unsigned char *data; char *name; };
static struct ev *evs;
static size_t nev, cev;
static int recording;

static void ev_add(int kind, unsigned long long off, const void *d, unsigned len, const char *name)
{
	struct ev *e;
	if (!recording) return;
	if (nev == cev) { cev = cev ? cev * 2 : 4096; evs = realloc(evs, cev * sizeof(*evs)); }
	e = &evs[nev++];
	e->kind = kind; e->off = off; e->len = len;
	e->data = len ? malloc(len) : NULL;
	if (len) memcpy(e->data, d, len);
	e->name = name ? strdup(name) : NULL;
}

void *host_malloc(unsigned long n, int zero) { if (n > 256ul << 20) host_die("allocation over 256 MB"); void *p = zero ? calloc(1, n ? n : 1) : malloc(n ? n : 1); if (!p) abort(); return p; }
void host_free(void *p) { free(p); }
void host_log(const char *fmt, __builtin_va_list ap) { if (!host_quiet) vfprintf(stderr, fmt, ap); }
void host_print(const char *m) { fprintf(stderr, "%s\n", m); }
void host_die(const char *m) { fprintf(stderr, "e4h: fatal: %s\n", m); abort(); }
unsigned long long host_now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (unsigned long long)t.tv_sec * 1000000ull + (unsigned long long)t.tv_nsec / 1000; }
void host_usleep(unsigned us) { usleep(us); }
static __thread int self_tag;
void *host_self(void) { return &self_tag; }

/* the mutex comes first so a struct hm * is usable as a pthread_mutex_t * */
struct hm { pthread_mutex_t m; pthread_cond_t c; };
void *host_mtx_new(int rec)
{
	struct hm *m = malloc(sizeof(*m));
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	if (rec) pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&m->m, &a);
	pthread_cond_init(&m->c, NULL);
	return m;
}
void host_mtx_free(void *m) { pthread_mutex_destroy(m); free(m); }
void host_mtx_lock(void *m) { if (pthread_mutex_lock(m)) abort(); }
int host_mtx_trylock(void *m) { return pthread_mutex_trylock(m) == 0; }
void host_mtx_unlock(void *m) { if (pthread_mutex_unlock(m)) abort(); }
/* event sleep: one condvar per mutex, waiters re-check their condition */
void *host_cv_wait_on(void *m, void *ev) { (void)ev; pthread_cond_wait(&((struct hm *)m)->c, m); return NULL; }
void host_cv_timedwait(void *m, void *ev, unsigned long long until_us)
{
	struct timespec ts;
	unsigned long long now = host_now_us(), rt;
	(void)ev;
	clock_gettime(CLOCK_REALTIME, &ts);
	rt = (unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)ts.tv_nsec / 1000 + (until_us > now ? until_us - now : 0);
	ts.tv_sec = (time_t)(rt / 1000000); ts.tv_nsec = (long)(rt % 1000000) * 1000;
	pthread_cond_timedwait(&((struct hm *)m)->c, m, &ts);
}
void host_cv_wakeup(void *m, void *ev, int one) { (void)ev; (void)one; pthread_cond_broadcast(&((struct hm *)m)->c); }
void *host_rw_new(void) { pthread_rwlock_t *l = malloc(sizeof(*l)); pthread_rwlock_init(l, NULL); return l; }
void host_rw_rd(void *l) { pthread_rwlock_rdlock(l); }
void host_rw_wr(void *l) { pthread_rwlock_wrlock(l); }
void host_rw_unlock(void *l) { pthread_rwlock_unlock(l); }
struct thr { void (*fn)(void *); void *arg; pthread_t t; };
static void *thr_main(void *a) { struct thr *t = a; t->fn(t->arg); return NULL; }
void *host_thread(void (*fn)(void *), void *arg) { struct thr *t = malloc(sizeof(*t)); t->fn = fn; t->arg = arg; if (pthread_create(&t->t, NULL, thr_main, t)) host_die("no thread"); return t; }
void host_thread_exit(void) { pthread_exit(NULL); }
void host_join(void *p) { struct thr *t = p; pthread_join(t->t, NULL); free(t); }
static unsigned rseed = 1;
static pthread_mutex_t rmtx = PTHREAD_MUTEX_INITIALIZER;
unsigned host_rand(void) { unsigned r; pthread_mutex_lock(&rmtx); rseed = rseed * 1103515245u + 12345u; r = rseed >> 8; pthread_mutex_unlock(&rmtx); return r; }

/* The device: one FIFO queue served by one worker, like a USB stick with queue
 * depth 1. A request's write lands in the event log when it completes; a flush
 * completes after every request queued before it. */
struct req { int kind, fast, err; unsigned long long off; void *buf; unsigned len; volatile int done; struct req *next; };
static struct req *qhead, *qtail;
static pthread_mutex_t qm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t qc = PTHREAD_COND_INITIALIZER, qdone = PTHREAD_COND_INITIALIZER;
static int worker_up;

/* One I/O error, or none after it works: E4H_FAILWRITE=N the Nth metadata write, E4H_FAILDATA=N the Nth write of file
 * data, E4H_FAILFLUSH=N the Nth flush, E4H_GONE=N everything from the Nth of any of these on. With E4H_LANDS a failed
 * write is on the disk all the same. Counted from when the load starts, for e4h replay with E4H_EARLY at once */
int host_armed, host_faulted, host_gone;
static int left[4];
void host_arm(void)
{
	const char *n[4] = { "E4H_FAILDATA", "E4H_FAILWRITE", "E4H_FAILFLUSH", "E4H_GONE" };
	int i;
	for (i = 0; i < 4; i++) left[i] = getenv(n[i]) ? atoi(getenv(n[i])) : 0;
	host_armed = 1;
}
// devmtx held: 1 if this request fails
static int fault(const struct req *r)
{
	int what = r->kind == 2 ? 2 : r->kind == 1 ? !r->fast : -1;
	if (host_gone) return 1;
	if (!host_armed || what < 0) return 0;
	if (left[3] > 0 && --left[3] == 0) host_gone = 1;
	else if (left[what] <= 0 || --left[what] != 0) return 0;
	if (r->kind == 1 && getenv("E4H_LANDS") && r->off <= devsize && r->len <= devsize - r->off) {
		memcpy(dev + r->off, r->buf, r->len);
		ev_add(EV_W, r->off, r->buf, r->len, NULL);
	}
	ev_add(EV_M, 0, NULL, 0, "F");
	host_faulted = 1;
	return 1;
}

static void *dev_worker(void *a)
{
	(void)a;
	for (;;) {
		struct req *r;
		pthread_mutex_lock(&qm);
		while (!qhead) pthread_cond_wait(&qc, &qm);
		r = qhead; qhead = r->next; if (!qhead) qtail = NULL;
		pthread_mutex_unlock(&qm);
		pthread_mutex_lock(&devmtx);
		if (fault(r)) {
			r->err = 1;
		} else if (r->kind == 0) {
			if (r->off > devsize || r->len > devsize - r->off) r->err = 1;
			else memcpy(r->buf, dev + r->off, r->len);
		} else if (r->kind == 1) {
			if (r->off > devsize || r->len > devsize - r->off) r->err = 1;
			else {
				memcpy(dev + r->off, r->buf, r->len);
				ev_add(EV_W, r->off, r->buf, r->len, NULL);
			}
		} else {
			ev_add(EV_F, 0, NULL, 0, NULL);
		}
		pthread_mutex_unlock(&devmtx);
		if (!r->fast) {
			unsigned d = r->kind == 2 ? fdelay : r->kind == 1 ? wdelay : wdelay / 2;
			if (d) usleep(d);
		}
		pthread_mutex_lock(&qm);
		r->done = 1;
		pthread_cond_broadcast(&qdone);
		pthread_mutex_unlock(&qm);
	}
	return NULL;
}
void *host_io(int kind, unsigned long long off, void *buf, unsigned len, int fast)
{
	struct req *r = calloc(1, sizeof(*r));
	r->kind = kind; r->off = off; r->buf = buf; r->len = len; r->fast = fast;
	if (fast) {                    // page-cache I/O: no queueing, no delay
		if (off > devsize || len > devsize - off) { r->err = r->done = 1; return r; }
		pthread_mutex_lock(&devmtx);
		if (fault(r)) r->err = 1;
		else if (kind == 0) memcpy(buf, dev + off, len);
		else { memcpy(dev + off, buf, len); ev_add(EV_W, off, buf, len, NULL); }
		pthread_mutex_unlock(&devmtx);
		r->done = 1;
		return r;
	}
	pthread_mutex_lock(&qm);
	if (!worker_up) { pthread_t t; worker_up = 1; pthread_create(&t, NULL, dev_worker, NULL); }
	if (qtail) qtail->next = r; else qhead = r;
	qtail = r;
	pthread_cond_signal(&qc);
	pthread_mutex_unlock(&qm);
	return r;
}
int host_io_wait(void *p)
{
	struct req *r = p;
	int err;
	pthread_mutex_lock(&qm);
	while (!r->done) pthread_cond_wait(&qdone, &qm);
	pthread_mutex_unlock(&qm);
	err = r->err;
	free(r);
	return err;
}
unsigned long long host_dev_size(void) { return devsize; }
int host_dev_read(unsigned long long off, void *buf, unsigned len) { return host_io_wait(host_io(0, off, buf, len, 0)); }
int host_dev_write(unsigned long long off, const void *buf, unsigned len) { return host_io_wait(host_io(1, off, (void *)buf, len, 0)); }
int host_dev_flush(void) { return host_io_wait(host_io(2, 0, NULL, 0, 0)); }
void host_marker(const char *name, const void *data, unsigned len)
{
	pthread_mutex_lock(&devmtx);
	ev_add(EV_M, 0, data, len, name);
	pthread_mutex_unlock(&devmtx);
}

/* latency stats per op */
#define LMAX 1000000
static unsigned long long *lat[2];
static size_t nlat[2];
static pthread_mutex_t lmtx = PTHREAD_MUTEX_INITIALIZER;
void host_lat(int op, unsigned long long us)
{
	pthread_mutex_lock(&lmtx);
	if (!lat[op]) lat[op] = malloc(LMAX * sizeof(**lat));
	if (nlat[op] < LMAX) lat[op][nlat[op]++] = us;
	pthread_mutex_unlock(&lmtx);
}
void host_stat(const char *name, unsigned long long v) { printf("%s %llu\n", name, v); }
static int cmpu(const void *a, const void *b) { unsigned long long x = *(const unsigned long long *)a, y = *(const unsigned long long *)b; return x < y ? -1 : x > y; }
extern unsigned long long kpi_max_hold;
extern int kpi_trace_holds;
static void lat_report(void)
{
	printf("HOLD max em_fs_lock hold %.2fms\n", kpi_max_hold / 1000.0);
	const char *nm[2] = { "lookup+getattr", "64B write" };
	int o;
	for (o = 0; o < 2; o++) {
		size_t n = nlat[o];
		if (!n) continue;
		qsort(lat[o], n, sizeof(**lat), cmpu);
		printf("LAT %-15s n=%zu p50=%.2fms p99=%.2fms p999=%.2fms max=%.2fms\n", nm[o], n,
		    lat[o][n / 2] / 1000.0, lat[o][n * 99 / 100] / 1000.0, lat[o][n * 999 / 1000] / 1000.0, lat[o][n - 1] / 1000.0);
	}
}

void host_load(const char *img)
{
	int fd = open(img, O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st)) { perror(img); exit(2); }
	devsize = (size_t)st.st_size;
	dev = malloc(devsize);
	for (size_t o = 0; o < devsize; ) {   // one pread stops short of 2 GiB
		ssize_t n = pread(fd, dev + o, devsize - o, (off_t)o);
		if (n <= 0) { perror("read"); exit(2); }
		o += (size_t)n;
	}
	close(fd);
}
static void save(const char *path, const unsigned char *buf)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) { perror(path); exit(2); }
	// zeros stay holes, a crash test writes thousands of images
	if (ftruncate(fd, (off_t)devsize)) { perror(path); exit(2); }
	for (size_t o = 0; o < devsize; o += 4096) {
		size_t n = devsize - o < 4096 ? devsize - o : 4096;
		static const unsigned char z[4096];
		if (memcmp(buf + o, z, n) && pwrite(fd, buf + o, n, (off_t)o) != (ssize_t)n) { perror(path); exit(2); }
	}
	close(fd);
}

static int cmd_run(int argc, char **argv)
{
	const char *img = argv[2], *dir = argv[3];
	int writers = argc > 4 ? atoi(argv[4]) : 2, ops = argc > 5 ? atoi(argv[5]) : 1500;
	int unmount = argc > 8 ? atoi(argv[8]) : 0;
	char p[4096];
	FILE *f;
	size_t i;
	int e;
	wdelay = argc > 6 ? (unsigned)atoi(argv[6]) : 0;
	fdelay = argc > 7 ? (unsigned)atoi(argv[7]) : 0;
	host_load(img);
	kpi_trace_holds = getenv("E4H_TRACE") != NULL;
	{ extern int kpi_through; kpi_through = getenv("E4H_THROUGH") != NULL; }
	{ extern int kpi_fastzero; kpi_fastzero = getenv("E4H_FASTZERO") != NULL; }
	// E4H_LOAD=reuse deletes durable files while new ones are written, E4H_FULL=PCT fills the disk first
	{ extern int kpi_load, kpi_full_pct; extern const char *kpi_names; const char *l = getenv("E4H_LOAD"), *u = getenv("E4H_FULL");
	  kpi_load = l == NULL ? 0 : !strcmp(l, "reuse") ? 1 : !strcmp(l, "split") ? 2 : !strcmp(l, "churn") ? 3 : !strcmp(l, "links") ? 4 : !strcmp(l, "model") ? 5 : !strcmp(l, "race") ? 6 : !strcmp(l, "append") ? 7 : !strcmp(l, "names") ? 8 : !strcmp(l, "below") ? 9 : !strcmp(l, "stale") ? 10 : !strcmp(l, "fresh") ? 11 : 0; if (getenv("E4H_NAMES")) kpi_names = getenv("E4H_NAMES"); kpi_full_pct = u ? atoi(u) : 0; }
	{ extern int kpi_fail_commit; const char *n = getenv("E4H_FAILCOMMIT"); kpi_fail_commit = n ? atoi(n) : 0; }
	{ extern int kpi_seed; const char *n = getenv("E4H_SEED"); if (n) kpi_seed = atoi(n); }
	recording = getenv("E4H_NORECORD") == NULL;
	e = kpi_run(unmount ? 2 : 0, writers, ops);
	recording = 0;
	lat_report();
	if (e) { fprintf(stderr, "run failed %d\n", e); return 1; }
	mkdir(dir, 0755);
	snprintf(p, sizeof(p), "%s/events", dir);
	f = fopen(p, "wb");
	fwrite(&nev, sizeof(nev), 1, f);
	for (i = 0; i < nev; i++) {
		struct ev *x = &evs[i];
		unsigned nl = x->name ? (unsigned)strlen(x->name) : 0;
		fwrite(&x->kind, sizeof(int), 1, f); fwrite(&x->off, 8, 1, f); fwrite(&x->len, 4, 1, f);
		if (x->len) fwrite(x->data, 1, x->len, f);
		fwrite(&nl, 4, 1, f); if (nl) fwrite(x->name, 1, nl, f);
	}
	fclose(f);
	snprintf(p, sizeof(p), "%s/hist", dir);           // the model's markers alone, verify reads them for every image
	f = fopen(p, "wb");
	for (i = 0; i < nev; i++) {
		struct ev *x = &evs[i];
		unsigned nl;
		if (x->kind != EV_M || !strchr("VSO", x->name[0])) continue;
		nl = (unsigned)strlen(x->name);
		fwrite(&i, sizeof(i), 1, f); fwrite(&nl, 4, 1, f); fwrite(x->name, 1, nl, f); fwrite(&x->len, 4, 1, f); fwrite(x->data, 1, x->len, f);
	}
	fclose(f);
	{
		size_t w = 0, fl = 0, m = 0;
		for (i = 0; i < nev; i++) { w += evs[i].kind == EV_W; fl += evs[i].kind == EV_F; m += evs[i].kind == EV_M; }
		printf("EVENTS %zu writes=%zu flushes=%zu markers=%zu\n", nev, w, fl, m);
	}
	snprintf(p, sizeof(p), "%s/final.img", dir);
	save(p, dev);
	return 0;
}

static void load_events(const char *dir)
{
	char p[4096];
	FILE *f;
	size_t i;
	snprintf(p, sizeof(p), "%s/events", dir);
	f = fopen(p, "rb");
	if (!f || fread(&nev, sizeof(nev), 1, f) != 1) { perror(p); exit(2); }
	evs = calloc(nev, sizeof(*evs));
	for (i = 0; i < nev; i++) {
		struct ev *x = &evs[i];
		unsigned nl;
		if (fread(&x->kind, sizeof(int), 1, f) != 1 || fread(&x->off, 8, 1, f) != 1 || fread(&x->len, 4, 1, f) != 1) exit(3);
		if (x->len) { x->data = malloc(x->len); if (fread(x->data, 1, x->len, f) != x->len) exit(3); }
		if (fread(&nl, 4, 1, f) != 1) exit(3);
		if (nl) { x->name = calloc(1, nl + 1); if (fread(x->name, 1, nl, f) != nl) exit(3); }
	}
	fclose(f);
}

// keep at most max crash images waiting for the checkers
static void throttle(const char *out, int max)
{
	for (;;) {
		DIR *d = opendir(out);
		struct dirent *e;
		int n = 0;
		while (d && (e = readdir(d)))
			n += strstr(e->d_name, ".img") != NULL;
		if (d) closedir(d);
		if (n < max) return;
		usleep(50000);
	}
}

// "" if the durable file of marker m must still be there after event n, "-" if its removal had
// started by then (gone or intact), "~" if its replacement had (another size or intact)
static const char *gone(size_t m, size_t n)
{
	size_t i;
	for (i = m + 1; i <= n; i++)
		if (evs[i].kind == EV_M && (evs[i].name[0] == '-' || evs[i].name[0] == '~') && !strcmp(evs[i].name + 1, evs[m].name))
			return evs[i].name[0] == '-' ? "-" : "~";
	return "";
}

/* crash after event N: durable = writes before the last flush <= N, plus a chosen
 * subset of the volatile writes after it, in a chosen order */
static int cmd_crash(int argc, char **argv)
{
	const char *img = argv[2], *dir = argv[3], *out = argv[4];
	int npoints = atoi(argv[5]), trials = atoi(argv[6]);
	unsigned char *dur, *trial;
	size_t i, lastflush = 0, applied = 0, *vol, nvol, k, pt;
	size_t *points, npts = 0;
	char p[4096];
	(void)argc;
	rseed = (unsigned)atoi(argv[7]);
	host_load(img);
	load_events(dir);
	dur = malloc(devsize); memcpy(dur, dev, devsize);
	trial = malloc(devsize);
	vol = malloc(nev * sizeof(*vol));
	points = malloc((nev + 70) * sizeof(*points));
	// every flush boundary (just before and after it) plus evenly spread points
	for (i = 0; i < nev; i++)
		if (evs[i].kind == EV_F) { if (i) points[npts++] = i - 1; points[npts++] = i; }
	if (npoints > 0 && (size_t)npoints < npts) {           // thin out to npoints, keep order
		size_t j, m = 0;
		for (j = 0; j < (size_t)npoints; j++) points[m++] = points[j * npts / (size_t)npoints];
		npts = m;
	}
	for (i = 0; i < nev && !(evs[i].kind == EV_M && !strcmp(evs[i].name, "F")); i++) ;
	if (i < nev) {                                         // an I/O error: what counts is around and after it
		size_t j, from = i > 60 ? i - 60 : 0;
		npts = 0;
		points[npts++] = i; points[npts++] = nev - 1;
		for (j = 0; j < 4; j++) points[npts++] = from + (size_t)host_rand() % (nev - from);
	} else
		for (i = 0; i < 64 && nev; i++) points[npts++] = (size_t)host_rand() % nev;
	qsort(points, npts, sizeof(*points), cmpu);
	mkdir(out, 0755);
	// expected contents of every durable file, once
	snprintf(p, sizeof(p), "%s/exp", dir);
	mkdir(p, 0755);
	for (i = 0; i < nev; i++)
		if (evs[i].kind == EV_M && evs[i].name[0] == '/') {
			FILE *f;
			snprintf(p, sizeof(p), "%s/exp/%zu", dir, i);
			f = fopen(p, "wb"); fwrite(evs[i].data, 1, evs[i].len, f); fclose(f);
		}
	for (pt = 0; pt < npts; pt++) {
		size_t N = points[pt];
		int t;
		if (pt && points[pt] == points[pt - 1]) continue;
		for (i = lastflush; i <= N; i++)                    // advance durable state
			if (evs[i].kind == EV_F) {
				for (k = applied; k < i; k++)
					if (evs[k].kind == EV_W) memcpy(dur + evs[k].off, evs[k].data, evs[k].len);
				applied = i;
				lastflush = i;
			}
		nvol = 0;
		for (i = applied; i <= N; i++)
			if (evs[i].kind == EV_W) vol[nvol++] = i;
		for (t = 0; t < trials; t++) {
			FILE *mf;
			size_t kept = 0;
			memcpy(trial, dur, devsize);
			// shuffle, then keep each with p=1/2; trial 0 keeps all in issue order, trial 1 none
			if (t >= 2)
				for (k = nvol; k > 1; k--) { size_t r = (size_t)host_rand() % k, x = vol[k - 1]; vol[k - 1] = vol[r]; vol[r] = x; }
			for (k = 0; k < nvol; k++) {
				struct ev *x = &evs[vol[k]];
				unsigned o;
				if (t == 1 || (t >= 2 && (host_rand() & 1))) continue;
				kept++;
				if (t < 3) { memcpy(trial + x->off, x->data, x->len); continue; }
				// from trial 3 on one write can also be torn between its pages
				int torn = (host_rand() & 3) == 0;
				for (o = 0; o < x->len; o += 4096)
					if (!torn || (host_rand() & 1)) memcpy(trial + x->off + o, x->data + o, x->len - o < 4096 ? x->len - o : 4096);
			}
			if (t >= 2)                                   // restore issue order for the next trial
				qsort(vol, nvol, sizeof(*vol), cmpu);
			if (getenv("E4H_ONLY") && (size_t)atol(getenv("E4H_ONLY")) != N)
				goto skip_save;
			throttle(out, 16);
			snprintf(p, sizeof(p), "%s/c%06zu_%d.img", out, N, t);
			save(p, trial);
			snprintf(p, sizeof(p), "%s/c%06zu_%d.mk", out, N, t);
			mf = fopen(p, "w");
			for (i = 0; i <= N; i++)
				if (evs[i].kind == EV_M && evs[i].name[0] == '/') fprintf(mf, "%zu%s %s\n", i, gone(i, N), evs[i].name);
				else if (evs[i].kind == EV_M && evs[i].name[0] == '@') fprintf(mf, "#@ %s\n", evs[i].name + 1);
			fprintf(mf, "# point %zu volatile %zu kept %zu\n", N, nvol, kept);
			fclose(mf);
			printf("%s/c%06zu_%d\n", out, N, t);
			fflush(stdout);
		skip_save:
			;
		}
	}
	return 0;
}

static int cmd_replay(int argc, char **argv)
{
	int e;
	(void)argc;
	host_quiet = getenv("E4H_VERBOSE") == NULL;
	host_load(argv[2]);
	if (getenv("E4H_EARLY")) host_arm();
	e = kpi_run(1, 0, 0);
	save(argv[2], dev);
	return e ? 1 : 0;
}

static struct ev *hist;
static int nhist;
int host_history(int i, const char **name, const void **data, unsigned *len)
{
	if (i >= nhist) return 0;
	*name = hist[i].name; *data = hist[i].data; *len = hist[i].len;
	return 1;
}
static int cmd_verify(char **argv)
{
	char p[4096];
	FILE *f;
	size_t at, point = (size_t)atol(argv[4]);
	unsigned nl;
	host_quiet = getenv("E4H_VERBOSE") == NULL;
	snprintf(p, sizeof(p), "%s/hist", argv[3]);
	f = fopen(p, "rb");
	if (!f) { perror(p); return 2; }
	while (fread(&at, sizeof(at), 1, f) == 1 && at <= point) {
		struct ev *x;
		if (nhist % 4096 == 0) hist = realloc(hist, ((size_t)nhist + 4096) * sizeof(*hist));
		x = &hist[nhist++];
		if (fread(&nl, 4, 1, f) != 1) return 2;
		x->name = calloc(1, nl + 1);
		if (fread(x->name, 1, nl, f) != nl || fread(&x->len, 4, 1, f) != 1) return 2;
		x->data = malloc(x->len + 1);
		if (fread(x->data, 1, x->len, f) != x->len) return 2;
	}
	fclose(f);
	host_load(argv[2]);
	return kpi_run(4, atoi(argv[5]), 0) ? 1 : 0;
}

extern const char *kpi_names;
int main(int argc, char **argv)
{
	{ extern int kpi_mapped; kpi_mapped = getenv("E4H_MAPPED") != NULL; }
	{ extern int kpi_fault; if (getenv("E4H_FAULT")) kpi_fault = atoi(getenv("E4H_FAULT")); }
	{ extern int kpi_loose; kpi_loose = getenv("E4H_LOOSE") != NULL; }
	if (argc >= 4 && !strcmp(argv[1], "run")) return cmd_run(argc, argv);
	if (argc >= 8 && !strcmp(argv[1], "crash")) return cmd_crash(argc, argv);
	if (argc >= 3 && !strcmp(argv[1], "replay")) return cmd_replay(argc, argv);
	if (argc >= 6 && !strcmp(argv[1], "verify")) return cmd_verify(argv);
	fprintf(stderr, "usage: see host.c\n");
	return 2;
}

size_t _strlcpy(char *d, const char *s, size_t n)
{
	size_t l = strlen(s);
	if (n) { size_t c = l < n - 1 ? l : n - 1; memcpy(d, s, c); d[c] = 0; }
	return l;
}
