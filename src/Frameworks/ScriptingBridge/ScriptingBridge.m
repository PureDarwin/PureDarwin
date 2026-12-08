// ScriptingBridge.m - no application can be scripted, so every lookup returns nil as for an app without a dictionary
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "ScriptingBridge.h"

@implementation SBObject
@end

@implementation SBApplication
+ (instancetype)applicationWithBundleIdentifier:(NSString *)ident { return nil; }
+ (instancetype)applicationWithURL:(NSURL *)url { return nil; }
+ (instancetype)applicationWithProcessIdentifier:(pid_t)pid { return nil; }
- (BOOL)isRunning { return NO; }
- (void)activate { }
@end
