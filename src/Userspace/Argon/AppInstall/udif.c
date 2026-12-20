// udif.c - read a UDIF disk image (.dmg) into one flat buffer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "udif.h"

#include <CoreFoundation/CoreFoundation.h>
#include <bzlib.h>
#include <fcntl.h>
#include <lzfse.h>
#include <lzma.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

enum {
    kChunkZero = 0,
    kChunkRaw = 1,
    kChunkIgnore = 2,
    kChunkADC = 0x80000004,
    kChunkZlib = 0x80000005,
    kChunkBzip2 = 0x80000006,
    kChunkLzfse = 0x80000007,
    kChunkLzma = 0x80000008,
    kChunkComment = 0x7ffffffe,
    kChunkEnd = 0xffffffff,
};

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint64_t be64(const uint8_t *p)
{
    return (uint64_t)be32(p) << 32 | be32(p + 4);
}

// Apple Data Compression: literal runs and short back references
static int adcDecode(const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen)
{
    size_t i = 0, o = 0;

    while (i < inLen && o < outLen) {
        uint8_t b = in[i++];
        size_t len, off;

        if (b & 0x80) {
            len = (b & 0x7f) + 1;
            if (i + len > inLen || o + len > outLen)
                return -1;
            memcpy(out + o, in + i, len);
            i += len;
            o += len;
            continue;
        }
        if (b & 0x40) {
            if (i + 2 > inLen)
                return -1;
            len = (b & 0x3f) + 4;
            off = (size_t)in[i] << 8 | in[i + 1];
            i += 2;
        } else {
            if (i + 1 > inLen)
                return -1;
            len = ((b >> 2) & 0xf) + 3;
            off = (size_t)(b & 3) << 8 | in[i++];
        }
        if (off + 1 > o || o + len > outLen)
            return -1;
        for (size_t k = 0; k < len; k++, o++)
            out[o] = out[o - off - 1];
    }
    return 0;
}

static int decodeChunk(uint32_t type, const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen)
{
    switch (type) {
    case kChunkZero:
    case kChunkIgnore:
        return 0;    // the buffer starts zeroed
    case kChunkRaw:
        if (inLen < outLen)
            return -1;
        memcpy(out, in, outLen);
        return 0;
    case kChunkADC:
        return adcDecode(in, inLen, out, outLen);
    case kChunkZlib: {
        uLongf n = outLen;
        return uncompress(out, &n, in, inLen) == Z_OK ? 0 : -1;
    }
    case kChunkBzip2: {
        unsigned int n = (unsigned int)outLen;
        return BZ2_bzBuffToBuffDecompress((char *)out, &n, (char *)in, (unsigned int)inLen, 0, 0) == BZ_OK ? 0 : -1;
    }
    case kChunkLzfse:
        return lzfse_decode_buffer(out, outLen, in, inLen, NULL) == outLen ? 0 : -1;
    case kChunkLzma: {
        uint64_t memlimit = UINT64_MAX;
        size_t ip = 0, op = 0;
        lzma_ret r = lzma_stream_buffer_decode(&memlimit, 0, NULL, in, &ip, inLen, out, &op, outLen);
        return r == LZMA_OK ? 0 : -1;
    }
    default:
        fprintf(stderr, "hdiutil: unsupported chunk type 0x%x\n", type);
        return -1;
    }
}

static int decodeBlkx(const uint8_t *mish, size_t mishLen, const uint8_t *file, size_t fileLen,
    uint64_t dataFork, uint8_t *out, uint64_t outLen)
{
    if (mishLen < 204 || be32(mish) != 0x6d697368)
        return -1;
    uint64_t firstSector = be64(mish + 8);
    uint64_t dataOffset = be64(mish + 24);
    uint32_t count = be32(mish + 200);

    if (204 + (size_t)count * 40 > mishLen)
        return -1;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *c = mish + 204 + i * 40;
        uint32_t type = be32(c);
        uint64_t sector = firstSector + be64(c + 8);
        uint64_t sectors = be64(c + 16);
        uint64_t inOff = dataFork + dataOffset + be64(c + 24);
        uint64_t inLen = be64(c + 32);

        if (type == kChunkEnd)
            break;
        if (type == kChunkComment || sectors == 0)
            continue;
        if (inOff + inLen > fileLen || (sector + sectors) * 512 > outLen)
            return -1;
        if (decodeChunk(type, file + inOff, inLen, out + sector * 512, sectors * 512) != 0) {
            fprintf(stderr, "hdiutil: chunk %u at sector %llu did not decode\n", i, (unsigned long long)sector);
            return -1;
        }
    }
    return 0;
}

int udifReadFd(int fd, uint8_t **outData, uint64_t *outLen)
{
    struct stat st;
    uint8_t *file, *image = NULL;
    uint64_t imageLen = 0;
    int ret = -1;

    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 512)
        return -1;
    file = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (file == MAP_FAILED)
        return -1;

    const uint8_t *koly = file + st.st_size - 512;
    if (be32(koly) != 0x6b6f6c79) {
        // no trailer, a raw image read as is
        imageLen = st.st_size;
        image = mmap(NULL, imageLen, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
        if (image != MAP_FAILED) {
            memcpy(image, file, imageLen);
            ret = 0;
        }
        goto done;
    }

    uint64_t dataFork = be64(koly + 24);
    uint64_t xmlOff = be64(koly + 216), xmlLen = be64(koly + 224);
    imageLen = be64(koly + 492) * 512;
    if (xmlLen == 0 || xmlOff + xmlLen > (uint64_t)st.st_size || imageLen == 0) {
        fprintf(stderr, "hdiutil: image has no block map\n");
        goto done;
    }

    CFDataRef xml = CFDataCreateWithBytesNoCopy(NULL, file + xmlOff, xmlLen, kCFAllocatorNull);
    CFPropertyListRef plist = CFPropertyListCreateWithData(NULL, xml, kCFPropertyListImmutable, NULL, NULL);
    CFRelease(xml);
    CFDictionaryRef rsrc = plist ? CFDictionaryGetValue(plist, CFSTR("resource-fork")) : NULL;
    CFArrayRef blkx = rsrc ? CFDictionaryGetValue(rsrc, CFSTR("blkx")) : NULL;

    if (blkx == NULL || CFGetTypeID(blkx) != CFArrayGetTypeID()) {
        fprintf(stderr, "hdiutil: image has no blkx table\n");
        if (plist)
            CFRelease(plist);
        goto done;
    }
    image = mmap(NULL, imageLen, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (image == MAP_FAILED) {
        image = NULL;
        CFRelease(plist);
        goto done;
    }
    ret = 0;
    for (CFIndex i = 0; i < CFArrayGetCount(blkx) && ret == 0; i++) {
        CFDictionaryRef part = CFArrayGetValueAtIndex(blkx, i);
        CFDataRef data = CFDictionaryGetValue(part, CFSTR("Data"));

        if (data == NULL)
            continue;
        ret = decodeBlkx(CFDataGetBytePtr(data), CFDataGetLength(data), file, st.st_size, dataFork, image, imageLen);
    }
    CFRelease(plist);
    if (ret != 0) {
        munmap(image, imageLen);
        image = NULL;
    }
done:
    munmap(file, st.st_size);
    *outData = image;
    *outLen = imageLen;
    return ret;
}
