// CaptureAPI.h - the part of the AVFoundation capture interface camsnap and camview call, declared here since the framework ships no headers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import <QuartzCore/CALayer.h>
#include <CoreMedia/CMSampleBuffer.h>
#include <CoreVideo/CVPixelBuffer.h>
#include <dispatch/dispatch.h>

typedef NSString *AVMediaType;
typedef NSString *AVCaptureDeviceType;
typedef NSString *AVCaptureSessionPreset;

extern NSString *const AVMediaTypeVideo;
extern NSString *const AVCaptureDeviceTypeExternal;
extern NSString *const AVCaptureSessionPresetHigh;
extern NSString *const AVCaptureSessionPresetInputPriority;
extern NSString *const AVLayerVideoGravityResizeAspect;
extern NSString *const AVCaptureSessionRuntimeErrorNotification;

@interface AVFrameRateRange : NSObject
- (Float64)minFrameRate;
- (Float64)maxFrameRate;
- (CMTime)minFrameDuration;
@end

@interface AVCaptureDeviceFormat : NSObject
- (CMFormatDescriptionRef)formatDescription;
- (NSArray *)videoSupportedFrameRateRanges;
@end

@interface AVCaptureDevice : NSObject
+ (AVCaptureDevice *)defaultDeviceWithMediaType:(AVMediaType)mediaType;
- (NSString *)uniqueID;
- (NSString *)modelID;
- (NSString *)localizedName;
- (NSString *)manufacturer;
- (AVCaptureDeviceType)deviceType;
- (NSArray *)formats;
- (AVCaptureDeviceFormat *)activeFormat;
- (void)setActiveFormat:(AVCaptureDeviceFormat *)format;
- (void)setActiveVideoMinFrameDuration:(CMTime)duration;
- (BOOL)lockForConfiguration:(NSError **)error;
- (void)unlockForConfiguration;
@end

@interface AVCaptureDeviceDiscoverySession : NSObject
+ (instancetype)discoverySessionWithDeviceTypes:(NSArray *)deviceTypes mediaType:(AVMediaType)mediaType position:(NSInteger)position;
- (NSArray *)devices;
@end

@interface AVCaptureInput : NSObject
@end

@interface AVCaptureDeviceInput : AVCaptureInput
+ (instancetype)deviceInputWithDevice:(AVCaptureDevice *)device error:(NSError **)error;
@end

@interface AVCaptureOutput : NSObject
@end

@interface AVCaptureConnection : NSObject
@end

@interface AVCaptureVideoDataOutput : AVCaptureOutput
- (void)setVideoSettings:(NSDictionary *)settings;
- (void)setSampleBufferDelegate:(id)delegate queue:(dispatch_queue_t)queue;
- (void)setAlwaysDiscardsLateVideoFrames:(BOOL)discards;
@end

@interface AVCaptureSession : NSObject
- (BOOL)canAddInput:(AVCaptureInput *)input;
- (void)addInput:(AVCaptureInput *)input;
- (BOOL)canAddOutput:(AVCaptureOutput *)output;
- (void)addOutput:(AVCaptureOutput *)output;
- (void)setSessionPreset:(AVCaptureSessionPreset)preset;
- (void)startRunning;
- (void)stopRunning;
@end

@interface AVCaptureVideoPreviewLayer : CALayer
+ (instancetype)layerWithSession:(AVCaptureSession *)session;
- (void)setVideoGravity:(NSString *)gravity;
- (void)setSession:(AVCaptureSession *)session;
@end
