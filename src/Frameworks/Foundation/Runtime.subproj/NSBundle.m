#import <Foundation/NSSet.h>
#include <string.h>
/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSBundle.h>
#import <Foundation/NSFileManager.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSString.h>
#import <Foundation/NSPathUtilities.h>
#import <Foundation/NSURL.h>
#import <Foundation/NSValue.h>
#include <CoreFoundation/CFBundle.h>
#include <CoreFoundation/CFString.h>
#include <CoreFoundation/CFURL.h>
#include <objc/runtime.h>
#include <pthread.h>
// the WebAssembly build has no dyld, so allFrameworks finds none there
#if __has_include(<mach-o/dyld.h>)
#include <mach-o/dyld.h>
#define PD_HAVE_DYLD 1
#endif

// a non-owning method hands back an autoreleased object, CF creates are owned and may be NULL
static inline id __NSAutoreleaseCF(CFTypeRef cf) {
    return cf != NULL ? (id)CFAutorelease(cf) : nil;
}

/* Backed by CFBundle: -bundlePath and friends unwrap the CFBundleRef we hold
 * rather than reimplementing bundle layout. */

@implementation NSBundle {
    CFBundleRef _bundle;
}

// CFBundle resolves repeated lookups to the same underlying bundle.
- (instancetype)_initWithOwnedCFBundle:(CFBundleRef)bundle {
    static NSMutableDictionary *instances;
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    if (bundle == NULL) {
        [self release];
        return nil;
    }

    _bundle = bundle;
    NSValue *key = [[NSValue alloc] initWithBytes:&bundle objCType:@encode(void *)];
    pthread_mutex_lock(&lock);
    if (instances == nil)
        instances = [[NSMutableDictionary alloc] init];
    NSBundle *existing = [[instances objectForKey:key] retain];
    if (existing == nil)
        [instances setObject:self forKey:key];
    pthread_mutex_unlock(&lock);
    [key release];

    if (existing != nil) {
        [self release];
        return existing;
    }
    return self;
}

+ (NSBundle *)mainBundle {
    CFBundleRef bundle = CFBundleGetMainBundle();
    if (bundle == NULL)
        return nil;
    return [[[[self alloc] init] _initWithOwnedCFBundle:(CFBundleRef)CFRetain(bundle)] autorelease];
}

+ (NSBundle *)bundleWithPath:(NSString *)path {
    return [[[self alloc] initWithPath:path] autorelease];
}

+ (NSBundle *)bundleWithURL:(NSURL *)url {
    return [[[self alloc] initWithURL:url] autorelease];
}

// only file URLs name bundles
- (instancetype)initWithURL:(NSURL *)url {
    if (![url isFileURL]) {
        return nil;
    }
    return [self initWithPath:[[url path] stringByResolvingSymlinksInPath]];
}

// the bundle of the binary the class was loaded from: its .framework, or the app it is part of
+ (NSBundle *)bundleForClass:(Class)aClass {
    const char *image = aClass != Nil ? class_getImageName(aClass) : NULL;
    NSString *path, *bundlePath = nil;
    NSRange framework;
    NSBundle *bundle;

    if (image == NULL)
        return [self mainBundle];
    path = [NSString stringWithUTF8String:image];
    framework = [path rangeOfString:@".framework/"];
    if (framework.location != NSNotFound)
        bundlePath = [path substringToIndex:NSMaxRange(framework) - 1];
    else if ([path rangeOfString:@".app/Contents/MacOS/"].location != NSNotFound)
        return [self mainBundle];
    // a plain dylib or the main executable has no bundle of its own
    if (bundlePath == nil)
        return [self mainBundle];

    bundle = [self bundleWithPath:bundlePath];
    return bundle ?: [self mainBundle];
}

// every framework with a binary loaded in this process, found through the loaded images
+ (NSArray *)allFrameworks {
    NSMutableArray *result = [NSMutableArray array];
#if PD_HAVE_DYLD
    uint32_t count = _dyld_image_count();
    for (uint32_t i = 0; i < count; i++) {
        const char *image = _dyld_get_image_name(i);
        NSString *path;
        NSRange framework;
        NSBundle *bundle;
        if (image == NULL)
            continue;
        path = [NSString stringWithUTF8String:image];
        framework = [path rangeOfString:@".framework/" options:NSBackwardsSearch];
        if (framework.location != NSNotFound) {
            bundle = [self bundleWithPath:[path substringToIndex:NSMaxRange(framework) - 1]];
        } else {
            // dyld names a framework by the real path of its binary, which PD keeps in /usr/lib as libName.dylib
            NSString *file = [path lastPathComponent], *candidate;
            BOOL isDirectory = NO;
            if (![[path stringByDeletingLastPathComponent] isEqual:@"/usr/lib"] || ![file hasPrefix:@"lib"] || ![file hasSuffix:@".dylib"] || [file length] <= 9)
                continue;
            candidate = [NSString stringWithFormat:@"/System/Library/Frameworks/%@.framework", [file substringWithRange:NSMakeRange(3, [file length] - 9)]];
            if (![[NSFileManager defaultManager] fileExistsAtPath:candidate isDirectory:&isDirectory] || !isDirectory)
                continue;
            bundle = [self bundleWithPath:candidate];
        }
        if (bundle != nil && ![result containsObject:bundle])
            [result addObject:bundle];
    }
#endif
    return result;
}

- (instancetype)initWithPath:(NSString *)path {
    self = [super init];
    if (self == nil) {
        return nil;
    }

    if ([path length] == 0) {
        [self release];
        return nil;
    }

    CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault,
                                                 (CFStringRef)path,
                                                 kCFURLPOSIXPathStyle, true);
    if (url == NULL) {
        [self release];
        return nil;
    }

    CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, url);
    CFRelease(url);
    return [self _initWithOwnedCFBundle:bundle];
}

- (void)dealloc {
    if (_bundle != NULL) {
        CFRelease(_bundle);
    }
    [super dealloc];
}

- (NSString *)bundlePath {
    return [[self bundleURL] path];
}

- (NSURL *)bundleURL {
    return (NSURL *)__NSAutoreleaseCF(CFBundleCopyBundleURL(_bundle));
}

- (NSString *)bundleIdentifier {
    return (__bridge NSString *)CFBundleGetIdentifier(_bundle);
}

- (NSURL *)executableURL {
    return (NSURL *)__NSAutoreleaseCF(CFBundleCopyExecutableURL(_bundle));
}

- (NSArray *)executableArchitectures {
    return (NSArray *)__NSAutoreleaseCF(CFBundleCopyExecutableArchitectures(_bundle));
}

- (NSString *)executablePath {
    CFURLRef url = CFBundleCopyExecutableURL(_bundle);
    if (url == NULL) {
        return nil;
    }

    NSString *path = (NSString *)CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
    CFRelease(url);
    return [path autorelease];
}

// CFBundle can return directory URLs relative to the bundle.
static NSString *bundleDirectoryPath(CFURLRef url) {
    if (url == NULL)
        return nil;
    CFURLRef absolute = CFURLCopyAbsoluteURL(url);
    NSString *path = (NSString *)CFURLCopyFileSystemPath(absolute, kCFURLPOSIXPathStyle);
    CFRelease(absolute);
    CFRelease(url);
    return [path autorelease];
}

- (NSString *)resourcePath {
    return bundleDirectoryPath(CFBundleCopyResourcesDirectoryURL(_bundle));
}

// helper programs sit beside the main executable
- (NSString *)pathForAuxiliaryExecutable:(NSString *)executableName {
    NSString *main = [self executablePath];
    NSString *path = [[main stringByDeletingLastPathComponent] stringByAppendingPathComponent:executableName];

    if (main == nil || executableName == nil)
        return nil;
    return [[NSFileManager defaultManager] isExecutableFileAtPath:path] ? path : nil;
}

- (NSURL *)URLForAuxiliaryExecutable:(NSString *)executableName {
    NSString *path = [self pathForAuxiliaryExecutable:executableName];

    return path != nil ? [NSURL fileURLWithPath:path] : nil;
}

- (NSURL *)builtInPlugInsURL {
    return [(NSURL *)CFBundleCopyBuiltInPlugInsURL(_bundle) autorelease];
}

- (NSURL *)privateFrameworksURL {
    return [(NSURL *)CFBundleCopyPrivateFrameworksURL(_bundle) autorelease];
}

- (NSURL *)sharedFrameworksURL {
    return [(NSURL *)CFBundleCopySharedFrameworksURL(_bundle) autorelease];
}

- (NSString *)builtInPlugInsPath {
    return bundleDirectoryPath(CFBundleCopyBuiltInPlugInsURL(_bundle));
}

- (NSString *)privateFrameworksPath {
    return bundleDirectoryPath(CFBundleCopyPrivateFrameworksURL(_bundle));
}

- (NSString *)sharedFrameworksPath {
    return bundleDirectoryPath(CFBundleCopySharedFrameworksURL(_bundle));
}

- (NSString *)sharedSupportPath {
    return bundleDirectoryPath(CFBundleCopySharedSupportURL(_bundle));
}

// the InfoPlist.strings values over the Info.plist ones
- (NSDictionary *)localizedInfoDictionary {
    CFDictionaryRef local = CFBundleGetLocalInfoDictionary(_bundle);
    NSMutableDictionary *result = [NSMutableDictionary dictionaryWithDictionary:[[self infoDictionary] autorelease]];

    if (local != NULL)
        [result addEntriesFromDictionary:(NSDictionary *)local];
    return result;
}

+ (NSBundle *)bundleWithIdentifier:(NSString *)identifier {
    CFBundleRef bundle = CFBundleGetBundleWithIdentifier((CFStringRef)identifier);
    CFURLRef url = bundle ? CFBundleCopyBundleURL(bundle) : NULL;
    NSBundle *result;

    if (url == NULL)
        return nil;
    result = [self bundleWithPath:[(NSURL *)url path]];
    CFRelease(url);
    return result;
}

- (NSDictionary *)infoDictionary {
    CFDictionaryRef info = CFBundleGetInfoDictionary(_bundle);
    return info == NULL ? nil : (NSDictionary *)CFRetain(info);
}

- (id)objectForInfoDictionaryKey:(NSString *)key {
    CFTypeRef value = CFBundleGetValueForInfoDictionaryKey(_bundle, (CFStringRef)key);
    return value == NULL ? nil : (__bridge id)value;
}

- (NSURL *)sharedSupportURL {
    return [(NSURL *)CFBundleCopySharedSupportURL(_bundle) autorelease];
}

// where the store would put the receipt, whether or not one is there
- (NSURL *)appStoreReceiptURL {
    return [[self bundleURL] URLByAppendingPathComponent:@"Contents/_MASReceipt/receipt"];
}

- (NSURL *)resourceURL {
    return [(NSURL *)CFBundleCopyResourcesDirectoryURL(_bundle) autorelease];
}

- (NSURL *)URLForResource:(NSString *)name withExtension:(NSString *)extension {
    return [self URLForResource:name withExtension:extension subdirectory:nil];
}

- (NSURL *)URLForResource:(NSString *)name
            withExtension:(NSString *)extension
             subdirectory:(NSString *)subpath {
    return [(NSURL *)CFBundleCopyResourceURL(_bundle, (CFStringRef)name, (CFStringRef)extension,
                                             (CFStringRef)subpath) autorelease];
}

- (NSURL *)URLForResource:(NSString *)name
            withExtension:(NSString *)extension
             subdirectory:(NSString *)subpath
             localization:(NSString *)localizationName {
    return [(NSURL *)CFBundleCopyResourceURLForLocalization(_bundle, (CFStringRef)name, (CFStringRef)extension,
                                                            (CFStringRef)subpath, (CFStringRef)localizationName) autorelease];
}

// the .lproj names the bundle carries
- (NSArray<NSString *> *)localizations {
    return [(NSArray *)CFBundleCopyBundleLocalizations(_bundle) autorelease];
}

- (NSArray<NSString *> *)preferredLocalizations {
    return [NSBundle preferredLocalizationsFromArray:[self localizations]];
}

+ (NSArray<NSString *> *)preferredLocalizationsFromArray:(NSArray<NSString *> *)localizationsArray {
    return [(NSArray *)CFBundleCopyPreferredLocalizationsFromArray((CFArrayRef)localizationsArray) autorelease];
}

+ (NSArray<NSString *> *)preferredLocalizationsFromArray:(NSArray<NSString *> *)localizationsArray
                                          forPreferences:(NSArray<NSString *> *)preferencesArray {
    return [(NSArray *)CFBundleCopyLocalizationsForPreferences((CFArrayRef)localizationsArray,
                                                               (CFArrayRef)preferencesArray) autorelease];
}

- (NSString *)pathForResource:(NSString *)name ofType:(NSString *)extension {
    return [self pathForResource:name ofType:extension inDirectory:nil];
}

- (NSString *)pathForResource:(NSString *)name
                       ofType:(NSString *)extension
                  inDirectory:(NSString *)subpath {
    CFURLRef url = CFBundleCopyResourceURL(_bundle, (CFStringRef)name,
                                           (CFStringRef)extension,
                                           (CFStringRef)subpath);
    if (url == NULL) {
        return nil;
    }

    NSString *path = (NSString *)CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
    CFRelease(url);
    return [path autorelease];
}

// the resource from one localization's .lproj, CFBundle looks in the plain resources too
- (NSString *)pathForResource:(NSString *)name
                       ofType:(NSString *)extension
                  inDirectory:(NSString *)subpath
              forLocalization:(NSString *)localizationName {
    CFURLRef url = CFBundleCopyResourceURLForLocalization(_bundle, (CFStringRef)name,
                                                          (CFStringRef)extension,
                                                          (CFStringRef)subpath,
                                                          (CFStringRef)localizationName);
    if (url == NULL) {
        return nil;
    }

    NSString *path = (NSString *)CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
    CFRelease(url);
    return [path autorelease];
}

- (NSArray *)URLsForResourcesWithExtension:(NSString *)extension subdirectory:(NSString *)subpath {
    CFArrayRef urls = CFBundleCopyResourceURLsOfType(_bundle, (CFStringRef)extension, (CFStringRef)subpath);

    return urls != NULL ? (NSArray *)CFAutorelease(urls) : nil;
}

- (NSArray *)pathsForResourcesOfType:(NSString *)extension
                         inDirectory:(NSString *)subpath {
    CFArrayRef urls = CFBundleCopyResourceURLsOfType(_bundle,
                                                      (CFStringRef)extension,
                                                      (CFStringRef)subpath);
    if (urls == NULL) {
        return [NSArray array];
    }

    CFIndex count = CFArrayGetCount(urls);
    CFMutableArrayRef paths = CFArrayCreateMutable(kCFAllocatorDefault, count,
                                                    &kCFTypeArrayCallBacks);
    for (CFIndex i = 0; i < count; i++) {
        CFURLRef url = (CFURLRef)CFArrayGetValueAtIndex(urls, i);
        CFStringRef path = CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
        if (path != NULL) {
            CFArrayAppendValue(paths, path);
            CFRelease(path);
        }
    }
    CFRelease(urls);
    return (NSArray *)paths;
}

/* CFBundleLoadExecutableAndReturnError reports why a load failed, which is the
 * whole point of the ...AndReturnError: form; -load and -isLoaded are the older
 * spellings of the same thing. */
- (BOOL)loadAndReturnError:(NSError **)error {
    CFErrorRef cfError = NULL;

    if (CFBundleLoadExecutableAndReturnError(_bundle, &cfError)) {
        return YES;
    }

    if (error != NULL) {
        *error = (NSError *)cfError;
        if (cfError != NULL) {
            CFAutorelease(cfError);
        }
    }
    else if (cfError != NULL) {
        CFRelease(cfError);
    }
    return NO;
}

- (BOOL)load {
    return CFBundleLoadExecutable(_bundle) ? YES : NO;
}

- (BOOL)isLoaded {
    return CFBundleIsExecutableLoaded(_bundle) ? YES : NO;
}

- (Class)principalClass {
    if (!CFBundleLoadExecutable(_bundle)) {
        return Nil;
    }

    CFTypeRef name = CFBundleGetValueForInfoDictionaryKey(
        _bundle, CFSTR("NSPrincipalClass"));
    if (name == NULL || CFGetTypeID(name) != CFStringGetTypeID()) {
        return Nil;
    }
    return NSClassFromString((NSString *)name);
}


// the .strings tables in the bundle's localizations, through CFBundle. A missing key gives VALUE, else the key
- (NSString *)localizedStringForKey:(NSString *)key
                              value:(NSString *)value
                              table:(NSString *)tableName {
    if (key == nil)
        return (value != nil) ? value : @"";
    if ([tableName length] == 0)
        tableName = @"Localizable";

    CFStringRef result = CFBundleCopyLocalizedString(_bundle, (CFStringRef)key,
                                                     (CFStringRef)([value length] ? value : key), (CFStringRef)tableName);

    return result ? [(NSString *)result autorelease] : key;
}


/* The bundle's classes all live in the one image here, so this is a lookup by
 * name rather than a per-bundle class table. */
- (Class)classNamed:(NSString *)className {
    return NSClassFromString(className);
}

+ (NSArray<NSBundle *> *)allBundles {
    NSMutableArray *result = [NSMutableArray array];
    NSMutableSet *seen = [NSMutableSet set];
    NSBundle *main = [NSBundle mainBundle];
    if (main != nil) {
        [result addObject:main];
        if ([main bundlePath] != nil) [seen addObject:[main bundlePath]];
    }
    CFArrayRef all = CFBundleGetAllBundles();
    if (all != NULL) {
        CFIndex n = CFArrayGetCount(all);
        for (CFIndex i = 0; i < n; i++) {
            CFBundleRef cb = (CFBundleRef)CFArrayGetValueAtIndex(all, i);
            CFURLRef url = cb ? CFBundleCopyBundleURL(cb) : NULL;
            CFStringRef pstr = url ? CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle) : NULL;
            if (pstr != NULL) {
                NSString *path = (NSString *)pstr;
                if (![path hasSuffix:@".framework"] && ![seen containsObject:path]) {
                    [seen addObject:path];
                    NSBundle *b = [NSBundle bundleWithPath:path];
                    if (b != nil) [result addObject:b];
                }
                CFRelease(pstr);
            }
            if (url != NULL) CFRelease(url);
        }
    }
    return result;
}

@end
