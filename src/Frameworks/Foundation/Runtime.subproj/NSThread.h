/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSThread_h
#define NSThread_h

#import <Foundation/NSDate.h>
#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>

@class NSArray, NSDate, NSMutableArray, NSMutableDictionary, NSString;

FOUNDATION_EXPORT NSString *const NSThreadWillExitNotification;

NS_ASSUME_NONNULL_BEGIN


@interface NSThread : NSObject {
    NSMutableDictionary *_dictionary;
    NSMutableDictionary *_sharedDictionary;
    BOOL _main;
    /* Set only for a thread created with -initWithTarget:...; the class
     * methods above run detached and have nothing to report. */
    SEL _selector;
    id _target;
    id _argument;
    BOOL _executing;
    BOOL _finished;
    BOOL _cancelled;
    NSString *_name;
    void (^_block)(void);
    void *_startedThread;
    NSMutableArray *_pendingPerforms;
}

+ (NSThread *)currentThread;
+ (NSThread *)mainThread;
+ (BOOL)isMainThread;
+ (BOOL)isMultiThreaded;
+ (NSArray *)callStackReturnAddresses;
+ (NSArray *)callStackSymbols;
+ (void)sleepForTimeInterval:(NSTimeInterval)interval;
+ (void)sleepUntilDate:(NSDate *)date;
+ (void)exit;
+ (void)detachNewThreadSelector:(SEL)selector
                       toTarget:(id)target
                     withObject:(nullable id)object;

- (BOOL)isMainThread;
- (NSMutableDictionary *)threadDictionary;

- (instancetype)initWithTarget:(id)target selector:(SEL)selector object:(id)argument;
- (instancetype)initWithBlock:(void (^)(void))block;
- (void)main;
- (void)start;
- (void)cancel;
- (BOOL)isExecuting;
- (BOOL)isFinished;
- (BOOL)isCancelled;
- (NSString *)name;
- (void)setName:(NSString *)name;
- (void)setSharedObject:(id)object forClassName:(NSString *)className;

@end

@interface NSObject (NSThreadPerformAdditions)
/* Hops to the main run loop. When already on the main thread the selector is
 * invoked directly, which is what callers expect and avoids deadlocking a
 * waitUntilDone:YES call against itself. */
- (void)performSelectorOnMainThread:(SEL)selector
                         withObject:(id)object
                      waitUntilDone:(BOOL)wait;
- (void)performSelectorOnMainThread:(SEL)selector
                         withObject:(id)object
                      waitUntilDone:(BOOL)wait
                              modes:(NSArray *)modes;
- (void)performSelectorInBackground:(SEL)selector withObject:(id)object;
- (void)performSelector:(SEL)selector onThread:(NSThread *)thread withObject:(nullable id)object
          waitUntilDone:(BOOL)wait;
- (void)performSelector:(SEL)selector onThread:(NSThread *)thread withObject:(nullable id)object
          waitUntilDone:(BOOL)wait modes:(nullable NSArray *)modes;
@end


FOUNDATION_EXPORT NSThread *NSCurrentThread(void);

/* Per-thread singletons keyed by class name: Cocotron uses these for the
 * objects that are "one per thread" (NSDisplay, the graphics context stack). */
FOUNDATION_EXPORT id NSThreadSharedInstance(NSString *className);
FOUNDATION_EXPORT id NSThreadSharedInstanceDoNotCreate(NSString *className);


NS_ASSUME_NONNULL_END

#endif /* NSThread_h */
