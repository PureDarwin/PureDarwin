// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// dashstroke: dashed lines, rects, rounded rects and full circles stroked through CoreGraphics and NSBezierPath, with
// several patterns and phases, the ink of each checked against the pattern duty cycle. Prints every case with FAIL on a
// mismatch and a summary, exits 1 on a failure.
#import <AppKit/AppKit.h>
#include <math.h>
enum { W = 240, H = 240 };
static int fails, cases;
static void shape(CGContextRef c, int kind) {
    CGContextBeginPath(c);
    if (kind == 0) { CGContextMoveToPoint(c, 20, 120.5); CGContextAddLineToPoint(c, 220, 120.5); }
    else if (kind == 1) CGContextAddRect(c, CGRectMake(30.5, 30.5, 180, 180));
    else if (kind == 2) { CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(30.5, 30.5, 180, 180), 30, 30, NULL); CGContextAddPath(c, p); CGPathRelease(p); }
    else CGContextAddArc(c, 120, 120, 80, 0, 2 * M_PI, 0);
}
static NSBezierPath *nspath(int kind) {
    if (kind == 0) { NSBezierPath *p = [NSBezierPath bezierPath]; [p moveToPoint:NSMakePoint(20, 120.5)]; [p lineToPoint:NSMakePoint(220, 120.5)]; return p; }
    if (kind == 1) return [NSBezierPath bezierPathWithRect:NSMakeRect(30.5, 30.5, 180, 180)];
    if (kind == 2) return [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(30.5, 30.5, 180, 180) xRadius:30 yRadius:30];
    return [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(40, 40, 160, 160)];
}
// ink of one stroke, dashed or not, via CG (ns=0) or NSBezierPath (ns=1); runs = dash pieces along row 120 for the line
static double ink(int kind, const CGFloat *d, int n, CGFloat phase, int ns, int *runs) {
    unsigned char *px = calloc(W * H, 4);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(px, W, H, 8, W * 4, cs, kCGImageAlphaPremultipliedLast);
    CGContextSetRGBStrokeColor(c, 0, 0, 0, 1);
    CGContextSetShouldAntialias(c, 0);
    if (ns) {
        [NSGraphicsContext saveGraphicsState];
        [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithGraphicsPort:c flipped:NO]];
        NSBezierPath *p = nspath(kind);
        [p setLineWidth:2];
        if (n) [p setLineDash:d count:n phase:phase];
        [[NSColor blackColor] setStroke];
        [p stroke];
        [NSGraphicsContext restoreGraphicsState];
    } else {
        CGContextSetLineWidth(c, 2);
        CGContextSetLineDash(c, phase, n ? d : NULL, n);
        shape(c, kind);
        CGContextStrokePath(c);
    }
    long on = 0;
    for (int i = 0; i < W * H; i++) on += px[i * 4 + 3] > 127;
    if (runs) {
        int r = 0, prev = 0;
        // count the dash pieces on the row the line covers best
        int best = 0;
        for (int y = 118; y <= 122; y++) { r = 0; prev = 0; for (int x = 0; x < W; x++) { int v = px[(y * W + x) * 4 + 3] > 127; if (v && !prev) r++; prev = v; } if (r > best) best = r; }
        *runs = best;
    }
    CGContextRelease(c); CGColorSpaceRelease(cs); free(px);
    return on;
}
int main(int argc, char **argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        const char *names[] = { "line", "rect", "roundrect", "arc" };
        CGFloat pats[][4] = { { 10, 10 }, { 4, 12 }, { 20, 5 }, { 6, 3, 2, 3 } };
        int counts[] = { 2, 2, 2, 4 };
        CGFloat phases[] = { 0, 5, 17 };
        for (int ns = 0; ns < 2; ns++) for (int k = 0; k < 4; k++) {
            double solid = ink(k, NULL, 0, 0, ns, NULL);
            for (int p = 0; p < 4; p++) for (int f = 0; f < 3; f++) {
                CGFloat sum = 0, on = 0;
                for (int i = 0; i < counts[p]; i++) { sum += pats[p][i]; if (!(i & 1)) on += pats[p][i]; }
                int runs = 0;
                double got = ink(k, pats[p], counts[p], phases[f], ns, k == 0 ? &runs : NULL) / solid, want = on / sum;
                // aliased 2px strokes round every dash end out by up to a pixel, so the room grows with the dash count
                double ends = (counts[p] / 2) * 2.0 / sum;
                int ok = solid > 0 && fabs(got - want) < 0.03 + ends;
                if (k == 0) { int wr = (int)(200 / sum) * counts[p] / 2; ok = ok && abs(runs - wr) <= counts[p]; }
                cases++; if (!ok) fails++;
                printf("%s %-9s pat%d phase%-3.0f coverage %.2f want %.2f%s%s\n", ns ? "NS" : "CG", names[k], p, phases[f], got, want,
                       k == 0 ? [[NSString stringWithFormat:@" runs %d", runs] UTF8String] : "", ok ? "" : "  FAIL");
            }
        }
        printf("dashtest: %d of %d failed\n", fails, cases);
        return fails != 0;
    }
}
