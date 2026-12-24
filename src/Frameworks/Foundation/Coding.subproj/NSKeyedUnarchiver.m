#include <objc/runtime.h>
static char kUnarchSeqKey;
/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSKeyedUnarchiver.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSPropertyListSerialization.h>
#import <Foundation/NSString.h>
#import <Foundation/NSSet.h>
#import <Foundation/NSError.h>
#import <Foundation/NSException.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSNull.h>
#import <CoreFoundation/CoreFoundation.h>

@interface NSObject (NSKeyedUnarchiverDelegate)
- (id)unarchiver:(NSKeyedUnarchiver *)unarchiver didDecodeObject:(id)object;
- (id)awakeAfterUsingCoder:(NSCoder *)coder;
- (Class)unarchiver:(NSKeyedUnarchiver *)unarchiver cannotDecodeObjectOfClassName:(NSString *)name originalClasses:(NSArray *)classNames;
@end

extern CFTypeID _CFKeyedArchiverUIDGetTypeID(void);
// the browser build sees CF's own declaration through ForFoundationOnly.h
#ifndef __EMSCRIPTEN__
extern uint32_t _CFKeyedArchiverUIDGetValue(CFTypeRef uid);
#endif

static id unarchiveValue(NSKeyedUnarchiver *unarchiver, id record);

static Class lookupClass(NSKeyedUnarchiver *unarchiver, NSString *name) {
    Class cls = [unarchiver classForClassName:name];
    if(cls == Nil)
        cls = [NSKeyedUnarchiver classForClassName:name];
    if(cls == Nil)
        cls = NSClassFromString(name);
    return cls;
}

static NSMutableArray *realList(NSKeyedUnarchiver *unarchiver, id uids) {
    NSMutableArray *result = [NSMutableArray array];
    for(id uid in uids) {
        id value = unarchiveValue(unarchiver, uid);
        [result addObject:value != nil ? value : (id)[NSNull null]];
    }
    return result;
}

// an object of a real keyed archive: $objects[index], built once so shared references and cycles resolve
static id realObject(NSKeyedUnarchiver *unarchiver, uint32_t index) {
    NSArray *list = unarchiver->_objectList;
    if(index >= [list count])
        return nil;
    NSNumber *key = [NSNumber numberWithUnsignedInt:index];
    id cached = [unarchiver->_decoded objectForKey:key];
    if(cached != nil)
        return cached;

    id record = [list objectAtIndex:index];
    if([record isKindOfClass:[NSString class]] && [record isEqualToString:@"$null"])
        return nil;
    if(![record isKindOfClass:[NSDictionary class]])
        return record;
    id classRef = [record objectForKey:@"$class"];
    if(classRef == nil)
        return record;
    if(CFGetTypeID((CFTypeRef)classRef) != _CFKeyedArchiverUIDGetTypeID())
        return nil;
    uint32_t classIndex = _CFKeyedArchiverUIDGetValue(classRef);
    if(classIndex >= [list count])
        return nil;
    NSDictionary *classRecord = [list objectAtIndex:classIndex];
    NSString *name = [classRecord objectForKey:@"$classname"];
    id result = nil;

    if([name isEqualToString:@"NSArray"] || [name isEqualToString:@"NSMutableArray"]) {
        result = [[NSMutableArray alloc] init];
        [unarchiver->_decoded setObject:result forKey:key];
        [result addObjectsFromArray:realList(unarchiver, [record objectForKey:@"NS.objects"])];
        return [result autorelease];
    }
    if([name isEqualToString:@"NSSet"] || [name isEqualToString:@"NSMutableSet"]) {
        result = [NSMutableSet setWithArray:realList(unarchiver, [record objectForKey:@"NS.objects"])];
    } else if([name isEqualToString:@"NSDictionary"] || [name isEqualToString:@"NSMutableDictionary"]) {
        NSMutableDictionary *dict = [NSMutableDictionary dictionary];
        [unarchiver->_decoded setObject:dict forKey:key];
        NSArray *keys = realList(unarchiver, [record objectForKey:@"NS.keys"]);
        NSArray *values = realList(unarchiver, [record objectForKey:@"NS.objects"]);
        for(NSUInteger i = 0; i < [keys count] && i < [values count]; i++)
            [dict setObject:[values objectAtIndex:i] forKey:[keys objectAtIndex:i]];
        return dict;
    } else if([name isEqualToString:@"NSString"] || [name isEqualToString:@"NSMutableString"]) {
        id text = unarchiveValue(unarchiver, [record objectForKey:@"NS.string"]);
        result = text != nil ? [NSMutableString stringWithString:text] : [NSMutableString string];
    } else if([name isEqualToString:@"NSData"] || [name isEqualToString:@"NSMutableData"]) {
        result = [NSMutableData dataWithData:[record objectForKey:@"NS.data"]];
    } else if([name isEqualToString:@"NSDate"]) {
        result = [NSDate dateWithTimeIntervalSinceReferenceDate:[[record objectForKey:@"NS.time"] doubleValue]];
    } else if([name isEqualToString:@"NSNull"]) {
        result = [NSNull null];
    } else if([name isEqualToString:@"NSURL"]) {
        NSString *relative = unarchiveValue(unarchiver, [record objectForKey:@"NS.relative"]);
        NSURL *base = unarchiveValue(unarchiver, [record objectForKey:@"NS.base"]);
        result = [NSURL URLWithString:relative relativeToURL:base];
    }
    if(result != nil) {
        [unarchiver->_decoded setObject:result forKey:key];
        return result;
    }

    // the name in archives and nibs from elsewhere
    if([name isEqualToString:@"NSDecimalNumberPlaceholder"])
        name = @"NSDecimalNumber";
    Class cls = lookupClass(unarchiver, name);
    // a class this process lacks: its superclasses as the archive lists them, nearest first
    for(NSString *other in [classRecord objectForKey:@"$classes"]) {
        if(cls != Nil)
            break;
        cls = lookupClass(unarchiver, other);
    }
    if(cls == Nil && [unarchiver->_delegate respondsToSelector:@selector(unarchiver:cannotDecodeObjectOfClassName:originalClasses:)])
        cls = [unarchiver->_delegate unarchiver:unarchiver cannotDecodeObjectOfClassName:name originalClasses:[classRecord objectForKey:@"$classes"]];
    if(cls == Nil) {
        NSLog(@"NSKeyedUnarchiver: unknown class %@", name);
        return nil;
    }
    [unarchiver->_containers addObject:record];
    result = [cls alloc];
    [unarchiver->_decoded setObject:result forKey:key];
    result = [result initWithCoder:unarchiver];
    [unarchiver->_containers removeLastObject];
    if(result != nil && [result respondsToSelector:@selector(awakeAfterUsingCoder:)])
        result = [result awakeAfterUsingCoder:unarchiver];
    if(result != nil && [unarchiver->_delegate respondsToSelector:@selector(unarchiver:didDecodeObject:)])
        result = [unarchiver->_delegate unarchiver:unarchiver didDecodeObject:result];
    if(result != nil)
        [unarchiver->_decoded setObject:result forKey:key];
    else
        [unarchiver->_decoded removeObjectForKey:key];
    return [result autorelease];
}

static id unarchiveValue(NSKeyedUnarchiver *unarchiver, id record) {
    if(record != nil && unarchiver->_objectList != nil && CFGetTypeID((CFTypeRef)record) == _CFKeyedArchiverUIDGetTypeID())
        return realObject(unarchiver, _CFKeyedArchiverUIDGetValue((CFTypeRef)record));
    if(![record isKindOfClass:[NSDictionary class]])
        return record;

    NSString *type = [record objectForKey:@"$type"];
    if(type == nil)
        return record;
    if([type isEqualToString:@"nil"])
        return nil;
    if([type isEqualToString:@"array"]) {
        NSMutableArray *result = [NSMutableArray array];
        for(id value in [record objectForKey:@"$values"])
            [result addObject:unarchiveValue(unarchiver, value)];
        return result;
    }
    if([type isEqualToString:@"dictionary"]) {
        NSMutableDictionary *result = [NSMutableDictionary dictionary];
        NSArray *keys = [record objectForKey:@"$keys"];
        NSArray *values = [record objectForKey:@"$values"];
        for(NSUInteger index = 0; index < [keys count]; ++index) {
            id key = unarchiveValue(unarchiver, [keys objectAtIndex:index]);
            id value = unarchiveValue(unarchiver, [values objectAtIndex:index]);
            if(key != nil && value != nil)
                [result setObject:value forKey:key];
        }
        return result;
    }
    if([type isEqualToString:@"object"]) {
        NSString *name = [record objectForKey:@"$class"];
        Class cls = [unarchiver classForClassName:name];
        if(cls == Nil)
            cls = [NSKeyedUnarchiver classForClassName:name];
        if(cls == Nil)
            cls = NSClassFromString(name);
        if(cls == Nil && [unarchiver->_delegate respondsToSelector:@selector(unarchiver:cannotDecodeObjectOfClassName:originalClasses:)])
            cls = [unarchiver->_delegate unarchiver:unarchiver cannotDecodeObjectOfClassName:name originalClasses:[NSArray arrayWithObject:name]];
        if(cls == Nil)
            return nil;
        [unarchiver->_containers addObject:[record objectForKey:@"$values"]];
        id result = [[cls alloc] initWithCoder:unarchiver];
        [unarchiver->_containers removeLastObject];
        return [result autorelease];
    }
    return nil;
}

// substitutions shared by every unarchiver, an instance's own map is consulted first
static NSMutableDictionary *globalClasses;

@implementation NSKeyedUnarchiver

+ (void)setClass:(Class)cls forClassName:(NSString *)name {
    @synchronized(self) {
        if(globalClasses == nil)
            globalClasses = [NSMutableDictionary new];
        if(cls == Nil)
            [globalClasses removeObjectForKey:name];
        else
            [globalClasses setObject:cls forKey:name];
    }
}

+ (Class)classForClassName:(NSString *)name {
    @synchronized(self) {
        return name != nil ? [globalClasses objectForKey:name] : Nil;
    }
}

- (void)setClass:(Class)cls forClassName:(NSString *)name {
    if(_classes == nil)
        _classes = [NSMutableDictionary new];
    if(cls == Nil)
        [_classes removeObjectForKey:name];
    else
        [_classes setObject:cls forKey:name];
}

- (Class)classForClassName:(NSString *)name {
    return name != nil ? [_classes objectForKey:name] : Nil;
}

// not retained, like every Cocoa delegate
- (void)setDelegate:(id)delegate {
    _delegate = delegate;
}

- (id)delegate {
    return _delegate;
}

+ (id)unarchiveObjectWithData:(NSData *)data {
    NSKeyedUnarchiver *unarchiver = [[self alloc] initForReadingFromData:data error:NULL];
    if(unarchiver == nil)
        return nil;
    id root = unarchiver->_objectList != nil ? [[unarchiver->_root objectForKey:@"$top"] objectForKey:@"root"] : unarchiver->_root;
    id result = [unarchiveValue(unarchiver, root) retain];
    [unarchiver release];
    return [result autorelease];
}

+ (id)unarchiveObjectWithFile:(NSString *)path {
    NSData *data = [NSData dataWithContentsOfFile:path];

    return data != nil ? [self unarchiveObjectWithData:data] : nil;
}

static NSError *unexpectedClassError(NSString *what) {
    return [NSError errorWithDomain:NSCocoaErrorDomain code:4864
                           userInfo:[NSDictionary dictionaryWithObject:what forKey:NSLocalizedDescriptionKey]];
}

static BOOL instanceOfAny(id object, NSSet *classes) {
    for (Class cls in classes)
        if ([object isKindOfClass:cls])
            return YES;
    return NO;
}

+ (id)unarchivedObjectOfClasses:(NSSet *)classes fromData:(NSData *)data error:(NSError **)error {
    id result = [self unarchiveObjectWithData:data];

    if (result == nil && error != NULL)
        *error = unexpectedClassError(data == nil ? @"no data to unarchive" : @"the data is not a keyed archive");
    if (result != nil && classes != nil && !instanceOfAny(result, classes)) {
        if (error != NULL)
            *error = unexpectedClassError([NSString stringWithFormat:@"the archive holds a %@, which is not an allowed class", NSStringFromClass([result class])]);
        return nil;
    }
    return result;
}

+ (id)unarchivedObjectOfClass:(Class)cls fromData:(NSData *)data error:(NSError **)error {
    return [self unarchivedObjectOfClasses:cls != Nil ? [NSSet setWithObject:cls] : nil fromData:data error:error];
}

+ (NSArray *)unarchivedArrayOfObjectsOfClass:(Class)cls fromData:(NSData *)data error:(NSError **)error {
    NSArray *result = [self unarchivedObjectOfClass:[NSArray class] fromData:data error:error];

    for (id element in result)
        if (![element isKindOfClass:cls]) {
            if (error != NULL)
                *error = unexpectedClassError(@"an element of the archived array is not of the allowed class");
            return nil;
        }
    return result;
}

+ (NSDictionary *)unarchivedDictionaryWithKeysOfClass:(Class)keyClass objectsOfClass:(Class)objectClass fromData:(NSData *)data error:(NSError **)error {
    NSDictionary *result = [self unarchivedObjectOfClass:[NSDictionary class] fromData:data error:error];

    for (id key in result)
        if (![key isKindOfClass:keyClass] || ![[result objectForKey:key] isKindOfClass:objectClass]) {
            if (error != NULL)
                *error = unexpectedClassError(@"an entry of the archived dictionary is not of the allowed classes");
            return nil;
        }
    return result;
}

+ (id)unarchiveTopLevelObjectWithData:(NSData *)data error:(NSError **)error {
    return [self unarchivedObjectOfClasses:nil fromData:data error:error];
}

- (BOOL)requiresSecureCoding { return _requiresSecureCoding; }
- (void)setRequiresSecureCoding:(BOOL)flag { _requiresSecureCoding = flag; }
- (NSDecodingFailurePolicy)decodingFailurePolicy { return (NSDecodingFailurePolicy)_failurePolicy; }
- (void)setDecodingFailurePolicy:(NSDecodingFailurePolicy)policy { _failurePolicy = policy; }
- (NSError *)error { return _error; }

- (void)failWithError:(NSError *)error {
    if (_error == nil)
        _error = [error retain];
    if (_failurePolicy == NSDecodingFailurePolicyRaiseException)
        [NSException raise:@"NSInvalidUnarchiveOperationException" format:@"%@", [error localizedDescription]];
}

// the object under KEY, kept only when secure decoding sees one of the classes asked for
- (id)decodeObjectOfClasses:(NSSet *)classes forKey:(NSString *)key {
    id object = [self decodeObjectForKey:key];

    if (_requiresSecureCoding && object != nil && classes != nil && !instanceOfAny(object, classes)) {
        [self failWithError:unexpectedClassError([NSString stringWithFormat:@"the value for key %@ is a %@, which is not an allowed class", key,
                                                  NSStringFromClass([object class])])];
        return nil;
    }
    return object;
}

- (id)decodeTopLevelObjectOfClasses:(NSSet *)classes forKey:(NSString *)key error:(NSError **)error {
    id object = [self decodeObjectForKey:key];

    if (object != nil && classes != nil && !instanceOfAny(object, classes)) {
        if (error != NULL)
            *error = unexpectedClassError([NSString stringWithFormat:@"the value for key %@ is a %@, which is not an allowed class", key,
                                           NSStringFromClass([object class])]);
        return nil;
    }
    return object;
}

- (id)decodeTopLevelObjectOfClass:(Class)cls forKey:(NSString *)key error:(NSError **)error {
    return [self decodeTopLevelObjectOfClasses:cls != Nil ? [NSSet setWithObject:cls] : nil forKey:key error:error];
}

- (id)decodeTopLevelObjectForKey:(NSString *)key error:(NSError **)error {
    return [self decodeTopLevelObjectOfClasses:nil forKey:key error:error];
}

// the pre-secure-coding spelling, same reader
- (id)initForReadingWithData:(NSData *)data {
    return [self initForReadingFromData:data error:NULL];
}

- (id)initForReadingFromData:(NSData *)data error:(NSError **)error {
    if((self = [super init])) {
        _data = [data retain];
        _containers = [NSMutableArray new];
        _root = [[NSPropertyListSerialization propertyListWithData:data
            options:NSPropertyListMutableContainersAndLeaves format:NULL error:error] retain];
        if(_root == nil) {
            [self release];
            return nil;
        }
        // a real keyed archive: values refer to $objects by UID and the containers start at $top
        if([_root isKindOfClass:[NSDictionary class]] && [_root objectForKey:@"$objects"] != nil && [_root objectForKey:@"$top"] != nil) {
            _objectList = [[_root objectForKey:@"$objects"] retain];
            _decoded = [NSMutableDictionary new];
            [_containers addObject:[_root objectForKey:@"$top"]];
        }
    }
    return self;
}

- (void)dealloc {
    [_classes release];
    [_error release];
    [_data release];
    [_containers release];
    [_root release];
    [_objectList release];
    [_decoded release];
    [super dealloc];
}

- (BOOL)allowsKeyedCoding {
    return YES;
}

- (NSInteger)decodeIntegerForKey:(NSString *)key {
    return [[[_containers lastObject] objectForKey:key] integerValue];
}

- (BOOL)containsValueForKey:(NSString *)key {
    return [[_containers lastObject] objectForKey:key] != nil;
}

- (id)decodeObjectForKey:(NSString *)key {
    return unarchiveValue(self, [[_containers lastObject] objectForKey:key]);
}

- (id)decodeObject {
    id container = [_containers lastObject];
    id host = container != nil ? container : self;
    NSNumber *n = objc_getAssociatedObject(host, &kUnarchSeqKey);
    NSUInteger idx = n != nil ? [n unsignedIntegerValue] : 0;
    objc_setAssociatedObject(host, &kUnarchSeqKey, [NSNumber numberWithUnsignedInteger:idx + 1], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    NSString *key = [NSString stringWithFormat:@"$%lu", (unsigned long)idx];
    if ([container respondsToSelector:@selector(objectForKey:)] && [container objectForKey:key] != nil) {
        return [self decodeObjectForKey:key];
    }
    if (idx == 0 && [_containers count] <= 1) {
        if (_objectList != nil) {
            id top = [_root objectForKey:@"$top"];
            id root = [top objectForKey:@"root"] ?: [top objectForKey:@"$0"];
            return unarchiveValue(self, root);
        }
        if ([container respondsToSelector:@selector(objectForKey:)] && [container objectForKey:@"root"] != nil) {
            return [self decodeObjectForKey:@"root"];
        }
        return unarchiveValue(self, _root);
    }
    return nil;
}

- (BOOL)decodeBoolForKey:(NSString *)key {
    id value = [[_containers lastObject] objectForKey:key];
    return value != nil ? [value boolValue] : NO;
}

- (int)decodeIntForKey:(NSString *)key {
    return [[[self->_containers lastObject] objectForKey:key] intValue];
}

- (int32_t)decodeInt32ForKey:(NSString *)key {
    return (int32_t)[self decodeIntForKey:key];
}

- (int64_t)decodeInt64ForKey:(NSString *)key {
    return [[[self->_containers lastObject] objectForKey:key] longLongValue];
}

- (float)decodeFloatForKey:(NSString *)key {
    return [[[self->_containers lastObject] objectForKey:key] floatValue];
}

- (double)decodeDoubleForKey:(NSString *)key {
    return [[[self->_containers lastObject] objectForKey:key] doubleValue];
}

// the bytes live in the archive's container, which outlives the decode as Cocoa requires
- (const uint8_t *)decodeBytesForKey:(NSString *)key returnedLength:(NSUInteger *)length {
    id value = [[_containers lastObject] objectForKey:key];

    if (![value isKindOfClass:[NSData class]]) {
        if (length != NULL)
            *length = 0;
        return NULL;
    }
    if (length != NULL)
        *length = [value length];
    return [value bytes];
}

// a decoded object swapped for another, so later references to the archive's index give the replacement
- (void)replaceObject:(id)object withObject:(id)replacement {
    for(NSNumber *key in [_decoded allKeys])
        if([_decoded objectForKey:key] == object)
            [_decoded setObject:replacement forKey:key];
}

- (void)finishDecoding {
}

@end
