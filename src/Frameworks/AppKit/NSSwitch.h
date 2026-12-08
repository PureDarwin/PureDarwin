/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSControl.h>
#import <AppKit/NSCell.h>

/* An on and off control, drawn as a track with a knob that slides to the on side. */
@interface NSSwitch : NSControl {
    NSControlStateValue _switchState;
}

@property NSControlStateValue state;

@end
