/*
 * Copyright (C) 2026, Samuel Zormeister.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSArray.h>
#include <CoreFoundation/CFObjCMessage.h>
#import <Foundation/NSIndexSet.h>
#import <Foundation/NSSortDescriptor.h>
#import <Foundation/NSException.h>
#import <Foundation/NSNull.h>
#import <Foundation/NSString.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSError.h>
#import <Foundation/FoundationErrors.h>
#import <Foundation/NSData.h>
#include <CoreFoundation/CFBase.h>
#include <CoreFoundation/CFArray.h>
#include <CoreFoundation/CFPropertyList.h>
#include <CoreFoundation/ForFoundationOnly.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdlib.h>

// a class constructor hands back an autoreleased object, CF creates are owned and may be NULL
static inline id __NSAutoreleaseCF(CFTypeRef cf) {
    return cf != NULL ? (id)CFAutorelease(cf) : nil;
}

extern int __CFConstantStringClassReference[];

static BOOL ns_array_value_is_constant_string(const void *value) {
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

static const void *ns_array_retain(CFAllocatorRef allocator,
                                    const void *value) {
    if (ns_array_value_is_constant_string(value)) {
        return CFRetain(value);
    }
    return [(id)value retain];
}

static void ns_array_release(CFAllocatorRef allocator, const void *value) {
    if (ns_array_value_is_constant_string(value)) {
        CFRelease(value);
        return;
    }
    [(id)value release];
}

static Boolean ns_array_equal(const void *left, const void *right) {
    if (left == right) {
        return true;
    }
    if (left == NULL || right == NULL) {
        return false;
    }
    return [(id)left isEqual:(id)right] ? true : false;
}

static const CFArrayCallBacks ns_array_callbacks = {
    0,
    ns_array_retain,
    ns_array_release,
    CFCopyDescription,
    ns_array_equal
};

static CFComparisonResult ns_array_compare(const void *left,
                                           const void *right,
                                           void *context) {
    SEL selector = (SEL)context;
    return (CFComparisonResult)CF_MSGSEND(NSInteger (*)(id, SEL, id), 
        (id)left, selector, (id)right);
}

/* clang emits a reference to this shared empty array for the @[] literal
 * rather than calling into the runtime. */
id __NSArray0__ = nil;

__attribute__((constructor))
static void __NSArray0Init(void) {
    __NSArray0__ = (id)CFArrayCreate(kCFAllocatorDefault, NULL, 0,
                                     &kCFTypeArrayCallBacks);
}

extern Boolean _CFIsObjC(CFTypeID typeID, void *obj);

// a subclass that is not a CFArray (Swift's bridged arrays, NSConstantArray): the abstract methods work through its primitives
// the cluster's own classes are not: an +alloc'd NSMutableArray is a placeholder whose -init returns a CFArray
static inline BOOL __NSArrayIsForeign(id array) {
    Class cls = object_getClass(array);

    if (cls == [NSArray class] || cls == [NSMutableArray class])
        return NO;
    return _CFIsObjC(CFArrayGetTypeID(), (void *)array) ? YES : NO;
}

// a range of the array's indexes, or NSRangeException as Apple documents for these methods
static void __NSArrayCheckRange(NSArray *array, SEL cmd, NSRange range) {
    NSUInteger count = [array count];

    if (range.location > count || range.length > count - range.location) {
        [NSException raise:NSRangeException
                    format:@"-[%@ %@]: range {%lu, %lu} extends beyond bounds [0 .. %lu]",
                           NSStringFromClass([array class]), NSStringFromSelector(cmd),
                           (unsigned long)range.location, (unsigned long)range.length,
                           count == 0 ? 0UL : (unsigned long)(count - 1)];
    }
}

// CF stops the program for these, Foundation raises something an app can catch
static void __NSArrayCheckIndex(NSArray *array, SEL cmd, NSUInteger index, NSUInteger limit) {
    if (index >= limit) {
        [NSException raise:NSRangeException
                    format:@"-[%@ %@]: index %lu beyond bounds [0 .. %ld]",
                           NSStringFromClass([array class]), NSStringFromSelector(cmd),
                           (unsigned long)index, (long)limit - 1];
    }
}

static void __NSArrayCheckObject(NSArray *array, SEL cmd, id object) {
    if (object == nil) {
        [NSException raise:NSInvalidArgumentException format:@"-[%@ %@]: object is nil",
                           NSStringFromClass([array class]), NSStringFromSelector(cmd)];
    }
}

extern Boolean _CFArrayIsMutable(CFArrayRef);

// macOS raises on a mutator sent to an immutable CFarray
static void __NSArrayCheckMutable(id self, SEL _cmd) {
    if (!_CFArrayIsMutable((CFArrayRef)self))
        [NSException raise:NSInternalInconsistencyException
                    format:@"-[%s %s]: mutating method sent to immutable object", object_getClassName(self), sel_getName(_cmd)];
}

static void __NSArrayAbstract(id self, SEL _cmd) {
    [NSException raise:NSInvalidArgumentException
                format:@"*** -[%s %s]: method only defined for abstract class", object_getClassName(self), sel_getName(_cmd)];
}

@implementation NSArray

/* See the note in NSDictionary.m: bridged onto CF, so +new/-init must produce a
 * real CF object rather than NSObject's plain allocation. */
+ (instancetype)new {
    // a subclass outside the cluster gets a real instance of itself
    if (self != [NSArray class])
        return [[self alloc] init];
    // +new is owned, the convenience constructor is autoreleased
    return [[self array] retain];
}

- (instancetype)init {
    if (__NSArrayIsForeign(self))
        return [super init];
    // -init hands back an owned object, the convenience constructor an autoreleased one
    return [[NSArray array] retain];
}

- (instancetype)initWithObjects:(id)firstObject, ... {
    CFMutableArrayRef values = CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                                     &ns_array_callbacks);
    va_list arguments;
    id object = firstObject;

    va_start(arguments, firstObject);
    while (object != nil) {
        CFArrayAppendValue(values, object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);

    CFArrayRef result = CFArrayCreateCopy(kCFAllocatorDefault, values);
    CFRelease(values);
    return (id)result;
}

- (instancetype)initWithArray:(NSArray *)array {
    if (array == nil) {
        return (id)CFArrayCreate(kCFAllocatorDefault, NULL, 0, &ns_array_callbacks);
    }
    return (id)CFArrayCreateCopy(kCFAllocatorDefault, (CFArrayRef)array);
}

// with flag set each member is a copy, made with -copyWithZone:, as the documentation describes
- (instancetype)initWithArray:(NSArray *)array copyItems:(BOOL)flag {
    if (!flag || array == nil)
        return [self initWithArray:array];
    CFIndex count = CFArrayGetCount((CFArrayRef)array);
    id *copies = malloc(sizeof(id) * (count > 0 ? count : 1));
    for (CFIndex i = 0; i < count; i++)
        copies[i] = [[array objectAtIndex:i] copyWithZone:NULL];
    CFArrayRef result = CFArrayCreate(kCFAllocatorDefault, (const void **)copies, count, &ns_array_callbacks);
    for (CFIndex i = 0; i < count; i++)
        [copies[i] release];
    free(copies);
    return (id)result;
}

- (instancetype)initWithObjects:(const id *)objects count:(NSUInteger)count {
    return (id)CFArrayCreate(kCFAllocatorDefault, (const void **)objects,
                             (CFIndex)count, &ns_array_callbacks);
}

+ (instancetype)array {
    return (id)__NSAutoreleaseCF(CFArrayCreate(kCFAllocatorDefault, NULL, 0,
                             &ns_array_callbacks));
}

+ (instancetype)arrayWithObject:(id)object {
    return [self arrayWithObjects:&object count:1];
}

+ (instancetype)arrayWithObjects:(id)firstObject, ... {
    CFMutableArrayRef values = CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                                     &ns_array_callbacks);
    va_list arguments;
    id object = firstObject;

    va_start(arguments, firstObject);
    while (object != nil) {
        CFArrayAppendValue(values, object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);

    CFArrayRef result = CFArrayCreateCopy(kCFAllocatorDefault, values);
    CFRelease(values);
    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)arrayWithObjects:(const id *)objects count:(NSUInteger)count {
    return (id)__NSAutoreleaseCF(CFArrayCreate(kCFAllocatorDefault, (const void **)objects,
                             (CFIndex)count, &ns_array_callbacks));
}

+ (instancetype)arrayWithArray:(NSArray *)array {
    // A nil argument is an empty array, not a crash in CFArrayGetCount.
    if (array == nil) {
        return (id)__NSAutoreleaseCF(CFArrayCreate(kCFAllocatorDefault, NULL, 0,
                                 &ns_array_callbacks));
    }
    return (id)__NSAutoreleaseCF(CFArrayCreateCopy(kCFAllocatorDefault, (CFArrayRef)array));
}

- (NSUInteger)count {
    if (__NSArrayIsForeign(self)) {
        __NSArrayAbstract(self, _cmd);
        return 0;
    }
    return (NSUInteger)CFArrayGetCount((CFArrayRef)self);
}

- (id)objectAtIndex:(NSUInteger)index {
    if (__NSArrayIsForeign(self)) {
        __NSArrayAbstract(self, _cmd);
        return nil;
    }
    __NSArrayCheckIndex(self, _cmd, index, (NSUInteger)CFArrayGetCount((CFArrayRef)self));
    return (id)CFArrayGetValueAtIndex((CFArrayRef)self, (CFIndex)index);
}

// CFArrayGetValues sends this to arrays that are not CFArrays
- (void)getObjects:(id __unsafe_unretained *)objects range:(NSRange)range {
    if (!__NSArrayIsForeign(self)) {
        __NSArrayCheckRange(self, _cmd, range);
        CFArrayGetValues((CFArrayRef)self, CFRangeMake((CFIndex)range.location, (CFIndex)range.length),
                         (const void **)objects);
        return;
    }
    for (NSUInteger i = 0; i < range.length; i++) {
        objects[i] = [self objectAtIndex:range.location + i];
    }
}

- (CFTypeID)_cfTypeID {
    return CFArrayGetTypeID();
}

- (id)objectAtIndexedSubscript:(NSUInteger)index {
    return [self objectAtIndex:index];
}

/* These are CF objects, not ObjC allocations: the default NSObject refcounting
 * would free CF-allocated memory, and constant strings, which CF keeps
 * immortal, are not heap objects at all. Forward to CF. */
- (id)retain {
    if (__NSArrayIsForeign(self))
        return [super retain];
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (__NSArrayIsForeign(self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (__NSArrayIsForeign(self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (__NSArrayIsForeign(self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (__NSArrayIsForeign(self))
        return [super retainCount];
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}

- (id)copyWithZone:(NSZone *)zone {
    return (id)CFArrayCreateCopy(kCFAllocatorDefault, (CFArrayRef)self);
}

- (id)mutableCopyWithZone:(NSZone *)zone {
    return (id)CFArrayCreateMutableCopy(kCFAllocatorDefault, 0, (CFArrayRef)self);
}

- (id)firstObject {
    CFIndex n = CFArrayGetCount((CFArrayRef)self);
    return n > 0 ? (id)CFArrayGetValueAtIndex((CFArrayRef)self, 0) : nil;
}

- (id)lastObject {
    CFIndex n = CFArrayGetCount((CFArrayRef)self);
    return n > 0 ? (id)CFArrayGetValueAtIndex((CFArrayRef)self, n - 1) : nil;
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)length {
    CFIndex count = CFArrayGetCount((CFArrayRef)self);
    CFIndex index = (CFIndex)state->state;

    if (index >= count || length == 0) {
        return 0;
    }

    NSUInteger result = MIN(length, (NSUInteger)(count - index));
    for (NSUInteger offset = 0; offset < result; ++offset) {
        buffer[offset] = (id)CFArrayGetValueAtIndex((CFArrayRef)self,
                                                    index + (CFIndex)offset);
    }

    state->itemsPtr = buffer;
    state->mutationsPtr = &state->extra[0];
    state->state += result;
    return result;
}

- (BOOL)containsObject:(id)object {
    if (object == nil) {
        return NO;
    }
    CFIndex n = CFArrayGetCount((CFArrayRef)self);
    return CFArrayContainsValue((CFArrayRef)self, CFRangeMake(0, n),
                                (const void *)object) ? YES : NO;
}

/* By equality; -indexOfObjectIdenticalTo: is the pointer-identity variant. */
- (NSUInteger)indexOfObject:(id)object {
    if (object == nil) {
        return NSNotFound;
    }
    CFIndex count = CFArrayGetCount((CFArrayRef)self);
    CFIndex index = CFArrayGetFirstIndexOfValue((CFArrayRef)self,
                                                CFRangeMake(0, count), object);

    return (index == kCFNotFound) ? NSNotFound : (NSUInteger)index;
}

- (NSUInteger)indexOfObjectIdenticalTo:(id)object {
    CFIndex count = CFArrayGetCount((CFArrayRef)self);

    for (CFIndex index = 0; index < count; ++index) {
        if (CFArrayGetValueAtIndex((CFArrayRef)self, index) == object) {
            return (NSUInteger)index;
        }
    }
    return NSNotFound;
}

/* The read side of -writeToFile:atomically:, which existed without it - so
 * round-tripping an array plist hit an unrecognized selector and aborted the
 * process. NSDictionary's loader cannot be shared: it rejects any root that is
 * not a dictionary. */
+ (nullable instancetype)arrayWithContentsOfFile:(NSString *)path {
    if (path == nil) {
        return nil;
    }

    NSData *data = [NSData dataWithContentsOfFile:path];

    if (data == nil) {
        return nil;
    }

    CFPropertyListRef plist = CFPropertyListCreateWithData(
        kCFAllocatorDefault, (CFDataRef)data, kCFPropertyListImmutable, NULL, NULL);

    if (plist == NULL) {
        return nil;
    }
    if (CFGetTypeID(plist) != CFArrayGetTypeID()) {
        CFRelease(plist);   /* a plist root may legitimately be a dictionary */
        return nil;
    }

    NSArray *result = [(id)plist autorelease];

    /* Sent to NSMutableArray this has to hand back something mutable; the
     * parser only ever produces an immutable array. */
    if ([self isSubclassOfClass:[NSMutableArray class]]) {
        return [[result mutableCopy] autorelease];
    }
    return result;
}

+ (nullable instancetype)arrayWithContentsOfURL:(NSURL *)url {
    if (![url isFileURL]) {
        return nil;
    }
    return [self arrayWithContentsOfFile:[url path]];
}

+ (nullable instancetype)arrayWithContentsOfURL:(NSURL *)url error:(NSError **)error {
    NSArray *result = [self arrayWithContentsOfURL:url];

    if (result == nil && error)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileReadCorruptFileError userInfo:nil];
    return result;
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

/* Property-list serialisation, matching NSDictionary's. */
- (BOOL)writeToFile:(NSString *)path atomically:(BOOL)atomically {
    extern BOOL pd_write_plist(CFPropertyListRef plist, NSString *path,
                               BOOL atomically);

    return pd_write_plist((CFPropertyListRef)self, path, atomically);
}

- (NSArray *)arrayByAddingObjectsFromArray:(NSArray *)other {
    CFMutableArrayRef values = CFArrayCreateMutableCopy(kCFAllocatorDefault, 0,
                                                        (CFArrayRef)self);
    if (other != nil) {
        CFArrayAppendArray(values, (CFArrayRef)other,
                           CFRangeMake(0, CFArrayGetCount((CFArrayRef)other)));
    }

    CFArrayRef result = CFArrayCreateCopy(kCFAllocatorDefault, values);
    CFRelease(values);
    return (id)CFAutorelease(result);
}

- (NSArray *)subarrayWithRange:(NSRange)range {
    __NSArrayCheckRange(self, _cmd, range);

    CFMutableArrayRef values = CFArrayCreateMutable(kCFAllocatorDefault,
                                                     (CFIndex)range.length,
                                                     &ns_array_callbacks);
    for (NSUInteger i = 0; i < range.length; i++) {
        CFArrayAppendValue(values,
            CFArrayGetValueAtIndex((CFArrayRef)self,
                                   (CFIndex)(range.location + i)));
    }

    CFArrayRef result = CFArrayCreateCopy(kCFAllocatorDefault, values);
    CFRelease(values);
    return (id)CFAutorelease(result);
}

- (BOOL)isEqualToArray:(NSArray *)other {
    if (other == nil) {
        return NO;
    }
    if (self == other) {
        return YES;
    }
    if (!__NSArrayIsForeign(self) && !__NSArrayIsForeign(other) && CFEqual((CFTypeRef)self, (CFTypeRef)other))
        return YES;
    // CF calls two arrays unequal when their callbacks differ, the objects decide
    NSUInteger count = [self count];

    if ([other count] != count)
        return NO;
    for (NSUInteger i = 0; i < count; i++) {
        id left = [self objectAtIndex:i], right = [other objectAtIndex:i];

        if (left != right && ![left isEqual:right])
            return NO;
    }
    return YES;
}

/* Key-value coding over a collection: the result is the values of that key
 * from each element, which is what callers use to pluck a field out. */
- (id)valueForKey:(NSString *)key {
    CFIndex count = CFArrayGetCount((CFArrayRef)self);
    CFMutableArrayRef values = CFArrayCreateMutable(kCFAllocatorDefault, count,
                                                     &ns_array_callbacks);

    for (CFIndex i = 0; i < count; i++) {
        id object = (id)CFArrayGetValueAtIndex((CFArrayRef)self, i);
        id value = [object valueForKey:key];

        CFArrayAppendValue(values, (value != nil) ? value : (id)[NSNull null]);
    }

    CFArrayRef result = CFArrayCreateCopy(kCFAllocatorDefault, values);
    CFRelease(values);
    return (id)CFAutorelease(result);
}

- (NSArray *)arrayByAddingObject:(id)object {
    CFMutableArrayRef values = CFArrayCreateMutableCopy(kCFAllocatorDefault,
                                                        0,
                                                        (CFArrayRef)self);
    CFArrayAppendValue(values, object);
    CFArrayRef result = CFArrayCreateCopy(kCFAllocatorDefault, values);
    CFRelease(values);
    return (id)result;
}

- (NSArray *)sortedArrayUsingSelector:(SEL)selector {
    CFMutableArrayRef result = CFArrayCreateMutableCopy(kCFAllocatorDefault, 0,
                                                        (CFArrayRef)self);
    CFArraySortValues(result, CFRangeMake(0, CFArrayGetCount(result)),
                      ns_array_compare, selector);
    return (id)CFAutorelease(result);
}

- (NSArray *)sortedArrayUsingFunction:(NSInteger (*)(id, id, void *))comparator context:(void *)context {
    NSMutableArray *result = [NSMutableArray arrayWithArray:self];

    [result sortUsingFunction:comparator context:context];
    return result;
}

// the hint speeds up a sort on a macOS array that is nearly sorted, the result is the same
- (NSArray *)sortedArrayUsingFunction:(NSInteger (*)(id, id, void *))comparator context:(void *)context hint:(NSData *)hint {
    return [self sortedArrayUsingFunction:comparator context:context];
}

- (NSArray *)sortedArrayUsingDescriptors:(NSArray *)descriptors {
    NSMutableArray *result = [NSMutableArray arrayWithArray:self];

    [result sortUsingDescriptors:descriptors];
    return result;
}

- (NSArray *)sortedArrayUsingComparator:(NSComparator)comparator {
    NSMutableArray *result = [[self mutableCopy] autorelease];

    [result sortUsingComparator:comparator];
    return result;
}

- (NSArray *)sortedArrayWithOptions:(NSSortOptions)options usingComparator:(NSComparator)comparator {
    NSMutableArray *result = [[self mutableCopy] autorelease];

    [result sortWithOptions:options usingComparator:comparator];
    return result;
}

- (void)makeObjectsPerformSelector:(SEL)selector {
    CFIndex count = CFArrayGetCount((CFArrayRef)self);

    for (CFIndex index = 0; index < count; ++index) {
        id value = (id)CFArrayGetValueAtIndex((CFArrayRef)self, index);
        CF_PERFORM0(value, selector);
    }
}

- (void)makeObjectsPerformSelector:(SEL)selector withObject:(id)object {
    CFIndex count = CFArrayGetCount((CFArrayRef)self);

    for (CFIndex index = 0; index < count; ++index) {
        id value = (id)CFArrayGetValueAtIndex((CFArrayRef)self, index);
        CF_PERFORM1(value, selector, object);
    }
}

/* CoreFoundation has one runtime class for immutable and mutable arrays. */
- (void)addObject:(id)object {
    /* The array callbacks dereference the value; nil must not reach them. */
    if (object == nil) {
        [NSException raise:NSInvalidArgumentException
                    format:@"-[%@ addObject:]: object is nil",
                           NSStringFromClass([self class])];
        return;
    }
    if (__NSArrayIsForeign(self)) {
        [self insertObject:object atIndex:[self count]];
        return;
    }
    __NSArrayCheckMutable(self, _cmd);
    CFArrayAppendValue((CFMutableArrayRef)self, (const void *)object);
}

- (void)insertObject:(id)object atIndex:(NSUInteger)index {
    if (object == nil) {
        [NSException raise:NSInvalidArgumentException
                    format:@"-[%@ insertObject:atIndex:]: object is nil",
                           NSStringFromClass([self class])];
    }
    if (__NSArrayIsForeign(self)) {
        __NSArrayAbstract(self, _cmd);
        return;
    }
    __NSArrayCheckMutable(self, _cmd);
    __NSArrayCheckIndex(self, _cmd, index, (NSUInteger)CFArrayGetCount((CFArrayRef)self) + 1);
    CFArrayInsertValueAtIndex((CFMutableArrayRef)self, (CFIndex)index,
                              (const void *)object);
}

// CFArraySetValueAtIndex sends this to arrays that are not CFArrays
- (void)setObject:(id)object atIndex:(NSUInteger)index {
    if (!__NSArrayIsForeign(self)) {
        __NSArrayCheckMutable(self, _cmd);
        __NSArrayCheckObject(self, _cmd, object);
        __NSArrayCheckIndex(self, _cmd, index, (NSUInteger)CFArrayGetCount((CFArrayRef)self) + 1);
        CFArraySetValueAtIndex((CFMutableArrayRef)self, (CFIndex)index, object);
        return;
    }
    if (index == [self count])
        [self insertObject:object atIndex:index];
    else
        [self replaceObjectAtIndex:index withObject:object];
}

// CFArrayReplaceValues and everything built on it send this to arrays that are not CFArrays
- (void)replaceObjectsInRange:(NSRange)range withObjects:(const id *)objects count:(NSUInteger)count {
    if (!__NSArrayIsForeign(self)) {
        __NSArrayCheckMutable(self, _cmd);
        __NSArrayCheckRange(self, _cmd, range);
        CFArrayReplaceValues((CFMutableArrayRef)self, CFRangeMake((CFIndex)range.location, (CFIndex)range.length),
                             (const void **)objects, (CFIndex)count);
        return;
    }
    for (NSUInteger i = range.length; i > 0; i--) {
        [self removeObjectAtIndex:range.location + i - 1];
    }
    for (NSUInteger i = 0; i < count; i++) {
        [self insertObject:objects[i] atIndex:range.location + i];
    }
}

- (void)setArray:(NSArray *)array {
    if (__NSArrayIsForeign(self)) {
        [self removeAllObjects];
        [self addObjectsFromArray:array];
        return;
    }
    __NSArrayCheckMutable(self, _cmd);
    CFArrayRemoveAllValues((CFMutableArrayRef)self);

    if (array != nil) {
        __NSArrayCheckMutable(self, _cmd);
        CFArrayAppendArray((CFMutableArrayRef)self, (CFArrayRef)array,
                           CFRangeMake(0, CFArrayGetCount((CFArrayRef)array)));
    }
}

- (void)removeObjectsInRange:(NSRange)range {
    [self replaceObjectsInRange:range withObjects:NULL count:0];
}

- (void)removeObjectsInArray:(NSArray *)array {
    NSUInteger count = [array count];

    for (NSUInteger index = 0; index < count; index++) {
        [self removeObject:[array objectAtIndex:index]];
    }
}

- (void)exchangeObjectAtIndex:(NSUInteger)index1
            withObjectAtIndex:(NSUInteger)index2 {
    CFIndex count = CFArrayGetCount((CFArrayRef)self);

    if (__NSArrayIsForeign(self) && (CFIndex)index1 < count && (CFIndex)index2 < count) {
        id first = [[self objectAtIndex:index1] retain];
        [self replaceObjectAtIndex:index1 withObject:[self objectAtIndex:index2]];
        [self replaceObjectAtIndex:index2 withObject:first];
        [first release];
        return;
    }
    if ((CFIndex)index1 >= count || (CFIndex)index2 >= count) {
        [NSException raise:NSRangeException
                    format:@"-[NSMutableArray exchangeObjectAtIndex:%lu withObjectAtIndex:%lu]: "
                           @"beyond count %ld",
                           (unsigned long)index1, (unsigned long)index2, (long)count];
        return;
    }

    id first = [[(id)CFArrayGetValueAtIndex((CFArrayRef)self, (CFIndex)index1) retain] autorelease];
    id second = (id)CFArrayGetValueAtIndex((CFArrayRef)self, (CFIndex)index2);

    __NSArrayCheckMutable(self, _cmd);
    CFArraySetValueAtIndex((CFMutableArrayRef)self, (CFIndex)index1, second);
    __NSArrayCheckMutable(self, _cmd);
    CFArraySetValueAtIndex((CFMutableArrayRef)self, (CFIndex)index2, first);
}

// the index set forms, highest index first so the lower ones stay where they are
- (void)removeObjectsAtIndexes:(NSIndexSet *)indexes {
    NSUInteger index = [indexes lastIndex];

    while (index != NSNotFound) {
        [self removeObjectAtIndex:index];
        index = [indexes indexLessThanIndex:index];
    }
}

- (void)insertObjects:(NSArray *)objects atIndexes:(NSIndexSet *)indexes {
    NSUInteger index = [indexes firstIndex];

    for (NSUInteger i = 0; i < [objects count] && index != NSNotFound; i++) {
        [self insertObject:[objects objectAtIndex:i] atIndex:index];
        index = [indexes indexGreaterThanIndex:index];
    }
}

- (void)replaceObjectsAtIndexes:(NSIndexSet *)indexes withObjects:(NSArray *)objects {
    NSUInteger index = [indexes firstIndex];

    for (NSUInteger i = 0; i < [objects count] && index != NSNotFound; i++) {
        [self replaceObjectAtIndex:index withObject:[objects objectAtIndex:i]];
        index = [indexes indexGreaterThanIndex:index];
    }
}

- (void)addObjectsFromArray:(NSArray *)array {
    // Appending nothing is a no-op; CF would dereference the nil.
    if (array == nil) {
        return;
    }
    // a subclass, such as a key-value coding proxy, appends through its own primitive
    if (__NSArrayIsForeign(self)) {
        for (id object in array)
            [self addObject:object];
        return;
    }
    CFIndex n = CFArrayGetCount((CFArrayRef)array);
    __NSArrayCheckMutable(self, _cmd);
    CFArrayAppendArray((CFMutableArrayRef)self, (CFArrayRef)array,
                       CFRangeMake(0, n));
}

- (void)removeObjectAtIndex:(NSUInteger)index {
    if (__NSArrayIsForeign(self)) {
        __NSArrayAbstract(self, _cmd);
        return;
    }
    __NSArrayCheckMutable(self, _cmd);
    __NSArrayCheckIndex(self, _cmd, index, (NSUInteger)CFArrayGetCount((CFArrayRef)self));
    CFArrayRemoveValueAtIndex((CFMutableArrayRef)self, (CFIndex)index);
}

- (void)removeLastObject {
    CFIndex count = CFArrayGetCount((CFArrayRef)self);

    if (__NSArrayIsForeign(self)) {
        if (count > 0)
            [self removeObjectAtIndex:(NSUInteger)(count - 1)];
        return;
    }
    if (count > 0) {
        __NSArrayCheckMutable(self, _cmd);
        CFArrayRemoveValueAtIndex((CFMutableArrayRef)self, count - 1);
    }
}

- (void)removeObjectIdenticalTo:(id)object {
    CFIndex index;

    while ((index = (CFIndex)[self indexOfObjectIdenticalTo:object]) !=
           (CFIndex)NSNotFound) {
        if (__NSArrayIsForeign(self)) {
            [self removeObjectAtIndex:(NSUInteger)index];
            continue;
        }
        __NSArrayCheckMutable(self, _cmd);
        CFArrayRemoveValueAtIndex((CFMutableArrayRef)self, index);
    }
}

/* Removes by equality, unlike -removeObjectIdenticalTo: which is by pointer. */
/* Insertion sort: these arrays are small (icon lists, directory entries) and
 * it keeps the comparator contract simple. */
- (void)sortUsingFunction:(NSInteger (*)(id, id, void *))comparator context:(void *)context {
    NSUInteger count = [self count];

    for (NSUInteger i = 1; i < count; i++) {
        id value = [[self objectAtIndex:i] retain];
        NSUInteger j = i;

        while (j > 0 && comparator([self objectAtIndex:j - 1], value, context) > 0) {
            [self replaceObjectAtIndex:j withObject:[self objectAtIndex:j - 1]];
            j--;
        }
        [self replaceObjectAtIndex:j withObject:value];
        [value release];
    }
}

- (void)removeObject:(id)object {
    NSUInteger index;

    while ((index = [self indexOfObject:object]) != NSNotFound) {
        if (__NSArrayIsForeign(self)) {
            [self removeObjectAtIndex:index];
            continue;
        }
        __NSArrayCheckMutable(self, _cmd);
        CFArrayRemoveValueAtIndex((CFMutableArrayRef)self, (CFIndex)index);
    }
}

- (void)replaceObjectAtIndex:(NSUInteger)index withObject:(id)object {
    if (__NSArrayIsForeign(self)) {
        __NSArrayAbstract(self, _cmd);
        return;
    }
    __NSArrayCheckMutable(self, _cmd);
    __NSArrayCheckObject(self, _cmd, object);
    __NSArrayCheckIndex(self, _cmd, index, (NSUInteger)CFArrayGetCount((CFArrayRef)self));
    CFArraySetValueAtIndex((CFMutableArrayRef)self, (CFIndex)index, object);
}

// array[i] = object: replaces, or appends when i is the count (CF-backed arrays get mutators here, as above)
- (void)setObject:(id)object atIndexedSubscript:(NSUInteger)index {
    if (index == [self count]) {
        [self addObject:object];
    } else {
        [self replaceObjectAtIndex:index withObject:object];
    }
}

- (void)removeAllObjects {
    if (__NSArrayIsForeign(self)) {
        for (NSUInteger count = [self count]; count > 0; count--) {
            [self removeObjectAtIndex:count - 1];
        }
        return;
    }
    __NSArrayCheckMutable(self, _cmd);
    CFArrayRemoveAllValues((CFMutableArrayRef)self);
}

- (void)sortUsingSelector:(SEL)selector {
    CFMutableArrayRef array = (CFMutableArrayRef)self;
    CFArraySortValues(array, CFRangeMake(0, CFArrayGetCount(array)),
                      ns_array_compare, selector);
}

/* The block form. CFArraySortValues passes the context straight through, so
 * the comparator travels as that context. */
static CFComparisonResult ns_array_compare_block(const void *left,
                                                 const void *right,
                                                 void *context) {
    NSComparator comparator = (NSComparator)context;

    return (CFComparisonResult)comparator((id)left, (id)right);
}

- (void)sortUsingComparator:(NSComparator)comparator {
    if (comparator == nil) {
        return;
    }

    CFMutableArrayRef array = (CFMutableArrayRef)self;

    CFArraySortValues(array, CFRangeMake(0, CFArrayGetCount(array)),
                      ns_array_compare_block, comparator);
}

- (void)sortWithOptions:(NSSortOptions)options usingComparator:(NSComparator)comparator {
    [self sortUsingComparator:comparator];
}

/* Each descriptor breaks the previous one's ties, which is the order the
 * descriptors are given in. */
- (void)sortUsingDescriptors:(NSArray *)descriptors {
    if ([descriptors count] == 0) {
        return;
    }

    [self sortUsingComparator:^NSComparisonResult(id first, id second) {
        for (NSSortDescriptor *descriptor in descriptors) {
            NSComparisonResult order = [descriptor compareObject:first
                                                        toObject:second];

            if (order != NSOrderedSame) {
                return order;
            }
        }
        return NSOrderedSame;
    }];
}

/* Bridged to CFArrayRef, so identity comes from the CF layer. Without these the
 * NSObject versions apply and compare pointers, which makes any dictionary or
 * set keyed by value fail to find an equal-but-distinct object. */
- (NSUInteger)hash {
    // CF hashes an array by its count too
    if (__NSArrayIsForeign(self))
        return [self count];
    return (NSUInteger)CFHash((CFTypeRef)self);
}

- (BOOL)isEqual:(id)other {
    if (self == other) {
        return YES;
    }
    if (other == nil || ![other isKindOfClass:[NSArray class]]) {
        return NO;
    }
    return [self isEqualToArray:other];
}


- (NSString *)componentsJoinedByString:(NSString *)separator {
    NSMutableString *result = [NSMutableString string];
    NSUInteger count = [self count];

    for (NSUInteger i = 0; i < count; i++) {
        if (i > 0 && separator != nil) {
            [result appendString:separator];
        }
        [result appendString:[[self objectAtIndex:i] description]];
    }
    return result;
}

@end

// the block enumerations, written over -count and -objectAtIndex: so every subclass gets them
@implementation NSArray (NSArrayBlocks)

- (void)enumerateObjectsWithOptions:(NSEnumerationOptions)options
                         usingBlock:(void (^)(id object, NSUInteger index, BOOL *stop))block {
    NSUInteger count = [self count];
    BOOL stop = NO;

    for (NSUInteger i = 0; i < count && !stop; i++) {
        NSUInteger index = (options & NSEnumerationReverse) ? count - 1 - i : i;

        block([self objectAtIndex:index], index, &stop);
    }
}

- (void)enumerateObjectsUsingBlock:(void (^)(id object, NSUInteger index, BOOL *stop))block {
    [self enumerateObjectsWithOptions:0 usingBlock:block];
}

- (NSUInteger)indexOfObjectWithOptions:(NSEnumerationOptions)options
                           passingTest:(BOOL (^)(id object, NSUInteger index, BOOL *stop))predicate {
    __block NSUInteger found = NSNotFound;

    [self enumerateObjectsWithOptions:options usingBlock:^(id object, NSUInteger index, BOOL *stop) {
        if (predicate(object, index, stop)) {
            found = index;
            *stop = YES;
        }
    }];
    return found;
}

- (NSUInteger)indexOfObjectPassingTest:(BOOL (^)(id object, NSUInteger index, BOOL *stop))predicate {
    return [self indexOfObjectWithOptions:0 passingTest:predicate];
}

- (NSIndexSet *)indexesOfObjectsWithOptions:(NSEnumerationOptions)options
                                passingTest:(BOOL (^)(id object, NSUInteger index, BOOL *stop))predicate {
    NSMutableIndexSet *found = [NSMutableIndexSet indexSet];

    [self enumerateObjectsWithOptions:options usingBlock:^(id object, NSUInteger index, BOOL *stop) {
        if (predicate(object, index, stop)) {
            @synchronized(found) {
                [found addIndex:index];
            }
        }
    }];
    return found;
}

- (NSIndexSet *)indexesOfObjectsPassingTest:(BOOL (^)(id object, NSUInteger index, BOOL *stop))predicate {
    return [self indexesOfObjectsWithOptions:0 passingTest:predicate];
}

- (NSUInteger)indexOfObjectAtIndexes:(NSIndexSet *)indexes options:(NSEnumerationOptions)options
                         passingTest:(BOOL (^)(id object, NSUInteger index, BOOL *stop))predicate {
    __block NSUInteger found = NSNotFound;

    [indexes enumerateIndexesWithOptions:options usingBlock:^(NSUInteger index, BOOL *stop) {
        if (predicate([self objectAtIndex:index], index, stop)) {
            found = index;
            *stop = YES;
        }
    }];
    return found;
}

- (NSIndexSet *)indexesOfObjectsAtIndexes:(NSIndexSet *)indexes options:(NSEnumerationOptions)options
                              passingTest:(BOOL (^)(id object, NSUInteger index, BOOL *stop))predicate {
    NSMutableIndexSet *found = [NSMutableIndexSet indexSet];

    [indexes enumerateIndexesWithOptions:options usingBlock:^(NSUInteger index, BOOL *stop) {
        if (predicate([self objectAtIndex:index], index, stop)) {
            @synchronized(found) {
                [found addIndex:index];
            }
        }
    }];
    return found;
}

- (NSUInteger)indexOfObject:(id)object inRange:(NSRange)range {
    __NSArrayCheckRange(self, _cmd, range);
    if (object == nil) {
        return NSNotFound;
    }
    for (NSUInteger i = range.location; i < NSMaxRange(range); i++) {
        id candidate = [self objectAtIndex:i];

        if (candidate == object || [candidate isEqual:object]) {
            return i;
        }
    }
    return NSNotFound;
}

- (NSUInteger)indexOfObjectIdenticalTo:(id)object inRange:(NSRange)range {
    __NSArrayCheckRange(self, _cmd, range);
    for (NSUInteger i = range.location; i < NSMaxRange(range); i++) {
        if ([self objectAtIndex:i] == object) {
            return i;
        }
    }
    return NSNotFound;
}

- (void)enumerateObjectsAtIndexes:(NSIndexSet *)indexes options:(NSEnumerationOptions)options
                       usingBlock:(void (^)(id object, NSUInteger index, BOOL *stop))block {
    if ([indexes count] != 0) {
        __NSArrayCheckRange(self, _cmd, NSMakeRange([indexes firstIndex], [indexes lastIndex] - [indexes firstIndex] + 1));
    }
    [indexes enumerateIndexesWithOptions:options usingBlock:^(NSUInteger index, BOOL *stop) {
        block([self objectAtIndex:index], index, stop);
    }];
}

// binary search over a range already sorted by cmp: the first or last equal object, or where object would go
- (NSUInteger)indexOfObject:(id)object inSortedRange:(NSRange)range options:(NSBinarySearchingOptions)options
            usingComparator:(NSComparator)cmp {
    __NSArrayCheckRange(self, _cmd, range);
    if ((options & NSBinarySearchingFirstEqual) && (options & NSBinarySearchingLastEqual)) {
        [NSException raise:NSInvalidArgumentException
                    format:@"-[%@ %@]: both NSBinarySearchingFirstEqual and NSBinarySearchingLastEqual",
                           NSStringFromClass([self class]), NSStringFromSelector(_cmd)];
    }
    if (object == nil || cmp == nil) {
        [NSException raise:NSInvalidArgumentException
                    format:@"-[%@ %@]: nil object or comparator", NSStringFromClass([self class]), NSStringFromSelector(_cmd)];
    }
    NSUInteger lo = range.location, hi = NSMaxRange(range), found = NSNotFound;

    while (lo < hi) {
        NSUInteger mid = lo + (hi - lo) / 2;
        NSComparisonResult r = cmp([self objectAtIndex:mid], object);

        if (r == NSOrderedAscending) {
            lo = mid + 1;
        } else if (r == NSOrderedDescending) {
            hi = mid;
        } else {
            found = mid;
            if (options & NSBinarySearchingLastEqual) {
                lo = mid + 1;
            } else if (options & (NSBinarySearchingFirstEqual | NSBinarySearchingInsertionIndex)) {
                hi = mid;
            } else {
                break;
            }
        }
    }
    if (options & NSBinarySearchingInsertionIndex) {
        // the first equal's index, past the last equal with LastEqual, else where it would be inserted
        return (found != NSNotFound && (options & NSBinarySearchingLastEqual)) ? found + 1 : lo;
    }
    return found;
}

// the older accessors AppKit still sends, also over -count and -objectAtIndex:
- (void)getObjects:(id __unsafe_unretained *)objects {
    NSUInteger count = [self count];

    for (NSUInteger i = 0; i < count; i++)
        objects[i] = [self objectAtIndex:i];
}

- (NSArray *)objectsAtIndexes:(NSIndexSet *)indexes {
    NSMutableArray *result = [NSMutableArray arrayWithCapacity:[indexes count]];

    for (NSUInteger i = [indexes firstIndex]; i != NSNotFound; i = [indexes indexGreaterThanIndex:i])
        [result addObject:[self objectAtIndex:i]];
    return result;
}

- (NSEnumerator *)reverseObjectEnumerator {
    NSUInteger count = [self count];
    NSMutableArray *reversed = [NSMutableArray arrayWithCapacity:count];

    for (NSUInteger i = count; i > 0; i--)
        [reversed addObject:[self objectAtIndex:i - 1]];
    return [reversed objectEnumerator];
}

- (id)firstObjectCommonWithArray:(NSArray *)other {
    NSUInteger count = [self count];

    for (NSUInteger i = 0; i < count; i++) {
        id object = [self objectAtIndex:i];

        if ([other containsObject:object])
            return object;
    }
    return nil;
}

@end

@implementation NSMutableArray

- (void)removeObject:(id)object inRange:(NSRange)range {
    __NSArrayCheckRange(self, _cmd, range);
    for (NSUInteger i = NSMaxRange(range); i > range.location; i--) {
        id candidate = [self objectAtIndex:i - 1];

        if (candidate == object || [candidate isEqual:object]) {
            [self removeObjectAtIndex:i - 1];
        }
    }
}

- (void)removeObjectIdenticalTo:(id)object inRange:(NSRange)range {
    __NSArrayCheckRange(self, _cmd, range);
    for (NSUInteger i = NSMaxRange(range); i > range.location; i--) {
        if ([self objectAtIndex:i - 1] == object) {
            [self removeObjectAtIndex:i - 1];
        }
    }
}

- (void)replaceObjectsInRange:(NSRange)range withObjectsFromArray:(NSArray *)array range:(NSRange)otherRange {
    __NSArrayCheckRange(self, _cmd, range);
    __NSArrayCheckRange(array, _cmd, otherRange);
    id *objects = otherRange.length ? malloc(sizeof(id) * otherRange.length) : NULL;

    [array getObjects:objects range:otherRange];
    [self replaceObjectsInRange:range withObjects:objects count:otherRange.length];
    free(objects);
}

- (void)replaceObjectsInRange:(NSRange)range withObjectsFromArray:(NSArray *)array {
    [self replaceObjectsInRange:range withObjectsFromArray:array range:NSMakeRange(0, [array count])];
}

+ (instancetype)new {
    if (self != [NSMutableArray class])
        return [[self alloc] init];
    // +new is owned, the convenience constructor is autoreleased
    return [[self arrayWithCapacity:0] retain];
}

+ (instancetype)arrayWithCapacity:(NSUInteger)capacity {
    /* A non-zero CF capacity is a hard ceiling, while the Cocoa capacity is
     * only a hint; passing it through makes the collection halt once it grows
     * past the hint. See +[NSMutableData dataWithCapacity:]. */
    return (id)__NSAutoreleaseCF(CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                    &ns_array_callbacks));
}

+ (instancetype)array {
    return [self arrayWithCapacity:0];
}

- (instancetype)init {
    if (__NSArrayIsForeign(self))
        return [super init];
    // Must be +1: callers reach here through -alloc/-init and +new.
    return (id)CFArrayCreateMutable(kCFAllocatorDefault, 0, &ns_array_callbacks);
}

- (instancetype)initWithCapacity:(NSUInteger)capacity {
    /* A non-zero CF capacity is a hard ceiling, while the Cocoa capacity is
     * only a hint; passing it through makes the collection halt once it grows
     * past the hint. See +[NSMutableData dataWithCapacity:]. */
    return (id)CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                    &ns_array_callbacks);
}

/* Inherited from NSArray these would hand back an immutable CFArray, and the
 * first -addObject: on it is undefined behaviour. */
+ (instancetype)arrayWithObject:(id)object {
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 1,
                                                     &ns_array_callbacks);
    if (object != nil) {
        CFArrayAppendValue(result, object);
    }
    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)arrayWithObjects:(id)firstObject, ... {
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                                     &ns_array_callbacks);
    va_list arguments;
    id object = firstObject;

    va_start(arguments, firstObject);
    while (object != nil) {
        CFArrayAppendValue(result, object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);

    return (id)__NSAutoreleaseCF(result);
}

+ (instancetype)arrayWithArray:(NSArray *)array {
    // NSArray's version copies immutably; a mutable array must stay mutable.
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                                    &ns_array_callbacks);
    if (array != nil) {
        CFIndex count = CFArrayGetCount((CFArrayRef)array);
        CFArrayAppendArray(result, (CFArrayRef)array,
                           CFRangeMake(0, count));
    }
    return (id)__NSAutoreleaseCF(result);
}

- (instancetype)initWithArray:(NSArray *)array {
    if (array == nil) {
        return (id)CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                        &ns_array_callbacks);
    }
    return (id)CFArrayCreateMutableCopy(kCFAllocatorDefault, 0,
                                        (CFArrayRef)array);
}

- (instancetype)initWithArray:(NSArray *)array copyItems:(BOOL)flag {
    if (!flag || array == nil)
        return [self initWithArray:array];
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0, &ns_array_callbacks);
    for (id object in array) {
        id copy = [object copyWithZone:NULL];
        CFArrayAppendValue(result, copy);
        [copy release];
    }
    return (id)result;
}

// Inheriting these from NSArray returned an immutable CFArray, so the first
// -addObject: appended to an immutable object and left a NULL slot behind.
- (instancetype)initWithObjects:(id)firstObject, ... {
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                                    &ns_array_callbacks);
    va_list arguments;
    id object = firstObject;

    va_start(arguments, firstObject);
    while (object != nil) {
        CFArrayAppendValue(result, object);
        object = va_arg(arguments, id);
    }
    va_end(arguments);

    return (id)result;
}

- (instancetype)initWithObjects:(const id *)objects count:(NSUInteger)count {
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0,
                                                    &ns_array_callbacks);
    for (NSUInteger index = 0; index < count; index++) {
        CFArrayAppendValue(result, objects[index]);
    }
    return (id)result;
}

@end

// the class of every CFarray, a subclass of the mutable class as on macOS: categories on NSMutableArray reach it,
// and a mutator on an immutable one raises
@interface __NSCFArray : NSMutableArray
@end

@implementation __NSCFArray
@end

#if DEPLOYMENT_RUNTIME_OBJC
__attribute__((constructor))
static void __NSCFArrayBridgeInit(void) {
    _CFRuntimeBridgeClasses(CFArrayGetTypeID(), "__NSCFArray");
}
#endif

// the old-style property list form macOS logs an array in, nested levels four spaces further in
@implementation NSArray (PDDescription)

- (NSString *)descriptionWithLocale:(id)locale indent:(NSUInteger)level {
    NSString *pad = [@"" stringByPaddingToLength:level * 4 withString:@" " startingAtIndex:0];
    NSMutableString *out = [NSMutableString stringWithString:@"(\n"];
    NSUInteger i, count = [self count];

    for (i = 0; i < count; i++) {
        id o = [self objectAtIndex:i];

        [out appendFormat:@"%@    %@%@\n", pad, [o respondsToSelector:@selector(descriptionWithLocale:indent:)] ? [o descriptionWithLocale:locale indent:level + 1] : [o description], i + 1 < count ? @"," : @""];
    }
    [out appendFormat:@"%@)", pad];
    return out;
}

- (NSString *)descriptionWithLocale:(id)locale {
    return [self descriptionWithLocale:locale indent:0];
}

- (NSString *)description {
    return [self descriptionWithLocale:nil indent:0];
}

@end
