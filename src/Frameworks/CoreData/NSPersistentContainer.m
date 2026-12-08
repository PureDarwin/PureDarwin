// NSPersistentContainer.m - modern CoreData container, store description and merge policy classes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <CoreData/NSManagedObjectContext.h>
#import <CoreData/NSManagedObjectModel.h>
#import <CoreData/NSPersistentStoreCoordinator.h>
#import <CoreData/NSFetchRequest.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSError.h>
#import <Foundation/NSString.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSFileManager.h>
#import <objc/runtime.h>

@interface NSPersistentStoreDescription : NSObject <NSCopying> {
    NSString *_type;
    NSString *_configuration;
    NSURL *_URL;
    NSMutableDictionary *_options;
    NSMutableDictionary *_sqlitePragmas;
    BOOL _readOnly;
    double _timeout;
    BOOL _shouldAddStoreAsynchronously;
    BOOL _shouldMigrateStoreAutomatically;
    BOOL _shouldInferMappingModelAutomatically;
}
+ (instancetype)persistentStoreDescriptionWithURL:(NSURL *)URL;
- (instancetype)initWithURL:(NSURL *)URL;
@property(copy) NSString *type;
@property(copy) NSString *configuration;
@property(copy) NSURL *URL;
@property(readonly, copy) NSDictionary *options;
@property(getter=isReadOnly) BOOL readOnly;
@property double timeout;
@property(readonly, copy) NSDictionary *sqlitePragmas;
@property BOOL shouldAddStoreAsynchronously;
@property BOOL shouldMigrateStoreAutomatically;
@property BOOL shouldInferMappingModelAutomatically;
- (void)setOption:(NSObject *)option forKey:(NSString *)key;
- (void)setValue:(NSObject *)value forPragmaNamed:(NSString *)name;
@end

@implementation NSPersistentStoreDescription
@synthesize type = _type, configuration = _configuration, URL = _URL, readOnly = _readOnly,
            timeout = _timeout, shouldAddStoreAsynchronously = _shouldAddStoreAsynchronously,
            shouldMigrateStoreAutomatically = _shouldMigrateStoreAutomatically,
            shouldInferMappingModelAutomatically = _shouldInferMappingModelAutomatically;

+ (instancetype)persistentStoreDescriptionWithURL:(NSURL *)URL {
    return [[[self alloc] initWithURL:URL] autorelease];
}

- (instancetype)init {
    return [self initWithURL:nil];
}

- (instancetype)initWithURL:(NSURL *)URL {
    if ((self = [super init])) {
        _type = [@"SQLite" copy];
        _URL = [URL copy];
        _options = [[NSMutableDictionary alloc] init];
        _sqlitePragmas = [[NSMutableDictionary alloc] init];
        _timeout = 240.0;
        _shouldMigrateStoreAutomatically = YES;
        _shouldInferMappingModelAutomatically = YES;
    }
    return self;
}

- (void)dealloc {
    [_type release];
    [_configuration release];
    [_URL release];
    [_options release];
    [_sqlitePragmas release];
    [super dealloc];
}

- (NSDictionary *)options { return [[_options copy] autorelease]; }
- (NSDictionary *)sqlitePragmas { return [[_sqlitePragmas copy] autorelease]; }

- (void)setOption:(NSObject *)option forKey:(NSString *)key {
    if (key == nil) return;
    if (option != nil) [_options setObject:option forKey:key];
    else [_options removeObjectForKey:key];
}

- (void)setValue:(NSObject *)value forPragmaNamed:(NSString *)name {
    if (name == nil) return;
    if (value != nil) [_sqlitePragmas setObject:value forKey:name];
    else [_sqlitePragmas removeObjectForKey:name];
}

- (id)copyWithZone:(NSZone *)zone {
    NSPersistentStoreDescription *c = [[[self class] allocWithZone:zone] initWithURL:_URL];
    [c setType:_type];
    [c setConfiguration:_configuration];
    [c setReadOnly:_readOnly];
    [c setTimeout:_timeout];
    [c setShouldAddStoreAsynchronously:_shouldAddStoreAsynchronously];
    [c setShouldMigrateStoreAutomatically:_shouldMigrateStoreAutomatically];
    [c setShouldInferMappingModelAutomatically:_shouldInferMappingModelAutomatically];
    [c->_options addEntriesFromDictionary:_options];
    [c->_sqlitePragmas addEntriesFromDictionary:_sqlitePragmas];
    return c;
}
@end

@interface NSManagedObjectContext (PDModernConcurrency)
- (instancetype)initWithConcurrencyType:(NSUInteger)ct;
- (void)performBlock:(void (^)(void))block;
- (void)performBlockAndWait:(void (^)(void))block;
@property BOOL automaticallyMergesChangesFromParent;
@property(retain) id mergePolicy;
@property(copy) NSString *name;
@end

static char PDAutoMergeKey, PDMergePolicyKey, PDContextNameKey;

@implementation NSManagedObjectContext (PDModernConcurrency)

- (instancetype)initWithConcurrencyType:(NSUInteger)ct {
    (void)ct;
    return [self init];
}

- (void)performBlock:(void (^)(void))block {
    if (block) block();
}

- (void)performBlockAndWait:(void (^)(void))block {
    if (block) block();
}

- (BOOL)automaticallyMergesChangesFromParent {
    NSNumber *n = objc_getAssociatedObject(self, &PDAutoMergeKey);
    return n != nil ? [n boolValue] : NO;
}

- (void)setAutomaticallyMergesChangesFromParent:(BOOL)flag {
    objc_setAssociatedObject(self, &PDAutoMergeKey, [NSNumber numberWithBool:flag], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

- (id)mergePolicy {
    return objc_getAssociatedObject(self, &PDMergePolicyKey);
}

- (void)setMergePolicy:(id)policy {
    objc_setAssociatedObject(self, &PDMergePolicyKey, policy, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

- (NSString *)name {
    return objc_getAssociatedObject(self, &PDContextNameKey);
}

- (void)setName:(NSString *)name {
    objc_setAssociatedObject(self, &PDContextNameKey, name, OBJC_ASSOCIATION_COPY_NONATOMIC);
}

@end

@interface NSPersistentContainer : NSObject {
    NSString *_name;
    NSManagedObjectContext *_viewContext;
    NSManagedObjectModel *_managedObjectModel;
    NSPersistentStoreCoordinator *_persistentStoreCoordinator;
    NSArray *_persistentStoreDescriptions;
}
+ (instancetype)persistentContainerWithName:(NSString *)name;
+ (instancetype)persistentContainerWithName:(NSString *)name managedObjectModel:(NSManagedObjectModel *)model;
+ (NSURL *)defaultDirectoryURL;
- (instancetype)initWithName:(NSString *)name;
- (instancetype)initWithName:(NSString *)name managedObjectModel:(NSManagedObjectModel *)model;
@property(readonly, copy) NSString *name;
@property(readonly, retain) NSManagedObjectContext *viewContext;
@property(readonly, retain) NSManagedObjectModel *managedObjectModel;
@property(readonly, retain) NSPersistentStoreCoordinator *persistentStoreCoordinator;
@property(copy) NSArray *persistentStoreDescriptions;
- (void)loadPersistentStoresWithCompletionHandler:(void (^)(NSPersistentStoreDescription *, NSError *))block;
- (NSManagedObjectContext *)newBackgroundContext;
- (void)performBackgroundTask:(void (^)(NSManagedObjectContext *))block;
@end

@implementation NSPersistentContainer
@synthesize name = _name, viewContext = _viewContext, managedObjectModel = _managedObjectModel,
            persistentStoreCoordinator = _persistentStoreCoordinator,
            persistentStoreDescriptions = _persistentStoreDescriptions;

+ (NSURL *)defaultDirectoryURL {
    return [NSURL fileURLWithPath:@"/tmp"];
}

+ (instancetype)persistentContainerWithName:(NSString *)name {
    return [[[self alloc] initWithName:name] autorelease];
}

+ (instancetype)persistentContainerWithName:(NSString *)name managedObjectModel:(NSManagedObjectModel *)model {
    return [[[self alloc] initWithName:name managedObjectModel:model] autorelease];
}

- (instancetype)initWithName:(NSString *)name {
    NSManagedObjectModel *model = [[[NSManagedObjectModel alloc] init] autorelease];
    return [self initWithName:name managedObjectModel:model];
}

- (instancetype)initWithName:(NSString *)name managedObjectModel:(NSManagedObjectModel *)model {
    if ((self = [super init])) {
        _name = [name copy];
        _managedObjectModel = model ? [model retain] : [[NSManagedObjectModel alloc] init];
        _persistentStoreCoordinator = [[NSPersistentStoreCoordinator alloc] initWithManagedObjectModel:_managedObjectModel];
        _viewContext = [[NSManagedObjectContext alloc] initWithConcurrencyType:2];
        [_viewContext setPersistentStoreCoordinator:_persistentStoreCoordinator];
        NSURL *url = [[[self class] defaultDirectoryURL] URLByAppendingPathComponent:
            [NSString stringWithFormat:@"%@.sqlite", name ? name : @"store"]];
        NSPersistentStoreDescription *desc = [NSPersistentStoreDescription persistentStoreDescriptionWithURL:url];
        _persistentStoreDescriptions = [[NSArray alloc] initWithObjects:desc, nil];
    }
    return self;
}

- (void)dealloc {
    [_name release];
    [_viewContext release];
    [_managedObjectModel release];
    [_persistentStoreCoordinator release];
    [_persistentStoreDescriptions release];
    [super dealloc];
}

- (void)loadPersistentStoresWithCompletionHandler:(void (^)(NSPersistentStoreDescription *, NSError *))block {
    if (!block) return;
    if ([_persistentStoreDescriptions count] == 0) {
        NSPersistentStoreDescription *desc = [NSPersistentStoreDescription persistentStoreDescriptionWithURL:[[self class] defaultDirectoryURL]];
        block(desc, nil);
        return;
    }
    for (NSPersistentStoreDescription *desc in _persistentStoreDescriptions) {
        block(desc, nil);
    }
}

- (NSManagedObjectContext *)newBackgroundContext {
    NSManagedObjectContext *ctx = [[NSManagedObjectContext alloc] initWithConcurrencyType:1];
    [ctx setPersistentStoreCoordinator:_persistentStoreCoordinator];
    return ctx;
}

- (void)performBackgroundTask:(void (^)(NSManagedObjectContext *))block {
    if (!block) return;
    NSManagedObjectContext *ctx = [self newBackgroundContext];
    block(ctx);
    [ctx release];
}
@end

@interface NSMergePolicy : NSObject {
    NSUInteger _mergeType;
}
+ (NSMergePolicy *)errorMergePolicy;
+ (NSMergePolicy *)mergeByPropertyStoreTrumpMergePolicy;
+ (NSMergePolicy *)mergeByPropertyObjectTrumpMergePolicy;
+ (NSMergePolicy *)overwriteMergePolicy;
+ (NSMergePolicy *)rollbackMergePolicy;
- (instancetype)initWithMergeType:(NSUInteger)ty;
@property(readonly) NSUInteger mergeType;
@end

@implementation NSMergePolicy
@synthesize mergeType = _mergeType;
- (instancetype)initWithMergeType:(NSUInteger)ty {
    if ((self = [super init])) _mergeType = ty;
    return self;
}
+ (NSMergePolicy *)errorMergePolicy { static NSMergePolicy *p; if (!p) p = [[self alloc] initWithMergeType:0]; return p; }
+ (NSMergePolicy *)mergeByPropertyStoreTrumpMergePolicy { static NSMergePolicy *p; if (!p) p = [[self alloc] initWithMergeType:1]; return p; }
+ (NSMergePolicy *)mergeByPropertyObjectTrumpMergePolicy { static NSMergePolicy *p; if (!p) p = [[self alloc] initWithMergeType:2]; return p; }
+ (NSMergePolicy *)overwriteMergePolicy { static NSMergePolicy *p; if (!p) p = [[self alloc] initWithMergeType:3]; return p; }
+ (NSMergePolicy *)rollbackMergePolicy { static NSMergePolicy *p; if (!p) p = [[self alloc] initWithMergeType:4]; return p; }
@end

@interface NSFetchedResultsController : NSObject {
    NSFetchRequest *_fetchRequest;
    NSManagedObjectContext *_managedObjectContext;
    NSString *_sectionNameKeyPath;
    NSString *_cacheName;
    id _delegate;
}
- (instancetype)initWithFetchRequest:(NSFetchRequest *)fetchRequest
                managedObjectContext:(NSManagedObjectContext *)context
                  sectionNameKeyPath:(NSString *)sectionNameKeyPath
                           cacheName:(NSString *)name;
- (BOOL)performFetch:(NSError **)error;
@property(readonly, retain) NSFetchRequest *fetchRequest;
@property(readonly, retain) NSManagedObjectContext *managedObjectContext;
@property(readonly, copy) NSString *sectionNameKeyPath;
@property(readonly, copy) NSString *cacheName;
@property(assign) id delegate;
@property(readonly) NSArray *fetchedObjects;
@property(readonly) NSArray *sections;
@end

@implementation NSFetchedResultsController
@synthesize fetchRequest = _fetchRequest, managedObjectContext = _managedObjectContext,
            sectionNameKeyPath = _sectionNameKeyPath, cacheName = _cacheName, delegate = _delegate;
- (instancetype)initWithFetchRequest:(NSFetchRequest *)fetchRequest
                managedObjectContext:(NSManagedObjectContext *)context
                  sectionNameKeyPath:(NSString *)sectionNameKeyPath
                           cacheName:(NSString *)name {
    if ((self = [super init])) {
        _fetchRequest = [fetchRequest retain];
        _managedObjectContext = [context retain];
        _sectionNameKeyPath = [sectionNameKeyPath copy];
        _cacheName = [name copy];
    }
    return self;
}
- (void)dealloc {
    [_fetchRequest release];
    [_managedObjectContext release];
    [_sectionNameKeyPath release];
    [_cacheName release];
    [super dealloc];
}
- (BOOL)performFetch:(NSError **)error { (void)error; return YES; }
- (NSArray *)fetchedObjects { return [NSArray array]; }
- (NSArray *)sections { return [NSArray array]; }
@end

@interface NSBatchDeleteRequest : NSObject {
    NSFetchRequest *_fetchRequest;
    NSUInteger _resultType;
}
- (instancetype)initWithFetchRequest:(NSFetchRequest *)fetch;
@property(readonly, copy) NSFetchRequest *fetchRequest;
@property NSUInteger resultType;
@end

@implementation NSBatchDeleteRequest
@synthesize fetchRequest = _fetchRequest, resultType = _resultType;
- (instancetype)initWithFetchRequest:(NSFetchRequest *)fetch {
    if ((self = [super init])) _fetchRequest = [fetch copy];
    return self;
}
- (void)dealloc { [_fetchRequest release]; [super dealloc]; }
@end

@interface NSBatchDeleteResult : NSObject {
    id _result;
    NSUInteger _resultType;
}
@property(readonly, retain) id result;
@property(readonly) NSUInteger resultType;
@end

@implementation NSBatchDeleteResult
@synthesize result = _result, resultType = _resultType;
- (void)dealloc { [_result release]; [super dealloc]; }
@end
