/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/Foundation.h>
#import <AppKit/NSEvent.h>

@class NSView, NSGestureRecognizer;

typedef NS_ENUM(NSInteger, NSGestureRecognizerState) {
    NSGestureRecognizerStatePossible,
    NSGestureRecognizerStateBegan,
    NSGestureRecognizerStateChanged,
    NSGestureRecognizerStateEnded,
    NSGestureRecognizerStateCancelled,
    NSGestureRecognizerStateFailed,
    NSGestureRecognizerStateRecognized = NSGestureRecognizerStateEnded
};

@protocol NSGestureRecognizerDelegate <NSObject>
@optional
- (BOOL)gestureRecognizerShouldBegin:(NSGestureRecognizer *)gestureRecognizer;
- (BOOL)gestureRecognizer:(NSGestureRecognizer *)gestureRecognizer shouldAttemptToRecognizeWithEvent:(NSEvent *)event;
@end

/* Mouse events reach the recognizers of the view under the pointer and of its superviews before the view itself. */
@interface NSGestureRecognizer : NSObject {
    id _target;
    SEL _action;
    NSGestureRecognizerState _state;
    NSView *_view;
    id <NSGestureRecognizerDelegate> _delegate;
    BOOL _enabled;
    BOOL _delaysPrimaryMouseButtonEvents;
    NSPoint _locationInWindow;
}

- (instancetype)initWithTarget:(id)target action:(SEL)action;

@property (assign) id target;
@property SEL action;
@property (readonly) NSGestureRecognizerState state;
@property (readonly) NSView *view;
@property (assign) id <NSGestureRecognizerDelegate> delegate;
@property (getter=isEnabled) BOOL enabled;
@property BOOL delaysPrimaryMouseButtonEvents;

- (NSPoint)locationInView:(NSView *)view;
- (void)reset;

// what a subclass overrides, called with the events the recognizer is shown
- (void)mouseDown:(NSEvent *)event;
- (void)mouseUp:(NSEvent *)event;
- (void)mouseDragged:(NSEvent *)event;

@end

@interface NSGestureRecognizer (NSSubclassSupport)
- (void)setState:(NSGestureRecognizerState)state;
@end
