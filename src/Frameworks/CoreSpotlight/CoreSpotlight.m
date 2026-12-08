// CoreSpotlight.m - searchable items apps index, with no search index on this system: index and delete calls succeed, nothing becomes searchable
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

// completion handlers run later on a global queue, as macOS answers them off the caller's thread
static void complete(void (^handler)(NSError *))
{
    if (handler == nil)
        return;
    handler = [[handler copy] autorelease];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        handler(nil);
    });
}

@interface CSSearchableItemAttributeSet : NSObject <NSCopying> {
    NSString *_contentType;
    NSMutableDictionary *_values;
}
@end

@implementation CSSearchableItemAttributeSet

- (instancetype)initWithItemContentType:(NSString *)contentType
{
    if ((self = [super init])) {
        _contentType = [contentType copy];
        _values = [NSMutableDictionary new];
    }
    return self;
}

// the UTType form of the same initializer (macOS 11)
- (instancetype)initWithContentType:(id)contentType
{
    return [self initWithItemContentType:[contentType respondsToSelector:@selector(identifier)] ? [contentType identifier] : nil];
}

- (instancetype)init
{
    return [self initWithItemContentType:nil];
}

- (void)dealloc
{
    [_contentType release];
    [_values release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    CSSearchableItemAttributeSet *copy = [[CSSearchableItemAttributeSet alloc] initWithItemContentType:_contentType];

    [copy->_values addEntriesFromDictionary:_values];
    return copy;
}

- (NSString *)contentType { return _contentType; }

// the attributes apps set most, kept so they read back. The rest go through key-value coding into the same table
- (NSString *)title { return [_values objectForKey:@"title"]; }
- (void)setTitle:(NSString *)value { [self setValue:value forUndefinedKey:@"title"]; }
- (NSString *)displayName { return [_values objectForKey:@"displayName"]; }
- (void)setDisplayName:(NSString *)value { [self setValue:value forUndefinedKey:@"displayName"]; }
- (NSString *)contentDescription { return [_values objectForKey:@"contentDescription"]; }
- (void)setContentDescription:(NSString *)value { [self setValue:value forUndefinedKey:@"contentDescription"]; }
- (NSArray *)keywords { return [_values objectForKey:@"keywords"]; }
- (void)setKeywords:(NSArray *)value { [self setValue:value forUndefinedKey:@"keywords"]; }
- (NSData *)thumbnailData { return [_values objectForKey:@"thumbnailData"]; }
- (void)setThumbnailData:(NSData *)value { [self setValue:value forUndefinedKey:@"thumbnailData"]; }
- (NSURL *)thumbnailURL { return [_values objectForKey:@"thumbnailURL"]; }
- (void)setThumbnailURL:(NSURL *)value { [self setValue:value forUndefinedKey:@"thumbnailURL"]; }
- (NSURL *)contentURL { return [_values objectForKey:@"contentURL"]; }
- (void)setContentURL:(NSURL *)value { [self setValue:value forUndefinedKey:@"contentURL"]; }
- (NSString *)relatedUniqueIdentifier { return [_values objectForKey:@"relatedUniqueIdentifier"]; }
- (void)setRelatedUniqueIdentifier:(NSString *)value { [self setValue:value forUndefinedKey:@"relatedUniqueIdentifier"]; }
- (NSString *)identifier { return [_values objectForKey:@"identifier"]; }
- (void)setIdentifier:(NSString *)value { [self setValue:value forUndefinedKey:@"identifier"]; }

- (void)setValue:(id)value forUndefinedKey:(NSString *)key
{
    if (value != nil)
        [_values setObject:value forKey:key];
    else
        [_values removeObjectForKey:key];
}

- (id)valueForUndefinedKey:(NSString *)key
{
    return [_values objectForKey:key];
}

@end

@interface CSSearchableItem : NSObject <NSCopying> {
    NSString *_uniqueIdentifier;
    NSString *_domainIdentifier;
    CSSearchableItemAttributeSet *_attributeSet;
    NSDate *_expirationDate;
}
@end

@implementation CSSearchableItem

- (instancetype)initWithUniqueIdentifier:(NSString *)uniqueIdentifier domainIdentifier:(NSString *)domainIdentifier
                            attributeSet:(CSSearchableItemAttributeSet *)attributeSet
{
    if ((self = [super init])) {
        _uniqueIdentifier = [(uniqueIdentifier ?: [[NSUUID UUID] UUIDString]) copy];
        _domainIdentifier = [domainIdentifier copy];
        _attributeSet = [attributeSet copy];
    }
    return self;
}

- (instancetype)init
{
    return [self initWithUniqueIdentifier:nil domainIdentifier:nil attributeSet:nil];
}

- (void)dealloc
{
    [_uniqueIdentifier release];
    [_domainIdentifier release];
    [_attributeSet release];
    [_expirationDate release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    return [[CSSearchableItem alloc] initWithUniqueIdentifier:_uniqueIdentifier domainIdentifier:_domainIdentifier
                                                 attributeSet:_attributeSet];
}

- (NSString *)uniqueIdentifier { return _uniqueIdentifier; }
- (void)setUniqueIdentifier:(NSString *)value { [_uniqueIdentifier release]; _uniqueIdentifier = [value copy]; }
- (NSString *)domainIdentifier { return _domainIdentifier; }
- (void)setDomainIdentifier:(NSString *)value { [_domainIdentifier release]; _domainIdentifier = [value copy]; }
- (CSSearchableItemAttributeSet *)attributeSet { return _attributeSet; }
- (void)setAttributeSet:(CSSearchableItemAttributeSet *)value { [_attributeSet release]; _attributeSet = [value copy]; }
- (NSDate *)expirationDate { return _expirationDate; }
- (void)setExpirationDate:(NSDate *)value { [_expirationDate release]; _expirationDate = [value retain]; }

@end

@interface CSSearchableIndex : NSObject {
    NSString *_name;
}
@end

@implementation CSSearchableIndex

+ (BOOL)isIndexingAvailable
{
    return NO;
}

+ (instancetype)defaultSearchableIndex
{
    static CSSearchableIndex *shared;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ shared = [[CSSearchableIndex alloc] initWithName:@"default"]; });
    return shared;
}

- (instancetype)initWithName:(NSString *)name
{
    if ((self = [super init]))
        _name = [name copy];
    return self;
}

- (instancetype)initWithName:(NSString *)name protectionClass:(NSString *)protectionClass
{
    return [self initWithName:name];
}

- (void)dealloc
{
    [_name release];
    [super dealloc];
}

- (void)indexSearchableItems:(NSArray *)items completionHandler:(void (^)(NSError *))handler { complete(handler); }
- (void)deleteSearchableItemsWithIdentifiers:(NSArray *)identifiers completionHandler:(void (^)(NSError *))handler { complete(handler); }
- (void)deleteSearchableItemsWithDomainIdentifiers:(NSArray *)identifiers completionHandler:(void (^)(NSError *))handler { complete(handler); }
- (void)deleteAllSearchableItemsWithCompletionHandler:(void (^)(NSError *))handler { complete(handler); }

@end

// the activity type and user info key an app is continued with from a search result
NSString *const CSSearchableItemActionType = @"com.apple.corespotlightitem";
NSString *const CSSearchableItemActivityIdentifier = @"kCSSearchableItemActivityIdentifier";
