// Contacts.h - a contact store the user has not granted access to
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, CNEntityType) { CNEntityTypeContacts = 0 };
typedef NS_ENUM(NSInteger, CNAuthorizationStatus) {
    CNAuthorizationStatusNotDetermined = 0,
    CNAuthorizationStatusRestricted = 1,
    CNAuthorizationStatusDenied = 2,
    CNAuthorizationStatusAuthorized = 3,
};

FOUNDATION_EXPORT NSString * const CNContactIdentifierKey;
FOUNDATION_EXPORT NSString * const CNContactGivenNameKey;
FOUNDATION_EXPORT NSString * const CNContactFamilyNameKey;
FOUNDATION_EXPORT NSString * const CNContactNicknameKey;
FOUNDATION_EXPORT NSString * const CNContactPhoneNumbersKey;
FOUNDATION_EXPORT NSString * const CNContactEmailAddressesKey;
FOUNDATION_EXPORT NSString * const CNContactImageDataKey;
FOUNDATION_EXPORT NSString * const CNContactImageDataAvailableKey;
FOUNDATION_EXPORT NSString * const CNErrorDomain;

@interface CNContact : NSObject
@end

@interface CNContactFetchRequest : NSObject
- (instancetype)initWithKeysToFetch:(NSArray *)keys;
@property (copy) NSArray *keysToFetch;
@property (retain) NSPredicate *predicate;
@end

@interface CNContactFormatter : NSFormatter
+ (NSString *)stringFromContact:(CNContact *)contact style:(NSInteger)style;
- (NSString *)stringFromContact:(CNContact *)contact;
@end

@interface CNContactStore : NSObject
+ (CNAuthorizationStatus)authorizationStatusForEntityType:(CNEntityType)entityType;
- (void)requestAccessForEntityType:(CNEntityType)entityType completionHandler:(void (^)(BOOL granted, NSError *error))handler;
- (NSArray *)unifiedContactsMatchingPredicate:(NSPredicate *)predicate keysToFetch:(NSArray *)keys error:(NSError **)error;
- (BOOL)enumerateContactsWithFetchRequest:(CNContactFetchRequest *)request error:(NSError **)error usingBlock:(void (^)(CNContact *contact, BOOL *stop))block;
@end
