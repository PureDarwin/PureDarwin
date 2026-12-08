// NSAccessibilityCustomRotor.h - a rotor an element offers assistive technology to jump between items of one kind
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <Foundation/NSGeometry.h>
#import <Foundation/NSRange.h>

@class NSString;

typedef NS_ENUM(NSInteger, NSAccessibilityCustomRotorType) {
    NSAccessibilityCustomRotorTypeCustom = 0,
    NSAccessibilityCustomRotorTypeAny = 1,
    NSAccessibilityCustomRotorTypeAnnotation = 2,
    NSAccessibilityCustomRotorTypeBoldText = 3,
    NSAccessibilityCustomRotorTypeHeading = 4,
    NSAccessibilityCustomRotorTypeHeadingLevel1 = 5,
    NSAccessibilityCustomRotorTypeHeadingLevel2 = 6,
    NSAccessibilityCustomRotorTypeHeadingLevel3 = 7,
    NSAccessibilityCustomRotorTypeHeadingLevel4 = 8,
    NSAccessibilityCustomRotorTypeHeadingLevel5 = 9,
    NSAccessibilityCustomRotorTypeHeadingLevel6 = 10,
    NSAccessibilityCustomRotorTypeImage = 11,
    NSAccessibilityCustomRotorTypeItalicText = 12,
    NSAccessibilityCustomRotorTypeLandmark = 13,
    NSAccessibilityCustomRotorTypeLink = 14,
    NSAccessibilityCustomRotorTypeList = 15,
    NSAccessibilityCustomRotorTypeMisspelledWord = 16,
    NSAccessibilityCustomRotorTypeTable = 17,
    NSAccessibilityCustomRotorTypeTextField = 18,
    NSAccessibilityCustomRotorTypeUnderlinedText = 19,
    NSAccessibilityCustomRotorTypeVisitedLink = 20,
};

@interface NSAccessibilityCustomRotorItemResult : NSObject {
    id _targetElement;
    id _itemLoadingToken;
    NSRange _targetRange;
    NSString *_customLabel;
}
- (instancetype)initWithTargetElement:(id)targetElement;
- (instancetype)initWithItemLoadingToken:(id)token customLabel:(NSString *)customLabel;
@property(assign) id targetElement;
@property(retain, readonly) id itemLoadingToken;
@property NSRange targetRange;
@property(copy) NSString *customLabel;
@end

@interface NSAccessibilityCustomRotor : NSObject {
    NSAccessibilityCustomRotorType _type;
    NSString *_label;
    id _itemSearchDelegate;
    id _itemLoadingDelegate;
}
- (instancetype)initWithLabel:(NSString *)label itemSearchDelegate:(id)delegate;
- (instancetype)initWithRotorType:(NSAccessibilityCustomRotorType)type itemSearchDelegate:(id)delegate;
@property NSAccessibilityCustomRotorType type;
@property(copy) NSString *label;
@property(assign) id itemSearchDelegate;
@property(assign) id itemLoadingDelegate;
@end
