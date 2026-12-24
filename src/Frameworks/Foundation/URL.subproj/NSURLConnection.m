// NSURLConnection.m - the URL loading API before NSURLSession, each connection is one data task
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/NSURLConnection.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSData.h>
#import <Foundation/NSError.h>
#import <Foundation/NSNull.h>
#import <Foundation/NSOperation.h>
#import <Foundation/NSRunLoop.h>
#import <Foundation/NSString.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSURLRequest.h>
#import <Foundation/NSURLSession.h>
#include <dispatch/dispatch.h>

@implementation NSURLConnection

+ (BOOL)canHandleRequest:(NSURLRequest *)request {
    NSString *scheme = [[[request URL] scheme] lowercaseString];

    return [scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"] || [scheme isEqualToString:@"file"];
}

+ (NSData *)sendSynchronousRequest:(NSURLRequest *)request returningResponse:(NSURLResponse **)response error:(NSError **)error {
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block NSData *data = nil;
    __block NSURLResponse *answer = nil;
    __block NSError *failure = nil;

    // a session of its own, so a call from inside another load's handler does not wait for itself
    [[[NSURLSession sessionWithConfiguration:[NSURLSessionConfiguration defaultSessionConfiguration]] dataTaskWithRequest:request
        completionHandler:^(NSData *d, NSURLResponse *r, NSError *e) {
        data = [d retain];
        answer = [r retain];
        failure = [e retain];
        dispatch_semaphore_signal(done);
    }] resume];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    dispatch_release(done);
    [answer autorelease];
    [failure autorelease];
    if (response != NULL)
        *response = answer;
    if (error != NULL)
        *error = failure;
    return [data autorelease];
}

+ (void)sendAsynchronousRequest:(NSURLRequest *)request queue:(NSOperationQueue *)queue
              completionHandler:(void (^)(NSURLResponse *, NSData *, NSError *))handler {
    [[[NSURLSession sharedSession] dataTaskWithRequest:request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        [queue addOperationWithBlock:^{ handler(response, data, error); }];
    }] resume];
}

+ (instancetype)connectionWithRequest:(NSURLRequest *)request delegate:(id)delegate {
    return [[[self alloc] initWithRequest:request delegate:delegate] autorelease];
}

- (instancetype)initWithRequest:(NSURLRequest *)request delegate:(id)delegate {
    return [self initWithRequest:request delegate:delegate startImmediately:YES];
}

- (instancetype)initWithRequest:(NSURLRequest *)request delegate:(id)delegate startImmediately:(BOOL)startImmediately {
    if ((self = [super init]) != nil) {
        _request = [request copy];
        // the delegate is kept until the load has ended, as documented
        _delegate = [delegate retain];
        if (startImmediately)
            [self start];
    }
    return self;
}

- (void)dealloc {
    [_delegate release];
    [_request release];
    [_task release];
    [_queue release];
    [_runLoop release];
    [_modes release];
    [super dealloc];
}

- (NSURLRequest *)originalRequest { return _request; }
- (NSURLRequest *)currentRequest { return _request; }

- (void)setDelegateQueue:(NSOperationQueue *)queue {
    [_queue autorelease];
    _queue = [queue retain];
}

- (void)scheduleInRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode {
    if (runLoop != _runLoop) {
        [_runLoop release];
        _runLoop = [runLoop retain];
        [_modes release];
        _modes = [[NSMutableArray alloc] init];
    }
    if (![_modes containsObject:mode])
        [_modes addObject:mode];
}

- (void)unscheduleFromRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode {
    if (runLoop == _runLoop)
        [_modes removeObject:mode];
}

- (void)deliver:(NSArray *)result {
    id delegate = _delegate, response = [result objectAtIndex:0], data = [result objectAtIndex:1], error = [result objectAtIndex:2];
    id none = [NSNull null];

    // the task keeps this connection through its handler, which has now run
    [_task release];
    _task = nil;

    // cancel ends the messages at once, also from inside one of them
    if (_done)
        return;
    if (error != none) {
        _done = YES;
        if ([delegate respondsToSelector:@selector(connection:didFailWithError:)])
            [delegate connection:self didFailWithError:error];
    } else {
        if ([delegate respondsToSelector:@selector(connection:didReceiveResponse:)])
            [delegate connection:self didReceiveResponse:response];
        if (!_done && [data length] > 0 && [delegate respondsToSelector:@selector(connection:didReceiveData:)])
            [delegate connection:self didReceiveData:data];
        if (!_done && [delegate respondsToSelector:@selector(connectionDidFinishLoading:)])
            [delegate connectionDidFinishLoading:self];
        _done = YES;
    }
    if (_delegate != nil) {
        _delegate = nil;
        [delegate release];
    }
}

- (void)start {
    if (_started || _done)
        return;
    _started = YES;
    // with neither a queue nor a run loop given the messages go to the thread that starts the load
    if (_queue == nil && _runLoop == nil)
        [self scheduleInRunLoop:[NSRunLoop currentRunLoop] forMode:NSDefaultRunLoopMode];
    // the block keeps the connection until its last message
    _task = [[[NSURLSession sharedSession] dataTaskWithRequest:_request completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
        NSArray *result = [NSArray arrayWithObjects:response ?: (id)[NSNull null], data ?: (id)[NSNull null], error ?: (id)[NSNull null], nil];

        if (_queue != nil) {
            [_queue addOperationWithBlock:^{ [self deliver:result]; }];
        } else {
            CFRunLoopRef loop = [_runLoop getCFRunLoop];

            CFRunLoopPerformBlock(loop, (CFArrayRef)_modes, ^{ [self deliver:result]; });
            CFRunLoopWakeUp(loop);
        }
    }] retain];
    [_task resume];
}

- (void)cancel {
    id delegate = _delegate;

    _done = YES;
    _delegate = nil;
    [delegate autorelease];
    [_task cancel];
}

@end
