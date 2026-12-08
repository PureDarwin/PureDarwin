/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSClickGestureRecognizer.h>
#import <AppKit/NSView.h>

@implementation NSClickGestureRecognizer

@synthesize buttonMask = _buttonMask, numberOfClicksRequired = _numberOfClicksRequired;

- (instancetype)initWithTarget:(id)target action:(SEL)action {
    if ((self = [super initWithTarget:target action:action]) != nil) {
        _buttonMask = 1;
        _numberOfClicksRequired = 1;
    }
    return self;
}

- (void)reset {
    _pressing = NO;
}

- (void)mouseDown:(NSEvent *)event {
    [super mouseDown:event];
    _pressing = [event clickCount] >= _numberOfClicksRequired;
}

- (void)mouseDragged:(NSEvent *)event {
    [super mouseDragged:event];
    if (_pressing && ![[self view] mouse:[[self view] convertPoint:[event locationInWindow] fromView:nil] inRect:[[self view] bounds]])
        _pressing = NO;
}

- (void)mouseUp:(NSEvent *)event {
    BOOL click = _pressing && [[self view] mouse:[[self view] convertPoint:[event locationInWindow] fromView:nil] inRect:[[self view] bounds]];

    [super mouseUp:event];
    _pressing = NO;
    if (click)
        [self setState:NSGestureRecognizerStateEnded];
}

@end
