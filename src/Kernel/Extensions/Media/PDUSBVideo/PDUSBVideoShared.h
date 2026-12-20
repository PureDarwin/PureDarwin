// PDUSBVideoShared.h - what PDUSBVideo shares with CoreMediaIO: the user client's methods and the frame ring it maps
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PDUSBVIDEOSHARED_H
#define _PDUSBVIDEOSHARED_H

#include <stdint.h>

// methods of the user client, scalars in and out
enum {
    kPDUSBVideoStart = 0,       // format, frame, interval (100 ns) -> width, height, pixel, interval, slot bytes, slots
    kPDUSBVideoStop = 1,
    kPDUSBVideoWaitFrame = 2,   // last seq, timeout ms -> slot, seq, length, host time, device pts
    kPDUSBVideoStatistics = 3,  // -> frames, dropped, errors, packets, overflows
    kPDUSBVideoMethodCount = 4,
};

enum {
    kPDUSBVideoSlots = 4,
    kPDUSBVideoRingHeaderBytes = 4096,
    kPDUSBVideoRingMagic = 0x55564331,  // 'UVC1'
};

// the mapped ring: this header, then the slots one after another from kPDUSBVideoRingHeaderBytes. a slot stays
// unwritten while it is the one the last wait handed out
struct PDUSBVideoSlot {
    uint64_t seq;
    uint64_t hostTime;
    uint32_t length;
    uint32_t pts;
};

struct PDUSBVideoRing {
    uint32_t magic;
    uint32_t slots;
    uint32_t slotBytes;
    uint32_t pixel;
    uint32_t width;
    uint32_t height;
    uint64_t seq;
    struct PDUSBVideoSlot slot[kPDUSBVideoSlots];
};

// registry properties of the driver
#define kPDUSBVideoNameKey "PDUSBVideoName"
#define kPDUSBVideoManufacturerKey "PDUSBVideoManufacturer"
#define kPDUSBVideoUniqueIDKey "PDUSBVideoUniqueID"
#define kPDUSBVideoModelKey "PDUSBVideoModelID"
#define kPDUSBVideoFormatsKey "PDUSBVideoFormats"
// each format entry: its UVC format and frame index, pixel code, size, frame bytes, intervals in 100 ns
#define kPDUSBVideoFormatIndexKey "Format"
#define kPDUSBVideoFrameIndexKey "Frame"
#define kPDUSBVideoPixelKey "Pixel"
#define kPDUSBVideoWidthKey "Width"
#define kPDUSBVideoHeightKey "Height"
#define kPDUSBVideoFrameBytesKey "FrameBytes"
#define kPDUSBVideoIntervalsKey "Intervals"
#define kPDUSBVideoDefaultKey "Default"

#endif
