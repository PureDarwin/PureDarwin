// CoreWLAN.m - a Wi-Fi client that sees no wireless interfaces
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#include <errno.h>

// an interface that names no device, as the older API makes one, every property answers for a radio that is not there
@interface CWInterface : NSObject {
    NSString *_name;
}
@end

@implementation CWInterface
+ (NSArray *)interfaceNames { return @[]; }
+ (instancetype)interface { return nil; }
+ (instancetype)interfaceWithName:(NSString *)name { return [[[self alloc] initWithInterfaceName:name] autorelease]; }
- (instancetype)initWithInterfaceName:(NSString *)name
{
    if ((self = [super init]) != nil)
        _name = [name copy];
    return self;
}
- (void)dealloc
{
    [_name release];
    [super dealloc];
}
- (NSString *)interfaceName { return _name; }
- (BOOL)powerOn { return NO; }
- (BOOL)serviceActive { return NO; }
- (NSString *)ssid { return nil; }
- (NSData *)ssidData { return nil; }
- (NSString *)bssid { return nil; }
- (NSString *)countryCode { return nil; }
- (NSString *)hardwareAddress { return nil; }
- (NSInteger)rssiValue { return 0; }
- (NSInteger)noiseMeasurement { return 0; }
- (double)transmitRate { return 0; }
- (NSInteger)transmitPower { return 0; }
- (NSInteger)activePHYMode { return 0; }
- (NSInteger)interfaceMode { return 0; }
- (id)wlanChannel { return nil; }
- (NSSet *)supportedWLANChannels { return nil; }
- (NSSet *)cachedScanResults { return nil; }
- (id)configuration { return nil; }

static BOOL PDNoRadio(NSError **error)
{
    if (error != NULL)
        *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:ENXIO userInfo:nil];
    return NO;
}
- (NSSet *)scanForNetworksWithName:(NSString *)name error:(NSError **)error
{
    PDNoRadio(error);
    return nil;
}
- (NSSet *)scanForNetworksWithSSID:(NSData *)ssid error:(NSError **)error
{
    PDNoRadio(error);
    return nil;
}
- (BOOL)setPower:(BOOL)power error:(NSError **)error { return PDNoRadio(error); }
- (BOOL)associateToNetwork:(id)network password:(NSString *)password error:(NSError **)error { return PDNoRadio(error); }
- (void)disassociate { }
@end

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

NSString *const kCWSSIDDidChangeNotification = @"SSID_CHANGED_NOTIFICATION";
NSString *const kCWScanKeyMerge = @"SCAN_MERGE";
