/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// lists, measurements and amounts of time, all worded by ICU's locale data

#import <Foundation/NSArray.h>
#import <Foundation/NSBundle.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSDateComponentsFormatter.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSError.h>
#import <Foundation/NSException.h>
#import <Foundation/NSListFormatter.h>
#import <Foundation/NSLocale.h>
#import <Foundation/NSMeasurementFormatter.h>
#import <Foundation/NSNumberFormatter.h>
#import <Foundation/NSString.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <stdlib.h>
#include <unicode/ulistformatter.h>
#include <unicode/unumberformatter.h>

static NSString *joined(NSArray *strings, NSLocale *locale, UListFormatterType type, UListFormatterWidth width) {
    NSUInteger count = [strings count];
    UErrorCode status = U_ZERO_ERROR;
    UListFormatter *formatter;
    NSString *result = nil;

    if (count == 0)
        return @"";
    formatter = ulistfmt_openForType([[locale localeIdentifier] UTF8String], type, width, &status);
    if (U_SUCCESS(status)) {
        const UChar **text = calloc(count, sizeof(*text));
        int32_t *lengths = calloc(count, sizeof(*lengths)), total = 64, length;
        UChar *buffer;

        for (NSUInteger i = 0; i < count; i++) {
            NSString *string = [strings objectAtIndex:i];

            lengths[i] = (int32_t)[string length];
            text[i] = calloc(lengths[i] + 1, sizeof(UChar));
            [string getCharacters:(unichar *)text[i] range:NSMakeRange(0, lengths[i])];
            total += lengths[i] + 32;
        }
        buffer = calloc(total, sizeof(*buffer));
        length = ulistfmt_format(formatter, text, lengths, (int32_t)count, buffer, total, &status);
        if (U_SUCCESS(status) && length <= total)
            result = [NSString stringWithCharacters:buffer length:length];
        for (NSUInteger i = 0; i < count; i++)
            free((void *)text[i]);
        free(text);
        free(lengths);
        free(buffer);
        ulistfmt_close(formatter);
    }
    return result != nil ? result : [strings componentsJoinedByString:@", "];
}

// VALUE formatted by one of ICU's number skeletons, nil when ICU does not take the skeleton
static NSString *formatted(NSString *skeleton, double value, NSLocale *locale) {
    UErrorCode status = U_ZERO_ERROR;
    int32_t length = (int32_t)[skeleton length];
    UChar *text = calloc(length + 1, sizeof(UChar)), out[256];
    UNumberFormatter *formatter;
    UFormattedNumber *number;
    NSString *result = nil;

    [skeleton getCharacters:(unichar *)text range:NSMakeRange(0, length)];
    formatter = unumf_openForSkeletonAndLocale(text, length, [[locale localeIdentifier] UTF8String], &status);
    number = unumf_openResult(&status);
    unumf_formatDouble(formatter, value, number, &status);
    length = unumf_resultToString(number, out, 256, &status);
    if (U_SUCCESS(status))
        result = [NSString stringWithCharacters:out length:length];
    unumf_closeResult(number);
    unumf_close(formatter);
    free(text);
    return result;
}

@implementation NSListFormatter

+ (NSString *)localizedStringByJoiningStrings:(NSArray *)strings {
    return joined(strings, [NSLocale currentLocale], ULISTFMT_TYPE_AND, ULISTFMT_WIDTH_WIDE);
}

- (void)dealloc {
    [_locale release];
    [_itemFormatter release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    NSListFormatter *copy = [[[self class] allocWithZone:zone] init];

    copy->_locale = [_locale copy];
    copy->_itemFormatter = [_itemFormatter copy];
    return copy;
}

- (NSLocale *)locale {
    return _locale != nil ? _locale : [NSLocale currentLocale];
}

- (void)setLocale:(NSLocale *)locale {
    [_locale autorelease];
    _locale = [locale copy];
}

- (NSFormatter *)itemFormatter {
    return _itemFormatter;
}

- (void)setItemFormatter:(NSFormatter *)formatter {
    [_itemFormatter autorelease];
    _itemFormatter = [formatter copy];
}

- (NSString *)stringFromItems:(NSArray *)items {
    NSMutableArray *strings = [NSMutableArray array];

    for (id item in items) {
        NSString *string = [_itemFormatter stringForObjectValue:item];

        if (string == nil) {
            if ([item isKindOfClass:[NSString class]])
                string = item;
            else if ([item respondsToSelector:@selector(descriptionWithLocale:)])
                string = [item descriptionWithLocale:[self locale]];
            else if ([item respondsToSelector:@selector(localizedDescription)])
                string = [item localizedDescription];
            else
                string = [item description];
        }
        if (string == nil)
            return nil;
        [strings addObject:string];
    }
    return joined(strings, [self locale], ULISTFMT_TYPE_AND, ULISTFMT_WIDTH_WIDE);
}

- (NSString *)stringForObjectValue:(id)object {
    return [object isKindOfClass:[NSArray class]] ? [self stringFromItems:object] : nil;
}

@end

// CLDR's name for a unit, by the symbol our classes give it
static NSString *unitName(NSUnit *unit) {
    static NSDictionary *names;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        names = [@{
            @"NSUnitLength" : @{
                @"Mm" : @"megameter", @"km" : @"kilometer", @"hm" : @"hectometer", @"dam" : @"decameter", @"m" : @"meter",
                @"dm" : @"decimeter", @"cm" : @"centimeter", @"mm" : @"millimeter", @"\u00b5m" : @"micrometer", @"nm" : @"nanometer",
                @"pm" : @"picometer", @"in" : @"inch", @"ft" : @"foot", @"yd" : @"yard", @"mi" : @"mile",
                @"smi" : @"mile-scandinavian", @"ly" : @"light-year", @"NM" : @"nautical-mile", @"fathom" : @"fathom",
                @"furlong" : @"furlong", @"ua" : @"astronomical-unit", @"pc" : @"parsec",
            },
            @"NSUnitMass" : @{
                @"kg" : @"kilogram", @"g" : @"gram", @"dg" : @"decigram", @"cg" : @"centigram", @"mg" : @"milligram",
                @"\u00b5g" : @"microgram", @"ng" : @"nanogram", @"pg" : @"picogram", @"oz" : @"ounce", @"lb" : @"pound",
                @"st" : @"stone", @"t" : @"tonne", @"ton" : @"ton", @"ct" : @"carat", @"oz t" : @"ounce-troy", @"slug" : @"slug",
            },
            @"NSUnitDuration" : @{
                @"sec" : @"second", @"ms" : @"millisecond", @"\u00b5s" : @"microsecond", @"ns" : @"nanosecond",
                @"ps" : @"picosecond", @"min" : @"minute", @"hr" : @"hour",
            },
            @"NSUnitSpeed" : @{ @"m/s" : @"meter-per-second", @"km/h" : @"kilometer-per-hour", @"mph" : @"mile-per-hour", @"kn" : @"knot" },
            @"NSUnitAngle" : @{
                @"\u00b0" : @"degree", @"\u2032" : @"arc-minute", @"\u2033" : @"arc-second", @"rad" : @"radian", @"rev" : @"revolution",
            },
            @"NSUnitArea" : @{
                @"Mm\u00b2" : @"square-megameter", @"km\u00b2" : @"square-kilometer", @"m\u00b2" : @"square-meter",
                @"cm\u00b2" : @"square-centimeter", @"mm\u00b2" : @"square-millimeter", @"in\u00b2" : @"square-inch",
                @"ft\u00b2" : @"square-foot", @"yd\u00b2" : @"square-yard", @"mi\u00b2" : @"square-mile", @"ac" : @"acre", @"ha" : @"hectare",
            },
            @"NSUnitVolume" : @{
                @"ML" : @"megaliter", @"kL" : @"kiloliter", @"L" : @"liter", @"dL" : @"deciliter", @"cL" : @"centiliter",
                @"mL" : @"milliliter", @"km\u00b3" : @"cubic-kilometer", @"m\u00b3" : @"cubic-meter", @"cm\u00b3" : @"cubic-centimeter",
                @"mm\u00b3" : @"cubic-millimeter", @"in\u00b3" : @"cubic-inch", @"ft\u00b3" : @"cubic-foot", @"yd\u00b3" : @"cubic-yard",
                @"tsp" : @"teaspoon", @"tbsp" : @"tablespoon", @"fl oz" : @"fluid-ounce", @"cup" : @"cup", @"pt" : @"pint",
                @"qt" : @"quart", @"gal" : @"gallon",
            },
            @"NSUnitEnergy" : @{
                @"kJ" : @"kilojoule", @"J" : @"joule", @"kCal" : @"kilocalorie", @"cal" : @"calorie", @"kWh" : @"kilowatt-hour",
            },
            @"NSUnitTemperature" : @{ @"K" : @"kelvin", @"\u00b0C" : @"celsius", @"\u00b0F" : @"fahrenheit" },
        } retain];
    });
    return [[names objectForKey:NSStringFromClass([unit class])] objectForKey:[unit symbol]];
}

@implementation NSMeasurementFormatter

- (instancetype)init {
    if ((self = [super init]) != nil)
        _unitStyle = NSFormattingUnitStyleMedium;
    return self;
}

- (void)dealloc {
    [_locale release];
    [_numberFormatter release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    NSMeasurementFormatter *copy = [[[self class] allocWithZone:zone] init];

    copy->_unitOptions = _unitOptions;
    copy->_unitStyle = _unitStyle;
    copy->_locale = [_locale copy];
    copy->_numberFormatter = [_numberFormatter copy];
    return copy;
}

- (NSMeasurementFormatterUnitOptions)unitOptions {
    return _unitOptions;
}

- (void)setUnitOptions:(NSMeasurementFormatterUnitOptions)options {
    _unitOptions = options;
}

- (NSFormattingUnitStyle)unitStyle {
    return _unitStyle;
}

- (void)setUnitStyle:(NSFormattingUnitStyle)style {
    _unitStyle = style;
}

- (NSLocale *)locale {
    return _locale != nil ? _locale : [NSLocale currentLocale];
}

- (void)setLocale:(NSLocale *)locale {
    [_locale autorelease];
    _locale = [locale copy];
}

- (NSNumberFormatter *)numberFormatter {
    if (_numberFormatter == nil) {
        _numberFormatter = [[NSNumberFormatter alloc] init];
        [_numberFormatter setNumberStyle:NSNumberFormatterDecimalStyle];
        [_numberFormatter setLocale:[self locale]];
    }
    return _numberFormatter;
}

- (void)setNumberFormatter:(NSNumberFormatter *)formatter {
    [_numberFormatter autorelease];
    _numberFormatter = [formatter copy];
}

- (NSString *)_width {
    return _unitStyle == NSFormattingUnitStyleLong ? @"unit-width-full-name" : _unitStyle == NSFormattingUnitStyleShort ? @"unit-width-narrow" : @"unit-width-short";
}

// the digits the number formatter asks for, in ICU's skeleton words
- (NSString *)_precision {
    NSNumberFormatter *formatter = [self numberFormatter];
    NSUInteger least = [formatter minimumFractionDigits], most = MAX([formatter maximumFractionDigits], least);
    NSMutableString *text = [NSMutableString string];

    if (most == 0)
        [text appendString:@"precision-integer"];
    else
        [text appendString:@"."];
    for (NSUInteger i = 0; i < most && i < 100; i++)
        [text appendString:i < least ? @"0" : @"#"];
    return [formatter usesGroupingSeparator] ? text : [text stringByAppendingString:@" group-off"];
}

- (NSString *)stringFromMeasurement:(NSMeasurement *)measurement {
    NSUnit *unit = [measurement unit];
    NSString *name = unitName(unit), *text = nil;

    if (name != nil) {
        // a kelvin has no degree sign to be left with
        BOOL bare = (_unitOptions & NSMeasurementFormatterUnitOptionsTemperatureWithoutUnit) && [unit isKindOfClass:[NSUnitTemperature class]] && ![name isEqual:@"kelvin"];
        BOOL provided = (_unitOptions & NSMeasurementFormatterUnitOptionsProvidedUnit) != 0;
        NSMutableString *skeleton = [NSMutableString stringWithFormat:@"unit/%@ %@ %@", name, bare ? @"unit-width-narrow" : [self _width], [self _precision]];

        // only the metric ladder is a change of scale, other units become the ones the locale prefers
        if (!provided && !([unit isKindOfClass:[NSUnitAngle class]] || [unit isKindOfClass:[NSUnitDuration class]]))
            [skeleton appendString:[unit isKindOfClass:[NSUnitTemperature class]] ? @" usage/weather" : @" usage/default"];
        text = formatted(skeleton, [measurement doubleValue], [self locale]);
        // the narrow form of a temperature that is not the locale's own still names its scale
        if (bare && ([text hasSuffix:@"C"] || [text hasSuffix:@"F"]))
            text = [text substringToIndex:[text length] - 1];
    }
    if (text == nil)
        text = [NSString stringWithFormat:@"%@ %@", [[self numberFormatter] stringFromNumber:[NSNumber numberWithDouble:[measurement doubleValue]]], [unit symbol]];
    return text;
}

- (NSString *)stringFromUnit:(NSUnit *)unit {
    NSString *name = unitName(unit);
    NSString *text = name != nil ? formatted([NSString stringWithFormat:@"unit/%@ %@ precision-integer", name, [self _width]], 2, [self locale]) : nil;
    NSString *digit = formatted(@"precision-integer", 2, [self locale]);

    if (text == nil || digit == nil)
        return [unit symbol];
    text = [text stringByReplacingOccurrencesOfString:digit withString:@""];
    return [text stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
}

- (NSString *)stringForObjectValue:(id)object {
    if ([object isKindOfClass:[NSMeasurement class]])
        return [self stringFromMeasurement:object];
    return [object isKindOfClass:[NSUnit class]] ? [self stringFromUnit:object] : nil;
}

@end

#define kUnits 7
static const struct {
    NSCalendarUnit unit;
    __unsafe_unretained NSString *name;
    double seconds; // a rough length, to choose a unit and to round by
} units[kUnits] = {
    { NSCalendarUnitYear, @"year", 31557600 },   { NSCalendarUnitMonth, @"month", 2629800 }, { NSCalendarUnitWeekOfMonth, @"week", 604800 },
    { NSCalendarUnitDay, @"day", 86400 },        { NSCalendarUnitHour, @"hour", 3600 },      { NSCalendarUnitMinute, @"minute", 60 },
    { NSCalendarUnitSecond, @"second", 1 },
};
#define kAllUnits                                                                                                                 \
    (NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitWeekOfMonth | NSCalendarUnitDay | NSCalendarUnitHour | NSCalendarUnitMinute | \
     NSCalendarUnitSecond)

@implementation NSDateComponentsFormatter

+ (NSString *)localizedStringFromDateComponents:(NSDateComponents *)components unitsStyle:(NSDateComponentsFormatterUnitsStyle)unitsStyle {
    NSDateComponentsFormatter *formatter = [[[self alloc] init] autorelease];

    [formatter setUnitsStyle:unitsStyle];
    return [formatter stringFromDateComponents:components];
}

- (instancetype)init {
    if ((self = [super init]) != nil) {
        _zeroFormattingBehavior = NSDateComponentsFormatterZeroFormattingBehaviorDefault;
        _calendar = [[NSCalendar currentCalendar] copy];
    }
    return self;
}

- (void)dealloc {
    [_calendar release];
    [_referenceDate release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    NSDateComponentsFormatter *copy = [[[self class] allocWithZone:zone] init];

    [copy setCalendar:_calendar];
    [copy setReferenceDate:_referenceDate];
    copy->_unitsStyle = _unitsStyle;
    copy->_allowedUnits = _allowedUnits;
    copy->_zeroFormattingBehavior = _zeroFormattingBehavior;
    copy->_maximumUnitCount = _maximumUnitCount;
    copy->_formattingContext = _formattingContext;
    copy->_allowsFractionalUnits = _allowsFractionalUnits;
    copy->_collapsesLargestUnit = _collapsesLargestUnit;
    copy->_includesApproximationPhrase = _includesApproximationPhrase;
    copy->_includesTimeRemainingPhrase = _includesTimeRemainingPhrase;
    return copy;
}

@synthesize unitsStyle = _unitsStyle, zeroFormattingBehavior = _zeroFormattingBehavior, maximumUnitCount = _maximumUnitCount;
@synthesize allowsFractionalUnits = _allowsFractionalUnits, collapsesLargestUnit = _collapsesLargestUnit, formattingContext = _formattingContext;
@synthesize includesApproximationPhrase = _includesApproximationPhrase, includesTimeRemainingPhrase = _includesTimeRemainingPhrase;
@synthesize calendar = _calendar, referenceDate = _referenceDate;

- (NSCalendarUnit)allowedUnits {
    return _allowedUnits;
}

- (void)setAllowedUnits:(NSCalendarUnit)allowed {
    if (allowed & ~(NSCalendarUnit)kAllUnits)
        [NSException raise:NSInvalidArgumentException
                    format:@"only years, months, weeks of a month, days, hours, minutes and seconds are allowed (0x%lx)", (unsigned long)allowed];
    _allowedUnits = allowed;
}

- (NSLocale *)_locale {
    NSLocale *locale = [_calendar locale];

    return locale != nil && [[locale localeIdentifier] length] > 0 ? locale : [NSLocale currentLocale];
}

// the amount of time from START to END in each of the units of MASK, a fraction only on the last one
- (void)_values:(double *)values from:(NSDate *)start to:(NSDate *)end units:(NSCalendarUnit)mask {
    NSCalendar *calendar = _calendar != nil ? _calendar : [NSCalendar currentCalendar];
    NSDateComponents *parts = [calendar components:mask fromDate:start toDate:end options:0];
    int last = -1;

    for (int i = 0; i < kUnits; i++) {
        NSInteger value = mask & units[i].unit ? [parts valueForComponent:units[i].unit] : 0;

        values[i] = value == NSDateComponentUndefined ? 0 : value;
        if (mask & units[i].unit)
            last = i;
    }
    if (_allowsFractionalUnits && last >= 0) {
        NSDate *reached = [calendar dateByAddingComponents:parts toDate:start options:0];

        values[last] += [end timeIntervalSinceDate:reached] / units[last].seconds;
    }
}

- (NSString *)_piece:(int)unit value:(double)value {
    NSLocale *locale = [self _locale];
    NSString *width = _unitsStyle == NSDateComponentsFormatterUnitsStyleFull || _unitsStyle == NSDateComponentsFormatterUnitsStyleSpellOut ? @"unit-width-full-name"
                      : _unitsStyle == NSDateComponentsFormatterUnitsStyleShort || _unitsStyle == NSDateComponentsFormatterUnitsStyleBrief ? @"unit-width-short" : @"unit-width-narrow";
    NSString *precision = _allowsFractionalUnits ? @".#" : @"precision-integer";
    NSString *text = formatted([NSString stringWithFormat:@"unit/%@ %@ %@", units[unit].name, width, precision], value, locale);

    if (_unitsStyle == NSDateComponentsFormatterUnitsStyleSpellOut) {
        NSString *digits = formatted(precision, value, locale);
        NSNumberFormatter *speller = [[[NSNumberFormatter alloc] init] autorelease];
        NSString *words;

        [speller setNumberStyle:NSNumberFormatterSpellOutStyle];
        [speller setLocale:locale];
        words = [speller stringFromNumber:[NSNumber numberWithDouble:value]];
        if (words != nil && digits != nil)
            text = [text stringByReplacingOccurrencesOfString:digits withString:words];
    } else if (_unitsStyle == NSDateComponentsFormatterUnitsStyleBrief) {
        text = [text stringByReplacingOccurrencesOfString:@" " withString:@""];
        text = [text stringByReplacingOccurrencesOfString:@"\u00a0" withString:@""];
    } else if ([width isEqual:@"unit-width-narrow"] && units[unit].unit == NSCalendarUnitMonth && [[locale localeIdentifier] hasPrefix:@"en"] && [text hasSuffix:@"m"]) {
        // CLDR writes months and minutes alike in English, the documented form does not
        text = [text stringByAppendingString:@"o"];
    }
    return text;
}

- (NSString *)_stringFromValues:(double *)values units:(NSCalendarUnit)mask {
    NSDateComponentsFormatterZeroFormattingBehavior zero = _zeroFormattingBehavior;
    BOOL positional = _unitsStyle == NSDateComponentsFormatterUnitsStylePositional, keep[kUnits], negative = NO;
    int first = -1, last = -1, lowest = -1;
    NSMutableArray *pieces = [NSMutableArray array];
    NSMutableString *clock = [NSMutableString string];
    NSLocale *locale = [self _locale];
    NSString *text;

    if (zero & NSDateComponentsFormatterZeroFormattingBehaviorDefault)
        zero |= positional ? NSDateComponentsFormatterZeroFormattingBehaviorDropLeading : NSDateComponentsFormatterZeroFormattingBehaviorDropAll;
    // half an hour is no whole number of hours, so what will show as zero is what counts as zero
    for (int i = 0; i < kUnits; i++) {
        double shown = _allowsFractionalUnits ? round(values[i] * 10) / 10 : trunc(values[i]);

        keep[i] = (mask & units[i].unit) != 0;
        if (!keep[i])
            continue;
        lowest = i;
        if (shown < 0)
            negative = YES;
        if (shown != 0) {
            first = first < 0 ? i : first;
            last = i;
        }
    }
    if (lowest < 0)
        return nil;
    // nothing but zeroes is still an amount, so the smallest unit stays
    if (first < 0)
        first = last = zero & NSDateComponentsFormatterZeroFormattingBehaviorDropLeading ? lowest : 0;
    for (int i = 0; i < kUnits; i++) {
        double shown = _allowsFractionalUnits ? round(values[i] * 10) / 10 : trunc(values[i]);

        if (!keep[i] || shown != 0 || (i == lowest && first == lowest))
            continue;
        if ((i < first && zero & NSDateComponentsFormatterZeroFormattingBehaviorDropLeading) || (i > last && zero & NSDateComponentsFormatterZeroFormattingBehaviorDropTrailing) ||
            (i > first && i < last && zero & NSDateComponentsFormatterZeroFormattingBehaviorDropMiddle))
            keep[i] = NO;
    }
    for (int i = 0; i < kUnits; i++) {
        double value = fabs(values[i]);

        if (!keep[i])
            continue;
        // the colons are for hours, minutes and seconds, larger units go in front with their letter
        if (positional && units[i].unit != NSCalendarUnitHour && units[i].unit != NSCalendarUnitMinute && units[i].unit != NSCalendarUnitSecond) {
            [pieces addObject:[self _piece:i value:value]];
        } else if (positional) {
            BOOL pad = [clock length] > 0 || (zero & NSDateComponentsFormatterZeroFormattingBehaviorPad && [pieces count] == 0);

            if ([clock length] > 0)
                [clock appendString:@":"];
            [clock appendString:formatted([NSString stringWithFormat:@"%@%@", _allowsFractionalUnits ? @".#" : @"precision-integer", pad ? @" integer-width/+00" : @""], value, locale)];
        } else {
            [pieces addObject:[self _piece:i value:value]];
        }
    }
    if ([clock length] > 0)
        [pieces addObject:clock];
    if (positional || _unitsStyle == NSDateComponentsFormatterUnitsStyleAbbreviated || _unitsStyle == NSDateComponentsFormatterUnitsStyleBrief)
        text = joined(pieces, locale, ULISTFMT_TYPE_UNITS, ULISTFMT_WIDTH_NARROW);
    else
        text = joined(pieces, locale, ULISTFMT_TYPE_UNITS, _unitsStyle == NSDateComponentsFormatterUnitsStyleShort ? ULISTFMT_WIDTH_SHORT : ULISTFMT_WIDTH_WIDE);
    if (negative)
        text = [@"-" stringByAppendingString:text];
    if (_includesApproximationPhrase || _includesTimeRemainingPhrase) {
        NSString *format = !_includesTimeRemainingPhrase ? @"About %@" : !_includesApproximationPhrase ? @"%@ remaining" : @"About %@ remaining";

        format = [[NSBundle bundleForClass:[NSDateComponentsFormatter class]] localizedStringForKey:format value:format table:nil];
        text = [format stringByReplacingOccurrencesOfString:@"%@" withString:text];
    }
    return text;
}

- (NSString *)stringFromDate:(NSDate *)start toDate:(NSDate *)end {
    // weeks show only when asked for, days say the same
    NSCalendarUnit mask = _allowedUnits != 0 ? _allowedUnits : kAllUnits & ~(NSCalendarUnit)NSCalendarUnitWeekOfMonth;
    double values[kUnits];

    if (start == nil || end == nil)
        return nil;
    [self _values:values from:start to:end units:mask];
    if (_maximumUnitCount > 0) {
        for (int pass = 0; pass < 2; pass++) {
            NSCalendarUnit kept = 0;
            NSInteger count = 0;
            int least = -1;

            // from the first unit that has a value, or the smallest one when none has
            for (int i = 0; i < kUnits; i++) {
                if (!(mask & units[i].unit))
                    continue;
                if (count == 0 && values[i] == 0) {
                    BOOL more = NO;

                    for (int j = i + 1; j < kUnits; j++)
                        more |= (mask & units[j].unit) != 0;
                    if (more)
                        continue;
                }
                if (count++ < _maximumUnitCount) {
                    kept |= units[i].unit;
                    least = i;
                }
            }
            if (count <= _maximumUnitCount)
                break;
            // rounding may carry into a larger unit, so the choice is made a second time
            if (pass == 0 && !_allowsFractionalUnits) {
                double half = units[least].seconds / 2 * ([end compare:start] == NSOrderedAscending ? -1 : 1);

                end = [end dateByAddingTimeInterval:half];
                [self _values:values from:start to:end units:mask];
                continue;
            }
            mask = kept;
            [self _values:values from:start to:end units:mask];
            break;
        }
    }
    if (_collapsesLargestUnit) {
        for (int i = 0; i < kUnits - 1; i++) {
            NSCalendarUnit rest = mask & ~(NSCalendarUnit)units[i].unit;

            if (!(mask & units[i].unit) || values[i] == 0)
                continue;
            // one of the largest unit reads better as a larger count of the next
            if (fabs(values[i]) == 1 && [self _hasUnitBelow:i in:rest]) {
                mask = rest;
                [self _values:values from:start to:end units:mask];
            }
            break;
        }
    }
    return [self _stringFromValues:values units:mask];
}

- (BOOL)_hasUnitBelow:(int)unit in:(NSCalendarUnit)mask {
    for (int i = unit + 1; i < kUnits; i++) {
        if (mask & units[i].unit)
            return YES;
    }
    return NO;
}

- (NSDate *)_startDate {
    return _referenceDate != nil ? _referenceDate : [NSDate dateWithTimeIntervalSinceReferenceDate:0];
}

- (NSString *)stringFromTimeInterval:(NSTimeInterval)interval {
    NSDate *start = [self _startDate];

    return [self stringFromDate:start toDate:[start dateByAddingTimeInterval:interval]];
}

- (NSString *)stringFromDateComponents:(NSDateComponents *)components {
    NSCalendar *calendar = [components calendar] != nil ? [components calendar] : _calendar != nil ? _calendar : [NSCalendar currentCalendar];
    NSDate *start = [self _startDate];
    NSCalendarUnit given = 0;
    double values[kUnits];

    for (int i = 0; i < kUnits; i++) {
        NSInteger value = [components valueForComponent:units[i].unit];

        values[i] = value == NSDateComponentUndefined ? 0 : value;
        if (value != NSDateComponentUndefined)
            given |= units[i].unit;
    }
    if (given == 0)
        return nil;
    // with no units asked for, the components are said as they stand
    if (_allowedUnits == 0 && _maximumUnitCount == 0 && !_collapsesLargestUnit)
        return [self _stringFromValues:values units:given];
    return [self stringFromDate:start toDate:[calendar dateByAddingComponents:components toDate:start options:0]];
}

- (NSString *)stringForObjectValue:(id)object {
    if ([object isKindOfClass:[NSDateComponents class]])
        return [self stringFromDateComponents:object];
    return [object isKindOfClass:[NSNumber class]] ? [self stringFromTimeInterval:[object doubleValue]] : nil;
}

- (BOOL)getObjectValue:(out id *)object forString:(NSString *)string errorDescription:(out NSString **)error {
    return NO;
}

@end
