// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// WebKit's classes as views that load nothing, so apps that show web content in one window still start.
// Navigation delegates are never called, the way a page that is still loading behaves
#import <WebKit/WebKit.h>

@implementation WKUserScript {
    NSString *_source;
    NSInteger _injectionTime;
    BOOL _forMainFrameOnly;
}

- (instancetype)initWithSource:(NSString *)source injectionTime:(NSInteger)injectionTime forMainFrameOnly:(BOOL)forMainFrameOnly
{
    if ((self = [super init])) {
        _source = [source copy];
        _injectionTime = injectionTime;
        _forMainFrameOnly = forMainFrameOnly;
    }
    return self;
}

- (void)dealloc
{
    [_source release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    return [self retain];
}

- (NSString *)source
{
    return _source;
}

- (NSInteger)injectionTime
{
    return _injectionTime;
}

- (BOOL)isForMainFrameOnly
{
    return _forMainFrameOnly;
}
@end

@implementation WKUserContentController {
    NSMutableArray *_scripts;
}

- (instancetype)init
{
    if ((self = [super init]))
        _scripts = [NSMutableArray new];
    return self;
}

- (void)dealloc
{
    [_scripts release];
    [super dealloc];
}

- (NSArray *)userScripts
{
    return [[_scripts copy] autorelease];
}

- (void)addUserScript:(WKUserScript *)userScript
{
    if (userScript)
        [_scripts addObject:userScript];
}

- (void)removeAllUserScripts
{
    [_scripts removeAllObjects];
}

- (void)addScriptMessageHandler:(id)handler name:(NSString *)name
{
}

- (void)removeScriptMessageHandlerForName:(NSString *)name
{
}
@end

@implementation WKWebViewConfiguration
@synthesize userContentController = _userContentController;

- (instancetype)init
{
    if ((self = [super init]))
        _userContentController = [WKUserContentController new];
    return self;
}

- (void)dealloc
{
    [_userContentController release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    WKWebViewConfiguration *copy = [[WKWebViewConfiguration allocWithZone:zone] init];

    copy.userContentController = _userContentController;
    return copy;
}

// keys apps set on the configuration and its preferences, accepted and ignored
- (void)setValue:(id)value forUndefinedKey:(NSString *)key
{
}

- (id)valueForUndefinedKey:(NSString *)key
{
    return nil;
}
@end

@implementation WKNavigation
@end

@implementation WKWebView {
    WKWebViewConfiguration *_configuration;
}
@synthesize navigationDelegate = _navigationDelegate;
@synthesize UIDelegate = _UIDelegate;

- (instancetype)initWithFrame:(NSRect)frame configuration:(WKWebViewConfiguration *)configuration
{
    if ((self = [super initWithFrame:frame]))
        _configuration = configuration ? [configuration copy] : [WKWebViewConfiguration new];
    return self;
}

- (instancetype)initWithFrame:(NSRect)frame
{
    return [self initWithFrame:frame configuration:nil];
}

- (void)dealloc
{
    [_configuration release];
    [super dealloc];
}

- (WKWebViewConfiguration *)configuration
{
    return [[_configuration copy] autorelease];
}

- (BOOL)isLoading
{
    return NO;
}

- (WKNavigation *)loadHTMLString:(NSString *)string baseURL:(NSURL *)baseURL
{
    return nil;
}

- (WKNavigation *)loadRequest:(NSURLRequest *)request
{
    return nil;
}

- (WKNavigation *)loadFileURL:(NSURL *)URL allowingReadAccessToURL:(NSURL *)readAccessURL
{
    return nil;
}

- (void)evaluateJavaScript:(NSString *)javaScriptString completionHandler:(void (^)(id, NSError *))completionHandler
{
    if (completionHandler)
        completionHandler(nil, [NSError errorWithDomain:@"WKErrorDomain" code:4 userInfo:nil]);
}

- (void)stopLoading
{
}

- (void)setValue:(id)value forUndefinedKey:(NSString *)key
{
}

- (id)valueForUndefinedKey:(NSString *)key
{
    return nil;
}
@end

@implementation WebPreferences

+ (WebPreferences *)standardPreferences
{
    static WebPreferences *standard;

    if (!standard)
        standard = [WebPreferences new];
    return standard;
}

- (void)setValue:(id)value forUndefinedKey:(NSString *)key
{
}

- (id)valueForUndefinedKey:(NSString *)key
{
    return nil;
}
@end

@implementation WebFrame
- (instancetype)initWithWebView:(WebView *)view
{
    if ((self = [super init]))
        _webView = view;
    return self;
}
- (void)dealloc { [_html release]; [_baseURL release]; [super dealloc]; }
- (WebView *)webView { return _webView; }
- (void)loadHTMLString:(NSString *)string baseURL:(NSURL *)baseURL
{
    [_html release];
    _html = [string copy];
    [_baseURL release];
    _baseURL = [baseURL copy];
}
- (void)loadRequest:(NSURLRequest *)request { }
- (void)stopLoading { }
- (void)reload { }
- (NSString *)name { return @""; }
- (WebFrame *)parentFrame { return nil; }
@end

static NSMutableSet *sLocalSchemes;

@implementation WebView
+ (void)registerURLSchemeAsLocal:(NSString *)scheme
{
    if (sLocalSchemes == nil)
        sLocalSchemes = [[NSMutableSet alloc] init];
    [sLocalSchemes addObject:[scheme lowercaseString]];
}

+ (NSArray *)MIMETypesShownAsHTML { return @[ @"text/html", @"application/xhtml+xml" ]; }
+ (BOOL)canShowMIMEType:(NSString *)MIMEType { return [[self MIMETypesShownAsHTML] containsObject:[MIMEType lowercaseString]]; }

- (instancetype)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame])) {
        _mainFrame = [[WebFrame alloc] initWithWebView:self];
        _drawsBackground = YES;
    }
    return self;
}

- (void)dealloc
{
    [_mainFrame release];
    [_preferences release];
    [_groupName release];
    [_applicationName release];
    [_customUserAgent release];
    [super dealloc];
}

- (WebFrame *)mainFrame { return _mainFrame; }
- (void)setFrameLoadDelegate:(id)d { _frameLoadDelegate = d; }
- (id)frameLoadDelegate { return _frameLoadDelegate; }
- (void)setPolicyDelegate:(id)d { _policyDelegate = d; }
- (id)policyDelegate { return _policyDelegate; }
- (void)setUIDelegate:(id)d { _UIDelegate = d; }
- (id)UIDelegate { return _UIDelegate; }
- (void)setResourceLoadDelegate:(id)d { _resourceLoadDelegate = d; }
- (id)resourceLoadDelegate { return _resourceLoadDelegate; }
- (void)setDownloadDelegate:(id)d { _downloadDelegate = d; }
- (id)downloadDelegate { return _downloadDelegate; }
- (void)setPreferences:(WebPreferences *)p { [_preferences autorelease]; _preferences = [p retain]; }
- (WebPreferences *)preferences { return _preferences ? _preferences : [WebPreferences standardPreferences]; }
- (void)setGroupName:(NSString *)n { [_groupName autorelease]; _groupName = [n copy]; }
- (NSString *)groupName { return _groupName; }
- (void)setApplicationNameForUserAgent:(NSString *)n { [_applicationName autorelease]; _applicationName = [n copy]; }
- (NSString *)applicationNameForUserAgent { return _applicationName; }
- (void)setCustomUserAgent:(NSString *)u { [_customUserAgent autorelease]; _customUserAgent = [u copy]; }
- (NSString *)customUserAgent { return _customUserAgent; }
- (void)setDrawsBackground:(BOOL)flag { _drawsBackground = flag; }
- (BOOL)drawsBackground { return _drawsBackground; }
- (NSString *)mainFrameURL { return nil; }
- (BOOL)isLoading { return NO; }
- (double)estimatedProgress { return 0; }
- (BOOL)canGoBack { return NO; }
- (BOOL)canGoForward { return NO; }
- (BOOL)goBack { return NO; }
- (BOOL)goForward { return NO; }
- (void)stopLoading:(id)sender { }
- (void)reload:(id)sender { }
- (NSString *)stringByEvaluatingJavaScriptFromString:(NSString *)script { return @""; }
- (id)windowScriptObject { return nil; }
- (void)setMaintainsBackForwardList:(BOOL)flag { }
- (void)setTextSizeMultiplier:(float)multiplier { }
@end

NSString *const WKWebsiteDataTypeCookies = @"WKWebsiteDataTypeCookies";
NSString *const WKWebsiteDataTypeLocalStorage = @"WKWebsiteDataTypeLocalStorage";
NSString *const WKWebsiteDataTypeDiskCache = @"WKWebsiteDataTypeDiskCache";
NSString *const WKWebsiteDataTypeMemoryCache = @"WKWebsiteDataTypeMemoryCache";

@implementation WKWebsiteDataStore {
    BOOL _persistent;
}

+ (WKWebsiteDataStore *)defaultDataStore
{
    static WKWebsiteDataStore *store;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ store = [[WKWebsiteDataStore alloc] init]; store->_persistent = YES; });
    return store;
}

+ (WKWebsiteDataStore *)nonPersistentDataStore { return [[[self alloc] init] autorelease]; }
- (BOOL)isPersistent { return _persistent; }

+ (NSSet *)allWebsiteDataTypes
{
    return [NSSet setWithObjects:WKWebsiteDataTypeCookies, WKWebsiteDataTypeLocalStorage, WKWebsiteDataTypeDiskCache,
                                 WKWebsiteDataTypeMemoryCache, nil];
}

- (void)fetchDataRecordsOfTypes:(NSSet *)types completionHandler:(void (^)(NSArray *))completionHandler
{
    void (^h)(NSArray *) = [completionHandler copy];
    dispatch_async(dispatch_get_main_queue(), ^{ h(@[]); [h release]; });
}

- (void)removeDataOfTypes:(NSSet *)types modifiedSince:(NSDate *)date completionHandler:(void (^)(void))completionHandler
{
    void (^h)(void) = [completionHandler copy];
    dispatch_async(dispatch_get_main_queue(), ^{ h(); [h release]; });
}

- (void)removeDataOfTypes:(NSSet *)types forDataRecords:(NSArray *)records completionHandler:(void (^)(void))completionHandler
{
    [self removeDataOfTypes:types modifiedSince:nil completionHandler:completionHandler];
}
@end

NSString *const WebViewProgressStartedNotification = @"WebProgressStartedNotification";
NSString *const WebViewProgressEstimateChangedNotification = @"WebProgressEstimateChangedNotification";
NSString *const WebViewProgressFinishedNotification = @"WebProgressFinishedNotification";

// the JavaScript undefined value as an object, one shared instance
@interface WebUndefined : NSObject
+ (WebUndefined *)undefined;
@end

@implementation WebUndefined
+ (WebUndefined *)undefined
{
    static WebUndefined *u;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ u = [[WebUndefined alloc] init]; });
    return u;
}
- (NSString *)description { return @"undefined"; }
@end

NSString *const WKWebsiteDataTypeFetchCache = @"WKWebsiteDataTypeFetchCache";
NSString *const WKWebsiteDataTypeIndexedDBDatabases = @"WKWebsiteDataTypeIndexedDBDatabases";
NSString *const WKWebsiteDataTypeOfflineWebApplicationCache = @"WKWebsiteDataTypeOfflineWebApplicationCache";
NSString *const WKWebsiteDataTypeSessionStorage = @"WKWebsiteDataTypeSessionStorage";
NSString *const WKWebsiteDataTypeWebSQLDatabases = @"WKWebsiteDataTypeWebSQLDatabases";

// preferences and settings objects that hold their values
@interface WKPreferences : NSObject
@property BOOL javaScriptEnabled;
@property BOOL javaScriptCanOpenWindowsAutomatically;
@property CGFloat minimumFontSize;
@property BOOL tabFocusesLinks;
@property BOOL fraudulentWebsiteWarningEnabled;
@end
@implementation WKPreferences
@synthesize javaScriptEnabled = _javaScriptEnabled, javaScriptCanOpenWindowsAutomatically = _jsWindows,
    minimumFontSize = _minimumFontSize, tabFocusesLinks = _tabFocusesLinks, fraudulentWebsiteWarningEnabled = _fraud;
- (instancetype)init
{
    if ((self = [super init]))
        _javaScriptEnabled = YES;
    return self;
}
@end

@interface WKWebpagePreferences : NSObject
@property BOOL allowsContentJavaScript;
@property NSInteger preferredContentMode;
@end
@implementation WKWebpagePreferences
@synthesize allowsContentJavaScript = _allowsContentJavaScript, preferredContentMode = _preferredContentMode;
- (instancetype)init
{
    if ((self = [super init]))
        _allowsContentJavaScript = YES;
    return self;
}
@end

@interface WKProcessPool : NSObject
@end
@implementation WKProcessPool
@end

@interface WKSnapshotConfiguration : NSObject
@property CGRect rect;
@property (copy) NSNumber *snapshotWidth;
@property BOOL afterScreenUpdates;
@end
@implementation WKSnapshotConfiguration
@synthesize rect = _rect, snapshotWidth = _snapshotWidth, afterScreenUpdates = _afterScreenUpdates;
- (void)dealloc
{
    [_snapshotWidth release];
    [super dealloc];
}
@end

// the page's world and named client worlds, one object per name
@interface WKContentWorld : NSObject
@property (readonly, copy) NSString *name;
@end
@implementation WKContentWorld {
    NSString *_name;
}
+ (WKContentWorld *)worldNamed:(NSString *)name
{
    static NSMutableDictionary *worlds;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ worlds = [[NSMutableDictionary alloc] init]; });
    @synchronized (worlds) {
        NSString *key = name ? name : @"";
        WKContentWorld *w = worlds[key];
        if (w == nil) {
            w = [[[WKContentWorld alloc] init] autorelease];
            w->_name = [name copy];
            worlds[key] = w;
        }
        return w;
    }
}
+ (WKContentWorld *)pageWorld { return [self worldNamed:nil]; }
+ (WKContentWorld *)defaultClientWorld { return [self worldNamed:@"WKDefaultClientWorld"]; }
- (NSString *)name { return _name; }
@end

// content blocking rules are not compiled, so lookups and compiles report the store has no such list
@interface WKContentRuleListStore : NSObject
@end
@implementation WKContentRuleListStore
+ (instancetype)defaultStore
{
    static WKContentRuleListStore *store;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ store = [[WKContentRuleListStore alloc] init]; });
    return store;
}
+ (instancetype)storeWithURL:(NSURL *)url { return [self defaultStore]; }
- (void)lookUpContentRuleListForIdentifier:(NSString *)identifier completionHandler:(void (^)(id, NSError *))completionHandler
{
    if (completionHandler)
        completionHandler(nil, [NSError errorWithDomain:@"WKErrorDomain" code:7 userInfo:nil]);
}
- (void)compileContentRuleListForIdentifier:(NSString *)identifier encodedContentRuleList:(NSString *)encoded
                          completionHandler:(void (^)(id, NSError *))completionHandler
{
    if (completionHandler)
        completionHandler(nil, [NSError errorWithDomain:@"WKErrorDomain" code:6 userInfo:nil]);
}
- (void)removeContentRuleListForIdentifier:(NSString *)identifier completionHandler:(void (^)(NSError *))completionHandler
{
    if (completionHandler)
        completionHandler(nil);
}
- (void)getAvailableContentRuleListIdentifiers:(void (^)(NSArray *))completionHandler
{
    if (completionHandler)
        completionHandler(@[]);
}
@end
