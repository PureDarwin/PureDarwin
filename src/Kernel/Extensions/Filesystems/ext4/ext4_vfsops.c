// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * ext4_vfsops.c - VFS operations + kext entry for read-only ext4
 */
#include "ext4.h"
#include <sys/buf.h>
#include <sys/malloc.h>
#include <sys/disk.h>
#include <sys/fcntl.h>
#include <sys/kernel.h>
#include <sys/vnode.h>
#include <sys/ubc.h>
#include <mach/kmod.h>
#include <libkern/libkern.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOLib.h>
#include <string.h>

static vfstable_t ext4_vfsconf;

/*
 * Mount-wide metadata lock. See the em_fs_lock comment in ext4.h for the
 * recursion/deadlock rules. Unlocking the outermost hold hands a due journal
 * transaction to the committer, so a whole vnop's metadata writes stay one
 * atomic journal record.
 */
void
ext4_fs_lock_tagged(struct ext4mount *emp, const char *who)
{
	IORecursiveLock *l = (IORecursiveLock *)emp->em_fs_lock;
	int tries = 0;

	for (;;) {
		if (!IORecursiveLockTryLock(l))
			IORecursiveLockLock(l);
		emp->em_lock_depth++;
		if (emp->em_lock_depth != 1)
			return;
		emp->em_lock_owner = IOThreadSelf();
		emp->em_lock_owner_tag = who;
		emp->em_hold_freed = 0;
		emp->em_space_pinned = 0;
		// log nearly full: commit with the lock dropped so other vnops do not wait on the log write
		if (tries++ >= 2 || !ext4_jnl_room_low(emp))
			break;
		emp->em_lock_depth--;
		emp->em_lock_owner = NULL;
		emp->em_lock_owner_tag = NULL;
		IORecursiveLockUnlock(l);
		(void)ext4_jnl_commit(emp);
	}
	ext4_jnl_make_room(emp);
}

int
ext4_fs_lock_meta(struct ext4mount *emp, int try)
{
	IORecursiveLock *l = (IORecursiveLock *)emp->em_fs_lock;

	if (!IORecursiveLockTryLock(l)) {
		if (try)
			return 0;
		IORecursiveLockLock(l);
	}
	if (++emp->em_lock_depth == 1) {
		emp->em_lock_owner = IOThreadSelf();
		emp->em_lock_owner_tag = "journal";
		emp->em_hold_freed = 0;
		emp->em_space_pinned = 0;
	}
	return 1;
}

static void
ext4_fs_unlock_common(struct ext4mount *emp, int may_commit)
{
	int kick = 0;

	if (may_commit && emp->em_lock_depth == 1)
		kick = ext4_jnl_rotate_if_due(emp);
	emp->em_lock_depth--;
	if (emp->em_lock_depth == 0) {
		emp->em_lock_owner = NULL;
		emp->em_lock_owner_tag = NULL;
	}
	IORecursiveLockUnlock((IORecursiveLock *)emp->em_fs_lock);
	// the journal write runs unlocked so other vnops keep going meanwhile
	if (kick)
		ext4_jnl_kick(emp);
}

void
ext4_fs_unlock(struct ext4mount *emp)
{
	ext4_fs_unlock_common(emp, 1);
}

void
ext4_fs_unlock_nocommit(struct ext4mount *emp)
{
	ext4_fs_unlock_common(emp, 0);
}

// each round waits for a commit, more only help if other writers took what it gave back
#define EXT4_SPACE_TRIES 8

int
ext4_fs_unlock_retry(struct ext4mount *emp, int error, int *tries)
{
	int again = error == ENOSPC && emp->em_space_pinned && (*tries)++ < EXT4_SPACE_TRIES;

	ext4_fs_unlock(emp);
	if (again)
		(void)ext4_jnl_commit(emp);
	return again;
}

/* forward decls of the vfsops */
static int ext4_mount(struct mount *mp, vnode_t devvp, user_addr_t data,
    vfs_context_t ctx);
static int ext4_start(struct mount *mp, int flags, vfs_context_t ctx);
static int ext4_unmount(struct mount *mp, int mntflags, vfs_context_t ctx);
static int ext4_root(struct mount *mp, struct vnode **vpp, vfs_context_t ctx);
static int ext4_vfs_getattr(struct mount *mp, struct vfs_attr *fsap,
    vfs_context_t ctx);
static int ext4_sync(struct mount *mp, int waitfor, vfs_context_t ctx);
static int ext4_vfs_vget(struct mount *mp, ino64_t ino, struct vnode **vpp,
    vfs_context_t ctx);
static int ext4_vfs_init(struct vfsconf *vfsp);

struct vfsops ext4_vfsops = {
	.vfs_mount   = ext4_mount,
	.vfs_start   = ext4_start,
	.vfs_unmount = ext4_unmount,
	.vfs_root    = ext4_root,
	.vfs_getattr = ext4_vfs_getattr,
	.vfs_sync    = ext4_sync,
	.vfs_vget    = ext4_vfs_vget,
	.vfs_init    = ext4_vfs_init,
};

static int
ext4_vfs_init(__unused struct vfsconf *vfsp)
{
	return 0;
}

static int
ext4_mount(struct mount *mp, vnode_t devvp, __unused user_addr_t data,
    vfs_context_t ctx)
{
	struct ext4mount *emp;
	struct vfsstatfs *sfs;
	int error;

	if (vfs_isupdate(mp)) {
		struct ext4mount *cur = (struct ext4mount *)vfs_fsprivate(mp);
		uint32_t writable = 1;

		if (vfs_iswriteupgrade(mp) && cur != NULL && ext4_aborted(cur))
			return EROFS;
		if (vfs_iswriteupgrade(mp) && cur != NULL && cur->em_devvp != NULL) {
			(void)VNOP_IOCTL(cur->em_devvp, DKIOCISWRITABLE, (caddr_t)&writable, 0, ctx);
			if (!writable)
				return EROFS;
		}
		return 0;
	}
	if (devvp == NULLVP) {
		return EINVAL;
	}

	emp = (struct ext4mount *)_MALLOC(sizeof(*emp), M_TEMP, M_WAITOK | M_ZERO);
	if (emp == NULL)
		return ENOMEM;

	emp->em_mp    = mp;
	emp->em_devvp = devvp;
	emp->em_dev   = vnode_specrdev(devvp);

	emp->em_hash_lock = IOLockAlloc();
	if (emp->em_hash_lock == NULL) {
		error = ENOMEM;
		goto fail;
	}

	emp->em_alloc_lock = IOLockAlloc();
	if (emp->em_alloc_lock == NULL) {
		error = ENOMEM;
		goto fail;
	}

	emp->em_fs_lock = IORecursiveLockAlloc();
	if (emp->em_fs_lock == NULL) {
		error = ENOMEM;
		goto fail;
	}

	error = ext4_read_super(emp);
	if (error)
		goto fail;
	if (emp->em_feature_incompat & ~EXT4_INCOMPAT_SUPPORTED) {
		E4MSG("unsupported incompat features 0x%x, not mounting",
		    emp->em_feature_incompat & ~EXT4_INCOMPAT_SUPPORTED);
		error = ENOTSUP;
		goto fail;
	}
	int unknown_ro = (emp->em_feature_ro_compat & ~EXT4_RO_COMPAT_SUPPORTED) != 0;
	if (unknown_ro)
		E4LOG("unsupported ro_compat features 0x%x, mounting read-only",
		    emp->em_feature_ro_compat & ~EXT4_RO_COMPAT_SUPPORTED);

	/*
	 * Query the device's native sector size so ext4_blkread() can convert
	 * fs-block numbers into it explicitly, rather than trying to retag the
	 * vnode's block size via DKIOCSETBLOCKSIZE and hoping every future
	 * buf_meta_bread(devvp, fs_block, em_blocksize, ...) call gets
	 * interpreted in fs-block units as a result. That retag approach
	 * silently produced wrong byte offsets for every block read/write
	 * (misdirected inode/bitmap/data reads -> spurious checksum mismatches
	 * on perfectly intact data, e.g. "inode checksum mismatch ino=2488")
	 * whenever the ioctl's effect didn't propagate the way spec_strategy's
	 * DKR_GET_BYTE_START expected. Default to 512 (the near-universal disk
	 * sector size) if the query fails.
	 */
	emp->em_dev_bsize = 512;
	(void)VNOP_IOCTL(devvp, DKIOCGETBLOCKSIZE, (caddr_t)&emp->em_dev_bsize, FREAD, ctx);
	if (emp->em_dev_bsize == 0)
		emp->em_dev_bsize = 512;

	/* Locate the journal and replay it if the fs needs recovery. Must run
	 * before any other metadata is trusted (a needs-recovery fs has stale
	 * metadata on disk until the journal is applied). Non-fatal if the fs
	 * simply has no journal. */
	error = ext4_data_mount(emp);
	if (error)
		goto fail;
	ext4_flush_probe(emp);
	error = ext4_jnl_mount(emp);
	if (error) {
		E4MSG("journal mount/replay failed: %d", error);
		goto fail;
	}
	// the conversion has to be atomic with the inode, and cluster I/O works in pages: without a
	// journal or with blocks larger than a page new blocks are zeroed on the disk instead
	emp->em_unwritten = emp->em_jnl != NULL && emp->em_blocksize <= 4096;

	vfs_setfsprivate(mp, emp);
	/* The generic root mount object is born MNT_RDONLY|MNT_ROOTFS before
	 * ext4_mount() runs, so explicitly clear MNT_RDONLY here or VFS rejects
	 * open-for-write/create before our vnode operations can run. */
	vfs_setflags(mp, MNT_LOCAL);
	{
		/* Write-protected media (a flash partition driven read-only) stays read-only */
		uint32_t writable = 1;
		(void)VNOP_IOCTL(devvp, DKIOCISWRITABLE, (caddr_t)&writable, 0, ctx);
		// only the root is born read-only, any other mount keeps what mount -o asked for
		if (!writable || unknown_ro)
			vfs_setflags(mp, MNT_RDONLY);
		else if (vfs_flags(mp) & MNT_ROOTFS)
			vfs_clearflags(mp, MNT_RDONLY);
	}

	vfs_setlocklocal(mp);

	/* After journal replay, so the group descriptors read here are the
	 * recovered ones. Failure is not fatal: a stale bg_itable_unused only
	 * makes e2fsck misreport, it does not affect the mounted filesystem. */
	if (!vfs_isrdonly(mp)) {
		int rerr = ext4_repair_itable_unused(emp);
		if (rerr)
			E4LOG("bg_itable_unused repair failed: %d", rerr);
		// files unlinked while open when the system went down, freed now at mount
		ext4_fs_lock(emp);
		rerr = ext4_orphan_cleanup(emp);
		ext4_fs_unlock(emp);
		if (rerr)
			E4LOG("orphan cleanup failed: %d", rerr);
	} else if (emp->em_sb.s_last_orphan != 0) {
		E4LOG("read-only mount leaves orphan inodes from inode %u in place", le32(emp->em_sb.s_last_orphan));
	}

	/* fill in statfs */
	sfs = vfs_statfs(mp);
	sfs->f_bsize  = emp->em_blocksize;
	sfs->f_iosize = emp->em_blocksize;
	sfs->f_blocks = emp->em_blocks_count;
	sfs->f_bfree  = ext4_free_blocks_count(emp);
	sfs->f_bavail = ext4_free_blocks_count(emp);
	sfs->f_files  = emp->em_inodes_count;
	sfs->f_ffree  = le32(emp->em_sb.s_free_inodes_count);
	sfs->f_fsid.val[0] = (int32_t)emp->em_dev;
	sfs->f_fsid.val[1] = (int32_t)vfs_typenum(mp);
	strlcpy(sfs->f_fstypename, "ext4", sizeof(sfs->f_fstypename));

	ext4_jnl_start(emp);
	ext4_data_start(emp);
	E4LOG("mount ok, dev 0x%x", emp->em_dev);
	return 0;

fail:
	E4MSG("can't mount dev 0x%x: %d", emp->em_dev, error);
	ext4_data_unmount(emp);
	if (emp->em_fs_lock)
		IORecursiveLockFree((IORecursiveLock *)emp->em_fs_lock);
	if (emp->em_alloc_lock)
		IOLockFree((IOLock *)emp->em_alloc_lock);
	if (emp->em_hash_lock)
		IOLockFree((IOLock *)emp->em_hash_lock);
	_FREE(emp, M_TEMP);
	return error;
}

static int
ext4_start(__unused struct mount *mp, __unused int flags,
    __unused vfs_context_t ctx)
{
	return 0;
}

static int
ext4_unmount(struct mount *mp, int mntflags, vfs_context_t ctx)
{
	struct ext4mount *emp = VFSTOEXT4(mp);
	int flags = 0;
	int error;

	if (mntflags & MNT_FORCE)
		flags |= FORCECLOSE;

	error = vflush(mp, NULLVP, flags);
	if (error)
		return error;
	if (emp)
		ext4_data_stop(emp);

	/* Metadata/data writes go through buf_bwrite() synchronously, but
	 * that only guarantees the block reaches the device's own write-back
	 * cache, not stable storage. Without an explicit cache flush here,
	 * a VM power-off/reboot right after unmount can lose those blocks -
	 * seen as freshly-allocated extents reading back as all-zero
	 * ("bad extent magic 0x0") on the next boot. */
	if (emp && emp->em_devvp && !ext4_aborted(emp))
		(void)VNOP_IOCTL(emp->em_devvp, DKIOCSYNCHRONIZECACHE, NULL, FWRITE, ctx);

	if (emp) {
		E4LOG("unmount stats: reads=%llu writes=%llu pagein=%llu "
		    "pageout=%llu dir+=%llu dir-=%llu ablk=%llu fblk=%llu "
		    "aino=%llu fino=%llu csumfail=%llu dircheckfail=%llu "
		    "eio=%llu jcommit=%llu jreplay=%llu",
		    emp->em_stats.reads, emp->em_stats.writes,
		    emp->em_stats.pageins, emp->em_stats.pageouts,
		    emp->em_stats.dir_adds, emp->em_stats.dir_removes,
		    emp->em_stats.alloc_blocks, emp->em_stats.free_blocks,
		    emp->em_stats.alloc_inodes, emp->em_stats.free_inodes,
		    emp->em_stats.csum_fails, emp->em_stats.dir_check_fails,
		    emp->em_stats.eio_returns, emp->em_stats.jnl_commits,
		    emp->em_stats.jnl_replays);

		ext4_jnl_unmount(emp);
		ext4_data_unmount(emp);
		if (emp->em_group_meta)
			_FREE(emp->em_group_meta, M_TEMP);
		vfs_setfsprivate(mp, NULL);

		if (emp->em_fs_lock)
			IORecursiveLockFree((IORecursiveLock *)emp->em_fs_lock);

		if (emp->em_alloc_lock)
			IOLockFree((IOLock *)emp->em_alloc_lock);

		if (emp->em_hash_lock)
			IOLockFree((IOLock *)emp->em_hash_lock);

		_FREE(emp, M_TEMP);
	}
	return 0;
}

static int
ext4_root(struct mount *mp, struct vnode **vpp, __unused vfs_context_t ctx)
{
	struct ext4mount *emp = VFSTOEXT4(mp);

	return ext4_vget(emp, EXT4_ROOT_INO, NULLVP, vpp, NULL);
}

static int
ext4_vfs_vget(struct mount *mp, ino64_t ino, struct vnode **vpp,
    __unused vfs_context_t ctx)
{
	struct ext4mount *emp = VFSTOEXT4(mp);

	return ext4_vget(emp, (ino_t)ino, NULLVP, vpp, NULL);
}

static int
ext4_vfs_getattr(struct mount *mp, struct vfs_attr *fsap,
    __unused vfs_context_t ctx)
{
	struct ext4mount *emp = VFSTOEXT4(mp);

	VFSATTR_RETURN(fsap, f_objcount, emp->em_inodes_count);
	VFSATTR_RETURN(fsap, f_maxobjcount, emp->em_inodes_count);
	VFSATTR_RETURN(fsap, f_bsize, emp->em_blocksize);
	VFSATTR_RETURN(fsap, f_iosize, emp->em_blocksize);
	VFSATTR_RETURN(fsap, f_blocks, emp->em_blocks_count);
	VFSATTR_RETURN(fsap, f_bfree, ext4_free_blocks_count(emp));
	VFSATTR_RETURN(fsap, f_bavail, ext4_free_blocks_count(emp));
	VFSATTR_RETURN(fsap, f_bused, emp->em_blocks_count - ext4_free_blocks_count(emp));
	VFSATTR_RETURN(fsap, f_files, emp->em_inodes_count);
	VFSATTR_RETURN(fsap, f_ffree, le32(emp->em_sb.s_free_inodes_count));
	if (VFSATTR_IS_ACTIVE(fsap, f_capabilities)) {
		vol_capabilities_attr_t *cap = &fsap->f_capabilities;
		cap->capabilities[VOL_CAPABILITIES_FORMAT] =
		    VOL_CAP_FMT_SYMBOLICLINKS | VOL_CAP_FMT_HARDLINKS |
		    VOL_CAP_FMT_CASE_SENSITIVE;
		cap->valid[VOL_CAPABILITIES_FORMAT] =
		    VOL_CAP_FMT_SYMBOLICLINKS | VOL_CAP_FMT_HARDLINKS |
		    VOL_CAP_FMT_CASE_SENSITIVE | VOL_CAP_FMT_CASE_PRESERVING;
		// native xattrs need the ext_attr feature, without it everything lands in AppleDouble
		cap->capabilities[VOL_CAPABILITIES_INTERFACES] =
		    (le32(VFSTOEXT4(mp)->em_sb.s_feature_compat) & 0x0008u) ? VOL_CAP_INT_EXTENDED_ATTR : 0;
		cap->valid[VOL_CAPABILITIES_INTERFACES] = VOL_CAP_INT_EXTENDED_ATTR;
		cap->capabilities[VOL_CAPABILITIES_RESERVED1] = 0;
		cap->valid[VOL_CAPABILITIES_RESERVED1] = 0;
		cap->capabilities[VOL_CAPABILITIES_RESERVED2] = 0;
		cap->valid[VOL_CAPABILITIES_RESERVED2] = 0;
		VFSATTR_SET_SUPPORTED(fsap, f_capabilities);
	}
	return 0;
}

/*
 * How many files a sync writes back side by side. All of them at once can be thousands of writes, which a slow
 * disk takes minutes for. A journal commit or fsync waits behind them, and reads get no buffer: file data
 * shares one pool of them (alloc_io_buf).
 */
#define E4_SYNC_FILES 32

struct ext4_sync_args {
	int      waitfor;
	uint32_t next;
	vnode_t  vp[E4_SYNC_FILES];   // the files pushed last, held until their writes are done
};

static void
ext4_sync_finish(vnode_t vp)
{
	if (vp == NULLVP)
		return;
	(void)vnode_waitforwrites(vp, 0, 0, 0, "ext4_sync");
	(void)vnode_put(vp);
}

// write back the dirty cached pages of one file
static int
ext4_sync_callback(vnode_t vp, void *arg)
{
	struct ext4_sync_args *sa = (struct ext4_sync_args *)arg;
	uint32_t i = sa->next;

	if (!vnode_isreg(vp) || !ubc_pages_resident(vp))
		return VNODE_RETURNED;
	if (sa->waitfor == MNT_WAIT) {
		(void)ext4_data_push(vp);
		return VNODE_RETURNED;
	}
	ext4_sync_finish(sa->vp[i]);
	(void)ubc_msync(vp, 0, ubc_getsize(vp), NULL, UBC_PUSHDIRTY);
	sa->vp[i] = vp;
	sa->next = (i + 1) % E4_SYNC_FILES;
	return VNODE_CLAIMED;
}

static int
ext4_sync(struct mount *mp, int waitfor, vfs_context_t ctx)
{
	struct ext4mount *emp = VFSTOEXT4(mp);
	struct ext4_sync_args sa = { .waitfor = waitfor };
	uint32_t i;

	if (emp && ext4_aborted(emp))
		return 0;
	// file data first, so the journal commit below covers the metadata it caused
	(void)vnode_iterate(mp, 0, ext4_sync_callback, &sa);
	for (i = 0; i < E4_SYNC_FILES; i++)
		ext4_sync_finish(sa.vp[i]);
	if (emp) {
		// new data has to be there before the commit can take it in, also for a sync that waits for nothing else
		ext4_data_push_grown(emp, 0);
		/* periodic syncer: flush the batched journal txn too */
		(void)ext4_jnl_commit(emp);
	}
	if (emp && emp->em_devvp)
		(void)VNOP_IOCTL(emp->em_devvp, DKIOCSYNCHRONIZECACHE, NULL, FWRITE, ctx);

	return 0;
}

/* filesystem (de)registration
 *
 * Called from the ext4 IOService's start()/stop() (ext4_iokit.cpp) rather
 * than a bare kmod MAIN_FUNCTION: in the fileset kernel collection a pure-C
 * kext with only a kmod start routine is never actually started (nothing
 * triggers it), so the filesystem was never registered with vfs_fsadd and
 * every root mount attempt failed. hfs uses the same IOResources/IOBSD
 * personality trick to get its registration invoked; ext4 now mirrors it. */
int
ext4_vfs_register(void)
{
	struct vfs_fsentry vfe;
	struct vnodeopv_desc *opv[3];
	int error;

	if (ext4_vfsconf != NULL)
		return 0;   /* already registered */

	memset(&vfe, 0, sizeof(vfe));
	opv[0] = &ext4_vnodeop_opv_desc;
	opv[1] = &ext4_fifoop_opv_desc;
	opv[2] = &ext4_specop_opv_desc;

	vfe.vfe_vfsops   = &ext4_vfsops;
	vfe.vfe_vopcnt   = 3;
	vfe.vfe_opvdescs = opv;
	strlcpy(vfe.vfe_fsname, "ext4", sizeof(vfe.vfe_fsname));
	// VFS_TBLCANMOUNTROOT makes vfs_mountroot() try ext4, otherwise the root never reaches
	// ext4_mount. Local-volume args make mount(2) open the device for userspace mounts
	vfe.vfe_flags    = VFS_TBLTHREADSAFE | VFS_TBLFSNODELOCK |
	                   VFS_TBL64BITREADY | VFS_TBLNOTYPENUM |
	                   VFS_TBLLOCALVOL | VFS_TBLCANMOUNTROOT;

	error = vfs_fsadd(&vfe, &ext4_vfsconf);
	if (error) {
		E4LOG("vfs_fsadd failed: %d", error);
		return error;
	}
	E4LOG("registered ext4 filesystem");
	return 0;
}

int
ext4_vfs_unregister(void)
{
	if (ext4_vfsconf) {
		if (vfs_fsremove(ext4_vfsconf) != 0)
			return -1;
		ext4_vfsconf = NULL;
	}
	return 0;
}
