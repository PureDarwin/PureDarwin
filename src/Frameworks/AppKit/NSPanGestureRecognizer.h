/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSGestureRecognizer.h>

/* Recognized when the primary button is dragged, reporting how far the pointer moved since it went down. */
@interface NSPanGestureRecognizer : NSGestureRecognizer {
    NSUInteger _buttonMask;
    NSPoint _start, _last, _velocity;
    NSTimeInterval _lastTime;
    BOOL _down;
}

@property NSUInteger buttonMask;
- (NSPoint)translationInView:(NSView *)view;
- (void)setTranslation:(NSPoint)translation inView:(NSView *)view;
- (NSPoint)velocityInView:(NSView *)view;

@end
