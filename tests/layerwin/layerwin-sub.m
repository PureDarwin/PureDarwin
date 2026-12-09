// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// a window with a Wayland subsurface that shows a layer tree rendered by the ES renderer, presented as a dma-buf through a frame presenter
// the way CAContext presents a layer to the compositor
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <QuartzCore/CALayerContext.h>
#include <dlfcn.h>
#include <stdint.h>

int main(int argc, char **argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(300, 300, 320, 240)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
        [window setTitle:@"Subsurface"];
        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];

        void *(*createSub)(int, int, int, void **) = dlsym(RTLD_DEFAULT, "_windowServerCreateSubsurface");
        void *(*createPresenter)(void *) = dlsym(RTLD_DEFAULT, "_windowServerCreateFramePresenter");
        int (*present)(void *, int, int, int, int, uint32_t, uint64_t, uint64_t) = dlsym(RTLD_DEFAULT, "_windowServerPresentFrameDMABuf");
        int (*idle)(void *, uint64_t) = dlsym(RTLD_DEFAULT, "_windowServerFrameDMABufIdle");
        void *subsurface = NULL;
        void *surface = createSub ? createSub((int)[window windowNumber], 40, 60, &subsurface) : NULL;
        void *presenter = surface ? createPresenter(surface) : NULL;

        fprintf(stderr, "LAYERSUB surface %p presenter %p\n", surface, presenter);
        CALayer *root = [CALayer layer];
        root.frame = CGRectMake(0, 0, 160, 120);
        root.backgroundColor = CGColorCreateGenericRGB(0.1, 0.5, 0.2, 1);
        CALayer *tile = [CALayer layer];
        tile.frame = CGRectMake(20, 20, 60, 60);
        tile.cornerRadius = 10;
        tile.backgroundColor = CGColorCreateGenericRGB(1, 0.3, 0, 1);
        [root addSublayer:tile];
        CALayerContext *context = [[CALayerContext alloc] initWithFrame:CGRectMake(0, 0, 160, 120)];
        [context setLayer:root];

        __block int step = 0;
        [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *timer) {
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            tile.frame = CGRectMake(20 + (step % 4) * 20, 20, 60, 60);
            [CATransaction commit];
            [context render];
            int fd, stride;
            unsigned fourcc;
            unsigned long long modifier, bufferID;
            int ok = presenter && [context exportFrameFD:&fd stride:&stride fourcc:&fourcc modifier:&modifier bufferID:&bufferID] &&
                present(presenter, fd, 160, 120, stride, fourcc, modifier, bufferID);

            if (ok)
                [context advanceFrameWithIdle:^BOOL(unsigned long long id) { return idle(presenter, id) != 0; }];
            fprintf(stderr, "LAYERSUB step %d presented %d\n", step++, ok);
        }];
        [NSApp run];
    }
    return 0;
}
