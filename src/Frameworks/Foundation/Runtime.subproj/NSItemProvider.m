// NSItemProvider.m - items kept by type identifier and handed to whoever loads them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@implementation NSItemProvider {
    NSMutableDictionary *_items;
    NSMutableArray *_order;
    NSString *_suggestedName;
}

- (instancetype)init
{
    if ((self = [super init])) {
        _items = [NSMutableDictionary new];
        _order = [NSMutableArray new];
    }
    return self;
}

- (instancetype)initWithObject:(id<NSItemProviderWriting>)object
{
    if ((self = [self init])) {
        NSArray *types = [[object class] writableTypeIdentifiersForItemProvider];
        for (NSString *type in types) {
            [self registerItemForTypeIdentifier:type loadHandler:^(void (^done)(id, NSError *), Class cls, NSDictionary *options) {
                [object loadDataWithTypeIdentifier:type forItemProviderCompletionHandler:^(NSData *data, NSError *error) {
                    done(data, error);
                }];
            }];
        }
    }
    return self;
}

- (instancetype)initWithItem:(id)item typeIdentifier:(NSString *)typeIdentifier
{
    if ((self = [self init]) && typeIdentifier) {
        [_items setObject:[[^(void (^done)(id, NSError *), Class cls, NSDictionary *options) { done(item, nil); } copy] autorelease] forKey:typeIdentifier];
        [_order addObject:typeIdentifier];
    }
    return self;
}

- (void)dealloc
{
    [_items release];
    [_order release];
    [_suggestedName release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone
{
    return [self retain];
}

- (NSArray *)registeredTypeIdentifiers
{
    return [[_order copy] autorelease];
}

- (NSString *)suggestedName
{
    return _suggestedName;
}

- (void)setSuggestedName:(NSString *)name
{
    [_suggestedName release];
    _suggestedName = [name copy];
}

- (BOOL)hasItemConformingToTypeIdentifier:(NSString *)typeIdentifier
{
    return [_items objectForKey:typeIdentifier] != nil;
}

- (void)registerItemForTypeIdentifier:(NSString *)typeIdentifier loadHandler:(void (^)(void (^)(id, NSError *), Class, NSDictionary *))loadHandler
{
    if (![_items objectForKey:typeIdentifier])
        [_order addObject:typeIdentifier];
    [_items setObject:[[loadHandler copy] autorelease] forKey:typeIdentifier];
}

- (void)loadItemForTypeIdentifier:(NSString *)typeIdentifier options:(NSDictionary *)options completionHandler:(void (^)(id, NSError *))completionHandler
{
    void (^handler)(void (^)(id, NSError *), Class, NSDictionary *) = [_items objectForKey:typeIdentifier];
    if (!handler) {
        if (completionHandler)
            completionHandler(nil, [NSError errorWithDomain:@"NSItemProviderErrorDomain" code:-1000 userInfo:nil]);
        return;
    }
    handler(^(id item, NSError *error) { if (completionHandler) completionHandler(item, error); }, Nil, options);
}

- (NSProgress *)loadObjectOfClass:(Class<NSItemProviderReading>)aClass completionHandler:(void (^)(id<NSItemProviderReading>, NSError *))completionHandler
{
    for (NSString *type in [aClass readableTypeIdentifiersForItemProvider]) {
        if ([self hasItemConformingToTypeIdentifier:type]) {
            [self loadItemForTypeIdentifier:type options:nil completionHandler:^(id item, NSError *error) {
                if (![item isKindOfClass:[NSData class]]) { completionHandler(nil, error); return; }
                NSError *err = nil;
                id object = [aClass objectWithItemProviderData:item typeIdentifier:type error:&err];
                completionHandler(object, err);
            }];
            return nil;
        }
    }
    completionHandler(nil, [NSError errorWithDomain:@"NSItemProviderErrorDomain" code:-1000 userInfo:nil]);
    return nil;
}

- (BOOL)canLoadObjectOfClass:(Class<NSItemProviderReading>)aClass
{
    for (NSString *type in [aClass readableTypeIdentifiersForItemProvider])
        if ([self hasItemConformingToTypeIdentifier:type])
            return YES;
    return NO;
}

@end

@implementation NSString (NSItemProviderWriting)

+ (NSArray *)writableTypeIdentifiersForItemProvider
{
    return [NSArray arrayWithObjects:@"public.utf8-plain-text", @"public.plain-text", nil];
}

+ (NSArray *)readableTypeIdentifiersForItemProvider
{
    return [NSArray arrayWithObjects:@"public.utf8-plain-text", @"public.plain-text", nil];
}

- (NSProgress *)loadDataWithTypeIdentifier:(NSString *)typeIdentifier forItemProviderCompletionHandler:(void (^)(NSData *, NSError *))completionHandler
{
    completionHandler([self dataUsingEncoding:NSUTF8StringEncoding], nil);
    return nil;
}

+ (instancetype)objectWithItemProviderData:(NSData *)data typeIdentifier:(NSString *)typeIdentifier error:(NSError **)outError
{
    return [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] autorelease];
}

@end
