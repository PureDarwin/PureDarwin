/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// target and action gestures over mouse events, delivered by NSWindow before the view gets the event

#import <AppKit/NSGestureRecognizer.h>
#import <AppKit/NSView.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSApplication.h>
#import <objc/message.h>

@implementation NSGestureRecognizer

@synthesize target = _target, action = _action, state = _state, view = _view, delegate = _delegate;
@synthesize delaysPrimaryMouseButtonEvents = _delaysPrimaryMouseButtonEvents;
@synthesize enabled = _enabled;

- (instancetype)initWithTarget:(id)target action:(SEL)action {
    if ((self = [super init]) != nil) {
        _target = target;
        _action = action;
        _enabled = YES;
        _delaysPrimaryMouseButtonEvents = YES;
    }
    return self;
}

- (instancetype)init {
    return [self initWithTarget:nil action:NULL];
}

// the owning view is set by -[NSView addGestureRecognizer:]
- (void)_setView:(NSView *)view {
    _view = view;
}

- (void)setState:(NSGestureRecognizerState)state {
    _state = state;
    if (state == NSGestureRecognizerStateBegan || state == NSGestureRecognizerStateChanged || state == NSGestureRecognizerStateEnded) {
        if (_action != NULL)
            [NSApp sendAction:_action to:_target from:self];
    }
    if (state == NSGestureRecognizerStateEnded || state == NSGestureRecognizerStateCancelled || state == NSGestureRecognizerStateFailed) {
        [self reset];
        _state = NSGestureRecognizerStatePossible;
    }
}

- (NSPoint)locationInView:(NSView *)view {
    if (view == nil)
        return _locationInWindow;
    return [view convertPoint:_locationInWindow fromView:nil];
}

- (void)reset {
}

- (void)mouseDown:(NSEvent *)event {
    _locationInWindow = [event locationInWindow];
}

- (void)mouseUp:(NSEvent *)event {
    _locationInWindow = [event locationInWindow];
}

- (void)mouseDragged:(NSEvent *)event {
    _locationInWindow = [event locationInWindow];
}

@end
