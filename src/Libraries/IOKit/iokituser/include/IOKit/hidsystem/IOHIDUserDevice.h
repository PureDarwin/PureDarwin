/*
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 * Copyright (c) 2026 The PureDarwin Project
 *
 * IOHIDUserDevice: a HID device in the kernel whose driver is this process. The kernel side is
 * IOHIDFamily's IOHIDResource; reports go down with IOHIDUserDeviceHandleReport*, get/set report
 * requests from the HID stack come back to the report blocks on the device's dispatch queue.
 */

#ifndef _IOKIT_HIDSYSTEM_IOHIDUSERDEVICE_H
#define _IOKIT_HIDSYSTEM_IOHIDUSERDEVICE_H

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <dispatch/dispatch.h>

__BEGIN_DECLS

CF_ASSUME_NONNULL_BEGIN
CF_IMPLICIT_BRIDGING_ENABLED

typedef struct CF_BRIDGED_TYPE(id) __IOHIDUserDevice * IOHIDUserDeviceRef;

/* IOHIDUserDeviceOptionsCreateOnActivate: the kernel device is created by IOHIDUserDeviceActivate,
 * not by IOHIDUserDeviceCreateWithProperties */
typedef CF_OPTIONS(IOOptionBits, IOHIDUserDeviceOptions) {
    IOHIDUserDeviceOptionsCreateOnActivate = 1 << 0,
};

/* a set report request: report holds reportLength bytes for the device */
typedef IOReturn (^IOHIDUserDeviceSetReportBlock)(IOHIDReportType type, uint32_t reportID,
    const uint8_t * report, CFIndex reportLength);

/* a get report request: fill report, at most *reportLength bytes, and set *reportLength */
typedef IOReturn (^IOHIDUserDeviceGetReportBlock)(IOHIDReportType type, uint32_t reportID,
    uint8_t * report, CFIndex * reportLength);

CF_EXPORT
CFTypeID IOHIDUserDeviceGetTypeID(void);

/* properties: the device's IOHIDKeys.h properties, kIOHIDReportDescriptorKey among them;
 * options: IOHIDUserDeviceOptions */
CF_EXPORT
IOHIDUserDeviceRef _Nullable IOHIDUserDeviceCreateWithProperties(CFAllocatorRef _Nullable allocator,
    CFDictionaryRef properties, IOOptionBits options);

CF_EXPORT
CFTypeRef _Nullable IOHIDUserDeviceCopyProperty(IOHIDUserDeviceRef device, CFStringRef key);

CF_EXPORT
Boolean IOHIDUserDeviceSetProperty(IOHIDUserDeviceRef device, CFStringRef key, CFTypeRef property);

/* the queue the report blocks and the cancel handler run on; set it before IOHIDUserDeviceActivate */
CF_EXPORT
void IOHIDUserDeviceSetDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue);

CF_EXPORT
void IOHIDUserDeviceSetCancelHandler(IOHIDUserDeviceRef device, dispatch_block_t handler);

/* starts the device: requests reach the blocks from now on, and the HID stack matches on it */
CF_EXPORT
void IOHIDUserDeviceActivate(IOHIDUserDeviceRef device);

/* removes the device; the cancel handler runs once no block is running any more */
CF_EXPORT
void IOHIDUserDeviceCancel(IOHIDUserDeviceRef device);

/* register before IOHIDUserDeviceActivate */
CF_EXPORT
void IOHIDUserDeviceRegisterGetReportBlock(IOHIDUserDeviceRef device, IOHIDUserDeviceGetReportBlock block);

CF_EXPORT
void IOHIDUserDeviceRegisterSetReportBlock(IOHIDUserDeviceRef device, IOHIDUserDeviceSetReportBlock block);

/* an input report; timestamp is mach_absolute_time() based */
CF_EXPORT
IOReturn IOHIDUserDeviceHandleReportWithTimeStamp(IOHIDUserDeviceRef device, uint64_t timestamp,
    const uint8_t * report, CFIndex reportLength);

CF_IMPLICIT_BRIDGING_DISABLED
CF_ASSUME_NONNULL_END

__END_DECLS

#endif /* _IOKIT_HIDSYSTEM_IOHIDUSERDEVICE_H */
