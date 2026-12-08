/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSOrderedCollectionDifference_h
#define NSOrderedCollectionDifference_h

#import <Foundation/NSObject.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSIndexSet.h>

NS_ASSUME_NONNULL_BEGIN


typedef NS_ENUM(NSInteger, NSCollectionChangeType) {
    NSCollectionChangeInsert = 0,
    NSCollectionChangeRemove = 1,
};

typedef NS_OPTIONS(NSUInteger, NSOrderedCollectionDifferenceCalculationOptions) {
    NSOrderedCollectionDifferenceCalculationOmitInsertedObjects = (1 << 0),
    NSOrderedCollectionDifferenceCalculationOmitRemovedObjects = (1 << 1),
    NSOrderedCollectionDifferenceCalculationInferMoves = (1 << 2),
};

/* One insertion or removal. A move is an insertion and a removal that name each other's index. */
@interface NSOrderedCollectionChange : NSObject {
    id _object;
    NSCollectionChangeType _changeType;
    NSUInteger _index;
    NSUInteger _associatedIndex;
}

+ (NSOrderedCollectionChange *)changeWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index;
+ (NSOrderedCollectionChange *)changeWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index associatedIndex:(NSUInteger)associatedIndex;
- (instancetype)initWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index;
- (instancetype)initWithObject:(id)anObject type:(NSCollectionChangeType)type index:(NSUInteger)index associatedIndex:(NSUInteger)associatedIndex;

@property (readonly, retain) id object;
@property (readonly) NSCollectionChangeType changeType;
@property (readonly) NSUInteger index;
@property (readonly) NSUInteger associatedIndex;

@end

/* The changes that turn one ordered collection into another. Removals count from the original, insertions from the result. */
@interface NSOrderedCollectionDifference : NSObject <NSFastEnumeration> {
    NSArray *_insertions;
    NSArray *_removals;
}

- (instancetype)initWithChanges:(NSArray *)changes;
- (instancetype)initWithInsertIndexes:(NSIndexSet *)inserts insertedObjects:(NSArray *)insertedObjects removeIndexes:(NSIndexSet *)removes removedObjects:(NSArray *)removedObjects additionalChanges:(NSArray *)changes;
- (instancetype)initWithInsertIndexes:(NSIndexSet *)inserts insertedObjects:(NSArray *)insertedObjects removeIndexes:(NSIndexSet *)removes removedObjects:(NSArray *)removedObjects;

@property (readonly, copy) NSArray *insertions;
@property (readonly, copy) NSArray *removals;
@property (readonly) BOOL hasChanges;

- (NSOrderedCollectionDifference *)differenceByTransformingChangesWithBlock:(NSOrderedCollectionChange *(^)(NSOrderedCollectionChange *change))block;
- (NSOrderedCollectionDifference *)inverseDifference;

@end

@interface NSArray (NSArrayDiffing)
- (NSOrderedCollectionDifference *)differenceFromArray:(NSArray *)other withOptions:(NSOrderedCollectionDifferenceCalculationOptions)options usingEquivalenceTest:(BOOL (^)(id obj1, id obj2))block;
- (NSOrderedCollectionDifference *)differenceFromArray:(NSArray *)other withOptions:(NSOrderedCollectionDifferenceCalculationOptions)options;
- (NSOrderedCollectionDifference *)differenceFromArray:(NSArray *)other;
- (NSArray *)arrayByApplyingDifference:(NSOrderedCollectionDifference *)difference;
@end


NS_ASSUME_NONNULL_END

#endif /* NSOrderedCollectionDifference_h */
