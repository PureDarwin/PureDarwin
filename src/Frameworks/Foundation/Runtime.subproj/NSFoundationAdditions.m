// NSFoundationAdditions.m - Foundation names Chromium links that the rest of this Foundation lacks: the empty dictionary
// literal, file coordination, the scripting classes, resource keys and constants. CoreFoundation.framework re-exports
// this library, so the NSURL keys and CFFileSecurity calls apps bind to CoreFoundation resolve here
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSString.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSEnumerator.h>
#import <Foundation/NSError.h>
#import <Foundation/NSURL.h>
#import <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>

NSString *const NSDebugDescriptionErrorKey = @"NSDebugDescription";
NSString *const NSFileHandleNotificationDataItem = @"NSFileHandleNotificationDataItem";
NSString *const NSFileHandleReadCompletionNotification = @"NSFileHandleReadCompletionNotification";
NSString *const NSKeyedArchiveRootObjectKey = @"root";

// the same strings CFURL's keys carry
NSString *const NSURLContentTypeKey = @"NSURLContentTypeKey";
NSString *const NSURLEffectiveIconKey = @"NSURLEffectiveIconKey";
NSString *const NSURLFileSecurityKey = @"NSURLFileSecurityKey";
NSString *const NSURLFileSizeKey = @"NSURLFileSizeKey";
#ifndef __EMSCRIPTEN__
NSString *const NSURLHasHiddenExtensionKey = @"NSURLHasHiddenExtensionKey";
#endif
NSString *const NSURLIsExcludedFromBackupKey = @"NSURLIsExcludedFromBackupKey";
// the browser links CoreFoundation statically, and its CFURL.c already defines this one
#ifndef __EMSCRIPTEN__
NSString *const NSURLIsWritableKey = @"NSURLIsWritableKey";
#endif
NSString *const NSURLLocalizedNameKey = @"NSURLLocalizedNameKey";
// CoreFoundation defines this too, and the WebAssembly build links both into one program
#ifndef __EMSCRIPTEN__
NSString *const NSURLQuarantinePropertiesKey = @"NSURLQuarantinePropertiesKey";
#endif
NSString *const NSURLTypeIdentifierKey = @"NSURLTypeIdentifierKey";

// file security objects are never produced here, so there is nothing to read or change
Boolean CFFileSecurityGetMode(CFTypeRef security, mode_t *mode)
{
    return false;
}

Boolean CFFileSecuritySetMode(CFTypeRef security, mode_t mode)
{
    return false;
}

Boolean CFFileSecuritySetOwner(CFTypeRef security, uid_t owner)
{
    return false;
}

Boolean CFFileSecuritySetGroup(CFTypeRef security, gid_t group)
{
    return false;
}

// no hyphenation dictionaries
CFIndex CFStringGetHyphenationLocationBeforeIndex(CFStringRef string, CFIndex location, CFRange limitRange, CFOptionFlags options,
                                                  CFLocaleRef locale, UTF32Char *character)
{
    return kCFNotFound;
}

Boolean CFStringIsHyphenationAvailableForLocale(CFLocaleRef locale)
{
    return false;
}

// the object the compiler emits for @{}: a static instance of an empty dictionary class that is never freed
@interface __NSDictionary0 : NSDictionary
@end

@implementation __NSDictionary0
- (NSUInteger)count { return 0; }
- (id)objectForKey:(id)key { return nil; }
- (NSEnumerator *)keyEnumerator { return [[NSArray array] objectEnumerator]; }
- (id)retain { return self; }
- (oneway void)release { }
- (id)autorelease { return self; }
- (NSUInteger)retainCount { return NSUIntegerMax; }
- (void)dealloc { }
- (id)copyWithZone:(NSZone *)zone { return self; }
@end

extern char OBJC_CLASS_$___NSDictionary0 __asm__("_OBJC_CLASS_$___NSDictionary0");
struct { void *isa; } __NSDictionary0__struct = { &OBJC_CLASS_$___NSDictionary0 };

// file coordination with no other presenters to coordinate with: accessors run at once
@interface NSFileCoordinator : NSObject
@end

@implementation NSFileCoordinator
+ (void)addFilePresenter:(id)presenter { }
+ (void)removeFilePresenter:(id)presenter { }
+ (NSArray *)filePresenters { return [NSArray array]; }
- (instancetype)initWithFilePresenter:(id)presenter { return [self init]; }
- (void)coordinateReadingItemAtURL:(NSURL *)url options:(NSUInteger)options error:(NSError **)error
                        byAccessor:(void (^)(NSURL *))reader
{
    reader(url);
}
- (void)coordinateWritingItemAtURL:(NSURL *)url options:(NSUInteger)options error:(NSError **)error
                        byAccessor:(void (^)(NSURL *))writer
{
    writer(url);
}
- (void)coordinateReadingItemAtURL:(NSURL *)readURL options:(NSUInteger)readOptions writingItemAtURL:(NSURL *)writeURL
                           options:(NSUInteger)writeOptions error:(NSError **)error
                        byAccessor:(void (^)(NSURL *, NSURL *))accessor
{
    accessor(readURL, writeURL);
}
- (void)itemAtURL:(NSURL *)oldURL didMoveToURL:(NSURL *)newURL { }
- (void)cancel { }
@end

// AppleScript support: no scripting dictionary is loaded, so no class has a description and commands do nothing
@interface NSScriptClassDescription : NSObject
@end

@implementation NSScriptClassDescription
+ (instancetype)classDescriptionForClass:(Class)aClass { return nil; }
@end

@interface NSScriptCommand : NSObject
@end

@implementation NSScriptCommand
+ (instancetype)currentCommand { return nil; }
- (id)performDefaultImplementation { return nil; }
- (id)executeCommand { return nil; }
- (NSDictionary *)evaluatedArguments { return nil; }
- (id)directParameter { return nil; }
- (void)setScriptErrorNumber:(NSInteger)number { }
- (void)setScriptErrorString:(NSString *)string { }
@end

@interface NSScriptObjectSpecifier : NSObject
@end

@implementation NSScriptObjectSpecifier
@end

@interface NSUniqueIDSpecifier : NSScriptObjectSpecifier
@end

@implementation NSUniqueIDSpecifier
- (instancetype)initWithContainerClassDescription:(id)description containerSpecifier:(id)container key:(NSString *)key
                                         uniqueID:(id)uniqueID
{
    return [self init];
}
@end

// the connection API before URL sessions: no loads are made through it, every request fails at once
@interface NSURLConnection : NSObject {
    id _delegate;
}
@end

@implementation NSURLConnection
+ (BOOL)canHandleRequest:(id)request { return NO; }
+ (NSData *)sendSynchronousRequest:(id)request returningResponse:(id *)response error:(NSError **)error
{
    if (response)
        *response = nil;
    if (error)
        *error = [NSError errorWithDomain:@"NSURLErrorDomain" code:-1001 userInfo:nil];
    return nil;
}
+ (instancetype)connectionWithRequest:(id)request delegate:(id)delegate
{
    return [[[self alloc] initWithRequest:request delegate:delegate startImmediately:YES] autorelease];
}
- (instancetype)initWithRequest:(id)request delegate:(id)delegate { return [self initWithRequest:request delegate:delegate startImmediately:YES]; }
- (instancetype)initWithRequest:(id)request delegate:(id)delegate startImmediately:(BOOL)start
{
    if ((self = [super init])) {
        _delegate = [delegate retain];
        if (start)
            [self start];
    }
    return self;
}
- (void)dealloc { [_delegate release]; [super dealloc]; }
- (void)start
{
    [self retain];
    dispatch_async(dispatch_get_main_queue(), ^{
        if ([_delegate respondsToSelector:@selector(connection:didFailWithError:)])
            [_delegate performSelector:@selector(connection:didFailWithError:) withObject:self
                            withObject:[NSError errorWithDomain:@"NSURLErrorDomain" code:-1001 userInfo:nil]];
        [self release];
    });
}
- (void)cancel { }
- (void)scheduleInRunLoop:(id)runLoop forMode:(NSString *)mode { }
- (void)setDelegateQueue:(id)queue { }
@end

// cookie properties, port and stream names and keys that only name things
NSString *const NSHTTPCookieDiscard = @"Discard";
NSString *const NSHTTPCookieMaximumAge = @"Max-Age";
NSString *const NSHTTPCookieSecure = @"Secure";
NSString *const NSInvalidReceivePortException = @"NSInvalidReceivePortException";
NSString *const NSInvalidSendPortException = @"NSInvalidSendPortException";
NSString *const NSPortReceiveException = @"NSPortReceiveException";
NSString *const NSPortSendException = @"NSPortSendException";
NSString *const NSPortTimeoutException = @"NSPortTimeoutException";
NSString *const NSStreamNetworkServiceType = @"kCFStreamNetworkServiceType";
NSString *const NSStreamNetworkServiceTypeBackground = @"kCFStreamNetworkServiceTypeBackground";
NSString *const NSStreamNetworkServiceTypeCallSignaling = @"kCFStreamNetworkServiceTypeCallSignaling";
NSString *const NSStreamNetworkServiceTypeVideo = @"kCFStreamNetworkServiceTypeVideo";
NSString *const NSStreamNetworkServiceTypeVoIP = @"kCFStreamNetworkServiceTypeVoIP";
NSString *const NSStreamNetworkServiceTypeVoice = @"kCFStreamNetworkServiceTypeVoice";
NSString *const NSStringEncodingDetectionSuggestedEncodingsKey = @"NSStringEncodingDetectionSuggestedEncodingsKey";
NSString *const NSThreadWillExitNotification = @"NSThreadWillExitNotification";
NSString *const NSURLErrorFailingURLPeerTrustErrorKey = @"NSURLErrorFailingURLPeerTrustErrorKey";
NSString *const NSURLFileScheme = @"file";
NSString *const NSInlinePresentationIntentAttributeName = @"NSInlinePresentationIntent";
NSString *const NSPresentationIntentAttributeName = @"NSPresentationIntent";

typedef struct { double top, left, bottom, right; } PDEdgeInsets;
const PDEdgeInsets NSEdgeInsetsZero = { 0, 0, 0, 0 };

BOOL NSEdgeInsetsEqual(PDEdgeInsets a, PDEdgeInsets b)
{
    return a.top == b.top && a.left == b.left && a.bottom == b.bottom && a.right == b.right;
}

@class NSURLRequest;
@interface NSURLDownload : NSObject {
    NSURLRequest *_request;
    id _delegate;
    BOOL _deletesFileUponFailure;
}
- (instancetype)initWithRequest:(NSURLRequest *)request delegate:(id)delegate;
- (void)cancel;
- (void)setDestination:(NSString *)path allowOverwrite:(BOOL)allowOverwrite;
- (NSURLRequest *)request;
- (NSData *)resumeData;
- (BOOL)deletesFileUponFailure;
- (void)setDeletesFileUponFailure:(BOOL)deletesFileUponFailure;
@end

@implementation NSURLDownload
- (instancetype)initWithRequest:(NSURLRequest *)request delegate:(id)delegate {
    if ((self = [super init])) {
        _request = [request retain];
        _delegate = delegate;
    }
    return self;
}
- (void)dealloc {
    [_request release];
    [super dealloc];
}
- (void)cancel {}
- (void)setDestination:(NSString *)path allowOverwrite:(BOOL)allowOverwrite {
    (void)path; (void)allowOverwrite;
}
- (NSURLRequest *)request { return _request; }
- (NSData *)resumeData { return nil; }
- (BOOL)deletesFileUponFailure { return _deletesFileUponFailure; }
- (void)setDeletesFileUponFailure:(BOOL)v { _deletesFileUponFailure = v; }
@end
