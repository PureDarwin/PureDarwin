/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// file metadata and queries for it, answered by walking the file system as there is no index

#import <Foundation/NSArray.h>
#import <Foundation/NSAutoreleasePool.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSException.h>
#import <Foundation/NSFileManager.h>
#import <Foundation/NSMetadata.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSOperation.h>
#import <Foundation/NSPathUtilities.h>
#import <Foundation/NSPredicate.h>
#import <Foundation/NSSet.h>
#import <Foundation/NSSortDescriptor.h>
#import <Foundation/NSString.h>
#import <Foundation/NSURL.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fts.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>

NSNotificationName const NSMetadataQueryDidStartGatheringNotification = @"NSMetadataQueryDidStartGatheringNotification";
NSNotificationName const NSMetadataQueryGatheringProgressNotification = @"NSMetadataQueryGatheringProgressNotification";
NSNotificationName const NSMetadataQueryDidFinishGatheringNotification = @"NSMetadataQueryDidFinishGatheringNotification";
NSNotificationName const NSMetadataQueryDidUpdateNotification = @"NSMetadataQueryDidUpdateNotification";

NSString *const NSMetadataQueryUserHomeScope = @"NSMetadataQueryUserHomeScope";
NSString *const NSMetadataQueryLocalComputerScope = @"NSMetadataQueryLocalComputerScope";
NSString *const NSMetadataQueryIndexedLocalComputerScope = @"NSMetadataQueryIndexedLocalComputerScope";
NSString *const NSMetadataQueryNetworkScope = @"NSMetadataQueryNetworkScope";

NSString *const NSMetadataItemFSNameKey = @"kMDItemFSName";
NSString *const NSMetadataItemDisplayNameKey = @"kMDItemDisplayName";
NSString *const NSMetadataItemPathKey = @"kMDItemPath";
NSString *const NSMetadataItemURLKey = @"kMDItemURL";
NSString *const NSMetadataItemFSSizeKey = @"kMDItemFSSize";
NSString *const NSMetadataItemFSCreationDateKey = @"kMDItemFSCreationDate";
NSString *const NSMetadataItemFSContentChangeDateKey = @"kMDItemFSContentChangeDate";
NSString *const NSMetadataItemContentTypeKey = @"kMDItemContentType";
NSString *const NSMetadataItemContentTypeTreeKey = @"kMDItemContentTypeTree";
NSString *const NSMetadataItemContentCreationDateKey = @"kMDItemContentCreationDate";
NSString *const NSMetadataItemContentModificationDateKey = @"kMDItemContentModificationDate";
NSString *const NSMetadataItemAttributeChangeDateKey = @"kMDItemAttributeChangeDate";

static NSDate *dateOf(struct timespec t) {
    return [NSDate dateWithTimeIntervalSince1970:(NSTimeInterval)t.tv_sec + (NSTimeInterval)t.tv_nsec / 1e9];
}

// the type tables are CoreServices', which Foundation does not link
static NSString *contentType(NSString *path, BOOL directory) {
    static CFStringRef (*preferred)(CFStringRef, CFStringRef, CFStringRef);
    static dispatch_once_t once;
    NSString *extension = [path pathExtension], *type = nil;

    dispatch_once(&once, ^{
        void *image = dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_LAZY);

        preferred = image != NULL ? dlsym(image, "UTTypeCreatePreferredIdentifierForTag") : NULL;
    });
    if (preferred != NULL && [extension length] > 0)
        type = [(NSString *)preferred(CFSTR("public.filename-extension"), (CFStringRef)extension, NULL) autorelease];
    if (type == nil || [type hasPrefix:@"dyn."])
        type = directory ? @"public.folder" : @"public.data";
    return type;
}

static NSArray *typeTree(NSString *type) {
    static NSString *const parents[] = {
        @"public.item", @"public.data", @"public.content", @"public.composite-content", @"public.text", @"public.plain-text",
        @"public.source-code", @"public.script", @"public.image", @"public.audiovisual-content", @"public.movie", @"public.video",
        @"public.audio", @"public.archive", @"public.directory", @"public.folder", @"com.apple.package", @"com.apple.bundle",
        @"public.executable", @"com.apple.application",
    };
    Boolean (*conforms)(CFStringRef, CFStringRef) = dlsym(RTLD_DEFAULT, "UTTypeConformsTo");
    NSMutableArray *tree = [NSMutableArray arrayWithObject:type];

    for (size_t i = 0; conforms != NULL && i < sizeof(parents) / sizeof(parents[0]); i++) {
        if (![parents[i] isEqual:type] && conforms((CFStringRef)type, (CFStringRef)parents[i]))
            [tree addObject:parents[i]];
    }
    return tree;
}

@implementation NSMetadataItem

- (instancetype)initWithURL:(NSURL *)url {
    struct stat st;

    if ((self = [super init]) == nil)
        return nil;
    if (![url isFileURL] || lstat([[url path] fileSystemRepresentation], &st) != 0) {
        [self release];
        return nil;
    }
    _url = [url copy];
    return self;
}

- (void)dealloc {
    [_url release];
    [super dealloc];
}

- (NSArray *)attributes {
    NSArray *all = [NSArray arrayWithObjects:NSMetadataItemFSNameKey, NSMetadataItemDisplayNameKey, NSMetadataItemPathKey, NSMetadataItemURLKey, NSMetadataItemFSSizeKey,
                                             NSMetadataItemFSCreationDateKey, NSMetadataItemFSContentChangeDateKey, NSMetadataItemContentTypeKey,
                                             NSMetadataItemContentTypeTreeKey, NSMetadataItemContentCreationDateKey, NSMetadataItemContentModificationDateKey,
                                             NSMetadataItemAttributeChangeDateKey, nil];
    NSMutableArray *known = [NSMutableArray array];

    for (NSString *key in all) {
        if ([self valueForAttribute:key] != nil)
            [known addObject:key];
    }
    return known;
}

- (id)valueForAttribute:(NSString *)key {
    NSString *path = [_url path];
    struct stat st;

    if ([key isEqual:NSMetadataItemPathKey])
        return path;
    if ([key isEqual:NSMetadataItemFSNameKey])
        return [path lastPathComponent];
    if ([key isEqual:NSMetadataItemURLKey])
        return _url;
    if ([key isEqual:NSMetadataItemDisplayNameKey])
        return [[NSFileManager defaultManager] displayNameAtPath:path];
    // the rest is read from the file, a file that is gone has none of it
    if (lstat([path fileSystemRepresentation], &st) != 0)
        return nil;
    if ([key isEqual:NSMetadataItemFSSizeKey])
        return S_ISDIR(st.st_mode) ? nil : [NSNumber numberWithLongLong:st.st_size];
    if ([key isEqual:NSMetadataItemContentTypeKey])
        return contentType(path, S_ISDIR(st.st_mode));
    if ([key isEqual:NSMetadataItemContentTypeTreeKey])
        return typeTree(contentType(path, S_ISDIR(st.st_mode)));
    if ([key isEqual:NSMetadataItemFSCreationDateKey] || [key isEqual:NSMetadataItemContentCreationDateKey])
        return dateOf(st.st_birthtimespec);
    if ([key isEqual:NSMetadataItemFSContentChangeDateKey] || [key isEqual:NSMetadataItemContentModificationDateKey])
        return dateOf(st.st_mtimespec);
    if ([key isEqual:NSMetadataItemAttributeChangeDateKey])
        return dateOf(st.st_ctimespec);
    return nil;
}

- (NSDictionary *)valuesForAttributes:(NSArray *)keys {
    NSMutableDictionary *values = [NSMutableDictionary dictionary];

    for (NSString *key in keys) {
        id value = [self valueForAttribute:key];

        if (value != nil)
            [values setObject:value forKey:key];
    }
    return values;
}

// predicates and sort descriptors name the attributes as keys
- (id)valueForUndefinedKey:(NSString *)key {
    return [self valueForAttribute:key];
}

- (BOOL)isEqual:(id)other {
    return other == self || ([other isKindOfClass:[NSMetadataItem class]] && [[other valueForAttribute:NSMetadataItemPathKey] isEqual:[_url path]]);
}

- (NSUInteger)hash {
    return [[_url path] hash];
}

@end

@implementation NSMetadataQueryAttributeValueTuple

- (instancetype)_initWithAttribute:(NSString *)attribute value:(id)value count:(NSUInteger)count {
    if ((self = [super init]) != nil) {
        _attribute = [attribute copy];
        _value = [value retain];
        _count = count;
    }
    return self;
}

- (void)dealloc {
    [_attribute release];
    [_value release];
    [super dealloc];
}

- (NSString *)attribute {
    return _attribute;
}

- (id)value {
    return _value;
}

- (NSUInteger)count {
    return _count;
}

@end

@implementation NSMetadataQueryResultGroup

- (instancetype)_initWithAttribute:(NSString *)attribute value:(id)value results:(NSArray *)results subgroups:(NSArray *)subgroups {
    if ((self = [super init]) != nil) {
        _attribute = [attribute copy];
        _value = [value retain];
        _results = [results copy];
        _subgroups = [subgroups copy];
    }
    return self;
}

- (void)dealloc {
    [_attribute release];
    [_value release];
    [_results release];
    [_subgroups release];
    [super dealloc];
}

- (NSString *)attribute {
    return _attribute;
}

- (id)value {
    return _value;
}

- (NSArray *)subgroups {
    return _subgroups;
}

- (NSArray *)results {
    return _results;
}

- (NSUInteger)resultCount {
    return [_results count];
}

- (id)resultAtIndex:(NSUInteger)index {
    return [_results objectAtIndex:index];
}

@end

// one walk over the files, which the query cancels when it stops or starts anew
@interface _NSMetadataWalk : NSObject {
  @public
    volatile BOOL cancelled;
}
@end

@implementation _NSMetadataWalk
@end

// Spotlight shows a package as one file, and neither hidden files nor what is inside a hidden folder
static BOOL isPackage(const char *name) {
    static const char *const kinds[] = { ".app", ".bundle", ".framework", ".plugin", ".kext", ".xpc", ".appex", ".prefPane", ".photoslibrary" };
    const char *extension = strrchr(name, '.');

    for (size_t i = 0; extension != NULL && i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        if (strcasecmp(extension, kinds[i]) == 0)
            return YES;
    }
    return NO;
}

static NSArray *mountedVolumes(BOOL local) {
    NSMutableArray *paths = [NSMutableArray array];
    int count = getfsstat(NULL, 0, MNT_NOWAIT);
    struct statfs *mounts = calloc(count > 0 ? count : 1, sizeof(*mounts));

    count = getfsstat(mounts, (count > 0 ? count : 1) * sizeof(*mounts), MNT_NOWAIT);

    for (int i = 0; i < count; i++) {
        BOOL browsable = (mounts[i].f_flags & MNT_DONTBROWSE) == 0 && strcmp(mounts[i].f_fstypename, "devfs") != 0;

        if (browsable && ((mounts[i].f_flags & MNT_LOCAL) != 0) == local)
            [paths addObject:[[NSFileManager defaultManager] stringWithFileSystemRepresentation:mounts[i].f_mntonname length:strlen(mounts[i].f_mntonname)]];
    }
    free(mounts);
    return paths;
}

@implementation NSMetadataQuery

- (instancetype)init {
    if ((self = [super init]) != nil) {
        _notificationBatchingInterval = 1.0;
        _results = [[NSMutableArray alloc] init];
    }
    return self;
}

- (void)dealloc {
    if (_run != nil)
        ((_NSMetadataWalk *)_run)->cancelled = YES;
    [_run release];
    [_predicate release];
    [_sortDescriptors release];
    [_valueListAttributes release];
    [_groupingAttributes release];
    [_searchScopes release];
    [_searchItems release];
    [_operationQueue release];
    [_results release];
    [super dealloc];
}

// a changed question throws the answers away and asks again
- (void)_restart {
    if (!_started || _stopped)
        return;
    [self stopQuery];
    [self startQuery];
}

- (id<NSMetadataQueryDelegate>)delegate {
    return _delegate;
}

- (void)setDelegate:(id<NSMetadataQueryDelegate>)delegate {
    _delegate = delegate;
}

#define COPIED(type, name, setter, ivar)                                                                               \
    -(type)name {                                                                                                      \
        return ivar;                                                                                                   \
    }                                                                                                                  \
    -(void)setter : (type)value {                                                                                      \
        if (value != ivar) {                                                                                           \
            [ivar autorelease];                                                                                        \
            ivar = [value copy];                                                                                       \
        }                                                                                                              \
        [self _restart];                                                                                               \
    }

COPIED(NSPredicate *, predicate, setPredicate, _predicate)
COPIED(NSArray *, groupingAttributes, setGroupingAttributes, _groupingAttributes)
COPIED(NSArray *, searchItems, setSearchItems, _searchItems)

- (NSArray *)sortDescriptors {
    return _sortDescriptors != nil ? _sortDescriptors : [NSArray array];
}

- (void)setSortDescriptors:(NSArray *)descriptors {
    [_sortDescriptors autorelease];
    _sortDescriptors = [descriptors copy];
    [self _restart];
}

- (NSArray *)valueListAttributes {
    return _valueListAttributes != nil ? _valueListAttributes : [NSArray array];
}

- (void)setValueListAttributes:(NSArray *)attributes {
    [_valueListAttributes autorelease];
    _valueListAttributes = [attributes copy];
    [self _restart];
}

- (NSArray *)searchScopes {
    return _searchScopes != nil ? _searchScopes : [NSArray array];
}

- (void)setSearchScopes:(NSArray *)scopes {
    [_searchScopes autorelease];
    _searchScopes = [scopes copy];
    [self _restart];
}

- (NSOperationQueue *)operationQueue {
    return _operationQueue;
}

- (void)setOperationQueue:(NSOperationQueue *)queue {
    [_operationQueue autorelease];
    _operationQueue = [queue retain];
}

- (NSTimeInterval)notificationBatchingInterval {
    return _notificationBatchingInterval;
}

- (void)setNotificationBatchingInterval:(NSTimeInterval)interval {
    _notificationBatchingInterval = interval;
}

- (BOOL)isStarted {
    return _started;
}

- (BOOL)isGathering {
    return _gathering;
}

- (BOOL)isStopped {
    return _stopped;
}

// the folders to walk, with a folder inside another one left out
- (NSArray *)_roots {
    NSMutableArray *paths = [NSMutableArray array], *roots = [NSMutableArray array];
    NSArray *scopes = [_searchScopes count] > 0 ? _searchScopes : [NSArray arrayWithObject:NSMetadataQueryLocalComputerScope];

    for (id scope in scopes) {
        if ([scope isKindOfClass:[NSURL class]]) {
            if ([scope isFileURL])
                [paths addObject:[scope path]];
        } else if ([scope isEqual:NSMetadataQueryUserHomeScope]) {
            [paths addObject:NSHomeDirectory()];
        } else if ([scope isEqual:NSMetadataQueryLocalComputerScope] || [scope isEqual:NSMetadataQueryIndexedLocalComputerScope]) {
            [paths addObjectsFromArray:mountedVolumes(YES)];
            [paths addObject:NSHomeDirectory()];
        } else if ([scope isEqual:NSMetadataQueryNetworkScope]) {
            [paths addObjectsFromArray:mountedVolumes(NO)];
        } else if ([scope isKindOfClass:[NSString class]] && [scope isAbsolutePath]) {
            [paths addObject:[scope stringByStandardizingPath]];
        }
    }
    for (NSString *path in [paths sortedArrayUsingSelector:@selector(compare:)]) {
        BOOL inside = NO;

        for (NSString *root in roots) {
            struct stat outer, inner;

            // a volume mounted below another is not reached by its walk
            if ([path isEqual:root] || ([path hasPrefix:[root isEqual:@"/"] ? @"/" : [root stringByAppendingString:@"/"]] &&
                                        stat([root fileSystemRepresentation], &outer) == 0 && stat([path fileSystemRepresentation], &inner) == 0 && outer.st_dev == inner.st_dev))
                inside = YES;
        }
        if (!inside)
            [roots addObject:path];
    }
    return roots;
}

- (void)_deliver:(void (^)(void))block {
    if (_operationQueue != nil)
        [_operationQueue addOperationWithBlock:block];
    else
        dispatch_async(dispatch_get_main_queue(), block);
}

- (void)_post:(NSNotificationName)name {
    [[NSNotificationCenter defaultCenter] postNotificationName:name object:self];
}

- (void)_take:(NSArray *)found from:(_NSMetadataWalk *)walk done:(BOOL)done {
    if (walk != _run || walk->cancelled)
        return;
    for (NSMetadataItem *item in found) {
        id object = item;

        if ([_delegate respondsToSelector:@selector(metadataQuery:replacementObjectForResultObject:)])
            object = [_delegate metadataQuery:self replacementObjectForResultObject:item];
        if (object != nil)
            [_results addObject:object];
    }
    if ([found count] > 0 && [_sortDescriptors count] > 0)
        [_results sortUsingDescriptors:_sortDescriptors];
    if (!done) {
        [self _post:NSMetadataQueryGatheringProgressNotification];
        return;
    }
    _gathering = NO;
    [self _post:NSMetadataQueryDidFinishGatheringNotification];
}

- (BOOL)startQuery {
    _NSMetadataWalk *walk;
    NSPredicate *predicate = _predicate;
    NSArray *items = _searchItems, *roots;
    NSTimeInterval interval = _notificationBatchingInterval;

    if (predicate == nil || (_started && !_stopped))
        return NO;
    roots = items == nil ? [self _roots] : nil;
    walk = [[_NSMetadataWalk alloc] init];
    [_run release];
    _run = walk;
    [_results removeAllObjects];
    _started = _gathering = YES;
    _stopped = NO;
    [self _deliver:^{
        if (walk == _run && !walk->cancelled)
            [self _post:NSMetadataQueryDidStartGatheringNotification];
    }];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        NSMutableArray *found = [NSMutableArray array];
        __block NSMutableArray *batch = found;
        __block CFAbsoluteTime last = CFAbsoluteTimeGetCurrent();
        void (^consider)(NSMetadataItem *) = ^(NSMetadataItem *item) {
            BOOL matches = NO;

            // a predicate that does not fit an item, such as a number compared with text, is no match
            @try {
                matches = item != nil && [predicate evaluateWithObject:item];
            } @catch (NSException *exception) {
            }
            if (matches)
                [batch addObject:item];
            if ([batch count] > 0 && CFAbsoluteTimeGetCurrent() - last > interval) {
                NSArray *ready = [[batch copy] autorelease];

                [batch removeAllObjects];
                last = CFAbsoluteTimeGetCurrent();
                [self _deliver:^{ [self _take:ready from:walk done:NO]; }];
            }
        };

        for (id item in items) {
            @autoreleasepool {
                if (walk->cancelled)
                    break;
                consider([item isKindOfClass:[NSURL class]] ? [[[NSMetadataItem alloc] initWithURL:item] autorelease] : item);
            }
        }
        for (NSString *root in roots) {
            char *paths[] = { (char *)[root fileSystemRepresentation], NULL };
            FTS *tree = fts_open(paths, FTS_PHYSICAL | FTS_XDEV | FTS_NOCHDIR, NULL);
            FTSENT *entry;

            while (tree != NULL && !walk->cancelled && (entry = fts_read(tree)) != NULL) {
                @autoreleasepool {
                    NSString *path;

                    if (entry->fts_info == FTS_DP || entry->fts_level == 0)
                        continue;
                    if (entry->fts_name[0] == '.') {
                        fts_set(tree, entry, FTS_SKIP);
                        continue;
                    }
                    if (entry->fts_info == FTS_D && isPackage(entry->fts_name))
                        fts_set(tree, entry, FTS_SKIP);
                    path = [[NSFileManager defaultManager] stringWithFileSystemRepresentation:entry->fts_path length:strlen(entry->fts_path)];
                    if (path != nil)
                        consider([[[NSMetadataItem alloc] initWithURL:[NSURL fileURLWithPath:path isDirectory:entry->fts_info == FTS_D]] autorelease]);
                }
            }
            if (tree != NULL)
                fts_close(tree);
        }
        // a __block variable does not retain, the block below keeps the array itself
        NSArray *rest = [[batch copy] autorelease];
        [self _deliver:^{ [self _take:rest from:walk done:YES]; }];
    });
    return YES;
}

- (void)stopQuery {
    if (!_started || _stopped)
        return;
    ((_NSMetadataWalk *)_run)->cancelled = YES;
    _stopped = YES;
    _gathering = NO;
}

// the results never change once gathered, so there are no updates to hold back
- (void)disableUpdates {
    _disabled++;
}

- (void)enableUpdates {
    if (_disabled > 0)
        _disabled--;
}

- (NSUInteger)resultCount {
    return [_results count];
}

- (id)resultAtIndex:(NSUInteger)index {
    return [_results objectAtIndex:index];
}

- (NSArray *)results {
    return [[_results copy] autorelease];
}

- (NSUInteger)indexOfResult:(id)result {
    return [_results indexOfObject:result];
}

- (void)enumerateResultsUsingBlock:(void (^)(id, NSUInteger, BOOL *))block {
    [self enumerateResultsWithOptions:0 usingBlock:block];
}

- (void)enumerateResultsWithOptions:(NSEnumerationOptions)options usingBlock:(void (^)(id, NSUInteger, BOOL *))block {
    [[self results] enumerateObjectsWithOptions:options usingBlock:block];
}

- (id)_valueOf:(NSString *)attribute in:(id)result {
    id value = [result isKindOfClass:[NSMetadataItem class]] ? [result valueForAttribute:attribute] : [result valueForKey:attribute];

    if (value != nil && [_delegate respondsToSelector:@selector(metadataQuery:replacementValueForAttribute:value:)])
        value = [_delegate metadataQuery:self replacementValueForAttribute:attribute value:value];
    return value;
}

- (id)valueOfAttribute:(NSString *)attribute forResultAtIndex:(NSUInteger)index {
    return [self _valueOf:attribute in:[_results objectAtIndex:index]];
}

// the groups of RESULTS by the first of ATTRIBUTES, in the order their values first turn up
- (NSArray *)_groups:(NSArray *)results by:(NSArray *)attributes {
    NSMutableArray *order = [NSMutableArray array], *groups = [NSMutableArray array];
    NSMutableDictionary *members = [NSMutableDictionary dictionary];
    NSString *attribute;

    if ([attributes count] == 0)
        return nil;
    attribute = [attributes objectAtIndex:0];
    for (id result in results) {
        id value = [self _valueOf:attribute in:result];

        if (value == nil)
            continue;
        if ([members objectForKey:value] == nil) {
            [members setObject:[NSMutableArray array] forKey:value];
            [order addObject:value];
        }
        [[members objectForKey:value] addObject:result];
    }
    for (id value in order) {
        NSArray *inside = [members objectForKey:value];
        NSArray *subgroups = [self _groups:inside by:[attributes subarrayWithRange:NSMakeRange(1, [attributes count] - 1)]];

        [groups addObject:[[[NSMetadataQueryResultGroup alloc] _initWithAttribute:attribute value:value results:inside subgroups:subgroups] autorelease]];
    }
    return groups;
}

- (NSArray *)groupedResults {
    NSArray *groups = [self _groups:_results by:_groupingAttributes];

    return groups != nil ? groups : [NSArray array];
}

- (NSDictionary *)valueLists {
    NSMutableDictionary *lists = [NSMutableDictionary dictionary];

    for (NSString *attribute in _valueListAttributes) {
        NSMutableArray *tuples = [NSMutableArray array];

        for (NSMetadataQueryResultGroup *group in [self _groups:_results by:[NSArray arrayWithObject:attribute]])
            [tuples addObject:[[[NSMetadataQueryAttributeValueTuple alloc] _initWithAttribute:attribute value:[group value] count:[group resultCount]] autorelease]];
        [lists setObject:tuples forKey:attribute];
    }
    return lists;
}

@end
