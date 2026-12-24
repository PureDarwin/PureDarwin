#import <Foundation/NSData.h>
#import <Foundation/NSPropertyListSerialization.h>
/*
 * Copyright (C) 2026, Samuel Zormeister.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSDictionary.h>
#import <Foundation/NSEnumerator.h>
#import <Foundation/NSException.h>
#include <CoreFoundation/CFBase.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSError.h>
#import <Foundation/FoundationErrors.h>
#import <Foundation/NSString.h>
#include <CoreFoundation/CFDictionary.h>
#include <CoreFoundation/CFPropertyList.h>
#include <CoreFoundation/CFURL.h>
#include <CoreFoundation/CFData.h>
#include <CoreFoundation/CFStream.h>
#include <CoreFoundation/ForFoundationOnly.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/param.h>

// a class constructor hands back an autoreleased object, CF creates are owned and may be NULL
static inline id __NSAutoreleaseCF(CFTypeRef cf) {
    return cf != NULL ? (id)CFAutorelease(cf) : nil;
}

extern int __CFConstantStringClassReference[];

static BOOL ns_dictionary_value_is_constant_string(const void *value) {
#if ARGON_LIBOBJC2
    // libobjc2 tags small objects in the low three bits (bit 0 on 32-bit), they have no isa to read
    if ((uintptr_t)value & (sizeof(void *) == 8 ? 7 : 1)) {
        return NO;
    }
#endif
    /* A nil member reaches the callbacks as NULL, and reading its isa
     * to classify it is what turned a stray nil into a crash. */
    if (value == NULL) {
        return NO;
    }
    return *(const uintptr_t *)value ==
        (uintptr_t)&__CFConstantStringClassReference;
}

static const void *ns_dictionary_value_retain(CFAllocatorRef allocator,
                                               const void *value) {
    if (ns_dictionary_value_is_constant_string(value)) {
        return CFRetain(value);
    }
    return [(id)value retain];
}

static void ns_dictionary_value_release(CFAllocatorRef allocator,
                                        const void *value) {
    if (ns_dictionary_value_is_constant_string(value)) {
        CFRelease(value);
        return;
    }
    [(id)value release];
}

static Boolean ns_dictionary_value_equal(const void *left,
                                         const void *right) {
    return [(id)left isEqual:(id)right] ? true : false;
}

static CFHashCode ns_dictionary_key_hash(const void *value) {
    return (CFHashCode)[(id)value hash];
}

/* -allKeys and -allValues hand the dictionary's own objects to a CFArray, so
 * that array needs callbacks that message them rather than CFRetain them. */
static const CFArrayCallBacks ns_dictionary_array_callbacks = {
    0,
    ns_dictionary_value_retain,
    ns_dictionary_value_release,
    NULL,
    ns_dictionary_value_equal
};

static const CFDictionaryKeyCallBacks ns_dictionary_key_callbacks = {
    0,
    ns_dictionary_value_retain,
    ns_dictionary_value_release,
    NULL,
    ns_dictionary_value_equal,
    ns_dictionary_key_hash
};

static const CFDictionaryValueCallBacks ns_dictionary_value_callbacks = {
    0,
    ns_dictionary_value_retain,
    ns_dictionary_value_release,
    CFCopyDescription,
    ns_dictionary_value_equal
};

/* Read a whole file into a CFData. CFReadStream would do, but plists are small
 * and stdio keeps this independent of the stream machinery. */
static CFDataRef pd_read_file(CFStringRef path) {
    char buf[1024];
    if (!CFStringGetCString(path, buf, sizeof(buf), kCFStringEncodingUTF8)) {
        return NULL;
    }

    FILE *f = fopen(buf, "rb");
    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);

    UInt8 *bytes = malloc((size_t)size);
    if (bytes == NULL) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(bytes, 1, (size_t)size, f);
    fclose(f);

    CFDataRef data = CFDataCreate(kCFAllocatorDefault, bytes, (CFIndex)got);
    free(bytes);
    return data;
}

static CFPropertyListRef pd_plist_from_path(CFStringRef path) {
    CFDataRef data = pd_read_file(path);
    if (data == NULL) {
        return NULL;
    }
    CFPropertyListRef plist = CFPropertyListCreateWithData(
        kCFAllocatorDefault, data, kCFPropertyListImmutable, NULL, NULL);
    CFRelease(data);

    if (plist != NULL && CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
        CFRelease(plist);
        return NULL;
    }
    return plist;
}

static void pd_add_dictionary_entry(const void *key, const void *value,
                                    void *context) {
    CFDictionarySetValue((CFMutableDictionaryRef)context, key, value);
}

/* clang emits a reference to this shared empty dictionary for the @{} literal
 * rather than calling into the runtime, the same way it does for @[]. */
id __NSDictionary0__ = nil;

__attribute__((constructor))
static void __NSDictionary0Init(void) {
    __NSDictionary0__ = (id)CFDictionaryCreate(kCFAllocatorDefault, NULL, NULL, 0,
                                               &ns_dictionary_key_callbacks,
                                               &ns_dictionary_value_callbacks);
}

extern Boolean _CFIsObjC(CFTypeID typeID, void *obj);

// a subclass that is not a CFDictionary (Swift's bridged dictionaries, NSConstantDictionary): the abstract methods work through its primitives
// the cluster's own classes are not: an +alloc'd NSMutableDictionary is a placeholder whose -init returns a CFDictionary
static inline BOOL __NSDictionaryIsForeign(id dictionary) {
    Class cls = object_getClass(dictionary);

    if (cls == [NSDictionary class] || cls == [NSMutableDictionary class])
        return NO;
    return _CFIsObjC(CFDictionaryGetTypeID(), (void *)dictionary) ? YES : NO;
}

extern Boolean _CFDictionaryIsMutable(CFDictionaryRef);

// macOS raises on a mutator sent to an immutable CFdictionary
static void __NSDictionaryCheckMutable(id self, SEL _cmd) {
    if (!_CFDictionaryIsMutable((CFDictionaryRef)self))
        [NSException raise:NSInternalInconsistencyException
                    format:@"-[%s %s]: mutating method sent to immutable object", object_getClassName(self), sel_getName(_cmd)];
}

static void __NSDictionaryAbstract(id self, SEL _cmd) {
    [NSException raise:NSInvalidArgumentException
                format:@"*** -[%s %s]: method only defined for abstract class", object_getClassName(self), sel_getName(_cmd)];
}

@implementation NSDictionary

/* These classes are bridged onto CF, so an instance has to be a CF object.
 * NSObject's +new/-init would hand back a plain ObjC allocation, and the first
 * CFDictionaryGetValue() on it crashes. */
+ (instancetype)new {
    // a subclass outside the cluster gets a real instance of itself
    if (self != [NSDictionary class])
        return [[self alloc] init];
    // +new is owned, the convenience constructor is autoreleased
    return [[self dictionary] retain];
}

- (instancetype)init {
    if (__NSDictionaryIsForeign(self))
        return [super init];
    // -init hands back an owned object, the convenience constructor an autoreleased one
    return [[NSDictionary dictionary] retain];
}

- (instancetype)initWithDictionary:(NSDictionary *)dictionary {
    if (dictionary == nil) {
        return (id)CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                             &ns_dictionary_key_callbacks,
                                             &ns_dictionary_value_callbacks);
    }
    return (id)CFDictionaryCreateCopy(kCFAllocatorDefault,
                                      (CFDictionaryRef)dictionary);
}

- (instancetype)initWithObjectsAndKeys:(id)firstObject, ... {
    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);

    if (result == NULL || firstObject == nil) {
        return (id)result;
    }

    va_list arguments;
    va_start(arguments, firstObject);
    id object = firstObject;
    while (object != nil) {
        id key = va_arg(arguments, id);
        if (key == nil) {
            break;
        }
        CFDictionarySetValue(result, (const void *)key, (const void *)object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);

    return (id)result;
}

// what the compiler's dictionary literals and the other initializers come down to
- (instancetype)initWithObjects:(const id *)objects forKeys:(const id *)keys count:(NSUInteger)count {
    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, (CFIndex)count, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);

    for (NSUInteger i = 0; i < count; i++) {
        if (keys[i] == nil || objects[i] == nil) {
            CFRelease(result);
            [NSException raise:NSInvalidArgumentException format:@"-[NSDictionary initWithObjects:forKeys:count:]: attempt to insert nil"];
        }
        CFDictionarySetValue(result, keys[i], objects[i]);
    }
    return (id)result;
}

- (instancetype)initWithObjects:(NSArray *)objects forKeys:(NSArray *)keys {
    NSUInteger count = [objects count];

    if ([keys count] != count) {
        [self release];
        return nil;
    }

    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, (CFIndex)count, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);

    for (NSUInteger i = 0; i < count; i++) {
        CFDictionarySetValue(result, [keys objectAtIndex:i],
                             [objects objectAtIndex:i]);
    }
    return (id)result;
}

+ (instancetype)dictionary {
    return (id)__NSAutoreleaseCF(CFDictionaryCreate(kCFAllocatorDefault, NULL, NULL, 0,
                                  &ns_dictionary_key_callbacks,
                                  &ns_dictionary_value_callbacks));
}

+ (instancetype)dictionaryWithObject:(id)object forKey:(id)key {
    const void *keys[] = { (const void *)key };
    const void *objects[] = { (const void *)object };
    return (id)__NSAutoreleaseCF(CFDictionaryCreate(kCFAllocatorDefault, keys, objects, 1,
                                  &ns_dictionary_key_callbacks,
                                  &ns_dictionary_value_callbacks));
}

+ (instancetype)dictionaryWithObjectsAndKeys:(id)firstObject, ... {
    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);
    if (result == NULL || firstObject == nil)
        return (id)__NSAutoreleaseCF(result);

    va_list arguments;
    va_start(arguments, firstObject);
    id object = firstObject;
    while (object != nil) {
        id key = va_arg(arguments, id);
        if (key == nil)
            break;
        CFDictionarySetValue(result, (const void *)key, (const void *)object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);
    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)dictionaryWithObjects:(NSArray *)objects
                               forKeys:(NSArray *)keys {
    NSUInteger count = [objects count];
    if ([keys count] != count)
        return nil;

    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, (CFIndex)count, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);
    for (NSUInteger i = 0; i < count; i++) {
        CFDictionarySetValue(result, [keys objectAtIndex:i],
                             [objects objectAtIndex:i]);
    }
    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)dictionaryWithDictionary:(NSDictionary *)dictionary {
    // A nil argument is an empty dictionary, not a crash inside CF.
    if (dictionary == nil) {
        return (id)__NSAutoreleaseCF(CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                             &ns_dictionary_key_callbacks,
                                             &ns_dictionary_value_callbacks));
    }
    return (id)__NSAutoreleaseCF(CFDictionaryCreateCopy(kCFAllocatorDefault,
                                      (CFDictionaryRef)dictionary));
}

/* CFDictionaryCreate takes keys first, the ObjC spelling takes objects first. */
+ (instancetype)dictionaryWithObjects:(const id *)objects
                              forKeys:(const id *)keys
                                count:(NSUInteger)count {
    return (id)__NSAutoreleaseCF(CFDictionaryCreate(kCFAllocatorDefault,
                                  (const void **)keys, (const void **)objects,
                                  (CFIndex)count,
                                  &ns_dictionary_key_callbacks,
                                  &ns_dictionary_value_callbacks));
}

/* These are CF objects, not ObjC allocations: the default NSObject refcounting
 * would free CF-allocated memory, and constant strings, which CF keeps
 * immortal, are not heap objects at all. Forward to CF. */
- (id)retain {
    if (__NSDictionaryIsForeign(self))
        return [super retain];
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (__NSDictionaryIsForeign(self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (__NSDictionaryIsForeign(self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (__NSDictionaryIsForeign(self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (__NSDictionaryIsForeign(self))
        return [super retainCount];
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}

- (id)copyWithZone:(NSZone *)zone {
    // CFDictionaryCreateCopy sends -copyWithZone: back to a non-CF dictionary, so copy its entries instead
    if (__NSDictionaryIsForeign(self)) {
        CFMutableDictionaryRef entries = CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, (CFDictionaryRef)self);
        CFDictionaryRef copy = CFDictionaryCreateCopy(kCFAllocatorDefault, entries);

        CFRelease(entries);
        return (id)copy;
    }
    return (id)CFDictionaryCreateCopy(kCFAllocatorDefault, (CFDictionaryRef)self);
}

- (id)mutableCopyWithZone:(NSZone *)zone {
    return (id)CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0,
                                             (CFDictionaryRef)self);
}

/* One class is bridged per CFTypeID, so even a CFMutableDictionary reports
 * NSDictionary. The mutators have to live here or they are unreachable, the
 * same way NSArray.m keeps addObject: and friends. */
- (void)setObject:(id)object forKey:(id)key {
    /* CF dereferences both in its callbacks, so a nil here is a segfault far
     * from the mistake. Cocoa raises; do the same. */
    if (object == nil || key == nil) {
        [NSException raise:NSInvalidArgumentException
                    format:@"-[%@ setObject:forKey:]: %@ argument is nil",
                           NSStringFromClass([self class]),
                           (object == nil) ? @"object" : @"key"];
        return;
    }
    if (__NSDictionaryIsForeign(self)) {
        __NSDictionaryAbstract(self, _cmd);
        return;
    }
    __NSDictionaryCheckMutable(self, _cmd);
    CFDictionarySetValue((CFMutableDictionaryRef)self, (const void *)key,
                         (const void *)object);
}

// dict[key] = nil removes the key, as on macOS
- (void)setObject:(id)object forKeyedSubscript:(id)key {
    if (object == nil)
        [self removeObjectForKey:key];
    else
        [self setObject:object forKey:key];
}

- (void)removeObjectForKey:(id)key {
    if (__NSDictionaryIsForeign(self)) {
        __NSDictionaryAbstract(self, _cmd);
        return;
    }
    __NSDictionaryCheckMutable(self, _cmd);
    CFDictionaryRemoveValue((CFMutableDictionaryRef)self, (const void *)key);
}

// NSMutableDictionary's KVC setter: a nil value removes the key, any other is stored under it
- (void)setValue:(id)value forKey:(NSString *)key {
    if (value == nil)
        [self removeObjectForKey:key];
    else
        [self setObject:value forKey:key];
}

- (void)addEntriesFromDictionary:(NSDictionary *)dictionary {
    if (dictionary == nil) {
        return;
    }
    CFDictionaryApplyFunction((CFDictionaryRef)dictionary,
                              pd_add_dictionary_entry, self);
}

- (void)removeAllObjects {
    if (__NSDictionaryIsForeign(self)) {
        [self removeObjectsForKeys:[self allKeys]];
        return;
    }
    __NSDictionaryCheckMutable(self, _cmd);
    CFDictionaryRemoveAllValues((CFMutableDictionaryRef)self);
}

- (void)removeObjectsForKeys:(NSArray *)keys {
    for (NSUInteger i = 0; i < [keys count]; i++)
        [self removeObjectForKey:[keys objectAtIndex:i]];
}

- (void)setDictionary:(NSDictionary *)dictionary {
    [self removeAllObjects];
    [self addEntriesFromDictionary:dictionary];
}

- (void)enumerateKeysAndObjectsUsingBlock:(void (^)(id, id, BOOL *))block {
    CFIndex n = CFDictionaryGetCount((CFDictionaryRef)self);
    if (n <= 0 || block == NULL) {
        return;
    }
    const void **keys = malloc((size_t)n * sizeof(*keys));
    const void **values = malloc((size_t)n * sizeof(*values));
    if (keys == NULL || values == NULL) {
        free(keys);
        free(values);
        return;
    }
    /* Snapshot first: the block is allowed to mutate a mutable receiver. */
    CFDictionaryGetKeysAndValues((CFDictionaryRef)self, keys, values);
    // the snapshot keeps its entries alive, so one the block removes is still valid when its turn comes
    for (CFIndex i = 0; i < n; i++) {
        [(id)keys[i] retain];
        [(id)values[i] retain];
    }
    BOOL stop = NO;
    for (CFIndex i = 0; i < n && !stop; i++) {
        block((__bridge id)keys[i], (__bridge id)values[i], &stop);
    }
    for (CFIndex i = 0; i < n; i++) {
        [(id)keys[i] release];
        [(id)values[i] release];
    }
    free(keys);
    free(values);
}

+ (instancetype)dictionaryWithContentsOfURL:(NSURL *)url {
    CFStringRef path = url ? CFURLCopyFileSystemPath((CFURLRef)url, kCFURLPOSIXPathStyle) : NULL;
    CFPropertyListRef plist;

    if (path == NULL)
        return nil;
    plist = pd_plist_from_path(path);
    CFRelease(path);
    return plist ? (id)CFAutorelease(plist) : nil;
}

+ (nullable instancetype)dictionaryWithContentsOfURL:(NSURL *)url
                                               error:(NSError **)error {
    if (error != NULL) {
        *error = nil;
    }
    if (url == nil) {
        return nil;
    }

    CFStringRef path = CFURLCopyFileSystemPath((CFURLRef)url, kCFURLPOSIXPathStyle);
    if (path == NULL) {
        return nil;
    }
    CFPropertyListRef plist = pd_plist_from_path(path);
    CFRelease(path);
    return (id)plist;
}

/* Serialise as an XML property list, the format -dictionaryWithContentsOfFile:
 * reads back. Atomic writes go through a neighbouring temporary file. */
BOOL pd_write_plist(CFPropertyListRef plist, NSString *path,
                    BOOL atomically) {
    if (plist == NULL || path == nil) {
        return NO;
    }

    CFDataRef data = CFPropertyListCreateData(kCFAllocatorDefault, plist,
                                              kCFPropertyListXMLFormat_v1_0,
                                              0, NULL);
    if (data == NULL) {
        return NO;
    }

    NSString *target = atomically
        ? [path stringByAppendingString:@".tmp"] : path;
    char buffer[PATH_MAX];

    if (!CFStringGetCString((CFStringRef)target, buffer, sizeof(buffer),
                            kCFStringEncodingUTF8)) {
        CFRelease(data);
        return NO;
    }

    FILE *file = fopen(buffer, "wb");
    if (file == NULL) {
        CFRelease(data);
        return NO;
    }

    size_t length = (size_t)CFDataGetLength(data);
    size_t written = fwrite(CFDataGetBytePtr(data), 1, length, file);

    fclose(file);
    CFRelease(data);

    if (written != length) {
        if (atomically) {
            unlink(buffer);
        }
        return NO;
    }

    if (atomically) {
        char final[PATH_MAX];

        if (!CFStringGetCString((CFStringRef)path, final, sizeof(final),
                                kCFStringEncodingUTF8) ||
            rename(buffer, final) != 0) {
            unlink(buffer);
            return NO;
        }
    }
    return YES;
}

- (BOOL)writeToFile:(NSString *)path atomically:(BOOL)atomically {
    return pd_write_plist((CFPropertyListRef)self, path, atomically);
}

- (BOOL)writeToURL:(NSURL *)url atomically:(BOOL)atomically {
    return [url isFileURL] && [self writeToFile:[url path] atomically:atomically];
}

- (BOOL)writeToURL:(NSURL *)url error:(NSError **)error {
    if ([url isFileURL] && [self writeToFile:[url path] atomically:YES])
        return YES;
    if (error)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnknownError userInfo:nil];
    return NO;
}

// the alloc'ed placeholder is dropped like the other initialisers do, a mutable receiver gets a mutable copy
- (nullable instancetype)initWithContentsOfFile:(NSString *)path {
    if (path == nil) {
        return nil;
    }
    CFPropertyListRef plist = pd_plist_from_path((CFStringRef)path);

    if (plist != NULL && [self isKindOfClass:[NSMutableDictionary class]]) {
        CFMutableDictionaryRef copy = CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, (CFDictionaryRef)plist);
        CFRelease(plist);
        return (id)copy;
    }
    return (id)plist;
}

- (nullable instancetype)initWithContentsOfURL:(NSURL *)url {
    if (url == nil) {
        return nil;
    }
    CFStringRef path = CFURLCopyFileSystemPath((CFURLRef)url, kCFURLPOSIXPathStyle);
    if (path == NULL) {
        return nil;
    }
    id result = [self initWithContentsOfFile:(NSString *)path];
    CFRelease(path);
    return result;
}

+ (nullable instancetype)dictionaryWithContentsOfFile:(NSString *)path {
    if (path == nil) {
        return nil;
    }
    return (id)pd_plist_from_path((CFStringRef)path);
}

- (NSUInteger)count {
    if (__NSDictionaryIsForeign(self)) {
        __NSDictionaryAbstract(self, _cmd);
        return 0;
    }
    return (NSUInteger)CFDictionaryGetCount((CFDictionaryRef)self);
}

- (nullable id)objectForKey:(id)key {
    if (__NSDictionaryIsForeign(self)) {
        __NSDictionaryAbstract(self, _cmd);
        return nil;
    }
    return (id)CFDictionaryGetValue((CFDictionaryRef)self, (const void *)key);
}

- (CFTypeID)_cfTypeID {
    return CFDictionaryGetTypeID();
}

// what CFDictionary's functions send a dictionary that is not a CFDictionary, built on the primitives
- (void)getObjects:(id __unsafe_unretained *)objects andKeys:(id __unsafe_unretained *)keys {
    NSUInteger i = 0;

    if (!__NSDictionaryIsForeign(self)) {
        CFDictionaryGetKeysAndValues((CFDictionaryRef)self, (const void **)keys, (const void **)objects);
        return;
    }
    for (id key in [[self keyEnumerator] allObjects]) {
        if (keys != NULL)
            keys[i] = key;
        if (objects != NULL)
            objects[i] = [self objectForKey:key];
        i++;
    }
}

- (void)getObjects:(id __unsafe_unretained *)objects andKeys:(id __unsafe_unretained *)keys count:(NSUInteger)count {
    NSUInteger n = [self count];
    id *allKeys = malloc((n ? n : 1) * sizeof(id));
    id *allObjects = malloc((n ? n : 1) * sizeof(id));

    [self getObjects:allObjects andKeys:allKeys];
    for (NSUInteger i = 0; i < n && i < count; i++) {
        if (keys != NULL)
            keys[i] = allKeys[i];
        if (objects != NULL)
            objects[i] = allObjects[i];
    }
    free(allKeys);
    free(allObjects);
}

- (NSUInteger)countForKey:(id)key {
    return [self objectForKey:key] != nil ? 1 : 0;
}

- (BOOL)containsKey:(id)key {
    return [self objectForKey:key] != nil;
}

- (NSUInteger)countForObject:(id)object {
    NSUInteger found = 0;

    for (id key in [[self keyEnumerator] allObjects]) {
        id value = [self objectForKey:key];

        if (value == object || [value isEqual:object])
            found++;
    }
    return found;
}

- (BOOL)containsObject:(id)object {
    return [self countForObject:object] != 0;
}

- (BOOL)__getValue:(id *)value forKey:(id)key {
    id object = [self objectForKey:key];

    if (object != nil && value != NULL)
        *value = object;
    return object != nil;
}

- (void)__apply:(void (*)(const void *, const void *, void *))applier context:(void *)context {
    for (id key in [[self keyEnumerator] allObjects]) {
        applier(key, [self objectForKey:key], context);
    }
}

- (void)__addObject:(id)object forKey:(id)key {
    if ([self objectForKey:key] == nil)
        [self setObject:object forKey:key];
}

- (void)replaceObject:(id)object forKey:(id)key {
    if ([self objectForKey:key] != nil)
        [self setObject:object forKey:key];
}

- (void)__setObject:(id)object forKey:(id)key {
    [self setObject:object forKey:key];
}

- (nullable id)objectForKeyedSubscript:(id)key {
    return [self objectForKey:key];
}

/* Enumerates keys, which is what for..in over a dictionary yields. The key
 * array is created once on the first call and parked in the state so the rest
 * of the loop is just indexing. */
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)length {
    NSArray *keys;

    if (state->state == 0) {
        keys = [[self allKeys] autorelease];
        state->extra[1] = (unsigned long)keys;
    } else {
        keys = (NSArray *)state->extra[1];
    }

    if (keys == nil) {
        return 0;
    }
    return [keys countByEnumeratingWithState:state objects:buffer count:length];
}

- (NSEnumerator *)keyEnumerator {
    if (__NSDictionaryIsForeign(self)) {
        __NSDictionaryAbstract(self, _cmd);
        return nil;
    }
    return [[self allKeys] objectEnumerator];
}

- (NSEnumerator *)objectEnumerator {
    return [[self allValues] objectEnumerator];
}

- (BOOL)isEqualToDictionary:(NSDictionary *)other {
    if (other == nil) {
        return NO;
    }
    if (self == other) {
        return YES;
    }
    if (!__NSDictionaryIsForeign(self) && !__NSDictionaryIsForeign(other) && CFEqual((CFTypeRef)self, (CFTypeRef)other))
        return YES;
    // CF calls two dictionaries unequal when their callbacks differ, the objects decide
    if ([other count] != [self count])
        return NO;
    for (id key in [[self keyEnumerator] allObjects]) {
        id left = [self objectForKey:key], right = [other objectForKey:key];

        if (right == nil || (left != right && ![left isEqual:right]))
            return NO;
    }
    return YES;
}

- (NSArray *)allValues {
    CFIndex n = CFDictionaryGetCount((CFDictionaryRef)self);
    const void **values = malloc(sizeof(void *) * (size_t)(n > 0 ? n : 1));
    if (values == NULL) {
        return nil;
    }
    CFDictionaryGetKeysAndValues((CFDictionaryRef)self, NULL, values);
    CFArrayRef array = CFArrayCreate(kCFAllocatorDefault, values, n,
                                     &ns_dictionary_array_callbacks);
    free(values);
    return (NSArray *)CFAutorelease(array);
}

- (NSArray *)keysSortedByValueUsingSelector:(SEL)comparator {
    NSMutableArray *keys = [[[self allKeys] mutableCopy] autorelease];

    /* Sorting the keys by their values: compare through the dictionary. */
    NSUInteger count = [keys count];
    for (NSUInteger i = 1; i < count; i++) {
        id key = [keys objectAtIndex:i];
        id value = [self objectForKey:key];
        NSUInteger j = i;

        while (j > 0) {
            id previous = [self objectForKey:[keys objectAtIndex:j - 1]];
            NSComparisonResult order = (NSComparisonResult)(NSInteger)
                [previous performSelector:comparator withObject:value];

            if (order != NSOrderedDescending) {
                break;
            }
            [keys replaceObjectAtIndex:j withObject:[keys objectAtIndex:j - 1]];
            j--;
        }
        [keys replaceObjectAtIndex:j withObject:key];
    }
    return keys;
}

/* Key-value coding: "@"-prefixed keys are operators, everything else is a
 * plain lookup, which is what callers reaching for -valueForKey: expect. */
- (id)valueForKey:(NSString *)key {
    if ([key hasPrefix:@"@"]) {
        return [super valueForKey:[key substringFromIndex:1]];
    }
    return [self objectForKey:key];
}

// the keys whose value -isEqual: OBJECT
- (NSArray *)allKeysForObject:(id)object {
    NSMutableArray *keys = [NSMutableArray array];

    for (id key in [self allKeys]) {
        if ([[self objectForKey:key] isEqual:object])
            [keys addObject:key];
    }
    return keys;
}

- (NSArray *)allKeys {
    CFIndex n = CFDictionaryGetCount((CFDictionaryRef)self);
    const void **keys = malloc(sizeof(void *) * (size_t)(n > 0 ? n : 1));
    if (keys == NULL) {
        return nil;
    }
    CFDictionaryGetKeysAndValues((CFDictionaryRef)self, keys, NULL);
    CFArrayRef array = CFArrayCreate(kCFAllocatorDefault, keys, n,
                                     &ns_dictionary_array_callbacks);
    free(keys);
    return (NSArray *)array;
}

/* Bridged to CFDictionaryRef, so identity comes from the CF layer. Without these the
 * NSObject versions apply and compare pointers, which makes any dictionary or
 * set keyed by value fail to find an equal-but-distinct object. */
- (NSUInteger)hash {
    // CF hashes a dictionary by its count too
    if (__NSDictionaryIsForeign(self))
        return [self count];
    return (NSUInteger)CFHash((CFTypeRef)self);
}

- (BOOL)isEqual:(id)other {
    if (self == other) {
        return YES;
    }
    if (other == nil || ![other isKindOfClass:[NSDictionary class]]) {
        return NO;
    }
    return [self isEqualToDictionary:other];
}

- (nullable NSDictionary *)initWithContentsOfURL:(NSURL *)url error:(NSError **)error {
    NSData *data = [NSData dataWithContentsOfURL:url options:0 error:error];
    if (data == nil) {
        [self release];
        return nil;
    }
    id plist = [NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:error];
    if (![plist isKindOfClass:[NSDictionary class]]) {
        [self release];
        return nil;
    }
    return [self initWithDictionary:(NSDictionary *)plist];
}

@end

@implementation NSMutableDictionary

+ (instancetype)new {
    if (self != [NSMutableDictionary class])
        return [[self alloc] init];
    // +new is owned, the convenience constructor is autoreleased
    return [[self dictionaryWithCapacity:0] retain];
}

- (instancetype)init {
    if (__NSDictionaryIsForeign(self))
        return [super init];
    // Must be +1: callers reach here through -alloc/-init and +new.
    return (id)CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                         &ns_dictionary_key_callbacks,
                                         &ns_dictionary_value_callbacks);
}

+ (instancetype)dictionaryWithCapacity:(NSUInteger)capacity {
    /* A non-zero CF capacity is a hard ceiling, while the Cocoa capacity is
     * only a hint; passing it through makes the collection halt once it grows
     * past the hint. See +[NSMutableData dataWithCapacity:]. */
    return (id)__NSAutoreleaseCF(CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                         &ns_dictionary_key_callbacks,
                                         &ns_dictionary_value_callbacks));
}

- (instancetype)initWithCapacity:(NSUInteger)capacity {
    /* A non-zero CF capacity is a hard ceiling, while the Cocoa capacity is
     * only a hint; passing it through makes the collection halt once it grows
     * past the hint. See +[NSMutableData dataWithCapacity:]. */
    return (id)CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                         &ns_dictionary_key_callbacks,
                                         &ns_dictionary_value_callbacks);
}

+ (instancetype)dictionary {
    return [self dictionaryWithCapacity:0];
}

/* As above: inherited from NSDictionary these return immutable objects. */
+ (instancetype)dictionaryWithObject:(id)object forKey:(id)key {
    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 1, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);

    if (object != nil && key != nil) {
        CFDictionarySetValue(result, (const void *)key, (const void *)object);
    }
    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)dictionaryWithObjects:(NSArray *)objects forKeys:(NSArray *)keys {
    NSUInteger count = [objects count];

    if ([keys count] != count) {
        return nil;
    }

    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, (CFIndex)count, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);

    for (NSUInteger i = 0; i < count; i++) {
        CFDictionarySetValue(result, [keys objectAtIndex:i],
                             [objects objectAtIndex:i]);
    }
    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)dictionaryWithObjectsAndKeys:(id)firstObject, ... {
    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 0, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);
    va_list arguments;
    id object = firstObject;

    if (firstObject == nil) {
        return (id)__NSAutoreleaseCF(result);
    }

    va_start(arguments, firstObject);
    while (object != nil) {
        id key = va_arg(arguments, id);

        if (key == nil) {
            break;
        }
        CFDictionarySetValue(result, (const void *)key, (const void *)object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);

    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)dictionaryWithDictionary:(NSDictionary *)dictionary {
    if (dictionary == nil) {
        return (id)__NSAutoreleaseCF(CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                             &ns_dictionary_key_callbacks,
                                             &ns_dictionary_value_callbacks));
    }
    return (id)__NSAutoreleaseCF(CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0,
                                             (CFDictionaryRef)dictionary));
}

/* The initialiser forms need the same treatment as the class methods above. */
- (instancetype)initWithDictionary:(NSDictionary *)dictionary {
    if (dictionary == nil) {
        return (id)CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                             &ns_dictionary_key_callbacks,
                                             &ns_dictionary_value_callbacks);
    }
    return (id)CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0,
                                             (CFDictionaryRef)dictionary);
}

- (instancetype)initWithObjectsAndKeys:(id)firstObject, ... {
    CFMutableDictionaryRef result =
        CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                  &ns_dictionary_key_callbacks,
                                  &ns_dictionary_value_callbacks);
    va_list arguments;
    id object = firstObject;

    va_start(arguments, firstObject);
    while (object != nil) {
        id key = va_arg(arguments, id);

        if (key == nil) {
            break;
        }
        CFDictionarySetValue(result, key, object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);

    return (id)result;
}

// what the compiler's dictionary literals and the other initializers come down to
- (instancetype)initWithObjects:(const id *)objects forKeys:(const id *)keys count:(NSUInteger)count {
    CFMutableDictionaryRef result = CFDictionaryCreateMutable(
        kCFAllocatorDefault, (CFIndex)count, &ns_dictionary_key_callbacks,
        &ns_dictionary_value_callbacks);

    for (NSUInteger i = 0; i < count; i++) {
        if (keys[i] == nil || objects[i] == nil) {
            CFRelease(result);
            [NSException raise:NSInvalidArgumentException format:@"-[NSMutableDictionary initWithObjects:forKeys:count:]: attempt to insert nil"];
        }
        CFDictionarySetValue(result, keys[i], objects[i]);
    }
    return (id)result;
}

- (instancetype)initWithObjects:(NSArray *)objects forKeys:(NSArray *)keys {
    CFMutableDictionaryRef result =
        CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                  &ns_dictionary_key_callbacks,
                                  &ns_dictionary_value_callbacks);
    NSUInteger count = [objects count];

    if (count > [keys count]) {
        count = [keys count];
    }
    for (NSUInteger index = 0; index < count; index++) {
        CFDictionarySetValue(result, [keys objectAtIndex:index],
                             [objects objectAtIndex:index]);
    }
    return (id)result;
}

@end

// the class of every CFdictionary, a subclass of the mutable class as on macOS: categories on NSMutableDictionary reach it,
// and a mutator on an immutable one raises
@interface __NSCFDictionary : NSMutableDictionary
@end

@implementation __NSCFDictionary
@end

#if DEPLOYMENT_RUNTIME_OBJC
__attribute__((constructor))
static void __NSCFDictionaryBridgeInit(void) {
    _CFRuntimeBridgeClasses(CFDictionaryGetTypeID(), "__NSCFDictionary");
}
#endif

// the old-style property list form macOS logs a dictionary in, nested levels four spaces further in
@implementation NSDictionary (PDDescription)

- (NSString *)descriptionWithLocale:(id)locale indent:(NSUInteger)level {
    NSString *pad = [@"" stringByPaddingToLength:level * 4 withString:@" " startingAtIndex:0];
    NSMutableString *out = [NSMutableString stringWithString:@"{\n"];
    id key;

    for (key in self) {
        id o = [self objectForKey:key];

        [out appendFormat:@"%@    %@ = %@;\n", pad, key, [o respondsToSelector:@selector(descriptionWithLocale:indent:)] ? [o descriptionWithLocale:locale indent:level + 1] : [o description]];
    }
    [out appendFormat:@"%@}", pad];
    return out;
}

- (NSString *)descriptionWithLocale:(id)locale {
    return [self descriptionWithLocale:locale indent:0];
}

- (NSString *)description {
    return [self descriptionWithLocale:nil indent:0];
}

@end
