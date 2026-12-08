// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// MobileAsset: an asset catalog with nothing installed and nothing to download.
// Queries succeed with no results and downloads finish with an error, so
// callers waiting on a completion handler always get one.
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>

NSString *const ASAttributeDownloadSize = @"_DownloadSize";
NSString *const ASAttributeUnarchivedSize = @"_UnarchivedSize";
static NSString *const MAErrorDomain = @"com.apple.MobileAssetError";

static NSError *MANoAssets(void) {
    return [NSError errorWithDomain:MAErrorDomain code:4
        userInfo:@{NSLocalizedDescriptionKey: @"No asset server is available."}];
}

static void MAComplete(void (^handler)(long, NSError *), long code, NSError *err) {
    if (!handler) return;
    handler = [handler copy];
    [err retain];
    dispatch_async(dispatch_get_global_queue(0, 0), ^{
        handler(code, err);
        [handler release];
        [err release];
    });
}

@interface MADownloadOptions : NSObject <NSCopying, NSSecureCoding>
@property (nonatomic) BOOL allowsCellularAccess, allowsExpensiveAccess, discretionary;
@property (nonatomic) BOOL canUseLocalCacheServer, requiresPowerPluggedIn;
@property (nonatomic) long timeoutIntervalForResource;
@end

@implementation MADownloadOptions
+ (BOOL)supportsSecureCoding { return YES; }
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (void)encodeWithCoder:(NSCoder *)coder {}
- (id)initWithCoder:(NSCoder *)coder { return [self init]; }
@end

@interface MAAbsoluteAssetId : NSObject
@property (nonatomic, copy) NSString *assetType, *assetId;
@end

@implementation MAAbsoluteAssetId
- (void)dealloc { [_assetType release]; [_assetId release]; [super dealloc]; }
@end

@interface MAAsset : NSObject
@end

@implementation MAAsset {
    NSString *_assetId, *_assetType;
    NSDictionary *_attributes;
}
- (id)initWithAssetId:(NSString *)assetId forAssetType:(NSString *)type attributes:(NSDictionary *)attrs {
    if ((self = [super init])) {
        _assetId = [assetId copy];
        _assetType = [type copy];
        _attributes = [attrs copy];
    }
    return self;
}
- (void)dealloc { [_assetId release]; [_assetType release]; [_attributes release]; [super dealloc]; }
- (NSString *)assetId { return _assetId; }
- (NSString *)assetType { return _assetType; }
- (NSDictionary *)attributes { return _attributes; }
- (long)state { return 1; } // not present
- (BOOL)wasLocal { return NO; }
- (NSURL *)getLocalUrl { return nil; }
- (NSURL *)getLocalFileUrl { return nil; }
- (BOOL)refreshState { return NO; }
- (void)startDownload:(MADownloadOptions *)options completionWithError:(void (^)(long, NSError *))h {
    MAComplete(h, 4, MANoAssets());
}
- (void)startDownload:(void (^)(long))h {
    if (h) dispatch_async(dispatch_get_global_queue(0, 0), ^{ h(4); });
}
- (void)cancelDownload:(void (^)(long))h {
    if (h) dispatch_async(dispatch_get_global_queue(0, 0), ^{ h(0); });
}
- (long)cancelDownloadSync { return 0; }
- (long)purgeSync { return 0; }
- (void)purge:(void (^)(long))h {
    if (h) dispatch_async(dispatch_get_global_queue(0, 0), ^{ h(0); });
}
- (void)purgeWithError:(void (^)(long, NSError *))h { MAComplete(h, 0, nil); }
@end

@interface MAAssetQuery : NSObject
@end

@implementation MAAssetQuery {
    NSString *_assetType;
    NSMutableDictionary *_query;
    long _returnTypes;
}
- (id)initWithType:(NSString *)type {
    if ((self = [super init])) {
        _assetType = [type copy];
        _query = [NSMutableDictionary new];
    }
    return self;
}
- (void)dealloc { [_assetType release]; [_query release]; [super dealloc]; }
- (NSString *)assetType { return _assetType; }
- (NSDictionary *)queryParams { return _query; }
- (void)returnTypes:(long)types { _returnTypes = types; }
- (void)addKeyValuePair:(NSString *)key with:(NSString *)value {
    if (key && value) _query[key] = value;
}
- (void)addKeyValueArray:(NSString *)key with:(NSArray *)values {
    if (key && values) _query[key] = values;
}
- (void)addKeyValueNull:(NSString *)key {
    if (key) _query[key] = [NSNull null];
}
- (NSArray *)results { return @[]; }
- (long)queryMetaDataSync { return 0; }
- (long)queryMetaDataWithError:(NSError **)error {
    if (error) *error = nil;
    return 0;
}
- (void)queryMetaData:(void (^)(long))h {
    if (h) dispatch_async(dispatch_get_global_queue(0, 0), ^{ h(0); });
}
- (void)queryMetaDataWithCompletion:(void (^)(long, NSError *))h { MAComplete(h, 0, nil); }
+ (void)startCatalogDownload:(NSString *)type options:(MADownloadOptions *)options completionWithError:(void (^)(long, NSError *))h {
    MAComplete(h, 4, MANoAssets());
}
+ (void)startCatalogDownload:(NSString *)type then:(void (^)(long))h {
    if (h) dispatch_async(dispatch_get_global_queue(0, 0), ^{ h(4); });
}
@end

// Pallas is the staged-rollout catalog. With no server, nothing is enabled.
BOOL MAGetPallasEnabled(void) { return NO; }
void MASetPallasEnabled(BOOL enabled) { (void)enabled; }
NSString *MAGetPallasAudience(NSString *type) { (void)type; return nil; }
void MASetPallasAudienceForType(NSString *type, NSString *audience) { (void)type; (void)audience; }
void MASetPallasUrlForType(NSString *type, NSString *url) { (void)type; (void)url; }
void MASetServerUrlOverride(NSString *type, NSString *url) { (void)type; (void)url; }
