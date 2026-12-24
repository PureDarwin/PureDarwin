/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSTextCheckingResult.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSValue.h>
#import <Foundation/NSString.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSException.h>
#import <Foundation/NSRegularExpression.h>
#import <Foundation/NSTimeZone.h>
#import <Foundation/NSURL.h>

NSTextCheckingKey const NSTextCheckingNameKey = @"Name";
NSTextCheckingKey const NSTextCheckingJobTitleKey = @"JobTitle";
NSTextCheckingKey const NSTextCheckingOrganizationKey = @"Organization";
NSTextCheckingKey const NSTextCheckingStreetKey = @"Street";
NSTextCheckingKey const NSTextCheckingCityKey = @"City";
NSTextCheckingKey const NSTextCheckingStateKey = @"State";
NSTextCheckingKey const NSTextCheckingZIPKey = @"ZIP";
NSTextCheckingKey const NSTextCheckingCountryKey = @"Country";
NSTextCheckingKey const NSTextCheckingPhoneKey = @"Phone";
NSTextCheckingKey const NSTextCheckingAirlineKey = @"Airline";
NSTextCheckingKey const NSTextCheckingFlightKey = @"Flight";

@interface NSRegularExpression (PDCaptureGroups)
- (NSUInteger)_captureGroupNumberWithName:(NSString *)name;
@end

@implementation NSTextCheckingResult

+ (NSTextCheckingResult *)_resultWithType:(NSTextCheckingType)type range:(NSRange)range {
    NSTextCheckingResult *result = [[[self alloc] init] autorelease];

    result->_resultType = type;
    result->_range = range;
    return result;
}

+ (NSTextCheckingResult *)_resultWithType:(NSTextCheckingType)type range:(NSRange)range value:(id)value {
    NSTextCheckingResult *result = [self _resultWithType:type range:range];

    result->_value = [value copy];
    return result;
}

+ (NSTextCheckingResult *)orthographyCheckingResultWithRange:(NSRange)range orthography:(NSOrthography *)orthography {
    NSTextCheckingResult *result = [self _resultWithType:NSTextCheckingTypeOrthography range:range];

    result->_value = [(id)orthography retain];
    return result;
}

+ (NSTextCheckingResult *)dateCheckingResultWithRange:(NSRange)range date:(NSDate *)date {
    return [self _resultWithType:NSTextCheckingTypeDate range:range value:date];
}

+ (NSTextCheckingResult *)dateCheckingResultWithRange:(NSRange)range date:(NSDate *)date timeZone:(NSTimeZone *)timeZone
                                             duration:(double)duration {
    NSTextCheckingResult *result = [self dateCheckingResultWithRange:range date:date];

    result->_timeZone = [timeZone copy];
    result->_duration = duration;
    return result;
}

+ (NSTextCheckingResult *)addressCheckingResultWithRange:(NSRange)range components:(NSDictionary *)components {
    return [self _resultWithType:NSTextCheckingTypeAddress range:range value:components];
}

+ (NSTextCheckingResult *)linkCheckingResultWithRange:(NSRange)range URL:(NSURL *)url {
    return [self _resultWithType:NSTextCheckingTypeLink range:range value:url];
}

+ (NSTextCheckingResult *)phoneNumberCheckingResultWithRange:(NSRange)range phoneNumber:(NSString *)phoneNumber {
    return [self _resultWithType:NSTextCheckingTypePhoneNumber range:range value:phoneNumber];
}

+ (NSTextCheckingResult *)transitInformationCheckingResultWithRange:(NSRange)range components:(NSDictionary *)components {
    return [self _resultWithType:NSTextCheckingTypeTransitInformation range:range value:components];
}

+ (NSTextCheckingResult *)quoteCheckingResultWithRange:(NSRange)range replacementString:(NSString *)replacementString {
    NSTextCheckingResult *result = [self _resultWithType:NSTextCheckingTypeQuote range:range];

    result->_replacementString = [replacementString copy];
    return result;
}

+ (NSTextCheckingResult *)dashCheckingResultWithRange:(NSRange)range replacementString:(NSString *)replacementString {
    NSTextCheckingResult *result = [self _resultWithType:NSTextCheckingTypeDash range:range];

    result->_replacementString = [replacementString copy];
    return result;
}

- (id)_valueForTypes:(NSTextCheckingTypes)types {
    return (_resultType & types) != 0 ? _value : nil;
}

- (NSOrthography *)orthography {
    return [self _valueForTypes:NSTextCheckingTypeOrthography];
}

- (NSArray *)grammarDetails {
    return [self _valueForTypes:NSTextCheckingTypeGrammar];
}

- (NSDate *)date {
    return [self _valueForTypes:NSTextCheckingTypeDate];
}

- (NSTimeZone *)timeZone {
    return _timeZone;
}

- (double)duration {
    return _duration;
}

- (NSDictionary *)components {
    return [self _valueForTypes:NSTextCheckingTypeAddress | NSTextCheckingTypeTransitInformation];
}

- (NSDictionary *)addressComponents {
    return [self _valueForTypes:NSTextCheckingTypeAddress];
}

- (NSURL *)URL {
    return [self _valueForTypes:NSTextCheckingTypeLink];
}

- (NSString *)phoneNumber {
    return [self _valueForTypes:NSTextCheckingTypePhoneNumber];
}

- (NSRegularExpression *)regularExpression {
    return [self _valueForTypes:NSTextCheckingTypeRegularExpression];
}

- (NSRange)rangeWithName:(NSString *)name {
    NSUInteger group = [[self regularExpression] _captureGroupNumberWithName:name];

    return [self regularExpression] != nil && group != NSNotFound ? [self rangeAtIndex:group] : NSMakeRange(NSNotFound, 0);
}

static NSRange moved(NSRange range, NSInteger offset) {
    if (range.location == NSNotFound)
        return range;
    if (offset < 0 && range.location < (NSUInteger)-offset)
        [NSException raise:NSInvalidArgumentException format:@"%ld is an invalid offset for range %@", (long)offset, NSStringFromRange(range)];
    return NSMakeRange(range.location + offset, range.length);
}

- (NSTextCheckingResult *)resultByAdjustingRangesWithOffset:(NSInteger)offset {
    NSTextCheckingResult *result = [[self class] _resultWithType:_resultType range:moved(_range, offset)];
    NSMutableArray *ranges = _ranges != nil ? [[NSMutableArray alloc] initWithCapacity:[_ranges count]] : nil;

    for (NSValue *range in _ranges)
        [ranges addObject:[NSValue valueWithRange:moved([range rangeValue], offset)]];
    result->_ranges = ranges;
    result->_replacementString = [_replacementString copy];
    result->_alternativeStrings = [_alternativeStrings copy];
    result->_value = [_value retain];
    result->_timeZone = [_timeZone copy];
    result->_duration = _duration;
    return result;
}

- (NSString *)description {
    return [NSString stringWithFormat:@"%@%@{%@}", [super description], NSStringFromRange(_range), _value != nil ? _value : _replacementString];
}

+ (NSTextCheckingResult *)spellCheckingResultWithRange:(NSRange)range {
    return [self _resultWithType:NSTextCheckingTypeSpelling range:range];
}

+ (NSTextCheckingResult *)grammarCheckingResultWithRange:(NSRange)range
                                                 details:(NSArray *)details {
    return [self _resultWithType:NSTextCheckingTypeGrammar range:range value:details];
}

+ (NSTextCheckingResult *)replacementCheckingResultWithRange:(NSRange)range
                                           replacementString:(NSString *)string {
    NSTextCheckingResult *result = [self _resultWithType:NSTextCheckingTypeReplacement
                                                   range:range];

    result->_replacementString = [string copy];
    return result;
}

- (void)dealloc {
    [_replacementString release];
    [_ranges release];
    [_alternativeStrings release];
    [_value release];
    [_timeZone release];
    [super dealloc];
}

+ (NSTextCheckingResult *)regularExpressionCheckingResultWithRanges:(const NSRange *)ranges count:(NSUInteger)count
                                                  regularExpression:(NSRegularExpression *)regularExpression {
    NSTextCheckingResult *result = [self _resultWithType:NSTextCheckingTypeRegularExpression
                                                   range:count > 0 ? ranges[0] : NSMakeRange(NSNotFound, 0)
                                                   value:regularExpression];

    // most expressions have no groups, and then the range itself is all there is
    if (count > 1) {
        NSMutableArray *all = [[NSMutableArray alloc] initWithCapacity:count];

        for (NSUInteger i = 0; i < count; i++)
            [all addObject:[NSValue valueWithRange:ranges[i]]];
        result->_ranges = all;
    }
    return result;
}

- (NSUInteger)numberOfRanges {
    return (_ranges != nil) ? [_ranges count] : 1;
}

- (NSRange)rangeAtIndex:(NSUInteger)index {
    if (index >= [self numberOfRanges])
        [NSException raise:NSRangeException format:@"%s: index (%lu) beyond bounds (%lu)", sel_getName(_cmd), (unsigned long)index,
                           (unsigned long)[self numberOfRanges]];
    if (_ranges == nil)
        return _range;
    return [[_ranges objectAtIndex:index] rangeValue];
}

- (NSTextCheckingType)resultType {
    return _resultType;
}

- (NSRange)range {
    return _range;
}

- (NSString *)replacementString {
    return _replacementString;
}

+ (NSTextCheckingResult *)correctionCheckingResultWithRange:(NSRange)range
                                          replacementString:(NSString *)replacementString {
    return [self correctionCheckingResultWithRange:range replacementString:replacementString
                                alternativeStrings:nil];
}

+ (NSTextCheckingResult *)correctionCheckingResultWithRange:(NSRange)range
                                          replacementString:(NSString *)replacementString
                                         alternativeStrings:(NSArray *)alternativeStrings {
    NSTextCheckingResult *result = [self _resultWithType:NSTextCheckingTypeCorrection range:range];

    result->_replacementString = [replacementString copy];
    result->_alternativeStrings = [alternativeStrings copy];
    return result;
}

- (NSArray *)alternativeStrings {
    return _alternativeStrings;
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

@end
