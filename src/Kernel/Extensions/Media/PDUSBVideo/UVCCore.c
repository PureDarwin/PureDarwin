// UVCCore.c - USB Video Class descriptors, probe and commit, and payload assembly (USB Device Class Definition for Video Devices 1.5)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "UVCCore.h"

#include <string.h>

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

// the format GUIDs of the uncompressed payload spec (UVC 1.5 uncompressed payload, table 2-1): a fourcc then
// the fixed tail 00000010-8000-00AA00389B71
static const uint8_t kGUIDTail[12] = { 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };

static uint32_t pixelForGUID(const uint8_t *g)
{
    if (memcmp(g + 4, kGUIDTail, sizeof(kGUIDTail)) != 0)
        return 0;
    if (!memcmp(g, "YUY2", 4))
        return kUVCPixelYUY2;
    if (!memcmp(g, "UYVY", 4))
        return kUVCPixelUYVY;
    if (!memcmp(g, "NV12", 4))
        return kUVCPixelNV12;
    return 0;
}

static void parseFrame(const uint8_t *p, struct UVCFormat *f)
{
    struct UVCFrame *fr;
    uint8_t n;

    if (p[0] < 26 || f->frameCount >= kUVCMaxFrames)
        return;
    fr = &f->frames[f->frameCount];
    memset(fr, 0, sizeof(*fr));
    fr->index = p[3];
    fr->width = le16(p + 5);
    fr->height = le16(p + 7);
    fr->maxFrameBytes = le32(p + 17);
    fr->defaultInterval = le32(p + 21);
    n = p[25];
    if (n == 0) {
        if (p[0] < 38)
            return;
        fr->minInterval = le32(p + 26);
        fr->maxInterval = le32(p + 30);
        fr->stepInterval = le32(p + 34);
    } else {
        for (uint8_t k = 0; k < n && 26 + 4 * k + 4 <= p[0]; k++) {
            uint32_t v = le32(p + 26 + 4 * k);
            if (fr->intervalCount < kUVCMaxIntervals)
                fr->intervals[fr->intervalCount++] = v;
            if (!fr->minInterval || v < fr->minInterval)
                fr->minInterval = v;
            if (v > fr->maxInterval)
                fr->maxInterval = v;
        }
        if (!fr->intervalCount)
            return;
    }
    // an uncompressed frame's size follows from its geometry where the field is left out (1.5 deprecates it)
    if (!fr->maxFrameBytes && f->bitsPerPixel)
        fr->maxFrameBytes = (uint32_t)fr->width * fr->height * f->bitsPerPixel / 8;
    if (fr->width && fr->height)
        f->frameCount++;
}

int UVCParseConfiguration(const uint8_t *config, size_t length, uint8_t controlInterface, struct UVCDescription *out)
{
    const uint8_t *end = config + length, *p;
    int curNumber = -1, curAlt = 0, curClass = 0, curSub = 0, streamNumber = -1;
    struct UVCStreaming *s = &out->stream;
    struct UVCFormat *fmt = NULL;
    struct UVCAlternate *lastAlt = NULL;

    memset(out, 0, sizeof(*out));
    out->controlInterface = controlInterface;

    // the VideoControl header names the streaming interfaces of the function
    for (p = config; p + 2 <= end && p[0] >= 2 && p + p[0] <= end; p += p[0]) {
        if (p[1] == kUVCDescInterface && p[0] >= 9) {
            curNumber = p[2];
            curClass = p[5];
            curSub = p[6];
        } else if (p[1] == kUVCDescCSInterface && curNumber == controlInterface && curClass == kUVCClassVideo &&
                   curSub == kUVCSubclassControl && p[2] == kUVCVCHeader && p[0] >= 12) {
            out->version = le16(p + 3);
            out->clockHz = le32(p + 7);
            if (p[11] >= 1 && p[0] >= 13)
                streamNumber = p[12];
            break;
        }
    }
    if (streamNumber < 0)
        return -1;
    s->interfaceNumber = (uint8_t)streamNumber;

    curNumber = -1;
    for (p = config; p + 2 <= end && p[0] >= 2 && p + p[0] <= end; p += p[0]) {
        if (p[1] == kUVCDescInterface && p[0] >= 9) {
            curNumber = p[2];
            curAlt = p[3];
            curClass = p[5];
            curSub = p[6];
            lastAlt = NULL;
            continue;
        }
        if (curNumber != streamNumber || curClass != kUVCClassVideo || curSub != kUVCSubclassStreaming)
            continue;
        if (p[1] == kUVCDescCSInterface && curAlt == 0 && p[0] >= 3) {
            switch (p[2]) {
            case kUVCVSInputHeader:
                if (p[0] >= 7)
                    s->endpoint = p[6];
                break;
            case kUVCVSFormatUncompressed:
            case kUVCVSFormatMJPEG:
                fmt = NULL;
                if (s->formatCount >= kUVCMaxFormats)
                    break;
                if (p[2] == kUVCVSFormatUncompressed && p[0] >= 27) {
                    uint32_t pixel = pixelForGUID(p + 5);
                    if (!pixel)
                        break;
                    fmt = &s->formats[s->formatCount];
                    memset(fmt, 0, sizeof(*fmt));
                    fmt->pixel = pixel;
                    fmt->bitsPerPixel = p[21];
                    fmt->defaultFrame = p[22];
                } else if (p[2] == kUVCVSFormatMJPEG && p[0] >= 11) {
                    fmt = &s->formats[s->formatCount];
                    memset(fmt, 0, sizeof(*fmt));
                    fmt->pixel = kUVCPixelMJPEG;
                    fmt->defaultFrame = p[6];
                }
                if (fmt) {
                    fmt->index = p[3];
                    s->formatCount++;
                }
                break;
            case kUVCVSFrameUncompressed:
            case kUVCVSFrameMJPEG:
                // a frame belongs to the format right before it, of the matching kind
                if (fmt && (p[2] == kUVCVSFrameMJPEG) == (fmt->pixel == kUVCPixelMJPEG))
                    parseFrame(p, fmt);
                break;
            default:
                // still images, color matching and the other formats end the frame list
                if (p[2] != 0x0d && p[2] != 0x03)
                    fmt = NULL;
                break;
            }
        } else if (p[1] == kUVCDescEndpoint && p[0] >= 7 && (p[2] & 0x80)) {
            uint8_t type = p[3] & 3;
            if (curAlt == 0 && type == 2) {
                s->bulk = 1;
                s->endpoint = p[2];
                if (s->altCount < kUVCMaxAlts) {
                    lastAlt = &s->alts[s->altCount++];
                    lastAlt->alternate = 0;
                    lastAlt->endpoint = p[2];
                    lastAlt->maxPacket = le16(p + 4);
                    lastAlt->interval = p[6];
                    lastAlt->isochronous = 0;
                    lastAlt->bytesPerInterval = le16(p + 4) & 0x7ff;
                }
            } else if (curAlt != 0 && type == 1 && s->altCount < kUVCMaxAlts) {
                uint16_t mp = le16(p + 4);
                lastAlt = &s->alts[s->altCount++];
                lastAlt->alternate = (uint8_t)curAlt;
                lastAlt->endpoint = p[2];
                lastAlt->maxPacket = mp;
                lastAlt->interval = p[6];
                lastAlt->isochronous = 1;
                lastAlt->bytesPerInterval = (uint32_t)(mp & 0x7ff) * (1 + ((mp >> 11) & 3));
            }
        } else if (p[1] == kUVCDescSSCompanion && p[0] >= 6 && lastAlt && lastAlt->isochronous) {
            uint16_t bpi = le16(p + 4);
            if (bpi)
                lastAlt->bytesPerInterval = bpi;
        }
    }
    return s->formatCount ? 0 : -1;
}

const struct UVCFormat *UVCFindFormat(const struct UVCStreaming *s, uint8_t formatIndex)
{
    for (uint8_t k = 0; k < s->formatCount; k++)
        if (s->formats[k].index == formatIndex)
            return &s->formats[k];
    return NULL;
}

const struct UVCFrame *UVCFindFrame(const struct UVCFormat *f, uint8_t frameIndex)
{
    for (uint8_t k = 0; f && k < f->frameCount; k++)
        if (f->frames[k].index == frameIndex)
            return &f->frames[k];
    return NULL;
}

uint32_t UVCNearestInterval(const struct UVCFrame *f, uint32_t interval)
{
    uint32_t best = f->defaultInterval;

    if (f->intervalCount == 0) {
        if (interval <= f->minInterval)
            return f->minInterval;
        if (interval >= f->maxInterval)
            return f->maxInterval;
        if (f->stepInterval)
            return f->minInterval + (interval - f->minInterval) / f->stepInterval * f->stepInterval;
        return interval;
    }
    for (uint8_t k = 0; k < f->intervalCount; k++) {
        uint32_t v = f->intervals[k];
        uint32_t d = v > interval ? v - interval : interval - v;
        uint32_t bd = best > interval ? best - interval : interval - best;
        if (d < bd || !best)
            best = v;
    }
    return best;
}

uint32_t UVCAlternateBytes(const struct UVCAlternate *a, int superSpeed)
{
    if (!a->isochronous)
        return 0;
    if (superSpeed)
        return a->bytesPerInterval;
    return (uint32_t)(a->maxPacket & 0x7ff) * (1 + ((a->maxPacket >> 11) & 3));
}

int UVCPickAlternate(const struct UVCStreaming *s, uint32_t need, int superSpeed)
{
    int best = -1, largest = -1;
    uint32_t bestBytes = 0, largestBytes = 0;

    for (int k = 0; k < s->altCount; k++) {
        uint32_t b = UVCAlternateBytes(&s->alts[k], superSpeed);
        if (!b)
            continue;
        if (b > largestBytes) {
            largestBytes = b;
            largest = k;
        }
        if (b >= need && (best < 0 || b < bestBytes)) {
            bestBytes = b;
            best = k;
        }
    }
    return best >= 0 ? best : largest;
}

size_t UVCProbeLength(uint16_t version)
{
    if (version >= 0x0150)
        return 48;
    if (version >= 0x0110)
        return 34;
    return 26;
}

void UVCProbePack(const struct UVCProbe *p, uint8_t *out, size_t length)
{
    memset(out, 0, length);
    put16(out + 0, p->hint);
    out[2] = p->formatIndex;
    out[3] = p->frameIndex;
    put32(out + 4, p->frameInterval);
    put16(out + 8, p->keyFrameRate);
    put16(out + 10, p->pFrameRate);
    put16(out + 12, p->compQuality);
    put16(out + 14, p->compWindowSize);
    put16(out + 16, p->delay);
    put32(out + 18, p->maxVideoFrameSize);
    put32(out + 22, p->maxPayloadTransferSize);
    if (length >= 34) {
        put32(out + 26, p->clockFrequency);
        out[30] = p->framingInfo;
        out[31] = p->preferedVersion;
        out[32] = p->minVersion;
        out[33] = p->maxVersion;
    }
}

void UVCProbeUnpack(const uint8_t *in, size_t length, struct UVCProbe *p)
{
    memset(p, 0, sizeof(*p));
    if (length < 26)
        return;
    p->hint = le16(in);
    p->formatIndex = in[2];
    p->frameIndex = in[3];
    p->frameInterval = le32(in + 4);
    p->keyFrameRate = le16(in + 8);
    p->pFrameRate = le16(in + 10);
    p->compQuality = le16(in + 12);
    p->compWindowSize = le16(in + 14);
    p->delay = le16(in + 16);
    p->maxVideoFrameSize = le32(in + 18);
    p->maxPayloadTransferSize = le32(in + 22);
    if (length >= 34) {
        p->clockFrequency = le32(in + 26);
        p->framingInfo = in[30];
        p->preferedVersion = in[31];
        p->minVersion = in[32];
        p->maxVersion = in[33];
    }
}

void UVCAssemblerInit(struct UVCAssembler *a, uint8_t *buffer, size_t capacity, size_t expect, UVCFrameReady ready, void *context)
{
    memset(a, 0, sizeof(*a));
    a->buffer = buffer;
    a->capacity = capacity;
    a->expect = expect;
    a->ready = ready;
    a->context = context;
    a->fid = -1;
}

void UVCAssemblerReset(struct UVCAssembler *a)
{
    a->length = 0;
    a->bad = 0;
    a->hasPTS = 0;
    a->fid = -1;
    a->synced = 0;
    a->inPayload = 0;
}

static void finishFrame(struct UVCAssembler *a)
{
    int ok = a->synced && !a->bad && a->length > 0 && (a->expect == 0 || a->length == a->expect);

    if (a->synced && a->length > 0) {
        if (ok) {
            a->frames++;
            if (a->ready)
                a->ready(a->context, a->buffer, a->length, a->pts, a->hasPTS);
        } else {
            a->dropped++;
        }
    }
    a->synced = 1;
    a->length = 0;
    a->bad = 0;
    a->hasPTS = 0;
}

static void appendData(struct UVCAssembler *a, const uint8_t *p, size_t n)
{
    if (!n)
        return;
    if (a->length + n > a->capacity) {
        if (!a->bad)
            a->overflows++;
        a->bad = 1;
        return;
    }
    if (!a->bad)
        memcpy(a->buffer + a->length, p, n);
    a->length += n;
}

// returns the header length, or 0 for a packet with no valid header
static size_t takeHeader(struct UVCAssembler *a, const uint8_t *p, size_t n)
{
    uint8_t hl, info;
    int fid;

    if (n < 2)
        return 0;
    hl = p[0];
    info = p[1];
    // EOH should be set, many cameras leave it clear, so the length alone is checked
    if (hl < 2 || hl > n || hl > 12 + 32) {
        a->errors++;
        return 0;
    }
    fid = info & kUVCHeaderFID;
    // a flipped FID starts a frame, whatever became of the last one's end
    if (a->fid >= 0 && fid != a->fid && a->length > 0)
        finishFrame(a);
    else if (a->fid >= 0 && fid != a->fid)
        a->synced = 1;
    // an empty packet after a frame's end still carries that frame's FID and time
    if (fid != a->fid)
        a->hasPTS = 0;
    a->fid = fid;
    if (info & kUVCHeaderERR) {
        a->bad = 1;
        a->errors++;
    }
    if ((info & kUVCHeaderPTS) && hl >= 6 && !a->hasPTS) {
        a->pts = le32(p + 2);
        a->hasPTS = 1;
    }
    return hl;
}

void UVCAssemblerPacket(struct UVCAssembler *a, const uint8_t *p, size_t n)
{
    size_t hl;

    a->packets++;
    if (n == 0)
        return;
    if (!(hl = takeHeader(a, p, n)))
        return;
    appendData(a, p + hl, n - hl);
    if (p[1] & kUVCHeaderEOF)
        finishFrame(a);
}

void UVCAssemblerBulk(struct UVCAssembler *a, const uint8_t *p, size_t n, size_t transferSize)
{
    a->packets++;
    if (n == 0) {
        a->inPayload = 0;
        return;
    }
    if (a->inPayload) {
        appendData(a, p, n);
    } else {
        size_t hl = takeHeader(a, p, n);
        if (!hl)
            return;
        appendData(a, p + hl, n - hl);
        a->inPayload = 1;
        if (p[1] & kUVCHeaderEOF)
            a->inPayload = 2;
    }
    // a short transfer ends the payload
    if (n < transferSize) {
        if (a->inPayload == 2)
            finishFrame(a);
        a->inPayload = 0;
    }
}

// ITU T.81 annex K.3 tables 3, 4, 5 and 6 as one DHT segment
static const uint8_t kDefaultDHT[] = {
    0xff, 0xc4, 0x01, 0xa2,
    // luminance DC
    0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
    // chrominance DC
    0x01, 0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
    // luminance AC
    0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7d,
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa,
    // chrominance AC
    0x11, 0x00, 0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77,
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
    0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa,
};

size_t UVCJPEGAddHuffmanTables(const uint8_t *in, size_t n, uint8_t *out, size_t capacity)
{
    size_t i = 2;

    if (n < 4 || in[0] != 0xff || in[1] != 0xd8)
        return 0;
    // the marker segments up to the start of scan
    while (i + 4 <= n && in[i] == 0xff) {
        uint8_t m = in[i + 1];
        if (m == 0xc4) {
            if (n > capacity)
                return 0;
            memcpy(out, in, n);
            return n;
        }
        if (m == 0xda)
            break;
        if (m == 0xff) {
            i++;
            continue;
        }
        i += 2 + (size_t)((in[i + 2] << 8) | in[i + 3]);
    }
    if (i + 4 > n || in[i] != 0xff || in[i + 1] != 0xda)
        return 0;
    if (n + sizeof(kDefaultDHT) > capacity)
        return 0;
    memcpy(out, in, i);
    memcpy(out + i, kDefaultDHT, sizeof(kDefaultDHT));
    memcpy(out + i + sizeof(kDefaultDHT), in + i, n - i);
    return n + sizeof(kDefaultDHT);
}
