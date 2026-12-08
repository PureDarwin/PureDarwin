/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSTimeZone_h
#define NSTimeZone_h

#import <Foundation/NSObject.h>
#import <Foundation/NSDate.h>

@class NSString, NSArray, NSData, NSDictionary, NSLocale;

NS_ASSUME_NONNULL_BEGIN


typedef NS_ENUM(NSInteger, NSTimeZoneNameStyle) {
    NSTimeZoneNameStyleStandard,
    NSTimeZoneNameStyleShortStandard,
    NSTimeZoneNameStyleDaylightSaving,
    NSTimeZoneNameStyleShortDaylightSaving,
    NSTimeZoneNameStyleGeneric,
    NSTimeZoneNameStyleShortGeneric
};

/* Toll-free with CFTimeZone. */
@interface NSTimeZone : NSObject <NSCopying, NSSecureCoding>

+ (NSTimeZone *)systemTimeZone;
+ (NSTimeZone *)localTimeZone;
+ (NSTimeZone *)defaultTimeZone;
+ (void)setDefaultTimeZone:(NSTimeZone *)timeZone;
+ (void)resetSystemTimeZone;

+ (nullable NSTimeZone *)timeZoneWithName:(NSString *)name;
+ (nullable NSTimeZone *)timeZoneWithName:(NSString *)name data:(NSData *)data;
+ (NSTimeZone *)timeZoneForSecondsFromGMT:(NSInteger)seconds;
+ (NSTimeZone *)timeZoneWithAbbreviation:(NSString *)abbreviation;

+ (NSArray *)knownTimeZoneNames;
+ (NSDictionary *)abbreviationDictionary;
+ (void)setAbbreviationDictionary:(NSDictionary *)dictionary;
+ (NSString *)timeZoneDataVersion;

- (nullable instancetype)initWithName:(NSString *)name;
- (nullable instancetype)initWithName:(NSString *)name data:(NSData *)data;

@property (readonly, copy) NSString *name;
@property (readonly, copy) NSData *data;

- (NSInteger)secondsFromGMT;
- (NSInteger)secondsFromGMTForDate:(NSDate *)date;
- (NSString *)abbreviation;
- (NSString *)abbreviationForDate:(NSDate *)date;
- (BOOL)isDaylightSavingTime;
- (BOOL)isDaylightSavingTimeForDate:(NSDate *)date;
- (NSTimeInterval)daylightSavingTimeOffset;
- (NSTimeInterval)daylightSavingTimeOffsetForDate:(NSDate *)date;
- (NSDate *)nextDaylightSavingTimeTransition;
- (NSDate *)nextDaylightSavingTimeTransitionAfterDate:(NSDate *)date;
- (NSString *)localizedName:(NSTimeZoneNameStyle)style locale:(NSLocale *)locale;
- (BOOL)isEqualToTimeZone:(NSTimeZone *)timeZone;

@end

FOUNDATION_EXPORT NSString *const NSSystemTimeZoneDidChangeNotification;


NS_ASSUME_NONNULL_END

#endif /* NSTimeZone_h */
