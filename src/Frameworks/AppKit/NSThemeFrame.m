/*
 * Copyright (c) 2006-2007 Christopher J. W. Lloyd
 * Copyright (C) 2024 Zoe Knox <zoe@ravynsoft.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#import "NSWindowMenuBar.h"

@interface NSWindow (PDTitlebarAccessoryLayout)
-(void)_layoutTitlebarAccessories;
-(BOOL)_isTitlebarAccessoryView:(NSView *)view;
-(CGFloat)_pdBottomAccessoryHeight;
@end
#import <AppKit/NSThemeFrame.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSWindow-Private.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSAppearance.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSToolbarView.h>
#import <AppKit/NSAttributedString.h>
#import <Onyx2D/O2Context.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSScrollView.h>
#import <AppKit/NSClipView.h>
#import <AppKit/NSToolbar.h>
#import <AppKit/NSModernAppKit.h>
#import <AppKit/NSInterfaceTheme.h>
#import <objc/runtime.h>
#import <AppKit/PDControlDrawing.h>

// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
-(CGContextRef)graphicsPort; // AppKit/NSGraphicsContext.m
-(void)requestMove:(NSEvent *)event; // AppKit/NSWindow.m
-(void)requestResize:(NSEvent *)event; // AppKit/NSWindow.m
@end

@interface NSThemeFrame (TitlebarPrivate)
-(void)_titlebarDoubleClicked;
@end
#include <stdint.h>
#include <stdlib.h>


// libSystem exports notify(3), the sdk ships no header for it
extern uint32_t notify_register_check(const char *name, int *out_token);
extern uint32_t notify_get_state(int token, uint64_t *state64);

extern void CGNativeBorderFrameWidthsForStyle(unsigned styleMask, CGFloat *top,
    CGFloat *left, CGFloat *bottom, CGFloat *right);

@interface NSWindow (PDThemeBlur)
-(void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius;
@end

@interface NSThemeFrame (PDControls)
-(void)_pdApplyWindowEffects;
-(void)_drawControlsInContext:(O2Context *)context;
-(void)_pdDrawButtonKind:(NSUInteger)kind inRect:(NSRect)rect context:(O2Context *)context;
-(NSRect)_pdLightsRect;
-(NSRect)_pdLightsMoveRect;
-(BOOL)_pdHidesLights;
-(BOOL)_pdWantsControlsOverlay;
-(void)_pdPlaceButtons;
-(void)_pdButtonsNeedDisplay;
-(void)_pdSyncControlsOverlay;
-(NSRect)_titlebarContainerFrame;
-(CGFloat)_titlebarHeight;
-(NSPoint)_closeButtonOrigin;
-(CGFloat)_minXTitlebarWidgetInset;
-(void)_pdDrawFrameInContext:(O2Context *)_context rect:(NSRect)rect onScreen:(BOOL)onScreen;
-(void)_pdDrawSeparatorInContext:(O2Context *)context edge:(CGFloat)edge;
@end

// a button is 14 by 16 as on macOS, with the light in the middle of it
#define BUTTON_PAD_X 1
#define BUTTON_PAD_Y 2

// the views at the top of a window that apps reach through a window button's superviews, some resize the outer one
@interface NSTitlebarContainerView : NSView
@end

@interface NSTitlebarView : NSView
@end

@implementation NSTitlebarContainerView

-(BOOL)isOpaque {
   return NO;
}

// presses fall through to the frame unless something in here takes them
-(NSView *)hitTest:(NSPoint)point {
   NSView *hit = [super hitTest:point];

   return hit == self ? nil : hit;
}

@end

@implementation NSTitlebarView

-(BOOL)isOpaque {
   return NO;
}

@end

// the title bar view with the standard buttons in it
@interface NSThemeFrameControls : NSTitlebarView {
@private
   NSButton *_buttons[3];
   // where the frame last put the buttons and the container, an app that moved one is left alone
   NSRect _placed[3];
   NSRect _placedBar;
   BOOL _hosting;
   BOOL _fullScreen;
   NSUInteger _mask;
}
-(BOOL)hosting;
-(void)setHosting:(BOOL)hosting;
-(NSButton *)button:(NSUInteger)kind;
-(void)setFullScreen:(BOOL)fullScreen;
-(void)placeButtons:(const NSRect *)frames bar:(NSRect)bar styleMask:(NSUInteger)mask;
@end

// a standard window button, a real NSButton apps can hide, move and ask for, drawn as the theme's light
__attribute__((visibility("hidden")))
@interface NSThemeWindowButton : NSButton {
@private
   NSUInteger _pdKind;
   NSUInteger _pdStyleMask;
}
-initWithKind:(NSUInteger)kind styleMask:(NSUInteger)styleMask;
@end

@implementation NSThemeFrameControls

-(void)dealloc {
   for(int i = 0; i < 3; i++)
      [_buttons[i] release];
   [super dealloc];
}

// a press on a button is the button's and one between them moves the window, the rest of the bar is the content's or the frame's
-(NSView *)hitTest:(NSPoint)point {
   NSThemeFrame *frame = (NSThemeFrame *)[[self superview] superview];
   NSView *hit = [super hitTest:point];

   if(hit != nil && hit != self && ![hit isKindOfClass:[NSThemeWindowButton class]])
      return hit;
   if(!_hosting || [frame _pdHidesLights])
      return nil;
   if(hit != self)
      return hit;
   return NSPointInRect([frame convertPoint:point fromView:[self superview]], [frame _pdLightsMoveRect]) ? self : nil;
}

-(void)mouseDown:(NSEvent *)event {
   [[[self superview] superview] mouseDown:event];
}

-(BOOL)hosting {
   return _hosting;
}

-(void)setHosting:(BOOL)hosting {
   if(hosting == _hosting)
      return;
   _hosting = hosting;
   _mask = 0;
   for(int i = 0; i < 3; i++) {
      if(_buttons[i] == nil) {
         _buttons[i] = [[NSThemeWindowButton alloc] initWithKind:i styleMask:0];
         [_buttons[i] setEnabled:NO];
      }
      if(hosting)
         [self addSubview:_buttons[i]];
      else
         [_buttons[i] removeFromSuperview];
   }
}

-(NSButton *)button:(NSUInteger)kind {
   return _hosting && kind < 3 ? _buttons[kind] : nil;
}

// only when it changes, an app may hide the container itself
-(void)setFullScreen:(BOOL)fullScreen {
   if(fullScreen == _fullScreen)
      return;
   _fullScreen = fullScreen;
   [[self superview] setHidden:fullScreen];
}

-(void)placeButtons:(const NSRect *)frames bar:(NSRect)bar styleMask:(NSUInteger)mask {
   NSUInteger needs[3] = { NSClosableWindowMask, NSMiniaturizableWindowMask, NSResizableWindowMask };
   NSView *container = [self superview];
   NSRect now = [container frame];

   // a theme's own title strip has no toolbar of the app to fit the buttons into
   BOOL strip = PDThemeMetric(@"windowTitleStripAlways") > 0;

   // a container an app resized keeps its height and its distance from the top of the window
   if(strip || NSIsEmptyRect(_placedBar) || NSEqualRects(now, _placedBar))
      [container setFrame:bar];
   else
      [container setFrame:NSMakeRect(NSMinX(now), NSMaxY(bar) - (NSMaxY(_placedBar) - NSMinY(now)), NSWidth(bar), NSHeight(now))];
   _placedBar = bar;

   for(int i = 0; i < 3; i++) {
      NSRect want = NSOffsetRect(frames[i], -NSMinX(bar), -NSMinY(bar));

      if([_buttons[i] superview] == self && (strip || NSEqualRects([_buttons[i] frame], _placed[i])))
         [_buttons[i] setFrame:want];
      _placed[i] = want;
      // an app may disable a button too, so only a changed style mask sets it
      if((mask & needs[i]) != (_mask & needs[i]))
         [_buttons[i] setEnabled:(mask & needs[i]) != 0];
   }
   _mask = mask;
}

@end

// the separator in its own view above a full-size content view, which would cover the frame's line
@interface NSThemeFrameSeparator : NSView
@end

@implementation NSThemeFrameSeparator

-(BOOL)isOpaque {
   return NO;
}

-(NSView *)hitTest:(NSPoint)point {
   return nil;
}

-(void)drawRect:(NSRect)rect {
   O2Context *context = [[[self window] graphicsContext] graphicsPort];
   NSRect frame = [self frame];

   O2ContextSaveGState(context);
   O2ContextTranslateCTM(context, -frame.origin.x, -frame.origin.y);
   [(NSThemeFrame *)[self superview] _pdDrawSeparatorInContext:context edge:frame.origin.y];
   O2ContextRestoreGState(context);
}

@end

@implementation NSThemeFrame

// all measurements in pixels, the PD theme's values, the frame itself reads the current theme
const float NSWindowTitleHeight = 28;
// toolbar heights of macOS's unified and compact styles
const float NSWindowUnifiedTitleHeight = 52;
const float NSWindowCompactTitleHeight = 38;
const float NSWindowEdgePad = 2;
const float NSWindowCornerRadius = 10;

#define TITLE_HEIGHT PDThemeMetric(@"windowTitleBarHeight")
#define CORNER_RADIUS PDThemeMetric(@"windowCornerRadius")
#define CONTROL_DIAMETER PDThemeMetric(@"windowControlDiameter")
#define CONTROL_SPACING PDThemeMetric(@"windowControlSpacing")
#define CONTROL_INSET [self _pdControlInset]

// a theme's windowControlLayout 1 is the NeXT style bar: minimise at the left edge, close at the right, no zoom
static BOOL _pdEdgeControls(void) {
    return PDThemeMetric(@"windowControlLayout") == 1;
}

// the room drawRect: keeps clear for the lights, and 8 on the right
CGFloat PDThemeFrameWidthForTitle(NSString *title) {
    CGFloat lights = PDThemeMetric(@"windowControlInset") + 3 * CONTROL_DIAMETER + 2 * CONTROL_SPACING + 12;

    // a button at each end, the title is centred between them
    if(_pdEdgeControls())
        lights = 2 * (PDThemeMetric(@"windowControlInset") + CONTROL_DIAMETER + 12);
    NSFont *font = [NSFont titleBarFontOfSize:PDThemeMetric(@"windowTitleFontSize")];

    return ceil(lights + 8 + [title sizeWithAttributes:[NSDictionary dictionaryWithObject:font forKey:NSFontAttributeName]].width);
}

// set by the window server on a host compositor that frames windows itself, which then takes a titled
// window's top NSWindowTitleHeight rows out of the window, so the layout stays the one AppKit computes
static BOOL _pdServerDecorated(NSWindow *window) {
    NSUInteger style = [window styleMask];

    return getenv("PD_WS_SERVER_DECORATIONS") != NULL && (style & NSTitledWindowMask) &&
        !(style & (NSFullSizeContentViewWindowMask | NSFullScreenWindowMask)) && ![window isSheet];
}

// Settings' window style, the same state the compositor reads, bit 0 means square corners
static BOOL _pdWindowCornersSquare(void) {
    static int token = -1;
    uint64_t state = 0;

    if(token == -1 && notify_register_check("org.puredarwin.WindowServer.windowstyle", &token) != 0)
        token = -1;
    if(token == -1 || notify_get_state(token, &state) != 0)
        return NO;
    return (state & 0x1) != 0;
}
const float NSWindowControlDiameter = 12;
const float NSWindowControlSpacing = 8;
const float NSWindowControlInset = 8;
const float NSWindowTitleFontSize = 13;

static O2Image *wsClose, *wsCloseHover, *wsMini, *wsMiniHover;
static O2Image *wsZoom, *wsZoomUp, *wsZoomDown;
static BOOL wsImagesTried;

enum { kControlGlyphNone = 0, kControlGlyphClose, kControlGlyphMini, kControlGlyphZoom };

// Fallback used when the traffic light images are unavailable.
static void drawWindowControl(O2Context *context, CGRect rect,
    CGFloat r, CGFloat g, CGFloat b, int glyph)
{
    CGFloat radius = rect.size.width / 2;
    CGFloat cx = rect.origin.x + radius;
    CGFloat cy = rect.origin.y + radius;

    O2ContextSetRGBFillColor(context, r, g, b, 1);
    O2ContextBeginPath(context);
    // O2ContextAddArc takes fmod of the angles, so a full 2*pi sweep degenerates.
    O2ContextAddEllipseInRect(context, rect);
    O2ContextFillPath(context);

    // a faint darker rim keeps the light visible on a pale bar
    O2ContextSetRGBStrokeColor(context, r * 0.8, g * 0.8, b * 0.8, 1);
    O2ContextSetLineWidth(context, 0.5);
    O2ContextBeginPath(context);
    O2ContextAddEllipseInRect(context, CGRectInset(rect, 0.25, 0.25));
    O2ContextStrokePath(context);

    if(glyph == kControlGlyphNone)
        return;

    CGFloat inset = radius * 0.42;
    O2ContextSetRGBStrokeColor(context, 0, 0, 0, 0.55);
    O2ContextSetLineWidth(context, 1.2);
    O2ContextBeginPath(context);
    switch(glyph) {
        case kControlGlyphClose:
            O2ContextMoveToPoint(context, cx - inset, cy - inset);
            O2ContextAddLineToPoint(context, cx + inset, cy + inset);
            O2ContextMoveToPoint(context, cx - inset, cy + inset);
            O2ContextAddLineToPoint(context, cx + inset, cy - inset);
            break;
        case kControlGlyphMini:
            O2ContextMoveToPoint(context, cx - inset, cy);
            O2ContextAddLineToPoint(context, cx + inset, cy);
            break;
        case kControlGlyphZoom:
            O2ContextMoveToPoint(context, cx - inset, cy);
            O2ContextAddLineToPoint(context, cx + inset, cy);
            O2ContextMoveToPoint(context, cx, cy - inset);
            O2ContextAddLineToPoint(context, cx, cy + inset);
            break;
    }
    O2ContextStrokePath(context);
}

-initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    pointer = NSZeroPoint;

    // use singleton traffic light images
    if(!wsImagesTried) {
        wsImagesTried = YES;
        NSString *basepath = @"/System/Library/CoreServices/WindowServer.app/Contents/Resources";
        NSString *path = [NSString stringWithFormat:@"%@/close.png", basepath];
        wsClose = [[[NSBitmapImageRep alloc] initWithContentsOfFile:path] CGImage];
        path = [NSString stringWithFormat:@"%@/closeHover.png", basepath];
        wsCloseHover = [[[NSBitmapImageRep alloc] initWithContentsOfFile:path] CGImage];
        path = [NSString stringWithFormat:@"%@/mini.png", basepath];
        wsMini = [[[NSBitmapImageRep alloc] initWithContentsOfFile:path] CGImage];
        path = [NSString stringWithFormat:@"%@/miniHover.png", basepath];
        wsMiniHover = [[[NSBitmapImageRep alloc] initWithContentsOfFile:path] CGImage];
        path = [NSString stringWithFormat:@"%@/zoom.png", basepath];
        wsZoom = [[[NSBitmapImageRep alloc] initWithContentsOfFile:path] CGImage];
        path = [NSString stringWithFormat:@"%@/zoomUpHover.png", basepath];
        wsZoomUp = [[[NSBitmapImageRep alloc] initWithContentsOfFile:path] CGImage];
        path = [NSString stringWithFormat:@"%@/zoomDownHover.png", basepath];
        wsZoomDown = [[[NSBitmapImageRep alloc] initWithContentsOfFile:path] CGImage];
    }
    return self;
}

-(BOOL)isOpaque {
   return YES;
}

-(NSView *)hitTest:(NSPoint)point {
    static BOOL inRect = NO;

    pointer = point;
    if(NSPointInRect(pointer, [self _pdLightsRect])) {
        if(!inRect) {
            [self _pdButtonsNeedDisplay]; // highlight controls if mouse has gone into them
            inRect = YES;
        }
    } else if(inRect) { // we left the control zone
            [self _pdButtonsNeedDisplay];
            inRect = NO;
    }

    return [super hitTest:point];
}

-(NSWindowBorderType)windowBorderType {
   return _borderType;
}

-(void)setWindowBorderType:(NSWindowBorderType)borderType {
   _borderType = borderType;
   [self setNeedsDisplay:YES];
}

// only a full-size content view can grow the title bar, elsewhere the native border fixes it
-(CGFloat)_titleHeight {
    NSWindow *window = [self window];

    if([window styleMask] & NSFullScreenWindowMask)
        return 0;

    // a unified toolbar makes the title bar its own height, lights centred in it
    if([window _pdToolbarInTitlebar] && ([window _pdMenuStrip] == nil || ([window styleMask] & NSFullSizeContentViewWindowMask)))
        return [window _pdChromeHeight];
    if([window toolbar] != nil && [[window toolbar] isVisible])
        return TITLE_HEIGHT;
    if(!([window styleMask] & NSFullSizeContentViewWindowMask))
        return TITLE_HEIGHT;
    if([window _pdTitlebarBandHeight] > 0)
        return [window _pdTitlebarBandHeight];
    switch([window toolbarStyle]) {
        case NSWindowToolbarStyleUnified:
            return PDThemeMetric(@"windowUnifiedTitleBarHeight");
        case NSWindowToolbarStyleUnifiedCompact:
            return PDThemeMetric(@"windowCompactTitleBarHeight");
        default:
            return TITLE_HEIGHT;
    }
}

// macOS 15 moves the lights in with a unified toolbar, further for the regular height than the compact one
-(BOOL)_pdUnifiedBand {
    return [[self window] _pdToolbarInTitlebar] && [self _titleHeight] > TITLE_HEIGHT;
}

-(BOOL)_pdCompactBand {
    return [self _pdUnifiedBand] && [self _titleHeight] <= PDThemeMetric(@"windowCompactTitleBarHeight");
}

// the lights sit as far in from the left as down from the top of the band they are centred in: 8 on the 28 high
// title bar, 13 on a 38 high compact band, 20 on a 52 high unified one. Picked by the band's height alone, so a
// full size content window drawing its own toolbar row (Finder) or band (Text Editor) gets the same inset
-(CGFloat)_pdControlInset {
    CGFloat height = [self _titleHeight];

    if(height <= TITLE_HEIGHT)
        return PDThemeMetric(@"windowControlInset");
    return floor((height - CONTROL_DIAMETER) / 2);
}

// where a unified toolbar's title starts, left aligned after the lights
-(CGFloat)_pdUnifiedTitleX {
    return PDThemeMetric([self _pdCompactBand] ? @"windowCompactTitleX" : @"windowUnifiedTitleX");
}

// a theme's windowTitleStripAlways keeps the title bar over a full-size content view too
static BOOL _pdTitleStripAlways(void) {
    return PDThemeMetric(@"windowTitleStripAlways") > 0;
}

// the lights, from the close button's origin, which apps override
-(void)_layoutControls {
    NSPoint origin = [self _closeButtonOrigin];
    CGRect button = NSMakeRect(origin.x + BUTTON_PAD_X, origin.y + BUTTON_PAD_Y, CONTROL_DIAMETER, CONTROL_DIAMETER);

    if(_pdEdgeControls()) {
        _miniButtonRect = button;
        button.origin.x = _frame.size.width - CONTROL_INSET - CONTROL_DIAMETER;
        _closeButtonRect = button;
        _zoomButtonRect = NSZeroRect;
        controls = NSZeroRect;
        return;
    }

    _closeButtonRect = button;
    button.origin.x += CONTROL_SPACING + CONTROL_DIAMETER;
    _miniButtonRect = button;
    button.origin.x += CONTROL_SPACING + CONTROL_DIAMETER;
    _zoomButtonRect = button;
    controls = NSMakeRect(_closeButtonRect.origin.x, _closeButtonRect.origin.y,
            2*CONTROL_SPACING + 3*CONTROL_DIAMETER, CONTROL_DIAMETER);
}

// a theme may make windows translucent, dim those not key, and blur what is behind them
-(void)_pdApplyWindowEffects {
    NSWindow *window = [self window];
    CGFloat opacity = PDThemeMetric(@"windowOpacity");
    CGFloat dim = PDThemeMetric(@"inactiveWindowAlpha");
    static const char blurKey = 0;

    if(opacity > 0 || dim > 0) {
        CGFloat want = [window isKeyWindow] ? (opacity ?: 1) : (dim ?: (opacity ?: 1));

        if(PDDisplayOption(PDDisplayReduceTransparency))
            want = 1;

        if(fabs([window alphaValue] - want) > 0.01)
            [window setAlphaValue:want];
    }
    if(PDThemeMetric(@"windowBlur") > 0 && objc_getAssociatedObject(window, &blurKey) == nil) {
        objc_setAssociatedObject(window, &blurKey, @YES, OBJC_ASSOCIATION_RETAIN);
        [window _setBackgroundBlurInset:0 radius:CORNER_RADIUS];
    }
}

// one light: 0 close, 1 minimize, 2 zoom
static void _pdDrawLight(O2Context *context, NSUInteger i, NSRect rect, NSUInteger mask, BOOL active, BOOL hover, BOOL dark) {
    NSString *parts[3] = { @"windowClose", @"windowMinimize", @"windowZoom" };
    O2Image *plain[3] = { wsClose, wsMini, wsZoom };
    O2Image *lit[3] = { wsCloseHover, wsMiniHover, wsZoomUp };
    CGFloat tint[3][3] = { { 0.99, 0.36, 0.34 }, { 1.00, 0.74, 0.20 }, { 0.16, 0.79, 0.25 } };
    int glyphs[3] = { kControlGlyphClose, kControlGlyphMini, kControlGlyphZoom };
    NSUInteger needs[3] = { 0, NSMiniaturizableWindowMask, NSResizableWindowMask };
    NSString *state = hover ? @"hover" : (active ? nil : @"inactive");

    if(i > 2)
        return;
    // a theme draws each light it has, the others stay PD's
    if(PDThemeDrawPart(parts[i], (needs[i] && !(mask & needs[i])) ? @"disabled" : state, rect, NO, dark))
        return;
    // inactive windows draw flat grey lights until the pointer is over them, as on macOS
    if(!active && !hover)
        drawWindowControl(context, rect, 0.80, 0.80, 0.80, kControlGlyphNone);
    else if(wsClose != nil)
        [context drawImage:hover ? lit[i] : plain[i] inRect:rect];
    else
        drawWindowControl(context, rect, tint[i][0], tint[i][1], tint[i][2], hover ? glyphs[i] : kControlGlyphNone);
    // a window without the action keeps that light flat grey even when key
    if(needs[i] && !(mask & needs[i]))
        drawWindowControl(context, rect, 0.82, 0.82, 0.82, kControlGlyphNone);
}

// a clear title bar on a window with no actions, an alert, has no lights
-(BOOL)_pdHidesLights {
    NSUInteger mask = [[self window] styleMask];

    return [[self window] titlebarAppearsTransparent] && !(mask & (NSClosableWindowMask | NSMiniaturizableWindowMask | NSResizableWindowMask));
}

-(BOOL)_pdLightsHover {
    return NSPointInRect(pointer, [_controlsView window] != nil ? [self _pdLightsRect] : controls);
}

// the lights at the frame's own places, for a frame drawn offscreen (pddecor) that has no buttons on screen
-(void)_drawControlsInContext:(O2Context *)_context {
    NSRect rects[3] = { _closeButtonRect, _miniButtonRect, _zoomButtonRect };

    if([self _pdHidesLights])
        return;
    // an empty rect is a button the theme's layout leaves out
    for(int i = 0; i < 3; i++)
        if(!NSIsEmptyRect(rects[i]))
            _pdDrawLight(_context, i, rects[i], [[self window] styleMask], [[self window] isKeyWindow], [self _pdLightsHover],
                [[self effectiveAppearance] _isDark]);
}

-(void)_pdDrawButtonKind:(NSUInteger)kind inRect:(NSRect)rect context:(O2Context *)context {
    if([self _pdHidesLights])
        return;
    // buttons at the bar's ends only change while pressed, the lights do as the pointer comes near
    BOOL lit = _pdEdgeControls() ? [[[(NSThemeFrameControls *)_controlsView button:kind] cell] isHighlighted] : [self _pdLightsHover];

    _pdDrawLight(context, kind, rect, [[self window] styleMask], [[self window] isKeyWindow], lit,
        [[self effectiveAppearance] _isDark]);
}

// the shown buttons, wherever an app put them, they light up together while the pointer is over any one
-(NSRect)_pdLightsRect {
    NSRect r = NSZeroRect;

    for(int i = 0; i < 3; i++) {
        NSButton *b = [(NSThemeFrameControls *)_controlsView button:i];

        if([b window] != nil && ![b isHiddenOrHasHiddenAncestor])
            r = NSUnionRect(r, [self convertRect:[b bounds] fromView:b]);
    }
    return NSIntersectionRect(r, [self bounds]);
}

// around the buttons, up to the window's corner, where a press moves the window
-(NSRect)_pdLightsMoveRect {
    NSRect r = [self _pdLightsRect];
    CGFloat bottom = MIN(NSMinY(r), NSMinY([self _titlebarContainerFrame]));

    // between buttons at the bar's ends the frame itself takes the press
    if(NSIsEmptyRect(r) || _pdEdgeControls())
        return NSZeroRect;
    return NSMakeRect(0, bottom, NSMaxX(r) + MIN(NSMinX(r), CONTROL_INSET), NSMaxY([self bounds]) - bottom);
}

-(void)_pdButtonsNeedDisplay {
    for(int i = 0; i < 3; i++)
        [[(NSThemeFrameControls *)_controlsView button:i] setNeedsDisplay:YES];
}

// the buttons go over any titled window AppKit draws itself, the host compositor's title bars have their own
-(BOOL)_pdWantsControlsOverlay {
    NSWindow *window = [self window];

    return window != nil && ([window styleMask] & NSTitledWindowMask) && !_pdServerDecorated(window)
        && _borderType != NSWindowSheetBorderType && ![window isSheet];
}

-(void)_pdPlaceButtons {
    NSRect lights[3];

    [self _layoutControls];
    lights[0] = NSInsetRect(_closeButtonRect, -BUTTON_PAD_X, -BUTTON_PAD_Y);
    lights[1] = NSInsetRect(_miniButtonRect, -BUTTON_PAD_X, -BUTTON_PAD_Y);
    // a button the layout leaves out stays empty, so it neither draws nor takes a press
    lights[2] = NSIsEmptyRect(_zoomButtonRect) ? NSZeroRect : NSInsetRect(_zoomButtonRect, -BUTTON_PAD_X, -BUTTON_PAD_Y);
    [(NSThemeFrameControls *)_controlsView placeButtons:lights bar:[self _titlebarContainerFrame] styleMask:[[self window] styleMask]];
}

-(NSButton *)_pdStandardButton:(NSUInteger)kind {
    if([(NSThemeFrameControls *)_controlsView button:kind] == nil)
        [self _pdSyncControlsOverlay];
    return [(NSThemeFrameControls *)_controlsView button:kind];
}

+(NSButton *)_pdStandaloneButton:(NSUInteger)kind styleMask:(NSUInteger)styleMask {
    NSButton *b;

    if(kind > 2)
        return nil;
    b = [[[NSThemeWindowButton alloc] initWithKind:kind styleMask:styleMask] autorelease];
    [b setFrame:NSMakeRect(0, 0, CONTROL_DIAMETER + 2 * BUTTON_PAD_X, CONTROL_DIAMETER + 2 * BUTTON_PAD_Y)];
    return b;
}

-(NSRect)_controlsOverlayFrame {
    // with a button at each end this is the left one's room
    int buttons = _pdEdgeControls() ? 1 : 3;

    return NSMakeRect(0, NSHeight([self bounds]) - [self _titleHeight],
        2 * CONTROL_INSET + buttons * CONTROL_DIAMETER + (buttons - 1) * CONTROL_SPACING, [self _titleHeight]);
}

-(void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [_titlebarContainerView release];
    [_pdSeparatorView release];
    [super dealloc];
}

-(NSRect)_titlebarContainerFrame {
    NSRect bounds = [self bounds];

    return NSMakeRect(0, NSMaxY(bounds) - [self _titlebarHeight], NSWidth(bounds), [self _titlebarHeight]);
}

-(NSView *)titlebarContainerView {
    if(_titlebarContainerView == nil) {
        _titlebarContainerView = [[NSTitlebarContainerView alloc] initWithFrame:[self _titlebarContainerFrame]];
        [_titlebarContainerView setAutoresizingMask:NSViewWidthSizable | NSViewMinYMargin];
        // the container owns it
        _controlsView = [[NSThemeFrameControls alloc] initWithFrame:[_titlebarContainerView bounds]];
        [_controlsView setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
        [_titlebarContainerView addSubview:_controlsView];
        [_controlsView release];
        [super addSubview:_titlebarContainerView];
    }
    return _titlebarContainerView;
}

-(NSView *)titlebarView {
    [self titlebarContainerView];
    return _controlsView;
}

// the title bar views always stay the frontmost subviews
-(void)addSubview:(NSView *)view {
    [super addSubview:view];
    if(view == _titlebarContainerView || view == _pdSeparatorView || ![self _pdWantsControlsOverlay])
        return;
    [self _pdSyncControlsOverlay];
    if(_pdSeparatorView != nil)
        [super addSubview:_pdSeparatorView];
}

// a theme colour into the context, in its RGB components
static void _pdSetFill(O2Context *context, NSColor *color) {
    CGFloat r = 0, g = 0, b = 0, a = 1;

    [[color colorUsingColorSpaceName:NSCalibratedRGBColorSpace] getRed:&r green:&g blue:&b alpha:&a];
    O2ContextSetRGBFillColor(context, r, g, b, a);
}

static void _pdSetStroke(O2Context *context, NSColor *color) {
    CGFloat r = 0, g = 0, b = 0, a = 1;

    [[color colorUsingColorSpaceName:NSCalibratedRGBColorSpace] getRed:&r green:&g blue:&b alpha:&a];
    O2ContextSetRGBStrokeColor(context, r, g, b, a);
}

// path of the window outline, the bottom corners always round and the top ones when asked
static void _pdOutlinePath(O2Context *context, CGRect r, CGFloat top, CGFloat bottom) {
    CGFloat x0 = r.origin.x, y0 = r.origin.y, x1 = NSMaxX(r), y1 = NSMaxY(r);
    CGFloat kt = top * 0.4477, kb = bottom * 0.4477;

    O2ContextBeginPath(context);
    O2ContextMoveToPoint(context, x0 + top, y1);
    O2ContextAddLineToPoint(context, x1 - top, y1);
    O2ContextAddCurveToPoint(context, x1 - kt, y1, x1, y1 - kt, x1, y1 - top);
    O2ContextAddLineToPoint(context, x1, y0 + bottom);
    O2ContextAddCurveToPoint(context, x1, y0 + kb, x1 - kb, y0, x1 - bottom, y0);
    O2ContextAddLineToPoint(context, x0 + bottom, y0);
    O2ContextAddCurveToPoint(context, x0 + kb, y0, x0, y0 + kb, x0, y0 + bottom);
    O2ContextAddLineToPoint(context, x0, y1 - top);
    O2ContextAddCurveToPoint(context, x0, y1 - kt, x0 + kt, y1, x0 + top, y1);
    O2ContextClosePath(context);
}

// a scroll view under the title bar with its content moved up behind it
static BOOL _pdScrolledUnder(NSView *view, NSView *frame, CGFloat barTop) {
    if([view isHidden])
        return NO;
    if([view isKindOfClass:[NSScrollView class]]) {
        NSScrollView *scroll = (NSScrollView *)view;
        NSView *doc = [scroll documentView];
        NSRect inFrame = [frame convertRect:[scroll frame] fromView:[scroll superview]];

        if(doc != nil && NSMaxY(inFrame) > barTop) {
            NSRect visible = [scroll documentVisibleRect], docFrame = [doc frame];

            return [doc isFlipped] ? NSMinY(visible) > NSMinY(docFrame) + 0.5 : NSMaxY(visible) < NSMaxY(docFrame) - 0.5;
        }
    }
    for(NSView *sub in [view subviews])
        if(_pdScrolledUnder(sub, frame, barTop))
            return YES;
    return NO;
}

// the separator under the title bar as macOS 11 shows it, Automatic means a toolbar or scrolled content
-(BOOL)_pdSeparatorLine {
    NSWindow *window = [self window];

    switch([window titlebarSeparatorStyle]) {
        case NSTitlebarSeparatorStyleNone:
        case NSTitlebarSeparatorStyleShadow:
            return NO;
        case NSTitlebarSeparatorStyleLine:
            return YES;
        default:
            break;
    }
    if([window titlebarAppearsTransparent])
        return NO;
    if([window toolbar] != nil && [[window toolbar] isVisible])
        return YES;
    return [window contentView] != nil && _pdScrolledUnder([window contentView], self, NSHeight([self bounds]) - [self _titleHeight]);
}

// the line or the shadow on the title bar's last rows, edge is the y of the bottom row
-(void)_pdDrawSeparatorInContext:(O2Context *)context edge:(CGFloat)edge {
    BOOL dark = [[self effectiveAppearance] _isDark];

    if(_pdSeparatorShown) {
        _pdSetFill(context, PDThemeColor(@"separator", dark));
        O2ContextFillRect(context, CGRectMake(0, edge, _frame.size.width, PDThemeMetric(@"separatorWidth")));
    } else if([[self window] titlebarSeparatorStyle] == NSTitlebarSeparatorStyleShadow) {
        for(int i = 0; i < 3; i++) {
            O2ContextSetGrayFillColor(context, 0, (dark ? 0.30 : 0.14) / (1 + i * 1.5));
            O2ContextFillRect(context, CGRectMake(0, edge + i, _frame.size.width, 1));
        }
    }
}

// follow the window's state, over a full-size content view the separator is a view of its own
-(BOOL)_pdUpdateSeparator {
    NSWindow *window = [self window];
    BOOL line = [self _pdSeparatorLine];
    BOOL shown = line || [window titlebarSeparatorStyle] == NSTitlebarSeparatorStyleShadow;
    BOOL changed = line != _pdSeparatorShown;

    _pdSeparatorShown = line;
    if(!([window styleMask] & NSFullSizeContentViewWindowMask) || window == nil) {
        [_pdSeparatorView setHidden:YES];
        return changed;
    }
    if(_pdSeparatorView == nil) {
        _pdSeparatorView = [[NSThemeFrameSeparator alloc] initWithFrame:NSZeroRect];
        [_pdSeparatorView setAutoresizingMask:NSViewMinYMargin];
    }
    NSRect box = NSMakeRect(0, NSHeight([self bounds]) - [self _titleHeight], NSWidth([self bounds]), 3);

    if([_pdSeparatorView superview] != self)
        [super addSubview:_pdSeparatorView];
    if(!NSEqualRects([_pdSeparatorView frame], box))
        [_pdSeparatorView setFrame:box];
    if([_pdSeparatorView isHidden] == shown || changed)
        [_pdSeparatorView setNeedsDisplay:YES];
    [_pdSeparatorView setHidden:!shown];
    return changed;
}

-(void)_pdBoundsDidChange:(NSNotification *)note {
    NSView *clip = [note object];

    if(![clip isKindOfClass:[NSClipView class]] || [clip window] != [self window])
        return;
    if([self _pdUpdateSeparator] && _pdSeparatorView == nil)
        [self setNeedsDisplay:YES];
}

-(void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSViewBoundsDidChangeNotification object:nil];
    if([self window] != nil)
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(_pdBoundsDidChange:)
            name:NSViewBoundsDidChangeNotification object:nil];
}

-(void)drawRect:(NSRect)rect {
    [self _pdDrawFrameInContext:[[[self window] graphicsContext] graphicsPort] rect:rect onScreen:YES];
}

// the frame drawn into any context, so a frame for a window AppKit does not own can be rendered offscreen
-(void)_pdDrawFrameInContext:(O2Context *)_context {
    [self _pdDrawFrameInContext:_context rect:[self bounds] onScreen:NO];
}

-(void)_pdDrawFrameInContext:(O2Context *)_context rect:(NSRect)rect onScreen:(BOOL)onScreen {
    NSRect bounds = PDContentRectForFrameRectBorder([self bounds],[[self window] styleMask]);

    switch(_borderType){
        case NSNoBorder:
            break;

        case NSWindowToolTipBorderType:
            [[NSColor blackColor] setStroke];
            NSFrameRect(bounds);
            bounds = NSInsetRect(bounds, 1, 1);
            break;

        case NSWindowSheetBorderType:
            break;
    }

    NSWindow *window = [self window];
    CGFloat r, g, b, a;
    [[[self window] backgroundColor] getRed:&r green:&g blue:&b alpha:&a];
    O2ContextSetRGBStrokeColor(_context, r, g, b, a);
    O2ContextSetRGBFillColor(_context, r, g, b, a);

    // a sheet is a rounded panel of its own, centred over the window it belongs to, as on macOS 11 and later
    if(_borderType == NSWindowSheetBorderType || [window isSheet]) {
        BOOL sheetDark = [[self effectiveAppearance] _isDark];
        CGRect box = NSRectToCGRect(_frame);
        CGFloat radius = PDThemeMetric(@"sheetCornerRadius");

        O2ContextClearRect(_context, box);
        _pdOutlinePath(_context, box, radius, radius);
        O2ContextFillPath(_context);
        _pdSetStroke(_context, PDThemeColor(@"sheetBorder", sheetDark));
        O2ContextSetLineWidth(_context, 1);
        _pdOutlinePath(_context, CGRectInset(box, 0.5, 0.5), radius - 0.5, radius - 0.5);
        O2ContextStrokePath(_context);
        // a theme's sheet art goes inside the same outline
        O2ContextSaveGState(_context);
        _pdOutlinePath(_context, box, radius, radius);
        O2ContextClip(_context);
        PDThemeDrawPart(@"sheet", nil, _frame, NO, sheetDark);
        O2ContextRestoreGState(_context);
        return;
    }

    if(!([[self window] styleMask] & NSTitledWindowMask) || ([[self window] styleMask] & NSFullScreenWindowMask)) {
        // the background replaces what was there: over a clear or translucent colour the last frame would stay and stack up
        O2ContextClearRect(_context, bounds);
        O2ContextFillRect(_context, bounds);
        return;
    }

    // the host compositor draws the frame and title: the title band stays clear for its bar to show through
    if(_pdServerDecorated(window)) {
        O2ContextFillRect(_context, bounds);
        O2ContextClearRect(_context, CGRectMake(0, _frame.size.height - TITLE_HEIGHT, _frame.size.width, TITLE_HEIGHT));
        return;
    }

    NSUInteger style = [window styleMask];
    BOOL fullSize = (style & NSFullSizeContentViewWindowMask) != 0;
    BOOL clearBar = [window titlebarAppearsTransparent] && !_pdTitleStripAlways();

    // a game's layer has what is behind it drawn again for every frame, that never reaches the title bar
    BOOL withTitle = fullSize || NSMaxY(rect) > _frame.size.height - [self _titleHeight];

    if(!withTitle) {
        O2ContextSaveGState(_context);
        O2ContextClipToRect(_context, rect);
    }
    [self _pdPlaceButtons];
    [self _pdApplyWindowEffects];
    // a transparent title bar keeps the window's background colour
    BOOL dark = [[self effectiveAppearance] _isDark];
    NSColor *bar = PDThemeColor(@"titleBar", dark);

    if(clearBar)
        O2ContextSetRGBFillColor(_context, r, g, b, a);
    else
        _pdSetFill(_context, bar);
    _pdSetStroke(_context, bar);

    // let's round these corners, with cubic quarter circles: the arc call wraps its angles and squared the top ones
    float radius = _pdWindowCornersSquare() ? 0 : CORNER_RADIUS;
    BOOL outline = YES;

    if(!withTitle) {
        // a path is drawn by the CPU, so only the rows of the bottom corners take it
        CGFloat round = ceil(radius), low = MAX(NSMinY(rect), round);

        if(NSMaxY(rect) > low)
            O2ContextFillRect(_context, CGRectMake(NSMinX(rect), low, NSWidth(rect), NSMaxY(rect) - low));
        outline = NSMinY(rect) < round;
        O2ContextSaveGState(_context);
        O2ContextClipToRect(_context, CGRectMake(NSMinX(rect), NSMinY(rect), NSWidth(rect), MAX(round - NSMinY(rect), 0)));
    }
    if(outline) {
        _pdOutlinePath(_context, NSRectToCGRect(_frame), radius, radius);
        O2ContextFillPath(_context);
    }
    if(!withTitle)
        O2ContextRestoreGState(_context);
    // a theme's title bar art, inside the rounded corners
    if(!clearBar && withTitle) {
        O2ContextSaveGState(_context);
        _pdOutlinePath(_context, NSRectToCGRect(_frame), radius, radius);
        O2ContextClip(_context);
        PDThemeDrawPart(@"titleBar", [window isKeyWindow] ? nil : @"inactive",
            NSMakeRect(0, _frame.size.height - [self _titleHeight], _frame.size.width, [self _titleHeight]), NO, dark);
        O2ContextRestoreGState(_context);
    }

    // a theme's resize bar under the content, with a grab at each end that resizes the corner too
    CGFloat edgeTop, edgeLeft, edgeBottom, edgeRight;
    CGNativeBorderFrameWidthsForStyle(style, &edgeTop, &edgeLeft, &edgeBottom, &edgeRight);
    if(edgeBottom > 0 && !fullSize) {
        NSString *barState = [window isKeyWindow] ? nil : @"inactive";
        CGFloat grab = PDThemeMetric(@"windowResizeGrabWidth");

        PDThemeDrawPart(@"windowResizeBar", barState, NSMakeRect(0, 0, _frame.size.width, edgeBottom), NO, dark);
        if(grab > 0 && 2 * grab < _frame.size.width) {
            PDThemeDrawPart(@"windowResizeGrab", barState, NSMakeRect(0, 0, grab, edgeBottom), NO, dark);
            PDThemeDrawPart(@"windowResizeGrab", barState, NSMakeRect(_frame.size.width - grab, 0, grab, edgeBottom), NO, dark);
        }
    }

    if(!withTitle) {
        O2ContextRestoreGState(_context);
        return;
    }

    // separator between the title bar and the content
    [self _pdUpdateSeparator];
    if(!fullSize)
        [self _pdDrawSeparatorInContext:_context edge:_frame.size.height - [self _titleHeight]];

    // on screen the buttons draw the lights, a frame drawn offscreen has only itself
    if(!fullSize && !(onScreen && [(NSThemeFrameControls *)_controlsView hosting]))
        [self _drawControlsInContext:_context];

    BOOL active = [window isKeyWindow];
    // a theme's strip names the window even where the app shows the title in its content, alerts stay bare
    BOOL named = [window titleVisibility] != NSWindowTitleHidden || (_pdTitleStripAlways() && ![self _pdHidesLights]);
    NSString *t = named ? [window title] : nil;

    if(t) {
        NSFont *titleFont = [NSFont titleBarFontOfSize:PDThemeMetric(@"windowTitleFontSize")];
        NSColor *titleColor = PDThemeColor(active ? @"titleText" : @"titleTextInactive", dark);
        NSDictionary *attrs = @{
            NSFontAttributeName : titleFont,
            NSForegroundColorAttributeName : titleColor
        };
        // centred, and cut with an ellipsis where it would reach the lights, mirrored on the right.
        // a window too narrow for that centres the title in the space right of the lights
        CGFloat left = NSMaxX(_pdEdgeControls() ? _miniButtonRect : _zoomButtonRect) + 12;
        CGFloat room = _frame.size.width - 2 * left;
        CGFloat start = left;
        if (room < [t sizeWithAttributes:attrs].width) {
            CGFloat narrow = _frame.size.width - left - 8;
            if (narrow > room) {
                room = narrow;
                start = left;
            }
        } else
            start = (_frame.size.width - room) / 2;
        NSString *shown = t;
        if (room <= 0)
            shown = @"";
        else if ([shown sizeWithAttributes:attrs].width > room) {
            NSUInteger n = [t length];
            while (n > 0 && [[[t substringToIndex:n] stringByAppendingString:@"…"] sizeWithAttributes:attrs].width > room)
                n--;
            shown = n > 0 ? [[t substringToIndex:n] stringByAppendingString:@"…"] : @"";
        }
        NSAttributedString *title = [[NSAttributedString alloc] initWithString:shown attributes:attrs];
        NSSize size = [title size];
        // the typesetter puts the baseline ceil(ascender) below the rect top, and Inter's
        // glyphs still land 2px under the lights' centre line as measured on PD
        CGFloat mid = _frame.size.height - [self _titleHeight] / 2;
        CGFloat baseline = round(mid - [titleFont capHeight] / 2) + (PDThemeFontName(@"title") != nil ? 0 : 2);
        CGFloat x = floor(_frame.size.width / 2 - size.width / 2);
        if (x < start)
            x = floor(start + (room - size.width) / 2);
        // a unified toolbar's title sits left aligned beside the lights
        if ([self _pdUnifiedBand])
            x = [self _pdUnifiedTitleX];
        NSRect titleRect = NSMakeRect(
            x,
            baseline + ceil([titleFont ascender]) - size.height,
            size.width, size.height);
        [title drawInRect:titleRect];
    }
}

// a window that gains a title bar AppKit draws gets the buttons then, and loses them with it
-(void)_pdSyncControlsOverlay {
    BOOL wants = [self _pdWantsControlsOverlay];

    if(!wants && _titlebarContainerView == nil)
        return;
    [self titlebarContainerView];
    [(NSThemeFrameControls *)_controlsView setHosting:wants];
    [self _pdPlaceButtons];
    if([[self subviews] lastObject] != _titlebarContainerView) {
        [_titlebarContainerView retain];
        [_titlebarContainerView removeFromSuperview];
        [super addSubview:_titlebarContainerView];
        [_titlebarContainerView release];
    }
}

-(void)resizeSubviewsWithOldSize:(NSSize)oldSize {
    [self _pdSyncControlsOverlay];
   NSToolbarView *toolbarView=nil;
   NSView *menuStrip=[[self window] _pdMenuStrip];
   NSView *contentView=nil;

   NSView *windowContent=[[self window] contentView];
   NSMutableArray *others=[NSMutableArray array];

   // the content is the subview holding the window's contentView, views apps add here keep their own masks
   for(NSView *view in _subviews){
    if(view == _pdSeparatorView || view == _titlebarContainerView || view == menuStrip || [[self window] _isTitlebarAccessoryView:view])
     continue;
    if([view isKindOfClass:[NSToolbarView class]])
     toolbarView=(NSToolbarView *)view;
    else if(contentView==nil && windowContent!=nil && (view==windowContent || [windowContent isDescendantOf:view]))
     contentView=view;
    else
     [others addObject:view];
   }
   if(contentView==nil && windowContent==nil && [others count]>0){
    contentView=[others lastObject];
    [others removeLastObject];
   }

   NSRect toolbarFrame=(toolbarView!=nil)?[toolbarView frame]:NSZeroRect;
   NSRect contentFrame=PDContentRectForFrameRectBorder([self bounds],[[self window] styleMask]);

   // the in-window menu strip sits under the title bar, above the toolbar and the content
   if(menuStrip!=nil){
    CGFloat extra=[[self window] _pdMenuStripExtra];

    [menuStrip setFrame:NSMakeRect(NSMinX(contentFrame),NSMaxY(contentFrame)-extra,NSWidth(contentFrame),NSHeight([menuStrip frame]))];
    contentFrame.size.height-=extra;
   }
   // macOS 15 sizes each toolbar style, a unified one shares the title bar's band right of the lights,
   // the others sit under the title bar, and over a full-size content view nothing comes off the content
   NSWindow *window=[self window];
   CGFloat title=TITLE_HEIGHT, chrome=[window _pdChromeHeight];
   BOOL fullSize=([window styleMask]&NSFullSizeContentViewWindowMask)!=0;
   CGFloat top=NSMaxY([self bounds]);

   // the in-window menu strip, PD's own, sits between the title bar and a toolbar
   if(toolbarView!=nil && [window _pdToolbarInTitlebar] && (fullSize || menuStrip==nil)){
    CGFloat lights=NSMaxX([self _controlsOverlayFrame]);

    // the items start after a shown title
    if([window titleVisibility]!=NSWindowTitleHidden && [[window title] length]>0){
     NSFont *font=[NSFont titleBarFontOfSize:PDThemeMetric(@"windowTitleFontSize")];

     lights=MAX(lights,[self _pdUnifiedTitleX]+ceil([[window title] sizeWithAttributes:@{ NSFontAttributeName : font }].width)+12);
    }

    // the close button of a bar with a button at each end keeps its room on the right
    toolbarFrame=NSMakeRect(lights,top-chrome,NSWidth([self bounds])-lights-(_pdEdgeControls() ? NSWidth([self _controlsOverlayFrame]) : 0),chrome);
   }
   else if(toolbarView!=nil)
    toolbarFrame=NSMakeRect(0,fullSize ? top-chrome : NSMaxY(contentFrame)-(chrome-title),NSWidth([self bounds]),chrome-title);

   [toolbarView setFrame:toolbarFrame];
   [toolbarView layoutViews];

   contentFrame.size.height-=[window _pdToolbarConsumedHeight];
   if(!fullSize)
    contentFrame.size.height-=[window _pdBottomAccessoryHeight];
   // the content view hears of the resize as any subview does, so a view that lays itself out in -resizeWithOldSuperviewSize:
   // follows the window, the old size handed to it is the one that grows it by exactly what its frame changes
   NSSize contentOld=[contentView frame].size;

   if(contentView!=nil && !NSEqualSizes(contentOld,contentFrame.size))
    [contentView resizeWithOldSuperviewSize:NSMakeSize(NSWidth([self bounds])-(NSWidth(contentFrame)-contentOld.width),NSHeight([self bounds])-(NSHeight(contentFrame)-contentOld.height))];
   [contentView setFrame:contentFrame];
   for(NSView *view in others)
    [view resizeWithOldSuperviewSize:oldSize];
   BOOL fullScreen = ([[self window] styleMask] & NSFullScreenWindowMask) != 0;
   [(NSThemeFrameControls *)_controlsView setFullScreen:fullScreen];
   [_pdSeparatorView setHidden:fullScreen];
   [self _pdPlaceButtons];
   [[self window] _layoutTitlebarAccessories];
}

-(void)mouseDown:(NSEvent *)event {
    CGFloat top, left, right, bottom;
    CGNativeBorderFrameWidthsForStyle([[self window] styleMask], &top, &left, &bottom, &right);
    // a taller title bar, or one with the buttons moved down, is a title bar all the way
    top = MAX(top, [self _titlebarHeight]);
    NSPoint pos = [event locationInWindow];

    // no title bar or buttons in full screen
    if([[self window] styleMask] & NSFullScreenWindowMask)
        return;
    if([[self window] _resizeEdgesAtPoint:pos] != 0) {
        [[self window] requestResize:event];
        return;
    }

    if(pos.y > (NSMaxY(_frame) - top) && [event clickCount] == 2)
        [self _titlebarDoubleClicked];
    else if(pos.y > (NSMaxY(_frame) - top)) // in titlebar?
        [[self window] requestMove:event];
    else if([[self window] isMovableByWindowBackground])
        [[self window] requestMove:event];
}

// the private frame view methods macOS has and apps such as Firefox override to draw their own title bars
-(CGFloat)_titlebarHeight {
    return [self _titleHeight];
}

// the bottom left corner of the close button, centred in the title bar's height, in the window's coordinates
-(NSPoint)_closeButtonOrigin {
    return NSMakePoint([self _minXTitlebarWidgetInset],
        _frame.size.height - [self _titlebarHeight] / 2 - CONTROL_DIAMETER / 2 - BUTTON_PAD_Y);
}

-(CGFloat)_minXTitlebarWidgetInset {
    return CONTROL_INSET - BUTTON_PAD_X;
}

// the three buttons where the frame last laid them out, an empty rect for one the layout leaves out
-(NSRect)_pdButtonRect:(int)which {
    [self _layoutControls];
    return which == 0 ? _closeButtonRect : which == 1 ? _miniButtonRect : _zoomButtonRect;
}

-(void)_tileTitlebarAndRedisplay:(BOOL)redisplay {
    [self _pdPlaceButtons];
    if(redisplay)
        [self setNeedsDisplay:YES];
}

// AppleActionOnDoubleClick is Maximize (zoom, the default), Fill, Minimize or None
-(NSString *)_doubleClickAction {
    NSString *action = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleActionOnDoubleClick"];

    if(action == nil && [[NSUserDefaults standardUserDefaults] objectForKey:@"AppleMiniaturizeOnDoubleClick"] != nil)
        action = [[NSUserDefaults standardUserDefaults] boolForKey:@"AppleMiniaturizeOnDoubleClick"] ? @"Minimize" : @"Maximize";
    return action ?: @"Maximize";
}

-(BOOL)_shouldZoomOnDoubleClick {
    return [[self _doubleClickAction] isEqualToString:@"Maximize"];
}

-(BOOL)_shouldFillOnDoubleClick {
    return [[self _doubleClickAction] isEqualToString:@"Fill"];
}

-(BOOL)_shouldMiniaturizeOnDoubleClick {
    return [[self _doubleClickAction] isEqualToString:@"Minimize"];
}

// fills the screen's visible area without entering full screen
-(void)_zoomFill:(id)sender {
    NSWindow *window = [self window];
    NSScreen *screen = [window screen] ?: [NSScreen mainScreen];

    if(screen != nil)
        [window setFrame:[screen visibleFrame] display:YES animate:NO];
}

-(void)_titlebarDoubleClicked {
    NSWindow *window = [self window];

    if([self _shouldFillOnDoubleClick] && ([window styleMask] & NSResizableWindowMask))
        [self _zoomFill:self];
    else if([self _shouldZoomOnDoubleClick] && ([window styleMask] & NSResizableWindowMask))
        [window performZoom:self];
    else if([self _shouldMiniaturizeOnDoubleClick] && ([window styleMask] & NSMiniaturizableWindowMask))
        [window performMiniaturize:self];
}

@end

@implementation NSThemeWindowButton

-initWithKind:(NSUInteger)kind styleMask:(NSUInteger)styleMask {
   self = [super initWithFrame:NSZeroRect];
   _pdKind = kind;
   _pdStyleMask = styleMask;
   [self setTitle:@""];
   [self setBordered:NO];
   [self setButtonType:NSMomentaryChangeButton];
   [self setTarget:self];
   [self setAction:@selector(_pdPressed:)];
   return self;
}

-(BOOL)isOpaque {
   return NO;
}

// a click on an inactive window's light acts at once, as on macOS
-(BOOL)acceptsFirstMouse:(NSEvent *)event {
   return YES;
}

-(BOOL)acceptsFirstResponder {
   return NO;
}

-(BOOL)isFlipped {
   return NO;
}

-(void)setFrameOrigin:(NSPoint)origin {
   [super setFrameOrigin:origin];
   [self setNeedsDisplay:YES];
}

-(NSThemeFrame *)_pdThemeFrame {
   NSView *view = [self superview];

   while(view != nil && ![view isKindOfClass:[NSThemeFrame class]])
      view = [view superview];
   if(view == nil && [[[self window] _backgroundView] isKindOfClass:[NSThemeFrame class]])
      view = [[self window] _backgroundView];
   return (NSThemeFrame *)view;
}

-(void)drawRect:(NSRect)rect {
   O2Context *context = [[[self window] graphicsContext] graphicsPort];
   NSThemeFrame *frame = [self _pdThemeFrame];
   NSRect light = NSInsetRect([self bounds], BUTTON_PAD_X, BUTTON_PAD_Y);

   if(context == NULL)
      return;
   if(frame != nil)
      [frame _pdDrawButtonKind:_pdKind inRect:light context:context];
   else
      _pdDrawLight(context, _pdKind, light, _pdStyleMask, YES, NO, [[self effectiveAppearance] _isDark]);
}

-(void)_pdPressed:(id)sender {
   NSWindow *window = [self window];
   NSUInteger needs[3] = { NSClosableWindowMask, NSMiniaturizableWindowMask, NSResizableWindowMask };

   if(window == nil || _pdKind > 2 || !([window styleMask] & needs[_pdKind]))
      return;
   if(_pdKind == 0)
      [window performClose:self];
   else if(_pdKind == 1)
      [window performMiniaturize:self];
   else
      [window performZoom:self];
}

@end
