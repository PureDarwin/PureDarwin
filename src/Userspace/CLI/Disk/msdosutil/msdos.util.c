// msdos.util - the loadable_fs(5) probe diskarbitrationd runs for FAT volumes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// msdos.util -p <bsdname> [removable|fixed] [readonly|writable] prints the label from the boot sector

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

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

int main(int argc, char *argv[])
{
    uint8_t bs[512];
    uint16_t bps;
    const uint8_t *label;
    int len;

    if (argc < 3 || argv[1][0] != '-') {
        fprintf(stderr, "usage: %s -p <device> [removable|fixed] [readonly|writable]\n", getprogname());
        return FSUR_INVAL;
    }
    if (openDevice(argv[2]) != 0 || readAt(0, bs, sizeof(bs)) != 0)
        return FSUR_UNRECOGNIZED;
    bps = le16(bs + 11);
    // a jump, the boot signature and a sane sector size and cluster size
    if ((bs[0] != 0xEB && bs[0] != 0xE9) || bs[510] != 0x55 || bs[511] != 0xAA ||
        (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) || bs[13] == 0 || (bs[13] & (bs[13] - 1)) != 0 ||
        le16(bs + 14) == 0 || bs[16] == 0)
        return FSUR_UNRECOGNIZED;
    if (argv[1][1] != FSUC_PROBE)
        return argv[1][1] == 'q' ? FSUR_IO_SUCCESS : FSUR_INVAL;
    // FAT32 keeps its extended BPB after the 32-bit FAT size, a zero 16-bit FAT size marks it
    label = le16(bs + 22) == 0 ? bs + 0x47 : bs + 0x2B;
    if (label[-5] == 0x29) {
        for (len = 11; len > 0 && label[len - 1] == ' '; len--)
            ;
        if (len > 0 && memcmp(label, "NO NAME", 7) != 0)
            printf("%.*s", len, (const char *)label);
    }
    putchar('\n');
    return FSUR_RECOGNIZED;
}
