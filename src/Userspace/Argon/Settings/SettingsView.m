/*
 * SettingsView.m - the Settings window: home tiles, panes, breadcrumbs and search.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import "SettingsView.h"
#import "SettingsData.h"
#import "PDWiFiUI.h"
#import "AccountSheet.h"
#import "SoundPane.h"
#import "PDDesktopPicture.h"
#include "pdaccounts_client.h"
#include <errno.h>
#include <math.h>
#include <pwd.h>
#include <string.h>
#include <Carbon/Carbon.h>
#include <CoreGraphics/CGDirectDisplay_puredarwin.h>
#include <IOKit/IOKitLib.h>
#include "pdsys.h"
#include "pdpanel.h"

// sizes from the demo's settings window
#define TB_H 38
#define PAD 22
#define TILE_MIN 150
#define TILE_GAP 10
#define TILE_H 60
#define ROW_MIN 38
#define CARD_R 9
#define BANNER_H 116
#define LINE_SCROLL 24

typedef void (^HitBlock)(NSPoint p, BOOL dragging);
typedef void (^DrawBlock)(NSRect r);

// a colour that never changes, for previews that show one appearance whatever the current one is
static NSColor *fixed(int r, int g, int b)
{
    return [NSColor colorWithCalibratedRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:1];
}

// the light palette and what each colour turns into in the dark, after the demo's dark rules
static const struct { unsigned light, dark; } palette[] = {
    { 0x1b1b1b, 0xe6e6e6 }, { 0x4a4a4a, 0xc8c8c8 }, { 0x6e6e6e, 0xa0a0a0 }, { 0x8a8a8a, 0x969696 },
    { 0xf4f1ee, 0x242224 }, { 0xf0ebe6, 0x3c383a }, { 0xf1ece7, 0x3a3537 }, { 0xd8d3ce, 0x4a4547 },
    { 0xdcd6d0, 0x1c1c1c }, { 0xc4c4c4, 0x555555 }, { 0x555555, 0xc4c4c4 }, { 0xfbfbfb, 0x3a3a3c },
    { 0xc9c2bb, 0x5a5456 }, { 0x9a8b7e, 0xa8998c }, { 0x8a7d72, 0x9a8d82 }, { 0x6b5d52, 0xd8ccc2 },
    { 0xb9aea4, 0x7a6f66 },
};

static BOOL darkNow(void)
{
    return [[NSAppearance currentDrawingAppearance] _isDark];
}

static BOOL contrastNow(void)
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast];
}

// palette colours follow the appearance, the rest are fixed
static NSColor *rgb(int r, int g, int b)
{
    // the greys of labels and headings
    static const unsigned faint[] = { 0x8a8a8a, 0x6e6e6e, 0x9a8b7e, 0x8a7d72, 0x6b5d52, 0xb9aea4 };
    unsigned light = (unsigned)(r << 16 | g << 8 | b);

    if (contrastNow()) {
        for (unsigned i = 0; i < sizeof(faint) / sizeof(faint[0]); i++) {
            if (faint[i] == light)
                return darkNow() ? fixed(0xd8, 0xd8, 0xd8) : fixed(0x3c, 0x3c, 0x3c);
        }
    }
    for (unsigned i = 0; i < sizeof(palette) / sizeof(palette[0]); i++) {
        if (palette[i].light != light)
            continue;
        unsigned dark = palette[i].dark;
        return [NSColor colorWithName:nil dynamicProvider:^NSColor *(NSAppearance *a) {
            unsigned v = [a _isDark] ? dark : light;
            return fixed(v >> 16, (v >> 8) & 0xff, v & 0xff);
        }];
    }
    return fixed(r, g, b);
}

// cards and controls sitting on the window background
static NSColor *surface(void)
{
    return darkNow() ? fixed(0x30, 0x2d, 0x2f) : [NSColor whiteColor];
}

// the outline of cards and controls with increased contrast
static NSColor *contrastEdge(void)
{
    return darkNow() ? fixed(0xb8, 0xb8, 0xb8) : fixed(0x50, 0x50, 0x50);
}

static NSColor *rgba(int r, int g, int b, CGFloat a)
{
    return [NSColor colorWithCalibratedRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:a];
}

static NSFont *font(NSString *name, CGFloat size)
{
    NSFont *f = [NSFont fontWithName:name size:size];

    return f != nil ? f : [NSFont systemFontOfSize:size];
}

// per-category draw time, logged with PD_SETTINGS_TRACE
static double tBanner, tGlyph, tText, tCard;
#define TSTART NSDate *_t0 = [NSDate date]
#define TEND(acc) (acc) += -[_t0 timeIntervalSinceNow] * 1000

// the same few faces, sizes and colours every draw, built once
static NSDictionary *attrs(NSString *face, CGFloat size, NSColor *color)
{
    static NSMutableDictionary *cache;
    NSString *key = [NSString stringWithFormat:@"%@|%g|%@", face, size, color];
    NSDictionary *a = cache[key];

    if (a != nil)
        return a;
    if (cache == nil)
        cache = [[NSMutableDictionary alloc] init];
    a = @{ NSFontAttributeName: font(face, size), NSForegroundColorAttributeName: color };
    cache[key] = a;
    return a;
}

static NSImage *image(NSString *name)
{
    static NSMutableDictionary *cache;
    NSImage *img;

    if (cache == nil)
        cache = [[NSMutableDictionary alloc] init];
    if ((img = cache[name]) == nil) {
        NSString *path = [name isAbsolutePath] ? name : [[NSBundle mainBundle] pathForResource:name ofType:@"png"];

        img = path != nil ? [[[NSImage alloc] initWithContentsOfFile:path] autorelease] : nil;
        if (img == nil)
            return nil;
        cache[name] = img;
    }
    return img;
}

// draws an image to fill a rect, cropped to keep its aspect
static void drawFilled(NSImage *img, NSRect r)
{
    NSSize s = [img size];
    CGFloat scale;
    NSRect from;

    if (img == nil || s.width <= 0 || s.height <= 0)
        return;
    scale = MAX(NSWidth(r) / s.width, NSHeight(r) / s.height);
    from.size = NSMakeSize(NSWidth(r) / scale, NSHeight(r) / scale);
    from.origin = NSMakePoint((s.width - from.size.width) / 2, (s.height - from.size.height) / 2);
    [img drawInRect:r fromRect:from operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}

// the wallpaper laid out on the screen once, as the Dock lays it out, built on a background queue so the window
// never waits for the JPEG. The banner then crops it 1:1 instead of resampling the full picture every draw.
// The bitmap is a whole number of pixels, padded to 16 of them a row and given that row length explicitly, so a
// drawing path that assumes a padded stride and one that assumes width * 4 read the same rows. A screen width
// whose row was not a multiple of 64 bytes drew the cache sheared into a parallelogram
static NSImage *bannerPicture(NSString *path, PDDesktopMode mode, NSColor *color, NSSize screen, NSView *view)
{
    static NSImage *ready;
    static NSString *readyKey, *buildingKey;
    // by the colour's values, its description names an address that is another one at every draw
    NSColor *rgb = [color colorUsingColorSpaceName:NSDeviceRGBColorSpace];
    NSString *key = [NSString stringWithFormat:@"%@|%d|%g %g %g|%gx%g", path, (int)mode, [rgb redComponent], [rgb greenComponent],
                                               [rgb blueComponent], screen.width, screen.height];

    if (ready != nil && [readyKey isEqualToString:key])
        return ready;
    if ([buildingKey isEqualToString:key] || screen.width < 1 || screen.height < 1)
        return nil;
    [buildingKey release];
    buildingKey = [key copy];
    [view retain];
    [color retain];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        NSImage *full = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];
        NSInteger w = (NSInteger)ceil(screen.width), h = (NSInteger)ceil(screen.height), padded = (w + 15) & ~(NSInteger)15;
        NSImage *built = nil;

        if (full != nil && [full size].width > 0 && [full size].height > 0) {
            NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:(int)padded pixelsHigh:(int)h
                                                                          bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                                         colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:(int)(padded * 4) bitsPerPixel:32] autorelease];
            NSRect area = NSMakeRect(0, 0, w, h);

            [NSGraphicsContext saveGraphicsState];
            [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
            PDDesktopDraw(full, mode, color, area, area, NO);
            [NSGraphicsContext restoreGraphicsState];
            built = [[NSImage alloc] initWithSize:NSMakeSize(padded, h)];
            [built addRepresentation:rep];
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            if (built != nil && [buildingKey isEqualToString:key]) {
                [ready release];
                ready = built;
                [readyKey release];
                readyKey = [key copy];
                [view setNeedsDisplay:YES];
            } else {
                [built release];
            }
            [view release];
            [color release];
        });
        [pool release];
    });
    return nil;
}

// the part of the screen-sized cache that falls inside clip, 1:1. The cache is wider than the screen by its row
// padding, only its first screen-width columns are the picture
static void drawPinned(NSImage *img, NSRect screen, NSRect clip)
{
    PDDesktopDrawPiece(img, NSMakeSize(ceil(NSWidth(screen)), ceil(NSHeight(screen))),
                       NSMakeRect(NSMinX(screen), NSMinY(screen), ceil(NSWidth(screen)), ceil(NSHeight(screen))), clip, YES);
}

// boot-args split on whitespace, empty pieces dropped
static NSMutableArray *bootWords(void)
{
    NSMutableArray *words = [NSMutableArray array];

    for (NSString *w in [PDBootArgs() componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceCharacterSet]]) {
        if ([w length] > 0)
            [words addObject:w];
    }
    return words;
}

// each try is a full text layout, so the answer is kept for the next draw
static NSString *fitted(NSString *text, NSDictionary *a, CGFloat width)
{
    static NSMutableDictionary *cache;
    NSFont *f = a[NSFontAttributeName];
    NSString *key = [NSString stringWithFormat:@"%@|%@|%g|%g", text, [f fontName], [f pointSize], width];
    NSString *result = cache[key];
    NSUInteger n = [text length];

    if (result != nil)
        return result;
    if (cache == nil)
        cache = [[NSMutableDictionary alloc] init];
    result = @"…";
    if ([text sizeWithAttributes:a].width <= width)
        result = text;
    while (result != text && n > 1) {
        NSString *cut = [[text substringToIndex:--n] stringByAppendingString:@"…"];

        if ([cut sizeWithAttributes:a].width <= width) {
            result = cut;
            break;
        }
    }
    if ([cache count] > 2000)
        [cache removeAllObjects];
    cache[key] = result;
    return result;
}

// macOS's AppleAccentColor numbers, in the demo's swatch order
static const struct { int value; int r, g, b; } accents[] = {
    { 4, 0x2f, 0x6f, 0xdb }, { 5, 0x9b, 0x4f, 0xd1 }, { 6, 0xe0, 0x45, 0x7b }, { 0, 0xe5, 0x48, 0x3f },
    { 1, 0xf0, 0x8a, 0x24 }, { 2, 0xf2, 0xc2, 0x30 }, { 3, 0x4c, 0xae, 0x4f }, { -1, 0x8c, 0x8c, 0x8c },
};

static int accentValue(void)
{
    id v = PDGlobalPref(@"AppleAccentColor");

    return v != nil ? [v intValue] : 4;
}

static NSColor *accent(void)
{
    int v = accentValue();

    for (unsigned i = 0; i < sizeof(accents) / sizeof(accents[0]); i++) {
        if (accents[i].value == v)
            return rgb(accents[i].r, accents[i].g, accents[i].b);
    }
    return rgb(0x2f, 0x6f, 0xdb);
}

// id, name, subtitle, icon, glyph colour (nil draws the icon itself)
static NSArray *sections(void)
{
    return @[
        @[ NSLocalizedString(@"You", @""), @[ @[ @"appearance", NSLocalizedString(@"Appearance", @""), NSLocalizedString(@"Theme and dock", @""), @"pref-display" ],
                      @[ @"wallpaper", NSLocalizedString(@"Desktop & Wallpaper", @""), NSLocalizedString(@"Picture, layout and colour", @""), @"pref-display" ],
                      @[ @"users", NSLocalizedString(@"Users & Groups", @""), NSLocalizedString(@"Accounts and passwords", @""), @"pref-user" ],
                      @[ @"accessibility", NSLocalizedString(@"Accessibility", @""), NSLocalizedString(@"Contrast, zoom and typing", @""), @"accessibility", @"3d8fe6" ] ] ],
        @[ NSLocalizedString(@"System", @""), @[ @[ @"boot", NSLocalizedString(@"Startup & Boot", @""), NSLocalizedString(@"Boot args and disk", @""), @"settings" ],
                         @[ @"services", NSLocalizedString(@"Services", @""), NSLocalizedString(@"launchd daemons", @""), @"terminal" ],
                         @[ @"kexts", NSLocalizedString(@"Kernel Extensions", @""), NSLocalizedString(@"Kernel collection", @""), @"folder" ],
                         @[ @"session", NSLocalizedString(@"Session", @""), NSLocalizedString(@"Compositor and windows", @""), @"pref-software" ] ] ],
        @[ NSLocalizedString(@"Hardware", @""), @[ @[ @"displays", NSLocalizedString(@"Displays", @""), NSLocalizedString(@"Resolution", @""), @"pref-display" ],
                           @[ @"network", NSLocalizedString(@"Network", @""), NSLocalizedString(@"Wireless and Ethernet", @""), @"wifi", @"3d8fe6" ],
                           @[ @"sound", NSLocalizedString(@"Sound", @""), NSLocalizedString(@"Output devices", @""), @"volume", @"e2777a" ],
                           @[ @"power", NSLocalizedString(@"Power", @""), NSLocalizedString(@"Battery and sleep", @""), @"pref-power" ],
                           @[ @"input", NSLocalizedString(@"Mouse & Keyboard", @""), NSLocalizedString(@"Pointer and keys", @""), @"pref-mouse" ] ] ],
        @[ NSLocalizedString(@"Region", @""), @[ @[ @"clock", NSLocalizedString(@"Date & Time", @""), NSLocalizedString(@"Clock and time zone", @""), @"pref-locale" ],
                         @[ @"about", NSLocalizedString(@"About", @""), NSLocalizedString(@"Darwin and xnu", @""), @"settings" ] ] ],
    ];
}

static NSArray *paneInfo(NSString *pane)
{
    for (NSArray *s in sections()) {
        for (NSArray *p in s[1]) {
            if ([p[0] isEqualToString:pane])
                return p;
        }
    }
    return nil;
}

@interface SettingsHit : NSObject {
@public
    NSRect rect;
    HitBlock block;
    // a slider's track and where its knob is, for the arrow keys
    NSRect track;
    CGFloat value;
}
@end

@implementation SettingsHit
- (void)dealloc
{
    [block release];
    [super dealloc];
}
@end

@implementation SettingsView

- (instancetype)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]) == nil)
        return nil;
    _pane = @"home";
    _history = [[NSMutableArray alloc] init];
    _search = [[NSMutableString alloc] init];
    _hits = [[NSMutableArray alloc] init];
    _focus = -1;
    [self setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screenChanged:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];
    // the banner shows the wallpaper behind the window, so it follows the window around
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(windowMoved:)
                                                 name:NSWindowDidMoveNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(wifiChanged:)
                                                 name:PDWiFiChangedNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(soundChanged:)
                                                 name:PDSoundChangedNotification object:nil];
    pdpanel_watch(panelChanged, self);
    return self;
}

- (void)dealloc
{
    [_pane release];
    [_history release];
    [_search release];
    [_hits release];
    [_drag release];
    [_message release];
    [_daemons release];
    [_kexts release];
    [_bootArgs release];
    [_displayModes release];
    [_drmModes release];
    [_drmKey release];
    [_displayIdentity release];
    [_compositorKey release];
    [_keepMode release];
    [_revertMode release];
    [_revertTimer invalidate];
    [_accounts release];
    [_groups release];
    [self lock];
    [_wifiScan invalidate];
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [super dealloc];
}

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

- (void)setMessage:(NSString *)message
{
    [_message release];
    _message = [message copy];
}

// the session pane's render devices, @[ value, name ] pairs
static NSArray *renderChoices;

// panes that read the system load it when they open, so the window stays quick
- (void)loadPane:(NSString *)pane
{
    NSDate *started = [NSDate date];

    [self setMessage:nil];
    if ([pane isEqualToString:@"services"]) {
        [_daemons release];
        _daemons = [PDLaunchDaemons() retain];
    } else if ([pane isEqualToString:@"kexts"]) {
        [_kexts release];
        _kexts = [PDKernelExtensions() retain];
    } else if ([pane isEqualToString:@"boot"]) {
        [_bootArgs release];
        _bootArgs = [bootWords() retain];
    } else if ([pane isEqualToString:@"session"]) {
        [renderChoices release];
        renderChoices = [PDRenderChoices() retain];
    } else if ([pane isEqualToString:@"users"]) {
        [self loadAccounts];
    } else if ([pane isEqualToString:@"displays"]) {
        [_displayModes release];
        _displayModes = (NSArray *)CGDisplayCopyAllDisplayModes(CGMainDisplayID(), NULL);
        [self loadDrmModes];
    }
    // the network pane keeps its list of networks fresh while it is open
    [_wifiScan invalidate];
    _wifiScan = nil;
    if ([pane isEqualToString:@"network"]) {
        [[PDWiFi shared] refresh];
        [[PDWiFi shared] scan];
        _wifiScan = [NSTimer scheduledTimerWithTimeInterval:20 target:self selector:@selector(wifiRescan:) userInfo:nil repeats:YES];
    }
    if (getenv("PD_SETTINGS_TRACE") != NULL)
        NSLog(@"Settings: load %@ %.1f ms", pane, -[started timeIntervalSinceNow] * 1000);
}

- (void)wifiRescan:(NSTimer *)t
{
    if ([[PDWiFi shared] powered])
        [[PDWiFi shared] scan];
}

// a change from another process arrives without an event, so the pane draws now, and a join in
// progress keeps redrawing so its spinner turns
static NSTimer *wifiSpin;
// where the spinner was last drawn: only that is redrawn while it turns, the whole pane flickered
static NSRect wifiSpinRect;

- (void)wifiSpinTick:(NSTimer *)t
{
    if ([_pane isEqualToString:@"network"] && !NSIsEmptyRect(wifiSpinRect))
        [self displayRect:NSInsetRect(wifiSpinRect, -2, -2)];
}

- (void)wifiChanged:(NSNotification *)note
{
    BOOL busy = [PDWiFi shared].busy != nil;

    if (busy && wifiSpin == nil)
        wifiSpin = [[NSTimer scheduledTimerWithTimeInterval:0.1 target:self selector:@selector(wifiSpinTick:)
                                                  userInfo:nil repeats:YES] retain];
    else if (!busy && wifiSpin != nil) {
        [wifiSpin invalidate];
        [wifiSpin release];
        wifiSpin = nil;
        wifiSpinRect = NSZeroRect;
    }
    if ([_pane isEqualToString:@"network"])
        [self display];
}

// a change from another process arrives without an event, so the pane draws now
- (void)soundChanged:(NSNotification *)note
{
    if ([_pane isEqualToString:@"sound"])
        [self display];
}

// the brightness keys and the menu bar's slider
static void panelChanged(void *view)
{
    SettingsView *v = view;

    if ([v->_pane isEqualToString:@"displays"])
        [v setNeedsDisplay:YES];
}

- (void)windowMoved:(NSNotification *)note
{
    if ([note object] != [self window] || ![_pane isEqualToString:@"home"] || [_search length] > 0)
        return;
    [self setNeedsDisplayInRect:NSMakeRect(0, TB_H + 1 - _scroll, NSWidth([self bounds]), BANNER_H)];
}

// the switch lands later, when the compositor has resized the screen
- (void)screenChanged:(NSNotification *)note
{
    if ([_pane isEqualToString:@"displays"])
        [self loadPane:_pane];
    [self setNeedsDisplay:YES];
}

- (void)showPane:(NSString *)pane
{
    if (paneInfo(pane) == nil)
        pane = @"home";
    if (![pane isEqualToString:_pane])
        [_history addObject:_pane];
    [_pane release];
    _pane = [pane copy];
    _scroll = 0;
    _focus = -1;
    [self loadPane:pane];
    [self setNeedsDisplay:YES];
}

- (IBAction)goBack:(id)sender
{
    NSString *pane;

    if ([_history count] == 0)
        return;
    pane = [[[_history lastObject] retain] autorelease];
    [_history removeLastObject];
    [_pane release];
    _pane = [pane copy];
    _scroll = 0;
    _focus = -1;
    [self loadPane:pane];
    [self setNeedsDisplay:YES];
}

- (IBAction)goHome:(id)sender
{
    [self showPane:@"home"];
}

- (IBAction)find:(id)sender
{
    _searchActive = YES;
    _focus = -1;
    [self setNeedsDisplay:YES];
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    if ([item action] == @selector(goBack:))
        return [_history count] > 0;
    return YES;
}

- (void)hit:(NSRect)r block:(HitBlock)block
{
    SettingsHit *h = [[[SettingsHit alloc] init] autorelease];

    h->rect = r;
    h->block = [block copy];
    [_hits addObject:h];
}

// a row in a card: its height and how it draws itself into the rect it gets
- (NSDictionary *)row:(CGFloat)height draw:(DrawBlock)draw
{
    return @{ @"h": @(height), @"draw": [[draw copy] autorelease] };
}

- (void)drawLabel:(NSString *)label sub:(NSString *)sub in:(NSRect)r code:(BOOL)code
{
    NSDictionary *main = attrs(@"Inter-Regular", 13, rgb(0x1b, 0x1b, 0x1b));
    NSDictionary *small = code ? attrs(@"SourceCodePro-Regular", 11, rgb(0x8a, 0x7d, 0x72)) : attrs(@"Inter-Regular", 11, rgb(0x8a, 0x8a, 0x8a));
    CGFloat lh = 16, sh = sub != nil ? 14 : 0;
    CGFloat y = NSMinY(r) + floor((NSHeight(r) - lh - sh) / 2);

    [fitted(label, main, NSWidth(r)) drawAtPoint:NSMakePoint(NSMinX(r), y) withAttributes:main];
    if (sub != nil)
        [fitted(sub, small, NSWidth(r)) drawAtPoint:NSMakePoint(NSMinX(r), y + lh) withAttributes:small];
}

- (NSDictionary *)valueRow:(NSString *)label value:(NSString *)value
{
    return [self row:ROW_MIN draw:^(NSRect r) {
        NSDictionary *a = attrs(@"Inter-Regular", 13, rgb(0x6e, 0x6e, 0x6e));
        NSString *v = fitted(value ?: @"", a, NSWidth(r) * 0.62);
        NSSize s = [v sizeWithAttributes:a];

        [self drawLabel:label sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), NSWidth(r) - 24 - s.width - 12, NSHeight(r)) code:NO];
        [v drawAtPoint:NSMakePoint(NSMaxX(r) - 12 - s.width, NSMinY(r) + floor((NSHeight(r) - s.height) / 2)) withAttributes:a];
    }];
}

- (void)drawSwitch:(NSRect)r on:(BOOL)on enabled:(BOOL)enabled
{
    NSRect knob = NSMakeRect(on ? NSMaxX(r) - 17 : NSMinX(r) + 2, NSMinY(r) + 2, 15, 15);

    if (contrastNow()) {
        [contrastEdge() setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, -1, -1) xRadius:10.5 yRadius:10.5] fill];
    }
    [(on ? accent() : rgb(0xd8, 0xd3, 0xce)) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:9.5 yRadius:9.5] fill];
    [[NSColor colorWithCalibratedWhite:0 alpha:0.18] setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSOffsetRect(knob, 0, 0.8)] fill];
    [[NSColor whiteColor] setFill];
    [[NSBezierPath bezierPathWithOvalInRect:knob] fill];
    if (!enabled) {
        [[NSColor colorWithCalibratedWhite:1 alpha:0.5] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, -1, -1) xRadius:10 yRadius:10] fill];
    }
}

- (NSDictionary *)switchRow:(NSString *)label sub:(NSString *)sub code:(BOOL)code dot:(NSColor *)dot
                         on:(BOOL)on enabled:(BOOL)enabled toggle:(void (^)(BOOL))toggle
{
    return [self row:(sub != nil ? 46 : ROW_MIN) draw:^(NSRect r) {
        NSRect sw = NSMakeRect(NSMaxX(r) - 12 - 32, NSMidY(r) - 9.5, 32, 19);
        CGFloat x = NSMinX(r) + 12;

        if (dot != nil) {
            [dot setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x, NSMinY(r) + floor((NSHeight(r) - (sub != nil ? 30 : 16)) / 2) + 4, 8, 8)] fill];
            x += 14;
        }
        [self drawLabel:label sub:sub in:NSMakeRect(x, NSMinY(r), NSMinX(sw) - 12 - x, NSHeight(r)) code:code];
        [self drawSwitch:sw on:on enabled:enabled];
        if (enabled) {
            [self hit:NSInsetRect(sw, -4, -6) block:^(NSPoint p, BOOL dragging) {
                if (!dragging)
                    toggle(!on);
            }];
        }
    }];
}

- (NSDictionary *)sliderRow:(NSString *)label value:(CGFloat)value change:(void (^)(CGFloat, BOOL))change
{
    return [self row:ROW_MIN draw:^(NSRect r) {
        NSRect track = NSMakeRect(NSMaxX(r) - 12 - 200, NSMidY(r) - 2, 200, 4);
        CGFloat kx = NSMinX(track) + value * NSWidth(track);

        [self drawLabel:label sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), NSMinX(track) - 24 - NSMinX(r), NSHeight(r)) code:NO];
        [rgb(0xd8, 0xd3, 0xce) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:track xRadius:2 yRadius:2] fill];
        [accent() setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMinX(track), NSMinY(track), kx - NSMinX(track), 4) xRadius:2 yRadius:2] fill];
        [[NSColor colorWithCalibratedWhite:0 alpha:0.2] setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(kx - 8, NSMidY(r) - 7.5, 16, 16)] fill];
        [[NSColor whiteColor] setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(kx - 7.5, NSMidY(r) - 8, 15, 15)] fill];
        if (contrastNow()) {
            NSBezierPath *line = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(track, -1, -1) xRadius:3 yRadius:3];
            NSBezierPath *knob = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(kx - 7.5, NSMidY(r) - 8, 15, 15)];

            // the knob covers the line, its own edge is the strongest
            [rgb(0x1b, 0x1b, 0x1b) setStroke];
            [line stroke];
            [[NSColor whiteColor] setFill];
            [knob fill];
            [fixed(0, 0, 0) setStroke];
            [knob setLineWidth:2];
            [knob stroke];
        }
        [self hit:NSMakeRect(NSMinX(track) - 8, NSMinY(r), NSWidth(track) + 16, NSHeight(r)) block:^(NSPoint p, BOOL dragging) {
            change(MIN(MAX((p.x - NSMinX(track)) / NSWidth(track), 0), 1), dragging);
        }];
        ((SettingsHit *)[_hits lastObject])->track = track;
        ((SettingsHit *)[_hits lastObject])->value = value;
    }];
}

- (void)popupPicked:(NSMenuItem *)item
{
    void (^pick)(void) = [item representedObject];

    pick();
}

// a Tahoe capsule control, the same fill and hairline AppKit's push buttons use
static void drawCapsule(NSRect b, BOOL primary)
{
    NSRect body = NSInsetRect(b, 0.5, 0.5);
    NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:body xRadius:NSHeight(body) / 2 yRadius:NSHeight(body) / 2];

    if (primary) {
        [accent() setFill];
        [shape fill];
        return;
    }
    [(darkNow() ? [NSColor colorWithCalibratedWhite:1 alpha:0.14] : [NSColor colorWithCalibratedWhite:1 alpha:0.9]) setFill];
    [shape fill];
    [(contrastNow() ? contrastEdge() : [NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:darkNow() ? 0.12 : 0.18]) setStroke];
    [shape setLineWidth:contrastNow() ? 1 : 0.75];
    [shape stroke];
}

// a pop-up button like macOS's, the menu opens over it with the chosen item under the pointer
- (NSDictionary *)popupRow:(NSString *)label items:(NSArray *)items selected:(NSUInteger)selected pick:(void (^)(NSUInteger))pick
{
    return [self row:ROW_MIN draw:^(NSRect r) {
        NSDictionary *a = attrs(@"Inter-Regular", 12, rgb(0x1b, 0x1b, 0x1b));
        NSString *title = selected < [items count] ? items[selected] : @"";
        CGFloat w = 0;

        for (NSString *i in items)
            w = MAX(w, [i sizeWithAttributes:a].width);

        NSRect b = NSMakeRect(NSMaxX(r) - 12 - w - 38, NSMidY(r) - 11, w + 38, 22);
        NSBezierPath *chevron = [NSBezierPath bezierPath];
        CGFloat cx = NSMaxX(b) - 14, cy = NSMidY(b);

        [self drawLabel:label sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), NSMinX(b) - 24 - NSMinX(r), NSHeight(r)) code:NO];
        drawCapsule(b, NO);
        [title drawAtPoint:NSMakePoint(NSMinX(b) + 12, NSMidY(b) - 8) withAttributes:a];
        [chevron moveToPoint:NSMakePoint(cx - 3, cy - 2)];
        [chevron lineToPoint:NSMakePoint(cx, cy - 5)];
        [chevron lineToPoint:NSMakePoint(cx + 3, cy - 2)];
        [chevron moveToPoint:NSMakePoint(cx - 3, cy + 2)];
        [chevron lineToPoint:NSMakePoint(cx, cy + 5)];
        [chevron lineToPoint:NSMakePoint(cx + 3, cy + 2)];
        [chevron setLineWidth:1.3];
        [rgb(0x4a, 0x4a, 0x4a) setStroke];
        [chevron stroke];
        [self hit:b block:^(NSPoint p, BOOL dragging) {
            NSMenu *menu = [[[NSMenu alloc] initWithTitle:label] autorelease];
            NSMenuItem *chosen = nil;

            // opens on the press like a pop-up button, the menu then owns the drag and the release
            if (!dragging || [NSApp currentEvent] == nil ||
                ([[NSApp currentEvent] type] != NSLeftMouseDown && [[NSApp currentEvent] type] != NSKeyDown))
                return;
            for (NSUInteger i = 0; i < [items count]; i++) {
                NSMenuItem *item = [menu addItemWithTitle:items[i] action:@selector(popupPicked:) keyEquivalent:@""];

                [item setTarget:self];
                [item setRepresentedObject:[[^{ pick(i); } copy] autorelease]];
                if (i == selected) {
                    [item setState:NSOnState];
                    chosen = item;
                }
            }
            [menu popUpMenuPositioningItem:chosen atLocation:NSMakePoint(NSMinX(b) + 4, NSMidY(b)) inView:self];
            [_drag release];
            _drag = nil;
        }];
    }];
}

- (NSDictionary *)buttonRow:(NSString *)title note:(NSString *)note action:(void (^)(void))action
{
    return [self buttonRow:title note:note primary:NO action:action];
}

// primary rows carry the accent fill with white text, like a default button
- (NSDictionary *)buttonRow:(NSString *)title note:(NSString *)note primary:(BOOL)primary action:(void (^)(void))action
{
    return [self row:ROW_MIN + 4 draw:^(NSRect r) {
        NSDictionary *a = attrs(@"Inter-Regular", 12, primary ? [NSColor whiteColor] : rgb(0x1b, 0x1b, 0x1b));
        NSSize s = [title sizeWithAttributes:a];
        NSRect b = NSMakeRect(NSMaxX(r) - 12 - s.width - 28, NSMidY(r) - 11, s.width + 28, 22);

        if (note != nil)
            [self drawLabel:note sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), NSMinX(b) - 24 - NSMinX(r), NSHeight(r)) code:NO];
        drawCapsule(b, primary);
        [title drawAtPoint:NSMakePoint(NSMinX(b) + 14, NSMinY(b) + floor((22 - s.height) / 2)) withAttributes:a];
        [self hit:b block:^(NSPoint p, BOOL dragging) {
            if (!dragging)
                action();
        }];
    }];
}

// the demo's card: white, rounded, a hairline ring, rows split by faint rules
- (CGFloat)card:(NSArray *)rows at:(CGFloat)y
{
    CGFloat x = PAD, w = NSWidth([self bounds]) - 2 * PAD, h = 0, ry;
    NSRect box;

    for (NSDictionary *row in rows)
        h += [row[@"h"] doubleValue];
    box = NSMakeRect(x, y, w, h);
    [(contrastNow() ? contrastEdge() : darkNow() ? [NSColor colorWithCalibratedWhite:1 alpha:0.06] : rgba(80, 50, 30, 0.1)) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(box, -1, -1) xRadius:CARD_R + 1 yRadius:CARD_R + 1] fill];
    [surface() setFill];
    [[NSBezierPath bezierPathWithRoundedRect:box xRadius:CARD_R yRadius:CARD_R] fill];
    ry = y;
    for (NSUInteger i = 0; i < [rows count]; i++) {
        CGFloat rh = [rows[i][@"h"] doubleValue];

        if (i > 0) {
            [rgb(0xf0, 0xeb, 0xe6) setFill];
            NSRectFill(NSMakeRect(x + 12, ry, w - 24, 1));
        }
        ((DrawBlock)rows[i][@"draw"])(NSMakeRect(x, ry, w, rh));
        ry += rh;
    }
    return y + h + 14;
}

- (CGFloat)title:(NSString *)text at:(CGFloat)y
{
    NSMutableAttributedString *s = [[[NSMutableAttributedString alloc] initWithString:[text uppercaseString]
                                                                           attributes:attrs(@"Inter-SemiBold", 11, rgb(0x9a, 0x8b, 0x7e))] autorelease];

    [s addAttribute:NSKernAttributeName value:@(0.66) range:NSMakeRange(0, [s length])];
    [s drawAtPoint:NSMakePoint(PAD + 2, y)];
    return y + 20;
}

- (CGFloat)lead:(NSString *)text at:(CGFloat)y
{
    [text drawAtPoint:NSMakePoint(PAD, y) withAttributes:attrs(@"Inter-Regular", 12, rgb(0x6e, 0x6e, 0x6e))];
    return y + 28;
}

// the wallpaper behind the banner is pinned to the screen, so it lines up with the desktop around the window
- (void)drawBanner:(NSRect)r
{
    NSString *path = PDDesktopPicturePath(PDPref(PDDockDomain, @"DesktopPicture"));
    NSRect screen = [[NSScreen mainScreen] frame], win = [[self window] frame];
    NSRect pinned = NSMakeRect(NSMinX(screen) - NSMinX(win), NSMaxY(win) - NSMaxY(screen), NSWidth(screen), NSHeight(screen));
    NSDictionary *white = attrs(@"Inter-Regular", 12, [NSColor colorWithCalibratedWhite:1 alpha:0.92]);
    NSString *host = [NSString stringWithFormat:@"%@ · %@", PDHostName(), NSUserName() ?: @"root"];
    NSSize hs = [host sizeWithAttributes:white];
    NSImage *logo = image(@"beak-white");

    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:r];
    [PDDesktopColorNamed(PDPref(PDDockDomain, @"DesktopColor")) setFill];
    NSRectFill(r);
    // the picture is decoded and scaled off the main thread, until then the banner shows its tint alone
    NSImage *picture = path != nil ? bannerPicture(path, PDDesktopModeNamed(PDPref(PDDockDomain, @"DesktopPictureMode")),
                                                 PDDesktopColorNamed(PDPref(PDDockDomain, @"DesktopColor")), screen.size, self) : nil;

    if (picture != nil)
        drawPinned(picture, pinned, r);
    [[NSColor colorWithCalibratedWhite:0 alpha:0.16] setFill];
    [[NSBezierPath bezierPathWithRect:r] fill];
    [logo drawInRect:NSMakeRect(NSMaxX(r) - 170, NSMaxY(r) - 160, 200, 200) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:0.14 respectFlipped:YES hints:nil];
    [logo drawInRect:NSMakeRect(NSMinX(r) + 26, NSMidY(r) - 28, 56, 56) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
    [[NSString stringWithFormat:@"%@ %@", PDProductName(), PDSystemVersion()] drawAtPoint:NSMakePoint(NSMinX(r) + 100, NSMinY(r) + 22)
                                                                  withAttributes:attrs(@"Inter-Bold", 22, [NSColor whiteColor])];
    [[NSString stringWithFormat:NSLocalizedString(@"%1$@ · %2$@ · %3$@ · build %4$@", @""), PDKernelVersion(), PDXNUTag(), PDProcessor(), PDBuildVersion()]
        drawAtPoint:NSMakePoint(NSMinX(r) + 100, NSMinY(r) + 52) withAttributes:white];
    [[NSColor colorWithCalibratedWhite:1 alpha:0.18] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMinX(r) + 100, NSMinY(r) + 74, hs.width + 18, 22) xRadius:11 yRadius:11] fill];
    [host drawAtPoint:NSMakePoint(NSMinX(r) + 109, NSMinY(r) + 74 + floor((22 - hs.height) / 2)) withAttributes:white];
    [NSGraphicsContext restoreGraphicsState];
}

- (void)drawGlyph:(NSArray *)tile in:(NSRect)r
{
    if ([tile count] > 4) {
        unsigned c = 0;

        sscanf([tile[4] UTF8String], "%x", &c);
        [rgb(c >> 16, c >> 8 & 0xff, c & 0xff) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:8 yRadius:8] fill];
        [image(tile[3]) drawInRect:NSInsetRect(r, 6.5, 6.5) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        return;
    }
    [image(tile[3]) drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
}

- (CGFloat)drawHomeAt:(CGFloat)y
{
    CGFloat w = NSWidth([self bounds]) - 2 * PAD;
    NSInteger cols = MAX(1, (NSInteger)floor((w + TILE_GAP) / (TILE_MIN + TILE_GAP)));
    CGFloat tw = floor((w - (cols - 1) * TILE_GAP) / cols);
    NSString *filter = [_search lowercaseString];
    BOOL any = NO;

    if ([filter length] == 0) {
        { TSTART; [self drawBanner:NSMakeRect(0, y, NSWidth([self bounds]), BANNER_H)]; TEND(tBanner); }
        y += BANNER_H;
        // a move only invalidates the banner, the tiles below are already on screen
        if (NSMaxY(_dirty) <= y)
            return _contentHeight + TB_H - _scroll - 10;
    }
    y += 16;
    for (NSArray *section in sections()) {
        NSMutableArray *tiles = [NSMutableArray array];
        NSInteger i;

        for (NSArray *t in section[1]) {
            NSString *text = [[NSString stringWithFormat:@"%@ %@", t[1], t[2]] lowercaseString];

            if ([filter length] == 0 || [text rangeOfString:filter].location != NSNotFound)
                [tiles addObject:t];
        }
        if ([tiles count] == 0)
            continue;
        any = YES;
        y = [self title:section[0] at:y];
        for (i = 0; i < (NSInteger)[tiles count]; i++) {
            NSArray *t = tiles[i];
            NSRect r = NSMakeRect(PAD + (i % cols) * (tw + TILE_GAP), y + (i / cols) * (TILE_H + TILE_GAP), tw, TILE_H);
            NSDictionary *bold = attrs(@"Inter-Bold", 12.5, rgb(0x1b, 0x1b, 0x1b));
            NSDictionary *small = attrs(@"Inter-Regular", 11, rgb(0x8a, 0x8a, 0x8a));
            CGFloat tx = NSMinX(r) + 12 + 30 + 10;

            { TSTART;
            [(contrastNow() ? contrastEdge() : darkNow() ? [NSColor colorWithCalibratedWhite:1 alpha:0.06] : rgba(80, 50, 30, 0.1)) setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSOffsetRect(NSInsetRect(r, -1, -1), 0, contrastNow() ? 0 : 0.5) xRadius:CARD_R + 1 yRadius:CARD_R + 1] fill];
            [surface() setFill];
            [[NSBezierPath bezierPathWithRoundedRect:r xRadius:CARD_R yRadius:CARD_R] fill];
            TEND(tCard); }
            { TSTART; [self drawGlyph:t in:NSMakeRect(NSMinX(r) + 12, NSMidY(r) - 15, 30, 30)]; TEND(tGlyph); }
            { TSTART;
            [fitted(t[1], bold, NSMaxX(r) - 10 - tx) drawAtPoint:NSMakePoint(tx, NSMidY(r) - 16) withAttributes:bold];
            [fitted(t[2], small, NSMaxX(r) - 10 - tx) drawAtPoint:NSMakePoint(tx, NSMidY(r) + 1) withAttributes:small];
            TEND(tText); }
            [self hit:r block:^(NSPoint p, BOOL dragging) {
                if (dragging)
                    return;
                [_search setString:@""];
                _searchActive = NO;
                [self showPane:t[0]];
            }];
        }
        y += ((([tiles count] + cols - 1) / cols)) * (TILE_H + TILE_GAP) + 10;
    }
    if (!any)
        [[NSString stringWithFormat:NSLocalizedString(@"No settings match “%@”.", @""), _search] drawAtPoint:NSMakePoint(PAD, y)
                                                                             withAttributes:attrs(@"Inter-Regular", 13, rgb(0x6e, 0x6e, 0x6e))];
    return y;
}

- (CGFloat)drawAppearanceAt:(CGFloat)y
{
    NSString *look = PDGlobalPref(@"AppleInterfaceStyle") ? @"dark" : [PDGlobalPref(@"AppleInterfaceStyleSwitchesAutomatically") boolValue] ? @"auto" : @"light";
    CGFloat size = PDPref(PDDockDomain, @"TileSize") ? [PDPref(PDDockDomain, @"TileSize") doubleValue] : 48;
    BOOL magnify = PDPref(PDDockDomain, @"Magnify") ? [PDPref(PDDockDomain, @"Magnify") boolValue] : YES;

    y = [self title:NSLocalizedString(@"Theme", @"") at:y];
    y = [self card:@[
        [self row:72 draw:^(NSRect r) {
            NSArray *looks = @[ @[ @"light", NSLocalizedString(@"Light", @"") ], @[ @"dark", NSLocalizedString(@"Dark", @"") ], @[ @"auto", NSLocalizedString(@"Auto", @"") ] ];
            CGFloat x = NSMaxX(r) - 12 - 3 * 64 - 2 * 16;

            [self drawLabel:NSLocalizedString(@"Mode", @"") sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), 200, NSHeight(r)) code:NO];
            for (NSArray *l in looks) {
                NSRect p = NSMakeRect(x, NSMinY(r) + 8, 64, 42);
                NSDictionary *a = attrs(@"Inter-Regular", 11, rgb(0x4a, 0x4a, 0x4a));
                NSSize s = [l[1] sizeWithAttributes:a];
                BOOL on = [look isEqualToString:l[0]];

                // a hairline outline, or the accent ring in its place when chosen
                [(on ? accent() : [NSColor colorWithCalibratedWhite:0 alpha:0.15]) setFill];
                CGFloat ring = on ? 3 : 1;
                [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(p, -ring, -ring) xRadius:6 + ring yRadius:6 + ring] fill];
                [NSGraphicsContext saveGraphicsState];
                [[NSBezierPath bezierPathWithRoundedRect:p xRadius:6 yRadius:6] addClip];
                if ([l[0] isEqualToString:@"auto"]) {
                    [fixed(0xf4, 0xf1, 0xee) setFill];
                    NSRectFill(NSMakeRect(NSMinX(p), NSMinY(p), 32, 42));
                    [rgb(0x2c, 0x2a, 0x2c) setFill];
                    NSRectFill(NSMakeRect(NSMinX(p) + 32, NSMinY(p), 32, 42));
                } else {
                    BOOL dark = [l[0] isEqualToString:@"dark"];

                    [(dark ? fixed(0x24, 0x22, 0x24) : [NSColor whiteColor]) setFill];
                    NSRectFill(p);
                    [(dark ? fixed(0x3a, 0x35, 0x37) : fixed(0xf4, 0xf1, 0xee)) setFill];
                    NSRectFill(NSMakeRect(NSMinX(p), NSMinY(p), 64, 13));
                }
                [NSGraphicsContext restoreGraphicsState];
                [l[1] drawAtPoint:NSMakePoint(NSMidX(p) - s.width / 2, NSMaxY(p) + 4) withAttributes:a];
                [self hit:NSInsetRect(p, -3, -3) block:^(NSPoint pt, BOOL dragging) {
                    if (dragging)
                        return;
                    PDSetGlobalPref(@"AppleInterfaceStyle", [l[0] isEqualToString:@"dark"] ? @"Dark" : nil);
                    PDSetGlobalPref(@"AppleInterfaceStyleSwitchesAutomatically", [l[0] isEqualToString:@"auto"] ? @YES : nil);
                    // running apps restyle on the same notification macOS sends
                    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"AppleInterfaceThemeChangedNotification" object:nil];
                    [self setNeedsDisplay:YES];
                }];
                x += 64 + 16;
            }
        }],
        [self row:ROW_MIN draw:^(NSRect r) {
            CGFloat x = NSMaxX(r) - 12 - 8 * 16 - 7 * 8;

            [self drawLabel:NSLocalizedString(@"Accent", @"") sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), 200, NSHeight(r)) code:NO];
            for (unsigned i = 0; i < sizeof(accents) / sizeof(accents[0]); i++) {
                NSRect dot = NSMakeRect(x, NSMidY(r) - 8, 16, 16);
                int value = accents[i].value;

                if (value == accentValue()) {
                    [rgb(accents[i].r, accents[i].g, accents[i].b) setFill];
                    [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dot, -3, -3)] fill];
                    [[NSColor whiteColor] setFill];
                    [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dot, -1.5, -1.5)] fill];
                }
                [rgb(accents[i].r, accents[i].g, accents[i].b) setFill];
                [[NSBezierPath bezierPathWithOvalInRect:dot] fill];
                [self hit:NSInsetRect(dot, -3, -3) block:^(NSPoint p, BOOL dragging) {
                    if (dragging)
                        return;
                    PDSetGlobalPref(@"AppleAccentColor", value == 4 ? nil : @(value));
                    [self setNeedsDisplay:YES];
                }];
                x += 16 + 8;
            }
        }],
        [self switchRow:@"Rounded window corners" sub:nil code:NO dot:nil on:PDWindowStyleEnabled(@"PDWindowRoundedCorners") enabled:YES toggle:^(BOOL on) {
            PDSetGlobalPref(@"PDWindowRoundedCorners", on ? nil : @NO);
            PDPushWindowStyle();
            [self setNeedsDisplay:YES];
        }],
        [self popupRow:NSLocalizedString(@"Window shadows", @"") items:@[ NSLocalizedString(@"None", @""), NSLocalizedString(@"Subtle", @""), NSLocalizedString(@"Default", @""), NSLocalizedString(@"Strong", @"") ] selected:PDWindowShadowChoice() pick:^(NSUInteger i) {
            PDSetWindowShadowChoice(i);
            PDPushWindowStyle();
            [self setNeedsDisplay:YES];
        }],
    ] at:y];

    y = [self title:NSLocalizedString(@"Dock", @"") at:y];
    y = [self card:@[
        [self sliderRow:NSLocalizedString(@"Size", @"") value:(size - 32) / 40 change:^(CGFloat v, BOOL dragging) {
            PDSetPref(PDDockDomain, @"TileSize", @(round(32 + v * 40)));
            [self setNeedsDisplay:YES];
        }],
        [self switchRow:NSLocalizedString(@"Magnify on hover", @"") sub:nil code:NO dot:nil on:magnify enabled:YES toggle:^(BOOL on) {
            PDSetPref(PDDockDomain, @"Magnify", @(on));
            [self setNeedsDisplay:YES];
        }],
    ] at:y];
    if (![look isEqualToString:@"light"])
        y = [self lead:NSLocalizedString(@"Dark mode is saved, apps draw it once AppKit has a dark appearance.", @"") at:y];
    return y;
}

// ---- Desktop & Wallpaper: the keys PDDesktopPicture.h describes, the Dock and Finder redraw on PDSetPref's notification ----

// the bundled pictures by name, from the folder so a new one shows up without a code change
static NSArray *bundledPictures(void)
{
    NSMutableArray *names = [NSMutableArray array];

    for (NSString *f in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:PDDesktopPicturesDir error:NULL]) {
        if ([[f pathExtension] isEqualToString:@"jpg"] && ![f hasPrefix:@"."])
            [names addObject:[f stringByDeletingPathExtension]];
    }
    // the default first, the rest by name
    [names sortUsingComparator:^NSComparisonResult(NSString *a, NSString *b) {
        if ([a isEqualToString:PDDesktopDefaultPicture] != [b isEqualToString:PDDesktopDefaultPicture])
            return [a isEqualToString:PDDesktopDefaultPicture] ? NSOrderedAscending : NSOrderedDescending;
        return [a compare:b];
    }];
    return names;
}

// a small copy to draw a choice with, the hidden thumbnail for a bundled picture, else the file itself
static NSImage *pictureThumb(NSString *name)
{
    NSString *thumb;

    if (PDDesktopPictureIsNone(name))
        return nil;
    if ([name isAbsolutePath])
        return image(name);
    thumb = [NSString stringWithFormat:@"%@/.thumbnails/%@.jpg", PDDesktopPicturesDir, name];
    return [[NSFileManager defaultManager] fileExistsAtPath:thumb] ? image(thumb) : image(PDDesktopPicturePath(name));
}

// the desktop as the Dock draws it, shrunk into r for a screen of the given size: the picture, its mode and colour
static void drawDesktopPreview(NSRect r, NSSize screen)
{
    NSString *wall = PDPref(PDDockDomain, @"DesktopPicture");
    NSImage *thumb, *shown = nil;

    if (![wall isKindOfClass:[NSString class]] || [wall length] == 0)
        wall = PDDesktopDefaultPicture;
    thumb = pictureThumb(wall);
    if (thumb != nil && screen.width > 0) {
        // the thumbnail stands in for the full picture, sized as the picture would be on that screen
        NSSize full = [thumb size];
        CGFloat k = NSWidth(r) / screen.width;

        if (![wall isAbsolutePath])
            full = NSMakeSize(full.width * 8, full.height * 8);
        shown = [[thumb copy] autorelease];
        [shown setSize:NSMakeSize(full.width * k, full.height * k)];
    }
    PDDesktopDraw(shown, PDDesktopModeNamed(PDPref(PDDockDomain, @"DesktopPictureMode")),
                  PDDesktopColorNamed(PDPref(PDDockDomain, @"DesktopColor")), r, r, YES);
}

static const unsigned desktopColors[] = { 0xD97859, 0x1E1E1E, 0x5A5A5E, 0xC7C7CC, 0x2F6FDB, 0x2E8B6E, 0x7A4FB5, 0xB8484F };

- (void)chooseWallpaperFile
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];

    [panel setAllowedFileTypes:[NSImage imageFileTypes]];
    [panel setAllowsMultipleSelection:NO];
    [panel setCanChooseDirectories:NO];
    if ([panel runModal] == NSOKButton && [[panel filenames] count] > 0) {
        NSString *path = [[panel filenames] objectAtIndex:0];

        // one the desktop cannot decode would leave only the colour, so say so instead
        if ([[[NSImage alloc] initWithContentsOfFile:path] autorelease] == nil)
            [self setMessage:[NSString stringWithFormat:NSLocalizedString(@"%@ is not a picture Settings can read.", @""), [path lastPathComponent]]];
        else
            PDSetPref(PDDockDomain, @"DesktopPicture", path);
    }
    [self setNeedsDisplay:YES];
}

- (CGFloat)drawWallpaperAt:(CGFloat)y
{
    NSString *wall = PDPref(PDDockDomain, @"DesktopPicture");
    NSString *modeName = PDPref(PDDockDomain, @"DesktopPictureMode");
    NSString *colorName = PDPref(PDDockDomain, @"DesktopColor");
    PDDesktopMode mode = PDDesktopModeNamed(modeName);
    NSColor *color = PDDesktopColorNamed(colorName);
    NSMutableArray *choices = [[bundledPictures() mutableCopy] autorelease];
    NSArray *modeTitles = @[ NSLocalizedString(@"Fill Screen", @""), NSLocalizedString(@"Fit to Screen", @""), NSLocalizedString(@"Stretch to Fill Screen", @""),
                             NSLocalizedString(@"Centre", @""), NSLocalizedString(@"Tile", @"") ];
    NSRect screen = [[NSScreen mainScreen] frame];
    CGFloat aspect = NSWidth(screen) > 0 && NSHeight(screen) > 0 ? NSHeight(screen) / NSWidth(screen) : 0.625;
    NSUInteger cols = 4, rows;
    CGFloat tileW, tileH;

    if (![wall isKindOfClass:[NSString class]] || [wall length] == 0)
        wall = PDDesktopDefaultPicture;
    // a chosen file gets a tile of its own ahead of None, the colour alone
    if ([wall isAbsolutePath])
        [choices addObject:wall];
    [choices addObject:@"None"];
    rows = ([choices count] + cols - 1) / cols;
    // tiles take the shape of the screen, like the preview above, not a fixed strip
    tileW = floor((NSWidth([self bounds]) - 2 * PAD - 24 - (cols - 1) * 10) / cols);
    tileH = round(tileW * aspect);

    // how the desktop looks, drawn the way the Dock draws it at the screen's shape
    y = [self card:@[
        [self row:186 draw:^(NSRect r) {
            CGFloat h = NSHeight(r) - 24, w = floor(h / aspect);
            NSRect p = NSMakeRect(NSMidX(r) - w / 2, NSMinY(r) + 12, w, h);

            [NSGraphicsContext saveGraphicsState];
            [[NSBezierPath bezierPathWithRoundedRect:p xRadius:6 yRadius:6] addClip];
            drawDesktopPreview(p, screen.size);
            [NSGraphicsContext restoreGraphicsState];
            [[NSColor colorWithCalibratedWhite:0 alpha:0.15] setStroke];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(p, 0.5, 0.5) xRadius:6 yRadius:6] stroke];
        }],
    ] at:y];

    y = [self title:NSLocalizedString(@"Wallpaper", @"") at:y];
    y = [self card:@[
        [self row:rows * (tileH + 32) + 12 draw:^(NSRect r) {
            CGFloat gap = 10, w = tileW;
            NSDictionary *a = attrs(@"Inter-Regular", 11, rgb(0x4a, 0x4a, 0x4a));

            for (NSUInteger i = 0; i < [choices count]; i++) {
                NSString *name = choices[i];
                NSRect t = NSMakeRect(NSMinX(r) + 12 + (i % cols) * (w + gap), NSMinY(r) + 12 + (i / cols) * (tileH + 32), w, tileH);
                NSString *label = PDDesktopPictureIsNone(name) ? NSLocalizedString(@"Colour Only", @"")
                    : [name isAbsolutePath] ? [name lastPathComponent] : NSLocalizedString(name, @"");
                BOOL on = PDDesktopPictureIsNone(name) ? PDDesktopPictureIsNone(wall) : [wall isEqualToString:name];

                if (on) {
                    [accent() setFill];
                    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(t, -3, -3) xRadius:9 yRadius:9] fill];
                }
                [NSGraphicsContext saveGraphicsState];
                [[NSBezierPath bezierPathWithRoundedRect:t xRadius:7 yRadius:7] addClip];
                [color setFill];
                NSRectFill(t);
                drawFilled(pictureThumb(name), t);
                [NSGraphicsContext restoreGraphicsState];
                [fitted(label, a, w) drawAtPoint:NSMakePoint(NSMinX(t), NSMaxY(t) + 5) withAttributes:a];
                [self hit:t block:^(NSPoint p, BOOL dragging) {
                    if (dragging)
                        return;
                    PDSetPref(PDDockDomain, @"DesktopPicture", name);
                    [self setNeedsDisplay:YES];
                }];
            }
        }],
        [self buttonRow:NSLocalizedString(@"Choose...", @"") note:NSLocalizedString(@"Any picture file", @"") action:^{
            [self chooseWallpaperFile];
        }],
    ] at:y];

    y = [self title:NSLocalizedString(@"Layout", @"") at:y];
    y = [self card:@[
        [self popupRow:NSLocalizedString(@"Picture", @"") items:modeTitles selected:mode pick:^(NSUInteger i) {
            PDSetPref(PDDockDomain, @"DesktopPictureMode", i == PDDesktopFill ? nil : PDDesktopModeNames()[i]);
            [self setNeedsDisplay:YES];
        }],
        [self row:ROW_MIN draw:^(NSRect r) {
            NSUInteger n = sizeof(desktopColors) / sizeof(desktopColors[0]);
            NSString *current = [colorName isKindOfClass:[NSString class]] ? ([colorName hasPrefix:@"#"] ? colorName : [@"#" stringByAppendingString:colorName]) : PDDesktopDefaultColor;
            CGFloat x = NSMaxX(r) - 12 - n * 16 - (n - 1) * 8;

            [self drawLabel:NSLocalizedString(@"Colour", @"") sub:nil in:NSMakeRect(NSMinX(r) + 12, NSMinY(r), 200, NSHeight(r)) code:NO];
            for (NSUInteger i = 0; i < n; i++) {
                NSString *hex = [NSString stringWithFormat:@"#%06X", desktopColors[i]];
                NSColor *c = PDDesktopColorNamed(hex);
                NSRect dot = NSMakeRect(x, NSMidY(r) - 8, 16, 16);

                if ([hex caseInsensitiveCompare:current] == NSOrderedSame) {
                    [c setFill];
                    [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dot, -3, -3)] fill];
                    [[NSColor whiteColor] setFill];
                    [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dot, -1.5, -1.5)] fill];
                }
                [c setFill];
                [[NSBezierPath bezierPathWithOvalInRect:dot] fill];
                [[NSColor colorWithCalibratedWhite:0 alpha:0.15] setStroke];
                [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(dot, 0.5, 0.5)] stroke];
                [self hit:NSInsetRect(dot, -3, -3) block:^(NSPoint p, BOOL dragging) {
                    if (dragging)
                        return;
                    PDSetPref(PDDockDomain, @"DesktopColor", i == 0 ? nil : hex);
                    [self setNeedsDisplay:YES];
                }];
                x += 16 + 8;
            }
        }],
    ] at:y];
    y = [self lead:NSLocalizedString(@"The colour shows around a fitted or centred picture, and alone with Colour Only.", @"") at:y];
    return y;
}

// what pdaccountsd tells everyone about each account, and the dslocal groups, which anyone may read
- (void)loadAccounts
{
    pdac_item ask[] = { { "op", "list", 0 } };
    pdac_message reply;
    NSMutableArray *accounts = [NSMutableArray array], *groups = [NSMutableArray array];
    NSString *dir = @"/var/db/dslocal/nodes/Default/groups";

    if (pdac_request(ask, 1, &reply) == 0) {
        for (int i = 0; i < reply.count; i++) {
            NSArray *f;

            if (strcmp(reply.keys[i], "user") != 0)
                continue;
            f = [[NSString stringWithUTF8String:reply.values[i]] componentsSeparatedByString:[NSString stringWithFormat:@"%c", PDAC_FIELD_SEP]];
            if ([f count] < 5)
                continue;
            [accounts addObject:@{ @"name": f[0], @"uid": @([f[1] intValue]), @"real": f[2], @"picture": f[3], @"admin": @([f[4] intValue] != 0) }];
        }
        pdac_free(&reply);
    }
    for (NSString *file in [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:dir error:NULL] sortedArrayUsingSelector:@selector(compare:)]) {
        NSDictionary *g = [file hasSuffix:@".plist"] ? [NSDictionary dictionaryWithContentsOfFile:[dir stringByAppendingPathComponent:file]] : nil;

        if (g != nil && [g[@"name"] count] > 0)
            [groups addObject:@{ @"name": g[@"name"][0], @"gid": [g[@"gid"] firstObject] ?: @"", @"users": g[@"users"] ?: @[] }];
    }
    [_accounts release];
    _accounts = [accounts retain];
    [_groups release];
    _groups = [groups retain];
}

- (void)lock
{
    // the administrator's password is only kept while unlocked, and wiped when locked again
    if ([_authPassword isKindOfClass:[NSMutableString class]])
        [(NSMutableString *)_authPassword setString:@""];
    [_authPassword release];
    _authPassword = nil;
    [_authUser release];
    _authUser = nil;
}

- (BOOL)unlocked
{
    return getuid() == 0 || _authUser != nil;
}

- (NSDictionary *)me
{
    for (NSDictionary *a in _accounts) {
        if ([a[@"uid"] intValue] == (int)getuid())
            return a;
    }
    return nil;
}

// a request to pdaccountsd with the unlocking administrator added, nil when it worked
- (NSString *)ask:(NSDictionary *)values
{
    NSMutableDictionary *all = [NSMutableDictionary dictionaryWithDictionary:values];
    pdac_item items[PDAC_MAX_ITEMS];
    char message[512];
    int n = 0;

    if (_authUser != nil && _authPassword != nil) {
        all[@"auth_user"] = _authUser;
        all[@"auth_password"] = _authPassword;
    }
    for (NSString *k in all) {
        id v = all[k];

        if ([v isKindOfClass:[NSData class]])
            items[n++] = (pdac_item){ [k UTF8String], [v bytes], [v length] };
        else
            items[n++] = (pdac_item){ [k UTF8String], [v UTF8String], 0 };
    }
    if (pdac_call(items, n, message, sizeof(message)) == 0)
        return nil;
    return NSLocalizedString([NSString stringWithUTF8String:message], @"");
}

- (void)accountsChanged
{
    [self loadAccounts];
    [self setNeedsDisplay:YES];
}

- (void)unlock
{
    NSDictionary *me = [self me];

    [AccountSheet showTitle:NSLocalizedString(@"Settings wants to make changes.", @"")
                    message:NSLocalizedString(@"Enter an administrator's name and password to allow this.", @"")
                     fields:@[ @[ NSLocalizedString(@"User Name:", @""), @NO, [me[@"admin"] boolValue] ? me[@"name"] : @"" ],
                               @[ NSLocalizedString(@"Password:", @""), @YES ] ]
                      check:nil choices:nil pictures:nil selected:nil
                     button:NSLocalizedString(@"Unlock", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        pdac_item items[] = { { "op", "check", 0 }, { "auth_user", [v[0] UTF8String], 0 }, { "auth_password", [v[1] UTF8String], 0 } };
        char message[512];

        if (pdac_call(items, 3, message, sizeof(message)) != 0)
            return NSLocalizedString([NSString stringWithUTF8String:message], @"");
        dispatch_sync(dispatch_get_main_queue(), ^{
            [self lock];
            _authUser = [v[0] copy];
            _authPassword = [v[1] mutableCopy];
        });
        return nil;
    } done:^{
        [self setNeedsDisplay:YES];
    }];
}

- (void)changePassword:(NSDictionary *)a
{
    BOOL own = [a[@"name"] isEqualToString:[self me][@"name"]] && getuid() != 0;
    NSMutableArray *fields = [NSMutableArray array];
    NSString *name = a[@"name"];

    if (own)
        [fields addObject:@[ NSLocalizedString(@"Old password:", @""), @YES ]];
    [fields addObject:@[ NSLocalizedString(@"New password:", @""), @YES ]];
    [fields addObject:@[ NSLocalizedString(@"Verify:", @""), @YES ]];
    [AccountSheet showTitle:own ? NSLocalizedString(@"Change your password.", @"") : [NSString stringWithFormat:NSLocalizedString(@"Reset the password for “%@”.", @""), a[@"real"]]
                    message:own ? NSLocalizedString(@"You need your old password to set a new one.", @"")
                                : NSLocalizedString(@"Files the user locked with the old password stay locked.", @"")
                     fields:fields check:nil choices:nil pictures:nil selected:nil
                     button:NSLocalizedString(@"Change Password", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        NSUInteger n = [v count];

        if (![v[n - 1] isEqualToString:v[n - 2]])
            return NSLocalizedString(@"The new passwords don't match.", @"");
        if (own) {
            NSString *error = [self ask:@{ @"op": @"passwd", @"user": name, @"old": v[0], @"new": v[1] }];

            // the unlock this person gave stays good with the new password
            if (error == nil && [_authUser isEqualToString:name]) {
                dispatch_sync(dispatch_get_main_queue(), ^{
                    [_authPassword release];
                    _authPassword = [v[1] mutableCopy];
                });
            }
            return error;
        }
        return [self ask:@{ @"op": @"passwd", @"user": name, @"new": v[0] }];
    } done:nil];
}

// the system's pictures, then pictures of the person's own from Pictures and the Desktop
- (NSArray *)pictureChoices
{
    NSMutableArray *all = [NSMutableArray array];
    NSString *system = @"/Library/User Pictures/PureDarwin";
    NSArray *kinds = @[ @"png", @"jpg", @"jpeg", @"tif", @"tiff" ];

    for (NSString *f in [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:system error:NULL] sortedArrayUsingSelector:@selector(compare:)]) {
        if ([kinds containsObject:[[f pathExtension] lowercaseString]])
            [all addObject:[system stringByAppendingPathComponent:f]];
    }
    for (NSString *d in @[ @"Pictures", @"Desktop" ]) {
        NSString *dir = [NSHomeDirectory() stringByAppendingPathComponent:d];

        for (NSString *f in [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:dir error:NULL] sortedArrayUsingSelector:@selector(compare:)]) {
            if ([kinds containsObject:[[f pathExtension] lowercaseString]] && [all count] < 24)
                [all addObject:[dir stringByAppendingPathComponent:f]];
        }
    }
    return all;
}

- (void)changePicture:(NSDictionary *)a
{
    NSString *name = a[@"name"];

    [AccountSheet showTitle:[NSString stringWithFormat:NSLocalizedString(@"Choose a picture for “%@”.", @""), a[@"real"]]
                    message:NSLocalizedString(@"It shows on the login screen. Pictures in your Pictures and Desktop folders are listed after the system's own.", @"")
                     fields:@[] check:nil choices:nil pictures:[self pictureChoices] selected:a[@"picture"]
                     button:NSLocalizedString(@"Choose", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        NSData *bytes;

        if (picture == nil)
            return NSLocalizedString(@"Click a picture first.", @"");
        if ([picture hasPrefix:@"/Library/User Pictures/"])
            return [self ask:@{ @"op": @"picture", @"user": name, @"picture": picture }];
        // a file of the person's own is read here, with their rights, and sent as bytes
        if ((bytes = [NSData dataWithContentsOfFile:picture]) == nil || [bytes length] > PDAC_MAX_BYTES / 2)
            return NSLocalizedString(@"That picture can't be read.", @"");
        return [self ask:@{ @"op": @"picture", @"user": name, @"data": bytes }];
    } done:^{
        [self accountsChanged];
    }];
}

- (void)deleteUser:(NSDictionary *)a
{
    NSString *name = a[@"name"];

    [AccountSheet showTitle:[NSString stringWithFormat:NSLocalizedString(@"Delete the account “%@”?", @""), a[@"real"]]
                    message:NSLocalizedString(@"The user can no longer log in. Their home folder can stay in /Users for later.", @"")
                     fields:@[] check:nil
                    choices:@[ NSLocalizedString(@"Keep the home folder", @""), NSLocalizedString(@"Delete the home folder", @"") ]
                   pictures:nil selected:nil
                     button:NSLocalizedString(@"Delete User", @"") destructive:YES accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        return [self ask:@{ @"op": @"delete", @"user": name, @"removehome": choice == 1 ? @"1" : @"0" }];
    } done:^{
        [self accountsChanged];
    }];
}

// a short name from the full one: lowercase letters and digits, as macOS suggests
static NSString *shortName(NSString *real)
{
    NSMutableString *s = [NSMutableString string];
    NSMutableString *plain = [[[real lowercaseString] mutableCopy] autorelease];

    // decomposed, an accented letter is its base letter and a mark the loop below drops
    CFStringNormalize((CFMutableStringRef)plain, kCFStringNormalizationFormD);

    for (NSUInteger i = 0; i < [plain length]; i++) {
        unichar c = [plain characterAtIndex:i];

        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            [s appendFormat:@"%C", c];
    }
    return s;
}

- (void)addUser
{
    [AccountSheet showTitle:NSLocalizedString(@"Add a new user.", @"")
                    message:NSLocalizedString(@"The account name is the name of the home folder. It is made from the full name when left empty.", @"")
                     fields:@[ @[ NSLocalizedString(@"Full name:", @""), @NO ], @[ NSLocalizedString(@"Account name:", @""), @NO ],
                               @[ NSLocalizedString(@"Password:", @""), @YES ], @[ NSLocalizedString(@"Verify:", @""), @YES ] ]
                      check:NSLocalizedString(@"Allow this user to administer this computer", @"") choices:nil pictures:nil selected:nil
                     button:NSLocalizedString(@"Create User", @"") destructive:NO accent:accent()
                     submit:^NSString *(NSArray *v, BOOL checked, NSInteger choice, NSString *picture) {
        NSString *real = [v[0] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
        NSString *name = [v[1] length] ? v[1] : shortName(real);

        if ([real length] == 0 && [name length] == 0)
            return NSLocalizedString(@"Enter a full name.", @"");
        if (![v[2] isEqualToString:v[3]])
            return NSLocalizedString(@"The passwords don't match.", @"");
        return [self ask:@{ @"op": @"add", @"user": name, @"realname": [real length] ? real : name, @"password": v[2], @"admin": checked ? @"1" : @"0" }];
    } done:^{
        [self accountsChanged];
    }];
}

- (void)setAdmin:(NSDictionary *)a on:(BOOL)on
{
    NSString *error = [self ask:@{ @"op": @"admin", @"user": a[@"name"], @"on": on ? @"1" : @"0" }];

    [self setMessage:error];
    [self accountsChanged];
}

- (NSImage *)avatar:(NSString *)path
{
    static NSMutableDictionary *cache;
    NSDictionary *info = [path length] ? [[NSFileManager defaultManager] attributesOfItemAtPath:path error:NULL] : nil;
    // a replaced picture keeps its path, so the cache goes by when it was written too
    NSString *key = [NSString stringWithFormat:@"%@|%@", path, info[NSFileModificationDate]];
    NSImage *img;

    if (info == nil)
        return nil;
    if (cache == nil)
        cache = [[NSMutableDictionary alloc] init];
    if ((img = cache[key]) == nil && (img = [[[NSImage alloc] initWithContentsOfFile:path] autorelease]) != nil)
        cache[key] = img;
    return img;
}

- (void)drawAvatar:(NSDictionary *)a in:(NSRect)r
{
    NSImage *img = [self avatar:a[@"picture"]];

    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithOvalInRect:r] addClip];
    if (img != nil) {
        drawFilled(img, r);
    } else {
        NSMutableString *initials = [NSMutableString string];
        NSDictionary *t = attrs(@"Inter-SemiBold", NSHeight(r) * 0.4, [NSColor whiteColor]);
        NSSize s;

        for (NSString *w in [a[@"real"] componentsSeparatedByString:@" "]) {
            if ([w length] && [initials length] < 2)
                [initials appendString:[[w substringToIndex:1] uppercaseString]];
        }
        // NSRectFill ignores the clip, the oval itself is filled
        [accent() setFill];
        [[NSBezierPath bezierPathWithOvalInRect:r] fill];
        s = [initials sizeWithAttributes:t];
        [initials drawAtPoint:NSMakePoint(NSMidX(r) - s.width / 2, NSMidY(r) - s.height / 2) withAttributes:t];
    }
    [NSGraphicsContext restoreGraphicsState];
}

// one account: picture, name, role, and what can be done to it laid out from the right
- (NSDictionary *)userRow:(NSDictionary *)a actions:(NSArray *)actions
{
    return [self row:54 draw:^(NSRect r) {
        CGFloat right = NSMaxX(r) - 12, x = NSMinX(r) + 12 + 36 + 12;
        NSString *role = [a[@"admin"] boolValue] ? NSLocalizedString(@"Administrator", @"") : NSLocalizedString(@"Standard", @"");

        [self drawAvatar:a in:NSMakeRect(NSMinX(r) + 12, NSMidY(r) - 18, 36, 36)];
        for (NSArray *act in [actions reverseObjectEnumerator])
            right = [self wifiControl:act[0] button:[act[1] boolValue] right:right mid:NSMidY(r) action:act[2]];
        [self drawLabel:a[@"real"] sub:[NSString stringWithFormat:@"%@ · %@", a[@"name"], role] in:NSMakeRect(x, NSMinY(r), right - x, NSHeight(r)) code:NO];
    }];
}

// a block literal starts on the stack: an array keeps only a retain, so it is copied to the heap first
static id heap(id block)
{
    return [[block copy] autorelease];
}

- (CGFloat)drawUsersAt:(CGFloat)y
{
    NSDictionary *me = [self me];
    BOOL root = getuid() == 0, open = [self unlocked];
    NSMutableArray *others = [NSMutableArray array];

    if (!root) {
        y = [self card:@[
            [self buttonRow:open ? NSLocalizedString(@"Lock", @"") : NSLocalizedString(@"Unlock…", @"")
                       note:open ? [NSString stringWithFormat:NSLocalizedString(@"Unlocked by %@.", @""), _authUser]
                                 : NSLocalizedString(@"Unlock to add, delete or change other users.", @"")
                     action:^{
                if ([self unlocked]) {
                    [self lock];
                    [self setNeedsDisplay:YES];
                } else {
                    [self unlock];
                }
            }],
        ] at:y];
    }
    if (_message)
        y = [self lead:_message at:y];
    if (me != nil) {
        y = [self title:NSLocalizedString(@"Current User", @"") at:y];
        y = [self card:@[ [self userRow:me actions:@[
            @[ NSLocalizedString(@"Picture…", @""), @NO, heap(^{ [self changePicture:me]; }) ],
            @[ NSLocalizedString(@"Change Password…", @""), @YES, heap(^{ [self changePassword:me]; }) ],
        ]] ] at:y];
    }
    for (NSDictionary *a in _accounts) {
        NSArray *acts = @[];

        if (a == me)
            continue;
        if (open) {
            acts = @[
                @[ [a[@"admin"] boolValue] ? NSLocalizedString(@"Make Standard", @"") : NSLocalizedString(@"Make Admin", @""), @NO, heap(^{ [self setAdmin:a on:![a[@"admin"] boolValue]]; }) ],
                @[ NSLocalizedString(@"Picture…", @""), @NO, heap(^{ [self changePicture:a]; }) ],
                @[ NSLocalizedString(@"Reset Password…", @""), @NO, heap(^{ [self changePassword:a]; }) ],
                @[ NSLocalizedString(@"Delete…", @""), @YES, heap(^{ [self deleteUser:a]; }) ],
            ];
        }
        [others addObject:[self userRow:a actions:acts]];
    }
    if ([others count] == 0)
        [others addObject:[self valueRow:NSLocalizedString(@"No other users", @"") value:@""]];
    if (open) {
        [others addObject:[self row:ROW_MIN draw:^(NSRect r) {
            NSString *t = NSLocalizedString(@"Add User…", @"");
            [self wifiControl:t button:NO right:NSMinX(r) + 12 + [t sizeWithAttributes:attrs(@"Inter-Regular", 12, accent())].width
                          mid:NSMidY(r) action:^{ [self addUser]; }];
        }]];
    }
    y = [self title:me != nil ? NSLocalizedString(@"Other Users", @"") : NSLocalizedString(@"Users", @"") at:y];
    y = [self card:others at:y];

    NSMutableArray *groups = [NSMutableArray array];
    for (NSDictionary *g in _groups) {
        NSString *members = [g[@"users"] count] ? [g[@"users"] componentsJoinedByString:@", "] : NSLocalizedString(@"no members", @"");
        [groups addObject:[self valueRow:[NSString stringWithFormat:@"%@ (%@)", g[@"name"], g[@"gid"]] value:members]];
    }
    if ([groups count]) {
        y = [self title:NSLocalizedString(@"Groups", @"") at:y];
        y = [self card:groups at:y];
        y = [self lead:NSLocalizedString(@"Administrators are the members of admin. Other groups are kept with dsuser group.", @"") at:y];
    }
    return y;
}

- (CGFloat)drawBootAt:(CGFloat)y
{
    NSArray *choices = @[ @"-v", @"debug=0x8", @"pdhaltlog=1", @"pdtrace=1", @"keepsyms=1", @"serial=3", @"-s" ];
    NSMutableArray *chips = [NSMutableArray arrayWithArray:choices];
    NSString *line = [_bootArgs componentsJoinedByString:@" "];
    BOOL changed = ![line isEqualToString:[bootWords() componentsJoinedByString:@" "]];

    // arguments already in use show as chips too, so they can be turned off
    for (NSString *a in _bootArgs) {
        if (![chips containsObject:a])
            [chips addObject:a];
    }
    y = [self lead:NSLocalizedString(@"Arguments passed to xnu at the next start, kept in boot-args.txt on the EFI partition.", @"") at:y];
    y = [self title:NSLocalizedString(@"Boot arguments", @"") at:y];
    y = [self card:@[
        [self row:0 draw:^(NSRect r) {}],
        [self row:(CGFloat)(28 * ceil([chips count] / 7.0) + 16) draw:^(NSRect r) {
            NSDictionary *mono = attrs(@"SourceCodePro-Regular", 11.5, rgb(0x6b, 0x5d, 0x52));
            NSDictionary *monoOn = attrs(@"SourceCodePro-Regular", 11.5, [NSColor whiteColor]);
            CGFloat x = NSMinX(r) + 12, cy = NSMinY(r) + 10;

            for (NSString *chip in chips) {
                BOOL on = [_bootArgs containsObject:chip];
                NSSize s = [chip sizeWithAttributes:mono];
                NSRect c = NSMakeRect(x, cy, s.width + 18, 22);

                if (NSMaxX(c) > NSMaxX(r) - 12) {
                    x = NSMinX(r) + 12;
                    cy += 28;
                    c = NSMakeRect(x, cy, s.width + 18, 22);
                }
                if (!on) {
                    [rgba(80, 50, 30, 0.1) setFill];
                    [[NSBezierPath bezierPathWithRoundedRect:c xRadius:11 yRadius:11] fill];
                }
                [(on ? accent() : rgb(0xf1, 0xec, 0xe7)) setFill];
                [[NSBezierPath bezierPathWithRoundedRect:(on ? c : NSInsetRect(c, 1, 1)) xRadius:11 yRadius:11] fill];
                [chip drawAtPoint:NSMakePoint(NSMinX(c) + 9, NSMinY(c) + floor((22 - s.height) / 2)) withAttributes:on ? monoOn : mono];
                [self hit:c block:^(NSPoint p, BOOL dragging) {
                    if (dragging)
                        return;
                    if ([_bootArgs containsObject:chip])
                        [_bootArgs removeObject:chip];
                    else
                        [_bootArgs addObject:chip];
                    [self setMessage:nil];
                    [self setNeedsDisplay:YES];
                }];
                x = NSMaxX(c) + 6;
            }
        }],
        [self row:40 draw:^(NSRect r) {
            NSRect box = NSMakeRect(NSMinX(r) + 12, NSMinY(r) + 4, NSWidth(r) - 24, 28);
            NSDictionary *mono = attrs(@"SourceCodePro-Regular", 11.5, rgb(0xd8, 0xd8, 0xd8));
            NSDictionary *monoBold = attrs(@"SourceCodePro-Bold", 11.5, rgb(0xd8, 0xd8, 0xd8));

            [rgb(0x1f, 0x20, 0x23) setFill];
            [[NSBezierPath bezierPathWithRoundedRect:box xRadius:6 yRadius:6] fill];
            [@"boot-args" drawAtPoint:NSMakePoint(NSMinX(box) + 9, NSMinY(box) + 7) withAttributes:monoBold];
            [fitted([NSString stringWithFormat:@"= %@", [line length] > 0 ? line : NSLocalizedString(@"(none)", @"")], mono, NSWidth(box) - 100)
                drawAtPoint:NSMakePoint(NSMinX(box) + 9 + [@"boot-args " sizeWithAttributes:monoBold].width, NSMinY(box) + 7) withAttributes:mono];
        }],
        [self buttonRow:NSLocalizedString(@"Save", @"") note:_message ?: (changed ? NSLocalizedString(@"Not saved yet.", @"") : NSLocalizedString(@"Matches the running system.", @"")) primary:YES action:^{
            NSString *error = PDWriteBootArgs([_bootArgs componentsJoinedByString:@" "]);

            [self setMessage:error ?: NSLocalizedString(@"Saved, used at the next start.", @"")];
            [self setNeedsDisplay:YES];
        }],
    ] at:y];
    y = [self title:NSLocalizedString(@"Startup", @"") at:y];
    return [self card:@[
        [self valueRow:NSLocalizedString(@"Startup disk", @"") value:PDStartupDisk()],
        [self valueRow:NSLocalizedString(@"Firmware", @"") value:NSLocalizedString(@"UEFI, legacy BIOS supported", @"")],
        [self valueRow:@"Kernel collection" value:@"BootKernelExtensions.kc"],
    ] at:y];
}

- (CGFloat)drawServicesAt:(CGFloat)y
{
    NSMutableArray *rows = [NSMutableArray array];

    y = [self lead:NSLocalizedString(@"Daemons launchd starts at boot. Changes apply after a restart.", @"") at:y];
    for (NSDictionary *d in _daemons) {
        BOOL on = ![d[@"disabled"] boolValue];
        NSColor *dot = [d[@"running"] boolValue] ? rgb(0x4c, 0xae, 0x4f) : rgb(0xc9, 0xc2, 0xbb);

        [rows addObject:[self switchRow:d[@"what"] sub:d[@"label"] code:YES dot:dot on:on enabled:![d[@"locked"] boolValue] toggle:^(BOOL now) {
            PDSetDaemonDisabled(d[@"path"], !now);
            [self loadPane:@"services"];
            [self setNeedsDisplay:YES];
        }]];
    }
    if ([rows count] == 0)
        [rows addObject:[self valueRow:NSLocalizedString(@"No launch daemons found", @"") value:@""]];
    return [self card:rows at:y];
}

- (CGFloat)drawKextsAt:(CGFloat)y
{
    NSMutableArray *rows = [NSMutableArray array];
    DrawBlock (^grid)(NSArray *, BOOL) = ^DrawBlock(NSArray *cols, BOOL head) {
        return [[^(NSRect r) {
            CGFloat w = NSWidth(r) - 24, x = NSMinX(r) + 12;
            NSDictionary *a = head ? attrs(@"Inter-SemiBold", 11, rgb(0x9a, 0x8b, 0x7e)) : attrs(@"Inter-Regular", 12, rgb(0x4a, 0x4a, 0x4a));
            NSDictionary *code = attrs(@"SourceCodePro-Regular", 11.5, rgb(0x1b, 0x1b, 0x1b));
            CGFloat colX[3] = { x, x + w * 0.5, x + w * 0.75 };

            for (int i = 0; i < 3; i++) {
                NSDictionary *use = (!head && i == 0) ? code : a;
                CGFloat cx = colX[i];

                if (!head && i == 2) {
                    [([cols[2] isEqualToString:@"in use"] ? rgb(0x4c, 0xae, 0x4f) : rgb(0xc9, 0xc2, 0xbb)) setFill];
                    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx, NSMidY(r) - 4, 8, 8)] fill];
                    cx += 14;
                }
                [fitted(cols[i], use, w * (i == 0 ? 0.48 : 0.24)) drawAtPoint:NSMakePoint(cx, NSMidY(r) - 8) withAttributes:use];
            }
        } copy] autorelease];
    };

    y = [self lead:NSLocalizedString(@"Extensions on this system, and whether a driver of theirs is running.", @"") at:y];
    [rows addObject:[self row:30 draw:grid(@[ NSLocalizedString(@"Name", @""), NSLocalizedString(@"Family", @""), NSLocalizedString(@"State", @"") ], YES)]];
    for (NSDictionary *k in _kexts)
        [rows addObject:[self row:30 draw:grid(@[ k[@"name"], k[@"family"], k[@"state"] ], NO)]];
    return [self card:rows at:y];
}

- (NSString *)processState:(NSArray *)names
{
    NSSet *running = PDRunningProcesses();

    for (NSString *n in names) {
        if ([running containsObject:n])
            return @"running";
    }
    return NSLocalizedString(@"not running", @"");
}

- (CGFloat)drawSessionAt:(CGFloat)y
{
    y = [self card:@[
        [self valueRow:@"Display server" value:@"Wayland"],
        [self valueRow:NSLocalizedString(@"Compositor", @"") value:[NSString stringWithFormat:NSLocalizedString(@"neuswc with pdwm, %@", @""), [self processState:@[ @"neuswc", @"pdwm", @"swc-launch" ]]]],
        [self valueRow:NSLocalizedString(@"Window server", @"") value:NSLocalizedString(@"AppKit over WindowServer", @"")],
        [self valueRow:NSLocalizedString(@"Menu bar", @"") value:[NSString stringWithFormat:NSLocalizedString(@"MenuBar, %@", @""), [self processState:@[ @"MenuBar" ]]]],
        [self valueRow:NSLocalizedString(@"Dock", @"") value:[NSString stringWithFormat:NSLocalizedString(@"Dock, %@", @""), [self processState:@[ @"Dock" ]]]],
    ] at:y];
    return [self drawRenderDeviceAt:y];
}

- (NSString *)renderSaveMessage:(int)err
{
    switch (err) {
        case 0: return NSLocalizedString(@"Saved. It applies when the session restarts.", @"");
        case ECANCELED: return NSLocalizedString(@"Not changed: the password dialog was cancelled.", @"");
        case EAUTH: return NSLocalizedString(@"Not changed: an administrator's name and password are needed.", @"");
        case ENXIO: return NSLocalizedString(@"Not changed: the settings helper could not be started.", @"");
    }
    return [NSString stringWithFormat:NSLocalizedString(@"Could not save the setting (%s).", @""), strerror(err)];
}

// which GPU the compositor renders with, written for argon-session to read at the next start
- (CGFloat)drawRenderDeviceAt:(CGFloat)y
{
    NSString *current = PDRenderChoice();
    NSMutableArray *names = [NSMutableArray array];
    NSUInteger selected = 0;

    for (NSArray *c in renderChoices) {
        if ([c[0] isEqualToString:current])
            selected = [names count];
        [names addObject:c[1]];
    }
    // a value written by hand that is not in the list still shows
    if (selected == 0 && ![current isEqualToString:@"auto"]) {
        selected = [names count];
        [names addObject:current];
    }
    y = [self title:NSLocalizedString(@"Graphics", @"") at:y];
    return [self card:@[
        [self popupRow:NSLocalizedString(@"Render with", @"") items:names selected:selected pick:^(NSUInteger i) {
            NSString *value = i < [renderChoices count] ? renderChoices[i][0] : current;
            int err = PDSetRenderChoice(value);

            if (err == EACCES) {
                // a system-wide setting: the helper writes it once an administrator agreed in the password dialog
                [self setMessage:NSLocalizedString(@"Waiting for an administrator's password...", @"")];
                [self setNeedsDisplay:YES];
                [self retain];
                [value retain];
                dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
                    int e = PDSetRenderChoiceAsAdmin(value);

                    dispatch_async(dispatch_get_main_queue(), ^{
                        [self setMessage:[self renderSaveMessage:e]];
                        [self setNeedsDisplay:YES];
                        [value release];
                        [self release];
                    });
                });
                return;
            }
            [self setMessage:[self renderSaveMessage:err]];
            [self setNeedsDisplay:YES];
        }],
        [self buttonRow:NSLocalizedString(@"Restart Session", @"")
                   note:_message ?: NSLocalizedString(@"Changes apply at the next session start. Open windows close.", @"")
                 action:^{
            if (!PDRestartSession())
                [self setMessage:NSLocalizedString(@"The compositor is not running.", @"")];
            [self setNeedsDisplay:YES];
        }],
    ] at:y];
}

// text smoothing: PDFontSmoothingStyle in NSGlobalDomain is grayscale, rgb or bgr; unset, AppleFontSmoothing 0 means
// grayscale and otherwise the display's own subpixel order picks it. Onyx2D reads it when an app starts.
- (CGFloat)drawFontSmoothingAt:(CGFloat)y
{
    NSArray *values = @[ @"grayscale", @"rgb", @"bgr" ];
    NSArray *names = @[ NSLocalizedString(@"Grayscale antialiasing", @""), NSLocalizedString(@"RGB subpixel antialiasing", @""),
                        NSLocalizedString(@"BGR subpixel antialiasing", @"") ];
    id style = PDGlobalPref(@"PDFontSmoothingStyle"), legacy = PDGlobalPref(@"AppleFontSmoothing");
    NSUInteger selected = 0;

    if ([style isKindOfClass:[NSString class]] && [values indexOfObject:[style lowercaseString]] != NSNotFound)
        selected = [values indexOfObject:[style lowercaseString]];
    else if (!([legacy respondsToSelector:@selector(intValue)] && [legacy intValue] == 0))
        selected = (NSUInteger)CGDirectDisplayGetSubpixelLayout();
    if (selected >= [values count])
        selected = 0;

    y = [self title:NSLocalizedString(@"Text", @"") at:y];
    return [self card:@[
        [self popupRow:NSLocalizedString(@"Font smoothing", @"") items:names selected:selected pick:^(NSUInteger i) {
            PDSetGlobalPref(@"PDFontSmoothingStyle", values[i]);
            [self setMessage:NSLocalizedString(@"Applies to apps opened from now on.", @"")];
            [self setNeedsDisplay:YES];
        }],
    ] at:y];
}

// the display mode file displaymode keeps, and its mode client on a DRM framebuffer
#define PDDisplayModePrefs "/Library/Preferences/org.puredarwin.displaymode.plist"
#define PDDisplayModeClient 0x7064646dU // 'pddm'

static uint32_t numberIn(NSDictionary *d, NSString *key)
{
    id v = [d objectForKey:key];
    return [v isKindOfClass:[NSNumber class]] ? [v unsignedIntValue] : 0;
}

static NSString *stringProperty(io_service_t fb, CFStringRef name)
{
    CFTypeRef v = IORegistryEntryCreateCFProperty(fb, name, NULL, 0);
    NSString *s = v != NULL && CFGetTypeID(v) == CFStringGetTypeID() ? [[(NSString *)v copy] autorelease] : nil;

    if (v != NULL)
        CFRelease(v);
    return s;
}

// what displaymode and neuswc file a display under: the EDID's maker, product and serial, else driver:connector
static NSString *displayKey(io_service_t fb)
{
    CFTypeRef edid = IORegistryEntryCreateCFProperty(fb, CFSTR("IODisplayEDID"), NULL, 0);
    NSString *key = nil;
    NSString *connector = stringProperty(fb, CFSTR("PDDisplayConnectorName")) ?: stringProperty(fb, CFSTR("PDDisplayConnectorType"));
    io_name_t cls = "";
    NSString *driver;

    IOObjectGetClass(fb, cls);
    driver = [NSString stringWithUTF8String:cls];

    if (edid != NULL && CFGetTypeID(edid) == CFDataGetTypeID() && CFDataGetLength((CFDataRef)edid) >= 128) {
        const uint8_t *e = CFDataGetBytePtr((CFDataRef)edid);
        uint16_t mfg = (uint16_t)(e[8] << 8 | e[9]);

        key = [NSString stringWithFormat:@"%c%c%c-%04x-%08x", '@' + ((mfg >> 10) & 0x1f), '@' + ((mfg >> 5) & 0x1f),
               '@' + (mfg & 0x1f), e[10] | e[11] << 8, (unsigned)(e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24)];
    }
    if (edid != NULL)
        CFRelease(edid);
    return key ?: [NSString stringWithFormat:@"%@:%@", driver, [connector length] ? connector : @"0"];
}

static NSString *hzName(uint32_t mhz)
{
    const uint32_t hundredths = mhz / 10 + (mhz % 10 >= 5);
    NSString *n = hundredths % 100 == 0 ? [NSString stringWithFormat:@"%u", hundredths / 100] :
        [NSString stringWithFormat:@"%u.%02u", hundredths / 100, hundredths % 100];
    if ([n hasSuffix:@"0"] && [n rangeOfString:@"."].location != NSNotFound)
        n = [n substringToIndex:[n length] - 1];
    return [NSString stringWithFormat:NSLocalizedString(@"%@ Hz", @""), n];
}

static NSString *displayIdentity(io_service_t fb)
{
    CFTypeRef value = IORegistryEntryCreateCFProperty(fb, CFSTR("IODisplayEDID"), NULL, 0);
    NSString *name = nil;
    if (value != NULL && CFGetTypeID(value) == CFDataGetTypeID() &&
        CFDataGetLength((CFDataRef)value) >= 128) {
        const uint8_t *edid = CFDataGetBytePtr((CFDataRef)value);
        for (unsigned offset = 54; offset <= 108; offset += 18) {
            const uint8_t *descriptor = edid + offset;
            if (descriptor[0] || descriptor[1] || descriptor[2] || descriptor[3] != 0xfc)
                continue;
            NSUInteger length = 0;
            while (length < 13 && descriptor[5 + length] && descriptor[5 + length] != '\n')
                ++length;
            name = [[[[NSString alloc] initWithBytes:descriptor + 5 length:length
                encoding:NSASCIIStringEncoding] autorelease]
                stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
            if ([name length] != 0)
                break;
        }
        if ([name length] == 0) {
            const unsigned maker = (unsigned)edid[8] << 8 | edid[9];
            const unsigned a = (maker >> 10) & 31, b = (maker >> 5) & 31, c = maker & 31;
            if (a >= 1 && a <= 26 && b >= 1 && b <= 26 && c >= 1 && c <= 26)
                name = [NSString stringWithFormat:@"%c%c%c %04X", '@' + a, '@' + b, '@' + c,
                    (unsigned)edid[10] | (unsigned)edid[11] << 8];
        }
    }
    if (value != NULL)
        CFRelease(value);
    return [name length] ? name : stringProperty(fb, CFSTR("PDDisplayConnectorName")) ?:
        stringProperty(fb, CFSTR("PDDisplayConnectorType"));
}

- (void)loadDrmModes
{
    io_iterator_t iter;
    io_service_t fb, best = IO_OBJECT_NULL, first = IO_OBJECT_NULL;
    uint64_t bestID = UINT64_MAX, firstID = UINT64_MAX;
    unsigned bestPriority = 0;

    [_drmModes release];
    _drmModes = nil;
    [_drmKey release];
    _drmKey = nil;
    [_displayIdentity release];
    _displayIdentity = nil;
    _drmFixed = NO;
    [_compositorKey release];
    _compositorKey = nil;
    if (IOServiceGetMatchingServices(kIOMasterPortDefault, IOServiceMatching("IOFramebuffer"), &iter) != KERN_SUCCESS)
        return;
    // the oldest DRM framebuffer is the main display, as displaymode numbers them
    while ((fb = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
        CFTypeRef control = IORegistryEntryCreateCFProperty(fb, CFSTR("PDDisplayModeControl"), NULL, 0);
        uint64_t entry = 0;
        NSString *kind = control != NULL && CFGetTypeID(control) == CFStringGetTypeID() ?
            (NSString *)control : nil;
        unsigned priority = [kind isEqualToString:@"drm"] ? 2 :
            [kind isEqualToString:@"drm-fixed"] ? 1 : 0;

        if (control != NULL)
            CFRelease(control);
        IORegistryEntryGetRegistryEntryID(fb, &entry);
        if (priority > bestPriority || (priority != 0 && priority == bestPriority && entry < bestID)) {
            if (best != IO_OBJECT_NULL)
                IOObjectRelease(best);
            best = fb;
            bestID = entry;
            bestPriority = priority;
        } else if (priority == 0 && entry < firstID) {
            if (first != IO_OBJECT_NULL)
                IOObjectRelease(first);
            first = fb;
            firstID = entry;
        } else {
            IOObjectRelease(fb);
        }
    }
    IOObjectRelease(iter);
    // no DRM display: the compositor switches the oldest framebuffer's modes, they are filed under its key
    if (first != IO_OBJECT_NULL) {
        if (best == IO_OBJECT_NULL) {
            _compositorKey = [displayKey(first) retain];
            _displayIdentity = [displayIdentity(first) retain];
        }
        IOObjectRelease(first);
    }
    if (best == IO_OBJECT_NULL)
        return;
    CFTypeRef modes = IORegistryEntryCreateCFProperty(best, CFSTR("PDDisplayModes"), NULL, 0);
    if (modes != NULL && CFGetTypeID(modes) == CFArrayGetTypeID()) {
        _drmModes = [(NSArray *)modes copy];
        _drmKey = [displayKey(best) retain];
        _drmEntry = bestID;
        _drmFixed = bestPriority == 1;
        _displayIdentity = [displayIdentity(best) retain];
    }
    if (modes != NULL)
        CFRelease(modes);
    IOObjectRelease(best);
}

// switches the main DRM display to a mode ID through its mode client, which any user may do
- (BOOL)sendDrmSelector:(uint32_t)selector value:(uint64_t)value
{
    io_service_t fb = IOServiceGetMatchingService(kIOMasterPortDefault, IORegistryEntryIDMatching(_drmEntry));
    io_connect_t conn = IO_OBJECT_NULL;
    kern_return_t kr = KERN_FAILURE;

    if (fb == IO_OBJECT_NULL)
        return NO;
    if (IOServiceOpen(fb, mach_task_self(), PDDisplayModeClient, &conn) == KERN_SUCCESS) {
        kr = IOConnectCallScalarMethod(conn, selector, &value, 1, NULL, NULL);
        IOServiceClose(conn);
    }
    IOObjectRelease(fb);
    return kr == KERN_SUCCESS;
}

- (BOOL)switchDrmMode:(uint32_t)modeID
{
    return [self sendDrmSelector:0 value:modeID];
}

// the built-in screen, nil on a machine without one that can be dimmed. 0 is its lowest visible level
- (NSDictionary *)brightnessRow
{
    struct pdpanel panel;
    BOOL there = pdpanel_open(&panel) == 0 && panel.level_service != IO_OBJECT_NULL;
    int percent = panel.percent;

    pdpanel_close(&panel);
    if (!there)
        return nil;
    return [self sliderRow:NSLocalizedString(@"Brightness", @"") value:percent / 100.0 change:^(CGFloat fraction, BOOL dragging) {
        struct pdpanel p;
        BOOL changed = pdpanel_open(&p) == 0 && pdpanel_set_percent(&p, (int)lround(fraction * 100)) == KERN_SUCCESS;

        pdpanel_close(&p);
        [self setMessage:changed ? nil : NSLocalizedString(@"The display did not accept that brightness.", @"")];
        [self setNeedsDisplay:YES];
    }];
}

// a mode of the compositor's list by its CoreGraphics ID, switched through the compositor
- (BOOL)switchCompositorMode:(uint32_t)modeID
{
    CFIndex count = _displayModes != nil ? CFArrayGetCount((CFArrayRef)_displayModes) : 0;

    for (CFIndex i = 0; i < count; i++) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex((CFArrayRef)_displayModes, i);

        if ((uint32_t)CGDisplayModeGetIODisplayModeID(m) == modeID)
            return CGDisplaySetDisplayMode(CGMainDisplayID(), m, NULL) == kCGErrorSuccess;
    }
    return NO;
}

static NSDictionary *compositorMode(CGDisplayModeRef m)
{
    return @{ @"ID" : @(CGDisplayModeGetIODisplayModeID(m)), @"Width" : @(CGDisplayModeGetWidth(m)), @"Height" : @(CGDisplayModeGetHeight(m)),
              @"RefreshMilliHz" : @((uint32_t)round(CGDisplayModeGetRefreshRate(m) * 1000)) };
}

// as for a DRM display: the new mode reverts after 15 s unless kept, only a kept one is filed
- (void)applyCompositorMode:(CGDisplayModeRef)mode currentID:(int32_t)currentID
{
    CGDisplayModeRef current = NULL;
    CFIndex count = _displayModes != nil ? CFArrayGetCount((CFArrayRef)_displayModes) : 0;

    if (mode == NULL || CGDisplayModeGetIODisplayModeID(mode) == currentID)
        return;
    // the mode it is in now, from the list, for a revert
    for (CFIndex i = 0; i < count; i++) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex((CFArrayRef)_displayModes, i);

        if (CGDisplayModeGetIODisplayModeID(m) == currentID)
            current = m;
    }
    [self endModeConfirmation];
    if (CGDisplaySetDisplayMode(CGMainDisplayID(), mode, NULL) != kCGErrorSuccess) {
        [self setMessage:NSLocalizedString(@"The compositor did not accept that resolution.", @"")];
        [self setNeedsDisplay:YES];
        return;
    }
    _keepMode = [compositorMode(mode) retain];
    _revertMode = current != NULL ? [compositorMode(current) retain] : nil;
    _keepCompositor = YES;
    _revertLeft = 15;
    _revertTimer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(revertTick:) userInfo:nil repeats:YES];
    [self setNeedsDisplay:YES];
}

// the row that asks to keep a new mode, nil when none waits
- (NSDictionary *)keepModeRow
{
    if (_keepMode == nil)
        return nil;
    return [self row:44 draw:^(NSRect r) {
        NSDictionary *a = attrs(@"Inter-Regular", 12, rgb(0x1b, 0x1b, 0x1b));
        NSString *text = [NSString stringWithFormat:NSLocalizedString(@"Keep this display mode? Reverting in %d s", @""), _revertLeft];
        CGFloat mid = NSMidY(r), right = NSMaxX(r) - 12;

        [text drawAtPoint:NSMakePoint(NSMinX(r) + 12, mid - [text sizeWithAttributes:a].height / 2) withAttributes:a];
        right = [self wifiControl:NSLocalizedString(@"Keep", @"") button:YES right:right mid:mid action:^{ [self keepMode]; }];
        [self wifiControl:NSLocalizedString(@"Revert", @"") button:YES right:right mid:mid action:^{ [self revertMode]; }];
    }];
}

- (void)endModeConfirmation
{
    [_revertTimer invalidate];
    _revertTimer = nil;
    [_keepMode release];
    _keepMode = nil;
    [_revertMode release];
    _revertMode = nil;
    _keepCompositor = NO;
}

// the mode did not show or was not wanted: the one before comes back
- (void)revertMode
{
    NSDictionary *back = [[_revertMode retain] autorelease];
    BOOL compositor = _keepCompositor;

    [self endModeConfirmation];
    if (compositor) {
        if (back != nil && ![self switchCompositorMode:numberIn(back, @"ID")])
            [self setMessage:NSLocalizedString(@"The previous display mode could not be restored.", @"")];
        [self setNeedsDisplay:YES];
        return;
    }
    if (back != nil && ![self switchDrmMode:numberIn(back, @"ID")])
        [self setMessage:NSLocalizedString(@"The previous display mode could not be restored.", @"")];
    [self loadDrmModes];
    [self setNeedsDisplay:YES];
}

- (void)revertTick:(NSTimer *)t
{
    if (--_revertLeft <= 0)
        [self revertMode];
    else
        [self setNeedsDisplay:YES];
}

// kept: filed for displaymode apply at the next boot, through the settings service as root
- (void)keepMode
{
    NSDictionary *m = [[_keepMode retain] autorelease];
    NSString *value = [NSString stringWithFormat:@"%ux%u@%u", numberIn(m, @"Width"), numberIn(m, @"Height"), numberIn(m, @"RefreshMilliHz")];
    NSString *key = _keepCompositor ? _compositorKey : _drmKey;
    CGDisplayConfigRef config;

    // the compositor takes the mode back when Settings quits unless it is told to keep it
    if (_keepCompositor && CGBeginDisplayConfiguration(&config) == kCGErrorSuccess)
        CGCompleteDisplayConfiguration(config, kCGConfigureForSession);
    [self endModeConfirmation];
    if (m != nil && key != nil && pdsys_set(PDDisplayModePrefs, [key UTF8String], [value UTF8String]) != 0)
        [self setMessage:NSLocalizedString(@"The mode stays for this session. Keeping it after a restart needs an administrator.", @"")];
    [self setNeedsDisplay:YES];
}

- (void)applyDrmMode:(NSDictionary *)mode current:(NSDictionary *)current
{
    if (mode == nil || numberIn(mode, @"ID") == numberIn(current, @"ID"))
        return;
    [self endModeConfirmation];
    [self setMessage:nil];
    if (![self switchDrmMode:numberIn(mode, @"ID")]) {
        [self setMessage:NSLocalizedString(@"The display did not accept that mode.", @"")];
        [self setNeedsDisplay:YES];
        return;
    }
    _keepMode = [mode retain];
    _revertMode = [current retain];
    _keepCompositor = NO;
    _revertLeft = 15;
    _revertTimer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(revertTick:) userInfo:nil repeats:YES];
    [self loadDrmModes];
    [self setNeedsDisplay:YES];
}

- (CGFloat)drawDrmDisplaysAt:(CGFloat)y
{
    NSDictionary *current = nil, *preferred = nil;
    NSMutableArray *sizes = [NSMutableArray array], *sizeNames = [NSMutableArray array];
    NSMutableArray *rates = [NSMutableArray array], *rateNames = [NSMutableArray array];
    NSUInteger sizeIndex = 0, rateIndex = 0;

    for (NSDictionary *m in _drmModes) {
        if ([[m objectForKey:@"Current"] boolValue])
            current = m;
        if (preferred == nil && [[m objectForKey:@"Preferred"] boolValue])
            preferred = m;
    }
    if (current == nil)
        current = [_drmModes firstObject];
    uint32_t cw = numberIn(current, @"Width"), ch = numberIn(current, @"Height"), cmhz = numberIn(current, @"RefreshMilliHz");
    NSDictionary *brightnessRow = [self brightnessRow];
    if (_drmFixed) {
        NSString *resolution = [NSString stringWithFormat:NSLocalizedString(@"%1$.0f × %2$.0f", @""), (double)cw, (double)ch];
        y = [self card:@[
            [self valueRow:NSLocalizedString(@"Display", @"") value:_displayIdentity ?: PDGraphics()],
            [self valueRow:NSLocalizedString(@"Resolution", @"") value:resolution],
            [self valueRow:NSLocalizedString(@"Refresh rate", @"") value:hzName(cmhz)],
        ] at:y];
        if (brightnessRow != nil)
            y = [self card:@[brightnessRow] at:y];
        if (_message != nil)
            y = [self lead:_message at:y];
        return [self drawFontSmoothingAt:y];
    }
    NSSize native = preferred ? NSMakeSize(numberIn(preferred, @"Width"), numberIn(preferred, @"Height")) : NSZeroSize;

    for (NSDictionary *m in _drmModes) {
        NSValue *size = [NSValue valueWithSize:NSMakeSize(numberIn(m, @"Width"), numberIn(m, @"Height"))];
        NSNumber *mhz = @(numberIn(m, @"RefreshMilliHz"));

        if (![sizes containsObject:size])
            [sizes addObject:size];
        // every rate the current size has, 59.94 and 60 are separate modes
        if (numberIn(m, @"Width") == cw && numberIn(m, @"Height") == ch && ![rates containsObject:mhz])
            [rates addObject:mhz];
    }
    [sizes sortUsingComparator:^NSComparisonResult(NSValue *a, NSValue *b) {
        CGFloat x = [a sizeValue].width * [a sizeValue].height, z = [b sizeValue].width * [b sizeValue].height;
        return x > z ? NSOrderedAscending : x < z ? NSOrderedDescending : NSOrderedSame;
    }];
    [rates sortUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) { return [b compare:a]; }];
    for (NSValue *v in sizes) {
        NSSize sz = [v sizeValue];
        NSString *name = [NSString stringWithFormat:NSLocalizedString(@"%1$.0f \u00d7 %2$.0f", @""), sz.width, sz.height];

        if (sz.width == cw && sz.height == ch)
            sizeIndex = [sizeNames count];
        if (NSEqualSizes(sz, native))
            name = [NSString stringWithFormat:NSLocalizedString(@"%@ (Default)", @""), name];
        [sizeNames addObject:name];
    }
    for (NSNumber *mhz in rates) {
        if ([mhz unsignedIntValue] == cmhz)
            rateIndex = [rateNames count];
        [rateNames addObject:hzName([mhz unsignedIntValue])];
    }
    // the fastest mode of a size, or the one of that size and rate
    NSDictionary *(^find)(NSSize, uint32_t) = ^NSDictionary *(NSSize sz, uint32_t mhz) {
        NSDictionary *best = nil;

        for (NSDictionary *m in _drmModes) {
            if (numberIn(m, @"Width") != sz.width || numberIn(m, @"Height") != sz.height)
                continue;
            if (mhz != 0 && numberIn(m, @"RefreshMilliHz") == mhz)
                return m;
            if (best == nil || numberIn(m, @"RefreshMilliHz") > numberIn(best, @"RefreshMilliHz"))
                best = m;
        }
        return best;
    };

    NSMutableArray *rows = [NSMutableArray arrayWithObject:
        [self valueRow:NSLocalizedString(@"Display", @"") value:_displayIdentity ?: PDGraphics()]];
    NSString *resolutionLabel = NSLocalizedString(@"Resolution", @"");
    if ([sizes count] == 1) {
        NSString *resolution = [NSString stringWithFormat:@"%u × %u", cw, ch];
        [rows addObject:[self valueRow:resolutionLabel value:resolution]];
    } else {
        [rows addObject:[self popupRow:resolutionLabel items:sizeNames selected:sizeIndex pick:^(NSUInteger i) {
            [self applyDrmMode:find([sizes[i] sizeValue], 0) current:current];
        }]];
    }
    NSString *refreshLabel = NSLocalizedString(@"Refresh rate", @"");
    if ([rates count] == 1) {
        [rows addObject:[self valueRow:refreshLabel value:hzName(cmhz)]];
    } else {
        [rows addObject:[self popupRow:refreshLabel items:rateNames selected:rateIndex pick:^(NSUInteger i) {
            [self applyDrmMode:find(NSMakeSize(cw, ch), [rates[i] unsignedIntValue]) current:current];
        }]];
    }
    // as on macOS: the new mode reverts by itself unless it is kept, in case the display shows nothing
    if (brightnessRow != nil)
        [rows addObject:brightnessRow];
    if (_keepMode != nil)
        [rows addObject:[self keepModeRow]];
    y = [self card:rows at:y];
    if (_message != nil)
        y = [self lead:_message at:y];
    return [self drawFontSmoothingAt:y];
}

- (CGFloat)drawDisplaysAt:(CGFloat)y
{
    if ([_drmModes count] > 0)
        return [self drawDrmDisplaysAt:y];
    CGDisplayModeRef current = CGDisplayCopyDisplayMode(CGMainDisplayID());
    size_t currentW = CGDisplayModeGetWidth(current), currentH = CGDisplayModeGetHeight(current);
    double currentHz = CGDisplayModeGetRefreshRate(current);
    int32_t currentID = CGDisplayModeGetIODisplayModeID(current);
    NSMutableArray *sizes = [NSMutableArray array], *sizeNames = [NSMutableArray array];
    NSMutableArray *rates = [NSMutableArray array], *rateNames = [NSMutableArray array];
    CFIndex count = _displayModes != nil ? CFArrayGetCount((CFArrayRef)_displayModes) : 0;
    NSUInteger sizeIndex = 0, rateIndex = 0;

    CGDisplayModeRelease(current);
    // the array holds CGDisplayModeRefs, which are not objects
    for (CFIndex i = 0; i < count; i++) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex((CFArrayRef)_displayModes, i);
        NSValue *size = [NSValue valueWithSize:NSMakeSize(CGDisplayModeGetWidth(m), CGDisplayModeGetHeight(m))];
        NSNumber *hz = @(round(CGDisplayModeGetRefreshRate(m)));

        if (![sizes containsObject:size])
            [sizes addObject:size];
        if (CGDisplayModeGetWidth(m) == currentW && CGDisplayModeGetHeight(m) == currentH && ![rates containsObject:hz])
            [rates addObject:hz];
    }
    // largest first, as macOS lists them
    [sizes sortUsingComparator:^NSComparisonResult(NSValue *x, NSValue *y) {
        CGFloat ax = [x sizeValue].width * [x sizeValue].height, ay = [y sizeValue].width * [y sizeValue].height;
        return ax > ay ? NSOrderedAscending : ax < ay ? NSOrderedDescending : NSOrderedSame;
    }];
    [rates sortUsingComparator:^NSComparisonResult(NSNumber *x, NSNumber *y) { return [y compare:x]; }];
    for (NSValue *v in sizes) {
        NSSize sz = [v sizeValue];

        if (sz.width == currentW && sz.height == currentH)
            sizeIndex = [sizeNames count];
        [sizeNames addObject:[NSString stringWithFormat:NSLocalizedString(@"%1$.0f × %2$.0f", @""), sz.width, sz.height]];
    }
    for (NSNumber *hz in rates) {
        if ([hz doubleValue] == round(currentHz))
            rateIndex = [rateNames count];
        [rateNames addObject:[NSString stringWithFormat:NSLocalizedString(@"%@ Hz", @""), hz]];
    }

    // the mode with this size and rate, or the fastest one at this size
    CGDisplayModeRef (^find)(NSSize, double) = ^CGDisplayModeRef(NSSize sz, double hz) {
        CGDisplayModeRef best = NULL;

        for (CFIndex i = 0; i < count; i++) {
            CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex((CFArrayRef)_displayModes, i);

            if (CGDisplayModeGetWidth(m) != sz.width || CGDisplayModeGetHeight(m) != sz.height)
                continue;
            if (round(CGDisplayModeGetRefreshRate(m)) == round(hz))
                return m;
            if (best == NULL || CGDisplayModeGetRefreshRate(m) > CGDisplayModeGetRefreshRate(best))
                best = m;
        }
        return best;
    };
    void (^apply)(CGDisplayModeRef) = ^(CGDisplayModeRef mode) {
        [self applyCompositorMode:mode currentID:currentID];
    };

    if (count == 0) {
        y = [self card:@[
            [self valueRow:NSLocalizedString(@"Display", @"") value:_displayIdentity ?: PDGraphics()],
            [self valueRow:NSLocalizedString(@"Resolution", @"") value:[NSString stringWithFormat:NSLocalizedString(@"%zu × %zu", @""), currentW, currentH]],
        ] at:y];
        if ([self brightnessRow] != nil)
            y = [self card:@[ [self brightnessRow] ] at:y];
        return [self drawFontSmoothingAt:y];
    }
    // five sizes from Larger Text to More Space, each a little desktop drawn at that mode's scale
    NSMutableArray *previews = [NSMutableArray array];
    NSUInteger shown = MIN([sizes count], 5);

    for (NSUInteger k = 0; k < shown; k++) {
        NSUInteger i = shown < 2 ? 0 : ([sizes count] - 1) - k * ([sizes count] - 1) / (shown - 1);

        if (![previews containsObject:sizes[i]])
            [previews addObject:sizes[i]];
    }
    if (![previews containsObject:sizes[sizeIndex]] && [previews count] > 0) {
        [previews replaceObjectAtIndex:[previews count] / 2 withObject:sizes[sizeIndex]];
        [previews sortUsingComparator:^NSComparisonResult(NSValue *x, NSValue *y) {
            CGFloat ax = [x sizeValue].width * [x sizeValue].height, ay = [y sizeValue].width * [y sizeValue].height;
            return ax < ay ? NSOrderedAscending : ax > ay ? NSOrderedDescending : NSOrderedSame;
        }];
    }

    y = [self card:@[
        [self row:132 draw:^(NSRect r) {
            NSUInteger n = [previews count];
            CGFloat tileW = 96, gap = floor((NSWidth(r) - 24 - n * tileW) / MAX(n, 1));
            NSDictionary *a = attrs(@"Inter-Regular", 11, rgb(0x4a, 0x4a, 0x4a));

            for (NSUInteger k = 0; k < n; k++) {
                NSSize mode = [previews[k] sizeValue];
                CGFloat tileH = round(tileW * mode.height / mode.width), f = tileW / mode.width;
                NSRect t = NSMakeRect(NSMinX(r) + 12 + gap / 2 + k * (tileW + gap), NSMinY(r) + 14 + (60 - tileH) / 2, tileW, tileH);
                BOOL on = mode.width == currentW && mode.height == currentH;
                NSRect win = NSMakeRect(NSMinX(t) + 40 * f, NSMinY(t) + 70 * f, MIN(700 * f, tileW - 8), MIN(450 * f, tileH - 10));
                NSRect dock = NSMakeRect(NSMidX(t) - 200 * f, NSMaxY(t) - 70 * f, 400 * f, 60 * f);
                NSString *name = [NSString stringWithFormat:NSLocalizedString(@"%1$.0f × %2$.0f", @""), mode.width, mode.height];
                NSSize ns = [name sizeWithAttributes:a];

                if (on) {
                    [accent() setFill];
                    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(t, -3, -3) xRadius:6 yRadius:6] fill];
                }
                [NSGraphicsContext saveGraphicsState];
                [[NSBezierPath bezierPathWithRoundedRect:t xRadius:4 yRadius:4] addClip];
                // the real desktop picture, laid out as the Dock lays it out at that mode's size, not a fixed gradient
                drawDesktopPreview(t, mode);
                [[NSColor colorWithCalibratedWhite:1 alpha:0.85] setFill];
                NSRectFill(NSMakeRect(NSMinX(t), NSMinY(t), tileW, MAX(24 * f, 1.5)));
                [[NSColor colorWithCalibratedWhite:0 alpha:0.15] setFill];
                [[NSBezierPath bezierPathWithRoundedRect:NSOffsetRect(win, 0, 0.5) xRadius:2 yRadius:2] fill];
                [fixed(0xf4, 0xf1, 0xee) setFill];
                [[NSBezierPath bezierPathWithRoundedRect:win xRadius:2 yRadius:2] fill];
                [[NSColor whiteColor] setFill];
                NSRectFill(NSMakeRect(NSMinX(win), NSMinY(win), NSWidth(win), MAX(38 * f, 1.5)));
                [[NSColor colorWithCalibratedWhite:1 alpha:0.6] setFill];
                [[NSBezierPath bezierPathWithRoundedRect:dock xRadius:2 yRadius:2] fill];
                [NSGraphicsContext restoreGraphicsState];
                [name drawAtPoint:NSMakePoint(NSMidX(t) - ns.width / 2, NSMinY(r) + 84) withAttributes:a];
                // one size is just the display's own, the hints only mean something between two ends
                if (n > 1 && (k == 0 || k == n - 1)) {
                    NSString *hint = k == 0 ? NSLocalizedString(@"Larger Text", @"") : NSLocalizedString(@"More Space", @"");
                    NSDictionary *h = attrs(@"Inter-Regular", 10, rgb(0x8a, 0x8a, 0x8a));
                    NSSize hs = [hint sizeWithAttributes:h];

                    [hint drawAtPoint:NSMakePoint(NSMidX(t) - hs.width / 2, NSMinY(r) + 100) withAttributes:h];
                }
                [self hit:NSMakeRect(NSMinX(t) - 4, NSMinY(r), tileW + 8, NSHeight(r)) block:^(NSPoint p, BOOL dragging) {
                    if (dragging || on)
                        return;
                    apply(find(mode, currentHz));
                }];
            }
        }],
    ] at:y];

    NSMutableArray *rows = [NSMutableArray arrayWithObjects:
        [self valueRow:NSLocalizedString(@"Display", @"") value:_displayIdentity ?: PDGraphics()],
        [self popupRow:NSLocalizedString(@"Resolution", @"") items:sizeNames selected:sizeIndex pick:^(NSUInteger i) {
            apply(find([sizes[i] sizeValue], currentHz));
        }],
        [self popupRow:NSLocalizedString(@"Refresh rate", @"") items:rateNames selected:rateIndex pick:^(NSUInteger i) {
            apply(find(NSMakeSize(currentW, currentH), [rates[i] doubleValue]));
        }], nil];
    NSDictionary *brightnessRow = [self brightnessRow];
    if (brightnessRow != nil)
        [rows addObject:brightnessRow];
    if (_keepMode != nil)
        [rows addObject:[self keepModeRow]];
    y = [self card:rows at:y];
    return [self drawFontSmoothingAt:y];
}

// a link or a small button at the right of a row, laid out right to left
- (CGFloat)wifiControl:(NSString *)title button:(BOOL)button right:(CGFloat)right mid:(CGFloat)mid action:(void (^)(void))action
{
    NSDictionary *a = attrs(@"Inter-Regular", 12, button ? rgb(0x1b, 0x1b, 0x1b) : accent());
    NSSize s = [title sizeWithAttributes:a];
    NSRect b = button ? NSMakeRect(right - s.width - 20, mid - 11, s.width + 20, 22) : NSMakeRect(right - s.width, mid - 9, s.width, 18);

    if (button) {
        drawCapsule(b, NO);
    }
    [title drawAtPoint:NSMakePoint(NSMinX(b) + (button ? 10 : 0), mid - s.height / 2) withAttributes:a];
    [self hit:NSInsetRect(b, -3, -4) block:^(NSPoint p, BOOL dragging) {
        if (!dragging)
            action();
    }];
    return NSMinX(b) - 12;
}

// one network: the glyph in its circle, the name with a line under it, and what can be done with it
- (NSDictionary *)wifiRow:(NSString *)name sub:(NSString *)sub level:(int)level on:(BOOL)on lock:(BOOL)lock
                  actions:(NSArray *)actions
{
    return [self row:(sub != nil ? 46 : ROW_MIN) draw:^(NSRect r) {
        NSRect circle = NSMakeRect(NSMinX(r) + 12, NSMidY(r) - 12, 24, 24);
        CGFloat right = NSMaxX(r) - 12, x = NSMinX(r) + 46;
        PDWiFi *w = [PDWiFi shared];

        [(on ? accent() : rgba(127, 127, 127, 0.16)) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:circle] fill];
        PDDrawWiFiGlyph(NSInsetRect(circle, 5, 5), level, on ? [NSColor whiteColor] : rgb(0x1b, 0x1b, 0x1b), YES);
        for (NSArray *act in [actions reverseObjectEnumerator])
            right = [self wifiControl:act[0] button:[act[1] boolValue] right:right mid:NSMidY(r) action:act[2]];
        if ([w.busy isEqualToString:name]) {
            wifiSpinRect = NSMakeRect(right - 12, NSMidY(r) - 7, 14, 14);
            PDDrawWiFiSpinner(wifiSpinRect, accent());
            [self setNeedsDisplay:YES];
        }
        [self drawLabel:name sub:sub in:NSMakeRect(x, NSMinY(r), right - x - 30, NSHeight(r)) code:NO];
        if (lock) {
            NSDictionary *a = attrs(@"Inter-Regular", 13, rgb(0x1b, 0x1b, 0x1b));
            CGFloat lx = x + MIN([name sizeWithAttributes:a].width, right - x - 40) + 7;
            PDDrawWiFiLock(NSMakeRect(lx, NSMidY(r) - (sub ? 13 : 6), 10, 12), rgba(127, 127, 127, 0.8), YES);
        }
    }];
}

// the demo's Wi-Fi pane: the switch, the joined network and its details, known and other networks, then Ethernet
- (CGFloat)drawNetworkAt:(CGFloat)y
{
    PDWiFi *w = [PDWiFi shared];
    PDWiFiNetwork *cur = w.current;
    NSColor *tint = accent();
    NSMutableArray *rows = [NSMutableArray array];
    NSArray *ifs = PDNetworkInterfaces();
    NSString *wifiIP = nil;
    NSMutableArray *eth = [NSMutableArray array];

    for (NSArray *i in ifs) {
        if (w.interface && [i[0] isEqualToString:w.interface])
            wifiIP = [[i[1] componentsSeparatedByString:@" "] firstObject];
        else
            [eth addObject:i];
    }

    if (!w.hardware) {
        y = [self card:@[ [self valueRow:NSLocalizedString(@"Wireless", @"") value:NSLocalizedString(@"No wireless hardware", @"")] ] at:y];
    } else {
        NSString *state = !w.powered ? NSLocalizedString(@"Off", @"") : cur ? [NSString stringWithFormat:NSLocalizedString(@"Connected to %@", @""), cur.ssid]
                        : w.busy ? [NSString stringWithFormat:NSLocalizedString(@"Joining %@…", @""), w.busy] : w.lastError ?: NSLocalizedString(@"Not connected", @"");
        [rows addObject:[self switchRow:NSLocalizedString(@"Wireless", @"") sub:state code:NO dot:nil on:w.powered enabled:YES toggle:^(BOOL on) {
            [w setPower:on];
        }]];
        if (cur) {
            NSString *sub = cur.security ? [NSString stringWithFormat:NSLocalizedString(@"Connected · %@ Personal", @""), cur.security] : NSLocalizedString(@"Connected", @"");
            [rows addObject:[self wifiRow:cur.ssid sub:sub level:[cur bars] on:YES lock:NO actions:@[
                @[ _wifiDetails ? NSLocalizedString(@"Hide Details", @"") : NSLocalizedString(@"Details…", @""), @NO, heap(^{ _wifiDetails = !_wifiDetails; [self setNeedsDisplay:YES]; }) ],
                @[ NSLocalizedString(@"Forget", @""), @NO, heap(^{ [w forget:cur.ssid]; }) ],
                @[ NSLocalizedString(@"Disconnect", @""), @YES, heap(^{ [w leave]; }) ],
            ]]];
            if (_wifiDetails) {
                NSArray *facts = @[
                    @[ NSLocalizedString(@"IP address", @""), wifiIP ?: NSLocalizedString(@"Waiting for DHCP", @"") ],
                    @[ NSLocalizedString(@"Security", @""), cur.security ? [cur.security stringByAppendingString:NSLocalizedString(@" Personal", @"")] : NSLocalizedString(@"None", @"") ],
                    @[ NSLocalizedString(@"Channel", @""), [NSString stringWithFormat:NSLocalizedString(@"%1$u (%2$@ GHz)", @""), cur.channel, cur.channel > 14 ? @"5" : @"2.4"] ],
                    @[ NSLocalizedString(@"Signal", @""), [NSString stringWithFormat:NSLocalizedString(@"%d dBm", @""), cur.rssi] ],
                    @[ NSLocalizedString(@"Wireless address", @""), w.hardwareAddress ?: @"" ],
                    @[ NSLocalizedString(@"Interface", @""), w.interface ?: @"" ],
                ];
                [rows addObject:[self row:[facts count] * 19 + 14 draw:^(NSRect r) {
                    CGFloat fy = NSMinY(r) + 8;
                    for (NSArray *f in facts) {
                        [f[0] drawAtPoint:NSMakePoint(NSMinX(r) + 46, fy) withAttributes:attrs(@"Inter-Regular", 12, rgb(0x8a, 0x8a, 0x8a))];
                        [f[1] drawAtPoint:NSMakePoint(NSMinX(r) + 176, fy) withAttributes:attrs(@"Inter-Regular", 12, rgb(0x1b, 0x1b, 0x1b))];
                        fy += 19;
                    }
                }]];
            }
        }
        y = [self card:rows at:y];

        if (w.powered) {
            NSMutableArray *known = [NSMutableArray array], *other = [NSMutableArray array];
            NSMutableDictionary *inRange = [NSMutableDictionary dictionary];

            for (PDWiFiNetwork *n in w.inRange)
                inRange[n.ssid] = n;
            for (NSString *k in w.known) {
                PDWiFiNetwork *n = inRange[k];
                NSMutableArray *acts = [NSMutableArray arrayWithObject:@[ NSLocalizedString(@"Forget", @""), @NO, heap(^{ [w forget:k]; }) ]];
                if (cur && [cur.ssid isEqualToString:k])
                    continue;
                if (n)
                    [acts addObject:@[ NSLocalizedString(@"Join", @""), @YES, heap(^{ [w pick:n accent:tint]; }) ]];
                [known addObject:[self wifiRow:k sub:n ? NSLocalizedString(@"In range", @"") : NSLocalizedString(@"Not in range", @"") level:n ? [n bars] : 0 on:NO lock:NO actions:acts]];
            }
            if ([known count]) {
                y = [self title:NSLocalizedString(@"Known Networks", @"") at:y];
                y = [self card:known at:y];
            }
            for (PDWiFiNetwork *n in w.inRange) {
                if (n.known || (cur && [cur.ssid isEqualToString:n.ssid]))
                    continue;
                [other addObject:[self wifiRow:n.ssid sub:nil level:[n bars] on:NO lock:n.security != nil actions:@[
                    @[ NSLocalizedString(@"Join", @""), @YES, heap(^{ [w pick:n accent:tint]; }) ],
                ]]];
            }
            if ([other count] == 0)
                [other addObject:[self valueRow:w.scanning ? NSLocalizedString(@"Looking for networks…", @"") : NSLocalizedString(@"No other networks in range", @"") value:@""]];
            [other addObject:[self row:ROW_MIN draw:^(NSRect r) {
                [self wifiControl:NSLocalizedString(@"Other Network…", @"") button:NO right:NSMinX(r) + 12 + [NSLocalizedString(@"Other Network…", @"") sizeWithAttributes:attrs(@"Inter-Regular", 12, accent())].width
                              mid:NSMidY(r) action:^{ [w joinOther:tint]; }];
                // a scan on demand, the list otherwise refreshes when the pane opens and the radio turns on
                [self wifiControl:w.scanning ? NSLocalizedString(@"Scanning…", @"") : NSLocalizedString(@"Scan Again", @"")
                           button:NO right:NSMaxX(r) - 12 mid:NSMidY(r) action:^{
                    if (!w.scanning)
                        [w scan];
                }];
            }]];
            y = [self title:NSLocalizedString(@"Other Networks", @"") at:y];
            y = [self card:other at:y];
        }
    }

    NSMutableArray *er = [NSMutableArray array];
    NSArray *dns = PDNameServers();
    for (NSArray *i in eth)
        [er addObject:[self valueRow:i[0] value:i[1]]];
    if ([er count] == 0)
        [er addObject:[self valueRow:NSLocalizedString(@"Ethernet", @"") value:NSLocalizedString(@"No cable connected", @"")]];
    [er addObject:[self valueRow:@"DNS" value:[dns count] > 0 ? [dns componentsJoinedByString:@", "] : @"mDNSResponder"]];
    y = [self title:NSLocalizedString(@"Ethernet", @"") at:y];
    return [self card:er at:y];
}

- (CGFloat)drawSoundAt:(CGFloat)y
{
    NSArray *outputs = PDSoundDevices(NO), *inputs = PDSoundDevices(YES);
    AudioDeviceID out = PDSoundDefault(NO), in = PDSoundDefault(YES);
    NSMutableArray *rows = [NSMutableArray array], *names = [NSMutableArray array];
    NSUInteger selected = NSNotFound;

    PDSoundWatch();
    for (NSUInteger i = 0; i < [outputs count]; i++) {
        [names addObject:outputs[i][1]];
        if ([outputs[i][0] unsignedIntValue] == out)
            selected = i;
    }
    if ([outputs count] == 0) {
        [rows addObject:[self valueRow:NSLocalizedString(@"Output", @"") value:NSLocalizedString(@"No audio device", @"")]];
    } else {
        BOOL muted = PDSoundMuted(out);

        [rows addObject:[self popupRow:NSLocalizedString(@"Output device", @"") items:names selected:selected pick:^(NSUInteger i) {
            PDSoundSetDefault(NO, [outputs[i][0] unsignedIntValue]);
            [self setNeedsDisplay:YES];
        }]];
        [rows addObject:[self sliderRow:NSLocalizedString(@"Output volume", @"") value:PDSoundVolume(out) change:^(CGFloat v, BOOL dragging) {
            PDSoundSetVolume(out, (Float32)v);
            [self setNeedsDisplay:YES];
        }]];
        [rows addObject:[self switchRow:NSLocalizedString(@"Mute", @"") sub:nil code:NO dot:nil on:muted enabled:YES toggle:^(BOOL on) {
            PDSoundSetMuted(out, on);
            [self setNeedsDisplay:YES];
        }]];
    }
    y = [self title:NSLocalizedString(@"Output", @"") at:y];
    y = [self card:rows at:y];

    if ([outputs count] > 0) {
        NSMutableArray *list = [NSMutableArray array];

        for (NSArray *d in outputs) {
            NSString *rate = [NSString stringWithFormat:NSLocalizedString(@"%.1f kHz", @""), [d[2] doubleValue] / 1000];
            NSString *value = [d[0] unsignedIntValue] == out ? [NSString stringWithFormat:NSLocalizedString(@"%@, in use", @""), rate] : rate;
            [list addObject:[self valueRow:d[1] value:value]];
        }
        y = [self title:NSLocalizedString(@"Output Devices", @"") at:y];
        y = [self card:list at:y];
    }

    NSMutableArray *inRows = [NSMutableArray array], *inNames = [NSMutableArray array];
    NSUInteger inSelected = NSNotFound;

    for (NSUInteger i = 0; i < [inputs count]; i++) {
        [inNames addObject:inputs[i][1]];
        if ([inputs[i][0] unsignedIntValue] == in)
            inSelected = i;
    }
    if ([inputs count] == 0)
        [inRows addObject:[self valueRow:NSLocalizedString(@"Input", @"") value:NSLocalizedString(@"No input device", @"")]];
    else
        [inRows addObject:[self popupRow:NSLocalizedString(@"Input device", @"") items:inNames selected:inSelected pick:^(NSUInteger i) {
            PDSoundSetDefault(YES, [inputs[i][0] unsignedIntValue]);
            [self setNeedsDisplay:YES];
        }]];
    y = [self title:NSLocalizedString(@"Input", @"") at:y];
    return [self card:inRows at:y];
}

// what a press of the power button does, for the whole machine and so an administrator's to change
- (NSDictionary *)powerButtonRow
{
    NSArray *values = @[ @"ask", @"shutdown", @"nothing" ];
    NSArray *names = @[ NSLocalizedString(@"Ask", @""), NSLocalizedString(@"Shut down", @""), NSLocalizedString(@"Do nothing", @"") ];
    NSUInteger selected = [values indexOfObject:PDPowerButton()];

    return [self popupRow:NSLocalizedString(@"When the power button is pressed", @"") items:names selected:selected pick:^(NSUInteger i) {
        if (i == selected)
            return;
        NSString *value = values[i];

        [self setMessage:NSLocalizedString(@"Waiting for an administrator's password...", @"")];
        [self setNeedsDisplay:YES];
        [self retain];
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
            int e = PDSetPowerButton(value);

            dispatch_async(dispatch_get_main_queue(), ^{
                [self setMessage:e == 0 ? nil : [self renderSaveMessage:e]];
                [self setNeedsDisplay:YES];
                [self release];
            });
        });
    }];
}

- (CGFloat)drawPowerAt:(CGFloat)y
{
    NSDictionary *b = PDBattery();

    y = [self card:@[
        [self valueRow:NSLocalizedString(@"Battery", @"") value:b != nil ? [NSString stringWithFormat:@"%@%%%@", b[@"percent"], [b[@"charging"] boolValue] ? NSLocalizedString(@", charging", @"") : @""]
                                              : NSLocalizedString(@"None, on AC power", @"")],
        [self valueRow:NSLocalizedString(@"Sleep after", @"") value:NSLocalizedString(@"Never", @"")],
        [self powerButtonRow],
    ] at:y];
    if (_message != nil)
        y = [self lead:_message at:y];
    // a line each, lead: does not wrap
    y = [self lead:NSLocalizedString(@"Some laptops only react when the power button is held for about a second and let go.", @"") at:y] - 10;
    return [self lead:NSLocalizedString(@"Holding it for several seconds cuts the power.", @"") at:y];
}

- (CGFloat)drawInputAt:(CGFloat)y
{
    NSMutableArray *rows = [NSMutableArray array];

    for (NSArray *d in PDInputDevices())
        [rows addObject:[self valueRow:d[0] value:d[1]]];
    [rows addObject:[self pointerSpeedRow]];
    [rows addObject:[self keyboardLayoutRow]];
    // off to fast and long to short, in steps of 15 ms, NSNull is the usual one
    [rows addObject:[self stopRow:NSLocalizedString(@"Key repeat", @"") key:@"KeyRepeat" stops:@[ @300000, @12, @6, @4, @3, @2, [NSNull null], @1 ]]];
    [rows addObject:[self stopRow:NSLocalizedString(@"Pause before a key repeats", @"") key:@"InitialKeyRepeat"
                            stops:@[ @15, @25, [NSNull null], @45, @60, @80, @120 ]]];
    return [self card:rows at:y];
}

// a slider that is being held, its choice is written when it is let go
static NSString *heldKey;
static double heldValue;

// a slider with a few places of its own, for a number in the global domain
- (NSDictionary *)stopRow:(NSString *)label key:(NSString *)key stops:(NSArray *)stops
{
    double now = [PDGlobalPref(key) doubleValue], last = [stops count] - 1;
    NSUInteger at = [stops indexOfObject:[NSNull null]];

    // a number written elsewhere shows as the nearest place
    for (NSUInteger i = 0; now > 0 && i < [stops count]; i++) {
        if (stops[i] == [NSNull null])
            continue;
        if (stops[at] == [NSNull null] || fabs([stops[i] doubleValue] - now) < fabs([stops[at] doubleValue] - now))
            at = i;
    }
    if ([heldKey isEqualToString:key])
        at = heldValue;
    return [self sliderRow:label value:at / last change:^(CGFloat v, BOOL dragging) {
        heldKey = dragging ? key : nil;
        heldValue = round(v * last);
        if (!dragging)
            PDSetKeyRepeat(key, stops[(NSUInteger)heldValue] == [NSNull null] ? nil : stops[(NSUInteger)heldValue]);
        [self setNeedsDisplay:YES];
    }];
}

// a slider for a number of the accessibility domain, the usual one is not written
- (NSDictionary *)accessibilitySlider:(NSString *)label key:(NSString *)key from:(double)from to:(double)to step:(double)step usual:(double)usual
{
    double now = PDAccessibilityNumber(key) ?: usual;

    if ([heldKey isEqualToString:key])
        now = heldValue;
    return [self sliderRow:label value:MIN(MAX((now - from) / (to - from), 0), 1) change:^(CGFloat v, BOOL dragging) {
        double chosen = round((from + v * (to - from)) / step) * step;

        heldKey = dragging ? key : nil;
        heldValue = chosen;
        if (!dragging)
            PDSetAccessibilityNumber(key, fabs(chosen - usual) < step / 2 ? nil : @(chosen));
        [self setNeedsDisplay:YES];
    }];
}

// the speed while the knob is held, written to the file when it is let go
static double pointerSpeedHeld = 0;

// mice and trackpads that move by steps, a quarter to four times the default, the middle is 1
- (NSDictionary *)pointerSpeedRow
{
    double speed = pointerSpeedHeld > 0 ? pointerSpeedHeld : PDPointerSpeed();

    return [self sliderRow:NSLocalizedString(@"Pointer speed", @"") value:MIN(MAX((log2(speed) + 2) / 4, 0), 1)
                    change:^(CGFloat v, BOOL dragging) {
        double s = pow(2, 4 * v - 2);
        int err;

        // the default is easy to find again
        if (fabs(s - 1) < 0.08)
            s = 1;
        pointerSpeedHeld = s;
        [self setNeedsDisplay:YES];
        if (dragging)
            return;
        err = PDSetPointerSpeed(s);
        if (err == EACCES) {
            // a system-wide setting: the helper writes it once an administrator agreed in the password dialog
            [self retain];
            dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
                PDSetPointerSpeedAsAdmin(s);
                dispatch_async(dispatch_get_main_queue(), ^{
                    pointerSpeedHeld = 0;
                    [self setNeedsDisplay:YES];
                    [self release];
                });
            });
            return;
        }
        pointerSpeedHeld = 0;
    }];
}

// Carbon's keyboard layouts, choosing one selects it for every app and the compositor
- (NSDictionary *)keyboardLayoutRow
{
    NSArray *sources = [(NSArray *)TISCreateInputSourceList(NULL, false) autorelease];
    NSMutableArray *names = [NSMutableArray array];
    NSUInteger selected = 0;

    for (NSUInteger i = 0; i < [sources count]; i++) {
        TISInputSourceRef source = (TISInputSourceRef)sources[i];

        [names addObject:NSLocalizedString((NSString *)TISGetInputSourceProperty(source, kTISPropertyLocalizedName), @"")];
        if (CFBooleanGetValue(TISGetInputSourceProperty(source, kTISPropertyInputSourceIsSelected)))
            selected = i;
    }
    return [self popupRow:NSLocalizedString(@"Keyboard layout", @"") items:names selected:selected pick:^(NSUInteger i) {
        TISSelectInputSource((TISInputSourceRef)sources[i]);
        [self setNeedsDisplay:YES];
    }];
}

- (CGFloat)drawClockAt:(CGFloat)y
{
    // until the switch is used the clock follows the locale, so it shows the locale's hour cycle
    NSString *localeTime = [NSDateFormatter dateFormatFromTemplate:@"jmm" options:0 locale:nil];
    id clock24 = PDPref(PDMenuBarDomain, @"Clock24");
    BOOL h24 = clock24 != nil ? [clock24 boolValue] : [localeTime rangeOfString:@"H"].location != NSNotFound;
    BOOL iso = [PDPref(PDMenuBarDomain, @"ISO8601") boolValue];
    BOOL date = PDPref(PDMenuBarDomain, @"ShowDate") ? [PDPref(PDMenuBarDomain, @"ShowDate") boolValue] : YES;
    NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];

    NSString *currentTZ = PDTimeZone();
    NSMutableArray *zones = [NSMutableArray arrayWithArray:PDTimeZoneChoices()];
    NSUInteger tzIndex = [zones indexOfObject:currentTZ];
    if (tzIndex == NSNotFound) {
        tzIndex = [zones count];
        [zones addObject:currentTZ];
    }
    NSTimeZone *tz = [NSTimeZone timeZoneWithName:currentTZ];
    if (tz != nil)
        [f setTimeZone:tz];

    if (iso)
        [f setDateFormat:@"yyyy-MM-dd'T'HH:mm:ssZZZZZ"];
    else
        [f setLocalizedDateFormatFromTemplate:h24 ? @"EEEEdMMMMyyyyHHmm" : @"EEEEdMMMMyyyyhmma"];
    return [self card:@[
        [self switchRow:NSLocalizedString(@"ISO 8601", @"") sub:NSLocalizedString(@"Dates as 2026-10-10, times as 14:05", @"") code:NO dot:nil on:iso enabled:YES toggle:^(BOOL on) {
            PDSetPref(PDMenuBarDomain, @"ISO8601", @(on));
            [self setNeedsDisplay:YES];
        }],
        [self switchRow:NSLocalizedString(@"24-hour clock", @"") sub:nil code:NO dot:nil on:h24 || iso enabled:!iso toggle:^(BOOL on) {
            PDSetPref(PDMenuBarDomain, @"Clock24", @(on));
            [self setNeedsDisplay:YES];
        }],
        [self switchRow:NSLocalizedString(@"Date in the menu bar", @"") sub:nil code:NO dot:nil on:date enabled:YES toggle:^(BOOL on) {
            PDSetPref(PDMenuBarDomain, @"ShowDate", @(on));
            [self setNeedsDisplay:YES];
        }],
        [self popupRow:NSLocalizedString(@"Time zone", @"") items:zones selected:tzIndex pick:^(NSUInteger i) {
            NSString *value = i < [zones count] ? zones[i] : currentTZ;
            int err = PDSetTimeZone(value);

            if (err == EACCES) {
                [self setMessage:NSLocalizedString(@"Waiting for an administrator's password...", @"")];
                [self setNeedsDisplay:YES];
                [self retain];
                [value retain];
                dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
                    int e = PDSetTimeZoneAsAdmin(value);

                    dispatch_async(dispatch_get_main_queue(), ^{
                        [self setMessage:e == 0 ? nil : [self renderSaveMessage:e]];
                        [self setNeedsDisplay:YES];
                        [value release];
                        [self release];
                    });
                });
                return;
            }
            [self setMessage:err == 0 ? nil : [self renderSaveMessage:err]];
            [self setNeedsDisplay:YES];
        }],
        [self valueRow:NSLocalizedString(@"Now", @"") value:[f stringFromDate:[NSDate date]]],
    ] at:y];
}

- (CGFloat)drawAboutAt:(CGFloat)y
{
    return [self card:@[
        [self valueRow:NSLocalizedString(@"Version", @"") value:[NSString stringWithFormat:@"%@ %@ (%@)", PDProductName(), PDSystemVersion(), PDBuildVersion()]],
        [self valueRow:NSLocalizedString(@"Kernel", @"") value:[NSString stringWithFormat:@"%@, %@", PDKernelVersion(), PDXNUTag()]],
        [self valueRow:NSLocalizedString(@"Processor", @"") value:PDProcessor()],
        [self valueRow:NSLocalizedString(@"Memory", @"") value:PDMemory()],
        [self valueRow:NSLocalizedString(@"Graphics", @"") value:PDGraphics()],
        [self valueRow:@"Source" value:@"github.com/PureDarwin"],
        [self buttonRow:NSLocalizedString(@"System Report…", @"") note:nil action:^{
            [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Utilities/System Information.app"];
        }],
        // the components and their licences, written by the image build into /usr/share/licenses
        [self buttonRow:NSLocalizedString(@"Licences…", @"") note:nil action:^{
            [[NSWorkspace sharedWorkspace] openFile:@"/usr/share/licenses/NOTICE" withApplication:@"Text Editor"];
        }],
    ] at:y];
}

- (NSDictionary *)accessibilityRow:(NSString *)label sub:(NSString *)sub key:(NSString *)key
{
    return [self switchRow:label sub:sub code:NO dot:nil on:PDAccessibilityEnabled(key) enabled:YES toggle:^(BOOL on) {
        PDSetAccessibility(key, on);
        [self setNeedsDisplay:YES];
    }];
}

- (CGFloat)drawAccessibilityAt:(CGFloat)y
{
    BOOL contrast = PDAccessibilityEnabled(@"increaseContrast");

    y = [self title:NSLocalizedString(@"Display", @"") at:y];
    y = [self card:@[
        [self accessibilityRow:NSLocalizedString(@"Increase contrast", @"") sub:NSLocalizedString(@"Controls have outlines and faint text is stronger", @"")
                           key:@"increaseContrast"],
        // contrast already makes everything solid
        [self switchRow:NSLocalizedString(@"Reduce transparency", @"") sub:NSLocalizedString(@"Menus, the menu bar and the Dock are solid", @"") code:NO dot:nil
                     on:contrast || PDAccessibilityEnabled(@"reduceTransparency") enabled:!contrast toggle:^(BOOL on) {
            PDSetAccessibility(@"reduceTransparency", on);
            [self setNeedsDisplay:YES];
        }],
        [self accessibilityRow:NSLocalizedString(@"Reduce motion", @"") sub:NSLocalizedString(@"Things change in place instead of moving", @"") key:@"reduceMotion"],
        [self accessibilityRow:NSLocalizedString(@"Differentiate without colour", @"") sub:NSLocalizedString(@"Apps that support it add shapes to colours", @"")
                           key:@"differentiateWithoutColor"],
    ] at:y];

    y = [self title:NSLocalizedString(@"Zoom", @"") at:y];
    y = [self card:@[
        [self accessibilityRow:NSLocalizedString(@"Zoom with the keyboard", @"")
                           sub:NSLocalizedString(@"Option-Command-8 turns zoom on and off, Option-Command with = and - changes it", @"")
                           key:@"closeViewHotkeysEnabled"],
    ] at:y];

    y = [self title:NSLocalizedString(@"Pointer", @"") at:y];
    y = [self card:@[
        [self accessibilitySlider:NSLocalizedString(@"Pointer size", @"") key:@"mouseDriverCursorSize" from:1 to:4 step:0.1 usual:1],
    ] at:y];

    NSMutableArray *keys = [NSMutableArray array];

    [keys addObject:[self accessibilityRow:NSLocalizedString(@"Sticky keys", @"")
                                       sub:NSLocalizedString(@"Press Shift, Control, Option or Command first and the other key after it, twice keeps it down", @"")
                                       key:@"stickyKey"]];
    [keys addObject:[self accessibilityRow:NSLocalizedString(@"Slow keys", @"") sub:NSLocalizedString(@"A key counts once it is held for a moment", @"")
                                       key:@"slowKey"]];
    if (PDAccessibilityEnabled(@"slowKey"))
        [keys addObject:[self accessibilitySlider:NSLocalizedString(@"Time to hold a key", @"") key:@"slowKeyDelay" from:50 to:1000 step:50 usual:250]];
    [keys addObject:[self switchRow:NSLocalizedString(@"Keyboard navigation", @"")
                                sub:NSLocalizedString(@"Tab moves between controls, Control-F2 goes to the menu bar and Control-F3 to the Dock", @"")
                               code:NO dot:nil on:PDKeyboardNavigation() enabled:YES toggle:^(BOOL on) {
        PDSetKeyboardNavigation(on);
        [self setNeedsDisplay:YES];
    }]];
    y = [self title:NSLocalizedString(@"Keyboard", @"") at:y];
    return [self card:keys at:y];
}

- (CGFloat)drawPaneAt:(CGFloat)y
{
    y += 18;
    if ([_pane isEqualToString:@"appearance"])
        return [self drawAppearanceAt:y];
    if ([_pane isEqualToString:@"wallpaper"])
        return [self drawWallpaperAt:y];
    if ([_pane isEqualToString:@"users"])
        return [self drawUsersAt:y];
    if ([_pane isEqualToString:@"accessibility"])
        return [self drawAccessibilityAt:y];
    if ([_pane isEqualToString:@"boot"])
        return [self drawBootAt:y];
    if ([_pane isEqualToString:@"services"])
        return [self drawServicesAt:y];
    if ([_pane isEqualToString:@"kexts"])
        return [self drawKextsAt:y];
    if ([_pane isEqualToString:@"session"])
        return [self drawSessionAt:y];
    if ([_pane isEqualToString:@"displays"])
        return [self drawDisplaysAt:y];
    if ([_pane isEqualToString:@"network"])
        return [self drawNetworkAt:y];
    if ([_pane isEqualToString:@"sound"])
        return [self drawSoundAt:y];
    if ([_pane isEqualToString:@"power"])
        return [self drawPowerAt:y];
    if ([_pane isEqualToString:@"input"])
        return [self drawInputAt:y];
    if ([_pane isEqualToString:@"clock"])
        return [self drawClockAt:y];
    return [self drawAboutAt:y];
}

- (NSRect)backRect
{
    // right of the lights, or at the edge when a theme gives them a bar of their own
    CGFloat x = ([[self window] styleMask] & NSFullSizeContentViewWindowMask) ? 84 : 10;

    return NSMakeRect(x, (TB_H - 22) / 2, 24, 22);
}

- (NSRect)searchRect
{
    return NSMakeRect(NSWidth([self bounds]) - 10 - 180, (TB_H - 24) / 2, 180, 24);
}

- (NSRect)crumbHomeRect
{
    NSSize s = [NSLocalizedString(@"Settings", @"") sizeWithAttributes:attrs(@"Inter-SemiBold", 13, rgb(0x1b, 0x1b, 0x1b))];

    return NSMakeRect(NSMaxX([self backRect]) + 8, (TB_H - 20) / 2, s.width, 20);
}

- (void)drawToolbar
{
    NSRect b = [self bounds], search = [self searchRect], back = [self backRect];
    NSArray *info = paneInfo(_pane);
    NSDictionary *crumb = attrs(@"Inter-SemiBold", 13, info != nil ? rgb(0x8a, 0x7d, 0x72) : rgb(0x1b, 0x1b, 0x1b));
    NSDictionary *crumbOn = attrs(@"Inter-SemiBold", 13, rgb(0x1b, 0x1b, 0x1b));
    NSDictionary *field = attrs(@"Inter-Regular", 12, [_search length] > 0 ? rgb(0x1b, 0x1b, 0x1b) : rgb(0x8a, 0x8a, 0x8a));
    NSString *placeholder = [_search length] > 0 ? _search : NSLocalizedString(@"Search settings", @"");
    CGFloat x = NSMinX([self crumbHomeRect]);
    NSBezierPath *chev = [NSBezierPath bezierPath];
    NSSize s;
    int row;

    for (row = 0; row < TB_H; row++) {
        CGFloat top = darkNow() ? 0x33 : 0xf7, idle = darkNow() ? 0x2c : 0xf3;

        [[NSColor colorWithCalibratedWhite:([[self window] isKeyWindow] ? top - (darkNow() ? 7.0 : 10.0) * row / (TB_H - 1) : idle) / 255.0 alpha:1] setFill];
        NSRectFill(NSMakeRect(0, row, NSWidth(b), 1));
    }
    [rgb(0xdc, 0xd6, 0xd0) setFill];
    NSRectFill(NSMakeRect(0, TB_H, NSWidth(b), 1));

    [chev moveToPoint:NSMakePoint(NSMidX(back) + 2.5, NSMidY(back) - 5.5)];
    [chev lineToPoint:NSMakePoint(NSMidX(back) - 3, NSMidY(back))];
    [chev lineToPoint:NSMakePoint(NSMidX(back) + 2.5, NSMidY(back) + 5.5)];
    [chev setLineWidth:1.7];
    [([_history count] > 0 ? rgb(0x55, 0x55, 0x55) : rgb(0xc4, 0xc4, 0xc4)) setStroke];
    [chev stroke];

    s = [NSLocalizedString(@"Settings", @"") sizeWithAttributes:crumb];
    [NSLocalizedString(@"Settings", @"") drawAtPoint:NSMakePoint(x, floor((TB_H - s.height) / 2)) withAttributes:crumb];
    if (info != nil) {
        x += s.width + 6;
        [@"›" drawAtPoint:NSMakePoint(x, floor((TB_H - s.height) / 2)) withAttributes:attrs(@"Inter-SemiBold", 13, rgb(0xb9, 0xae, 0xa4))];
        x += 12;
        [info[1] drawAtPoint:NSMakePoint(x, floor((TB_H - s.height) / 2)) withAttributes:crumbOn];
    }

    [[NSColor colorWithCalibratedWhite:0 alpha:_searchActive ? 0.0 : 0.1] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(search, -1, -1) xRadius:7 yRadius:7] fill];
    if (_searchActive) {
        [[accent() colorWithAlphaComponent:0.6] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(search, -2.5, -2.5) xRadius:8 yRadius:8] fill];
    }
    [[NSColor colorWithCalibratedWhite:1 alpha:darkNow() ? 0.08 : 0.9] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:search xRadius:6 yRadius:6] fill];
    [image(@"search") drawInRect:NSMakeRect(NSMinX(search) + 8, NSMidY(search) - 6, 12, 12) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:0.55 respectFlipped:YES hints:nil];
    s = [placeholder sizeWithAttributes:field];
    [fitted(placeholder, field, NSWidth(search) - 34) drawAtPoint:NSMakePoint(NSMinX(search) + 26, NSMidY(search) - s.height / 2) withAttributes:field];
    if (_searchActive) {
        CGFloat cx = NSMinX(search) + 26 + ([_search length] > 0 ? MIN(s.width, NSWidth(search) - 34) : 0) + 1;

        [rgb(0x1b, 0x1b, 0x1b) setFill];
        NSRectFill(NSMakeRect(cx, NSMidY(search) - 7, 1, 14));
    }
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    CGFloat y;
    // PD_SETTINGS_TRACE=1 logs how long each full draw takes
    static int trace = -1;
    NSDate *started = [NSDate date];

    if (trace < 0)
        trace = getenv("PD_SETTINGS_TRACE") != NULL;

    _dirty = dirty;
    // a banner-only redraw keeps the tiles' click targets, it does not draw them again
    if (!([_pane isEqualToString:@"home"] && [_search length] == 0 && NSMaxY(dirty) <= TB_H + 1 - _scroll + BANNER_H))
        [_hits removeAllObjects];
    [[NSBezierPath bezierPathWithRoundedRect:b xRadius:8 yRadius:8] addClip];
    [rgb(0xf4, 0xf1, 0xee) setFill];
    NSRectFill(b);

    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:NSMakeRect(0, TB_H + 1, NSWidth(b), NSHeight(b) - TB_H - 1)];
    y = TB_H + 1 - _scroll;
    y = [_pane isEqualToString:@"home"] ? [self drawHomeAt:y] : [self drawPaneAt:y];
    _contentHeight = y + _scroll - TB_H + 10;
    if (_contentHeight > NSHeight(b) - TB_H) {
        CGFloat view = NSHeight(b) - TB_H - 1, h = MAX(24, view * view / _contentHeight);
        CGFloat top = TB_H + 1 + (view - h) * _scroll / (_contentHeight - view);

        CGFloat content = _contentHeight;

        [[NSColor colorWithCalibratedWhite:0 alpha:0.28] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSWidth(b) - 8, top + 2, 5, h - 4) xRadius:2.5 yRadius:2.5] fill];
        // the knob follows the pointer from where it was grabbed, a press on the track jumps it there
        [self hit:NSMakeRect(NSWidth(b) - 14, TB_H + 1, 14, view) block:^(NSPoint p, BOOL dragging) {
            static CGFloat grab;

            if ([[NSApp currentEvent] type] == NSLeftMouseDown)
                grab = (p.y >= top && p.y < top + h) ? p.y - top : h / 2;
            _scroll = MIN(MAX((p.y - grab - TB_H - 1) / (view - h) * (content - view), 0), content - view);
            [self setNeedsDisplay:YES];
        }];
    }
    if (_focus >= 0 && _focus < [self focusCount] && [NSApp isFullKeyboardAccessEnabled] && [[self window] isKeyWindow]) {
        NSRect r = NSInsetRect(((SettingsHit *)_hits[_focus])->rect, 1.5, 1.5);
        NSBezierPath *ring = [NSBezierPath bezierPathWithRoundedRect:r xRadius:7 yRadius:7];

        [[NSColor keyboardFocusIndicatorColor] setStroke];
        [ring setLineWidth:3];
        [ring stroke];
    }
    [NSGraphicsContext restoreGraphicsState];
    [self drawToolbar];
    if (trace)
        NSLog(@"Settings: draw %@ %.1f ms (banner %.1f cards %.1f glyphs %.1f text %.1f)", _pane, -[started timeIntervalSinceNow] * 1000,
              tBanner, tCard, tGlyph, tText);
    tBanner = tCard = tGlyph = tText = 0;
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (p.y < TB_H) {
        if (NSPointInRect(p, [self backRect]))
            [self goBack:nil];
        else if (NSPointInRect(p, [self searchRect]))
            [self find:nil];
        else if (paneInfo(_pane) != nil && NSPointInRect(p, [self crumbHomeRect]))
            [self goHome:nil];
        else
            [[self window] performWindowDragWithEvent:event];
        return;
    }
    if (_searchActive && [_search length] == 0) {
        _searchActive = NO;
        [self setNeedsDisplay:YES];
    }
    for (SettingsHit *h in [_hits reverseObjectEnumerator]) {
        if (NSPointInRect(p, h->rect)) {
            [_drag release];
            _drag = [h->block retain];
            h->block(p, YES);
            return;
        }
    }
}

// a held control follows the pointer, the release commits it
- (void)mouseDragged:(NSEvent *)event
{
    if (_drag != nil)
        ((HitBlock)_drag)([self convertPoint:[event locationInWindow] fromView:nil], YES);
}

- (void)mouseUp:(NSEvent *)event
{
    HitBlock drag = [[_drag retain] autorelease];

    [_drag release];
    _drag = nil;
    if (drag != nil)
        drag([self convertPoint:[event locationInWindow] fromView:nil], NO);
}

- (void)scrollWheel:(NSEvent *)event
{
    CGFloat max = MAX(0, _contentHeight - (NSHeight([self bounds]) - TB_H - 1));

    _scroll = MIN(MAX(_scroll - [event deltaY] * LINE_SCROLL, 0), max);
    [self setNeedsDisplay:YES];
}

// the scroll bar is the last one when there is one, the keys scroll without it
- (NSInteger)focusCount
{
    NSInteger count = [_hits count];

    return count > 0 && NSMinX(((SettingsHit *)[_hits lastObject])->rect) == NSWidth([self bounds]) - 14 ? count - 1 : count;
}

// Tab, Space and the arrow keys on what is drawn here, NO for any other key
- (BOOL)navigate:(NSEvent *)event
{
    NSString *chars = [event charactersIgnoringModifiers];
    unichar c = [chars length] > 0 ? [chars characterAtIndex:0] : 0;
    NSInteger count = [self focusCount];
    SettingsHit *h = _focus >= 0 && _focus < count ? [[_hits[_focus] retain] autorelease] : nil;

    if (![NSApp isFullKeyboardAccessEnabled] || ([event modifierFlags] & (NSCommandKeyMask | NSAlternateKeyMask | NSControlKeyMask)))
        return NO;
    if ((c == '\t' || c == NSBackTabCharacter) && count > 0) {
        BOOL back = c == NSBackTabCharacter || ([event modifierFlags] & NSShiftKeyMask);
        CGFloat top = TB_H + 8, bottom = NSHeight([self bounds]) - 8;
        NSRect r;

        _focus = h == nil ? (back ? count - 1 : 0) : (_focus + (back ? count - 1 : 1)) % count;
        r = ((SettingsHit *)_hits[_focus])->rect;
        if (NSMinY(r) < top)
            _scroll = MAX(0, _scroll - (top - NSMinY(r)));
        else if (NSMaxY(r) > bottom)
            _scroll += NSMaxY(r) - bottom;
        [self setNeedsDisplay:YES];
        return YES;
    }
    if (h != nil && c == ' ' && NSIsEmptyRect(h->track)) {
        NSPoint p = NSMakePoint(NSMidX(h->rect), NSMidY(h->rect));

        // a press and a release, as the pointer would
        h->block(p, YES);
        h->block(p, NO);
        return YES;
    }
    if (h != nil && !NSIsEmptyRect(h->track) && (c == NSLeftArrowFunctionKey || c == NSRightArrowFunctionKey)) {
        // the smallest step that moves a slider with a few places
        CGFloat v = MIN(MAX(h->value + (c == NSRightArrowFunctionKey ? 0.09 : -0.09), 0), 1);

        h->block(NSMakePoint(NSMinX(h->track) + v * NSWidth(h->track), NSMidY(h->track)), NO);
        return YES;
    }
    if (c == 27 && [_history count] > 0) {
        [self goBack:nil];
        return YES;
    }
    return NO;
}

- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event characters];
    unichar c = [chars length] > 0 ? [chars characterAtIndex:0] : 0;

    // Tab leaves the search field and keeps what it found
    if ((!_searchActive || c == '\t' || c == NSBackTabCharacter) && [self navigate:event]) {
        _searchActive = NO;
        return;
    }
    if (!_searchActive || ([event modifierFlags] & NSCommandKeyMask)) {
        [super keyDown:event];
        return;
    }
    if (c == 27) {
        [_search setString:@""];
        _searchActive = NO;
    } else if (c == 127 || c == 8) {
        if ([_search length] > 0)
            [_search deleteCharactersInRange:NSMakeRange([_search length] - 1, 1)];
    } else if (c >= 32 && c < 0xf700) {
        [_search appendString:chars];
    } else {
        return;
    }
    // typing searches from the home tiles, as in the demo
    if (![_pane isEqualToString:@"home"]) {
        [_pane release];
        _pane = @"home";
        _scroll = 0;
    }
    [self setNeedsDisplay:YES];
}

@end
