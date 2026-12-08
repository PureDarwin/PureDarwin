// CallKit.h - a call observer that sees no calls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface CXCall : NSObject
@property (readonly, copy) NSUUID *UUID;
@property (readonly, getter=isOutgoing) BOOL outgoing;
@property (readonly, getter=isOnHold) BOOL onHold;
@property (readonly) BOOL hasConnected;
@property (readonly) BOOL hasEnded;
@end

@interface CXCallObserver : NSObject
@property (readonly, copy) NSArray<CXCall *> *calls;
- (void)setDelegate:(id)delegate queue:(dispatch_queue_t)queue;
@end
