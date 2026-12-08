// FoundationAdditions.m - Foundation functions and classes stock macOS programs (plutil) link that PD's Foundation lacks
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>
#include <stdlib.h>
#include <time.h>

// a C array of count object pointers, zeroed, and its release
id *NSAllocateObjectArray(NSUInteger count) {
	return (id *)calloc(count ? count : 1, sizeof(id));
}

void NSFreeObjectArray(id *array) {
	free(array);
}

// ISO 8601 dates in UTC, the internet date and time form only (2026-11-29T14:03:34Z)
@interface NSISO8601DateFormatter : NSFormatter {
	NSUInteger _formatOptions;
	NSTimeZone *_timeZone;
}
@property NSUInteger formatOptions;
@property(copy) NSTimeZone *timeZone;
- (NSString *)stringFromDate:(NSDate *)date;
- (NSDate *)dateFromString:(NSString *)string;
@end

@implementation NSISO8601DateFormatter
@synthesize formatOptions = _formatOptions;
@synthesize timeZone = _timeZone;

- (instancetype)init {
	if ((self = [super init]) != nil)
		_timeZone = [[NSTimeZone timeZoneForSecondsFromGMT:0] retain];
	return self;
}

- (void)dealloc {
	[_timeZone release];
	[super dealloc];
}

- (NSString *)stringFromDate:(NSDate *)date {
	time_t t = (time_t)[date timeIntervalSince1970];
	struct tm tm;
	char buf[32];
	gmtime_r(&t, &tm);
	strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
	return [NSString stringWithUTF8String:buf];
}

- (NSDate *)dateFromString:(NSString *)string {
	struct tm tm = {0};
	const char *s = [string UTF8String];
	if (s == NULL || strptime(s, "%Y-%m-%dT%H:%M:%SZ", &tm) == NULL)
		return nil;
	return [NSDate dateWithTimeIntervalSince1970:(NSTimeInterval)timegm(&tm)];
}

- (NSString *)stringForObjectValue:(id)object {
	return [object isKindOfClass:[NSDate class]] ? [self stringFromDate:object] : nil;
}

+ (NSString *)stringFromDate:(NSDate *)date timeZone:(NSTimeZone *)timeZone formatOptions:(NSUInteger)formatOptions {
	NSISO8601DateFormatter *f = [[[self alloc] init] autorelease];
	return [f stringFromDate:date];
}
@end

// error, transformer and key-value store names apps bind as data
NSString *const NSMultipleUnderlyingErrorsKey = @"NSMultipleUnderlyingErrorsKey";
NSString *const NSSecureUnarchiveFromDataTransformerName = @"NSSecureUnarchiveFromDataTransformer";
NSString *const NSUbiquitousKeyValueStoreDidChangeExternallyNotification = @"NSUbiquitousKeyValueStoreDidChangeExternallyNotification";
NSString *const NSUbiquitousKeyValueStoreChangedKeysKey = @"NSUbiquitousKeyValueStoreChangedKeysKey";

// no iCloud on PD: a key-value store that lives in memory for the process
@interface NSUbiquitousKeyValueStore : NSObject {
	NSMutableDictionary *_values;
}
@end

@implementation NSUbiquitousKeyValueStore

+ (NSUbiquitousKeyValueStore *)defaultStore {
	static NSUbiquitousKeyValueStore *store;
	@synchronized(self) {
		if (store == nil)
			store = [[NSUbiquitousKeyValueStore alloc] init];
	}
	return store;
}

- (instancetype)init {
	if ((self = [super init]))
		_values = [[NSMutableDictionary alloc] init];
	return self;
}

- (id)objectForKey:(NSString *)key { return [_values objectForKey:key]; }
- (void)setObject:(id)object forKey:(NSString *)key { if (object) [_values setObject:object forKey:key]; else [_values removeObjectForKey:key]; }
- (void)removeObjectForKey:(NSString *)key { [_values removeObjectForKey:key]; }
- (NSString *)stringForKey:(NSString *)key { id v = [_values objectForKey:key]; return [v isKindOfClass:[NSString class]] ? v : nil; }
- (NSArray *)arrayForKey:(NSString *)key { id v = [_values objectForKey:key]; return [v isKindOfClass:[NSArray class]] ? v : nil; }
- (NSDictionary *)dictionaryForKey:(NSString *)key { id v = [_values objectForKey:key]; return [v isKindOfClass:[NSDictionary class]] ? v : nil; }
- (NSData *)dataForKey:(NSString *)key { id v = [_values objectForKey:key]; return [v isKindOfClass:[NSData class]] ? v : nil; }
- (long long)longLongForKey:(NSString *)key { return [[_values objectForKey:key] longLongValue]; }
- (double)doubleForKey:(NSString *)key { return [[_values objectForKey:key] doubleValue]; }
- (BOOL)boolForKey:(NSString *)key { return [[_values objectForKey:key] boolValue]; }
- (void)setString:(NSString *)v forKey:(NSString *)key { [self setObject:v forKey:key]; }
- (void)setArray:(NSArray *)v forKey:(NSString *)key { [self setObject:v forKey:key]; }
- (void)setDictionary:(NSDictionary *)v forKey:(NSString *)key { [self setObject:v forKey:key]; }
- (void)setData:(NSData *)v forKey:(NSString *)key { [self setObject:v forKey:key]; }
- (void)setLongLong:(long long)v forKey:(NSString *)key { [self setObject:[NSNumber numberWithLongLong:v] forKey:key]; }
- (void)setDouble:(double)v forKey:(NSString *)key { [self setObject:[NSNumber numberWithDouble:v] forKey:key]; }
- (void)setBool:(BOOL)v forKey:(NSString *)key { [self setObject:[NSNumber numberWithBool:v] forKey:key]; }
- (NSDictionary *)dictionaryRepresentation { return [[_values copy] autorelease]; }
- (BOOL)synchronize { return YES; }

@end

// the entry point of an app extension: no extension host on PD, so it only runs its main run loop
int NSExtensionMain(int argc, char *argv[]) {
	(void)argc;
	(void)argv;
	[[NSRunLoop currentRunLoop] run];
	return 0;
}
