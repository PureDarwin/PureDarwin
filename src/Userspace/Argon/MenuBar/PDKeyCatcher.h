// PDKeyCatcher.h - takes the keyboard while the menu bar or the Dock is worked with keys
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Both are on levels that never get the keyboard. A modal panel does while it is up, and the compositor gives the
// keyboard back to the window that had it, so this is one of a single clear point. Included by one file of a program

#import <AppKit/AppKit.h>

@protocol PDKeyCatching
- (void)catchKey:(NSEvent *)event;
// a click elsewhere took the keyboard
- (void)keysLost;
@end

@interface PDKeyCatcher : NSPanel {
    id<PDKeyCatching> _target;
    BOOL _up;
}
- (id)initWithTarget:(id<PDKeyCatching>)target;
- (BOOL)isUp;
- (void)begin;
- (void)end;
@end

@implementation PDKeyCatcher

- (id)initWithTarget:(id<PDKeyCatching>)target
{
    self = [super initWithContentRect:NSMakeRect(0, 0, 1, 1) styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    _target = target;
    [self setLevel:NSModalPanelWindowLevel];
    [self setOpaque:NO];
    [self setBackgroundColor:[NSColor clearColor]];
    [self setIgnoresMouseEvents:YES];
    return self;
}

- (BOOL)canBecomeKeyWindow
{
    return YES;
}

- (BOOL)isUp
{
    return _up;
}

- (void)begin
{
    _up = YES;
    [self makeKeyAndOrderFront:nil];
    [self display];
}

- (void)end
{
    _up = NO;
    [self orderOut:nil];
}

- (void)sendEvent:(NSEvent *)event
{
    if ([event type] == NSKeyDown)
        [_target catchKey:event];
    else if ([event type] != NSKeyUp)
        [super sendEvent:event];
}

- (void)resignKeyWindow
{
    [super resignKeyWindow];
    if (_up)
        [_target keysLost];
}

@end
