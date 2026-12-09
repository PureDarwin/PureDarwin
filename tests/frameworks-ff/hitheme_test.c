// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <string.h>
#include "common.h"

// draw-info blocks built byte by byte at the offsets measured on a Mac, so the test does not share the struct declarations
static int lit(unsigned char *px)
{
    int n = 0;
    for (int i = 0; i < 64 * 64 * 4; i++)
        n += px[i] != 0;
    return n;
}

int main(void)
{
    void *h = dlopen("/System/Library/Frameworks/Carbon.framework/Carbon", RTLD_NOW);
    int (*track)(const void *, const void *, CGContextRef, unsigned) = h ? dlsym(h, "HIThemeDrawTrack") : NULL;
    int (*frame)(const CGRect *, const void *, CGContextRef, unsigned) = h ? dlsym(h, "HIThemeDrawFrame") : NULL;
    int (*sep)(const CGRect *, const void *, CGContextRef, unsigned) = h ? dlsym(h, "HIThemeDrawSeparator") : NULL;
    int (*sepHeight)(short *) = h ? dlsym(h, "GetThemeMenuSeparatorHeight") : NULL;
    int (*brush)(unsigned short, CGColorRef *) = h ? dlsym(h, "HIThemeBrushCreateCGColor") : NULL;
    unsigned (*fontType)(unsigned short) = h ? dlsym(h, "HIThemeGetUIFontType") : NULL;
    CHECK(track && frame && sep && sepHeight && brush && fontType, "HITheme functions exist");

    static unsigned char px[64 * 64 * 4];
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px, 64, 64, 8, 256, rgb, kCGImageAlphaPremultipliedLast);

    unsigned char t[64];
    memset(t, 0, sizeof t);
    *(unsigned short *)(t + 4) = 0;                       /* kind: scroll bar medium */
    CGRect b = CGRectMake(0, 0, 16, 64);
    memcpy(t + 6, &b, sizeof b);                          /* bounds at 6 */
    *(int *)(t + 38) = 0; *(int *)(t + 42) = 100; *(int *)(t + 46) = 50;   /* min, max, value */
    *(unsigned short *)(t + 54) = 1 << 2;                 /* attributes: show thumb, vertical */
    t[56] = 0;                                            /* enable state: active */
    *(int *)(t + 58) = 100;                               /* scrollbar.viewsize */
    CHECK(track && track(t, NULL, ctx, 0) == 0 && lit(px) > 100, "scroll bar track draws");

    memset(px, 0, sizeof px);
    unsigned char f[14];
    memset(f, 0, sizeof f);
    CGRect r = CGRectMake(4, 4, 40, 20);
    CHECK(frame && frame(&r, f, ctx, 0) == 0 && lit(px) > 50, "frame draws");
    memset(px, 0, sizeof px);
    unsigned char s[8];
    memset(s, 0, sizeof s);
    CHECK(sep && sep(&r, s, ctx, 0) == 0 && lit(px) > 10, "separator draws");
    short height = 0;
    CHECK(sepHeight && sepHeight(&height) == 0 && height > 0, "menu separator height %d", height);
    CGColorRef c = NULL;
    CHECK(brush && brush(-2, &c) == 0 && c && CGColorGetNumberOfComponents(c) == 4, "white brush");
    CHECK(brush && brush(30000, &c) != 0, "an unknown brush is paramErr");
    CHECK(fontType && fontType(0) == 2 && fontType(30000) == (unsigned)-1, "system font is UI font type 2, an unknown id has none");
    DONE("HITheme");
}
