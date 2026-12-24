// VideoToolbox.c - hardware-accelerated video decompression via pdvideod (NVDEC) and CGImage conversion
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRuntime.h>
#include <CoreMedia/CMSampleBuffer.h>
#include <CoreVideo/CVPixelBuffer.h>
#include <CoreGraphics/CGImage.h>
#include <CoreGraphics/CGDataProvider.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "pdvideod_proto.h"
#include "vt_hwdec.h"

typedef CFTypeRef VTSessionRef;
typedef struct OpaqueVTDecompressionSession *VTDecompressionSessionRef;
typedef struct OpaqueVTCompressionSession *VTCompressionSessionRef;
typedef uint32_t VTDecodeFrameFlags, VTDecodeInfoFlags, VTEncodeInfoFlags;

enum {
    kVTPropertyNotSupportedErr = -12900,
    kVTPropertyReadOnlyErr = -12901,
    kVTParameterErr = -12902,
    kVTInvalidSessionErr = -12903,
    kVTAllocationFailedErr = -12904,
    kVTPixelTransferNotSupportedErr = -12905,
    kVTCouldNotFindVideoDecoderErr = -12906,
    kVTCouldNotCreateInstanceErr = -12907,
    kVTCouldNotFindVideoEncoderErr = -12908,
    kVTVideoDecoderBadDataErr = -12909,
    kVTVideoDecoderUnsupportedDataFormatErr = -12910,
    kVTVideoDecoderMalfunctionErr = -12911,
};

enum {
    kVTDecodeFrame_EnableAsynchronousDecompression = 1u << 0,
    kVTDecodeFrame_DoNotOutputFrame = 1u << 1,
};

typedef void (*VTDecompressionOutputCallback)(void *decompressionOutputRefCon, void *sourceFrameRefCon,
                                              OSStatus status, VTDecodeInfoFlags infoFlags,
                                              CVImageBufferRef imageBuffer, CMTime presentationTimeStamp,
                                              CMTime presentationDuration);

typedef struct VTDecompressionOutputCallbackRecord {
    VTDecompressionOutputCallback decompressionOutputCallback;
    void *decompressionOutputRefCon;
} VTDecompressionOutputCallbackRecord;

typedef void (^VTDecompressionOutputHandler)(OSStatus status, VTDecodeInfoFlags infoFlags,
                                             CVImageBufferRef imageBuffer, CMTime presentationTimeStamp,
                                             CMTime presentationDuration);

// CoreMedia HEVC parameter set helper (defined in CoreMedia)
extern OSStatus CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(CMFormatDescriptionRef videoDesc, size_t parameterSetIndex,
                                                                   const uint8_t **parameterSetPointerOut,
                                                                   size_t *parameterSetSizeOut,
                                                                   size_t *parameterSetCountOut,
                                                                   int *NALUnitHeaderLengthOut);

#define KEY(name) const CFStringRef name = CFSTR(#name);
KEY(kVTCompressionPropertyKey_AllowFrameReordering)
KEY(kVTCompressionPropertyKey_AverageBitRate)
KEY(kVTCompressionPropertyKey_BaseLayerFrameRateFraction)
KEY(kVTCompressionPropertyKey_ConstantBitRate)
KEY(kVTCompressionPropertyKey_ColorPrimaries)
KEY(kVTCompressionPropertyKey_ExpectedFrameRate)
KEY(kVTCompressionPropertyKey_MaxFrameDelayCount)
KEY(kVTCompressionPropertyKey_MaxKeyFrameInterval)
KEY(kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality)
KEY(kVTCompressionPropertyKey_ProfileLevel)
KEY(kVTCompressionPropertyKey_RealTime)
KEY(kVTCompressionPropertyKey_TransferFunction)
KEY(kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder)
KEY(kVTCompressionPropertyKey_YCbCrMatrix)
KEY(kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder)
KEY(kVTCompressionPropertyKey_Quality)
KEY(kVTCompressionPropertyKey_MaxH264SliceBytes)
KEY(kVTCompressionPropertyKey_MoreFramesAfterEnd)
KEY(kVTCompressionPropertyKey_MoreFramesBeforeStart)
KEY(kVTCompressionPropertyKey_PixelAspectRatio)
KEY(kVTCompressionPropertyKey_AllowOpenGOP)
KEY(kVTCompressionPropertyKey_H264EntropyMode)
KEY(kVTDecompressionPropertyKey_RealTime)
KEY(kVTProfileLevel_H264_Baseline_1_3)
KEY(kVTH264EntropyMode_CAVLC)
KEY(kVTH264EntropyMode_CABAC)
KEY(kVTEncodeFrameOptionKey_ForceKeyFrame)
KEY(kVTProfileLevel_H264_Baseline_AutoLevel)
KEY(kVTProfileLevel_H264_Main_AutoLevel)
KEY(kVTProfileLevel_H264_High_AutoLevel)
KEY(kVTCompressionPropertyKey_DataRateLimits)
KEY(kVTProfileLevel_H264_Baseline_3_0)
KEY(kVTProfileLevel_H264_Baseline_3_1)
KEY(kVTProfileLevel_H264_Baseline_3_2)
KEY(kVTProfileLevel_H264_Baseline_4_0)
KEY(kVTProfileLevel_H264_Baseline_4_1)
KEY(kVTProfileLevel_H264_Baseline_4_2)
KEY(kVTProfileLevel_H264_Baseline_5_0)
KEY(kVTProfileLevel_H264_Baseline_5_1)
KEY(kVTProfileLevel_H264_Baseline_5_2)
KEY(kVTProfileLevel_H264_Main_3_0)
KEY(kVTProfileLevel_H264_Main_3_1)
KEY(kVTProfileLevel_H264_Main_3_2)
KEY(kVTProfileLevel_H264_Main_4_0)
KEY(kVTProfileLevel_H264_Main_4_1)
KEY(kVTProfileLevel_H264_Main_4_2)
KEY(kVTProfileLevel_H264_Main_5_0)
KEY(kVTProfileLevel_H264_Main_5_1)
KEY(kVTProfileLevel_H264_Main_5_2)
KEY(kVTProfileLevel_H264_High_3_0)
KEY(kVTProfileLevel_H264_High_3_1)
KEY(kVTProfileLevel_H264_High_3_2)
KEY(kVTProfileLevel_H264_High_4_0)
KEY(kVTProfileLevel_H264_High_4_1)
KEY(kVTProfileLevel_H264_High_4_2)
KEY(kVTProfileLevel_H264_High_5_0)
KEY(kVTProfileLevel_H264_High_5_1)
KEY(kVTProfileLevel_H264_High_5_2)
KEY(kVTVideoEncoderList_EncoderName)
KEY(kVTVideoEncoderList_EncoderID)
KEY(kVTVideoEncoderList_CodecType)
KEY(kVTVideoEncoderList_IsHardwareAccelerated)
KEY(kVTVideoDecoderSpecification_EnableHardwareAcceleratedVideoDecoder)
KEY(kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder)
KEY(kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder)
KEY(kVTVideoEncoderSpecification_EnableLowLatencyRateControl)
KEY(kVTVideoEncoderSpecification_EncoderID)
KEY(kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder)

// --- pdvideod Unix-socket transport helpers ---

static const char *pdvd_socket_path(void)
{
    const char *env = getenv("PDVIDEOD_SOCKET");
    return (env != NULL && env[0] != 0) ? env : PDVD_SOCKET_DEFAULT;
}

static int pdvd_connect(void)
{
    const char *path = pdvd_socket_path();
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(sa.sun_path))
        return -1;
    strcpy(sa.sun_path, path);

    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    // frames of several MB come back: room for a whole one rather than 8 KB at a time
    int buf = 4 << 20;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &buf, sizeof(buf));
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int pdvd_read_full(int fd, void *buf, size_t n)
{
    uint8_t *p = (uint8_t *)buf;
    while (n > 0) {
        ssize_t r = read(fd, p, n);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            return -1;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int pdvd_write_full(int fd, const void *buf, size_t n)
{
    const uint8_t *p = (const uint8_t *)buf;
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int pdvd_send_req(int fd, uint32_t op, uint32_t session_id,
                         const void *hdr_extra, size_t hdr_extra_len,
                         const void *data, size_t data_len)
{
    size_t total = hdr_extra_len + data_len;
    if (total > PDVD_MAX_PAYLOAD)
        return -1;
    pdvd_req_hdr_t req;
    req.magic = PDVD_MAGIC;
    req.op = op;
    req.session_id = session_id;
    req.payload_len = (uint32_t)total;
    if (pdvd_write_full(fd, &req, sizeof(req)) < 0)
        return -1;
    if (hdr_extra_len > 0 && pdvd_write_full(fd, hdr_extra, hdr_extra_len) < 0)
        return -1;
    if (data_len > 0 && pdvd_write_full(fd, data, data_len) < 0)
        return -1;
    return 0;
}

static uint32_t codec_to_mask_bit(CMVideoCodecType codecType)
{
    switch (codecType) {
    case kCMVideoCodecType_H264:
        return PDVD_CODEC_H264;
    case kCMVideoCodecType_HEVC:
    case 0x68657631u: /* hev1 */
        return PDVD_CODEC_HEVC;
    case 0x76703039u: /* vp09 */
        return PDVD_CODEC_VP9;
    case 0x61763031u: /* av01 */
        return PDVD_CODEC_AV1;
    case 0x6d703276u: /* mp2v */
        return PDVD_CODEC_MPEG2;
    case 0x6d703476u: /* mp4v */
        return PDVD_CODEC_MPEG4;
    default:
        return 0;
    }
}

static Boolean pdvd_query_caps(pdvd_caps_t *capsOut)
{
    int fd = pdvd_connect();
    if (fd < 0)
        return false;
    pdvd_resp_hdr_t resp;
    Boolean ok = false;
    if (pdvd_send_req(fd, PDVD_OP_QUERY_CAPS, 0, NULL, 0, NULL, 0) == 0 &&
        pdvd_read_full(fd, &resp, sizeof(resp)) == 0 &&
        resp.magic == PDVD_MAGIC && resp.status == 0 &&
        resp.payload_len >= sizeof(pdvd_caps_t)) {
        if (pdvd_read_full(fd, capsOut, sizeof(*capsOut)) == 0)
            ok = true;
    }
    close(fd);
    return ok;
}

// --- NV12 -> 32BGRA color conversion (BT.601 limited/full range) ---

static inline uint8_t clamp_u8(int v)
{
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static void nv12_to_bgra(const uint8_t *yPlane, size_t yStride,
                         const uint8_t *uvPlane, size_t uvStride,
                         uint8_t *bgra, size_t bgraStride,
                         size_t width, size_t height, Boolean fullRange)
{
    for (size_t row = 0; row < height; row++) {
        const uint8_t *yRow = yPlane + row * yStride;
        const uint8_t *uvRow = uvPlane + (row >> 1) * uvStride;
        uint8_t *dst = bgra + row * bgraStride;
        for (size_t col = 0; col < width; col++) {
            int Y = (int)yRow[col];
            int U = (int)uvRow[(col & ~(size_t)1)] - 128;
            int V = (int)uvRow[(col & ~(size_t)1) + 1] - 128;
            int C = fullRange ? (Y << 8) : (298 * (Y - 16));
            int R, G, B;
            if (fullRange) {
                R = (C + 359 * V + 128) >> 8;
                G = (C - 88 * U - 183 * V + 128) >> 8;
                B = (C + 454 * U + 128) >> 8;
            } else {
                R = (C + 409 * V + 128) >> 8;
                G = (C - 100 * U - 208 * V + 128) >> 8;
                B = (C + 516 * U + 128) >> 8;
            }
            dst[col * 4 + 0] = clamp_u8(B);
            dst[col * 4 + 1] = clamp_u8(G);
            dst[col * 4 + 2] = clamp_u8(R);
            dst[col * 4 + 3] = 255;
        }
    }
}

// --- VTDecompressionSession CFRuntime type ---

#define VT_PENDING_RING 64

typedef struct {
    int64_t seq;
    CMTime pts;
    CMTime dur;
    void *refcon;
    Boolean doNotOutput;
} vt_pending_frame_t;

enum {
    VT_BACKEND_NONE = 0,
    VT_BACKEND_PDVIDEOD = 1,
    VT_BACKEND_VULKAN = 2,
    VT_BACKEND_VAAPI = 3,
};

struct OpaqueVTDecompressionSession {
    CFRuntimeBase base;
    pthread_mutex_t lock;
    int backend;
    int fd;
    uint32_t session_id;
    vt_vk_session_t *vk;
    vt_va_session_t *va;
    CMVideoCodecType codec;
    int32_t width;
    int32_t height;
    int nal_len_size;
    OSType dest_pixel_format;
    VTDecompressionOutputCallbackRecord callback;
    Boolean invalidated;
    int64_t next_seq;
    vt_pending_frame_t pending[VT_PENDING_RING];
    // the daemon's responses are read into this, kept between calls: a fresh allocation of a 1080p
    // frame's size faults in every one of its pages
    uint8_t *rx;
    size_t rx_cap;
};

#define VT_RX_KEEP (8u << 20)           // the most of rx kept between calls: two 1080p frames

static CFTypeID sDecompressionSessionType;

static void vt_session_close_locked(struct OpaqueVTDecompressionSession *s)
{
    if (s->backend == VT_BACKEND_PDVIDEOD && s->fd >= 0) {
        if (s->session_id != 0) {
            pdvd_send_req(s->fd, PDVD_OP_DESTROY_SESSION, s->session_id, NULL, 0, NULL, 0);
            pdvd_resp_hdr_t resp;
            pdvd_read_full(s->fd, &resp, sizeof(resp));
            s->session_id = 0;
        }
        close(s->fd);
        s->fd = -1;
    } else if (s->backend == VT_BACKEND_VULKAN && s->vk != NULL) {
        vt_vk_destroy(s->vk);
        s->vk = NULL;
    } else if (s->backend == VT_BACKEND_VAAPI && s->va != NULL) {
        vt_va_destroy(s->va);
        s->va = NULL;
    }
    s->backend = VT_BACKEND_NONE;
    s->invalidated = true;
    free(s->rx);
    s->rx = NULL;
    s->rx_cap = 0;
}

static void vt_session_finalize(CFTypeRef cf)
{
    struct OpaqueVTDecompressionSession *s = (struct OpaqueVTDecompressionSession *)cf;
    pthread_mutex_lock(&s->lock);
    vt_session_close_locked(s);
    pthread_mutex_unlock(&s->lock);
    pthread_mutex_destroy(&s->lock);
}

static const CFRuntimeClass sDecompressionSessionClass = {
    0,
    "VTDecompressionSession",
    NULL,
    NULL,
    vt_session_finalize,
    NULL,
    NULL,
    NULL,
    NULL
};

static void registerDecompressionSessionClass(void)
{
    sDecompressionSessionType = _CFRuntimeRegisterClass(&sDecompressionSessionClass);
}

CFTypeID VTDecompressionSessionGetTypeID(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, registerDecompressionSessionClass);
    return sDecompressionSessionType;
}

static Boolean is_valid_decompression_session(VTDecompressionSessionRef session)
{
    return session != NULL && CFGetTypeID(session) == VTDecompressionSessionGetTypeID();
}

static uint8_t *build_extradata_annexb(CMVideoFormatDescriptionRef desc, CMVideoCodecType codec,
                                       size_t *lenOut, int *nalLenOut)
{
    *lenOut = 0;
    *nalLenOut = 0;
    size_t count = 0;
    int nalLen = 4;

    if (codec == kCMVideoCodecType_H264) {
        if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(desc, 0, NULL, NULL, &count, &nalLen) != noErr || count == 0)
            return NULL;
    } else if (codec == kCMVideoCodecType_HEVC || codec == 0x68657631u) {
        if (CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(desc, 0, NULL, NULL, &count, &nalLen) != noErr || count == 0)
            return NULL;
    } else {
        return NULL;
    }
    *nalLenOut = (nalLen == 1 || nalLen == 2 || nalLen == 4) ? nalLen : 4;

    size_t total = 0;
    for (size_t i = 0; i < count; i++) {
        const uint8_t *ptr = NULL;
        size_t sz = 0;
        OSStatus st = (codec == kCMVideoCodecType_H264)
            ? CMVideoFormatDescriptionGetH264ParameterSetAtIndex(desc, i, &ptr, &sz, NULL, NULL)
            : CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(desc, i, &ptr, &sz, NULL, NULL);
        if (st == noErr && ptr != NULL && sz > 0)
            total += 4 + sz;
    }
    if (total == 0)
        return NULL;

    uint8_t *buf = malloc(total);
    if (buf == NULL)
        return NULL;
    size_t off = 0;
    for (size_t i = 0; i < count; i++) {
        const uint8_t *ptr = NULL;
        size_t sz = 0;
        OSStatus st = (codec == kCMVideoCodecType_H264)
            ? CMVideoFormatDescriptionGetH264ParameterSetAtIndex(desc, i, &ptr, &sz, NULL, NULL)
            : CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(desc, i, &ptr, &sz, NULL, NULL);
        if (st == noErr && ptr != NULL && sz > 0) {
            buf[off++] = 0x00;
            buf[off++] = 0x00;
            buf[off++] = 0x00;
            buf[off++] = 0x01;
            memcpy(buf + off, ptr, sz);
            off += sz;
        }
    }
    *lenOut = off;
    return buf;
}

// Convert length-prefixed AVCC/HVCC NALUs into Annex-B start codes if valid; otherwise copy raw bytes
static uint8_t *convert_to_annexb(const uint8_t *src, size_t srcLen, int nalLenSize, size_t *outLen)
{
    if (nalLenSize == 1 || nalLenSize == 2 || nalLenSize == 4) {
        size_t pos = 0;
        size_t outTotal = 0;
        Boolean valid = true;
        while (pos < srcLen) {
            if (srcLen - pos < (size_t)nalLenSize) {
                valid = false;
                break;
            }
            uint32_t n = 0;
            for (int i = 0; i < nalLenSize; i++)
                n = (n << 8) | src[pos + i];
            pos += (size_t)nalLenSize;
            if (n == 0 || n > srcLen - pos) {
                valid = false;
                break;
            }
            outTotal += 4 + n;
            pos += n;
        }
        if (valid && pos == srcLen && outTotal > 0) {
            uint8_t *dst = malloc(outTotal);
            if (dst == NULL)
                return NULL;
            size_t rpos = 0, wpos = 0;
            while (rpos < srcLen) {
                uint32_t n = 0;
                for (int i = 0; i < nalLenSize; i++)
                    n = (n << 8) | src[rpos + i];
                rpos += (size_t)nalLenSize;
                dst[wpos++] = 0x00;
                dst[wpos++] = 0x00;
                dst[wpos++] = 0x00;
                dst[wpos++] = 0x01;
                memcpy(dst + wpos, src + rpos, n);
                wpos += n;
                rpos += n;
            }
            *outLen = wpos;
            return dst;
        }
    }
    uint8_t *copy = malloc(srcLen);
    if (copy == NULL)
        return NULL;
    memcpy(copy, src, srcLen);
    *outLen = srcLen;
    return copy;
}

static CVPixelBufferRef make_pixel_buffer_from_planes(uint32_t w, uint32_t h,
                                                      const uint8_t *ySrc, uint32_t yStride,
                                                      const uint8_t *uvSrc, uint32_t uvStride,
                                                      OSType dstFmt)
{
    if (w == 0 || h == 0 || !ySrc || !uvSrc)
        return NULL;
    CVPixelBufferRef pb = NULL;
    OSType outFmt = (dstFmt == kCVPixelFormatType_32BGRA ||
                     dstFmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange ||
                     dstFmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)
        ? dstFmt : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    if (CVPixelBufferCreate(NULL, w, h, outFmt, NULL, &pb) != kCVReturnSuccess || pb == NULL)
        return NULL;
    if (CVPixelBufferLockBaseAddress(pb, 0) != kCVReturnSuccess) {
        CVPixelBufferRelease(pb);
        return NULL;
    }
    if (outFmt == kCVPixelFormatType_32BGRA) {
        uint8_t *dst = CVPixelBufferGetBaseAddress(pb);
        size_t dstStride = CVPixelBufferGetBytesPerRow(pb);
        nv12_to_bgra(ySrc, yStride, uvSrc, uvStride, dst, dstStride, w, h, false);
    } else {
        uint8_t *yDst = CVPixelBufferGetBaseAddressOfPlane(pb, 0);
        size_t yDstStride = CVPixelBufferGetBytesPerRowOfPlane(pb, 0);
        uint8_t *uvDst = CVPixelBufferGetBaseAddressOfPlane(pb, 1);
        size_t uvDstStride = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
        for (size_t r = 0; r < h; r++)
            memcpy(yDst + r * yDstStride, ySrc + r * yStride, w);
        for (size_t r = 0; r < h / 2; r++)
            memcpy(uvDst + r * uvDstStride, uvSrc + r * uvStride, w);
    }
    CVPixelBufferUnlockBaseAddress(pb, 0);
    return pb;
}

typedef struct {
    struct OpaqueVTDecompressionSession *s;
    VTDecompressionOutputHandler handler;
    void *refcon;
    CMTime pts;
    CMTime dur;
    Boolean doNotOutput;
} vt_direct_cb_ctx_t;

static void vt_direct_frame_cb(void *ctx, int64_t pts_seq, uint32_t w, uint32_t h,
                               const uint8_t *y, uint32_t ys, const uint8_t *uv, uint32_t uvs)
{
    (void)pts_seq;
    vt_direct_cb_ctx_t *c = (vt_direct_cb_ctx_t *)ctx;
    if (c->doNotOutput)
        return;
    CVPixelBufferRef pb = make_pixel_buffer_from_planes(w, h, y, ys, uv, uvs, c->s->dest_pixel_format);
    OSStatus cbStatus = pb ? noErr : kVTAllocationFailedErr;
    if (c->handler != NULL) {
        c->handler(cbStatus, 0, pb, c->pts, c->dur);
    } else if (c->s->callback.decompressionOutputCallback != NULL) {
        c->s->callback.decompressionOutputCallback(c->s->callback.decompressionOutputRefCon, c->refcon,
                                                   cbStatus, 0, pb, c->pts, c->dur);
    }
    if (pb != NULL)
        CVPixelBufferRelease(pb);
}

static CVPixelBufferRef make_pixel_buffer_from_nv12(const pdvd_frame_hdr_t *fh, const uint8_t *nv12, OSType dstFmt)
{
    size_t w = fh->width;
    size_t h = fh->height;
    size_t ySize = (size_t)fh->y_stride * h;
    // odd sizes: the last chroma row and column cover a single luma row and column. pdirisdec sends
    // them, a daemon that sends h / 2 rows of w bytes still gets its frame shown
    size_t uvRows = (h + 1) / 2, uvBytes = (w + 1) & ~(size_t)1;
    if (fh->data_len < ySize + (size_t)fh->uv_stride * uvRows)
        uvRows = h / 2;
    if (fh->uv_stride < uvBytes)
        uvBytes = w;
    size_t uvSize = (size_t)fh->uv_stride * uvRows;
    if (w == 0 || h == 0 || fh->y_stride < w || fh->uv_stride < w || fh->data_len < ySize + uvSize)
        return NULL;

    const uint8_t *ySrc = nv12;
    const uint8_t *uvSrc = nv12 + ySize;

    CVPixelBufferRef pb = NULL;
    OSType outFmt = (dstFmt == kCVPixelFormatType_32BGRA ||
                     dstFmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange ||
                     dstFmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)
        ? dstFmt : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;

    if (CVPixelBufferCreate(NULL, w, h, outFmt, NULL, &pb) != kCVReturnSuccess || pb == NULL)
        return NULL;

    if (CVPixelBufferLockBaseAddress(pb, 0) != kCVReturnSuccess) {
        CVPixelBufferRelease(pb);
        return NULL;
    }

    if (outFmt == kCVPixelFormatType_32BGRA) {
        uint8_t *dst = CVPixelBufferGetBaseAddress(pb);
        size_t dstStride = CVPixelBufferGetBytesPerRow(pb);
        // only as far as the chroma that came: the last odd row and column need their own
        size_t cw = uvBytes >= ((w + 1) & ~(size_t)1) ? w : w & ~(size_t)1;
        size_t ch = uvRows * 2 >= h ? h : uvRows * 2;
        nv12_to_bgra(ySrc, fh->y_stride, uvSrc, fh->uv_stride, dst, dstStride, cw, ch, false);
    } else {
        uint8_t *yDst = CVPixelBufferGetBaseAddressOfPlane(pb, 0);
        size_t yDstStride = CVPixelBufferGetBytesPerRowOfPlane(pb, 0);
        uint8_t *uvDst = CVPixelBufferGetBaseAddressOfPlane(pb, 1);
        size_t uvDstStride = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
        for (size_t r = 0; r < h; r++)
            memcpy(yDst + r * yDstStride, ySrc + r * fh->y_stride, w);
        for (size_t r = 0; r < uvRows; r++)
            memcpy(uvDst + r * uvDstStride, uvSrc + r * fh->uv_stride, uvBytes);
    }

    CVPixelBufferUnlockBaseAddress(pb, 0);
    return pb;
}

static OSStatus read_and_deliver_frames(struct OpaqueVTDecompressionSession *s,
                                        VTDecompressionOutputHandler handler)
{
    pdvd_resp_hdr_t resp;
    if (pdvd_read_full(s->fd, &resp, sizeof(resp)) < 0 || resp.magic != PDVD_MAGIC)
        return kVTVideoDecoderMalfunctionErr;
    if (resp.payload_len > PDVD_MAX_PAYLOAD)
        return kVTVideoDecoderMalfunctionErr;

    uint8_t *payload = NULL;
    if (resp.payload_len > 0) {
        if (resp.payload_len > s->rx_cap) {
            uint8_t *grown = realloc(s->rx, resp.payload_len);
            if (grown == NULL)
                return kVTAllocationFailedErr;
            s->rx = grown;
            s->rx_cap = resp.payload_len;
        }
        payload = s->rx;
        if (pdvd_read_full(s->fd, payload, resp.payload_len) < 0)
            return kVTVideoDecoderMalfunctionErr;
    }

    OSStatus ret = (resp.status == 0) ? noErr : kVTVideoDecoderMalfunctionErr;
    uint32_t numFrames = resp.aux;
    size_t off = 0;

    for (uint32_t i = 0; i < numFrames; i++) {
        if (resp.payload_len - off < sizeof(pdvd_frame_hdr_t))
            break;
        pdvd_frame_hdr_t fh;
        memcpy(&fh, payload + off, sizeof(fh));
        off += sizeof(fh);
        if (fh.data_len > resp.payload_len - off)
            break;
        const uint8_t *frameBytes = payload + off;
        off += fh.data_len;

        vt_pending_frame_t *meta = &s->pending[(uint64_t)fh.pts % VT_PENDING_RING];
        CMTime pts = (meta->seq == fh.pts) ? meta->pts : kCMTimeInvalid;
        CMTime dur = (meta->seq == fh.pts) ? meta->dur : kCMTimeInvalid;
        void *refcon = (meta->seq == fh.pts) ? meta->refcon : NULL;
        Boolean skip = (meta->seq == fh.pts) ? meta->doNotOutput : false;

        if (skip)
            continue;

        CVPixelBufferRef pb = make_pixel_buffer_from_nv12(&fh, frameBytes, s->dest_pixel_format);
        OSStatus cbStatus = pb ? noErr : kVTAllocationFailedErr;
        if (handler != NULL) {
            handler(cbStatus, 0, pb, pts, dur);
        } else if (s->callback.decompressionOutputCallback != NULL) {
            s->callback.decompressionOutputCallback(s->callback.decompressionOutputRefCon, refcon,
                                                    cbStatus, 0, pb, pts, dur);
        }
        if (pb != NULL)
            CVPixelBufferRelease(pb);
    }

    // a flush can bring a whole reorder window of frames at once: that much is not kept
    if (s->rx_cap > VT_RX_KEEP) {
        free(s->rx);
        s->rx = NULL;
        s->rx_cap = 0;
    }
    return ret;
}

// --- Public VideoToolbox API ---

Boolean VTIsHardwareDecodeSupported(CMVideoCodecType codecType)
{
    uint32_t bit = codec_to_mask_bit(codecType);
    if (bit == 0)
        return false;
    pdvd_caps_t caps;
    if (pdvd_query_caps(&caps) && (caps.codec_mask & bit) != 0)
        return true;
    if ((vt_vk_supported_codecs() & bit) != 0)
        return true;
    if ((vt_va_supported_codecs() & bit) != 0)
        return true;
    return false;
}

void VTRegisterProfessionalVideoWorkflowVideoDecoders(void)
{
}

void VTRegisterSupplementalVideoDecoderIfAvailable(CMVideoCodecType codecType)
{
    (void)codecType;
}

OSStatus VTDecompressionSessionCreate(CFAllocatorRef allocator, CMVideoFormatDescriptionRef videoFormatDescription,
                                      CFDictionaryRef videoDecoderSpecification, CFDictionaryRef destinationImageBufferAttributes,
                                      const void *outputCallback, VTDecompressionSessionRef *decompressionSessionOut)
{
    (void)videoDecoderSpecification;
    if (decompressionSessionOut == NULL || videoFormatDescription == NULL)
        return kVTParameterErr;
    *decompressionSessionOut = NULL;

    CMVideoCodecType codec = CMFormatDescriptionGetMediaSubType(videoFormatDescription);
    if (codec_to_mask_bit(codec) == 0)
        return kVTCouldNotFindVideoDecoderErr;

    CMVideoDimensions dims = CMVideoFormatDescriptionGetDimensions(videoFormatDescription);

    size_t extraLen = 0;
    int nalLen = 0;
    uint8_t *extra = build_extradata_annexb(videoFormatDescription, codec, &extraLen, &nalLen);

    int backend = VT_BACKEND_NONE;
    int fd = pdvd_connect();
    uint32_t sid = 0;
    vt_vk_session_t *vk = NULL;
    vt_va_session_t *va = NULL;

    if (fd >= 0) {
        pdvd_create_req_t cr;
        cr.fourcc = (uint32_t)codec;
        cr.width = dims.width > 0 ? (uint32_t)dims.width : 0;
        cr.height = dims.height > 0 ? (uint32_t)dims.height : 0;
        cr.extradata_len = (uint32_t)extraLen;
        pdvd_resp_hdr_t resp;
        if (pdvd_send_req(fd, PDVD_OP_CREATE_SESSION, 0, &cr, sizeof(cr), extra, extraLen) == 0 &&
            pdvd_read_full(fd, &resp, sizeof(resp)) == 0 &&
            resp.magic == PDVD_MAGIC && resp.status == 0 && resp.aux != 0) {
            backend = VT_BACKEND_PDVIDEOD;
            sid = resp.aux;
        } else {
            close(fd);
            fd = -1;
        }
    }
    if (backend == VT_BACKEND_NONE) {
        vk = vt_vk_create((uint32_t)codec, dims.width > 0 ? (uint32_t)dims.width : 0,
                          dims.height > 0 ? (uint32_t)dims.height : 0, extra, extraLen);
        if (vk != NULL)
            backend = VT_BACKEND_VULKAN;
    }
    if (backend == VT_BACKEND_NONE) {
        va = vt_va_create((uint32_t)codec, dims.width > 0 ? (uint32_t)dims.width : 0,
                          dims.height > 0 ? (uint32_t)dims.height : 0, extra, extraLen);
        if (va != NULL)
            backend = VT_BACKEND_VAAPI;
    }
    free(extra);
    if (backend == VT_BACKEND_NONE)
        return kVTCouldNotFindVideoDecoderErr;

    size_t extraSize = sizeof(struct OpaqueVTDecompressionSession) - sizeof(CFRuntimeBase);
    struct OpaqueVTDecompressionSession *s = (struct OpaqueVTDecompressionSession *)
        _CFRuntimeCreateInstance(allocator, VTDecompressionSessionGetTypeID(), (CFIndex)extraSize, NULL);
    if (s == NULL) {
        if (backend == VT_BACKEND_PDVIDEOD) {
            pdvd_send_req(fd, PDVD_OP_DESTROY_SESSION, sid, NULL, 0, NULL, 0);
            close(fd);
        } else if (backend == VT_BACKEND_VULKAN) {
            vt_vk_destroy(vk);
        } else if (backend == VT_BACKEND_VAAPI) {
            vt_va_destroy(va);
        }
        return kVTAllocationFailedErr;
    }

    memset((uint8_t *)s + sizeof(CFRuntimeBase), 0, extraSize);
    pthread_mutex_init(&s->lock, NULL);
    s->backend = backend;
    s->fd = fd;
    s->session_id = sid;
    s->vk = vk;
    s->va = va;
    s->codec = codec;
    s->width = dims.width;
    s->height = dims.height;
    s->nal_len_size = nalLen;
    s->dest_pixel_format = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    s->next_seq = 1;

    if (destinationImageBufferAttributes != NULL &&
        CFGetTypeID(destinationImageBufferAttributes) == CFDictionaryGetTypeID()) {
        CFNumberRef fmtNum = CFDictionaryGetValue(destinationImageBufferAttributes, kCVPixelBufferPixelFormatTypeKey);
        if (fmtNum != NULL && CFGetTypeID(fmtNum) == CFNumberGetTypeID()) {
            int32_t fmtVal = 0;
            if (CFNumberGetValue(fmtNum, kCFNumberSInt32Type, &fmtVal) && fmtVal != 0)
                s->dest_pixel_format = (OSType)fmtVal;
        }
    }

    if (outputCallback != NULL)
        memcpy(&s->callback, outputCallback, sizeof(s->callback));

    *decompressionSessionOut = s;
    return noErr;
}

static OSStatus decode_frame_common(VTDecompressionSessionRef session, CMSampleBufferRef sampleBuffer,
                                    VTDecodeFrameFlags decodeFlags, void *sourceFrameRefCon,
                                    VTDecodeInfoFlags *infoFlagsOut, VTDecompressionOutputHandler handler)
{
    if (infoFlagsOut != NULL)
        *infoFlagsOut = 0;
    if (!is_valid_decompression_session(session))
        return kVTInvalidSessionErr;
    if (sampleBuffer == NULL)
        return kVTParameterErr;

    CMBlockBufferRef bb = CMSampleBufferGetDataBuffer(sampleBuffer);
    if (bb == NULL)
        return kVTParameterErr;
    size_t rawLen = CMBlockBufferGetDataLength(bb);
    if (rawLen == 0 || rawLen > PDVD_MAX_PAYLOAD)
        return kVTVideoDecoderBadDataErr;

    uint8_t *raw = malloc(rawLen);
    if (raw == NULL)
        return kVTAllocationFailedErr;
    if (CMBlockBufferCopyDataBytes(bb, 0, rawLen, raw) != kCMBlockBufferNoErr) {
        free(raw);
        return kVTVideoDecoderBadDataErr;
    }

    pthread_mutex_lock(&session->lock);
    if (session->invalidated || session->backend == VT_BACKEND_NONE) {
        pthread_mutex_unlock(&session->lock);
        free(raw);
        return kVTInvalidSessionErr;
    }

    size_t pktLen = 0;
    uint8_t *pkt = convert_to_annexb(raw, rawLen, session->nal_len_size, &pktLen);
    free(raw);
    if (pkt == NULL) {
        pthread_mutex_unlock(&session->lock);
        return kVTAllocationFailedErr;
    }

    int64_t seq = session->next_seq++;
    CMTime pts = CMSampleBufferGetPresentationTimeStamp(sampleBuffer);
    CMTime dur = CMSampleBufferGetDuration(sampleBuffer);
    Boolean doNotOutput = (decodeFlags & kVTDecodeFrame_DoNotOutputFrame) != 0;

    OSStatus st;
    if (session->backend == VT_BACKEND_PDVIDEOD) {
        vt_pending_frame_t *slot = &session->pending[(uint64_t)seq % VT_PENDING_RING];
        slot->seq = seq;
        slot->pts = pts;
        slot->dur = dur;
        slot->refcon = sourceFrameRefCon;
        slot->doNotOutput = doNotOutput;

        pdvd_decode_req_t dr;
        dr.pts = seq;
        dr.flags = 0;
        dr.data_len = (uint32_t)pktLen;

        if (pdvd_send_req(session->fd, PDVD_OP_DECODE, session->session_id, &dr, sizeof(dr), pkt, pktLen) < 0)
            st = kVTVideoDecoderMalfunctionErr;
        else
            st = read_and_deliver_frames(session, handler);
    } else {
        vt_direct_cb_ctx_t dctx = { session, handler, sourceFrameRefCon, pts, dur, doNotOutput };
        int rc = (session->backend == VT_BACKEND_VULKAN)
            ? vt_vk_decode(session->vk, pkt, pktLen, seq, vt_direct_frame_cb, &dctx)
            : vt_va_decode(session->va, pkt, pktLen, seq, vt_direct_frame_cb, &dctx);
        st = (rc == 0) ? noErr : kVTVideoDecoderMalfunctionErr;
    }
    free(pkt);
    pthread_mutex_unlock(&session->lock);
    return st;
}

OSStatus VTDecompressionSessionDecodeFrame(VTDecompressionSessionRef session, CMSampleBufferRef sampleBuffer,
                                           VTDecodeFrameFlags decodeFlags, void *sourceFrameRefCon, VTDecodeInfoFlags *infoFlagsOut)
{
    return decode_frame_common(session, sampleBuffer, decodeFlags, sourceFrameRefCon, infoFlagsOut, NULL);
}

OSStatus VTDecompressionSessionDecodeFrameWithOutputHandler(VTDecompressionSessionRef session, CMSampleBufferRef sampleBuffer,
                                                            VTDecodeFrameFlags decodeFlags, VTDecodeInfoFlags *infoFlagsOut,
                                                            VTDecompressionOutputHandler outputHandler)
{
    return decode_frame_common(session, sampleBuffer, decodeFlags, NULL, infoFlagsOut, outputHandler);
}

OSStatus VTDecompressionSessionFinishDelayedFrames(VTDecompressionSessionRef session)
{
    if (session == NULL)
        return kVTParameterErr;
    if (!is_valid_decompression_session(session))
        return kVTInvalidSessionErr;

    pthread_mutex_lock(&session->lock);
    if (session->invalidated || session->backend == VT_BACKEND_NONE) {
        pthread_mutex_unlock(&session->lock);
        return kVTInvalidSessionErr;
    }
    OSStatus st = noErr;
    if (session->backend == VT_BACKEND_PDVIDEOD) {
        if (pdvd_send_req(session->fd, PDVD_OP_FLUSH, session->session_id, NULL, 0, NULL, 0) < 0)
            st = kVTVideoDecoderMalfunctionErr;
        else
            st = read_and_deliver_frames(session, NULL);
    }
    pthread_mutex_unlock(&session->lock);
    return st;
}

OSStatus VTDecompressionSessionWaitForAsynchronousFrames(VTDecompressionSessionRef session)
{
    return VTDecompressionSessionFinishDelayedFrames(session);
}

void VTDecompressionSessionInvalidate(VTDecompressionSessionRef session)
{
    if (!is_valid_decompression_session(session))
        return;
    pthread_mutex_lock(&session->lock);
    vt_session_close_locked(session);
    pthread_mutex_unlock(&session->lock);
}

Boolean VTDecompressionSessionCanAcceptFormatDescription(VTDecompressionSessionRef session, CMFormatDescriptionRef newFormatDesc)
{
    if (!is_valid_decompression_session(session) || newFormatDesc == NULL)
        return false;
    CMVideoCodecType codec = CMFormatDescriptionGetMediaSubType(newFormatDesc);
    CMVideoDimensions dims = CMVideoFormatDescriptionGetDimensions(newFormatDesc);
    pthread_mutex_lock(&session->lock);
    Boolean ok = !session->invalidated && session->codec == codec &&
                 (dims.width == 0 || session->width == 0 || dims.width == session->width) &&
                 (dims.height == 0 || session->height == 0 || dims.height == session->height);
    pthread_mutex_unlock(&session->lock);
    return ok;
}

OSStatus VTCompressionSessionCreate(CFAllocatorRef allocator, int32_t width, int32_t height, CMVideoCodecType codecType,
                                    CFDictionaryRef encoderSpecification, CFDictionaryRef sourceImageBufferAttributes,
                                    CFAllocatorRef compressedDataAllocator, const void *outputCallback, void *outputCallbackRefCon,
                                    VTCompressionSessionRef *compressionSessionOut)
{
    (void)allocator;
    (void)codecType;
    (void)encoderSpecification;
    (void)sourceImageBufferAttributes;
    (void)compressedDataAllocator;
    (void)outputCallback;
    (void)outputCallbackRefCon;
    if (compressionSessionOut == NULL || width <= 0 || height <= 0)
        return kVTParameterErr;
    *compressionSessionOut = NULL;
    return kVTCouldNotFindVideoEncoderErr;
}

OSStatus VTCompressionSessionEncodeFrame(VTCompressionSessionRef session, CVImageBufferRef imageBuffer, CMTime presentationTimeStamp,
                                         CMTime duration, CFDictionaryRef frameProperties, void *sourceFrameRefcon,
                                         VTEncodeInfoFlags *infoFlagsOut)
{
    (void)session;
    (void)imageBuffer;
    (void)presentationTimeStamp;
    (void)duration;
    (void)frameProperties;
    (void)sourceFrameRefcon;
    if (infoFlagsOut)
        *infoFlagsOut = 0;
    return kVTInvalidSessionErr;
}

typedef void (^VTCompressionOutputHandler)(OSStatus status, VTEncodeInfoFlags infoFlags, CMSampleBufferRef sampleBuffer);

OSStatus VTCompressionSessionEncodeFrameWithOutputHandler(VTCompressionSessionRef session, CVImageBufferRef imageBuffer,
                                                          CMTime presentationTimeStamp, CMTime duration,
                                                          CFDictionaryRef frameProperties, VTEncodeInfoFlags *infoFlagsOut,
                                                          VTCompressionOutputHandler outputHandler)
{
    (void)outputHandler;
    return VTCompressionSessionEncodeFrame(session, imageBuffer, presentationTimeStamp, duration, frameProperties,
                                           NULL, infoFlagsOut);
}

OSStatus VTCompressionSessionCompleteFrames(VTCompressionSessionRef session, CMTime completeUntilPresentationTimeStamp)
{
    (void)completeUntilPresentationTimeStamp;
    return session ? kVTInvalidSessionErr : kVTParameterErr;
}

void VTCompressionSessionInvalidate(VTCompressionSessionRef session)
{
    (void)session;
}

OSStatus VTSessionSetProperty(VTSessionRef session, CFStringRef propertyKey, CFTypeRef propertyValue)
{
    (void)propertyValue;
    if (session == NULL || propertyKey == NULL)
        return kVTParameterErr;
    if (is_valid_decompression_session((VTDecompressionSessionRef)session))
        return kVTPropertyNotSupportedErr;
    return kVTInvalidSessionErr;
}

OSStatus VTSessionCopyProperty(VTSessionRef session, CFStringRef propertyKey, CFAllocatorRef allocator, void *propertyValueOut)
{
    (void)allocator;
    if (propertyValueOut)
        *(CFTypeRef *)propertyValueOut = NULL;
    if (session == NULL || propertyKey == NULL || propertyValueOut == NULL)
        return kVTParameterErr;
    if (!is_valid_decompression_session((VTDecompressionSessionRef)session))
        return kVTInvalidSessionErr;
    if (CFEqual(propertyKey, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder)) {
        *(CFTypeRef *)propertyValueOut = CFRetain(kCFBooleanTrue);
        return noErr;
    }
    return kVTPropertyNotSupportedErr;
}

OSStatus VTSessionCopySupportedPropertyDictionary(VTSessionRef session, CFDictionaryRef *supportedPropertyDictionaryOut)
{
    if (supportedPropertyDictionaryOut)
        *supportedPropertyDictionaryOut = NULL;
    if (session == NULL || supportedPropertyDictionaryOut == NULL)
        return kVTParameterErr;
    if (!is_valid_decompression_session((VTDecompressionSessionRef)session))
        return kVTInvalidSessionErr;
    *supportedPropertyDictionaryOut = CFDictionaryCreate(NULL, NULL, NULL, 0,
                                                         &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    return *supportedPropertyDictionaryOut ? noErr : kVTAllocationFailedErr;
}

KEY(kVTCompressionPropertyKey_CalculateMeanSquaredError)
KEY(kVTCompressionPropertyKey_ContentLightLevelInfo)
KEY(kVTCompressionPropertyKey_EncoderID)
KEY(kVTCompressionPropertyKey_HDRMetadataInsertionMode)
KEY(kVTCompressionPropertyKey_MasteringDisplayColorVolume)
KEY(kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration)
KEY(kVTCompressionPropertyKey_OutputBitDepth)
KEY(kVTCompressionPropertyKey_PixelTransferProperties)
KEY(kVTCompressionPropertyKey_ReferenceBufferCount)
KEY(kVTEncodeFrameOptionKey_BaseFrameQP)
KEY(kVTHDRMetadataInsertionMode_Auto)
KEY(kVTPixelTransferPropertyKey_ScalingMode)
KEY(kVTProfileLevel_HEVC_Main_AutoLevel)
KEY(kVTProfileLevel_HEVC_Main10_AutoLevel)
KEY(kVTProfileLevel_HEVC_Main42210_AutoLevel)
KEY(kVTSampleAttachmentKey_QualityMetrics)
KEY(kVTSampleAttachmentQualityMetricsKey_LumaMeanSquaredError)
KEY(kVTSampleAttachmentQualityMetricsKey_ChromaBlueMeanSquaredError)
KEY(kVTSampleAttachmentQualityMetricsKey_ChromaRedMeanSquaredError)
KEY(kVTScalingMode_CropSourceToCleanAperture)

typedef struct OpaqueVTPixelTransferSession *VTPixelTransferSessionRef;

OSStatus VTPixelTransferSessionCreate(CFAllocatorRef allocator, VTPixelTransferSessionRef *sessionOut)
{
    (void)allocator;
    if (sessionOut == NULL)
        return kVTParameterErr;
    *sessionOut = NULL;
    return kVTPropertyNotSupportedErr;
}

OSStatus VTPixelTransferSessionTransferImage(VTPixelTransferSessionRef session, CVPixelBufferRef source, CVPixelBufferRef destination)
{
    (void)session;
    (void)source;
    (void)destination;
    return kVTInvalidSessionErr;
}

void VTPixelTransferSessionInvalidate(VTPixelTransferSessionRef session)
{
    (void)session;
}

OSStatus VTCopyVideoEncoderList(CFDictionaryRef options, CFArrayRef *listOfVideoEncodersOut)
{
    (void)options;
    if (listOfVideoEncodersOut == NULL)
        return kVTParameterErr;
    *listOfVideoEncodersOut = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return 0;
}

// there are no encoders, professional ones included
void VTRegisterProfessionalVideoWorkflowVideoEncoders(void)
{
}

OSStatus VTCopySupportedPropertyDictionaryForEncoder(int32_t width, int32_t height, CMVideoCodecType codecType,
                                                     CFDictionaryRef encoderSpecification, CFStringRef *encoderIDOut,
                                                     CFDictionaryRef *supportedPropertiesOut)
{
    (void)width;
    (void)height;
    (void)codecType;
    (void)encoderSpecification;
    if (encoderIDOut)
        *encoderIDOut = NULL;
    if (supportedPropertiesOut)
        *supportedPropertiesOut = NULL;
    return kVTCouldNotFindVideoEncoderErr;
}

OSStatus VTCompressionSessionPrepareToEncodeFrames(VTCompressionSessionRef session)
{
    return session ? kVTInvalidSessionErr : kVTParameterErr;
}

CFTypeRef VTCompressionSessionGetPixelBufferPool(VTCompressionSessionRef session)
{
    (void)session;
    return NULL;
}

OSStatus VTCreateCGImageFromCVPixelBuffer(CVPixelBufferRef buffer, CFDictionaryRef options, CGImageRef *imageOut)
{
    if (!imageOut)
        return kVTParameterErr;
    *imageOut = NULL;
    if (!buffer || options || CFGetTypeID(buffer) != CVPixelBufferGetTypeID())
        return kVTParameterErr;

    OSType format = CVPixelBufferGetPixelFormatType(buffer);
    size_t width = CVPixelBufferGetWidth(buffer), height = CVPixelBufferGetHeight(buffer);
    if (!width || !height)
        return kVTParameterErr;

    CGBitmapInfo bitmap;
    size_t stride;
    CFDataRef data = NULL;

    if (format == kCVPixelFormatType_32BGRA || format == kCVPixelFormatType_32ARGB) {
        bitmap = (format == kCVPixelFormatType_32BGRA ? kCGBitmapByteOrder32Little : kCGBitmapByteOrder32Big)
                 | kCGImageAlphaPremultipliedFirst;
        stride = CVPixelBufferGetBytesPerRow(buffer);
        if (width > stride / 4 || height > (size_t)LONG_MAX / stride)
            return kVTParameterErr;
        CVReturn result = CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
        if (result != kCVReturnSuccess)
            return result;
        const UInt8 *base = CVPixelBufferGetBaseAddress(buffer);
        data = base ? CFDataCreate(NULL, base, (CFIndex)(stride * height)) : NULL;
        CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    } else if (format == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
               format == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) {
        bitmap = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
        stride = width * 4;
        if (height > (size_t)LONG_MAX / stride)
            return kVTParameterErr;
        CVReturn result = CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
        if (result != kCVReturnSuccess)
            return result;
        const uint8_t *yBase = CVPixelBufferGetBaseAddressOfPlane(buffer, 0);
        size_t yStride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
        const uint8_t *uvBase = CVPixelBufferGetBaseAddressOfPlane(buffer, 1);
        size_t uvStride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 1);
        uint8_t *bgra = (yBase && uvBase) ? malloc(stride * height) : NULL;
        if (bgra != NULL) {
            nv12_to_bgra(yBase, yStride, uvBase, uvStride, bgra, stride, width, height,
                         format == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange);
            data = CFDataCreate(NULL, bgra, (CFIndex)(stride * height));
            free(bgra);
        }
        CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    } else {
        return kVTPixelTransferNotSupportedErr;
    }

    if (!data)
        return kVTAllocationFailedErr;

    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    if (provider && space)
        *imageOut = CGImageCreate(width, height, 8, 32, stride, space, bitmap, provider, NULL, false, kCGRenderingIntentDefault);
    if (provider)
        CGDataProviderRelease(provider);
    if (space)
        CGColorSpaceRelease(space);
    return *imageOut ? noErr : kVTAllocationFailedErr;
}
