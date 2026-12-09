// hfs.util - the loadable_fs(5) probe diskarbitrationd runs for HFS+ volumes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// hfs.util -p|-q <bsdname> [removable|fixed] [readonly|writable], the layout is the one in TN1150.
// -p prints the volume name, taken from the root folder's catalog key, -q reports a clean unmount.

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

#define kVolumeHeaderOffset 1024
#define kSigHFSPlus 0x482B    // H+
#define kSigHFSX 0x4858       // HX
#define kUnmountedBit (1u << 8)

static int fd = -1;
static uint32_t devBlock = 512;

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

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

// byte offset on the volume of a byte in the catalog file, through its first eight extents
static int catalogOffset(const uint8_t *vh, uint64_t at, uint64_t *out)
{
    uint32_t blockSize = be32(vh + 0x28);
    const uint8_t *ext = vh + 0x110 + 0x10;
    uint64_t block = at / blockSize;

    for (int i = 0; i < 8; i++) {
        uint32_t start = be32(ext + i * 8), count = be32(ext + i * 8 + 4);

        if (block < count) {
            *out = (uint64_t)(start + block) * blockSize + at % blockSize;
            return 0;
        }
        block -= count;
    }
    return -1;
}

static void putUTF8(uint32_t c)
{
    if (c < 0x80)
        putchar((int)c);
    else if (c < 0x800) {
        putchar(0xC0 | (c >> 6));
        putchar(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        putchar(0xE0 | (c >> 12));
        putchar(0x80 | ((c >> 6) & 0x3F));
        putchar(0x80 | (c & 0x3F));
    } else {
        putchar(0xF0 | (c >> 18));
        putchar(0x80 | ((c >> 12) & 0x3F));
        putchar(0x80 | ((c >> 6) & 0x3F));
        putchar(0x80 | (c & 0x3F));
    }
}

// the first leaf record is the root folder, keyed by parent 1 and the volume name
static int printName(const uint8_t *vh)
{
    uint8_t header[0x30], *node;
    uint64_t off;
    uint32_t firstLeaf;
    uint16_t nodeSize, rec, len;

    if (catalogOffset(vh, 0, &off) != 0 || readAt(off, header, sizeof(header)) != 0)
        return -1;
    firstLeaf = be32(header + 14 + 10);
    nodeSize = be16(header + 14 + 18);
    if (nodeSize < 512 || firstLeaf == 0 || catalogOffset(vh, (uint64_t)firstLeaf * nodeSize, &off) != 0)
        return -1;
    node = malloc(nodeSize);
    if (node == NULL || readAt(off, node, nodeSize) != 0) {
        free(node);
        return -1;
    }
    rec = be16(node + nodeSize - 2);
    if ((int8_t)node[8] != -1 || rec + 8u > nodeSize || be32(node + rec + 2) != 1) {
        free(node);
        return -1;
    }
    len = be16(node + rec + 6);
    if (rec + 8u + len * 2u > nodeSize) {
        free(node);
        return -1;
    }
    for (uint16_t i = 0; i < len; i++) {
        uint32_t c = be16(node + rec + 8 + i * 2);

        if (c >= 0xD800 && c < 0xDC00 && i + 1 < len) {
            uint32_t lo = be16(node + rec + 8 + (i + 1) * 2);
            if (lo >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                i++;
            }
        }
        putUTF8(c);
    }
    putchar('\n');
    free(node);
    return 0;
}

int main(int argc, char *argv[])
{
    uint8_t vh[512];
    uint16_t sig;

    if (argc < 3 || argv[1][0] != '-') {
        fprintf(stderr, "usage: %s -p|-q <device> [removable|fixed] [readonly|writable]\n", getprogname());
        return FSUR_INVAL;
    }
    if (openDevice(argv[2]) != 0 || readAt(kVolumeHeaderOffset, vh, sizeof(vh)) != 0)
        return FSUR_UNRECOGNIZED;
    sig = be16(vh);
    if (sig != kSigHFSPlus && sig != kSigHFSX)
        return FSUR_UNRECOGNIZED;

    switch (argv[1][1]) {
    case FSUC_PROBE:
        // a volume without a readable name is still HFS+, the name is only a label
        printName(vh);
        return FSUR_RECOGNIZED;
    case 'q':
        return (be32(vh + 4) & kUnmountedBit) ? FSUR_IO_SUCCESS : FSUR_IO_FAIL;
    default:
        return FSUR_INVAL;
    }
}
