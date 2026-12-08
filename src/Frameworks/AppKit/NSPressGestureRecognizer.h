/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSGestureRecognizer.h>

/* Recognized when the primary button is held down in place for a while. */
@interface NSPressGestureRecognizer : NSGestureRecognizer {
    NSUInteger _buttonMask;
    NSTimeInterval _minimumPressDuration;
    CGFloat _allowableMovement;
    NSInteger _numberOfTouchesRequired;
    NSPoint _start;
    NSTimer *_timer;
}

@property NSUInteger buttonMask;
@property NSTimeInterval minimumPressDuration;
@property CGFloat allowableMovement;
@property NSInteger numberOfTouchesRequired;

@end
