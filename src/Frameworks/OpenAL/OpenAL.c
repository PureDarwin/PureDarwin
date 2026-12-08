// OpenAL.c - the OpenAL 1.1 device calls with no audio devices behind them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// no playback or capture device ever opens: the open calls fail with ALC_INVALID_VALUE and every query answers for
// the null device, so a program finds no microphone and no speakers and carries on without sound
#include <pthread.h>
#include <stddef.h>
#include <string.h>

typedef char ALCboolean;
typedef char ALCchar;
typedef int ALCint;
typedef int ALCsizei;
typedef int ALCenum;
typedef unsigned int ALCuint;
typedef struct ALCdevice ALCdevice;
typedef struct ALCcontext ALCcontext;

enum {
    ALC_FALSE = 0,
    ALC_NO_ERROR = 0,
    ALC_MAJOR_VERSION = 0x1000,
    ALC_MINOR_VERSION = 0x1001,
    ALC_DEFAULT_DEVICE_SPECIFIER = 0x1004,
    ALC_DEVICE_SPECIFIER = 0x1005,
    ALC_EXTENSIONS = 0x1006,
    ALC_CAPTURE_DEVICE_SPECIFIER = 0x310,
    ALC_CAPTURE_DEFAULT_DEVICE_SPECIFIER = 0x311,
    ALC_CAPTURE_SAMPLES = 0x312,
    ALC_INVALID_DEVICE = 0xA001,
    ALC_INVALID_CONTEXT = 0xA002,
    ALC_INVALID_ENUM = 0xA003,
    ALC_INVALID_VALUE = 0xA004,
};

// the error of the null device, the only one there is, read and cleared by alcGetError
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static ALCenum sError = ALC_NO_ERROR;

static void setError(ALCenum e)
{
    pthread_mutex_lock(&sLock);
    if (sError == ALC_NO_ERROR)
        sError = e;
    pthread_mutex_unlock(&sLock);
}

ALCenum alcGetError(ALCdevice *device)
{
    (void)device;
    pthread_mutex_lock(&sLock);
    ALCenum e = sError;
    sError = ALC_NO_ERROR;
    pthread_mutex_unlock(&sLock);
    return e;
}

ALCdevice *alcOpenDevice(const ALCchar *devicename)
{
    (void)devicename;
    setError(ALC_INVALID_VALUE);
    return NULL;
}

ALCboolean alcCloseDevice(ALCdevice *device)
{
    (void)device;
    setError(ALC_INVALID_DEVICE);
    return ALC_FALSE;
}

ALCcontext *alcCreateContext(ALCdevice *device, const ALCint *attrlist)
{
    (void)device;
    (void)attrlist;
    setError(ALC_INVALID_DEVICE);
    return NULL;
}

ALCboolean alcMakeContextCurrent(ALCcontext *context)
{
    if (context != NULL) {
        setError(ALC_INVALID_CONTEXT);
        return ALC_FALSE;
    }
    return 1;
}

void alcProcessContext(ALCcontext *context) { (void)context; }
void alcSuspendContext(ALCcontext *context) { (void)context; }
void alcDestroyContext(ALCcontext *context) { (void)context; }
ALCcontext *alcGetCurrentContext(void) { return NULL; }
ALCdevice *alcGetContextsDevice(ALCcontext *context) { (void)context; return NULL; }

ALCboolean alcIsExtensionPresent(ALCdevice *device, const ALCchar *extname)
{
    (void)device;
    (void)extname;
    return ALC_FALSE;
}

void *alcGetProcAddress(ALCdevice *device, const ALCchar *funcname)
{
    (void)device;
    (void)funcname;
    return NULL;
}

ALCenum alcGetEnumValue(ALCdevice *device, const ALCchar *enumname)
{
    (void)device;
    (void)enumname;
    return 0;
}

// device lists are empty, a list being a run of strings that ends with an empty one
const ALCchar *alcGetString(ALCdevice *device, ALCenum param)
{
    (void)device;
    switch (param) {
    case ALC_NO_ERROR: return "No Error";
    case ALC_INVALID_DEVICE: return "Invalid Device";
    case ALC_INVALID_CONTEXT: return "Invalid Context";
    case ALC_INVALID_ENUM: return "Invalid Enum";
    case ALC_INVALID_VALUE: return "Invalid Value";
    case ALC_DEFAULT_DEVICE_SPECIFIER:
    case ALC_CAPTURE_DEFAULT_DEVICE_SPECIFIER:
    case ALC_EXTENSIONS: return "";
    case ALC_DEVICE_SPECIFIER:
    case ALC_CAPTURE_DEVICE_SPECIFIER: return "\0";
    default: setError(ALC_INVALID_ENUM); return NULL;
    }
}

void alcGetIntegerv(ALCdevice *device, ALCenum param, ALCsizei size, ALCint *values)
{
    if (values == NULL || size <= 0) {
        setError(ALC_INVALID_VALUE);
        return;
    }
    switch (param) {
    case ALC_MAJOR_VERSION: values[0] = 1; break;
    case ALC_MINOR_VERSION: values[0] = 1; break;
    case ALC_CAPTURE_SAMPLES: values[0] = 0; if (device == NULL) setError(ALC_INVALID_DEVICE); break;
    default: values[0] = 0; setError(device == NULL ? ALC_INVALID_DEVICE : ALC_INVALID_ENUM); break;
    }
}

ALCdevice *alcCaptureOpenDevice(const ALCchar *devicename, ALCuint frequency, ALCenum format, ALCsizei buffersize)
{
    (void)devicename;
    (void)frequency;
    (void)format;
    (void)buffersize;
    setError(ALC_INVALID_VALUE);
    return NULL;
}

ALCboolean alcCaptureCloseDevice(ALCdevice *device)
{
    (void)device;
    setError(ALC_INVALID_DEVICE);
    return ALC_FALSE;
}

void alcCaptureStart(ALCdevice *device) { (void)device; setError(ALC_INVALID_DEVICE); }
void alcCaptureStop(ALCdevice *device) { (void)device; setError(ALC_INVALID_DEVICE); }

void alcCaptureSamples(ALCdevice *device, void *buffer, ALCsizei samples)
{
    (void)device;
    (void)buffer;
    (void)samples;
    setError(ALC_INVALID_DEVICE);
}
