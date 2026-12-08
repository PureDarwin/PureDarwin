// AVKit.m - AVPlayerView is an empty view, AVFoundation here has no player to show
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "AVKit.h"

@implementation AVPlayerView {
    BOOL _pdAllowsPictureInPicture;
}
@synthesize player = _player, controlsStyle = _controlsStyle, videoGravity = _videoGravity,
    showsFullScreenToggleButton = _showsFullScreenToggleButton;

// picture in picture needs a player to show, which AVFoundation here has not got: the flag is only kept
- (BOOL)allowsPictureInPicturePlayback
{
    return _pdAllowsPictureInPicture;
}

- (void)setAllowsPictureInPicturePlayback:(BOOL)allows
{
    _pdAllowsPictureInPicture = allows;
}
- (void)dealloc
{
    [_player release];
    [_videoGravity release];
    [super dealloc];
}
@end
