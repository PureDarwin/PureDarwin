// AudioUnit.c - the HAL, default and system output units, all on the HAL's output device, and the DLS synth
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// an IOProc converts the client's callback into the device's float format, EnableIO on element 1 adds
// an input IOProc that calls the input callback, and AudioUnitRender on bus 1 returns its capture.
// The DLS synth is a music device with no input: rendering it runs PDSynth (DLSSynth.c)

#include "PDSynth.h"
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SLICE 4096
#define MAX_CHANNELS 16
#define MAX_NOTIFY 4

struct OpaqueAudioComponent {
    AudioComponentDescription desc;
    CFStringRef name;
};

static struct OpaqueAudioComponent sComponents[] = {
    { { kAudioUnitType_Output, kAudioUnitSubType_HALOutput, kAudioUnitManufacturer_Apple, 0, 0 }, CFSTR("Apple: AUHAL") },
    { { kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, 0, 0 }, CFSTR("Apple: AUDefaultOutput") },
    { { kAudioUnitType_Output, kAudioUnitSubType_SystemOutput, kAudioUnitManufacturer_Apple, 0, 0 }, CFSTR("Apple: AUSystemOutput") },
    { { kAudioUnitType_MusicDevice, kAudioUnitSubType_DLSSynth, kAudioUnitManufacturer_Apple, 0, 0 }, CFSTR("Apple: DLSMusicDevice") },
};
#define COMPONENT_COUNT (sizeof(sComponents) / sizeof(sComponents[0]))

static Boolean matches(const AudioComponentDescription *have, const AudioComponentDescription *want)
{
    return (want->componentType == 0 || want->componentType == have->componentType) &&
           (want->componentSubType == 0 || want->componentSubType == have->componentSubType) &&
           (want->componentManufacturer == 0 || want->componentManufacturer == have->componentManufacturer);
}

AudioComponent AudioComponentFindNext(AudioComponent after, const AudioComponentDescription *desc)
{
    size_t start = after ? (size_t)(after - sComponents) + 1 : 0;

    if (desc == NULL)
        return NULL;
    for (size_t i = start; i < COMPONENT_COUNT; i++) {
        if (matches(&sComponents[i].desc, desc))
            return &sComponents[i];
    }
    return NULL;
}

UInt32 AudioComponentCount(const AudioComponentDescription *desc)
{
    UInt32 n = 0;
    for (AudioComponent c = AudioComponentFindNext(NULL, desc); c; c = AudioComponentFindNext(c, desc))
        n++;
    return n;
}

OSStatus AudioComponentGetDescription(AudioComponent component, AudioComponentDescription *outDesc)
{
    if (component == NULL || outDesc == NULL)
        return kAudio_ParamError;
    *outDesc = component->desc;
    return noErr;
}

OSStatus AudioComponentCopyName(AudioComponent component, CFStringRef *outName)
{
    if (component == NULL || outName == NULL)
        return kAudio_ParamError;
    *outName = CFRetain(component->name);
    return noErr;
}

struct propertyListener {
    AudioUnitPropertyID id;
    AudioUnitPropertyListenerProc proc;
    void *data;
    struct propertyListener *next;
};

struct ComponentInstanceRecord {
    AudioComponent component;
    pthread_mutex_t lock;
    AudioStreamBasicDescription client;
    AURenderCallbackStruct render, input;
    UInt32 maxFrames, bufferFrames, outputEnabled, shouldAllocate;
    Float32 volume;
    AudioChannelLayoutTag layoutTag;
    Boolean initialized;
    volatile Boolean running;
    OSStatus lastError;
    struct propertyListener *listeners;
    AudioDeviceID outputDevice;
    AudioDeviceIOProcID ioProc;
    AudioStreamBasicDescription device;
    AudioConverterRef converter;
    // element 1: the capture side
    UInt32 inputEnabled;
    AudioDeviceID inputDevice;
    AudioDeviceIOProcID inputProc;
    AudioStreamBasicDescription inputClient, inputFormat;
    AudioConverterRef inputConverter;
    float *capture;
    UInt32 captureFrames, captureUsed;
    uint8_t *inputMemory;
    uint8_t *clientMemory;
    union {
        AudioBufferList list;
        uint8_t storage[offsetof(AudioBufferList, mBuffers) + MAX_CHANNELS * sizeof(AudioBuffer)];
    } clientBuffers;
    Float64 sampleTime;
    // the render notifications, called before and after each render
    AURenderCallbackStruct notify[MAX_NOTIFY];
    // a music device's synth, NULL on the output units
    struct pdSynth *synth;
};

static AudioStreamBasicDescription floatStereo(Float64 rate)
{
    return (AudioStreamBasicDescription){ rate, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked, 8, 1, 8, 2, 32, 0 };
}

static AudioDeviceID defaultInputDevice(void)
{
    AudioObjectPropertyAddress a = { kAudioHardwarePropertyDefaultInputDevice, kAudioObjectPropertyScopeGlobal,
                                     kAudioObjectPropertyElementMain };
    AudioDeviceID d = kAudioObjectUnknown;
    UInt32 size = sizeof(d);

    AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, &d);
    return d;
}

// the input device's float format, mono or stereo at its rate
static AudioStreamBasicDescription inputDeviceFormat(AudioDeviceID device)
{
    AudioStreamBasicDescription f = floatStereo(48000);
    AudioObjectPropertyAddress a = { kAudioDevicePropertyStreamFormat, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain };
    UInt32 size = sizeof(f);

    if (device != kAudioObjectUnknown)
        AudioObjectGetPropertyData(device, &a, 0, NULL, &size, &f);
    return f;
}

static AudioDeviceID unitOutputDevice(AudioUnit u)
{
    return u->outputDevice ? u->outputDevice : kPDAudioOutputDevice;
}

static Boolean deviceHasStreams(AudioDeviceID device, AudioObjectPropertyScope scope)
{
    AudioObjectPropertyAddress a = { kAudioDevicePropertyStreams, scope, kAudioObjectPropertyElementMain };
    UInt32 size = 0;

    return AudioObjectGetPropertyDataSize(device, &a, 0, NULL, &size) == noErr && size > 0;
}

static AudioStreamBasicDescription deviceFormat(AudioDeviceID device)
{
    AudioStreamBasicDescription f = floatStereo(PDAudioOutputSampleRate());
    AudioObjectPropertyAddress a = { kAudioDevicePropertyStreamFormat, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain };
    UInt32 size = sizeof(f);

    AudioObjectGetPropertyData(device, &a, 0, NULL, &size, &f);
    return f;
}

OSStatus AudioComponentInstanceNew(AudioComponent component, AudioComponentInstance *outInstance)
{
    if (component == NULL || outInstance == NULL)
        return kAudio_ParamError;
    AudioUnit u = calloc(1, sizeof(*u));
    if (u == NULL)
        return kAudio_MemFullError;
    u->component = component;
    pthread_mutex_init(&u->lock, NULL);
    u->client = floatStereo(PDAudioOutputSampleRate());
    u->maxFrames = 1156;
    u->bufferFrames = PDAudioOutputBufferFrameSize();
    u->outputEnabled = 1;
    u->volume = 1.0f;
    if (component->desc.componentType == kAudioUnitType_MusicDevice) {
        u->outputEnabled = 0;
        u->maxFrames = MAX_SLICE;
        if ((u->synth = PDSynthNew()) == NULL) {
            free(u);
            return kAudio_MemFullError;
        }
    }
    *outInstance = u;
    return noErr;
}

AudioComponent AudioComponentInstanceGetComponent(AudioComponentInstance instance)
{
    return instance ? instance->component : NULL;
}

static void notifyListeners(AudioUnit u, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement element)
{
    struct propertyListener copies[8];
    int n = 0;

    pthread_mutex_lock(&u->lock);
    for (struct propertyListener *l = u->listeners; l && n < 8; l = l->next) {
        if (l->id == id)
            copies[n++] = *l;
    }
    pthread_mutex_unlock(&u->lock);
    for (int i = 0; i < n; i++)
        copies[i].proc(copies[i].data, u, id, scope, element);
}

// the client format's buffers, sized for the largest slice
static OSStatus allocateClientBuffers(AudioUnit u)
{
    Boolean planar = (u->client.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    UInt32 buffers = planar ? u->client.mChannelsPerFrame : 1;
    size_t each = (size_t)u->client.mBytesPerFrame * MAX_SLICE;

    free(u->clientMemory);
    u->clientMemory = calloc(buffers, each);
    if (u->clientMemory == NULL)
        return kAudio_MemFullError;
    u->clientBuffers.list.mNumberBuffers = buffers;
    for (UInt32 i = 0; i < buffers; i++)
        u->clientBuffers.list.mBuffers[i] = (AudioBuffer){ planar ? 1 : u->client.mChannelsPerFrame, (UInt32)each,
                                                           u->clientMemory + i * each };
    return noErr;
}

// the input device's format, the client's capture format defaulting to it, a converter between them when
// they differ, and room for the largest capture buffer
static OSStatus initializeInput(AudioUnit u)
{
    if (u->inputDevice == kAudioObjectUnknown)
        u->inputDevice = defaultInputDevice();
    if (u->inputDevice == kAudioObjectUnknown)
        return kAudioUnitErr_NoConnection;
    u->inputFormat = inputDeviceFormat(u->inputDevice);
    if (u->inputClient.mSampleRate == 0)
        u->inputClient = u->inputFormat;
    if (memcmp(&u->inputClient, &u->inputFormat, sizeof(u->inputFormat)) != 0 &&
        AudioConverterNew(&u->inputFormat, &u->inputClient, &u->inputConverter) != noErr)
        return kAudioUnitErr_FormatNotSupported;
    u->capture = calloc((size_t)MAX_SLICE * u->inputFormat.mChannelsPerFrame, sizeof(float));
    u->inputMemory = calloc(MAX_SLICE, u->inputClient.mBytesPerFrame ? u->inputClient.mBytesPerFrame * u->inputClient.mChannelsPerFrame : 8);
    if (!u->capture || !u->inputMemory)
        return kAudio_MemFullError;
    return noErr;
}

OSStatus AudioUnitInitialize(AudioUnit u)
{
    if (u == NULL)
        return kAudio_ParamError;
    if (u->initialized)
        return noErr;
    OSStatus err;
    if (u->synth) {
        if ((err = PDSynthInitialize(u->synth, u->client.mSampleRate)) != noErr)
            return err;
        u->initialized = true;
        return noErr;
    }
    if (u->inputEnabled && (err = initializeInput(u)) != noErr)
        return err;
    if (!u->outputEnabled) {
        u->initialized = true;
        return noErr;
    }
    if (!PDAudioOutputDeviceIsPresent())
        return kAudioUnitErr_NoConnection;
    u->device = deviceFormat(unitOutputDevice(u));
    err = AudioConverterNew(&u->client, &u->device, &u->converter);
    if (err != noErr)
        return kAudioUnitErr_FormatNotSupported;
    if ((err = allocateClientBuffers(u)) != noErr) {
        AudioConverterDispose(u->converter);
        u->converter = NULL;
        return err;
    }
    u->initialized = true;
    return noErr;
}

OSStatus AudioOutputUnitStop(AudioUnit u);

OSStatus AudioUnitUninitialize(AudioUnit u)
{
    if (u == NULL)
        return kAudio_ParamError;
    AudioOutputUnitStop(u);
    if (u->ioProc)
        AudioDeviceDestroyIOProcID(unitOutputDevice(u), u->ioProc);
    u->ioProc = NULL;
    if (u->inputProc)
        AudioDeviceDestroyIOProcID(u->inputDevice, u->inputProc);
    u->inputProc = NULL;
    if (u->inputConverter)
        AudioConverterDispose(u->inputConverter);
    u->inputConverter = NULL;
    free(u->capture);
    free(u->inputMemory);
    u->capture = NULL;
    u->inputMemory = NULL;
    if (u->converter)
        AudioConverterDispose(u->converter);
    u->converter = NULL;
    free(u->clientMemory);
    u->clientMemory = NULL;
    u->initialized = false;
    return noErr;
}

OSStatus AudioComponentInstanceDispose(AudioComponentInstance u)
{
    if (u == NULL)
        return kAudio_ParamError;
    AudioUnitUninitialize(u);
    for (struct propertyListener *l = u->listeners, *next; l; l = next) {
        next = l->next;
        free(l);
    }
    PDSynthDispose(u->synth);
    pthread_mutex_destroy(&u->lock);
    free(u);
    return noErr;
}

// the size and writability of each property the unit has
static OSStatus propertyInfo(AudioUnit u, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement element, UInt32 *size,
                             Boolean *writable)
{
    Boolean w = true;

    if (scope > kAudioUnitScope_Output)
        return kAudioUnitErr_InvalidScope;
    switch (id) {
    case kAudioUnitProperty_StreamFormat:
        if (element > 1)
            return kAudioUnitErr_InvalidElement;
        *size = sizeof(AudioStreamBasicDescription);
        // element 0 takes the client's playback format on its input, element 1 its capture format on its output,
        // a synth has only its output
        if (u->synth && (element != 0 || scope == kAudioUnitScope_Input))
            return scope == kAudioUnitScope_Input ? kAudioUnitErr_InvalidScope : kAudioUnitErr_InvalidElement;
        w = u->synth ? true : element == 0 ? scope == kAudioUnitScope_Input : scope == kAudioUnitScope_Output;
        break;
    case kAudioUnitProperty_SampleRate:
        *size = sizeof(Float64);
        w = u->synth ? scope != kAudioUnitScope_Input : scope == kAudioUnitScope_Input;
        break;
    case kMusicDeviceProperty_SoundBankURL:
    case kMusicDeviceProperty_InstrumentCount:
        if (!u->synth)
            return kAudioUnitErr_InvalidProperty;
        *size = id == kMusicDeviceProperty_SoundBankURL ? sizeof(CFURLRef) : sizeof(UInt32);
        w = id == kMusicDeviceProperty_SoundBankURL;
        break;
    case kAudioOutputUnitProperty_CurrentDevice:
        *size = sizeof(AudioDeviceID);
        break;
    case kAudioOutputUnitProperty_EnableIO:
    case kAudioOutputUnitProperty_HasIO:
        if (element > 1)
            return kAudioUnitErr_InvalidElement;
        *size = sizeof(UInt32);
        w = id == kAudioOutputUnitProperty_EnableIO;
        break;
    case kAudioOutputUnitProperty_IsRunning:
        *size = sizeof(UInt32);
        w = false;
        break;
    case kAudioUnitProperty_MaximumFramesPerSlice:
    case kAudioUnitProperty_BufferFrameSize:
    case kAudioUnitProperty_ShouldAllocateBuffer:
        *size = sizeof(UInt32);
        break;
    case kAudioUnitProperty_Latency:
        *size = sizeof(Float64);
        w = false;
        break;
    case kAudioUnitProperty_LastRenderError:
        *size = sizeof(OSStatus);
        w = false;
        break;
    case kAudioUnitProperty_ElementCount:
        *size = sizeof(UInt32);
        w = false;
        break;
    case kAudioUnitProperty_SetRenderCallback:
    case kAudioOutputUnitProperty_SetInputCallback:
        *size = sizeof(AURenderCallbackStruct);
        break;
    case kAudioUnitProperty_AudioChannelLayout:
        *size = sizeof(AudioChannelLayout);
        break;
    case kAudioOutputUnitProperty_ChannelMap:
        *size = (UInt32)(u->client.mChannelsPerFrame * sizeof(SInt32));
        break;
    default:
        return kAudioUnitErr_InvalidProperty;
    }
    if (writable)
        *writable = w;
    return noErr;
}

OSStatus AudioUnitGetPropertyInfo(AudioUnit u, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement element, UInt32 *outSize,
                                  Boolean *outWritable)
{
    UInt32 size = 0;
    if (u == NULL)
        return kAudio_ParamError;
    OSStatus err = propertyInfo(u, id, scope, element, &size, outWritable);
    if (err == noErr && outSize)
        *outSize = size;
    return err;
}

OSStatus AudioUnitGetProperty(AudioUnit u, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement element, void *out,
                              UInt32 *ioSize)
{
    UInt32 size = 0, value = 0;

    if (u == NULL || out == NULL || ioSize == NULL)
        return kAudio_ParamError;
    OSStatus err = propertyInfo(u, id, scope, element, &size, NULL);
    if (err != noErr)
        return err;
    if (*ioSize < size)
        return kAudio_ParamError;

    pthread_mutex_lock(&u->lock);
    switch (id) {
    case kAudioUnitProperty_StreamFormat: {
        AudioStreamBasicDescription f;
        if (u->synth)
            f = u->client;
        else if (element == 1)
            f = scope == kAudioUnitScope_Output && u->inputClient.mSampleRate ? u->inputClient : inputDeviceFormat(defaultInputDevice());
        else
            f = scope == kAudioUnitScope_Input ? u->client : deviceFormat(unitOutputDevice(u));
        memcpy(out, &f, sizeof(f));
        break;
    }
    case kAudioUnitProperty_SampleRate: {
        Float64 rate = scope == kAudioUnitScope_Input || u->synth ? u->client.mSampleRate : PDAudioOutputSampleRate();
        memcpy(out, &rate, sizeof(rate));
        break;
    }
    case kAudioUnitProperty_Latency: {
        Float64 latency = (Float64)u->bufferFrames / PDAudioOutputSampleRate();
        memcpy(out, &latency, sizeof(latency));
        break;
    }
    case kAudioOutputUnitProperty_CurrentDevice:
        if (u->outputDevice)
            value = u->outputDevice;
        else if (u->inputDevice)
            value = u->inputDevice;
        else
            value = PDAudioOutputDeviceIsPresent() ? kPDAudioOutputDevice : kAudioObjectUnknown;
        break;
    case kAudioOutputUnitProperty_EnableIO:
        value = element == 0 ? u->outputEnabled : u->inputEnabled;
        break;
    case kAudioOutputUnitProperty_HasIO:
        value = element == 0 ? PDAudioOutputDeviceIsPresent() : defaultInputDevice() != kAudioObjectUnknown;
        break;
    case kAudioOutputUnitProperty_IsRunning:
        value = u->running;
        break;
    case kAudioUnitProperty_MaximumFramesPerSlice:
        value = u->maxFrames;
        break;
    case kAudioUnitProperty_BufferFrameSize:
        value = u->bufferFrames;
        break;
    case kAudioUnitProperty_ShouldAllocateBuffer:
        value = u->shouldAllocate;
        break;
    case kAudioUnitProperty_ElementCount:
        value = scope == kAudioUnitScope_Global ? 1 : 2;
        break;
    case kAudioUnitProperty_LastRenderError:
        memcpy(out, &u->lastError, sizeof(OSStatus));
        break;
    case kAudioUnitProperty_SetRenderCallback:
        memcpy(out, &u->render, sizeof(u->render));
        break;
    case kAudioOutputUnitProperty_SetInputCallback:
        memcpy(out, &u->input, sizeof(u->input));
        break;
    case kAudioUnitProperty_AudioChannelLayout: {
        AudioChannelLayout l = { scope == kAudioUnitScope_Output ? kAudioChannelLayoutTag_Stereo : u->layoutTag, 0, 0, { { 0 } } };
        if (l.mChannelLayoutTag == 0) {
            pthread_mutex_unlock(&u->lock);
            return kAudioUnitErr_InvalidProperty;
        }
        memcpy(out, &l, sizeof(l));
        break;
    }
    case kAudioOutputUnitProperty_ChannelMap:
        for (UInt32 i = 0; i < u->client.mChannelsPerFrame; i++)
            ((SInt32 *)out)[i] = (SInt32)i;
        break;
    case kMusicDeviceProperty_SoundBankURL: {
        CFURLRef url = PDSynthCopyBank(u->synth);
        memcpy(out, &url, sizeof(url));
        break;
    }
    case kMusicDeviceProperty_InstrumentCount:
        value = PDSynthInstrumentCount(u->synth);
        break;
    }
    if (size == sizeof(UInt32) && id != kAudioUnitProperty_LastRenderError && id != kAudioOutputUnitProperty_ChannelMap &&
        id != kAudioUnitProperty_StreamFormat && id != kAudioUnitProperty_SampleRate && id != kMusicDeviceProperty_SoundBankURL)
        memcpy(out, &value, sizeof(value));
    pthread_mutex_unlock(&u->lock);
    *ioSize = size;
    return noErr;
}

OSStatus AudioUnitSetProperty(AudioUnit u, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement element, const void *data,
                              UInt32 dataSize)
{
    UInt32 size = 0;
    Boolean writable = false;

    if (u == NULL)
        return kAudio_ParamError;
    OSStatus err = propertyInfo(u, id, scope, element, &size, &writable);
    if (err != noErr)
        return err;
    if (!writable)
        return kAudioUnitErr_PropertyNotWritable;
    // clearing the callbacks passes NULL
    if (data == NULL && id != kAudioUnitProperty_SetRenderCallback && id != kAudioOutputUnitProperty_SetInputCallback)
        return kAudio_ParamError;
    if (data && dataSize < size && id != kAudioUnitProperty_AudioChannelLayout && id != kAudioOutputUnitProperty_ChannelMap)
        return kAudio_ParamError;

    UInt32 value = data && dataSize >= sizeof(UInt32) ? *(const UInt32 *)data : 0;
    pthread_mutex_lock(&u->lock);
    switch (id) {
    case kAudioUnitProperty_StreamFormat: {
        const AudioStreamBasicDescription *f = data;
        // an initialized output unit takes a new client format on its input while stopped, as AUHAL does
        Boolean reformat = u->initialized && !u->synth && element == 0 && scope == kAudioUnitScope_Input && u->converter;
        if (reformat && u->running) {
            err = kAudioUnitErr_Initialized;
        } else if (reformat) {
            if (!PDAudioPCMFormatIsSupported(f)) {
                err = kAudioUnitErr_FormatNotSupported;
                break;
            }
            AudioStreamBasicDescription old = u->client;
            AudioConverterRef converter = NULL;
            u->client = *f;
            UInt32 sample = f->mBitsPerChannel / 8;
            if (u->client.mBytesPerFrame == 0)
                u->client.mBytesPerFrame = (f->mFormatFlags & kAudioFormatFlagIsNonInterleaved) ? sample : sample * f->mChannelsPerFrame;
            u->client.mBytesPerPacket = u->client.mBytesPerFrame;
            u->client.mFramesPerPacket = 1;
            if (AudioConverterNew(&u->client, &u->device, &converter) != noErr || allocateClientBuffers(u) != noErr) {
                if (converter)
                    AudioConverterDispose(converter);
                u->client = old;
                allocateClientBuffers(u);
                err = kAudioUnitErr_FormatNotSupported;
            } else {
                AudioConverterDispose(u->converter);
                u->converter = converter;
            }
        } else if (u->initialized) {
            err = kAudioUnitErr_Initialized;
        } else if (u->synth && (f->mFormatID != kAudioFormatLinearPCM || !(f->mFormatFlags & kAudioFormatFlagIsFloat) ||
                                f->mBitsPerChannel != 32 || f->mChannelsPerFrame == 0 || f->mChannelsPerFrame > 2)) {
            // the synth renders float32, mono or stereo
            err = kAudioUnitErr_FormatNotSupported;
        } else if (!PDAudioPCMFormatIsSupported(f)) {
            err = kAudioUnitErr_FormatNotSupported;
        } else if (element == 1) {
            u->inputClient = *f;
            UInt32 sample = f->mBitsPerChannel / 8;
            if (u->inputClient.mBytesPerFrame == 0)
                u->inputClient.mBytesPerFrame = (f->mFormatFlags & kAudioFormatFlagIsNonInterleaved) ? sample : sample * f->mChannelsPerFrame;
            u->inputClient.mBytesPerPacket = u->inputClient.mBytesPerFrame;
            u->inputClient.mFramesPerPacket = 1;
        } else {
            u->client = *f;
            UInt32 sample = f->mBitsPerChannel / 8;
            if (u->client.mBytesPerFrame == 0)
                u->client.mBytesPerFrame = (f->mFormatFlags & kAudioFormatFlagIsNonInterleaved) ? sample : sample * f->mChannelsPerFrame;
            u->client.mBytesPerPacket = u->client.mBytesPerFrame;
            u->client.mFramesPerPacket = 1;
        }
        break;
    }
    case kAudioUnitProperty_SampleRate:
        if (u->initialized)
            err = kAudioUnitErr_Initialized;
        else if (*(const Float64 *)data <= 0)
            err = kAudioUnitErr_InvalidPropertyValue;
        else
            u->client.mSampleRate = *(const Float64 *)data;
        break;
    case kAudioOutputUnitProperty_CurrentDevice: {
        Boolean hasOut = deviceHasStreams(value, kAudioObjectPropertyScopeOutput);
        Boolean hasIn = deviceHasStreams(value, kAudioObjectPropertyScopeInput);
        if (u->running)
            err = kAudioUnitErr_Initialized;
        else if (!hasOut && !hasIn)
            err = kAudioUnitErr_InvalidPropertyValue;
        else {
            if (hasOut)
                u->outputDevice = value;
            if (hasIn)
                u->inputDevice = value;
        }
        break;
    }
    case kAudioOutputUnitProperty_EnableIO:
        if (u->initialized)
            err = kAudioUnitErr_Initialized;
        else if (element == 1 && value && defaultInputDevice() == kAudioObjectUnknown)
            err = kAudioUnitErr_InvalidPropertyValue;
        else if (element == 1)
            u->inputEnabled = value != 0;
        else
            u->outputEnabled = value != 0;
        break;
    case kAudioUnitProperty_MaximumFramesPerSlice:
        if (value == 0 || value > MAX_SLICE)
            err = kAudioUnitErr_InvalidPropertyValue;
        else
            u->maxFrames = value;
        break;
    case kAudioUnitProperty_BufferFrameSize:
        if (value < 64 || value > MAX_SLICE)
            err = kAudioUnitErr_InvalidPropertyValue;
        else
            u->bufferFrames = value;
        break;
    case kAudioUnitProperty_ShouldAllocateBuffer:
        u->shouldAllocate = value;
        break;
    case kAudioUnitProperty_SetRenderCallback:
        u->render = data ? *(const AURenderCallbackStruct *)data : (AURenderCallbackStruct){ NULL, NULL };
        break;
    case kAudioOutputUnitProperty_SetInputCallback:
        u->input = data ? *(const AURenderCallbackStruct *)data : (AURenderCallbackStruct){ NULL, NULL };
        break;
    case kAudioUnitProperty_AudioChannelLayout:
        if (dataSize < offsetof(AudioChannelLayout, mChannelDescriptions))
            err = kAudio_ParamError;
        else
            u->layoutTag = ((const AudioChannelLayout *)data)->mChannelLayoutTag;
        break;
    case kMusicDeviceProperty_SoundBankURL:
        // loading a bank takes a while, it happens outside the unit's lock
        pthread_mutex_unlock(&u->lock);
        err = PDSynthSetBank(u->synth, *(CFURLRef const *)data);
        pthread_mutex_lock(&u->lock);
        break;
    case kAudioOutputUnitProperty_ChannelMap:
        // channels are always routed in order, a map that asks for anything else is refused
        for (UInt32 i = 0; i < dataSize / sizeof(SInt32); i++) {
            SInt32 c = ((const SInt32 *)data)[i];
            if (c != (SInt32)i && c != -1)
                err = kAudioUnitErr_InvalidPropertyValue;
        }
        break;
    }
    pthread_mutex_unlock(&u->lock);
    if (err == noErr)
        notifyListeners(u, id, scope, element);
    return err;
}

OSStatus AudioUnitAddPropertyListener(AudioUnit u, AudioUnitPropertyID id, AudioUnitPropertyListenerProc proc, void *data)
{
    if (u == NULL || proc == NULL)
        return kAudio_ParamError;
    struct propertyListener *l = calloc(1, sizeof(*l));
    if (l == NULL)
        return kAudio_MemFullError;
    *l = (struct propertyListener){ id, proc, data, NULL };
    pthread_mutex_lock(&u->lock);
    l->next = u->listeners;
    u->listeners = l;
    pthread_mutex_unlock(&u->lock);
    return noErr;
}

OSStatus AudioUnitRemovePropertyListenerWithUserData(AudioUnit u, AudioUnitPropertyID id, AudioUnitPropertyListenerProc proc, void *data)
{
    if (u == NULL || proc == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&u->lock);
    for (struct propertyListener **p = &u->listeners; *p;) {
        struct propertyListener *l = *p;
        if (l->id == id && l->proc == proc && l->data == data) {
            *p = l->next;
            free(l);
        } else {
            p = &l->next;
        }
    }
    pthread_mutex_unlock(&u->lock);
    return noErr;
}

OSStatus AudioUnitGetParameter(AudioUnit u, AudioUnitParameterID id, AudioUnitScope scope, AudioUnitElement element,
                               AudioUnitParameterValue *outValue)
{
    (void)scope;
    (void)element;
    if (u == NULL || outValue == NULL)
        return kAudio_ParamError;
    if (u->synth) {
        if (id == kMusicDeviceParam_Volume)
            *outValue = PDSynthVolume(u->synth);
        else if (id == kMusicDeviceParam_Tuning || id == kMusicDeviceParam_ReverbVolume)
            *outValue = 0;
        else
            return kAudioUnitErr_InvalidParameter;
        return noErr;
    }
    if (id != kHALOutputParam_Volume)
        return kAudioUnitErr_InvalidParameter;
    *outValue = u->volume;
    return noErr;
}

OSStatus AudioUnitSetParameter(AudioUnit u, AudioUnitParameterID id, AudioUnitScope scope, AudioUnitElement element,
                               AudioUnitParameterValue value, UInt32 bufferOffset)
{
    (void)scope;
    (void)element;
    (void)bufferOffset;
    if (u == NULL)
        return kAudio_ParamError;
    // the synth's volume is a gain in dB, tuning and reverb are accepted and have no effect
    if (u->synth) {
        if (id == kMusicDeviceParam_Volume && value >= -120 && value <= 40)
            PDSynthSetVolume(u->synth, value);
        else if (id != kMusicDeviceParam_Tuning && id != kMusicDeviceParam_ReverbVolume)
            return kAudioUnitErr_InvalidParameter;
        return noErr;
    }
    if (id != kHALOutputParam_Volume)
        return kAudioUnitErr_InvalidParameter;
    if (value < 0 || value > 1)
        return kAudioUnitErr_InvalidParameter;
    u->volume = value;
    return noErr;
}

OSStatus AudioUnitReset(AudioUnit u, AudioUnitScope scope, AudioUnitElement element)
{
    (void)scope;
    (void)element;
    if (u == NULL)
        return kAudio_ParamError;
    if (u->converter)
        AudioConverterReset(u->converter);
    if (u->synth)
        PDSynthReset(u->synth);
    return noErr;
}

struct pdSynth *PDAudioUnitSynth(AudioUnit u)
{
    return u ? u->synth : NULL;
}

OSStatus AudioUnitAddRenderNotify(AudioUnit u, AURenderCallback proc, void *data)
{
    if (u == NULL || proc == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&u->lock);
    OSStatus err = kAudio_MemFullError;
    for (int i = 0; i < MAX_NOTIFY && err != noErr; i++) {
        if (u->notify[i].inputProc == NULL) {
            u->notify[i] = (AURenderCallbackStruct){ proc, data };
            err = noErr;
        }
    }
    pthread_mutex_unlock(&u->lock);
    return err;
}

OSStatus AudioUnitRemoveRenderNotify(AudioUnit u, AURenderCallback proc, void *data)
{
    if (u == NULL || proc == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&u->lock);
    for (int i = 0; i < MAX_NOTIFY; i++) {
        if (u->notify[i].inputProc == proc && u->notify[i].inputProcRefCon == data)
            u->notify[i] = (AURenderCallbackStruct){ NULL, NULL };
    }
    pthread_mutex_unlock(&u->lock);
    return noErr;
}

// the render notifications around one render, phase is the pre- or post-render flag
static void renderNotify(AudioUnit u, AudioUnitRenderActionFlags phase, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts,
                         UInt32 bus, UInt32 frames, AudioBufferList *ioData)
{
    for (int i = 0; i < MAX_NOTIFY; i++) {
        AURenderCallbackStruct n = u->notify[i];
        if (n.inputProc) {
            AudioUnitRenderActionFlags f = (*flags & ~(kAudioUnitRenderAction_PreRender | kAudioUnitRenderAction_PostRender)) | phase;
            n.inputProc(n.inputProcRefCon, &f, ts, bus, frames, ioData);
        }
    }
}

// the converter's input on the capture side: the captured device frames, handed over once
static OSStatus captureInput(AudioConverterRef converter, UInt32 *packets, AudioBufferList *ioData,
                             AudioStreamPacketDescription **descriptions, void *userData)
{
    AudioUnit u = userData;
    UInt32 left = u->captureFrames - u->captureUsed, n = *packets < left ? *packets : left;
    UInt32 bpf = u->inputFormat.mBytesPerFrame;

    (void)converter;
    (void)descriptions;
    ioData->mBuffers[0].mData = (uint8_t *)u->capture + (size_t)u->captureUsed * bpf;
    ioData->mBuffers[0].mDataByteSize = n * bpf;
    ioData->mBuffers[0].mNumberChannels = u->inputFormat.mChannelsPerFrame;
    u->captureUsed += n;
    *packets = n;
    return noErr;
}

// bus 1 hands out the last capture in the client's format, into the caller's buffers or into the unit's own
static OSStatus renderCapture(AudioUnit u, UInt32 frames, AudioBufferList *ioData)
{
    if (!u->inputEnabled || !u->capture)
        return kAudioUnitErr_NoConnection;
    if (frames > u->captureFrames)
        frames = u->captureFrames;
    for (UInt32 i = 0; i < ioData->mNumberBuffers; i++) {
        if (ioData->mBuffers[i].mData == NULL) {
            ioData->mBuffers[i].mData = u->inputMemory + (size_t)i * frames * u->inputClient.mBytesPerFrame;
            ioData->mBuffers[i].mDataByteSize = frames * u->inputClient.mBytesPerFrame;
        }
    }
    if (!u->inputConverter) {
        UInt32 bytes = frames * u->inputFormat.mBytesPerFrame;
        if (ioData->mBuffers[0].mDataByteSize < bytes)
            bytes = ioData->mBuffers[0].mDataByteSize;
        memcpy(ioData->mBuffers[0].mData, u->capture, bytes);
        ioData->mBuffers[0].mDataByteSize = bytes;
        return noErr;
    }
    UInt32 n = frames;
    u->captureUsed = 0;
    OSStatus err = AudioConverterFillComplexBuffer(u->inputConverter, captureInput, u, &n, ioData, NULL);
    for (UInt32 i = 0; i < ioData->mNumberBuffers; i++)
        ioData->mBuffers[i].mDataByteSize = n * u->inputClient.mBytesPerFrame;
    return err;
}

// the input device's IOProc: keep the capture and tell the client it can render bus 1
static OSStatus inputProc(AudioObjectID device, const AudioTimeStamp *now, const AudioBufferList *input, const AudioTimeStamp *inputTime,
                          AudioBufferList *output, const AudioTimeStamp *outputTime, void *data)
{
    AudioUnit u = data;
    UInt32 bpf = u->inputFormat.mBytesPerFrame;

    (void)device;
    (void)now;
    (void)output;
    (void)outputTime;
    if (!input || !input->mNumberBuffers || !bpf)
        return noErr;
    UInt32 frames = input->mBuffers[0].mDataByteSize / bpf;
    if (frames > MAX_SLICE)
        frames = MAX_SLICE;
    memcpy(u->capture, input->mBuffers[0].mData, (size_t)frames * bpf);
    u->captureFrames = frames;
    if (u->input.inputProc) {
        AudioUnitRenderActionFlags flags = 0;
        u->input.inputProc(u->input.inputProcRefCon, &flags, inputTime, 1, frames, NULL);
    }
    return noErr;
}

// pulling the output bus runs the client's render callback, the input bus hands out the capture
OSStatus AudioUnitRender(AudioUnit u, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *timeStamp, UInt32 bus, UInt32 frames,
                         AudioBufferList *ioData)
{
    if (u == NULL || timeStamp == NULL || ioData == NULL)
        return kAudio_ParamError;
    if (!u->initialized)
        return kAudioUnitErr_Uninitialized;
    if (u->synth) {
        AudioUnitRenderActionFlags local = 0;
        if (bus != 0)
            return kAudioUnitErr_InvalidElement;
        if (frames > u->maxFrames)
            return kAudioUnitErr_TooManyFramesToProcess;
        renderNotify(u, kAudioUnitRenderAction_PreRender, flags ? flags : &local, timeStamp, bus, frames, ioData);
        OSStatus err = PDSynthRender(u->synth, flags ? flags : &local, frames, ioData);
        if (err == noErr)
            renderNotify(u, kAudioUnitRenderAction_PostRender, flags ? flags : &local, timeStamp, bus, frames, ioData);
        return err;
    }
    if (bus == 1)
        return renderCapture(u, frames, ioData);
    if (bus != 0)
        return kAudioUnitErr_NoConnection;
    if (frames > u->maxFrames)
        return kAudioUnitErr_TooManyFramesToProcess;
    if (u->render.inputProc == NULL)
        return kAudioUnitErr_NoConnection;
    AudioUnitRenderActionFlags local = 0;
    return u->render.inputProc(u->render.inputProcRefCon, flags ? flags : &local, timeStamp, 0, frames, ioData);
}

// the converter's input: one render callback for up to a slice of client frames
static OSStatus renderInput(AudioConverterRef converter, UInt32 *packets, AudioBufferList *ioData,
                            AudioStreamPacketDescription **descriptions, void *userData)
{
    AudioUnit u = userData;
    UInt32 frames = *packets > u->maxFrames ? u->maxFrames : *packets;
    AudioBufferList *l = &u->clientBuffers.list;
    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp ts = { 0 };

    (void)converter;
    (void)descriptions;
    for (UInt32 i = 0; i < l->mNumberBuffers; i++)
        l->mBuffers[i].mDataByteSize = frames * u->client.mBytesPerFrame;
    ts.mSampleTime = u->sampleTime;
    ts.mHostTime = mach_absolute_time();
    ts.mRateScalar = 1.0;
    ts.mFlags = kAudioTimeStampSampleHostTimeValid | kAudioTimeStampRateScalarValid;

    renderNotify(u, kAudioUnitRenderAction_PreRender, &flags, &ts, 0, frames, l);
    OSStatus err = u->render.inputProc ? u->render.inputProc(u->render.inputProcRefCon, &flags, &ts, 0, frames, l) : noErr;
    if (err != noErr) {
        u->lastError = err;
        return err;
    }
    if (u->render.inputProc == NULL || (flags & kAudioUnitRenderAction_OutputIsSilence)) {
        for (UInt32 i = 0; i < l->mNumberBuffers; i++)
            memset(l->mBuffers[i].mData, 0, (size_t)frames * u->client.mBytesPerFrame);
    }
    renderNotify(u, kAudioUnitRenderAction_PostRender, &flags, &ts, 0, frames, l);
    u->sampleTime += frames;
    for (UInt32 i = 0; i < l->mNumberBuffers && i < ioData->mNumberBuffers; i++)
        ioData->mBuffers[i] = l->mBuffers[i];
    *packets = frames;
    return noErr;
}

// the device's IOProc: one cycle of client frames, converted into the device buffer
static OSStatus outputProc(AudioObjectID device, const AudioTimeStamp *now, const AudioBufferList *input, const AudioTimeStamp *inputTime,
                           AudioBufferList *output, const AudioTimeStamp *outputTime, void *data)
{
    AudioUnit u = data;
    AudioBuffer *out = &output->mBuffers[0];
    UInt32 bpf = u->device.mBytesPerFrame;
    UInt32 frames = out->mDataByteSize / bpf;
    UInt32 n = frames;

    (void)device;
    (void)now;
    (void)input;
    (void)inputTime;
    (void)outputTime;
    OSStatus err = AudioConverterFillComplexBuffer(u->converter, renderInput, u, &n, output, NULL);
    // a failing callback gets silence for this cycle, as the HAL does
    if (err != noErr)
        n = 0;
    out->mDataByteSize = frames * bpf;

    float *samples = out->mData;
    UInt32 count = n * u->device.mChannelsPerFrame;
    float volume = u->volume;
    if (volume != 1.0f) {
        for (UInt32 i = 0; i < count; i++)
            samples[i] *= volume;
    }
    memset(samples + count, 0, (size_t)(frames - n) * bpf);
    return noErr;
}

OSStatus AudioOutputUnitStart(AudioUnit u)
{
    if (u == NULL)
        return kAudio_ParamError;
    if (!u->initialized)
        return kAudioUnitErr_Uninitialized;
    if (u->synth)
        return kAudio_ParamError;
    if (!u->outputEnabled && !u->inputEnabled)
        return kAudioUnitErr_NoConnection;
    pthread_mutex_lock(&u->lock);
    if (u->running) {
        pthread_mutex_unlock(&u->lock);
        return noErr;
    }
    OSStatus err = noErr;
    if (u->inputEnabled) {
        err = u->inputProc ? noErr : AudioDeviceCreateIOProcID(u->inputDevice, inputProc, u, &u->inputProc);
        if (err == noErr)
            err = AudioDeviceStart(u->inputDevice, u->inputProc);
    }
    if (err == noErr && u->outputEnabled) {
        AudioDeviceID dev = unitOutputDevice(u);
        err = u->ioProc ? noErr : AudioDeviceCreateIOProcID(dev, outputProc, u, &u->ioProc);
        if (err == noErr)
            err = AudioDeviceStart(dev, u->ioProc);
    }
    u->running = err == noErr;
    pthread_mutex_unlock(&u->lock);
    if (err != noErr)
        return err;
    notifyListeners(u, kAudioOutputUnitProperty_IsRunning, kAudioUnitScope_Global, 0);
    return noErr;
}

// a stop from the render callback itself returns at once, from elsewhere it waits out the cycle
OSStatus AudioOutputUnitStop(AudioUnit u)
{
    if (u == NULL)
        return kAudio_ParamError;
    pthread_mutex_lock(&u->lock);
    if (!u->running) {
        pthread_mutex_unlock(&u->lock);
        return noErr;
    }
    u->running = false;
    AudioDeviceIOProcID proc = u->ioProc, in = u->inputProc;
    pthread_mutex_unlock(&u->lock);
    if (proc)
        AudioDeviceStop(unitOutputDevice(u), proc);
    if (in)
        AudioDeviceStop(u->inputDevice, in);
    notifyListeners(u, kAudioOutputUnitProperty_IsRunning, kAudioUnitScope_Global, 0);
    return noErr;
}
