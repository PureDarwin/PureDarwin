// PowerAsk.h - the question before the machine goes down, for the power button and the menu bar
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

// pdpowerd's end, root only
#define POWER_SOCKET "/var/run/org.puredarwin.loginwindow.power"
// the menu bar's Restart and Shut Down, "restart" or "shutdown" and a newline
#define POWER_MENU_SOCKET "/var/run/org.puredarwin.loginwindow.menu"

@protocol PowerAskOwner
// where the compositor listens
- (NSString *)socketPath;
// the person whose session is on the screen, 0 at the login screen
- (uid_t)sessionPerson;
// the look of that person, or of the one the login screen shows
- (BOOL)darkLook;
- (int)accentNumber;
// ends the session if there is one, then the machine goes down
- (void)goDown:(BOOL)restart;
@end

@interface PowerAsk : NSObject
- (id)initWithOwner:(id<PowerAskOwner>)owner;
@end
