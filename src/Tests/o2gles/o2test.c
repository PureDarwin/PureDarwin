// o2test.c - Onyx2D drawing checked against itself: a fast path or a backend must match the reference rasteriser
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include "gt_shapes.h"
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <dlfcn.h>
#include <signal.h>
#include <sys/time.h>
#include <sys/ucontext.h>

#define W 320
#define H 240

static int failures, checks;

static double now(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static uint32_t rng_state = 12345;

static uint32_t rnd(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static double frand(void)
{
    return (rnd() & 0xffff) / 65536.0;
}

static int nativeFormat;

static CGContextRef makeContext(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    void *pixels = calloc(W * H, 4);
    CGContextRef c = CGBitmapContextCreate(pixels, W, H, 8, W * 4, space,
        nativeFormat ? (kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little) : (kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big));

    CGColorSpaceRelease(space);
    return c;
}

static void background(CGContextRef c)
{
    CGContextSetRGBFillColor(c, 0.9, 0.85, 0.7, 1);
    CGContextFillRect(c, CGRectMake(0, 0, W, H));
    CGContextSetRGBFillColor(c, 0.2, 0.4, 0.8, 0.5);
    CGContextFillRect(c, CGRectMake(20, 30, 200, 120));
}

// compares two contexts, reports the first differing pixel and the largest channel difference
static int compare(const char *name, CGContextRef a, CGContextRef b, int tolerance)
{
    const uint8_t *pa = CGBitmapContextGetData(a), *pb = CGBitmapContextGetData(b);
    int worst = 0, bad = 0, firstX = -1, firstY = -1;

    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            for (int k = 0; k < 4; k++) {
                int d = abs(pa[(y * W + x) * 4 + k] - pb[(y * W + x) * 4 + k]);

                if (d > worst)
                    worst = d;
                if (d > tolerance) {
                    if (bad == 0) {
                        firstX = x;
                        firstY = y;
                    }
                    bad++;
                }
            }
    checks++;
    if (bad)
        failures++;
    printf("%s %-28s worst %d, %d channels over %d%s", bad ? "FAIL" : "ok  ", name, worst, bad, tolerance, bad ? "" : "\n");
    if (bad)
        printf(" (first at %d,%d)\n", firstX, firstY);
    return bad == 0;
}

typedef struct {
    CGRect rect;
    CGFloat color[4];
    int copy;
} Fill;

static Fill randomFill(int integral)
{
    Fill f;

    f.rect = CGRectMake((int)(rnd() % (W + 40)) - 20, (int)(rnd() % (H + 40)) - 20, rnd() % 200, rnd() % 150);
    if (!integral) {
        f.rect.origin.x += frand();
        f.rect.size.width += frand();
    }
    f.color[0] = frand();
    f.color[1] = frand();
    f.color[2] = frand();
    f.color[3] = (rnd() % 3 == 0) ? 1 : frand();
    f.copy = rnd() % 5 == 0;
    return f;
}

static void drawFill(CGContextRef c, const Fill *f, int viaPath)
{
    if (getenv("O2TEST_TRACE"))
        printf("  fill %g,%g %gx%g a %g copy %d path %d\n", f->rect.origin.x, f->rect.origin.y, f->rect.size.width, f->rect.size.height, f->color[3], f->copy, viaPath);
    CGContextSetRGBFillColor(c, f->color[0], f->color[1], f->color[2], f->color[3]);
    CGContextSetBlendMode(c, f->copy ? kCGBlendModeCopy : kCGBlendModeNormal);
    if (viaPath) {
        CGContextBeginPath(c);
        CGContextAddRect(c, f->rect);
        CGContextFillPath(c);
    } else
        CGContextFillRect(c, f->rect);
    CGContextSetBlendMode(c, kCGBlendModeNormal);
}

// one scenario: the same fills through FillRect and through a path, under a transform and clip
static void rectScenario(const char *name, int integral, int transform, int clip, int count)
{
    CGContextRef c2[2] = { makeContext(), makeContext() };
    Fill fills[64];
    int firstBad = -1;

    for (int i = 0; i < count; i++)
        fills[i] = randomFill(integral);
    for (int pass = 0; pass < 2; pass++) {
        CGContextRef c = c2[pass];

        background(c);
        CGContextSaveGState(c);
        if (clip)
            CGContextClipToRect(c, CGRectMake(30, 20, 220, 160));
        if (transform == 1)
            CGContextTranslateCTM(c, 7, 11);
        else if (transform == 2) {
            CGContextTranslateCTM(c, 0, H);
            CGContextScaleCTM(c, 1, -1);
        } else if (transform == 3)
            CGContextScaleCTM(c, 2, 2);
    }
    for (int i = 0; i < count; i++) {
        drawFill(c2[0], &fills[i], 0);
        drawFill(c2[1], &fills[i], 1);
        if (firstBad < 0 && memcmp(CGBitmapContextGetData(c2[0]), CGBitmapContextGetData(c2[1]), W * H * 4) != 0) {
            firstBad = i;
            printf("  first difference after fill %d: %g,%g %gx%g alpha %g copy %d\n", i, fills[i].rect.origin.x, fills[i].rect.origin.y,
                fills[i].rect.size.width, fills[i].rect.size.height, fills[i].color[3], fills[i].copy);
        }
    }
    CGContextRestoreGState(c2[0]);
    CGContextRestoreGState(c2[1]);
    compare(name, c2[0], c2[1], 0);
    CGContextRelease(c2[0]);
    CGContextRelease(c2[1]);
}

static void rectArrayScenario(void)
{
    CGContextRef a = makeContext(), b = makeContext();
    CGRect rects[12];

    for (int i = 0; i < 12; i++)
        rects[i] = CGRectMake(rnd() % 280, rnd() % 200, 1 + rnd() % 80, 1 + rnd() % 60);
    for (int pass = 0; pass < 2; pass++) {
        CGContextRef c = pass ? b : a;

        background(c);
        CGContextSetRGBFillColor(c, 0.7, 0.1, 0.2, 1);
        if (pass) {
            CGContextBeginPath(c);
            CGContextAddRects(c, rects, 12);
            CGContextFillPath(c);
        } else
            CGContextFillRects(c, rects, 12);
        CGContextSetRGBFillColor(c, 0.1, 0.7, 0.2, 0.5);
        if (pass) {
            CGContextBeginPath(c);
            CGContextAddRects(c, rects, 12);
            CGContextFillPath(c);
        } else
            CGContextFillRects(c, rects, 12);
    }
    compare("rect array opaque and alpha", a, b, 0);
    CGContextRelease(a);
    CGContextRelease(b);
}

// the GPU's own blending is within a few steps of the CPU's integer blend, PD_O2_EXACT=1 asks for the same arithmetic
static int blendTolerance(void)
{
    return getenv("PD_O2_EXACT") != NULL ? 0 : 4;
}

static int closeTo(const uint8_t *a, const uint8_t *b, size_t length, int tolerance)
{
    for (size_t i = 0; i < length; i++)
        if (abs((int)a[i] - (int)b[i]) > tolerance)
            return 0;
    return 1;
}

// the GPU and the CPU drawing in turn on one surface: tiles move between the two copies, the result must equal all-CPU drawing
static void residencyScenario(int seed, int steps)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    void (*gpuFill)(void *, int, int, int, int, float, float, float, float) = dlsym(RTLD_DEFAULT, "O2GLESContextTestFill");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    int savedFormat = nativeFormat;
    char name[64];

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || gpuFill == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        printf("skip residency: no GLES device (PD_O2_BACKEND=gles)\n");
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    rng_state = seed;
    CGContextSetRGBFillColor(ref, 0.9, 0.85, 0.7, 1);
    CGContextFillRect(ref, CGRectMake(0, 0, W, H));
    CGContextSetRGBFillColor(gpu, 0.9, 0.85, 0.7, 1);
    CGContextFillRect(gpu, CGRectMake(0, 0, W, H));
    for (int i = 0; i < steps; i++) {
        int x = rnd() % W, y = rnd() % H, w = 1 + rnd() % 150, h = 1 + rnd() % 110;
        float r = (rnd() % 256) / 255.0f, g = (rnd() % 256) / 255.0f, b = (rnd() % 256) / 255.0f;
        int kind = rnd() % 4;

        if (x + w > W)
            w = W - x;
        if (y + h > H)
            h = H - y;
        if (kind == 0) {
            gpuFill(gpu, x, y, w, h, r, g, b, 1);
            CGContextSetBlendMode(ref, kCGBlendModeCopy);
            CGContextSetRGBFillColor(ref, r, g, b, 1);
            CGContextFillRect(ref, CGRectMake(x, H - y - h, w, h));
            CGContextSetBlendMode(ref, kCGBlendModeNormal);
        } else {
            // CPU drawing through the rect fast path and the rasteriser, translucent so it needs what is under it
            CGRect rect = CGRectMake(x + (kind == 3 ? 0.5 : 0), H - y - h, w, h);

            for (int k = 0; k < 2; k++) {
                CGContextRef c = k ? gpu : ref;

                CGContextSetRGBFillColor(c, r, g, b, 0.5);
                CGContextFillRect(c, rect);
            }
        }
        if (rnd() % 7 == 0)
            CGContextFlush(gpu);
        if (rnd() % 5 == 0) {
            CGContextFlush(gpu);
            snprintf(name, sizeof(name), "residency %d step %d", seed, i);
            if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance())) {
                checks++;
                failures++;
                const uint8_t *a = gpuBytes, *b = CGBitmapContextGetData(ref);
                int n = 0;

                printf("FAIL %s differs (last op kind %d at %d,%d %dx%d)\n", name, kind, x, y, w, h);
                for (int p = 0; p < W * H && n < 6; p++)
                    if (memcmp(a + p * 4, b + p * 4, 4) != 0) {
                        printf("  pixel %d,%d gpu %02x%02x%02x%02x ref %02x%02x%02x%02x\n", p % W, p / W, a[p * 4], a[p * 4 + 1], a[p * 4 + 2], a[p * 4 + 3], b[p * 4], b[p * 4 + 1], b[p * 4 + 2], b[p * 4 + 3]);
                        n++;
                    }
                return;
            }
        }
    }
    CGContextFlush(gpu);
    checks++;
    if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance())) {
        failures++;
        printf("FAIL residency %d final differs\n", seed);
    } else
        printf("ok   residency %d, %d steps\n", seed, steps);
}

// scrolling: copy the surface, fill the exposed strip (GPU or CPU), draw lines over it, as a scroll view does
static void scrollScenario(int seed, int steps)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    int savedFormat = nativeFormat;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    rng_state = seed;
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
    }
    for (int i = 0; i < steps; i++) {
        int dy = 1 + rnd() % 30;
        float shade = (rnd() % 256) / 255.0f;

        for (int k = 0; k < 2; k++) {
            CGContextRef c = k ? gpu : ref;

            // content moves up by dy, the strip at the bottom is new
            CGContextCopyBits(c, CGRectMake(0, 0, W, H - dy), CGPointMake(0, dy), 0);
            CGContextSetRGBFillColor(c, 1, 1, 1, 1);
            CGContextFillRect(c, CGRectMake(0, 0, W, dy));
            CGContextSetRGBFillColor(c, shade, 0.3, 0.6, 1);
            for (int j = 0; j < 6; j++)
                CGContextFillRect(c, CGRectMake(10 + j * 40 + 0.25 * j, 1, 25.5, dy > 3 ? dy - 2 : 1));
            CGContextFlush(c);
        }
        if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance())) {
            checks++;
            failures++;
            printf("FAIL scroll %d step %d dy %d differs\n", seed, i, dy);
            return;
        }
    }
    checks++;
    printf("ok   scroll %d, %d steps\n", seed, steps);
}


// images drawn whole pixel to whole pixel, plain and mirrored, over fills: the GPU image path must equal the CPU's
static CGImageRef randomImage(int w, int h)
{
    uint8_t *pixels = malloc(w * h * 4);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef provider;
    CGImageRef image;

    for (int i = 0; i < w * h; i++) {
        uint8_t a = (rnd() % 4 == 0) ? 255 : (rnd() % 256);

        pixels[i * 4 + 3] = a;
        pixels[i * 4 + 0] = (rnd() % 256) * a / 255;
        pixels[i * 4 + 1] = (rnd() % 256) * a / 255;
        pixels[i * 4 + 2] = (rnd() % 256) * a / 255;
    }
    provider = CGDataProviderCreateWithData(NULL, pixels, w * h * 4, NULL);
    image = CGImageCreate(w, h, 8, 32, w * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little, provider, NULL, 0, kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    CGColorSpaceRelease(space);
    return image;
}

static int imageTolerance = 16;

static void imageScenario(int seed, int steps)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    CGImageRef images[4];
    int savedFormat = nativeFormat;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    rng_state = seed;
    for (int i = 0; i < 4; i++)
        images[i] = randomImage(8 + rnd() % 60, 8 + rnd() % 50);
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 0.8, 0.8, 0.6, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
    }
    for (int i = 0; i < steps; i++) {
        int which = rnd() % 4, x = (int)(rnd() % (W + 20)) - 10, y = (int)(rnd() % (H + 20)) - 10, mode = rnd() % 5;
        size_t w = CGImageGetWidth(images[which]), h = CGImageGetHeight(images[which]);

        for (int k = 0; k < 2; k++) {
            CGContextRef c = k ? gpu : ref;

            CGContextSaveGState(c);
            if (mode == 1) {
                // a flipped view: y down
                CGContextTranslateCTM(c, 0, H);
                CGContextScaleCTM(c, 1, -1);
                CGContextDrawImage(c, CGRectMake(x, y, w, h), images[which]);
            } else if (mode == 2) {
                CGContextClipToRect(c, CGRectMake(40, 30, 200, 150));
                CGContextDrawImage(c, CGRectMake(x, H - y - h, w, h), images[which]);
            } else if (mode == 3) {
                CGContextSetRGBFillColor(c, 0.2, 0.5, 0.9, 0.5);
                CGContextFillRect(c, CGRectMake(x, y, w, h));
            } else if (mode == 4) {
                // scaled to whole pixel sizes
                CGContextDrawImage(c, CGRectMake(x, H - y - h, w + 11 + i % 13, h + 5 + i % 9), images[which]);
            } else
                CGContextDrawImage(c, CGRectMake(x, H - y - h, w, h), images[which]);
            CGContextRestoreGState(c);
        }
        if (i % 6 == 5) {
            CGContextFlush(gpu);
            if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance() ? imageTolerance : 0)) {
                checks++;
                failures++;
                {
                    const uint8_t *ra = gpuBytes, *rb = CGBitmapContextGetData(ref);
                    int worst = 0, where = 0;

                    for (int q = 0; q < W * H * 4; q++)
                        if (abs(ra[q] - rb[q]) > worst) {
                            worst = abs(ra[q] - rb[q]);
                            where = q / 4;
                        }
                    printf("FAIL image %d step %d mode %d differs, worst %d at %d,%d gpu %08x cpu %08x\n", seed, i, mode, worst, where % W, where / W,
                        *(uint32_t *)(ra + where * 4), *(uint32_t *)(rb + where * 4));
                }
                return;
            }
        }
    }
    CGContextFlush(gpu);
    checks++;
    if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance() ? imageTolerance : 0)) {
        failures++;
        printf("FAIL image %d final differs\n", seed);
    } else
        printf("ok   image %d, %d steps\n", seed, steps);
}

// glyph runs over fills, as text over a view: the atlas path must equal the CPU's coverage blend
static const char *fontDirectory = ".";

static void glyphScenario(int seed, int steps)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    CGFontRef font;
    char path[512];
    int savedFormat = nativeFormat;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    {
        FILE *file = fopen(path, "rb");
        long length = 0;
        void *bytes = NULL;

        font = NULL;
        if (file != NULL) {
            fseek(file, 0, SEEK_END);
            length = ftell(file);
            fseek(file, 0, SEEK_SET);
            bytes = malloc(length);
            if (fread(bytes, 1, length, file) == (size_t)length) {
                CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, bytes, length, NULL);

                font = CGFontCreateWithDataProvider(provider);
            }
            fclose(file);
        }
    }
    if (font == NULL) {
        printf("skip glyphs: no font at %s\n", path);
        return;
    }
    rng_state = seed;
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 0.95, 0.95, 0.9, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
    }
    for (int i = 0; i < steps; i++) {
        int x = (int)(rnd() % (W + 40)) - 20, y = (int)(rnd() % (H + 20)) - 10, kind = rnd() % 6, count = 1 + rnd() % 12;
        float size = 9 + rnd() % 20, r = (rnd() % 256) / 255.0f, g = (rnd() % 256) / 255.0f, b = (rnd() % 256) / 255.0f, a = (rnd() % 3 == 0) ? 0.6f : 1.0f;
        CGGlyph glyphs[16];
        double frac = (rnd() % 4) * 0.25;

        for (int j = 0; j < count; j++)
            glyphs[j] = 36 + rnd() % 60;
        for (int k = 0; k < 2; k++) {
            CGContextRef c = k ? gpu : ref;

            if (kind == 0) {
                CGContextSetRGBFillColor(c, g, b, r, 1);
                CGContextFillRect(c, CGRectMake(x, y, 60 + rnd() % 1, 30));
                rng_state -= 1;
            }
            CGContextSaveGState(c);
            if (kind == 1)
                CGContextClipToRect(c, CGRectMake(50, 40, 180, 120));
            CGContextSetFont(c, font);
            CGContextSetFontSize(c, size);
            CGContextSetRGBFillColor(c, r, g, b, a);
            // one glyph per call as CoreText does, or a run
            if (kind == 2)
                for (int j = 0; j < count; j++)
                    CGContextShowGlyphsAtPoint(c, x + j * size * 0.6 + frac, y, &glyphs[j], 1);
            else
                CGContextShowGlyphsAtPoint(c, x + frac, y, glyphs, count);
            CGContextRestoreGState(c);
        }
        if (kind == 0)
            rnd();
        if (i % 8 == 7) {
            CGContextFlush(gpu);
            if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance())) {
                checks++;
                failures++;
                printf("FAIL glyphs %d step %d kind %d differs\n", seed, i, kind);
                return;
            }
        }
    }
    CGContextFlush(gpu);
    checks++;
    if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance())) {
        failures++;
        printf("FAIL glyphs %d final differs\n", seed);
    } else
        printf("ok   glyphs %d, %d steps\n", seed, steps);
}

static void speed(void)
{
    CGContextRef c = makeContext();
    double t0, t1;
    int n = 20000;

    background(c);
    CGContextSetRGBFillColor(c, 0.3, 0.6, 0.9, 1);
    t0 = now();
    for (int i = 0; i < n; i++)
        CGContextFillRect(c, CGRectMake(i % 100, i % 50, 200, 100));
    t1 = now();
    printf("info opaque 200x100 fill: %.1f us each\n", (t1 - t0) * 1000.0 / n);
    CGContextSetRGBFillColor(c, 0.3, 0.6, 0.9, 0.5);
    t0 = now();
    for (int i = 0; i < n; i++)
        CGContextFillRect(c, CGRectMake(i % 100, i % 50, 200, 100));
    t1 = now();
    printf("info alpha  200x100 fill: %.1f us each\n", (t1 - t0) * 1000.0 / n);
    t0 = now();
    for (int i = 0; i < n; i++)
        CGContextFillRect(c, CGRectMake(i % 100 + 0.5, i % 50, 200, 100));
    t1 = now();
    printf("info alpha fractional x (path rasteriser): %.1f us each\n", (t1 - t0) * 1000.0 / n);
    CGContextRelease(c);
}

// mini W H: one fill through each route, for narrowing a crash down
static int mini(int w, int h)
{
    unsigned char *px = calloc(w * h, 4);
    CGColorSpaceRef s = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(px, w, h, 8, w * 4, s, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);

    printf("ctx %p\n", (void *)c);
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(1, 1, 10, 10));
    printf("fill %d\n", px[(2 * w + 2) * 4]);
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(1, 1, 10, 10));
    CGContextFillPath(c);
    printf("path %d\n", px[(2 * w + 2) * 4]);
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(-20, 5, 30, 8));
    CGContextFillPath(c);
    printf("path left edge ok\n");
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(5, -20, 8, 30));
    CGContextFillPath(c);
    printf("path bottom edge ok\n");
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(5, h - 10, 8, 30));
    CGContextFillPath(c);
    printf("path top edge ok\n");
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(w - 10, 5, 30, 8));
    CGContextFillPath(c);
    printf("path right edge ok\n");
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(5, 5, 0, 30));
    CGContextFillPath(c);
    printf("path zero width ok\n");
    CGContextBeginPath(c);
    CGContextAddRect(c, CGRectMake(5, 5, 30, 0));
    CGContextFillPath(c);
    printf("path zero height ok\n");
    for (int route = 0; route < 2; route++) {
        CGContextSetRGBFillColor(c, 0.5, 0.5, 0.5, 1);
        CGContextFillRect(c, CGRectMake(0, 0, w, h));
        CGContextSetRGBFillColor(c, 1, 0, 0, 0.5);
        if (route) {
            CGContextBeginPath(c);
            CGContextAddRect(c, CGRectMake(10, 10, 20, 20));
            CGContextFillPath(c);
        } else
            CGContextFillRect(c, CGRectMake(10, 10, 20, 20));
        unsigned char *q = &px[((h - 15) * w + 15) * 4];
        printf("alpha route %d: %d %d %d %d\n", route, q[0], q[1], q[2], q[3]);
    }
    return 0;
}

// probe: what the GLES device is in this environment, never a failure
static int probe(void)
{
    const char *(*description)(void) = dlsym(RTLD_DEFAULT, "O2GLESDeviceShared") ? dlsym(RTLD_DEFAULT, "O2GLESDeviceDescription") : NULL;
    void *(*shared)(void) = dlsym(RTLD_DEFAULT, "O2GLESDeviceShared");

    if (description == NULL || shared == NULL) {
        printf("probe: Onyx2D has no GLES device code\n");
        return 0;
    }
    printf("probe: device %s, %s\n", shared() != NULL ? "available" : "none", description());
    return 0;
}

// linear gradients under clips and transforms, the GPU samples a ramp where the CPU walks its own
static void gradientScenario(int seed, int steps)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    int savedFormat = nativeFormat;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    rng_state = seed;
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 0.9, 0.9, 0.8, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
    }
    for (int i = 0; i < steps; i++) {
        CGFloat locations[3] = { 0, 0.4 + (rnd() % 40) / 100.0, 1 };
        CGFloat components[12];
        int stops = 2 + rnd() % 2, mode = rnd() % 3;
        double ax = rnd() % W, ay = rnd() % H, bx = rnd() % W, by = rnd() % H;
        CGRect clip = CGRectMake(rnd() % 100, rnd() % 80, 60 + rnd() % 200, 40 + rnd() % 150);
        CGGradientRef gradient;

        for (int j = 0; j < 12; j++)
            components[j] = (rnd() % 256) / 255.0;
        if (stops == 2)
            locations[1] = 1;
        gradient = CGGradientCreateWithColorComponents(space, components, locations, stops);
        for (int k = 0; k < 2; k++) {
            CGContextRef c = k ? gpu : ref;

            CGContextSaveGState(c);
            CGContextClipToRect(c, clip);
            if (mode == 1)
                CGContextTranslateCTM(c, 12, 7);
            else if (mode == 2) {
                CGContextTranslateCTM(c, 0, H);
                CGContextScaleCTM(c, 1, -1);
            }
            CGContextDrawLinearGradient(c, gradient, CGPointMake(ax, ay), CGPointMake(bx, by), 0);
            CGContextRestoreGState(c);
        }
        CGGradientRelease(gradient);
        if (i % 4 == 3) {
            CGContextFlush(gpu);
            if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance() ? blendTolerance() + 2 : 0)) {
                checks++;
                failures++;
                {
                    const uint8_t *ra = gpuBytes, *rb = CGBitmapContextGetData(ref);
                    int worst = 0, where = 0;

                    for (int q = 0; q < W * H * 4; q++)
                        if (abs(ra[q] - rb[q]) > worst) {
                            worst = abs(ra[q] - rb[q]);
                            where = q / 4;
                        }
                    printf("FAIL gradient %d step %d differs, worst %d at %d,%d\n", seed, i, worst, where % W, where / W);
                }
                return;
            }
        }
    }
    CGContextFlush(gpu);
    checks++;
    printf("ok   gradient %d, %d steps\n", seed, steps);
}

static void radialScenario(int seed, int steps)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    int savedFormat = nativeFormat;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    rng_state = seed;
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 0.9, 0.9, 0.8, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
    }
    for (int i = 0; i < steps; i++) {
        CGFloat locations[3] = { 0, 0.4 + (rnd() % 40) / 100.0, 1 };
        CGFloat components[12];
        int stops = 2 + rnd() % 2, mode = rnd() % 3;
        int rnd_radius = rnd();
        double ax = rnd() % W, ay = rnd() % H, bx = rnd() % W, by = rnd() % H;
        CGRect clip = CGRectMake(rnd() % 100, rnd() % 80, 60 + rnd() % 200, 40 + rnd() % 150);
        CGGradientRef gradient;

        for (int j = 0; j < 12; j++)
            components[j] = (rnd() % 256) / 255.0;
        if (stops == 2)
            locations[1] = 1;
        gradient = CGGradientCreateWithColorComponents(space, components, locations, stops);
        for (int k = 0; k < 2; k++) {
            CGContextRef c = k ? gpu : ref;

            CGContextSaveGState(c);
            CGContextClipToRect(c, clip);
            if (mode == 1)
                CGContextTranslateCTM(c, 12, 7);
            else if (mode == 2) {
                CGContextTranslateCTM(c, 0, H);
                CGContextScaleCTM(c, 1, -1);
            }
            CGContextDrawRadialGradient(c, gradient, CGPointMake(ax, ay), 0, CGPointMake(bx, by), 30 + (rnd_radius % 120), 0);
            CGContextRestoreGState(c);
        }
        CGGradientRelease(gradient);
        if (i % 4 == 3) {
            CGContextFlush(gpu);
            if (!closeTo(gpuBytes, CGBitmapContextGetData(ref), W * H * 4, blendTolerance() ? 64 : 0)) {
                checks++;
                failures++;
                {
                    const uint8_t *ra = gpuBytes, *rb = CGBitmapContextGetData(ref);
                    int worst = 0, where = 0;

                    for (int q = 0; q < W * H * 4; q++)
                        if (abs(ra[q] - rb[q]) > worst) {
                            worst = abs(ra[q] - rb[q]);
                            where = q / 4;
                        }
                    printf("FAIL radial %d step %d differs, worst %d at %d,%d\n", seed, i, worst, where % W, where / W);
                }
                return;
            }
        }
    }
    CGContextFlush(gpu);
    checks++;
    printf("ok   radial %d, %d steps\n", seed, steps);
}

// the size of a glyph is the font size times the text matrix and the CTM, however it is split between them
static void textMatrixScenario(void)
{
    char path[512];
    FILE *file;
    long length;
    void *bytes;
    CGFontRef font = NULL;
    CGGlyph glyphs[8];
    int savedFormat = nativeFormat;
    CGContextRef a, b, c, d;

    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    file = fopen(path, "rb");
    if (file == NULL)
        return;
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = malloc(length);
    if (fread(bytes, 1, length, file) == (size_t)length)
        font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
    fclose(file);
    for (int i = 0; i < 8; i++)
        glyphs[i] = 68 + i * 3;
    nativeFormat = 1;
    a = makeContext();
    b = makeContext();
    c = makeContext();
    d = makeContext();
    nativeFormat = savedFormat;
    for (int k = 0; k < 4; k++) {
        CGContextRef ctx = k == 0 ? a : k == 1 ? b : k == 2 ? c : d;

        CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
        CGContextFillRect(ctx, CGRectMake(0, 0, W, H));
        CGContextSetRGBFillColor(ctx, 0, 0, 0, 1);
        CGContextSetFont(ctx, font);
        if (k == 0) {
            CGContextSetFontSize(ctx, 14);
        } else if (k == 1) {
            // size 1 and a scaled text matrix, as a JDK draws
            CGContextSetFontSize(ctx, 1);
            CGContextSetTextMatrix(ctx, CGAffineTransformMake(14, 0, 0, 14, 0, 0));
        } else if (k == 2) {
            // half size under a double CTM
            CGContextScaleCTM(ctx, 2, 2);
            CGContextSetFontSize(ctx, 7);
        } else {
            CGContextSetFontSize(ctx, 7);
            CGContextSetTextMatrix(ctx, CGAffineTransformMake(2, 0, 0, 2, 0, 0));
        }
        for (int line = 0; line < 5; line++)
            CGContextShowGlyphsAtPoint(ctx, (k == 2 ? 10 : 20) + line * (k == 2 ? 1.5 : 3), (k == 2 ? 20 : 40) + line * (k == 2 ? 10 : 20), glyphs, 8);
    }
    checks += 3;
    for (int k = 1; k < 4; k++) {
        CGContextRef ctx = k == 1 ? b : k == 2 ? c : d;

        if (memcmp(CGBitmapContextGetData(a), CGBitmapContextGetData(ctx), W * H * 4) != 0) {
            failures++;
            printf("FAIL text matrix case %d differs from plain size 14\n", k);
        } else
            printf("ok   text matrix case %d equals plain size 14\n", k);
    }
}

// CTLine and CTFrame drawing: where the text position and the line origins put the glyphs, unflipped and flipped
static CTFontRef loadCTFont(double size)
{
    char path[512];
    FILE *file;
    long length;
    void *bytes;
    CGFontRef font = NULL;

    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    file = fopen(path, "rb");
    if (file == NULL)
        return NULL;
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = malloc(length);
    if (fread(bytes, 1, length, file) == (size_t)length)
        font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
    fclose(file);
    return font != NULL ? CTFontCreateWithGraphicsFont(font, size, NULL, NULL) : NULL;
}

static CFAttributedStringRef attributed(const char *text, CTFontRef font)
{
    CFStringRef string = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
    const void *keys[1] = { kCTFontAttributeName };
    const void *values[1] = { font };
    CFDictionaryRef attributes = CFDictionaryCreate(NULL, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    return CFAttributedStringCreate(NULL, string, attributes);
}

static int sameBitmaps(CGContextRef a, CGContextRef b)
{
    return memcmp(CGBitmapContextGetData(a), CGBitmapContextGetData(b), W * H * 4) == 0;
}

static void coreTextScenario(void)
{
    CTFontRef font = loadCTFont(16);
    int savedFormat = nativeFormat;
    CGContextRef plain, line, flipped, frameCtx, framePlain;
    CFAttributedStringRef text;
    CTLineRef ctLine;
    CGGlyph glyphs[2];
    UniChar chars[2] = { 'g', 'y' };
    CGSize advances[2];

    if (font == NULL)
        return;
    text = attributed("gy gy", font);
    ctLine = CTLineCreateWithAttributedString(text);
    CTFontGetGlyphsForCharacters(font, chars, glyphs, 2);
    CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, glyphs, advances, 2);
    nativeFormat = 1;
    plain = makeContext();
    line = makeContext();
    flipped = makeContext();
    frameCtx = makeContext();
    framePlain = makeContext();
    nativeFormat = savedFormat;
    for (int k = 0; k < 5; k++) {
        CGContextRef c = k == 0 ? plain : k == 1 ? line : k == 2 ? flipped : k == 3 ? frameCtx : framePlain;

        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
        CGContextSetRGBFillColor(c, 0, 0, 0, 1);
    }
    // the expected picture: the glyphs of "gy" at the text position, laid out by their advances
    CGContextSetFont(plain, CTFontCopyGraphicsFont(font, NULL));
    CGContextSetFontSize(plain, 16);
    CGContextShowGlyphsAtPoint(plain, 20, 40, &glyphs[0], 1);
    CGContextShowGlyphsAtPoint(plain, 20 + advances[0].width, 40, &glyphs[1], 1);
    // a line drawn at the text position
    CGContextSetTextPosition(line, 20, 40);
    CTLineDraw(ctLine, line);
    // the same in a flipped user space, as a view draws
    CGContextTranslateCTM(flipped, 0, H);
    CGContextScaleCTM(flipped, 1, -1);
    CGContextSetTextMatrix(flipped, CGAffineTransformMakeScale(1, -1));
    CGContextSetTextPosition(flipped, 20, H - 40 + 0);
    CTLineDraw(ctLine, flipped);
    checks += 3;
    // only the two letters before the first space are the expected picture: the line holds more, so compare the rows of the line's first letters
    {
        int mismatch = 0;
        const uint8_t *e = CGBitmapContextGetData(plain), *l = CGBitmapContextGetData(line), *f = CGBitmapContextGetData(flipped);

        // the glyph rows around the baseline, x up to the end of "gy"
        int xEnd = 20 + (int)ceil(advances[0].width + advances[1].width);

        for (int y = 20; y < 60; y++)
            for (int x = 10; x < xEnd; x++)
                if (memcmp(e + (y * W + x) * 4, l + (y * W + x) * 4, 4) != 0)
                    mismatch++;
        printf("%s CTLineDraw at the text position matches glyphs at that point (%d differing pixels)\n", mismatch == 0 ? "ok  " : "FAIL", mismatch);
        if (mismatch)
            failures++;
        mismatch = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (memcmp(l + (y * W + x) * 4, f + (y * W + x) * 4, 4) != 0)
                    mismatch++;
        printf("%s CTLineDraw in a flipped context equals the unflipped one (%d differing pixels)\n", mismatch == 0 ? "ok  " : "FAIL", mismatch);
        if (mismatch)
            failures++;
    }
    // a frame: each line of it drawn at its origin by hand is the expected picture
    {
        CFAttributedStringRef longText = attributed("gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy gy", font);
        CTFramesetterRef setter = CTFramesetterCreateWithAttributedString(longText);
        CGMutablePathRef path = CGPathCreateMutable();
        CTFrameRef frame;
        CFArrayRef lines;
        CGPoint origins[16];
        int mismatch = 0;

        CGPathAddRect(path, NULL, CGRectMake(20, 20, 120, 150));
        frame = CTFramesetterCreateFrame(setter, CFRangeMake(0, 0), path, NULL);
        lines = CTFrameGetLines(frame);
        CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), origins);
        CTFrameDraw(frame, frameCtx);
        for (CFIndex i = 0; i < CFArrayGetCount(lines) && i < 16; i++) {
            CGContextSetTextPosition(framePlain, origins[i].x, origins[i].y);
            CTLineDraw((CTLineRef)CFArrayGetValueAtIndex(lines, i), framePlain);
        }
        mismatch = !sameBitmaps(frameCtx, framePlain);
        printf("%s CTFrameDraw puts each line at its origin (%ld lines)\n", mismatch == 0 ? "ok  " : "FAIL", (long)CFArrayGetCount(lines));
        if (mismatch)
            failures++;
        checks++;
    }
}

// CGContextClipToMask: an image mask clips by what it paints (sample 0), an image by its alpha
static void clipMaskScenario(void)
{
    uint8_t gray[16 * 16], rgba[16 * 16 * 4];
    int savedFormat = nativeFormat;
    CGColorSpaceRef grayspace = CGColorSpaceCreateDeviceGray(), rgb = CGColorSpaceCreateDeviceRGB();
    CGDataProviderRef grayProvider, rgbaProvider;
    CGImageRef imageMask, alphaImage;
    CGContextRef c;
    int bad = 0, badAlpha = 0, badText = 0;

    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            gray[y * 16 + x] = (x * 16 + y) & 0xff;
            rgba[(y * 16 + x) * 4 + 3] = (x * 15 + y * 3) & 0xff;
            rgba[(y * 16 + x) * 4 + 0] = rgba[(y * 16 + x) * 4 + 3];
            rgba[(y * 16 + x) * 4 + 1] = 0;
            rgba[(y * 16 + x) * 4 + 2] = 0;
        }
    grayProvider = CGDataProviderCreateWithData(NULL, gray, sizeof(gray), NULL);
    rgbaProvider = CGDataProviderCreateWithData(NULL, rgba, sizeof(rgba), NULL);
    imageMask = CGImageMaskCreate(16, 16, 8, 8, 16, grayProvider, NULL, 0);
    alphaImage = CGImageCreate(16, 16, 8, 32, 64, rgb, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big, rgbaProvider, NULL, 0, kCGRenderingIntentDefault);
    (void)grayspace;
    nativeFormat = 1;
    for (int pass = 0; pass < 2; pass++) {
        c = makeContext();
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
        CGContextSaveGState(c);
        CGContextClipToMask(c, CGRectMake(40, 40, 32, 32), pass == 0 ? imageMask : alphaImage);
        CGContextSetRGBFillColor(c, 1, 0, 0, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
        CGContextRestoreGState(c);
        {
            const uint8_t *px = CGBitmapContextGetData(c);

            for (int y = 0; y < 16; y += 3)
                for (int x = 0; x < 16; x += 3) {
                    int coverage = pass == 0 ? 255 - gray[y * 16 + x] : rgba[(y * 16 + x) * 4 + 3];
                    // a mask pixel covers a 2x2 block, the image's top row is the top of the rect
                    int dx = 40 + x * 2, dy = H - 72 + y * 2;
                    int expect = 255 - coverage, got = px[(dy * W + dx) * 4 + 1];

                    if (abs(expect - got) > 3) {
                        if (pass == 0)
                            bad++;
                        else
                            badAlpha++;
                        if (bad + badAlpha < 4)
                            printf("  mask pass %d pixel %d,%d coverage %d expected green %d got %d\n", pass, x, y, coverage, expect, got);
                    }
                }
            // nothing outside the mask rect is painted
            if (px[(10 * W + 10) * 4 + 1] != 255 || px[((H - 10) * W + W - 10) * 4 + 1] != 255) {
                if (pass == 0)
                    bad++;
                else
                    badAlpha++;
            }
        }
    }
    // text under a mask clip: the coverage is scaled too
    {
        char path[512];
        FILE *file;
        long length;
        void *bytes;
        CGFontRef font = NULL;
        CGGlyph g[3] = { 68, 71, 74 };

        snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
        file = fopen(path, "rb");
        if (file != NULL) {
            fseek(file, 0, SEEK_END);
            length = ftell(file);
            fseek(file, 0, SEEK_SET);
            bytes = malloc(length);
            if (fread(bytes, 1, length, file) == (size_t)length)
                font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
            fclose(file);
        }
        if (font != NULL) {
            uint8_t solid[16 * 16];
            CGDataProviderRef solidProvider;
            CGImageRef solidMask;
            CGContextRef with, without;
            int differing = 0;

            memset(solid, 0, sizeof(solid));
            solidProvider = CGDataProviderCreateWithData(NULL, solid, sizeof(solid), NULL);
            solidMask = CGImageMaskCreate(16, 16, 8, 8, 16, solidProvider, NULL, 0);
            with = makeContext();
            without = makeContext();
            for (int k = 0; k < 2; k++) {
                CGContextRef t = k ? with : without;

                CGContextSetRGBFillColor(t, 1, 1, 1, 1);
                CGContextFillRect(t, CGRectMake(0, 0, W, H));
                if (k)
                    CGContextClipToMask(t, CGRectMake(0, 0, W, H), solidMask);
                CGContextSetRGBFillColor(t, 0, 0, 0, 1);
                CGContextSetFont(t, font);
                CGContextSetFontSize(t, 20);
                CGContextShowGlyphsAtPoint(t, 30, 100, g, 3);
            }
            // a mask that paints everywhere changes nothing
            differing = memcmp(CGBitmapContextGetData(with), CGBitmapContextGetData(without), W * H * 4) != 0;
            badText = differing;
        }
    }
    checks += 3;
    printf("%s clip to an image mask (%d wrong)\n", bad == 0 ? "ok  " : "FAIL", bad);
    printf("%s clip to an image with alpha (%d wrong)\n", badAlpha == 0 ? "ok  " : "FAIL", badAlpha);
    printf("%s text under a mask that paints everywhere is unchanged\n", badText == 0 ? "ok  " : "FAIL");
    failures += (bad != 0) + (badAlpha != 0) + (badText != 0);
    nativeFormat = savedFormat;
}

// shadows: the shape's coverage tinted, blurred and moved by the offset, under the shape, whatever the CTM
static void shadowScenario(void)
{
    int savedFormat = nativeFormat;
    CGContextRef c;
    const uint8_t *px;
    int bad = 0;
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGFloat red[4] = { 1, 0, 0, 1 };
    CGColorRef redColor = CGColorCreate(rgb, red);

    nativeFormat = 1;
    // no blur: a red copy of a black rect, moved 10 right and 8 down in the picture (offset 10,-8 in the unflipped base space)
    for (int flipped = 0; flipped < 2; flipped++) {
        c = makeContext();
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
        if (flipped) {
            CGContextTranslateCTM(c, 0, H);
            CGContextScaleCTM(c, 1, -1);
        }
        CGContextSetShadowWithColor(c, CGSizeMake(10, -8), 0, redColor);
        CGContextSetRGBFillColor(c, 0, 0, 0, 1);
        CGContextFillRect(c, flipped ? CGRectMake(50, 50, 100, 60) : CGRectMake(50, H - 110, 100, 60));
        px = CGBitmapContextGetData(c);
        // the rect covers x 50..150, y 50..110 in the picture, its shadow x 60..160, y 58..118
        struct { int x, y, r, g, b; } probes[] = {
            { 100, 80, 0, 0, 0 },      // the rect itself
            { 155, 90, 255, 0, 0 },    // shadow only, right of the rect
            { 100, 114, 255, 0, 0 },   // shadow only, below
            { 55, 55, 0, 0, 0 },       // rect corner not covered by the shadow stays the rect
            { 170, 90, 255, 255, 255 },// beyond the shadow
            { 55, 114, 255, 255, 255 },// left of the shadow, below the rect
        };
        for (int i = 0; i < 6; i++) {
            const uint8_t *q = px + (probes[i].y * W + probes[i].x) * 4;

            if (abs(q[2] - probes[i].r) > 2 || abs(q[1] - probes[i].g) > 2 || abs(q[0] - probes[i].b) > 2) {
                bad++;
                printf("  shadow flipped %d probe %d,%d expected %d %d %d got %d %d %d\n", flipped, probes[i].x, probes[i].y, probes[i].r, probes[i].g, probes[i].b, q[2], q[1], q[0]);
            }
        }
    }
    // blur: a black shadow of a white-on-white rect keeps its energy and is soft at the edge
    c = makeContext();
    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, W, H));
    {
        CGFloat black[4] = { 0, 0, 0, 1 };
        CGColorRef blackColor = CGColorCreate(rgb, black);

        CGContextSetShadowWithColor(c, CGSizeMake(0, 0), 12, blackColor);
        // the rect is white so only the shadow rim around it shows
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(100, 80, 60, 40));
        px = CGBitmapContextGetData(c);
        double darkness = 0;
        int edge = px[((H - 80 - 20) * W + 98) * 4 + 1], far = px[((H - 80 - 20) * W + 60) * 4 + 1];

        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                darkness += 255 - px[(y * W + x) * 4 + 1];
        // the shadow sits under the opaque rect, so the rim shows less than the rect's own area times its alpha, but it must exist and fall off
        printf("info blurred shadow: just outside the edge %d, 38 px out %d, rim darkness total %.0f\n", edge, far, darkness / 255);
        if (edge >= 250 || far < 250 || darkness / 255 < 100) {
            bad++;
            printf("  blurred shadow has no soft rim\n");
        }
    }
    // a translucent shape casts a translucent shadow
    c = makeContext();
    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, W, H));
    CGContextSetShadowWithColor(c, CGSizeMake(30, 0), 0, redColor);
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.5);
    CGContextFillRect(c, CGRectMake(40, 60, 20, 20));
    px = CGBitmapContextGetData(c);
    {
        // the shadow at x 70..90 is red at half strength over white
        const uint8_t *q = px + ((H - 70) * W + 80) * 4;

        if (abs(q[1] - 128) > 3 || q[2] < 250) {
            bad++;
            printf("  translucent shadow expected r 255 g ~128 got %d %d %d\n", q[2], q[1], q[0]);
        }
    }
    // an image's shadow follows its alpha
    {
        CGImageRef image = randomImage(24, 24);

        c = makeContext();
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
        CGContextSetShadowWithColor(c, CGSizeMake(40, 0), 0, redColor);
        CGContextDrawImage(c, CGRectMake(20, H - 60, 24, 24), image);
        px = CGBitmapContextGetData(c);
        int reddish = 0;

        for (int y = 36; y < 60; y++)
            for (int x = 60; x < 84; x++) {
                const uint8_t *q = px + (y * W + x) * 4;

                if (q[2] > 200 && q[1] < 250)
                    reddish++;
            }
        if (reddish < 100) {
            bad++;
            printf("  image shadow missing (%d red pixels)\n", reddish);
        }
    }
    checks++;
    printf("%s shadows (%d wrong)\n", bad == 0 ? "ok  " : "FAIL", bad);
    failures += bad != 0;
    nativeFormat = savedFormat;
}

// the same shadowed drawing on the GPU backend (the CPU code draws it) and on a plain context, mixed with GPU fills
static void shadowBackendScenario(void)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    int savedFormat = nativeFormat;
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGFloat dark[4] = { 0, 0, 0.3, 0.7 };
    CGColorRef shadowColor = CGColorCreate(rgb, dark);
    CGImageRef image;
    char path[512];
    FILE *file;
    long length;
    void *bytes;
    CGFontRef font = NULL;
    CGGlyph glyphs[4] = { 68, 71, 74, 77 };

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    file = fopen(path, "rb");
    if (file != NULL) {
        fseek(file, 0, SEEK_END);
        length = ftell(file);
        fseek(file, 0, SEEK_SET);
        bytes = malloc(length);
        if (fread(bytes, 1, length, file) == (size_t)length)
            font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
        fclose(file);
    }
    rng_state = 5;
    image = randomImage(30, 20);
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 0.9, 0.9, 0.8, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
        CGContextSaveGState(c);
        CGContextSetShadowWithColor(c, CGSizeMake(5, -6), 4, shadowColor);
        CGContextSetRGBFillColor(c, 0.2, 0.6, 0.3, 1);
        CGContextFillRect(c, CGRectMake(30, 150, 90, 50));
        CGContextDrawImage(c, CGRectMake(150, 150, 30, 20), image);
        if (font != NULL) {
            CGContextSetFont(c, font);
            CGContextSetFontSize(c, 24);
            CGContextSetRGBFillColor(c, 0, 0, 0, 1);
            CGContextShowGlyphsAtPoint(c, 40, 60, glyphs, 4);
        }
        CGContextBeginPath(c);
        CGContextAddEllipseInRect(c, CGRectMake(200, 40, 70, 50));
        CGContextSetRGBStrokeColor(c, 0.8, 0.1, 0.1, 1);
        CGContextSetLineWidth(c, 5);
        CGContextStrokePath(c);
        CGContextRestoreGState(c);
        // opaque fills after, drawn by the GPU on the backend
        CGContextSetRGBFillColor(c, 0.1, 0.1, 0.9, 1);
        CGContextFillRect(c, CGRectMake(240, 150, 40, 40));
        CGContextFlush(c);
    }
    checks++;
    if (memcmp(gpuBytes, CGBitmapContextGetData(ref), W * H * 4) != 0) {
        failures++;
        printf("FAIL shadows on the GPU backend differ from the plain context\n");
    } else
        printf("ok   shadowed rect, image, text and stroke match on the GPU backend\n");
}

// path fills and strokes: the CPU rasterises into a scratch, the GPU composites it, over what other ops drew
// a path that covers the whole surface, the shape of a window's background, over an empty window context
static void bigPathScenario(void)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    int savedFormat = nativeFormat;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 0.9, 0.9, 0.92, 1);
        CGContextBeginPath(c);
        CGContextAddEllipseInRect(c, CGRectMake(0, 0, W, H));
        CGContextFillPath(c);
        CGContextSetRGBFillColor(c, 0.3, 0.5, 0.2, 0.5);
        CGContextAddRect(c, CGRectMake(0, 0, W, H));
        CGContextFillPath(c);
    }
    CGContextFlush(gpu);
    compare("whole-surface path", ref, gpu, 96);
    CGContextRelease(ref);
    CGContextRelease(gpu);
    free(gpuBytes);
}

static void pathScenario(int seed, int steps)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    int savedFormat = nativeFormat;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    rng_state = seed;
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 0.85, 0.85, 0.9, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
    }
    for (int i = 0; i < steps; i++) {
        int kind = rnd() % 5;
        double x = (int)(rnd() % (W + 40)) - 20 + frand(), y = (int)(rnd() % (H + 40)) - 20 + frand();
        double w = 10 + rnd() % 120, h = 10 + rnd() % 90, lw = 1 + rnd() % 6;
        double r = (rnd() % 256) / 255.0, g = (rnd() % 256) / 255.0, b = (rnd() % 256) / 255.0, a = (rnd() % 3 == 0) ? 1 : 0.3 + frand() * 0.7;
        int clip = rnd() % 3 == 0, flip = rnd() % 4 == 0;

        for (int k = 0; k < 2; k++) {
            CGContextRef c = k ? gpu : ref;

            CGContextSaveGState(c);
            if (clip)
                CGContextClipToRect(c, CGRectMake(40, 30, 220, 170));
            if (flip) {
                CGContextTranslateCTM(c, 0, H);
                CGContextScaleCTM(c, 1, -1);
            }
            CGContextSetRGBFillColor(c, r, g, b, a);
            CGContextSetRGBStrokeColor(c, g, b, r, a);
            CGContextSetLineWidth(c, lw);
            CGContextBeginPath(c);
            if (kind == 0)
                CGContextAddEllipseInRect(c, CGRectMake(x, y, w, h));
            else if (kind == 1) {
                CGContextMoveToPoint(c, x, y);
                CGContextAddCurveToPoint(c, x + w, y, x + w, y + h, x, y + h);
                CGContextAddLineToPoint(c, x - 20, y + h / 2);
                CGContextClosePath(c);
            } else if (kind == 2) {
                CGContextMoveToPoint(c, x, y);
                CGContextAddLineToPoint(c, x + w, y + h / 3);
                CGContextAddLineToPoint(c, x + w / 2, y + h);
                CGContextClosePath(c);
            } else if (kind == 3)
                CGContextAddRect(c, CGRectMake(x + 0.5, y + 0.5, w, h));
            else {
                CGContextMoveToPoint(c, x, y);
                CGContextAddQuadCurveToPoint(c, x + w, y + h, x + w * 1.5, y);
            }
            CGContextDrawPath(c, kind == 4 ? kCGPathStroke : (i % 3 == 0 ? kCGPathFillStroke : kCGPathFill));
            CGContextRestoreGState(c);
            // an opaque GPU fill after, over the path
            if (i % 4 == 3) {
                CGContextSetRGBFillColor(c, 0.9, 0.5, 0.1, 1);
                CGContextFillRect(c, CGRectMake(100 + i, 100, 20, 20));
            }
        }
        if (i % 8 == 7) {
            CGContextFlush(gpu);
            {
                const uint8_t *ra = gpuBytes, *rb = CGBitmapContextGetData(ref);
                int worst = 0, where = 0, over16 = 0;
                // the GPU rasteriser anti-aliases with 8 samples where the CPU takes 16, so edge pixels may differ by about an eighth
                int native = getenv("PD_O2_NATIVE_PATH") != NULL || getenv("PD_O2_BACKEND") == NULL || strcmp(getenv("PD_O2_BACKEND"), "auto") == 0;
                int allowed = native ? 96 : blendTolerance();

                for (int q = 0; q < W * H * 4; q++) {
                    int dq = abs(ra[q] - rb[q]);

                    if (dq > worst) {
                        worst = dq;
                        where = q / 4;
                    }
                    if (dq > 16)
                        over16++;
                }
                if (worst > allowed || (native && over16 > W * H / 50)) {
                    checks++;
                    failures++;
                    printf("FAIL paths %d step %d differs, worst %d at %d,%d, %d channels over 16\n", seed, i, worst, where % W, where / W, over16);
                    return;
                }
            }
        }
    }
    CGContextFlush(gpu);
    checks++;
    printf("ok   paths %d, %d steps\n", seed, steps);
}

// the quick box-blur shadow against the Gaussian one it replaced
static void blurMatchScenario(void)
{
    int savedFormat = nativeFormat;
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGFloat tint[4] = { 0.1, 0.1, 0.4, 0.8 };
    CGColorRef tintColor = CGColorCreate(rgb, tint);
    double radii[3] = { 3, 8, 20 };
    int worstAll = 0;

    nativeFormat = 1;
    for (int r = 0; r < 3; r++) {
        CGContextRef both[2];

        for (int slow = 0; slow < 2; slow++) {
            CGContextRef c = makeContext();

            if (slow)
                setenv("PD_O2_SLOW_BLUR", "1", 1);
            else
                unsetenv("PD_O2_SLOW_BLUR");
            CGContextSetRGBFillColor(c, 1, 1, 1, 1);
            CGContextFillRect(c, CGRectMake(0, 0, W, H));
            CGContextSetShadowWithColor(c, CGSizeMake(6, -7), radii[r], tintColor);
            CGContextSetRGBFillColor(c, 0.9, 0.3, 0.2, 1);
            CGContextFillRect(c, CGRectMake(40, 120, 90, 60));
            CGContextBeginPath(c);
            CGContextAddEllipseInRect(c, CGRectMake(170, 100, 90, 70));
            CGContextSetLineWidth(c, 4);
            CGContextSetRGBStrokeColor(c, 0.1, 0.6, 0.2, 1);
            CGContextStrokePath(c);
            both[slow] = c;
        }
        unsetenv("PD_O2_SLOW_BLUR");
        {
            const uint8_t *a = CGBitmapContextGetData(both[0]), *b = CGBitmapContextGetData(both[1]);
            int worst = 0;

            for (int i = 0; i < W * H * 4; i++)
                if (abs(a[i] - b[i]) > worst)
                    worst = abs(a[i] - b[i]);
            printf("info blur radius %.0f: quick vs Gaussian worst difference %d\n", radii[r], worst);
            if (worst > worstAll)
                worstAll = worst;
        }
    }
    checks++;
    printf("%s quick shadow blur matches the Gaussian within 10 (worst %d)\n", worstAll <= 10 ? "ok  " : "FAIL", worstAll);
    failures += worstAll > 10;
    nativeFormat = savedFormat;
}

// one anti-aliased shape on white, CPU against the GPU rasteriser: how far apart the edge pixels are
static void edgeQualityScenario(void)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    uint8_t *gpuBytes = calloc(W * H, 4);
    CGContextRef ref, gpu;
    int savedFormat = nativeFormat;
    double sum = 0;
    int count = 0, worst = 0;

    nativeFormat = 1;
    ref = makeContext();
    nativeFormat = savedFormat;
    if (create == NULL || (gpu = create(gpuBytes, W, H)) == NULL) {
        free(gpuBytes);
        CGContextRelease(ref);
        return;
    }
    for (int k = 0; k < 2; k++) {
        CGContextRef c = k ? gpu : ref;

        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, W, H));
        CGContextSetRGBFillColor(c, 0, 0, 0, 1);
        CGContextBeginPath(c);
        CGContextAddEllipseInRect(c, CGRectMake(40.3, 50.7, 130.4, 77.2));
        CGContextFillPath(c);
        CGContextSetRGBStrokeColor(c, 0, 0, 0, 1);
        CGContextSetLineWidth(c, 3);
        CGContextBeginPath(c);
        CGContextAddEllipseInRect(c, CGRectMake(190.5, 60.5, 90, 60));
        CGContextStrokePath(c);
        CGContextFlush(c);
    }
    {
        const uint8_t *a = gpuBytes, *b = CGBitmapContextGetData(ref);

        for (int i = 0; i < W * H; i++) {
            int d = abs(a[i * 4 + 1] - b[i * 4 + 1]);

            if (d > 0) {
                sum += d;
                count++;
            }
            if (d > worst)
                worst = d;
        }
    }
    printf("info edge quality: %d pixels differ, mean difference %.1f, worst %d\n", count, count ? sum / count : 0, worst);
    // a rect with a half pixel left edge and a quarter pixel top edge: the coverage values themselves
    {
        CGContextRef rc[2] = { makeContext(), create(calloc(W * H, 4), W, H) };
        uint8_t *gb = rc[1] ? NULL : NULL;

        (void)gb;
        for (int k = 0; k < 2; k++) {
            if (rc[k] == NULL)
                continue;
            CGContextSetRGBFillColor(rc[k], 1, 1, 1, 1);
            CGContextFillRect(rc[k], CGRectMake(0, 0, W, H));
            CGContextSetRGBFillColor(rc[k], 0, 0, 0, 1);
            CGContextBeginPath(rc[k]);
            CGContextAddRect(rc[k], CGRectMake(20.5, H - 50.25 - 20, 40.25, 20));
            CGContextFillPath(rc[k]);
            CGContextFlush(rc[k]);
        }
        if (rc[1] != NULL) {
            for (int k = 0; k < 2; k++) {
                const uint8_t *px = CGBitmapContextGetData(rc[k]);

                printf("info half-pixel rect %s: left edge row 60: %d %d %d, right edge: %d %d %d, top edge col 40: %d %d %d\n", k ? "GPU" : "CPU",
                    px[(60 * W + 19) * 4 + 1], px[(60 * W + 20) * 4 + 1], px[(60 * W + 21) * 4 + 1], px[(60 * W + 59) * 4 + 1], px[(60 * W + 60) * 4 + 1], px[(60 * W + 61) * 4 + 1],
                    px[(49 * W + 40) * 4 + 1], px[(50 * W + 40) * 4 + 1], px[(51 * W + 40) * 4 + 1]);
            }
        }
    }
}

// bench: a text view scrolling in a window sized surface, frames a second with the CPU and with the GPU backend
static double benchFrames(CGContextRef c, uint8_t *bytes, int bw, int bh, int frames, CGFontRef font)
{
    double t0, t1;

    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextFillRect(c, CGRectMake(0, 0, bw, bh));
    CGContextFlush(c);
    t0 = now();
    for (int f = 0; f < frames; f++) {
        int dy = 18;

        CGContextCopyBits(c, CGRectMake(0, 0, bw, bh - dy), CGPointMake(0, dy), 0);
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(60, 0, bw - 60, dy));
        CGContextSetRGBFillColor(c, 0.87, 0.87, 0.87, 1);
        CGContextFillRect(c, CGRectMake(0, 0, 60, dy));
        CGContextSetFont(c, font);
        CGContextSetFontSize(c, 12);
        for (int run = 0; run < 14; run++) {
            CGGlyph glyphs[12];

            for (int j = 0; j < 12; j++)
                glyphs[j] = 36 + (f * 7 + run * 3 + j * 5) % 60;
            CGContextSetRGBFillColor(c, (run % 3) * 0.3, 0.2, 0.7 - (run % 4) * 0.15, 1);
            for (int j = 0; j < 12; j++)
                CGContextShowGlyphsAtPoint(c, 70 + run * 90 + j * 7.2, 4, &glyphs[j], 1);
        }
        CGContextFlush(c);
    }
    t1 = now();
    (void)bytes;
    return (t1 - t0) / frames;
}

// a whole text window redrawn: background, then 80 lines of 100 glyphs, as when a window resizes or its text changes
static double benchFull(CGContextRef c, int bw, int bh, int frames, CGFontRef font)
{
    double t0, t1;

    t0 = now();
    for (int f = 0; f < frames; f++) {
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(0, 0, bw, bh));
        CGContextSetFont(c, font);
        CGContextSetFontSize(c, 12);
        for (int line = 0; line < 80; line++) {
            CGGlyph glyphs[100];

            for (int j = 0; j < 100; j++)
                glyphs[j] = 36 + (f + line * 3 + j * 5) % 60;
            CGContextSetRGBFillColor(c, (line % 3) * 0.3, 0.2, 0.7 - (line % 4) * 0.15, 1);
            for (int j = 0; j < 100; j++)
                CGContextShowGlyphsAtPoint(c, 70 + j * 7.2, 10 + line * 16, &glyphs[j], 1);
        }
        CGContextFlush(c);
    }
    t1 = now();
    return (t1 - t0) / frames;
}

// where the CPU is slow: a scaled image, a gradient, a translucent fill over a big area, a shadow
static void benchHeavy(CGContextRef c, const char *name)
{
    CGImageRef image = randomImage(256, 256);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGFloat locations[2] = { 0, 1 };
    CGFloat components[8] = { 0.9, 0.9, 0.95, 1, 0.5, 0.6, 0.8, 1 };
    CGGradientRef gradient = CGGradientCreateWithColorComponents(space, components, locations, 2);
    double t0;

    t0 = now();
    for (int i = 0; i < 10; i++)
        CGContextDrawImage(c, CGRectMake(100, 100, 1024.5, 768.5), image);
    printf("bench %s: scaled image 256 to 1024: %.2f ms\n", name, (now() - t0) / 10);
    t0 = now();
    for (int i = 0; i < 10; i++)
        CGContextDrawLinearGradient(c, gradient, CGPointMake(0, 0), CGPointMake(0, 1000), 0);
    printf("bench %s: linear gradient window: %.2f ms\n", name, (now() - t0) / 10);
    t0 = now();
    CGContextSetRGBFillColor(c, 0.2, 0.4, 0.8, 0.4);
    for (int i = 0; i < 10; i++)
        CGContextFillRect(c, CGRectMake(50, 50, 1800, 1000));
    printf("bench %s: translucent fill 1800x1000: %.2f ms\n", name, (now() - t0) / 10);
    t0 = now();
    for (int i = 0; i < 4; i++) {
        CGContextSaveGState(c);
        CGContextSetShadowWithColor(c, CGSizeMake(0, -6), 12, CGColorCreateGenericRGB(0, 0, 0, 0.5));
        CGContextSetRGBFillColor(c, 1, 1, 1, 1);
        CGContextFillRect(c, CGRectMake(300, 300, 400, 300));
        CGContextRestoreGState(c);
    }
    printf("bench %s: shadowed rect 400x300: %.2f ms\n", name, (now() - t0) / 4);
}

// a window of controls: rounded shapes filled and stroked, the way button and field bezels are
static double benchControls(CGContextRef c, int frames)
{
    double t0 = now();

    for (int f = 0; f < frames; f++) {
        CGContextSetRGBFillColor(c, 0.93, 0.93, 0.93, 1);
        CGContextFillRect(c, CGRectMake(0, 0, 2560, 1400));
        for (int i = 0; i < 400; i++) {
            CGRect r = CGRectMake(20 + (i % 20) * 120, 20 + (i / 20) * 66, 100, 28);

            CGContextBeginPath(c);
            CGContextAddRect(c, r);
            CGContextSetRGBFillColor(c, 0.98, 0.98, 0.98, 1);
            CGContextFillPath(c);
            CGContextBeginPath(c);
            CGContextAddEllipseInRect(c, CGRectInset(r, 0.5, 0.5));
            CGContextSetRGBStrokeColor(c, 0.5, 0.5, 0.55, 1);
            CGContextSetLineWidth(c, 1);
            CGContextStrokePath(c);
        }
        CGContextFlush(c);
    }
    return (now() - t0) / frames;
}

// one part of the bench on a GPU context alone, ended with a flush (read back to memory) or, as a window is, with the texture made ready for export:
// o2test benchpart shadow|full flush|present, the counts of PD_O2_STATS=1 say what moved
static int benchPart(const char *part, int present)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    int (*prepare)(void *, void *, unsigned long long *) = dlsym(RTLD_DEFAULT, "O2WindowContextPrepareDMABuf");
    char path[512];
    FILE *file;
    long length;
    void *bytes;
    CGFontRef font = NULL;
    int bw = 2560, bh = 1400;
    uint8_t *gpuBytes = calloc(bw * bh, 4);
    CGContextRef gpu;
    double t0, tPresent = 0, tp;
    int frames = 40;

    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    file = fopen(path, "rb");
    if (file == NULL || create == NULL || (gpu = create(gpuBytes, bw, bh)) == NULL)
        return 1;
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = malloc(length);
    if (fread(bytes, 1, length, file) == (size_t)length)
        font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
    fclose(file);
    t0 = now();
    for (int f = 0; f < frames; f++) {
        if (strcmp(part, "full") == 0) {
            CGContextSetRGBFillColor(gpu, 1, 1, 1, 1);
            CGContextFillRect(gpu, CGRectMake(0, 0, bw, bh));
            CGContextSetFont(gpu, font);
            CGContextSetFontSize(gpu, 12);
            for (int line = 0; line < 80; line++) {
                CGGlyph glyphs[100];

                for (int j = 0; j < 100; j++)
                    glyphs[j] = 36 + (f + line * 3 + j * 5) % 60;
                CGContextSetRGBFillColor(gpu, (line % 3) * 0.3, 0.2, 0.7 - (line % 4) * 0.15, 1);
                for (int j = 0; j < 100; j++)
                    CGContextShowGlyphsAtPoint(gpu, 70 + j * 7.2, 10 + line * 16, &glyphs[j], 1);
            }
        } else {
            CGContextSetRGBFillColor(gpu, 0.9, 0.9, 0.9, 1);
            CGContextFillRect(gpu, CGRectMake(0, 0, bw, bh));
            CGContextSaveGState(gpu);
            CGContextSetShadowWithColor(gpu, CGSizeMake(0, -6), 12, CGColorCreateGenericRGB(0, 0, 0, 0.5));
            CGContextSetRGBFillColor(gpu, 1, 1, 1, 1);
            CGContextFillRect(gpu, CGRectMake(300, 300, 400, 300));
            CGContextRestoreGState(gpu);
        }
        tp = now();
        if (present && prepare != NULL) {
            char out[256];
            unsigned long long id;

            prepare(gpu, out, &id);
        } else
            CGContextFlush(gpu);
        tPresent += now() - tp;
    }
    printf("benchpart %s %s: %.2f ms per frame, %.2f of it in the flush or present\n", part, present ? "present" : "flush", (now() - t0) / frames, tPresent / frames);
    return 0;
}

static void bench(void)
{
    void *(*create)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    char path[512];
    FILE *file;
    long length;
    void *bytes;
    CGFontRef font = NULL;
    int bw = 2560, bh = 1400;
    uint8_t *cpuBytes = calloc(bw * bh, 4), *gpuBytes = calloc(bw * bh, 4);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef cpu = CGBitmapContextCreate(cpuBytes, bw, bh, 8, bw * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little), gpu;

    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    file = fopen(path, "rb");
    if (file == NULL)
        return;
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = malloc(length);
    if (fread(bytes, 1, length, file) == (size_t)length)
        font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
    fclose(file);
    printf("bench: CPU %.2f ms per frame\n", benchFrames(cpu, cpuBytes, bw, bh, 40, font));
    printf("bench CPU: 400 controls %.2f ms\n", benchControls(cpu, 5));
    benchHeavy(cpu, "CPU");
    if (create != NULL && (gpu = create(gpuBytes, bw, bh)) != NULL) {
        benchFrames(gpu, gpuBytes, bw, bh, 4, font);
        printf("bench: GPU %.2f ms per frame\n", benchFrames(gpu, gpuBytes, bw, bh, 40, font));
        benchControls(gpu, 1);
        printf("bench GPU: 400 controls %.2f ms\n", benchControls(gpu, 5));
        benchHeavy(gpu, "GPU");
        printf("bench: full redraw CPU %.2f ms\n", benchFull(cpu, bw, bh, 10, font));
        benchFull(gpu, bw, bh, 2, font);
        printf("bench: full redraw GPU %.2f ms\n", benchFull(gpu, bw, bh, 10, font));
        printf("bench: result %s\n", closeTo(cpuBytes, gpuBytes, (size_t)bw * bh * 4, blendTolerance()) ? "within tolerance" : "differs");
    } else
        printf("bench: no GLES device\n");
}

// glyphdump: a line of letters drawn on the CPU as ASCII art, to compare builds of the software path
static int glyphDump(void)
{
    char path[512];
    FILE *file;
    long length;
    void *bytes;
    CGFontRef font = NULL;
    int bw = 360, bh = 48;
    uint8_t *pixels = calloc(bw * bh, 4);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(pixels, bw, bh, 8, bw * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGGlyph glyphs[28];

    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    file = fopen(path, "rb");
    if (file == NULL)
        return 1;
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = malloc(length);
    if (fread(bytes, 1, length, file) == (size_t)length)
        font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
    fclose(file);
    for (int i = 0; i < 28; i++)
        glyphs[i] = 68 + i;
    CGContextSetRGBFillColor(c, 0, 0, 0, 1);
    CGContextSetFont(c, font);
    CGContextSetFontSize(c, 22);
    CGContextShowGlyphsAtPoint(c, 4, 14, glyphs, 28);
    for (int y = 0; y < bh; y++) {
        char row[400];

        for (int x = 0; x < bw; x += 1)
            row[x] = pixels[(y * bw + x) * 4 + 3] > 128 ? '#' : (pixels[(y * bw + x) * 4 + 3] > 24 ? '+' : '.');
        row[bw] = 0;
        printf("%s\n", row);
    }
    return 0;
}

// ctbbox: what a text engine asks CoreText for a letter with a descender, and the glyph it draws into a bitmap sized from that
static int ctBox(void)
{
    char path[512];
    FILE *file;
    long length;
    void *bytes;
    CGFontRef font = NULL;
    UniChar chars[3] = { 'g', 'a', 'y' };

    snprintf(path, sizeof(path), "%s/DejaVuSans.ttf", fontDirectory);
    file = fopen(path, "rb");
    if (file == NULL)
        return 1;
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = malloc(length);
    if (fread(bytes, 1, length, file) == (size_t)length)
        font = CGFontCreateWithDataProvider(CGDataProviderCreateWithData(NULL, bytes, length, NULL));
    fclose(file);
    CTFontRef ct = CTFontCreateWithGraphicsFont(font, 13, NULL, NULL);
    CGGlyph glyphs[3];

    CTFontGetGlyphsForCharacters(ct, chars, glyphs, 3);
    printf("ascent %.2f descent %.2f leading %.2f\n", CTFontGetAscent(ct), CTFontGetDescent(ct), CTFontGetLeading(ct));
    for (int i = 0; i < 3; i++) {
        CGRect box;
        CGSize advance;
        int w, h;
        uint8_t *pixels;
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGContextRef c;
        CGPoint position;

        CTFontGetBoundingRectsForGlyphs(ct, kCTFontOrientationHorizontal, &glyphs[i], &box, 1);
        CTFontGetAdvancesForGlyphs(ct, kCTFontOrientationHorizontal, &glyphs[i], &advance, 1);
        printf("'%c' glyph %d box %.2f,%.2f %.2fx%.2f advance %.2f\n", chars[i], glyphs[i], box.origin.x, box.origin.y, box.size.width, box.size.height, advance.width);
        w = (int)ceil(box.size.width) + 4;
        h = (int)ceil(box.size.height) + 4;
        pixels = calloc(w * h, 4);
        c = CGBitmapContextCreate(pixels, w, h, 8, w * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
        CGContextSetRGBFillColor(c, 0, 0, 0, 1);
        if (getenv("O2TEST_FLIP") != NULL) {
            // a text engine that works in image space: y down by the CTM, the glyph kept upright by a flipped text matrix
            CGContextTranslateCTM(c, 0, h);
            CGContextScaleCTM(c, 1, -1);
            CGContextSetTextMatrix(c, CGAffineTransformMakeScale(1, -1));
            position = CGPointMake(2 - box.origin.x, -(2 + box.origin.y + box.size.height));
        } else
            position = CGPointMake(2 - box.origin.x, 2 - box.origin.y);
        CTFontDrawGlyphs(ct, &glyphs[i], &position, 1, c);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++)
                putchar(pixels[(y * w + x) * 4 + 3] > 128 ? '#' : (pixels[(y * w + x) * 4 + 3] > 24 ? '+' : '.'));
            putchar('\n');
        }
    }
    return 0;
}

// a sampling profile of the process: the instruction pointer every millisecond, printed as module and offset
#define PROFILE_SAMPLES 100000
static void *profileRip[PROFILE_SAMPLES];
static volatile int profileCount;

static void profileHandler(int sig, siginfo_t *info, void *context)
{
    ucontext_t *uc = context;

    (void)sig;
    (void)info;
    if (uc->uc_mcontext != NULL && profileCount < PROFILE_SAMPLES)
        profileRip[profileCount++] = (void *)uc->uc_mcontext->__ss.__rip;
}

static void profileStart(void)
{
    struct sigaction action;
    struct itimerval timer = { { 0, 1000 }, { 0, 1000 } };

    memset(&action, 0, sizeof(action));
    action.sa_sigaction = profileHandler;
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &action, NULL);
    setitimer(ITIMER_PROF, &timer, NULL);
}

static void profileReport(void)
{
    struct itimerval off = { { 0, 0 }, { 0, 0 } };

    setitimer(ITIMER_PROF, &off, NULL);
    printf("profile: %d samples\n", profileCount);
    for (int i = 0; i < profileCount; i++) {
        Dl_info info;

        if (dladdr(profileRip[i], &info) && info.dli_fname)
            printf("sample %s %lx\n", strrchr(info.dli_fname, '/') ? strrchr(info.dli_fname, '/') + 1 : info.dli_fname, (unsigned long)((char *)profileRip[i] - (char *)info.dli_fbase));
    }
}

// where a path op's time goes: the same shape filled and stroked, rect and ellipse, small and large
static int pathBench(void)
{
    CGContextRef c = makeContext();
    struct { const char *name; int ellipse, stroke; double w, h; } cases[] = {
        { "fill rect 100x28", 0, 0, 100, 28 }, { "fill ellipse 100x28", 1, 0, 100, 28 }, { "stroke rect 100x28", 0, 1, 100, 28 },
        { "stroke ellipse 100x28", 1, 1, 100, 28 }, { "fill ellipse 300x200", 1, 0, 300, 200 }, { "stroke ellipse 300x200", 1, 1, 300, 200 },
    };

    CGContextSetRGBFillColor(c, 0.3, 0.5, 0.8, 1);
    CGContextSetRGBStrokeColor(c, 0.1, 0.1, 0.1, 1);
    CGContextSetLineWidth(c, 1);
    if (getenv("O2TEST_PROFILE"))
        profileStart();
    for (int k = 0; k < 6; k++) {
        if (getenv("O2TEST_ONLY") && k != atoi(getenv("O2TEST_ONLY")))
            continue;
        double t0 = now();
        int n = 300;

        for (int i = 0; i < n; i++) {
            CGRect r = CGRectMake(5 + (i % 3), 5, cases[k].w, cases[k].h);

            CGContextBeginPath(c);
            if (cases[k].ellipse)
                CGContextAddEllipseInRect(c, r);
            else
                CGContextAddRect(c, r);
            CGContextDrawPath(c, cases[k].stroke ? kCGPathStroke : kCGPathFill);
        }
        printf("pathbench %-24s %.1f us each\n", cases[k].name, (now() - t0) * 1000.0 / n);
    }
    if (getenv("O2TEST_PROFILE"))
        profileReport();
    return 0;
}

// groundtruth: the shapes of gt_shapes.h as hex, to compare with the same shapes drawn by Quartz
static int groundTruth(void)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    uint8_t *pixels = calloc(GW * GH, 4);
    CGContextRef c = CGBitmapContextCreate(pixels, GW, GH, 8, GW * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);

    gtDraw(c);
    for (int i = 0; i < GW * GH; i++)
        printf("%02x%02x%02x%02x\n", pixels[i * 4], pixels[i * 4 + 1], pixels[i * 4 + 2], pixels[i * 4 + 3]);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "probe") == 0)
        return probe();
    if (argc > 1 && strcmp(argv[1], "ctbbox") == 0) {
        static char dir[512];

        snprintf(dir, sizeof(dir), "%s", argv[0]);
        *strrchr(dir, '/') = 0;
        fontDirectory = dir;
        return ctBox();
    }
    if (argc > 1 && strcmp(argv[1], "groundtruth") == 0)
        return groundTruth();
    if (argc > 1 && strcmp(argv[1], "pathbench") == 0)
        return pathBench();
    if (argc > 1 && strcmp(argv[1], "glyphdump") == 0) {
        static char dir[512];

        snprintf(dir, sizeof(dir), "%s", argv[0]);
        *strrchr(dir, '/') = 0;
        fontDirectory = dir;
        return glyphDump();
    }
    if (argc > 1 && strcmp(argv[1], "bench") == 0) {
        static char dir[512];

        snprintf(dir, sizeof(dir), "%s", argv[0]);
        *strrchr(dir, '/') = 0;
        fontDirectory = dir;
        bench();
        return 0;
    }
    if (argc > 3 && strcmp(argv[1], "benchpart") == 0) {
        static char dir[512];

        snprintf(dir, sizeof(dir), "%s", argv[0]);
        *strrchr(dir, '/') = 0;
        fontDirectory = dir;
        return benchPart(argv[2], strcmp(argv[3], "present") == 0);
    }
    if (argc > 3 && strcmp(argv[1], "mini") == 0)
        return mini(atoi(argv[2]), atoi(argv[3]));
    int quick = argc > 1 && strcmp(argv[1], "quick") == 0;
    static char directory[512];

    if (argc > 0 && strrchr(argv[0], '/') != NULL) {
        snprintf(directory, sizeof(directory), "%s", argv[0]);
        *strrchr(directory, '/') = 0;
        fontDirectory = directory;
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    for (int round = 0; round < (quick ? 2 : 6); round++) {
        rectScenario("rect integral", 1, 0, 0, 8);
        rectScenario("rect integral clip", 1, 0, 1, 8);
        rectScenario("rect integral translate", 1, 1, 1, 8);
        rectScenario("rect integral flipped", 1, 2, 1, 8);
        rectScenario("rect integral scale 2", 1, 3, 0, 8);
        rectScenario("rect fractional", 0, 0, 0, 8);
        rectScenario("rect single", 1, 0, 0, 1);
        rectArrayScenario();
    }
    for (int seed = 1; seed <= 8; seed++)
        residencyScenario(seed, quick ? 30 : 120);
    for (int seed = 1; seed <= 4; seed++)
        scrollScenario(seed, quick ? 20 : 60);
    for (int seed = 1; seed <= 6; seed++)
        imageScenario(seed, quick ? 30 : 90);
    for (int seed = 1; seed <= 6; seed++)
        glyphScenario(seed, quick ? 40 : 120);
    for (int seed = 1; seed <= 6; seed++)
        gradientScenario(seed, quick ? 12 : 40);
    for (int seed = 1; seed <= 4; seed++)
        radialScenario(seed, quick ? 10 : 30);
    textMatrixScenario();
    coreTextScenario();
    clipMaskScenario();
    shadowScenario();
    shadowBackendScenario();
    blurMatchScenario();
    edgeQualityScenario();
    for (int seed = 1; seed <= 4; seed++)
        pathScenario(seed, quick ? 24 : 80);
    bigPathScenario();
    speed();
    nativeFormat = 1;
    printf("info window format (BGRA premultiplied first)\n");
    for (int i = 0; i < 2; i++) {
        rectScenario("rect integral native", 1, 0, 1, 8);
        rectScenario("rect integral native flip", 1, 2, 1, 8);
    }
    speed();
    printf("o2test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
