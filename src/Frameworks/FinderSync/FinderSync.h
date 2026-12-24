// FinderSync.h - the Finder extension controller, for a Finder that loads no extensions
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@class NSMenu, NSImage;

NS_ASSUME_NONNULL_BEGIN

@interface FIFinderSyncController : NSObject
+ (instancetype)defaultController;
@property(null_resettable, copy) NSSet<NSURL *> *directoryURLs;
- (void)setBadgeImage:(NSImage *)image label:(nullable NSString *)label forBadgeIdentifier:(NSString *)badgeID;
- (void)setBadgeIdentifier:(NSString *)badgeID forURL:(NSURL *)url;
- (nullable NSURL *)targetedURL;
- (nullable NSArray<NSURL *> *)selectedItemURLs;
@property(class, readonly, getter=isExtensionEnabled) BOOL extensionEnabled;
+ (void)showExtensionManagementInterface;
@end

@interface FIFinderSync : NSObject
- (nullable NSMenu *)menuForMenuKind:(NSUInteger)menu;
- (void)beginObservingDirectoryAtURL:(NSURL *)url;
- (void)endObservingDirectoryAtURL:(NSURL *)url;
- (void)requestBadgeIdentifierForURL:(NSURL *)url;
@end

NS_ASSUME_NONNULL_END
