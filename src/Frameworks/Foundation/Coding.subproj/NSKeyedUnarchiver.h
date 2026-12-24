/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#if !defined(__FOUNDATION_NSKEYEDUNARCHIVER__)
#define __FOUNDATION_NSKEYEDUNARCHIVER__ 1

#import <Foundation/NSCoder.h>

@class NSData, NSMutableArray, NSError, NSSet, NSArray, NSDictionary;

/* Decoding half of the property-list-backed keyed archive format. */
@class NSMutableDictionary;

NS_ASSUME_NONNULL_BEGIN


@interface NSKeyedUnarchiver : NSCoder
{
@public
    NSData *_data;
    NSMutableArray *_containers;
    id _root;
    NSMutableDictionary *_classes;
    id _delegate;
    NSArray *_objectList;       // $objects of a real keyed archive, nil for PD's own form
    NSMutableDictionary *_decoded;
    BOOL _requiresSecureCoding;
    NSInteger _failurePolicy;
    NSError *_error;
}

+ (nullable id)unarchiveObjectWithData:(NSData *)data;
+ (nullable id)unarchiveObjectWithFile:(NSString *)path;
+ (nullable id)unarchivedObjectOfClass:(Class)cls fromData:(NSData *)data error:(NSError * _Nullable * _Nullable)error;
+ (nullable id)unarchivedObjectOfClasses:(NSSet *)classes fromData:(NSData *)data error:(NSError * _Nullable * _Nullable)error;
+ (nullable NSArray *)unarchivedArrayOfObjectsOfClass:(Class)cls fromData:(NSData *)data error:(NSError * _Nullable * _Nullable)error;
+ (nullable NSDictionary *)unarchivedDictionaryWithKeysOfClass:(Class)keyClass objectsOfClass:(Class)objectClass fromData:(NSData *)data error:(NSError * _Nullable * _Nullable)error;
+ (nullable id)unarchiveTopLevelObjectWithData:(NSData *)data error:(NSError * _Nullable * _Nullable)error;

+ (void)setClass:(Class)cls forClassName:(NSString *)name;
+ (Class)classForClassName:(NSString *)name;

- (void)setClass:(Class)cls forClassName:(NSString *)name;
- (Class)classForClassName:(NSString *)name;
- (void)setDelegate:(id)delegate;
- (id)delegate;

- (id)initForReadingWithData:(NSData *)data;
- (nullable id)initForReadingFromData:(NSData *)data error:(NSError * _Nullable * _Nullable)error;

- (BOOL)requiresSecureCoding;
- (void)setRequiresSecureCoding:(BOOL)flag;
- (NSDecodingFailurePolicy)decodingFailurePolicy;
- (void)setDecodingFailurePolicy:(NSDecodingFailurePolicy)policy;
- (nullable id)decodeTopLevelObjectForKey:(NSString *)key error:(NSError * _Nullable * _Nullable)error;
- (nullable id)decodeTopLevelObjectOfClass:(Class)cls forKey:(NSString *)key error:(NSError * _Nullable * _Nullable)error;
- (nullable id)decodeTopLevelObjectOfClasses:(NSSet *)classes forKey:(NSString *)key error:(NSError * _Nullable * _Nullable)error;

- (void)replaceObject:(id)object withObject:(id)replacement;
- (void)finishDecoding;

- (const uint8_t *)decodeBytesForKey:(NSString *)key returnedLength:(NSUInteger *)length;

@end


NS_ASSUME_NONNULL_END

#endif /* ! __FOUNDATION_NSKEYEDUNARCHIVER__ */
