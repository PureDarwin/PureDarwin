// BatteryMenu.h - the battery extra: a glyph whose fill follows the charge, and its menu
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

// posted on the main thread whenever the power sources or the percentage setting change
extern NSString *const BatteryChangedNotification;

@interface BatteryMenu : NSObject
+ (BatteryMenu *)shared;
// a battery is present, the bar leaves the item out entirely otherwise
- (BOOL)present;
// the width of the item's slot without its padding, the glyph plus the percentage when that is shown
- (CGFloat)contentWidthWithFont:(NSFont *)font;
// draws the glyph and the percentage text into rect, ink is the bar's text colour
- (void)drawInRect:(NSRect)rect ink:(NSColor *)ink font:(NSFont *)font;
// the menu the bar pops up under the item
- (NSMenu *)menu;
@end
