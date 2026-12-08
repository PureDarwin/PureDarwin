// CoreMediaIO.c - the DAL object tree over the cameras PDUSBVideo publishes, and their streams for AVFoundation
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// a camera is an IOService with formats in its properties and a user client that maps a ring of frames.
// IOKit is loaded when first needed, so a program that never asks for a camera does not pull it in

#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "PDCMIOCamera.h"

typedef uint32_t CMIOObjectID;
typedef int32_t OSStatus;
typedef struct { uint32_t mSelector, mScope, mElement; } CMIOObjectPropertyAddress;

enum {
    kCMIOHardwareNoError = 0,
    kCMIOHardwareBadObjectError = 0x216f626a,           // '!obj'
    kCMIOHardwareUnknownPropertyError = 0x77686f3f,     // 'who?'
    kCMIOHardwareBadPropertySizeError = 0x2173697a,     // '!siz'
    kCMIOHardwareIllegalOperationError = 0x6e6f7065,    // 'nope'
    kCMIOObjectSystemObject = 1,
    kCMIOHardwarePropertyDevices = 0x64657623,          // 'dev#'
    kCMIOHardwarePropertyDefaultInputDevice = 0x64496e20, // 'dIn '
    kCMIOObjectPropertyName = 0x6c6e616d,               // 'lnam'
    kCMIOObjectPropertyManufacturer = 0x6c6d616b,       // 'lmak'
    kCMIOObjectPropertyClass = 0x636c6173,              // 'clas'
    kCMIODevicePropertyDeviceUID = 0x75696420,          // 'uid '
    kCMIODevicePropertyModelUID = 0x6d756964,           // 'muid'
    kCMIODevicePropertyTransportType = 0x7472616e,      // 'tran'
    kCMIODevicePropertyDeviceIsAlive = 0x6c69766e,      // 'livn'
    kCMIODeviceClassID = 0x61646576,                    // 'adev'
    kCMIOObjectUnknown = 0,
    kTransportUSB = 0x75736220,                         // 'usb '
    kFirstDeviceID = 0x100,
};

// the IOKit calls, looked up once
typedef mach_port_t io_object_t;
static struct {
    int loaded;
    CFMutableDictionaryRef (*ServiceMatching)(const char *);
    kern_return_t (*GetMatchingServices)(mach_port_t, CFDictionaryRef, io_object_t *);
    io_object_t (*IteratorNext)(io_object_t);
    kern_return_t (*ObjectRelease)(io_object_t);
    CFTypeRef (*CreateCFProperty)(io_object_t, CFStringRef, CFAllocatorRef, uint32_t);
    kern_return_t (*ServiceOpen)(io_object_t, task_port_t, uint32_t, io_object_t *);
    kern_return_t (*ServiceClose)(io_object_t);
    kern_return_t (*CallScalarMethod)(mach_port_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);
    kern_return_t (*MapMemory64)(mach_port_t, uint32_t, task_port_t, mach_vm_address_t *, mach_vm_size_t *, uint32_t);
    kern_return_t (*UnmapMemory64)(mach_port_t, uint32_t, task_port_t, mach_vm_address_t);
} io;
static pthread_once_t sIOOnce = PTHREAD_ONCE_INIT;

static void loadIOKit(void)
{
    void *h = dlopen("/System/Library/Frameworks/IOKit.framework/Versions/A/IOKit", RTLD_LAZY | RTLD_LOCAL);
    if (!h)
        return;
    io.ServiceMatching = dlsym(h, "IOServiceMatching");
    io.GetMatchingServices = dlsym(h, "IOServiceGetMatchingServices");
    io.IteratorNext = dlsym(h, "IOIteratorNext");
    io.ObjectRelease = dlsym(h, "IOObjectRelease");
    io.CreateCFProperty = dlsym(h, "IORegistryEntryCreateCFProperty");
    io.ServiceOpen = dlsym(h, "IOServiceOpen");
    io.ServiceClose = dlsym(h, "IOServiceClose");
    io.CallScalarMethod = dlsym(h, "IOConnectCallScalarMethod");
    io.MapMemory64 = dlsym(h, "IOConnectMapMemory64");
    io.UnmapMemory64 = dlsym(h, "IOConnectUnmapMemory64");
    io.loaded = io.ServiceMatching && io.GetMatchingServices && io.IteratorNext && io.ObjectRelease && io.CreateCFProperty &&
                io.ServiceOpen && io.ServiceClose && io.CallScalarMethod && io.MapMemory64 && io.UnmapMemory64;
}

static int haveIOKit(void)
{
    pthread_once(&sIOOnce, loadIOKit);
    return io.loaded;
}

// the shared ring, as PDUSBVideoShared.h lays it out
enum { kStart = 0, kStop = 1, kWaitFrame = 2, kStatistics = 3, kRingHeaderBytes = 4096, kRingMagic = 0x55564331, kSlots = 4 };
struct Slot { uint64_t seq, hostTime; uint32_t length, pts; };
struct Ring { uint32_t magic, slots, slotBytes, pixel, width, height; uint64_t seq; struct Slot slot[kSlots]; };

static CFTypeRef property(io_object_t s, const char *key)
{
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFTypeRef v = io.CreateCFProperty(s, k, NULL, 0);
    CFRelease(k);
    return v;
}

// calls f on each camera service until it returns nonzero
static void eachCamera(int (*f)(io_object_t, void *), void *ctx)
{
    io_object_t it = 0, s;

    if (!haveIOKit() || io.GetMatchingServices(0, io.ServiceMatching("PDUSBVideo"), &it) != KERN_SUCCESS)
        return;
    while ((s = io.IteratorNext(it))) {
        int stop = f(s, ctx);
        io.ObjectRelease(s);
        if (stop)
            break;
    }
    io.ObjectRelease(it);
}

static int addCamera(io_object_t s, void *ctx)
{
    static const struct { const char *key; CFStringRef name; } keys[] = {
        { "PDUSBVideoUniqueID", kPDCMIOCameraUniqueIDKey }, { "PDUSBVideoName", kPDCMIOCameraNameKey },
        { "PDUSBVideoManufacturer", kPDCMIOCameraManufacturerKey }, { "PDUSBVideoModelID", kPDCMIOCameraModelIDKey },
        { "PDUSBVideoFormats", kPDCMIOCameraFormatsKey },
    };
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
        CFTypeRef v = property(s, keys[k].key);
        if (v) {
            CFDictionarySetValue(d, keys[k].name, v);
            CFRelease(v);
        }
    }
    // a camera still starting has not published its id yet
    if (CFDictionaryGetValue(d, kPDCMIOCameraUniqueIDKey) && CFDictionaryGetValue(d, kPDCMIOCameraFormatsKey))
        CFArrayAppendValue((CFMutableArrayRef)ctx, d);
    CFRelease(d);
    return 0;
}

CFArrayRef PDCMIOCopyCameras(void)
{
    CFMutableArrayRef list = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    eachCamera(addCamera, list);
    return list;
}

struct PDCMIOStream {
    io_object_t connect;
    mach_vm_address_t ring;
    mach_vm_size_t ringSize;
    uint64_t seq;
};

struct FindCtx {
    CFStringRef uid;
    io_object_t found;
};

static int matchCamera(io_object_t s, void *ctx)
{
    struct FindCtx *f = ctx;
    CFTypeRef v = property(s, "PDUSBVideoUniqueID");
    int match = v && CFGetTypeID(v) == CFStringGetTypeID() && CFEqual(v, f->uid);

    if (v)
        CFRelease(v);
    if (match) {
        f->found = s;
        mach_port_mod_refs(mach_task_self(), s, MACH_PORT_RIGHT_SEND, 1);
    }
    return match;
}

PDCMIOStreamRef PDCMIOStreamOpen(CFStringRef uniqueID, uint32_t format, uint32_t frame, uint32_t interval, PDCMIOStreamInfo *info)
{
    struct FindCtx f = { uniqueID, 0 };
    uint64_t in[3] = { format, frame, interval }, out[6] = { 0 };
    uint32_t outCount = 6;
    PDCMIOStreamRef s;

    eachCamera(matchCamera, &f);
    if (!f.found)
        return NULL;
    s = calloc(1, sizeof(*s));
    if (!s || io.ServiceOpen(f.found, mach_task_self(), 0, &s->connect) != KERN_SUCCESS) {
        io.ObjectRelease(f.found);
        free(s);
        return NULL;
    }
    io.ObjectRelease(f.found);
    if (io.CallScalarMethod(s->connect, kStart, in, 3, out, &outCount) != KERN_SUCCESS ||
        io.MapMemory64(s->connect, 0, mach_task_self(), &s->ring, &s->ringSize, 1 /* kIOMapAnywhere */) != KERN_SUCCESS ||
        ((struct Ring *)(uintptr_t)s->ring)->magic != kRingMagic) {
        PDCMIOStreamClose(s);
        return NULL;
    }
    if (info) {
        info->width = (uint32_t)out[0];
        info->height = (uint32_t)out[1];
        info->pixel = (uint32_t)out[2];
        info->interval = (uint32_t)out[3];
    }
    return s;
}

int PDCMIOStreamNextFrame(PDCMIOStreamRef s, uint32_t timeoutMs, const void **data, size_t *length, uint64_t *hostTime, uint64_t *seq)
{
    uint64_t in[2] = { s->seq, timeoutMs }, out[5];
    uint32_t outCount = 5;
    struct Ring *r = (struct Ring *)(uintptr_t)s->ring;
    kern_return_t kr = io.CallScalarMethod(s->connect, kWaitFrame, in, 2, out, &outCount);

    if (kr != KERN_SUCCESS)
        return kr;
    if (out[0] >= r->slots || out[2] > r->slotBytes)
        return KERN_FAILURE;
    s->seq = out[1];
    *data = (const uint8_t *)r + kRingHeaderBytes + out[0] * r->slotBytes;
    *length = (size_t)out[2];
    if (hostTime)
        *hostTime = out[3];
    if (seq)
        *seq = out[1];
    return 0;
}

int PDCMIOStreamStatistics(PDCMIOStreamRef s, uint64_t out[5])
{
    uint32_t outCount = 5;
    return io.CallScalarMethod(s->connect, kStatistics, NULL, 0, out, &outCount);
}

void PDCMIOStreamClose(PDCMIOStreamRef s)
{
    uint32_t outCount = 0;

    if (!s)
        return;
    if (s->connect) {
        if (s->ring)
            io.UnmapMemory64(s->connect, 0, mach_task_self(), s->ring);
        io.CallScalarMethod(s->connect, kStop, NULL, 0, NULL, &outCount);
        io.ServiceClose(s->connect);
        io.ObjectRelease(s->connect);
    }
    free(s);
}

// DAL objects: the system object, then one device id per camera, kept for its unique id while the process runs
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static CFMutableArrayRef sIDs;

static CFArrayRef devicesNow(CMIOObjectID *ids, uint32_t *count, uint32_t max)
{
    CFArrayRef cams = PDCMIOCopyCameras();
    uint32_t n = 0;

    pthread_mutex_lock(&sLock);
    if (!sIDs)
        sIDs = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    for (CFIndex k = 0; k < CFArrayGetCount(cams); k++) {
        CFStringRef uid = CFDictionaryGetValue(CFArrayGetValueAtIndex(cams, k), kPDCMIOCameraUniqueIDKey);
        CFIndex at = CFArrayGetFirstIndexOfValue(sIDs, CFRangeMake(0, CFArrayGetCount(sIDs)), uid);
        if (at < 0) {
            CFArrayAppendValue(sIDs, uid);
            at = CFArrayGetCount(sIDs) - 1;
        }
        if (ids && n < max)
            ids[n] = kFirstDeviceID + (CMIOObjectID)at;
        n++;
    }
    pthread_mutex_unlock(&sLock);
    if (count)
        *count = n;
    return cams;
}

static CFDictionaryRef copyDevice(CMIOObjectID obj)
{
    CFDictionaryRef found = NULL;
    CFStringRef uid = NULL;
    CFArrayRef cams = devicesNow(NULL, NULL, 0);

    pthread_mutex_lock(&sLock);
    if (obj >= kFirstDeviceID && obj - kFirstDeviceID < (CMIOObjectID)CFArrayGetCount(sIDs))
        uid = CFArrayGetValueAtIndex(sIDs, obj - kFirstDeviceID);
    pthread_mutex_unlock(&sLock);
    for (CFIndex k = 0; uid && k < CFArrayGetCount(cams); k++) {
        CFDictionaryRef d = CFArrayGetValueAtIndex(cams, k);
        if (CFEqual(CFDictionaryGetValue(d, kPDCMIOCameraUniqueIDKey), uid)) {
            found = CFRetain(d);
            break;
        }
    }
    CFRelease(cams);
    return found;
}

static CFStringRef deviceString(CFDictionaryRef d, uint32_t selector)
{
    switch (selector) {
    case kCMIOObjectPropertyName: return CFDictionaryGetValue(d, kPDCMIOCameraNameKey);
    case kCMIOObjectPropertyManufacturer: return CFDictionaryGetValue(d, kPDCMIOCameraManufacturerKey);
    case kCMIODevicePropertyDeviceUID: return CFDictionaryGetValue(d, kPDCMIOCameraUniqueIDKey);
    case kCMIODevicePropertyModelUID: return CFDictionaryGetValue(d, kPDCMIOCameraModelIDKey);
    }
    return NULL;
}

static OSStatus propertySize(CMIOObjectID obj, const CMIOObjectPropertyAddress *addr, uint32_t *size)
{
    if (obj == kCMIOObjectSystemObject) {
        uint32_t n = 0;
        switch (addr->mSelector) {
        case kCMIOHardwarePropertyDevices:
            CFRelease(devicesNow(NULL, &n, 0));
            *size = n * sizeof(CMIOObjectID);
            return kCMIOHardwareNoError;
        case kCMIOHardwarePropertyDefaultInputDevice:
            *size = sizeof(CMIOObjectID);
            return kCMIOHardwareNoError;
        }
        return kCMIOHardwareUnknownPropertyError;
    }
    CFDictionaryRef d = copyDevice(obj);
    if (!d)
        return kCMIOHardwareBadObjectError;
    CFRelease(d);
    switch (addr->mSelector) {
    case kCMIOObjectPropertyName:
    case kCMIOObjectPropertyManufacturer:
    case kCMIODevicePropertyDeviceUID:
    case kCMIODevicePropertyModelUID:
        *size = sizeof(CFStringRef);
        return kCMIOHardwareNoError;
    case kCMIODevicePropertyTransportType:
    case kCMIODevicePropertyDeviceIsAlive:
    case kCMIOObjectPropertyClass:
        *size = sizeof(uint32_t);
        return kCMIOHardwareNoError;
    }
    return kCMIOHardwareUnknownPropertyError;
}

OSStatus CMIOObjectGetPropertyDataSize(CMIOObjectID obj, const CMIOObjectPropertyAddress *addr, uint32_t qsize, const void *qdata,
                                       uint32_t *size)
{
    uint32_t n = 0;
    OSStatus r = addr ? propertySize(obj, addr, &n) : kCMIOHardwareIllegalOperationError;

    if (size)
        *size = r == kCMIOHardwareNoError ? n : 0;
    return r;
}

int CMIOObjectHasProperty(CMIOObjectID obj, const CMIOObjectPropertyAddress *addr)
{
    uint32_t n;
    return addr && propertySize(obj, addr, &n) == kCMIOHardwareNoError;
}

OSStatus CMIOObjectGetPropertyData(CMIOObjectID obj, const CMIOObjectPropertyAddress *addr, uint32_t qsize, const void *qdata,
                                   uint32_t size, uint32_t *used, void *data)
{
    uint32_t need = 0;
    OSStatus r;

    if (used)
        *used = 0;
    if (!addr || !data)
        return kCMIOHardwareIllegalOperationError;
    if ((r = propertySize(obj, addr, &need)) != kCMIOHardwareNoError)
        return r;
    if (obj == kCMIOObjectSystemObject) {
        uint32_t n = 0, max = size / sizeof(CMIOObjectID);
        CMIOObjectID *ids = data;
        if (addr->mSelector == kCMIOHardwarePropertyDefaultInputDevice) {
            if (size < sizeof(CMIOObjectID))
                return kCMIOHardwareBadPropertySizeError;
            CFRelease(devicesNow(ids, &n, 1));
            if (!n)
                ids[0] = kCMIOObjectUnknown;
            n = 1;
        } else {
            CFRelease(devicesNow(ids, &n, max));
            if (n > max)
                n = max;
        }
        if (used)
            *used = n * sizeof(CMIOObjectID);
        return kCMIOHardwareNoError;
    }
    if (size < need)
        return kCMIOHardwareBadPropertySizeError;
    CFDictionaryRef d = copyDevice(obj);
    if (!d)
        return kCMIOHardwareBadObjectError;
    switch (addr->mSelector) {
    case kCMIODevicePropertyTransportType:
        *(uint32_t *)data = kTransportUSB;
        break;
    case kCMIODevicePropertyDeviceIsAlive:
        *(uint32_t *)data = 1;
        break;
    case kCMIOObjectPropertyClass:
        *(uint32_t *)data = kCMIODeviceClassID;
        break;
    default: {
        CFStringRef s = deviceString(d, addr->mSelector);
        *(CFStringRef *)data = s ? CFRetain(s) : CFSTR("");
        break;
    }
    }
    CFRelease(d);
    if (used)
        *used = need;
    return kCMIOHardwareNoError;
}

OSStatus CMIOObjectSetPropertyData(CMIOObjectID obj, const CMIOObjectPropertyAddress *addr, uint32_t qsize, const void *qdata,
                                   uint32_t size, const void *data)
{
    return kCMIOHardwareUnknownPropertyError;
}

OSStatus CMIOObjectShow(CMIOObjectID obj)
{
    return kCMIOHardwareNoError;
}
