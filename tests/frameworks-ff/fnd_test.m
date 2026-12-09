// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <math.h>
#import <Foundation/Foundation.h>
#include <pthread.h>
#include "common.h"

static int probeFreed;
@interface BlkProbe : NSObject
@end
@implementation BlkProbe
- (void)dealloc { probeFreed++; [super dealloc]; }
@end
@interface BlkRunner : NSObject
+ (void)invokeBlockCopy:(void (^)(void))b;
@end
@implementation BlkRunner
+ (void)invokeBlockCopy:(void (^)(void))b { b(); }
@end

static void *blockThread(void *arg)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    BlkProbe *obj = [[[BlkProbe alloc] init] autorelease];
    void (^blk)(void) = ^{ if (probeFreed == 0) [obj description]; };
    [BlkRunner performSelectorOnMainThread:@selector(invokeBlockCopy:) withObject:[[blk copy] autorelease] waitUntilDone:NO];
    [pool drain];
    return NULL;
}

// a timer target whose callout invalidates the timer, so the timer and the target lose their last references inside it
static int timerTargetFreed, timerTargetTicks;
@interface FireTarget : NSObject
- (void)tick:(NSTimer *)timer;
@end
@implementation FireTarget
- (void)tick:(NSTimer *)timer { timerTargetTicks++; [timer invalidate]; }
- (void)dealloc { timerTargetFreed++; [super dealloc]; }
@end

// an NSString that only supplies the primitives, as Tk's TKNSString does
@interface PrimitiveString : NSString {
    NSString *_text;
}
- (instancetype)initWithText:(NSString *)text;
@end

@implementation PrimitiveString
- (instancetype)initWithText:(NSString *)text {
    if ((self = [self init]) != nil)
        _text = [text copy];
    return self;
}
- (void)dealloc {
    [_text release];
    [super dealloc];
}
- (NSUInteger)length { return [_text length]; }
- (unichar)characterAtIndex:(NSUInteger)index { return [_text characterAtIndex:index]; }
@end

static NSInteger byLength(id a, id b, void *context) {
    NSUInteger x = [a length], y = [b length];

    return x < y ? NSOrderedAscending : x > y ? NSOrderedDescending : NSOrderedSame;
}

int main(void)
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSIndexPath *p = [NSIndexPath indexPathForItem:3 inSection:1];
    CHECK(p.item == 3 && p.section == 1 && [p length] == 2, "index path item and section");
    NSIndexPath *q = [[p indexPathByRemovingLastIndex] indexPathByAddingIndex:5];
    CHECK([p compare:q] == NSOrderedAscending && ![p isEqual:q], "index paths compare");
    NSRelativeDateTimeFormatter *f = [[NSRelativeDateTimeFormatter alloc] init];
    CHECK([[f localizedStringFromTimeInterval:-7200] isEqual:@"2 hours ago"], "2 hours ago: %@", [f localizedStringFromTimeInterval:-7200]);
    CHECK([[f localizedStringFromTimeInterval:172800] isEqual:@"in 2 days"], "in 2 days");
    f.dateTimeStyle = NSRelativeDateTimeFormatterStyleNamed;
    CHECK([[f localizedStringFromTimeInterval:-86400] isEqual:@"yesterday"], "yesterday");
    CHECK([NSFileTypeForHFSTypeCode('TEXT') isEqual:@"'TEXT'"], "HFS type code string");
    NSString *a = @"x", *b = @"y";
    NSDictionary *d = NSDictionaryOfVariableBindings(a, b);
    CHECK([[d objectForKey:@"b"] isEqual:@"y"] && [d count] == 2, "variable bindings");
    __block int fired = 0;
    NSBackgroundActivityScheduler *s = [[NSBackgroundActivityScheduler alloc] initWithIdentifier:@"t"];
    s.interval = 0.2;
    [s scheduleWithBlock:^(void (^done)(NSInteger)) { fired++; done(NSBackgroundActivityResultFinished); }];
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.8]];
    CHECK(fired == 1, "one-shot background activity fired once: %d", fired);
    [s invalidate];
    pthread_t th;
    pthread_create(&th, NULL, blockThread, NULL);
    pthread_join(th, NULL);
    CHECK(probeFreed == 0, "captured object survives its pool drain: %d", probeFreed);
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
    CHECK(probeFreed == 1, "captured object freed after the block ran: %d", probeFreed);
    {
        NSAutoreleasePool *tp = [[NSAutoreleasePool alloc] init];
        FireTarget *ft = [[FireTarget alloc] init];

        [NSTimer scheduledTimerWithTimeInterval:0.05 target:ft selector:@selector(tick:) userInfo:nil repeats:YES];
        [ft release];
        [tp drain];
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.4]];
        CHECK(timerTargetTicks == 1, "a timer invalidated by its callout fires once: %d", timerTargetTicks);
        CHECK(timerTargetFreed == 1, "the timer target is freed after the callout: %d", timerTargetFreed);
    }
    {
        NSDateFormatter *df = [[NSDateFormatter alloc] init];
        NSDate *epoch = [NSDate dateWithTimeIntervalSince1970:0];

        [df setLocale:[[[NSLocale alloc] initWithLocaleIdentifier:@"en_US_POSIX"] autorelease]];
        [df setDateFormat:@"yyyy-MM-dd HH:mm"];
        [df setTimeZone:[NSTimeZone timeZoneForSecondsFromGMT:0]];
        CHECK([df timeZone] != nil && [[df timeZone] secondsFromGMT] == 0, "date formatter keeps its time zone");
        CHECK([[df stringFromDate:epoch] isEqual:@"1970-01-01 00:00"], "date formatter formats in its zone: %s", [[df stringFromDate:epoch] UTF8String]);
        [df setTimeZone:[NSTimeZone timeZoneForSecondsFromGMT:9 * 3600]];
        CHECK([[df stringFromDate:epoch] isEqual:@"1970-01-01 09:00"], "a new zone changes the output: %s", [[df stringFromDate:epoch] UTF8String]);
        [df setFormattingContext:2];
        CHECK([df formattingContext] == 2, "date formatter keeps its formatting context");
        [df setCalendar:[[[NSCalendar alloc] initWithCalendarIdentifier:@"gregorian"] autorelease]];
        CHECK([df calendar] != nil, "date formatter keeps its calendar");
        [df setDoesRelativeDateFormatting:YES];
        CHECK([df doesRelativeDateFormatting], "date formatter keeps relative formatting");
        [df release];
    }
    {
        NSTimeZone *utc = [NSTimeZone timeZoneForSecondsFromGMT:0];
        NSLocale *enUS = [[[NSLocale alloc] initWithLocaleIdentifier:@"en_US"] autorelease];
        NSCalendar *cal = [[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian] autorelease];
        NSDateComponents *dc = [[[NSDateComponents alloc] init] autorelease];
        NSDate *epoch = [NSDate dateWithTimeIntervalSince1970:0];

        [cal setTimeZone:utc];
        [cal setLocale:enUS];
        CHECK([[cal calendarIdentifier] isEqual:@"gregorian"], "calendar keeps its identifier");
        CHECK([NSCalendar calendarWithIdentifier:@"no-such-calendar"] == nil, "an unknown identifier gives no calendar");
        CHECK([cal firstWeekday] == 1 && [cal minimumDaysInFirstWeek] == 1, "gregorian week rules of en_US: %lu %lu", (unsigned long)[cal firstWeekday], (unsigned long)[cal minimumDaysInFirstWeek]);
        [cal setMinimumDaysInFirstWeek:9];
        CHECK([cal minimumDaysInFirstWeek] == 7, "minimum days clamp to 7");
        [cal setMinimumDaysInFirstWeek:0];
        CHECK([cal minimumDaysInFirstWeek] == 1, "minimum days clamp to 1");
        [cal setMinimumDaysInFirstWeek:1];

        CHECK([dc year] == NSDateComponentUndefined && [dc weekday] == NSDateComponentUndefined && ![dc isLeapMonth], "fresh components are undefined");
        NSDateComponents *e = [cal components:NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay | NSCalendarUnitHour | NSCalendarUnitWeekday
                                     fromDate:epoch];
        CHECK([e year] == 1970 && [e month] == 1 && [e day] == 1 && [e hour] == 0 && [e weekday] == 5, "epoch components: %ld-%ld-%ld wd %ld", (long)[e year], (long)[e month], (long)[e day], (long)[e weekday]);
        CHECK([e minute] == NSDateComponentUndefined, "components not asked for stay undefined");

        [dc setYear:2024]; [dc setMonth:2]; [dc setDay:29]; [dc setHour:12]; [dc setMinute:30]; [dc setSecond:15];
        NSDate *leap = [cal dateFromComponents:dc];
        CHECK(leap != nil && (long long)[leap timeIntervalSince1970] == 1709209815LL, "date from components: %lld", (long long)[leap timeIntervalSince1970]);
        NSDateComponents *copy = [[dc copy] autorelease];
        CHECK([copy isEqual:dc] && copy != dc && [copy hash] == [dc hash], "components copy equal to the original");
        [copy setDay:28];
        CHECK(![copy isEqual:dc] && [dc day] == 29, "a components copy is independent");

        NSDateComponents *one = [[[NSDateComponents alloc] init] autorelease];
        [one setYear:1];
        NSDate *plus = [cal dateByAddingComponents:one toDate:leap options:0];
        CHECK((long long)[plus timeIntervalSince1970] == 1740745815LL, "29 Feb plus a year is 28 Feb: %lld", (long long)[plus timeIntervalSince1970]);
        CHECK([[cal dateByAddingUnit:NSCalendarUnitDay value:1 toDate:leap options:0] timeIntervalSinceDate:leap] == 86400, "add a day");
        NSDateComponents *quarters = [[[NSDateComponents alloc] init] autorelease];
        [quarters setQuarter:1];
        CHECK([[cal componentsInTimeZone:utc fromDate:[cal dateByAddingComponents:quarters toDate:leap options:0]] month] == 5, "a quarter adds three months");

        NSDate *jan31 = [cal dateWithEra:1 year:2024 month:1 day:31 hour:0 minute:0 second:0 nanosecond:0];
        NSDate *mar1 = [cal dateWithEra:1 year:2024 month:3 day:1 hour:0 minute:0 second:0 nanosecond:0];
        NSDateComponents *diff = [cal components:NSCalendarUnitMonth | NSCalendarUnitDay fromDate:jan31 toDate:mar1 options:0];
        CHECK([diff month] == 1 && [diff day] == 1, "31 Jan to 1 Mar is a month and a day: %ld %ld", (long)[diff month], (long)[diff day]);
        diff = [cal components:NSCalendarUnitQuarter | NSCalendarUnitDay fromDate:jan31 toDate:[cal dateWithEra:1 year:2024 month:8 day:31 hour:0 minute:0 second:0 nanosecond:0] options:0];
        CHECK([diff quarter] == 2 && [diff day] > 0, "quarters in a difference: %ld %ld", (long)[diff quarter], (long)[diff day]);
        CHECK([cal component:NSCalendarUnitQuarter fromDate:leap] == 1, "quarter of a date");
        CHECK([cal component:NSCalendarUnitYear | NSCalendarUnitMonth fromDate:leap] == NSDateComponentUndefined, "two bits are no unit for component:fromDate:");
        NSRange feb = [cal rangeOfUnit:NSCalendarUnitDay inUnit:NSCalendarUnitMonth forDate:leap];
        CHECK(feb.location == 1 && feb.length == 29, "days in February 2024: %lu", (unsigned long)feb.length);
        CHECK([cal rangeOfUnit:NSCalendarUnitDay inUnit:NSCalendarUnitMonth | NSCalendarUnitYear forDate:leap].location == NSNotFound, "two bits are no unit for ranges");
        CHECK([cal ordinalityOfUnit:NSCalendarUnitDay inUnit:NSCalendarUnitYear forDate:leap] == 60, "29 Feb is day 60");
        CHECK([cal ordinalityOfUnit:NSCalendarUnitDay inUnit:NSCalendarUnitMonth | NSCalendarUnitYear forDate:leap] == NSNotFound, "two bits have no ordinality");
        NSDate *start = nil; NSTimeInterval len = 0;
        CHECK([cal rangeOfUnit:NSCalendarUnitDay startDate:&start interval:&len forDate:leap] && len == 86400 && (long long)[start timeIntervalSince1970] == 1709164800LL, "day range of a date");
        CHECK(![cal rangeOfUnit:NSCalendarUnitDay | NSCalendarUnitHour startDate:&start interval:&len forDate:leap], "two bits have no time range");
        CHECK([[cal startOfDayForDate:leap] isEqual:start], "start of day");
        CHECK([cal compareDate:leap toDate:plus toUnitGranularity:NSCalendarUnitMonth] == NSOrderedAscending && [cal isDate:leap inSameDayAsDate:[leap dateByAddingTimeInterval:60]], "granular comparison");
        NSDate *sat = [NSDate dateWithTimeIntervalSince1970:1709380800];
        CHECK([cal isDateInWeekend:sat] && ![cal isDateInWeekend:leap], "weekend days");
        NSDate *wk = nil; NSTimeInterval wl = 0;
        CHECK([cal rangeOfWeekendStartDate:&wk interval:&wl containingDate:sat] && wl == 2 * 86400, "weekend range: %f", wl);
        CHECK([cal nextWeekendStartDate:&wk interval:&wl options:0 afterDate:leap] && (long long)[wk timeIntervalSince1970] == 1709337600LL, "next weekend");

        NSDateComponents *mid = [[[NSDateComponents alloc] init] autorelease];
        [mid setHour:0]; [mid setMinute:0]; [mid setSecond:0];
        NSDate *next = [cal nextDateAfterDate:leap matchingComponents:mid options:NSCalendarMatchNextTime];
        CHECK((long long)[next timeIntervalSince1970] == 1709251200LL, "next midnight: %lld", (long long)[next timeIntervalSince1970]);
        CHECK([cal date:next matchesComponents:mid], "a date matches its components");
        __block int found = 0;
        NSDateComponents *thursdays = [[[NSDateComponents alloc] init] autorelease];
        [thursdays setWeekday:5];
        [cal enumerateDatesStartingAfterDate:leap matchingComponents:thursdays options:NSCalendarMatchNextTime usingBlock:^(NSDate *d, BOOL exact, BOOL *stop) {
            if (++found == 3) *stop = YES;
        }];
        CHECK(found == 3, "enumeration stops where the block says: %d", found);
        CHECK([[cal dateBySettingHour:8 minute:0 second:0 ofDate:leap options:0] timeIntervalSinceDate:[cal startOfDayForDate:leap]] == 8 * 3600, "date by setting the time of day");
        CHECK([cal dateBySettingUnit:NSCalendarUnitDay value:29 ofDate:leap options:0] == leap, "setting a unit to its own value changes nothing");

        CHECK([[cal monthSymbols] count] == 12 && [[[cal monthSymbols] objectAtIndex:0] isEqual:@"January"], "month symbols");
        CHECK([[[cal weekdaySymbols] objectAtIndex:0] isEqual:@"Sunday"] && [[cal AMSymbol] isEqual:@"AM"], "weekday and am symbols");

        NSCalendar *iso = [NSCalendar calendarWithIdentifier:NSCalendarIdentifierISO8601];
        CHECK([iso firstWeekday] == 2 && [iso minimumDaysInFirstWeek] == 4, "iso8601 weeks start Monday with 4 days: %lu %lu", (unsigned long)[iso firstWeekday], (unsigned long)[iso minimumDaysInFirstWeek]);
        NSCalendar *buddhist = [NSCalendar calendarWithIdentifier:NSCalendarIdentifierBuddhist];
        [buddhist setTimeZone:utc];
        CHECK([[buddhist components:NSCalendarUnitYear fromDate:epoch] year] == 2513, "buddhist year of 1970");
        NSCalendar *hebrew = [NSCalendar calendarWithIdentifier:NSCalendarIdentifierHebrew];
        [hebrew setTimeZone:utc];
        CHECK([[hebrew components:NSCalendarUnitYear fromDate:epoch] year] == 5730, "hebrew year of 1970");

        NSCalendar *a = [NSCalendar currentCalendar];
        CHECK(a != [NSCalendar currentCalendar] && [a isEqual:[NSCalendar currentCalendar]], "current calendar is made fresh each time");
        NSCalendar *twin = [[cal copy] autorelease];
        CHECK([twin isEqual:cal] && twin != cal && [twin hash] == [cal hash], "a calendar copy equals the calendar");
        [twin setFirstWeekday:3];
        CHECK(![twin isEqual:cal] && [cal firstWeekday] == 1, "a calendar copy is independent");
        NSCalendar *au = [NSCalendar autoupdatingCurrentCalendar];
        CHECK(au == [NSCalendar autoupdatingCurrentCalendar] && ![au isEqual:[NSCalendar currentCalendar]] && ![[NSCalendar currentCalendar] isEqual:au], "auto-updating calendar equals only itself");
        CHECK([au calendarIdentifier] != nil && [[au components:NSCalendarUnitYear fromDate:epoch] year] == 1970 && [au copy] == au, "auto-updating calendar acts as the current one");

        NSDateFormatter *cf = [[[NSDateFormatter alloc] init] autorelease];
        [cf setCalendar:buddhist];
        [cf setLocale:[[[NSLocale alloc] initWithLocaleIdentifier:@"en_US_POSIX"] autorelease]];
        [cf setTimeZone:utc];
        [cf setDateFormat:@"yyyy"];
        CHECK([[cf stringFromDate:epoch] isEqual:@"2513"], "a formatter formats in its calendar: %s", [[cf stringFromDate:epoch] UTF8String]);
        [cf setCalendar:au];
        CHECK([[cf stringFromDate:epoch] isEqual:@"1970"], "a formatter takes the auto-updating calendar");
    }
    {
        NSTimeZone *ny = [NSTimeZone timeZoneWithName:@"America/New_York"];
        NSDate *summer = [NSDate dateWithTimeIntervalSince1970:1720000000], *winter = [NSDate dateWithTimeIntervalSince1970:1700000000];

        CHECK(ny != nil && [NSTimeZone timeZoneWithName:@"Not/AZone"] == nil, "time zone by name, nil for an unknown one");
        CHECK([ny secondsFromGMTForDate:summer] == -4 * 3600 && [ny secondsFromGMTForDate:winter] == -5 * 3600, "New York offsets");
        CHECK([ny isDaylightSavingTimeForDate:summer] && ![ny isDaylightSavingTimeForDate:winter] && [ny daylightSavingTimeOffsetForDate:summer] == 3600, "New York daylight saving");
        CHECK([[ny nextDaylightSavingTimeTransitionAfterDate:winter] timeIntervalSinceDate:winter] > 0 && [[NSTimeZone timeZoneForSecondsFromGMT:0] nextDaylightSavingTimeTransitionAfterDate:winter] == nil, "next transition, none for a fixed zone");
        NSTimeZone *tokyo = [NSTimeZone timeZoneForSecondsFromGMT:9 * 3600];
        CHECK([[tokyo name] isEqual:@"GMT+0900"] && [tokyo secondsFromGMT] == 9 * 3600, "offset zone name: %s", [[tokyo name] UTF8String]);
        CHECK([ny isEqual:[NSTimeZone timeZoneWithName:@"America/New_York"]] && [ny hash] == [[NSTimeZone timeZoneWithName:@"America/New_York"] hash] && ![ny isEqual:tokyo], "zone equality by name");
        CHECK([[[NSTimeZone timeZoneWithAbbreviation:@"JST"] name] isEqual:@"Asia/Tokyo"] && [NSTimeZone timeZoneWithAbbreviation:@"QQQ"] == nil, "zone by abbreviation");
        NSTimeZone *local = [NSTimeZone localTimeZone];
        CHECK(local == [NSTimeZone localTimeZone] && ![local isEqual:[NSTimeZone systemTimeZone]] && [[local name] isEqual:[[NSTimeZone systemTimeZone] name]], "local zone tracks the system zone and equals only itself");
        CHECK([[ny localizedName:NSTimeZoneNameStyleStandard locale:[NSLocale localeWithLocaleIdentifier:@"en_US"]] length] > 0, "localized zone name");
        CHECK([[NSTimeZone knownTimeZoneNames] count] > 100 && [[NSTimeZone abbreviationDictionary] objectForKey:@"JST"] != nil, "zone names and abbreviations");
    }
    {
        NSLocale *fr = [NSLocale localeWithLocaleIdentifier:@"fr_FR"];
        NSLocale *us = [NSLocale localeWithLocaleIdentifier:@"en_US"];

        CHECK([[fr localeIdentifier] isEqual:@"fr_FR"] && [[fr languageCode] isEqual:@"fr"] && [[fr countryCode] isEqual:@"FR"], "locale parts");
        CHECK([[fr objectForKey:NSLocaleLanguageCode] isEqual:@"fr"] && [[fr decimalSeparator] isEqual:@","] && [[us decimalSeparator] isEqual:@"."], "locale separators");
        CHECK([[fr currencyCode] isEqual:@"EUR"] && ![us usesMetricSystem] && [fr usesMetricSystem], "locale currency and measurement");
        CHECK([[us objectForKey:NSLocaleCalendar] isKindOfClass:[NSCalendar class]], "the locale calendar is an NSCalendar");
        CHECK([us isEqual:[NSLocale localeWithLocaleIdentifier:@"en_US"]] && ![us isEqual:fr] && [us hash] == [[NSLocale localeWithLocaleIdentifier:@"en_US"] hash], "locale equality");
        NSLocale *autoLocale = [NSLocale autoupdatingCurrentLocale];
        CHECK(autoLocale == [NSLocale autoupdatingCurrentLocale] && ![autoLocale isEqual:[NSLocale currentLocale]] && [autoLocale localeIdentifier] != nil, "auto-updating locale equals only itself");
        CHECK([[NSLocale canonicalLocaleIdentifierFromString:@"en-us"] isEqual:@"en_US"], "canonical locale identifier: %s", [[NSLocale canonicalLocaleIdentifierFromString:@"en-us"] UTF8String]);
        NSDictionary *parts = [NSLocale componentsFromLocaleIdentifier:@"zh_Hans_CN"];
        CHECK([[parts objectForKey:NSLocaleScriptCode] isEqual:@"Hans"] && [[NSLocale localeIdentifierFromComponents:parts] isEqual:@"zh_Hans_CN"], "locale components");
        CHECK([NSLocale characterDirectionForLanguage:@"ar"] == NSLocaleLanguageDirectionRightToLeft, "language direction");
        CHECK([[fr displayNameForKey:NSLocaleCountryCode value:@"DE"] length] > 0, "display name of a country");
    }
    {
        NSCalendar *cal = [NSCalendar calendarWithIdentifier:NSCalendarIdentifierGregorian];
        NSTimeZone *tz = [NSTimeZone timeZoneWithName:@"Asia/Tokyo"];
        NSData *blob;
        NSCalendar *back;

        [cal setTimeZone:tz];
        [cal setFirstWeekday:2];
        blob = [NSKeyedArchiver archivedDataWithRootObject:cal];
        back = blob != nil ? [NSKeyedUnarchiver unarchiveObjectWithData:blob] : nil;
        CHECK(back != nil && [back isEqual:cal], "a calendar survives a keyed archive");
        blob = [NSKeyedArchiver archivedDataWithRootObject:tz];
        CHECK(blob != nil && [[NSKeyedUnarchiver unarchiveObjectWithData:blob] isEqual:tz], "a time zone survives a keyed archive");
        blob = [NSKeyedArchiver archivedDataWithRootObject:[NSLocale localeWithLocaleIdentifier:@"de_DE"]];
        CHECK(blob != nil && [[[NSKeyedUnarchiver unarchiveObjectWithData:blob] localeIdentifier] isEqual:@"de_DE"], "a locale survives a keyed archive");
        blob = [NSKeyedArchiver archivedDataWithRootObject:[NSCalendar autoupdatingCurrentCalendar]];
        CHECK(blob != nil && [NSKeyedUnarchiver unarchiveObjectWithData:blob] == [NSCalendar autoupdatingCurrentCalendar], "the auto-updating calendar archives as itself");
        NSDateComponents *dc = [[[NSDateComponents alloc] init] autorelease];
        [dc setYear:2020]; [dc setWeekOfYear:7];
        blob = [NSKeyedArchiver archivedDataWithRootObject:dc];
        CHECK(blob != nil && [[NSKeyedUnarchiver unarchiveObjectWithData:blob] isEqual:dc], "components survive a keyed archive");
    }
    {
        NSString *file = @"/tmp/fnd_mutable.txt";
        NSError *readError = nil;
        NSMutableString *ms;

        [@"from a file" writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        ms = [NSMutableString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:&readError];
        [ms appendFormat:@" and %@", @"more"];
        CHECK([ms isEqualToString:@"from a file and more"], "a mutable string read from a file takes appends: %s", [ms UTF8String]);
        ms = [[NSMutableString alloc] initWithContentsOfFile:file encoding:NSUTF8StringEncoding error:&readError];
        [ms appendString:@"!"];
        CHECK([ms isEqualToString:@"from a file!"], "initWithContentsOfFile on a mutable string is mutable");
        [ms release];
        ms = [NSMutableString stringWithContentsOfFile:file];
        [ms appendString:@"?"];
        CHECK([ms isEqualToString:@"from a file?"], "the file reader without an encoding is mutable too");
        [[NSFileManager defaultManager] removeItemAtPath:file error:NULL];
    }
    CHECK([[[NSDate dateWithTimeIntervalSinceReferenceDate:0] description] isEqual:@"2001-01-01 00:00:00 +0000"], "date description in UTC: %s", [[[NSDate dateWithTimeIntervalSinceReferenceDate:0] description] UTF8String]);
    CHECK([[[NSDate dateWithTimeIntervalSince1970:86400 + 3661.9] description] isEqual:@"1970-01-02 01:01:01 +0000"], "date description drops the fraction");
    {
        NSError *codingError = nil;
        NSData *packed = [NSKeyedArchiver archivedDataWithRootObject:@[ @"a", @"b" ] requiringSecureCoding:YES error:NULL];
        NSArray *unpacked = [NSKeyedUnarchiver unarchivedObjectOfClasses:[NSSet setWithObjects:[NSArray class], [NSString class], nil] fromData:packed error:&codingError];

        CHECK([unpacked count] == 2 && codingError == nil, "a secure unarchive with the right classes gives the array");
        codingError = nil;
        CHECK([NSKeyedUnarchiver unarchivedObjectOfClass:[NSDictionary class] fromData:packed error:&codingError] == nil && codingError != nil &&
              [codingError code] == 4864, "a secure unarchive with the wrong class fails with error 4864");
        codingError = nil;
        NSArray *strings = [NSKeyedUnarchiver unarchivedArrayOfObjectsOfClass:[NSString class] fromData:packed error:&codingError];
        CHECK([strings count] == 2, "an unarchived array of strings");
        codingError = nil;
        CHECK([NSKeyedUnarchiver unarchivedArrayOfObjectsOfClass:[NSNumber class] fromData:packed error:&codingError] == nil && codingError != nil,
              "an array of the wrong element class fails");
        NSKeyedUnarchiver *reader = [[NSKeyedUnarchiver alloc] initForReadingFromData:packed error:NULL];
        [reader setRequiresSecureCoding:YES];
        [reader setDecodingFailurePolicy:NSDecodingFailurePolicySetErrorAndReturn];
        CHECK([reader requiresSecureCoding], "an unarchiver keeps its secure coding flag");
        CHECK([reader decodingFailurePolicy] == NSDecodingFailurePolicySetErrorAndReturn && [reader error] == nil, "an unarchiver keeps its failure policy and starts without an error");
        [reader release];
    }
    {
        NSError *resError = nil;
        NSString *resPath = @"/tmp/fnd_resource.txt";
        NSURL *resURL = [NSURL fileURLWithPath:resPath];
        NSDictionary *resValues;
        id resValue = nil;

        [@"twelve bytes" writeToFile:resPath atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        resValues = [resURL resourceValuesForKeys:@[ NSURLNameKey, NSURLIsDirectoryKey, NSURLIsRegularFileKey, NSURLFileSizeKey, NSURLContentModificationDateKey ] error:&resError];
        CHECK([[resValues objectForKey:NSURLNameKey] isEqual:@"fnd_resource.txt"], "resource name");
        CHECK([[resValues objectForKey:NSURLIsDirectoryKey] boolValue] == NO && [[resValues objectForKey:NSURLIsRegularFileKey] boolValue], "a file is regular and not a directory");
        CHECK([[resValues objectForKey:NSURLFileSizeKey] integerValue] == 12, "resource file size");
        CHECK([[resValues objectForKey:NSURLContentModificationDateKey] isKindOfClass:[NSDate class]], "resource modification date");
        CHECK([[NSURL fileURLWithPath:@"/tmp"] getResourceValue:&resValue forKey:NSURLIsDirectoryKey error:NULL] && [resValue boolValue], "a directory says so");
        CHECK([resURL checkResourceIsReachableAndReturnError:NULL], "an existing file is reachable");
        [[NSFileManager defaultManager] removeItemAtPath:resPath error:NULL];
        resError = nil;
        CHECK(![resURL checkResourceIsReachableAndReturnError:&resError] && [resError code] == 260, "a missing file is not reachable, error 260");
        CHECK([resURL resourceValuesForKeys:@[ NSURLNameKey ] error:NULL] == nil, "no values for a missing file");
    }
    {
        NSArray *before = @[ @"a", @"b", @"c" ], *after = @[ @"a", @"c", @"d" ];
        NSOrderedCollectionDifference *diff = [after differenceFromArray:before];

        CHECK([[diff removals] count] == 1 && [[[[diff removals] objectAtIndex:0] object] isEqual:@"b"] && [[[diff removals] objectAtIndex:0] index] == 1, "difference removal of b at 1");
        CHECK([[diff insertions] count] == 1 && [[[[diff insertions] objectAtIndex:0] object] isEqual:@"d"] && [[[diff insertions] objectAtIndex:0] index] == 2, "difference insertion of d at 2");
        CHECK([[before arrayByApplyingDifference:diff] isEqual:after], "applying the difference gives the new array");
        CHECK([[after arrayByApplyingDifference:[diff inverseDifference]] isEqual:before], "the inverse difference goes back");
        CHECK(![[before differenceFromArray:before] hasChanges], "equal arrays have no changes");
        NSArray *ones = @[ @1, @2, @3 ], *rotated = @[ @3, @1, @2 ];
        NSOrderedCollectionDifference *moves = [rotated differenceFromArray:ones withOptions:NSOrderedCollectionDifferenceCalculationInferMoves];
        CHECK([[ones arrayByApplyingDifference:moves] isEqual:rotated], "a difference with inferred moves still applies");
        CHECK([[[moves insertions] objectAtIndex:0] associatedIndex] != NSNotFound, "an inferred move names its other index");
        NSOrderedCollectionDifference *loose = [@[ @"A", @"B" ] differenceFromArray:@[ @"a", @"b" ] withOptions:0 usingEquivalenceTest:^BOOL(id x, id y) { return [x caseInsensitiveCompare:y] == NSOrderedSame; }];
        CHECK(![loose hasChanges], "a custom equivalence test decides what is the same");
    }
    {
        NSDecimalNumber *a = [NSDecimalNumber decimalNumberWithString:@"0.1"], *b = [NSDecimalNumber decimalNumberWithString:@"0.2"];
        NSDecimalNumber *sum = [a decimalNumberByAdding:b];
        NSDecimalNumberHandler *two = [NSDecimalNumberHandler decimalNumberHandlerWithRoundingMode:NSRoundPlain scale:2 raiseOnExactness:NO raiseOnOverflow:NO raiseOnUnderflow:NO raiseOnDivideByZero:NO];

        CHECK([[sum description] isEqual:@"0.3"], "0.1 + 0.2 is exactly 0.3");
        CHECK([sum compare:[NSDecimalNumber decimalNumberWithString:@"0.3"]] == NSOrderedSame, "decimal compare");
        CHECK([[[NSDecimalNumber decimalNumberWithString:@"12.5"] decimalNumberByMultiplyingBy:[NSDecimalNumber decimalNumberWithString:@"-4"]] isEqual:[NSDecimalNumber decimalNumberWithString:@"-50"]], "decimal multiply");
        CHECK([[[[NSDecimalNumber decimalNumberWithString:@"1"] decimalNumberByDividingBy:[NSDecimalNumber decimalNumberWithString:@"4"]] description] isEqual:@"0.25"], "decimal divide");
        CHECK([[[[NSDecimalNumber decimalNumberWithString:@"2.345"] decimalNumberByRoundingAccordingToBehavior:two] description] isEqual:@"2.35"], "round plain to two places");
        CHECK([[[[NSDecimalNumber decimalNumberWithString:@"10"] decimalNumberByRaisingToPower:3] description] isEqual:@"1000"], "decimal power");
        CHECK([[[NSDecimalNumber decimalNumberWithMantissa:15 exponent:-1 isNegative:YES] description] isEqual:@"-1.5"], "decimal from mantissa");
        CHECK(fabs([[NSDecimalNumber decimalNumberWithString:@"3.25"] doubleValue] - 3.25) < 1e-12 && [[NSDecimalNumber decimalNumberWithString:@"42.9"] intValue] == 42, "decimal as double and int");
        CHECK(isnan([[NSDecimalNumber notANumber] doubleValue]) && [[[NSDecimalNumber notANumber] description] isEqual:@"NaN"], "not a number");
        CHECK([[NSDecimalNumber decimalNumberWithString:@"abc"] isEqual:[NSDecimalNumber notANumber]], "a bad string is NaN");
        @try {
            [a decimalNumberByDividingBy:[NSDecimalNumber zero]];
            CHECK(0, "divide by zero raises");
        } @catch (NSException *e) {
            CHECK([[e name] isEqual:NSDecimalNumberDivideByZeroException], "divide by zero raises");
        }
        NSDecimal seven = [[NSNumber numberWithInt:7] decimalValue];
        CHECK([NSDecimalString(&seven, nil) isEqual:@"7"], "NSNumber gives a decimal");
    }
    {
        NSMeasurement *km = [[[NSMeasurement alloc] initWithDoubleValue:5 unit:[NSUnitLength kilometers]] autorelease];
        NSMeasurement *meters = [km measurementByConvertingToUnit:[NSUnitLength meters]];
        NSMeasurement *boil = [[[NSMeasurement alloc] initWithDoubleValue:100 unit:[NSUnitTemperature celsius]] autorelease];
        NSMeasurement *sum = [km measurementByAddingMeasurement:[[[NSMeasurement alloc] initWithDoubleValue:500 unit:[NSUnitLength meters]] autorelease]];

        CHECK(fabs([meters doubleValue] - 5000) < 1e-9, "km to meters");
        CHECK(fabs([[boil measurementByConvertingToUnit:[NSUnitTemperature fahrenheit]] doubleValue] - 212) < 1e-3, "100 C is 212 F");
        CHECK(fabs([sum doubleValue] - 5500) < 1e-9 && [[sum unit] isEqual:[NSUnitLength meters]], "measurements of one dimension add");
        CHECK([km isEqual:meters], "5 km equals 5000 m");
        CHECK(![km canBeConvertedToUnit:[NSUnitMass grams]], "length does not convert to mass");
        CHECK([[[NSUnitDuration hours] symbol] isEqual:@"hr"] && [NSUnitDuration baseUnit] == [NSUnitDuration seconds], "unit symbol and base unit");
    }
    {
        NSError *badError = nil;

        CHECK([NSKeyedUnarchiver unarchiveObjectWithData:nil] == nil, "unarchiving nil data gives nil");
        CHECK([NSKeyedUnarchiver unarchiveObjectWithData:[@"not a plist" dataUsingEncoding:NSUTF8StringEncoding]] == nil, "unarchiving junk gives nil");
        CHECK([NSKeyedUnarchiver unarchivedObjectOfClasses:[NSSet setWithObject:[NSString class]] fromData:[NSData data] error:&badError] == nil && badError != nil, "unarchiving junk sets the error");
    }
    {
        PrimitiveString *prim = [[[PrimitiveString alloc] initWithText:@"Courier New"] autorelease];
        NSMutableString *joined = [NSMutableString stringWithString:@"font: "];
        CFStringRef formatted = CFStringCreateWithFormat(NULL, NULL, CFSTR("[%@]"), (CFStringRef)prim);

        [joined appendString:prim];
        CHECK([joined isEqual:@"font: Courier New"], "appending a string that only has primitives");
        CHECK(([[NSString stringWithFormat:@"<%@>", prim] isEqual:@"<Courier New>"]), "formatting a string that only has primitives");
        CHECK([(NSString *)formatted isEqual:@"[Courier New]"], "CF formatting of a string that only has primitives");
        CFRelease(formatted);
        CHECK([[NSString stringWithString:prim] isEqual:@"Courier New"] && [prim isEqualToString:@"Courier New"], "copying and comparing a string that only has primitives");
    }
    {
        id keys[2] = { @"a", @"b" }, values[2] = { @1, @2 }, items[2] = { @"x", @"y" };
        NSDictionary *d = [[[NSDictionary alloc] initWithObjects:values forKeys:keys count:2] autorelease];
        NSMutableDictionary *md = [[[NSMutableDictionary alloc] initWithObjects:values forKeys:keys count:2] autorelease];
        NSArray *a = [[[NSArray alloc] initWithObjects:items count:2] autorelease];

        CHECK([d count] == 2 && [[d objectForKey:@"b"] intValue] == 2, "dictionary initWithObjects:forKeys:count:");
        [md setObject:@3 forKey:@"c"];
        CHECK([md count] == 3, "mutable dictionary initWithObjects:forKeys:count:");
        CHECK([a count] == 2 && [[a objectAtIndex:1] isEqual:@"y"], "array initWithObjects:count:");
    }
    {
        NSArray *unsorted = @[ @"pear", @"apple", @"fig" ];
        NSArray *sorted = [unsorted sortedArrayUsingFunction:byLength context:NULL];

        CHECK([sorted isEqual:(@[ @"fig", @"pear", @"apple" ])], "sortedArrayUsingFunction:context:");
        CHECK([[unsorted sortedArrayUsingFunction:byLength context:NULL hint:nil] isEqual:sorted], "sortedArrayUsingFunction:context:hint:");
    }
    {
        NSString *dir = @"/tmp/fnd_enum";
        NSFileManager *fm = [NSFileManager defaultManager];
        NSMutableArray *names = [NSMutableArray array];

        [fm removeItemAtPath:dir error:NULL];
        [fm createDirectoryAtPath:[dir stringByAppendingPathComponent:@"sub"] withIntermediateDirectories:YES attributes:nil error:NULL];
        [@"a" writeToFile:[dir stringByAppendingPathComponent:@"one.txt"] atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        [@"b" writeToFile:[dir stringByAppendingPathComponent:@".hidden"] atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        [@"c" writeToFile:[dir stringByAppendingPathComponent:@"sub/two.txt"] atomically:YES encoding:NSUTF8StringEncoding error:NULL];
        for (NSURL *url in [fm enumeratorAtURL:[NSURL fileURLWithPath:dir] includingPropertiesForKeys:nil options:NSDirectoryEnumerationSkipsHiddenFiles errorHandler:nil])
            [names addObject:[url lastPathComponent]];
        CHECK([names count] == 3 && [names containsObject:@"one.txt"] && [names containsObject:@"two.txt"] && ![names containsObject:@".hidden"], "enumeratorAtURL: lists files as URLs and skips hidden ones");
        [names removeAllObjects];
        for (NSURL *url in [fm enumeratorAtURL:[NSURL fileURLWithPath:dir] includingPropertiesForKeys:nil options:NSDirectoryEnumerationSkipsSubdirectoryDescendants errorHandler:nil])
            [names addObject:[url lastPathComponent]];
        CHECK(![names containsObject:@"two.txt"] && [names containsObject:@"sub"], "enumeratorAtURL: can stay out of subdirectories");
        CHECK([fm enumeratorAtURL:[NSURL fileURLWithPath:@"/tmp/fnd_missing_dir"] includingPropertiesForKeys:nil options:0 errorHandler:nil] == nil, "enumeratorAtURL: of nothing is nil");
        [fm removeItemAtPath:dir error:NULL];
    }
    NSMapTable *mt = [NSMapTable strongToWeakObjectsMapTable];
    NSObject *wo = [[NSObject alloc] init];
    [mt setObject:wo forKey:@"a"];
    NSAutoreleasePool *inner = [[NSAutoreleasePool alloc] init];
    CHECK([mt objectForKey:@"a"] == wo && [mt count] == 1, "weak value present while alive");
    [inner drain];
    [wo release];
    CHECK([mt objectForKey:@"a"] == nil && [mt count] == 0, "weak value zeroed after release");
    NSHashTable *ht = [NSHashTable weakObjectsHashTable];
    NSObject *ho = [[NSObject alloc] init];
    [ht addObject:ho];
    inner = [[NSAutoreleasePool alloc] init];
    CHECK([ht containsObject:ho] && [[ht allObjects] count] == 1, "hash table holds a live object");
    [inner drain];
    [ho release];
    CHECK([ht count] == 0, "hash table drops a dead object");
    NSMapTable *sm = [NSMapTable weakToStrongObjectsMapTable];
    [sm setObject:@"v" forKey:@"k1"];
    CHECK([[sm objectForKey:@"k1"] isEqual:@"v"] && [sm objectForKey:@"k2"] == nil, "map lookup by key");
    NSFileManager *fm = [NSFileManager defaultManager];
    NSURL *dir = [NSURL fileURLWithPath:@"/tmp/fnd_fm" isDirectory:YES];
    [fm removeItemAtURL:dir error:NULL];
    CHECK([fm createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:NULL], "create dir by URL");
    [fm createFileAtPath:@"/tmp/fnd_fm/a.txt" contents:[@"hi" dataUsingEncoding:NSUTF8StringEncoding] attributes:nil];
    NSURL *copy = [dir URLByAppendingPathComponent:@"b.txt"];
    CHECK([fm copyItemAtURL:[dir URLByAppendingPathComponent:@"a.txt"] toURL:copy error:NULL], "copy by URL");
    CHECK([[fm contentsOfDirectoryAtURL:dir includingPropertiesForKeys:nil options:0 error:NULL] count] == 2, "list by URL");
    NSURLRelationship rel = NSURLRelationshipOther;
    [fm getRelationship:&rel ofDirectoryAtURL:dir toItemAtURL:copy error:NULL];
    CHECK(rel == NSURLRelationshipContains, "directory contains the copy");
    CHECK([fm removeItemAtURL:dir error:NULL] && ![fm fileExistsAtPath:@"/tmp/fnd_fm"], "remove by URL");
    NSUserDefaults *ud = [[NSUserDefaults alloc] initWithSuiteName:@"fnd.test"];
    [ud setObject:@[ @"x", @"y" ] forKey:@"sa"];
    [ud setObject:@[ @"x", @1 ] forKey:@"mixed"];
    CHECK([[ud stringArrayForKey:@"sa"] count] == 2 && [ud stringArrayForKey:@"mixed"] == nil, "stringArrayForKey");
    [ud setURL:[NSURL fileURLWithPath:@"/tmp/u"] forKey:@"u"];
    CHECK([[[ud URLForKey:@"u"] path] isEqual:@"/tmp/u"], "URLForKey round trip");
    // a CFError made by CF answers the NSError accessors
    CFErrorRef ce = CFErrorCreate(kCFAllocatorDefault, CFSTR("fnd.domain"), 42, (CFDictionaryRef) @{ NSLocalizedDescriptionKey : @"made by CF" });
    NSError *ne = (NSError *)ce;
    CHECK([[ne domain] isEqual:@"fnd.domain"] && [ne code] == 42, "CFError domain and code through NSError");
    CHECK([[[ne userInfo] objectForKey:NSLocalizedDescriptionKey] isEqual:@"made by CF"], "CFError userInfo through NSError");
    CHECK([[ne localizedDescription] isEqual:@"made by CF"], "CFError localizedDescription through NSError");
    CHECK([ne isKindOfClass:[NSError class]], "CFError is an NSError");
    CFRelease(ce);
    {
        // the ranged and sorted lookups of NSArray, and NSRangeException for a range past the end
        NSString *x = [NSString stringWithFormat:@"%s", "b"];
        NSArray *arr = @[ @"a", @"b", @"c", @"b", x ];
        CHECK([arr indexOfObject:@"b" inRange:NSMakeRange(2, 3)] == 3, "indexOfObject:inRange: finds the later equal");
        CHECK([arr indexOfObject:@"a" inRange:NSMakeRange(1, 4)] == NSNotFound, "indexOfObject:inRange: stays in its range");
        CHECK([arr indexOfObjectIdenticalTo:x inRange:NSMakeRange(0, 5)] == 4, "indexOfObjectIdenticalTo:inRange: by pointer");
        BOOL raised = NO;
        @try { [arr indexOfObject:@"a" inRange:NSMakeRange(3, 3)]; }
        @catch (NSException *e) { raised = [[e name] isEqual:NSRangeException]; }
        CHECK(raised, "a range past the end raises NSRangeException");
        NSArray *sorted = @[ @1, @3, @3, @3, @7 ];
        NSComparator cmp = ^NSComparisonResult(id l, id r) { return [l compare:r]; };
        NSRange all = NSMakeRange(0, 5);
        CHECK([sorted indexOfObject:@3 inSortedRange:all options:NSBinarySearchingFirstEqual usingComparator:cmp] == 1, "sorted search, first equal");
        CHECK([sorted indexOfObject:@3 inSortedRange:all options:NSBinarySearchingLastEqual usingComparator:cmp] == 3, "sorted search, last equal");
        CHECK([sorted indexOfObject:@5 inSortedRange:all options:NSBinarySearchingInsertionIndex usingComparator:cmp] == 4, "sorted search, insertion index");
        CHECK([sorted indexOfObject:@5 inSortedRange:all options:0 usingComparator:cmp] == NSNotFound, "sorted search, absent");
        __block NSUInteger sum = 0;
        [sorted enumerateObjectsAtIndexes:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(1, 2)] options:0
                               usingBlock:^(id o, NSUInteger i, BOOL *stop) { sum += [o unsignedIntegerValue] + i; }];
        CHECK(sum == 3 + 1 + 3 + 2, "enumerateObjectsAtIndexes:options:usingBlock:");
        NSMutableArray *m = [NSMutableArray arrayWithArray:arr];
        [m removeObject:@"b" inRange:NSMakeRange(2, 3)];
        CHECK([m count] == 3 && [[m objectAtIndex:1] isEqual:@"b"], "removeObject:inRange: keeps the one outside");
        [m replaceObjectsInRange:NSMakeRange(0, 1) withObjectsFromArray:@[ @"p", @"q", @"r" ] range:NSMakeRange(1, 2)];
        CHECK([[m componentsJoinedByString:@","] isEqual:@"q,r,b,c"], "replaceObjectsInRange:withObjectsFromArray:range: %@", [m componentsJoinedByString:@","]);
    }
    {
        NSArray *fw = [NSBundle allFrameworks];
        BOOL foundation = NO;
        for (NSBundle *b in fw)
            if ([[b bundlePath] hasSuffix:@"Foundation.framework"])
                foundation = YES;
        CHECK(foundation, "allFrameworks lists Foundation: %@", fw);
        CHECK([[NSBundle allBundles] count] >= 1, "allBundles has the main bundle");
    }
    DONE("Foundation extras");
}
