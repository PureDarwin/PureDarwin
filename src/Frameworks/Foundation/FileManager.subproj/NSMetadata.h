/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSMetadata_h
#define NSMetadata_h

#import <Foundation/NSDate.h>
#import <Foundation/NSNotification.h>
#import <Foundation/NSObject.h>

@class NSArray<ObjectType>, NSDictionary<KeyType, ObjectType>, NSMutableArray, NSOperationQueue, NSPredicate, NSSortDescriptor, NSString, NSURL;
@protocol NSMetadataQueryDelegate;

NS_ASSUME_NONNULL_BEGIN

FOUNDATION_EXPORT NSNotificationName const NSMetadataQueryDidStartGatheringNotification;
FOUNDATION_EXPORT NSNotificationName const NSMetadataQueryGatheringProgressNotification;
FOUNDATION_EXPORT NSNotificationName const NSMetadataQueryDidFinishGatheringNotification;
FOUNDATION_EXPORT NSNotificationName const NSMetadataQueryDidUpdateNotification;

FOUNDATION_EXPORT NSString *const NSMetadataQueryUserHomeScope;
FOUNDATION_EXPORT NSString *const NSMetadataQueryLocalComputerScope;
FOUNDATION_EXPORT NSString *const NSMetadataQueryIndexedLocalComputerScope;
FOUNDATION_EXPORT NSString *const NSMetadataQueryNetworkScope;

FOUNDATION_EXPORT NSString *const NSMetadataItemFSNameKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemDisplayNameKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemPathKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemURLKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemFSSizeKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemFSCreationDateKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemFSContentChangeDateKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemContentTypeKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemContentTypeTreeKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemContentCreationDateKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemContentModificationDateKey;
FOUNDATION_EXPORT NSString *const NSMetadataItemAttributeChangeDateKey;

// what is known about a file, read from the file when it is asked for
@interface NSMetadataItem : NSObject {
    NSURL *_url;
}
- (nullable instancetype)initWithURL:(NSURL *)url;
- (nullable id)valueForAttribute:(NSString *)key;
- (nullable NSDictionary<NSString *, id> *)valuesForAttributes:(NSArray<NSString *> *)keys;
@property (readonly, copy) NSArray<NSString *> *attributes;
@end

@interface NSMetadataQueryAttributeValueTuple : NSObject {
    NSString *_attribute;
    id _value;
    NSUInteger _count;
}
@property (readonly, copy) NSString *attribute;
@property (nullable, readonly, retain) id value;
@property (readonly) NSUInteger count;
@end

@interface NSMetadataQueryResultGroup : NSObject {
    NSString *_attribute;
    id _value;
    NSArray *_results;
    NSArray *_subgroups;
}
@property (readonly, copy) NSString *attribute;
@property (readonly, retain) id value;
@property (nullable, readonly, copy) NSArray<NSMetadataQueryResultGroup *> *subgroups;
@property (readonly) NSUInteger resultCount;
- (id)resultAtIndex:(NSUInteger)idx;
@property (readonly, copy) NSArray *results;
@end

// PureDarwin keeps no metadata index, so a query walks the files of its scopes
// it gathers once and does not watch for later changes
@interface NSMetadataQuery : NSObject {
    id<NSMetadataQueryDelegate> _delegate;
    NSPredicate *_predicate;
    NSArray *_sortDescriptors;
    NSArray *_valueListAttributes;
    NSArray *_groupingAttributes;
    NSArray *_searchScopes;
    NSArray *_searchItems;
    NSOperationQueue *_operationQueue;
    NSTimeInterval _notificationBatchingInterval;
    NSMutableArray *_results;
    id _run;
    NSUInteger _disabled;
    BOOL _started;
    BOOL _gathering;
    BOOL _stopped;
}
@property (nullable, assign) id<NSMetadataQueryDelegate> delegate;
@property (nullable, copy) NSPredicate *predicate;
@property (copy) NSArray<NSSortDescriptor *> *sortDescriptors;
@property (copy) NSArray<NSString *> *valueListAttributes;
@property (nullable, copy) NSArray<NSString *> *groupingAttributes;
@property NSTimeInterval notificationBatchingInterval;
@property (copy) NSArray *searchScopes;
@property (nullable, copy) NSArray *searchItems;
@property (nullable, retain) NSOperationQueue *operationQueue;

- (BOOL)startQuery;
- (void)stopQuery;
@property (readonly, getter=isStarted) BOOL started;
@property (readonly, getter=isGathering) BOOL gathering;
@property (readonly, getter=isStopped) BOOL stopped;

- (void)disableUpdates;
- (void)enableUpdates;

@property (readonly) NSUInteger resultCount;
- (id)resultAtIndex:(NSUInteger)idx;
- (void)enumerateResultsUsingBlock:(void (^)(id result, NSUInteger idx, BOOL *stop))block;
- (void)enumerateResultsWithOptions:(NSEnumerationOptions)opts usingBlock:(void (^)(id result, NSUInteger idx, BOOL *stop))block;
@property (readonly, copy) NSArray *results;
- (NSUInteger)indexOfResult:(id)result;
@property (readonly, copy) NSDictionary<NSString *, NSArray<NSMetadataQueryAttributeValueTuple *> *> *valueLists;
@property (readonly, copy) NSArray<NSMetadataQueryResultGroup *> *groupedResults;
- (nullable id)valueOfAttribute:(NSString *)attrName forResultAtIndex:(NSUInteger)idx;
@end

@protocol NSMetadataQueryDelegate <NSObject>
@optional
- (id)metadataQuery:(NSMetadataQuery *)query replacementObjectForResultObject:(NSMetadataItem *)result;
- (id)metadataQuery:(NSMetadataQuery *)query replacementValueForAttribute:(NSString *)attrName value:(id)attrValue;
@end

NS_ASSUME_NONNULL_END

#endif /* NSMetadata_h */
