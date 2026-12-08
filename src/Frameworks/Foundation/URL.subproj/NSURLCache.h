// NSURLCache.h - the response cache sessions consult, kept empty: every lookup misses and requests go to the network
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/NSObject.h>
#import <Foundation/NSURLSession.h>
#import <Foundation/NSURLProtocol.h>

@class NSString, NSURL, NSURLRequest, NSURLResponse, NSData, NSDictionary, NSDate;

NS_ASSUME_NONNULL_BEGIN


@interface NSCachedURLResponse : NSObject <NSCopying> {
    NSURLResponse *_response;
    NSData *_data;
    NSDictionary *_userInfo;
    NSURLCacheStoragePolicy _storagePolicy;
}
- (instancetype)initWithResponse:(NSURLResponse *)response data:(NSData *)data;
- (instancetype)initWithResponse:(NSURLResponse *)response data:(NSData *)data userInfo:(NSDictionary *)userInfo
                   storagePolicy:(NSURLCacheStoragePolicy)storagePolicy;
@property (readonly, copy) NSURLResponse *response;
@property (readonly, copy) NSData *data;
@property (readonly, copy) NSDictionary *userInfo;
@property (readonly) NSURLCacheStoragePolicy storagePolicy;
@end

@interface NSURLCache : NSObject {
    NSUInteger _memoryCapacity;
    NSUInteger _diskCapacity;
}
@property (class, strong) NSURLCache *sharedURLCache;
- (instancetype)initWithMemoryCapacity:(NSUInteger)memoryCapacity diskCapacity:(NSUInteger)diskCapacity diskPath:(NSString *)path;
- (instancetype)initWithMemoryCapacity:(NSUInteger)memoryCapacity diskCapacity:(NSUInteger)diskCapacity directoryURL:(NSURL *)directoryURL;
- (NSCachedURLResponse *)cachedResponseForRequest:(NSURLRequest *)request;
- (void)storeCachedResponse:(NSCachedURLResponse *)cachedResponse forRequest:(NSURLRequest *)request;
- (void)removeCachedResponseForRequest:(NSURLRequest *)request;
- (void)removeAllCachedResponses;
- (void)removeCachedResponsesSinceDate:(NSDate *)date;
@property NSUInteger memoryCapacity;
@property NSUInteger diskCapacity;
@property (readonly) NSUInteger currentMemoryUsage;
@property (readonly) NSUInteger currentDiskUsage;
@end

@interface NSURLSessionConfiguration (NSURLCache)
@property (strong) NSURLCache *URLCache;
@end


NS_ASSUME_NONNULL_END
