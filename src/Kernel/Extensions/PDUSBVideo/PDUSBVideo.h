// PDUSBVideo.h - a USB Video Class camera: its descriptors, the probe and commit, and the stream into a ring user space maps
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PDUSBVIDEO_H
#define _PDUSBVIDEO_H

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOLocks.h>
#include <IOKit/usb/IOUSBInterface.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <IOKit/usb/IOUSBPipe.h>

#include "UVCCore.h"
#include "PDUSBVideoShared.h"

class PDUSBVideo;

class PDUSBVideo : public IOService
{
    OSDeclareDefaultStructors(PDUSBVideo);

public:
    bool init(OSDictionary *properties) override;
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn message(UInt32 type, IOService *provider, void *argument = 0) override;
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, IOUserClient **handler) override;

    // the user client's calls, one streaming client at a time
    IOReturn startStream(OSObject *owner, UInt8 format, UInt8 frame, UInt32 interval, uint64_t *out);
    IOReturn stopStream(OSObject *owner);
    IOReturn waitFrame(OSObject *owner, uint64_t lastSeq, uint32_t ms, uint64_t *out);
    void statistics(uint64_t *out);
    IOBufferMemoryDescriptor *ring(OSObject *owner);

private:
    // a transfer stays under the controller's 64 KiB, the queue under its 32 TDs and 255 ring entries
    enum { kTransfers = 24, kPacketsPerTransfer = 16, kBulkTransfers = 4, kBulkTransferMax = 0x10000, kIsocTransferMax = 0x10000 };

    struct Transfer {
        PDUSBVideo *driver;
        IOBufferMemoryDescriptor *buffer;
        IOUSBIsocFrame frames[kPacketsPerTransfer];
        UInt32 index;
        UInt32 remaining;
        IOReturn status;
        volatile bool busy, done;
    };

    IOUSBInterface *fControl, *fStreaming;
    IOUSBDevice *fDevice;
    UVCDescription fDesc;
    IOWorkLoop *fWorkLoop;
    IOInterruptEventSource *fDone;
    IOCommandGate *fGate;
    IOLock *fLock;

    // the stream, while one runs
    OSObject *fOwner;
    bool fRunning, fGone;
    bool fBulk;
    IOUSBPipe *fPipe;
    UInt32 fPacketBytes, fBulkBytes, fPayloadBytes;
    UInt32 fNext, fPackets, fTransferCount;
    SInt32 fInFlight;
    Transfer fTransfers[kTransfers];
    IOBufferMemoryDescriptor *fAssembly, *fRing;
    PDUSBVideoRing *fRingHeader;
    UVCAssembler fAssembler;
    int fHeld;
    uint64_t fSeq;
    UInt32 fLogged;

    bool publishFormats();
    IOUSBInterface *findInterface(UInt8 number);
    IOReturn classRequest(UInt8 type, UInt8 request, UInt16 value, UInt16 index, void *data, UInt16 length, UInt32 *done);
    IOReturn negotiate(UInt8 format, UInt8 frame, UInt32 interval, UVCProbe *result);
    void submit(Transfer *t);
    void teardown();
    static IOReturn releaseStream(OSObject *owner, void *, void *, void *, void *);
    static void transferDone(void *target, void *parameter, IOReturn status, UInt32 remaining);
    static void completionsReady(OSObject *owner, IOInterruptEventSource *source, int count);
    static void frameReady(void *context, const uint8_t *data, size_t length, uint32_t pts, int hasPTS);
};

class PDUSBVideoUserClient : public IOUserClient
{
    OSDeclareDefaultStructors(PDUSBVideoUserClient);

public:
    bool start(IOService *provider) override;
    IOReturn clientClose() override;
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch,
                            OSObject *target, void *reference) override;

private:
    PDUSBVideo *fDriver;

    static IOReturn sStart(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn sStop(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn sWait(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn sStatistics(OSObject *target, void *reference, IOExternalMethodArguments *args);
};

#endif
