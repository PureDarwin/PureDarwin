// NSItemProvider.h - a value handed over for drag and drop or sharing, offered under type identifiers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <Foundation/NSString.h>

NS_ASSUME_NONNULL_BEGIN

@class NSItemProvider, NSError, NSData, NSArray, NSDictionary, NSProgress;

@protocol NSItemProviderWriting <NSObject>
@property(class, readonly, copy) NSArray<NSString *> *writableTypeIdentifiersForItemProvider;
- (nullable NSProgress *)loadDataWithTypeIdentifier:(NSString *)typeIdentifier forItemProviderCompletionHandler:(void (^)(NSData * _Nullable data, NSError * _Nullable error))completionHandler;
@end

@protocol NSItemProviderReading <NSObject>
@property(class, readonly, copy) NSArray<NSString *> *readableTypeIdentifiersForItemProvider;
+ (nullable instancetype)objectWithItemProviderData:(NSData *)data typeIdentifier:(NSString *)typeIdentifier error:(NSError * _Nullable * _Nullable)outError;
@end

@interface NSItemProvider : NSObject <NSCopying>

- (instancetype)init;
- (instancetype)initWithObject:(id<NSItemProviderWriting>)object;
- (instancetype)initWithItem:(nullable id)item typeIdentifier:(nullable NSString *)typeIdentifier;

@property(readonly, copy) NSArray<NSString *> *registeredTypeIdentifiers;
@property(nullable, copy) NSString *suggestedName;

- (BOOL)hasItemConformingToTypeIdentifier:(NSString *)typeIdentifier;
- (void)registerItemForTypeIdentifier:(NSString *)typeIdentifier loadHandler:(void (^)(void (^completionHandler)(id _Nullable item, NSError * _Nullable error), Class expectedValueClass, NSDictionary * _Null_unspecified options))loadHandler;
- (void)loadItemForTypeIdentifier:(NSString *)typeIdentifier options:(nullable NSDictionary *)options completionHandler:(nullable void (^)(id _Nullable item, NSError * _Null_unspecified error))completionHandler;
- (nullable NSProgress *)loadObjectOfClass:(Class<NSItemProviderReading>)aClass completionHandler:(void (^)(id<NSItemProviderReading> _Nullable object, NSError * _Nullable error))completionHandler;
- (BOOL)canLoadObjectOfClass:(Class<NSItemProviderReading>)aClass;

@end

@interface NSString (NSItemProviderWriting) <NSItemProviderWriting, NSItemProviderReading>
@end

NS_ASSUME_NONNULL_END
