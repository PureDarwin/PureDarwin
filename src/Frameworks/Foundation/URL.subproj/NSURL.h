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
- (nullable NSString *)relativePath;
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
- (instancetype)initFileURLWithPath:(NSString *)path relativeToURL:(nullable NSURL *)baseURL;
- (instancetype)initFileURLWithPath:(NSString *)path isDirectory:(BOOL)isDirectory relativeToURL:(nullable NSURL *)baseURL;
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
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeURLKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeNameKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeLocalizedNameKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeLocalizedFormatDescriptionKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsReadOnlyKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsLocalKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsBrowsableKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsRootFileSystemKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeUUIDStringKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeAvailableCapacityForImportantUsageKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeAvailableCapacityForOpportunisticUsageKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeAvailableCapacityKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeCreationDateKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIdentifierKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsAutomountedKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsEjectableKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsEncryptedKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsInternalKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsJournalingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeIsRemovableKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeMaximumFileSizeKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeResourceCountKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsAccessPermissionsKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsAdvisoryFileLockingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsBrowsingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsCasePreservedNamesKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsCaseSensitiveNamesKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsCompressionKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsExclusiveRenamingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsExtendedSecurityKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsFileCloningKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsHardLinksKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsImmutableFilesKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsJournalingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsPersistentIDsKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsRenamingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsRootDirectoryDatesKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsSparseFilesKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsSwapRenamingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsSymbolicLinksKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsVolumeSizesKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeSupportsZeroRunsKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeTotalCapacityKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLVolumeURLForRemountingKey;
FOUNDATION_EXPORT NSURLResourceKey const NSURLUbiquitousItemDownloadingStatusKey;

typedef NSString *NSURLUbiquitousItemDownloadingStatus NS_TYPED_ENUM;
FOUNDATION_EXPORT NSURLUbiquitousItemDownloadingStatus const NSURLUbiquitousItemDownloadingStatusNotDownloaded;
FOUNDATION_EXPORT NSURLUbiquitousItemDownloadingStatus const NSURLUbiquitousItemDownloadingStatusDownloaded;
FOUNDATION_EXPORT NSURLUbiquitousItemDownloadingStatus const NSURLUbiquitousItemDownloadingStatusCurrent;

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
