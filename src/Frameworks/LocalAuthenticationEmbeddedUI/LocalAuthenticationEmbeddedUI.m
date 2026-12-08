// LocalAuthenticationEmbeddedUI.m - the authentication view, an empty view since there is no biometric sensor
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

@interface LAAuthenticationView : NSView
@end

@implementation LAAuthenticationView
- (instancetype)initWithContext:(id)context { return [self initWithFrame:NSZeroRect]; }
- (instancetype)initWithContext:(id)context controlSize:(NSControlSize)size { return [self initWithFrame:NSZeroRect]; }
@end
