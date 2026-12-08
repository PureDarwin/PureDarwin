// CryptoTokenKit.m - a token watcher on a system with no smart card drivers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface TKTokenWatcher : NSObject
@end

@implementation TKTokenWatcher
- (instancetype)initWithInsertionHandler:(void (^)(NSString *))handler { return [self init]; }
- (NSArray *)tokenIDs { return @[]; }
- (void)setInsertionHandler:(void (^)(NSString *))handler { }
- (void)addRemovalHandler:(void (^)(NSString *))handler forTokenID:(NSString *)tokenID { }
@end
