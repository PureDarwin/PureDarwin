// ExceptionHandling.m - NSExceptionHandler that keeps its mask and delegate but never intercepts anything
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// no exceptions or signals are hooked here: the handler records what it is told and reports nothing
#import <Foundation/Foundation.h>

NSString *const NSStackTraceKey = @"NSStackTraceKey";

enum {
    NSLogUncaughtExceptionMask = 1 << 0,
    NSHandleUncaughtExceptionMask = 1 << 1,
    NSLogUncaughtSystemExceptionMask = 1 << 2,
    NSHandleUncaughtSystemExceptionMask = 1 << 3,
    NSLogUncaughtRuntimeErrorMask = 1 << 4,
    NSHandleUncaughtRuntimeErrorMask = 1 << 5,
};

@interface NSExceptionHandler : NSObject {
    NSUInteger _mask;
    id _delegate;
}
+ (NSExceptionHandler *)defaultExceptionHandler;
- (NSUInteger)exceptionHandlingMask;
- (void)setExceptionHandlingMask:(NSUInteger)aMask;
- (NSUInteger)exceptionHangingMask;
- (void)setExceptionHangingMask:(NSUInteger)aMask;
- (id)delegate;
- (void)setDelegate:(id)delegate;
@end

@implementation NSExceptionHandler
+ (NSExceptionHandler *)defaultExceptionHandler
{
    static NSExceptionHandler *h;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ h = [[NSExceptionHandler alloc] init]; });
    return h;
}
- (NSUInteger)exceptionHandlingMask { return _mask; }
- (void)setExceptionHandlingMask:(NSUInteger)aMask { _mask = aMask; }
- (NSUInteger)exceptionHangingMask { return 0; }
- (void)setExceptionHangingMask:(NSUInteger)aMask { }
- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
@end
