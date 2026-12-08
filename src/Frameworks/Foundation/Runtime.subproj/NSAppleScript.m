// NSAppleScript.m - AppleScript source held as text, with no scripting engine to compile or run it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Nothing here compiles or runs a script: those calls fail with errOSASystemError, the error a
// Mac reports when the scripting components are not available. Source loads from a file as text.
#import <Foundation/NSAppleScript.h>
#import <Foundation/NSString.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSValue.h>

NSString *const NSAppleScriptErrorMessage = @"NSAppleScriptErrorMessage";
NSString *const NSAppleScriptErrorNumber = @"NSAppleScriptErrorNumber";
NSString *const NSAppleScriptErrorAppName = @"NSAppleScriptErrorAppName";
NSString *const NSAppleScriptErrorBriefMessage = @"NSAppleScriptErrorBriefMessage";
NSString *const NSAppleScriptErrorRange = @"NSAppleScriptErrorRange";

enum { kErrOSASystemError = -1750 };

static void reportUnavailable(NSDictionary **errorInfo)
{
    if (errorInfo == NULL)
        return;
    *errorInfo = [NSDictionary dictionaryWithObjectsAndKeys:
        @"AppleScript is not available on this system.", NSAppleScriptErrorMessage,
        @"AppleScript is not available.", NSAppleScriptErrorBriefMessage,
        [NSNumber numberWithInt:kErrOSASystemError], NSAppleScriptErrorNumber, nil];
}

@implementation NSAppleScript

- (instancetype)initWithSource:(NSString *)source
{
    if ((self = [super init]) != nil)
        _source = [source copy];
    return self;
}

- (instancetype)initWithContentsOfURL:(NSURL *)url error:(NSDictionary **)errorInfo
{
    NSString *text = url != nil ? [NSString stringWithContentsOfURL:url encoding:NSUTF8StringEncoding error:NULL] : nil;

    if (text == nil) {
        // a compiled .scpt is not text and needs the engine to read
        [self release];
        if (errorInfo != NULL)
            *errorInfo = [NSDictionary dictionaryWithObjectsAndKeys:
                @"The script could not be read.", NSAppleScriptErrorMessage,
                [NSNumber numberWithInt:kErrOSASystemError], NSAppleScriptErrorNumber, nil];
        return nil;
    }
    return [self initWithSource:text];
}

- (void)dealloc
{
    [_source release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    return [[NSAppleScript allocWithZone:zone] initWithSource:_source];
}

- (NSString *)source
{
    return _source;
}

- (BOOL)isCompiled
{
    return NO;
}

- (BOOL)compileAndReturnError:(NSDictionary **)errorInfo
{
    reportUnavailable(errorInfo);
    return NO;
}

- (NSAppleEventDescriptor *)executeAndReturnError:(NSDictionary **)errorInfo
{
    reportUnavailable(errorInfo);
    return nil;
}

- (NSAppleEventDescriptor *)executeAppleEvent:(NSAppleEventDescriptor *)event error:(NSDictionary **)errorInfo
{
    reportUnavailable(errorInfo);
    return nil;
}

@end
