/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSFileManager_h
#define NSFileManager_h

#import <Foundation/NSObject.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSEnumerator.h>
#import <Foundation/NSObjCRuntime.h>

#import <Foundation/NSArray.h>
#import <Foundation/NSString.h>
#import <Foundation/NSPathUtilities.h>

@class NSData, NSDictionary, NSError, NSMutableArray, NSString, NSURL;

NS_ASSUME_NONNULL_BEGIN


typedef NSString *NSFileAttributeKey;
typedef NSString *NSFileAttributeType;
typedef NSString *NSFileProtectionType;

FOUNDATION_EXPORT NSString *const NSFileSize;
FOUNDATION_EXPORT NSString *const NSFileType;
FOUNDATION_EXPORT NSString *const NSFileTypeRegular;
FOUNDATION_EXPORT NSString *const NSFileTypeDirectory;
FOUNDATION_EXPORT NSString *const NSFileTypeSymbolicLink;
FOUNDATION_EXPORT NSString *const NSFileTypeSocket;
FOUNDATION_EXPORT NSString *const NSFileTypeCharacterSpecial;
FOUNDATION_EXPORT NSString *const NSFileTypeBlockSpecial;
FOUNDATION_EXPORT NSString *const NSFileTypeFIFO;
FOUNDATION_EXPORT NSString *const NSFileTypeUnknown;
FOUNDATION_EXPORT NSString *const NSFileModificationDate;
FOUNDATION_EXPORT NSString *const NSFileCreationDate;
FOUNDATION_EXPORT NSString *const NSFileOwnerAccountName;
FOUNDATION_EXPORT NSString *const NSFileGroupOwnerAccountName;
FOUNDATION_EXPORT NSString *const NSFilePosixPermissions;
FOUNDATION_EXPORT NSString *const NSFileProtectionComplete;
FOUNDATION_EXPORT NSString *const NSFileSystemFileNumber;
FOUNDATION_EXPORT NSString *const NSFileOwnerAccountID;
FOUNDATION_EXPORT NSString *const NSFileGroupOwnerAccountID;
FOUNDATION_EXPORT NSString *const NSFileReferenceCount;
FOUNDATION_EXPORT NSString *const NSFileDeviceIdentifier;
FOUNDATION_EXPORT NSString *const NSFileSystemNumber;
FOUNDATION_EXPORT NSString *const NSFileImmutable;
FOUNDATION_EXPORT NSString *const NSFileAppendOnly;
FOUNDATION_EXPORT NSString *const NSFileExtensionHidden;
FOUNDATION_EXPORT NSString *const NSFileHFSCreatorCode;
FOUNDATION_EXPORT NSString *const NSFileHFSTypeCode;
FOUNDATION_EXPORT NSString *const NSFileSystemSize;
FOUNDATION_EXPORT NSString *const NSFileSystemFreeSize;
FOUNDATION_EXPORT NSString *const NSFileSystemNodes;
FOUNDATION_EXPORT NSString *const NSFileSystemFreeNodes;

/* Returned by -enumeratorAtPath:; walks a directory tree lazily. */
@interface NSDirectoryEnumerator : NSEnumerator {
    NSMutableArray *_stack;
    NSString *_root;
    // entries the last nextObject queued, dropped again by skipDescendants
    NSUInteger _lastQueued;
}

- (instancetype)initWithPath:(NSString *)path;

- (NSDictionary *)fileAttributes;
- (NSDictionary *)directoryAttributes;
- (void)skipDescendants;
- (void)skipDescendents;

@end

typedef NS_OPTIONS(NSUInteger, NSDirectoryEnumerationOptions) {
    NSDirectoryEnumerationSkipsSubdirectoryDescendants = 1UL << 0,
    NSDirectoryEnumerationSkipsPackageDescendants = 1UL << 1,
    NSDirectoryEnumerationSkipsHiddenFiles = 1UL << 2,
};

typedef NS_OPTIONS(NSUInteger, NSVolumeEnumerationOptions) {
    NSVolumeEnumerationSkipHiddenVolumes = 1UL << 1,
    NSVolumeEnumerationProduceFileReferenceURLs = 1UL << 2,
};

typedef NS_ENUM(NSInteger, NSURLRelationship) {
    NSURLRelationshipContains,
    NSURLRelationshipSame,
    NSURLRelationshipOther,
};

typedef NS_OPTIONS(NSUInteger, NSFileManagerItemReplacementOptions) {
    NSFileManagerItemReplacementUsingNewMetadataOnly = 1UL << 0,
    NSFileManagerItemReplacementWithoutDeletingBackupItem = 1UL << 1,
};

@interface NSFileManager : NSObject

+ (NSFileManager *)defaultManager;
@property (readonly, nullable) id<NSObject, NSCopying, NSCoding> ubiquityIdentityToken;

- (BOOL)fileExistsAtPath:(NSString *)path;
- (BOOL)fileExistsAtPath:(NSString *)path isDirectory:(BOOL *)isDirectory;
- (BOOL)isReadableFileAtPath:(NSString *)path;
- (BOOL)isWritableFileAtPath:(NSString *)path;
- (BOOL)isExecutableFileAtPath:(NSString *)path;

- (nullable NSArray<NSString *> *)contentsOfDirectoryAtPath:(NSString *)path error:(NSError * _Nullable * _Nullable)error;
- (nullable NSDictionary *)attributesOfItemAtPath:(NSString *)path error:(NSError * _Nullable * _Nullable)error;
- (NSDirectoryEnumerator *)enumeratorAtPath:(NSString *)path;
- (nullable NSDirectoryEnumerator *)enumeratorAtURL:(NSURL *)url includingPropertiesForKeys:(nullable NSArray *)keys options:(NSDirectoryEnumerationOptions)mask errorHandler:(nullable BOOL (^)(NSURL *url, NSError *error))handler;
- (nullable NSArray<NSString *> *)subpathsOfDirectoryAtPath:(NSString *)path error:(NSError * _Nullable * _Nullable)error;
- (NSArray<NSString *> *)subpathsAtPath:(NSString *)path;
- (BOOL)replaceItemAtURL:(NSURL *)originalItemURL
           withItemAtURL:(NSURL *)newItemURL
          backupItemName:(NSString *)backupItemName
                 options:(NSFileManagerItemReplacementOptions)options
        resultingItemURL:(NSURL **)resultingURL
                   error:(NSError * _Nullable * _Nullable)error;

- (nullable NSData *)contentsAtPath:(NSString *)path;
- (BOOL)createFileAtPath:(NSString *)path
                contents:(nullable NSData *)contents
              attributes:(NSDictionary *)attributes;
- (BOOL)createDirectoryAtPath:(NSString *)path
  withIntermediateDirectories:(BOOL)createIntermediates
                   attributes:(NSDictionary *)attributes
                        error:(NSError * _Nullable * _Nullable)error;
- (BOOL)removeItemAtPath:(NSString *)path error:(NSError * _Nullable * _Nullable)error;
- (BOOL)copyItemAtPath:(NSString *)source toPath:(NSString *)destination error:(NSError * _Nullable * _Nullable)error;
- (BOOL)moveItemAtPath:(NSString *)source toPath:(NSString *)destination error:(NSError * _Nullable * _Nullable)error;
- (BOOL)linkItemAtPath:(NSString *)source toPath:(NSString *)destination error:(NSError * _Nullable * _Nullable)error;
- (BOOL)createSymbolicLinkAtPath:(NSString *)path withDestinationPath:(NSString *)destination error:(NSError * _Nullable * _Nullable)error;
- (nullable NSString *)destinationOfSymbolicLinkAtPath:(NSString *)path error:(NSError * _Nullable * _Nullable)error;
- (nullable NSDictionary *)attributesOfFileSystemForPath:(NSString *)path error:(NSError * _Nullable * _Nullable)error;

/* Pre-10.5 spellings, still used by GNUstep-era sources. */
- (BOOL)createDirectoryAtPath:(NSString *)path attributes:(NSDictionary *)attributes;
- (BOOL)removeFileAtPath:(NSString *)path handler:(id)handler;
- (BOOL)copyPath:(NSString *)source toPath:(NSString *)destination handler:(id)handler;
- (BOOL)movePath:(NSString *)source toPath:(NSString *)destination handler:(id)handler;
- (BOOL)linkPath:(NSString *)source toPath:(NSString *)destination handler:(id)handler;
- (BOOL)changeFileAttributes:(NSDictionary *)attributes atPath:(NSString *)path;
- (NSDictionary *)fileSystemAttributesAtPath:(NSString *)path;
- (NSString *)pathContentOfSymbolicLinkAtPath:(NSString *)path;
- (BOOL)createSymbolicLinkAtPath:(NSString *)path pathContent:(NSString *)destination;

- (NSArray<NSURL *> *)URLsForDirectory:(NSSearchPathDirectory)directory inDomains:(NSSearchPathDomainMask)domainMask;
- (nullable NSURL *)URLForDirectory:(NSSearchPathDirectory)directory inDomain:(NSSearchPathDomainMask)domain
         appropriateForURL:(NSURL *)url create:(BOOL)shouldCreate error:(NSError * _Nullable * _Nullable)error;
- (BOOL)moveItemAtURL:(NSURL *)source toURL:(NSURL *)destination error:(NSError * _Nullable * _Nullable)error;
- (nullable NSURL *)containerURLForSecurityApplicationGroupIdentifier:(NSString *)groupIdentifier;
- (BOOL)copyItemAtURL:(NSURL *)source toURL:(NSURL *)destination error:(NSError * _Nullable * _Nullable)error;
- (BOOL)linkItemAtURL:(NSURL *)source toURL:(NSURL *)destination error:(NSError * _Nullable * _Nullable)error;
- (BOOL)removeItemAtURL:(NSURL *)url error:(NSError * _Nullable * _Nullable)error;
- (BOOL)trashItemAtURL:(NSURL *)url resultingItemURL:(NSURL **)outResultingURL error:(NSError * _Nullable * _Nullable)error;
- (BOOL)createSymbolicLinkAtURL:(NSURL *)url withDestinationURL:(NSURL *)destination error:(NSError * _Nullable * _Nullable)error;
- (nullable NSArray<NSURL *> *)contentsOfDirectoryAtURL:(NSURL *)url includingPropertiesForKeys:(NSArray *)keys
                                       options:(NSDirectoryEnumerationOptions)mask error:(NSError * _Nullable * _Nullable)error;
- (NSArray<NSURL *> *)mountedVolumeURLsIncludingResourceValuesForKeys:(NSArray *)keys options:(NSVolumeEnumerationOptions)options;
- (BOOL)getRelationship:(NSURLRelationship *)outRelationship ofDirectoryAtURL:(NSURL *)directoryURL toItemAtURL:(NSURL *)otherURL
                  error:(NSError * _Nullable * _Nullable)error;
- (BOOL)getRelationship:(NSURLRelationship *)outRelationship ofDirectory:(NSSearchPathDirectory)directory inDomain:(NSSearchPathDomainMask)domain
            toItemAtURL:(NSURL *)url error:(NSError * _Nullable * _Nullable)error;
- (NSString *)displayNameAtPath:(NSString *)path;
@property (readonly, copy) NSURL *homeDirectoryForCurrentUser;
@property (readonly, copy) NSURL *temporaryDirectory;
- (BOOL)createDirectoryAtURL:(NSURL *)url withIntermediateDirectories:(BOOL)createIntermediates
                  attributes:(NSDictionary *)attributes error:(NSError * _Nullable * _Nullable)error;
- (NSString *)currentDirectoryPath;
- (BOOL)changeCurrentDirectoryPath:(NSString *)path;

- (NSString *)stringWithFileSystemRepresentation:(const char *)string
                                           length:(NSUInteger)length;


- (NSDictionary *)fileAttributesAtPath:(NSString *)path traverseLink:(BOOL)traverse;
- (BOOL)isDeletableFileAtPath:(NSString *)path;
- (BOOL)contentsEqualAtPath:(NSString *)path1 andPath:(NSString *)path2;
- (BOOL)setAttributes:(NSDictionary *)attributes ofItemAtPath:(NSString *)path
                error:(NSError * _Nullable * _Nullable)error;
- (NSArray *)directoryContentsAtPath:(NSString *)path;

@end


NS_ASSUME_NONNULL_END

#endif /* NSFileManager_h */

/* The accessors Foundation puts on an attributes dictionary. */
@interface NSDictionary (NSFileAttributes)
- (unsigned long long)fileSize;
- (NSString *)fileType;
- (NSUInteger)filePosixPermissions;
- (NSString *)fileOwnerAccountName;
- (NSString *)fileGroupOwnerAccountName;
- (NSDate *)fileModificationDate;
- (NSDate *)fileCreationDate;
- (NSUInteger)fileSystemFileNumber;
- (NSUInteger)fileSystemNumber;
- (BOOL)fileIsImmutable;
- (BOOL)fileIsAppendOnly;
- (BOOL)fileExtensionHidden;
@end

