// NSSpeechSynthesizer.h - text to speech
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <AppKit/AppKitExport.h>

@class NSString, NSArray, NSDictionary, NSMutableDictionary, NSURL, NSError;

typedef NSString *NSSpeechSynthesizerVoiceName;
typedef NSString *NSVoiceAttributeKey;

APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceName;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceIdentifier;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceAge;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceGender;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceDemoText;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceLocaleIdentifier;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceSupportedCharacters;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceIndividuallySpokenCharacters;
APPKIT_EXPORT NSVoiceAttributeKey const NSVoiceLanguage;
APPKIT_EXPORT NSString * const NSVoiceGenderNeuter;
APPKIT_EXPORT NSString * const NSVoiceGenderMale;
APPKIT_EXPORT NSString * const NSVoiceGenderFemale;

APPKIT_EXPORT NSString *const NSSpeechPitchBaseProperty;
APPKIT_EXPORT NSString *const NSSpeechPitchModProperty;
APPKIT_EXPORT NSString *const NSSpeechInputModeProperty;
APPKIT_EXPORT NSString *const NSSpeechNumberModeProperty;
APPKIT_EXPORT NSString *const NSSpeechRateProperty;
APPKIT_EXPORT NSString *const NSSpeechVolumeProperty;
APPKIT_EXPORT NSString *const NSSpeechResetProperty;
APPKIT_EXPORT NSString *const NSSpeechCurrentVoiceProperty;
APPKIT_EXPORT NSString *const NSSpeechCommandDelimiterProperty;
APPKIT_EXPORT NSString *const NSSpeechOutputToFileURLProperty;
APPKIT_EXPORT NSString *const NSSpeechRecentSyncProperty;
APPKIT_EXPORT NSString *const NSSpeechPhonemeSymbolsProperty;
APPKIT_EXPORT NSString *const NSSpeechErrorsProperty;
APPKIT_EXPORT NSString *const NSSpeechSynthesizerInfoProperty;
APPKIT_EXPORT NSString *const NSSpeechModeText;
APPKIT_EXPORT NSString *const NSSpeechModePhoneme;
APPKIT_EXPORT NSString *const NSSpeechStatusOutputBusy;
APPKIT_EXPORT NSString *const NSSpeechStatusNumberOfCharactersLeft;
APPKIT_EXPORT NSString *const NSSpeechStatusPhonemeCode;
APPKIT_EXPORT NSString *const NSSpeechCharacterModeProperty;
APPKIT_EXPORT NSString *const NSSpeechStatusProperty;
APPKIT_EXPORT NSString *const NSSpeechModeNormal;
APPKIT_EXPORT NSString *const NSSpeechModeLiteral;
APPKIT_EXPORT NSString *const NSSpeechStatusOutputPaused;

@protocol NSSpeechSynthesizerDelegate;

// PureDarwin installs no synthesis voices: none are available, the default synthesizer exists but
// cannot speak, and asking for a named voice gives nil as it does on macOS for a voice not installed
@interface NSSpeechSynthesizer : NSObject {
    NSString *_voice;
    id _delegate;
    float _rate, _volume;
    NSMutableDictionary *_properties;
}

- (instancetype)initWithVoice:(NSSpeechSynthesizerVoiceName)voice;

- (BOOL)startSpeakingString:(NSString *)string;
- (BOOL)startSpeakingString:(NSString *)string toURL:(NSURL *)url;
- (void)stopSpeaking;
- (void)pauseSpeakingAtBoundary:(NSUInteger)boundary;
- (void)continueSpeaking;

@property (getter=isSpeaking, readonly) BOOL speaking;
@property (assign) id <NSSpeechSynthesizerDelegate> delegate;
- (NSSpeechSynthesizerVoiceName)voice;
- (BOOL)setVoice:(NSSpeechSynthesizerVoiceName)voice;
@property float rate;
@property float volume;
// for the properties above, one this synthesizer does not have gives an error
- (id)objectForProperty:(NSString *)property error:(NSError **)outError;
- (BOOL)setObject:(id)object forProperty:(NSString *)property error:(NSError **)outError;
@property BOOL usesFeedbackWindow;

+ (BOOL)isAnyApplicationSpeaking;
+ (NSSpeechSynthesizerVoiceName)defaultVoice;
+ (NSArray *)availableVoices;
+ (NSDictionary *)attributesForVoice:(NSSpeechSynthesizerVoiceName)voice;

@end

@protocol NSSpeechSynthesizerDelegate <NSObject>
@optional
- (void)speechSynthesizer:(NSSpeechSynthesizer *)sender didFinishSpeaking:(BOOL)finishedSpeaking;
@end
