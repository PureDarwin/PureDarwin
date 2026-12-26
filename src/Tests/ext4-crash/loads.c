// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * loads.c - loads that know what the disk has to hold.
 *
 * model: each writer changes its own small tree with every kind of vnop and logs, before each one, what
 * the names it touches will be. After a crash the tree must be the one after some operation since the
 * last sync, and what has not changed since that sync must be there to the byte.
 * stale: the same on a disk whose free blocks hold bytes of deleted files.
 * race: many threads on the same few names, e2fsck judges the result.
 * fresh: new and growing files that nobody syncs. After a crash each holds the start of its data, no zeroes.
 * below: directories moved below themselves, alone and by two renames at once (E4H_LOAD=below).
 */
#include "ext4.h"
#include <libkern/libkern.h>
#include <string.h>
#include <sys/systm.h>
#include <sys/dirent.h>
#include <sys/fcntl.h>
#include <sys/vnode.h>
#include <stdarg.h>
#include "host.h"
#include "kpi.h"

int kpi_seed = 1;
extern struct vfsops ext4_vfsops;
struct rng { unsigned s; };
static unsigned rnd(struct rng *r) { r->s = r->s * 1103515245u + 12345u; return r->s >> 8; }
static unsigned fnv(unsigned h, const void *p, long n) { const unsigned char *c = p; while (n-- > 0) h = (h ^ *c++) * 16777619u; return h; }

/* ---- the model ---- */
// byte o of object uid as written the gen-th time, never 0, so a stale block of another file shows
static unsigned char pat(unsigned uid, unsigned o, unsigned gen)
{
	unsigned x = (uid * 2654435761u) ^ ((o >> 3) * 40503u) ^ (gen * 0x9e3779b9u);
	x ^= x >> 15; x *= 0x85ebca6bu; x ^= x >> 13;
	return (unsigned char)((x >> ((o & 3) * 8)) | 1);
}
#define MAXF (400 * 1024)
#define NNAME 14
#define NXA 3
struct obj {                       // a file, directory or link in memory
	int type, nlink, size, uid, open;
	unsigned char *data;       // files and link targets
	int xlen[NXA];
	unsigned xseed[NXA];
	int linkcount_dirs;
	vnode_t held;
};
// what one name holds, the payload of a marker
struct ver { int type, uid, nlink, size; unsigned hash, xhash; };
enum { T_NONE, T_FILE, T_DIR, T_LINK, T_ANY };
static const char *xname[NXA] = { "small", "other", "large" };

static unsigned xhash_of(const int *xlen, const unsigned *xseed)
{
	unsigned h = 1;
	unsigned char b[3000];
	int i, k;
	for (i = 0; i < NXA; i++) {
		if (xlen[i] < 0) continue;
		for (k = 0; k < xlen[i]; k++) b[k] = pat(xseed[i], (unsigned)k, 9);
		h = fnv(h * 31 + (unsigned)i + 7, b, xlen[i]);
	}
	return h;
}
struct model { struct wargs *w; struct rng r; struct obj *slot[3][NNAME]; int nextuid; vnode_t dir[3]; int failed; };

static void say(struct model *m, int d, int n, struct obj *o, int any)
{
	struct ver v;
	char mk[64];
	memset(&v, 0, sizeof(v));
	if (any) v.type = T_ANY;
	else if (o) {
		v.type = o->type; v.uid = o->uid; v.nlink = o->nlink; v.size = o->type == T_DIR ? 0 : o->size;
		v.hash = o->type == T_DIR ? 0 : fnv(5, o->data, o->size);
		v.xhash = xhash_of(o->xlen, o->xseed);
	}
	snprintf(mk, sizeof(mk), "V%d/%d/n%d", m->w->id, d, n);
	host_marker(mk, &v, sizeof(v));
}
// every name of o, its link count or content changed
static void say_obj(struct model *m, struct obj *o)
{
	int d, n;
	for (d = 0; d < 3; d++) for (n = 0; n < NNAME; n++) if (m->slot[d][n] == o) say(m, d, n, o, 0);
}
static void opmark(struct model *m, const char *what) { char mk[64]; snprintf(mk, sizeof(mk), "O%d %s", m->w->id, what); host_marker(mk, "", 0); }
static void synced(struct model *m) { char mk[16]; snprintf(mk, sizeof(mk), "S%d", m->w->id); host_marker(mk, "", 0); }
static struct obj *newobj(struct model *m, int type)
{
	struct obj *o = host_malloc(sizeof(*o), 1);
	int i;
	o->type = type; o->nlink = 1; o->uid = 1000 * (m->w->id + 1) + m->nextuid++ % 1000 + (m->nextuid / 1000 % 5) * 8000;
	for (i = 0; i < NXA; i++) o->xlen[i] = -1;
	if (type != T_DIR) o->data = host_malloc(MAXF, 1);
	return o;
}
static void drop(struct obj *o)
{
	if (--o->nlink > 0 || o->open) return;
	host_free(o->data); host_free(o);
}
static void bad(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int nbad;
static void bad(const char *fmt, ...)
{
	char b[512];
	va_list ap;
	va_start(ap, fmt); vsnprintf(b, sizeof(b), fmt, ap); va_end(ap);
	__atomic_add_fetch(&nbad, 1, __ATOMIC_RELAXED);
	host_print(b);
}
// what the file system has under that name
static void observe(vnode_t dir, const char *name, struct ver *v, struct obj *into)
{
	vnode_t vp;
	uint64_t size = 0;
	uint32_t nlink = 0;
	unsigned uid = 0;
	int e, got = 0, i, xlen[NXA];
	unsigned h = 1;
	unsigned char *b, x[3000];

	memset(v, 0, sizeof(*v));
	e = x_lookup(dir, name, &vp);
	if (e == ENOENT) return;
	if (e) { bad("lookup %s: error %d", name, e); v->type = T_ANY; return; }
	(void)x_stat(vp, &size, &nlink, &uid);
	v->type = x_type(vp) == VREG ? T_FILE : x_type(vp) == VDIR ? T_DIR : T_LINK;
	v->uid = (int)uid; v->nlink = (int)nlink;
	b = host_malloc(MAXF, 1);
	if (v->type != T_DIR) {
		v->size = (int)size;
		if (size > MAXF) { bad("%s: size %llu", name, size); size = MAXF; }
		e = v->type == T_FILE ? x_read(vp, 0, b, MAXF, &got) : x_readlink(vp, (char *)b, 4096, &got);
		if (e || got != (int)size) bad("%s: read error %d, got %d of %d", name, e, got, (int)size);
		v->hash = fnv(5, b, (long)size);
		if (v->type == T_FILE)
			for (i = 0; i < (int)size; i++)
				if (b[i] && b[i] != pat(uid, (unsigned)i, 0) && b[i] != pat(uid, (unsigned)i, 1) && b[i] != pat(uid, (unsigned)i, 2)) {
					bad("%s uid %u: byte %d of %d is not its own data", name, uid, i, (int)size);
					break;
				}
	}
	for (i = 0; i < NXA; i++) {
		xlen[i] = -1;
		if (x_getxattr(vp, xname[i], x, sizeof(x), &got) == 0) { xlen[i] = got; h = fnv(h * 31 + (unsigned)i + 7, x, got); }
	}
	v->xhash = h;
	if (into) { into->size = v->size; memcpy(into->data, b, MAXF); for (i = 0; i < NXA; i++) into->xlen[i] = xlen[i]; }
	host_free(b);
	vrele(vp);
}
static int same(const struct ver *a, const struct ver *b, int meta)
{
	if (a->type == T_ANY || b->type == T_ANY) return 1;
	if (a->type != b->type) return 0;
	if (a->type == T_NONE) return 1;
	if (a->uid != b->uid || a->nlink != b->nlink) return 0;
	return meta || (a->size == b->size && a->hash == b->hash && a->xhash == b->xhash);
}
// an operation failed part way, on a full disk: the names it touched go, and the result is synced
static void giveup(struct model *m, int d, int n)
{
	struct obj *o = m->slot[d][n];
	char name[16];
	int a, b;
	snprintf(name, sizeof(name), "n%d", n);
	m->failed++;
	say(m, d, n, NULL, 1);
	if (o) {
		for (a = 0; a < 3; a++) for (b = 0; b < NNAME; b++) if (m->slot[a][b] == o) {
			say(m, a, b, NULL, 1);
			snprintf(name, sizeof(name), "n%d", b);
			if (o->type == T_DIR) ru_check(x_rmdir(m->dir[a], name), "giveup rmdir");
			else ru_check(x_remove(m->dir[a], name), "giveup remove");
			m->slot[a][b] = NULL;
			say(m, a, b, NULL, 0);
			drop(o);
		}
	}
	ru_check(x_sync(), "giveup sync");
	say(m, d, n, NULL, 0);
	synced(m);
}
static vnode_t look(struct model *m, int d, int n)
{
	char name[16];
	vnode_t vp;
	int e;
	snprintf(name, sizeof(name), "n%d", n);
	e = x_lookup(m->dir[d], name, &vp);
	if (host_gone) ru_check(e, "lookup");
	if (e) { kprintf("model: lookup %d/%s error %d\n", d, name, e); host_die("a name of the model is gone"); }
	return vp;
}
#define ISFILE(o) ((o) && (o)->type == T_FILE)
static int full(int e) { return e == ENOSPC; }

void model_writer(void *arg)
{
	struct wargs *w = arg;
	struct model *m = host_malloc(sizeof(*m), 1);
	unsigned char *buf = host_malloc(MAXF, 1);
	struct obj *held[4] = { 0 };
	int i, k, e, step;

	m->w = w; m->r.s = (unsigned)(kpi_seed * 7919 + w->id * 104729 + 1);
	m->dir[0] = w->dir;
	ru_check(x_create(w->dir, "A", 1, &m->dir[1]), "model dirs");
	ru_check(x_create(w->dir, "B", 1, &m->dir[2]), "model dirs");
	ru_check(x_fsync(w->dir), "first sync");
	synced(m);
	for (step = 0; step < nops_per_writer; step++) {
		int d = (int)(rnd(&m->r) % 3), n = (int)(rnd(&m->r) % NNAME), op = (int)(rnd(&m->r) % 100);
		int d2 = (int)(rnd(&m->r) % 3), n2 = (int)(rnd(&m->r) % NNAME);
		struct obj *o = m->slot[d][n], *o2 = m->slot[d2][n2];
		char name[16], name2[16], what[64];
		vnode_t vp;
		snprintf(name, sizeof(name), "n%d", n); snprintf(name2, sizeof(name2), "n%d", n2);
		snprintf(what, sizeof(what), "%d op %d: %d/n%d %d/n%d", step, op, d, n, d2, n2);
		opmark(m, what);
		if (!o) {                                  // nothing there: create, link or move something here
			if (op < 45) {
				o = newobj(m, T_FILE);
				say(m, d, n, o, 0);
				e = x_create_id(m->dir[d], name, 0, (unsigned)o->uid, &vp);
				if (full(e)) { drop(o); giveup(m, d, n); continue; }
				if (e) { ru_check(e, "model create"); host_die("create"); }
				m->slot[d][n] = o;
				vrele(vp);
			} else if (op < 55) {
				o = newobj(m, T_DIR); o->nlink = 2;
				say(m, d, n, o, 0);
				e = x_create_id(m->dir[d], name, 1, (unsigned)o->uid, &vp);
				if (full(e)) { host_free(o); giveup(m, d, n); continue; }
				if (e) { ru_check(e, "model mkdir"); host_die("mkdir"); }
				m->slot[d][n] = o;
				vrele(vp);
			} else if (op < 65) {
				int len = op & 1 ? 20 : 300 + (int)(rnd(&m->r) % 600);
				o = newobj(m, T_LINK);
				for (i = 0; i < len; i++) o->data[i] = (unsigned char)('a' + pat((unsigned)o->uid, (unsigned)i, 0) % 26);
				o->size = len;
				say(m, d, n, o, 0);
				e = x_symlink_id(m->dir[d], name, (char *)o->data, (unsigned)o->uid);
				if (full(e)) { drop(o); giveup(m, d, n); continue; }
				if (e) { ru_check(e, "model symlink"); host_die("symlink"); }
				m->slot[d][n] = o;
			} else if (o2 && o2->type != T_DIR && op < 85) {
				vp = look(m, d2, n2);
				o2->nlink++; m->slot[d][n] = o2;
				say_obj(m, o2);
				e = x_link(vp, m->dir[d], name);
				if (e) { m->slot[d][n] = NULL; o2->nlink--; say_obj(m, o2); say(m, d, n, NULL, 0); ru_check(e, "model link"); }
				vrele(vp);
			} else if (o2) {
				m->slot[d][n] = o2; m->slot[d2][n2] = NULL;
				opmark(m, "rename to a free name");
				say(m, d2, n2, NULL, 0); say(m, d, n, o2, 0);
				e = x_rename2(m->dir[d2], name2, m->dir[d], name);
				if (e) {
					m->slot[d][n] = NULL; m->slot[d2][n2] = o2;
					say(m, d, n, NULL, 0); say(m, d2, n2, o2, 0);
					ru_check(e, "model rename");
				}
			}
		} else if (op < 40 && ISFILE(o)) {         // write: anywhere, also far past the end
			int off = op < 8 ? o->size : (int)(rnd(&m->r) % (op < 14 ? MAXF : 60000)), len = 1 + (int)(rnd(&m->r) % (op & 1 ? 700 : 40000));
			unsigned gen = rnd(&m->r) % 3;
			if (off + len > MAXF) len = MAXF - off;
			if (len <= 0) continue;
			vp = look(m, d, n);
			if (kpi_load == 10 && op % 4 == 1) {   // data goes out, is cut off, and new blocks take its place in the file
				off = 0; len = 40000;
				for (i = 0; i < len; i++) buf[i] = o->data[i] = pat((unsigned)o->uid, (unsigned)i, (gen + 1) % 3);
				if (o->size < len) o->size = len;
				say_obj(m, o);
				e = x_writeall(vp, 0, buf, len);
				x_push(vp);
				if (!e) { memset(o->data, 0, (size_t)o->size); o->size = 0; say_obj(m, o); e = x_setsize(vp, 0); }
				if (e) { vrele(vp); if (full(e)) giveup(m, d, n); else ru_check(e, "model cut"); continue; }
			}
			for (i = 0; i < len; i++) buf[i] = o->data[off + i] = pat((unsigned)o->uid, (unsigned)(off + i), gen);
			if (off + len > o->size) o->size = off + len;
			say_obj(m, o);
			uint64_t was; uint32_t nl; unsigned uid;
			(void)x_stat(vp, &was, &nl, &uid);
			// a full disk loses what a mapping wrote into a hole, so not there
			if ((uint64_t)(off + len) <= was && !kpi_full_pct && rnd(&m->r) % 3 == 0) e = x_mstore(vp, off, buf, len);
			else e = off + len == o->size && op < 8 ? x_append(vp, buf, len) : x_writeall(vp, off, buf, len);
			if (!e && op % 5 == 0) { x_open(vp); x_close(vp); }
			vrele(vp);
			if (full(e)) { giveup(m, d, n); continue; }
			ru_check(e, "model write");
		} else if (op < 52 && ISFILE(o)) {         // truncate or extend, to any byte
			int ns = op < 44 ? 0 : (int)(rnd(&m->r) % (op < 50 ? (unsigned)o->size + 1 : MAXF));
			if (ns > o->size) memset(o->data + o->size, 0, (size_t)(ns - o->size));
			else memset(o->data + ns, 0, (size_t)(o->size - ns));
			o->size = ns;
			say_obj(m, o);
			vp = look(m, d, n);
			e = x_setsize(vp, (uint64_t)ns);
			vrele(vp);
			if (full(e)) { giveup(m, d, n); continue; }
			ru_check(e, "model setsize");
		} else if (op < 62 && o->type != T_LINK) { // xattrs in the inode and in a block of their own
			int x = (int)(rnd(&m->r) % NXA), oldlen = o->xlen[x];
			unsigned olds = o->xseed[x];
			vp = look(m, d, n);
			if (oldlen >= 0 && op < 55) {
				o->xlen[x] = -1;
				say_obj(m, o);
				e = x_removexattr(vp, xname[x]);
				ru_check(e, "model removexattr");
			} else {
				int bs = (int)((struct ext4mount *)vfs_fsprivate(&themount))->em_blocksize;
				int len = x == 2 ? 100 + (int)(rnd(&m->r) % (unsigned)(bs > 2048 ? 2500 : bs / 2)) : (int)(rnd(&m->r) % 60);
				o->xlen[x] = len; o->xseed[x] = rnd(&m->r);
				for (i = 0; i < len; i++) buf[i] = pat(o->xseed[x], (unsigned)i, 9);
				say_obj(m, o);
				e = x_setxattr(vp, xname[x], buf, len);
				if (full(e)) { o->xlen[x] = oldlen; o->xseed[x] = olds; say_obj(m, o); }
				ru_check(e, "model setxattr");
			}
			vrele(vp);
		} else if (op < 76) {                      // remove, now and then while the file stays open
			vp = look(m, d, n);
			k = (int)(rnd(&m->r) % 4);
			if (ISFILE(o) && op < 68 && !held[k] && !o->open) {
				held[k] = o; o->open = 1; o->held = vp; x_open(vp); (void)vnode_get(vp);
			}
			m->slot[d][n] = NULL;
			if (o->type != T_DIR) { o->nlink--; say_obj(m, o); }
			say(m, d, n, NULL, 0);
			e = o->type == T_DIR ? x_rmdir(m->dir[d], name) : x_removevp(m->dir[d], vp, name);
			if (e) { ru_check(e, "model remove"); host_die("remove ENOSPC"); }
			vrele(vp);
			if (o->type == T_DIR) { host_free(o); } else { o->nlink++; drop(o); }
		} else if (op < 90 && o2 && o2 != o && (o->type == T_DIR) == (o2->type == T_DIR)) {
			// rename over an existing file or empty directory
			opmark(m, "rename over");
			m->slot[d2][n2] = o; m->slot[d][n] = NULL;
			if (o2->type != T_DIR) { o2->nlink--; say_obj(m, o2); }
			say(m, d, n, NULL, 0); say(m, d2, n2, o, 0);
			e = x_rename2(m->dir[d], name, m->dir[d2], name2);
			if (e) { ru_check(e, "model rename over"); host_die("rename over ENOSPC"); }
			if (o2->type == T_DIR) { host_free(o2); } else { o2->nlink++; drop(o2); }
		} else if (op < 96) {                      // the last close of a removed file, after another write
			k = (int)(rnd(&m->r) % 4);
			if (held[k]) {
				struct obj *h = held[k];
				if (op & 1) {      // its own bytes: the crash may bring the name back
					int off = (int)(rnd(&m->r) % 200000);
					for (i = 0; i < 9000; i++) buf[i] = pat((unsigned)h->uid, (unsigned)(off + i), 1);
					if (h->nlink > 0) {  // another name still shows it
						memcpy(h->data + off, buf, 9000);
						if (off + 9000 > h->size) h->size = off + 9000;
						say_obj(m, h);
					}
					e = x_writeall(h->held, off, buf, 9000);
					if (!full(e)) ru_check(e, "write to an open removed file");
				}
				x_close(h->held); vrele(h->held);
				h->open = 0; held[k] = NULL;
				if (h->nlink <= 0) { host_free(h->data); host_free(h); }
			}
		} else {
			vnode_t s = ISFILE(o) ? look(m, d, n) : m->dir[0];
			ru_check(x_fsync(s), "model fsync");
			if (s != m->dir[0]) vrele(s);
			ru_check(x_sync(), "model sync");
			synced(m);
		}
		if (rnd(&m->r) % 64 == 0) host_usleep(rnd(&m->r) % 20000);
	}
	// what is there now must be the model
	if (!host_faulted || (kpi_stopped() && !host_gone)) {
		int d, n;
		for (d = 0; d < 3; d++) for (n = 0; n < NNAME; n++) {
			char name[16];
			struct ver v, want;
			struct obj *o = m->slot[d][n];
			snprintf(name, sizeof(name), "n%d", n);
			observe(m->dir[d], name, &v, NULL);
			memset(&want, 0, sizeof(want));
			if (o) { want.type = o->type; want.uid = o->uid; want.nlink = o->nlink; want.size = o->type == T_DIR ? 0 : o->size;
				want.hash = o->type == T_DIR ? 0 : fnv(5, o->data, o->size); want.xhash = xhash_of(o->xlen, o->xseed); }
			if (!same(&v, &want, host_faulted)) bad("live w%d/%d/%s: type %d/%d uid %d/%d nlink %d/%d size %d/%d hash %x/%x x %x/%x", w->id, d, name,
			    v.type, want.type, v.uid, want.uid, v.nlink, want.nlink, v.size, want.size, v.hash, want.hash, v.xhash, want.xhash);
		}
	}
	for (k = 0; k < 4; k++) if (held[k]) { x_close(held[k]->held); vrele(held[k]->held); }
	vrele(m->dir[1]); vrele(m->dir[2]);
	// a device that goes away during this can not give back what no cache holds
	if (nbad && !host_gone) host_die("the live tree is not the model");
	host_free(buf);
}

/* e4h verify: the history up to the crash is in the log, the crashed image is mounted */
#define MAXV 4096
int model_verify(int writers)
{
	int w, d, n, i, k;
	for (w = 0; w < writers; w++) {
		static struct { int d, n, at; struct ver v; } vs[MAXV];
		static struct { int at; const char *what; } ops[MAXV];
		static struct ver base[3][NNAME], seen[3][NNAME];
		static int changed[3][NNAME];
		int nv = 0, nops = 0, at = 0, ever = 0, okat = -1;
		const char *name;
		const void *data;
		unsigned len;
		vnode_t top, dirs[3];
		char nm[24];

		memset(base, 0, sizeof(base)); memset(changed, 0, sizeof(changed));
		for (i = 0; host_history(i, &name, &data, &len); i++) {
			if (name[1] != '0' + w) continue;
			if (name[0] == 'S') {
				for (k = 0; k < nv; k++) base[vs[k].d][vs[k].n] = vs[k].v;
				nv = nops = 0; ever = 1;
			} else if (name[0] == 'O') {
				at++;
				if (nops < MAXV) { ops[nops].at = at; ops[nops++].what = name; }
			} else if (name[0] == 'V') {
				if (nv == MAXV) host_die("MAXV");
				d = name[3] - '0'; n = name[6] - '0'; if (name[7]) n = n * 10 + name[7] - '0';
				vs[nv].d = d; vs[nv].n = n; vs[nv].at = at; memcpy(&vs[nv].v, data, sizeof(struct ver)); nv++;
			}
		}
		if (!ever) continue;
		snprintf(nm, sizeof(nm), "w%d", w);
		if (x_lookup(rootvp, nm, &top)) { bad("%s is gone", nm); continue; }
		dirs[0] = top;
		if (x_lookup(top, "A", &dirs[1]) || x_lookup(top, "B", &dirs[2])) { bad("%s/A or B is gone", nm); continue; }
		for (k = 0; k < nv; k++) changed[vs[k].d][vs[k].n] = 1;
		for (d = 0; d < 3; d++) for (n = 0; n < NNAME; n++) {
			snprintf(nm, sizeof(nm), "n%d", n);
			observe(dirs[d], nm, &seen[d][n], NULL);
			if (!changed[d][n] && !same(&seen[d][n], &base[d][n], 0))
				bad("synced w%d/%d/%s: type %d/%d uid %d/%d nlink %d/%d size %d/%d hash %x/%x x %x/%x", w, d, nm, seen[d][n].type, base[d][n].type,
				    seen[d][n].uid, base[d][n].uid, seen[d][n].nlink, base[d][n].nlink, seen[d][n].size, base[d][n].size, seen[d][n].hash, base[d][n].hash,
				    seen[d][n].xhash, base[d][n].xhash);
		}
		// one point in the history since the sync must explain every name at once
		for (k = -1; k < nv && okat < 0; k++) {
			int all = 1;
			if (k >= 0) base[vs[k].d][vs[k].n] = vs[k].v;
			if (k >= 0 && k + 1 < nv && vs[k + 1].at == vs[k].at) continue;      // the middle of one operation
			for (d = 0; d < 3 && all; d++) for (n = 0; n < NNAME && all; n++) all = same(&seen[d][n], &base[d][n], 1);
			if (all) okat = k + 1;
		}
		if (okat < 0) {
			bad("w%d: the names fit no point since the last sync, %d changes", w, nv);
			for (k = 0; k < nops && k < 60; k++) bad("  %s", ops[k].what);
			for (d = 0; d < 3; d++) for (n = 0; n < NNAME; n++) if (changed[d][n])
				bad("  seen %d/n%d type %d uid %d nlink %d size %d", d, n, seen[d][n].type, seen[d][n].uid, seen[d][n].nlink, seen[d][n].size);
			for (k = 0; k < nv && k < 80; k++) bad("  op %d said %d/n%d type %d uid %d nlink %d size %d", vs[k].at, vs[k].d, vs[k].n, vs[k].v.type, vs[k].v.uid, vs[k].v.nlink, vs[k].v.size);
		}
		for (d = 2; d >= 0; d--) vrele(dirs[d]);
	}
	return nbad ? 90 : 0;
}

/* ---- fresh: files without a sync, a crash may only shorten them ---- */
#define FRESH_MAX 1500
void fresh_writer(void *arg)
{
	struct wargs *w = arg;
	struct rng r = { (unsigned)(kpi_seed * 6007 + w->id * 7907 + 1) };
	unsigned char *b = host_malloc(MAXF, 1);
	int *size = host_malloc(FRESH_MAX * sizeof(*size), 1);
	int i, k, n, off;

	if (nops_per_writer > FRESH_MAX) host_die("fresh: too many files");
	host_marker("SZ", "", 0);
	for (i = 0; i < nops_per_writer; i++) {
		// a new file in pieces, then a few bytes more for an old one, as a log gets them
		for (k = 0; k < 2; k++) {
			int f = k == 0 ? i : (int)(rnd(&r) % (unsigned)(i + 1)), end;
			unsigned uid = (unsigned)(w->id * 2000 + f + 1);
			char name[16];
			vnode_t vp;

			snprintf(name, sizeof(name), "f%d", f);
			end = size[f] + (k == 0 ? 1 + (int)(rnd(&r) % (i % 10 == 0 ? 300000 : 30000)) : 1 + (int)(rnd(&r) % 300));
			if (end > MAXF) continue;
			ru_check(k == 0 ? x_create_id(w->dir, name, 0, uid, &vp) : x_lookup(w->dir, name, &vp), "fresh open");
			for (off = size[f]; off < end; off += n) {
				n = 1 + (int)(rnd(&r) % 20000);
				if (n > end - off) n = end - off;
				for (int j = 0; j < n; j++) b[j] = pat(uid, (unsigned)(off + j), 0);
				ru_check(x_append(vp, b, n), "fresh write");
			}
			size[f] = end;
			if (rnd(&r) % 40 == 0) ru_check(x_fsync(vp), "fresh fsync");
			// cut a file with new data in it, the rest is data still
			if (rnd(&r) % 30 == 0) {
				struct { int w, f, at; } cut = { w->id, f, size[f] = (int)(rnd(&r) % (unsigned)end) };

				host_marker("SC", &cut, sizeof(cut));
				ru_check(x_setsize(vp, (uint64_t)size[f]), "fresh cut");
			}
			vrele(vp);
		}
		host_usleep(rnd(&r) % 20000);
	}
	host_free(b); host_free(size);
}
// a cut zeroes the rest of its last block at once, the shorter size comes with the commit. What is appended
// to the file in between can be on the disk already
static int fresh_was_cut(int w, int f, int at)
{
	const char *name;
	const void *data;
	unsigned len;
	int i;

	for (i = 0; host_history(i, &name, &data, &len); i++) {
		const int *c = data;
		if (!strcmp(name, "SC") && c[0] == w && c[1] == f && c[2] <= at && c[2] / 4096 == at / 4096) return 1;
	}
	return 0;
}
int fresh_verify(int writers)
{
	unsigned char *b = host_malloc(MAXF, 1);
	int w, f, i, got;

	for (w = 0; w < writers; w++) {
		char name[16];
		vnode_t dir, vp;

		snprintf(name, sizeof(name), "w%d", w);
		if (x_lookup(rootvp, name, &dir)) continue;
		for (f = 0; f < FRESH_MAX; f++) {
			snprintf(name, sizeof(name), "f%d", f);
			if (x_lookup(dir, name, &vp)) continue;
			ru_check(x_read(vp, 0, b, MAXF, &got), "fresh read");
			for (i = 0; i < got; i++) {
				if (b[i] == pat((unsigned)(w * 2000 + f + 1), (unsigned)i, 0)) continue;
				if (b[i] || !fresh_was_cut(w, f, i)) break;
				while (i + 1 < got && (i + 1) % 4096 && b[i + 1] == 0) i++;
			}
			if (i < got) bad("w%d/%s: byte %d of %d is %s", w, name, i, got, b[i] ? "not its own" : "zero");
			vrele(vp);
		}
		vrele(dir);
	}
	host_free(b);
	return nbad ? 90 : 0;
}

/* ---- race: a few names, many threads, nothing agreed ---- */
static void allowed(int e, const char *what)
{
	if (e == EFAULT && kpi_fault) return;
	if (e == 0 || e == ENOENT || e == EEXIST || e == ENOTEMPTY || e == ENOTDIR || e == EISDIR || e == ENOSPC || e == EPERM ||
	    e == -5 || e == EINVAL || e == ENOATTR || e == ENOTSUP || e == EBUSY) return;
	kprintf("race: %s gave %d\n", what, e);
	host_die("unexpected error in the race load");
}
void race_writer(void *arg)
{
	struct wargs *w = arg;
	struct rng r = { (unsigned)(kpi_seed * 31337 + w->id * 7177 + 3) };
	vnode_t dir[3], v1, v2;
	char a[8], b[8], *buf = host_malloc(70000, 1), *rd = host_malloc(70000, 1);
	int i, e, got, eof;

	kpi_reclaim_pct = 30;
	dir[0] = w->dir;
	for (i = 1; i < 3; i++) {
		const char *nm = i == 1 ? "A" : "B";
		while (x_lookup(w->dir, nm, &dir[i])) {
			e = x_create(w->dir, nm, 1, &dir[i]);
			if (e == 0) break;
			allowed(e, "mkdir A");
		}
	}
	for (i = 0; i < 70000; i++) buf[i] = 'R';
	for (i = 0; i < nops_per_writer; i++) {
		vnode_t d1 = dir[rnd(&r) % 3], d2 = dir[rnd(&r) % 3];
		int op = (int)(rnd(&r) % 100);
		off_t off = 0;
		snprintf(a, sizeof(a), "r%u", rnd(&r) % 6); snprintf(b, sizeof(b), "r%u", rnd(&r) % 6);
		if (op < 18) { e = x_create(d1, a, op < 4, &v1); allowed(e, "create"); if (!e) vrele(v1); }
		else if (op < 22) allowed(x_symlink(d1, a, op & 1 ? "short" : "/a/target/that/is/longer/than/the/sixty/bytes/which/fit/into/an/inode/itself"), "symlink");
		else if (op < 26) { eof = 0; allowed(x_readdir(d1, &off, rd, 8000, &got, &eof), "readdir"); }
		else {
			e = x_lookup(d1, a, &v1);
			allowed(e, "lookup");
			if (e) continue;
			if (rnd(&r) % 8 == 0) host_usleep(rnd(&r) % 300);
			if (op < 40) {
				e = x_type(v1) == VDIR ? x_rmdirvp(d1, v1, a) : x_removevp(d1, v1, a);
				allowed(e, "remove");
			} else if (op < 55) {
				if (x_lookup(d2, b, &v2)) v2 = NULL;
				if (v1 != v2 && (!v2 || (x_type(v1) == VDIR) == (x_type(v2) == VDIR))) allowed(x_renamevp(d1, v1, a, d2, v2, b), "rename");
				if (v2) vrele(v2);
			} else if (op < 62) { if (x_type(v1) != VDIR) allowed(x_link(v1, d2, b), "link"); }
			else if (op < 80) { if (x_type(v1) == VREG) { x_open(v1); e = op < 72 ? x_append(v1, buf, 1 + (int)(rnd(&r) % 9000)) : x_write(v1, rnd(&r) % 100000, buf, 1 + (int)(rnd(&r) % 20000)); allowed(e, "write"); x_close(v1); } }
			else if (op < 86) { if (x_type(v1) == VREG) allowed(x_setsize(v1, rnd(&r) % 60000), "setsize"); }
			else if (op < 90) allowed(x_setxattr(v1, "x", buf, (int)(rnd(&r) % (op & 1 ? 40 : 900))), "setxattr");
			else if (op < 92) allowed(x_removexattr(v1, "x"), "removexattr");
			else if (op < 97) { if (x_type(v1) == VREG) { allowed(x_read(v1, 0, rd, 70000, &got), "read"); while (got-- > 0) if (rd[got] && rd[got] != 'R') host_die("race: data of nobody"); } else if (x_type(v1) == VLNK) allowed(x_readlink(v1, rd, 200, &got), "readlink"); }
			else allowed(x_fsync(v1), "fsync");
			vrele(v1);
		}
	}
	vrele(dir[1]); vrele(dir[2]);
	host_free(buf); host_free(rd);
}
/*
 * names: programs working on the same names as in normal use (E4H_NAMES), the same patterns as names.c.
 * Everyone also keeps files nobody else touches, a damaged one means two files shared an inode or a block
 */
extern int nwriters;
const char *kpi_names = "save";
#define NOWN 12
static unsigned long long n_bad, n_gone, n_lost, n_shared, n_ops;
#define COUNT(x) __atomic_add_fetch(&(x), 1, __ATOMIC_SEQ_CST)
static unsigned char id_made[100000], id_seen[100000];
static int put(vnode_t d, const char *nm, const char *b, int len)
{
	vnode_t v;
	int e = x_create(d, nm, 0, &v);
	if (e == EEXIST && (e = x_lookup(d, nm, &v)) == 0) e = x_setsize(v, 0) ? 0 : 0;
	if (e) return e;
	x_open(v); e = x_write(v, 0, b, len); x_close(v); vrele(v);
	return e;
}
void names_writer(void *arg)
{
	struct wargs *w = arg;
	struct rng r = { (unsigned)(kpi_seed * 7331 + w->id * 7177 + 3) };
	vnode_t d = w->dir, v, t;
	char *b = host_malloc(9000, 1), *c = host_malloc(9000, 1), nm[32], n2[32];
	int gen[NOWN] = { 0 }, i, k, j, e, got, me = w->id;

	kpi_reclaim_pct = 30;
	for (i = 0; i < nops_per_writer; i++) {
		COUNT(n_ops);
		if (!strcmp(kpi_names, "lock")) {
			snprintf(nm, sizeof(nm), "lk%d", me); (void)put(d, nm, "x", 1);
			if (x_lookup(d, nm, &v) == 0) { e = x_link(v, d, "lock"); vrele(v); if (e == 0) (void)x_remove(d, "lock"); }
			if (rnd(&r) % 2) { if (x_lookup(d, "lock", &v) == 0) { host_usleep(rnd(&r) % 100); (void)x_link(v, d, "lock2"); vrele(v); } } else (void)x_remove(d, "lock2");
			(void)x_remove(d, nm);
		} else if (!strcmp(kpi_names, "save")) {
			snprintf(nm, sizeof(nm), "doc.tmp%d", me); for (k = 0; k < 8192; k++) b[k] = (char)('a' + me);
			(void)put(d, nm, b, 8192); (void)x_rename(d, nm, "doc");
			if (x_lookup(d, "doc", &v)) COUNT(n_lost);
			else { if (i % 4 == 0) host_usleep(rnd(&r) % 100); x_open(v); if (x_read(v, 0, c, 9000, &got) == 0) {   // an open file is whole, also when it was replaced since the lookup
				 for (k = 1; k < got && c[k] == c[0]; k++) ; if (got != 8192 || k < got) COUNT(n_shared); } x_close(v); vrele(v); }
		} else if (!strcmp(kpi_names, "rotate")) {
			if (me == 0) { snprintf(b, 20, "%d", i + 1); if (put(d, "log.new", b, 20) == 0 && x_lookup(d, "log.new", &v) == 0) { if (x_link(v, d, "log") == 0) id_made[i + 1] = 1; vrele(v); } (void)x_remove(d, "log.new"); }
			else { snprintf(nm, sizeof(nm), "log.%d.%d", me, i); (void)x_rename(d, "log", nm); }
		} else if (!strcmp(kpi_names, "tree")) {
			if (me % 2 == 0) {
				if (x_create(d, "d", 1, &t) && x_lookup(d, "d", &t)) t = NULL;
				for (k = 0; t && k < 6; k++) { snprintf(nm, sizeof(nm), "f%d", k); (void)put(t, nm, c, 5000); }
				if (t) { if (x_create(t, "sub", 1, &v) == 0) vrele(v); (void)x_symlink(t, "ln", "/tmp"); vrele(t); }
			} else if (x_lookup(d, "d", &t) == 0) {
				for (k = 0; k < 6; k++) { snprintf(nm, sizeof(nm), "f%d", k); (void)x_remove(t, nm); }
				(void)x_remove(t, "ln"); (void)x_rmdir(t, "sub"); vrele(t); (void)x_rmdir(d, "d");
			}
		} else if (!strcmp(kpi_names, "unlink")) {
			(void)put(d, "u", c, 3000); (void)x_remove(d, "u");
		} else if (!strcmp(kpi_names, "meta")) {
			if (me == 0) { (void)put(d, "x", c, 3000); (void)x_remove(d, "x"); }
			else if (x_lookup(d, "x", &v) == 0) { host_usleep(rnd(&r) % 100); (void)x_setxattr(v, "a", c, 40 + (int)(rnd(&r) % 800)); (void)x_setsize(v, rnd(&r) % 5000); vrele(v); }
		}
		if (i % 2) continue;
		k = (int)(rnd(&r) % NOWN); snprintf(n2, sizeof(n2), "own-%d-%d", me, k);
		if (gen[k]) {
			if (x_lookup(d, n2, &v)) COUNT(n_gone);
			else { x_open(v); e = x_read(v, 0, c, 9000, &got); for (j = 0; j < got && c[j] == (char)(gen[k] * 17 + me * 5 + k); j++) ; if (e || got != 6000 || j < got) COUNT(n_bad); x_close(v); vrele(v); (void)x_remove(d, n2); }
		}
		gen[k]++; for (j = 0; j < 6000; j++) b[j] = (char)(gen[k] * 17 + me * 5 + k);
		if (x_create(d, n2, 0, &v) == 0) { if (x_write(v, 0, b, 6000)) gen[k] = 0; vrele(v); } else gen[k] = 0;
	}
	host_free(b); host_free(c);
}
void names_result(vnode_t dir)
{
	unsigned long long lost = 0, twice = 0;
	char nm[32], b[32];
	vnode_t v;
	int m, i, got;
	for (m = 0; m < nwriters && !strcmp(kpi_names, "rotate"); m++) for (i = 0; i < nops_per_writer; i++) {
		if (m) snprintf(nm, sizeof(nm), "log.%d.%d", m, i); else if (i) break; else snprintf(nm, sizeof(nm), "log");
		if (x_lookup(dir, nm, &v)) continue;
		if (x_read(v, 0, b, 20, &got) == 0 && got) { int id = 0; for (char *p = b; *p >= '0' && *p <= '9'; p++) id = id * 10 + *p - '0'; if (id < 100000) id_seen[id]++; }
		vrele(v);
	}
	for (i = 1; i < 100000; i++) { lost += id_made[i] && !id_seen[i]; twice += id_seen[i] > 1; }
	host_stat("private files damaged", n_bad); host_stat("private files gone", n_gone);
	host_stat("shared files damaged", n_shared); host_stat("shared files lost", n_lost + lost); host_stat("files under two names", twice);
}

/* appenders: every append must be in the file once and whole */
static void appender(void *arg)
{
	struct wargs *w = arg;
	char rec[1000];
	int i;
	memset(rec, 'A' + w->id, sizeof(rec));
	for (i = 0; i < nops_per_writer; i++) ru_check(x_append(w->dir, rec, sizeof(rec)), "append");
}
void append_load(vnode_t dir, int threads)
{
	struct wargs w[16];
	void *t[16];
	vnode_t vp;
	int i, k, n[16] = { 0 }, got, torn = 0, total = threads * nops_per_writer * 1000;
	char *b = host_malloc((unsigned long)total + 1000, 1);
	if (x_create(dir, "log", 0, &vp)) host_die("append create");
	for (i = 0; i < threads; i++) { w[i].id = i; w[i].dir = vp; t[i] = host_thread(appender, &w[i]); }
	for (i = 0; i < threads; i++) host_join(t[i]);
	ru_check(x_read(vp, 0, b, total + 1000, &got), "append read");
	for (i = 0; i + 1000 <= got; i += 1000) {
		for (k = 1; k < 1000 && b[i + k] == b[i]; k++) ;
		if (k < 1000 || b[i] < 'A' || b[i] >= 'A' + threads) torn++; else n[b[i] - 'A']++;
	}
	for (k = 0, i = 0; i < threads; i++) k += n[i];
	host_stat("APPEND records written", (unsigned long long)(threads * nops_per_writer));
	host_stat("APPEND records lost", (unsigned long long)(threads * nops_per_writer - k));
	vrele(vp); host_free(b);
}

/* ---- below ---- */
static vnode_t below_x, below_y, below_xin, below_yin, below_top;
static int below_res[2];
static void below_mover(void *arg)
{
	int me = (int)(long)arg;

	host_usleep((unsigned)(kpi_seed * 7 + me * 3) % 20);
	below_res[me] = me ? x_rename2(below_top, "y", below_xin, "y") : x_rename2(below_top, "x", below_yin, "x");
}
static void below_want(int e, int want, const char *what)
{
	char m[120];
	if (e == want) return;
	snprintf(m, sizeof(m), "below: %s gave %d, not %d", what, e, want); host_die(m);
}
static vnode_t below_dir(vnode_t d, const char *name)
{
	vnode_t v;
	below_want(x_create(d, name, 1, &v), 0, "mkdir");
	return v;
}
static void below_links(vnode_t v, uint32_t want, const char *what)
{
	uint64_t size; uint32_t n; unsigned uid;
	below_want(x_stat(v, &size, &n, &uid), 0, "stat"); below_want((int)n, (int)want, what);
}
void below_load(vnode_t dir, int rounds)
{
	vnode_t a, b, c, e, f, up, v;
	int i, won[2] = { 0, 0 };
	void *t[2];

	// a disk whose /odd has a wrong ".." (below.sh makes it): an error, nothing changed, and it must come back
	if (x_lookup(rootvp, "odd", &a) == 0) {
		below_want(x_lookup(a, "in", &b), 0, "lookup below the wrong parent");
		c = below_dir(dir, "c");
		below_want(x_rename2(dir, "c", b, "c"), EIO, "a move below the wrong parent");
		below_want(x_lookup(dir, "c", &v), 0, "the directory after it"); vrele(v);
		below_want(x_lookup(b, "c", &v), ENOENT, "its new name after it");
		below_links(dir, 3, "links of the old parent after it"); below_links(b, 2, "links of the new parent after it");
		vrele(a); vrele(b); vrele(c);
		return;
	}
	a = below_dir(dir, "a"); b = below_dir(a, "b"); c = below_dir(b, "c"); e = below_dir(dir, "e"); f = below_dir(e, "empty");
	below_want(x_rename2(dir, "a", a, "new"), EINVAL, "a to a/new");
	below_want(x_rename2(dir, "a", b, "new"), EINVAL, "a to a/b/new");
	below_want(x_rename2(dir, "a", b, "c"), EINVAL, "a over a/b/c");
	below_want(x_rename2(dir, "a", c, "new"), EINVAL, "a to a/b/c/new");
	below_links(dir, 4, "links of the parent"); below_links(a, 3, "links of a"); below_links(b, 3, "links of b");
	below_want(x_rename2(b, "c", a, "c"), 0, "a/b/c up to a/c");
	below_links(b, 2, "links of b without c"); below_links(a, 4, "links of a with c");
	below_want(x_rename2(a, "c", b, "c"), 0, "a/c to the sibling b");
	below_want(x_rename2(b, "c", e, "empty"), 0, "a/b/c over the empty e/empty");
	below_links(e, 3, "links of e"); below_links(b, 2, "links of b at the end");
	below_want(x_rename2(dir, "a", c, "a"), 0, "a into the directory that was below it");
	below_want(x_rename2(dir, "e", b, "e"), EINVAL, "e below a, which is below e now");
	below_want(x_rename2(c, "a", dir, "a"), 0, "a back up");
	vrele(a); vrele(b); vrele(c); vrele(e); vrele(f);

	a = below_dir(dir, "deep");
	for (up = a, i = 0; i < 300; i++) { v = below_dir(up, "l"); if (up != a) vrele(up); up = v; }
	below_want(x_rename2(dir, "deep", up, "new"), EINVAL, "300 below");
	below_want(x_rename2(dir, "e", up, "e"), 0, "another one to 300 below"); below_want(x_rename2(up, "e", dir, "e"), 0, "and back");
	vrele(up); vrele(a);

	// x below y and y below x at once: one of them at most
	below_top = dir; below_x = below_dir(dir, "x"); below_y = below_dir(dir, "y"); below_xin = below_dir(below_x, "in"); below_yin = below_dir(below_y, "in");
	for (i = 0; i < rounds; i++) {
		kpi_seed++;
		t[0] = host_thread(below_mover, (void *)0L); t[1] = host_thread(below_mover, (void *)1L);
		host_join(t[0]); host_join(t[1]);
		if (!below_res[0] == !below_res[1]) host_die("below: both or none of the two moves worked");
		won[!below_res[0] ? 0 : 1]++;
		below_want(below_res[!below_res[0] ? 1 : 0], EINVAL, "the slower move");
		if (!below_res[0]) below_want(x_rename2(below_yin, "x", dir, "x"), 0, "x back"); else below_want(x_rename2(below_xin, "y", dir, "y"), 0, "y back");
	}
	host_stat("BELOW x first", (unsigned long long)won[0]); host_stat("BELOW y first", (unsigned long long)won[1]);
	vrele(below_x); vrele(below_y); vrele(below_xin); vrele(below_yin);
}
