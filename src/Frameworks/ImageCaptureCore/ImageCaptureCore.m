// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Foundation/Foundation.h>

NSString *const ICDownloadsDirectoryURL = @"ICDownloadsDirectoryURL";
NSString *const ICOverwrite = @"ICOverwrite";
NSString *const ICSaveAsFilename = @"ICSaveAsFilename";
NSString *const ICSavedFilename = @"ICSavedFilename";
NSString *const ICTransportTypeMassStorage = @"ICTransportTypeMassStorage";

@interface ICDevice : NSObject
@end
@implementation ICDevice
@end

@interface ICCameraDevice : ICDevice
@end
@implementation ICCameraDevice
@end

@interface ICCameraItem : NSObject
@end
@implementation ICCameraItem
@end

@interface ICCameraFile : ICCameraItem
@end
@implementation ICCameraFile
@end

// Device transport is unavailable. Enumeration yields an empty device list.
@interface ICDeviceBrowser : NSObject {
    id _delegate;
    NSUInteger _browsedDeviceTypeMask;
    BOOL _browsing;
}
@property (assign) id delegate;
@property NSUInteger browsedDeviceTypeMask;
@property (readonly, getter=isBrowsing) BOOL browsing;
@property (readonly) NSArray *devices;
- (void)start;
- (void)stop;
@end

@implementation ICDeviceBrowser
@synthesize delegate = _delegate;
@synthesize browsedDeviceTypeMask = _browsedDeviceTypeMask;
@synthesize browsing = _browsing;

- (NSArray *)devices { return @[]; }

- (void)start
{
    if (_delegate)
        _browsing = YES;
}

- (void)stop { _browsing = NO; }
@end
