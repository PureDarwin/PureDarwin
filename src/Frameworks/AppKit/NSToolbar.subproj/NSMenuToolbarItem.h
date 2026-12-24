// NSMenuToolbarItem.h - a toolbar item that shows a menu
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSToolbarItem.h>

@class NSMenu;

@interface NSMenuToolbarItem : NSToolbarItem {
    NSMenu *_menu;
    BOOL _showsIndicator;
}
@property (strong) NSMenu *menu;
@property BOOL showsIndicator;
@end
