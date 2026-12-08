/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// units of one dimension convert through the base unit of that dimension

#import <Foundation/NSMeasurement.h>
#import <Foundation/NSException.h>
#include <dispatch/dispatch.h>

@implementation NSUnitConverter
- (double)baseUnitValueFromValue:(double)value {
    return value;
}
- (double)valueFromBaseUnitValue:(double)baseUnitValue {
    return baseUnitValue;
}
@end

@implementation NSUnitConverterLinear

@synthesize coefficient = _coefficient, constant = _constant;

- (instancetype)initWithCoefficient:(double)coefficient {
    return [self initWithCoefficient:coefficient constant:0];
}

- (instancetype)initWithCoefficient:(double)coefficient constant:(double)constant {
    if ((self = [super init]) != nil) {
        _coefficient = coefficient;
        _constant = constant;
    }
    return self;
}

- (double)baseUnitValueFromValue:(double)value {
    return value * _coefficient + _constant;
}

- (double)valueFromBaseUnitValue:(double)baseUnitValue {
    return (baseUnitValue - _constant) / _coefficient;
}

@end

@implementation NSUnit

@synthesize symbol = _symbol;

- (instancetype)initWithSymbol:(NSString *)symbol {
    if ((self = [super init]) != nil)
        _symbol = [symbol copy];
    return self;
}

- (void)dealloc {
    [_symbol release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

- (BOOL)isEqual:(id)other {
    return self == other || ([other isKindOfClass:[self class]] && [_symbol isEqual:[(NSUnit *)other symbol]]);
}

- (NSUInteger)hash {
    return [_symbol hash];
}

- (NSString *)description {
    return _symbol;
}

@end

@implementation NSDimension

@synthesize converter = _converter;

+ (instancetype)baseUnit {
    [NSException raise:NSInvalidArgumentException format:@"%@ has no base unit", self];
    return nil;
}

- (instancetype)initWithSymbol:(NSString *)symbol converter:(NSUnitConverter *)converter {
    if ((self = [super initWithSymbol:symbol]) != nil)
        _converter = [converter retain];
    return self;
}

- (void)dealloc {
    [_converter release];
    [super dealloc];
}

@end

static NSDimension *unitOf(Class cls, NSString *symbol, double coefficient, double constant) {
    NSUnitConverterLinear *converter = [[NSUnitConverterLinear alloc] initWithCoefficient:coefficient constant:constant];
    NSDimension *unit = [[cls alloc] initWithSymbol:symbol converter:converter];

    [converter release];
    return unit;
}

@implementation NSUnitLength

+ (instancetype)baseUnit {
    return [self meters];
}

+ (NSUnitLength *)megameters {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"Mm", 1000000.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)kilometers {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"km", 1000.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)hectometers {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"hm", 100.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)decameters {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"dam", 10.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)meters {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"m", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)decimeters {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"dm", 0.1, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)centimeters {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"cm", 0.01, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)millimeters {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"mm", 0.001, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)micrometers {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"\u00b5m", 1e-06, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)nanometers {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"nm", 1e-09, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)picometers {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"pm", 1e-12, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)inches {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"in", 0.0254, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)feet {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"ft", 0.3048, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)yards {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"yd", 0.9144, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)miles {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"mi", 1609.344, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)scandinavianMiles {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"smi", 10000.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)lightyears {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"ly", 9460730472580800.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)nauticalMiles {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"NM", 1852.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)fathoms {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"fathom", 1.8288, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)furlongs {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"furlong", 201.168, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)astronomicalUnits {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"ua", 149597870700.0, 0.0);
    });
    return unit;
}

+ (NSUnitLength *)parsecs {
    static NSUnitLength *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitLength *)unitOf(self, @"pc", 3.08567758149137e+16, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitMass

+ (instancetype)baseUnit {
    return [self kilograms];
}

+ (NSUnitMass *)kilograms {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"kg", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)grams {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"g", 0.001, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)decigrams {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"dg", 0.0001, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)centigrams {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"cg", 1e-05, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)milligrams {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"mg", 1e-06, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)micrograms {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"\u00b5g", 1e-09, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)nanograms {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"ng", 1e-12, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)picograms {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"pg", 1e-15, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)ounces {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"oz", 0.028349523125, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)poundsMass {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"lb", 0.45359237, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)stones {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"st", 6.35029318, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)metricTons {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"t", 1000.0, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)shortTons {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"ton", 907.18474, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)carats {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"ct", 0.0002, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)ouncesTroy {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"oz t", 0.0311034768, 0.0);
    });
    return unit;
}

+ (NSUnitMass *)slugs {
    static NSUnitMass *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitMass *)unitOf(self, @"slug", 14.5939029, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitDuration

+ (instancetype)baseUnit {
    return [self seconds];
}

+ (NSUnitDuration *)seconds {
    static NSUnitDuration *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitDuration *)unitOf(self, @"sec", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitDuration *)milliseconds {
    static NSUnitDuration *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitDuration *)unitOf(self, @"ms", 0.001, 0.0);
    });
    return unit;
}

+ (NSUnitDuration *)microseconds {
    static NSUnitDuration *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitDuration *)unitOf(self, @"\u00b5s", 1e-06, 0.0);
    });
    return unit;
}

+ (NSUnitDuration *)nanoseconds {
    static NSUnitDuration *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitDuration *)unitOf(self, @"ns", 1e-09, 0.0);
    });
    return unit;
}

+ (NSUnitDuration *)picoseconds {
    static NSUnitDuration *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitDuration *)unitOf(self, @"ps", 1e-12, 0.0);
    });
    return unit;
}

+ (NSUnitDuration *)minutes {
    static NSUnitDuration *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitDuration *)unitOf(self, @"min", 60.0, 0.0);
    });
    return unit;
}

+ (NSUnitDuration *)hours {
    static NSUnitDuration *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitDuration *)unitOf(self, @"hr", 3600.0, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitSpeed

+ (instancetype)baseUnit {
    return [self metersPerSecond];
}

+ (NSUnitSpeed *)metersPerSecond {
    static NSUnitSpeed *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitSpeed *)unitOf(self, @"m/s", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitSpeed *)kilometersPerHour {
    static NSUnitSpeed *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitSpeed *)unitOf(self, @"km/h", 0.277777777777778, 0.0);
    });
    return unit;
}

+ (NSUnitSpeed *)milesPerHour {
    static NSUnitSpeed *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitSpeed *)unitOf(self, @"mph", 0.44704, 0.0);
    });
    return unit;
}

+ (NSUnitSpeed *)knots {
    static NSUnitSpeed *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitSpeed *)unitOf(self, @"kn", 0.514444444444444, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitAngle

+ (instancetype)baseUnit {
    return [self degrees];
}

+ (NSUnitAngle *)degrees {
    static NSUnitAngle *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitAngle *)unitOf(self, @"\u00b0", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitAngle *)arcMinutes {
    static NSUnitAngle *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitAngle *)unitOf(self, @"\u2032", 0.016666666666666666, 0.0);
    });
    return unit;
}

+ (NSUnitAngle *)arcSeconds {
    static NSUnitAngle *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitAngle *)unitOf(self, @"\u2033", 0.0002777777777777778, 0.0);
    });
    return unit;
}

+ (NSUnitAngle *)radians {
    static NSUnitAngle *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitAngle *)unitOf(self, @"rad", 57.2957795130823, 0.0);
    });
    return unit;
}

+ (NSUnitAngle *)gradians {
    static NSUnitAngle *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitAngle *)unitOf(self, @"grad", 0.9, 0.0);
    });
    return unit;
}

+ (NSUnitAngle *)revolutions {
    static NSUnitAngle *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitAngle *)unitOf(self, @"rev", 360.0, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitArea

+ (instancetype)baseUnit {
    return [self squareMeters];
}

+ (NSUnitArea *)squareMegameters {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"Mm\u00b2", 1000000000000.0, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareKilometers {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"km\u00b2", 1000000.0, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareMeters {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"m\u00b2", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareCentimeters {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"cm\u00b2", 0.0001, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareMillimeters {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"mm\u00b2", 1e-06, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareInches {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"in\u00b2", 0.00064516, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareFeet {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"ft\u00b2", 0.09290304, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareYards {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"yd\u00b2", 0.83612736, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)squareMiles {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"mi\u00b2", 2589988.110336, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)acres {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"ac", 4046.8564224, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)ares {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"a", 100.0, 0.0);
    });
    return unit;
}

+ (NSUnitArea *)hectares {
    static NSUnitArea *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitArea *)unitOf(self, @"ha", 10000.0, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitVolume

+ (instancetype)baseUnit {
    return [self liters];
}

+ (NSUnitVolume *)megaliters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"ML", 1000000.0, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)kiloliters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"kL", 1000.0, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)liters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"L", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)deciliters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"dL", 0.1, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)centiliters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"cL", 0.01, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)milliliters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"mL", 0.001, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cubicKilometers {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"km\u00b3", 1000000000000.0, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cubicMeters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"m\u00b3", 1000.0, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cubicCentimeters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"cm\u00b3", 0.001, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cubicMillimeters {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"mm\u00b3", 1e-06, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cubicInches {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"in\u00b3", 0.016387064, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cubicFeet {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"ft\u00b3", 28.316846592, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cubicYards {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"yd\u00b3", 764.554857984, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)teaspoons {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"tsp", 0.00492892159375, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)tablespoons {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"tbsp", 0.01478676478125, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)fluidOunces {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"fl oz", 0.0295735295625, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)cups {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"cup", 0.2365882365, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)pints {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"pt", 0.473176473, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)quarts {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"qt", 0.946352946, 0.0);
    });
    return unit;
}

+ (NSUnitVolume *)gallons {
    static NSUnitVolume *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitVolume *)unitOf(self, @"gal", 3.785411784, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitEnergy

+ (instancetype)baseUnit {
    return [self joules];
}

+ (NSUnitEnergy *)kilojoules {
    static NSUnitEnergy *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitEnergy *)unitOf(self, @"kJ", 1000.0, 0.0);
    });
    return unit;
}

+ (NSUnitEnergy *)joules {
    static NSUnitEnergy *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitEnergy *)unitOf(self, @"J", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitEnergy *)kilocalories {
    static NSUnitEnergy *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitEnergy *)unitOf(self, @"kCal", 4184.0, 0.0);
    });
    return unit;
}

+ (NSUnitEnergy *)calories {
    static NSUnitEnergy *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitEnergy *)unitOf(self, @"cal", 4.184, 0.0);
    });
    return unit;
}

+ (NSUnitEnergy *)kilowattHours {
    static NSUnitEnergy *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitEnergy *)unitOf(self, @"kWh", 3600000.0, 0.0);
    });
    return unit;
}

@end

@implementation NSUnitTemperature

+ (instancetype)baseUnit {
    return [self kelvin];
}

+ (NSUnitTemperature *)kelvin {
    static NSUnitTemperature *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitTemperature *)unitOf(self, @"K", 1.0, 0.0);
    });
    return unit;
}

+ (NSUnitTemperature *)celsius {
    static NSUnitTemperature *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitTemperature *)unitOf(self, @"\u00b0C", 1.0, 273.15);
    });
    return unit;
}

+ (NSUnitTemperature *)fahrenheit {
    static NSUnitTemperature *unit;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        unit = (NSUnitTemperature *)unitOf(self, @"\u00b0F", 0.555555555555556, 255.372222222222);
    });
    return unit;
}

@end

@implementation NSMeasurement

@synthesize unit = _unit, doubleValue = _doubleValue;

- (instancetype)initWithDoubleValue:(double)doubleValue unit:(NSUnit *)unit {
    if ((self = [super init]) != nil) {
        _doubleValue = doubleValue;
        _unit = [unit copy];
    }
    return self;
}

- (void)dealloc {
    [_unit release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

- (BOOL)canBeConvertedToUnit:(NSUnit *)unit {
    if (![_unit isKindOfClass:[NSDimension class]] || ![unit isKindOfClass:[NSDimension class]])
        return [_unit isEqual:unit];
    return [_unit class] == [unit class];
}

- (NSMeasurement *)measurementByConvertingToUnit:(NSUnit *)unit {
    double value = _doubleValue;

    if (![self canBeConvertedToUnit:unit])
        [NSException raise:NSInvalidArgumentException format:@"%@ cannot be converted to %@", _unit, unit];
    if (![_unit isEqual:unit]) {
        double base = [[(NSDimension *)_unit converter] baseUnitValueFromValue:_doubleValue];

        value = [[(NSDimension *)unit converter] valueFromBaseUnitValue:base];
    }
    return [[[NSMeasurement alloc] initWithDoubleValue:value unit:unit] autorelease];
}

// the sum is in this measurement's unit when the units match, otherwise in the base unit
- (NSMeasurement *)measurementByAddingMeasurement:(NSMeasurement *)other {
    return [self combine:other sign:1];
}

- (NSMeasurement *)measurementBySubtractingMeasurement:(NSMeasurement *)other {
    return [self combine:other sign:-1];
}

- (NSMeasurement *)combine:(NSMeasurement *)other sign:(double)sign {
    if ([_unit isEqual:[other unit]])
        return [[[NSMeasurement alloc] initWithDoubleValue:_doubleValue + sign * [other doubleValue] unit:_unit] autorelease];
    if (![self canBeConvertedToUnit:[other unit]])
        [NSException raise:NSInvalidArgumentException format:@"%@ and %@ cannot be combined", _unit, [other unit]];
    NSDimension *base = [[_unit class] baseUnit];
    double mine = [[self measurementByConvertingToUnit:base] doubleValue];
    double theirs = [[other measurementByConvertingToUnit:base] doubleValue];

    return [[[NSMeasurement alloc] initWithDoubleValue:mine + sign * theirs unit:base] autorelease];
}

- (BOOL)isEqual:(id)other {
    NSMeasurement *m = other;

    if (![other isKindOfClass:[NSMeasurement class]])
        return NO;
    if ([_unit isEqual:m->_unit])
        return _doubleValue == m->_doubleValue;
    if (![self canBeConvertedToUnit:m->_unit])
        return NO;
    return [[self measurementByConvertingToUnit:m->_unit] doubleValue] == m->_doubleValue;
}

- (NSUInteger)hash {
    return (NSUInteger)_doubleValue;
}

- (NSString *)description {
    return [NSString stringWithFormat:@"%g %@", _doubleValue, _unit];
}

@end
