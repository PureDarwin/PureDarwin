/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSGeometry.h>
#import <Foundation/NSString.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSException.h>
#include <math.h>
#include <stdio.h>
#include <stddef.h>

const NSPoint NSZeroPoint = { 0, 0 };
const NSSize NSZeroSize = { 0, 0 };
const NSRect NSZeroRect = { { 0, 0 }, { 0, 0 } };

NSRect NSIntersectionRect(NSRect a, NSRect b) {
    NSRect result;
    return _NSRectIntersection(a, b, &result) ? result : NSZeroRect;
}

NSRect NSUnionRect(NSRect a, NSRect b) {
    if (NSIsEmptyRect(a)) {
        return NSIsEmptyRect(b) ? NSZeroRect : b;
    }
    if (NSIsEmptyRect(b)) {
        return a;
    }

    CGFloat minX = NSMinX(a) < NSMinX(b) ? NSMinX(a) : NSMinX(b);
    CGFloat minY = NSMinY(a) < NSMinY(b) ? NSMinY(a) : NSMinY(b);
    CGFloat maxX = NSMaxX(a) > NSMaxX(b) ? NSMaxX(a) : NSMaxX(b);
    CGFloat maxY = NSMaxY(a) > NSMaxY(b) ? NSMaxY(a) : NSMaxY(b);

    return NSMakeRect(minX, minY, maxX - minX, maxY - minY);
}

NSRect NSInsetRect(NSRect r, CGFloat dx, CGFloat dy) {
    return NSMakeRect(r.origin.x + dx, r.origin.y + dy,
                      r.size.width - 2 * dx, r.size.height - 2 * dy);
}

NSRect NSOffsetRect(NSRect r, CGFloat dx, CGFloat dy) {
    return NSMakeRect(r.origin.x + dx, r.origin.y + dy, r.size.width, r.size.height);
}

NSRect NSIntegralRect(NSRect r) {
    if (NSIsEmptyRect(r)) {
        return NSZeroRect;
    }

    CGFloat minX = floor(NSMinX(r));
    CGFloat minY = floor(NSMinY(r));
    return NSMakeRect(minX, minY, ceil(NSMaxX(r)) - minX, ceil(NSMaxY(r)) - minY);
}

// VALUE as a whole number, CHOICE is what alignment() returns
static CGFloat aligned(CGFloat value, int choice, BOOL inwardIsUp, BOOL halfGoesDown) {
    if (choice == 2)
        return halfGoesDown ? ceil(value - 0.5) : floor(value + 0.5);
    return (choice == 0) == inwardIsUp ? ceil(value) : floor(value);
}

// 0 inward, 1 outward, 2 nearest, -1 when the edge is not aligned
static int alignment(NSAlignmentOptions options, int bit) {
    int choice = -1;

    for (int i = 0; i < 3; i++) {
        if ((options >> (bit + 8 * i)) & 1) {
            if (choice >= 0)
                [NSException raise:NSInvalidArgumentException format:@"NSIntegralRectWithOptions: inconsistent alignment options 0x%llx", options];
            choice = i;
        }
    }
    return choice;
}

static void alignAxis(CGFloat *origin, CGFloat *size, int low, int high, int length, BOOL flipped, NSAlignmentOptions options) {
    CGFloat first = *origin, last = *origin + *size;

    if ((low >= 0) + (high >= 0) + (length >= 0) != 2)
        [NSException raise:NSInvalidArgumentException format:@"NSIntegralRectWithOptions: inconsistent alignment options 0x%llx", options];
    if (low >= 0)
        first = aligned(first, low, YES, flipped);
    if (high >= 0)
        last = aligned(last, high, NO, flipped);
    if (length >= 0) {
        CGFloat whole = aligned(*size, length, NO, NO);

        if (low >= 0)
            last = first + whole;
        else
            first = last - whole;
    }
    *origin = first;
    *size = last > first ? last - first : 0;
}

NSRect NSIntegralRectWithOptions(NSRect r, NSAlignmentOptions options) {
    // a rectangle with a negative size is the same area named from its other corner
    if (r.size.width < 0)
        r = NSMakeRect(r.origin.x + r.size.width, r.origin.y, -r.size.width, r.size.height);
    if (r.size.height < 0)
        r = NSMakeRect(r.origin.x, r.origin.y + r.size.height, r.size.width, -r.size.height);
    alignAxis(&r.origin.x, &r.size.width, alignment(options, 0), alignment(options, 2), alignment(options, 4), NO, options);
    alignAxis(&r.origin.y, &r.size.height, alignment(options, 1), alignment(options, 3), alignment(options, 5), (options & NSAlignRectFlipped) != 0, options);
    return r;
}

void NSDivideRect(NSRect r, NSRect *slice, NSRect *remainder, CGFloat amount, NSRectEdge edge) {
    NSRect localSlice, localRemainder;

    if (slice == NULL) {
        slice = &localSlice;
    }
    if (remainder == NULL) {
        remainder = &localRemainder;
    }

    if (NSIsEmptyRect(r)) {
        *slice = NSZeroRect;
        *remainder = NSZeroRect;
        return;
    }

    switch (edge) {
        case NSRectEdgeMinX:
            if (amount > r.size.width) {
                amount = r.size.width;
            }
            *slice = NSMakeRect(NSMinX(r), NSMinY(r), amount, r.size.height);
            *remainder = NSMakeRect(NSMinX(r) + amount, NSMinY(r),
                                    r.size.width - amount, r.size.height);
            break;

        case NSRectEdgeMinY:
            if (amount > r.size.height) {
                amount = r.size.height;
            }
            *slice = NSMakeRect(NSMinX(r), NSMinY(r), r.size.width, amount);
            *remainder = NSMakeRect(NSMinX(r), NSMinY(r) + amount,
                                    r.size.width, r.size.height - amount);
            break;

        case NSRectEdgeMaxX:
            if (amount > r.size.width) {
                amount = r.size.width;
            }
            *slice = NSMakeRect(NSMaxX(r) - amount, NSMinY(r), amount, r.size.height);
            *remainder = NSMakeRect(NSMinX(r), NSMinY(r),
                                    r.size.width - amount, r.size.height);
            break;

        case NSRectEdgeMaxY:
            if (amount > r.size.height) {
                amount = r.size.height;
            }
            *slice = NSMakeRect(NSMinX(r), NSMaxY(r) - amount, r.size.width, amount);
            *remainder = NSMakeRect(NSMinX(r), NSMinY(r),
                                    r.size.width, r.size.height - amount);
            break;
    }
}

BOOL NSMouseInRect(NSPoint point, NSRect rect, BOOL flipped) {
    if (flipped) {
        return point.x >= NSMinX(rect) && point.y >= NSMinY(rect) &&
               point.x < NSMaxX(rect) && point.y < NSMaxY(rect);
    }
    return point.x >= NSMinX(rect) && point.y > NSMinY(rect) &&
           point.x < NSMaxX(rect) && point.y <= NSMaxY(rect);
}

NSString *NSStringFromPoint(NSPoint point) {
    return [NSString stringWithFormat:@"{%g, %g}", (double)point.x, (double)point.y];
}

NSString *NSStringFromSize(NSSize size) {
    return [NSString stringWithFormat:@"{%g, %g}", (double)size.width, (double)size.height];
}

NSString *NSStringFromRect(NSRect rect) {
    return [NSString stringWithFormat:@"{{%g, %g}, {%g, %g}}",
            (double)rect.origin.x, (double)rect.origin.y,
            (double)rect.size.width, (double)rect.size.height];
}

/* The string forms are "{a, b}" and "{{a, b}, {c, d}}"; sscanf over the UTF-8
 * form is enough because every field is a plain number. */
NSPoint NSPointFromString(NSString *string) {
    NSPoint result = NSMakePoint(0, 0);
    double x = 0, y = 0;

    if (string != nil && sscanf([string UTF8String], "{%lf, %lf}", &x, &y) == 2) {
        result = NSMakePoint((CGFloat)x, (CGFloat)y);
    }
    return result;
}

NSSize NSSizeFromString(NSString *string) {
    NSSize result = NSMakeSize(0, 0);
    double w = 0, h = 0;

    if (string != nil && sscanf([string UTF8String], "{%lf, %lf}", &w, &h) == 2) {
        result = NSMakeSize((CGFloat)w, (CGFloat)h);
    }
    return result;
}

NSRect NSRectFromString(NSString *string) {
    NSRect result = NSMakeRect(0, 0, 0, 0);
    double x = 0, y = 0, w = 0, h = 0;

    if (string != nil &&
        sscanf([string UTF8String], "{{%lf, %lf}, {%lf, %lf}}", &x, &y, &w, &h) == 4) {
        result = NSMakeRect((CGFloat)x, (CGFloat)y, (CGFloat)w, (CGFloat)h);
    }
    return result;
}

@implementation NSCoder (NSGeometryKeyedCoding)

- (void)encodePoint:(NSPoint)point forKey:(NSString *)key {
    [self encodeObject:NSStringFromPoint(point) forKey:key];
}

- (void)encodeSize:(NSSize)size forKey:(NSString *)key {
    [self encodeObject:NSStringFromSize(size) forKey:key];
}

- (void)encodeRect:(NSRect)rect forKey:(NSString *)key {
    [self encodeObject:NSStringFromRect(rect) forKey:key];
}

- (NSPoint)decodePointForKey:(NSString *)key {
    return NSPointFromString([self decodeObjectForKey:key]);
}

- (NSSize)decodeSizeForKey:(NSString *)key {
    return NSSizeFromString([self decodeObjectForKey:key]);
}

- (NSRect)decodeRectForKey:(NSString *)key {
    return NSRectFromString([self decodeObjectForKey:key]);
}

@end

// the header keeps these inline, binaries built against macOS bind them from Foundation
BOOL _NSExportedEqualPoints(NSPoint a, NSPoint b) __asm__("_NSEqualPoints");
BOOL _NSExportedEqualPoints(NSPoint a, NSPoint b) { return NSEqualPoints(a, b); }
BOOL _NSExportedEqualSizes(NSSize a, NSSize b) __asm__("_NSEqualSizes");
BOOL _NSExportedEqualSizes(NSSize a, NSSize b) { return NSEqualSizes(a, b); }
BOOL _NSExportedEqualRects(NSRect a, NSRect b) __asm__("_NSEqualRects");
BOOL _NSExportedEqualRects(NSRect a, NSRect b) { return NSEqualRects(a, b); }
BOOL _NSExportedIsEmptyRect(NSRect r) __asm__("_NSIsEmptyRect");
BOOL _NSExportedIsEmptyRect(NSRect r) { return NSIsEmptyRect(r); }
BOOL _NSExportedPointInRect(NSPoint p, NSRect r) __asm__("_NSPointInRect");
BOOL _NSExportedPointInRect(NSPoint p, NSRect r) { return NSPointInRect(p, r); }
BOOL _NSExportedContainsRect(NSRect a, NSRect b) __asm__("_NSContainsRect");
BOOL _NSExportedContainsRect(NSRect a, NSRect b) { return NSContainsRect(a, b); }
BOOL _NSExportedIntersectsRect(NSRect a, NSRect b) __asm__("_NSIntersectsRect");
BOOL _NSExportedIntersectsRect(NSRect a, NSRect b) { return NSIntersectsRect(a, b); }
