// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * ext4_vnops.c - vnode operations for read-only ext4
 */
#include "ext4.h"
#include <sys/buf.h>
#include <sys/malloc.h>
#include <sys/uio.h>
#include <sys/ubc.h>
#include <sys/vnode_if.h>
#include <sys/dirent.h>
#include <sys/namei.h>
#include <sys/kernel.h>
#include <sys/unistd.h>
#include <sys/syslimits.h>
#include <sys/fcntl.h>
// macOS's Kernel.framework has no fsctl.h, the root-auth fsctl is PureDarwin's boot path only
#if __has_include(<sys/fsctl.h>)
#include <sys/fsctl.h>
#endif
#include <sys/disk.h>
#include <sys/xattr.h>
#include <string.h>
#include <vm/vm_kern.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <miscfs/fifofs/fifo.h>
#include <sys/stat.h>
#include <miscfs/specfs/specdev.h>

/*
 * ext4's on-disk directory-entry file types are numbered independently of BSD's
 * d_type values - EXT4_FT_DIR is 2, which is DT_CHR; EXT4_FT_REG_FILE is 1,
 * which is DT_FIFO. Copying one into the other makes readdir() describe every
 * directory as a character device, which anything that trusts d_type then gets
 * wrong (CFBundle stops recognising bundle layouts, for one).
 */
static uint8_t
ext4_ft_to_dtype(uint8_t ft)
{
	switch (ft) {
	case EXT4_FT_REG_FILE:	return DT_REG;
	case EXT4_FT_DIR:	return DT_DIR;
	case EXT4_FT_CHRDEV:	return DT_CHR;
	case EXT4_FT_BLKDEV:	return DT_BLK;
	case EXT4_FT_FIFO:	return DT_FIFO;
	case EXT4_FT_SOCK:	return DT_SOCK;
	case EXT4_FT_SYMLINK:	return DT_LNK;
	default:		return DT_UNKNOWN;
	}
}

int (**ext4_vnodeop_p)(void *);

/* Blocks read per em_fs_lock acquisition. The lock is mount-wide, so a block
 * at a time makes every read contend with every other vnop on the mount. */
#define EXT4_READ_BATCH_BLOCKS  32

static void ext4_free_when_unused(vnode_t vp);
static int ext4_ensure_block(struct ext4node *ep, uint32_t lblk,
    uint64_t *pblk_out);

/*
 * Getting a vnode for an inode is two steps, because no thread may wait for a
 * vnode with em_fs_lock held (see the lock order at em_fs_lock in ext4.h).
 * ext4_vget_begin() runs under em_fs_lock and only looks at the per-mount inode
 * hash, which keeps an inode at one vnode. If the inode is not there it adds a
 * placeholder with the inode read. ext4_vget_finish() runs without the lock and
 * does what can sleep on a vnode: vnode_getwithvid(), waiting for another
 * thread's placeholder, vnode_create().
 *
 * A placeholder stands for a live inode: a name can only be removed through the
 * vnode of its inode, and there is none until the placeholder is filled in.
 */
struct ext4_vget {
	ino_t            ino;
	vnode_t          vp;    // cached vnode, vid tells if it is still this inode's
	uint32_t         vid;
	struct ext4node *ep;    // our own placeholder, vnode_create is still to be called
};

static int
ext4_vget_begin(struct ext4mount *emp, ino_t ino, struct ext4_vget *g)
{
	IOLock *hlock = (IOLock *)emp->em_hash_lock;
	struct ext4_node_bucket *bucket = &emp->em_node_hash[EXT4_NODE_HASH(ino)];
	struct ext4node *ep;
	struct ext4_inode raw;
	enum vtype vtype;
	int error;

	memset(g, 0, sizeof(*g));
	g->ino = ino;

	IOLockLock(hlock);
	LIST_FOREACH(ep, bucket, e_hash) {
		if (ep->e_ino != ino)
			continue;
		if (!ep->e_alloc_wip) {
			g->vp = ep->e_vp;
			g->vid = vnode_vid(ep->e_vp);
		}
		IOLockUnlock(hlock);
		return 0;
	}
	IOLockUnlock(hlock);

	// placeholders are only added under em_fs_lock, so nobody else adds this inode meanwhile
	error = ext4_read_inode(emp, ino, &raw);
	if (error)
		return error;
	vtype = ext4_mode_to_vtype(le16(raw.i_mode));
	if (vtype == VNON) {
		E4LOG("inode %llu has invalid mode 0%o",
		    (unsigned long long)ino, le16(raw.i_mode));
		return EIO;
	}

	ep = (struct ext4node *)_MALLOC(sizeof(*ep), M_TEMP, M_WAITOK | M_ZERO);
	if (ep == NULL)
		return ENOMEM;
	ep->e_lock = IOLockAlloc();
	ep->e_tlock = IORWLockAlloc();
	if (ep->e_lock == NULL || ep->e_tlock == NULL) {
		if (ep->e_lock)
			IOLockFree((IOLock *)ep->e_lock);
		if (ep->e_tlock)
			IORWLockFree((IORWLock *)ep->e_tlock);
		_FREE(ep, M_TEMP);
		return ENOMEM;
	}
	ep->e_mount     = emp;
	ep->e_ino       = ino;
	ep->e_alloc_wip = 1;
	ep->e_raw       = raw;
	ep->e_size      = le32(raw.i_size_lo) | ((uint64_t)le32(raw.i_size_high) << 32);
	ep->e_vtype     = vtype;
	{
		uint32_t xv = 0;
		size_t xs = 0;
		if (ext4_xattr_get(emp, ino, EXT4_XATTR_INDEX_TRUSTED, "bsdflags", &xv, sizeof(xv), &xs) == 0 &&
		    xs == sizeof(xv))
			ep->e_xflags = le32(xv);
	}
	IOLockLock(hlock);
	LIST_INSERT_HEAD(bucket, ep, e_hash);
	IOLockUnlock(hlock);
	g->ep = ep;
	return 0;
}

// EAGAIN: the cached vnode went away or another thread was creating it, look again from the start
static int
ext4_vget_finish(struct ext4mount *emp, struct ext4_vget *g, vnode_t dvp,
    vnode_t *vpp, struct componentname *cnp)
{
	IOLock *hlock = (IOLock *)emp->em_hash_lock;
	struct ext4_node_bucket *bucket = &emp->em_node_hash[EXT4_NODE_HASH(g->ino)];
	struct ext4node *ep = g->ep;
	struct vnode_fsparam vfsp;
	enum vtype vtype;
	int error;

	EXT4_ASSERT_FS_UNLOCKED(emp);
	if (g->vp != NULLVP) {
		// also ENOENT if it is another file's vnode by now
		if (vnode_getwithvid(g->vp, g->vid) != 0)
			return EAGAIN;
		*vpp = g->vp;
		return 0;
	}
	if (ep == NULL) {
		IOLockLock(hlock);
again:
		LIST_FOREACH(ep, bucket, e_hash) {
			if (ep->e_ino == g->ino && ep->e_alloc_wip) {
				IOLockSleep(hlock, &ep->e_vp, THREAD_UNINT);
				goto again;
			}
		}
		IOLockUnlock(hlock);
		return EAGAIN;
	}

	vtype = ep->e_vtype;
	memset(&vfsp, 0, sizeof(vfsp));
	vfsp.vnfs_mp        = emp->em_mp;
	vfsp.vnfs_vtype     = vtype;
	vfsp.vnfs_str       = "ext4";
	vfsp.vnfs_dvp       = dvp;
	vfsp.vnfs_fsnode    = ep;
	vfsp.vnfs_vops      = vtype == VFIFO ? ext4_fifoop_p :
	    (vtype == VCHR || vtype == VBLK) ? ext4_specop_p : ext4_vnodeop_p;
	vfsp.vnfs_markroot  = (g->ino == EXT4_ROOT_INO);
	vfsp.vnfs_marksystem = 0;
	vfsp.vnfs_rdev      = (vtype == VCHR || vtype == VBLK) ? ext4_inode_rdev(&ep->e_raw) : 0;
	vfsp.vnfs_filesize  = ep->e_size;
	vfsp.vnfs_cnp       = cnp;
	vfsp.vnfs_flags     = VNFS_ADDFSREF;
	if (cnp == NULL || !(cnp->cn_flags & MAKEENTRY))
		vfsp.vnfs_flags |= VNFS_NOCACHE;

	// straight into e_vp: the name cache can hand the vnode out before vnode_create returns
	error = vnode_create(VNCREATE_FLAVOR, VCREATESIZE, &vfsp, &ep->e_vp);
	if (error == 0) {
		*vpp = ep->e_vp;
		vnode_settag(*vpp, VT_OTHER);
	}

	IOLockLock(hlock);
	ep->e_alloc_wip = 0;
	if (error && !ep->e_unhashed) {
		LIST_REMOVE(ep, e_hash);
		ep->e_unhashed = 1;
	}
	IOLockWakeup(hlock, &ep->e_vp, false);   /* wake all waiters */
	IOLockUnlock(hlock);
	if (error) {
		IOLockFree((IOLock *)ep->e_lock);
		IORWLockFree((IORWLock *)ep->e_tlock);
		_FREE(ep, M_TEMP);
	}
	return error;
}

/*
 * How often a lookup starts over because the file changed under it. Every round
 * waits for another thread that finished replacing or reclaiming the file, so
 * this is no polling, and the count only ends a lookup that always loses.
 */
#define EXT4_VGET_ROUNDS 1000

// drops a vnode that ext4_vget_finish found if its inode was freed while we waited
static int
ext4_vget_stale(struct ext4mount *emp, vnode_t *vpp)
{
	int freed;

	ext4_fs_lock(emp);
	freed = VTOE(*vpp)->e_freed;
	ext4_fs_unlock_nocommit(emp);
	if (freed) {
		vnode_put(*vpp);
		*vpp = NULLVP;
	}
	return freed;
}

// the vnode of an inode by number, call without em_fs_lock
int
ext4_vget(struct ext4mount *emp, ino_t ino, vnode_t dvp, vnode_t *vpp,
    struct componentname *cnp)
{
	struct ext4_vget g;
	int error, round;

	for (round = 0; round < EXT4_VGET_ROUNDS; round++) {
		ext4_fs_lock(emp);
		error = ext4_vget_begin(emp, ino, &g);
		ext4_fs_unlock_nocommit(emp);
		if (error)
			return error;
		error = ext4_vget_finish(emp, &g, dvp, vpp, cnp);
		if (error == 0 && ext4_vget_stale(emp, vpp))
			return ENOENT;
		if (error != EAGAIN)
			return error;
	}
	E4LOG("no vnode for inode %llu after %d rounds", (unsigned long long)ino, round);
	return EBUSY;
}

// the vnode of a file just made, whose placeholder was added in the same hold of em_fs_lock
static int
ext4_vget_new(struct ext4mount *emp, struct ext4_vget *g, vnode_t dvp,
    vnode_t *vpp, struct componentname *cnp)
{
	int error = ext4_vget_finish(emp, g, dvp, vpp, cnp);

	return error == EAGAIN ? ext4_vget(emp, g->ino, dvp, vpp, cnp) : error;
}

/*
 * Iterate directory `dvp` looking for `name`/`namelen`.  On match returns the
 * child inode number in *ino_out.
 */
static int
ext4_dir_lookup(struct ext4node *dep, const char *name, size_t namelen,
    ino_t *ino_out)
{
	struct ext4mount *emp = dep->e_mount;
	uint64_t off, dsize = dep->e_size;
	uint32_t bs = emp->em_blocksize;
	char *blk;
	int error = ENOENT;

	blk = (char *)_MALLOC(bs, M_TEMP, M_WAITOK);
	if (blk == NULL)
		return ENOMEM;

	for (off = 0; off < dsize; off += bs) {
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p;

		if (ext4_bmap(emp, dep->e_ino, &dep->e_raw, (uint32_t)(off / bs), &pblk))
			continue;
		if (pblk == 0)
			continue;
		if (ext4_blkread(emp, pblk, &bp))
			continue;
		memcpy(blk, (char *)buf_dataptr(bp), bs);
		buf_brelse(bp);

		for (p = 0; p < bs; ) {
			struct ext4_dir_entry_2 *de =
			    (struct ext4_dir_entry_2 *)(blk + p);
			uint16_t reclen = le16(de->rec_len);

			if (reclen < 8 || p + reclen > bs)
				break;
			if (de->inode != 0 && de->name_len == namelen &&
			    memcmp(de->name, name, namelen) == 0) {
				*ino_out = le32(de->inode);
				error = 0;
				goto out;
			}
			p += reclen;
		}
	}
out:
	_FREE(blk, M_TEMP);
	return error;
}

// what the name means now, call under em_fs_lock
static int
ext4_lookup_name(struct ext4node *dep, struct componentname *cnp, ino_t *ino)
{
	int error = dep->e_freed ? ENOENT : ext4_dir_lookup(dep, cnp->cn_nameptr, cnp->cn_namelen, ino);

	if (error == ENOENT && (cnp->cn_flags & ISLASTCN) &&
	    (cnp->cn_nameiop == CREATE || cnp->cn_nameiop == RENAME))
		return EJUSTRETURN;
	return error;
}

// BSD file flags: the three Linux ext4 has bits for live in i_flags, the rest in trusted.bsdflags
#define EXT4_IMMUTABLE_FL 0x00000010u
#define EXT4_APPEND_FL    0x00000020u
#define EXT4_NODUMP_FL    0x00000040u
#define EXT4_NATIVE_BSD_FLAGS (SF_IMMUTABLE | SF_APPEND | UF_NODUMP)

static uint32_t
ext4_bsd_flags(const struct ext4node *ep)
{
	uint32_t f = le32(ep->e_raw.i_flags), out = ep->e_xflags;

	if (f & EXT4_IMMUTABLE_FL)
		out |= SF_IMMUTABLE;
	if (f & EXT4_APPEND_FL)
		out |= SF_APPEND;
	if (f & EXT4_NODUMP_FL)
		out |= UF_NODUMP;
	return out;
}

// updates the inode bits in e_raw (the caller writes the inode) and the attribute right away
static int
ext4_set_bsd_flags(struct ext4node *ep, uint32_t flags)
{
	uint32_t f = le32(ep->e_raw.i_flags) & ~(EXT4_IMMUTABLE_FL | EXT4_APPEND_FL | EXT4_NODUMP_FL);
	uint32_t extra = flags & ~EXT4_NATIVE_BSD_FLAGS;

	// ext4 keeps no decmpfs data, so a file can't become HFS-compressed here. Saying no is how
	// libarchive and ditto learn the volume has no compression and write the data plainly,
	// taking the flag would leave a file whose contents they put in a resource fork
	if ((flags & UF_COMPRESSED) && !(ext4_bsd_flags(ep) & UF_COMPRESSED))
		return ENOTSUP;

	if (flags & SF_IMMUTABLE)
		f |= EXT4_IMMUTABLE_FL;
	if (flags & SF_APPEND)
		f |= EXT4_APPEND_FL;
	if (flags & UF_NODUMP)
		f |= EXT4_NODUMP_FL;
	if (extra != ep->e_xflags) {
		uint32_t v = le32(extra);
		int error = ext4_xattr_set(ep, EXT4_XATTR_INDEX_TRUSTED, "bsdflags", extra ? &v : NULL,
		    sizeof(v), 0);
		if (error && error != ENOATTR)
			return error;
		ep->e_xflags = extra;
	}
	ep->e_raw.i_flags = le32(f);
	return 0;
}

static int
ext4_vnop_getattr_impl(struct vnop_getattr_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct vnode_attr *vap = ap->a_vap;
	struct ext4_inode *ri = &ep->e_raw;
	struct ext4mount *emp = ep->e_mount;
	uint64_t size;

	IOLockLock((IOLock *)ep->e_lock);
	size = ep->e_size;
	IOLockUnlock((IOLock *)ep->e_lock);
	VATTR_RETURN(vap, va_rdev, (ep->e_vtype == VCHR || ep->e_vtype == VBLK) ? ext4_inode_rdev(ri) : 0);
	VATTR_RETURN(vap, va_nlink, le16(ri->i_links_count));
	VATTR_RETURN(vap, va_data_size, size);
	VATTR_RETURN(vap, va_total_size, size);
	VATTR_RETURN(vap, va_total_alloc, (uint64_t)le32(ri->i_blocks_lo) * 512);
	VATTR_RETURN(vap, va_iosize, emp->em_blocksize);
	VATTR_RETURN(vap, va_uid, le16(ri->i_uid));
	VATTR_RETURN(vap, va_gid, le16(ri->i_gid));
	VATTR_RETURN(vap, va_mode, le16(ri->i_mode) & 07777);
	VATTR_RETURN(vap, va_fileid, (uint64_t)ep->e_ino);
	VATTR_RETURN(vap, va_type, ep->e_vtype);
	VATTR_RETURN(vap, va_flags, ext4_bsd_flags(ep));
	VATTR_RETURN(vap, va_gen, le32(ri->i_generation));

	if (VATTR_IS_ACTIVE(vap, va_access_time)) {
		vap->va_access_time.tv_sec  = le32(ri->i_atime);
		vap->va_access_time.tv_nsec = 0;
		VATTR_SET_SUPPORTED(vap, va_access_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_modify_time)) {
		vap->va_modify_time.tv_sec  = le32(ri->i_mtime);
		vap->va_modify_time.tv_nsec = 0;
		VATTR_SET_SUPPORTED(vap, va_modify_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_change_time)) {
		vap->va_change_time.tv_sec  = le32(ri->i_ctime);
		vap->va_change_time.tv_nsec = 0;
		VATTR_SET_SUPPORTED(vap, va_change_time);
	}
	return 0;
}

// file size as readers see it, taken under the node lock
static uint64_t
ext4_size_snapshot(struct ext4node *ep)
{
	uint64_t size;

	IOLockLock((IOLock *)ep->e_lock);
	size = ep->e_size;
	IOLockUnlock((IOLock *)ep->e_lock);
	return size;
}

// size pageout may write up to: a write that is still extending the file counts
static uint64_t
ext4_pageout_limit(struct ext4node *ep)
{
	uint64_t size;

	IOLockLock((IOLock *)ep->e_lock);
	size = ep->e_size > ep->e_new_size ? ep->e_size : ep->e_new_size;
	IOLockUnlock((IOLock *)ep->e_lock);
	return size;
}

// drop a regular file's cached pages, dirty ones included, before its blocks are freed
// (call without em_fs_lock: waiting for a busy page can need a pageout, which takes it)
static void
ext4_discard_pages(vnode_t vp)
{
	if (vp != NULL && vnode_isreg(vp) && ubc_pages_resident(vp))
		(void)ubc_msync(vp, 0, ubc_getsize(vp), NULL, UBC_INVALIDATE);
}

#define EXT4_BOUNCE_SIZE	(64 * 1024)

/*
 * A write holds its target pages while it copies into them, a read the pages it copies out of. When the user
 * buffer is a mapping of the same page, the copy faults on it and waits for its own thread. Only a mapped file
 * can meet itself like this, so its data goes through a kernel buffer and no page is held during the user copy.
 */
static int
ext4_mapped_io(vnode_t vp, struct uio *uio, off_t old_eof, off_t new_eof, int ioflag, int write)
{
	char *buf = (char *)_MALLOC(EXT4_BOUNCE_SIZE, M_TEMP, M_WAITOK);
	int error = 0;

	if (buf == NULL)
		return ENOMEM;
	while (error == 0 && uio_resid(uio) > 0) {
		off_t off = uio_offset(uio);
		user_ssize_t resid = uio_resid(uio);
		int n = EXT4_BOUNCE_SIZE - (int)(off & PAGE_MASK);
		uio_t k = uio_create(1, off, UIO_SYSSPACE, write ? UIO_WRITE : UIO_READ);

		if (k == NULL) {
			error = ENOMEM;
			break;
		}
		if (resid < n)
			n = (int)resid;
		uio_addiov(k, CAST_USER_ADDR_T(buf), (user_size_t)n);
		if (write) {
			error = uiomove(buf, n, uio);
			if (error == 0)
				error = cluster_write_ext(vp, k, old_eof, new_eof, trunc_page_64(off), 0, ioflag,
				    ext4_data_written, VTOE(vp));
			if (error) {
				// count what reached the file, not what was copied in
				uio_setoffset(uio, uio_offset(k));
				uio_setresid(uio, resid - (n - uio_resid(k)));
			} else if (off + n > old_eof) {
				old_eof = off + n;
			}
		} else {
			error = cluster_read_ext(vp, k, old_eof, ioflag, ext4_data_written, VTOE(vp));
			n -= (int)uio_resid(k);
			if (error == 0 && n > 0)
				error = uiomove(buf, n, uio);
		}
		uio_free(k);
		if (n == 0)
			break;
	}
	_FREE(buf, M_TEMP);
	return error;
}

// the VFS calls these for the first mapping and after the last one, one at a time for each file
static int
ext4_vnop_mmap(struct vnop_mmap_args *ap)
{
	__atomic_store_n(&VTOE(ap->a_vp)->e_mapped, 1, __ATOMIC_RELEASE);
	return 0;
}

static int
ext4_vnop_mnomap(struct vnop_mnomap_args *ap)
{
	__atomic_store_n(&VTOE(ap->a_vp)->e_mapped, 0, __ATOMIC_RELEASE);
	return 0;
}

static int
ext4_vnop_read_impl(struct vnop_read_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct ext4node *ep = VTOE(vp);

	if (vnode_isdir(vp))
		return EISDIR;
	if (!vnode_isreg(vp))
		return EINVAL;
	if (uio_offset(uio) < 0)
		return EINVAL;
	if (uio_resid(uio) == 0)
		return 0;
	// file data lives in the UBC, the one cache mmap and read(2) share
	if (__atomic_load_n(&ep->e_mapped, __ATOMIC_ACQUIRE) && uio_isuserspace(uio))
		return ext4_mapped_io(vp, uio, (off_t)ext4_size_snapshot(ep), 0, ap->a_ioflag, 0);
	// a direct read first pushes the file's delayed writes, with the callback given here
	return cluster_read_ext(vp, uio, (off_t)ext4_size_snapshot(ep), ap->a_ioflag, ext4_data_written, ep);
}

static uint16_t
ext4_dir_rec_len(uint8_t namelen)
{
	return (uint16_t)((8 + namelen + 3) & ~3);
}

static uint32_t
ext4_dir_data_limit(struct ext4mount *emp, const void *block)
{
	if (ext4_dir_block_has_tail(emp, block))
		return emp->em_blocksize - EXT4_DIR_ENTRY_TAIL_SIZE;
	return emp->em_blocksize;
}

static uint8_t
ext4_vtype_to_ft(enum vtype type)
{
	switch (type) {
	case VREG: return EXT4_FT_REG_FILE;
	case VDIR: return EXT4_FT_DIR;
	case VLNK: return EXT4_FT_SYMLINK;
	case VCHR: return EXT4_FT_CHRDEV;
	case VBLK: return EXT4_FT_BLKDEV;
	case VFIFO: return EXT4_FT_FIFO;
	case VSOCK: return EXT4_FT_SOCK;
	default: return EXT4_FT_UNKNOWN;
	}
}

/*
 * The index blocks of a directory that stops being indexed. An HTREE root is
 * ".", ".." and the index in the rest of the block; an interior node is one empty entry over
 * the whole block. Neither has the checksum tail of an ordinary directory block (the index
 * carries its own), so with metadata_csum a directory left like that is "corrupted" for
 * e2fsck and unreadable for Linux (no space for the leaf checksum). The last entry of every
 * such block gives up 12 bytes for the tail, the old index bytes are cleared, the block is
 * checksummed as the plain directory block it now is. The caller holds em_fs_lock.
 */
static void
ext4_dir_unindex_blocks(struct ext4node *dep)
{
	struct ext4mount *emp = dep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t off;

	if (!emp->em_has_metadata_csum)
		return;
	for (off = 0; off < dep->e_size; off += bs) {
		struct ext4_dir_entry_2 *de = NULL;
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p = 0, keep;
		uint16_t reclen = 0;
		char *data;

		if (ext4_bmap(emp, dep->e_ino, &dep->e_raw, (uint32_t)(off / bs), &pblk) != 0 || pblk == 0)
			continue;
		if (ext4_blkread(emp, pblk, &bp) != 0)
			continue;
		data = (char *)buf_dataptr(bp);
		if (ext4_dir_block_has_tail(emp, data)) {
			buf_brelse(bp);
			continue;
		}
		// the last entry of the chain: the one that ends with the block
		while (p < bs) {
			de = (struct ext4_dir_entry_2 *)(data + p);
			reclen = le16(de->rec_len);
			if (reclen < 8 || (reclen & 3) != 0 || p + reclen > bs) {
				de = NULL;
				break;
			}
			if (p + reclen == bs)
				break;
			p += reclen;
		}
		keep = de == NULL ? 0 : de->inode == 0 ? 12 : ext4_dir_rec_len(de->name_len);
		if (de == NULL || p + reclen != bs || reclen < keep + EXT4_DIR_ENTRY_TAIL_SIZE) {
			E4LOG("unindex: directory %llu block %llu has no room for a checksum tail, left as it is",
			    (unsigned long long)dep->e_ino, (unsigned long long)(off / bs));
			buf_brelse(bp);
			continue;
		}
		if (de->inode == 0)
			de->name_len = 0;
		memset((char *)de + (de->inode == 0 ? 8 : keep), 0, reclen - (de->inode == 0 ? 8 : keep));
		de->rec_len = le16((uint16_t)(reclen - EXT4_DIR_ENTRY_TAIL_SIZE));
		ext4_dir_block_init_tail(emp, data);
		ext4_dir_block_csum_set(emp, dep->e_ino, &dep->e_raw, data);
		(void)ext4_meta_bwrite(emp, bp);
	}
}

/*
 * Give up a directory's HTREE index before changing its contents.
 */
static void
ext4_dir_drop_htree(struct ext4node *dep)
{
	uint32_t flags = le32(dep->e_raw.i_flags);

	if ((flags & EXT4_INDEX_FL) == 0)
		return;
	// the blocks first: with the journal both land in the caller's transaction, without it a crash in between
	// leaves the flag over plain blocks, which Linux searches linearly and e2fsck clears. The other order leaves
	// a plain directory whose index blocks have no checksum tail, which Linux will not read
	ext4_dir_unindex_blocks(dep);
	dep->e_raw.i_flags = le32(flags & ~EXT4_INDEX_FL);
	(void)ext4_write_inode(dep->e_mount, dep->e_ino, &dep->e_raw);
}

static int
ext4_dir_add(struct ext4node *dep, const char *name, size_t namelen,
    ino_t ino, enum vtype type)
{
	struct ext4mount *emp = dep->e_mount;
	uint32_t bs = emp->em_blocksize;

	ext4_dir_drop_htree(dep);
	uint16_t need;
	uint64_t off;

	if (namelen == 0 || namelen > 255)
		return ENAMETOOLONG;
	need = ext4_dir_rec_len((uint8_t)namelen);

	for (off = 0; off < dep->e_size; off += bs) {
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p;
		int error;

		error = ext4_bmap(emp, dep->e_ino, &dep->e_raw, (uint32_t)(off / bs), &pblk);
		if (error)
			return error;
		if (pblk == 0)
			continue;
		error = ext4_blkread(emp, pblk, &bp);
		if (error)
			return error;

		for (p = 0; p < ext4_dir_data_limit(emp,
		    (const void *)buf_dataptr(bp)); ) {
			struct ext4_dir_entry_2 *de =
			    (struct ext4_dir_entry_2 *)((char *)buf_dataptr(bp) + p);
			uint16_t reclen = le16(de->rec_len);
			uint16_t used;

			if (reclen < 8 ||
			    p + reclen > ext4_dir_data_limit(emp,
			    (const void *)buf_dataptr(bp)))
				break;
			used = de->inode == 0 ? 8 : ext4_dir_rec_len(de->name_len);
			if (de->inode == 0 && reclen >= need) {
				used = 0;
			}
			if (reclen >= used + need) {
				struct ext4_dir_entry_2 *nde;
				uint16_t new_reclen = (uint16_t)(reclen - used);

				if (used != 0)
					de->rec_len = le16(used);
				nde = (struct ext4_dir_entry_2 *)((char *)de + used);
				nde->inode = le32((uint32_t)ino);
				nde->rec_len = le16(new_reclen);
				nde->name_len = (uint8_t)namelen;
				nde->file_type = ext4_vtype_to_ft(type);
				memcpy(nde->name, name, namelen);
				if (ext4_dir_block_check(emp,
				    (const void *)buf_dataptr(bp),
				    "dir_add", dep->e_ino)) {
					buf_brelse(bp);
					return EIO;
				}
				ext4_dir_block_csum_set(emp, dep->e_ino,
				    &dep->e_raw, (void *)buf_dataptr(bp));
				emp->em_stats.dir_adds++;
				return ext4_meta_bwrite(emp, bp);
			}
			p += reclen;
		}
		buf_brelse(bp);
	}

	{
		uint64_t pblk = 0;
		buf_t bp = NULL;
		struct ext4_dir_entry_2 *de;
		struct timeval tv;
		int error;

		error = ext4_ensure_block(dep, (uint32_t)(dep->e_size / bs), &pblk);
		if (error)
			return error;
		error = ext4_blkget(emp, pblk, &bp);
		if (error)
			return error;
		memset((void *)buf_dataptr(bp), 0, bs);
		de = (struct ext4_dir_entry_2 *)buf_dataptr(bp);
		de->inode = le32((uint32_t)ino);
		de->rec_len = le16((uint16_t)(emp->em_has_metadata_csum ?
		    bs - EXT4_DIR_ENTRY_TAIL_SIZE : bs));
		de->name_len = (uint8_t)namelen;
		de->file_type = ext4_vtype_to_ft(type);
		memcpy(de->name, name, namelen);
		ext4_dir_block_init_tail(emp, (void *)buf_dataptr(bp));
		ext4_dir_block_csum_set(emp, dep->e_ino, &dep->e_raw,
		    (void *)buf_dataptr(bp));
		emp->em_stats.dir_adds++;
		error = ext4_meta_bwrite(emp, bp);
		if (error)
			return error;

		dep->e_size += bs;
		dep->e_raw.i_size_lo = le32((uint32_t)dep->e_size);
		dep->e_raw.i_size_high = le32((uint32_t)(dep->e_size >> 32));
		microtime(&tv);
		dep->e_raw.i_ctime = le32((uint32_t)tv.tv_sec);
		dep->e_raw.i_mtime = le32((uint32_t)tv.tv_sec);
		ubc_setsize(dep->e_vp, dep->e_size);
		return ext4_write_inode(emp, dep->e_ino, &dep->e_raw);
	}
}

static int
ext4_dir_remove(struct ext4node *dep, const char *name, size_t namelen,
    ino_t *ino_out, uint8_t *ft_out)
{
	struct ext4mount *emp = dep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t off;

	dep->e_dir_seq++;
	ext4_dir_drop_htree(dep);

	for (off = 0; off < dep->e_size; off += bs) {
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p;
		int error;

		error = ext4_bmap(emp, dep->e_ino, &dep->e_raw, (uint32_t)(off / bs), &pblk);
		if (error)
			return error;
		if (pblk == 0)
			continue;
		error = ext4_blkread(emp, pblk, &bp);
		if (error)
			return error;

		for (p = 0; p < ext4_dir_data_limit(emp,
		    (const void *)buf_dataptr(bp)); ) {
			struct ext4_dir_entry_2 *de =
			    (struct ext4_dir_entry_2 *)((char *)buf_dataptr(bp) + p);
			uint16_t reclen = le16(de->rec_len);

			if (reclen < 8 ||
			    p + reclen > ext4_dir_data_limit(emp,
			    (const void *)buf_dataptr(bp)))
				break;
			if (de->inode != 0 && de->name_len == namelen &&
			    memcmp(de->name, name, namelen) == 0) {
				if (ino_out)
					*ino_out = le32(de->inode);
				if (ft_out)
					*ft_out = de->file_type;
				de->inode = 0;
				if (ext4_dir_block_check(emp,
				    (const void *)buf_dataptr(bp),
				    "dir_remove", dep->e_ino)) {
					buf_brelse(bp);
					return EIO;
				}
				ext4_dir_block_csum_set(emp, dep->e_ino,
				    &dep->e_raw, (void *)buf_dataptr(bp));
				emp->em_stats.dir_removes++;
				return ext4_meta_bwrite(emp, bp);
			}
			p += reclen;
		}
		buf_brelse(bp);
	}
	return ENOENT;
}

static int
ext4_dir_replace(struct ext4node *dep, const char *name, size_t namelen,
    ino_t ino, enum vtype type, ino_t *old_ino, uint8_t *old_ft)
{
	struct ext4mount *emp = dep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t off;

	dep->e_dir_seq++;
	ext4_dir_drop_htree(dep);

	for (off = 0; off < dep->e_size; off += bs) {
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p;
		int error;

		error = ext4_bmap(emp, dep->e_ino, &dep->e_raw, (uint32_t)(off / bs), &pblk);
		if (error)
			return error;
		if (pblk == 0)
			continue;
		error = ext4_blkread(emp, pblk, &bp);
		if (error)
			return error;

		for (p = 0; p < ext4_dir_data_limit(emp,
		    (const void *)buf_dataptr(bp)); ) {
			struct ext4_dir_entry_2 *de =
			    (struct ext4_dir_entry_2 *)((char *)buf_dataptr(bp) + p);
			uint16_t reclen = le16(de->rec_len);

			if (reclen < 8 ||
			    p + reclen > ext4_dir_data_limit(emp,
			    (const void *)buf_dataptr(bp)))
				break;
			if (de->inode != 0 && de->name_len == namelen &&
			    memcmp(de->name, name, namelen) == 0) {
				if (old_ino)
					*old_ino = le32(de->inode);
				if (old_ft)
					*old_ft = de->file_type;
				de->inode = le32((uint32_t)ino);
				de->file_type = ext4_vtype_to_ft(type);
				if (ext4_dir_block_check(emp,
				    (const void *)buf_dataptr(bp),
				    "dir_replace", dep->e_ino)) {
					buf_brelse(bp);
					return EIO;
				}
				ext4_dir_block_csum_set(emp, dep->e_ino,
				    &dep->e_raw, (void *)buf_dataptr(bp));
				return ext4_meta_bwrite(emp, bp);
			}
			p += reclen;
		}
		buf_brelse(bp);
	}
	return ENOENT;
}

static int
ext4_dir_update_dotdot(struct ext4node *dep, ino_t parent)
{
	struct ext4mount *emp = dep->e_mount;
	uint64_t pblk = 0;
	buf_t bp = NULL;
	struct ext4_dir_entry_2 *de;
	uint32_t p;
	int error;

	dep->e_dir_seq++;
	error = ext4_bmap(emp, dep->e_ino, &dep->e_raw, 0, &pblk);
	if (error)
		return error;
	if (pblk == 0)
		return EIO;
	error = ext4_blkread(emp, pblk, &bp);
	if (error)
		return error;
	for (p = 0; p < ext4_dir_data_limit(emp,
	    (const void *)buf_dataptr(bp)); ) {
		uint16_t reclen;
		de = (struct ext4_dir_entry_2 *)((char *)buf_dataptr(bp) + p);
		reclen = le16(de->rec_len);
		if (reclen < 8 ||
		    p + reclen > ext4_dir_data_limit(emp,
		    (const void *)buf_dataptr(bp)))
			break;
		if (de->inode != 0 && de->name_len == 2 &&
		    de->name[0] == '.' && de->name[1] == '.') {
			de->inode = le32((uint32_t)parent);
			ext4_dir_block_csum_set(emp, dep->e_ino, &dep->e_raw,
			    (void *)buf_dataptr(bp));
			return ext4_meta_bwrite(emp, bp);
		}
		p += reclen;
	}
	buf_brelse(bp);
	return EIO;
}

static int
ext4_dir_is_empty(struct ext4node *dep)
{
	struct ext4mount *emp = dep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t off;

	for (off = 0; off < dep->e_size; off += bs) {
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p;
		int error;

		error = ext4_bmap(emp, dep->e_ino, &dep->e_raw, (uint32_t)(off / bs), &pblk);
		if (error)
			return error;
		if (pblk == 0)
			continue;
		error = ext4_blkread(emp, pblk, &bp);
		if (error)
			return error;
		for (p = 0; p < bs; ) {
			struct ext4_dir_entry_2 *de =
			    (struct ext4_dir_entry_2 *)((char *)buf_dataptr(bp) + p);
			uint16_t reclen = le16(de->rec_len);

			if (reclen < 8 || p + reclen > bs)
				break;
			if (de->inode != 0 &&
			    !(de->name_len == 1 && de->name[0] == '.') &&
			    !(de->name_len == 2 && de->name[0] == '.' && de->name[1] == '.')) {
				buf_brelse(bp);
				return ENOTEMPTY;
			}
			p += reclen;
		}
		buf_brelse(bp);
	}
	return 0;
}

static void
ext4_touch_inode(struct ext4_inode *ri)
{
	struct timeval tv;
	microtime(&tv);
	ri->i_ctime = le32((uint32_t)tv.tv_sec);
	ri->i_mtime = le32((uint32_t)tv.tv_sec);
}

/*
 * A change to an inode's metadata updates ctime alone. mtime belongs to
 * changes of the file's data, and to whatever utimes(2) explicitly asks for.
 *
 * Keeping these apart matters more here than it looks: mmap(2) issues a
 * setattr carrying only va_access_time on every mapping, so bumping mtime
 * for any setattr made every mapped file appear freshly modified.
 */
static void
ext4_touch_ctime(struct ext4_inode *ri)
{
	struct timeval tv;
	microtime(&tv);
	ri->i_ctime = le32((uint32_t)tv.tv_sec);
}

// the cached node for ino, so an orphan list edit also reaches the copy an open vnode writes back
static struct ext4node *
ext4_cached_node(struct ext4mount *emp, ino_t ino)
{
	struct ext4_node_bucket *bucket = &emp->em_node_hash[EXT4_NODE_HASH(ino)];
	IOLock *hlock = (IOLock *)emp->em_hash_lock;
	struct ext4node *ep, *found = NULL;

	IOLockLock(hlock);
	LIST_FOREACH(ep, bucket, e_hash) {
		if (ep->e_ino == ino && !ep->e_unhashed) {
			found = ep;
			break;
		}
	}
	IOLockUnlock(hlock);
	return found;
}

// puts an inode with no names left but still open on the superblock's on-disk orphan list,
// s_last_orphan is the head and each orphan's i_dtime holds the next one
static int
ext4_orphan_add(struct ext4mount *emp, ino_t ino, struct ext4_inode *raw)
{
	int error;

	raw->i_dtime = emp->em_sb.s_last_orphan;
	error = ext4_write_inode(emp, ino, raw);
	if (error)
		return error;
	emp->em_sb.s_last_orphan = le32((uint32_t)ino);
	return ext4_write_super(emp);
}

// takes ino off the orphan list before it is freed, next is the ino it pointed at
static int
ext4_orphan_del(struct ext4mount *emp, ino_t ino, uint32_t next)
{
	uint32_t cur = le32(emp->em_sb.s_last_orphan);
	uint64_t steps = 0;

	if (cur == ino) {
		emp->em_sb.s_last_orphan = le32(next);
		return ext4_write_super(emp);
	}
	while (cur != 0 && steps++ < emp->em_inodes_count) {
		struct ext4node *pep = ext4_cached_node(emp, cur);
		struct ext4_inode raw;
		int error;

		if (pep != NULL) {
			if (le32(pep->e_raw.i_dtime) == ino) {
				pep->e_raw.i_dtime = le32(next);
				return ext4_write_inode(emp, cur, &pep->e_raw);
			}
			cur = le32(pep->e_raw.i_dtime);
			continue;
		}
		error = ext4_read_inode(emp, cur, &raw);
		if (error)
			return error;
		if (le32(raw.i_dtime) == ino) {
			raw.i_dtime = le32(next);
			return ext4_write_inode(emp, cur, &raw);
		}
		cur = le32(raw.i_dtime);
	}
	E4LOG("orphan inode %u was not on the orphan list", (unsigned)ino);
	return 0;
}

// frees what a crash or shutdown left on the orphan list, after journal replay at mount:
// inodes with no links are freed, inodes still linked are cut back to i_size
int
ext4_orphan_cleanup(struct ext4mount *emp)
{
	uint32_t ino = le32(emp->em_sb.s_last_orphan);
	uint32_t first_ino = le32(emp->em_sb.s_first_ino);
	uint64_t steps = 0;
	unsigned freed = 0, truncated = 0;
	int error = 0;

	if (ino == 0)
		return 0;
	while (ino != 0 && steps++ < emp->em_inodes_count) {
		struct ext4_inode raw;
		struct ext4node *ep;
		struct timeval tv;
		uint32_t next;

		if (ino < first_ino || ino > emp->em_inodes_count) {
			E4LOG("orphan list holds bad inode %u, stopping", ino);
			break;
		}
		error = ext4_read_inode(emp, ino, &raw);
		if (error)
			break;
		next = le32(raw.i_dtime);
		microtime(&tv);
		if (le16(raw.i_links_count) == 0) {
			enum vtype vtype = ext4_mode_to_vtype(le16(raw.i_mode));

			error = ext4_xattr_release_block(emp, &raw);
			if (!error)
				error = ext4_inode_free_extents(emp, &raw);
			if (error)
				break;
			raw.i_dtime = le32((uint32_t)tv.tv_sec);
			error = ext4_write_inode(emp, ino, &raw);
			if (!error)
				error = ext4_free_inode(emp, ino, vtype);
			if (error)
				break;
			freed++;
		} else {
			uint64_t size = le32(raw.i_size_lo) | ((uint64_t)le32(raw.i_size_high) << 32);

			error = ext4_inode_truncate_extents(emp, ino, &raw,
			    (size + emp->em_blocksize - 1) / emp->em_blocksize);
			if (error)
				break;
			raw.i_dtime = 0;
			error = ext4_write_inode(emp, ino, &raw);
			if (error)
				break;
			truncated++;
		}
		// nothing should be cached this early, drop a stale node if something was
		ep = ext4_cached_node(emp, ino);
		if (ep != NULL)
			ep->e_raw = raw;
		ino = next;
	}
	if (error)
		E4LOG("orphan cleanup stopped at inode %u: %d", ino, error);
	emp->em_sb.s_last_orphan = le32(error ? ino : 0);
	E4LOG("orphan cleanup: freed %u inodes, truncated %u", freed, truncated);
	{
		int werr = ext4_write_super(emp);
		return error ? error : werr;
	}
}

/*
 * Actually tear down an unlinked inode: free its extents/blocks and its
 * inode-bitmap entry, and unhash the in-memory node so a subsequent
 * ext4_alloc_inode() reusing this number can't hand back this stale,
 * zeroed-i_block ext4node via ext4_vget()'s hash-hit fast path.
 */
static int
ext4_finish_free_inode(struct ext4node *ep)
{
	int error;

	ext4_data_forget(ep, 0);
	error = ext4_xattr_release_block(ep->e_mount, &ep->e_raw);
	if (!error)
		error = ext4_inode_free_extents(ep->e_mount, &ep->e_raw);
	if (error)
		return error;
	ep->e_raw.i_links_count = 0;
	ep->e_raw.i_dtime = ep->e_raw.i_ctime;
	error = ext4_write_inode(ep->e_mount, ep->e_ino, &ep->e_raw);
	if (error)
		return error;
	error = ext4_free_inode(ep->e_mount, ep->e_ino, ep->e_vtype);
	if (error)
		return error;
	// dirty pages of a deleted file can still be pushed out after this, they must land nowhere
	IOLockLock((IOLock *)ep->e_lock);
	ep->e_freed = 1;
	ep->e_size = 0;
	IOLockUnlock((IOLock *)ep->e_lock);
	if (ep->e_vp) {
		IOLock *hlock = (IOLock *)ep->e_mount->em_hash_lock;
		IOLockLock(hlock);
		if (!ep->e_unhashed) {
			LIST_REMOVE(ep, e_hash);
			ep->e_unhashed = 1;
		}
		IOLockUnlock(hlock);
	}
	return 0;
}

/*
 * i_extra_isize for a newly created inode.
 */
static uint16_t
ext4_new_extra_isize(const struct ext4mount *emp)
{
	if (emp->em_inode_size <= EXT4_GOOD_OLD_INODE_SIZE)
		return 0;
	if (emp->em_inode_size - EXT4_GOOD_OLD_INODE_SIZE < 32)
		return (uint16_t)(emp->em_inode_size - EXT4_GOOD_OLD_INODE_SIZE);
	return 32;
}

/*
 * Link count remaining after unlinking one name for this inode.
 */
static uint16_t
ext4_links_after_unlink(uint16_t links, enum vtype vtype)
{
	if (vtype == VDIR)
		return 0;
	return links > 0 ? (uint16_t)(links - 1) : 0;
}

static int
ext4_drop_inode(struct ext4node *ep)
{
	int error;

	// freed once already, the inode may be another file's by now
	if (ep->e_freed || ep->e_pending_free)
		return 0;
	uint16_t links = ext4_links_after_unlink(le16(ep->e_raw.i_links_count),
	    ep->e_vtype);

	ep->e_raw.i_links_count = le16(links);
	if (links > 0) {
		ext4_touch_ctime(&ep->e_raw);
		return ext4_write_inode(ep->e_mount, ep->e_ino, &ep->e_raw);
	}

	/*
	 * POSIX "delete while open": if something still has this vnode
	 * open (e.g. Xorg holds a Popen fd across a child crash and retries
	 * against the same path), we must NOT free extents/blocks/inode-
	 * bitmap now. Doing so zeroed e_raw.i_block's extent header in
	 * place while the still-open reference kept using this exact
	 * ext4node, so every subsequent bmap/write through that fd hit
	 * "bad extent magic 0x0". Instead, just drop the link (as any
	 * unlink must) and defer the actual free to VNOP_RECLAIM/INACTIVE,
	 * once nothing references the vnode anymore.
	 */
	// A program may have looked the file up and not opened it yet, only the kernel knows. So a file is never
	// freed here but when the last user lets go of the vnode (ext4_free_when_unused)
	if (ep->e_vp && (ep->e_vtype != VDIR || vnode_isinuse(ep->e_vp, 0))) {
		// on the orphan list until the last close, so a crash before it frees nothing twice and leaks nothing
		error = ext4_orphan_add(ep->e_mount, ep->e_ino, &ep->e_raw);
		if (error)
			return error;
		ep->e_pending_free = 1;
		return 0;
	}

	error = ext4_finish_free_inode(ep);
	if (error)
		return error;
	if (ep->e_vp)
		vnode_recycle(ep->e_vp);
	return 0;
}

// data: a block of file contents, fresh ones are unwritten extents or the caller zeroes them
static int
ext4_ensure_block_alloc(struct ext4node *ep, uint32_t lblk, uint64_t *pblk_out,
    bool *allocated, int data)
{
	struct ext4mount *emp = ep->e_mount;
	uint64_t pblk = 0;
	int error;

	/* A file truncated to zero has its extent root zeroed by
	 * ext4_inode_free_extents(). Growing via ftruncate re-creates the header,
	 * but growing via a plain write() arrives straight here, and appending
	 * into a zeroed header (eh_max == 0) cannot store the entry - the block
	 * is allocated but never mapped, so the data reads back as zeroes.
	 * Re-create the header instead. A non-zero but wrong magic is real
	 * corruption and must stay loud. */
	{
		struct ext4_extent_header *eh =
		    (struct ext4_extent_header *)ep->e_raw.i_block;
		if ((le32(ep->e_raw.i_flags) & EXT4_EXTENTS_FL) &&
		    le16(eh->eh_magic) != EXT4_EXT_MAGIC) {
			if (le16(eh->eh_magic) == 0 && le16(eh->eh_entries) == 0) {
				ext4_inode_init_extent_header(&ep->e_raw);
			} else {
				E4LOG("ensure_block ino=%llu lblk=%u size=%llu "
				    "BAD magic=0x%x entries=%u",
				    (unsigned long long)ep->e_ino, lblk,
				    (unsigned long long)ep->e_size,
				    le16(eh->eh_magic), le16(eh->eh_entries));
				return EIO;
			}
		}
		ep->e_dbg_last_lblk = lblk;
	}

	if (ep->e_freed)
		return ENOENT;
	error = ext4_bmap(emp, ep->e_ino, &ep->e_raw, lblk, &pblk);
	if (error)
		return error;
	if (pblk != 0) {
		*pblk_out = pblk;
		if (allocated != NULL)
			*allocated = false;
		return 0;
	}

	// allocate next to the neighbouring block so the file stays in long extents
	{
		uint64_t goal = 0, nb = 0;

		if (lblk > 0 && ext4_bmap(emp, ep->e_ino, &ep->e_raw, lblk - 1, &nb) == 0 && nb != 0)
			goal = nb + 1;
		else if (ep->e_last_pblk != 0)
			goal = ep->e_last_pblk + 1;
		error = data ? ext4_alloc_data_block(emp, goal, &pblk) : ext4_alloc_block(emp, goal, &pblk);
	}
	if (error)
		return error;
	ep->e_last_pblk = pblk;
	if (data && emp->em_unwritten) {
		ext4_drop_bufs(emp, pblk, 1);
		ep->e_unwritten = 1;
	}
	error = ext4_inode_add_block(emp, ep->e_ino, &ep->e_raw, lblk, pblk, data && emp->em_unwritten);
	if (error) {
		// never mapped, so it needs no zeroes
		(void)ext4_free_block(emp, pblk);
		return error;
	}
	ep->e_raw.i_blocks_lo = le32(le32(ep->e_raw.i_blocks_lo) +
	    (emp->em_blocksize / 512));
	*pblk_out = pblk;
	if (allocated != NULL)
		*allocated = true;
	return 0;
}

static int
ext4_ensure_block(struct ext4node *ep, uint32_t lblk, uint64_t *pblk_out)
{
	return ext4_ensure_block_alloc(ep, lblk, pblk_out, NULL, 0);
}

// map every hole block of [lblk, lblk+count); the caller holds em_fs_lock.
// *done is how many blocks from lblk on are backed when it returns, also on an error, and *fresh
// is set if some of them hold no data yet
static int
ext4_alloc_range(struct ext4node *ep, uint32_t lblk, uint32_t count, bool *grew, uint32_t *done, bool *fresh)
{
	struct ext4mount *emp = ep->e_mount;
	uint32_t first = lblk;

	*done = 0;

	while (count > 0) {
		uint64_t pblk = 0;
		uint32_t run = 0, i;
		int unwritten = 0;
		int error;

		error = ext4_bmap_run(emp, ep->e_ino, &ep->e_raw, lblk, count, &pblk, &run, &unwritten);
		if (error)
			return error;
		if (run == 0 || run > count)
			run = count;
		if (pblk == 0 || (unwritten && !ext4_data_pending(ep, lblk, &run)))
			*fresh = true;
		if (unwritten && emp->em_unwritten) {
			ep->e_unwritten = 1;
		} else if (unwritten) {
			uint32_t at = lblk, n = run;
			int changed = 0;

			error = ext4_zero_blocks(emp, pblk, run);
			if (error == 0)
				error = ext4_inode_convert(emp, ep->e_ino, &ep->e_raw, &at, &n, &changed);
			if (changed)
				*grew = true;
			if (error)
				return error;
		} else if (pblk == 0) {
			// without unwritten extents fresh blocks are zeroed in contiguous runs, before
			// em_fs_lock drops and so before anything can make them reachable
			uint64_t zstart = 0, np = 0;
			uint32_t zn = 0;

			for (i = 0; i < run; i++) {
				bool alloc = false;

				error = ext4_ensure_block_alloc(ep, lblk + i, &np, &alloc, 1);
				if (error)
					break;
				*grew = true;
				*done = lblk + i + 1 - first;
				if (!alloc || emp->em_unwritten)
					continue;
				if (zn != 0 && np == zstart + zn) {
					zn++;
					continue;
				}
				if (zn != 0 && (error = ext4_zero_blocks(emp, zstart, zn)) != 0)
					break;
				zstart = np;
				zn = 1;
			}
			if (zn != 0) {
				int zerr = ext4_zero_blocks(emp, zstart, zn);

				if (error == 0)
					error = zerr;
			}
			if (error)
				return error;
		}
		lblk += run;
		count -= run;
		*done = lblk - first;
	}
	return 0;
}

static int
ext4_vnop_write_impl(struct vnop_write_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct ext4node *ep = VTOE(vp);
	struct ext4mount *emp = ep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t orig_size, new_eof, end, mapped_end;
	off_t offset, head_off;
	user_ssize_t resid, unwritten_resid = 0;
	int ioflag = ap->a_ioflag, lflag;
	uint32_t lblk, last_lblk;
	bool grew_size = false, fresh = false;
	int error = 0, tries = 0;

	if (vnode_isdir(vp))
		return EISDIR;
	if (!vnode_isreg(vp))
		return EINVAL;
	if (ext4_aborted(emp))
		return EROFS;

	// writers inside the file share the lock. One that moves the end has it alone: two of them
	// would append at the same offset, or take back a size the other one has just grown
	IORWLockRead((IORWLock *)ep->e_tlock);
	orig_size = ext4_size_snapshot(ep);
	if ((ioflag & IO_APPEND) || uio_offset(uio) < 0 ||
	    (uint64_t)uio_offset(uio) + (uint64_t)uio_resid(uio) > orig_size) {
		IORWLockUnlock((IORWLock *)ep->e_tlock);
		IORWLockWrite((IORWLock *)ep->e_tlock);
		orig_size = ext4_size_snapshot(ep);
	}
	if (ioflag & IO_APPEND)
		uio_setoffset(uio, (off_t)orig_size);
	offset = uio_offset(uio);
	resid = uio_resid(uio);
	if (offset < 0) {
		error = EINVAL;
		goto out;
	}
	if (resid == 0)
		goto out;
	end = (uint64_t)offset + (uint64_t)resid;
	if (end > ((uint64_t)1 << 32) * bs) {
		error = EFBIG;
		goto out;
	}

	// back every block of the range first, in small steps so metadata commits as it goes
	lblk = (uint32_t)((uint64_t)offset / bs);
	last_lblk = (uint32_t)((end - 1) / bs);
	mapped_end = (uint64_t)offset;
	while (lblk <= last_lblk) {
		uint32_t n = last_lblk - lblk + 1, done = 0;
		bool grew = false;

		if (n > 64)
			n = 64;
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_alloc_range(ep, lblk, n, &grew, &done, &fresh);
		// preallocated blocks need no space for the data, but maybe for the tree to say it is there
		if (error == 0 && fresh && ext4_space_low(emp)) {
			error = ENOSPC;
			done = 0;
		}
		if (grew) {
			grew_size = true;
			// i_size covers the new blocks in the same txn that maps them, else a commit between
			// here and the size update below leaves blocks past EOF; they read as zeroes until written
			uint64_t rs = le32(ep->e_raw.i_size_lo) | ((uint64_t)le32(ep->e_raw.i_size_high) << 32);
			uint64_t ne = (uint64_t)(lblk + done) * bs;

			if (ne > end)
				ne = end;
			if (ne > rs) {
				ep->e_raw.i_size_lo = le32((uint32_t)ne);
				ep->e_raw.i_size_high = le32((uint32_t)(ne >> 32));
			}
			(void)ext4_write_inode(emp, ep->e_ino, &ep->e_raw);
		}
		if (ext4_fs_unlock_retry(emp, error, &tries)) {
			// go on after what this step did back
			if (done != 0) {
				lblk += done;
				mapped_end = (uint64_t)lblk * bs;
				tries = 0;
			}
			error = 0;
			continue;
		}
		if (error) {
			// the blocks this step did back before the filesystem filled up are written too:
			// counting only whole steps left up to 63 allocated blocks past the end of the
			// file, which e2fsck reports as a wrong i_size
			if (done != 0)
				mapped_end = (uint64_t)(lblk + done) * bs;
			break;
		}
		lblk += n;
		mapped_end = (uint64_t)lblk * bs;
		if (lblk == 0)
			break;
	}
	if (error) {
		// out of space part way: write what is backed, report a short write
		if (mapped_end <= (uint64_t)offset)
			goto out;
		unwritten_resid = (user_ssize_t)(end - mapped_end);
		uio_setresid(uio, resid - unwritten_resid);
		end = mapped_end;
		error = 0;
	}

	new_eof = end > orig_size ? end : orig_size;
	// UBC must know the new size before cluster_write can page the new tail out
	if (new_eof > orig_size) {
		IOLockLock((IOLock *)ep->e_lock);
		if (new_eof > ep->e_new_size)
			ep->e_new_size = new_eof;
		IOLockUnlock((IOLock *)ep->e_lock);
		ubc_setsize(vp, (off_t)new_eof);
	}
	lflag = ioflag & ~(IO_TAILZEROFILL | IO_HEADZEROFILL | IO_NOZEROVALID | IO_NOZERODIRTY);
	// ext4_data_written needs writes of whole blocks that start on a page, the cached path only does those
	if ((fresh || bs < 4096) && (((offset | resid) & (off_t)PAGE_MASK) != 0 || uio_iovcnt(uio) > 1))
		lflag |= IO_NODIRECT;
	if (bs < 4096)
		lflag &= ~IO_NOCACHE_SWRITE;
	head_off = trunc_page_64(offset);
	// blocks past the old EOF read back as zero, holes and fresh blocks alike
	if (__atomic_load_n(&ep->e_mapped, __ATOMIC_ACQUIRE) && uio_isuserspace(uio))
		error = ext4_mapped_io(vp, uio, (off_t)orig_size, (off_t)new_eof, lflag | IO_NOZERODIRTY, 1);
	else
		error = cluster_write_ext(vp, uio, (off_t)orig_size, (off_t)new_eof, head_off, 0,
		    lflag | IO_NOZERODIRTY, ext4_data_written, ep);
	if (unwritten_resid)
		uio_setresid(uio, uio_resid(uio) + unwritten_resid);

	if (error && new_eof > orig_size) {
		int terr = 0;

		ubc_setsize(vp, (off_t)orig_size);
		// blocks left past the end would show this write's data once the file grows again
		tries = 0;
		if (grew_size) {
			do {
				ext4_fs_lock(emp);
				ext4_data_forget(ep, (orig_size + bs - 1) / bs);
				if (!ep->e_freed)
					terr = ext4_inode_truncate_extents(emp, ep->e_ino, &ep->e_raw,
					    (orig_size + bs - 1) / bs);
				if (terr == 0 && !ep->e_freed) {
					ep->e_raw.i_size_lo = le32((uint32_t)orig_size);
					ep->e_raw.i_size_high = le32((uint32_t)(orig_size >> 32));
					terr = ext4_write_inode(emp, ep->e_ino, &ep->e_raw);
				}
			} while (ext4_fs_unlock_retry(emp, terr, &tries));
		}
	}

	IOLockLock((IOLock *)ep->e_lock);
	if (error == 0 && new_eof > ep->e_size)
		ep->e_size = new_eof;
	if (ep->e_new_size <= ep->e_size)
		ep->e_new_size = 0;
	IOLockUnlock((IOLock *)ep->e_lock);

	if (error == 0 || uio_offset(uio) != offset) {
		struct timeval tv;

		grew_size = false;
		microtime(&tv);
		ext4_fs_lock(emp);
		if (!ep->e_freed) {
			ep->e_raw.i_size_lo = le32((uint32_t)ep->e_size);
			ep->e_raw.i_size_high = le32((uint32_t)(ep->e_size >> 32));
			ep->e_raw.i_ctime = le32((uint32_t)tv.tv_sec);
			ep->e_raw.i_mtime = le32((uint32_t)tv.tv_sec);
			(void)ext4_write_inode(emp, ep->e_ino, &ep->e_raw);
		}
		ext4_fs_unlock(emp);
	}
out:
	// a failed write takes back the size the allocation steps gave i_size
	if (grew_size && (le32(ep->e_raw.i_size_lo) | ((uint64_t)le32(ep->e_raw.i_size_high) << 32)) > ep->e_size) {
		ext4_fs_lock(emp);
		if (!ep->e_freed) {
			ep->e_raw.i_size_lo = le32((uint32_t)ep->e_size);
			ep->e_raw.i_size_high = le32((uint32_t)(ep->e_size >> 32));
			(void)ext4_write_inode(emp, ep->e_ino, &ep->e_raw);
		}
		ext4_fs_unlock(emp);
	}
	IORWLockUnlock((IORWLock *)ep->e_tlock);
	return error;
}

// zero [boff, boff+len) of a data block on the device now, and leave nothing cached for it
static int
ext4_zero_block_part(struct ext4mount *emp, uint64_t pblk, uint32_t boff, uint32_t len)
{
	buf_t bp = NULL;
	int error = ext4_aborted(emp) ? EROFS : ext4_blkread(emp, pblk, &bp);

	if (error)
		return error;
	memset((char *)buf_dataptr(bp) + boff, 0, len);
	buf_markinvalid(bp);
	return buf_bwrite(bp);
}

// zero [start, end), which lies in one block. A hole or a block without data reads as zeroes already
static int
ext4_zero_in_block(struct ext4node *ep, uint64_t start, uint64_t end)
{
	struct ext4mount *emp = ep->e_mount;
	uint32_t bs = emp->em_blocksize, lblk = (uint32_t)(start / bs), run = 0;
	uint64_t pblk = 0;
	int unwritten = 0, error;

	error = ext4_bmap_run(emp, ep->e_ino, &ep->e_raw, lblk, 1, &pblk, &run, &unwritten);
	if (error || pblk == 0 || (unwritten && !ext4_data_pending(ep, lblk, &run)))
		return error;
	return ext4_zero_block_part(emp, pblk, (uint32_t)(start % bs), (uint32_t)(end - start));
}

static int
ext4_resize_file(struct ext4node *ep, uint64_t new_size)
{
	struct ext4mount *emp = ep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t old_size = ep->e_size;
	uint64_t old_blocks = (ep->e_size + bs - 1) / bs;
	uint64_t new_blocks = (new_size + bs - 1) / bs;
	uint64_t i;
	int error;

	if (ep->e_vtype != VREG)
		return EISDIR;
	if (new_size < old_size) {
		// also when no block goes: a later write past the end would bring the cut off bytes back
		if ((new_size % bs) != 0) {
			error = ext4_zero_in_block(ep, new_size, new_blocks * bs);
			if (error)
				return error;
		}
		ext4_data_forget(ep, new_blocks);
		if (new_blocks < old_blocks) {
			error = ext4_inode_truncate_extents(emp, ep->e_ino, &ep->e_raw, new_blocks);
			if (error)
				return error;
		}
	} else if (new_size > old_size) {
		/* Growing allocates nothing, so nothing else will re-create the
		 * extent header that ext4_inode_free_extents() zeroes when a file
		 * is truncated to zero and then grown again. */
		ext4_inode_init_extent_header(&ep->e_raw);

		if ((old_size % bs) != 0) {
			uint64_t tail_end = ((old_size + bs - 1) / bs) * bs;
			if (tail_end > new_size)
				tail_end = new_size;
			if (tail_end > old_size) {
				error = ext4_zero_in_block(ep, old_size, tail_end);
				if (error)
					return error;
			}
		}
	}
	ep->e_size = new_size;
	ep->e_raw.i_size_lo = le32((uint32_t)new_size);
	ep->e_raw.i_size_high = le32((uint32_t)(new_size >> 32));
	/* Truncating to the length the file already has changes no data, so it
	 * is a metadata-only event. */
	if (new_size != old_size)
		ext4_touch_inode(&ep->e_raw);
	else
		ext4_touch_ctime(&ep->e_raw);
	ubc_setsize(ep->e_vp, ep->e_size);
	return ext4_write_inode(emp, ep->e_ino, &ep->e_raw);
}

static int
ext4_vnop_setattr_impl(struct vnop_setattr_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct vnode_attr *vap = ap->a_vap;
	int error = 0;

	// deleted while this waited for the lock, the inode may be another file's by now
	if (ep->e_freed)
		return ENOENT;
	if (VATTR_IS_ACTIVE(vap, va_data_size)) {
		error = ext4_resize_file(ep, vap->va_data_size);
		if (error)
			return error;
		VATTR_SET_SUPPORTED(vap, va_data_size);
	}
	if (VATTR_IS_ACTIVE(vap, va_mode)) {
		ep->e_raw.i_mode = le16((uint16_t)((le16(ep->e_raw.i_mode) & EXT4_S_IFMT) |
		    (vap->va_mode & 07777)));
		VATTR_SET_SUPPORTED(vap, va_mode);
	}
	if (VATTR_IS_ACTIVE(vap, va_uid)) {
		ep->e_raw.i_uid = le16((uint16_t)vap->va_uid);
		VATTR_SET_SUPPORTED(vap, va_uid);
	}
	if (VATTR_IS_ACTIVE(vap, va_gid)) {
		ep->e_raw.i_gid = le16((uint16_t)vap->va_gid);
		VATTR_SET_SUPPORTED(vap, va_gid);
	}
	if (VATTR_IS_ACTIVE(vap, va_access_time)) {
		ep->e_raw.i_atime = le32((uint32_t)vap->va_access_time.tv_sec);
		VATTR_SET_SUPPORTED(vap, va_access_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_modify_time)) {
		ep->e_raw.i_mtime = le32((uint32_t)vap->va_modify_time.tv_sec);
		VATTR_SET_SUPPORTED(vap, va_modify_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_flags)) {
		error = ext4_set_bsd_flags(ep, vap->va_flags);
		if (error)
			return error;
		VATTR_SET_SUPPORTED(vap, va_flags);
	}
	// exec and mmap record an access this way, that is no change to the file (utimes sets both times)
	if (vap->va_active != VNODE_ATTR_BIT(va_access_time))
		ext4_touch_ctime(&ep->e_raw);
	return ext4_write_inode(ep->e_mount, ep->e_ino, &ep->e_raw);
}

// 0 once rmdir has been here, an open directory takes no new names then
static int
ext4_dir_alive(const struct ext4node *dep)
{
	return !dep->e_freed && !dep->e_pending_free && le16(dep->e_raw.i_links_count) != 0;
}

static int
ext4_vnop_create_impl(struct vnop_create_args *ap, struct ext4_vget *g)
{
	vnode_t dvp = ap->a_dvp;
	vnode_t *vpp = ap->a_vpp;
	struct componentname *cnp = ap->a_cnp;
	struct vnode_attr *vap = ap->a_vap;
	struct ext4node *dep = VTOE(dvp);
	struct ext4mount *emp = dep->e_mount;
	struct ext4_inode raw;
	struct timeval tv;
	ino_t ino;
	mode_t mode = 0644;
	uid_t uid = 0;
	gid_t gid = 0;
	int error;

	enum vtype vtype = VREG;

	*vpp = NULLVP;
	if (!vnode_isdir(dvp))
		return ENOTDIR;
	if (!ext4_dir_alive(dep))
		return ENOENT;
	if (VATTR_IS_ACTIVE(vap, va_type))
		vtype = vap->va_type;
	if (vtype != VREG && vtype != VSOCK && vtype != VFIFO && vtype != VCHR && vtype != VBLK)
		return ENOTSUP;
	if ((vtype == VCHR || vtype == VBLK) && !VATTR_IS_ACTIVE(vap, va_rdev))
		return EINVAL;
	if (cnp->cn_namelen == 0 || cnp->cn_namelen > 255)
		return ENAMETOOLONG;

	error = ext4_dir_lookup(dep, cnp->cn_nameptr, cnp->cn_namelen, &ino);
	if (error == 0)
		return EEXIST;
	if (error != ENOENT)
		return error;

	error = ext4_alloc_inode(emp, vtype, &ino);
	if (error)
		return error;

	if (VATTR_IS_ACTIVE(vap, va_mode))
		mode = vap->va_mode & 07777;
	if (VATTR_IS_ACTIVE(vap, va_uid))
		uid = vap->va_uid;
	if (VATTR_IS_ACTIVE(vap, va_gid))
		gid = vap->va_gid;

	memset(&raw, 0, sizeof(raw));
	microtime(&tv);
	{
		uint16_t fmt = vtype == VSOCK ? EXT4_S_IFSOCK : vtype == VFIFO ? EXT4_S_IFIFO :
		    vtype == VCHR ? EXT4_S_IFCHR : vtype == VBLK ? EXT4_S_IFBLK : EXT4_S_IFREG;
		raw.i_mode = le16((uint16_t)(fmt | mode));
	}
	raw.i_uid = le16((uint16_t)uid);
	raw.i_gid = le16((uint16_t)gid);
	raw.i_atime = le32((uint32_t)tv.tv_sec);
	raw.i_ctime = le32((uint32_t)tv.tv_sec);
	raw.i_mtime = le32((uint32_t)tv.tv_sec);
	raw.i_links_count = le16(1);
	raw.i_extra_isize = le16(ext4_new_extra_isize(emp));
	/*
	 * Only a file that can hold data gets an extent tree. A socket has no
	 * blocks, and stamping an extent header into its i_block[] made e2fsck
	 * call it "an illegal socket" and then want the parent's dirent
	 * filetype cleared along with it.
	 */
	if (vtype == VCHR || vtype == VBLK)
		ext4_inode_set_rdev(&raw, vap->va_rdev);
	if (vtype == VREG) {
		raw.i_flags = le32(EXT4_EXTENTS_FL);
		(void)ext4_inode_append_extent(emp, ino, &raw, 0, 0);
		((struct ext4_extent_header *)raw.i_block)->eh_entries = 0;
	}

	error = ext4_write_inode(emp, ino, &raw);
	if (error) {
		(void)ext4_free_inode(emp, ino, vtype);
		return error;
	}
	error = ext4_dir_add(dep, cnp->cn_nameptr, cnp->cn_namelen, ino, vtype);
	if (error) {
		raw.i_links_count = 0;
		(void)ext4_write_inode(emp, ino, &raw);
		(void)ext4_free_inode(emp, ino, vtype);
		return error;
	}
	dep->e_raw.i_ctime = le32((uint32_t)tv.tv_sec);
	dep->e_raw.i_mtime = le32((uint32_t)tv.tv_sec);
	(void)ext4_write_inode(emp, dep->e_ino, &dep->e_raw);
	cache_purge(dvp);

	VATTR_SET_SUPPORTED(vap, va_type);
	VATTR_SET_SUPPORTED(vap, va_mode);
	VATTR_SET_SUPPORTED(vap, va_uid);
	VATTR_SET_SUPPORTED(vap, va_gid);
	if (vtype == VCHR || vtype == VBLK)
		VATTR_SET_SUPPORTED(vap, va_rdev);

	return ext4_vget_begin(emp, ino, g);
}

static int
ext4_vnop_create_impl(struct vnop_create_args *ap, struct ext4_vget *g);

static int
ext4_vnop_mknod_impl(struct vnop_mknod_args *ap, struct ext4_vget *g)
{
	return ext4_vnop_create_impl((struct vnop_create_args *)ap, g);
}

static int
ext4_seed_dir_block(struct ext4mount *emp, uint64_t pblk, ino_t self, ino_t parent)
{
	buf_t bp = NULL;
	struct ext4_dir_entry_2 *de;
	char *data;
	int error;

	error = ext4_blkget(emp, pblk, &bp);
	if (error)
		return error;
	data = (char *)buf_dataptr(bp);
	memset(data, 0, emp->em_blocksize);

	de = (struct ext4_dir_entry_2 *)data;
	de->inode = le32((uint32_t)self);
	de->rec_len = le16(ext4_dir_rec_len(1));
	de->name_len = 1;
	de->file_type = EXT4_FT_DIR;
	de->name[0] = '.';

	de = (struct ext4_dir_entry_2 *)(data + ext4_dir_rec_len(1));
	de->inode = le32((uint32_t)parent);
	de->rec_len = le16((uint16_t)(emp->em_blocksize - ext4_dir_rec_len(1) -
	    (emp->em_has_metadata_csum ? EXT4_DIR_ENTRY_TAIL_SIZE : 0)));
	de->name_len = 2;
	de->file_type = EXT4_FT_DIR;
	de->name[0] = '.';
	de->name[1] = '.';

	ext4_dir_block_init_tail(emp, data);
	ext4_dir_block_csum_set(emp, self, NULL, data);
	return ext4_meta_bwrite(emp, bp);
}

static int
ext4_vnop_mkdir_impl(struct vnop_mkdir_args *ap, struct ext4_vget *g)
{
	vnode_t dvp = ap->a_dvp;
	vnode_t *vpp = ap->a_vpp;
	struct componentname *cnp = ap->a_cnp;
	struct vnode_attr *vap = ap->a_vap;
	struct ext4node *dep = VTOE(dvp);
	struct ext4mount *emp = dep->e_mount;
	struct ext4_inode raw;
	struct timeval tv;
	ino_t ino;
	uint64_t pblk;
	mode_t mode = 0755;
	uid_t uid = 0;
	gid_t gid = 0;
	int error;

	*vpp = NULLVP;
	if (!vnode_isdir(dvp))
		return ENOTDIR;
	if (!ext4_dir_alive(dep))
		return ENOENT;
	if (cnp->cn_namelen == 0 || cnp->cn_namelen > 255)
		return ENAMETOOLONG;

	error = ext4_dir_lookup(dep, cnp->cn_nameptr, cnp->cn_namelen, &ino);
	if (error == 0)
		return EEXIST;
	if (error != ENOENT)
		return error;

	error = ext4_alloc_inode(emp, VDIR, &ino);
	if (error)
		return error;
	error = ext4_alloc_block(emp, 0, &pblk);
	if (error) {
		(void)ext4_free_inode(emp, ino, VDIR);
		return error;
	}

	if (VATTR_IS_ACTIVE(vap, va_mode))
		mode = vap->va_mode & 07777;
	if (VATTR_IS_ACTIVE(vap, va_uid))
		uid = vap->va_uid;
	if (VATTR_IS_ACTIVE(vap, va_gid))
		gid = vap->va_gid;

	memset(&raw, 0, sizeof(raw));
	microtime(&tv);
	raw.i_mode = le16((uint16_t)(EXT4_S_IFDIR | mode));
	raw.i_uid = le16((uint16_t)uid);
	raw.i_gid = le16((uint16_t)gid);
	raw.i_size_lo = le32(emp->em_blocksize);
	raw.i_atime = le32((uint32_t)tv.tv_sec);
	raw.i_ctime = le32((uint32_t)tv.tv_sec);
	raw.i_mtime = le32((uint32_t)tv.tv_sec);
	raw.i_links_count = le16(2);
	raw.i_blocks_lo = le32(emp->em_blocksize / 512);
	raw.i_flags = le32(EXT4_EXTENTS_FL);
	raw.i_extra_isize = le16(ext4_new_extra_isize(emp));
	error = ext4_inode_append_extent(emp, ino, &raw, 0, pblk);
	if (error) {
		(void)ext4_free_block(emp, pblk);
		(void)ext4_free_inode(emp, ino, VDIR);
		return error;
	}
	error = ext4_seed_dir_block(emp, pblk, ino, dep->e_ino);
	if (error) {
		(void)ext4_inode_free_extents(emp, &raw);
		(void)ext4_free_inode(emp, ino, VDIR);
		return error;
	}
	error = ext4_write_inode(emp, ino, &raw);
	if (error) {
		(void)ext4_inode_free_extents(emp, &raw);
		(void)ext4_free_inode(emp, ino, VDIR);
		return error;
	}
	error = ext4_dir_add(dep, cnp->cn_nameptr, cnp->cn_namelen, ino, VDIR);
	if (error) {
		(void)ext4_inode_free_extents(emp, &raw);
		(void)ext4_free_inode(emp, ino, VDIR);
		return error;
	}

	dep->e_raw.i_links_count = le16((uint16_t)(le16(dep->e_raw.i_links_count) + 1));
	dep->e_raw.i_ctime = le32((uint32_t)tv.tv_sec);
	dep->e_raw.i_mtime = le32((uint32_t)tv.tv_sec);
	(void)ext4_write_inode(emp, dep->e_ino, &dep->e_raw);
	cache_purge(dvp);

	VATTR_SET_SUPPORTED(vap, va_type);
	VATTR_SET_SUPPORTED(vap, va_mode);
	VATTR_SET_SUPPORTED(vap, va_uid);
	VATTR_SET_SUPPORTED(vap, va_gid);

	return ext4_vget_begin(emp, ino, g);
}

// the inode number of a deleted file can be in use again, by a file with a node of its own
static int
ext4_is_node(const struct ext4node *ep, ino_t ino)
{
	return ep->e_ino == ino && !ep->e_freed;
}

// EAGAIN: the name means another file by now, whose vnode g finds
static int
ext4_remove_locked(struct ext4node *dep, struct componentname *cnp, vnode_t vp, struct ext4_vget *g)
{
	struct ext4node *ep = VTOE(vp);
	ino_t ino;
	int error;

	error = ext4_dir_lookup(dep, cnp->cn_nameptr, cnp->cn_namelen, &ino);
	if (error)
		return error;
	if (!ext4_is_node(ep, ino)) {
		error = ext4_vget_begin(dep->e_mount, ino, g);
		return error ? error : EAGAIN;
	}
	error = ext4_dir_remove(dep, cnp->cn_nameptr, cnp->cn_namelen, NULL, NULL);
	if (error)
		return error;
	ext4_touch_inode(&dep->e_raw);
	(void)ext4_write_inode(dep->e_mount, dep->e_ino, &dep->e_raw);
	cache_purge(dep->e_vp);
	cache_purge(vp);
	return ext4_drop_inode(ep);
}

static int
ext4_vnop_rmdir_impl(struct vnop_rmdir_args *ap)
{
	struct ext4node *dep = VTOE(ap->a_dvp);
	struct ext4node *ep = VTOE(ap->a_vp);
	ino_t ino;
	int error;

	if (!vnode_isdir(ap->a_vp))
		return ENOTDIR;
	if (ap->a_cnp->cn_namelen == 1 && ap->a_cnp->cn_nameptr[0] == '.')
		return EINVAL;
	error = ext4_dir_lookup(dep, ap->a_cnp->cn_nameptr, ap->a_cnp->cn_namelen, &ino);
	if (error)
		return error;
	// removed or moved away since the VFS looked it up
	if (!ext4_is_node(ep, ino))
		return ENOENT;
	error = ext4_dir_is_empty(ep);
	if (error)
		return error;
	error = ext4_dir_remove(dep, ap->a_cnp->cn_nameptr, ap->a_cnp->cn_namelen, NULL, NULL);
	if (error)
		return error;
	if (le16(dep->e_raw.i_links_count) > 0)
		dep->e_raw.i_links_count =
		    le16((uint16_t)(le16(dep->e_raw.i_links_count) - 1));
	ext4_touch_inode(&dep->e_raw);
	(void)ext4_write_inode(dep->e_mount, dep->e_ino, &dep->e_raw);
	cache_purge(ap->a_dvp);
	cache_purge(ap->a_vp);
	return ext4_drop_inode(ep);
}

/*
 * 1 if the directory dep is dir or somewhere below it, by the ".." entries. Moving dir there would cut
 * both off the tree, and the VFS only looks at the new parent itself. Reads the disk and no vnode, so it
 * may run under em_fs_lock, which also keeps every other rename away meanwhile.
 */
static int
ext4_dir_is_below(struct ext4node *dep, ino_t dir, int *below)
{
	struct ext4mount *emp = dep->e_mount;
	struct ext4_inode raw = dep->e_raw;
	uint32_t bs = emp->em_blocksize;
	uint64_t steps = 0, mark = 1;
	ino_t ino = dep->e_ino, seen = 0;

	*below = 0;
	while (ino != EXT4_ROOT_INO) {
		const char *blk;
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p = 0;
		ino_t up = 0;

		if (ino == dir) {
			*below = 1;
			return 0;
		}
		// a damaged disk can have a file, a freed inode or a loop here. For the loop an inode is remembered,
		// for twice as long each time, until it comes again
		if (ino == seen || ext4_mode_to_vtype(le16(raw.i_mode)) != VDIR || le16(raw.i_links_count) == 0)
			goto damaged;
		if (++steps == mark) {
			seen = ino;
			mark *= 2;
		}
		if (ext4_bmap(emp, ino, &raw, 0, &pblk) != 0 || pblk == 0 || ext4_blkread(emp, pblk, &bp) != 0)
			goto damaged;
		blk = (const char *)buf_dataptr(bp);
		while (p + 8 <= bs) {
			const struct ext4_dir_entry_2 *de = (const struct ext4_dir_entry_2 *)(blk + p);
			uint32_t reclen = le16(de->rec_len);

			if (reclen < 8 || (reclen & 3) != 0 || reclen > bs - p || 8u + de->name_len > reclen)
				break;
			if (de->inode != 0 && de->name_len == 2 && de->name[0] == '.' && de->name[1] == '.') {
				up = le32(de->inode);
				break;
			}
			p += reclen;
		}
		buf_brelse(bp);
		if (up == 0)
			goto damaged;
		ino = up;
		if (ext4_read_inode(emp, ino, &raw) != 0)
			goto damaged;
	}
	return 0;

damaged:
	E4LOG("nothing can move into directory %llu, its parents do not lead to the root (inode %llu)",
	    (unsigned long long)dep->e_ino, (unsigned long long)ino);
	return EIO;
}

static int
ext4_vnop_rename_impl(struct vnop_rename_args *ap, int excl)
{
	struct ext4node *fdep = VTOE(ap->a_fdvp);
	struct ext4node *fep = VTOE(ap->a_fvp);
	struct ext4node *tdep = VTOE(ap->a_tdvp);
	struct ext4node *tep = ap->a_tvp ? VTOE(ap->a_tvp) : NULL;
	bool moving_dir = vnode_isdir(ap->a_fvp);
	bool cross_dir = ap->a_fdvp != ap->a_tdvp;
	ino_t ino;
	int error;

	if (ap->a_fvp == ap->a_tvp)
		return 0;
	// the VFS looked both names up before em_fs_lock was taken, another thread may have been faster.
	// ERECYCLE makes it look them up and check the caller's rights again
	if (!ext4_dir_alive(tdep))
		return ENOENT;
	error = ext4_dir_lookup(fdep, ap->a_fcnp->cn_nameptr, ap->a_fcnp->cn_namelen, &ino);
	if (error)
		return error;
	if (!ext4_is_node(fep, ino))
		return ERECYCLE;
	error = ext4_dir_lookup(tdep, ap->a_tcnp->cn_nameptr, ap->a_tcnp->cn_namelen, &ino);
	if (error == 0) {
		if (excl)
			return EEXIST;
		// two names of one file: nothing to do
		if (ino == fep->e_ino)
			return 0;
		if (tep == NULL || !ext4_is_node(tep, ino))
			return ERECYCLE;
	} else if (error == ENOENT) {
		tep = NULL;
	} else {
		return error;
	}
	if (moving_dir && cross_dir) {
		int below;

		error = ext4_dir_is_below(tdep, fep->e_ino, &below);
		if (error)
			return error;
		if (below)
			return EINVAL;
	}
	if (moving_dir) {
		if (tep && tep->e_vtype != VDIR)
			return ENOTDIR;
		if (tep) {
			error = ext4_dir_is_empty(tep);
			if (error)
				return error;
		}
	} else if (tep && tep->e_vtype == VDIR) {
		return EISDIR;
	}

	if (tep) {
		ino_t old_ino = 0;
		uint8_t old_ft = EXT4_FT_UNKNOWN;

		error = ext4_dir_replace(tdep, ap->a_tcnp->cn_nameptr,
		    ap->a_tcnp->cn_namelen, fep->e_ino, fep->e_vtype,
		    &old_ino, &old_ft);
		if (error)
			return error;
		error = ext4_dir_remove(fdep, ap->a_fcnp->cn_nameptr,
		    ap->a_fcnp->cn_namelen, NULL, NULL);
		if (error) {
			(void)ext4_dir_replace(tdep, ap->a_tcnp->cn_nameptr,
			    ap->a_tcnp->cn_namelen, old_ino,
			    ext4_ft_to_vtype(old_ft), NULL, NULL);
			return error;
		}
		if (tep->e_vtype == VDIR && le16(tdep->e_raw.i_links_count) > 0)
			tdep->e_raw.i_links_count =
			    le16((uint16_t)(le16(tdep->e_raw.i_links_count) - 1));
		(void)ext4_drop_inode(tep);
	} else {
		error = ext4_dir_add(tdep, ap->a_tcnp->cn_nameptr,
		    ap->a_tcnp->cn_namelen, fep->e_ino, fep->e_vtype);
		if (error)
			return error;
		error = ext4_dir_remove(fdep, ap->a_fcnp->cn_nameptr,
		    ap->a_fcnp->cn_namelen, NULL, NULL);
		if (error) {
			(void)ext4_dir_remove(tdep, ap->a_tcnp->cn_nameptr,
			    ap->a_tcnp->cn_namelen, NULL, NULL);
			return error;
		}
	}
	if (moving_dir && cross_dir) {
		(void)ext4_dir_update_dotdot(fep, tdep->e_ino);
		if (le16(fdep->e_raw.i_links_count) > 0)
			fdep->e_raw.i_links_count =
			    le16((uint16_t)(le16(fdep->e_raw.i_links_count) - 1));
		tdep->e_raw.i_links_count =
		    le16((uint16_t)(le16(tdep->e_raw.i_links_count) + 1));
	}
	ext4_touch_inode(&fdep->e_raw);
	ext4_touch_inode(&tdep->e_raw);
	(void)ext4_write_inode(fdep->e_mount, fdep->e_ino, &fdep->e_raw);
	if (tdep != fdep)
		(void)ext4_write_inode(tdep->e_mount, tdep->e_ino, &tdep->e_raw);
	cache_purge(ap->a_fdvp);
	cache_purge(ap->a_tdvp);
	cache_purge(ap->a_fvp);
	if (ap->a_tvp)
		cache_purge(ap->a_tvp);
	return 0;
}

static int
ext4_vnop_symlink_impl(struct vnop_symlink_args *ap, struct ext4_vget *g)
{
	vnode_t dvp = ap->a_dvp;
	vnode_t *vpp = ap->a_vpp;
	struct componentname *cnp = ap->a_cnp;
	struct vnode_attr *vap = ap->a_vap;
	struct ext4node *dep = VTOE(dvp);
	struct ext4mount *emp = dep->e_mount;
	struct ext4_inode raw;
	struct timeval tv;
	ino_t ino;
	size_t len = strlen(ap->a_target);
	mode_t mode = 0777;
	uid_t uid = 0;
	gid_t gid = 0;
	int error;

	*vpp = NULLVP;
	if (!vnode_isdir(dvp))
		return ENOTDIR;
	if (!ext4_dir_alive(dep))
		return ENOENT;
	if (cnp->cn_namelen == 0 || cnp->cn_namelen > 255)
		return ENAMETOOLONG;
	if (len > emp->em_blocksize)
		return ENAMETOOLONG;

	error = ext4_dir_lookup(dep, cnp->cn_nameptr, cnp->cn_namelen, &ino);
	if (error == 0)
		return EEXIST;
	if (error != ENOENT)
		return error;

	error = ext4_alloc_inode(emp, VLNK, &ino);
	if (error)
		return error;

	if (VATTR_IS_ACTIVE(vap, va_mode))
		mode = vap->va_mode & 07777;
	if (VATTR_IS_ACTIVE(vap, va_uid))
		uid = vap->va_uid;
	if (VATTR_IS_ACTIVE(vap, va_gid))
		gid = vap->va_gid;

	memset(&raw, 0, sizeof(raw));
	microtime(&tv);
	raw.i_mode = le16((uint16_t)(EXT4_S_IFLNK | mode));
	raw.i_uid = le16((uint16_t)uid);
	raw.i_gid = le16((uint16_t)gid);
	raw.i_size_lo = le32((uint32_t)len);
	raw.i_size_high = le32((uint32_t)((uint64_t)len >> 32));
	raw.i_atime = le32((uint32_t)tv.tv_sec);
	raw.i_ctime = le32((uint32_t)tv.tv_sec);
	raw.i_mtime = le32((uint32_t)tv.tv_sec);
	raw.i_links_count = le16(1);
	raw.i_extra_isize = le16(ext4_new_extra_isize(emp));

	if (len < sizeof(raw.i_block)) {
		memcpy(raw.i_block, ap->a_target, len);
	} else {
		uint64_t pblk = 0;
		buf_t bp = NULL;

		raw.i_flags = le32(EXT4_EXTENTS_FL);
		error = ext4_alloc_block(emp, 0, &pblk);
		if (error)
			goto fail_inode;
		error = ext4_inode_append_extent(emp, ino, &raw, 0, pblk);
		if (error) {
			(void)ext4_free_block(emp, pblk);
			goto fail_inode;
		}
		raw.i_blocks_lo = le32(emp->em_blocksize / 512);
		error = ext4_blkget(emp, pblk, &bp);
		if (error)
			goto fail_extents;
		memset((void *)buf_dataptr(bp), 0, emp->em_blocksize);
		memcpy((void *)buf_dataptr(bp), ap->a_target, len);
		// journaled like a directory block, so the link never becomes durable without its target
		error = ext4_meta_bwrite(emp, bp);
		if (error)
			goto fail_extents;
	}

	error = ext4_write_inode(emp, ino, &raw);
	if (error)
		goto fail_extents;
	error = ext4_dir_add(dep, cnp->cn_nameptr, cnp->cn_namelen, ino, VLNK);
	if (error)
		goto fail_extents;
	ext4_touch_inode(&dep->e_raw);
	(void)ext4_write_inode(emp, dep->e_ino, &dep->e_raw);
	cache_purge(dvp);
	return ext4_vget_begin(emp, ino, g);

fail_extents:
	(void)ext4_inode_free_extents(emp, &raw);
fail_inode:
	(void)ext4_free_inode(emp, ino, VLNK);
	return error;
}

static int
ext4_vnop_link_impl(struct vnop_link_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4node *tdp = VTOE(ap->a_tdvp);
	ino_t existing;
	uint16_t links;
	int error;

	if (vnode_isdir(ap->a_vp))
		return EPERM;
	if (!vnode_isdir(ap->a_tdvp))
		return ENOTDIR;
	if (ap->a_cnp->cn_namelen == 0 || ap->a_cnp->cn_namelen > 255)
		return ENAMETOOLONG;
	// its last name, or the directory, went away before the lock was taken. The inode may already
	// be another file's, a name for it would give two files the same inode and blocks
	if (ep->e_freed || le16(ep->e_raw.i_links_count) == 0 || !ext4_dir_alive(tdp))
		return ENOENT;

	error = ext4_dir_lookup(tdp, ap->a_cnp->cn_nameptr, ap->a_cnp->cn_namelen,
	    &existing);
	if (error == 0)
		return EEXIST;
	if (error != ENOENT)
		return error;

	links = le16(ep->e_raw.i_links_count);
	if (links == UINT16_MAX)
		return EMLINK;

	error = ext4_dir_add(tdp, ap->a_cnp->cn_nameptr, ap->a_cnp->cn_namelen,
	    ep->e_ino, ep->e_vtype);
	if (error)
		return error;

	ep->e_raw.i_links_count = le16((uint16_t)(links + 1));
	ext4_touch_ctime(&ep->e_raw);
	error = ext4_write_inode(ep->e_mount, ep->e_ino, &ep->e_raw);
	if (error) {
		(void)ext4_dir_remove(tdp, ap->a_cnp->cn_nameptr, ap->a_cnp->cn_namelen,
		    NULL, NULL);
		ep->e_raw.i_links_count = le16(links);
		return error;
	}
	ext4_touch_inode(&tdp->e_raw);
	(void)ext4_write_inode(tdp->e_mount, tdp->e_ino, &tdp->e_raw);
	cache_purge(ap->a_tdvp);
	cache_purge(ap->a_vp);
	return 0;
}

static int
ext4_vnop_readdir_impl(struct vnop_readdir_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct ext4node *dep = VTOE(vp);
	struct ext4mount *emp = dep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t off = (uint64_t)uio_offset(uio);
	char *blk;
	int error = 0;
	int numdir = 0;

	if (ap->a_flags & VNODE_READDIR_EXTENDED)
		return EINVAL;   /* only classic dirent supported */
	if (!vnode_isdir(vp))
		return ENOTDIR;

	blk = (char *)_MALLOC(bs, M_TEMP, M_WAITOK);
	if (blk == NULL)
		return ENOMEM;

	while (off < dep->e_size && uio_resid(uio) > 0) {
		uint64_t blkoff = (off / bs) * bs;
		uint32_t within = (uint32_t)(off - blkoff);
		uint64_t pblk = 0;
		buf_t bp = NULL;
		uint32_t p;

		if (ext4_bmap(emp, dep->e_ino, &dep->e_raw, (uint32_t)(blkoff / bs), &pblk) ||
		    pblk == 0) {
			off = blkoff + bs;
			continue;
		}
		if (ext4_blkread(emp, pblk, &bp)) {
			off = blkoff + bs;
			continue;
		}
		memcpy(blk, (char *)buf_dataptr(bp), bs);
		buf_brelse(bp);

		for (p = within; p < bs; ) {
			struct ext4_dir_entry_2 *de =
			    (struct ext4_dir_entry_2 *)(blk + p);
			uint16_t reclen = le16(de->rec_len);
			struct dirent dent;

			if (reclen < 8 || p + reclen > bs)
				break;
			if (de->inode != 0) {
				uint8_t nl = de->name_len;
				if (nl > NAME_MAX) nl = NAME_MAX;
				memset(&dent, 0, sizeof(dent));
				dent.d_ino    = le32(de->inode);
				dent.d_type   = ext4_ft_to_dtype(de->file_type);
				dent.d_namlen = nl;
				memcpy(dent.d_name, de->name, nl);
				dent.d_name[nl] = '\0';
				dent.d_reclen = (uint16_t)
				    (offsetof(struct dirent, d_name) + nl + 1 + 3) & ~3;

				if ((user_size_t)dent.d_reclen > uio_resid(uio))
					goto done;
				error = uiomove((caddr_t)&dent, dent.d_reclen, uio);
				if (error)
					goto done;
				numdir++;
			}
			p += reclen;
			off = blkoff + p;
		}
		off = blkoff + bs;
	}
done:
	_FREE(blk, M_TEMP);
	uio_setoffset(uio, off);
	if (ap->a_eofflag)
		*ap->a_eofflag = (off >= dep->e_size);
	if (ap->a_numdirent)
		*ap->a_numdirent = numdir;
	return error;
}

// the target into buf, a block long, and its length into lenp
static int
ext4_vnop_readlink_impl(struct vnop_readlink_args *ap, char *buf, size_t *lenp)
{
	vnode_t vp = ap->a_vp;
	struct ext4node *ep = VTOE(vp);
	struct ext4mount *emp = ep->e_mount;
	uint64_t size = ep->e_size;
	uint64_t pblk = 0;
	buf_t bp = NULL;
	int error;

	if (!vnode_islnk(vp))
		return EINVAL;

	/* fast symlink: target stored inline in i_block[] when size < 60 */
	// an xattr block counts in i_blocks without holding the target, as Linux reads it
	if (size < 60 && le32(ep->e_raw.i_blocks_lo) ==
	    (ext4_inode_xattr_block(emp, &ep->e_raw) ? emp->em_blocksize / 512 : 0)) {
		memcpy(buf, ep->e_raw.i_block, (size_t)size);
		*lenp = (size_t)size;
		return 0;
	}

	/* slow symlink: target in the first data block */
	error = ext4_bmap(emp, ep->e_ino, &ep->e_raw, 0, &pblk);
	if (error)
		return error;
	if (pblk == 0)
		return EIO;
	error = ext4_blkread(emp, pblk, &bp);
	if (error)
		return error;
	*lenp = (size_t)(size > emp->em_blocksize ? emp->em_blocksize : size);
	memcpy(buf, (char *)buf_dataptr(bp), *lenp);
	buf_brelse(bp);
	return 0;
}

static int
ext4_vnop_pagein_impl(struct vnop_pagein_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);

	return cluster_pagein(ap->a_vp, ap->a_pl, ap->a_pl_offset, ap->a_f_offset,
	    (size_t)ap->a_size, (off_t)ext4_size_snapshot(ep), ap->a_flags);
}

static int
ext4_vnop_pageout_impl(struct vnop_pageout_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);

	if (ep->e_freed) {
		// the file is gone, its dirty pages have nowhere to go
		if (ap->a_pl != NULL && !(ap->a_flags & UPL_NOCOMMIT))
			ubc_upl_commit_range(ap->a_pl, ap->a_pl_offset, (upl_size_t)ap->a_size,
			    UPL_COMMIT_CLEAR_DIRTY | UPL_COMMIT_FREE_ON_EMPTY);
		return 0;
	}
	if (ext4_aborted(ep->e_mount)) {
		// an msync leaves the pages to be read, but memory that is wanted back or a vnode that
		// goes away would wait for them for ever
		if (ap->a_pl != NULL && !(ap->a_flags & UPL_NOCOMMIT))
			ubc_upl_abort_range(ap->a_pl, ap->a_pl_offset, (upl_size_t)ap->a_size,
			    UPL_ABORT_FREE_ON_EMPTY |
			    ((ap->a_flags & UPL_MSYNC) && !vnode_isrecycled(ap->a_vp) ? 0 : UPL_ABORT_DUMP_PAGES));
		return EROFS;
	}
	return cluster_pageout_ext(ap->a_vp, ap->a_pl, ap->a_pl_offset, ap->a_f_offset,
	    (size_t)ap->a_size, (off_t)ext4_pageout_limit(ep), ap->a_flags, ext4_data_written, ep);
}

// cluster_io finds its blocks here: runs of physically contiguous blocks, -1 for holes and for
// unwritten extents without data on the disk (read as zeroes). Writes into holes allocate blocks
static int
ext4_vnop_blockmap_impl(struct vnop_blockmap_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4mount *emp = ep->e_mount;
	uint32_t bs = emp->em_blocksize;
	uint64_t scale = bs / emp->em_dev_bsize;
	uint64_t pblk = 0, first;
	uint32_t lblk, boff, want_blocks, run = 0, total;
	int unwritten = 0;
	size_t bytes;
	int error;

	if (vnode_isdir(ap->a_vp))
		return ENOTSUP;
	if (ap->a_bpn == NULL)
		return 0;
	if (ap->a_foffset < 0)
		return EINVAL;

	lblk = (uint32_t)(ap->a_foffset / bs);
	boff = (uint32_t)(ap->a_foffset % bs);
	bytes = ap->a_size ? ap->a_size : bs;
	if (ap->a_flags & VNODE_WRITE) {
		uint64_t limit = ext4_pageout_limit(ep);

		if (ep->e_freed)
			return ENOENT;
		if (ext4_aborted(emp))
			return EROFS;
		if ((uint64_t)ap->a_foffset >= limit)
			return EINVAL;
		/* cluster_io rounds the request to PAGE_SIZE. Allocate only
		 * the fs blocks containing actual file data (or the active
		 * extending write); a_run lets it stop after the valid tail. */
		if ((uint64_t)bytes > limit - (uint64_t)ap->a_foffset)
			bytes = (size_t)(limit - (uint64_t)ap->a_foffset);
	}
	want_blocks = (uint32_t)((boff + bytes + bs - 1) / bs);

	error = ext4_bmap_run(emp, ep->e_ino, &ep->e_raw, lblk, want_blocks, &pblk, &run, &unwritten);
	if (error)
		return error;
	if ((pblk == 0 || unwritten) && (ap->a_flags & VNODE_WRITE)) {
		bool grew = false, fresh = false;
		uint32_t done = 0;

		if (ep->e_freed)
			return ENOENT;
		error = ext4_alloc_range(ep, lblk, want_blocks, &grew, &done, &fresh);
		if (grew)
			(void)ext4_write_inode(emp, ep->e_ino, &ep->e_raw);
		if (error)
			return error;
		error = ext4_bmap_run(emp, ep->e_ino, &ep->e_raw, lblk, want_blocks, &pblk, &run, &unwritten);
		if (error)
			return error;
	}
	if (unwritten && !(ap->a_flags & VNODE_WRITE) && !ext4_data_pending(ep, lblk, &run))
		pblk = 0;
	if (pblk == 0) {
		*ap->a_bpn = (daddr64_t)-1;
		if (ap->a_run)
			*ap->a_run = (size_t)run * bs - boff;
		return 0;
	}

	// extend over following extents that continue on the disk
	first = pblk;
	total = run;
	while (total < want_blocks) {
		uint64_t npblk = 0;
		uint32_t nrun = 0;
		int nunw = 0;

		if (ext4_bmap_run(emp, ep->e_ino, &ep->e_raw, lblk + total, want_blocks - total,
		    &npblk, &nrun, &nunw) != 0 || npblk != first + total || nrun == 0 ||
		    ((nunw || unwritten) && !(ap->a_flags & VNODE_WRITE)))
			break;
		total += nrun;
	}
	*ap->a_bpn = (daddr64_t)(pblk * scale + boff / emp->em_dev_bsize);
	if (ap->a_run)
		*ap->a_run = (size_t)total * bs - boff;
	return 0;
}

// file data goes to the device the same way for every regular file
static int
ext4_vnop_strategy(struct vnop_strategy_args *ap)
{
	struct ext4node *ep = VTOE(buf_vnode(ap->a_bp));

	// a write that was on its way when the journal stopped
	if (!(buf_flags(ap->a_bp) & B_READ) && ext4_aborted(ep->e_mount)) {
		buf_seterror(ap->a_bp, EIO);
		buf_biodone(ap->a_bp);
		return EIO;
	}
	return buf_strategy(ep->e_mount->em_devvp, ap);
}

static int
ext4_vnop_blktooff(struct vnop_blktooff_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);

	if (ep == NULL)
		return EINVAL;
	*ap->a_offset = (off_t)ap->a_lblkno * (off_t)ep->e_mount->em_blocksize;
	return 0;
}

static int
ext4_vnop_offtoblk(struct vnop_offtoblk_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);

	if (ep == NULL)
		return EINVAL;
	*ap->a_lblkno = (daddr64_t)(ap->a_offset / (off_t)ep->e_mount->em_blocksize);
	return 0;
}

static int
ext4_vnop_reclaim(struct vnop_reclaim_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct ext4node *ep = VTOE(vp);

	if (ep) {
		// while the inode is still in the hash: the next vnode of it reads it from the disk
		ext4_data_reclaim(ep);
		IOLock *hlock = (IOLock *)ep->e_mount->em_hash_lock;
		IOLockLock(hlock);
		if (!ep->e_unhashed) {
			LIST_REMOVE(ep, e_hash);
			ep->e_unhashed = 1;
		}
		IOLockUnlock(hlock);
	}
	vnode_removefsref(vp);
	vnode_clearfsnode(vp);
	if (ep) {
		if (ep->e_lock)
			IOLockFree((IOLock *)ep->e_lock);
		if (ep->e_tlock)
			IORWLockFree((IORWLock *)ep->e_tlock);
		_FREE(ep, M_TEMP);
	}
	return 0;
}

static int
ext4_vnop_open(__unused struct vnop_open_args *ap)
{
	return 0;
}

// the dirty pages of a file to the disk, and whether they got there. ubc_msync calls an empty range an error
static int
ext4_push_pages(vnode_t vp)
{
	off_t size = ubc_getsize(vp);

	return size > 0 && ubc_pages_resident(vp) ? ubc_msync(vp, 0, size, NULL, UBC_PUSHDIRTY | UBC_SYNC) : 0;
}

// a file rewritten after truncation goes to disk at close: the journal has its new size within
// a second but the data waits for the periodic sync, and a crash between leaves zeroes
static int
ext4_vnop_close(struct vnop_close_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct ext4node *ep = VTOE(vp);
	int error;

	if (ep == NULL || !ep->e_replaced || !(ap->a_fflag & FWRITE) || !vnode_isreg(vp))
		return 0;
	ep->e_replaced = 0;
	error = ext4_push_pages(vp);
	// the cut is on the disk without this data, so don't wait for the next commit's turn
	if (ep->e_unwritten && ep->e_replaced_tid != ext4_jnl_open_tid(ep->e_mount))
		ext4_data_commit_soon(ep->e_mount);
	return error;
}

/*
 * Frees a file whose last name is gone (see ext4_drop_inode) once nothing has it
 * open: its cached pages first, without em_fs_lock because a busy page can need a
 * pageout, which takes it. Not if it was opened again by its inode number in
 * between, then the next last close does it.
 */
static void
ext4_free_deleted(vnode_t vp)
{
	struct ext4node *ep = VTOE(vp);
	struct ext4mount *emp = ep->e_mount;

	// the next mount finds it on the orphan list
	if (!ep->e_pending_free || vnode_isinuse(vp, 0) || ext4_aborted(emp))
		return;
	ext4_discard_pages(vp);
	ext4_fs_lock(emp);
	if (ep->e_pending_free && !vnode_isinuse(vp, 0) && !ext4_aborted(emp)) {
		ep->e_pending_free = 0;
		(void)ext4_orphan_del(emp, ep->e_ino, le32(ep->e_raw.i_dtime));
		(void)ext4_finish_free_inode(ep);
		// so the vnode does not linger with a freed inode number
		vnode_recycle(vp);
	}
	ext4_fs_unlock(emp);
}

static int
ext4_vnop_fsync(struct vnop_fsync_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct ext4node *ep = VTOE(vp);
	int error, derror = 0;

	if (ep == NULL || ep->e_freed)
		return 0;
	if (vnode_isreg(vp))
		derror = ext4_push_pages(vp);
	if (vnode_isrecycled(vp))
		return derror;
	error = ext4_jnl_commit(ep->e_mount);
	return error ? error : derror ? derror : ep->e_data_error;
}

/*
 * fcntl(F_FULLFSYNC) does NOT arrive as VNOP_FSYNC - XNU's fcntl handler sends
 * it, F_BARRIERFSYNC and F_CHKCLEAN straight to VNOP_IOCTL
 * (bsd/kern/kern_descrip.c). With no ioctl vnop at all they fell through to
 * ext4_vnop_default, which answers ENOTSUP, and userland saw errno 45
 * "Operation not supported". Rust's File::sync_data()/sync_all() are exactly
 * fcntl(F_FULLFSYNC) on Darwin, so anything written through Rust's std -
 * rustup writing settings.toml, cargo writing its caches - failed outright.
 */
static int
ext4_vnop_ioctl(struct vnop_ioctl_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct ext4node *ep = VTOE(vp);
	struct ext4mount *emp;
	int error, derror = 0;

	if (ep == NULL)
		return ENOTTY;
	emp = ep->e_mount;

	switch (ap->a_command) {
	case F_FULLFSYNC:
	case F_BARRIERFSYNC:
		if (vnode_isreg(vp))
			derror = ext4_push_pages(vp);
		error = ext4_jnl_commit(emp);
		/*
		 * What separates this from plain fsync: the caller is asking for
		 * the data to be on the media, and buf_bwrite only gets it as far
		 * as the device's own write-back cache. Flush that too, the way
		 * unmount already does.
		 */
		if (error == 0)
			error = ext4_flush_device(emp);
		return error ? error : derror ? derror : ep->e_data_error;

	case F_CHKCLEAN:
		/* "are this file's dirty pages written back" - after the above,
		 * and for anything we would have flushed, yes. */
		return 0;

#ifdef FSIOC_KERNEL_ROOTAUTH
	case FSIOC_KERNEL_ROOTAUTH:
		/*
		 * Apple Silicon macOS boots a Signed System Volume and bsd_init()
		 * panics if the root file system cannot vouch for its own seal.
		 */
		return 0;
#endif

	default:
		/* ENOTTY, not ENOTSUP: this is the POSIX answer for an ioctl a
		 * file system does not implement, and callers probe for it. */
		return ENOTTY;
	}
}

static int
ext4_vnop_pathconf(struct vnop_pathconf_args *ap)
{
	switch (ap->a_name) {
	case _PC_LINK_MAX: *ap->a_retval = 65000; return 0;
	case _PC_NAME_MAX: *ap->a_retval = 255; return 0;
	case _PC_PATH_MAX: *ap->a_retval = PATH_MAX; return 0;
	case _PC_CHOWN_RESTRICTED: *ap->a_retval = 1; return 0;
	case _PC_NO_TRUNC: *ap->a_retval = 1; return 0;
	case _PC_CASE_SENSITIVE: *ap->a_retval = 1; return 0;
	case _PC_CASE_PRESERVING: *ap->a_retval = 1; return 0;
	default: return EINVAL;
	}
}

static int
ext4_vnop_default(__unused struct vnop_generic_args *ap)
{
	return ENOTSUP;
}

/*
 * Locked vnop wrappers: every metadata-touching vnop runs under the
 * mount-wide recursive em_fs_lock; releasing the outermost hold commits
 * the vnop's journal transaction. VNOP_RECLAIM intentionally stays
 * unwrapped (see the em_fs_lock comment in ext4.h).
 */
static int
ext4_vnop_lookup(struct vnop_lookup_args *ap)
{
	struct componentname *cnp = ap->a_cnp;
	struct ext4node *dep = VTOE(ap->a_dvp);
	struct ext4mount *emp = dep->e_mount;
	struct ext4_vget g;
	ino_t ino, now;
	uint32_t seq;
	int error, round, same;

	*ap->a_vpp = NULLVP;
	if (cnp->cn_namelen == 1 && cnp->cn_nameptr[0] == '.') {
		error = vnode_get(ap->a_dvp);
		if (error == 0)
			*ap->a_vpp = ap->a_dvp;
		return error;
	}

	for (round = 0; round < EXT4_VGET_ROUNDS; round++) {
		ext4_fs_lock(emp);
		seq = dep->e_dir_seq;
		error = ext4_lookup_name(dep, cnp, &ino);
		if (error == 0)
			error = ext4_vget_begin(emp, ino, &g);
		ext4_fs_unlock(emp);
		if (error)
			return error;
		error = ext4_vget_finish(emp, &g, ap->a_dvp, ap->a_vpp, cnp);
		if (error == EAGAIN)
			continue;
		if (error)
			return error;
		if (g.ep != NULL)
			return 0;

		// the wait can be long: the name may be gone or mean another file, whose inode may even
		// have the same number. A node belongs to one life of an inode, so e_freed tells them apart
		if (dep->e_dir_seq == seq && !VTOE(*ap->a_vpp)->e_freed)
			return 0;
		ext4_fs_lock(emp);
		same = !VTOE(*ap->a_vpp)->e_freed && ext4_lookup_name(dep, cnp, &now) == 0 && now == ino;
		ext4_fs_unlock(emp);
		if (same)
			return 0;
		vnode_put(*ap->a_vpp);
		*ap->a_vpp = NULLVP;
	}
	E4LOG("lookup of '%.*s' lost %d rounds", (int)cnp->cn_namelen, cnp->cn_nameptr, round);
	return EBUSY;
}

static int
ext4_vnop_mknod(struct vnop_mknod_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_dvp)->e_mount;
	struct ext4_vget g;
	int error, tries = 0;

	do {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_vnop_mknod_impl(ap, &g);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	return error ? error : ext4_vget_new(emp, &g, ap->a_dvp, ap->a_vpp, ap->a_cnp);
}

static int
ext4_vnop_create(struct vnop_create_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_dvp)->e_mount;
	struct ext4_vget g;
	int error, tries = 0;

	do {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_vnop_create_impl(ap, &g);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	return error ? error : ext4_vget_new(emp, &g, ap->a_dvp, ap->a_vpp, ap->a_cnp);
}

static int
ext4_vnop_mkdir(struct vnop_mkdir_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_dvp)->e_mount;
	struct ext4_vget g;
	int error, tries = 0;

	do {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_vnop_mkdir_impl(ap, &g);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	return error ? error : ext4_vget_new(emp, &g, ap->a_dvp, ap->a_vpp, ap->a_cnp);
}

static int
ext4_vnop_symlink(struct vnop_symlink_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_dvp)->e_mount;
	struct ext4_vget g;
	int error, tries = 0;

	do {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_vnop_symlink_impl(ap, &g);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	return error ? error : ext4_vget_new(emp, &g, ap->a_dvp, ap->a_vpp, ap->a_cnp);
}

/*
 * No em_fs_lock: everything comes from the in-core inode, which stays put while the vnode
 * has an iocount, so stat and fstat never wait behind another vnop's disk I/O. Fields are
 * aligned words updated in place, a racing change shows as its old or new value.
 */
static int
ext4_vnop_getattr(struct vnop_getattr_args *ap)
{
	return ext4_vnop_getattr_impl(ap);
}

static int
ext4_vnop_setattr(struct vnop_setattr_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4mount *emp = ep->e_mount;
	bool resize = vnode_isreg(ap->a_vp) && VATTR_IS_ACTIVE(ap->a_vap, va_data_size);
	int error, tries = 0;

	// an access time from exec or mmap is not worth an error, the file can still be read
	if (ext4_aborted(emp))
		return ap->a_vap->va_active == VNODE_ATTR_BIT(va_access_time) ? 0 : EROFS;
	if (resize) {
		off_t new_size = (off_t)ap->a_vap->va_data_size;

		IORWLockWrite((IORWLock *)ep->e_tlock);
		if (new_size == 0 && ext4_size_snapshot(ep) != 0) {
			ep->e_replaced = 1;
			ep->e_replaced_tid = ext4_jnl_open_tid(emp);
		}
		if (new_size < (off_t)ext4_size_snapshot(ep)) {
			// push the page that will hold the new EOF so its disk tail can be zeroed
			if ((new_size & (off_t)PAGE_MASK) != 0 && ubc_pages_resident(ap->a_vp))
				(void)ubc_msync(ap->a_vp, trunc_page_64(new_size),
				    trunc_page_64(new_size) + PAGE_SIZE, NULL, UBC_PUSHDIRTY | UBC_SYNC);
			(void)ubc_setsize(ap->a_vp, new_size);
		}
	}
	do {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_vnop_setattr_impl(ap);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	if (resize) {
		// the pages go by the size the file still has
		if (error)
			(void)ubc_setsize(ap->a_vp, (off_t)ext4_size_snapshot(ep));
		IORWLockUnlock((IORWLock *)ep->e_tlock);
	}
	return error;
}

/*
 * Read takes em_fs_lock itself, per block read, rather than across the whole
 * call: it must not hold it over uiomove. See ext4_vnop_read_impl.
 */
static int
ext4_vnop_read(struct vnop_read_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_vp)->e_mount;

	// a counter only: no mount lock, so a read never queues behind another vnop
	__atomic_fetch_add(&emp->em_stats.reads, 1, __ATOMIC_RELAXED);
	return ext4_vnop_read_impl(ap);
}

static int
/*
 * Write takes em_fs_lock per block inside the impl rather than across the whole
 * call, for the same reason read does: it must not hold it over uiomove.
 * See ext4_vnop_write_impl.
 */
ext4_vnop_write(struct vnop_write_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_vp)->e_mount;

	// a counter only: no mount lock, so a read never queues behind another vnop
	__atomic_fetch_add(&emp->em_stats.writes, 1, __ATOMIC_RELAXED);
	return ext4_vnop_write_impl(ap);
}

/*
 * The VFS looked the name up before em_fs_lock was taken. If another thread replaced
 * the file since, the new one goes: unlink() has no way back into the VFS. The VFS
 * checked the caller's rights on the old file only, so the new one has to have the
 * same owner and no flags that forbid it.
 */
static int
ext4_vnop_remove(struct vnop_remove_args *ap)
{
	struct ext4node *dep = VTOE(ap->a_dvp), *was = VTOE(ap->a_vp), *ep;
	struct ext4mount *emp = dep->e_mount;
	vnode_t vp = ap->a_vp, next;
	struct ext4_vget g;
	int error, round;

	if (vnode_isdir(vp))
		return EISDIR;
	for (round = 0; round < EXT4_VGET_ROUNDS; round++) {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_remove_locked(dep, ap->a_cnp, vp, &g);
		ext4_fs_unlock(emp);
		if (error != EAGAIN)
			break;
		error = ext4_vget_finish(emp, &g, NULLVP, &next, NULL);
		if (error == EAGAIN)
			continue;
		if (error)
			break;
		if (vp != ap->a_vp)
			(void)vnode_put(vp);
		vp = next;
		ep = VTOE(vp);
		if (ep->e_vtype == VDIR || ep->e_raw.i_uid != was->e_raw.i_uid ||
		    (ext4_bsd_flags(ep) & (SF_IMMUTABLE | UF_IMMUTABLE | SF_APPEND | UF_APPEND)) != 0) {
			error = EPERM;
			break;
		}
	}
	if (error == 0)
		ext4_free_when_unused(vp);
	if (vp != ap->a_vp)
		(void)vnode_put(vp);
	return error == EAGAIN ? EBUSY : error;
}

static int
ext4_rename_common(struct vnop_rename_args *ap, int excl)
{
	struct ext4mount *emp = VTOE(ap->a_fdvp)->e_mount;
	int error = 0, tries = 0;

	// the file that replaces another goes to disk first, so a crash leaves the old or the new data
	if (ap->a_tvp != NULL && vnode_isreg(ap->a_fvp))
		error = ext4_push_pages(ap->a_fvp);
	if (error)
		return error;
	do {
		ext4_fs_lock(emp);
		if (ext4_aborted(emp)) {
			error = EROFS;
			continue;
		}
		// that data becomes part of the file no later than the name changes
		if (ap->a_tvp != NULL && vnode_isreg(ap->a_fvp))
			(void)ext4_data_convert(VTOE(ap->a_fvp));
		error = ext4_vnop_rename_impl(ap, excl);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	if (error == 0 && ap->a_tvp != NULL)
		ext4_free_when_unused(ap->a_tvp);
	return error;
}

static int
ext4_vnop_rename(struct vnop_rename_args *ap)
{
	return ext4_rename_common(ap, 0);
}

// renamex_np: RENAME_EXCL is a rename that may not replace anything, the swap and seclude modes are not supported
static int
ext4_vnop_renamex(struct vnop_renamex_args *ap)
{
	struct vnop_rename_args a = {
		.a_desc = &vnop_rename_desc,
		.a_fdvp = ap->a_fdvp, .a_fvp = ap->a_fvp, .a_fcnp = ap->a_fcnp,
		.a_tdvp = ap->a_tdvp, .a_tvp = ap->a_tvp, .a_tcnp = ap->a_tcnp,
		.a_context = ap->a_context,
	};

	if (ap->a_flags & ~VFS_RENAME_EXCL)
		return ENOTSUP;
	if ((ap->a_flags & VFS_RENAME_EXCL) && ap->a_tvp != NULL)
		return EEXIST;
	return ext4_rename_common(&a, (ap->a_flags & VFS_RENAME_EXCL) != 0);
}

static int
ext4_vnop_link(struct vnop_link_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_vp)->e_mount;
	int error, tries = 0;

	do {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ext4_vnop_link_impl(ap);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	return error;
}

static int
ext4_vnop_readdir(struct vnop_readdir_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_vp)->e_mount;
	int error;

	ext4_fs_lock(emp);
	error = ext4_vnop_readdir_impl(ap);
	ext4_fs_unlock(emp);
	return error;
}

static int
ext4_vnop_readlink(struct vnop_readlink_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4mount *emp = ep->e_mount;
	char fast[60], *buf;
	size_t len = 0;
	uint64_t size = ep->e_size;
	int error;

	// a fast symlink keeps its fixed target in the inode: copy it out with no lock and no I/O.
	// Only the plain case, no blocks and no xattr block, the rest goes the locked way
	if (vnode_islnk(ap->a_vp) && size < sizeof(fast) && le32(ep->e_raw.i_blocks_lo) == 0 &&
	    !ext4_inode_xattr_block(emp, &ep->e_raw)) {
		memcpy(fast, ep->e_raw.i_block, (size_t)size);
		if (le32(ep->e_raw.i_blocks_lo) == 0)
			return uiomove(fast, (int)size, ap->a_uio);
	}

	// copied out after the lock is gone: the program's page can need this file system to come in
	buf = (char *)_MALLOC(emp->em_blocksize, M_TEMP, M_WAITOK);
	if (buf == NULL)
		return ENOMEM;
	ext4_fs_lock(emp);
	error = ext4_vnop_readlink_impl(ap, buf, &len);
	ext4_fs_unlock(emp);
	if (!error)
		error = uiomove(buf, (int)len, ap->a_uio);
	_FREE(buf, M_TEMP);
	return error;
}

static int
ext4_vnop_pagein(struct vnop_pagein_args *ap)
{
	// cluster_pagein calls back into blockmap, which takes em_fs_lock itself
	VTOE(ap->a_vp)->e_mount->em_stats.pageins++;
	return ext4_vnop_pagein_impl(ap);
}

static int
ext4_vnop_pageout(struct vnop_pageout_args *ap)
{
	VTOE(ap->a_vp)->e_mount->em_stats.pageouts++;
	return ext4_vnop_pageout_impl(ap);
}

static int
ext4_vnop_blockmap(struct vnop_blockmap_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_vp)->e_mount;
	int error, tries = 0;

	do {
		ext4_fs_lock(emp);
		error = ext4_vnop_blockmap_impl(ap);
	} while (ext4_fs_unlock_retry(emp, error, &tries));
	return error;
}

static int
ext4_vnop_rmdir(struct vnop_rmdir_args *ap)
{
	struct ext4mount *emp = VTOE(ap->a_dvp)->e_mount;
	int error;

	ext4_fs_lock(emp);
	error = ext4_aborted(emp) ? EROFS : ext4_vnop_rmdir_impl(ap);
	ext4_fs_unlock(emp);
	return error;
}

// The caller holds the vnode. Dropping a use count now makes the VFS call VNOP_INACTIVE once every holder is gone,
// for a file nobody ever opened it would not
static void
ext4_free_when_unused(vnode_t vp)
{
	if (VTOE(vp)->e_pending_free && vnode_ref(vp) == 0)
		vnode_rele(vp);
}

static int
ext4_vnop_inactive(struct vnop_inactive_args *ap)
{
	ext4_free_deleted(ap->a_vp);
	return 0;
}

/*
 * Native extended attributes in Linux's user namespace, so Linux sees name N
 * as user.N. A name that is not stored here answers ENOTSUP, which sends xnu
 * to the AppleDouble fallback for that one attribute.
 */
static int
ext4_xattr_native(vnode_t vp, const char *name)
{
	if (name != NULL && strcmp(name, XATTR_RESOURCEFORK_NAME) == 0)
		return 0;
	return vnode_isreg(vp) || vnode_isdir(vp) || vnode_islnk(vp);
}

static int
ext4_vnop_getxattr(struct vnop_getxattr_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4mount *emp = ep->e_mount;
	size_t size = 0, cap = ap->a_uio ? (size_t)uio_resid(ap->a_uio) : 0;
	void *buf = NULL;
	int error;

	if (!ext4_xattr_native(ap->a_vp, ap->a_name))
		return ENOTSUP;
	if (cap > emp->em_blocksize)
		cap = emp->em_blocksize;
	if (ap->a_uio != NULL) {
		buf = _MALLOC(cap ? cap : 1, M_TEMP, M_WAITOK);
		if (buf == NULL)
			return ENOMEM;
	}
	ext4_fs_lock(emp);
	error = ext4_xattr_get(emp, ep->e_ino, EXT4_XATTR_INDEX_USER, ap->a_name, buf, cap, &size);
	ext4_fs_unlock_nocommit(emp);
	if (error == 0 && ap->a_uio != NULL)
		error = uiomove(buf, (int)size, ap->a_uio);
	if (error == 0 && ap->a_size != NULL)
		*ap->a_size = size;
	if (buf)
		_FREE(buf, M_TEMP);
	return error == ENOATTR ? ENOTSUP : error;
}

static int
ext4_vnop_setxattr(struct vnop_setxattr_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4mount *emp = ep->e_mount;
	size_t len = (size_t)uio_resid(ap->a_uio);
	void *buf;
	int error, tries = 0, options = ap->a_options & (XATTR_CREATE | XATTR_REPLACE);

	if (!ext4_xattr_native(ap->a_vp, ap->a_name) || len > emp->em_blocksize)
		return ENOTSUP;
	if (vfs_isrdonly(vnode_mount(ap->a_vp)))
		return EROFS;
	buf = _MALLOC(len ? len : 1, M_TEMP, M_WAITOK);
	if (buf == NULL)
		return ENOMEM;
	error = uiomove(buf, (int)len, ap->a_uio);
	if (error == 0) {
		ext4_fs_lock(emp);
		error = ext4_aborted(emp) ? EROFS : ep->e_freed ? ENOENT :
		    ext4_xattr_set(ep, EXT4_XATTR_INDEX_USER, ap->a_name, buf, len, options);
		while (ext4_fs_unlock_retry(emp, error, &tries)) {
			ext4_fs_lock(emp);
			// the failed try saw the old value and may have dropped it
			error = ext4_aborted(emp) ? EROFS : ep->e_freed ? ENOENT :
			    ext4_xattr_set(ep, EXT4_XATTR_INDEX_USER, ap->a_name, buf, len,
			    options & ~XATTR_REPLACE);
		}
	}
	_FREE(buf, M_TEMP);
	// no room here, or a replace of an attribute that may live in AppleDouble
	if (error == ENOSPC || (error == ENOATTR && (ap->a_options & XATTR_REPLACE)))
		return ENOTSUP;
	return error;
}

static int
ext4_vnop_removexattr(struct vnop_removexattr_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4mount *emp = ep->e_mount;
	int error;

	if (!ext4_xattr_native(ap->a_vp, ap->a_name))
		return ENOTSUP;
	if (vfs_isrdonly(vnode_mount(ap->a_vp)))
		return EROFS;
	ext4_fs_lock(emp);
	error = ext4_aborted(emp) ? EROFS : ep->e_freed ? ENOENT :
	    ext4_xattr_set(ep, EXT4_XATTR_INDEX_USER, ap->a_name, NULL, 0, 0);
	ext4_fs_unlock(emp);
	return error == ENOATTR ? ENOTSUP : error;
}

static int
ext4_vnop_listxattr(struct vnop_listxattr_args *ap)
{
	struct ext4node *ep = VTOE(ap->a_vp);
	struct ext4mount *emp = ep->e_mount;
	size_t len = 0, cap = ap->a_uio ? (size_t)uio_resid(ap->a_uio) : 0;
	char *buf = NULL;
	int error;

	if (!ext4_xattr_native(ap->a_vp, NULL))
		return ENOTSUP;
	// the names of one inode fit in its inode and one block
	if (cap > emp->em_blocksize + emp->em_inode_size)
		cap = emp->em_blocksize + emp->em_inode_size;
	if (ap->a_uio != NULL) {
		buf = _MALLOC(cap ? cap : 1, M_TEMP, M_WAITOK);
		if (buf == NULL)
			return ENOMEM;
	}
	ext4_fs_lock(emp);
	error = ext4_xattr_list(emp, ep->e_ino, EXT4_XATTR_INDEX_USER, buf, cap, &len);
	ext4_fs_unlock_nocommit(emp);
	if (error == 0 && ap->a_uio != NULL && len)
		error = uiomove(buf, (int)len, ap->a_uio);
	if (error == 0 && ap->a_size != NULL)
		*ap->a_size += len;
	if (buf)
		_FREE(buf, M_TEMP);
	// xnu then adds any names kept in an AppleDouble file
	return error ? error : ENOTSUP;
}

#define VOPFUNC int (*)(void *)

static const struct vnodeopv_entry_desc ext4_vnodeop_entries[] = {
	{ &vnop_default_desc,  (VOPFUNC)ext4_vnop_default },
	{ &vnop_lookup_desc,   (VOPFUNC)ext4_vnop_lookup },
	{ &vnop_create_desc,   (VOPFUNC)ext4_vnop_create },
	{ &vnop_mknod_desc,    (VOPFUNC)ext4_vnop_mknod },
	{ &vnop_mkdir_desc,    (VOPFUNC)ext4_vnop_mkdir },
	{ &vnop_open_desc,     (VOPFUNC)ext4_vnop_open },
	{ &vnop_close_desc,    (VOPFUNC)ext4_vnop_close },
	{ &vnop_getattr_desc,  (VOPFUNC)ext4_vnop_getattr },
	{ &vnop_setattr_desc,  (VOPFUNC)ext4_vnop_setattr },
	{ &vnop_read_desc,     (VOPFUNC)ext4_vnop_read },
	{ &vnop_write_desc,    (VOPFUNC)ext4_vnop_write },
	{ &vnop_remove_desc,   (VOPFUNC)ext4_vnop_remove },
	{ &vnop_rename_desc,   (VOPFUNC)ext4_vnop_rename },
	{ &vnop_renamex_desc,  (VOPFUNC)ext4_vnop_renamex },
	{ &vnop_symlink_desc,  (VOPFUNC)ext4_vnop_symlink },
	{ &vnop_link_desc,     (VOPFUNC)ext4_vnop_link },
	{ &vnop_readdir_desc,  (VOPFUNC)ext4_vnop_readdir },
	{ &vnop_readlink_desc, (VOPFUNC)ext4_vnop_readlink },
	{ &vnop_mmap_desc,     (VOPFUNC)ext4_vnop_mmap },
	{ &vnop_mnomap_desc,   (VOPFUNC)ext4_vnop_mnomap },
	{ &vnop_pagein_desc,   (VOPFUNC)ext4_vnop_pagein },
	{ &vnop_pageout_desc,  (VOPFUNC)ext4_vnop_pageout },
	{ &vnop_blockmap_desc, (VOPFUNC)ext4_vnop_blockmap },
	{ &vnop_strategy_desc, (VOPFUNC)ext4_vnop_strategy },
	{ &vnop_blktooff_desc, (VOPFUNC)ext4_vnop_blktooff },
	{ &vnop_offtoblk_desc, (VOPFUNC)ext4_vnop_offtoblk },
	{ &vnop_rmdir_desc,    (VOPFUNC)ext4_vnop_rmdir },
	{ &vnop_inactive_desc, (VOPFUNC)ext4_vnop_inactive },
	{ &vnop_fsync_desc,    (VOPFUNC)ext4_vnop_fsync },
	{ &vnop_ioctl_desc,    (VOPFUNC)ext4_vnop_ioctl },
	{ &vnop_reclaim_desc,  (VOPFUNC)ext4_vnop_reclaim },
	{ &vnop_pathconf_desc, (VOPFUNC)ext4_vnop_pathconf },
	{ &vnop_getxattr_desc,    (VOPFUNC)ext4_vnop_getxattr },
	{ &vnop_setxattr_desc,    (VOPFUNC)ext4_vnop_setxattr },
	{ &vnop_removexattr_desc, (VOPFUNC)ext4_vnop_removexattr },
	{ &vnop_listxattr_desc,   (VOPFUNC)ext4_vnop_listxattr },
	{ NULL, NULL }
};

struct vnodeopv_desc ext4_vnodeop_opv_desc = {
	&ext4_vnodeop_p, ext4_vnodeop_entries
};

// fifos and device nodes keep their inode here, their I/O goes to fifofs and specfs
int (**ext4_fifoop_p)(void *);

static const struct vnodeopv_entry_desc ext4_fifoop_entries[] = {
	{ &vnop_default_desc,  (VOPFUNC)vn_default_error },
	{ &vnop_lookup_desc,   (VOPFUNC)fifo_lookup },
	{ &vnop_create_desc,   (VOPFUNC)fifo_create },
	{ &vnop_mknod_desc,    (VOPFUNC)fifo_mknod },
	{ &vnop_open_desc,     (VOPFUNC)fifo_open },
	{ &vnop_close_desc,    (VOPFUNC)fifo_close },
	{ &vnop_getattr_desc,  (VOPFUNC)ext4_vnop_getattr },
	{ &vnop_setattr_desc,  (VOPFUNC)ext4_vnop_setattr },
	{ &vnop_read_desc,     (VOPFUNC)fifo_read },
	{ &vnop_write_desc,    (VOPFUNC)fifo_write },
	{ &vnop_ioctl_desc,    (VOPFUNC)fifo_ioctl },
	{ &vnop_select_desc,   (VOPFUNC)fifo_select },
	{ &vnop_revoke_desc,   (VOPFUNC)fifo_revoke },
	{ &vnop_mmap_desc,     (VOPFUNC)fifo_mmap },
	{ &vnop_fsync_desc,    (VOPFUNC)ext4_vnop_fsync },
	{ &vnop_remove_desc,   (VOPFUNC)fifo_remove },
	{ &vnop_link_desc,     (VOPFUNC)fifo_link },
	{ &vnop_rename_desc,   (VOPFUNC)fifo_rename },
	{ &vnop_mkdir_desc,    (VOPFUNC)fifo_mkdir },
	{ &vnop_rmdir_desc,    (VOPFUNC)fifo_rmdir },
	{ &vnop_symlink_desc,  (VOPFUNC)fifo_symlink },
	{ &vnop_readdir_desc,  (VOPFUNC)fifo_readdir },
	{ &vnop_readlink_desc, (VOPFUNC)fifo_readlink },
	{ &vnop_inactive_desc, (VOPFUNC)ext4_vnop_inactive },
	{ &vnop_reclaim_desc,  (VOPFUNC)ext4_vnop_reclaim },
	{ &vnop_strategy_desc, (VOPFUNC)fifo_strategy },
	{ &vnop_pathconf_desc, (VOPFUNC)fifo_pathconf },
	{ &vnop_advlock_desc,  (VOPFUNC)err_advlock },
	{ NULL, NULL }
};

struct vnodeopv_desc ext4_fifoop_opv_desc = {
	&ext4_fifoop_p, ext4_fifoop_entries
};

int (**ext4_specop_p)(void *);

static const struct vnodeopv_entry_desc ext4_specop_entries[] = {
	{ &vnop_default_desc,  (VOPFUNC)vn_default_error },
	{ &vnop_lookup_desc,   (VOPFUNC)spec_lookup },
	{ &vnop_create_desc,   (VOPFUNC)spec_create },
	{ &vnop_mknod_desc,    (VOPFUNC)spec_mknod },
	{ &vnop_open_desc,     (VOPFUNC)spec_open },
	{ &vnop_close_desc,    (VOPFUNC)spec_close },
	{ &vnop_getattr_desc,  (VOPFUNC)ext4_vnop_getattr },
	{ &vnop_setattr_desc,  (VOPFUNC)ext4_vnop_setattr },
	{ &vnop_read_desc,     (VOPFUNC)spec_read },
	{ &vnop_write_desc,    (VOPFUNC)spec_write },
	{ &vnop_ioctl_desc,    (VOPFUNC)spec_ioctl },
	{ &vnop_select_desc,   (VOPFUNC)spec_select },
	{ &vnop_revoke_desc,   (VOPFUNC)spec_revoke },
	{ &vnop_mmap_desc,     (VOPFUNC)spec_mmap },
	{ &vnop_fsync_desc,    (VOPFUNC)ext4_vnop_fsync },
	{ &vnop_remove_desc,   (VOPFUNC)spec_remove },
	{ &vnop_link_desc,     (VOPFUNC)spec_link },
	{ &vnop_rename_desc,   (VOPFUNC)spec_rename },
	{ &vnop_mkdir_desc,    (VOPFUNC)spec_mkdir },
	{ &vnop_rmdir_desc,    (VOPFUNC)spec_rmdir },
	{ &vnop_symlink_desc,  (VOPFUNC)spec_symlink },
	{ &vnop_readdir_desc,  (VOPFUNC)spec_readdir },
	{ &vnop_readlink_desc, (VOPFUNC)spec_readlink },
	{ &vnop_inactive_desc, (VOPFUNC)ext4_vnop_inactive },
	{ &vnop_reclaim_desc,  (VOPFUNC)ext4_vnop_reclaim },
	{ &vnop_strategy_desc, (VOPFUNC)spec_strategy },
	{ &vnop_pathconf_desc, (VOPFUNC)spec_pathconf },
	{ &vnop_advlock_desc,  (VOPFUNC)err_advlock },
	{ NULL, NULL }
};

struct vnodeopv_desc ext4_specop_opv_desc = {
	&ext4_specop_p, ext4_specop_entries
};
