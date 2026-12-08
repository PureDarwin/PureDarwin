/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// differences between arrays: the longest common subsequence stays, every other element is a removal or an insertion

#import <Foundation/NSOrderedCollectionDifference.h>
#import <Foundation/NSException.h>
#import <Foundation/NSString.h>
#import <Foundation/NSNumber.h>
#include <stdlib.h>

@implementation NSOrderedCollectionChange

@synthesize object = _object, changeType = _changeType, index = _index, associatedIndex = _associatedIndex;

+ (NSOrderedCollectionChange *)changeWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index {
    return [[[self alloc] initWithObject:anObject type:type index:index] autorelease];
}

+ (NSOrderedCollectionChange *)changeWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index associatedIndex:(NSUInteger)associatedIndex {
    return [[[self alloc] initWithObject:anObject type:type index:index associatedIndex:associatedIndex] autorelease];
}

- (instancetype)initWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index {
    return [self initWithObject:anObject type:type index:index associatedIndex:NSNotFound];
}

- (instancetype)initWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index associatedIndex:(NSUInteger)associatedIndex {
    if ((self = [super init]) != nil) {
        _object = [anObject retain];
        _changeType = type;
        _index = index;
        _associatedIndex = associatedIndex;
    }
    return self;
}

- (void)dealloc {
    [_object release];
    [super dealloc];
}

- (BOOL)isEqual:(id)other {
    NSOrderedCollectionChange *change = other;

    if (![other isKindOfClass:[NSOrderedCollectionChange class]])
        return NO;
    return _changeType == change->_changeType && _index == change->_index && _associatedIndex == change->_associatedIndex &&
           (_object == change->_object || [_object isEqual:change->_object]);
}

- (NSUInteger)hash {
    return _index * 31 + (NSUInteger)_changeType + [_object hash];
}

@end

@implementation NSOrderedCollectionDifference

@synthesize insertions = _insertions, removals = _removals;

// removals run from the highest index down and insertions from the lowest up, the order a difference applies in
static NSArray *sorted(NSArray *changes, BOOL ascending) {
    return [changes sortedArrayUsingComparator:^NSComparisonResult(NSOrderedCollectionChange *a, NSOrderedCollectionChange *b) {
        if ([a index] == [b index])
            return NSOrderedSame;
        return ([a index] < [b index]) == ascending ? NSOrderedAscending : NSOrderedDescending;
    }];
}

- (instancetype)initWithChanges:(NSArray *)changes {
    if ((self = [super init]) != nil) {
        NSMutableArray *ins = [NSMutableArray array], *rem = [NSMutableArray array];

        for (NSOrderedCollectionChange *change in changes)
            [[change changeType] == NSCollectionChangeInsert ? ins : rem addObject:change];
        _insertions = [sorted(ins, YES) copy];
        _removals = [sorted(rem, NO) copy];
    }
    return self;
}

- (instancetype)initWithInsertIndexes:(NSIndexSet *)inserts insertedObjects:(NSArray *)insertedObjects removeIndexes:(NSIndexSet *)removes
                       removedObjects:(NSArray *)removedObjects additionalChanges:(NSArray *)changes {
    NSMutableArray *all = [NSMutableArray arrayWithArray:changes];
    NSUInteger i = 0;

    for (NSUInteger index = [inserts firstIndex]; index != NSNotFound; index = [inserts indexGreaterThanIndex:index], i++)
        [all addObject:[NSOrderedCollectionChange changeWithObject:insertedObjects != nil ? [insertedObjects objectAtIndex:i] : nil
                                                              type:NSCollectionChangeInsert index:index]];
    i = 0;
    for (NSUInteger index = [removes firstIndex]; index != NSNotFound; index = [removes indexGreaterThanIndex:index], i++)
        [all addObject:[NSOrderedCollectionChange changeWithObject:removedObjects != nil ? [removedObjects objectAtIndex:i] : nil
                                                              type:NSCollectionChangeRemove index:index]];
    return [self initWithChanges:all];
}

- (instancetype)initWithInsertIndexes:(NSIndexSet *)inserts insertedObjects:(NSArray *)insertedObjects removeIndexes:(NSIndexSet *)removes removedObjects:(NSArray *)removedObjects {
    return [self initWithInsertIndexes:inserts insertedObjects:insertedObjects removeIndexes:removes removedObjects:removedObjects additionalChanges:nil];
}

- (void)dealloc {
    [_insertions release];
    [_removals release];
    [super dealloc];
}

- (BOOL)hasChanges {
    return [_insertions count] > 0 || [_removals count] > 0;
}

- (NSOrderedCollectionDifference *)differenceByTransformingChangesWithBlock:(NSOrderedCollectionChange *(^)(NSOrderedCollectionChange *change))block {
    NSMutableArray *changes = [NSMutableArray array];

    for (NSOrderedCollectionChange *change in self) {
        NSOrderedCollectionChange *replaced = block(change);

        if (replaced != nil)
            [changes addObject:replaced];
    }
    return [[[NSOrderedCollectionDifference alloc] initWithChanges:changes] autorelease];
}

- (NSOrderedCollectionDifference *)inverseDifference {
    return [self differenceByTransformingChangesWithBlock:^NSOrderedCollectionChange *(NSOrderedCollectionChange *change) {
        return [NSOrderedCollectionChange changeWithObject:[change object]
                                                      type:[change changeType] == NSCollectionChangeInsert ? NSCollectionChangeRemove : NSCollectionChangeInsert
                                                     index:[change index] associatedIndex:[change associatedIndex]];
    }];
}

- (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state objects:(id __unsafe_unretained [])buffer count:(NSUInteger)len {
    NSArray *all = [_removals arrayByAddingObjectsFromArray:_insertions];

    if (state->state == 0) {
        state->extra[0] = (unsigned long)all;
        state->mutationsPtr = &state->extra[1];
    }
    NSUInteger total = [all count], n = 0;

    while (n < len && state->state + n < total) {
        buffer[n] = [all objectAtIndex:state->state + n];
        n++;
    }
    state->itemsPtr = buffer;
    state->state += n;
    return n;
}

@end

@implementation NSArray (NSArrayDiffing)

- (NSOrderedCollectionDifference *)differenceFromArray:(NSArray *)other withOptions:(NSOrderedCollectionDifferenceCalculationOptions)options
                                  usingEquivalenceTest:(BOOL (^)(id obj1, id obj2))test {
    NSUInteger n = [other count], m = [self count];
    NSUInteger *lcs = calloc((n + 1) * (m + 1), sizeof(NSUInteger));
    BOOL *keptOld = calloc(n ? n : 1, sizeof(BOOL)), *keptNew = calloc(m ? m : 1, sizeof(BOOL));
    NSMutableArray *changes = [NSMutableArray array];

    // lcs[i][j] is the length of the common subsequence of other[i...] and self[j...]
    for (NSUInteger i = n; i-- > 0;)
        for (NSUInteger j = m; j-- > 0;) {
            id a = [other objectAtIndex:i], b = [self objectAtIndex:j];
            BOOL same = test != nil ? test(a, b) : (a == b || [a isEqual:b]);

            lcs[i * (m + 1) + j] = same ? lcs[(i + 1) * (m + 1) + j + 1] + 1
                                        : MAX(lcs[(i + 1) * (m + 1) + j], lcs[i * (m + 1) + j + 1]);
        }
    for (NSUInteger i = 0, j = 0; i < n && j < m;) {
        id a = [other objectAtIndex:i], b = [self objectAtIndex:j];
        BOOL same = test != nil ? test(a, b) : (a == b || [a isEqual:b]);

        if (same) {
            keptOld[i++] = keptNew[j++] = YES;
        } else if (lcs[(i + 1) * (m + 1) + j] >= lcs[i * (m + 1) + j + 1]) {
            i++;
        } else {
            j++;
        }
    }
    for (NSUInteger i = 0; i < n; i++)
        if (!keptOld[i] && !(options & NSOrderedCollectionDifferenceCalculationOmitRemovedObjects))
            [changes addObject:[NSOrderedCollectionChange changeWithObject:[other objectAtIndex:i] type:NSCollectionChangeRemove index:i]];
    for (NSUInteger j = 0; j < m; j++)
        if (!keptNew[j] && !(options & NSOrderedCollectionDifferenceCalculationOmitInsertedObjects))
            [changes addObject:[NSOrderedCollectionChange changeWithObject:[self objectAtIndex:j] type:NSCollectionChangeInsert index:j]];
    free(lcs);
    free(keptOld);
    free(keptNew);

    if (options & NSOrderedCollectionDifferenceCalculationInferMoves) {
        // a removal and an insertion of the same object become one move, each naming the other's index
        NSMutableArray *paired = [NSMutableArray array];
        NSMutableIndexSet *used = [NSMutableIndexSet indexSet];

        for (NSUInteger a = 0; a < [changes count]; a++) {
            NSOrderedCollectionChange *removal = [changes objectAtIndex:a];

            if ([removal changeType] != NSCollectionChangeRemove || [used containsIndex:a])
                continue;
            for (NSUInteger c = 0; c < [changes count]; c++) {
                NSOrderedCollectionChange *insertion = [changes objectAtIndex:c];

                if ([insertion changeType] != NSCollectionChangeInsert || [used containsIndex:c])
                    continue;
                BOOL same = test != nil ? test([removal object], [insertion object]) : [[removal object] isEqual:[insertion object]];

                if (same) {
                    [used addIndex:a];
                    [used addIndex:c];
                    [paired addObject:[NSOrderedCollectionChange changeWithObject:[removal object] type:NSCollectionChangeRemove index:[removal index] associatedIndex:[insertion index]]];
                    [paired addObject:[NSOrderedCollectionChange changeWithObject:[insertion object] type:NSCollectionChangeInsert index:[insertion index] associatedIndex:[removal index]]];
                    break;
                }
            }
        }
        for (NSUInteger a = 0; a < [changes count]; a++)
            if (![used containsIndex:a])
                [paired addObject:[changes objectAtIndex:a]];
        changes = paired;
    }
    return [[[NSOrderedCollectionDifference alloc] initWithChanges:changes] autorelease];
}

- (NSOrderedCollectionDifference *)differenceFromArray:(NSArray *)other withOptions:(NSOrderedCollectionDifferenceCalculationOptions)options {
    return [self differenceFromArray:other withOptions:options usingEquivalenceTest:nil];
}

- (NSOrderedCollectionDifference *)differenceFromArray:(NSArray *)other {
    return [self differenceFromArray:other withOptions:0 usingEquivalenceTest:nil];
}

- (NSArray *)arrayByApplyingDifference:(NSOrderedCollectionDifference *)difference {
    NSMutableArray *result = [NSMutableArray arrayWithArray:self];

    for (NSOrderedCollectionChange *removal in [difference removals]) {
        if ([removal index] >= [result count])
            return nil;
        [result removeObjectAtIndex:[removal index]];
    }
    for (NSOrderedCollectionChange *insertion in [difference insertions]) {
        if ([insertion index] > [result count])
            return nil;
        [result insertObject:[insertion object] atIndex:[insertion index]];
    }
    return result;
}

@end
