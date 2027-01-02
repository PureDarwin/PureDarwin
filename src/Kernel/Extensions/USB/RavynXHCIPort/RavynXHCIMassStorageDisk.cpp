/*
 * RavynXHCIMassStorageDisk: IOBlockStorageDevice nub for USB Mass Storage
 * (bulk-only transport / SCSI) devices behind RavynXHCIPort.
 *
 * Copyright (C) 2026 ravynOS Project. All rights reserved.
 * Copyright (c) 2026 The PureDarwin Project. Written for PureDarwin
 * from the structure of ravynOS's RavynAHCIPort, and contributed to ravynOS.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/storage/IOStorage.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOKitKeys.h>
#include "RavynXHCIMassStorageDisk.h"

#define super IOBlockStorageDevice
OSDefineMetaClassAndStructors(RavynXHCIMassStorageDisk, IOBlockStorageDevice);

#define kMaxTransferBytes     (512U * 1024U)
// after this many reads the oldest write gets its turn
#define kMaxReadsAhead        8

// SCSI opcodes we need
#define SCSI_TEST_UNIT_READY  0x00
#define SCSI_REQUEST_SENSE    0x03
#define SCSI_INQUIRY          0x12
#define SCSI_START_STOP_UNIT  0x1B
#define SCSI_READ_CAPACITY10  0x25
#define SCSI_MODE_SENSE6      0x1A
#define SCSI_MODE_SENSE10     0x5A
#define SCSI_READ10           0x28
#define SCSI_WRITE10          0x2A
#define SCSI_SYNC_CACHE10     0x35

bool
RavynXHCIMassStorageDisk::initWithPort(RavynXHCIPort *parent, UInt32 mscIndex)
{
    if (!parent) return false;
    if (!init(NULL)) return false;
    fParent = parent;
    fMscIndex = mscIndex;
    fSlotId = parent->fMSC[mscIndex].slotId;
    fCapacityBlocks = 0;
    fWriteProtected = false;
    fBlockSize = 512;
    strlcpy(fVendorStr, "USB", sizeof(fVendorStr));
    strlcpy(fProductStr, "Mass Storage", sizeof(fProductStr));
    strlcpy(fRevisionStr, "0000", sizeof(fRevisionStr));

    setProperty(kIOBlockStorageDeviceTypeKey, kIOBlockStorageDeviceTypeGeneric);
    // the largest transfer one TD takes when the client's pages are all separate
    setProperty(kIOMaximumByteCountReadKey, (UInt64)kMaxTransferBytes, 64);
    setProperty(kIOMaximumByteCountWriteKey, (UInt64)kMaxTransferBytes, 64);
    char loc[8];
    snprintf(loc, sizeof(loc), "%u", mscIndex);
    setLocation(loc);
    char buf[32];
    snprintf(buf, sizeof(buf) - 1, "usbdisk%u", mscIndex);
    setName(buf);

    if (!scsiInquiry())
        XHCI_Log("usbdisk%u: INQUIRY failed (continuing)", mscIndex);
    // a fresh device reports unit attention (power on, reset) to the first command
    // that isn't INQUIRY. REQUEST SENSE clears it
    if (!waitUnitReady())
        XHCI_Log("usbdisk%u: not ready (continuing)", mscIndex);
    if (!scsiReadCapacity10()) {
        scsiRequestSense(NULL, NULL, NULL);
        if (!scsiReadCapacity10())
            XHCI_Log("usbdisk%u: READ CAPACITY(10) failed", mscIndex);
    }

    if (!scsiModeSenseWP(&fWriteProtected))
        XHCI_Log("usbdisk%u: MODE SENSE failed, taking it as writable", mscIndex);

    // IOBlockStorageDriver splits larger requests, so each fits the port's reusable bot buffer
    UInt64 maxBlocks = maxTransferBlocks();
    setProperty(kIOMaximumBlockCountReadKey, maxBlocks, 64);
    setProperty(kIOMaximumBlockCountWriteKey, maxBlocks, 64);

    XHCI_Log("usbdisk%u init slot=%u vendor=%s product=%s blocks=%llu blksz=%u maxblocks=%llu%s",
            mscIndex, fSlotId, fVendorStr, fProductStr, fCapacityBlocks, fBlockSize, maxBlocks,
            fWriteProtected ? " write-protected" : "");
    parent->logBOTState("usbdisk init");
    return true;
}

bool
RavynXHCIMassStorageDisk::start(IOService *provider)
{
    if (!fQueueLock) fQueueLock = IOLockAlloc();
    if (!fQueueLock) return false;
    fQueueHead = fQueueTail = NULL;
    fReadsAhead = 0;
    fStopping = false;
    fThreads = 0;
    bzero(fActive, sizeof(fActive));
    UInt32 depth = fParent ? fParent->diskDepth(fSlotId) : 1;
    for (UInt32 i = 0; i < depth && i < 32; i++) {
        thread_t t;
        IOLockLock(fQueueLock);
        fThreads++;
        IOLockUnlock(fQueueLock);
        if (kernel_thread_start((thread_continue_t)&RavynXHCIMassStorageDisk::ioThread, this, &t) != KERN_SUCCESS) {
            IOLockLock(fQueueLock);
            fThreads--;
            IOLockUnlock(fQueueLock);
            break;
        }
        thread_deallocate(t);
    }
    if (!fThreads) return false;
    if (!super::start(provider)) {
        stopQueue();
        return false;
    }
    return true;
}

// the thread finishes the queue, with errors once stopping, and exits
void
RavynXHCIMassStorageDisk::stopQueue()
{
    if (!fQueueLock) return;
    IOLockLock(fQueueLock);
    fStopping = true;
    IOLockWakeup(fQueueLock, &fQueueHead, false);
    while (fThreads)
        IOLockSleep(fQueueLock, &fThreads, THREAD_UNINT);
    IOLockUnlock(fQueueLock);
}

void
RavynXHCIMassStorageDisk::stop(IOService *provider)
{
    stopQueue();
    super::stop(provider);
}

void
RavynXHCIMassStorageDisk::free()
{
    fParent = NULL;
    if (fQueueLock) { IOLockFree(fQueueLock); fQueueLock = NULL; }
    super::free();
}

void
RavynXHCIMassStorageDisk::ioThread(void *arg, wait_result_t wr)
{
    ((RavynXHCIMassStorageDisk *)arg)->ioLoop();
    thread_terminate(current_thread());
}

// the next request, called with the queue locked and not empty. A stick takes about 10 ms for a small write and one
// command at a time, so in plain order a program waited seconds for each page it read behind a flood of writes.
// The first read goes ahead of the writes before it, unless it reads what one of them is about to write
RavynXHCIMassStorageDisk::Request *
RavynXHCIMassStorageDisk::takeRequest()
{
    Request *prev = NULL, *r = fQueueHead;

    if (fReadsAhead < kMaxReadsAhead) {
        while (r && (r->buffer->getDirection() & kIODirectionOut)) {
            prev = r;
            r = r->next;
        }
        for (Request *w = fQueueHead; r && w != r; w = w->next) {
            if (r->block < w->block + w->nblks && w->block < r->block + r->nblks)
                r = NULL;
        }
    }
    if (!r || r == fQueueHead) {
        r = fQueueHead;
        prev = NULL;
        fReadsAhead = 0;
    } else {
        fReadsAhead++;
    }
    // a later read may not wait behind a running write that the head does not touch
    if (r != fQueueHead && conflictsWithActive(r)) {
        r = fQueueHead;
        prev = NULL;
    }
    if (conflictsWithActive(r)) return NULL;
    if (prev) prev->next = r->next;
    else fQueueHead = r->next;
    if (fQueueTail == r) fQueueTail = prev;
    return r;
}

// whether r touches blocks a running request touches and one of the two writes them
bool
RavynXHCIMassStorageDisk::conflictsWithActive(const Request *r) const
{
    bool write = (r->buffer->getDirection() & kIODirectionOut) != 0;
    for (int i = 0; i < 32; i++) {
        const Request *a = fActive[i];
        if (a && r->block < a->block + a->nblks && a->block < r->block + r->nblks &&
            (write || (a->buffer->getDirection() & kIODirectionOut)))
            return true;
    }
    return false;
}

void
RavynXHCIMassStorageDisk::ioLoop()
{
    IOLockLock(fQueueLock);
    for (;;) {
        Request *r = fQueueHead;
        if (!r) {
            if (fStopping) break;
            IOLockSleep(fQueueLock, &fQueueHead, THREAD_UNINT);
            continue;
        }
        r = takeRequest();
        if (!r) {
            // it has to wait for a running one to finish
            IOLockSleep(fQueueLock, &fQueueHead, THREAD_UNINT);
            continue;
        }
        int slot = 0;
        while (slot < 31 && fActive[slot]) slot++;
        fActive[slot] = r;
        bool stopping = fStopping;
        IOLockUnlock(fQueueLock);
        if (stopping) IOStorage::complete(&r->completion, kIOReturnNoDevice, 0);
        else runRequest(r);
        IOLockLock(fQueueLock);
        fActive[slot] = NULL;
        IOFree(r, sizeof(*r));
        // whoever waits for these blocks can go now
        if (fQueueHead) IOLockWakeup(fQueueLock, &fQueueHead, false);
    }
    fThreads--;
    IOLockWakeup(fQueueLock, &fThreads, false);
    IOLockUnlock(fQueueLock);
}

// MODE SENSE header only, the write-protect bit is bit 7 of the device-specific parameter.
// Some devices only take the 10-byte form
bool
RavynXHCIMassStorageDisk::scsiModeSenseWP(bool *wp)
{
    IOBufferMemoryDescriptor *buf = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionInOut, 8);
    if (!buf) return false;
    const UInt8 *data = (const UInt8 *)buf->getBytesNoCopy();

    bzero(buf->getBytesNoCopy(), 8);
    UInt8 cdb6[6] = { SCSI_MODE_SENSE6, 0, 0x3F, 0, 4, 0 };
    bool ok = (fParent->botTransfer(fSlotId, cdb6, sizeof(cdb6), 4, true, buf, 0) == kIOReturnSuccess);
    if (ok) {
        *wp = (data[2] & 0x80) != 0;
    } else {
        bzero(buf->getBytesNoCopy(), 8);
        UInt8 cdb10[10] = { SCSI_MODE_SENSE10, 0, 0x3F, 0, 0, 0, 0, 0, 8, 0 };
        ok = (fParent->botTransfer(fSlotId, cdb10, sizeof(cdb10), 8, true, buf, 0) == kIOReturnSuccess);
        if (ok) *wp = (data[3] & 0x80) != 0;
    }
    buf->release();
    return ok;
}

bool
RavynXHCIMassStorageDisk::scsiInquiry()
{
    UInt8 cdb[6] = { SCSI_INQUIRY, 0, 0, 0, 36, 0 };
    IOBufferMemoryDescriptor *buf = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionInOut, 36);
    if (!buf) return false;
    bzero(buf->getBytesNoCopy(), 36);

    IOReturn ret = fParent->botTransfer(fSlotId, cdb, sizeof(cdb), 36, true, buf, 0, true);
    bool ok = (ret == kIOReturnSuccess);
    if (ok) {
        const UInt8 *data = (const UInt8 *)buf->getBytesNoCopy();
        char vendor[9]; bcopy(data + 8, vendor, 8); vendor[8] = 0;
        char product[17]; bcopy(data + 16, product, 16); product[16] = 0;
        // trim trailing spaces SCSI pads with
        for (int i = 7; i >= 0 && vendor[i] == ' '; i--) vendor[i] = 0;
        for (int i = 15; i >= 0 && product[i] == ' '; i--) product[i] = 0;
        if (vendor[0]) strlcpy(fVendorStr, vendor, sizeof(fVendorStr));
        if (product[0]) strlcpy(fProductStr, product, sizeof(fProductStr));
    }
    buf->release();
    return ok;
}

bool
RavynXHCIMassStorageDisk::scsiTestUnitReady()
{
    UInt8 cdb[6] = { SCSI_TEST_UNIT_READY, 0, 0, 0, 0, 0 };
    return fParent->botTransfer(fSlotId, cdb, sizeof(cdb), 0, false, NULL, 0) == kIOReturnSuccess;
}

// fixed-format sense. key in byte 2, asc/ascq in bytes 12-13
bool
RavynXHCIMassStorageDisk::scsiRequestSense(UInt8 *senseKey, UInt8 *asc, UInt8 *ascq)
{
    UInt8 cdb[6] = { SCSI_REQUEST_SENSE, 0, 0, 0, 18, 0 };
    IOBufferMemoryDescriptor *buf = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionInOut, 18);
    if (!buf) return false;
    bzero(buf->getBytesNoCopy(), 18);

    IOReturn ret = fParent->botTransfer(fSlotId, cdb, sizeof(cdb), 18, true, buf, 0);
    bool ok = (ret == kIOReturnSuccess);
    if (ok) {
        const UInt8 *d = (const UInt8 *)buf->getBytesNoCopy();
        if (senseKey) *senseKey = d[2] & 0x0f;
        if (asc) *asc = d[12];
        if (ascq) *ascq = d[13];
    }
    buf->release();
    return ok;
}

// a disk behind a USB bridge can need seconds after the port reset, an empty card reader is given up early
bool
RavynXHCIMassStorageDisk::waitUnitReady()
{
    const int kFastTries = 5;
    uint64_t deadline;
    int empty = 0;

    clock_interval_to_deadline(15, kSecondScale, &deadline);
    for (int i = 0; i == 0 || mach_absolute_time() < deadline; i++) {
        if (scsiTestUnitReady()) {
            if (i >= kFastTries)
                XHCI_Log("usbdisk%u: ready after %d tries", fMscIndex, i + 1);
            return true;
        }
        UInt8 key = 0, asc = 0, ascq = 0;
        if (scsiRequestSense(&key, &asc, &ascq)) {
            XHCI_Log("usbdisk%u: not ready, sense key=%x asc=%02x ascq=%02x",
                     fMscIndex, key, asc, ascq);
            if (asc == 0x3a && ++empty >= kFastTries)
                return false;
        }
        // some bridges only start their disk when told to
        if (i == kFastTries)
            scsiStartUnit();
        IOSleep(i < kFastTries ? 100 : 500);
    }
    return false;
}

bool
RavynXHCIMassStorageDisk::scsiStartUnit()
{
    UInt8 cdb[6] = { SCSI_START_STOP_UNIT, 0, 0, 0, 0x01, 0 };
    return fParent->botTransfer(fSlotId, cdb, sizeof(cdb), 0, false, NULL, 0) == kIOReturnSuccess;
}

bool
RavynXHCIMassStorageDisk::scsiReadCapacity10()
{
    UInt8 cdb[10];
    bzero(cdb, sizeof(cdb));
    cdb[0] = SCSI_READ_CAPACITY10;
    IOBufferMemoryDescriptor *buf = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionInOut, 8);
    if (!buf) return false;
    bzero(buf->getBytesNoCopy(), 8);

    IOReturn ret = fParent->botTransfer(fSlotId, cdb, sizeof(cdb), 8, true, buf, 0);
    bool ok = (ret == kIOReturnSuccess);
    if (ok) {
        const UInt8 *d = (const UInt8 *)buf->getBytesNoCopy();
        UInt32 lastLBA = ((UInt32)d[0] << 24) | ((UInt32)d[1] << 16) | ((UInt32)d[2] << 8) | d[3];
        UInt32 blkLen  = ((UInt32)d[4] << 24) | ((UInt32)d[5] << 16) | ((UInt32)d[6] << 8) | d[7];
        if (blkLen > 0) fBlockSize = blkLen;
        fCapacityBlocks = (UInt64)lastLBA + 1;
    }
    buf->release();
    return ok;
}

bool
RavynXHCIMassStorageDisk::scsiReadWrite10(UInt64 block, UInt32 nblks,
                                          IOMemoryDescriptor *buffer, UInt64 bufOff, bool write)
{
    if (!fParent) return false;
    UInt8 cdb[10];
    bzero(cdb, sizeof(cdb));
    cdb[0] = write ? SCSI_WRITE10 : SCSI_READ10;
    cdb[2] = (UInt8)(block >> 24);
    cdb[3] = (UInt8)(block >> 16);
    cdb[4] = (UInt8)(block >> 8);
    cdb[5] = (UInt8)(block);
    cdb[7] = (UInt8)(nblks >> 8);
    cdb[8] = (UInt8)(nblks);

    UInt32 dataLen = nblks * fBlockSize;
    // real hardware sometimes strands one BOT transfer, so retry the whole CBW/data/CSW a few times
    // before an I/O error, which keeps one flaky block from failing the root mount
    for (int attempt = 0; attempt < 4; attempt++) {
        IOReturn ret = fParent->botTransfer(fSlotId, cdb, sizeof(cdb), dataLen, !write, buffer, bufOff);
        if (ret == kIOReturnSuccess) return true;
        if (ret == kIOReturnNoDevice) return false;
        XHCI_Log("usbdisk%u BOT %s block=%llu nblks=%u attempt %d failed, retrying",
                fMscIndex, write ? "write" : "read", block, nblks, attempt);
    }
    return false;
}

IOReturn
RavynXHCIMassStorageDisk::doAsyncReadWrite(IOMemoryDescriptor  * buffer,
                                           UInt64                block,
                                           UInt64                nblks,
                                           IOStorageAttributes * attributes,
                                           IOStorageCompletion * completion)
{
    // once complete() has run, return kIOReturnSuccess: an error makes the caller touch its freed
    // completion context (CR2=0x28 panic in IOGUIDPartitionScheme::scan)
    if (!fParent || nblks == 0 || !buffer) {
        IOStorage::complete(completion, kIOReturnBadArgument, 0);
        return kIOReturnSuccess;
    }

    if (fCapacityBlocks == 0 || block >= fCapacityBlocks || nblks > (fCapacityBlocks - block)) {
        XHCI_Log("usbdisk%u rejecting I/O block=%llu nblks=%llu max=%llu",
                fMscIndex, block, nblks, fCapacityBlocks);
        IOStorage::complete(completion, kIOReturnBadArgument, 0);
        return kIOReturnSuccess;
    }

    Request *r = (Request *)IOMalloc(sizeof(Request));
    if (!r) {
        IOStorage::complete(completion, kIOReturnNoMemory, 0);
        return kIOReturnSuccess;
    }
    r->next = NULL;
    r->buffer = buffer;
    r->block = block;
    r->nblks = nblks;
    r->completion = *completion;
    IOLockLock(fQueueLock);
    if (fStopping || !fThreads) {
        IOLockUnlock(fQueueLock);
        IOFree(r, sizeof(*r));
        IOStorage::complete(completion, kIOReturnNoDevice, 0);
        return kIOReturnSuccess;
    }
    if (fQueueTail) fQueueTail->next = r;
    else fQueueHead = r;
    fQueueTail = r;
    IOLockWakeup(fQueueLock, &fQueueHead, true);
    IOLockUnlock(fQueueLock);
    return kIOReturnSuccess;
}

// runs on the disk thread: the CBW, data and CSW exchanges, then the completion
void
RavynXHCIMassStorageDisk::runRequest(Request *r)
{
    IOMemoryDescriptor *buffer = r->buffer;
    UInt64 block = r->block, nblks = r->nblks;
    IOStorageCompletion *completion = &r->completion;

    IOReturn ioret = buffer->prepare();
    if (ioret != kIOReturnSuccess) {
        IOStorage::complete(completion, ioret, 0);
        return;
    }

    const bool isWrite = ((buffer->getDirection() & kIODirectionOut) != 0);
    UInt64 totBytes = nblks * (UInt64)fBlockSize;

    // READ(10) and WRITE(10) carry a 16-bit block count (sbc-3 5.11)
    const UInt64 maxBlocks = maxTransferBlocks();
    bool ok = true;
    for (UInt64 done = 0; ok && done < nblks; ) {
        UInt64 n = nblks - done;
        if (n > maxBlocks) n = maxBlocks;
        ok = scsiReadWrite10(block + done, (UInt32)n, buffer, done * fBlockSize, isWrite);
        done += n;
    }
    buffer->complete();

    IOReturn ret = ok ? kIOReturnSuccess : kIOReturnIOError;
    IOStorage::complete(completion, ret, ok ? totBytes : 0);
}

UInt64
RavynXHCIMassStorageDisk::maxTransferBlocks() const
{
    UInt64 n = RavynXHCIPort::kBOTMaxTransferBytes / (fBlockSize ? fBlockSize : 512);
    if (n > 0xffff) n = 0xffff;
    return n ? n : 1;
}

IOReturn
RavynXHCIMassStorageDisk::doSynchronize(UInt64 block, UInt64 nblks,
                                        IOStorageSynchronizeOptions options)
{
    // SYNCHRONIZE CACHE(10) over the whole medium (sbc-3 5.22). A stick without a write cache may
    // reject it, which the caller need not see
    if (!fParent) return kIOReturnNoDevice;
    UInt8 cdb[10] = { SCSI_SYNC_CACHE10, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    IOReturn ret = fParent->botTransfer(fSlotId, cdb, sizeof(cdb), 0, false, NULL, 0);
    if (ret == kIOReturnNoDevice) return ret;
    if (ret != kIOReturnSuccess && !fSyncCacheWarned) {
        fSyncCacheWarned = true;
        XHCI_Log("usbdisk%u SYNCHRONIZE CACHE failed (0x%x), the device may not have a write cache", fMscIndex, ret);
    }
    return kIOReturnSuccess;
}

IOReturn
RavynXHCIMassStorageDisk::doEjectMedia(void) { return kIOReturnUnsupported; }

IOReturn
RavynXHCIMassStorageDisk::doFormatMedia(UInt64 byteCapacity) { return kIOReturnUnsupported; }

UInt32
RavynXHCIMassStorageDisk::doGetFormatCapacities(UInt64 *capacities, UInt32 capacitiesMaxCount) const
{
    if (capacities && capacitiesMaxCount >= 1)
        capacities[0] = fCapacityBlocks * (UInt64)fBlockSize;
    return 1;
}

char *RavynXHCIMassStorageDisk::getVendorString(void)               { return fVendorStr; }
char *RavynXHCIMassStorageDisk::getProductString(void)              { return fProductStr; }
char *RavynXHCIMassStorageDisk::getRevisionString(void)             { return fRevisionStr; }
char *RavynXHCIMassStorageDisk::getAdditionalDeviceInfoString(void) { return (char *)""; }

IOReturn
RavynXHCIMassStorageDisk::reportBlockSize(UInt64 *blockSize)
{
    *blockSize = fBlockSize;
    return kIOReturnSuccess;
}

IOReturn
RavynXHCIMassStorageDisk::reportEjectability(bool *isEjectable)
{
    *isEjectable = false;
    return kIOReturnSuccess;
}

IOReturn
RavynXHCIMassStorageDisk::reportMaxValidBlock(UInt64 *maxBlock)
{
    *maxBlock = fCapacityBlocks > 0 ? fCapacityBlocks - 1 : 0;
    return kIOReturnSuccess;
}

IOReturn
RavynXHCIMassStorageDisk::reportMediaState(bool *mediaPresent, bool *changedState)
{
    if (mediaPresent) *mediaPresent = (fParent != NULL && fCapacityBlocks > 0);
    if (changedState) *changedState = false;
    return kIOReturnSuccess;
}

IOReturn
RavynXHCIMassStorageDisk::reportRemovability(bool *isRemovable)
{
    *isRemovable = true;
    return kIOReturnSuccess;
}

IOReturn
RavynXHCIMassStorageDisk::reportWriteProtection(bool *isWriteProtected)
{
    // asked again when media arrives, so a changed switch is picked up
    bool wp;
    if (scsiModeSenseWP(&wp))
        fWriteProtected = wp;
    *isWriteProtected = fWriteProtected;
    return kIOReturnSuccess;
}
