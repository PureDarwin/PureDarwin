/*
 * Publishes a Bonjour service, finds it again, resolves and monitors it, and
 * checks that every answer comes in on the main thread.
 */
#import <Foundation/Foundation.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>

static int failures;
static void check(const char *what, int ok) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

@interface Watcher : NSObject <NSNetServiceDelegate, NSNetServiceBrowserDelegate> {
@public
    NSNetService *found;
    int published, resolved, notResolved, updates, removed, stopped, offMain;
    NSData *lastTXT;
}
@end

@implementation Watcher
- (void)seen { if (!pthread_main_np()) offMain++; }
- (void)netServiceDidPublish:(NSNetService *)s { [self seen]; published++; }
- (void)netServiceDidStop:(NSNetService *)s { [self seen]; stopped++; }
- (void)netService:(NSNetService *)s didNotPublish:(NSDictionary *)e { printf("not published %s\n", [[e description] UTF8String]); }
- (void)netServiceDidResolveAddress:(NSNetService *)s { [self seen]; resolved++; }
- (void)netService:(NSNetService *)s didNotResolve:(NSDictionary *)e {
    [self seen];
    if ([[e objectForKey:NSNetServicesErrorCode] intValue] == NSNetServicesTimeoutError) notResolved++;
}
- (void)netService:(NSNetService *)s didUpdateTXTRecordData:(NSData *)d {
    [self seen]; updates++; [lastTXT release]; lastTXT = [d retain];
}
- (void)netServiceBrowser:(NSNetServiceBrowser *)b didFindService:(NSNetService *)s moreComing:(BOOL)m {
    [self seen];
    if (found == nil && [[s name] hasPrefix:@"pd-test"]) {
        found = [s retain];
        [s setDelegate:self];
        [s startMonitoring];
        [s resolveWithTimeout:5];
    }
}
- (void)netServiceBrowser:(NSNetServiceBrowser *)b didRemoveService:(NSNetService *)s moreComing:(BOOL)m {
    [self seen];
    if (s == found) removed++;
}
@end

static void spin(int *value, double seconds) {
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
    while (*value == 0 && [end timeIntervalSinceNow] > 0)
        [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
}

int main(void) {
    @autoreleasepool {
        Watcher *w = [[Watcher alloc] init];
        NSNetService *s = [[NSNetService alloc] initWithDomain:@"local." type:@"_pdtest._tcp." name:@"pd-test" port:4242];
        [s setTXTRecordData:[NSNetService dataFromTXTRecordDictionary:@{ @"a": @"one" }]];
        [s setDelegate:w];
        [s publish];
        spin(&w->published, 10);
        check("published", w->published == 1);

        NSNetServiceBrowser *b = [[NSNetServiceBrowser alloc] init];
        [b setDelegate:w];
        [b searchForServicesOfType:@"_pdtest._tcp." inDomain:@"local."];
        spin(&w->resolved, 10);
        check("found", w->found != nil);
        check("resolved with an address", w->resolved > 0 && [[w->found addresses] count] > 0);
        check("port", [w->found port] == 4242);
        struct sockaddr_in sin = { 0 };
        if ([[w->found addresses] count]) [[[w->found addresses] objectAtIndex:0] getBytes:&sin length:sizeof(sin)];
        check("port in the address", ntohs(sin.sin_port) == 4242);
        spin(&w->updates, 5);
        check("TXT record seen", w->updates > 0);

        w->updates = 0;
        [s setTXTRecordData:[NSNetService dataFromTXTRecordDictionary:@{ @"a": @"two" }]];
        spin(&w->updates, 8);
        NSData *a = [[NSNetService dictionaryFromTXTRecordData:w->lastTXT] objectForKey:@"a"];
        check("changed TXT record seen", w->updates > 0 && [a isEqual:[@"two" dataUsingEncoding:NSUTF8StringEncoding]]);

        w->stopped = 0;
        [w->found stop]; [w->found stopMonitoring];
        check("told once about stop", w->stopped == 1);
        [w->found stop];
        check("second stop is silent", w->stopped == 1);
        [s stop];
        spin(&w->removed, 10);
        check("removal hands back the same object", w->removed == 1);

        NSNetService *none = [[NSNetService alloc] initWithDomain:@"local." type:@"_pdtest._tcp." name:@"nobody" port:0];
        [none setDelegate:w];
        [none resolveWithTimeout:1];
        spin(&w->notResolved, 5);
        check("timeout for a missing service", w->notResolved == 1);

        for (int i = 0; i < 200; i++) {
            NSNetService *x = [[NSNetService alloc] initWithDomain:@"local." type:@"_pdtest._tcp." name:@"nobody" port:0];
            [x startMonitoring]; [x resolveWithTimeout:1];
            if (i % 3 == 0) [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate date]];
            [x release];
        }
        int never = 0; spin(&never, 1.5);
        check("released while busy", 1);
        check("all on the main thread", w->offMain == 0);
        [b stop];
    }
    printf("%d failures\n", failures);
    return failures != 0;
}
