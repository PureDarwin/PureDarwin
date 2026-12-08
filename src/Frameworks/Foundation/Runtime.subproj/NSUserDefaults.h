/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSUserDefaults_h
#define NSUserDefaults_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSString.h>

@class NSData, NSURL;

NS_ASSUME_NONNULL_BEGIN


FOUNDATION_EXPORT NSString * const NSUserDefaultsDidChangeNotification;

FOUNDATION_EXPORT NSString * const NSGlobalDomain;
FOUNDATION_EXPORT NSString * const NSArgumentDomain;
FOUNDATION_EXPORT NSString * const NSRegistrationDomain;

@class NSURL;

@interface NSUserDefaults : NSObject

+ (NSUserDefaults *)standardUserDefaults;
- (instancetype)initWithSuiteName:(NSString *)suiteName;
+ (void)resetStandardUserDefaults;

- (nullable id)objectForKey:(NSString *)key NS_SWIFT_NAME(object(forKey:));
- (void)setObject:(nullable id)value forKey:(NSString *)key NS_SWIFT_NAME(set(_:forKey:));
- (void)removeObjectForKey:(NSString *)key NS_SWIFT_NAME(removeObject(forKey:));

- (nullable NSString *)stringForKey:(NSString *)key NS_SWIFT_NAME(string(forKey:));
- (nullable NSArray *)arrayForKey:(NSString *)key NS_SWIFT_NAME(array(forKey:));
- (nullable NSDictionary *)dictionaryForKey:(NSString *)key NS_SWIFT_NAME(dictionary(forKey:));
- (nullable NSData *)dataForKey:(NSString *)key NS_SWIFT_NAME(data(forKey:));
- (nullable NSArray<NSString *> *)stringArrayForKey:(NSString *)key NS_SWIFT_NAME(stringArray(forKey:));
- (nullable NSURL *)URLForKey:(NSString *)key NS_SWIFT_NAME(url(forKey:));
- (void)setURL:(NSURL *)url forKey:(NSString *)key NS_SWIFT_NAME(set(_:forKey:));
- (BOOL)objectIsForcedForKey:(NSString *)key;
- (BOOL)objectIsForcedForKey:(NSString *)key inDomain:(NSString *)domain;
- (void)addSuiteNamed:(NSString *)suiteName;
- (void)removeSuiteNamed:(NSString *)suiteName;
- (NSInteger)integerForKey:(NSString *)key NS_SWIFT_NAME(integer(forKey:));
- (float)floatForKey:(NSString *)key NS_SWIFT_NAME(float(forKey:));
- (double)doubleForKey:(NSString *)key NS_SWIFT_NAME(double(forKey:));
- (BOOL)boolForKey:(NSString *)key NS_SWIFT_NAME(bool(forKey:));

- (void)setInteger:(NSInteger)value forKey:(NSString *)key NS_SWIFT_NAME(set(_:forKey:));
- (void)setFloat:(float)value forKey:(NSString *)key NS_SWIFT_NAME(set(_:forKey:));
- (void)setDouble:(double)value forKey:(NSString *)key NS_SWIFT_NAME(set(_:forKey:));
- (void)setBool:(BOOL)value forKey:(NSString *)key NS_SWIFT_NAME(set(_:forKey:));

- (void)registerDefaults:(NSDictionary *)defaults NS_SWIFT_NAME(register(defaults:));
- (BOOL)synchronize;

- (NSDictionary *)persistentDomainForName:(NSString *)domainName;
- (void)setPersistentDomain:(NSDictionary *)domain forName:(NSString *)domainName;
- (void)removePersistentDomainForName:(NSString *)domainName;
- (NSArray *)persistentDomainNames;

- (NSDictionary *)volatileDomainForName:(NSString *)domainName;
- (void)setVolatileDomain:(NSDictionary *)domain forName:(NSString *)domainName;
- (void)removeVolatileDomainForName:(NSString *)domainName;
- (NSArray *)volatileDomainNames;

- (NSDictionary *)dictionaryRepresentation;

- (nullable id)objectForKey:(NSString *)key inDomain:(NSString *)domainName;
- (void)setObject:(id)value forKey:(NSString *)key inDomain:(NSString *)domainName;

@end


NS_ASSUME_NONNULL_END

#endif /* NSUserDefaults_h */
