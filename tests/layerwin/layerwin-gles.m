// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// a layer-backed window: sublayers with rounded corners and opacity, recoloured every second, for the ES compositing path
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

int main(int argc, char **argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(300, 300, 320, 240)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable
            backing:NSBackingStoreBuffered defer:NO];
        [window setTitle:@"Layer Window"];

        NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 320, 240)];
        CALayer *root = [CALayer layer];
        [view setLayer:root];
        [view setWantsLayer:YES];
        [window setContentView:view];

        CALayer *background = [CALayer layer];
        background.frame = CGRectMake(0, 0, 320, 240);
        background.backgroundColor = CGColorCreateGenericRGB(0.1, 0.2, 0.6, 1);
        [root addSublayer:background];

        CALayer *tile = [CALayer layer];
        tile.frame = CGRectMake(40, 40, 120, 120);
        tile.cornerRadius = 20;
        tile.backgroundColor = CGColorCreateGenericRGB(1, 0.3, 0, 1);
        tile.borderWidth = 4;
        tile.borderColor = CGColorCreateGenericRGB(1, 1, 1, 1);
        [root addSublayer:tile];

        CALayer *glass = [CALayer layer];
        glass.frame = CGRectMake(120, 100, 160, 100);
        glass.cornerRadius = 12;
        glass.backgroundColor = CGColorCreateGenericRGB(1, 1, 1, 1);
        glass.opacity = 0.5;
        [root addSublayer:glass];

        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];

        __block int step = 0;
        [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) {
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            tile.backgroundColor = CGColorCreateGenericRGB(step % 2 ? 0 : 1, 0.7, step % 2 ? 1 : 0, 1);
            [CATransaction commit];
            fprintf(stderr, "LAYERWIN step %d\n", step++);
        }];
        [NSApp run];
    }
    return 0;
}
