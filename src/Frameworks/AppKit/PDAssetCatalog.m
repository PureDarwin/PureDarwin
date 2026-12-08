// PDAssetCatalog.m - reads the compiled asset catalog (Assets.car) an app bundle carries
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Plain C up to the AppKit glue at the end, so a host test can build it. The file is a BOM store whose trees name the
// facets (image names), the key format and the renditions, each a CSI header and its pixels.

#include "PDAssetCatalog.h"
#include <fcntl.h>
#include <lzfse.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

enum {
    kAttrElement = 1,
    kAttrPart = 2,
    kAttrDirection = 4,
    kAttrAppearance = 7,
    kAttrScale = 12,
    kAttrIdiom = 15,
    kAttrIdentifier = 17,
    kMaxAttrs = 32,
};

enum {
    kLayoutInternalLink = 1003,
};

typedef struct {
    const char *name;
    uint16_t nameLength;
    uint16_t identifier;
} Facet;

typedef struct {
    uint16_t attrs[kMaxAttrs];
    const uint8_t *csi;
    uint32_t length;
} Rendition;

struct PDAssetCatalog {
    const uint8_t *bytes;
    size_t size;
    uint32_t blockCount;
    const uint8_t *blockTable;
    uint32_t keyCount;
    uint32_t keyAttrs[kMaxAttrs];
    Facet *facets;
    size_t facetCount;
    Rendition *renditions;
    size_t renditionCount;
    int darkAppearance;
    int lightAppearance;
};

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[1] << 8 | p[0]); }

static const uint8_t *block(PDAssetCatalog *c, uint32_t index, uint32_t *length)
{
    if (index >= c->blockCount)
        return NULL;
    uint32_t at = be32(c->blockTable + 8 * index), len = be32(c->blockTable + 8 * index + 4);
    if (at > c->size || len > c->size - at)
        return NULL;
    *length = len;
    return c->bytes + at;
}

static int namedBlock(PDAssetCatalog *c, const char *name, uint32_t *index)
{
    uint32_t varsAt = be32(c->bytes + 24), varsLength = be32(c->bytes + 28);
    if (varsAt > c->size || varsLength > c->size - varsAt || varsLength < 4)
        return 0;
    const uint8_t *p = c->bytes + varsAt, *end = p + varsLength;
    uint32_t count = be32(p);
    size_t want = strlen(name);
    p += 4;
    for (uint32_t i = 0; i < count && p + 5 <= end; i++) {
        uint8_t len = p[4];
        if (p + 5 + len > end)
            return 0;
        if (len == want && memcmp(p + 5, name, len) == 0) {
            *index = be32(p);
            return 1;
        }
        p += 5 + len;
    }
    return 0;
}

typedef void (*TreeVisitor)(PDAssetCatalog *c, const uint8_t *key, uint32_t keyLength, const uint8_t *value, uint32_t valueLength, void *info);

// walks a tree's leaves left to right
static void walkTree(PDAssetCatalog *c, const char *name, TreeVisitor visit, void *info)
{
    uint32_t index, len;
    const uint8_t *tree;
    if (!namedBlock(c, name, &index) || !(tree = block(c, index, &len)) || len < 21 || memcmp(tree, "tree", 4))
        return;
    uint32_t node = be32(tree + 8);
    for (int depth = 0; depth < 64; depth++) {
        const uint8_t *n = block(c, node, &len);
        if (!n || len < 12)
            return;
        if (be16(n))
            break;
        if (be16(n + 2) == 0 || len < 20)
            return;
        node = be32(n + 12);
    }
    for (uint32_t guard = 0; node && guard < c->blockCount; guard++) {
        const uint8_t *n = block(c, node, &len);
        if (!n || len < 12)
            return;
        uint16_t count = be16(n + 2);
        for (uint16_t i = 0; i < count && 12 + 8 * (i + 1) <= len; i++) {
            uint32_t vl, kl;
            const uint8_t *v = block(c, be32(n + 12 + 8 * i), &vl);
            const uint8_t *k = block(c, be32(n + 16 + 8 * i), &kl);
            if (v && k)
                visit(c, k, kl, v, vl, info);
        }
        node = be32(n + 4);
    }
}

static void addFacet(PDAssetCatalog *c, const uint8_t *key, uint32_t keyLength, const uint8_t *value, uint32_t valueLength, void *info)
{
    size_t *capacity = info;
    if (valueLength < 6 || keyLength > 0xffff)
        return;
    uint16_t count = le16(value + 4);
    int identifier = -1;
    for (uint16_t i = 0; i < count && 6 + 4 * (i + 1) <= valueLength; i++)
        if (le16(value + 6 + 4 * i) == kAttrIdentifier)
            identifier = le16(value + 8 + 4 * i);
    if (identifier < 0)
        return;
    if (c->facetCount == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 64;
        c->facets = realloc(c->facets, *capacity * sizeof(Facet));
    }
    c->facets[c->facetCount++] = (Facet){ (const char *)key, (uint16_t)keyLength, (uint16_t)identifier };
}

static void addRendition(PDAssetCatalog *c, const uint8_t *key, uint32_t keyLength, const uint8_t *value, uint32_t valueLength, void *info)
{
    size_t *capacity = info;
    if (valueLength < 184 || memcmp(value, "ISTC", 4))
        return;
    if (c->renditionCount == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 256;
        c->renditions = realloc(c->renditions, *capacity * sizeof(Rendition));
    }
    Rendition *r = &c->renditions[c->renditionCount++];
    memset(r, 0, sizeof *r);
    for (uint32_t i = 0; i < c->keyCount && 2 * (i + 1) <= keyLength; i++)
        r->attrs[i] = le16(key + 2 * i);
    r->csi = value;
    r->length = valueLength;
}

static void findAppearances(PDAssetCatalog *c, const uint8_t *key, uint32_t keyLength, const uint8_t *value, uint32_t valueLength, void *info)
{
    static const char dark[] = "NSAppearanceNameDarkAqua", light[] = "NSAppearanceNameAqua";
    if (valueLength < 2)
        return;
    if (keyLength == sizeof dark - 1 && memcmp(key, dark, keyLength) == 0)
        c->darkAppearance = le16(value);
    if (keyLength == sizeof light - 1 && memcmp(key, light, keyLength) == 0)
        c->lightAppearance = le16(value);
}

static int compareFacets(const void *a, const void *b)
{
    const Facet *x = a, *y = b;
    int n = memcmp(x->name, y->name, x->nameLength < y->nameLength ? x->nameLength : y->nameLength);
    return n ? n : (int)x->nameLength - (int)y->nameLength;
}

PDAssetCatalog *PDAssetCatalogOpen(const char *path)
{
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0)
        return NULL;
    if (fstat(fd, &st) || st.st_size < 32) {
        close(fd);
        return NULL;
    }
    void *map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED)
        return NULL;
    PDAssetCatalog *c = calloc(1, sizeof *c);
    c->bytes = map;
    c->size = (size_t)st.st_size;
    c->darkAppearance = -1;
    c->lightAppearance = -1;
    uint32_t indexAt = be32(c->bytes + 16), len;
    if (memcmp(c->bytes, "BOMStore", 8) || indexAt > c->size - 4) {
        PDAssetCatalogClose(c);
        return NULL;
    }
    c->blockCount = be32(c->bytes + indexAt);
    c->blockTable = c->bytes + indexAt + 4;
    if (c->blockCount > (c->size - indexAt - 4) / 8) {
        PDAssetCatalogClose(c);
        return NULL;
    }
    uint32_t index;
    const uint8_t *format;
    if (namedBlock(c, "KEYFORMAT", &index) && (format = block(c, index, &len)) && len >= 12) {
        uint32_t count = le32(format + 8);
        for (uint32_t i = 0; i < count && i < kMaxAttrs && 12 + 4 * (i + 1) <= len; i++)
            c->keyAttrs[c->keyCount++] = le32(format + 12 + 4 * i);
    }
    size_t capacity = 0;
    walkTree(c, "FACETKEYS", addFacet, &capacity);
    qsort(c->facets, c->facetCount, sizeof(Facet), compareFacets);
    capacity = 0;
    walkTree(c, "RENDITIONS", addRendition, &capacity);
    walkTree(c, "APPEARANCEKEYS", findAppearances, NULL);
    return c;
}

void PDAssetCatalogClose(PDAssetCatalog *c)
{
    if (!c)
        return;
    munmap((void *)c->bytes, c->size);
    free(c->facets);
    free(c->renditions);
    free(c);
}

static int attrIndex(PDAssetCatalog *c, uint32_t attr)
{
    for (uint32_t i = 0; i < c->keyCount; i++)
        if (c->keyAttrs[i] == attr)
            return (int)i;
    return -1;
}

static int attrValue(PDAssetCatalog *c, const Rendition *r, uint32_t attr)
{
    int i = attrIndex(c, attr);
    return i < 0 ? 0 : r->attrs[i];
}

static const Facet *findFacet(PDAssetCatalog *c, const char *name)
{
    if (!c || !name)
        return NULL;
    Facet key = { name, (uint16_t)strlen(name), 0 };
    return bsearch(&key, c->facets, c->facetCount, sizeof(Facet), compareFacets);
}

int PDAssetCatalogHasName(PDAssetCatalog *c, const char *name)
{
    return findFacet(c, name) != NULL;
}

static uint16_t csiLayout(const Rendition *r) { return le16(r->csi + 36); }
static const uint8_t *csiBody(const Rendition *r, uint32_t *length)
{
    uint32_t tlv = le32(r->csi + 168);
    if (tlv > r->length - 184)
        return NULL;
    *length = r->length - 184 - tlv;
    return r->csi + 184 + tlv;
}

// a TLV entry of the CSI header
static const uint8_t *csiTag(const Rendition *r, uint32_t tag, uint32_t *length)
{
    uint32_t tlv = le32(r->csi + 168);
    const uint8_t *p = r->csi + 184, *end = p + (tlv <= r->length - 184 ? tlv : 0);
    while (p + 8 <= end) {
        uint32_t type = le32(p), len = le32(p + 4);
        if (len > (uint32_t)(end - p - 8))
            return NULL;
        if (type == tag) {
            *length = len;
            return p + 8;
        }
        p += 8 + len;
    }
    return NULL;
}

// how far a rendition is from the plain variant, lower wins
static int penalty(PDAssetCatalog *c, const Rendition *r, int dark)
{
    int score = 0;
    for (uint32_t i = 0; i < c->keyCount; i++) {
        uint32_t attr = c->keyAttrs[i];
        uint16_t v = r->attrs[i];
        if (attr == kAttrElement || attr == kAttrPart || attr == kAttrIdentifier || attr == kAttrScale || !v)
            continue;
        if (attr == kAttrAppearance) {
            // the asked-for appearance, then any, then the other one, then the accessibility ones
            if (v == c->darkAppearance)
                score += dark ? -100 : 200;
            else if (v == c->lightAppearance)
                score += dark ? 50 : -100;
            else
                score += 300;
        } else if (attr == kAttrDirection)
            // left to right before right to left
            score += v == 4 ? 5 : 1;
        else if (attr == kAttrIdiom)
            score += 10;
        else
            score += 1;
    }
    return score + 1000;
}

static int lzfseInto(const uint8_t *src, size_t length, uint8_t *dst, size_t want)
{
    if (length >= 4 && memcmp(src, "bvx", 3) == 0)
        return lzfse_decode_buffer(dst, want, src, length, NULL) == want;
    // a bare LZVN stream, framed as one LZVN block for the decoder
    uint8_t *framed = malloc(length + 16);
    if (!framed)
        return 0;
    memcpy(framed, "bvxn", 4);
    framed[4] = (uint8_t)want, framed[5] = (uint8_t)(want >> 8), framed[6] = (uint8_t)(want >> 16), framed[7] = (uint8_t)(want >> 24);
    framed[8] = (uint8_t)length, framed[9] = (uint8_t)(length >> 8), framed[10] = (uint8_t)(length >> 16), framed[11] = (uint8_t)(length >> 24);
    memcpy(framed + 12, src, length);
    memcpy(framed + 12 + length, "bvx$", 4);
    size_t got = lzfse_decode_buffer(dst, want, framed, length + 16, NULL);
    free(framed);
    return got == want;
}

static int inflateInto(const uint8_t *src, size_t length, uint8_t *dst, size_t want)
{
    z_stream z;
    memset(&z, 0, sizeof z);
    // zlib framing when the header says so, raw deflate otherwise
    int wbits = length >= 2 && (src[0] & 0x0f) == 8 && ((src[0] << 8) | src[1]) % 31 == 0 ? 15 : -15;
    if (inflateInit2(&z, wbits) != Z_OK)
        return 0;
    z.next_in = (Bytef *)src;
    z.avail_in = (uInt)length;
    z.next_out = dst;
    z.avail_out = (uInt)want;
    int ret = inflate(&z, Z_FINISH);
    size_t got = want - z.avail_out;
    inflateEnd(&z);
    return (ret == Z_STREAM_END || ret == Z_OK || ret == Z_BUF_ERROR) && got == want;
}

enum { kCompressNone = 0, kCompressZip = 2, kCompressLZVN = 3, kCompressLZFSE = 4, kCompressDeepmap2 = 11 };

static int decompress(uint32_t method, const uint8_t *src, size_t length, uint8_t *dst, size_t want)
{
    switch (method) {
    case kCompressNone:
        if (length < want)
            return 0;
        memcpy(dst, src, want);
        return 1;
    case kCompressZip:
        return inflateInto(src, length, dst, want);
    case kCompressLZVN:
    case kCompressLZFSE:
        return lzfseInto(src, length, dst, want);
    }
    return 0;
}

static int sign_magnitude(uint32_t v) { return v & 1 ? -(int)(v >> 1) : (int)(v >> 1); }
static uint8_t clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }

// deepmap2 rows: a raw alpha plane, one predictor per row, then the colour planes as
// sign-magnitude residuals of a luma and two chroma channels, high bytes then low bytes
static int unpredict(const uint8_t *o, uint32_t w, uint32_t h, uint32_t channels, uint8_t *out)
{
    size_t wh = (size_t)w * h;
    const uint8_t *alpha = o, *codes = o + wh, *hi = o + wh + h, *lo = hi + channels * wh;
    int *prev = calloc((size_t)w * channels, sizeof(int)), *cur = calloc((size_t)w * channels, sizeof(int));
    if (!prev || !cur) {
        free(prev);
        free(cur);
        return 0;
    }
    for (uint32_t y = 0; y < h; y++) {
        uint8_t code = codes[y];
        for (uint32_t x = 0; x < w; x++) {
            const int *a = x ? cur + (x - 1) * channels : NULL, *b = y ? prev + x * channels : NULL;
            const int *cc = x && y ? prev + (x - 1) * channels : NULL;
            const int *pick = NULL;
            int avg = 0;
            if (!y)
                pick = a;
            else if (!x)
                pick = code == 0 || code == 2 ? NULL : b;
            else if (code == 1)
                // whichever neighbour lies along the smaller luma gradient
                pick = abs(b[0] - cc[0]) <= abs(a[0] - cc[0]) ? a : b;
            else if (code == 2)
                pick = a;
            else if (code == 3)
                pick = b;
            else if (code == 4)
                avg = 1;
            for (uint32_t ch = 0; ch < channels; ch++) {
                size_t i = ((size_t)y * w + x) * channels + ch;
                int r = sign_magnitude(lo[i] | (uint32_t)hi[i] << 8);
                int p = avg ? (a[ch] + b[ch] + 1) / 2 : pick ? pick[ch] : 0;
                cur[x * channels + ch] = r + p;
            }
            uint8_t *px = out + ((size_t)y * w + x) * 4;
            const int *t = cur + x * channels;
            if (channels == 3) {
                int base = t[0] - t[2];
                px[0] = clamp8(base - t[1]);
                px[1] = clamp8(t[0] + t[2]);
                px[2] = clamp8(base + t[1]);
            } else
                px[0] = px[1] = px[2] = clamp8(t[0]);
            px[3] = alpha[(size_t)y * w + x];
        }
        int *swap = prev;
        prev = cur;
        cur = swap;
    }
    free(prev);
    free(cur);
    return 1;
}

static void toRGBA(const uint8_t *src, uint32_t bytesPerPixel, size_t count, uint8_t *dst)
{
    for (size_t i = 0; i < count; i++, src += bytesPerPixel, dst += 4) {
        if (bytesPerPixel == 4)
            dst[0] = src[2], dst[1] = src[1], dst[2] = src[0], dst[3] = src[3];
        else
            dst[0] = dst[1] = dst[2] = src[0], dst[3] = src[1];
    }
}

// a deepmap: its header, then strips of at most the header's height, each its own compressed stream
static uint8_t *decodeDeepmap2(const uint8_t *d, size_t length, uint32_t rows, uint32_t *outW, uint32_t *outH)
{
    if (length < 16 || memcmp(d, "dmp2", 4))
        return NULL;
    uint32_t mode = d[4], bpp = d[7], w = le16(d + 8), stripRows = le16(d + 10);
    if ((bpp != 4 && bpp != 2) || (mode < 2 || mode > 4) || !w || !stripRows)
        return NULL;
    uint32_t h = rows ? rows : stripRows, done = 0;
    size_t at = 12;
    uint16_t paletteCount = 0, entry = 0;
    if (mode == 4) {
        paletteCount = le16(d + 12);
        entry = le16(d + 14);
        // entries fill a whole pixel, the alpha byte of an opaque palette is unused
        at = 16 + (size_t)paletteCount * bpp;
        if ((entry != bpp && entry + 1 != bpp) || at > length)
            return NULL;
    }
    size_t stripMax = (size_t)w * stripRows * (2 * bpp) + stripRows + 16;
    uint8_t *raw = malloc(stripMax), *rgba = malloc((size_t)w * h * 4);
    int ok = raw && rgba;
    while (ok && done < h) {
        uint32_t n = h - done < stripRows ? h - done : stripRows;
        size_t wh = (size_t)w * n;
        size_t want = mode == 3 ? wh * bpp : mode == 4 ? wh : (wh * (2 * (bpp == 4 ? 3 : 1) + 1) + n + 15) / 16 * 16;
        uint32_t payload = at + 4 <= length ? le32(d + at) : 0;
        uint8_t *out = rgba + (size_t)done * w * 4;
        at += 4;
        if (!payload || payload > length - at || want > stripMax || !lzfseInto(d + at, payload, raw, want)) {
            ok = 0;
            break;
        }
        at += payload;
        if (mode == 3)
            toRGBA(raw, bpp, wh, out);
        else if (mode == 4) {
            const uint8_t *palette = d + 16;
            for (size_t i = 0; i < wh; i++) {
                uint8_t index = raw[i] < paletteCount ? raw[i] : 0;
                uint8_t full[4];
                memcpy(full, palette + (size_t)index * bpp, bpp);
                if (entry < bpp)
                    full[bpp - 1] = 255;
                toRGBA(full, bpp, 1, out + 4 * i);
            }
        } else
            ok = unpredict(raw, w, n, bpp == 4 ? 3 : 1, out);
        done += n;
    }
    free(raw);
    if (!ok) {
        free(rgba);
        return NULL;
    }
    *outW = w;
    *outH = h;
    return rgba;
}

// the pixels of a bitmap rendition, premultiplied RGBA
static uint8_t *decodeBitmap(PDAssetCatalog *c, const Rendition *r, uint32_t *outW, uint32_t *outH, int depth);

static const Rendition *findByPairs(PDAssetCatalog *c, const uint8_t *pairs, uint32_t count)
{
    uint16_t want[kMaxAttrs] = { 0 };
    for (uint32_t i = 0; i < count; i++) {
        int at = attrIndex(c, le16(pairs + 4 * i));
        if (at >= 0)
            want[at] = le16(pairs + 4 * i + 2);
    }
    for (size_t i = 0; i < c->renditionCount; i++)
        if (memcmp(c->renditions[i].attrs, want, c->keyCount * sizeof(uint16_t)) == 0)
            return &c->renditions[i];
    return NULL;
}

// an image packed into a shared atlas, cut out of it
static uint8_t *decodeLink(PDAssetCatalog *c, const Rendition *r, uint32_t *outW, uint32_t *outH, int depth)
{
    uint32_t len;
    const uint8_t *link = csiTag(r, 0x3f2, &len);
    if (!link || len < 30 || memcmp(link, "KLNI", 4) || depth > 2)
        return NULL;
    // the frame in the atlas, then the atlas's key as attribute and value pairs
    uint32_t x = le32(link + 8), y = le32(link + 12), w = le32(link + 16), h = le32(link + 20);
    uint32_t keyLength = le32(link + 26);
    const uint8_t *pairs = link + 30;
    if (keyLength > len - 30)
        keyLength = len - 30;
    const Rendition *atlas = findByPairs(c, pairs, keyLength / 4);
    uint32_t aw, ah;
    uint8_t *pixels = atlas ? decodeBitmap(c, atlas, &aw, &ah, depth + 1) : NULL;
    if (!pixels)
        return NULL;
    if (!w || !h || x > aw || y > ah || w > aw - x || h > ah - y) {
        free(pixels);
        return NULL;
    }
    // the frame's origin is the atlas's bottom left corner
    y = ah - y - h;
    uint8_t *cut = malloc((size_t)w * h * 4);
    for (uint32_t row = 0; cut && row < h; row++)
        memcpy(cut + (size_t)row * w * 4, pixels + (((size_t)(y + row) * aw) + x) * 4, (size_t)w * 4);
    free(pixels);
    *outW = w;
    *outH = h;
    return cut;
}

static uint8_t *decodeBitmap(PDAssetCatalog *c, const Rendition *r, uint32_t *outW, uint32_t *outH, int depth)
{
    if (csiLayout(r) == kLayoutInternalLink)
        return decodeLink(c, r, outW, outH, depth);
    const uint8_t *format = r->csi + 24;
    uint32_t bpp = memcmp(format, "BGRA", 4) == 0 ? 4 : memcmp(format, " 8AG", 4) == 0 ? 2 : 0;
    uint32_t w = le32(r->csi + 12), h = le32(r->csi + 16), len;
    const uint8_t *body = csiBody(r, &len);
    if (!bpp || !body || len < 16 || memcmp(body, "MLEC", 4))
        return NULL;
    uint32_t version = le32(body + 4), method = le32(body + 8);
    if (!w || !h || w > 16384 || h > 16384)
        return NULL;
    size_t rowBytes = (size_t)w * bpp;
    uint8_t *rgba = malloc((size_t)w * h * 4), *raw = NULL;
    uint32_t chunks = version == 1 ? le32(body + 12) : 1, done = 0;
    const uint8_t *p = body + 16, *end = body + len;
    int ok = rgba != NULL;
    // version 1 splits the rows into chunks, each compressed on its own
    for (uint32_t i = 0; ok && i < chunks; i++) {
        uint32_t rows = h - done, size = le32(body + 12);
        if (version == 1) {
            if (p + 20 > end || memcmp(p, "KCBC", 4)) {
                ok = 0;
                break;
            }
            rows = le32(p + 12);
            size = le32(p + 16);
            p += 20;
        }
        if (size > (size_t)(end - p) || rows > h - done) {
            ok = 0;
            break;
        }
        if (method == kCompressDeepmap2) {
            // a word count, the bytes per pixel, the length and a reserved word, then the deepmap
            uint32_t dw = 0, dh = 0;
            uint8_t *strip = size > 16 ? decodeDeepmap2(p + 16, size - 16, rows, &dw, &dh) : NULL;
            ok = strip && dw == w && dh <= h - done;
            if (ok)
                memcpy(rgba + (size_t)done * w * 4, strip, (size_t)dw * dh * 4);
            free(strip);
            rows = dh;
        } else {
            raw = realloc(raw, rows * rowBytes + 1);
            ok = raw && decompress(method, p, size, raw, rows * rowBytes);
            if (ok)
                toRGBA(raw, bpp, (size_t)w * rows, rgba + (size_t)done * w * 4);
        }
        done += rows;
        p += size;
    }
    free(raw);
    if (!ok || done != h) {
        free(rgba);
        return NULL;
    }
    *outW = w;
    *outH = h;
    return rgba;
}

static int isBitmap(const Rendition *r)
{
    const uint8_t *format = r->csi + 24;
    return memcmp(format, "BGRA", 4) == 0 || memcmp(format, " 8AG", 4) == 0;
}

// the best rendition of a facet per scale (index 1..3), with the given test
static void bestPerScale(PDAssetCatalog *c, const Facet *f, int dark, int (*accept)(const Rendition *), const Rendition *best[4])
{
    int scores[4] = { 0 };
    uint32_t areas[4] = { 0 };
    memset(best, 0, 4 * sizeof *best);
    for (size_t i = 0; i < c->renditionCount; i++) {
        const Rendition *r = &c->renditions[i];
        if (attrValue(c, r, kAttrIdentifier) != f->identifier || !accept(r))
            continue;
        int score = penalty(c, r, dark);
        int scale = attrValue(c, r, kAttrScale);
        uint32_t area = le32(r->csi + 12) * le32(r->csi + 16);
        if (scale < 1 || scale > 3)
            scale = 1;
        if (!best[scale] || score < scores[scale] || (score == scores[scale] && area > areas[scale])) {
            best[scale] = r;
            scores[scale] = score;
            areas[scale] = area;
        }
    }
}

size_t PDAssetCatalogCopyBitmaps(PDAssetCatalog *c, const char *name, int dark, PDAssetBitmap *out, size_t max)
{
    const Facet *f = findFacet(c, name);
    const Rendition *best[4];
    size_t n = 0;
    if (!f)
        return 0;
    bestPerScale(c, f, dark, isBitmap, best);
    for (int scale = 1; scale <= 3 && n < max; scale++) {
        uint32_t w, h;
        uint8_t *pixels = best[scale] ? decodeBitmap(c, best[scale], &w, &h, 0) : NULL;
        if (pixels)
            out[n++] = (PDAssetBitmap){ w, h, (uint32_t)scale, pixels };
    }
    return n;
}

void PDAssetBitmapFree(PDAssetBitmap *bitmap)
{
    if (bitmap) {
        free(bitmap->rgba);
        bitmap->rgba = NULL;
    }
}

// images kept in their file format: PDF, JPEG, PNG or HEIF, decoded by whoever asks
static int isEncoded(const Rendition *r)
{
    static const char formats[][4] = { " FDP", "GEPJ", " GNP", "FIEH" };
    for (size_t i = 0; i < sizeof formats / sizeof formats[0]; i++)
        if (memcmp(r->csi + 24, formats[i], 4) == 0)
            return 1;
    return 0;
}
static int isColor(const Rendition *r) { uint32_t len; const uint8_t *b = csiBody(r, &len); return b && len >= 16 && memcmp(b, "RLOC", 4) == 0; }

int PDAssetCatalogGetData(PDAssetCatalog *c, const char *name, int dark, const void **bytes, size_t *length, uint32_t *scale)
{
    const Facet *f = findFacet(c, name);
    const Rendition *best[4];
    uint32_t len;
    if (!f)
        return 0;
    bestPerScale(c, f, dark, isEncoded, best);
    for (int s = 3; s >= 1; s--) {
        const uint8_t *body = best[s] ? csiBody(best[s], &len) : NULL;
        if (body && len >= 12 && memcmp(body, "DWAR", 4) == 0 && le32(body + 8) <= len - 12) {
            *bytes = body + 12;
            *length = le32(body + 8);
            *scale = le32(best[s]->csi + 20) >= 200 ? le32(best[s]->csi + 20) / 100 : 1;
            return 1;
        }
    }
    return 0;
}

// data sets, kept as raw bytes with their type identifier in TLV 1005: a length, four spare bytes, the string
static int isRawData(const Rendition *r) { return memcmp(r->csi + 24, "ATAD", 4) == 0; }

int PDAssetCatalogGetRawData(PDAssetCatalog *c, const char *name, const void **bytes, size_t *length, const char **type)
{
    const Facet *f = findFacet(c, name);
    const Rendition *best[4];
    uint32_t len, tagLen;
    if (!f)
        return 0;
    bestPerScale(c, f, 0, isRawData, best);
    for (int s = 1; s <= 3; s++) {
        const uint8_t *body = best[s] ? csiBody(best[s], &len) : NULL;
        if (!body || len < 12 || memcmp(body, "DWAR", 4) != 0 || le32(body + 8) > len - 12)
            continue;
        *bytes = body + 12;
        *length = le32(body + 8);
        *type = NULL;
        const uint8_t *tag = csiTag(best[s], 1005, &tagLen);
        if (tag && tagLen > 8 && le32(tag) <= tagLen - 8 && memchr(tag + 8, 0, le32(tag)))
            *type = (const char *)tag + 8;
        return 1;
    }
    return 0;
}

int PDAssetCatalogGetColor(PDAssetCatalog *c, const char *name, int dark, double rgba[4])
{
    const Facet *f = findFacet(c, name);
    const Rendition *best[4];
    uint32_t len;
    if (!f)
        return 0;
    bestPerScale(c, f, dark, isColor, best);
    for (int scale = 1; scale <= 3; scale++) {
        const uint8_t *body = best[scale] ? csiBody(best[scale], &len) : NULL;
        if (!body)
            continue;
        uint32_t count = le32(body + 12);
        double v[4] = { 0, 0, 0, 1 };
        if (count < 1 || count > 4 || 16 + 8 * count > len)
            return 0;
        for (uint32_t i = 0; i < count; i++)
            memcpy(&v[i], body + 16 + 8 * i, 8);
        if (count <= 2) {
            // grey and alpha
            rgba[0] = rgba[1] = rgba[2] = v[0];
            rgba[3] = count == 2 ? v[1] : 1;
        } else
            memcpy(rgba, v, sizeof v);
        return 1;
    }
    return 0;
}

#ifdef __OBJC__
#import <AppKit/NSAppearance.h>
#import <AppKit/NSBitmapImageRep.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSModernAppKit.h>
#import <Foundation/Foundation.h>

// one open catalog per bundle, kept for the life of the process
static PDAssetCatalog *catalogForBundle(NSBundle *bundle)
{
    static NSMutableDictionary *catalogs;
    NSString *key = [bundle bundlePath];
    PDAssetCatalog *catalog = NULL;
    if (!key)
        return NULL;
    @synchronized([NSBundle class]) {
        if (!catalogs)
            catalogs = [NSMutableDictionary new];
        NSValue *known = [catalogs objectForKey:key];
        if (known)
            catalog = [known pointerValue];
        else {
            NSString *path = [bundle pathForResource:@"Assets" ofType:@"car"];
            catalog = path ? PDAssetCatalogOpen([path fileSystemRepresentation]) : NULL;
            [catalogs setObject:[NSValue valueWithPointer:catalog] forKey:key];
        }
    }
    return catalog;
}

static int drawsDark(void)
{
    return [[NSAppearance currentAppearance] _isDark];
}

NSImage *PDAssetCatalogImageNamed(NSBundle *bundle, NSString *name)
{
    PDAssetCatalog *catalog = name ? catalogForBundle(bundle ?: [NSBundle mainBundle]) : NULL;
    const char *cname = [name UTF8String];
    if (!catalog || !PDAssetCatalogHasName(catalog, cname))
        return nil;
    int dark = drawsDark();
    PDAssetBitmap bitmaps[3];
    size_t count = PDAssetCatalogCopyBitmaps(catalog, cname, dark, bitmaps, 3);
    NSImage *image = nil;
    if (count) {
        image = [[[NSImage alloc] initWithSize:NSMakeSize((CGFloat)bitmaps[0].width / bitmaps[0].scale, (CGFloat)bitmaps[0].height / bitmaps[0].scale)] autorelease];
        for (size_t i = 0; i < count; i++) {
            PDAssetBitmap *b = &bitmaps[i];
            NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:b->width pixelsHigh:b->height
                bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace
                bytesPerRow:b->width * 4 bitsPerPixel:32];
            if (rep && [rep bitmapData]) {
                memcpy([rep bitmapData], b->rgba, (size_t)b->width * b->height * 4);
                [rep setSize:NSMakeSize((CGFloat)b->width / b->scale, (CGFloat)b->height / b->scale)];
                [image addRepresentation:rep];
            }
            [rep release];
            PDAssetBitmapFree(b);
        }
        return image;
    }
    const void *bytes;
    size_t length;
    uint32_t scale;
    if (PDAssetCatalogGetData(catalog, cname, dark, &bytes, &length, &scale)) {
        image = [[[NSImage alloc] initWithData:[NSData dataWithBytes:bytes length:length]] autorelease];
        NSImageRep *rep = [[image representations] firstObject];
        // a bitmap file for a 2x slot draws at half its pixel size
        if (rep && scale > 1 && [rep pixelsWide] > 0) {
            NSSize size = NSMakeSize((CGFloat)[rep pixelsWide] / scale, (CGFloat)[rep pixelsHigh] / scale);
            [rep setSize:size];
            [image setSize:size];
        }
    }
    return image;
}

NSData *PDAssetCatalogDataNamed(NSBundle *bundle, NSString *name, NSString **type)
{
    PDAssetCatalog *catalog = name ? catalogForBundle(bundle ?: [NSBundle mainBundle]) : NULL;
    const void *bytes;
    size_t length;
    const char *uti;
    if (!catalog || !PDAssetCatalogGetRawData(catalog, [name UTF8String], &bytes, &length, &uti))
        return nil;
    if (type)
        *type = uti ? [NSString stringWithUTF8String:uti] : nil;
    return [NSData dataWithBytes:bytes length:length];
}

NSColor *PDAssetCatalogColorNamed(NSBundle *bundle, NSString *name)
{
    PDAssetCatalog *catalog = name ? catalogForBundle(bundle ?: [NSBundle mainBundle]) : NULL;
    double c[4];
    if (!catalog || !PDAssetCatalogGetColor(catalog, [name UTF8String], drawsDark(), c))
        return nil;
    return [NSColor colorWithSRGBRed:c[0] green:c[1] blue:c[2] alpha:c[3]];
}
#endif
