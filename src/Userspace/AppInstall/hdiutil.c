// hdiutil.c - attach, detach and list disk images through diskimagesd and diskarbitrationd
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "diskimages.h"

#include <CoreFoundation/CoreFoundation.h>
#include <DiskArbitration/DiskArbitration.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xpc/xpc.h>

static int quiet;

// one request to diskimagesd, NULL with a message printed when it fails
static xpc_object_t call(xpc_object_t msg, const char *verb)
{
    xpc_connection_t c = xpc_connection_create_mach_service(kDIServiceName, NULL, 0);
    xpc_object_t r;

    xpc_connection_set_event_handler(c, ^(xpc_object_t e) { (void)e; });
    xpc_connection_resume(c);
    r = xpc_connection_send_message_with_reply_sync(c, msg);
    xpc_release(msg);
    if (xpc_get_type(r) != XPC_TYPE_DICTIONARY) {
        fprintf(stderr, "hdiutil: %s failed - diskimagesd is not running\n", verb);
        xpc_release(r);
        return NULL;
    }
    if (xpc_dictionary_get_int64(r, kDIKeyError) != 0) {
        const char *m = xpc_dictionary_get_string(r, kDIKeyMessage);
        fprintf(stderr, "hdiutil: %s failed - %s\n", verb, m ? m : strerror((int)xpc_dictionary_get_int64(r, kDIKeyError)));
        xpc_release(r);
        return NULL;
    }
    return r;
}

static int volumePath(DADiskRef disk, char *out, size_t len)
{
    CFDictionaryRef d = DADiskCopyDescription(disk);
    CFURLRef u = d ? CFDictionaryGetValue(d, kDADiskDescriptionVolumePathKey) : NULL;
    int ok = u != NULL && CFURLGetFileSystemRepresentation(u, true, (UInt8 *)out, len);

    if (d)
        CFRelease(d);
    return ok ? 0 : -1;
}

struct mountWait {
    int done;
    DAReturn status;
};

static void mounted(DADiskRef disk, DADissenterRef dissenter, void *context)
{
    struct mountWait *w = context;

    (void)disk;
    w->status = dissenter ? DADissenterGetStatus(dissenter) : kDAReturnSuccess;
    w->done = 1;
}

// diskarbitrationd mounts it for us, it may also have mounted it already for the console user
static int mountMedia(DASessionRef s, const char *bsd, const char *mountRoot, int nobrowse, char *out, size_t len)
{
    DADiskRef disk = DADiskCreateFromBSDName(NULL, s, bsd);
    CFURLRef where = NULL;
    int ret = -1;

    if (disk == NULL)
        return -1;
    if (mountRoot != NULL)
        where = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)mountRoot, strlen(mountRoot), true);
    for (int tries = 0; tries < 50 && ret != 0; tries++) {
        struct mountWait w = { 0, 0 };
        CFStringRef args[] = { nobrowse ? CFSTR("nobrowse") : NULL, NULL };

        if (volumePath(disk, out, len) == 0) {
            char want[PATH_MAX];

            if (mountRoot == NULL || (realpath(mountRoot, want) != NULL && strcmp(want, out) == 0)) {
                ret = 0;
                break;
            }
            // mounted for the console user already, under /Volumes: move it where it was asked for
            DADiskUnmount(disk, kDADiskUnmountOptionDefault, mounted, &w);
            while (!w.done)
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1, true);
            if (w.status != kDAReturnSuccess)
                break;
            w.done = 0;
        }
        DADiskMountWithArguments(disk, where, kDADiskMountOptionDefault, mounted, &w, args);
        while (!w.done)
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1, true);
        if (w.status == kDAReturnSuccess)
            ret = volumePath(disk, out, len);
        else if (w.status != kDAReturnNotFound && w.status != kDAReturnBusy)
            break;
        else
            usleep(100000);
    }
    if (where)
        CFRelease(where);
    CFRelease(disk);
    return ret;
}

static void writePlist(CFPropertyListRef plist)
{
    CFDataRef xml = CFPropertyListCreateData(NULL, plist, kCFPropertyListXMLFormat_v1_0, 0, NULL);
    if (xml) {
        fwrite(CFDataGetBytePtr(xml), 1, (size_t)CFDataGetLength(xml), stdout);
        CFRelease(xml);
    }
}

static int imageinfo(const char *image, int formatOnly, int plistOut)
{
    struct stat st;
    int fd = open(image, O_RDONLY);
    const char *fmt = NULL;
    unsigned char buf[512];

    if (fd < 0) {
        fprintf(stderr, "hdiutil: imageinfo failed - %s\n", strerror(errno));
        return 1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        fprintf(stderr, "hdiutil: imageinfo failed - not a regular file\n");
        return 1;
    }
    if (st.st_size >= 512 && pread(fd, buf, 512, st.st_size - 512) == 512 && memcmp(buf, "koly", 4) == 0)
        fmt = "UDZO";
    if (!fmt && st.st_size >= 0x8006 && pread(fd, buf, 6, 0x8001) == 6 && memcmp(buf, "CD001", 5) == 0)
        fmt = "UDTO";
    if (!fmt && st.st_size >= 520 && pread(fd, buf, 8, 512) == 8 && memcmp(buf, "EFI PART", 8) == 0)
        fmt = "UDRW";
    if (!fmt && st.st_size >= 1026 && pread(fd, buf, 2, 1024) == 2 &&
        ((buf[0] == 'H' && buf[1] == '+') || (buf[0] == 'H' && buf[1] == 'X')))
        fmt = "UDRW";
    if (!fmt && st.st_size >= 36 && pread(fd, buf, 4, 32) == 4 && memcmp(buf, "NXSB", 4) == 0)
        fmt = "UDRW";
    if (!fmt && st.st_size >= 514 && pread(fd, buf, 2, 0) == 2 && buf[0] == 'E' && buf[1] == 'R' &&
        pread(fd, buf, 2, 512) == 2 && buf[0] == 'P' && buf[1] == 'M')
        fmt = "UDRW";
    close(fd);

    if (!fmt) {
        fprintf(stderr, "hdiutil: imageinfo failed - image not recognized\n");
        return 1;
    }
    if (formatOnly) {
        printf("%s\n", fmt);
    } else if (plistOut) {
        CFMutableDictionaryRef dict = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFStringRef cfFmt = CFStringCreateWithCString(NULL, fmt, kCFStringEncodingUTF8);
        CFDictionarySetValue(dict, CFSTR("Format"), cfFmt);
        writePlist(dict);
        CFRelease(cfFmt);
        CFRelease(dict);
    } else {
        printf("Format: %s\n", fmt);
    }
    return 0;
}

static int attach(const char *image, const char *mountRoot, const char *mountRandom, int rw, int nobrowse, int nomount, int plistOut)
{
    char real[PATH_MAX];
    xpc_object_t msg, r, disks;
    DASessionRef s;
    int fd = open(image, rw ? O_RDWR : O_RDONLY);

    if (fd < 0) {
        fprintf(stderr, "hdiutil: attach failed - %s\n", strerror(errno));
        return 1;
    }
    if (realpath(image, real) == NULL)
        snprintf(real, sizeof(real), "%s", image);
    msg = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(msg, kDIKeyOp, kDIOpAttach);
    xpc_dictionary_set_fd(msg, kDIKeyFD, fd);
    xpc_dictionary_set_string(msg, kDIKeyPath, real);
    xpc_dictionary_set_bool(msg, kDIKeyReadWrite, rw);
    r = call(msg, "attach");
    close(fd);
    if (r == NULL)
        return 1;
    disks = xpc_dictionary_get_value(r, kDIKeyDisks);
    char randBuf[PATH_MAX] = "";
    if (mountRoot == NULL && mountRandom != NULL) {
        snprintf(randBuf, sizeof(randBuf), "%s/dmg.XXXXXX", mountRandom);
        if (mkdtemp(randBuf) != NULL)
            mountRoot = randBuf;
    }
    CFMutableArrayRef entities = plistOut ? CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks) : NULL;
    s = DASessionCreate(NULL);
    if (s != NULL)
        DASessionScheduleWithRunLoop(s, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    for (size_t i = 0; disks != NULL && i < xpc_array_get_count(disks); i++) {
        xpc_object_t m = xpc_array_get_value(disks, i);
        const char *bsd = xpc_dictionary_get_string(m, kDIKeyBSD);
        const char *content = xpc_dictionary_get_string(m, kDIKeyContent);
        char mnt[PATH_MAX] = "";

        if (!nomount && s != NULL && xpc_dictionary_get_bool(m, kDIKeyLeaf) && strstr(content, "EFI") == NULL &&
            strcmp(content, "C12A7328-F81F-11D2-BA4B-00A0C93EC93B") != 0) {
            if (mountMedia(s, bsd, mountRoot, nobrowse, mnt, sizeof(mnt)) != 0)
                mnt[0] = 0;
            else
                mountRoot = NULL;
        }
        if (entities != NULL) {
            CFMutableDictionaryRef ent = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
            char devPath[128];
            snprintf(devPath, sizeof(devPath), "/dev/%s", bsd ? bsd : "");
            CFStringRef cfDev = CFStringCreateWithCString(NULL, devPath, kCFStringEncodingUTF8);
            CFDictionarySetValue(ent, CFSTR("dev-entry"), cfDev);
            CFRelease(cfDev);
            if (content) {
                CFStringRef cfContent = CFStringCreateWithCString(NULL, content, kCFStringEncodingUTF8);
                CFDictionarySetValue(ent, CFSTR("content-hint"), cfContent);
                CFRelease(cfContent);
            }
            if (mnt[0]) {
                CFStringRef cfMnt = CFStringCreateWithCString(NULL, mnt, kCFStringEncodingUTF8);
                CFDictionarySetValue(ent, CFSTR("mount-point"), cfMnt);
                CFRelease(cfMnt);
            }
            CFArrayAppendValue(entities, ent);
            CFRelease(ent);
        } else if (!quiet) {
            printf("/dev/%-12s\t%-32s\t%s\n", bsd, content, mnt);
        }
    }
    if (entities != NULL) {
        CFMutableDictionaryRef root = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(root, CFSTR("system-entities"), entities);
        writePlist(root);
        CFRelease(root);
        CFRelease(entities);
    }
    if (s != NULL) {
        DASessionUnscheduleFromRunLoop(s, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
        CFRelease(s);
    }
    xpc_release(r);
    return 0;
}

// detach by /dev/diskN, diskN, a slice of it or a mount point of one of its volumes
static int detach(const char *what, int force)
{
    struct statfs sf;
    char disk[64];
    const char *name = what;
    xpc_object_t msg, r;

    if (what[0] == '/' && strncmp(what, "/dev/", 5) != 0) {
        if (statfs(what, &sf) != 0 || strncmp(sf.f_mntfromname, "/dev/", 5) != 0) {
            fprintf(stderr, "hdiutil: detach failed - no such image %s\n", what);
            return 1;
        }
        name = sf.f_mntfromname;
    }
    if (strncmp(name, "/dev/", 5) == 0)
        name += 5;
    if (name[0] == 'r')
        name++;
    snprintf(disk, sizeof(disk), "%s", name);
    if (strncmp(disk, "disk", 4) == 0) {
        char *sl = strchr(disk + 4, 's');
        if (sl)
            *sl = 0;
    }
    msg = xpc_dictionary_create(NULL, NULL, 0);
    xpc_dictionary_set_string(msg, kDIKeyOp, kDIOpDetach);
    xpc_dictionary_set_string(msg, kDIKeyDisk, disk);
    xpc_dictionary_set_bool(msg, kDIKeyForce, force);
    r = call(msg, "detach");
    if (r == NULL)
        return 1;
    xpc_release(r);
    if (!quiet)
        printf("\"%s\" ejected.\n", disk);
    return 0;
}

static int info(void)
{
    xpc_object_t msg = xpc_dictionary_create(NULL, NULL, 0), r, list;

    xpc_dictionary_set_string(msg, kDIKeyOp, kDIOpInfo);
    r = call(msg, "info");
    if (r == NULL)
        return 1;
    printf("framework       : PureDarwin hdiutil\n");
    list = xpc_dictionary_get_value(r, kDIKeyImages);
    for (size_t i = 0; list != NULL && i < xpc_array_get_count(list); i++) {
        xpc_object_t m = xpc_array_get_value(list, i);

        printf("================================================\n");
        printf("image-path      : %s\n", xpc_dictionary_get_string(m, kDIKeyPath));
        printf("owner-uid       : %lld\n", (long long)xpc_dictionary_get_int64(m, kDIKeyOwner));
        printf("/dev/%s\n", xpc_dictionary_get_string(m, kDIKeyDisk));
    }
    xpc_release(r);
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "usage: hdiutil attach [-readwrite|-readonly] [-mountpoint dir|-mountrandom dir] [-plist] [-nobrowse] [-nomount] [-quiet] image\n"
                    "       hdiutil detach [-force] [-quiet] dev|mountpoint\n"
                    "       hdiutil imageinfo [-format] [-plist] image\n"
                    "       hdiutil info\n");
    return 1;
}

int main(int argc, char **argv)
{
    const char *verb, *target = NULL, *mountRoot = NULL, *mountRandom = NULL;
    int rw = 0, nobrowse = 0, nomount = 0, force = 0, plistOut = 0, formatOnly = 0;

    if (argc < 2)
        return usage();
    verb = argv[1];
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-readwrite") == 0)
            rw = 1;
        else if (strcmp(argv[i], "-readonly") == 0)
            rw = 0;
        else if (strcmp(argv[i], "-quiet") == 0)
            quiet = 1;
        else if (strcmp(argv[i], "-nobrowse") == 0)
            nobrowse = 1;
        else if (strcmp(argv[i], "-nomount") == 0)
            nomount = 1;
        else if (strcmp(argv[i], "-force") == 0)
            force = 1;
        else if (strcmp(argv[i], "-plist") == 0)
            plistOut = 1;
        else if (strcmp(argv[i], "-format") == 0)
            formatOnly = 1;
        else if (strcmp(argv[i], "-mountpoint") == 0 && i + 1 < argc)
            mountRoot = argv[++i];
        else if (strcmp(argv[i], "-mountrandom") == 0 && i + 1 < argc)
            mountRandom = argv[++i];
        else if (argv[i][0] == '-')
            ;    // -noverify, -noautoopen and the like change nothing here
        else
            target = argv[i];
    }
    if (strcmp(verb, "info") == 0)
        return info();
    if (target == NULL)
        return usage();
    if (strcmp(verb, "imageinfo") == 0)
        return imageinfo(target, formatOnly, plistOut);
    if (strcmp(verb, "attach") == 0 || strcmp(verb, "mount") == 0)
        return attach(target, mountRoot, mountRandom, rw, nobrowse, nomount, plistOut);
    if (strcmp(verb, "detach") == 0 || strcmp(verb, "eject") == 0 || strcmp(verb, "unmount") == 0)
        return detach(target, force);
    return usage();
}
