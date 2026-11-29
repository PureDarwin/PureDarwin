// PDUSBBluetooth.cpp - HCI over USB, written from Bluetooth Core 5.4, Vol 4, Part B, after the way FreeBSD's ng_ubt drives it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "PDUSBBluetooth.h"

#include <IOKit/IOLib.h>
#include <libkern/OSAtomic.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/proc.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <miscfs/devfs/devfs.h>

#include <libkern/copyio.h>

OSDefineMetaClassAndStructors(PDUSBBluetoothConfig, IOService);
OSDefineMetaClassAndStructors(PDUSBBluetooth, IOService);

enum {
    kHCIRequestType = 0x20,     // class, host to device (Vol 4, Part B, 2.2.1)
    kTimeoutMs = 5000,
};

static inline UInt16
le16(const UInt8 *p)
{
    return (UInt16)(p[0] | (p[1] << 8));
}

bool
PDUSBBluetoothConfig::start(IOService *provider)
{
    IOUSBDevice *dev = OSDynamicCast(IOUSBDevice, provider);
    const IOUSBConfigurationDescriptor *cd;

    if (dev == NULL || !IOService::start(provider) || !dev->open(this))
        return false;
    cd = dev->GetFullConfigurationDescriptor(0);
    IOReturn r = cd ? dev->SetConfiguration(this, cd->bConfigurationValue, true) : kIOReturnNotFound;
    dev->close(this);
    if (r != kIOReturnSuccess)
        IOLog("PDUSBBluetooth: configuration failed: 0x%x\n", r);
    // stays out of the way of the interface driver
    return false;
}

// ---- the character device, one minor per controller ----

static PDUSBBluetooth *sUnits[PDUSBBluetooth::kMaxUnits];
static IOLock *sUnitsLock;
static int sMajor = -1;

static PDUSBBluetooth *
unitFor(dev_t dev)
{
    int m = minor(dev);
    PDUSBBluetooth *u = NULL;

    if (m < 0 || m >= PDUSBBluetooth::kMaxUnits || sUnitsLock == NULL)
        return NULL;
    IOLockLock(sUnitsLock);
    u = sUnits[m];
    if (u != NULL)
        u->retain();
    IOLockUnlock(sUnitsLock);
    return u;
}

static int
btOpen(dev_t dev, int flags, int devtype, struct proc *p)
{
    PDUSBBluetooth *u = unitFor(dev);
    int e = u ? u->devOpen() : ENXIO;

    OSSafeReleaseNULL(u);
    return e;
}

static int
btClose(dev_t dev, int flags, int devtype, struct proc *p)
{
    PDUSBBluetooth *u = unitFor(dev);
    int e = u ? u->devClose() : 0;

    OSSafeReleaseNULL(u);
    return e;
}

static int
btRead(dev_t dev, struct uio *uio, int flags)
{
    PDUSBBluetooth *u = unitFor(dev);
    int e = u ? u->devRead(uio, flags) : ENXIO;

    OSSafeReleaseNULL(u);
    return e;
}

static int
btWrite(dev_t dev, struct uio *uio, int flags)
{
    PDUSBBluetooth *u = unitFor(dev);
    int e = u ? u->devWrite(uio, flags) : ENXIO;

    OSSafeReleaseNULL(u);
    return e;
}

static int
btIoctl(dev_t dev, u_long cmd, caddr_t data, int fflag, struct proc *p)
{
    PDUSBBluetooth *u = unitFor(dev);
    int e = u ? u->devIoctl(cmd, data) : ENXIO;

    OSSafeReleaseNULL(u);
    return e;
}

static int
btSelect(dev_t dev, int which, void *wql, struct proc *p)
{
    PDUSBBluetooth *u = unitFor(dev);
    int e = u ? u->devSelect(which, wql, p) : 1;

    OSSafeReleaseNULL(u);
    return e;
}

static struct cdevsw sDevsw = {
    .d_open = btOpen,
    .d_close = btClose,
    .d_read = btRead,
    .d_write = btWrite,
    .d_ioctl = btIoctl,
    .d_stop = eno_stop,
    .d_reset = eno_reset,
    .d_ttys = NULL,
    .d_select = btSelect,
    .d_mmap = eno_mmap,
    .d_strategy = eno_strat,
    .d_reserved_1 = eno_getc,
    .d_reserved_2 = eno_putc,
    .d_type = 0,
};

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
    fMinor = -1;
    fInterface = OSDynamicCast(IOUSBInterface, provider);
    if (fInterface == NULL || !IOService::start(provider))
        return false;
    fDevice = fInterface->GetDevice();
    if (fDevice == NULL || !fInterface->open(this)) {
        IOLog("PDUSBBluetooth: cannot open the interface\n");
        return false;
    }
    if (!findPipes()) {
        IOLog("PDUSBBluetooth: the interface lacks its endpoints\n");
        goto fail;
    }

    if (sUnitsLock == NULL) {
        IOLock *l = IOLockAlloc();
        if (l == NULL)
            goto fail;
        if (!OSCompareAndSwapPtr(NULL, l, (void * volatile *)&sUnitsLock))
            IOLockFree(l);
    }
    fLock = IOLockAlloc();
    fWriteLock = IOLockAlloc();
    fReadLock = IOLockAlloc();
    fRing = (UInt8 *)IOMalloc(kQueueSize);
    fRxBuf = (UInt8 *)IOMalloc(PDBT_MAX_PACKET);
    fEvtStream.buf = (UInt8 *)IOMalloc(kEvtCap);
    fAclStream.buf = (UInt8 *)IOMalloc(PDBT_MAX_PACKET);
    fTxMem = IOBufferMemoryDescriptor::withCapacity(PDBT_MAX_PACKET, kIODirectionOut);
    if (fLock == NULL || fWriteLock == NULL || fReadLock == NULL || fRing == NULL || fRxBuf == NULL ||
        fEvtStream.buf == NULL ||
        fAclStream.buf == NULL || fTxMem == NULL)
        goto fail;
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
    fEvt.again = thread_call_allocate(&PDUSBBluetooth::resubmit, this);
    if (fEvt.mem == NULL || fEvt.again == NULL)
        goto fail;
    for (int i = 0; i < kAclInBuffers; i++) {
        Xfer *x = &fAcl[i];
        x->owner = this;
        x->pipe = fBulkIn;
        x->size = kAclInSize;
        x->mem = IOBufferMemoryDescriptor::withCapacity(kAclInSize, kIODirectionIn);
        x->again = thread_call_allocate(&PDUSBBluetooth::resubmit, this);
        if (x->mem == NULL || x->again == NULL)
            goto fail;
    }

    if (sMajor < 0 && (sMajor = cdevsw_add(-1, &sDevsw)) < 0) {
        IOLog("PDUSBBluetooth: no character device major\n");
        goto fail;
    }
    IOLockLock(sUnitsLock);
    for (int i = 0; i < kMaxUnits; i++) {
        if (sUnits[i] == NULL) {
            sUnits[i] = this;
            fMinor = i;
            break;
        }
    }
    IOLockUnlock(sUnitsLock);
    if (fMinor < 0) {
        IOLog("PDUSBBluetooth: too many controllers\n");
        goto fail;
    }

    fOnline = true;
    submit(&fEvt);
    for (int i = 0; i < kAclInBuffers; i++)
        submit(&fAcl[i]);
    fNode = devfs_make_node(makedev(sMajor, fMinor), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0600, "bthci%d", fMinor);
    {
        char name[16];
        snprintf(name, sizeof(name), "bthci%d", fMinor);
        setProperty("BSD Name", name);
    }
    IOLog("PDUSBBluetooth: %04x:%04x interface %u as /dev/bthci%d\n", fDevice->GetVendorID(),
        fDevice->GetProductID(), fInterface->GetInterfaceNumber(), fMinor);
    registerService();
    return true;

fail:
    stop(provider);
    return false;
}

void
PDUSBBluetooth::stop(IOService *provider)
{
    if (fLock != NULL) {
        IOLockLock(fLock);
        fOnline = false;
        IOLockWakeup(fLock, &fPackets, false);
        IOLockUnlock(fLock);
        selwakeup(&fReadSel);
    }
    if (fNode != NULL) {
        devfs_remove(fNode);
        fNode = NULL;
    }
    if (fMinor >= 0) {
        IOLockLock(sUnitsLock);
        sUnits[fMinor] = NULL;
        IOLockUnlock(sUnitsLock);
        fMinor = -1;
    }
    // offline, so nothing schedules another read (again() checks under fLock); a resubmit already
    // queued goes, one running finishes its Read() first, so the Abort below also ends that read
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
    // the aborted reads complete
    for (Xfer *x : all)
        for (int t = 0; x->busy && t < 100; t++)
            IOSleep(10);
    // the syscalls inside leave once they see the unit offline
    if (fLock != NULL) {
        IOLockLock(fLock);
        while (fUsers > 0)
            IOLockSleep(fLock, &fUsers, THREAD_UNINT);
        IOLockUnlock(fLock);
    }
    if (fInterface != NULL && fInterface->isOpen(this))
        fInterface->close(this);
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
    if (fRing != NULL)
        IOFree(fRing, kQueueSize);
    if (fEvtStream.buf != NULL)
        IOFree(fEvtStream.buf, kEvtCap);
    if (fAclStream.buf != NULL)
        IOFree(fAclStream.buf, PDBT_MAX_PACKET);
    if (fLock != NULL)
        IOLockFree(fLock);
    if (fWriteLock != NULL)
        IOLockFree(fWriteLock);
    if (fReadLock != NULL)
        IOLockFree(fReadLock);
    if (fRxBuf != NULL)
        IOFree(fRxBuf, PDBT_MAX_PACKET);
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

void
PDUSBBluetooth::submit(Xfer *x)
{
    if (!fOnline)
        return;
    x->completion.target = x;
    x->completion.action = &PDUSBBluetooth::readDone;
    x->completion.parameter = NULL;
    x->mem->setLength(x->size);
    x->busy = true;
    IOReturn r = x->pipe->Read(x->mem, 0, 0, x->size, &x->completion);
    if (r == kIOUSBTransactionTimeout) {
        // a host controller that polls an interrupt endpoint returns this when the device had
        // nothing to say within its poll: not an error, ask again at once
        x->busy = false;
        again(x, 0);
        return;
    }
    if (r != kIOReturnSuccess) {
        x->busy = false;
        if (!x->failing)
            IOLog("PDUSBBluetooth: read on endpoint 0x%02x: 0x%x, retrying\n",
                x->pipe->GetEndpointDescriptor()->bEndpointAddress, r);
        x->failing = true;
        again(x, 100);
        return;
    }
    x->failing = false;
}

void
PDUSBBluetooth::readDone(void *target, void *, IOReturn status, UInt32 remaining)
{
    Xfer *x = (Xfer *)target;
    PDUSBBluetooth *me = x->owner;

    if (!me->fOnline || status == kIOReturnAborted) {
        x->busy = false;
        return;
    }
    if (status == kIOReturnSuccess && remaining <= x->size) {
        UInt32 n = x->size - remaining;
        IOLockLock(me->fLock);
        me->feed(x == &me->fEvt ? &me->fEvtStream : &me->fAclStream,
            (const UInt8 *)x->mem->getBytesNoCopy(), n, n < x->size);
        IOLockUnlock(me->fLock);
    } else if (status == kIOUSBPipeStalled) {
        x->pipe->ClearPipeStall(true);
    }
    // a completion can run inside Read(), so the next read goes out from a thread, later after an error
    me->again(x, status == kIOReturnSuccess ? 0 : 10);
    x->busy = false;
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
            queuePacket(s->type, s->buf, s->len);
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

void
PDUSBBluetooth::ringPut(const UInt8 *p, UInt32 n)
{
    UInt32 first = kQueueSize - fTail;

    if (first > n)
        first = n;
    memcpy(fRing + fTail, p, first);
    memcpy(fRing, p + first, n - first);
    fTail = (fTail + n) % kQueueSize;
    fUsed += n;
}

void
PDUSBBluetooth::ringGet(UInt8 *p, UInt32 n)
{
    UInt32 first = kQueueSize - fHead;

    if (first > n)
        first = n;
    if (p != NULL) {
        memcpy(p, fRing + fHead, first);
        memcpy(p + first, fRing, n - first);
    }
    fHead = (fHead + n) % kQueueSize;
    fUsed -= n;
}

// queued as a 16 bit length, the indicator, the packet; called with fLock held
void
PDUSBBluetooth::queuePacket(UInt8 type, const UInt8 *p, UInt32 n)
{
    UInt8 hdr[3] = { (UInt8)((n + 1) & 0xff), (UInt8)((n + 1) >> 8), type };

    if (!fOpen)
        return;
    if (kQueueSize - fUsed < n + 3) {
        fDropped++;
        return;
    }
    ringPut(hdr, 3);
    ringPut(p, n);
    fPackets++;
    IOLockWakeup(fLock, &fPackets, false);
    selwakeup(&fReadSel);
}

// ---- the character device ----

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

int
PDUSBBluetooth::devOpen(void)
{
    if (!enter())
        return ENXIO;
    IOLockLock(fLock);
    int e = fOpen ? EBUSY : 0;
    if (e == 0) {
        fOpen = true;
        fHead = fTail = fUsed = fPackets = 0;
        fDropped = 0;
    }
    IOLockUnlock(fLock);
    leave();
    return e;
}

int
PDUSBBluetooth::devClose(void)
{
    IOLockLock(fLock);
    fOpen = false;
    fHead = fTail = fUsed = fPackets = 0;
    IOLockWakeup(fLock, &fPackets, false);
    IOLockUnlock(fLock);
    selwakeup(&fReadSel);
    return 0;
}

int
PDUSBBluetooth::devRead(struct uio *uio, int flags)
{
    UInt8 len[2];
    int e = 0;

    UInt32 n = 0;

    if (!enter())
        return ENXIO;
    IOLockLock(fReadLock);
    IOLockLock(fLock);
    while (fOnline && fOpen && fPackets == 0) {
        if (flags & IO_NDELAY) {
            e = EWOULDBLOCK;
            goto out;
        }
        if (IOLockSleep(fLock, &fPackets, THREAD_INTERRUPTIBLE) == THREAD_INTERRUPTED) {
            e = EINTR;
            goto out;
        }
    }
    if (!fOnline || !fOpen) {
        e = ENXIO;
        goto out;
    }
    ringGet(len, 2);
    n = le16(len);
    fPackets--;
    if (n > PDBT_MAX_PACKET) {      // never queued so; the ring would be corrupt
        fHead = fTail = fUsed = fPackets = 0;
        e = EIO;
        goto out;
    }
    ringGet(fRxBuf, n);
    IOLockUnlock(fLock);
    // a fault on the user's buffer may sleep: not with fLock, which the USB completions take
    e = uiomove((const char *)fRxBuf, (int)(n < uio_resid(uio) ? n : uio_resid(uio)), uio);
    IOLockUnlock(fReadLock);
    leave();
    return e;
out:
    IOLockUnlock(fLock);
    IOLockUnlock(fReadLock);
    leave();
    return e;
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
    if (r == kIOUSBPipeStalled)
        fBulkOut->ClearPipeStall(true);
    return r;
}

static int
errnoFor(IOReturn r)
{
    if (r == kIOReturnSuccess)
        return 0;
    if (r == kIOReturnNoDevice || r == kIOReturnNotResponding)
        return ENXIO;
    if (r == (IOReturn)kIOUSBTransactionTimeout || r == kIOReturnTimeout)
        return ETIMEDOUT;
    if (r == kIOReturnAborted)
        return EINTR;
    return EIO;
}

int
PDUSBBluetooth::devWrite(struct uio *uio, int flags)
{
    user_ssize_t n = uio_resid(uio);
    UInt8 type = 0;
    int e;

    if (n < 2 || n > PDBT_MAX_PACKET)
        return EINVAL;
    if (!enter())
        return ENXIO;
    IOLockLock(fWriteLock);
    UInt8 *b = (UInt8 *)fTxMem->getBytesNoCopy();
    if ((e = uiomove((char *)&type, 1, uio)) != 0 || (e = uiomove((char *)b, (int)(n - 1), uio)) != 0)
        goto out;
    n--;
    if (type == PDBT_H4_CMD && n >= 3 && n == 3 + b[2])
        e = errnoFor(control(kHCIRequestType, 0, 0, fInterface->GetInterfaceNumber(), b, (UInt16)n,
            kTimeoutMs, NULL));
    else if (type == PDBT_H4_ACL && n >= 4 && n == 4 + le16(b + 2))
        e = errnoFor(bulkOut(b, (UInt32)n, kTimeoutMs));
    else
        e = EINVAL;
out:
    IOLockUnlock(fWriteLock);
    leave();
    return e;
}

int
PDUSBBluetooth::devIoctl(u_long cmd, caddr_t data)
{
    int e = 0;

    if (!enter())
        return ENXIO;
    switch (cmd) {
    case PDBT_IOC_INFO: {
        struct pdbt_info *in = (struct pdbt_info *)data;
        bzero(in, sizeof(*in));
        in->vendor = fDevice->GetVendorID();
        in->product = fDevice->GetProductID();
        in->release = fDevice->GetDeviceRelease();
        in->interface = fInterface->GetInterfaceNumber();
        in->acl_out_max = fBulkOut->GetEndpointDescriptor()->wMaxPacketSize & 0x7ff;
        in->evt_max = (UInt16)fEvt.size;
        in->dropped = fDropped;
        break;
    }
    case PDBT_IOC_CTRL: {
        struct pdbt_ctrl *c = (struct pdbt_ctrl *)data;
        bool in = (c->bmRequestType & 0x80) != 0;
        if (c->wLength > PDBT_MAX_PACKET) {
            e = EINVAL;
            break;
        }
        IOLockLock(fWriteLock);
        void *b = fTxMem->getBytesNoCopy();
        if (!in && c->wLength > 0)
            e = copyin((user_addr_t)c->data, b, c->wLength);
        if (e == 0) {
            UInt32 done = 0;
            e = errnoFor(control(c->bmRequestType, c->bRequest, c->wValue, c->wIndex,
                c->wLength ? b : NULL, c->wLength, c->timeout_ms ? c->timeout_ms : kTimeoutMs, &done));
            if (done > c->wLength)
                done = c->wLength;
            c->actual = done;
            if (e == 0 && in && done > 0)
                e = copyout(b, (user_addr_t)c->data, done);
        }
        IOLockUnlock(fWriteLock);
        break;
    }
    case PDBT_IOC_BULK: {
        struct pdbt_bulk *bk = (struct pdbt_bulk *)data;
        if (bk->length == 0 || bk->length > PDBT_MAX_PACKET) {
            e = EINVAL;
            break;
        }
        IOLockLock(fWriteLock);
        void *b = fTxMem->getBytesNoCopy();
        e = copyin((user_addr_t)bk->data, b, bk->length);
        if (e == 0)
            e = errnoFor(bulkOut(b, bk->length, bk->timeout_ms ? bk->timeout_ms : kTimeoutMs));
        IOLockUnlock(fWriteLock);
        break;
    }
    case PDBT_IOC_FLUSH:
        IOLockLock(fLock);
        fHead = fTail = fUsed = fPackets = 0;
        IOLockUnlock(fLock);
        break;
    default:
        e = ENOTTY;
        break;
    }
    leave();
    return e;
}

int
PDUSBBluetooth::devSelect(int which, void *wql, struct proc *p)
{
    bool ready = true;

    if (which != FREAD)
        return 1;
    IOLockLock(fLock);
    ready = !fOnline || fPackets > 0;
    if (!ready)
        selrecord(p, &fReadSel, wql);
    IOLockUnlock(fLock);
    return ready ? 1 : 0;
}
