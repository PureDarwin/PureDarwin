// CallKit.m - there is no telephony, so the observer never has calls to report
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "CallKit.h"

@implementation CXCall
- (NSUUID *)UUID { return [NSUUID UUID]; }
- (BOOL)isOutgoing { return NO; }
- (BOOL)isOnHold { return NO; }
- (BOOL)hasConnected { return NO; }
- (BOOL)hasEnded { return YES; }
@end

@implementation CXCallObserver
- (NSArray<CXCall *> *)calls { return @[]; }
- (void)setDelegate:(id)delegate queue:(dispatch_queue_t)queue { }
@end
