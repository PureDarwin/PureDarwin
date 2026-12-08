// NSAccessibilityCustomRotor.m - a rotor an element offers assistive technology to jump between items of one kind
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// no assistive technology is attached, so a rotor only holds what it was given
#import <AppKit/NSAccessibilityCustomRotor.h>
#import <Foundation/NSString.h>

@implementation NSAccessibilityCustomRotorItemResult
@synthesize targetElement = _targetElement, itemLoadingToken = _itemLoadingToken, targetRange = _targetRange, customLabel = _customLabel;

- (instancetype)initWithTargetElement:(id)targetElement
{
    if ((self = [super init]))
        _targetElement = targetElement;
    return self;
}

- (instancetype)initWithItemLoadingToken:(id)token customLabel:(NSString *)customLabel
{
    if ((self = [super init])) {
        _itemLoadingToken = [token retain];
        _customLabel = [customLabel copy];
    }
    return self;
}

- (void)dealloc
{
    [_itemLoadingToken release];
    [_customLabel release];
    [super dealloc];
}
@end

@implementation NSAccessibilityCustomRotor
@synthesize type = _type, label = _label, itemSearchDelegate = _itemSearchDelegate, itemLoadingDelegate = _itemLoadingDelegate;

- (instancetype)initWithLabel:(NSString *)label itemSearchDelegate:(id)delegate
{
    if ((self = [super init])) {
        _label = [label copy];
        _itemSearchDelegate = delegate;
    }
    return self;
}

- (instancetype)initWithRotorType:(NSAccessibilityCustomRotorType)type itemSearchDelegate:(id)delegate
{
    if ((self = [super init])) {
        _type = type;
        _itemSearchDelegate = delegate;
    }
    return self;
}

- (void)dealloc
{
    [_label release];
    [super dealloc];
}
@end
