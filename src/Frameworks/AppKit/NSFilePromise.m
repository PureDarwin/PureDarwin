// NSFilePromise.m - files promised on a pasteboard, written only once the receiver asks for them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSFilePromise.h>
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import "NSFilePromisePrivate.h"

// a list of { token, type, pid }, one per promised file, so a receiver can find the provider
NSString *const PDFilePromisePboardType = @"org.puredarwin.pasteboard.file-promises";

// between processes the receiver asks with the first and the provider answers with the second
static NSString *const PDPromiseRequest = @"org.puredarwin.file-promise.request";
static NSString *const PDPromiseReply = @"org.puredarwin.file-promise.reply";

// how long a receiver waits for another process to name the file it promised
static const NSTimeInterval PDPromiseNameTimeout = 10;

static NSError *PDPromiseError(NSInteger code, NSString *path)
{
    return [NSError errorWithDomain:NSCocoaErrorDomain code:code userInfo:path ? @{ NSFilePathErrorKey : path } : nil];
}

// the names given to promises that are not written yet, two of the same name can come in one drag
static NSMutableSet *PDPromisedPaths(void)
{
    static NSMutableSet *paths;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ paths = [NSMutableSet new]; });
    return paths;
}

// a file already there stays, the promised one takes the next free name
static NSURL *PDFreeURL(NSURL *directory, NSString *name)
{
    NSMutableSet *promised = PDPromisedPaths();
    NSString *path = [[directory path] stringByAppendingPathComponent:name];
    NSString *base = [path stringByDeletingPathExtension], *extension = [path pathExtension];

    @synchronized(promised) {
        for (NSUInteger n = 2; [promised containsObject:path] || [[NSFileManager defaultManager] fileExistsAtPath:path]; n++) {
            path = [NSString stringWithFormat:@"%@ %lu", base, (unsigned long)n];
            if ([extension length])
                path = [path stringByAppendingPathExtension:extension];
        }
        [promised addObject:path];
    }
    return [NSURL fileURLWithPath:path];
}

@interface NSFilePromiseProvider (PDPrivate)
- (NSURL *)_pdFulfilInDirectory:(NSURL *)directory completion:(void (^)(NSURL *, NSError *))completion;
@end

// a provider on a pasteboard, kept until that pasteboard has new contents
@interface PDPromisedFile : NSObject {
@public
    NSFilePromiseProvider *_provider;
    NSString *_pasteboard;
    NSInteger _changeCount;
    BOOL _requested;
}
@end

@implementation PDPromisedFile

- (void)dealloc
{
    [_provider release];
    [_pasteboard release];
    [super dealloc];
}

@end

// what this process has promised, by token
static NSMutableDictionary *PDPromisedFiles(void)
{
    static NSMutableDictionary *files;
    static dispatch_once_t once;

    dispatch_once(&once, ^{ files = [[NSMutableDictionary alloc] init]; });
    return files;
}

@interface PDFilePromiseServer : NSObject
@end

@implementation PDFilePromiseServer

+ (void)request:(NSNotification *)note
{
    NSDictionary *info = [note userInfo];
    NSString *token = [note object], *reply = [info objectForKey:@"reply"], *directory = [info objectForKey:@"directory"];
    PDPromisedFile *file = token ? [PDPromisedFiles() objectForKey:token] : nil;
    NSDistributedNotificationCenter *center = [NSDistributedNotificationCenter defaultCenter];
    NSURL *url;

    // a token travels in the open once it is used, so another process can redeem it one time only
    if (file == nil || file->_requested || reply == nil || directory == nil)
        return;
    file->_requested = YES;
    url = [file->_provider _pdFulfilInDirectory:[NSURL fileURLWithPath:directory] completion:^(NSURL *written, NSError *error) {
        NSMutableDictionary *done = [NSMutableDictionary dictionaryWithObject:[written path] ?: @"" forKey:@"done"];

        if (error != nil) {
            [done setObject:[error domain] forKey:@"domain"];
            [done setObject:[NSNumber numberWithInteger:[error code]] forKey:@"code"];
        }
        [center postNotificationName:PDPromiseReply object:reply userInfo:done deliverImmediately:YES];
    }];
    if (url != nil)
        [center postNotificationName:PDPromiseReply object:reply userInfo:@{ @"path" : [url path] } deliverImmediately:YES];
}

@end

@implementation NSFilePromiseProvider

- (instancetype)init
{
    if ((self = [super init]) != nil)
        _fileType = [@"" copy];
    return self;
}

- (instancetype)initWithFileType:(NSString *)fileType delegate:(id<NSFilePromiseProviderDelegate>)delegate
{
    if ((self = [self init]) != nil) {
        [self setFileType:fileType];
        [self setDelegate:delegate];
    }
    return self;
}

- (void)dealloc
{
    objc_destroyWeak(&_delegate);
    [_fileType release];
    [_userInfo release];
    [_token release];
    [super dealloc];
}

- (NSString *)fileType
{
    return _fileType;
}

- (void)setFileType:(NSString *)type
{
    NSString *old = _fileType;

    _fileType = [type copy];
    [old release];
}

- (id<NSFilePromiseProviderDelegate>)delegate
{
    return objc_loadWeak(&_delegate);
}

- (void)setDelegate:(id<NSFilePromiseProviderDelegate>)delegate
{
    objc_storeWeak(&_delegate, delegate);
}

- (id)userInfo
{
    return _userInfo;
}

- (void)setUserInfo:(id)info
{
    id old = _userInfo;

    _userInfo = [info retain];
    [old release];
}

- (NSArray *)writableTypesForPasteboard:(NSPasteboard *)pasteboard
{
    NSMutableDictionary *files = PDPromisedFiles();
    PDPromisedFile *file = [[[PDPromisedFile alloc] init] autorelease];
    NSString *name = [pasteboard name] ?: @"";

    // the promises of what the pasteboard held before can no longer be asked for
    for (NSString *token in [files allKeys]) {
        PDPromisedFile *old = [files objectForKey:token];

        if ([old->_pasteboard isEqualToString:name] && old->_changeCount != [pasteboard changeCount])
            [files removeObjectForKey:token];
    }
    if (_token == nil)
        _token = [[[NSUUID UUID] UUIDString] copy];
    file->_provider = [self retain];
    file->_pasteboard = [name copy];
    file->_changeCount = [pasteboard changeCount];
    [files setObject:file forKey:_token];
    return @[ PDFilePromisePboardType ];
}

// the promise says what is coming and from whom, never the file itself
- (id)pasteboardPropertyListForType:(NSString *)type
{
    static dispatch_once_t once;

    if (![type isEqualToString:PDFilePromisePboardType])
        return nil;
    dispatch_once(&once, ^{
        [[NSDistributedNotificationCenter defaultCenter] addObserver:[PDFilePromiseServer class] selector:@selector(request:)
                                                                name:PDPromiseRequest object:nil];
    });
    if (_token == nil)
        return nil;
    return @[ @{ @"token" : _token, @"type" : _fileType ?: @"", @"pid" : [NSNumber numberWithInt:[[NSProcessInfo processInfo] processIdentifier]] } ];
}

// names the file at once, then has the delegate write it on its queue after the current event is over
- (NSURL *)_pdFulfilInDirectory:(NSURL *)directory completion:(void (^)(NSURL *, NSError *))completion
{
    id<NSFilePromiseProviderDelegate> delegate = [self delegate];
    NSString *name = [[delegate filePromiseProvider:self fileNameForType:_fileType] lastPathComponent];
    NSOperationQueue *queue = nil;
    NSURL *url;

    if ([name length] == 0 || [name isEqualToString:@".."] || [name isEqualToString:@"."] || [name isEqualToString:@"/"]) {
        completion(nil, PDPromiseError(NSFileWriteInvalidFileNameError, name));
        return nil;
    }
    url = PDFreeURL(directory, name);
    if ([delegate respondsToSelector:@selector(operationQueueForFilePromiseProvider:)])
        queue = [delegate operationQueueForFilePromiseProvider:self];
    if (queue == nil)
        queue = [NSOperationQueue mainQueue];
    completion = [[completion copy] autorelease];
    dispatch_async(dispatch_get_main_queue(), ^{
        [queue addOperationWithBlock:^{
            [delegate filePromiseProvider:self writePromiseToURL:url completionHandler:^(NSError *error) {
                NSMutableSet *promised = PDPromisedPaths();

                @synchronized(promised) { [promised removeObject:[url path]]; }
                completion(url, error);
            }];
        }];
    });
    return url;
}

@end

// one answer from the process that made a promise
@interface PDFilePromiseWaiter : NSObject {
@public
    NSString *_reply;
    NSString *_path;
    BOOL _done;
    void (^_completion)(NSURL *, NSError *);
}
@end

@implementation PDFilePromiseWaiter

- (void)dealloc
{
    [_reply release];
    [_path release];
    [_completion release];
    [super dealloc];
}

- (void)reply:(NSNotification *)note
{
    NSDictionary *info = [note userInfo];
    NSString *done = [info objectForKey:@"done"], *domain = [info objectForKey:@"domain"];

    if ([info objectForKey:@"path"] != nil) {
        [_path release];
        _path = [[info objectForKey:@"path"] copy];
    }
    if (done == nil)
        return;
    _done = YES;
    _completion([done length] ? [NSURL fileURLWithPath:done] : nil,
                domain ? [NSError errorWithDomain:domain code:[[info objectForKey:@"code"] integerValue] userInfo:nil] : nil);
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:self];
    [self autorelease];
}

@end

// asks the promising process for the file, and waits only until it has named it
static NSString *PDFulfilRemotely(NSString *token, NSURL *directory, void (^completion)(NSURL *, NSError *))
{
    PDFilePromiseWaiter *waiter = [[PDFilePromiseWaiter alloc] init];
    NSDistributedNotificationCenter *center = [NSDistributedNotificationCenter defaultCenter];
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:PDPromiseNameTimeout];
    NSString *path;

    waiter->_reply = [[[NSUUID UUID] UUIDString] copy];
    waiter->_completion = [completion copy];
    [center addObserver:waiter selector:@selector(reply:) name:PDPromiseReply object:waiter->_reply];
    // the waiter releases itself with the last answer
    [[waiter retain] autorelease];
    [center postNotificationName:PDPromiseRequest object:token userInfo:@{ @"reply" : waiter->_reply, @"directory" : [directory path] }
              deliverImmediately:YES];
    while (waiter->_path == nil && !waiter->_done && [limit timeIntervalSinceNow] > 0) {
        if (![[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]])
            [NSThread sleepForTimeInterval:0.01];
    }
    path = [[waiter->_path retain] autorelease];
    // a refusal has answered already and let go of the waiter
    if (path == nil && !waiter->_done) {
        [center removeObserver:waiter];
        [waiter release];
        completion(nil, PDPromiseError(NSFileReadUnknownError, nil));
    }
    return path;
}

@implementation NSFilePromiseReceiver

+ (NSArray *)readableDraggedTypes
{
    return @[ PDFilePromisePboardType ];
}

+ (NSArray *)readableTypesForPasteboard:(NSPasteboard *)pasteboard
{
    return [self readableDraggedTypes];
}

+ (NSPasteboardReadingOptions)readingOptionsForType:(NSString *)type pasteboard:(NSPasteboard *)pasteboard
{
    return NSPasteboardReadingAsPropertyList;
}

- (instancetype)initWithPasteboardPropertyList:(id)propertyList ofType:(NSString *)type
{
    if ((self = [super init]) == nil)
        return nil;
    if ([propertyList isKindOfClass:[NSData class]])
        propertyList = [NSPropertyListSerialization propertyListWithData:propertyList options:0 format:NULL error:NULL];
    if (![type isEqualToString:PDFilePromisePboardType] || ![propertyList isKindOfClass:[NSArray class]] || [propertyList count] == 0) {
        [self release];
        return nil;
    }
    _promises = [propertyList copy];
    _fileNames = [[NSArray alloc] init];
    return self;
}

- (void)dealloc
{
    [_promises release];
    [_fileNames release];
    [super dealloc];
}

- (NSArray *)fileTypes
{
    return [_promises valueForKey:@"type"];
}

- (NSArray *)fileNames
{
    return [[_fileNames retain] autorelease];
}

- (void)receivePromisedFilesAtDestination:(NSURL *)destinationDir options:(NSDictionary *)options operationQueue:(NSOperationQueue *)operationQueue
                                   reader:(void (^)(NSURL *fileURL, NSError *errorOrNil))reader
{
    NSMutableArray *names = [NSMutableArray array];

    reader = [[reader copy] autorelease];
    for (NSDictionary *promise in _promises) {
        NSString *token = [promise objectForKey:@"token"];
        PDPromisedFile *file = [PDPromisedFiles() objectForKey:token];
        NSString *path;
        void (^completion)(NSURL *, NSError *) = ^(NSURL *url, NSError *error) {
            [operationQueue addOperationWithBlock:^{ reader(url ?: destinationDir, error); }];
        };

        if (file != nil)
            path = [[file->_provider _pdFulfilInDirectory:destinationDir completion:completion] path];
        else
            path = PDFulfilRemotely(token, destinationDir, completion);
        if (path != nil)
            [names addObject:[path lastPathComponent]];
    }
    [_fileNames release];
    _fileNames = [names copy];
}

@end
