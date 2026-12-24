// FinderSync.m - the Finder extension controller, for a Finder that loads no extensions
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "FinderSync.h"

@implementation FIFinderSyncController {
    NSSet *_directoryURLs;
}

+ (instancetype)defaultController
{
    static FIFinderSyncController *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ shared = [[FIFinderSyncController alloc] init]; });
    return shared;
}

// an app asks this to know whether its extension runs, and none does
+ (BOOL)isExtensionEnabled { return NO; }
+ (void)showExtensionManagementInterface { }

- (NSSet *)directoryURLs { return _directoryURLs ?: [NSSet set]; }

- (void)setDirectoryURLs:(NSSet *)urls
{
    NSSet *old = _directoryURLs;

    _directoryURLs = [urls copy];
    [old release];
}

// badges are drawn by the Finder, which asks for none
- (void)setBadgeImage:(NSImage *)image label:(NSString *)label forBadgeIdentifier:(NSString *)badgeID { }
- (void)setBadgeIdentifier:(NSString *)badgeID forURL:(NSURL *)url { }

// valid only while the Finder asks an extension for a menu
- (NSURL *)targetedURL { return nil; }
- (NSArray *)selectedItemURLs { return nil; }

@end

@implementation FIFinderSync
- (NSMenu *)menuForMenuKind:(NSUInteger)menu { return nil; }
- (void)beginObservingDirectoryAtURL:(NSURL *)url { }
- (void)endObservingDirectoryAtURL:(NSURL *)url { }
- (void)requestBadgeIdentifierForURL:(NSURL *)url { }
@end
