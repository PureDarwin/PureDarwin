// hid_test.c - IOHIDUserDevice: a keyboard made by this process, taken by the HID stack like any other;
// "hid_test type <text>" types the text with it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hidsystem/IOHIDUserDevice.h>
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>
#include <string.h>
#include <unistd.h>
#include "common.h"

// a boot keyboard (HID 1.11, appendix B.1): modifiers, a reserved byte, six keys in; five LEDs out
static const uint8_t keyboard[] = {
    0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
    0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x95, 0x05, 0x75, 0x01, 0x91, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x15, 0x00, 0x25, 0x65, 0x95, 0x06, 0x75, 0x08, 0x81, 0x00,
    0xc0,
};

static void
number(CFMutableDictionaryRef d, CFStringRef key, int v)
{
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &v);
    CFDictionarySetValue(d, key, n);
    CFRelease(n);
}

static io_service_t
find(CFStringRef serial)
{
    CFMutableDictionaryRef m = IOServiceMatching("IOHIDUserDevice");
    CFMutableDictionaryRef p = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(p, CFSTR(kIOHIDSerialNumberKey), serial);
    CFDictionarySetValue(m, CFSTR(kIOPropertyMatchKey), p);
    CFRelease(p);
    return IOServiceGetMatchingService(kIOMainPortDefault, m);
}

// an IOHIDUserDevice with this serial in the registry, registered or not (matching sees only registered ones)
static bool
exists(CFStringRef serial)
{
    io_iterator_t it;
    io_registry_entry_t e;
    bool found = false;

    if (IORegistryCreateIterator(kIOMainPortDefault, kIOServicePlane, kIORegistryIterateRecursively, &it) !=
        kIOReturnSuccess)
        return false;
    // a registry change under the walk (another device going away) invalidates it: walk again
    do {
        IOIteratorReset(it);
        while (!found && (e = IOIteratorNext(it)) != IO_OBJECT_NULL) {
            if (IOObjectConformsTo(e, "IOHIDUserDevice")) {
                CFTypeRef v = IORegistryEntryCreateCFProperty(e, CFSTR(kIOHIDSerialNumberKey), NULL, 0);
                found = v != NULL && CFEqual(v, serial);
                if (v != NULL)
                    CFRelease(v);
            }
            IOObjectRelease(e);
        }
    } while (!found && !IOIteratorIsValid(it));
    IOObjectRelease(it);
    return found;
}

// the HID usage of an ASCII character on a US layout, shift in *mod
static uint8_t
usage(char c, uint8_t *mod)
{
    static const char shifted[] = "!@#$%^&*()";
    *mod = 0;
    if (c >= 'A' && c <= 'Z') {
        *mod = 0x02;
        c = (char)(c - 'A' + 'a');
    }
    if (c >= 'a' && c <= 'z')
        return (uint8_t)(0x04 + c - 'a');
    if (c >= '1' && c <= '9')
        return (uint8_t)(0x1e + c - '1');
    if (c == '0')
        return 0x27;
    const char *s = strchr(shifted, c);
    if (c != 0 && s != NULL) {
        *mod = 0x02;
        return (uint8_t)(0x1e + (s - shifted));
    }
    switch (c) {
    case '\n': return 0x28;
    case ' ': return 0x2c;
    case '-': return 0x2d;
    case '.': return 0x37;
    case ',': return 0x36;
    default: return 0;
    }
}

static void
type_text(IOHIDUserDeviceRef dev, const char *text)
{
    for (const char *p = text; *p != 0; p++) {
        uint8_t r[8] = { 0 }, mod;
        r[2] = usage(*p, &mod);
        r[0] = mod;
        if (r[2] == 0)
            continue;
        IOHIDUserDeviceHandleReportWithTimeStamp(dev, mach_absolute_time(), r, sizeof(r));
        usleep(15000);
        memset(r, 0, sizeof(r));
        IOHIDUserDeviceHandleReportWithTimeStamp(dev, mach_absolute_time(), r, sizeof(r));
        usleep(15000);
    }
}

static CFMutableDictionaryRef
properties(CFStringRef serial)
{
    CFMutableDictionaryRef props = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFDataRef desc = CFDataCreate(NULL, keyboard, sizeof(keyboard));
    CFDictionarySetValue(props, CFSTR(kIOHIDReportDescriptorKey), desc);
    CFRelease(desc);
    CFDictionarySetValue(props, CFSTR(kIOHIDProductKey), CFSTR("hid_test keyboard"));
    CFDictionarySetValue(props, CFSTR(kIOHIDTransportKey), CFSTR("Virtual"));
    CFDictionarySetValue(props, CFSTR(kIOHIDSerialNumberKey), serial);
    number(props, CFSTR(kIOHIDVendorIDKey), 0x1234);
    number(props, CFSTR(kIOHIDProductIDKey), 0x5678);
    return props;
}

// with IOHIDUserDeviceOptionsCreateOnActivate the kernel's device comes with Activate, registered
static void
create_on_activate(void)
{
    char sb[64];
    snprintf(sb, sizeof(sb), "hid_test-%d-activate", (int)getpid());
    CFStringRef serial = CFStringCreateWithCString(NULL, sb, kCFStringEncodingUTF8);
    CFMutableDictionaryRef props = properties(serial);
    IOHIDUserDeviceRef dev = IOHIDUserDeviceCreateWithProperties(NULL, props, IOHIDUserDeviceOptionsCreateOnActivate);
    CFRelease(props);
    CHECK(dev != NULL, "CreateOnActivate: device created");
    if (dev == NULL) {
        CFRelease(serial);
        return;
    }
    // the default mode has its kernel device, not yet registered, at this point
    CHECK(!exists(serial), "CreateOnActivate: no kernel device before Activate");
    io_service_t service = IO_OBJECT_NULL;
    dispatch_semaphore_t cancelled = dispatch_semaphore_create(0);
    IOHIDUserDeviceSetDispatchQueue(dev, dispatch_queue_create("hid_test.activate", DISPATCH_QUEUE_SERIAL));
    IOHIDUserDeviceSetCancelHandler(dev, ^{
        dispatch_semaphore_signal(cancelled);
    });
    IOHIDUserDeviceActivate(dev);
    for (int i = 0; i < 40 && (service = find(serial)) == IO_OBJECT_NULL; i++)
        usleep(50000);
    CHECK(service != IO_OBJECT_NULL, "CreateOnActivate: registered after Activate");
    if (service != IO_OBJECT_NULL)
        IOObjectRelease(service);
    IOHIDUserDeviceCancel(dev);
    dispatch_semaphore_wait(cancelled, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC));
    CFRelease(dev);
    CFRelease(serial);
}

int main(int argc, char **argv)
{
    char sb[64];
    snprintf(sb, sizeof(sb), "hid_test-%d", (int)getpid());
    CFStringRef serial = CFStringCreateWithCString(NULL, sb, kCFStringEncodingUTF8);
    CFMutableDictionaryRef props = properties(serial);

    IOHIDUserDeviceRef dev = IOHIDUserDeviceCreateWithProperties(NULL, props, 0);
    CFRelease(props);
    CHECK(dev != NULL, "device created");
    if (dev == NULL)
        DONE("IOHIDUserDevice");
    CHECK(CFGetTypeID(dev) == IOHIDUserDeviceGetTypeID(), "its type");
    CFTypeRef product = IOHIDUserDeviceCopyProperty(dev, CFSTR(kIOHIDProductKey));
    CHECK(product != NULL && CFEqual(product, CFSTR("hid_test keyboard")), "its product property");
    if (product)
        CFRelease(product);

    dispatch_queue_t q = dispatch_queue_create("hid_test", DISPATCH_QUEUE_SERIAL);
    dispatch_semaphore_t cancelled = dispatch_semaphore_create(0);
    // the LED output report: a keyboard with no LEDs to light takes it and does nothing
    IOHIDUserDeviceRegisterSetReportBlock(dev, ^IOReturn (IOHIDReportType type, uint32_t reportID,
        const uint8_t *report, CFIndex len) {
        (void)reportID;
        (void)report;
        return type == kIOHIDReportTypeOutput && len == 1 ? kIOReturnSuccess : kIOReturnUnsupported;
    });
    // the input report asked for: no keys down
    IOHIDUserDeviceRegisterGetReportBlock(dev, ^IOReturn (IOHIDReportType type, uint32_t reportID,
        uint8_t *report, CFIndex *len) {
        (void)reportID;
        if (type != kIOHIDReportTypeInput || *len < 8)
            return kIOReturnUnsupported;
        memset(report, 0, 8);
        *len = 8;
        return kIOReturnSuccess;
    });
    // without CreateOnActivate the kernel's device comes with the create; it is registered with Activate
    CHECK(exists(serial), "the kernel's device exists before Activate");
    io_service_t service = find(serial);
    CHECK(service == IO_OBJECT_NULL, "it is not registered before Activate");
    if (service != IO_OBJECT_NULL)
        IOObjectRelease(service);

    IOHIDUserDeviceSetDispatchQueue(dev, q);
    IOHIDUserDeviceSetCancelHandler(dev, ^{
        dispatch_semaphore_signal(cancelled);
    });
    IOHIDUserDeviceActivate(dev);

    service = IO_OBJECT_NULL;
    for (int i = 0; i < 40 && service == IO_OBJECT_NULL; i++) {
        service = find(serial);
        if (service == IO_OBJECT_NULL)
            usleep(50000);
    }
    CHECK(service != IO_OBJECT_NULL, "the kernel's IOHIDUserDevice is registered");

    if (argc > 2 && strcmp(argv[1], "type") == 0) {
        sleep(1);   // the event driver attaches
        type_text(dev, argv[2]);
    } else {
        uint8_t none[8] = { 0 };
        CHECK(IOHIDUserDeviceHandleReportWithTimeStamp(dev, mach_absolute_time(), none, sizeof(none)) ==
            kIOReturnSuccess, "input report");
    }

    if (service != IO_OBJECT_NULL) {
        // the HID stack takes it like any keyboard: IOHIDInterface, then IOHIDEventDriver on it
        bool driver = false;
        for (int i = 0; i < 40 && !driver; i++) {
            io_iterator_t it;
            if (IORegistryEntryCreateIterator(service, kIOServicePlane, kIORegistryIterateRecursively, &it) ==
                kIOReturnSuccess) {
                io_object_t o;
                while (!driver && (o = IOIteratorNext(it)) != IO_OBJECT_NULL) {
                    driver = IOObjectConformsTo(o, "IOHIDEventDriver");
                    IOObjectRelease(o);
                }
                IOObjectRelease(it);
            }
            if (!driver)
                usleep(50000);
        }
        CHECK(driver, "IOHIDEventDriver attached to it");
        IOObjectRelease(service);
    }

    IOHIDUserDeviceCancel(dev);
    CHECK(dispatch_semaphore_wait(cancelled, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC)) == 0,
        "cancel handler ran");
    CFRelease(dev);
    service = find(serial);
    for (int i = 0; i < 40 && service != IO_OBJECT_NULL; i++) {
        IOObjectRelease(service);
        usleep(50000);
        service = find(serial);
    }
    CHECK(service == IO_OBJECT_NULL, "the kernel's device is gone");
    CFRelease(serial);

    if (argc <= 2)
        create_on_activate();
    DONE("IOHIDUserDevice");
}
