/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSGestureRecognizer.h>

/* Recognized from two fingers turning on a trackpad, which reach the window as rotate events. */
@interface NSRotationGestureRecognizer : NSGestureRecognizer {
    CGFloat _degrees;
}

@property CGFloat rotation;
@property CGFloat rotationInDegrees;
- (void)rotateWithEvent:(NSEvent *)event;

@end
