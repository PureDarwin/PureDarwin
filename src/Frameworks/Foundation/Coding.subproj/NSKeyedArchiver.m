/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include <objc/runtime.h>
#import <Foundation/NSKeyedArchiver.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCountedSet.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDecimalNumber.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSPropertyListSerialization.h>
#import <Foundation/NSString.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSError.h>
#import <Foundation/NSException.h>
#import <Foundation/FoundationErrors.h>
#import <Foundation/NSIndexSet.h>
#import <Foundation/NSNull.h>
#import <Foundation/NSSet.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSValue.h>
#import <CoreFoundation/CFDictionary.h>
#import <CoreFoundation/CFNumber.h>

// the format NSKeyedUnarchiver reads: every object once in $objects, referred to by index, the root's keys in $top
extern CFTypeRef _CFKeyedArchiverUIDCreate(CFAllocatorRef allocator, uint32_t value);

static char kArchSeqKey;

static id reference(NSUInteger index) {
    return [(id)_CFKeyedArchiverUIDCreate(NULL, (uint32_t)index) autorelease];
}

// the class a value is written as when the archiver knows its contents, nil when the object encodes itself
static NSString *plainName(id object) {
    static NSString *const kinds[][2] = { { @"NSMutableArray", @"NSArray" }, { @"NSMutableDictionary", @"NSDictionary" },
                                          { @"NSMutableSet", @"NSSet" }, { @"NSDate", @"NSDate" }, { @"NSNull", @"NSNull" }, { @"NSURL", @"NSURL" } };

    // it is a set too, but one with counts to write
    if ([object isKindOfClass:[NSCountedSet class]])
        return nil;
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        Class base = NSClassFromString(kinds[i][1]), more = NSClassFromString(kinds[i][0]);

        if (![object isKindOfClass:base])
            continue;
        // an app's own subclass that encodes itself keeps its class
        NSString *name = NSStringFromClass([object class]);
        if (![name hasPrefix:@"NS"] && ![name hasPrefix:@"_"] &&
            [object methodForSelector:@selector(encodeWithCoder:)] != [base instanceMethodForSelector:@selector(encodeWithCoder:)])
            return nil;
        return [object isKindOfClass:more] ? kinds[i][0] : kinds[i][1];
    }
    return nil;
}

static id writeObject(NSKeyedArchiver *archiver, id object, BOOL conditional);

static void requireSecure(NSKeyedArchiver *archiver, id object) {
    Class cls = [object class];

    if (archiver->_requiresSecureCoding && !([cls respondsToSelector:@selector(supportsSecureCoding)] && [cls supportsSecureCoding]))
        [NSException raise:NSInvalidArchiveOperationException format:@"%@ does not support secure coding", cls];
}

static NSMutableArray *writeAll(NSKeyedArchiver *archiver, id objects) {
    NSMutableArray *result = [NSMutableArray array];

    for (id object in objects)
        [result addObject:writeObject(archiver, object, NO)];
    return result;
}

static id writeClass(NSKeyedArchiver *archiver, Class cls, NSString *plain) {
    NSString *name = [archiver classNameForClass:cls] ?: [NSKeyedArchiver classNameForClass:cls];

    if (name == nil)
        name = plain ?: NSStringFromClass(cls);
    id known = [archiver->_classIndexes objectForKey:name];
    if (known != nil)
        return known;
    NSMutableArray *names = [NSMutableArray arrayWithObject:name];
    for (Class above = plain != nil ? class_getSuperclass(NSClassFromString(plain)) : class_getSuperclass(cls); above != Nil; above = class_getSuperclass(above))
        [names addObject:NSStringFromClass(above)];
    NSMutableDictionary *record = [NSMutableDictionary dictionaryWithObjectsAndKeys:name, @"$classname", names, @"$classes", nil];
    NSArray *hints = [cls classFallbacksForKeyedArchiver];
    if ([hints count] > 0)
        [record setObject:hints forKey:@"$classhints"];
    id result = reference([archiver->_objects count]);
    [archiver->_objects addObject:record];
    [archiver->_classIndexes setObject:result forKey:name];
    return result;
}

static id writeObject(NSKeyedArchiver *archiver, id object, BOOL conditional) {
    NSUInteger index;
    const void *found;

    if (object == nil)
        return reference(0);
    // a replacement stands for the object wherever else it is met
    id original = object, replacement = [archiver->_replacements objectForKey:[NSValue valueWithPointer:object]];
    if (replacement != nil)
        object = replacement;
    else if (CFDictionaryGetValueIfPresent(archiver->_indexes, object, &found) == false) {
        object = [object replacementObjectForKeyedArchiver:archiver];
        if (object != nil && [archiver->_delegate respondsToSelector:@selector(archiver:willEncodeObject:)])
            object = [archiver->_delegate archiver:archiver willEncodeObject:object];
        if (object != original) {
            if ([archiver->_delegate respondsToSelector:@selector(archiver:willReplaceObject:withObject:)])
                [archiver->_delegate archiver:archiver willReplaceObject:original withObject:object];
            // both stay alive, the table goes by address
            [archiver->_kept addObject:original];
            [archiver->_replacements setObject:object ?: (id)[NSNull null] forKey:[NSValue valueWithPointer:original]];
        }
    }
    if (object == nil || (object == [NSNull null] && original != object))
        return reference(0);

    BOOL known = CFDictionaryGetValueIfPresent(archiver->_indexes, object, &found);
    if (known)
        index = (NSUInteger)found;
    else {
        index = [archiver->_objects count];
        [archiver->_objects addObject:@"$null"];
        CFDictionarySetValue(archiver->_indexes, object, (const void *)index);
    }
    // a conditional reference stays nil unless the object is also written unconditionally
    if (conditional || [archiver->_written containsIndex:index])
        return reference(index);
    [archiver->_written addIndex:index];

    id record;
    BOOL text = [object isKindOfClass:[NSString class]], data = [object isKindOfClass:[NSData class]];
    if (text || data || ([object isKindOfClass:[NSNumber class]] && ![object isKindOfClass:[NSDecimalNumber class]]))
        record = text ? [NSString stringWithString:object] : data ? [NSData dataWithData:object] : object;
    else {
        NSString *plain = plainName(object);
        NSMutableDictionary *values = [NSMutableDictionary dictionary];

        record = values;
        [archiver->_containers addObject:values];
        if (plain == nil) {
            requireSecure(archiver, object);
            [object encodeWithCoder:archiver];
        } else if ([object isKindOfClass:[NSDictionary class]]) {
            NSArray *keys = [object allKeys];
            NSMutableArray *all = [NSMutableArray array];

            for (id key in keys)
                [all addObject:[object objectForKey:key]];
            [values setObject:writeAll(archiver, keys) forKey:@"NS.keys"];
            [values setObject:writeAll(archiver, all) forKey:@"NS.objects"];
        } else if ([object isKindOfClass:[NSArray class]] || [object isKindOfClass:[NSSet class]])
            [values setObject:writeAll(archiver, object) forKey:@"NS.objects"];
        else if ([object isKindOfClass:[NSDate class]])
            [values setObject:[NSNumber numberWithDouble:[object timeIntervalSinceReferenceDate]] forKey:@"NS.time"];
        else if ([object isKindOfClass:[NSURL class]]) {
            [values setObject:writeObject(archiver, [object baseURL], NO) forKey:@"NS.base"];
            [values setObject:writeObject(archiver, [object relativeString], NO) forKey:@"NS.relative"];
        }
        [archiver->_containers removeLastObject];
        [values setObject:writeClass(archiver, plain ? NSClassFromString(plain) : [object classForKeyedArchiver] ?: [object class], plain) forKey:@"$class"];
    }
    [archiver->_objects replaceObjectAtIndex:index withObject:record];
    if ([archiver->_delegate respondsToSelector:@selector(archiver:didEncodeObject:)])
        [archiver->_delegate archiver:archiver didEncodeObject:object];
    return reference(index);
}

@implementation NSKeyedArchiver

static NSMutableDictionary *classNames;

// the name written for a class, process-wide
+ (void)setClassName:(NSString *)name forClass:(Class)cls {
    @synchronized(self) {
        if (classNames == nil)
            classNames = [NSMutableDictionary new];
        if (name)
            [classNames setObject:name forKey:NSStringFromClass(cls)];
        else
            [classNames removeObjectForKey:NSStringFromClass(cls)];
    }
}

+ (NSString *)classNameForClass:(Class)cls {
    @synchronized(self) {
        return [[[classNames objectForKey:NSStringFromClass(cls)] retain] autorelease];
    }
}

+ (NSData *)archivedDataWithRootObject:(id)object {
    NSKeyedArchiver *archiver = [[self alloc] initRequiringSecureCoding:NO];
    [archiver encodeObject:object forKey:NSKeyedArchiveRootObjectKey];
    NSData *data = [[archiver encodedData] retain];
    [archiver release];
    return [data autorelease];
}

+ (NSData *)archivedDataWithRootObject:(id)object
                 requiringSecureCoding:(BOOL)secure
                                 error:(NSError **)error {
    NSKeyedArchiver *archiver = [[self alloc] initRequiringSecureCoding:secure];
    NSData *data = nil;

    if (error != NULL)
        *error = nil;
    @try {
        [archiver encodeObject:object forKey:NSKeyedArchiveRootObjectKey];
        data = [[archiver encodedData] retain];
    } @catch (NSException *exception) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSCoderInvalidValueError
                                     userInfo:@{ NSLocalizedDescriptionKey : [exception reason] ?: [exception name] }];
    } @finally {
        [archiver release];
    }
    return [data autorelease];
}

+ (BOOL)archiveRootObject:(id)object toFile:(NSString *)path {
    return [[self archivedDataWithRootObject:object] writeToFile:path atomically:YES];
}

- (instancetype)initRequiringSecureCoding:(BOOL)secure {
    if((self = [super init])) {
        _requiresSecureCoding = secure;
        _outputFormat = NSPropertyListBinaryFormat_v1_0;
        _containers = [NSMutableArray new];
        _root = [NSMutableDictionary new];
        [_containers addObject:_root];
        _objects = [[NSMutableArray alloc] initWithObjects:@"$null", nil];
        _indexes = CFDictionaryCreateMutable(NULL, 0, &(CFDictionaryKeyCallBacks){ 0, kCFTypeDictionaryKeyCallBacks.retain, kCFTypeDictionaryKeyCallBacks.release }, NULL);
        _written = [NSMutableIndexSet new];
        _classIndexes = [NSMutableDictionary new];
        _replacements = [NSMutableDictionary new];
        _kept = [NSMutableArray new];
    }
    return self;
}

- (instancetype)init {
    return [self initRequiringSecureCoding:NO];
}

- (instancetype)initForWritingWithMutableData:(NSMutableData *)data {
    if((self = [self initRequiringSecureCoding:NO]))
        _data = [data retain];
    return self;
}

- (void)dealloc {
    [_data release];
    [_containers release];
    [_root release];
    [_objects release];
    if (_indexes != NULL)
        CFRelease(_indexes);
    [_written release];
    [_classIndexes release];
    [_replacements release];
    [_kept release];
    [_names release];
    [_encoded release];
    [super dealloc];
}

// this archiver's names go before the ones set for all
- (void)setClassName:(NSString *)name forClass:(Class)cls {
    if (_names == nil)
        _names = [NSMutableDictionary new];
    if (name != nil)
        [_names setObject:name forKey:NSStringFromClass(cls)];
    else
        [_names removeObjectForKey:NSStringFromClass(cls)];
}

- (NSString *)classNameForClass:(Class)cls {
    return [_names objectForKey:NSStringFromClass(cls)];
}

- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
- (NSPropertyListFormat)outputFormat { return _outputFormat; }
- (void)setOutputFormat:(NSPropertyListFormat)format { _outputFormat = format; }
- (BOOL)requiresSecureCoding { return _requiresSecureCoding; }
- (void)setRequiresSecureCoding:(BOOL)flag { _requiresSecureCoding = flag; }

- (BOOL)allowsKeyedCoding {
    return YES;
}

- (void)encodeObject:(id)object forKey:(NSString *)key {
    if (_encoded != nil)
        [NSException raise:NSInvalidArchiveOperationException format:@"-[%@ encodeObject:forKey:] after finishEncoding", [self class]];
    [[_containers lastObject] setObject:writeObject(self, object, NO) forKey:key];
}

- (void)encodeObject:(id)object {
    id container = [_containers lastObject];
    id host = container != nil ? container : self;
    NSNumber *n = objc_getAssociatedObject(host, &kArchSeqKey);
    NSUInteger idx = n != nil ? [n unsignedIntegerValue] : 0;
    objc_setAssociatedObject(host, &kArchSeqKey, [NSNumber numberWithUnsignedInteger:idx + 1], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [self encodeObject:object forKey:[NSString stringWithFormat:@"$%lu", (unsigned long)idx]];
}

- (void)encodeBool:(BOOL)value forKey:(NSString *)key {
    [[_containers lastObject] setObject:[NSNumber numberWithBool:value] forKey:key];
}

- (void)encodeInt:(int)value forKey:(NSString *)key {
    [[_containers lastObject] setObject:[NSNumber numberWithInt:value] forKey:key];
}

- (void)encodeInt32:(int32_t)value forKey:(NSString *)key {
    [self encodeInt:(int)value forKey:key];
}

- (void)encodeInt64:(int64_t)value forKey:(NSString *)key {
    [[_containers lastObject] setObject:[NSNumber numberWithLongLong:value] forKey:key];
}

- (void)encodeFloat:(float)value forKey:(NSString *)key {
    [[_containers lastObject] setObject:[NSNumber numberWithFloat:value] forKey:key];
}

- (void)encodeDouble:(double)value forKey:(NSString *)key {
    [[_containers lastObject] setObject:[NSNumber numberWithDouble:value] forKey:key];
}

// raw bytes are kept as NSData, so they round-trip through the property list
- (void)encodeBytes:(const uint8_t *)bytes length:(NSUInteger)length forKey:(NSString *)key {
    [[_containers lastObject] setObject:[NSData dataWithBytes:bytes length:length] forKey:key];
}

- (void)encodeConditionalObject:(id)object forKey:(NSString *)key {
    [[_containers lastObject] setObject:writeObject(self, object, YES) forKey:key];
}

- (void)finishEncoding {
    if (_encoded != nil)
        return;
    if ([_delegate respondsToSelector:@selector(archiverWillFinish:)])
        [_delegate archiverWillFinish:self];
    NSDictionary *archive = [NSDictionary dictionaryWithObjectsAndKeys:_objects, @"$objects", _root, @"$top", @"NSKeyedArchiver", @"$archiver",
                                                                       [NSNumber numberWithInt:100000], @"$version", nil];
    NSError *error = nil;
    NSData *data = [NSPropertyListSerialization dataWithPropertyList:archive format:_outputFormat options:0 error:&error];

    if (data == nil)
        [NSException raise:NSInvalidArchiveOperationException format:@"the archive cannot be written: %@", error];
    if (_data != nil)
        [_data setData:data];
    _encoded = _data != nil ? [_data retain] : [data copy];
    if ([_delegate respondsToSelector:@selector(archiverDidFinish:)])
        [_delegate archiverDidFinish:self];
}

- (NSData *)encodedData {
    [self finishEncoding];
    return [[_encoded retain] autorelease];
}

@end
