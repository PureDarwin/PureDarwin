// NSLayoutGuide.m - a rectangle of a view that takes part in Auto Layout without being a view
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSLayoutGuide.h>
#import <AppKit/NSLayoutConstraint.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSString.h>
#import <objc/runtime.h>
#include <math.h>
#import "NSLayoutPrivate.h"

@implementation NSLayoutGuide

- (instancetype)init
{
    if ((self = [super init]) != nil)
        _identifier = [@"" copy];
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder
{
    if ((self = [self init]) != nil && [coder containsValueForKey:@"NSLayoutGuideIdentifier"])
        [self setIdentifier:[coder decodeObjectForKey:@"NSLayoutGuideIdentifier"]];
    return self;
}

- (void)encodeWithCoder:(NSCoder *)coder
{
    [coder encodeObject:_identifier forKey:@"NSLayoutGuideIdentifier"];
}

- (void)dealloc
{
    objc_destroyWeak(&_owningView);
    [_identifier release];
    [super dealloc];
}

- (NSRect)frame
{
    return _frame;
}

- (void)_pdSetFrame:(NSRect)frame
{
    _frame = frame;
}

// a guide whose rectangle comes from its view or window, which constraints only read
- (BOOL)_pdIsFixed
{
    return NO;
}

- (NSView *)owningView
{
    return objc_loadWeak(&_owningView);
}

- (void)setOwningView:(NSView *)view
{
    objc_storeWeak(&_owningView, view);
}

- (NSString *)identifier
{
    return _identifier;
}

- (void)setIdentifier:(NSString *)identifier
{
    NSString *old = _identifier;

    _identifier = [identifier copy];
    [old release];
}

- (NSArray *)constraintsAffectingLayoutForOrientation:(NSLayoutConstraintOrientation)orientation
{
    NSMutableArray *found = [NSMutableArray array];

    for (NSView *view = [self owningView]; view != nil; view = [view superview]) {
        for (NSLayoutConstraint *c in [view constraints]) {
            BOOL first = [c firstItem] == self && PDLayoutAttributeIsHorizontal([c firstAttribute]) == (orientation == NSLayoutConstraintOrientationHorizontal);
            BOOL second = [c secondItem] == self && PDLayoutAttributeIsHorizontal([c secondAttribute]) == (orientation == NSLayoutConstraintOrientationHorizontal);

            if (first || second)
                [found addObject:c];
        }
    }
    return found;
}

// two equalities fix an axis, with fewer the guide could be anywhere along it
- (BOOL)hasAmbiguousLayout
{
    if ([self _pdIsFixed])
        return NO;
    for (NSInteger orientation = NSLayoutConstraintOrientationHorizontal; orientation <= NSLayoutConstraintOrientationVertical; orientation++) {
        NSUInteger equalities = 0;

        for (NSLayoutConstraint *c in [self constraintsAffectingLayoutForOrientation:orientation])
            equalities += [c relation] == NSLayoutRelationEqual;
        if (equalities < 2)
            return YES;
    }
    return NO;
}

- (NSLayoutXAxisAnchor *)leadingAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutXAxisAnchor class], NSLayoutAttributeLeading);
}

- (NSLayoutXAxisAnchor *)trailingAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutXAxisAnchor class], NSLayoutAttributeTrailing);
}

- (NSLayoutXAxisAnchor *)leftAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutXAxisAnchor class], NSLayoutAttributeLeft);
}

- (NSLayoutXAxisAnchor *)rightAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutXAxisAnchor class], NSLayoutAttributeRight);
}

- (NSLayoutYAxisAnchor *)topAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutYAxisAnchor class], NSLayoutAttributeTop);
}

- (NSLayoutYAxisAnchor *)bottomAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutYAxisAnchor class], NSLayoutAttributeBottom);
}

- (NSLayoutDimension *)widthAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutDimension class], NSLayoutAttributeWidth);
}

- (NSLayoutDimension *)heightAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutDimension class], NSLayoutAttributeHeight);
}

- (NSLayoutXAxisAnchor *)centerXAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutXAxisAnchor class], NSLayoutAttributeCenterX);
}

- (NSLayoutYAxisAnchor *)centerYAnchor
{
    return PDLayoutAnchorFor(self, [NSLayoutYAxisAnchor class], NSLayoutAttributeCenterY);
}

- (NSString *)description
{
    return [NSString stringWithFormat:@"<%@ %p '%@' %@ owned by %p>", [self class], self, _identifier, NSStringFromRect([self frame]), [self owningView]];
}

@end

// the view's bounds without its safe area insets
@interface PDSafeAreaLayoutGuide : NSLayoutGuide
@end

@implementation PDSafeAreaLayoutGuide

- (BOOL)_pdIsFixed
{
    return YES;
}

- (NSRect)frame
{
    return [[self owningView] safeAreaRect];
}

@end

// the part of a window's content view that no title bar or toolbar covers
@interface PDContentLayoutGuide : NSLayoutGuide {
    NSWindow *_window;
}
@end

@implementation PDContentLayoutGuide

- (instancetype)initWithWindow:(NSWindow *)window
{
    if ((self = [super init]) != nil)
        objc_storeWeak((id *)&_window, window);
    return self;
}

- (void)dealloc
{
    objc_destroyWeak((id *)&_window);
    [super dealloc];
}

- (BOOL)_pdIsFixed
{
    return YES;
}

- (NSView *)owningView
{
    return [(NSWindow *)objc_loadWeak((id *)&_window) _pdContentView];
}

- (NSRect)frame
{
    NSWindow *window = objc_loadWeak((id *)&_window);
    NSView *content = [window _pdContentView];

    return content ? [content convertRect:[window contentLayoutRect] fromView:nil] : NSZeroRect;
}

@end

// the margins are PD's own choice, 20 points around a window's content and 8 inside other views, as "|-" in visual formats
@interface PDMarginsLayoutGuide : NSLayoutGuide
@end

@implementation PDMarginsLayoutGuide

- (BOOL)_pdIsFixed
{
    return YES;
}

- (NSRect)frame
{
    NSView *view = [self owningView];
    NSRect safe = [view safeAreaRect];
    CGFloat margin = [[view window] _pdContentView] == view ? 20 : 8;

    return NSInsetRect(safe, MIN(margin, NSWidth(safe) / 2), MIN(margin, NSHeight(safe) / 2));
}

@end

static char PDMarginsGuideKey, PDGuidesKey, PDSafeAreaGuideKey, PDContentGuideKey;

@implementation NSView (NSLayoutGuideSupport)

- (NSArray *)layoutGuides
{
    NSArray *guides = objc_getAssociatedObject(self, &PDGuidesKey);

    return guides ? [NSArray arrayWithArray:guides] : [NSArray array];
}

- (void)addLayoutGuide:(NSLayoutGuide *)guide
{
    NSMutableArray *guides = objc_getAssociatedObject(self, &PDGuidesKey);

    if (guide == nil || [guide owningView] == self)
        return;
    [guide retain];
    [[guide owningView] removeLayoutGuide:guide];
    if (guides == nil) {
        guides = [NSMutableArray array];
        objc_setAssociatedObject(self, &PDGuidesKey, guides, OBJC_ASSOCIATION_RETAIN);
    }
    [guides addObject:guide];
    [guide setOwningView:self];
    [guide release];
}

- (void)removeLayoutGuide:(NSLayoutGuide *)guide
{
    NSMutableArray *guides = objc_getAssociatedObject(self, &PDGuidesKey);

    if (guide == nil || ![guides containsObject:guide])
        return;
    // its constraints may be held by any view above this one
    for (NSView *view = self; view != nil; view = [view superview]) {
        for (NSLayoutConstraint *c in [view constraints]) {
            if ([c firstItem] == guide || [c secondItem] == guide)
                [view removeConstraint:c];
        }
    }
    [guide setOwningView:nil];
    [guides removeObjectIdenticalTo:guide];
}

- (NSLayoutGuide *)safeAreaLayoutGuide
{
    NSLayoutGuide *guide = objc_getAssociatedObject(self, &PDSafeAreaGuideKey);

    if (guide == nil) {
        guide = [[[PDSafeAreaLayoutGuide alloc] init] autorelease];
        [guide setIdentifier:@"NSViewSafeAreaLayoutGuide"];
        [guide setOwningView:self];
        objc_setAssociatedObject(self, &PDSafeAreaGuideKey, guide, OBJC_ASSOCIATION_RETAIN);
    }
    return guide;
}

- (NSLayoutGuide *)layoutMarginsGuide
{
    NSLayoutGuide *guide = objc_getAssociatedObject(self, &PDMarginsGuideKey);

    if (guide == nil) {
        guide = [[[PDMarginsLayoutGuide alloc] init] autorelease];
        [guide setIdentifier:@"NSViewLayoutMarginsGuide"];
        [guide setOwningView:self];
        objc_setAssociatedObject(self, &PDMarginsGuideKey, guide, OBJC_ASSOCIATION_RETAIN);
    }
    return guide;
}

static void Adopt(NSView *view, NSLayoutGuide *guide, Class cls, void *key)
{
    // the constraints of the nib already name this object, so it is the one that becomes the view's guide
    object_setClass(guide, cls);
    [guide setOwningView:view];
    objc_setAssociatedObject(view, key, guide, OBJC_ASSOCIATION_RETAIN);
}

// nibs list a view's guides, the safe area's and the margins' by their names, and priorities as "{h, v}"
- (void)_pdDecodeLayout:(NSCoder *)coder
{
    if ([coder containsValueForKey:@"NSReuseIdentifierKey"])
        [self setIdentifier:[coder decodeObjectForKey:@"NSReuseIdentifierKey"]];
    // the constraints IB archived on this view, and whether its frame was meant to come from them
    [self addConstraints:[coder decodeObjectForKey:@"NSViewConstraints"]];
    if ([coder containsValueForKey:@"NSDoNotTranslateAutoresizingMask"])
        [self setTranslatesAutoresizingMaskIntoConstraints:![coder decodeBoolForKey:@"NSDoNotTranslateAutoresizingMask"]];
    for (NSLayoutGuide *guide in [coder decodeObjectForKey:@"NSViewLayoutGuides"]) {
        if ([[guide identifier] isEqualToString:@"NSViewSafeAreaLayoutGuide"])
            Adopt(self, guide, [PDSafeAreaLayoutGuide class], &PDSafeAreaGuideKey);
        else if ([[guide identifier] isEqualToString:@"NSViewLayoutMarginsGuide"])
            Adopt(self, guide, [PDMarginsLayoutGuide class], &PDMarginsGuideKey);
        else
            [self addLayoutGuide:guide];
    }
    if ([coder containsValueForKey:@"NSHuggingPriority"]) {
        NSSize hugging = NSSizeFromString([coder decodeObjectForKey:@"NSHuggingPriority"]);

        [self setContentHuggingPriority:hugging.width forOrientation:NSLayoutConstraintOrientationHorizontal];
        [self setContentHuggingPriority:hugging.height forOrientation:NSLayoutConstraintOrientationVertical];
    }
    if ([coder containsValueForKey:@"NSAntiCompressionPriority"]) {
        NSSize resistance = NSSizeFromString([coder decodeObjectForKey:@"NSAntiCompressionPriority"]);

        [self setContentCompressionResistancePriority:resistance.width forOrientation:NSLayoutConstraintOrientationHorizontal];
        [self setContentCompressionResistancePriority:resistance.height forOrientation:NSLayoutConstraintOrientationVertical];
    }
}

@end

@implementation NSWindow (NSLayoutGuideSupport)

- (id)contentLayoutGuide
{
    NSLayoutGuide *guide = objc_getAssociatedObject(self, &PDContentGuideKey);

    if (guide == nil) {
        guide = [[[PDContentLayoutGuide alloc] initWithWindow:self] autorelease];
        objc_setAssociatedObject(self, &PDContentGuideKey, guide, OBJC_ASSOCIATION_RETAIN);
    }
    return guide;
}

@end
