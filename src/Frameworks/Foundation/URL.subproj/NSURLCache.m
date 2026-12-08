// NSURLCache.m - the response cache sessions consult, kept empty: every lookup misses and requests go to the network
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/NSURLCache.h>
#import <Foundation/NSString.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDictionary.h>
#import <objc/runtime.h>

@implementation NSCachedURLResponse

- (instancetype)initWithResponse:(NSURLResponse *)response data:(NSData *)data
{
    return [self initWithResponse:response data:data userInfo:nil storagePolicy:NSURLCacheStorageAllowed];
}

- (instancetype)initWithResponse:(NSURLResponse *)response data:(NSData *)data userInfo:(NSDictionary *)userInfo
                   storagePolicy:(NSURLCacheStoragePolicy)storagePolicy
{
    if ((self = [super init])) {
        _response = [response retain];
        _data = [data copy];
        _userInfo = [userInfo copy];
        _storagePolicy = storagePolicy;
    }
    return self;
}

- (void)dealloc
{
    [_response release];
    [_data release];
    [_userInfo release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSURLResponse *)response { return _response; }
- (NSData *)data { return _data; }
- (NSDictionary *)userInfo { return _userInfo; }
- (NSURLCacheStoragePolicy)storagePolicy { return _storagePolicy; }

@end

@implementation NSURLCache

static NSURLCache *sharedCache;

+ (NSURLCache *)sharedURLCache
{
    @synchronized(self) {
        if (sharedCache == nil)
            sharedCache = [[NSURLCache alloc] initWithMemoryCapacity:512 * 1024 diskCapacity:10 * 1024 * 1024 diskPath:nil];
        return [[sharedCache retain] autorelease];
    }
}

+ (void)setSharedURLCache:(NSURLCache *)cache
{
    @synchronized(self) {
        [sharedCache release];
        sharedCache = [cache retain];
    }
}

- (instancetype)initWithMemoryCapacity:(NSUInteger)memoryCapacity diskCapacity:(NSUInteger)diskCapacity diskPath:(NSString *)path
{
    if ((self = [super init])) {
        _memoryCapacity = memoryCapacity;
        _diskCapacity = diskCapacity;
    }
    return self;
}

- (instancetype)initWithMemoryCapacity:(NSUInteger)memoryCapacity diskCapacity:(NSUInteger)diskCapacity directoryURL:(NSURL *)directoryURL
{
    return [self initWithMemoryCapacity:memoryCapacity diskCapacity:diskCapacity diskPath:nil];
}

- (instancetype)init
{
    return [self initWithMemoryCapacity:0 diskCapacity:0 diskPath:nil];
}

- (NSCachedURLResponse *)cachedResponseForRequest:(NSURLRequest *)request { return nil; }
- (void)storeCachedResponse:(NSCachedURLResponse *)cachedResponse forRequest:(NSURLRequest *)request { }
- (void)removeCachedResponseForRequest:(NSURLRequest *)request { }
- (void)removeAllCachedResponses { }
- (void)removeCachedResponsesSinceDate:(NSDate *)date { }
- (NSUInteger)memoryCapacity { return _memoryCapacity; }
- (void)setMemoryCapacity:(NSUInteger)value { _memoryCapacity = value; }
- (NSUInteger)diskCapacity { return _diskCapacity; }
- (void)setDiskCapacity:(NSUInteger)value { _diskCapacity = value; }
- (NSUInteger)currentMemoryUsage { return 0; }
- (NSUInteger)currentDiskUsage { return 0; }

@end

// the session configuration holds its cache by association, the configuration class predates this file
static char URLCacheKey;

@implementation NSURLSessionConfiguration (NSURLCache)

- (NSURLCache *)URLCache
{
    return objc_getAssociatedObject(self, &URLCacheKey);
}

- (void)setURLCache:(NSURLCache *)cache
{
    objc_setAssociatedObject(self, &URLCacheKey, cache, OBJC_ASSOCIATION_RETAIN);
}

@end

// the rest of the configuration's settings: held so they read back, the loader here does not act on them
#define CONFIG_OBJECT(getter, setter) \
    static char getter##Key; \
    - (id)getter { return objc_getAssociatedObject(self, &getter##Key); } \
    - (void)setter:(id)value { objc_setAssociatedObject(self, &getter##Key, value, OBJC_ASSOCIATION_COPY); }
#define CONFIG_SCALAR(type, getter, setter, initial) \
    static char getter##Key; \
    - (type)getter { NSNumber *n = objc_getAssociatedObject(self, &getter##Key); return n ? (type)[n longLongValue] : (initial); } \
    - (void)setter:(type)value { objc_setAssociatedObject(self, &getter##Key, [NSNumber numberWithLongLong:(long long)value], OBJC_ASSOCIATION_RETAIN); }

@implementation NSURLSessionConfiguration (PDSettings)

#define CONFIG_RETAINED(getter, setter) \
    static char getter##Key; \
    - (id)getter { return objc_getAssociatedObject(self, &getter##Key); } \
    - (void)setter:(id)value { objc_setAssociatedObject(self, &getter##Key, value, OBJC_ASSOCIATION_RETAIN); }
CONFIG_RETAINED(HTTPCookieStorage, setHTTPCookieStorage)
CONFIG_RETAINED(URLCredentialStorage, setURLCredentialStorage)
CONFIG_OBJECT(connectionProxyDictionary, setConnectionProxyDictionary)
CONFIG_OBJECT(protocolClasses, setProtocolClasses)
CONFIG_OBJECT(sharedContainerIdentifier, setSharedContainerIdentifier)
CONFIG_SCALAR(NSInteger, HTTPCookieAcceptPolicy, setHTTPCookieAcceptPolicy, 2)
CONFIG_SCALAR(BOOL, HTTPShouldSetCookies, setHTTPShouldSetCookies, YES)
CONFIG_SCALAR(BOOL, HTTPShouldUsePipelining, setHTTPShouldUsePipelining, NO)
CONFIG_SCALAR(NSInteger, HTTPMaximumConnectionsPerHost, setHTTPMaximumConnectionsPerHost, 6)
CONFIG_SCALAR(BOOL, waitsForConnectivity, setWaitsForConnectivity, NO)
CONFIG_SCALAR(BOOL, allowsExpensiveNetworkAccess, setAllowsExpensiveNetworkAccess, YES)
CONFIG_SCALAR(BOOL, allowsConstrainedNetworkAccess, setAllowsConstrainedNetworkAccess, YES)
CONFIG_SCALAR(NSUInteger, networkServiceType, setNetworkServiceType, 0)
CONFIG_SCALAR(BOOL, sessionSendsLaunchEvents, setSessionSendsLaunchEvents, YES)
CONFIG_SCALAR(int, TLSMaximumSupportedProtocol, setTLSMaximumSupportedProtocol, 0)
CONFIG_SCALAR(uint16_t, TLSMinimumSupportedProtocolVersion, setTLSMinimumSupportedProtocolVersion, 0x0301)
CONFIG_SCALAR(uint16_t, TLSMaximumSupportedProtocolVersion, setTLSMaximumSupportedProtocolVersion, 0x0304)
CONFIG_SCALAR(NSInteger, multipathServiceType, setMultipathServiceType, 0)
CONFIG_SCALAR(BOOL, requiresDNSSECValidation, setRequiresDNSSECValidation, NO)

@end
