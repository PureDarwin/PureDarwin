// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * kpi.c - the xnu KPIs ext4.kext uses, over a host device model, plus the
 * workload that drives the kext's real vnops. Built against the xnu headers.
 */
#include "ext4.h"
#include <sys/buf.h>
#include <sys/malloc.h>
#include <sys/disk.h>
#include <sys/fcntl.h>
#include <sys/ubc.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <sys/mount.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOLib.h>
#include <stdarg.h>
#include "host.h"
#include "kpi.h"

#define DEVBS 512u

struct vnodeop_desc { const char *vdesc_name; };
static int (*find_op(vnode_t vp, struct vnodeop_desc *d))(void *);

/* ---- memory, logging, time ---- */
void *_MALLOC(size_t n, int type, int flags) { (void)type; return host_malloc(n, (flags & M_ZERO) != 0); }
void _FREE(void *p, int type) { (void)type; host_free(p); }
void kprintf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); host_log(fmt, ap); va_end(ap); }
void microuptime(struct timeval *tv) { unsigned long long u = host_now_us(); tv->tv_sec = (long)(u / 1000000); tv->tv_usec = (int)(u % 1000000); }
void microtime(struct timeval *tv) { microuptime(tv); tv->tv_sec += 1700000000; }
thread_t current_thread(void) { return (thread_t)host_self(); }
struct kthr { thread_continue_t fn; void *arg; };
static void kthr_main(void *a) { struct kthr k = *(struct kthr *)a; host_free(a); k.fn(k.arg, 0); }
kern_return_t kernel_thread_start(thread_continue_t fn, void *arg, thread_t *out)
{
	struct kthr *k = host_malloc(sizeof(*k), 0);
	k->fn = fn; k->arg = arg;
	(void)host_thread(kthr_main, k);   // detached: never joined
	*out = (thread_t)k;
	return KERN_SUCCESS;
}
void thread_deallocate(thread_t t) { (void)t; }
kern_return_t thread_terminate(thread_t t) { (void)t; host_thread_exit(); return 0; }

/* ---- locks ---- */
IOLock *IOLockAlloc(void) { return (IOLock *)host_mtx_new(0); }
void IOLockFree(IOLock *l) { host_mtx_free(l); }
void IOLockLock(IOLock *l) { host_mtx_lock(l); }
void IOLockUnlock(IOLock *l) { host_mtx_unlock(l); }
int _IOLockSleep_darwin14(IOLock *l, void *ev, UInt32 t) { (void)t; host_cv_wait_on(l, ev); return 0; }
int _IOLockSleepDeadline_darwin14(IOLock *l, void *ev, AbsoluteTime dl, UInt32 t)
{
	(void)t;
	host_cv_timedwait(l, ev, (unsigned long long)dl / 1000);
	return 0;
}
void clock_interval_to_deadline(uint32_t n, uint32_t scale, uint64_t *dl) { *dl = host_now_us() * 1000ull + (uint64_t)n * scale; }
void _IOLockWakeup_darwin14(IOLock *l, void *ev, bool one) { host_cv_wakeup(l, ev, one); }
IORecursiveLock *IORecursiveLockAlloc(void) { return (IORecursiveLock *)host_mtx_new(1); }
void IORecursiveLockFree(IORecursiveLock *l) { host_mtx_free(l); }
/* hold-time tracing of the outermost recursive hold (em_fs_lock) */
static __thread int rdepth;
// a page of the caller can be busy in another thread that waits for em_fs_lock, so none of these may run under it
int kpi_loose;                          // E4H_LOOSE: go on, to see what else is wrong
static void not_locked(const char *what) { if (rdepth && !kpi_loose) host_die(what); }
static __thread unsigned long long rstart;
static __thread void *racq;
unsigned long long kpi_max_hold;
int kpi_trace_holds;
void IORecursiveLockLock(IORecursiveLock *l)
{
	host_mtx_lock(l);
	if (rdepth++ == 0) { rstart = host_now_us(); racq = __builtin_return_address(1); }
}
boolean_t IORecursiveLockTryLock(IORecursiveLock *l)
{
	if (!host_mtx_trylock(l)) return 0;
	if (rdepth++ == 0) { rstart = host_now_us(); racq = __builtin_return_address(1); }
	return 1;
}
void IORecursiveLockUnlock(IORecursiveLock *l)
{
	if (--rdepth == 0) {
		unsigned long long h = host_now_us() - rstart;
		if (h > kpi_max_hold) kpi_max_hold = h;
		if (kpi_trace_holds && h > 30000)
			kprintf("HOLD %llu us acq %p rel %p\n", h, racq, __builtin_return_address(1));
	}
	host_mtx_unlock(l);
}
IORWLock *IORWLockAlloc(void) { return (IORWLock *)host_rw_new(); }
void IORWLockFree(IORWLock *l) { (void)l; }
void IORWLockRead(IORWLock *l) { host_rw_rd(l); }
void IORWLockWrite(IORWLock *l) { host_rw_wr(l); }
void IORWLockUnlock(IORWLock *l) { host_rw_unlock(l); }

/* ---- vnodes and mounts ---- */
struct vnode {
	enum vtype type;
	void *fsnode;
	mount_t mp;
	int (**ops)(void *);
	uint32_t vid;
	int refs, recycled, isroot;     // refs are iocounts, recycled means it goes away with the last one
	int use, dying, dead;           // opens, inside reclaim, reclaimed
	off_t size;
	dev_t rdev;
	struct vnode *next;
	struct page *pages;
};
struct mount {
	void *priv;
	uint64_t flags;
	struct vfsstatfs st;
};
static struct vnode devvnode = { .type = VBLK };
static struct vnode *allvn;
static void *vnlock;
static uint32_t vidgen = 1;

int vnode_create(uint32_t flavor, uint32_t size, void *data, vnode_t *vpp)
{
	struct vnode_fsparam *p = data;
	struct vnode *v = host_malloc(sizeof(*v), 1);
	(void)flavor; (void)size;
	v->type = p->vnfs_vtype; v->fsnode = p->vnfs_fsnode; v->mp = p->vnfs_mp;
	v->ops = p->vnfs_vops; v->size = p->vnfs_filesize; v->refs = 1;
	v->isroot = p->vnfs_markroot;
	host_mtx_lock(vnlock);
	v->vid = vidgen++; v->next = allvn; allvn = v;
	host_mtx_unlock(vnlock);
	*vpp = v;
	return 0;
}
int vnode_get(vnode_t v) { host_mtx_lock(vnlock); v->refs++; host_mtx_unlock(vnlock); return 0; }
// waits for a reclaim to finish, as xnu does
int vnode_getwithvid(vnode_t v, uint32_t vid)
{
	int e = 0;
	host_mtx_lock(vnlock);
	while (v->dying) host_cv_wait_on(vnlock, v);
	if (v->vid != vid || v->dead) e = ENOENT; else v->refs++;
	host_mtx_unlock(vnlock);
	return e;
}
int vnode_put(vnode_t v) { vrele(v); return 0; }
uint32_t vnode_vid(vnode_t v) { return v->vid; }
void *vnode_fsnode(vnode_t v) { return v->fsnode; }
void vnode_clearfsnode(vnode_t v) { v->fsnode = NULL; }
mount_t vnode_mount(vnode_t v) { return v->mp; }
int vnode_isdir(vnode_t v) { return v->type == VDIR; }
int vnode_isreg(vnode_t v) { return v->type == VREG; }
int vnode_islnk(vnode_t v) { return v->type == VLNK; }
int vnode_isinuse(vnode_t v, int c) { return v->use > c; }
int vnode_isrecycled(vnode_t v) { return v->recycled || v->dead || v->dying; }
int vnode_recycle(vnode_t v) { v->recycled = 1; return 0; }
int vnode_removefsref(vnode_t v) { (void)v; return 0; }
void vnode_settag(vnode_t v, int t) { (void)v; (void)t; }
dev_t vnode_specrdev(vnode_t v) { return v->rdev; }
void cache_purge(vnode_t v) { (void)v; }
static void reclaim(vnode_t v);
// files only, the loads keep directories referenced
int vflush(struct mount *mp, struct vnode *skip, int flags)
{
	struct vnode *v;
	(void)skip; (void)flags;
	for (v = allvn; v; v = v->next)
		if (v->mp == mp && v->type == VREG && !v->dead) reclaim(v);
	return 0;
}
int vnode_iterate(mount_t mp, int flags, int (*cb)(struct vnode *, void *), void *arg)
{
	struct vnode *v;
	(void)flags;
	host_mtx_lock(vnlock); v = allvn; host_mtx_unlock(vnlock);
	for (; v; v = v->next)
		if (v->mp == mp && !v->recycled && !v->dead && vnode_getwithvid(v, v->vid) == 0 && cb(v, arg) == VNODE_RETURNED)
			(void)vnode_put(v);
	return 0;
}
void *vfs_fsprivate(mount_t mp) { return mp->priv; }
void vfs_setfsprivate(mount_t mp, void *p) { mp->priv = p; }
uint64_t vfs_flags(mount_t mp) { return mp->flags; }
void vfs_setflags(mount_t mp, uint64_t f) { mp->flags |= f; }
void vfs_clearflags(mount_t mp, uint64_t f) { mp->flags &= ~f; }
int vfs_isrdonly(mount_t mp) { return (mp->flags & MNT_RDONLY) != 0; }
int vfs_isupdate(mount_t mp) { (void)mp; return 0; }
int vfs_iswriteupgrade(mount_t mp) { (void)mp; return 0; }
struct vfsstatfs *vfs_statfs(mount_t mp) { return &mp->st; }
int vfs_typenum(mount_t mp) { (void)mp; return 0; }
void vfs_setlocklocal(mount_t mp) { (void)mp; }
vfs_context_t vfs_context_create(vfs_context_t c) { (void)c; return (vfs_context_t)1; }
int vfs_context_rele(vfs_context_t c) { (void)c; return 0; }
errno_t vfs_fsadd(struct vfs_fsentry *e, vfstable_t *h) { (void)e; (void)h; return 0; }
errno_t vfs_fsremove(vfstable_t h) { (void)h; return 0; }

/* ---- device ioctls ---- */
errno_t VNOP_IOCTL(vnode_t vp, u_long cmd, caddr_t data, int fflag, vfs_context_t ctx)
{
	(void)vp; (void)fflag; (void)ctx;
	switch (cmd) {
	case DKIOCSYNCHRONIZECACHE: return host_dev_flush() ? EIO : 0;
	case DKIOCGETBLOCKSIZE: *(uint32_t *)data = DEVBS; return 0;
	case DKIOCGETBLOCKCOUNT: *(uint64_t *)data = host_dev_size() / DEVBS; return 0;
	case DKIOCISWRITABLE: *(uint32_t *)data = 1; return 0;
	}
	return ENOTTY;
}

/* ---- buffers: a coherent cache over the device, B_BUSY ownership ---- */
struct buf {
	vnode_t vp;
	daddr64_t blkno, lblkno;
	uint32_t count, size;
	char *data;
	int flags, error, done, iobuf, invalid, busy, valid;
	void *owner;
	struct buf *next;
	void *fsp;
};
#define NHASH 4096
static struct buf *bhash[NHASH];
static void *bmtx;

static struct buf *bc_get(daddr64_t blkno, int size)
{
	struct buf *b;
	unsigned h = (unsigned)blkno % NHASH;

	host_mtx_lock(bmtx);
	for (;;) {
		for (b = bhash[h]; b; b = b->next)
			if (b->blkno == blkno)
				break;
		if (b == NULL) {
			b = host_malloc(sizeof(*b), 1);
			b->vp = &devvnode; b->blkno = b->lblkno = blkno;
			b->count = b->size = (uint32_t)size;
			b->data = host_malloc((unsigned long)size, 0);
			b->next = bhash[h]; bhash[h] = b;
		}
		if (!b->busy)
			break;
		if (b->owner == host_self()) host_die("deadlock: a buffer this thread already holds");
		host_cv_wait_on(bmtx, b);
	}
	if ((int)b->size != size) {               // a different-size view of the same block: reread it
		host_free(b->data);
		b->data = host_malloc((unsigned long)size, 0);
		b->count = b->size = (uint32_t)size;
		b->valid = 0;
	}
	b->busy = 1;
	b->owner = host_self();
	b->flags = 0;
	b->error = 0;
	host_mtx_unlock(bmtx);
	return b;
}
static void bc_rel(struct buf *b)
{
	host_mtx_lock(bmtx);
	if (b->invalid) { b->valid = 0; b->invalid = 0; }
	b->busy = 0;
	b->owner = NULL;
	host_cv_wakeup(bmtx, b, 0);
	host_mtx_unlock(bmtx);
}
buf_t buf_getblk(vnode_t vp, daddr64_t blkno, int size, int slpflag, int slptimeo, int op)
{
	(void)vp; (void)slpflag; (void)slptimeo;
	struct buf *b = bc_get(blkno, size);
	if ((op & BLK_ONLYVALID) && !b->valid) { bc_rel(b); return NULL; }
	return b;
}
errno_t buf_meta_bread(vnode_t vp, daddr64_t blkno, int size, kauth_cred_t cred, buf_t *bpp)
{
	struct buf *b = bc_get(blkno, size);
	(void)vp; (void)cred;
	if (!b->valid) {
		if (host_dev_read((unsigned long long)blkno * DEVBS, b->data, (unsigned)size)) {
			bc_rel(b);
			*bpp = NULL;
			return EIO;
		}
		b->valid = 1;
	}
	*bpp = b;
	return 0;
}
void buf_brelse(buf_t b)
{
	if (b->iobuf)
		host_die("brelse of an iobuf");
	bc_rel(b);
}
int kpi_fastzero;
errno_t buf_bwrite(buf_t b)
{
	int e = 0;
	if (kpi_fastzero && b->invalid)      // diagnosis only: zero-fill writes cost nothing
		host_io_wait(host_io(1, (unsigned long long)b->blkno * DEVBS, b->data, b->count, 1));
	else
		e = host_dev_write((unsigned long long)b->blkno * DEVBS, b->data, b->count);
	b->valid = e == 0;
	bc_rel(b);
	return e ? EIO : 0;
}
// the write reaches the device some time after the call returned, the buffer stays busy until then
static int nasync;
static void bawrite_main(void *arg)
{
	host_usleep(host_rand() % 30000);
	(void)buf_bwrite(arg);
	__atomic_sub_fetch(&nasync, 1, __ATOMIC_SEQ_CST);
}
errno_t buf_bawrite(buf_t b)
{
	__atomic_add_fetch(&nasync, 1, __ATOMIC_SEQ_CST);
	b->owner = NULL;
	(void)host_thread(bawrite_main, b);   // detached: never joined
	return 0;
}
void buf_markinvalid(buf_t b) { b->invalid = 1; }
uintptr_t buf_dataptr(buf_t b) { return (uintptr_t)b->data; }
daddr64_t buf_blkno(buf_t b) { return b->blkno; }
vnode_t buf_vnode(buf_t b) { return b->vp; }
/* private I/O bufs */
buf_t buf_alloc(vnode_t vp) { struct buf *b = host_malloc(sizeof(*b), 1); b->vp = vp; b->iobuf = 1; return b; }
void buf_free(buf_t b) { host_free(b); }
void buf_setblkno(buf_t b, daddr64_t n) { b->blkno = n; }
void buf_setlblkno(buf_t b, daddr64_t n) { b->lblkno = n; }
void buf_setcount(buf_t b, uint32_t n) { b->count = n; }
void buf_setsize(buf_t b, uint32_t n) { b->size = n; }
void buf_setdataptr(buf_t b, uintptr_t p) { b->data = (char *)p; }
void buf_setflags(buf_t b, int32_t f) { b->flags |= f; }
static int nstartwrite;
int kpi_fail_commit;
errno_t buf_biowait(buf_t b)
{
	if (!b->fsp) host_die("biowait before strategy");
	if (host_io_wait(b->fsp)) b->error = EIO;
	b->fsp = NULL;
	if (!(b->flags & B_READ)) __atomic_sub_fetch(&nstartwrite, 1, __ATOMIC_SEQ_CST);
	return b->error;
}
void vnode_startwrite(vnode_t vp) { (void)vp; __atomic_add_fetch(&nstartwrite, 1, __ATOMIC_SEQ_CST); }
errno_t VNOP_STRATEGY(struct buf *b)
{
	if (!b->iobuf)
		host_die("strategy on a cached buf");
	// E4H_FAILCOMMIT: that commit block never makes it to the disk and the write reports it
	if (host_armed && kpi_fail_commit && !(b->flags & B_READ) && b->count >= 12 &&
	    ((uint32_t *)b->data)[0] == OSSwapHostToBigInt32(0xc03b3998u) && ((uint32_t *)b->data)[1] == OSSwapHostToBigInt32(2) &&
	    __atomic_sub_fetch(&kpi_fail_commit, 1, __ATOMIC_SEQ_CST) == 0) {
		b->error = EIO;
		host_marker("F", NULL, 0);
		host_faulted = 1;
		b->fsp = host_io(0, (unsigned long long)b->blkno * DEVBS, host_malloc(b->count, 0), b->count, 1);
		return 0;
	}
	// queued on the device, completed by biowait
	b->fsp = host_io((b->flags & B_READ) ? 0 : 1, (unsigned long long)b->blkno * DEVBS, b->data, b->count, 0);
	return 0;
}
// page_io asks the file system's strategy whether the write may go, and does it itself
errno_t buf_strategy(vnode_t devvp, void *ap) { (void)devvp; (void)ap; return 0; }
void buf_seterror(buf_t b, errno_t e) { b->error = e; }
void buf_biodone(buf_t b) { b->done = 1; }

/* ---- uio ---- */
struct uio { char *base; off_t off; user_ssize_t resid; int rw; };
off_t uio_offset(uio_t u) { return u->off; }
user_ssize_t uio_resid(uio_t u) { return u->resid; }
void uio_setoffset(uio_t u, off_t o) { u->off = o; }
void uio_setresid(uio_t u, user_ssize_t r) { u->resid = r; }
// E4H_MAPPED: every file is used as if a process had it mapped
int kpi_mapped;
int uio_isuserspace(uio_t u) { (void)u; return kpi_mapped; }
uio_t uio_create(int n, off_t off, int seg, int rw) { (void)n; (void)seg; struct uio *u = host_malloc(sizeof(*u), 1); u->off = off; u->rw = rw; return u; }
int uio_iovcnt(uio_t u) { (void)u; return 1; }
int uio_addiov(uio_t u, user_addr_t b, user_size_t n) { u->base = (char *)b; u->resid = (user_ssize_t)n; return 0; }
void uio_free(uio_t u) { host_free(u); }
int uiomove(const char *cp, int n, struct uio *u)
{
	not_locked("uiomove under em_fs_lock");
	if (n > u->resid) n = (int)u->resid;
	if (u->rw == UIO_READ) memcpy(u->base, cp, (size_t)n);
	else memcpy((char *)cp, u->base, (size_t)n);
	u->base += n; u->off += n; u->resid -= n;
	return 0;
}

/*
 * ---- UBC and cluster I/O ----
 * Pages stay dirty until a random moment: some go out with the write, some from another thread while
 * the writer goes on, the rest when a sync, a truncation or a reclaim pushes them through VNOP_PAGEOUT.
 * A page is busy while it is filled or written, and the completion callback runs before it is free again,
 * as in xnu. E4H_THROUGH writes every page at once.
 */
struct page { off_t off; int busy, dirty, valid; struct page *next; char data[4096];  unsigned failed; };
static void *pgm;                       // guards every page list and the flags of the pages
int kpi_through;
unsigned long long kpi_data_bytes;

static int blockmap(vnode_t vp, off_t off, size_t sz, daddr64_t *bpn, size_t *run, int flags)
{
	struct vnop_blockmap_args a = { .a_desc = &vnop_blockmap_desc, .a_vp = vp, .a_foffset = off,
	    .a_size = sz, .a_bpn = bpn, .a_run = run, .a_poff = NULL, .a_flags = flags, .a_context = NULL };
	return find_op(vp, &vnop_blockmap_desc)(&a);
}
// one page at a time, in as many pieces as its blocks need
static int (*find_op(vnode_t vp, struct vnodeop_desc *d))(void *);
static int page_io(vnode_t vp, off_t bstart, char *blk, int write, off_t eof)
{
	uint32_t o = 0;
	while (o < 4096 && bstart + o < eof) {
		daddr64_t bpn = 0;
		size_t run = 0;
		int e = blockmap(vp, bstart + o, 4096 - o, &bpn, &run, write ? VNODE_WRITE : VNODE_READ);
		if (e) return e;
		if (run == 0) host_die("blockmap run of 0");
		if (run > 4096 - o) run = 4096 - o;
		if (bpn == -1 && write) host_die("write blockmap gave a hole");
		// a write waits in the disk's queue while the file system goes on, also with a commit
		if (write && !kpi_through && host_rand() % 4 == 0) host_usleep(host_rand() % 12000);
		if (write) {
			struct buf b = { .vp = vp };
			struct vnop_strategy_args a = { .a_desc = &vnop_strategy_desc, .a_bp = &b };
			(void)find_op(vp, &vnop_strategy_desc)(&a);
			if (b.error) return b.error;
		}
		if (bpn == -1) memset(blk + o, 0, run);
		else if (host_io_wait(host_io(write, (unsigned long long)bpn * DEVBS, blk + o, (unsigned)run, 1))) return EIO;
		o += (uint32_t)run;
	}
	return 0;
}
static struct page *pg_find(vnode_t v, off_t off)
{
	struct page *p;
	for (p = v->pages; p && p->off != off; p = p->next) ;
	return p;
}
// the page at off, busy for the caller
static struct page *pg_get(vnode_t v, off_t off)
{
	struct page *p;
	host_mtx_lock(pgm);
	while ((p = pg_find(v, off)) != NULL && p->busy) host_cv_wait_on(pgm, v);
	if (!p) { p = host_malloc(sizeof(*p), 1); p->off = off; p->next = v->pages; v->pages = p; }
	p->busy = 1;
	host_mtx_unlock(pgm);
	return p;
}
// pgm held
static void pg_drop(vnode_t v, struct page *p)
{
	struct page **q;
	for (q = &v->pages; *q != p; q = &(*q)->next) ;
	*q = p->next;
	host_free(p);
}
// clean pages often go at once, so reads see the disk
static void pg_put(vnode_t v, struct page *p)
{
	host_mtx_lock(pgm);
	p->busy = 0;
	if (!p->valid || (!p->dirty && host_rand() % 4)) pg_drop(v, p);
	host_cv_wakeup(pgm, v, 0);
	host_mtx_unlock(pgm);
}
static int pg_fill(vnode_t v, struct page *p, off_t eof)
{
	int e = 0;
	if (p->valid) return 0;
	memset(p->data, 0, 4096);
	if (p->off < eof) {
		e = page_io(v, p->off, p->data, 0, p->off + 4096);
		if (p->off + 4096 > eof) memset(p->data + (eof - p->off), 0, (size_t)(p->off + 4096 - eof));
	}
	p->valid = e == 0;
	return e;
}
typedef int (*clio_t)(buf_t, void *);
static int data_failed;
// a busy page to the disk, a failed one stays dirty
static int pg_write(vnode_t v, struct page *p, off_t eof, clio_t cb, void *arg)
{
	int e;
	p->dirty = 0;
	if (p->off >= eof) return 0;
	e = page_io(v, p->off, p->data, 1, eof);
	if (e) { p->dirty = 1; __atomic_add_fetch(&data_failed, 1, __ATOMIC_SEQ_CST); }
	if (e == 0 && cb) {
		struct buf b = { .vp = v, .lblkno = p->off / 4096, .count = (uint32_t)(eof - p->off < 4096 ? (eof - p->off + 511) & ~511 : 4096) };
		__atomic_add_fetch(&kpi_data_bytes, b.count, __ATOMIC_RELAXED);
		if (host_rand() % 8 == 0) host_usleep(host_rand() % 2000);
		e = cb(&b, arg);
	}
	return e;
}
int32_t buf_flags(buf_t b) { return b->flags; }
daddr64_t buf_lblkno(buf_t b) { return b->lblkno; }
uint32_t buf_count(buf_t b) { return b->count; }
struct pgio { vnode_t v; struct page *p; off_t eof; clio_t cb; void *arg; struct pgio *next; };
static struct pgio *pgq;
static int pgthreads;
static void pg_async(void *a)
{
	(void)a;
	for (;;) {
		struct pgio *io;
		host_mtx_lock(pgm);
		while ((io = pgq) == NULL) host_cv_wait_on(pgm, &pgq);
		pgq = io->next;
		host_mtx_unlock(pgm);
		if (host_rand() % 4 == 0) host_usleep(host_rand() % 20000);
		(void)pg_write(io->v, io->p, io->eof, io->cb, io->arg);
		pg_put(io->v, io->p);
		host_free(io);
		__atomic_sub_fetch(&nasync, 1, __ATOMIC_SEQ_CST);
	}
}
static int pg_pageout(vnode_t v, struct page *p, int flags)
{
	struct vnop_pageout_args a = { .a_desc = &vnop_pageout_desc, .a_vp = v, .a_pl = (upl_t)p, .a_pl_offset = 0,
	    .a_f_offset = p->off, .a_size = 4096, .a_flags = flags };
	return find_op(v, &vnop_pageout_desc)(&a);
}
off_t ubc_getsize(vnode_t v) { return v->size; }
int vnode_waitforwrites(vnode_t v, int target, int flag, int timeout, const char *msg)
{
	struct page *p;
	(void)target; (void)flag; (void)timeout; (void)msg;
	not_locked("vnode_waitforwrites under em_fs_lock");
	host_mtx_lock(pgm);
	do {
		for (p = v->pages; p && !p->busy; p = p->next) ;
		if (p) host_cv_wait_on(pgm, v);
	} while (p);
	host_mtx_unlock(pgm);
	return 0;
}
int ubc_pages_resident(vnode_t v) { return v->pages != NULL; }
// push, wait for and drop the pages of [a, b), each once
errno_t ubc_msync(vnode_t v, off_t a, off_t b, off_t *r, int f)
{
	static unsigned rounds;
	unsigned round = __atomic_add_fetch(&rounds, 1, __ATOMIC_RELAXED);
	int err = 0, e;
	(void)r;
	not_locked("ubc_msync under em_fs_lock");
	for (;;) {
		struct page *p;
		int again = 0;
		host_mtx_lock(pgm);
		for (p = v->pages; p; p = p->next) {
			if (p->off + 4096 <= a || p->off >= b) continue;
			if (p->busy) { again |= f & (UBC_SYNC | UBC_INVALIDATE); continue; }
			if (p->dirty && p->failed != round && (f & (UBC_PUSHDIRTY | UBC_PUSHALL))) break;
			if (p->failed == round && !(f & UBC_INVALIDATE)) continue;
			if (f & UBC_INVALIDATE) break;
		}
		if (!p) {
			if (again) host_cv_wait_on(pgm, v);
			host_mtx_unlock(pgm);
			if (again) continue;
			return err;
		}
		if (!p->dirty || p->failed == round || !(f & (UBC_PUSHDIRTY | UBC_PUSHALL))) { pg_drop(v, p); host_mtx_unlock(pgm); continue; }
		p->busy = 1;
		host_mtx_unlock(pgm);
		// now and then it is the memory cleaner that takes the page
		e = pg_pageout(v, p, host_rand() % 16 ? UPL_MSYNC : 0);
		if (e) { err = e; p->failed = round; }
		pg_put(v, p);
	}
}
int ubc_setsize(vnode_t v, off_t s)
{
	off_t old = v->size;
	struct page *p;
	if (s < old) not_locked("ubc_setsize drops pages under em_fs_lock");
	v->size = s;
	if (s >= old) return 1;
	host_mtx_lock(pgm);
again:
	for (p = v->pages; p; p = p->next) {
		if (p->off + 4096 <= s) continue;
		if (p->busy) { host_cv_wait_on(pgm, v); goto again; }
		if (p->off < s) { memset(p->data + (s - p->off), 0, (size_t)(p->off + 4096 - s)); continue; }
		pg_drop(v, p);
		goto again;
	}
	host_mtx_unlock(pgm);
	return 1;
}
kern_return_t ubc_upl_commit_range(upl_t u, upl_offset_t o, upl_size_t s, int f) { (void)o; (void)s; (void)f; ((struct page *)u)->dirty = 0; return 0; }

kern_return_t ubc_upl_abort_range(upl_t u, upl_offset_t o, upl_size_t s, int f)
{
	struct page *p = (struct page *)u;
	(void)o; (void)s;
	if (f & UPL_ABORT_DUMP_PAGES) p->dirty = p->valid = 0;
	return 0;
}

// E4H_FAULT=N: every Nth write finds an invalid user page after its first page
int kpi_fault;
static int nfault;
#define PG_DIRTY_MAX 64
int cluster_write_ext(vnode_t vp, struct uio *u, off_t oldEOF, off_t newEOF, off_t headOff, off_t tailOff, int flags, clio_t cb, void *arg)
{
	(void)headOff; (void)tailOff;
	not_locked("cluster_write under em_fs_lock");
	int faulty = kpi_fault && __atomic_add_fetch(&nfault, 1, __ATOMIC_RELAXED) % kpi_fault == 0, page = 0, ndirty = 0, e = 0;
	struct page *p;
	while (u->resid > 0) {
		off_t bstart = u->off & ~(off_t)4095;
		uint32_t boff = (uint32_t)(u->off - bstart), n = 4096 - boff;
		unsigned how = kpi_through || (flags & IO_SYNC) ? 0 : host_rand() % 6;
		if (faulty && page++) return EFAULT;
		if ((user_ssize_t)n > u->resid) n = (uint32_t)u->resid;
		p = pg_get(vp, bstart);
		if (n < 4096 && (e = pg_fill(vp, p, oldEOF)) != 0) { pg_put(vp, p); return e; }
		memcpy(p->data + boff, u->base, n);
		p->valid = p->dirty = 1;
		u->base += n; u->off += n; u->resid -= n;
		if (how == 1) {
			struct pgio *io = host_malloc(sizeof(*io), 0);
			*io = (struct pgio){ vp, p, newEOF, cb, arg, NULL };
			__atomic_add_fetch(&nasync, 1, __ATOMIC_SEQ_CST);
			host_mtx_lock(pgm);
			io->next = pgq; pgq = io;       // the last one goes first
			for (; pgthreads < 4; pgthreads++) (void)host_thread(pg_async, NULL);
			host_cv_wakeup(pgm, &pgq, 0);
			host_mtx_unlock(pgm);
			continue;
		}
		if (how == 0) e = pg_write(vp, p, newEOF, cb, arg);
		pg_put(vp, p);
		if (e) return e;
	}
	host_mtx_lock(pgm);
	for (p = vp->pages; p; p = p->next) ndirty += p->dirty;
	host_mtx_unlock(pgm);
	return ndirty > PG_DIRTY_MAX ? ubc_msync(vp, 0, vp->size, NULL, UBC_PUSHDIRTY) : 0;
}
int cluster_read_ext(vnode_t vp, struct uio *u, off_t filesize, int flags, clio_t cb, void *arg)
{
	(void)flags; (void)cb; (void)arg;
	not_locked("cluster_read under em_fs_lock");
	while (u->resid > 0 && u->off < filesize) {
		off_t bstart = u->off & ~(off_t)4095;
		uint32_t boff = (uint32_t)(u->off - bstart), n = 4096 - boff;
		struct page *p = pg_get(vp, bstart);
		int e = pg_fill(vp, p, filesize);
		if (e) { pg_put(vp, p); return e; }
		if ((user_ssize_t)n > u->resid) n = (uint32_t)u->resid;
		if ((off_t)n > filesize - u->off) n = (uint32_t)(filesize - u->off);
		memcpy(u->base, p->data + boff, n);
		pg_put(vp, p);
		u->base += n; u->off += n; u->resid -= n;
	}
	return 0;
}
// the dirty pages alone, as a cleaner thread does
void x_push(vnode_t vp) { (void)ubc_msync(vp, 0, vp->size, NULL, UBC_PUSHDIRTY | UBC_SYNC); }
// a store through a mapping: the file system hears of it when the page goes out
int x_mstore(vnode_t vp, off_t off, const void *data, int len)
{
	while (len > 0) {
		off_t bstart = off & ~(off_t)4095;
		int boff = (int)(off - bstart), n = 4096 - boff < len ? 4096 - boff : len, e;
		struct page *p = pg_get(vp, bstart);
		e = pg_fill(vp, p, vp->size);
		if (e == 0) { memcpy(p->data + boff, data, (size_t)n); p->dirty = 1; }
		pg_put(vp, p);
		if (e) return e;
		off += n; data = (const char *)data + n; len -= n;
	}
	return 0;
}
int cluster_pagein(vnode_t v, upl_t u, upl_offset_t o, off_t f, int s, off_t fs, int fl) { (void)v; (void)u; (void)o; (void)f; (void)s; (void)fs; (void)fl; host_die("pagein"); return EIO; }
int cluster_pageout_ext(vnode_t v, upl_t u, upl_offset_t o, off_t f, int s, off_t fs, int fl, clio_t cb, void *arg)
{
	(void)o; (void)s; (void)fl;
	not_locked("cluster_pageout under em_fs_lock");
	return f >= fs ? EINVAL : pg_write(v, (struct page *)u, fs, cb, arg);
}

int cluster_write(vnode_t vp, struct uio *u, off_t o, off_t n, off_t h, off_t t, int fl) { return cluster_write_ext(vp, u, o, n, h, t, fl, NULL, NULL); }
int cluster_read(vnode_t vp, struct uio *u, off_t s, int fl) { return cluster_read_ext(vp, u, s, fl, NULL, NULL); }
int cluster_pageout(vnode_t v, upl_t u, upl_offset_t o, off_t f, int s, off_t fs, int fl) { return cluster_pageout_ext(v, u, o, f, s, fs, fl, NULL, NULL); }

/* ---- op descriptors and the default ops the tables name ---- */
#define D(n) struct vnodeop_desc vnop_##n##_desc = { .vdesc_name = #n };
D(advlock) D(blktooff) D(blockmap) D(close) D(create) D(default) D(fsync) D(getattr) D(getxattr)
D(inactive) D(ioctl) D(link) D(listxattr) D(lookup) D(mkdir) D(mknod) D(mmap) D(mnomap) D(offtoblk) D(open)
D(pagein) D(pageout) D(pathconf) D(read) D(readdir) D(readlink) D(reclaim) D(remove) D(removexattr)
D(rename) D(renamex) D(revoke) D(rmdir) D(select) D(setattr) D(setxattr) D(strategy) D(symlink) D(write)
#define S(n) int n(void *a) { (void)a; return ENOTSUP; }
S(err_advlock) S(err_create) S(err_link) S(err_mkdir) S(err_mknod) S(err_mmap) S(err_readdir)
S(err_readlink) S(err_remove) S(err_rename) S(err_rmdir) S(err_strategy) S(err_symlink)
S(fifo_close) S(fifo_ioctl) S(fifo_lookup) S(fifo_open) S(fifo_pathconf) S(fifo_read) S(fifo_select)
S(fifo_write) S(nop_revoke) S(spec_close) S(spec_ioctl) S(spec_lookup) S(spec_open) S(spec_pathconf)
S(spec_read) S(spec_select) S(spec_strategy) S(spec_write)
int vn_default_error(void) { return ENOTSUP; }

extern struct vnodeopv_desc ext4_vnodeop_opv_desc;
extern struct vfsops ext4_vfsops;

static int (*find_op(vnode_t vp, struct vnodeop_desc *d))(void *)
{
	const struct vnodeopv_entry_desc *e;
	(void)vp;
	for (e = ext4_vnodeop_opv_desc.opv_desc_ops; e->opve_op; e++)
		if (e->opve_op == d)
			return e->opve_impl;
	host_die("vnop missing");
	return NULL;
}

/* ---- the workload ---- */
struct mount themount;
vnode_t rootvp;

int kpi_reclaim_pct = 10;
// as vclean: push the pages, then the file system lets go of the inode
static void reclaim(vnode_t v)
{
	struct vnop_reclaim_args r = { .a_desc = &vnop_reclaim_desc, .a_vp = v };
	v->dying = 1;
	// now and then a sync meets a vnode that is half gone
	if (host_rand() % 4 == 0) host_usleep(host_rand() % 8000);
	if (v->type == VREG) {
		(void)x_fsync(v);
		(void)ubc_msync(v, 0, v->size, NULL, UBC_PUSHALL | UBC_INVALIDATE | UBC_SYNC);
		// a read that raced with a truncation leaves pages past the end, they go with the vnode
		(void)ubc_msync(v, 0, (off_t)1 << 62, NULL, UBC_INVALIDATE);
	}
	(void)find_op(v, &vnop_reclaim_desc)(&r);
	host_mtx_lock(vnlock);
	v->dying = 0; v->dead = 1; v->vid = 0;
	host_cv_wakeup(vnlock, v, 0);
	host_mtx_unlock(vnlock);
}
// vnode_put: inactive and reclaim run with the last iocount still held, a lookup meanwhile waits for the reclaim
void vrele(vnode_t v)
{
	host_mtx_lock(vnlock);
	if (v->refs == 1 && !v->use) {
		host_mtx_unlock(vnlock);
		struct vnop_inactive_args a = { .a_desc = &vnop_inactive_desc, .a_vp = v };
		(void)find_op(v, &vnop_inactive_desc)(&a);
		host_mtx_lock(vnlock);
		if (v->refs == 1 && !v->use && !v->isroot &&
		    (v->recycled || (kpi_reclaim_pct && (int)(host_rand() % 100) < kpi_reclaim_pct))) {
			v->dying = 1;
			host_mtx_unlock(vnlock);
			reclaim(v);
			host_mtx_lock(vnlock);
		}
	}
	v->refs--;
	host_mtx_unlock(vnlock);
}
// vrele runs inactive for every vnode nobody has open, so there is nothing to remember here
errno_t vnode_ref(vnode_t v) { (void)v; return 0; }
void vnode_rele(vnode_t v) { (void)v; }
void x_open(vnode_t v) { host_mtx_lock(vnlock); v->use++; host_mtx_unlock(vnlock); }
// the caller keeps its iocount
void x_close(vnode_t v)
{
	struct vnop_close_args a = { .a_desc = &vnop_close_desc, .a_vp = v, .a_fflag = FWRITE };
	(void)find_op(v, &vnop_close_desc)(&a);
	host_mtx_lock(vnlock); v->use--; host_mtx_unlock(vnlock);
}
static void cn_init(struct componentname *cn, const char *name, int op)
{
	memset(cn, 0, sizeof(*cn));
	cn->cn_nameiop = (uint32_t)op;
	cn->cn_flags = ISLASTCN;
	cn->cn_nameptr = cn->cn_pnbuf = (char *)name;
	cn->cn_namelen = (int)strlen(name);
	cn->cn_pnlen = cn->cn_namelen + 1;
}
int x_lookup(vnode_t dvp, const char *name, vnode_t *vpp)
{
	struct componentname cn;
	struct vnop_lookup_args a = { .a_desc = &vnop_lookup_desc, .a_dvp = dvp, .a_vpp = vpp, .a_cnp = &cn };
	cn_init(&cn, name, LOOKUP);
	*vpp = NULL;
	return find_op(dvp, &vnop_lookup_desc)(&a);
}
static __thread unsigned kpi_uid;
int x_create(vnode_t dvp, const char *name, int dir, vnode_t *vpp)
{
	struct componentname cn;
	struct vnode_attr va;
	int e;
	cn_init(&cn, name, CREATE);
	VATTR_INIT(&va);
	VATTR_SET(&va, va_type, dir ? VDIR : VREG);
	VATTR_SET(&va, va_mode, dir ? 0755 : 0644);
	if (kpi_uid) VATTR_SET(&va, va_uid, kpi_uid);
	if (dir) {
		struct vnop_mkdir_args a = { .a_desc = &vnop_mkdir_desc, .a_dvp = dvp, .a_vpp = vpp, .a_cnp = &cn, .a_vap = &va };
		e = find_op(dvp, &vnop_mkdir_desc)(&a);
	} else {
		struct vnop_create_args a = { .a_desc = &vnop_create_desc, .a_dvp = dvp, .a_vpp = vpp, .a_cnp = &cn, .a_vap = &va };
		e = find_op(dvp, &vnop_create_desc)(&a);
	}
	return e;
}
static void set_mapped(vnode_t vp)
{
	struct vnop_mmap_args a = { .a_desc = &vnop_mmap_desc, .a_vp = vp };
	if (kpi_mapped) (void)find_op(vp, &vnop_mmap_desc)(&a);
}
int x_write(vnode_t vp, off_t off, const void *data, int len)
{
	struct uio u = { (char *)data, off, len, UIO_WRITE };
	struct vnop_write_args a = { .a_desc = &vnop_write_desc, .a_vp = vp, .a_uio = &u, .a_ioflag = 0 };
	set_mapped(vp);
	return find_op(vp, &vnop_write_desc)(&a);
}
// every file's data and the metadata
int kpi_stopped(void)
{
#ifdef EXT4_ERROR_FS
	return ext4_aborted((struct ext4mount *)vfs_fsprivate(&themount));
#else
	return 0;
#endif
}
// sync has no way to tell of an error, here it counts
int x_sync(void)
{
	int was = data_failed, e = ext4_vfsops.vfs_sync(&themount, MNT_WAIT, NULL);
	return e ? e : kpi_stopped() || data_failed != was ? EIO : 0;
}
int x_fsync(vnode_t vp)
{
	struct vnop_fsync_args a = { .a_desc = &vnop_fsync_desc, .a_vp = vp, .a_waitfor = MNT_WAIT };
	return find_op(vp, &vnop_fsync_desc)(&a);
}
int x_symlink_id(vnode_t dvp, const char *name, const char *target, unsigned uid)
{
	kpi_uid = uid;
	int e = x_symlink(dvp, name, target);
	kpi_uid = 0;
	return e;
}
int x_symlink(vnode_t dvp, const char *name, const char *target)
{
	struct componentname cn;
	struct vnode_attr va;
	vnode_t vp = NULL;
	int e;
	cn_init(&cn, name, CREATE);
	VATTR_INIT(&va);
	if (kpi_uid) VATTR_SET(&va, va_uid, kpi_uid);
	{
		struct vnop_symlink_args a = { .a_desc = &vnop_symlink_desc, .a_dvp = dvp, .a_vpp = &vp, .a_cnp = &cn,
		    .a_vap = &va, .a_target = (char *)target };
		e = find_op(dvp, &vnop_symlink_desc)(&a);
	}
	if (e == 0) vrele(vp);
	return e;
}
int x_setsize(vnode_t vp, uint64_t size)
{
	struct vnode_attr va;
	struct vnop_setattr_args a = { .a_desc = &vnop_setattr_desc, .a_vp = vp, .a_vap = &va };
	VATTR_INIT(&va);
	VATTR_SET(&va, va_data_size, size);
	return find_op(vp, &vnop_setattr_desc)(&a);
}
int x_setxattr(vnode_t vp, const char *name, const void *data, int len)
{
	struct uio u = { (char *)data, 0, len, UIO_WRITE };
	struct vnop_setxattr_args a = { .a_desc = &vnop_setxattr_desc, .a_vp = vp, .a_name = name, .a_uio = &u };
	return find_op(vp, &vnop_setxattr_desc)(&a);
}
// a whole write, a short one counts as out of space
int x_writeall(vnode_t vp, off_t off, const void *data, int len)
{
	struct uio u = { (char *)data, off, len, UIO_WRITE };
	struct vnop_write_args a = { .a_desc = &vnop_write_desc, .a_vp = vp, .a_uio = &u, .a_ioflag = 0 };
	set_mapped(vp);
	int e = find_op(vp, &vnop_write_desc)(&a);
	return e ? e : u.resid ? ENOSPC : 0;
}
int x_create_id(vnode_t dvp, const char *name, int dir, unsigned uid, vnode_t *vpp)
{
	kpi_uid = uid;
	int e = x_create(dvp, name, dir, vpp);
	kpi_uid = 0;
	return e;
}
int x_append(vnode_t vp, const void *data, int len)
{
	struct uio u = { (char *)data, 0, len, UIO_WRITE };
	struct vnop_write_args a = { .a_desc = &vnop_write_desc, .a_vp = vp, .a_uio = &u, .a_ioflag = IO_APPEND };
	set_mapped(vp);
	int e = find_op(vp, &vnop_write_desc)(&a);
	return e ? e : u.resid ? ENOSPC : 0;
}
int x_read(vnode_t vp, off_t off, void *data, int len, int *got)
{
	struct uio u = { data, off, len, UIO_READ };
	struct vnop_read_args a = { .a_desc = &vnop_read_desc, .a_vp = vp, .a_uio = &u, .a_ioflag = 0 };
	set_mapped(vp);
	int e = find_op(vp, &vnop_read_desc)(&a);
	if (got) *got = len - (int)u.resid;
	return e;
}
// the vnode was looked up earlier, so another thread may have changed the name meanwhile, as in xnu
int x_removevp(vnode_t dvp, vnode_t vp, const char *name)
{
	struct componentname cn;
	struct vnop_remove_args a = { .a_desc = &vnop_remove_desc, .a_dvp = dvp, .a_vp = vp, .a_cnp = &cn };
	cn_init(&cn, name, DELETE);
	return find_op(dvp, &vnop_remove_desc)(&a);
}
int x_rmdirvp(vnode_t dvp, vnode_t vp, const char *name)
{
	struct componentname cn;
	struct vnop_rmdir_args a = { .a_desc = &vnop_rmdir_desc, .a_dvp = dvp, .a_vp = vp, .a_cnp = &cn };
	cn_init(&cn, name, DELETE);
	return find_op(dvp, &vnop_rmdir_desc)(&a);
}
int x_remove(vnode_t dvp, const char *name)
{
	vnode_t vp;
	int e = x_lookup(dvp, name, &vp);
	if (e) return e;
	e = x_removevp(dvp, vp, name);
	vrele(vp);
	return e;
}
int x_rmdir(vnode_t dvp, const char *name)
{
	vnode_t vp;
	int e = x_lookup(dvp, name, &vp);
	if (e) return e;
	e = x_rmdirvp(dvp, vp, name);
	vrele(vp);
	return e;
}
int x_renamevp(vnode_t fdvp, vnode_t fvp, const char *from, vnode_t tdvp, vnode_t tvp, const char *to)
{
	struct componentname fc, tc;
	struct vnop_rename_args a = { .a_desc = &vnop_rename_desc, .a_fdvp = fdvp, .a_fvp = fvp, .a_fcnp = &fc,
	    .a_tdvp = tdvp, .a_tvp = tvp, .a_tcnp = &tc };
	cn_init(&fc, from, DELETE); cn_init(&tc, to, RENAME);
	return find_op(fdvp, &vnop_rename_desc)(&a);
}
static int rename_once(vnode_t fdvp, const char *from, vnode_t tdvp, const char *to)
{
	vnode_t fvp, tvp = NULL;
	int e = x_lookup(fdvp, from, &fvp);
	if (e) return e;
	if (x_lookup(tdvp, to, &tvp) != 0) tvp = NULL;
	// the VFS answers these before the file system sees them
	if (tvp && (vnode_isdir(fvp) != vnode_isdir(tvp))) e = vnode_isdir(tvp) ? EISDIR : ENOTDIR;
	else if (fvp != tvp) e = x_renamevp(fdvp, fvp, from, tdvp, tvp, to);
	vrele(fvp);
	if (tvp) vrele(tvp);
	return e;
}
int x_rename2(vnode_t fdvp, const char *from, vnode_t tdvp, const char *to)
{
	int e, n = 0;
	do e = rename_once(fdvp, from, tdvp, to); while (e == -5 && ++n < 1024);  // as renameat does
	return e == -5 ? ENOENT : e;
}
int x_rename(vnode_t dvp, const char *from, const char *to) { return x_rename2(dvp, from, dvp, to); }
int x_link(vnode_t vp, vnode_t dvp, const char *name)
{
	struct componentname cn;
	struct vnop_link_args a = { .a_desc = &vnop_link_desc, .a_vp = vp, .a_tdvp = dvp, .a_cnp = &cn };
	cn_init(&cn, name, CREATE);
	return find_op(vp, &vnop_link_desc)(&a);
}
int x_readlink(vnode_t vp, char *buf, int cap, int *got)
{
	struct uio u = { buf, 0, cap, UIO_READ };
	struct vnop_readlink_args a = { .a_desc = &vnop_readlink_desc, .a_vp = vp, .a_uio = &u };
	int e = find_op(vp, &vnop_readlink_desc)(&a);
	*got = cap - (int)u.resid;
	return e;
}
int x_getxattr(vnode_t vp, const char *name, void *data, int cap, int *got)
{
	struct uio u = { data, 0, cap, UIO_READ };
	size_t sz = 0;
	struct vnop_getxattr_args a = { .a_desc = &vnop_getxattr_desc, .a_vp = vp, .a_name = name, .a_uio = &u, .a_size = &sz };
	int e = find_op(vp, &vnop_getxattr_desc)(&a);
	*got = cap - (int)u.resid;
	return e;
}
int x_removexattr(vnode_t vp, const char *name)
{
	struct vnop_removexattr_args a = { .a_desc = &vnop_removexattr_desc, .a_vp = vp, .a_name = name };
	return find_op(vp, &vnop_removexattr_desc)(&a);
}
int x_listxattr(vnode_t vp, char *buf, int cap, int *got)
{
	struct uio u = { buf, 0, cap, UIO_READ };
	size_t sz = 0;
	struct vnop_listxattr_args a = { .a_desc = &vnop_listxattr_desc, .a_vp = vp, .a_uio = &u, .a_size = &sz };
	int e = find_op(vp, &vnop_listxattr_desc)(&a);
	*got = cap - (int)u.resid;
	return e;
}
int x_readdir(vnode_t dvp, off_t *off, char *buf, int cap, int *got, int *eof)
{
	struct uio u = { buf, *off, cap, UIO_READ };
	int n = 0;
	struct vnop_readdir_args a = { .a_desc = &vnop_readdir_desc, .a_vp = dvp, .a_uio = &u, .a_eofflag = eof, .a_numdirent = &n };
	int e = find_op(dvp, &vnop_readdir_desc)(&a);
	*got = cap - (int)u.resid;
	*off = u.off;
	return e;
}
int x_stat(vnode_t vp, uint64_t *size, uint32_t *nlink, unsigned *uid)
{
	struct vnode_attr va;
	struct vnop_getattr_args a = { .a_desc = &vnop_getattr_desc, .a_vp = vp, .a_vap = &va };
	VATTR_INIT(&va);
	VATTR_WANTED(&va, va_data_size);
	VATTR_WANTED(&va, va_nlink);
	VATTR_WANTED(&va, va_uid);
	int e = find_op(vp, &vnop_getattr_desc)(&a);
	*size = va.va_data_size; *nlink = (uint32_t)va.va_nlink; *uid = va.va_uid;
	return e;
}
int x_type(vnode_t vp) { return vp->type; }
int x_getattr(vnode_t vp)
{
	struct vnode_attr va;
	struct vnop_getattr_args a = { .a_desc = &vnop_getattr_desc, .a_vp = vp, .a_vap = &va };
	VATTR_INIT(&va);
	VATTR_WANTED(&va, va_data_size);
	VATTR_WANTED(&va, va_mode);
	VATTR_WANTED(&va, va_modify_time);
	return find_op(vp, &vnop_getattr_desc)(&a);
}

// deterministic file content for name/seed
void fill(char *buf, int len, unsigned seed)
{
	int i;
	for (i = 0; i < len; i++) { seed = seed * 1103515245u + 12345u; buf[i] = (char)('a' + (seed >> 16) % 26); }
}

static int stop_flag;
int nops_per_writer = 1500;
int nwriters = 2;

static void writer(void *arg)
{
	struct wargs *w = arg;
	char name[64], buf[8192];
	int i, dur = 0;
	for (i = 0; i < nops_per_writer && !stop_flag; i++) {
		vnode_t vp;
		int len = 300 + (int)(host_rand() % 1200);
		snprintf(name, sizeof(name), "s%d", i);
		if (x_create(w->dir, name, 0, &vp) == 0) {
			fill(buf, len, (unsigned)(w->id * 100000 + i));
			ru_check(x_write(vp, 0, buf, len), "write");
			vrele(vp);
		}
		if (i % 7 == 3 && i > 20) {          // sqlite-ish journal churn: remove and rename
			snprintf(name, sizeof(name), "s%d", i - 20);
			(void)x_remove(w->dir, name);
			{
				char from[64], to[64];
				snprintf(from, sizeof(from), "s%d", i - 10);
				snprintf(to, sizeof(to), "r%d", i % 50);
				(void)x_rename(w->dir, from, to);
			}
		}
		if (i % 37 == 0) {                   // a subdirectory now and then
			snprintf(name, sizeof(name), "dir%d", i);
			if (x_create(w->dir, name, 1, &vp) == 0) vrele(vp);
		}
		if (i % 25 == 0) {                   // a durable file: written, fsynced, never touched again
			char mk[128];
			snprintf(name, sizeof(name), "D%d", dur);
			if (x_create(w->dir, name, 0, &vp) == 0) {
				len = 500 + (int)(host_rand() % 7000);
				fill(buf, len, (unsigned)(w->id * 7777 + dur * 13 + 1));
				ru_check(x_write(vp, 0, buf, len), "write D");
				ru_check(x_fsync(vp), "fsync");
				snprintf(mk, sizeof(mk), "/w%d/%s", w->id, name);
				host_marker(mk, buf, (unsigned)len);
				vrele(vp);
			}
			dur++;
		}
	}
}

/* The reuse load: durable files, trees and rewritten files go away while new files take blocks,
 * and nothing syncs in between. Markers: "/path" is durable with this content, "-/path" its removal
 * starts, "~/path" its replacement by a file of another size starts. */
static int nospc_seen;
static void refused(int e, const char *what)
{
	if (e != EROFS && e != EIO) { kprintf("%s: %d after the journal stopped\n", what, e); host_die("a write was taken"); }
}
// this thread met the injected error. If the file system stopped it takes no change now, but can still be read
static void after_error(void)
{
	char buf[70000];
	vnode_t dir, vp, nvp;
	int got = 0;

	if (kpi_stopped() && !host_gone) {
		if (x_lookup(rootvp, "probe", &dir) || x_lookup(dir, "p", &vp)) host_die("no lookup after the journal stopped");
		if (x_read(vp, 0, buf, 64, &got)) host_die("no read after the journal stopped");
		refused(x_create(dir, "late", 0, &nvp), "create");
		refused(x_create(dir, "late", 1, &nvp), "mkdir");
		refused(x_symlink(dir, "late", "x"), "symlink");
		refused(x_link(vp, dir, "late"), "link");
		refused(x_rename(dir, "p", "q"), "rename");
		refused(x_remove(dir, "p"), "remove");
		refused(x_rmdir(rootvp, "probe"), "rmdir");
		refused(x_write(vp, 0, buf, 60000), "write");
		refused(x_append(vp, buf, 10), "append");
		refused(x_setsize(vp, 0), "truncate");
		refused(x_setsize(vp, 100000), "extend");
		refused(x_setxattr(vp, "a", buf, 10), "setxattr");
		refused(x_fsync(vp), "fsync");
		vrele(vp); vrele(dir);
	}
	host_thread_exit();
}
#define RU_FILES 10
#define RU_MAX   (96 * 1024)
void ru_check(int e, const char *what)
{
	if (e == ENOSPC) { __atomic_add_fetch(&nospc_seen, 1, __ATOMIC_RELAXED); return; }
	if (e && host_faulted) after_error();
	if (e) { kprintf("reuse: %s failed %d\n", what, e); host_die(what); }
}
void ru_marker(const char *how, int id, const char *name, const void *data, int len)
{
	char mk[128];
	snprintf(mk, sizeof(mk), "%s/w%d/%s", how, id, name);
	host_marker(mk, data, (unsigned)len);
}
// 1 when all of it is on the disk, a file cut short by a full disk is removed again
static int ru_file(vnode_t dir, const char *name, char *buf, int len, unsigned seed, int xattr)
{
	vnode_t vp;
	int e = x_create(dir, name, 0, &vp);
	ru_check(e, "create");
	if (e) return 0;
	fill(buf, len, seed);
	e = x_writeall(vp, 0, buf, len);
	ru_check(e, "write");
	if (e == 0 && xattr)
		(void)x_setxattr(vp, "reuse", buf, 2000);
	vrele(vp);
	if (e) { (void)x_remove(dir, name); return 0; }
	return 1;
}
static void reuse_writer(void *arg)
{
	struct wargs *w = arg;
	char name[64], path[96];
	char *buf = host_malloc(RU_MAX, 0), *kept[RU_FILES + 4];
	int klen[RU_FILES + 4];
	int r, i;

	for (i = 0; i < RU_FILES + 4; i++) kept[i] = host_malloc(RU_MAX, 0);
	for (r = 0; r < nops_per_writer; r++) {
		vnode_t sub = NULL, vp;
		int have[RU_FILES + 4] = { 0 }, tree;

		for (i = 0; i < RU_FILES; i++) {
			klen[i] = 4096 + (int)(host_rand() % (RU_MAX - 4096));
			snprintf(name, sizeof(name), "k%d_%d", r, i);
			have[i] = ru_file(w->dir, name, kept[i], klen[i], (unsigned)(w->id * 100003 + r * 101 + i), i % 3 == 0);
		}
		// every other block written, so the extents need a tree block of their own
		snprintf(name, sizeof(name), "x%d", r);
		if (x_create(w->dir, name, 0, &vp) == 0) {
			int b;
			for (b = 0; b < 24; b += 2) {
				fill(buf, 4096, (unsigned)(r * 31 + b));
				ru_check(x_writeall(vp, (off_t)b * 4096, buf, 4096), "sparse write");
			}
			vrele(vp);
		}
		snprintf(name, sizeof(name), "t%d", r);
		tree = x_create(w->dir, name, 1, &sub);
		ru_check(tree, "mkdir");
		tree = tree == 0;
		for (i = RU_FILES; tree && i < RU_FILES + 4; i++) {
			klen[i] = 300 + (int)(host_rand() % 9000);
			snprintf(name, sizeof(name), "c%d", i);
			have[i] = ru_file(sub, name, kept[i], klen[i], (unsigned)(w->id * 7001 + r * 211 + i), 0);
		}
		snprintf(name, sizeof(name), "l%d", r);
		memset(buf, 'l', 200); buf[200] = 0;
		ru_check(x_symlink(w->dir, name, buf), "symlink");
		ru_check(x_sync(), "sync");
		for (i = 0; i < RU_FILES + 4; i++) {
			if (!have[i]) continue;
			if (i < RU_FILES) snprintf(path, sizeof(path), "k%d_%d", r, i);
			else snprintf(path, sizeof(path), "t%d/c%d", r, i);
			ru_marker("", w->id, path, kept[i], klen[i]);
		}
		if (host_rand() % 4 == 0) host_usleep(host_rand() % 20000);

		// old data goes, new data comes, in turns and with no sync
		for (i = 0; i < RU_FILES; i++) {
			snprintf(name, sizeof(name), "k%d_%d", r, i);
			if (have[i] && i % 5 == 4) {
				ru_marker("~", w->id, name, NULL, 0);
				if (x_lookup(w->dir, name, &vp) == 0) {
					int nl = klen[i] / 2;
					ru_check(x_setsize(vp, 0), "truncate");
					fill(buf, nl, (unsigned)(r * 977 + i));
					ru_check(x_writeall(vp, 0, buf, nl), "rewrite");
					vrele(vp);
				}
			} else if (have[i]) {
				ru_marker("-", w->id, name, NULL, 0);
				ru_check(x_remove(w->dir, name), "remove");
			}
			if (i & 1) {
				snprintf(name, sizeof(name), "n%d_%d", r, i);
				(void)ru_file(w->dir, name, buf, 2048 + (int)(host_rand() % 60000), (unsigned)(r * 13 + i), 0);
			}
		}
		snprintf(name, sizeof(name), "x%d", r);
		(void)x_remove(w->dir, name);
		snprintf(name, sizeof(name), "l%d", r);
		(void)x_remove(w->dir, name);
		if (tree) {
			for (i = RU_FILES; i < RU_FILES + 4; i++) {
				if (!have[i]) continue;
				snprintf(path, sizeof(path), "t%d/c%d", r, i);
				ru_marker("-", w->id, path, NULL, 0);
				snprintf(name, sizeof(name), "c%d", i);
				ru_check(x_remove(sub, name), "remove child");
			}
			vrele(sub);
			snprintf(name, sizeof(name), "t%d", r);
			ru_check(x_rmdir(w->dir, name), "rmdir");
		}
		for (i = 0; i < 6; i++) {
			snprintf(name, sizeof(name), "m%d_%d", r, i);
			(void)ru_file(w->dir, name, buf, 2048 + (int)(host_rand() % 40000), (unsigned)(r * 17 + i), 0);
			if (i % 3 == 0) {
				snprintf(name, sizeof(name), "d%d_%d", r, i);
				if (x_create(w->dir, name, 1, &vp) == 0) vrele(vp);
			}
		}
		// the round's leftovers go with the next one, so the disk stays as full as it began
		if (r > 0) {
			for (i = 0; i < RU_FILES; i++) {
				snprintf(name, sizeof(name), "n%d_%d", r - 1, i);
				if (i & 1) (void)x_remove(w->dir, name);
				if (i < 6) {
					snprintf(name, sizeof(name), "m%d_%d", r - 1, i);
					(void)x_remove(w->dir, name);
				}
				if (i < 6 && i % 3 == 0) {
					snprintf(name, sizeof(name), "d%d_%d", r - 1, i);
					(void)x_rmdir(w->dir, name);
				}
				snprintf(name, sizeof(name), "k%d_%d", r - 1, i);
				if (i % 5 == 4) (void)x_remove(w->dir, name);
			}
		}
	}
	for (i = 0; i < RU_FILES + 4; i++) host_free(kept[i]);
	host_free(buf);
}
/* E4H_LOAD=split: a file of single block extents, filled in from its end until the disk is full, must
 * still have every block that was written. ops is how many blocks are free when it starts */
static void split_load(vnode_t dir, int nfree)
{
	struct ext4mount *emp = vfs_fsprivate(&themount);
	char want[4096], got[4096];
	vnode_t vp;
	int i, last, bad = 0;

	if (x_create(dir, "split", 0, &vp)) host_die("create split");
	while (ext4_free_blocks_count(emp) > (uint64_t)nfree) {     // ballast of its own, one block at a time
		vnode_t b;
		static int n;
		char name[32];
		snprintf(name, sizeof(name), "b%d", n++);
		if (x_create(dir, name, 0, &b)) break;
		memset(want, 'b', sizeof(want));
		i = ext4_free_blocks_count(emp) > (uint64_t)nfree + 600 ? 512 : 1;
		while (i-- > 0 && x_writeall(b, (off_t)i * 4096, want, 4096) == 0)
			;
		vrele(b);
	}
	(void)x_fsync(vp);
	for (i = 1500; i > 0; i--) {
		fill(want, 4096, (unsigned)i);
		if (x_writeall(vp, (off_t)i * 2 * 4096, want, 4096)) break;
	}
	last = i;
	for (i = 1500; i > last; i--) {
		fill(want, 4096, (unsigned)i);
		memset(got, 0, sizeof(got));
		if (x_read(vp, (off_t)i * 2 * 4096, got, 4096, NULL) || memcmp(got, want, 4096)) bad++;
	}
	host_stat("SPLIT blocks written", (unsigned long long)(1500 - last));
	host_stat("SPLIT blocks lost", (unsigned long long)bad);
	vrele(vp);
}
/* E4H_LOAD=churn: a disk with room for little more than what is deleted each round, every write must fit */
static void churn_load(vnode_t dir, int rounds)
{
	struct ext4mount *emp = vfs_fsprivate(&themount);
	const int fsz = 1 << 20;
	char *buf = host_malloc(fsz, 1);
	unsigned long long t0;
	char name[32];
	vnode_t vp;
	off_t off = 0;
	int i, e, failed = 0;

	for (i = 0; i < 4; i++) {
		snprintf(name, sizeof(name), "c%d", i);
		if (!ru_file(dir, name, buf, fsz, 1, 0)) host_die("churn setup");
	}
	if (x_create(dir, "fill", 0, &vp)) host_die("churn fill");
	while (ext4_free_blocks_count(emp) > 24 + 64) {             // data leaves 64 blocks to the metadata
		if (x_writeall(vp, off, buf, 4096)) break;
		off += 4096;
	}
	vrele(vp);
	(void)x_fsync(dir);
	t0 = host_now_us();
	for (i = 0; i < rounds; i++) {
		snprintf(name, sizeof(name), "c%d", i);
		e = x_remove(dir, name);
		if (e && !failed) host_die("churn remove");
		snprintf(name, sizeof(name), "c%d", i + 4);
		if (!ru_file(dir, name, buf, fsz, (unsigned)i, 0)) failed++;
	}
	host_stat("CHURN rounds", (unsigned long long)rounds);
	host_stat("CHURN writes that did not fit", (unsigned long long)failed);
	host_stat("CHURN ms", (host_now_us() - t0) / 1000);
	host_free(buf);
}
/* E4H_LOAD=links: a link that is always replaced by a rename, between trees that come and go. After any
 * crash it must still be there and name one of its targets, marker "@/path" says from when on */
static void links_writer(void *arg)
{
	struct wargs *w = arg;
	char target[80], name[32], buf[4096];
	vnode_t sub, vp;
	int r, i;

	for (r = 0; r < nops_per_writer; r++) {
		snprintf(target, sizeof(target), "/nix/store/%032d-puredarwin-system-0.1", r);
		ru_check(x_symlink(w->dir, "new", target), "symlink");
		ru_check(x_rename(w->dir, "new", "cur"), "rename link");
		if (r == 0) {
			ru_check(x_fsync(w->dir), "fsync");
			ru_marker("@", w->id, "cur", NULL, 0);
		}
		snprintf(name, sizeof(name), "s%d", r);
		ru_check(x_create(w->dir, name, 1, &sub), "mkdir");
		for (i = 0; i < 3; i++) {
			char c[8];
			snprintf(c, sizeof(c), "%d", i);
			ru_check(x_create(sub, c, i < 2, &vp), "create");
			if (i == 2) {
				fill(buf, sizeof(buf), (unsigned)r);
				ru_check(x_writeall(vp, 0, buf, sizeof(buf)), "write");
			}
			vrele(vp);
		}
		if (r % 5 == w->id % 5)
			(void)x_fsync(w->dir);
		for (i = 0; i < 3; i++) {
			char c[8];
			snprintf(c, sizeof(c), "%d", i);
			ru_check(i < 2 ? x_rmdir(sub, c) : x_remove(sub, c), "remove");
		}
		vrele(sub);
		ru_check(x_rmdir(w->dir, name), "rmdir");
		if (host_rand() % 8 == 0) host_usleep(host_rand() % 20000);
	}
}
// ballast until pct percent of the disk is used
static void ru_ballast(vnode_t dir, int pct)
{
	struct ext4mount *emp = vfs_fsprivate(&themount);
	char *buf = host_malloc(1 << 20, 1);
	vnode_t vp;
	off_t off = 0;
	uint64_t want = emp->em_blocks_count * (uint64_t)(100 - pct) / 100;

	if (x_create(dir, "ballast", 0, &vp)) host_die("ballast");
	while (ext4_free_blocks_count(emp) > want + 256) {
		if (x_writeall(vp, off, buf, 1 << 20)) break;
		off += 1 << 20;
	}
	vrele(vp);
	host_free(buf);
}

// every free block holds bytes of files that are gone, and none of them may show up in a new one
static void old_data(vnode_t dir)
{
	struct ext4mount *emp = vfs_fsprivate(&themount);
	char *buf = host_malloc(1 << 20, 0), name[16];
	int i, n;
	vnode_t vp;
	memset(buf, 'O', 1 << 20);
	for (n = 0; ext4_free_blocks_count(emp) > 700; n++) {
		snprintf(name, sizeof(name), "old%d", n);
		if (x_create(dir, name, 0, &vp)) host_die("old data");
		ru_check(x_writeall(vp, 0, buf, 1 << 20), "old data");
		vrele(vp);
	}
	(void)x_sync();
	for (i = 0; i < n; i++) { snprintf(name, sizeof(name), "old%d", i); ru_check(x_remove(dir, name), "old data goes"); }
	(void)x_sync();
	host_free(buf);
}
// the "other process": times lookup+getattr and a tiny write on a separate directory
static void prober(void *arg)
{
	vnode_t dir = arg, vp;
	char buf[64] = "probe";
	int n = 0;
	while (!stop_flag) {
		unsigned long long t0 = host_now_us(), t1;
		if (x_lookup(dir, "p", &vp) == 0) {
			(void)x_getattr(vp);
			vrele(vp);
		}
		t1 = host_now_us();
		host_lat(0, t1 - t0);
		if (x_lookup(dir, "p", &vp) == 0) {
			(void)x_write(vp, (n++ % 16) * 64, buf, 64);
			vrele(vp);
		}
		host_lat(1, host_now_us() - t1);
		host_usleep(2000);
	}
}
static void syncer(void *arg)
{
	(void)arg;
	while (!stop_flag) {
		host_usleep(300000);
		(void)ext4_vfsops.vfs_sync(&themount, MNT_NOWAIT, NULL);
	}
}

static int do_mount(void)
{
	int e;
	vnlock = host_mtx_new(0);
	bmtx = host_mtx_new(0);
	pgm = host_mtx_new(0);
	themount.flags = 0;
	e = ext4_vfsops.vfs_mount(&themount, &devvnode, 0, NULL);
	if (e) return e;
	return ext4_vfsops.vfs_root(&themount, &rootvp, NULL);
}

int kpi_load, kpi_full_pct;
int kpi_run(int mode, int writers, int ops)
{
	struct wargs w[24];
	vnode_t pdir = NULL, vp;
	int i, e;
	char name[16];

	e = do_mount();
	if (e) { kprintf("mount failed %d\n", e); return e; }
	if (mode == 4) {                          // model_verify, then a clean unmount
		const char *first = "";
		const void *data;
		unsigned len;

		(void)host_history(0, &first, &data, &len);
		i = strcmp(first, "SZ") ? model_verify(writers) : fresh_verify(writers);
		while (__atomic_load_n(&nasync, __ATOMIC_SEQ_CST))
			host_usleep(1000);
		e = ext4_vfsops.vfs_unmount(&themount, 0, NULL);
		return i ? i : e;
	}
	if (mode == 1) {                          // replay check: mount (replays), unmount clean
		return ext4_vfsops.vfs_unmount(&themount, 0, NULL);
	}
	nwriters = writers; nops_per_writer = ops;
	for (i = 0; i < nwriters; i++) {
		snprintf(name, sizeof(name), "w%d", i);
		w[i].id = i;
		if ((kpi_load == 6 || kpi_load == 8) && i) { w[i].dir = w[0].dir; continue; }   // the race load shares one directory
		if (x_create(rootvp, name, 1, &w[i].dir)) host_die("mkdir w");
	}
	if (x_create(rootvp, "probe", 1, &pdir)) host_die("mkdir probe");
	if (x_create(pdir, "p", 0, &vp)) host_die("create p");
	vrele(vp);
	if (kpi_full_pct)
		ru_ballast(pdir, kpi_full_pct);
	if (kpi_load == 10)
		old_data(pdir);
	host_arm();
	if (kpi_load == 2)
		split_load(w[0].dir, ops);
	else if (kpi_load == 3)
		churn_load(w[0].dir, ops);
	else if (kpi_load == 7)
		append_load(w[0].dir, 6);
	else if (kpi_load == 9)
		below_load(w[0].dir, ops);
	else {
		void *wt[24], *pt, *st;
		for (i = 0; i < nwriters; i++)
			wt[i] = host_thread(kpi_load == 1 ? reuse_writer : kpi_load == 4 ? links_writer : kpi_load == 5 || kpi_load == 10 ? model_writer : kpi_load == 6 ? race_writer : kpi_load == 8 ? names_writer : kpi_load == 11 ? fresh_writer : writer, &w[i]);
		pt = host_thread(prober, pdir);
		st = host_thread(syncer, NULL);
		for (i = 0; i < nwriters; i++)
			host_join(wt[i]);
		stop_flag = 1;
		host_join(pt);
		host_join(st);
		if (kpi_load == 8) names_result(w[0].dir);
	}
	if (nospc_seen)
		host_stat("ENOSPC", (unsigned long long)nospc_seen);
	{
		struct ext4mount *emp = vfs_fsprivate(&themount);
		host_stat("COMMITS", emp->em_stats.jnl_commits);
		host_stat("DATA bytes", kpi_data_bytes);
	}
	while (__atomic_load_n(&nasync, __ATOMIC_SEQ_CST))
		host_usleep(1000);
	host_marker("#end-of-load", "", 0);
	for (i = 0; mode == 2 && kpi_load >= 5 && i < nwriters; i++)
		if (kpi_load == 5 || kpi_load == 10 || i == 0) vrele(w[i].dir);
	if (mode == 2)                            // clean unmount at the end
		return ext4_vfsops.vfs_unmount(&themount, 0, NULL);
	return 0;
}

// the kext's assertions
void panic(const char *f, ...) { char b[256]; va_list ap; va_start(ap, f); vsnprintf(b, sizeof(b), f, ap); va_end(ap); host_die(b); __builtin_unreachable(); }
