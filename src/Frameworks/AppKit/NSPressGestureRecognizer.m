/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSPressGestureRecognizer.h>
#import <AppKit/NSEvent.h>
#import <Foundation/NSTimer.h>

@implementation NSPressGestureRecognizer

@synthesize buttonMask = _buttonMask, minimumPressDuration = _minimumPressDuration;
@synthesize allowableMovement = _allowableMovement, numberOfTouchesRequired = _numberOfTouchesRequired;

// half a second and ten points, the documented defaults
- (instancetype)initWithTarget:(id)target action:(SEL)action {
    if ((self = [super initWithTarget:target action:action]) != nil) {
        _buttonMask = 1;
        _minimumPressDuration = 0.5;
        _allowableMovement = 10;
        _numberOfTouchesRequired = 1;
    }
    return self;
}

- (void)dealloc {
    [_timer invalidate];
    [super dealloc];
}

- (void)_pressed:(NSTimer *)timer {
    _timer = nil;
    [self setState:NSGestureRecognizerStateBegan];
}

- (void)reset {
    [_timer invalidate];
    _timer = nil;
}

- (void)mouseDown:(NSEvent *)event {
    [super mouseDown:event];
    _start = [event locationInWindow];
    [_timer invalidate];
    _timer = [NSTimer scheduledTimerWithTimeInterval:_minimumPressDuration target:self selector:@selector(_pressed:) userInfo:nil repeats:NO];
}

- (void)mouseDragged:(NSEvent *)event {
    NSPoint p = [event locationInWindow];

    [super mouseDragged:event];
    if (_timer != nil && (p.x - _start.x) * (p.x - _start.x) + (p.y - _start.y) * (p.y - _start.y) > _allowableMovement * _allowableMovement) {
        [_timer invalidate];
        _timer = nil;
        [self setState:NSGestureRecognizerStateFailed];
    } else if (_timer == nil && [self state] == NSGestureRecognizerStateBegan)
        [self setState:NSGestureRecognizerStateChanged];
}

- (void)mouseUp:(NSEvent *)event {
    BOOL pressed = _timer == nil && ([self state] == NSGestureRecognizerStateBegan || [self state] == NSGestureRecognizerStateChanged);

    [super mouseUp:event];
    [_timer invalidate];
    _timer = nil;
    [self setState:pressed ? NSGestureRecognizerStateEnded : NSGestureRecognizerStateFailed];
}

@end
