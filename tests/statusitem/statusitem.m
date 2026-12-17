// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// statusitem: puts two NSStatusItems in the menu bar, a template image with a menu and a title that sends an action
// every action is logged to /tmp/statusitem.log so a test can check the click reached the app
#import <AppKit/AppKit.h>
#include <math.h>
#include <stdio.h>

static void logLine(NSString *line)
{
    FILE *f = fopen("/tmp/statusitem.log", "a");

    printf("statusitem: %s\n", [line UTF8String]);
    fflush(stdout);
    if (f != NULL) {
        fprintf(f, "%s\n", [line UTF8String]);
        fclose(f);
    }
}

// a black ring with a dot, 18x18 points at 2x, alpha only, as template images are drawn
static NSImage *ringImage(void)
{
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:36 pixelsHigh:36 bitsPerSample:8
        samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:36 * 4 bitsPerPixel:32] autorelease];
    unsigned char *p = [rep bitmapData];
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(18, 18)] autorelease];

    for (int y = 0; y < 36; y++) {
        for (int x = 0; x < 36; x++) {
            double d = hypot(x + 0.5 - 18, y + 0.5 - 18);
            double ring = 1 - fmin(1, fabs(d - 13) / 2.5), dot = d < 5 ? 1 : d < 6 ? 6 - d : 0;
            unsigned char a = (unsigned char)(255 * fmax(fmax(ring, 0), dot));

            p[(y * 36 + x) * 4 + 0] = p[(y * 36 + x) * 4 + 1] = p[(y * 36 + x) * 4 + 2] = 0;
            p[(y * 36 + x) * 4 + 3] = a;
        }
    }
    [rep setSize:NSMakeSize(18, 18)];
    [image addRepresentation:rep];
    [image setTemplate:YES];
    return image;
}

@interface Controller : NSObject <NSMenuDelegate> {
@public
    NSStatusItem *_ring, *_title;
    NSMenuItem *_toggle, *_opened;
    int _count;
}
@end

@implementation Controller

- (void)hello:(id)sender
{
    logLine(@"hello picked");
}

- (void)toggle:(id)sender
{
    [_toggle setState:[_toggle state] == NSOnState ? NSOffState : NSOnState];
    logLine([NSString stringWithFormat:@"toggle now %ld", (long)[_toggle state]]);
}

- (void)nested:(id)sender
{
    logLine([NSString stringWithFormat:@"submenu picked %@", [sender title]]);
}

- (void)titleClicked:(id)sender
{
    static int clicks;

    logLine([NSString stringWithFormat:@"title item clicked, sender %@", [sender class]]);
    [_title setTitle:[NSString stringWithFormat:@"Clicked %d", ++clicks]];
}

- (void)quit:(id)sender
{
    logLine(@"quit picked");
    [NSApp terminate:nil];
}

// the menu bar asks for the menu as it opens, so this count shows it did
- (void)menuNeedsUpdate:(NSMenu *)menu
{
    [_opened setTitle:[NSString stringWithFormat:@"Opened %d times", ++_count]];
}

@end

int main(void)
{
    @autoreleasepool {
        Controller *c = [[Controller alloc] init];
        NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Status"];
        NSMenu *sub = [[NSMenu alloc] initWithTitle:@"More"];
        NSMenuItem *more;

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];

        [[menu addItemWithTitle:@"Say Hello" action:@selector(hello:) keyEquivalent:@""] setTarget:c];
        c->_toggle = [menu addItemWithTitle:@"Toggle" action:@selector(toggle:) keyEquivalent:@""];
        [c->_toggle setTarget:c];
        c->_opened = [menu addItemWithTitle:@"Opened 0 times" action:NULL keyEquivalent:@""];
        [c->_opened setEnabled:NO];
        [[sub addItemWithTitle:@"First" action:@selector(nested:) keyEquivalent:@""] setTarget:c];
        [[sub addItemWithTitle:@"Second" action:@selector(nested:) keyEquivalent:@""] setTarget:c];
        more = [menu addItemWithTitle:@"More" action:NULL keyEquivalent:@""];
        [more setSubmenu:sub];
        [menu addItem:[NSMenuItem separatorItem]];
        [[menu addItemWithTitle:@"Quit Status Test" action:@selector(quit:) keyEquivalent:@""] setTarget:c];
        [menu setDelegate:c];
        [menu setAutoenablesItems:NO];

        c->_ring = [[[NSStatusBar systemStatusBar] statusItemWithLength:NSSquareStatusItemLength] retain];
        [[c->_ring button] setImage:ringImage()];
        [[c->_ring button] setToolTip:@"Status test"];
        [c->_ring setMenu:menu];

        c->_title = [[[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength] retain];
        [[c->_title button] setTitle:@"Test"];
        [[c->_title button] setTarget:c];
        [[c->_title button] setAction:@selector(titleClicked:)];

        logLine(@"started");
        [NSApp run];
    }
    return 0;
}
