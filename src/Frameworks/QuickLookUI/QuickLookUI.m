// QuickLookUI.m - no preview panel: callers asking for the shared one get nil
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface QLPreviewPanel : NSObject
@end

@implementation QLPreviewPanel
+ (instancetype)sharedPreviewPanel { return nil; }
+ (BOOL)sharedPreviewPanelExists { return NO; }
@end
