// PDUSBBluetooth.cpp - HCI over USB, written from Bluetooth Core 5.4, Vol 4, Part B, after the way FreeBSD's ng_ubt drives it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "PDUSBBluetooth.h"

#include <IOKit/IOLib.h>
#include <IOKit/IODataQueueShared.h>
#include <libkern/OSAtomic.h>

OSDefineMetaClassAndStructors(PDUSBBluetooth, IOService);
OSDefineMetaClassAndStructors(PDBluetoothQueue, IOSharedDataQueue);
OSDefineMetaClassAndStructors(PDUSBBluetoothUserClient, IOUserClient);

enum {
    kHCIRequestType = 0x20,     // class, host to device, to the device: wIndex 0 (Vol 4, Part B, 2.2.1)
    kTimeoutMs = 5000,
    kRetryFirstMs = 10,
    kRetryMaxMs = 1000,
};

static inline UInt16
le16(const UInt8 *p)
{
    return (UInt16)(p[0] | (p[1] << 8));
}

PDBluetoothQueue *
PDBluetoothQueue::withCapacity(UInt32 size)
{
    PDBluetoothQueue *q = new PDBluetoothQueue;
    if (q != NULL && !q->initWithCapacity(size)) {
        q->release();
        q = NULL;
    }
    return q;
}

// whether an entry of n bytes fits behind tail with the reader at head, as enqueue() places it
static bool
fits(UInt32 size, UInt32 head, UInt32 tail, UInt32 n, UInt32 *end)
{
    UInt32 e = n + DATA_QUEUE_ENTRY_HEADER_SIZE;
    if (tail >= head) {
        if (e <= size - tail) {
            *end = tail + e;
            return true;
        }
        if (head > e) {
            *end = e;
            return true;
        }
        return false;
    }
    if (head - tail > e) {
        *end = tail + e;
        return true;
    }
    return false;
}

// enqueue only if an entry of keep bytes still fits behind it; the reader only frees room
bool
PDBluetoothQueue::enqueueKeeping(void *data, UInt32 size, UInt32 keep)
{
    UInt32 qs = getQueueSize();
    UInt32 tail = __c11_atomic_load((_Atomic UInt32 *)&dataQueue->tail, __ATOMIC_RELAXED);
    UInt32 head = __c11_atomic_load((_Atomic UInt32 *)&dataQueue->head, __ATOMIC_ACQUIRE);
    UInt32 end;

    if (size > PDBT_MAX_PACKET || tail > qs || head > qs)
        return false;
    if (!fits(qs, head, tail, size, &end) || !fits(qs, head, end, keep, &end))
        return false;
    return enqueue(data, size);
}

// ---- matching and setup ----

// the HCI interface has the interrupt endpoint; the isochronous one shares its class triple
IOService *
PDUSBBluetooth::probe(IOService *provider, SInt32 *score)
{
    IOUSBInterface *intf = OSDynamicCast(IOUSBInterface, provider);
    const IOUSBDescriptorHeader *d = NULL;
    bool intr = false, bin = false, bout = false;

    if (intf == NULL || IOService::probe(provider, score) == NULL)
        return NULL;
    while ((d = intf->FindNextAssociatedDescriptor(d, kUSBEndpointDesc)) != NULL) {
        const IOUSBEndpointDescriptor *ed = (const IOUSBEndpointDescriptor *)d;
        UInt8 type = ed->bmAttributes & 3;

        if (type == kUSBInterrupt && (ed->bEndpointAddress & 0x80))
            intr = true;
        else if (type == kUSBBulk)
            (ed->bEndpointAddress & 0x80) ? (bin = true) : (bout = true);
    }
    return intr && bin && bout ? this : NULL;
}

bool
PDUSBBluetooth::findPipes(void)
{
    for (UInt8 i = 0; i < 32; i++) {
        IOUSBPipe *p = fInterface->GetPipeObj(i);
        const IOUSBEndpointDescriptor *ed = p ? p->GetEndpointDescriptor() : NULL;

        if (ed == NULL)
            continue;
        UInt8 type = ed->bmAttributes & 3;
        bool in = (ed->bEndpointAddress & 0x80) != 0;
        if (type == kUSBInterrupt && in && fIntrIn == NULL)
            fIntrIn = p;
        else if (type == kUSBBulk && in && fBulkIn == NULL)
            fBulkIn = p;
        else if (type == kUSBBulk && !in && fBulkOut == NULL)
            fBulkOut = p;
    }
    return fIntrIn != NULL && fBulkIn != NULL && fBulkOut != NULL;
}

bool
PDUSBBluetooth::start(IOService *provider)
{
    fInterface = OSDynamicCast(IOUSBInterface, provider);
    if (fInterface == NULL || !IOService::start(provider))
        return false;
    fDevice = fInterface->GetDevice();
    if (fDevice == NULL || !fInterface->open(this)) {
        IOLog("PDUSBBluetooth: cannot open the interface\n");
        IOService::stop(provider);
        return false;
    }
    if (!findPipes()) {
        IOLog("PDUSBBluetooth: the interface lacks its endpoints\n");
        goto fail;
    }

    fLock = IOLockAlloc();
    fWriteLock = IOLockAlloc();
    fEvtStream.mem = (UInt8 *)IOMalloc(1 + kEvtCap);
    fAclStream.mem = (UInt8 *)IOMalloc(PDBT_MAX_PACKET);
    fTxMem = IOBufferMemoryDescriptor::withCapacity(PDBT_MAX_PACKET, kIODirectionOut);
    if (fLock == NULL || fWriteLock == NULL || fEvtStream.mem == NULL || fAclStream.mem == NULL ||
        fTxMem == NULL)
        goto fail;
    fEvtStream.mem[0] = PDBT_H4_EVT;
    fEvtStream.buf = fEvtStream.mem + 1;
    fAclStream.mem[0] = PDBT_H4_ACL;
    fAclStream.buf = fAclStream.mem + 1;
    fEvtStream.type = PDBT_H4_EVT;
    fEvtStream.header = 2;
    fEvtStream.cap = kEvtCap;
    fAclStream.type = PDBT_H4_ACL;
    fAclStream.header = 4;
    fAclStream.cap = PDBT_MAX_PACKET - 1;

    fEvt.owner = this;
    fEvt.pipe = fIntrIn;
    fEvt.size = fIntrIn->GetEndpointDescriptor()->wMaxPacketSize & 0x7ff;
    if (fEvt.size == 0)
        fEvt.size = 16;
    fEvt.mem = IOBufferMemoryDescriptor::withCapacity(fEvt.size, kIODirectionIn);
    fEvt.again = thread_call_allocate_with_options(&PDUSBBluetooth::resubmit, this, THREAD_CALL_PRIORITY_KERNEL,
        THREAD_CALL_OPTIONS_ONCE);
    if (fEvt.mem == NULL || fEvt.again == NULL)
        goto fail;
    for (int i = 0; i < kAclInBuffers; i++) {
        Xfer *x = &fAcl[i];
        x->owner = this;
        x->pipe = fBulkIn;
        x->size = kAclInSize;
        x->mem = IOBufferMemoryDescriptor::withCapacity(kAclInSize, kIODirectionIn);
        x->again = thread_call_allocate_with_options(&PDUSBBluetooth::resubmit, this, THREAD_CALL_PRIORITY_KERNEL,
            THREAD_CALL_OPTIONS_ONCE);
        if (x->mem == NULL || x->again == NULL)
            goto fail;
    }

    fOnline = true;
    submit(&fEvt);
    for (int i = 0; i < kAclInBuffers; i++)
        submit(&fAcl[i]);
    IOLog("PDUSBBluetooth: %04x:%04x interface %u\n", fDevice->GetVendorID(), fDevice->GetProductID(),
        fInterface->GetInterfaceNumber());
    registerService();
    return true;

fail:
    shutdown();
    IOService::stop(provider);
    return false;
}

// No new method call or read from here on. The host stack's queue gets a last entry, the
// controller is gone, and a wakeup; it is still there, the user client below us stops later.
void
PDUSBBluetooth::offline(void)
{
    if (fLock == NULL)
        return;
    IOLockLock(fLock);
    if (fOnline) {
        fOnline = false;
        // in the room kept for it, unless an overflow mark took it and ends the queue already
        if (fQueue != NULL && !fOverflowed) {
            UInt8 gone = PDBT_H4_GONE;
            if (!fQueue->enqueue(&gone, 1))
                fQueue->wake();
        }
    }
    IOLockUnlock(fLock);
}

// Offline, then every read and method call out, then the interface closed: done when the
// interface terminates (we hold it open, so the stop waits for this) or a start fails.
void
PDUSBBluetooth::shutdown(void)
{
    if (fDown)
        return;
    fDown = true;
    offline();
    // nothing schedules another read now (again() checks under fLock); a resubmit already
    // queued goes, one running finishes its Read() first (a once-only call is waited for),
    // so the Abort below also ends that read
    Xfer *all[1 + kAclInBuffers] = { &fEvt };
    for (int i = 0; i < kAclInBuffers; i++)
        all[1 + i] = &fAcl[i];
    for (Xfer *x : all)
        if (x->again != NULL)
            thread_call_cancel_wait(x->again);
    if (fIntrIn != NULL)
        fIntrIn->Abort();
    if (fBulkIn != NULL)
        fBulkIn->Abort();
    if (fBulkOut != NULL)
        fBulkOut->Abort();
    if (fLock != NULL) {
        IOLockLock(fLock);
        // every read out ends: a resubmit that was running has issued its Read() before the
        // cancel above returned, and Abort() completes each pipe's queued reads with
        // kIOReturnAborted (a synchronous controller completes a read inside Read()); the
        // completion sees the unit offline and schedules nothing. A method call inside sees
        // the unit offline and leaves, its transfers bounded by kTimeoutMs.
        while (fReadsOut > 0)
            IOLockSleep(fLock, &fReadsOut, THREAD_UNINT);
        while (fUsers > 0)
            IOLockSleep(fLock, &fUsers, THREAD_UNINT);
        IOLockUnlock(fLock);
    }
    if (fInterface != NULL && fInterface->isOpen(this))
        fInterface->close(this);
}

bool
PDUSBBluetooth::willTerminate(IOService *provider, IOOptionBits options)
{
    offline();
    return IOService::willTerminate(provider, options);
}

bool
PDUSBBluetooth::didTerminate(IOService *provider, IOOptionBits options, bool *defer)
{
    shutdown();
    return IOService::didTerminate(provider, options, defer);
}

void
PDUSBBluetooth::stop(IOService *provider)
{
    shutdown();
    IOService::stop(provider);
}

void
PDUSBBluetooth::free(void)
{
    Xfer *all[1 + kAclInBuffers] = { &fEvt };
    for (int i = 0; i < kAclInBuffers; i++)
        all[1 + i] = &fAcl[i];
    for (Xfer *x : all) {
        if (x->again != NULL)
            thread_call_free(x->again);
        OSSafeReleaseNULL(x->mem);
    }
    OSSafeReleaseNULL(fTxMem);
    OSSafeReleaseNULL(fQueue);
    if (fEvtStream.mem != NULL)
        IOFree(fEvtStream.mem, 1 + kEvtCap);
    if (fAclStream.mem != NULL)
        IOFree(fAclStream.mem, PDBT_MAX_PACKET);
    if (fLock != NULL)
        IOLockFree(fLock);
    if (fWriteLock != NULL)
        IOLockFree(fWriteLock);
    IOService::free();
}

// ---- input: the interrupt and bulk in pipes ----

static uint64_t
deadline(uint32_t ms)
{
    uint64_t d;
    clock_interval_to_deadline(ms, kMillisecondScale, &d);
    return d;
}

// the next read of x, now or ms later, unless the unit went offline: under fLock, so stop()
// knows that after it set fOnline no thread call is entered again
void
PDUSBBluetooth::again(Xfer *x, UInt32 ms)
{
    IOLockLock(fLock);
    if (fOnline) {
        if (ms == 0)
            thread_call_enter1(x->again, x);
        else
            thread_call_enter1_delayed(x->again, x, deadline(ms));
    }
    IOLockUnlock(fLock);
}

// a count, not a flag per transfer: a resubmit can start the next read of x before the completion
// of the last one has returned, and both must be waited for
void
PDUSBBluetooth::readEnded(void)
{
    IOLockLock(fLock);
    if (--fReadsOut == 0)
        IOLockWakeup(fLock, &fReadsOut, false);
    IOLockUnlock(fLock);
}

void
PDUSBBluetooth::submit(Xfer *x)
{
    x->completion.target = x;
    x->completion.action = &PDUSBBluetooth::readDone;
    x->completion.parameter = NULL;
    x->mem->setLength(x->size);
    // under fLock, so a read starts only before shutdown() sets fOnline and is counted for it
    IOLockLock(fLock);
    if (!fOnline) {
        IOLockUnlock(fLock);
        return;
    }
    fReadsOut++;
    UInt32 gen = ++x->gen;
    IOLockUnlock(fLock);
    IOReturn r = x->pipe->Read(x->mem, 0, 0, x->size, &x->completion);
    if (r != kIOReturnSuccess) {
        // a synchronous controller runs the completion inside Read() and returns its error too:
        // then the read ended there, and that completion has scheduled the next one
        IOLockLock(fLock);
        bool completed = (SInt32)(x->doneGen - gen) >= 0;
        IOLockUnlock(fLock);
        if (!completed) {
            readEnded();
            again(x, backoff(x, r));
        }
        return;
    }
}

// after an error the next read waits 10 ms, twice that after the next one, up to a second;
// said once per run of errors
UInt32
PDUSBBluetooth::backoff(Xfer *x, IOReturn r)
{
    if (!x->failing)
        IOLog("PDUSBBluetooth: read on endpoint 0x%02x: 0x%x, retrying\n",
            x->pipe->GetEndpointDescriptor()->bEndpointAddress, r);
    x->failing = true;
    x->delay = x->delay == 0 ? kRetryFirstMs : (x->delay * 2 < kRetryMaxMs ? x->delay * 2 : kRetryMaxMs);
    return x->delay;
}

void
PDUSBBluetooth::readDone(void *target, void *, IOReturn status, UInt32 remaining)
{
    Xfer *x = (Xfer *)target;
    PDUSBBluetooth *me = x->owner;

    IOLockLock(me->fLock);
    x->doneGen = x->gen;
    IOLockUnlock(me->fLock);
    // offline: shutdown() aborted it, or is about to; an abort while online (a stopped endpoint)
    // is no fault of the controller, the next read goes out in 10 ms and fOnline ends the chain
    if (!me->fOnline) {
        me->readEnded();
        return;
    }
    UInt32 ms = 0;
    if (status == kIOReturnSuccess && remaining <= x->size) {
        UInt32 n = x->size - remaining;
        IOLockLock(me->fLock);
        me->feed(x == &me->fEvt ? &me->fEvtStream : &me->fAclStream,
            (const UInt8 *)x->mem->getBytesNoCopy(), n, n < x->size);
        IOLockUnlock(me->fLock);
        x->failing = false;
        x->delay = 0;
    } else if (status == kIOReturnAborted) {
        ms = kRetryFirstMs;
    } else {
        if (status == kIOUSBPipeStalled)
            x->pipe->ClearPipeStall(true);
        ms = me->backoff(x, status == kIOReturnSuccess ? kIOReturnOverrun : status);
    }
    // a completion can run inside Read(), so the next read goes out from a thread, later after an error;
    // this one counts until here, so shutdown() can't finish while the completion still uses the unit
    me->again(x, ms);
    me->readEnded();
}

void
PDUSBBluetooth::resubmit(thread_call_param_t self, thread_call_param_t xfer)
{
    ((PDUSBBluetooth *)self)->submit((Xfer *)xfer);
}

UInt32
PDUSBBluetooth::packetLength(const Stream *s) const
{
    if (s->type == PDBT_H4_EVT)
        return 2 + s->buf[1];
    return 4 + le16(s->buf + 2);
}

// An event or an ACL packet can span transfers, and a transfer that fills its buffer can
// end inside one; a short transfer ends the packet it carries. Called with fLock held.
void
PDUSBBluetooth::feed(Stream *s, const UInt8 *p, UInt32 n, bool shortTransfer)
{
    while (n > 0) {
        if (s->skip > 0) {
            UInt32 take = n < s->skip ? n : s->skip;
            s->skip -= take;
            p += take;
            n -= take;
            continue;
        }
        UInt32 want = s->len < s->header ? s->header : packetLength(s);
        if (want > s->cap) {
            s->skip = want - s->len;
            s->len = 0;
            fDropped++;
            continue;
        }
        UInt32 take = want - s->len;
        if (take > n)
            take = n;
        memcpy(s->buf + s->len, p, take);
        s->len += take;
        p += take;
        n -= take;
        if (s->len >= s->header && s->len == packetLength(s)) {
            queuePacket(s);
            s->len = 0;
        }
    }
    if (shortTransfer && (s->len > 0 || s->skip > 0)) {
        if (s->len > 0)
            fDropped++;
        s->len = 0;
        s->skip = 0;
    }
}

// one entry per packet, the indicator first; called with fLock held
void
PDUSBBluetooth::queuePacket(Stream *s)
{
    // with no client nothing is counted: the one that opens next starts with a reset
    if (fQueue == NULL || fClient == NULL)
        return;
    if (fOverflowed) {
        fDropped++;
        return;
    }
    if (fQueue->enqueueKeeping(s->mem, 1 + s->len, 1))
        return;
    // the client is behind; a lost event leaves its host out of step with the controller, so the
    // mark goes in the room kept for it and the client starts over
    UInt8 mark = PDBT_H4_OVERFLOW;
    if (!fQueue->enqueue(&mark, 1))
        fQueue->wake();
    IOLog("PDUSBBluetooth: the queue is full, the client has to start over\n");
    fOverflowed = true;
    fDropped++;
}

// ---- for the user client ----

bool
PDUSBBluetooth::enter(void)
{
    IOLockLock(fLock);
    bool ok = fOnline;
    if (ok)
        fUsers++;
    IOLockUnlock(fLock);
    return ok;
}

void
PDUSBBluetooth::leave(void)
{
    IOLockLock(fLock);
    if (--fUsers == 0)
        IOLockWakeup(fLock, &fUsers, false);
    IOLockUnlock(fLock);
}

IOReturn
PDUSBBluetooth::openClient(PDUSBBluetoothUserClient *client)
{
    PDBluetoothQueue *q = PDBluetoothQueue::withCapacity(kQueueSize);
    if (q == NULL)
        return kIOReturnNoMemory;
    IOReturn r = kIOReturnSuccess;
    IOLockLock(fLock);
    if (!fOnline)
        r = kIOReturnOffline;
    else if (fClient != NULL)
        r = kIOReturnExclusiveAccess;
    else {
        fClient = client;
        fQueue = q;
        fDropped = 0;
        fOverflowed = false;
        fEvtStream.len = fEvtStream.skip = 0;
        fAclStream.len = fAclStream.skip = 0;
        q = NULL;
    }
    IOLockUnlock(fLock);
    OSSafeReleaseNULL(q);
    return r;
}

void
PDUSBBluetooth::closeClient(PDUSBBluetoothUserClient *client)
{
    PDBluetoothQueue *q = NULL;
    IOLockLock(fLock);
    if (fClient == client) {
        fClient = NULL;
        q = fQueue;
        fQueue = NULL;
    }
    IOLockUnlock(fLock);
    OSSafeReleaseNULL(q);
}

IOMemoryDescriptor *
PDUSBBluetooth::queueMemory(void)
{
    IOLockLock(fLock);
    // a new descriptor, already retained for the caller
    IOMemoryDescriptor *m = fQueue != NULL ? fQueue->getMemoryDescriptor() : NULL;
    IOLockUnlock(fLock);
    return m;
}

void
PDUSBBluetooth::setQueuePort(mach_port_t port)
{
    IOLockLock(fLock);
    if (fQueue != NULL)
        fQueue->setNotificationPort(port);
    IOLockUnlock(fLock);
}

void
PDUSBBluetooth::info(struct pdbt_info *in)
{
    bzero(in, sizeof(*in));
    in->vendor = fDevice->GetVendorID();
    in->product = fDevice->GetProductID();
    in->release = fDevice->GetDeviceRelease();
    in->interface = fInterface->GetInterfaceNumber();
    in->acl_out_max = fBulkOut->GetEndpointDescriptor()->wMaxPacketSize & 0x7ff;
    in->evt_max = (UInt16)fEvt.size;
    in->dropped = fDropped;
}

IOReturn
PDUSBBluetooth::control(UInt8 type, UInt8 req, UInt16 value, UInt16 index, void *data, UInt16 len,
    UInt32 timeout, UInt32 *done)
{
    IOUSBDevRequest r;

    r.bmRequestType = type;
    r.bRequest = req;
    r.wValue = value;
    r.wIndex = index;
    r.wLength = len;
    r.pData = data;
    r.wLenDone = 0;
    IOReturn ret = fDevice->DeviceRequest(&r, timeout, timeout);
    if (done != NULL)
        *done = r.wLenDone;
    return ret;
}

IOReturn
PDUSBBluetooth::bulkOut(const void *data, UInt32 len, UInt32 timeout)
{
    if (data != fTxMem->getBytesNoCopy())
        memmove(fTxMem->getBytesNoCopy(), data, len);
    fTxMem->setLength(len);
    IOReturn r = fBulkOut->Write(fTxMem, timeout, timeout, len);
    // a packet that is whole USB packets ends with a zero length one, so the controller sees its end
    UInt16 packet = fBulkOut->GetEndpointDescriptor()->wMaxPacketSize & 0x7ff;
    if (r == kIOReturnSuccess && packet != 0 && len % packet == 0)
        r = fBulkOut->Write(fTxMem, timeout, timeout, (IOByteCount)0);
    if (r == kIOUSBPipeStalled)
        fBulkOut->ClearPipeStall(true);
    return r;
}

// a command on the default pipe, ACL data on bulk out
IOReturn
PDUSBBluetooth::send(UInt8 type, const UInt8 *b, UInt32 n)
{
    if (n >= PDBT_MAX_PACKET)
        return kIOReturnBadArgument;
    IOReturn r;
    IOLockLock(fWriteLock);
    if (type == PDBT_H4_CMD && n >= 3 && n == 3 + (UInt32)b[2]) {
        memcpy(fTxMem->getBytesNoCopy(), b, n);
        r = control(kHCIRequestType, 0, 0, 0, fTxMem->getBytesNoCopy(),
            (UInt16)n, kTimeoutMs, NULL);
    } else if (type == PDBT_H4_ACL && n >= 4 && n == 4 + (UInt32)le16(b + 2))
        r = bulkOut(b, n, kTimeoutMs);
    else
        r = kIOReturnBadArgument;
    IOLockUnlock(fWriteLock);
    return r;
}

// ---- the user client ----

const IOExternalMethodDispatch PDUSBBluetoothUserClient::sMethods[kPDBTMethodCount] = {
    // kPDBTMethodSendCommand
    { (IOExternalMethodAction)&PDUSBBluetoothUserClient::sSendCommand, 0, kIOUCVariableStructureSize, 0, 0 },
    // kPDBTMethodSendACL
    { (IOExternalMethodAction)&PDUSBBluetoothUserClient::sSendACL, 0, kIOUCVariableStructureSize, 0, 0 },
    // kPDBTMethodInfo
    { (IOExternalMethodAction)&PDUSBBluetoothUserClient::sInfo, 0, 0, 0, sizeof(struct pdbt_info) },
};

enum { kUCBufSize = PDBT_MAX_PACKET };

bool
PDUSBBluetoothUserClient::initWithTask(task_t owningTask, void *securityID, UInt32 type)
{
    // the host stack is a root daemon: the HCI carries every link's keys
    if (clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
        return false;
    if (!IOUserClient::initWithTask(owningTask, securityID, type))
        return false;
    fBuf = (UInt8 *)IOMalloc(kUCBufSize);
    fBufLock = IOLockAlloc();
    return fBuf != NULL && fBufLock != NULL;
}

bool
PDUSBBluetoothUserClient::start(IOService *provider)
{
    fOwner = OSDynamicCast(PDUSBBluetooth, provider);
    if (fOwner == NULL || !IOUserClient::start(provider)) {
        fOwner = NULL;
        return false;
    }
    fOwner->retain();
    if (fOwner->openClient(this) != kIOReturnSuccess) {
        IOUserClient::stop(provider);
        return false;
    }
    fOpen = true;
    return true;
}

// from clientClose and from stop, which can run at once: the state changes under fBufLock
void
PDUSBBluetoothUserClient::close(void)
{
    IOLockLock(fBufLock);
    bool wasOpen = fOpen;
    mach_port_t port = fPort;
    fOpen = false;
    fPort = MACH_PORT_NULL;
    IOLockUnlock(fBufLock);
    if (wasOpen)
        fOwner->closeClient(this);
    // the queue is gone with the close, nothing sends to the port any more
    if (port != MACH_PORT_NULL)
        releaseNotificationPort(port);
}

void
PDUSBBluetoothUserClient::stop(IOService *provider)
{
    close();
    IOUserClient::stop(provider);
}

void
PDUSBBluetoothUserClient::free(void)
{
    if (fBuf != NULL)
        IOFree(fBuf, kUCBufSize);
    if (fBufLock != NULL)
        IOLockFree(fBufLock);
    if (fPort != MACH_PORT_NULL)
        releaseNotificationPort(fPort);
    OSSafeReleaseNULL(fOwner);
    IOUserClient::free();
}

IOReturn
PDUSBBluetoothUserClient::clientClose(void)
{
    close();
    terminate();
    return kIOReturnSuccess;
}

IOReturn
PDUSBBluetoothUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
    if (type != 0)
        return kIOReturnBadArgument;
    if (!fOwner->enter())
        return kIOReturnOffline;
    IOLockLock(fBufLock);
    IOMemoryDescriptor *m = fOpen ? fOwner->queueMemory() : NULL;
    IOLockUnlock(fBufLock);
    fOwner->leave();
    if (m == NULL)
        return kIOReturnNotOpen;
    *options = 0;
    *memory = m;
    return kIOReturnSuccess;
}

IOReturn
PDUSBBluetoothUserClient::registerNotificationPort(mach_port_t port, UInt32 type, io_user_reference_t)
{
    if (type != 0)
        return kIOReturnBadArgument;
    // on an error return the port is not ours: the kernel drops the request with its right
    if (!fOwner->enter())
        return kIOReturnOffline;
    IOLockLock(fBufLock);
    if (!fOpen) {
        IOLockUnlock(fBufLock);
        fOwner->leave();
        return kIOReturnNotOpen;
    }
    mach_port_t old = fPort;
    fPort = port;
    fOwner->setQueuePort(port);
    IOLockUnlock(fBufLock);
    fOwner->leave();
    if (old != MACH_PORT_NULL)
        releaseNotificationPort(old);
    return kIOReturnSuccess;
}

IOReturn
PDUSBBluetoothUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
    IOExternalMethodDispatch *, OSObject *, void *)
{
    if (selector >= kPDBTMethodCount)
        return kIOReturnBadArgument;
    if (!fOwner->enter())
        return kIOReturnOffline;
    // held across the command's USB transfer, so a close meanwhile waits for it, up to its 5 s timeout
    IOLockLock(fBufLock);
    IOReturn r = fOpen ? IOUserClient::externalMethod(selector, args,
        (IOExternalMethodDispatch *)&sMethods[selector], this, NULL) : kIOReturnNotOpen;
    IOLockUnlock(fBufLock);
    fOwner->leave();
    return r;
}

IOReturn
PDUSBBluetoothUserClient::input(IOExternalMethodArguments *a, void *buf, UInt32 cap, UInt32 *len)
{
    if (a->structureInputDescriptor != NULL) {
        IOByteCount n = a->structureInputDescriptor->getLength();
        if (n > cap)
            return kIOReturnBadArgument;
        if (a->structureInputDescriptor->prepare() != kIOReturnSuccess)
            return kIOReturnVMError;
        IOByteCount got = a->structureInputDescriptor->readBytes(0, buf, n);
        a->structureInputDescriptor->complete();
        if (got != n)
            return kIOReturnVMError;
        *len = (UInt32)n;
        return kIOReturnSuccess;
    }
    if (a->structureInputSize > cap)
        return kIOReturnBadArgument;
    memcpy(buf, a->structureInput, a->structureInputSize);
    *len = a->structureInputSize;
    return kIOReturnSuccess;
}

IOReturn
PDUSBBluetoothUserClient::sendPacket(UInt8 type, IOExternalMethodArguments *a)
{
    UInt32 n;
    IOReturn r = input(a, fBuf, PDBT_MAX_PACKET - 1, &n);
    return r == kIOReturnSuccess ? fOwner->send(type, fBuf, n) : r;
}

IOReturn
PDUSBBluetoothUserClient::sSendCommand(PDUSBBluetoothUserClient *self, void *, IOExternalMethodArguments *a)
{
    return self->sendPacket(PDBT_H4_CMD, a);
}

IOReturn
PDUSBBluetoothUserClient::sSendACL(PDUSBBluetoothUserClient *self, void *, IOExternalMethodArguments *a)
{
    return self->sendPacket(PDBT_H4_ACL, a);
}

IOReturn
PDUSBBluetoothUserClient::sInfo(PDUSBBluetoothUserClient *self, void *, IOExternalMethodArguments *a)
{
    self->fOwner->info((struct pdbt_info *)a->structureOutput);
    return kIOReturnSuccess;
}

