// Copyright (c) 2026 TheNightmanCodeth, SPDX-License-Identifier: MIT
#include "PDDesignWarePCI.h"

#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/pci/IOPCIPrivate.h>
#include <libkern/OSByteOrder.h>

#define super PDEcamPCI
OSDefineMetaClassAndStructors(PDDesignWarePCI, PDEcamPCI)

// one device's config space. the least the config window can be
#define CONFIG_SPACE_SIZE           0x10000

// in a pci express capability: link capabilities and link status
#define PCIE_LINK_CAPS              0x0c
#define PCIE_LINK_STATUS            0x12
#define PCIE_LINK_CAPS_DLLLA        (1u << 20)
#define PCIE_LINK_STATUS_DLLLA      (1u << 13)
#define PCIE_LINK_STATUS_WIDTH(s)   (((s) >> 4) & 0x3f)
// the controllers msi (iMSI): writes to the target address latch a bit in status, and an
// enabled, unmasked bit raises msi0. One group of 32 vectors
#define DWC_MSI_TARGET_LO           0x820
#define DWC_MSI_TARGET_HI           0x824
#define DWC_MSI_INTR0_ENABLE        0x828
#define DWC_MSI_INTR0_MASK          0x82c
#define DWC_MSI_INTR0_STATUS        0x830
#define DWC_MSI_VECTORS             32

// a parent controller has this long to appear before a host gives up on msi
#define MSI_PARENT_WAIT_NS          (5ULL * 1000 * 1000 * 1000)

// dma32 is handed out in these, 1 bit each. a 2KiB receive buffer is one
#define DMA32_GRANULE               2048

static const char kGetMessagedInterruptController[] = "GetMessagedInterruptController";
static const char kGetMessagedInterruptAddress[] = "GetMessagedInterruptAddress";
static const char kPDAllocateDMA32[] = "PDAllocateDMA32";
static const char kPDFreeDMA32[] = "PDFreeDMA32";

static inline void write32(volatile UInt8 *base, IOByteCount offset, UInt32 value)
{
    OSWriteLittleInt32((volatile void *)base, offset, value);
}

static inline UInt32 read32(volatile UInt8 *base, IOByteCount offset)
{
    return OSReadLittleInt32((volatile void *)base, offset);
}

// the family's msi controller, with each vector's bit in the iMSI mask
class PDDesignWareMSI : public IOPCIMessagedInterruptController
{
    OSDeclareDefaultStructors(PDDesignWareMSI)
    
public:
    volatile UInt8 *dbi;
    IOSimpleLock *lock;
    const OSSymbol *controllerName;
    
    OSPtr<const OSSymbol> copyName(const IORegistryPlane *plane = NULL) const APPLE_KEXT_OVERRIDE;
    void free(void) APPLE_KEXT_OVERRIDE;
    void setMasked(IOInterruptVectorNumber vectorNumber, bool masked);
    void enableVector(IOInterruptVectorNumber vectorNumber, IOInterruptVector *vector) APPLE_KEXT_OVERRIDE;
    void disableVectorHard(IOInterruptVectorNumber vectorNumber, IOInterruptVector *vector) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(PDDesignWareMSI, IOPCIMessagedInterruptController)

// the family registers each controller by this name, a name shared by two hosts gives both
// hosts' devices to the controller that registered last
OSPtr<const OSSymbol> PDDesignWareMSI::copyName(const IORegistryPlane *plane) const
{
    if (!controllerName)
        return IOPCIMessagedInterruptController::copyName(plane);
    controllerName->retain();
    return controllerName;
}

void PDDesignWareMSI::free(void)
{
    OSSafeReleaseNULL(controllerName);
    IOPCIMessagedInterruptController::free();
}

void PDDesignWareMSI::setMasked(IOInterruptVectorNumber vectorNumber, bool masked)
{
    if (vectorNumber >= DWC_MSI_VECTORS)
        return;
    IOInterruptState is = IOSimpleLockLockDisableInterrupt(lock);
    UInt32 mask = read32(dbi, DWC_MSI_INTR0_MASK);
    mask = masked ? (mask | (1u << vectorNumber)) : (mask & ~(1u << vectorNumber));
    write32(dbi, DWC_MSI_INTR0_MASK, mask);
    IOSimpleLockUnlockEnableInterrupt(lock, is);
}

void PDDesignWareMSI::enableVector(IOInterruptVectorNumber vectorNumber, IOInterruptVector *vector)
{
    IOPCIMessagedInterruptController::enableVector(vectorNumber, vector);
    setMasked(vectorNumber, false);
}

void PDDesignWareMSI::disableVectorHard(IOInterruptVectorNumber vectorNumber, IOInterruptVector *vector)
{
    setMasked(vectorNumber, true);
    IOPCIMessagedInterruptController::disableVectorHard(vectorNumber, vector);
}

// the reg entry reg-names gives this name, as the binding lays them out (parf, dbi, elbi, atu,
// config, ...). A node without reg-names has dbi then config
static UInt32 regIndex(IOService *provider, const char *name, UInt32 fallback)
{
    OSData *names = OSDynamicCast(OSData, provider->getProperty("reg-names"));
    const char *s = names != NULL ? (const char *)names->getBytesNoCopy() : NULL;
    unsigned int len = names != NULL ? names->getLength() : 0;
    UInt32 index = 0;

    if (s == NULL)
        return fallback;
    for (unsigned int o = 0; o < len; o += strnlen(s + o, len - o) + 1, index++) {
        if (strncmp(s + o, name, len - o) == 0)
            return index;
    }
    return ~0U;
}

bool PDDesignWarePCI::mapConfigSpace(IOService *provider)
{
    IODeviceMemory *dbi = provider->getDeviceMemoryWithIndex(regIndex(provider, "dbi", 0));
    IODeviceMemory *config = provider->getDeviceMemoryWithIndex(regIndex(provider, "config", 1));

    if (!dbi || !config || dbi->getLength() < 0x100 || config->getLength() < CONFIG_SPACE_SIZE) {
        IOLog("PDDesignWarePCI: %s has no usable dbi and config in reg\n", provider->getName());
        return false;
    }

    readBusRange(provider);

    dbiMap = dbi->map(kIOMapInhibitCache);
    ecamMap = config->map(kIOMapInhibitCache);
    if (!dbiMap || !ecamMap) {
        IOLog("PDDesignWarePCI: could not map dbi or the config window\n");
        return false;
    }
    dbiBase = (volatile UInt8 *)dbiMap->getVirtualAddress();
    dbiLength = dbi->getLength();
    ecamBase = (volatile UInt8 *)ecamMap->getVirtualAddress();

    // the pci express capability for the link state every access below the port checks
    UInt8 cap = dbiBase[kIOPCIConfigCapabilitiesPtr] & 0xfc;
    for (unsigned i = 0; cap >= 0x40 && i < 48; i++) {
        if (dbiBase[cap] == kIOPCICapabilityIDPCIExpress) {
            expressCap = cap;
            break;
        }
        cap = dbiBase[cap + 1] & 0xfc;
    }
    if (!expressCap)
        IOLog("PDDesignWarePCI: the root port has no pci express capability, nothing below it is reached\n");

    logFirmwareState();
    // the msi target has to be below 4GiB for a 32-bit msi, and xnu may own no RAM down there
    if (initDMA32(provider))
        initMSI(provider);
    return true;
}

// the block the loader set aside for this host, as puredarwin,dma32 = <base size>, 2 u64s
bool PDDesignWarePCI::initDMA32(IOService *provider)
{
    const char *name = provider->getName();
    OSData *range = OSDynamicCast(OSData, provider->getProperty("puredarwin,dma32"));
    const UInt64 *r = range ? (const UInt64 *)range->getBytesNoCopy() : NULL;
    
    if (!r || range->getLength() != 2 * sizeof(UInt64)) {
        IOLog("PDDesignWarePCI: %s has no dma32 block, intx only\n", name);
        return false;
    }
    if ((r[0] & PAGE_MASK) || r[1] < 2 * PAGE_SIZE || ((r[0] + r[1] - 1) >> 32)) {
        IOLog("PDDesignWarePCI: %s dma32 0x%llx+0x%llx is not page-aligned RAM below 4 GiB, intx only\n",
              name, (unsigned long long)r[0], (unsigned long long)r[1]);
        return false;
    }
    
    dma32Granules = (UInt32)(r[1] / DMA32_GRANULE);
    dma32 = IODeviceMemory::withRange(r[0], r[1]);
    dma32Lock = IOLockAlloc();
    dma32Used = (UInt32 *)IOMallocZero((dma32Granules + 31) / 32 * sizeof(UInt32));
    // write-combined is Normal-NC on arm64, so DRAM semantics without the cache
    dma32Map = dma32 ? dma32->map(kIOMapWriteCombineCache) : NULL;
    if (!dma32 || !dma32Lock || !dma32Used || !dma32Map) {
        IOLog("PDDesignWarePCI: %s could not map its dma32 block, intx only\n", name);
        // callPlatformFunction hands out dma32 whenever there is a map, so leave none
        OSSafeReleaseNULL(dma32Map);
        return false;
    }
    
    // the first page is the msi target and never handed out
    UInt32 reserved = PAGE_SIZE / DMA32_GRANULE;
    for (UInt32 g = 0; g < reserved; g++)
        dma32Used[g / 32] |= 1u << (g % 32);
    dma32Free = dma32Granules - reserved;
    IOLog("PDDesignWarePCI: %s dma32 0x%llx-0x%llx mapped, %u KiB free\n", name,
          (unsigned long long)r[0], (unsigned long long)(r[0] + r[1]),
          dma32Free * (DMA32_GRANULE / 1024));
    
    UInt32 test = 0;
    if (PE_parse_boot_argn("pddma32test", &test, sizeof(test)) && test)
        testDMA32(name);
    return true;
}

static inline bool granuleUsed(const UInt32 *used, UInt32 g)
{
    return (used[g / 32] >> (g % 32)) & 1;
}

// first fit: the lowest run of free granules that starts on the alignment asked for
// align is a power of 2 (0 is any granule)
IOReturn PDDesignWarePCI::allocateDMA32(IOByteCount length, IOByteCount align, UInt64 *physical,
                                        void **address)
{
    UInt64 base = dma32->getPhysicalAddress();
    UInt32 count = (UInt32)((length + DMA32_GRANULE - 1) / DMA32_GRANULE);
    UInt32 step, first;
    IOReturn ret = kIOReturnNoMemory;
    
    if (!length || !physical || !address || (align & (align - 1)))
        return kIOReturnBadArgument;
    if (align <= DMA32_GRANULE) {
        step = 1;
        first = 0;
    } else {
        // the first granule whose physical address is aligned, then every step-th one
        step = (UInt32)(align / DMA32_GRANULE);
        first = (UInt32)((((base + align - 1) & ~(UInt64)(align - 1)) - base) / DMA32_GRANULE);
    }
    
    IOLockLock(dma32Lock);
    for (UInt32 start = first; count <= dma32Free && start + count <= dma32Granules; start += step) {
        UInt32 g = start;
        while (g < start + count && !granuleUsed(dma32Used, g))
            g++;
        if (g < start + count) {
            // g is taken. the next start the could fit is past it
            start += ((g - start) / step) * step;
            continue;
        }
        for (g = start; g < start + count; g++)
            dma32Used[g / 32] |= 1u << (g % 32);
        dma32Free -= count;
        *physical = base + (UInt64)start * DMA32_GRANULE;
        *address = (void *)(dma32Map->getVirtualAddress() + (IOVirtualAddress)start * DMA32_GRANULE);
        ret = kIOReturnSuccess;
        break;
    }
    IOLockUnlock(dma32Lock);
    return ret;
}

IOReturn PDDesignWarePCI::freeDMA32(UInt64 physical, IOByteCount length)
{
    UInt64 base = dma32->getPhysicalAddress();
    UInt32 count = (UInt32)((length + DMA32_GRANULE - 1) / DMA32_GRANULE);
    UInt32 start;
    IOReturn ret = kIOReturnSuccess;
    
    if (!length || physical < base || ((physical - base) % DMA32_GRANULE))
        return kIOReturnBadArgument;
    start = (UInt32)((physical - base) / DMA32_GRANULE);
    if (start < PAGE_SIZE / DMA32_GRANULE || start + count > dma32Granules)
        return kIOReturnBadArgument;
    
    IOLockLock(dma32Lock);
    for (UInt32 g = start; g < start + count; g++) {
        if (!granuleUsed(dma32Used, g)) {
            ret = kIOReturnNotOpen;
            continue;
        }
        dma32Used[g / 32] &= ~(1u << (g % 32));
        dma32Free++;
    }
    IOLockUnlock(dma32Lock);
    if (ret != kIOReturnSuccess)
        IOLog("PDDesignWarePCI: dma 32 0x%llx+0x%lx freed twice\n", (unsigned long long)physical,
              (unsigned long)length);
    return ret;
}

// pddma32test=1
// three blocks, the middle one freed and taken again at the same addr
// everything back and the free count where it started
void PDDesignWarePCI::testDMA32(const char *name)
{
    const IOByteCount length[3] = { 100, 0x10000, 0x100000 };
    const IOByteCount align[3] = { 0, 0x10000, (IOByteCount)PAGE_SIZE };
    UInt64 physical[3] = { 0, 0, 0 }, again = 0;
    void *address[3] = { NULL, NULL, NULL }, *va = NULL;
    UInt32 before = dma32Free;
    bool ok = true;
    
    for (int i = 0; i < 3; i++) {
        if (allocateDMA32(length[i], align[i], &physical[i], &address[i]) != kIOReturnSuccess) {
            ok = false;
            continue;
        }
        if ((align[i] && (physical[i] & (align[i] - 1))) || ((physical[i] + length[i] - 1) >> 32))
            ok = false;
        // the cpus writes through the mapping read back
        volatile UInt8 *p = (volatile UInt8 *)address[i];
        p[0] = 0xa5;
        p[length[i] - 1] = 0x5a;
        if (p[0] != 0xa5 || p[length[i] - 1] != 0x5a)
            ok = false;
    }
    if (ok) {
        freeDMA32(physical[1], length[1]);
        if (allocateDMA32(length[1], align[1], &again, &va) != kIOReturnSuccess || again != physical[1])
            ok = false;
    }
    for (int i = 0; i < 3; i++) {
        if (address[i])
            freeDMA32(physical[i], length[i]);
    }
    if (dma32Free != before)
        ok = false;
    
    IOLog("PDDesignWarePCI: %s dma32 self-test %s: 0x%llx 0x%llx 0x%llx, again 0x%llx, free %u of %u granules\n",
          name, ok ? "passed" : "FAILED", (unsigned long long)physical[0], (unsigned long long)physical[1],
          (unsigned long long)physical[2], (unsigned long long)again, dma32Free, before);
}

void PDDesignWarePCI::initMSI(IOService *provider)
{
    const char *name = provider->getName();
    OSArray *parents = OSDynamicCast(OSArray, provider->getProperty(gIOInterruptControllersKey));
    OSSymbol *parent = parents ? OSDynamicCast(OSSymbol, parents->getObject(0)) : NULL;
    
    if (!parent) {
        IOLog("PDDesignWarePCI: %s has no msi interrupt, intx only\n", name);
        return;
    }
    
    msiAddress = dma32->getPhysicalAddress();
    msiLock = IOSimpleLockAlloc();
    msi = OSTypeAlloc(PDDesignWareMSI);
    if (!msiLock || !msi) {
        IOLog("PDDesignWarePCI: %s could not allocate msi state, intx only\n", name);
        goto fail;
    }
    
    write32(dbiBase, DWC_MSI_TARGET_LO, (UInt32)msiAddress);
    write32(dbiBase, DWC_MSI_TARGET_HI, (UInt32)(msiAddress >> 32));
    write32(dbiBase, DWC_MSI_INTR0_ENABLE, 0xffffffff);
    write32(dbiBase, DWC_MSI_INTR0_MASK, 0xffffffff);
    write32(dbiBase, DWC_MSI_INTR0_STATUS, 0xffffffff);
    
    msi->dbi = dbiBase;
    msi->lock = msiLock;
    {
        char msiName[64];
        snprintf(msiName, sizeof(msiName), "PDDesignWareMSI-%s", name);
        msi->controllerName = OSSymbol::withCString(msiName);
    }
    if (!msi->init(DWC_MSI_VECTORS)) {
        IOLog("PDDesignWarePCI: %s msi controller init failed, intx only\n", name);
        goto fail;
    }
    
    {
        // registering blocks until the parent exists, wait for it as a resource with a deadline
        OSDictionary *match = resourceMatching(parent);
        IOService *found = match ? waitForMatchingService(match, MSI_PARENT_WAIT_NS) : NULL;
        OSSafeReleaseNULL(match);
        if (!found) {
            IOLog("PDDesignWarePCI: %s msi parent %s never appeared\n", name, parent->getCStringNoCopy());
            goto fail;
        }
        found->release();
    }
    // interrupts 0 is msi0, the summary for vectors 0-31
    if (provider->registerInterrupt(0, this,
            OSMemberFunctionCast(IOInterruptAction, this, &PDDesignWarePCI::handleMSI), NULL) != kIOReturnSuccess) {
        IOLog("PDDesignWarePCI: %s could not take its msi interrupt\n", name);
        goto fail;
    }
    provider->enableInterrupt(0);
    
    IOLog("PDDesignWarePCI: %s msi target 0x%llx, %u vectors on %s, readback 0x%08x%08x enable 0x%08x mask 0x%08x\n",
          name, (unsigned long long)msiAddress, DWC_MSI_VECTORS, parent->getCStringNoCopy(),
          read32(dbiBase, DWC_MSI_TARGET_HI), read32(dbiBase, DWC_MSI_TARGET_LO),
          read32(dbiBase, DWC_MSI_INTR0_ENABLE), read32(dbiBase, DWC_MSI_INTR0_MASK));
    return;
    
fail:
    // nothing is enabled. The family finds no controller and the host keeps intx
    write32(dbiBase, DWC_MSI_INTR0_ENABLE, 0);
    OSSafeReleaseNULL(msi);
}

void PDDesignWarePCI::handleMSI(void *, IOService *, int)
{
    UInt32 status = read32(dbiBase, DWC_MSI_INTR0_STATUS);
    
    if (!status)
        return;
    write32(dbiBase, DWC_MSI_INTR0_STATUS, status);
    while (status) {
        int vector = __builtin_ctz(status);
        status &= status - 1;
        msi->handleInterrupt(NULL, NULL, vector);
    }
}

// IOPCIFamily asks for the msi controller and each vector's message. A driver below asks for
// dma32: PDAllocateDMA32(length, align, UInt64 *physical, void **address) and
// PDFreeDMA32(physical, length)
IOReturn PDDesignWarePCI::callPlatformFunction(const OSSymbol *functionName, bool waitForFunction,
                                               void *param1, void *param2,
                                               void *param3, void *param4)
{
    if (msi && functionName->isEqualTo(kGetMessagedInterruptController)) {
        if (!param2)
            return kIOReturnBadArgument;
        *(IOPCIMessagedInterruptController **)param2 = msi;
        return kIOReturnSuccess;
    }
    if (msi && functionName->isEqualTo(kGetMessagedInterruptAddress)) {
        UInt32 *message = (UInt32 *)param4;
        UInt32 vector = (UInt32)(uintptr_t)param3;
        
        if (!message || vector >= DWC_MSI_VECTORS)
            return kIOReturnBadArgument;
        message[0] = (UInt32)msiAddress;
        message[1] = (UInt32)(msiAddress >> 32);
        message[2] = vector;
        return kIOReturnSuccess;
    }
    if (dma32Map && functionName->isEqualTo(kPDAllocateDMA32))
        return allocateDMA32((IOByteCount)(uintptr_t)param1, (IOByteCount)(uintptr_t)param2,
                             (UInt64 *)param3, (void **)param4);
    if (dma32Map && functionName->isEqualTo(kPDFreeDMA32))
        return freeDMA32((UInt64)(uintptr_t)param1, (IOByteCount)(uintptr_t)param2);
    return super::callPlatformFunction(functionName, waitForFunction, param1, param2, param3, param4);
}

// data link layer active when the port can report it. if it can't, a negotiated width
bool PDDesignWarePCI::linkUp(void) const
{
    if (!expressCap)
        return false;

    UInt32 caps = OSReadLittleInt32((volatile void *)dbiBase, expressCap + PCIE_LINK_CAPS);
    UInt16 status = OSReadLittleInt16((volatile void *)dbiBase, expressCap + PCIE_LINK_STATUS);
    if (caps & PCIE_LINK_CAPS_DLLLA)
        return (status & PCIE_LINK_STATUS_DLLLA) != 0;
    return PCIE_LINK_STATUS_WIDTH(status) != 0;
}

// what firmware left before the configurator changes any of it (root port, bus #s, link, device below)
void PDDesignWarePCI::logFirmwareState(void)
{
    UInt32 id = OSReadLittleInt32((volatile void *)dbiBase, kIOPCIConfigVendorID);
    UInt32 classCode = OSReadLittleInt32((volatile void *)dbiBase, kIOPCIConfigRevisionID) >> 8;
    UInt16 status = expressCap ?
        OSReadLittleInt16((volatile void *)dbiBase, expressCap + PCIE_LINK_STATUS) : 0;
    UInt8 secondary = dbiBase[kPCI2PCISecondaryBus];
    bool up = linkUp();

    IOLog("PDDesignWarePCI: root port %04x:%04x class %06x header 0x%02x buses %u-%u link 0x%04x %s\n",
          id & 0xffff, id >> 16, classCode, dbiBase[kIOPCIConfigHeaderType], secondary,
          dbiBase[kPCI2PCISubordinateBus], status, up ? "up" : "down");
    if (!up || secondary <= busFirst)
        return;
    id = OSReadLittleInt32((volatile void *)ecamBase, kIOPCIConfigVendorID);
    classCode = OSReadLittleInt32((volatile void *)ecamBase, kIOPCIConfigRevisionID) >> 8;
    IOLog("PDDesignWarePCI: bus %u device 0 is %04x:%04x class %06x\n", secondary, id & 0xffff,
          id >> 16, classCode);
}

// the root port is device 0 on the first bus and its config space is dbi
// below it only device 0 on its secondary bus is reached. The config window is
// one device's, so any other slot would alias it, and an access while the link
// is down may abort instead of reading ones
volatile UInt8 *PDDesignWarePCI::configAddress(IOPCIAddressSpace space, UInt8 offset) const
{
    // the extended reg bits carry offsets past the first 256 bytes
    IOByteCount reg = ((IOByteCount)space.es.registerNumExtended << 8) | offset;

    if (!dbiBase || space.s.deviceNum != 0 || space.s.functionNum != 0)
        return NULL;
    if (space.s.busNum == busFirst)
        return reg < (dbiLength & ~(IOByteCount)3) ? dbiBase + reg : NULL;

    UInt8 secondary = dbiBase[kPCI2PCISecondaryBus];
    if (secondary <= busFirst || space.s.busNum != secondary || space.s.busNum > busLast ||
        !linkUp())
        return NULL;
    return ecamBase + reg;
}

void PDDesignWarePCI::free(void)
{
    OSSafeReleaseNULL(dbiMap);
    OSSafeReleaseNULL(msi);
    if (msiLock) { IOSimpleLockFree(msiLock); msiLock = NULL; }
    OSSafeReleaseNULL(dma32Map);
    OSSafeReleaseNULL(dma32);
    if (dma32Used) { IOFree(dma32Used, (dma32Granules + 31) / 32 * sizeof(UInt32)); dma32Used = NULL; }
    if (dma32Lock) { IOLockFree(dma32Lock); dma32Lock = NULL; }
    dbiBase = NULL;
    super::free();
}
