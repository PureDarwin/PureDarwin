// Photos.m - the photo library's permission calls, there is no photo library here: access stays denied
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>
#include <CoreGraphics/CoreGraphics.h>

typedef NS_ENUM(NSInteger, PHAuthorizationStatus) {
    PHAuthorizationStatusNotDetermined = 0,
    PHAuthorizationStatusRestricted = 1,
    PHAuthorizationStatusDenied = 2,
    PHAuthorizationStatusAuthorized = 3,
    PHAuthorizationStatusLimited = 4,
};

@interface PHPhotoLibrary : NSObject
@end

@implementation PHPhotoLibrary

+ (instancetype)sharedPhotoLibrary
{
    static PHPhotoLibrary *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ shared = [[PHPhotoLibrary alloc] init]; });
    return shared;
}

+ (PHAuthorizationStatus)authorizationStatus
{
    return PHAuthorizationStatusDenied;
}

+ (PHAuthorizationStatus)authorizationStatusForAccessLevel:(NSInteger)accessLevel
{
    return PHAuthorizationStatusDenied;
}

// answered off the caller's thread, as macOS does once the user has decided
+ (void)requestAuthorization:(void (^)(PHAuthorizationStatus))handler
{
    if (handler == nil)
        return;
    handler = [[handler copy] autorelease];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        handler(PHAuthorizationStatusDenied);
    });
}

+ (void)requestAuthorizationForAccessLevel:(NSInteger)accessLevel handler:(void (^)(PHAuthorizationStatus))handler
{
    [self requestAuthorization:handler];
}

- (void)registerChangeObserver:(id)observer { }
- (void)unregisterChangeObserver:(id)observer { }

@end

// with access denied, fetches find nothing and image requests come back empty
@interface PHFetchOptions : NSObject
@property (retain) NSPredicate *predicate;
@property (copy) NSArray *sortDescriptors;
@property NSUInteger fetchLimit;
@property BOOL includeHiddenAssets;
@end
@implementation PHFetchOptions
@synthesize predicate = _predicate, sortDescriptors = _sortDescriptors, fetchLimit = _fetchLimit, includeHiddenAssets = _hidden;
- (void)dealloc
{
    [_predicate release];
    [_sortDescriptors release];
    [super dealloc];
}
@end

@interface PHAsset : NSObject
@end
@implementation PHAsset
+ (id)fetchAssetsWithOptions:(PHFetchOptions *)options { return nil; }
+ (id)fetchAssetsWithLocalIdentifiers:(NSArray *)identifiers options:(PHFetchOptions *)options { return nil; }
+ (id)fetchAssetsInAssetCollection:(id)collection options:(PHFetchOptions *)options { return nil; }
+ (id)fetchAssetsWithMediaType:(NSInteger)mediaType options:(PHFetchOptions *)options { return nil; }
@end

@interface PHAssetCollection : NSObject
@end
@implementation PHAssetCollection
+ (id)fetchAssetCollectionsWithType:(NSInteger)type subtype:(NSInteger)subtype options:(PHFetchOptions *)options { return nil; }
+ (id)fetchAssetCollectionsWithLocalIdentifiers:(NSArray *)identifiers options:(PHFetchOptions *)options { return nil; }
@end

@interface PHAssetResource : NSObject
@end
@implementation PHAssetResource
+ (NSArray *)assetResourcesForAsset:(PHAsset *)asset { return @[]; }
@end

@interface PHAssetChangeRequest : NSObject
@end
@implementation PHAssetChangeRequest
+ (instancetype)creationRequestForAssetFromImage:(id)image { return nil; }
+ (instancetype)creationRequestForAssetFromImageAtFileURL:(NSURL *)fileURL { return nil; }
+ (instancetype)creationRequestForAssetFromVideoAtFileURL:(NSURL *)fileURL { return nil; }
+ (instancetype)changeRequestForAsset:(PHAsset *)asset { return nil; }
+ (void)deleteAssets:(id)assets { }
@end

@interface PHContentEditingInputRequestOptions : NSObject
@property (getter=isNetworkAccessAllowed) BOOL networkAccessAllowed;
@end
@implementation PHContentEditingInputRequestOptions
@synthesize networkAccessAllowed = _networkAccessAllowed;
@end

@interface PHImageRequestOptions : NSObject
@property NSInteger version;
@property NSInteger deliveryMode;
@property NSInteger resizeMode;
@property (getter=isNetworkAccessAllowed) BOOL networkAccessAllowed;
@property (getter=isSynchronous) BOOL synchronous;
@end
@implementation PHImageRequestOptions
@synthesize version = _version, deliveryMode = _deliveryMode, resizeMode = _resizeMode, networkAccessAllowed = _network,
    synchronous = _synchronous;
@end

@interface PHImageManager : NSObject
@end
@implementation PHImageManager
+ (PHImageManager *)defaultManager
{
    static PHImageManager *manager;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ manager = [[PHImageManager alloc] init]; });
    return manager;
}
- (int32_t)requestImageForAsset:(PHAsset *)asset targetSize:(CGSize)targetSize contentMode:(NSInteger)contentMode
                        options:(PHImageRequestOptions *)options resultHandler:(void (^)(id, NSDictionary *))resultHandler
{
    if (resultHandler)
        resultHandler(nil, @{ @"PHImageErrorKey" : [NSError errorWithDomain:@"PHPhotosErrorDomain" code:3311 userInfo:nil] });
    return 0;
}
- (int32_t)requestImageDataAndOrientationForAsset:(PHAsset *)asset options:(PHImageRequestOptions *)options
                                    resultHandler:(void (^)(NSData *, NSString *, int, NSDictionary *))resultHandler
{
    if (resultHandler)
        resultHandler(nil, nil, 1, @{});
    return 0;
}
- (void)cancelImageRequest:(int32_t)requestID { }
@end
