/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSDateIntervalFormatter_h
#define NSDateIntervalFormatter_h

#import <Foundation/NSFormatter.h>

@class NSCalendar, NSDate, NSDateInterval, NSLocale, NSTimeZone;

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSUInteger, NSDateIntervalFormatterStyle) {
    NSDateIntervalFormatterNoStyle = 0,
    NSDateIntervalFormatterShortStyle = 1,
    NSDateIntervalFormatterMediumStyle = 2,
    NSDateIntervalFormatterLongStyle = 3,
    NSDateIntervalFormatterFullStyle = 4
};

// a span between two dates, naming only once what both have in common
@interface NSDateIntervalFormatter : NSFormatter {
    void *_formatter;
}

@property (null_resettable, copy) NSLocale *locale;
@property (null_resettable, copy) NSCalendar *calendar;
@property (null_resettable, copy) NSTimeZone *timeZone;
@property (null_resettable, copy) NSString *dateTemplate;
@property NSDateIntervalFormatterStyle dateStyle;
@property NSDateIntervalFormatterStyle timeStyle;

- (NSString *)stringFromDate:(NSDate *)fromDate toDate:(NSDate *)toDate;
- (nullable NSString *)stringFromDateInterval:(NSDateInterval *)dateInterval;

@end

NS_ASSUME_NONNULL_END

#endif /* NSDateIntervalFormatter_h */
