// Speech.m - there is no recognizer, so authorization is denied and no locale is supported
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "Speech.h"

@implementation SFSpeechRecognitionRequest
@end

@implementation SFSpeechAudioBufferRecognitionRequest
- (void)appendAudioPCMBuffer:(id)audioPCMBuffer { }
- (void)endAudio { }
@end

@implementation SFTranscriptionSegment
- (NSString *)substring { return @""; }
- (NSTimeInterval)timestamp { return 0; }
- (NSTimeInterval)duration { return 0; }
- (float)confidence { return 0; }
@end

@implementation SFSpeechRecognizer
@synthesize delegate = _delegate;
+ (SFSpeechRecognizerAuthorizationStatus)authorizationStatus
{
    return SFSpeechRecognizerAuthorizationStatusDenied;
}
+ (void)requestAuthorization:(void (^)(SFSpeechRecognizerAuthorizationStatus))handler
{
    if (handler)
        dispatch_async(dispatch_get_global_queue(0, 0), ^{ handler(SFSpeechRecognizerAuthorizationStatusDenied); });
}
+ (NSSet *)supportedLocales { return [NSSet set]; }
- (instancetype)initWithLocale:(NSLocale *)locale
{
    [self release];
    return nil;
}
- (BOOL)isAvailable { return NO; }
- (NSLocale *)locale { return [NSLocale currentLocale]; }
@end
