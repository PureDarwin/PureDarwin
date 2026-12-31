/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/* LaunchServices over a directory scan.
 *
 * Apple's version is backed by a registration database maintained by lsd. There
 * is no such daemon here, so the application folders are scanned on first use
 * and the result cached; LSRefreshApplicationRegistry() drops the cache. Each
 * .app contributes its CFBundleDocumentTypes extensions and CFBundleURLTypes
 * schemes, which is what document and URL opening dispatch on.
 */

#include <CoreServices/LaunchServices.h>
#include <CoreServices/FileManager.h>
#include <CoreServices/OpenItems.h>
#include <CoreServices/UTType.h>
#include <spawn.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h>
#include <dirent.h>
#include <fcntl.h>
// the browser build has no Mach-O executables or process table, see executableRunsHere
#ifndef __EMSCRIPTEN__
#include <libkern/OSByteOrder.h>
#include <libproc.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <sys/sysctl.h>
#endif
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>

extern char **environ;

// libnotify is in libSystem, its header is not in this SDK
extern uint32_t notify_register_check(const char *name, int *out_token);
extern uint32_t notify_set_state(int token, uint64_t state);
extern uint32_t notify_post(const char *name);
extern uint32_t notify_cancel(int token);
#define NOTIFY_STATUS_OK 0

static const char * const kApplicationFolders[] = {
    "/Applications",
    "/System/Applications",
    "/System/Library/CoreServices",
    "/Network/Applications",
    NULL
};

/* url -> CFBundleRef, built once and reused. */
static CFMutableArrayRef sApplicationURLs;      /* CFURLRef of each .app */
static CFMutableDictionaryRef sExtensionMap;    /* lowercase ext -> CFURLRef */
static CFMutableDictionaryRef sSchemeMap;       /* lowercase scheme -> CFURLRef */
static CFMutableDictionaryRef sIdentifierMap;   /* bundle id -> CFURLRef */
static CFMutableDictionaryRef sMIMEMap;         // lowercase MIME type -> CFURLRef
static CFMutableDictionaryRef sContentTypeMap;  // lowercase UTI -> CFURLRef

static CFStringRef copyLowercase(CFStringRef string)
{
    if (string == NULL) {
        return NULL;
    }
    CFMutableStringRef lower = CFStringCreateMutableCopy(kCFAllocatorDefault, 0, string);
    if (lower != NULL) {
        CFStringLowercase(lower, NULL);
    }
    return lower;
}

// the strings of a document type's array under key, lowercased into map, first writer wins
static void addStrings(CFMutableDictionaryRef map, CFDictionaryRef entry, CFStringRef key, CFURLRef appURL)
{
    CFArrayRef list = CFDictionaryGetValue(entry, key);

    if (list == NULL || CFGetTypeID(list) != CFArrayGetTypeID())
        return;
    for (CFIndex j = 0; j < CFArrayGetCount(list); j++) {
        CFStringRef value = CFArrayGetValueAtIndex(list, j);
        if (value == NULL || CFGetTypeID(value) != CFStringGetTypeID())
            continue;
        CFStringRef lower = copyLowercase(value);
        if (lower != NULL) {
            if (!CFDictionaryContainsKey(map, lower))
                CFDictionarySetValue(map, lower, appURL);
            CFRelease(lower);
        }
    }
}

/* Record every extension and scheme the bundle claims. First writer wins, so a
 * bundle found earlier in the folder order stays the preferred handler. */
static void registerBundleTypes(CFBundleRef bundle, CFURLRef appURL)
{
    CFArrayRef documentTypes =
        CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("CFBundleDocumentTypes"));

    if (documentTypes != NULL && CFGetTypeID(documentTypes) == CFArrayGetTypeID()) {
        CFIndex count = CFArrayGetCount(documentTypes);

        for (CFIndex i = 0; i < count; i++) {
            CFDictionaryRef entry = CFArrayGetValueAtIndex(documentTypes, i);
            if (entry == NULL || CFGetTypeID(entry) != CFDictionaryGetTypeID()) {
                continue;
            }

            addStrings(sMIMEMap, entry, CFSTR("CFBundleTypeMIMETypes"), appURL);
            addStrings(sContentTypeMap, entry, CFSTR("LSItemContentTypes"), appURL);

            CFArrayRef extensions = CFDictionaryGetValue(entry, CFSTR("CFBundleTypeExtensions"));
            if (extensions == NULL || CFGetTypeID(extensions) != CFArrayGetTypeID()) {
                continue;
            }

            CFIndex extensionCount = CFArrayGetCount(extensions);
            for (CFIndex j = 0; j < extensionCount; j++) {
                CFStringRef extension = CFArrayGetValueAtIndex(extensions, j);
                if (extension == NULL || CFGetTypeID(extension) != CFStringGetTypeID()) {
                    continue;
                }
                CFStringRef key = copyLowercase(extension);
                if (key != NULL) {
                    if (!CFDictionaryContainsKey(sExtensionMap, key)) {
                        CFDictionarySetValue(sExtensionMap, key, appURL);
                    }
                    CFRelease(key);
                }
            }
        }
    }

    CFArrayRef urlTypes =
        CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("CFBundleURLTypes"));

    if (urlTypes != NULL && CFGetTypeID(urlTypes) == CFArrayGetTypeID()) {
        CFIndex count = CFArrayGetCount(urlTypes);

        for (CFIndex i = 0; i < count; i++) {
            CFDictionaryRef entry = CFArrayGetValueAtIndex(urlTypes, i);
            if (entry == NULL || CFGetTypeID(entry) != CFDictionaryGetTypeID()) {
                continue;
            }

            CFArrayRef schemes = CFDictionaryGetValue(entry, CFSTR("CFBundleURLSchemes"));
            if (schemes == NULL || CFGetTypeID(schemes) != CFArrayGetTypeID()) {
                continue;
            }

            CFIndex schemeCount = CFArrayGetCount(schemes);
            for (CFIndex j = 0; j < schemeCount; j++) {
                CFStringRef scheme = CFArrayGetValueAtIndex(schemes, j);
                if (scheme == NULL || CFGetTypeID(scheme) != CFStringGetTypeID()) {
                    continue;
                }
                CFStringRef key = copyLowercase(scheme);
                if (key != NULL) {
                    if (!CFDictionaryContainsKey(sSchemeMap, key)) {
                        CFDictionarySetValue(sSchemeMap, key, appURL);
                    }
                    CFRelease(key);
                }
            }
        }
    }
}

static void registerApplication(CFStringRef path)
{
    CFURLRef appURL = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, path,
                                                    kCFURLPOSIXPathStyle, true);
    if (appURL == NULL) {
        return;
    }

    CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, appURL);
    if (bundle == NULL) {
        CFRelease(appURL);
        return;
    }

    CFArrayAppendValue(sApplicationURLs, appURL);

    CFStringRef identifier = CFBundleGetIdentifier(bundle);
    if (identifier != NULL && !CFDictionaryContainsKey(sIdentifierMap, identifier)) {
        CFDictionarySetValue(sIdentifierMap, identifier, appURL);
    }
    // apps look the file viewer up by its macOS id, which resolves to PD's Finder.app
    if (identifier != NULL && CFEqual(identifier, CFSTR("org.puredarwin.Finder")) &&
        !CFDictionaryContainsKey(sIdentifierMap, CFSTR("com.apple.finder"))) {
        CFDictionarySetValue(sIdentifierMap, CFSTR("com.apple.finder"), appURL);
    }

    registerBundleTypes(bundle, appURL);

    CFRelease(bundle);
    CFRelease(appURL);
}

static void scanFolder(const char *folder, int depth)
{
    CFStringRef folderPath = CFStringCreateWithCString(kCFAllocatorDefault, folder,
                                                        kCFStringEncodingUTF8);
    if (folderPath == NULL) {
        return;
    }

    CFURLRef folderURL = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, folderPath,
                                                        kCFURLPOSIXPathStyle, true);
    CFRelease(folderPath);
    if (folderURL == NULL) {
        return;
    }

    /* Read the directory directly; there is no CFURLEnumerator here. */
    CFRelease(folderURL);

    DIR *dir = opendir(folder);
    if (dir == NULL) {
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;
        size_t length = strlen(name);

        char full[PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", folder, name);

        // apps sort into plain folders such as Utilities, one level down
        if (length < 5 || strcmp(name + length - 4, ".app") != 0) {
            struct stat st;
            if (depth > 0 && name[0] != '.' && stat(full, &st) == 0 && S_ISDIR(st.st_mode))
                scanFolder(full, depth - 1);
            continue;
        }

        CFStringRef path = CFStringCreateWithCString(kCFAllocatorDefault, full,
                                                      kCFStringEncodingUTF8);
        if (path != NULL) {
            registerApplication(path);
            CFRelease(path);
        }
    }

    closedir(dir);
}

static void buildRegistryIfNeeded(void)
{
    if (sApplicationURLs != NULL) {
        return;
    }

    sApplicationURLs = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    sExtensionMap = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    sSchemeMap = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    sIdentifierMap = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    sMIMEMap = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    sContentTypeMap = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    for (int i = 0; kApplicationFolders[i] != NULL; i++) {
        scanFolder(kApplicationFolders[i], 1);
    }

    /* ~/Applications last, so a user copy does not silently shadow the system. */
    const char *home = getenv("HOME");
    if (home != NULL) {
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/Applications", home);
        scanFolder(path, 1);
    }
}

void LSRefreshApplicationRegistry(void)
{
    if (sApplicationURLs != NULL) {
        CFRelease(sApplicationURLs);
        CFRelease(sExtensionMap);
        CFRelease(sSchemeMap);
        CFRelease(sIdentifierMap);
        CFRelease(sMIMEMap);
        CFRelease(sContentTypeMap);
        sMIMEMap = NULL;
        sContentTypeMap = NULL;
        sApplicationURLs = NULL;
        sExtensionMap = NULL;
        sSchemeMap = NULL;
        sIdentifierMap = NULL;
    }
}

CFArrayRef LSCopyAllApplicationURLs(void)
{
    buildRegistryIfNeeded();
    return CFArrayCreateCopy(kCFAllocatorDefault, sApplicationURLs);
}

/* Does this URL point at a bundle we can launch directly? */
static Boolean urlIsApplication(CFURLRef url)
{
    CFStringRef path = CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
    if (path == NULL) {
        return false;
    }

    Boolean isApp = CFStringHasSuffix(path, CFSTR(".app"));
    CFRelease(path);
    return isApp;
}

static Boolean urlIsFile(CFURLRef url)
{
    CFStringRef scheme = CFURLCopyScheme(url);
    Boolean isFile = scheme == NULL || CFStringCompare(scheme, CFSTR("file"), kCFCompareCaseInsensitive) == kCFCompareEqualTo;

    if (scheme != NULL)
        CFRelease(scheme);
    return isFile;
}

// the user's chosen handlers, kept as macOS keeps them: LSHandlers dictionaries in LaunchServices' preferences
#define kLSPrefsDomain CFSTR("com.apple.LaunchServices")

static CFArrayRef copyHandlerOverrides(void)
{
    CFPropertyListRef list = CFPreferencesCopyAppValue(CFSTR("LSHandlers"), kLSPrefsDomain);

    if (list != NULL && CFGetTypeID(list) != CFArrayGetTypeID()) {
        CFRelease(list);
        list = NULL;
    }
    return list;
}

// the bundle the user chose for a scheme or content type, kind being LSHandlerURLScheme or LSHandlerContentType
static CFURLRef copyOverrideHandler(CFStringRef kind, CFStringRef value)
{
    CFArrayRef list = copyHandlerOverrides();
    CFURLRef result = NULL;

    if (list == NULL || value == NULL) {
        if (list)
            CFRelease(list);
        return NULL;
    }
    buildRegistryIfNeeded();
    for (CFIndex i = 0; i < CFArrayGetCount(list) && result == NULL; i++) {
        CFDictionaryRef entry = CFArrayGetValueAtIndex(list, i);
        if (CFGetTypeID(entry) != CFDictionaryGetTypeID())
            continue;
        CFStringRef v = CFDictionaryGetValue(entry, kind);
        if (v == NULL || CFGetTypeID(v) != CFStringGetTypeID() ||
            CFStringCompare(v, value, kCFCompareCaseInsensitive) != kCFCompareEqualTo)
            continue;
        CFStringRef bundleID = CFDictionaryGetValue(entry, CFSTR("LSHandlerRoleAll"));
        if (bundleID == NULL)
            bundleID = CFDictionaryGetValue(entry, CFSTR("LSHandlerRoleViewer"));
        if (bundleID != NULL && CFGetTypeID(bundleID) == CFStringGetTypeID()) {
            CFURLRef app = CFDictionaryGetValue(sIdentifierMap, bundleID);
            if (app != NULL)
                result = CFRetain(app);
        }
    }
    CFRelease(list);
    return result;
}

static OSStatus setOverrideHandler(CFStringRef kind, CFStringRef value, CFStringRef role, CFStringRef bundleID)
{
    CFArrayRef old = copyHandlerOverrides();
    CFMutableArrayRef list = old ? CFArrayCreateMutableCopy(kCFAllocatorDefault, 0, old)
                                 : CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);

    if (old)
        CFRelease(old);
    if (list == NULL || value == NULL || bundleID == NULL) {
        if (list)
            CFRelease(list);
        return paramErr;
    }
    for (CFIndex i = CFArrayGetCount(list) - 1; i >= 0; i--) {
        CFDictionaryRef entry = CFArrayGetValueAtIndex(list, i);
        CFStringRef v = CFGetTypeID(entry) == CFDictionaryGetTypeID() ? CFDictionaryGetValue(entry, kind) : NULL;
        if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID() &&
            CFStringCompare(v, value, kCFCompareCaseInsensitive) == kCFCompareEqualTo)
            CFArrayRemoveValueAtIndex(list, i);
    }
    const void *keys[2] = { kind, role };
    const void *values[2] = { value, bundleID };
    CFDictionaryRef entry = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    CFArrayAppendValue(list, entry);
    CFRelease(entry);
    CFPreferencesSetAppValue(CFSTR("LSHandlers"), list, kLSPrefsDomain);
    Boolean saved = CFPreferencesAppSynchronize(kLSPrefsDomain);
    CFRelease(list);
    return saved ? noErr : kLSUnknownErr;
}

static CFURLRef copyHandlerForURL(CFURLRef inURL)
{
    buildRegistryIfNeeded();

    if (inURL == NULL) {
        return NULL;
    }

    CFStringRef scheme = CFURLCopyScheme(inURL);
    if (scheme != NULL && !CFStringHasPrefix(scheme, CFSTR("file"))) {
        CFURLRef chosen = copyOverrideHandler(CFSTR("LSHandlerURLScheme"), scheme);
        if (chosen != NULL) {
            CFRelease(scheme);
            return chosen;
        }
        CFStringRef key = copyLowercase(scheme);
        CFURLRef handler = key ? CFDictionaryGetValue(sSchemeMap, key) : NULL;

        // its app may have been installed since this program looked
        if (key != NULL && handler == NULL) {
            LSRefreshApplicationRegistry();
            buildRegistryIfNeeded();
            handler = CFDictionaryGetValue(sSchemeMap, key);
        }
        if (key != NULL) {
            CFRelease(key);
        }
        CFRelease(scheme);

        return handler ? (CFURLRef)CFRetain(handler) : NULL;
    }
    if (scheme != NULL) {
        CFRelease(scheme);
    }

    // a plain folder opens in Finder, a bundle folder goes by its extension like a file
    char path[PATH_MAX];
    struct stat st;
    CFStringRef extension = CFURLCopyPathExtension(inURL);
    if (CFURLGetFileSystemRepresentation(inURL, true, (UInt8 *)path, sizeof(path)) && stat(path, &st) == 0 &&
        S_ISDIR(st.st_mode) && (extension == NULL || !CFDictionaryContainsKey(sExtensionMap, extension))) {
        CFURLRef finder = CFDictionaryGetValue(sIdentifierMap, CFSTR("com.apple.finder"));
        if (extension)
            CFRelease(extension);
        return finder ? (CFURLRef)CFRetain(finder) : NULL;
    }
    if (extension == NULL) {
        return NULL;
    }

    CFStringRef key = copyLowercase(extension);
    CFRelease(extension);
    if (key == NULL) {
        return NULL;
    }

    CFURLRef handler = CFDictionaryGetValue(sExtensionMap, key);

    // apps that claim only LSItemContentTypes are found through the extension's UTI
    if (handler == NULL) {
        CFStringRef uti = UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, key, NULL);
        CFStringRef lower = copyLowercase(uti);
        if (lower != NULL)
            handler = CFDictionaryGetValue(sContentTypeMap, lower);
        if (lower)
            CFRelease(lower);
        if (uti)
            CFRelease(uti);
    }
    CFRelease(key);

    return handler ? (CFURLRef)CFRetain(handler) : NULL;
}

CFURLRef LSCopyDefaultApplicationURLForURL(CFURLRef inURL, LSRolesMask inRoleMask,
                                           CFErrorRef *outError)
{
    (void)inRoleMask;

    CFURLRef handler = copyHandlerForURL(inURL);

    if (handler == NULL && outError != NULL) {
        *outError = CFErrorCreate(kCFAllocatorDefault, kCFErrorDomainOSStatus,
                                  kLSApplicationNotFoundErr, NULL);
    }
    return handler;
}

CFURLRef LSCopyDefaultApplicationURLForContentType(CFStringRef inContentType,
                                                   LSRolesMask inRoleMask,
                                                   CFErrorRef *outError)
{
    (void)inRoleMask;
    buildRegistryIfNeeded();

    CFStringRef key = copyLowercase(inContentType);
    CFURLRef handler = key ? CFDictionaryGetValue(sExtensionMap, key) : NULL;

    if (key != NULL) {
        CFRelease(key);
    }

    if (handler == NULL) {
        if (outError != NULL) {
            *outError = CFErrorCreate(kCFAllocatorDefault, kCFErrorDomainOSStatus,
                                      kLSApplicationNotFoundErr, NULL);
        }
        return NULL;
    }
    return (CFURLRef)CFRetain(handler);
}

static Boolean listContains(CFDictionaryRef entry, CFStringRef key, CFStringRef value)
{
    CFArrayRef list = CFDictionaryGetValue(entry, key);

    if (list == NULL || CFGetTypeID(list) != CFArrayGetTypeID())
        return false;
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        CFStringRef item = CFArrayGetValueAtIndex(list, i);
        if (CFGetTypeID(item) == CFStringGetTypeID() && CFStringCompare(item, value, kCFCompareCaseInsensitive) == kCFCompareEqualTo)
            return true;
    }
    return false;
}

// a document or URL type without a role claims all of them
static Boolean roleMatches(CFDictionaryRef entry, LSRolesMask mask)
{
    CFStringRef role = CFDictionaryGetValue(entry, CFSTR("CFBundleTypeRole"));

    if (mask == kLSRolesAll || role == NULL || CFGetTypeID(role) != CFStringGetTypeID())
        return true;
    if (CFEqual(role, CFSTR("Editor")))
        return (mask & (kLSRolesEditor | kLSRolesViewer)) != 0;
    if (CFEqual(role, CFSTR("Viewer")))
        return (mask & kLSRolesViewer) != 0;
    if (CFEqual(role, CFSTR("Shell")))
        return (mask & kLSRolesShell) != 0;
    return (mask & kLSRolesNone) != 0;
}

// every application whose Info.plist lists value under listKey in one of its types, preferred first when it is given
static CFMutableArrayRef copyClaimants(CFStringRef typesKey, CFStringRef listKey, CFStringRef value, LSRolesMask mask, CFURLRef preferred)
{
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);

    if (preferred != NULL)
        CFArrayAppendValue(result, preferred);
    buildRegistryIfNeeded();
    for (CFIndex i = 0; value != NULL && i < CFArrayGetCount(sApplicationURLs); i++) {
        CFURLRef app = CFArrayGetValueAtIndex(sApplicationURLs, i);
        CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, app);
        CFArrayRef types = bundle ? CFBundleGetValueForInfoDictionaryKey(bundle, typesKey) : NULL;

        for (CFIndex j = 0; types != NULL && CFGetTypeID(types) == CFArrayGetTypeID() && j < CFArrayGetCount(types); j++) {
            CFDictionaryRef entry = CFArrayGetValueAtIndex(types, j);
            if (CFGetTypeID(entry) == CFDictionaryGetTypeID() && listContains(entry, listKey, value) && roleMatches(entry, mask)) {
                if (!CFArrayContainsValue(result, CFRangeMake(0, CFArrayGetCount(result)), app))
                    CFArrayAppendValue(result, app);
                break;
            }
        }
        if (bundle != NULL)
            CFRelease(bundle);
    }
    return result;
}

CFArrayRef LSCopyApplicationURLsForURL(CFURLRef inURL, LSRolesMask inRoleMask)
{
    CFURLRef handler = LSCopyDefaultApplicationURLForURL(inURL, inRoleMask, NULL);
    CFMutableArrayRef result;

    if (inURL == NULL)
        return NULL;
    CFStringRef value = urlIsFile(inURL) ? CFURLCopyPathExtension(inURL) : CFURLCopyScheme(inURL);
    if (urlIsFile(inURL))
        result = copyClaimants(CFSTR("CFBundleDocumentTypes"), CFSTR("CFBundleTypeExtensions"), value, inRoleMask, handler);
    else
        result = copyClaimants(CFSTR("CFBundleURLTypes"), CFSTR("CFBundleURLSchemes"), value, inRoleMask, handler);
    if (value != NULL)
        CFRelease(value);
    if (handler != NULL)
        CFRelease(handler);
    if (CFArrayGetCount(result) == 0) {
        CFRelease(result);
        return NULL;
    }
    return result;
}

CFArrayRef LSCopyApplicationURLsForBundleIdentifier(CFStringRef inBundleIdentifier,
                                                    CFErrorRef *outError)
{
    buildRegistryIfNeeded();

    CFURLRef appURL = inBundleIdentifier ?
        CFDictionaryGetValue(sIdentifierMap, inBundleIdentifier) : NULL;

    if (appURL == NULL) {
        if (outError != NULL) {
            *outError = CFErrorCreate(kCFAllocatorDefault, kCFErrorDomainOSStatus,
                                      kLSApplicationNotFoundErr, NULL);
        }
        return NULL;
    }

    const void *values[1] = { appURL };
    return CFArrayCreate(kCFAllocatorDefault, values, 1, &kCFTypeArrayCallBacks);
}

// compares dotted versions number by number
static int compareVersions(const char *a, const char *b)
{
    while (*a || *b) {
        long x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
        if (x != y)
            return x < y ? -1 : 1;
        if (*a == '.')
            a++;
        if (*b == '.')
            b++;
        if ((*a && (*a < '0' || *a > '9')) || (*b && (*b < '0' || *b > '9')))
            break;
    }
    return 0;
}

static void systemVersion(char *out, size_t len)
{
    CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault,
        CFSTR("/System/Library/CoreServices/SystemVersion.plist"), kCFURLPOSIXPathStyle, false);
    CFReadStreamRef stream = url ? CFReadStreamCreateWithFile(kCFAllocatorDefault, url) : NULL;
    CFPropertyListRef plist = NULL;

    snprintf(out, len, "26.0");
    if (stream != NULL && CFReadStreamOpen(stream)) {
        plist = CFPropertyListCreateWithStream(kCFAllocatorDefault, stream, 0, kCFPropertyListImmutable, NULL, NULL);
        CFReadStreamClose(stream);
    }
    if (plist != NULL && CFGetTypeID(plist) == CFDictionaryGetTypeID()) {
        CFStringRef v = CFDictionaryGetValue(plist, CFSTR("ProductVersion"));
        if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID())
            CFStringGetCString(v, out, len, kCFStringEncodingUTF8);
    }
    if (plist)
        CFRelease(plist);
    if (stream)
        CFRelease(stream);
    if (url)
        CFRelease(url);
}

#ifdef __EMSCRIPTEN__
static Boolean executableRunsHere(const char *path, Boolean nativeOnly) { return true; }
static pid_t runningInstance(const char *executable) { return 0; }
#else
// does the executable carry code for this machine, fat or thin. PDPolyglot, where it is installed, runs the
// other architecture unless the app asks for native code only
static Boolean executableRunsHere(const char *path, Boolean nativeOnly)
{
#if defined(__x86_64__)
    const uint32_t native = CPU_TYPE_X86_64, translated = CPU_TYPE_ARM64;
#else
    const uint32_t native = CPU_TYPE_ARM64, translated = CPU_TYPE_X86_64;
#endif
    const uint32_t other = !nativeOnly && access("/usr/libexec/pdpolyglot/runtime", X_OK) == 0 ? translated : native;
    uint32_t head[2 + 20 * 5];
    int fd = open(path, O_RDONLY);
    ssize_t n = fd >= 0 ? read(fd, head, sizeof(head)) : -1;

    if (fd >= 0)
        close(fd);
    if (n < 8)
        return false;
    if (head[0] == MH_MAGIC_64 || head[0] == MH_MAGIC)
        return head[1] == native || head[1] == other;
    if (head[0] == OSSwapHostToBigInt32(FAT_MAGIC)) {
        uint32_t count = OSSwapBigToHostInt32(head[1]);
        for (uint32_t i = 0; i < count && i < 20 && (ssize_t)((2 + i * 5 + 1) * 4) <= n; i++) {
            uint32_t type = OSSwapBigToHostInt32(head[2 + i * 5]);
            if (type == native || type == other)
                return true;
        }
        return false;
    }
    // a script or anything else the kernel knows how to start
    return true;
}

// this user's live process running this executable. The name only narrows it down, any program can have the same one
static pid_t runningInstance(const char *executable)
{
    int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
    struct kinfo_proc *procs;
    size_t len = 0;
    const char *base = strrchr(executable, '/') ? strrchr(executable, '/') + 1 : executable;
    char wanted[PATH_MAX], path[PROC_PIDPATHINFO_MAXSIZE];
    pid_t found = 0;

    if (realpath(executable, wanted) == NULL)
        return 0;
    if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0 || (procs = malloc(len + 16 * sizeof(*procs))) == NULL)
        return 0;
    len += 16 * sizeof(*procs);
    if (sysctl(mib, 3, procs, &len, NULL, 0) == 0) {
        for (size_t i = 0; i < len / sizeof(*procs) && found == 0; i++) {
            if (procs[i].kp_proc.p_stat != SZOMB && procs[i].kp_proc.p_pid != getpid() &&
                procs[i].kp_eproc.e_ucred.cr_uid == geteuid() && strncmp(procs[i].kp_proc.p_comm, base, MAXCOMLEN) == 0 &&
                proc_pidpath(procs[i].kp_proc.p_pid, path, sizeof(path)) > 0 && strcmp(path, wanted) == 0)
                found = procs[i].kp_proc.p_pid;
        }
    }
    free(procs);
    return found;
}
#endif

// what the Dock sends, AppKit activates the app and brings back a window
static void reopenInstance(pid_t pid)
{
    int token;

    if (notify_register_check("org.puredarwin.appkit.reopen", &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, (uint64_t)pid);
    notify_post("org.puredarwin.appkit.reopen");
    notify_cancel(token);
}


/* Run launchctl export and read its output. A caller that ignores SIGCHLD (the Dock does) makes the kernel reap its
 * children itself, and waiting on one then blocks until every child has quit, so pclose would hang until all apps exit */
static FILE *openLaunchctlExport(pid_t *outPid)
{
    extern char **environ;
    char *argv[] = { "launchctl", "export", NULL };
    posix_spawn_file_actions_t actions;
    int fds[2];
    FILE *f;

    *outPid = -1;
    if (pipe(fds) != 0)
        return NULL;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        close(fds[0]);
        close(fds[1]);
        return NULL;
    }
    posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&actions, fds[0]);
    posix_spawn_file_actions_addclose(&actions, fds[1]);
    int rc = posix_spawn(outPid, "/bin/launchctl", &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(fds[1]);
    if (rc != 0) {
        *outPid = -1;
        close(fds[0]);
        return NULL;
    }
    f = fdopen(fds[0], "r");
    if (f == NULL)
        close(fds[0]);
    return f;
}

static void closeLaunchctlExport(FILE *f, pid_t pid)
{
    struct sigaction sa;

    fclose(f);
    if (pid <= 0)
        return;
    // the kernel already reaps it when SIGCHLD is ignored, a wait would block on the caller's other children
    if (sigaction(SIGCHLD, NULL, &sa) == 0 && (sa.sa_handler == SIG_IGN || (sa.sa_flags & SA_NOCLDWAIT)))
        return;
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
        ;
}

/* The environment an app gets: the caller's, and what the user's session holds that the caller lacks. An app opened
 * through LaunchServices comes from the session, so a caller with a bare environment still passes it the display */
char **_LSSessionEnvironment(void)
{
    extern char **environ;
    size_t have = 0, cap = 0;
    char **out = NULL;
    char line[8192];
    FILE *f;

    for (char **e = environ; e && *e; e++)
        have++;
    cap = have + 64;
    out = calloc(cap, sizeof(*out));
    if (out == NULL)
        return environ;
    for (size_t i = 0; i < have; i++)
        out[i] = environ[i];
    pid_t exportPid;
    if ((f = openLaunchctlExport(&exportPid)) == NULL)
        return out;
    // KEY="value"; export KEY;
    while (have + 1 < cap && fgets(line, sizeof(line), f) != NULL) {
        char *eq = strchr(line, '='), *end = strstr(line, "\"; export ");
        if (eq == NULL || end == NULL || eq[1] != '"' || end < eq + 2)
            continue;
        *eq = '\0';
        *end = '\0';
        // who the user is comes from the process, launchd's own account is the system's
        if (getenv(line) != NULL || !strcmp(line, "HOME") || !strcmp(line, "USER") || !strcmp(line, "LOGNAME"))
            continue;
        size_t n = strlen(line) + strlen(eq + 2) + 2;
        char *kv = malloc(n);
        if (kv == NULL)
            continue;
        snprintf(kv, n, "%s=%s", line, eq + 2);
        out[have++] = kv;
    }
    closeLaunchctlExport(f, exportPid);
    struct passwd *pw = getpwuid(getuid());
    if (pw != NULL) {
        const char *names[3] = { "HOME", "USER", "LOGNAME" }, *vals[3] = { pw->pw_dir, pw->pw_name, pw->pw_name };
        for (int i = 0; i < 3 && have + 1 < cap; i++) {
            if (getenv(names[i]) != NULL)
                continue;
            size_t n = strlen(names[i]) + strlen(vals[i]) + 2;
            char *kv = malloc(n);
            if (kv != NULL) {
                snprintf(kv, n, "%s=%s", names[i], vals[i]);
                out[have++] = kv;
            }
        }
    }
    // the person's runtime dir and the session's display in it, loginwindow makes both, a caller that lost them
    // (Steam relaunches itself through open with an empty environment) still opens apps onto the desktop
    struct stat st;
    char runtime[64], sock[96];
    snprintf(runtime, sizeof(runtime), "/var/run/user/%u", (unsigned)getuid());
    snprintf(sock, sizeof(sock), "%s/wayland-0", runtime);
    int listed = 0;
    for (size_t i = 0; i < have; i++)
        listed = listed || !strncmp(out[i], "XDG_RUNTIME_DIR=", 16);
    if (!listed && have + 1 < cap && stat(runtime, &st) == 0 && S_ISDIR(st.st_mode) &&
        st.st_uid == getuid()) {
        char *kv = malloc(strlen(runtime) + sizeof("XDG_RUNTIME_DIR="));
        if (kv != NULL) {
            sprintf(kv, "XDG_RUNTIME_DIR=%s", runtime);
            out[have++] = kv;
        }
        listed = 0;
        for (size_t i = 0; i < have; i++)
            listed = listed || !strncmp(out[i], "WAYLAND_DISPLAY=", 16);
        if (!listed && have + 1 < cap && access(sock, F_OK) == 0)
            out[have++] = strdup("WAYLAND_DISPLAY=wayland-0");
    }
    return out;
}

/* Spawn the bundle's executable with the item paths and then the caller's own arguments. outPid is the new process,
 * or the running one that was activated or given the items */
static OSStatus spawnApplication(CFURLRef appURL, CFArrayRef itemURLs, LSLaunchFlags flags,
                                 CFArrayRef arguments, char *const environment[], pid_t *outPid)
{
    CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, appURL);
    if (bundle == NULL) {
        return kLSApplicationNotFoundErr;
    }

    CFURLRef executableURL = CFBundleCopyExecutableURL(bundle);
    CFStringRef minimum = CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("LSMinimumSystemVersion"));
    char need[32] = "";
    if (minimum != NULL && CFGetTypeID(minimum) == CFStringGetTypeID())
        CFStringGetCString(minimum, need, sizeof(need), kCFStringEncodingUTF8);
    CFTypeRef native = CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("LSRequiresNativeExecution"));
    Boolean nativeOnly = native != NULL && CFGetTypeID(native) == CFBooleanGetTypeID() && CFBooleanGetValue(native);
    CFRelease(bundle);
    if (executableURL == NULL) {
        return kLSApplicationNotFoundErr;
    }
    if (need[0]) {
        char have[32];
        systemVersion(have, sizeof(have));
        if (compareVersions(have, need) < 0) {
            CFRelease(executableURL);
            fprintf(stderr, "LaunchServices: the app needs version %s, this system is %s\n", need, have);
            return kLSIncompatibleSystemVersionErr;
        }
    }

    // CFBundle hands back the executable relative to the bundle's MacOS folder, so resolve it against that base
    char executable[PATH_MAX];
    Boolean ok = CFURLGetFileSystemRepresentation(executableURL, true, (UInt8 *)executable, sizeof(executable));
    CFRelease(executableURL);
    if (!ok) {
        return kLSDataErr;
    }
    if (!executableRunsHere(executable, nativeOnly)) {
        fprintf(stderr, "LaunchServices: %s has no code for this machine\n", executable);
        return kLSNoExecutableErr;
    }

    CFIndex itemCount = itemURLs ? CFArrayGetCount(itemURLs) : 0;
    // one instance per app, a second launch activates the first
    pid_t running = (flags & kLSLaunchNewInstance) ? 0 : runningInstance(executable);
    if (running > 0 && itemCount == 0) {
        reopenInstance(running);
        if (outPid != NULL)
            *outPid = running;
        return noErr;
    }
    // the running app opens them, one that can not gets a second instance with them as arguments
    Boolean private = false;
    for (CFIndex i = 0; i < itemCount; i++)
        private = private || _LSItemIsPrivate(CFArrayGetValueAtIndex(itemURLs, i));
    if (running > 0) {
        OSStatus given = _LSGiveItems(running, itemURLs);

        // an app that hangs or has no handler for a private address is an error, a second copy would not help
        if (given == noErr || (private && given != -600 /* procNotFound */)) {
            if (given == noErr && outPid != NULL)
                *outPid = running;
            return given;
        }
    }

    // arguments show up in ps, a private address goes through a pipe and AppKit reads it
    char pipeVariable[64];
    int itemsPipe = -1;
    if (private) {
        if ((itemsPipe = _LSOpenItemsPipe(itemURLs)) < 0)
            return kLSDataErr;
        snprintf(pipeVariable, sizeof(pipeVariable), "%s=%d", _LSItemsPipeVariable(), itemsPipe);
        itemCount = 0;
    }

    CFIndex argumentCount = arguments ? CFArrayGetCount(arguments) : 0;
    char **argv = calloc((size_t)(itemCount + argumentCount) + 2, sizeof(*argv));
    if (argv == NULL) {
        if (itemsPipe >= 0)
            close(itemsPipe);
        return kLSUnknownErr;
    }

    argv[0] = executable;

    int argc = 1;
    for (CFIndex i = 0; i < itemCount; i++) {
        CFURLRef item = CFArrayGetValueAtIndex(itemURLs, i);
        char buffer[PATH_MAX];

        // a file goes as its path, any other url whole, since its path alone loses scheme and host
        if (urlIsFile(item)) {
            if (CFURLGetFileSystemRepresentation(item, true, (UInt8 *)buffer, sizeof(buffer)))
                argv[argc++] = strdup(buffer);
        } else {
            CFURLRef absolute = CFURLCopyAbsoluteURL(item);
            CFStringRef string = CFURLGetString(absolute);

            CFIndex room = CFStringGetMaximumSizeForEncoding(CFStringGetLength(string), kCFStringEncodingUTF8) + 1;
            char *whole = malloc((size_t)room);

            if (whole != NULL && CFStringGetCString(string, whole, room, kCFStringEncodingUTF8))
                argv[argc++] = whole;
            else
                free(whole);
            CFRelease(absolute);
        }
    }
    for (CFIndex i = 0; i < argumentCount; i++) {
        CFStringRef string = CFArrayGetValueAtIndex(arguments, i);
        CFIndex room = CFStringGetMaximumSizeForEncoding(CFStringGetLength(string), kCFStringEncodingUTF8) + 1;
        char *whole = malloc((size_t)room);

        if (whole != NULL && CFStringGetCString(string, whole, room, kCFStringEncodingUTF8))
            argv[argc++] = whole;
        else
            free(whole);
    }
    argv[argc] = NULL;

    pid_t pid = 0;
    // an app's output goes to its own log where PD_APP_LOG_DIR names a directory, not to the launcher's terminal
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_t *actionsPtr = NULL;
    posix_spawnattr_t attr;
    posix_spawnattr_t *attrPtr = NULL;
    const char *logDir = getenv("PD_APP_LOG_DIR");

    if (posix_spawn_file_actions_init(&actions) == 0) {
        actionsPtr = &actions;
        if (logDir != NULL && logDir[0] != 0) {
            char logPath[PATH_MAX];
            const char *base = strrchr(executable, '/');

            snprintf(logPath, sizeof(logPath), "%s/%s.log", logDir, base ? base + 1 : executable);
            posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
            posix_spawn_file_actions_addopen(&actions, 1, logPath, O_WRONLY | O_CREAT | O_APPEND, 0644);
            posix_spawn_file_actions_adddup2(&actions, 1, 2);
        } else {
#ifndef __EMSCRIPTEN__
            for (int fd = 0; fd <= 2; fd++)
                posix_spawn_file_actions_addinherit_np(&actions, fd);
#endif
        }
#ifndef __EMSCRIPTEN__
        if (itemsPipe >= 0)
            posix_spawn_file_actions_addinherit_np(&actions, itemsPipe);
#endif
        // only stdin, stdout and stderr go to the app: a launcher holding hundreds of descriptors,
        // the Dock with its GPU and Wayland ones, otherwise left every app at its open file limit
        if (posix_spawnattr_init(&attr) == 0) {
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
            posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif
            attrPtr = &attr;
        }
    }
    char *const *childEnvironment = environment ? environment : _LSSessionEnvironment();
    char **withPipe = NULL;
    int status = 0;
    if (itemsPipe >= 0) {
        size_t n = 0;
        while (childEnvironment[n] != NULL)
            n++;
        if ((withPipe = calloc(n + 2, sizeof(*withPipe))) == NULL) {
            status = ENOMEM;
        } else {
            withPipe[0] = pipeVariable;
            memcpy(withPipe + 1, childEnvironment, n * sizeof(*withPipe));
            childEnvironment = withPipe;
        }
    }
    if (status == 0)
        status = posix_spawn(&pid, executable, actionsPtr, attrPtr, argv, childEnvironment);
    free(withPipe);
    if (itemsPipe >= 0)
        close(itemsPipe);
    if (attrPtr != NULL)
        posix_spawnattr_destroy(&attr);
    if (actionsPtr != NULL)
        posix_spawn_file_actions_destroy(&actions);

    for (int i = 1; i < argc; i++) {
        free(argv[i]);
    }
    free(argv);

    if (status == 0 && outPid != NULL)
        *outPid = pid;
    return (status == 0) ? noErr : kLSUnknownErr;
}

static OSStatus launchApplication(CFURLRef inAppURL, CFArrayRef inItemURLs, LSLaunchFlags flags,
                                  CFURLRef *outLaunchedURL, char *const environment[])
{
    if (inAppURL == NULL) {
        return kLSApplicationNotFoundErr;
    }

    OSStatus status = spawnApplication(inAppURL, inItemURLs, flags, NULL, environment, NULL);

    if (status == noErr && outLaunchedURL != NULL) {
        *outLaunchedURL = (CFURLRef)CFRetain(inAppURL);
    }
    return status;
}

OSStatus LSOpenApplicationAtURL(CFURLRef inAppURL, CFArrayRef inItemURLs,
                                CFURLRef *outLaunchedURL)
{
    return launchApplication(inAppURL, inItemURLs, 0, outLaunchedURL, NULL);
}

OSStatus _LSLaunchApplication(CFURLRef appURL, CFArrayRef itemURLs, LSLaunchFlags flags, CFArrayRef arguments,
                              char *const environment[], pid_t *outPid)
{
    return appURL != NULL ? spawnApplication(appURL, itemURLs, flags, arguments, environment, outPid) : kLSApplicationNotFoundErr;
}

// a web link with no browser app in the system: under pdlinux the loader's stand-in hands it to the host's browser
static OSStatus openLinkOnHost(CFURLRef inURL)
{
    char url[2048];
    CFStringRef scheme = CFURLCopyScheme(inURL);
    Boolean web = scheme != NULL && (CFStringCompare(scheme, CFSTR("http"), kCFCompareCaseInsensitive) == kCFCompareEqualTo ||
                                     CFStringCompare(scheme, CFSTR("https"), kCFCompareCaseInsensitive) == kCFCompareEqualTo ||
                                     CFStringCompare(scheme, CFSTR("mailto"), kCFCompareCaseInsensitive) == kCFCompareEqualTo);
    if (scheme != NULL) {
        CFRelease(scheme);
    }
    if (!web || !CFStringGetCString(CFURLGetString(inURL), url, sizeof(url), kCFStringEncodingUTF8)) {
        return kLSApplicationNotFoundErr;
    }

    char *argv[] = { "pdlinux-open-url", url, NULL };
    pid_t pid;
    int status = 0;
    if (posix_spawn(&pid, "/usr/libexec/pdlinux-open-url", NULL, NULL, argv, environ) != 0 ||
        waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return kLSApplicationNotFoundErr;
    }
    return noErr;
}

OSStatus LSOpenCFURLRef(CFURLRef inURL, CFURLRef *outLaunchedURL)
{
    if (inURL == NULL) {
        return kLSApplicationNotFoundErr;
    }

    /* An application opens itself; anything else goes to its handler. */
    if (urlIsApplication(inURL)) {
        return LSOpenApplicationAtURL(inURL, NULL, outLaunchedURL);
    }

    CFURLRef handler = copyHandlerForURL(inURL);
    if (handler == NULL) {
        return openLinkOnHost(inURL);
    }

    const void *items[1] = { inURL };
    CFArrayRef itemURLs = CFArrayCreate(kCFAllocatorDefault, items, 1, &kCFTypeArrayCallBacks);

    OSStatus status = LSOpenApplicationAtURL(handler, itemURLs, outLaunchedURL);

    if (itemURLs != NULL) {
        CFRelease(itemURLs);
    }
    CFRelease(handler);

    return status;
}

CFStringRef LSCopyDisplayNameForURL(CFURLRef inURL)
{
    if (inURL == NULL) {
        return NULL;
    }

    if (urlIsApplication(inURL)) {
        CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, inURL);
        if (bundle != NULL) {
            CFStringRef name =
                CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("CFBundleDisplayName"));
            if (name == NULL) {
                name = CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("CFBundleName"));
            }
            CFStringRef result = name ? CFStringCreateCopy(kCFAllocatorDefault, name) : NULL;
            CFRelease(bundle);
            if (result != NULL) {
                return result;
            }
        }
    }

    return CFURLCopyLastPathComponent(inURL);
}

CFStringRef LSCopyKindStringForURL(CFURLRef inURL)
{
    if (inURL == NULL) {
        return NULL;
    }

    if (urlIsApplication(inURL)) {
        return CFStringCreateCopy(kCFAllocatorDefault, CFSTR("Application"));
    }

    CFStringRef extension = CFURLCopyPathExtension(inURL);
    if (extension == NULL || CFStringGetLength(extension) == 0) {
        if (extension != NULL) {
            CFRelease(extension);
        }
        return CFStringCreateCopy(kCFAllocatorDefault, CFSTR("Document"));
    }

    CFStringRef upper = copyLowercase(extension);
    CFRelease(extension);

    CFStringRef kind = CFStringCreateWithFormat(kCFAllocatorDefault, NULL,
                                                 CFSTR("%@ document"), upper);
    if (upper != NULL) {
        CFRelease(upper);
    }
    return kind;
}

// the Carbon-era LaunchServices calls, FSRef and launch specifications over the same registry

const CFStringRef kLSItemDisplayName = CFSTR("LSItemDisplayName");
const CFStringRef kLSItemContentType = CFSTR("LSItemContentType");
const CFStringRef kLSItemExtension = CFSTR("LSItemExtension");
const CFStringRef kLSQuarantineTypeKey = CFSTR("LSQuarantineType");
const CFStringRef kLSQuarantineOriginURLKey = CFSTR("LSQuarantineOriginURL");
const CFStringRef kLSQuarantineDataURLKey = CFSTR("LSQuarantineDataURL");
const CFStringRef kLSQuarantineAgentNameKey = CFSTR("LSQuarantineAgentName");
const CFStringRef kLSQuarantineAgentBundleIdentifierKey = CFSTR("LSQuarantineAgentBundleIdentifier");
const CFStringRef kLSQuarantineTimeStampKey = CFSTR("LSQuarantineTimeStamp");
const CFStringRef kLSQuarantineTypeWebDownload = CFSTR("LSQuarantineTypeWebDownload");
const CFStringRef kLSQuarantineTypeOtherDownload = CFSTR("LSQuarantineTypeOtherDownload");


OSStatus LSCopyKindStringForRef(const FSRef *inFSRef, CFStringRef *outKindString)
{
    if (outKindString == NULL)
        return paramErr;
    *outKindString = NULL;

    UInt8 path[PATH_MAX];
    OSStatus status = FSRefMakePath(inFSRef, path, sizeof(path));
    if (status != noErr)
        return status;

    CFURLRef url = CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, path,
                                                             (CFIndex)strlen((char *)path), false);
    if (url == NULL)
        return memFullErr;
    *outKindString = LSCopyKindStringForURL(url);
    CFRelease(url);
    return *outKindString != NULL ? noErr : memFullErr;
}

static CFURLRef copyURLForFSRef(const FSRef *ref)
{
    UInt8 path[PATH_MAX];

    if (ref == NULL || FSRefMakePath(ref, path, sizeof(path)) != noErr)
        return NULL;
    return CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, path, (CFIndex)strlen((char *)path), false);
}

static Boolean fsRefForURL(CFURLRef url, FSRef *ref)
{
    UInt8 path[PATH_MAX];

    return url != NULL && ref != NULL && CFURLGetFileSystemRepresentation(url, true, path, sizeof(path)) &&
           FSPathMakeRef(path, ref, NULL) == noErr;
}

// a bundle the user chose, then what the installed bundles declare, for a MIME type
static CFURLRef copyHandlerForMIMEType(CFStringRef mime)
{
    CFStringRef uti = UTTypeCreatePreferredIdentifierForTag(kUTTagClassMIMEType, mime, NULL);
    CFURLRef handler = uti ? copyOverrideHandler(CFSTR("LSHandlerContentType"), uti) : NULL;

    buildRegistryIfNeeded();
    if (handler == NULL) {
        CFStringRef key = copyLowercase(mime);
        CFURLRef app = key ? CFDictionaryGetValue(sMIMEMap, key) : NULL;
        if (key)
            CFRelease(key);
        if (app == NULL && uti != NULL) {
            CFStringRef lowerUTI = copyLowercase(uti);
            app = lowerUTI ? CFDictionaryGetValue(sContentTypeMap, lowerUTI) : NULL;
            if (lowerUTI)
                CFRelease(lowerUTI);
        }
        if (app == NULL && uti != NULL) {
            CFStringRef ext = UTTypeCopyPreferredTagWithClass(uti, kUTTagClassFilenameExtension);
            CFStringRef lowerExt = ext ? copyLowercase(ext) : NULL;
            app = lowerExt ? CFDictionaryGetValue(sExtensionMap, lowerExt) : NULL;
            if (ext)
                CFRelease(ext);
            if (lowerExt)
                CFRelease(lowerExt);
        }
        if (app != NULL)
            handler = CFRetain(app);
    }
    if (uti)
        CFRelease(uti);
    return handler;
}

OSStatus LSCopyApplicationForMIMEType(CFStringRef inMIMEType, LSRolesMask inRoleMask, CFURLRef *outAppURL)
{
    (void)inRoleMask;
    if (inMIMEType == NULL || outAppURL == NULL)
        return paramErr;
    *outAppURL = copyHandlerForMIMEType(inMIMEType);
    return *outAppURL != NULL ? noErr : kLSApplicationNotFoundErr;
}

static CFStringRef copyBundleIdentifier(CFURLRef app)
{
    CFBundleRef bundle = app ? CFBundleCreate(kCFAllocatorDefault, app) : NULL;
    CFStringRef identifier = bundle ? CFBundleGetIdentifier(bundle) : NULL;
    CFStringRef result = identifier ? CFStringCreateCopy(kCFAllocatorDefault, identifier) : NULL;

    if (bundle != NULL)
        CFRelease(bundle);
    return result;
}

// the user's choice, else the first application that claims the value
static CFURLRef copyDefaultHandler(CFStringRef kind, CFStringRef value)
{
    CFURLRef app = copyOverrideHandler(kind, value);

    buildRegistryIfNeeded();
    if (app == NULL && value != NULL) {
        CFStringRef key = copyLowercase(value);
        CFURLRef found = CFDictionaryGetValue(CFEqual(kind, CFSTR("LSHandlerURLScheme")) ? sSchemeMap : sContentTypeMap, key);
        CFRelease(key);
        if (found != NULL)
            app = CFRetain(found);
    }
    return app;
}

// the bundle identifiers of a list of applications, NULL when there is none, releases the list
static CFArrayRef identifiersOf(CFArrayRef apps)
{
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);

    for (CFIndex i = 0; i < CFArrayGetCount(apps); i++) {
        CFStringRef identifier = copyBundleIdentifier(CFArrayGetValueAtIndex(apps, i));
        if (identifier == NULL)
            continue;
        if (!CFArrayContainsValue(result, CFRangeMake(0, CFArrayGetCount(result)), identifier))
            CFArrayAppendValue(result, identifier);
        CFRelease(identifier);
    }
    CFRelease(apps);
    if (CFArrayGetCount(result) == 0) {
        CFRelease(result);
        return NULL;
    }
    return result;
}

CFStringRef LSCopyDefaultHandlerForURLScheme(CFStringRef inURLScheme)
{
    CFURLRef app = copyDefaultHandler(CFSTR("LSHandlerURLScheme"), inURLScheme);
    CFStringRef identifier = copyBundleIdentifier(app);

    if (app != NULL)
        CFRelease(app);
    return identifier;
}

CFArrayRef LSCopyAllHandlersForURLScheme(CFStringRef inURLScheme)
{
    if (inURLScheme == NULL)
        return NULL;
    CFURLRef app = copyDefaultHandler(CFSTR("LSHandlerURLScheme"), inURLScheme);
    CFArrayRef apps = copyClaimants(CFSTR("CFBundleURLTypes"), CFSTR("CFBundleURLSchemes"), inURLScheme, kLSRolesAll, app);

    if (app != NULL)
        CFRelease(app);
    return identifiersOf(apps);
}

CFArrayRef LSCopyAllRoleHandlersForContentType(CFStringRef inContentType, LSRolesMask inRole)
{
    if (inContentType == NULL)
        return NULL;
    CFURLRef app = copyOverrideHandler(CFSTR("LSHandlerContentType"), inContentType);
    CFArrayRef apps = copyClaimants(CFSTR("CFBundleDocumentTypes"), CFSTR("LSItemContentTypes"), inContentType, inRole, app);

    if (app != NULL)
        CFRelease(app);
    return identifiersOf(apps);
}

CFStringRef LSCopyDefaultRoleHandlerForContentType(CFStringRef inContentType, LSRolesMask inRole)
{
    CFArrayRef all = LSCopyAllRoleHandlersForContentType(inContentType, inRole);

    if (all == NULL)
        return NULL;
    CFStringRef first = CFRetain(CFArrayGetValueAtIndex(all, 0));
    CFRelease(all);
    return first;
}

OSStatus LSSetDefaultHandlerForURLScheme(CFStringRef inURLScheme, CFStringRef inHandlerBundleID)
{
    if (inURLScheme == NULL || inHandlerBundleID == NULL)
        return paramErr;
    CFStringRef scheme = copyLowercase(inURLScheme);
    OSStatus status = setOverrideHandler(CFSTR("LSHandlerURLScheme"), scheme, CFSTR("LSHandlerRoleAll"), inHandlerBundleID);
    CFRelease(scheme);
    return status;
}

OSStatus LSSetDefaultRoleHandlerForContentType(CFStringRef inContentType, LSRolesMask inRole, CFStringRef inHandlerBundleID)
{
    CFStringRef role = inRole == kLSRolesViewer ? CFSTR("LSHandlerRoleViewer")
                     : inRole == kLSRolesEditor ? CFSTR("LSHandlerRoleEditor")
                     : inRole == kLSRolesShell ? CFSTR("LSHandlerRoleShell") : CFSTR("LSHandlerRoleAll");

    if (inContentType == NULL || inHandlerBundleID == NULL)
        return paramErr;
    return setOverrideHandler(CFSTR("LSHandlerContentType"), inContentType, role, inHandlerBundleID);
}

OSStatus LSGetApplicationForItem(const FSRef *inItemRef, LSRolesMask inRoleMask, FSRef *outAppRef, CFURLRef *outAppURL)
{
    CFURLRef item = copyURLForFSRef(inItemRef);
    CFURLRef app;

    if (item == NULL)
        return paramErr;
    app = urlIsApplication(item) ? CFRetain(item) : LSCopyDefaultApplicationURLForURL(item, inRoleMask, NULL);
    CFRelease(item);
    if (app == NULL)
        return kLSApplicationNotFoundErr;
    if (outAppRef != NULL && !fsRefForURL(app, outAppRef)) {
        CFRelease(app);
        return kLSApplicationNotFoundErr;
    }
    if (outAppURL != NULL)
        *outAppURL = app;
    else
        CFRelease(app);
    return noErr;
}

// an application by bundle identifier, else by its name in the registry; creator codes are not recorded
OSStatus LSFindApplicationForInfo(OSType inCreator, CFStringRef inBundleID, CFStringRef inName, FSRef *outAppRef,
                                  CFURLRef *outAppURL)
{
    CFURLRef app = NULL;

    (void)inCreator;
    (void)outAppRef;
    buildRegistryIfNeeded();
    if (inBundleID)
        app = CFDictionaryGetValue(sIdentifierMap, inBundleID);
    if (app == NULL && inName) {
        CFArrayRef all = LSCopyAllApplicationURLs();
        for (CFIndex i = 0; all && i < CFArrayGetCount(all) && app == NULL; i++) {
            CFURLRef url = CFArrayGetValueAtIndex(all, i);
            CFStringRef last = CFURLCopyLastPathComponent(url);
            if (last) {
                if (CFStringCompare(last, inName, kCFCompareCaseInsensitive) == kCFCompareEqualTo ||
                    (CFStringHasSuffix(last, CFSTR(".app")) && CFStringGetLength(last) == CFStringGetLength(inName) + 4 &&
                     CFStringFindWithOptions(last, inName, CFRangeMake(0, CFStringGetLength(inName)),
                                             kCFCompareCaseInsensitive | kCFCompareAnchored, NULL)))
                    app = url;
                CFRelease(last);
            }
        }
        if (app)
            CFRetain(app);
        if (all)
            CFRelease(all);
    } else if (app)
        CFRetain(app);
    if (app == NULL)
        return kLSApplicationNotFoundErr;
    if (outAppURL)
        *outAppURL = app;
    else
        CFRelease(app);
    return noErr;
}

OSStatus LSGetApplicationForInfo(OSType inType, OSType inCreator, CFStringRef inExtension, LSRolesMask inRoleMask,
                                 FSRef *outAppRef, CFURLRef *outAppURL)
{
    CFURLRef app = NULL;

    (void)inType;
    (void)inRoleMask;
    buildRegistryIfNeeded();
    if (inExtension != NULL) {
        CFStringRef uti = UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, inExtension, NULL);
        if (uti != NULL) {
            app = copyOverrideHandler(CFSTR("LSHandlerContentType"), uti);
            CFRelease(uti);
        }
        if (app == NULL) {
            CFStringRef key = copyLowercase(inExtension);
            CFURLRef found = key ? CFDictionaryGetValue(sExtensionMap, key) : NULL;
            if (key)
                CFRelease(key);
            if (found)
                app = CFRetain(found);
        }
    }
    // creator codes name an application by its four-character signature, which no bundle here declares
    (void)inCreator;
    if (app == NULL)
        return kLSApplicationNotFoundErr;
    if (outAppRef != NULL && !fsRefForURL(app, outAppRef)) {
        CFRelease(app);
        return kLSApplicationNotFoundErr;
    }
    if (outAppURL != NULL)
        *outAppURL = app;
    else
        CFRelease(app);
    return noErr;
}

OSStatus LSCopyItemAttribute(const FSRef *inItem, LSRolesMask inRoles, CFStringRef inAttributeName, CFTypeRef *outValue)
{
    CFURLRef item = copyURLForFSRef(inItem);

    (void)inRoles;
    if (item == NULL || inAttributeName == NULL || outValue == NULL) {
        if (item)
            CFRelease(item);
        return paramErr;
    }
    *outValue = NULL;
    if (CFEqual(inAttributeName, kLSItemDisplayName)) {
        *outValue = LSCopyDisplayNameForURL(item);
    } else if (CFEqual(inAttributeName, kLSItemExtension)) {
        *outValue = CFURLCopyPathExtension(item);
    } else if (CFEqual(inAttributeName, kLSItemContentType)) {
        CFStringRef ext = CFURLCopyPathExtension(item);
        *outValue = ext ? UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, ext, NULL)
                        : CFStringCreateCopy(kCFAllocatorDefault, CFSTR("public.data"));
        if (ext)
            CFRelease(ext);
    }
    CFRelease(item);
    return *outValue != NULL ? noErr : kLSAttributeNotFoundErr;
}

OSStatus LSRegisterFSRef(const FSRef *inRef, Boolean inUpdate)
{
    CFURLRef url = copyURLForFSRef(inRef);
    if (url == NULL)
        return paramErr;
    OSStatus status = LSRegisterURL(url, inUpdate);
    CFRelease(url);
    return status;
}

OSStatus LSRegisterURL(CFURLRef inURL, Boolean inUpdate)
{
    CFStringRef path;

    (void)inUpdate;
    if (inURL == NULL || !urlIsApplication(inURL))
        return paramErr;
    path = CFURLCopyFileSystemPath(inURL, kCFURLPOSIXPathStyle);
    if (path == NULL)
        return paramErr;
    buildRegistryIfNeeded();
    // a later registration of the same bundle refreshes its claims, earlier bundles keep priority
    if (!CFArrayContainsValue(sApplicationURLs, CFRangeMake(0, CFArrayGetCount(sApplicationURLs)), inURL))
        registerApplication(path);
    CFRelease(path);
    return noErr;
}

// open each item with the given or default application, launching it once with all of its items
static OSStatus openItems(CFArrayRef itemURLs, CFURLRef appURL, LSLaunchFlags flags, CFURLRef *outLaunched)
{
    CFIndex count = itemURLs ? CFArrayGetCount(itemURLs) : 0;

    if (appURL != NULL)
        return launchApplication(appURL, itemURLs, flags, outLaunched, NULL);
    if (count == 0)
        return paramErr;
    OSStatus status = noErr;
    for (CFIndex i = 0; i < count; i++) {
        OSStatus s = LSOpenCFURLRef(CFArrayGetValueAtIndex(itemURLs, i), i == 0 ? outLaunched : NULL);
        if (s != noErr)
            status = s;
    }
    return status;
}

OSStatus LSOpenFromURLSpec(const LSLaunchURLSpec *inLaunchSpec, CFURLRef *outLaunchedURL)
{
    if (inLaunchSpec == NULL || (inLaunchSpec->appURL == NULL && inLaunchSpec->itemURLs == NULL))
        return paramErr;
    return openItems(inLaunchSpec->itemURLs, inLaunchSpec->appURL, inLaunchSpec->launchFlags, outLaunchedURL);
}

OSStatus LSOpenFromRefSpec(const LSLaunchFSRefSpec *inLaunchSpec, FSRef *outLaunchedRef)
{
    CFMutableArrayRef items;
    CFURLRef app = NULL, launched = NULL;
    OSStatus status;

    if (inLaunchSpec == NULL)
        return paramErr;
    items = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    for (ItemCount i = 0; i < inLaunchSpec->numDocs; i++) {
        CFURLRef url = copyURLForFSRef(&inLaunchSpec->itemRefs[i]);
        if (url != NULL) {
            CFArrayAppendValue(items, url);
            CFRelease(url);
        }
    }
    if (inLaunchSpec->appRef != NULL && (app = copyURLForFSRef(inLaunchSpec->appRef)) == NULL) {
        CFRelease(items);
        return kLSApplicationNotFoundErr;
    }
    status = openItems(items, app, inLaunchSpec->launchFlags, &launched);
    CFRelease(items);
    if (app)
        CFRelease(app);
    if (status == noErr && launched != NULL && outLaunchedRef != NULL && !fsRefForURL(launched, outLaunchedRef))
        status = kLSApplicationNotFoundErr;
    if (launched)
        CFRelease(launched);
    return status;
}

// opens each URL in the application that handles it, process serial numbers are not returned
OSStatus LSOpenURLsWithRole(CFArrayRef inURLs, LSRolesMask inRole, const void *inAEParam, const void *inAppParams,
                            void *outPSNs, CFIndex inMaxPSNCount)
{
    if (inURLs == NULL)
        return paramErr;
    return openItems(inURLs, NULL, 0, NULL);
}

typedef struct LSItemInfoRecord {
    UInt32 flags;
    OSType filetype;
    OSType creator;
    CFStringRef extension;
    CFStringRef iconFileName;
    CFStringRef kindID;
} LSItemInfoRecord;

enum {
    kLSItemInfoIsPlainFile = 1, kLSItemInfoIsPackage = 2, kLSItemInfoIsApplication = 4, kLSItemInfoIsContainer = 8,
    kLSItemInfoIsAliasFile = 16, kLSItemInfoIsSymlink = 32, kLSItemInfoIsInvisible = 64, kLSItemInfoIsNativeApp = 128,
};

// read from the file itself: type, whether it is a bundle or an application, a link, hidden. No type or creator codes
OSStatus LSCopyItemInfoForURL(CFURLRef inURL, UInt32 inWhichInfo, LSItemInfoRecord *outItemInfo)
{
    char path[1024];
    struct stat st;
    CFStringRef ext;

    if (inURL == NULL || outItemInfo == NULL)
        return paramErr;
    if (!CFURLGetFileSystemRepresentation(inURL, true, (UInt8 *)path, sizeof path))
        return paramErr;
    memset(outItemInfo, 0, sizeof *outItemInfo);
    if (lstat(path, &st) != 0)
        return -43;
    if (S_ISLNK(st.st_mode)) {
        outItemInfo->flags |= kLSItemInfoIsSymlink;
        if (stat(path, &st) != 0)
            return noErr;
    }
    ext = CFURLCopyPathExtension(inURL);
    if (S_ISDIR(st.st_mode)) {
        Boolean app = ext && CFStringCompare(ext, CFSTR("app"), kCFCompareCaseInsensitive) == kCFCompareEqualTo;
        Boolean pkg = app || (ext && CFStringGetLength(ext) > 0 && (CFStringCompare(ext, CFSTR("framework"), 1) == 0 ||
                                                                      CFStringCompare(ext, CFSTR("bundle"), 1) == 0 ||
                                                                      CFStringCompare(ext, CFSTR("plugin"), 1) == 0));
        outItemInfo->flags |= pkg ? kLSItemInfoIsPackage : kLSItemInfoIsContainer;
        if (app)
            outItemInfo->flags |= kLSItemInfoIsApplication | kLSItemInfoIsNativeApp;
    } else {
        outItemInfo->flags |= kLSItemInfoIsPlainFile;
        if (st.st_mode & S_IXUSR)
            outItemInfo->flags |= kLSItemInfoIsApplication;
    }
    {
        const char *base = strrchr(path, '/');
        if (base && base[1] == '.')
            outItemInfo->flags |= kLSItemInfoIsInvisible;
    }
    outItemInfo->extension = ext;
    return noErr;
}
