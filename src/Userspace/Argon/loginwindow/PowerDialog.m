// PowerDialog - asks before the machine goes down and counts down to it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Usage (loginwindow only): PowerDialog shutdown|restart SECONDS
// The word names what happens when nobody answers. The answer goes to descriptor 3 as one letter: s shut down,
// r restart, c cancel. Before that a t goes out about once a second, but only while the compositor answers on
// descriptor 5, so a frozen screen does not look like a person who has not decided yet (PowerAsk.m)

#import <AppKit/AppKit.h>
#import "LoginStyle.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <unistd.h>

#define WIDTH 460.
#define PAD 26.
#define BUTTON_H 38.
#define GAP 12.
// room around the panel for its shadow, the window has none of its own
#define MARGIN 24.

static BOOL dark, contrast;
static NSColor *accent;

static NSColor *ink(void)
{
    if (contrast)
        return dark ? [NSColor whiteColor] : [NSColor blackColor];
    return dark ? LWRGBA(0xee, 0xee, 0xee, 1) : LWRGBA(0x1b, 0x1b, 0x1b, 1);
}

static NSColor *paper(void)
{
    if (contrast)
        return dark ? [NSColor blackColor] : [NSColor whiteColor];
    return dark ? LWRGBA(44, 44, 46, 1) : LWRGBA(250, 247, 245, 1);
}

static void answer(char letter)
{
    (void)!write(3, &letter, 1);
    _exit(0);
}

@interface PowerWindow : NSWindow
@end

@implementation PowerWindow
- (BOOL)canBecomeKeyWindow
{
    return YES;
}

- (BOOL)canBecomeMainWindow
{
    return YES;
}
@end

// a button that says its letter, the filled one is what happens without an answer
@interface PowerButton : NSButton {
@public
    char _letter;
    BOOL _primary, _held;
    NSArray *_row;
}
@end

@implementation PowerButton

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)isOpaque
{
    return NO;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

- (BOOL)becomeFirstResponder
{
    [[self superview] setNeedsDisplay:YES];
    return YES;
}

- (BOOL)resignFirstResponder
{
    [[self superview] setNeedsDisplay:YES];
    return YES;
}

- (void)drawRect:(NSRect)dirty
{
    // the ring stands off the button, so it shows on a filled one too
    NSRect b = NSInsetRect([self bounds], 5, 5);
    NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:b xRadius:NSHeight(b) / 2 yRadius:NSHeight(b) / 2];
    NSColor *text = _primary ? (contrast ? paper() : [NSColor whiteColor]) : ink();

    if (_primary)
        [contrast ? ink() : accent setFill];
    else
        [contrast ? paper() : dark ? LWWhite(.14) : LWRGBA(0, 0, 0, .07) setFill];
    [shape fill];
    if (_held) {
        [contrast ? paper() : LWRGBA(0, 0, 0, .2) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(b, 4, 4) xRadius:NSHeight(b) / 2 - 4 yRadius:NSHeight(b) / 2 - 4] fill];
        if (contrast)
            text = ink();
    }
    if (!_primary) {
        [contrast ? ink() : dark ? LWWhite(.3) : LWRGBA(0, 0, 0, .28) setStroke];
        [shape setLineWidth:contrast ? 2 : 1];
        [shape stroke];
    }
    if ([[self window] firstResponder] == self) {
        NSRect r = NSInsetRect([self bounds], 1.5, 1.5);
        NSBezierPath *ring = [NSBezierPath bezierPathWithRoundedRect:r xRadius:NSHeight(r) / 2 yRadius:NSHeight(r) / 2];

        [contrast ? ink() : accent setStroke];
        [ring setLineWidth:3];
        [ring stroke];
    }
    NSDictionary *a = @{ NSFontAttributeName: LWFont(@"Inter-Medium", 15), NSForegroundColorAttributeName: text };
    NSSize s = [[self title] sizeWithAttributes:a];
    [[self title] drawAtPoint:NSMakePoint(floor(NSMidX(b) - s.width / 2), floor(NSMidY(b) - s.height / 2)) withAttributes:a];
}

- (void)mouseDown:(NSEvent *)event
{
    [[self window] makeFirstResponder:self];
    _held = YES;
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent *)event
{
    BOOL in = NSPointInRect([self convertPoint:[event locationInWindow] fromView:nil], [self bounds]);

    if (in != _held) {
        _held = in;
        [self setNeedsDisplay:YES];
    }
}

- (void)mouseUp:(NSEvent *)event
{
    if (_held)
        answer(_letter);
}

- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event charactersIgnoringModifiers];
    unichar c = [chars length] ? [chars characterAtIndex:0] : 0;
    NSUInteger i = [_row indexOfObject:self], n = [_row count];
    BOOL back = c == NSBackTabCharacter || c == NSLeftArrowFunctionKey || (c == '\t' && ([event modifierFlags] & NSShiftKeyMask));

    if ([event isARepeat] && c != '\t' && c != NSBackTabCharacter)
        return;
    // Escape and Command-period cancel. Return and Space take the button with the ring, at first the filled one
    if (c == 27 || (c == '.' && ([event modifierFlags] & NSCommandKeyMask)))
        answer('c');
    else if (c == '\r' || c == 3 || c == ' ')
        answer(_letter);
    else if (back || c == '\t' || c == NSRightArrowFunctionKey)
        [[self window] makeFirstResponder:_row[(i + (back ? n - 1 : 1)) % n]];
}

@end

@interface PowerView : NSView {
@public
    NSString *_title, *_hint;
    BOOL _restart, _waiting;
    int _left, _lost;
    NSTimeInterval _end;
    char _echo[64];
    size_t _have;
}
@end

@implementation PowerView

- (BOOL)isFlipped
{
    return YES;
}

- (NSString *)countdown
{
    if (_restart)
        return _left == 1 ? NSLocalizedString(@"It restarts by itself in 1 second.", @"") :
            [NSString stringWithFormat:NSLocalizedString(@"It restarts by itself in %d seconds.", @""), _left];
    return _left == 1 ? NSLocalizedString(@"It shuts down by itself in 1 second.", @"") :
        [NSString stringWithFormat:NSLocalizedString(@"It shuts down by itself in %d seconds.", @""), _left];
}

- (NSString *)accessibilityLabel
{
    return [NSString stringWithFormat:@"%@ %@ %@", _title, [self countdown], _hint];
}

- (void)drawRect:(NSRect)dirty
{
    NSRect panel = NSInsetRect([self bounds], MARGIN, MARGIN);
    NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:panel xRadius:16 yRadius:16];
    CGFloat x = MARGIN + PAD, y = MARGIN + PAD;

    [[NSColor clearColor] set];
    NSRectFillUsingOperation([self bounds], NSCompositeCopy);
    [NSGraphicsContext saveGraphicsState];
    NSShadow *shadow = [[[NSShadow alloc] init] autorelease];
    [shadow setShadowOffset:NSMakeSize(0, -6)];
    [shadow setShadowBlurRadius:20];
    [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:.4]];
    [shadow set];
    [paper() setFill];
    [shape fill];
    [NSGraphicsContext restoreGraphicsState];
    [contrast ? ink() : dark ? LWWhite(.18) : LWRGBA(0, 0, 0, .18) setStroke];
    [shape setLineWidth:contrast ? 3 : 1];
    [shape stroke];

    [_title drawAtPoint:NSMakePoint(x, y) withAttributes:@{ NSFontAttributeName: LWFont(@"Inter-SemiBold", 19), NSForegroundColorAttributeName: ink() }];
    y += 38;
    NSDictionary *a = @{ NSFontAttributeName: LWFont(@"Inter-Regular", 15), NSForegroundColorAttributeName: ink() };
    [[self countdown] drawAtPoint:NSMakePoint(x, y) withAttributes:a];
    y += 24;
    [_hint drawAtPoint:NSMakePoint(x, y) withAttributes:a];
}

// wl_display.sync on a connection of its own: object 1, request 0, the new id 2. The compositor answers with the
// callback's done and frees the id again, two messages of 12 bytes
- (void)askCompositor
{
    uint32_t sync[3] = { 1, 12 << 16, 2 };

    _have = 0;
    _waiting = write(5, sync, sizeof(sync)) == (ssize_t)sizeof(sync);
}

- (void)tick:(NSTimer *)timer
{
    int left = (int)ceil(_end - [[NSProcessInfo processInfo] systemUptime]);

    if (_waiting) {
        ssize_t n = read(5, _echo + _have, sizeof(_echo) - _have);

        if (n > 0)
            _have += (size_t)n;
        if (_have >= 24) {
            (void)!write(3, "t", 1);
            [self askCompositor];
        }
    }
    if (left <= 0)
        answer(_restart ? 'r' : 's');
    // another program's window on this level took the keyboard and may cover the question, so it comes up again
    _lost = [[self window] isKeyWindow] ? 0 : _lost + 1;
    if (_lost >= 3) {
        _lost = 0;
        [[self window] orderOut:nil];
        [[self window] makeKeyAndOrderFront:nil];
    }
    if (left != _left) {
        _left = left;
        [self setNeedsDisplay:YES];
    }
}

@end

int main(int argc, char *argv[])
{
    ptrace(PT_DENY_ATTACH, 0, 0, 0);
    if (argc != 3 || atoi(argv[2]) <= 0)
        return 1;
    @autoreleasepool {
        BOOL restart = strcmp(argv[1], "restart") == 0;
        const char *number = getenv("PDPOWER_ACCENT");
        CGFloat h = PAD + 38 + 24 + 24 + 20 + BUTTON_H + 10 + PAD - 5;

        dark = getenv("PDPOWER_DARK") != NULL && atoi(getenv("PDPOWER_DARK"));
        contrast = getenv("PDPOWER_CONTRAST") != NULL && atoi(getenv("PDPOWER_CONTRAST"));
        fcntl(5, F_SETFL, O_NONBLOCK);
        [NSApplication sharedApplication];
        accent = [LWAccentColor(number ? @(atoi(number)) : nil) retain];

        PowerView *view = [[PowerView alloc] initWithFrame:NSMakeRect(0, 0, WIDTH + 2 * MARGIN, h + 2 * MARGIN)];
        view->_restart = restart;
        view->_title = [(restart ? NSLocalizedString(@"Restart this computer now?", @"") :
                         NSLocalizedString(@"Shut down this computer now?", @"")) retain];
        view->_hint = [NSLocalizedString(@"Pressing the power button shuts it down at once.", @"") retain];
        view->_left = atoi(argv[2]);
        view->_end = [[NSProcessInfo processInfo] systemUptime] + view->_left;

        // the filled one last, where it sits in the other dialogs
        NSArray *titles = @[ restart ? NSLocalizedString(@"Shut Down", @"") : NSLocalizedString(@"Restart", @""),
                             NSLocalizedString(@"Cancel", @""),
                             restart ? NSLocalizedString(@"Restart", @"") : NSLocalizedString(@"Shut Down", @"") ];
        const char letters[] = { restart ? 's' : 'r', 'c', restart ? 'r' : 's' };
        NSMutableArray *row = [[NSMutableArray alloc] init];
        CGFloat w = (WIDTH - 2 * PAD - 2 * GAP) / 3;
        for (int i = 0; i < 3; i++) {
            // five points around each for the ring
            PowerButton *b = [[PowerButton alloc] initWithFrame:NSMakeRect(MARGIN + PAD + i * (w + GAP) - 5, MARGIN + PAD + 38 + 24 + 24 + 20 - 5, w + 10, BUTTON_H + 10)];

            [b setTitle:titles[i]];
            b->_letter = letters[i];
            b->_primary = i == 2;
            b->_row = row;
            [row addObject:b];
            [view addSubview:b];
        }

        NSScreen *screen = [NSScreen mainScreen] ?: [[NSScreen screens] firstObject];
        NSRect frame = [view frame], area = screen ? [screen frame] : NSMakeRect(0, 0, 1024, 768);
        frame.origin = NSMakePoint(floor(NSMidX(area) - NSWidth(frame) / 2), floor(NSMidY(area) - NSHeight(frame) / 2));
        PowerWindow *window = [[PowerWindow alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask
                                                               backing:NSBackingStoreBuffered defer:NO];
        [window setOpaque:NO];
        [window setBackgroundColor:[NSColor clearColor]];
        [window setHasShadow:NO];
        // above every window, and the compositor gives this level the keyboard alone
        [window setLevel:NSScreenSaverWindowLevel];
        [window setContentView:view];
        [NSApp activateIgnoringOtherApps:YES];
        [window makeKeyAndOrderFront:nil];
        [window makeFirstResponder:[row lastObject]];

        [view askCompositor];
        [NSTimer scheduledTimerWithTimeInterval:.25 target:view selector:@selector(tick:) userInfo:nil repeats:YES];
        [NSApp run];
    }
    return 1;
}
