/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSKeyedArchiver_h
#define NSKeyedArchiver_h

#import <Foundation/NSCoder.h>
#import <Foundation/NSKeyedUnarchiver.h>

#import <Foundation/NSPropertyListSerialization.h>
#include <CoreFoundation/CFDictionary.h>

@class NSData, NSMutableArray, NSMutableData, NSMutableDictionary, NSMutableIndexSet, NSError, NSKeyedArchiver;

NS_ASSUME_NONNULL_BEGIN


FOUNDATION_EXPORT NSString *const NSKeyedArchiveRootObjectKey;

@protocol NSKeyedArchiverDelegate <NSObject>
@optional
- (nullable id)archiver:(NSKeyedArchiver *)archiver willEncodeObject:(id)object;
- (void)archiver:(NSKeyedArchiver *)archiver didEncodeObject:(nullable id)object;
- (void)archiver:(NSKeyedArchiver *)archiver willReplaceObject:(nullable id)object withObject:(nullable id)newObject;
- (void)archiverWillFinish:(NSKeyedArchiver *)archiver;
- (void)archiverDidFinish:(NSKeyedArchiver *)archiver;
@end

/* Keyed coding backed by a binary property-list representation. */
@interface NSKeyedArchiver : NSCoder
{
@public
    NSMutableData *_data;
    NSMutableArray *_containers;
    id _root;
    BOOL _requiresSecureCoding;
    NSMutableArray *_objects, *_kept;
    CFMutableDictionaryRef _indexes;
    NSMutableIndexSet *_written;
    NSMutableDictionary *_classIndexes, *_replacements, *_names;
    NSData *_encoded;
    id _delegate;
    NSPropertyListFormat _outputFormat;
}

+ (NSData *)archivedDataWithRootObject:(id)object;
+ (void)setClassName:(nullable NSString *)name forClass:(Class)cls;
+ (nullable NSString *)classNameForClass:(Class)cls;
+ (nullable NSData *)archivedDataWithRootObject:(id)object
                 requiringSecureCoding:(BOOL)secure
                                 error:(NSError * _Nullable * _Nullable)error;

- (instancetype)initRequiringSecureCoding:(BOOL)secure;
- (instancetype)initForWritingWithMutableData:(NSMutableData *)data;

+ (BOOL)archiveRootObject:(id)object toFile:(NSString *)path;

- (void)setClassName:(nullable NSString *)name forClass:(Class)cls;
- (nullable NSString *)classNameForClass:(Class)cls;

@property(nullable, assign) id<NSKeyedArchiverDelegate> delegate;
@property NSPropertyListFormat outputFormat;
@property BOOL requiresSecureCoding;

- (void)finishEncoding;
- (NSData *)encodedData;

- (void)encodeBytes:(const uint8_t *)bytes length:(NSUInteger)length forKey:(NSString *)key;
- (void)encodeConditionalObject:(nullable id)object forKey:(NSString *)key;

@end


NS_ASSUME_NONNULL_END

#endif /* NSKeyedArchiver_h */
