/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

// coloured subpixel (LCD) text: per channel coverage from a glyph rendered at three times the width,
// a five tap low-pass against colour fringes, and a gamma-aware per channel blend onto opaque pixels

#ifndef O2SubpixelText_h
#define O2SubpixelText_h

#include <stdint.h>
#include <stddef.h>

enum {
    O2SubpixelLayoutNone = 0,
    O2SubpixelLayoutRGB = 1,
    O2SubpixelLayoutBGR = 2,
    // the display cannot show it at all: grayscale even when the user chose otherwise
    O2SubpixelLayoutNever = 3,
};

// the window server reports the display's wl_output subpixel order (already mapped to the enum) and its scale
void O2DisplaySetSubpixelLayout(int layout, int scale);
int O2DisplayGetSubpixelLayout(void);

// what text should use: the user's PDFontSmoothingStyle in NSGlobalDomain (grayscale, rgb or bgr),
// else AppleFontSmoothing 0 forces grayscale, else the display's own layout; HiDPI is always grayscale
int O2SubpixelTextLayout(void);

// filters a 3x wide coverage row of width3 subpixels whose first subpixel is at left3 (in subpixels).
// out holds pixelWidth*3 bytes of physical subpixel coverage starting at pixel pixelLeft, as given by O2SubpixelFilterExtent
void O2SubpixelFilterExtent(int left3, int width3, int *pixelLeft, int *pixelWidth);
void O2SubpixelFilterRow(const uint8_t *in, int left3, int width3, uint8_t *out, int pixelLeft, int pixelWidth);

// source over of a solid premultiplied colour (r,g,b,a 0-255) onto opaque destination pixels,
// cov holds three physical subpixel coverages per pixel, mask (may be NULL) scales them all
// dst is laid out as the platform's O2argb8u, rOffset/gOffset/bOffset index its bytes
void O2SubpixelBlendSpan(uint8_t *dst, int rOffset, int gOffset, int bOffset, const uint8_t *cov, const uint8_t *mask, int length, int layout, unsigned r, unsigned g, unsigned b, unsigned a);

#endif
