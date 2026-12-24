// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PureDarwin WebKit: the classes apps link, views that load nothing yet
#import <AppKit/AppKit.h>

NS_ASSUME_NONNULL_BEGIN

@class WKUserContentController, WKWebsiteDataStore, WKHTTPCookieStore, NSHTTPCookie;

@interface WKUserScript : NSObject <NSCopying>
- (instancetype)initWithSource:(NSString *)source injectionTime:(NSInteger)injectionTime forMainFrameOnly:(BOOL)forMainFrameOnly;
@property (nonatomic, readonly, copy) NSString *source;
@property (nonatomic, readonly) NSInteger injectionTime;
@property (nonatomic, readonly, getter=isForMainFrameOnly) BOOL forMainFrameOnly;
@end

@interface WKUserContentController : NSObject
@property (nonatomic, readonly, copy) NSArray *userScripts;
- (void)addUserScript:(WKUserScript *)userScript;
- (void)removeAllUserScripts;
- (void)addScriptMessageHandler:(id)handler name:(NSString *)name;
- (void)removeScriptMessageHandlerForName:(NSString *)name;
@end

@interface WKPreferences : NSObject
@property (nonatomic) BOOL javaScriptEnabled;
@property (nonatomic) BOOL javaScriptCanOpenWindowsAutomatically;
@property (nonatomic) CGFloat minimumFontSize;
@property (nonatomic) BOOL tabFocusesLinks;
@property (nonatomic, getter=isFraudulentWebsiteWarningEnabled) BOOL fraudulentWebsiteWarningEnabled;
@property (nonatomic) BOOL javaEnabled;
@property (nonatomic) BOOL plugInsEnabled;
@end

@interface WKWebpagePreferences : NSObject
@property (nonatomic) BOOL allowsContentJavaScript;
@property (nonatomic) NSInteger preferredContentMode;
@end

@interface WKProcessPool : NSObject
@end

@interface WKWebViewConfiguration : NSObject <NSCopying>
@property (nonatomic, retain) WKUserContentController *userContentController;
@property (nonatomic, retain) WKProcessPool *processPool;
@property (nonatomic, retain) WKPreferences *preferences;
@property (nonatomic, retain) WKWebsiteDataStore *websiteDataStore;
@property (nonatomic, copy) WKWebpagePreferences *defaultWebpagePreferences;
@property (nonatomic, copy, nullable) NSString *applicationNameForUserAgent;
@property (nonatomic) BOOL suppressesIncrementalRendering;
@property (nonatomic) BOOL allowsAirPlayForMediaPlayback;
@property (nonatomic) BOOL upgradeKnownHostsToHTTPS;
@property (nonatomic) BOOL limitsNavigationsToAppBoundDomains;
@property (nonatomic) NSUInteger mediaTypesRequiringUserActionForPlayback;
@property (nonatomic) NSInteger userInterfaceDirectionPolicy;
- (void)setURLSchemeHandler:(nullable id)handler forURLScheme:(NSString *)scheme;
- (nullable id)urlSchemeHandlerForURLScheme:(NSString *)scheme;
@end

@interface WKNavigation : NSObject
@end

@class WKWebView;

@protocol WKNavigationDelegate <NSObject>
@optional
- (void)webView:(WKWebView *)webView didFailProvisionalNavigation:(null_unspecified WKNavigation *)navigation withError:(NSError *)error;
@end

@protocol WKUIDelegate <NSObject>
@end

@interface WKWebView : NSView
- (instancetype)initWithFrame:(NSRect)frame configuration:(WKWebViewConfiguration *)configuration;
@property (nonatomic, readonly, copy) WKWebViewConfiguration *configuration;
@property (nonatomic, assign, nullable) id<WKNavigationDelegate> navigationDelegate;
@property (nonatomic, assign, nullable) id<WKUIDelegate> UIDelegate;
@property (nonatomic, readonly, getter=isLoading) BOOL loading;
@property (nonatomic, readonly, copy, nullable) NSString *title;
@property (nonatomic, readonly, copy, nullable) NSURL *URL;
@property (nonatomic, readonly) double estimatedProgress;
@property (nonatomic, readonly) BOOL hasOnlySecureContent;
@property (nonatomic, readonly) BOOL canGoBack;
@property (nonatomic, readonly) BOOL canGoForward;
@property (nonatomic, copy, nullable) NSString *customUserAgent;
@property (nonatomic) BOOL allowsBackForwardNavigationGestures;
@property (nonatomic) BOOL allowsLinkPreview;
@property (nonatomic) BOOL allowsMagnification;
@property (nonatomic) CGFloat magnification;
@property (nonatomic) CGFloat pageZoom;
@property (nonatomic, getter=isInspectable) BOOL inspectable;
- (nullable WKNavigation *)goBack;
- (nullable WKNavigation *)goForward;
- (nullable WKNavigation *)reload;
- (nullable WKNavigation *)reloadFromOrigin;
- (nullable WKNavigation *)loadHTMLString:(NSString *)string baseURL:(nullable NSURL *)baseURL NS_SWIFT_NAME(loadHTMLString(_:baseURL:));
- (nullable WKNavigation *)loadRequest:(NSURLRequest *)request NS_SWIFT_NAME(load(_:));
- (nullable WKNavigation *)loadFileURL:(NSURL *)URL allowingReadAccessToURL:(NSURL *)readAccessURL NS_SWIFT_NAME(loadFileURL(_:allowingReadAccessTo:));
- (void)evaluateJavaScript:(NSString *)javaScriptString completionHandler:(nullable void (^)(id _Nullable, NSError * _Nullable))completionHandler;
- (void)stopLoading;
@end

typedef NS_ENUM(NSUInteger, WebCacheModel) {
    WebCacheModelDocumentViewer = 0,
    WebCacheModelDocumentBrowser = 1,
    WebCacheModelPrimaryWebBrowser = 2,
};

// kept for the program that set them, nothing is loaded that they could change
@interface WebPreferences : NSObject <NSCoding> {
    NSString *_identifier, *_standardFontFamily, *_fixedFontFamily, *_serifFontFamily, *_sansSerifFontFamily, *_cursiveFontFamily;
    NSString *_fantasyFontFamily, *_defaultTextEncodingName;
    NSURL *_userStyleSheetLocation;
    int _defaultFontSize, _defaultFixedFontSize, _minimumFontSize, _minimumLogicalFontSize;
    WebCacheModel _cacheModel;
    BOOL _userStyleSheetEnabled, _javaEnabled, _javaScriptEnabled, _javaScriptCanOpenWindowsAutomatically, _plugInsEnabled;
    BOOL _allowsAnimatedImages, _allowsAnimatedImageLooping, _loadsImagesAutomatically, _autosaves, _shouldPrintBackgrounds;
    BOOL _privateBrowsingEnabled, _tabsToLinks, _usesPageCache, _suppressesIncrementalRendering, _allowsAirPlayForMediaPlayback;
}
+ (WebPreferences *)standardPreferences;
- (instancetype)initWithIdentifier:(NSString *)identifier;
@property (nonatomic, readonly, copy) NSString *identifier;
@property (nonatomic, copy) NSString *standardFontFamily, *fixedFontFamily, *serifFontFamily, *sansSerifFontFamily, *cursiveFontFamily;
@property (nonatomic, copy) NSString *fantasyFontFamily, *defaultTextEncodingName;
@property (nonatomic, retain) NSURL *userStyleSheetLocation;
@property (nonatomic) int defaultFontSize, defaultFixedFontSize, minimumFontSize, minimumLogicalFontSize;
@property (nonatomic) WebCacheModel cacheModel;
@property (nonatomic) BOOL userStyleSheetEnabled, allowsAnimatedImages, allowsAnimatedImageLooping, loadsImagesAutomatically, autosaves;
@property (nonatomic) BOOL shouldPrintBackgrounds, privateBrowsingEnabled, tabsToLinks, usesPageCache, suppressesIncrementalRendering;
@property (nonatomic) BOOL allowsAirPlayForMediaPlayback, javaScriptCanOpenWindowsAutomatically;
@property (nonatomic, getter=isJavaEnabled) BOOL javaEnabled;
@property (nonatomic, getter=isJavaScriptEnabled) BOOL javaScriptEnabled;
@property (nonatomic, getter=arePlugInsEnabled) BOOL plugInsEnabled;
@end

@class WebFrame, WebView;

// the older WebView: it loads nothing, so a frame keeps what it was asked to load, never reports progress and
// answers script with an empty string. Delegates are stored and never called
@interface WebFrame : NSObject {
    WebView *_webView;
    NSString *_html;
    NSURL *_baseURL;
}
- (WebView *)webView;
- (void)loadHTMLString:(NSString *)string baseURL:(NSURL *)baseURL;
- (void)loadRequest:(NSURLRequest *)request;
- (void)stopLoading;
- (void)reload;
- (NSString *)name;
- (WebFrame *)parentFrame;
@end

@interface WebView : NSView {
    WebFrame *_mainFrame;
    id _frameLoadDelegate, _policyDelegate, _UIDelegate, _resourceLoadDelegate, _downloadDelegate;
    WebPreferences *_preferences;
    NSString *_groupName, *_applicationName, *_customUserAgent;
    BOOL _drawsBackground;
}
+ (void)registerURLSchemeAsLocal:(NSString *)scheme;
+ (BOOL)canShowMIMEType:(NSString *)MIMEType;
+ (NSArray *)MIMETypesShownAsHTML;
- (WebFrame *)mainFrame;
- (void)setFrameLoadDelegate:(id)delegate;
- (id)frameLoadDelegate;
- (void)setPolicyDelegate:(id)delegate;
- (id)policyDelegate;
- (void)setUIDelegate:(id)delegate;
- (id)UIDelegate;
- (void)setResourceLoadDelegate:(id)delegate;
- (id)resourceLoadDelegate;
- (void)setDownloadDelegate:(id)delegate;
- (id)downloadDelegate;
- (void)setPreferences:(WebPreferences *)preferences;
- (WebPreferences *)preferences;
- (void)setGroupName:(NSString *)name;
- (NSString *)groupName;
- (void)setApplicationNameForUserAgent:(NSString *)name;
- (NSString *)applicationNameForUserAgent;
- (void)setCustomUserAgent:(NSString *)userAgent;
- (NSString *)customUserAgent;
- (void)setDrawsBackground:(BOOL)flag;
- (BOOL)drawsBackground;
- (NSString *)mainFrameURL;
- (BOOL)isLoading;
- (double)estimatedProgress;
- (BOOL)canGoBack;
- (BOOL)canGoForward;
- (BOOL)goBack;
- (BOOL)goForward;
- (void)stopLoading:(id)sender;
- (void)reload:(id)sender;
- (NSString *)stringByEvaluatingJavaScriptFromString:(NSString *)script;
- (id)windowScriptObject;
- (void)setMaintainsBackForwardList:(BOOL)flag;
- (void)setTextSizeMultiplier:(float)multiplier;
@end

// website data: nothing is ever stored, so fetches find no records and removals complete at once
extern NSString *const WKWebsiteDataTypeCookies;
extern NSString *const WKWebsiteDataTypeLocalStorage;
extern NSString *const WKWebsiteDataTypeDiskCache;
extern NSString *const WKWebsiteDataTypeMemoryCache;

@interface WKWebsiteDataStore : NSObject
+ (WKWebsiteDataStore *)defaultDataStore;
+ (WKWebsiteDataStore *)nonPersistentDataStore;
@property (nonatomic, readonly, getter=isPersistent) BOOL persistent;
@property (nonatomic, readonly) WKHTTPCookieStore *httpCookieStore;
+ (NSSet *)allWebsiteDataTypes;
- (void)fetchDataRecordsOfTypes:(NSSet *)types completionHandler:(void (^)(NSArray *))completionHandler;
- (void)removeDataOfTypes:(NSSet *)types modifiedSince:(NSDate *)date completionHandler:(void (^)(void))completionHandler;
- (void)removeDataOfTypes:(NSSet *)types forDataRecords:(NSArray *)records completionHandler:(void (^)(void))completionHandler;
@end

@protocol WKHTTPCookieStoreObserver <NSObject>
@optional
- (void)cookiesDidChangeInCookieStore:(WKHTTPCookieStore *)cookieStore;
@end

// the cookies an app hands a data store, kept in memory. No page is loaded, so nothing else adds to them
@interface WKHTTPCookieStore : NSObject
- (void)getAllCookies:(void (^)(NSArray<NSHTTPCookie *> *))completionHandler;
- (void)setCookie:(NSHTTPCookie *)cookie completionHandler:(nullable void (^)(void))completionHandler;
- (void)deleteCookie:(NSHTTPCookie *)cookie completionHandler:(nullable void (^)(void))completionHandler;
- (void)addObserver:(id<WKHTTPCookieStoreObserver>)observer;
- (void)removeObserver:(id<WKHTTPCookieStoreObserver>)observer;
@end

NS_ASSUME_NONNULL_END
