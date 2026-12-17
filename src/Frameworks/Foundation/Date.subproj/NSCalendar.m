/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/* NSCalendar and NSDateComponents are the classes CF stamps on its CFCalendar
 * and CFDateComponents instances, so each pair is toll-free. The calendar
 * arithmetic stays in CF and ICU, this file is the Foundation surface over it. */

#import <Foundation/NSCalendar.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSLocale.h>
#import <Foundation/NSTimeZone.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSAutoreleasePool.h>
#include <CoreFoundation/CFCalendar.h>
#include <CoreFoundation/CFDateComponents.h>
#include <CoreFoundation/CFDateFormatter.h>
#include <CoreFoundation/ForFoundationOnly.h>
#include <dispatch/dispatch.h>

// CFAutorelease crashes on NULL, which CF answers for a missing value
static CFTypeRef _ar(CFTypeRef object) {
    return object != NULL ? CFAutorelease(object) : NULL;
}

extern Boolean _CFIsObjC(CFTypeID typeID, void *obj);
extern CFTypeID CFDateComponentsGetTypeID(void);
extern CFDateRef CFCalendarCopyGregorianStartDate(CFCalendarRef calendar);
extern void CFCalendarSetGregorianStartDate(CFCalendarRef calendar, CFDateRef date);
extern Boolean _CFCalendarIsDateInWeekend(CFCalendarRef calendar, CFDateRef date);
extern void _CFCalendarEnumerateDates(CFCalendarRef calendar, CFDateRef start, CFDateComponentsRef matchingComponents,
                                      CFOptionFlags opts, void (^block)(CFDateRef, Boolean, Boolean *));

NSCalendarIdentifier const NSCalendarIdentifierGregorian = @"gregorian";
NSString *const NSGregorianCalendar = @"gregorian";
NSString *const NSBuddhistCalendar = @"buddhist";
NSString *const NSChineseCalendar = @"chinese";
NSString *const NSHebrewCalendar = @"hebrew";
NSString *const NSIslamicCalendar = @"islamic";
NSString *const NSIslamicCivilCalendar = @"islamic-civil";
NSString *const NSJapaneseCalendar = @"japanese";
NSString *const NSRepublicOfChinaCalendar = @"roc";
NSString *const NSPersianCalendar = @"persian";
NSString *const NSIndianCalendar = @"indian";
NSString *const NSISO8601Calendar = @"iso8601";
NSCalendarIdentifier const NSCalendarIdentifierBuddhist = @"buddhist";
NSCalendarIdentifier const NSCalendarIdentifierChinese = @"chinese";
NSCalendarIdentifier const NSCalendarIdentifierCoptic = @"coptic";
NSCalendarIdentifier const NSCalendarIdentifierEthiopicAmeteMihret = @"ethiopic";
NSCalendarIdentifier const NSCalendarIdentifierEthiopicAmeteAlem = @"ethiopic-amete-alem";
NSCalendarIdentifier const NSCalendarIdentifierHebrew = @"hebrew";
NSCalendarIdentifier const NSCalendarIdentifierISO8601 = @"iso8601";
NSCalendarIdentifier const NSCalendarIdentifierIndian = @"indian";
NSCalendarIdentifier const NSCalendarIdentifierIslamic = @"islamic";
NSCalendarIdentifier const NSCalendarIdentifierIslamicCivil = @"islamic-civil";
NSCalendarIdentifier const NSCalendarIdentifierJapanese = @"japanese";
NSCalendarIdentifier const NSCalendarIdentifierPersian = @"persian";
NSCalendarIdentifier const NSCalendarIdentifierRepublicOfChina = @"roc";
NSCalendarIdentifier const NSCalendarIdentifierIslamicTabular = @"islamic-tbla";
NSCalendarIdentifier const NSCalendarIdentifierIslamicUmmAlQura = @"islamic-umalqura";

/* What +alloc hands back for the classes themselves, the init methods return CF's instance instead. */
@interface __NSPlaceholderCalendar : NSCalendar
@end
@interface __NSPlaceholderDateComponents : NSDateComponents
@end

/* +autoupdatingCurrentCalendar: forwards to the current calendar at the time of each call. */
@interface __NSAutoCalendar : NSCalendar
@end

@implementation __NSPlaceholderCalendar
- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }
@end

@implementation __NSPlaceholderDateComponents
- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }
@end

static CFCalendarRef _currentCalendar(void) {
    CFCalendarRef calendar = CFCalendarCopyCurrent();

    if (calendar == NULL) {
        calendar = CFCalendarCreateWithIdentifier(kCFAllocatorDefault, kCFGregorianCalendar);
    }
    return (CFCalendarRef)_ar(calendar);
}

/* The CF calendar a message acts on, for the auto-updating one a fresh current calendar. */
static CFCalendarRef _cfCal(NSCalendar *calendar) {
    if (_CFIsObjC(CFCalendarGetTypeID(), (void *)calendar)) {
        return _currentCalendar();
    }
    return (CFCalendarRef)calendar;
}

@interface NSTimeZone (PDSnapshot)
- (id)_snapshot;
@end

#define CFC _cfCal(self)
#define IS_AUTO _CFIsObjC(CFCalendarGetTypeID(), (void *)self)

// a CFDate for any NSDate, subclasses such as NSCalendarDate carry no CF storage
static CFDateRef _cfDate(NSDate *date) {
    if (!_CFIsObjC(CFDateGetTypeID(), (void *)date)) {
        return (CFDateRef)date;
    }
    return (CFDateRef)_ar(CFDateCreate(kCFAllocatorDefault, (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]));
}

static NSDate *_nsDate(CFAbsoluteTime at) {
    return (NSDate *)_ar(CFDateCreate(kCFAllocatorDefault, at));
}

static BOOL _singleUnit(NSCalendarUnit unit) {
    return unit != 0 && (unit & (unit - 1)) == 0;
}

static NSRange _nsRange(CFRange range) {
    if (range.location == kCFNotFound) {
        return NSMakeRange(NSNotFound, NSNotFound);
    }
    return NSMakeRange((NSUInteger)range.location, (NSUInteger)range.length);
}

static CFDateComponentsRef _cfComps(NSDateComponents *components) {
    return (CFDateComponentsRef)components;
}

// a plain CF calendar with the same settings, CF keeps its own copy routine private
static CFCalendarRef _copyCalendar(CFCalendarRef source) {
    CFCalendarRef result = CFCalendarCreateWithIdentifier(kCFAllocatorDefault, CFCalendarGetIdentifier(source));
    CFLocaleRef locale = CFCalendarCopyLocale(source);
    CFTimeZoneRef zone = CFCalendarCopyTimeZone(source);
    CFDateRef start = CFCalendarCopyGregorianStartDate(source);

    if (result == NULL) {
        return NULL;
    }
    if (locale != NULL) {
        CFCalendarSetLocale(result, locale);
        CFRelease(locale);
    }
    if (zone != NULL) {
        CFCalendarSetTimeZone(result, zone);
        CFRelease(zone);
    }
    if (start != NULL) {
        CFCalendarSetGregorianStartDate(result, start);
        CFRelease(start);
    }
    CFCalendarSetFirstWeekday(result, CFCalendarGetFirstWeekday(source));
    CFCalendarSetMinimumDaysInFirstWeek(result, CFCalendarGetMinimumDaysInFirstWeek(source));
    return result;
}

// the quarter is not an ICU field, it follows from the month
static NSInteger _quarterOf(CFCalendarRef calendar, CFDateRef date) {
    CFIndex month = CFCalendarGetComponentFromDate(calendar, kCFCalendarUnitMonth, date);

    return month == CFDateComponentUndefined ? NSDateComponentUndefined : (NSInteger)((month - 1) / 3 + 1);
}

static NSString *const kFieldKeys[] = {
    @"NS.era", @"NS.year", @"NS.month", @"NS.day", @"NS.hour", @"NS.minute", @"NS.second", @"NS.nanosecond",
    @"NS.weekday", @"NS.weekdayOrdinal", @"NS.quarter", @"NS.weekOfMonth", @"NS.weekOfYear", @"NS.yearForWeekOfYear", @"NS.week"
};
static const NSCalendarUnit kFieldUnits[] = {
    NSCalendarUnitEra, NSCalendarUnitYear, NSCalendarUnitMonth, NSCalendarUnitDay, NSCalendarUnitHour, NSCalendarUnitMinute,
    NSCalendarUnitSecond, NSCalendarUnitNanosecond, NSCalendarUnitWeekday, NSCalendarUnitWeekdayOrdinal, NSCalendarUnitQuarter,
    NSCalendarUnitWeekOfMonth, NSCalendarUnitWeekOfYear, NSCalendarUnitYearForWeekOfYear, NSCalendarUnitWeek
};

@implementation NSDateComponents

+ (instancetype)allocWithZone:(NSZone *)zone {
    static __NSPlaceholderDateComponents *placeholder;
    static dispatch_once_t once;

    if (self != [NSDateComponents class]) {
        return [super allocWithZone:zone];
    }
    dispatch_once(&once, ^{
        placeholder = NSAllocateObject([__NSPlaceholderDateComponents class], 0, NULL);
    });
    return (id)placeholder;
}

- (instancetype)init {
    return (id)CFDateComponentsCreate(kCFAllocatorDefault);
}

#define COMPONENT(GET, SET, UNIT) \
- (NSInteger)GET { return (NSInteger)CFDateComponentsGetValue(_cfComps(self), UNIT); } \
- (void)SET:(NSInteger)value { CFDateComponentsSetValue(_cfComps(self), UNIT, (CFIndex)value); }

COMPONENT(era, setEra, kCFCalendarUnitEra)
COMPONENT(year, setYear, kCFCalendarUnitYear)
COMPONENT(month, setMonth, kCFCalendarUnitMonth)
COMPONENT(day, setDay, kCFCalendarUnitDay)
COMPONENT(hour, setHour, kCFCalendarUnitHour)
COMPONENT(minute, setMinute, kCFCalendarUnitMinute)
COMPONENT(second, setSecond, kCFCalendarUnitSecond)
COMPONENT(nanosecond, setNanosecond, kCFCalendarUnitNanosecond)
COMPONENT(weekday, setWeekday, kCFCalendarUnitWeekday)
COMPONENT(weekdayOrdinal, setWeekdayOrdinal, kCFCalendarUnitWeekdayOrdinal)
COMPONENT(quarter, setQuarter, kCFCalendarUnitQuarter)
COMPONENT(weekOfMonth, setWeekOfMonth, kCFCalendarUnitWeekOfMonth)
COMPONENT(weekOfYear, setWeekOfYear, kCFCalendarUnitWeekOfYear)
COMPONENT(yearForWeekOfYear, setYearForWeekOfYear, kCFCalendarUnitYearForWeekOfYear)
COMPONENT(week, setWeek, kCFCalendarUnitWeek)

- (NSCalendar *)calendar {
    return (NSCalendar *)_ar(CFDateComponentsCopyCalendar(_cfComps(self)));
}

- (void)setCalendar:(NSCalendar *)calendar {
    CFDateComponentsSetCalendar(_cfComps(self), calendar != nil ? _cfCal(calendar) : NULL);
}

- (NSTimeZone *)timeZone {
    return (NSTimeZone *)_ar(CFDateComponentsCopyTimeZone(_cfComps(self)));
}

- (void)setTimeZone:(NSTimeZone *)timeZone {
    CFDateComponentsSetTimeZone(_cfComps(self), timeZone != nil ? (CFTimeZoneRef)[timeZone _snapshot] : NULL);
}

- (BOOL)isLeapMonth {
    return CFDateComponentsIsLeapMonthSet(_cfComps(self)) && CFDateComponentsIsLeapMonth(_cfComps(self));
}

- (void)setLeapMonth:(BOOL)flag {
    CFDateComponentsSetValue(_cfComps(self), kCFCalendarUnitLeapMonth, flag ? 1 : 0);
}

- (NSDate *)date {
    NSCalendar *calendar = [self calendar];

    return calendar != nil ? [calendar dateFromComponents:self] : nil;
}

- (BOOL)isValidDate {
    return CFDateComponentsIsValidDate(_cfComps(self)) ? YES : NO;
}

- (BOOL)isValidDateInCalendar:(NSCalendar *)calendar {
    return calendar != nil && CFDateComponentsIsValidDateInCalendar(_cfComps(self), _cfCal(calendar)) ? YES : NO;
}

- (NSInteger)valueForComponent:(NSCalendarUnit)unit {
    if (!_singleUnit(unit)) {
        return NSDateComponentUndefined;
    }
    return (NSInteger)CFDateComponentsGetValue(_cfComps(self), (CFCalendarUnit)unit);
}

- (void)setValue:(NSInteger)value forComponent:(NSCalendarUnit)unit {
    if (_singleUnit(unit)) {
        CFDateComponentsSetValue(_cfComps(self), (CFCalendarUnit)unit, (CFIndex)value);
    }
}

- (BOOL)isEqual:(id)other {
    if (other == self) {
        return YES;
    }
    if (![other isKindOfClass:[NSDateComponents class]]) {
        return NO;
    }
    return CFEqual((CFTypeRef)self, (CFTypeRef)other) ? YES : NO;
}

- (NSUInteger)hash {
    return (NSUInteger)CFHash((CFTypeRef)self);
}

- (NSString *)description {
    return [(NSString *)CFCopyDescription((CFTypeRef)self) autorelease];
}

- (id)copyWithZone:(NSZone *)zone {
    return (id)CFDateComponentsCreateCopy(kCFAllocatorDefault, _cfComps(self));
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

// only the fields that are set go into a keyed archive
- (void)encodeWithCoder:(NSCoder *)coder {
    if (![coder allowsKeyedCoding]) {
        return;
    }
    for (size_t i = 0; i < sizeof(kFieldUnits) / sizeof(kFieldUnits[0]); i++) {
        NSInteger value = [self valueForComponent:kFieldUnits[i]];

        if (value != NSDateComponentUndefined) {
            [coder encodeInteger:value forKey:kFieldKeys[i]];
        }
    }
    if (CFDateComponentsIsLeapMonthSet(_cfComps(self))) {
        [coder encodeBool:[self isLeapMonth] forKey:@"NS.leapMonth"];
    }
    [coder encodeObject:[self calendar] forKey:@"NS.calendar"];
    [coder encodeObject:[self timeZone] forKey:@"NS.timezone"];
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    NSDateComponents *result = [[NSDateComponents alloc] init];

    for (size_t i = 0; i < sizeof(kFieldUnits) / sizeof(kFieldUnits[0]); i++) {
        if ([coder containsValueForKey:kFieldKeys[i]]) {
            [result setValue:[coder decodeIntegerForKey:kFieldKeys[i]] forComponent:kFieldUnits[i]];
        }
    }
    if ([coder containsValueForKey:@"NS.leapMonth"]) {
        [result setLeapMonth:[coder decodeBoolForKey:@"NS.leapMonth"]];
    }
    [result setCalendar:[coder decodeObjectForKey:@"NS.calendar"]];
    [result setTimeZone:[coder decodeObjectForKey:@"NS.timezone"]];
    return result;
}

// CF owns the count of the objects CF made, NSObject's would let CFRelease free them under a retainer
- (id)retain {
    if (_CFIsObjC(CFDateComponentsGetTypeID(), (void *)self)) {
        return [super retain];
    }
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (_CFIsObjC(CFDateComponentsGetTypeID(), (void *)self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (_CFIsObjC(CFDateComponentsGetTypeID(), (void *)self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (_CFIsObjC(CFDateComponentsGetTypeID(), (void *)self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (_CFIsObjC(CFDateComponentsGetTypeID(), (void *)self)) {
        return [super retainCount];
    }
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}

@end

@implementation NSCalendar

+ (instancetype)allocWithZone:(NSZone *)zone {
    static __NSPlaceholderCalendar *placeholder;
    static dispatch_once_t once;

    if (self != [NSCalendar class]) {
        return [super allocWithZone:zone];
    }
    dispatch_once(&once, ^{
        placeholder = NSAllocateObject([__NSPlaceholderCalendar class], 0, NULL);
    });
    return (id)placeholder;
}

// never cached, each call builds a calendar from the settings of the moment
+ (NSCalendar *)currentCalendar {
    CFCalendarRef calendar = CFCalendarCopyCurrent();

    if (calendar == NULL) {
        calendar = CFCalendarCreateWithIdentifier(kCFAllocatorDefault, kCFGregorianCalendar);
    }
    return (NSCalendar *)_ar(calendar);
}

+ (NSCalendar *)autoupdatingCurrentCalendar {
    static __NSAutoCalendar *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        shared = NSAllocateObject([__NSAutoCalendar class], 0, NULL);
    });
    return (NSCalendar *)shared;
}

+ (NSCalendar *)calendarWithIdentifier:(NSCalendarIdentifier)identifier {
    return [[[NSCalendar alloc] initWithCalendarIdentifier:identifier] autorelease];
}

// nil for an identifier CF has no calendar for. The ISO calendar keeps its own week rules and the root locale
- (instancetype)initWithCalendarIdentifier:(NSCalendarIdentifier)identifier {
    CFCalendarRef calendar;

    if (identifier == nil) {
        return nil;
    }
    calendar = CFCalendarCreateWithIdentifier(kCFAllocatorDefault, (CFStringRef)identifier);
    if (calendar != NULL && !CFEqual(CFCalendarGetIdentifier(calendar), kCFISO8601Calendar)) {
        CFLocaleRef locale = CFLocaleCopyCurrent();

        CFCalendarSetLocale(calendar, locale);
        CFRelease(locale);
    }
    return (id)calendar;
}

- (NSCalendarIdentifier)calendarIdentifier {
    return (NSCalendarIdentifier)CFCalendarGetIdentifier(CFC);
}

- (NSLocale *)locale {
    return (NSLocale *)_ar(CFCalendarCopyLocale(CFC));
}

- (void)setLocale:(NSLocale *)locale {
    if (!IS_AUTO && locale != nil) {
        CFCalendarSetLocale((CFCalendarRef)self, (CFLocaleRef)locale);
    }
}

- (NSTimeZone *)timeZone {
    return (NSTimeZone *)_ar(CFCalendarCopyTimeZone(CFC));
}

- (void)setTimeZone:(NSTimeZone *)timeZone {
    if (!IS_AUTO && timeZone != nil) {
        CFCalendarSetTimeZone((CFCalendarRef)self, (CFTimeZoneRef)[timeZone _snapshot]);
    }
}

- (NSUInteger)firstWeekday {
    return (NSUInteger)CFCalendarGetFirstWeekday(CFC);
}

- (void)setFirstWeekday:(NSUInteger)weekday {
    if (!IS_AUTO && weekday >= 1 && weekday <= 7) {
        CFCalendarSetFirstWeekday((CFCalendarRef)self, (CFIndex)weekday);
    }
}

- (NSUInteger)minimumDaysInFirstWeek {
    return (NSUInteger)CFCalendarGetMinimumDaysInFirstWeek(CFC);
}

// clamped into the days a week has
- (void)setMinimumDaysInFirstWeek:(NSUInteger)days {
    if (!IS_AUTO) {
        CFCalendarSetMinimumDaysInFirstWeek((CFCalendarRef)self, days < 1 ? 1 : (days > 7 ? 7 : (CFIndex)days));
    }
}

// the symbol lists come from a date formatter set up with this calendar and locale
- (NSArray *)_symbols:(CFDateFormatterKey)key {
    CFCalendarRef calendar = CFC;
    CFLocaleRef locale = CFCalendarCopyLocale(calendar);
    CFDateFormatterRef formatter = CFDateFormatterCreate(kCFAllocatorDefault, locale, kCFDateFormatterNoStyle, kCFDateFormatterNoStyle);
    CFTypeRef value = NULL;

    if (locale != NULL) {
        CFRelease(locale);
    }
    if (formatter != NULL) {
        CFDateFormatterSetProperty(formatter, kCFDateFormatterCalendar, calendar);
        value = CFDateFormatterCopyProperty(formatter, key);
        CFRelease(formatter);
    }
    return value != NULL ? (NSArray *)_ar(value) : nil;
}

- (NSArray *)eraSymbols { return [self _symbols:kCFDateFormatterEraSymbols]; }
- (NSArray *)longEraSymbols { return [self _symbols:kCFDateFormatterLongEraSymbols]; }
- (NSArray *)monthSymbols { return [self _symbols:kCFDateFormatterMonthSymbols]; }
- (NSArray *)shortMonthSymbols { return [self _symbols:kCFDateFormatterShortMonthSymbols]; }
- (NSArray *)veryShortMonthSymbols { return [self _symbols:kCFDateFormatterVeryShortMonthSymbols]; }
- (NSArray *)standaloneMonthSymbols { return [self _symbols:kCFDateFormatterStandaloneMonthSymbols]; }
- (NSArray *)shortStandaloneMonthSymbols { return [self _symbols:kCFDateFormatterShortStandaloneMonthSymbols]; }
- (NSArray *)veryShortStandaloneMonthSymbols { return [self _symbols:kCFDateFormatterVeryShortStandaloneMonthSymbols]; }
- (NSArray *)weekdaySymbols { return [self _symbols:kCFDateFormatterWeekdaySymbols]; }
- (NSArray *)shortWeekdaySymbols { return [self _symbols:kCFDateFormatterShortWeekdaySymbols]; }
- (NSArray *)veryShortWeekdaySymbols { return [self _symbols:kCFDateFormatterVeryShortWeekdaySymbols]; }
- (NSArray *)standaloneWeekdaySymbols { return [self _symbols:kCFDateFormatterStandaloneWeekdaySymbols]; }
- (NSArray *)shortStandaloneWeekdaySymbols { return [self _symbols:kCFDateFormatterShortStandaloneWeekdaySymbols]; }
- (NSArray *)veryShortStandaloneWeekdaySymbols { return [self _symbols:kCFDateFormatterVeryShortStandaloneWeekdaySymbols]; }
- (NSArray *)quarterSymbols { return [self _symbols:kCFDateFormatterQuarterSymbols]; }
- (NSArray *)shortQuarterSymbols { return [self _symbols:kCFDateFormatterShortQuarterSymbols]; }
- (NSArray *)standaloneQuarterSymbols { return [self _symbols:kCFDateFormatterStandaloneQuarterSymbols]; }
- (NSArray *)shortStandaloneQuarterSymbols { return [self _symbols:kCFDateFormatterShortStandaloneQuarterSymbols]; }
- (NSString *)AMSymbol { return (NSString *)[self _symbols:kCFDateFormatterAMSymbol]; }
- (NSString *)PMSymbol { return (NSString *)[self _symbols:kCFDateFormatterPMSymbol]; }

- (NSRange)minimumRangeOfUnit:(NSCalendarUnit)unit {
    if (!_singleUnit(unit)) {
        return NSMakeRange(NSNotFound, NSNotFound);
    }
    return _nsRange(CFCalendarGetMinimumRangeOfUnit(CFC, (CFCalendarUnit)unit));
}

- (NSRange)maximumRangeOfUnit:(NSCalendarUnit)unit {
    if (!_singleUnit(unit)) {
        return NSMakeRange(NSNotFound, NSNotFound);
    }
    return _nsRange(CFCalendarGetMaximumRangeOfUnit(CFC, (CFCalendarUnit)unit));
}

- (NSRange)rangeOfUnit:(NSCalendarUnit)smaller inUnit:(NSCalendarUnit)larger forDate:(NSDate *)date {
    if (date == nil || !_singleUnit(smaller) || !_singleUnit(larger)) {
        return NSMakeRange(NSNotFound, NSNotFound);
    }
    return _nsRange(CFCalendarGetRangeOfUnit(CFC, (CFCalendarUnit)smaller, (CFCalendarUnit)larger,
                                             (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]));
}

- (NSUInteger)ordinalityOfUnit:(NSCalendarUnit)smaller inUnit:(NSCalendarUnit)larger forDate:(NSDate *)date {
    CFIndex ordinal;

    if (date == nil || !_singleUnit(smaller) || !_singleUnit(larger)) {
        return NSNotFound;
    }
    ordinal = CFCalendarGetOrdinalityOfUnit(CFC, (CFCalendarUnit)smaller, (CFCalendarUnit)larger,
                                            (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]);
    return ordinal == kCFNotFound ? NSNotFound : (NSUInteger)ordinal;
}

- (BOOL)rangeOfUnit:(NSCalendarUnit)unit startDate:(NSDate **)datep interval:(NSTimeInterval *)tip forDate:(NSDate *)date {
    CFAbsoluteTime start = 0;
    CFTimeInterval length = 0;

    if (date == nil || !_singleUnit(unit)) {
        return NO;
    }
    if (!CFCalendarGetTimeRangeOfUnit(CFC, (CFCalendarUnit)unit, (CFAbsoluteTime)[date timeIntervalSinceReferenceDate], &start, &length)) {
        return NO;
    }
    if (datep != NULL) {
        *datep = _nsDate(start);
    }
    if (tip != NULL) {
        *tip = (NSTimeInterval)length;
    }
    return YES;
}

- (NSDate *)dateFromComponents:(NSDateComponents *)comps {
    CFDateComponentsRef source;
    CFDateRef date;

    if (comps == nil) {
        return nil;
    }
    source = _cfComps(comps);
    // a quarter with no month stands for the first month of it
    if ([comps quarter] != NSDateComponentUndefined && [comps month] == NSDateComponentUndefined) {
        source = CFDateComponentsCreateCopy(kCFAllocatorDefault, source);
        CFDateComponentsSetValue(source, kCFCalendarUnitMonth, ([comps quarter] - 1) * 3 + 1);
        _ar(source);
    }
    date = CFCalendarCreateDateFromComponents(kCFAllocatorDefault, CFC, source);
    return date != NULL ? (NSDate *)_ar(date) : nil;
}

// the units CF is asked for, the deprecated week also brings the week of the year
static NSCalendarUnit _cfUnits(NSCalendarUnit units) {
    if (units & NSCalendarUnitWeek) {
        units |= NSCalendarUnitWeekOfYear;
    }
    return units;
}

- (NSDateComponents *)components:(NSCalendarUnit)units fromDate:(NSDate *)date {
    CFCalendarRef calendar = CFC;
    CFDateRef cfDate;
    CFDateComponentsRef result;

    if (date == nil) {
        return nil;
    }
    cfDate = _cfDate(date);
    result = CFCalendarCreateDateComponentsFromDate(kCFAllocatorDefault, calendar, (CFCalendarUnit)_cfUnits(units), cfDate);
    if (result == NULL) {
        return nil;
    }
    if (units & NSCalendarUnitWeek) {
        CFDateComponentsSetValue(result, kCFCalendarUnitWeek, CFDateComponentsGetValue(result, kCFCalendarUnitWeekOfYear));
        if (!(units & NSCalendarUnitWeekOfYear)) {
            CFDateComponentsSetValue(result, kCFCalendarUnitWeekOfYear, CFDateComponentUndefined);
        }
    }
    if (units & NSCalendarUnitQuarter) {
        CFDateComponentsSetValue(result, kCFCalendarUnitQuarter, _quarterOf(calendar, cfDate));
    }
    return (NSDateComponents *)_ar(result);
}

- (NSInteger)component:(NSCalendarUnit)unit fromDate:(NSDate *)date {
    CFCalendarRef calendar = CFC;
    CFDateRef cfDate;

    if (date == nil || !_singleUnit(unit)) {
        return NSDateComponentUndefined;
    }
    cfDate = _cfDate(date);
    if (unit == NSCalendarUnitQuarter) {
        return _quarterOf(calendar, cfDate);
    }
    return (NSInteger)CFCalendarGetComponentFromDate(calendar, (CFCalendarUnit)unit, cfDate);
}

- (NSDateComponents *)componentsInTimeZone:(NSTimeZone *)timezone fromDate:(NSDate *)date {
    NSCalendar *copy = [self copy];
    NSDateComponents *result;

    [copy setTimeZone:timezone];
    result = [copy components:(NSCalendarUnitEra | NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay | NSCalendarUnitHour
                               | NSCalendarUnitMinute | NSCalendarUnitSecond | NSCalendarUnitNanosecond | NSCalendarUnitWeekday
                               | NSCalendarUnitWeekdayOrdinal | NSCalendarUnitQuarter | NSCalendarUnitWeekOfMonth
                               | NSCalendarUnitWeekOfYear | NSCalendarUnitYearForWeekOfYear | NSCalendarUnitCalendar
                               | NSCalendarUnitTimeZone)
                     fromDate:date];
    [copy release];
    return result;
}

// the unit characters CF's component functions take, in the order the larger units come first
static const struct { NSCalendarUnit unit; char ch; } kUnitChars[] = {
    { NSCalendarUnitEra, 'G' }, { NSCalendarUnitYear, 'y' }, { NSCalendarUnitYearForWeekOfYear, 'Y' },
    { NSCalendarUnitQuarter, 'Q' }, { NSCalendarUnitMonth, 'M' }, { NSCalendarUnitWeek, '^' },
    { NSCalendarUnitWeekOfYear, 'w' }, { NSCalendarUnitWeekOfMonth, 'W' }, { NSCalendarUnitDay, 'd' },
    { NSCalendarUnitWeekday, 'E' }, { NSCalendarUnitWeekdayOrdinal, 'F' }, { NSCalendarUnitHour, 'H' },
    { NSCalendarUnitMinute, 'm' }, { NSCalendarUnitSecond, 's' }, { NSCalendarUnitNanosecond, '#' }
};
#define NUNITS (sizeof(kUnitChars) / sizeof(kUnitChars[0]))

// the difference between two moments in the requested units, each unit taking what the larger ones left
- (NSDateComponents *)components:(NSCalendarUnit)units fromDate:(NSDate *)start toDate:(NSDate *)end options:(NSCalendarOptions)opts {
    CFCalendarRef calendar = CFC;
    CFAbsoluteTime from, to;
    CFDateComponentsRef result;
    char desc[NUNITS + 1];
    int32_t values[NUNITS];
    int32_t *vector[NUNITS];
    int count = 0;

    if (start == nil || end == nil) {
        return nil;
    }
    from = (CFAbsoluteTime)[start timeIntervalSinceReferenceDate];
    to = (CFAbsoluteTime)[end timeIntervalSinceReferenceDate];
    result = CFDateComponentsCreate(kCFAllocatorDefault);
    for (size_t i = 0; i < NUNITS; i++) {
        if (!(units & kUnitChars[i].unit) || kUnitChars[i].unit == NSCalendarUnitQuarter) {
            continue;
        }
        desc[count] = kUnitChars[i].ch;
        vector[count] = &values[count];
        count++;
    }
    desc[count] = '\0';
    if (units & NSCalendarUnitQuarter) {
        // ICU has no quarter field, whole quarters are counted in months and taken off before the rest
        CFAbsoluteTime at = from;
        int32_t years = 0, months = 0;
        BOOL hadYear = (units & NSCalendarUnitYear) != 0;

        if (units & NSCalendarUnitEra) {
            int32_t eras = 0, *one = &eras;

            CFCalendarGetComponentDifference(calendar, at, to, opts, "G", one);
            CFDateComponentsSetValue(result, kCFCalendarUnitEra, eras);
        }
        if (hadYear) {
            int32_t *one = &years;

            _CFCalendarGetComponentDifferenceV(calendar, at, to, opts, "y", &one, 1);
            CFCalendarAddComponents(calendar, &at, 0, "y", years);
            CFDateComponentsSetValue(result, kCFCalendarUnitYear, years);
        }
        {
            int32_t *one = &months;

            _CFCalendarGetComponentDifferenceV(calendar, at, to, opts, "M", &one, 1);
            CFDateComponentsSetValue(result, kCFCalendarUnitQuarter, months / 3);
            CFCalendarAddComponents(calendar, &at, 0, "M", (int32_t)(months / 3) * 3);
        }
        count = 0;
        for (size_t i = 0; i < NUNITS; i++) {
            if (!(units & kUnitChars[i].unit) || kUnitChars[i].unit == NSCalendarUnitQuarter || kUnitChars[i].unit == NSCalendarUnitEra
                || kUnitChars[i].unit == NSCalendarUnitYear) {
                continue;
            }
            desc[count] = kUnitChars[i].ch;
            vector[count] = &values[count];
            count++;
        }
        desc[count] = '\0';
        from = at;
        units &= ~(NSCalendarUnitEra | NSCalendarUnitYear | NSCalendarUnitQuarter);
    }
    if (count > 0 && _CFCalendarGetComponentDifferenceV(calendar, from, to, opts, desc, vector, count)) {
        count = 0;
        for (size_t i = 0; i < NUNITS; i++) {
            if (!(units & kUnitChars[i].unit) || kUnitChars[i].unit == NSCalendarUnitQuarter) {
                continue;
            }
            CFDateComponentsSetValue(result, (CFCalendarUnit)kUnitChars[i].unit, values[count++]);
        }
    }
    return (NSDateComponents *)_ar(result);
}

- (NSDateComponents *)components:(NSCalendarUnit)units fromDateComponents:(NSDateComponents *)startingDateComp toDateComponents:(NSDateComponents *)resultDateComp options:(NSCalendarOptions)options {
    NSCalendar *calendar = self;
    NSDate *start, *end;

    if (startingDateComp == nil || resultDateComp == nil) {
        return nil;
    }
    if ([startingDateComp calendar] != nil) {
        calendar = [startingDateComp calendar];
    }
    start = [calendar dateFromComponents:startingDateComp];
    end = [calendar dateFromComponents:resultDateComp];
    return (start != nil && end != nil) ? [calendar components:units fromDate:start toDate:end options:options] : nil;
}

- (NSDate *)dateByAddingComponents:(NSDateComponents *)comps toDate:(NSDate *)date options:(NSCalendarOptions)opts {
    CFAbsoluteTime at;
    char desc[NUNITS + 2];
    int32_t vector[NUNITS + 1];
    int count = 0;

    if (comps == nil || date == nil) {
        return nil;
    }
    at = (CFAbsoluteTime)[date timeIntervalSinceReferenceDate];
    for (size_t i = 0; i < NUNITS; i++) {
        NSInteger value = [comps valueForComponent:kUnitChars[i].unit];

        if (kUnitChars[i].unit == NSCalendarUnitWeek && [comps weekOfYear] != NSDateComponentUndefined) {
            continue;
        }
        if (value == NSDateComponentUndefined || kUnitChars[i].unit == NSCalendarUnitQuarter) {
            continue;
        }
        if (kUnitChars[i].unit == NSCalendarUnitMonth && [comps quarter] != NSDateComponentUndefined) {
            value += [comps quarter] * 3;
        }
        desc[count] = kUnitChars[i].ch;
        vector[count++] = (int32_t)value;
    }
    // a quarter with no month is three months
    if ([comps quarter] != NSDateComponentUndefined && [comps month] == NSDateComponentUndefined) {
        desc[count] = 'M';
        vector[count++] = (int32_t)([comps quarter] * 3);
    }
    desc[count] = '\0';
    if (!_CFCalendarAddComponentsV(CFC, &at, (CFOptionFlags)opts, desc, vector, count)) {
        return nil;
    }
    return _nsDate(at);
}

- (NSDate *)dateByAddingUnit:(NSCalendarUnit)unit value:(NSInteger)value toDate:(NSDate *)date options:(NSCalendarOptions)options {
    NSDateComponents *comps = [[NSDateComponents alloc] init];
    NSDate *result;

    [comps setValue:value forComponent:unit];
    result = [self dateByAddingComponents:comps toDate:date options:options];
    [comps release];
    return result;
}

- (void)getEra:(NSInteger *)era year:(NSInteger *)year month:(NSInteger *)month day:(NSInteger *)day fromDate:(NSDate *)date {
    NSDateComponents *c = [self components:(NSCalendarUnitEra | NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay) fromDate:date];

    if (era != NULL) { *era = [c era]; }
    if (year != NULL) { *year = [c year]; }
    if (month != NULL) { *month = [c month]; }
    if (day != NULL) { *day = [c day]; }
}

- (void)getEra:(NSInteger *)era yearForWeekOfYear:(NSInteger *)year weekOfYear:(NSInteger *)week weekday:(NSInteger *)weekday fromDate:(NSDate *)date {
    NSDateComponents *c = [self components:(NSCalendarUnitEra | NSCalendarUnitYearForWeekOfYear | NSCalendarUnitWeekOfYear | NSCalendarUnitWeekday)
                                  fromDate:date];

    if (era != NULL) { *era = [c era]; }
    if (year != NULL) { *year = [c yearForWeekOfYear]; }
    if (week != NULL) { *week = [c weekOfYear]; }
    if (weekday != NULL) { *weekday = [c weekday]; }
}

- (void)getHour:(NSInteger *)hour minute:(NSInteger *)minute second:(NSInteger *)second nanosecond:(NSInteger *)nanosecond fromDate:(NSDate *)date {
    NSDateComponents *c = [self components:(NSCalendarUnitHour | NSCalendarUnitMinute | NSCalendarUnitSecond | NSCalendarUnitNanosecond) fromDate:date];

    if (hour != NULL) { *hour = [c hour]; }
    if (minute != NULL) { *minute = [c minute]; }
    if (second != NULL) { *second = [c second]; }
    if (nanosecond != NULL) { *nanosecond = [c nanosecond]; }
}

- (NSDate *)dateWithEra:(NSInteger)era year:(NSInteger)year month:(NSInteger)month day:(NSInteger)day hour:(NSInteger)hour minute:(NSInteger)minute second:(NSInteger)second nanosecond:(NSInteger)nanosecond {
    NSDateComponents *c = [[NSDateComponents alloc] init];
    NSDate *result;

    [c setEra:era];
    [c setYear:year];
    [c setMonth:month];
    [c setDay:day];
    [c setHour:hour];
    [c setMinute:minute];
    [c setSecond:second];
    [c setNanosecond:nanosecond];
    result = [self dateFromComponents:c];
    [c release];
    return result;
}

- (NSDate *)dateWithEra:(NSInteger)era yearForWeekOfYear:(NSInteger)year weekOfYear:(NSInteger)week weekday:(NSInteger)weekday hour:(NSInteger)hour minute:(NSInteger)minute second:(NSInteger)second nanosecond:(NSInteger)nanosecond {
    NSDateComponents *c = [[NSDateComponents alloc] init];
    NSDate *result;

    [c setEra:era];
    [c setYearForWeekOfYear:year];
    [c setWeekOfYear:week];
    [c setWeekday:weekday];
    [c setHour:hour];
    [c setMinute:minute];
    [c setSecond:second];
    [c setNanosecond:nanosecond];
    result = [self dateFromComponents:c];
    [c release];
    return result;
}

- (NSDate *)startOfDayForDate:(NSDate *)date {
    NSDate *start = nil;

    if (date == nil) {
        return nil;
    }
    return [self rangeOfUnit:NSCalendarUnitDay startDate:&start interval:NULL forDate:date] ? start : nil;
}

// two dates compare by where the unit they fall in starts
- (NSComparisonResult)compareDate:(NSDate *)date1 toDate:(NSDate *)date2 toUnitGranularity:(NSCalendarUnit)unit {
    NSDate *start1 = nil, *start2 = nil;
    NSTimeInterval difference;

    if (date1 == nil || date2 == nil) {
        return NSOrderedSame;
    }
    if (unit == NSCalendarUnitNanosecond || ![self rangeOfUnit:unit startDate:&start1 interval:NULL forDate:date1]
        || ![self rangeOfUnit:unit startDate:&start2 interval:NULL forDate:date2]) {
        start1 = date1;
        start2 = date2;
    }
    difference = [start1 timeIntervalSinceDate:start2];
    return difference < 0 ? NSOrderedAscending : (difference > 0 ? NSOrderedDescending : NSOrderedSame);
}

- (BOOL)isDate:(NSDate *)date1 equalToDate:(NSDate *)date2 toUnitGranularity:(NSCalendarUnit)unit {
    return [self compareDate:date1 toDate:date2 toUnitGranularity:unit] == NSOrderedSame;
}

- (BOOL)isDate:(NSDate *)date1 inSameDayAsDate:(NSDate *)date2 {
    return [self isDate:date1 equalToDate:date2 toUnitGranularity:NSCalendarUnitDay];
}

- (BOOL)isDateInToday:(NSDate *)date {
    return [self isDate:date inSameDayAsDate:[NSDate date]];
}

- (BOOL)isDateInYesterday:(NSDate *)date {
    return [self isDate:date inSameDayAsDate:[self dateByAddingUnit:NSCalendarUnitDay value:-1 toDate:[NSDate date] options:0]];
}

- (BOOL)isDateInTomorrow:(NSDate *)date {
    return [self isDate:date inSameDayAsDate:[self dateByAddingUnit:NSCalendarUnitDay value:1 toDate:[NSDate date] options:0]];
}

- (BOOL)isDateInWeekend:(NSDate *)date {
    return date != nil && _CFCalendarIsDateInWeekend(CFC, _cfDate(date)) ? YES : NO;
}

// walks whole days from DATE, which is enough because a weekend never starts or ends mid-day by more than the day it is in
- (BOOL)rangeOfWeekendStartDate:(NSDate **)datep interval:(NSTimeInterval *)tip containingDate:(NSDate *)date {
    NSDate *day, *probe;
    NSDate *endDay;
    NSTimeInterval length = 0;
    int guard;

    if (date == nil || ![self isDateInWeekend:date]) {
        return NO;
    }
    day = [self startOfDayForDate:date];
    for (guard = 0; guard < 7; guard++) {
        probe = [self dateByAddingUnit:NSCalendarUnitDay value:-1 toDate:day options:0];
        if (probe == nil || ![self isDateInWeekend:probe]) {
            break;
        }
        day = probe;
    }
    endDay = day;
    for (guard = 0; guard < 8; guard++) {
        NSDate *next = [self dateByAddingUnit:NSCalendarUnitDay value:1 toDate:endDay options:0];

        if (next == nil || ![self isDateInWeekend:next]) {
            break;
        }
        endDay = next;
    }
    length = [[self dateByAddingUnit:NSCalendarUnitDay value:1 toDate:endDay options:0] timeIntervalSinceDate:day];
    if (datep != NULL) {
        *datep = day;
    }
    if (tip != NULL) {
        *tip = length;
    }
    return YES;
}

- (BOOL)nextWeekendStartDate:(NSDate **)datep interval:(NSTimeInterval *)tip options:(NSCalendarOptions)options afterDate:(NSDate *)date {
    NSDate *day;
    int step = (options & NSCalendarSearchBackwards) ? -1 : 1;

    if (date == nil) {
        return NO;
    }
    day = [self startOfDayForDate:date];
    for (int guard = 0; guard < 16; guard++) {
        NSDate *start = nil;

        day = [self dateByAddingUnit:NSCalendarUnitDay value:step toDate:day options:0];
        if (day != nil && [self rangeOfWeekendStartDate:&start interval:tip containingDate:day]) {
            if ((step > 0 && [start compare:date] == NSOrderedDescending) || (step < 0 && [start compare:date] == NSOrderedAscending)) {
                if (datep != NULL) {
                    *datep = start;
                }
                return YES;
            }
        }
    }
    return NO;
}

- (void)enumerateDatesStartingAfterDate:(NSDate *)start matchingComponents:(NSDateComponents *)comps options:(NSCalendarOptions)opts usingBlock:(void (^)(NSDate *, BOOL, BOOL *))block {
    CFCalendarRef calendar = CFC;

    if (start == nil || comps == nil || block == NULL) {
        return;
    }
    // CF wants a match policy, the first later time is the default
    if (!(opts & (NSCalendarMatchStrictly | NSCalendarMatchPreviousTimePreservingSmallerUnits | NSCalendarMatchNextTimePreservingSmallerUnits | NSCalendarMatchNextTime))) {
        opts |= NSCalendarMatchNextTime;
    }
    _CFCalendarEnumerateDates(calendar, _cfDate(start), _cfComps(comps), (CFOptionFlags)opts, ^(CFDateRef date, Boolean exact, Boolean *stop) {
        BOOL stopped = NO;
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

        block((NSDate *)date, exact ? YES : NO, &stopped);
        [pool drain];
        if (stopped) {
            *stop = true;
        }
    });
}

- (NSDate *)nextDateAfterDate:(NSDate *)date matchingComponents:(NSDateComponents *)comps options:(NSCalendarOptions)options {
    __block NSDate *found = nil;

    [self enumerateDatesStartingAfterDate:date matchingComponents:comps options:options usingBlock:^(NSDate *match, BOOL exact, BOOL *stop) {
        found = [match retain];
        *stop = YES;
    }];
    return [found autorelease];
}

- (NSDate *)nextDateAfterDate:(NSDate *)date matchingUnit:(NSCalendarUnit)unit value:(NSInteger)value options:(NSCalendarOptions)options {
    NSDateComponents *comps = [[NSDateComponents alloc] init];
    NSDate *result;

    if (!_singleUnit(unit)) {
        [comps release];
        return nil;
    }
    [comps setValue:value forComponent:unit];
    result = [self nextDateAfterDate:date matchingComponents:comps options:options];
    [comps release];
    return result;
}

- (NSDate *)nextDateAfterDate:(NSDate *)date matchingHour:(NSInteger)hour minute:(NSInteger)minute second:(NSInteger)second options:(NSCalendarOptions)options {
    NSDateComponents *comps = [[NSDateComponents alloc] init];
    NSDate *result;

    [comps setHour:hour];
    [comps setMinute:minute];
    [comps setSecond:second];
    result = [self nextDateAfterDate:date matchingComponents:comps options:options];
    [comps release];
    return result;
}

// the date unchanged when it already has the value, else the next one that has it with the smaller time units kept
- (NSDate *)dateBySettingUnit:(NSCalendarUnit)unit value:(NSInteger)value ofDate:(NSDate *)date options:(NSCalendarOptions)opts {
    NSDateComponents *comps = [[[NSDateComponents alloc] init] autorelease];
    NSDateComponents *now;
    BOOL keepHour, keepMinute, keepSecond;

    if (date == nil || !_singleUnit(unit) || unit == NSCalendarUnitCalendar || unit == NSCalendarUnitTimeZone) {
        return nil;
    }
    if ([self component:unit fromDate:date] == value) {
        return date;
    }
    now = [self components:(NSCalendarUnitHour | NSCalendarUnitMinute | NSCalendarUnitSecond) fromDate:date];
    keepHour = !(unit & (NSCalendarUnitHour | NSCalendarUnitMinute | NSCalendarUnitSecond | NSCalendarUnitNanosecond));
    keepMinute = keepHour || unit == NSCalendarUnitHour;
    keepSecond = keepMinute || unit == NSCalendarUnitMinute;
    if (keepHour) {
        [comps setHour:[now hour]];
    }
    if (keepMinute) {
        [comps setMinute:[now minute]];
    }
    if (keepSecond) {
        [comps setSecond:[now second]];
    }
    [comps setValue:value forComponent:unit];
    return [self nextDateAfterDate:date matchingComponents:comps options:(opts & ~NSCalendarMatchStrictly) | NSCalendarMatchNextTime];
}

// the moment of the same day, the day being the one DATE is in
- (NSDate *)dateBySettingHour:(NSInteger)h minute:(NSInteger)m second:(NSInteger)s ofDate:(NSDate *)date options:(NSCalendarOptions)opts {
    NSDate *day, *result;
    NSTimeInterval length = 0;

    if (date == nil || ![self rangeOfUnit:NSCalendarUnitDay startDate:&day interval:&length forDate:date]) {
        return nil;
    }
    result = [self nextDateAfterDate:[day dateByAddingTimeInterval:-1] matchingHour:h minute:m second:s options:opts];
    if (result != nil && [result timeIntervalSinceDate:day] >= length) {
        return nil;
    }
    return result;
}

// every field the components set must read the same on the date
- (BOOL)date:(NSDate *)date matchesComponents:(NSDateComponents *)components {
    NSCalendarUnit units = 0;
    NSDateComponents *actual;

    if (date == nil || components == nil) {
        return NO;
    }
    for (size_t i = 0; i < sizeof(kFieldUnits) / sizeof(kFieldUnits[0]); i++) {
        if ([components valueForComponent:kFieldUnits[i]] != NSDateComponentUndefined && kFieldUnits[i] != NSCalendarUnitWeek) {
            units |= kFieldUnits[i];
        }
    }
    actual = [self components:units fromDate:date];
    for (size_t i = 0; i < sizeof(kFieldUnits) / sizeof(kFieldUnits[0]); i++) {
        if ((units & kFieldUnits[i]) && [actual valueForComponent:kFieldUnits[i]] != [components valueForComponent:kFieldUnits[i]]) {
            return NO;
        }
    }
    return YES;
}

// the state that makes two calendars equal
- (BOOL)isEqual:(id)other {
    NSCalendar *that;

    if (other == self) {
        return YES;
    }
    if (![other isKindOfClass:[NSCalendar class]] || IS_AUTO || _CFIsObjC(CFCalendarGetTypeID(), (void *)other)) {
        return NO;
    }
    that = other;
    return [[self calendarIdentifier] isEqualToString:[that calendarIdentifier]]
        && [[self timeZone] isEqual:[that timeZone]]
        && [self firstWeekday] == [that firstWeekday]
        && [self minimumDaysInFirstWeek] == [that minimumDaysInFirstWeek]
        && [[[self locale] localeIdentifier] isEqualToString:[[that locale] localeIdentifier]];
}

- (NSUInteger)hash {
    if (IS_AUTO) {
        return (NSUInteger)(uintptr_t)self;
    }
    return [[self calendarIdentifier] hash] ^ [[self timeZone] hash] ^ ([self firstWeekday] << 4) ^ ([self minimumDaysInFirstWeek] << 8);
}

- (NSString *)description {
    return [NSString stringWithFormat:@"%@ (%@)", [self calendarIdentifier], IS_AUTO ? @"autoupdatingCurrent" : @"fixed"];
}

// a calendar is mutable, so a copy is a calendar of its own. The auto-updating one stands for itself
- (id)copyWithZone:(NSZone *)zone {
    if (IS_AUTO) {
        return self;
    }
    return (id)_copyCalendar((CFCalendarRef)self);
}

- (id)_snapshot {
    return IS_AUTO ? (id)CFC : self;
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

// keyed archives hold the identifier, the locale and zone, the Gregorian cut-over and the week rules
- (void)encodeWithCoder:(NSCoder *)coder {
    CFDateRef start;

    if (![coder allowsKeyedCoding] || IS_AUTO) {
        return;
    }
    [coder encodeObject:[self calendarIdentifier] forKey:@"NS.identifier"];
    [coder encodeObject:[self locale] forKey:@"NS.locale"];
    [coder encodeObject:[self timeZone] forKey:@"NS.timezone"];
    start = CFCalendarCopyGregorianStartDate((CFCalendarRef)self);
    if (start != NULL) {
        [coder encodeObject:(NSDate *)start forKey:@"NS.gstartdate"];
        CFRelease(start);
    }
    [coder encodeInteger:(NSInteger)[self firstWeekday] forKey:@"NS.firstwkdy"];
    [coder encodeInteger:(NSInteger)[self minimumDaysInFirstWeek] forKey:@"NS.mindays"];
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    NSCalendar *calendar;
    NSString *identifier = [coder decodeObjectForKey:@"NS.identifier"];
    NSLocale *locale = [coder decodeObjectForKey:@"NS.locale"];
    NSTimeZone *zone = [coder decodeObjectForKey:@"NS.timezone"];
    NSDate *start = [coder decodeObjectForKey:@"NS.gstartdate"];

    calendar = [[NSCalendar alloc] initWithCalendarIdentifier:identifier != nil ? identifier : NSCalendarIdentifierGregorian];
    if (calendar == nil) {
        return nil;
    }
    if (locale != nil) {
        [calendar setLocale:locale];
    }
    if (zone != nil) {
        [calendar setTimeZone:zone];
    }
    if (start != nil) {
        CFCalendarSetGregorianStartDate((CFCalendarRef)calendar, _cfDate(start));
    }
    if ([coder containsValueForKey:@"NS.firstwkdy"]) {
        [calendar setFirstWeekday:(NSUInteger)[coder decodeIntegerForKey:@"NS.firstwkdy"]];
    }
    if ([coder containsValueForKey:@"NS.mindays"]) {
        [calendar setMinimumDaysInFirstWeek:(NSUInteger)[coder decodeIntegerForKey:@"NS.mindays"]];
    }
    return calendar;
}

// CF owns the count of the objects CF made, NSObject's would let CFRelease free them under a retainer
- (id)retain {
    if (IS_AUTO) {
        return [super retain];
    }
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (IS_AUTO) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (IS_AUTO)
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (IS_AUTO)
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (IS_AUTO) {
        return [super retainCount];
    }
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}

@end

@implementation __NSAutoCalendar

- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }

- (void)encodeWithCoder:(NSCoder *)coder {
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    return (id)[NSCalendar autoupdatingCurrentCalendar];
}

@end

#if DEPLOYMENT_RUNTIME_OBJC
__attribute__((constructor))
static void __NSCFCalendarBridgeInit(void) {
    _CFRuntimeBridgeClasses(CFCalendarGetTypeID(), "NSCalendar");
    _CFRuntimeBridgeClasses(CFDateComponentsGetTypeID(), "NSDateComponents");
}
#endif
