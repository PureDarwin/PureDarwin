/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSFileHandle.h>
#import <Foundation/NSError.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSData.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSString.h>
#include <CoreFoundation/CFData.h>
#include <CoreFoundation/CFString.h>
#import <Foundation/NSNotification.h>
#import <Foundation/NSThread.h>
#import <Foundation/NSValue.h>
#include <CoreFoundation/CFRunLoop.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <objc/runtime.h>

extern id objc_initWeak(id *location, id object);
extern id objc_loadWeakRetained(id *location);
extern void objc_destroyWeak(id *location);

NSString *const NSFileHandleReadToEndOfFileCompletionNotification = @"NSFileHandleReadToEndOfFileCompletionNotification";
NSString *const NSFileHandleConnectionAcceptedNotification = @"NSFileHandleConnectionAcceptedNotification";
NSString *const NSFileHandleNotificationFileHandleItem = @"NSFileHandleNotificationFileHandleItem";

@implementation NSFileHandle {
    int _fd;
    BOOL _closeOnDealloc;
    CFRunLoopRef _waitRunLoop;
    void (^_readabilityHandler)(NSFileHandle *);
    void (^_writeabilityHandler)(NSFileHandle *);
    dispatch_source_t _readSource;
    dispatch_source_t _writeSource;
    dispatch_queue_t _handlerQueue;
}

static NSFileHandle *_open(Class cls, NSString *path, int flags) {
    char buffer[PATH_MAX];
    if (!CFStringGetCString((CFStringRef)path, buffer, sizeof(buffer),
                            kCFStringEncodingUTF8)) {
        return nil;
    }

    int fd = open(buffer, flags);
    if (fd < 0) {
        return nil;
    }
    return [[[cls alloc] initWithFileDescriptor:fd closeOnDealloc:YES] autorelease];
}

// a URL that is not a file URL, or a file that will not open, gives nil and a POSIX error
static NSFileHandle *_openURL(Class cls, NSURL *url, int flags, NSError **error) {
    NSFileHandle *handle = [url isFileURL] ? _open(cls, [url path], flags) : nil;

    if (handle == nil && error)
        *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:[url isFileURL] ? errno : EINVAL userInfo:nil];
    return handle;
}

static BOOL _failed(NSError **error, int code) {
    if (error != NULL)
        *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:code userInfo:nil];
    return NO;
}

static void _cancelSource(dispatch_source_t *source) {
    if (*source == NULL)
        return;
    dispatch_source_cancel(*source);
    dispatch_release(*source);
    *source = NULL;
}

+ (NSFileHandle *)fileHandleForReadingFromURL:(NSURL *)url error:(NSError **)error {
    return _openURL(self, url, O_RDONLY, error);
}

+ (NSFileHandle *)fileHandleForWritingToURL:(NSURL *)url error:(NSError **)error {
    return _openURL(self, url, O_WRONLY, error);
}

+ (NSFileHandle *)fileHandleForUpdatingURL:(NSURL *)url error:(NSError **)error {
    return _openURL(self, url, O_RDWR, error);
}

+ (NSFileHandle *)fileHandleForReadingAtPath:(NSString *)path {
    return _open(self, path, O_RDONLY);
}

+ (NSFileHandle *)fileHandleForWritingAtPath:(NSString *)path {
    return _open(self, path, O_WRONLY);
}

+ (NSFileHandle *)fileHandleForUpdatingAtPath:(NSString *)path {
    return _open(self, path, O_RDWR);
}

+ (NSFileHandle *)standardInput {
    return [self fileHandleWithStandardInput];
}

+ (NSFileHandle *)standardOutput {
    return [self fileHandleWithStandardOutput];
}

+ (NSFileHandle *)standardError {
    return [self fileHandleWithStandardError];
}

+ (NSFileHandle *)nullDevice {
    return [self fileHandleWithNullDevice];
}

+ (NSFileHandle *)fileHandleWithStandardInput {
    return [[[self alloc] initWithFileDescriptor:STDIN_FILENO] autorelease];
}

+ (NSFileHandle *)fileHandleWithStandardOutput {
    return [[[self alloc] initWithFileDescriptor:STDOUT_FILENO] autorelease];
}

+ (NSFileHandle *)fileHandleWithStandardError {
    return [[[self alloc] initWithFileDescriptor:STDERR_FILENO] autorelease];
}

+ (NSFileHandle *)fileHandleWithNullDevice {
    int fd = open("/dev/null", O_RDWR);
    return fd < 0 ? nil : [[[self alloc] initWithFileDescriptor:fd closeOnDealloc:YES] autorelease];
}

- (instancetype)initWithFileDescriptor:(int)fd {
    return [self initWithFileDescriptor:fd closeOnDealloc:NO];
}

- (instancetype)initWithFileDescriptor:(int)fd closeOnDealloc:(BOOL)closeOnDealloc {
    self = [super init];
    if (self != nil) {
        _fd = fd;
        _closeOnDealloc = closeOnDealloc;
    }
    return self;
}

- (void)dealloc {
    _cancelSource(&_readSource);
    _cancelSource(&_writeSource);
    [_readabilityHandler release];
    [_writeabilityHandler release];
    if (_handlerQueue != NULL)
        dispatch_release(_handlerQueue);
    if (_closeOnDealloc && _fd >= 0) {
        close(_fd);
    }
    [super dealloc];
}

- (int)fileDescriptor {
    return _fd;
}

// reads until LENGTH bytes are there, the end of the file, or for a channel until ONCE has given something
- (NSData *)_readUpToLength:(NSUInteger)length once:(BOOL)once error:(int *)code {
    NSMutableData *data = [NSMutableData data];
    unsigned char *chunk = malloc(65536);

    *code = 0;
    while ([data length] < length) {
        NSUInteger want = length - [data length];
        ssize_t got = read(_fd, chunk, want < 65536 ? want : 65536);

        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
            *code = errno;
        if (got <= 0)
            break;
        [data appendBytes:chunk length:(NSUInteger)got];
        if (once)
            break;
    }
    free(chunk);
    return data;
}

- (NSData *)readDataToEndOfFile {
    int code;

    return [self _readUpToLength:NSUIntegerMax once:NO error:&code];
}

- (NSData *)readDataOfLength:(NSUInteger)length {
    int code;

    return [self _readUpToLength:length once:NO error:&code];
}

- (NSData *)readDataUpToLength:(NSUInteger)length error:(NSError **)error {
    int code;
    NSData *data = [self _readUpToLength:length once:NO error:&code];

    // what was read before a failure is still handed over, the next read reports it
    if (code != 0 && [data length] == 0) {
        _failed(error, code);
        return nil;
    }
    return data;
}

- (NSData *)readDataToEndOfFileAndReturnError:(NSError **)error {
    return [self readDataUpToLength:NSUIntegerMax error:error];
}

- (BOOL)writeData:(NSData *)data error:(NSError **)error {
    const unsigned char *bytes = [data bytes];
    NSUInteger remaining = [data length];

    while (remaining > 0) {
        ssize_t wrote = write(_fd, bytes, remaining);

        if (wrote < 0 && errno == EINTR)
            continue;
        if (wrote <= 0)
            return _failed(error, wrote < 0 ? errno : EIO);
        bytes += wrote;
        remaining -= (NSUInteger)wrote;
    }
    return YES;
}

- (void)writeData:(NSData *)data {
    [self writeData:data error:NULL];
}

- (BOOL)getOffset:(unsigned long long *)offsetInFile error:(NSError **)error {
    off_t offset = lseek(_fd, 0, SEEK_CUR);

    if (offset < 0)
        return _failed(error, errno);
    if (offsetInFile != NULL)
        *offsetInFile = (unsigned long long)offset;
    return YES;
}

- (BOOL)seekToEndReturningOffset:(unsigned long long *)offsetInFile error:(NSError **)error {
    off_t offset = lseek(_fd, 0, SEEK_END);

    if (offset < 0)
        return _failed(error, errno);
    if (offsetInFile != NULL)
        *offsetInFile = (unsigned long long)offset;
    return YES;
}

- (BOOL)seekToOffset:(unsigned long long)offset error:(NSError **)error {
    return lseek(_fd, (off_t)offset, SEEK_SET) < 0 ? _failed(error, errno) : YES;
}

- (BOOL)truncateAtOffset:(unsigned long long)offset error:(NSError **)error {
    if (ftruncate(_fd, (off_t)offset) != 0 || lseek(_fd, (off_t)offset, SEEK_SET) < 0)
        return _failed(error, errno);
    return YES;
}

- (BOOL)synchronizeAndReturnError:(NSError **)error {
    return fsync(_fd) != 0 ? _failed(error, errno) : YES;
}

- (unsigned long long)offsetInFile {
    return (unsigned long long)lseek(_fd, 0, SEEK_CUR);
}

- (unsigned long long)seekToEndOfFile {
    return (unsigned long long)lseek(_fd, 0, SEEK_END);
}

- (void)seekToFileOffset:(unsigned long long)offset {
    lseek(_fd, (off_t)offset, SEEK_SET);
}

- (void)truncateFileAtOffset:(unsigned long long)offset {
    ftruncate(_fd, (off_t)offset);
    lseek(_fd, (off_t)offset, SEEK_SET);
}

- (void)synchronizeFile {
    fsync(_fd);
}

NSString *const NSFileHandleDataAvailableNotification =
    @"NSFileHandleDataAvailableNotification";

/*
 * Apple delivers this on the run loop that registered the wait, so that is the
 * one captured here and woken when the descriptor becomes readable. The wait
 * itself is a blocking select on a detached thread, and there is no run-loop
 * source plumbing for descriptors yet.
 */
- (void)__waitForDataThread:(id)ignored {
    int fd = _fd;
    fd_set readSet;

    FD_ZERO(&readSet);
    FD_SET(fd, &readSet);

    /* A failed select still notifies: the observer's read reports the error,
     * which is more useful than never being told. */
    (void)select(fd + 1, &readSet, NULL, NULL, NULL);

    CFRunLoopRef runLoop = _waitRunLoop;

    if (runLoop == NULL) {
        return;
    }

    NSFileHandle *handle = [self retain];

    CFRunLoopPerformBlock(runLoop, kCFRunLoopCommonModes, ^{
        [[NSNotificationCenter defaultCenter]
            postNotificationName:NSFileHandleDataAvailableNotification
                          object:handle];
        [handle release];
    });
    CFRunLoopWakeUp(runLoop);
}

- (void)waitForDataInBackgroundAndNotify {
    _waitRunLoop = CFRunLoopGetCurrent();

    [NSThread detachNewThreadSelector:@selector(__waitForDataThread:)
                             toTarget:self
                           withObject:nil];
}

- (void)readInBackgroundAndNotify {
    [self readInBackgroundAndNotifyForModes:nil];
}

- (void)readInBackgroundAndNotifyForModes:(NSArray *)modes {
    CFRunLoopRef runLoop = (CFRunLoopRef)CFRetain(CFRunLoopGetCurrent());
    NSArray *requestedModes = [modes copy];
    int descriptor;
    int openError;
    @synchronized (self) {
        descriptor = fcntl(_fd, F_DUPFD_CLOEXEC, 0);
        openError = descriptor < 0 ? errno : 0;
    }
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{ @autoreleasepool {
        unsigned char bytes[65536];
        ssize_t count = -1;
        int readError = openError;
        if (descriptor >= 0) {
            do {
                count = read(descriptor, bytes, sizeof(bytes));
            } while (count < 0 && errno == EINTR);
            if (count < 0)
                readError = errno;
            close(descriptor);
        }
        NSDictionary *userInfo;
        if (count < 0) {
            userInfo = [NSDictionary dictionaryWithObject:[NSNumber numberWithInt:readError]
                                                   forKey:@"NSFileHandleError"];
        } else {
            NSData *data = [NSData dataWithBytes:bytes length:(NSUInteger)count];
            userInfo = [NSDictionary dictionaryWithObject:data forKey:NSFileHandleNotificationDataItem];
        }
        CFTypeRef deliveryModes = [requestedModes count] ? (CFTypeRef)requestedModes : kCFRunLoopDefaultMode;
        CFRunLoopPerformBlock(runLoop, deliveryModes, ^{
            [[NSNotificationCenter defaultCenter] postNotificationName:NSFileHandleReadCompletionNotification
                                                                object:self
                                                              userInfo:userInfo];
        });
        CFRunLoopWakeUp(runLoop);
        CFRelease(runLoop);
    } });
    [requestedModes release];
}

// one background read or accept, its result posted on the run loop that asked for it
- (void)_notify:(NSString *)name modes:(NSArray *)modes work:(NSDictionary *(^)(int descriptor))work {
    CFRunLoopRef runLoop = (CFRunLoopRef)CFRetain(CFRunLoopGetCurrent());
    NSArray *requestedModes = [modes copy];
    int descriptor = fcntl(_fd, F_DUPFD_CLOEXEC, 0);
    int openError = descriptor < 0 ? errno : 0;

    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{ @autoreleasepool {
        NSDictionary *userInfo = descriptor < 0
            ? [NSDictionary dictionaryWithObject:[NSNumber numberWithInt:openError] forKey:@"NSFileHandleError"]
            : work(descriptor);

        if (descriptor >= 0)
            close(descriptor);
        CFRunLoopPerformBlock(runLoop, [requestedModes count] ? (CFTypeRef)requestedModes : kCFRunLoopDefaultMode, ^{
            [[NSNotificationCenter defaultCenter] postNotificationName:name object:self userInfo:userInfo];
        });
        CFRunLoopWakeUp(runLoop);
        CFRelease(runLoop);
    } });
    [requestedModes release];
}

- (void)readToEndOfFileInBackgroundAndNotify {
    [self readToEndOfFileInBackgroundAndNotifyForModes:nil];
}

- (void)readToEndOfFileInBackgroundAndNotifyForModes:(NSArray *)modes {
    [self _notify:NSFileHandleReadToEndOfFileCompletionNotification modes:modes work:^NSDictionary *(int descriptor) {
        NSFileHandle *reader = [[[NSFileHandle alloc] initWithFileDescriptor:descriptor] autorelease];
        int code;
        NSData *data = [reader _readUpToLength:NSUIntegerMax once:NO error:&code];
        NSMutableDictionary *userInfo = [NSMutableDictionary dictionaryWithObject:data
                                                                           forKey:NSFileHandleNotificationDataItem];

        if (code != 0)
            [userInfo setObject:[NSNumber numberWithInt:code] forKey:@"NSFileHandleError"];
        return userInfo;
    }];
}

- (void)acceptConnectionInBackgroundAndNotify {
    [self acceptConnectionInBackgroundAndNotifyForModes:nil];
}

- (void)acceptConnectionInBackgroundAndNotifyForModes:(NSArray *)modes {
    [self _notify:NSFileHandleConnectionAcceptedNotification modes:modes work:^NSDictionary *(int descriptor) {
        int connection;

        do {
            connection = accept(descriptor, NULL, NULL);
        } while (connection < 0 && errno == EINTR);
        if (connection < 0)
            return [NSDictionary dictionaryWithObject:[NSNumber numberWithInt:errno] forKey:@"NSFileHandleError"];
        return [NSDictionary dictionaryWithObject:[[[NSFileHandle alloc] initWithFileDescriptor:connection
                                                                                 closeOnDealloc:YES] autorelease]
                                           forKey:NSFileHandleNotificationFileHandleItem];
    }];
}

// the source has its own descriptor, so closing the handle never pulls one from under it.
// it holds the handle weakly, a handle nobody keeps goes away with its handlers
- (dispatch_source_t)_startSource:(dispatch_source_type_t)type call:(void (^)(NSFileHandle *))handler {
    int descriptor = fcntl(_fd, F_DUPFD_CLOEXEC, 0);
    dispatch_source_t source;
    id *weakHandle;

    if (descriptor < 0)
        return NULL;
    if (_handlerQueue == NULL)
        _handlerQueue = dispatch_queue_create("NSFileHandle", NULL);
    source = dispatch_source_create(type, (uintptr_t)descriptor, 0, _handlerQueue);
    if (source == NULL) {
        close(descriptor);
        return NULL;
    }
    weakHandle = calloc(1, sizeof(*weakHandle));
    objc_initWeak(weakHandle, self);
    dispatch_source_set_event_handler(source, ^{ @autoreleasepool {
        NSFileHandle *handle = objc_loadWeakRetained(weakHandle);

        if (handle != nil)
            handler(handle);
        [handle release];
    } });
    dispatch_source_set_cancel_handler(source, ^{
        objc_destroyWeak(weakHandle);
        free(weakHandle);
        close(descriptor);
    });
    dispatch_resume(source);
    return source;
}

- (void (^)(NSFileHandle *))readabilityHandler {
    @synchronized (self) {
        return [[_readabilityHandler retain] autorelease];
    }
}

- (void)setReadabilityHandler:(void (^)(NSFileHandle *))handler {
    @synchronized (self) {
        _cancelSource(&_readSource);
        [_readabilityHandler autorelease];
        _readabilityHandler = [handler copy];
        if (_readabilityHandler != nil)
            _readSource = [self _startSource:DISPATCH_SOURCE_TYPE_READ call:_readabilityHandler];
    }
}

- (void (^)(NSFileHandle *))writeabilityHandler {
    @synchronized (self) {
        return [[_writeabilityHandler retain] autorelease];
    }
}

- (void)setWriteabilityHandler:(void (^)(NSFileHandle *))handler {
    @synchronized (self) {
        _cancelSource(&_writeSource);
        [_writeabilityHandler autorelease];
        _writeabilityHandler = [handler copy];
        if (_writeabilityHandler != nil)
            _writeSource = [self _startSource:DISPATCH_SOURCE_TYPE_WRITE call:_writeabilityHandler];
    }
}

- (BOOL)closeAndReturnError:(NSError **)error {
    BOOL closed = YES;

    @synchronized (self) {
        [self setReadabilityHandler:nil];
        [self setWriteabilityHandler:nil];
        if (_fd >= 0 && close(_fd) != 0)
            closed = _failed(error, errno);
        _fd = -1;
    }
    return closed;
}

- (void)closeFile {
    [self closeAndReturnError:NULL];
}

// a file gives the rest of itself, a channel what one read returns, waiting only while there is nothing
- (NSData *)availableData {
    struct stat status;
    int code;
    BOOL isFile = fstat(_fd, &status) == 0 && S_ISREG(status.st_mode);

    return [self _readUpToLength:isFile ? NSUIntegerMax : 65536 once:!isFile error:&code];
}

@end
