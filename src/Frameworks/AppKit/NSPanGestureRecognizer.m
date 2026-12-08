/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSPanGestureRecognizer.h>
#import <AppKit/NSView.h>
#import <AppKit/NSEvent.h>

@implementation NSPanGestureRecognizer

@synthesize buttonMask = _buttonMask;

- (instancetype)initWithTarget:(id)target action:(SEL)action {
    if ((self = [super initWithTarget:target action:action]) != nil)
        _buttonMask = 1;
    return self;
}

- (void)reset {
    _down = NO;
    _velocity = NSZeroPoint;
}

- (void)mouseDown:(NSEvent *)event {
    [super mouseDown:event];
    _down = YES;
    _start = _last = [event locationInWindow];
    _lastTime = [event timestamp];
}

// it begins with the first drag and changes with each one after
- (void)mouseDragged:(NSEvent *)event {
    NSPoint p = [event locationInWindow];
    NSTimeInterval dt = [event timestamp] - _lastTime;

    [super mouseDragged:event];
    if (!_down)
        return;
    if (dt > 0)
        _velocity = NSMakePoint((p.x - _last.x) / dt, (p.y - _last.y) / dt);
    _last = p;
    _lastTime = [event timestamp];
    [self setState:[self state] == NSGestureRecognizerStatePossible ? NSGestureRecognizerStateBegan : NSGestureRecognizerStateChanged];
}

- (void)mouseUp:(NSEvent *)event {
    BOOL panning = [self state] == NSGestureRecognizerStateBegan || [self state] == NSGestureRecognizerStateChanged;

    [super mouseUp:event];
    _down = NO;
    [self setState:panning ? NSGestureRecognizerStateEnded : NSGestureRecognizerStateFailed];
}

// window points turned into the view's space, as a distance
- (NSPoint)translationInView:(NSView *)view {
    NSPoint a = view ? [view convertPoint:_start fromView:nil] : _start;
    NSPoint b = view ? [view convertPoint:_last fromView:nil] : _last;

    return NSMakePoint(b.x - a.x, b.y - a.y);
}

- (void)setTranslation:(NSPoint)translation inView:(NSView *)view {
    NSPoint last = view ? [view convertPoint:_last fromView:nil] : _last;
    NSPoint start = NSMakePoint(last.x - translation.x, last.y - translation.y);

    _start = view ? [view convertPoint:start toView:nil] : start;
}

- (NSPoint)velocityInView:(NSView *)view {
    return _velocity;
}

@end
