// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// WebKit's classes as views that load nothing, so apps that show web content in one window still start.
// A page that is asked for fails to load and the navigation delegate hears so, which lets an app offer another way
#import <WebKit/WebKit.h>

// Foundation's cookie class has no header of its own yet
@interface NSHTTPCookie : NSObject
- (NSString *)name;
- (NSString *)domain;
- (NSString *)path;
@end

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

@implementation WKWebViewConfiguration {
    NSMutableDictionary *_schemeHandlers;
}
@synthesize userContentController = _userContentController, processPool = _processPool, preferences = _preferences,
    websiteDataStore = _websiteDataStore, defaultWebpagePreferences = _defaultWebpagePreferences,
    applicationNameForUserAgent = _applicationNameForUserAgent, suppressesIncrementalRendering = _suppressesIncrementalRendering,
    allowsAirPlayForMediaPlayback = _allowsAirPlayForMediaPlayback, upgradeKnownHostsToHTTPS = _upgradeKnownHostsToHTTPS,
    limitsNavigationsToAppBoundDomains = _limitsNavigationsToAppBoundDomains,
    mediaTypesRequiringUserActionForPlayback = _mediaTypesRequiringUserActionForPlayback,
    userInterfaceDirectionPolicy = _userInterfaceDirectionPolicy;

- (instancetype)init
{
    if ((self = [super init])) {
        _userContentController = [WKUserContentController new];
        _processPool = [WKProcessPool new];
        _preferences = [WKPreferences new];
        _websiteDataStore = [[WKWebsiteDataStore defaultDataStore] retain];
        _defaultWebpagePreferences = [WKWebpagePreferences new];
        _schemeHandlers = [NSMutableDictionary new];
        _allowsAirPlayForMediaPlayback = YES;
        _upgradeKnownHostsToHTTPS = YES;
    }
    return self;
}

- (void)dealloc
{
    [_userContentController release];
    [_processPool release];
    [_preferences release];
    [_websiteDataStore release];
    [_defaultWebpagePreferences release];
    [_applicationNameForUserAgent release];
    [_schemeHandlers release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    WKWebViewConfiguration *copy = [[WKWebViewConfiguration allocWithZone:zone] init];

    // a copy shares the objects, only the page preferences are its own
    copy.userContentController = _userContentController;
    copy.processPool = _processPool;
    copy.preferences = _preferences;
    copy.websiteDataStore = _websiteDataStore;
    copy.defaultWebpagePreferences = _defaultWebpagePreferences;
    copy.applicationNameForUserAgent = _applicationNameForUserAgent;
    copy->_suppressesIncrementalRendering = _suppressesIncrementalRendering;
    copy->_allowsAirPlayForMediaPlayback = _allowsAirPlayForMediaPlayback;
    copy->_upgradeKnownHostsToHTTPS = _upgradeKnownHostsToHTTPS;
    copy->_limitsNavigationsToAppBoundDomains = _limitsNavigationsToAppBoundDomains;
    copy->_mediaTypesRequiringUserActionForPlayback = _mediaTypesRequiringUserActionForPlayback;
    copy->_userInterfaceDirectionPolicy = _userInterfaceDirectionPolicy;
    [copy->_schemeHandlers setDictionary:_schemeHandlers];
    return copy;
}

- (void)setURLSchemeHandler:(id)handler forURLScheme:(NSString *)scheme
{
    if (handler)
        [_schemeHandlers setObject:handler forKey:[scheme lowercaseString]];
    else
        [_schemeHandlers removeObjectForKey:[scheme lowercaseString]];
}

- (id)urlSchemeHandlerForURLScheme:(NSString *)scheme
{
    return [_schemeHandlers objectForKey:[scheme lowercaseString]];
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
    NSURL *_URL;
    WKNavigation *_navigation;
}
@synthesize navigationDelegate = _navigationDelegate;
@synthesize UIDelegate = _UIDelegate;
@synthesize customUserAgent = _customUserAgent, allowsBackForwardNavigationGestures = _allowsBackForwardNavigationGestures,
    allowsLinkPreview = _allowsLinkPreview, allowsMagnification = _allowsMagnification, magnification = _magnification,
    pageZoom = _pageZoom, inspectable = _inspectable;

- (instancetype)initWithFrame:(NSRect)frame configuration:(WKWebViewConfiguration *)configuration
{
    if ((self = [super initWithFrame:frame])) {
        _configuration = configuration ? [configuration copy] : [WKWebViewConfiguration new];
        _allowsLinkPreview = YES;
        _magnification = 1;
        _pageZoom = 1;
    }
    return self;
}

- (instancetype)initWithFrame:(NSRect)frame
{
    return [self initWithFrame:frame configuration:nil];
}

- (void)dealloc
{
    [_configuration release];
    [_URL release];
    [_navigation release];
    [_customUserAgent release];
    [super dealloc];
}

- (WKWebViewConfiguration *)configuration
{
    return [[_configuration copy] autorelease];
}

- (BOOL)isLoading
{
    return _navigation != nil;
}

// the address last asked for, as it is while a page is on its way
- (void)setRequestedURL:(NSURL *)url
{
    NSURL *old = _URL;

    [self willChangeValueForKey:@"URL"];
    _URL = [url copy];
    [self didChangeValueForKey:@"URL"];
    [old release];
}

// nothing here can show a page. The delegate is told on a later turn of the run loop, as for any load that fails, unless
// the load was stopped or another one has begun
- (WKNavigation *)failToLoad:(NSURL *)url
{
    WKNavigation *navigation = [[WKNavigation new] autorelease];

    [self setRequestedURL:url];
    [_navigation release];
    _navigation = [navigation retain];
    dispatch_async(dispatch_get_main_queue(), ^{
        if (_navigation != navigation)
            return;
        [_navigation release];
        _navigation = nil;
        if (![_navigationDelegate respondsToSelector:@selector(webView:didFailProvisionalNavigation:withError:)])
            return;
        NSMutableDictionary *info = [NSMutableDictionary dictionaryWithObject:@"Web pages cannot be shown here yet." forKey:NSLocalizedDescriptionKey];
        if (url != nil) {
            [info setObject:url forKey:@"NSErrorFailingURLKey"];
            [info setObject:[url absoluteString] forKey:@"NSErrorFailingURLStringKey"];
        }
        [_navigationDelegate webView:self didFailProvisionalNavigation:navigation
                           withError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorResourceUnavailable userInfo:info]];
    });
    return navigation;
}

- (NSURL *)URL { return _URL; }
- (NSString *)title { return @""; }
- (double)estimatedProgress { return 0; }
- (BOOL)hasOnlySecureContent { return NO; }
- (BOOL)canGoBack { return NO; }
- (BOOL)canGoForward { return NO; }
- (WKNavigation *)goBack { return nil; }
- (WKNavigation *)goForward { return nil; }
- (WKNavigation *)reload { return nil; }
- (WKNavigation *)reloadFromOrigin { return nil; }

- (WKNavigation *)loadHTMLString:(NSString *)string baseURL:(NSURL *)baseURL
{
    return [self failToLoad:baseURL ? baseURL : [NSURL URLWithString:@"about:blank"]];
}

- (WKNavigation *)loadRequest:(NSURLRequest *)request
{
    return [self failToLoad:[request URL]];
}

- (WKNavigation *)loadFileURL:(NSURL *)URL allowingReadAccessToURL:(NSURL *)readAccessURL
{
    return [self failToLoad:URL];
}

- (void)evaluateJavaScript:(NSString *)javaScriptString completionHandler:(void (^)(id, NSError *))completionHandler
{
    if (completionHandler)
        completionHandler(nil, [NSError errorWithDomain:@"WKErrorDomain" code:4 userInfo:nil]);
}

- (void)stopLoading
{
    [_navigation release];
    _navigation = nil;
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
@synthesize identifier = _identifier, standardFontFamily = _standardFontFamily, fixedFontFamily = _fixedFontFamily;
@synthesize serifFontFamily = _serifFontFamily, sansSerifFontFamily = _sansSerifFontFamily, cursiveFontFamily = _cursiveFontFamily;
@synthesize fantasyFontFamily = _fantasyFontFamily, defaultTextEncodingName = _defaultTextEncodingName;
@synthesize userStyleSheetLocation = _userStyleSheetLocation, defaultFontSize = _defaultFontSize;
@synthesize defaultFixedFontSize = _defaultFixedFontSize, minimumFontSize = _minimumFontSize;
@synthesize minimumLogicalFontSize = _minimumLogicalFontSize, cacheModel = _cacheModel, userStyleSheetEnabled = _userStyleSheetEnabled;
@synthesize allowsAnimatedImages = _allowsAnimatedImages, allowsAnimatedImageLooping = _allowsAnimatedImageLooping;
@synthesize loadsImagesAutomatically = _loadsImagesAutomatically, autosaves = _autosaves, shouldPrintBackgrounds = _shouldPrintBackgrounds;
@synthesize privateBrowsingEnabled = _privateBrowsingEnabled, tabsToLinks = _tabsToLinks, usesPageCache = _usesPageCache;
@synthesize suppressesIncrementalRendering = _suppressesIncrementalRendering, javaEnabled = _javaEnabled;
@synthesize allowsAirPlayForMediaPlayback = _allowsAirPlayForMediaPlayback, javaScriptEnabled = _javaScriptEnabled;
@synthesize javaScriptCanOpenWindowsAutomatically = _javaScriptCanOpenWindowsAutomatically, plugInsEnabled = _plugInsEnabled;

+ (WebPreferences *)standardPreferences
{
    static WebPreferences *standard;

    if (!standard)
        standard = [WebPreferences new];
    return standard;
}

- (instancetype)init
{
    return [self initWithIdentifier:nil];
}

- (instancetype)initWithIdentifier:(NSString *)identifier
{
    if ((self = [super init]) != nil) {
        _identifier = [identifier copy];
        _defaultFontSize = 16;
        _defaultFixedFontSize = 13;
        _javaScriptEnabled = _javaScriptCanOpenWindowsAutomatically = _loadsImagesAutomatically = YES;
        _allowsAnimatedImages = _allowsAnimatedImageLooping = _usesPageCache = _allowsAirPlayForMediaPlayback = YES;
    }
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder
{
    return [self initWithIdentifier:[coder decodeObjectForKey:@"Identifier"]];
}

- (void)encodeWithCoder:(NSCoder *)coder
{
    [coder encodeObject:_identifier forKey:@"Identifier"];
}

- (void)dealloc
{
    [_identifier release];
    [_standardFontFamily release];
    [_fixedFontFamily release];
    [_serifFontFamily release];
    [_sansSerifFontFamily release];
    [_cursiveFontFamily release];
    [_fantasyFontFamily release];
    [_defaultTextEncodingName release];
    [_userStyleSheetLocation release];
    [super dealloc];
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

@implementation WKHTTPCookieStore {
    NSMutableArray *_cookies;
    NSHashTable *_observers;
}

- (instancetype)init
{
    if ((self = [super init])) {
        _cookies = [NSMutableArray new];
        _observers = [[NSHashTable weakObjectsHashTable] retain];
    }
    return self;
}

- (void)dealloc
{
    [_cookies release];
    [_observers release];
    [super dealloc];
}

// a cookie is known by name, domain and path. Handlers and observers run on the main queue, after the call
- (void)replace:(NSHTTPCookie *)cookie with:(NSHTTPCookie *)replacement then:(void (^)(void))completionHandler
{
    @synchronized (self) {
        for (NSHTTPCookie *c in [[_cookies copy] autorelease])
            if ([[c name] isEqual:[cookie name]] && [[c domain] isEqual:[cookie domain]] && [[c path] isEqual:[cookie path]])
                [_cookies removeObject:c];
        if (replacement)
            [_cookies addObject:replacement];
    }
    void (^h)(void) = [completionHandler copy];
    dispatch_async(dispatch_get_main_queue(), ^{
        if (h)
            h();
        [h release];
        for (id observer in [_observers allObjects])
            if ([observer respondsToSelector:@selector(cookiesDidChangeInCookieStore:)])
                [observer cookiesDidChangeInCookieStore:self];
    });
}

- (void)getAllCookies:(void (^)(NSArray *))completionHandler
{
    void (^h)(NSArray *) = [completionHandler copy];
    NSArray *all;

    @synchronized (self) {
        all = [_cookies copy];
    }
    dispatch_async(dispatch_get_main_queue(), ^{ h(all); [h release]; [all release]; });
}

- (void)setCookie:(NSHTTPCookie *)cookie completionHandler:(void (^)(void))completionHandler
{
    [self replace:cookie with:cookie then:completionHandler];
}

- (void)deleteCookie:(NSHTTPCookie *)cookie completionHandler:(void (^)(void))completionHandler
{
    [self replace:cookie with:nil then:completionHandler];
}

- (void)addObserver:(id<WKHTTPCookieStoreObserver>)observer { [_observers addObject:observer]; }
- (void)removeObserver:(id<WKHTTPCookieStoreObserver>)observer { [_observers removeObject:observer]; }
@end

@implementation WKWebsiteDataStore {
    BOOL _persistent;
    WKHTTPCookieStore *_httpCookieStore;
}

- (instancetype)init
{
    if ((self = [super init]))
        _httpCookieStore = [WKHTTPCookieStore new];
    return self;
}

- (void)dealloc
{
    [_httpCookieStore release];
    [super dealloc];
}

- (WKHTTPCookieStore *)httpCookieStore { return _httpCookieStore; }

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
@implementation WKPreferences
@synthesize javaScriptEnabled = _javaScriptEnabled, javaScriptCanOpenWindowsAutomatically = _jsWindows,
    minimumFontSize = _minimumFontSize, tabFocusesLinks = _tabFocusesLinks, fraudulentWebsiteWarningEnabled = _fraud,
    javaEnabled = _javaEnabled, plugInsEnabled = _plugInsEnabled;
- (instancetype)init
{
    if ((self = [super init])) {
        _javaScriptEnabled = YES;
        _fraud = YES;
    }
    return self;
}

// keys that have no public setter, developerExtrasEnabled for one, accepted and ignored
- (void)setValue:(id)value forUndefinedKey:(NSString *)key
{
}

- (id)valueForUndefinedKey:(NSString *)key
{
    return nil;
}
@end

@implementation WKWebpagePreferences
@synthesize allowsContentJavaScript = _allowsContentJavaScript, preferredContentMode = _preferredContentMode;
- (instancetype)init
{
    if ((self = [super init]))
        _allowsContentJavaScript = YES;
    return self;
}

- (id)copyWithZone:(NSZone *)zone
{
    WKWebpagePreferences *copy = [[WKWebpagePreferences allocWithZone:zone] init];

    copy->_allowsContentJavaScript = _allowsContentJavaScript;
    copy->_preferredContentMode = _preferredContentMode;
    return copy;
}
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
