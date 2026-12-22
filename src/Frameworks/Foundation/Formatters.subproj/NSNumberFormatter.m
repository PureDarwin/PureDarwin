/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSNumberFormatter.h>
#import <Foundation/FoundationErrors.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDecimalNumber.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSError.h>
#import <Foundation/NSLocale.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSString.h>
#include <CoreFoundation/CFNumberFormatter.h>
#include <math.h>

/* CFNumberFormatter does the work. What was set is kept in _attributes under CF's keys, and the formatter is made
 * from it when it is next needed. What was not set is asked of that formatter, so it follows the style and locale. */

static NSNumberFormatterBehavior defaultBehavior = NSNumberFormatterBehaviorDefault;

@implementation NSNumberFormatter

+ (NSNumberFormatterBehavior)defaultFormatterBehavior {
    return defaultBehavior;
}

+ (void)setDefaultFormatterBehavior:(NSNumberFormatterBehavior)behavior {
    defaultBehavior = behavior;
}

+ (NSString *)localizedStringFromNumber:(NSNumber *)number numberStyle:(NSNumberFormatterStyle)style {
    NSNumberFormatter *formatter = [[[self alloc] init] autorelease];

    [formatter setNumberStyle:style];
    return [formatter stringFromNumber:number];
}

- (instancetype)init {
    self = [super init];
    if (self == nil)
        return nil;
    _attributes = [[NSMutableDictionary alloc] init];
    _nilSymbol = @"";
    _allowsFloats = YES;
    _behavior = defaultBehavior;
    return self;
}

- (void)_changed {
    if (_formatter != NULL)
        CFRelease((CFNumberFormatterRef)_formatter);
    _formatter = NULL;
}

- (void)dealloc {
    [self _changed];
    [_attributes release];
    [_locale release];
    [_positiveFormat release];
    [_negativeFormat release];
    [_nilSymbol release];
    [_minimum release];
    [_maximum release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    NSNumberFormatter *copy = [[[self class] allocWithZone:zone] init];

    [copy->_attributes setDictionary:_attributes];
    copy->_numberStyle = _numberStyle;
    copy->_locale = [_locale copy];
    copy->_positiveFormat = [_positiveFormat copy];
    copy->_negativeFormat = [_negativeFormat copy];
    copy->_nilSymbol = [_nilSymbol copy];
    copy->_minimum = [_minimum copy];
    copy->_maximum = [_maximum copy];
    copy->_behavior = _behavior;
    copy->_generatesDecimalNumbers = _generatesDecimalNumbers;
    copy->_allowsFloats = _allowsFloats;
    copy->_lenient = _lenient;
    return copy;
}

- (CFNumberFormatterRef)_cfFormatter {
    @synchronized (self) {
        if (_formatter == NULL) {
            CFNumberFormatterRef made = CFNumberFormatterCreate(NULL, (CFLocaleRef)[self locale],
                                                                (CFNumberFormatterStyle)_numberStyle);

            if (made == NULL)
                return NULL;
            if (_positiveFormat != nil) {
                NSString *pattern = _positiveFormat;

                if (_negativeFormat != nil)
                    pattern = [NSString stringWithFormat:@"%@;%@", _positiveFormat, _negativeFormat];
                CFNumberFormatterSetFormat(made, (CFStringRef)pattern);
            }
            if (_lenient)
                CFNumberFormatterSetProperty(made, kCFNumberFormatterIsLenient, kCFBooleanTrue);
            for (NSString *key in _attributes)
                CFNumberFormatterSetProperty(made, (CFStringRef)key, (CFTypeRef)[_attributes objectForKey:key]);
            _formatter = made;
        }
        return (CFNumberFormatterRef)_formatter;
    }
}

- (id)_attribute:(CFStringRef)key {
    id value = [_attributes objectForKey:(NSString *)key];
    CFNumberFormatterRef formatter;

    if (value != nil)
        return value;
    formatter = [self _cfFormatter];
    return formatter != NULL ? [(id)CFNumberFormatterCopyProperty(formatter, key) autorelease] : nil;
}

- (void)_setAttribute:(id)value forKey:(CFStringRef)key {
    @synchronized (self) {
        if (value == nil)
            [_attributes removeObjectForKey:(NSString *)key];
        else
            [_attributes setObject:value forKey:(NSString *)key];
        [self _changed];
    }
}

- (NSNumberFormatterStyle)numberStyle { return _numberStyle; }

// a style brings its own format with it
- (void)setNumberStyle:(NSNumberFormatterStyle)style {
    _numberStyle = style;
    [_positiveFormat release];
    [_negativeFormat release];
    _positiveFormat = _negativeFormat = nil;
    [self _changed];
}

- (NSNumberFormatterBehavior)formatterBehavior { return _behavior; }
- (void)setFormatterBehavior:(NSNumberFormatterBehavior)behavior { _behavior = behavior; }

- (NSLocale *)locale { return _locale != nil ? _locale : [NSLocale currentLocale]; }

- (void)setLocale:(NSLocale *)locale {
    locale = [locale copy];
    [_locale release];
    _locale = locale;
    [self _changed];
}

- (NSNumber *)minimum { return _minimum; }

- (void)setMinimum:(NSNumber *)minimum {
    minimum = [minimum copy];
    [_minimum release];
    _minimum = minimum;
}

- (NSNumber *)maximum { return _maximum; }

- (void)setMaximum:(NSNumber *)maximum {
    maximum = [maximum copy];
    [_maximum release];
    _maximum = maximum;
}

- (NSNumber *)multiplier { return [self _attribute:kCFNumberFormatterMultiplier]; }
- (void)setMultiplier:(NSNumber *)multiplier { [self _setAttribute:multiplier forKey:kCFNumberFormatterMultiplier]; }

- (NSNumber *)roundingIncrement { return [self _attribute:kCFNumberFormatterRoundingIncrement]; }
- (void)setRoundingIncrement:(NSNumber *)increment {
    [self _setAttribute:increment forKey:kCFNumberFormatterRoundingIncrement];
}

- (NSNumberFormatterRoundingMode)roundingMode {
    return [[self _attribute:kCFNumberFormatterRoundingMode] unsignedIntegerValue];
}
- (void)setRoundingMode:(NSNumberFormatterRoundingMode)mode {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)mode] forKey:kCFNumberFormatterRoundingMode];
}

- (NSNumberFormatterPadPosition)paddingPosition {
    return [[self _attribute:kCFNumberFormatterPaddingPosition] unsignedIntegerValue];
}
- (void)setPaddingPosition:(NSNumberFormatterPadPosition)position {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)position] forKey:kCFNumberFormatterPaddingPosition];
}

- (BOOL)allowsFloats { return _allowsFloats; }
- (void)setAllowsFloats:(BOOL)allowsFloats { _allowsFloats = allowsFloats; }

- (BOOL)generatesDecimalNumbers { return _generatesDecimalNumbers; }
- (void)setGeneratesDecimalNumbers:(BOOL)generates { _generatesDecimalNumbers = generates; }

- (BOOL)isLenient { return _lenient; }
- (void)setLenient:(BOOL)lenient {
    _lenient = lenient;
    [self _changed];
}

- (NSString *)nilSymbol { return _nilSymbol; }

- (void)setNilSymbol:(NSString *)symbol {
    symbol = symbol != nil ? [symbol copy] : @"";
    [_nilSymbol release];
    _nilSymbol = symbol;
}

// CF gives both halves in one pattern
- (NSArray *)_patterns {
    CFNumberFormatterRef formatter = [self _cfFormatter];
    NSString *pattern = formatter != NULL ? (NSString *)CFNumberFormatterGetFormat(formatter) : nil;

    return pattern != nil ? [pattern componentsSeparatedByString:@";"] : [NSArray arrayWithObject:@""];
}

- (NSString *)positiveFormat {
    return _positiveFormat != nil ? _positiveFormat : [[self _patterns] objectAtIndex:0];
}

- (void)setPositiveFormat:(NSString *)format {
    format = [format copy];
    [_positiveFormat release];
    _positiveFormat = format;
    [self _changed];
}

- (NSString *)negativeFormat {
    NSArray *patterns;

    if (_negativeFormat != nil)
        return _negativeFormat;
    patterns = [self _patterns];
    return [patterns count] > 1 ? [patterns objectAtIndex:1]
                                : [@"-" stringByAppendingString:[patterns objectAtIndex:0]];
}

- (void)setNegativeFormat:(NSString *)format {
    format = [format copy];
    if (format != nil && _positiveFormat == nil)
        _positiveFormat = [[self positiveFormat] copy];
    [_negativeFormat release];
    _negativeFormat = format;
    [self _changed];
}

- (NSString *)format {
    return [NSString stringWithFormat:@"%@;%@", [self positiveFormat], [self negativeFormat]];
}

// one part is for all numbers, two are positive and negative, three are positive, zero and negative
- (void)setFormat:(NSString *)format {
    NSArray *parts = format != nil ? [format componentsSeparatedByString:@";"] : nil;
    NSUInteger count = [parts count];

    [self setPositiveFormat:count > 0 ? [parts objectAtIndex:0] : nil];
    [self setNegativeFormat:count > 1 ? [parts objectAtIndex:count > 2 ? 2 : 1] : nil];
    [self setZeroSymbol:count > 2 ? [parts objectAtIndex:1] : nil];
}

- (NSString *)decimalSeparator { return [self _attribute:kCFNumberFormatterDecimalSeparator]; }
- (void)setDecimalSeparator:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterDecimalSeparator];
}

- (NSString *)groupingSeparator { return [self _attribute:kCFNumberFormatterGroupingSeparator]; }
- (void)setGroupingSeparator:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterGroupingSeparator];
}

- (NSString *)currencyDecimalSeparator { return [self _attribute:kCFNumberFormatterCurrencyDecimalSeparator]; }
- (void)setCurrencyDecimalSeparator:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterCurrencyDecimalSeparator];
}

- (NSString *)currencyGroupingSeparator { return [self _attribute:kCFNumberFormatterCurrencyGroupingSeparator]; }
- (void)setCurrencyGroupingSeparator:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterCurrencyGroupingSeparator];
}

- (NSString *)percentSymbol { return [self _attribute:kCFNumberFormatterPercentSymbol]; }
- (void)setPercentSymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterPercentSymbol];
}

- (NSString *)perMillSymbol { return [self _attribute:kCFNumberFormatterPerMillSymbol]; }
- (void)setPerMillSymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterPerMillSymbol];
}

- (NSString *)minusSign { return [self _attribute:kCFNumberFormatterMinusSign]; }
- (void)setMinusSign:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterMinusSign];
}

- (NSString *)plusSign { return [self _attribute:kCFNumberFormatterPlusSign]; }
- (void)setPlusSign:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterPlusSign];
}

- (NSString *)currencyCode { return [self _attribute:kCFNumberFormatterCurrencyCode]; }
- (void)setCurrencyCode:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterCurrencyCode];
}

- (NSString *)currencySymbol { return [self _attribute:kCFNumberFormatterCurrencySymbol]; }
- (void)setCurrencySymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterCurrencySymbol];
}

- (NSString *)internationalCurrencySymbol { return [self _attribute:kCFNumberFormatterInternationalCurrencySymbol]; }
- (void)setInternationalCurrencySymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterInternationalCurrencySymbol];
}

- (NSString *)exponentSymbol { return [self _attribute:kCFNumberFormatterExponentSymbol]; }
- (void)setExponentSymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterExponentSymbol];
}

- (NSString *)zeroSymbol { return [self _attribute:kCFNumberFormatterZeroSymbol]; }
- (void)setZeroSymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterZeroSymbol];
}

- (NSString *)notANumberSymbol { return [self _attribute:kCFNumberFormatterNaNSymbol]; }
- (void)setNotANumberSymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterNaNSymbol];
}

- (NSString *)positiveInfinitySymbol { return [self _attribute:kCFNumberFormatterInfinitySymbol]; }
- (void)setPositiveInfinitySymbol:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterInfinitySymbol];
}

- (NSString *)positivePrefix { return [self _attribute:kCFNumberFormatterPositivePrefix]; }
- (void)setPositivePrefix:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterPositivePrefix];
}

- (NSString *)positiveSuffix { return [self _attribute:kCFNumberFormatterPositiveSuffix]; }
- (void)setPositiveSuffix:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterPositiveSuffix];
}

- (NSString *)negativePrefix { return [self _attribute:kCFNumberFormatterNegativePrefix]; }
- (void)setNegativePrefix:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterNegativePrefix];
}

- (NSString *)negativeSuffix { return [self _attribute:kCFNumberFormatterNegativeSuffix]; }
- (void)setNegativeSuffix:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterNegativeSuffix];
}

- (NSString *)paddingCharacter { return [self _attribute:kCFNumberFormatterPaddingCharacter]; }
- (void)setPaddingCharacter:(NSString *)string {
    [self _setAttribute:[[string copy] autorelease] forKey:kCFNumberFormatterPaddingCharacter];
}

- (NSUInteger)groupingSize { return [[self _attribute:kCFNumberFormatterGroupingSize] unsignedIntegerValue]; }
- (void)setGroupingSize:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterGroupingSize];
}

- (NSUInteger)secondaryGroupingSize { return [[self _attribute:kCFNumberFormatterSecondaryGroupingSize] unsignedIntegerValue]; }
- (void)setSecondaryGroupingSize:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterSecondaryGroupingSize];
}

- (NSUInteger)formatWidth { return [[self _attribute:kCFNumberFormatterFormatWidth] unsignedIntegerValue]; }
- (void)setFormatWidth:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterFormatWidth];
}

- (NSUInteger)minimumIntegerDigits { return [[self _attribute:kCFNumberFormatterMinIntegerDigits] unsignedIntegerValue]; }
- (void)setMinimumIntegerDigits:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterMinIntegerDigits];
    if ([self maximumIntegerDigits] < value)
        [self setMaximumIntegerDigits:value];
}

- (NSUInteger)maximumIntegerDigits { return [[self _attribute:kCFNumberFormatterMaxIntegerDigits] unsignedIntegerValue]; }
- (void)setMaximumIntegerDigits:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterMaxIntegerDigits];
    if ([self minimumIntegerDigits] > value)
        [self setMinimumIntegerDigits:value];
}

- (NSUInteger)minimumFractionDigits { return [[self _attribute:kCFNumberFormatterMinFractionDigits] unsignedIntegerValue]; }
- (void)setMinimumFractionDigits:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterMinFractionDigits];
    if ([self maximumFractionDigits] < value)
        [self setMaximumFractionDigits:value];
}

- (NSUInteger)maximumFractionDigits { return [[self _attribute:kCFNumberFormatterMaxFractionDigits] unsignedIntegerValue]; }
- (void)setMaximumFractionDigits:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterMaxFractionDigits];
    if ([self minimumFractionDigits] > value)
        [self setMinimumFractionDigits:value];
}

- (NSUInteger)minimumSignificantDigits { return [[self _attribute:kCFNumberFormatterMinSignificantDigits] unsignedIntegerValue]; }
- (void)setMinimumSignificantDigits:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterMinSignificantDigits];
    if ([self maximumSignificantDigits] < value)
        [self setMaximumSignificantDigits:value];
}

- (NSUInteger)maximumSignificantDigits { return [[self _attribute:kCFNumberFormatterMaxSignificantDigits] unsignedIntegerValue]; }
- (void)setMaximumSignificantDigits:(NSUInteger)value {
    [self _setAttribute:[NSNumber numberWithInteger:(NSInteger)MIN(value, INT32_MAX)] forKey:kCFNumberFormatterMaxSignificantDigits];
    if ([self minimumSignificantDigits] > value)
        [self setMinimumSignificantDigits:value];
}

- (BOOL)alwaysShowsDecimalSeparator { return [[self _attribute:kCFNumberFormatterAlwaysShowDecimalSeparator] boolValue]; }
- (void)setAlwaysShowsDecimalSeparator:(BOOL)flag {
    [self _setAttribute:(id)(flag ? kCFBooleanTrue : kCFBooleanFalse) forKey:kCFNumberFormatterAlwaysShowDecimalSeparator];
}

- (BOOL)usesGroupingSeparator { return [[self _attribute:kCFNumberFormatterUseGroupingSeparator] boolValue]; }
- (void)setUsesGroupingSeparator:(BOOL)flag {
    [self _setAttribute:(id)(flag ? kCFBooleanTrue : kCFBooleanFalse) forKey:kCFNumberFormatterUseGroupingSeparator];
}

- (BOOL)usesSignificantDigits { return [[self _attribute:kCFNumberFormatterUseSignificantDigits] boolValue]; }
- (void)setUsesSignificantDigits:(BOOL)flag {
    [self _setAttribute:(id)(flag ? kCFBooleanTrue : kCFBooleanFalse) forKey:kCFNumberFormatterUseSignificantDigits];
}

- (NSString *)stringFromNumber:(NSNumber *)number {
    CFNumberFormatterRef formatter = [self _cfFormatter];

    if (number == nil)
        return _nilSymbol;
    if (formatter == NULL)
        return nil;
    return [(NSString *)CFNumberFormatterCreateStringWithNumber(NULL, formatter, (CFNumberRef)number) autorelease];
}

- (NSString *)stringForObjectValue:(id)object {
    if (object == nil)
        return _nilSymbol;
    return [object isKindOfClass:[NSNumber class]] ? [self stringFromNumber:object] : nil;
}

static BOOL _refuse(NSError **error, NSInteger code) {
    if (error != NULL)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:code userInfo:nil];
    return NO;
}

- (BOOL)getObjectValue:(id *)object forString:(NSString *)string range:(NSRange *)range error:(NSError **)error {
    CFNumberFormatterRef formatter = [self _cfFormatter];
    CFRange used = range != NULL ? CFRangeMake((CFIndex)range->location, (CFIndex)range->length)
                                 : CFRangeMake(0, (CFIndex)[string length]);
    double value;
    NSNumber *number;

    if (formatter == NULL || used.length == 0
        || !CFNumberFormatterGetValueFromString(formatter, (CFStringRef)string, &used, kCFNumberDoubleType, &value))
        return _refuse(error, NSFormattingError);
    if (range != NULL)
        *range = NSMakeRange((NSUInteger)used.location, (NSUInteger)used.length);
    if (!_allowsFloats && value != trunc(value))
        return _refuse(error, NSFormattingError);

    // past 2^53 a double no longer tells one integer from the next
    if (value == trunc(value) && fabs(value) <= 9007199254740992.0) {
        number = [NSNumber numberWithLongLong:(long long)value];
    } else {
        long long whole;
        CFRange again = used;

        if (value == trunc(value) && fabs(value) < 9.2e18
            && CFNumberFormatterGetValueFromString(formatter, (CFStringRef)string, &again, kCFNumberLongLongType, &whole))
            number = [NSNumber numberWithLongLong:whole];
        else
            number = [NSNumber numberWithDouble:value];
    }
    if (_minimum != nil && [number compare:_minimum] == NSOrderedAscending)
        return _refuse(error, NSKeyValueValidationError);
    if (_maximum != nil && [number compare:_maximum] == NSOrderedDescending)
        return _refuse(error, NSKeyValueValidationError);
    if (_generatesDecimalNumbers)
        number = [NSDecimalNumber decimalNumberWithString:[number stringValue]];
    if (object != NULL)
        *object = number;
    return YES;
}

// the whole string has to be the number
- (NSNumber *)numberFromString:(NSString *)string {
    NSRange range = NSMakeRange(0, [string length]);
    id number = nil;

    if (![self getObjectValue:&number forString:string range:&range error:NULL] || range.length != [string length])
        return nil;
    return number;
}

- (BOOL)getObjectValue:(id *)object forString:(NSString *)string errorDescription:(NSString **)error {
    NSNumber *number = [self numberFromString:string];

    if (number == nil) {
        if (error != NULL)
            *error = @"Formatting error.";
        return NO;
    }
    if (object != NULL)
        *object = number;
    return YES;
}

@end
