// SPDX-License-Identifier: MIT
// file descriptors for objects the linuxkpi side owns (dma-bufs, sync_files, drm syncobjs)
// the descriptor holds one reference on the object, taken and dropped by the registered ops.
// select, poll and kevent (EVFILT_READ, EVFILT_WRITE) ask the object's poll op; an object with a
// wait queue (pd_lfile_waitq_alloc) wakes its waiters with pd_lfile_wakeup, one without is only
// ever asked once per call
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/file_internal.h>
#include <sys/filedesc.h>
#include <sys/ioctl.h>
#include <sys/kauth.h>
#include <sys/proc_internal.h>
#include <sys/stat.h>
#include <sys/uio_internal.h>
#include <sys/unistd.h>
#include <sys/vnode.h>
#include <libkern/section_keywords.h>
#include <vm/vm_kern.h>
#include <sys/select.h>
#include <sys/event_private.h>
#include <kern/locks.h>
#include <kern/kalloc.h>

#define f_flag fp_glob->fg_flag
#define f_ops fp_glob->fg_ops

struct pd_lfile_ops {
	void (*hold)(void *obj);
	void (*release)(void *obj);
	// nonzero when ready, which is a direction from select
	int (*poll)(void *obj, int which);
	// data is the kernel copy of the argument, len its size
	int (*ioctl)(void *obj, unsigned int cmd, void *data, size_t len);
	// a negative errno or the bytes read
	long (*read)(void *obj, void *buffer, size_t size, int nonblock);
	// the new offset or a negative errno, like linux llseek
	long long (*seek)(void *obj, long long offset, int whence);
	// the object's wait queue, or NULL when it has none
	struct pd_lfile_waitq *(*waitq)(void *obj);
};

// what waits on one object: select's waiters and kevent's knotes, under lock. gen counts the
// wakeups, so a select that asked the object and found it not ready can tell whether it missed one
struct pd_lfile_waitq {
	lck_mtx_t	lock;
	struct selinfo	sel;
	uint64_t	gen;
};

struct pd_lfile_waitq *pd_lfile_waitq_alloc(void);
void pd_lfile_waitq_free(struct pd_lfile_waitq *wq);
void pd_lfile_wakeup(struct pd_lfile_waitq *wq);

int pd_lfile_register(const struct pd_lfile_ops *ops);
int pd_lfile_reserve(int cloexec, int *fdp);
void pd_lfile_unreserve(int fd);
void pd_lfile_install(int fd, void *obj);
void *pd_lfile_get(int fd);

static const struct pd_lfile_ops *pd_lfile_ops;
static const struct fileops pd_lfileops;
static LCK_GRP_DECLARE(pd_lfile_lck_grp, "pd_lfile");

struct pd_lfile_waitq *
pd_lfile_waitq_alloc(void)
{
	struct pd_lfile_waitq *wq = kalloc_type(struct pd_lfile_waitq, Z_WAITOK | Z_ZERO | Z_NOFAIL);

	lck_mtx_init(&wq->lock, &pd_lfile_lck_grp, LCK_ATTR_NULL);
	return wq;
}

// once the object is gone: no descriptor is left, so no knote is attached
void
pd_lfile_waitq_free(struct pd_lfile_waitq *wq)
{
	if (wq == NULL) {
		return;
	}
	lck_mtx_lock(&wq->lock);
	selthreadclear(&wq->sel);
	lck_mtx_unlock(&wq->lock);
	lck_mtx_destroy(&wq->lock, &pd_lfile_lck_grp);
	kfree_type(struct pd_lfile_waitq, wq);
}

// the object's state changed (a fence signalled): wake select and fire the knotes. Any thread,
// with the object's own locks held, so the knotes' event does not ask the object again
void
pd_lfile_wakeup(struct pd_lfile_waitq *wq)
{
	if (wq == NULL) {
		return;
	}
	lck_mtx_lock(&wq->lock);
	wq->gen++;
	selwakeup(&wq->sel);
	KNOTE(&wq->sel.si_note, 1);
	lck_mtx_unlock(&wq->lock);
}

static struct pd_lfile_waitq *
pd_lfile_waitq_of(void *obj)
{
	return obj != NULL && pd_lfile_ops->waitq != NULL ? pd_lfile_ops->waitq(obj) : NULL;
}

// a descriptor still reserved by pd_lfile_reserve, with the proc fd lock held
static struct fileproc *
pd_lfile_reserved_locked(proc_t p, int fd)
{
	struct filedesc *fdp = &p->p_fd;
	struct fileproc *fp;

	if (fd < 0 || fd >= fdp->fd_nfiles ||
	    (fdp->fd_ofileflags[fd] & UF_RESERVED) == 0 ||
	    (fp = fdp->fd_ofiles[fd]) == NULL || fp->f_ops != &pd_lfileops) {
		return NULL;
	}
	return fp;
}

static int
pd_lfile_read(struct fileproc *fp, struct uio *uio, __unused int flags,
    __unused vfs_context_t ctx)
{
	char buffer[256];
	long got;

	if (pd_lfile_ops->read == NULL) {
		return ENXIO;
	}
	got = pd_lfile_ops->read(fp_get_data(fp), buffer,
	    MIN((size_t)uio_resid(uio), sizeof(buffer)), (fp->f_flag & FNONBLOCK) != 0);
	if (got < 0) {
		return (int)-got;
	}
	return uiomove(buffer, (int)got, uio);
}

static int
pd_lfile_ioctl(struct fileproc *fp, u_long cmd, caddr_t data, __unused vfs_context_t ctx)
{
	switch (cmd) {
	case FIONBIO:
	case FIOASYNC:
		return 0;
	}
	if (pd_lfile_ops->ioctl == NULL) {
		return ENOTTY;
	}
	return pd_lfile_ops->ioctl(fp_get_data(fp), (unsigned int)cmd, data, IOCPARM_LEN(cmd));
}

// the object is asked without wq's lock held (its poll may signal a fence, whose callbacks take it),
// then the wait is recorded unless a wakeup came in between
static int
pd_lfile_select(struct fileproc *fp, int which, void *wql, vfs_context_t ctx)
{
	void *obj = fp_get_data(fp);
	struct pd_lfile_waitq *wq;
	uint64_t gen;

	if (pd_lfile_ops->poll == NULL || obj == NULL) {
		return 1;
	}
	if ((wq = pd_lfile_waitq_of(obj)) == NULL) {
		return pd_lfile_ops->poll(obj, which);
	}
	for (;;) {
		lck_mtx_lock(&wq->lock);
		gen = wq->gen;
		lck_mtx_unlock(&wq->lock);
		if (pd_lfile_ops->poll(obj, which)) {
			return 1;
		}
		lck_mtx_lock(&wq->lock);
		if (wq->gen == gen) {
			selrecord(vfs_context_proc(ctx), &wq->sel, wql);
			lck_mtx_unlock(&wq->lock);
			return 0;
		}
		lck_mtx_unlock(&wq->lock);
	}
}

// MARK: - kevent, and through it poll

static int
pd_lfile_kn_ready(struct knote *kn)
{
	void *obj = fp_get_data(kn->kn_fp);

	if (obj == NULL) {
		return 0;
	}
	if (pd_lfile_ops->poll == NULL) {
		return 1;
	}
	return pd_lfile_ops->poll(obj, kn->kn_filter == EVFILT_WRITE ? FWRITE : FREAD);
}

static void
filt_pdlfiledetach(struct knote *kn)
{
	struct pd_lfile_waitq *wq = knote_kn_hook_get_raw(kn);

	if (wq != NULL) {
		lck_mtx_lock(&wq->lock);
		KNOTE_DETACH(&wq->sel.si_note, kn);
		lck_mtx_unlock(&wq->lock);
	}
}

// from pd_lfile_wakeup's KNOTE, wq's lock held: the hint says the state changed
static int
filt_pdlfileevent(struct knote *kn, long hint)
{
#pragma unused(kn)
	return hint != 0;
}

static int
filt_pdlfiletouch(struct knote *kn, struct kevent_qos_s *kev)
{
	kn->kn_sdata = kev->data;
	kn->kn_sfflags = kev->fflags;
	return pd_lfile_kn_ready(kn);
}

static int
filt_pdlfileprocess(struct knote *kn, struct kevent_qos_s *kev)
{
	int ready = pd_lfile_kn_ready(kn);

	if (ready) {
		knote_fill_kevent(kn, kev, 1);
	}
	return ready;
}

SECURITY_READ_ONLY_EARLY(struct filterops) pd_lfile_filtops = {
	.f_isfd    = 1,
	.f_detach  = filt_pdlfiledetach,
	.f_event   = filt_pdlfileevent,
	.f_touch   = filt_pdlfiletouch,
	.f_process = filt_pdlfileprocess,
};

// attached before the object is asked, so a wakeup after this cannot be missed
static int
pd_lfile_kqfilter(struct fileproc *fp, struct knote *kn, __unused struct kevent_qos_s *kev)
{
	struct pd_lfile_waitq *wq;

	if (kn->kn_filter != EVFILT_READ && kn->kn_filter != EVFILT_WRITE) {
		knote_set_error(kn, EINVAL);
		return 0;
	}
	wq = pd_lfile_waitq_of(fp_get_data(fp));
	kn->kn_filtid = EVFILTID_PDLFILE;
	knote_kn_hook_set_raw(kn, wq);
	if (wq != NULL) {
		lck_mtx_lock(&wq->lock);
		KNOTE_ATTACH(&wq->sel.si_note, kn);
		lck_mtx_unlock(&wq->lock);
	}
	return pd_lfile_kn_ready(kn);
}

static int
pd_lfile_close(struct fileglob *fg, __unused vfs_context_t ctx)
{
	void *obj = fg_get_data(fg);

	if (obj != NULL) {
		fg_set_data(fg, NULL);
		pd_lfile_ops->release(obj);
	}
	return 0;
}

static const struct fileops pd_lfileops = {
	.fo_type     = DTYPE_PDLFILE,
	.fo_read     = pd_lfile_read,
	.fo_write    = fo_no_write,
	.fo_ioctl    = pd_lfile_ioctl,
	.fo_select   = pd_lfile_select,
	.fo_close    = pd_lfile_close,
	.fo_drain    = fo_no_drain,
	.fo_kqfilter = pd_lfile_kqfilter,
};

int
pd_lfile_register(const struct pd_lfile_ops *ops)
{
	if (ops == NULL || ops->hold == NULL || ops->release == NULL) {
		return EINVAL;
	}
	pd_lfile_ops = ops;
	return 0;
}

// a descriptor reserved for the current process, filled in by pd_lfile_install
int
pd_lfile_reserve(int cloexec, int *fdp)
{
	proc_t p = current_proc();
	struct fileproc *fp;
	int error;

	if (pd_lfile_ops == NULL) {
		return ENXIO;
	}
	error = falloc_withinit(p, current_cached_proc_cred(p), vfs_context_current(),
	    &fp, fdp, NULL, NULL);
	if (error != 0) {
		return error;
	}
	if (cloexec) {
		fp->fp_flags |= FP_CLOEXEC;
	}
	fp->f_flag = FREAD | FWRITE;
	fp->f_ops = &pd_lfileops;
	fp_set_data(fp, NULL);
	return 0;
}

void
pd_lfile_unreserve(int fd)
{
	proc_t p = current_proc();
	struct fileproc *fp;

	proc_fdlock(p);
	fp = pd_lfile_reserved_locked(p, fd);
	proc_fdunlock(p);
	if (fp != NULL) {
		fp_free(p, fd, fp);
	}
}

// the descriptor takes over one reference the caller holds on obj
void
pd_lfile_install(int fd, void *obj)
{
	proc_t p = current_proc();
	struct fileproc *fp;

	proc_fdlock(p);
	fp = pd_lfile_reserved_locked(p, fd);
	if (fp == NULL) {
		proc_fdunlock(p);
		pd_lfile_ops->release(obj);
		return;
	}
	fp_set_data(fp, obj);
	procfdtbl_releasefd(p, fd, NULL);
	fp_drop(p, fd, fp, 1);
	proc_fdunlock(p);
}

// the object behind one of our descriptors, with a reference for the caller
void *
pd_lfile_get(int fd)
{
	proc_t p = current_proc();
	struct fileproc *fp;
	void *obj = NULL;

	if (fp_lookup(p, fd, &fp, 0) != 0) {
		return NULL;
	}
	if (fp->f_ops == &pd_lfileops && fp_get_data(fp) != NULL) {
		obj = fp_get_data(fp);
		pd_lfile_ops->hold(obj);
	}
	fp_drop(p, fd, fp, 0);
	return obj;
}

// lseek on a linux file, ESPIPE for any other descriptor
int
pd_lfile_lseek(proc_t p, int fd, off_t offset, int whence, off_t *retval)
{
	struct fileproc *fp;
	long long ret;
	int error;

	if ((error = fp_lookup(p, fd, &fp, 0)))
		return error;
	if (fp->f_ops != &pd_lfileops || pd_lfile_ops == NULL || pd_lfile_ops->seek == NULL) {
		fp_drop(p, fd, fp, 0);
		return ESPIPE;
	}
	ret = pd_lfile_ops->seek(fp_get_data(fp), offset, whence);
	fp_drop(p, fd, fp, 0);
	if (ret < 0)
		return (int)-ret;
	*retval = ret;
	return 0;
}

int
pd_lfile_stat(void *obj, void *ub, int isstat64)
{
	off_t size = 0;

	if (obj == NULL)
		return EBADF;
	if (pd_lfile_ops != NULL && pd_lfile_ops->seek != NULL) {
		long long ret = pd_lfile_ops->seek(obj, 0, SEEK_END);

		if (ret > 0)
			size = (off_t)ret;
	}
	if (isstat64 != 0) {
		struct stat64 *sb64 = (struct stat64 *)ub;

		bzero(sb64, sizeof(*sb64));
		sb64->st_mode = S_IFREG | 0600;
		sb64->st_nlink = 1;
		sb64->st_ino = (ino64_t)VM_KERNEL_ADDRHASH(obj);
		sb64->st_size = size;
		sb64->st_blksize = PAGE_SIZE;
		sb64->st_blocks = (size + 511) >> 9;
	} else {
		struct stat *sb = (struct stat *)ub;

		bzero(sb, sizeof(*sb));
		sb->st_mode = S_IFREG | 0600;
		sb->st_nlink = 1;
		sb->st_ino = (ino_t)VM_KERNEL_ADDRHASH(obj);
		sb->st_size = size;
		sb->st_blksize = PAGE_SIZE;
		sb->st_blocks = (size + 511) >> 9;
	}
	return 0;
}
