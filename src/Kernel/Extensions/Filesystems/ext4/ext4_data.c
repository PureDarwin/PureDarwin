// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * ext4_data.c - file data that reached the disk before the metadata says so
 *
 * New blocks of a file are mapped as unwritten extents, which read as zeroes. Their data goes out
 * later, without em_fs_lock and in any order. When a write is done, cluster I/O calls
 * ext4_data_written(), which only notes the range: it runs on the I/O completion thread and may not
 * wait for em_fs_lock. Every commit first turns the noted ranges into written extents, inside the
 * transaction it is about to write, and flushes the device before its commit block. So a crash
 * shows the data or zeroes, never what the blocks held before.
 */
#include "ext4.h"
#include <sys/buf.h>
#include <sys/malloc.h>
#include <sys/errno.h>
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

int
ext4_data_mount(struct ext4mount *emp)
{
	uint32_t i;

	TAILQ_INIT(&emp->em_data_nodes);
	emp->em_data_lock = IOLockAlloc();
	if (emp->em_data_lock == NULL)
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
}

// em_data_lock held: r goes into ep's sorted list or into a range it touches, returns what the caller frees
static struct ext4_range *
e4d_add(struct ext4node *ep, struct ext4_range *r)
{
	struct ext4mount *emp = ep->e_mount;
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
	if (!ep->e_data_listed) {
		if (TAILQ_EMPTY(&emp->em_data_nodes))
			emp->em_data_first_us = ext4_now_us();
		TAILQ_INSERT_TAIL(&emp->em_data_nodes, ep, e_data_link);
		ep->e_data_listed = 1;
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
// ep that is on the disk becomes part of the file, in the open transaction
int
ext4_data_convert(struct ext4node *ep)
{
	struct ext4mount *emp = ep->e_mount;
	struct ext4_range *list, *r, *spare;
	int error = 0, changed = 0, was = emp->em_converting;

	if (!ep->e_unwritten)
		return 0;
	emp->em_converting = 1;
	IOLockLock((IOLock *)emp->em_data_lock);
	list = ep->e_data;
	ep->e_data = ep->e_data_last = NULL;
	ep->e_data_n = 0;
	e4d_unlist(ep);
	IOLockUnlock((IOLock *)emp->em_data_lock);
	while ((r = list) != NULL && !ep->e_freed) {
		error = ext4_inode_convert(emp, ep->e_ino, &ep->e_raw, &r->lblk, &r->count, &changed);
		if (error)
			break;
		list = r->next;
		_FREE(r, M_TEMP);
	}
	if (changed) {
		int werr = ext4_write_inode(emp, ep->e_ino, &ep->e_raw);

		if (error == 0)
			error = werr;
	}
	emp->em_converting = was;
	if (ep->e_freed) {
		e4d_free(list);
		return 0;
	}
	while ((r = list) != NULL) {
		list = r->next;
		r->next = NULL;
		IOLockLock((IOLock *)emp->em_data_lock);
		spare = e4d_add(ep, r);
		IOLockUnlock((IOLock *)emp->em_data_lock);
		e4d_free(spare);
	}
	if (error != EAGAIN)
		ep->e_data_error = error;
	if (error && error != EAGAIN)
		E4LOG("inode %llu: written data could not be added to the file: %d",
		    (unsigned long long)ep->e_ino, error);
	return error;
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

	if (!ep->e_unwritten)
		return;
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
	ext4_fs_unlock(emp);
}
