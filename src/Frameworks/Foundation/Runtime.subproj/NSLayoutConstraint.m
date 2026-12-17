// NSLayoutConstraint.m - Auto Layout constraints, kept as data
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// a new constant asks the holding view to lay out again through _pdLayoutConstraints, which AppKit adds
#import <Foundation/NSLayoutConstraint.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSString.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSValue.h>
#include <math.h>
#include <objc/objc-internal.h>

@interface NSObject (NSLayoutConstraintOwner)
- (void)_pdLayoutConstraints;
- (id)superview;
- (void)addConstraint:(NSLayoutConstraint *)constraint;
- (void)removeConstraint:(NSLayoutConstraint *)constraint;
@end

@implementation NSLayoutConstraint

@synthesize firstAttribute = _firstAttribute;
@synthesize secondAttribute = _secondAttribute, relation = _relation, multiplier = _multiplier;
@synthesize priority = _priority, shouldBeArchived = _shouldBeArchived;

- (id)firstItem {
    return objc_loadWeak(&_firstItem);
}

- (id)secondItem {
    return objc_loadWeak(&_secondItem);
}

- (CGFloat)constant {
    return _constant;
}

+ (instancetype)constraintWithItem:(id)view1 attribute:(NSLayoutAttribute)attr1 relatedBy:(NSLayoutRelation)relation
                            toItem:(id)view2 attribute:(NSLayoutAttribute)attr2 multiplier:(CGFloat)multiplier
                          constant:(CGFloat)c {
    NSLayoutConstraint *result = [[[self alloc] init] autorelease];

    objc_storeWeak(&result->_firstItem, view1);
    result->_firstAttribute = attr1;
    result->_relation = relation;
    objc_storeWeak(&result->_secondItem, view2);
    result->_secondAttribute = attr2;
    result->_multiplier = multiplier;
    result->_constant = c;
    return result;
}

+ (void)activateConstraints:(NSArray *)constraints {
    for (NSLayoutConstraint *constraint in constraints)
        [constraint setActive:YES];
}

+ (void)deactivateConstraints:(NSArray *)constraints {
    for (NSLayoutConstraint *constraint in constraints)
        [constraint setActive:NO];
}

- (instancetype)init {
    if ((self = [super init]) != nil) {
        _multiplier = 1;
        _priority = 1000;
        _shouldBeArchived = YES;
    }
    return self;
}

// the keys ibtool archives, newer files carry the V2 forms
- (instancetype)initWithCoder:(NSCoder *)coder {
    if ((self = [self init]) == nil)
        return nil;
    objc_storeWeak(&_firstItem, [coder decodeObjectForKey:@"NSFirstItem"]);
    objc_storeWeak(&_secondItem, [coder decodeObjectForKey:@"NSSecondItem"]);
    _firstAttribute = [coder containsValueForKey:@"NSFirstAttributeV2"] ? [coder decodeIntegerForKey:@"NSFirstAttributeV2"]
                                                                        : [coder decodeIntegerForKey:@"NSFirstAttribute"];
    _secondAttribute = [coder containsValueForKey:@"NSSecondAttributeV2"] ? [coder decodeIntegerForKey:@"NSSecondAttributeV2"]
                                                                          : [coder decodeIntegerForKey:@"NSSecondAttribute"];
    _relation = [coder decodeIntegerForKey:@"NSRelation"];
    if ([coder containsValueForKey:@"NSMultiplier"])
        _multiplier = [coder decodeDoubleForKey:@"NSMultiplier"];
    _constant = [coder containsValueForKey:@"NSConstantV2"] ? [coder decodeDoubleForKey:@"NSConstantV2"]
                                                            : [coder decodeDoubleForKey:@"NSConstant"];
    if ([coder containsValueForKey:@"NSPriority"])
        _priority = [coder decodeIntegerForKey:@"NSPriority"];
    _identifier = [[coder decodeObjectForKey:@"NSLayoutIdentifier"] copy];
    _active = YES;
    return self;
}

- (void)encodeWithCoder:(NSCoder *)coder {
}

- (void)dealloc {
    objc_destroyWeak(&_firstItem);
    objc_destroyWeak(&_secondItem);
    objc_destroyWeak(&_owner);
    [_identifier release];
    [super dealloc];
}

- (NSString *)identifier {
    return _identifier;
}

// a new constant lays out the owner's subviews at once, there is no deferred layout pass
- (void)setConstant:(CGFloat)constant {
    if (constant == _constant)
        return;
    _constant = constant;
    [objc_loadWeak(&_owner) _pdLayoutConstraints];
}

- (BOOL)isActive {
    return _active;
}

// the closest view holding both items, or the superview of a lone item for its size
static id PDHoldingView(id first, id second) {
    if (second == nil || second == first)
        return [first respondsToSelector:@selector(superview)] && [first superview] ? [first superview] : first;
    for (id view = first; view != nil; view = [view respondsToSelector:@selector(superview)] ? [view superview] : nil) {
        for (id other = second; other != nil; other = [other respondsToSelector:@selector(superview)] ? [other superview] : nil)
            if (other == view)
                return view;
    }
    return nil;
}

// active constraints are held by a view, as when it adds them
- (void)setActive:(BOOL)active {
    if (active == _active)
        return;
    _active = active;
    id owner = objc_loadWeak(&_owner);
    if (active && owner == nil) {
        id holder = PDHoldingView([self firstItem], [self secondItem]);

        if ([holder respondsToSelector:@selector(addConstraint:)])
            [holder addConstraint:self];
    } else if (!active && owner != nil) {
        [owner removeConstraint:self];
    }
}

- (void)_setOwner:(id)owner {
    objc_storeWeak(&_owner, owner);
}

- (void)setIdentifier:(NSString *)identifier {
    NSString *old = _identifier;

    _identifier = [identifier copy];
    [old release];
}

// changes take effect at once, there is nothing to animate
- (id)animator {
    return self;
}

@end
