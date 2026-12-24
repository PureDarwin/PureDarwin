// SecurityFoundation.m - SFAuthorization, the Objective-C face of Security's Authorization calls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#include <Security/Authorization.h>

@interface SFAuthorization : NSObject {
    AuthorizationRef _authorization;
}
@end

@implementation SFAuthorization

+ (id)authorization { return [[[self alloc] init] autorelease]; }

+ (id)authorizationWithFlags:(AuthorizationFlags)flags rights:(const AuthorizationRights *)rights
                 environment:(const AuthorizationEnvironment *)environment
{
    return [[[self alloc] initWithFlags:flags rights:rights environment:environment] autorelease];
}

- (id)init { return [self initWithFlags:0 rights:NULL environment:NULL]; }

- (id)initWithFlags:(AuthorizationFlags)flags rights:(const AuthorizationRights *)rights
        environment:(const AuthorizationEnvironment *)environment
{
    if ((self = [super init]) && AuthorizationCreate(rights, environment, flags, &_authorization) != errAuthorizationSuccess) {
        _authorization = NULL;
        [self release];
        return nil;
    }
    return self;
}

- (void)dealloc
{
    if (_authorization)
        AuthorizationFree(_authorization, 0);
    [super dealloc];
}

- (AuthorizationRef)authorizationRef { return _authorization; }

// the rights go with the reference, a new one starts without any
- (void)invalidateCredentials
{
    if (_authorization)
        AuthorizationFree(_authorization, kAuthorizationFlagDestroyRights);
    _authorization = NULL;
    if (AuthorizationCreate(NULL, NULL, 0, &_authorization) != errAuthorizationSuccess)
        _authorization = NULL;
}

- (OSStatus)permitWithRights:(const AuthorizationRights *)rights flags:(AuthorizationFlags)flags
                 environment:(const AuthorizationEnvironment *)environment authorizedRights:(AuthorizationRights *)authorizedRights
{
    if (!_authorization)
        return errAuthorizationInvalidRef;
    return AuthorizationCopyRights(_authorization, rights, environment, flags, (AuthorizationRights **)authorizedRights);
}

- (OSStatus)permitWithRight:(const char *)rightName flags:(AuthorizationFlags)flags
{
    AuthorizationItem item = { rightName, 0, NULL, 0 };
    AuthorizationRights rights = { 1, &item };

    return [self permitWithRights:&rights flags:flags environment:NULL authorizedRights:NULL];
}

- (BOOL)obtainWithRights:(const AuthorizationRights *)rights flags:(AuthorizationFlags)flags
             environment:(const AuthorizationEnvironment *)environment authorizedRights:(AuthorizationRights **)authorizedRights
                   error:(NSError **)error
{
    OSStatus status = _authorization ? AuthorizationCopyRights(_authorization, rights, environment, flags, authorizedRights)
                                     : errAuthorizationInvalidRef;

    if (status != errAuthorizationSuccess && error)
        *error = [NSError errorWithDomain:NSOSStatusErrorDomain code:status userInfo:nil];
    return status == errAuthorizationSuccess;
}

- (BOOL)obtainWithRight:(const char *)rightName flags:(AuthorizationFlags)flags error:(NSError **)error
{
    AuthorizationItem item = { rightName, 0, NULL, 0 };
    AuthorizationRights rights = { 1, &item };

    return [self obtainWithRights:&rights flags:flags environment:NULL authorizedRights:NULL error:error];
}

@end
