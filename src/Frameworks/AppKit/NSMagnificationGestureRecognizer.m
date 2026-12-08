/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSMagnificationGestureRecognizer.h>
#import <AppKit/NSEvent.h>

@implementation NSMagnificationGestureRecognizer

@synthesize magnification = _magnification;

- (void)reset {
    _magnification = 0;
}

// each event adds to the running magnification, the phase says where the pinch is
- (void)magnifyWithEvent:(NSEvent *)event {
    NSEventPhase phase = [event phase];

    _magnification += [event magnification];
    if (phase & (NSEventPhaseEnded | NSEventPhaseCancelled))
        [self setState:NSGestureRecognizerStateEnded];
    else
        [self setState:[self state] == NSGestureRecognizerStatePossible ? NSGestureRecognizerStateBegan : NSGestureRecognizerStateChanged];
}

@end
