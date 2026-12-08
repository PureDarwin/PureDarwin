/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/* NSTimeZone is the class CF stamps on its CFTimeZone instances, so the two
 * are toll-free. The zoneinfo handling stays in CFTimeZone. */

#import <Foundation/NSTimeZone.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSLocale.h>
#include <CoreFoundation/CFTimeZone.h>
#include <CoreFoundation/ForFoundationOnly.h>
#include <dispatch/dispatch.h>

// CFAutorelease crashes on NULL, which CF answers for a missing value
static CFTypeRef _ar(CFTypeRef object) {
    return object != NULL ? CFAutorelease(object) : NULL;
}

extern Boolean _CFIsObjC(CFTypeID typeID, void *obj);

NSString *const NSSystemTimeZoneDidChangeNotification = @"NSSystemTimeZoneDidChangeNotification";

/* What +alloc hands back for NSTimeZone itself, the init methods return CF's instance instead. */
@interface __NSPlaceholderTimeZone : NSTimeZone
@end

@implementation __NSPlaceholderTimeZone
- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }
@end

/* +localTimeZone: forwards to whatever the system zone is at the time of each call. */
@interface __NSLocalTimeZone : NSTimeZone
@end

static CFTimeZoneRef _cfZone(NSTimeZone *zone) {
    if (_CFIsObjC(CFTimeZoneGetTypeID(), (void *)zone)) {
        return (CFTimeZoneRef)_ar(CFTimeZoneCopySystem());
    }
    return (CFTimeZoneRef)zone;
}

#define CFZ _cfZone(self)

@implementation NSTimeZone

+ (instancetype)allocWithZone:(NSZone *)zone {
    static __NSPlaceholderTimeZone *placeholder;
    static dispatch_once_t once;

    if (self != [NSTimeZone class]) {
        return [super allocWithZone:zone];
    }
    dispatch_once(&once, ^{
        placeholder = NSAllocateObject([__NSPlaceholderTimeZone class], 0, NULL);
    });
    return (id)placeholder;
}

+ (NSTimeZone *)systemTimeZone {
    return (NSTimeZone *)_ar(CFTimeZoneCopySystem());
}

+ (NSTimeZone *)localTimeZone {
    static __NSLocalTimeZone *local;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        local = NSAllocateObject([__NSLocalTimeZone class], 0, NULL);
    });
    return (NSTimeZone *)local;
}

+ (NSTimeZone *)defaultTimeZone {
    return (NSTimeZone *)_ar(CFTimeZoneCopyDefault());
}

+ (void)setDefaultTimeZone:(NSTimeZone *)timeZone {
    CFTimeZoneSetDefault(timeZone != nil ? _cfZone(timeZone) : NULL);
}

+ (void)resetSystemTimeZone {
    CFTimeZoneResetSystem();
}

+ (NSTimeZone *)timeZoneWithName:(NSString *)name {
    if (name == nil) {
        return nil;
    }
    return (NSTimeZone *)_ar(CFTimeZoneCreateWithName(kCFAllocatorDefault, (CFStringRef)name, true));
}

+ (NSTimeZone *)timeZoneWithName:(NSString *)name data:(NSData *)data {
    if (name == nil) {
        return nil;
    }
    if (data == nil) {
        return [self timeZoneWithName:name];
    }
    return (NSTimeZone *)_ar(CFTimeZoneCreate(kCFAllocatorDefault, (CFStringRef)name, (CFDataRef)data));
}

+ (NSTimeZone *)timeZoneForSecondsFromGMT:(NSInteger)seconds {
    return (NSTimeZone *)_ar(CFTimeZoneCreateWithTimeIntervalFromGMT(kCFAllocatorDefault, (CFTimeInterval)seconds));
}

+ (NSTimeZone *)timeZoneWithAbbreviation:(NSString *)abbreviation {
    CFDictionaryRef abbreviations = CFTimeZoneCopyAbbreviationDictionary();
    NSTimeZone *result = nil;

    if (abbreviations != NULL && abbreviation != nil) {
        CFStringRef name = CFDictionaryGetValue(abbreviations, (CFStringRef)abbreviation);

        if (name != NULL) {
            result = [self timeZoneWithName:(NSString *)name];
        }
    }
    if (abbreviations != NULL) {
        CFRelease(abbreviations);
    }
    return result;
}

+ (NSArray *)knownTimeZoneNames {
    CFArrayRef names = CFTimeZoneCopyKnownNames();

    return (names != NULL) ? (id)_ar(names) : [NSArray array];
}

+ (NSDictionary *)abbreviationDictionary {
    return (NSDictionary *)_ar(CFTimeZoneCopyAbbreviationDictionary());
}

+ (void)setAbbreviationDictionary:(NSDictionary *)dictionary {
    CFTimeZoneSetAbbreviationDictionary((CFDictionaryRef)dictionary);
}

// the installed database carries no version stamp
+ (NSString *)timeZoneDataVersion {
    return @"unknown";
}

- (instancetype)initWithName:(NSString *)name {
    return (id)CFTimeZoneCreateWithName(kCFAllocatorDefault, (CFStringRef)name, true);
}

- (instancetype)initWithName:(NSString *)name data:(NSData *)data {
    if (data == nil) {
        return [self initWithName:name];
    }
    return (id)CFTimeZoneCreate(kCFAllocatorDefault, (CFStringRef)name, (CFDataRef)data);
}

- (NSString *)name {
    return (NSString *)CFTimeZoneGetName(CFZ);
}

- (NSData *)data {
    return (NSData *)CFTimeZoneGetData(CFZ);
}

- (NSString *)abbreviation {
    return [self abbreviationForDate:[NSDate date]];
}

- (NSString *)abbreviationForDate:(NSDate *)date {
    CFStringRef abbreviation = CFTimeZoneCopyAbbreviation(CFZ, (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]);

    return (abbreviation != NULL) ? (id)_ar(abbreviation) : nil;
}

- (NSInteger)secondsFromGMT {
    return [self secondsFromGMTForDate:[NSDate date]];
}

- (NSInteger)secondsFromGMTForDate:(NSDate *)date {
    return (NSInteger)CFTimeZoneGetSecondsFromGMT(CFZ, (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]);
}

- (BOOL)isDaylightSavingTime {
    return [self isDaylightSavingTimeForDate:[NSDate date]];
}

- (BOOL)isDaylightSavingTimeForDate:(NSDate *)date {
    return CFTimeZoneIsDaylightSavingTime(CFZ, (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]) ? YES : NO;
}

- (NSTimeInterval)daylightSavingTimeOffset {
    return [self daylightSavingTimeOffsetForDate:[NSDate date]];
}

- (NSTimeInterval)daylightSavingTimeOffsetForDate:(NSDate *)date {
    return (NSTimeInterval)CFTimeZoneGetDaylightSavingTimeOffset(CFZ, (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]);
}

- (NSDate *)nextDaylightSavingTimeTransition {
    return [self nextDaylightSavingTimeTransitionAfterDate:[NSDate date]];
}

// CF answers 0 when the zone has no later transition
- (NSDate *)nextDaylightSavingTimeTransitionAfterDate:(NSDate *)date {
    CFAbsoluteTime next = CFTimeZoneGetNextDaylightSavingTimeTransition(CFZ, (CFAbsoluteTime)[date timeIntervalSinceReferenceDate]);

    return next != 0 ? [NSDate dateWithTimeIntervalSinceReferenceDate:(NSTimeInterval)next] : nil;
}

- (NSString *)localizedName:(NSTimeZoneNameStyle)style locale:(NSLocale *)locale {
    CFStringRef name = CFTimeZoneCopyLocalizedName(CFZ, (CFTimeZoneNameStyle)style, (CFLocaleRef)locale);

    return (name != NULL) ? (id)_ar(name) : nil;
}

// the CF zone itself, for the local zone the system zone of the moment
- (id)_snapshot {
    return (id)CFZ;
}

- (BOOL)isEqualToTimeZone:(NSTimeZone *)timeZone {
    if (timeZone == self) {
        return YES;
    }
    if (timeZone == nil) {
        return NO;
    }
    return [[self name] isEqualToString:[timeZone name]];
}

- (BOOL)isEqual:(id)other {
    if (other == self) {
        return YES;
    }
    if (![other isKindOfClass:[NSTimeZone class]] || [self class] == [__NSLocalTimeZone class]
        || [other class] == [__NSLocalTimeZone class]) {
        return NO;
    }
    return [self isEqualToTimeZone:other];
}

- (NSUInteger)hash {
    return [[self name] hash];
}

- (NSString *)description {
    return [NSString stringWithFormat:@"%@ (%@) offset %ld%@", [self name], [self abbreviation],
            (long)[self secondsFromGMT], [self isDaylightSavingTime] ? @" (Daylight)" : @""];
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

// keyed archives carry the zone name under NS.name and its data under NS.data
- (void)encodeWithCoder:(NSCoder *)coder {
    if ([coder allowsKeyedCoding]) {
        [coder encodeObject:[self name] forKey:@"NS.name"];
        [coder encodeObject:[self data] forKey:@"NS.data"];
    }
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    NSString *name = [coder decodeObjectForKey:@"NS.name"];
    NSData *data = [coder decodeObjectForKey:@"NS.data"];

    return [self initWithName:name data:data];
}

// CF owns the count of the objects CF made, NSObject's would let CFRelease free them under a retainer
- (id)retain {
    if (_CFIsObjC(CFTimeZoneGetTypeID(), (void *)self)) {
        return [super retain];
    }
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (_CFIsObjC(CFTimeZoneGetTypeID(), (void *)self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (_CFIsObjC(CFTimeZoneGetTypeID(), (void *)self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (_CFIsObjC(CFTimeZoneGetTypeID(), (void *)self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (_CFIsObjC(CFTimeZoneGetTypeID(), (void *)self)) {
        return [super retainCount];
    }
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}

@end

@implementation __NSLocalTimeZone

- (id)retain { return self; }
- (oneway void)release {}
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }

- (NSUInteger)hash {
    return (NSUInteger)(uintptr_t)self;
}

- (NSString *)description {
    return [NSString stringWithFormat:@"Local Time Zone (%@)", [super description]];
}

// a keyed archive of the local zone holds no fields, it decodes to the local zone again
- (void)encodeWithCoder:(NSCoder *)coder {
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    return (id)[NSTimeZone localTimeZone];
}

- (Class)classForCoder {
    return [__NSLocalTimeZone class];
}

@end

#if DEPLOYMENT_RUNTIME_OBJC
__attribute__((constructor))
static void __NSCFTimeZoneBridgeInit(void) {
    _CFRuntimeBridgeClasses(CFTimeZoneGetTypeID(), "NSTimeZone");
}
#endif
