// ABAddressBook.m - the Address Book database with no contacts in it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// there is no contacts store here: the book is empty, has no "me" card, and records can not be added
#import <Foundation/Foundation.h>

NSString *const kABEmailProperty = @"Email";

@interface ABAddressBook : NSObject
+ (ABAddressBook *)sharedAddressBook;
+ (ABAddressBook *)addressBook;
- (NSArray *)people;
- (NSArray *)groups;
- (id)me;
- (id)recordForUniqueId:(NSString *)uniqueId;
- (NSArray *)recordsMatchingSearchElement:(id)search;
- (BOOL)addRecord:(id)record;
- (BOOL)removeRecord:(id)record;
- (BOOL)save;
- (BOOL)hasUnsavedChanges;
@end

@implementation ABAddressBook
+ (ABAddressBook *)sharedAddressBook
{
    static ABAddressBook *book;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ book = [[ABAddressBook alloc] init]; });
    return book;
}
+ (ABAddressBook *)addressBook { return [self sharedAddressBook]; }
- (NSArray *)people { return @[]; }
- (NSArray *)groups { return @[]; }
- (id)me { return nil; }
- (id)recordForUniqueId:(NSString *)uniqueId { return nil; }
- (NSArray *)recordsMatchingSearchElement:(id)search { return @[]; }
- (BOOL)addRecord:(id)record { return NO; }
- (BOOL)removeRecord:(id)record { return NO; }
- (BOOL)save { return YES; }
- (BOOL)hasUnsavedChanges { return NO; }
@end
