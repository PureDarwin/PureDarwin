// url_test.m - relative file URLs, request bodies from streams, NSURLConnection, WebKit's configuration objects and failed loads
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>
#include <arpa/inet.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
#include "common.h"

#define T(cond) CHECK(cond, "%d %s", __LINE__, #cond)

@interface NSHTTPCookie : NSObject
+ (NSHTTPCookie *)cookieWithProperties:(NSDictionary *)properties;
- (NSString *)value;
@end

// WebKit's header brings AppKit in, the test has the few calls it makes and loads the framework itself
@interface WKHTTPCookieStore : NSObject
- (void)getAllCookies:(void (^)(NSArray *))completionHandler;
- (void)setCookie:(NSHTTPCookie *)cookie completionHandler:(void (^)(void))completionHandler;
- (void)deleteCookie:(NSHTTPCookie *)cookie completionHandler:(void (^)(void))completionHandler;
@end
@interface WKWebsiteDataStore : NSObject
+ (WKWebsiteDataStore *)defaultDataStore;
+ (WKWebsiteDataStore *)nonPersistentDataStore;
- (WKHTTPCookieStore *)httpCookieStore;
- (BOOL)isPersistent;
@end
@interface WKWebView : NSObject
@property (nonatomic, assign) id navigationDelegate;
- (instancetype)initWithFrame:(CGRect)frame configuration:(id)configuration;
- (id)loadRequest:(NSURLRequest *)request;
- (void)stopLoading;
- (BOOL)isLoading;
@end
@interface WKWebViewConfiguration : NSObject <NSCopying>
@property (nonatomic, retain) id processPool, preferences;
@property (nonatomic, retain) WKWebsiteDataStore *websiteDataStore;
@end

// a server that sends each request back as the body of its answer, headers and all
static void *serve(void *arg)
{
    int listener = (int)(intptr_t)arg, fd;

    while ((fd = accept(listener, NULL, NULL)) >= 0) {
        char buf[65536], head[128];
        size_t n = 0;
        ssize_t got;
        struct timeval quiet = { 0, 400000 };

        // the whole request is there once nothing has come for a while
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &quiet, sizeof(quiet));
        while (n < sizeof(buf) && (got = read(fd, buf + n, sizeof(buf) - n)) > 0)
            n += got;
        snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", n);
        write(fd, head, strlen(head));
        write(fd, buf, n);
        close(fd);
    }
    return NULL;
}

static NSURL *startServer(void)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t len = sizeof(a);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    pthread_t t;

    bind(s, (struct sockaddr *)&a, sizeof(a));
    listen(s, 8);
    getsockname(s, (struct sockaddr *)&a, &len);
    pthread_create(&t, NULL, serve, (void *)(intptr_t)s);
    return [NSURL URLWithString:[NSString stringWithFormat:@"http://127.0.0.1:%d/echo", ntohs(a.sin_port)]];
}

@interface Loader : NSObject {
@public
    NSMutableData *data;
    NSInteger status;
    BOOL finished, failed, cancelInResponse, wrongThread;
}
@end

@implementation Loader
- (void)connection:(NSURLConnection *)connection didReceiveResponse:(NSURLResponse *)response
{
    status = [(NSHTTPURLResponse *)response statusCode];
    data = [[NSMutableData alloc] init];
    wrongThread = ![NSThread isMainThread];
    if (cancelInResponse)
        [connection cancel];
}
- (void)connection:(NSURLConnection *)connection didReceiveData:(NSData *)more { [data appendData:more]; }
- (void)connectionDidFinishLoading:(NSURLConnection *)connection { finished = YES; }
- (void)connection:(NSURLConnection *)connection didFailWithError:(NSError *)error { failed = YES; }
@end

static void spin(BOOL (^until)(void))
{
    for (int i = 0; i < 100 && !until(); i++)
        [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
}

static NSString *text(NSData *d) { return [[[NSString alloc] initWithData:d encoding:NSISOLatin1StringEncoding] autorelease]; }

static void relativeURLs(void)
{
    NSURL *base = [NSURL fileURLWithPath:@"/usr/lib/" isDirectory:YES], *u;

    u = [NSURL fileURLWithPath:@"dyld" relativeToURL:base];
    T([[u path] isEqual:@"/usr/lib/dyld"]);
    T([[u relativePath] isEqual:@"dyld"]);
    T([[[u baseURL] path] isEqual:@"/usr/lib"]);
    // a directory on disk gets its slash, a name that is not there does not
    T([[[NSURL fileURLWithPath:@"system" relativeToURL:base] absoluteString] hasSuffix:@"/usr/lib/system/"]);
    T([[[NSURL fileURLWithPath:@"nothing-here" relativeToURL:base] absoluteString] hasSuffix:@"/usr/lib/nothing-here"]);
    T([[[NSURL fileURLWithPath:@"/etc/hosts" relativeToURL:base] path] isEqual:@"/etc/hosts"]);
    T([[[NSURL fileURLWithPath:@"/etc/hosts" relativeToURL:nil] path] isEqual:@"/etc/hosts"]);
    u = [[[NSURL alloc] initFileURLWithPath:@"a b" isDirectory:YES relativeToURL:base] autorelease];
    T([[u absoluteString] hasSuffix:@"/usr/lib/a%20b/"]);
}

static void connections(NSURL *server)
{
    NSMutableURLRequest *r = [NSMutableURLRequest requestWithURL:server];
    NSURLResponse *response = nil;
    NSError *error = nil;
    NSString *body;
    __block int answered = 0;

    [r setHTTPMethod:@"POST"];
    [r setHTTPBody:[@"plain" dataUsingEncoding:NSUTF8StringEncoding]];
    [r setHTTPBodyStream:[NSInputStream inputStreamWithData:[@"from a stream" dataUsingEncoding:NSUTF8StringEncoding]]];
    T([r HTTPBody] == nil && [r HTTPBodyStream] != nil);
    T([[[r copy] autorelease] HTTPBodyStream] == [r HTTPBodyStream]);
    // no length: chunks
    body = text([NSURLConnection sendSynchronousRequest:r returningResponse:&response error:&error]);
    T(error == nil && [(NSHTTPURLResponse *)response statusCode] == 200);
    T([body hasPrefix:@"POST /echo HTTP/1.1"]);
    T([[body lowercaseString] rangeOfString:@"transfer-encoding: chunked"].location != NSNotFound);
    T([[body lowercaseString] rangeOfString:@"expect:"].location == NSNotFound);
    T([body hasSuffix:@"\r\nd\r\nfrom a stream\r\n0\r\n\r\n"]);
    // the request's own length: as it is
    [r setHTTPBodyStream:[NSInputStream inputStreamWithData:[@"from a stream" dataUsingEncoding:NSUTF8StringEncoding]]];
    [r setValue:@"13" forHTTPHeaderField:@"Content-Length"];
    body = text([NSURLConnection sendSynchronousRequest:r returningResponse:&response error:&error]);
    T([body hasSuffix:@"\r\n\r\nfrom a stream"] && [body rangeOfString:@"hunked"].location == NSNotFound);
    [r setHTTPBody:[@"plain" dataUsingEncoding:NSUTF8StringEncoding]];
    T([r HTTPBodyStream] == nil);

    r = [NSMutableURLRequest requestWithURL:server];
    T([NSURLConnection canHandleRequest:r]);
    T(![NSURLConnection canHandleRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"nothing:here"]]]);
    [NSURLConnection sendAsynchronousRequest:r queue:[NSOperationQueue mainQueue]
                           completionHandler:^(NSURLResponse *resp, NSData *data, NSError *e) {
                               answered = [text(data) hasPrefix:@"GET /echo"] && e == nil && [NSThread isMainThread] ? 1 : 2;
                           }];
    spin(^{ return (BOOL)(answered != 0); });
    T(answered == 1);

    Loader *l = [[Loader alloc] init];
    NSURLConnection *c = [NSURLConnection connectionWithRequest:r delegate:l];
    spin(^{ return (BOOL)(l->finished || l->failed); });
    T(c != nil && l->finished && !l->failed && l->status == 200 && !l->wrongThread && [text(l->data) hasPrefix:@"GET /echo"]);

    // cancelled from inside a message, nothing comes after it
    l = [[Loader alloc] init];
    l->cancelInResponse = YES;
    c = [NSURLConnection connectionWithRequest:r delegate:l];
    spin(^{ return (BOOL)(l->status != 0); });
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];
    T(l->status == 200 && [l->data length] == 0 && !l->finished && !l->failed);

    l = [[Loader alloc] init];
    c = [NSURLConnection connectionWithRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"http://127.0.0.1:1/"]] delegate:l];
    spin(^{ return (BOOL)(l->finished || l->failed); });
    T(l->failed && !l->finished);
    error = nil;
    T([NSURLConnection sendSynchronousRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"http://127.0.0.1:1/"]]
                                returningResponse:NULL error:&error] == nil);
    T([error code] == NSURLErrorCannotConnectToHost);
}

static void webConfiguration(void)
{
    dlopen("/System/Library/Frameworks/WebKit.framework/WebKit", RTLD_NOW);
    Class Store = NSClassFromString(@"WKWebsiteDataStore");
    WKWebViewConfiguration *c = [[NSClassFromString(@"WKWebViewConfiguration") new] autorelease], *copy;
    id pool = [[NSClassFromString(@"WKProcessPool") new] autorelease];
    NSHTTPCookie *cookie = [NSHTTPCookie cookieWithProperties:@{ @"Name": @"k", @"Value": @"1", @"Domain": @"example.com", @"Path": @"/" }];
    NSHTTPCookie *newer = [NSHTTPCookie cookieWithProperties:@{ @"Name": @"k", @"Value": @"2", @"Domain": @"example.com", @"Path": @"/" }];
    __block int step = 0;
    __block NSArray *all = nil;

    T([c processPool] != nil && [c preferences] != nil && [c websiteDataStore] == [Store defaultDataStore]);
    [c setProcessPool:pool];
    [c setWebsiteDataStore:[Store nonPersistentDataStore]];
    [[c preferences] setValue:@YES forKey:@"developerExtrasEnabled"];
    copy = [[c copy] autorelease];
    T([copy processPool] == pool && [copy websiteDataStore] == [c websiteDataStore] && ![[copy websiteDataStore] isPersistent]);

    WKHTTPCookieStore *store = [[c websiteDataStore] httpCookieStore];
    [store setCookie:cookie completionHandler:nil];
    [store setCookie:newer completionHandler:^{
        [store getAllCookies:^(NSArray *cookies) { all = [cookies retain]; step = 1; }];
    }];
    spin(^{ return (BOOL)(step == 1); });
    T([all count] == 1 && [[[all objectAtIndex:0] value] isEqual:@"2"]);
    [store deleteCookie:cookie completionHandler:^{
        [store getAllCookies:^(NSArray *cookies) { all = [cookies retain]; step = 2; }];
    }];
    spin(^{ return (BOOL)(step == 2); });
    T([all count] == 0);
}

@interface PageDelegate : NSObject {
@public
    int failures;
    id navigation;
    NSError *error;
}
@end

@implementation PageDelegate
- (void)webView:(WKWebView *)view didFailProvisionalNavigation:(id)nav withError:(NSError *)e
{
    failures++;
    navigation = [nav retain];
    error = [e retain];
}
@end

// a page can not be shown, the delegate hears so once and later, not from inside the call, and not after a stop
static void failedLoad(void)
{
    WKWebView *view = [[NSClassFromString(@"WKWebView") alloc] initWithFrame:CGRectMake(0, 0, 10, 10) configuration:nil];
    PageDelegate *d = [PageDelegate new];
    NSURLRequest *page = [NSURLRequest requestWithURL:[NSURL URLWithString:@"https://example.com/"]];
    id navigation;

    [view setNavigationDelegate:d];
    navigation = [view loadRequest:page];
    T(navigation != nil && d->failures == 0 && [view isLoading]);
    spin(^{ return (BOOL)(d->failures != 0); });
    T(d->failures == 1 && d->navigation == navigation && ![view isLoading]);
    T([[d->error domain] isEqual:NSURLErrorDomain] && [d->error code] == NSURLErrorResourceUnavailable);
    T([[[d->error userInfo] objectForKey:@"NSErrorFailingURLKey"] isEqual:[page URL]]);
    [view loadRequest:page];
    [view stopLoading];
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
    T(d->failures == 1);
}

// what programs bind through IOKit and libresolv
static void networkFacts(void)
{
    void *iokit = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW);
    void *resolv = dlopen("/usr/lib/libresolv.9.dylib", RTLD_NOW);
    CFTypeRef (*create)(CFAllocatorRef, CFStringRef, CFStringRef) = dlsym(iokit, "SCPreferencesCreate");
    CFPropertyListRef (*get)(CFTypeRef, CFStringRef) = dlsym(iokit, "SCPreferencesGetValue");
    int (*init)(void) = dlsym(resolv, "res_9_init");
    void (*done)(void) = dlsym(resolv, "res_9_close");

    T(create != NULL && get != NULL && init != NULL && done != NULL);
    if (create != NULL && get != NULL) {
        CFTypeRef prefs = create(NULL, CFSTR("url_test"), NULL);

        T(prefs != NULL);
        T(prefs == NULL || get(prefs, CFSTR("no such key")) == NULL);
    }
    if (init != NULL && done != NULL) {
        T(init() == 0);
        done();
    }
}

int main(void)
{
    @autoreleasepool {
        relativeURLs();
        connections(startServer());
        webConfiguration();
        failedLoad();
        networkFacts();
    }
    DONE("url");
}
