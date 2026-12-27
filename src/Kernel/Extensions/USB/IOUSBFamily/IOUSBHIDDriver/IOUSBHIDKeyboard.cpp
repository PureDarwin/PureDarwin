// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
#include "IOUSBHIDKeyboard.h"
#include "PDHIDEventQueue.h"

#include <IOKit/IOLib.h>
#include <IOKit/hidsystem/IOHIDParameter.h>
#include <IOKit/hidsystem/IOHIDShared.h>
#include <kern/thread.h>
#include "PDHIDKeyboardMap.h"

#define super IOHIKeyboard
OSDefineMetaClassAndStructors(IOUSBHIDKeyboard, IOHIKeyboard);

/* ADB translation lives in PDHIDEventQueue, shared with the PS/2 driver. */
#define DEADKEY kPDHIDNoADBCode

enum {
    kUSBHIDReqTypeSet = 0x21,
    kUSBHIDReqSetReport = 0x09,
    kUSBHIDReqSetIdle = 0x0A,
    kUSBHIDReqSetProtocol = 0x0B,
    kUSBHIDProtocolBoot = 0
};

bool IOUSBHIDKeyboard::init(OSDictionary *dict)
{
    if (!super::init(dict)) return false;
    fInterface = NULL;
    fInterruptPipe = NULL;
    fReportMem = NULL;
    fRunning = false;
    fPolling = false;
    fMaxPacket = 0;
    fConsoleGrabbed = false;
    fLEDHandler = false;
    bzero(fLastReport, sizeof(fLastReport));
    setName("IOUSBHIDKeyboard");
    setProperty("HIDKeyboardKeysDefined", kOSBooleanTrue);
    setProperty(kIOHIDVirtualHIDevice, kOSBooleanFalse);
    setProperty(kIOHIDKindKey, kHIKeyboardDevice, 32);
    setProperty(kIOHIDInterfaceIDKey, NX_EVS_DEVICE_INTERFACE_ADB, 32);
    setProperty(kIOHIDSubinterfaceIDKey, NX_EVS_DEVICE_TYPE_KEYBOARD, 32);
    setProperty("Transport", "USB");
    setProperty("USB Product Name", "USB HID Keyboard");
    return true;
}

bool IOUSBHIDKeyboard::start(IOService *provider)
{
    IOUSBFindEndpointRequest request;

    fInterface = OSDynamicCast(IOUSBInterface, provider);
    if (!fInterface || !super::start(provider)) return false;

    if (!fInterface->open(this)) {
        IOLog("IOUSBHIDKeyboard: failed to open interface\n");
        return false;
    }

    bzero(&request, sizeof(request));
    request.type = kUSBInterrupt;
    request.direction = kUSBIn;
    fInterruptPipe = fInterface->FindNextPipe(NULL, &request, true);
    if (!fInterruptPipe) {
        IOLog("IOUSBHIDKeyboard: no interrupt-IN pipe\n");
        fInterface->close(this);
        return false;
    }

    fMaxPacket = (fInterruptPipe->GetMaxPacketSize() & 0x7ff) * (1 + ((fInterruptPipe->GetMaxPacketSize() >> 11) & 3));
    if (fMaxPacket < 8)
        fMaxPacket = 8;
    fReportMem = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionInOut, fMaxPacket);
    if (!fReportMem) {
        fInterruptPipe->release();
        fInterruptPipe = NULL;
        fInterface->close(this);
        return false;
    }

    IOLog("IOUSBHIDKeyboard: using existing HID protocol\n");

    fRunning = true;
    fPolling = true;
    retain(); // the poll thread's reference. dropped when it exits
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start((thread_continue_t)&IOUSBHIDKeyboard::pollThread, this, &thread) != KERN_SUCCESS) {
        fRunning = false;
        fPolling = false;
        release();
        IOLog("IOUSBHIDKeyboard: failed to start poll thread\n");
        return false;
    }
    thread_deallocate(thread);
    PDHIDPublishKeyboardDevice();
    fLEDHandler = PDHIDRegisterLEDHandler(&IOUSBHIDKeyboard::setLEDs, this);
    IOLog("IOUSBHIDKeyboard: started\n");
    return true;
}

void IOUSBHIDKeyboard::stop(IOService *provider)
{
    PDHIDUnpublishKeyboardDevice();
    fRunning = false;
    if (fLEDHandler) {
        PDHIDUnregisterLEDHandler(&IOUSBHIDKeyboard::setLEDs, this);
        fLEDHandler = false;
    }
    // a read waits for the next report: abort it until the poll thread has left its loop, then once
    // more for one queued between its check of fRunning and its Read. Reads have no timeout, so give
    // up after 2 s: the thread holds a reference and leaves once its read ends
    for (int i = 0; fPolling; i++) {
        if (i == 200) {
            IOLog("IOUSBHIDKeyboard: the poll thread did not stop, going on\n");
            break;
        }
        if (fInterruptPipe) fInterruptPipe->Abort();
        IOSleep(10);
    }
    if (fInterruptPipe) fInterruptPipe->Abort();
    if (fInterface && fInterface->isOpen(this)) fInterface->close(this);
    super::stop(provider);
}

void IOUSBHIDKeyboard::free()
{
    fRunning = false;
    if (fReportMem) { fReportMem->release(); fReportMem = NULL; }
    if (fInterruptPipe) { fInterruptPipe->release(); fInterruptPipe = NULL; }
    super::free();
}

bool IOUSBHIDKeyboard::setBootProtocol()
{
    IOUSBDevRequest req;
    bzero(&req, sizeof(req));
    req.bmRequestType = kUSBHIDReqTypeSet;
    req.bRequest = kUSBHIDReqSetProtocol;
    req.wValue = kUSBHIDProtocolBoot;
    req.wIndex = fInterface->GetInterfaceNumber();
    req.wLength = 0;
    fInterface->DeviceRequest(&req);

    bzero(&req, sizeof(req));
    req.bmRequestType = kUSBHIDReqTypeSet;
    req.bRequest = kUSBHIDReqSetIdle;
    req.wValue = 0;
    req.wIndex = fInterface->GetInterfaceNumber();
    req.wLength = 0;
    fInterface->DeviceRequest(&req);
    return true;
}

// SET_REPORT (HID 1.11 section 7.2.2) of the boot keyboard's one-byte LED output report, appendix B.1
void IOUSBHIDKeyboard::setLEDs(void *target, UInt8 leds)
{
    IOUSBHIDKeyboard *self = (IOUSBHIDKeyboard *)target;
    OSNumber *ifnum;
    IOUSBDevRequest req;

    if (!self->fRunning || !self->fInterface) return;
    ifnum = OSDynamicCast(OSNumber, self->fInterface->getProperty("bInterfaceNumber"));

    bzero(&req, sizeof(req));
    req.bmRequestType = kUSBHIDReqTypeSet;
    req.bRequest = kUSBHIDReqSetReport;
    req.wValue = 0x0200;
    req.wIndex = ifnum ? (UInt16)ifnum->unsigned32BitValue() : 0;
    req.wLength = 1;
    req.pData = &leds;
    if (self->fInterface->DeviceRequest(&req) != kIOReturnSuccess)
        IOLog("IOUSBHIDKeyboard: SET_REPORT LEDs 0x%02x failed\n", leds);
}

void IOUSBHIDKeyboard::pollThread(void *arg, wait_result_t)
{
    IOUSBHIDKeyboard *self = (IOUSBHIDKeyboard *)arg;

    self->pollLoop();
    self->fPolling = false;
    self->release();
    thread_terminate(current_thread());
}

void IOUSBHIDKeyboard::pollLoop()
{
    while (fRunning) {
        IOByteCount bytesRead = fMaxPacket;
        bzero(fReportMem->getBytesNoCopy(), fMaxPacket);
        // waits for the next report, or the abort stop() sends
        IOReturn ret = fInterruptPipe->Read(fReportMem, 0, 0, fMaxPacket,
                                            (IOUSBCompletion *)NULL, &bytesRead);
        if (ret == kIOReturnSuccess && bytesRead > 0) {
            UInt8 report[8];
            bzero(report, sizeof(report));
            bcopy(fReportMem->getBytesNoCopy(), report, bytesRead > 8 ? 8 : bytesRead);
            handleReport(report);
        } else {
            IOSleep(10);
        }
    }
}

static bool reportHasUsage(const UInt8 report[8], UInt8 usage)
{
    for (int i = 2; i < 8; i++)
        if (report[i] == usage) return true;
    return false;
}

void IOUSBHIDKeyboard::handleReport(const UInt8 report[8])
{
    bool grabbed = PDHIDKeyboardIsGrabbed();
    if (grabbed && !fConsoleGrabbed) {
        /* Anything held down when the grab started has already been reported
         * to the console; without a matching release it stays latched there
         * for the lifetime of the compositor. */
        AbsoluteTime now;
        clock_get_uptime((uint64_t *)&now);
        for (UInt8 bit = 0; bit < 8; bit++)
            if (fLastReport[0] & (1U << bit))
                dispatchKeyboardEvent(PDHIDUsageToADB((UInt8)(0xE0 + bit)), false, now);
        for (int i = 2; i < 8; i++) {
            UInt8 usage = fLastReport[i];
            if (usage >= 4 && usage <= 0x75 && PDHIDUsageToADB(usage) != DEADKEY)
                dispatchKeyboardEvent(PDHIDUsageToADB(usage), false, now);
        }
    }
    fConsoleGrabbed = grabbed;

    if (report[2] == 1) {
        bcopy(report, fLastReport, sizeof(fLastReport));
        return;
    }

    UInt8 changedMods = report[0] ^ fLastReport[0];
    for (UInt8 bit = 0; bit < 8; bit++)
        if (changedMods & (1U << bit))
            dispatchModifier(bit, !!(report[0] & (1U << bit)));

    for (int i = 2; i < 8; i++) {
        UInt8 usage = fLastReport[i];
        if (usage >= 4 && !reportHasUsage(report, usage))
            dispatchUSBUsage(usage, false);
    }
    for (int i = 2; i < 8; i++) {
        UInt8 usage = report[i];
        if (usage >= 4 && !reportHasUsage(fLastReport, usage))
            dispatchUSBUsage(usage, true);
    }
    bcopy(report, fLastReport, sizeof(fLastReport));
}

void IOUSBHIDKeyboard::dispatchUSBUsage(UInt8 usage, bool down)
{
    if (usage > 0x75) return;
    PDHIDPushKeyboardEvent(usage, down);

    if (fConsoleGrabbed) return;

    UInt8 adb = PDHIDUsageToADB(usage);
    if (adb == DEADKEY) return;

    AbsoluteTime now;
    clock_get_uptime((uint64_t *)&now);
    dispatchKeyboardEvent(adb, down, now);
}

void IOUSBHIDKeyboard::dispatchModifier(UInt8 bit, bool down)
{
    if (bit >= 8) return;
    PDHIDPushKeyboardEvent((UInt8)(0xE0 + bit), down);

    if (fConsoleGrabbed) return;

    AbsoluteTime now;
    clock_get_uptime((uint64_t *)&now);
    dispatchKeyboardEvent(PDHIDUsageToADB((UInt8)(0xE0 + bit)), down, now);
}

void IOUSBHIDKeyboard::setAlphaLockFeedback(bool)
{
}

const unsigned char *IOUSBHIDKeyboard::defaultKeymapOfLength(UInt32 *length)
{
    *length = sizeof(gPDHIDUSAKeyMap);
    return gPDHIDUSAKeyMap;
}

UInt32 IOUSBHIDKeyboard::maxKeyCodes()
{
    return NX_NUMKEYCODES;
}

UInt32 IOUSBHIDKeyboard::deviceType()
{
    return NX_EVS_DEVICE_TYPE_KEYBOARD;
}

UInt32 IOUSBHIDKeyboard::interfaceID()
{
    return NX_EVS_DEVICE_INTERFACE_ADB;
}

bool IOUSBHIDKeyboard::willTerminate(IOService *provider, IOOptionBits options)
{
    fRunning = false;
    if (fInterruptPipe) fInterruptPipe->Abort();
    return super::willTerminate(provider, options);
}

bool IOUSBHIDKeyboard::didTerminate(IOService *provider, IOOptionBits options, bool *defer)
{
    if (fInterface && fInterface->isOpen(this)) fInterface->close(this);
    return super::didTerminate(provider, options, defer);
}
