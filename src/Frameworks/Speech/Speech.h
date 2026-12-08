// Speech.h - speech recognition that is never authorized
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, SFSpeechRecognizerAuthorizationStatus) {
    SFSpeechRecognizerAuthorizationStatusNotDetermined = 0,
    SFSpeechRecognizerAuthorizationStatusDenied = 1,
    SFSpeechRecognizerAuthorizationStatusRestricted = 2,
    SFSpeechRecognizerAuthorizationStatusAuthorized = 3,
};

@interface SFSpeechRecognitionRequest : NSObject
@property BOOL shouldReportPartialResults;
@end
@interface SFSpeechAudioBufferRecognitionRequest : SFSpeechRecognitionRequest
- (void)appendAudioPCMBuffer:(id)audioPCMBuffer;
- (void)endAudio;
@end
@interface SFTranscriptionSegment : NSObject
@property (readonly, copy) NSString *substring;
@property (readonly) NSTimeInterval timestamp;
@property (readonly) NSTimeInterval duration;
@property (readonly) float confidence;
@end

@interface SFSpeechRecognizer : NSObject
+ (SFSpeechRecognizerAuthorizationStatus)authorizationStatus;
+ (void)requestAuthorization:(void (^)(SFSpeechRecognizerAuthorizationStatus status))handler;
+ (NSSet *)supportedLocales;
- (instancetype)initWithLocale:(NSLocale *)locale;
@property (readonly, getter=isAvailable) BOOL available;
@property (readonly, copy) NSLocale *locale;
@property (assign) id delegate;
@end
