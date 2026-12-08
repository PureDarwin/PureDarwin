/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <Foundation/Foundation.h>
#include <math.h>
#include <pthread.h>
#import "O2SubpixelText.h"

static int displayLayout = O2SubpixelLayoutNone;
static int displayScale = 1;
static BOOL displayNever;

void O2DisplaySetSubpixelLayout(int layout, int scale) {
    displayLayout = (layout == O2SubpixelLayoutRGB || layout == O2SubpixelLayoutBGR) ? layout : O2SubpixelLayoutNone;
    displayNever = layout == O2SubpixelLayoutNever;
    displayScale = scale > 0 ? scale : 1;
}

int O2DisplayGetSubpixelLayout(void) {
    return displayLayout;
}

// -1 nothing chosen, else an O2SubpixelLayout; read once, a new choice applies to apps opened after it
static int userChoice = -2;
static BOOL userForcesOff;

static void readUserChoice(void) {
    NSAutoreleasePool *pool = [NSAutoreleasePool new];
    NSUserDefaults *defaults = [NSUserDefaults standardUserDefaults];
    id style = [defaults objectForKey:@"PDFontSmoothingStyle"];
    id legacy = [defaults objectForKey:@"AppleFontSmoothing"];

    userChoice = -1;
    if ([style isKindOfClass:[NSString class]]) {
        if ([style caseInsensitiveCompare:@"rgb"] == NSOrderedSame)
            userChoice = O2SubpixelLayoutRGB;
        else if ([style caseInsensitiveCompare:@"bgr"] == NSOrderedSame)
            userChoice = O2SubpixelLayoutBGR;
        else if ([style caseInsensitiveCompare:@"grayscale"] == NSOrderedSame || [style caseInsensitiveCompare:@"greyscale"] == NSOrderedSame)
            userChoice = O2SubpixelLayoutNone;
    }
    // AppleFontSmoothing is the old on/off: 0 is grayscale, 1-3 leave the pick to the display
    if ([legacy respondsToSelector:@selector(intValue)] && [legacy intValue] == 0)
        userForcesOff = YES;
    [pool release];
}

int O2SubpixelTextLayout(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;

    pthread_once(&once, readUserChoice);
    if (displayScale != 1 || displayNever)
        return O2SubpixelLayoutNone;
    if (userChoice >= 0)
        return userChoice;
    if (userForcesOff)
        return O2SubpixelLayoutNone;
    return displayLayout;
}

// a normalised five tap low-pass over the subpixels, 8/77/86/77/8 of 256, the default weights
// described in FreeType's public LCD filtering documentation: each subpixel's energy spreads
// over its neighbours so no colour stands alone at a stem edge
static const unsigned filterWeights[5] = { 8, 77, 86, 77, 8 };

static int floorDiv3(int v) {
    return v >= 0 ? v / 3 : -((-v + 2) / 3);
}

void O2SubpixelFilterExtent(int left3, int width3, int *pixelLeft, int *pixelWidth) {
    int first = floorDiv3(left3 - 2), last = floorDiv3(left3 + width3 + 1);

    *pixelLeft = first;
    *pixelWidth = last - first + 1;
}

void O2SubpixelFilterRow(const uint8_t *in, int left3, int width3, uint8_t *out, int pixelLeft, int pixelWidth) {
    int base = pixelLeft * 3, total = pixelWidth * 3, s;

    for (s = 0; s < total; s++) {
        // q is the source subpixel this output sits on
        int q = base + s - left3, t;
        unsigned v = 0;

        if (q < -2 || q > width3 + 1) {
            out[s] = 0;
            continue;
        }
        if (q >= 2 && q < width3 - 2) {
            const uint8_t *p = in + q - 2;

            v = p[0] * 8 + p[1] * 77 + p[2] * 86 + p[3] * 77 + p[4] * 8;
        } else {
            for (t = 0; t < 5; t++) {
                int i = q + t - 2;

                if (i >= 0 && i < width3)
                    v += in[i] * filterWeights[t];
            }
        }
        v = (v + 128) >> 8;
        out[s] = v > 255 ? 255 : (uint8_t)v;
    }
}

// 8 bit colour to a 12 bit blending space and back, built once: a full 2.2 linear-light blend thins dark text on light
// backgrounds well past the grey-scale look, a 1.45 power keeps the stem weight close to it and still evens the fringes
#define BLEND_GAMMA 1.45

static uint16_t toLinear[256];
static uint8_t toGamma[4096];

static void buildTables(void) {
    int i;

    for (i = 0; i < 256; i++)
        toLinear[i] = (uint16_t)lround(pow(i / 255.0, BLEND_GAMMA) * 4095.0);
    for (i = 0; i < 4096; i++)
        toGamma[i] = (uint8_t)lround(pow(i / 4095.0, 1 / BLEND_GAMMA) * 255.0);
}

static inline uint8_t blendChannel(uint8_t d, unsigned linearSource, unsigned k) {
    int ld = toLinear[d];

    return toGamma[ld + (((int)linearSource - ld) * (int)k + 127) / 255];
}

void O2SubpixelBlendSpan(uint8_t *dst, int rOffset, int gOffset, int bOffset, const uint8_t *cov, const uint8_t *mask, int length, int layout, unsigned r, unsigned g, unsigned b, unsigned a) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    unsigned lr, lg, lb;
    int i, first = layout == O2SubpixelLayoutBGR ? 2 : 0, last = 2 - first;

    pthread_once(&once, buildTables);
    if (a == 0)
        return;
    // the colour without its premultiplication, in linear light
    lr = toLinear[r * 255 / a > 255 ? 255 : r * 255 / a];
    lg = toLinear[g * 255 / a > 255 ? 255 : g * 255 / a];
    lb = toLinear[b * 255 / a > 255 ? 255 : b * 255 / a];

    for (i = 0; i < length; i++, dst += 4, cov += 3) {
        unsigned cr = cov[first], cg = cov[1], cb = cov[last];

        if ((cr | cg | cb) == 0)
            continue;
        if (mask != NULL) {
            unsigned m = mask[i];

            cr = (cr * m + 127) / 255;
            cg = (cg * m + 127) / 255;
            cb = (cb * m + 127) / 255;
        }
        // channel alpha, the paint's alpha times that channel's coverage
        cr = (cr * a + 127) / 255;
        cg = (cg * a + 127) / 255;
        cb = (cb * a + 127) / 255;
        dst[rOffset] = blendChannel(dst[rOffset], lr, cr);
        dst[gOffset] = blendChannel(dst[gOffset], lg, cg);
        dst[bOffset] = blendChannel(dst[bOffset], lb, cb);
    }
}
