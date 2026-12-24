/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// finding out which encoding some bytes are in, ICU's detector does the guessing

#import <Foundation/NSArray.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSString.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFStringEncodingExt.h>
#include <string.h>
#include <unicode/ucsdet.h>

NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionSuggestedEncodingsKey = @"NSStringEncodingDetectionSuggestedEncodingsKey";
NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionDisallowedEncodingsKey = @"NSStringEncodingDetectionDisallowedEncodingsKey";
NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionUseOnlySuggestedEncodingsKey = @"NSStringEncodingDetectionUseOnlySuggestedEncodingsKey";
NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionAllowLossyKey = @"NSStringEncodingDetectionAllowLossyKey";
NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionFromWindowsKey = @"NSStringEncodingDetectionFromWindowsKey";
NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionLossySubstitutionKey = @"NSStringEncodingDetectionLossySubstitutionKey";
NSStringEncodingDetectionOptionsKey const NSStringEncodingDetectionLikelyLanguageKey = @"NSStringEncodingDetectionLikelyLanguageKey";

static NSString *decoded(NSData *data, NSStringEncoding encoding) {
    return [[[NSString alloc] initWithData:data encoding:encoding] autorelease];
}

// ICU calls every single byte text ISO 8859, on Windows it is the matching code page
static NSStringEncoding windowsForm(NSStringEncoding encoding) {
    static const struct { CFStringEncoding iso, windows; } pairs[] = {
        { kCFStringEncodingISOLatin1, kCFStringEncodingWindowsLatin1 },          { kCFStringEncodingISOLatin2, kCFStringEncodingWindowsLatin2 },
        { kCFStringEncodingISOLatinCyrillic, kCFStringEncodingWindowsCyrillic }, { kCFStringEncodingISOLatinArabic, kCFStringEncodingWindowsArabic },
        { kCFStringEncodingISOLatinGreek, kCFStringEncodingWindowsGreek },       { kCFStringEncodingISOLatinHebrew, kCFStringEncodingWindowsHebrew },
        { kCFStringEncodingISOLatin5, kCFStringEncodingWindowsLatin5 },
    };

    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        if (CFStringConvertNSStringEncodingToEncoding(encoding) == pairs[i].iso)
            return CFStringConvertEncodingToNSStringEncoding(pairs[i].windows);
    }
    return encoding;
}

// ICU's guesses for DATA, the likeliest first, those for LANGUAGE in front of the others
static NSArray *guesses(NSData *data, NSString *language, BOOL fromWindows) {
    NSMutableArray *list = [NSMutableArray array];
    UErrorCode status = U_ZERO_ERROR;
    UCharsetDetector *detector = ucsdet_open(&status);
    const UCharsetMatch **matches;
    int32_t count = 0;
    NSUInteger preferred = 0;

    ucsdet_setText(detector, [data bytes], (int32_t)MIN([data length], 1 << 20), &status);
    matches = ucsdet_detectAll(detector, &count, &status);
    for (int32_t i = 0; U_SUCCESS(status) && i < count; i++) {
        const char *name = ucsdet_getName(matches[i], &status), *spoken = ucsdet_getLanguage(matches[i], &status);
        CFStringRef charset = name != NULL ? CFStringCreateWithCString(NULL, name, kCFStringEncodingASCII) : NULL;
        CFStringEncoding encoding = charset != NULL ? CFStringConvertIANACharSetNameToEncoding(charset) : kCFStringEncodingInvalidId;
        NSNumber *number;

        if (charset != NULL)
            CFRelease(charset);
        if (encoding == kCFStringEncodingInvalidId)
            continue;
        // Cocoa's Shift JIS constant stands for the Windows variant
        if (encoding == kCFStringEncodingShiftJIS)
            encoding = kCFStringEncodingDOSJapanese;
        number = [NSNumber numberWithUnsignedInteger:CFStringConvertEncodingToNSStringEncoding(encoding)];
        if (fromWindows)
            number = [NSNumber numberWithUnsignedInteger:windowsForm([number unsignedIntegerValue])];
        if ([list containsObject:number])
            continue;
        if ([language length] >= 2 && spoken != NULL && strncmp(spoken, [language UTF8String], 2) == 0)
            [list insertObject:number atIndex:preferred++];
        else
            [list addObject:number];
    }
    ucsdet_close(detector);
    return list;
}

static NSStringEncoding byteOrderMark(const unsigned char *bytes, NSUInteger length) {
    if (length >= 3 && memcmp(bytes, "\xEF\xBB\xBF", 3) == 0)
        return NSUTF8StringEncoding;
    if (length >= 4 && (memcmp(bytes, "\xFF\xFE\0\0", 4) == 0 || memcmp(bytes, "\0\0\xFE\xFF", 4) == 0))
        return NSUTF32StringEncoding;
    if (length >= 2 && (memcmp(bytes, "\xFF\xFE", 2) == 0 || memcmp(bytes, "\xFE\xFF", 2) == 0))
        return NSUTF16StringEncoding;
    return 0;
}

@implementation NSString (NSStringEncodingDetection)

+ (NSStringEncoding)stringEncodingForData:(NSData *)data
                          encodingOptions:(NSDictionary *)options
                          convertedString:(NSString **)string
                      usedLossyConversion:(BOOL *)usedLossyConversion {
    NSArray *suggested = [options objectForKey:NSStringEncodingDetectionSuggestedEncodingsKey];
    NSArray *disallowed = [options objectForKey:NSStringEncodingDetectionDisallowedEncodingsKey];
    NSNumber *lossy = [options objectForKey:NSStringEncodingDetectionAllowLossyKey];
    NSString *substitute = [options objectForKey:NSStringEncodingDetectionLossySubstitutionKey];
    BOOL onlySuggested = [[options objectForKey:NSStringEncodingDetectionUseOnlySuggestedEncodingsKey] boolValue];
    NSStringEncoding mark = byteOrderMark([data bytes], [data length]);
    NSMutableArray *candidates = [NSMutableArray array];

    if (string != NULL)
        *string = nil;
    if (usedLossyConversion != NULL)
        *usedLossyConversion = NO;
    if (data == nil)
        return 0;
    if (mark != 0)
        [candidates addObject:[NSNumber numberWithUnsignedInteger:mark]];
    // text that is valid UTF-8 is hardly ever anything else, plain ASCII with escapes may be ISO 2022
    if (memchr([data bytes], 0x1b, [data length]) == NULL && memchr([data bytes], 0, [data length]) == NULL)
        [candidates addObject:[NSNumber numberWithUnsignedInteger:NSUTF8StringEncoding]];
    if (suggested != nil)
        [candidates addObjectsFromArray:suggested];
    if (onlySuggested && [suggested count] > 0) {
        for (NSUInteger i = [candidates count]; i-- > 0;) {
            if (![suggested containsObject:[candidates objectAtIndex:i]])
                [candidates removeObjectAtIndex:i];
        }
    } else {
        [candidates addObjectsFromArray:guesses(data, [options objectForKey:NSStringEncodingDetectionLikelyLanguageKey],
                                                [[options objectForKey:NSStringEncodingDetectionFromWindowsKey] boolValue])];
    }
    for (NSUInteger i = [candidates count]; i-- > 0;) {
        if ([disallowed containsObject:[candidates objectAtIndex:i]])
            [candidates removeObjectAtIndex:i];
    }
    for (NSNumber *candidate in candidates) {
        NSString *text = decoded(data, [candidate unsignedIntegerValue]);

        if (text == nil)
            continue;
        if (string != NULL)
            *string = text;
        return [candidate unsignedIntegerValue];
    }
    // nothing fits as it is, so the likeliest one with what it cannot read replaced
    if ((lossy == nil || [lossy boolValue]) && [candidates count] > 0) {
        NSStringEncoding encoding = [[candidates objectAtIndex:0] unsignedIntegerValue];
        const unsigned char *bytes = [data bytes];
        NSUInteger length = [data length], at = 0;
        NSMutableString *text = [NSMutableString string];

        while (at < length) {
            NSUInteger take = MIN((NSUInteger)4, length - at);
            NSString *piece = nil;

            // the shortest run of bytes that reads as a character
            for (NSUInteger n = 1; n <= take && piece == nil; n++) {
                piece = [[[NSString alloc] initWithBytes:bytes + at length:n encoding:encoding] autorelease];
                if (piece != nil)
                    at += n;
            }
            if (piece == nil) {
                at++;
                piece = substitute != nil ? substitute : @"\ufffd";
            }
            [text appendString:piece];
        }
        if (string != NULL)
            *string = text;
        if (usedLossyConversion != NULL)
            *usedLossyConversion = YES;
        return encoding;
    }
    return 0;
}

@end
