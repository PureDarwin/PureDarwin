// NSFileWrapperExtensions.h - the icon of a file wrapper
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSFileWrapper.h>

@class NSImage;

@interface NSFileWrapper (NSFileWrapperExtensions)
- (NSImage *)icon;
- (void)setIcon:(NSImage *)icon;
@end
