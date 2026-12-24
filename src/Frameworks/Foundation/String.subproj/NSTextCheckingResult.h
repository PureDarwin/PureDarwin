/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSTextCheckingResult_h
#define NSTextCheckingResult_h

#import <Foundation/NSObject.h>
@class NSArray;
#import <Foundation/NSRange.h>

@class NSString, NSArray, NSDictionary, NSOrthography, NSDate, NSTimeZone, NSURL, NSRegularExpression;

NS_ASSUME_NONNULL_BEGIN


typedef NS_OPTIONS(uint64_t, NSTextCheckingType) {
    NSTextCheckingTypeOrthography   = 1ULL << 0,
    NSTextCheckingTypeSpelling      = 1ULL << 1,
    NSTextCheckingTypeGrammar       = 1ULL << 2,
    NSTextCheckingTypeDate          = 1ULL << 3,
    NSTextCheckingTypeAddress       = 1ULL << 4,
    NSTextCheckingTypeLink          = 1ULL << 5,
    NSTextCheckingTypeQuote         = 1ULL << 6,
    NSTextCheckingTypeDash          = 1ULL << 7,
    NSTextCheckingTypeReplacement   = 1ULL << 8,
    NSTextCheckingTypeCorrection    = 1ULL << 9,
    NSTextCheckingTypeRegularExpression = 1ULL << 10,
    NSTextCheckingTypePhoneNumber   = 1ULL << 11,
    NSTextCheckingTypeTransitInformation = 1ULL << 12,
};

/* Callers spell the mask type plural. */
typedef uint64_t NSTextCheckingTypes;

// the system's own kinds are the low half, the high half is for the kinds an app makes up
enum : uint64_t {
    NSTextCheckingAllSystemTypes = 0xffffffffULL,
    NSTextCheckingAllCustomTypes = 0xffffffffULL << 32,
    NSTextCheckingAllTypes = NSTextCheckingAllSystemTypes | NSTextCheckingAllCustomTypes,
};

typedef NSString *NSTextCheckingKey NS_TYPED_EXTENSIBLE_ENUM;

// the parts of an address or of transit information
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingNameKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingJobTitleKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingOrganizationKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingStreetKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingCityKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingStateKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingZIPKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingCountryKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingPhoneKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingAirlineKey;
FOUNDATION_EXPORT NSTextCheckingKey const NSTextCheckingFlightKey;

@interface NSTextCheckingResult : NSObject <NSCopying> {
    NSTextCheckingType _resultType;
    NSRange _range;
    NSString *_replacementString;
    NSArray *_ranges;
    NSArray *_alternativeStrings;
    // the date, URL, phone number, components, details, orthography or expression the kind of result calls for
    id _value;
    NSTimeZone *_timeZone;
    double _duration;
}

+ (NSTextCheckingResult *)spellCheckingResultWithRange:(NSRange)range;
+ (NSTextCheckingResult *)grammarCheckingResultWithRange:(NSRange)range
                                                 details:(NSArray *)details;
+ (NSTextCheckingResult *)replacementCheckingResultWithRange:(NSRange)range
                                           replacementString:(NSString *)string;

- (NSTextCheckingType)resultType;
- (NSRange)range;
- (NSString *)replacementString;
+ (NSTextCheckingResult *)correctionCheckingResultWithRange:(NSRange)range
                                          replacementString:(NSString *)replacementString;
+ (NSTextCheckingResult *)correctionCheckingResultWithRange:(NSRange)range
                                          replacementString:(NSString *)replacementString
                                         alternativeStrings:(NSArray *)alternativeStrings;
- (NSArray *)alternativeStrings;

/* Regular-expression results carry the overall match at index 0 and one entry
 * per capture group after it. */
- (NSUInteger)numberOfRanges;
- (NSRange)rangeAtIndex:(NSUInteger)index;
- (NSRange)rangeWithName:(NSString *)name;
+ (NSTextCheckingResult *)regularExpressionCheckingResultWithRanges:(const NSRange *)ranges count:(NSUInteger)count
                                                  regularExpression:(NSRegularExpression *)regularExpression;
- (NSTextCheckingResult *)resultByAdjustingRangesWithOffset:(NSInteger)offset;

+ (NSTextCheckingResult *)orthographyCheckingResultWithRange:(NSRange)range orthography:(NSOrthography *)orthography;
+ (NSTextCheckingResult *)dateCheckingResultWithRange:(NSRange)range date:(NSDate *)date;
+ (NSTextCheckingResult *)dateCheckingResultWithRange:(NSRange)range date:(NSDate *)date timeZone:(NSTimeZone *)timeZone
                                             duration:(double)duration;
+ (NSTextCheckingResult *)addressCheckingResultWithRange:(NSRange)range components:(NSDictionary *)components;
+ (NSTextCheckingResult *)linkCheckingResultWithRange:(NSRange)range URL:(NSURL *)url;
+ (NSTextCheckingResult *)quoteCheckingResultWithRange:(NSRange)range replacementString:(NSString *)replacementString;
+ (NSTextCheckingResult *)dashCheckingResultWithRange:(NSRange)range replacementString:(NSString *)replacementString;
+ (NSTextCheckingResult *)phoneNumberCheckingResultWithRange:(NSRange)range phoneNumber:(NSString *)phoneNumber;
+ (NSTextCheckingResult *)transitInformationCheckingResultWithRange:(NSRange)range components:(NSDictionary *)components;

// each is nil for a result of another kind
@property (nullable, readonly, copy) NSOrthography *orthography;
@property (nullable, readonly, copy) NSArray *grammarDetails;
@property (nullable, readonly, copy) NSDate *date;
@property (nullable, readonly, copy) NSTimeZone *timeZone;
@property (readonly) double duration;
@property (nullable, readonly, copy) NSDictionary *components;
@property (nullable, readonly, copy) NSDictionary *addressComponents;
@property (nullable, readonly, copy) NSURL *URL;
@property (nullable, readonly, copy) NSString *phoneNumber;
@property (nullable, readonly, copy) NSRegularExpression *regularExpression;

@end


NS_ASSUME_NONNULL_END

#endif /* NSTextCheckingResult_h */
