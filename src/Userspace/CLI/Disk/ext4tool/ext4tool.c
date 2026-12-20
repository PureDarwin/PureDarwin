// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * ext4tool - read-only ext2/3/4 reader for a raw device or image.
 * Never writes to the device. If the journal needs recovery, committed
 * transactions are replayed into an in-memory overlay that every block
 * read goes through, so the newest data is seen without touching the disk.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define EXT4_SUPER_MAGIC 0xef53
#define EXT4_ROOT_INO 2
#define EXT4_N_BLOCKS 15
#define EXT4_EXTENTS_FL 0x00080000
#define EXT4_INLINE_DATA_FL 0x10000000
#define EXT4_ENCRYPT_FL 0x00000800
#define EXT4_EXT_MAGIC 0xf30a
#define EXT4_FT_DIR_CSUM 0xde
#define RAW_IO_ALIGN 512

#define COMPAT_HAS_JOURNAL 0x0004
#define INCOMPAT_RECOVER 0x0004
#define INCOMPAT_JOURNAL_DEV 0x0008
#define INCOMPAT_META_BG 0x0010
#define INCOMPAT_64BIT 0x0080
#define RO_COMPAT_SPARSE_SUPER 0x0001

/* superblock field offsets, from the ext4 disk layout documentation */
#define SB_INODES_COUNT 0x00
#define SB_BLOCKS_COUNT_LO 0x04
#define SB_FIRST_DATA_BLOCK 0x14
#define SB_LOG_BLOCK_SIZE 0x18
#define SB_BLOCKS_PER_GROUP 0x20
#define SB_INODES_PER_GROUP 0x28
#define SB_MAGIC 0x38
#define SB_INODE_SIZE 0x58
#define SB_FEATURE_COMPAT 0x5c
#define SB_FEATURE_INCOMPAT 0x60
#define SB_FEATURE_RO_COMPAT 0x64
#define SB_JOURNAL_INUM 0xe0
#define SB_DESC_SIZE 0xfe
#define SB_FIRST_META_BG 0x104
#define SB_BLOCKS_COUNT_HI 0x150

#define JBD2_MAGIC 0xc03b3998u
#define JBD2_DESCRIPTOR_BLOCK 1
#define JBD2_COMMIT_BLOCK 2
#define JBD2_SUPERBLOCK_V1 3
#define JBD2_SUPERBLOCK_V2 4
#define JBD2_REVOKE_BLOCK 5
#define JBD2_INCOMPAT_64BIT 0x02
#define JBD2_INCOMPAT_CSUM_V2 0x08
#define JBD2_INCOMPAT_CSUM_V3 0x10
#define JBD2_FLAG_ESCAPE 1
#define JBD2_FLAG_SAME_UUID 2
#define JBD2_FLAG_LAST_TAG 8

#define EXT4_S_IFMT  0170000
#define EXT4_S_IFIFO 0010000
#define EXT4_S_IFCHR 0020000
#define EXT4_S_IFDIR 0040000
#define EXT4_S_IFBLK 0060000
#define EXT4_S_IFREG 0100000
#define EXT4_S_IFLNK 0120000
#define EXT4_S_IFSOCK 0140000

#define COPY_CHUNK_BLOCKS 256
#define MAX_SYMLINK_HOPS 40

struct ext4_inode {
    uint16_t i_mode;
    uint16_t i_uid;
    uint32_t i_size_lo;
    uint32_t i_atime;
    uint32_t i_ctime;
    uint32_t i_mtime;
    uint32_t i_dtime;
    uint16_t i_gid;
    uint16_t i_links_count;
    uint32_t i_blocks_lo;
    uint32_t i_flags;
    uint32_t i_osd1;
    uint32_t i_block[EXT4_N_BLOCKS];
    uint32_t i_generation;
    uint32_t i_file_acl_lo;
    uint32_t i_size_high;
    uint32_t i_obso_faddr;
    uint8_t  i_osd2[12];
    uint16_t i_extra_isize;
    uint16_t i_checksum_hi;
} __attribute__((packed));

/* the raw on-disk inode, kept whole because inline data lives in its xattr area */
struct xinode {
    union {
        struct ext4_inode in;
        uint8_t raw[1024];
    } u;
    uint32_t len;
};

struct ext4_extent_header {
    uint16_t eh_magic;
    uint16_t eh_entries;
    uint16_t eh_max;
    uint16_t eh_depth;
    uint32_t eh_generation;
} __attribute__((packed));

struct ext4_extent_idx {
    uint32_t ei_block;
    uint32_t ei_leaf_lo;
    uint16_t ei_leaf_hi;
    uint16_t ei_unused;
} __attribute__((packed));

struct ext4_extent {
    uint32_t ee_block;
    uint16_t ee_len;
    uint16_t ee_start_hi;
    uint32_t ee_start_lo;
} __attribute__((packed));

struct ext4_dir_entry_2 {
    uint32_t inode;
    uint16_t rec_len;
    uint8_t  name_len;
    uint8_t  file_type;
    char     name[];
} __attribute__((packed));

/* one contiguous piece of a file: logical block, physical block, length */
struct run {
    uint64_t lblk;
    uint64_t pblk;
    uint64_t len;
    int unwritten;
};

struct map {
    struct run *r;
    size_t n, cap;
};

/* overlay slot: fs block -> journal block holding its newest committed copy */
struct ovl_ent {
    uint64_t fsblk;
    uint32_t jblk;
    uint8_t state;   /* 0 empty, 1 used, 2 removed by a revoke */
    uint8_t escaped;
};

struct fs {
    int fd;
    uint8_t sb[1024];
    uint32_t block_size;
    uint32_t inode_size;
    uint32_t desc_size;
    uint32_t inodes_per_group;
    uint32_t blocks_per_group;
    uint32_t first_data_block;
    uint32_t compat, incompat, ro_compat;
    uint64_t blocks_count;
    uint64_t *jmap;      /* journal logical block -> device block */
    uint32_t jlen;
    struct ovl_ent *ovl;
    size_t ovl_cap, ovl_used, ovl_live;
};

static uint16_t le16(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return (uint16_t)(b[0] | (b[1] << 8));
}

static uint32_t le32(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static uint32_t be32(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

static uint16_t be16(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return (uint16_t)((b[0] << 8) | b[1]);
}

static uint64_t inode_size(const struct ext4_inode *in)
{
    return le32(&in->i_size_lo) | ((uint64_t)le32(&in->i_size_high) << 32);
}

static uint16_t inode_mode(const struct ext4_inode *in)
{
    return le16(&in->i_mode);
}

static int read_full_at(int fd, void *buf, size_t len, uint64_t off)
{
    char *p = (char *)buf;
    while (len != 0) {
        ssize_t n;
        if (lseek(fd, (off_t)off, SEEK_SET) < 0)
            return errno;
        n = read(fd, p, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return errno;
        }
        if (n == 0)
            return EIO;
        p += n;
        off += (uint64_t)n;
        len -= (size_t)n;
    }
    return 0;
}

/* raw character devices on macOS only take sector-aligned reads */
static int read_exact(int fd, void *buf, size_t len, uint64_t off)
{
    uint64_t aligned_off = off & ~(uint64_t)(RAW_IO_ALIGN - 1);
    uint64_t end = off + len;
    uint64_t aligned_end = (end + RAW_IO_ALIGN - 1) & ~(uint64_t)(RAW_IO_ALIGN - 1);
    size_t aligned_len = (size_t)(aligned_end - aligned_off);
    char *tmp;
    int err;

    if ((off & (RAW_IO_ALIGN - 1)) == 0 && (len & (RAW_IO_ALIGN - 1)) == 0)
        return read_full_at(fd, buf, len, off);

    tmp = malloc(aligned_len);
    if (tmp == NULL)
        return ENOMEM;
    err = read_full_at(fd, tmp, aligned_len, aligned_off);
    if (err == 0)
        memcpy(buf, tmp + (off - aligned_off), len);
    free(tmp);
    return err;
}

static int raw_read_block(struct fs *fs, uint64_t pblk, void *buf)
{
    if (fs->blocks_count != 0 && pblk >= fs->blocks_count)
        return EIO;
    return read_exact(fs->fd, buf, fs->block_size, pblk * fs->block_size);
}

/* ---- journal overlay ---- */

static size_t ovl_slot(const struct fs *fs, uint64_t fsblk)
{
    uint64_t h = fsblk * 0x9e3779b97f4a7c15ull;
    return (size_t)(h >> 20) & (fs->ovl_cap - 1);
}

static struct ovl_ent *ovl_find(const struct fs *fs, uint64_t fsblk)
{
    size_t i;
    if (fs->ovl_live == 0)
        return NULL;
    for (i = ovl_slot(fs, fsblk);; i = (i + 1) & (fs->ovl_cap - 1)) {
        struct ovl_ent *e = &fs->ovl[i];
        if (e->state == 0)
            return NULL;
        if (e->state == 1 && e->fsblk == fsblk)
            return e;
    }
}

static int ovl_put(struct fs *fs, uint64_t fsblk, uint32_t jblk, int escaped);

static int ovl_grow(struct fs *fs)
{
    struct ovl_ent *old = fs->ovl;
    size_t oldcap = fs->ovl_cap, i;
    size_t cap = oldcap ? oldcap * 2 : 1024;

    /* keep the table sparse enough that tombstones do not fill it */
    while (fs->ovl_live * 4 >= cap)
        cap *= 2;
    fs->ovl = calloc(cap, sizeof(*fs->ovl));
    if (fs->ovl == NULL) {
        fs->ovl = old;
        return ENOMEM;
    }
    fs->ovl_cap = cap;
    fs->ovl_used = 0;
    fs->ovl_live = 0;
    for (i = 0; i < oldcap; i++)
        if (old[i].state == 1)
            ovl_put(fs, old[i].fsblk, old[i].jblk, old[i].escaped);
    free(old);
    return 0;
}

static int ovl_put(struct fs *fs, uint64_t fsblk, uint32_t jblk, int escaped)
{
    struct ovl_ent *e = ovl_find(fs, fsblk);
    size_t i;

    if (e != NULL) {
        e->jblk = jblk;
        e->escaped = (uint8_t)escaped;
        return 0;
    }
    if ((fs->ovl_used + 1) * 2 > fs->ovl_cap) {
        int err = ovl_grow(fs);
        if (err)
            return err;
    }
    for (i = ovl_slot(fs, fsblk); fs->ovl[i].state == 1; i = (i + 1) & (fs->ovl_cap - 1))
        ;
    if (fs->ovl[i].state == 0)
        fs->ovl_used++;
    fs->ovl[i].fsblk = fsblk;
    fs->ovl[i].jblk = jblk;
    fs->ovl[i].escaped = (uint8_t)escaped;
    fs->ovl[i].state = 1;
    fs->ovl_live++;
    return 0;
}

static void ovl_del(struct fs *fs, uint64_t fsblk)
{
    struct ovl_ent *e = ovl_find(fs, fsblk);
    if (e != NULL) {
        e->state = 2;
        fs->ovl_live--;
    }
}

static int journal_read(struct fs *fs, uint32_t jblk, void *buf)
{
    if (jblk >= fs->jlen || fs->jmap[jblk] == 0)
        return EIO;
    return raw_read_block(fs, fs->jmap[jblk], buf);
}

/* every metadata and data read goes through here so the overlay wins */
static int fs_read_block(struct fs *fs, uint64_t pblk, void *buf)
{
    struct ovl_ent *e = ovl_find(fs, pblk);
    int err;

    if (e == NULL)
        return raw_read_block(fs, pblk, buf);
    err = journal_read(fs, e->jblk, buf);
    if (err == 0 && e->escaped) {
        uint8_t *b = (uint8_t *)buf;
        b[0] = 0xc0; b[1] = 0x3b; b[2] = 0x39; b[3] = 0x98;
    }
    return err;
}

/* contiguous reads in one go when no overlay is active, the common case */
static int fs_read_run(struct fs *fs, uint64_t pblk, uint64_t n, void *buf)
{
    uint64_t i;
    if (fs->ovl_live == 0) {
        if (fs->blocks_count != 0 && pblk + n > fs->blocks_count)
            return EIO;
        return read_exact(fs->fd, buf, (size_t)(n * fs->block_size), pblk * fs->block_size);
    }
    for (i = 0; i < n; i++) {
        int err = fs_read_block(fs, pblk + i, (char *)buf + i * fs->block_size);
        if (err)
            return err;
    }
    return 0;
}

static int fs_read_bytes(struct fs *fs, uint64_t pblk, uint32_t off, void *out, uint32_t len)
{
    char *buf = malloc(fs->block_size);
    int err;
    if (buf == NULL)
        return ENOMEM;
    err = fs_read_block(fs, pblk, buf);
    if (err == 0)
        memcpy(out, buf + off, len);
    free(buf);
    return err;
}

/* ---- geometry ---- */

static int fs_setup_geometry(struct fs *fs)
{
    const uint8_t *sb = fs->sb;
    if (le16(sb + SB_MAGIC) != EXT4_SUPER_MAGIC)
        return EINVAL;
    if (le32(sb + SB_LOG_BLOCK_SIZE) > 6)
        return EINVAL;
    fs->block_size = 1024u << le32(sb + SB_LOG_BLOCK_SIZE);
    fs->inode_size = le16(sb + SB_INODE_SIZE);
    if (fs->inode_size == 0)
        fs->inode_size = 128;
    fs->compat = le32(sb + SB_FEATURE_COMPAT);
    fs->incompat = le32(sb + SB_FEATURE_INCOMPAT);
    fs->ro_compat = le32(sb + SB_FEATURE_RO_COMPAT);
    fs->desc_size = 32;
    if (fs->incompat & INCOMPAT_64BIT) {
        fs->desc_size = le16(sb + SB_DESC_SIZE);
        if (fs->desc_size < 32)
            fs->desc_size = 64;
    }
    fs->inodes_per_group = le32(sb + SB_INODES_PER_GROUP);
    fs->blocks_per_group = le32(sb + SB_BLOCKS_PER_GROUP);
    fs->first_data_block = le32(sb + SB_FIRST_DATA_BLOCK);
    fs->blocks_count = le32(sb + SB_BLOCKS_COUNT_LO);
    if (fs->incompat & INCOMPAT_64BIT)
        fs->blocks_count |= (uint64_t)le32(sb + SB_BLOCKS_COUNT_HI) << 32;
    if (fs->inodes_per_group == 0 || fs->blocks_per_group == 0 ||
        fs->desc_size > fs->block_size || fs->inode_size > fs->block_size)
        return EINVAL;
    return 0;
}

static int is_power_of(uint64_t n, uint64_t b)
{
    while (n > 1 && n % b == 0)
        n /= b;
    return n == 1;
}

static int group_has_super(struct fs *fs, uint64_t grp)
{
    if (!(fs->ro_compat & RO_COMPAT_SPARSE_SUPER) || grp <= 1)
        return 1;
    return is_power_of(grp, 3) || is_power_of(grp, 5) || is_power_of(grp, 7);
}

/* where a group descriptor lives, plain GDT after the superblock or meta_bg */
static void group_desc_location(struct fs *fs, uint32_t grp, uint64_t *blk, uint32_t *off)
{
    uint32_t per_block = fs->block_size / fs->desc_size;
    uint32_t idx = grp / per_block;

    if ((fs->incompat & INCOMPAT_META_BG) && idx >= le32(fs->sb + SB_FIRST_META_BG)) {
        uint64_t g0 = (uint64_t)idx * per_block;
        *blk = fs->first_data_block + g0 * fs->blocks_per_group + (group_has_super(fs, g0) ? 1 : 0);
    } else {
        *blk = fs->first_data_block + 1 + idx;
    }
    *off = (grp % per_block) * fs->desc_size;
}

static int inode_location(struct fs *fs, uint32_t ino, uint64_t *pblk_out, uint32_t *off_out)
{
    uint8_t gd[64];
    uint64_t gdblk, itable, byteoff;
    uint32_t gdoff, grp, index;
    int err;

    if (ino == 0 || ino > le32(fs->sb + SB_INODES_COUNT))
        return EINVAL;
    grp = (ino - 1) / fs->inodes_per_group;
    index = (ino - 1) % fs->inodes_per_group;
    group_desc_location(fs, grp, &gdblk, &gdoff);
    memset(gd, 0, sizeof(gd));
    err = fs_read_bytes(fs, gdblk, gdoff, gd, fs->desc_size < sizeof(gd) ? fs->desc_size : sizeof(gd));
    if (err)
        return err;
    itable = le32(gd + 0x08);
    if (fs->desc_size >= 64)
        itable |= (uint64_t)le32(gd + 0x28) << 32;
    byteoff = (uint64_t)index * fs->inode_size;
    *pblk_out = itable + byteoff / fs->block_size;
    *off_out = (uint32_t)(byteoff % fs->block_size);
    return 0;
}

static int read_inode(struct fs *fs, uint32_t ino, struct xinode *xi)
{
    uint64_t pblk;
    uint32_t off;
    int err = inode_location(fs, ino, &pblk, &off);
    if (err)
        return err;
    memset(xi, 0, sizeof(*xi));
    xi->len = fs->inode_size < sizeof(xi->u.raw) ? fs->inode_size : (uint32_t)sizeof(xi->u.raw);
    return fs_read_bytes(fs, pblk, off, xi->u.raw, xi->len);
}

/* ---- block maps ---- */

static int map_add(struct map *m, uint64_t lblk, uint64_t pblk, uint64_t len, int unwritten)
{
    if (len == 0)
        return 0;
    if (m->n > 0) {
        struct run *last = &m->r[m->n - 1];
        if (!last->unwritten && !unwritten && last->lblk + last->len == lblk &&
            last->pblk + last->len == pblk) {
            last->len += len;
            return 0;
        }
    }
    if (m->n == m->cap) {
        size_t cap = m->cap ? m->cap * 2 : 16;
        struct run *r = realloc(m->r, cap * sizeof(*r));
        if (r == NULL)
            return ENOMEM;
        m->r = r;
        m->cap = cap;
    }
    m->r[m->n].lblk = lblk;
    m->r[m->n].pblk = pblk;
    m->r[m->n].len = len;
    m->r[m->n].unwritten = unwritten;
    m->n++;
    return 0;
}

static int extent_walk(struct fs *fs, const void *node, uint32_t node_len, int level, struct map *m)
{
    const struct ext4_extent_header *eh = (const struct ext4_extent_header *)node;
    uint16_t entries = le16(&eh->eh_entries);
    uint16_t depth = le16(&eh->eh_depth);
    uint16_t i;

    if (le16(&eh->eh_magic) != EXT4_EXT_MAGIC || level > 8)
        return EIO;
    if (sizeof(*eh) + (size_t)entries * 12 > node_len)
        return EIO;
    if (depth == 0) {
        const struct ext4_extent *ex = (const struct ext4_extent *)(eh + 1);
        for (i = 0; i < entries; i++) {
            uint32_t len = le16(&ex[i].ee_len);
            int unwritten = 0;
            uint64_t start = le32(&ex[i].ee_start_lo) | ((uint64_t)le16(&ex[i].ee_start_hi) << 32);
            int err;
            /* lengths above 32768 mark preallocated space that reads as zeros */
            if (len > 32768) {
                len -= 32768;
                unwritten = 1;
            }
            err = map_add(m, le32(&ex[i].ee_block), start, len, unwritten);
            if (err)
                return err;
        }
        return 0;
    }
    {
        const struct ext4_extent_idx *ix = (const struct ext4_extent_idx *)(eh + 1);
        char *buf = malloc(fs->block_size);
        int err = 0;
        if (buf == NULL)
            return ENOMEM;
        for (i = 0; i < entries && err == 0; i++) {
            uint64_t child = le32(&ix[i].ei_leaf_lo) | ((uint64_t)le16(&ix[i].ei_leaf_hi) << 32);
            err = fs_read_block(fs, child, buf);
            if (err == 0)
                err = extent_walk(fs, buf, fs->block_size, level + 1, m);
        }
        free(buf);
        return err;
    }
}

/* legacy ext2/3 block map: 12 direct, then single, double and triple indirect */
static int indirect_walk(struct fs *fs, uint64_t blk, int level, uint64_t base, uint64_t nblocks, struct map *m)
{
    uint32_t per = fs->block_size / 4;
    uint64_t span = 1, i;
    uint32_t *buf;
    int err, l;

    for (l = 0; l < level; l++)
        span *= per;
    buf = malloc(fs->block_size);
    if (buf == NULL)
        return ENOMEM;
    err = fs_read_block(fs, blk, buf);
    for (i = 0; err == 0 && i < per && base + i * span < nblocks; i++) {
        uint32_t p = le32(&buf[i]);
        if (p == 0)
            continue;
        if (level == 0)
            err = map_add(m, base + i, p, 1, 0);
        else
            err = indirect_walk(fs, p, level - 1, base + i * span, nblocks, m);
    }
    free(buf);
    return err;
}

static int build_map(struct fs *fs, const struct xinode *xi, struct map *m)
{
    const struct ext4_inode *in = &xi->u.in;
    uint32_t flags = le32(&in->i_flags);
    uint64_t nblocks = (inode_size(in) + fs->block_size - 1) / fs->block_size;
    uint64_t per = fs->block_size / 4, base = 12;
    int i, err = 0;

    memset(m, 0, sizeof(*m));
    if (flags & EXT4_INLINE_DATA_FL)
        return 0;
    if (flags & EXT4_EXTENTS_FL)
        return extent_walk(fs, in->i_block, sizeof(in->i_block), 0, m);
    for (i = 0; i < 12 && err == 0 && (uint64_t)i < nblocks; i++) {
        uint32_t p = le32(&in->i_block[i]);
        if (p != 0)
            err = map_add(m, (uint64_t)i, p, 1, 0);
    }
    for (i = 0; i < 3 && err == 0; i++) {
        uint64_t span = per;
        uint32_t p = le32(&in->i_block[12 + i]);
        int l;
        for (l = 0; l < i; l++)
            span *= per;
        if (p != 0 && base < nblocks)
            err = indirect_walk(fs, p, i, base, nblocks, m);
        base += span;
    }
    return err;
}

/* ---- inline data ---- */

/* find an in-inode xattr, used for system.data of inline files and dirs */
static int ibody_xattr(const struct fs *fs, const struct xinode *xi, uint8_t index,
    const char *name, const uint8_t **val, uint32_t *vlen)
{
    uint32_t start = 128 + le16(&xi->u.in.i_extra_isize);
    uint32_t end = xi->len, p;
    size_t nlen = strlen(name);

    (void)fs;
    if (xi->len <= 128 || start + 4 > end || le32(xi->u.raw + start) != 0xea020000u)
        return ENOENT;
    p = start + 4;
    while (p + 16 <= end && le32(xi->u.raw + p) != 0) {
        const uint8_t *e = xi->u.raw + p;
        uint8_t elen = e[0];
        uint16_t voff = le16(e + 2);
        uint32_t vsize = le32(e + 8);
        if (p + 16 + elen > end)
            break;
        if (e[1] == index && elen == nlen && memcmp(e + 16, name, nlen) == 0) {
            if ((uint64_t)start + 4 + voff + vsize > end)
                return EIO;
            *val = xi->u.raw + start + 4 + voff;
            *vlen = vsize;
            return 0;
        }
        p += (16 + elen + 3) & ~3u;
    }
    return ENOENT;
}

/* ---- file content ---- */

/* output goes to a file descriptor, or to memory when mem is set */
struct sink {
    int fd;
    char *mem;
    uint64_t remaining;
};

static int sink_write(struct sink *s, const void *buf, uint64_t len)
{
    const char *p = (const char *)buf;
    if (len > s->remaining)
        len = s->remaining;
    s->remaining -= len;
    if (s->mem != NULL) {
        memcpy(s->mem, p, (size_t)len);
        s->mem += len;
        return 0;
    }
    while (len != 0) {
        ssize_t n = write(s->fd, p, (size_t)len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return errno;
        }
        p += n;
        len -= (uint64_t)n;
    }
    return 0;
}

static int sink_zeros(struct sink *s, char *zbuf, uint64_t zlen, uint64_t len)
{
    while (len != 0 && s->remaining != 0) {
        uint64_t n = len < zlen ? len : zlen;
        int err = sink_write(s, zbuf, n);
        if (err)
            return err;
        len -= n;
    }
    return 0;
}

/* copies the whole content of a file inode to fd, holes and unwritten extents as zeros */
static int copy_content(struct fs *fs, const struct xinode *xi, int fd, char *mem)
{
    const struct ext4_inode *in = &xi->u.in;
    uint64_t size = inode_size(in);
    uint64_t bs = fs->block_size;
    uint64_t chunk = COPY_CHUNK_BLOCKS * bs;
    uint64_t nblocks = (size + bs - 1) / bs, pos = 0;
    struct sink s;
    struct map m;
    char *buf;
    size_t i;
    int err;

    s.fd = fd;
    s.mem = mem;
    s.remaining = size;
    if (le32(&in->i_flags) & EXT4_INLINE_DATA_FL) {
        const uint8_t *val;
        uint32_t vlen = 0;
        err = sink_write(&s, in->i_block, size < 60 ? size : 60);
        if (err == 0 && size > 60 && ibody_xattr(fs, xi, 7, "data", &val, &vlen) == 0)
            err = sink_write(&s, val, vlen);
        return err;
    }
    err = build_map(fs, xi, &m);
    if (err)
        return err;
    buf = calloc(1, (size_t)chunk);
    if (buf == NULL) {
        free(m.r);
        return ENOMEM;
    }
    for (i = 0; i < m.n && err == 0 && pos < nblocks; i++) {
        struct run *r = &m.r[i];
        uint64_t l = r->lblk, len = r->len, done = 0;
        if (l < pos)
            continue;
        if (l > pos) {
            err = sink_zeros(&s, buf, chunk, (l - pos) * bs);
            pos = l;
        }
        if (l + len > nblocks)
            len = nblocks - l;
        while (err == 0 && done < len) {
            uint64_t n = len - done;
            if (n > COPY_CHUNK_BLOCKS)
                n = COPY_CHUNK_BLOCKS;
            if (r->unwritten) {
                memset(buf, 0, (size_t)(n * bs));
            } else {
                err = fs_read_run(fs, r->pblk + done, n, buf);
                if (err)
                    break;
            }
            err = sink_write(&s, buf, n * bs);
            /* the read buffer doubles as the zero source, keep it clean */
            memset(buf, 0, (size_t)(n * bs));
            done += n;
        }
        pos = l + len;
    }
    if (err == 0 && pos < nblocks)
        err = sink_zeros(&s, buf, chunk, (nblocks - pos) * bs);
    free(buf);
    free(m.r);
    return err;
}

/* reads a small file or symlink target fully into memory */
static int read_small(struct fs *fs, const struct xinode *xi, char **out, uint64_t *len_out)
{
    const struct ext4_inode *in = &xi->u.in;
    uint64_t size = inode_size(in);
    uint32_t flags = le32(&in->i_flags);
    char *buf;
    int err;

    if (size > 65536)
        return EFBIG;
    buf = calloc(1, (size_t)size + 1);
    if (buf == NULL)
        return ENOMEM;
    /* fast symlinks keep the target in i_block itself */
    if ((inode_mode(in) & EXT4_S_IFMT) == EXT4_S_IFLNK &&
        !(flags & (EXT4_EXTENTS_FL | EXT4_INLINE_DATA_FL)) && size < 60) {
        memcpy(buf, in->i_block, (size_t)size);
        *out = buf;
        *len_out = size;
        return 0;
    }
    err = copy_content(fs, xi, -1, buf);
    if (err) {
        free(buf);
        return err;
    }
    *out = buf;
    *len_out = size;
    return 0;
}

/* ---- directories ---- */

/* returns nonzero to stop the walk, that value is passed back */
typedef int (*dirent_cb)(void *ctx, uint32_t ino, const char *name, uint8_t nlen, uint8_t ftype);

static int parse_dirents(const uint8_t *buf, uint32_t len, int csum_tail, dirent_cb cb, void *ctx)
{
    uint32_t p = 0, limit = len;

    if (csum_tail && limit >= 12) {
        const uint8_t *tail = buf + limit - 12;
        if (le32(tail) == 0 && tail[4] == 12 && tail[5] == 0 && tail[6] == 0 && tail[7] == EXT4_FT_DIR_CSUM)
            limit -= 12;
    }
    while (p + 8 <= limit) {
        const struct ext4_dir_entry_2 *de = (const struct ext4_dir_entry_2 *)(buf + p);
        uint16_t reclen = le16(&de->rec_len);
        uint32_t ino = le32(&de->inode);
        if (reclen < 8 || p + reclen > limit)
            break;
        if (ino != 0 && de->name_len != 0 && 8u + de->name_len <= reclen) {
            int r = cb(ctx, ino, de->name, de->name_len, de->file_type);
            if (r)
                return r;
        }
        p += reclen;
    }
    return 0;
}

/* htree index blocks look like one empty entry to a linear reader, so they are skipped */
static int dir_iterate(struct fs *fs, uint32_t dino, const struct xinode *xi, dirent_cb cb, void *ctx)
{
    const struct ext4_inode *in = &xi->u.in;
    uint64_t nblocks = (inode_size(in) + fs->block_size - 1) / fs->block_size;
    struct map m;
    uint8_t *buf;
    size_t i;
    int err, r = 0;

    if (le32(&in->i_flags) & EXT4_INLINE_DATA_FL) {
        const uint8_t *val;
        uint32_t vlen = 0, parent = le32(&in->i_block[0]);
        /* inline dirs store no . or .. entries, the parent sits in the first word */
        r = cb(ctx, dino, ".", 1, 2);
        if (r == 0)
            r = cb(ctx, parent, "..", 2, 2);
        if (r == 0)
            r = parse_dirents((const uint8_t *)in->i_block + 4, 56, 0, cb, ctx);
        if (r == 0 && ibody_xattr(fs, xi, 7, "data", &val, &vlen) == 0 && vlen >= 8)
            r = parse_dirents(val, vlen, 0, cb, ctx);
        return r;
    }
    err = build_map(fs, xi, &m);
    if (err)
        return -err;
    buf = malloc(fs->block_size);
    if (buf == NULL) {
        free(m.r);
        return -ENOMEM;
    }
    for (i = 0; i < m.n && r == 0; i++) {
        uint64_t j;
        if (m.r[i].unwritten)
            continue;
        for (j = 0; j < m.r[i].len && m.r[i].lblk + j < nblocks && r == 0; j++) {
            err = fs_read_block(fs, m.r[i].pblk + j, buf);
            if (err) {
                r = -err;
                break;
            }
            r = parse_dirents(buf, fs->block_size, 1, cb, ctx);
        }
    }
    free(buf);
    free(m.r);
    return r;
}

struct lookup_ctx {
    const char *name;
    size_t nlen;
    uint32_t ino;
};

static int lookup_cb(void *vctx, uint32_t ino, const char *name, uint8_t nlen, uint8_t ftype)
{
    struct lookup_ctx *c = (struct lookup_ctx *)vctx;
    (void)ftype;
    if (nlen == c->nlen && memcmp(name, c->name, nlen) == 0) {
        c->ino = ino;
        return 1;
    }
    return 0;
}

static int dir_lookup(struct fs *fs, uint32_t dino, const struct xinode *dir, const char *name, uint32_t *ino_out)
{
    struct lookup_ctx c;
    int r;
    c.name = name;
    c.nlen = strlen(name);
    c.ino = 0;
    r = dir_iterate(fs, dino, dir, lookup_cb, &c);
    if (r == 1) {
        *ino_out = c.ino;
        return 0;
    }
    return r < 0 ? -r : ENOENT;
}

/* walks a path from the root, following symlinks in the middle and optionally at the end */
static int resolve_path(struct fs *fs, const char *path, int follow_last, uint32_t *ino_out, struct xinode *out)
{
    struct xinode cur, child;
    uint32_t ino = EXT4_ROOT_INO, cino;
    char *owned = strdup(path), *p;
    int hops = 0, err;

    if (owned == NULL)
        return ENOMEM;
    err = read_inode(fs, ino, &cur);
    p = owned;
    while (err == 0) {
        char name[256];
        size_t n = 0;
        int last;
        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        while (p[n] != '\0' && p[n] != '/')
            n++;
        if (n >= sizeof(name)) {
            err = ENAMETOOLONG;
            break;
        }
        memcpy(name, p, n);
        name[n] = '\0';
        p += n;
        while (*p == '/')
            p++;
        last = (*p == '\0');
        if ((inode_mode(&cur.u.in) & EXT4_S_IFMT) != EXT4_S_IFDIR) {
            err = ENOTDIR;
            break;
        }
        err = dir_lookup(fs, ino, &cur, name, &cino);
        if (err == 0)
            err = read_inode(fs, cino, &child);
        if (err)
            break;
        if ((inode_mode(&child.u.in) & EXT4_S_IFMT) == EXT4_S_IFLNK && (!last || follow_last)) {
            char *target, *np;
            uint64_t tlen;
            if (++hops > MAX_SYMLINK_HOPS) {
                err = ELOOP;
                break;
            }
            err = read_small(fs, &child, &target, &tlen);
            if (err)
                break;
            np = malloc((size_t)tlen + strlen(p) + 2);
            if (np == NULL) {
                free(target);
                err = ENOMEM;
                break;
            }
            memcpy(np, target, (size_t)tlen);
            np[tlen] = '/';
            strcpy(np + tlen + 1, p);
            if (target[0] == '/') {
                ino = EXT4_ROOT_INO;
                err = read_inode(fs, ino, &cur);
            }
            free(target);
            free(owned);
            owned = p = np;
            continue;
        }
        ino = cino;
        cur = child;
    }
    free(owned);
    if (err)
        return err;
    *ino_out = ino;
    *out = cur;
    return 0;
}

/* ---- journal replay into the overlay ---- */

struct jtag {
    uint64_t fsblk;
    uint32_t jblk;
    int escaped;
};

struct jvec {
    struct jtag *v;
    size_t n, cap;
};

static int jvec_add(struct jvec *jv, uint64_t fsblk, uint32_t jblk, int escaped)
{
    if (jv->n == jv->cap) {
        size_t cap = jv->cap ? jv->cap * 2 : 256;
        struct jtag *v = realloc(jv->v, cap * sizeof(*v));
        if (v == NULL)
            return ENOMEM;
        jv->v = v;
        jv->cap = cap;
    }
    jv->v[jv->n].fsblk = fsblk;
    jv->v[jv->n].jblk = jblk;
    jv->v[jv->n].escaped = escaped;
    jv->n++;
    return 0;
}

static int journal_replay(struct fs *fs)
{
    struct xinode ji;
    struct map m;
    uint8_t *blk = NULL;
    struct jvec writes, revokes;
    uint32_t maxlen, first, start, seq, pos, features = 0, tagsz, tail, walked = 0, ntx = 0;
    uint32_t first_seq;
    size_t i;
    int err;

    if (!(fs->compat & COMPAT_HAS_JOURNAL) || !(fs->incompat & INCOMPAT_RECOVER))
        return 0;
    if (fs->incompat & INCOMPAT_JOURNAL_DEV) {
        fprintf(stderr, "ext4tool: note: external journal needs recovery, not replayed, newest data may be missing\n");
        return 0;
    }
    err = read_inode(fs, le32(fs->sb + SB_JOURNAL_INUM), &ji);
    if (err == 0)
        err = build_map(fs, &ji, &m);
    if (err)
        return err;
    fs->jlen = (uint32_t)(inode_size(&ji.u.in) / fs->block_size);
    fs->jmap = calloc(fs->jlen ? fs->jlen : 1, sizeof(*fs->jmap));
    if (fs->jmap == NULL) {
        free(m.r);
        return ENOMEM;
    }
    for (i = 0; i < m.n; i++) {
        uint64_t j;
        for (j = 0; j < m.r[i].len && m.r[i].lblk + j < fs->jlen; j++)
            fs->jmap[m.r[i].lblk + j] = m.r[i].pblk + j;
    }
    free(m.r);

    blk = malloc(fs->block_size);
    if (blk == NULL)
        return ENOMEM;
    memset(&writes, 0, sizeof(writes));
    memset(&revokes, 0, sizeof(revokes));
    err = journal_read(fs, 0, blk);
    if (err)
        goto out;
    if (be32(blk) != JBD2_MAGIC || (be32(blk + 4) != JBD2_SUPERBLOCK_V1 && be32(blk + 4) != JBD2_SUPERBLOCK_V2) ||
        be32(blk + 0x0c) != fs->block_size) {
        fprintf(stderr, "ext4tool: note: journal superblock not recognised, not replayed\n");
        goto out;
    }
    maxlen = be32(blk + 0x10);
    first = be32(blk + 0x14);
    seq = first_seq = be32(blk + 0x18);
    start = be32(blk + 0x1c);
    if (be32(blk + 4) == JBD2_SUPERBLOCK_V2)
        features = be32(blk + 0x28);
    if (maxlen > fs->jlen)
        maxlen = fs->jlen;
    if (start == 0 || first == 0 || first >= maxlen || start >= maxlen)
        goto out;
    if (features & JBD2_INCOMPAT_CSUM_V3)
        tagsz = 16;
    else
        tagsz = (features & JBD2_INCOMPAT_64BIT) ? 12 : 8;
    tail = (features & (JBD2_INCOMPAT_CSUM_V2 | JBD2_INCOMPAT_CSUM_V3)) ? 4 : 0;

    /* transactions are applied only once their commit block is seen */
    pos = start;
    while (walked++ < maxlen) {
        uint32_t btype;
        if (journal_read(fs, pos, blk) != 0)
            break;
        if (be32(blk) != JBD2_MAGIC || be32(blk + 8) != seq)
            break;
        btype = be32(blk + 4);
        if (btype == JBD2_DESCRIPTOR_BLOCK) {
            uint32_t p = 12, limit = fs->block_size - tail;
            uint32_t dpos = pos + 1;
            if (dpos >= maxlen)
                dpos = first;
            while (p + tagsz <= limit) {
                uint64_t fsblk;
                uint32_t flags;
                if (features & JBD2_INCOMPAT_CSUM_V3) {
                    fsblk = be32(blk + p);
                    flags = be32(blk + p + 4);
                    if (features & JBD2_INCOMPAT_64BIT)
                        fsblk |= (uint64_t)be32(blk + p + 8) << 32;
                } else {
                    fsblk = be32(blk + p);
                    flags = be16(blk + p + 6);
                    if (features & JBD2_INCOMPAT_64BIT)
                        fsblk |= (uint64_t)be32(blk + p + 8) << 32;
                }
                p += tagsz;
                if (!(flags & JBD2_FLAG_SAME_UUID))
                    p += 16;
                err = jvec_add(&writes, fsblk, dpos, (flags & JBD2_FLAG_ESCAPE) != 0);
                if (err)
                    goto out;
                if (++dpos >= maxlen)
                    dpos = first;
                walked++;
                if (flags & JBD2_FLAG_LAST_TAG)
                    break;
            }
            pos = dpos;
            continue;
        } else if (btype == JBD2_REVOKE_BLOCK) {
            uint32_t count = be32(blk + 12), p = 16;
            uint32_t w = (features & JBD2_INCOMPAT_64BIT) ? 8 : 4;
            if (count > fs->block_size)
                count = fs->block_size;
            for (; p + w <= count; p += w) {
                uint64_t rb = be32(blk + p);
                if (w == 8)
                    rb = (rb << 32) | be32(blk + p + 4);
                err = jvec_add(&revokes, rb, 0, 0);
                if (err)
                    goto out;
            }
        } else if (btype == JBD2_COMMIT_BLOCK) {
            /* a revoke in transaction T cancels copies logged in T and earlier */
            for (i = 0; i < writes.n && err == 0; i++)
                err = ovl_put(fs, writes.v[i].fsblk, writes.v[i].jblk, writes.v[i].escaped);
            if (err)
                goto out;
            for (i = 0; i < revokes.n; i++)
                ovl_del(fs, revokes.v[i].fsblk);
            writes.n = 0;
            revokes.n = 0;
            seq++;
            ntx++;
        } else {
            break;
        }
        if (++pos >= maxlen)
            pos = first;
    }
    if (ntx != 0) {
        /* the superblock itself may have a newer copy in the journal */
        uint32_t sbblk = fs->block_size == 1024 ? 1 : 0;
        uint32_t sboff = fs->block_size == 1024 ? 0 : 1024;
        uint8_t saved[1024];
        memcpy(saved, fs->sb, sizeof(saved));
        if (ovl_find(fs, sbblk) != NULL) {
            if (fs_read_bytes(fs, sbblk, sboff, fs->sb, sizeof(fs->sb)) != 0 || fs_setup_geometry(fs) != 0) {
                memcpy(fs->sb, saved, sizeof(saved));
                fs_setup_geometry(fs);
            }
        }
        fprintf(stderr, "ext4tool: note: journal needed recovery, %zu block(s) from %u committed transaction(s) %u..%u applied in memory, device untouched\n",
            fs->ovl_live, ntx, first_seq, first_seq + ntx - 1);
    }
out:
    free(writes.v);
    free(revokes.v);
    free(blk);
    return err;
}

static int fs_open(struct fs *fs, const char *dev)
{
    int err;

    memset(fs, 0, sizeof(*fs));
    fs->fd = open(dev, O_RDONLY);
    if (fs->fd < 0)
        return errno;
    if (read_exact(fs->fd, fs->sb, sizeof(fs->sb), 1024) != 0)
        return EIO;
    err = fs_setup_geometry(fs);
    if (err)
        return err;
    err = journal_replay(fs);
    if (err)
        fprintf(stderr, "ext4tool: note: journal replay failed (%s), reading the device as is\n", strerror(err));
    return 0;
}

/* ---- commands ---- */

static char type_char(uint16_t mode)
{
    switch (mode & EXT4_S_IFMT) {
    case EXT4_S_IFREG: return '-';
    case EXT4_S_IFDIR: return 'd';
    case EXT4_S_IFLNK: return 'l';
    case EXT4_S_IFCHR: return 'c';
    case EXT4_S_IFBLK: return 'b';
    case EXT4_S_IFIFO: return 'p';
    case EXT4_S_IFSOCK: return 's';
    default: return '?';
    }
}

static void print_mode(uint16_t mode)
{
    static const unsigned bits[] = { 0400, 0200, 0100, 0040, 0020, 0010, 0004, 0002, 0001 };
    int i;
    putchar(type_char(mode));
    for (i = 0; i < 9; i++)
        putchar((mode & bits[i]) ? "rwx"[i % 3] : '-');
}

static int cmd_stat(struct fs *fs, const char *path)
{
    struct xinode xi;
    const struct ext4_inode *in = &xi.u.in;
    const struct ext4_extent_header *eh;
    uint64_t inode_pblk = 0;
    uint32_t inode_off = 0;
    uint32_t ino;
    int err = resolve_path(fs, path, 0, &ino, &xi);
    if (err)
        return err;
    err = inode_location(fs, ino, &inode_pblk, &inode_off);
    if (err)
        return err;
    printf("inode: %u\n", ino);
    printf("inode_table_block: %llu\n", (unsigned long long)inode_pblk);
    printf("inode_table_offset: %u\n", inode_off);
    printf("mode: ");
    print_mode(inode_mode(in));
    printf(" 0%o\n", inode_mode(in) & 07777);
    printf("uid: %u\n", le16(&in->i_uid));
    printf("gid: %u\n", le16(&in->i_gid));
    printf("size: %llu\n", (unsigned long long)inode_size(in));
    printf("links: %u\n", le16(&in->i_links_count));
    printf("blocks512: %u\n", le32(&in->i_blocks_lo));
    printf("flags: 0x%x\n", le32(&in->i_flags));
    printf("mtime: %d\n", (int32_t)le32(&in->i_mtime));
    eh = (const struct ext4_extent_header *)in->i_block;
    if (le32(&in->i_flags) & EXT4_EXTENTS_FL) {
        printf("extent_magic: 0x%x\n", le16(&eh->eh_magic));
        printf("extent_entries: %u\n", le16(&eh->eh_entries));
        printf("extent_depth: %u\n", le16(&eh->eh_depth));
    }
    return 0;
}

static int ls_cb(void *ctx, uint32_t ino, const char *name, uint8_t nlen, uint8_t ftype)
{
    (void)ctx;
    printf("%10u %u %.*s\n", ino, ftype, nlen, name);
    return 0;
}

static int cmd_ls(struct fs *fs, const char *path)
{
    struct xinode dir;
    uint32_t ino;
    int r, err = resolve_path(fs, path, 1, &ino, &dir);

    if (err)
        return err;
    if ((inode_mode(&dir.u.in) & EXT4_S_IFMT) != EXT4_S_IFDIR)
        return ENOTDIR;
    r = dir_iterate(fs, ino, &dir, ls_cb, NULL);
    return r < 0 ? -r : 0;
}

static int cmd_cat(struct fs *fs, const char *path)
{
    struct xinode xi;
    uint32_t ino;
    int err = resolve_path(fs, path, 1, &ino, &xi);

    if (err)
        return err;
    if ((inode_mode(&xi.u.in) & EXT4_S_IFMT) == EXT4_S_IFDIR)
        return EISDIR;
    if ((inode_mode(&xi.u.in) & EXT4_S_IFMT) != EXT4_S_IFREG)
        return EINVAL;
    return copy_content(fs, &xi, STDOUT_FILENO, NULL);
}

struct cp_ctx {
    struct fs *fs;
    const char *src;
    const char *dst;
    int failures;
};

static int copy_node(struct fs *fs, uint32_t ino, const struct xinode *xi, const char *src, const char *dst, int recursive, int *failures);

static char *join(const char *a, const char *b, size_t blen)
{
    size_t alen = strlen(a);
    char *s = malloc(alen + blen + 2);
    if (s == NULL)
        return NULL;
    memcpy(s, a, alen);
    if (alen == 0 || a[alen - 1] != '/')
        s[alen++] = '/';
    memcpy(s + alen, b, blen);
    s[alen + blen] = '\0';
    return s;
}

static int cp_cb(void *vctx, uint32_t ino, const char *name, uint8_t nlen, uint8_t ftype)
{
    struct cp_ctx *c = (struct cp_ctx *)vctx;
    struct xinode xi;
    char *src, *dst;
    int err;

    (void)ftype;
    if ((nlen == 1 && name[0] == '.') || (nlen == 2 && name[0] == '.' && name[1] == '.'))
        return 0;
    if (memchr(name, '/', nlen) != NULL || memchr(name, '\0', nlen) != NULL) {
        fprintf(stderr, "ext4tool: %s: skipping entry with an unusable name\n", c->src);
        c->failures++;
        return 0;
    }
    src = join(c->src, name, nlen);
    dst = join(c->dst, name, nlen);
    if (src == NULL || dst == NULL) {
        free(src);
        free(dst);
        return -ENOMEM;
    }
    err = read_inode(c->fs, ino, &xi);
    if (err) {
        fprintf(stderr, "ext4tool: %s: %s\n", src, strerror(err));
        c->failures++;
    } else {
        copy_node(c->fs, ino, &xi, src, dst, 1, &c->failures);
    }
    free(src);
    free(dst);
    return 0;
}

static void set_times(const char *dst, const struct ext4_inode *in)
{
    struct timeval tv[2];
    tv[0].tv_sec = (int32_t)le32(&in->i_atime);
    tv[0].tv_usec = 0;
    tv[1].tv_sec = (int32_t)le32(&in->i_mtime);
    tv[1].tv_usec = 0;
    utimes(dst, tv);
}

static int copy_node(struct fs *fs, uint32_t ino, const struct xinode *xi, const char *src, const char *dst, int recursive, int *failures)
{
    const struct ext4_inode *in = &xi->u.in;
    uint16_t mode = inode_mode(in);
    int err = 0;

    if ((le32(&in->i_flags) & EXT4_ENCRYPT_FL) && (mode & EXT4_S_IFMT) != EXT4_S_IFLNK) {
        fprintf(stderr, "ext4tool: %s: encrypted, skipped\n", src);
        (*failures)++;
        return EPERM;
    }
    switch (mode & EXT4_S_IFMT) {
    case EXT4_S_IFREG: {
        int fd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd < 0) {
            err = errno;
            break;
        }
        err = copy_content(fs, xi, fd, NULL);
        fchmod(fd, mode & 07777);
        if (close(fd) != 0 && err == 0)
            err = errno;
        if (err == 0)
            set_times(dst, in);
        break;
    }
    case EXT4_S_IFDIR: {
        struct cp_ctx c;
        struct stat st;
        int r;
        if (!recursive) {
            err = EISDIR;
            break;
        }
        if (mkdir(dst, 0700) != 0 && !(errno == EEXIST && stat(dst, &st) == 0 && S_ISDIR(st.st_mode))) {
            err = errno;
            break;
        }
        c.fs = fs;
        c.src = src;
        c.dst = dst;
        c.failures = 0;
        r = dir_iterate(fs, ino, xi, cp_cb, &c);
        *failures += c.failures;
        if (r < 0)
            err = -r;
        chmod(dst, mode & 07777);
        set_times(dst, in);
        break;
    }
    case EXT4_S_IFLNK: {
        char *target;
        uint64_t tlen;
        err = read_small(fs, xi, &target, &tlen);
        if (err)
            break;
        if (symlink(target, dst) != 0)
            err = errno;
        free(target);
        break;
    }
    default:
        fprintf(stderr, "ext4tool: %s: special file (%c), skipped\n", src, type_char(mode));
        return 0;
    }
    if (err) {
        fprintf(stderr, "ext4tool: %s: %s\n", src, strerror(err));
        (*failures)++;
    }
    return err;
}

static int cmd_cp(struct fs *fs, const char *path, const char *destdir, int recursive)
{
    struct xinode xi;
    const char *base, *end;
    char *dst;
    uint32_t ino;
    int failures = 0;
    int err = resolve_path(fs, path, 0, &ino, &xi);

    if (err)
        return err;
    /* copy into destdir/basename, or into destdir itself for the root */
    end = path + strlen(path);
    while (end > path && end[-1] == '/')
        end--;
    base = end;
    while (base > path && base[-1] != '/')
        base--;
    if (end == base || (end - base == 1 && base[0] == '.') || (end - base == 2 && base[0] == '.' && base[1] == '.')) {
        if ((inode_mode(&xi.u.in) & EXT4_S_IFMT) != EXT4_S_IFDIR)
            return EINVAL;
        dst = strdup(destdir);
    } else {
        dst = join(destdir, base, (size_t)(end - base));
    }
    if (dst == NULL)
        return ENOMEM;
    copy_node(fs, ino, &xi, path, dst, recursive, &failures);
    free(dst);
    if (failures != 0) {
        fprintf(stderr, "ext4tool: %d item(s) could not be copied\n", failures);
        return -1;
    }
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: ext4tool stat|ls|cat device path\n"
        "       ext4tool cp [-R] device path destdir\n"
        "Read-only, the device is never written. A journal that needs recovery\n"
        "is replayed in memory only.\n"
        "example: sudo ext4tool cp -R /dev/rdisk4s2 /private/var/log .\n");
}

int main(int argc, char **argv)
{
    struct fs fs;
    const char *cmd, *dev, *path, *dest = NULL;
    int recursive = 0, err, argi = 2;

    if (argc < 4) {
        usage();
        return 2;
    }
    cmd = argv[1];
    if (strcmp(cmd, "cp") == 0) {
        if (argi < argc && strcmp(argv[argi], "-R") == 0) {
            recursive = 1;
            argi++;
        }
        if (argc - argi != 3) {
            usage();
            return 2;
        }
        dest = argv[argi + 2];
    } else if (strcmp(cmd, "stat") != 0 && strcmp(cmd, "ls") != 0 && strcmp(cmd, "cat") != 0) {
        usage();
        return 2;
    } else if (argc != 4) {
        usage();
        return 2;
    }
    dev = argv[argi];
    path = argv[argi + 1];
    err = fs_open(&fs, dev);
    if (err) {
        fprintf(stderr, "ext4tool: open %s: %s\n", dev, strerror(err));
        return 1;
    }
    if (strcmp(cmd, "stat") == 0)
        err = cmd_stat(&fs, path);
    else if (strcmp(cmd, "ls") == 0)
        err = cmd_ls(&fs, path);
    else if (strcmp(cmd, "cat") == 0)
        err = cmd_cat(&fs, path);
    else
        err = cmd_cp(&fs, path, dest, recursive);
    close(fs.fd);
    if (err == -1)
        return 1;
    if (err) {
        fprintf(stderr, "ext4tool: %s: %s\n", path, strerror(err));
        return 1;
    }
    return 0;
}
