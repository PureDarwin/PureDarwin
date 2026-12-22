// RavynXHCIUSBBus.h - IOUSBController over RavynXHCIPort for USB devices the port does not handle itself
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// bulk, interrupt IN and isochronous endpoints get a ring each (no interrupt OUT), USBDeviceAddress is the slot ID
// RavynXHCIUSBBus: IOUSBController over RavynXHCIPort's slot primitives for devices it doesn't special-case.
// bulk and interrupt IN endpoints get a ring each (no isoc or interrupt OUT), USBDeviceAddress is the slot ID

#ifndef _RAVYN_XHCI_USB_BUS_H
#define _RAVYN_XHCI_USB_BUS_H

#include <IOKit/usb/IOUSBController.h>

class RavynXHCIPort;

class RavynXHCIUSBBus : public IOUSBController
{
    OSDeclareDefaultStructors(RavynXHCIUSBBus)

public:
    bool initWithPort(RavynXHCIPort *port);

    virtual IOReturn UIMOpenPipe(USBDeviceAddress address, UInt8 speed, Endpoint *endpoint) APPLE_KEXT_OVERRIDE;
    virtual IOReturn UIMClosePipe(USBDeviceAddress address, Endpoint *endpoint) APPLE_KEXT_OVERRIDE;
    virtual IOReturn UIMAbortPipe(USBDeviceAddress address, Endpoint *endpoint) APPLE_KEXT_OVERRIDE;
    virtual IOReturn UIMClearPipeStall(USBDeviceAddress address, Endpoint *endpoint) APPLE_KEXT_OVERRIDE;

    virtual IOReturn UIMDeviceRequest(IOUSBDevRequest *request, USBDeviceAddress address) APPLE_KEXT_OVERRIDE;

    virtual IOReturn Read(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                          Endpoint *endpoint, IOUSBCompletion *completion = 0) APPLE_KEXT_OVERRIDE;
    virtual IOReturn Read(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                          Endpoint *endpoint, IOUSBCompletion *completion,
                          UInt32 noDataTimeout, UInt32 completionTimeout,
                          IOByteCount reqCount) APPLE_KEXT_OVERRIDE;

    virtual IOReturn Write(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                           Endpoint *endpoint, IOUSBCompletion *completion = 0) APPLE_KEXT_OVERRIDE;
    virtual IOReturn Write(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                           Endpoint *endpoint, IOUSBCompletion *completion,
                           UInt32 noDataTimeout, UInt32 completionTimeout,
                           IOByteCount reqCount) APPLE_KEXT_OVERRIDE;

    virtual IOReturn IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart, UInt32 numFrames,
                            void *frameList, USBDeviceAddress address, Endpoint *endpoint,
                            IOUSBCompletion *completion = 0) APPLE_KEXT_OVERRIDE;
    virtual IOReturn IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart, UInt32 numFrames,
                            void *frameList, USBDeviceAddress address, Endpoint *endpoint,
                            IOUSBCompletion *completion, UInt32 updateFrequency) APPLE_KEXT_OVERRIDE;
    // the bus frame, for class drivers that pace themselves against it
    virtual UInt64 GetFrameNumber();

    virtual IOReturn UIMReadWrite(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                                   Endpoint *endpoint, bool isWrite, UInt32 length, UInt32 *done) APPLE_KEXT_OVERRIDE;

private:
    RavynXHCIPort *fPort;
    IOReturn bulkIO(IOMemoryDescriptor *buffer, USBDeviceAddress address, Endpoint *endpoint,
                    IOUSBCompletion *completion, UInt32 timeoutMs, IOByteCount reqCount, bool in);
};

#endif // !_RAVYN_XHCI_USB_BUS_H
