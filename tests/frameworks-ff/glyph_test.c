// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <string.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include "common.h"

// text drawn into the bitmap formats apps use for glyph masks: 8 bit gray, alpha only and RGB
static int lit(int variant, const char *name)
{
    static unsigned char px[64 * 64 * 4];
    CGColorSpaceRef cs = NULL;
    uint32_t info = 0;
    size_t bpr = 64, bytes = 64 * 64;
    memset(px, 0, sizeof px);
    switch (variant) {
    case 0: cs = CGColorSpaceCreateDeviceGray(); info = kCGImageAlphaNone; break;
    case 1: cs = CGColorSpaceCreateDeviceGray(); info = kCGImageAlphaOnly; break;
    case 2: info = kCGImageAlphaOnly; break;
    case 3: cs = CGColorSpaceCreateDeviceRGB(); info = kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little; bpr = 256; bytes = 64 * 256; break;
    }
    CGContextRef ctx = CGBitmapContextCreate(px, 64, 64, 8, bpr, cs, info);
    CHECK(ctx != NULL, "%s context", name);
    if (!ctx)
        return 0;
    CTFontRef font = CTFontCreateWithName(CFSTR("Helvetica"), 24, NULL);
    UniChar ch = 'A';
    CGGlyph g = 0;
    CTFontGetGlyphsForCharacters(font, &ch, &g, 1);
    CGPoint p = CGPointMake(8, 20);
    CGContextSetGrayFillColor(ctx, 1, 1);
    CTFontDrawGlyphs(font, &g, &p, 1, ctx);
    int n = 0;
    for (size_t i = 0; i < bytes; i++)
        n += px[i] != 0;
    return n;
}

int main(void)
{
    CHECK(lit(0, "gray") > 50, "glyph drawn into 8 bit gray");
    CHECK(lit(1, "gray alpha-only") > 50, "glyph drawn into gray alpha-only");
    CHECK(lit(2, "alpha-only without a color space") > 50, "glyph drawn into alpha-only with no color space");
    CHECK(lit(3, "BGRA") > 50, "glyph drawn into BGRA");
    DONE("glyph masks");
}
