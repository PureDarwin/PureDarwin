// FileManager.c - the Carbon File Manager pieces still in use
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0

// FSRef as a volume and file id, FSFindFolder over the standard domain folders
// an FSRef is {'PDFR', reserved, fsid, ino} as CFURLGetFSRef shares, paths come back through fsgetpath(2)
#include <CoreServices/FileManager.h>
#include <CoreFoundation/CFURL.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <pthread.h>
#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define PD_FSREF_MAGIC 0x50444652u // 'PDFR'

struct pd_fsref {
    uint32_t magic;
    uint32_t reserved;
    fsid_t fsid;
    uint64_t ino;
};

// the volume part compared between refs, fsid's first word is the device number
#define DEV(p) ((uint32_t)(p)->fsid.val[0])

// paths this process has turned into FSRefs, for objects fsgetpath can't name
struct cached {
    uint32_t dev;
    uint64_t ino;
    char *path;
    struct cached *next;
};

static pthread_mutex_t sCacheLock = PTHREAD_MUTEX_INITIALIZER;
static struct cached *sCache;

static void rememberPath(uint32_t dev, uint64_t ino, const char *path)
{
    pthread_mutex_lock(&sCacheLock);
    for (struct cached *c = sCache; c != NULL; c = c->next) {
        if (c->dev == dev && c->ino == ino) {
            if (strcmp(c->path, path) != 0) {
                char *copy = strdup(path);
                if (copy != NULL) {
                    free(c->path);
                    c->path = copy;
                }
            }
            pthread_mutex_unlock(&sCacheLock);
            return;
        }
    }
    struct cached *c = calloc(1, sizeof(*c));
    if (c != NULL && (c->path = strdup(path)) != NULL) {
        c->dev = dev;
        c->ino = ino;
        c->next = sCache;
        sCache = c;
    } else {
        free(c);
    }
    pthread_mutex_unlock(&sCacheLock);
}

static int cachedPath(uint32_t dev, uint64_t ino, char *out, size_t size)
{
    int found = 0;

    pthread_mutex_lock(&sCacheLock);
    for (struct cached *c = sCache; c != NULL; c = c->next) {
        if (c->dev == dev && c->ino == ino) {
            found = strlcpy(out, c->path, size) < size;
            break;
        }
    }
    pthread_mutex_unlock(&sCacheLock);
    return found;
}

// the store layout reaches the system's files through links into /nix/store, so a real path names the store.
// Name the file by its path without the store entry when that path still reaches the same file
static void storeLogicalPath(char *path)
{
    struct stat a, b;
    const char *rest;

    if (strncmp(path, "/nix/store/", 11) != 0 || (rest = strchr(path + 11, '/')) == NULL)
        return;
    if (stat(path, &a) == 0 && stat(rest, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino)
        memmove(path, rest, strlen(rest) + 1);
}

OSStatus FSPathMakeRefWithOptions(const UInt8 *path, OptionBits options, FSRef *ref, Boolean *isDirectory)
{
    struct stat st;
    char resolved[PATH_MAX];

    if (path == NULL || ref == NULL)
        return paramErr;
    int r = (options & kFSPathMakeRefDoNotFollowLeafSymlink) ? lstat((const char *)path, &st) : stat((const char *)path, &st);
    if (r != 0)
        return errno == ENOENT || errno == ENOTDIR ? fnfErr : ioErr;
    if (realpath((const char *)path, resolved) == NULL)
        strlcpy(resolved, (const char *)path, sizeof(resolved));
    storeLogicalPath(resolved);

    struct pd_fsref *p = (struct pd_fsref *)ref;
    memset(ref, 0, sizeof(*ref));
    p->magic = PD_FSREF_MAGIC;
    struct statfs sfs;
    p->fsid = statfs(resolved, &sfs) == 0 ? sfs.f_fsid : (fsid_t){ { (int32_t)st.st_dev, 0 } };
    p->fsid.val[0] = (int32_t)st.st_dev;
    p->ino = (uint64_t)st.st_ino;
    // made through CoreFoundation when it can, so CFURLCreateFromFSRef knows the ref and the fsid matches
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)resolved, (CFIndex)strlen(resolved), S_ISDIR(st.st_mode));
    if (url != NULL) {
        FSRef shared;

        if (CFURLGetFSRef(url, (struct FSRef *)&shared) && ((struct pd_fsref *)&shared)->ino == p->ino)
            *ref = shared;
        CFRelease(url);
    }
    rememberPath(DEV(p), p->ino, resolved);
    if (isDirectory != NULL)
        *isDirectory = S_ISDIR(st.st_mode);
    return noErr;
}

OSStatus FSPathMakeRef(const UInt8 *path, FSRef *ref, Boolean *isDirectory)
{
    return FSPathMakeRefWithOptions(path, 0, ref, isDirectory);
}

OSStatus FSRefMakePath(const FSRef *ref, UInt8 *path, UInt32 maxPathSize)
{
    const struct pd_fsref *p = (const struct pd_fsref *)ref;
    struct stat st;

    if (ref == NULL || path == NULL || maxPathSize == 0)
        return paramErr;
    if (p->magic != PD_FSREF_MAGIC)
        return paramErr;
    if (cachedPath(DEV(p), p->ino, (char *)path, maxPathSize) && stat((char *)path, &st) == 0 &&
        (uint32_t)st.st_dev == DEV(p) && (uint64_t)st.st_ino == p->ino)
        return noErr;

    // the kernel rebuilds the path from the volume and the file id, as macOS does for an FSRef
    fsid_t fsid = p->fsid;
    ssize_t n = syscall(SYS_fsgetpath, (char *)path, (size_t)maxPathSize, &fsid, p->ino);
    if (n > 0)
        return noErr;
    return errno == ENOSPC || errno == ERANGE ? pathTooLongErr : fnfErr;
}

OSErr FSCompareFSRefs(const FSRef *ref1, const FSRef *ref2)
{
    const struct pd_fsref *a = (const struct pd_fsref *)ref1, *b = (const struct pd_fsref *)ref2;

    if (ref1 == NULL || ref2 == NULL || a->magic != PD_FSREF_MAGIC || b->magic != PD_FSREF_MAGIC)
        return paramErr;
    if (DEV(a) != DEV(b))
        return diffVolErr;
    return a->ino == b->ino ? noErr : errFSRefsDifferent;
}

// the home folder of the user running the process, $HOME first as the shell sees it
static int homeFolder(char *out, size_t size)
{
    const char *home = getenv("HOME");
    struct passwd *pw;

    if ((home == NULL || home[0] == '\0') && (pw = getpwuid(getuid())) != NULL)
        home = pw->pw_dir;
    return home != NULL && strlcpy(out, home, size) < size;
}

// where each folder type lives, relative to the domain's root: the user's home or /
static const char *folderPath(OSType type, short domain, int *userOnly)
{
    *userOnly = 0;
    switch (type) {
    case kApplicationSupportFolderType: return "Library/Application Support";
    case kCachedDataFolderType: return "Library/Caches";
    case kPreferencesFolderType: return "Library/Preferences";
    case kDomainLibraryFolderType: return "Library";
    case kFontsFolderType: return "Library/Fonts";
    case kInternetPlugInFolderType: return "Library/Internet Plug-Ins";
    case kLogsFolderType: return "Library/Logs";
    case kApplicationsFolderType: return "Applications";
    case kDesktopFolderType: *userOnly = 1; return "Desktop";
    case kDocumentsFolderType: *userOnly = 1; return "Documents";
    case kDownloadsFolderType: *userOnly = 1; return "Downloads";
    case kMovieDocumentsFolderType: *userOnly = 1; return "Movies";
    case kMusicDocumentsFolderType: *userOnly = 1; return "Music";
    case kPictureDocumentsFolderType: *userOnly = 1; return "Pictures";
    case kPublicFolderType: *userOnly = 1; return "Public";
    case kTrashFolderType: *userOnly = 1; return ".Trash";
    case kCurrentUserFolderType: *userOnly = 1; return "";
    // the domain's own top folder. The public documents have no value for kDomainTopLevelFolderType, this is what
    // Mozilla's programs pass for the home folder
    case 'dtop': return "";
    case kSystemFolderType: return domain == kSystemDomain ? "System" : NULL;
    default: return NULL;
    }
}

OSErr FSFindFolder(FSVolumeRefNum vRefNum, OSType folderType, Boolean createFolder, FSRef *foundRef)
{
    char path[PATH_MAX];
    int userOnly;
    short domain = vRefNum;

    if (foundRef == NULL)
        return paramErr;
    // a volume number or kOnAppropriateDisk means the user's own folders, as for a single boot volume
    if (domain == kOnAppropriateDisk || domain >= 0)
        domain = kUserDomain;

    // temporary items live under the per-user temporary directory confstr hands out
    if (folderType == kTemporaryFolderType || folderType == kChewableItemsFolderType) {
        size_t n = confstr(_CS_DARWIN_USER_TEMP_DIR, path, sizeof(path));
        if (n == 0 || n > sizeof(path))
            strlcpy(path, "/tmp", sizeof(path));
    } else {
        const char *rel = folderPath(folderType, domain, &userOnly);
        char root[PATH_MAX];

        if (rel == NULL)
            return fnfErr;
        if (domain == kUserDomain) {
            if (!homeFolder(root, sizeof(root)))
                return fnfErr;
        } else if (userOnly) {
            return fnfErr;
        } else if (domain == kSystemDomain && folderType != kSystemFolderType) {
            strlcpy(root, "/System", sizeof(root));
        } else if (domain == kLocalDomain || domain == kSystemDomain) {
            strlcpy(root, "", sizeof(root));
        } else if (domain == kNetworkDomain) {
            strlcpy(root, "/Network", sizeof(root));
        } else {
            return paramErr;
        }
        if ((size_t)snprintf(path, sizeof(path), "%s%s%s", root, rel[0] ? "/" : "", rel) >= sizeof(path))
            return bdNamErr;
        if (path[0] == '\0')
            strlcpy(path, "/", sizeof(path));
    }

    struct stat st;
    if (stat(path, &st) != 0) {
        if (!createFolder)
            return fnfErr;
        // create the missing tail one component at a time, as FSFindFolder does for user folders
        for (char *s = path + 1; *s; s++) {
            if (*s == '/') {
                *s = '\0';
                mkdir(path, 0755);
                *s = '/';
            }
        }
        if (mkdir(path, 0700) != 0 && errno != EEXIST)
            return errno == EACCES || errno == EPERM ? permErr : ioErr;
    }
    return FSPathMakeRef((const UInt8 *)path, foundRef, NULL);
}

// Carbon lays out FSVolumeInfo on two-byte boundaries.
#pragma pack(push, 2)
typedef struct {
    UInt16 dates[16];
    UInt32 fileCount, folderCount;
    UInt64 totalBytes, freeBytes;
    UInt32 hfsBlockInfo[7];
    UInt8 finderInfo[32];
    UInt16 flags, filesystemID, signature, driveNumber;
#if __LP64__
    int driverRefNum;
#else
    SInt16 driverRefNum;
#endif
} FSVolumeInfo;
#pragma pack(pop)

OSErr FSGetVolumeInfo(FSVolumeRefNum volume, ItemCount volumeIndex, FSVolumeRefNum *actualVolume,
                     UInt32 whichInfo, FSVolumeInfo *info, HFSUniStr255 *volumeName, FSRef *rootDirectory)
{
    enum { nsvErr = -35, kFSVolInfoSizes = 0x0040 };
    if (volumeIndex == 0)
        volumeIndex = volume > 0 ? volume : -(int)volume;
    if (volumeIndex == 0)
        volumeIndex = 1;
    if (volumeIndex > INT16_MAX)
        return nsvErr;

    struct statfs fs;
    int count = getfsstat(NULL, 0, MNT_NOWAIT);
    if (count > 0) {
        if (volumeIndex > (ItemCount)count)
            return nsvErr;
        struct statfs *mounts = calloc(volumeIndex, sizeof(*mounts));
        if (!mounts)
            return memFullErr;
        count = getfsstat(mounts, volumeIndex * sizeof(*mounts), MNT_NOWAIT);
        if (count >= (int)volumeIndex)
            fs = mounts[volumeIndex - 1];
        free(mounts);
    }
    if (count < (int)volumeIndex) {
        if (volumeIndex != 1)
            return nsvErr;
        if (statfs("/", &fs) != 0)
            return ioErr;
        strlcpy(fs.f_mntonname, "/", sizeof(fs.f_mntonname));
    }

    if (rootDirectory) {
        OSStatus err = FSPathMakeRef((const UInt8 *)fs.f_mntonname, rootDirectory, NULL);
        if (err)
            return err;
    }
    if (actualVolume)
        *actualVolume = -(FSVolumeRefNum)volumeIndex;
    if (info && whichInfo) {
        *info = (FSVolumeInfo){0};
        if (whichInfo & kFSVolInfoSizes) {
            info->totalBytes = fs.f_blocks * (UInt64)fs.f_bsize;
            info->freeBytes = fs.f_bfree * (UInt64)fs.f_bsize;
        }
    }
    if (volumeName) {
        const char *name = strrchr(fs.f_mntonname, '/');
        name = name && name[1] ? name + 1 : fs.f_mntonname;
        CFStringRef str = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
        volumeName->length = 0;
        if (str) {
            CFIndex length = CFStringGetLength(str);
            if (length > 255)
                length = 255;
            CFStringGetCharacters(str, CFRangeMake(0, length), volumeName->unicode);
            volumeName->length = length;
            CFRelease(str);
        }
    }
    return noErr;
}

CFStringRef FSCreateStringFromHFSUniStr(CFAllocatorRef allocator, const HFSUniStr255 *name)
{
    if (name == NULL || name->length > sizeof(name->unicode) / sizeof(name->unicode[0]))
        return NULL;
    return CFStringCreateWithCharacters(allocator, name->unicode, name->length);
}

// a parent ref and a UTF-16 name as one path, false when either does not convert
static int childPath(const FSRef *parentRef, UniCharCount nameLength, const UniChar *name, char *out, size_t size)
{
    char dir[PATH_MAX];

    if (parentRef == NULL || name == NULL || nameLength == 0 || FSRefMakePath(parentRef, (UInt8 *)dir, sizeof(dir)) != noErr)
        return 0;
    CFStringRef s = CFStringCreateWithCharacters(kCFAllocatorDefault, name, (CFIndex)nameLength);
    char leaf[NAME_MAX * 4 + 1];
    Boolean ok = s && CFStringGetFileSystemRepresentation(s, leaf, sizeof(leaf));
    if (s)
        CFRelease(s);
    return ok && strchr(leaf, '/') == NULL && snprintf(out, size, "%s/%s", dir, leaf) < (int)size;
}

OSErr FSMakeFSRefUnicode(const FSRef *parentRef, UniCharCount nameLength, const UniChar *name, UInt32 textEncodingHint,
                         FSRef *newRef)
{
    char path[PATH_MAX];

    (void)textEncodingHint;
    if (newRef == NULL || !childPath(parentRef, nameLength, name, path, sizeof(path)))
        return paramErr;
    return FSPathMakeRef((const UInt8 *)path, newRef, NULL);
}

// an empty file named name in the parent folder, the catalog info is not applied
OSErr FSCreateFileUnicode(const FSRef *parentRef, UniCharCount nameLength, const UniChar *name, UInt32 whichInfo,
                          const void *catalogInfo, FSRef *newRef, void *newSpec)
{
    char path[PATH_MAX];

    (void)whichInfo;
    (void)catalogInfo;
    if (newSpec)
        memset(newSpec, 0, 70);
    if (!childPath(parentRef, nameLength, name, path, sizeof(path)))
        return paramErr;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0)
        return errno == EEXIST ? dupFNErr : errno == ENOENT ? dirNFErr : errno == EACCES || errno == EPERM ? permErr : ioErr;
    close(fd);
    return newRef ? FSPathMakeRef((const UInt8 *)path, newRef, NULL) : noErr;
}

// the object into the user's .Trash under its own name, another name when that one is taken, the new ref in target
OSStatus FSMoveObjectToTrashSync(const FSRef *source, FSRef *target, OptionBits options)
{
    char path[PATH_MAX], trash[PATH_MAX], dest[PATH_MAX];
    const char *home = getenv("HOME");

    (void)options;
    if (source == NULL || FSRefMakePath(source, (UInt8 *)path, sizeof(path)) != noErr)
        return paramErr;
    if (home == NULL || snprintf(trash, sizeof(trash), "%s/.Trash", home) >= (int)sizeof(trash))
        return fnfErr;
    mkdir(trash, 0700);
    const char *leaf = strrchr(path, 0x2f);
    leaf = leaf ? leaf + 1 : path;
    for (int n = 0; n < 1000; n++) {
        if (n == 0)
            snprintf(dest, sizeof(dest), "%s/%s", trash, leaf);
        else
            snprintf(dest, sizeof(dest), "%s/%s %d", trash, leaf, n);
        struct stat st;
        if (lstat(dest, &st) == 0)
            continue;
        if (rename(path, dest) != 0)
            return errno == EACCES || errno == EPERM ? permErr : errno == ENOENT ? fnfErr : ioErr;
        return target ? FSPathMakeRef((const UInt8 *)dest, target, NULL) : noErr;
    }
    return dupFNErr;
}

enum { dskFulErr = -34, posErr = -40, tmfoErr = -42, rfNumErr = -51, errFSForkNotFound = -1409 };

static OSErr errnoErr(int e)
{
    return e == EEXIST ? dupFNErr : e == ENOENT ? dirNFErr : e == EACCES || e == EPERM ? permErr : ioErr;
}

// a folder named name in the parent folder, the catalog info is not applied
OSErr FSCreateDirectoryUnicode(const FSRef *parentRef, UniCharCount nameLength, const UniChar *name, UInt32 whichInfo,
                               const void *catalogInfo, FSRef *newRef, void *newSpec, UInt32 *newDirID)
{
    char path[PATH_MAX];
    struct stat st;

    (void)whichInfo;
    (void)catalogInfo;
    if (newSpec)
        memset(newSpec, 0, 70);
    if (!childPath(parentRef, nameLength, name, path, sizeof(path)))
        return paramErr;
    if (mkdir(path, 0755) != 0)
        return errnoErr(errno);
    if (newDirID)
        *newDirID = stat(path, &st) == 0 ? (UInt32)st.st_ino : 0;
    return newRef ? FSPathMakeRef((const UInt8 *)path, newRef, NULL) : noErr;
}

// a new name in the same folder
OSErr FSRenameUnicode(const FSRef *ref, UniCharCount nameLength, const UniChar *name, UInt32 textEncodingHint, FSRef *newRef)
{
    char from[PATH_MAX], parent[PATH_MAX], to[PATH_MAX];
    FSRef parentRef;

    (void)textEncodingHint;
    if (ref == NULL || FSRefMakePath(ref, (UInt8 *)from, sizeof(from)) != noErr)
        return paramErr;
    strlcpy(parent, from, sizeof(parent));
    char *slash = strrchr(parent, '/');
    if (slash == NULL)
        return paramErr;
    if (slash == parent)
        slash[1] = 0;
    else
        *slash = 0;
    if (FSPathMakeRef((const UInt8 *)parent, &parentRef, NULL) != noErr || !childPath(&parentRef, nameLength, name, to, sizeof(to)))
        return paramErr;
    if (access(to, F_OK) == 0)
        return dupFNErr;
    if (rename(from, to) != 0)
        return errnoErr(errno);
    return newRef ? FSPathMakeRef((const UInt8 *)to, newRef, NULL) : noErr;
}

// catalog info is not kept beyond what the file system has, so setting it succeeds without changing anything
OSErr FSSetCatalogInfo(const FSRef *ref, UInt32 whichInfo, const void *catalogInfo)
{
    char path[PATH_MAX];

    (void)whichInfo;
    (void)catalogInfo;
    return ref && FSRefMakePath(ref, (UInt8 *)path, sizeof(path)) == noErr ? noErr : fnfErr;
}

// a fork reference is the file descriptor of the data fork, there are no resource forks
enum { fsRdPerm = 1, fsWrPerm = 2, fsRdWrPerm = 3, fsAtMark = 0, fsFromStart = 1, fsFromLEOF = 2, fsFromMark = 3 };

OSErr FSOpenFork(const FSRef *ref, UniCharCount forkNameLength, const UniChar *forkName, SInt8 permissions, SInt16 *forkRefNum)
{
    char path[PATH_MAX];

    if (forkNameLength != 0)
        return errFSForkNotFound;
    if (ref == NULL || forkRefNum == NULL || FSRefMakePath(ref, (UInt8 *)path, sizeof(path)) != noErr)
        return paramErr;
    int mode = (permissions & 3) == fsRdPerm ? O_RDONLY : (permissions & 3) == fsWrPerm ? O_WRONLY : O_RDWR;
    int fd = open(path, mode | O_CLOEXEC);
    if (fd < 0)
        return errno == ENOENT ? fnfErr : errnoErr(errno);
    if (fd > SHRT_MAX) {
        close(fd);
        return tmfoErr;
    }
    *forkRefNum = (SInt16)fd;
    return noErr;
}

OSErr FSWriteFork(SInt16 forkRefNum, UInt16 positionMode, SInt64 positionOffset, ByteCount requestCount, const void *buffer,
                  ByteCount *actualCount)
{
    int whence = (positionMode & 3) == fsFromStart ? SEEK_SET : (positionMode & 3) == fsFromLEOF ? SEEK_END : SEEK_CUR;
    if (actualCount)
        *actualCount = 0;
    if ((positionMode & 3) != fsAtMark && lseek(forkRefNum, positionOffset, whence) < 0)
        return posErr;
    ssize_t n = write(forkRefNum, buffer, requestCount);
    if (n < 0)
        return errno == EBADF ? rfNumErr : ioErr;
    if (actualCount)
        *actualCount = (ByteCount)n;
    return (ByteCount)n == requestCount ? noErr : dskFulErr;
}

OSErr FSCloseFork(SInt16 forkRefNum)
{
    return close(forkRefNum) == 0 ? noErr : rfNumErr;
}
