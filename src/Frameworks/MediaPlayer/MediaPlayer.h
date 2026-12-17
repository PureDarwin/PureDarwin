// MediaPlayer.h - MediaPlayer public declarations
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#pragma once

#import <Foundation/Foundation.h>
#import <AppKit/AppKit.h>

extern NSString *const MPMediaItemPropertyTitle;
extern NSString *const MPMediaItemPropertyArtist;
extern NSString *const MPMediaItemPropertyAlbumTitle;
extern NSString *const MPMediaItemPropertyArtwork;
extern NSString *const MPMediaItemPropertyPlaybackDuration;
extern NSString *const MPNowPlayingInfoPropertyElapsedPlaybackTime;
extern NSString *const MPNowPlayingInfoPropertyPlaybackRate;
extern NSString *const MPNowPlayingInfoPropertyMediaType;
extern NSString *const MPNowPlayingInfoPropertyCurrentPlaybackDate;

typedef NS_ENUM(NSUInteger, MPNowPlayingPlaybackState) {
    MPNowPlayingPlaybackStateUnknown = 0,
    MPNowPlayingPlaybackStatePlaying = 1,
    MPNowPlayingPlaybackStatePaused = 2,
    MPNowPlayingPlaybackStateStopped = 3,
    MPNowPlayingPlaybackStateInterrupted = 4,
};

typedef NS_ENUM(NSInteger, MPRemoteCommandHandlerStatus) {
    MPRemoteCommandHandlerStatusSuccess = 0,
    MPRemoteCommandHandlerStatusNoSuchContent = 100,
    MPRemoteCommandHandlerStatusNoActionableNowPlayingItem = 110,
    MPRemoteCommandHandlerStatusCommandFailed = 200,
};

@interface MPMediaItemArtwork : NSObject
- (instancetype)initWithBoundsSize:(CGSize)boundsSize requestHandler:(NSImage *(^)(CGSize size))requestHandler;
- (instancetype)initWithImage:(NSImage *)image;
@property (readonly) CGRect bounds;
- (NSImage *)imageWithSize:(CGSize)size;
@end

@interface MPNowPlayingInfoCenter : NSObject
+ (MPNowPlayingInfoCenter *)defaultCenter;
@property (copy) NSDictionary<NSString *, id> *nowPlayingInfo;
@property MPNowPlayingPlaybackState playbackState;
@end

@class MPRemoteCommand;

@interface MPRemoteCommandEvent : NSObject
@property (readonly) MPRemoteCommand *command;
@property (readonly) NSTimeInterval timestamp;
@end

@interface MPChangePlaybackPositionCommandEvent : MPRemoteCommandEvent
@property (readonly) NSTimeInterval positionTime;
@end

@interface MPRemoteCommand : NSObject
@property (getter=isEnabled) BOOL enabled;
- (void)addTarget:(id)target action:(SEL)action;
- (void)removeTarget:(id)target action:(SEL)action;
- (void)removeTarget:(id)target;
- (id)addTargetWithHandler:(MPRemoteCommandHandlerStatus (^)(MPRemoteCommandEvent *event))handler;
@end

@interface MPChangePlaybackPositionCommand : MPRemoteCommand
@end

@interface MPSkipIntervalCommand : MPRemoteCommand
@property (copy) NSArray<NSNumber *> *preferredIntervals;
@end

@interface MPRemoteCommandCenter : NSObject
+ (MPRemoteCommandCenter *)sharedCommandCenter;
@property (readonly) MPRemoteCommand *pauseCommand;
@property (readonly) MPRemoteCommand *playCommand;
@property (readonly) MPRemoteCommand *stopCommand;
@property (readonly) MPRemoteCommand *togglePlayPauseCommand;
@property (readonly) MPRemoteCommand *nextTrackCommand;
@property (readonly) MPRemoteCommand *previousTrackCommand;
@property (readonly) MPSkipIntervalCommand *skipForwardCommand;
@property (readonly) MPSkipIntervalCommand *skipBackwardCommand;
@property (readonly) MPRemoteCommand *seekForwardCommand;
@property (readonly) MPRemoteCommand *seekBackwardCommand;
@property (readonly) MPChangePlaybackPositionCommand *changePlaybackPositionCommand;
@end
