/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSNumberFormatter_h
#define NSNumberFormatter_h

#import <Foundation/NSFormatter.h>
#import <Foundation/NSRange.h>

@class NSNumber, NSLocale, NSError, NSMutableDictionary;

NS_ASSUME_NONNULL_BEGIN


typedef NS_ENUM(NSUInteger, NSNumberFormatterStyle) {
    NSNumberFormatterNoStyle        = 0,
    NSNumberFormatterDecimalStyle   = 1,
    NSNumberFormatterCurrencyStyle  = 2,
    NSNumberFormatterPercentStyle   = 3,
    NSNumberFormatterScientificStyle = 4,
    NSNumberFormatterSpellOutStyle  = 5,
    NSNumberFormatterOrdinalStyle   = 6,
    NSNumberFormatterCurrencyISOCodeStyle = 8,
    NSNumberFormatterCurrencyPluralStyle = 9,
    NSNumberFormatterCurrencyAccountingStyle = 10,
};

typedef NS_ENUM(NSUInteger, NSNumberFormatterBehavior) {
    NSNumberFormatterBehaviorDefault = 0,
    NSNumberFormatterBehavior10_0 = 1000,
    NSNumberFormatterBehavior10_4 = 1040,
};

typedef NS_ENUM(NSUInteger, NSNumberFormatterPadPosition) {
    NSNumberFormatterPadBeforePrefix = 0,
    NSNumberFormatterPadAfterPrefix = 1,
    NSNumberFormatterPadBeforeSuffix = 2,
    NSNumberFormatterPadAfterSuffix = 3,
};

typedef NS_ENUM(NSUInteger, NSNumberFormatterRoundingMode) {
    NSNumberFormatterRoundCeiling = 0,
    NSNumberFormatterRoundFloor = 1,
    NSNumberFormatterRoundDown = 2,
    NSNumberFormatterRoundUp = 3,
    NSNumberFormatterRoundHalfEven = 4,
    NSNumberFormatterRoundHalfDown = 5,
    NSNumberFormatterRoundHalfUp = 6,
};

@interface NSNumberFormatter : NSFormatter {
    void *_formatter;
    NSMutableDictionary *_attributes;
    NSNumberFormatterStyle _numberStyle;
    NSLocale *_locale;
    NSString *_positiveFormat;
    NSString *_negativeFormat;
    NSString *_nilSymbol;
    NSNumber *_minimum;
    NSNumber *_maximum;
    NSNumberFormatterBehavior _behavior;
    BOOL _generatesDecimalNumbers;
    BOOL _allowsFloats;
    BOOL _lenient;
}

+ (NSNumberFormatterBehavior)defaultFormatterBehavior;
+ (void)setDefaultFormatterBehavior:(NSNumberFormatterBehavior)behavior;
+ (NSString *)localizedStringFromNumber:(NSNumber *)number numberStyle:(NSNumberFormatterStyle)style;

- (nullable NSString *)stringFromNumber:(NSNumber *)number;
- (nullable NSNumber *)numberFromString:(NSString *)string;
- (BOOL)getObjectValue:(out id _Nullable * _Nullable)object forString:(NSString *)string
                 range:(inout nullable NSRange *)range error:(out NSError * _Nullable * _Nullable)error;

@property NSNumberFormatterStyle numberStyle;
@property NSNumberFormatterBehavior formatterBehavior;
@property (null_resettable, copy) NSLocale *locale;
@property (nullable, copy) NSNumber *minimum;
@property (nullable, copy) NSNumber *maximum;
@property (nullable, copy) NSNumber *multiplier;
@property (null_resettable, copy) NSNumber *roundingIncrement;
@property NSNumberFormatterRoundingMode roundingMode;
@property NSNumberFormatterPadPosition paddingPosition;
@property BOOL allowsFloats;
@property BOOL generatesDecimalNumbers;
@property (getter=isLenient) BOOL lenient;

@property (copy) NSString *format;
@property (null_resettable, copy) NSString *positiveFormat;
@property (null_resettable, copy) NSString *negativeFormat;
@property (copy) NSString *nilSymbol;

@property (null_resettable, copy) NSString *decimalSeparator;
@property (null_resettable, copy) NSString *groupingSeparator;
@property (null_resettable, copy) NSString *currencyDecimalSeparator;
@property (null_resettable, copy) NSString *currencyGroupingSeparator;
@property (null_resettable, copy) NSString *percentSymbol;
@property (null_resettable, copy) NSString *perMillSymbol;
@property (null_resettable, copy) NSString *minusSign;
@property (null_resettable, copy) NSString *plusSign;
@property (null_resettable, copy) NSString *currencyCode;
@property (null_resettable, copy) NSString *currencySymbol;
@property (null_resettable, copy) NSString *internationalCurrencySymbol;
@property (null_resettable, copy) NSString *exponentSymbol;
@property (null_resettable, copy) NSString *zeroSymbol;
@property (null_resettable, copy) NSString *notANumberSymbol;
@property (null_resettable, copy) NSString *positiveInfinitySymbol;
@property (null_resettable, copy) NSString *positivePrefix;
@property (null_resettable, copy) NSString *positiveSuffix;
@property (null_resettable, copy) NSString *negativePrefix;
@property (null_resettable, copy) NSString *negativeSuffix;
@property (null_resettable, copy) NSString *paddingCharacter;

@property NSUInteger groupingSize;
@property NSUInteger secondaryGroupingSize;
@property NSUInteger formatWidth;
@property NSUInteger minimumIntegerDigits;
@property NSUInteger maximumIntegerDigits;
@property NSUInteger minimumFractionDigits;
@property NSUInteger maximumFractionDigits;
@property NSUInteger minimumSignificantDigits;
@property NSUInteger maximumSignificantDigits;

@property BOOL alwaysShowsDecimalSeparator;
@property BOOL usesGroupingSeparator;
@property BOOL usesSignificantDigits;

@end


NS_ASSUME_NONNULL_END

#endif /* NSNumberFormatter_h */
