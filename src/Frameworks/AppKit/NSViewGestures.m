/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// the recognizers of a view live in an associated array, nothing is added to NSView's layout

#import <AppKit/NSGestureRecognizer.h>
#import <AppKit/NSView.h>
#import <objc/runtime.h>
#import <objc/message.h>

@interface NSGestureRecognizer (NSViewOwner)
- (void)_setView:(NSView *)view;
@end

static char recognizersKey;

@implementation NSView (NSGestureRecognizers)

- (NSArray *)gestureRecognizers {
    NSArray *list = objc_getAssociatedObject(self, &recognizersKey);

    return list != nil ? list : [NSArray array];
}

- (void)setGestureRecognizers:(NSArray *)recognizers {
    for (NSGestureRecognizer *old in [self gestureRecognizers])
        [old _setView:nil];
    objc_setAssociatedObject(self, &recognizersKey, [[recognizers copy] autorelease], OBJC_ASSOCIATION_RETAIN);
    for (NSGestureRecognizer *recognizer in recognizers)
        [recognizer _setView:self];
}

- (void)addGestureRecognizer:(NSGestureRecognizer *)recognizer {
    NSMutableArray *list = [NSMutableArray arrayWithArray:[self gestureRecognizers]];

    if ([recognizer view] != nil)
        [[recognizer view] removeGestureRecognizer:recognizer];
    [list addObject:recognizer];
    objc_setAssociatedObject(self, &recognizersKey, list, OBJC_ASSOCIATION_RETAIN);
    [recognizer _setView:self];
}

- (void)removeGestureRecognizer:(NSGestureRecognizer *)recognizer {
    NSMutableArray *list = [NSMutableArray arrayWithArray:[self gestureRecognizers]];

    if (![list containsObject:recognizer])
        return;
    [recognizer _setView:nil];
    [list removeObject:recognizer];
    objc_setAssociatedObject(self, &recognizersKey, list, OBJC_ASSOCIATION_RETAIN);
}

// the recognizers of this view and then of each superview see the event
- (void)_pdSendGestureEvent:(NSEvent *)event selector:(SEL)selector {
    for (NSView *view = self; view != nil; view = [view superview])
        for (NSGestureRecognizer *recognizer in [[[view gestureRecognizers] copy] autorelease]) {
            id delegate = [recognizer delegate];

            if (![recognizer isEnabled])
                continue;
            if ([delegate respondsToSelector:@selector(gestureRecognizer:shouldAttemptToRecognizeWithEvent:)] &&
                ![delegate gestureRecognizer:recognizer shouldAttemptToRecognizeWithEvent:event])
                continue;
            [recognizer performSelector:selector withObject:event];
        }
}

@end
