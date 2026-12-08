// CoreWLAN.m - a Wi-Fi client that sees no wireless interfaces
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface CWWiFiClient : NSObject {
    id _delegate;
}
@end

@implementation CWWiFiClient
+ (instancetype)sharedWiFiClient
{
    static CWWiFiClient *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[CWWiFiClient alloc] init]; });
    return shared;
}
+ (NSArray *)interfaceNames { return @[]; }
- (id)interface { return nil; }
- (id)interfaceWithName:(NSString *)name { return nil; }
- (NSArray *)interfaces { return @[]; }
- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
- (BOOL)startMonitoringEventWithType:(NSInteger)type error:(NSError **)error { return YES; }
- (BOOL)stopMonitoringEventWithType:(NSInteger)type error:(NSError **)error { return YES; }
- (BOOL)stopMonitoringAllEventsAndReturnError:(NSError **)error { return YES; }
@end
