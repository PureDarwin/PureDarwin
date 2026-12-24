// NSStackView.m - lines up its arranged subviews along one axis, by constraints
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSStackView.h>
#import "NSLayoutPrivate.h"
#import <Foundation/NSKeyedArchiver.h>
#import <Foundation/NSValue.h>

// the 8 points macOS puts between stacked views when none is given
static const CGFloat kDefaultSpacing = 8;

// how nibs of current versions keep the arranged subviews, seen in the nibs of apps
@interface NSStackViewContainer : NSView {
@public
    NSArray *_views;
}
@end

@implementation NSStackViewContainer

- (instancetype)initWithCoder:(NSCoder *)coder {
    if ((self = [super initWithCoder:coder]) != nil)
        _views = [[coder decodeObjectForKey:@"NSStackViewContainerNonDroppedViews"] copy];
    return self;
}

- (void)dealloc {
    [_views release];
    [super dealloc];
}

@end

@implementation NSStackView

+ (instancetype)stackViewWithViews:(NSArray *)views {
    NSStackView *stack = [[[self alloc] initWithFrame:NSZeroRect] autorelease];
    NSView *view;

    for (view in views)
        [stack addArrangedSubview:view];
    return stack;
}

- (void)_initStack {
    _arrangedSubviews = [[NSMutableArray alloc] init];
    _gravities = [[NSMutableDictionary alloc] init];
    _customSpacing = [[NSMutableDictionary alloc] init];
    _orientation = NSUserInterfaceLayoutOrientationHorizontal;
    _alignment = NSLayoutAttributeCenterY;
    _spacing = kDefaultSpacing;
    _detachesHiddenViews = YES;
    _hugging[0] = _hugging[1] = 250;
    _clipping[0] = _clipping[1] = 1000;
    [self _arrange];
}

- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame]) != nil)
        [self _initStack];
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    if ((self = [super initWithCoder:coder]) == nil)
        return nil;
    [self _initStack];
    if ([coder allowsKeyedCoding]) {
        NSArray *views = [coder decodeObjectForKey:@"NSStackViewArrangedSubviews"];

        _orientation = [coder decodeIntegerForKey:@"NSStackViewOrientation"];
        if ([coder containsValueForKey:@"NSStackViewAlignment"])
            _alignment = [coder decodeIntegerForKey:@"NSStackViewAlignment"];
        else
            _alignment = _orientation == NSUserInterfaceLayoutOrientationVertical ? NSLayoutAttributeCenterX : NSLayoutAttributeCenterY;
        _distribution = [coder decodeIntegerForKey:@"NSStackViewdistribution"];
        if ([coder containsValueForKey:@"NSStackViewSpacing"])
            _spacing = [coder decodeDoubleForKey:@"NSStackViewSpacing"];
        _edgeInsets.top = [coder decodeDoubleForKey:@"NSStackViewEdgeInsets.top"];
        _edgeInsets.left = [coder decodeDoubleForKey:@"NSStackViewEdgeInsets.left"];
        _edgeInsets.bottom = [coder decodeDoubleForKey:@"NSStackViewEdgeInsets.bottom"];
        _edgeInsets.right = [coder decodeDoubleForKey:@"NSStackViewEdgeInsets.right"];
        if ([coder containsValueForKey:@"NSStackViewHorizontalHugging"])
            _hugging[0] = [coder decodeFloatForKey:@"NSStackViewHorizontalHugging"];
        if ([coder containsValueForKey:@"NSStackViewVerticalHugging"])
            _hugging[1] = [coder decodeFloatForKey:@"NSStackViewVerticalHugging"];
        if ([coder containsValueForKey:@"NSStackViewHorizontalClippingResistance"])
            _clipping[0] = [coder decodeFloatForKey:@"NSStackViewHorizontalClippingResistance"];
        if ([coder containsValueForKey:@"NSStackViewVerticalClippingResistance"])
            _clipping[1] = [coder decodeFloatForKey:@"NSStackViewVerticalClippingResistance"];
        if (views == nil) {
            NSStackViewContainer *container = [coder decodeObjectForKey:@"NSStackViewBeginningContainer"];

            if ([container isKindOfClass:[NSStackViewContainer class]])
                views = container->_views;
        }
        if ([coder containsValueForKey:@"NSStackViewDetachesHiddenViews"])
            _detachesHiddenViews = [coder decodeBoolForKey:@"NSStackViewDetachesHiddenViews"];
        if (views != nil)
            [_arrangedSubviews addObjectsFromArray:views];
    }
    return self;
}

- (void)dealloc {
    [_arrangedSubviews release];
    [_gravities release];
    [_customSpacing release];
    [_visibility release];
    [super dealloc];
}

- (NSArray *)_visibleArranged {
    NSMutableArray *result = [NSMutableArray array];
    NSView *view;

    for (view in _arrangedSubviews)
        if ((!_detachesHiddenViews || ![view isHidden]) && [self visibilityPriorityForView:view] > 0)
            [result addObject:view];
    return result;
}

- (CGFloat)_spacingAfter:(NSView *)view {
    NSNumber *custom = [_customSpacing objectForKey:[NSValue valueWithNonretainedObject:view]];

    if (custom != nil && [custom doubleValue] != NSStackViewSpacingUseDefault)
        return [custom doubleValue];
    return _spacing;
}

// the layout engine reads the settings and places the arranged subviews
- (void)_arrange {
    PDLayoutInUse = YES;
    PDLayoutMark(self, YES);
}

- (NSArray *)arrangedSubviews {
    return [[_arrangedSubviews copy] autorelease];
}

- (void)insertArrangedSubview:(NSView *)view atIndex:(NSInteger)index {
    if (view == nil)
        return;
    [_arrangedSubviews removeObject:view];
    if (index < 0 || (NSUInteger)index > [_arrangedSubviews count])
        index = [_arrangedSubviews count];
    [_arrangedSubviews insertObject:view atIndex:index];
    // the stack places the view, a frame it brings along must not hold it
    [view setTranslatesAutoresizingMaskIntoConstraints:NO];
    if ([view superview] != self)
        [self addSubview:view];
    [self _arrange];
}

- (void)addArrangedSubview:(NSView *)view {
    [self insertArrangedSubview:view atIndex:[_arrangedSubviews count]];
}

// as on macOS the view stays a subview, only its place in the line goes
- (void)removeArrangedSubview:(NSView *)view {
    [_arrangedSubviews removeObject:view];
    [_gravities removeObjectForKey:[NSValue valueWithNonretainedObject:view]];
    [_visibility removeObjectForKey:[NSValue valueWithNonretainedObject:view]];
    [self _arrange];
}

- (void)willRemoveSubview:(NSView *)subview {
    [_arrangedSubviews removeObject:subview];
    [super willRemoveSubview:subview];
}

// gravity areas run leading, centre, trailing, the arranged order keeps them in that order
- (NSStackViewGravity)_gravityOf:(NSView *)view {
    NSNumber *gravity = [_gravities objectForKey:[NSValue valueWithNonretainedObject:view]];

    return gravity != nil ? [gravity integerValue] : NSStackViewGravityLeading;
}

- (NSArray *)viewsInGravity:(NSStackViewGravity)gravity {
    NSMutableArray *result = [NSMutableArray array];
    NSView *view;

    for (view in _arrangedSubviews)
        if ([self _gravityOf:view] == gravity)
            [result addObject:view];
    return result;
}

- (NSArray *)views {
    return [self arrangedSubviews];
}

- (void)insertView:(NSView *)view atIndex:(NSUInteger)index inGravity:(NSStackViewGravity)gravity {
    NSArray *same = [self viewsInGravity:gravity];
    NSUInteger at = 0, i;

    for (i = 0; i < [_arrangedSubviews count]; i++)
        if ([self _gravityOf:[_arrangedSubviews objectAtIndex:i]] <= gravity)
            at = i + 1;
    if (index < [same count])
        at = [_arrangedSubviews indexOfObject:[same objectAtIndex:index]];
    [_gravities setObject:[NSNumber numberWithInteger:gravity] forKey:[NSValue valueWithNonretainedObject:view]];
    [self insertArrangedSubview:view atIndex:at];
}

- (void)addView:(NSView *)view inGravity:(NSStackViewGravity)gravity {
    [self insertView:view atIndex:[[self viewsInGravity:gravity] count] inGravity:gravity];
}

- (void)setViews:(NSArray *)views inGravity:(NSStackViewGravity)gravity {
    NSView *view;

    for (view in [self viewsInGravity:gravity])
        [self removeView:view];
    for (view in views)
        [self addView:view inGravity:gravity];
}

- (void)removeView:(NSView *)view {
    [self removeArrangedSubview:view];
    [view removeFromSuperview];
}

- (NSUserInterfaceLayoutOrientation)orientation { return _orientation; }
- (void)setOrientation:(NSUserInterfaceLayoutOrientation)orientation { _orientation = orientation; [self _arrange]; }
- (NSLayoutAttribute)alignment { return _alignment; }
- (void)setAlignment:(NSLayoutAttribute)alignment { _alignment = alignment; [self _arrange]; }
- (NSStackViewDistribution)distribution { return _distribution; }
- (void)setDistribution:(NSStackViewDistribution)distribution { _distribution = distribution; [self _arrange]; }
- (NSEdgeInsets)edgeInsets { return _edgeInsets; }
- (void)setEdgeInsets:(NSEdgeInsets)insets { _edgeInsets = insets; [self _arrange]; }
- (CGFloat)spacing { return _spacing; }
- (void)setSpacing:(CGFloat)spacing { _spacing = spacing; [self _arrange]; }
- (BOOL)detachesHiddenViews { return _detachesHiddenViews; }
- (void)setDetachesHiddenViews:(BOOL)flag { _detachesHiddenViews = flag; [self _arrange]; }

- (CGFloat)customSpacingAfterView:(NSView *)view {
    NSNumber *custom = [_customSpacing objectForKey:[NSValue valueWithNonretainedObject:view]];

    return custom != nil ? [custom doubleValue] : NSStackViewSpacingUseDefault;
}

- (void)setCustomSpacing:(CGFloat)spacing afterView:(NSView *)view {
    [_customSpacing setObject:[NSNumber numberWithDouble:spacing] forKey:[NSValue valueWithNonretainedObject:view]];
    [self _arrange];
}

// a view of priority 0 is detached: it is hidden and has no place in the line. The others always stay,
// views are not detached because the room runs out
- (float)visibilityPriorityForView:(NSView *)view {
    NSNumber *priority = [_visibility objectForKey:[NSValue valueWithNonretainedObject:view]];

    return priority != nil ? [priority floatValue] : 1000;
}

- (void)setVisibilityPriority:(float)priority forView:(NSView *)view {
    BOOL was = [self visibilityPriorityForView:view] > 0;

    if (![_arrangedSubviews containsObject:view])
        return;
    if (_visibility == nil)
        _visibility = [[NSMutableDictionary alloc] init];
    [_visibility setObject:[NSNumber numberWithFloat:priority] forKey:[NSValue valueWithNonretainedObject:view]];
    if (was != (priority > 0))
        [view setHidden:priority <= 0];
    [self _arrange];
}

- (NSArray *)detachedViews {
    NSMutableArray *result = [NSMutableArray arrayWithArray:_arrangedSubviews];

    [result removeObjectsInArray:[self _visibleArranged]];
    return result;
}

- (NSLayoutPriority)huggingPriorityForOrientation:(NSLayoutConstraintOrientation)orientation { return _hugging[orientation != 0]; }
- (void)setHuggingPriority:(NSLayoutPriority)priority forOrientation:(NSLayoutConstraintOrientation)orientation { _hugging[orientation != 0] = priority; [self _arrange]; }
- (NSLayoutPriority)clippingResistancePriorityForOrientation:(NSLayoutConstraintOrientation)orientation { return _clipping[orientation != 0]; }
- (void)setClippingResistancePriority:(NSLayoutPriority)priority forOrientation:(NSLayoutConstraintOrientation)orientation { _clipping[orientation != 0] = priority; [self _arrange]; }

@end
