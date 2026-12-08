// ScriptingBridge.h - scriptable application objects for a system without Apple events to send
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface SBObject : NSObject
@end

@interface SBApplication : SBObject
+ (instancetype)applicationWithBundleIdentifier:(NSString *)ident;
+ (instancetype)applicationWithURL:(NSURL *)url;
+ (instancetype)applicationWithProcessIdentifier:(pid_t)pid;
@property (readonly, getter=isRunning) BOOL running;
- (void)activate;
@end
