// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * ext4_data.c - file data that reached the disk before the metadata says so
 *
 * New blocks of a file are mapped as unwritten extents, which read as zeroes. Their data goes out
 * later, without em_fs_lock and in any order. When a write is done, cluster I/O calls
 * ext4_data_written(), which only notes the range: it runs on the I/O completion thread and may not
 * wait for em_fs_lock. Every commit first turns the noted ranges into written extents, inside the
 * transaction it is about to write, and flushes the device before its commit block. So a crash
 * never shows what the blocks held before.
 *
 * The size in the inode follows the data too, else a crash would leave files of the right size full of
 * zeroes. A write only changes e_size. ext4_data_push() writes the dirty pages out and, once they are on the
 * device, moves e_pushed up to the size the file had before. The next commit takes the size from there.
 * Blocks past e_pushed stay unwritten until then: written ones past the end are an error to e2fsck. A
 * thread pushes every file that has been growing for some seconds, so a crash costs no more than those.
 */
#include "ext4.h"
#include <sys/buf.h>
#include <sys/malloc.h>
#include <sys/errno.h>
#include <sys/ubc.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <IOKit/IOLocks.h>
#include <string.h>

struct ext4_range {
	struct ext4_range *next;
	uint32_t lblk, count;
};

// ranges kept for completions that get no memory: waiting for some there can deadlock with pageout
#define E4D_SPARE     1024
// this many ranges of one file wake the commit thread, a longer list only gets slower
#define E4D_MANY      512
#define E4D_AGE_US    5000000ull
#define E4D_PUSH_US   5000000ull
// files pushed side by side, more would only hold more vnodes
#define E4D_BATCH     32

int
ext4_data_mount(struct ext4mount *emp)
{
	uint32_t i;

	TAILQ_INIT(&emp->em_data_nodes);
	TAILQ_INIT(&emp->em_grown_nodes);
	emp->em_data_lock = IOLockAlloc();
	emp->em_push_lock = IOLockAlloc();
	if (emp->em_data_lock == NULL || emp->em_push_lock == NULL)
		return ENOMEM;
	for (i = 0; i < E4D_SPARE; i++) {
		struct ext4_range *r = (struct ext4_range *)_MALLOC(sizeof(*r), M_TEMP, M_WAITOK);

		if (r == NULL)
			return ENOMEM;
		r->next = emp->em_data_spare;
		emp->em_data_spare = r;
		emp->em_data_nspare++;
	}
	return 0;
}

void
ext4_data_unmount(struct ext4mount *emp)
{
	struct ext4_range *r;

	while ((r = emp->em_data_spare) != NULL) {
		emp->em_data_spare = r->next;
		_FREE(r, M_TEMP);
	}
	if (emp->em_data_lock != NULL)
		IOLockFree((IOLock *)emp->em_data_lock);
	if (emp->em_push_lock)
		IOLockFree((IOLock *)emp->em_push_lock);
}

// em_data_lock held: the next commit looks at ep
static void
e4d_list(struct ext4node *ep)
{
	struct ext4mount *emp = ep->e_mount;

	if (ep->e_data_listed)
		return;
	if (TAILQ_EMPTY(&emp->em_data_nodes))
		emp->em_data_first_us = ext4_now_us();
	TAILQ_INSERT_TAIL(&emp->em_data_nodes, ep, e_data_link);
	ep->e_data_listed = 1;
}

static void
e4d_ungrow(struct ext4node *ep)
{
	if (ep->e_grown)
		TAILQ_REMOVE(&ep->e_mount->em_grown_nodes, ep, e_grown_link);
	ep->e_grown = 0;
}

// em_data_lock held: r goes into ep's sorted list or into a range it touches, returns what the caller frees
static struct ext4_range *
e4d_add(struct ext4node *ep, struct ext4_range *r)
{
	struct ext4_range **pp = &ep->e_data, *p = NULL, *n, *spare = NULL;
	uint64_t end = (uint64_t)r->lblk + r->count;

	// most writes go on where the last one ended
	if (ep->e_data_last != NULL && ep->e_data_last->lblk <= r->lblk) {
		p = ep->e_data_last;
		pp = &p->next;
	}
	while ((n = *pp) != NULL && n->lblk <= r->lblk) {
		p = n;
		pp = &n->next;
	}
	if (p != NULL && (uint64_t)p->lblk + p->count >= r->lblk) {
		if (end > (uint64_t)p->lblk + p->count)
			p->count = (uint32_t)(end - p->lblk);
		spare = r;
		r = p;
	} else {
		r->next = n;
		*pp = r;
		ep->e_data_n++;
		if (n == NULL)
			ep->e_data_last = r;
	}
	// it may reach the ranges after it now
	end = (uint64_t)r->lblk + r->count;
	while ((n = r->next) != NULL && n->lblk <= end) {
		if ((uint64_t)n->lblk + n->count > end)
			end = (uint64_t)n->lblk + n->count;
		r->count = (uint32_t)(end - r->lblk);
		r->next = n->next;
		if (ep->e_data_last == n)
			ep->e_data_last = r;
		ep->e_data_n--;
		n->next = spare;
		spare = n;
	}
	return spare;
}

static void
e4d_unlist(struct ext4node *ep)
{
	if (ep->e_data_listed)
		TAILQ_REMOVE(&ep->e_mount->em_data_nodes, ep, e_data_link);
	ep->e_data_listed = 0;
}

static void
e4d_free(struct ext4_range *r)
{
	while (r != NULL) {
		struct ext4_range *n = r->next;

		_FREE(r, M_TEMP);
		r = n;
	}
}

// cluster I/O callback: a write of file data is on the device, bp covers all of it
int
ext4_data_written(buf_t bp, void *arg)
{
	struct ext4node *ep = (struct ext4node *)arg;
	struct ext4mount *emp = ep->e_mount;
	uint32_t bs = emp->em_blocksize, count = buf_count(bp);
	struct ext4_range *r, *spare;
	int many;

	// cluster_write also reads, the rest of a page it changes in part
	if ((buf_flags(bp) & B_READ) || !ep->e_unwritten || count == 0)
		return 0;
	r = (struct ext4_range *)_MALLOC(sizeof(*r), M_TEMP, M_NOWAIT);
	IOLockLock((IOLock *)emp->em_data_lock);
	if (r == NULL && (r = emp->em_data_spare) != NULL) {
		emp->em_data_spare = r->next;
		emp->em_data_nspare--;
	}
	if (r == NULL) {
		// never seen, but losing the note would lose the data
		IOLockUnlock((IOLock *)emp->em_data_lock);
		r = (struct ext4_range *)_MALLOC(sizeof(*r), M_TEMP, M_WAITOK);
		IOLockLock((IOLock *)emp->em_data_lock);
	}
	// cluster I/O counts in 4096 byte units and in whole blocks, see IO_NODIRECT in ext4_vnop_write_impl
	r->next = NULL;
	r->lblk = (uint32_t)((uint64_t)buf_lblkno(bp) * 4096 / bs);
	r->count = (count + bs - 1) / bs;
	spare = e4d_add(ep, r);
	e4d_list(ep);
	many = ep->e_data_n == E4D_MANY && spare == NULL;
	if (many)
		emp->em_data_first_us = 0;
	IOLockUnlock((IOLock *)emp->em_data_lock);
	e4d_free(spare);
	if (many)
		ext4_jnl_wake(emp);
	return 0;
}

// caller holds em_fs_lock, nothing of its vnop is logged yet or the vnop is complete: the data of
// ep that is on the disk becomes part of the file, in the open transaction, and its size follows
int
ext4_data_convert(struct ext4node *ep)
{
	struct ext4mount *emp = ep->e_mount;
	struct ext4_range *list, **pp, *r, *spare;
	uint32_t bs = emp->em_blocksize;
	uint64_t size = ext4_raw_size(&ep->e_raw), limit, good;
	int error = 0, changed = 0, was = emp->em_converting;

	if (!ep->e_unwritten && !ep->e_grown && !ep->e_data_listed)
		return 0;
	emp->em_converting = 1;
	IOLockLock((IOLock *)emp->em_data_lock);
	e4d_unlist(ep);
	good = ep->e_pushed > size ? ep->e_pushed : size;
	limit = (good + bs - 1) / bs;
	// what lies past the new end stays noted until a push has reached it
	list = ep->e_data;
	ep->e_data_last = NULL;
	for (pp = &ep->e_data; (r = *pp) != NULL && (r->lblk < limit || ep->e_freed); pp = &r->next) {
		ep->e_data_n--;
	}
	*pp = NULL;
	if (pp == &ep->e_data)
		list = NULL;
	ep->e_data = r;
	for (; r != NULL; r = r->next)
		ep->e_data_last = r;
	if (ep->e_freed)
		e4d_ungrow(ep);
	IOLockUnlock((IOLock *)emp->em_data_lock);
	while ((r = list) != NULL && !ep->e_freed) {
		uint64_t end = (uint64_t)r->lblk + r->count;
		uint32_t lblk = r->lblk, count = (uint32_t)((end < limit ? end : limit) - lblk);

		error = ext4_inode_convert(emp, ep->e_ino, &ep->e_raw, &lblk, &count, &changed);
		if (error) {
			r->lblk = lblk;
			r->count = (uint32_t)(end - lblk);
			if (good > (uint64_t)lblk * bs)
				good = (uint64_t)lblk * bs;
			break;
		}
		list = r->next;
		if (end > limit) {
			// the last one: its rest is past the end
			r->lblk = (uint32_t)limit;
			r->count = (uint32_t)(end - limit);
			r->next = NULL;
			IOLockLock((IOLock *)emp->em_data_lock);
			spare = e4d_add(ep, r);
			IOLockUnlock((IOLock *)emp->em_data_lock);
			e4d_free(spare);
		} else {
			_FREE(r, M_TEMP);
		}
	}
	if (ep->e_freed) {
		emp->em_converting = was;
		e4d_free(list);
		return 0;
	}
	if (good > size) {
		ext4_set_raw_size(&ep->e_raw, good);
		changed = 1;
	}
	if (changed) {
		int werr = ext4_write_inode(emp, ep->e_ino, &ep->e_raw);

		if (error == 0)
			error = werr;
	}
	emp->em_converting = was;
	while ((r = list) != NULL) {
		list = r->next;
		r->next = NULL;
		IOLockLock((IOLock *)emp->em_data_lock);
		spare = e4d_add(ep, r);
		IOLockUnlock((IOLock *)emp->em_data_lock);
		e4d_free(spare);
	}
	IOLockLock((IOLock *)emp->em_data_lock);
	if (error)
		e4d_list(ep);
	else if (ext4_raw_size(&ep->e_raw) >= ep->e_size)
		e4d_ungrow(ep);
	IOLockUnlock((IOLock *)emp->em_data_lock);
	if (error != EAGAIN)
		ep->e_data_error = error;
	if (error && error != EAGAIN)
		E4LOG("inode %llu: written data could not be added to the file: %d",
		    (unsigned long long)ep->e_ino, error);
	return error;
}

// caller holds em_fs_lock: a write made ep longer than its inode says
void
ext4_data_grown(struct ext4node *ep)
{
	struct ext4mount *emp = ep->e_mount;

	IOLockLock((IOLock *)emp->em_data_lock);
	if (!ep->e_grown) {
		ep->e_grown = 1;
		ep->e_grown_us = ext4_now_us();
		TAILQ_INSERT_TAIL(&emp->em_grown_nodes, ep, e_grown_link);
	}
	IOLockUnlock((IOLock *)emp->em_data_lock);
}

// e_size was just cut to size: a push that began before says nothing about what comes after it
void
ext4_data_cut(struct ext4node *ep, uint64_t size)
{
	struct ext4mount *emp = ep->e_mount;

	IOLockLock((IOLock *)emp->em_data_lock);
	ep->e_cuts++;
	if (ep->e_pushed > size)
		ep->e_pushed = size;
	IOLockUnlock((IOLock *)emp->em_data_lock);
}

// not under em_fs_lock: the dirty pages of a file to the disk, and whether they got there. The size of
// the file follows with the next commit
int
ext4_data_push(vnode_t vp)
{
	struct ext4node *ep = VTOE(vp);
	struct ext4mount *emp = ep->e_mount;
	off_t pages = ubc_getsize(vp);
	uint64_t size;
	uint32_t cuts;
	int error = 0;

	IOLockLock((IOLock *)emp->em_data_lock);
	cuts = ep->e_cuts;
	IOLockUnlock((IOLock *)emp->em_data_lock);
	IOLockLock((IOLock *)ep->e_lock);
	size = ep->e_size;
	IOLockUnlock((IOLock *)ep->e_lock);
	// ubc_msync calls an empty range an error
	if (pages > 0 && ubc_pages_resident(vp))
		error = ubc_msync(vp, 0, pages, NULL, UBC_PUSHDIRTY | UBC_SYNC);
	if (error)
		return error;
	IOLockLock((IOLock *)emp->em_data_lock);
	if (ep->e_cuts == cuts && size > ep->e_pushed)
		ep->e_pushed = size;
	if (ep->e_grown)
		e4d_list(ep);
	IOLockUnlock((IOLock *)emp->em_data_lock);
	return 0;
}

// wait until a file whose vnode is going away has its data on the disk and its size in the open transaction.
// Only a push changes e_grown_us, so with em_push_lock held it tells ep from a later file at the same address
static void
e4d_wait_gone(struct ext4mount *emp, struct ext4node *gone, uint64_t grown_us)
{
	struct ext4node *ep;

	IOLockLock((IOLock *)emp->em_data_lock);
	for (;;) {
		uint64_t deadline;

		TAILQ_FOREACH(ep, &emp->em_grown_nodes, e_grown_link)
			if (ep == gone && ep->e_grown_us == grown_us)
				break;
		if (ep == NULL || ext4_aborted(emp))
			break;
		clock_interval_to_deadline(1, NSEC_PER_SEC, &deadline);
		(void)IOLockSleepDeadline((IOLock *)emp->em_data_lock, &emp->em_grown_nodes, deadline, THREAD_UNINT);
	}
	IOLockUnlock((IOLock *)emp->em_data_lock);
}

// not under em_fs_lock: push the files that have been growing for age_us, 0 is for a sync and misses none
void
ext4_data_push_grown(struct ext4mount *emp, uint64_t age_us)
{
	struct { vnode_t vp; uint32_t vid; struct ext4node *ep; } v[E4D_BATCH];
	struct ext4node *ep;
	uint64_t now;
	uint32_t left = 0, i, n;

	// another push may have taken files off the front without being done with them
	IOLockLock((IOLock *)emp->em_push_lock);
	now = ext4_now_us();
	IOLockLock((IOLock *)emp->em_data_lock);
	TAILQ_FOREACH(ep, &emp->em_grown_nodes, e_grown_link)
		left++;
	IOLockUnlock((IOLock *)emp->em_data_lock);
	while (left > 0 && !ext4_aborted(emp)) {
		n = 0;
		IOLockLock((IOLock *)emp->em_data_lock);
		// a node leaves the list before its vnode goes away
		while (n < E4D_BATCH && left > 0 && (ep = TAILQ_FIRST(&emp->em_grown_nodes)) != NULL &&
		    now - ep->e_grown_us >= age_us) {
			TAILQ_REMOVE(&emp->em_grown_nodes, ep, e_grown_link);
			TAILQ_INSERT_TAIL(&emp->em_grown_nodes, ep, e_grown_link);
			ep->e_grown_us = now;
			v[n].ep = ep;
			v[n].vp = ep->e_vp;
			v[n].vid = vnode_vid(ep->e_vp);
			n++;
			left--;
		}
		IOLockUnlock((IOLock *)emp->em_data_lock);
		if (n == 0)
			break;
		// start them all, then wait for each
		for (i = 0; i < n; i++) {
			if (vnode_getwithvid(v[i].vp, v[i].vid) != 0)
				v[i].vp = NULLVP;
			else if (ubc_getsize(v[i].vp) > 0 && ubc_pages_resident(v[i].vp))
				(void)ubc_msync(v[i].vp, 0, ubc_getsize(v[i].vp), NULL, UBC_PUSHDIRTY);
		}
		for (i = 0; i < n; i++) {
			if (v[i].vp == NULLVP) {
				if (age_us == 0)
					e4d_wait_gone(emp, v[i].ep, now);
				continue;
			}
			(void)ext4_data_push(v[i].vp);
			(void)vnode_put(v[i].vp);
		}
		ext4_data_commit_soon(emp);
	}
	IOLockUnlock((IOLock *)emp->em_push_lock);
}

// apart from the commit thread: a slow disk takes long for the data, and commits must not wait for it
static void
e4d_thread(void *arg, wait_result_t wr)
{
	struct ext4mount *emp = (struct ext4mount *)arg;

	(void)wr;
	IOLockLock((IOLock *)emp->em_data_lock);
	while (!emp->em_push_exit) {
		uint64_t deadline;

		clock_interval_to_deadline(1, NSEC_PER_SEC, &deadline);
		(void)IOLockSleepDeadline((IOLock *)emp->em_data_lock, &emp->em_push_exit, deadline, THREAD_UNINT);
		if (emp->em_push_exit)
			break;
		IOLockUnlock((IOLock *)emp->em_data_lock);
		ext4_data_push_grown(emp, E4D_PUSH_US);
		IOLockLock((IOLock *)emp->em_data_lock);
	}
	emp->em_push_thread = 0;
	IOLockWakeup((IOLock *)emp->em_data_lock, &emp->em_push_thread, false);
	IOLockUnlock((IOLock *)emp->em_data_lock);
	thread_terminate(current_thread());
}

void
ext4_data_start(struct ext4mount *emp)
{
	thread_t thr;

	if (!emp->em_unwritten)
		return;
	emp->em_push_thread = 1;
	if (kernel_thread_start(e4d_thread, emp, &thr) == KERN_SUCCESS)
		thread_deallocate(thr);
	else
		emp->em_push_thread = 0;
}

void
ext4_data_stop(struct ext4mount *emp)
{
	IOLockLock((IOLock *)emp->em_data_lock);
	emp->em_push_exit = 1;
	IOLockWakeup((IOLock *)emp->em_data_lock, &emp->em_push_exit, false);
	while (emp->em_push_thread)
		IOLockSleep((IOLock *)emp->em_data_lock, &emp->em_push_thread, THREAD_UNINT);
	IOLockUnlock((IOLock *)emp->em_data_lock);
}

// the same for every file. EAGAIN if the transaction is full, commit it and call again
int
ext4_data_convert_all(struct ext4mount *emp)
{
	struct ext4node *ep;
	struct ext4_range *r;
	uint32_t n = 0;
	int error = 0;

	if (!emp->em_unwritten)
		return 0;
	IOLockLock((IOLock *)emp->em_data_lock);
	TAILQ_FOREACH(ep, &emp->em_data_nodes, e_data_link)
		n++;
	IOLockUnlock((IOLock *)emp->em_data_lock);
	// a node stays while em_fs_lock is held (ext4_data_reclaim), one that failed goes to the end
	while (n-- > 0 && error != EAGAIN) {
		IOLockLock((IOLock *)emp->em_data_lock);
		ep = TAILQ_FIRST(&emp->em_data_nodes);
		IOLockUnlock((IOLock *)emp->em_data_lock);
		if (ep == NULL)
			break;
		error = ext4_data_convert(ep);
	}
	IOLockLock((IOLock *)emp->em_data_lock);
	if (!TAILQ_EMPTY(&emp->em_data_nodes))
		emp->em_data_first_us = ext4_now_us();
	IOLockUnlock((IOLock *)emp->em_data_lock);
	// refill what completions without memory have used
	while (emp->em_data_nspare < E4D_SPARE && (r = (struct ext4_range *)_MALLOC(sizeof(*r), M_TEMP, M_NOWAIT)) != NULL) {
		IOLockLock((IOLock *)emp->em_data_lock);
		r->next = emp->em_data_spare;
		emp->em_data_spare = r;
		emp->em_data_nspare++;
		IOLockUnlock((IOLock *)emp->em_data_lock);
	}
	return error == EAGAIN ? EAGAIN : 0;
}

// 1 if noted data has waited for a commit as long as a transaction may (racy hint)
int
ext4_data_due(struct ext4mount *emp)
{
	return emp->em_unwritten && !TAILQ_EMPTY(&emp->em_data_nodes) &&
	    ext4_now_us() - emp->em_data_first_us >= E4D_AGE_US;
}

// don't let noted data wait for its age
void
ext4_data_commit_soon(struct ext4mount *emp)
{
	IOLockLock((IOLock *)emp->em_data_lock);
	emp->em_data_first_us = 0;
	IOLockUnlock((IOLock *)emp->em_data_lock);
	ext4_jnl_wake(emp);
}

// caller holds em_fs_lock: 1 if lblk is on the disk but still unwritten in the file, *run blocks from it on
int
ext4_data_pending(struct ext4node *ep, uint32_t lblk, uint32_t *run)
{
	struct ext4_range *r;
	int hit = 0;

	IOLockLock((IOLock *)ep->e_mount->em_data_lock);
	for (r = ep->e_data; r != NULL && r->lblk <= lblk; r = r->next) {
		if (lblk - r->lblk < r->count) {
			hit = 1;
			if (*run > r->count - (lblk - r->lblk))
				*run = r->count - (lblk - r->lblk);
			break;
		}
	}
	if (!hit && r != NULL && *run > r->lblk - lblk)
		*run = r->lblk - lblk;
	IOLockUnlock((IOLock *)ep->e_mount->em_data_lock);
	return hit;
}

// caller holds em_fs_lock: blocks from keep on leave the file, their notes must not meet new ones
void
ext4_data_forget(struct ext4node *ep, uint64_t keep)
{
	struct ext4mount *emp = ep->e_mount;
	struct ext4_range **pp, *r, *cut;

	if (!ep->e_unwritten)
		return;
	IOLockLock((IOLock *)emp->em_data_lock);
	ep->e_data_last = NULL;
	for (pp = &ep->e_data; (r = *pp) != NULL && r->lblk < keep; pp = &r->next) {
		if ((uint64_t)r->lblk + r->count > keep)
			r->count = (uint32_t)(keep - r->lblk);
		ep->e_data_last = r;
	}
	cut = r;
	*pp = NULL;
	for (; r != NULL; r = r->next)
		ep->e_data_n--;
	if (ep->e_data == NULL)
		e4d_unlist(ep);
	IOLockUnlock((IOLock *)emp->em_data_lock);
	e4d_free(cut);
}

// the node goes away, all its I/O is done
void
ext4_data_reclaim(struct ext4node *ep)
{
	struct ext4mount *emp = ep->e_mount;
	int error, tries = 0;

	// a push can list a node that a commit is just done with, it must not be freed on the list
	if (!ep->e_unwritten && !ep->e_grown && !ep->e_data_listed)
		return;
	// no page is left that could still bring data, so the size is final
	IOLockLock((IOLock *)emp->em_data_lock);
	ep->e_pushed = ep->e_size;
	IOLockUnlock((IOLock *)emp->em_data_lock);
	for (;;) {
		ext4_fs_lock(emp);
		error = ext4_data_convert(ep);
		if ((error != EAGAIN && error != ENOSPC) || tries++ == 8)
			break;
		ext4_fs_unlock(emp);
		// makes room in the log and gives back blocks freed lately
		(void)ext4_jnl_commit(emp);
	}
	if (error && !ep->e_freed)
		E4LOG("inode %llu: data lost, error %d", (unsigned long long)ep->e_ino, error);
	ext4_data_forget(ep, 0);
	IOLockLock((IOLock *)emp->em_data_lock);
	e4d_unlist(ep);
	e4d_ungrow(ep);
	IOLockWakeup((IOLock *)emp->em_data_lock, &emp->em_grown_nodes, false);
	IOLockUnlock((IOLock *)emp->em_data_lock);
	ext4_fs_unlock(emp);
}
