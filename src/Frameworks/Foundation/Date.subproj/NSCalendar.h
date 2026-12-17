/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSCalendar_h
#define NSCalendar_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>
#import <Foundation/NSRange.h>
#import <Foundation/NSDate.h>

@class NSString, NSArray, NSLocale, NSTimeZone, NSCalendar;

NS_ASSUME_NONNULL_BEGIN


typedef NSString *NSCalendarIdentifier;

FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierGregorian;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierBuddhist;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierChinese;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierCoptic;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierEthiopicAmeteMihret;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierEthiopicAmeteAlem;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierHebrew;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierISO8601;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierIndian;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierIslamic;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierIslamicCivil;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierJapanese;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierPersian;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierRepublicOfChina;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierIslamicTabular;
FOUNDATION_EXPORT NSCalendarIdentifier const NSCalendarIdentifierIslamicUmmAlQura;

FOUNDATION_EXPORT NSString *const NSGregorianCalendar;
FOUNDATION_EXPORT NSString *const NSBuddhistCalendar;
FOUNDATION_EXPORT NSString *const NSChineseCalendar;
FOUNDATION_EXPORT NSString *const NSHebrewCalendar;
FOUNDATION_EXPORT NSString *const NSIslamicCalendar;
FOUNDATION_EXPORT NSString *const NSIslamicCivilCalendar;
FOUNDATION_EXPORT NSString *const NSJapaneseCalendar;
FOUNDATION_EXPORT NSString *const NSRepublicOfChinaCalendar;
FOUNDATION_EXPORT NSString *const NSPersianCalendar;
FOUNDATION_EXPORT NSString *const NSIndianCalendar;
FOUNDATION_EXPORT NSString *const NSISO8601Calendar;

typedef NS_OPTIONS(NSUInteger, NSCalendarUnit) {
    NSCalendarUnitEra                = 1 << 1,
    NSCalendarUnitYear               = 1 << 2,
    NSCalendarUnitMonth              = 1 << 3,
    NSCalendarUnitDay                = 1 << 4,
    NSCalendarUnitHour               = 1 << 5,
    NSCalendarUnitMinute             = 1 << 6,
    NSCalendarUnitSecond             = 1 << 7,
    NSCalendarUnitWeekday            = 1 << 9,
    NSCalendarUnitWeekdayOrdinal     = 1 << 10,
    NSCalendarUnitQuarter            = 1 << 11,
    NSCalendarUnitWeekOfMonth        = 1 << 12,
    NSCalendarUnitWeekOfYear         = 1 << 13,
    NSCalendarUnitYearForWeekOfYear  = 1 << 14,
    NSCalendarUnitNanosecond         = 1 << 15,
    NSCalendarUnitCalendar           = 1 << 20,
    NSCalendarUnitTimeZone           = 1 << 21,

    /* The same bit as WeekOfYear in a calendar and a field of its own in the components. */
    NSCalendarUnitWeek               = 1 << 8,

    /* The pre-10.10 spellings. */
    NSEraCalendarUnit                = NSCalendarUnitEra,
    NSYearCalendarUnit               = NSCalendarUnitYear,
    NSMonthCalendarUnit              = NSCalendarUnitMonth,
    NSDayCalendarUnit                = NSCalendarUnitDay,
    NSHourCalendarUnit               = NSCalendarUnitHour,
    NSMinuteCalendarUnit             = NSCalendarUnitMinute,
    NSSecondCalendarUnit             = NSCalendarUnitSecond,
    NSWeekCalendarUnit               = NSCalendarUnitWeek,
    NSWeekdayCalendarUnit            = NSCalendarUnitWeekday,
    NSWeekdayOrdinalCalendarUnit     = NSCalendarUnitWeekdayOrdinal,
    NSQuarterCalendarUnit            = NSCalendarUnitQuarter,
    NSWeekOfMonthCalendarUnit        = NSCalendarUnitWeekOfMonth,
    NSWeekOfYearCalendarUnit         = NSCalendarUnitWeekOfYear,
    NSYearForWeekOfYearCalendarUnit  = NSCalendarUnitYearForWeekOfYear,
    NSCalendarCalendarUnit           = NSCalendarUnitCalendar,
    NSTimeZoneCalendarUnit           = NSCalendarUnitTimeZone,
};

typedef NS_OPTIONS(NSUInteger, NSCalendarOptions) {
    NSCalendarWrapComponents = 1UL << 0,
    NSCalendarMatchStrictly = 1UL << 1,
    NSCalendarSearchBackwards = 1UL << 2,
    NSCalendarMatchPreviousTimePreservingSmallerUnits = 1UL << 8,
    NSCalendarMatchNextTimePreservingSmallerUnits = 1UL << 9,
    NSCalendarMatchNextTime = 1UL << 10,
    NSCalendarMatchFirst = 1UL << 12,
    NSCalendarMatchLast = 1UL << 13
};

enum {
    NSDateComponentUndefined = NSIntegerMax,
    NSUndefinedDateComponent = NSDateComponentUndefined
};

/* Toll-free with CFDateComponents. */
@interface NSDateComponents : NSObject <NSCopying, NSSecureCoding>

@property (copy) NSCalendar *calendar;
@property (copy) NSTimeZone *timeZone;
@property NSInteger era;
@property NSInteger year;
@property NSInteger month;
@property NSInteger day;
@property NSInteger hour;
@property NSInteger minute;
@property NSInteger second;
@property NSInteger nanosecond;
@property NSInteger weekday;
@property NSInteger weekdayOrdinal;
@property NSInteger quarter;
@property NSInteger weekOfMonth;
@property NSInteger weekOfYear;
@property NSInteger yearForWeekOfYear;
@property NSInteger week;
@property (getter=isLeapMonth) BOOL leapMonth;
@property (readonly, copy) NSDate *date;
@property (readonly, getter=isValidDate) BOOL validDate;

- (BOOL)isValidDateInCalendar:(NSCalendar *)calendar;
- (NSInteger)valueForComponent:(NSCalendarUnit)unit;
- (void)setValue:(NSInteger)value forComponent:(NSCalendarUnit)unit;

@end

/* Toll-free with CFCalendar. */
@interface NSCalendar : NSObject <NSCopying, NSSecureCoding>

+ (NSCalendar *)currentCalendar;
+ (NSCalendar *)autoupdatingCurrentCalendar;
+ (NSCalendar *)calendarWithIdentifier:(NSCalendarIdentifier)identifier;

- (instancetype)initWithCalendarIdentifier:(NSCalendarIdentifier)identifier;

@property (readonly, copy) NSCalendarIdentifier calendarIdentifier;
@property (copy) NSLocale *locale;
@property (copy) NSTimeZone *timeZone;
@property NSUInteger firstWeekday;
@property NSUInteger minimumDaysInFirstWeek;

@property (readonly, copy) NSArray *eraSymbols;
@property (readonly, copy) NSArray *longEraSymbols;
@property (readonly, copy) NSArray *monthSymbols;
@property (readonly, copy) NSArray *shortMonthSymbols;
@property (readonly, copy) NSArray *veryShortMonthSymbols;
@property (readonly, copy) NSArray *standaloneMonthSymbols;
@property (readonly, copy) NSArray *shortStandaloneMonthSymbols;
@property (readonly, copy) NSArray *veryShortStandaloneMonthSymbols;
@property (readonly, copy) NSArray *weekdaySymbols;
@property (readonly, copy) NSArray *shortWeekdaySymbols;
@property (readonly, copy) NSArray *veryShortWeekdaySymbols;
@property (readonly, copy) NSArray *standaloneWeekdaySymbols;
@property (readonly, copy) NSArray *shortStandaloneWeekdaySymbols;
@property (readonly, copy) NSArray *veryShortStandaloneWeekdaySymbols;
@property (readonly, copy) NSArray *quarterSymbols;
@property (readonly, copy) NSArray *shortQuarterSymbols;
@property (readonly, copy) NSArray *standaloneQuarterSymbols;
@property (readonly, copy) NSArray *shortStandaloneQuarterSymbols;
@property (readonly, copy) NSString *AMSymbol;
@property (readonly, copy) NSString *PMSymbol;

- (NSRange)minimumRangeOfUnit:(NSCalendarUnit)unit;
- (NSRange)maximumRangeOfUnit:(NSCalendarUnit)unit;
- (NSRange)rangeOfUnit:(NSCalendarUnit)smaller inUnit:(NSCalendarUnit)larger forDate:(NSDate *)date;
- (NSUInteger)ordinalityOfUnit:(NSCalendarUnit)smaller inUnit:(NSCalendarUnit)larger forDate:(NSDate *)date;
- (BOOL)rangeOfUnit:(NSCalendarUnit)unit startDate:(NSDate **)datep interval:(NSTimeInterval *)tip forDate:(NSDate *)date;

- (nullable NSDate *)dateFromComponents:(NSDateComponents *)comps;
- (NSDateComponents *)components:(NSCalendarUnit)unitFlags fromDate:(NSDate *)date;
- (NSDateComponents *)components:(NSCalendarUnit)unitFlags fromDate:(NSDate *)startingDate toDate:(NSDate *)resultDate options:(NSCalendarOptions)opts;
- (NSDateComponents *)components:(NSCalendarUnit)unitFlags fromDateComponents:(NSDateComponents *)startingDateComp toDateComponents:(NSDateComponents *)resultDateComp options:(NSCalendarOptions)options;
- (NSDateComponents *)componentsInTimeZone:(NSTimeZone *)timezone fromDate:(NSDate *)date;
- (NSDate *)dateByAddingComponents:(NSDateComponents *)comps toDate:(NSDate *)date options:(NSCalendarOptions)opts;
- (NSDate *)dateByAddingUnit:(NSCalendarUnit)unit value:(NSInteger)value toDate:(NSDate *)date options:(NSCalendarOptions)options;
- (NSInteger)component:(NSCalendarUnit)unit fromDate:(NSDate *)date;

- (void)getEra:(NSInteger *)eraValuePointer year:(NSInteger *)yearValuePointer month:(NSInteger *)monthValuePointer day:(NSInteger *)dayValuePointer fromDate:(NSDate *)date;
- (void)getEra:(NSInteger *)eraValuePointer yearForWeekOfYear:(NSInteger *)yearValuePointer weekOfYear:(NSInteger *)weekValuePointer weekday:(NSInteger *)weekdayValuePointer fromDate:(NSDate *)date;
- (void)getHour:(NSInteger *)hourValuePointer minute:(NSInteger *)minuteValuePointer second:(NSInteger *)secondValuePointer nanosecond:(NSInteger *)nanosecondValuePointer fromDate:(NSDate *)date;
- (NSDate *)dateWithEra:(NSInteger)eraValue year:(NSInteger)yearValue month:(NSInteger)monthValue day:(NSInteger)dayValue hour:(NSInteger)hourValue minute:(NSInteger)minuteValue second:(NSInteger)secondValue nanosecond:(NSInteger)nanosecondValue;
- (NSDate *)dateWithEra:(NSInteger)eraValue yearForWeekOfYear:(NSInteger)yearValue weekOfYear:(NSInteger)weekValue weekday:(NSInteger)weekdayValue hour:(NSInteger)hourValue minute:(NSInteger)minuteValue second:(NSInteger)secondValue nanosecond:(NSInteger)nanosecondValue;

- (NSDate *)startOfDayForDate:(NSDate *)date;
- (NSComparisonResult)compareDate:(NSDate *)date1 toDate:(NSDate *)date2 toUnitGranularity:(NSCalendarUnit)unit;
- (BOOL)isDate:(NSDate *)date1 equalToDate:(NSDate *)date2 toUnitGranularity:(NSCalendarUnit)unit;
- (BOOL)isDate:(NSDate *)date1 inSameDayAsDate:(NSDate *)date2;
- (BOOL)isDateInToday:(NSDate *)date;
- (BOOL)isDateInYesterday:(NSDate *)date;
- (BOOL)isDateInTomorrow:(NSDate *)date;
- (BOOL)isDateInWeekend:(NSDate *)date;
- (BOOL)rangeOfWeekendStartDate:(NSDate **)datep interval:(NSTimeInterval *)tip containingDate:(NSDate *)date;
- (BOOL)nextWeekendStartDate:(NSDate **)datep interval:(NSTimeInterval *)tip options:(NSCalendarOptions)options afterDate:(NSDate *)date;

- (void)enumerateDatesStartingAfterDate:(NSDate *)start matchingComponents:(NSDateComponents *)comps options:(NSCalendarOptions)opts usingBlock:(void (^)(NSDate *date, BOOL exactMatch, BOOL *stop))block;
- (NSDate *)nextDateAfterDate:(NSDate *)date matchingComponents:(NSDateComponents *)comps options:(NSCalendarOptions)options;
- (NSDate *)nextDateAfterDate:(NSDate *)date matchingUnit:(NSCalendarUnit)unit value:(NSInteger)value options:(NSCalendarOptions)options;
- (NSDate *)nextDateAfterDate:(NSDate *)date matchingHour:(NSInteger)hourValue minute:(NSInteger)minuteValue second:(NSInteger)secondValue options:(NSCalendarOptions)options;
- (NSDate *)dateBySettingUnit:(NSCalendarUnit)unit value:(NSInteger)v ofDate:(NSDate *)date options:(NSCalendarOptions)opts;
- (NSDate *)dateBySettingHour:(NSInteger)h minute:(NSInteger)m second:(NSInteger)s ofDate:(NSDate *)date options:(NSCalendarOptions)opts;
- (BOOL)date:(NSDate *)date matchesComponents:(NSDateComponents *)components;

@end


NS_ASSUME_NONNULL_END

#endif /* NSCalendar_h */
