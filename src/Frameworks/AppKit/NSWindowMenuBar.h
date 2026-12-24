/*
 * NSWindowMenuBar.h - the main menu as a strip inside a window, for sessions without a menu bar service.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/NSWindow.h>

// frame and content rects with the border only, no menu strip or toolbar
NSRect PDFrameRectForContentRectBorder(NSRect contentRect, NSWindowStyleMask styleMask);
NSRect PDContentRectForFrameRectBorder(NSRect frameRect, NSWindowStyleMask styleMask);
// the height the strip takes from a window of this class and style while in-window menus are on, given its title bar height
CGFloat PDMenuStripExtraForStyle(Class windowClass, NSWindowStyleMask styleMask, CGFloat titleHeight);
// set while the session has no menu bar service and windows carry the strip
void PDSetInWindowMenusActive(BOOL on);
BOOL PDInWindowMenusActive(void);

@interface NSWindow (PDInWindowMenu)
// the height the strip adds to the frame, 0 while the window has none
- (CGFloat)_pdMenuStripExtra;
- (CGFloat)_pdBottomAccessoryHeight;
// the strip view, or nil
- (NSView *)_pdMenuStrip;
// whether this kind of window carries the strip: titled, ordinary and not a panel or sheet
- (BOOL)_pdWantsMenuStrip;
// puts the strip in or takes it out, growing or shrinking the frame so the content keeps its size
- (void)_pdSetMenuStrip:(BOOL)on;
@end
