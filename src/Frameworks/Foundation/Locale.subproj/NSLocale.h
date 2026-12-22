/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSLocale_h
#define NSLocale_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>

@class NSString, NSArray, NSDictionary, NSCharacterSet;

NS_ASSUME_NONNULL_BEGIN


typedef NSString *NSLocaleKey;

FOUNDATION_EXPORT NSLocaleKey const NSLocaleIdentifier;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleLanguageCode;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleCountryCode;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleScriptCode;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleVariantCode;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleExemplarCharacterSet;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleCalendar;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleCollationIdentifier;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleUsesMetricSystem;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleMeasurementSystem;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleDecimalSeparator;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleGroupingSeparator;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleCurrencySymbol;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleCurrencyCode;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleCollatorIdentifier;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleQuotationBeginDelimiterKey;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleQuotationEndDelimiterKey;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleAlternateQuotationBeginDelimiterKey;
FOUNDATION_EXPORT NSLocaleKey const NSLocaleAlternateQuotationEndDelimiterKey;

FOUNDATION_EXPORT NSString *const NSCurrentLocaleDidChangeNotification;

typedef NS_ENUM(NSUInteger, NSLocaleLanguageDirection) {
    NSLocaleLanguageDirectionUnknown = 0,
    NSLocaleLanguageDirectionLeftToRight = 1,
    NSLocaleLanguageDirectionRightToLeft = 2,
    NSLocaleLanguageDirectionTopToBottom = 3,
    NSLocaleLanguageDirectionBottomToTop = 4
};

/* Toll-free with CFLocale. */
@interface NSLocale : NSObject <NSCopying, NSSecureCoding>

+ (NSLocale *)currentLocale;
+ (NSLocale *)autoupdatingCurrentLocale;
+ (NSLocale *)systemLocale;
+ (instancetype)localeWithLocaleIdentifier:(NSString *)identifier;
+ (NSArray *)preferredLanguages;
+ (NSArray *)availableLocaleIdentifiers;
+ (NSArray *)ISOLanguageCodes;
+ (NSArray *)ISOCountryCodes;
+ (NSArray *)ISOCurrencyCodes;
+ (NSArray *)commonISOCurrencyCodes;
+ (NSString *)canonicalLocaleIdentifierFromString:(NSString *)string;
+ (NSString *)canonicalLanguageIdentifierFromString:(NSString *)string;
+ (NSDictionary *)componentsFromLocaleIdentifier:(NSString *)identifier;
+ (NSString *)localeIdentifierFromComponents:(NSDictionary *)dict;
+ (NSLocaleLanguageDirection)characterDirectionForLanguage:(NSString *)isoLangCode;
+ (NSLocaleLanguageDirection)lineDirectionForLanguage:(NSString *)isoLangCode;

- (instancetype)initWithLocaleIdentifier:(NSString *)identifier;

- (NSString *)localeIdentifier;
- (nullable id)objectForKey:(NSLocaleKey)key;
- (NSString *)displayNameForKey:(NSLocaleKey)key value:(id)value;
- (nullable NSString *)localizedStringForLocaleIdentifier:(NSString *)identifier;
- (nullable NSString *)localizedStringForLanguageCode:(NSString *)code;
- (nullable NSString *)localizedStringForCountryCode:(NSString *)code;
- (nullable NSString *)localizedStringForScriptCode:(NSString *)code;
- (nullable NSString *)localizedStringForVariantCode:(NSString *)code;
- (nullable NSString *)localizedStringForCollationIdentifier:(NSString *)identifier;
- (nullable NSString *)localizedStringForCollatorIdentifier:(NSString *)identifier;
- (nullable NSString *)localizedStringForCurrencyCode:(NSString *)code;
- (nullable NSString *)localizedStringForCalendarIdentifier:(NSString *)identifier;

@property (readonly, copy) NSString *languageCode;
@property (readonly, copy) NSString *countryCode;
@property (readonly, copy) NSString *scriptCode;
@property (readonly, copy) NSString *variantCode;
@property (readonly, copy) NSCharacterSet *exemplarCharacterSet;
@property (readonly, copy) NSString *collationIdentifier;
@property (readonly) BOOL usesMetricSystem;
@property (readonly, copy) NSString *decimalSeparator;
@property (readonly, copy) NSString *groupingSeparator;
@property (readonly, copy) NSString *currencySymbol;
@property (readonly, copy) NSString *currencyCode;
@property (readonly, copy) NSString *collatorIdentifier;
@property (readonly, copy) NSString *quotationBeginDelimiter;
@property (readonly, copy) NSString *quotationEndDelimiter;
@property (readonly, copy) NSString *alternateQuotationBeginDelimiter;
@property (readonly, copy) NSString *alternateQuotationEndDelimiter;

@end


NS_ASSUME_NONNULL_END

#endif /* NSLocale_h */
