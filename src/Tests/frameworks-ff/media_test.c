// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreMedia/CMSampleBuffer.h>
#include <CoreGraphics/CGImage.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "common.h"

typedef struct OpaqueVTDecompressionSession *VTDecompressionSessionRef;
typedef uint32_t VTDecodeFrameFlags, VTDecodeInfoFlags;
typedef void (*VTDecompressionOutputCallback)(void *, void *, OSStatus, VTDecodeInfoFlags, CVImageBufferRef, CMTime, CMTime);
typedef struct {
    VTDecompressionOutputCallback decompressionOutputCallback;
    void *decompressionOutputRefCon;
} VTDecompressionOutputCallbackRecord;

extern const CFStringRef kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder;
OSStatus VTDecompressionSessionCreate(CFAllocatorRef, CMVideoFormatDescriptionRef, CFDictionaryRef, CFDictionaryRef, const void *,
                                      VTDecompressionSessionRef *);
OSStatus VTDecompressionSessionDecodeFrame(VTDecompressionSessionRef, CMSampleBufferRef, VTDecodeFrameFlags, void *, VTDecodeInfoFlags *);
OSStatus VTDecompressionSessionWaitForAsynchronousFrames(VTDecompressionSessionRef);
void VTDecompressionSessionInvalidate(VTDecompressionSessionRef);
OSStatus VTSessionCopyProperty(CFTypeRef, CFStringRef, CFAllocatorRef, void *);
OSStatus VTCreateCGImageFromCVPixelBuffer(CVPixelBufferRef, CFDictionaryRef, CGImageRef *);
OSStatus VTCompressionSessionCreate(CFAllocatorRef, int32_t, int32_t, CMVideoCodecType, CFDictionaryRef, CFDictionaryRef, CFAllocatorRef,
                                    const void *, void *, void **);
Boolean VTIsHardwareDecodeSupported(CMVideoCodecType);

typedef struct {
    int count;
    size_t width, height;
    uint8_t y, u, v;
    int ok_cgimage;
} hwdec_result_t;

static void hwdec_cb(void *refCon, void *srcRefCon, OSStatus status, VTDecodeInfoFlags infoFlags,
                     CVImageBufferRef imageBuffer, CMTime pts, CMTime dur)
{
    (void)srcRefCon;
    (void)infoFlags;
    (void)pts;
    (void)dur;
    hwdec_result_t *res = (hwdec_result_t *)refCon;
    if (status != noErr || imageBuffer == NULL)
        return;
    res->count++;
    res->width = CVPixelBufferGetWidth(imageBuffer);
    res->height = CVPixelBufferGetHeight(imageBuffer);
    if (CVPixelBufferLockBaseAddress(imageBuffer, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess) {
        const uint8_t *yp = CVPixelBufferGetBaseAddressOfPlane(imageBuffer, 0);
        size_t ys = CVPixelBufferGetBytesPerRowOfPlane(imageBuffer, 0);
        const uint8_t *uvp = CVPixelBufferGetBaseAddressOfPlane(imageBuffer, 1);
        size_t uvs = CVPixelBufferGetBytesPerRowOfPlane(imageBuffer, 1);
        if (yp && uvp && res->width >= 2 && res->height >= 2) {
            res->y = yp[(res->height / 2) * ys + (res->width / 2)];
            res->u = uvp[(res->height / 4) * uvs + (res->width / 2)];
            res->v = uvp[(res->height / 4) * uvs + (res->width / 2) + 1];
        }
        CVPixelBufferUnlockBaseAddress(imageBuffer, kCVPixelBufferLock_ReadOnly);
    }
    CGImageRef img = NULL;
    if (VTCreateCGImageFromCVPixelBuffer(imageBuffer, NULL, &img) == noErr && img != NULL) {
        res->ok_cgimage = (CGImageGetWidth(img) == res->width && CGImageGetHeight(img) == res->height);
        CGImageRelease(img);
    }
}

int main(void)
{
    CVPixelBufferRef pb = NULL;
    CHECK(CVPixelBufferCreate(NULL, 640, 360, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, NULL, &pb) == kCVReturnSuccess, "NV12 buffer");
    CHECK(CVPixelBufferGetPlaneCount(pb) == 2 && CVPixelBufferGetWidthOfPlane(pb, 1) == 320 && CVPixelBufferGetHeightOfPlane(pb, 1) == 180,
          "two planes, chroma half size");
    CHECK(CVPixelBufferLockBaseAddress(pb, 0) == kCVReturnSuccess && CVPixelBufferGetBaseAddressOfPlane(pb, 0) &&
          CVPixelBufferUnlockBaseAddress(pb, 0) == kCVReturnSuccess, "lock and plane address");
    CGImageRef nv12Img = NULL;
    CHECK(VTCreateCGImageFromCVPixelBuffer(pb, NULL, &nv12Img) == noErr && nv12Img &&
          CGImageGetWidth(nv12Img) == 640 && CGImageGetHeight(nv12Img) == 360, "NV12 to CGImage");
    CGImageRelease(nv12Img);
    CVBufferSetAttachment(pb, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    CFDictionaryRef att = CMCopyDictionaryOfAttachments(NULL, pb, kCMAttachmentMode_ShouldPropagate);
    CHECK(att && CFEqual(CFDictionaryGetValue(att, kCVImageBufferYCbCrMatrixKey), kCVImageBufferYCbCrMatrix_ITU_R_709_2), "attachments");

    const void *keys[] = { kCVPixelBufferIOSurfacePropertiesKey };
    CFDictionaryRef empty = CFDictionaryCreate(NULL, NULL, NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *values[] = { empty };
    CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CVPixelBufferRef sp = NULL;
    CHECK(CVPixelBufferCreate(NULL, 256, 128, kCVPixelFormatType_32BGRA, attrs, &sp) == kCVReturnSuccess && CVPixelBufferGetIOSurface(sp),
          "IOSurface-backed BGRA buffer");
    CHECK(CVPixelBufferGetBytesPerRow(sp) >= 1024 && CVPixelBufferGetPlaneCount(sp) == 0, "packed buffer reports no planes");
    CVPixelBufferRef wrapped = NULL;
    CHECK(CVPixelBufferCreateWithIOSurface(NULL, CVPixelBufferGetIOSurface(sp), NULL, &wrapped) == kCVReturnSuccess &&
          CVPixelBufferGetBaseAddress(wrapped) == CVPixelBufferGetBaseAddress(sp), "wrapping the same IOSurface shares memory");
    CHECK(CVPixelBufferCreate(NULL, 16, 16, 'zzzz', NULL, &sp) == kCVReturnInvalidPixelFormat, "unknown format rejected");

    // an avcC with one SPS and one PPS (64x64 H.264 Constrained Baseline)
    static const uint8_t sps[] = {
        0x67, 0x42, 0xc0, 0x0a, 0xdc, 0x42, 0x6c, 0x04, 0x40, 0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00, 0x0c, 0x83, 0xc4, 0x89, 0xe0
    };
    static const uint8_t pps[] = { 0x68, 0xce, 0x06, 0xf2 };
    uint8_t avcC[64];
    size_t ao = 0;
    avcC[ao++] = 1; avcC[ao++] = sps[1]; avcC[ao++] = sps[2]; avcC[ao++] = sps[3]; avcC[ao++] = 0xff;
    avcC[ao++] = 0xe1; avcC[ao++] = 0; avcC[ao++] = (uint8_t)sizeof(sps);
    memcpy(avcC + ao, sps, sizeof(sps)); ao += sizeof(sps);
    avcC[ao++] = 1; avcC[ao++] = 0; avcC[ao++] = (uint8_t)sizeof(pps);
    memcpy(avcC + ao, pps, sizeof(pps)); ao += sizeof(pps);

    CFDataRef data = CFDataCreate(NULL, avcC, (CFIndex)ao);
    const void *ak[] = { CFSTR("avcC") }, *av[] = { data };
    CFDictionaryRef atoms = CFDictionaryCreate(NULL, ak, av, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *ek[] = { kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms }, *ev[] = { atoms };
    CFDictionaryRef ext = CFDictionaryCreate(NULL, ek, ev, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CMVideoFormatDescriptionRef fd = NULL;
    CHECK(CMVideoFormatDescriptionCreate(NULL, kCMVideoCodecType_H264, 64, 64, ext, &fd) == noErr, "H.264 format description");
    CMVideoDimensions dim = CMVideoFormatDescriptionGetDimensions(fd);
    CHECK(dim.width == 64 && dim.height == 64 && CMFormatDescriptionGetMediaSubType(fd) == 'avc1', "dimensions and codec");
    size_t count = 0, size = 0;
    int nal = 0;
    const uint8_t *ps = NULL;
    CHECK(CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fd, 1, &ps, &size, &count, &nal) == noErr && count == 2 && size == sizeof(pps) &&
          ps[0] == 0x68 && nal == 4, "PPS from avcC (count %zu size %zu nal %d)", count, size, nal);

    uint8_t *mem = malloc(100);
    CMBlockBufferRef bb = NULL;
    CHECK(CMBlockBufferCreateWithMemoryBlock(NULL, mem, 100, kCFAllocatorMalloc, NULL, 10, 80, 0, &bb) == noErr &&
          CMBlockBufferGetDataLength(bb) == 80, "block buffer");
    memset(mem, 7, 100);
    uint8_t copy[4];
    CHECK(CMBlockBufferCopyDataBytes(bb, 76, 4, copy) == noErr && copy[3] == 7 &&
          CMBlockBufferCopyDataBytes(bb, 78, 4, copy) != noErr, "copy bytes and bounds");
    CMSampleTimingInfo t = { CMTimeMake(1, 30), CMTimeMake(90, 30), kCMTimeInvalid };
    size_t sizes[] = { 80 };
    CMSampleBufferRef sb = NULL;
    CHECK(CMSampleBufferCreate(NULL, bb, true, NULL, NULL, fd, 1, 1, &t, 1, sizes, &sb) == noErr && CMSampleBufferIsValid(sb), "sample buffer");
    CHECK(CMSampleBufferGetTotalSampleSize(sb) == 80 && CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sb)) == 3.0, "size and time");
    CFArrayRef sa = CMSampleBufferGetSampleAttachmentsArray(sb, true);
    CHECK(sa && CFArrayGetCount(sa) == 1, "sample attachments array");

    CMTimebaseRef tb = NULL;
    CHECK(CMTimebaseCreateWithMasterClock(NULL, CMClockGetHostTimeClock(), &tb) == noErr && CMTimebaseSetRate(tb, 1.0) == noErr, "timebase runs");
    usleep(50000);
    double secs = CMTimeGetSeconds(CMTimebaseGetTime(tb));
    CHECK(secs > 0.03 && secs < 1.0, "timebase advanced %.3f s", secs);

    void *enc = (void *)1;
    CHECK(VTCompressionSessionCreate(NULL, 640, 480, 'avc1', NULL, NULL, NULL, NULL, NULL, &enc) == -12908 && enc == NULL, "no encoder");

    if (VTIsHardwareDecodeSupported('avc1')) {
        hwdec_result_t res;
        memset(&res, 0, sizeof(res));
        VTDecompressionOutputCallbackRecord cb = { hwdec_cb, &res };
        VTDecompressionSessionRef vt = NULL;
        CHECK(VTDecompressionSessionCreate(NULL, fd, NULL, NULL, &cb, &vt) == noErr && vt != NULL, "hardware H.264 session");
        CFBooleanRef hw = NULL;
        CHECK(VTSessionCopyProperty(vt, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder, NULL, &hw) == noErr &&
              hw == kCFBooleanTrue, "reports hardware accelerated");
        if (hw)
            CFRelease(hw);

        // AVCC length-prefixed IDR slice (33 bytes)
        static const uint8_t idr_avcc[] = {
            0x00, 0x00, 0x00, 0x21,
            0x65, 0x88, 0x84, 0x3f, 0xff, 0xff, 0xc1, 0x14, 0x50, 0x00, 0x2b, 0xe3,
            0x80, 0x00, 0x83, 0x24, 0x70, 0x00, 0x10, 0x53, 0x93, 0x93, 0x93, 0xae,
            0xba, 0xeb, 0xae, 0xba, 0xeb, 0xae, 0xba, 0xeb, 0xc0
        };
        uint8_t *idrBuf = malloc(sizeof(idr_avcc));
        memcpy(idrBuf, idr_avcc, sizeof(idr_avcc));
        CMBlockBufferRef idrBB = NULL;
        CHECK(CMBlockBufferCreateWithMemoryBlock(NULL, idrBuf, sizeof(idr_avcc), kCFAllocatorMalloc, NULL, 0, sizeof(idr_avcc), 0, &idrBB) == noErr,
              "IDR block buffer");
        size_t idrSz[] = { sizeof(idr_avcc) };
        CMSampleBufferRef idrSB = NULL;
        CHECK(CMSampleBufferCreate(NULL, idrBB, true, NULL, NULL, fd, 1, 1, &t, 1, idrSz, &idrSB) == noErr, "IDR sample buffer");
        CHECK(VTDecompressionSessionDecodeFrame(vt, idrSB, 0, NULL, NULL) == noErr, "hardware H.264 decode");
        CHECK(VTDecompressionSessionWaitForAsynchronousFrames(vt) == noErr, "hardware H.264 flush");
        CHECK(res.count == 1 && res.width == 64 && res.height == 64, "decoded 1 frame 64x64 (got %d %zux%zu)", res.count, res.width, res.height);
        CHECK(abs((int)res.y - 116) <= 2 && abs((int)res.u - 166) <= 2 && abs((int)res.v - 95) <= 2,
              "decoded pixels Y=%u U=%u V=%u", res.y, res.u, res.v);
        CHECK(res.ok_cgimage == 1, "hardware decoded NV12 -> CGImage");
        VTDecompressionSessionInvalidate(vt);
        CFRelease(vt);
    } else {
        VTDecompressionSessionRef vt = (void *)1;
        CHECK(VTDecompressionSessionCreate(NULL, fd, NULL, NULL, NULL, &vt) == -12906 && vt == NULL, "no H.264 decoder");
    }
    DONE("CoreVideo/CoreMedia/VideoToolbox");
}
