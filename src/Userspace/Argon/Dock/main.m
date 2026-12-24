/*
 * main.m - Dock: the desktop picture and the dock bar.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>
#import "PDMenuServer.h"
#import <AppKit/NSInterfaceTheme.h>
#import "PDBackdrop.h"
#import "PDDesktopPicture.h"
#import "PDKeyCatcher.h"
#include <sys/sysctl.h>
#include <libproc.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <unistd.h>
#if __has_include(<notify.h>)
#include <notify.h>
#else
// libSystem exports notify(3) but this sdk does not ship its header
#define NOTIFY_STATUS_OK 0
uint32_t notify_post(const char *name);
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_set_state(int token, uint64_t state64);
uint32_t notify_cancel(int token);
uint32_t notify_check(int token, int *check);
uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
#endif

@interface NSWindow (PDBlur)
- (void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius;
@end

// the picture laid over the screen as DesktopPictureMode says, on the DesktopColor
@interface DesktopView : NSView {
    NSImage *_picture;
    PDDesktopMode _mode;
    NSColor *_color;
}
- (void)setPicture:(NSImage *)picture mode:(PDDesktopMode)mode color:(NSColor *)color;
@end

@implementation DesktopView

- (void)setPicture:(NSImage *)picture mode:(PDDesktopMode)mode color:(NSColor *)color
{
    [_picture release];
    _picture = [picture retain];
    [_color release];
    _color = [color retain];
    _mode = mode;
    [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirty
{
    PDDesktopDraw(_picture, _mode, _color, [self bounds], dirty, [self isFlipped]);
}

@end

// sizes from the demo's dock: 48px tiles, 6px gaps, 8px side padding, 16px corners
// the tile size and magnify switch come from Settings and can change while running
static CGFloat TILE = 48;
static BOOL magnify = YES;
// a theme may space the icons wider, a tiled dock sets its tiles apart this way
#define GAP (PDThemeMetric(@"dockItemGap") ?: 6)
#define PAD_X 8
#define PAD_TOP 6
#define PAD_BOTTOM 7
#define BAR_R 16
#define SEP_W 5
// room around the bar for its shadow, the magnified tile and the blur inset
#define MARGIN 16
#define SCREEN_GAP 6

// pddecor's list of running programs that are not AppKit's, X11 ones among them
#define ForeignAppsChanged @"org.puredarwin.foreignApps.changed"
#define ForeignAppsRequest @"org.puredarwin.foreignApps.request"
#define ForeignAppsActivate @"org.puredarwin.foreignApps.activate"
#define ForeignAppsQuit @"org.puredarwin.foreignApps.quit"

@interface DockItem : NSObject {
@public
    // pddecor's name for the program, set on its tile, or on an app's tile while it is such a program
    NSString *foreignKey;
    NSString *label;
    // what the running process calls itself, nil when it uses its executable's name
    NSString *givenName;
    NSString *path;
    NSString *executable;
    NSImage *icon;
    BOOL separator;
    BOOL trash;
    BOOL running;
    pid_t pid;
    NSRect frame;
}
@end

@implementation DockItem
@end

@class DockBarView;

@protocol DockBarDelegate
- (void)dockBar:(DockBarView *)bar clickedItem:(DockItem *)item;
- (void)dockBar:(DockBarView *)bar hoverItem:(DockItem *)item;
- (NSMenu *)dockBar:(DockBarView *)bar menuForItem:(DockItem *)item;
@end

@interface DockBarView : NSView {
    NSArray *_items;
    DockItem *_hover;
    id<DockBarDelegate> _delegate;
    PDKeyCatcher *_catcher;
}
- (instancetype)initWithItems:(NSArray *)items delegate:(id<DockBarDelegate>)delegate;
- (NSRect)barRect;
- (void)setHover:(DockItem *)item;
// Control-F3: the arrow keys go along the tiles, or the keyboard goes back to the app
- (void)toggleKeys;
@end

@implementation DockBarView

+ (NSSize)sizeForItems:(NSArray *)items
{
    CGFloat w = 2 * PAD_X + 2 + GAP * ((CGFloat)[items count] - 1);

    for (DockItem *item in items)
        w += item->separator ? SEP_W : TILE;
    return NSMakeSize(w + 2 * MARGIN, PAD_TOP + TILE + PAD_BOTTOM + 2 + 2 * MARGIN);
}

- (instancetype)initWithItems:(NSArray *)items delegate:(id<DockBarDelegate>)delegate
{
    NSSize size = [DockBarView sizeForItems:items];
    CGFloat x;

    if ((self = [super initWithFrame:NSMakeRect(0, 0, size.width, size.height)]) == nil)
        return nil;
    _items = [items retain];
    _delegate = delegate;
    x = MARGIN + 1 + PAD_X;
    for (DockItem *item in _items) {
        CGFloat w = item->separator ? SEP_W : TILE;

        item->frame = NSMakeRect(x, MARGIN + 1 + PAD_BOTTOM, w, TILE);
        x += w + GAP;
    }
    return self;
}

- (void)dealloc
{
    [_items release];
    [_catcher end];
    [_catcher release];
    [super dealloc];
}

- (NSRect)barRect
{
    return NSInsetRect([self bounds], MARGIN, MARGIN);
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

- (void)drawRect:(NSRect)dirty
{
    NSRect bar = [self barRect];
    int i;

    // the window is clear outside the bar, NSRectFill copies so this resets every pixel
    [[NSColor clearColor] setFill];
    NSRectFill([self bounds]);

    // a soft shadow below the bar, the demo's 0 8px 30px at 18%, none for a theme's flat dock
    for (i = 0; i < (PDThemeMetric(@"dockFlat") > 0 ? 0 : 8); i++) {
        NSRect r = NSOffsetRect(NSInsetRect(bar, -i - 1, -i - 1), 0, -4);

        [[NSColor colorWithCalibratedWhite:0 alpha:0.018] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:BAR_R + i yRadius:BAR_R + i] fill];
    }

    // the demo's dark dock, rgba(40,40,42,.35) inside a 15% white edge
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];

    // a theme may give the bar its own art
    if (!PDThemeDrawPart(@"dockBackground", nil, bar, [self isFlipped], dark)) {
        BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency];
        BOOL contrast = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast];

        if (solid)
            [[NSColor colorWithCalibratedWhite:contrast ? (dark ? 0.75 : 0.25) : (dark ? 0.3 : 0.75) alpha:1] setFill];
        else
            [[NSColor colorWithCalibratedWhite:1 alpha:dark ? 0.15 : 0.4] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:bar xRadius:BAR_R yRadius:BAR_R] fill];
        if (solid)
            [(dark ? [NSColor colorWithCalibratedRed:40 / 255.0 green:40 / 255.0 blue:42 / 255.0 alpha:1]
                   : [NSColor colorWithCalibratedWhite:0.93 alpha:1]) setFill];
        else
            [(dark ? [NSColor colorWithCalibratedRed:40 / 255.0 green:40 / 255.0 blue:42 / 255.0 alpha:0.35]
                   : [NSColor colorWithCalibratedWhite:1 alpha:0.28]) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(bar, 1, 1) xRadius:BAR_R - 1 yRadius:BAR_R - 1] fill];
    }

    BOOL grows = magnify && !(PDThemeMetric(@"dockFlat") > 0) && ![[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];

    for (DockItem *item in _items) {
        NSRect r = item->frame;

        if (item->separator) {
            // a flat dock of tiles is parted by the gap alone
            if (PDThemeMetric(@"dockFlat") > 0)
                continue;
            [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:[[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast] ? 0.6 : 0.15] setFill];
            // 70% of the bar, centred, about the height of the icons
            [[NSBezierPath bezierPathWithRect:NSMakeRect(NSMidX(r) - 0.5, NSMinY(bar) + NSHeight(bar) * 0.15, 1,
                NSHeight(bar) * 0.7)] fill];
            continue;
        }
        // a theme may put each icon on a tile of its own, as wide as the icon and its gap and as tall as the bar
        PDThemeDrawPart(@"dockTile", nil, NSMakeRect(NSMinX(r) - GAP / 2, NSMinY(bar), NSWidth(r) + GAP, NSHeight(bar)),
                        [self isFlipped], dark);
        // the hovered tile lifts 6px and grows 12% like the demo's magnify
        if (item == _hover && grows) {
            r = NSInsetRect(r, -TILE * 0.06, -TILE * 0.06);
            r.origin.y += 6;
        }
        [item->icon drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1];
        if (item->running && PDThemeDrawPart(@"dockIndicator", nil, NSMakeRect(NSMidX(item->frame) - 4, NSMinY(item->frame) - 7, 8, 8), [self isFlipped], dark))
            continue;
        if (item->running) {
            [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:dark ? 0.75 : 0.65] setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMidX(item->frame) - 2, NSMinY(item->frame) - 5, 4, 4)] fill];
        }
    }
}

- (DockItem *)itemAtPoint:(NSPoint)p
{
    for (DockItem *item in _items) {
        if (!item->separator && p.x >= NSMinX(item->frame) - GAP / 2 && p.x < NSMaxX(item->frame) + GAP / 2 &&
            NSPointInRect(p, [self barRect]))
            return item;
    }
    return nil;
}

- (void)setHover:(DockItem *)item
{
    if (item == _hover)
        return;
    _hover = item;
    [self setNeedsDisplay:YES];
    [_delegate dockBar:self hoverItem:item];
}

- (void)mouseMoved:(NSEvent *)event
{
    [self setHover:[self itemAtPoint:[self convertPoint:[event locationInWindow] fromView:nil]]];
}

- (void)mouseExited:(NSEvent *)event
{
    [self setHover:nil];
}

// the tile's menu opens above it, a control-click opens it too as on macOS
- (void)popUpMenuForItem:(DockItem *)item
{
    NSMenu *menu = [_delegate dockBar:self menuForItem:item];

    if (menu == nil)
        return;
    NSView *measure = [[[NSClassFromString(@"NSMenuView") alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)] autorelease];
    CGFloat height = 0;

    // the location is the menu's top-left, so the menu's own height lifts it clear of the bar
    if ([measure respondsToSelector:@selector(setMenu:)]) {
        [(id)measure setMenu:menu];
        [measure sizeToFit];
        // the view carries a 16 point shadow margin on each side
        height = MAX(0, NSHeight([measure frame]) - 32);
    }
    [self setHover:nil];
    // timers run while the menu is open and may replace the bar, this one has to last until the event is done
    [[self retain] autorelease];
    [[[self window] retain] autorelease];
    [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(NSMinX(item->frame), NSMaxY([self barRect]) + 4 + height) inView:self];
}

- (void)mouseDown:(NSEvent *)event
{
    DockItem *item = [self itemAtPoint:[self convertPoint:[event locationInWindow] fromView:nil]];

    if (item == nil)
        return;
    if ([event modifierFlags] & NSControlKeyMask)
        [self popUpMenuForItem:item];
    else
        [_delegate dockBar:self clickedItem:item];
}

- (void)toggleKeys
{
    if ([_catcher isUp]) {
        [self endKeys];
        return;
    }
    if (_catcher == nil)
        _catcher = [[PDKeyCatcher alloc] initWithTarget:(id<PDKeyCatching>)self];
    [_catcher begin];
    [self setHover:[_items firstObject]];
}

- (void)endKeys
{
    [_catcher end];
    [self setHover:nil];
}

- (void)keysLost
{
    [self endKeys];
}

- (void)catchKey:(NSEvent *)event
{
    NSString *chars = [event charactersIgnoringModifiers];
    unichar c = [chars length] > 0 ? [chars characterAtIndex:0] : 0;
    // the pointer may have left the bar since
    DockItem *item = _hover ?: [_items firstObject];
    NSInteger i = [_items indexOfObjectIdenticalTo:item], count = [_items count];

    switch (c) {
    case NSLeftArrowFunctionKey:
    case NSRightArrowFunctionKey:
        do
            i = (i + (c == NSRightArrowFunctionKey ? 1 : count - 1)) % count;
        while (((DockItem *)[_items objectAtIndex:i])->separator);
        [self setHover:[_items objectAtIndex:i]];
        break;
    case NSUpArrowFunctionKey:
    case NSDownArrowFunctionKey:
        [self popUpMenuForItem:item];
        [self endKeys];
        break;
    case '\r':
    case 3:
    case ' ':
        [self endKeys];
        [_delegate dockBar:self clickedItem:item];
        break;
    case 27:
        [self endKeys];
        break;
    }
}

- (void)rightMouseDown:(NSEvent *)event
{
    DockItem *item = [self itemAtPoint:[self convertPoint:[event locationInWindow] fromView:nil]];

    if (item != nil)
        [self popUpMenuForItem:item];
}

@end

// the label above a hovered tile, its own small window so the bar stays compact
@interface DockTipView : NSView {
    NSString *_text;
}
- (void)setText:(NSString *)text;
+ (NSDictionary *)attributes;
@end

@implementation DockTipView

// built once: looking a font up by name can read the font files, which a hover must never wait on
+ (NSDictionary *)attributes
{
    static NSDictionary *attributes;

    if (attributes == nil) {
        NSFont *font = [NSFont fontWithName:@"Inter-Regular" size:12];

        if (font == nil)
            font = [NSFont systemFontOfSize:12];
        attributes = [@{ NSFontAttributeName: font, NSForegroundColorAttributeName: [NSColor colorWithName:nil dynamicProvider:^NSColor *(NSAppearance *a) {
            return [NSColor colorWithCalibratedWhite:[a _isDark] ? 0.93 : 0.1 alpha:1];
        }] } retain];
    }
    return attributes;
}

- (void)setText:(NSString *)text
{
    [_text release];
    _text = [text copy];
    [self setNeedsDisplay:YES];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = NSInsetRect([self bounds], 4, 4);
    NSSize size = [_text sizeWithAttributes:[DockTipView attributes]];

    [[NSColor clearColor] setFill];
    NSRectFill([self bounds]);
    if (!PDThemeDrawPart(@"dockLabel", nil, b, [self isFlipped], [[NSAppearance currentDrawingAppearance] _isDark])) {
        [[NSColor colorWithCalibratedWhite:0 alpha:0.06] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSOffsetRect(NSInsetRect(b, -1, -1), 0, -1) xRadius:6 yRadius:6] fill];
        [[NSColor colorWithCalibratedWhite:[[NSAppearance currentDrawingAppearance] _isDark] ? 0.17 : 0.94
            alpha:[[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency] ? 1 : 0.92] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:b xRadius:5 yRadius:5] fill];
    }
    [_text drawAtPoint:NSMakePoint(floor(NSMidX(b) - size.width / 2), floor(NSMidY(b) - size.height / 2))
        withAttributes:[DockTipView attributes]];
}

@end

@interface DockController : NSObject <DockBarDelegate> {
    NSWindow *_desktop;
    DesktopView *_view;
    NSWindow *_dock;
    DockBarView *_bar;
    NSWindow *_tip;
    DockTipView *_tipView;
    NSArray *_items;
    NSString *_picture;
    NSArray *_extra;
    NSArray *_foreign;
    int _prefsToken;
}
- (void)reopenProcess:(pid_t)pid;
@end

@implementation DockController

// the values as last synchronized, checkPrefs re-reads the file when another process says it changed
- (id)pref:(NSString *)key
{
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, CFSTR("org.puredarwin.Dock")) autorelease];
}

// DesktopPicture is a name in Desktop Pictures, a full path or None, Sunset when unset
- (NSImage *)chosenPicture
{
    NSString *path = PDDesktopPicturePath([self pref:@"DesktopPicture"]);
    NSImage *image;

    if (path == nil)
        return nil;
    image = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];
    if (image == nil)
        NSLog(@"Dock: no desktop picture at %@", path);
    return image;
}

// the picture, its layout and colour as the preferences say, on the screen and in small for the password dialog
- (void)showDesktop
{
    PDDesktopMode mode = PDDesktopModeNamed([self pref:@"DesktopPictureMode"]);
    NSColor *color = PDDesktopColorNamed([self pref:@"DesktopColor"]);
    NSImage *picture = [self chosenPicture];
    NSRect screen = [[NSScreen mainScreen] frame], small = NSMakeRect(0, 0, PD_BACKDROP_WIDTH, PD_BACKDROP_HEIGHT);
    NSMutableData *data = [NSMutableData dataWithLength:PD_BACKDROP_BYTES];
    uint8_t *out = [data mutableBytes];

    [_view setPicture:picture mode:mode color:color];
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:PD_BACKDROP_WIDTH
        pixelsHigh:PD_BACKDROP_HEIGHT bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
        colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:PD_BACKDROP_WIDTH * 4 bitsPerPixel:32] autorelease];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [[NSGraphicsContext currentContext] setImageInterpolation:NSImageInterpolationHigh];
    // a centred or tiled picture keeps its size against the screen
    if ((mode == PDDesktopCenter || mode == PDDesktopTile) && NSWidth(screen) >= 100) {
        NSAffineTransform *t = [NSAffineTransform transform];
        [t scaleXBy:NSWidth(small) / NSWidth(screen) yBy:NSHeight(small) / NSHeight(screen)];
        [t concat];
        small.size = screen.size;
    }
    PDDesktopDraw(picture, mode, color, small, small, NO);
    [[NSGraphicsContext currentContext] flushGraphics];
    [NSGraphicsContext restoreGraphicsState];
    for (int y = 0; y < PD_BACKDROP_HEIGHT; y++) {
        const uint8_t *in = [rep bitmapData] + y * [rep bytesPerRow];
        for (int x = 0; x < PD_BACKDROP_WIDTH; x++, in += 4, out += 3)
            memcpy(out, in, 3);
    }
    NSString *file = [NSHomeDirectory() stringByAppendingPathComponent:@PD_BACKDROP_FILE];
    [[NSFileManager defaultManager] createDirectoryAtPath:[file stringByDeletingLastPathComponent]
                              withIntermediateDirectories:YES attributes:nil error:NULL];
    [data writeToFile:file atomically:YES];
}

// covers the screen, retried until the compositor has reported its size
- (void)placeDesktop:(NSTimer *)timer
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if (NSWidth(screen) < 100) {
        [NSTimer scheduledTimerWithTimeInterval:0.25 target:self selector:@selector(placeDesktop:) userInfo:nil repeats:NO];
        return;
    }
    // a tip left from before a resolution change would float at its old place
    [_tip orderOut:nil];
    [_desktop setFrame:screen display:YES];
    [_desktop orderFront:nil];
    [self placeDock];
}

// label, icon and bundle of each tile, nil marks the separator before the trash
- (NSArray *)makeItems
{
    NSArray *spec = @[
        @[ NSLocalizedString(@"Files", @""), @"files", @"/System/Library/CoreServices/Finder.app" ],
        // the browser, its icon is the app's own
        @[ @"Ladybird", @"", @"/Applications/Ladybird.app" ],
        @[ NSLocalizedString(@"Calculator", @""), @"calculator", @"/Applications/Calculator.app" ],
        @[ NSLocalizedString(@"Maps", @""), @"maps", @"/Applications/Maps.app" ],
        @[ NSLocalizedString(@"Settings", @""), @"settings", @"/Applications/Settings.app" ],
        @[ NSLocalizedString(@"Terminal", @""), @"terminal", @"/Applications/Utilities/Terminal.app" ],
        @[ NSLocalizedString(@"Text Editor", @""), @"texteditor", @"/Applications/Text Editor.app" ],
        @[ NSLocalizedString(@"Activity", @""), @"activity", @"/Applications/Utilities/Activity.app" ],
        @[ NSLocalizedString(@"Logs", @""), @"logs", @"/Applications/Utilities/Logs.app" ],
        @[ NSLocalizedString(@"Image Viewer", @""), @"imageviewer", @"/Applications/Image Viewer.app" ],
        @[ NSLocalizedString(@"Screenshot", @""), @"screenshot", @"/Applications/Utilities/Screenshot.app" ],
        @[ NSLocalizedString(@"Disks", @""), @"disks", @"/Applications/Utilities/Disks.app" ],
        [NSNull null],
        @[ NSLocalizedString(@"Trash", @""), @"trash", @"" ],
    ];
    NSMutableArray *items = [NSMutableArray array];

    for (id entry in spec) {
        DockItem *item = [[[DockItem alloc] init] autorelease];

        if (entry == [NSNull null]) {
            // apps kept with Keep in Dock, then the running ones that have no tile
            for (NSString *app in [self keptApps])
                if ([[NSFileManager defaultManager] fileExistsAtPath:app] && ![_extra containsObject:app])
                    [items addObject:[self itemForApp:app]];
            for (NSString *app in _extra)
                [items addObject:[self itemForApp:app]];
            // the ones from an .app have a tile already
            for (NSDictionary *app in _foreign)
                if ([[app objectForKey:@"bundle"] length] == 0)
                    [items addObject:[self itemForForeignApp:app]];
            item->separator = YES;
        } else {
            NSString *png = [entry[1] length] > 0 ? [[NSBundle mainBundle] pathForResource:entry[1] ofType:@"png"] : nil;

            // an image without the app gets no tile for it
            if ([entry[2] length] > 0 && ![[NSFileManager defaultManager] fileExistsAtPath:entry[2]])
                continue;
            // a tile taken out with Remove from Dock comes back only while its app runs
            if ([[self removedApps] containsObject:entry[2]])
                continue;

            item->label = [entry[0] retain];
            item->path = [entry[2] retain];
            // a tile without an icon of the Dock's own shows the app's
            item->icon = png != nil ? [[NSImage alloc] initWithContentsOfFile:png] : [[self itemForApp:entry[2]]->icon retain];
            item->trash = [entry[2] length] == 0;
            if ([item->path length] > 0)
                item->executable = [[[[NSBundle bundleWithPath:item->path] executablePath] lastPathComponent] retain];
        }
        [items addObject:item];
    }
    return items;
}

// a tile for an app that is not in the fixed list, shown while it runs
- (DockItem *)itemForApp:(NSString *)app
{
    DockItem *item = [[[DockItem alloc] init] autorelease];
    NSBundle *bundle = [NSBundle bundleWithPath:app];
    NSDictionary *info = [bundle infoDictionary];
    NSString *name = [info objectForKey:@"CFBundleDisplayName"];
    NSString *png = [app stringByAppendingPathComponent:@"Contents/Resources/AppIcon.png"];
    NSString *iconFile = [info objectForKey:@"CFBundleIconFile"];

    if (![name isKindOfClass:[NSString class]])
        name = [info objectForKey:@"CFBundleName"];
    if (![name isKindOfClass:[NSString class]])
        name = [[app lastPathComponent] stringByDeletingPathExtension];
    item->label = [name retain];
    item->path = [app retain];
    item->executable = [[[bundle executablePath] lastPathComponent] retain];
    if (![[NSFileManager defaultManager] fileExistsAtPath:png] && [iconFile isKindOfClass:[NSString class]]) {
        png = [[app stringByAppendingPathComponent:@"Contents/Resources"] stringByAppendingPathComponent:iconFile];
        if ([[png pathExtension] length] == 0)
            png = [png stringByAppendingPathExtension:@"icns"];
    }
    item->icon = [[NSImage alloc] initWithContentsOfFile:png];
    if (item->icon == nil)
        item->icon = [[[NSWorkspace sharedWorkspace] iconForFile:app] retain];
    return item;
}

// there only while the program has a window
- (DockItem *)itemForForeignApp:(NSDictionary *)app
{
    DockItem *item = [[[DockItem alloc] init] autorelease];

    item->label = [[app objectForKey:@"name"] retain];
    item->foreignKey = [[app objectForKey:@"key"] retain];
    item->running = YES;
    if ([[app objectForKey:@"icon"] length] > 0)
        item->icon = [[NSImage alloc] initWithContentsOfFile:[app objectForKey:@"icon"]];
    // the icon of an application that has none
    if (item->icon == nil)
        item->icon = [[[NSWorkspace sharedWorkspace] iconForFileType:@"app"] retain];
    return item;
}

- (void)foreignAppsChanged:(NSNotification *)note
{
    NSMutableArray *apps = [NSMutableArray array];
    id list = [[note userInfo] objectForKey:@"apps"];

    if (![list isKindOfClass:[NSArray class]])
        return;
    for (NSDictionary *app in list) {
        BOOL good = [app isKindOfClass:[NSDictionary class]];

        for (NSString *key in @[ @"key", @"name", @"icon", @"bundle" ])
            good = good && [[app objectForKey:key] isKindOfClass:[NSString class]];
        if (good && [[app objectForKey:@"pid"] isKindOfClass:[NSNumber class]])
            [apps addObject:app];
    }
    if ([apps isEqualToArray:_foreign ?: @[]])
        return;
    [_foreign release];
    _foreign = [apps retain];
    [_tip orderOut:nil];
    [self makeBar];
    [self updateRunning:nil];
    [self placeDock];
}

- (void)tellForeign:(DockItem *)item to:(NSString *)what
{
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:what object:nil
                                                                 userInfo:@{ @"key": item->foreignKey } deliverImmediately:YES];
}

// an app started before an update runs from the old system in the store, it is still the one its tile stands for
- (NSString *)currentPathOfApp:(NSString *)app
{
    NSRange tree = [app rangeOfString:@"-puredarwin-system-tree-"];
    NSString *path;

    if (![app hasPrefix:@"/nix/store/"] || tree.location == NSNotFound)
        return app;
    NSRange rest = [app rangeOfString:@"/" options:0 range:NSMakeRange(NSMaxRange(tree), [app length] - NSMaxRange(tree))];
    if (rest.location == NSNotFound)
        return app;
    path = [app substringFromIndex:rest.location];
    // one the new system no longer has keeps a tile of its own while it runs
    return [[NSFileManager defaultManager] fileExistsAtPath:path] ? path : app;
}

// the .app bundles running now that have no fixed tile, agents and background apps left out
- (NSArray *)runningExtraApps
{
    NSMutableArray *apps = [NSMutableArray array];
    pid_t pids[2048];
    int n = proc_listpids(PROC_ALL_PIDS, 0, pids, sizeof(pids)) / (int)sizeof(pid_t);

    for (int i = 0; i < n; i++) {
        char path[PROC_PIDPATHINFO_MAXSIZE];
        NSString *exe, *app;
        NSRange r;
        BOOL fixed = NO;

        if (pids[i] <= 0 || proc_pidpath(pids[i], path, sizeof(path)) <= 0)
            continue;
        exe = [NSString stringWithUTF8String:path];
        r = [exe rangeOfString:@".app/Contents/MacOS/"];
        if (r.location == NSNotFound)
            continue;
        app = [self currentPathOfApp:[exe substringToIndex:r.location + 4]];
        for (DockItem *item in _items)
            fixed |= item->path != nil && [item->path isEqualToString:app] && ![_extra containsObject:app];
        if (fixed || [apps containsObject:app] || [app hasPrefix:@"/System/Library/CoreServices/"])
            continue;
        // read once per bundle, this runs every second on the thread that draws the bar
        static NSMutableDictionary *hidden;
        NSNumber *hide;

        if (hidden == nil)
            hidden = [[NSMutableDictionary alloc] init];
        if ((hide = [hidden objectForKey:app]) == nil) {
            NSDictionary *info = [[NSBundle bundleWithPath:app] infoDictionary];
            hide = @([[info objectForKey:@"LSUIElement"] boolValue] || [[info objectForKey:@"LSBackgroundOnly"] boolValue]);
            [hidden setObject:hide forKey:app];
        }
        if ([hide boolValue])
            continue;
        [apps addObject:app];
    }
    [apps sortUsingSelector:@selector(compare:)];
    return apps;
}

// centred 6px above the bottom edge, the margin hangs below the screen
- (void)placeDock
{
    NSRect screen = [[NSScreen mainScreen] frame];
    NSRect frame = [_dock frame];

    frame.origin.x = floor(NSMidX(screen) - NSWidth(frame) / 2);
    frame.origin.y = NSMinY(screen) + SCREEN_GAP - MARGIN;
    [_dock setFrame:frame display:YES];
    [_dock orderFront:nil];
}

// the bar window is rebuilt whole when its tile size changes
- (void)makeBar
{
    NSSize size;

    if (_dock != nil) {
        [_dock orderOut:nil];
        [_dock release];
        [_bar release];
    }
    [_items release];
    _items = [[self makeItems] retain];
    _bar = [[DockBarView alloc] initWithItems:_items delegate:self];
    size = [_bar frame].size;
    _dock = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, size.width, size.height)
                                        styleMask:NSBorderlessWindowMask
                                          backing:NSBackingStoreBuffered
                                            defer:NO];
    [_dock setLevel:NSDockWindowLevel];
    [_dock setOpaque:NO];
    [_dock setBackgroundColor:[NSColor clearColor]];
    [_dock setAcceptsMouseMovedEvents:YES];
    [_dock setContentView:_bar];
    // between a flat dock's tiles the desktop shows as it is
    if (!(PDThemeMetric(@"dockFlat") > 0))
        [_dock _setBackgroundBlurInset:MARGIN radius:BAR_R];
    [_bar addTrackingRect:[_bar bounds] owner:_bar userData:NULL assumeInside:NO];
}

- (void)checkPrefs
{
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
    id mode = [self pref:@"DesktopPictureMode"], color = [self pref:@"DesktopColor"];
    // the picture, how it is laid out and the colour behind it, any change redraws the desktop
    NSString *picture = [NSString stringWithFormat:@"%@|%@|%@", [self pref:@"DesktopPicture"] ?: PDDesktopDefaultPicture, mode, color];
    id size = [self pref:@"TileSize"], mag = [self pref:@"Magnify"];
    CGFloat tile = size != nil ? MIN(MAX([size doubleValue], 32), 72) : 48;

    magnify = mag != nil ? [mag boolValue] : YES;
    if (![picture isEqualToString:_picture]) {
        [_picture release];
        _picture = [picture copy];
        [self showDesktop];
    }
    if (tile != TILE) {
        TILE = tile;
        [_tip orderOut:nil];
        [self makeBar];
        [self updateRunning:nil];
        [self placeDock];
    }
}

- (void)makeDock
{
    TILE = [self pref:@"TileSize"] != nil ? MIN(MAX([[self pref:@"TileSize"] doubleValue], 32), 72) : 48;
    [self makeBar];

    _tipView = [[DockTipView alloc] initWithFrame:NSMakeRect(0, 0, 100, 30)];
    _tip = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 100, 30)
                                       styleMask:NSBorderlessWindowMask
                                         backing:NSBackingStoreBuffered
                                           defer:NO];
    [_tip setLevel:NSPopUpMenuWindowLevel];
    [_tip setOpaque:NO];
    [_tip setBackgroundColor:[NSColor clearColor]];
    [_tip setIgnoresMouseEvents:YES];
    [_tip setContentView:_tipView];

    [self updateRunning:nil];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(updateRunning:) userInfo:nil repeats:YES];

    int token;

    // the compositor posts it for Control-F3 once keyboard navigation is on
    notify_register_dispatch("org.puredarwin.Dock.keyboard", &token, dispatch_get_main_queue(), ^(int t) { [_bar toggleKeys]; });

    // Settings and Image Viewer post this after writing the Dock's prefs, the timer checks it without touching the file
    notify_register_check("org.puredarwin.Dock.prefs", &_prefsToken);
}

// a name set with CPSSetProcessName differs from the executable's, which the kernel starts with
- (void)updateGivenName:(DockItem *)item
{
    char name[2 * MAXCOMLEN + 1] = "";
    const char *file = [item->executable UTF8String];
    NSString *given = nil;

    if (item->pid > 0 && file != NULL && proc_name(item->pid, name, sizeof(name)) > 0 && name[0] != 0 && strncmp(name, file, 2 * MAXCOMLEN - 1) != 0)
        given = [NSString stringWithUTF8String:name];
    if (given == item->givenName || [given isEqualToString:item->givenName])
        return;
    [item->givenName release];
    item->givenName = [given retain];
}

// a tile shows its dot while a process with the bundle's executable name is alive
- (void)updateRunning:(NSTimer *)timer
{
    int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
    struct kinfo_proc *procs = NULL;

    size_t len = 0;
    NSMutableDictionary *names = [NSMutableDictionary dictionary];
    BOOL changed = NO;
    int prefsChanged = 0;

    if (timer != nil && _prefsToken != 0 && notify_check(_prefsToken, &prefsChanged) == NOTIFY_STATUS_OK && prefsChanged)
        [self checkPrefs];
    if (sysctl(mib, 3, NULL, &len, NULL, 0) == 0 && (procs = malloc(len + 16 * sizeof(*procs))) != NULL) {
        len += 16 * sizeof(*procs);
        if (sysctl(mib, 3, procs, &len, NULL, 0) == 0) {
            for (size_t i = 0; i < len / sizeof(*procs); i++) {
                // an exited app that nobody has reaped yet is not running
                if (procs[i].kp_proc.p_stat == SZOMB)
                    continue;
                [names setObject:[NSNumber numberWithInt:procs[i].kp_proc.p_pid] forKey:[NSString stringWithUTF8String:procs[i].kp_proc.p_comm]];
            }
        }
        free(procs);
    }
    for (DockItem *item in _items) {
        // p_comm keeps only the first MAXCOMLEN characters
        if (item->foreignKey != nil && item->path == nil)
            continue;
        [item->foreignKey release];
        item->foreignKey = nil;
        for (NSDictionary *app in _foreign) {
            if (item->path != nil && [[self currentPathOfApp:[app objectForKey:@"bundle"]] isEqualToString:item->path]) {
                item->foreignKey = [[app objectForKey:@"key"] retain];
                break;
            }
        }
        NSString *comm = [item->executable length] > MAXCOMLEN ? [item->executable substringToIndex:MAXCOMLEN] : item->executable;
        NSNumber *pid = comm != nil ? [names objectForKey:comm] : nil;
        BOOL running = pid != nil;

        item->pid = [pid intValue];
        [self updateGivenName:item];
        if (running != item->running) {
            item->running = running;
            changed = YES;
        }
    }
    if (changed)
        [_bar setNeedsDisplay:YES];

    NSArray *extra = [self runningExtraApps];
    if (![extra isEqualToArray:_extra ? _extra : @[]]) {
        [_extra release];
        _extra = [extra retain];
        [_tip orderOut:nil];
        [self makeBar];
        [self placeDock];
        [self updateRunning:nil];
    }
}

- (void)dockBar:(DockBarView *)bar clickedItem:(DockItem *)item
{
    if (item->trash) {
        [self openTrash:nil];
        return;
    }
    if (item->foreignKey != nil) {
        [self tellForeign:item to:ForeignAppsActivate];
        return;
    }
    if ([item->path length] == 0 || item->executable == nil) {
        NSLog(@"Dock: %@ is not installed", item->label);
        return;
    }
    // a running app is asked to reopen, like macOS's reopen event, it activates and opens a window if it has none
    if (item->running) {
        if (item->pid > 0)
            [self reopenProcess:item->pid];
        return;
    }
    if (![[NSWorkspace sharedWorkspace] launchApplication:item->path]) {
        NSLog(@"Dock: could not launch %@ at %@", item->label, item->path);
        return;
    }
    item->running = YES;
    [_bar setNeedsDisplay:YES];
}

// paths kept with Keep in Dock and fixed tiles taken out with Remove from Dock
- (NSArray *)keptApps
{
    id kept = [self pref:@"KeptApps"];

    return [kept isKindOfClass:[NSArray class]] ? kept : @[];
}

- (NSArray *)removedApps
{
    id removed = [self pref:@"RemovedApps"];

    return [removed isKindOfClass:[NSArray class]] ? removed : @[];
}

- (void)setPref:(NSString *)key list:(NSArray *)list
{
    CFPreferencesSetAppValue((CFStringRef)key, (CFArrayRef)list, CFSTR("org.puredarwin.Dock"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
    // the menu that asked is still on the old bar's stack, the new bar comes after it returns
    [self performSelector:@selector(rebuildBar) withObject:nil afterDelay:0];
}

- (void)rebuildBar
{
    // a running app that just got or lost its own tile is counted again, or it would show twice
    [_extra release];
    _extra = nil;
    [_tip orderOut:nil];
    [self makeBar];
    [self updateRunning:nil];
    [self placeDock];
}

- (BOOL)isFixedApp:(NSString *)path
{
    for (NSString *fixed in @[ @"/System/Library/CoreServices/Finder.app", @"/Applications/Ladybird.app", @"/Applications/Calculator.app",
                               @"/Applications/Maps.app", @"/Applications/Settings.app", @"/Applications/Utilities/Terminal.app",
                               @"/Applications/Text Editor.app", @"/Applications/Utilities/Activity.app", @"/Applications/Utilities/Logs.app",
                               @"/Applications/Image Viewer.app", @"/Applications/Utilities/Screenshot.app", @"/Applications/Utilities/Disks.app" ])
        if ([fixed isEqualToString:path])
            return YES;
    return NO;
}

// what the trash holds, Finder's Put Back list does not count
- (NSArray *)trashItems
{
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];
    NSMutableArray *items = [NSMutableArray array];

    for (NSString *name in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:trash error:NULL])
        if (![name isEqualToString:@".PutBack.plist"])
            [items addObject:name];
    return items;
}

static NSMenuItem *menuItem(NSMenu *menu, NSString *title, SEL action, id target, DockItem *item)
{
    NSMenuItem *entry = [menu addItemWithTitle:title action:action keyEquivalent:@""];

    [entry setTarget:target];
    [entry setRepresentedObject:item];
    return entry;
}

- (NSMenu *)dockBar:(DockBarView *)bar menuForItem:(DockItem *)item
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    BOOL installed = [item->path length] > 0 && item->executable != nil;

    [menu setAutoenablesItems:NO];
    if (item->trash) {
        menuItem(menu, NSLocalizedString(@"Open", @""), @selector(openTrash:), self, item);
        [menu addItem:[NSMenuItem separatorItem]];
        [menuItem(menu, NSLocalizedString(@"Empty Trash", @""), @selector(emptyTrash:), self, item) setEnabled:[[self trashItems] count] > 0];
        return menu;
    }
    if (!installed && item->foreignKey != nil) {
        menuItem(menu, NSLocalizedString(@"Quit", @""), @selector(quitItem:), self, item);
        return menu;
    }
    if (!installed)
        return nil;
    if (!item->running)
        menuItem(menu, NSLocalizedString(@"Open", @""), @selector(openItem:), self, item);
    menuItem(menu, NSLocalizedString(@"Show in Finder", @""), @selector(showItemInFinder:), self, item);
    // Finder always has its tile, as on macOS
    if (![item->path isEqualToString:@"/System/Library/CoreServices/Finder.app"]) {
        BOOL inDock = [self isFixedApp:item->path] ? ![[self removedApps] containsObject:item->path] : [[self keptApps] containsObject:item->path];

        [menu addItem:[NSMenuItem separatorItem]];
        if (inDock)
            menuItem(menu, NSLocalizedString(@"Remove from Dock", @""), @selector(removeFromDock:), self, item);
        else
            menuItem(menu, NSLocalizedString(@"Keep in Dock", @""), @selector(keepInDock:), self, item);
    }
    if (item->running && item->pid > 0) {
        [menu addItem:[NSMenuItem separatorItem]];
        menuItem(menu, NSLocalizedString(@"Quit", @""), @selector(quitItem:), self, item);
    }
    return menu;
}

- (void)openItem:(NSMenuItem *)sender
{
    [self dockBar:_bar clickedItem:[sender representedObject]];
}

- (BOOL)finderRunning
{
    for (DockItem *item in _items)
        if ([item->path isEqualToString:@"/System/Library/CoreServices/Finder.app"])
            return item->running;
    return NO;
}

// a running Finder opens the window itself, LaunchServices would only bring it forward
- (void)openInFinder:(NSString *)folder selecting:(NSString *)path
{
    NSDictionary *info = path != nil ? @{ @"path": folder, @"select": path } : @{ @"path": folder };

    if ([self finderRunning])
        [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.Finder.open" object:nil
                                                                     userInfo:info deliverImmediately:YES];
    else
        [[NSWorkspace sharedWorkspace] openFile:folder withApplication:@"/System/Library/CoreServices/Finder.app"];
}

- (void)openTrash:(id)sender
{
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];

    [[NSFileManager defaultManager] createDirectoryAtPath:trash withIntermediateDirectories:YES
                                               attributes:@{ NSFilePosixPermissions: @0700 } error:NULL];
    [self openInFinder:trash selecting:nil];
}

- (void)showItemInFinder:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];

    [self openInFinder:[item->path stringByDeletingLastPathComponent] selecting:item->path];
}

- (void)keepInDock:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];

    if ([self isFixedApp:item->path]) {
        NSMutableArray *removed = [[[self removedApps] mutableCopy] autorelease];

        [removed removeObject:item->path];
        [self setPref:@"RemovedApps" list:removed];
    } else if (![[self keptApps] containsObject:item->path]) {
        [self setPref:@"KeptApps" list:[[self keptApps] arrayByAddingObject:item->path]];
    }
}

- (void)removeFromDock:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];

    if ([self isFixedApp:item->path]) {
        if (![[self removedApps] containsObject:item->path])
            [self setPref:@"RemovedApps" list:[[self removedApps] arrayByAddingObject:item->path]];
    } else {
        NSMutableArray *kept = [[[self keptApps] mutableCopy] autorelease];

        [kept removeObject:item->path];
        [self setPref:@"KeptApps" list:kept];
    }
}

// AppKit apps quit as if their Quit item was picked, so they can still ask to save
- (void)quitItem:(NSMenuItem *)sender
{
    DockItem *item = [sender representedObject];
    int token;

    if (item->foreignKey != nil) {
        [self tellForeign:item to:ForeignAppsQuit];
        return;
    }
    if (item->pid <= 0 || notify_register_check("org.puredarwin.appkit.quit", &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, (uint64_t)item->pid);
    notify_post("org.puredarwin.appkit.quit");
    notify_cancel(token);
}

// the same question as Finder's Empty Trash, on the same folder
- (void)emptyTrash:(id)sender
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];
    NSArray *items = [self trashItems];
    NSAlert *alert;

    if ([items count] == 0)
        return;
    alert = [[[NSAlert alloc] init] autorelease];
    [alert setAlertStyle:NSWarningAlertStyle];
    [alert setMessageText:NSLocalizedString(@"Are you sure you want to permanently erase the items in the Trash?", @"")];
    // the Dock has no icon of its own, the trash stands in as on macOS
    for (DockItem *tile in _items)
        if (tile->trash && tile->icon != nil)
            [alert setIcon:tile->icon];
    [alert setInformativeText:NSLocalizedString(@"You can't undo this action.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Empty Trash", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    [NSApp activateIgnoringOtherApps:YES];
    if ([alert runModal] != NSAlertFirstButtonReturn)
        return;
    for (NSString *name in items) {
        NSError *error = nil;

        if (![fm removeItemAtPath:[trash stringByAppendingPathComponent:name] error:&error]) {
            NSAlert *failed = [[[NSAlert alloc] init] autorelease];

            [failed setMessageText:[NSString stringWithFormat:NSLocalizedString(@"\"%@\" couldn't be deleted.", @""), name]];
            [failed setInformativeText:[error localizedDescription] ?: @""];
            [failed runModal];
            break;
        }
    }
    [fm removeItemAtPath:[trash stringByAppendingPathComponent:@".PutBack.plist"] error:NULL];
    // Finder windows showing the trash read it again
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.Finder.reload" object:nil
                                                                 userInfo:@{ @"path": trash } deliverImmediately:YES];
}

- (void)reopenProcess:(pid_t)pid
{
    int token;

    if (notify_register_check("org.puredarwin.appkit.reopen", &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, (uint64_t)pid);
    notify_post("org.puredarwin.appkit.reopen");
    notify_cancel(token);
}

- (void)dockBar:(DockBarView *)bar hoverItem:(DockItem *)item
{
    NSSize size;
    NSRect frame;
    NSPoint tile;

    if (item == nil) {
        [_tip orderOut:nil];
        return;
    }
    NSString *label = item->givenName != nil ? item->givenName : item->label;

    size = [label sizeWithAttributes:[DockTipView attributes]];
    tile = [_dock convertBaseToScreen:NSMakePoint(NSMidX(item->frame), NSMinY(item->frame))];
    // the demo's tip sits 62px above the tile's bottom, 9px side and 3px vertical padding
    frame.size = NSMakeSize(ceil(size.width) + 18 + 8, ceil(size.height) + 6 + 8);
    frame.origin = NSMakePoint(floor(tile.x - frame.size.width / 2), tile.y + 62 - 4);
    [_tipView setText:label];
    [_tip setFrame:frame display:YES];
    [_tipView setFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
    [_tip orderFront:nil];
    [_tip display];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSRect frame = NSMakeRect(0, 0, 1024, 768);

    // a display mode change moves the screen edges
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(placeDesktop:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];

    _desktop = [[NSWindow alloc] initWithContentRect:frame
                                           styleMask:NSBorderlessWindowMask
                                             backing:NSBackingStoreBuffered
                                               defer:NO];
    [_desktop setLevel:NSDesktopWindowLevel];
    _view = [[DesktopView alloc] initWithFrame:frame];
    [_view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [self showDesktop];
    [_desktop setContentView:_view];
    [self makeDock];
    [self placeDesktop:nil];

    NSDistributedNotificationCenter *center = [NSDistributedNotificationCenter defaultCenter];
    [center addObserver:self selector:@selector(foreignAppsChanged:) name:ForeignAppsChanged object:nil];
    [center postNotificationName:ForeignAppsRequest object:nil userInfo:nil deliverImmediately:YES];
}

@end

// a crash prints where it happened, the kernel alone only reports the signal
static void crashed(int sig, siginfo_t *info, void *context)
{
    void *frames[48];
    int count = backtrace(frames, 48);

    ucontext_t *uc = context;
    // glibc keeps the registers in an array, Darwin in the thread state
#if defined(__linux__)
    void *pc = (void *)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__x86_64__)
    void *pc = (void *)uc->uc_mcontext->__ss.__rip;
#else
    // arm64 names them pc and fp
    void *pc = (void *)uc->uc_mcontext->__ss.__pc;
#endif
    Dl_info at;

    fprintf(stderr, "Dock: signal %d at %p\n", sig, info->si_addr);
    // the faulting instruction first, the backtrace below may not survive a corrupted stack
    if (dladdr(pc, &at) && at.dli_sname != NULL)
        fprintf(stderr, "  pc %s + %ld (%s)\n", at.dli_sname, (long)((char *)pc - (char *)at.dli_saddr), at.dli_fname);
    else
        fprintf(stderr, "  pc %p\n", pc);
    // callers from the saved frame pointers
#if defined(__linux__)
    void **fp = (void **)uc->uc_mcontext.gregs[REG_RBP];
#elif defined(__x86_64__)
    void **fp = (void **)uc->uc_mcontext->__ss.__rbp;
#else
    void **fp = (void **)uc->uc_mcontext->__ss.__fp;
#endif

    for (int i = 0; i < 16 && fp != NULL && ((uintptr_t)fp & 7) == 0; i++) {
        void *ret = fp[1];

        if (dladdr(ret, &at) && at.dli_sname != NULL)
            fprintf(stderr, "  fp%-2d %s + %ld\n", i, at.dli_sname, (long)((char *)ret - (char *)at.dli_saddr));
        else
            fprintf(stderr, "  fp%-2d %p\n", i, ret);
        if ((void **)fp[0] <= fp)
            break;
        fp = (void **)fp[0];
    }
    fflush(stderr);
    for (int i = 0; i < count; i++) {
        Dl_info where;

        if (dladdr(frames[i], &where) && where.dli_sname != NULL)
            fprintf(stderr, "  %2d %s + %ld (%s)\n", i, where.dli_sname, (long)((char *)frames[i] - (char *)where.dli_saddr),
                    where.dli_fname ? where.dli_fname : "?");
        else
            fprintf(stderr, "  %2d %p\n", i, frames[i]);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

int main(int argc, const char *argv[])
{
    struct sigaction action = { 0 };
    // its own stack, so a stack overflow can still be reported
    stack_t altstack = { .ss_sp = malloc(1 << 16), .ss_size = 1 << 16 };

    sigaltstack(&altstack, NULL);
    action.sa_sigaction = crashed;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, NULL);
    sigaction(SIGBUS, &action, NULL);
    sigaction(SIGABRT, &action, NULL);
    // CF's HALT and __builtin_trap raise SIGILL, they were the crashes that went unreported
    sigaction(SIGILL, &action, NULL);
    sigaction(SIGTRAP, &action, NULL);
    sigaction(SIGFPE, &action, NULL);
    // the apps the Dock launches are its children, ignoring SIGCHLD lets the kernel reap them as they quit
    signal(SIGCHLD, SIG_IGN);

    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    DockController *controller;

    [NSApplication sharedApplication];
    controller = [[DockController alloc] init];
    [NSApp setDelegate:controller];
    [NSApp run];
    [pool release];
    return 0;
}
