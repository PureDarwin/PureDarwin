/*
 * SettingsView.h - the Settings window: home tiles, panes, breadcrumbs and search.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>

@interface SettingsView : NSView {
    NSString *_pane;
    NSMutableArray *_history;
    NSMutableString *_search;
    BOOL _searchActive;
    CGFloat _scroll;
    CGFloat _contentHeight;
    NSMutableArray *_hits;
    id _drag;
    // the control that has the keyboard, counted in _hits, -1 for none
    NSInteger _focus;
    NSString *_message;
    NSArray *_daemons;
    NSArray *_kexts;
    NSMutableArray *_bootArgs;
    NSArray *_displayModes;
    // the main display's modes from its DRM framebuffer, and the confirmation after a switch
    NSArray *_drmModes;
    NSString *_drmKey;
    NSString *_displayIdentity;
    BOOL _drmFixed;
    uint64_t _drmEntry;
    NSDictionary *_keepMode, *_revertMode;
    // a display the compositor switches: its key, and whether the mode waiting for Keep is one of its modes
    NSString *_compositorKey;
    BOOL _keepCompositor;
    NSTimer *_revertTimer;
    int _revertLeft;
    NSRect _dirty;
    BOOL _wifiDetails;
    NSTimer *_wifiScan;
    NSArray *_accounts;
    NSArray *_groups;
    NSString *_authUser, *_authPassword;
}
- (void)showPane:(NSString *)pane;
- (IBAction)goBack:(id)sender;
- (IBAction)goHome:(id)sender;
- (IBAction)find:(id)sender;
@end
