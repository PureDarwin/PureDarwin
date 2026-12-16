// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// nsgradient: NSGradient linear, radial and point-to-point drawing into a bitmap, every checked pixel compared with the
// colour the documented geometry gives. Prints every case with FAIL on a mismatch and a summary, exits 1 on a failure.
#import <AppKit/AppKit.h>
#include <math.h>
enum { W = 120, H = 60 };
static int fails, cases;
static unsigned char px[W * H * 4];
static CGContextRef ctx;
static const CGFloat c0[4] = { 1.0, 0.5, 0.0, 1.0 }, c1[4] = { 0.0, 0.25, 1.0, 1.0 };

static void begin(void) {
    memset(px, 0, sizeof px);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    ctx = CGBitmapContextCreate(px, W, H, 8, W * 4, cs, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithGraphicsPort:ctx flipped:NO]];
}
static void end(void) { [NSGraphicsContext restoreGraphicsState]; CGContextRelease(ctx); }
static NSGradient *grad(void) {
    return [[[NSGradient alloc] initWithStartingColor:[NSColor colorWithDeviceRed:c0[0] green:c0[1] blue:c0[2] alpha:1]
                                         endingColor:[NSColor colorWithDeviceRed:c1[0] green:c1[1] blue:c1[2] alpha:1]] autorelease];
}
// check the pixel whose centre is at user point (x+0.5, y+0.5), t<0 means untouched (transparent)
static void check(const char *name, int x, int y, double t) {
    unsigned char *p = px + ((H - 1 - y) * W + x) * 4;
    int want[4];
    if (t < 0) { want[0] = want[1] = want[2] = want[3] = 0; }
    else { for (int i = 0; i < 3; i++) want[i] = (int)lround((c0[i] + (c1[i] - c0[i]) * t) * 255); want[3] = 255; }
    int ok = 1;
    for (int i = 0; i < 4; i++) if (abs(p[i] - want[i]) > 6) ok = 0;
    cases++; if (!ok) fails++;
    printf("%-34s (%3d,%2d) got %3d %3d %3d %3d want %3d %3d %3d %3d%s\n", name, x, y, p[0], p[1], p[2], p[3],
           want[0], want[1], want[2], want[3], ok ? "" : "  FAIL");
}
static double clamp01(double t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
// rect drawn at angle a: t at a point is its projection on the axis through the centre, scaled to the rect projection
static void angled(NSRect r, double a, int bezier) {
    begin();
    if (bezier) [grad() drawInBezierPath:[NSBezierPath bezierPathWithRect:r] angle:a];
    else [grad() drawInRect:r angle:a];
    end();
    double rad = a * M_PI / 180, ux = cos(rad), uy = sin(rad);
    double half = (r.size.width * fabs(ux) + r.size.height * fabs(uy)) / 2, cx = NSMidX(r), cy = NSMidY(r);
    int xs[] = { (int)NSMinX(r), (int)NSMaxX(r) - 1, (int)NSMidX(r), (int)NSMinX(r), (int)NSMaxX(r) - 1 };
    int ys[] = { (int)NSMinY(r), (int)NSMinY(r), (int)NSMidY(r), (int)NSMaxY(r) - 1, (int)NSMaxY(r) - 1 };
    char name[64];
    snprintf(name, sizeof name, "%s angle %g", bezier ? "bezier" : "rect", a);
    for (int i = 0; i < 5; i++) {
        double t = ((xs[i] + 0.5 - cx) * ux + (ys[i] + 0.5 - cy) * uy) / (2 * half) + 0.5;
        check(name, xs[i], ys[i], clamp01(t));
    }
    // just outside the rect stays clear
    if (NSMinX(r) > 0) check(name, (int)NSMinX(r) - 1, (int)NSMidY(r), -1);
    if (NSMaxY(r) < H) check(name, (int)NSMidX(r), (int)NSMaxY(r), -1);
}
int main(int argc, char **argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        double angles[] = { 0, 45, 90, -30, 180, 270, 330 };
        for (int i = 0; i < 7; i++) angled(NSMakeRect(0, 0, W, H), angles[i], 0);
        for (int i = 0; i < 7; i++) angled(NSMakeRect(10, 8, 90, 40), angles[i], 0);
        angled(NSMakeRect(10, 8, 90, 40), -30, 1);

        // point to point, no extend: only the band between the points is painted
        begin(); [grad() drawFromPoint:NSMakePoint(30, 0) toPoint:NSMakePoint(90, 0) options:0]; end();
        check("fromPoint no extend", 10, 30, -1); check("fromPoint no extend", 110, 30, -1);
        check("fromPoint no extend", 30, 30, 0.5 / 60); check("fromPoint no extend", 60, 30, 30.5 / 60);
        // with both extends the end colours carry on
        begin(); [grad() drawFromPoint:NSMakePoint(30, 0) toPoint:NSMakePoint(90, 0)
                               options:NSGradientDrawsBeforeStartingLocation | NSGradientDrawsAfterEndingLocation]; end();
        check("fromPoint extend", 5, 30, 0); check("fromPoint extend", 115, 30, 1); check("fromPoint extend", 60, 30, 30.5 / 60);

        // radial: start colour in the middle, end colour at the farthest corner
        begin(); [grad() drawInRect:NSMakeRect(0, 0, W, H) relativeCenterPosition:NSZeroPoint]; end();
        double rad = sqrt(60.0 * 60 + 30.0 * 30);
        check("radial centre", 60, 30, sqrt(0.5 * 0.5 * 2) / rad);
        check("radial corner", 0, 0, sqrt(59.5 * 59.5 + 29.5 * 29.5) / rad);
        check("radial edge", 119, 30, 59.5 / rad);

        // interpolatedColorAtLocation
        NSColor *m = [[grad() interpolatedColorAtLocation:0.25] colorUsingColorSpaceName:NSDeviceRGBColorSpace];
        CGFloat comp[4]; [m getComponents:comp];
        int ok = 1;
        for (int i = 0; i < 3; i++) if (fabs(comp[i] - (c0[i] + (c1[i] - c0[i]) * 0.25)) > 0.002) ok = 0;
        if (fabs(comp[3] - 1) > 0.002) ok = 0;
        cases++; if (!ok) fails++;
        printf("interpolatedColorAtLocation 0.25 got %.3f %.3f %.3f %.3f%s\n", comp[0], comp[1], comp[2], comp[3], ok ? "" : "  FAIL");

        printf("nsgradient: %d of %d failed\n", fails, cases);
        return fails != 0;
    }
}
