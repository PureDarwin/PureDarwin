// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// buttonmetrics: prints a regular push button's font, title rect and sizes at several frame widths, for comparing with macOS
// with an argument it also opens a window laid out like an updater, a progress line and a Cancel button, and stays up for looking at it
#import <AppKit/AppKit.h>
#include <stdio.h>

int main(int argc, char **argv) {
    NSAutoreleasePool *pool = [NSAutoreleasePool new];
    CGFloat widths[] = { 52, 60, 70, 72, 82, 90 };

    [NSApplication sharedApplication];
    for (int i = 0; i < 6; i++) {
        NSButton *button = [[[NSButton alloc] initWithFrame:NSMakeRect(0, 0, widths[i], 32)] autorelease];
        NSFont *font;
        NSRect title;
        NSSize cell;

        [button setTitle:@"Cancel"];
        [button setBezelStyle:NSRoundedBezelStyle];
        font = [[button cell] font];
        title = [[button cell] titleRectForBounds:[button bounds]];
        cell = [[button cell] cellSize];
        printf("w=%g font=%s %g titleRect=%s cellSize=%gx%g fitting=%gx%g textw=%g\n", widths[i],
               [[font fontName] UTF8String], [font pointSize], [NSStringFromRect(title) UTF8String],
               cell.width, cell.height, [button fittingSize].width, [button fittingSize].height,
               [@"Cancel" sizeWithAttributes:[NSDictionary dictionaryWithObject:font forKey:NSFontAttributeName]].width);
    }
    fflush(stdout);
    if (argc > 1) {
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 300, 420, 150) styleMask:NSTitledWindowMask | NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
        NSView *content = [window contentView];
        NSTextField *label = [NSTextField labelWithString:@"Updating Steam..."];
        NSTextField *status = [NSTextField labelWithString:@"Extracting package..."];
        NSProgressIndicator *bar = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(24, 78, 372, 12)] autorelease];
        NSButton *cancel = [[[NSButton alloc] initWithFrame:NSMakeRect(338, 12, 70, 32)] autorelease];

        [window setTitle:@"Steam"];
        [label setFrameOrigin:NSMakePoint(24, 104)];
        [status setFrameOrigin:NSMakePoint(24, 24)];
        [bar setIndeterminate:NO];
        [bar setDoubleValue:60];
        [cancel setTitle:@"Cancel"];
        [cancel setBezelStyle:NSRoundedBezelStyle];
        [content addSubview:label];
        [content addSubview:status];
        [content addSubview:bar];
        [content addSubview:cancel];
        [window makeKeyAndOrderFront:nil];
        [NSApp run];
    }
    [pool drain];
    return 0;
}
