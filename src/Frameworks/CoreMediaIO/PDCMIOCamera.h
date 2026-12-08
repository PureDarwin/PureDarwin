// PDCMIOCamera.h - the cameras PDUSBVideo drives, listed and streamed for AVFoundation, below the DAL property calls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDCMIOCAMERA_H
#define PDCMIOCAMERA_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// one dictionary per camera, keys as below, its formats an array of dictionaries with the PDUSBVideo keys
// (Format, Frame, Pixel, Width, Height, FrameBytes, Intervals in 100 ns, Default)
#define kPDCMIOCameraUniqueIDKey CFSTR("UniqueID")
#define kPDCMIOCameraNameKey CFSTR("Name")
#define kPDCMIOCameraManufacturerKey CFSTR("Manufacturer")
#define kPDCMIOCameraModelIDKey CFSTR("ModelID")
#define kPDCMIOCameraFormatsKey CFSTR("Formats")

CFArrayRef PDCMIOCopyCameras(void);

typedef struct PDCMIOStream *PDCMIOStreamRef;

typedef struct {
    uint32_t width, height;
    uint32_t pixel;             // 'yuvs', '2vuy', '420v' or 'dmb1'
    uint32_t interval;          // 100 ns units
} PDCMIOStreamInfo;

// starts the camera with the given format, frame size and interval, the nearest it offers
PDCMIOStreamRef PDCMIOStreamOpen(CFStringRef uniqueID, uint32_t format, uint32_t frame, uint32_t interval, PDCMIOStreamInfo *info);
// the next frame, valid until the next call or close. returns 0, or a kern_return_t such as a timeout
int PDCMIOStreamNextFrame(PDCMIOStreamRef s, uint32_t timeoutMs, const void **data, size_t *length, uint64_t *hostTime, uint64_t *seq);
// frames, dropped, header errors, packets, overflows
int PDCMIOStreamStatistics(PDCMIOStreamRef s, uint64_t out[5]);
void PDCMIOStreamClose(PDCMIOStreamRef s);

#ifdef __cplusplus
}
#endif

#endif
