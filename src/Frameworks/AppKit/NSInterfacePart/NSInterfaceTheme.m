/* Copyright (c) 2026 The PureDarwin Project. Distributed under the terms of the MIT
   licence that accompanies the rest of this framework. */

#import <AppKit/NSInterfaceTheme.h>
#import <AppKit/NSInterfacePart.h>
#import <AppKit/NSInterfacePartFill.h>
#import <AppKit/NSInterfacePartGradient.h>
#import <AppKit/NSInterfacePartImage.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSColor.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSFileManager.h>
#import <Foundation/NSProcessInfo.h>
#import <Foundation/NSString.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSBundle.h>
#import <Foundation/NSNotification.h>
#import <Foundation/NSUserDefaults.h>
#import <Foundation/NSPathUtilities.h>
#import <AppKit/NSGraphicsContext.h>
#import <Foundation/NSDistributedNotificationCenter.h>
#import <Foundation/NSDate.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSView.h>
#import <AppKit/NSScroller.h>
#import <Foundation/NSThread.h>
#import <Foundation/NSRunLoop.h>
#import <AppKit/NSApplication.h>
#import <objc/runtime.h>
#import <pthread.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSGradient.h>
#import <AppKit/NSShadow.h>
#import <Foundation/NSException.h>
#import <stdlib.h>
#import <Foundation/NSURL.h>
#import <CoreText/CTFontManager.h>

NSString *const NSInterfaceThemeMenuBarBackground = @"menuBarBackground";
NSString *const NSInterfaceThemeMenuBarItemSelected = @"menuBarItemSelected";
NSString *const NSInterfaceThemeMenuWindowBackground = @"menuWindowBackground";
NSString *const NSInterfaceThemeMenuSelection = @"menuSelection";
NSString *const NSInterfaceThemePushButtonNormal = @"pushButtonNormal";
NSString *const NSInterfaceThemePushButtonPressed = @"pushButtonPressed";
NSString *const NSInterfaceThemePushButtonHighlighted = @"pushButtonHighlighted";
NSString *const NSInterfaceThemeScrollerTrack = @"scrollerTrack";
NSString *const NSInterfaceThemeScrollerKnob = @"scrollerKnob";
NSString *const NSInterfaceThemeTableViewHeader = @"tableViewHeader";

NSString *const NSInterfaceThemeDidChangeNotification = @"NSInterfaceThemeDidChangeNotification";

static NSInterfaceTheme *sCurrentTheme = nil;

/* The PD theme: macOS 15 metrics, measured on a Mac, with PD's own colours.
 * Every other theme starts from these and replaces what it names. */
static NSDictionary *pdMetrics(void)
{
    return @{
        @"windowTitleBarHeight" : @28,
        @"windowUnifiedTitleBarHeight" : @52,
        @"windowCompactTitleBarHeight" : @38,
        @"windowCornerRadius" : @10,
        @"toolbarExpandedHeight" : @28,
        @"toolbarPreferenceHeight" : @52,
        @"windowControlDiameter" : @12,
        @"windowControlSpacing" : @8,
        @"windowControlInset" : @8,
        @"windowControlInsetUnified" : @20,
        @"windowControlInsetCompact" : @13,
        @"windowUnifiedTitleX" : @91,
        @"windowCompactTitleX" : @80,
        @"toolbarExpandedLabelHeight" : @42,
        @"windowTitleFontSize" : @13,
        @"sheetCornerRadius" : @10,
        @"sheetCentred" : @1,
        @"separatorWidth" : @1,
        @"pushButtonCornerRadius" : @6,
        @"filePanelWidth" : @800,
        @"filePanelHeight" : @448,
        @"filePanelCompactWidth" : @430,
        @"filePanelSidebarWidth" : @134,
        @"filePanelSidebarRowHeight" : @28,
        @"filePanelToolbarHeight" : @62,
        @"filePanelBottomBarHeight" : @60,
        @"filePanelColumnWidth" : @245,
        @"filePanelColumnRowHeight" : @22,
        @"filePanelListRowHeight" : @18,
        @"progressBarHeight" : @6,
        @"legacyScrollers" : @0,
    };
}

static NSDictionary *pdColors(void)
{
    return @{
        @"titleBar" : @{ @"light" : @"0.886 0.886 0.886", @"dark" : @"0.22 0.22 0.22" },
        @"titleText" : @{ @"light" : @"0.16 0.16 0.16", @"dark" : @"0.9 0.9 0.9" },
        @"titleTextInactive" : @{ @"light" : @"0.6 0.6 0.6", @"dark" : @"0.54 0.54 0.54" },
        @"separator" : @{ @"light" : @"0.725 0.725 0.725", @"dark" : @"0.11 0.11 0.11" },
        @"sheetBorder" : @{ @"light" : @"0.725 0.725 0.725", @"dark" : @"0.11 0.11 0.11" },
        @"accentInactive" : @{ @"light" : @"0.72 0.72 0.72", @"dark" : @"0.42 0.42 0.42" },
        @"sidebarBackground" : @{ @"light" : @"0.965 0.965 0.965", @"dark" : @"0.17 0.17 0.17" },
    };
}

/* "r g b" or "r g b a", each component 0..1. Returns nil for anything else so
 * a malformed entry disables that one part instead of drawing a wrong colour. */
static NSColor *themeColor(id value)
{
    if (![value isKindOfClass:[NSString class]]) {
        return nil;
    }
    if ([value hasPrefix:@"pattern "]) {
        NSImage *image = [[[NSImage alloc] initWithContentsOfFile:[value substringFromIndex:8]] autorelease];

        return (image != nil) ? [NSColor colorWithPatternImage:image] : nil;
    }

    NSArray *fields = [(NSString *)value componentsSeparatedByString:@" "];
    CGFloat rgba[4] = { 0.0, 0.0, 0.0, 1.0 };
    NSUInteger given = 0;

    for (NSString *field in fields) {
        if ([field length] == 0) {
            continue;           /* tolerate runs of spaces */
        }
        if (given >= 4) {
            return nil;
        }
        rgba[given++] = (CGFloat)[field doubleValue];
    }
    if (given != 3 && given != 4) {
        return nil;
    }
    return [NSColor colorWithCalibratedRed:rgba[0] green:rgba[1] blue:rgba[2] alpha:rgba[3]];
}

// the appearance the part being drawn is in, for colours that differ in dark mode
static BOOL sDrawDark = NO;

// "@name" is another colour of the theme, @accent falls back to the user's accent
static NSColor *effectColor(id value)
{
    if ([value isKindOfClass:[NSString class]] && [value hasPrefix:@"@"]) {
        NSString *name = [value substringFromIndex:1];
        NSColor *color = PDThemeColor(name, sDrawDark);

        if (color == nil && [name isEqualToString:@"accent"]) {
            color = [NSColor controlAccentColor];
        }
        return color;
    }
    if ([value isKindOfClass:[NSDictionary class]]) {
        return themeColor([value objectForKey:sDrawDark ? @"dark" : @"light"] ?: [value objectForKey:@"light"]);
    }
    return themeColor(value);
}

static NSShadow *effectShadow(NSDictionary *d)
{
    NSShadow *shadow;
    NSArray *offset;

    if (![d isKindOfClass:[NSDictionary class]]) {
        return nil;
    }
    shadow = [[[NSShadow alloc] init] autorelease];
    offset = [d objectForKey:@"offset"];
    [shadow setShadowColor:effectColor([d objectForKey:@"color"]) ?: [NSColor colorWithCalibratedWhite:0 alpha:0.4]];
    [shadow setShadowBlurRadius:[[d objectForKey:@"blur"] doubleValue]];
    if ([offset isKindOfClass:[NSArray class]] && [offset count] == 2) {
        [shadow setShadowOffset:NSMakeSize([[offset objectAtIndex:0] doubleValue], [[offset objectAtIndex:1] doubleValue])];
    }
    return shadow;
}

static CGBlendMode effectBlend(NSString *name)
{
    NSDictionary *modes = @{ @"multiply" : @(kCGBlendModeMultiply), @"screen" : @(kCGBlendModeScreen),
                             @"overlay" : @(kCGBlendModeOverlay), @"darken" : @(kCGBlendModeDarken),
                             @"lighten" : @(kCGBlendModeLighten), @"plusLighter" : @(kCGBlendModePlusLighter),
                             @"softLight" : @(kCGBlendModeSoftLight), @"hardLight" : @(kCGBlendModeHardLight) };
    NSNumber *mode = [name isKindOfClass:[NSString class]] ? [modes objectForKey:name] : nil;

    return mode ? (CGBlendMode)[mode intValue] : kCGBlendModeNormal;
}

/* A part drawn from effects: a fill or gradient in a rounded rect, a border,
 * outer and inner shadows, a glow, opacity, a blend mode and content insets,
 * around an optional image part. See Themes.txt for the keys. */
@interface NSInterfacePartStyled : NSInterfacePart {
    NSDictionary *_effects;
    NSInterfacePart *_base;
}
- initWithEffects:(NSDictionary *)effects base:(NSInterfacePart *)base;
@end

// a few stroked marks, drawn in the middle square of rect, y up
static void drawGlyph(NSDictionary *glyph, NSRect rect)
{
    NSString *name = [glyph objectForKey:@"name"];
    CGFloat side = MIN(NSWidth(rect), NSHeight(rect));
    CGFloat scale = [[glyph objectForKey:@"scale"] doubleValue] ?: 0.6;
    CGFloat s = side * scale, h = s / 2;
    NSPoint c = NSMakePoint(NSMidX(rect), NSMidY(rect));
    NSBezierPath *path = [NSBezierPath bezierPath];
    BOOL fill = NO;

#define GP(gx, gy) NSMakePoint(c.x + (gx) * h, c.y + (gy) * h)
    if ([name isEqualToString:@"check"]) {
        [path moveToPoint:GP(-0.8, 0)];
        [path lineToPoint:GP(-0.25, -0.6)];
        [path lineToPoint:GP(0.8, 0.65)];
    }
    else if ([name isEqualToString:@"dash"] || [name isEqualToString:@"minimize"]) {
        [path moveToPoint:GP(-0.7, 0)];
        [path lineToPoint:GP(0.7, 0)];
    }
    else if ([name isEqualToString:@"dot"]) {
        [path appendBezierPathWithOvalInRect:NSMakeRect(c.x - h * 0.55, c.y - h * 0.55, h * 1.1, h * 1.1)];
        fill = YES;
    }
    else if ([name isEqualToString:@"circle"]) {
        [path appendBezierPathWithOvalInRect:NSMakeRect(c.x - h * 0.7, c.y - h * 0.4, h * 1.1, h * 1.1)];
        [path moveToPoint:GP(0.15, -0.25)];
        [path lineToPoint:GP(0.8, -0.85)];
    }
    else if ([name isEqualToString:@"chevronDown"]) {
        [path moveToPoint:GP(-0.6, 0.3)];
        [path lineToPoint:GP(0, -0.3)];
        [path lineToPoint:GP(0.6, 0.3)];
    }
    else if ([name isEqualToString:@"chevronUp"]) {
        [path moveToPoint:GP(-0.6, -0.3)];
        [path lineToPoint:GP(0, 0.3)];
        [path lineToPoint:GP(0.6, -0.3)];
    }
    else if ([name isEqualToString:@"chevronRight"]) {
        [path moveToPoint:GP(-0.3, 0.6)];
        [path lineToPoint:GP(0.3, 0)];
        [path lineToPoint:GP(-0.3, -0.6)];
    }
    else if ([name isEqualToString:@"chevronLeft"]) {
        [path moveToPoint:GP(0.3, 0.6)];
        [path lineToPoint:GP(-0.3, 0)];
        [path lineToPoint:GP(0.3, -0.6)];
    }
    else if ([name isEqualToString:@"arrowsUpDown"]) {
        // the stepper is tall, so its marks sit in the top and bottom halves
        CGFloat q = NSHeight(rect) / 4, w = MIN(NSWidth(rect) * 0.3, q);

        [path moveToPoint:NSMakePoint(c.x - w, c.y + q - w / 2)];
        [path lineToPoint:NSMakePoint(c.x, c.y + q + w / 2)];
        [path lineToPoint:NSMakePoint(c.x + w, c.y + q - w / 2)];
        [path moveToPoint:NSMakePoint(c.x - w, c.y - q + w / 2)];
        [path lineToPoint:NSMakePoint(c.x, c.y - q - w / 2)];
        [path lineToPoint:NSMakePoint(c.x + w, c.y - q + w / 2)];
    }
    else if ([name isEqualToString:@"close"]) {
        [path moveToPoint:GP(-0.6, -0.6)];
        [path lineToPoint:GP(0.6, 0.6)];
        [path moveToPoint:GP(-0.6, 0.6)];
        [path lineToPoint:GP(0.6, -0.6)];
    }
    else if ([name isEqualToString:@"zoom"]) {
        [path appendBezierPathWithRect:NSMakeRect(c.x - h * 0.6, c.y - h * 0.6, h * 1.2, h * 1.2)];
    }
    else if ([name isEqualToString:@"question"]) {
        [path appendBezierPathWithArcWithCenter:GP(0, 0.35) radius:h * 0.4 startAngle:160 endAngle:-60 clockwise:YES];
        [path lineToPoint:GP(0, -0.25)];
        [path moveToPoint:GP(0, -0.6)];
        [path lineToPoint:GP(0, -0.75)];
    }
    else {
        return;
    }
#undef GP
    NSColor *color = effectColor([glyph objectForKey:@"color"]) ?: [NSColor labelColor];

    [path setLineWidth:[[glyph objectForKey:@"width"] doubleValue] ?: 1.5];
    [path setLineCapStyle:NSSquareLineCapStyle];
    if (fill) {
        [color setFill];
        [path fill];
    }
    else {
        [color setStroke];
        [path stroke];
    }
}

@implementation NSInterfacePartStyled

- initWithEffects:(NSDictionary *)effects base:(NSInterfacePart *)base
{
    if ((self = [super init]) == nil) {
        return nil;
    }
    _effects = [effects retain];
    _base = [base retain];
    return self;
}

- (void)dealloc
{
    [_effects release];
    [_base release];
    [super dealloc];
}

- (NSBezierPath *)_pathInRect:(NSRect)rect
{
    CGFloat radius = MIN([[_effects objectForKey:@"radius"] doubleValue], MIN(rect.size.width, rect.size.height) / 2);

    return radius > 0 ? [NSBezierPath bezierPathWithRoundedRect:rect xRadius:radius yRadius:radius] : [NSBezierPath bezierPathWithRect:rect];
}

- (void)_drawBodyInRect:(NSRect)rect
{
    NSBezierPath *path = [self _pathInRect:rect];
    NSDictionary *gradient = [_effects objectForKey:@"gradient"];
    NSColor *fill = effectColor([_effects objectForKey:@"fill"]);

    if ([gradient isKindOfClass:[NSDictionary class]]) {
        NSMutableArray *colors = [NSMutableArray array];
        NSArray *stops = [gradient objectForKey:@"locations"];
        CGFloat locations[16];
        NSUInteger n = 0;

        for (id value in [gradient objectForKey:@"colors"]) {
            NSColor *color = effectColor(value);

            if (color != nil && n < 16) {
                [colors addObject:color];
                locations[n] = ([stops count] > n) ? [[stops objectAtIndex:n] doubleValue] : 0;
                n++;
            }
        }
        if (![stops isKindOfClass:[NSArray class]] || [stops count] < n) {
            for (NSUInteger i = 0; i < n; i++) {
                locations[i] = (n > 1) ? (CGFloat)i / (n - 1) : 0;
            }
        }
        if (n >= 2) {
            NSGradient *g = [[[NSGradient alloc] initWithColors:colors atLocations:locations colorSpace:nil] autorelease];
            id angle = [gradient objectForKey:@"angle"];

            [g drawInBezierPath:path angle:angle ? [angle doubleValue] : 270.0];
        }
    }
    else if (fill != nil) {
        [fill setFill];
        [path fill];
    }
    if (_base != nil) {
        [NSGraphicsContext saveGraphicsState];
        if ([[_effects objectForKey:@"radius"] doubleValue] > 0) {
            [path addClip];
        }
        [_base drawInRect:rect];
        [NSGraphicsContext restoreGraphicsState];
    }
}

- (void)drawInRect:(NSRect)rect
{
    CGContextRef context = [[NSGraphicsContext currentContext] graphicsPort];
    NSArray *insets = [_effects objectForKey:@"insets"];
    NSShadow *shadow = effectShadow([_effects objectForKey:@"shadow"]);
    NSDictionary *glowInfo = [_effects objectForKey:@"glow"];
    NSShadow *inner = effectShadow([_effects objectForKey:@"innerShadow"]);
    NSDictionary *border = [_effects objectForKey:@"border"];
    id opacity = [_effects objectForKey:@"opacity"];

    if ([insets isKindOfClass:[NSArray class]] && [insets count] == 4) {
        rect.origin.x += [[insets objectAtIndex:0] doubleValue];
        rect.size.width -= [[insets objectAtIndex:0] doubleValue] + [[insets objectAtIndex:1] doubleValue];
        rect.origin.y += [[insets objectAtIndex:3] doubleValue];
        rect.size.height -= [[insets objectAtIndex:2] doubleValue] + [[insets objectAtIndex:3] doubleValue];
    }
    if (NSIsEmptyRect(rect) || context == NULL) {
        return;
    }
    CGContextSaveGState(context);
    if (opacity != nil) {
        CGContextSetAlpha(context, [opacity doubleValue]);
    }
    CGContextSetBlendMode(context, effectBlend([_effects objectForKey:@"blend"]));
    // a glow is a shadow with no offset in its own colour
    if (shadow == nil && [glowInfo isKindOfClass:[NSDictionary class]]) {
        shadow = [[[NSShadow alloc] init] autorelease];
        [shadow setShadowColor:effectColor([glowInfo objectForKey:@"color"]) ?: [NSColor whiteColor]];
        [shadow setShadowBlurRadius:[[glowInfo objectForKey:@"blur"] doubleValue] ?: 4];
    }
    // the shadow falls under what the body draws, each piece of an image casts its own
    if (shadow != nil) {
        [NSGraphicsContext saveGraphicsState];
        [shadow set];
    }
    [self _drawBodyInRect:rect];
    if (shadow != nil) {
        [NSGraphicsContext restoreGraphicsState];
    }
    if (inner != nil) {
        NSBezierPath *path = [self _pathInRect:rect];
        NSBezierPath *ring = [NSBezierPath bezierPathWithRect:NSInsetRect(rect, -40, -40)];

        CGContextSaveGState(context);
        [path addClip];
        [ring appendBezierPath:path];
        [ring setWindingRule:NSEvenOddWindingRule];
        [inner set];
        [[NSColor blackColor] setFill];
        [ring fill];
        CGContextRestoreGState(context);
    }
    if ([border isKindOfClass:[NSDictionary class]]) {
        CGFloat width = [[border objectForKey:@"width"] doubleValue] ?: 1;
        NSBezierPath *line;
        CGFloat radius = MAX(0, [[_effects objectForKey:@"radius"] doubleValue] - width / 2);
        NSRect inner = NSInsetRect(rect, width / 2, width / 2);

        line = radius > 0 ? [NSBezierPath bezierPathWithRoundedRect:inner xRadius:radius yRadius:radius] : [NSBezierPath bezierPathWithRect:inner];
        [line setLineWidth:width];
        [(effectColor([border objectForKey:@"color"]) ?: [NSColor grayColor]) setStroke];
        [line stroke];
    }
    if ([[_effects objectForKey:@"glyph"] isKindOfClass:[NSDictionary class]]) {
        drawGlyph([_effects objectForKey:@"glyph"], rect);
    }
    CGContextRestoreGState(context);
}

@end

static NSInterfacePart *themePart(NSDictionary *description, NSString *directory)
{
    if (![description isKindOfClass:[NSDictionary class]]) {
        return nil;
    }

    NSString *type = [description objectForKey:@"type"];
    NSColor *border = themeColor([description objectForKey:@"border"]);
    CGFloat radius = (CGFloat)[[description objectForKey:@"radius"] doubleValue];

    if ([type isEqualToString:@"gradient"]) {
        NSArray *values = [description objectForKey:@"colors"];
        NSMutableArray *colors = [NSMutableArray array];

        if (![values isKindOfClass:[NSArray class]]) {
            return nil;
        }
        for (id value in values) {
            NSColor *color = themeColor(value);

            if (color == nil) {
                return nil;
            }
            [colors addObject:color];
        }
        if ([colors count] < 2) {
            return nil;
        }

        id angle = [description objectForKey:@"angle"];
        /* Top-to-bottom unless asked otherwise, which is what nearly every
         * control background wants. */
        CGFloat degrees = (angle != nil) ? (CGFloat)[angle doubleValue] : 270.0;

        NSInterfacePartGradient *part =
            [[[NSInterfacePartGradient alloc] initWithColors:colors
                                                      angle:degrees
                                                borderColor:border
                                               cornerRadius:radius] autorelease];

        [part setTopHighlightColor:themeColor([description objectForKey:@"topHighlight"])
                 bottomBorderColor:themeColor([description objectForKey:@"bottomBorder"])];
        return part;
    }
    if ([type isEqualToString:@"image"]) {
        NSString *file = [description objectForKey:@"file"];

        if (![file isKindOfClass:[NSString class]] || [file length] == 0) {
            return nil;
        }
        /* Relative to the theme file, so a theme is a self-contained folder. */
        NSString *path = [file isAbsolutePath]
            ? file
            : [directory stringByAppendingPathComponent:file];
        NSImage *image = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];

        if (image == nil) {
            return nil;
        }

        NSArray *insets = [description objectForKey:@"insets"];
        CGFloat edge[4] = { 0.0, 0.0, 0.0, 0.0 };   /* left right top bottom */

        if ([insets isKindOfClass:[NSArray class]] && [insets count] == 4) {
            for (NSUInteger i = 0; i < 4; i++) {
                edge[i] = (CGFloat)[[insets objectAtIndex:i] doubleValue];
            }
        }
        NSInterfacePartImage *part = [[[NSInterfacePartImage alloc] initWithImage:image
                                                 leftInset:edge[0]
                                                rightInset:edge[1]
                                                  topInset:edge[2]
                                               bottomInset:edge[3]] autorelease];

        [part setTiles:[[description objectForKey:@"tile"] boolValue]];
        return part;
    }
    if ([type isEqualToString:@"style"]) {
        return [[[NSInterfacePartStyled alloc] initWithEffects:description base:nil] autorelease];
    }
    if ([type isEqualToString:@"fill"]) {
        NSColor *fill = themeColor([description objectForKey:@"color"]);

        if (fill == nil && border == nil) {
            return nil;
        }
        return [[[NSInterfacePartFill alloc] initWithFillColor:fill
                                                   borderColor:border
                                                  cornerRadius:radius] autorelease];
    }
    return nil;
}

// a bundle in the user's, the local or the system Themes folder, then an old plain plist
static NSString *themePath(NSString *name)
{
    if ([name isAbsolutePath]) {
        return name;
    }
    if ([name length] == 0 || [name isEqualToString:@"PD"]) {
        name = @"Default";
    }

    NSArray *folders = @[ [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Themes"],
                          @"/Library/Themes", @"/System/Library/Themes" ];
    NSFileManager *manager = [NSFileManager defaultManager];

    for (NSString *folder in folders) {
        NSString *bundle = [folder stringByAppendingPathComponent:[name stringByAppendingPathExtension:@"theme"]];

        if ([manager fileExistsAtPath:bundle]) {
            return bundle;
        }
    }
    return [NSString stringWithFormat:@"/System/Library/Themes/%@.plist", name];
}

// a bundle's description is its Info.plist, its directory the bundle itself
static NSDictionary *themeDescription(NSString *path, NSString **directory)
{
    BOOL folder = NO;

    if ([[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&folder] && folder) {
        *directory = path;
        return [NSDictionary dictionaryWithContentsOfFile:[path stringByAppendingPathComponent:@"Info.plist"]];
    }
    *directory = [path stringByDeletingLastPathComponent];
    if (![[NSFileManager defaultManager] fileExistsAtPath:path]) {
        return nil;
    }
    return [NSDictionary dictionaryWithContentsOfFile:path];
}

static pthread_mutex_t sCacheLock = PTHREAD_MUTEX_INITIALIZER;
static BOOL sLoading = NO;

BOOL PDThemeCodeAllowed(void)
{
    const char *off = getenv("PD_THEME_NO_CODE");

    return off == NULL || strcmp(off, "1") != 0;
}

static BOOL sNeedsFrame = NO;

// eases t in 0..1 along the named curve
static CGFloat ease(NSString *curve, CGFloat t)
{
    if ([curve isEqualToString:@"easeIn"]) {
        return t * t;
    }
    if ([curve isEqualToString:@"easeOut"]) {
        return 1 - (1 - t) * (1 - t);
    }
    if ([curve isEqualToString:@"easeInOut"]) {
        return t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t);
    }
    return t;
}

/* Remembers each part by name and place, and when its state changes, how far
 * the fade from the old art has come. */
static CGFloat PDThemeTransition(NSString *name, NSRect rect, NSString *state, NSInterfacePart *part, NSDictionary *transition, NSInterfacePart **from)
{
    static NSMutableDictionary *seen = nil;
    // one entry per view, buttons of the same size must not share a fade
    NSString *key = [NSString stringWithFormat:@"%@ %p %g %g %g %g", name, [NSView focusView], rect.origin.x, rect.origin.y, rect.size.width, rect.size.height];
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    NSTimeInterval duration = [[transition objectForKey:@"duration"] doubleValue];
    NSMutableDictionary *entry;
    CGFloat t;

    // the pulse animates on its own
    if (duration <= 0 || [state rangeOfString:@"pulse"].location != NSNotFound) {
        return 1.0;
    }
    if (seen == nil) {
        seen = [[NSMutableDictionary alloc] init];
    }
    entry = [seen objectForKey:key];
    if (entry == nil) {
        [seen setObject:[NSMutableDictionary dictionaryWithObjectsAndKeys:state, @"state", part, @"part", nil] forKey:key];
        return 1.0;
    }
    if (![[entry objectForKey:@"state"] isEqualToString:state]) {
        [entry setObject:[entry objectForKey:@"part"] forKey:@"from"];
        [entry setObject:state forKey:@"state"];
        [entry setObject:part forKey:@"part"];
        [entry setObject:@(now) forKey:@"start"];
    }
    if ([entry objectForKey:@"start"] == nil) {
        return 1.0;
    }
    t = (now - [[entry objectForKey:@"start"] doubleValue]) / duration;
    if (t >= 1.0) {
        [entry removeObjectForKey:@"start"];
        [entry removeObjectForKey:@"from"];
        return 1.0;
    }
    *from = [entry objectForKey:@"from"];
    sNeedsFrame = YES;
    // the view being drawn draws again a frame later
    NSView *view = [NSView focusView];

    if (view != nil) {
        [NSObject cancelPreviousPerformRequestsWithTarget:view selector:@selector(_pdThemePulse) object:nil];
        [view performSelector:@selector(_pdThemePulse) withObject:nil afterDelay:1.0 / 60];
    }
    return ease([transition objectForKey:@"curve"], MAX(0, t));
}

BOOL PDThemeWantsFrame(void)
{
    BOOL wants = sNeedsFrame;

    sNeedsFrame = NO;
    return wants;
}

CGFloat PDThemePartMetric(NSString *part, NSString *key)
{
    id value = [[[NSInterfaceTheme currentTheme] effectsNamed:part] objectForKey:key];

    return [value respondsToSelector:@selector(doubleValue)] ? [value doubleValue] : 0;
}

NSShadow *PDThemeTextShadow(NSString *part)
{
    return effectShadow([[[NSInterfaceTheme currentTheme] effectsNamed:part] objectForKey:@"textShadow"]);
}

@implementation NSInterfaceTheme

+ (NSInterfaceTheme *)themeNamed:(NSString *)name
{
    NSString *path = themePath(name);
    NSString *directory = nil;
    NSDictionary *description = themeDescription(path, &directory);

    if (description == nil && !([name length] == 0 || [name isEqualToString:@"PD"])) {
        return nil;
    }
    // every theme builds on PD's own parts unless it names another base
    if (description != nil && [description objectForKey:@"inherits"] == nil && ![[[path lastPathComponent] stringByDeletingPathExtension] isEqualToString:@"Default"]) {
        NSMutableDictionary *withBase = [[description mutableCopy] autorelease];

        [withBase setObject:@"Default" forKey:@"inherits"];
        description = withBase;
    }

    NSInterfaceTheme *theme = [[[NSInterfaceTheme alloc] initWithDictionary:description
        directory:directory] autorelease];

    theme->_name = [([name isAbsolutePath] ? [[name lastPathComponent] stringByDeletingPathExtension] : ([name length] ? name : @"PD")) copy];
    return theme;
}

+ (NSInterfaceTheme *)currentTheme
{
    if (sCurrentTheme == nil) {
        NSString *name = [[[NSProcessInfo processInfo] environment] objectForKey:@"PUREDARWIN_THEME"];

        // loading reads images and defaults, which may ask for colours
        if (sLoading) {
            return nil;
        }
        sLoading = YES;
        if ([name length] == 0) {
            name = [[NSUserDefaults standardUserDefaults] stringForKey:@"PDTheme"];
        }
        if ([name length] == 0) {
            name = [[NSUserDefaults standardUserDefaults] stringForKey:@"PDInterfaceTheme"];
        }
        // a settings tool posts this after changing PDTheme, with the new name as the object
        [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(_themeDefaultChanged:)
                                                                name:@"PDThemeDidChange" object:nil];
        sCurrentTheme = [[self themeNamed:name] retain];
        if (sCurrentTheme == nil) {
            /* An unknown name falls back to PD rather than to nothing. */
            sCurrentTheme = [[self themeNamed:@"PD"] retain];
        }
        sLoading = NO;
    }
    return sCurrentTheme;
}

+ (void)_themeDefaultChanged:(NSNotification *)note
{
    // the notification may come in on another thread, the switch and the drawing belong on the main one
    if ([NSThread isMainThread]) {
        [self _switchToThemeNamed:[note object]];
    }
    else {
        [self performSelectorOnMainThread:@selector(_switchToThemeNamed:) withObject:[note object] waitUntilDone:NO
                                    modes:@[ NSRunLoopCommonModes, NSDefaultRunLoopMode, NSEventTrackingRunLoopMode, NSModalPanelRunLoopMode ]];
    }
}

// views still holding the old theme's system faces take the new ones at the same size
static void refont(NSView *view, NSString *plain, NSString *bold)
{
    if ([view respondsToSelector:@selector(font)] && [view respondsToSelector:@selector(setFont:)]) {
        NSFont *font = [(id)view font];
        NSFont *next = nil;

        if ([[font fontName] isEqualToString:plain]) {
            next = [NSFont systemFontOfSize:[font pointSize]];
        }
        else if ([[font fontName] isEqualToString:bold]) {
            next = [NSFont boldSystemFontOfSize:[font pointSize]];
        }
        if (next != nil) {
            [(id)view setFont:next];
        }
    }
    // scroll views lay out again, their scrollers may have changed style
    if ([view respondsToSelector:@selector(tile)] && [view respondsToSelector:@selector(reflectScrolledClipView:)]) {
        [(id)view tile];
        [(id)view reflectScrolledClipView:[(id)view contentView]];
    }
    for (NSView *child in [view subviews]) {
        refont(child, plain, bold);
    }
}

+ (void)_switchToThemeNamed:(id)name
{
    NSInterfaceTheme *theme;
    NSString *plain = [[NSFont systemFontOfSize:13] fontName];
    NSString *bold = [[NSFont boldSystemFontOfSize:13] fontName];
    NSMutableArray *windows = [NSMutableArray array];
    NSMutableArray *contents = [NSMutableArray array];

    if (![name isKindOfClass:[NSString class]]) {
        [[NSUserDefaults standardUserDefaults] synchronize];
        name = [[NSUserDefaults standardUserDefaults] stringForKey:@"PDTheme"];
    }
    // windows keep their content size, the title bar may change height
    for (NSWindow *window in [NSApp windows]) {
        if ([window isVisible]) {
            [windows addObject:window];
            [contents addObject:[NSValue valueWithRect:[window contentRectForFrameRect:[window frame]]]];
        }
    }
    NSInteger scrollerStyle = [objc_getClass("NSScroller") preferredScrollerStyle];

    theme = [self themeNamed:name] ?: [self themeNamed:@"PD"];
    // the old theme is kept, other threads may still hold its parts
    [sCurrentTheme retain];
    [self setCurrentTheme:theme];
    [objc_getClass("NSScroller") performSelector:@selector(_pdThemeChanged)];
    for (NSUInteger i = 0; i < [windows count]; i++) {
        NSWindow *window = [windows objectAtIndex:i];

        if (([window styleMask] & NSTitledWindowMask) && ![window isSheet]) {
            [window setFrame:[window frameRectForContentRect:[[contents objectAtIndex:i] rectValue]] display:NO];
        }
        // only when the faces changed, the walk also lays out scroll views again
        if (![plain isEqualToString:[[NSFont systemFontOfSize:13] fontName]] || ![bold isEqualToString:[[NSFont boldSystemFontOfSize:13] fontName]] ||
            [objc_getClass("NSScroller") preferredScrollerStyle] != scrollerStyle) {
            refont([[window contentView] superview], plain, bold);
        }
        [[[window contentView] superview] setNeedsDisplay:YES];
        [window display];
    }
}

+ (void)setCurrentTheme:(NSInterfaceTheme *)theme
{
    if (theme == sCurrentTheme) {
        return;
    }
    [theme retain];
    [sCurrentTheme release];
    sCurrentTheme = theme;
    [[NSNotificationCenter defaultCenter] postNotificationName:NSInterfaceThemeDidChangeNotification object:theme];
}

- initWithDictionary:(NSDictionary *)description
{
    return [self initWithDictionary:description directory:nil];
}

- initWithDictionary:(NSDictionary *)description directory:(NSString *)directory
{
    if ((self = [super init]) == nil) {
        return nil;
    }
    _parts = [[NSMutableDictionary alloc] init];
    _metrics = [pdMetrics() mutableCopy];
    _colors = [pdColors() mutableCopy];
    _name = nil;
    _rendererClass = objc_getClass("NSGraphicsStyle");
    // only a bundle has Images and Icons folders of its own
    _directory = [[directory pathExtension] isEqualToString:@"theme"] ? [directory copy] : nil;
    _fileColors = [[NSMutableDictionary alloc] init];
    _found = [[NSMutableDictionary alloc] init];

    /* a theme that builds on another starts from that one's values */
    NSString *base = [description objectForKey:@"inherits"];

    static int depth = 0;

    /* the depth limit stops a theme that inherits itself */
    if ([base isKindOfClass:[NSString class]] && [base length] && ![base isEqualToString:@"PD"] && depth < 8) {
        depth++;
        NSInterfaceTheme *parent = [NSInterfaceTheme themeNamed:base];
        depth--;

        if (parent != nil) {
            _parent = [parent retain];
            [_fileColors addEntriesFromDictionary:parent->_fileColors];
            [_parts addEntriesFromDictionary:parent->_parts];
            [_metrics addEntriesFromDictionary:parent->_metrics];
            [_colors addEntriesFromDictionary:parent->_colors];
            _rendererClass = parent->_rendererClass;
        }
    }

    NSDictionary *metrics = [description objectForKey:@"metrics"];
    NSDictionary *colors = [description objectForKey:@"colors"];

    if ([metrics isKindOfClass:[NSDictionary class]]) {
        for (NSString *key in metrics) {
            if ([[metrics objectForKey:key] respondsToSelector:@selector(doubleValue)]) {
                [_metrics setObject:[NSNumber numberWithDouble:[[metrics objectForKey:key] doubleValue]] forKey:key];
            }
        }
    }
    if ([colors isKindOfClass:[NSDictionary class]]) {
        for (NSString *key in colors) {
            id value = [colors objectForKey:key];

            // a pattern names an image in the theme
            if ([value isKindOfClass:[NSString class]] && [value hasPrefix:@"pattern "] && directory != nil &&
                ![[value substringFromIndex:8] isAbsolutePath]) {
                value = [@"pattern " stringByAppendingString:[directory stringByAppendingPathComponent:[value substringFromIndex:8]]];
            }
            [_colors setObject:value forKey:key];
            [_fileColors setObject:value forKey:key];
        }
    }
    if ([[description objectForKey:@"insets"] isKindOfClass:[NSDictionary class]]) {
        _insets = [[description objectForKey:@"insets"] retain];
    }
    _effects = [[NSMutableDictionary alloc] init];
    if (_parent != nil) {
        [_effects addEntriesFromDictionary:_parent->_effects];
        _renderer = [_parent->_renderer retain];
    }
    if ([[description objectForKey:@"effects"] isKindOfClass:[NSDictionary class]]) {
        [_effects addEntriesFromDictionary:[description objectForKey:@"effects"]];
    }
    // code in a theme loads only from a Themes folder, and never with PD_THEME_NO_CODE=1
    NSString *code = [description objectForKey:@"codeBundle"];

    if ([code isKindOfClass:[NSString class]] && _directory != nil && PDThemeCodeAllowed() &&
        [[[_directory stringByDeletingLastPathComponent] lastPathComponent] isEqualToString:@"Themes"]) {
        @try {
            NSBundle *bundle = [NSBundle bundleWithPath:[_directory stringByAppendingPathComponent:code]];
            Class principal = [bundle load] ? [bundle principalClass] : Nil;

            if (principal != Nil && [principal instancesRespondToSelector:@selector(drawPart:state:inRect:context:)]) {
                [_renderer release];
                _renderer = [[principal alloc] init];
            }
            else {
                NSLog(@"theme %@: %@ has no renderer class", directory, code);
            }
        }
        @catch (id exception) {
            NSLog(@"theme %@: loading %@ failed: %@", directory, code, exception);
            [self release];
            return nil;
        }
    }
    if ([[description objectForKey:@"tile"] isKindOfClass:[NSArray class]]) {
        _tiled = [[description objectForKey:@"tile"] retain];
    }
    if ([[description objectForKey:@"fonts"] isKindOfClass:[NSDictionary class]]) {
        _fonts = [[description objectForKey:@"fonts"] retain];
    }
    // faces shipped in the theme's Fonts folder, for this process only
    for (NSString *file in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:[directory stringByAppendingPathComponent:@"Fonts"] error:NULL]) {
        NSURL *url = [NSURL fileURLWithPath:[[directory stringByAppendingPathComponent:@"Fonts"] stringByAppendingPathComponent:file]];

        CTFontManagerRegisterFontsForURL((CFURLRef)url, kCTFontManagerScopeProcess, NULL);
    }

    NSString *bundlePath = [description objectForKey:@"rendererBundle"];
    NSString *renderer = [description objectForKey:@"renderer"];

    if ([bundlePath isKindOfClass:[NSString class]] && PDThemeCodeAllowed()) {
        if (![bundlePath isAbsolutePath] && directory != nil) {
            bundlePath = [directory stringByAppendingPathComponent:bundlePath];
        }
        [[NSBundle bundleWithPath:bundlePath] load];
    }
    if ([renderer isKindOfClass:[NSString class]]) {
        Class rendererClass = objc_getClass([renderer UTF8String]);

        /* only a kind of NSGraphicsStyle can stand in for it */
        for (Class c = rendererClass; c != Nil; c = class_getSuperclass(c)) {
            if (c == objc_getClass("NSGraphicsStyle")) {
                _rendererClass = rendererClass;
                break;
            }
        }
    }

    for (NSString *name in [description allKeys]) {
        NSInterfacePart *part = themePart([description objectForKey:name], directory);

        if (part != nil) {
            [_parts setObject:part forKey:name];
        }
    }
    return self;
}

- initWithContentsOfFile:(NSString *)path
{
    NSDictionary *description = [NSDictionary dictionaryWithContentsOfFile:path];

    if (![description isKindOfClass:[NSDictionary class]]) {
        [self release];
        return nil;
    }
    return [self initWithDictionary:description
                         directory:[path stringByDeletingLastPathComponent]];
}

- (void)dealloc
{
    [_parts release];
    [_metrics release];
    [_colors release];
    [_name release];
    [_directory release];
    [_parent release];
    [_fileColors release];
    [_found release];
    [_insets release];
    [_fonts release];
    [_tiled release];
    [_effects release];
    [_renderer release];
    [super dealloc];
}

- (NSString *)name
{
    return _name ?: @"PD";
}

- (CGFloat)metricNamed:(NSString *)name
{
    return (CGFloat)[[_metrics objectForKey:name] doubleValue];
}

- (NSColor *)colorNamed:(NSString *)name dark:(BOOL)dark
{
    id value = [_colors objectForKey:name];

    // the user may pick the accent of any theme that has one
    if ([name isEqualToString:@"accent"] && value != nil && [[NSUserDefaults standardUserDefaults] stringForKey:@"PDThemeAccentColor"] != nil) {
        value = [[NSUserDefaults standardUserDefaults] stringForKey:@"PDThemeAccentColor"];
    }

    if ([value isKindOfClass:[NSDictionary class]]) {
        value = [value objectForKey:dark ? @"dark" : @"light"] ?: [value objectForKey:@"light"];
    }
    return themeColor(value);
}

- (Class)rendererClass
{
    return _rendererClass;
}

// an image the theme has under Images/ without naming it in Info.plist
- (NSInterfacePart *)_foundPartNamed:(NSString *)name
{
    id part;

    if (_directory == nil) {
        return [_parent _foundPartNamed:name];
    }
    pthread_mutex_lock(&sCacheLock);
    part = [[[_found objectForKey:name] retain] autorelease];
    pthread_mutex_unlock(&sCacheLock);
    if (part == nil) {
        NSString *base = [_directory stringByAppendingPathComponent:@"Images"];
        NSImage *image = nil;

        for (NSString *type in @[ @"png", @"tiff" ]) {
            NSString *file = [base stringByAppendingPathComponent:[name stringByAppendingPathExtension:type]];

            if ([[NSFileManager defaultManager] fileExistsAtPath:file]) {
                image = [[[NSImage alloc] initWithContentsOfFile:file] autorelease];
                break;
            }
        }
        if (image != nil) {
            // insets are given per part, or once for every state of it
            NSArray *edges = [_insets objectForKey:name];
            CGFloat edge[4] = { 0.0, 0.0, 0.0, 0.0 };

            if (edges == nil) {
                edges = [_insets objectForKey:[[name componentsSeparatedByString:@"."] objectAtIndex:0]];
            }
            if ([edges isKindOfClass:[NSArray class]] && [edges count] == 4) {
                for (NSUInteger i = 0; i < 4; i++) {
                    edge[i] = (CGFloat)[[edges objectAtIndex:i] doubleValue];
                }
            }
            part = [[[NSInterfacePartImage alloc] initWithImage:image leftInset:edge[0] rightInset:edge[1]
                                                       topInset:edge[2] bottomInset:edge[3]] autorelease];
            // "tile" lists the parts, or whole families, that repeat rather than stretch
            if ([_tiled containsObject:name] || [_tiled containsObject:[[name componentsSeparatedByString:@"."] objectAtIndex:0]]) {
                [part setTiles:YES];
            }
        }
        else {
            part = [_parent _foundPartNamed:name] ?: (id)[NSNull null];
        }
        pthread_mutex_lock(&sCacheLock);
        [_found setObject:part forKey:name];
        pthread_mutex_unlock(&sCacheLock);
    }
    return (part == [NSNull null]) ? nil : part;
}

- (NSInterfacePart *)partNamed:(NSString *)name
{
    if (name == nil) {
        return nil;
    }
    NSInterfacePart *part = [_parts objectForKey:name] ?: [self _foundPartNamed:name];
    NSDictionary *effects = [_effects objectForKey:name];
    NSString *key = [@"fx:" stringByAppendingString:name];
    id styled;
    static NSArray *drawing = nil;

    if (![effects isKindOfClass:[NSDictionary class]]) {
        return part;
    }
    if (drawing == nil) {
        drawing = [@[ @"fill", @"gradient", @"border", @"shadow", @"innerShadow", @"glow", @"glyph" ] retain];
    }
    pthread_mutex_lock(&sCacheLock);
    styled = [[[_found objectForKey:key] retain] autorelease];
    pthread_mutex_unlock(&sCacheLock);
    if (styled == nil) {
        BOOL draws = (part != nil);

        // effects alone draw a part when they paint something
        for (NSString *k in drawing) {
            draws = draws || [effects objectForKey:k] != nil;
        }
        styled = draws ? [[[NSInterfacePartStyled alloc] initWithEffects:effects base:part] autorelease] : (id)[NSNull null];
        pthread_mutex_lock(&sCacheLock);
        [_found setObject:styled forKey:key];
        pthread_mutex_unlock(&sCacheLock);
    }
    return (styled == [NSNull null]) ? nil : styled;
}

- (NSDictionary *)effectsNamed:(NSString *)name
{
    id effects = [_effects objectForKey:name];

    return [effects isKindOfClass:[NSDictionary class]] ? effects : nil;
}

// the name that matched, so a caller can tell a fallback from the real state
- (NSInterfacePart *)_partNamed:(NSString *)name state:(NSString *)state dark:(BOOL)dark matched:(NSString **)matched
{
    NSString *full = ([state length] > 0) ? [NSString stringWithFormat:@"%@.%@", name, state] : name;

    while (1) {
        NSInterfacePart *part = dark ? [self partNamed:[full stringByAppendingString:@".dark"]] : nil;

        if (part == nil) {
            part = [self partNamed:full];
        }
        if (part != nil) {
            *matched = full;
            return part;
        }
        if ([full length] <= [name length]) {
            return nil;
        }
        full = [full substringToIndex:[full rangeOfString:@"." options:NSBackwardsSearch].location];
    }
}

- (NSInterfacePart *)partNamed:(NSString *)name state:(NSString *)state dark:(BOOL)dark
{
    NSString *matched = nil;

    return [self _partNamed:name state:state dark:dark matched:&matched];
}

- (BOOL)drawPartNamed:(NSString *)name state:(NSString *)state inRect:(NSRect)rect flipped:(BOOL)flipped dark:(BOOL)dark
{
    return [self drawPartNamed:name state:state inRect:rect flipped:flipped dark:dark alpha:1.0];
}

- (BOOL)drawPartNamed:(NSString *)name state:(NSString *)state inRect:(NSRect)rect flipped:(BOOL)flipped dark:(BOOL)dark alpha:(CGFloat)alpha
{
    NSString *matched = nil;
    NSInterfacePart *part;
    CGContextRef context = [[NSGraphicsContext currentContext] graphicsPort];

    if (context == NULL) {
        return NO;
    }
    // a theme's code sees every part first
    if (_renderer != nil) {
        BOOL handled = NO;

        CGContextSaveGState(context);
        @try {
            handled = [_renderer drawPart:name state:state inRect:rect
                                  context:@{ @"flipped" : @(flipped), @"dark" : @(dark), @"alpha" : @(alpha), @"theme" : self }];
        }
        @catch (id exception) {
            NSLog(@"theme %@: drawing %@ failed, back to PD: %@", [self name], name, exception);
            [NSInterfaceTheme performSelectorOnMainThread:@selector(_switchToThemeNamed:) withObject:@"PD" waitUntilDone:NO];
            [_renderer release];
            _renderer = nil;
        }
        CGContextRestoreGState(context);
        if (handled) {
            return YES;
        }
    }
    sDrawDark = dark;
    part = [self _partNamed:name state:state dark:dark matched:&matched];
    if (part == nil) {
        return NO;
    }
    CGContextSaveGState(context);
    // parts are drawn the right way up in a flipped view too
    if (flipped) {
        CGContextTranslateCTM(context, 0, NSMinY(rect) + NSMaxY(rect));
        CGContextScaleCTM(context, 1, -1);
    }
    // a disabled state the theme left out is its normal art, faded
    // a nil state answers location 0, so it is checked first
    if (state != nil && [state rangeOfString:@"disabled"].location != NSNotFound && [matched rangeOfString:@"disabled"].location == NSNotFound) {
        alpha *= 0.5;
    }
    // a part with a transition fades from its last state to this one
    NSDictionary *transition = [[self effectsNamed:name] objectForKey:@"transition"];
    NSInterfacePart *from = nil;
    CGFloat mix = 1.0;

    if ([transition isKindOfClass:[NSDictionary class]]) {
        mix = PDThemeTransition(name, rect, matched, part, transition, &from);
    }
    if (from != nil && mix < 1.0) {
        CGContextSetAlpha(context, alpha * (1.0 - mix));
        [from drawInRect:rect];
        alpha *= mix;
    }
    if (alpha < 1.0) {
        CGContextSetAlpha(context, alpha);
    }
    [part drawInRect:rect];
    CGContextRestoreGState(context);
    return YES;
}

- (NSImage *)iconNamed:(NSString *)name
{
    NSString *key;
    id icon;

    if ([name length] == 0) {
        return nil;
    }
    if (_directory == nil) {
        return [_parent iconNamed:name];
    }
    key = [@"icon:" stringByAppendingString:name];
    pthread_mutex_lock(&sCacheLock);
    icon = [[[_found objectForKey:key] retain] autorelease];
    pthread_mutex_unlock(&sCacheLock);
    if (icon == nil) {
        NSString *base = [_directory stringByAppendingPathComponent:@"Icons"];

        for (NSString *type in @[ @"png", @"tiff", @"icns" ]) {
            NSString *file = [base stringByAppendingPathComponent:[name stringByAppendingPathExtension:type]];

            if ([[NSFileManager defaultManager] fileExistsAtPath:file]) {
                icon = [[[NSImage alloc] initWithContentsOfFile:file] autorelease];
                break;
            }
        }
        if (icon == nil) {
            icon = [_parent iconNamed:name] ?: (id)[NSNull null];
        }
        pthread_mutex_lock(&sCacheLock);
        [_found setObject:icon forKey:key];
        pthread_mutex_unlock(&sCacheLock);
    }
    return (icon == [NSNull null]) ? nil : icon;
}

- (NSString *)fontNameFor:(NSString *)role
{
    id name = [_fonts objectForKey:role];

    if ([name isKindOfClass:[NSString class]]) {
        return name;
    }
    return [_parent fontNameFor:role];
}

- (NSColor *)fileColorNamed:(NSString *)name dark:(BOOL)dark
{
    id value = [_fileColors objectForKey:name];
    NSString *key;
    id color;

    if (value == nil) {
        return nil;
    }
    key = [NSString stringWithFormat:@"color:%@:%d", name, dark];
    pthread_mutex_lock(&sCacheLock);
    color = [[[_found objectForKey:key] retain] autorelease];
    pthread_mutex_unlock(&sCacheLock);
    if (color == nil) {
        color = [self colorNamed:name dark:dark] ?: (id)[NSNull null];
        pthread_mutex_lock(&sCacheLock);
        [_found setObject:color forKey:key];
        pthread_mutex_unlock(&sCacheLock);
    }
    return (color == [NSNull null]) ? nil : color;
}

- (BOOL)drawPartNamed:(NSString *)name inRect:(NSRect)rect
{
    NSInterfacePart *part = [self partNamed:name];

    if (part == nil) {
        return NO;
    }
    [part drawInRect:rect];
    return YES;
}

@end

CGFloat PDThemeMetric(NSString *name)
{
    return [[NSInterfaceTheme currentTheme] metricNamed:name];
}

NSColor *PDThemeColor(NSString *name, BOOL dark)
{
    return [[NSInterfaceTheme currentTheme] colorNamed:name dark:dark];
}

BOOL PDThemeDrawPart(NSString *name, NSString *state, NSRect rect, BOOL flipped, BOOL dark)
{
    return [[NSInterfaceTheme currentTheme] drawPartNamed:name state:state inRect:rect flipped:flipped dark:dark];
}

NSImage *PDThemeIcon(NSString *name)
{
    return [[NSInterfaceTheme currentTheme] iconNamed:name];
}

NSString *PDThemeFontName(NSString *role)
{
    return [[NSInterfaceTheme currentTheme] fontNameFor:role];
}

NSColor *PDThemeSystemColor(NSString *name, BOOL dark)
{
    return [[NSInterfaceTheme currentTheme] fileColorNamed:name dark:dark];
}

BOOL PDThemeDrawPartWithAlpha(NSString *name, NSString *state, NSRect rect, BOOL flipped, BOOL dark, CGFloat alpha)
{
    return [[NSInterfaceTheme currentTheme] drawPartNamed:name state:state inRect:rect flipped:flipped dark:dark alpha:alpha];
}

BOOL PDThemeHasPart(NSString *name)
{
    return [[NSInterfaceTheme currentTheme] partNamed:name] != nil;
}
