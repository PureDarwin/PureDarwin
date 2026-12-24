/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// regular expressions with ICU's syntax, matched by the regular expression object in CoreFoundation

#import <Foundation/NSRegularExpression.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSError.h>
#import <Foundation/NSException.h>
#import <Foundation/NSString.h>
#import <Foundation/NSValue.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdlib.h>

// CoreFoundation's own interface, which it does not install a header for
typedef const struct ___CFRegularExpression *_CFRegularExpressionRef;
typedef void (*_CFRegularExpressionMatch)(void *context, CFRange *ranges, CFIndex count, CFOptionFlags flags, Boolean *stop);
extern CFStringRef _CFRegularExpressionCreateEscapedPattern(CFStringRef pattern);
extern _CFRegularExpressionRef _CFRegularExpressionCreate(CFAllocatorRef allocator, CFStringRef pattern, CFOptionFlags options, CFErrorRef *error);
extern CFIndex _CFRegularExpressionGetNumberOfCaptureGroups(_CFRegularExpressionRef regex);
extern CFIndex _CFRegularExpressionGetCaptureGroupNumberWithName(_CFRegularExpressionRef regex, CFStringRef name);
extern void _CFRegularExpressionEnumerateMatchesInString(_CFRegularExpressionRef regex, CFStringRef string, CFOptionFlags options,
                                                         CFRange range, void *context, _CFRegularExpressionMatch match);

struct enumeration {
    NSRegularExpression *expression;
    void (^block)(NSTextCheckingResult *result, NSMatchingFlags flags, BOOL *stop);
};

static void matched(void *info, CFRange *ranges, CFIndex count, CFOptionFlags flags, Boolean *stop) {
    struct enumeration *e = info;
    NSTextCheckingResult *result = nil;
    BOOL wantsStop = NO;

    // CFRange and NSRange have the same two words, and kCFNotFound becomes NSNotFound
    if (ranges != NULL && count > 0) {
        NSRange *copy = malloc(sizeof(NSRange) * count);

        for (CFIndex i = 0; i < count; i++)
            copy[i] = ranges[i].location == kCFNotFound ? NSMakeRange(NSNotFound, 0) : NSMakeRange(ranges[i].location, ranges[i].length);
        result = [NSTextCheckingResult regularExpressionCheckingResultWithRanges:copy count:count regularExpression:e->expression];
        free(copy);
    }
    e->block(result, flags, &wantsStop);
    *stop = wantsStop;
}

@implementation NSRegularExpression

+ (NSRegularExpression *)regularExpressionWithPattern:(NSString *)pattern
                                              options:(NSRegularExpressionOptions)options
                                                error:(NSError **)error {
    return [[[self alloc] initWithPattern:pattern options:options error:error] autorelease];
}

- (instancetype)initWithPattern:(NSString *)pattern
                        options:(NSRegularExpressionOptions)options
                          error:(NSError **)error {
    CFErrorRef failure = NULL;

    if (pattern == nil)
        [NSException raise:NSInvalidArgumentException format:@"%s: nil argument", sel_getName(_cmd)];
    if ((self = [super init]) == nil)
        return nil;
    _pattern = [pattern copy];
    _options = options;
    _compiled = (void *)_CFRegularExpressionCreate(kCFAllocatorDefault, (CFStringRef)_pattern, options, &failure);
    if (_compiled == NULL) {
        if (error != NULL)
            *error = [[(NSError *)failure retain] autorelease];
        if (failure != NULL)
            CFRelease(failure);
        [self release];
        return nil;
    }
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    return [self initWithPattern:[coder decodeObjectForKey:@"NSPattern"] options:[coder decodeIntegerForKey:@"NSOptions"] error:NULL];
}

- (void)encodeWithCoder:(NSCoder *)coder {
    [coder encodeObject:_pattern forKey:@"NSPattern"];
    [coder encodeInteger:_options forKey:@"NSOptions"];
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

- (void)dealloc {
    if (_compiled != NULL)
        CFRelease(_compiled);
    [_pattern release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

- (BOOL)isEqual:(id)other {
    return other == self || ([other isMemberOfClass:[self class]] && [[other pattern] isEqual:[self pattern]] && [other options] == [self options]);
}

- (NSUInteger)hash {
    return [_pattern hash] ^ _options;
}

- (NSString *)description {
    return [NSString stringWithFormat:@"%@ %@ 0x%lx", [super description], [self pattern], (unsigned long)[self options]];
}

- (NSString *)pattern {
    return _pattern;
}

- (NSRegularExpressionOptions)options {
    return _options;
}

- (NSUInteger)numberOfCaptureGroups {
    return _compiled != NULL ? _CFRegularExpressionGetNumberOfCaptureGroups(_compiled) : 0;
}

// the group a name stands for, NSNotFound when the pattern has no such name
- (NSUInteger)_captureGroupNumberWithName:(NSString *)name {
    CFIndex number = _compiled != NULL ? _CFRegularExpressionGetCaptureGroupNumberWithName(_compiled, (CFStringRef)name) : 0;

    return number > 0 ? (NSUInteger)number : NSNotFound;
}

+ (NSString *)escapedPatternForString:(NSString *)string {
    return [(NSString *)_CFRegularExpressionCreateEscapedPattern((CFStringRef)string) autorelease];
}

// a template gives a meaning to the backslash and the dollar sign only
+ (NSString *)escapedTemplateForString:(NSString *)string {
    NSString *escaped = [string stringByReplacingOccurrencesOfString:@"\\" withString:@"\\\\"];

    return [escaped stringByReplacingOccurrencesOfString:@"$" withString:@"\\$"];
}

// the method every other matching method calls, so a subclass overrides just this one
- (void)enumerateMatchesInString:(NSString *)string
                         options:(NSMatchingOptions)options
                           range:(NSRange)range
                      usingBlock:(void (^)(NSTextCheckingResult *result, NSMatchingFlags flags, BOOL *stop))block {
    struct enumeration context = { self, block };

    if (string == nil)
        [NSException raise:NSInvalidArgumentException format:@"%s: nil argument", sel_getName(_cmd)];
    if (NSMaxRange(range) > [string length] || NSMaxRange(range) < range.location)
        [NSException raise:NSRangeException format:@"%s: Range or index out of bounds", sel_getName(_cmd)];
    _CFRegularExpressionEnumerateMatchesInString(_compiled, (CFStringRef)string, options, CFRangeMake(range.location, range.length), &context, matched);
}

#define kConvenienceOptions(options) ((options) & ~(NSMatchingOptions)(NSMatchingReportProgress | NSMatchingReportCompletion))

- (NSArray *)matchesInString:(NSString *)string options:(NSMatchingOptions)options range:(NSRange)range {
    NSMutableArray *results = [NSMutableArray array];

    [self enumerateMatchesInString:string options:kConvenienceOptions(options) range:range
                        usingBlock:^(NSTextCheckingResult *result, NSMatchingFlags flags, BOOL *stop) {
        if (result != nil)
            [results addObject:result];
    }];
    return results;
}

- (NSUInteger)numberOfMatchesInString:(NSString *)string options:(NSMatchingOptions)options range:(NSRange)range {
    __block NSUInteger count = 0;

    [self enumerateMatchesInString:string options:kConvenienceOptions(options) range:range
                        usingBlock:^(NSTextCheckingResult *result, NSMatchingFlags flags, BOOL *stop) {
        if (result != nil)
            count++;
    }];
    return count;
}

- (NSTextCheckingResult *)firstMatchInString:(NSString *)string options:(NSMatchingOptions)options range:(NSRange)range {
    __block NSTextCheckingResult *first = nil;

    [self enumerateMatchesInString:string options:kConvenienceOptions(options) range:range
                        usingBlock:^(NSTextCheckingResult *result, NSMatchingFlags flags, BOOL *stop) {
        first = [result retain];
        *stop = YES;
    }];
    return [first autorelease];
}

- (NSRange)rangeOfFirstMatchInString:(NSString *)string options:(NSMatchingOptions)options range:(NSRange)range {
    NSTextCheckingResult *match = [self firstMatchInString:string options:options range:range];

    return match != nil ? [match range] : NSMakeRange(NSNotFound, 0);
}

// TEMPLATE with $n replaced by the match's groups, a backslash escapes the next character
// digits belong to the number for as long as it names a group the pattern has
- (NSString *)replacementStringForResult:(NSTextCheckingResult *)result
                                inString:(NSString *)string
                                  offset:(NSInteger)offset
                                template:(NSString *)templ {
    NSMutableString *out = [NSMutableString string];
    NSUInteger length = [templ length], groups = [result numberOfRanges];

    for (NSUInteger i = 0; i < length; i++) {
        unichar c = [templ characterAtIndex:i];

        if (c == '\\' && i + 1 < length) {
            c = [templ characterAtIndex:++i];
        } else if (c == '$' && i + 1 < length && [templ characterAtIndex:i + 1] >= '0' && [templ characterAtIndex:i + 1] <= '9') {
            NSUInteger group = [templ characterAtIndex:++i] - '0';

            while (i + 1 < length && [templ characterAtIndex:i + 1] >= '0' && [templ characterAtIndex:i + 1] <= '9' &&
                   group * 10 + [templ characterAtIndex:i + 1] - '0' < groups)
                group = group * 10 + [templ characterAtIndex:++i] - '0';
            if (group < groups && [result rangeAtIndex:group].location != NSNotFound) {
                NSRange r = [result rangeAtIndex:group];

                [out appendString:[string substringWithRange:NSMakeRange(r.location + offset, r.length)]];
            }
            continue;
        }
        [out appendString:[NSString stringWithCharacters:&c length:1]];
    }
    return out;
}

- (NSUInteger)replaceMatchesInString:(NSMutableString *)string options:(NSMatchingOptions)options range:(NSRange)range
                        withTemplate:(NSString *)templ {
    NSString *original = [[string copy] autorelease];
    NSArray *matches = [self matchesInString:original options:options range:range];
    NSInteger offset = 0;

    for (NSTextCheckingResult *match in matches) {
        NSRange r = [match range];
        NSString *replacement = [self replacementStringForResult:match inString:original offset:0 template:templ];

        [string replaceCharactersInRange:NSMakeRange(r.location + offset, r.length) withString:replacement];
        offset += (NSInteger)[replacement length] - (NSInteger)r.length;
    }
    return [matches count];
}

- (NSString *)stringByReplacingMatchesInString:(NSString *)string options:(NSMatchingOptions)options range:(NSRange)range
                                  withTemplate:(NSString *)templ {
    NSMutableString *result = [[string mutableCopy] autorelease];

    [self replaceMatchesInString:result options:options range:range withTemplate:templ];
    return result;
}

@end
