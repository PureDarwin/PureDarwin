/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSRunLoop_h
#define NSRunLoop_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>
#import <Foundation/NSDate.h>
#include <CoreFoundation/CFRunLoop.h>

@class NSDate, NSString, NSTimer, NSMutableArray, NSMutableDictionary, NSInputSource, NSPort;

NS_ASSUME_NONNULL_BEGIN


typedef NSString *NSRunLoopMode NS_TYPED_EXTENSIBLE_ENUM;

FOUNDATION_EXPORT NSRunLoopMode const NSDefaultRunLoopMode;
FOUNDATION_EXPORT NSRunLoopMode const NSRunLoopCommonModes;
FOUNDATION_EXPORT NSRunLoopMode const NSEventTrackingRunLoopMode;
FOUNDATION_EXPORT NSRunLoopMode const NSModalPanelRunLoopMode;

@interface NSRunLoop : NSObject {
    NSMutableDictionary *_modeToSources;
    NSMutableArray *_timers;
    NSMutableArray *_performs;
    NSString *_currentMode;
    // the CFRunLoop of the thread this run loop belongs to
    struct __CFRunLoop *_cfRunLoop;
}

+ (NSRunLoop *)currentRunLoop;
+ (NSRunLoop *)mainRunLoop;

- (NSString *)currentMode;
- (CFRunLoopRef)getCFRunLoop CF_RETURNS_NOT_RETAINED;

- (void)addInputSource:(NSInputSource *)source forMode:(NSRunLoopMode)mode;
- (void)addPort:(NSPort *)port forMode:(NSRunLoopMode)mode;
- (void)removePort:(NSPort *)port forMode:(NSRunLoopMode)mode;
- (void)removeInputSource:(NSInputSource *)source forMode:(NSRunLoopMode)mode;

- (void)addTimer:(NSTimer *)timer forMode:(NSRunLoopMode)mode;

- (void)performSelector:(SEL)selector target:(id)target argument:(id)argument
                  order:(NSUInteger)order modes:(NSArray *)modes;
- (void)cancelPerformSelector:(SEL)selector target:(id)target argument:(id)argument;
- (void)cancelPerformSelectorsWithTarget:(id)target;

- (void)run;
- (void)performInModes:(NSArray *)modes block:(void (^)(void))block;
- (void)performBlock:(void (^)(void))block;
- (void)runUntilDate:(NSDate *)date;
- (BOOL)runMode:(NSRunLoopMode)mode beforeDate:(NSDate *)date;
- (NSDate *)limitDateForMode:(NSRunLoopMode)mode;

@end

@interface NSObject (NSDelayedPerforming)
- (void)performSelector:(SEL)selector withObject:(id)object afterDelay:(NSTimeInterval)delay;
- (void)performSelector:(SEL)selector withObject:(id)object afterDelay:(NSTimeInterval)delay
                inModes:(NSArray *)modes;
+ (void)cancelPreviousPerformRequestsWithTarget:(id)target;
+ (void)cancelPreviousPerformRequestsWithTarget:(id)target selector:(SEL)selector object:(id)object;
@end


NS_ASSUME_NONNULL_END

#endif /* NSRunLoop_h */
