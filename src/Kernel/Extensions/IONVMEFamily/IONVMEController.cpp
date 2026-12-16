// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "IONVMEController.h"
#include "IONVMEDisk.h"

#include <IOKit/IOLib.h>
#include <IOKit/storage/IOStorage.h>
#include <pexpert/pexpert.h>

#define super IOService
OSDefineMetaClassAndStructors(IONVMEController, IOService);

enum {
    NVME_REG_CAP    = 0x0000,
    NVME_REG_VS     = 0x0008,
    NVME_REG_INTMS  = 0x000c,
    NVME_REG_CC     = 0x0014,
    NVME_REG_CSTS   = 0x001c,
    NVME_REG_AQA    = 0x0024,
    NVME_REG_ASQ    = 0x0028,
    NVME_REG_ACQ    = 0x0030,
    NVME_REG_DB     = 0x1000,
};

enum {
    NVME_CC_EN      = 1u << 0,
    NVME_CSTS_RDY   = 1u << 0,
    NVME_CSTS_CFS   = 1u << 1,
    NVME_ADMIN_IDENTIFY   = 0x06,
    NVME_ADMIN_CREATE_IOSQ = 0x01,
    NVME_ADMIN_CREATE_IOCQ = 0x05,
    NVME_IO_WRITE = 0x01,
    NVME_IO_READ  = 0x02,
    NVME_SC_SUCCESS = 0,
};

static bool gNVMEDebug;

// largest transfer per command, 256 data pages of 4 KiB in one PRP list page
enum { kNVMEMaxTransfer = 1024 * 1024 };

// a completion is first polled for about 100 us in 1 us steps, most commands finish within that,
// then once per ms so a slow command doesn't hold the cpu
enum { kNVMESpinPolls = 100 };

static inline void
pollPause(UInt32 iteration)
{
    if (iteration < kNVMESpinPolls)
        IODelay(1);
    else
        IOSleep(1);
}

static void
NVMELog(const char *fmt, ...)
{
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf) - 1, fmt, args);
    va_end(args);
    IOLog("IONVMEFamily: %s\n", buf);
}

static void
NVMEDebug(const char *fmt, ...)
{
    if (!gNVMEDebug) return;

    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf) - 1, fmt, args);
    va_end(args);
    IOLog("IONVMEFamily: %s\n", buf);
}

static bool
readMemoryBAR(IOPCIDevice *pci, UInt8 reg, UInt64 *outBase, UInt64 *outSize)
{
    if (!pci || !outBase || !outSize) return false;

    UInt16 savedCmd = pci->configRead16(kIOPCIConfigCommand);
    UInt32 savedLo = pci->configRead32(reg);
    UInt32 savedHi = 0;

    if (savedLo & 1) return false;
    bool is64 = ((savedLo & 0x6) == 0x4);
    if (is64) {
        if (reg > kIOPCIConfigBaseAddress4) return false;
        savedHi = pci->configRead32(reg + 4);
    }

    pci->configWrite16(kIOPCIConfigCommand, savedCmd & ~(UInt16)0x3);
    pci->configWrite32(reg, 0xffffffffU);
    if (is64) pci->configWrite32(reg + 4, 0xffffffffU);

    UInt32 maskLo = pci->configRead32(reg);
    UInt32 maskHi = is64 ? pci->configRead32(reg + 4) : 0xffffffffU;

    pci->configWrite32(reg, savedLo);
    if (is64) pci->configWrite32(reg + 4, savedHi);
    pci->configWrite16(kIOPCIConfigCommand, savedCmd);

    UInt64 base = savedLo & ~0x0fULL;
    UInt64 sizeMask = maskLo & ~0x0fULL;
    if (is64) {
        base |= (UInt64)savedHi << 32;
        sizeMask |= (UInt64)maskHi << 32;
    }
    if (!base || !sizeMask) return false;

    UInt64 size = (~sizeMask) + 1;
    if (!is64) size &= 0xffffffffULL;
    if (size < 0x4000) size = 0x4000;
    if (size > 0x1000000ULL) return false;

    *outBase = base;
    *outSize = size;
    return true;
}

static bool
mapBARFromAssignedAddresses(IOPCIDevice *pci, UInt8 reg,
                            IOMemoryDescriptor **outDesc,
                            IOMemoryMap **outMap)
{
    OSData *assigned;
    const UInt8 *bytes;
    UInt32 len;

    if (!pci || !outDesc || !outMap) return false;
    assigned = OSDynamicCast(OSData, pci->copyProperty(kNVMEAssignedAddrKey));
    if (!assigned) return false;

    bytes = (const UInt8 *)assigned->getBytesNoCopy();
    len = (UInt32)assigned->getLength();
    for (UInt32 off = 0; off + sizeof(IOPCIPhysicalAddress) <= len;
         off += sizeof(IOPCIPhysicalAddress)) {
        const IOPCIPhysicalAddress *a = (const IOPCIPhysicalAddress *)(bytes + off);
        if (a->physHi.s.registerNum != reg || a->physHi.s.space == 1)
            continue;

        UInt64 base = ((UInt64)a->physMid << 32) | a->physLo;
        UInt64 size = ((UInt64)a->lengthHi << 32) | a->lengthLo;
        if (!base || !size) continue;
        if (size < 0x4000) size = 0x4000;

        IOMemoryDescriptor *desc = IOMemoryDescriptor::withPhysicalAddress(
            (IOPhysicalAddress)base, (IOByteCount)size,
            kIODirectionNone | kIOMemoryMapperNone);
        if (!desc) continue;

        IOMemoryMap *map = desc->map(kIOMapAnywhere);
        if (!map) {
            desc->release();
            continue;
        }

        *outDesc = desc;
        *outMap = map;
        assigned->release();
        return true;
    }

    assigned->release();
    return false;
}

IOService *
IONVMEController::probe(IOService *provider, SInt32 *score)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) return NULL;

    UInt32 classCode = pci->configRead32(kIOPCIConfigRevisionID) >> 8;
    NVMELog("probe vendor=%04x device=%04x class=%06x",
            pci->configRead16(kIOPCIConfigVendorID),
            pci->configRead16(kIOPCIConfigDeviceID), classCode);

    if ((classCode & 0xffff00) != 0x010800)
        return NULL;

    if (score) *score = 4500;
    return super::probe(provider, score);
}

bool
IONVMEController::start(IOService *provider)
{
    PE_parse_boot_argn("nvme_debug", &gNVMEDebug, sizeof(gNVMEDebug));
    if (!super::start(provider)) return false;

    fProvider = OSDynamicCast(IOPCIDevice, provider);
    if (!fProvider) return false;
    fProvider->retain();
    fProvider->setMemoryEnable(true);
    fProvider->setBusMasterEnable(true);

    fQueueDepth = 16;
    fPageSize = 4096;
    fMaxTransfer = 4096;
    fNamespaceID = 1;
    fBlockSize = 512;
    fBlockCount = 0;
    fNextCID = 1;
    fCommandLock = IOLockAlloc();
    if (!fCommandLock) return false;

    if (!mapRegisters() || !allocQueues() || !resetController() ||
        !enableController() || !identifyController() ||
        !createIOQueues() || !identifyNamespace(fNamespaceID)) {
        NVMELog("controller bring-up failed");
        return false;
    }

    IONVMEDisk *disk = new IONVMEDisk();
    if (!disk || !disk->initWithController(this) || !disk->attach(this) ||
        !disk->start(this)) {
        NVMELog("disk nub creation failed");
        if (disk) disk->release();
        return false;
    }

    fDisk = disk;
    disk->registerService();
    NVMELog("published nvme0 nsid=%u blocks=%llu blockSize=%u model='%s'",
            fNamespaceID, fBlockCount, fBlockSize, fModel);
    return true;
}

void
IONVMEController::stop(IOService *provider)
{
    if (fDisk) {
        fDisk->stop(this);
        fDisk->detach(this);
        fDisk->release();
        fDisk = NULL;
    }
    if (fRegs) {
        regWrite32(NVME_REG_CC, regRead32(NVME_REG_CC) & ~NVME_CC_EN);
    }
    if (fRegMap) {
        fRegMap->release();
        fRegMap = NULL;
        fRegs = NULL;
    }
    if (fRegDesc) {
        fRegDesc->release();
        fRegDesc = NULL;
    }
    freeQueues();
    if (fCommandLock) {
        IOLockFree(fCommandLock);
        fCommandLock = NULL;
    }
    if (fProvider) {
        fProvider->release();
        fProvider = NULL;
    }
    super::stop(provider);
}

void
IONVMEController::free()
{
    fProvider = NULL;
    fRegMap = NULL;
    fRegDesc = NULL;
    fRegs = NULL;
    fCommandLock = NULL;
    fDisk = NULL;
    fAdminSQMem = fAdminCQMem = fIOSQMem = fIOCQMem = fDMAMem = NULL;
    fPRPListMem = fBounceMem = NULL;
    super::free();
}

bool
IONVMEController::mapRegisters(void)
{
    IODeviceMemory *range = fProvider->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (range && range->getLength())
        fRegMap = range->map(kIOMapAnywhere);

    if (!fRegMap)
        mapBARFromAssignedAddresses(fProvider, kIOPCIConfigBaseAddress0, &fRegDesc, &fRegMap);

    if (!fRegMap) {
        UInt64 base = 0, size = 0;
        if (readMemoryBAR(fProvider, kIOPCIConfigBaseAddress0, &base, &size)) {
            fRegDesc = IOMemoryDescriptor::withPhysicalAddress(
                (IOPhysicalAddress)base, (IOByteCount)size,
                kIODirectionNone | kIOMemoryMapperNone);
            if (fRegDesc)
                fRegMap = fRegDesc->map(kIOMapAnywhere);
        }
    }

    if (!fRegMap) {
        NVMELog("failed to map BAR0");
        return false;
    }

    fRegs = (volatile UInt8 *)fRegMap->getVirtualAddress();
    UInt64 cap = regRead64(NVME_REG_CAP);
    UInt32 dstrd = (UInt32)((cap >> 32) & 0xf);
    fDoorbellStride = 4U << dstrd;
    NVMELog("CAP=%016llx VS=%08x doorbellStride=%u",
            cap, regRead32(NVME_REG_VS), fDoorbellStride);
    return true;
}

bool
IONVMEController::allocQueues(void)
{
    UInt64 mask = 0xfffffffffffff000ULL;
    UInt32 queueBytes = fQueueDepth * sizeof(NVMeCommand);
    UInt32 cqBytes = fQueueDepth * sizeof(NVMeCompletion);

    fAdminSQMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        queueBytes, mask);
    fAdminCQMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        cqBytes, mask);
    fIOSQMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        queueBytes, mask);
    fIOCQMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        cqBytes, mask);
    fDMAMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        4096, mask);
    if (!fAdminSQMem || !fAdminCQMem || !fIOSQMem || !fIOCQMem || !fDMAMem)
        return false;

    fAdminSQ = (volatile NVMeCommand *)fAdminSQMem->getBytesNoCopy();
    fAdminCQ = (volatile NVMeCompletion *)fAdminCQMem->getBytesNoCopy();
    fIOSQ = (volatile NVMeCommand *)fIOSQMem->getBytesNoCopy();
    fIOCQ = (volatile NVMeCompletion *)fIOCQMem->getBytesNoCopy();
    fDMABuffer = fDMAMem->getBytesNoCopy();
    fDMAPhys = fDMAMem->getPhysicalAddress();
    bzero((void *)fAdminSQ, queueBytes);
    bzero((void *)fAdminCQ, cqBytes);
    bzero((void *)fIOSQ, queueBytes);
    bzero((void *)fIOCQ, cqBytes);
    bzero(fDMABuffer, 4096);
    fAdminCQPhase = true;
    fIOCQPhase = true;
    return true;
}

void
IONVMEController::freeQueues(void)
{
    if (fAdminSQMem) { fAdminSQMem->release(); fAdminSQMem = NULL; }
    if (fAdminCQMem) { fAdminCQMem->release(); fAdminCQMem = NULL; }
    if (fIOSQMem) { fIOSQMem->release(); fIOSQMem = NULL; }
    if (fIOCQMem) { fIOCQMem->release(); fIOCQMem = NULL; }
    if (fDMAMem) { fDMAMem->release(); fDMAMem = NULL; }
    if (fPRPListMem) { fPRPListMem->release(); fPRPListMem = NULL; }
    if (fBounceMem) { fBounceMem->release(); fBounceMem = NULL; }
    fAdminSQ = NULL; fAdminCQ = NULL; fIOSQ = NULL; fIOCQ = NULL;
    fDMABuffer = NULL; fDMAPhys = 0;
}

bool
IONVMEController::resetController(void)
{
    regWrite32(NVME_REG_INTMS, 0xffffffffU);
    UInt32 cc = regRead32(NVME_REG_CC);
    if (cc & NVME_CC_EN) {
        regWrite32(NVME_REG_CC, cc & ~NVME_CC_EN);
        for (UInt32 i = 0; i < 5000; i++) {
            if ((regRead32(NVME_REG_CSTS) & NVME_CSTS_RDY) == 0)
                break;
            IOSleep(1);
        }
    }
    return (regRead32(NVME_REG_CSTS) & NVME_CSTS_RDY) == 0;
}

bool
IONVMEController::enableController(void)
{
    regWrite32(NVME_REG_AQA, (fQueueDepth - 1) | ((fQueueDepth - 1) << 16));
    regWrite64(NVME_REG_ASQ, fAdminSQMem->getPhysicalAddress());
    regWrite64(NVME_REG_ACQ, fAdminCQMem->getPhysicalAddress());

    // CC.MPS at the smallest page the controller takes, PRP entries and MDTS count in that page
    UInt32 mpsmin = (UInt32)((regRead64(NVME_REG_CAP) >> 48) & 0xf);
    fPageSize = 4096U << mpsmin;
    UInt32 cc = (6U << 16) | (4U << 20) | (mpsmin << 7) | NVME_CC_EN;
    regWrite32(NVME_REG_CC, cc);
    for (UInt32 i = 0; i < 5000; i++) {
        UInt32 csts = regRead32(NVME_REG_CSTS);
        if (csts & NVME_CSTS_CFS) return false;
        if (csts & NVME_CSTS_RDY) return true;
        IOSleep(1);
    }
    return false;
}

bool
IONVMEController::identifyController(void)
{
    NVMeCommand cmd;
    bzero(&cmd, sizeof(cmd));
    bzero(fDMABuffer, 4096);
    cmd.opc = NVME_ADMIN_IDENTIFY;
    cmd.prp1 = fDMAPhys;
    cmd.cdw10 = 1; /* CNS=controller */
    if (submitAdmin(&cmd, 1000) != kIOReturnSuccess)
        return false;

    const UInt8 *id = (const UInt8 *)fDMABuffer;
    trimCopy(fSerial, sizeof(fSerial), id + 4, 20);
    trimCopy(fModel, sizeof(fModel), id + 24, 40);
    trimCopy(fFirmware, sizeof(fFirmware), id + 64, 8);

    // MDTS (byte 77) is a power of two in CAP.MPSMIN pages, 0 means no limit. One PRP list page per
    // command holds fPageSize / 8 entries, the cap keeps a transfer within one list page
    UInt8 mdts = id[77];
    fMaxTransfer = kNVMEMaxTransfer;
    if (mdts && mdts < 20 && ((UInt64)fPageSize << mdts) < fMaxTransfer)
        fMaxTransfer = fPageSize << mdts;
    if (fMaxTransfer < fPageSize)
        fMaxTransfer = fPageSize;
    if (!allocTransferBuffers())
        return false;
    NVMELog("controller serial='%s' model='%s' fw='%s' mdts=%u page=%u maxTransfer=%u",
            fSerial, fModel, fFirmware, mdts, fPageSize, fMaxTransfer);
    return true;
}

bool
IONVMEController::identifyNamespace(UInt32 nsid)
{
    NVMeCommand cmd;
    bzero(&cmd, sizeof(cmd));
    bzero(fDMABuffer, 4096);
    cmd.opc = NVME_ADMIN_IDENTIFY;
    cmd.nsid = nsid;
    cmd.prp1 = fDMAPhys;
    cmd.cdw10 = 0; /* CNS=namespace */
    if (submitAdmin(&cmd, 1000) != kIOReturnSuccess)
        return false;

    const UInt8 *id = (const UInt8 *)fDMABuffer;
    UInt8 flbas = id[26] & 0xf;
    const UInt8 *lbaf = id + 128 + flbas * 4;
    UInt8 lbads = lbaf[2];
    UInt64 nsze = 0;
    bcopy(id, &nsze, sizeof(nsze));
    if (lbads < 9 || lbads > 16 || nsze == 0) {
        NVMELog("invalid namespace identify nsze=%llu flbas=%u lbads=%u",
                nsze, flbas, lbads);
        return false;
    }
    fNamespaceID = nsid;
    fBlockCount = nsze;
    fBlockSize = 1U << lbads;
    return true;
}

bool
IONVMEController::createIOQueues(void)
{
    NVMeCommand cmd;

    bzero(&cmd, sizeof(cmd));
    cmd.opc = NVME_ADMIN_CREATE_IOCQ;
    cmd.prp1 = fIOCQMem->getPhysicalAddress();
    cmd.cdw10 = 1 | ((fQueueDepth - 1) << 16);
    cmd.cdw11 = 1; /* physically contiguous, interrupts disabled */
    if (submitAdmin(&cmd, 1000) != kIOReturnSuccess)
        return false;

    bzero(&cmd, sizeof(cmd));
    cmd.opc = NVME_ADMIN_CREATE_IOSQ;
    cmd.prp1 = fIOSQMem->getPhysicalAddress();
    cmd.cdw10 = 1 | ((fQueueDepth - 1) << 16);
    cmd.cdw11 = 1 | (1 << 16); /* physically contiguous, CQID=1 */
    if (submitAdmin(&cmd, 1000) != kIOReturnSuccess)
        return false;

    return true;
}

IOReturn
IONVMEController::submitAdmin(NVMeCommand *cmd, UInt32 timeoutMs, UInt32 *resultOut)
{
    UInt16 cid = fNextCID++;
    cmd->cid = cid;
    bcopy(cmd, (void *)&fAdminSQ[fAdminSQTail], sizeof(*cmd));
    fAdminSQTail = (fAdminSQTail + 1) % fQueueDepth;
    ringAdminDoorbell();

    for (UInt32 i = 0; i < kNVMESpinPolls + timeoutMs; i++) {
        volatile NVMeCompletion *cqe = &fAdminCQ[fAdminCQHead];
        bool phase = (cqe->status & 1) != 0;
        if (phase == fAdminCQPhase) {
            UInt16 status = (cqe->status >> 1) & 0x7fff;
            if (resultOut) *resultOut = cqe->result;
            fAdminCQHead = (fAdminCQHead + 1) % fQueueDepth;
            if (fAdminCQHead == 0) fAdminCQPhase = !fAdminCQPhase;
            regWrite32(NVME_REG_DB + fDoorbellStride, fAdminCQHead);
            if (cqe->cid != cid)
                NVMELog("admin completion cid mismatch got=%u want=%u", cqe->cid, cid);
            if (status == NVME_SC_SUCCESS) return kIOReturnSuccess;
            NVMELog("admin opcode=0x%x status=0x%x", cmd->opc, status);
            return kIOReturnError;
        }
        pollPause(i);
    }
    NVMELog("admin opcode=0x%x timed out", cmd->opc);
    return kIOReturnTimeout;
}

IOReturn
IONVMEController::submitIO(NVMeCommand *cmd, UInt32 timeoutMs)
{
    UInt16 cid = fNextCID++;
    cmd->cid = cid;
    bcopy(cmd, (void *)&fIOSQ[fIOSQTail], sizeof(*cmd));
    fIOSQTail = (fIOSQTail + 1) % fQueueDepth;
    ringIODoorbell();

    for (UInt32 i = 0; i < kNVMESpinPolls + timeoutMs; i++) {
        volatile NVMeCompletion *cqe = &fIOCQ[fIOCQHead];
        bool phase = (cqe->status & 1) != 0;
        if (phase == fIOCQPhase) {
            UInt16 status = (cqe->status >> 1) & 0x7fff;
            fIOCQHead = (fIOCQHead + 1) % fQueueDepth;
            if (fIOCQHead == 0) fIOCQPhase = !fIOCQPhase;
            regWrite32(NVME_REG_DB + (3 * fDoorbellStride), fIOCQHead);
            if (cqe->cid != cid)
                NVMELog("io completion cid mismatch got=%u want=%u", cqe->cid, cid);
            if (status == NVME_SC_SUCCESS) return kIOReturnSuccess;
            NVMELog("io opcode=0x%x status=0x%x", cmd->opc, status);
            return kIOReturnError;
        }
        pollPause(i);
    }
    NVMELog("io opcode=0x%x timed out", cmd->opc);
    return kIOReturnTimeout;
}

bool
IONVMEController::allocTransferBuffers(void)
{
    UInt64 mask = ~(UInt64)(fPageSize - 1);
    fPRPListMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        (vm_size_t)fQueueDepth * fPageSize, mask);
    fBounceMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        fMaxTransfer, mask);
    if (!fPRPListMem || !fBounceMem) {
        NVMELog("no memory for PRP lists or the bounce buffer");
        return false;
    }
    return true;
}

// PRP1 and PRP2 for bytes at offset in buffer (NVMe base spec, PRP entries and lists). The first
// entry may start anywhere dword aligned, every later one starts on a page, so each segment but the
// first has to start on a page and each but the last has to end on one. Returns false when the
// memory doesn't follow that, the caller then bounces
bool
IONVMEController::buildPRPs(IOMemoryDescriptor *buffer, UInt64 offset, UInt32 bytes, UInt32 slot,
                            UInt64 *prp1, UInt64 *prp2)
{
    UInt64 pageMask = fPageSize - 1;
    UInt32 maxEntries = fPageSize / sizeof(UInt64);
    UInt64 *list = (UInt64 *)((UInt8 *)fPRPListMem->getBytesNoCopy() + (size_t)slot * fPageSize);
    UInt64 listPhys = fPRPListMem->getPhysicalSegment((IOByteCount)slot * fPageSize, NULL, 0);
    UInt64 first = 0;
    UInt32 n = 0;
    UInt64 done = 0;

    while (done < bytes) {
        IOByteCount segLen = 0;
        addr64_t pa = buffer->getPhysicalSegment(offset + done, &segLen, 0);
        if (!pa || !segLen) return false;
        if (segLen > bytes - done) segLen = (IOByteCount)(bytes - done);
        if (pa & 3) return false;
        if (done && (pa & pageMask)) return false;
        if (done + segLen < bytes && ((pa + segLen) & pageMask)) return false;

        UInt64 p = pa, end = pa + segLen;
        while (p < end) {
            if (!done && p == pa) {
                first = p;
            } else {
                if (n >= maxEntries) return false;
                list[n++] = p;
            }
            p = (p & ~pageMask) + fPageSize;
        }
        done += segLen;
    }

    *prp1 = first;
    if (n == 0)
        *prp2 = 0;
    else if (n == 1)
        *prp2 = list[0];
    else
        *prp2 = listPhys;
    return true;
}

// one read or write command of at most fMaxTransfer bytes, straight from the caller's memory when
// the PRP rules allow, else through the bounce buffer. Called with fCommandLock held
IOReturn
IONVMEController::transferChunk(bool write, UInt64 lba, UInt32 nblks,
                                IOMemoryDescriptor *buffer, UInt64 offset, UInt32 slot)
{
    UInt32 bytes = nblks * fBlockSize;
    NVMeCommand cmd;
    bzero(&cmd, sizeof(cmd));
    bool bounce = !buildPRPs(buffer, offset, bytes, slot, &cmd.prp1, &cmd.prp2);
    if (bounce) {
        NVMEDebug("bounce lba=%llu blocks=%u", lba, nblks);
        if (write && buffer->readBytes(offset, fBounceMem->getBytesNoCopy(), bytes) != bytes)
            return kIOReturnIOError;
        if (!buildPRPs(fBounceMem, 0, bytes, slot, &cmd.prp1, &cmd.prp2))
            return kIOReturnInternalError;
    }

    cmd.opc = write ? NVME_IO_WRITE : NVME_IO_READ;
    cmd.nsid = fNamespaceID;
    cmd.cdw10 = (UInt32)(lba & 0xffffffffU);
    cmd.cdw11 = (UInt32)(lba >> 32);
    cmd.cdw12 = nblks - 1;

    IOReturn ret = submitIO(&cmd, 5000);
    if (ret == kIOReturnSuccess && bounce && !write &&
        buffer->writeBytes(offset, fBounceMem->getBytesNoCopy(), bytes) != bytes)
        ret = kIOReturnIOError;
    return ret;
}

IOReturn
IONVMEController::readWrite(bool write, UInt64 block, UInt64 nblks,
                            IOMemoryDescriptor *buffer, UInt64 bufferOffset)
{
    if (!buffer || nblks == 0 || fBlockSize == 0)
        return kIOReturnBadArgument;
    if (block >= fBlockCount || nblks > (fBlockCount - block))
        return kIOReturnBadArgument;

    // NLB is 16 bits, so at most 65536 blocks per command whatever MDTS allows
    UInt32 blocksPerCmd = fMaxTransfer / fBlockSize;
    if (blocksPerCmd == 0) blocksPerCmd = 1;
    if (blocksPerCmd > 65536) blocksPerCmd = 65536;

    IOLockLock(fCommandLock);
    UInt64 done = 0;
    IOReturn ret = kIOReturnSuccess;
    while (done < nblks) {
        UInt32 cur = (UInt32)((nblks - done) > blocksPerCmd ? blocksPerCmd : (nblks - done));
        ret = transferChunk(write, block + done, cur, buffer,
                            bufferOffset + done * fBlockSize, 0);
        if (ret != kIOReturnSuccess) break;
        done += cur;
    }
    IOLockUnlock(fCommandLock);
    return ret;
}

IOReturn
IONVMEController::flush(void)
{
    NVMeCommand cmd;
    bzero(&cmd, sizeof(cmd));
    cmd.opc = 0x00; /* FLUSH */
    cmd.nsid = fNamespaceID;
    IOLockLock(fCommandLock);
    IOReturn ret = submitIO(&cmd, 5000);
    IOLockUnlock(fCommandLock);
    return ret;
}

UInt32 IONVMEController::regRead32(UInt32 offset) const
{
    return *(volatile UInt32 *)(fRegs + offset);
}

UInt64 IONVMEController::regRead64(UInt32 offset) const
{
    UInt64 lo = regRead32(offset);
    UInt64 hi = regRead32(offset + 4);
    return lo | (hi << 32);
}

void IONVMEController::regWrite32(UInt32 offset, UInt32 value) const
{
    *(volatile UInt32 *)(fRegs + offset) = value;
}

void IONVMEController::regWrite64(UInt32 offset, UInt64 value) const
{
    regWrite32(offset, (UInt32)(value & 0xffffffffU));
    regWrite32(offset + 4, (UInt32)(value >> 32));
}

void IONVMEController::ringAdminDoorbell(void)
{
    regWrite32(NVME_REG_DB, fAdminSQTail);
}

void IONVMEController::ringIODoorbell(void)
{
    regWrite32(NVME_REG_DB + (2 * fDoorbellStride), fIOSQTail);
}

void
IONVMEController::trimCopy(char *dst, size_t dstLen, const UInt8 *src, size_t srcLen)
{
    if (!dst || dstLen == 0) return;
    size_t n = srcLen;
    if (n >= dstLen) n = dstLen - 1;
    bcopy(src, dst, n);
    dst[n] = '\0';
    while (n > 0 && dst[n - 1] == ' ') {
        dst[n - 1] = '\0';
        n--;
    }
}
