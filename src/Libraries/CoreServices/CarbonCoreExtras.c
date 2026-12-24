// CarbonCoreExtras.c - Gestalt, Memory Manager handles, the resource manager with no resource forks, date conversion,
// FSCopyObjectSync and the Multiprocessing Services locks
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Handles are a pointer to a pointer to bytes with the size kept in front of them, the way AEDescriptors.c
// makes them. There are no resource forks, so every resource file opens as not found.

#include <CoreFoundation/CoreFoundation.h>
#include <MacTypes.h>
#include <copyfile.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>

typedef char **Handle;
typedef SInt16 ResFileRefNum;
typedef struct FSRef { UInt8 hidden[80]; } FSRef;
typedef long Size;

extern OSStatus FSRefMakePath(const FSRef *ref, UInt8 *path, UInt32 maxPathSize);

enum {
    memFullErr = -108,
    resFNotFound = -193,
    resNotFound = -192,
    gestaltUndefSelectorErr = -5551,
    nilHandleErr = -109,
};

Fixed Long2Fix(SInt32 value)
{
    if (value > INT16_MAX) return INT32_MAX;
    if (value < INT16_MIN) return INT32_MIN;
    return value * 65536;
}

double Fix2X(Fixed value)
{
    return (double)value / 65536.0;
}

Handle NewHandle(Size byteCount)
{
    Handle h = malloc(sizeof(char *));
    char *p = malloc((byteCount > 0 ? byteCount : 0) + sizeof(size_t));
    size_t n = byteCount > 0 ? (size_t)byteCount : 0;

    if (h == NULL || p == NULL) {
        free(h);
        free(p);
        return NULL;
    }
    memcpy(p, &n, sizeof n);
    memset(p + sizeof n, 0, n);
    *h = p + sizeof n;
    return h;
}

Size GetHandleSize(Handle h)
{
    size_t n = 0;

    if (h == NULL || *h == NULL)
        return 0;
    memcpy(&n, *h - sizeof n, sizeof n);
    return (Size)n;
}

void SetHandleSize(Handle h, Size newSize)
{
    char *p;
    size_t n = newSize > 0 ? (size_t)newSize : 0;

    if (h == NULL || *h == NULL)
        return;
    p = realloc(*h - sizeof n, n + sizeof n);
    if (p == NULL)
        return;
    memcpy(p, &n, sizeof n);
    *h = p + sizeof n;
}

void DisposeHandle(Handle h)
{
    if (h == NULL)
        return;
    if (*h)
        free(*h - sizeof(size_t));
    free(h);
}

// memory never moves here, so locking changes nothing
void HLock(Handle h) { (void)h; }
void HUnlock(Handle h) { (void)h; }

// seconds since 1 January 1904 to CFAbsoluteTime, which counts from 2001
OSStatus UCConvertSecondsToCFAbsoluteTime(UInt32 seconds, CFAbsoluteTime *absoluteTime)
{
    if (absoluteTime == NULL)
        return -50;
    *absoluteTime = (CFAbsoluteTime)seconds - 3061152000.0;
    return noErr;
}

// system version 'sysv' and the architecture selectors, everything else is an undefined selector
OSErr Gestalt(OSType selector, SInt32 *response)
{
    if (response == NULL)
        return -50;
    switch (selector) {
    case 'sysv': *response = 0x1090; return noErr;   /* each digit tops out at 9, newer versions are in sys1 to sys3 */
    case 'sys1': *response = 26; return noErr;
    case 'sys2': *response = 5; return noErr;
    case 'sys3': *response = 0; return noErr;
    case 'sysa': *response = 10; return noErr;       /* gestaltIntel */
    }
    *response = 0;
    return gestaltUndefSelectorErr;
}

static pthread_key_t sResErrKey;
static pthread_once_t sResErrOnce = PTHREAD_ONCE_INIT;
static void makeKey(void) { pthread_key_create(&sResErrKey, NULL); }

static void setResError(OSErr e)
{
    pthread_once(&sResErrOnce, makeKey);
    pthread_setspecific(sResErrKey, (void *)(intptr_t)e);
}

OSErr ResError(void)
{
    pthread_once(&sResErrOnce, makeKey);
    return (OSErr)(intptr_t)pthread_getspecific(sResErrKey);
}

ResFileRefNum FSOpenResFile(const FSRef *ref, SInt8 permission)
{
    setResError(resFNotFound);
    return -1;
}

void CloseResFile(ResFileRefNum refNum) { setResError(noErr); }

Handle Get1Resource(OSType type, SInt16 id)
{
    setResError(resNotFound);
    return NULL;
}

void ReleaseResource(Handle h) { setResError(noErr); }

// copies a file or folder tree into destDir, under its own name or destName
OSStatus FSCopyObjectSync(const FSRef *source, const FSRef *destDir, CFStringRef destName, FSRef *target, OptionBits options)
{
    UInt8 src[1024], dir[1024], name[256];
    char dst[1400];
    const char *base;

    if (source == NULL || destDir == NULL)
        return -50;
    if (FSRefMakePath(source, src, sizeof src) != noErr || FSRefMakePath(destDir, dir, sizeof dir) != noErr)
        return -43;
    if (destName != NULL && CFStringGetCString(destName, (char *)name, sizeof name, kCFStringEncodingUTF8)) {
        base = (const char *)name;
    } else {
        base = strrchr((char *)src, '/');
        base = base ? base + 1 : (char *)src;
    }
    snprintf(dst, sizeof dst, "%s/%s", dir, base);
    if (copyfile((char *)src, dst, NULL, COPYFILE_ALL | COPYFILE_RECURSIVE) != 0)
        return -36;
    if (target) {
        extern OSStatus FSPathMakeRef(const UInt8 *path, FSRef *ref, Boolean *isDirectory);
        FSPathMakeRef((const UInt8 *)dst, target, NULL);
    }
    return noErr;
}

// the computer's name
CFStringRef CSCopyMachineName(void)
{
    char name[256];

    if (gethostname(name, sizeof name) != 0)
        return NULL;
    name[sizeof name - 1] = 0;
    return CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
}

// an alias file here is a symbolic link: the target replaces the reference, chains are followed when asked
OSErr FSResolveAliasFileWithMountFlags(FSRef *theRef, Boolean resolveAliasChains, Boolean *targetIsFolder, Boolean *wasAliased,
                                       unsigned long mountFlags)
{
    UInt8 path[1024];
    char real[1024];
    struct stat st;

    if (theRef == NULL || FSRefMakePath(theRef, path, sizeof path) != noErr)
        return -43;
    if (wasAliased)
        *wasAliased = false;
    if (lstat((char *)path, &st) == 0 && S_ISLNK(st.st_mode)) {
        char target[1024];
        ssize_t n = readlink((char *)path, target, sizeof target - 1);

        if (n > 0 && realpath((char *)path, real) != NULL) {
            extern OSStatus FSPathMakeRef(const UInt8 *path, FSRef *ref, Boolean *isDirectory);
            (void)resolveAliasChains;
            if (FSPathMakeRef((const UInt8 *)real, theRef, NULL) == noErr && wasAliased)
                *wasAliased = true;
        }
    }
    if (targetIsFolder) {
        FSRefMakePath(theRef, path, sizeof path);
        *targetIsFolder = stat((char *)path, &st) == 0 && S_ISDIR(st.st_mode);
    }
    return noErr;
}

// the file name, as shown
OSStatus LSCopyDisplayNameForRef(const FSRef *inRef, CFStringRef *outDisplayName)
{
    UInt8 path[1024];
    const char *base;

    if (inRef == NULL || outDisplayName == NULL || FSRefMakePath(inRef, path, sizeof path) != noErr)
        return -43;
    base = strrchr((char *)path, '/');
    *outDisplayName = CFStringCreateWithCString(NULL, base ? base + 1 : (char *)path, kCFStringEncodingUTF8);
    return noErr;
}

extern OSStatus LSCopyItemInfoForURL(CFURLRef inURL, UInt32 inWhichInfo, void *outItemInfo);

OSStatus LSCopyItemInfoForRef(const FSRef *inItemRef, UInt32 inWhichInfo, void *outItemInfo)
{
    UInt8 path[1024];
    CFURLRef url;
    OSStatus err;

    if (inItemRef == NULL || FSRefMakePath(inItemRef, path, sizeof path) != noErr)
        return -43;
    url = CFURLCreateFromFileSystemRepresentation(NULL, path, strlen((char *)path), false);
    err = LSCopyItemInfoForURL(url, inWhichInfo, outItemInfo);
    CFRelease(url);
    return err;
}

// FSCatalogInfo as the Mac lays it out, measured on a Mac by a probe program, see pd-fscatalog-layout-macos15.txt
#pragma pack(push, 2)
typedef struct { UInt16 highSeconds; UInt32 lowSeconds; UInt16 fraction; } FSUTCDate;
typedef struct { UInt32 userID, groupID; UInt8 reserved1, userAccess; UInt16 mode; void *fileSec; } FSPermission;
typedef struct {
    UInt16 nodeFlags;
    SInt16 volume;
    UInt32 parentDirID;
    UInt32 nodeID;
    UInt8 sharingFlags;
    UInt8 userPrivileges;
    UInt8 reserved1;
    UInt8 reserved2;
    FSUTCDate createDate, contentModDate, attributeModDate, accessDate, backupDate;
    FSPermission permissions;
    UInt8 finderInfo[16];
    UInt8 extFinderInfo[16];
    UInt64 dataLogicalSize, dataPhysicalSize, rsrcLogicalSize, rsrcPhysicalSize;
    UInt32 valence;
    UInt32 textEncodingHint;
} FSCatInfo;
#pragma pack(pop)
_Static_assert(sizeof(FSCatInfo) == 148 && offsetof(FSCatInfo, createDate) == 16 && offsetof(FSCatInfo, permissions) == 56 &&
               offsetof(FSCatInfo, finderInfo) == 76 && offsetof(FSCatInfo, dataLogicalSize) == 108 &&
               offsetof(FSCatInfo, valence) == 140 && offsetof(FSCatInfo, textEncodingHint) == 144, "FSCatalogInfo layout");

typedef struct { UInt16 length; UniChar unicode[255]; } FSUniStr255;

enum {
    kCatNodeFlags = 0x2, kCatVolume = 0x4, kCatParentDirID = 0x8, kCatNodeID = 0x10, kCatCreate = 0x20, kCatContentMod = 0x40,
    kCatAttrMod = 0x80, kCatAccess = 0x100, kCatBackup = 0x200, kCatPermissions = 0x400, kCatFinderInfo = 0x800,
    kCatExtFinderInfo = 0x1000, kCatValence = 0x2000, kCatDataSizes = 0x4000, kCatRsrcSizes = 0x8000,
    kCatSharingFlags = 0x10000, kCatUserPrivs = 0x20000, kCatTextEncoding = 0x1,
    kNodeIsDirectory = 0x10,
};

// seconds since 1904 split into the three fields of a UTC date, the fraction in 65536ths of a second
static FSUTCDate utcDate(struct timespec t)
{
    UInt64 s = (UInt64)t.tv_sec + 2082844800ULL;
    FSUTCDate d = { (UInt16)(s >> 32), (UInt32)s, (UInt16)((UInt64)t.tv_nsec * 65536 / 1000000000ULL) };
    return d;
}

// Values come from the file's own metadata. Node and parent ids are inode numbers, the Mac numbers its catalog nodes
// with ids of its own. There are no resource forks, finder info or sharing flags.
OSErr FSGetCatalogInfo(const FSRef *ref, UInt32 whichInfo, void *catalogInfo, FSUniStr255 *outName, void *fsSpec, FSRef *parentRef)
{
    UInt8 path[1024];
    struct stat st, pst;
    char dir[1024];
    const char *base;

    if (ref == NULL || FSRefMakePath(ref, path, sizeof path) != noErr || stat((char *)path, &st) != 0)
        return -43;
    base = strrchr((char *)path, '/');
    snprintf(dir, sizeof dir, "%.*s", base && base != (char *)path ? (int)(base - (char *)path) : 1, base && base != (char *)path ? (char *)path : "/");
    base = base ? base + 1 : (char *)path;
    if (stat(dir, &pst) != 0)
        pst = st;
    if (catalogInfo) {
        FSCatInfo *i = catalogInfo;

        memset(i, 0, sizeof *i);
        i->nodeFlags = S_ISDIR(st.st_mode) ? kNodeIsDirectory : 0;
        i->volume = -100;
        i->parentDirID = (UInt32)pst.st_ino;
        i->nodeID = (UInt32)st.st_ino;
        i->userPrivileges = 0x80 | (access((char *)path, W_OK) == 0 ? 0 : 0x04);
        i->createDate = utcDate(st.st_birthtimespec);
        i->contentModDate = utcDate(st.st_mtimespec);
        i->attributeModDate = utcDate(st.st_ctimespec);
        i->accessDate = utcDate(st.st_atimespec);
        i->backupDate = (FSUTCDate){ 0, 0, 0 };
        i->permissions.userID = st.st_uid;
        i->permissions.groupID = st.st_gid;
        i->permissions.mode = (UInt16)st.st_mode;
        if (!S_ISDIR(st.st_mode)) {
            i->dataLogicalSize = (UInt64)st.st_size;
            i->dataPhysicalSize = (UInt64)st.st_blocks * 512;
        } else {
            DIR *d = opendir((char *)path);
            struct dirent *e;

            while (d && (e = readdir(d)))
                i->valence += strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
            if (d)
                closedir(d);
        }
        i->textEncodingHint = 126;
        (void)whichInfo;
    }
    if (outName) {
        CFStringRef s = CFStringCreateWithCString(NULL, base, kCFStringEncodingUTF8);
        CFIndex n = s ? CFStringGetLength(s) : 0;

        if (n > 255)
            n = 255;
        if (s)
            CFStringGetCharacters(s, CFRangeMake(0, n), outName->unicode);
        outName->length = (UInt16)n;
        if (s)
            CFRelease(s);
    }
    if (fsSpec)
        memset(fsSpec, 0, 70);
    if (parentRef) {
        extern OSStatus FSPathMakeRef(const UInt8 *path, FSRef *ref, Boolean *isDirectory);
        FSPathMakeRef((const UInt8 *)dir, parentRef, NULL);
    }
    return noErr;
}

// fp.h keeps pi as data, Grapher reads it
const double pi = 3.14159265358979323846264338327950288;

// DriverSynchronization: store newValue where oldValue still is, true when it was
Boolean CompareAndSwap(UInt32 oldValue, UInt32 newValue, UInt32 *address)
{
    return __atomic_compare_exchange_n(address, &oldValue, newValue, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

// Multiprocessing Services semaphores and critical regions on pthreads. A Duration is milliseconds when positive,
// microseconds when negative, 0 for no wait and kDurationForever to wait until signalled
enum {
    paramErr = -50,
    kMPTimeoutErr = -29296,
    kMPInsufficientResourcesErr = -29298,
    kMPInvalidIDErr = -29299,
};
#define PD_MP_FOREVER 0x7FFFFFFF

struct pd_mp_sync {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    UInt32 count, max; // a semaphore's value and limit
    pthread_t owner;   // a critical region's holder, entered depth times
    UInt32 depth;
};

static struct pd_mp_sync *mpNew(UInt32 count, UInt32 max)
{
    struct pd_mp_sync *s = calloc(1, sizeof(*s));

    if (s == NULL)
        return NULL;
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cond, NULL);
    s->count = count;
    s->max = max;
    return s;
}

static void mpFree(struct pd_mp_sync *s)
{
    pthread_cond_destroy(&s->cond);
    pthread_mutex_destroy(&s->lock);
    free(s);
}

// waits on s->cond, s->lock held, until ready says so or the duration is over
static OSStatus mpWait(struct pd_mp_sync *s, SInt32 timeout, Boolean (*ready)(struct pd_mp_sync *))
{
    struct timespec until;

    if (timeout != PD_MP_FOREVER && timeout != 0) {
        uint64_t ns = timeout > 0 ? (uint64_t)timeout * 1000000ull : (uint64_t)-(int64_t)timeout * 1000ull;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += (time_t)(ns / 1000000000ull);
        until.tv_nsec += (long)(ns % 1000000000ull);
        if (until.tv_nsec >= 1000000000L) {
            until.tv_sec++;
            until.tv_nsec -= 1000000000L;
        }
    }
    while (!ready(s)) {
        if (timeout == 0)
            return kMPTimeoutErr;
        if (timeout == PD_MP_FOREVER)
            pthread_cond_wait(&s->cond, &s->lock);
        else if (pthread_cond_timedwait(&s->cond, &s->lock, &until) != 0 && !ready(s))
            return kMPTimeoutErr;
    }
    return noErr;
}

OSStatus MPCreateSemaphore(UInt32 maximumValue, UInt32 initialValue, void **semaphore)
{
    if (semaphore == NULL || initialValue > maximumValue)
        return paramErr;
    *semaphore = mpNew(initialValue, maximumValue);
    return *semaphore ? noErr : kMPInsufficientResourcesErr;
}

OSStatus MPDeleteSemaphore(void *semaphore)
{
    if (semaphore == NULL)
        return kMPInvalidIDErr;
    mpFree(semaphore);
    return noErr;
}

OSStatus MPSignalSemaphore(void *semaphore)
{
    struct pd_mp_sync *s = semaphore;
    OSStatus r = noErr;

    if (s == NULL)
        return kMPInvalidIDErr;
    pthread_mutex_lock(&s->lock);
    if (s->count < s->max) {
        s->count++;
        pthread_cond_signal(&s->cond);
    } else
        r = kMPInsufficientResourcesErr;
    pthread_mutex_unlock(&s->lock);
    return r;
}

static Boolean mpPositive(struct pd_mp_sync *s)
{
    return s->count > 0;
}

OSStatus MPWaitOnSemaphore(void *semaphore, SInt32 timeout)
{
    struct pd_mp_sync *s = semaphore;

    if (s == NULL)
        return kMPInvalidIDErr;
    pthread_mutex_lock(&s->lock);
    OSStatus r = mpWait(s, timeout, mpPositive);
    if (r == noErr)
        s->count--;
    pthread_mutex_unlock(&s->lock);
    return r;
}

OSStatus MPCreateCriticalRegion(void **criticalRegion)
{
    if (criticalRegion == NULL)
        return paramErr;
    *criticalRegion = mpNew(0, 0);
    return *criticalRegion ? noErr : kMPInsufficientResourcesErr;
}

OSStatus MPDeleteCriticalRegion(void *criticalRegion)
{
    if (criticalRegion == NULL)
        return kMPInvalidIDErr;
    mpFree(criticalRegion);
    return noErr;
}

static Boolean mpFree_or_ours(struct pd_mp_sync *s)
{
    return s->depth == 0 || pthread_equal(s->owner, pthread_self());
}

// a region its holder may enter again, it is free once exited as often as entered
OSStatus MPEnterCriticalRegion(void *criticalRegion, SInt32 timeout)
{
    struct pd_mp_sync *s = criticalRegion;

    if (s == NULL)
        return kMPInvalidIDErr;
    pthread_mutex_lock(&s->lock);
    OSStatus r = mpWait(s, timeout, mpFree_or_ours);
    if (r == noErr) {
        s->owner = pthread_self();
        s->depth++;
    }
    pthread_mutex_unlock(&s->lock);
    return r;
}

OSStatus MPExitCriticalRegion(void *criticalRegion)
{
    struct pd_mp_sync *s = criticalRegion;
    OSStatus r = noErr;

    if (s == NULL)
        return kMPInvalidIDErr;
    pthread_mutex_lock(&s->lock);
    if (s->depth == 0 || !pthread_equal(s->owner, pthread_self()))
        r = kMPInvalidIDErr;
    else if (--s->depth == 0)
        pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return r;
}

// the mark Time Machine reads, kept as an attribute of the file. byPath asks for a list of paths, which nothing reads here
#define kBackupExcludeAttr "com.apple.metadata:com_apple_backup_excludeItem"
enum { kPDIOErr = -36 }; // ioErr

OSStatus CSBackupSetItemExcluded(CFURLRef item, Boolean exclude, Boolean excludeByPath)
{
    char path[PATH_MAX];

    if (item == NULL || !CFURLGetFileSystemRepresentation(item, true, (UInt8 *)path, sizeof(path)))
        return paramErr;
    if (!exclude)
        return removexattr(path, kBackupExcludeAttr, 0) == 0 || errno == ENOATTR ? noErr : kPDIOErr;
    CFDataRef value = CFPropertyListCreateData(NULL, CFSTR("com.apple.backupd"), kCFPropertyListBinaryFormat_v1_0, 0, NULL);
    if (value == NULL)
        return memFullErr;
    int failed = setxattr(path, kBackupExcludeAttr, CFDataGetBytePtr(value), (size_t)CFDataGetLength(value), 0, 0);
    CFRelease(value);
    return failed ? kPDIOErr : noErr;
}

Boolean CSBackupIsItemExcluded(CFURLRef item, Boolean *excludeByPath)
{
    char path[PATH_MAX];

    if (excludeByPath)
        *excludeByPath = false;
    if (item == NULL || !CFURLGetFileSystemRepresentation(item, true, (UInt8 *)path, sizeof(path)))
        return false;
    return getxattr(path, kBackupExcludeAttr, NULL, 0, 0, 0) >= 0;
}
