/*
 * Copyright (C) 2026, Samuel Zormeister.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSURL_h
#define NSURL_h

#import <Foundation/NSObject.h>
#import <Foundation/NSString.h>
#import <Foundation/NSObjCRuntime.h>

@class NSArray, NSNumber, NSDictionary, NSError;

NS_ASSUME_NONNULL_BEGIN


@class NSData;

@interface NSURL : NSObject {
    NSString *_urlString;
    NSURL *_baseURL;
    void *_clients;
    void *_reserved;
}

+ (nullable instancetype)URLWithString:(NSString *)string;
+ (instancetype)fileURLWithPath:(NSString *)path;

- (nullable instancetype)initWithString:(NSString *)string;
- (nullable NSString *)absoluteString;
- (nullable NSString *)path;
@property (readonly, getter=isFileURL) BOOL fileURL;
@property (readonly, getter=isFileReferenceURL) BOOL fileReferenceURL;
- (BOOL)isFileURL;

+ (instancetype)fileURLWithPath:(NSString *)path isDirectory:(BOOL)isDirectory;
- (nullable NSURL *)absoluteURL;
- (nullable NSString *)lastPathComponent;
- (nullable NSString *)pathExtension;
- (nullable NSURL *)URLByAppendingPathComponent:(NSString *)component;
- (nullable NSURL *)URLByAppendingPathComponent:(NSString *)component isDirectory:(BOOL)isDirectory;
- (nullable NSURL *)URLByDeletingLastPathComponent;
- (nullable NSURL *)URLByAppendingPathExtension:(NSString *)extension;
- (nullable NSURL *)URLByDeletingPathExtension;
- (nullable NSURL *)standardizedURL;
- (const char *)fileSystemRepresentation;


- (nullable NSNumber *)port;
- (nullable NSString *)scheme;
- (nullable NSString *)host;
- (nullable NSString *)user;
- (nullable NSString *)password;
- (nullable NSString *)query;
- (nullable NSString *)fragment;
- (nullable NSString *)resourceSpecifier;
- (NSString *)relativeString;
- (nullable NSURL *)baseURL;
+ (nullable instancetype)URLWithString:(NSString *)string relativeToURL:(nullable NSURL *)base;
+ (nullable instancetype)URLWithDataRepresentation:(NSData *)data relativeToURL:(nullable NSURL *)baseURL;
- (nullable instancetype)initWithString:(NSString *)string relativeToURL:(nullable NSURL *)base;
- (instancetype)initFileURLWithPath:(NSString *)path;
- (instancetype)initFileURLWithPath:(NSString *)path isDirectory:(BOOL)isDirectory;
- (BOOL)hasDirectoryPath;
- (nullable NSArray *)pathComponents;

@end


NS_ASSUME_NONNULL_END

#endif /* NSURL_h */

/* Resource values of file URLs, read from the file system when asked: nothing is cached, nothing can be set. */
typedef NSString *NSURLResourceKey NS_TYPED_EXTENSIBLE_ENUM;

FOUNDATION_EXPORT NSURLResourceKey const NSURLNameKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLQuarantinePropertiesKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLLocalizedNameKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLPathKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLParentDirectoryURLKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsRegularFileKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsDirectoryKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsSymbolicLinkKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsVolumeKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsPackageKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsApplicationKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsHiddenKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsReadableKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsWritableKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLIsExecutableKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLFileSizeKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLFileAllocatedSizeKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLTotalFileSizeKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLLinkCountKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLCreationDateKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLContentModificationDateKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLContentAccessDateKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLAttributeModificationDateKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLTypeIdentifierKey;

@interface NSURL (NSURLResourceValues)
- (BOOL)getResourceValue:(id *)value forKey:(NSURLResourceKey)key error:(NSError * _Nullable * _Nullable)error;
- (nullable NSDictionary *)resourceValuesForKeys:(NSArray *)keys error:(NSError * _Nullable * _Nullable)error;
- (BOOL)setResourceValue:(id)value forKey:(NSURLResourceKey)key error:(NSError * _Nullable * _Nullable)error;
- (BOOL)checkResourceIsReachableAndReturnError:(NSError * _Nullable * _Nullable)error;
- (void)removeAllCachedResourceValues;
- (void)removeCachedResourceValueForKey:(NSURLResourceKey)key;
- (void)setTemporaryResourceValue:(id)value forKey:(NSURLResourceKey)key;
@end

typedef NS_OPTIONS(NSUInteger, NSURLBookmarkCreationOptions) {
    NSURLBookmarkCreationPreferFileIDResolution = (1UL << 8),
    NSURLBookmarkCreationMinimalBookmark = (1UL << 9),
    NSURLBookmarkCreationSuitableForBookmarkFile = (1UL << 10),
    NSURLBookmarkCreationWithSecurityScope = (1UL << 11),
    NSURLBookmarkCreationSecurityScopeAllowOnlyReadAccess = (1UL << 12),
    NSURLBookmarkCreationWithoutImplicitSecurityScope = (1UL << 29),
};

typedef NS_OPTIONS(NSUInteger, NSURLBookmarkResolutionOptions) {
    NSURLBookmarkResolutionWithoutUI = (1UL << 8),
    NSURLBookmarkResolutionWithoutMounting = (1UL << 9),
    NSURLBookmarkResolutionWithSecurityScope = (1UL << 10),
    NSURLBookmarkResolutionWithoutImplicitStartAccessing = (1UL << 15),
};

typedef NSUInteger NSURLBookmarkFileCreationOptions;

@interface NSURL (NSURLBookmarks)
- (nullable NSData *)bookmarkDataWithOptions:(NSURLBookmarkCreationOptions)options
              includingResourceValuesForKeys:(nullable NSArray *)keys relativeToURL:(nullable NSURL *)relativeURL
                                       error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initByResolvingBookmarkData:(NSData *)bookmarkData
                                             options:(NSURLBookmarkResolutionOptions)options
                                       relativeToURL:(nullable NSURL *)relativeURL
                                 bookmarkDataIsStale:(BOOL * _Nullable)isStale
                                               error:(NSError * _Nullable * _Nullable)error;
+ (nullable instancetype)URLByResolvingBookmarkData:(NSData *)bookmarkData
                                            options:(NSURLBookmarkResolutionOptions)options
                                      relativeToURL:(nullable NSURL *)relativeURL
                                bookmarkDataIsStale:(BOOL * _Nullable)isStale
                                              error:(NSError * _Nullable * _Nullable)error;
+ (nullable NSDictionary *)resourceValuesForKeys:(NSArray *)keys fromBookmarkData:(NSData *)bookmarkData;
+ (BOOL)writeBookmarkData:(NSData *)bookmarkData toURL:(NSURL *)bookmarkFileURL
                  options:(NSURLBookmarkFileCreationOptions)options error:(NSError * _Nullable * _Nullable)error;
+ (nullable NSData *)bookmarkDataWithContentsOfURL:(NSURL *)bookmarkFileURL
                                             error:(NSError * _Nullable * _Nullable)error;
- (nullable instancetype)initByResolvingAliasFileAtURL:(NSURL *)url options:(NSURLBookmarkResolutionOptions)options
                                                 error:(NSError * _Nullable * _Nullable)error;
+ (nullable instancetype)URLByResolvingAliasFileAtURL:(NSURL *)url options:(NSURLBookmarkResolutionOptions)options
                                                error:(NSError * _Nullable * _Nullable)error;
- (BOOL)startAccessingSecurityScopedResource;
- (void)stopAccessingSecurityScopedResource;
@end
