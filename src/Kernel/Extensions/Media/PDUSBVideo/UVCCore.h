// UVCCore.h - USB Video Class descriptors, probe and commit, and payload assembly, with no kernel calls so a host test can run them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _UVCCORE_H
#define _UVCCORE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    kUVCMaxFormats = 8,
    kUVCMaxFrames = 16,
    kUVCMaxIntervals = 8,
    kUVCMaxAlts = 16,
};

// descriptor types and subtypes (UVC 1.5 appendix A)
enum {
    kUVCDescInterface = 0x04,
    kUVCDescEndpoint = 0x05,
    kUVCDescIAD = 0x0b,
    kUVCDescCSInterface = 0x24,
    kUVCDescSSCompanion = 0x30,
    kUVCClassVideo = 0x0e,
    kUVCSubclassControl = 0x01,
    kUVCSubclassStreaming = 0x02,
    kUVCVCHeader = 0x01,
    kUVCVSInputHeader = 0x01,
    kUVCVSFormatUncompressed = 0x04,
    kUVCVSFrameUncompressed = 0x05,
    kUVCVSFormatMJPEG = 0x06,
    kUVCVSFrameMJPEG = 0x07,
};

// class requests (UVC 1.5 A.8) and the streaming interface controls (A.9.7)
enum {
    kUVCSetCur = 0x01,
    kUVCGetCur = 0x81,
    kUVCGetMin = 0x82,
    kUVCGetMax = 0x83,
    kUVCProbeControl = 0x01,
    kUVCCommitControl = 0x02,
};

// payload header bits (UVC 1.5 2.4.3.3)
enum {
    kUVCHeaderFID = 0x01,
    kUVCHeaderEOF = 0x02,
    kUVCHeaderPTS = 0x04,
    kUVCHeaderSCR = 0x08,
    kUVCHeaderERR = 0x40,
    kUVCHeaderEOH = 0x80,
};

// the pixel layouts, named by the codes CoreVideo and CoreMedia use for them
enum {
    kUVCPixelYUY2 = 0x79757673,  // 'yuvs', Y0 U Y1 V
    kUVCPixelUYVY = 0x32767579,  // '2vuy', U Y0 V Y1
    kUVCPixelNV12 = 0x34323076,  // '420v', Y plane then interleaved CbCr
    kUVCPixelMJPEG = 0x646d6231, // 'dmb1', motion JPEG
};

struct UVCFrame {
    uint8_t index;
    uint16_t width, height;
    uint32_t maxFrameBytes;
    uint32_t defaultInterval;    // 100 ns units
    uint8_t intervalCount;       // 0 for a continuous range
    uint32_t intervals[kUVCMaxIntervals];
    uint32_t minInterval, maxInterval, stepInterval;
};

struct UVCFormat {
    uint8_t index;
    uint32_t pixel;
    uint8_t bitsPerPixel;
    uint8_t defaultFrame;
    uint8_t frameCount;
    struct UVCFrame frames[kUVCMaxFrames];
};

struct UVCAlternate {
    uint8_t alternate;
    uint8_t endpoint;
    uint8_t interval;
    uint8_t isochronous;
    uint16_t maxPacket;          // the descriptor's field, size and transactions together
    uint32_t bytesPerInterval;
};

struct UVCStreaming {
    uint8_t interfaceNumber;
    uint8_t endpoint;
    uint8_t bulk;                // its data endpoint is in alternate 0
    uint8_t formatCount;
    struct UVCFormat formats[kUVCMaxFormats];
    uint8_t altCount;
    struct UVCAlternate alts[kUVCMaxAlts];
};

struct UVCDescription {
    uint16_t version;            // bcdUVC
    uint8_t controlInterface;
    uint32_t clockHz;
    struct UVCStreaming stream;
};

// the function whose VideoControl interface is controlInterface, and the first streaming interface it lists.
// returns 0, or -1 when the configuration has no such function
int UVCParseConfiguration(const uint8_t *config, size_t length, uint8_t controlInterface, struct UVCDescription *out);

const struct UVCFormat *UVCFindFormat(const struct UVCStreaming *s, uint8_t formatIndex);
const struct UVCFrame *UVCFindFrame(const struct UVCFormat *f, uint8_t frameIndex);
// the interval nearest the one asked for that the frame offers
uint32_t UVCNearestInterval(const struct UVCFrame *f, uint32_t interval);

// how many bytes an isochronous alternate moves per service interval, a SuperSpeed one's from its companion
uint32_t UVCAlternateBytes(const struct UVCAlternate *a, int superSpeed);
// the smallest alternate that carries need bytes an interval, else the largest. returns its index or -1
int UVCPickAlternate(const struct UVCStreaming *s, uint32_t need, int superSpeed);

// the probe and commit block (UVC 1.5 4.3.1.1), 26 bytes in 1.0, 34 in 1.1, 48 in 1.5
struct UVCProbe {
    uint16_t hint;
    uint8_t formatIndex, frameIndex;
    uint32_t frameInterval;
    uint16_t keyFrameRate, pFrameRate, compQuality, compWindowSize, delay;
    uint32_t maxVideoFrameSize, maxPayloadTransferSize;
    uint32_t clockFrequency;
    uint8_t framingInfo, preferedVersion, minVersion, maxVersion;
};

size_t UVCProbeLength(uint16_t version);
void UVCProbePack(const struct UVCProbe *p, uint8_t *out, size_t length);
void UVCProbeUnpack(const uint8_t *in, size_t length, struct UVCProbe *p);

// frames rebuilt from payloads (UVC 1.5 2.4.3). each isochronous packet or bulk payload starts with a header,
// a frame ends at a set EOF bit or where the FID bit flips. a frame with an ERR bit, one that overflows the
// buffer, or an uncompressed frame of the wrong size is dropped
typedef void (*UVCFrameReady)(void *context, const uint8_t *data, size_t length, uint32_t pts, int hasPTS);

struct UVCAssembler {
    uint8_t *buffer;
    size_t capacity;
    size_t length;
    size_t expect;               // an uncompressed frame's exact size, 0 for compressed ones
    int fid;
    int synced;                  // the first frame boundary was seen, what came before it was a partial frame
    int bad;
    int hasPTS;
    uint32_t pts;
    int inPayload;               // bulk: the last transfer filled its buffer, the next one continues the payload
    UVCFrameReady ready;
    void *context;
    uint64_t frames, dropped, errors, packets, overflows;
};

void UVCAssemblerInit(struct UVCAssembler *a, uint8_t *buffer, size_t capacity, size_t expect, UVCFrameReady ready, void *context);
void UVCAssemblerReset(struct UVCAssembler *a);
// one isochronous packet, header included
void UVCAssemblerPacket(struct UVCAssembler *a, const uint8_t *p, size_t n);
// one bulk transfer of up to transferSize bytes, a full one leaves the payload open
void UVCAssemblerBulk(struct UVCAssembler *a, const uint8_t *p, size_t n, size_t transferSize);

// a JPEG from a camera often has no Huffman tables and means the ones in ITU T.81 annex K.3. writes the
// frame with those tables put in before its start of scan, returns the bytes written or 0 if out is too small.
// a frame with its own tables is copied as it is
size_t UVCJPEGAddHuffmanTables(const uint8_t *in, size_t n, uint8_t *out, size_t capacity);

#ifdef __cplusplus
}
#endif

#endif
