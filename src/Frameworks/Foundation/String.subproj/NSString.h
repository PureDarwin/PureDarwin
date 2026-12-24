/*
 * Copyright (C) 2026, Samuel Zormeister.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSString_h
#define NSString_h

#import <Foundation/NSObject.h>
#include <stdarg.h>
#import <Foundation/NSRange.h>

@class NSData, NSArray, NSError, NSURL, NSLocale;

NS_ASSUME_NONNULL_BEGIN


typedef unsigned short unichar;

typedef NS_OPTIONS(NSUInteger, NSStringEncodingConversionOptions) {
    NSStringEncodingConversionExternalRepresentation = 1,
    NSStringEncodingConversionAllowLossy = 2,
};

typedef NS_ENUM(NSUInteger, NSStringEncoding) {
    NSASCIIStringEncoding = 1,
    NSNEXTSTEPStringEncoding = 2,
    NSJapaneseEUCStringEncoding = 3,
    NSUTF8StringEncoding = 4,
    NSISOLatin1StringEncoding = 5,
    NSSymbolStringEncoding = 6,
    NSNonLossyASCIIStringEncoding = 7,
    NSShiftJISStringEncoding = 8,
    NSISOLatin2StringEncoding = 9,
    NSUnicodeStringEncoding = 10,
    NSWindowsCP1251StringEncoding = 11,
    NSWindowsCP1252StringEncoding = 12,
    NSWindowsCP1253StringEncoding = 13,
    NSWindowsCP1254StringEncoding = 14,
    NSWindowsCP1250StringEncoding = 15,
    NSISO2022JPStringEncoding = 21,
    NSMacOSRomanStringEncoding = 30,
    NSUTF16StringEncoding = NSUnicodeStringEncoding,
    NSUTF16BigEndianStringEncoding = 0x90000100,
    NSUTF16LittleEndianStringEncoding = 0x94000100,
    NSUTF32StringEncoding = 0x8c000100,
    NSUTF32BigEndianStringEncoding = 0x98000100,
    NSUTF32LittleEndianStringEncoding = 0x9c000100,
};

typedef NS_OPTIONS(NSUInteger, NSStringCompareOptions) {
    NSCaseInsensitiveSearch = 1,
    NSLiteralSearch         = 2,
    NSBackwardsSearch       = 4,
    NSAnchoredSearch        = 8,
    NSNumericSearch         = 64,
    NSDiacriticInsensitiveSearch = 128,
    NSWidthInsensitiveSearch = 256,
    NSForcedOrderingSearch  = 512,
    NSRegularExpressionSearch = 1024,
};

typedef NSString *NSStringTransform NS_EXTENSIBLE_STRING_ENUM;

typedef NS_OPTIONS(NSUInteger, NSStringEnumerationOptions) {
    NSStringEnumerationByLines = 0,
    NSStringEnumerationByParagraphs = 1,
    NSStringEnumerationByComposedCharacterSequences = 2,
    NSStringEnumerationByWords = 3,
    NSStringEnumerationBySentences = 4,
    NSStringEnumerationByCaretPositions = 5,
    NSStringEnumerationByDeletionClusters = 6,
    NSStringEnumerationReverse = 1UL << 8,
    NSStringEnumerationSubstringNotRequired = 1UL << 9,
    NSStringEnumerationLocalized = 1UL << 10,
};

@interface NSString : NSObject

+ (instancetype)stringWithUTF8String:(const char *)utf8String;
+ (instancetype)stringWithFormat:(NSString *)format, ...;
+ (nullable instancetype)stringWithContentsOfFile:(NSString *)path
                                          encoding:(NSStringEncoding)encoding
                                             error:(NSError * _Nullable * _Nullable)error;
+ (nullable instancetype)stringWithContentsOfFile:(NSString *)path;
+ (nullable instancetype)stringWithContentsOfURL:(NSURL *)url
                                         encoding:(NSStringEncoding)encoding
                                            error:(NSError * _Nullable * _Nullable)error;

- (instancetype)init;
- (instancetype)initWithString:(NSString *)string;
- (instancetype)initWithFormat:(NSString *)format, ...;
- (instancetype)initWithFormat:(NSString *)format arguments:(va_list)arguments;
- (instancetype)initWithCharactersNoCopy:(unichar *)characters length:(NSUInteger)length freeWhenDone:(BOOL)freeBuffer;
- (nullable NSString *)stringByRemovingPercentEncoding;
- (nullable NSString *)stringByAddingPercentEncodingWithAllowedCharacters:(NSCharacterSet *)allowedCharacters;
- (NSString *)precomposedStringWithCanonicalMapping;
- (NSString *)decomposedStringWithCanonicalMapping;
- (NSString *)precomposedStringWithCompatibilityMapping;
- (NSString *)decomposedStringWithCompatibilityMapping;
- (instancetype)initWithBytesNoCopy:(void *)bytes length:(NSUInteger)length encoding:(NSStringEncoding)encoding freeWhenDone:(BOOL)freeBuffer;
- (NSString *)stringByReplacingPercentEscapesUsingEncoding:(NSStringEncoding)encoding;
- (instancetype)initWithFormat:(NSString *)format locale:(id)locale, ...;
- (instancetype)initWithFormat:(NSString *)format locale:(id)locale arguments:(va_list)arguments;
+ (instancetype)localizedStringWithFormat:(NSString *)format, ...;
- (instancetype)initWithCharacters:(const unichar *)characters length:(NSUInteger)length;
- (instancetype)initWithCString:(const char *)cString encoding:(NSStringEncoding)encoding;
- (instancetype)initWithUTF8String:(const char *)utf8String;
- (nullable instancetype)initWithBytes:(const void *)bytes
                       length:(NSUInteger)length
                     encoding:(NSStringEncoding)encoding;
- (nullable instancetype)initWithContentsOfFile:(NSString *)path
                                        encoding:(NSStringEncoding)encoding
                                           error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initWithContentsOfFile:(NSString *)path;
- (nullable instancetype)initWithContentsOfURL:(NSURL *)url
                                       encoding:(NSStringEncoding)encoding
                                          error:(NSError * _Nullable * _Nullable)error;

- (BOOL)isEqualToString:(NSString *)other;
- (void)getLineStart:(NSUInteger *)startPtr end:(NSUInteger *)endPtr
         contentsEnd:(NSUInteger *)contentsEndPtr forRange:(NSRange)range;
- (void)getParagraphStart:(NSUInteger *)startPtr end:(NSUInteger *)endPtr
              contentsEnd:(NSUInteger *)contentsEndPtr forRange:(NSRange)range;
- (int)intValue;
- (NSInteger)integerValue;
- (long long)longLongValue;
- (float)floatValue;
- (double)doubleValue;
- (BOOL)boolValue;
- (NSComparisonResult)compare:(NSString *)other;
- (NSComparisonResult)caseInsensitiveCompare:(NSString *)other;
- (BOOL)hasPrefix:(NSString *)prefix;
- (BOOL)hasSuffix:(NSString *)suffix;
- (BOOL)containsString:(NSString *)string;
- (NSString *)lowercaseString;
- (NSString *)uppercaseString;
- (NSString *)capitalizedString;
- (NSString *)stringByTrimmingCharactersInSet:(NSCharacterSet *)set;
+ (instancetype)stringWithString:(NSString *)string;
+ (instancetype)stringWithCString:(const char *)cString encoding:(NSStringEncoding)encoding;
+ (instancetype)stringWithCString:(const char *)cString;
+ (NSStringEncoding)defaultCStringEncoding;
- (nullable const char *)cStringUsingEncoding:(NSStringEncoding)encoding NS_RETURNS_INNER_POINTER;
- (NSUInteger)lengthOfBytesUsingEncoding:(NSStringEncoding)encoding;
- (NSUInteger)maximumLengthOfBytesUsingEncoding:(NSStringEncoding)encoding;
- (BOOL)getCString:(char *)buffer maxLength:(NSUInteger)maxLength encoding:(NSStringEncoding)encoding;
- (NSRange)rangeOfCharacterFromSet:(NSCharacterSet *)set;
- (BOOL)writeToFile:(NSString *)path atomically:(BOOL)atomically;
- (BOOL)writeToFile:(NSString *)path atomically:(BOOL)atomically encoding:(NSStringEncoding)enc error:(NSError * _Nullable * _Nullable)error;
- (NSArray *)componentsSeparatedByCharactersInSet:(NSCharacterSet *)set;
- (NSString *)stringByReplacingCharactersInRange:(NSRange)range withString:(NSString *)replacement;
- (NSString *)stringByReplacingOccurrencesOfString:(NSString *)target withString:(NSString *)replacement;
- (NSString *)stringByReplacingOccurrencesOfString:(NSString *)target
                                        withString:(NSString *)replacement
                                           options:(NSStringCompareOptions)options
                                             range:(NSRange)range;
- (NSComparisonResult)compare:(NSString *)other options:(NSStringCompareOptions)options;
- (NSComparisonResult)compare:(NSString *)other
                      options:(NSStringCompareOptions)options
                        range:(NSRange)range;
- (NSComparisonResult)localizedCompare:(NSString *)other;
- (NSComparisonResult)localizedCaseInsensitiveCompare:(NSString *)other;
- (nullable NSData *)dataUsingEncoding:(NSStringEncoding)encoding;
- (nullable NSData *)dataUsingEncoding:(NSStringEncoding)encoding allowLossyConversion:(BOOL)lossy;
- (nullable instancetype)initWithData:(NSData *)data encoding:(NSStringEncoding)encoding;
+ (instancetype)stringWithCharacters:(const unichar *)characters length:(NSUInteger)length;

- (NSUInteger)length;
- (NSRange)rangeOfComposedCharacterSequenceAtIndex:(NSUInteger)index;
- (unichar)characterAtIndex:(NSUInteger)index;
- (void)getCharacters:(unichar *)buffer;
- (void)getCharacters:(unichar *)buffer range:(NSRange)range;
- (nullable const char *)UTF8String;
- (const char *)cString;
- (const char *)fileSystemRepresentation;
- (NSArray *)componentsSeparatedByString:(NSString *)separator;
- (NSRange)rangeOfString:(NSString *)string;
- (NSRange)lineRangeForRange:(NSRange)range;
- (NSRange)paragraphRangeForRange:(NSRange)range;
- (NSRange)rangeOfString:(NSString *)string options:(NSStringCompareOptions)options;
- (NSRange)rangeOfString:(NSString *)string
                 options:(NSStringCompareOptions)options
                   range:(NSRange)searchRange;
- (NSString *)substringWithRange:(NSRange)range;
- (NSString *)substringFromIndex:(NSUInteger)index;
- (NSString *)substringToIndex:(NSUInteger)index;
- (NSString *)stringByAppendingString:(NSString *)string;
- (NSString *)stringByPaddingToLength:(NSUInteger)newLength withString:(NSString *)padString startingAtIndex:(NSUInteger)padIndex;

- (BOOL)getBytes:(void *)buffer
       maxLength:(NSUInteger)maxBufferCount
      usedLength:(NSUInteger *)usedBufferCount
        encoding:(NSStringEncoding)encoding
         options:(NSStringEncodingConversionOptions)options
           range:(NSRange)range
  remainingRange:(NSRange *)leftover;

@end

FOUNDATION_EXPORT NSStringTransform const NSStringTransformStripCombiningMarks;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformToLatin;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformFullwidthToHalfwidth;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToKatakana;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToHiragana;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformHiraganaToKatakana;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformMandarinToLatin;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToHangul;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToArabic;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToHebrew;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToThai;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToCyrillic;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformLatinToGreek;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformToXMLHex;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformToUnicodeName;
FOUNDATION_EXPORT NSStringTransform const NSStringTransformStripDiacritics;

@interface NSString (NSStringMethods)
- (void)enumerateSubstringsInRange:(NSRange)range options:(NSStringEnumerationOptions)options
                        usingBlock:(void (^)(NSString * _Nullable substring, NSRange substringRange,
                                             NSRange enclosingRange, BOOL *stop))block;
- (NSRange)rangeOfComposedCharacterSequencesForRange:(NSRange)range;
@property (readonly, copy) NSString *localizedUppercaseString;
@property (readonly, copy) NSString *localizedLowercaseString;
@property (readonly, copy) NSString *localizedCapitalizedString;
- (NSString *)uppercaseStringWithLocale:(nullable NSLocale *)locale;
- (NSString *)lowercaseStringWithLocale:(nullable NSLocale *)locale;
- (NSString *)capitalizedStringWithLocale:(nullable NSLocale *)locale;
- (NSRange)rangeOfString:(NSString *)string options:(NSStringCompareOptions)options range:(NSRange)range
                  locale:(nullable NSLocale *)locale;
- (NSRange)localizedStandardRangeOfString:(NSString *)string;
- (BOOL)localizedStandardContainsString:(NSString *)string;
- (BOOL)localizedCaseInsensitiveContainsString:(NSString *)string;
- (NSComparisonResult)compare:(NSString *)string options:(NSStringCompareOptions)options range:(NSRange)range
                       locale:(nullable id)locale;
- (NSRange)rangeOfCharacterFromSet:(NSCharacterSet *)set options:(NSStringCompareOptions)options;
- (NSRange)rangeOfCharacterFromSet:(NSCharacterSet *)set options:(NSStringCompareOptions)options range:(NSRange)range;
- (NSString *)commonPrefixWithString:(NSString *)string options:(NSStringCompareOptions)options;
- (NSString *)stringByFoldingWithOptions:(NSStringCompareOptions)options locale:(nullable NSLocale *)locale;
- (nullable NSString *)stringByApplyingTransform:(NSStringTransform)transform reverse:(BOOL)reverse;
- (nullable NSString *)stringByAddingPercentEscapesUsingEncoding:(NSStringEncoding)encoding;
- (BOOL)canBeConvertedToEncoding:(NSStringEncoding)encoding;
+ (NSString *)localizedNameOfStringEncoding:(NSStringEncoding)encoding;
- (BOOL)writeToURL:(NSURL *)url atomically:(BOOL)atomically encoding:(NSStringEncoding)encoding
             error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initWithContentsOfFile:(NSString *)path usedEncoding:(nullable NSStringEncoding *)used
                                          error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initWithContentsOfURL:(NSURL *)url usedEncoding:(nullable NSStringEncoding *)used
                                         error:(NSError * _Nullable * _Nullable)error;
+ (nullable instancetype)stringWithContentsOfFile:(NSString *)path usedEncoding:(nullable NSStringEncoding *)used
                                            error:(NSError * _Nullable * _Nullable)error;
+ (nullable instancetype)stringWithContentsOfURL:(NSURL *)url usedEncoding:(nullable NSStringEncoding *)used
                                           error:(NSError * _Nullable * _Nullable)error;
@end


@interface NSMutableString : NSString

+ (instancetype)string;
+ (instancetype)stringWithCapacity:(NSUInteger)capacity;
- (instancetype)initWithCapacity:(NSUInteger)capacity;

- (void)appendString:(NSString *)string;
- (void)appendFormat:(NSString *)format, ...;
- (void)setString:(NSString *)string;
- (void)replaceCharactersInRange:(NSRange)range withString:(NSString *)string;
- (void)insertString:(NSString *)string atIndex:(NSUInteger)index;
- (void)deleteCharactersInRange:(NSRange)range;
- (NSUInteger)replaceOccurrencesOfString:(NSString *)target
                              withString:(NSString *)replacement
                                 options:(NSStringCompareOptions)options
                                   range:(NSRange)searchRange;

@end


typedef NSString *NSStringEncodingDetectionOptionsKey NS_TYPED_ENUM;

FOUNDATION_EXPORT NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionSuggestedEncodingsKey;
FOUNDATION_EXPORT NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionDisallowedEncodingsKey;
FOUNDATION_EXPORT NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionUseOnlySuggestedEncodingsKey;
FOUNDATION_EXPORT NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionAllowLossyKey;
FOUNDATION_EXPORT NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionFromWindowsKey;
FOUNDATION_EXPORT NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionLossySubstitutionKey;
FOUNDATION_EXPORT NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionLikelyLanguageKey;

@interface NSString (NSStringEncodingDetection)
+ (NSStringEncoding)stringEncodingForData:(NSData *)data
                          encodingOptions:(nullable NSDictionary *)options
                          convertedString:(NSString *_Nullable *_Nullable)string
                      usedLossyConversion:(nullable BOOL *)usedLossyConversion;
@end

NS_ASSUME_NONNULL_END

#endif /* NSString_h */
