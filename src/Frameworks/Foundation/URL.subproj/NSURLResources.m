/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

// resource values of file URLs, answered from stat() each time they are asked for

#import <Foundation/NSURL.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSDate.h>
#import <Foundation/NSError.h>
#import <Foundation/NSFileManager.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSString.h>
#include <sys/stat.h>
#include <unistd.h>

// the keys other files of Foundation already define are declared in NSURL.h and not repeated here
NSURLResourceKey const NSURLNameKey = @"NSURLNameKey";
NSURLResourceKey const NSURLPathKey = @"_NSURLPathKey";
// the browser links CoreFoundation statically, and its CFURL.c already defines these three
#ifndef __EMSCRIPTEN__
NSURLResourceKey const NSURLIsDirectoryKey = @"NSURLIsDirectoryKey";
// CoreFoundation defines these too, and the WebAssembly build links both into one program
#ifndef __EMSCRIPTEN__
NSURLResourceKey const NSURLIsSymbolicLinkKey = @"NSURLIsSymbolicLinkKey";
#endif
#ifndef __EMSCRIPTEN__
NSURLResourceKey const NSURLIsReadableKey = @"NSURLIsReadableKey";
#endif
#endif
#ifndef __EMSCRIPTEN__
NSURLResourceKey const NSURLFileAllocatedSizeKey = @"NSURLFileAllocatedSizeKey";
#endif
NSURLResourceKey const NSURLTotalFileSizeKey = @"NSURLTotalFileSizeKey";
#ifndef __EMSCRIPTEN__
NSURLResourceKey const NSURLLinkCountKey = @"NSURLLinkCountKey";
#endif
#ifndef __EMSCRIPTEN__
NSURLResourceKey const NSURLCreationDateKey = @"NSURLCreationDateKey";
#endif
NSURLResourceKey const NSURLContentModificationDateKey = @"NSURLContentModificationDateKey";
NSURLResourceKey const NSURLContentAccessDateKey = @"NSURLContentAccessDateKey";
NSURLResourceKey const NSURLAttributeModificationDateKey = @"NSURLAttributeModificationDateKey";

static NSError *resourceError(NSInteger code, NSURL *url) {
    return [NSError errorWithDomain:NSCocoaErrorDomain code:code
                           userInfo:[NSDictionary dictionaryWithObject:[url absoluteString] ?: @"" forKey:NSURLErrorKey]];
}

static NSDate *dateOf(struct timespec t) {
    return [NSDate dateWithTimeIntervalSince1970:(NSTimeInterval)t.tv_sec + (NSTimeInterval)t.tv_nsec / 1e9];
}

@implementation NSURL (NSURLResourceValues)

- (BOOL)getResourceValue:(id *)value forKey:(NSURLResourceKey)key error:(NSError **)error {
    NSDictionary *values = [self resourceValuesForKeys:[NSArray arrayWithObject:key] error:error];
    id found = [values objectForKey:key];

    if (value != NULL)
        *value = found;
    return values != nil;
}

- (NSDictionary *)resourceValuesForKeys:(NSArray *)keys error:(NSError **)error {
    NSMutableDictionary *result = [NSMutableDictionary dictionary];
    NSDictionary *volume = nil;
    BOOL queriedVolume = NO;
    struct stat st, lst;
    NSString *path;

    if (![self isFileURL]) {
        if (error != NULL)
            *error = resourceError(262, self);
        return nil;
    }
    path = [self path];
    if (path == nil || stat([path fileSystemRepresentation], &st) != 0) {
        if (error != NULL)
            *error = resourceError(260, self);
        return nil;
    }
    if (lstat([path fileSystemRepresentation], &lst) != 0)
        lst = st;
    for (NSURLResourceKey key in keys) {
        id value = nil;
        NSString *name = [path lastPathComponent];

        if ([key isEqual:NSURLNameKey] || [key isEqual:NSURLLocalizedNameKey])
            value = name;
        else if ([key isEqual:NSURLPathKey])
            value = path;
        else if ([key isEqual:NSURLParentDirectoryURLKey])
            value = [self URLByDeletingLastPathComponent];
        else if ([key isEqual:NSURLIsRegularFileKey])
            value = [NSNumber numberWithBool:S_ISREG(st.st_mode)];
        else if ([key isEqual:NSURLIsDirectoryKey])
            value = [NSNumber numberWithBool:S_ISDIR(st.st_mode)];
        else if ([key isEqual:NSURLIsSymbolicLinkKey])
            value = [NSNumber numberWithBool:S_ISLNK(lst.st_mode)];
        else if ([key isEqual:NSURLIsVolumeKey])
            value = [NSNumber numberWithBool:[path isEqual:@"/"]];
        else if ([key isEqual:@"NSURLVolumeIsRemovableKey"])
            // As in CFURL, mounted filesystems have no removable-media metadata.
            value = [NSNumber numberWithBool:NO];
        else if ([key isEqual:@"NSURLVolumeTotalCapacityKey"] ||
                 [key isEqual:@"NSURLVolumeAvailableCapacityKey"] ||
                 [key isEqual:@"NSURLVolumeAvailableCapacityForImportantUsageKey"] ||
                 [key isEqual:@"NSURLVolumeAvailableCapacityForOpportunisticUsageKey"]) {
            if (!queriedVolume) {
                volume = [[NSFileManager defaultManager] attributesOfFileSystemForPath:path error:NULL];
                queriedVolume = YES;
            }
            value = [volume objectForKey:[key isEqual:@"NSURLVolumeTotalCapacityKey"] ? NSFileSystemSize : NSFileSystemFreeSize];
        }
        else if ([key isEqual:NSURLIsPackageKey] || [key isEqual:NSURLIsApplicationKey])
            value = [NSNumber numberWithBool:S_ISDIR(st.st_mode) && [[path pathExtension] isEqual:@"app"]];
        else if ([key isEqual:NSURLIsHiddenKey])
            value = [NSNumber numberWithBool:[name hasPrefix:@"."]];
        else if ([key isEqual:NSURLIsReadableKey])
            value = [NSNumber numberWithBool:access([path fileSystemRepresentation], R_OK) == 0];
        else if ([key isEqual:NSURLIsWritableKey])
            value = [NSNumber numberWithBool:access([path fileSystemRepresentation], W_OK) == 0];
        else if ([key isEqual:NSURLIsExecutableKey])
            value = [NSNumber numberWithBool:access([path fileSystemRepresentation], X_OK) == 0];
        else if ([key isEqual:NSURLFileSizeKey] || [key isEqual:NSURLTotalFileSizeKey])
            value = S_ISDIR(st.st_mode) ? nil : [NSNumber numberWithLongLong:(long long)st.st_size];
        else if ([key isEqual:NSURLFileAllocatedSizeKey])
            value = S_ISDIR(st.st_mode) ? nil : [NSNumber numberWithLongLong:(long long)st.st_blocks * 512];
        else if ([key isEqual:NSURLLinkCountKey])
            value = [NSNumber numberWithInt:(int)st.st_nlink];
#ifdef __APPLE__
        else if ([key isEqual:NSURLCreationDateKey])
            value = dateOf(st.st_birthtimespec);
        else if ([key isEqual:NSURLContentModificationDateKey])
            value = dateOf(st.st_mtimespec);
        else if ([key isEqual:NSURLContentAccessDateKey])
            value = dateOf(st.st_atimespec);
        else if ([key isEqual:NSURLAttributeModificationDateKey])
            value = dateOf(st.st_ctimespec);
#else
        else if ([key isEqual:NSURLCreationDateKey] || [key isEqual:NSURLAttributeModificationDateKey])
            value = dateOf(st.st_ctim);
        else if ([key isEqual:NSURLContentModificationDateKey])
            value = dateOf(st.st_mtim);
        else if ([key isEqual:NSURLContentAccessDateKey])
            value = dateOf(st.st_atim);
#endif
        else if ([key isEqual:NSURLTypeIdentifierKey])
            value = S_ISDIR(st.st_mode) ? @"public.folder" : @"public.data";
        if (value != nil)
            [result setObject:value forKey:key];
    }
    return result;
}

// the file system is the only store, so a value cannot be changed through the URL
- (BOOL)setResourceValue:(id)value forKey:(NSURLResourceKey)key error:(NSError **)error {
    if (error != NULL)
        *error = resourceError(513, self);
    return NO;
}

- (BOOL)checkResourceIsReachableAndReturnError:(NSError **)error {
    if (![self isFileURL]) {
        if (error != NULL)
            *error = resourceError(262, self);
        return NO;
    }
    if (access([[self path] fileSystemRepresentation], F_OK) != 0) {
        if (error != NULL)
            *error = resourceError(260, self);
        return NO;
    }
    return YES;
}

- (void)removeAllCachedResourceValues {
}

- (void)removeCachedResourceValueForKey:(NSURLResourceKey)key {
}

- (void)setTemporaryResourceValue:(id)value forKey:(NSURLResourceKey)key {
}

@end
