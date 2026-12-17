/*
 * Copyright (C) 2026, Samuel Zormeister.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSError.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSString.h>
#include <CoreFoundation/CFString.h>
#include <CoreFoundation/CFError.h>
#include <CoreFoundation/ForFoundationOnly.h>

NSErrorDomain const NSCocoaErrorDomain = @"NSCocoaErrorDomain";
NSErrorDomain const NSPOSIXErrorDomain = @"NSPOSIXErrorDomain";
NSErrorDomain const NSOSStatusErrorDomain = @"NSOSStatusErrorDomain";
NSErrorDomain const NSMachErrorDomain = @"NSMachErrorDomain";

NSErrorUserInfoKey const NSLocalizedDescriptionKey = @"NSLocalizedDescription";
NSErrorUserInfoKey const NSLocalizedFailureReasonErrorKey = @"NSLocalizedFailureReason";
NSErrorUserInfoKey const NSLocalizedRecoverySuggestionErrorKey = @"NSLocalizedRecoverySuggestion";
NSErrorUserInfoKey const NSLocalizedRecoveryOptionsErrorKey = @"NSLocalizedRecoveryOptions";
NSErrorUserInfoKey const NSRecoveryAttempterErrorKey = @"NSRecoveryAttempter";
NSErrorUserInfoKey const NSUnderlyingErrorKey = @"NSUnderlyingError";
NSErrorUserInfoKey const NSFilePathErrorKey = @"NSFilePathErrorKey";
NSErrorUserInfoKey const NSURLErrorKey = @"NSURL";

@implementation NSError {
    NSString *_domain;
    NSInteger _code;
    NSDictionary *_userInfo;
}

+ (instancetype)errorWithDomain:(NSString *)domain code:(NSInteger)code {
    return [self errorWithDomain:domain code:code userInfo:nil];
}

+ (instancetype)errorWithDomain:(NSString *)domain
                           code:(NSInteger)code
                       userInfo:(NSDictionary *)userInfo {
    return [[[self alloc] initWithDomain:domain code:code userInfo:userInfo] autorelease];
}

- (instancetype)initWithDomain:(NSString *)domain
                          code:(NSInteger)code
                      userInfo:(NSDictionary *)userInfo {
    self = [super init];
    if (self != nil) {
        _domain = [domain copy];
        _code = code;
        _userInfo = [userInfo retain];
    }
    return self;
}

- (void)dealloc {
    [_domain release];
    [_userInfo release];
    [super dealloc];
}

- (NSDictionary *)userInfo {
    return _userInfo;
}

- (NSInteger)code {
    return _code;
}

- (NSString *)domain {
    return _domain;
}
// through the accessors: the Swift runtime subclass keeps its error elsewhere and leaves these ivars unset

- (NSString *)localizedDescription {
    NSString *provided = [[self userInfo] objectForKey:NSLocalizedDescriptionKey];

    if (provided != nil) {
        return provided;
    }
    return (NSString *)CFAutorelease(CFStringCreateWithFormat(kCFAllocatorDefault, NULL,
                                                CFSTR("%@ error %ld"),
                                                (CFStringRef)[self domain], (long)[self code]));
}

- (NSString *)localizedFailureReason {
    return [[self userInfo] objectForKey:NSLocalizedFailureReasonErrorKey];
}

- (NSString *)localizedRecoverySuggestion {
    return [[self userInfo] objectForKey:NSLocalizedRecoverySuggestionErrorKey];
}

- (NSArray *)localizedRecoveryOptions {
    return [[self userInfo] objectForKey:NSLocalizedRecoveryOptionsErrorKey];
}

- (id)recoveryAttempter {
    return [[self userInfo] objectForKey:NSRecoveryAttempterErrorKey];
}

- (NSArray *)underlyingErrors {
    NSDictionary *info = [self userInfo];
    NSArray *multiple = [info objectForKey:@"NSMultipleUnderlyingErrorsKey"];
    if ([multiple isKindOfClass:[NSArray class]])
        return multiple;
    NSError *single = [info objectForKey:NSUnderlyingErrorKey];
    if (single != nil)
        return [NSArray arrayWithObject:single];
    return [NSArray array];
}

- (NSString *)helpAnchor {
    return [[self userInfo] objectForKey:@"NSHelpAnchor"];
}


// the form macOS logs an error in
- (NSString *)description {
    return [NSString stringWithFormat:@"Error Domain=%@ Code=%ld \"%@\" UserInfo=%@", [self domain], (long)[self code],
        [self localizedDescription], [self userInfo]];
}

// SPI: daemons turn off localized file names in error descriptions. none are localized here, the flag is kept
static BOOL fileNameLocalizationEnabled = YES;

+ (void)_setFileNameLocalizationEnabled:(BOOL)enabled {
    fileNameLocalizationEnabled = enabled;
}

@end

// a CFError made by CF (CFErrorCreate, the errors CF and the system frameworks hand back) is an instance of this class:
// the same accessors, over the CF object rather than ivars. Errors made by +errorWithDomain: stay plain NSErrors,
// whose own methods CF's CFErrorGet calls reach
@interface __NSCFError : NSError
@end

@implementation __NSCFError

- (NSString *)domain {
    return (NSString *)CFErrorGetDomain((CFErrorRef)self);
}

- (NSInteger)code {
    return (NSInteger)CFErrorGetCode((CFErrorRef)self);
}

- (NSDictionary *)userInfo {
    return (NSDictionary *)CFAutorelease(CFErrorCopyUserInfo((CFErrorRef)self));
}

- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

- (BOOL)isEqual:(id)other {
    return other == self || CFEqual((CFTypeRef)self, (CFTypeRef)other);
}

- (NSUInteger)hash {
    return (NSUInteger)CFHash((CFTypeRef)self);
}

// CF owns the count of what CF made
- (id)retain {
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}

@end

__attribute__((constructor))
static void __NSCFErrorBridgeInit(void) {
    _CFRuntimeBridgeClasses(CFErrorGetTypeID(), "__NSCFError");
}
