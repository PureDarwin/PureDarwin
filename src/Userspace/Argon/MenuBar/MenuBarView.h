/*
 * MenuBarView.h - draws the bar and pops up the menus.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>

#define MenuBarHeight 26

@class MenuBarView;

@protocol MenuBarViewDelegate
- (void)menuBarView:(MenuBarView *)view pickedPath:(NSArray *)path;
// an app's status item: its menu as the app has it now, and a click on it or one of its menu's items
- (NSDictionary *)menuBarView:(MenuBarView *)view menuForStatusItem:(NSDictionary *)item;
- (void)menuBarView:(MenuBarView *)view activateStatusItem:(NSDictionary *)item path:(NSArray *)path;
@end

@class PDKeyCatcher;

@interface MenuBarView : NSView {
    id<MenuBarViewDelegate> _delegate;
    NSDictionary *_menuData;
    NSMutableArray *_titleRects;
    NSImage *_beak;
    NSArray *_status;
    // the apps' status items, oldest first, each with its client and its image as an NSImage
    NSArray *_appItems;
    NSInteger _openAppItem;
    NSInteger _open;
    NSPanel *_lookoutWindow;
    NSTextField *_lookoutField;
    NSMutableArray *_lookoutResults;
    NSInteger _lookoutSelection;
    PDKeyCatcher *_catcher;
}

- (void)setDelegate:(id<MenuBarViewDelegate>)delegate;
- (void)setMenuData:(NSDictionary *)menuData;
- (void)setStatusItems:(NSArray *)items;
- (void)tick:(NSTimer *)timer;
// Command-Space: opens Lookout, or closes it when it is already up
- (void)toggleLookout;
// Control-F2: the arrow keys go through the titles, or the keyboard goes back to the app
- (void)toggleKeys;

@end
