/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSDateFormatter.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSString.h>
#import <Foundation/NSLocale.h>
#import <Foundation/NSTimeZone.h>
#import <Foundation/NSCalendar.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSError.h>
#import <Foundation/FoundationErrors.h>
#import <CoreFoundation/CFDateFormatter.h>
#import <CoreFoundation/CFNumber.h>
#include <objc/runtime.h>
#include <time.h>
#include <string.h>

@interface NSCalendar (PDSnapshot)
- (id)_snapshot;
@end
@interface NSTimeZone (PDSnapshot)
- (id)_snapshot;
@end

// formatting goes through CFDateFormatter and ICU, as Apple's does
// strftime is only the fallback when ICU cannot make a formatter

// the address keys the properties an app has set, there is no room in the object for them
static char customKey;

@implementation NSDateFormatter

- (void)dealloc {
    [self _invalidate];
    [_dateFormat release];
    [_locale release];
    [_timeZone release];
    [_calendar release];
    [super dealloc];
}

- (void)_invalidate {
    if (_cfFormatter != NULL) {
        CFRelease((CFDateFormatterRef)_cfFormatter);
        _cfFormatter = NULL;
    }
}

// built on first use and dropped whenever the format, styles or locale change
- (CFDateFormatterRef)_formatter {
    CFLocaleRef locale;

    if (_cfFormatter != NULL) {
        return (CFDateFormatterRef)_cfFormatter;
    }
    locale = _locale != nil ? (CFLocaleRef)CFRetain((CFLocaleRef)_locale) : CFLocaleCopyCurrent();
    _cfFormatter = (void *)CFDateFormatterCreate(kCFAllocatorDefault, locale,
                                                 (CFDateFormatterStyle)_dateStyle,
                                                 (CFDateFormatterStyle)_timeStyle);
    if (locale != NULL) {
        CFRelease(locale);
    }
    if (_cfFormatter != NULL && _calendar != nil) {
        CFDateFormatterSetProperty((CFDateFormatterRef)_cfFormatter, kCFDateFormatterCalendar, (CFTypeRef)[_calendar _snapshot]);
    }
    if (_cfFormatter != NULL && _timeZone != nil) {
        CFDateFormatterSetProperty((CFDateFormatterRef)_cfFormatter, kCFDateFormatterTimeZone, (CFTypeRef)[_timeZone _snapshot]);
    }
    if (_cfFormatter != NULL && _doesRelativeDateFormatting) {
        CFDateFormatterSetProperty((CFDateFormatterRef)_cfFormatter, kCFDateFormatterDoesRelativeDateFormattingKey, kCFBooleanTrue);
    }
    if (_cfFormatter != NULL && _lenient) {
        CFDateFormatterSetProperty((CFDateFormatterRef)_cfFormatter, kCFDateFormatterIsLenient, kCFBooleanTrue);
    }
    // what the app replaced itself, dates and symbols
    [(NSDictionary *)objc_getAssociatedObject(self, &customKey) enumerateKeysAndObjectsUsingBlock:^(id key, id value, BOOL *stop) {
        if (_cfFormatter != NULL)
            CFDateFormatterSetProperty((CFDateFormatterRef)_cfFormatter, (CFStringRef)key, (CFTypeRef)value);
    }];
    if (_cfFormatter != NULL && _dateFormat != nil) {
        CFDateFormatterSetFormat((CFDateFormatterRef)_cfFormatter, (CFStringRef)_dateFormat);
    }
    return (CFDateFormatterRef)_cfFormatter;
}

// a style-built formatter reports the pattern ICU picked for the locale
- (NSString *)dateFormat {
    CFDateFormatterRef formatter;

    if (_dateFormat != nil) {
        return _dateFormat;
    }
    formatter = [self _formatter];
    return formatter != NULL ? (NSString *)CFDateFormatterGetFormat(formatter) : nil;
}

- (void)setDateFormat:(NSString *)format {
    format = [format copy];
    [_dateFormat release];
    _dateFormat = format;
    [self _invalidate];
}

// the pattern ICU picks for the locale out of a skeleton such as "EEEMMMd jmm"
+ (NSString *)dateFormatFromTemplate:(NSString *)tmplate options:(NSUInteger)opts locale:(NSLocale *)locale {
    CFLocaleRef cfLocale = locale != nil ? (CFLocaleRef)CFRetain((CFLocaleRef)locale) : CFLocaleCopyCurrent();
    CFStringRef format = CFDateFormatterCreateDateFormatFromTemplate(kCFAllocatorDefault, (CFStringRef)tmplate, opts, cfLocale);

    if (cfLocale != NULL)
        CFRelease(cfLocale);
    return [(NSString *)format autorelease];
}

- (void)setLocalizedDateFormatFromTemplate:(NSString *)tmplate {
    NSString *format = [NSDateFormatter dateFormatFromTemplate:tmplate options:0 locale:_locale];

    if (format != nil)
        [self setDateFormat:format];
}

- (NSDateFormatterStyle)dateStyle { return _dateStyle; }
- (void)setDateStyle:(NSDateFormatterStyle)style {
    _dateStyle = style;
    [_dateFormat release];
    _dateFormat = nil;
    [self _invalidate];
}
- (NSDateFormatterStyle)timeStyle { return _timeStyle; }
- (void)setTimeStyle:(NSDateFormatterStyle)style {
    _timeStyle = style;
    [_dateFormat release];
    _dateFormat = nil;
    [self _invalidate];
}
- (NSLocale *)locale { return _locale; }

- (void)setLocale:(NSLocale *)locale {
    locale = [locale retain];
    [_locale release];
    _locale = locale;
    [self _invalidate];
}

// a formatter with no zone of its own formats in the system's
- (NSTimeZone *)timeZone {
    return _timeZone != nil ? _timeZone : [NSTimeZone systemTimeZone];
}

- (void)setTimeZone:(NSTimeZone *)timeZone {
    timeZone = [timeZone retain];
    [_timeZone release];
    _timeZone = timeZone;
    [self _invalidate];
}

- (NSCalendar *)calendar {
    return _calendar != nil ? _calendar : [NSCalendar currentCalendar];
}

- (void)setCalendar:(NSCalendar *)calendar {
    calendar = [calendar retain];
    [_calendar release];
    _calendar = calendar;
    [self _invalidate];
}

// the context only changes capitalisation in some languages, it is kept for the apps that read it back
- (NSInteger)formattingContext { return _formattingContext; }
- (void)setFormattingContext:(NSInteger)context { _formattingContext = context; }

- (BOOL)doesRelativeDateFormatting { return _doesRelativeDateFormatting; }
- (void)setDoesRelativeDateFormatting:(BOOL)flag {
    _doesRelativeDateFormatting = flag;
    [self _invalidate];
}

- (BOOL)isLenient { return _lenient; }
- (void)setLenient:(BOOL)flag {
    _lenient = flag;
    [self _invalidate];
}

- (id)_property:(CFStringRef)key {
    CFDateFormatterRef formatter = [self _formatter];

    return formatter != NULL ? [(id)CFDateFormatterCopyProperty(formatter, key) autorelease] : nil;
}

// nil goes back to what the locale has
- (void)_setProperty:(CFStringRef)key to:(id)value {
    NSMutableDictionary *custom = objc_getAssociatedObject(self, &customKey);

    if (custom == nil) {
        custom = [NSMutableDictionary dictionary];
        objc_setAssociatedObject(self, &customKey, custom, OBJC_ASSOCIATION_RETAIN);
    }
    value = [value copy];
    if (value != nil)
        [custom setObject:value forKey:(id)key];
    else
        [custom removeObjectForKey:(id)key];
    [value release];
    [self _invalidate];
}

#define PROPERTY(type, getter, Setter, key) \
    - (type *)getter { return [self _property:key]; } \
    - (void)set##Setter:(type *)value { [self _setProperty:key to:value]; }

PROPERTY(NSArray, eraSymbols, EraSymbols, kCFDateFormatterEraSymbols)
PROPERTY(NSArray, longEraSymbols, LongEraSymbols, kCFDateFormatterLongEraSymbols)
PROPERTY(NSArray, monthSymbols, MonthSymbols, kCFDateFormatterMonthSymbols)
PROPERTY(NSArray, shortMonthSymbols, ShortMonthSymbols, kCFDateFormatterShortMonthSymbols)
PROPERTY(NSArray, veryShortMonthSymbols, VeryShortMonthSymbols, kCFDateFormatterVeryShortMonthSymbols)
PROPERTY(NSArray, standaloneMonthSymbols, StandaloneMonthSymbols, kCFDateFormatterStandaloneMonthSymbols)
PROPERTY(NSArray, shortStandaloneMonthSymbols, ShortStandaloneMonthSymbols, kCFDateFormatterShortStandaloneMonthSymbols)
PROPERTY(NSArray, veryShortStandaloneMonthSymbols, VeryShortStandaloneMonthSymbols, kCFDateFormatterVeryShortStandaloneMonthSymbols)
PROPERTY(NSArray, weekdaySymbols, WeekdaySymbols, kCFDateFormatterWeekdaySymbols)
PROPERTY(NSArray, shortWeekdaySymbols, ShortWeekdaySymbols, kCFDateFormatterShortWeekdaySymbols)
PROPERTY(NSArray, veryShortWeekdaySymbols, VeryShortWeekdaySymbols, kCFDateFormatterVeryShortWeekdaySymbols)
PROPERTY(NSArray, standaloneWeekdaySymbols, StandaloneWeekdaySymbols, kCFDateFormatterStandaloneWeekdaySymbols)
PROPERTY(NSArray, shortStandaloneWeekdaySymbols, ShortStandaloneWeekdaySymbols, kCFDateFormatterShortStandaloneWeekdaySymbols)
PROPERTY(NSArray, veryShortStandaloneWeekdaySymbols, VeryShortStandaloneWeekdaySymbols, kCFDateFormatterVeryShortStandaloneWeekdaySymbols)
PROPERTY(NSArray, quarterSymbols, QuarterSymbols, kCFDateFormatterQuarterSymbols)
PROPERTY(NSArray, shortQuarterSymbols, ShortQuarterSymbols, kCFDateFormatterShortQuarterSymbols)
PROPERTY(NSArray, standaloneQuarterSymbols, StandaloneQuarterSymbols, kCFDateFormatterStandaloneQuarterSymbols)
PROPERTY(NSArray, shortStandaloneQuarterSymbols, ShortStandaloneQuarterSymbols, kCFDateFormatterShortStandaloneQuarterSymbols)
PROPERTY(NSString, AMSymbol, AMSymbol, kCFDateFormatterAMSymbol)
PROPERTY(NSString, PMSymbol, PMSymbol, kCFDateFormatterPMSymbol)
PROPERTY(NSDate, twoDigitStartDate, TwoDigitStartDate, kCFDateFormatterTwoDigitStartDate)
PROPERTY(NSDate, defaultDate, DefaultDate, kCFDateFormatterDefaultDate)
PROPERTY(NSDate, gregorianStartDate, GregorianStartDate, kCFDateFormatterGregorianStartDate)

// the fallback's strftime patterns for the common ICU ones
- (const char *)_strftimeFormat {
    if (_dateFormat != nil) {
        const char *pattern = [_dateFormat UTF8String];

        if (strcmp(pattern, "yyyy-MM-dd") == 0)          { return "%Y-%m-%d"; }
        if (strcmp(pattern, "yyyy-MM-dd HH:mm:ss") == 0) { return "%Y-%m-%d %H:%M:%S"; }
        if (strcmp(pattern, "HH:mm:ss") == 0)            { return "%H:%M:%S"; }
    }
    if (_dateStyle != NSDateFormatterNoStyle && _timeStyle != NSDateFormatterNoStyle) {
        return "%Y-%m-%d %H:%M:%S";
    }
    if (_timeStyle != NSDateFormatterNoStyle) {
        return "%H:%M:%S";
    }
    return "%Y-%m-%d";
}

- (NSString *)stringFromDate:(NSDate *)date {
    CFDateFormatterRef formatter;
    CFStringRef text;

    if (date == nil) {
        return nil;
    }
    formatter = [self _formatter];
    if (formatter != NULL) {
        text = CFDateFormatterCreateStringWithAbsoluteTime(kCFAllocatorDefault, formatter,
                                                           [date timeIntervalSinceReferenceDate]);
        return [(NSString *)text autorelease];
    }

    time_t seconds = (time_t)[date timeIntervalSince1970];
    struct tm broken;
    char buffer[128];

    if (localtime_r(&seconds, &broken) == NULL) {
        return nil;
    }
    if (strftime(buffer, sizeof(buffer), [self _strftimeFormat], &broken) == 0) {
        return nil;
    }
    return [NSString stringWithUTF8String:buffer];
}

- (NSDate *)dateFromString:(NSString *)string {
    CFDateFormatterRef formatter;
    CFAbsoluteTime when;

    if (string == nil) {
        return nil;
    }
    formatter = [self _formatter];
    if (formatter != NULL) {
        if (!CFDateFormatterGetAbsoluteTimeFromString(formatter, (CFStringRef)string, NULL, &when)) {
            return nil;
        }
        return [NSDate dateWithTimeIntervalSinceReferenceDate:when];
    }

    struct tm broken;
    memset(&broken, 0, sizeof(broken));
    broken.tm_isdst = -1;

    if (strptime([string UTF8String], [self _strftimeFormat], &broken) == NULL) {
        return nil;
    }
    return [NSDate dateWithTimeIntervalSince1970:(NSTimeInterval)mktime(&broken)];
}

// rangep says where to look, and afterwards what was used
- (BOOL)getObjectValue:(id *)object forString:(NSString *)string range:(NSRange *)rangep error:(NSError **)error {
    CFDateFormatterRef formatter = [self _formatter];
    CFRange used = rangep != NULL ? CFRangeMake((CFIndex)rangep->location, (CFIndex)rangep->length) : CFRangeMake(0, (CFIndex)[string length]);
    CFAbsoluteTime when;

    if (formatter == NULL || used.length <= 0 || used.location < 0 || used.location + used.length > (CFIndex)[string length]
        || !CFDateFormatterGetAbsoluteTimeFromString(formatter, (CFStringRef)string, &used, &when)) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFormattingError userInfo:nil];
        return NO;
    }
    if (object != NULL)
        *object = [NSDate dateWithTimeIntervalSinceReferenceDate:when];
    if (rangep != NULL)
        *rangep = NSMakeRange((NSUInteger)used.location, (NSUInteger)used.length);
    return YES;
}

- (BOOL)getObjectValue:(id *)object forString:(NSString *)string errorDescription:(NSString **)error {
    NSDate *date = [self dateFromString:string];

    if (date == nil) {
        if (error != NULL)
            *error = @"Formatting error.";
        return NO;
    }
    if (object != NULL)
        *object = date;
    return YES;
}

- (id)copyWithZone:(NSZone *)zone {
    NSDateFormatter *copy = [[[self class] allocWithZone:zone] init];
    NSDictionary *custom = objc_getAssociatedObject(self, &customKey);

    [copy setDateFormat:_dateFormat];
    copy->_dateStyle = _dateStyle;
    copy->_timeStyle = _timeStyle;
    [copy setLocale:_locale];
    [copy setTimeZone:_timeZone];
    [copy setCalendar:_calendar];
    copy->_formattingContext = _formattingContext;
    copy->_doesRelativeDateFormatting = _doesRelativeDateFormatting;
    copy->_lenient = _lenient;
    if (custom != nil)
        objc_setAssociatedObject(copy, &customKey, [NSMutableDictionary dictionaryWithDictionary:custom], OBJC_ASSOCIATION_RETAIN);
    [copy _invalidate];
    return copy;
}

- (NSString *)stringForObjectValue:(id)object {
    if (![object isKindOfClass:[NSDate class]]) {
        return nil;
    }
    return [self stringFromDate:object];
}

@end
