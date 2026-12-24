// AVFoundation.h - AVFoundation public declarations
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#pragma once

#import <Foundation/Foundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <AVFoundation/AVMetadata.h>
#include <dispatch/dispatch.h>

typedef NSString *AVMediaType;
typedef NSString *AVCaptureDeviceType;
typedef NSString *AVCaptureSessionPreset;

extern AVMediaType const AVMediaTypeVideo;
extern AVMediaType const AVMediaTypeAudio;
extern AVMediaType const AVMediaTypeMuxed;

extern AVCaptureDeviceType const AVCaptureDeviceTypeBuiltInWideAngleCamera;
extern AVCaptureDeviceType const AVCaptureDeviceTypeExternalUnknown;
extern AVCaptureDeviceType const AVCaptureDeviceTypeExternal;
extern AVCaptureDeviceType const AVCaptureDeviceTypeBuiltInMicrophone;
extern AVCaptureDeviceType const AVCaptureDeviceTypeMicrophone;
extern AVCaptureDeviceType const AVCaptureDeviceTypeContinuityCamera;
extern AVCaptureDeviceType const AVCaptureDeviceTypeDeskViewCamera;

extern NSNotificationName const AVCaptureDeviceWasConnectedNotification;
extern NSNotificationName const AVCaptureDeviceWasDisconnectedNotification;
extern NSNotificationName const AVCaptureSessionDidStartRunningNotification;
extern NSNotificationName const AVCaptureSessionDidStopRunningNotification;
extern NSNotificationName const AVCaptureSessionRuntimeErrorNotification;
extern NSNotificationName const AVCaptureSessionWasInterruptedNotification;
extern NSNotificationName const AVCaptureSessionInterruptionEndedNotification;
extern NSString *const AVCaptureSessionErrorKey;

extern AVCaptureSessionPreset const AVCaptureSessionPresetHigh;
extern AVCaptureSessionPreset const AVCaptureSessionPresetMedium;
extern AVCaptureSessionPreset const AVCaptureSessionPresetLow;
extern AVCaptureSessionPreset const AVCaptureSessionPreset352x288;
extern AVCaptureSessionPreset const AVCaptureSessionPreset320x240;
extern AVCaptureSessionPreset const AVCaptureSessionPreset640x480;
extern AVCaptureSessionPreset const AVCaptureSessionPreset960x540;
extern AVCaptureSessionPreset const AVCaptureSessionPreset1280x720;
extern AVCaptureSessionPreset const AVCaptureSessionPreset1920x1080;
extern AVCaptureSessionPreset const AVCaptureSessionPresetInputPriority;

typedef NS_ENUM(NSInteger, AVCaptureDevicePosition) {
    AVCaptureDevicePositionUnspecified = 0,
    AVCaptureDevicePositionBack = 1,
    AVCaptureDevicePositionFront = 2,
};

typedef NS_ENUM(NSInteger, AVAuthorizationStatus) {
    AVAuthorizationStatusNotDetermined = 0,
    AVAuthorizationStatusRestricted = 1,
    AVAuthorizationStatusDenied = 2,
    AVAuthorizationStatusAuthorized = 3,
};

@class AVCaptureInput, AVCaptureOutput, AVCaptureConnection;

@interface AVCaptureDevice : NSObject
+ (NSArray<AVCaptureDevice *> *)devices;
+ (NSArray<AVCaptureDevice *> *)devicesWithMediaType:(AVMediaType)mediaType;
+ (AVCaptureDevice *)defaultDeviceWithMediaType:(AVMediaType)mediaType;
+ (AVCaptureDevice *)deviceWithUniqueID:(NSString *)deviceUniqueID;
+ (AVAuthorizationStatus)authorizationStatusForMediaType:(AVMediaType)mediaType;
+ (void)requestAccessForMediaType:(AVMediaType)mediaType completionHandler:(void (^)(BOOL granted))handler;
@property (readonly) NSString *uniqueID;
@property (readonly) NSString *localizedName;
@property (readonly) NSString *modelID;
@property (readonly) AVCaptureDevicePosition position;
@property (readonly) CMTime activeVideoMinFrameDuration;
@property (readonly) CMTime activeVideoMaxFrameDuration;
- (BOOL)hasMediaType:(AVMediaType)mediaType;
@end

@interface AVCaptureDeviceDiscoverySession : NSObject
+ (instancetype)discoverySessionWithDeviceTypes:(NSArray<AVCaptureDeviceType> *)deviceTypes
                                      mediaType:(AVMediaType)mediaType
                                       position:(AVCaptureDevicePosition)position;
@property (readonly) NSArray<AVCaptureDevice *> *devices;
@end

@interface AVCaptureInput : NSObject
@end

@interface AVCaptureDeviceInput : AVCaptureInput
+ (instancetype)deviceInputWithDevice:(AVCaptureDevice *)device error:(NSError **)outError;
- (instancetype)initWithDevice:(AVCaptureDevice *)device error:(NSError **)outError;
@property (readonly) AVCaptureDevice *device;
@end

@interface AVCaptureConnection : NSObject
@property (getter=isEnabled) BOOL enabled;
@end

@interface AVCaptureOutput : NSObject
@property (readonly) NSArray<AVCaptureConnection *> *connections;
- (AVCaptureConnection *)connectionWithMediaType:(AVMediaType)mediaType;
@end

@protocol AVCaptureVideoDataOutputSampleBufferDelegate <NSObject>
@optional
- (void)captureOutput:(AVCaptureOutput *)output didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer fromConnection:(AVCaptureConnection *)connection;
- (void)captureOutput:(AVCaptureOutput *)output didDropSampleBuffer:(CMSampleBufferRef)sampleBuffer fromConnection:(AVCaptureConnection *)connection;
@end

@interface AVCaptureVideoDataOutput : AVCaptureOutput
@property (copy) NSDictionary<NSString *, id> *videoSettings;
@property BOOL alwaysDiscardsLateVideoFrames;
- (void)setSampleBufferDelegate:(id<AVCaptureVideoDataOutputSampleBufferDelegate>)sampleBufferDelegate queue:(dispatch_queue_t)sampleBufferCallbackQueue;
@end

@interface AVCaptureSession : NSObject
@property (copy) AVCaptureSessionPreset sessionPreset;
@property (readonly, getter=isRunning) BOOL running;
@property (readonly) CMClockRef synchronizationClock;
- (BOOL)canSetSessionPreset:(AVCaptureSessionPreset)preset;
- (BOOL)canAddInput:(AVCaptureInput *)input;
- (void)addInput:(AVCaptureInput *)input;
- (void)removeInput:(AVCaptureInput *)input;
- (BOOL)canAddOutput:(AVCaptureOutput *)output;
- (void)addOutput:(AVCaptureOutput *)output;
- (void)removeOutput:(AVCaptureOutput *)output;
- (void)startRunning;
- (void)stopRunning;
@end
