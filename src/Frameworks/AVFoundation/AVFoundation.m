// AVFoundation.m - microphones over the HAL, no cameras or voices, and a display layer for decoded BGRA frames
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import <QuartzCore/CALayer.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreMedia/CMSampleBuffer.h>
#include <dispatch/dispatch.h>
#include <CoreAudio/AudioHardware.h>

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
NSString *const AVCaptureSessionPreset640x480 = @"AVCaptureSessionPreset640x480";
NSString *const AVCaptureSessionPreset1280x720 = @"AVCaptureSessionPreset1280x720";
NSString *const AVCaptureSessionPreset1920x1080 = @"AVCaptureSessionPreset1920x1080";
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

@interface AVCaptureDevice : NSObject {
    AudioDeviceID _deviceID;
    NSString *_uid, *_name, *_manufacturer;
}
+ (AVCaptureDevice *)deviceForHALDevice:(AudioDeviceID)device;
- (AudioDeviceID)halDevice;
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

+ (NSArray *)devices { return [self audioDevices]; }

+ (NSArray *)devicesWithMediaType:(AVMediaType)mediaType
{
    return [mediaType isEqual:AVMediaTypeAudio] ? [self audioDevices] : @[];
}

// the HAL's default input, or the first input when the default has none
+ (AVCaptureDevice *)defaultDeviceWithMediaType:(AVMediaType)mediaType
{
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
    for (AVCaptureDevice *d in [self audioDevices]) {
        if ([[d uniqueID] isEqual:deviceUniqueID])
            return d;
    }
    return nil;
}

+ (AVCaptureDevice *)defaultDeviceWithDeviceType:(AVCaptureDeviceType)deviceType mediaType:(AVMediaType)mediaType position:(NSInteger)position
{
    if (mediaType != nil && ![mediaType isEqual:AVMediaTypeAudio])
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
    [super dealloc];
}

- (AudioDeviceID)halDevice { return _deviceID; }
- (NSString *)uniqueID { return _uid; }
- (NSString *)modelID { return _uid; }
- (NSString *)localizedName { return _name; }
- (NSString *)manufacturer { return _manufacturer; }
- (AVCaptureDeviceType)deviceType { return AVCaptureDeviceTypeMicrophone; }
- (NSInteger)position { return 0; }
- (int32_t)transportType { return kAudioDeviceTransportTypeBuiltIn; }
- (BOOL)hasMediaType:(AVMediaType)mediaType { return [mediaType isEqual:AVMediaTypeAudio]; }
- (BOOL)isConnected { return halHasInput(_deviceID); }
- (BOOL)isSuspended { return NO; }
- (BOOL)isInUseByAnotherApplication { return NO; }
- (NSArray *)formats { return @[]; }
- (id)activeFormat { return nil; }
- (BOOL)supportsAVCaptureSessionPreset:(AVCaptureSessionPreset)preset { return NO; }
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

// the microphone types, an external device may be a microphone too
- (NSArray *)devices
{
    if (_mediaType != nil && ![_mediaType isEqual:AVMediaTypeAudio])
        return @[];
    for (NSString *t in _types) {
        if ([t isEqual:AVCaptureDeviceTypeBuiltInMicrophone] || [t isEqual:AVCaptureDeviceTypeMicrophone] ||
            [t isEqual:AVCaptureDeviceTypeExternal] || [t isEqual:AVCaptureDeviceTypeExternalUnknown])
            return [AVCaptureDevice audioDevices];
    }
    return @[];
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
    if (device == nil || ![device hasMediaType:AVMediaTypeAudio]) {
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

@interface AVCaptureVideoDataOutput : AVCaptureOutput {
    NSDictionary *_videoSettings;
    id _delegate;
    dispatch_queue_t _queue;
    BOOL _discards;
}
@end

@implementation AVCaptureVideoDataOutput

- (instancetype)init
{
    if ((self = [super init]))
        _discards = YES;
    return self;
}

- (void)dealloc
{
    [_videoSettings release];
    if (_queue)
        dispatch_release(_queue);
    [super dealloc];
}

- (NSDictionary *)videoSettings { return _videoSettings; }
- (void)setVideoSettings:(NSDictionary *)settings
{
    [_videoSettings autorelease];
    _videoSettings = [settings copy];
}

- (id)sampleBufferDelegate { return _delegate; }
- (dispatch_queue_t)sampleBufferCallbackQueue { return _queue; }
- (void)setSampleBufferDelegate:(id)delegate queue:(dispatch_queue_t)queue
{
    _delegate = delegate;
    if (queue)
        dispatch_retain(queue);
    if (_queue)
        dispatch_release(_queue);
    _queue = queue;
}

- (BOOL)alwaysDiscardsLateVideoFrames { return _discards; }
- (void)setAlwaysDiscardsLateVideoFrames:(BOOL)discards { _discards = discards; }

- (NSArray *)availableVideoCVPixelFormatTypes
{
    return @[ @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange), @(kCVPixelFormatType_32BGRA) ];
}

@end

@interface AVCaptureSession : NSObject {
    NSMutableArray *_inputs, *_outputs;
    NSMutableArray *_taps;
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

- (BOOL)canSetSessionPreset:(AVCaptureSessionPreset)preset { return preset != nil; }
- (AVCaptureSessionPreset)sessionPreset { return _preset; }
- (void)setSessionPreset:(AVCaptureSessionPreset)preset
{
    [_preset autorelease];
    _preset = [preset copy];
}

- (void)beginConfiguration { }
- (void)commitConfiguration { }
- (BOOL)isRunning { return _running; }
- (BOOL)isInterrupted { return NO; }

- (void)stopTaps
{
    for (PDAudioTap *t in _taps)
        [t stop];
    [_taps removeAllObjects];
}

// an IOProc per microphone input while there is an audio output to take its frames
- (void)startTaps
{
    NSMutableArray *audio = [NSMutableArray array];

    for (AVCaptureOutput *o in _outputs) {
        if ([o isKindOfClass:[AVCaptureAudioDataOutput class]])
            [audio addObject:o];
    }
    if ([audio count] == 0)
        return;
    for (AVCaptureDeviceInput *input in _inputs) {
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

- (AVKeyValueStatus)statusOfValueForKey:(NSString *)key error:(NSError **)outError
{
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

@interface AVURLAsset : AVAsset {
    NSURL *_URL;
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
    [_URL release];
    [super dealloc];
}

- (NSURL *)URL { return _URL; }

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

NSString *const AVCaptureDeviceTypeContinuityCamera = @"AVCaptureDeviceTypeContinuityCamera";
NSString *const AVCaptureDeviceTypeDeskViewCamera = @"AVCaptureDeviceTypeDeskViewCamera";
NSString *const AVVideoCodecKey = @"AVVideoCodecKey";
NSString *const AVVideoCodecTypeJPEG = @"jpeg";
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
