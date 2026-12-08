#include <string.h>
/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// the object-level NSMapTable and NSHashTable API, with weak members that zero when the object dies

#import <Foundation/NSMapTable.h>
#import <Foundation/NSHashTable.h>
#import <Foundation/NSPointerFunctions.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSEnumerator.h>
#import <Foundation/NSException.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSSet.h>
#include <objc/runtime.h>

// the browser build maps these to argon_* macros that already declare them
#ifndef objc_storeWeak
OBJC_EXPORT id objc_storeWeak(id *location, id obj);
OBJC_EXPORT id objc_loadWeakRetained(id *location);
#endif


// fast enumeration over a snapshot, kept in extra[0] until the walk ends
static NSUInteger PDEnumerateSnapshot(NSArray *objects, NSFastEnumerationState *state, id __unsafe_unretained *buffer, NSUInteger len)
{
    if (state->state == 0) {
        state->extra[0] = (unsigned long)[objects retain];
        state->extra[1] = 0;
        state->mutationsPtr = &state->extra[1];
    }
    NSArray *snapshot = (NSArray *)state->extra[0];
    NSUInteger total = [snapshot count], n = 0;

    while (n < len && state->state + n < total) {
        buffer[n] = [snapshot objectAtIndex:state->state + n];
        n++;
    }
    if (n == 0) {
        [snapshot release];
        state->extra[0] = 0;
        return 0;
    }
    state->itemsPtr = buffer;
    state->state += n;
    return n;
}

// one member: held strongly, held weakly or compared by address, as the table's options say
@interface _PDTableSlot : NSObject {
@public
    id strong;
    id weak;
    BOOL isWeak;
    BOOL isOpaque;
    NSUInteger hashValue;
}
- (id)object;
@end

@implementation _PDTableSlot

+ (instancetype)slotWithObject:(id)object weak:(BOOL)isWeak opaque:(BOOL)isOpaque hash:(NSUInteger)hash
{
    _PDTableSlot *slot = [[[self alloc] init] autorelease];

    slot->isWeak = isWeak;
    slot->isOpaque = isOpaque;
    slot->hashValue = hash;
    if (isOpaque)
        slot->strong = object;
    else if (isWeak)
        objc_storeWeak(&slot->weak, object);
    else
        slot->strong = [object retain];
    return slot;
}

+ (instancetype)slotWithObject:(id)object weak:(BOOL)isWeak hash:(NSUInteger)hash
{
    return [self slotWithObject:object weak:isWeak opaque:NO hash:hash];
}

- (id)object
{
    if (isOpaque || !isWeak)
        return strong;
    return [objc_loadWeakRetained(&weak) autorelease];
}

- (void)dealloc
{
    if (isWeak)
        objc_storeWeak(&weak, nil);
    if (!isOpaque)
        [strong release];
    [super dealloc];
}

@end

// a set of members found by hash, then equality or identity
@interface _PDTableStore : NSObject {
    NSMutableDictionary *buckets;
    BOOL weakMembers, opaqueMembers, byIdentity, isCString, copyIn;
}
- (instancetype)initWithOptions:(NSPointerFunctionsOptions)options;
- (id)find:(id)member;
- (void)add:(id)member;
- (void)remove:(id)member;
- (void)prune;
- (NSArray *)members;
- (NSUInteger)count;
- (void)removeAll;
@end

@implementation _PDTableStore

- (instancetype)initWithOptions:(NSPointerFunctionsOptions)options
{
    if ((self = [super init])) {
        buckets = [[NSMutableDictionary alloc] initWithCapacity:0];
        NSUInteger mem = options & 0xff;
        NSUInteger pers = options & 0xff00;
        weakMembers = (mem == NSPointerFunctionsWeakMemory);
        isCString = (pers == NSPointerFunctionsCStringPersonality);
        opaqueMembers = (mem == NSPointerFunctionsOpaqueMemory ||
                         mem == NSPointerFunctionsMallocMemory ||
                         mem == NSPointerFunctionsMachVirtualMemory ||
                         pers == NSPointerFunctionsIntegerPersonality ||
                         isCString);
        byIdentity = (pers == NSPointerFunctionsObjectPointerPersonality ||
                      pers == NSPointerFunctionsOpaquePersonality ||
                      pers == NSPointerFunctionsIntegerPersonality);
        copyIn = !opaqueMembers && ((options & NSPointerFunctionsCopyIn) != 0);
    }
    return self;
}

- (void)dealloc
{
    [buckets release];
    [super dealloc];
}

- (NSUInteger)hashOf:(id)member
{
    if (isCString) {
        if (member == nil) return 0;
        const unsigned char *c = (const unsigned char *)member;
        NSUInteger h = 5381;
        while (*c) h = ((h << 5) + h) ^ *c++;
        return h;
    }
    return byIdentity ? (NSUInteger)member >> 4 : [member hash];
}

- (BOOL)slot:(_PDTableSlot *)slot matches:(id)member
{
    id object = [slot object];

    if (object == nil)
        return NO;
    if (object == member)
        return YES;
    if (isCString)
        return member != nil && strcmp((const char *)object, (const char *)member) == 0;
    return !byIdentity && [object isEqual:member];
}

- (_PDTableSlot *)slotFor:(id)member
{
    NSArray *chain = [buckets objectForKey:[NSNumber numberWithUnsignedInteger:[self hashOf:member]]];

    for (_PDTableSlot *slot in chain)
        if ([self slot:slot matches:member])
            return slot;
    return nil;
}

- (id)find:(id)member
{
    return [[self slotFor:member] object];
}

- (void)add:(id)member
{
    if (member == nil)
        return;
    _PDTableSlot *slot = [self slotFor:member];
    NSNumber *key = [NSNumber numberWithUnsignedInteger:[self hashOf:member]];
    NSMutableArray *chain = [buckets objectForKey:key];

    id stored = copyIn ? [[member copy] autorelease] : member;
    if (slot != nil) {
        // the member is replaced, as when an equal one is set again
        NSUInteger at = [chain indexOfObjectIdenticalTo:slot];
        [chain replaceObjectAtIndex:at withObject:[_PDTableSlot slotWithObject:stored weak:weakMembers opaque:opaqueMembers hash:slot->hashValue]];
        return;
    }
    if (chain == nil) {
        chain = [NSMutableArray arrayWithCapacity:1];
        [buckets setObject:chain forKey:key];
    }
    [chain addObject:[_PDTableSlot slotWithObject:stored weak:weakMembers opaque:opaqueMembers hash:[self hashOf:member]]];
}

- (void)remove:(id)member
{
    NSNumber *key = [NSNumber numberWithUnsignedInteger:[self hashOf:member]];
    NSMutableArray *chain = [buckets objectForKey:key];
    _PDTableSlot *slot = [self slotFor:member];

    if (slot == nil)
        return;
    [chain removeObjectIdenticalTo:slot];
    if ([chain count] == 0)
        [buckets removeObjectForKey:key];
}

// drops members whose object has gone
- (void)prune
{
    if (!weakMembers)
        return;
    for (NSNumber *key in [buckets allKeys]) {
        NSMutableArray *chain = [buckets objectForKey:key];
        for (NSUInteger i = [chain count]; i > 0; i--)
            if ([[chain objectAtIndex:i - 1] object] == nil)
                [chain removeObjectAtIndex:i - 1];
        if ([chain count] == 0)
            [buckets removeObjectForKey:key];
    }
}

- (NSArray *)members
{
    NSMutableArray *all = [NSMutableArray arrayWithCapacity:0];

    for (NSArray *chain in [buckets allValues])
        for (_PDTableSlot *slot in chain) {
            id object = [slot object];
            if (object != nil)
                [all addObject:object];
        }
    return all;
}

- (NSUInteger)count
{
    [self prune];
    NSUInteger n = 0;
    for (NSArray *chain in [buckets allValues])
        n += [chain count];
    return n;
}

- (void)removeAll
{
    [buckets removeAllObjects];
}

@end

// map table: the keys go in a store, each value is held beside its key slot
@interface _PDObjectMapTable : NSMapTable {
    _PDTableStore *keys;
    NSPointerFunctionsOptions keyOptions;
    NSPointerFunctionsOptions valueOptions;
    NSMutableDictionary *values;
}
@end

@implementation _PDObjectMapTable

- (instancetype)initWithKeyOptions:(NSPointerFunctionsOptions)kOptions valueOptions:(NSPointerFunctionsOptions)valOptions
{
    if ((self = [super init])) {
        keys = [[_PDTableStore alloc] initWithOptions:kOptions];
        values = [[NSMutableDictionary alloc] initWithCapacity:0];
        keyOptions = kOptions;
        valueOptions = valOptions;
    }
    return self;
}

- (id)copyWithZone:(NSZone *)zone
{
    (void)zone;
    _PDObjectMapTable *copy = [[_PDObjectMapTable alloc] initWithKeyOptions:keyOptions valueOptions:valueOptions];
    for (id k in [keys members]) {
        id v = [self objectForKey:k];
        if (v != nil)
            [copy setObject:v forKey:k];
    }
    return copy;
}

- (void)dealloc
{
    [keys release];
    [values release];
    [super dealloc];
}

- (id)canonicalKey:(id)key
{
    return [keys find:key];
}

- (NSNumber *)handleFor:(id)key
{
    id found = [keys find:key];

    return found == nil ? nil : [NSNumber numberWithUnsignedInteger:(NSUInteger)found];
}

- (id)objectForKey:(id)key
{
    NSNumber *handle = [self handleFor:key];
    if (handle == nil)
        return nil;
    return [[values objectForKey:handle] object];
}

- (void)setObject:(id)object forKey:(id)key
{
    if (key == nil)
        [NSException raise:NSInvalidArgumentException format:@"NSMapTable: nil key"];
    if (object == nil) {
        [self removeObjectForKey:key];
        return;
    }
    id canonical = [keys find:key];
    if (canonical == nil) {
        [keys add:key];
        canonical = [keys find:key];
    }
    NSUInteger vmem = valueOptions & 0xff;
    NSUInteger vpers = valueOptions & 0xff00;
    BOOL weakValue = (vmem == NSPointerFunctionsWeakMemory);
    BOOL opaqueValue = (vmem == NSPointerFunctionsOpaqueMemory ||
                        vmem == NSPointerFunctionsMallocMemory ||
                        vmem == NSPointerFunctionsMachVirtualMemory ||
                        vpers == NSPointerFunctionsIntegerPersonality ||
                        vpers == NSPointerFunctionsCStringPersonality);
    id stored = (!opaqueValue && (valueOptions & NSPointerFunctionsCopyIn)) ? [[object copy] autorelease] : object;
    [values setObject:[_PDTableSlot slotWithObject:stored weak:weakValue opaque:opaqueValue hash:0]
               forKey:[NSNumber numberWithUnsignedInteger:(NSUInteger)canonical]];
}

- (void)removeObjectForKey:(id)key
{
    NSNumber *handle = [self handleFor:key];
    if (handle == nil)
        return;
    [values removeObjectForKey:handle];
    [keys remove:key];
}

- (void)removeAllObjects
{
    [values removeAllObjects];
    [keys removeAll];
}

// weak keys or values that died leave no entry behind
- (void)compact
{
    for (id key in [keys members]) {
        NSNumber *handle = [NSNumber numberWithUnsignedInteger:(NSUInteger)key];
        _PDTableSlot *slot = [values objectForKey:handle];
        if (slot != nil && [slot object] == nil) {
            [values removeObjectForKey:handle];
            [keys remove:key];
        }
    }
    [keys prune];
    // a value whose key has gone must not answer for a new object at the same address
    NSMutableSet *live = [NSMutableSet setWithCapacity:0];
    for (id key in [keys members])
        [live addObject:[NSNumber numberWithUnsignedInteger:(NSUInteger)key]];
    for (NSNumber *handle in [values allKeys])
        if (![live containsObject:handle])
            [values removeObjectForKey:handle];
}

- (NSUInteger)count
{
    [self compact];
    return [values count];
}

- (NSEnumerator *)keyEnumerator
{
    [self compact];
    return [[keys members] objectEnumerator];
}

- (NSEnumerator *)objectEnumerator
{
    [self compact];
    NSMutableArray *all = [NSMutableArray arrayWithCapacity:0];
    for (id key in [keys members]) {
        id value = [self objectForKey:key];
        if (value != nil)
            [all addObject:value];
    }
    return [all objectEnumerator];
}

- (NSDictionary *)dictionaryRepresentation
{
    [self compact];
    NSMutableDictionary *d = [NSMutableDictionary dictionaryWithCapacity:0];
    for (id key in [keys members]) {
        id value = [self objectForKey:key];
        if (value != nil)
            [d setObject:value forKey:key];
    }
    return d;
}

@end

@implementation NSMapTable (NSObjectTable)

+ (id)mapTableWithKeyOptions:(NSPointerFunctionsOptions)keyOptions valueOptions:(NSPointerFunctionsOptions)valueOptions
{
    return [[[_PDObjectMapTable alloc] initWithKeyOptions:keyOptions valueOptions:valueOptions] autorelease];
}

+ (id)strongToStrongObjectsMapTable
{
    return [self mapTableWithKeyOptions:NSPointerFunctionsStrongMemory valueOptions:NSPointerFunctionsStrongMemory];
}

+ (id)weakToStrongObjectsMapTable
{
    return [self mapTableWithKeyOptions:NSPointerFunctionsWeakMemory valueOptions:NSPointerFunctionsStrongMemory];
}

+ (id)strongToWeakObjectsMapTable
{
    return [self mapTableWithKeyOptions:NSPointerFunctionsStrongMemory valueOptions:NSPointerFunctionsWeakMemory];
}

+ (id)weakToWeakObjectsMapTable
{
    return [self mapTableWithKeyOptions:NSPointerFunctionsWeakMemory valueOptions:NSPointerFunctionsWeakMemory];
}

- (id)initWithKeyOptions:(NSPointerFunctionsOptions)keyOptions valueOptions:(NSPointerFunctionsOptions)valueOptions capacity:(NSUInteger)initialCapacity
{
    [self release];
    return [[_PDObjectMapTable alloc] initWithKeyOptions:keyOptions valueOptions:valueOptions];
}

- (id)objectForKey:(id)key { return nil; }
- (void)setObject:(id)object forKey:(id)key {}
- (void)removeObjectForKey:(id)key {}
- (void)removeAllObjects {}
- (NSUInteger)count { return NSCountMapTable(self); }
- (NSEnumerator *)keyEnumerator { return [NSAllMapTableKeys(self) objectEnumerator]; }
- (NSEnumerator *)objectEnumerator { return [NSAllMapTableValues(self) objectEnumerator]; }
- (NSDictionary *)dictionaryRepresentation { return [NSDictionary dictionary]; }

// the keys, as for a dictionary
- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained [])buffer count:(NSUInteger)len
{
    return PDEnumerateSnapshot([[self keyEnumerator] allObjects], state, buffer, len);
}

@end

@interface _PDObjectHashTable : NSHashTable {
    _PDTableStore *store;
    NSPointerFunctionsOptions _options;
}
@end

@implementation _PDObjectHashTable

- (instancetype)initWithOptions:(NSPointerFunctionsOptions)options
{
    if ((self = [super init])) {
        _options = options;
        store = [[_PDTableStore alloc] initWithOptions:options];
    }
    return self;
}

- (id)copyWithZone:(NSZone *)zone
{
    (void)zone;
    _PDObjectHashTable *copy = [[_PDObjectHashTable alloc] initWithOptions:_options];
    for (id obj in [self allObjects]) {
        [copy addObject:obj];
    }
    return copy;
}

- (void)dealloc
{
    [store release];
    [super dealloc];
}

- (void)addObject:(id)object { [store add:object]; }
- (void)removeObject:(id)object { [store remove:object]; }
- (void)removeAllObjects { [store removeAll]; }
- (BOOL)containsObject:(id)object { return [store find:object] != nil; }
- (id)member:(id)object { return [store find:object]; }
- (NSUInteger)count { return [store count]; }
- (NSArray *)allObjects { [store prune]; return [store members]; }
- (id)anyObject { return ([store count] ? [[store members] objectAtIndex:0] : nil); }
- (NSEnumerator *)objectEnumerator { return [[self allObjects] objectEnumerator]; }
- (NSSet *)setRepresentation { return [NSSet setWithArray:[self allObjects]]; }

@end

@implementation NSHashTable (NSObjectTable)

+ (id)hashTableWithOptions:(NSPointerFunctionsOptions)options
{
    return [[[_PDObjectHashTable alloc] initWithOptions:options] autorelease];
}

+ (id)weakObjectsHashTable
{
    return [self hashTableWithOptions:NSPointerFunctionsWeakMemory];
}

+ (id)hashTableWithWeakObjects { return [self weakObjectsHashTable]; }

- (id)initWithOptions:(NSPointerFunctionsOptions)options capacity:(NSUInteger)initialCapacity
{
    [self release];
    return [[_PDObjectHashTable alloc] initWithOptions:options];
}

- (void)addObject:(id)object {}
- (void)removeObject:(id)object {}
- (void)removeAllObjects {}
- (BOOL)containsObject:(id)object { return NO; }
- (id)member:(id)object { return nil; }
- (NSUInteger)count { return NSCountHashTable(self); }
- (NSArray *)allObjects { return NSAllHashTableObjects(self); }
- (id)anyObject { return ([[self allObjects] count] ? [[self allObjects] objectAtIndex:0] : nil); }
- (NSEnumerator *)objectEnumerator { return [[self allObjects] objectEnumerator]; }
- (NSSet *)setRepresentation { return [NSSet setWithArray:[self allObjects]]; }

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained [])buffer count:(NSUInteger)len
{
    return PDEnumerateSnapshot([self allObjects], state, buffer, len);
}

@end
