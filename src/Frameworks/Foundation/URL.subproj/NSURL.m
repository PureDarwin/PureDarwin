/*
 * Copyright (C) 2026, Samuel Zormeister.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSURL.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSError.h>
#import <Foundation/FoundationErrors.h>
#import <Foundation/NSFileManager.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <CoreFoundation/CFURL.h>
#include <CoreFoundation/ForFoundationOnly.h>
#include <objc/runtime.h>

extern Boolean _CFIsObjC(CFTypeID typeID, void *obj);

// a class constructor hands back an autoreleased object, CF creates are owned and may be NULL
static inline id __NSAutoreleaseCF(CFTypeRef cf) {
    return cf != NULL ? (id)CFAutorelease(cf) : nil;
}

@implementation NSURL

- (CFURLRef)_cfurl {
    if (_CFIsObjC(CFURLGetTypeID(), (void *)self))
        return (CFURLRef)_reserved;
    return (CFURLRef)self;
}

- (nullable instancetype)_initWithCFURL:(CFURLRef)cfurl {
    if (cfurl == NULL) {
        [super release];
        return nil;
    }
    if (object_getClass(self) == [NSURL class]) {
        [super release];
        return (id)cfurl;
    }
    self = [super init];
    if (self == nil) {
        CFRelease(cfurl);
        return nil;
    }
    _reserved = (void *)cfurl;
    return self;
}

- (void)dealloc {
    if (_CFIsObjC(CFURLGetTypeID(), (void *)self)) {
        if (_reserved != NULL) {
            CFRelease((CFTypeRef)_reserved);
            _reserved = NULL;
        }
        [super dealloc];
    }
}

/* Immutable and with no mutable counterpart, so a copy is the object itself.
 * Without this -copy raised "unrecognized selector". */
- (id)copyWithZone:(NSZone *)zone {
    return [self retain];
}

+ (nullable instancetype)URLWithString:(NSString *)string {
    return [[[self alloc] initWithString:string] autorelease];
}

+ (instancetype)fileURLWithPath:(NSString *)path {
    return [(id)CFURLCreateWithFileSystemPath(kCFAllocatorDefault,
                                              (CFStringRef)path,
                                              kCFURLPOSIXPathStyle, false) autorelease];
}

- (nullable instancetype)initWithString:(NSString *)string {
    return [self _initWithCFURL:CFURLCreateWithString(kCFAllocatorDefault, (CFStringRef)string, NULL)];
}

- (nullable NSString *)absoluteString {
    CFURLRef url = [self _cfurl];
    if (CFURLGetBaseURL(url) != NULL) {
        CFURLRef absURL = CFURLCopyAbsoluteURL(url);
        NSString *res = [[(NSString *)CFURLGetString(absURL) copy] autorelease];
        CFRelease(absURL);
        return res;
    }
    return (NSString *)CFURLGetString(url);
}

- (nullable NSString *)path {
    CFURLRef url = [self _cfurl];
    if (CFURLGetBaseURL(url) != NULL) {
        CFURLRef absURL = CFURLCopyAbsoluteURL(url);
        CFStringRef p = CFURLCopyFileSystemPath(absURL, kCFURLPOSIXPathStyle);
        CFRelease(absURL);
        return [(NSString *)p autorelease];
    }
    return [(NSString *)CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle) autorelease];
}

// resource values are CF's, an unknown key answers YES with a nil value as on macOS
- (BOOL)getResourceValue:(id *)value forKey:(NSString *)key error:(NSError **)error {
    CFTypeRef result = NULL;
    CFErrorRef cfError = NULL;

    if (!CFURLCopyResourcePropertyForKey([self _cfurl], (CFStringRef)key, &result, &cfError)) {
        if (error != NULL)
            *error = __NSAutoreleaseCF(cfError);
        else if (cfError != NULL)
            CFRelease(cfError);
        return NO;
    }
    if (value != NULL)
        *value = __NSAutoreleaseCF(result);
    else if (result != NULL)
        CFRelease(result);
    return YES;
}

- (nullable NSDictionary *)resourceValuesForKeys:(NSArray *)keys error:(NSError **)error {
    CFErrorRef cfError = NULL;
    CFDictionaryRef values = CFURLCopyResourcePropertiesForKeys([self _cfurl], (CFArrayRef)keys, &cfError);

    if (values == NULL) {
        if (error != NULL)
            *error = __NSAutoreleaseCF(cfError);
        else if (cfError != NULL)
            CFRelease(cfError);
        return nil;
    }
    return __NSAutoreleaseCF(values);
}

- (BOOL)setResourceValue:(id)value forKey:(NSString *)key error:(NSError **)error {
    CFErrorRef cfError = NULL;

    if (CFURLSetResourcePropertyForKey([self _cfurl], (CFStringRef)key, (CFTypeRef)value, &cfError))
        return YES;
    if (error != NULL)
        *error = __NSAutoreleaseCF(cfError);
    else if (cfError != NULL)
        CFRelease(cfError);
    return NO;
}

- (BOOL)setResourceValues:(NSDictionary *)values error:(NSError **)error {
    CFErrorRef cfError = NULL;

    if (CFURLSetResourcePropertiesForKeys([self _cfurl], (CFDictionaryRef)values, &cfError))
        return YES;
    if (error != NULL)
        *error = __NSAutoreleaseCF(cfError);
    else if (cfError != NULL)
        CFRelease(cfError);
    return NO;
}

// nothing is cached, every request asks the file system
- (void)removeAllCachedResourceValues {
}

- (void)removeCachedResourceValueForKey:(NSString *)key {
    (void)key;
}

- (BOOL)isFileURL {
    CFStringRef scheme = CFURLCopyScheme([self _cfurl]);
    if (scheme == NULL) {
        return NO;
    }
    BOOL isFile = CFStringCompare(scheme, CFSTR("file"), 0) == kCFCompareEqualTo;
    CFRelease(scheme);
    return isFile;
}

// only file URLs can be checked, others report an unsupported scheme
- (BOOL)checkResourceIsReachableAndReturnError:(NSError **)error {
    struct stat st;
    NSInteger code = NSFileReadUnsupportedSchemeError;

    if ([self isFileURL]) {
        if (lstat([[self path] fileSystemRepresentation], &st) == 0)
            return YES;
        code = NSFileReadNoSuchFileError;
    }
    if (error)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:code userInfo:nil];
    return NO;
}

+ (instancetype)fileURLWithPath:(NSString *)path isDirectory:(BOOL)isDirectory {
    return [(id)CFURLCreateWithFileSystemPath(kCFAllocatorDefault, (CFStringRef)path,
                                              kCFURLPOSIXPathStyle, isDirectory) autorelease];
}

- (nullable NSURL *)absoluteURL {
    return [(id)CFURLCopyAbsoluteURL([self _cfurl]) autorelease];
}

- (nullable NSString *)lastPathComponent {
    return [(id)CFURLCopyLastPathComponent([self _cfurl]) autorelease];
}

- (nullable NSString *)pathExtension {
    CFStringRef ext = CFURLCopyPathExtension([self _cfurl]);

    return ext ? [(id)ext autorelease] : @"";
}

- (nullable NSURL *)URLByAppendingPathComponent:(NSString *)component {
    return [self URLByAppendingPathComponent:component isDirectory:[component hasSuffix:@"/"]];
}

- (nullable NSURL *)URLByAppendingPathComponent:(NSString *)component isDirectory:(BOOL)isDirectory {
    return [(id)CFURLCreateCopyAppendingPathComponent(kCFAllocatorDefault, [self _cfurl],
                                                      (CFStringRef)component, isDirectory) autorelease];
}

- (nullable NSURL *)URLByDeletingLastPathComponent {
    return [(id)CFURLCreateCopyDeletingLastPathComponent(kCFAllocatorDefault, [self _cfurl]) autorelease];
}

- (nullable NSURL *)URLByAppendingPathExtension:(NSString *)extension {
    return [(id)CFURLCreateCopyAppendingPathExtension(kCFAllocatorDefault, [self _cfurl],
                                                      (CFStringRef)extension) autorelease];
}

- (nullable NSURL *)URLByDeletingPathExtension {
    return [(id)CFURLCreateCopyDeletingPathExtension(kCFAllocatorDefault, [self _cfurl]) autorelease];
}

// "." and ".." removed from a file URL's path, other URLs come back as they are
- (nullable NSURL *)standardizedURL {
    if (![self isFileURL])
        return [[self copy] autorelease];

    NSMutableArray *out = [NSMutableArray array];
    NSString *path = [self path];

    for (NSString *c in [path componentsSeparatedByString:@"/"]) {
        if ([c length] == 0 || [c isEqualToString:@"."])
            continue;
        if ([c isEqualToString:@".."]) {
            if ([out count])
                [out removeLastObject];
            continue;
        }
        [out addObject:c];
    }
    NSString *clean = [@"/" stringByAppendingString:[out componentsJoinedByString:@"/"]];
    return [NSURL fileURLWithPath:clean isDirectory:[[self absoluteString] hasSuffix:@"/"]];
}

- (const char *)fileSystemRepresentation {
    NSString *path = [self path];

    return path ? [path fileSystemRepresentation] : NULL;
}

- (BOOL)getFileSystemRepresentation:(char *)buffer maxLength:(NSUInteger)maxBufferLength {
    if (buffer == NULL || maxBufferLength == 0) {
        return NO;
    }
    const char *path = [self fileSystemRepresentation];
    if (path == NULL) {
        return NO;
    }
    size_t len = strlen(path);
    if (len >= maxBufferLength) {
        return NO;
    }
    memcpy(buffer, path, len + 1);
    return YES;
}

- (nullable NSString *)scheme {
    return [(NSString *)CFURLCopyScheme([self _cfurl]) autorelease];
}

- (nullable NSString *)host {
    return [(NSString *)CFURLCopyHostName([self _cfurl]) autorelease];
}

- (nullable NSString *)user {
    return [(NSString *)CFURLCopyUserName([self _cfurl]) autorelease];
}

- (nullable NSString *)password {
    return [(NSString *)CFURLCopyPassword([self _cfurl]) autorelease];
}

- (nullable NSString *)query {
    return [(NSString *)CFURLCopyQueryString([self _cfurl], NULL) autorelease];
}

- (nullable NSString *)fragment {
    return [(NSString *)CFURLCopyFragment([self _cfurl], NULL) autorelease];
}

- (nullable NSString *)resourceSpecifier {
    return [(NSString *)CFURLCopyResourceSpecifier([self _cfurl]) autorelease];
}

- (NSString *)relativeString {
    return (NSString *)CFURLGetString([self _cfurl]);
}

- (nullable NSURL *)baseURL {
    return (NSURL *)CFURLGetBaseURL([self _cfurl]);
}

+ (nullable instancetype)URLWithDataRepresentation:(NSData *)data relativeToURL:(nullable NSURL *)baseURL {
    if (data == nil)
        return nil;
    NSString *string = [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] autorelease];
    if (string == nil)
        return nil;
    return [self URLWithString:string relativeToURL:baseURL];
}

+ (nullable instancetype)URLWithString:(NSString *)string relativeToURL:(NSURL *)base {
    return [[[self alloc] initWithString:string relativeToURL:base] autorelease];
}

- (nullable instancetype)initWithString:(NSString *)string relativeToURL:(NSURL *)base {
    return [self _initWithCFURL:CFURLCreateWithString(kCFAllocatorDefault, (CFStringRef)string, base ? [base _cfurl] : NULL)];
}

- (instancetype)initFileURLWithPath:(NSString *)path {
    return [self _initWithCFURL:CFURLCreateWithFileSystemPath(kCFAllocatorDefault, (CFStringRef)path, kCFURLPOSIXPathStyle, [path hasSuffix:@"/"])];
}

- (instancetype)initFileURLWithPath:(NSString *)path isDirectory:(BOOL)isDirectory {
    return [self _initWithCFURL:CFURLCreateWithFileSystemPath(kCFAllocatorDefault, (CFStringRef)path, kCFURLPOSIXPathStyle, isDirectory)];
}

- (BOOL)hasDirectoryPath {
    return CFURLHasDirectoryPath([self _cfurl]);
}

- (nullable NSArray *)pathComponents {
    NSString *path = [self path];
    NSMutableArray *components = [NSMutableArray array];

    if (path == nil)
        return nil;
    if ([path hasPrefix:@"/"])
        [components addObject:@"/"];
    for (NSString *part in [path componentsSeparatedByString:@"/"]) {
        if ([part length])
            [components addObject:part];
    }
    return components;
}

- (BOOL)isEqual:(id)other {
    if (other == self)
        return YES;
    if (![other isKindOfClass:[NSURL class]])
        return NO;
    CFURLRef a = [self _cfurl];
    CFURLRef b = [(NSURL *)other _cfurl];
    if (a == NULL || b == NULL)
        return a == b;
    return CFEqual(a, b);
}

- (NSUInteger)hash {
    CFURLRef u = [self _cfurl];
    return u ? (NSUInteger)CFHash(u) : [super hash];
}

- (NSString *)description {
    return [self absoluteString];
}

/* nil when the URL carries no explicit port, matching Foundation. */
- (NSNumber *)port {
    SInt32 port = CFURLGetPortNumber([self _cfurl]);

    return (port < 0) ? nil : [NSNumber numberWithInt:(int)port];
}


// CF owns the count of objects CF made, NSObject's would let CFRelease free them under a retainer.
// Instances of ObjC subclasses keep NSObject's count
- (id)retain {
    if (_CFIsObjC(CFURLGetTypeID(), (void *)self))
        return [super retain];
    CFRetain((CFTypeRef)self);
    return self;
}

- (oneway void)release {
    if (_CFIsObjC(CFURLGetTypeID(), (void *)self)) {
        [super release];
        return;
    }
    CFRelease((CFTypeRef)self);
}

// weak references to a CF object take and test the CF reference count, which is the one it lives by
- (BOOL)allowsWeakReference {
    extern Boolean _CFIsDeallocating(CFTypeRef cf);
    if (_CFIsObjC(CFURLGetTypeID(), (void *)self))
        return [super allowsWeakReference];
    return !_CFIsDeallocating((CFTypeRef)self);
}

- (BOOL)retainWeakReference {
    extern CFTypeRef _CFTryRetain(CFTypeRef cf);
    if (_CFIsObjC(CFURLGetTypeID(), (void *)self))
        return [super retainWeakReference];
    return _CFTryRetain((CFTypeRef)self) != NULL;
}

- (NSUInteger)retainCount {
    if (_CFIsObjC(CFURLGetTypeID(), (void *)self))
        return [super retainCount];
    return (NSUInteger)CFGetRetainCount((CFTypeRef)self);
}
- (NSURL *)fileReferenceURL {
    return [self isFileURL] ? self : nil;
}

// the path without the base, for a URL that has none the same as its path
- (nullable NSString *)relativePath {
    if (CFURLGetBaseURL([self _cfurl]) == NULL)
        return [self path];
    return [(id)CFURLCopyFileSystemPath([self _cfurl], kCFURLPOSIXPathStyle) autorelease];
}

// a path is taken relative to the base by the rules for URLs, so a base that is a directory ends in a slash
- (instancetype)initFileURLWithPath:(NSString *)path isDirectory:(BOOL)isDirectory relativeToURL:(nullable NSURL *)baseURL {
    if (path == nil) {
        [self release];
        return nil;
    }
    return [self _initWithCFURL:CFURLCreateWithFileSystemPathRelativeToBase(kCFAllocatorDefault, (CFStringRef)path, kCFURLPOSIXPathStyle,
                                                                           isDirectory, baseURL ? [baseURL _cfurl] : NULL)];
}

// without a slash at the end the disk says whether it is a directory
- (instancetype)initFileURLWithPath:(NSString *)path relativeToURL:(nullable NSURL *)baseURL {
    BOOL directory = [path hasSuffix:@"/"];

    if (path != nil && !directory) {
        CFURLRef file = CFURLCreateWithFileSystemPathRelativeToBase(kCFAllocatorDefault, (CFStringRef)path, kCFURLPOSIXPathStyle, false,
                                                                    baseURL ? [baseURL _cfurl] : NULL);

        if (file != NULL) {
            CFURLRef full = CFURLCopyAbsoluteURL(file);

            [[NSFileManager defaultManager] fileExistsAtPath:[(NSURL *)full path] isDirectory:&directory];
            CFRelease(full);
            CFRelease(file);
        }
    }
    return [self initFileURLWithPath:path isDirectory:directory relativeToURL:baseURL];
}

+ (instancetype)fileURLWithPath:(NSString *)path isDirectory:(BOOL)isDirectory relativeToURL:(nullable NSURL *)baseURL {
    return [[[self alloc] initFileURLWithPath:path isDirectory:isDirectory relativeToURL:baseURL] autorelease];
}

+ (instancetype)fileURLWithPath:(NSString *)path relativeToURL:(nullable NSURL *)baseURL {
    return [[[self alloc] initFileURLWithPath:path relativeToURL:baseURL] autorelease];
}

@end

#ifndef __EMSCRIPTEN__
extern Boolean CFURLStartAccessingSecurityScopedResource(CFURLRef url);
extern void CFURLStopAccessingSecurityScopedResource(CFURLRef url);

// CF hands an owned error over, the caller gets it autoreleased or it is dropped
static void _passError(CFErrorRef failure, NSError **error) {
    if (failure == NULL)
        return;
    if (error != NULL)
        *error = [(NSError *)failure autorelease];
    else
        CFRelease(failure);
}

@implementation NSURL (NSURLBookmarks)

- (NSData *)bookmarkDataWithOptions:(NSURLBookmarkCreationOptions)options
     includingResourceValuesForKeys:(NSArray *)keys relativeToURL:(NSURL *)relativeURL error:(NSError **)error {
    CFErrorRef failure = NULL;
    CFDataRef data = CFURLCreateBookmarkData(NULL, [self _cfurl], (CFURLBookmarkCreationOptions)options, (CFArrayRef)keys,
                                             [relativeURL _cfurl], &failure);

    if (data == NULL)
        _passError(failure, error);
    return [(NSData *)data autorelease];
}

- (instancetype)initByResolvingBookmarkData:(NSData *)bookmarkData options:(NSURLBookmarkResolutionOptions)options
                              relativeToURL:(NSURL *)relativeURL bookmarkDataIsStale:(BOOL *)isStale
                                      error:(NSError **)error {
    CFErrorRef failure = NULL;
    Boolean stale = false;
    CFURLRef url = NULL;

    if (bookmarkData != nil)
        url = CFURLCreateByResolvingBookmarkData(NULL, (CFDataRef)bookmarkData, (CFURLBookmarkResolutionOptions)options,
                                                 [relativeURL _cfurl], NULL, &stale, &failure);
    else if (error != NULL)
        *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileReadCorruptFileError userInfo:nil];
    if (url == NULL)
        _passError(failure, error);
    else if (isStale != NULL)
        *isStale = stale;
    return [self _initWithCFURL:url];
}

+ (instancetype)URLByResolvingBookmarkData:(NSData *)bookmarkData options:(NSURLBookmarkResolutionOptions)options
                             relativeToURL:(NSURL *)relativeURL bookmarkDataIsStale:(BOOL *)isStale
                                     error:(NSError **)error {
    return [[[self alloc] initByResolvingBookmarkData:bookmarkData options:options relativeToURL:relativeURL
                                  bookmarkDataIsStale:isStale error:error] autorelease];
}

+ (NSDictionary *)resourceValuesForKeys:(NSArray *)keys fromBookmarkData:(NSData *)bookmarkData {
    if (keys == nil || bookmarkData == nil)
        return nil;
    return [(NSDictionary *)CFURLCreateResourcePropertiesForKeysFromBookmarkData(NULL, (CFArrayRef)keys,
                                                                                (CFDataRef)bookmarkData) autorelease];
}

+ (BOOL)writeBookmarkData:(NSData *)bookmarkData toURL:(NSURL *)bookmarkFileURL
                  options:(NSURLBookmarkFileCreationOptions)options error:(NSError **)error {
    CFErrorRef failure = NULL;

    if (CFURLWriteBookmarkDataToFile((CFDataRef)bookmarkData, [bookmarkFileURL _cfurl], options, &failure))
        return YES;
    _passError(failure, error);
    return NO;
}

+ (NSData *)bookmarkDataWithContentsOfURL:(NSURL *)bookmarkFileURL error:(NSError **)error {
    CFErrorRef failure = NULL;
    CFDataRef data = CFURLCreateBookmarkDataFromFile(NULL, [bookmarkFileURL _cfurl], &failure);

    if (data == NULL)
        _passError(failure, error);
    return [(NSData *)data autorelease];
}

// an alias is a file written by +writeBookmarkData:..., a symbolic link counts as one too as for NSURLIsAliasFileKey
- (instancetype)initByResolvingAliasFileAtURL:(NSURL *)url options:(NSURLBookmarkResolutionOptions)options
                                        error:(NSError **)error {
    char target[PATH_MAX];
    struct stat st;
    NSData *bookmark;

    if (![url checkResourceIsReachableAndReturnError:error])
        return [self _initWithCFURL:NULL];
    if (lstat([[url path] fileSystemRepresentation], &st) == 0 && S_ISLNK(st.st_mode)) {
        if (realpath([[url path] fileSystemRepresentation], target) == NULL) {
            if (error != NULL)
                *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileReadNoSuchFileError userInfo:nil];
            return [self _initWithCFURL:NULL];
        }
        url = [NSURL fileURLWithPath:[[NSFileManager defaultManager] stringWithFileSystemRepresentation:target
                                                                                                length:strlen(target)]];
    } else if ((bookmark = [NSURL bookmarkDataWithContentsOfURL:url error:NULL]) != nil) {
        return [self initByResolvingBookmarkData:bookmark options:options relativeToURL:nil bookmarkDataIsStale:NULL
                                           error:error];
    }
    return [self _initWithCFURL:CFRetain([url _cfurl])];
}

+ (instancetype)URLByResolvingAliasFileAtURL:(NSURL *)url options:(NSURLBookmarkResolutionOptions)options
                                       error:(NSError **)error {
    return [[[self alloc] initByResolvingAliasFileAtURL:url options:options error:error] autorelease];
}

- (BOOL)startAccessingSecurityScopedResource {
    return CFURLStartAccessingSecurityScopedResource([self _cfurl]);
}

- (void)stopAccessingSecurityScopedResource {
    CFURLStopAccessingSecurityScopedResource([self _cfurl]);
}

@end
#endif

#if DEPLOYMENT_RUNTIME_OBJC
__attribute__((constructor))
static void __NSCFURLBridgeInit(void) {
    _CFRuntimeBridgeClasses(CFURLGetTypeID(), "NSURL");
}
#endif

NSString * const NSBundleDidLoadNotification = @"NSBundleDidLoadNotification";
NSString * const NSLoadedClasses = @"NSLoadedClasses";
NSString * const NSFileBusy = @"NSFileBusy";
NSString * const NSFileHandleOperationException = @"NSFileHandleOperationException";
NSString * const NSHelpAnchorErrorKey = @"NSHelpAnchor";
#ifndef __EMSCRIPTEN__
NSString * const NSURLCustomIconKey = @"NSURLCustomIconKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLFileResourceIdentifierKey = @"NSURLFileResourceIdentifierKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLIsUserImmutableKey = @"NSURLIsUserImmutableKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLLabelColorKey = @"NSURLLabelColorKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLLabelNumberKey = @"NSURLLabelNumberKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLLocalizedLabelKey = @"NSURLLocalizedLabelKey";
#endif
// CoreFoundation defines this too, and the WebAssembly build links both into one program
#ifndef __EMSCRIPTEN__
NSString * const NSURLTotalFileAllocatedSizeKey = @"NSURLTotalFileAllocatedSizeKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLVolumeIsRootFileSystemKey = @"NSURLVolumeIsRootFileSystemKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLVolumeLocalizedFormatDescriptionKey = @"NSURLVolumeLocalizedFormatDescriptionKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLVolumeResourceCountKey = @"NSURLVolumeResourceCountKey";
#endif
#ifndef __EMSCRIPTEN__
NSString * const NSURLVolumeTotalCapacityKey = @"NSURLVolumeTotalCapacityKey";
#endif
