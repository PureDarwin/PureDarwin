// LoginStyle.h - the login screen's look, shared by loginwindow and SecurityAgent
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef LOGINSTYLE_H
#define LOGINSTYLE_H

#import <AppKit/AppKit.h>

NSColor *LWRGBA(int r, int g, int b, CGFloat a);
NSColor *LWWhite(CGFloat a);
// a named font, the system font when it is missing
NSFont *LWFont(NSString *name, CGFloat size);
// the shadow the demo puts under all text on the picture, 0 1px blur at alpha
NSShadow *LWTextShadow(CGFloat blur, CGFloat alpha);
// macOS's AppleAccentColor numbers, blue by default
NSColor *LWAccentColor(id value);
// one or two letters of a name, "?" for none
NSString *LWInitials(NSString *name);

// a picture scaled to fill w x h and blurred, the frosted wall behind the login screen
NSImage *LWFrosted(NSImage *picture, int w, int h);
// the round face: a photo, or the initials of name on the terracotta disc, with its shadow and ring
void LWDrawFace(NSRect r, NSImage *photo, NSString *name, CGFloat alpha);
// frosted round control, the demo's glass with its half-pixel edge
void LWGlass(NSBezierPath *path, BOOL dark);
// the pill-shaped field: glass, an accent ring when ring is not nil, and text (or the placeholder, dimmer)
// clipped to the pill less right on the right, scrolled so its end stays in view. Flipped views only.
void LWDrawField(NSRect field, NSString *text, NSString *placeholder, BOOL secure, NSColor *ring, BOOL dark,
    CGFloat alpha, CGFloat right);
// the shake's sideways offset t seconds into it, 0 once it is over (LW_SHAKE_SECONDS long)
#define LW_SHAKE_SECONDS 0.4
CGFloat LWShakeOffset(NSTimeInterval t);

#endif
