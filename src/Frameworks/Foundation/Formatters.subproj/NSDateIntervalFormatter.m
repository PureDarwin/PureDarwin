/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// the date interval formatter, a thin layer over the one in CoreFoundation

#import <Foundation/NSCalendar.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSDateInterval.h>
#import <Foundation/NSDateIntervalFormatter.h>
#import <Foundation/NSLocale.h>
#import <Foundation/NSString.h>
#import <Foundation/NSTimeZone.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFDateIntervalFormatter.h>

#define FORMATTER ((CFDateIntervalFormatterRef)_formatter)

@implementation NSDateIntervalFormatter

- (instancetype)init {
    if ((self = [super init]) != nil)
        _formatter = CFDateIntervalFormatterCreate(kCFAllocatorDefault, NULL, kCFDateIntervalFormatterMediumStyle, kCFDateIntervalFormatterMediumStyle);
    return self;
}

- (void)dealloc {
    if (_formatter != NULL)
        CFRelease(_formatter);
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    NSDateIntervalFormatter *copy = [[[self class] allocWithZone:zone] init];

    CFRelease(copy->_formatter);
    copy->_formatter = CFDateIntervalFormatterCreateCopy(kCFAllocatorDefault, FORMATTER);
    return copy;
}

- (NSLocale *)locale {
    return [(NSLocale *)CFDateIntervalFormatterCopyLocale(FORMATTER) autorelease];
}

- (void)setLocale:(NSLocale *)locale {
    CFDateIntervalFormatterSetLocale(FORMATTER, (CFLocaleRef)locale);
}

- (NSCalendar *)calendar {
    return [(NSCalendar *)CFDateIntervalFormatterCopyCalendar(FORMATTER) autorelease];
}

- (void)setCalendar:(NSCalendar *)calendar {
    CFDateIntervalFormatterSetCalendar(FORMATTER, (CFCalendarRef)calendar);
}

- (NSTimeZone *)timeZone {
    return [(NSTimeZone *)CFDateIntervalFormatterCopyTimeZone(FORMATTER) autorelease];
}

- (void)setTimeZone:(NSTimeZone *)timeZone {
    CFDateIntervalFormatterSetTimeZone(FORMATTER, (CFTimeZoneRef)timeZone);
}

- (NSString *)dateTemplate {
    return [(NSString *)CFDateIntervalFormatterCopyDateTemplate(FORMATTER) autorelease];
}

- (void)setDateTemplate:(NSString *)dateTemplate {
    CFDateIntervalFormatterSetDateTemplate(FORMATTER, (CFStringRef)dateTemplate);
}

- (NSDateIntervalFormatterStyle)dateStyle {
    return (NSDateIntervalFormatterStyle)CFDateIntervalFormatterGetDateStyle(FORMATTER);
}

- (void)setDateStyle:(NSDateIntervalFormatterStyle)style {
    CFDateIntervalFormatterSetDateStyle(FORMATTER, (CFDateIntervalFormatterStyle)style);
}

- (NSDateIntervalFormatterStyle)timeStyle {
    return (NSDateIntervalFormatterStyle)CFDateIntervalFormatterGetTimeStyle(FORMATTER);
}

- (void)setTimeStyle:(NSDateIntervalFormatterStyle)style {
    CFDateIntervalFormatterSetTimeStyle(FORMATTER, (CFDateIntervalFormatterStyle)style);
}

- (NSString *)stringFromDate:(NSDate *)fromDate toDate:(NSDate *)toDate {
    if (fromDate == nil || toDate == nil)
        return @"";
    return [(NSString *)CFDateIntervalFormatterCreateStringFromDateToDate(FORMATTER, (CFDateRef)fromDate, (CFDateRef)toDate) autorelease];
}

- (NSString *)stringFromDateInterval:(NSDateInterval *)dateInterval {
    return dateInterval != nil ? [self stringFromDate:[dateInterval startDate] toDate:[dateInterval endDate]] : nil;
}

- (NSString *)stringForObjectValue:(id)object {
    return [object isKindOfClass:[NSDateInterval class]] ? [self stringFromDateInterval:object] : nil;
}

@end
