/*
 * SettingsData.h - what the Settings panes read from the running system and write back to it.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <Foundation/Foundation.h>

// preference domains the panes change, read live by the apps that own them
extern NSString * const PDDockDomain;
extern NSString * const PDMenuBarDomain;

id PDPref(NSString *domain, NSString *key);
void PDSetPref(NSString *domain, NSString *key, id value);
// nil domain means the global domain every app reads, like AppleAccentColor
id PDGlobalPref(NSString *key);
void PDSetGlobalPref(NSString *key, id value);
// window rounding and shadows default to on, the compositor hears changes through notify(3)
BOOL PDWindowStyleEnabled(NSString *key);
void PDPushWindowStyle(void);
NSArray *PDWindowShadowNames(void);
NSUInteger PDWindowShadowChoice(void);
void PDSetWindowShadowChoice(NSUInteger choice);
// the switches of com.apple.universalaccess, the keys macOS uses, running apps and the compositor follow at once
BOOL PDAccessibilityEnabled(NSString *key);
void PDSetAccessibility(NSString *key, BOOL on);
// a number of the same domain, 0 when it was never chosen, and nil goes back to the usual one
double PDAccessibilityNumber(NSString *key);
void PDSetAccessibilityNumber(NSString *key, NSNumber *value);
// Tab reaches every control, and the menu bar and the Dock have a key
BOOL PDKeyboardNavigation(void);
void PDSetKeyboardNavigation(BOOL on);
// KeyRepeat or InitialKeyRepeat, in steps of 15 ms, nil for the usual one
void PDSetKeyRepeat(NSString *key, NSNumber *steps);

NSString *PDSystemVersion(void);
NSString *PDBuildVersion(void);
// the plist's ProductName, PureDarwin on PD and Argon on Linux
NSString *PDProductName(void);
NSString *PDKernelVersion(void);
NSString *PDXNUTag(void);
NSString *PDProcessor(void);
NSString *PDMemory(void);
NSString *PDGraphics(void);
NSString *PDHostName(void);
NSString *PDBootArgs(void);
NSString *PDStartupDisk(void);
NSString *PDTimeZone(void);
NSArray *PDTimeZoneChoices(void);
int PDSetTimeZone(NSString *name);
int PDSetTimeZoneAsAdmin(NSString *name);

// names of every running process, for the running dots and status lights
NSSet *PDRunningProcesses(void);

// @{ label, what, path, disabled, running, locked }
NSArray *PDLaunchDaemons(void);
BOOL PDSetDaemonDisabled(NSString *path, BOOL disabled);

// @{ name, family, state }
NSArray *PDKernelExtensions(void);

// @[ name, detail ] pairs
NSArray *PDNetworkInterfaces(void);
NSArray *PDNameServers(void);
NSArray *PDAudioDevices(void);
NSArray *PDInputDevices(void);
// nil when there is no battery
NSDictionary *PDBattery(void);
// ask, shutdown or nothing. Setting it asks for an administrator's password, 0 or an errno (pdsys.h)
NSString *PDPowerButton(void);
int PDSetPowerButton(NSString *value);
NSDictionary *PDAccount(void);

// the compositor's render device choices, @[ value, name ] with "auto" first, and the one in use
NSArray *PDRenderChoices(void);
NSString *PDRenderChoice(void);
// writes GPU= to /Library/Preferences/org.puredarwin.argon.conf, "auto" removes it
// 0 or an errno, EACCES when only an administrator may: PDSetRenderChoiceAsAdmin then asks for a password
int PDSetRenderChoice(NSString *value);
int PDSetRenderChoiceAsAdmin(NSString *value);
// the pointer speed neuswc reads from POINTER_SPEED= in the same file, 1 by default; it applies
// within a second, no restart. The setters return as the render choice ones do
double PDPointerSpeed(void);
int PDSetPointerSpeed(double speed);
int PDSetPointerSpeedAsAdmin(double speed);
// ends the desktop session and has launchd start it again, from a process outside it
BOOL PDRestartSession(void);

// mounts the EFI partition, rewrites boot-args.txt and unmounts, nil on success or the reason it failed
NSString *PDWriteBootArgs(NSString *args);
