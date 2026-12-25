// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * ext4_jbd.c - JBD2 journal: replay on mount, write-ahead commit per vnop.
 */
#include "ext4.h"
#include <sys/buf.h>
#include <sys/malloc.h>
#include <sys/disk.h>
#include <sys/fcntl.h>
#include <sys/vnode.h>
#include <sys/errno.h>
#include <sys/kernel.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOLib.h>
#include <string.h>

#define JBD2_MAGIC              0xc03b3998u

#define JBD2_DESCRIPTOR_BLOCK   1
#define JBD2_COMMIT_BLOCK       2
#define JBD2_SUPERBLOCK_V1      3
#define JBD2_SUPERBLOCK_V2      4
#define JBD2_REVOKE_BLOCK       5

#define JBD2_FEATURE_INCOMPAT_REVOKE       0x00000001
#define JBD2_FEATURE_INCOMPAT_64BIT        0x00000002
#define JBD2_FEATURE_INCOMPAT_ASYNC_COMMIT 0x00000004
#define JBD2_FEATURE_INCOMPAT_CSUM_V2      0x00000008
#define JBD2_FEATURE_INCOMPAT_CSUM_V3      0x00000010
#define JBD2_FEATURE_INCOMPAT_FAST_COMMIT  0x00000020

#define JBD2_FLAG_ESCAPE    1
#define JBD2_FLAG_SAME_UUID 2
#define JBD2_FLAG_DELETED   4
#define JBD2_FLAG_LAST_TAG  8

#define be32(x) OSSwapBigToHostInt32(x)
#define be16(x) OSSwapBigToHostInt16(x)
#define to_be32(x) OSSwapHostToBigInt32(x)
#define to_be64(x) OSSwapHostToBigInt64(x)

struct jbd2_header {
	uint32_t h_magic;
	uint32_t h_blocktype;
	uint32_t h_sequence;
} __attribute__((packed));

struct jbd2_superblock {
	struct jbd2_header s_header;
	uint32_t s_blocksize;
	uint32_t s_maxlen;
	uint32_t s_first;
	uint32_t s_sequence;
	uint32_t s_start;
	uint32_t s_errno;
	uint32_t s_feature_compat;
	uint32_t s_feature_incompat;
	uint32_t s_feature_ro_compat;
	uint8_t  s_uuid[16];
	uint32_t s_nr_users;
	uint32_t s_dynsuper;
	uint32_t s_max_transaction;
	uint32_t s_max_trans_data;
	uint8_t  s_checksum_type;
	uint8_t  s_padding2[3];
	uint32_t s_num_fc_blks;
	uint32_t s_head;
	uint32_t s_padding[40];
	uint32_t s_checksum;
	uint8_t  s_users[16 * 48];
} __attribute__((packed));

struct jbd2_block_tag3 {
	uint32_t t_blocknr;
	uint32_t t_flags;
	uint32_t t_blocknr_high;
	uint32_t t_checksum;
} __attribute__((packed));

struct jbd2_block_tag {
	uint32_t t_blocknr;
	uint16_t t_checksum;
	uint16_t t_flags;
	/* uint32_t t_blocknr_high follows if 64BIT */
} __attribute__((packed));

struct jbd2_commit_header {
	struct jbd2_header h_header;
	uint8_t  h_chksum_type;
	uint8_t  h_chksum_size;
	uint8_t  h_padding[2];
	uint32_t h_chksum[8];
	uint64_t h_commit_sec;
	uint32_t h_commit_nsec;
} __attribute__((packed));

struct jbd2_revoke_header {
	struct jbd2_header r_header;
	uint32_t r_count;
} __attribute__((packed));

/* one deferred metadata block in a transaction */
struct e4j_txblk {
	uint64_t pblk;
	char    *data;          /* em_blocksize bytes */
};

/* Blocks freed by a transaction: free in the bitmap already, but the disk still has them in use until that
 * transaction is committed, so nobody may write to them. One bitmap per group with such blocks. */
struct e4j_pins {
	uint8_t **map;          /* by group, NULL when the group has none */
	uint64_t  n;
};

/* Open txn j_tx (under em_fs_lock) and committing txn j_ctx, written without em_fs_lock and immutable until
 * cleared. Lock order em_fs_lock -> j_cmtx -> j_ctx_lock; the committer never takes em_fs_lock or a cached buf. */
struct e4jnl {
	struct ext4_inode j_inode;   /* journal inode (s_journal_inum) */
	ino_t     j_ino;
	uint32_t  j_maxlen;          /* journal length in fs blocks */
	uint32_t  j_first;           /* first log block (usually 1) */
	uint32_t  j_sequence;        /* next on-disk sequence (j_cmtx) */
	uint32_t  j_features;        /* jsb s_feature_incompat */
	uint32_t  j_csum_seed;       /* crc32c(~0, jsb uuid) */
	int       j_csum3;           /* CSUM_V3 in effect */
	uint64_t *j_map;             /* journal lblk -> fs pblk (j_maxlen entries) */
	char     *j_sb;              /* in-core journal superblock (j_cmtx) */
	uint32_t  j_sb_start;        /* jsb (start,seq) last written to disk */
	uint32_t  j_sb_seq;
	int       j_sb_unflushed;    /* that jsb write may still sit in the device cache */
	uint32_t  j_errno;           /* s_errno another system left, until the superblock has it */
	uint32_t  j_tx_limit;        /* most blocks one txn can hold in the log */
	/* open transaction (em_fs_lock) */
	struct e4j_txblk *j_tx;
	uint32_t  j_tx_count, j_tx_cap;
	uint64_t  j_tx_first_us;     /* microuptime when the txn opened */
	/* committing transaction (membership under j_ctx_lock) */
	struct e4j_txblk *j_ctx;
	uint32_t  j_ctx_count, j_ctx_cap;
	uint64_t  j_last_tid;        /* tid given to the last rotated txn */
	uint64_t  j_ctx_tid;         /* tid of j_ctx */
	uint64_t  j_done_tid;        /* every tid <= this is on disk */
	/* freed blocks, changed under em_fs_lock and j_ctx_lock but for j_cpins, which the committer empties */
	struct e4j_pins j_pins;      /* by the open txn */
	struct e4j_pins j_cpins;     /* by the committing one */
	int       j_ctx_partial;     /* j_ctx ends inside a vnop that freed blocks, they stay pinned with its rest */
	IOLock   *j_ctx_lock;
	IOLock   *j_cmtx;            /* serialises commits */
	/* commit thread: vnops only wake it, so no syscall pays for a commit it did not ask for */
	IOLock   *j_kick_lock;       /* leaf lock for the three flags below */
	int       j_kick, j_exit, j_exited;
	int       j_has_thread;
};

static int e4j_write_jsb(struct ext4mount *emp, struct e4jnl *j,
    uint32_t start, uint32_t sequence);

int
ext4_flush_device(struct ext4mount *emp)
{
	// vfs_context_create is public KPI, vfs_context_current is not exported on macOS
	vfs_context_t ctx = vfs_context_create(NULL);
	int error;

	error = VNOP_IOCTL(emp->em_devvp, DKIOCSYNCHRONIZECACHE, NULL, FWRITE, ctx);
	vfs_context_rele(ctx);
	return emp->em_noflush ? 0 : error;
}

// the first flush of a mount tells whether the device knows how to: without a cache many do not
void
ext4_flush_probe(struct ext4mount *emp)
{
	int error;

	emp->em_noflush = 0;
	error = ext4_flush_device(emp);
	if (error) {
		emp->em_noflush = 1;
		E4LOG("the device can't flush its write cache (%d), going on without", error);
	}
}

/* Journal and checkpoint I/O on private bufs, outside the devvp buffer cache.
 * Writes are queued, then sorted and issued as one buf per run of adjacent blocks, so a commit is a
 * few large device commands instead of one 4 KiB command per block. Every caller waits for the whole
 * batch (and flushes) before the next ordering step, so reordering inside a batch is safe. */
#define E4J_IO_QUEUE   256    /* blocks queued before the batch is issued */
#define E4J_IO_RUN     128    /* most blocks in one buf, 512 KiB at 4 KiB blocks */

struct e4j_ioent {
	uint64_t pblk;
	char    *data;
	char    *own;             /* scratch block freed when its I/O is done */
};

/* the queue lives on the heap, kernel stacks are small */
struct e4j_ioq {
	struct e4j_ioent ent[E4J_IO_QUEUE];
	buf_t            bp[E4J_IO_QUEUE];
	char            *run[E4J_IO_QUEUE];
};

struct e4j_io {
	struct e4j_ioq *q;        /* allocated on first use, freed by e4j_io_wait */
	int    n;
	int    error;
};

static int
e4j_io_issue(struct ext4mount *emp, uint64_t pblk, char *data, uint32_t nblk, int rd, buf_t *out)
{
	daddr64_t devblk = (daddr64_t)(pblk *
	    ((uint64_t)emp->em_blocksize / emp->em_dev_bsize));
	buf_t bp;

	bp = buf_alloc(emp->em_devvp);
	if (bp == NULL)
		return ENOMEM;
	buf_setblkno(bp, devblk);
	buf_setlblkno(bp, devblk);
	buf_setcount(bp, nblk * emp->em_blocksize);
	buf_setsize(bp, nblk * emp->em_blocksize);
	buf_setdataptr(bp, (uintptr_t)data);
	if (rd)
		buf_setflags(bp, B_READ);
	else
		vnode_startwrite(emp->em_devvp);
	(void)VNOP_STRATEGY(bp);   /* failures complete through biodone */
	*out = bp;
	return 0;
}

// issue every queued write, one buf per run of adjacent blocks, and wait for all of them
static void
e4j_io_flush(struct ext4mount *emp, struct e4j_io *io)
{
	struct e4j_ioq *q = io->q;
	uint32_t bs = emp->em_blocksize;
	int nb = 0, i, k;

	if (q == NULL || io->n == 0)
		return;
	/* insertion sort by block: the log is mostly in order already */
	for (i = 1; i < io->n; i++) {
		struct e4j_ioent t = q->ent[i];
		for (k = i; k > 0 && q->ent[k - 1].pblk > t.pblk; k--)
			q->ent[k] = q->ent[k - 1];
		q->ent[k] = t;
	}
	for (i = 0; i < io->n; ) {
		int run = 1, e;
		char *data;

		while (i + run < io->n && run < E4J_IO_RUN &&
		    q->ent[i + run].pblk == q->ent[i].pblk + (uint64_t)run)
			run++;
		data = q->ent[i].data;
		q->run[nb] = NULL;
		if (run > 1) {
			char *big = (char *)_MALLOC((size_t)run * bs, M_TEMP, M_WAITOK);
			if (big == NULL) {
				run = 1;
			} else {
				for (k = 0; k < run; k++)
					memcpy(big + (size_t)k * bs, q->ent[i + k].data, bs);
				data = big;
				q->run[nb] = big;
			}
		}
		e = e4j_io_issue(emp, q->ent[i].pblk, data, (uint32_t)run, 0, &q->bp[nb]);
		if (e != 0) {
			if (io->error == 0)
				io->error = e;
			if (q->run[nb] != NULL)
				_FREE(q->run[nb], M_TEMP);
		} else {
			nb++;
		}
		i += run;
	}
	for (i = 0; i < nb; i++) {
		int e = buf_biowait(q->bp[i]);
		if (e != 0 && io->error == 0)
			io->error = e;
		buf_free(q->bp[i]);
		if (q->run[i] != NULL)
			_FREE(q->run[i], M_TEMP);
	}
	for (i = 0; i < io->n; i++)
		if (q->ent[i].own != NULL)
			_FREE(q->ent[i].own, M_TEMP);
	io->n = 0;
}

static int
e4j_io_wait(struct ext4mount *emp, struct e4j_io *io)
{
	e4j_io_flush(emp, io);
	if (io->q != NULL)
		_FREE(io->q, M_TEMP);
	io->q = NULL;
	return io->error;
}

// queue one block write, data must stay valid until e4j_io_wait
static void
e4j_io_start(struct ext4mount *emp, struct e4j_io *io, uint64_t pblk,
    char *data, char *own)
{
	if (io->q == NULL)
		io->q = (struct e4j_ioq *)_MALLOC(sizeof(*io->q), M_TEMP, M_WAITOK);
	if (io->q == NULL) {
		/* no queue: this one block goes out alone */
		buf_t bp;
		int e = e4j_io_issue(emp, pblk, data, 1, 0, &bp);
		if (e == 0) {
			e = buf_biowait(bp);
			buf_free(bp);
		}
		if (e != 0 && io->error == 0)
			io->error = e;
		if (own != NULL)
			_FREE(own, M_TEMP);
		return;
	}
	if (io->n == E4J_IO_QUEUE)
		e4j_io_flush(emp, io);
	io->q->ent[io->n].pblk = pblk;
	io->q->ent[io->n].data = data;
	io->q->ent[io->n].own = own;
	io->n++;
}

/* one block read, synchronous */
static int
e4j_io_read(struct ext4mount *emp, uint64_t pblk, char *out)
{
	buf_t bp;
	int e = e4j_io_issue(emp, pblk, out, 1, 1, &bp);

	if (e != 0)
		return e;
	e = buf_biowait(bp);
	buf_free(bp);
	return e;
}

/* Read one journal block (journal-file logical block jlblk). */
static int
e4j_read(struct ext4mount *emp, struct e4jnl *j, uint32_t jlblk, char *out)
{
	if (jlblk >= j->j_maxlen || j->j_map[jlblk] == 0)
		return EIO;
	return e4j_io_read(emp, j->j_map[jlblk], out);
}

// queue a journal block write; own (may be NULL) is freed after the I/O
static int
e4j_write(struct ext4mount *emp, struct e4jnl *j, struct e4j_io *io,
    uint32_t jlblk, char *data, char *own)
{
	if (jlblk >= j->j_maxlen || j->j_map[jlblk] == 0) {
		if (own != NULL)
			_FREE(own, M_TEMP);
		return EIO;
	}
	e4j_io_start(emp, io, j->j_map[jlblk], data, own);
	return 0;
}

static int
e4j_write_fs_block(struct ext4mount *emp, uint64_t pblk, const char *data)
{
	buf_t bp = NULL;
	int error;

	error = ext4_blkread(emp, pblk, &bp);
	if (error)
		return error;
	memcpy((char *)buf_dataptr(bp), data, emp->em_blocksize);
	// synchronous: the jsb that marks the journal clean goes out on a private buf after these
	return buf_bwrite(bp);
}

struct e4j_revoke {
	uint64_t blocknr;
	uint32_t seq;
};

#define E4J_MAX_REVOKES 1024

static int
e4j_tag_size(const struct e4jnl *j)
{
	if (j->j_csum3)
		return (int)sizeof(struct jbd2_block_tag3);
	if (j->j_features & JBD2_FEATURE_INCOMPAT_64BIT)
		return (int)sizeof(struct jbd2_block_tag) + 4;
	return (int)sizeof(struct jbd2_block_tag);
}

/* Parse one tag at `p`; returns blocknr/flags. */
static void
e4j_parse_tag(const struct e4jnl *j, const char *p, uint64_t *blocknr,
    uint32_t *flags)
{
	if (j->j_csum3) {
		const struct jbd2_block_tag3 *t = (const void *)p;
		*blocknr = be32(t->t_blocknr) |
		    ((uint64_t)be32(t->t_blocknr_high) << 32);
		*flags = be32(t->t_flags);
	} else {
		const struct jbd2_block_tag *t = (const void *)p;
		*blocknr = be32(t->t_blocknr);
		if (j->j_features & JBD2_FEATURE_INCOMPAT_64BIT)
			*blocknr |= ((uint64_t)be32(*(const uint32_t *)
			    (p + sizeof(*t))) << 32);
		*flags = be16(t->t_flags);
	}
}

static uint32_t
e4j_wrap(const struct e4jnl *j, uint32_t blk)
{
	if (blk >= j->j_maxlen)
		blk = j->j_first + (blk - j->j_maxlen);
	return blk;
}

/*
 * Replay the journal. Standard three-pass structure (scan/revoke/replay),
 * simplified: revoke table is a flat array.
 */
static int
e4j_replay(struct ext4mount *emp, struct e4jnl *j, uint32_t start,
    uint32_t first_seq)
{
	uint32_t bs = emp->em_blocksize;
	char *blk = NULL, *data = NULL;
	struct e4j_revoke *revokes = NULL;
	uint32_t nrevokes = 0;
	uint32_t seq, blkno, end_seq;
	int pass, error = 0;
	uint32_t replayed = 0;
	int io = 0;

	blk = (char *)_MALLOC(bs, M_TEMP, M_WAITOK);
	data = (char *)_MALLOC(bs, M_TEMP, M_WAITOK);
	revokes = (struct e4j_revoke *)_MALLOC(
	    sizeof(*revokes) * E4J_MAX_REVOKES, M_TEMP, M_WAITOK | M_ZERO);
	if (!blk || !data || !revokes) {
		error = ENOMEM;
		goto out;
	}

	end_seq = first_seq;

	/* pass 0: scan to find the last complete transaction (end_seq).
	 * pass 1: collect revoke records.
	 * pass 2: apply data blocks of transactions < end_seq. */
	for (pass = 0; pass < 3; pass++) {
		seq = first_seq;
		blkno = start;

		for (;;) {
			struct jbd2_header *h;
			uint32_t btype, hseq;

			if (pass != 0 && seq >= end_seq)
				break;
			io = e4j_read(emp, j, blkno, blk);
			if (io)
				goto scan_done;
			h = (struct jbd2_header *)blk;
			if (be32(h->h_magic) != JBD2_MAGIC)
				goto scan_done;
			btype = be32(h->h_blocktype);
			hseq = be32(h->h_sequence);
			if (hseq != seq)
				goto scan_done;

			if (btype == JBD2_DESCRIPTOR_BLOCK) {
				/* walk tags; data blocks follow the descriptor */
				uint32_t limit = bs - (j->j_csum3 ? 4 : 0);
				uint32_t p = sizeof(struct jbd2_header);
				uint32_t dblk = e4j_wrap(j, blkno + 1);
				int tagsz = e4j_tag_size(j);

				while (p + (uint32_t)tagsz <= limit) {
					uint64_t tgt = 0;
					uint32_t flags = 0;

					e4j_parse_tag(j, blk + p, &tgt, &flags);
					p += tagsz;
					if (!(flags & JBD2_FLAG_SAME_UUID))
						p += 16;

					if (pass == 2) {
						uint32_t r;
						int revoked = 0;

						for (r = 0; r < nrevokes; r++) {
							if (revokes[r].blocknr == tgt &&
							    revokes[r].seq >= seq) {
								revoked = 1;
								break;
							}
						}
						if (!revoked) {
							io = e4j_read(emp, j, dblk, data);
							if (io)
								goto scan_done;
							if (flags & JBD2_FLAG_ESCAPE) {
								uint32_t m = to_be32(JBD2_MAGIC);
								memcpy(data, &m, 4);
							}
							io = e4j_write_fs_block(emp, tgt, data);
							if (io)
								goto scan_done;
							replayed++;
						}
					}
					dblk = e4j_wrap(j, dblk + 1);
					if (flags & JBD2_FLAG_LAST_TAG)
						break;
				}
				blkno = dblk;
			} else if (btype == JBD2_COMMIT_BLOCK) {
				seq++;
				if (pass == 0)
					end_seq = seq;
				blkno = e4j_wrap(j, blkno + 1);
			} else if (btype == JBD2_REVOKE_BLOCK) {
				if (pass == 1) {
					struct jbd2_revoke_header *rh =
					    (struct jbd2_revoke_header *)blk;
					uint32_t count = be32(rh->r_count);
					uint32_t p = sizeof(*rh);
					int w = (j->j_features &
					    (JBD2_FEATURE_INCOMPAT_64BIT)) ? 8 : 4;

					if (count > bs)
						count = bs;
					while (p + (uint32_t)w <= count &&
					    nrevokes < E4J_MAX_REVOKES) {
						uint64_t rb;
						if (w == 8)
							rb = OSSwapBigToHostInt64(
							    *(uint64_t *)(blk + p));
						else
							rb = be32(*(uint32_t *)(blk + p));
						revokes[nrevokes].blocknr = rb;
						revokes[nrevokes].seq = seq;
						nrevokes++;
						p += w;
					}
				}
				blkno = e4j_wrap(j, blkno + 1);
			} else {
				goto scan_done;
			}
		}
scan_done:
		// a scan ends at the first block that is not of the log, but the log must not be
		// marked clean after an I/O error, the next mount may get further
		if (io) {
			error = io;
			goto out;
		}
	}

	if (end_seq > first_seq) {
		E4LOG("journal replay: %u block(s) from txn %u..%u",
		    replayed, first_seq, end_seq - 1);
		emp->em_stats.jnl_replays = replayed;
	}

	/* Mark journal clean past everything we replayed, once that is stable. */
	error = ext4_flush_device(emp);
	if (error == 0)
		error = e4j_write_jsb(emp, j, 0, end_seq + 1);
	if (error == 0)
		error = ext4_flush_device(emp);
	j->j_sequence = end_seq + 1;

out:
	if (blk)
		_FREE(blk, M_TEMP);
	if (data)
		_FREE(data, M_TEMP);
	if (revokes)
		_FREE(revokes, M_TEMP);
	return error;
}

// write the in-core jsb with a new (start, sequence) and wait for it
static int
e4j_write_jsb(struct ext4mount *emp, struct e4jnl *j, uint32_t start,
    uint32_t sequence)
{
	struct e4j_io io = { .q = NULL, .n = 0, .error = 0 };
	struct jbd2_superblock *sb = (struct jbd2_superblock *)j->j_sb;
	char *blk;
	int error;

	sb->s_start = to_be32(start);
	sb->s_sequence = to_be32(sequence);
	sb->s_errno = to_be32(j->j_errno);
	if (j->j_features &
	    (JBD2_FEATURE_INCOMPAT_CSUM_V2 | JBD2_FEATURE_INCOMPAT_CSUM_V3)) {
		sb->s_checksum = 0;
		sb->s_checksum = to_be32(ext4_crc32c(~0u, sb, sizeof(*sb)));
	}
	blk = (char *)_MALLOC(emp->em_blocksize, M_TEMP, M_WAITOK);
	if (blk == NULL)
		return ENOMEM;
	memcpy(blk, j->j_sb, emp->em_blocksize);
	error = e4j_write(emp, j, &io, 0, blk, blk);
	if (error == 0)
		error = e4j_io_wait(emp, &io);
	if (error == 0) {
		j->j_sb_start = start;
		j->j_sb_seq = sequence;
	}
	j->j_sb_unflushed = 1;
	return error;
}

/*
 * The journal can't be written any more: from here on nothing is, the disk stays at the last good
 * commit and the next mount replays that. What memory holds of the open and the failed transaction
 * stays there, so reads go on seeing the files as they were.
 * The error flags of the superblocks stay clear: the log has all it takes to repair the disk, and with
 * a flag set e2fsck no longer trusts the orphan list and wants a manual run for files that were open.
 */
static void
e4j_abort(struct ext4mount *emp, int error, const char *what)
{
	__atomic_store_n(&emp->em_aborted, 1, __ATOMIC_RELEASE);
	E4LOG("dev 0x%x: %s failed (%d), the file system takes no more writes until it is mounted again",
	    emp->em_dev, what, error);
}

static int e4j_commit_ctx(struct ext4mount *emp, struct e4jnl *j);

// the commit thread: writes each rotated txn, never holds em_fs_lock
static void
e4j_thread(void *arg, wait_result_t wr)
{
	struct ext4mount *emp = (struct ext4mount *)arg;
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	(void)wr;
	for (;;) {
		uint64_t deadline;

		IOLockLock(j->j_kick_lock);
		// a kick, or once a second to commit a txn that aged while no vnop came to rotate it
		clock_interval_to_deadline(1, NSEC_PER_SEC, &deadline);
		if (!j->j_kick && !j->j_exit)
			(void)IOLockSleepDeadline(j->j_kick_lock, &j->j_kick, deadline, THREAD_UNINT);
		if (j->j_exit) {
			j->j_exited = 1;
			IOLockWakeup(j->j_kick_lock, &j->j_exited, false);
			IOLockUnlock(j->j_kick_lock);
			break;
		}
		j->j_kick = 0;
		IOLockUnlock(j->j_kick_lock);
		// only if the lock is free: a holder rotates a due txn itself when it unlocks
		if ((j->j_tx_count != 0 || ext4_data_due(emp)) && j->j_ctx_count == 0 && ext4_fs_lock_meta(emp, 1)) {
			(void)ext4_jnl_rotate_if_due(emp);
			ext4_fs_unlock_nocommit(emp);
		}
		IOLockLock(j->j_cmtx);
		(void)e4j_commit_ctx(emp, j);
		IOLockUnlock(j->j_cmtx);
	}
	thread_terminate(current_thread());
}

static int
e4j_pins_init(struct ext4mount *emp, struct e4j_pins *p)
{
	p->map = (uint8_t **)_MALLOC(sizeof(*p->map) * emp->em_groups_count, M_TEMP, M_WAITOK | M_ZERO);
	return p->map != NULL ? 0 : ENOMEM;
}

static void
e4j_pins_clear(struct ext4mount *emp, struct e4j_pins *p)
{
	uint32_t g;

	for (g = 0; p->n != 0 && g < emp->em_groups_count; g++) {
		if (p->map[g] != NULL)
			_FREE(p->map[g], M_TEMP);
		p->map[g] = NULL;
	}
	p->n = 0;
}

// a block is in one set only: it can't be freed again before it was allocated again
static void
e4j_pins_move(struct ext4mount *emp, struct e4j_pins *to, struct e4j_pins *from)
{
	uint32_t g, i;

	for (g = 0; from->n != 0 && g < emp->em_groups_count; g++) {
		if (from->map[g] == NULL)
			continue;
		if (to->map[g] == NULL) {
			to->map[g] = from->map[g];
		} else {
			for (i = 0; i < emp->em_blocksize; i++)
				to->map[g][i] |= from->map[g][i];
			_FREE(from->map[g], M_TEMP);
		}
		from->map[g] = NULL;
	}
	to->n += from->n;
	from->n = 0;
}

static void
e4j_pins_free(struct ext4mount *emp, struct e4j_pins *p)
{
	uint32_t g;

	if (p->map == NULL)
		return;
	for (g = 0; g < emp->em_groups_count; g++)
		if (p->map[g] != NULL)
			_FREE(p->map[g], M_TEMP);
	_FREE(p->map, M_TEMP);
}

static void
e4j_free(struct ext4mount *emp, struct e4jnl *j)
{
	e4j_pins_free(emp, &j->j_pins);
	e4j_pins_free(emp, &j->j_cpins);
	if (j->j_map)
		_FREE(j->j_map, M_TEMP);
	if (j->j_sb)
		_FREE(j->j_sb, M_TEMP);
	if (j->j_tx)
		_FREE(j->j_tx, M_TEMP);
	if (j->j_ctx)
		_FREE(j->j_ctx, M_TEMP);
	if (j->j_ctx_lock)
		IOLockFree(j->j_ctx_lock);
	if (j->j_cmtx)
		IOLockFree(j->j_cmtx);
	if (j->j_kick_lock)
		IOLockFree(j->j_kick_lock);
	_FREE(j, M_TEMP);
}

int
ext4_jnl_mount(struct ext4mount *emp)
{
	struct e4jnl *j = NULL;
	struct jbd2_superblock *jsb;
	uint32_t jnl_ino = le32(emp->em_sb.s_journal_inum);
	uint64_t jsize;
	uint32_t i;
	char *blk = NULL;
	int error;

	emp->em_jnl = NULL;
	if (jnl_ino == 0) {
		E4LOG("no journal (s_journal_inum=0)");
		return 0;
	}

	j = (struct e4jnl *)_MALLOC(sizeof(*j), M_TEMP, M_WAITOK | M_ZERO);
	if (j == NULL)
		return ENOMEM;
	j->j_ino = jnl_ino;

	error = ext4_read_inode(emp, jnl_ino, &j->j_inode);
	if (error) {
		E4MSG("journal inode %u unreadable: %d", jnl_ino, error);
		goto fail;
	}
	jsize = le32(j->j_inode.i_size_lo) |
	    ((uint64_t)le32(j->j_inode.i_size_high) << 32);
	j->j_maxlen = (uint32_t)(jsize / emp->em_blocksize);
	if (j->j_maxlen < 8) {
		E4MSG("journal too small (%u blocks)", j->j_maxlen);
		error = EINVAL;
		goto fail;
	}

	/* Build the journal-lblk -> fs-pblk map once. */
	j->j_map = (uint64_t *)_MALLOC(sizeof(uint64_t) * j->j_maxlen, M_TEMP,
	    M_WAITOK | M_ZERO);
	if (j->j_map == NULL) {
		error = ENOMEM;
		goto fail;
	}
	for (i = 0; i < j->j_maxlen; i++) {
		uint64_t pblk = 0;
		error = ext4_bmap(emp, jnl_ino, &j->j_inode, i, &pblk);
		if (error || pblk == 0) {
			E4MSG("journal lblk %u unmapped (err %d)", i, error);
			error = error ? error : EIO;
			goto fail;
		}
		j->j_map[i] = pblk;
	}

	blk = (char *)_MALLOC(emp->em_blocksize, M_TEMP, M_WAITOK);
	if (blk == NULL) {
		error = ENOMEM;
		goto fail;
	}
	error = e4j_read(emp, j, 0, blk);
	if (error)
		goto fail;
	j->j_sb = blk;
	blk = NULL;
	jsb = (struct jbd2_superblock *)j->j_sb;
	if (be32(jsb->s_header.h_magic) != JBD2_MAGIC ||
	    (be32(jsb->s_header.h_blocktype) != JBD2_SUPERBLOCK_V1 &&
	     be32(jsb->s_header.h_blocktype) != JBD2_SUPERBLOCK_V2)) {
		E4MSG("bad journal superblock (magic 0x%x type %u)",
		    be32(jsb->s_header.h_magic), be32(jsb->s_header.h_blocktype));
		error = EINVAL;
		goto fail;
	}
	if (be32(jsb->s_blocksize) != emp->em_blocksize) {
		E4MSG("journal blocksize %u != fs blocksize %u",
		    be32(jsb->s_blocksize), emp->em_blocksize);
		error = EINVAL;
		goto fail;
	}
	if (be32(jsb->s_maxlen) < j->j_maxlen)
		j->j_maxlen = be32(jsb->s_maxlen);
	j->j_first = be32(jsb->s_first);
	if (j->j_first == 0)
		j->j_first = 1;
	j->j_sequence = be32(jsb->s_sequence);
	if (j->j_sequence == 0)
		j->j_sequence = 1;
	j->j_features = be32(jsb->s_feature_incompat);
	j->j_csum3 = (j->j_features & JBD2_FEATURE_INCOMPAT_CSUM_V3) != 0;
	j->j_csum_seed = ext4_crc32c(~0u, jsb->s_uuid, sizeof(jsb->s_uuid));

	if (j->j_features & JBD2_FEATURE_INCOMPAT_FAST_COMMIT) {
		E4MSG("journal has fast-commit blocks; not supported");
		error = EINVAL;
		goto fail;
	}

	E4LOG("journal: ino=%u len=%u first=%u seq=%u features=0x%x csum3=%d",
	    jnl_ino, j->j_maxlen, j->j_first, j->j_sequence, j->j_features,
	    j->j_csum3);

	j->j_errno = be32(jsb->s_errno);
	if (be32(jsb->s_start) != 0) {
		E4MSG("journal dirty (start=%u seq=%u): replaying",
		    be32(jsb->s_start), j->j_sequence);
		emp->em_jnl = j;   /* replay uses e4j_* helpers */
		error = e4j_replay(emp, j, be32(jsb->s_start), j->j_sequence);
		emp->em_jnl = NULL;
		if (error) {
			E4MSG("journal replay failed: %d", error);
			goto fail;
		}
		// the superblock read before replay is stale: counts and the orphan list head come from the replayed one
		error = ext4_read_super(emp);
		if (error)
			goto fail;
	}

	/* the largest txn whose descriptors, data and commit block fit the log */
	{
		uint32_t per = (emp->em_blocksize - sizeof(struct jbd2_header) - 16 -
		    (j->j_csum3 ? 4 : 0)) / (uint32_t)e4j_tag_size(j);
		uint32_t usable = j->j_maxlen - j->j_first - 1;

		j->j_tx_limit = usable - (usable + per) / (per + 1) - 1;
	}
#ifdef E4J_TX_LIMIT_TEST
	j->j_tx_limit = E4J_TX_LIMIT_TEST;   // the crash harness forces the journal-full path
#endif
	j->j_tx_cap = j->j_ctx_cap = 64;
	j->j_tx = (struct e4j_txblk *)_MALLOC(sizeof(*j->j_tx) * j->j_tx_cap,
	    M_TEMP, M_WAITOK | M_ZERO);
	j->j_ctx = (struct e4j_txblk *)_MALLOC(sizeof(*j->j_ctx) * j->j_ctx_cap,
	    M_TEMP, M_WAITOK | M_ZERO);
	j->j_ctx_lock = IOLockAlloc();
	j->j_cmtx = IOLockAlloc();
	j->j_kick_lock = IOLockAlloc();
	if (!j->j_tx || !j->j_ctx || !j->j_ctx_lock || !j->j_cmtx || !j->j_kick_lock ||
	    e4j_pins_init(emp, &j->j_pins) || e4j_pins_init(emp, &j->j_cpins)) {
		error = ENOMEM;
		goto fail;
	}

	/* Mark the fs "journal in use" the way real ext4 does: the RECOVER
	 * incompat flag tells e2fsck/other implementations to run journal
	 * recovery before touching anything. Set while mounted rw (em_jnl is
	 * still NULL here so this write-throughs, unjournaled); cleared by a
	 * clean unmount. */
	emp->em_sb.s_feature_incompat =
	    le32(le32(emp->em_sb.s_feature_incompat) | EXT4_FEATURE_INCOMPAT_RECOVER);
	if (j->j_errno != 0) {
		E4LOG("the journal was marked with an error, e2fsck should have a look");
		emp->em_sb.s_state = le16(le16(emp->em_sb.s_state) | EXT4_ERROR_FS);
	}
	// the next journal superblock drops the error, now that the superblock has it
	if (ext4_write_super(emp) == 0)
		j->j_errno = 0;

	emp->em_jnl = j;
	return 0;

fail:
	if (blk)
		_FREE(blk, M_TEMP);
	if (j)
		e4j_free(emp, j);
	return error;
}

// start the commit thread once mount-time repairs, which run without em_fs_lock, are done
void
ext4_jnl_start(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	thread_t thr;

	// without the thread a kick commits on the unlocking thread, as before
	if (j != NULL && !j->j_has_thread && kernel_thread_start(e4j_thread, emp, &thr) == KERN_SUCCESS) {
		j->j_has_thread = 1;
		thread_deallocate(thr);
	}
}

/* Commit everything (no concurrency at unmount), then mark the journal clean. */
void
ext4_jnl_unmount(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint32_t i;

	if (j == NULL)
		return;
	if (j->j_has_thread) {
		IOLockLock(j->j_kick_lock);
		j->j_exit = 1;
		IOLockWakeup(j->j_kick_lock, &j->j_kick, false);
		while (!j->j_exited)
			IOLockSleep(j->j_kick_lock, &j->j_exited, THREAD_UNINT);
		IOLockUnlock(j->j_kick_lock);
	}
	(void)ext4_jnl_commit(emp);
	if (!ext4_aborted(emp)) {
		int error = e4j_write_jsb(emp, j, 0, j->j_sequence);

		if (error)
			e4j_abort(emp, error, "closing the journal");
	}
	emp->em_jnl = NULL;
	/* clean unmount: drop the RECOVER flag (write-through, journal off). Else the next mount replays */
	if (!ext4_aborted(emp)) {
		emp->em_sb.s_feature_incompat =
		    le32(le32(emp->em_sb.s_feature_incompat) & ~EXT4_FEATURE_INCOMPAT_RECOVER);
		(void)ext4_write_super(emp);
		(void)ext4_flush_device(emp);
	}
	for (i = 0; i < j->j_tx_count; i++)
		if (j->j_tx[i].data)
			_FREE(j->j_tx[i].data, M_TEMP);
	for (i = 0; i < j->j_ctx_count; i++)
		if (j->j_ctx[i].data)
			_FREE(j->j_ctx[i].data, M_TEMP);
	e4j_free(emp, j);
}

/*
 * Commit policy: batch transactions instead of committing on every vnop.
 * A txn is committed once it holds >= 512 blocks or has been open 5s, ext4's
 * usual commit interval. Each commit flushes the device several times, and a
 * cheap USB stick takes up to a second for that. fsync/VFS_SYNC/unmount force
 * a commit regardless. The crash window is the last 5s of metadata ops, the fs
 * itself stays consistent either way.
 */
#define E4J_COMMIT_BLOCKS   512
#define E4J_COMMIT_AGE_US   5000000ull

uint64_t
ext4_now_us(void)
{
	struct timeval tv;

	microuptime(&tv);
	return (uint64_t)tv.tv_sec * 1000000ull + (uint64_t)tv.tv_usec;
}

// caller holds em_fs_lock; a commit still in flight defers the next one
int
ext4_jnl_should_commit(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	if (j == NULL || j->j_ctx_count != 0 || ext4_aborted(emp))
		return 0;
	if (ext4_data_due(emp))
		return 1;
	if (j->j_tx_count == 0)
		return 0;
	if (j->j_tx_count >= E4J_COMMIT_BLOCKS)
		return 1;
	return ext4_now_us() - j->j_tx_first_us >= E4J_COMMIT_AGE_US;
}

// caller holds em_fs_lock: the open txn becomes the committing one; 1 if it did
static int
e4j_rotate(struct ext4mount *emp, struct e4jnl *j)
{
	struct e4j_txblk *t;
	uint32_t cap;

	if (j->j_tx_count == 0)
		return 0;
	IOLockLock(j->j_ctx_lock);
	if (j->j_ctx_count != 0) {
		IOLockUnlock(j->j_ctx_lock);
		return 0;
	}
	t = j->j_ctx;
	cap = j->j_ctx_cap;
	j->j_ctx = j->j_tx;
	j->j_ctx_cap = j->j_tx_cap;
	j->j_ctx_count = j->j_tx_count;
	j->j_ctx_tid = ++j->j_last_tid;
	j->j_tx = t;
	j->j_tx_cap = cap;
	j->j_tx_count = 0;
	j->j_ctx_partial = 0;
	e4j_pins_move(emp, &j->j_cpins, &j->j_pins);
	IOLockUnlock(j->j_ctx_lock);
	return 1;
}

/* Write j_ctx: jsb -> descriptors + data -> flush -> commit block -> flush -> checkpoint -> flush -> jsb seq+1.
 * The caller holds j_cmtx only. */
static int
e4j_commit_ctx(struct ext4mount *emp, struct e4jnl *j)
{
	struct e4j_io io = { .q = NULL, .n = 0, .error = 0 };
	struct e4j_txblk *tx = j->j_ctx;
	uint32_t count = j->j_ctx_count;
	uint32_t bs = emp->em_blocksize;
	uint32_t seq, jblk, i, done;
	const char *what = "the journal write";
	char *blk;
	int error = 0;

	if (ext4_aborted(emp))
		return EIO;
	if (count == 0)
		return 0;
	seq = j->j_sequence;

	/* mark journal dirty: expect txn `seq` at j_first */
	if (j->j_sb_start != j->j_first || j->j_sb_seq != seq) {
		error = e4j_write_jsb(emp, j, j->j_first, seq);
		if (error)
			goto out;
	}
	// the jsb must be stable before the log is overwritten: a cached jsb naming the older txn
	// would replay that txn over a half-written new one
	if (j->j_sb_unflushed) {
		error = ext4_flush_device(emp);
		if (error)
			goto out;
		j->j_sb_unflushed = 0;
	}

	/* descriptor(s) + data */
	jblk = j->j_first;
	done = 0;
	while (done < count) {
		struct jbd2_header *h;
		uint32_t limit = bs - (j->j_csum3 ? 4 : 0);
		uint32_t p = sizeof(struct jbd2_header);
		uint32_t first_in_desc = done;
		uint32_t ntags = 0;
		int tagsz = e4j_tag_size(j);

		blk = (char *)_MALLOC(bs, M_TEMP, M_WAITOK | M_ZERO);
		if (blk == NULL) {
			error = ENOMEM;
			goto out;
		}
		h = (struct jbd2_header *)blk;
		h->h_magic = to_be32(JBD2_MAGIC);
		h->h_blocktype = to_be32(JBD2_DESCRIPTOR_BLOCK);
		h->h_sequence = to_be32(seq);

		/* fill tags (first tag carries a 16-byte null uuid) */
		while (done < count) {
			uint32_t need = (uint32_t)tagsz + (ntags == 0 ? 16 : 0);
			uint32_t flags;
			uint64_t tgt;
			int escape;

			if (p + need > limit)
				break;
			tgt = tx[done].pblk;
			escape = (be32(*(uint32_t *)tx[done].data) == JBD2_MAGIC);
			flags = (ntags == 0 ? 0 : JBD2_FLAG_SAME_UUID) |
			    (escape ? JBD2_FLAG_ESCAPE : 0);
			if (done + 1 == count ||
			    p + need + (uint32_t)tagsz > limit)
				flags |= JBD2_FLAG_LAST_TAG;

			if (j->j_csum3) {
				struct jbd2_block_tag3 *t = (void *)(blk + p);
				uint32_t seq_be = to_be32(seq);
				uint32_t csum;

				t->t_blocknr = to_be32((uint32_t)tgt);
				t->t_blocknr_high = to_be32((uint32_t)(tgt >> 32));
				t->t_flags = to_be32(flags);
				csum = ext4_crc32c(j->j_csum_seed, &seq_be, 4);
				if (escape) {
					/* checksum covers the escaped (zeroed-
					 * magic) image that lands on disk */
					char tmp[4] = {0, 0, 0, 0};
					csum = ext4_crc32c(csum, tmp, 4);
					csum = ext4_crc32c(csum, tx[done].data + 4,
					    bs - 4);
				} else {
					csum = ext4_crc32c(csum, tx[done].data, bs);
				}
				t->t_checksum = to_be32(csum);
			} else {
				struct jbd2_block_tag *t = (void *)(blk + p);
				t->t_blocknr = to_be32((uint32_t)tgt);
				t->t_checksum = 0;
				t->t_flags = OSSwapHostToBigInt16((uint16_t)flags);
				if (j->j_features & JBD2_FEATURE_INCOMPAT_64BIT)
					*(uint32_t *)(blk + p + sizeof(*t)) =
					    to_be32((uint32_t)(tgt >> 32));
			}
			p += (uint32_t)tagsz;
			if (ntags == 0)
				p += 16;   /* null uuid already zeroed */
			ntags++;
			done++;
			if (flags & JBD2_FLAG_LAST_TAG)
				break;
		}

		if (j->j_csum3) {
			uint32_t csum;
			*(uint32_t *)(blk + bs - 4) = 0;
			csum = ext4_crc32c(j->j_csum_seed, blk, bs);
			*(uint32_t *)(blk + bs - 4) = to_be32(csum);
		}

		error = e4j_write(emp, j, &io, jblk, blk, blk);
		if (error)
			goto out;
		jblk = e4j_wrap(j, jblk + 1);

		/* data blocks for this descriptor */
		for (i = first_in_desc; i < done; i++) {
			char *src = tx[i].data;
			if (be32(*(uint32_t *)src) == JBD2_MAGIC) {
				char *esc = (char *)_MALLOC(bs, M_TEMP, M_WAITOK);
				if (esc == NULL) {
					error = ENOMEM;
					goto out;
				}
				memcpy(esc, src, bs);
				memset(esc, 0, 4);
				error = e4j_write(emp, j, &io, jblk, esc, esc);
			} else {
				error = e4j_write(emp, j, &io, jblk, src, NULL);
			}
			if (error)
				goto out;
			jblk = e4j_wrap(j, jblk + 1);
		}
	}
	error = e4j_io_wait(emp, &io);
	if (error == 0)
		error = ext4_flush_device(emp);
	if (error)
		goto out;

	/* commit block, only once everything it vouches for is stable */
	{
		struct jbd2_commit_header *c;

		blk = (char *)_MALLOC(bs, M_TEMP, M_WAITOK | M_ZERO);
		if (blk == NULL) {
			error = ENOMEM;
			goto out;
		}
		c = (struct jbd2_commit_header *)blk;
		c->h_header.h_magic = to_be32(JBD2_MAGIC);
		c->h_header.h_blocktype = to_be32(JBD2_COMMIT_BLOCK);
		c->h_header.h_sequence = to_be32(seq);
		if (j->j_csum3 ||
		    (j->j_features & JBD2_FEATURE_INCOMPAT_CSUM_V2)) {
			c->h_chksum[0] = 0;
			c->h_chksum[0] = to_be32(
			    ext4_crc32c(j->j_csum_seed, blk, bs));
		}
		error = e4j_write(emp, j, &io, jblk, blk, blk);
		if (error == 0)
			error = e4j_io_wait(emp, &io);
		if (error == 0)
			error = ext4_flush_device(emp);
		if (error)
			goto out;
	}

	/* checkpoint: apply in place. If that fails the next mount does it from the log */
	what = "writing the journal back";
	for (i = 0; i < count; i++)
		e4j_io_start(emp, &io, tx[i].pblk, tx[i].data, NULL);
	error = e4j_io_wait(emp, &io);
	if (error == 0)
		error = ext4_flush_device(emp);
	if (error)
		goto out;

	/* advance sequence; s_start stays j_first (replay decides by
	 * sequence match, and re-applying a checkpointed txn is idempotent) */
	j->j_sequence = seq + 1;
	error = e4j_write_jsb(emp, j, j->j_first, j->j_sequence);
	if (error)
		goto out;

	emp->em_stats.jnl_commits++;

out:
	(void)e4j_io_wait(emp, &io);
	if (error) {
		e4j_abort(emp, error, what);
		return EIO;
	}
	IOLockLock(j->j_ctx_lock);
	for (i = 0; i < count; i++) {
		_FREE(tx[i].data, M_TEMP);
		tx[i].data = NULL;
	}
	// in this order: who sees no committing txn any more without the lock also sees that one just ended
	__atomic_store_n(&j->j_done_tid, j->j_ctx_tid, __ATOMIC_RELEASE);
	__atomic_store_n(&j->j_ctx_count, 0, __ATOMIC_RELEASE);
	// only now are the blocks it freed out of use on the disk too
	if (j->j_ctx_partial)
		e4j_pins_move(emp, &j->j_pins, &j->j_cpins);
	else
		e4j_pins_clear(emp, &j->j_cpins);
	IOLockUnlock(j->j_ctx_lock);
	return 0;
}

// a txn was rotated: the commit thread writes it, the caller (without em_fs_lock) goes on
void
ext4_jnl_kick(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	if (j == NULL)
		return;
	if (!j->j_has_thread) {
		IOLockLock(j->j_cmtx);
		(void)e4j_commit_ctx(emp, j);
		IOLockUnlock(j->j_cmtx);
		return;
	}
	IOLockLock(j->j_kick_lock);
	j->j_kick = 1;
	IOLockWakeup(j->j_kick_lock, &j->j_kick, false);
	IOLockUnlock(j->j_kick_lock);
}

// any context, I/O completion too: never writes anything itself
void
ext4_jnl_wake(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	if (j == NULL || !j->j_has_thread)
		return;
	IOLockLock(j->j_kick_lock);
	j->j_kick = 1;
	IOLockWakeup(j->j_kick_lock, &j->j_kick, false);
	IOLockUnlock(j->j_kick_lock);
}

// counts finished commits
uint64_t
ext4_jnl_done_tid(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	return j == NULL ? 0 : __atomic_load_n(&j->j_done_tid, __ATOMIC_ACQUIRE);
}

// the number the open transaction will commit under
uint64_t
ext4_jnl_open_tid(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	return j == NULL ? 0 : __atomic_load_n(&j->j_last_tid, __ATOMIC_ACQUIRE) + 1;
}

// caller holds em_fs_lock at depth 1: rotate if due, then ext4_jnl_kick after unlocking
int
ext4_jnl_rotate_if_due(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	if (!ext4_jnl_should_commit(emp))
		return 0;
	(void)ext4_data_convert_all(emp);
	return e4j_rotate(emp, j);
}

/* Make every metadata change logged so far durable, waiting without em_fs_lock; a caller that already
 * holds it commits under it, safe because the committer never needs em_fs_lock or a cached buf. */
int
ext4_jnl_commit(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint64_t target, done;
	int error = 0, idle, more;

	if (j == NULL)
		return 0;
	if (ext4_aborted(emp))
		return EIO;
	if (emp->em_lock_owner == IOThreadSelf()) {
		// data on the disk stays noted: the caller may be half way through changing its extents
		IOLockLock(j->j_cmtx);
		error = e4j_commit_ctx(emp, j);
		if (error == 0 && e4j_rotate(emp, j)) {
			// the caller may be half way through freeing a file the log still has whole
			j->j_ctx_partial = emp->em_hold_freed;
			error = e4j_commit_ctx(emp, j);
		}
		IOLockUnlock(j->j_cmtx);
		return error;
	}

again:
	(void)ext4_fs_lock_meta(emp, 0);
	if (ext4_aborted(emp)) {
		ext4_fs_unlock_nocommit(emp);
		return EIO;
	}
	more = ext4_data_convert_all(emp) == EAGAIN;
	IOLockLock(j->j_ctx_lock);
	if (j->j_tx_count != 0)
		target = j->j_last_tid + 1;
	else if (j->j_ctx_count != 0)
		target = j->j_ctx_tid;
	else
		target = j->j_done_tid;
	IOLockUnlock(j->j_ctx_lock);
	(void)e4j_rotate(emp, j);
	ext4_fs_unlock_nocommit(emp);

	for (;;) {
		IOLockLock(j->j_cmtx);
		error = e4j_commit_ctx(emp, j);
		IOLockLock(j->j_ctx_lock);
		done = j->j_done_tid;
		IOLockUnlock(j->j_ctx_lock);
		IOLockUnlock(j->j_cmtx);
		if (error || done >= target)
			break;
		(void)ext4_fs_lock_meta(emp, 0);
		// forget can empty the txn the target was given to: then nothing is left to wait for
		IOLockLock(j->j_ctx_lock);
		idle = j->j_tx_count == 0 && j->j_ctx_count == 0;
		IOLockUnlock(j->j_ctx_lock);
		if (!idle)
			(void)e4j_rotate(emp, j);
		ext4_fs_unlock_nocommit(emp);
		if (idle)
			break;
	}
	// one transaction did not hold all of it, the next one starts empty
	if (more && error == 0)
		goto again;
	return error;
}

/* Headroom one vnop may log: a txn nearer the log's capacity than this is committed when the
 * next vnop starts, so no vnop has to be split across two txns. */
#define E4J_VNOP_RESERVE 128

int
ext4_jnl_room_low(struct ext4mount *emp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint32_t room;

	// a stopped journal only grows in memory, by what the calls under way when it stopped still log
	if (j == NULL || ext4_aborted(emp))
		return 0;
	room = j->j_tx_limit > 2 * E4J_VNOP_RESERVE ? j->j_tx_limit - E4J_VNOP_RESERVE : j->j_tx_limit / 2;
	return j->j_tx_count >= room;
}

// caller just took em_fs_lock at depth 1, nothing of its vnop is logged yet; last resort,
// ext4_fs_lock_tagged already tried committing with the lock dropped
void
ext4_jnl_make_room(struct ext4mount *emp)
{
	if (ext4_jnl_room_low(emp))
		(void)ext4_jnl_commit(emp);
}

// grow the open txn's array; caller holds em_fs_lock
static int
e4j_tx_grow(struct e4jnl *j)
{
	uint32_t ncap = j->j_tx_cap * 2;
	struct e4j_txblk *n;

	n = (struct e4j_txblk *)_MALLOC(sizeof(*n) * ncap, M_TEMP,
	    M_WAITOK | M_ZERO);
	if (n == NULL)
		return ENOMEM;
	memcpy(n, j->j_tx, sizeof(*n) * j->j_tx_count);
	_FREE(j->j_tx, M_TEMP);
	j->j_tx = n;
	j->j_tx_cap = ncap;
	return 0;
}

int
ext4_jnl_log_block(struct ext4mount *emp, uint64_t pblk, const void *data)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint32_t i;
	char *copy;

	if (j == NULL)
		return ENOENT;   /* caller falls back to write-through */

	// a block already in the txn is updated in place, even when the txn is full
	for (i = 0; i < j->j_tx_count; i++) {
		if (j->j_tx[i].pblk == pblk) {
			memcpy(j->j_tx[i].data, data, emp->em_blocksize);
			return 0;
		}
	}
	// last resort for one vnop bigger than the headroom: commit mid-vnop rather than write through,
	// which would let the commit replay stale metadata over this block
	if (j->j_tx_count >= j->j_tx_limit)
		(void)ext4_jnl_commit(emp);   // fails only for good, see ext4_jnl_room_low
	if (j->j_tx_count == j->j_tx_cap) {
		int gerr = e4j_tx_grow(j);
		if (gerr)
			return gerr;
	}
	if (j->j_tx_count == 0)
		j->j_tx_first_us = ext4_now_us();
	copy = (char *)_MALLOC(emp->em_blocksize, M_TEMP, M_WAITOK);
	if (copy == NULL)
		return ENOMEM;
	memcpy(copy, data, emp->em_blocksize);
	j->j_tx[j->j_tx_count].pblk = pblk;
	j->j_tx[j->j_tx_count].data = copy;
	j->j_tx_count++;
	return 0;
}

// drop the open txn's copy of a block that is being reallocated
void
ext4_jnl_forget(struct ext4mount *emp, uint64_t pblk)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint32_t i;

	if (j == NULL)
		return;
	for (i = 0; i < j->j_tx_count; i++) {
		if (j->j_tx[i].pblk != pblk)
			continue;
		_FREE(j->j_tx[i].data, M_TEMP);
		j->j_tx[i] = j->j_tx[j->j_tx_count - 1];
		j->j_tx_count--;
		return;
	}
}

// 1 if pblk is in the committing txn: its checkpoint write may still land, do not reuse it yet
int
ext4_jnl_block_busy(struct ext4mount *emp, uint64_t pblk)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint32_t i;
	int busy = 0;

	if (j == NULL || j->j_ctx_count == 0)
		return 0;
	IOLockLock(j->j_ctx_lock);
	for (i = 0; i < j->j_ctx_count; i++) {
		if (j->j_ctx[i].pblk == pblk) {
			busy = 1;
			break;
		}
	}
	IOLockUnlock(j->j_ctx_lock);
	return busy;
}

// before a free: room for the bitmap block and for the pin, so the pin lands in the txn that logs the bitmap
int
ext4_jnl_pin_prepare(struct ext4mount *emp, uint32_t grp)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	if (j == NULL)
		return 0;
	if (j->j_tx_count >= j->j_tx_limit)
		(void)ext4_jnl_commit(emp);
	if (j->j_pins.map[grp] == NULL) {
		uint8_t *m = (uint8_t *)_MALLOC(emp->em_blocksize, M_TEMP, M_WAITOK | M_ZERO);

		if (m == NULL)
			return ENOMEM;
		IOLockLock(j->j_ctx_lock);
		j->j_pins.map[grp] = m;
		IOLockUnlock(j->j_ctx_lock);
	}
	return 0;
}

// the block is not to be used again until the open txn is committed
void
ext4_jnl_pin(struct ext4mount *emp, uint32_t grp, uint32_t index)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;

	if (j == NULL)
		return;
	IOLockLock(j->j_ctx_lock);
	ext4_bitmap_set(j->j_pins.map[grp], index);
	j->j_pins.n++;
	IOLockUnlock(j->j_ctx_lock);
	emp->em_hold_freed = 1;
}

// blocks the bitmaps call free that can't be used yet, *soon of them after the next commit
uint64_t
ext4_jnl_pinned_count(struct ext4mount *emp, uint64_t *soon)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint64_t n;

	*soon = 0;
	if (j == NULL)
		return 0;
	IOLockLock(j->j_ctx_lock);
	n = *soon = j->j_pins.n + j->j_cpins.n;
	IOLockUnlock(j->j_ctx_lock);
	return n;
}

// first block of [from, limit) in a group that is free in its bitmap and not pinned, limit if none.
// *pinned is set when it passed a block that the next commit gives back
uint32_t
ext4_jnl_find_free(struct ext4mount *emp, uint32_t grp, const uint8_t *map, uint32_t from,
    uint32_t limit, int *pinned)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	const uint8_t *p[2] = { NULL, NULL };
	uint32_t i;

	if (j != NULL) {
		IOLockLock(j->j_ctx_lock);
		p[0] = j->j_pins.map[grp];
		p[1] = j->j_cpins.map[grp];
	}
	for (i = from; i < limit; i++) {
		uint8_t used = map[i >> 3], bit = (uint8_t)(1u << (i & 7));

		if ((i & 7) == 0 && used == 0xff) {
			i += 7;
			continue;
		}
		if (used & bit)
			continue;
		if (!(p[0] != NULL && (p[0][i >> 3] & bit)) && !(p[1] != NULL && (p[1][i >> 3] & bit)))
			break;
		*pinned = 1;
	}
	if (j != NULL)
		IOLockUnlock(j->j_ctx_lock);
	return i < limit ? i : limit;
}

// newest copy wins: open txn, then the committing one, then the disk
int
ext4_jnl_read_overlay(struct ext4mount *emp, uint64_t pblk, void *out)
{
	struct e4jnl *j = (struct e4jnl *)emp->em_jnl;
	uint32_t i;
	int hit = 0;

	if (j == NULL)
		return 0;
	for (i = 0; i < j->j_tx_count; i++) {
		if (j->j_tx[i].pblk == pblk) {
			memcpy(out, j->j_tx[i].data, emp->em_blocksize);
			return 1;
		}
	}
	if (__atomic_load_n(&j->j_ctx_count, __ATOMIC_ACQUIRE) == 0)
		return 0;
	IOLockLock(j->j_ctx_lock);
	for (i = 0; i < j->j_ctx_count; i++) {
		if (j->j_ctx[i].pblk == pblk) {
			memcpy(out, j->j_ctx[i].data, emp->em_blocksize);
			hit = 1;
			break;
		}
	}
	IOLockUnlock(j->j_ctx_lock);
	return hit;
}
