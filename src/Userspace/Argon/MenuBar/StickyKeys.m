// StickyKeys.m - shows which modifier keys sticky keys hold down, in the corner under the menu bar
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import "MenuBarView.h"
#import "StickyKeys.h"
#include <dispatch/dispatch.h>

// libSystem exports notify(3), the sdk ships no header
uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
uint32_t notify_get_state(int token, uint64_t *state64);

#define KEY 40
#define GAP 6

// two bits each for control, option, shift and command: 1 waits for the next key, 2 stays down
static uint64_t held;

@interface StickyKeysView : NSView
@end

@implementation StickyKeysView

- (void)drawRect:(NSRect)dirty
{
    static NSString *const glyphs[] = { @"\u2303", @"\u2325", @"\u21e7", @"\u2318" };
    CGFloat x = 0;

    [[NSColor clearColor] setFill];
    NSRectFill([self bounds]);
    for (unsigned i = 0; i < 4; i++) {
        unsigned mode = held >> (2 * i) & 3;
        NSDictionary *attributes = @{ NSFontAttributeName: [NSFont systemFontOfSize:22], NSForegroundColorAttributeName: [NSColor whiteColor] };
        NSSize size = [glyphs[i] sizeWithAttributes:attributes];

        if (mode == 0)
            continue;
        [[NSColor colorWithCalibratedWhite:0.12 alpha:1] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x, 0, KEY, KEY) xRadius:8 yRadius:8] fill];
        [glyphs[i] drawAtPoint:NSMakePoint(x + floor((KEY - size.width) / 2), floor((KEY - size.height) / 2) + 2) withAttributes:attributes];
        // one that stays down is underlined
        if (mode == 2) {
            [[NSColor whiteColor] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x + 10, 5, KEY - 20, 3) xRadius:1.5 yRadius:1.5] fill];
        }
        x += KEY + GAP;
    }
}

@end

static void show(void)
{
    static NSWindow *window;
    NSRect screen = [[NSScreen mainScreen] frame];
    unsigned count = 0;

    for (unsigned i = 0; i < 4; i++)
        count += (held >> (2 * i) & 3) != 0;
    if (count == 0) {
        [window orderOut:nil];
        return;
    }
    if (window == nil) {
        window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, KEY, KEY) styleMask:NSBorderlessWindowMask
                                               backing:NSBackingStoreBuffered defer:NO];
        [window setLevel:NSPopUpMenuWindowLevel];
        [window setOpaque:NO];
        [window setBackgroundColor:[NSColor clearColor]];
        [window setIgnoresMouseEvents:YES];
        [window setContentView:[[[StickyKeysView alloc] initWithFrame:NSMakeRect(0, 0, KEY, KEY)] autorelease]];
    }

    CGFloat width = count * (KEY + GAP) - GAP;

    [window setFrame:NSMakeRect(NSMaxX(screen) - width - 12, NSMaxY(screen) - MenuBarHeight - KEY - 12, width, KEY) display:NO];
    [[window contentView] setFrame:NSMakeRect(0, 0, width, KEY)];
    [[window contentView] setNeedsDisplay:YES];
    [window orderFront:nil];
    [window display];
}

void PDWatchStickyKeys(void)
{
    int token;

    notify_register_dispatch("org.puredarwin.WindowServer.stickykeys", &token, dispatch_get_main_queue(), ^(int t) {
        uint64_t now = 0;

        if (notify_get_state(t, &now) != 0 || now == held)
            return;
        held = now;
        show();
    });
}
