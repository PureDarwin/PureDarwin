// BrightnessMenu.m - the brightness slider under the menu bar's sun, and what the brightness keys show
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// The keys work in the kernel, which counts their presses. The bar only shows the new level

#import "BrightnessMenu.h"
#import "MenuBarView.h"
#import "PDWiFiUI.h"
#include "pdpanel.h"

#define MenuW 292
#define Inset 5
#define HeadH 32
#define SliderH 40
#define ItemH 28
#define SepH 11
#define Steps 16
// what the keys show, near the bottom of the screen
#define HudW 300
#define HudH 64
#define HudSeconds 1.4

NSString *const BrightnessChangedNotification = @"BrightnessChangedNotification";

static NSColor *c(int r, int g, int b, CGFloat a)
{
    return [NSColor colorWithCalibratedRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:a];
}

static BOOL dark(void)
{
    CFPropertyListRef style = CFPreferencesCopyAppValue(CFSTR("AppleInterfaceStyle"), kCFPreferencesAnyApplication);

    if (style == NULL)
        return NO;
    CFRelease(style);
    return YES;
}

static BOOL contrast(void)
{
    return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldIncreaseContrast];
}

// more contrast means black on white or white on black, nothing between
static NSColor *ink(void)
{
    if (contrast())
        return dark() ? [NSColor whiteColor] : [NSColor blackColor];
    return dark() ? c(0xee, 0xee, 0xee, 1) : c(0x1b, 0x1b, 0x1b, 1);
}

static NSColor *paper(void)
{
    BOOL solid = [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceTransparency];

    if (contrast())
        return dark() ? [NSColor blackColor] : [NSColor whiteColor];
    return dark() ? c(44, 44, 46, solid ? 1 : 0.96) : c(250, 247, 245, solid ? 1 : 0.97);
}

static NSColor *edge(void)
{
    return contrast() ? ink() : dark() ? c(255, 255, 255, 0.12) : c(0, 0, 0, 0.12);
}

// the part of a track that is not filled
static NSColor *rest(void)
{
    return contrast() ? paper() : dark() ? c(255, 255, 255, 0.22) : c(0, 0, 0, 0.16);
}

static NSDictionary *t(NSString *face, CGFloat size, NSColor *colour)
{
    NSFont *f = [NSFont fontWithName:face size:size] ?: [NSFont systemFontOfSize:size];
    return @{ NSFontAttributeName: f, NSForegroundColorAttributeName: colour };
}

static void drawPanel(NSRect b, CGFloat radius)
{
    CGFloat w = contrast() ? 2 : 1;
    NSBezierPath *frame = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(b, w / 2, w / 2) xRadius:radius yRadius:radius];

    [[NSColor clearColor] set];
    NSRectFillUsingOperation(b, NSCompositeCopy);
    [paper() setFill];
    [frame fill];
    [edge() setStroke];
    [frame setLineWidth:w];
    [frame stroke];
}

void BrightnessDrawSun(NSRect r, CGFloat level, NSColor *colour)
{
    CGFloat cx = NSMidX(r), cy = NSMidY(r), u = NSWidth(r) / 16;
    CGFloat to = (5.6 + 2 * MIN(MAX(level, 0), 1)) * u;
    NSBezierPath *rays = [NSBezierPath bezierPath];

    [colour set];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(cx - 3 * u, cy - 3 * u, 6 * u, 6 * u)] fill];
    [rays setLineWidth:1.4 * u];
    [rays setLineCapStyle:NSRoundLineCapStyle];
    for (int i = 0; i < 8; i++) {
        double a = i * M_PI / 4;

        [rays moveToPoint:NSMakePoint(cx + cos(a) * 4.7 * u, cy + sin(a) * 4.7 * u)];
        [rays lineToPoint:NSMakePoint(cx + cos(a) * to, cy + sin(a) * to)];
    }
    [rays stroke];
}

@class BrightnessView;

@interface BrightnessMenu () {
@public
    struct pdpanel _device;
    BOOL _there;
    uint32_t _seed;
    CGFloat _x;
    NSPanel *_panel, *_hud;
    BrightnessView *_view;
    NSTimer *_hide;
}
- (void)changed;
- (void)setPercent:(int)percent;
- (void)openSettings;
@end

enum { FocusSlider, FocusSettings };

@interface BrightnessView : NSView {
@public
    int _focus, _hover;
    BOOL _dragging;
}
@end

@implementation BrightnessView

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

- (NSString *)accessibilityLabel
{
    return NSLocalizedString(@"Brightness", @"");
}

- (id)accessibilityValue
{
    return [NSString stringWithFormat:@"%d%%", [BrightnessMenu shared]->_device.percent];
}

- (NSRect)sliderRow
{
    return NSMakeRect(Inset, Inset + HeadH, NSWidth([self bounds]) - 2 * Inset, SliderH);
}

- (NSRect)track
{
    NSRect r = [self sliderRow];

    return NSMakeRect(NSMinX(r) + 38, NSMidY(r) - 3, NSWidth(r) - 38 - 16, 6);
}

- (NSRect)settingsRow
{
    return NSMakeRect(Inset, NSMaxY([self sliderRow]) + SepH, NSWidth([self bounds]) - 2 * Inset, ItemH);
}

- (void)ring:(NSRect)r
{
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 1.5, 1.5) xRadius:6 yRadius:6];

    [contrast() ? ink() : PDSystemAccent() setStroke];
    [p setLineWidth:3];
    [p stroke];
}

- (void)drawRect:(NSRect)dirty
{
    int percent = [BrightnessMenu shared]->_device.percent;
    NSRect slider = [self sliderRow], track = [self track], fill = track, item = [self settingsRow];
    CGFloat knob = NSMinX(track) + percent / 100.0 * NSWidth(track);
    NSDictionary *title = t(@"Inter-SemiBold", 13, ink());
    NSString *value = [NSString stringWithFormat:@"%d%%", percent];

    drawPanel([self bounds], 8);
    [NSLocalizedString(@"Brightness", @"") drawAtPoint:NSMakePoint(Inset + 7, Inset + 8) withAttributes:title];
    [value drawAtPoint:NSMakePoint(NSMaxX(slider) - 7 - [value sizeWithAttributes:title].width, Inset + 8) withAttributes:title];

    BrightnessDrawSun(NSMakeRect(NSMinX(slider) + 8, NSMidY(slider) - 9, 18, 18), percent / 100.0, ink());
    [rest() setFill];
    [[NSBezierPath bezierPathWithRoundedRect:track xRadius:3 yRadius:3] fill];
    fill.size.width = knob - NSMinX(track);
    [contrast() ? ink() : PDSystemAccent() setFill];
    [[NSBezierPath bezierPathWithRoundedRect:fill xRadius:3 yRadius:3] fill];
    if (contrast()) {
        NSBezierPath *line = [NSBezierPath bezierPathWithRoundedRect:track xRadius:3 yRadius:3];

        [ink() setStroke];
        [line setLineWidth:1.5];
        [line stroke];
    }
    NSBezierPath *round = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(knob - 8, NSMidY(track) - 8, 16, 16)];
    [contrast() ? paper() : [NSColor whiteColor] setFill];
    [round fill];
    [contrast() ? ink() : c(0, 0, 0, 0.3) setStroke];
    [round setLineWidth:contrast() ? 2.5 : 1];
    [round stroke];

    [contrast() ? ink() : dark() ? c(255, 255, 255, 0.14) : c(0, 0, 0, 0.12) setFill];
    [[NSBezierPath bezierPathWithRect:NSMakeRect(Inset + 3, NSMaxY(slider) + SepH / 2, NSWidth(slider) - 6, 1)] fill];

    BOOL hot = _hover == FocusSettings;
    if (hot) {
        [contrast() ? ink() : PDSystemAccent() setFill];
        [[NSBezierPath bezierPathWithRoundedRect:item xRadius:5 yRadius:5] fill];
    }
    [NSLocalizedString(@"Displays Settings\u2026", @"") drawAtPoint:NSMakePoint(NSMinX(item) + 7, NSMidY(item) - 8)
        withAttributes:t(@"Inter-Regular", 13, hot ? (contrast() ? paper() : [NSColor whiteColor]) : ink())];
    if (_focus == FocusSlider)
        [self ring:slider];
    else if (!hot || contrast())
        [self ring:item];
}

- (void)follow:(NSEvent *)e
{
    NSRect track = [self track];
    CGFloat v = ([self convertPoint:[e locationInWindow] fromView:nil].x - NSMinX(track)) / NSWidth(track);

    [[BrightnessMenu shared] setPercent:(int)lround(MIN(MAX(v, 0), 1) * 100)];
}

- (void)mouseMoved:(NSEvent *)e
{
    int h = NSPointInRect([self convertPoint:[e locationInWindow] fromView:nil], [self settingsRow]) ? FocusSettings : -1;

    if (h != _hover) {
        _hover = h;
        [self setNeedsDisplay:YES];
    }
}

- (void)mouseDown:(NSEvent *)e
{
    NSPoint p = [self convertPoint:[e locationInWindow] fromView:nil];

    if (NSPointInRect(p, [self sliderRow])) {
        _focus = FocusSlider;
        _dragging = YES;
        [self follow:e];
    } else if (NSPointInRect(p, [self settingsRow])) {
        [[BrightnessMenu shared] openSettings];
    }
}

- (void)mouseDragged:(NSEvent *)e
{
    if (_dragging)
        [self follow:e];
}

- (void)mouseUp:(NSEvent *)e
{
    _dragging = NO;
}

- (void)keyDown:(NSEvent *)e
{
    NSString *chars = [e charactersIgnoringModifiers];
    unichar k = [chars length] ? [chars characterAtIndex:0] : 0;
    BrightnessMenu *menu = [BrightnessMenu shared];
    int step = (int)lround(menu->_device.percent * Steps / 100.0);

    switch (k) {
    case 27:
        [menu close];
        return;
    case '\t':
    case NSBackTabCharacter:
    case NSUpArrowFunctionKey:
    case NSDownArrowFunctionKey:
        _focus = _focus == FocusSlider ? FocusSettings : FocusSlider;
        [self setNeedsDisplay:YES];
        return;
    case '\r':
    case 3:
    case ' ':
        if (_focus == FocusSettings)
            [menu openSettings];
        return;
    }
    if (_focus != FocusSlider)
        return;
    if (k == NSLeftArrowFunctionKey || k == NSRightArrowFunctionKey)
        [menu setPercent:(int)lround((step + (k == NSRightArrowFunctionKey ? 1 : -1)) * 100.0 / Steps)];
    else if (k == NSHomeFunctionKey)
        [menu setPercent:0];
    else if (k == NSEndFunctionKey)
        [menu setPercent:100];
}

@end

// a sun and one bar for every step the keys take
@interface BrightnessHud : NSView
@end

@implementation BrightnessHud

- (NSString *)accessibilityLabel
{
    return [NSString stringWithFormat:@"%@ %d%%", NSLocalizedString(@"Brightness", @""), [BrightnessMenu shared]->_device.percent];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect b = [self bounds];
    int percent = [BrightnessMenu shared]->_device.percent, on = (int)lround(percent * Steps / 100.0);
    CGFloat x = 62, w = (NSWidth(b) - x - 20 - (Steps - 1) * 3) / Steps;

    drawPanel(b, 14);
    BrightnessDrawSun(NSMakeRect(18, NSMidY(b) - 14, 28, 28), percent / 100.0, ink());
    for (int i = 0; i < Steps; i++) {
        NSRect r = NSMakeRect(x + i * (w + 3), NSMidY(b) - 7, w, 14);

        [i < on ? ink() : rest() setFill];
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:2 yRadius:2] fill];
        if (contrast()) {
            [ink() setStroke];
            NSBezierPath *line = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0.75, 0.75) xRadius:2 yRadius:2];
            [line setLineWidth:1.5];
            [line stroke];
        }
    }
}

@end

@implementation BrightnessMenu

static void panelChanged(void *unused)
{
    [[BrightnessMenu shared] changed];
}

+ (BrightnessMenu *)shared
{
    static BrightnessMenu *shared;

    if (shared == nil) {
        shared = [[BrightnessMenu alloc] init];
        pdpanel_watch(panelChanged, NULL);
    }
    return shared;
}

- (void)changed
{
    BOOL was = _there;

    // again from the start, a graphics driver may have brought a better panel than the firmware's
    pdpanel_close(&_device);
    _there = pdpanel_open(&_device) == 0 && _device.level_service != IO_OBJECT_NULL;
    if (_there && was && _device.key_seed != _seed && ![self isOpen])
        [self showHud];
    _seed = _device.key_seed;
    if (!_there)
        [self close];
    [_view setNeedsDisplay:YES];
    [[NSNotificationCenter defaultCenter] postNotificationName:BrightnessChangedNotification object:nil];
}

- (BOOL)present
{
    return _there;
}

- (BOOL)isOpen
{
    return _panel != nil && [_panel isVisible];
}

- (void)setPercent:(int)percent
{
    pdpanel_set_percent(&_device, percent);
    [_view setNeedsDisplay:YES];
}

- (void)openSettings
{
    [self close];
    CFPreferencesSetAppValue(CFSTR("OpenPane"), CFSTR("displays"), CFSTR("org.puredarwin.Settings"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
    [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Settings.app"];
}

- (NSPanel *)panelOfSize:(NSSize)size view:(NSView *)view
{
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, size.width, size.height) styleMask:NSBorderlessWindowMask
                                                  backing:NSBackingStoreBuffered defer:NO];

    [panel setOpaque:NO];
    [panel setBackgroundColor:[NSColor clearColor]];
    [panel setContentView:view];
    return panel;
}

- (void)showHud
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if (_hud == nil) {
        _hud = [self panelOfSize:NSMakeSize(HudW, HudH) view:[[[BrightnessHud alloc] initWithFrame:NSMakeRect(0, 0, HudW, HudH)] autorelease]];
        // a menu's level, it is over everything and never takes the keyboard
        [_hud setLevel:NSPopUpMenuWindowLevel];
        [_hud setIgnoresMouseEvents:YES];
    }
    [_hud setFrame:NSMakeRect(floor(NSMidX(screen) - HudW / 2), NSMinY(screen) + 110, HudW, HudH) display:NO];
    [[_hud contentView] setNeedsDisplay:YES];
    [_hud orderFront:nil];
    [_hud displayIfNeeded];
    [_hide invalidate];
    [_hide release];
    _hide = [[NSTimer scheduledTimerWithTimeInterval:HudSeconds target:self selector:@selector(hideHud:) userInfo:nil repeats:NO] retain];
}

- (void)hideHud:(NSTimer *)timer
{
    [_hud orderOut:nil];
}

- (void)resigned:(NSNotification *)note
{
    [self close];
}

- (void)toggleAtX:(CGFloat)x
{
    CGFloat h = 2 * Inset + HeadH + SliderH + SepH + ItemH;
    NSRect screen = [[NSScreen mainScreen] frame];

    if ([self isOpen]) {
        [self close];
        return;
    }
    if (_panel == nil) {
        _view = [[BrightnessView alloc] initWithFrame:NSMakeRect(0, 0, MenuW, h)];
        _panel = [self panelOfSize:NSMakeSize(MenuW, h) view:_view];
        [_panel setLevel:NSModalPanelWindowLevel];
        [_panel setAcceptsMouseMovedEvents:YES];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(resigned:) name:NSWindowDidResignKeyNotification object:_panel];
    }
    _view->_hover = -1;
    _view->_focus = FocusSlider;
    [self hideHud:nil];
    [_panel setFrame:NSMakeRect(MIN(x, NSMaxX(screen) - MenuW - 6), NSMaxY(screen) - MenuBarHeight - 2 - h, MenuW, h) display:NO];
    [_view setNeedsDisplay:YES];
    [_panel makeKeyAndOrderFront:nil];
    [_panel makeFirstResponder:_view];
}

- (void)close
{
    if (![self isOpen])
        return;
    [_panel orderOut:nil];
    // the bar drops the glyph's highlight
    [[NSNotificationCenter defaultCenter] postNotificationName:BrightnessChangedNotification object:nil];
}

@end
