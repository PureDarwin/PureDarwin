/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSDateFormatter_h
#define NSDateFormatter_h

#import <Foundation/NSFormatter.h>

@class NSDate, NSLocale, NSTimeZone, NSCalendar;

NS_ASSUME_NONNULL_BEGIN


typedef NS_ENUM(NSUInteger, NSDateFormatterStyle) {
    NSDateFormatterNoStyle     = 0,
    NSDateFormatterShortStyle  = 1,
    NSDateFormatterMediumStyle = 2,
    NSDateFormatterLongStyle   = 3,
    NSDateFormatterFullStyle   = 4,
};

@interface NSDateFormatter : NSFormatter {
    NSString *_dateFormat;
    NSDateFormatterStyle _dateStyle;
    NSDateFormatterStyle _timeStyle;
    NSLocale *_locale;
    NSTimeZone *_timeZone;
    NSCalendar *_calendar;
    NSInteger _formattingContext;
    BOOL _doesRelativeDateFormatting, _lenient;
    void *_cfFormatter;
}

+ (NSString *)dateFormatFromTemplate:(NSString *)tmplate options:(NSUInteger)opts locale:(NSLocale *)locale;
- (void)setLocalizedDateFormatFromTemplate:(NSString *)tmplate;

- (NSString *)dateFormat;
- (void)setDateFormat:(NSString *)format;
- (NSDateFormatterStyle)dateStyle;
- (void)setDateStyle:(NSDateFormatterStyle)style;
- (NSDateFormatterStyle)timeStyle;
- (void)setTimeStyle:(NSDateFormatterStyle)style;
- (NSLocale *)locale;
- (void)setLocale:(NSLocale *)locale;
- (NSTimeZone *)timeZone;
- (void)setTimeZone:(NSTimeZone *)timeZone;
- (NSCalendar *)calendar;
- (void)setCalendar:(NSCalendar *)calendar;
- (NSInteger)formattingContext;
- (void)setFormattingContext:(NSInteger)context;
- (BOOL)doesRelativeDateFormatting;
- (void)setDoesRelativeDateFormatting:(BOOL)flag;
- (BOOL)isLenient;
- (void)setLenient:(BOOL)flag;

- (NSString *)stringFromDate:(NSDate *)date;
- (nullable NSDate *)dateFromString:(NSString *)string;

@end


NS_ASSUME_NONNULL_END

#endif /* NSDateFormatter_h */
