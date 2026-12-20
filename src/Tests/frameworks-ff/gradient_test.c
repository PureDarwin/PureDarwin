// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreGraphics/CoreGraphics.h>
#include "common.h"

int main(void)
{
    unsigned char px[16 * 4];
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px, 16, 1, 8, 16 * 4, rgb, kCGImageAlphaPremultipliedLast);
    CGFloat comps[8] = { 1, 0, 0, 1, 0, 0, 1, 1 };
    CGGradientRef g = CGGradientCreateWithColorComponents(rgb, comps, NULL, 2);
    CHECK(g != NULL, "gradient created");
    CGContextDrawLinearGradient(ctx, g, CGPointMake(0, 0), CGPointMake(16, 0), kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
    CHECK(px[0] > 200 && px[2] < 40, "left end is red: %u %u %u", px[0], px[1], px[2]);
    CHECK(px[15 * 4] < 40 && px[15 * 4 + 2] > 200, "right end is blue: %u %u %u", px[15 * 4], px[15 * 4 + 1], px[15 * 4 + 2]);
    CHECK(px[8 * 4] > 80 && px[8 * 4] < 180 && px[8 * 4 + 2] > 80 && px[8 * 4 + 2] < 180, "middle is a blend: %u %u %u", px[8 * 4], px[8 * 4 + 1], px[8 * 4 + 2]);
    DONE("CGGradient");
}
