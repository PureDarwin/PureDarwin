// OSAKit.m - OSAScript and OSALanguage with no scripting languages installed
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// there is no AppleScript or JavaScript for Automation engine here: no language is available, a script keeps its source
// and compiling or running it fails with the error a Mac reports when the scripting components are missing
#import <Foundation/Foundation.h>

NSString *const OSAScriptErrorMessageKey = @"OSAScriptErrorMessage";
NSString *const OSAScriptErrorNumberKey = @"OSAScriptErrorNumber";
NSString *const OSAScriptErrorBriefMessageKey = @"OSAScriptErrorBriefMessage";

@interface OSALanguage : NSObject
+ (NSArray *)availableLanguages;
+ (OSALanguage *)languageForName:(NSString *)name;
+ (OSALanguage *)languageForScriptDataDescriptor:(id)descriptor;
+ (OSALanguage *)defaultLanguage;
- (NSString *)name;
@end

@implementation OSALanguage
+ (NSArray *)availableLanguages { return @[]; }
+ (OSALanguage *)languageForName:(NSString *)name { return nil; }
+ (OSALanguage *)languageForScriptDataDescriptor:(id)descriptor { return nil; }
+ (OSALanguage *)defaultLanguage { return nil; }
- (NSString *)name { return nil; }
@end

@interface OSAScript : NSObject <NSCopying> {
    NSString *_source;
    OSALanguage *_language;
}
- (instancetype)initWithSource:(NSString *)source;
- (instancetype)initWithSource:(NSString *)source language:(OSALanguage *)language;
- (instancetype)initWithContentsOfURL:(NSURL *)url error:(NSDictionary **)errorInfo;
- (NSString *)source;
- (OSALanguage *)language;
- (BOOL)isCompiled;
- (BOOL)compileAndReturnError:(NSDictionary **)errorInfo;
- (id)executeAndReturnError:(NSDictionary **)errorInfo;
@end

enum { kErrOSASystemError = -1750 };

static NSDictionary *unavailable(void)
{
    return @{ OSAScriptErrorMessageKey : @"The scripting component is not available on this system.",
              OSAScriptErrorBriefMessageKey : @"Scripting is not available.",
              OSAScriptErrorNumberKey : @(kErrOSASystemError) };
}

@implementation OSAScript
- (instancetype)initWithSource:(NSString *)source { return [self initWithSource:source language:nil]; }

- (instancetype)initWithSource:(NSString *)source language:(OSALanguage *)language
{
    if ((self = [super init])) {
        _source = [source copy];
        _language = [language retain];
    }
    return self;
}

- (instancetype)initWithContentsOfURL:(NSURL *)url error:(NSDictionary **)errorInfo
{
    NSString *text = url ? [NSString stringWithContentsOfURL:url encoding:NSUTF8StringEncoding error:NULL] : nil;

    if (text == nil) {
        [self release];
        if (errorInfo)
            *errorInfo = unavailable();
        return nil;
    }
    return [self initWithSource:text];
}

- (void)dealloc { [_source release]; [_language release]; [super dealloc]; }
- (id)copyWithZone:(NSZone *)zone { return [[OSAScript allocWithZone:zone] initWithSource:_source language:_language]; }
- (NSString *)source { return _source; }
- (OSALanguage *)language { return _language; }
- (BOOL)isCompiled { return NO; }

- (BOOL)compileAndReturnError:(NSDictionary **)errorInfo
{
    if (errorInfo)
        *errorInfo = unavailable();
    return NO;
}

- (id)executeAndReturnError:(NSDictionary **)errorInfo
{
    if (errorInfo)
        *errorInfo = unavailable();
    return nil;
}
@end
