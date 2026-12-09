// uvctest.c - the UVC descriptor parser, probe block and payload assembler, fed byte streams built from the UVC 1.5 spec
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// cc -O2 -Wall -o uvctest uvctest.c && ./uvctest

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../UVCCore.c"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static uint8_t cfg[2048];
static size_t len;

static void put(const uint8_t *d, size_t n) { memcpy(cfg + len, d, n); len += n; }
static void b16(uint8_t *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static void b32(uint8_t *p, unsigned v) { b16(p, v & 0xffff); b16(p + 2, v >> 16); }

static void iface(int num, int alt, int eps, int sub)
{
    uint8_t d[9] = { 9, 4, num, alt, eps, 0x0e, sub, 0, 0 };
    put(d, 9);
}

static void endpoint(int addr, int attr, unsigned maxp, int interval)
{
    uint8_t d[7] = { 7, 5, addr, attr, 0, 0, interval };
    b16(d + 4, maxp);
    put(d, 7);
}

static void frame(int sub, int index, int w, int h, unsigned bytes, unsigned def, int n, const unsigned *iv)
{
    uint8_t d[64];
    memset(d, 0, sizeof(d));
    d[0] = 26 + 4 * (n ? n : 3);
    d[1] = 0x24;
    d[2] = sub;
    d[3] = index;
    b16(d + 5, w);
    b16(d + 7, h);
    b32(d + 9, w * h * 8);
    b32(d + 13, w * h * 8 * 30);
    b32(d + 17, bytes);
    b32(d + 21, def);
    d[25] = n;
    for (int k = 0; k < (n ? n : 3); k++)
        b32(d + 26 + 4 * k, iv[k]);
    put(d, d[0]);
}

// a webcam's configuration: an IAD, VideoControl with its header, a streaming interface with YUY2 and MJPEG
// formats and three isochronous alternates, then an unrelated audio interface
static void buildIsochConfig(int highSpeed)
{
    static const uint8_t yuy2[16] = { 'Y', 'U', 'Y', '2', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
    uint8_t conf[9] = { 9, 2, 0, 0, 3, 1, 0, 0x80, 250 };
    uint8_t iad[8] = { 8, 0x0b, 0, 2, 0x0e, 0x03, 0, 0 };
    uint8_t vch[13] = { 13, 0x24, 0x01, 0x10, 0x01, 0, 0, 0, 0, 0, 0, 1, 1 };
    uint8_t vsh[14] = { 14, 0x24, 0x01, 2, 0, 0, 0x81, 0, 0, 0, 0, 0, 1, 0 };
    uint8_t fu[27] = { 27, 0x24, 0x04, 1, 2 };
    uint8_t fm[11] = { 11, 0x24, 0x06, 2, 1, 1, 1, 0, 0, 0, 0 };
    uint8_t color[6] = { 6, 0x24, 0x0d, 1, 1, 4 };
    static const unsigned iv30[2] = { 333333, 666666 }, iv5[1] = { 2000000 }, cont[3] = { 333333, 1000000, 333333 };

    len = 0;
    put(conf, 9);
    put(iad, 8);
    iface(0, 0, 1, 1);
    b16(vch + 5, 13);
    b32(vch + 7, 48000000);
    put(vch, 13);
    endpoint(0x83, 3, 16, 6);
    iface(1, 0, 0, 2);
    put(vsh, 14);
    memcpy(fu + 5, yuy2, 16);
    fu[21] = 16;
    fu[22] = 1;
    put(fu, 27);
    frame(0x05, 1, 640, 480, 640 * 480 * 2, 333333, 2, iv30);
    frame(0x05, 2, 1280, 720, 0, 2000000, 1, iv5);
    put(fm, 11);
    frame(0x07, 1, 1920, 1080, 1920 * 1080 * 2, 333333, 0, cont);
    put(color, 6);
    iface(1, 1, 1, 2);
    endpoint(0x81, 5, highSpeed ? 0x0c00 : 512, 1);
    iface(1, 2, 1, 2);
    endpoint(0x81, 5, highSpeed ? 0x1400 : 800, 1);
    iface(1, 3, 1, 2);
    endpoint(0x81, 5, highSpeed ? 0x13fc : 1023, 1);
    uint8_t audio[9] = { 9, 4, 2, 0, 0, 1, 1, 0, 0 };
    put(audio, 9);
    b16(cfg + 2, len);
}

static void testDescriptors(void)
{
    struct UVCDescription d;

    buildIsochConfig(1);
    CHECK(UVCParseConfiguration(cfg, len, 0, &d) == 0);
    CHECK(d.version == 0x0110);
    CHECK(d.clockHz == 48000000);
    CHECK(d.stream.interfaceNumber == 1);
    CHECK(d.stream.endpoint == 0x81);
    CHECK(!d.stream.bulk);
    CHECK(d.stream.formatCount == 2);
    const struct UVCFormat *y = UVCFindFormat(&d.stream, 1), *m = UVCFindFormat(&d.stream, 2);
    CHECK(y && y->pixel == kUVCPixelYUY2 && y->bitsPerPixel == 16 && y->frameCount == 2 && y->defaultFrame == 1);
    CHECK(m && m->pixel == kUVCPixelMJPEG && m->frameCount == 1);
    const struct UVCFrame *f = UVCFindFrame(y, 2);
    // the zero buffer size field comes from the geometry
    CHECK(f && f->width == 1280 && f->height == 720 && f->maxFrameBytes == 1280 * 720 * 2);
    CHECK(f && f->intervalCount == 1 && f->intervals[0] == 2000000);
    f = UVCFindFrame(y, 1);
    CHECK(f && f->minInterval == 333333 && f->maxInterval == 666666);
    CHECK(UVCNearestInterval(f, 400000) == 333333);
    CHECK(UVCNearestInterval(f, 600000) == 666666);
    f = UVCFindFrame(m, 1);
    CHECK(f && f->intervalCount == 0 && f->minInterval == 333333 && f->maxInterval == 1000000);
    CHECK(UVCNearestInterval(f, 100) == 333333);
    CHECK(UVCNearestInterval(f, 900000) == 666666);
    CHECK(UVCNearestInterval(f, 5000000) == 1000000);
    CHECK(d.stream.altCount == 3);
    CHECK(UVCAlternateBytes(&d.stream.alts[0], 0) == 2048);
    CHECK(UVCAlternateBytes(&d.stream.alts[1], 0) == 3072);
    CHECK(UVCAlternateBytes(&d.stream.alts[2], 0) == 3060);
    CHECK(UVCPickAlternate(&d.stream, 1000, 0) == 0);
    CHECK(UVCPickAlternate(&d.stream, 3000, 0) == 2);
    CHECK(UVCPickAlternate(&d.stream, 9000, 0) == 1);
    // the wrong control interface, and a cut-off configuration, find nothing
    CHECK(UVCParseConfiguration(cfg, len, 2, &d) != 0);
    CHECK(UVCParseConfiguration(cfg, 30, 0, &d) != 0);
    // every truncation is parsed without reading past the end
    for (size_t n = 0; n < len; n++) {
        uint8_t *copy = malloc(n ? n : 1);
        memcpy(copy, cfg, n);
        UVCParseConfiguration(copy, n, 0, &d);
        free(copy);
    }
}

static void testBulkAndSuperSpeed(void)
{
    static const uint8_t nv12[16] = { 'N', 'V', '1', '2', 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
    static const uint8_t bogus[16] = { 'N', 'V', '1', '2', 1 };
    uint8_t conf[9] = { 9, 2, 0, 0, 2, 1, 0, 0x80, 250 };
    uint8_t vch[13] = { 13, 0x24, 0x01, 0x00, 0x01, 13, 0, 0, 0, 0, 0, 1, 1 };
    uint8_t vsh[14] = { 14, 0x24, 0x01, 2, 0, 0, 0x82, 0, 0, 0, 0, 0, 1, 0 };
    uint8_t fu[27] = { 27, 0x24, 0x04, 1, 1 };
    static const unsigned iv[1] = { 333333 };
    struct UVCDescription d;

    len = 0;
    put(conf, 9);
    iface(0, 0, 0, 1);
    put(vch, 13);
    iface(1, 0, 1, 2);
    put(vsh, 14);
    memcpy(fu + 5, bogus, 16);
    put(fu, 27);
    frame(0x05, 1, 320, 240, 0, 333333, 1, iv);
    fu[3] = 2;
    memcpy(fu + 5, nv12, 16);
    fu[21] = 12;
    put(fu, 27);
    frame(0x05, 1, 320, 240, 0, 333333, 1, iv);
    endpoint(0x82, 2, 1024, 0);
    uint8_t comp[6] = { 6, 0x30, 15, 0, 0, 0 };
    put(comp, 6);
    iface(1, 1, 1, 2);
    endpoint(0x83, 5, 1024, 1);
    comp[2] = 2;
    b16(comp + 4, 3072);
    put(comp, 6);
    b16(cfg + 2, len);

    CHECK(UVCParseConfiguration(cfg, len, 0, &d) == 0);
    CHECK(d.version == 0x0100);
    CHECK(d.stream.bulk && d.stream.endpoint == 0x82);
    // the unknown GUID is skipped along with its frames
    CHECK(d.stream.formatCount == 1 && d.stream.formats[0].pixel == kUVCPixelNV12 && d.stream.formats[0].index == 2);
    CHECK(d.stream.formats[0].frameCount == 1 && d.stream.formats[0].frames[0].maxFrameBytes == 320 * 240 * 12 / 8);
    CHECK(d.stream.altCount == 2 && d.stream.alts[1].bytesPerInterval == 3072);
    CHECK(UVCAlternateBytes(&d.stream.alts[1], 1) == 3072);
    CHECK(UVCAlternateBytes(&d.stream.alts[0], 1) == 0);
}

static void testProbe(void)
{
    struct UVCProbe p, q;
    uint8_t b[48];

    CHECK(UVCProbeLength(0x0100) == 26);
    CHECK(UVCProbeLength(0x0110) == 34);
    CHECK(UVCProbeLength(0x0150) == 48);
    memset(&p, 0, sizeof(p));
    p.hint = 1;
    p.formatIndex = 2;
    p.frameIndex = 3;
    p.frameInterval = 333333;
    p.maxVideoFrameSize = 0x12345678;
    p.maxPayloadTransferSize = 3072;
    p.clockFrequency = 48000000;
    p.framingInfo = 3;
    UVCProbePack(&p, b, 34);
    CHECK(b[0] == 1 && b[1] == 0 && b[2] == 2 && b[3] == 3);
    CHECK(b[4] == 0x15 && b[5] == 0x16 && b[6] == 0x05 && b[7] == 0);
    CHECK(b[18] == 0x78 && b[21] == 0x12);
    CHECK(b[22] == 0x00 && b[23] == 0x0c);
    CHECK(b[30] == 3);
    UVCProbeUnpack(b, 34, &q);
    CHECK(memcmp(&p, &q, sizeof(p)) == 0);
    UVCProbeUnpack(b, 26, &q);
    CHECK(q.clockFrequency == 0 && q.maxPayloadTransferSize == 3072);
}

struct Got {
    int count;
    size_t lengths[16];
    uint8_t first[16];
    uint32_t pts[16];
    int hasPTS[16];
};

static void gotFrame(void *ctx, const uint8_t *data, size_t length, uint32_t pts, int hasPTS)
{
    struct Got *g = ctx;
    if (g->count < 16) {
        g->lengths[g->count] = length;
        g->first[g->count] = data[0];
        g->pts[g->count] = pts;
        g->hasPTS[g->count] = hasPTS;
    }
    g->count++;
}

// one packet: a 12-byte header with PTS and SCR, then n bytes of value v
static size_t packet(uint8_t *p, int fid, int eof, int err, size_t n, uint8_t v, uint32_t pts)
{
    p[0] = 12;
    p[1] = kUVCHeaderEOH | kUVCHeaderPTS | kUVCHeaderSCR | (fid ? kUVCHeaderFID : 0) | (eof ? kUVCHeaderEOF : 0) |
           (err ? kUVCHeaderERR : 0);
    b32(p + 2, pts);
    memset(p + 6, 0, 6);
    memset(p + 12, v, n);
    return 12 + n;
}

static void testAssembler(void)
{
    static uint8_t buf[4096], pk[2048];
    struct UVCAssembler a;
    struct Got g;
    size_t n;

    // uncompressed frames of 300 bytes as three packets of 100
    memset(&g, 0, sizeof(g));
    UVCAssemblerInit(&a, buf, sizeof(buf), 300, gotFrame, &g);
    // the tail of a frame already under way is thrown away
    n = packet(pk, 1, 1, 0, 100, 9, 1);
    UVCAssemblerPacket(&a, pk, n);
    CHECK(g.count == 0);
    for (int fr = 0; fr < 3; fr++) {
        for (int k = 0; k < 3; k++) {
            n = packet(pk, fr & 1, k == 2, 0, 100, (uint8_t)(fr * 10 + k), 1000 + fr);
            UVCAssemblerPacket(&a, pk, n);
        }
        // empty packets after the end, as isochronous devices send while idle
        n = packet(pk, fr & 1, 0, 0, 0, 0, 0);
        UVCAssemblerPacket(&a, pk, n);
    }
    CHECK(g.count == 3);
    CHECK(g.lengths[0] == 300 && g.first[0] == 0 && g.first[1] == 10 && g.first[2] == 20);
    CHECK(g.pts[1] == 1001 && g.hasPTS[1]);

    // no EOF bits: the FID flip closes each frame
    memset(&g, 0, sizeof(g));
    UVCAssemblerInit(&a, buf, sizeof(buf), 300, gotFrame, &g);
    for (int fr = 0; fr < 4; fr++)
        for (int k = 0; k < 3; k++) {
            n = packet(pk, fr & 1, 0, 0, 100, (uint8_t)fr, 0);
            UVCAssemblerPacket(&a, pk, n);
        }
    // the first was partial as far as the assembler knew, the last is still open
    CHECK(g.count == 2 && g.first[0] == 1 && g.first[1] == 2);

    // a frame marked in error, a short one, an overflowing one and bad headers are dropped
    memset(&g, 0, sizeof(g));
    UVCAssemblerInit(&a, buf, 400, 300, gotFrame, &g);
    a.synced = 1;
    n = packet(pk, 0, 0, 1, 100, 1, 0); UVCAssemblerPacket(&a, pk, n);
    n = packet(pk, 0, 0, 0, 100, 1, 0); UVCAssemblerPacket(&a, pk, n);
    n = packet(pk, 0, 1, 0, 100, 1, 0); UVCAssemblerPacket(&a, pk, n);
    n = packet(pk, 1, 1, 0, 200, 2, 0); UVCAssemblerPacket(&a, pk, n);
    for (int k = 0; k < 5; k++) {
        n = packet(pk, 0, k == 4, 0, 100, 3, 0);
        UVCAssemblerPacket(&a, pk, n);
    }
    uint8_t junk[3] = { 40, 0x80, 0 };
    UVCAssemblerPacket(&a, junk, 3);
    junk[0] = 1;
    junk[1] = 0x80;
    UVCAssemblerPacket(&a, junk, 2);
    // a header with EOH clear, as many cameras send, still counts
    pk[0] = 2;
    pk[1] = 0;
    UVCAssemblerPacket(&a, pk, 2);
    n = packet(pk, 1, 1, 0, 300, 4, 0); UVCAssemblerPacket(&a, pk, n);
    CHECK(g.count == 1 && g.first[0] == 4);
    CHECK(a.dropped == 3 && a.overflows == 1 && a.errors == 3);

    // compressed frames take any size
    memset(&g, 0, sizeof(g));
    UVCAssemblerInit(&a, buf, sizeof(buf), 0, gotFrame, &g);
    a.synced = 1;
    n = packet(pk, 0, 1, 0, 77, 5, 0); UVCAssemblerPacket(&a, pk, n);
    n = packet(pk, 1, 0, 0, 50, 6, 0); UVCAssemblerPacket(&a, pk, n);
    n = packet(pk, 1, 1, 0, 51, 6, 0); UVCAssemblerPacket(&a, pk, n);
    CHECK(g.count == 2 && g.lengths[0] == 77 && g.lengths[1] == 101);
}

static void testBulk(void)
{
    static uint8_t buf[8192], pk[2048];
    struct UVCAssembler a;
    struct Got g;

    // 1000-byte frames in payloads of up to 512 bytes a transfer: header and 500, then 500 more short
    memset(&g, 0, sizeof(g));
    UVCAssemblerInit(&a, buf, sizeof(buf), 1000, gotFrame, &g);
    a.synced = 1;
    for (int fr = 0; fr < 2; fr++) {
        packet(pk, fr, 1, 0, 500, (uint8_t)(fr + 1), 0);
        UVCAssemblerBulk(&a, pk, 512, 512);
        memset(pk, fr + 1, 500);
        UVCAssemblerBulk(&a, pk, 500, 512);
    }
    CHECK(g.count == 2 && g.lengths[0] == 1000 && g.first[1] == 2);
    // a payload that is not the frame's last waits for the next header
    memset(&g, 0, sizeof(g));
    UVCAssemblerInit(&a, buf, sizeof(buf), 600, gotFrame, &g);
    a.synced = 1;
    packet(pk, 0, 0, 0, 300, 7, 0);
    UVCAssemblerBulk(&a, pk, 312, 512);
    packet(pk, 0, 1, 0, 300, 7, 0);
    UVCAssemblerBulk(&a, pk, 312, 512);
    CHECK(g.count == 1 && g.lengths[0] == 600);
}

static void testJPEG(void)
{
    // SOI, a DQT stub, SOF0 stub, SOS stub and some entropy data, then EOI
    static const uint8_t jpg[] = { 0xff, 0xd8, 0xff, 0xdb, 0x00, 0x04, 0x00, 0x01, 0xff, 0xc0, 0x00, 0x03, 0x08,
                                   0xff, 0xda, 0x00, 0x03, 0x01, 0x12, 0x34, 0xff, 0xd9 };
    static uint8_t out[1024];
    size_t n = UVCJPEGAddHuffmanTables(jpg, sizeof(jpg), out, sizeof(out));

    CHECK(n == sizeof(jpg) + 420);
    CHECK(out[13] == 0xff && out[14] == 0xc4 && out[15] == 0x01 && out[16] == 0xa2);
    CHECK(out[13 + 420] == 0xff && out[14 + 420] == 0xda);
    CHECK(memcmp(out + n - 2, "\xff\xd9", 2) == 0);
    // one with its own tables is copied
    uint8_t own[] = { 0xff, 0xd8, 0xff, 0xc4, 0x00, 0x02, 0xff, 0xda, 0x00, 0x02, 0xff, 0xd9 };
    CHECK(UVCJPEGAddHuffmanTables(own, sizeof(own), out, sizeof(out)) == sizeof(own));
    CHECK(UVCJPEGAddHuffmanTables(jpg, sizeof(jpg), out, 100) == 0);
    CHECK(UVCJPEGAddHuffmanTables(jpg + 2, sizeof(jpg) - 2, out, sizeof(out)) == 0);
}

int main(void)
{
    testDescriptors();
    testBulkAndSuperSpeed();
    testProbe();
    testAssembler();
    testBulk();
    testJPEG();
    printf("%s\n", failures ? "uvctest: FAILED" : "uvctest: ok");
    return failures != 0;
}
