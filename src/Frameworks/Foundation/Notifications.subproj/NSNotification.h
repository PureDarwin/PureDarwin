/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef NSNotification_h
#define NSNotification_h

#import <Foundation/NSObject.h>
#import <Foundation/NSObjCRuntime.h>

@class NSString, NSDictionary, NSArray, NSMutableArray, NSOperationQueue;

NS_ASSUME_NONNULL_BEGIN


typedef NSString *NSNotificationName NS_TYPED_EXTENSIBLE_ENUM;

@interface NSNotification : NSObject <NSCopying> {
    NSString *_name;
    id _object;
    NSDictionary *_userInfo;
}

+ (instancetype)notificationWithName:(NSNotificationName)name object:(nullable id)object;
+ (instancetype)notificationWithName:(NSNotificationName)name
                              object:(nullable id)object
                            userInfo:(nullable NSDictionary *)userInfo;

- (instancetype)initWithName:(NSNotificationName)name
                      object:(nullable id)object
                    userInfo:(nullable NSDictionary *)userInfo;

@property(readonly, copy) NSNotificationName name;
- (nullable id)object;
- (nullable NSDictionary *)userInfo;

@end

// posted when something set the system clock
FOUNDATION_EXPORT NSNotificationName const NSSystemClockDidChangeNotification;

@interface NSNotificationCenter : NSObject {
    NSMutableArray *_observers;
}

+ (NSNotificationCenter *)defaultCenter;

- (void)addObserver:(id)observer
           selector:(SEL)selector
               name:(nullable NSNotificationName)name
             object:(nullable id)object;

- (id)addObserverForName:(nullable NSNotificationName)name
                   object:(nullable id)object
                    queue:(nullable NSOperationQueue *)queue
               usingBlock:(void (^)(NSNotification *notification))block;

- (void)removeObserver:(id)observer;
- (void)removeObserver:(id)observer name:(nullable NSNotificationName)name object:(nullable id)object;

- (void)postNotification:(NSNotification *)notification;
- (void)postNotificationName:(NSNotificationName)name object:(nullable id)object;
- (void)postNotificationName:(NSNotificationName)name
                      object:(nullable id)object
                    userInfo:(nullable NSDictionary *)userInfo;

@end


NS_ASSUME_NONNULL_END

#endif /* NSNotification_h */
