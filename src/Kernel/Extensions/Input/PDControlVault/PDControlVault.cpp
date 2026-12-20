// PDControlVault.cpp - transport for a ControlVault fingerprint device, written from PD's ControlVault protocol notes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// The kext moves frames and nothing else: the session crypto and the protocol live in cvfpd.

#include "PDControlVault.h"

#include <IOKit/IOLib.h>
#include <IOKit/IODataQueueShared.h>

OSDefineMetaClassAndStructors(PDControlVault, IOService);
OSDefineMetaClassAndStructors(PDControlVaultQueue, IOSharedDataQueue);
OSDefineMetaClassAndStructors(PDControlVaultUserClient, IOUserClient);

enum {
    kWriteTimeoutMs = 3000,
    kReadTimeoutMs = 4000,
    kRetryFirstMs = 10,
    kRetryMaxMs = 1000,
    kEventReplyReady = 0,
    kEventLast = 4,
};

static inline UInt32
le32(const UInt8 *p)
{
    return (UInt32)p[0] | (UInt32)p[1] << 8 | (UInt32)p[2] << 16 | (UInt32)p[3] << 24;
}

PDControlVaultQueue *
PDControlVaultQueue::withCapacity(UInt32 size)
{
    PDControlVaultQueue *q = new PDControlVaultQueue;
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

// enqueue only if an entry of keep bytes still fits behind it, so the last mark always has room
bool
PDControlVaultQueue::enqueueKeeping(void *data, UInt32 size, UInt32 keep)
{
    UInt32 qs = getQueueSize();
    UInt32 tail = __c11_atomic_load((_Atomic UInt32 *)&dataQueue->tail, __ATOMIC_RELAXED);
    UInt32 head = __c11_atomic_load((_Atomic UInt32 *)&dataQueue->head, __ATOMIC_ACQUIRE);
    UInt32 end;

    if (tail > qs || head > qs)
        return false;
    if (!fits(qs, head, tail, size, &end) || !fits(qs, head, end, keep, &end))
        return false;
    return enqueue(data, size);
}

// ---- matching and setup ----

IOService *
PDControlVault::probe(IOService *provider, SInt32 *score)
{
    IOUSBInterface *intf = OSDynamicCast(IOUSBInterface, provider);

    if (intf == NULL || intf->GetInterfaceNumber() != 0 || IOService::probe(provider, score) == NULL)
        return NULL;
    return this;
}

bool
PDControlVault::findPipes(void)
{
    for (UInt8 i = 0; i < 32; i++) {
        IOUSBPipe *p = fInterface->GetPipeObj(i);
        const IOUSBEndpointDescriptor *ed = p ? p->GetEndpointDescriptor() : NULL;

        if (ed == NULL)
            continue;
        UInt8 type = ed->bmAttributes & 3;
        if (type == kUSBInterrupt && ed->bEndpointAddress == 0x85)
            fIntrIn = p;
        else if (type == kUSBBulk && ed->bEndpointAddress == 0x81)
            fBulkIn = p;
        else if (type == kUSBBulk && ed->bEndpointAddress == 0x01)
            fBulkOut = p;
    }
    return fIntrIn != NULL && fBulkIn != NULL && fBulkOut != NULL;
}

bool
PDControlVault::start(IOService *provider)
{
    fInterface = OSDynamicCast(IOUSBInterface, provider);
    if (fInterface == NULL || !IOService::start(provider))
        return false;
    fDevice = fInterface->GetDevice();
    if (fDevice == NULL || !fInterface->open(this)) {
        IOLog("PDControlVault: cannot open the interface\n");
        IOService::stop(provider);
        return false;
    }
    if (!findPipes()) {
        IOLog("PDControlVault: the interface lacks its endpoints\n");
        goto fail;
    }
    fLock = IOLockAlloc();
    fWriteLock = IOLockAlloc();
    fIntrSize = fIntrIn->GetEndpointDescriptor()->wMaxPacketSize & 0x7ff;
    if (fIntrSize < 8)
        fIntrSize = 8;
    fIntrMem = IOBufferMemoryDescriptor::withCapacity(fIntrSize, kIODirectionIn);
    fBulkMem = IOBufferMemoryDescriptor::withCapacity(kBulkInSize, kIODirectionIn);
    fEntry = (UInt8 *)IOMalloc(sizeof(struct pdcv_entry) + PDCV_MAX_FRAME);
    fTxMem = IOBufferMemoryDescriptor::withCapacity(PDCV_MAX_FRAME, kIODirectionOut);
    fAgain = thread_call_allocate_with_options(&PDControlVault::resubmit, this, THREAD_CALL_PRIORITY_KERNEL,
        THREAD_CALL_OPTIONS_ONCE);
    fBulk = thread_call_allocate_with_options(&PDControlVault::bulkWork, this, THREAD_CALL_PRIORITY_KERNEL,
        THREAD_CALL_OPTIONS_ONCE);
    if (fLock == NULL || fWriteLock == NULL || fIntrMem == NULL || fBulkMem == NULL || fEntry == NULL || fTxMem == NULL ||
        fAgain == NULL || fBulk == NULL)
        goto fail;

    fOnline = true;
    submit();
    IOLog("PDControlVault: %04x:%04x interface 0\n", fDevice->GetVendorID(), fDevice->GetProductID());
    registerService();
    return true;

fail:
    shutdown();
    IOService::stop(provider);
    return false;
}

void
PDControlVault::offline(void)
{
    if (fLock == NULL)
        return;
    IOLockLock(fLock);
    if (fOnline) {
        fOnline = false;
        if (fQueue != NULL && !fOverflowed) {
            struct pdcv_entry e = { PDCV_ENTRY_GONE, 0 };
            if (!fQueue->enqueue(&e, sizeof(e)))
                fQueue->wake();
        }
    }
    IOLockUnlock(fLock);
}

void
PDControlVault::shutdown(void)
{
    if (fDown)
        return;
    fDown = true;
    offline();
    if (fAgain != NULL)
        thread_call_cancel_wait(fAgain);
    if (fIntrIn != NULL)
        fIntrIn->Abort();
    if (fBulkIn != NULL)
        fBulkIn->Abort();
    if (fBulkOut != NULL)
        fBulkOut->Abort();
    // a bulk read in progress ends with the abort or its timeout
    if (fBulk != NULL)
        thread_call_cancel_wait(fBulk);
    if (fLock != NULL) {
        IOLockLock(fLock);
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
PDControlVault::willTerminate(IOService *provider, IOOptionBits options)
{
    offline();
    return IOService::willTerminate(provider, options);
}

bool
PDControlVault::didTerminate(IOService *provider, IOOptionBits options, bool *defer)
{
    shutdown();
    return IOService::didTerminate(provider, options, defer);
}

void
PDControlVault::stop(IOService *provider)
{
    shutdown();
    IOService::stop(provider);
}

void
PDControlVault::free(void)
{
    if (fAgain != NULL)
        thread_call_free(fAgain);
    if (fBulk != NULL)
        thread_call_free(fBulk);
    OSSafeReleaseNULL(fIntrMem);
    OSSafeReleaseNULL(fBulkMem);
    if (fEntry != NULL)
        IOFree(fEntry, sizeof(struct pdcv_entry) + PDCV_MAX_FRAME);
    OSSafeReleaseNULL(fTxMem);
    OSSafeReleaseNULL(fQueue);
    if (fLock != NULL)
        IOLockFree(fLock);
    if (fWriteLock != NULL)
        IOLockFree(fWriteLock);
    IOService::free();
}

// ---- input ----

static uint64_t
deadline(uint32_t ms)
{
    uint64_t d;
    clock_interval_to_deadline(ms, kMillisecondScale, &d);
    return d;
}

void
PDControlVault::again(UInt32 ms)
{
    IOLockLock(fLock);
    if (fOnline) {
        if (ms == 0)
            thread_call_enter(fAgain);
        else
            thread_call_enter_delayed(fAgain, deadline(ms));
    }
    IOLockUnlock(fLock);
}

void
PDControlVault::readEnded(void)
{
    IOLockLock(fLock);
    if (--fReadsOut == 0)
        IOLockWakeup(fLock, &fReadsOut, false);
    IOLockUnlock(fLock);
}

void
PDControlVault::submit(void)
{
    fCompletion.target = this;
    fCompletion.action = &PDControlVault::readDone;
    fCompletion.parameter = NULL;
    fIntrMem->setLength(fIntrSize);
    IOLockLock(fLock);
    if (!fOnline) {
        IOLockUnlock(fLock);
        return;
    }
    fReadsOut++;
    IOLockUnlock(fLock);
    IOReturn r = fIntrIn->Read(fIntrMem, 0, 0, fIntrSize, &fCompletion);
    if (r != kIOReturnSuccess) {
        // the completion has not run: a synchronous error from the controller
        readEnded();
        fDelay = fDelay == 0 ? kRetryFirstMs : (fDelay * 2 < kRetryMaxMs ? fDelay * 2 : kRetryMaxMs);
        again(fDelay);
    }
}

// one packet on 0x85: two little-endian words, event type and value
void
PDControlVault::readDone(void *target, void *, IOReturn status, UInt32 remaining)
{
    PDControlVault *me = (PDControlVault *)target;

    if (!me->fOnline) {
        me->readEnded();
        return;
    }
    UInt32 ms = 0;
    if (status == kIOReturnSuccess && remaining <= me->fIntrSize && me->fIntrSize - remaining >= 8) {
        const UInt8 *p = (const UInt8 *)me->fIntrMem->getBytesNoCopy();
        UInt32 type = le32(p), value = le32(p + 4);
        me->fDelay = 0;
        if (type >= 1 && type <= kEventLast) {
            me->put(PDCV_ENTRY_EVENT, p, 8);
        } else {
            bool kick = false;
            IOLockLock(me->fLock);
            if (me->fPendingCount < kPending) {
                me->fPendingLen[(me->fPendingHead + me->fPendingCount) % kPending] = value;
                me->fPendingCount++;
                kick = true;
            }
            IOLockUnlock(me->fLock);
            if (kick)
                thread_call_enter(me->fBulk);
            else
                me->put(PDCV_ENTRY_DROPPED, NULL, 0);
        }
    } else if (status == kIOReturnAborted) {
        ms = kRetryFirstMs;
    } else {
        if (status == kIOUSBPipeStalled)
            me->fIntrIn->ClearPipeStall(true);
        me->fDelay = me->fDelay == 0 ? kRetryFirstMs : (me->fDelay * 2 < kRetryMaxMs ? me->fDelay * 2 : kRetryMaxMs);
        ms = me->fDelay;
    }
    me->again(ms);
    me->readEnded();
}

void
PDControlVault::resubmit(thread_call_param_t self, thread_call_param_t)
{
    ((PDControlVault *)self)->submit();
}

void
PDControlVault::bulkWork(thread_call_param_t self, thread_call_param_t)
{
    ((PDControlVault *)self)->readReplies();
}

// Every announced reply is read, also one too large to pass on, so the next frame starts clean.
void
PDControlVault::readReplies(void)
{
    for (;;) {
        IOLockLock(fLock);
        if (!fOnline || fPendingCount == 0) {
            IOLockUnlock(fLock);
            return;
        }
        UInt32 n = fPendingLen[fPendingHead];
        fPendingHead = (fPendingHead + 1) % kPending;
        fPendingCount--;
        IOLockUnlock(fLock);

        UInt32 want = n < 64 ? 64 : (n > kBulkInSize ? kBulkInSize : n);
        IOByteCount got = 0;
        fBulkMem->setLength(kBulkInSize);
        IOReturn r = fBulkIn->Read(fBulkMem, kReadTimeoutMs, kReadTimeoutMs, want, (IOUSBCompletion *)NULL, &got);
        if (r == kIOUSBPipeStalled)
            fBulkIn->ClearPipeStall(true);
        if (r != kIOReturnSuccess || got != n || n < 44 || n > PDCV_MAX_FRAME) {
            put(PDCV_ENTRY_DROPPED, NULL, 0);
            continue;
        }
        put(PDCV_ENTRY_FRAME, fBulkMem->getBytesNoCopy(), n);
    }
}

// one entry for the client; with no client nothing is kept, the next one starts clean
void
PDControlVault::put(UInt32 kind, const void *data, UInt32 len)
{
    UInt8 small[sizeof(struct pdcv_entry) + 8];
    UInt8 *e = len > 8 ? fEntry : small;
    struct pdcv_entry h = { kind, len };

    // events come from the completion, frames from the bulk thread: each has its own staging
    memcpy(e, &h, sizeof(h));
    if (len)
        memcpy(e + sizeof(h), data, len);

    IOLockLock(fLock);
    if (fQueue == NULL || fClient == NULL || fOverflowed) {
        IOLockUnlock(fLock);
        return;
    }
    if (!fQueue->enqueueKeeping(e, sizeof(h) + len, sizeof(struct pdcv_entry))) {
        struct pdcv_entry mark = { PDCV_ENTRY_OVERFLOW, 0 };
        if (!fQueue->enqueue(&mark, sizeof(mark)))
            fQueue->wake();
        fOverflowed = true;
        IOLog("PDControlVault: the queue is full, the client has to start over\n");
    }
    IOLockUnlock(fLock);
}

// ---- for the user client ----

bool
PDControlVault::enter(void)
{
    IOLockLock(fLock);
    bool ok = fOnline;
    if (ok)
        fUsers++;
    IOLockUnlock(fLock);
    return ok;
}

void
PDControlVault::leave(void)
{
    IOLockLock(fLock);
    if (--fUsers == 0)
        IOLockWakeup(fLock, &fUsers, false);
    IOLockUnlock(fLock);
}

IOReturn
PDControlVault::openClient(PDControlVaultUserClient *client)
{
    PDControlVaultQueue *q = PDControlVaultQueue::withCapacity(kQueueSize);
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
        fOverflowed = false;
        q = NULL;
    }
    IOLockUnlock(fLock);
    OSSafeReleaseNULL(q);
    return r;
}

void
PDControlVault::closeClient(PDControlVaultUserClient *client)
{
    PDControlVaultQueue *q = NULL;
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
PDControlVault::queueMemory(void)
{
    IOLockLock(fLock);
    IOMemoryDescriptor *m = fQueue != NULL ? fQueue->getMemoryDescriptor() : NULL;
    IOLockUnlock(fLock);
    return m;
}

void
PDControlVault::setQueuePort(mach_port_t port)
{
    IOLockLock(fLock);
    if (fQueue != NULL)
        fQueue->setNotificationPort(port);
    IOLockUnlock(fLock);
}

IOReturn
PDControlVault::send(const UInt8 *b, UInt32 n)
{
    if (!pdcv_frame_allowed(b, n))
        return kIOReturnNotPermitted;
    IOLockLock(fWriteLock);
    memcpy(fTxMem->getBytesNoCopy(), b, n);
    fTxMem->setLength(n);
    IOReturn r = fBulkOut->Write(fTxMem, kWriteTimeoutMs, kWriteTimeoutMs, n);
    UInt16 packet = fBulkOut->GetEndpointDescriptor()->wMaxPacketSize & 0x7ff;
    if (r == kIOReturnSuccess && packet != 0 && n % packet == 0)
        r = fBulkOut->Write(fTxMem, kWriteTimeoutMs, kWriteTimeoutMs, (IOByteCount)0);
    if (r == kIOUSBPipeStalled)
        fBulkOut->ClearPipeStall(true);
    IOLockUnlock(fWriteLock);
    return r;
}

// ---- the user client ----

const IOExternalMethodDispatch PDControlVaultUserClient::sMethods[kPDCVMethodCount] = {
    { (IOExternalMethodAction)&PDControlVaultUserClient::sSend, 0, kIOUCVariableStructureSize, 0, 0 },
};

bool
PDControlVaultUserClient::initWithTask(task_t owningTask, void *securityID, UInt32 type)
{
    if (clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
        return false;
    OSObject *ent = copyClientEntitlement(owningTask, kPDControlVaultEntitlement);
    bool entitled = ent == kOSBooleanTrue;
    OSSafeReleaseNULL(ent);
    if (!entitled)
        return false;
    if (!IOUserClient::initWithTask(owningTask, securityID, type))
        return false;
    fBuf = (UInt8 *)IOMalloc(PDCV_MAX_FRAME);
    fBufLock = IOLockAlloc();
    return fBuf != NULL && fBufLock != NULL;
}

bool
PDControlVaultUserClient::start(IOService *provider)
{
    fOwner = OSDynamicCast(PDControlVault, provider);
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

void
PDControlVaultUserClient::close(void)
{
    IOLockLock(fBufLock);
    bool wasOpen = fOpen;
    mach_port_t port = fPort;
    fOpen = false;
    fPort = MACH_PORT_NULL;
    IOLockUnlock(fBufLock);
    if (wasOpen)
        fOwner->closeClient(this);
    if (port != MACH_PORT_NULL)
        releaseNotificationPort(port);
}

void
PDControlVaultUserClient::stop(IOService *provider)
{
    close();
    IOUserClient::stop(provider);
}

void
PDControlVaultUserClient::free(void)
{
    if (fBuf != NULL)
        IOFree(fBuf, PDCV_MAX_FRAME);
    if (fBufLock != NULL)
        IOLockFree(fBufLock);
    if (fPort != MACH_PORT_NULL)
        releaseNotificationPort(fPort);
    OSSafeReleaseNULL(fOwner);
    IOUserClient::free();
}

IOReturn
PDControlVaultUserClient::clientClose(void)
{
    close();
    terminate();
    return kIOReturnSuccess;
}

IOReturn
PDControlVaultUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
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
PDControlVaultUserClient::registerNotificationPort(mach_port_t port, UInt32 type, io_user_reference_t)
{
    if (type != 0)
        return kIOReturnBadArgument;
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
PDControlVaultUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
    IOExternalMethodDispatch *, OSObject *, void *)
{
    if (selector >= kPDCVMethodCount)
        return kIOReturnBadArgument;
    if (!fOwner->enter())
        return kIOReturnOffline;
    IOLockLock(fBufLock);
    IOReturn r = fOpen ? IOUserClient::externalMethod(selector, args,
        (IOExternalMethodDispatch *)&sMethods[selector], this, NULL) : kIOReturnNotOpen;
    IOLockUnlock(fBufLock);
    fOwner->leave();
    return r;
}

IOReturn
PDControlVaultUserClient::sSend(PDControlVaultUserClient *self, void *, IOExternalMethodArguments *a)
{
    UInt32 n;

    if (a->structureInputDescriptor != NULL) {
        IOByteCount len = a->structureInputDescriptor->getLength();
        if (len > PDCV_MAX_FRAME)
            return kIOReturnBadArgument;
        if (a->structureInputDescriptor->prepare() != kIOReturnSuccess)
            return kIOReturnVMError;
        IOByteCount got = a->structureInputDescriptor->readBytes(0, self->fBuf, len);
        a->structureInputDescriptor->complete();
        if (got != len)
            return kIOReturnVMError;
        n = (UInt32)len;
    } else {
        if (a->structureInputSize > PDCV_MAX_FRAME)
            return kIOReturnBadArgument;
        memcpy(self->fBuf, a->structureInput, a->structureInputSize);
        n = a->structureInputSize;
    }
    return self->fOwner->send(self->fBuf, n);
}
