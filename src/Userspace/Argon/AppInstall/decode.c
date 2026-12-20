// decode.c - undo zlib, gzip, bzip2, xz and pbzx streams by their magic
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "decode.h"

#include <bzlib.h>
#include <lzma.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

struct buf {
    uint8_t *p;
    size_t len, cap;
};

static int grow(struct buf *b, size_t need)
{
    if (b->len + need <= b->cap)
        return 0;
    size_t cap = b->cap ? b->cap : 65536;
    while (cap < b->len + need)
        cap *= 2;
    uint8_t *p = realloc(b->p, cap + 1);
    if (p == NULL)
        return -1;
    b->p = p;
    b->cap = cap;
    return 0;
}

static int zlibAll(const uint8_t *in, size_t len, struct buf *b)
{
    z_stream z;
    int r = Z_OK;

    // gzip members can follow one another, as pkg payloads sometimes do
    while (len > 0) {
        memset(&z, 0, sizeof(z));
        if (inflateInit2(&z, 15 + 32) != Z_OK)
            return -1;
        z.next_in = (Bytef *)in;
        z.avail_in = (uInt)len;
        do {
            if (grow(b, 1 << 20) != 0)
                return -1;
            z.next_out = b->p + b->len;
            z.avail_out = (uInt)(b->cap - b->len);
            r = inflate(&z, Z_NO_FLUSH);
            b->len = b->cap - z.avail_out;
        } while (r == Z_OK);
        inflateEnd(&z);
        if (r != Z_STREAM_END)
            return -1;
        in = z.next_in;
        len = z.avail_in;
        if (len < 2 || in[0] != 0x1f || in[1] != 0x8b)
            break;
    }
    return 0;
}

static int bzAll(const uint8_t *in, size_t len, struct buf *b)
{
    bz_stream s;
    int r;

    memset(&s, 0, sizeof(s));
    if (BZ2_bzDecompressInit(&s, 0, 0) != BZ_OK)
        return -1;
    s.next_in = (char *)in;
    s.avail_in = (unsigned int)len;
    do {
        if (grow(b, 1 << 20) != 0)
            break;
        s.next_out = (char *)b->p + b->len;
        s.avail_out = (unsigned int)(b->cap - b->len);
        r = BZ2_bzDecompress(&s);
        b->len = b->cap - s.avail_out;
    } while (r == BZ_OK);
    BZ2_bzDecompressEnd(&s);
    return r == BZ_STREAM_END ? 0 : -1;
}

static int xzAll(const uint8_t *in, size_t len, struct buf *b)
{
    lzma_stream s = LZMA_STREAM_INIT;
    lzma_ret r;

    if (lzma_auto_decoder(&s, UINT64_MAX, LZMA_CONCATENATED) != LZMA_OK)
        return -1;
    s.next_in = in;
    s.avail_in = len;
    do {
        if (grow(b, 1 << 20) != 0)
            break;
        s.next_out = b->p + b->len;
        s.avail_out = b->cap - b->len;
        r = lzma_code(&s, s.avail_in ? LZMA_RUN : LZMA_FINISH);
        b->len = b->cap - s.avail_out;
    } while (r == LZMA_OK);
    lzma_end(&s);
    return r == LZMA_STREAM_END ? 0 : -1;
}

static uint64_t be64(const uint8_t *p)
{
    uint64_t v = 0;

    for (int i = 0; i < 8; i++)
        v = v << 8 | p[i];
    return v;
}

// pbzx: a flags word, then chunks of xz or stored data, each with its sizes
static int pbzxAll(const uint8_t *in, size_t len, struct buf *b)
{
    size_t off = 12;

    while (off + 16 <= len) {
        uint64_t raw = be64(in + off), stored = be64(in + off + 8);
        off += 16;
        if (off + stored > len)
            return -1;
        if (stored >= 6 && memcmp(in + off, "\xfd" "7zXZ", 5) == 0) {
            if (xzAll(in + off, stored, b) != 0)
                return -1;
        } else {
            if (grow(b, stored) != 0)
                return -1;
            memcpy(b->p + b->len, in + off, stored);
            b->len += stored;
        }
        (void)raw;
        off += stored;
    }
    return 0;
}

uint8_t *decodeAll(const uint8_t *in, size_t len, size_t *outLen, size_t hint)
{
    struct buf b = { 0 };
    int r;

    if (hint > 0 && grow(&b, hint) != 0)
        return NULL;
    if (len >= 4 && memcmp(in, "pbzx", 4) == 0)
        r = pbzxAll(in, len, &b);
    else if (len >= 2 && (in[0] == 0x1f && in[1] == 0x8b))
        r = zlibAll(in, len, &b);
    else if (len >= 2 && in[0] == 0x78)
        r = zlibAll(in, len, &b);
    else if (len >= 3 && memcmp(in, "BZh", 3) == 0)
        r = bzAll(in, len, &b);
    else if (len >= 6 && (memcmp(in, "\xfd" "7zXZ", 5) == 0 || in[0] == 0x5d))
        r = xzAll(in, len, &b);
    else {
        r = grow(&b, len);
        if (r == 0) {
            memcpy(b.p, in, len);
            b.len = len;
        }
    }
    if (r != 0 || grow(&b, 1) != 0) {
        free(b.p);
        return NULL;
    }
    b.p[b.len] = 0;
    *outLen = b.len;
    return b.p;
}
