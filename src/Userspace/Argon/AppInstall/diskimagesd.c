// diskimagesd.c - attaches disk images for local users and holds each one until it is detached
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A PDDiskImages2 device lives only as long as the user client that connected its memory, so the
// client and the image memory stay here rather than in hdiutil. Callers hand over an open file, so an
// image is attached only if its caller could open it. Mounting is left to diskarbitrationd.

#include "diskimages.h"
#include "udif.h"

#include <CoreFoundation/CoreFoundation.h>
#include <DiskArbitration/DiskArbitration.h>
#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xpc/xpc.h>

#define MAX_MEDIA 16

// request layouts PDDiskImages2 takes
enum {
    kCreateSize = 2112,
    kConnectSize = 1088,
};

struct image {
    struct image *next;
    char disk[32];
    char path[PATH_MAX];
    uid_t owner;
    io_service_t dev;
    io_connect_t io;
    uint8_t *data;
    uint64_t len;
};

static struct image *images;
static DASessionRef session;

static void fail(xpc_object_t reply, int err, const char *what)
{
    xpc_dictionary_set_int64(reply, kDIKeyError, err);
    xpc_dictionary_set_string(reply, kDIKeyMessage, what);
}

static CFStringRef copyStringProp(io_registry_entry_t e, CFStringRef key)
{
    CFTypeRef v = IORegistryEntryCreateCFProperty(e, key, NULL, 0);

    if (v != NULL && CFGetTypeID(v) != CFStringGetTypeID()) {
        CFRelease(v);
        v = NULL;
    }
    return v;
}

static int hasMediaChild(io_registry_entry_t e)
{
    io_iterator_t it;
    io_registry_entry_t c;
    int found = 0;

    if (IORegistryEntryCreateIterator(e, kIOServicePlane, kIORegistryIterateRecursively, &it) != KERN_SUCCESS)
        return 0;
    while (!found && (c = IOIteratorNext(it)) != 0) {
        found = IOObjectConformsTo(c, "IOMedia");
        IOObjectRelease(c);
    }
    IOObjectRelease(it);
    return found;
}

// every IOMedia under the device as {bsd, content, leaf}, the whole disk first
static xpc_object_t listMedia(io_service_t dev)
{
    xpc_object_t list = xpc_array_create(NULL, 0);
    io_iterator_t it;
    io_registry_entry_t e;

    if (IORegistryEntryCreateIterator(dev, kIOServicePlane, kIORegistryIterateRecursively, &it) != KERN_SUCCESS)
        return list;
    while (xpc_array_get_count(list) < MAX_MEDIA && (e = IOIteratorNext(it)) != 0) {
        if (IOObjectConformsTo(e, "IOMedia")) {
            CFStringRef bsd = copyStringProp(e, CFSTR("BSD Name"));
            CFStringRef content = copyStringProp(e, CFSTR("Content"));
            char b[32], c[128] = "";

            if (bsd != NULL && CFStringGetCString(bsd, b, sizeof(b), kCFStringEncodingUTF8)) {
                xpc_object_t m = xpc_dictionary_create(NULL, NULL, 0);

                if (content != NULL)
                    CFStringGetCString(content, c, sizeof(c), kCFStringEncodingUTF8);
                xpc_dictionary_set_string(m, kDIKeyBSD, b);
                xpc_dictionary_set_string(m, kDIKeyContent, c);
                xpc_dictionary_set_bool(m, kDIKeyLeaf, !hasMediaChild(e));
                xpc_array_append_value(list, m);
                xpc_release(m);
            }
            if (bsd)
                CFRelease(bsd);
            if (content)
                CFRelease(content);
        }
        IOObjectRelease(e);
    }
    IOObjectRelease(it);
    return list;
}

// owner-uid on the device makes its /dev nodes the caller's and tells diskarbitrationd whose it is
static int createDevice(uint64_t bytes, const char *url, uid_t uid, gid_t gid, uint64_t *outID)
{
    io_service_t ctl = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("AppleDiskImagesController"));
    io_connect_t conn;
    uint8_t in[kCreateSize] = { 0 }, out[12];
    size_t outLen = sizeof(out);
    uint64_t blocks = bytes / 512;
    uint32_t bs = 512, mode = 0640, u = uid, g = gid;
    kern_return_t kr;

    if (ctl == 0)
        return -1;
    kr = IOServiceOpen(ctl, mach_task_self(), 0, &conn);
    IOObjectRelease(ctl);
    if (kr != KERN_SUCCESS)
        return -1;
    memcpy(in + 0x08, &blocks, 8);
    memcpy(in + 0x10, &bs, 4);
    in[0x17] = 2;
    memcpy(in + 0x18, &mode, 4);
    memcpy(in + 0x1c, &u, 4);
    memcpy(in + 0x20, &g, 4);
    arc4random_buf(in + 0x28, 16);
    strlcpy((char *)in + 0x40, url, 1024);
    kr = IOConnectCallStructMethod(conn, 0, in, sizeof(in), out, &outLen);
    IOServiceClose(conn);
    if (kr != KERN_SUCCESS)
        return -1;
    memcpy(outID, out, 8);
    return 0;
}

// the new device is not registered until its memory is connected, so it is found under the controller
static io_service_t deviceForID(uint64_t id)
{
    io_service_t ctl = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("AppleDiskImagesController"));
    io_iterator_t it;
    io_registry_entry_t e, found = 0;

    if (ctl == 0)
        return 0;
    if (IORegistryEntryGetChildIterator(ctl, kIOServicePlane, &it) == KERN_SUCCESS) {
        while (found == 0 && (e = IOIteratorNext(it)) != 0) {
            uint64_t eid = 0;
            if (IORegistryEntryGetRegistryEntryID(e, &eid) == KERN_SUCCESS && eid == id)
                found = e;
            else
                IOObjectRelease(e);
        }
        IOObjectRelease(it);
    }
    IOObjectRelease(ctl);
    return found;
}

static void attach(xpc_object_t msg, xpc_object_t reply, uid_t uid)
{
    int fd = xpc_dictionary_dup_fd(msg, kDIKeyFD);
    const char *path = xpc_dictionary_get_string(msg, kDIKeyPath);
    bool rw = xpc_dictionary_get_bool(msg, kDIKeyReadWrite);
    struct passwd *pw = getpwuid(uid);
    struct image *img;
    char url[PATH_MAX + 8];
    io_service_t dev;
    xpc_object_t disks = NULL;
    uint64_t id;

    if (fd < 0)
        return fail(reply, EBADF, "no image file");
    // a read-write attach needs a file the caller opened for writing
    if (rw && (fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY) {
        close(fd);
        return fail(reply, EACCES, "the image is not writable");
    }
    img = calloc(1, sizeof(*img));
    if (img == NULL || udifReadFd(fd, &img->data, &img->len) != 0) {
        close(fd);
        free(img);
        return fail(reply, EINVAL, "could not read the image");
    }
    close(fd);
    img->owner = uid;
    snprintf(img->path, sizeof(img->path), "%s", path ? path : "");
    snprintf(url, sizeof(url), "file://%s", img->path);
    if (createDevice(img->len, url, uid, pw ? pw->pw_gid : 20, &id) != 0) {
        fail(reply, ENXIO, "no device, is PDDiskImages2 loaded?");
        goto out;
    }
    dev = deviceForID(id);
    if (dev == 0 || IOServiceOpen(dev, mach_task_self(), 0, &img->io) != KERN_SUCCESS) {
        fail(reply, ENXIO, "device open");
        img->io = 0;
        goto out;
    }
    uint8_t req[kConnectSize] = { 0 };
    uint64_t addr = (uint64_t)(uintptr_t)img->data;
    memcpy(req + 0x08, &addr, 8);
    memcpy(req + 0x10, &img->len, 8);
    req[0x3e] = !rw;
    if (IOConnectCallStructMethod(img->io, 0, req, sizeof(req), NULL, NULL) != KERN_SUCCESS) {
        fail(reply, EIO, "connect");
        goto out;
    }

    // partition schemes publish their slices after the disk, wait until the list settles
    size_t last = 0;
    for (int tries = 0, stable = 0; tries < 50 && stable < 5; tries++) {
        usleep(100000);
        if (disks)
            xpc_release(disks);
        disks = listMedia(dev);
        stable = (xpc_array_get_count(disks) > 0 && xpc_array_get_count(disks) == last) ? stable + 1 : 0;
        last = xpc_array_get_count(disks);
    }
    img->dev = dev;
    if (last == 0) {
        fail(reply, ENXIO, "no disk appeared");
        goto out;
    }
    snprintf(img->disk, sizeof(img->disk), "%s", xpc_dictionary_get_string(xpc_array_get_value(disks, 0), kDIKeyBSD));
    xpc_dictionary_set_value(reply, kDIKeyDisks, disks);
    xpc_release(disks);
    img->next = images;
    images = img;
    return;
out:
    if (disks)
        xpc_release(disks);
    if (img->dev)
        IOObjectRelease(img->dev);
    if (img->io)
        IOServiceClose(img->io);
    IOObjectRelease(img->dev);
    munmap(img->data, img->len);
    free(img);
}

struct detach {
    xpc_connection_t peer;
    xpc_object_t reply;
    struct image *img;
    DADiskUnmountOptions options;
    int n;
    char disks[MAX_MEDIA][32];
};

// every disk under the image, the ones drivers above it published too, such as an APFS container's
static int allDisks(io_service_t dev, char names[][32], int max)
{
    io_iterator_t it;
    io_registry_entry_t e;
    int n = 0;

    if (IORegistryEntryCreateIterator(dev, kIOServicePlane, kIORegistryIterateRecursively, &it) != KERN_SUCCESS)
        return 0;
    while (n < max && (e = IOIteratorNext(it)) != 0) {
        if (IOObjectConformsTo(e, "IOMedia")) {
            CFStringRef bsd = copyStringProp(e, CFSTR("BSD Name"));

            if (bsd != NULL && CFStringGetCString(bsd, names[n], 32, kCFStringEncodingUTF8))
                n++;
            if (bsd)
                CFRelease(bsd);
        }
        IOObjectRelease(e);
    }
    IOObjectRelease(it);
    return n;
}

// closing the client ends the device, then the memory can go
static void release(struct image *img)
{
    for (struct image **p = &images; *p != NULL; p = &(*p)->next) {
        if (*p == img) {
            *p = img->next;
            break;
        }
    }
    IOServiceClose(img->io);
    IOObjectRelease(img->dev);
    munmap(img->data, img->len);
    free(img);
}

static void unmountNext(struct detach *d);

static void finish(struct detach *d)
{
    xpc_connection_send_message(d->peer, d->reply);
    xpc_release(d->reply);
    xpc_release(d->peer);
    free(d);
}

static void unmounted(DADiskRef disk, DADissenterRef dissenter, void *context)
{
    struct detach *d = context;

    (void)disk;
    if (dissenter != NULL) {
        char why[256] = "a volume is in use";
        CFStringRef s = DADissenterGetStatusString(dissenter);

        if (s != NULL)
            CFStringGetCString(s, why, sizeof(why), kCFStringEncodingUTF8);
        fail(d->reply, EBUSY, why);
        finish(d);
        return;
    }
    unmountNext(d);
}

// each mounted volume, the deepest first, then the device and its memory
static void unmountNext(struct detach *d)
{
    while (d->n > 0) {
        DADiskRef disk = DADiskCreateFromBSDName(NULL, session, d->disks[--d->n]);
        CFDictionaryRef desc = disk ? DADiskCopyDescription(disk) : NULL;
        int mounted = desc != NULL && CFDictionaryGetValue(desc, kDADiskDescriptionVolumePathKey) != NULL;

        if (desc)
            CFRelease(desc);
        if (mounted) {
            DADiskUnmount(disk, d->options, unmounted, d);
            CFRelease(disk);
            return;
        }
        if (disk)
            CFRelease(disk);
    }
    release(d->img);
    finish(d);
}

// returns true when the reply goes out later, from the unmount callbacks
static bool detach(xpc_connection_t peer, xpc_object_t msg, xpc_object_t reply, uid_t uid)
{
    const char *name = xpc_dictionary_get_string(msg, kDIKeyDisk);
    struct image *img = images;
    struct detach *d;

    if (name == NULL) {
        fail(reply, ENOENT, "no such image");
        return false;
    }
    // the image's own disk or one published above it names the image
    for (; img != NULL; img = img->next) {
        char names[MAX_MEDIA][32];
        int n = allDisks(img->dev, names, MAX_MEDIA), hit = strcmp(img->disk, name) == 0;

        for (int i = 0; i < n && !hit; i++)
            hit = strcmp(names[i], name) == 0;
        if (hit)
            break;
    }
    if (img == NULL) {
        fail(reply, ENOENT, "no such image");
        return false;
    }
    if (uid != 0 && uid != img->owner) {
        fail(reply, EPERM, "the image belongs to another user");
        return false;
    }
    d = calloc(1, sizeof(*d));
    d->peer = (xpc_connection_t)xpc_retain(peer);
    d->reply = xpc_retain(reply);
    d->img = img;
    d->options = xpc_dictionary_get_bool(msg, kDIKeyForce) ? kDADiskUnmountOptionForce : kDADiskUnmountOptionDefault;
    d->n = allDisks(img->dev, d->disks, MAX_MEDIA);
    unmountNext(d);
    return true;
}

static void info(xpc_object_t reply)
{
    xpc_object_t list = xpc_array_create(NULL, 0);

    for (struct image *img = images; img != NULL; img = img->next) {
        xpc_object_t m = xpc_dictionary_create(NULL, NULL, 0);

        xpc_dictionary_set_string(m, kDIKeyDisk, img->disk);
        xpc_dictionary_set_string(m, kDIKeyPath, img->path);
        xpc_dictionary_set_int64(m, kDIKeyOwner, img->owner);
        xpc_array_append_value(list, m);
        xpc_release(m);
    }
    xpc_dictionary_set_value(reply, kDIKeyImages, list);
    xpc_release(list);
}

static void handle(xpc_connection_t peer, xpc_object_t msg)
{
    xpc_object_t reply = xpc_dictionary_create_reply(msg);
    const char *op = xpc_dictionary_get_string(msg, kDIKeyOp);
    uid_t uid = xpc_connection_get_euid(peer);

    if (reply == NULL)
        return;
    if (op != NULL && strcmp(op, kDIOpAttach) == 0)
        attach(msg, reply, uid);
    else if (op != NULL && strcmp(op, kDIOpDetach) == 0) {
        if (detach(peer, msg, reply, uid)) {
            xpc_release(reply);
            return;
        }
    } else if (op != NULL && strcmp(op, kDIOpInfo) == 0)
        info(reply);
    else
        fail(reply, EINVAL, "unknown request");
    xpc_connection_send_message(peer, reply);
    xpc_release(reply);
}

int main(void)
{
    dispatch_queue_t queue = dispatch_queue_create(kDIServiceName, NULL);
    xpc_connection_t listener;

    session = DASessionCreate(NULL);
    if (session == NULL) {
        fprintf(stderr, "diskimagesd: no DiskArbitration session\n");
        return 1;
    }
    DASessionSetDispatchQueue(session, queue);
    listener = xpc_connection_create_mach_service(kDIServiceName, queue, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (listener == NULL) {
        fprintf(stderr, "diskimagesd: cannot listen on %s\n", kDIServiceName);
        return 1;
    }
    xpc_connection_set_event_handler(listener, ^(xpc_object_t peer) {
        if (xpc_get_type(peer) != XPC_TYPE_CONNECTION)
            return;
        xpc_connection_t c = (xpc_connection_t)peer;
        xpc_connection_set_target_queue(c, queue);
        xpc_connection_set_event_handler(c, ^(xpc_object_t event) {
            if (xpc_get_type(event) == XPC_TYPE_DICTIONARY)
                handle(c, event);
        });
        xpc_connection_resume(c);
    });
    xpc_connection_resume(listener);
    dispatch_main();
}
