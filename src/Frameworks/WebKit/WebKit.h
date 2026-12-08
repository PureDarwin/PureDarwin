// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PureDarwin WebKit: the classes apps link, views that load nothing yet
#import <AppKit/AppKit.h>

NS_ASSUME_NONNULL_BEGIN

@class WKUserContentController;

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

@interface WKWebViewConfiguration : NSObject <NSCopying>
@property (nonatomic, retain) WKUserContentController *userContentController;
@end

@interface WKNavigation : NSObject
@end

@protocol WKNavigationDelegate <NSObject>
@end

@protocol WKUIDelegate <NSObject>
@end

@interface WKWebView : NSView
- (instancetype)initWithFrame:(NSRect)frame configuration:(WKWebViewConfiguration *)configuration;
@property (nonatomic, readonly, copy) WKWebViewConfiguration *configuration;
@property (nonatomic, assign, nullable) id<WKNavigationDelegate> navigationDelegate;
@property (nonatomic, assign, nullable) id<WKUIDelegate> UIDelegate;
@property (nonatomic, readonly, getter=isLoading) BOOL loading;
- (nullable WKNavigation *)loadHTMLString:(NSString *)string baseURL:(nullable NSURL *)baseURL NS_SWIFT_NAME(loadHTMLString(_:baseURL:));
- (nullable WKNavigation *)loadRequest:(NSURLRequest *)request NS_SWIFT_NAME(load(_:));
- (nullable WKNavigation *)loadFileURL:(NSURL *)URL allowingReadAccessToURL:(NSURL *)readAccessURL NS_SWIFT_NAME(loadFileURL(_:allowingReadAccessTo:));
- (void)evaluateJavaScript:(NSString *)javaScriptString completionHandler:(nullable void (^)(id _Nullable, NSError * _Nullable))completionHandler;
- (void)stopLoading;
@end

@interface WebPreferences : NSObject
+ (WebPreferences *)standardPreferences;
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
+ (NSSet *)allWebsiteDataTypes;
- (void)fetchDataRecordsOfTypes:(NSSet *)types completionHandler:(void (^)(NSArray *))completionHandler;
- (void)removeDataOfTypes:(NSSet *)types modifiedSince:(NSDate *)date completionHandler:(void (^)(void))completionHandler;
- (void)removeDataOfTypes:(NSSet *)types forDataRecords:(NSArray *)records completionHandler:(void (^)(void))completionHandler;
@end

NS_ASSUME_NONNULL_END
