// NSFoundationClasses.m - Foundation classes apps link that the rest of this Foundation lacks: the object cache,
// HTTP cookies and their store, the credential store, pointer function descriptions, data storage units, the
// scripting suite registry, AppleScript tasks and web socket tasks
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Cookies and credentials live in the process and are lost when it exits. There is no AppleScript and no web
// socket transport, so those tasks fail when they are started, the way they do without a connection.

#import <Foundation/Foundation.h>
#import <Foundation/NSMeasurement.h>
#import <Foundation/NSURLSession.h>
#import <Foundation/NSURLAuthenticationChallenge.h>

static const NSInteger kFeatureUnsupported = 3328; // NSFeatureUnsupportedError

// keeps objects until a count or cost limit is passed, then drops the oldest first
@interface NSCache : NSObject {
    NSMutableDictionary *_objects;
    NSMutableArray *_order;
    NSMutableDictionary *_costs;
    NSUInteger _totalCost, _countLimit, _totalCostLimit;
    NSString *_name;
    id _delegate;
    BOOL _evicts;
    NSRecursiveLock *_lock;
}
@property (copy) NSString *name;
@property (assign) id delegate;
@property NSUInteger countLimit;
@property NSUInteger totalCostLimit;
@property BOOL evictsObjectsWithDiscardedContent;
- (id)objectForKey:(id)key;
- (void)setObject:(id)obj forKey:(id)key;
- (void)setObject:(id)obj forKey:(id)key cost:(NSUInteger)g;
- (void)removeObjectForKey:(id)key;
- (void)removeAllObjects;
@end

@implementation NSCache
@synthesize name = _name, delegate = _delegate, evictsObjectsWithDiscardedContent = _evicts;

- (instancetype)init
{
    if ((self = [super init])) {
        _objects = [[NSMutableDictionary alloc] init];
        _order = [[NSMutableArray alloc] init];
        _costs = [[NSMutableDictionary alloc] init];
        _lock = [[NSRecursiveLock alloc] init];
        _evicts = YES;
    }
    return self;
}

- (void)dealloc
{
    [_objects release];
    [_order release];
    [_costs release];
    [_name release];
    [_lock release];
    [super dealloc];
}

- (id)objectForKey:(id)key
{
    [_lock lock];
    id obj = [[_objects objectForKey:key] retain];
    [_lock unlock];
    return [obj autorelease];
}

- (void)_removeKey:(id)key notify:(BOOL)notify
{
    id obj = [[_objects objectForKey:key] retain];
    if (obj == nil)
        return;
    if (notify && [_delegate respondsToSelector:@selector(cache:willEvictObject:)])
        [_delegate cache:self willEvictObject:obj];
    _totalCost -= [[_costs objectForKey:key] unsignedIntegerValue];
    [_costs removeObjectForKey:key];
    [_objects removeObjectForKey:key];
    [_order removeObject:key];
    [obj release];
}

- (void)_trim
{
    while ([_order count] && ((_countLimit && [_order count] > _countLimit) || (_totalCostLimit && _totalCost > _totalCostLimit)))
        [self _removeKey:[[[_order objectAtIndex:0] retain] autorelease] notify:YES];
}

- (void)setObject:(id)obj forKey:(id)key cost:(NSUInteger)g
{
    if (obj == nil || key == nil)
        return;
    [_lock lock];
    [self _removeKey:key notify:NO];
    [_objects setObject:obj forKey:key];
    [_costs setObject:[NSNumber numberWithUnsignedInteger:g] forKey:key];
    [_order addObject:key];
    _totalCost += g;
    [self _trim];
    [_lock unlock];
}

- (void)setObject:(id)obj forKey:(id)key { [self setObject:obj forKey:key cost:0]; }

- (void)removeObjectForKey:(id)key
{
    [_lock lock];
    [self _removeKey:key notify:NO];
    [_lock unlock];
}

- (void)removeAllObjects
{
    [_lock lock];
    [_objects removeAllObjects];
    [_order removeAllObjects];
    [_costs removeAllObjects];
    _totalCost = 0;
    [_lock unlock];
}

- (NSUInteger)countLimit { return _countLimit; }
- (void)setCountLimit:(NSUInteger)limit
{
    [_lock lock];
    _countLimit = limit;
    [self _trim];
    [_lock unlock];
}
- (NSUInteger)totalCostLimit { return _totalCostLimit; }
- (void)setTotalCostLimit:(NSUInteger)limit
{
    [_lock lock];
    _totalCostLimit = limit;
    [self _trim];
    [_lock unlock];
}
@end

NSString *const NSHTTPCookieName = @"Name";
NSString *const NSHTTPCookieValue = @"Value";
NSString *const NSHTTPCookieOriginURL = @"OriginURL";
NSString *const NSHTTPCookieVersion = @"Version";
NSString *const NSHTTPCookieDomain = @"Domain";
NSString *const NSHTTPCookiePath = @"Path";
NSString *const NSHTTPCookieExpires = @"Expires";
NSString *const NSHTTPCookieComment = @"Comment";
NSString *const NSHTTPCookieCommentURL = @"CommentURL";
NSString *const NSHTTPCookiePort = @"Port";
NSString *const NSHTTPCookieSameSitePolicy = @"SameSite";
extern NSString *const NSHTTPCookieDiscard, *const NSHTTPCookieMaximumAge, *const NSHTTPCookieSecure;

// a cookie is its property dictionary, keyed as NSHTTPCookieName and the rest
@interface NSHTTPCookie : NSObject {
    NSDictionary *_properties;
}
@end

@implementation NSHTTPCookie

+ (instancetype)cookieWithProperties:(NSDictionary *)properties
{
    return [[[self alloc] initWithProperties:properties] autorelease];
}

- (instancetype)initWithProperties:(NSDictionary *)properties
{
    NSMutableDictionary *p = [[properties mutableCopy] autorelease];
    if (p[NSHTTPCookieName] == nil || p[NSHTTPCookieValue] == nil) {
        [self release];
        return nil;
    }
    if (p[NSHTTPCookieDomain] == nil) {
        id origin = p[NSHTTPCookieOriginURL];
        NSURL *url = [origin isKindOfClass:[NSURL class]] ? origin : origin ? [NSURL URLWithString:origin] : nil;
        if ([url host] == nil) {
            [self release];
            return nil;
        }
        p[NSHTTPCookieDomain] = [url host];
    }
    if (p[NSHTTPCookiePath] == nil)
        p[NSHTTPCookiePath] = @"/";
    id age = p[NSHTTPCookieMaximumAge];
    if (age && p[NSHTTPCookieExpires] == nil)
        p[NSHTTPCookieExpires] = [NSDate dateWithTimeIntervalSinceNow:[age doubleValue]];
    if ((self = [super init]))
        _properties = [p copy];
    return self;
}

- (void)dealloc
{
    [_properties release];
    [super dealloc];
}

- (NSDictionary *)properties { return _properties; }
- (NSString *)name { return _properties[NSHTTPCookieName]; }
- (NSString *)value { return _properties[NSHTTPCookieValue]; }
- (NSString *)domain { return _properties[NSHTTPCookieDomain]; }
- (NSString *)path { return _properties[NSHTTPCookiePath]; }
- (NSUInteger)version { return [_properties[NSHTTPCookieVersion] unsignedIntegerValue]; }
- (NSString *)comment { return _properties[NSHTTPCookieComment]; }
- (NSURL *)commentURL { id u = _properties[NSHTTPCookieCommentURL]; return [u isKindOfClass:[NSString class]] ? [NSURL URLWithString:u] : u; }
- (NSArray *)portList { return nil; }
- (BOOL)isSecure { return [_properties[NSHTTPCookieSecure] boolValue] || [_properties[NSHTTPCookieSecure] isEqual:@"TRUE"]; }
- (BOOL)isHTTPOnly { return _properties[@"HttpOnly"] != nil; }
- (BOOL)isSessionOnly { return _properties[NSHTTPCookieExpires] == nil || [_properties[NSHTTPCookieDiscard] boolValue]; }
- (NSString *)sameSitePolicy { return _properties[NSHTTPCookieSameSitePolicy]; }

- (NSDate *)expiresDate
{
    id e = _properties[NSHTTPCookieExpires];
    return [e isKindOfClass:[NSDate class]] ? e : nil;
}

- (BOOL)isEqual:(id)other
{
    return [other isKindOfClass:[NSHTTPCookie class]] && [[self name] isEqual:[other name]] &&
           [[self domain] caseInsensitiveCompare:[other domain]] == NSOrderedSame && [[self path] isEqual:[other path]];
}

- (NSUInteger)hash { return [[self name] hash] ^ [[[self domain] lowercaseString] hash]; }

// each Set-Cookie value as name=value then attributes; a value holding several cookies is split at commas
// that are followed by a new name=value, not those inside an Expires date
+ (NSArray *)cookiesWithResponseHeaderFields:(NSDictionary *)headerFields forURL:(NSURL *)URL
{
    NSMutableArray *cookies = [NSMutableArray array];
    for (NSString *field in headerFields) {
        if ([field caseInsensitiveCompare:@"Set-Cookie"] != NSOrderedSame)
            continue;
        NSString *header = headerFields[field];
        NSMutableArray *parts = [NSMutableArray array];
        NSUInteger start = 0;
        for (NSUInteger i = 0; i < [header length]; i++) {
            if ([header characterAtIndex:i] != ',')
                continue;
            NSString *rest = [header substringFromIndex:i + 1];
            NSRange eq = [rest rangeOfString:@"="], semi = [rest rangeOfString:@";"];
            if (eq.location != NSNotFound && (semi.location == NSNotFound || eq.location < semi.location) &&
                [[rest substringToIndex:eq.location] rangeOfString:@" "].location != 1) {
                NSString *name = [[rest substringToIndex:eq.location] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
                if ([name length] && [name rangeOfString:@" "].location == NSNotFound) {
                    [parts addObject:[header substringWithRange:NSMakeRange(start, i - start)]];
                    start = i + 1;
                }
            }
        }
        [parts addObject:[header substringFromIndex:start]];
        for (NSString *part in parts) {
            NSArray *attrs = [part componentsSeparatedByString:@";"];
            NSString *first = [attrs[0] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
            NSRange eq = [first rangeOfString:@"="];
            if (eq.location == NSNotFound)
                continue;
            NSMutableDictionary *p = [NSMutableDictionary dictionary];
            p[NSHTTPCookieName] = [first substringToIndex:eq.location];
            p[NSHTTPCookieValue] = [first substringFromIndex:eq.location + 1];
            p[NSHTTPCookieOriginURL] = URL;
            for (NSUInteger i = 1; i < [attrs count]; i++) {
                NSString *a = [attrs[i] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
                NSRange e = [a rangeOfString:@"="];
                NSString *key = (e.location == NSNotFound ? a : [a substringToIndex:e.location]).lowercaseString;
                NSString *val = e.location == NSNotFound ? @"" : [a substringFromIndex:e.location + 1];
                if ([key isEqual:@"domain"])
                    p[NSHTTPCookieDomain] = val;
                else if ([key isEqual:@"path"])
                    p[NSHTTPCookiePath] = val;
                else if ([key isEqual:@"max-age"])
                    p[NSHTTPCookieMaximumAge] = val;
                else if ([key isEqual:@"secure"])
                    p[NSHTTPCookieSecure] = @"TRUE";
                else if ([key isEqual:@"httponly"])
                    p[@"HttpOnly"] = @"TRUE";
                else if ([key isEqual:@"samesite"])
                    p[NSHTTPCookieSameSitePolicy] = val;
                else if ([key isEqual:@"expires"]) {
                    NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];
                    f.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
                    f.dateFormat = @"EEE, dd MMM yyyy HH:mm:ss zzz";
                    NSDate *d = [f dateFromString:val];
                    if (d)
                        p[NSHTTPCookieExpires] = d;
                }
            }
            NSHTTPCookie *c = [NSHTTPCookie cookieWithProperties:p];
            if (c)
                [cookies addObject:c];
        }
    }
    return cookies;
}

+ (NSDictionary *)requestHeaderFieldsWithCookies:(NSArray *)cookies
{
    if ([cookies count] == 0)
        return @{};
    NSMutableArray *pairs = [NSMutableArray array];
    for (NSHTTPCookie *c in cookies)
        [pairs addObject:[NSString stringWithFormat:@"%@=%@", [c name], [c value]]];
    return @{ @"Cookie" : [pairs componentsJoinedByString:@"; "] };
}

@end

// the cookies this process has been given, matched to URLs by domain suffix and path prefix
@interface NSHTTPCookieStorage : NSObject {
    NSMutableArray *_cookies;
    NSUInteger _policy;
}
@end

@implementation NSHTTPCookieStorage

+ (NSHTTPCookieStorage *)sharedHTTPCookieStorage
{
    static NSHTTPCookieStorage *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[NSHTTPCookieStorage alloc] init]; });
    return shared;
}

+ (NSHTTPCookieStorage *)sharedCookieStorageForGroupContainerIdentifier:(NSString *)identifier
{
    return [self sharedHTTPCookieStorage];
}

- (instancetype)init
{
    if ((self = [super init])) {
        _cookies = [[NSMutableArray alloc] init];
        _policy = 2; // NSHTTPCookieAcceptPolicyOnlyFromMainDocumentDomain
    }
    return self;
}

- (void)dealloc
{
    [_cookies release];
    [super dealloc];
}

- (NSArray *)cookies
{
    @synchronized (self) {
        return [[_cookies copy] autorelease];
    }
}

- (void)setCookie:(NSHTTPCookie *)cookie
{
    if (cookie == nil || _policy == 1) // NSHTTPCookieAcceptPolicyNever
        return;
    @synchronized (self) {
        [_cookies removeObject:cookie];
        NSDate *expires = [cookie expiresDate];
        if (expires == nil || [expires timeIntervalSinceNow] > 0)
            [_cookies addObject:cookie];
    }
    [[NSNotificationCenter defaultCenter] postNotificationName:@"NSHTTPCookieManagerCookiesChangedNotification" object:self];
}

- (void)deleteCookie:(NSHTTPCookie *)cookie
{
    @synchronized (self) {
        [_cookies removeObject:cookie];
    }
}

- (void)removeCookiesSinceDate:(NSDate *)date
{
    @synchronized (self) {
        [_cookies removeAllObjects];
    }
}

- (NSArray *)cookiesForURL:(NSURL *)URL
{
    NSString *host = [[URL host] lowercaseString], *path = [URL path];
    if (host == nil)
        return @[];
    if ([path length] == 0)
        path = @"/";
    NSMutableArray *out = [NSMutableArray array];
    @synchronized (self) {
        for (NSHTTPCookie *c in _cookies) {
            NSString *domain = [[c domain] lowercaseString];
            BOOL dot = [domain hasPrefix:@"."];
            NSString *bare = dot ? [domain substringFromIndex:1] : domain;
            BOOL domainOK = [host isEqual:bare] || (dot && [host hasSuffix:domain]);
            BOOL schemeOK = ![c isSecure] || [[URL scheme] caseInsensitiveCompare:@"https"] == NSOrderedSame;
            NSDate *expires = [c expiresDate];
            if (domainOK && schemeOK && [path hasPrefix:[c path]] && (expires == nil || [expires timeIntervalSinceNow] > 0))
                [out addObject:c];
        }
    }
    return out;
}

- (void)setCookies:(NSArray *)cookies forURL:(NSURL *)URL mainDocumentURL:(NSURL *)mainDocumentURL
{
    for (NSHTTPCookie *c in cookies)
        [self setCookie:c];
}

- (NSArray *)sortedCookiesUsingDescriptors:(NSArray *)sortOrder
{
    return [[self cookies] sortedArrayUsingDescriptors:sortOrder];
}

- (NSUInteger)cookieAcceptPolicy { return _policy; }
- (void)setCookieAcceptPolicy:(NSUInteger)policy { _policy = policy; }

@end

// credentials by protection space, then by user
@interface NSURLCredentialStorage : NSObject {
    NSMutableDictionary *_spaces;
    NSMutableDictionary *_defaults;
}
@end

@implementation NSURLCredentialStorage

+ (NSURLCredentialStorage *)sharedCredentialStorage
{
    static NSURLCredentialStorage *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[NSURLCredentialStorage alloc] init]; });
    return shared;
}

- (instancetype)init
{
    if ((self = [super init])) {
        _spaces = [[NSMutableDictionary alloc] init];
        _defaults = [[NSMutableDictionary alloc] init];
    }
    return self;
}

- (void)dealloc
{
    [_spaces release];
    [_defaults release];
    [super dealloc];
}

- (NSDictionary *)allCredentials
{
    @synchronized (self) {
        return [[_spaces copy] autorelease];
    }
}

- (NSDictionary *)credentialsForProtectionSpace:(NSURLProtectionSpace *)space
{
    @synchronized (self) {
        return [[_spaces[space] copy] autorelease];
    }
}

- (void)setCredential:(NSURLCredential *)credential forProtectionSpace:(NSURLProtectionSpace *)space
{
    if (credential == nil || space == nil || [credential user] == nil)
        return;
    @synchronized (self) {
        NSMutableDictionary *users = _spaces[space];
        if (users == nil) {
            users = [NSMutableDictionary dictionary];
            _spaces[space] = users;
        }
        users[[credential user]] = credential;
    }
}

- (void)removeCredential:(NSURLCredential *)credential forProtectionSpace:(NSURLProtectionSpace *)space
{
    @synchronized (self) {
        [_spaces[space] removeObjectForKey:[credential user]];
        if ([_defaults[space] isEqual:credential])
            [_defaults removeObjectForKey:space];
    }
}

- (void)removeCredential:(NSURLCredential *)credential forProtectionSpace:(NSURLProtectionSpace *)space options:(NSDictionary *)options
{
    [self removeCredential:credential forProtectionSpace:space];
}

- (NSURLCredential *)defaultCredentialForProtectionSpace:(NSURLProtectionSpace *)space
{
    @synchronized (self) {
        return [[_defaults[space] retain] autorelease];
    }
}

- (void)setDefaultCredential:(NSURLCredential *)credential forProtectionSpace:(NSURLProtectionSpace *)space
{
    [self setCredential:credential forProtectionSpace:space];
    @synchronized (self) {
        if (credential && space)
            _defaults[space] = credential;
    }
}

@end

// a description of how a pointer collection treats its members, its functions filled in from the options
@interface NSPointerFunctions : NSObject <NSCopying> {
    NSUInteger _options;
@public
    NSUInteger (*_hashFunction)(const void *, NSUInteger (*)(const void *));
    BOOL (*_isEqualFunction)(const void *, const void *, NSUInteger (*)(const void *));
    NSUInteger (*_sizeFunction)(const void *);
    NSString *(*_descriptionFunction)(const void *);
    void (*_relinquishFunction)(const void *, NSUInteger (*)(const void *));
    void *(*_acquireFunction)(const void *, NSUInteger (*)(const void *), BOOL);
    BOOL _usesStrongWriteBarrier, _usesWeakReadAndWriteBarriers;
}
@end

@implementation NSPointerFunctions

+ (instancetype)pointerFunctionsWithOptions:(NSUInteger)options
{
    return [[[self alloc] initWithOptions:options] autorelease];
}

- (instancetype)initWithOptions:(NSUInteger)options
{
    if ((self = [super init]))
        _options = options;
    return self;
}

- (id)copyWithZone:(NSZone *)zone
{
    NSPointerFunctions *c = [[NSPointerFunctions allocWithZone:zone] initWithOptions:_options];
    c->_hashFunction = _hashFunction;
    c->_isEqualFunction = _isEqualFunction;
    c->_sizeFunction = _sizeFunction;
    c->_descriptionFunction = _descriptionFunction;
    c->_relinquishFunction = _relinquishFunction;
    c->_acquireFunction = _acquireFunction;
    c->_usesStrongWriteBarrier = _usesStrongWriteBarrier;
    c->_usesWeakReadAndWriteBarriers = _usesWeakReadAndWriteBarriers;
    return c;
}

- (NSUInteger (*)(const void *, NSUInteger (*)(const void *)))hashFunction { return _hashFunction; }
- (void)setHashFunction:(NSUInteger (*)(const void *, NSUInteger (*)(const void *)))f { _hashFunction = f; }
- (BOOL (*)(const void *, const void *, NSUInteger (*)(const void *)))isEqualFunction { return _isEqualFunction; }
- (void)setIsEqualFunction:(BOOL (*)(const void *, const void *, NSUInteger (*)(const void *)))f { _isEqualFunction = f; }
- (NSUInteger (*)(const void *))sizeFunction { return _sizeFunction; }
- (void)setSizeFunction:(NSUInteger (*)(const void *))f { _sizeFunction = f; }
- (NSString *(*)(const void *))descriptionFunction { return _descriptionFunction; }
- (void)setDescriptionFunction:(NSString *(*)(const void *))f { _descriptionFunction = f; }
- (void (*)(const void *, NSUInteger (*)(const void *)))relinquishFunction { return _relinquishFunction; }
- (void)setRelinquishFunction:(void (*)(const void *, NSUInteger (*)(const void *)))f { _relinquishFunction = f; }
- (void *(*)(const void *, NSUInteger (*)(const void *), BOOL))acquireFunction { return _acquireFunction; }
- (void)setAcquireFunction:(void *(*)(const void *, NSUInteger (*)(const void *), BOOL))f { _acquireFunction = f; }
- (BOOL)usesStrongWriteBarrier { return _usesStrongWriteBarrier; }
- (void)setUsesStrongWriteBarrier:(BOOL)b { _usesStrongWriteBarrier = b; }
- (BOOL)usesWeakReadAndWriteBarriers { return _usesWeakReadAndWriteBarriers; }
- (NSUInteger)_pd_options { return _options; }
- (void)setUsesWeakReadAndWriteBarriers:(BOOL)b { _usesWeakReadAndWriteBarriers = b; }

@end

// data sizes in bytes as the base unit, decimal and binary prefixes
@interface NSUnitInformationStorage : NSDimension
@end

@implementation NSUnitInformationStorage

static NSUnitInformationStorage *storageUnit(NSString *symbol, double bytes)
{
    NSUnitConverterLinear *c = [[[NSUnitConverterLinear alloc] initWithCoefficient:bytes] autorelease];
    return [[[NSUnitInformationStorage alloc] initWithSymbol:symbol converter:c] autorelease];
}

+ (instancetype)baseUnit { return [self bytes]; }
+ (instancetype)bytes { return storageUnit(@"B", 1); }
+ (instancetype)bits { return storageUnit(@"bit", 0.125); }
+ (instancetype)nibbles { return storageUnit(@"nibble", 0.5); }
+ (instancetype)kilobytes { return storageUnit(@"kB", 1e3); }
+ (instancetype)megabytes { return storageUnit(@"MB", 1e6); }
+ (instancetype)gigabytes { return storageUnit(@"GB", 1e9); }
+ (instancetype)terabytes { return storageUnit(@"TB", 1e12); }
+ (instancetype)petabytes { return storageUnit(@"PB", 1e15); }
+ (instancetype)kibibytes { return storageUnit(@"KiB", 1024.0); }
+ (instancetype)mebibytes { return storageUnit(@"MiB", 1048576.0); }
+ (instancetype)gibibytes { return storageUnit(@"GiB", 1073741824.0); }
+ (instancetype)tebibytes { return storageUnit(@"TiB", 1099511627776.0); }
+ (instancetype)kilobits { return storageUnit(@"kb", 125); }
+ (instancetype)megabits { return storageUnit(@"Mb", 125e3); }
+ (instancetype)gigabits { return storageUnit(@"Gb", 125e6); }

@end

// the registry of scripting suites, which no Apple event reaches here
@interface NSScriptSuiteRegistry : NSObject
@end

@implementation NSScriptSuiteRegistry

+ (NSScriptSuiteRegistry *)sharedScriptSuiteRegistry
{
    static NSScriptSuiteRegistry *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[NSScriptSuiteRegistry alloc] init]; });
    return shared;
}

+ (void)setSharedScriptSuiteRegistry:(NSScriptSuiteRegistry *)registry { }
- (void)loadSuitesFromBundle:(NSBundle *)bundle { }
- (void)loadSuiteWithDictionary:(NSDictionary *)suiteDeclaration fromBundle:(NSBundle *)bundle { }
- (NSArray *)suiteNames { return @[]; }
- (id)classDescriptionWithAppleEventCode:(unsigned int)appleEventCode { return nil; }
- (NSDictionary *)classDescriptionsInSuite:(NSString *)suiteName { return @{}; }
- (NSDictionary *)commandDescriptionsInSuite:(NSString *)suiteName { return @{}; }

@end

// user scripts run from the Application Scripts folder; there is no script runner, so the task does not start
@interface NSUserScriptTask : NSObject {
    NSURL *_scriptURL;
}
@end

@implementation NSUserScriptTask

- (instancetype)initWithURL:(NSURL *)url error:(NSError **)error
{
    if (error)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:kFeatureUnsupported userInfo:nil];
    [self release];
    return nil;
}

- (NSURL *)scriptURL { return _scriptURL; }

@end

@interface NSUserAppleScriptTask : NSUserScriptTask
@end

@implementation NSUserAppleScriptTask

- (void)executeWithAppleEvent:(id)event completionHandler:(void (^)(id, NSError *))handler
{
    if (handler)
        handler(nil, [NSError errorWithDomain:NSCocoaErrorDomain code:kFeatureUnsupported userInfo:nil]);
}

@end

@implementation NSURLSessionWebSocketTask

static NSError *socketError(void)
{
    return [NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorCannotConnectToHost userInfo:nil];
}

- (void)sendMessage:(NSURLSessionWebSocketMessage *)message completionHandler:(void (^)(NSError *))completionHandler
{
    if (completionHandler)
        completionHandler(socketError());
}

- (void)receiveMessageWithCompletionHandler:(void (^)(NSURLSessionWebSocketMessage *, NSError *))completionHandler
{
    if (completionHandler)
        completionHandler(nil, socketError());
}

- (void)sendPingWithPongReceiveHandler:(void (^)(NSError *))pongReceiveHandler
{
    if (pongReceiveHandler)
        pongReceiveHandler(socketError());
}

- (void)cancelWithCloseCode:(NSInteger)closeCode reason:(NSData *)reason
{
    _closeCode = closeCode;
    [self cancel];
}

- (NSInteger)closeCode { return _closeCode; }
- (NSData *)closeReason { return nil; }
- (NSInteger)maximumMessageSize { return 1048576; }
- (void)setMaximumMessageSize:(NSInteger)size { }

@end
