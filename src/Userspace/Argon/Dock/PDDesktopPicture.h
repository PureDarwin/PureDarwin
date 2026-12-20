/*
 * PDDesktopPicture.h - the desktop picture settings and how they are drawn.
 *
 * Shared by the Dock, Finder and Settings so the desktop looks the same in each.
 * The settings live in the org.puredarwin.Dock domain of the user's preferences:
 *   DesktopPicture       a name in /System/Library/Desktop Pictures, a full path, or None for the colour alone
 *   DesktopPictureMode   fill, fit, stretch, center or tile, fill when unset
 *   DesktopColor         #RRGGBB, shown around a fitted or centred picture and when there is none
 * Writers post org.puredarwin.Dock.prefs so the Dock and Finder redraw at once.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#ifndef PD_DESKTOP_PICTURE_H
#define PD_DESKTOP_PICTURE_H

#import <AppKit/AppKit.h>

#define PDDesktopPicturesDir @"/System/Library/Desktop Pictures"
#define PDDesktopDefaultPicture @"Sunset"
#define PDDesktopDefaultColor @"#D97859"

typedef enum { PDDesktopFill = 0, PDDesktopFit, PDDesktopStretch, PDDesktopCenter, PDDesktopTile } PDDesktopMode;

static inline NSArray *PDDesktopModeNames(void)
{
    return @[ @"fill", @"fit", @"stretch", @"center", @"tile" ];
}

static inline PDDesktopMode PDDesktopModeNamed(id name)
{
    NSUInteger i = [name isKindOfClass:[NSString class]] ? [PDDesktopModeNames() indexOfObject:[name lowercaseString]] : NSNotFound;

    return i == NSNotFound ? PDDesktopFill : (PDDesktopMode)i;
}

// None means the colour alone, an empty or missing value the default picture
static inline BOOL PDDesktopPictureIsNone(NSString *name)
{
    return [name isKindOfClass:[NSString class]] && [name caseInsensitiveCompare:@"None"] == NSOrderedSame;
}

// a bundled name to its file, a full path as it is, nil for None
static inline NSString *PDDesktopPicturePath(NSString *name)
{
    if (![name isKindOfClass:[NSString class]] || [name length] == 0)
        name = PDDesktopDefaultPicture;
    if (PDDesktopPictureIsNone(name))
        return nil;
    if ([name isAbsolutePath])
        return name;
    return [[PDDesktopPicturesDir stringByAppendingPathComponent:name] stringByAppendingPathExtension:@"jpg"];
}

// #RRGGBB or RRGGBB, the default orange for anything else
static inline NSColor *PDDesktopColorNamed(id value)
{
    unsigned rgb = 0xD97859;
    NSString *s = [value isKindOfClass:[NSString class]] ? value : nil;

    if ([s hasPrefix:@"#"])
        s = [s substringFromIndex:1];
    if ([s length] == 6) {
        unsigned v = 0;
        NSScanner *scan = [NSScanner scannerWithString:s];

        if ([scan scanHexInt:&v] && [scan isAtEnd])
            rgb = v;
    }
    return [NSColor colorWithCalibratedRed:((rgb >> 16) & 0xff) / 255.0 green:((rgb >> 8) & 0xff) / 255.0 blue:(rgb & 0xff) / 255.0 alpha:1];
}

// the part of the picture placed at dest that falls inside clip, cut from the source so a small redraw stays cheap
static inline void PDDesktopDrawPiece(NSImage *picture, NSSize size, NSRect dest, NSRect clip, BOOL flipped)
{
    NSRect vis = NSIntersectionRect(dest, clip), from;
    CGFloat sx, sy;

    if (NSIsEmptyRect(vis) || NSWidth(dest) <= 0 || NSHeight(dest) <= 0)
        return;
    sx = size.width / NSWidth(dest);
    sy = size.height / NSHeight(dest);
    from.origin.x = (NSMinX(vis) - NSMinX(dest)) * sx;
    // the picture's rows count up from its bottom, a flipped view's down from its top
    from.origin.y = flipped ? (NSMaxY(dest) - NSMaxY(vis)) * sy : (NSMinY(vis) - NSMinY(dest)) * sy;
    from.size = NSMakeSize(NSWidth(vis) * sx, NSHeight(vis) * sy);
    [picture drawInRect:vis fromRect:from operation:NSCompositeCopy fraction:1 respectFlipped:YES hints:nil];
}

// the colour, then the picture laid over the whole screen rect as the mode says, only inside dirty
static inline void PDDesktopDraw(NSImage *picture, PDDesktopMode mode, NSColor *color, NSRect screen, NSRect dirty, BOOL flipped)
{
    NSSize size = [picture size];
    CGFloat scale;
    NSRect dest;

    [(color ?: PDDesktopColorNamed(nil)) setFill];
    NSRectFill(dirty);
    if (picture == nil || size.width <= 0 || size.height <= 0 || NSWidth(screen) < 1 || NSHeight(screen) < 1)
        return;
    if (mode == PDDesktopTile) {
        // rows start at the top left corner of the screen in either orientation
        for (CGFloat y = 0; y < NSHeight(screen); y += size.height) {
            for (CGFloat x = 0; x < NSWidth(screen); x += size.width) {
                dest = NSMakeRect(NSMinX(screen) + x, flipped ? NSMinY(screen) + y : NSMaxY(screen) - y - size.height, size.width, size.height);
                if (NSIntersectsRect(dest, dirty))
                    PDDesktopDrawPiece(picture, size, dest, NSIntersectionRect(dirty, screen), flipped);
            }
        }
        return;
    }
    if (mode == PDDesktopStretch) {
        dest = screen;
    } else {
        scale = mode == PDDesktopCenter ? 1
            : mode == PDDesktopFit ? MIN(NSWidth(screen) / size.width, NSHeight(screen) / size.height)
            : MAX(NSWidth(screen) / size.width, NSHeight(screen) / size.height);
        dest.size = NSMakeSize(size.width * scale, size.height * scale);
        dest.origin = NSMakePoint(NSMinX(screen) + (NSWidth(screen) - dest.size.width) / 2, NSMinY(screen) + (NSHeight(screen) - dest.size.height) / 2);
    }
    PDDesktopDrawPiece(picture, size, dest, NSIntersectionRect(dirty, screen), flipped);
}

#endif
