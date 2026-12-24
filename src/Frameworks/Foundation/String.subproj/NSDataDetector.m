/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// data detectors: one regular expression per kind of data, then checks that drop what does not hold up

#import <Foundation/NSDataDetector.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCalendar.h>
#import <Foundation/NSCharacterSet.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSError.h>
#import <Foundation/NSException.h>
#import <Foundation/NSString.h>
#import <Foundation/NSTimeZone.h>
#import <Foundation/NSURL.h>

#define kDetected (NSTextCheckingTypeDate | NSTextCheckingTypeAddress | NSTextCheckingTypeLink | NSTextCheckingTypePhoneNumber | NSTextCheckingTypeTransitInformation)

static NSString *const linkPattern =
    @"(?<![\\w@])(?:[a-z][a-z0-9+.-]*://[^\\s<>\"]+|mailto:[^\\s<>\"]+@[^\\s<>\"]+"
    @"|[a-z0-9._%+-]+@(?:[a-z0-9-]+\\.)+[a-z]{2,}"
    // without a scheme only a name under a well known domain counts, a.out or readme.txt are no links
    @"|(?:www\\.(?:[a-z0-9-]+\\.)+[a-z]{2,}|(?:[a-z0-9](?:[a-z0-9-]*[a-z0-9])?\\.)+(?:com|org|net|edu|gov|mil|int|info|io|dev|app|eu|uk|de|fr|nl|ch|at|ca|au|jp|us))"
    @"(?![\\w@])(?::\\d+)?(?:[/?#][^\\s<>\"]*)?)";

static NSString *const phonePattern =
    @"(?<![\\w.+/-])(?:\\+\\d{1,3}[ .-]?(?:\\(\\d{1,4}\\)[ .-]?)?\\d(?:[ .-]?\\d){5,13}"
    @"|(?:1[ .-])?(?:\\(\\d{3}\\) ?|\\d{3}[ .-])\\d{3}[ .-]\\d{4})(?![\\w/-]|\\.\\d)";

static NSString *const addressPattern =
    @"(?<!\\w)(\\d{1,6} (?:[NSEW]\\.? )?(?:[A-Z0-9][\\w'.-]* ){1,4}(?:Street|St|Avenue|Ave|Road|Rd|Boulevard|Blvd|Lane|Ln|Drive|Dr|Court|Ct|Way|Square|Sq|Place|Pl|Loop|Parkway|Pkwy|Highway|Hwy)\\b\\.?)"
    @"(?:,?\\s+([A-Z][A-Za-z.' -]*?),?\\s+([A-Z]{2})(?:\\s+(\\d{5}(?:-\\d{4})?))?\\b)?";

static NSString *const flightPattern = @"(?<!\\w)(?:[Ff]light|[Ff]lt\\.?)\\s+(?:([A-Z][A-Z0-9]|[0-9][A-Z])\\s?)(\\d{1,4})\\b";

#define MONTHS @"(jan(?:uary)?|feb(?:ruary)?|mar(?:ch)?|apr(?:il)?|may|june?|july?|aug(?:ust)?|sep(?:t(?:ember)?)?|oct(?:ober)?|nov(?:ember)?|dec(?:ember)?)\\.?"
#define CLOCK @"(\\d{1,2})(?::(\\d{2})(?::(\\d{2}))?)?(?:\\s?([ap])\\.?m\\b\\.?)?(?:\\s?(Z|UTC|GMT|[+-]\\d{2}:?\\d{2})(?![\\w:]))?"
// groups: 1-3 year first, 4-6 month name first, 7-9 day first, 10-12 slashes, 13 a word, then the time of day
static NSString *const datePattern =
    @"(?<![\\w/.:-])(?:(\\d{4})-(\\d{2})-(\\d{2})|" MONTHS @" (\\d{1,2})(?:st|nd|rd|th)?(?:,? (\\d{4}))?|"
    @"(\\d{1,2})(?:st|nd|rd|th|\\.)? " MONTHS @"(?:,? (\\d{4}))?|(\\d{1,2})/(\\d{1,2})/(\\d{4}|\\d{2})|(today|tomorrow|yesterday))(?![\\w/-]*\\w-|\\d|/)"
    @"(?:(?:,? at |,? |T)" CLOCK @")?";
static NSString *const timePattern = @"(?<![\\w/.:-])(\\d{1,2}):(\\d{2})(?::(\\d{2}))?\\s?([ap])\\.?m\\b";

static NSRegularExpression *expression(NSString *pattern) {
    static NSMutableDictionary *cache;

    @synchronized([NSDataDetector class]) {
        NSRegularExpression *found = [cache objectForKey:pattern];

        if (found == nil) {
            NSRegularExpressionOptions options = pattern == linkPattern || pattern == datePattern || pattern == timePattern ? NSRegularExpressionCaseInsensitive : 0;

            if (cache == nil)
                cache = [[NSMutableDictionary alloc] init];
            found = [NSRegularExpression regularExpressionWithPattern:pattern options:options error:NULL];
            [cache setObject:found forKey:pattern];
        }
        return found;
    }
}

static NSString *group(NSTextCheckingResult *match, NSUInteger index, NSString *string) {
    NSRange r = [match rangeAtIndex:index];

    return r.location != NSNotFound ? [string substringWithRange:r] : nil;
}

static NSInteger number(NSTextCheckingResult *match, NSUInteger index, NSString *string, NSInteger missing) {
    NSString *text = group(match, index, string);

    return text != nil ? [text integerValue] : missing;
}

// the punctuation that ends a sentence is not part of a link, and neither is a bracket it did not open
static NSRange withoutTail(NSString *string, NSRange range) {
    while (range.length > 0) {
        unichar last = [string characterAtIndex:NSMaxRange(range) - 1];
        NSString *text = [string substringWithRange:range];

        if (last == ')' && [[text componentsSeparatedByString:@"("] count] >= [[text componentsSeparatedByString:@")"] count])
            break;
        if ([@".,;:!?'*)]}" rangeOfString:[NSString stringWithCharacters:&last length:1]].location == NSNotFound)
            break;
        range.length--;
    }
    return range;
}

static NSTextCheckingResult *linkResult(NSTextCheckingResult *match, NSString *string) {
    NSRange range = withoutTail(string, [match range]);
    NSString *text = [string substringWithRange:range];
    NSURL *url;

    if ([text rangeOfString:@"://"].location == NSNotFound && ![[text lowercaseString] hasPrefix:@"mailto:"])
        text = [([text rangeOfString:@"@"].location != NSNotFound && [text rangeOfString:@"/"].location == NSNotFound ? @"mailto:" : @"http://") stringByAppendingString:text];
    url = [NSURL URLWithString:text];
    return url != nil ? [NSTextCheckingResult linkCheckingResultWithRange:range URL:url] : nil;
}

static NSInteger monthNumber(NSString *name) {
    static NSString *const months = @"janfebmaraprmayjunjulaugsepoctnovdec";

    return [months rangeOfString:[[name lowercaseString] substringToIndex:3]].location / 3 + 1;
}

// fills the time from the five groups that start at FIRST, NO when they are no time of day
static BOOL readClock(NSTextCheckingResult *match, NSUInteger first, NSString *string, NSDateComponents *parts, NSTimeZone **zone) {
    NSInteger hour = number(match, first, string, 12), minute = number(match, first + 1, string, 0), second = number(match, first + 2, string, 0);
    NSString *half = [group(match, first + 3, string) lowercaseString], *offset = first + 4 < [match numberOfRanges] ? group(match, first + 4, string) : nil;

    if (half != nil) {
        if (hour < 1 || hour > 12)
            return NO;
        hour = hour % 12 + ([half isEqual:@"p"] ? 12 : 0);
    }
    if (hour > 23 || minute > 59 || second > 60)
        return NO;
    if (offset != nil) {
        NSInteger seconds = 0;

        if ([offset hasPrefix:@"+"] || [offset hasPrefix:@"-"]) {
            NSString *digits = [offset stringByReplacingOccurrencesOfString:@":" withString:@""];
            NSInteger hhmm = [[digits substringFromIndex:1] integerValue];

            seconds = (hhmm / 100 * 3600 + hhmm % 100 * 60) * ([offset hasPrefix:@"-"] ? -1 : 1);
        }
        *zone = [NSTimeZone timeZoneForSecondsFromGMT:seconds];
    }
    [parts setHour:hour];
    [parts setMinute:minute];
    [parts setSecond:second];
    return YES;
}

static NSTextCheckingResult *dateResult(NSTextCheckingResult *match, NSString *string, BOOL timeOnly) {
    NSCalendar *calendar = [[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian] autorelease];
    NSDateComponents *now = [calendar components:NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay fromDate:[NSDate date]];
    NSDateComponents *parts = [[[NSDateComponents alloc] init] autorelease];
    NSInteger year = [now year], month = [now month], day = [now day], shift = 0;
    NSRange range = [match range];
    NSTimeZone *zone = nil;
    NSDate *date;

    if (timeOnly) {
        if (!readClock(match, 1, string, parts, &zone))
            return nil;
    } else {
        if (group(match, 1, string) != nil) {
            year = number(match, 1, string, 0), month = number(match, 2, string, 0), day = number(match, 3, string, 0);
        } else if (group(match, 4, string) != nil) {
            month = monthNumber(group(match, 4, string)), day = number(match, 5, string, 0), year = number(match, 6, string, year);
        } else if (group(match, 8, string) != nil) {
            month = monthNumber(group(match, 8, string)), day = number(match, 7, string, 0), year = number(match, 9, string, year);
        } else if (group(match, 10, string) != nil) {
            month = number(match, 10, string, 0), day = number(match, 11, string, 0), year = number(match, 12, string, 0);
            // a first number over twelve can only be the day
            if (month > 12) {
                NSInteger swap = month;
                month = day;
                day = swap;
            }
            if (year < 100)
                year += year < 70 ? 2000 : 1900;
        } else {
            NSString *word = [group(match, 13, string) lowercaseString];
            shift = [word isEqual:@"tomorrow"] ? 1 : [word isEqual:@"yesterday"] ? -1 : 0;
        }
        // a lone number after a date is no time of day, and a date without a time stands for noon
        BOOL hasClock = group(match, 14, string) != nil && (group(match, 15, string) != nil || group(match, 17, string) != nil);
        if (group(match, 14, string) != nil && !hasClock) {
            for (NSUInteger i = 1; i <= 13; i++) {
                NSRange r = [match rangeAtIndex:i];
                if (r.location != NSNotFound)
                    range.length = MAX(NSMaxRange(r), range.location) - range.location;
            }
        }
        if (!hasClock)
            [parts setHour:12];
        else if (!readClock(match, 14, string, parts, &zone))
            return nil;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31)
        return nil;
    [parts setYear:year];
    [parts setMonth:month];
    [parts setDay:day];
    if (zone != nil)
        [calendar setTimeZone:zone];
    date = [calendar dateFromComponents:parts];
    if (date == nil || [calendar component:NSCalendarUnitDay fromDate:date] != day)
        return nil;
    if (shift != 0)
        date = [calendar dateByAddingUnit:NSCalendarUnitDay value:shift toDate:date options:0];
    return zone != nil ? [NSTextCheckingResult dateCheckingResultWithRange:range date:date timeZone:zone duration:0]
                       : [NSTextCheckingResult dateCheckingResultWithRange:range date:date];
}

static NSTextCheckingResult *resultOfType(NSTextCheckingType type, NSTextCheckingResult *match, NSString *string, BOOL timeOnly) {
    NSMutableDictionary *parts = [NSMutableDictionary dictionary];
    NSString *text;

    switch (type) {
    case NSTextCheckingTypeLink:
        return linkResult(match, string);
    case NSTextCheckingTypeDate:
        return dateResult(match, string, timeOnly);
    case NSTextCheckingTypePhoneNumber:
        return [NSTextCheckingResult phoneNumberCheckingResultWithRange:[match range] phoneNumber:[string substringWithRange:[match range]]];
    case NSTextCheckingTypeAddress:
        if ((text = group(match, 1, string)) != nil)
            [parts setObject:text forKey:NSTextCheckingStreetKey];
        if ((text = group(match, 2, string)) != nil)
            [parts setObject:text forKey:NSTextCheckingCityKey];
        if ((text = group(match, 3, string)) != nil)
            [parts setObject:text forKey:NSTextCheckingStateKey];
        if ((text = group(match, 4, string)) != nil)
            [parts setObject:text forKey:NSTextCheckingZIPKey];
        return [NSTextCheckingResult addressCheckingResultWithRange:[match range] components:parts];
    default:
        [parts setObject:group(match, 1, string) forKey:NSTextCheckingAirlineKey];
        [parts setObject:group(match, 2, string) forKey:NSTextCheckingFlightKey];
        return [NSTextCheckingResult transitInformationCheckingResultWithRange:[match range] components:parts];
    }
}

@implementation NSDataDetector

+ (NSDataDetector *)dataDetectorWithTypes:(NSTextCheckingTypes)checkingTypes error:(NSError **)error {
    return [[[self alloc] initWithTypes:checkingTypes error:error] autorelease];
}

- (instancetype)initWithTypes:(NSTextCheckingTypes)checkingTypes error:(NSError **)error {
    if ((checkingTypes & kDetected) == 0) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:2048
                                     userInfo:[NSDictionary dictionaryWithObject:[NSNumber numberWithUnsignedLongLong:checkingTypes] forKey:@"NSInvalidValue"]];
        [self release];
        return nil;
    }
    if ((self = [super initWithPattern:@"(?!)" options:0 error:error]) != nil)
        _types = checkingTypes;
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    return [self initWithTypes:(NSTextCheckingTypes)[coder decodeInt64ForKey:@"NSCheckingTypes"] error:NULL];
}

- (void)encodeWithCoder:(NSCoder *)coder {
    [coder encodeInt64:(int64_t)_types forKey:@"NSCheckingTypes"];
}

- (NSTextCheckingTypes)checkingTypes {
    return _types;
}

- (BOOL)isEqual:(id)other {
    return other == self || ([other isKindOfClass:[NSDataDetector class]] && [other checkingTypes] == _types);
}

- (NSUInteger)hash {
    return (NSUInteger)_types;
}

- (void)enumerateMatchesInString:(NSString *)string
                         options:(NSMatchingOptions)options
                           range:(NSRange)range
                      usingBlock:(void (^)(NSTextCheckingResult *result, NSMatchingFlags flags, BOOL *stop))block {
    // where two kinds want the same text the one listed first keeps it
    const struct { NSTextCheckingType type; NSString *pattern; } kinds[] = {
        { NSTextCheckingTypeLink, linkPattern },
        { NSTextCheckingTypeAddress, addressPattern },
        { NSTextCheckingTypeTransitInformation, flightPattern },
        { NSTextCheckingTypeDate, datePattern },
        { NSTextCheckingTypeDate, timePattern },
        { NSTextCheckingTypePhoneNumber, phonePattern },
    };
    NSMutableArray *found = [NSMutableArray array];
    BOOL stop = NO;

    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        if ((_types & kinds[i].type) == 0)
            continue;
        for (NSTextCheckingResult *match in [expression(kinds[i].pattern) matchesInString:string options:options range:range]) {
            NSTextCheckingResult *result = resultOfType(kinds[i].type, match, string, kinds[i].pattern == timePattern);
            NSUInteger at = 0, end = [found count];

            if (result == nil)
                continue;
            // those found are in order and apart, so only the two neighbours can overlap
            while (at < end) {
                NSUInteger middle = at + (end - at) / 2;

                if ([[found objectAtIndex:middle] range].location < [result range].location)
                    at = middle + 1;
                else
                    end = middle;
            }
            if (at > 0 && NSIntersectionRange([[found objectAtIndex:at - 1] range], [result range]).length > 0)
                continue;
            if (at < [found count] && NSIntersectionRange([[found objectAtIndex:at] range], [result range]).length > 0)
                continue;
            [found insertObject:result atIndex:at];
        }
    }
    for (NSTextCheckingResult *result in found) {
        block(result, 0, &stop);
        if (stop)
            return;
    }
    if (options & NSMatchingReportCompletion)
        block(nil, NSMatchingCompleted, &stop);
}

@end
