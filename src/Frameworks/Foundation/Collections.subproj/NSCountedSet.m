/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSCountedSet.h>
#include <stdarg.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSCoder.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSEnumerator.h>

/* Backed by a dictionary of object -> count rather than by NSSet's CF storage,
 * so it does not inherit the bridged set's behaviour. */

@implementation NSCountedSet

- (instancetype)init {
    return [self initWithCapacity:0];
}

- (instancetype)initWithCapacity:(NSUInteger)capacity {
    /* Deliberately not [super init]: NSSet is bridged to CoreFoundation and
     * its -init returns a CFSet, which would discard this allocation and leave
     * every inherited method operating on an immutable CF object. */
    _counts = [[NSMutableDictionary alloc] initWithCapacity:capacity];
    return self;
}

- (instancetype)initWithArray:(NSArray *)array {
    self = [self initWithCapacity:[array count]];
    if (self == nil) {
        return nil;
    }

    NSUInteger count = [array count];
    for (NSUInteger i = 0; i < count; i++) {
        [self addObject:[array objectAtIndex:i]];
    }
    return self;
}

- (instancetype)initWithSet:(NSSet *)set {
    self = [self initWithCapacity:[set count]];
    for (id object in set)
        [self addObject:object];
    return self;
}

- (instancetype)initWithObjects:(const id *)objects count:(NSUInteger)count {
    self = [self initWithCapacity:count];
    for (NSUInteger i = 0; i < count; i++)
        if (objects[i] != nil)
            [self addObject:objects[i]];
    return self;
}

/* The factories NSMutableSet inherits build a CFSet, so a counted set makes its own */
+ (instancetype)set {
    return [[[self alloc] initWithCapacity:0] autorelease];
}

+ (instancetype)setWithCapacity:(NSUInteger)capacity {
    return [[[self alloc] initWithCapacity:capacity] autorelease];
}

+ (instancetype)setWithObject:(id)object {
    return [[[self alloc] initWithObjects:&object count:object != nil ? 1 : 0] autorelease];
}

+ (instancetype)setWithObjects:(const id [])objects count:(NSUInteger)count {
    return [[[self alloc] initWithObjects:objects count:count] autorelease];
}

+ (instancetype)setWithObjects:(id)firstObject, ... {
    NSCountedSet *set = [self set];
    va_list arguments;

    va_start(arguments, firstObject);
    for (id object = firstObject; object != nil; object = va_arg(arguments, id))
        [set addObject:object];
    va_end(arguments);
    return set;
}

+ (instancetype)setWithArray:(NSArray *)array {
    return [[[self alloc] initWithArray:array] autorelease];
}

+ (instancetype)setWithSet:(NSSet *)set {
    return [[[self alloc] initWithSet:set] autorelease];
}

/* Every NSSet method not overridden here would treat self as a CFSet, so the
 * rest of the inherited surface is implemented against _counts too. */
- (id)member:(id)object {
    return ([_counts objectForKey:object] != nil) ? object : nil;
}

- (NSUInteger)hash {
    return [_counts count];
}

- (BOOL)isEqual:(id)other {
    if (self == other) {
        return YES;
    }
    if (![other isKindOfClass:[NSCountedSet class]]) {
        return NO;
    }
    return [[self allObjects] isEqualToArray:[other allObjects]];
}

- (id)copyWithZone:(NSZone *)zone {
    NSCountedSet *copy = [[NSCountedSet alloc] initWithCapacity:0];

    [copy->_counts addEntriesFromDictionary:_counts];
    return copy;
}

- (id)mutableCopyWithZone:(NSZone *)zone {
    return [self copyWithZone:zone];
}

+ (BOOL)supportsSecureCoding {
    return YES;
}

// NS.objects as in every archived set, the key of the counts is PD's own
- (void)encodeWithCoder:(NSCoder *)coder {
    NSArray *objects = [self allObjects];
    NSMutableArray *counts = [NSMutableArray array];

    for (id object in objects)
        [counts addObject:[_counts objectForKey:object]];
    [coder encodeObject:objects forKey:@"NS.objects"];
    [coder encodeObject:counts forKey:@"PD.counts"];
}

- (instancetype)initWithCoder:(NSCoder *)coder {
    NSArray *objects = [coder decodeObjectForKey:@"NS.objects"], *counts = [coder decodeObjectForKey:@"PD.counts"];
    NSUInteger i = 0;

    self = [self initWithCapacity:[objects count]];
    for (id object in objects) {
        NSUInteger count = i < [counts count] ? [[counts objectAtIndex:i] unsignedIntegerValue] : 1;

        [_counts setObject:[NSNumber numberWithUnsignedInteger:MAX(count, 1)] forKey:object];
        i++;
    }
    return self;
}

- (void)removeAllObjects {
    [_counts removeAllObjects];
}

- (void)addObjectsFromArray:(NSArray *)array {
    NSUInteger count = [array count];

    for (NSUInteger index = 0; index < count; index++) {
        [self addObject:[array objectAtIndex:index]];
    }
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
                                  objects:(id __unsafe_unretained [])buffer
                                    count:(NSUInteger)length {
    return [[self allObjects] countByEnumeratingWithState:state
                                                  objects:buffer
                                                    count:length];
}

- (void)dealloc {
    [_counts release];
    [super dealloc];
}

- (NSUInteger)count {
    return [[_counts allKeys] count];
}

- (NSUInteger)countForObject:(id)object {
    NSNumber *count = [_counts objectForKey:object];

    return (count != nil) ? [count unsignedIntegerValue] : 0;
}

- (void)addObject:(id)object {
    if (object == nil) {
        return;
    }
    NSUInteger existing = [self countForObject:object];

    [_counts setObject:[NSNumber numberWithUnsignedInteger:existing + 1]
                forKey:object];
}

- (void)removeObject:(id)object {
    NSUInteger existing = [self countForObject:object];

    if (existing <= 1) {
        [_counts removeObjectForKey:object];
    } else {
        [_counts setObject:[NSNumber numberWithUnsignedInteger:existing - 1]
                    forKey:object];
    }
}

- (BOOL)containsObject:(id)object {
    return [self countForObject:object] > 0;
}

- (NSArray *)allObjects {
    return [_counts allKeys];
}

- (NSEnumerator *)objectEnumerator {
    return [[self allObjects] objectEnumerator];
}

@end
