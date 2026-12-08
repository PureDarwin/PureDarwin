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

@class NSString, NSArray, NSDictionary, NSOrthography;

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
};

/* Callers spell the mask type plural. */
typedef uint64_t NSTextCheckingTypes;

@interface NSTextCheckingResult : NSObject <NSCopying> {
    NSTextCheckingType _resultType;
    NSRange _range;
    NSString *_replacementString;
    NSArray *_ranges;
    NSArray *_alternativeStrings;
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
+ (NSTextCheckingResult *)regularExpressionCheckingResultWithRanges:(NSArray *)ranges;
- (NSUInteger)numberOfRanges;
- (NSRange)rangeAtIndex:(NSUInteger)index;

@end


NS_ASSUME_NONNULL_END

#endif /* NSTextCheckingResult_h */
