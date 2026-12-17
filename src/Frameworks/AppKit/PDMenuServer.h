// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// the menu bar server protocol shared by AppKit and MenuBar.app, carried over distributed objects
#import <Foundation/Foundation.h>

#define PDMenuServerName @"org.puredarwin.MenuServer"
#define PDMenuClientNameFormat @"org.puredarwin.MenuClient.%d"
// posted by a menu bar that has just started serving, so running apps publish to it again
#define PDMenuServerStartedNotification @"org.puredarwin.MenuServer.started"

// menuData is a plist tree of title and items, each item has title, isSeparator, enabled, state,
// keyEquivalent, keyEquivalentModifierMask and an optional submenu
@protocol PDMenuServer
- (oneway void)updateMenuForWindow:(bycopy NSNumber *)windowId
                          menuData:(bycopy NSDictionary *)menuData
                        clientName:(bycopy NSString *)clientName;
// the client's window took keyboard focus, so its menus become the bar's
- (oneway void)activateClient:(bycopy NSString *)clientName
                    forWindow:(bycopy NSNumber *)windowId;
// the client's NSStatusItems, all of them each time, each a dictionary with id, and as set title, image
// (TIFF data), imageSize, template, toolTip, enabled, visible, length and menu (as menuData)
- (oneway void)updateStatusItems:(bycopy NSArray *)items
                      clientName:(bycopy NSString *)clientName;
@end

// indexPath addresses an item in the menu as published
@protocol PDMenuClient
- (oneway void)activateMenuItemAtPath:(NSArray *)indexPath
                            forWindow:(NSNumber *)windowId;
- (oneway void)requestMenuUpdateForWindow:(NSNumber *)windowId;
- (bycopy id)validateMenuStateForWindow:(NSNumber *)windowId;
// the Dock asks a running app to come forward, it raises its front window
- (oneway void)activateApplicationFromDock;
// a click on a status item: no indexPath sends the item's action, one picks that item of its menu
- (oneway void)activateStatusItem:(NSNumber *)itemId menuPath:(NSArray *)indexPath;
// the status item's menu as it is now, after its delegate has updated it, nil without one
- (bycopy id)menuForStatusItem:(NSNumber *)itemId;
@end
