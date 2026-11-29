// PDBluetoothHID.cpp - HID devices fed by the Bluetooth host stack in userland, through /dev/bthid
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "PDBluetoothHID.h"

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <libkern/copyio.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/proc.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <miscfs/devfs/devfs.h>

OSDefineMetaClassAndStructors(PDBluetoothHIDDevice, IOHIDDevice);
OSDefineMetaClassAndStructors(PDBluetoothHIDRoot, IOService);

// ---- one device ----

bool
PDBluetoothHIDDevice::initWith(PDBluetoothHIDRoot *root, UInt32 id, const struct pdbt_hid_create *c, OSData *descriptor)
{
    if (!IOHIDDevice::init(NULL))
        return false;
    fRoot = root;
    fId = id;
    fDescriptor = descriptor;
    fDescriptor->retain();
    fVendor = c->vendor;
    fProduct = c->product;
    fVersion = c->version;
    fVendorSource = c->vendor_source;
    fLocation = c->location;
    strlcpy(fName, c->name, sizeof(fName));
    strlcpy(fSerial, c->serial, sizeof(fSerial));
    return true;
}

void
PDBluetoothHIDDevice::free(void)
{
    OSSafeReleaseNULL(fDescriptor);
    IOHIDDevice::free();
}

bool
PDBluetoothHIDDevice::handleStart(IOService *provider)
{
    if (!IOHIDDevice::handleStart(provider))
        return false;
    // IOHIDEventDriver personalities only match transports that publish this
    setProperty("HIDDefaultBehavior", kOSBooleanTrue);
    return true;
}

IOReturn
PDBluetoothHIDDevice::newReportDescriptor(IOMemoryDescriptor **descriptor) const
{
    IOBufferMemoryDescriptor *md = IOBufferMemoryDescriptor::withBytes(fDescriptor->getBytesNoCopy(),
        fDescriptor->getLength(), kIODirectionNone);

    if (md == NULL)
        return kIOReturnNoMemory;
    *descriptor = md;
    return kIOReturnSuccess;
}

OSString *
PDBluetoothHIDDevice::newTransportString(void) const
{
    return OSString::withCString("Bluetooth Low Energy");
}

OSString *
PDBluetoothHIDDevice::newProductString(void) const
{
    return fName[0] ? OSString::withCString(fName) : NULL;
}

OSString *
PDBluetoothHIDDevice::newSerialNumberString(void) const
{
    return fSerial[0] ? OSString::withCString(fSerial) : NULL;
}

OSNumber *
PDBluetoothHIDDevice::newVendorIDNumber(void) const
{
    return OSNumber::withNumber(fVendor, 32);
}

OSNumber *
PDBluetoothHIDDevice::newVendorIDSourceNumber(void) const
{
    return OSNumber::withNumber(fVendorSource, 32);
}

OSNumber *
PDBluetoothHIDDevice::newProductIDNumber(void) const
{
    return OSNumber::withNumber(fProduct, 32);
}

OSNumber *
PDBluetoothHIDDevice::newVersionNumber(void) const
{
    return OSNumber::withNumber(fVersion, 32);
}

OSNumber *
PDBluetoothHIDDevice::newLocationIDNumber(void) const
{
    return OSNumber::withNumber(fLocation, 32);
}

IOReturn
PDBluetoothHIDDevice::getReport(IOMemoryDescriptor *, IOHIDReportType, IOOptionBits)
{
    return kIOReturnUnsupported;
}

// output and feature reports go to the host stack; the low byte of options is the report id
IOReturn
PDBluetoothHIDDevice::setReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options)
{
    UInt8 buf[PDBT_HID_MAX_REPORT];
    IOByteCount n = report->getLength();

    if (reportType != kIOHIDReportTypeOutput && reportType != kIOHIDReportTypeFeature)
        return kIOReturnUnsupported;
    if (n > sizeof(buf))
        return kIOReturnNoSpace;
    if (report->readBytes(0, buf, n) != n)
        return kIOReturnUnderrun;
    fRoot->queueOutput(fId, (UInt8)reportType, (UInt8)(options & 0xff), buf, (UInt32)n);
    return kIOReturnSuccess;
}

// ---- /dev/bthid ----

static PDBluetoothHIDRoot *sRoot;
static int sMajor = -1;

static int
hidOpen(dev_t, int, int, struct proc *)
{
    return sRoot ? sRoot->devOpen() : ENXIO;
}

static int
hidClose(dev_t, int, int, struct proc *)
{
    return sRoot ? sRoot->devClose() : 0;
}

static int
hidRead(dev_t, struct uio *uio, int flags)
{
    return sRoot ? sRoot->devRead(uio, flags) : ENXIO;
}

static int
hidIoctl(dev_t, u_long cmd, caddr_t data, int, struct proc *)
{
    return sRoot ? sRoot->devIoctl(cmd, data) : ENXIO;
}

static int
hidSelect(dev_t, int which, void *wql, struct proc *p)
{
    return sRoot ? sRoot->devSelect(which, wql, p) : 1;
}

static struct cdevsw sDevsw = {
    .d_open = hidOpen,
    .d_close = hidClose,
    .d_read = hidRead,
    .d_write = eno_rdwrt,
    .d_ioctl = hidIoctl,
    .d_stop = eno_stop,
    .d_reset = eno_reset,
    .d_ttys = NULL,
    .d_select = hidSelect,
    .d_mmap = eno_mmap,
    .d_strategy = eno_strat,
    .d_reserved_1 = eno_getc,
    .d_reserved_2 = eno_putc,
    .d_type = 0,
};

bool
PDBluetoothHIDRoot::start(IOService *provider)
{
    if (sRoot != NULL || !IOService::start(provider))
        return false;
    fLock = IOLockAlloc();
    fOut = (UInt8 *)IOMalloc(kOutputQueue);
    if (fLock == NULL || fOut == NULL)
        return false;
    if (sMajor < 0 && (sMajor = cdevsw_add(-1, &sDevsw)) < 0) {
        IOLog("PDBluetoothHID: no character device major\n");
        return false;
    }
    sRoot = this;
    fNode = devfs_make_node(makedev(sMajor, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0600, "bthid");
    registerService();
    return true;
}

void
PDBluetoothHIDRoot::stop(IOService *provider)
{
    if (fNode != NULL) {
        devfs_remove(fNode);
        fNode = NULL;
    }
    if (sRoot == this)
        sRoot = NULL;
    for (UInt32 i = 0; i < PDBT_HID_MAX_DEVICES; i++)
        destroy(i);
    IOService::stop(provider);
}

void
PDBluetoothHIDRoot::free(void)
{
    if (fOut != NULL)
        IOFree(fOut, kOutputQueue);
    if (fLock != NULL)
        IOLockFree(fLock);
    IOService::free();
}

int
PDBluetoothHIDRoot::devOpen(void)
{
    IOLockLock(fLock);
    int e = fOpen ? EBUSY : 0;
    if (e == 0) {
        fOpen = true;
        fOutUsed = 0;
    }
    IOLockUnlock(fLock);
    return e;
}

// the host stack went away, and its devices with it
int
PDBluetoothHIDRoot::devClose(void)
{
    for (UInt32 i = 0; i < PDBT_HID_MAX_DEVICES; i++)
        destroy(i);
    IOLockLock(fLock);
    fOpen = false;
    fOutUsed = 0;
    // d_close runs on the last close, so normally no read waits; one that does must not sleep on
    IOLockWakeup(fLock, &fOutUsed, false);
    IOLockUnlock(fLock);
    selwakeup(&fReadSel);
    return 0;
}

void
PDBluetoothHIDRoot::queueOutput(UInt32 id, UInt8 type, UInt8 reportId, const void *bytes, UInt32 len)
{
    struct pdbt_hid_output h = { id, type, reportId, (uint16_t)len };

    IOLockLock(fLock);
    if (fOpen && fOutUsed + sizeof(h) + len <= kOutputQueue) {
        memcpy(fOut + fOutUsed, &h, sizeof(h));
        memcpy(fOut + fOutUsed + sizeof(h), bytes, len);
        fOutUsed += sizeof(h) + len;
        IOLockWakeup(fLock, &fOutUsed, false);
        selwakeup(&fReadSel);
    }
    IOLockUnlock(fLock);
}

// one output record per read
int
PDBluetoothHIDRoot::devRead(struct uio *uio, int flags)
{
    int e = 0;

    IOLockLock(fLock);
    while (fOpen && fOutUsed == 0) {
        if (flags & IO_NDELAY) {
            IOLockUnlock(fLock);
            return EWOULDBLOCK;
        }
        if (IOLockSleep(fLock, &fOutUsed, THREAD_INTERRUPTIBLE) == THREAD_INTERRUPTED) {
            IOLockUnlock(fLock);
            return EINTR;
        }
    }
    UInt8 rec[sizeof(struct pdbt_hid_output) + PDBT_HID_MAX_REPORT];
    UInt32 n = 0;
    if (fOutUsed > 0) {
        struct pdbt_hid_output h;
        memcpy(&h, fOut, sizeof(h));
        n = sizeof(h) + h.length;
        memcpy(rec, fOut, n);
        memmove(fOut, fOut + n, fOutUsed - n);
        fOutUsed -= n;
    }
    IOLockUnlock(fLock);
    // a fault on the user's buffer may sleep: not with fLock, which setReport takes
    if (n > 0)
        e = uiomove((const char *)rec, (int)(n < uio_resid(uio) ? n : uio_resid(uio)), uio);
    return e;
}

int
PDBluetoothHIDRoot::devSelect(int which, void *wql, struct proc *p)
{
    if (which != FREAD)
        return 1;
    IOLockLock(fLock);
    bool ready = fOutUsed > 0;
    if (!ready)
        selrecord(p, &fReadSel, wql);
    IOLockUnlock(fLock);
    return ready ? 1 : 0;
}

int
PDBluetoothHIDRoot::create(struct pdbt_hid_create *c)
{
    UInt32 id = PDBT_HID_MAX_DEVICES;

    if (c->descriptor_len == 0 || c->descriptor_len > PDBT_HID_MAX_DESCRIPTOR)
        return EINVAL;
    c->name[sizeof(c->name) - 1] = 0;
    c->serial[sizeof(c->serial) - 1] = 0;
    // each create its own copy: two threads of the one open may create at once
    void *buf = IOMalloc(c->descriptor_len);
    if (buf == NULL)
        return ENOMEM;
    int e = copyin((user_addr_t)c->descriptor, buf, c->descriptor_len);
    OSData *d = e == 0 ? OSData::withBytes(buf, c->descriptor_len) : NULL;
    IOFree(buf, c->descriptor_len);
    if (e != 0)
        return e;
    if (d == NULL)
        return ENOMEM;

    IOLockLock(fLock);
    for (UInt32 i = 0; i < PDBT_HID_MAX_DEVICES; i++) {
        if (fDevices[i] == NULL && !fReserved[i]) {
            id = i;
            fReserved[i] = true;
            break;
        }
    }
    IOLockUnlock(fLock);
    if (id == PDBT_HID_MAX_DEVICES) {
        d->release();
        return ENOSPC;
    }

    PDBluetoothHIDDevice *dev = OSTypeAlloc(PDBluetoothHIDDevice);
    e = 0;
    if (dev == NULL || !dev->initWith(this, id, c, d)) {
        OSSafeReleaseNULL(dev);
        e = ENOMEM;
    } else if (!dev->attach(this)) {
        OSSafeReleaseNULL(dev);
        e = EIO;
    } else if (!dev->start(this)) {
        dev->detach(this);
        OSSafeReleaseNULL(dev);
        e = EIO;
    }
    d->release();
    IOLockLock(fLock);
    fReserved[id] = false;
    fDevices[id] = dev;
    IOLockUnlock(fLock);
    if (e != 0)
        return e;
    c->id = id;
    IOLog("PDBluetoothHID: %s (%04x:%04x) as device %u\n", c->name, c->vendor, c->product, id);
    return 0;
}

int
PDBluetoothHIDRoot::input(const struct pdbt_hid_input *in)
{
    if (in->id >= PDBT_HID_MAX_DEVICES || in->length == 0 || in->length > PDBT_HID_MAX_REPORT)
        return EINVAL;
    IOLockLock(fLock);
    PDBluetoothHIDDevice *dev = fDevices[in->id];
    if (dev != NULL)
        dev->retain();
    IOLockUnlock(fLock);
    if (dev == NULL)
        return ENOENT;

    int e = 0;
    IOBufferMemoryDescriptor *md = IOBufferMemoryDescriptor::withCapacity(in->length, kIODirectionNone);
    if (md == NULL)
        e = ENOMEM;
    else if ((e = copyin((user_addr_t)in->data, md->getBytesNoCopy(), in->length)) == 0) {
        md->setLength(in->length);
        dev->handleReport(md, kIOHIDReportTypeInput);
    }
    OSSafeReleaseNULL(md);
    dev->release();
    return e;
}

void
PDBluetoothHIDRoot::destroy(UInt32 id)
{
    if (id >= PDBT_HID_MAX_DEVICES)
        return;
    IOLockLock(fLock);
    PDBluetoothHIDDevice *dev = fDevices[id];
    fDevices[id] = NULL;
    IOLockUnlock(fLock);
    if (dev != NULL) {
        dev->terminate();
        dev->release();
    }
}

int
PDBluetoothHIDRoot::devIoctl(u_long cmd, caddr_t data)
{
    switch (cmd) {
    case PDBT_HID_CREATE:
        return create((struct pdbt_hid_create *)data);
    case PDBT_HID_INPUT:
        return input((const struct pdbt_hid_input *)data);
    case PDBT_HID_DESTROY:
        destroy(*(uint32_t *)data);
        return 0;
    default:
        return ENOTTY;
    }
}
