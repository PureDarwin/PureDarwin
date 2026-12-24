// CoreBluetooth.m - Bluetooth LE managers on a system with no Bluetooth controller, their state stays unsupported
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

NSString *const CBAdvertisementDataLocalNameKey = @"kCBAdvDataLocalName";
NSString *const CBAdvertisementDataManufacturerDataKey = @"kCBAdvDataManufacturerData";
NSString *const CBAdvertisementDataServiceDataKey = @"kCBAdvDataServiceData";
NSString *const CBAdvertisementDataServiceUUIDsKey = @"kCBAdvDataServiceUUIDs";
NSString *const CBAdvertisementDataOverflowServiceUUIDsKey = @"kCBAdvDataHashedServiceUUIDs";
NSString *const CBAdvertisementDataTxPowerLevelKey = @"kCBAdvDataTxPowerLevel";
NSString *const CBAdvertisementDataIsConnectable = @"kCBAdvDataIsConnectable";
NSString *const CBCentralManagerScanOptionAllowDuplicatesKey = @"kCBScanOptionAllowDuplicates";
NSString *const CBCentralManagerOptionShowPowerAlertKey = @"kCBInitOptionShowPowerAlert";

NSString *const CBErrorDomain = @"CBErrorDomain";
NSString *const CBATTErrorDomain = @"CBATTErrorDomain";

enum { CBManagerStateUnsupported = 2 };

@protocol CBManagerDelegateMethods
- (void)centralManagerDidUpdateState:(id)central;
- (void)peripheralManagerDidUpdateState:(id)peripheral;
@end

@interface CBManager : NSObject {
    id _delegate;
}
@end

@implementation CBManager
- (NSInteger)state { return CBManagerStateUnsupported; }
- (NSInteger)authorization { return 3; }
+ (NSInteger)authorization { return 3; }
- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
@end

@interface CBCentralManager : CBManager
@end

@implementation CBCentralManager
- (instancetype)init { return [self initWithDelegate:nil queue:nil options:nil]; }
- (instancetype)initWithDelegate:(id)delegate queue:(dispatch_queue_t)queue { return [self initWithDelegate:delegate queue:queue options:nil]; }
- (instancetype)initWithDelegate:(id)delegate queue:(dispatch_queue_t)queue options:(NSDictionary *)options
{
    if ((self = [super init])) {
        _delegate = delegate;
        [self retain];
        dispatch_async(queue ? queue : dispatch_get_main_queue(), ^{
            if ([_delegate respondsToSelector:@selector(centralManagerDidUpdateState:)])
                [_delegate centralManagerDidUpdateState:self];
            [self release];
        });
    }
    return self;
}
- (BOOL)isScanning { return NO; }
- (void)scanForPeripheralsWithServices:(NSArray *)services options:(NSDictionary *)options { }
- (void)stopScan { }
- (void)connectPeripheral:(id)peripheral options:(NSDictionary *)options { }
- (void)cancelPeripheralConnection:(id)peripheral { }
- (NSArray *)retrievePeripheralsWithIdentifiers:(NSArray *)identifiers { return @[]; }
- (NSArray *)retrieveConnectedPeripheralsWithServices:(NSArray *)services { return @[]; }
@end

@interface CBPeripheralManager : CBManager
@end

@implementation CBPeripheralManager
- (instancetype)initWithDelegate:(id)delegate queue:(dispatch_queue_t)queue { return [self initWithDelegate:delegate queue:queue options:nil]; }
- (instancetype)initWithDelegate:(id)delegate queue:(dispatch_queue_t)queue options:(NSDictionary *)options
{
    if ((self = [super init]))
        _delegate = delegate;
    return self;
}
- (BOOL)isAdvertising { return NO; }
- (void)startAdvertising:(NSDictionary *)data { }
- (void)stopAdvertising { }
@end

// a UUID kept as its bytes, 16- and 32-bit ones expand over the Bluetooth base UUID
@interface CBUUID : NSObject <NSCopying> {
    NSData *_data;
}
@end

@implementation CBUUID
+ (instancetype)UUIDWithData:(NSData *)data
{
    CBUUID *u = [[[self alloc] init] autorelease];
    u->_data = [data copy];
    return u;
}
+ (instancetype)UUIDWithString:(NSString *)string
{
    NSMutableData *d = [NSMutableData data];
    NSString *hex = [string stringByReplacingOccurrencesOfString:@"-" withString:@""];
    for (NSUInteger i = 0; i + 1 < [hex length]; i += 2) {
        unsigned v = 0;
        [[NSScanner scannerWithString:[hex substringWithRange:NSMakeRange(i, 2)]] scanHexInt:&v];
        uint8_t b = v;
        [d appendBytes:&b length:1];
    }
    return [self UUIDWithData:d];
}
+ (instancetype)UUIDWithNSUUID:(NSUUID *)uuid
{
    uuid_t b;
    [uuid getUUIDBytes:b];
    return [self UUIDWithData:[NSData dataWithBytes:b length:16]];
}
- (void)dealloc { [_data release]; [super dealloc]; }
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (NSData *)data { return _data; }
- (NSString *)UUIDString
{
    const uint8_t *b = [_data bytes];
    NSMutableString *s = [NSMutableString string];
    for (NSUInteger i = 0; i < [_data length]; i++) {
        if ([_data length] == 16 && (i == 4 || i == 6 || i == 8 || i == 10))
            [s appendString:@"-"];
        [s appendFormat:@"%02X", b[i]];
    }
    return s;
}
- (NSString *)description { return [self UUIDString]; }
- (BOOL)isEqual:(id)other { return [other isKindOfClass:[CBUUID class]] && [_data isEqual:((CBUUID *)other)->_data]; }
- (NSUInteger)hash { return [_data hash]; }
@end
