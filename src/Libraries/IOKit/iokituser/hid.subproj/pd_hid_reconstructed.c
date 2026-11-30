/*
 * Definitions hid.subproj references but the IOKitUser drop does not provide.
 */

#include <stdint.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOTypes.h>
#include <IOKit/hid/IOHIDDeviceTypes.h>
#include <dispatch/dispatch.h>

/*
 * Debug tracing bitmask, referenced by IOHIDLibPrivate.c but defined in one of
 * the drop's stripped sources. Off: the trace/perf paths it gates need the
 * event system, which is not here either.
 */
uint32_t gIOHIDDebugConfig = 0;

typedef struct __IOHIDUserDevice *IOHIDUserDeviceRef;
typedef IOReturn (^IOHIDUserDeviceGetReportBlock)(IOHIDReportType, uint32_t, uint8_t *, CFIndex *);
typedef IOReturn (^IOHIDUserDeviceSetReportBlock)(IOHIDReportType, uint32_t, const uint8_t *, CFIndex);

/* There is no userspace virtual HID provider. Report device creation failure
 * so callers can continue with their normal physical-device path. */
IOHIDUserDeviceRef
IOHIDUserDeviceCreateWithProperties(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options)
{
    (void)allocator;
    (void)properties;
    (void)options;
    return NULL;
}

void IOHIDUserDeviceActivate(IOHIDUserDeviceRef device) { (void)device; }
void IOHIDUserDeviceCancel(IOHIDUserDeviceRef device) { (void)device; }

void
IOHIDUserDeviceSetDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
    (void)device;
    (void)queue;
}

void
IOHIDUserDeviceSetCancelHandler(IOHIDUserDeviceRef device, dispatch_block_t handler)
{
    (void)device;
    (void)handler;
}

void
IOHIDUserDeviceRegisterGetReportBlock(IOHIDUserDeviceRef device, IOHIDUserDeviceGetReportBlock block)
{
    (void)device;
    (void)block;
}

void
IOHIDUserDeviceRegisterSetReportBlock(IOHIDUserDeviceRef device, IOHIDUserDeviceSetReportBlock block)
{
    (void)device;
    (void)block;
}

IOReturn
IOHIDUserDeviceHandleReportWithTimeStamp(IOHIDUserDeviceRef device, uint64_t timestamp, const uint8_t *report, CFIndex length)
{
    (void)device;
    (void)timestamp;
    (void)report;
    (void)length;
    return kIOReturnNoDevice;
}
