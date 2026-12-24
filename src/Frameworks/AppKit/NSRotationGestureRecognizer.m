/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSRotationGestureRecognizer.h>
#import <AppKit/NSEvent.h>
#include <math.h>

@implementation NSRotationGestureRecognizer

@synthesize rotationInDegrees = _degrees;

- (CGFloat)rotation {
    return _degrees * M_PI / 180;
}

- (void)setRotation:(CGFloat)radians {
    _degrees = radians * 180 / M_PI;
}

- (void)reset {
    _degrees = 0;
}

// each event adds to the running angle, in degrees counterclockwise, the phase says where the turn is
- (void)rotateWithEvent:(NSEvent *)event {
    NSEventPhase phase = [event phase];

    _degrees += [event rotation];
    if (phase & (NSEventPhaseEnded | NSEventPhaseCancelled))
        [self setState:NSGestureRecognizerStateEnded];
    else
        [self setState:[self state] == NSGestureRecognizerStatePossible ? NSGestureRecognizerStateBegan : NSGestureRecognizerStateChanged];
}

@end
