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
#import <CoreFoundation/CFDateFormatter.h>
#import <CoreFoundation/CFNumber.h>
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

- (NSString *)stringForObjectValue:(id)object {
    if (![object isKindOfClass:[NSDate class]]) {
        return nil;
    }
    return [self stringFromDate:object];
}

@end
