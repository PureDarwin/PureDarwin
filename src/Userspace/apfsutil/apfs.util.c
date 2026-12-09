// apfs.util - the loadable_fs(5) probe diskarbitrationd runs for APFS volumes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// apfs.util -p|-k <bsdname> [removable|fixed] [readonly|writable], offsets from Apple's published APFS
// reference. A volume's media starts with its volume superblock or, as PD's APFS driver publishes it,
// with the container superblock, then the volume is found through the object map. The driver gives
// each volume its own media, slice N for nx_fs_oid[N - 1].

#include <sys/disk.h>
#include <sys/ioctl.h>
#include <sys/loadable_fs.h>
#include <sys/param.h>

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fd = -1;
static uint32_t devBlock = 512;

// disk devices take whole blocks only, read the blocks around the range
static int readAt(uint64_t off, void *buf, size_t len)
{
    uint64_t start = off / devBlock * devBlock;
    size_t span = (size_t)((off + len + devBlock - 1) / devBlock * devBlock - start);
    uint8_t *tmp = malloc(span);
    int ok;

    if (tmp == NULL)
        return -1;
    ok = pread(fd, tmp, span, (off_t)start) == (ssize_t)span;
    if (ok)
        memcpy(buf, tmp + (off - start), len);
    free(tmp);
    return ok ? 0 : -1;
}

static int openDevice(const char *bsd)
{
    char path[MAXPATHLEN];

    snprintf(path, sizeof(path), "/dev/r%s", bsd);
    fd = open(path, O_RDONLY);
    if (fd < 0)
        fd = open(bsd, O_RDONLY);
    if (fd < 0)
        return -1;
    if (ioctl(fd, DKIOCGETBLOCKSIZE, &devBlock) != 0 || devBlock == 0 || devBlock > 65536)
        devBlock = 512;
    return 0;
}

#define kVolMagic 0x42535041    // APSB, little-endian
#define kNXMagic 0x4253584E     // NXSB
#define kNXBlockSize 36
#define kNXOmap 0xA0
#define kNXFirstFS 0xB8
#define kOmapTree 0x30
#define kNodeFlags 32
#define kNodeKeys 36
#define kNodeTOC 40
#define kNodeData 56
#define kNodeRoot 1
#define kNodeLeaf 2
#define kNodeFixed 4
#define kVolUUID 0xF0
#define kVolName 0x2C0

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

// the physical block of a virtual object, walking the object map's B-tree of fixed {oid, xid} keys
static uint64_t omapLookup(uint64_t treeBlock, uint32_t bs, uint64_t oid)
{
    uint8_t *node = malloc(bs);
    uint64_t found = 0;

    for (int depth = 0; node != NULL && depth < 8; depth++) {
        if (readAt(treeBlock * bs, node, bs) != 0)
            break;
        uint16_t flags = le16(node + kNodeFlags);
        uint32_t n = le32(node + kNodeKeys);
        const uint8_t *toc = node + kNodeData + le16(node + kNodeTOC);
        const uint8_t *keys = toc + le16(node + kNodeTOC + 2);
        const uint8_t *vals = node + bs - ((flags & kNodeRoot) ? 40 : 0);
        uint64_t best = 0, bestXid = 0;
        int have = 0;

        if (!(flags & kNodeFixed) || (size_t)(keys - node) >= bs)
            break;
        for (uint32_t i = 0; i < n && (size_t)(toc + i * 4 + 4 - node) <= bs; i++) {
            const uint8_t *k = keys + le16(toc + i * 4), *v = vals - le16(toc + i * 4 + 2);
            uint64_t koid = le64(k), kxid = le64(k + 8);

            if (k + 16 > node + bs || v < node || v + 16 > node + bs)
                continue;
            if (flags & kNodeLeaf) {
                if (koid == oid && (!have || kxid >= bestXid)) {
                    best = le64(v + 8);
                    bestXid = kxid;
                    have = 1;
                }
            } else if (koid <= oid) {
                best = le64(v);
                have = 1;
            }
        }
        if (!have)
            break;
        if (flags & kNodeLeaf) {
            found = best;
            break;
        }
        treeBlock = best;
    }
    free(node);
    return found;
}

// the nx_fs_oid slot of a volume's media, from the slice number of diskMsN
static unsigned volumeSlot(const char *bsd)
{
    const char *s = strrchr(bsd, 's');
    unsigned n = 0;

    if (s == NULL || s[1] < '1' || s[1] > '9')
        return 0;
    for (s++; *s >= '0' && *s <= '9'; s++)
        n = n * 10 + (unsigned)(*s - '0');
    return *s == 0 && n >= 1 && n <= 100 ? n - 1 : 0;
}

// the volume superblock into sb, from the media start or through the container
static int readVolume(uint8_t *sb, size_t len, unsigned slot)
{
    uint8_t omap[64];
    uint32_t bs;
    uint64_t block;

    if (readAt(0, sb, len) != 0)
        return -1;
    if (le32(sb + 32) == kVolMagic)
        return 0;
    if (le32(sb + 32) != kNXMagic)
        return -1;
    bs = le32(sb + kNXBlockSize);
    if (bs < 4096 || bs > 65536 || le64(sb + kNXFirstFS + slot * 8) == 0)
        return -1;
    if (readAt(le64(sb + kNXOmap) * bs, omap, sizeof(omap)) != 0)
        return -1;
    block = omapLookup(le64(omap + kOmapTree), bs, le64(sb + kNXFirstFS + slot * 8));
    if (block == 0 || readAt(block * bs, sb, len) != 0)
        return -1;
    return le32(sb + 32) == kVolMagic ? 0 : -1;
}

int main(int argc, char *argv[])
{
    uint8_t sb[1024];

    if (argc < 3 || argv[1][0] != '-') {
        fprintf(stderr, "usage: %s -p|-k <device> [removable|fixed] [readonly|writable]\n", getprogname());
        return FSUR_INVAL;
    }
    if (openDevice(argv[2]) != 0 || readVolume(sb, sizeof(sb), volumeSlot(argv[2])) != 0)
        return FSUR_UNRECOGNIZED;
    switch (argv[1][1]) {
    case FSUC_PROBE:
        printf("%.*s\n", 255, (const char *)sb + kVolName);
        return FSUR_RECOGNIZED;
    case 'k': {
        const uint8_t *u = sb + kVolUUID;
        printf("%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X\n", u[0], u[1], u[2], u[3],
            u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
        return FSUR_IO_SUCCESS;
    }
    case 'q':
        return FSUR_IO_SUCCESS;
    default:
        return FSUR_INVAL;
    }
}
