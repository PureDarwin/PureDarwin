// CloudKit.m - containers that report no iCloud account, databases that hold nothing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "CloudKit.h"

NSString *const CKErrorDomain = @"CKErrorDomain";
NSNotificationName const CKAccountChangedNotification = @"CKAccountChangedNotification";

@implementation CKDatabase
@end

@implementation CKContainer {
    NSString *_identifier;
    CKDatabase *_public, *_private, *_shared;
}

+ (CKContainer *)containerWithIdentifier:(NSString *)identifier
{
    CKContainer *c = [[[CKContainer alloc] init] autorelease];

    c->_identifier = [identifier copy];
    c->_public = [[CKDatabase alloc] init];
    c->_private = [[CKDatabase alloc] init];
    c->_shared = [[CKDatabase alloc] init];
    return c;
}

+ (CKContainer *)defaultContainer
{
    NSString *bundle = [[NSBundle mainBundle] bundleIdentifier];

    return [self containerWithIdentifier:[@"iCloud." stringByAppendingString:bundle ? bundle : @"unknown"]];
}

- (void)dealloc
{
    [_identifier release];
    [_public release];
    [_private release];
    [_shared release];
    [super dealloc];
}

- (NSString *)containerIdentifier { return _identifier; }
- (CKDatabase *)publicCloudDatabase { return _public; }
- (CKDatabase *)privateCloudDatabase { return _private; }
- (CKDatabase *)sharedCloudDatabase { return _shared; }

- (void)accountStatusWithCompletionHandler:(void (^)(CKAccountStatus, NSError *))handler
{
    void (^done)(CKAccountStatus, NSError *) = [handler copy];

    dispatch_async(dispatch_get_global_queue(0, 0), ^{
        done(CKAccountStatusNoAccount, nil);
        [done release];
    });
}

@end
