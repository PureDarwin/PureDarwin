// AVFoundation.m - microphones over the HAL, cameras over CoreMediaIO, no voices, and display layers for BGRA frames
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <objc/runtime.h>
#import <Foundation/Foundation.h>
#import <QuartzCore/CALayer.h>
#import <QuartzCore/CATransaction.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreMedia/CMSampleBuffer.h>
#include <dispatch/dispatch.h>
#include <CoreAudio/AudioHardware.h>
#include <CoreMediaIO/PDCMIOCamera.h>
#include <pthread.h>
#include "AVCaptureConvert.h"
#import "AVMetadata.h"
#import "AVMetadataPrivate.h"

typedef NSString *AVMediaType;
typedef NSString *AVCaptureDeviceType;
typedef NSString *AVCaptureSessionPreset;
typedef NSString *AVLayerVideoGravity;

NSString *const AVMediaTypeVideo = @"vide";
NSString *const AVMediaTypeAudio = @"soun";
NSString *const AVMediaTypeMuxed = @"muxx";
NSString *const AVCaptureDeviceTypeBuiltInWideAngleCamera = @"AVCaptureDeviceTypeBuiltInWideAngleCamera";
NSString *const AVCaptureDeviceTypeExternalUnknown = @"AVCaptureDeviceTypeExternalUnknown";
NSString *const AVCaptureDeviceTypeExternal = @"AVCaptureDeviceTypeExternal";
NSString *const AVCaptureDeviceTypeBuiltInMicrophone = @"AVCaptureDeviceTypeBuiltInMicrophone";
NSString *const AVCaptureDeviceTypeMicrophone = @"AVCaptureDeviceTypeMicrophone";
NSString *const AVCaptureDeviceWasConnectedNotification = @"AVCaptureDeviceWasConnectedNotification";
NSString *const AVCaptureDeviceWasDisconnectedNotification = @"AVCaptureDeviceWasDisconnectedNotification";
NSString *const AVCaptureSessionDidStartRunningNotification = @"AVCaptureSessionDidStartRunningNotification";
NSString *const AVCaptureSessionDidStopRunningNotification = @"AVCaptureSessionDidStopRunningNotification";
NSString *const AVCaptureSessionRuntimeErrorNotification = @"AVCaptureSessionRuntimeErrorNotification";
NSString *const AVCaptureSessionWasInterruptedNotification = @"AVCaptureSessionWasInterruptedNotification";
NSString *const AVCaptureSessionInterruptionEndedNotification = @"AVCaptureSessionInterruptionEndedNotification";
NSString *const AVCaptureSessionErrorKey = @"AVCaptureSessionErrorKey";
NSString *const AVCaptureSessionPresetHigh = @"AVCaptureSessionPresetHigh";
NSString *const AVCaptureSessionPresetMedium = @"AVCaptureSessionPresetMedium";
NSString *const AVCaptureSessionPresetLow = @"AVCaptureSessionPresetLow";
NSString *const AVCaptureSessionPreset352x288 = @"AVCaptureSessionPreset352x288";
NSString *const AVCaptureSessionPreset320x240 = @"AVCaptureSessionPreset320x240";
NSString *const AVCaptureSessionPreset640x480 = @"AVCaptureSessionPreset640x480";
NSString *const AVCaptureSessionPreset960x540 = @"AVCaptureSessionPreset960x540";
NSString *const AVCaptureSessionPreset1280x720 = @"AVCaptureSessionPreset1280x720";
NSString *const AVCaptureSessionPreset1920x1080 = @"AVCaptureSessionPreset1920x1080";
NSString *const AVCaptureSessionPresetInputPriority = @"AVCaptureSessionPresetInputPriority";
NSString *const AVLayerVideoGravityResize = @"AVLayerVideoGravityResize";
NSString *const AVLayerVideoGravityResizeAspect = @"AVLayerVideoGravityResizeAspect";
NSString *const AVLayerVideoGravityResizeAspectFill = @"AVLayerVideoGravityResizeAspectFill";
NSString *const AVFoundationErrorDomain = @"AVFoundationErrorDomain";
NSString *const AVSpeechSynthesisVoiceIdentifierAlex = @"com.apple.speech.synthesis.voice.Alex";

enum {
    AVErrorUnknown = -11800,
    AVErrorDeviceNotConnected = -11814,
    AVErrorFileFormatNotRecognized = -11828,
    AVErrorDecoderNotFound = -11833,
    AVErrorNoSourceTrack = -11869,
};

typedef NS_ENUM(NSInteger, AVAuthorizationStatus) {
    AVAuthorizationStatusNotDetermined = 0,
    AVAuthorizationStatusRestricted = 1,
    AVAuthorizationStatusDenied = 2,
    AVAuthorizationStatusAuthorized = 3,
};

static NSError *avError(NSInteger code, NSString *reason)
{
    return [NSError errorWithDomain:AVFoundationErrorDomain code:code
                           userInfo:@{ NSLocalizedFailureReasonErrorKey : reason }];
}

// capture: microphones are the HAL's input devices, there are no cameras
extern OSStatus CMAudioFormatDescriptionCreate(CFAllocatorRef allocator, const AudioStreamBasicDescription *asbd, size_t layoutSize,
                                               const void *layout, size_t magicCookieSize, const void *magicCookie,
                                               CFDictionaryRef extensions, CMAudioFormatDescriptionRef *formatDescriptionOut);

static NSString *halString(AudioObjectID device, UInt32 selector)
{
    AudioObjectPropertyAddress a = { selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    CFStringRef s = NULL;
    UInt32 size = sizeof(s);

    if (AudioObjectGetPropertyData(device, &a, 0, NULL, &size, &s) != noErr || s == NULL)
        return nil;
    return [(NSString *)s autorelease];
}

static BOOL halHasInput(AudioObjectID device)
{
    AudioObjectPropertyAddress a = { kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain };
    UInt32 size = 0;

    return AudioObjectGetPropertyDataSize(device, &a, 0, NULL, &size) == noErr && size > 0;
}

static BOOL halInputFormat(AudioObjectID device, AudioStreamBasicDescription *out)
{
    AudioObjectPropertyAddress a = { kAudioDevicePropertyStreamFormat, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain };
    UInt32 size = sizeof(*out);

    return AudioObjectGetPropertyData(device, &a, 0, NULL, &size, out) == noErr && out->mChannelsPerFrame > 0;
}

// the devices with an input stream, in HAL order
static NSArray *halInputDeviceIDs(void)
{
    AudioObjectPropertyAddress a = { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    UInt32 size = 0;
    NSMutableArray *ids = [NSMutableArray array];

    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size) != noErr || size == 0)
        return ids;
    AudioDeviceID *all = malloc(size);
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, all) == noErr) {
        for (UInt32 i = 0; i < size / sizeof(*all); i++) {
            if (halHasInput(all[i]))
                [ids addObject:@(all[i])];
        }
    }
    free(all);
    return ids;
}

// one frame rate a camera format runs at; UVC lists discrete intervals, each is a range of one rate
@interface AVFrameRateRange : NSObject {
    CMTime _minDuration, _maxDuration;
}
- (instancetype)initWithMinDuration:(CMTime)minDuration maxDuration:(CMTime)maxDuration;
@end

@implementation AVFrameRateRange

- (instancetype)initWithMinDuration:(CMTime)minDuration maxDuration:(CMTime)maxDuration
{
    if ((self = [super init])) {
        _minDuration = minDuration;
        _maxDuration = maxDuration;
    }
    return self;
}

- (Float64)minFrameRate { return 1.0 / CMTimeGetSeconds(_maxDuration); }
- (Float64)maxFrameRate { return 1.0 / CMTimeGetSeconds(_minDuration); }
- (CMTime)minFrameDuration { return _minDuration; }
- (CMTime)maxFrameDuration { return _maxDuration; }

- (NSString *)description
{
    return [NSString stringWithFormat:@"<AVFrameRateRange: %p %.2f - %.2f (%lld / %d - %lld / %d)>", self, [self minFrameRate],
                                      [self maxFrameRate], _minDuration.value, _minDuration.timescale, _maxDuration.value,
                                      _maxDuration.timescale];
}

@end

// a UVC interval in 100 ns units as a frame duration, in the timescale cameras report
static CMTime durationForInterval(uint32_t interval)
{
    return CMTimeMake(interval, 10000000);
}

// one pixel format and frame size of a camera, with the frame rates it runs at
@interface AVCaptureDeviceFormat : NSObject {
    CMVideoFormatDescriptionRef _description;
    NSArray *_ranges;
    NSArray *_intervals;
    uint32_t _uvcFormat, _uvcFrame, _defaultInterval;
}
- (instancetype)initWithCameraFormat:(NSDictionary *)format;
- (uint32_t)uvcFormat;
- (uint32_t)uvcFrame;
- (uint32_t)defaultInterval;
- (CMVideoDimensions)dimensions;
- (uint32_t)pixelFormat;
@end

@implementation AVCaptureDeviceFormat

- (instancetype)initWithCameraFormat:(NSDictionary *)format
{
    if (!(self = [super init]))
        return nil;
    uint32_t pixel = [format[@"Pixel"] unsignedIntValue];
    if (CMVideoFormatDescriptionCreate(NULL, pixel, [format[@"Width"] intValue], [format[@"Height"] intValue], NULL, &_description) != noErr) {
        [self release];
        return nil;
    }
    _uvcFormat = [format[@"Format"] unsignedIntValue];
    _uvcFrame = [format[@"Frame"] unsignedIntValue];
    _defaultInterval = [format[@"Default"] unsignedIntValue];
    // fastest first, as the system lists them
    NSArray *intervals = [format[@"Intervals"] sortedArrayUsingSelector:@selector(compare:)];
    NSMutableArray *ranges = [NSMutableArray array];
    for (NSNumber *n in intervals) {
        CMTime d = durationForInterval([n unsignedIntValue]);
        AVFrameRateRange *r = [[AVFrameRateRange alloc] initWithMinDuration:d maxDuration:d];
        [ranges addObject:r];
        [r release];
    }
    _intervals = [intervals copy];
    _ranges = [ranges copy];
    return self;
}

- (void)dealloc
{
    if (_description)
        CFRelease(_description);
    [_ranges release];
    [_intervals release];
    [super dealloc];
}

- (uint32_t)uvcFormat { return _uvcFormat; }
- (uint32_t)uvcFrame { return _uvcFrame; }
- (uint32_t)defaultInterval { return _defaultInterval; }
- (NSArray *)intervals { return _intervals; }
- (CMVideoDimensions)dimensions { return CMVideoFormatDescriptionGetDimensions(_description); }
- (uint32_t)pixelFormat { return CMFormatDescriptionGetMediaSubType(_description); }
- (AVMediaType)mediaType { return AVMediaTypeVideo; }
- (CMFormatDescriptionRef)formatDescription { return _description; }
- (NSArray *)videoSupportedFrameRateRanges { return _ranges; }
- (CMVideoDimensions)highResolutionStillImageDimensions { return [self dimensions]; }
- (float)videoFieldOfView { return 0; }
- (BOOL)isVideoBinned { return NO; }
- (BOOL)isVideoStabilizationSupported { return NO; }
- (CGFloat)videoMaxZoomFactor { return 1; }
- (CGFloat)videoZoomFactorUpscaleThreshold { return 1; }
- (BOOL)isHighestPhotoQualitySupported { return NO; }
- (NSArray *)supportedColorSpaces { return @[ @0 ]; }

- (NSString *)description
{
    uint32_t p = [self pixelFormat];
    CMVideoDimensions d = [self dimensions];
    NSMutableString *rates = [NSMutableString string];
    Float64 lo = 0, hi = 0;
    for (AVFrameRateRange *r in _ranges) {
        if (lo == 0 || [r minFrameRate] < lo)
            lo = [r minFrameRate];
        if ([r maxFrameRate] > hi)
            hi = [r maxFrameRate];
    }
    if ((int)lo == (int)hi)
        [rates appendFormat:@"%d", (int)(hi + 0.5)];
    else
        [rates appendFormat:@"%d-%d", (int)(lo + 0.5), (int)(hi + 0.5)];
    return [NSString stringWithFormat:@"<AVCaptureDeviceFormat: %p 'vide'/'%c%c%c%c' %4dx%4d, { %@ fps}>", self, (char)(p >> 24),
                                      (char)(p >> 16), (char)(p >> 8), (char)p, d.width, d.height, rates];
}

@end

@interface AVCaptureDevice : NSObject {
    AudioDeviceID _deviceID;
    NSString *_uid, *_name, *_manufacturer, *_model;
    // a camera: its formats and the one in use
    BOOL _video;
    NSArray *_formats;
    AVCaptureDeviceFormat *_activeFormat;
    CMTime _minFrameDuration;
    BOOL _formatChosen;
}
+ (AVCaptureDevice *)deviceForHALDevice:(AudioDeviceID)device;
+ (AVCaptureDevice *)deviceForCamera:(NSDictionary *)camera;
+ (NSArray *)videoDevices;
- (AudioDeviceID)halDevice;
- (BOOL)isCamera;
- (AVCaptureDeviceFormat *)formatForPreset:(NSString *)preset;
- (BOOL)formatChosen;
- (uint32_t)activeInterval;
@end

static NSLock *sDeviceLock;
static NSMutableDictionary *sDeviceCache;
static NSMutableSet *sKnownUIDs;

static void refreshDevices(void);

static OSStatus devicesChanged(AudioObjectID object, UInt32 count, const AudioObjectPropertyAddress *addresses, void *client)
{
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        refreshDevices();
    });
    return noErr;
}

@implementation AVCaptureDevice

+ (void)initialize
{
    if (self != [AVCaptureDevice class])
        return;
    sDeviceLock = [NSLock new];
    sDeviceCache = [NSMutableDictionary new];
    sKnownUIDs = [NSMutableSet new];
    AudioObjectPropertyAddress a = { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    AudioObjectAddPropertyListener(kAudioObjectSystemObject, &a, devicesChanged, NULL);
    for (NSNumber *n in halInputDeviceIDs()) {
        AVCaptureDevice *d = [self deviceForHALDevice:[n unsignedIntValue]];
        if (d)
            [sKnownUIDs addObject:[d uniqueID]];
    }
}

// one object per device so callers can compare them, its HAL id follows a device that comes back under another one
+ (AVCaptureDevice *)deviceForHALDevice:(AudioDeviceID)device
{
    NSString *uid = halString(device, kAudioDevicePropertyDeviceUID);
    if (uid == nil)
        return nil;
    [sDeviceLock lock];
    AVCaptureDevice *d = sDeviceCache[uid];
    if (d == nil) {
        d = [[self alloc] init];
        d->_uid = [uid copy];
        d->_name = [halString(device, kAudioObjectPropertyName) ?: @"" copy];
        d->_manufacturer = [halString(device, kAudioObjectPropertyManufacturer) ?: @"" copy];
        sDeviceCache[uid] = d;
        [d release];
    }
    d->_deviceID = device;
    [sDeviceLock unlock];
    return d;
}

+ (NSArray *)audioDevices
{
    NSMutableArray *list = [NSMutableArray array];

    for (NSNumber *n in halInputDeviceIDs()) {
        AVCaptureDevice *d = [self deviceForHALDevice:[n unsignedIntValue]];
        if (d)
            [list addObject:d];
    }
    return list;
}

// one object per camera, its formats read when it is first seen
+ (AVCaptureDevice *)deviceForCamera:(NSDictionary *)camera
{
    NSString *uid = camera[(NSString *)kPDCMIOCameraUniqueIDKey];
    if (uid == nil)
        return nil;
    [sDeviceLock lock];
    AVCaptureDevice *d = sDeviceCache[uid];
    if (d == nil) {
        d = [[self alloc] init];
        d->_video = YES;
        d->_uid = [uid copy];
        d->_name = [camera[(NSString *)kPDCMIOCameraNameKey] ?: @"USB Camera" copy];
        d->_manufacturer = [camera[(NSString *)kPDCMIOCameraManufacturerKey] ?: @"" copy];
        d->_model = [camera[(NSString *)kPDCMIOCameraModelIDKey] ?: uid copy];
        NSMutableArray *formats = [NSMutableArray array];
        for (NSDictionary *f in camera[(NSString *)kPDCMIOCameraFormatsKey]) {
            AVCaptureDeviceFormat *format = [[AVCaptureDeviceFormat alloc] initWithCameraFormat:f];
            if (format)
                [formats addObject:format];
            [format release];
        }
        d->_formats = [formats copy];
        d->_activeFormat = [[d formatForPreset:@"AVCaptureSessionPresetHigh"] retain];
        d->_minFrameDuration = d->_activeFormat ? durationForInterval([d->_activeFormat defaultInterval]) : kCMTimeInvalid;
        sDeviceCache[uid] = d;
        [d release];
    }
    [sDeviceLock unlock];
    return d;
}

+ (NSArray *)videoDevices
{
    NSMutableArray *list = [NSMutableArray array];
    CFArrayRef cameras = PDCMIOCopyCameras();

    for (NSDictionary *c in (NSArray *)cameras) {
        AVCaptureDevice *d = [self deviceForCamera:c];
        if (d)
            [list addObject:d];
    }
    CFRelease(cameras);
    return list;
}

+ (NSArray *)devices { return [[self videoDevices] arrayByAddingObjectsFromArray:[self audioDevices]]; }

+ (NSArray *)devicesWithMediaType:(AVMediaType)mediaType
{
    if ([mediaType isEqual:AVMediaTypeVideo])
        return [self videoDevices];
    return [mediaType isEqual:AVMediaTypeAudio] ? [self audioDevices] : @[];
}

// the first camera for video; for audio the HAL's default input, or the first input when the default has none
+ (AVCaptureDevice *)defaultDeviceWithMediaType:(AVMediaType)mediaType
{
    if ([mediaType isEqual:AVMediaTypeVideo])
        return [[self videoDevices] firstObject];
    if (![mediaType isEqual:AVMediaTypeAudio])
        return nil;
    AudioObjectPropertyAddress a = { kAudioHardwarePropertyDefaultInputDevice, kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain };
    AudioDeviceID def = kAudioObjectUnknown;
    UInt32 size = sizeof(def);

    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, &def) == noErr && def != kAudioObjectUnknown &&
        halHasInput(def))
        return [self deviceForHALDevice:def];
    return [[self audioDevices] firstObject];
}

+ (AVCaptureDevice *)deviceWithUniqueID:(NSString *)deviceUniqueID
{
    for (AVCaptureDevice *d in [self devices]) {
        if ([[d uniqueID] isEqual:deviceUniqueID])
            return d;
    }
    return nil;
}

// USB cameras are external ones
+ (AVCaptureDevice *)defaultDeviceWithDeviceType:(AVCaptureDeviceType)deviceType mediaType:(AVMediaType)mediaType position:(NSInteger)position
{
    if ([deviceType isEqual:AVCaptureDeviceTypeExternal] || [deviceType isEqual:AVCaptureDeviceTypeExternalUnknown]) {
        if (mediaType == nil || [mediaType isEqual:AVMediaTypeVideo])
            return [[self videoDevices] firstObject];
    }
    if (mediaType != nil && ![mediaType isEqual:AVMediaTypeAudio])
        return nil;
    if (deviceType != nil && ![deviceType isEqual:AVCaptureDeviceTypeMicrophone] && ![deviceType isEqual:AVCaptureDeviceTypeBuiltInMicrophone] &&
        ![deviceType isEqual:AVCaptureDeviceTypeExternal] && ![deviceType isEqual:AVCaptureDeviceTypeExternalUnknown])
        return nil;
    return [self defaultDeviceWithMediaType:AVMediaTypeAudio];
}

// the standard microphone mode, there is no voice isolation to offer
+ (NSInteger)activeMicrophoneMode { return 0; }
+ (NSInteger)preferredMicrophoneMode { return 0; }

// there is no permission prompt: access is granted, there being nothing a prompt would protect
+ (AVAuthorizationStatus)authorizationStatusForMediaType:(AVMediaType)mediaType { return AVAuthorizationStatusAuthorized; }

+ (void)requestAccessForMediaType:(AVMediaType)mediaType completionHandler:(void (^)(BOOL granted))handler
{
    if (handler == nil)
        return;
    void (^copy)(BOOL) = [handler copy];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        copy(YES);
        [copy release];
    });
}

- (void)dealloc
{
    [_uid release];
    [_name release];
    [_manufacturer release];
    [_model release];
    [_formats release];
    [_activeFormat release];
    [super dealloc];
}

- (AudioDeviceID)halDevice { return _deviceID; }
- (BOOL)isCamera { return _video; }
- (NSString *)uniqueID { return _uid; }
- (NSString *)modelID { return _video ? _model : _uid; }
- (NSString *)localizedName { return _name; }
- (NSString *)manufacturer { return _manufacturer; }
- (AVCaptureDeviceType)deviceType { return _video ? AVCaptureDeviceTypeExternal : AVCaptureDeviceTypeMicrophone; }
- (NSInteger)position { return 0; }
- (int32_t)transportType { return _video ? 'usb ' : kAudioDeviceTransportTypeBuiltIn; }
- (BOOL)hasMediaType:(AVMediaType)mediaType { return [mediaType isEqual:_video ? AVMediaTypeVideo : AVMediaTypeAudio]; }

- (BOOL)isConnected
{
    if (!_video)
        return halHasInput(_deviceID);
    for (AVCaptureDevice *d in [AVCaptureDevice videoDevices])
        if (d == self)
            return YES;
    return NO;
}

- (BOOL)isSuspended { return NO; }
- (BOOL)isInUseByAnotherApplication { return NO; }
- (NSArray *)formats { return _video ? _formats : @[]; }
- (id)activeFormat { return _video ? _activeFormat : nil; }
- (BOOL)formatChosen { return _formatChosen; }

- (void)setActiveFormat:(AVCaptureDeviceFormat *)format
{
    if (!_video || ![_formats containsObject:format])
        [NSException raise:NSInvalidArgumentException format:@"-[AVCaptureDevice setActiveFormat:] the format is not one of the device's"];
    @synchronized(self) {
        [_activeFormat autorelease];
        _activeFormat = [format retain];
        _minFrameDuration = durationForInterval([format defaultInterval]);
        _formatChosen = YES;
    }
}

- (CMTime)activeVideoMinFrameDuration { return _video ? _minFrameDuration : kCMTimeInvalid; }
- (CMTime)activeVideoMaxFrameDuration { return [self activeVideoMinFrameDuration]; }

// a duration the active format has, kCMTimeInvalid puts back its default
- (void)setActiveVideoMinFrameDuration:(CMTime)duration
{
    if (!_video)
        return;
    @synchronized(self) {
        if (!CMTIME_IS_VALID(duration)) {
            _minFrameDuration = durationForInterval([_activeFormat defaultInterval]);
            return;
        }
        for (NSNumber *n in [_activeFormat intervals]) {
            if (CMTimeCompare(durationForInterval([n unsignedIntValue]), duration) == 0) {
                _minFrameDuration = duration;
                _formatChosen = YES;
                return;
            }
        }
    }
    [NSException raise:NSInvalidArgumentException format:@"-[AVCaptureDevice setActiveVideoMinFrameDuration:] the active format does not run at that rate"];
}

- (void)setActiveVideoMaxFrameDuration:(CMTime)duration { [self setActiveVideoMinFrameDuration:duration]; }

- (uint32_t)activeInterval
{
    @synchronized(self) {
        return CMTIME_IS_VALID(_minFrameDuration) ? (uint32_t)(CMTimeGetSeconds(_minFrameDuration) * 10000000.0 + 0.5) : 0;
    }
}

static int presetSize(NSString *preset, int32_t *w, int32_t *h)
{
    static const struct { const char *name; int32_t w, h; } sizes[] = {
        { "AVCaptureSessionPreset320x240", 320, 240 }, { "AVCaptureSessionPreset352x288", 352, 288 },
        { "AVCaptureSessionPreset640x480", 640, 480 }, { "AVCaptureSessionPreset960x540", 960, 540 },
        { "AVCaptureSessionPreset1280x720", 1280, 720 }, { "AVCaptureSessionPreset1920x1080", 1920, 1080 },
        { "AVCaptureSessionPreset3840x2160", 3840, 2160 },
    };
    for (size_t k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
        if ([preset isEqualToString:@(sizes[k].name)]) {
            *w = sizes[k].w;
            *h = sizes[k].h;
            return 1;
        }
    }
    return 0;
}

// a preset's format: High the largest frame, Medium the largest up to 640 wide, Low the smallest, and the sized
// presets that size. among equal sizes the faster, then the uncompressed one
- (AVCaptureDeviceFormat *)formatForPreset:(NSString *)preset
{
    AVCaptureDeviceFormat *best = nil;
    int32_t pw = 0, ph = 0;
    int sized = presetSize(preset, &pw, &ph);
    BOOL low = [preset isEqualToString:AVCaptureSessionPresetLow], medium = [preset isEqualToString:AVCaptureSessionPresetMedium];

    for (AVCaptureDeviceFormat *f in _formats) {
        CMVideoDimensions d = [f dimensions];
        if (sized && (d.width != pw || d.height != ph))
            continue;
        if (medium && d.width > 640)
            continue;
        if (best == nil) {
            best = f;
            continue;
        }
        CMVideoDimensions b = [best dimensions];
        int64_t area = (int64_t)d.width * d.height, barea = (int64_t)b.width * b.height;
        if (area != barea) {
            if (low ? area < barea : area > barea)
                best = f;
            continue;
        }
        Float64 fr = [[[f videoSupportedFrameRateRanges] firstObject] maxFrameRate];
        Float64 br = [[[best videoSupportedFrameRateRanges] firstObject] maxFrameRate];
        if (fr > br + 0.5 || (fr > br - 0.5 && [best pixelFormat] == 'dmb1' && [f pixelFormat] != 'dmb1'))
            best = f;
    }
    if (best == nil && medium)
        return [self formatForPreset:AVCaptureSessionPresetLow];
    return best;
}

- (BOOL)supportsAVCaptureSessionPreset:(AVCaptureSessionPreset)preset
{
    if (!_video)
        return NO;
    if ([preset isEqualToString:AVCaptureSessionPresetInputPriority])
        return YES;
    return [self formatForPreset:preset] != nil;
}

- (BOOL)lockForConfiguration:(NSError **)outError { return YES; }
- (void)unlockForConfiguration { }

- (NSString *)description
{
    return [NSString stringWithFormat:@"<AVCaptureDevice: %p [%@][%@]>", self, _name, _uid];
}

@end

// a device that appeared or went away since the last look is announced the way macOS does, by its object
static void refreshDevices(void)
{
    NSMutableDictionary *now = [NSMutableDictionary dictionary];
    for (NSNumber *n in halInputDeviceIDs()) {
        AVCaptureDevice *d = [AVCaptureDevice deviceForHALDevice:[n unsignedIntValue]];
        if (d)
            now[[d uniqueID]] = d;
    }
    NSMutableArray *added = [NSMutableArray array], *gone = [NSMutableArray array];
    [sDeviceLock lock];
    for (NSString *uid in now) {
        if (![sKnownUIDs containsObject:uid])
            [added addObject:now[uid]];
    }
    for (NSString *uid in sKnownUIDs) {
        if (now[uid] == nil && sDeviceCache[uid])
            [gone addObject:sDeviceCache[uid]];
    }
    [sKnownUIDs removeAllObjects];
    [sKnownUIDs addObjectsFromArray:[now allKeys]];
    [gone retain];
    for (AVCaptureDevice *d in gone)
        [sDeviceCache removeObjectForKey:[d uniqueID]];
    [sDeviceLock unlock];
    for (AVCaptureDevice *d in added)
        [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureDeviceWasConnectedNotification object:d];
    for (AVCaptureDevice *d in gone)
        [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureDeviceWasDisconnectedNotification object:d];
    [gone release];
}

@interface AVCaptureDeviceDiscoverySession : NSObject {
    NSArray *_types;
    NSString *_mediaType;
}
@end

@implementation AVCaptureDeviceDiscoverySession

+ (instancetype)discoverySessionWithDeviceTypes:(NSArray *)deviceTypes mediaType:(AVMediaType)mediaType position:(NSInteger)position
{
    AVCaptureDeviceDiscoverySession *s = [[[self alloc] init] autorelease];
    s->_types = [deviceTypes copy];
    s->_mediaType = [mediaType copy];
    return s;
}

- (void)dealloc
{
    [_types release];
    [_mediaType release];
    [super dealloc];
}

// cameras are external devices, an external device may be a microphone too
- (NSArray *)devices
{
    NSMutableArray *list = [NSMutableArray array];
    BOOL external = [_types containsObject:AVCaptureDeviceTypeExternal] || [_types containsObject:AVCaptureDeviceTypeExternalUnknown];

    if (external && (_mediaType == nil || [_mediaType isEqual:AVMediaTypeVideo]))
        [list addObjectsFromArray:[AVCaptureDevice videoDevices]];
    if (_mediaType != nil && ![_mediaType isEqual:AVMediaTypeAudio])
        return list;
    for (NSString *t in _types) {
        if ([t isEqual:AVCaptureDeviceTypeBuiltInMicrophone] || [t isEqual:AVCaptureDeviceTypeMicrophone] ||
            [t isEqual:AVCaptureDeviceTypeExternal] || [t isEqual:AVCaptureDeviceTypeExternalUnknown]) {
            [list addObjectsFromArray:[AVCaptureDevice audioDevices]];
            break;
        }
    }
    return list;
}

- (NSArray *)supportedMultiCamDeviceSets { return @[]; }

@end

@interface AVCaptureInput : NSObject
@end

@implementation AVCaptureInput
- (NSArray *)ports { return @[]; }
@end

@interface AVCaptureDeviceInput : AVCaptureInput {
    AVCaptureDevice *_device;
}
@end

@implementation AVCaptureDeviceInput

+ (instancetype)deviceInputWithDevice:(AVCaptureDevice *)device error:(NSError **)outError
{
    return [[[self alloc] initWithDevice:device error:outError] autorelease];
}

- (instancetype)initWithDevice:(AVCaptureDevice *)device error:(NSError **)outError
{
    if (device == nil || (![device hasMediaType:AVMediaTypeAudio] && ![device hasMediaType:AVMediaTypeVideo])) {
        [self release];
        if (outError)
            *outError = avError(AVErrorDeviceNotConnected, @"There are no capture devices.");
        return nil;
    }
    if ((self = [super init]))
        _device = [device retain];
    return self;
}

- (void)dealloc
{
    [_device release];
    [super dealloc];
}

- (AVCaptureDevice *)device { return _device; }

@end

@interface AVCaptureOutput : NSObject
@end

@implementation AVCaptureOutput
- (NSArray *)connections { return @[]; }
- (id)connectionWithMediaType:(AVMediaType)mediaType { return nil; }
@end

@interface AVCaptureConnection : NSObject {
    AVCaptureOutput *_output;
    BOOL _enabled;
}
- (instancetype)initWithOutput:(AVCaptureOutput *)output;
@end

@implementation AVCaptureConnection

- (instancetype)initWithOutput:(AVCaptureOutput *)output
{
    if ((self = [super init])) {
        _output = output;
        _enabled = YES;
    }
    return self;
}

- (AVCaptureOutput *)output { return _output; }
- (BOOL)isEnabled { return _enabled; }
- (void)setEnabled:(BOOL)enabled { _enabled = enabled; }
- (BOOL)isActive { return _enabled; }
- (NSArray *)inputPorts { return @[]; }
- (NSArray *)audioChannels { return @[]; }

@end

// PCM from a microphone, as sample buffers on the delegate's queue
@interface AVCaptureAudioDataOutput : AVCaptureOutput {
    NSDictionary *_audioSettings;
    id _delegate;
    dispatch_queue_t _queue;
    AVCaptureConnection *_connection;
}
- (void)deliverSampleBuffer:(CMSampleBufferRef)buffer;
@end

@implementation AVCaptureAudioDataOutput

- (instancetype)init
{
    if ((self = [super init]))
        _connection = [[AVCaptureConnection alloc] initWithOutput:self];
    return self;
}

- (void)dealloc
{
    [_audioSettings release];
    [_connection release];
    if (_queue)
        dispatch_release(_queue);
    [super dealloc];
}

- (NSArray *)connections { return @[ _connection ]; }
- (id)connectionWithMediaType:(AVMediaType)mediaType { return [mediaType isEqual:AVMediaTypeAudio] ? _connection : nil; }

- (NSDictionary *)audioSettings { return _audioSettings; }
- (void)setAudioSettings:(NSDictionary *)settings
{
    [_audioSettings autorelease];
    _audioSettings = [settings copy];
}

- (id)sampleBufferDelegate { return _delegate; }
- (dispatch_queue_t)sampleBufferCallbackQueue { return _queue; }
- (void)setSampleBufferDelegate:(id)delegate queue:(dispatch_queue_t)queue
{
    if (queue)
        dispatch_retain(queue);
    @synchronized(self) {
        _delegate = delegate;
        dispatch_queue_t old = _queue;
        _queue = queue;
        if (old)
            dispatch_release(old);
    }
}

- (void)deliverSampleBuffer:(CMSampleBufferRef)buffer
{
    id delegate;
    dispatch_queue_t queue;

    @synchronized(self) {
        delegate = [_delegate retain];
        queue = _queue;
        if (queue)
            dispatch_retain(queue);
    }
    if (delegate == nil || queue == NULL || ![_connection isEnabled]) {
        [delegate release];
        if (queue)
            dispatch_release(queue);
        return;
    }
    CFRetain(buffer);
    [self retain];
    dispatch_async(queue, ^{
        if ([delegate respondsToSelector:@selector(captureOutput:didOutputSampleBuffer:fromConnection:)])
            [delegate captureOutput:self didOutputSampleBuffer:buffer fromConnection:_connection];
        CFRelease(buffer);
        [delegate release];
        [self release];
    });
    dispatch_release(queue);
}

@end

@interface NSObject (AVCaptureAudioDataOutputSampleBufferDelegate)
- (void)captureOutput:(AVCaptureOutput *)output didOutputSampleBuffer:(CMSampleBufferRef)buffer fromConnection:(AVCaptureConnection *)connection;
@end

// one started IOProc on a microphone, handing each buffer of captured frames to the session's audio outputs
@interface PDAudioTap : NSObject {
    AudioDeviceID _device;
    AudioDeviceIOProcID _proc;
    NSArray *_outputs;
    AudioStreamBasicDescription _format;
    CMAudioFormatDescriptionRef _description;
    BOOL _started;
}
- (instancetype)initWithDevice:(AudioDeviceID)device outputs:(NSArray *)outputs;
- (OSStatus)start;
- (void)stop;
- (void)deliver:(const AudioBufferList *)input time:(const AudioTimeStamp *)time;
@end

static OSStatus tapProc(AudioObjectID device, const AudioTimeStamp *now, const AudioBufferList *input,
                        const AudioTimeStamp *inputTime, AudioBufferList *output, const AudioTimeStamp *outputTime, void *client)
{
    [(PDAudioTap *)client deliver:input time:inputTime];
    return noErr;
}

@implementation PDAudioTap

- (instancetype)initWithDevice:(AudioDeviceID)device outputs:(NSArray *)outputs
{
    if ((self = [super init])) {
        _device = device;
        _outputs = [outputs copy];
    }
    return self;
}

- (void)dealloc
{
    [self stop];
    [_outputs release];
    if (_description)
        CFRelease(_description);
    [super dealloc];
}

// the device's own format, as its input stream reports it
- (OSStatus)start
{
    if (_started)
        return noErr;
    if (!halInputFormat(_device, &_format))
        return kAudioHardwareBadDeviceError;
    if (_description == NULL &&
        CMAudioFormatDescriptionCreate(NULL, &_format, 0, NULL, 0, NULL, NULL, &_description) != noErr)
        return kAudioHardwareUnspecifiedError;
    OSStatus err = AudioDeviceCreateIOProcID(_device, tapProc, self, &_proc);
    if (err != noErr)
        return err;
    err = AudioDeviceStart(_device, _proc);
    if (err != noErr) {
        AudioDeviceDestroyIOProcID(_device, _proc);
        _proc = NULL;
        return err;
    }
    _started = YES;
    return noErr;
}

- (void)stop
{
    if (!_started)
        return;
    _started = NO;
    AudioDeviceStop(_device, _proc);
    AudioDeviceDestroyIOProcID(_device, _proc);
    _proc = NULL;
}

- (void)deliver:(const AudioBufferList *)input time:(const AudioTimeStamp *)time
{
    if (input == NULL || input->mNumberBuffers == 0 || input->mBuffers[0].mDataByteSize == 0 || _format.mBytesPerFrame == 0)
        return;
    const AudioBuffer *b = &input->mBuffers[0];
    CMItemCount frames = b->mDataByteSize / _format.mBytesPerFrame;
    size_t bytes = (size_t)frames * _format.mBytesPerFrame;
    CMBlockBufferRef block = NULL;

    if (CMBlockBufferCreateWithMemoryBlock(NULL, NULL, bytes, NULL, NULL, 0, bytes, 0, &block) != noErr)
        return;
    char *data = NULL;
    CMBlockBufferGetDataPointer(block, 0, NULL, NULL, &data);
    memcpy(data, b->mData, bytes);

    CMTime start = time && time->mHostTime ? CMClockMakeHostTimeFromSystemUnits(time->mHostTime) : CMClockGetTime(CMClockGetHostTimeClock());
    CMSampleTimingInfo timing = { CMTimeMake(1, (int32_t)_format.mSampleRate), start, kCMTimeInvalid };
    size_t size = _format.mBytesPerFrame;
    CMSampleBufferRef sb = NULL;

    if (CMSampleBufferCreate(NULL, block, true, NULL, NULL, _description, frames, 1, &timing, 1, &size, &sb) == noErr) {
        for (AVCaptureAudioDataOutput *o in _outputs)
            [o deliverSampleBuffer:sb];
        CFRelease(sb);
    }
    CFRelease(block);
}

@end

// the still camera from before AVCapturePhotoOutput, it takes no pictures
@interface AVCaptureStillImageOutput : AVCaptureOutput {
    NSDictionary *_outputSettings;
}
@end

@implementation AVCaptureStillImageOutput

- (void)dealloc
{
    [_outputSettings release];
    [super dealloc];
}

- (NSDictionary *)outputSettings { return _outputSettings; }
- (void)setOutputSettings:(NSDictionary *)settings
{
    [_outputSettings autorelease];
    _outputSettings = [settings copy];
}

- (NSArray *)connections { return @[]; }
- (id)connectionWithMediaType:(AVMediaType)mediaType { return nil; }
- (BOOL)isCapturingStillImage { return NO; }

- (void)captureStillImageAsynchronouslyFromConnection:(AVCaptureConnection *)connection
                                    completionHandler:(void (^)(CMSampleBufferRef, NSError *))handler
{
    if (handler)
        handler(NULL, [NSError errorWithDomain:NSOSStatusErrorDomain code:-50 userInfo:nil]);
}

@end

// camera frames as pixel buffers on the delegate's queue, in the format its settings ask for or the camera's own
@interface AVCaptureVideoDataOutput : AVCaptureOutput {
    NSDictionary *_videoSettings;
    id _delegate;
    dispatch_queue_t _queue;
    BOOL _discards;
    AVCaptureConnection *_connection;
    int32_t _pending;
}
- (OSType)pixelFormatForCamera:(uint32_t)cameraPixel;
- (void)deliverSampleBuffer:(CMSampleBufferRef)buffer;
@end

@interface NSObject (AVCaptureVideoDataOutputSampleBufferDelegate)
- (void)captureOutput:(AVCaptureOutput *)output didDropSampleBuffer:(CMSampleBufferRef)buffer fromConnection:(AVCaptureConnection *)connection;
@end

@implementation AVCaptureVideoDataOutput

- (instancetype)init
{
    if ((self = [super init])) {
        _discards = YES;
        _connection = [[AVCaptureConnection alloc] initWithOutput:self];
    }
    return self;
}

- (void)dealloc
{
    [_videoSettings release];
    [_connection release];
    if (_queue)
        dispatch_release(_queue);
    [super dealloc];
}

- (NSArray *)connections { return @[ _connection ]; }
- (id)connectionWithMediaType:(AVMediaType)mediaType { return [mediaType isEqual:AVMediaTypeVideo] ? _connection : nil; }

- (NSDictionary *)videoSettings { return _videoSettings; }
- (void)setVideoSettings:(NSDictionary *)settings
{
    NSNumber *format = settings[(NSString *)kCVPixelBufferPixelFormatTypeKey];
    if (format && ![[self availableVideoCVPixelFormatTypes] containsObject:format])
        [NSException raise:NSInvalidArgumentException format:@"-[AVCaptureVideoDataOutput setVideoSettings:] unsupported pixel format"];
    @synchronized(self) {
        [_videoSettings autorelease];
        _videoSettings = [settings copy];
    }
}

- (id)sampleBufferDelegate { return _delegate; }
- (dispatch_queue_t)sampleBufferCallbackQueue { return _queue; }
- (void)setSampleBufferDelegate:(id)delegate queue:(dispatch_queue_t)queue
{
    if (queue)
        dispatch_retain(queue);
    @synchronized(self) {
        _delegate = delegate;
        dispatch_queue_t old = _queue;
        _queue = queue;
        if (old)
            dispatch_release(old);
    }
}

- (BOOL)alwaysDiscardsLateVideoFrames { return _discards; }
- (void)setAlwaysDiscardsLateVideoFrames:(BOOL)discards { _discards = discards; }

- (NSArray *)availableVideoCVPixelFormatTypes
{
    return @[ @(kCVPixelFormatType_422YpCbCr8), @(kCVPixelFormatType_422YpCbCr8_yuvs), @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
              @(kCVPixelFormatType_420YpCbCr8BiPlanarFullRange), @(kCVPixelFormatType_32ARGB), @(kCVPixelFormatType_32BGRA) ];
}

- (NSArray *)availableVideoCodecTypes { return @[]; }

// the asked-for format, else the camera's own uncompressed one, else '2vuy'
- (OSType)pixelFormatForCamera:(uint32_t)cameraPixel
{
    NSNumber *format;
    @synchronized(self) {
        format = [[_videoSettings[(NSString *)kCVPixelBufferPixelFormatTypeKey] retain] autorelease];
    }
    if (format)
        return [format unsignedIntValue];
    if (cameraPixel == 'yuvs' || cameraPixel == '2vuy' || cameraPixel == '420v')
        return cameraPixel;
    return kCVPixelFormatType_422YpCbCr8;
}

// one frame waits for a busy delegate when late frames are discarded, the others are reported dropped
- (void)deliverSampleBuffer:(CMSampleBufferRef)buffer
{
    id delegate;
    dispatch_queue_t queue;

    @synchronized(self) {
        delegate = [_delegate retain];
        queue = _queue;
        if (queue)
            dispatch_retain(queue);
    }
    if (delegate == nil || queue == NULL || ![_connection isEnabled]) {
        [delegate release];
        if (queue)
            dispatch_release(queue);
        return;
    }
    BOOL drop = _discards && !__sync_bool_compare_and_swap(&_pending, 0, 1);
    if (!_discards)
        __sync_fetch_and_add(&_pending, 1);
    CFRetain(buffer);
    [self retain];
    dispatch_async(queue, ^{
        if (drop) {
            if ([delegate respondsToSelector:@selector(captureOutput:didDropSampleBuffer:fromConnection:)])
                [delegate captureOutput:self didDropSampleBuffer:buffer fromConnection:_connection];
        } else {
            if ([delegate respondsToSelector:@selector(captureOutput:didOutputSampleBuffer:fromConnection:)])
                [delegate captureOutput:self didOutputSampleBuffer:buffer fromConnection:_connection];
            __sync_fetch_and_sub(&_pending, 1);
        }
        CFRelease(buffer);
        [delegate release];
        [self release];
    });
    dispatch_release(queue);
}

@end

// something that shows a session's frames, a preview layer
@protocol PDCaptureFrameSink
- (void)showCapturedPixelBuffer:(CVPixelBufferRef)pixels;
@end

// one started camera: a thread takes each frame from CoreMediaIO, converts it once per pixel format the
// outputs want, and hands it on as a sample buffer
@interface PDVideoTap : NSObject {
    AVCaptureDevice *_device;
    NSArray *_outputs;
    NSArray *_sinks;
    PDCMIOStreamRef _stream;
    PDCMIOStreamInfo _info;
    pthread_t _thread;
    volatile BOOL _stop;
    BOOL _started;
}
- (instancetype)initWithDevice:(AVCaptureDevice *)device format:(AVCaptureDeviceFormat *)format outputs:(NSArray *)outputs sinks:(NSArray *)sinks;
- (BOOL)start;
- (void)stop;
@end

static void *videoTapThread(void *arg);

@implementation PDVideoTap {
    AVCaptureDeviceFormat *_format;
}

- (instancetype)initWithDevice:(AVCaptureDevice *)device format:(AVCaptureDeviceFormat *)format outputs:(NSArray *)outputs sinks:(NSArray *)sinks
{
    if ((self = [super init])) {
        _device = [device retain];
        _format = [format retain];
        _outputs = [outputs copy];
        _sinks = [sinks copy];
    }
    return self;
}

- (void)dealloc
{
    [self stop];
    [_device release];
    [_format release];
    [_outputs release];
    [_sinks release];
    [super dealloc];
}

- (BOOL)start
{
    if (_started)
        return YES;
    uint32_t interval = [_device activeFormat] == _format ? [_device activeInterval] : [_format defaultInterval];
    _stream = PDCMIOStreamOpen((CFStringRef)[_device uniqueID], [_format uvcFormat], [_format uvcFrame], interval, &_info);
    if (_stream == NULL)
        return NO;
    _stop = NO;
    if (pthread_create(&_thread, NULL, videoTapThread, self) != 0) {
        PDCMIOStreamClose(_stream);
        _stream = NULL;
        return NO;
    }
    _started = YES;
    return YES;
}

- (void)stop
{
    if (!_started)
        return;
    _stop = YES;
    pthread_join(_thread, NULL);
    PDCMIOStreamClose(_stream);
    _stream = NULL;
    _started = NO;
}

- (void)run
{
    CMTime duration = durationForInterval(_info.interval);

    while (!_stop) {
        const void *data;
        size_t length;
        uint64_t host, seq;
        int r = PDCMIOStreamNextFrame(_stream, 250, &data, &length, &host, &seq);
        if (r != 0) {
            // a timeout only means no frame yet, anything else is the camera going away
            if (r == (int)0xe00002d6)
                continue;
            break;
        }
        NSAutoreleasePool *pool = [NSAutoreleasePool new];
        NSMutableDictionary *converted = [NSMutableDictionary dictionary];
        CMSampleTimingInfo timing = { duration, CMClockMakeHostTimeFromSystemUnits(host), kCMTimeInvalid };
        for (AVCaptureVideoDataOutput *o in _outputs) {
            OSType want = [o pixelFormatForCamera:_info.pixel];
            id sb = converted[@(want)];
            if (sb == nil) {
                CVPixelBufferRef pixels = AVCaptureCreatePixelBuffer(data, length, _info.pixel, _info.width, _info.height, want);
                CMVideoFormatDescriptionRef desc = NULL;
                CMSampleBufferRef buffer = NULL;
                if (pixels && CMVideoFormatDescriptionCreateForImageBuffer(NULL, pixels, &desc) == noErr &&
                    CMSampleBufferCreateReadyWithImageBuffer(NULL, pixels, desc, &timing, &buffer) == noErr)
                    sb = [(id)buffer autorelease];
                if (desc)
                    CFRelease(desc);
                if (pixels)
                    CVPixelBufferRelease(pixels);
                converted[@(want)] = sb ?: (id)[NSNull null];
            }
            if (sb && sb != (id)[NSNull null])
                [o deliverSampleBuffer:(CMSampleBufferRef)sb];
        }
        if ([_sinks count]) {
            CVPixelBufferRef pixels = AVCaptureCreatePixelBuffer(data, length, _info.pixel, _info.width, _info.height, kCVPixelFormatType_32BGRA);
            if (pixels) {
                for (id<PDCaptureFrameSink> sink in _sinks)
                    [sink showCapturedPixelBuffer:pixels];
                CVPixelBufferRelease(pixels);
            }
        }
        [pool release];
    }
}

@end

static void *videoTapThread(void *arg)
{
    NSAutoreleasePool *pool = [NSAutoreleasePool new];
    [(PDVideoTap *)arg run];
    [pool release];
    return NULL;
}

@interface AVCaptureSession : NSObject {
    NSMutableArray *_inputs, *_outputs;
    NSMutableArray *_taps;
    NSMutableArray *_videoTaps;
    NSMutableArray *_sinks;   // NSValues of the layers, which take themselves out as they go
    NSString *_preset;
    BOOL _running;
}
@end

@implementation AVCaptureSession

- (instancetype)init
{
    if ((self = [super init])) {
        _inputs = [NSMutableArray new];
        _outputs = [NSMutableArray new];
        _taps = [NSMutableArray new];
        _videoTaps = [NSMutableArray new];
        _sinks = [NSMutableArray new];
        _preset = [@"AVCaptureSessionPresetHigh" retain];
    }
    return self;
}

- (void)dealloc
{
    [self stopTaps];
    [_inputs release];
    [_outputs release];
    [_taps release];
    [_videoTaps release];
    [_sinks release];
    [_preset release];
    [super dealloc];
}

- (NSArray *)inputs { return [[_inputs copy] autorelease]; }
- (NSArray *)outputs { return [[_outputs copy] autorelease]; }

- (BOOL)canAddInput:(AVCaptureInput *)input
{
    return [input isKindOfClass:[AVCaptureDeviceInput class]] && [(AVCaptureDeviceInput *)input device] != nil &&
           ![_inputs containsObject:input];
}

- (void)addInput:(AVCaptureInput *)input
{
    if (![self canAddInput:input])
        [NSException raise:NSInvalidArgumentException format:@"-[AVCaptureSession addInput:] cannot add this input"];
    [_inputs addObject:input];
    [self restartTaps];
}

- (void)removeInput:(AVCaptureInput *)input
{
    [_inputs removeObject:input];
    [self restartTaps];
}

- (BOOL)canAddOutput:(AVCaptureOutput *)output { return output != nil && ![_outputs containsObject:output]; }
- (void)addOutput:(AVCaptureOutput *)output
{
    if ([self canAddOutput:output]) {
        [_outputs addObject:output];
        [self restartTaps];
    }
}

- (void)removeOutput:(AVCaptureOutput *)output
{
    [_outputs removeObject:output];
    [self restartTaps];
}

// a camera's preset must have a format, a session without cameras takes any
- (BOOL)canSetSessionPreset:(AVCaptureSessionPreset)preset
{
    if (preset == nil)
        return NO;
    for (AVCaptureDeviceInput *input in _inputs)
        if ([[input device] isCamera] && ![[input device] supportsAVCaptureSessionPreset:preset])
            return NO;
    return YES;
}

- (AVCaptureSessionPreset)sessionPreset { return _preset; }
- (void)setSessionPreset:(AVCaptureSessionPreset)preset
{
    if (![self canSetSessionPreset:preset])
        [NSException raise:NSInvalidArgumentException format:@"-[AVCaptureSession setSessionPreset:] %@ is not supported", preset];
    [_preset autorelease];
    _preset = [preset copy];
    [self restartTaps];
}

- (void)addFrameSink:(id)sink
{
    @synchronized(self) {
        [_sinks addObject:[NSValue valueWithNonretainedObject:sink]];
    }
    [self restartTaps];
}

- (void)removeFrameSink:(id)sink
{
    @synchronized(self) {
        [_sinks removeObject:[NSValue valueWithNonretainedObject:sink]];
    }
    [self restartTaps];
}

- (void)beginConfiguration { }
- (void)commitConfiguration { }
- (CMClockRef)synchronizationClock { return CMClockGetHostTimeClock(); }
- (BOOL)isRunning { return _running; }
- (BOOL)isInterrupted { return NO; }

- (void)stopTaps
{
    for (PDAudioTap *t in _taps)
        [t stop];
    [_taps removeAllObjects];
    for (PDVideoTap *t in _videoTaps)
        [t stop];
    [_videoTaps removeAllObjects];
}

// a camera runs the format chosen on it, or the session preset's, while an output or a preview wants its frames
- (void)startVideoTaps
{
    NSMutableArray *video = [NSMutableArray array];
    NSArray *sinks;

    for (AVCaptureOutput *o in _outputs)
        if ([o isKindOfClass:[AVCaptureVideoDataOutput class]])
            [video addObject:o];
    @synchronized(self) {
        NSMutableArray *list = [NSMutableArray array];
        for (NSValue *v in _sinks)
            [list addObject:[v nonretainedObjectValue]];
        sinks = [list retain];
    }
    for (AVCaptureDeviceInput *input in _inputs) {
        AVCaptureDevice *device = [input device];
        if (![device isCamera] || ([video count] == 0 && [sinks count] == 0))
            continue;
        AVCaptureDeviceFormat *format = [device formatChosen] || [_preset isEqualToString:AVCaptureSessionPresetInputPriority]
                                            ? [device activeFormat] : [device formatForPreset:_preset];
        if (format == nil)
            format = [device activeFormat];
        PDVideoTap *t = [[PDVideoTap alloc] initWithDevice:device format:format outputs:video sinks:sinks];
        if ([t start]) {
            [_videoTaps addObject:t];
        } else {
            NSError *e = avError(AVErrorDeviceNotConnected, @"The camera could not be started.");
            [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureSessionRuntimeErrorNotification object:self
                                                              userInfo:@{ AVCaptureSessionErrorKey : e }];
        }
        [t release];
    }
    [sinks release];
}

// an IOProc per microphone input while there is an audio output to take its frames
- (void)startTaps
{
    NSMutableArray *audio = [NSMutableArray array];

    for (AVCaptureOutput *o in _outputs) {
        if ([o isKindOfClass:[AVCaptureAudioDataOutput class]])
            [audio addObject:o];
    }
    [self startVideoTaps];
    if ([audio count] == 0)
        return;
    for (AVCaptureDeviceInput *input in _inputs) {
        if ([[input device] isCamera])
            continue;
        PDAudioTap *t = [[PDAudioTap alloc] initWithDevice:[[input device] halDevice] outputs:audio];
        OSStatus err = [t start];
        if (err == noErr) {
            [_taps addObject:t];
        } else {
            NSError *e = avError(AVErrorDeviceNotConnected, [NSString stringWithFormat:@"The microphone could not be started (%d).", (int)err]);
            [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureSessionRuntimeErrorNotification object:self
                                                              userInfo:@{ AVCaptureSessionErrorKey : e }];
        }
        [t release];
    }
}

- (void)restartTaps
{
    if (!_running)
        return;
    [self stopTaps];
    [self startTaps];
}

- (void)startRunning
{
    if (_running)
        return;
    _running = YES;
    [self startTaps];
    [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureSessionDidStartRunningNotification object:self];
}

- (void)stopRunning
{
    if (!_running)
        return;
    _running = NO;
    [self stopTaps];
    [[NSNotificationCenter defaultCenter] postNotificationName:AVCaptureSessionDidStopRunningNotification object:self];
}

@end

// speech: there is no synthesizer engine, so no voices and nothing is ever spoken
@interface AVSpeechSynthesisVoice : NSObject
@end

@implementation AVSpeechSynthesisVoice
+ (NSArray *)speechVoices { return @[]; }
+ (NSString *)currentLanguageCode { return [[NSLocale currentLocale] localeIdentifier]; }
+ (instancetype)voiceWithLanguage:(NSString *)languageCode { return nil; }
+ (instancetype)voiceWithIdentifier:(NSString *)identifier { return nil; }
- (NSString *)identifier { return nil; }
- (NSString *)name { return nil; }
- (NSString *)language { return nil; }
- (NSInteger)quality { return 0; }
- (NSInteger)gender { return 0; }
- (NSUInteger)voiceTraits { return 0; }
@end

const float AVSpeechUtteranceMinimumSpeechRate = 0.0f;
const float AVSpeechUtteranceDefaultSpeechRate = 0.5f;
const float AVSpeechUtteranceMaximumSpeechRate = 1.0f;

@interface AVSpeechUtterance : NSObject {
    NSString *_string;
    AVSpeechSynthesisVoice *_voice;
    float _rate, _pitch, _volume;
}
@end

@implementation AVSpeechUtterance

+ (instancetype)speechUtteranceWithString:(NSString *)string { return [[[self alloc] initWithString:string] autorelease]; }

- (instancetype)initWithString:(NSString *)string
{
    if ((self = [super init])) {
        _string = [string copy];
        _rate = AVSpeechUtteranceDefaultSpeechRate;
        _pitch = 1.0f;
        _volume = 1.0f;
    }
    return self;
}

- (void)dealloc
{
    [_string release];
    [_voice release];
    [super dealloc];
}

- (NSString *)speechString { return _string; }
- (AVSpeechSynthesisVoice *)voice { return _voice; }
- (void)setVoice:(AVSpeechSynthesisVoice *)voice
{
    [_voice autorelease];
    _voice = [voice retain];
}
- (float)rate { return _rate; }
- (void)setRate:(float)rate { _rate = rate; }
- (float)pitchMultiplier { return _pitch; }
- (void)setPitchMultiplier:(float)pitch { _pitch = pitch; }
- (float)volume { return _volume; }
- (void)setVolume:(float)volume { _volume = volume; }
- (NSTimeInterval)preUtteranceDelay { return 0; }
- (void)setPreUtteranceDelay:(NSTimeInterval)delay { }
- (NSTimeInterval)postUtteranceDelay { return 0; }
- (void)setPostUtteranceDelay:(NSTimeInterval)delay { }

@end

@interface AVSpeechSynthesizer : NSObject {
    id _delegate;
}
@end

@implementation AVSpeechSynthesizer

- (id)delegate { return _delegate; }
- (void)setDelegate:(id)delegate { _delegate = delegate; }
- (BOOL)isSpeaking { return NO; }
- (BOOL)isPaused { return NO; }

// an utterance is cancelled at once, there being nothing to speak it with
- (void)speakUtterance:(AVSpeechUtterance *)utterance
{
    if (utterance == nil)
        [NSException raise:NSInvalidArgumentException format:@"-[AVSpeechSynthesizer speakUtterance:] nil utterance"];
    [self retain];
    [utterance retain];
    dispatch_async(dispatch_get_main_queue(), ^{
        if ([_delegate respondsToSelector:@selector(speechSynthesizer:didCancelSpeechUtterance:)])
            [_delegate speechSynthesizer:self didCancelSpeechUtterance:utterance];
        [utterance release];
        [self release];
    });
}

- (BOOL)stopSpeakingAtBoundary:(NSInteger)boundary { return NO; }
- (BOOL)pauseSpeakingAtBoundary:(NSInteger)boundary { return NO; }
- (BOOL)continueSpeaking { return NO; }

@end

@interface NSObject (AVSpeechSynthesizerDelegate)
- (void)speechSynthesizer:(AVSpeechSynthesizer *)synthesizer didCancelSpeechUtterance:(AVSpeechUtterance *)utterance;
@end

// assets: there are no demuxers, so an asset has no tracks and loading its keys fails
typedef NS_ENUM(NSInteger, AVKeyValueStatus) {
    AVKeyValueStatusUnknown,
    AVKeyValueStatusLoading,
    AVKeyValueStatusLoaded,
    AVKeyValueStatusFailed,
    AVKeyValueStatusCancelled,
};

@interface AVAsset : NSObject
@end

@implementation AVAsset
- (NSArray *)tracks { return @[]; }
- (NSArray *)tracksWithMediaType:(AVMediaType)mediaType { return @[]; }
- (CMTime)duration { return kCMTimeInvalid; }
- (BOOL)isPlayable { return NO; }
- (BOOL)isReadable { return NO; }
- (NSArray *)metadata { return @[]; }

- (NSArray *)commonMetadata
{
    return [AVMetadataItem metadataItemsFromArray:[self metadata] withKey:nil keySpace:AVMetadataKeySpaceCommon];
}

- (NSArray *)availableMetadataFormats
{
    return [[self metadata] count] != 0 ? @[ AVMetadataFormatID3Metadata ] : @[];
}

- (NSArray *)metadataForFormat:(AVMetadataFormat)format
{
    return [format isEqual:AVMetadataFormatID3Metadata] ? [self metadata] : @[];
}

- (AVKeyValueStatus)statusOfValueForKey:(NSString *)key error:(NSError **)outError
{
    // metadata is read when it is asked for
    if ([@[ @"metadata", @"commonMetadata", @"availableMetadataFormats" ] containsObject:key])
        return AVKeyValueStatusLoaded;
    if (outError)
        *outError = avError(AVErrorFileFormatNotRecognized, @"No media formats can be read on this system.");
    return AVKeyValueStatusFailed;
}

- (void)loadValuesAsynchronouslyForKeys:(NSArray *)keys completionHandler:(void (^)(void))handler
{
    if (handler == nil)
        return;
    void (^copy)(void) = [handler copy];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        copy();
        [copy release];
    });
}
@end

// where an app supplies an asset's bytes itself. Assets are never read, so its delegate is never asked for any
@interface AVAssetResourceLoader : NSObject {
    id _delegate; // not retained
    dispatch_queue_t _queue;
    BOOL _preloads;
}
@end

@implementation AVAssetResourceLoader

- (void)setDelegate:(id)delegate queue:(dispatch_queue_t)queue
{
    if (queue)
        dispatch_retain(queue);
    if (_queue)
        dispatch_release(_queue);
    _delegate = delegate;
    _queue = queue;
}

- (void)dealloc
{
    if (_queue)
        dispatch_release(_queue);
    [super dealloc];
}

- (id)delegate { return _delegate; }
- (dispatch_queue_t)delegateQueue { return _queue; }
- (BOOL)preloadsEligibleContentKeys { return _preloads; }
- (void)setPreloadsEligibleContentKeys:(BOOL)preloads { _preloads = preloads; }

@end

@interface AVURLAsset : AVAsset {
    NSURL *_URL;
    AVAssetResourceLoader *_resourceLoader;
    NSArray *_metadata;
}
@end

@implementation AVURLAsset

+ (instancetype)URLAssetWithURL:(NSURL *)URL options:(NSDictionary *)options
{
    return [[[self alloc] initWithURL:URL options:options] autorelease];
}

- (instancetype)initWithURL:(NSURL *)URL options:(NSDictionary *)options
{
    if ((self = [super init]))
        _URL = [URL copy];
    return self;
}

- (void)dealloc
{
    [_resourceLoader release];
    [_URL release];
    [_metadata release];
    [super dealloc];
}

- (NSURL *)URL { return _URL; }
- (AVAssetResourceLoader *)resourceLoader
{
    @synchronized(self) {
        if (_resourceLoader == nil)
            _resourceLoader = [[AVAssetResourceLoader alloc] init];
        return _resourceLoader;
    }
}

- (NSArray *)metadata
{
    @synchronized(self) {
        if (_metadata == nil)
            _metadata = [AVMetadataItemsOfFile(_URL) copy];
    }
    return _metadata;
}

@end

@implementation AVAsset (PDCreation)
+ (instancetype)assetWithURL:(NSURL *)URL
{
    return [[[AVURLAsset alloc] initWithURL:URL options:nil] autorelease];
}
@end

@interface AVAssetReader : NSObject
@end

@implementation AVAssetReader

+ (instancetype)assetReaderWithAsset:(AVAsset *)asset error:(NSError **)outError
{
    return [[[self alloc] initWithAsset:asset error:outError] autorelease];
}

- (instancetype)initWithAsset:(AVAsset *)asset error:(NSError **)outError
{
    [self release];
    if (outError)
        *outError = avError(AVErrorDecoderNotFound, @"No media formats can be read on this system.");
    return nil;
}

@end

@interface AVAssetReaderOutput : NSObject
@end

@implementation AVAssetReaderOutput
- (CMSampleBufferRef)copyNextSampleBuffer { return NULL; }
- (BOOL)alwaysCopiesSampleData { return YES; }
- (void)setAlwaysCopiesSampleData:(BOOL)copies { }
@end

@interface AVAssetReaderTrackOutput : AVAssetReaderOutput
@end

@implementation AVAssetReaderTrackOutput

+ (instancetype)assetReaderTrackOutputWithTrack:(id)track outputSettings:(NSDictionary *)settings
{
    return [[[self alloc] initWithTrack:track outputSettings:settings] autorelease];
}

- (instancetype)initWithTrack:(id)track outputSettings:(NSDictionary *)settings
{
    return [super init];
}

@end

// shows the newest enqueued frame as the layer's contents, converting BGRA pixel buffers to images
typedef NS_ENUM(NSInteger, AVQueuedSampleBufferRenderingStatus) {
    AVQueuedSampleBufferRenderingStatusUnknown,
    AVQueuedSampleBufferRenderingStatusRendering,
    AVQueuedSampleBufferRenderingStatusFailed,
};

@interface AVSampleBufferDisplayLayer : CALayer {
    CMTimebaseRef _timebase;
    NSString *_gravity;
    AVQueuedSampleBufferRenderingStatus _status;
    NSError *_error;
    BOOL _preventsCapture;
}
@end

static void releasePixels(void *info, const void *data, size_t size)
{
    CVPixelBufferUnlockBaseAddress((CVPixelBufferRef)info, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferRelease((CVPixelBufferRef)info);
}

static CGImageRef createImage(CVPixelBufferRef pixels)
{
    if (CVPixelBufferGetPixelFormatType(pixels) != kCVPixelFormatType_32BGRA)
        return NULL;
    if (CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess)
        return NULL;
    size_t width = CVPixelBufferGetWidth(pixels), height = CVPixelBufferGetHeight(pixels);
    size_t stride = CVPixelBufferGetBytesPerRow(pixels);
    CGDataProviderRef provider = CGDataProviderCreateWithData(CVPixelBufferRetain(pixels), CVPixelBufferGetBaseAddress(pixels),
                                                              stride * height, releasePixels);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGImageRef image = CGImageCreate(width, height, 8, 32, stride, space,
                                     kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst, provider, NULL, false,
                                     kCGRenderingIntentDefault);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    return image;
}

@implementation AVSampleBufferDisplayLayer

- (instancetype)init
{
    if ((self = [super init]))
        _gravity = [AVLayerVideoGravityResizeAspect retain];
    return self;
}

- (void)dealloc
{
    if (_timebase)
        CFRelease(_timebase);
    [_gravity release];
    [_error release];
    [super dealloc];
}

- (CMTimebaseRef)controlTimebase { return _timebase; }
- (void)setControlTimebase:(CMTimebaseRef)timebase
{
    if (timebase)
        CFRetain(timebase);
    if (_timebase)
        CFRelease(_timebase);
    _timebase = timebase;
}

- (AVLayerVideoGravity)videoGravity { return _gravity; }
- (void)setVideoGravity:(AVLayerVideoGravity)gravity
{
    [_gravity autorelease];
    _gravity = [gravity copy];
}

- (AVQueuedSampleBufferRenderingStatus)status { return _status; }
- (NSError *)error { return _error; }
- (BOOL)isReadyForMoreMediaData { return YES; }
- (BOOL)requiresFlushToResumeDecoding { return NO; }
- (BOOL)preventsCapture { return _preventsCapture; }
- (void)setPreventsCapture:(BOOL)prevents { _preventsCapture = prevents; }

- (void)enqueueSampleBuffer:(CMSampleBufferRef)sampleBuffer
{
    CVImageBufferRef pixels = CMSampleBufferGetImageBuffer(sampleBuffer);
    CGImageRef image = pixels ? createImage(pixels) : NULL;

    // compressed samples would need a decoder, which this system does not have
    if (image == NULL) {
        _status = AVQueuedSampleBufferRenderingStatusFailed;
        [_error release];
        _error = [avError(AVErrorDecoderNotFound, @"Only decoded BGRA frames can be displayed.") retain];
        return;
    }
    _status = AVQueuedSampleBufferRenderingStatusRendering;
    [self setContents:(id)image];
    CGImageRelease(image);
}

- (void)flush { }
- (void)flushAndRemoveImage { [self setContents:nil]; }

- (void)requestMediaDataWhenReadyOnQueue:(dispatch_queue_t)queue usingBlock:(void (^)(void))block
{
    if (queue == NULL || block == nil)
        return;
    void (^copy)(void) = [block copy];
    dispatch_async(queue, ^{
        copy();
        [copy release];
    });
}

- (void)stopRequestingMediaData { }

@end

// a session's camera frames as the layer's contents
@interface AVCaptureVideoPreviewLayer : CALayer <PDCaptureFrameSink> {
    AVCaptureSession *_session;
    NSString *_gravity;
    AVCaptureConnection *_connection;
}
@end

@interface AVCaptureSession (PDFrameSinks)
- (void)addFrameSink:(id)sink;
- (void)removeFrameSink:(id)sink;
@end

@implementation AVCaptureVideoPreviewLayer

+ (instancetype)layerWithSession:(AVCaptureSession *)session { return [[[self alloc] initWithSession:session] autorelease]; }
+ (instancetype)layerWithSessionWithNoConnection:(AVCaptureSession *)session { return [self layerWithSession:session]; }

- (instancetype)init
{
    if ((self = [super init])) {
        _gravity = [AVLayerVideoGravityResizeAspect retain];
        _connection = [[AVCaptureConnection alloc] initWithOutput:nil];
        [self setContentsGravity:kCAGravityResizeAspect];
    }
    return self;
}

- (instancetype)initWithSession:(AVCaptureSession *)session
{
    if ((self = [self init]))
        [self setSession:session];
    return self;
}

- (instancetype)initWithSessionWithNoConnection:(AVCaptureSession *)session { return [self initWithSession:session]; }

- (void)dealloc
{
    [_session removeFrameSink:self];
    [_session release];
    [_gravity release];
    [_connection release];
    [super dealloc];
}

- (AVCaptureSession *)session { return _session; }
- (void)setSession:(AVCaptureSession *)session
{
    if (session == _session)
        return;
    [_session removeFrameSink:self];
    [_session release];
    _session = [session retain];
    [_session addFrameSink:self];
}

- (AVCaptureConnection *)connection { return _connection; }
- (AVLayerVideoGravity)videoGravity { return _gravity; }
- (void)setVideoGravity:(AVLayerVideoGravity)gravity
{
    [_gravity autorelease];
    _gravity = [gravity copy];
    if ([gravity isEqualToString:AVLayerVideoGravityResize])
        [self setContentsGravity:kCAGravityResize];
    else if ([gravity isEqualToString:AVLayerVideoGravityResizeAspectFill])
        [self setContentsGravity:kCAGravityResizeAspectFill];
    else
        [self setContentsGravity:kCAGravityResizeAspect];
}

- (BOOL)isPreviewing { return [_session isRunning]; }

- (void)showCapturedPixelBuffer:(CVPixelBufferRef)pixels
{
    CGImageRef image = createImage(pixels);
    if (image == NULL)
        return;
    CFRetain(image);
    dispatch_async(dispatch_get_main_queue(), ^{
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        [self setContents:(id)image];
        [CATransaction commit];
        CFRelease(image);
    });
    CGImageRelease(image);
}

@end

NSString *const AVCaptureDeviceTypeContinuityCamera = @"AVCaptureDeviceTypeContinuityCamera";
NSString *const AVCaptureDeviceTypeDeskViewCamera = @"AVCaptureDeviceTypeDeskViewCamera";
NSString *const AVVideoCodecKey = @"AVVideoCodecKey";
NSString *const AVVideoCodecTypeJPEG = @"jpeg";
NSString *const AVVideoCodecHEVC = @"hvc1";
NSString *const AVVideoCleanApertureWidthKey = @"Width";
NSString *const AVVideoCleanApertureHeightKey = @"Height";
NSString *const AVVideoCleanApertureHorizontalOffsetKey = @"HorizontalOffset";
NSString *const AVVideoCleanApertureVerticalOffsetKey = @"VerticalOffset";
NSString *const AVFormatIDKey = @"AVFormatIDKey";
NSString *const AVSampleRateKey = @"AVSampleRateKey";
NSString *const AVNumberOfChannelsKey = @"AVNumberOfChannelsKey";
NSString *const AVLinearPCMBitDepthKey = @"AVLinearPCMBitDepthKey";
NSString *const AVLinearPCMIsBigEndianKey = @"AVLinearPCMIsBigEndianKey";
NSString *const AVLinearPCMIsFloatKey = @"AVLinearPCMIsFloatKey";
NSString *const AVLinearPCMIsNonInterleaved = @"AVLinearPCMIsNonInterleaved";
NSString *const AVVideoScalingModeKey = @"AVVideoScalingModeKey";
NSString *const AVVideoScalingModeResizeAspectFill = @"AVVideoScalingModeResizeAspectFill";

// still photos come from devices, of which there are none
@interface AVCapturePhotoSettings : NSObject
@end
@implementation AVCapturePhotoSettings
+ (instancetype)photoSettings { return [[[self alloc] init] autorelease]; }
+ (instancetype)photoSettingsWithFormat:(NSDictionary *)format { return [[[self alloc] init] autorelease]; }
@end

@interface AVCapturePhotoOutput : AVCaptureOutput
@end
@implementation AVCapturePhotoOutput
- (NSArray *)availablePhotoCodecTypes { return @[]; }
- (void)capturePhotoWithSettings:(AVCapturePhotoSettings *)settings delegate:(id)delegate { }
@end

// sample buffer audio playback with no audio renderer: buffers are taken and dropped, the clock does not move
@interface AVSampleBufferAudioRenderer : NSObject {
    float _volume;
    BOOL _muted;
}
@end
@implementation AVSampleBufferAudioRenderer
- (instancetype)init
{
    if ((self = [super init]))
        _volume = 1;
    return self;
}
- (BOOL)isReadyForMoreMediaData { return YES; }
- (void)enqueueSampleBuffer:(CMSampleBufferRef)buffer { }
- (void)flush { }
- (void)requestMediaDataWhenReadyOnQueue:(dispatch_queue_t)queue usingBlock:(void (^)(void))block { }
- (void)stopRequestingMediaData { }
- (float)volume { return _volume; }
- (void)setVolume:(float)volume { _volume = volume; }
- (BOOL)isMuted { return _muted; }
- (void)setMuted:(BOOL)muted { _muted = muted; }
- (NSInteger)status { return 0; }
- (NSError *)error { return nil; }
- (NSString *)audioOutputDeviceUniqueID { return nil; }
- (void)setAudioOutputDeviceUniqueID:(NSString *)uid { }
@end

@interface AVSampleBufferRenderSynchronizer : NSObject {
    float _rate;
}
@end
@implementation AVSampleBufferRenderSynchronizer
- (void)addRenderer:(id)renderer { }
- (void)removeRenderer:(id)renderer atTime:(CMTime)time completionHandler:(void (^)(BOOL))handler { if (handler) handler(YES); }
- (NSArray *)renderers { return @[]; }
- (float)rate { return _rate; }
- (void)setRate:(float)rate { _rate = rate; }
- (void)setRate:(float)rate time:(CMTime)time { _rate = rate; }
- (CMTime)currentTime { return kCMTimeZero; }
- (id)addPeriodicTimeObserverForInterval:(CMTime)interval queue:(dispatch_queue_t)queue usingBlock:(void (^)(CMTime))block
{
    return [[[NSObject alloc] init] autorelease];
}
- (id)addBoundaryTimeObserverForTimes:(NSArray *)times queue:(dispatch_queue_t)queue usingBlock:(void (^)(void))block
{
    return [[[NSObject alloc] init] autorelease];
}
- (void)removeTimeObserver:(id)observer { }
@end

// movie export: the classes exist for apps that link them, there is no encoder behind them
NSString *const AVFileTypeQuickTimeMovie = @"com.apple.quicktime-movie";

@interface AVAssetWriter : NSObject
@end
@implementation AVAssetWriter
@end

@interface AVAssetWriterInput : NSObject
@end
@implementation AVAssetWriterInput
@end

@interface AVAssetWriterInputPixelBufferAdaptor : NSObject
@end
@implementation AVAssetWriterInputPixelBufferAdaptor
@end

NSString *const AVFileTypeAIFF = @"public.aiff-audio";
NSString *const AVFileTypeMPEG4 = @"public.mpeg-4";
NSString *const AVFileTypeWAVE = @"com.microsoft.waveform-audio";
NSString *const AVAssetExportPresetPassthrough = @"AVAssetExportPresetPassthrough";
NSString *const AVPlayerItemDidPlayToEndTimeNotification = @"AVPlayerItemDidPlayToEndTimeNotification";
NSString *const AVPlayerItemFailedToPlayToEndTimeNotification = @"AVPlayerItemFailedToPlayToEndTimeNotification";
NSString *const AVPlayerItemFailedToPlayToEndTimeErrorKey = @"AVPlayerItemFailedToPlayToEndTimeErrorKey";
NSString *const AVPlayerItemPlaybackStalledNotification = @"AVPlayerItemPlaybackStalledNotification";
NSString *const AVURLAssetPreferPreciseDurationAndTimingKey = @"AVURLAssetPreferPreciseDurationAndTimingKey";
NSString *const AVAudioTimePitchAlgorithmSpectral = @"AVAudioTimePitchAlgorithmSpectral";
NSString *const AVAudioTimePitchAlgorithmTimeDomain = @"AVAudioTimePitchAlgorithmTimeDomain";
NSString *const AVAudioTimePitchAlgorithmVarispeed = @"AVAudioTimePitchAlgorithmVarispeed";

// a mix of volumes and taps per track, kept for whoever asks and applied to nothing
@interface AVAudioMixInputParameters : NSObject <NSCopying, NSMutableCopying> {
@protected
    int32_t _trackID;
    CFTypeRef _audioTapProcessor;
    NSString *_audioTimePitchAlgorithm;
}
@end
@interface AVMutableAudioMixInputParameters : AVAudioMixInputParameters
@end
@implementation AVAudioMixInputParameters
- (int32_t)trackID { return _trackID; }
- (CFTypeRef)audioTapProcessor { return _audioTapProcessor; }
- (NSString *)audioTimePitchAlgorithm { return _audioTimePitchAlgorithm; }
- (id)copyTo:(Class)class
{
    AVAudioMixInputParameters *copy = [[class alloc] init];
    copy->_trackID = _trackID;
    copy->_audioTapProcessor = _audioTapProcessor ? CFRetain(_audioTapProcessor) : NULL;
    copy->_audioTimePitchAlgorithm = [_audioTimePitchAlgorithm copy];
    return copy;
}
- (id)copyWithZone:(NSZone *)zone { return [self copyTo:[AVAudioMixInputParameters class]]; }
- (id)mutableCopyWithZone:(NSZone *)zone { return [self copyTo:[AVMutableAudioMixInputParameters class]]; }
- (void)dealloc
{
    if (_audioTapProcessor)
        CFRelease(_audioTapProcessor);
    [_audioTimePitchAlgorithm release];
    [super dealloc];
}
@end
@implementation AVMutableAudioMixInputParameters
+ (instancetype)audioMixInputParameters { return [[[self alloc] init] autorelease]; }
+ (instancetype)audioMixInputParametersWithTrack:(id)track { return [self audioMixInputParameters]; }
- (void)setTrackID:(int32_t)trackID { _trackID = trackID; }
- (void)setAudioTapProcessor:(CFTypeRef)tap
{
    if (tap)
        CFRetain(tap);
    if (_audioTapProcessor)
        CFRelease(_audioTapProcessor);
    _audioTapProcessor = tap;
}
- (void)setAudioTimePitchAlgorithm:(NSString *)algorithm
{
    [_audioTimePitchAlgorithm autorelease];
    _audioTimePitchAlgorithm = [algorithm copy];
}
- (void)setVolume:(float)volume atTime:(CMTime)time { }
- (void)setVolumeRampFromStartVolume:(float)start toEndVolume:(float)end timeRange:(CMTimeRange)range { }
@end

@interface AVAudioMix : NSObject <NSCopying, NSMutableCopying> {
@protected
    NSArray *_inputParameters;
}
@end
@interface AVMutableAudioMix : AVAudioMix
@end
@implementation AVAudioMix
- (NSArray *)inputParameters { return _inputParameters ? _inputParameters : @[]; }
- (id)copyTo:(Class)class
{
    AVAudioMix *copy = [[class alloc] init];
    copy->_inputParameters = [_inputParameters copy];
    return copy;
}
- (id)copyWithZone:(NSZone *)zone { return [self copyTo:[AVAudioMix class]]; }
- (id)mutableCopyWithZone:(NSZone *)zone { return [self copyTo:[AVMutableAudioMix class]]; }
- (void)dealloc
{
    [_inputParameters release];
    [super dealloc];
}
@end
@implementation AVMutableAudioMix
+ (instancetype)audioMix { return [[[self alloc] init] autorelease]; }
- (void)setInputParameters:(NSArray *)parameters
{
    [_inputParameters autorelease];
    _inputParameters = [parameters copy];
}
@end

// a composition is made of asset tracks, and no asset has one
@interface AVComposition : AVAsset
@end
@implementation AVComposition
@end
@interface AVMutableComposition : AVComposition
@end
@implementation AVMutableComposition
+ (instancetype)composition { return [[[self alloc] init] autorelease]; }
- (id)addMutableTrackWithMediaType:(AVMediaType)mediaType preferredTrackID:(int32_t)trackID { return nil; }
- (void)removeTrack:(id)track { }
- (BOOL)insertTimeRange:(CMTimeRange)range ofAsset:(AVAsset *)asset atTime:(CMTime)time error:(NSError **)outError
{
    if (outError)
        *outError = avError(AVErrorDecoderNotFound, @"No media formats can be read on this system.");
    return NO;
}
@end

// frames of a playing item, of which there are none
@interface AVPlayerItemOutput : NSObject {
    BOOL _suppressesPlayerRendering;
}
@end
@implementation AVPlayerItemOutput
- (CMTime)itemTimeForHostTime:(CFTimeInterval)hostTime { return kCMTimeZero; }
- (CMTime)itemTimeForMachAbsoluteTime:(int64_t)time { return kCMTimeZero; }
- (BOOL)suppressesPlayerRendering { return _suppressesPlayerRendering; }
- (void)setSuppressesPlayerRendering:(BOOL)suppresses { _suppressesPlayerRendering = suppresses; }
@end
@interface AVPlayerItemVideoOutput : AVPlayerItemOutput {
    id _delegate; // not retained
    dispatch_queue_t _queue;
}
@end
@implementation AVPlayerItemVideoOutput
- (instancetype)initWithPixelBufferAttributes:(NSDictionary *)attributes { return [self init]; }
- (instancetype)initWithOutputSettings:(NSDictionary *)settings { return [self init]; }
- (BOOL)hasNewPixelBufferForItemTime:(CMTime)time { return NO; }
- (CVPixelBufferRef)copyPixelBufferForItemTime:(CMTime)time itemTimeForDisplay:(CMTime *)outTime { return NULL; }
- (void)setDelegate:(id)delegate queue:(dispatch_queue_t)queue
{
    if (queue)
        dispatch_retain(queue);
    if (_queue)
        dispatch_release(_queue);
    _delegate = delegate;
    _queue = queue;
}
- (id)delegate { return _delegate; }
- (dispatch_queue_t)delegateQueue { return _queue; }
- (void)requestNotificationOfMediaDataChangeWithAdvanceInterval:(NSTimeInterval)interval { }
- (void)dealloc
{
    if (_queue)
        dispatch_release(_queue);
    [super dealloc];
}
@end

// there are no demuxers, so an item is an empty one and playing it ends at once
@interface AVPlayerItem : NSObject
@end
@implementation AVPlayerItem {
    AVAsset *_asset;
    NSInteger _status;
    NSMutableArray *_outputs;
    AVAudioMix *_audioMix;
    NSString *_audioTimePitchAlgorithm;
}
+ (instancetype)playerItemWithURL:(NSURL *)url { return [[[self alloc] initWithURL:url] autorelease]; }
+ (instancetype)playerItemWithAsset:(AVAsset *)asset { return [[[self alloc] initWithAsset:asset] autorelease]; }
- (instancetype)initWithURL:(NSURL *)url { return [self initWithAsset:[AVURLAsset URLAssetWithURL:url options:nil]]; }
- (instancetype)initWithAsset:(AVAsset *)asset
{
    if ((self = [super init])) {
        _asset = [asset retain];
        // like a real item it starts unknown and becomes ready later, which observers of status see
        [self retain];
        dispatch_async(dispatch_get_main_queue(), ^{
            [self willChangeValueForKey:@"status"];
            _status = 1;
            [self didChangeValueForKey:@"status"];
            [self release];
        });
    }
    return self;
}
- (AVAsset *)asset { return _asset; }
// ready and empty: nothing can be decoded, so the item holds no media and lasts no time
- (NSInteger)status { return _status; } // unknown, then AVPlayerItemStatusReadyToPlay
- (NSError *)error { return nil; }
- (CMTime)duration { return kCMTimeZero; }
- (CMTime)currentTime { return kCMTimeZero; }
- (NSArray *)tracks { return @[]; }
- (CGSize)presentationSize { return CGSizeZero; }
- (NSArray *)outputs { return _outputs ? [[_outputs copy] autorelease] : @[]; }
- (void)addOutput:(AVPlayerItemOutput *)output
{
    if (!_outputs)
        _outputs = [[NSMutableArray alloc] init];
    [_outputs addObject:output];
}
- (void)removeOutput:(AVPlayerItemOutput *)output { [_outputs removeObjectIdenticalTo:output]; }
- (AVAudioMix *)audioMix { return _audioMix; }
- (void)setAudioMix:(AVAudioMix *)mix
{
    [_audioMix autorelease];
    _audioMix = [mix copy];
}
- (NSString *)audioTimePitchAlgorithm { return _audioTimePitchAlgorithm ? _audioTimePitchAlgorithm : AVAudioTimePitchAlgorithmTimeDomain; }
- (void)setAudioTimePitchAlgorithm:(NSString *)algorithm
{
    [_audioTimePitchAlgorithm autorelease];
    _audioTimePitchAlgorithm = [algorithm copy];
}
- (void)dealloc
{
    [_outputs release];
    [_audioMix release];
    [_audioTimePitchAlgorithm release];
    [_asset release];
    [super dealloc];
}
@end

@interface AVPlayer : NSObject
@property float rate;
@property float volume;
@property (getter=isMuted) BOOL muted;
@end
@implementation AVPlayer {
    AVPlayerItem *_item;
}
@synthesize rate = _rate, volume = _volume, muted = _muted;
+ (instancetype)playerWithURL:(NSURL *)url { return [[[self alloc] initWithURL:url] autorelease]; }
+ (instancetype)playerWithPlayerItem:(AVPlayerItem *)item { return [[[self alloc] initWithPlayerItem:item] autorelease]; }
- (instancetype)initWithURL:(NSURL *)url { return [self initWithPlayerItem:[AVPlayerItem playerItemWithURL:url]]; }
- (instancetype)initWithPlayerItem:(AVPlayerItem *)item
{
    if ((self = [super init])) {
        _item = [item retain];
        _volume = 1;
    }
    return self;
}
- (AVPlayerItem *)currentItem { return _item; }
- (void)replaceCurrentItemWithPlayerItem:(AVPlayerItem *)item
{
    [_item autorelease];
    _item = [item retain];
}
- (NSInteger)status { return 1; } // AVPlayerStatusReadyToPlay
// with no decoder an item has nothing to play, so playing runs straight to its end:
// the end notification lets clients that wait for it (splash videos, intros) move on
- (void)play
{
    AVPlayerItem *item = [_item retain];
    _rate = 1;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (item == _item) {
            _rate = 0;
            [[NSNotificationCenter defaultCenter] postNotificationName:AVPlayerItemDidPlayToEndTimeNotification object:item];
        }
        [item release];
    });
}
- (void)pause { _rate = 0; }
- (CMTime)currentTime { return kCMTimeZero; }
- (void)seekToTime:(CMTime)time { }
- (void)seekToTime:(CMTime)time completionHandler:(void (^)(BOOL))completionHandler
{
    if (completionHandler)
        completionHandler(NO);
}
- (id)addPeriodicTimeObserverForInterval:(CMTime)interval queue:(dispatch_queue_t)queue usingBlock:(void (^)(CMTime))block
{
    return [[[NSObject alloc] init] autorelease];
}
- (id)addBoundaryTimeObserverForTimes:(NSArray *)times queue:(dispatch_queue_t)queue usingBlock:(void (^)(void))block
{
    return [[[NSObject alloc] init] autorelease];
}
- (void)removeTimeObserver:(id)observer { }
- (void)dealloc
{
    [_item release];
    [super dealloc];
}
@end

@interface AVPlayerLayer : CALayer
@end
@implementation AVPlayerLayer {
    AVPlayer *_player;
    NSString *_videoGravity;
}
+ (instancetype)playerLayerWithPlayer:(AVPlayer *)player
{
    AVPlayerLayer *l = [[[self alloc] init] autorelease];
    l.player = player;
    return l;
}
- (AVPlayer *)player { return _player; }
- (void)setPlayer:(AVPlayer *)player
{
    [_player autorelease];
    _player = [player retain];
}
- (NSString *)videoGravity { return _videoGravity ? _videoGravity : AVLayerVideoGravityResizeAspect; }
- (void)setVideoGravity:(NSString *)gravity
{
    [_videoGravity autorelease];
    _videoGravity = [gravity copy];
}
- (BOOL)isReadyForDisplay { return NO; }
- (CGRect)videoRect { return CGRectMake(0, 0, 0, 0); }
- (void)dealloc
{
    [_player release];
    [_videoGravity release];
    [super dealloc];
}
@end

// exports and frame grabs fail, there is nothing to decode the asset with
@interface AVAssetExportSession : NSObject
@end
@implementation AVAssetExportSession {
    NSURL *_outputURL;
    NSString *_outputFileType;
}
+ (NSArray *)exportPresetsCompatibleWithAsset:(AVAsset *)asset { return @[]; }
+ (instancetype)exportSessionWithAsset:(AVAsset *)asset presetName:(NSString *)presetName { return nil; }
- (instancetype)initWithAsset:(AVAsset *)asset presetName:(NSString *)presetName
{
    [self release];
    return nil;
}
- (NSInteger)status { return 4; } // AVAssetExportSessionStatusFailed
- (NSError *)error { return [NSError errorWithDomain:AVFoundationErrorDomain code:-11838 userInfo:nil]; }
- (void)exportAsynchronouslyWithCompletionHandler:(void (^)(void))handler
{
    if (handler)
        dispatch_async(dispatch_get_global_queue(0, 0), handler);
}
- (void)cancelExport { }
@end

@interface AVAssetImageGenerator : NSObject
@property BOOL appliesPreferredTrackTransform;
@property CGSize maximumSize;
@end
@implementation AVAssetImageGenerator
@synthesize appliesPreferredTrackTransform = _applies, maximumSize = _maximumSize;
+ (instancetype)assetImageGeneratorWithAsset:(AVAsset *)asset { return [[[self alloc] initWithAsset:asset] autorelease]; }
- (instancetype)initWithAsset:(AVAsset *)asset { return [super init]; }
- (CGImageRef)copyCGImageAtTime:(CMTime)requestedTime actualTime:(CMTime *)actualTime error:(NSError **)outError
{
    if (outError)
        *outError = [NSError errorWithDomain:AVFoundationErrorDomain code:-11832 userInfo:nil];
    return NULL;
}
- (void)generateCGImagesAsynchronouslyForTimes:(NSArray *)requestedTimes completionHandler:(id)handler { }
- (void)cancelAllCGImageGeneration { }
@end

// AVFAudio's classes, which that framework re-exports from here: a session with nothing to configure, an engine that
// does not start and a recorder that can not open a file
@interface AVAudioSession : NSObject
@end

// the session categories and modes, the values being their names
NSString *const AVAudioSessionCategoryAmbient = @"AVAudioSessionCategoryAmbient";
NSString *const AVAudioSessionCategorySoloAmbient = @"AVAudioSessionCategorySoloAmbient";
NSString *const AVAudioSessionCategoryPlayback = @"AVAudioSessionCategoryPlayback";
NSString *const AVAudioSessionCategoryRecord = @"AVAudioSessionCategoryRecord";
NSString *const AVAudioSessionCategoryPlayAndRecord = @"AVAudioSessionCategoryPlayAndRecord";
NSString *const AVAudioSessionCategoryMultiRoute = @"AVAudioSessionCategoryMultiRoute";
NSString *const AVAudioSessionModeDefault = @"AVAudioSessionModeDefault";
NSString *const AVAudioSessionModeMoviePlayback = @"AVAudioSessionModeMoviePlayback";
NSString *const AVAudioSessionModeSpokenAudio = @"AVAudioSessionModeSpokenAudio";
@implementation AVAudioSession
+ (AVAudioSession *)sharedInstance
{
    static AVAudioSession *session;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ session = [[AVAudioSession alloc] init]; });
    return session;
}
- (BOOL)setCategory:(NSString *)category error:(NSError **)outError
{
    objc_setAssociatedObject(self, @selector(category), category, OBJC_ASSOCIATION_COPY);
    return YES;
}
- (BOOL)setCategory:(NSString *)category mode:(NSString *)mode options:(NSUInteger)options error:(NSError **)outError
{
    objc_setAssociatedObject(self, @selector(mode), mode, OBJC_ASSOCIATION_COPY);
    return [self setCategory:category error:outError];
}
- (BOOL)setCategory:(NSString *)category withOptions:(NSUInteger)options error:(NSError **)outError
{
    return [self setCategory:category error:outError];
}
- (NSString *)category
{
    return objc_getAssociatedObject(self, @selector(category)) ?: AVAudioSessionCategorySoloAmbient;
}
- (NSString *)mode
{
    return objc_getAssociatedObject(self, @selector(mode)) ?: AVAudioSessionModeDefault;
}
- (BOOL)setActive:(BOOL)active error:(NSError **)outError { return YES; }
- (NSInteger)recordPermission { return 0x64656e79; } // AVAudioSessionRecordPermissionDenied, 'deny'
- (void)requestRecordPermission:(void (^)(BOOL))response
{
    if (response)
        response(NO);
}
@end

@interface AVAudioEngine : NSObject
@end
@implementation AVAudioEngine
- (BOOL)startAndReturnError:(NSError **)outError
{
    if (outError)
        *outError = [NSError errorWithDomain:NSOSStatusErrorDomain code:-10875 userInfo:nil]; // kAudioUnitErr_FailedInitialization
    return NO;
}
- (void)stop { }
- (void)pause { }
- (void)prepare { }
- (void)reset { }
- (BOOL)isRunning { return NO; }
- (id)inputNode { return nil; }
- (id)outputNode { return nil; }
- (id)mainMixerNode { return nil; }
- (void)attachNode:(id)node { }
- (void)detachNode:(id)node { }
@end

@interface AVAudioRecorder : NSObject
@end
@implementation AVAudioRecorder
- (instancetype)initWithURL:(NSURL *)url settings:(NSDictionary *)settings error:(NSError **)outError
{
    if (outError)
        *outError = [NSError errorWithDomain:NSOSStatusErrorDomain code:-50 userInfo:nil];
    [self release];
    return nil;
}
- (instancetype)initWithURL:(NSURL *)url format:(id)format error:(NSError **)outError
{
    return [self initWithURL:url settings:nil error:outError];
}
- (BOOL)prepareToRecord { return NO; }
- (BOOL)record { return NO; }
- (void)stop { }
- (BOOL)isRecording { return NO; }
@end
