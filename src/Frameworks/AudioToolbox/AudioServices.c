// AudioServices.c - system sounds with no sound player: a sound can not be created, playing an unknown ID does nothing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <AudioToolbox/AudioToolbox.h>

enum { kAudioServicesSystemSoundUnspecifiedError = -1500 };

OSStatus AudioServicesCreateSystemSoundID(CFURLRef inFileURL, SystemSoundID *outSystemSoundID)
{
    if (outSystemSoundID)
        *outSystemSoundID = 0;
    return inFileURL && outSystemSoundID ? kAudioServicesSystemSoundUnspecifiedError : kAudio_ParamError;
}

OSStatus AudioServicesDisposeSystemSoundID(SystemSoundID inSystemSoundID)
{
    return kAudioServicesSystemSoundUnspecifiedError;
}

void AudioServicesPlaySystemSound(SystemSoundID inSystemSoundID)
{
}

void AudioServicesPlayAlertSound(SystemSoundID inSystemSoundID)
{
}

OSStatus AudioServicesAddSystemSoundCompletion(SystemSoundID sound, CFRunLoopRef runLoop, CFStringRef mode,
                                               AudioServicesSystemSoundCompletionProc completion, void *clientData)
{
    return completion ? kAudioServicesSystemSoundUnspecifiedError : kAudio_ParamError;
}

void AudioServicesRemoveSystemSoundCompletion(SystemSoundID sound)
{
}
