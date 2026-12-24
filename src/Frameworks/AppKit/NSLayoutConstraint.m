// NSLayoutConstraint.m - Auto Layout constraints, kept as data
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <AppKit/AppKit.h>
#import <AppKit/NSModernAppKit.h>
#import <AppKit/NSControl.h>
#import <AppKit/NSCell.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSString.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSValue.h>
#import <objc/runtime.h>
#include <math.h>
#import "NSLayoutPrivate.h"

const NSLayoutPriority NSLayoutPriorityRequired = 1000;
const NSLayoutPriority NSLayoutPriorityDefaultHigh = 750;
const NSLayoutPriority NSLayoutPriorityDefaultLow = 250;



@interface NSLayoutConstraint (Owner)
- (void)_setOwner:(id)owner;
@end

BOOL PDLayoutAttributeIsHorizontal(NSLayoutAttribute attribute) {
    return attribute == NSLayoutAttributeLeft || attribute == NSLayoutAttributeRight || attribute == NSLayoutAttributeLeading ||
           attribute == NSLayoutAttributeTrailing || attribute == NSLayoutAttributeWidth || attribute == NSLayoutAttributeCenterX;
}

@implementation NSView (NSConstraintBasedLayout)

static const char constraintsKey, translatesKey;

- (NSMutableArray *)_pdConstraints:(BOOL)create {
    NSMutableArray *list = objc_getAssociatedObject(self, &constraintsKey);

    if (list == nil && create) {
        list = [NSMutableArray array];
        objc_setAssociatedObject(self, &constraintsKey, list, OBJC_ASSOCIATION_RETAIN);
    }
    return list;
}

- (NSArray *)constraints {
    NSArray *list = [self _pdConstraints:NO];

    return list ? [NSArray arrayWithArray:list] : [NSArray array];
}

- (void)addConstraint:(NSLayoutConstraint *)constraint {
    if (constraint == nil)
        return;
    [[self _pdConstraints:YES] addObject:constraint];
    [constraint _setOwner:self];
    [constraint setActive:YES];
    PDLayoutInUse = YES;
    PDLayoutMark(self, YES);
}

- (void)addConstraints:(NSArray *)constraints {
    for (NSLayoutConstraint *constraint in constraints)
        [self addConstraint:constraint];
}

- (void)removeConstraint:(NSLayoutConstraint *)constraint {
    [constraint _setOwner:nil];
    [constraint setActive:NO];
    [[self _pdConstraints:NO] removeObjectIdenticalTo:constraint];
    PDLayoutMark(self, YES);
}

- (void)removeConstraints:(NSArray *)constraints {
    for (NSLayoutConstraint *constraint in constraints)
        [self removeConstraint:constraint];
}

- (BOOL)translatesAutoresizingMaskIntoConstraints {
    NSNumber *value = objc_getAssociatedObject(self, &translatesKey);

    return value ? [value boolValue] : YES;
}

- (void)setTranslatesAutoresizingMaskIntoConstraints:(BOOL)flag {
    objc_setAssociatedObject(self, &translatesKey, [NSNumber numberWithBool:flag], OBJC_ASSOCIATION_RETAIN);
    PDLayoutInUse = PDLayoutInUse || !flag;
    PDLayoutMark(self, YES);
}

// the constraints have placed the subviews by the time this is sent
- (void)layout {
}

- (void)layoutSubtreeIfNeeded {
    PDLayoutPass(PDLayoutRoot(self));
}

- (BOOL)needsLayout {
    return (_layoutState & 1) != 0;
}

- (void)setNeedsLayout:(BOOL)flag {
    if (flag)
        PDLayoutMark(self, YES);
}

// a layout pass of the whole view tree on the next turn of the run loop, one for any number of requests
- (void)_pdScheduleLayout {
    NSView *top = self;

    while ([top superview] != nil)
        top = [top superview];
    if (top->_layoutState & 16)
        return;
    top->_layoutState |= 16;
    [top performSelector:@selector(_pdRunLayout) withObject:nil afterDelay:0 inModes:@[ NSDefaultRunLoopMode, NSModalPanelRunLoopMode, NSEventTrackingRunLoopMode ]];
}

- (void)_pdRunLayout {
    _layoutState &= ~16u;
    if (_window != nil && [[_window _pdContentView] superview] == self)
        [_window layoutIfNeeded];
    else
        [self layoutSubtreeIfNeeded];
}

- (void)_pdLayoutConstraints {
    PDLayoutMark(self, YES);
}

@end

// a control is as big as its cell wants to be
@implementation NSControl (NSLayoutIntrinsicSize)

- (NSSize)intrinsicContentSize {
    NSCell *cell = [self cell];
    NSSize size;

    if (cell == nil)
        return NSMakeSize(-1, -1);
    size = [cell cellSize];
    // a natural size is that of the alignment rectangle
    NSEdgeInsets insets = [self alignmentRectInsets];
    return NSMakeSize(ceil(size.width) - insets.left - insets.right, ceil(size.height) - insets.top - insets.bottom);
}

// one line of the font, as cells draw it: in the middle of their natural height
static CGFloat LineMargin(NSControl *control, NSFont *font) {
    CGFloat height = [control intrinsicContentSize].height;

    return font == nil || height < 0 ? 0 : MAX(0, (height - ([font ascender] - [font descender])) / 2);
}

- (CGFloat)firstBaselineOffsetFromTop {
    NSFont *font = [self font];

    return font ? round(LineMargin(self, font) + [font ascender]) : 0;
}

- (CGFloat)baselineOffsetFromBottom {
    NSFont *font = [self font];

    return font ? round(LineMargin(self, font) - [font descender]) : 0;
}

@end

@implementation NSTextField (NSLayoutIntrinsicSize)

- (NSSize)intrinsicContentSize {
    CGFloat width = [(NSTextField *)self preferredMaxLayoutWidth];
    NSSize size;

    if (width <= 0 || ![[self cell] wraps])
        return [super intrinsicContentSize];
    NSEdgeInsets insets = [self alignmentRectInsets];
    size = [[self cell] cellSizeForBounds:NSMakeRect(0, 0, width + insets.left + insets.right, 1e6)];
    return NSMakeSize(ceil(size.width) - insets.left - insets.right, ceil(size.height));
}

// a label's text starts 2 points inside its frame, its alignment rectangle is where the text is
- (NSEdgeInsets)alignmentRectInsets {
    return [self isBordered] || [self isBezeled] ? NSEdgeInsetsMake(0, 0, 0, 0) : NSEdgeInsetsMake(0, 2, 0, 2);
}

// wrapped text starts at the top and ends at the bottom of its cell
- (CGFloat)_pdTextMargin {
    return [self isBordered] || [self isBezeled] ? 3 : 0;
}

- (CGFloat)firstBaselineOffsetFromTop {
    return [[self cell] wraps] && [self font] ? round([self _pdTextMargin] + [[self font] ascender]) : [super firstBaselineOffsetFromTop];
}

- (CGFloat)baselineOffsetFromBottom {
    return [[self cell] wraps] && [self font] ? round([self _pdTextMargin] - [[self font] descender]) : [super baselineOffsetFromBottom];
}

@end

@implementation NSButton (NSLayoutIntrinsicSize)

// a push button's frame has room for its shadow. 7 at the sides and below, 5 above, as in the frames of Sparkle's xib
- (NSEdgeInsets)alignmentRectInsets {
    NSButtonCell *cell = [self cell];

    if ([self isKindOfClass:[NSPopUpButton class]] || ![cell isKindOfClass:[NSButtonCell class]] || ![self isBordered] ||
        [cell bezelStyle] != NSRoundedBezelStyle || [cell controlSize] != NSRegularControlSize || [cell cellSize].height != 32)
        return NSEdgeInsetsMake(0, 0, 0, 0);
    return NSEdgeInsetsMake(5, 7, 7, 7);
}

@end

@implementation NSImageView (NSLayoutIntrinsicSize)

- (NSSize)intrinsicContentSize {
    return [self image] ? [(NSImage *)[self image] size] : NSMakeSize(-1, -1);
}

@end

// a slider may be of any length
@implementation NSSlider (NSLayoutIntrinsicSize)

- (NSSize)intrinsicContentSize {
    NSSize size = [super intrinsicContentSize];

    if ([[self cell] sliderType] == NSCircularSlider)
        return size;
    return [self isVertical] ? NSMakeSize(size.width, -1) : NSMakeSize(-1, size.height);
}

@end
