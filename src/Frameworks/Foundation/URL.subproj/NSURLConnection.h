// NSURLConnection.h - the URL loading API before NSURLSession
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/NSObject.h>

NS_ASSUME_NONNULL_BEGIN

@class NSURLRequest, NSURLResponse, NSURLSessionDataTask, NSData, NSError, NSRunLoop, NSOperationQueue, NSString, NSMutableArray;

@interface NSURLConnection : NSObject {
    id _delegate;
    NSURLRequest *_request;
    NSURLSessionDataTask *_task;
    NSOperationQueue *_queue;
    NSRunLoop *_runLoop;
    NSMutableArray *_modes;
    BOOL _started, _done;
}
+ (BOOL)canHandleRequest:(NSURLRequest *)request;
+ (nullable NSData *)sendSynchronousRequest:(NSURLRequest *)request returningResponse:(NSURLResponse * _Nullable * _Nullable)response
                                      error:(NSError **)error;
+ (void)sendAsynchronousRequest:(NSURLRequest *)request queue:(NSOperationQueue *)queue
              completionHandler:(void (^)(NSURLResponse * _Nullable, NSData * _Nullable, NSError * _Nullable))handler;
+ (nullable instancetype)connectionWithRequest:(NSURLRequest *)request delegate:(nullable id)delegate;
- (nullable instancetype)initWithRequest:(NSURLRequest *)request delegate:(nullable id)delegate;
- (nullable instancetype)initWithRequest:(NSURLRequest *)request delegate:(nullable id)delegate startImmediately:(BOOL)startImmediately;
- (NSURLRequest *)originalRequest;
- (NSURLRequest *)currentRequest;
- (void)start;
- (void)cancel;
- (void)scheduleInRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode;
- (void)unscheduleFromRunLoop:(NSRunLoop *)runLoop forMode:(NSString *)mode;
- (void)setDelegateQueue:(nullable NSOperationQueue *)queue;
@end

@protocol NSURLConnectionDelegate <NSObject>
@optional
- (void)connection:(NSURLConnection *)connection didFailWithError:(NSError *)error;
@end

@protocol NSURLConnectionDataDelegate <NSURLConnectionDelegate>
@optional
- (void)connection:(NSURLConnection *)connection didReceiveResponse:(NSURLResponse *)response;
- (void)connection:(NSURLConnection *)connection didReceiveData:(NSData *)data;
- (void)connectionDidFinishLoading:(NSURLConnection *)connection;
@end

NS_ASSUME_NONNULL_END
