// layerwin-root.m - a CAContext whose root has zero bounds and sized sublayers, the way Chromium draws, shown by a CALayerHost
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <QuartzCore/CAContext.h>

int main(int argc, char **argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 320, 240)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
        [window setTitle:@"Zero root"];

        // the drawing side: a root never sized, its content in sublayers
        CALayer *root = [CALayer layer];
        CALayer *content = [CALayer layer];
        content.frame = CGRectMake(0, 0, 240, 160);
        content.backgroundColor = CGColorCreateGenericRGB(0.1, 0.3, 0.8, 1);
        [root addSublayer:content];
        CALayer *tile = [CALayer layer];
        tile.frame = CGRectMake(20, 20, 60, 60);
        tile.backgroundColor = CGColorCreateGenericRGB(1, 0.5, 0, 1);
        [content addSublayer:tile];
        CAContext *context = [CAContext remoteContext];
        [context setLayer:root];
        fprintf(stderr, "LAYERROOT root %gx%g context %u\n", root.bounds.size.width, root.bounds.size.height, [context contextId]);

        // the showing side: a layer-hosting view with the context's host in it
        NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 320, 240)];
        CALayer *hostRoot = [CALayer layer];
        hostRoot.backgroundColor = CGColorCreateGenericRGB(0.2, 0.2, 0.2, 1);
        [view setLayer:hostRoot];
        [view setWantsLayer:YES];
        [window setContentView:view];
        CALayerHost *host = [CALayerHost layer];
        host.frame = CGRectMake(40, 40, 240, 160);
        [hostRoot addSublayer:host];
        [host setContextId:[context contextId]];
        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];

        // the tile moves, so later frames show too
        __block int step = 0;
        [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) {
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            tile.frame = CGRectMake(20 + (step % 4) * 40, 20 + (step % 2) * 60, 60, 60);
            [CATransaction commit];
            fprintf(stderr, "LAYERROOT step %d\n", step++);
        }];
        [NSApp run];
    }
    return 0;
}
