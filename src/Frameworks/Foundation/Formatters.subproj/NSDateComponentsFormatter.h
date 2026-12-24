/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSDateComponentsFormatter_h
#define NSDateComponentsFormatter_h

#import <Foundation/NSCalendar.h>
#import <Foundation/NSFormatter.h>

@class NSDate, NSDateComponents;

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, NSDateComponentsFormatterUnitsStyle) {
    NSDateComponentsFormatterUnitsStylePositional = 0, // "1:10"
    NSDateComponentsFormatterUnitsStyleAbbreviated,    // "1h 10m"
    NSDateComponentsFormatterUnitsStyleShort,          // "1 hr, 10 min"
    NSDateComponentsFormatterUnitsStyleFull,           // "1 hour, 10 minutes"
    NSDateComponentsFormatterUnitsStyleSpellOut,       // "one hour, ten minutes"
    NSDateComponentsFormatterUnitsStyleBrief,          // "1hr 10min"
};

typedef NS_OPTIONS(NSUInteger, NSDateComponentsFormatterZeroFormattingBehavior) {
    NSDateComponentsFormatterZeroFormattingBehaviorNone = 0,
    NSDateComponentsFormatterZeroFormattingBehaviorDefault = 1 << 0,
    NSDateComponentsFormatterZeroFormattingBehaviorDropLeading = 1 << 1,
    NSDateComponentsFormatterZeroFormattingBehaviorDropMiddle = 1 << 2,
    NSDateComponentsFormatterZeroFormattingBehaviorDropTrailing = 1 << 3,
    NSDateComponentsFormatterZeroFormattingBehaviorDropAll = (1 << 1) | (1 << 2) | (1 << 3),
    NSDateComponentsFormatterZeroFormattingBehaviorPad = 1 << 16,
};

// amounts of time as text, from components, seconds or two dates
@interface NSDateComponentsFormatter : NSFormatter {
    NSDateComponentsFormatterUnitsStyle _unitsStyle;
    NSCalendarUnit _allowedUnits;
    NSDateComponentsFormatterZeroFormattingBehavior _zeroFormattingBehavior;
    NSCalendar *_calendar;
    NSDate *_referenceDate;
    NSInteger _maximumUnitCount;
    NSFormattingContext _formattingContext;
    BOOL _allowsFractionalUnits;
    BOOL _collapsesLargestUnit;
    BOOL _includesApproximationPhrase;
    BOOL _includesTimeRemainingPhrase;
}

+ (nullable NSString *)localizedStringFromDateComponents:(NSDateComponents *)components
                                              unitsStyle:(NSDateComponentsFormatterUnitsStyle)unitsStyle;
- (nullable NSString *)stringFromDateComponents:(NSDateComponents *)components;
- (nullable NSString *)stringFromDate:(NSDate *)startDate toDate:(NSDate *)endDate;
- (nullable NSString *)stringFromTimeInterval:(NSTimeInterval)ti;

@property NSDateComponentsFormatterUnitsStyle unitsStyle;
@property NSCalendarUnit allowedUnits;
@property NSDateComponentsFormatterZeroFormattingBehavior zeroFormattingBehavior;
@property (nullable, copy) NSCalendar *calendar;
@property (nullable, copy) NSDate *referenceDate;
@property BOOL allowsFractionalUnits;
@property NSInteger maximumUnitCount;
@property BOOL collapsesLargestUnit;
@property BOOL includesApproximationPhrase;
@property BOOL includesTimeRemainingPhrase;
@property NSFormattingContext formattingContext;

@end

NS_ASSUME_NONNULL_END

#endif /* NSDateComponentsFormatter_h */
