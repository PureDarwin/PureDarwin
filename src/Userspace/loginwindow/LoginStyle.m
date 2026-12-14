// LoginStyle.m - the login screen's look, shared by loginwindow and SecurityAgent
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "LoginStyle.h"
#include <stdlib.h>
#include <string.h>

NSColor *LWRGBA(int r, int g, int b, CGFloat a)
{
    return [NSColor colorWithCalibratedRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:a];
}

NSColor *LWWhite(CGFloat a)
{
    return [NSColor colorWithCalibratedWhite:1 alpha:a];
}

NSFont *LWFont(NSString *name, CGFloat size)
{
    return [NSFont fontWithName:name size:size] ?: [NSFont systemFontOfSize:size];
}

NSShadow *LWTextShadow(CGFloat blur, CGFloat alpha)
{
    NSShadow *s = [[[NSShadow alloc] init] autorelease];

    [s setShadowOffset:NSMakeSize(0, -1)];
    [s setShadowBlurRadius:blur];
    [s setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:alpha]];
    return s;
}

NSColor *LWAccentColor(id value)
{
    static const struct { int value; int r, g, b; } accents[] = {
        { 4, 0x2f, 0x6f, 0xdb }, { 5, 0x9b, 0x4f, 0xd1 }, { 6, 0xe0, 0x45, 0x7b }, { 0, 0xe5, 0x48, 0x3f },
        { 1, 0xf0, 0x8a, 0x24 }, { 2, 0xf2, 0xc2, 0x30 }, { 3, 0x4c, 0xae, 0x4f }, { -1, 0x8c, 0x8c, 0x8c },
    };
    int v = value != nil && [value respondsToSelector:@selector(intValue)] ? [value intValue] : 4;

    for (unsigned i = 0; i < sizeof(accents) / sizeof(accents[0]); i++) {
        if (accents[i].value == v)
            return LWRGBA(accents[i].r, accents[i].g, accents[i].b, 1);
    }
    return LWRGBA(0x2f, 0x6f, 0xdb, 1);
}

NSString *LWInitials(NSString *name)
{
    NSArray *words = [[name stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]]
                      componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    NSMutableArray *parts = [NSMutableArray array];
    NSString *first, *last;

    for (NSString *w in words) {
        if ([w length] > 0)
            [parts addObject:w];
    }
    if ([parts count] == 0)
        return @"?";
    first = [[parts[0] substringToIndex:1] uppercaseString];
    if ([parts count] == 1)
        return first;
    last = [[[parts lastObject] substringToIndex:1] uppercaseString];
    return [first stringByAppendingString:last];
}

// one horizontal box blur pass over premultiplied rgba rows, a running sum keeps it linear in the radius
static void boxRows(unsigned char *px, int w, int h, int stride, int r, unsigned char *tmp)
{
    for (int y = 0; y < h; y++) {
        unsigned char *row = px + (size_t)y * stride;
        int sum[4] = { 0, 0, 0, 0 }, n = 2 * r + 1;

        for (int i = -r; i <= r; i++) {
            int x = i < 0 ? 0 : i >= w ? w - 1 : i;
            for (int c = 0; c < 4; c++)
                sum[c] += row[x * 4 + c];
        }
        for (int x = 0; x < w; x++) {
            int out = x + r + 1 >= w ? w - 1 : x + r + 1, in = x - r < 0 ? 0 : x - r;

            for (int c = 0; c < 4; c++) {
                tmp[x * 4 + c] = (unsigned char)(sum[c] / n);
                sum[c] += row[out * 4 + c] - row[in * 4 + c];
            }
        }
        memcpy(row, tmp, (size_t)w * 4);
    }
}

// the same pass down the columns, through a transposed copy so it reuses the row code
static void boxColumns(unsigned char *px, int w, int h, int stride, int r)
{
    unsigned char *t = malloc((size_t)w * h * 4), *line = malloc((size_t)h * 4);

    if (t == NULL || line == NULL) {
        free(t);
        free(line);
        return;
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            memcpy(t + ((size_t)x * h + y) * 4, px + (size_t)y * stride + x * 4, 4);
    boxRows(t, h, w, h * 4, r, line);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            memcpy(px + (size_t)y * stride + x * 4, t + ((size_t)x * h + y) * 4, 4);
    free(t);
    free(line);
}

// three box passes approach the demo's 28px gaussian at half size
NSImage *LWFrosted(NSImage *picture, int w, int h)
{
    NSSize size = [picture size];
    NSBitmapImageRep *rep;
    NSImage *image;
    unsigned char *tmp;
    CGFloat scale;
    NSRect from;

    if (picture == nil || size.width <= 0 || size.height <= 0)
        return nil;
    w = MAX(64, w);
    h = MAX(40, h);
    rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w pixelsHigh:h bitsPerSample:8 samplesPerPixel:4
                                                     hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
                                                  bytesPerRow:w * 4 bitsPerPixel:32] autorelease];
    scale = MAX(w / size.width, h / size.height);
    from.size = NSMakeSize(w / scale, h / scale);
    from.origin = NSMakePoint((size.width - from.size.width) / 2, (size.height - from.size.height) / 2);
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [picture drawInRect:NSMakeRect(0, 0, w, h) fromRect:from operation:NSCompositeCopy fraction:1];
    [[NSGraphicsContext currentContext] flushGraphics];
    [NSGraphicsContext restoreGraphicsState];

    tmp = malloc((size_t)MAX(w, h) * 4);
    if (tmp != NULL) {
        for (int pass = 0; pass < 3; pass++) {
            boxRows([rep bitmapData], w, h, (int)[rep bytesPerRow], 8, tmp);
            boxColumns([rep bitmapData], w, h, (int)[rep bytesPerRow], 8);
        }
        free(tmp);
    }
    image = [[[NSImage alloc] initWithSize:NSMakeSize(w, h)] autorelease];
    [image addRepresentation:rep];
    return image;
}

void LWDrawFace(NSRect r, NSImage *photo, NSString *name, CGFloat alpha)
{
    NSBezierPath *circle = [NSBezierPath bezierPathWithOvalInRect:r];
    NSShadow *s = [[[NSShadow alloc] init] autorelease];

    // 0 6px 22px at 25% under the photo, then a 2px ring at 35% white
    [NSGraphicsContext saveGraphicsState];
    [s setShadowOffset:NSMakeSize(0, -6)];
    [s setShadowBlurRadius:22];
    [s setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:.25 * alpha]];
    [s set];
    [LWRGBA(0xd9, 0x77, 0x5a, alpha) setFill];
    [circle fill];
    [NSGraphicsContext restoreGraphicsState];

    [NSGraphicsContext saveGraphicsState];
    [circle addClip];
    if (photo != nil) {
        NSSize size = [photo size];
        CGFloat scale = MAX(NSWidth(r) / size.width, NSHeight(r) / size.height);
        NSRect from = NSMakeRect(0, 0, NSWidth(r) / scale, NSHeight(r) / scale);

        from.origin = NSMakePoint((size.width - from.size.width) / 2, (size.height - from.size.height) / 2);
        [photo drawInRect:r fromRect:from operation:NSCompositeSourceOver fraction:alpha respectFlipped:YES hints:nil];
    } else {
        // 34 pt letters on the 88 pt face, in proportion on smaller ones
        NSDictionary *a = @{ NSFontAttributeName: LWFont(@"Inter-SemiBold", floor(NSWidth(r) * 34 / 88)),
                             NSForegroundColorAttributeName: LWWhite(alpha) };
        NSString *letters = LWInitials(name);
        NSSize ls = [letters sizeWithAttributes:a];

        [letters drawAtPoint:NSMakePoint(floor(NSMidX(r) - ls.width / 2), floor(NSMidY(r) - ls.height / 2)) withAttributes:a];
    }
    [NSGraphicsContext restoreGraphicsState];
    [LWWhite(.35 * alpha) setStroke];
    [circle setLineWidth:2];
    [circle stroke];
}

void LWGlass(NSBezierPath *path, BOOL dark)
{
    [(dark ? LWWhite(.13) : LWWhite(.2)) setFill];
    [path fill];
    [(dark ? LWWhite(.2) : LWWhite(.32)) setStroke];
    [path setLineWidth:.5];
    [path stroke];
}

void LWDrawField(NSRect field, NSString *text, NSString *placeholder, BOOL secure, NSColor *ring, BOOL dark,
    CGFloat alpha, CGFloat right)
{
    CGFloat radius = NSHeight(field) / 2;
    NSBezierPath *pill = [NSBezierPath bezierPathWithRoundedRect:field xRadius:radius yRadius:radius];
    BOOL empty = [text length] == 0;

    LWGlass(pill, dark);
    if (ring != nil) {
        // the accent ring a field gets while it has focus, 3px at 55% just outside the pill
        NSBezierPath *r = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(field, -1.5, -1.5) xRadius:radius + 1.5 yRadius:radius + 1.5];

        [[ring colorWithAlphaComponent:.55 * alpha] setStroke];
        [r setLineWidth:3];
        [r stroke];
    }

    NSString *shown = empty ? (placeholder ?: @"") :
                      secure ? [@"" stringByPaddingToLength:[text length] withString:@"•" startingAtIndex:0] : text;
    NSDictionary *attrs = @{ NSFontAttributeName: LWFont(@"Inter-Regular", 14),
                             NSForegroundColorAttributeName: empty ? LWWhite(.78 * alpha) : LWWhite(alpha),
                             NSKernAttributeName: @(!empty && secure ? 1.1 : 0) };
    NSSize fs = [shown sizeWithAttributes:attrs];
    NSRect clip = NSMakeRect(NSMinX(field) + 14, NSMinY(field), NSWidth(field) - 14 - right, NSHeight(field));

    [NSGraphicsContext saveGraphicsState];
    NSRectClip(clip);
    // a long entry scrolls, the newest characters stay in view
    [shown drawAtPoint:NSMakePoint(MIN(NSMinX(clip), NSMaxX(clip) - fs.width), floor(NSMidY(field) - fs.height / 2)) withAttributes:attrs];
    [NSGraphicsContext restoreGraphicsState];
}

CGFloat LWShakeOffset(NSTimeInterval seconds)
{
    // the demo's keyframes: left at 15% and 55%, right at 35% and 75% of the shake
    static const CGFloat keys[][2] = { { 0, 0 }, { .15, -9 }, { .35, 9 }, { .55, -9 }, { .75, 9 }, { 1, 0 } };
    CGFloat t = seconds / LW_SHAKE_SECONDS;

    if (t <= 0 || t >= 1)
        return 0;
    for (int i = 0; i < 5; i++) {
        if (t >= keys[i][0] && t <= keys[i + 1][0])
            return keys[i][1] + (keys[i + 1][1] - keys[i][1]) * (t - keys[i][0]) / (keys[i + 1][0] - keys[i][0]);
    }
    return 0;
}
