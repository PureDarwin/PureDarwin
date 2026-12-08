/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSMeasurement_h
#define NSMeasurement_h

#import <Foundation/NSObject.h>
#import <Foundation/NSString.h>

NS_ASSUME_NONNULL_BEGIN


/* Converts a value of a unit to and from the base unit of its dimension. */
@interface NSUnitConverter : NSObject
- (double)baseUnitValueFromValue:(double)value;
- (double)valueFromBaseUnitValue:(double)baseUnitValue;
@end

/* base = value * coefficient + constant */
@interface NSUnitConverterLinear : NSUnitConverter {
    double _coefficient;
    double _constant;
}
@property (readonly) double coefficient;
@property (readonly) double constant;
- (instancetype)initWithCoefficient:(double)coefficient;
- (instancetype)initWithCoefficient:(double)coefficient constant:(double)constant;
@end

@interface NSUnit : NSObject <NSCopying> {
    NSString *_symbol;
}
@property (readonly, copy) NSString *symbol;
- (instancetype)initWithSymbol:(NSString *)symbol;
@end

@interface NSDimension : NSUnit {
    NSUnitConverter *_converter;
}
@property (readonly, copy) NSUnitConverter *converter;
- (instancetype)initWithSymbol:(NSString *)symbol converter:(NSUnitConverter *)converter;
+ (instancetype)baseUnit;
@end

@interface NSUnitLength : NSDimension
+ (NSUnitLength *)megameters;
+ (NSUnitLength *)kilometers;
+ (NSUnitLength *)hectometers;
+ (NSUnitLength *)decameters;
+ (NSUnitLength *)meters;
+ (NSUnitLength *)decimeters;
+ (NSUnitLength *)centimeters;
+ (NSUnitLength *)millimeters;
+ (NSUnitLength *)micrometers;
+ (NSUnitLength *)nanometers;
+ (NSUnitLength *)picometers;
+ (NSUnitLength *)inches;
+ (NSUnitLength *)feet;
+ (NSUnitLength *)yards;
+ (NSUnitLength *)miles;
+ (NSUnitLength *)scandinavianMiles;
+ (NSUnitLength *)lightyears;
+ (NSUnitLength *)nauticalMiles;
+ (NSUnitLength *)fathoms;
+ (NSUnitLength *)furlongs;
+ (NSUnitLength *)astronomicalUnits;
+ (NSUnitLength *)parsecs;
@end

@interface NSUnitMass : NSDimension
+ (NSUnitMass *)kilograms;
+ (NSUnitMass *)grams;
+ (NSUnitMass *)decigrams;
+ (NSUnitMass *)centigrams;
+ (NSUnitMass *)milligrams;
+ (NSUnitMass *)micrograms;
+ (NSUnitMass *)nanograms;
+ (NSUnitMass *)picograms;
+ (NSUnitMass *)ounces;
+ (NSUnitMass *)poundsMass;
+ (NSUnitMass *)stones;
+ (NSUnitMass *)metricTons;
+ (NSUnitMass *)shortTons;
+ (NSUnitMass *)carats;
+ (NSUnitMass *)ouncesTroy;
+ (NSUnitMass *)slugs;
@end

@interface NSUnitDuration : NSDimension
+ (NSUnitDuration *)seconds;
+ (NSUnitDuration *)milliseconds;
+ (NSUnitDuration *)microseconds;
+ (NSUnitDuration *)nanoseconds;
+ (NSUnitDuration *)picoseconds;
+ (NSUnitDuration *)minutes;
+ (NSUnitDuration *)hours;
@end

@interface NSUnitSpeed : NSDimension
+ (NSUnitSpeed *)metersPerSecond;
+ (NSUnitSpeed *)kilometersPerHour;
+ (NSUnitSpeed *)milesPerHour;
+ (NSUnitSpeed *)knots;
@end

@interface NSUnitAngle : NSDimension
+ (NSUnitAngle *)degrees;
+ (NSUnitAngle *)arcMinutes;
+ (NSUnitAngle *)arcSeconds;
+ (NSUnitAngle *)radians;
+ (NSUnitAngle *)gradians;
+ (NSUnitAngle *)revolutions;
@end

@interface NSUnitArea : NSDimension
+ (NSUnitArea *)squareMegameters;
+ (NSUnitArea *)squareKilometers;
+ (NSUnitArea *)squareMeters;
+ (NSUnitArea *)squareCentimeters;
+ (NSUnitArea *)squareMillimeters;
+ (NSUnitArea *)squareInches;
+ (NSUnitArea *)squareFeet;
+ (NSUnitArea *)squareYards;
+ (NSUnitArea *)squareMiles;
+ (NSUnitArea *)acres;
+ (NSUnitArea *)ares;
+ (NSUnitArea *)hectares;
@end

@interface NSUnitVolume : NSDimension
+ (NSUnitVolume *)megaliters;
+ (NSUnitVolume *)kiloliters;
+ (NSUnitVolume *)liters;
+ (NSUnitVolume *)deciliters;
+ (NSUnitVolume *)centiliters;
+ (NSUnitVolume *)milliliters;
+ (NSUnitVolume *)cubicKilometers;
+ (NSUnitVolume *)cubicMeters;
+ (NSUnitVolume *)cubicCentimeters;
+ (NSUnitVolume *)cubicMillimeters;
+ (NSUnitVolume *)cubicInches;
+ (NSUnitVolume *)cubicFeet;
+ (NSUnitVolume *)cubicYards;
+ (NSUnitVolume *)teaspoons;
+ (NSUnitVolume *)tablespoons;
+ (NSUnitVolume *)fluidOunces;
+ (NSUnitVolume *)cups;
+ (NSUnitVolume *)pints;
+ (NSUnitVolume *)quarts;
+ (NSUnitVolume *)gallons;
@end

@interface NSUnitEnergy : NSDimension
+ (NSUnitEnergy *)kilojoules;
+ (NSUnitEnergy *)joules;
+ (NSUnitEnergy *)kilocalories;
+ (NSUnitEnergy *)calories;
+ (NSUnitEnergy *)kilowattHours;
@end

@interface NSUnitTemperature : NSDimension
+ (NSUnitTemperature *)kelvin;
+ (NSUnitTemperature *)celsius;
+ (NSUnitTemperature *)fahrenheit;
@end

@interface NSMeasurement : NSObject <NSCopying> {
    NSUnit *_unit;
    double _doubleValue;
}
@property (readonly, copy) NSUnit *unit;
@property (readonly) double doubleValue;
- (instancetype)initWithDoubleValue:(double)doubleValue unit:(NSUnit *)unit;
- (BOOL)canBeConvertedToUnit:(NSUnit *)unit;
- (NSMeasurement *)measurementByConvertingToUnit:(NSUnit *)unit;
- (NSMeasurement *)measurementByAddingMeasurement:(NSMeasurement *)measurement;
- (NSMeasurement *)measurementBySubtractingMeasurement:(NSMeasurement *)measurement;
@end


NS_ASSUME_NONNULL_END

#endif /* NSMeasurement_h */
