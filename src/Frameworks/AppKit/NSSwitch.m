/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSSwitch.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSEvent.h>
#import <AppKit/PDControlDrawing.h>

@implementation NSSwitch

// 38 by 22 points, the size macOS gives a regular switch
- (NSSize)intrinsicContentSize {
    return NSMakeSize(38, 22);
}

- (NSControlStateValue)state {
    return _switchState;
}

- (void)setState:(NSControlStateValue)state {
    _switchState = state == NSControlStateValueOff ? NSControlStateValueOff : NSControlStateValueOn;
    [self setNeedsDisplay:YES];
}

- (NSInteger)integerValue {
    return _switchState;
}

- (void)setIntegerValue:(NSInteger)value {
    [self setState:value];
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event {
    return YES;
}

- (void)mouseDown:(NSEvent *)event {
    if (![self isEnabled])
        return;
    [self setState:_switchState == NSControlStateValueOn ? NSControlStateValueOff : NSControlStateValueOn];
    [self sendAction:[self action] to:[self target]];
}

- (void)drawRect:(NSRect)dirty {
    NSRect b = [self bounds];
    NSRect track = NSMakeRect(NSMidX(b) - 19, NSMidY(b) - 11, 38, 22);
    BOOL on = _switchState == NSControlStateValueOn;
    NSRect knob = NSMakeRect(on ? NSMaxX(track) - 20 : NSMinX(track) + 2, NSMinY(track) + 2, 18, 18);

    [(on ? [NSColor controlAccentColor] : [NSColor colorWithCalibratedWhite:0.85 alpha:1]) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:track xRadius:11 yRadius:11] fill];
    [[NSColor whiteColor] setFill];
    [[NSBezierPath bezierPathWithOvalInRect:knob] fill];
    PDDrawKeyboardFocus(self);
}

- (void)keyDown:(NSEvent *)event {
    if ([[event charactersIgnoringModifiers] isEqualToString:@" "])
        [self mouseDown:event];
    else
        [self interpretKeyEvents:[NSArray arrayWithObject:event]];
}

@end
