// NSAppleScript.h - AppleScript source held as text, with no scripting engine to compile or run it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// a script keeps its source, compiling and executing report the error a system without the OSA components gives
#import <Foundation/NSObject.h>

@class NSString, NSDictionary, NSURL, NSAppleEventDescriptor;

NS_ASSUME_NONNULL_BEGIN


FOUNDATION_EXPORT NSString *const NSAppleScriptErrorMessage;
FOUNDATION_EXPORT NSString *const NSAppleScriptErrorNumber;
FOUNDATION_EXPORT NSString *const NSAppleScriptErrorAppName;
FOUNDATION_EXPORT NSString *const NSAppleScriptErrorBriefMessage;
FOUNDATION_EXPORT NSString *const NSAppleScriptErrorRange;

@interface NSAppleScript : NSObject <NSCopying> {
    NSString *_source;
}
- (instancetype)initWithContentsOfURL:(NSURL *)url error:(NSDictionary **)errorInfo;
- (instancetype)initWithSource:(NSString *)source;
- (NSString *)source;
- (BOOL)isCompiled;
- (BOOL)compileAndReturnError:(NSDictionary **)errorInfo;
- (NSAppleEventDescriptor *)executeAndReturnError:(NSDictionary **)errorInfo;
- (NSAppleEventDescriptor *)executeAppleEvent:(NSAppleEventDescriptor *)event error:(NSDictionary **)errorInfo;
@end


NS_ASSUME_NONNULL_END
