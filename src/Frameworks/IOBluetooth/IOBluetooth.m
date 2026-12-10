// IOBluetooth.m - the device list of a system with no Bluetooth controller driver
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface IOBluetoothObject : NSObject
@end

@implementation IOBluetoothObject
@end

@interface IOBluetoothDevice : IOBluetoothObject
@end

@implementation IOBluetoothDevice
+ (NSArray *)pairedDevices { return @[]; }
+ (NSArray *)recentDevices:(NSUInteger)numDevices { return @[]; }
+ (instancetype)deviceWithAddressString:(NSString *)address { return nil; }
- (NSString *)name { return nil; }
- (NSString *)addressString { return nil; }
- (BOOL)isConnected { return NO; }
- (BOOL)isPaired { return NO; }
@end

// no controller: power can not be changed, inquiries find nothing, channels never open
int IOBluetoothPreferenceSetControllerPowerState(int state)
{
    return 0;
}

// a device address as IOBluetooth prints one, "00-1b-dc-0f-2a-3c" (SuperTuxKart's Wii remote code takes its address)
typedef struct BluetoothDeviceAddress {
    uint8_t data[6];
} BluetoothDeviceAddress;

NSString *IOBluetoothNSStringFromDeviceAddress(const BluetoothDeviceAddress *deviceAddress)
{
    if (deviceAddress == NULL)
        return nil;
    const uint8_t *d = deviceAddress->data;
    return [NSString stringWithFormat:@"%02x-%02x-%02x-%02x-%02x-%02x", d[0], d[1], d[2], d[3], d[4], d[5]];
}

@interface IOBluetoothHostController : IOBluetoothObject
@end
@implementation IOBluetoothHostController
+ (instancetype)defaultController { return nil; }
- (int)powerState { return 0; }
- (NSString *)addressAsString { return nil; }
@end

@interface IOBluetoothDeviceInquiry : IOBluetoothObject {
    id _delegate;
}
@end
@implementation IOBluetoothDeviceInquiry
+ (instancetype)inquiryWithDelegate:(id)delegate
{
    IOBluetoothDeviceInquiry *i = [[[self alloc] init] autorelease];
    i->_delegate = delegate;
    return i;
}
- (instancetype)initWithDelegate:(id)delegate
{
    if ((self = [super init]))
        _delegate = delegate;
    return self;
}
- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
// kIOReturnNotAttached
- (int)start { return (int)0xe00002d8; }
- (int)stop { return 0; }
- (NSArray *)foundDevices { return @[]; }
- (void)clearFoundDevices { }
- (void)setInquiryLength:(uint8_t)seconds { }
- (void)setUpdateNewDeviceNames:(BOOL)update { }
@end

@interface IOBluetoothL2CAPChannel : IOBluetoothObject
@end
@implementation IOBluetoothL2CAPChannel
@end

@interface IOBluetoothRFCOMMChannel : IOBluetoothObject
@end
@implementation IOBluetoothRFCOMMChannel
@end

@interface IOBluetoothSDPServiceRecord : IOBluetoothObject
@end
@implementation IOBluetoothSDPServiceRecord
- (NSDictionary *)attributes { return @{}; }
- (id)getAttributeDataElement:(uint16_t)attributeID { return nil; }
@end

@interface IOBluetoothSDPUUID : NSData {
    NSData *_bytes;
}
@end
@implementation IOBluetoothSDPUUID
+ (instancetype)uuidWithBytes:(const void *)bytes length:(unsigned)length
{
    IOBluetoothSDPUUID *u = [[[self alloc] init] autorelease];
    u->_bytes = [[NSData alloc] initWithBytes:bytes length:length];
    return u;
}
+ (instancetype)uuid16:(uint16_t)uuid16
{
    uint8_t b[2] = { uuid16 >> 8, uuid16 & 0xff };
    return [self uuidWithBytes:b length:2];
}
- (void)dealloc { [_bytes release]; [super dealloc]; }
- (NSUInteger)length { return [_bytes length]; }
- (const void *)bytes { return [_bytes bytes]; }
@end
