// AVKit.h - a player view with no media pipeline behind it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

@interface AVPlayerView : NSView
@property (retain) id player;
@property NSInteger controlsStyle;
@property (copy) NSString *videoGravity;
@property BOOL showsFullScreenToggleButton;
@end
