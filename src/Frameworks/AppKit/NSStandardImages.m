// NSStandardImages.m - the system images no theme or bundle file provides, drawn from shapes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import <AppKit/NSModernAppKit.h>
#include <math.h>

typedef void (*PDDraw)(NSRect r);

static void fillOval(CGFloat x, CGFloat y, CGFloat w, CGFloat h)
{
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x, y, w, h)] fill];
}

static void strokeLines(const CGFloat *points, int count, CGFloat width, BOOL close)
{
    NSBezierPath *path = [NSBezierPath bezierPath];

    [path moveToPoint:NSMakePoint(points[0], points[1])];
    for (int i = 1; i < count; i++)
        [path lineToPoint:NSMakePoint(points[i * 2], points[i * 2 + 1])];
    if (close)
        [path closePath];
    [path setLineWidth:width];
    [path stroke];
}

static void fillShape(const CGFloat *points, int count)
{
    NSBezierPath *path = [NSBezierPath bezierPath];

    [path moveToPoint:NSMakePoint(points[0], points[1])];
    for (int i = 1; i < count; i++)
        [path lineToPoint:NSMakePoint(points[i * 2], points[i * 2 + 1])];
    [path closePath];
    [path fill];
}

// the small round indicators, 12 points as the text beside them
static void drawStatus(NSColor *color)
{
    [color set];
    fillOval(1, 1, 10, 10);
    [[NSColor colorWithCalibratedWhite:0 alpha:0.25] set];
    NSBezierPath *rim = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(1.5, 1.5, 9, 9)];
    [rim setLineWidth:1];
    [rim stroke];
}

static void statusAvailable(NSRect r) { drawStatus([NSColor colorWithCalibratedRed:0.25 green:0.76 blue:0.29 alpha:1]); }
static void statusPartial(NSRect r) { drawStatus([NSColor colorWithCalibratedRed:0.97 green:0.76 blue:0.18 alpha:1]); }
static void statusUnavailable(NSRect r) { drawStatus([NSColor colorWithCalibratedRed:0.93 green:0.32 blue:0.29 alpha:1]); }
static void statusNone(NSRect r) { drawStatus([NSColor colorWithCalibratedWhite:0.75 alpha:0.35]); }

static void checkMark(NSRect r)
{
    static const CGFloat p[] = { 1.5, 5, 4, 2, 8.5, 9 };
    strokeLines(p, 3, 1.6, NO);
}

static void listView(NSRect r)
{
    for (int i = 0; i < 4; i++)
        NSRectFill(NSMakeRect(1, 1 + i * 3, 12, 1.5));
}

static void iconView(NSRect r)
{
    for (int i = 0; i < 4; i++)
        NSRectFill(NSMakeRect(1 + (i % 2) * 7, 1 + (i / 2) * 6, 5, 4));
}

static void columnView(NSRect r)
{
    [NSBezierPath setDefaultLineWidth:1];
    [NSBezierPath strokeRect:NSMakeRect(1.5, 1.5, 11, 8)];
    NSRectFill(NSMakeRect(5, 1.5, 1, 8));
    NSRectFill(NSMakeRect(8.5, 1.5, 1, 8));
}

static void flowView(NSRect r)
{
    NSRectFill(NSMakeRect(4, 2, 6, 7));
    NSRectFill(NSMakeRect(1.5, 3, 1.5, 5));
    NSRectFill(NSMakeRect(11, 3, 1.5, 5));
}

static void home(NSRect r)
{
    static const CGFloat roof[] = { 0.5, 6, 7, 12, 13.5, 6 };
    fillShape(roof, 3);
    NSRectFill(NSMakeRect(2.5, 1, 3, 5.5));
    NSRectFill(NSMakeRect(8.5, 1, 3, 5.5));
    NSRectFill(NSMakeRect(5.5, 4.5, 3, 2));
}

static void leftTriangle(NSRect r)
{
    static const CGFloat p[] = { 8, 1, 8, 9, 2, 5 };
    fillShape(p, 3);
}

static void rightTriangle(NSRect r)
{
    static const CGFloat p[] = { 2, 1, 2, 9, 8, 5 };
    fillShape(p, 3);
}

static void slideshow(NSRect r)
{
    static const CGFloat p[] = { 5.5, 3, 5.5, 8, 9.5, 5.5 };
    [NSBezierPath strokeRect:NSMakeRect(1.5, 1.5, 11, 8)];
    fillShape(p, 3);
}

static void reveal(NSRect r)
{
    static const CGFloat arrow[] = { 4, 7, 6.5, 4.5, 4, 2 };
    fillOval(0.5, 0.5, 11, 11);
    [[NSColor whiteColor] set];
    CGContextTranslateCTM([[NSGraphicsContext currentContext] graphicsPort], 0.8, 1.5);
    strokeLines(arrow, 3, 1.6, NO);
}

static void preview(NSRect r)
{
    NSBezierPath *eye = [NSBezierPath bezierPath];

    [eye moveToPoint:NSMakePoint(1, 5)];
    [eye curveToPoint:NSMakePoint(15, 5) controlPoint1:NSMakePoint(5, 11) controlPoint2:NSMakePoint(11, 11)];
    [eye curveToPoint:NSMakePoint(1, 5) controlPoint1:NSMakePoint(11, -1) controlPoint2:NSMakePoint(5, -1)];
    [eye setLineWidth:1.2];
    [eye stroke];
    fillOval(6, 3, 4, 4);
}

static void share(NSRect r)
{
    static const CGFloat box[] = { 4, 8, 1.5, 8, 1.5, 1, 10.5, 1, 10.5, 8, 8, 8 };
    static const CGFloat stem[] = { 6, 4, 6, 13 };
    static const CGFloat head[] = { 3.5, 10.5, 6, 13, 8.5, 10.5 };
    strokeLines(box, 6, 1.2, NO);
    strokeLines(stem, 2, 1.2, NO);
    strokeLines(head, 3, 1.2, NO);
}

static void mixed(NSRect r)
{
    NSRectFill(NSMakeRect(1.5, 4.2, 7, 1.6));
}

// a colour wheel in sectors
static void colorPanel(NSRect r)
{
    for (int i = 0; i < 24; i++) {
        NSBezierPath *sector = [NSBezierPath bezierPath];

        [sector moveToPoint:NSMakePoint(16, 16)];
        [sector appendBezierPathWithArcWithCenter:NSMakePoint(16, 16) radius:14 startAngle:i * 15 endAngle:(i + 1) * 15 + 0.5];
        [sector closePath];
        [[NSColor colorWithCalibratedHue:i / 24.0 saturation:0.8 brightness:0.95 alpha:1] set];
        [sector fill];
    }
    [[NSColor whiteColor] set];
    fillOval(12, 12, 8, 8);
    [[NSColor colorWithCalibratedWhite:0 alpha:0.35] set];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(2.5, 2.5, 27, 27)] stroke];
}

static void fontPanel(NSRect r)
{
    NSFont *font = [NSFont fontWithName:@"Times" size:27] ?: [NSFont userFontOfSize:27];
    NSDictionary *attributes = @{ NSFontAttributeName : font, NSForegroundColorAttributeName : [NSColor colorWithCalibratedWhite:0.2 alpha:1] };
    NSSize size = [@"A" sizeWithAttributes:attributes];

    [@"A" drawAtPoint:NSMakePoint(16 - size.width / 2, 16 - size.height / 2) withAttributes:attributes];
}

static void person(CGFloat x, CGFloat y, CGFloat scale, NSColor *color)
{
    NSBezierPath *body = [NSBezierPath bezierPath];

    [color set];
    fillOval(x + 5 * scale, y + 11 * scale, 10 * scale, 11 * scale);
    [body appendBezierPathWithRoundedRect:NSMakeRect(x, y, 20 * scale, 10 * scale) xRadius:5 * scale yRadius:5 * scale];
    [body fill];
}

static void userAccounts(NSRect r)
{
    person(11, 6, 0.95, [NSColor colorWithCalibratedRed:0.55 green:0.62 blue:0.72 alpha:1]);
    person(2, 3, 0.95, [NSColor colorWithCalibratedRed:0.28 green:0.42 blue:0.62 alpha:1]);
}

static void userGuest(NSRect r)
{
    person(4, 3, 1.2, [NSColor colorWithCalibratedWhite:0.6 alpha:1]);
}

static const struct {
    const char *name;
    CGFloat width, height;
    PDDraw draw;
} PDStandardImages[] = {
    { "NSStatusAvailable", 12, 12, statusAvailable },
    { "NSStatusPartiallyAvailable", 12, 12, statusPartial },
    { "NSStatusUnavailable", 12, 12, statusUnavailable },
    { "NSStatusNone", 12, 12, statusNone },
    { "NSMenuOnStateTemplate", 10, 10, checkMark },
    { "NSMenuMixedStateTemplate", 10, 10, mixed },
    { "NSListViewTemplate", 14, 13, listView },
    { "NSIconViewTemplate", 14, 12, iconView },
    { "NSColumnViewTemplate", 14, 11, columnView },
    { "NSFlowViewTemplate", 14, 11, flowView },
    { "NSHomeTemplate", 14, 13, home },
    { "NSLeftFacingTriangleTemplate", 10, 10, leftTriangle },
    { "NSRightFacingTriangleTemplate", 10, 10, rightTriangle },
    { "NSGoBackTemplate", 10, 10, leftTriangle },
    { "NSGoForwardTemplate", 10, 10, rightTriangle },
    { "NSSlideshowTemplate", 14, 11, slideshow },
    { "NSRevealFreestandingTemplate", 12, 12, reveal },
    { "NSFollowLinkFreestandingTemplate", 12, 12, reveal },
    { "NSQuickLookTemplate", 16, 11, preview },
    { "NSShareTemplate", 12, 14, share },
    { "NSColorPanel", 32, 32, colorPanel },
    { "NSFontPanel", 32, 32, fontPanel },
    { "NSUserAccounts", 32, 32, userAccounts },
    { "NSUserGroup", 32, 32, userAccounts },
    { "NSEveryone", 32, 32, userAccounts },
    { "NSUserGuest", 32, 32, userGuest },
};

__attribute__((visibility("hidden"))) NSImage *PDStandardImageNamed(NSString *name)
{
    const char *wanted = [name UTF8String];

    if (wanted == NULL)
        return nil;
    for (size_t i = 0; i < sizeof(PDStandardImages) / sizeof(PDStandardImages[0]); i++) {
        if (strcmp(PDStandardImages[i].name, wanted) != 0)
            continue;
        PDDraw draw = PDStandardImages[i].draw;
        NSImage *image = [NSImage imageWithSize:NSMakeSize(PDStandardImages[i].width, PDStandardImages[i].height) flipped:NO
                                 drawingHandler:^BOOL(NSRect r) {
                                     [[NSColor blackColor] set];
                                     draw(r);
                                     return YES;
                                 }];
        [image setTemplate:[name hasSuffix:@"Template"]];
        [image setName:name];
        return image;
    }
    return nil;
}
