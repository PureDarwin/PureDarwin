// Contacts.m - a contact store the user has not granted access to: every query is denied and finds nothing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "Contacts.h"

NSString *const CNContactIdentifierKey = @"identifier";
NSString *const CNContactGivenNameKey = @"givenName";
NSString *const CNContactFamilyNameKey = @"familyName";
NSString *const CNContactNicknameKey = @"nickname";
NSString *const CNContactPhoneNumbersKey = @"phoneNumbers";
NSString *const CNContactEmailAddressesKey = @"emailAddresses";
NSString *const CNContactImageDataKey = @"imageData";
NSString *const CNContactImageDataAvailableKey = @"imageDataAvailable";
NSString *const CNErrorDomain = @"CNErrorDomain";

// CNErrorCodeAuthorizationDenied
static NSError *deniedError(void)
{
    return [NSError errorWithDomain:CNErrorDomain code:100 userInfo:nil];
}

@implementation CNContact
@end

@implementation CNContactFetchRequest
@synthesize keysToFetch = _keysToFetch, predicate = _predicate;
- (instancetype)initWithKeysToFetch:(NSArray *)keys
{
    if ((self = [super init]))
        _keysToFetch = [keys copy];
    return self;
}
- (void)dealloc
{
    [_keysToFetch release];
    [_predicate release];
    [super dealloc];
}
@end

@implementation CNContactFormatter
+ (NSString *)stringFromContact:(CNContact *)contact style:(NSInteger)style { return nil; }
- (NSString *)stringFromContact:(CNContact *)contact { return nil; }
- (NSString *)stringForObjectValue:(id)obj { return nil; }
@end

@implementation CNContactStore
+ (CNAuthorizationStatus)authorizationStatusForEntityType:(CNEntityType)entityType
{
    return CNAuthorizationStatusDenied;
}
- (void)requestAccessForEntityType:(CNEntityType)entityType completionHandler:(void (^)(BOOL, NSError *))handler
{
    if (handler)
        dispatch_async(dispatch_get_global_queue(0, 0), ^{ handler(NO, deniedError()); });
}
- (NSArray *)unifiedContactsMatchingPredicate:(NSPredicate *)predicate keysToFetch:(NSArray *)keys error:(NSError **)error
{
    if (error)
        *error = deniedError();
    return nil;
}
- (BOOL)enumerateContactsWithFetchRequest:(CNContactFetchRequest *)request error:(NSError **)error usingBlock:(void (^)(CNContact *, BOOL *))block
{
    if (error)
        *error = deniedError();
    return NO;
}
@end
