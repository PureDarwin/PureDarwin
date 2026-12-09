/*
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 * Copyright (c) 2026 The PureDarwin Project
 *
 * IOHIDUserDevice over IOHIDFamily's IOHIDResource user client (IOHIDResourceUserClient.h):
 * the device is created from its serialized properties, input reports go down with the
 * HandleReport method, and the kernel queues get/set report requests in a shared IODataQueue
 * whose data-available message wakes us; each is answered with PostReportResponse.
 */

#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRuntime.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IODataQueueClient.h>
#include <IOKit/IOCFSerialize.h>
#include <IOKit/hid/IOHIDResourceUserClient.h>
#include <IOKit/hid/IOHIDPrivateKeys.h>
#include <IOKit/hidsystem/IOHIDUserDevice.h>
#include <IOKit/hid/IOHIDUserDevice.h>
#include <IOKit/hid/IOHIDLibPrivate.h>
#include <dispatch/dispatch.h>
#include <Block.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// the largest get report reply: the kernel takes the reply inline only, and inline is 4 KB
#define kIOHIDUserDeviceMaxReport 4096

enum {
    kStateCreated   = 1 << 0,   // the kernel device exists
    kStateActive    = 1 << 1,   // requests are being served
    kStateCancelled = 1 << 2,
};

typedef struct __IOHIDUserDevice {
    CFRuntimeBase                   base;

    io_service_t                    resource;       // IOHIDResource
    io_connect_t                    connect;
    CFDictionaryRef                 properties;
    IOOptionBits                    options;        // IOHIDUserDeviceOptions
    IOOptionBits                    createOptions;  // the kernel's kIOHIDUserDeviceCreateOption*
    uint32_t                        state;

    // the request queue the kernel fills, and the port its data-available messages come to
    IODataQueueMemory *             queue;
    mach_vm_address_t               queueAddress;
    mach_vm_size_t                  queueSize;
    mach_port_t                     queuePort;

    // run loop scheduling (the older API)
    CFMachPortRef                   cfPort;
    CFRunLoopSourceRef              runLoopSource;

    // dispatch scheduling
    dispatch_queue_t                dispatchQueue;
    dispatch_queue_t                serveQueue;     // serial, on dispatchQueue: one dequeuer at a time
    dispatch_source_t               dispatchSource;
    dispatch_block_t                cancelHandler;

    // completions of the asynchronous HandleReport; each one waiting holds a reference to the device
    IONotificationPortRef           asyncPort;

    // the requests' handlers: the blocks, or the older callbacks
    IOHIDUserDeviceGetReportBlock   getReportBlock;
    IOHIDUserDeviceSetReportBlock   setReportBlock;
    IOHIDUserDeviceReportCallback   getReport;
    void *                          getReportRefcon;
    IOHIDUserDeviceReportWithReturnLengthCallback getReportWithLength;
    void *                          getReportWithLengthRefcon;
    IOHIDUserDeviceReportCallback   setReport;
    void *                          setReportRefcon;

    uint8_t *                       buffer;         // get report replies
} __IOHIDUserDevice;

// Cancel may come from any thread while the device's queue serves requests
static inline uint32_t
__IOHIDUserDeviceState(IOHIDUserDeviceRef device)
{
    return __atomic_load_n(&device->state, __ATOMIC_ACQUIRE);
}

// the state before
static inline uint32_t
__IOHIDUserDeviceStateSet(IOHIDUserDeviceRef device, uint32_t bits)
{
    return __atomic_fetch_or(&device->state, bits, __ATOMIC_ACQ_REL);
}

static inline void
__IOHIDUserDeviceStateClear(IOHIDUserDeviceRef device, uint32_t bits)
{
    __atomic_fetch_and(&device->state, ~bits, __ATOMIC_ACQ_REL);
}

// an asynchronous HandleReport waiting for its completion
typedef struct __IOHIDUserDeviceAsyncContext {
    IOHIDUserDeviceRef device;
    IOHIDUserDeviceHandleReportAsyncCallback callback;
    void *refcon;
} __IOHIDUserDeviceAsyncContext;

static void __IOHIDUserDeviceFinalize(CFTypeRef object);

static const CFRuntimeClass __IOHIDUserDeviceClass = {
    0,                          // version
    "IOHIDUserDevice",          // className
    NULL,                       // init
    NULL,                       // copy
    __IOHIDUserDeviceFinalize,  // finalize
    NULL,                       // equal
    NULL,                       // hash
    NULL,                       // copyFormattingDesc
    NULL,                       // copyDebugDesc
    NULL,                       // reclaim
    NULL,                       // refcount
    0                           // requiredAlignment
};

static pthread_once_t __deviceTypeInit = PTHREAD_ONCE_INIT;
static CFTypeID __kIOHIDUserDeviceTypeID = _kCFRuntimeNotATypeID;

static void
__IOHIDUserDeviceRegister(void)
{
    __kIOHIDUserDeviceTypeID = _CFRuntimeRegisterClass(&__IOHIDUserDeviceClass);
}

CFTypeID
IOHIDUserDeviceGetTypeID(void)
{
    pthread_once(&__deviceTypeInit, __IOHIDUserDeviceRegister);
    return __kIOHIDUserDeviceTypeID;
}

//------------------------------------------------------------------------------
// the kernel device
//------------------------------------------------------------------------------

static IOReturn
__IOHIDUserDeviceCreateKernelDevice(IOHIDUserDeviceRef device)
{
    CFDataRef data = IOCFSerialize(device->properties, kNilOptions);
    if (data == NULL)
        return kIOReturnNoMemory;

    // the kernel unserializes it as a C string, so the NUL goes with it
    CFIndex length = CFDataGetLength(data);
    char *xml = malloc((size_t)length + 1);
    if (xml == NULL) {
        CFRelease(data);
        return kIOReturnNoMemory;
    }
    memcpy(xml, CFDataGetBytePtr(data), (size_t)length);
    xml[length] = '\0';
    CFRelease(data);

    uint64_t options = device->createOptions;
    IOReturn ret = IOConnectCallMethod(device->connect, kIOHIDResourceDeviceUserClientMethodCreate,
        &options, 1, xml, (size_t)length + 1, NULL, NULL, NULL, NULL);
    free(xml);
    if (ret == kIOReturnSuccess)
        __IOHIDUserDeviceStateSet(device, kStateCreated);
    return ret;
}

static IOReturn
__IOHIDUserDeviceMapQueue(IOHIDUserDeviceRef device)
{
    IOReturn ret = IOConnectMapMemory64(device->connect, 0, mach_task_self(), &device->queueAddress,
        &device->queueSize, kIOMapAnywhere);
    if (ret != kIOReturnSuccess)
        return ret;
    device->queue = (IODataQueueMemory *)(uintptr_t)device->queueAddress;

    device->queuePort = IODataQueueAllocateNotificationPort();
    if (device->queuePort == MACH_PORT_NULL)
        return kIOReturnNoResources;
    return IOConnectSetNotificationPort(device->connect, 0, device->queuePort, 0);
}

static IOHIDUserDeviceRef
__IOHIDUserDeviceCreate(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options,
    IOOptionBits createOptions)
{
    if (properties == NULL)
        return NULL;

    CFIndex size = sizeof(__IOHIDUserDevice) - sizeof(CFRuntimeBase);
    IOHIDUserDeviceRef device = (IOHIDUserDeviceRef)_CFRuntimeCreateInstance(allocator,
        IOHIDUserDeviceGetTypeID(), size, NULL);
    if (device == NULL)
        return NULL;
    memset((uint8_t *)device + sizeof(CFRuntimeBase), 0, (size_t)size);

    device->properties = CFDictionaryCreateCopy(allocator, properties);
    device->options = options;
    device->createOptions = createOptions;
    device->buffer = malloc(kIOHIDUserDeviceMaxReport);

    device->resource = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOHIDResource"));
    if (device->properties == NULL || device->buffer == NULL || device->resource == IO_OBJECT_NULL)
        goto fail;
    if (IOServiceOpen(device->resource, mach_task_self(), kIOHIDResourceUserClientTypeDevice,
            &device->connect) != kIOReturnSuccess)
        goto fail;
    if (__IOHIDUserDeviceMapQueue(device) != kIOReturnSuccess)
        goto fail;
    if ((options & IOHIDUserDeviceOptionsCreateOnActivate) == 0 &&
        __IOHIDUserDeviceCreateKernelDevice(device) != kIOReturnSuccess)
        goto fail;
    return device;

fail:
    CFRelease(device);
    return NULL;
}

static void
__IOHIDUserDeviceFinalize(CFTypeRef object)
{
    IOHIDUserDeviceRef device = (IOHIDUserDeviceRef)object;

    if (device->dispatchSource != NULL) {
        dispatch_source_cancel(device->dispatchSource);
        dispatch_release(device->dispatchSource);
    }
    if (device->serveQueue != NULL)
        dispatch_release(device->serveQueue);
    if (device->dispatchQueue != NULL)
        dispatch_release(device->dispatchQueue);
    if (device->cancelHandler != NULL)
        Block_release(device->cancelHandler);
    if (device->getReportBlock != NULL)
        Block_release(device->getReportBlock);
    if (device->setReportBlock != NULL)
        Block_release(device->setReportBlock);
    if (device->runLoopSource != NULL) {
        CFRunLoopSourceInvalidate(device->runLoopSource);
        CFRelease(device->runLoopSource);
    }
    if (device->cfPort != NULL) {
        CFMachPortInvalidate(device->cfPort);
        CFRelease(device->cfPort);
    }
    if (device->asyncPort != NULL)
        IONotificationPortDestroy(device->asyncPort);
    if (device->connect != IO_OBJECT_NULL) {
        if (__IOHIDUserDeviceState(device) & kStateCreated)
            IOConnectCallScalarMethod(device->connect, kIOHIDResourceDeviceUserClientMethodTerminate,
                NULL, 0, NULL, NULL);
        if (device->queueAddress != 0)
            IOConnectUnmapMemory64(device->connect, 0, mach_task_self(), device->queueAddress);
        IOServiceClose(device->connect);
    }
    if (device->queuePort != MACH_PORT_NULL)
        mach_port_mod_refs(mach_task_self(), device->queuePort, MACH_PORT_RIGHT_RECEIVE, -1);
    if (device->resource != IO_OBJECT_NULL)
        IOObjectRelease(device->resource);
    if (device->properties != NULL)
        CFRelease(device->properties);
    free(device->buffer);
}

//------------------------------------------------------------------------------
// get and set report requests
//------------------------------------------------------------------------------

static void
__IOHIDUserDeviceAnswer(IOHIDUserDeviceRef device, uint64_t token, IOReturn result,
    const void *report, size_t length)
{
    uint64_t in[kIOHIDResourceUserClientResponseIndexCount];
    in[kIOHIDResourceUserClientResponseIndexResult] = (uint64_t)result;
    in[kIOHIDResourceUserClientResponseIndexToken] = token;
    IOConnectCallMethod(device->connect, kIOHIDResourceDeviceUserClientMethodPostReportResponse,
        in, kIOHIDResourceUserClientResponseIndexCount, report, length, NULL, NULL, NULL, NULL);
}

static void
__IOHIDUserDeviceRequest(IOHIDUserDeviceRef device, const IOHIDResourceDataQueueHeader *header,
    const uint8_t *data, size_t dataLength)
{
    IOReturn ret = kIOReturnUnsupported;

    if (header->direction == kIOHIDResourceReportDirectionOut) {
        if (device->setReportBlock != NULL)
            ret = device->setReportBlock(header->type, header->reportID, data, (CFIndex)dataLength);
        else if (device->setReport != NULL)
            ret = device->setReport(device->setReportRefcon, header->type, header->reportID, (uint8_t *)data,
                (CFIndex)dataLength);
        __IOHIDUserDeviceAnswer(device, header->token, ret, NULL, 0);
        return;
    }

    // the room the requester has; a handler may answer with less, not more
    const CFIndex room = header->length < kIOHIDUserDeviceMaxReport ? header->length : kIOHIDUserDeviceMaxReport;
    CFIndex length = room;
    if (device->getReportBlock != NULL)
        ret = device->getReportBlock(header->type, header->reportID, device->buffer, &length);
    else if (device->getReportWithLength != NULL)
        ret = device->getReportWithLength(device->getReportWithLengthRefcon, header->type, header->reportID,
            device->buffer, &length);
    else if (device->getReport != NULL)
        ret = device->getReport(device->getReportRefcon, header->type, header->reportID, device->buffer, length);
    if (ret == kIOReturnSuccess && (length < 0 || length > room))
        ret = kIOReturnOverrun;
    if (ret != kIOReturnSuccess)
        length = 0;
    __IOHIDUserDeviceAnswer(device, header->token, ret, length ? device->buffer : NULL, (size_t)length);
}

// drains the request queue; runs on the device's dispatch queue or run loop
static void
__IOHIDUserDeviceServeQueue(IOHIDUserDeviceRef device)
{
    IODataQueueEntry *entry;

    while ((entry = IODataQueuePeek(device->queue)) != NULL) {
        if (entry->size >= sizeof(IOHIDResourceDataQueueHeader)) {
            // queue entries are 4-byte aligned, the header's token needs 8
            IOHIDResourceDataQueueHeader header;
            memcpy(&header, entry->data, sizeof(header));
            size_t dataLength = entry->size - sizeof(header);
            if (dataLength > header.length)
                dataLength = header.length;
            __IOHIDUserDeviceRequest(device, &header, entry->data + sizeof(header), dataLength);
        }
        IODataQueueDequeue(device->queue, NULL, NULL);
    }
}

static void
__IOHIDUserDeviceMachPortCallback(CFMachPortRef port __unused, void *msg __unused, CFIndex size __unused,
    void *info)
{
    __IOHIDUserDeviceServeQueue((IOHIDUserDeviceRef)info);
}

static void
__IOHIDUserDeviceDispatchEvent(void *context)
{
    IOHIDUserDeviceRef device = context;
    // take the data-available message off the port, then serve what is queued
    struct {
        mach_msg_header_t header;
        mach_msg_trailer_t trailer;
    } msg;
    while (mach_msg(&msg.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(msg), device->queuePort, 0,
               MACH_PORT_NULL) == MACH_MSG_SUCCESS)
        ;
    __IOHIDUserDeviceServeQueue(device);
}

// the serve Activate asks for, with the reference Activate took for it
static void
__IOHIDUserDeviceDispatchFirst(void *context)
{
    __IOHIDUserDeviceDispatchEvent(context);
    CFRelease((IOHIDUserDeviceRef)context);
}

// the source's reference goes; the client's handler runs for a Cancel, not for an unschedule. An
// unschedule's source and a Cancel right after it may both get here, on a concurrent queue at once:
// whichever takes the handler runs it, once
static void
__IOHIDUserDeviceDispatchCancel(void *context)
{
    IOHIDUserDeviceRef device = context;
    if (__IOHIDUserDeviceState(device) & kStateCancelled) {
        dispatch_block_t handler = (dispatch_block_t)__atomic_exchange_n((void **)&device->cancelHandler, NULL,
            __ATOMIC_ACQ_REL);
        if (handler != NULL) {
            handler();
            Block_release(handler);
        }
    }
    CFRelease(device);
}

static IOReturn
__IOHIDUserDeviceStart(IOHIDUserDeviceRef device)
{
    if (!(__IOHIDUserDeviceState(device) & kStateCreated)) {
        IOReturn ret = __IOHIDUserDeviceCreateKernelDevice(device);
        if (ret != kIOReturnSuccess)
            return ret;
    }
    // created with StartWhenScheduled (now or by the create above), it is registered here
    if (device->createOptions & kIOHIDUserDeviceCreateOptionStartWhenScheduled) {
        IOReturn ret = IOConnectCallScalarMethod(device->connect,
            kIOHIDResourceDeviceUserClientMethodRegisterService, NULL, 0, NULL, NULL);
        if (ret != kIOReturnSuccess)
            return ret;
    }
    __IOHIDUserDeviceStateSet(device, kStateActive);
    return kIOReturnSuccess;
}

//------------------------------------------------------------------------------
// IOHIDUserDevice API
//------------------------------------------------------------------------------

IOHIDUserDeviceRef
IOHIDUserDeviceCreateWithProperties(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options)
{
    // the device is registered with the HID stack once Activate has the callbacks in place
    return __IOHIDUserDeviceCreate(allocator, properties, options,
        kIOHIDUserDeviceCreateOptionStartWhenScheduled);
}

IOHIDUserDeviceRef
IOHIDUserDeviceCreateWithOptions(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options)
{
    return __IOHIDUserDeviceCreate(allocator, properties, 0, options);
}

IOHIDUserDeviceRef
IOHIDUserDeviceCreate(CFAllocatorRef allocator, CFDictionaryRef properties)
{
    return __IOHIDUserDeviceCreate(allocator, properties, 0, 0);
}

io_service_t
IOHIDUserDeviceCopyService(IOHIDUserDeviceRef device)
{
    io_service_t service = IO_OBJECT_NULL;
    // the user client's service is the IOHIDUserDevice it created
    if (!(__IOHIDUserDeviceState(device) & kStateCreated) ||
        IOConnectGetService(device->connect, &service) != kIOReturnSuccess)
        return IO_OBJECT_NULL;
    return service;
}

CFTypeRef
IOHIDUserDeviceCopyProperty(IOHIDUserDeviceRef device, CFStringRef key)
{
    io_service_t service = IOHIDUserDeviceCopyService(device);
    if (service != IO_OBJECT_NULL) {
        CFTypeRef value = IORegistryEntryCreateCFProperty(service, key, kCFAllocatorDefault, 0);
        IOObjectRelease(service);
        return value;
    }
    CFTypeRef value = CFDictionaryGetValue(device->properties, key);
    return value != NULL ? CFRetain(value) : NULL;
}

Boolean
IOHIDUserDeviceSetProperty(IOHIDUserDeviceRef device, CFStringRef key, CFTypeRef property)
{
    return IOConnectSetCFProperty(device->connect, key, property) == kIOReturnSuccess;
}

void
IOHIDUserDeviceRegisterGetReportBlock(IOHIDUserDeviceRef device, IOHIDUserDeviceGetReportBlock block)
{
    if (__IOHIDUserDeviceState(device) & kStateActive)
        return;
    if (device->getReportBlock != NULL)
        Block_release(device->getReportBlock);
    device->getReportBlock = block != NULL ? Block_copy(block) : NULL;
}

void
IOHIDUserDeviceRegisterSetReportBlock(IOHIDUserDeviceRef device, IOHIDUserDeviceSetReportBlock block)
{
    if (__IOHIDUserDeviceState(device) & kStateActive)
        return;
    if (device->setReportBlock != NULL)
        Block_release(device->setReportBlock);
    device->setReportBlock = block != NULL ? Block_copy(block) : NULL;
}

// the older callbacks: a get report callback without a length to give back answers the length asked for
void
IOHIDUserDeviceRegisterGetReportCallback(IOHIDUserDeviceRef device, IOHIDUserDeviceReportCallback callback,
    void *refcon)
{
    if (__IOHIDUserDeviceState(device) & kStateActive)
        return;
    device->getReport = callback;
    device->getReportRefcon = refcon;
}

void
IOHIDUserDeviceRegisterGetReportWithReturnLengthCallback(IOHIDUserDeviceRef device,
    IOHIDUserDeviceReportWithReturnLengthCallback callback, void *refcon)
{
    if (__IOHIDUserDeviceState(device) & kStateActive)
        return;
    device->getReportWithLength = callback;
    device->getReportWithLengthRefcon = refcon;
}

void
IOHIDUserDeviceRegisterSetReportCallback(IOHIDUserDeviceRef device, IOHIDUserDeviceReportCallback callback,
    void *refcon)
{
    if (__IOHIDUserDeviceState(device) & kStateActive)
        return;
    device->setReport = callback;
    device->setReportRefcon = refcon;
}

void
IOHIDUserDeviceSetDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
    if (queue == NULL) {
        IOHIDLogError("IOHIDUserDeviceSetDispatchQueue: no queue");
        return;
    }
    if (device->dispatchQueue != NULL || (__IOHIDUserDeviceState(device) & kStateActive))
        return;
    dispatch_retain(queue);
    device->dispatchQueue = queue;
}

void
IOHIDUserDeviceSetCancelHandler(IOHIDUserDeviceRef device, dispatch_block_t handler)
{
    if (device->cancelHandler != NULL || (__IOHIDUserDeviceState(device) & kStateActive))
        return;
    device->cancelHandler = Block_copy(handler);
}

void
IOHIDUserDeviceActivate(IOHIDUserDeviceRef device)
{
    if (device->dispatchQueue == NULL || (__IOHIDUserDeviceState(device) & (kStateActive | kStateCancelled)))
        return;

    // the client's queue may be concurrent; the requests are served one at a time
    if (device->serveQueue == NULL) {
        device->serveQueue = dispatch_queue_create("IOHIDUserDevice", DISPATCH_QUEUE_SERIAL);
        if (device->serveQueue == NULL)
            return;
        dispatch_set_target_queue(device->serveQueue, device->dispatchQueue);
    }
    // the kernel device first: what fails there leaves the device inactive, with nothing to serve;
    // a request it queues meanwhile waits on the port for the source
    IOReturn ret = __IOHIDUserDeviceStart(device);
    if (ret != kIOReturnSuccess) {
        IOHIDLogError("IOHIDUserDeviceActivate: the kernel device did not start: 0x%x", ret);
        return;
    }
    device->dispatchSource = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV, device->queuePort, 0,
        device->serveQueue);
    if (device->dispatchSource == NULL) {
        IOHIDLogError("IOHIDUserDeviceActivate: no dispatch source");
        __IOHIDUserDeviceStateClear(device, kStateActive);
        return;
    }
    CFRetain(device);   // the source's; given back by its cancel handler
    dispatch_set_context(device->dispatchSource, device);
    dispatch_source_set_event_handler_f(device->dispatchSource, __IOHIDUserDeviceDispatchEvent);
    dispatch_source_set_cancel_handler_f(device->dispatchSource, __IOHIDUserDeviceDispatchCancel);

    if (device->asyncPort == NULL)
        device->asyncPort = IONotificationPortCreate(kIOMainPortDefault);
    if (device->asyncPort != NULL)
        IONotificationPortSetDispatchQueue(device->asyncPort, device->dispatchQueue);

    dispatch_resume(device->dispatchSource);
    // a request queued before the source started has already sent its message, which the source
    // takes; serve the queue once anyway so nothing waits for a second one
    CFRetain(device);
    dispatch_async_f(device->serveQueue, device, __IOHIDUserDeviceDispatchFirst);
}

// Cancel and Unschedule may run on different threads: whichever takes the source cancels it
static bool
__IOHIDUserDeviceCancelSource(IOHIDUserDeviceRef device)
{
    dispatch_source_t source = __atomic_exchange_n(&device->dispatchSource, NULL, __ATOMIC_ACQ_REL);

    if (source == NULL)
        return false;
    dispatch_source_cancel(source);
    dispatch_release(source);
    return true;
}

void
IOHIDUserDeviceCancel(IOHIDUserDeviceRef device)
{
    if (__IOHIDUserDeviceStateSet(device, kStateCancelled) & kStateCancelled)
        return;
    __IOHIDUserDeviceStateClear(device, kStateActive);

    if (__IOHIDUserDeviceState(device) & kStateCreated) {
        IOConnectCallScalarMethod(device->connect, kIOHIDResourceDeviceUserClientMethodTerminate,
            NULL, 0, NULL, NULL);
        __IOHIDUserDeviceStateClear(device, kStateCreated);
    }
    if (!__IOHIDUserDeviceCancelSource(device) && device->dispatchQueue != NULL) {
        // never activated, or unscheduled: the handler still runs, through the same path as the
        // source's cancel, after any request being served (the serve queue, once there is one)
        CFRetain(device);
        dispatch_async_f(device->serveQueue != NULL ? device->serveQueue : device->dispatchQueue, device,
            __IOHIDUserDeviceDispatchCancel);
    }
}

void
IOHIDUserDeviceScheduleWithDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
    IOHIDUserDeviceSetDispatchQueue(device, queue);
    IOHIDUserDeviceActivate(device);
}

void
IOHIDUserDeviceUnscheduleFromDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
    if (device->dispatchQueue != queue)
        return;
    if (__atomic_load_n(&device->dispatchSource, __ATOMIC_ACQUIRE) == NULL)
        return;
    __IOHIDUserDeviceStateClear(device, kStateActive);
    __IOHIDUserDeviceCancelSource(device);
}

void
IOHIDUserDeviceScheduleWithRunLoop(IOHIDUserDeviceRef device, CFRunLoopRef runLoop, CFStringRef runLoopMode)
{
    if (device->cfPort == NULL) {
        CFMachPortContext context = { 0, device, NULL, NULL, NULL };
        device->cfPort = CFMachPortCreateWithPort(CFGetAllocator(device), device->queuePort,
            __IOHIDUserDeviceMachPortCallback, &context, NULL);
        if (device->cfPort == NULL)
            return;
    }
    if (device->runLoopSource == NULL) {
        device->runLoopSource = CFMachPortCreateRunLoopSource(CFGetAllocator(device), device->cfPort, 0);
        if (device->runLoopSource == NULL)
            return;
    }
    CFRunLoopAddSource(runLoop, device->runLoopSource, runLoopMode);

    if (device->asyncPort == NULL)
        device->asyncPort = IONotificationPortCreate(kIOMainPortDefault);
    if (device->asyncPort != NULL)
        CFRunLoopAddSource(runLoop, IONotificationPortGetRunLoopSource(device->asyncPort), runLoopMode);

    if (!(__IOHIDUserDeviceState(device) & kStateActive))
        __IOHIDUserDeviceStart(device);
    __IOHIDUserDeviceServeQueue(device);
}

void
IOHIDUserDeviceUnscheduleFromRunLoop(IOHIDUserDeviceRef device, CFRunLoopRef runLoop, CFStringRef runLoopMode)
{
    if (device->runLoopSource != NULL)
        CFRunLoopRemoveSource(runLoop, device->runLoopSource, runLoopMode);
    if (device->asyncPort != NULL)
        CFRunLoopRemoveSource(runLoop, IONotificationPortGetRunLoopSource(device->asyncPort), runLoopMode);
}

//------------------------------------------------------------------------------
// input reports
//------------------------------------------------------------------------------

IOReturn
IOHIDUserDeviceHandleReportWithTimeStamp(IOHIDUserDeviceRef device, uint64_t timestamp, const uint8_t *report,
    CFIndex reportLength)
{
    if (reportLength < 0 || (report == NULL && reportLength > 0))
        return kIOReturnBadArgument;
    if (!(__IOHIDUserDeviceState(device) & kStateCreated))
        return kIOReturnNotOpen;
    return IOConnectCallMethod(device->connect, kIOHIDResourceDeviceUserClientMethodHandleReport,
        &timestamp, 1, report, (size_t)reportLength, NULL, NULL, NULL, NULL);
}

IOReturn
IOHIDUserDeviceHandleReport(IOHIDUserDeviceRef device, const uint8_t *report, CFIndex reportLength)
{
    return IOHIDUserDeviceHandleReportWithTimeStamp(device, mach_absolute_time(), report, reportLength);
}

// the completions come through the device's notification port, so only while the device is scheduled;
// the reference the context holds keeps the device, and that port, until then
static void
__IOHIDUserDeviceAsyncComplete(void *refcon, IOReturn result, void **args __unused, uint32_t count __unused)
{
    __IOHIDUserDeviceAsyncContext *context = refcon;
    context->callback(context->refcon, result);
    CFRelease(context->device);
    free(context);
}

IOReturn
IOHIDUserDeviceHandleReportAsyncWithTimeStamp(IOHIDUserDeviceRef device, uint64_t timestamp, const uint8_t *report,
    CFIndex reportLength, IOHIDUserDeviceHandleReportAsyncCallback callback, void *refcon)
{
    if (callback == NULL)
        return IOHIDUserDeviceHandleReportWithTimeStamp(device, timestamp, report, reportLength);
    if (reportLength < 0 || (report == NULL && reportLength > 0))
        return kIOReturnBadArgument;
    if (!(__IOHIDUserDeviceState(device) & kStateCreated))
        return kIOReturnNotOpen;
    if (device->asyncPort == NULL)
        return kIOReturnNotReady;   // scheduled on neither a run loop nor a dispatch queue

    __IOHIDUserDeviceAsyncContext *context = malloc(sizeof(*context));
    if (context == NULL)
        return kIOReturnNoMemory;
    context->device = (IOHIDUserDeviceRef)CFRetain(device);
    context->callback = callback;
    context->refcon = refcon;

    uint64_t asyncRef[kOSAsyncRef64Count] = { 0 };
    asyncRef[kIOAsyncCalloutFuncIndex] = (uint64_t)(uintptr_t)__IOHIDUserDeviceAsyncComplete;
    asyncRef[kIOAsyncCalloutRefconIndex] = (uint64_t)(uintptr_t)context;
    IOReturn ret = IOConnectCallAsyncMethod(device->connect, kIOHIDResourceDeviceUserClientMethodHandleReport,
        IONotificationPortGetMachPort(device->asyncPort), asyncRef, kOSAsyncRef64Count, &timestamp, 1,
        report, (size_t)reportLength, NULL, NULL, NULL, NULL);
    if (ret != kIOReturnSuccess) {
        CFRelease(device);
        free(context);
    }
    return ret;
}

IOReturn
IOHIDUserDeviceHandleReportAsync(IOHIDUserDeviceRef device, const uint8_t *report, CFIndex reportLength,
    IOHIDUserDeviceHandleReportAsyncCallback callback, void *refcon)
{
    return IOHIDUserDeviceHandleReportAsyncWithTimeStamp(device, mach_absolute_time(), report, reportLength,
        callback, refcon);
}
