/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// NSString's enumeration, localized case and search, folding, transform and encoding detection

#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCharacterSet.h>
#import <Foundation/NSData.h>
#import <Foundation/NSError.h>
#import <Foundation/FoundationErrors.h>
#import <Foundation/NSException.h>
#import <Foundation/NSLocale.h>
#import <Foundation/NSURL.h>
#include <CoreFoundation/CFLocale.h>
#include <CoreFoundation/CFString.h>
#include <CoreFoundation/CFStringEncodingExt.h>
#include <CoreFoundation/CFStringTokenizer.h>
#include <CoreFoundation/CFURL.h>
#include <stdlib.h>
#include <string.h>
#include <sys/xattr.h>

// the values are the ones CFStringTransform knows its own constants by
NSStringTransform const NSStringTransformStripCombiningMarks = @")kCFStringTransformStripCombiningMarks";
NSStringTransform const NSStringTransformToLatin = @")kCFStringTransformToLatin";
NSStringTransform const NSStringTransformFullwidthToHalfwidth = @")kCFStringTransformFullwidthHalfwidth";
NSStringTransform const NSStringTransformLatinToKatakana = @")kCFStringTransformLatinKatakana";
NSStringTransform const NSStringTransformLatinToHiragana = @")kCFStringTransformLatinHiragana";
NSStringTransform const NSStringTransformHiraganaToKatakana = @")kCFStringTransformHiraganaKatakana";
NSStringTransform const NSStringTransformMandarinToLatin = @")kCFStringTransformMandarinLatin";
NSStringTransform const NSStringTransformLatinToHangul = @")kCFStringTransformLatinHangul";
NSStringTransform const NSStringTransformLatinToArabic = @")kCFStringTransformLatinArabic";
NSStringTransform const NSStringTransformLatinToHebrew = @")kCFStringTransformLatinHebrew";
NSStringTransform const NSStringTransformLatinToThai = @")kCFStringTransformLatinThai";
NSStringTransform const NSStringTransformLatinToCyrillic = @")kCFStringTransformLatinCyrillic";
NSStringTransform const NSStringTransformLatinToGreek = @")kCFStringTransformLatinGreek";
NSStringTransform const NSStringTransformToXMLHex = @")kCFStringTransformToXMLHex";
NSStringTransform const NSStringTransformToUnicodeName = @")kCFStringTransformToUnicodeName";

typedef struct {
    NSRange substring;
    NSRange enclosing;
} PDStringUnit;

static NSRange clipped(NSUInteger from, NSUInteger to, NSRange range) {
    from = MAX(from, range.location);
    to = MIN(to, NSMaxRange(range));
    return NSMakeRange(from, to > from ? to - from : 0);
}

// the line, paragraph or character that holds INDEX, cut to RANGE
static PDStringUnit simpleUnit(NSString *string, NSUInteger index, NSStringEnumerationOptions unit, NSRange range) {
    PDStringUnit found;
    NSUInteger start, end, contentsEnd;

    if (unit == NSStringEnumerationByLines || unit == NSStringEnumerationByParagraphs) {
        if (unit == NSStringEnumerationByLines)
            [string getLineStart:&start end:&end contentsEnd:&contentsEnd forRange:NSMakeRange(index, 0)];
        else
            [string getParagraphStart:&start end:&end contentsEnd:&contentsEnd forRange:NSMakeRange(index, 0)];
        found.substring = clipped(start, contentsEnd, range);
        found.enclosing = clipped(start, end, range);
    } else {
        NSRange character = [string rangeOfComposedCharacterSequenceAtIndex:index];

        found.substring = clipped(character.location, NSMaxRange(character), range);
        found.enclosing = found.substring;
    }
    return found;
}

// the words or sentences of RANGE. Each encloses what follows it, the first also what comes before it
static PDStringUnit *tokenUnits(NSString *string, NSStringEnumerationOptions options, NSRange range, NSUInteger *count) {
    CFOptionFlags tokenUnit = (options & 0xff) == NSStringEnumerationByWords ? kCFStringTokenizerUnitWord
                                                                          : kCFStringTokenizerUnitSentence;
    CFLocaleRef locale = (options & NSStringEnumerationLocalized) ? CFLocaleCopyCurrent() : NULL;
    CFStringRef text = CFStringCreateCopy(NULL, (CFStringRef)string);
    CFStringTokenizerRef tokenizer = CFStringTokenizerCreate(NULL, text,
        CFRangeMake((CFIndex)range.location, (CFIndex)range.length), tokenUnit, locale);
    PDStringUnit *units = NULL;
    NSUInteger used = 0, capacity = 0;

    while (tokenizer != NULL && CFStringTokenizerAdvanceToNextToken(tokenizer) != kCFStringTokenizerTokenNone) {
        CFRange token = CFStringTokenizerGetCurrentTokenRange(tokenizer);

        if (token.location == kCFNotFound || token.length == 0)
            continue;
        if (used == capacity) {
            capacity = capacity != 0 ? capacity * 2 : 32;
            units = realloc(units, capacity * sizeof(*units));
        }
        units[used++].substring = NSMakeRange((NSUInteger)token.location, (NSUInteger)token.length);
    }
    for (NSUInteger i = 0; i < used; i++) {
        NSUInteger from = i == 0 ? range.location : units[i].substring.location;
        NSUInteger to = i + 1 == used ? NSMaxRange(range) : units[i + 1].substring.location;

        units[i].enclosing = NSMakeRange(from, to - from);
    }
    if (tokenizer != NULL)
        CFRelease(tokenizer);
    if (locale != NULL)
        CFRelease(locale);
    CFRelease(text);
    *count = used;
    return units;
}

static CFMutableStringRef mutableText(NSString *string) {
    return CFStringCreateMutableCopy(NULL, 0, (CFStringRef)string);
}

static NSString *finishedText(CFMutableStringRef text) {
    NSString *result = (NSString *)CFStringCreateCopy(NULL, text);

    CFRelease(text);
    return [result autorelease];
}

// what a byte order mark, the file's own note or the bytes themselves say, 0 when nothing fits
static NSStringEncoding detectedEncoding(NSData *data, NSString *path) {
    const unsigned char *bytes = [data bytes];
    NSUInteger length = [data length];
    char note[128];
    ssize_t noted;
    NSString *text;

    if (length >= 4 && (memcmp(bytes, "\xff\xfe\0\0", 4) == 0 || memcmp(bytes, "\0\0\xfe\xff", 4) == 0))
        return NSUTF32StringEncoding;
    if (length >= 2 && (memcmp(bytes, "\xff\xfe", 2) == 0 || memcmp(bytes, "\xfe\xff", 2) == 0))
        return NSUTF16StringEncoding;
    if (length >= 3 && memcmp(bytes, "\xef\xbb\xbf", 3) == 0)
        return NSUTF8StringEncoding;

    // a name and a CFStringEncoding number, the second part is the one that counts
    noted = path != nil ? getxattr([path fileSystemRepresentation], "com.apple.TextEncoding", note, sizeof(note) - 1, 0, 0)
                        : -1;
    if (noted > 0) {
        char *number;

        note[noted] = '\0';
        number = strchr(note, ';');
        if (number != NULL && number[1] != '\0') {
            CFStringEncoding encoding = (CFStringEncoding)strtoul(number + 1, NULL, 10);

            if (CFStringIsEncodingAvailable(encoding))
                return (NSStringEncoding)CFStringConvertEncodingToNSStringEncoding(encoding);
        }
    }
    text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    [text release];
    return text != nil ? NSUTF8StringEncoding : 0;
}

@implementation NSString (NSStringMethods)

- (void)enumerateSubstringsInRange:(NSRange)range options:(NSStringEnumerationOptions)options
                        usingBlock:(void (^)(NSString *substring, NSRange substringRange, NSRange enclosingRange,
                                             BOOL *stop))block {
    NSStringEnumerationOptions unit = options & 0xff;
    BOOL reverse = (options & NSStringEnumerationReverse) != 0;
    BOOL isToken = unit == NSStringEnumerationByWords || unit == NSStringEnumerationBySentences;
    BOOL stop = NO;
    PDStringUnit *tokens = NULL;
    NSUInteger count = 0, next = 0;

    if (range.location > [self length] || range.length > [self length] - range.location)
        [NSException raise:NSRangeException format:@"*** -[NSString %s]: range {%lu, %lu} out of bounds, length %lu",
                           sel_getName(_cmd), (unsigned long)range.location, (unsigned long)range.length,
                           (unsigned long)[self length]];
    if (block == nil)
        return;
    if (isToken)
        tokens = tokenUnits(self, options, range, &count);

    // the block may edit a mutable string inside the enclosing range, what lies after it then moves
    NSInteger moved = 0;

    while (!stop && (isToken ? next < count : range.length > 0)) {
        PDStringUnit found;
        NSUInteger before = [self length];
        NSInteger change;

        if (isToken) {
            found = tokens[reverse ? count - 1 - next : next];
            next++;
            found.substring.location += (NSUInteger)moved;
            found.enclosing.location += (NSUInteger)moved;
        } else {
            found = simpleUnit(self, reverse ? NSMaxRange(range) - 1 : range.location, unit, range);
        }
        @autoreleasepool {
            block((options & NSStringEnumerationSubstringNotRequired) ? nil : [self substringWithRange:found.substring],
                  found.substring, found.enclosing, &stop);
        }
        change = (NSInteger)[self length] - (NSInteger)before;
        if (!reverse)
            moved += change;
        if (!isToken) {
            range.length -= found.enclosing.length;
            if (!reverse)
                range.location = (NSUInteger)((NSInteger)NSMaxRange(found.enclosing) + change);
        }
    }
    free(tokens);
}

- (NSRange)rangeOfComposedCharacterSequencesForRange:(NSRange)range {
    NSUInteger length = [self length];
    NSRange first, last;

    if (range.location >= length)
        return range;
    first = [self rangeOfComposedCharacterSequenceAtIndex:range.location];
    if (range.length == 0)
        return first;
    last = [self rangeOfComposedCharacterSequenceAtIndex:MIN(NSMaxRange(range), length) - 1];
    return NSUnionRange(first, last);
}

- (NSString *)uppercaseStringWithLocale:(NSLocale *)locale {
    CFMutableStringRef text = mutableText(self);

    CFStringUppercase(text, (CFLocaleRef)locale);
    return finishedText(text);
}

- (NSString *)lowercaseStringWithLocale:(NSLocale *)locale {
    CFMutableStringRef text = mutableText(self);

    CFStringLowercase(text, (CFLocaleRef)locale);
    return finishedText(text);
}

- (NSString *)capitalizedStringWithLocale:(NSLocale *)locale {
    CFMutableStringRef text = mutableText(self);

    CFStringCapitalize(text, (CFLocaleRef)locale);
    return finishedText(text);
}

- (NSString *)localizedUppercaseString {
    return [self uppercaseStringWithLocale:[NSLocale currentLocale]];
}

- (NSString *)localizedLowercaseString {
    return [self lowercaseStringWithLocale:[NSLocale currentLocale]];
}

- (NSString *)localizedCapitalizedString {
    return [self capitalizedStringWithLocale:[NSLocale currentLocale]];
}

- (NSRange)rangeOfString:(NSString *)string options:(NSStringCompareOptions)options range:(NSRange)range
                  locale:(NSLocale *)locale {
    CFRange found;

    if (string == nil)
        [NSException raise:NSInvalidArgumentException format:@"*** -[NSString %s]: nil argument", sel_getName(_cmd)];
    if (!CFStringFindWithOptionsAndLocale((CFStringRef)self, (CFStringRef)string,
                                          CFRangeMake((CFIndex)range.location, (CFIndex)range.length),
                                          (CFStringCompareFlags)options, (CFLocaleRef)locale, &found))
        return NSMakeRange(NSNotFound, 0);
    return NSMakeRange((NSUInteger)found.location, (NSUInteger)found.length);
}

- (NSRange)localizedStandardRangeOfString:(NSString *)string {
    return [self rangeOfString:string options:NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch
                         range:NSMakeRange(0, [self length]) locale:[NSLocale currentLocale]];
}

- (BOOL)localizedStandardContainsString:(NSString *)string {
    return [self localizedStandardRangeOfString:string].location != NSNotFound;
}

- (BOOL)localizedCaseInsensitiveContainsString:(NSString *)string {
    return [self rangeOfString:string options:NSCaseInsensitiveSearch range:NSMakeRange(0, [self length])
                        locale:[NSLocale currentLocale]].location != NSNotFound;
}

- (NSComparisonResult)compare:(NSString *)string options:(NSStringCompareOptions)options range:(NSRange)range
                       locale:(id)locale {
    return (NSComparisonResult)CFStringCompareWithOptionsAndLocale((CFStringRef)self, (CFStringRef)string,
        CFRangeMake((CFIndex)range.location, (CFIndex)range.length), (CFStringCompareFlags)options, (CFLocaleRef)locale);
}

- (NSRange)rangeOfCharacterFromSet:(NSCharacterSet *)set options:(NSStringCompareOptions)options {
    return [self rangeOfCharacterFromSet:set options:options range:NSMakeRange(0, [self length])];
}

// subclasses that are not CF strings come here, the bridged class has its own
- (NSRange)rangeOfCharacterFromSet:(NSCharacterSet *)set options:(NSStringCompareOptions)options range:(NSRange)range {
    CFRange found;

    if (set == nil || !CFStringFindCharacterFromSet((CFStringRef)self, (CFCharacterSetRef)set,
                                                    CFRangeMake((CFIndex)range.location, (CFIndex)range.length),
                                                    (CFStringCompareFlags)options, &found))
        return NSMakeRange(NSNotFound, 0);
    return NSMakeRange((NSUInteger)found.location, (NSUInteger)found.length);
}

- (NSString *)commonPrefixWithString:(NSString *)string options:(NSStringCompareOptions)options {
    NSUInteger length = [self length], otherLength = [string length], at = 0, otherAt = 0;

    while (at < length && otherAt < otherLength) {
        NSRange mine = [self rangeOfComposedCharacterSequenceAtIndex:at];
        NSRange theirs = [string rangeOfComposedCharacterSequenceAtIndex:otherAt];

        if ([[self substringWithRange:mine] compare:[string substringWithRange:theirs]
                                            options:options & (NSCaseInsensitiveSearch | NSLiteralSearch)] != NSOrderedSame)
            break;
        at = NSMaxRange(mine);
        otherAt = NSMaxRange(theirs);
    }
    return [self substringToIndex:at];
}

- (NSString *)stringByFoldingWithOptions:(NSStringCompareOptions)options locale:(NSLocale *)locale {
    CFMutableStringRef text = mutableText(self);

    CFStringFold(text, (CFStringCompareFlags)options, (CFLocaleRef)locale);
    return finishedText(text);
}

- (NSString *)stringByApplyingTransform:(NSStringTransform)transform reverse:(BOOL)reverse {
    CFMutableStringRef text = mutableText(self);

    if (transform == nil || !CFStringTransform(text, NULL, (CFStringRef)transform, reverse)) {
        CFRelease(text);
        return nil;
    }
    return finishedText(text);
}

- (NSString *)stringByAddingPercentEscapesUsingEncoding:(NSStringEncoding)encoding {
    return [(NSString *)CFURLCreateStringByAddingPercentEscapes(NULL, (CFStringRef)self, NULL, NULL,
        CFStringConvertNSStringEncodingToEncoding(encoding)) autorelease];
}

- (BOOL)canBeConvertedToEncoding:(NSStringEncoding)encoding {
    return [self dataUsingEncoding:encoding allowLossyConversion:NO] != nil;
}

+ (NSString *)localizedNameOfStringEncoding:(NSStringEncoding)encoding {
    NSString *name = (NSString *)CFStringGetNameOfEncoding(CFStringConvertNSStringEncodingToEncoding(encoding));

    return name != nil ? name : @"";
}

- (BOOL)writeToURL:(NSURL *)url atomically:(BOOL)atomically encoding:(NSStringEncoding)encoding error:(NSError **)error {
    if (![url isFileURL]) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnsupportedSchemeError userInfo:nil];
        return NO;
    }
    return [self writeToFile:[url path] atomically:atomically encoding:encoding error:error];
}

- (instancetype)initWithContentsOfFile:(NSString *)path usedEncoding:(NSStringEncoding *)used error:(NSError **)error {
    NSData *data = [NSData dataWithContentsOfFile:path options:0 error:error];
    NSStringEncoding encoding;

    if (data == nil) {
        [self release];
        return nil;
    }
    encoding = detectedEncoding(data, path);
    if (encoding == NSUTF8StringEncoding && [data length] >= 3 && memcmp([data bytes], "\xef\xbb\xbf", 3) == 0)
        data = [data subdataWithRange:NSMakeRange(3, [data length] - 3)];
    self = encoding != 0 ? [self initWithData:data encoding:encoding] : ([self release], nil);
    if (self == nil) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileReadUnknownStringEncodingError userInfo:nil];
        return nil;
    }
    if (used != NULL)
        *used = encoding;
    return self;
}

- (instancetype)initWithContentsOfURL:(NSURL *)url usedEncoding:(NSStringEncoding *)used error:(NSError **)error {
    if (![url isFileURL]) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileReadUnsupportedSchemeError userInfo:nil];
        [self release];
        return nil;
    }
    return [self initWithContentsOfFile:[url path] usedEncoding:used error:error];
}

+ (instancetype)stringWithContentsOfFile:(NSString *)path usedEncoding:(NSStringEncoding *)used error:(NSError **)error {
    return [[[self alloc] initWithContentsOfFile:path usedEncoding:used error:error] autorelease];
}

+ (instancetype)stringWithContentsOfURL:(NSURL *)url usedEncoding:(NSStringEncoding *)used error:(NSError **)error {
    return [[[self alloc] initWithContentsOfURL:url usedEncoding:used error:error] autorelease];
}

@end
