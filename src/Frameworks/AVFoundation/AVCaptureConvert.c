// AVCaptureConvert.c - camera frames into the pixel formats a video data output asks for, BT.601 video range like the cameras send
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "AVCaptureConvert.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <stdlib.h>
#include <string.h>

extern size_t UVCJPEGAddHuffmanTables(const uint8_t *in, size_t n, uint8_t *out, size_t capacity);

static inline uint8_t clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }

// BT.601 video range, in 16.16 fixed point
static inline void yuvToRGB(int y, int u, int v, uint8_t *b, uint8_t *g, uint8_t *r)
{
    int c = (y - 16) * 76309, d = u - 128, e = v - 128;
    *r = clamp8((c + 104597 * e + 32768) >> 16);
    *g = clamp8((c - 25675 * d - 53279 * e + 32768) >> 16);
    *b = clamp8((c + 132201 * d + 32768) >> 16);
}

static inline void rgbToYUV(int r, int g, int b, int *y, int *u, int *v)
{
    *y = ((16829 * r + 33039 * g + 6416 * b + 32768) >> 16) + 16;
    *u = ((-9714 * r - 19070 * g + 28784 * b + 32768) >> 16) + 128;
    *v = ((28784 * r - 24103 * g - 4681 * b + 32768) >> 16) + 128;
}

// any packed 4:2:2 or the 4:2:0 camera format to BGRA rows
static void yuvToBGRA(const uint8_t *src, uint32_t pixel, uint32_t w, uint32_t h, uint8_t *dst, size_t stride, int argb)
{
    for (uint32_t row = 0; row < h; row++) {
        uint8_t *o = dst + row * stride;
        for (uint32_t x = 0; x < w; x++) {
            int y, u, v;
            if (pixel == 'yuvs') {
                const uint8_t *p = src + (size_t)row * w * 2 + (x & ~1u) * 2;
                y = p[(x & 1) * 2];
                u = p[1];
                v = p[3];
            } else if (pixel == '2vuy') {
                const uint8_t *p = src + (size_t)row * w * 2 + (x & ~1u) * 2;
                y = p[1 + (x & 1) * 2];
                u = p[0];
                v = p[2];
            } else {
                const uint8_t *c = src + (size_t)w * h + (size_t)(row / 2) * w + (x & ~1u);
                y = src[(size_t)row * w + x];
                u = c[0];
                v = c[1];
            }
            uint8_t b, g, r;
            yuvToRGB(y, u, v, &b, &g, &r);
            if (argb) {
                o[0] = 255; o[1] = r; o[2] = g; o[3] = b;
            } else {
                o[0] = b; o[1] = g; o[2] = r; o[3] = 255;
            }
            o += 4;
        }
    }
}

// BGRA rows to the YUV layouts
static void bgraToYUV(const uint8_t *src, size_t srcStride, uint32_t w, uint32_t h, CVPixelBufferRef out, OSType format)
{
    if (format == '2vuy' || format == 'yuvs') {
        uint8_t *base = CVPixelBufferGetBaseAddress(out);
        size_t stride = CVPixelBufferGetBytesPerRow(out);
        for (uint32_t row = 0; row < h; row++) {
            const uint8_t *s = src + row * srcStride;
            uint8_t *o = base + row * stride;
            for (uint32_t x = 0; x + 1 < w + 1; x += 2) {
                int y0, u0, v0, y1, u1, v1;
                rgbToYUV(s[2], s[1], s[0], &y0, &u0, &v0);
                if (x + 1 < w)
                    rgbToYUV(s[6], s[5], s[4], &y1, &u1, &v1);
                else
                    y1 = y0, u1 = u0, v1 = v0;
                uint8_t u = (uint8_t)((u0 + u1) / 2), v = (uint8_t)((v0 + v1) / 2);
                if (format == '2vuy') {
                    o[0] = u; o[1] = (uint8_t)y0; o[2] = v; o[3] = (uint8_t)y1;
                } else {
                    o[0] = (uint8_t)y0; o[1] = u; o[2] = (uint8_t)y1; o[3] = v;
                }
                s += 8;
                o += 4;
            }
        }
        return;
    }
    uint8_t *yp = CVPixelBufferGetBaseAddressOfPlane(out, 0), *cp = CVPixelBufferGetBaseAddressOfPlane(out, 1);
    size_t ys = CVPixelBufferGetBytesPerRowOfPlane(out, 0), cs = CVPixelBufferGetBytesPerRowOfPlane(out, 1);
    int full = format == '420f';
    for (uint32_t row = 0; row < h; row++) {
        const uint8_t *s = src + row * srcStride;
        for (uint32_t x = 0; x < w; x++) {
            int y, u, v;
            rgbToYUV(s[x * 4 + 2], s[x * 4 + 1], s[x * 4], &y, &u, &v);
            yp[row * ys + x] = full ? clamp8((y - 16) * 255 / 219) : (uint8_t)y;
            if (!(row & 1) && !(x & 1)) {
                cp[(row / 2) * cs + x] = full ? clamp8((u - 128) * 255 / 224 + 128) : (uint8_t)u;
                cp[(row / 2) * cs + x + 1] = full ? clamp8((v - 128) * 255 / 224 + 128) : (uint8_t)v;
            }
        }
    }
}

// a JPEG to BGRA through the image decoder, after giving it the tables a camera leaves out
static uint8_t *decodeJPEG(const void *data, size_t length, uint32_t w, uint32_t h)
{
    size_t cap = length + 512;
    uint8_t *fixed = malloc(cap);
    size_t n = fixed ? UVCJPEGAddHuffmanTables(data, length, fixed, cap) : 0;
    uint8_t *pixels = NULL;

    if (!n) {
        free(fixed);
        return NULL;
    }
    CFDataRef d = CFDataCreateWithBytesNoCopy(NULL, fixed, n, kCFAllocatorMalloc);
    CGImageSourceRef src = CGImageSourceCreateWithData(d, NULL);
    CGImageRef image = src ? CGImageSourceCreateImageAtIndex(src, 0, NULL) : NULL;
    if (image && CGImageGetWidth(image) == w && CGImageGetHeight(image) == h) {
        pixels = calloc((size_t)w * h, 4);
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = pixels ? CGBitmapContextCreate(pixels, w, h, 8, (size_t)w * 4, space,
                                                         kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst) : NULL;
        if (ctx) {
            CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), image);
            CGContextRelease(ctx);
        } else {
            free(pixels);
            pixels = NULL;
        }
        CGColorSpaceRelease(space);
    }
    if (image)
        CGImageRelease(image);
    if (src)
        CFRelease(src);
    CFRelease(d);
    return pixels;
}

CVPixelBufferRef AVCaptureCreatePixelBuffer(const void *data, size_t length, uint32_t pixel, uint32_t width, uint32_t height,
                                            OSType outFormat)
{
    CVPixelBufferRef out = NULL;
    size_t need = pixel == '420v' ? (size_t)width * height * 3 / 2 : (size_t)width * height * 2;
    uint8_t *bgra = NULL;

    if (pixel != 'dmb1' && length < need)
        return NULL;
    if (pixel == 'dmb1' && !(bgra = decodeJPEG(data, length, width, height)))
        return NULL;
    if (CVPixelBufferCreate(NULL, width, height, outFormat, NULL, &out) != kCVReturnSuccess) {
        free(bgra);
        return NULL;
    }
    CVPixelBufferLockBaseAddress(out, 0);
    uint8_t *base = CVPixelBufferGetBaseAddress(out);
    size_t stride = CVPixelBufferGetBytesPerRow(out);

    if (outFormat == pixel && (pixel == 'yuvs' || pixel == '2vuy')) {
        for (uint32_t row = 0; row < height; row++)
            memcpy(base + row * stride, (const uint8_t *)data + (size_t)row * width * 2, (size_t)width * 2);
    } else if (outFormat == '420v' && pixel == '420v') {
        uint8_t *yp = CVPixelBufferGetBaseAddressOfPlane(out, 0), *cp = CVPixelBufferGetBaseAddressOfPlane(out, 1);
        size_t ys = CVPixelBufferGetBytesPerRowOfPlane(out, 0), cs = CVPixelBufferGetBytesPerRowOfPlane(out, 1);
        for (uint32_t row = 0; row < height; row++)
            memcpy(yp + row * ys, (const uint8_t *)data + (size_t)row * width, width);
        for (uint32_t row = 0; row < height / 2; row++)
            memcpy(cp + row * cs, (const uint8_t *)data + (size_t)width * height + (size_t)row * width, width);
    } else if (outFormat == kCVPixelFormatType_32BGRA || outFormat == kCVPixelFormatType_32ARGB) {
        if (bgra) {
            for (uint32_t row = 0; row < height; row++) {
                const uint8_t *s = bgra + (size_t)row * width * 4;
                uint8_t *o = base + row * stride;
                if (outFormat == kCVPixelFormatType_32BGRA) {
                    memcpy(o, s, (size_t)width * 4);
                } else {
                    for (uint32_t x = 0; x < width; x++, s += 4, o += 4) {
                        o[0] = s[3]; o[1] = s[2]; o[2] = s[1]; o[3] = s[0];
                    }
                }
            }
        } else {
            yuvToBGRA(data, pixel, width, height, base, stride, outFormat == kCVPixelFormatType_32ARGB);
        }
    } else {
        // through BGRA for the rest
        uint8_t *tmp = bgra;
        if (!tmp && (tmp = malloc((size_t)width * height * 4)))
            yuvToBGRA(data, pixel, width, height, tmp, (size_t)width * 4, 0);
        if (tmp)
            bgraToYUV(tmp, (size_t)width * 4, width, height, out, outFormat);
        if (tmp != bgra)
            free(tmp);
    }
    CVPixelBufferUnlockBaseAddress(out, 0);
    free(bgra);
    return out;
}
