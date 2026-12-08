// OpenDirectory.m - directory sessions with no directory nodes: opening a node fails, queries return nothing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

NSString *const kODRecordTypeUsers = @"dsRecTypeStandard:Users";
NSString *const kODRecordTypeGroups = @"dsRecTypeStandard:Groups";
NSString *const kODAttributeTypeAllAttributes = @"dsAttributesAll";
NSString *const kODAttributeTypeStandardOnly = @"dsAttributesStandardAll";
NSString *const kODAttributeTypeRecordName = @"dsAttrTypeStandard:RecordName";
NSString *const kODAttributeTypeMetaRecordName = @"dsAttrTypeStandard:AppleMetaRecordName";
NSString *const kODAttributeTypeUniqueID = @"dsAttrTypeStandard:UniqueID";
NSString *const kODAttributeTypeAltSecurityIdentities = @"dsAttrTypeStandard:AltSecurityIdentities";

static NSError *no_node(void)
{
    return [NSError errorWithDomain:@"com.apple.OpenDirectory" code:2000 userInfo:nil];
}

@interface ODSession : NSObject
@end
@implementation ODSession
+ (instancetype)defaultSession
{
    static ODSession *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[ODSession alloc] init]; });
    return shared;
}
- (NSArray *)nodeNamesAndReturnError:(NSError **)error { return @[]; }
@end

@interface ODNode : NSObject
@end
@implementation ODNode
+ (instancetype)nodeWithSession:(ODSession *)session type:(uint32_t)type error:(NSError **)error
{
    if (error)
        *error = no_node();
    return nil;
}
+ (instancetype)nodeWithSession:(ODSession *)session name:(NSString *)name error:(NSError **)error
{
    return [self nodeWithSession:session type:0 error:error];
}
- (id)recordWithRecordType:(NSString *)type name:(NSString *)name attributes:(id)attributes error:(NSError **)error
{
    if (error)
        *error = no_node();
    return nil;
}
@end

@interface ODQuery : NSObject
@end
@implementation ODQuery
+ (instancetype)queryWithNode:(ODNode *)node forRecordTypes:(id)types attribute:(NSString *)attribute matchType:(uint32_t)match
                  queryValues:(id)values returnAttributes:(id)ret maximumResults:(NSInteger)max error:(NSError **)error
{
    if (error)
        *error = no_node();
    return nil;
}
- (NSArray *)resultsAllowingPartial:(BOOL)partial error:(NSError **)error { return @[]; }
@end

@interface ODRecord : NSObject
@end
@implementation ODRecord
- (NSString *)recordName { return nil; }
- (NSString *)recordType { return nil; }
- (NSArray *)valuesForAttribute:(NSString *)attribute error:(NSError **)error { return @[]; }
- (NSDictionary *)recordDetailsForAttributes:(NSArray *)attributes error:(NSError **)error { return @{}; }
- (BOOL)isMemberRecord:(ODRecord *)record error:(NSError **)error { return NO; }
@end
