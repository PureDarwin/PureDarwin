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

// a record lives in memory alone, addRecord: does not take it
@interface ABRecord : NSObject {
@protected
    NSMutableDictionary *_values;
    NSString *_uniqueId;
}
- (NSString *)uniqueId;
- (id)valueForProperty:(NSString *)property;
- (BOOL)setValue:(id)value forProperty:(NSString *)property;
- (BOOL)removeValueForProperty:(NSString *)property;
- (BOOL)isReadOnly;
@end

@implementation ABRecord
- (instancetype)init
{
    if ((self = [super init])) {
        _values = [NSMutableDictionary new];
        _uniqueId = [[[NSUUID UUID] UUIDString] copy];
    }
    return self;
}
- (instancetype)initWithAddressBook:(ABAddressBook *)book { return [self init]; }
- (void)dealloc
{
    [_values release];
    [_uniqueId release];
    [super dealloc];
}
- (NSString *)uniqueId { return _uniqueId; }
- (id)valueForProperty:(NSString *)property { return property ? [_values objectForKey:property] : nil; }
- (BOOL)setValue:(id)value forProperty:(NSString *)property
{
    if (property == nil)
        return NO;
    if (value == nil)
        return [self removeValueForProperty:property];
    [_values setObject:value forKey:property];
    return YES;
}
- (BOOL)removeValueForProperty:(NSString *)property
{
    if (property)
        [_values removeObjectForKey:property];
    return property != nil;
}
- (BOOL)isReadOnly { return NO; }
@end

@interface ABGroup : ABRecord {
    NSMutableArray *_members, *_subgroups, *_parents;
}
- (NSArray *)members;
- (NSArray *)subgroups;
- (NSArray *)parentGroups;
@end

static void needed(id object, SEL selector)
{
    if (object == nil)
        [NSException raise:NSInvalidArgumentException format:@"-[ABGroup %s]: the argument is nil", sel_getName(selector)];
}

@implementation ABGroup
- (instancetype)init
{
    if ((self = [super init])) {
        _members = [NSMutableArray new];
        _subgroups = [NSMutableArray new];
        // the parents own this group, so they are not retained and take themselves out
        _parents = (NSMutableArray *)CFArrayCreateMutable(NULL, 0, NULL);
    }
    return self;
}
- (void)dealloc
{
    for (ABGroup *group in _subgroups)
        [group->_parents removeObjectIdenticalTo:self];
    [_members release];
    [_subgroups release];
    CFRelease(_parents);
    [super dealloc];
}
- (NSArray *)members { return [NSArray arrayWithArray:_members]; }
- (NSArray *)subgroups { return [NSArray arrayWithArray:_subgroups]; }
- (NSArray *)parentGroups
{
    NSMutableArray *parents = [NSMutableArray array];

    for (ABGroup *group in _parents)
        [parents addObject:group];
    return parents;
}
- (BOOL)addMember:(id)person
{
    needed(person, _cmd);
    if ([_members indexOfObjectIdenticalTo:person] == NSNotFound)
        [_members addObject:person];
    return YES;
}
- (BOOL)removeMember:(id)person
{
    needed(person, _cmd);
    if ([_members indexOfObjectIdenticalTo:person] == NSNotFound)
        return NO;
    [_members removeObjectIdenticalTo:person];
    return YES;
}
- (BOOL)_contains:(ABGroup *)group
{
    if (group == self)
        return YES;
    for (ABGroup *subgroup in _subgroups) {
        if ([subgroup _contains:group])
            return YES;
    }
    return NO;
}
- (BOOL)addSubgroup:(ABGroup *)group
{
    needed(group, _cmd);
    if ([_subgroups indexOfObjectIdenticalTo:group] != NSNotFound || [group _contains:self])
        return NO;
    [_subgroups addObject:group];
    [group->_parents addObject:self];
    return YES;
}
- (BOOL)removeSubgroup:(ABGroup *)group
{
    needed(group, _cmd);
    if ([_subgroups indexOfObjectIdenticalTo:group] == NSNotFound)
        return NO;
    [group->_parents removeObjectIdenticalTo:self];
    [_subgroups removeObjectIdenticalTo:group];
    return YES;
}
@end
