// SharedFileList.c - LSSharedFileList over preferences, and the MDItem handle
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0

// one array per list in com.apple.LSSharedFileList, and the MDItem handle Spotlight callers create
// session login items are stored for a session launcher, nothing on PureDarwin starts them yet
#include <CoreServices/SharedFileList.h>
#include <CoreServices/UTType.h>
#include <dispatch/dispatch.h>
#include <dirent.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const CFStringRef kLSSharedFileListSessionLoginItems = CFSTR("com.apple.LSSharedFileList.SessionLoginItems");
const CFStringRef kLSSharedFileListGlobalLoginItems = CFSTR("com.apple.LSSharedFileList.GlobalLoginItems");
const CFStringRef kLSSharedFileListRecentApplicationItems = CFSTR("com.apple.LSSharedFileList.RecentApplications");
const CFStringRef kLSSharedFileListRecentDocumentItems = CFSTR("com.apple.LSSharedFileList.RecentDocuments");
const CFStringRef kLSSharedFileListFavoriteItems = CFSTR("com.apple.LSSharedFileList.FavoriteItems");

const CFStringRef kMDItemWhereFroms = CFSTR("kMDItemWhereFroms");
const CFStringRef kMDItemPath = CFSTR("kMDItemPath");
const CFStringRef kMDItemTextContent = CFSTR("kMDItemTextContent");
const CFStringRef kMDItemDisplayName = CFSTR("kMDItemDisplayName");

// insertion positions, compared by address only
static struct __LSSharedFileListItem { int tag; } sLast = { 1 }, sBeforeFirst = { 2 };
LSSharedFileListItemRef kLSSharedFileListItemLast = (LSSharedFileListItemRef)&sLast;
LSSharedFileListItemRef kLSSharedFileListItemBeforeFirst = (LSSharedFileListItemRef)&sBeforeFirst;

#define kPrefsDomain CFSTR("com.apple.LSSharedFileList")

static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;

// a list is a dictionary holding its name and its items, an item a dictionary with URL and Name
static CFMutableArrayRef itemsOf(LSSharedFileListRef list)
{
    return (CFMutableArrayRef)CFDictionaryGetValue((CFDictionaryRef)list, CFSTR("items"));
}

static void save(LSSharedFileListRef list)
{
    CFStringRef name = CFDictionaryGetValue((CFDictionaryRef)list, CFSTR("name"));
    CFMutableArrayRef items = itemsOf(list);
    CFMutableArrayRef stored = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);

    for (CFIndex i = 0; i < CFArrayGetCount(items); i++) {
        CFDictionaryRef item = CFArrayGetValueAtIndex(items, i);
        CFURLRef url = CFDictionaryGetValue(item, CFSTR("URL"));
        CFMutableDictionaryRef entry = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                                 &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(entry, CFSTR("URL"), CFURLGetString(url));
        CFStringRef display = CFDictionaryGetValue(item, CFSTR("Name"));
        if (display)
            CFDictionarySetValue(entry, CFSTR("Name"), display);
        CFArrayAppendValue(stored, entry);
        CFRelease(entry);
    }
    CFPreferencesSetAppValue(name, stored, kPrefsDomain);
    CFPreferencesAppSynchronize(kPrefsDomain);
    CFRelease(stored);
}

static CFDictionaryRef createItem(CFURLRef url, CFStringRef displayName)
{
    CFMutableDictionaryRef item = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                            &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(item, CFSTR("URL"), url);
    if (displayName)
        CFDictionarySetValue(item, CFSTR("Name"), displayName);
    return item;
}

LSSharedFileListRef LSSharedFileListCreate(CFAllocatorRef inAllocator, CFStringRef inListType, CFTypeRef listOptions)
{
    (void)listOptions;
    if (inListType == NULL)
        return NULL;

    CFMutableDictionaryRef list = CFDictionaryCreateMutable(inAllocator, 0, &kCFTypeDictionaryKeyCallBacks,
                                                            &kCFTypeDictionaryValueCallBacks);
    CFMutableArrayRef items = CFArrayCreateMutable(inAllocator, 0, &kCFTypeArrayCallBacks);
    CFDictionarySetValue(list, CFSTR("name"), inListType);
    CFDictionarySetValue(list, CFSTR("items"), items);
    CFRelease(items);

    pthread_mutex_lock(&sLock);
    CFPreferencesAppSynchronize(kPrefsDomain);
    CFPropertyListRef stored = CFPreferencesCopyAppValue(inListType, kPrefsDomain);
    if (stored != NULL && CFGetTypeID(stored) == CFArrayGetTypeID()) {
        for (CFIndex i = 0; i < CFArrayGetCount(stored); i++) {
            CFDictionaryRef entry = CFArrayGetValueAtIndex(stored, i);
            CFStringRef string = CFGetTypeID(entry) == CFDictionaryGetTypeID() ? CFDictionaryGetValue(entry, CFSTR("URL")) : NULL;
            CFURLRef url = string && CFGetTypeID(string) == CFStringGetTypeID() ? CFURLCreateWithString(NULL, string, NULL) : NULL;
            if (url == NULL)
                continue;
            CFDictionaryRef item = createItem(url, CFDictionaryGetValue(entry, CFSTR("Name")));
            CFArrayAppendValue(items, item);
            CFRelease(item);
            CFRelease(url);
        }
    }
    if (stored)
        CFRelease(stored);
    pthread_mutex_unlock(&sLock);
    return (LSSharedFileListRef)list;
}

CFArrayRef LSSharedFileListCopySnapshot(LSSharedFileListRef inList, UInt32 *outSnapshotSeed)
{
    if (inList == NULL)
        return NULL;
    pthread_mutex_lock(&sLock);
    CFArrayRef snapshot = CFArrayCreateCopy(kCFAllocatorDefault, itemsOf(inList));
    if (outSnapshotSeed)
        *outSnapshotSeed = (UInt32)CFArrayGetCount(snapshot);
    pthread_mutex_unlock(&sLock);
    return snapshot;
}

LSSharedFileListItemRef LSSharedFileListInsertItemURL(LSSharedFileListRef inList, LSSharedFileListItemRef insertAfterThisItem,
                                                      CFStringRef inDisplayName, IconRef inIconRef, CFURLRef inURL,
                                                      CFDictionaryRef inPropertiesToSet, CFArrayRef inPropertiesToClear)
{
    (void)inIconRef;
    (void)inPropertiesToSet;
    (void)inPropertiesToClear;
    if (inList == NULL || inURL == NULL)
        return NULL;

    pthread_mutex_lock(&sLock);
    CFMutableArrayRef items = itemsOf(inList);
    // an existing entry for the same URL moves rather than appearing twice
    for (CFIndex i = CFArrayGetCount(items) - 1; i >= 0; i--) {
        if (CFEqual(CFDictionaryGetValue(CFArrayGetValueAtIndex(items, i), CFSTR("URL")), inURL))
            CFArrayRemoveValueAtIndex(items, i);
    }
    CFDictionaryRef item = createItem(inURL, inDisplayName);
    CFIndex at = CFArrayGetCount(items);
    if (insertAfterThisItem == kLSSharedFileListItemBeforeFirst) {
        at = 0;
    } else if (insertAfterThisItem != kLSSharedFileListItemLast && insertAfterThisItem != NULL) {
        CFIndex found = CFArrayGetFirstIndexOfValue(items, CFRangeMake(0, CFArrayGetCount(items)), insertAfterThisItem);
        if (found != kCFNotFound)
            at = found + 1;
    }
    CFArrayInsertValueAtIndex(items, at, item);
    save(inList);
    pthread_mutex_unlock(&sLock);
    // the list keeps the item alive, the caller owns a reference as with Apple's
    return (LSSharedFileListItemRef)item;
}

LSSharedFileListItemRef LSSharedFileListInsertItemFSRef(LSSharedFileListRef inList, LSSharedFileListItemRef insertAfterThisItem,
                                                        CFStringRef inDisplayName, IconRef inIconRef, const FSRef *inFSRef,
                                                        CFDictionaryRef inPropertiesToSet, CFArrayRef inPropertiesToClear)
{
    if (inList == NULL || inFSRef == NULL)
        return NULL;
    CFURLRef url = CFURLCreateFromFSRef(NULL, inFSRef);
    if (url == NULL)
        return NULL;
    LSSharedFileListItemRef item = LSSharedFileListInsertItemURL(inList, insertAfterThisItem, inDisplayName, inIconRef, url,
                                                                 inPropertiesToSet, inPropertiesToClear);
    CFRelease(url);
    return item;
}

OSStatus LSSharedFileListItemRemove(LSSharedFileListRef inList, LSSharedFileListItemRef inItem)
{
    if (inList == NULL || inItem == NULL)
        return paramErr;
    pthread_mutex_lock(&sLock);
    CFMutableArrayRef items = itemsOf(inList);
    CFURLRef url = CFDictionaryGetValue((CFDictionaryRef)inItem, CFSTR("URL"));
    Boolean removed = false;
    for (CFIndex i = CFArrayGetCount(items) - 1; i >= 0; i--) {
        CFDictionaryRef item = CFArrayGetValueAtIndex(items, i);
        if (item == (CFDictionaryRef)inItem || (url && CFEqual(CFDictionaryGetValue(item, CFSTR("URL")), url))) {
            CFArrayRemoveValueAtIndex(items, i);
            removed = true;
        }
    }
    if (removed)
        save(inList);
    pthread_mutex_unlock(&sLock);
    return removed ? noErr : fnfErr;
}

CFURLRef LSSharedFileListItemCopyResolvedURL(LSSharedFileListItemRef inItem, LSSharedFileListResolutionFlags inFlags,
                                             CFErrorRef *outError)
{
    (void)inFlags;
    CFURLRef url = inItem ? CFDictionaryGetValue((CFDictionaryRef)inItem, CFSTR("URL")) : NULL;

    if (url == NULL) {
        if (outError)
            *outError = CFErrorCreate(kCFAllocatorDefault, kCFErrorDomainOSStatus, fnfErr, NULL);
        return NULL;
    }
    return CFRetain(url);
}

OSStatus LSSharedFileListItemResolve(LSSharedFileListItemRef inItem, LSSharedFileListResolutionFlags inFlags,
                                      CFURLRef *outURL, FSRef *outRef)
{
    if (outURL)
        *outURL = NULL;
    CFURLRef url = LSSharedFileListItemCopyResolvedURL(inItem, inFlags, NULL);
    if (url == NULL)
        return fnfErr;
    if (outRef && !CFURLGetFSRef(url, outRef)) {
        CFRelease(url);
        return fnfErr;
    }
    if (outURL)
        *outURL = url;
    else
        CFRelease(url);
    return noErr;
}

CFStringRef LSSharedFileListItemCopyDisplayName(LSSharedFileListItemRef inItem)
{
    CFStringRef name = inItem ? CFDictionaryGetValue((CFDictionaryRef)inItem, CFSTR("Name")) : NULL;
    CFURLRef url = inItem ? CFDictionaryGetValue((CFDictionaryRef)inItem, CFSTR("URL")) : NULL;

    if (name)
        return CFRetain(name);
    return url ? CFURLCopyLastPathComponent(url) : NULL;
}

// a metadata item for a path: the file system's attributes, read once when the item is made. There is no
// Spotlight index, so the attributes a content importer would add are absent
const CFStringRef kMDItemFSName = CFSTR("kMDItemFSName");
const CFStringRef kMDItemFSSize = CFSTR("kMDItemFSSize");
const CFStringRef kMDItemFSCreationDate = CFSTR("kMDItemFSCreationDate");
const CFStringRef kMDItemFSContentChangeDate = CFSTR("kMDItemFSContentChangeDate");
const CFStringRef kMDItemFSOwnerUserID = CFSTR("kMDItemFSOwnerUserID");
const CFStringRef kMDItemFSOwnerGroupID = CFSTR("kMDItemFSOwnerGroupID");
const CFStringRef kMDItemFSNodeCount = CFSTR("kMDItemFSNodeCount");
const CFStringRef kMDItemFSInvisible = CFSTR("kMDItemFSInvisible");
const CFStringRef kMDItemContentCreationDate = CFSTR("kMDItemContentCreationDate");
const CFStringRef kMDItemContentModificationDate = CFSTR("kMDItemContentModificationDate");
const CFStringRef kMDItemContentType = CFSTR("kMDItemContentType");
const CFStringRef kMDItemLogicalSize = CFSTR("kMDItemLogicalSize");
const CFStringRef kMDItemPhysicalSize = CFSTR("kMDItemPhysicalSize");
const CFStringRef kMDItemLastUsedDate = CFSTR("kMDItemLastUsedDate");

typedef struct __MDQuery *MDQueryRef;
enum {
    kMDQuerySynchronous = 1,
    kMDQueryWantsUpdates = 4,
};
const CFStringRef kMDQueryDidFinishNotification = CFSTR("kMDQueryDidFinishNotification");
const CFStringRef kMDQueryDidUpdateNotification = CFSTR("kMDQueryDidUpdateNotification");
const CFStringRef kMDQueryUpdateAddedItems = CFSTR("kMDQueryUpdateAddedItems");
const CFStringRef kMDQueryUpdateChangedItems = CFSTR("kMDQueryUpdateChangedItems");
const CFStringRef kMDQueryUpdateRemovedItems = CFSTR("kMDQueryUpdateRemovedItems");

static void setNumber(CFMutableDictionaryRef d, CFStringRef key, CFNumberType type, const void *v)
{
    CFNumberRef n = CFNumberCreate(NULL, type, v);
    CFDictionarySetValue(d, key, n);
    CFRelease(n);
}

static void setDate(CFMutableDictionaryRef d, CFStringRef key, struct timespec ts)
{
    CFDateRef date = CFDateCreate(NULL, (CFAbsoluteTime)ts.tv_sec - kCFAbsoluteTimeIntervalSince1970 + ts.tv_nsec / 1e9);
    CFDictionarySetValue(d, key, date);
    CFRelease(date);
}

MDItemRef MDItemCreate(CFAllocatorRef allocator, CFStringRef path)
{
    char cpath[PATH_MAX];
    struct stat st;

    if (path == NULL || !CFStringGetFileSystemRepresentation(path, cpath, sizeof(cpath)) || lstat(cpath, &st) != 0)
        return NULL;
    CFMutableDictionaryRef item = CFDictionaryCreateMutable(allocator, 0, &kCFTypeDictionaryKeyCallBacks,
                                                            &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(item, kMDItemPath, path);
    const char *base = strrchr(cpath, '/');
    base = base && base[1] ? base + 1 : cpath;
    CFStringRef name = CFStringCreateWithFileSystemRepresentation(NULL, base);
    if (name) {
        CFDictionarySetValue(item, kMDItemFSName, name);
        CFDictionarySetValue(item, kMDItemDisplayName, name);
        CFDictionarySetValue(item, kMDItemFSInvisible, base[0] == '.' ? kCFBooleanTrue : kCFBooleanFalse);
        CFRelease(name);
    }
    long long size = st.st_size, physical = (long long)st.st_blocks * 512;
    int uid = (int)st.st_uid, gid = (int)st.st_gid;
    setNumber(item, kMDItemFSOwnerUserID, kCFNumberIntType, &uid);
    setNumber(item, kMDItemFSOwnerGroupID, kCFNumberIntType, &gid);
    setDate(item, kMDItemFSContentChangeDate, st.st_mtimespec);
    setDate(item, kMDItemContentModificationDate, st.st_mtimespec);
    setDate(item, kMDItemFSCreationDate, st.st_birthtimespec);
    setDate(item, kMDItemContentCreationDate, st.st_birthtimespec);
    if (S_ISDIR(st.st_mode)) {
        DIR *dir = opendir(cpath);
        int count = 0;
        struct dirent *e;
        while (dir && (e = readdir(dir)))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
                count++;
        if (dir)
            closedir(dir);
        setNumber(item, kMDItemFSNodeCount, kCFNumberIntType, &count);
        CFDictionarySetValue(item, kMDItemContentType, CFSTR("public.folder"));
    } else {
        setNumber(item, kMDItemFSSize, kCFNumberLongLongType, &size);
        setNumber(item, kMDItemLogicalSize, kCFNumberLongLongType, &size);
        setNumber(item, kMDItemPhysicalSize, kCFNumberLongLongType, &physical);
        const char *dot = strrchr(base, '.');
        CFStringRef ext = dot && dot != base ? CFStringCreateWithCString(NULL, dot + 1, kCFStringEncodingUTF8) : NULL;
        CFStringRef uti = ext ? UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, ext, NULL) : NULL;
        CFDictionarySetValue(item, kMDItemContentType, uti ? uti : CFSTR("public.data"));
        if (uti)
            CFRelease(uti);
        if (ext)
            CFRelease(ext);
    }
    return (MDItemRef)item;
}

CFArrayRef MDItemCopyAttributeNames(MDItemRef item)
{
    if (item == NULL)
        return NULL;
    CFIndex n = CFDictionaryGetCount((CFDictionaryRef)item);
    const void **keys = malloc(sizeof(void *) * (n ? n : 1));
    CFDictionaryGetKeysAndValues((CFDictionaryRef)item, keys, NULL);
    CFArrayRef names = CFArrayCreate(NULL, keys, n, &kCFTypeArrayCallBacks);
    free(keys);
    return names;
}

CFDictionaryRef MDItemCopyAttributes(MDItemRef item, CFArrayRef names)
{
    if (item == NULL || names == NULL)
        return NULL;
    CFMutableDictionaryRef out = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
                                                           &kCFTypeDictionaryValueCallBacks);
    for (CFIndex i = 0; i < CFArrayGetCount(names); i++) {
        CFStringRef name = CFArrayGetValueAtIndex(names, i);
        CFTypeRef value = MDItemCopyAttribute(item, name);
        if (value) {
            CFDictionarySetValue(out, name, value);
            CFRelease(value);
        }
    }
    return out;
}

CFTypeRef MDItemCopyAttribute(MDItemRef item, CFStringRef name)
{
    CFTypeRef value = item && name ? CFDictionaryGetValue((CFDictionaryRef)item, name) : NULL;

    if (value == NULL && name && CFEqual(name, kMDItemDisplayName)) {
        CFStringRef path = CFDictionaryGetValue((CFDictionaryRef)item, kMDItemPath);
        CFURLRef url = path ? CFURLCreateWithFileSystemPath(NULL, path, kCFURLPOSIXPathStyle, false) : NULL;
        if (url) {
            value = CFURLCopyLastPathComponent(url);
            CFRelease(url);
            return value;
        }
    }
    return value ? CFRetain(value) : NULL;
}

MDItemRef MDItemCreateWithURL(CFAllocatorRef allocator, CFURLRef url)
{
    if (url == NULL)
        return NULL;
    CFStringRef path = CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
    if (path == NULL)
        return NULL;
    MDItemRef item = MDItemCreate(allocator, path);
    CFRelease(path);
    return item;
}

static void mdQueryFinishAsync(void *ctx)
{
    CFMutableDictionaryRef d = (CFMutableDictionaryRef)ctx;
    if (CFDictionaryGetValue(d, CFSTR("stopped")) == NULL)
        CFNotificationCenterPostNotification(CFNotificationCenterGetLocalCenter(),
                                             kMDQueryDidFinishNotification, d, NULL, true);
    CFRelease(d);
}

MDQueryRef MDQueryCreate(CFAllocatorRef allocator, CFStringRef queryString, CFArrayRef valueListAttrs, CFArrayRef sortingAttrs)
{
    (void)valueListAttrs;
    (void)sortingAttrs;
    if (queryString == NULL)
        return NULL;
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(allocator, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    if (d)
        CFDictionarySetValue(d, CFSTR("query"), queryString);
    return (MDQueryRef)d;
}

void MDQuerySetDispatchQueue(MDQueryRef query, void *queue)
{
    if (query == NULL)
        return;
    CFMutableDictionaryRef d = (CFMutableDictionaryRef)query;
    if (queue == NULL) {
        CFDictionaryRemoveValue(d, CFSTR("queue"));
        return;
    }
    int64_t addr = (int64_t)(uintptr_t)queue;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt64Type, &addr);
    if (n) {
        CFDictionarySetValue(d, CFSTR("queue"), n);
        CFRelease(n);
    }
}

Boolean MDQueryExecute(MDQueryRef query, CFOptionFlags optionFlags)
{
    if (query == NULL)
        return false;
    CFMutableDictionaryRef d = (CFMutableDictionaryRef)query;
    CFDictionaryRemoveValue(d, CFSTR("stopped"));
    if (optionFlags & kMDQuerySynchronous) {
        CFNotificationCenterPostNotification(CFNotificationCenterGetLocalCenter(),
                                             kMDQueryDidFinishNotification, d, NULL, true);
        return true;
    }
    dispatch_queue_t q = dispatch_get_main_queue();
    CFNumberRef n = CFDictionaryGetValue(d, CFSTR("queue"));
    int64_t addr = 0;
    if (n && CFNumberGetValue(n, kCFNumberSInt64Type, &addr) && addr != 0)
        q = (dispatch_queue_t)(uintptr_t)addr;
    CFRetain(d);
    dispatch_async_f(q, d, mdQueryFinishAsync);
    return true;
}

void MDQueryStop(MDQueryRef query)
{
    if (query)
        CFDictionarySetValue((CFMutableDictionaryRef)query, CFSTR("stopped"), kCFBooleanTrue);
}

void MDQueryDisableUpdates(MDQueryRef query) { (void)query; }
void MDQueryEnableUpdates(MDQueryRef query) { (void)query; }
CFIndex MDQueryGetResultCount(MDQueryRef query) { (void)query; return 0; }
const void *MDQueryGetResultAtIndex(MDQueryRef query, CFIndex idx) { (void)query; (void)idx; return NULL; }
void *MDQueryGetAttributeValueOfResultAtIndex(MDQueryRef query, CFStringRef name, CFIndex idx)
{
    (void)query; (void)name; (void)idx;
    return NULL;
}

// there is no system icon catalog to look types up in, callers draw their own icon instead
OSErr GetIconRef(SInt16 vRefNum, OSType creator, OSType iconType, IconRef *theIconRef)
{
    if (theIconRef == NULL) return paramErr;
    *theIconRef = NULL;
    return noSuchIconErr;
}

OSErr ReleaseIconRef(IconRef theIconRef)
{
    return theIconRef ? noErr : invalidIconRefErr;
}
