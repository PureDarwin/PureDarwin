/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSGestureRecognizer.h>

/* Recognized when the primary button goes down and comes up inside the view, as many times as asked. */
@interface NSClickGestureRecognizer : NSGestureRecognizer {
    NSUInteger _buttonMask;
    NSInteger _numberOfClicksRequired;
    BOOL _pressing;
}

@property NSUInteger buttonMask;
@property NSInteger numberOfClicksRequired;

@end
