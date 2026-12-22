/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSStream.h>
#import <Foundation/NSData.h>
#import <Foundation/NSString.h>
#import <Foundation/NSURL.h>
#include <CoreFoundation/CFStream.h>
#include <CoreFoundation/CFURL.h>
#include <CoreFoundation/ForFoundationOnly.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

extern Boolean _CFIsObjC(CFTypeID typeID, void *obj);

NSStreamPropertyKey NSStreamFileCurrentOffsetKey = nil;

/* NSStream's own methods are inherited by both subclasses, and CF keeps read
 * and write streams as separate types, so each one dispatches on the actual
 * CFTypeID of self rather than on the class. */
static Boolean __NSStreamIsRead(id self) {
    return CFGetTypeID((CFTypeRef)self) == CFReadStreamGetTypeID();
}

static CFURLRef __NSStreamCopyFileURL(NSString *path) {
    if (!path) {
        return NULL;
    }
    return CFURLCreateWithFileSystemPath(kCFAllocatorDefault, (CFStringRef)path,
                                         kCFURLPOSIXPathStyle, false);
}

/* A stream CF made is the CF object itself. An instance of an ObjC subclass
 * is not one, and the subclass implements the stream. */
static Boolean __NSStreamIsCF(id self) {
    if ([self isKindOfClass:[NSInputStream class]]) {
        return !_CFIsObjC(CFReadStreamGetTypeID(), (void *)self);
    }
    if ([self isKindOfClass:[NSOutputStream class]]) {
        return !_CFIsObjC(CFWriteStreamGetTypeID(), (void *)self);
    }
    return false;
}

/* CF frees a bridged stream through objc_destructInstance, which takes the
 * association with it, so the delegate needs no storage of its own. */
static char __NSStreamDelegateKey;

static const CFOptionFlags __NSStreamClientEvents =
    kCFStreamEventOpenCompleted | kCFStreamEventHasBytesAvailable |
    kCFStreamEventCanAcceptBytes | kCFStreamEventErrorOccurred |
    kCFStreamEventEndEncountered;

static void __NSStreamDeliver(id stream, CFStreamEventType type) {
    id <NSStreamDelegate> delegate = [stream delegate];
    if ([delegate respondsToSelector:@selector(stream:handleEvent:)]) {
        [delegate stream:stream handleEvent:(NSStreamEvent)type];
    }
}

static void __NSReadStreamClientCallBack(CFReadStreamRef stream, CFStreamEventType type, void *info) {
    __NSStreamDeliver((id)stream, type);
}

static void __NSWriteStreamClientCallBack(CFWriteStreamRef stream, CFStreamEventType type, void *info) {
    __NSStreamDeliver((id)stream, type);
}

@implementation NSStream

- (id <NSStreamDelegate>)delegate {
    id delegate = objc_getAssociatedObject(self, &__NSStreamDelegateKey);
    return delegate ? delegate : (id <NSStreamDelegate>)self;
}

- (void)setDelegate:(id <NSStreamDelegate>)delegate {
    if (delegate == (id)self) {
        delegate = nil;
    }
    objc_setAssociatedObject(self, &__NSStreamDelegateKey, delegate, OBJC_ASSOCIATION_ASSIGN);
    if (!__NSStreamIsCF(self)) {
        return;
    }
    /* CF reports every event. The delegate, the stream itself by default,
     * handles the ones it wants. */
    CFStreamClientContext context = { 0, NULL, NULL, NULL, NULL };
    if (__NSStreamIsRead(self)) {
        CFReadStreamSetClient((CFReadStreamRef)self, __NSStreamClientEvents,
                              __NSReadStreamClientCallBack, &context);
    } else {
        CFWriteStreamSetClient((CFWriteStreamRef)self, __NSStreamClientEvents,
                               __NSWriteStreamClientCallBack, &context);
    }
}

- (void)scheduleInRunLoop:(NSRunLoop *)aRunLoop forMode:(NSRunLoopMode)mode {
    if (!__NSStreamIsCF(self)) {
        return;
    }
    if (__NSStreamIsRead(self)) {
        CFReadStreamScheduleWithRunLoop((CFReadStreamRef)self, [aRunLoop getCFRunLoop], (CFStringRef)mode);
    } else {
        CFWriteStreamScheduleWithRunLoop((CFWriteStreamRef)self, [aRunLoop getCFRunLoop], (CFStringRef)mode);
    }
}

- (void)removeFromRunLoop:(NSRunLoop *)aRunLoop forMode:(NSRunLoopMode)mode {
    if (!__NSStreamIsCF(self)) {
        return;
    }
    if (__NSStreamIsRead(self)) {
        CFReadStreamUnscheduleFromRunLoop((CFReadStreamRef)self, [aRunLoop getCFRunLoop], (CFStringRef)mode);
    } else {
        CFWriteStreamUnscheduleFromRunLoop((CFWriteStreamRef)self, [aRunLoop getCFRunLoop], (CFStringRef)mode);
    }
}

- (NSError *)streamError {
    if (!__NSStreamIsCF(self)) {
        return nil;
    }
    CFErrorRef error = __NSStreamIsRead(self)
        ? CFReadStreamCopyError((CFReadStreamRef)self)
        : CFWriteStreamCopyError((CFWriteStreamRef)self);
    return error ? (NSError *)CFAutorelease(error) : nil;
}

- (void)open {
    if (__NSStreamIsRead(self)) {
        CFReadStreamOpen((CFReadStreamRef)self);
    } else {
        CFWriteStreamOpen((CFWriteStreamRef)self);
    }
}

- (void)close {
    if (__NSStreamIsRead(self)) {
        CFReadStreamClose((CFReadStreamRef)self);
    } else {
        CFWriteStreamClose((CFWriteStreamRef)self);
    }
}

- (NSStreamStatus)streamStatus {
    CFStreamStatus status = __NSStreamIsRead(self)
        ? CFReadStreamGetStatus((CFReadStreamRef)self)
        : CFWriteStreamGetStatus((CFWriteStreamRef)self);
    return (NSStreamStatus)status;
}

- (id)propertyForKey:(NSStreamPropertyKey)key {
    CFTypeRef value = __NSStreamIsRead(self)
        ? CFReadStreamCopyProperty((CFReadStreamRef)self, (CFStringRef)key)
        : CFWriteStreamCopyProperty((CFWriteStreamRef)self, (CFStringRef)key);
    return value ? (id)CFAutorelease(value) : nil;
}

- (BOOL)setProperty:(id)property forKey:(NSStreamPropertyKey)key {
    if (__NSStreamIsRead(self)) {
        return CFReadStreamSetProperty((CFReadStreamRef)self, (CFStringRef)key,
                                       (CFTypeRef)property);
    }
    return CFWriteStreamSetProperty((CFWriteStreamRef)self, (CFStringRef)key,
                                    (CFTypeRef)property);
}

@end

@implementation NSInputStream

- (instancetype)initWithData:(NSData *)data {
    if ([self class] != [NSInputStream class]) {
        return [super init];
    }
    /* NSInputStream's own instances are CF streams: hand back one of those
     * and free the object +alloc made, which CF does not know about. */
    NSInputStream *stream = [[NSInputStream inputStreamWithData:data] retain];
    [super release];
    return stream;
}

/* CFReadStreamCreateWithBytesNoCopy does not retain the source, so the bytes
 * are copied into a malloc block that the stream frees when it is released. */
+ (instancetype)inputStreamWithData:(NSData *)data {
    if (!data) {
        return nil;
    }

    CFIndex length = CFDataGetLength((CFDataRef)data);
    UInt8 *bytes = (UInt8 *)malloc(length > 0 ? (size_t)length : 1);
    if (!bytes) {
        return nil;
    }
    if (length > 0) {
        memcpy(bytes, CFDataGetBytePtr((CFDataRef)data), (size_t)length);
    }

    CFReadStreamRef stream = CFReadStreamCreateWithBytesNoCopy(
        kCFAllocatorDefault, bytes, length, kCFAllocatorMalloc);
    if (!stream) {
        free(bytes);
        return nil;
    }
    return (id)CFAutorelease(stream);
}

+ (instancetype)inputStreamWithFileAtPath:(NSString *)path {
    CFURLRef url = __NSStreamCopyFileURL(path);
    if (!url) {
        return nil;
    }

    CFReadStreamRef stream = CFReadStreamCreateWithFile(kCFAllocatorDefault, url);
    CFRelease(url);
    return stream ? (id)CFAutorelease(stream) : nil;
}

+ (instancetype)inputStreamWithURL:(NSURL *)url {
    if (!url) {
        return nil;
    }
    CFReadStreamRef stream = CFReadStreamCreateWithFile(kCFAllocatorDefault,
                                                        (CFURLRef)url);
    return stream ? (id)CFAutorelease(stream) : nil;
}

- (NSInteger)read:(uint8_t *)buffer maxLength:(NSUInteger)length {
    return (NSInteger)CFReadStreamRead((CFReadStreamRef)self, (UInt8 *)buffer,
                                       (CFIndex)length);
}

- (BOOL)hasBytesAvailable {
    return CFReadStreamHasBytesAvailable((CFReadStreamRef)self);
}

- (BOOL)getBuffer:(uint8_t **)buffer length:(NSUInteger *)len {
    if (!__NSStreamIsCF(self)) {
        return NO;
    }
    CFIndex count = 0;
    const UInt8 *bytes = CFReadStreamGetBuffer((CFReadStreamRef)self, 0, &count);
    if (!bytes || count <= 0) {
        return NO;
    }
    *buffer = (uint8_t *)bytes;
    *len = (NSUInteger)count;
    return YES;
}


// CF owns the count of objects CF made, NSObject's would let CFRelease free them under a retainer.
// Instances of ObjC subclasses keep NSObject's count
- (id)retain {
    if (_CFIsObjC(CFReadStreamGetTypeID(), (void *)self))
        return [super retain];
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (_CFIsObjC(CFReadStreamGetTypeID(), (void *)self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (_CFIsObjC(CFReadStreamGetTypeID(), (void *)self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (_CFIsObjC(CFReadStreamGetTypeID(), (void *)self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (_CFIsObjC(CFReadStreamGetTypeID(), (void *)self))
        return [super retainCount];
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}
@end

@implementation NSOutputStream

- (instancetype)initToMemory {
    if ([self class] != [NSOutputStream class]) {
        return [super init];
    }
    /* As -[NSInputStream initWithData:], a CF stream takes the place of the
     * object +alloc made. */
    CFWriteStreamRef stream = CFWriteStreamCreateWithAllocatedBuffers(kCFAllocatorDefault, kCFAllocatorDefault);
    [super release];
    return (id)stream;
}

+ (instancetype)outputStreamToMemory {
    return [[[self alloc] initToMemory] autorelease];
}

+ (instancetype)outputStreamToFileAtPath:(NSString *)path append:(BOOL)shouldAppend {
    CFURLRef url = __NSStreamCopyFileURL(path);
    if (!url) {
        return nil;
    }

    NSOutputStream *stream = [self outputStreamWithURL:(NSURL *)url
                                                append:shouldAppend];
    CFRelease(url);
    return stream;
}

+ (instancetype)outputStreamWithURL:(NSURL *)url append:(BOOL)shouldAppend {
    if (!url) {
        return nil;
    }

    CFWriteStreamRef stream = CFWriteStreamCreateWithFile(kCFAllocatorDefault,
                                                          (CFURLRef)url);
    if (!stream) {
        return nil;
    }
    if (shouldAppend) {
        CFWriteStreamSetProperty(stream, kCFStreamPropertyAppendToFile,
                                 kCFBooleanTrue);
    }
    return (id)CFAutorelease(stream);
}

- (NSInteger)write:(const uint8_t *)buffer maxLength:(NSUInteger)length {
    return (NSInteger)CFWriteStreamWrite((CFWriteStreamRef)self,
                                         (const UInt8 *)buffer, (CFIndex)length);
}

- (BOOL)hasSpaceAvailable {
    return CFWriteStreamCanAcceptBytes((CFWriteStreamRef)self);
}


// CF owns the count of objects CF made, NSObject's would let CFRelease free them under a retainer.
// Instances of ObjC subclasses keep NSObject's count
- (id)retain {
    if (_CFIsObjC(CFWriteStreamGetTypeID(), (void *)self))
        return [super retain];
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (_CFIsObjC(CFWriteStreamGetTypeID(), (void *)self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (_CFIsObjC(CFWriteStreamGetTypeID(), (void *)self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (_CFIsObjC(CFWriteStreamGetTypeID(), (void *)self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (_CFIsObjC(CFWriteStreamGetTypeID(), (void *)self))
        return [super retainCount];
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}
@end

#if DEPLOYMENT_RUNTIME_OBJC
__attribute__((constructor))
static void __NSStreamBridgeInit(void) {
    NSStreamFileCurrentOffsetKey = (NSStreamPropertyKey)kCFStreamPropertyFileCurrentOffset;
    _CFRuntimeBridgeClasses(CFReadStreamGetTypeID(), "NSInputStream");
    _CFRuntimeBridgeClasses(CFWriteStreamGetTypeID(), "NSOutputStream");
}
#endif
