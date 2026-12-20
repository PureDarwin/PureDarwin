// bthid.c - the system's side of a HID device: an IOHIDUserDevice per connected peripheral
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hidsystem/IOHIDUserDevice.h>
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>

#include "pdbt.h"

#define MAX_DEVICES (MYNEWT_VAL(BLE_MAX_CONNECTIONS) * PDBT_HID_MAX_SERVICES)

// the longest a set report waits for the peripheral's write response
#define SET_REPORT_TIMEOUT_MS 1000

// used on the host's thread only
static IOHIDUserDeviceRef devices[MAX_DEVICES];
static dispatch_queue_t hid_queue;
static void (*output_cb)(int, uint8_t, uint8_t, const uint8_t *, size_t, void *);

// a set report on its way to the peripheral; the waiter on hid_queue and the host's side each hold
// a reference, the result is the host's to give
struct output {
	atomic_int refs;
	dispatch_semaphore_t done;
	IOReturn result;
	IOHIDUserDeviceRef dev;     // retained: the slot's device is this one, not a later one
	int id;
	uint8_t type, report_id;
	size_t len;
	uint8_t data[];
};

static void
output_put(struct output *o)
{
	if (atomic_fetch_sub(&o->refs, 1) == 1) {
		CFRelease(o->dev);
		dispatch_release(o->done);
		free(o);
	}
}

void
bthid_output_done(void *ctx, int status)
{
	struct output *o = ctx;

	o->result = status == 0 ? kIOReturnSuccess : status == -ENOENT ? kIOReturnUnsupported :
	    status == -ENXIO ? kIOReturnNotAttached : kIOReturnIOError;
	dispatch_semaphore_signal(o->done);
	output_put(o);
}

// on the host's thread: the device may have gone and its slot been taken since
static void
deliver(void *arg)
{
	struct output *o = arg;

	if (output_cb != NULL && devices[o->id] == o->dev)
		output_cb(o->id, o->type, o->report_id, o->data, o->len, o);
	else
		bthid_output_done(o, -ENXIO);
}

// output and feature reports (keyboard LEDs) come in on hid_queue, are written from the host's
// thread, and are answered with the peripheral's response
static IOReturn
set_report(IOHIDUserDeviceRef dev, int id, IOHIDReportType type, uint32_t reportID, const uint8_t *report,
    CFIndex reportLength)
{
	struct output *o;

	if (reportLength < 0 || reportLength > PDBT_HID_MAX_REPORT)
		return kIOReturnBadArgument;
	if ((o = malloc(sizeof(*o) + (size_t)reportLength)) == NULL)
		return kIOReturnNoMemory;
	if ((o->done = dispatch_semaphore_create(0)) == NULL) {
		free(o);
		return kIOReturnNoMemory;
	}
	atomic_init(&o->refs, 2);
	o->result = kIOReturnTimeout;
	o->dev = (IOHIDUserDeviceRef)CFRetain(dev);
	o->id = id;
	o->type = (uint8_t)type;
	o->report_id = (uint8_t)reportID;
	o->len = (size_t)reportLength;
	memcpy(o->data, report, o->len);
	pdbt_post(deliver, o);
	IOReturn r = dispatch_semaphore_wait(o->done,
	    dispatch_time(DISPATCH_TIME_NOW, SET_REPORT_TIMEOUT_MS * NSEC_PER_MSEC)) == 0 ? o->result : kIOReturnTimeout;
	output_put(o);
	return r;
}

static void
resource_matched(void *sem, io_iterator_t it)
{
	io_object_t o;
	bool any = false;

	while ((o = IOIteratorNext(it)) != IO_OBJECT_NULL) {
		IOObjectRelease(o);
		any = true;
	}
	if (any)
		dispatch_semaphore_signal(sem);
}

static void
drained(void *ctx)
{
	(void)ctx;
}

// IOHIDResource is published with IOBSD: a daemon started before that waits for it to be matched
int
bthid_open(void)
{
	dispatch_semaphore_t sem = dispatch_semaphore_create(0);
	dispatch_queue_t q = dispatch_queue_create("org.puredarwin.pdbluetoothd.hidmatch", DISPATCH_QUEUE_SERIAL);
	IONotificationPortRef port = IONotificationPortCreate(kIOMainPortDefault);
	io_iterator_t it = IO_OBJECT_NULL;
	int r = 0;

	if (sem == NULL || q == NULL || port == NULL) {
		r = -ENOMEM;
		goto out;
	}
	IONotificationPortSetDispatchQueue(port, q);
	if (IOServiceAddMatchingNotification(port, kIOMatchedNotification, IOServiceMatching("IOHIDResource"),
	    resource_matched, sem, &it) != kIOReturnSuccess) {
		r = -ENXIO;
		goto out;
	}
	// arms the notification and takes what is there already
	resource_matched(sem, it);
	if (dispatch_semaphore_wait(sem, DISPATCH_TIME_NOW) != 0) {
		pdbt_log("waiting for IOHIDResource\n");
		dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
	}
	hid_queue = dispatch_queue_create("org.puredarwin.pdbluetoothd.hid", DISPATCH_QUEUE_SERIAL);
	if (hid_queue == NULL)
		r = -ENOMEM;
out:
	if (it != IO_OBJECT_NULL)
		IOObjectRelease(it);
	if (port != NULL)
		IONotificationPortDestroy(port);
	// a notification already on the queue still uses the semaphore: it runs before they go
	if (q != NULL) {
		dispatch_sync_f(q, NULL, drained);
		dispatch_release(q);
	}
	if (sem != NULL)
		dispatch_release(sem);
	return r;
}

void
bthid_output_cb(void (*cb)(int, uint8_t, uint8_t, const uint8_t *, size_t, void *))
{
	output_cb = cb;
}

static void
set_number(CFMutableDictionaryRef d, CFStringRef key, int64_t v)
{
	CFNumberRef n = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt64Type, &v);

	if (n != NULL) {
		CFDictionarySetValue(d, key, n);
		CFRelease(n);
	}
}

static void
set_string(CFMutableDictionaryRef d, CFStringRef key, const char *s)
{
	CFStringRef v;

	if (s == NULL || s[0] == 0)
		return;
	v = CFStringCreateWithCString(kCFAllocatorDefault, s, kCFStringEncodingUTF8);
	if (v != NULL) {
		CFDictionarySetValue(d, key, v);
		CFRelease(v);
	}
}

int
bthid_create(const uint8_t *map, size_t len, uint16_t vendor, uint16_t product, uint16_t version,
    uint16_t source, uint32_t location, const char *name, const char *serial)
{
	int id;

	if (hid_queue == NULL)
		return -ENXIO;
	for (id = 0; id < MAX_DEVICES && devices[id] != NULL; id++)
		;
	if (id == MAX_DEVICES)
		return -ENOSPC;

	CFMutableDictionaryRef props = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDataRef descriptor = CFDataCreate(kCFAllocatorDefault, map, (CFIndex)len);
	if (props == NULL || descriptor == NULL) {
		if (props != NULL)
			CFRelease(props);
		if (descriptor != NULL)
			CFRelease(descriptor);
		return -ENOMEM;
	}
	CFDictionarySetValue(props, CFSTR(kIOHIDReportDescriptorKey), descriptor);
	CFRelease(descriptor);
	set_number(props, CFSTR(kIOHIDVendorIDKey), vendor);
	set_number(props, CFSTR(kIOHIDProductIDKey), product);
	set_number(props, CFSTR(kIOHIDVersionNumberKey), version);
	set_number(props, CFSTR(kIOHIDVendorIDSourceKey), source);
	set_number(props, CFSTR(kIOHIDLocationIDKey), location);
	set_string(props, CFSTR(kIOHIDTransportKey), kIOHIDTransportBluetoothLowEnergyValue);
	set_string(props, CFSTR(kIOHIDProductKey), name);
	set_string(props, CFSTR(kIOHIDSerialNumberKey), serial);

	IOHIDUserDeviceRef dev = IOHIDUserDeviceCreateWithProperties(kCFAllocatorDefault, props, 0);
	CFRelease(props);
	if (dev == NULL)
		return -EIO;
	IOHIDUserDeviceRegisterSetReportBlock(dev, ^IOReturn (IOHIDReportType type, uint32_t reportID,
	    const uint8_t *report, CFIndex reportLength) {
		return set_report(dev, id, type, reportID, report, reportLength);
	});
	// the last reference goes once the device is cancelled, after its last request
	IOHIDUserDeviceSetCancelHandler(dev, ^{
		CFRelease(dev);
	});
	IOHIDUserDeviceSetDispatchQueue(dev, hid_queue);
	IOHIDUserDeviceActivate(dev);
	devices[id] = dev;
	return id;
}

int
bthid_input(int id, const uint8_t *report, size_t len)
{
	if (id < 0 || id >= MAX_DEVICES || devices[id] == NULL)
		return -ENXIO;
	IOReturn r = IOHIDUserDeviceHandleReportWithTimeStamp(devices[id], mach_absolute_time(), report, (CFIndex)len);
	return r == kIOReturnSuccess ? 0 : -EIO;
}

void
bthid_destroy(int id)
{
	if (id < 0 || id >= MAX_DEVICES || devices[id] == NULL)
		return;
	// released by its cancel handler
	IOHIDUserDeviceCancel(devices[id]);
	devices[id] = NULL;
}
