// AVFAudio.m - Audio settings keys for AVFAudio
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

@class NSString;

// the format keys are in AVFoundation, which this framework re-exports: programs look in either
NSString *const AVEncoderAudioQualityKey = @"AVEncoderAudioQualityKey";
NSString *const AVAudioSessionInterruptionNotification = @"AVAudioSessionInterruptionNotification";
NSString *const AVAudioSessionInterruptionTypeKey = @"AVAudioSessionInterruptionTypeKey";
NSString *const AVAudioSessionInterruptionOptionKey = @"AVAudioSessionInterruptionOptionKey";
