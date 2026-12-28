// BrightnessMenu.h - the brightness slider under the menu bar's sun, and what the brightness keys show
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

// posted on the main thread when a panel appears or its level changes
extern NSString *const BrightnessChangedNotification;

@interface BrightnessMenu : NSObject
+ (BrightnessMenu *)shared;
// a built-in screen whose level can be set, without one the bar has no sun
- (BOOL)present;
// opens under the glyph whose left edge is at x in screen points, or closes when it is already open
- (void)toggleAtX:(CGFloat)x;
- (BOOL)isOpen;
- (void)close;
@end

// the sun in r, its rays grow with level, 0 to 1
void BrightnessDrawSun(NSRect r, CGFloat level, NSColor *ink);
