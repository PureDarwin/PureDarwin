/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSUserDefaults.h>
#import <Foundation/NSData.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSKeyedArchiver.h>
#import <Foundation/NSString.h>
#import <Foundation/NSProcessInfo.h>
#include <CoreFoundation/CFPreferences.h>
#include <CoreFoundation/CFNumber.h>
#include <CoreFoundation/CFPropertyList.h>

/* Backed by CFPreferences for the current application; -registerDefaults keeps
 * its own volatile layer, consulted only when CFPreferences has no value. */

NSString * const NSUserDefaultsDidChangeNotification = @"NSUserDefaultsDidChangeNotification";

NSString * const NSGlobalDomain = @"NSGlobalDomain";
NSString * const NSArgumentDomain = @"NSArgumentDomain";
NSString * const NSRegistrationDomain = @"NSRegistrationDomain";

/* A domain name is a CFPreferences application ID. NSGlobalDomain is the
 * cross-application domain, which CF spells kCFPreferencesAnyApplication. */
static CFStringRef _applicationIDForDomain(NSString *domainName) {
    if (domainName == nil || [domainName isEqualToString:NSGlobalDomain]) {
        return kCFPreferencesAnyApplication;
    }
    return (CFStringRef)domainName;
}

@implementation NSUserDefaults {
    NSMutableDictionary *_registered;
    NSMutableDictionary *_volatile;
    CFStringRef _applicationID;
}

+ (NSUserDefaults *)standardUserDefaults {
    static NSUserDefaults *shared = nil;
    if (shared == nil) {
        shared = [[self alloc] init];
    }
    return shared;
}

+ (void)resetStandardUserDefaults {
    CFPreferencesAppSynchronize(kCFPreferencesCurrentApplication);
}

- (instancetype)init {
    self = [super init];
    if (self != nil) {
        // Retained: this object outlives the pool these are created in.
        _registered = [[NSMutableDictionary alloc] initWithCapacity:0];
        _volatile = [[NSMutableDictionary alloc] initWithCapacity:0];
        _applicationID = kCFPreferencesCurrentApplication;
        [_volatile setObject:[NSUserDefaults _argumentDomain] forKey:NSArgumentDomain];
    }
    return self;
}

// "-key value" pairs on the command line, which win over every other domain
+ (NSDictionary *)_argumentDomain {
    NSArray *arguments = [[NSProcessInfo processInfo] arguments];
    NSMutableDictionary *domain = [NSMutableDictionary dictionary];
    NSUInteger i, count = [arguments count];

    for (i = 1; i + 1 < count; i++) {
        NSString *key = [arguments objectAtIndex:i];

        if ([key length] > 1 && [key characterAtIndex:0] == '-' && [key characterAtIndex:1] != '-') {
            [domain setObject:[arguments objectAtIndex:i + 1] forKey:[key substringFromIndex:1]];
            i++;
        }
    }
    return domain;
}

// a suite is its own CFPreferences application id, nil means the current application
- (instancetype)initWithSuiteName:(NSString *)suiteName {
    self = [self init];
    if (self != nil && suiteName != nil)
        _applicationID = (CFStringRef)[suiteName copy];
    return self;
}

- (id)objectForKey:(NSString *)key {
    id argument = [[_volatile objectForKey:NSArgumentDomain] objectForKey:key];

    if (argument != nil)
        return argument;
    CFPropertyListRef value = CFPreferencesCopyAppValue((CFStringRef)key,
                                                        _applicationID);
    if (value != NULL) {
        // CFPreferencesCopyAppValue returns +1; -objectForKey: must not.
        return [(id)value autorelease];
    }
    return [_registered objectForKey:key];
}

- (void)setObject:(id)value forKey:(NSString *)key {
    CFPreferencesSetAppValue((CFStringRef)key, (__bridge CFPropertyListRef)value,
                             _applicationID);
}

- (void)removeObjectForKey:(NSString *)key {
    CFPreferencesSetAppValue((CFStringRef)key, NULL, _applicationID);
}

- (NSString *)stringForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value isKindOfClass:[NSString class]] ? value : nil;
}

- (NSArray *)arrayForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value isKindOfClass:[NSArray class]] ? value : nil;
}

- (NSDictionary *)dictionaryForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value isKindOfClass:[NSDictionary class]] ? value : nil;
}

- (NSData *)dataForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value isKindOfClass:[NSData class]] ? value : nil;
}

- (NSArray *)stringArrayForKey:(NSString *)key {
    id value = [self objectForKey:key];
    if (![value isKindOfClass:[NSArray class]])
        return nil;
    for (id item in value)
        if (![item isKindOfClass:[NSString class]])
            return nil;
    return value;
}

// a URL is stored as a string, a file URL as its path relative to home when it has one
- (NSURL *)URLForKey:(NSString *)key {
    id value = [self objectForKey:key];
    if ([value isKindOfClass:[NSURL class]])
        return value;
    if ([value isKindOfClass:[NSData class]]) {
        id url = nil;
        @try { url = [NSKeyedUnarchiver unarchiveObjectWithData:value]; } @catch (id e) {}
        return [url isKindOfClass:[NSURL class]] ? url : nil;
    }
    if (![value isKindOfClass:[NSString class]])
        return nil;
    NSString *s = [value stringByExpandingTildeInPath];
    return [value hasPrefix:@"~"] || [value hasPrefix:@"/"] ? [NSURL fileURLWithPath:s] : [NSURL URLWithString:value];
}

- (void)setURL:(NSURL *)url forKey:(NSString *)key {
    if (url == nil)
        [self removeObjectForKey:key];
    else
        [self setObject:[url isFileURL] ? [url path] : [url absoluteString] forKey:key];
}

// no managed preferences exist here, so nothing is forced
- (BOOL)objectIsForcedForKey:(NSString *)key {
    return NO;
}

- (BOOL)objectIsForcedForKey:(NSString *)key inDomain:(NSString *)domain {
    return NO;
}

- (void)addSuiteNamed:(NSString *)suiteName {
}

- (void)removeSuiteNamed:(NSString *)suiteName {
}

- (NSInteger)integerForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value respondsToSelector:@selector(integerValue)] ? [value integerValue] : 0;
}

- (float)floatForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value respondsToSelector:@selector(floatValue)] ? [value floatValue] : 0;
}

- (double)doubleForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value respondsToSelector:@selector(doubleValue)] ? [value doubleValue] : 0;
}

- (BOOL)boolForKey:(NSString *)key {
    id value = [self objectForKey:key];
    return [value respondsToSelector:@selector(boolValue)] ? [value boolValue] : NO;
}

- (void)setInteger:(NSInteger)value forKey:(NSString *)key {
    [self setObject:[NSNumber numberWithLongLong:(long long)value] forKey:key];
}

- (void)setFloat:(float)value forKey:(NSString *)key {
    [self setObject:[NSNumber numberWithDouble:(double)value] forKey:key];
}

- (void)setDouble:(double)value forKey:(NSString *)key {
    [self setObject:[NSNumber numberWithDouble:value] forKey:key];
}

- (void)setBool:(BOOL)value forKey:(NSString *)key {
    [self setObject:[NSNumber numberWithBool:value] forKey:key];
}

- (void)registerDefaults:(NSDictionary *)defaults {
    [_registered addEntriesFromDictionary:defaults];
}

- (BOOL)synchronize {
    return CFPreferencesAppSynchronize(_applicationID) ? YES : NO;
}

- (NSDictionary *)persistentDomainForName:(NSString *)domainName {
    CFStringRef appID = _applicationIDForDomain(domainName);
    CFArrayRef keys = CFPreferencesCopyKeyList(appID, kCFPreferencesCurrentUser,
                                               kCFPreferencesAnyHost);
    if (keys == NULL) {
        return nil;
    }

    NSMutableDictionary *domain = [NSMutableDictionary dictionaryWithCapacity:0];
    CFIndex count = CFArrayGetCount(keys);

    for (CFIndex i = 0; i < count; i++) {
        CFStringRef key = CFArrayGetValueAtIndex(keys, i);
        CFPropertyListRef value = CFPreferencesCopyValue(key, appID,
                                                         kCFPreferencesCurrentUser,
                                                         kCFPreferencesAnyHost);
        if (value != NULL) {
            [domain setObject:(id)value forKey:(NSString *)key];
            CFRelease(value);
        }
    }
    CFRelease(keys);
    return domain;
}

- (void)setPersistentDomain:(NSDictionary *)domain forName:(NSString *)domainName {
    [self removePersistentDomainForName:domainName];

    CFStringRef appID = _applicationIDForDomain(domainName);

    for (NSString *key in [domain allKeys]) {
        CFPreferencesSetValue((CFStringRef)key,
                              (CFPropertyListRef)[domain objectForKey:key],
                              appID, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    }
    CFPreferencesSynchronize(appID, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
}

- (void)removePersistentDomainForName:(NSString *)domainName {
    CFStringRef appID = _applicationIDForDomain(domainName);
    CFArrayRef keys = CFPreferencesCopyKeyList(appID, kCFPreferencesCurrentUser,
                                               kCFPreferencesAnyHost);
    if (keys == NULL) {
        return;
    }

    CFIndex count = CFArrayGetCount(keys);

    for (CFIndex i = 0; i < count; i++) {
        CFPreferencesSetValue(CFArrayGetValueAtIndex(keys, i), NULL, appID,
                              kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    }
    CFRelease(keys);
    CFPreferencesSynchronize(appID, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
}

- (NSArray *)persistentDomainNames {
    /* CFPreferences exposes no way to enumerate application IDs, so this
     * reports only the domains this process can name. */
    return [NSArray arrayWithObjects:NSGlobalDomain, nil];
}

- (NSDictionary *)volatileDomainForName:(NSString *)domainName {
    if ([domainName isEqualToString:NSRegistrationDomain]) {
        return _registered;
    }
    return [_volatile objectForKey:domainName];
}

- (void)setVolatileDomain:(NSDictionary *)domain forName:(NSString *)domainName {
    if ([domainName isEqualToString:NSRegistrationDomain]) {
        [_registered removeAllObjects];
        [_registered addEntriesFromDictionary:domain];
        return;
    }
    [_volatile setObject:domain forKey:domainName];
}

- (void)removeVolatileDomainForName:(NSString *)domainName {
    if ([domainName isEqualToString:NSRegistrationDomain]) {
        [_registered removeAllObjects];
        return;
    }
    [_volatile removeObjectForKey:domainName];
}

- (NSArray *)volatileDomainNames {
    NSMutableArray *names = [NSMutableArray arrayWithArray:[_volatile allKeys]];
    [names addObject:NSRegistrationDomain];
    return names;
}

/* Search order: registration domain first, then the application domain on top,
 * matching how -objectForKey: resolves a single key. */
- (NSDictionary *)dictionaryRepresentation {
    NSMutableDictionary *result = [NSMutableDictionary dictionaryWithCapacity:0];

    [result addEntriesFromDictionary:_registered];

    NSDictionary *app = [self persistentDomainForName:
        (NSString *)_applicationID];
    if (app != nil) {
        [result addEntriesFromDictionary:app];
    }
    return result;
}

- (id)objectForKey:(NSString *)key inDomain:(NSString *)domainName {
    CFPropertyListRef value = CFPreferencesCopyValue((CFStringRef)key,
                                                     _applicationIDForDomain(domainName),
                                                     kCFPreferencesCurrentUser,
                                                     kCFPreferencesAnyHost);
    return value != NULL ? [(id)value autorelease] : nil;
}

- (void)setObject:(id)value forKey:(NSString *)key inDomain:(NSString *)domainName {
    CFStringRef appID = _applicationIDForDomain(domainName);

    CFPreferencesSetValue((CFStringRef)key, (CFPropertyListRef)value, appID,
                          kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFPreferencesSynchronize(appID, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
}

// key-value coding reads and writes defaults by name, as on macOS, so bindings and valueForKey: see them
- (id)valueForKey:(NSString *)key {
    return [self objectForKey:key];
}

- (void)setValue:(id)value forKey:(NSString *)key {
    if (value)
        [self setObject:value forKey:key];
    else
        [self removeObjectForKey:key];
}

@end
