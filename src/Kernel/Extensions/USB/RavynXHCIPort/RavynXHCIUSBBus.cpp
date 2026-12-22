// RavynXHCIUSBBus.cpp - IOUSBController over RavynXHCIPort for USB devices the port does not handle itself
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#include "RavynXHCIUSBBus.h"
#include "RavynXHCIPort.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>

#define super IOUSBController

OSDefineMetaClassAndStructors(RavynXHCIUSBBus, IOUSBController)

bool RavynXHCIUSBBus::initWithPort(RavynXHCIPort *port)
{
    if (!init(NULL)) return false;
    fPort = port;
    return true;
}

IOReturn RavynXHCIUSBBus::UIMOpenPipe(USBDeviceAddress address, UInt8 speed, Endpoint *endpoint)
{
    UInt32 slotId = address;
    if (slotId >= 64 || !endpoint) return kIOReturnBadArgument;

    switch (endpoint->transferType) {
        case kUSBControl:
            // endpoint 0 is set up by addressDevice() at slot address time
            return kIOReturnSuccess;

        case kUSBBulk:
            return fPort->openBulkEndpoint(slotId, endpoint->number, endpoint->direction == kUSBIn,
                                           endpoint->maxPacketSize) ? kIOReturnSuccess : kIOReturnError;

        case kUSBInterrupt:
            if (endpoint->direction != kUSBIn)
                return kIOReturnUnsupported; // no interrupt-OUT support in the UIM
            return fPort->openInterruptEndpoint(slotId, endpoint->number, endpoint->maxPacketSize,
                                                endpoint->interval) ? kIOReturnSuccess : kIOReturnError;

        case kUSBIsoc:
            return fPort->openIsochEndpoint(slotId, endpoint->number, endpoint->direction == kUSBIn,
                                            endpoint->maxPacketSize, endpoint->interval, speed, endpoint->mult,
                                            endpoint->maxBurst, endpoint->bytesPerInterval)
                       ? kIOReturnSuccess : kIOReturnNoBandwidth;

        default:
            return kIOReturnUnsupported; // isoc: no UIM support
    }
}

IOReturn RavynXHCIUSBBus::UIMClosePipe(USBDeviceAddress address, Endpoint *endpoint)
{
    // an isochronous ring holds bandwidth, a zero-size open gives it back
    if (endpoint && endpoint->transferType == kUSBIsoc)
        return fPort->openIsochEndpoint(address, endpoint->number, endpoint->direction == kUSBIn, 0, 0, 0)
                   ? kIOReturnSuccess : kIOReturnError;
    // the other types have no per-endpoint teardown short of the slot, so siblings are left alone
    return kIOReturnSuccess;
}

// frameStart is not honoured, each frame starts as soon as the one before it on the endpoint is done
IOReturn RavynXHCIUSBBus::IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart, UInt32 numFrames, void *frameList,
                                 USBDeviceAddress address, Endpoint *endpoint, IOUSBCompletion *completion)
{
    if (!endpoint || endpoint->transferType != kUSBIsoc || !completion || !completion->action)
        return kIOReturnBadArgument;
    return fPort->submitIsoch(address, endpoint->number, (endpoint->direction & 0x7f) == kUSBIn, buffer, numFrames,
                              (IOUSBIsocFrame *)frameList, completion);
}

IOReturn RavynXHCIUSBBus::IsocIO(IOMemoryDescriptor *buffer, UInt64 frameStart, UInt32 numFrames, void *frameList,
                                 USBDeviceAddress address, Endpoint *endpoint, IOUSBCompletion *completion,
                                 UInt32 updateFrequency)
{
    return IsocIO(buffer, frameStart, numFrames, frameList, address, endpoint, completion);
}

// full-speed frames are eight microframes
UInt64 RavynXHCIUSBBus::GetFrameNumber()
{
    return fPort->microframeIndex() >> 3;
}

IOReturn RavynXHCIUSBBus::UIMAbortPipe(USBDeviceAddress address, Endpoint *endpoint)
{
    if (endpoint && endpoint->transferType == kUSBIsoc)
        return fPort->abortBulk(address, endpoint->number, endpoint->direction == kUSBIn, false);
    if (endpoint && (endpoint->transferType == kUSBBulk ||
                     (endpoint->transferType == kUSBInterrupt && endpoint->direction == kUSBIn)))
        return fPort->abortBulk(address, endpoint->number, endpoint->direction == kUSBIn, false);
    return kIOReturnSuccess;
}

IOReturn RavynXHCIUSBBus::UIMClearPipeStall(USBDeviceAddress address, Endpoint *endpoint)
{
    if (endpoint && (endpoint->transferType == kUSBBulk ||
                     (endpoint->transferType == kUSBInterrupt && endpoint->direction == kUSBIn)))
        return fPort->abortBulk(address, endpoint->number, endpoint->direction == kUSBIn, true);
    return kIOReturnSuccess;
}

IOReturn RavynXHCIUSBBus::UIMDeviceRequest(IOUSBDevRequest *request, USBDeviceAddress address)
{
    UInt32 slotId = address;
    if (slotId >= 64 || !request) return kIOReturnBadArgument;

    USBSetupPacket setup;
    setup.bmRequestType = request->bmRequestType;
    setup.bRequest      = request->bRequest;
    setup.wValue        = request->wValue;
    setup.wIndex        = request->wIndex;
    setup.wLength        = request->wLength;

    bool in = (request->bmRequestType & 0x80) != 0;
    request->wLenDone = 0;
    bool ok = fPort->controlTransfer(slotId, setup, request->pData, request->wLength, in, &request->wLenDone);
    return ok ? kIOReturnSuccess : kIOReturnError;
}

IOReturn RavynXHCIUSBBus::UIMReadWrite(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                                       Endpoint *endpoint, bool isWrite, UInt32 len, UInt32 *done)
{
    UInt32 slotId = address;
    *done = 0;
    if (slotId >= 64 || !endpoint || !buffer || len > buffer->getLength()) return kIOReturnBadArgument;
    if (endpoint->transferType != kUSBBulk && endpoint->transferType != kUSBInterrupt)
        return kIOReturnUnsupported;

    if (!len) return kIOReturnSuccess;

    if (endpoint->transferType == kUSBInterrupt && isWrite)
        return kIOReturnUnsupported;

    // an interrupt IN read waits for its data as long as it takes (until an abort), a bulk one 5 s
    return fPort->bulkSync(slotId, endpoint->number, !isWrite, buffer, len,
                           endpoint->transferType == kUSBInterrupt ? 0 : 5000, done);
}

IOReturn RavynXHCIUSBBus::Read(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                              Endpoint *endpoint, IOUSBCompletion *completion)
{
    return Read(buffer, address, endpoint, completion, 0, 0, buffer ? buffer->getLength() : 0);
}

IOReturn RavynXHCIUSBBus::Read(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                              Endpoint *endpoint, IOUSBCompletion *completion,
                              UInt32 noDataTimeout, UInt32 completionTimeout, IOByteCount reqCount)
{
    if (endpoint && (endpoint->transferType == kUSBBulk || endpoint->transferType == kUSBInterrupt))
        return bulkIO(buffer, address, endpoint, completion, completionTimeout, reqCount, true);
    return super::Read(buffer, address, endpoint, completion, noDataTimeout, completionTimeout, reqCount);
}

IOReturn RavynXHCIUSBBus::Write(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                               Endpoint *endpoint, IOUSBCompletion *completion)
{
    return Write(buffer, address, endpoint, completion, 0, 0, buffer ? buffer->getLength() : 0);
}

IOReturn RavynXHCIUSBBus::Write(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                               Endpoint *endpoint, IOUSBCompletion *completion,
                               UInt32 noDataTimeout, UInt32 completionTimeout, IOByteCount reqCount)
{
    if (endpoint && endpoint->transferType == kUSBBulk)
        return bulkIO(buffer, address, endpoint, completion, completionTimeout, reqCount, false);
    return super::Write(buffer, address, endpoint, completion, noDataTimeout, completionTimeout, reqCount);
}

// sync callers get the length through the marker's parameter, async ones through the completion
IOReturn RavynXHCIUSBBus::bulkIO(IOMemoryDescriptor *buffer, USBDeviceAddress address, Endpoint *endpoint,
                                IOUSBCompletion *completion, UInt32 timeoutMs, IOByteCount reqCount, bool in)
{
    // a zero length write is a zero length packet, which ends a transfer of whole packets
    if (!buffer || (!reqCount && in) || reqCount > buffer->getLength() || reqCount > 0xffffffffULL)
        return kIOReturnBadArgument;
    if (completion && completion->action && completion->action != &IOUSBSyncCompletion)
        return fPort->submitBulk(address, endpoint->number, in, buffer, (UInt32)reqCount, completion);

    // no completion timeout: an interrupt IN read waits for its data as long as it takes (until an
    // abort), as on macOS; a bulk one 5 s
    if (!timeoutMs && !(endpoint->transferType == kUSBInterrupt && in))
        timeoutMs = 5000;
    UInt32 done = 0;
    IOReturn ret = fPort->bulkSync(address, endpoint->number, in, buffer, (UInt32)reqCount, timeoutMs, &done);
    if (completion && completion->parameter)
        *(IOByteCount *)completion->parameter = done;
    return ret;
}
