// PDUSBVideo.cpp - USB Video Class cameras: descriptors, probe and commit, alternate choice and the isochronous or bulk stream (UVC 1.5 sections 2.4, 3.9 and 4.3)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "PDUSBVideo.h"

#include <IOKit/IOLib.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOWorkLoop.h>
#include <libkern/OSByteOrder.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>

#define super IOService
OSDefineMetaClassAndStructors(PDUSBVideo, IOService);

#define kLog(fmt, ...) IOLog("PDUSBVideo: " fmt "\n", ##__VA_ARGS__)

enum { kReqInterfaceOut = 0x21, kReqInterfaceIn = 0xa1 };

bool PDUSBVideo::init(OSDictionary *properties)
{
    if (!super::init(properties))
        return false;
    fControl = fStreaming = NULL;
    fDevice = NULL;
    fWorkLoop = NULL;
    fDone = NULL;
    fGate = NULL;
    fOwner = NULL;
    fRunning = fGone = fBulk = false;
    fPipe = NULL;
    fAssembly = fRing = NULL;
    fRingHeader = NULL;
    fHeld = -1;
    fSeq = 0;
    fInFlight = 0;
    fLogged = 0;
    bzero(fTransfers, sizeof(fTransfers));
    bzero(&fDesc, sizeof(fDesc));
    fLock = IOLockAlloc();
    return fLock != NULL;
}

void PDUSBVideo::free()
{
    if (fLock)
        IOLockFree(fLock);
    fLock = NULL;
    super::free();
}

IOService *PDUSBVideo::probe(IOService *provider, SInt32 *score)
{
    IOUSBInterface *i = OSDynamicCast(IOUSBInterface, provider);

    if (!i || i->GetInterfaceClass() != kUVCClassVideo || i->GetInterfaceSubClass() != kUVCSubclassControl)
        return NULL;
    return super::probe(provider, score);
}

// the device's interface nubs are its clients
IOUSBInterface *PDUSBVideo::findInterface(UInt8 number)
{
    OSIterator *it = fDevice->getClientIterator();
    IOUSBInterface *found = NULL;
    OSObject *o;

    while (it && (o = it->getNextObject())) {
        IOUSBInterface *i = OSDynamicCast(IOUSBInterface, o);
        if (i && i->GetInterfaceNumber() == number) {
            found = i;
            break;
        }
    }
    if (it)
        it->release();
    return found;
}

IOReturn PDUSBVideo::classRequest(UInt8 type, UInt8 request, UInt16 value, UInt16 index, void *data, UInt16 length, UInt32 *done)
{
    IOUSBDevRequest r;

    r.bmRequestType = type;
    r.bRequest = request;
    r.wValue = value;
    r.wIndex = index;
    r.wLength = length;
    r.pData = data;
    r.wLenDone = 0;
    IOReturn ret = fDevice->DeviceRequest(&r);
    if (done)
        *done = r.wLenDone;
    return ret;
}

static OSNumber *num(uint64_t v, int bits)
{
    return OSNumber::withNumber(v, bits);
}

static void setNumber(OSDictionary *d, const char *key, uint64_t v, int bits)
{
    OSNumber *n = num(v, bits);
    if (n) {
        d->setObject(key, n);
        n->release();
    }
}

// one entry per format and frame size, in the device's order, for user space to list without opening the camera
bool PDUSBVideo::publishFormats()
{
    OSArray *list = OSArray::withCapacity(16);

    if (!list)
        return false;
    for (UInt8 k = 0; k < fDesc.stream.formatCount; k++) {
        const UVCFormat *f = &fDesc.stream.formats[k];
        for (UInt8 j = 0; j < f->frameCount; j++) {
            const UVCFrame *fr = &f->frames[j];
            OSDictionary *d = OSDictionary::withCapacity(8);
            OSArray *iv = OSArray::withCapacity(kUVCMaxIntervals);
            if (!d || !iv) {
                OSSafeReleaseNULL(d);
                OSSafeReleaseNULL(iv);
                continue;
            }
            setNumber(d, kPDUSBVideoFormatIndexKey, f->index, 8);
            setNumber(d, kPDUSBVideoFrameIndexKey, fr->index, 8);
            setNumber(d, kPDUSBVideoPixelKey, f->pixel, 32);
            setNumber(d, kPDUSBVideoWidthKey, fr->width, 32);
            setNumber(d, kPDUSBVideoHeightKey, fr->height, 32);
            setNumber(d, kPDUSBVideoFrameBytesKey, fr->maxFrameBytes, 32);
            setNumber(d, kPDUSBVideoDefaultKey, fr->defaultInterval, 32);
            if (fr->intervalCount) {
                for (UInt8 n = 0; n < fr->intervalCount; n++) {
                    OSNumber *v = num(fr->intervals[n], 32);
                    if (v) {
                        iv->setObject(v);
                        v->release();
                    }
                }
            } else {
                // a continuous range is listed by its ends and the default between them
                uint32_t ends[3] = { fr->minInterval, fr->defaultInterval, fr->maxInterval };
                for (int n = 0; n < 3; n++) {
                    if (n && ends[n] == ends[n - 1])
                        continue;
                    OSNumber *v = num(ends[n], 32);
                    if (v) {
                        iv->setObject(v);
                        v->release();
                    }
                }
            }
            d->setObject(kPDUSBVideoIntervalsKey, iv);
            list->setObject(d);
            iv->release();
            d->release();
            kLog("format %u frame %u: %c%c%c%c %ux%u, %u bytes, %u.%u fps default", f->index, fr->index, (char)(f->pixel >> 24),
                 (char)(f->pixel >> 16), (char)(f->pixel >> 8), (char)f->pixel, fr->width, fr->height, fr->maxFrameBytes,
                 fr->defaultInterval ? 10000000 / fr->defaultInterval : 0,
                 fr->defaultInterval ? (100000000 / fr->defaultInterval) % 10 : 0);
        }
    }
    setProperty(kPDUSBVideoFormatsKey, list);
    list->release();
    return true;
}

bool PDUSBVideo::start(IOService *provider)
{
    char name[64] = "", maker[64] = "", s[64];

    if (!super::start(provider))
        return false;
    fControl = OSDynamicCast(IOUSBInterface, provider);
    if (!fControl || !(fDevice = fControl->GetDevice()))
        return false;
    fControl->retain();
    fDevice->retain();
    if (!fControl->open(this))
        return false;

    const IOUSBConfigurationDescriptor *cfg = fDevice->GetFullConfigurationDescriptor(0);
    if (!cfg || UVCParseConfiguration((const uint8_t *)cfg, OSSwapLittleToHostInt16(cfg->wTotalLength), fControl->GetInterfaceNumber(),
                                      &fDesc) != 0) {
        kLog("interface %u: no streaming interface with a known format", fControl->GetInterfaceNumber());
        return false;
    }
    kLog("UVC %x.%02x, control interface %u, streaming interface %u, %s endpoint 0x%02x, %u formats, %u alternates",
         fDesc.version >> 8, fDesc.version & 0xff, fDesc.controlInterface, fDesc.stream.interfaceNumber,
         fDesc.stream.bulk ? "bulk" : "isochronous", fDesc.stream.endpoint, fDesc.stream.formatCount, fDesc.stream.altCount);
    for (UInt8 k = 0; k < fDesc.stream.altCount; k++) {
        const UVCAlternate *a = &fDesc.stream.alts[k];
        kLog("alternate %u: ep 0x%02x max 0x%04x, %u bytes an interval", a->alternate, a->endpoint, a->maxPacket, a->bytesPerInterval);
    }

    fStreaming = findInterface(fDesc.stream.interfaceNumber);
    if (!fStreaming || !fStreaming->open(this)) {
        kLog("streaming interface %u has no nub or is in use", fDesc.stream.interfaceNumber);
        fStreaming = NULL;
        return false;
    }
    fStreaming->retain();
    fStreaming->SetAlternateInterface(this, 0);

    fWorkLoop = getWorkLoop();
    fDone = IOInterruptEventSource::interruptEventSource(this, &PDUSBVideo::completionsReady);
    fGate = IOCommandGate::commandGate(this);
    if (!fWorkLoop || !fDone || !fGate || fWorkLoop->addEventSource(fDone) != kIOReturnSuccess ||
        fWorkLoop->addEventSource(fGate) != kIOReturnSuccess)
        return false;

    if (fDevice->GetProductStringIndex())
        fDevice->GetStringDescriptor(fDevice->GetProductStringIndex(), name, sizeof(name));
    if (fDevice->GetManufacturerStringIndex())
        fDevice->GetStringDescriptor(fDevice->GetManufacturerStringIndex(), maker, sizeof(maker));
    setProperty(kPDUSBVideoNameKey, name[0] ? name : "USB Camera");
    setProperty(kPDUSBVideoManufacturerKey, maker[0] ? maker : "Unknown");
    // the location, vendor and product, so the same camera in the same port keeps its id
    OSNumber *location = OSDynamicCast(OSNumber, fDevice->getProperty("locationID"));
    snprintf(s, sizeof(s), "0x%x%04x%04x", location ? location->unsigned32BitValue() : 0, fDevice->GetVendorID(), fDevice->GetProductID());
    setProperty(kPDUSBVideoUniqueIDKey, s);
    snprintf(s, sizeof(s), "UVC Camera VendorID_%u ProductID_%u", fDevice->GetVendorID(), fDevice->GetProductID());
    setProperty(kPDUSBVideoModelKey, s);
    if (!publishFormats())
        return false;
    kLog("%s (%04x:%04x) ready", name[0] ? name : "camera", fDevice->GetVendorID(), fDevice->GetProductID());
    registerService();
    return true;
}

// probe with what the client asked for, take what the device answers, commit it (UVC 1.5 4.3.1.1.1)
IOReturn PDUSBVideo::negotiate(UInt8 format, UInt8 frame, UInt32 interval, UVCProbe *result)
{
    UInt8 buf[48];
    size_t length = UVCProbeLength(fDesc.version);
    UInt16 index = fDesc.stream.interfaceNumber;
    UVCProbe p;
    UInt32 done = 0;
    IOReturn r;

    bzero(&p, sizeof(p));
    p.hint = 1;                 // keep the frame interval
    p.formatIndex = format;
    p.frameIndex = frame;
    p.frameInterval = interval;
    UVCProbePack(&p, buf, length);
    r = classRequest(kReqInterfaceOut, kUVCSetCur, kUVCProbeControl << 8, index, buf, (UInt16)length, NULL);
    if (r != kIOReturnSuccess && length > 26) {
        // a device that claims 1.1 but takes the 1.0 block
        length = 26;
        UVCProbePack(&p, buf, length);
        r = classRequest(kReqInterfaceOut, kUVCSetCur, kUVCProbeControl << 8, index, buf, (UInt16)length, NULL);
    }
    if (r != kIOReturnSuccess) {
        kLog("probe set failed: 0x%x", r);
        return r;
    }
    bzero(buf, sizeof(buf));
    r = classRequest(kReqInterfaceIn, kUVCGetCur, kUVCProbeControl << 8, index, buf, (UInt16)length, &done);
    if (r != kIOReturnSuccess || done < 26) {
        kLog("probe get failed: 0x%x, %u bytes", r, done);
        return r ? r : kIOReturnUnderrun;
    }
    UVCProbeUnpack(buf, done, result);
    // a device that answers with no format keeps the one asked for
    if (!result->formatIndex)
        result->formatIndex = format;
    if (!result->frameIndex)
        result->frameIndex = frame;
    if (!result->frameInterval)
        result->frameInterval = interval;
    UVCProbePack(result, buf, length);
    r = classRequest(kReqInterfaceOut, kUVCSetCur, kUVCCommitControl << 8, index, buf, (UInt16)length, NULL);
    if (r != kIOReturnSuccess)
        kLog("commit failed: 0x%x", r);
    return r;
}

void PDUSBVideo::frameReady(void *context, const uint8_t *data, size_t length, uint32_t pts, int hasPTS)
{
    PDUSBVideo *self = (PDUSBVideo *)context;
    PDUSBVideoRing *ring = self->fRingHeader;

    if (!ring || length > ring->slotBytes)
        return;
    IOLockLock(self->fLock);
    // the oldest slot that is not the one the client holds
    int slot = -1;
    uint64_t oldest = ~0ULL;
    for (int k = 0; k < kPDUSBVideoSlots; k++) {
        if (k == self->fHeld)
            continue;
        if (ring->slot[k].seq < oldest) {
            oldest = ring->slot[k].seq;
            slot = k;
        }
    }
    IOLockUnlock(self->fLock);
    if (slot < 0)
        return;
    UInt8 *dst = (UInt8 *)self->fRing->getBytesNoCopy() + kPDUSBVideoRingHeaderBytes + (size_t)slot * ring->slotBytes;
    memcpy(dst, data, length);
    IOLockLock(self->fLock);
    ring->slot[slot].length = (uint32_t)length;
    ring->slot[slot].pts = hasPTS ? pts : 0;
    ring->slot[slot].hostTime = mach_absolute_time();
    OSSynchronizeIO();
    ring->slot[slot].seq = ++self->fSeq;
    ring->seq = self->fSeq;
    IOLockWakeup(self->fLock, &self->fSeq, false);
    IOLockUnlock(self->fLock);
}

void PDUSBVideo::submit(Transfer *t)
{
    IOUSBCompletion c;
    IOReturn r;

    c.target = this;
    c.action = &PDUSBVideo::transferDone;
    c.parameter = t;
    t->done = false;
    t->busy = true;
    OSIncrementAtomic(&fInFlight);
    retain();
    if (fBulk) {
        r = fPipe->Read(t->buffer, 0, 0, fBulkBytes, &c, NULL);
    } else {
        for (UInt32 k = 0; k < fPackets; k++) {
            t->frames[k].frReqCount = (UInt16)fPacketBytes;
            t->frames[k].frActCount = 0;
            t->frames[k].frStatus = 0;
        }
        r = fPipe->Read(t->buffer, 0, fPackets, t->frames, &c);
    }
    if (r != kIOReturnSuccess) {
        t->busy = false;
        OSDecrementAtomic(&fInFlight);
        if (fLogged++ < 8)
            kLog("%s read failed: 0x%x", fBulk ? "bulk" : "isochronous", r);
        release();
    }
}

// the controller's thread: mark the transfer and let the workloop take it, in order
void PDUSBVideo::transferDone(void *target, void *parameter, IOReturn status, UInt32 remaining)
{
    PDUSBVideo *self = (PDUSBVideo *)target;
    Transfer *t = (Transfer *)parameter;

    t->status = status;
    t->remaining = remaining;
    OSSynchronizeIO();
    t->done = true;
    t->busy = false;
    OSDecrementAtomic(&self->fInFlight);
    if (self->fDone)
        self->fDone->interruptOccurred(NULL, NULL, 0);
    self->release();
}

void PDUSBVideo::completionsReady(OSObject *owner, IOInterruptEventSource *source, int count)
{
    PDUSBVideo *self = OSDynamicCast(PDUSBVideo, owner);
    UInt32 total = self ? self->fTransferCount : 0;

    if (!self || !self->fPipe)
        return;
    // transfers finish in the order they went out, the assembler needs them that way
    for (UInt32 n = 0; n < total; n++) {
        Transfer *t = &self->fTransfers[self->fNext];
        if (!t->done || t->busy)
            break;
        t->done = false;
        self->fNext = (self->fNext + 1) % total;
        const UInt8 *data = (const UInt8 *)t->buffer->getBytesNoCopy();
        if (t->status == kIOReturnAborted) {
            continue;
        } else if (self->fBulk) {
            if (t->status == kIOReturnSuccess || t->status == kIOReturnUnderrun) {
                UInt32 got = self->fBulkBytes - t->remaining;
                // a transfer the size of a whole payload ends it even when it is full
                UVCAssemblerBulk(&self->fAssembler, data, got,
                                 self->fBulkBytes >= self->fPayloadBytes ? got + 1 : self->fBulkBytes);
            } else {
                if (self->fLogged++ < 8)
                    kLog("bulk transfer finished with 0x%x", t->status);
                if (t->status == kIOUSBPipeStalled)
                    self->fPipe->ClearPipeStall(true);
                UVCAssemblerBulk(&self->fAssembler, data, 0, self->fBulkBytes);
            }
        } else {
            UInt32 offset = 0;
            for (UInt32 k = 0; k < self->fPackets; k++) {
                IOUSBIsocFrame *f = &t->frames[k];
                if ((f->frStatus == kIOReturnSuccess || f->frStatus == (UInt16)kIOReturnUnderrun) && f->frActCount)
                    UVCAssemblerPacket(&self->fAssembler, data + offset, f->frActCount);
                offset += f->frReqCount;
            }
            if (t->status != kIOReturnSuccess && t->status != kIOReturnUnderrun && self->fLogged++ < 8)
                kLog("isochronous transfer finished with 0x%x", t->status);
        }
        if (self->fRunning && !self->fGone)
            self->submit(t);
    }
}

IOReturn PDUSBVideo::startStream(OSObject *owner, UInt8 format, UInt8 frame, UInt32 interval, uint64_t *out)
{
    const UVCFormat *f = UVCFindFormat(&fDesc.stream, format);
    const UVCFrame *fr = UVCFindFrame(f, frame);
    UVCProbe p;
    IOReturn r;

    if (!f || !fr)
        return kIOReturnBadArgument;
    if (fGone)
        return kIOReturnNoDevice;
    if (fOwner && fOwner != owner)
        return kIOReturnExclusiveAccess;
    if (fRunning)
        stopStream(owner);
    fOwner = owner;
    interval = UVCNearestInterval(fr, interval ? interval : fr->defaultInterval);

    fStreaming->SetAlternateInterface(this, 0);
    bzero(&p, sizeof(p));
    if ((r = negotiate(format, frame, interval, &p)) != kIOReturnSuccess)
        return r;
    f = UVCFindFormat(&fDesc.stream, p.formatIndex);
    fr = UVCFindFrame(f, p.frameIndex);
    if (!f || !fr)
        return kIOReturnUnsupported;
    UInt32 frameBytes = fr->maxFrameBytes;
    if (p.maxVideoFrameSize > frameBytes)
        frameBytes = p.maxVideoFrameSize;
    if (!frameBytes)
        frameBytes = (UInt32)fr->width * fr->height * 2;
    fPayloadBytes = p.maxPayloadTransferSize;
    kLog("committed format %u frame %u %ux%u at %u00 ns, frame %u bytes, payload %u bytes", p.formatIndex, p.frameIndex, fr->width,
         fr->height, p.frameInterval, frameBytes, fPayloadBytes);

    IOUSBFindEndpointRequest req;
    req.direction = kUSBIn;
    req.maxPacketSize = 0;
    req.interval = 0;
    fBulk = fDesc.stream.bulk;
    if (fBulk) {
        req.type = kUSBBulk;
        fPipe = fStreaming->FindNextPipe(NULL, &req);
        fBulkBytes = fPayloadBytes && fPayloadBytes < kBulkTransferMax ? fPayloadBytes : kBulkTransferMax;
        fBulkBytes = (fBulkBytes + 511) & ~511U;
    } else {
        bool ss = fDevice->GetSpeed() == kUSBDeviceSpeedSuper;
        // uvc_maxbytes=N keeps to alternates of at most N bytes an interval, for hosts short of bandwidth
        UInt32 cap = 0;
        int k;
        if (PE_parse_boot_argn("uvc_maxbytes", &cap, sizeof(cap)) && cap) {
            UVCStreaming capped = fDesc.stream;
            capped.altCount = 0;
            for (UInt8 n = 0; n < fDesc.stream.altCount; n++)
                if (UVCAlternateBytes(&fDesc.stream.alts[n], ss) <= cap)
                    capped.alts[capped.altCount++] = fDesc.stream.alts[n];
            k = UVCPickAlternate(&capped, fPayloadBytes, ss);
            for (UInt8 n = 0; k >= 0 && n < fDesc.stream.altCount; n++)
                if (fDesc.stream.alts[n].alternate == capped.alts[k].alternate) {
                    k = n;
                    break;
                }
        } else {
            k = UVCPickAlternate(&fDesc.stream, fPayloadBytes, ss);
        }
        if (k < 0)
            return kIOReturnNoBandwidth;
        const UVCAlternate *a = &fDesc.stream.alts[k];
        fPacketBytes = UVCAlternateBytes(a, ss);
        if (fPacketBytes < fPayloadBytes)
            kLog("alternate %u moves %u bytes an interval, under the %u the stream wants", a->alternate, fPacketBytes, fPayloadBytes);
        if ((r = fStreaming->SetAlternateInterface(this, a->alternate)) != kIOReturnSuccess) {
            kLog("alternate %u failed: 0x%x", a->alternate, r);
            return r;
        }
        req.type = kUSBIsoc;
        fPipe = fStreaming->FindNextPipe(NULL, &req);
        fPackets = kIsocTransferMax / fPacketBytes;
        if (fPackets > kPacketsPerTransfer)
            fPackets = kPacketsPerTransfer;
        if (!fPackets)
            fPackets = 1;
        kLog("alternate %u, %u bytes a packet, %u packets a transfer", a->alternate, fPacketBytes, fPackets);
    }
    if (!fPipe) {
        kLog("no %s pipe", fBulk ? "bulk" : "isochronous");
        teardown();
        return kIOReturnNoDevice;
    }

    UInt32 slotBytes = (frameBytes + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    fRing = IOBufferMemoryDescriptor::withOptions(kIODirectionInOut | kIOMemoryKernelUserShared,
                                                  kPDUSBVideoRingHeaderBytes + (vm_size_t)slotBytes * kPDUSBVideoSlots, PAGE_SIZE);
    fAssembly = IOBufferMemoryDescriptor::withCapacity(frameBytes, kIODirectionInOut);
    if (!fRing || !fAssembly) {
        teardown();
        return kIOReturnNoMemory;
    }
    fRingHeader = (PDUSBVideoRing *)fRing->getBytesNoCopy();
    bzero(fRingHeader, kPDUSBVideoRingHeaderBytes);
    fRingHeader->magic = kPDUSBVideoRingMagic;
    fRingHeader->slots = kPDUSBVideoSlots;
    fRingHeader->slotBytes = slotBytes;
    fRingHeader->pixel = f->pixel;
    fRingHeader->width = fr->width;
    fRingHeader->height = fr->height;
    fHeld = -1;
    fSeq = 0;
    // an uncompressed frame has one size, a JPEG any up to the buffer
    size_t expect = f->pixel == kUVCPixelMJPEG ? 0 : (size_t)fr->width * fr->height * f->bitsPerPixel / 8;
    UVCAssemblerInit(&fAssembler, (uint8_t *)fAssembly->getBytesNoCopy(), frameBytes, expect, frameReady, this);

    // isochronous: some 4 ms queued, within the ring
    UInt32 count = fBulk ? kBulkTransfers : 240 / fPackets;
    if (count > kTransfers)
        count = kTransfers;
    UInt32 bytes = fBulk ? fBulkBytes : fPacketBytes * fPackets;
    fTransferCount = count;
    for (UInt32 k = 0; k < count; k++) {
        Transfer *t = &fTransfers[k];
        t->driver = this;
        t->index = k;
        t->done = t->busy = false;
        t->buffer = IOBufferMemoryDescriptor::withCapacity(bytes, kIODirectionIn);
        if (!t->buffer) {
            teardown();
            return kIOReturnNoMemory;
        }
    }
    fNext = 0;
    fLogged = 0;
    fRunning = true;
    for (UInt32 k = 0; k < count; k++)
        submit(&fTransfers[k]);

    out[0] = fr->width;
    out[1] = fr->height;
    out[2] = f->pixel;
    out[3] = p.frameInterval;
    out[4] = slotBytes;
    out[5] = kPDUSBVideoSlots;
    return kIOReturnSuccess;
}

// stop the reads, wait for the ones out to come back, free the stream's memory and drop to alternate 0
void PDUSBVideo::teardown()
{
    fRunning = false;
    if (fPipe)
        fPipe->Abort();
    for (int n = 0; n < 200 && fInFlight > 0; n++)
        IOSleep(5);
    if (fInFlight > 0)
        kLog("%d transfers still out after abort", (int)fInFlight);
    // the workloop's gate keeps the completion handler out while the buffers go
    if (fGate)
        fGate->runAction(&PDUSBVideo::releaseStream);
    else
        releaseStream(this, NULL, NULL, NULL, NULL);
    if (fStreaming && !fGone)
        fStreaming->SetAlternateInterface(this, 0);
}

IOReturn PDUSBVideo::releaseStream(OSObject *owner, void *, void *, void *, void *)
{
    PDUSBVideo *self = (PDUSBVideo *)owner;

    for (UInt32 k = 0; k < kTransfers; k++) {
        if (self->fInFlight == 0)
            OSSafeReleaseNULL(self->fTransfers[k].buffer);
        self->fTransfers[k].done = false;
    }
    self->fPipe = NULL;
    IOLockLock(self->fLock);
    self->fRingHeader = NULL;
    IOLockWakeup(self->fLock, &self->fSeq, false);
    IOLockUnlock(self->fLock);
    OSSafeReleaseNULL(self->fRing);
    OSSafeReleaseNULL(self->fAssembly);
    return kIOReturnSuccess;
}

IOReturn PDUSBVideo::stopStream(OSObject *owner)
{
    if (fOwner != owner)
        return kIOReturnNotOpen;
    if (fRunning || fRing) {
        kLog("stream stopped: %llu frames, %llu dropped, %llu header errors, %llu packets, %llu overflows", fAssembler.frames,
             fAssembler.dropped, fAssembler.errors, fAssembler.packets, fAssembler.overflows);
        teardown();
    }
    fOwner = NULL;
    return kIOReturnSuccess;
}

// the newest frame past lastSeq; the slot it is in stays the client's until its next wait
IOReturn PDUSBVideo::waitFrame(OSObject *owner, uint64_t lastSeq, uint32_t ms, uint64_t *out)
{
    AbsoluteTime deadline;
    IOReturn r = kIOReturnSuccess;

    if (owner != fOwner || !fRunning)
        return kIOReturnNotOpen;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    IOLockLock(fLock);
    fHeld = -1;
    while (fRingHeader && fSeq <= lastSeq && !fGone) {
        if (IOLockSleepDeadline(fLock, &fSeq, deadline, THREAD_ABORTSAFE) != THREAD_AWAKENED) {
            r = kIOReturnTimeout;
            break;
        }
    }
    if (r == kIOReturnSuccess && (!fRingHeader || fGone))
        r = fGone ? kIOReturnNoDevice : kIOReturnNotOpen;
    if (r == kIOReturnSuccess) {
        int best = -1;
        for (int k = 0; k < kPDUSBVideoSlots; k++)
            if (fRingHeader->slot[k].seq > lastSeq && (best < 0 || fRingHeader->slot[k].seq > fRingHeader->slot[best].seq))
                best = k;
        if (best < 0) {
            r = kIOReturnTimeout;
        } else {
            fHeld = best;
            out[0] = (uint64_t)best;
            out[1] = fRingHeader->slot[best].seq;
            out[2] = fRingHeader->slot[best].length;
            out[3] = fRingHeader->slot[best].hostTime;
            out[4] = fRingHeader->slot[best].pts;
        }
    }
    IOLockUnlock(fLock);
    return r;
}

void PDUSBVideo::statistics(uint64_t *out)
{
    out[0] = fAssembler.frames;
    out[1] = fAssembler.dropped;
    out[2] = fAssembler.errors;
    out[3] = fAssembler.packets;
    out[4] = fAssembler.overflows;
}

IOBufferMemoryDescriptor *PDUSBVideo::ring(OSObject *owner)
{
    return owner == fOwner ? fRing : NULL;
}

IOReturn PDUSBVideo::message(UInt32 type, IOService *provider, void *argument)
{
    if (type == kIOMessageServiceIsTerminated || type == kIOMessageServiceIsRequestingClose) {
        fGone = true;
        fRunning = false;
        if (fPipe)
            fPipe->Abort();
        IOLockLock(fLock);
        IOLockWakeup(fLock, &fSeq, false);
        IOLockUnlock(fLock);
    }
    return super::message(type, provider, argument);
}

void PDUSBVideo::stop(IOService *provider)
{
    fGone = true;
    if (fOwner)
        stopStream(fOwner);
    if (fDone) {
        if (fWorkLoop)
            fWorkLoop->removeEventSource(fDone);
        fDone->release();
        fDone = NULL;
    }
    if (fGate) {
        if (fWorkLoop)
            fWorkLoop->removeEventSource(fGate);
        fGate->release();
        fGate = NULL;
    }
    if (fStreaming) {
        fStreaming->close(this);
        fStreaming->release();
        fStreaming = NULL;
    }
    if (fControl) {
        fControl->close(this);
        fControl->release();
        fControl = NULL;
    }
    OSSafeReleaseNULL(fDevice);
    super::stop(provider);
}

IOReturn PDUSBVideo::newUserClient(task_t owningTask, void *securityID, UInt32 type, IOUserClient **handler)
{
    PDUSBVideoUserClient *client = OSTypeAlloc(PDUSBVideoUserClient);

    if (!client)
        return kIOReturnNoMemory;
    if (!client->initWithTask(owningTask, securityID, type) || !client->attach(this) || !client->start(this)) {
        client->detach(this);
        client->release();
        return kIOReturnError;
    }
    *handler = client;
    return kIOReturnSuccess;
}

OSDefineMetaClassAndStructors(PDUSBVideoUserClient, IOUserClient);

bool PDUSBVideoUserClient::start(IOService *provider)
{
    fDriver = OSDynamicCast(PDUSBVideo, provider);
    return fDriver && IOUserClient::start(provider);
}

IOReturn PDUSBVideoUserClient::clientClose()
{
    if (fDriver)
        fDriver->stopStream(this);
    terminate();
    return kIOReturnSuccess;
}

IOReturn PDUSBVideoUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
    IOBufferMemoryDescriptor *b = type == 0 ? fDriver->ring(this) : NULL;

    if (!b)
        return kIOReturnNotReady;
    b->retain();
    *memory = b;
    *options = 0;
    return kIOReturnSuccess;
}

IOReturn PDUSBVideoUserClient::sStart(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
    PDUSBVideoUserClient *self = (PDUSBVideoUserClient *)target;
    const uint64_t *in = args->scalarInput;

    if (in[0] > 255 || in[1] > 255 || in[2] > 0xffffffffULL)
        return kIOReturnBadArgument;
    return self->fDriver->startStream(self, (UInt8)in[0], (UInt8)in[1], (UInt32)in[2], args->scalarOutput);
}

IOReturn PDUSBVideoUserClient::sStop(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
    PDUSBVideoUserClient *self = (PDUSBVideoUserClient *)target;
    return self->fDriver->stopStream(self);
}

IOReturn PDUSBVideoUserClient::sWait(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
    PDUSBVideoUserClient *self = (PDUSBVideoUserClient *)target;
    uint64_t ms = args->scalarInput[1];
    return self->fDriver->waitFrame(self, args->scalarInput[0], ms > 5000 ? 5000 : (uint32_t)ms, args->scalarOutput);
}

IOReturn PDUSBVideoUserClient::sStatistics(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
    PDUSBVideoUserClient *self = (PDUSBVideoUserClient *)target;
    self->fDriver->statistics(args->scalarOutput);
    return kIOReturnSuccess;
}

IOReturn PDUSBVideoUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch,
                                              OSObject *target, void *reference)
{
    static const IOExternalMethodDispatch methods[kPDUSBVideoMethodCount] = {
        { &PDUSBVideoUserClient::sStart, 3, 0, 6, 0 },
        { &PDUSBVideoUserClient::sStop, 0, 0, 0, 0 },
        { &PDUSBVideoUserClient::sWait, 2, 0, 5, 0 },
        { &PDUSBVideoUserClient::sStatistics, 0, 0, 5, 0 },
    };

    if (selector >= kPDUSBVideoMethodCount)
        return kIOReturnBadArgument;
    return IOUserClient::externalMethod(selector, args, (IOExternalMethodDispatch *)&methods[selector], this, reference);
}
