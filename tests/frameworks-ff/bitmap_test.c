// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreGraphics/CoreGraphics.h>
#include "common.h"

/* a window that has no size yet asks for a bitmap of no size, or of a size that came out of a float that was not a size */
int main(void)
{
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGBitmapInfo info = kCGBitmapByteOrder32Big | kCGImageAlphaNoneSkipLast;
    CGContextRef ctx;
    CGImageRef image;

    CHECK(CGBitmapContextCreate(NULL, 0, 0, 8, 0, rgb, info) == NULL, "no context of 0 x 0");
    CHECK(CGBitmapContextCreate(NULL, 0, 10, 8, 0, rgb, info) == NULL, "no context of 0 x 10");
    CHECK(CGBitmapContextCreate(NULL, 10, 0, 8, 0, rgb, info) == NULL, "no context of 10 x 0");
    CHECK(CGBitmapContextCreate(NULL, (size_t)-1, 4, 8, 0, rgb, info) == NULL, "no context when the row size overflows");
    CHECK(CGBitmapContextCreate(NULL, 4, (size_t)-1, 8, 0, rgb, info) == NULL, "no context when the whole size overflows");
    ctx = CGBitmapContextCreate(NULL, 3, 2, 8, 0, rgb, info);
    CHECK(ctx != NULL && CGBitmapContextGetWidth(ctx) == 3 && CGBitmapContextGetBytesPerRow(ctx) == 12, "a small context: bytes per row %zu", ctx ? CGBitmapContextGetBytesPerRow(ctx) : 0);
    image = CGBitmapContextCreateImage(ctx);
    CHECK(image != NULL && CGImageGetHeight(image) == 2, "an image of the small context");
    DONE("CGBitmapContext sizes");
}
