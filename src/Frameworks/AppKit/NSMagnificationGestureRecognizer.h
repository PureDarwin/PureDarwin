/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSGestureRecognizer.h>

/* Recognized from trackpad pinches, which reach the window as magnify events. */
@interface NSMagnificationGestureRecognizer : NSGestureRecognizer {
    CGFloat _magnification;
}

@property CGFloat magnification;
- (void)magnifyWithEvent:(NSEvent *)event;

@end
