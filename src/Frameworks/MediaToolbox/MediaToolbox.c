// MediaToolbox.c - audio processing taps. Nothing here decodes media, so a tap exists and is never handed audio
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRuntime.h>
#include <CoreMedia/CMTime.h>
#include <pthread.h>
#include <stdint.h>

typedef const struct opaqueMTAudioProcessingTap *MTAudioProcessingTapRef;
typedef struct {
    int version;
    void *clientInfo;
    void (*init)(MTAudioProcessingTapRef tap, void *clientInfo, void **storageOut);
    void (*finalize)(MTAudioProcessingTapRef tap);
    void (*prepare)(MTAudioProcessingTapRef tap, long maxFrames, const void *format);
    void (*unprepare)(MTAudioProcessingTapRef tap);
    void (*process)(MTAudioProcessingTapRef tap, long frames, uint32_t flags, void *buffers, long *framesOut, uint32_t *flagsOut);
} __attribute__((packed)) MTAudioProcessingTapCallbacks;

struct opaqueMTAudioProcessingTap {
    CFRuntimeBase base;
    void *storage;
    void (*finalize)(MTAudioProcessingTapRef tap);
};

enum { kMTAudioProcessingTapInvalidArgumentErr = -12780 };

static CFTypeID tapID;

static void finalizeTap(CFTypeRef cf)
{
    MTAudioProcessingTapRef tap = cf;

    if (tap->finalize)
        tap->finalize(tap);
}

static const CFRuntimeClass tapClass = { 0, "MTAudioProcessingTap", NULL, NULL, finalizeTap, NULL, NULL, NULL, NULL };

static void registerTap(void) { tapID = _CFRuntimeRegisterClass(&tapClass); }

CFTypeID MTAudioProcessingTapGetTypeID(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;

    pthread_once(&once, registerTap);
    return tapID;
}

OSStatus MTAudioProcessingTapCreate(CFAllocatorRef allocator, const MTAudioProcessingTapCallbacks *callbacks, uint32_t flags,
                                    MTAudioProcessingTapRef *tapOut)
{
    if (tapOut)
        *tapOut = NULL;
    if (!tapOut || !callbacks || callbacks->version != 0 || !callbacks->process)
        return kMTAudioProcessingTapInvalidArgumentErr;

    struct opaqueMTAudioProcessingTap *tap = (void *)_CFRuntimeCreateInstance(allocator, MTAudioProcessingTapGetTypeID(),
        sizeof(*tap) - sizeof(CFRuntimeBase), NULL);
    if (!tap)
        return -108; // memFullErr
    tap->finalize = callbacks->finalize;
    if (callbacks->init)
        callbacks->init(tap, callbacks->clientInfo, &tap->storage);
    *tapOut = tap;
    return 0;
}

void *MTAudioProcessingTapGetStorage(MTAudioProcessingTapRef tap)
{
    return tap ? tap->storage : NULL;
}

// valid only inside the process callback, which never runs
OSStatus MTAudioProcessingTapGetSourceAudio(MTAudioProcessingTapRef tap, long frames, void *buffers, uint32_t *flagsOut,
                                            CMTimeRange *rangeOut, long *framesOut)
{
    if (framesOut)
        *framesOut = 0;
    return kMTAudioProcessingTapInvalidArgumentErr;
}
