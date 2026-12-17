// CoreBluetooth.h - CoreBluetooth public declarations
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#pragma once

#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>

extern NSString *const CBAdvertisementDataLocalNameKey;
extern NSString *const CBAdvertisementDataManufacturerDataKey;
extern NSString *const CBAdvertisementDataServiceDataKey;
extern NSString *const CBAdvertisementDataServiceUUIDsKey;
extern NSString *const CBAdvertisementDataOverflowServiceUUIDsKey;
extern NSString *const CBAdvertisementDataTxPowerLevelKey;
extern NSString *const CBAdvertisementDataIsConnectable;
extern NSString *const CBCentralManagerScanOptionAllowDuplicatesKey;
extern NSString *const CBCentralManagerOptionShowPowerAlertKey;

typedef NS_ENUM(NSInteger, CBManagerState) {
    CBManagerStateUnknown = 0,
    CBManagerStateResetting = 1,
    CBManagerStateUnsupported = 2,
    CBManagerStateUnauthorized = 3,
    CBManagerStatePoweredOff = 4,
    CBManagerStatePoweredOn = 5,
};

typedef NS_ENUM(NSInteger, CBManagerAuthorization) {
    CBManagerAuthorizationNotDetermined = 0,
    CBManagerAuthorizationRestricted = 1,
    CBManagerAuthorizationDenied = 2,
    CBManagerAuthorizationAllowedAlways = 3,
};

@interface CBUUID : NSObject <NSCopying>
+ (CBUUID *)UUIDWithString:(NSString *)theString;
+ (CBUUID *)UUIDWithData:(NSData *)theData;
@property (readonly) NSData *data;
@property (readonly) NSString *UUIDString;
@end

@interface CBPeer : NSObject <NSCopying>
@property (readonly) NSUUID *identifier;
@end

@interface CBPeripheral : CBPeer
@property (readonly) NSString *name;
@end

@interface CBManager : NSObject
@property (readonly) CBManagerState state;
@property (class, readonly) CBManagerAuthorization authorization;
@end

@class CBCentralManager;

@protocol CBCentralManagerDelegate <NSObject>
- (void)centralManagerDidUpdateState:(CBCentralManager *)central;
@optional
- (void)centralManager:(CBCentralManager *)central didDiscoverPeripheral:(CBPeripheral *)peripheral advertisementData:(NSDictionary<NSString *, id> *)advertisementData RSSI:(NSNumber *)RSSI;
@end

@interface CBCentralManager : CBManager
@property (weak) id<CBCentralManagerDelegate> delegate;
- (instancetype)initWithDelegate:(id<CBCentralManagerDelegate>)delegate queue:(dispatch_queue_t)queue;
- (instancetype)initWithDelegate:(id<CBCentralManagerDelegate>)delegate queue:(dispatch_queue_t)queue options:(NSDictionary<NSString *, id> *)options;
- (void)scanForPeripheralsWithServices:(NSArray<CBUUID *> *)serviceUUIDs options:(NSDictionary<NSString *, id> *)options;
- (void)stopScan;
@end
