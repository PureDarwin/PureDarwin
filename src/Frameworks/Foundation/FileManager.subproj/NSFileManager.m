/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSFileManager.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSBundle.h>
#import <Foundation/NSData.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSError.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSPathUtilities.h>
#import <Foundation/NSString.h>
#import <Foundation/NSURL.h>
#include <CoreFoundation/CFString.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <fcntl.h>
#include <unistd.h>
#include <pwd.h>
#include <grp.h>

#if defined(__linux__) || defined(__EMSCRIPTEN__)
// Linux's stat names its times st_mtim and st_ctim, and has neither a birth time nor BSD file flags.
// Creation falls back to the change time, and with no flags a file is never immutable or append-only.
#define st_mtimespec st_mtim
#define st_ctimespec st_ctim
#define st_birthtimespec st_ctim
#define st_flags st_mode
#define UF_IMMUTABLE 0
#define SF_IMMUTABLE 0
#define UF_APPEND 0
#define SF_APPEND 0
#endif

NSString *const NSFileSize = @"NSFileSize";
NSString *const NSFileType = @"NSFileType";
NSString *const NSFileOwnerAccountID = @"NSFileOwnerAccountID";
NSString *const NSFileGroupOwnerAccountID = @"NSFileGroupOwnerAccountID";
NSString *const NSFileReferenceCount = @"NSFileReferenceCount";
NSString *const NSFileDeviceIdentifier = @"NSFileDeviceIdentifier";
NSString *const NSFileSystemNumber = @"NSFileSystemNumber";
NSString *const NSFileImmutable = @"NSFileImmutable";
NSString *const NSFileAppendOnly = @"NSFileAppendOnly";
NSString *const NSFileExtensionHidden = @"NSFileExtensionHidden";
NSString *const NSFileHFSCreatorCode = @"NSFileHFSCreatorCode";
NSString *const NSFileHFSTypeCode = @"NSFileHFSTypeCode";
NSString *const NSFileSystemSize = @"NSFileSystemSize";
NSString *const NSFileSystemFreeSize = @"NSFileSystemFreeSize";
NSString *const NSFileSystemNodes = @"NSFileSystemNodes";
NSString *const NSFileSystemFreeNodes = @"NSFileSystemFreeNodes";
NSString *const NSFileTypeRegular = @"NSFileTypeRegular";
NSString *const NSFileTypeSocket = @"NSFileTypeSocket";
NSString *const NSFileTypeCharacterSpecial = @"NSFileTypeCharacterSpecial";
NSString *const NSFileTypeBlockSpecial = @"NSFileTypeBlockSpecial";
NSString *const NSFileTypeFIFO = @"NSFileTypeFIFO";
NSString *const NSFileTypeDirectory = @"NSFileTypeDirectory";
NSString *const NSFileTypeSymbolicLink = @"NSFileTypeSymbolicLink";
NSString *const NSFileTypeUnknown = @"NSFileTypeUnknown";
NSString *const NSFileModificationDate = @"NSFileModificationDate";
NSString *const NSFileCreationDate = @"NSFileCreationDate";
NSString *const NSFileOwnerAccountName = @"NSFileOwnerAccountName";
NSString *const NSFileGroupOwnerAccountName = @"NSFileGroupOwnerAccountName";
NSString *const NSFilePosixPermissions = @"NSFilePosixPermissions";
NSString *const NSFileProtectionComplete = @"NSFileProtectionComplete";
NSString *const NSFileSystemFileNumber = @"NSFileSystemFileNumber";

/* Depth-first walk, yielding paths relative to the root the way Cocoa does. */
@implementation NSDirectoryEnumerator

- (instancetype)initWithPath:(NSString *)path {
    self = [super init];
    if (self == nil) {
        return nil;
    }
    _root = [path copy];
    _stack = [[NSMutableArray alloc] init];

    NSArray *entries = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:path
                                                                          error:NULL];
    NSUInteger count = [entries count];
    for (NSUInteger i = 0; i < count; i++) {
        [_stack addObject:[entries objectAtIndex:i]];
    }
    return self;
}

- (void)dealloc {
    [_root release];
    [_stack release];
    [super dealloc];
}

- (id)nextObject {
    if ([_stack count] == 0) {
        return nil;
    }

    NSString *relative = [[[_stack objectAtIndex:0] retain] autorelease];
    [_stack removeObjectAtIndex:0];

    NSString *full = [_root stringByAppendingPathComponent:relative];
    BOOL isDirectory = NO;

    _lastQueued = 0;
    if ([[NSFileManager defaultManager] fileExistsAtPath:full isDirectory:&isDirectory] &&
        isDirectory) {
        NSArray *entries = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:full
                                                                               error:NULL];
        NSUInteger count = [entries count];
        for (NSUInteger i = 0; i < count; i++) {
            [_stack addObject:[relative stringByAppendingPathComponent:
                                 [entries objectAtIndex:i]]];
        }
        _lastQueued = count;
    }
    return relative;
}

- (NSDictionary *)fileAttributes {
    return nil;
}

- (NSDictionary *)directoryAttributes {
    return nil;
}

// the children of the directory just returned sit at the end of the queue
- (void)skipDescendants {
    NSUInteger count = [_stack count];

    if (_lastQueued > 0 && _lastQueued <= count)
        [_stack removeObjectsInRange:NSMakeRange(count - _lastQueued, _lastQueued)];
    _lastQueued = 0;
}

- (void)skipDescendents {
    [self skipDescendants];
}

@end


/* Paths cross into POSIX as UTF-8; PATH_MAX-bounded so nothing here allocates. */
static BOOL _fsPath(NSString *path, char *buffer, size_t size) {
    if (path == nil) {
        return NO;
    }
    return CFStringGetCString((CFStringRef)path, buffer, (CFIndex)size,
                              kCFStringEncodingUTF8) ? YES : NO;
}

static NSString *_string(const char *cString) {
    return (NSString *)CFStringCreateWithCString(kCFAllocatorDefault, cString,
                                                 kCFStringEncodingUTF8);
}

static void _setPOSIXError(NSError **error) {
    if (error != NULL) {
        *error = [NSError errorWithDomain:@"NSPOSIXErrorDomain" code:errno];
    }
}

// the same walk, handing out file URLs: hidden files and the contents of subdirectories can be left out
@interface NSURLDirectoryEnumerator : NSDirectoryEnumerator {
    NSString *_urlRoot;
    NSDirectoryEnumerationOptions _options;
}
- (instancetype)initWithPath:(NSString *)path options:(NSDirectoryEnumerationOptions)options;
@end

@implementation NSURLDirectoryEnumerator

- (instancetype)initWithPath:(NSString *)path options:(NSDirectoryEnumerationOptions)options {
    if ((self = [super initWithPath:path]) != nil) {
        _urlRoot = [path copy];
        _options = options;
    }
    return self;
}

- (void)dealloc {
    [_urlRoot release];
    [super dealloc];
}

- (id)nextObject {
    NSString *relative;

    while ((relative = [super nextObject]) != nil) {
        NSString *full = [_urlRoot stringByAppendingPathComponent:relative];
        BOOL isDirectory = NO;

        if ((_options & NSDirectoryEnumerationSkipsHiddenFiles) && [[relative lastPathComponent] hasPrefix:@"."]) {
            [self skipDescendants];
            continue;
        }
        if ((_options & NSDirectoryEnumerationSkipsSubdirectoryDescendants) &&
            [[NSFileManager defaultManager] fileExistsAtPath:full isDirectory:&isDirectory] && isDirectory)
            [self skipDescendants];
        return [NSURL fileURLWithPath:full];
    }
    return nil;
}

@end

@implementation NSFileManager

+ (NSFileManager *)defaultManager {
    static NSFileManager *shared = nil;
    if (shared == nil) {
        shared = [[self alloc] init];
    }
    return shared;
}

- (id<NSObject, NSCopying, NSCoding>)ubiquityIdentityToken {
    // There is no iCloud Drive account service in this environment.
    return nil;
}

- (NSString *)stringWithFileSystemRepresentation:(const char *)string
                                           length:(NSUInteger)length {
    if (string == NULL) {
        return nil;
    }

    return [[[NSString alloc] initWithBytes:string
                                     length:length
                                   encoding:NSUTF8StringEncoding] autorelease];
}

- (BOOL)fileExistsAtPath:(NSString *)path {
    return [self fileExistsAtPath:path isDirectory:NULL];
}

- (BOOL)fileExistsAtPath:(NSString *)path isDirectory:(BOOL *)isDirectory {
    char buffer[PATH_MAX];
    struct stat info;

    /* The out-parameter has to be written even when the file is absent.
     * Callers routinely test it before the return value, and leaving it
     * untouched hands them whatever the last call left on the stack. */
    if (isDirectory != NULL) {
        *isDirectory = NO;
    }
    if (!_fsPath(path, buffer, sizeof(buffer)) || stat(buffer, &info) != 0) {
        return NO;
    }
    if (isDirectory != NULL) {
        *isDirectory = S_ISDIR(info.st_mode) ? YES : NO;
    }
    return YES;
}

- (BOOL)isReadableFileAtPath:(NSString *)path {
    char buffer[PATH_MAX];
    return _fsPath(path, buffer, sizeof(buffer)) && access(buffer, R_OK) == 0;
}

- (BOOL)isWritableFileAtPath:(NSString *)path {
    char buffer[PATH_MAX];
    return _fsPath(path, buffer, sizeof(buffer)) && access(buffer, W_OK) == 0;
}

- (BOOL)isExecutableFileAtPath:(NSString *)path {
    char buffer[PATH_MAX];
    return _fsPath(path, buffer, sizeof(buffer)) && access(buffer, X_OK) == 0;
}

- (NSArray<NSString *> *)contentsOfDirectoryAtPath:(NSString *)path error:(NSError **)error {
    char buffer[PATH_MAX];
    if (!_fsPath(path, buffer, sizeof(buffer))) {
        _setPOSIXError(error);
        return nil;
    }

    DIR *dir = opendir(buffer);
    if (dir == NULL) {
        _setPOSIXError(error);
        return nil;
    }

    NSMutableArray<NSString *> *entries = [NSMutableArray arrayWithCapacity:0];
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        [entries addObject:_string(entry->d_name)];
    }
    closedir(dir);

    return entries;
}

- (NSDictionary *)attributesOfItemAtPath:(NSString *)path error:(NSError **)error {
    char buffer[PATH_MAX];
    struct stat info;

    if (!_fsPath(path, buffer, sizeof(buffer)) || lstat(buffer, &info) != 0) {
        _setPOSIXError(error);
        return nil;
    }

    NSString *type = NSFileTypeUnknown;
    if (S_ISREG(info.st_mode)) {
        type = NSFileTypeRegular;
    } else if (S_ISDIR(info.st_mode)) {
        type = NSFileTypeDirectory;
    } else if (S_ISLNK(info.st_mode)) {
        type = NSFileTypeSymbolicLink;
    } else if (S_ISSOCK(info.st_mode)) {
        type = NSFileTypeSocket;
    } else if (S_ISCHR(info.st_mode)) {
        type = NSFileTypeCharacterSpecial;
    } else if (S_ISBLK(info.st_mode)) {
        type = NSFileTypeBlockSpecial;
    } else if (S_ISFIFO(info.st_mode)) {
        type = NSFileTypeFIFO;
    }

    // the keys macOS fills from stat, owner names looked up from the ids
    NSMutableDictionary *attributes = [NSMutableDictionary dictionaryWithCapacity:16];
    struct passwd *owner = getpwuid(info.st_uid);
    struct group *group = getgrgid(info.st_gid);

    [attributes setObject:[NSNumber numberWithUnsignedLongLong:(unsigned long long)info.st_size]
                   forKey:NSFileSize];
    [attributes setObject:type forKey:NSFileType];
    [attributes setObject:[NSDate dateWithTimeIntervalSince1970:info.st_mtimespec.tv_sec + info.st_mtimespec.tv_nsec / 1e9]
                   forKey:NSFileModificationDate];
    [attributes setObject:[NSDate dateWithTimeIntervalSince1970:info.st_birthtimespec.tv_sec != 0
                                      ? info.st_birthtimespec.tv_sec + info.st_birthtimespec.tv_nsec / 1e9
                                      : info.st_ctimespec.tv_sec + info.st_ctimespec.tv_nsec / 1e9]
                   forKey:NSFileCreationDate];
    [attributes setObject:[NSNumber numberWithUnsignedShort:info.st_mode & 07777] forKey:NSFilePosixPermissions];
    [attributes setObject:[NSNumber numberWithUnsignedLong:info.st_uid] forKey:NSFileOwnerAccountID];
    [attributes setObject:[NSNumber numberWithUnsignedLong:info.st_gid] forKey:NSFileGroupOwnerAccountID];
    if (owner != NULL)
        [attributes setObject:_string(owner->pw_name) forKey:NSFileOwnerAccountName];
    if (group != NULL)
        [attributes setObject:_string(group->gr_name) forKey:NSFileGroupOwnerAccountName];
    [attributes setObject:[NSNumber numberWithUnsignedLong:info.st_nlink] forKey:NSFileReferenceCount];
    [attributes setObject:[NSNumber numberWithUnsignedLongLong:info.st_ino] forKey:NSFileSystemFileNumber];
    [attributes setObject:[NSNumber numberWithInt:info.st_dev] forKey:NSFileSystemNumber];
    if (S_ISCHR(info.st_mode) || S_ISBLK(info.st_mode))
        [attributes setObject:[NSNumber numberWithInt:info.st_rdev] forKey:NSFileDeviceIdentifier];
    [attributes setObject:[NSNumber numberWithBool:(info.st_flags & (UF_IMMUTABLE | SF_IMMUTABLE)) != 0] forKey:NSFileImmutable];
    [attributes setObject:[NSNumber numberWithBool:(info.st_flags & (UF_APPEND | SF_APPEND)) != 0] forKey:NSFileAppendOnly];
    return attributes;
}

- (NSData *)contentsAtPath:(NSString *)path {
    char buffer[PATH_MAX];
    if (!_fsPath(path, buffer, sizeof(buffer))) {
        return nil;
    }

    FILE *file = fopen(buffer, "rb");
    if (file == NULL) {
        return nil;
    }

    CFMutableDataRef data = CFDataCreateMutable(kCFAllocatorDefault, 0);
    unsigned char chunk[65536];
    size_t got;
    while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0) {
        CFDataAppendBytes(data, chunk, (CFIndex)got);
    }
    fclose(file);

    return (NSData *)data;
}

- (BOOL)createFileAtPath:(NSString *)path
                contents:(NSData *)contents
              attributes:(NSDictionary *)attributes {
    char buffer[PATH_MAX];
    if (!_fsPath(path, buffer, sizeof(buffer))) {
        return NO;
    }

    FILE *file = fopen(buffer, "wb");
    if (file == NULL) {
        return NO;
    }

    BOOL ok = YES;
    NSUInteger length = [contents length];
    if (length > 0) {
        ok = fwrite([contents bytes], 1, length, file) == length;
    }
    fclose(file);

    return ok;
}

- (BOOL)createDirectoryAtPath:(NSString *)path
  withIntermediateDirectories:(BOOL)createIntermediates
                   attributes:(NSDictionary *)attributes
                        error:(NSError **)error {
    if (createIntermediates) {
        NSString *parent = [path stringByDeletingLastPathComponent];
        if ([parent length] > 0 && ![self fileExistsAtPath:parent]) {
            if (![self createDirectoryAtPath:parent
                 withIntermediateDirectories:YES
                                  attributes:attributes
                                       error:error]) {
                return NO;
            }
        }
    }

    char buffer[PATH_MAX];
    if (!_fsPath(path, buffer, sizeof(buffer))) {
        _setPOSIXError(error);
        return NO;
    }

    if (mkdir(buffer, 0777) != 0) {
        if (createIntermediates && errno == EEXIST) {
            return YES;
        }
        _setPOSIXError(error);
        return NO;
    }
    return YES;
}

// the search-path directories as file URLs, in NSSearchPathForDirectoriesInDomains order
- (NSArray<NSURL *> *)URLsForDirectory:(NSSearchPathDirectory)directory inDomains:(NSSearchPathDomainMask)domainMask {
    NSArray *paths = NSSearchPathForDirectoriesInDomains(directory, domainMask, YES);
    NSMutableArray *urls = [NSMutableArray arrayWithCapacity:[paths count]];

    for (NSString *path in paths)
        [urls addObject:[NSURL fileURLWithPath:path isDirectory:YES]];
    return urls;
}

// one domain's directory, made on request. No replacement directories, so the URL argument is unused
- (NSURL *)URLForDirectory:(NSSearchPathDirectory)directory
                  inDomain:(NSSearchPathDomainMask)domain
         appropriateForURL:(NSURL *)url
                    create:(BOOL)shouldCreate
                     error:(NSError **)error {
    NSArray *urls = [self URLsForDirectory:directory inDomains:domain];
    NSURL *result = [urls count] ? [urls objectAtIndex:0] : nil;

    if (result == nil) {
        if (error != NULL)
            *error = [NSError errorWithDomain:NSCocoaErrorDomain code:4 userInfo:nil];
        return nil;
    }
    if (shouldCreate && ![self createDirectoryAtPath:[result path] withIntermediateDirectories:YES attributes:nil error:error])
        return nil;
    return result;
}

- (BOOL)copyItemAtURL:(NSURL *)source toURL:(NSURL *)destination error:(NSError **)error {
    return [self copyItemAtPath:[source path] toPath:[destination path] error:error];
}

- (BOOL)linkItemAtURL:(NSURL *)source toURL:(NSURL *)destination error:(NSError **)error {
    return [self linkItemAtPath:[source path] toPath:[destination path] error:error];
}

- (BOOL)removeItemAtURL:(NSURL *)url error:(NSError **)error {
    return [self removeItemAtPath:[url path] error:error];
}

- (BOOL)createSymbolicLinkAtURL:(NSURL *)url withDestinationURL:(NSURL *)destination error:(NSError **)error {
    return [self createSymbolicLinkAtPath:[url path] withDestinationPath:[destination path] error:error];
}

// the trash is a folder in the home directory, a name clash gets a counter before the extension
- (BOOL)trashItemAtURL:(NSURL *)url resultingItemURL:(NSURL **)outResultingURL error:(NSError **)error {
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];
    if (![self createDirectoryAtPath:trash withIntermediateDirectories:YES attributes:nil error:error])
        return NO;
    NSString *name = [[url path] lastPathComponent];
    NSString *target = [trash stringByAppendingPathComponent:name];
    for (int n = 2; [self fileExistsAtPath:target] && n < 10000; n++) {
        NSString *base = [name stringByDeletingPathExtension], *ext = [name pathExtension];
        NSString *numbered = [NSString stringWithFormat:@"%@ %d", base, n];
        target = [trash stringByAppendingPathComponent:[ext length] ? [numbered stringByAppendingPathExtension:ext] : numbered];
    }
    if (![self moveItemAtPath:[url path] toPath:target error:error])
        return NO;
    if (outResultingURL)
        *outResultingURL = [NSURL fileURLWithPath:target];
    return YES;
}

// resource keys are accepted and not prefetched, a URL carries no cached values here
- (NSArray<NSURL *> *)contentsOfDirectoryAtURL:(NSURL *)url includingPropertiesForKeys:(NSArray *)keys
                                       options:(NSDirectoryEnumerationOptions)mask error:(NSError **)error {
    NSArray *names = [self contentsOfDirectoryAtPath:[url path] error:error];
    if (names == nil)
        return nil;
    NSMutableArray *urls = [NSMutableArray arrayWithCapacity:[names count]];
    for (NSString *name in names) {
        if ((mask & NSDirectoryEnumerationSkipsHiddenFiles) && [name hasPrefix:@"."])
            continue;
        BOOL isDir = NO;
        NSString *full = [[url path] stringByAppendingPathComponent:name];
        [self fileExistsAtPath:full isDirectory:&isDir];
        [urls addObject:[NSURL fileURLWithPath:full isDirectory:isDir]];
    }
    return urls;
}

- (NSArray<NSURL *> *)mountedVolumeURLsIncludingResourceValuesForKeys:(NSArray *)keys options:(NSVolumeEnumerationOptions)options {
    return [NSArray arrayWithObject:[NSURL fileURLWithPath:@"/" isDirectory:YES]];
}

- (BOOL)getRelationship:(NSURLRelationship *)outRelationship ofDirectoryAtURL:(NSURL *)directoryURL toItemAtURL:(NSURL *)otherURL
                  error:(NSError **)error {
    NSString *dir = [[directoryURL path] stringByStandardizingPath], *item = [[otherURL path] stringByStandardizingPath];
    if ([dir isEqualToString:item])
        *outRelationship = NSURLRelationshipSame;
    else if ([item hasPrefix:[dir hasSuffix:@"/"] ? dir : [dir stringByAppendingString:@"/"]])
        *outRelationship = NSURLRelationshipContains;
    else
        *outRelationship = NSURLRelationshipOther;
    return YES;
}

- (BOOL)getRelationship:(NSURLRelationship *)outRelationship ofDirectory:(NSSearchPathDirectory)directory inDomain:(NSSearchPathDomainMask)domain
            toItemAtURL:(NSURL *)url error:(NSError **)error {
    NSURL *dir = [self URLForDirectory:directory inDomain:domain appropriateForURL:nil create:NO error:error];
    if (dir == nil)
        return NO;
    return [self getRelationship:outRelationship ofDirectoryAtURL:dir toItemAtURL:url error:error];
}

- (NSString *)displayNameAtPath:(NSString *)path {
    return [path lastPathComponent];
}

- (NSURL *)homeDirectoryForCurrentUser {
    return [NSURL fileURLWithPath:NSHomeDirectory() isDirectory:YES];
}

- (NSURL *)temporaryDirectory {
    return [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
}

// an app group's shared directory, made on first use as macOS does
- (NSURL *)containerURLForSecurityApplicationGroupIdentifier:(NSString *)groupIdentifier {
    if ([groupIdentifier length] == 0 || [groupIdentifier rangeOfString:@"/"].location != NSNotFound) {
        return nil;
    }
    NSString *path = [[NSHomeDirectory() stringByAppendingPathComponent:@"Library/Group Containers"] stringByAppendingPathComponent:groupIdentifier];
    if (![self createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:NULL]) {
        return nil;
    }
    return [NSURL fileURLWithPath:path isDirectory:YES];
}

- (BOOL)moveItemAtURL:(NSURL *)source toURL:(NSURL *)destination error:(NSError **)error {
    return [self moveItemAtPath:[source path] toPath:[destination path] error:error];
}

- (BOOL)createDirectoryAtURL:(NSURL *)url
 withIntermediateDirectories:(BOOL)createIntermediates
                  attributes:(NSDictionary *)attributes
                       error:(NSError **)error {
    return [self createDirectoryAtPath:[url path] withIntermediateDirectories:createIntermediates attributes:attributes error:error];
}

- (BOOL)removeItemAtPath:(NSString *)path error:(NSError **)error {
    char buffer[PATH_MAX];
    if (!_fsPath(path, buffer, sizeof(buffer))) {
        _setPOSIXError(error);
        return NO;
    }

    struct stat info;
    if (lstat(buffer, &info) != 0) {
        _setPOSIXError(error);
        return NO;
    }

    if (S_ISDIR(info.st_mode)) {
        NSArray<NSString *> *entries = [self contentsOfDirectoryAtPath:path error:error];
        NSUInteger count = [entries count];
        for (NSUInteger i = 0; i < count; i++) {
            NSString *child = [path stringByAppendingPathComponent:[entries objectAtIndex:i]];
            if (![self removeItemAtPath:child error:error]) {
                return NO;
            }
        }
        if (rmdir(buffer) != 0) {
            _setPOSIXError(error);
            return NO;
        }
        return YES;
    }

    if (unlink(buffer) != 0) {
        _setPOSIXError(error);
        return NO;
    }
    return YES;
}

/* Copy one regular file's bytes, preserving permission bits. */
static BOOL _copyFileBytes(const char *from, const char *to, mode_t mode,
                           NSError **error) {
    int in = open(from, O_RDONLY);
    if (in < 0) {
        _setPOSIXError(error);
        return NO;
    }

    int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, mode & 07777);
    if (out < 0) {
        _setPOSIXError(error);
        close(in);
        return NO;
    }

    char buffer[65536];
    ssize_t got;
    while ((got = read(in, buffer, sizeof(buffer))) > 0) {
        ssize_t done = 0;
        while (done < got) {
            ssize_t put = write(out, buffer + done, (size_t)(got - done));
            if (put <= 0) {
                _setPOSIXError(error);
                close(in);
                close(out);
                return NO;
            }
            done += put;
        }
    }

    if (got < 0) {
        _setPOSIXError(error);
        close(in);
        close(out);
        return NO;
    }

    close(in);
    close(out);
    return YES;
}

- (BOOL)copyItemAtPath:(NSString *)source toPath:(NSString *)destination
                 error:(NSError **)error {
    char from[PATH_MAX], to[PATH_MAX];
    if (!_fsPath(source, from, sizeof(from)) ||
        !_fsPath(destination, to, sizeof(to))) {
        _setPOSIXError(error);
        return NO;
    }

    struct stat info;
    if (lstat(from, &info) != 0) {
        _setPOSIXError(error);
        return NO;
    }

    if (S_ISLNK(info.st_mode)) {
        char target[PATH_MAX];
        ssize_t length = readlink(from, target, sizeof(target) - 1);
        if (length < 0) {
            _setPOSIXError(error);
            return NO;
        }
        target[length] = '\0';
        if (symlink(target, to) != 0) {
            _setPOSIXError(error);
            return NO;
        }
        return YES;
    }

    if (S_ISDIR(info.st_mode)) {
        BOOL created = mkdir(to, info.st_mode & 07777) == 0;
        if (!created && errno != EEXIST) {
            _setPOSIXError(error);
            return NO;
        }

        mode_t restoreMode = 0;
        BOOL restore = NO;
        if (created) {
            struct stat destinationInfo;
            if (lstat(to, &destinationInfo) != 0) {
                _setPOSIXError(error);
                return NO;
            }
            restoreMode = destinationInfo.st_mode & 07777;
            // Populate the new directory before restoring the source permissions.
            restore = (restoreMode & S_IRWXU) != S_IRWXU;
            if (restore && chmod(to, restoreMode | S_IRWXU) != 0) {
                _setPOSIXError(error);
                return NO;
            }
        }

        NSArray<NSString *> *entries = [self contentsOfDirectoryAtPath:source
                                                                 error:error];
        BOOL copied = entries != nil;
        for (NSString *name in entries) {
            if (![self copyItemAtPath:[source stringByAppendingPathComponent:name]
                               toPath:[destination stringByAppendingPathComponent:name]
                                error:error]) {
                copied = NO;
                break;
            }
        }
        if (restore && chmod(to, restoreMode) != 0 && copied) {
            _setPOSIXError(error);
            return NO;
        }
        return copied;
    }

    return _copyFileBytes(from, to, info.st_mode, error);
}

- (BOOL)moveItemAtPath:(NSString *)source toPath:(NSString *)destination
                 error:(NSError **)error {
    char from[PATH_MAX], to[PATH_MAX];
    if (!_fsPath(source, from, sizeof(from)) ||
        !_fsPath(destination, to, sizeof(to))) {
        _setPOSIXError(error);
        return NO;
    }

    if (rename(from, to) == 0) {
        return YES;
    }

    /* Across devices rename cannot work; fall back to copy and remove. */
    if (errno != EXDEV) {
        _setPOSIXError(error);
        return NO;
    }

    if (![self copyItemAtPath:source toPath:destination error:error]) {
        return NO;
    }
    return [self removeItemAtPath:source error:error];
}

- (BOOL)linkItemAtPath:(NSString *)source toPath:(NSString *)destination
                 error:(NSError **)error {
    char from[PATH_MAX], to[PATH_MAX];
    if (!_fsPath(source, from, sizeof(from)) ||
        !_fsPath(destination, to, sizeof(to))) {
        _setPOSIXError(error);
        return NO;
    }

    if (link(from, to) != 0) {
        _setPOSIXError(error);
        return NO;
    }
    return YES;
}

- (BOOL)createSymbolicLinkAtPath:(NSString *)path
             withDestinationPath:(NSString *)destination
                           error:(NSError **)error {
    char link[PATH_MAX], target[PATH_MAX];
    if (!_fsPath(path, link, sizeof(link)) ||
        !_fsPath(destination, target, sizeof(target))) {
        _setPOSIXError(error);
        return NO;
    }

    if (symlink(target, link) != 0) {
        _setPOSIXError(error);
        return NO;
    }
    return YES;
}

- (NSString *)destinationOfSymbolicLinkAtPath:(NSString *)path
                                        error:(NSError **)error {
    char buffer[PATH_MAX], target[PATH_MAX];
    if (!_fsPath(path, buffer, sizeof(buffer))) {
        _setPOSIXError(error);
        return nil;
    }

    ssize_t length = readlink(buffer, target, sizeof(target) - 1);
    if (length < 0) {
        _setPOSIXError(error);
        return nil;
    }
    target[length] = '\0';

    return [self stringWithFileSystemRepresentation:target];
}

- (NSDictionary *)attributesOfFileSystemForPath:(NSString *)path
                                          error:(NSError **)error {
    char buffer[PATH_MAX];
    if (!_fsPath(path, buffer, sizeof(buffer))) {
        _setPOSIXError(error);
        return nil;
    }

    struct statfs info;
    if (statfs(buffer, &info) != 0) {
        _setPOSIXError(error);
        return nil;
    }

    unsigned long long blockSize = (unsigned long long)info.f_bsize;
    // glibc and musl spell the fsid words __val
#if defined(__linux__) || defined(__EMSCRIPTEN__)
    unsigned long fsNumber = (unsigned long)info.f_fsid.__val[0];
#else
    unsigned long fsNumber = (unsigned long)info.f_fsid.val[0];
#endif

    return [NSDictionary dictionaryWithObjectsAndKeys:
        [NSNumber numberWithUnsignedLongLong:blockSize * info.f_blocks],
            NSFileSystemSize,
        [NSNumber numberWithUnsignedLongLong:blockSize * info.f_bavail],
            NSFileSystemFreeSize,
        [NSNumber numberWithUnsignedLongLong:(unsigned long long)info.f_files],
            NSFileSystemNodes,
        [NSNumber numberWithUnsignedLongLong:(unsigned long long)info.f_ffree],
            NSFileSystemFreeNodes,
        [NSNumber numberWithUnsignedLong:fsNumber],
            NSFileSystemNumber,
        nil];
}

/* The pre-10.5 spellings. Deprecated by Apple but never removed, and what
 * GNUstep-era sources call; each one forwards to its modern replacement. */

- (BOOL)createDirectoryAtPath:(NSString *)path
                   attributes:(NSDictionary *)attributes {
    if (![self createDirectoryAtPath:path
         withIntermediateDirectories:NO
                          attributes:attributes
                               error:NULL]) {
        return NO;
    }
    if (attributes != nil) {
        [self setAttributes:attributes ofItemAtPath:path error:NULL];
    }
    return YES;
}

- (BOOL)removeFileAtPath:(NSString *)path handler:(id)handler {
    return [self removeItemAtPath:path error:NULL];
}

- (BOOL)copyPath:(NSString *)source toPath:(NSString *)destination
         handler:(id)handler {
    return [self copyItemAtPath:source toPath:destination error:NULL];
}

- (BOOL)movePath:(NSString *)source toPath:(NSString *)destination
         handler:(id)handler {
    return [self moveItemAtPath:source toPath:destination error:NULL];
}

- (BOOL)linkPath:(NSString *)source toPath:(NSString *)destination
         handler:(id)handler {
    return [self linkItemAtPath:source toPath:destination error:NULL];
}

- (BOOL)changeFileAttributes:(NSDictionary *)attributes atPath:(NSString *)path {
    return [self setAttributes:attributes ofItemAtPath:path error:NULL];
}

- (NSDictionary *)fileSystemAttributesAtPath:(NSString *)path {
    return [self attributesOfFileSystemForPath:path error:NULL];
}

- (NSString *)pathContentOfSymbolicLinkAtPath:(NSString *)path {
    return [self destinationOfSymbolicLinkAtPath:path error:NULL];
}

- (BOOL)createSymbolicLinkAtPath:(NSString *)path
                     pathContent:(NSString *)destination {
    return [self createSymbolicLinkAtPath:path
                      withDestinationPath:destination
                                    error:NULL];
}

- (NSString *)currentDirectoryPath {
    char buffer[PATH_MAX];
    if (getcwd(buffer, sizeof(buffer)) == NULL) {
        return nil;
    }
    return _string(buffer);
}

- (BOOL)changeCurrentDirectoryPath:(NSString *)path {
    char buffer[PATH_MAX];
    return _fsPath(path, buffer, sizeof(buffer)) && chdir(buffer) == 0;
}

- (NSDirectoryEnumerator *)enumeratorAtPath:(NSString *)path {
    return [[[NSDirectoryEnumerator alloc] initWithPath:path] autorelease];
}

- (NSDirectoryEnumerator *)enumeratorAtURL:(NSURL *)url includingPropertiesForKeys:(NSArray *)keys options:(NSDirectoryEnumerationOptions)mask errorHandler:(BOOL (^)(NSURL *url, NSError *error))handler {
    NSString *path = [url path];
    BOOL isDirectory = NO;

    if (path == nil || ![self fileExistsAtPath:path isDirectory:&isDirectory]) {
        if (handler != nil) {
            NSError *error = [NSError errorWithDomain:NSCocoaErrorDomain code:260 userInfo:nil];

            handler(url, error);
        }
        return nil;
    }
    return [[[NSURLDirectoryEnumerator alloc] initWithPath:path options:mask] autorelease];
}

- (NSArray<NSString *> *)subpathsOfDirectoryAtPath:(NSString *)path error:(NSError **)error {
    BOOL directory = NO;
    NSMutableArray *paths;
    NSString *entry;

    if (![self fileExistsAtPath:path isDirectory:&directory] || !directory) {
        errno = directory ? ENOENT : ENOTDIR;
        _setPOSIXError(error);
        return nil;
    }
    paths = [NSMutableArray array];
    NSDirectoryEnumerator *walker = [self enumeratorAtPath:path];
    while ((entry = [walker nextObject]) != nil)
        [paths addObject:entry];
    return paths;
}

- (NSArray<NSString *> *)subpathsAtPath:(NSString *)path {
    return [self subpathsOfDirectoryAtPath:path error:NULL];
}

// rename(2) swaps the new item in, the original is kept under backupName only when asked
- (BOOL)replaceItemAtURL:(NSURL *)original
           withItemAtURL:(NSURL *)replacement
          backupItemName:(NSString *)backupName
                 options:(NSFileManagerItemReplacementOptions)options
        resultingItemURL:(NSURL **)resultingURL
                   error:(NSError **)error {
    NSString *originalPath = [original path];
    NSString *backupPath = nil;

    if (backupName != nil && [self fileExistsAtPath:originalPath]) {
        backupPath = [[originalPath stringByDeletingLastPathComponent] stringByAppendingPathComponent:backupName];
        if (rename([originalPath fileSystemRepresentation], [backupPath fileSystemRepresentation]) != 0) {
            _setPOSIXError(error);
            return NO;
        }
    }
    if (rename([[replacement path] fileSystemRepresentation], [originalPath fileSystemRepresentation]) != 0) {
        _setPOSIXError(error);
        if (backupPath != nil)
            rename([backupPath fileSystemRepresentation], [originalPath fileSystemRepresentation]);
        return NO;
    }
    if (backupPath != nil && !(options & NSFileManagerItemReplacementWithoutDeletingBackupItem))
        [self removeItemAtPath:backupPath error:NULL];
    if (resultingURL != NULL)
        *resultingURL = original;
    return YES;
}


/* Older spellings of -attributesOfItemAtPath:error: and
 * -contentsOfDirectoryAtPath:error:, which this code still uses. */
- (NSDictionary *)fileAttributesAtPath:(NSString *)path traverseLink:(BOOL)traverse {
    return [self attributesOfItemAtPath:path error:NULL];
}

- (NSArray *)directoryContentsAtPath:(NSString *)path {
    return [self contentsOfDirectoryAtPath:path error:NULL];
}


/* Deletable means the containing directory is writable, which is what the
 * POSIX rules actually turn on. */
// links are compared themselves, not what they lead to, and directories with everything in them
- (BOOL)contentsEqualAtPath:(NSString *)path1 andPath:(NSString *)path2 {
    struct stat a, b;

    if (path1 == nil || path2 == nil || lstat([path1 fileSystemRepresentation], &a) != 0
        || lstat([path2 fileSystemRepresentation], &b) != 0 || (a.st_mode & S_IFMT) != (b.st_mode & S_IFMT))
        return NO;
    if (a.st_dev == b.st_dev && a.st_ino == b.st_ino)
        return YES;
    if (S_ISDIR(a.st_mode)) {
        NSArray *names = [self contentsOfDirectoryAtPath:path1 error:NULL];
        NSArray *others = [self contentsOfDirectoryAtPath:path2 error:NULL];

        if (names == nil || others == nil || [names count] != [others count])
            return NO;
        for (NSString *name in names) {
            @autoreleasepool {
                if (![self contentsEqualAtPath:[path1 stringByAppendingPathComponent:name]
                                       andPath:[path2 stringByAppendingPathComponent:name]])
                    return NO;
            }
        }
        return YES;
    }
    if (S_ISLNK(a.st_mode))
        return [[self destinationOfSymbolicLinkAtPath:path1 error:NULL]
            isEqualToString:[self destinationOfSymbolicLinkAtPath:path2 error:NULL]];
    if (S_ISCHR(a.st_mode) || S_ISBLK(a.st_mode))
        return a.st_rdev == b.st_rdev;
    if (!S_ISREG(a.st_mode) || a.st_size != b.st_size)
        return NO;

    int first = open([path1 fileSystemRepresentation], O_RDONLY | O_CLOEXEC);
    int second = open([path2 fileSystemRepresentation], O_RDONLY | O_CLOEXEC);
    char *mine = malloc(65536), *theirs = malloc(65536);
    BOOL equal = first >= 0 && second >= 0;

    for (off_t at = 0; equal && at < a.st_size;) {
        ssize_t got = pread(first, mine, 65536, at);

        equal = got > 0 && pread(second, theirs, (size_t)got, at) == got && memcmp(mine, theirs, (size_t)got) == 0;
        at += got;
    }
    free(mine);
    free(theirs);
    if (first >= 0)
        close(first);
    if (second >= 0)
        close(second);
    return equal;
}

- (BOOL)isDeletableFileAtPath:(NSString *)path {
    if (access([path fileSystemRepresentation], F_OK) != 0) {
        return NO;
    }
    return access([[path stringByDeletingLastPathComponent] fileSystemRepresentation],
                  W_OK) == 0;
}


/* Only the attributes with a direct POSIX equivalent are applied; the rest are
 * accepted and ignored, which is what callers setting permissions expect. */
- (BOOL)setAttributes:(NSDictionary *)attributes ofItemAtPath:(NSString *)path
                error:(NSError **)error {
    const char *system = [path fileSystemRepresentation];
    NSNumber *permissions = [attributes objectForKey:NSFilePosixPermissions];
    BOOL ok = YES;

    if (permissions != nil) {
        ok = (chmod(system, (mode_t)[permissions unsignedLongValue]) == 0);
    }

    NSNumber *owner = [attributes objectForKey:NSFileOwnerAccountID];
    NSNumber *group = [attributes objectForKey:NSFileGroupOwnerAccountID];

    if (ok && (owner != nil || group != nil)) {
        ok = (chown(system,
                    (owner != nil) ? (uid_t)[owner unsignedLongValue] : (uid_t)-1,
                    (group != nil) ? (gid_t)[group unsignedLongValue] : (gid_t)-1) == 0);
    }
    if (!ok && error != NULL) {
        *error = nil;
    }
    return ok;
}


- (NSString *)stringWithFileSystemRepresentation:(const char *)str {
    return str ? [NSString stringWithUTF8String:str] : nil;
}

@end

@implementation NSDictionary (NSFileAttributes)

- (unsigned long long)fileSize {
    return [[self objectForKey:NSFileSize] unsignedLongLongValue];
}

- (NSString *)fileType {
    return [self objectForKey:NSFileType];
}

- (NSUInteger)filePosixPermissions {
    return (NSUInteger)[[self objectForKey:NSFilePosixPermissions] unsignedLongValue];
}

- (NSString *)fileOwnerAccountName {
    return [self objectForKey:NSFileOwnerAccountName];
}

- (NSString *)fileGroupOwnerAccountName {
    return [self objectForKey:NSFileGroupOwnerAccountName];
}

- (NSDate *)fileModificationDate {
    return [self objectForKey:NSFileModificationDate];
}

- (NSDate *)fileCreationDate {
    return [self objectForKey:NSFileCreationDate];
}

- (NSUInteger)fileSystemFileNumber {
    return (NSUInteger)[[self objectForKey:NSFileSystemFileNumber] unsignedLongValue];
}

- (NSUInteger)fileSystemNumber {
    return (NSUInteger)[[self objectForKey:NSFileSystemNumber] unsignedLongValue];
}

- (BOOL)fileIsImmutable {
    return [[self objectForKey:NSFileImmutable] boolValue];
}

- (BOOL)fileIsAppendOnly {
    return [[self objectForKey:NSFileAppendOnly] boolValue];
}

- (BOOL)fileExtensionHidden {
    return [[self objectForKey:NSFileExtensionHidden] boolValue];
}

@end
