// CloudKit.h - CKContainer and CKDatabase for a system with no iCloud account
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

FOUNDATION_EXPORT NSString * const CKErrorDomain;
FOUNDATION_EXPORT NSNotificationName const CKAccountChangedNotification;

typedef NS_ENUM(NSInteger, CKAccountStatus) {
    CKAccountStatusCouldNotDetermine = 0,
    CKAccountStatusAvailable = 1,
    CKAccountStatusRestricted = 2,
    CKAccountStatusNoAccount = 3,
    CKAccountStatusTemporarilyUnavailable = 4,
};

typedef NS_ENUM(NSInteger, CKErrorCode) {
    CKErrorNetworkUnavailable = 3,
    CKErrorNotAuthenticated = 9,
    CKErrorPermissionFailure = 10,
};

@class CKDatabase;

@interface CKContainer : NSObject
+ (CKContainer *)defaultContainer;
+ (CKContainer *)containerWithIdentifier:(NSString *)containerIdentifier;
@property (readonly, copy) NSString *containerIdentifier;
@property (readonly, strong) CKDatabase *publicCloudDatabase;
@property (readonly, strong) CKDatabase *privateCloudDatabase;
@property (readonly, strong) CKDatabase *sharedCloudDatabase;
- (void)accountStatusWithCompletionHandler:(void (^)(CKAccountStatus accountStatus, NSError *error))completionHandler;
@end

@interface CKDatabase : NSObject
@end
