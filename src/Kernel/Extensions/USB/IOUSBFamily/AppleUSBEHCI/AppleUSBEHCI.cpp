// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
#include <IOKit/IOLib.h>
#include <IOKit/IODMACommand.h>
#include <libkern/OSAtomic.h>
#include <kern/thread.h>
#include "AppleUSBEHCI.h"
#include "../USBDMAAlias.h"

#define super IOUSBControllerV3
OSDefineMetaClassAndStructors(AppleUSBEHCI, IOUSBControllerV3)

#define kAssignedAddrKey "assigned-addresses"

// an inactive qTD in the async queue head's page. The bulk qTDs name it as their alternate, so the
// queue stops at a short packet instead of filling the next qTD from the message after it
#define kEHCIStopQTDOffset 2048U

#define EHCI_MMIO32_FALLBACK_BASE 0xF1000000ULL

static void
EHCI_Log(const char *fmt, ...)
{
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf) - 1, fmt, args);
    va_end(args);
    kprintf("[AppleUSBEHCI] %s\n", buf);
}

bool AppleUSBEHCI::init(OSDictionary *propTable)
{
    if (!super::init(propTable))
        return false;

    _device = NULL;
    _transferLock = NULL;
    _asyncWaiters = 0;
    _bulkDMA = NULL;
    _barDesc = NULL;
    _deviceBase = NULL;
    _dmaCoherent = true;
    _asyncQHMap = NULL;
    _qTDMap = NULL;
    _periodicListMap = NULL;
    _intrQHMap = NULL;
    _intrTDMap = NULL;
    _capRegs = NULL;
    _opRegs = NULL;
    _frameNumber = 0;
    _bandwidthAvailable = 0;
    _capLength = 0;
    _rootHubPorts = 0;
    _uimInitialized = false;
    _asyncQHMem = NULL;
    _asyncQH = NULL;
    _asyncQHPhys = 0;
    _qTDMem = NULL;
    _qTDPool = NULL;
    _qTDPoolPhys = 0;
    _periodicListMem = NULL;
    _periodicList = NULL;
    _periodicListPhys = 0;
    _intrQHMem = NULL;
    _intrQH = NULL;
    _intrQHPhys = 0;
    _intrTDMem = NULL;
    _intrTDPool = NULL;
    _intrTDPoolPhys = 0;
    bzero(_portAddress, sizeof(_portAddress));
    bzero(_addrState, sizeof(_addrState));
    bzero(_addrDevice, sizeof(_addrDevice));
    bzero(_addrParent, sizeof(_addrParent));
    bzero(_addrParentPort, sizeof(_addrParentPort));
    bzero(_hubPortCount, sizeof(_hubPortCount));
    bzero(_hubPowerGoodMs, sizeof(_hubPowerGoodMs));
    bzero(_hubPortRetries, sizeof(_hubPortRetries));
    bzero(_addrMaxPacket, sizeof(_addrMaxPacket));
    bzero(_intrDataToggle, sizeof(_intrDataToggle));
    _nextAddress = 1;
    _enumRunning = false;
    return true;
}

bool AppleUSBEHCI::start(IOService *provider)
{
    if (!super::start(provider))
        return false;

    _transferLock = IOLockAlloc();
    _bulkTrace = 0;
    PE_parse_boot_argn("pdehcitrace", &_bulkTrace, sizeof(_bulkTrace));

    _device = OSDynamicCast(IOPCIDevice, provider);
    if (_device) {
        _device->retain();
        _device->setMemoryEnable(true);
        _device->setBusMasterEnable(true);

        UInt16 vendor = _device->configRead16(kIOPCIConfigVendorID);
        UInt16 device = _device->configRead16(kIOPCIConfigDeviceID);
        UInt32 classCode = _device->configRead32(kIOPCIConfigRevisionID) >> 8;
        EHCI_Log("start provider=%p pci%x,%x pciclass,%06x", provider, vendor, device, classCode);

        if (!mapEHCIRegisters(_device)) {
            EHCI_Log("failed to map BAR0");
            return false;
        }
    } else {
        // soc controller published by the platform expert, registers in device memory 0
        _dmaCoherent = false;
        EHCI_Log("start provider=%p platform %s", provider, provider->getName());
        if (!mapPlatformRegisters(provider)) {
            EHCI_Log("failed to map platform registers");
            return false;
        }
    }

    _capLength = capRead8(kEHCICapLength);
    UInt16 version = capRead16(kEHCIHCIVersion);
    UInt32 hcs = capRead32(kEHCIHCSParams);
    UInt32 hcc = capRead32(kEHCIHCCParams);
    _hccParams = hcc;
    _rootHubPorts = EHCI_HCS_N_PORTS(hcs);

    EHCI_Log("caplen=%u version=%04x hcs=%08x hcc=%08x ports=%u eecp=%02x",
             _capLength, version, hcs, hcc, _rootHubPorts, EHCI_HCC_EECP(hcc));
    EHCI_Log("initial USBCMD=%08x USBSTS=%08x USBINTR=%08x CONFIGFLAG=%08x",
             opRead32(kEHCIUSBCmd), opRead32(kEHCIUSBSts),
             opRead32(kEHCIUSBIntr), opRead32(kEHCIConfigFlag));

    if (_capLength < 0x10 || version == 0xffff || version == 0) {
        EHCI_Log("invalid EHCI capability block");
        return false;
    }

    if (_device)
        claimBIOSOwnership();
    if (!resetController()) {
        EHCI_Log("controller halt/reset failed");
        return false;
    }

    if (!setupAsyncSchedule()) {
        EHCI_Log("async schedule allocation failed");
        return false;
    }
    if (!setupPeriodicSchedule()) {
        EHCI_Log("periodic schedule allocation failed");
        return false;
    }

    EHCI_Log("after reset USBCMD=%08x USBSTS=%08x USBINTR=%08x CONFIGFLAG=%08x",
             opRead32(kEHCIUSBCmd), opRead32(kEHCIUSBSts),
             opRead32(kEHCIUSBIntr), opRead32(kEHCIConfigFlag));

    /*
     * When the controller advertises 64-bit addressing (HCCPARAMS bit 0), every
     * QH and qTD pointer it follows is formed as {CTRLDSSEGMENT, 32-bit value},
     * so this register supplies the upper half of all of them. All the schedule
     * memory here is allocated below 4 GB, so the correct value is zero - but it
     * has to be written, because whatever the firmware left behind is used
     * otherwise and the controller then fetches queue heads from the wrong 4 GB
     * region. It advances nothing, reports nothing, and every qTD stays Active.
     *
     * QEMU's EHCI does not set the 64-bit bit, so this is invisible there and
     * only shows up on real hardware - Intel PCH parts do set it.
     */
    if (_hccParams & kEHCIHCCParams64Bit) {
        opWrite32(kEHCICtrlDSegment, 0);
        EHCI_Log("64-bit capable, CTRLDSSEGMENT=%08x", opRead32(kEHCICtrlDSegment));
    }

    opWrite32(kEHCIConfigFlag, 1);
    if (!runController(true)) {
        EHCI_Log("controller failed to run");
        return false;
    }
    enablePeriodicSchedule(true);

    // with port power control the ports leave reset unpowered and never see a connect
    for (UInt32 p = 1; p <= _rootHubPorts; p++) {
        UInt32 st = portRead32(p);
        if (!(st & kEHCIPortSCPower))
            portWrite32(p, (st & ~kEHCIPortSCChangeMask) | kEHCIPortSCPower);
    }
    IOSleep(20);

    _uimInitialized = true;
    _enumRunning = true;
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start((thread_continue_t)&AppleUSBEHCI::enumThreadEntry,
                            this, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        EHCI_Log("failed to start enumeration thread");
    }

    registerService();
    EHCI_Log("started");
    return true;
}

void AppleUSBEHCI::stop(IOService *provider)
{
    _enumRunning = false;
    UIMFinalize();
    super::stop(provider);
}

void AppleUSBEHCI::free()
{
    if (_transferLock) {
        IOLockFree(_transferLock);
        _transferLock = NULL;
    }
    OSSafeReleaseNULL(_bulkDMA);
    releaseHardwareResources();
    super::free();
}

// soc ehci blocks only answer 32-bit reads, so narrow reads come out of the word
UInt8 AppleUSBEHCI::capRead8(UInt32 offset)
{
    UInt32 word = *(volatile UInt32 *)(_capRegs + (offset & ~3U));
    return (UInt8)(word >> ((offset & 3U) * 8));
}

UInt16 AppleUSBEHCI::capRead16(UInt32 offset)
{
    UInt32 word = *(volatile UInt32 *)(_capRegs + (offset & ~3U));
    return (UInt16)(word >> ((offset & 2U) * 8));
}

UInt32 AppleUSBEHCI::capRead32(UInt32 offset)
{
    return *(volatile UInt32 *)(_capRegs + offset);
}

UInt32 AppleUSBEHCI::opRead32(UInt32 offset)
{
    return *(volatile UInt32 *)(_opRegs + offset);
}

void AppleUSBEHCI::opWrite32(UInt32 offset, UInt32 value)
{
    // descriptors written through the write-combine alias must land first
    usbDMAWriteBarrier();
    *(volatile UInt32 *)(_opRegs + offset) = value;
    /* Full barrier after an MMIO write. __sync_synchronize() rather than
     * a bare mfence so this controller also builds for arm64, where
     * EHCI/OHCI are common on-SoC. */
    __sync_synchronize();
}

bool AppleUSBEHCI::mapEHCIRegisters(IOPCIDevice *provider)
{
    if (!provider)
        return false;

    IOMemoryMap *map = provider->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (!map) {
        IODeviceMemory *range = provider->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        if (range && range->getLength())
            map = range->map(kIOMapAnywhere);
    }

    if (!map) {
        OSData *assigned = OSDynamicCast(OSData, provider->copyProperty(kAssignedAddrKey));
        if (assigned) {
            const UInt8 *bytes = (const UInt8 *)assigned->getBytesNoCopy();
            UInt32 length = (UInt32)assigned->getLength();
            for (UInt32 off = 0; off + sizeof(IOPCIPhysicalAddress) <= length;
                 off += sizeof(IOPCIPhysicalAddress)) {
                const IOPCIPhysicalAddress *addr =
                    (const IOPCIPhysicalAddress *)(bytes + off);
                if (addr->physHi.s.registerNum != kIOPCIConfigBaseAddress0)
                    continue;
                if (addr->physHi.s.space == 1)
                    continue;

                UInt64 base = ((UInt64)addr->physMid << 32) | addr->physLo;
                UInt64 size = ((UInt64)addr->lengthHi << 32) | addr->lengthLo;
                EHCI_Log("assigned-addresses BAR0 space=%u base=0x%llx size=0x%llx",
                         addr->physHi.s.space, (unsigned long long)base,
                         (unsigned long long)size);
                if (!base)
                    continue;
                if (size < 0x1000)
                    size = 0x1000;

                _barDesc = IOMemoryDescriptor::withPhysicalAddress(
                    (IOPhysicalAddress)base, (IOByteCount)size,
                    kIODirectionNone | kIOMemoryMapperNone);
                if (_barDesc)
                    map = _barDesc->map(kIOMapAnywhere);
                if (map)
                    break;
                if (_barDesc) {
                    _barDesc->release();
                    _barDesc = NULL;
                }
            }
            assigned->release();
        }
    }

    if (!map) {
        UInt16 savedCmd = provider->configRead16(kIOPCIConfigCommand);
        UInt32 savedBar0 = provider->configRead32(kIOPCIConfigBaseAddress0);
        UInt32 savedBar1 = provider->configRead32(kIOPCIConfigBaseAddress1);
        bool is64 = (savedBar0 & 0x6U) == 0x4U;
        UInt64 base = 0;
        if (!(savedBar0 & 1U) && (savedBar0 & ~0x0fU) && savedBar0 != 0xffffffffU) {
            base = savedBar0 & ~0x0fULL;
            if (is64)
                base |= ((UInt64)savedBar1 << 32);
        }

        provider->configWrite16(kIOPCIConfigCommand, savedCmd & ~(UInt16)0x2);
        provider->configWrite32(kIOPCIConfigBaseAddress0, 0xffffffffU);
        UInt32 sizeMaskLo = provider->configRead32(kIOPCIConfigBaseAddress0);
        UInt32 sizeMaskHi = 0xffffffffU;
        if (is64) {
            provider->configWrite32(kIOPCIConfigBaseAddress1, 0xffffffffU);
            sizeMaskHi = provider->configRead32(kIOPCIConfigBaseAddress1);
        }
        provider->configWrite32(kIOPCIConfigBaseAddress0, savedBar0);
        if (is64)
            provider->configWrite32(kIOPCIConfigBaseAddress1, savedBar1);

        UInt64 mask = ((UInt64)sizeMaskHi << 32) | (sizeMaskLo & ~0x0fULL);
        UInt64 size = mask ? (~mask + 1) : 0;
        EHCI_Log("BAR0 sizing: saved=%08x:%08x is64=%u mask=%08x:%08x size=0x%llx",
                 savedBar1, savedBar0, is64, sizeMaskHi, sizeMaskLo,
                 (unsigned long long)size);

        if (!size || size > 0x1000000ULL)
            size = 0x1000;

        if (!base) {
            base = (EHCI_MMIO32_FALLBACK_BASE + (size - 1)) & ~(size - 1);
            provider->configWrite32(kIOPCIConfigBaseAddress0,
                                    (UInt32)(base & 0xfffffff0U) | (savedBar0 & 0x0fU));
            if (is64)
                provider->configWrite32(kIOPCIConfigBaseAddress1, (UInt32)(base >> 32));
            EHCI_Log("assigned fallback BAR0 base=0x%llx size=0x%llx",
                     (unsigned long long)base, (unsigned long long)size);
        }

        provider->configWrite16(kIOPCIConfigCommand, savedCmd | 0x2 | 0x4);
        _barDesc = IOMemoryDescriptor::withPhysicalAddress(
            (IOPhysicalAddress)base, (IOByteCount)size,
            kIODirectionNone | kIOMemoryMapperNone);
        if (_barDesc)
            map = _barDesc->map(kIOMapAnywhere);
    }

    if (!map) {
        UInt32 bar0 = provider->configRead32(kIOPCIConfigBaseAddress0);
        if (!(bar0 & 1U) && (bar0 & ~0x0fU) && bar0 != 0xffffffffU) {
            UInt64 base = bar0 & ~0x0fULL;
            if ((bar0 & 0x6U) == 0x4U)
                base |= ((UInt64)provider->configRead32(kIOPCIConfigBaseAddress1) << 32);
            _barDesc = IOMemoryDescriptor::withPhysicalAddress(
                (IOPhysicalAddress)base, 0x1000, kIODirectionNone | kIOMemoryMapperNone);
            if (_barDesc)
                map = _barDesc->map(kIOMapAnywhere);
            EHCI_Log("config BAR0 fallback base=0x%llx map=%p",
                     (unsigned long long)base, map);
        }
    }

    if (!map)
        return false;

    _deviceBase = map;
    _capRegs = (volatile UInt8 *)map->getVirtualAddress();
    _capLength = capRead8(kEHCICapLength);
    _opRegs = _capRegs + _capLength;
    EHCI_Log("mapped BAR0 virt=%p len=%llu caplen=%u",
             _capRegs, (unsigned long long)map->getLength(), _capLength);
    return true;
}

bool AppleUSBEHCI::mapPlatformRegisters(IOService *provider)
{
    IOMemoryMap *map = provider->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
    if (!map)
        return false;

    _deviceBase = map;
    _capRegs = (volatile UInt8 *)map->getVirtualAddress();
    _capLength = capRead8(kEHCICapLength);
    _opRegs = _capRegs + _capLength;
    EHCI_Log("mapped platform regs phys=%llx virt=%p len=%llu caplen=%u",
             (unsigned long long)map->getPhysicalAddress(), _capRegs,
             (unsigned long long)map->getLength(), _capLength);
    return true;
}

void AppleUSBEHCI::claimBIOSOwnership(void)
{
    UInt32 hcc = capRead32(kEHCIHCCParams);
    UInt8 eecp = EHCI_HCC_EECP(hcc);
    if (!eecp || eecp < 0x40)
        return;

    for (UInt8 off = eecp; off; ) {
        UInt32 cap = _device->configRead32(off);
        UInt8 capId = cap & 0xffU;
        UInt8 next = (cap >> 8) & 0xffU;
        if (capId == 1) {
            EHCI_Log("legacy support cap @%02x value=%08x", off, cap);
            if (cap & (1U << 16)) {
                _device->configWrite32(off, cap | (1U << 24));
                for (int i = 0; i < 100; i++) {
                    cap = _device->configRead32(off);
                    if (!(cap & (1U << 16)) && (cap & (1U << 24)))
                        break;
                    IOSleep(10);
                }
                EHCI_Log("legacy support after handoff value=%08x", _device->configRead32(off));
            }
            if (next && next >= 0x40)
                off = next;
            else
                break;
        } else {
            if (next && next >= 0x40)
                off = next;
            else
                break;
        }
    }
}

bool AppleUSBEHCI::haltController(void)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    cmd &= ~(kEHCIUSBCmdRunStop | kEHCIUSBCmdAsyncEnable | kEHCIUSBCmdPeriodicEnable);
    opWrite32(kEHCIUSBCmd, cmd);
    opWrite32(kEHCIUSBIntr, 0);

    for (int i = 0; i < 100; i++) {
        if (opRead32(kEHCIUSBSts) & kEHCIUSBStsHalted)
            return true;
        IOSleep(10);
    }
    return false;
}

bool AppleUSBEHCI::resetController(void)
{
    if (!haltController())
        return false;

    UInt32 cmd = opRead32(kEHCIUSBCmd);
    opWrite32(kEHCIUSBCmd, cmd | kEHCIUSBCmdHCReset);
    for (int i = 0; i < 100; i++) {
        if (!(opRead32(kEHCIUSBCmd) & kEHCIUSBCmdHCReset))
            return true;
        IOSleep(10);
    }
    return false;
}

bool AppleUSBEHCI::setupAsyncSchedule(void)
{
    _asyncQHMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryUnshared | kIODirectionInOut, kEHCIPageSize,
        0x00000000fffff000ULL);
    if (!_asyncQHMem || _asyncQHMem->prepare() != kIOReturnSuccess)
        return false;

    _asyncQH = (EHCIAsyncQueueHeadPtr)usbDMAAlias(_asyncQHMem, _dmaCoherent, &_asyncQHMap);
    if (!_asyncQH)
        return false;
    _asyncQHPhys = (USBPhysicalAddress32)_asyncQHMem->getPhysicalAddress();
    bzero(_asyncQH, kEHCIPageSize);
    EHCIGeneralTransferDescriptorSharedPtr stop =
        (EHCIGeneralTransferDescriptorSharedPtr)((UInt8 *)_asyncQH + kEHCIStopQTDOffset);
    stop->nextTD = HostToUSBLong(kEHCIqTDTerminate);
    stop->altTD = HostToUSBLong(kEHCIqTDTerminate);

    _qTDMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryUnshared | kIODirectionInOut, kEHCIPageSize,
        0x00000000fffff000ULL);
    if (!_qTDMem || _qTDMem->prepare() != kIOReturnSuccess)
        return false;

    _qTDPool = (EHCIGeneralTransferDescriptorSharedPtr)usbDMAAlias(_qTDMem, _dmaCoherent, &_qTDMap);
    if (!_qTDPool)
        return false;
    _qTDPoolPhys = (USBPhysicalAddress32)_qTDMem->getPhysicalAddress();
    bzero(_qTDPool, kEHCIPageSize);

    _asyncQH->horizLinkPtr = HostToUSBLong((_asyncQHPhys & kEHCILinkPointerMask) | kEHCILinkTypeQH);
    _asyncQH->endpointCaps = HostToUSBLong(kEHCIQHHead | kEHCIQHDTC |
                                           kEHCIQHEndpointSpeedHigh |
                                           (64U << kEHCIQHMaxPacketShift));
    _asyncQH->endpointSplitCaps = 0;
    _asyncQH->currentqTDPtr = 0;
    _asyncQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    opWrite32(kEHCIAsyncListAddr, _asyncQHPhys & kEHCILinkPointerMask);
    EHCI_Log("async schedule QH virt=%p phys=%08x qTD virt=%p phys=%08x ASYNCLISTADDR=%08x",
             _asyncQH, _asyncQHPhys, _qTDPool, _qTDPoolPhys, opRead32(kEHCIAsyncListAddr));
    return true;
}

bool AppleUSBEHCI::setupPeriodicSchedule(void)
{
    _periodicListMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        kEHCIPageSize, 0x00000000fffff000ULL);
    _intrQHMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        kEHCIPageSize, 0x00000000fffff000ULL);
    _intrTDMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        kEHCIPageSize, 0x00000000fffff000ULL);
    if (!_periodicListMem || !_intrQHMem || !_intrTDMem)
        return false;
    if (_periodicListMem->prepare() != kIOReturnSuccess ||
        _intrQHMem->prepare() != kIOReturnSuccess ||
        _intrTDMem->prepare() != kIOReturnSuccess)
        return false;

    _periodicList = (volatile USBPhysicalAddress32 *)usbDMAAlias(_periodicListMem, _dmaCoherent,
                                                                 &_periodicListMap);
    _periodicListPhys = (USBPhysicalAddress32)_periodicListMem->getPhysicalAddress();
    _intrQH = (EHCIQueueHeadSharedPtr)usbDMAAlias(_intrQHMem, _dmaCoherent, &_intrQHMap);
    _intrQHPhys = (USBPhysicalAddress32)_intrQHMem->getPhysicalAddress();
    _intrTDPool = (EHCIGeneralTransferDescriptorSharedPtr)usbDMAAlias(_intrTDMem, _dmaCoherent,
                                                                     &_intrTDMap);
    if (!_periodicList || !_intrQH || !_intrTDPool)
        return false;
    _intrTDPoolPhys = (USBPhysicalAddress32)_intrTDMem->getPhysicalAddress();
    bzero((void *)_periodicList, kEHCIPageSize);
    bzero(_intrQH, kEHCIPageSize);
    bzero(_intrTDPool, kEHCIPageSize);

    for (UInt32 i = 0; i < kEHCIFrameListEntries; i++)
        _periodicList[i] = HostToUSBLong((_intrQHPhys & kEHCILinkPointerMask) | kEHCILinkTypeQH);

    _intrQH->horizLinkPtr = HostToUSBLong(kEHCILinkTerminate);
    _intrQH->endpointCaps = HostToUSBLong(kEHCIQHEndpointSpeedHigh | (8U << kEHCIQHMaxPacketShift));
    _intrQH->endpointSplitCaps = HostToUSBLong(1U << kEHCIQHMultShift);
    _intrQH->currentqTDPtr = 0;
    _intrQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _intrQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _intrQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    opWrite32(kEHCIPeriodicListBase, _periodicListPhys);
    EHCI_Log("periodic schedule fl=%08x intrQH=%08x intrTD=%08x",
             _periodicListPhys, _intrQHPhys, _intrTDPoolPhys);
    return true;
}

// one poll step: spin for the first few ms so a completion shows up within microseconds, then sleep
static inline void ehciPollStep(UInt64 *waitedUs)
{
    if (*waitedUs < 4000) {
        IODelay(10);
        *waitedUs += 10;
    } else {
        IOSleep(1);
        *waitedUs += 1000;
    }
}

bool AppleUSBEHCI::enableAsyncSchedule(bool enable)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    if (enable)
        cmd |= kEHCIUSBCmdAsyncEnable;
    else
        cmd &= ~kEHCIUSBCmdAsyncEnable;
    opWrite32(kEHCIUSBCmd, cmd);

    for (UInt64 waited = 0; waited < 1000000; ehciPollStep(&waited)) {
        bool status = (opRead32(kEHCIUSBSts) & kEHCIUSBStsAsyncStatus) != 0;
        if (status == enable)
            return true;
    }
    return false;
}

bool AppleUSBEHCI::enablePeriodicSchedule(bool enable)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    if (enable)
        cmd |= kEHCIUSBCmdPeriodicEnable;
    else
        cmd &= ~kEHCIUSBCmdPeriodicEnable;
    opWrite32(kEHCIUSBCmd, cmd);

    for (UInt64 waited = 0; waited < 1000000; ehciPollStep(&waited)) {
        bool status = (opRead32(kEHCIUSBSts) & kEHCIUSBStsPeriodicStatus) != 0;
        if (status == enable)
            return true;
    }
    return false;
}

bool AppleUSBEHCI::runController(bool run)
{
    UInt32 cmd = opRead32(kEHCIUSBCmd);
    cmd &= ~(UInt32)0x0c;
    cmd |= kEHCIUSBCmdFrameListSize1024;
    if (run)
        cmd |= kEHCIUSBCmdRunStop;
    else
        cmd &= ~kEHCIUSBCmdRunStop;
    opWrite32(kEHCIUSBCmd, cmd);

    for (UInt64 waited = 0; waited < 1000000; ehciPollStep(&waited)) {
        bool halted = (opRead32(kEHCIUSBSts) & kEHCIUSBStsHalted) != 0;
        if (halted != run)
            return true;
    }
    return false;
}

/*
 * Every qTD pointer the controller follows has its low 5 bits reserved, so a
 * qTD must start on a 32-byte boundary. The structure itself is 52 bytes (13
 * dwords: the 8 hardware ones plus the five extended 64-bit buffer pointers),
 * so spacing the pool by sizeof() puts every qTD after the first at an address
 * the controller silently rounds down into the middle of its predecessor - it
 * then finds an inactive descriptor there and the queue stops without error.
 */
#define kEHCIqTDStride 64U

EHCIGeneralTransferDescriptorSharedPtr AppleUSBEHCI::qTDAt(UInt32 index)
{
    if (!_qTDPool || index >= (kEHCIPageSize / kEHCIqTDStride))
        return NULL;
    return (EHCIGeneralTransferDescriptorSharedPtr)((UInt8 *)_qTDPool +
                                                    index * kEHCIqTDStride);
}

USBPhysicalAddress32 AppleUSBEHCI::qTDPhys(UInt32 index)
{
    return _qTDPoolPhys + index * kEHCIqTDStride;
}

void AppleUSBEHCI::setQTDBuffer(EHCIGeneralTransferDescriptorSharedPtr qtd,
                                USBPhysicalAddress32 phys, UInt32 length)
{
    UInt32 addr = phys;
    UInt32 end = addr + length;
    UInt32 page = (addr & 0xfffff000U) + 0x1000U;

    for (int i = 0; i < 5; i++) {
        qtd->bufferPtr[i] = 0;
        qtd->extBufferPtr[i] = 0;
    }

    if (!length)
        return;

    qtd->bufferPtr[0] = HostToUSBLong(addr);
    for (int i = 1; i < 5 && page < end; i++, page += 0x1000U)
        qtd->bufferPtr[i] = HostToUSBLong(page);
}

void AppleUSBEHCI::fillQTD(EHCIGeneralTransferDescriptorSharedPtr qtd,
                           USBPhysicalAddress32 next, UInt32 pid, UInt32 dataToggle,
                           USBPhysicalAddress32 buffer, UInt32 length,
                           bool interruptOnComplete)
{
    bzero(qtd, sizeof(*qtd));
    qtd->nextTD = HostToUSBLong(next ? next : kEHCIqTDTerminate);
    qtd->altTD = HostToUSBLong(kEHCIqTDTerminate);
    setQTDBuffer(qtd, buffer, length);

    UInt32 token = kEHCIqTDStatusActive | pid | (3U << kEHCIqTDCerrShift) |
                   ((length & 0x7fffU) << kEHCIqTDBytesShift);
    if (dataToggle)
        token |= kEHCIqTDDataToggle;
    if (interruptOnComplete)
        token |= kEHCIqTDIOC;
    qtd->flags = HostToUSBLong(token);
}

// every transfer reprograms the one async queue head, so callers take turns
namespace {
struct EHCITransferGuard {
    IOLock *lock;
    explicit EHCITransferGuard(IOLock *l) : lock(l) { if (lock) IOLockLock(lock); }
    // a control or bulk caller is counted while it waits, so interrupt polling can step aside for it
    EHCITransferGuard(IOLock *l, volatile SInt32 *waiters) : lock(l)
    {
        OSIncrementAtomic(waiters);
        if (lock)
            IOLockLock(lock);
        OSDecrementAtomic(waiters);
    }
    ~EHCITransferGuard() { if (lock) IOLockUnlock(lock); }
};
}

IOReturn AppleUSBEHCI::waitForQTD(EHCIGeneralTransferDescriptorSharedPtr qtd,
                                  UInt32 timeoutMs)
{
    for (UInt64 waited = 0; waited < (UInt64)timeoutMs * 1000; ehciPollStep(&waited)) {
        UInt32 token = USBToHostLong(qtd->flags);
        if (!(token & kEHCIqTDStatusActive)) {
            if (token & kEHCIqTDStatusHalted)
                return kIOReturnIOError;
            return kIOReturnSuccess;
        }
    }
    return kIOReturnTimeout;
}

// the speed bits for a queue head, and the control-endpoint flag a full- or low-speed control endpoint needs
UInt32 AppleUSBEHCI::qhSpeedCaps(USBDeviceAddress address, bool control)
{
    switch (_addrSpeed[address & 0x7fU]) {
    case kUSBDeviceSpeedLow:
        return kEHCIQHEndpointSpeedLow | (control ? kEHCIQHControlEndpoint : 0);
    case kUSBDeviceSpeedFull:
        return kEHCIQHEndpointSpeedFull | (control ? kEHCIQHControlEndpoint : 0);
    default:
        return kEHCIQHEndpointSpeedHigh;
    }
}

// the mult field and, for a split device, its transaction translator. A periodic split starts in
// microframe 0 and completes in microframes 2 to 4
UInt32 AppleUSBEHCI::qhSplitCaps(USBDeviceAddress address, bool periodic)
{
    UInt32 caps = 1U << kEHCIQHMultShift;
    UInt8 a = address & 0x7fU;
    if (_addrSpeed[a] == kUSBDeviceSpeedLow || _addrSpeed[a] == kUSBDeviceSpeedFull) {
        caps |= ((UInt32)_addrTTHub[a] << kEHCIQHHubAddrShift) | ((UInt32)_addrTTPort[a] << kEHCIQHPortShift);
        if (periodic)
            caps |= 0x01U | (0x1cU << kEHCIQHCMaskShift);
    }
    return caps;
}

IOReturn AppleUSBEHCI::controlTransfer(USBDeviceAddress address,
                                       IOUSBDevRequest *request)
{
    EHCITransferGuard guard(_transferLock, &_asyncWaiters);
    // checked under the lock: a request can wait here while the device is removed
    if ((address & 0x7fU) && _addrState[address & 0x7fU] == kEHCIAddrFree)
        return kIOReturnNoDevice;
    if (!_asyncQH || !_qTDPool || !request)
        return kIOReturnNotReady;
    if (request->wLength && !request->pData)
        return kIOReturnBadArgument;

    IOBufferMemoryDescriptor *setupMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, 8,
        0x00000000ffffffffULL);
    if (!setupMem || setupMem->prepare() != kIOReturnSuccess) {
        if (setupMem)
            setupMem->release();
        return kIOReturnNoMemory;
    }

    UInt8 *setup = (UInt8 *)setupMem->getBytesNoCopy();
    setup[0] = request->bmRequestType;
    setup[1] = request->bRequest;
    setup[2] = request->wValue & 0xff;
    setup[3] = request->wValue >> 8;
    setup[4] = request->wIndex & 0xff;
    setup[5] = request->wIndex >> 8;
    setup[6] = request->wLength & 0xff;
    setup[7] = request->wLength >> 8;

    IOBufferMemoryDescriptor *dataMem = NULL;
    UInt8 *data = NULL;
    UInt32 dataLength = request->wLength;
    bool dataIn = (request->bmRequestType & 0x80) != 0;

    if (dataLength) {
        dataMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
            dataLength, 0x00000000ffffffffULL);
        if (!dataMem || dataMem->prepare() != kIOReturnSuccess) {
            if (dataMem)
                dataMem->release();
            setupMem->complete();
            setupMem->release();
            return kIOReturnNoMemory;
        }
        data = (UInt8 *)dataMem->getBytesNoCopy();
        if (dataIn)
            bzero(data, dataLength);
        else
            bcopy(request->pData, data, dataLength);
    }

    EHCIGeneralTransferDescriptorSharedPtr setupTD = qTDAt(0);
    EHCIGeneralTransferDescriptorSharedPtr dataTD = qTDAt(1);
    EHCIGeneralTransferDescriptorSharedPtr statusTD = qTDAt(2);
    USBPhysicalAddress32 setupTDPhys = qTDPhys(0);
    USBPhysicalAddress32 dataTDPhys = qTDPhys(1);
    USBPhysicalAddress32 statusTDPhys = qTDPhys(2);

    usbDMASync(setupMem, _dmaCoherent);
    usbDMASync(dataMem, _dmaCoherent);
    fillQTD(setupTD, dataLength ? dataTDPhys : statusTDPhys, kEHCIqTDPIDSetup, 0,
            (USBPhysicalAddress32)setupMem->getPhysicalAddress(), 8, false);
    if (dataLength) {
        fillQTD(dataTD, statusTDPhys, dataIn ? kEHCIqTDPIDIn : kEHCIqTDPIDOut, 1,
                (USBPhysicalAddress32)dataMem->getPhysicalAddress(), dataLength, false);
    } else {
        bzero(dataTD, sizeof(*dataTD));
    }
    fillQTD(statusTD, 0, dataIn ? kEHCIqTDPIDOut : kEHCIqTDPIDIn, 1, 0, 0, true);

    UInt32 maxPacket0 = _addrMaxPacket[address & 0x7fU] ? _addrMaxPacket[address & 0x7fU] : 64U;
    _asyncQH->endpointCaps = HostToUSBLong(kEHCIQHHead | kEHCIQHDTC |
                                           qhSpeedCaps(address, true) |
                                           ((UInt32)address & 0x7fU) |
                                           (maxPacket0 << kEHCIQHMaxPacketShift));
    /*
     * Mult must be non-zero: EHCI 3.6.2 defines a value of zero as "do not
     * execute transactions for this queue head", so leaving it clear lets the
     * controller retire whatever qTD is already in the overlay and then stall
     * before it ever advances to the next one.
     */
    _asyncQH->endpointSplitCaps = HostToUSBLong(qhSplitCaps(address, false));
    _asyncQH->currentqTDPtr = 0;
    _asyncQH->nextqTDPtr = HostToUSBLong(setupTDPhys);
    _asyncQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = 0;
    for (int i = 0; i < 5; i++) {
        _asyncQH->bufferPtr[i] = 0;
        _asyncQH->extBufferPtr[i] = 0;
    }

    if (!runController(true)) {
        EHCI_Log("control transfer: controller failed to run");
        request->wLenDone = 0;
        if (dataMem) {
            dataMem->complete();
            dataMem->release();
        }
        setupMem->complete();
        setupMem->release();
        return kIOReturnTimeout;
    }
    opWrite32(kEHCIConfigFlag, 1);

    IOReturn ret = enableAsyncSchedule(true) ? waitForQTD(statusTD, 1000)
                                             : kIOReturnTimeout;
    enableAsyncSchedule(false);

    UInt32 setupToken = USBToHostLong(setupTD->flags);
    UInt32 dataToken = dataLength ? USBToHostLong(dataTD->flags) : 0;
    UInt32 statusToken = USBToHostLong(statusTD->flags);
    if (ret == kIOReturnSuccess &&
        ((setupToken | dataToken | statusToken) & kEHCIqTDStatusHalted))
        ret = kIOReturnIOError;

    request->wLenDone = 0;
    if (ret == kIOReturnSuccess && dataLength) {
        UInt32 remaining = (dataToken & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift;
        request->wLenDone = dataLength - remaining;
        if (dataIn && request->wLenDone) {
            usbDMASync(dataMem, _dmaCoherent);
            bcopy(data, request->pData, request->wLenDone);
        }
    } else if (ret == kIOReturnSuccess) {
        request->wLenDone = 0;
    }

    // the enum thread polls every hub port with GET_PORT_STATUS, so successful ones stay quiet
    if (ret != kIOReturnSuccess || request->bmRequestType != 0xA3 || request->bRequest != kUSBRqGetStatus)
        EHCI_Log("control addr=%u req=%u type=%02x len=%u ret=%08x done=%u td=%08x/%08x/%08x",
                 address, request->bRequest, request->bmRequestType, request->wLength,
                 ret, request->wLenDone, setupToken, dataToken, statusToken);

    _asyncQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    if (dataMem) {
        dataMem->complete();
        dataMem->release();
    }
    setupMem->complete();
    setupMem->release();
    return ret;
}

IOReturn AppleUSBEHCI::interruptTransfer(IOMemoryDescriptor *buffer,
                                         USBDeviceAddress address,
                                         Endpoint *endpoint, UInt32 length, UInt32 *done)
{
    // An interrupt read holds the lock while it waits out a NAK, and a few HID pollers back to back
    // kept enumeration, hub polling and device setup waiting for seconds. Let a waiting control or
    // bulk transfer go first, for at most 100 ms
    for (int i = 0; _asyncWaiters > 0 && i < 100; i++)
        IOSleep(1);
    EHCITransferGuard guard(_transferLock);
    // checked under the lock: a request can wait here while the device is removed
    if ((address & 0x7fU) && _addrState[address & 0x7fU] == kEHCIAddrFree)
        return kIOReturnNoDevice;
    if (!_intrQH || !_intrTDPool || !buffer || !endpoint)
        return kIOReturnBadArgument;
    if (endpoint->direction != kUSBIn || endpoint->transferType != kUSBInterrupt)
        return kIOReturnUnsupported;

    if (!length)
        return kIOReturnBadArgument;
    if (length > endpoint->maxPacketSize && endpoint->maxPacketSize)
        length = endpoint->maxPacketSize;

    IOBufferMemoryDescriptor *dataMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        length, 0x00000000ffffffffULL);
    if (!dataMem || dataMem->prepare() != kIOReturnSuccess) {
        if (dataMem)
            dataMem->release();
        return kIOReturnNoMemory;
    }
    bzero(dataMem->getBytesNoCopy(), length);
    usbDMASync(dataMem, _dmaCoherent);

    EHCIGeneralTransferDescriptorSharedPtr td = &_intrTDPool[0];
    USBPhysicalAddress32 tdPhys = _intrTDPoolPhys;
    UInt8 epNum = endpoint->number & 0x0fU;
    UInt8 toggle = _intrDataToggle[address & 0x7fU][epNum];

    fillQTD(td, 0, kEHCIqTDPIDIn, toggle, (USBPhysicalAddress32)dataMem->getPhysicalAddress(),
            length, true);

    _intrQH->endpointCaps = HostToUSBLong(((UInt32)address & 0x7fU) |
                                          ((UInt32)epNum << 8) |
                                          qhSpeedCaps(address, false) |
                                          ((UInt32)(endpoint->maxPacketSize ? endpoint->maxPacketSize : 8)
                                           << kEHCIQHMaxPacketShift));
    _intrQH->endpointSplitCaps = HostToUSBLong(qhSplitCaps(address, true));
    _intrQH->currentqTDPtr = 0;
    _intrQH->nextqTDPtr = HostToUSBLong(tdPhys);
    _intrQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _intrQH->qTDFlags = 0;
    for (int i = 0; i < 5; i++) {
        _intrQH->bufferPtr[i] = 0;
        _intrQH->extBufferPtr[i] = 0;
    }
    usbDMAWriteBarrier();

    IOReturn ret = waitForQTD(td, 20);
    UInt32 token = USBToHostLong(td->flags);
    _intrQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _intrQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    if (ret == kIOReturnTimeout) {
        ret = kIOUSBTransactionTimeout;
    } else if (ret == kIOReturnSuccess && (token & kEHCIqTDStatusHalted)) {
        ret = kIOReturnIOError;
    } else if (ret == kIOReturnSuccess) {
        UInt32 remaining = (token & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift;
        UInt32 moved = length - remaining;
        if (moved) {
            usbDMASync(dataMem, _dmaCoherent);
            buffer->writeBytes(0, dataMem->getBytesNoCopy(), moved);
            _intrDataToggle[address & 0x7fU][epNum] ^= 1;
            *done = moved;
        } else {
            ret = kIOUSBTransactionTimeout;
        }
    }

    dataMem->complete();
    dataMem->release();
    return ret;
}

#define kEHCIBulkBytesPerTD 16384U

// The qTD pool is one page of 32-byte-aligned slots, so this is how many
// transfers can be queued at once.
static const UInt32 kEHCIBulkMaxTDs = kEHCIPageSize / kEHCIqTDStride;
IOReturn AppleUSBEHCI::waitForBulkChain(const UInt32 *tdIndex, const UInt32 *tdLength,
                                        UInt32 count, UInt32 timeoutMs, UInt32 *movedOut)
{
    if (movedOut)
        *movedOut = 0;

    for (UInt64 waited = 0; waited < (UInt64)timeoutMs * 1000; ehciPollStep(&waited)) {
        UInt32 moved = 0;
        bool halted = false;
        bool done = false;

        if (USBToHostLong(_asyncQH->qTDFlags) & kEHCIqTDStatusHalted) {
            for (UInt32 i = 0; i < count; i++) {
                UInt32 tok = USBToHostLong(qTDAt(tdIndex[i])->flags);
                if (tok & kEHCIqTDStatusActive) {
                    break;
                }
                moved += tdLength[i] -
                    ((tok & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift);
            }
            if (movedOut) {
                *movedOut = moved;
            }
            return kIOUSBPipeStalled;
        }

        for (UInt32 i = 0; i < count; i++) {
            EHCIGeneralTransferDescriptorSharedPtr td = qTDAt(tdIndex[i]);
            UInt32 token = USBToHostLong(td->flags);

            if (token & kEHCIqTDStatusActive) {
                break;
            }

            UInt32 remaining = (token & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift;
            moved += tdLength[i] - remaining;

            if (token & kEHCIqTDStatusHalted) {
                halted = true;
                done = true;
                break;
            }
            // a short packet ends the transfer, the qTDs behind it stay untouched
            if (remaining || i == count - 1) {
                done = true;
                break;
            }
        }

        if (done) {
            if (movedOut)
                *movedOut = moved;
            return halted ? kIOUSBPipeStalled : kIOReturnSuccess;
        }
    }
    return kIOReturnTimeout;
}

// the client's pages go straight into the qTDs: no bounce copy, no contiguous allocation.
// _bulkDMA is set up on the caller's buffer and stays so until the transfer is done
bool AppleUSBEHCI::buildDirectChain(IOMemoryDescriptor *buffer, UInt32 length, UInt32 maxPacket,
                                    bool isWrite, UInt32 *tdIndex, UInt32 *tdLength, UInt32 *tdCount)
{
    struct Seg { UInt32 addr, len; };
    enum { kMaxSegs = 288 };
    Seg segs[kMaxSegs];
    UInt32 nseg = 0;

    if (!_bulkDMA) {
        _bulkDMA = IODMACommand::withSpecification(kIODMACommandOutputHost32, 32, 0,
                                                   IODMACommand::kMapped);
        if (!_bulkDMA)
            return false;
    }
    // completing the command copies the prepared range back from its bounce pages: prepare only the bytes
    // asked for, and start a read from the caller's own, so past a short packet the buffer stays as it was
    if (_bulkDMA->setMemoryDescriptor(buffer, false) != kIOReturnSuccess)
        return false;
    if (_bulkDMA->prepare(0, length) != kIOReturnSuccess) {
        _bulkDMA->clearMemoryDescriptor(true);
        return false;
    }
    if (!isWrite && _bulkDMA->synchronize(kIODirectionOut) != kIOReturnSuccess) {
        _bulkDMA->complete(true, false);
        _bulkDMA->clearMemoryDescriptor(true);
        return false;
    }

    UInt64 off = 0;
    while (off < length) {
        IODMACommand::Segment32 seg;
        UInt32 n = 1;
        if (_bulkDMA->gen32IOVMSegments(&off, &seg, &n) != kIOReturnSuccess || n != 1 ||
            !seg.fLength || nseg == kMaxSegs) {
            _bulkDMA->clearMemoryDescriptor(true);
            return false;
        }
        // neighbours that touch are one run
        if (nseg && segs[nseg - 1].addr + segs[nseg - 1].len == seg.fIOVMAddr &&
            (UInt64)segs[nseg - 1].len + seg.fLength < 0x10000000ULL) {
            segs[nseg - 1].len += (UInt32)seg.fLength;
        } else {
            segs[nseg].addr = (UInt32)seg.fIOVMAddr;
            segs[nseg].len = (UInt32)seg.fLength;
            nseg++;
        }
    }

    // a qTD holds five page pointers: the first may start anywhere in its page, a later one must
    // start on a page boundary. A qTD that is not the last must end on a packet boundary.
    UInt32 si = 0, so = 0, remaining = length, n = 0;
    while (remaining) {
        if (n == kEHCIBulkMaxTDs)
            goto fail;
        UInt32 ptr[5], np = 0, bytes = 0;
        UInt32 ci = si, co = so;
        while (ci < nseg && np < 5) {
            UInt32 a = segs[ci].addr + co;
            UInt32 l = segs[ci].len - co;
            UInt32 inPage = 0x1000U - (a & 0xfffU);
            if (np && (a & 0xfffU))
                break;
            if (l > inPage)
                l = inPage;
            ptr[np++] = a;
            bytes += l;
            co += l;
            if (co == segs[ci].len) { ci++; co = 0; }
            if (l < inPage)
                break;
        }
        if (bytes > remaining)
            bytes = remaining;
        if (bytes < remaining && (bytes % maxPacket)) {
            bytes -= bytes % maxPacket;
            if (!bytes)
                goto fail;
        }
        // advance the cursor by exactly bytes
        {
            UInt32 left = bytes;
            while (left) {
                UInt32 avail = segs[si].len - so;
                UInt32 take = left < avail ? left : avail;
                so += take;
                left -= take;
                if (so == segs[si].len) { si++; so = 0; }
            }
        }
        {
            bool last = (bytes == remaining);
            EHCIGeneralTransferDescriptorSharedPtr qtd = qTDAt(n);
            bzero(qtd, sizeof(*qtd));
            qtd->nextTD = HostToUSBLong(last ? kEHCIqTDTerminate : qTDPhys(n + 1));
            qtd->altTD = HostToUSBLong(_asyncQHPhys + kEHCIStopQTDOffset);
            UInt32 pages = ((ptr[0] & 0xfffU) + bytes + 0xfffU) >> 12;
            for (UInt32 p = 0; p < pages && p < 5; p++)
                qtd->bufferPtr[p] = HostToUSBLong(ptr[p]);
            qtd->flags = HostToUSBLong(kEHCIqTDStatusActive |
                                       (isWrite ? kEHCIqTDPIDOut : kEHCIqTDPIDIn) |
                                       (3U << kEHCIqTDCerrShift) |
                                       ((bytes & 0x7fffU) << kEHCIqTDBytesShift) |
                                       (last ? kEHCIqTDIOC : 0));
            tdIndex[n] = n;
            tdLength[n] = bytes;
            n++;
            remaining -= bytes;
        }
    }
    *tdCount = n;
    return true;

fail:
    _bulkDMA->clearMemoryDescriptor(true);
    return false;
}

IOReturn AppleUSBEHCI::bulkTransfer(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                                    Endpoint *endpoint, bool isWrite, UInt32 length, UInt32 *done)
{
    EHCITransferGuard guard(_transferLock, &_asyncWaiters);
    // checked under the lock: a request can wait here while the device is removed
    if ((address & 0x7fU) && _addrState[address & 0x7fU] == kEHCIAddrFree)
        return kIOReturnNoDevice;
    if (!_asyncQH || !_qTDPool || !buffer || !endpoint)
        return kIOReturnBadArgument;
    if (endpoint->transferType != kUSBBulk)
        return kIOReturnUnsupported;

    if (!length && !isWrite)
        return kIOReturnBadArgument;

    UInt32 maxPacket = endpoint->maxPacketSize ? endpoint->maxPacketSize : 512;
    UInt32 tdIndex[kEHCIBulkMaxTDs];
    UInt32 tdLength[kEHCIBulkMaxTDs];
    UInt32 tdCount = 0;
    IOBufferMemoryDescriptor *dataMem = NULL;
    UInt8 *data = NULL;
    UInt8 epNum = endpoint->number & 0x0fU;
    UInt8 dirIndex = isWrite ? 1 : 0;
    UInt8 toggle = _bulkDataToggle[address & 0x7fU][epNum][dirIndex];

    // coherent controllers read and write the client's pages in place, the rest bounce.
    // a zero length write is a zero length packet: one qTD without data
    bool direct = length && _dmaCoherent &&
                  buildDirectChain(buffer, length, maxPacket, isWrite, tdIndex, tdLength, &tdCount);
    if (!direct) {
        tdCount = length ? (length + kEHCIBulkBytesPerTD - 1) / kEHCIBulkBytesPerTD : 1;
        if (tdCount > kEHCIBulkMaxTDs)
            return kIOReturnNoResources;

        dataMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, length ? length : 1,
            0x00000000ffffffffULL);
        if (!dataMem || dataMem->prepare() != kIOReturnSuccess) {
            if (dataMem)
                dataMem->release();
            return kIOReturnNoMemory;
        }

        data = (UInt8 *)dataMem->getBytesNoCopy();
        if (isWrite)
            buffer->readBytes(0, data, length);
        else
            bzero(data, length);
        usbDMASync(dataMem, _dmaCoherent);

        USBPhysicalAddress32 dataPhys = (USBPhysicalAddress32)dataMem->getPhysicalAddress();
        UInt32 offset = 0;

        for (UInt32 i = 0; i < tdCount; i++) {
            UInt32 chunk = length - offset;
            if (chunk > kEHCIBulkBytesPerTD)
                chunk = kEHCIBulkBytesPerTD;

            tdIndex[i] = i;
            tdLength[i] = chunk;

            bool last = (i == tdCount - 1);
            // The data toggle is left to the queue head (DTC=0 below), so the value
            // handed to fillQTD here is ignored by the controller.
            fillQTD(qTDAt(i), last ? 0 : qTDPhys(i + 1),
                    isWrite ? kEHCIqTDPIDOut : kEHCIqTDPIDIn, 0,
                    dataPhys + offset, chunk, last);
            qTDAt(i)->altTD = HostToUSBLong(_asyncQHPhys + kEHCIStopQTDOffset);
            offset += chunk;
        }
    }

    /*
     * DTC is deliberately not set: with it clear the queue head owns the data
     * toggle, so it carries correctly across every qTD of this transfer and is
     * read back below to seed the next one. Mult must be non-zero or the
     * controller will not issue any transactions for the queue head.
     */
    _asyncQH->endpointCaps = HostToUSBLong(kEHCIQHHead |
                                           qhSpeedCaps(address, false) |
                                           ((UInt32)address & 0x7fU) |
                                           ((UInt32)epNum << 8) |
                                           (maxPacket << kEHCIQHMaxPacketShift));
    _asyncQH->endpointSplitCaps = HostToUSBLong(qhSplitCaps(address, false));
    _asyncQH->currentqTDPtr = 0;
    _asyncQH->nextqTDPtr = HostToUSBLong(qTDPhys(0));
    _asyncQH->altqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(toggle ? kEHCIqTDDataToggle : 0);
    for (int i = 0; i < 5; i++) {
        _asyncQH->bufferPtr[i] = 0;
        _asyncQH->extBufferPtr[i] = 0;
    }
    usbDMAWriteBarrier();

    if (!runController(true)) {
        EHCI_Log("bulk transfer: controller failed to run");
        if (direct) {
            _bulkDMA->clearMemoryDescriptor(true);
        } else {
            dataMem->complete();
            dataMem->release();
        }
        return kIOReturnTimeout;
    }
    opWrite32(kEHCIConfigFlag, 1);

    UInt32 moved = 0;
    // slow sticks NAK or PING for seconds while they program flash, aborting mid-command desyncs them
    UInt32 timeoutMs = 20000 + length / 64;
    IOReturn ret = enableAsyncSchedule(true)
                       ? waitForBulkChain(tdIndex, tdLength, tdCount, timeoutMs, &moved)
                       : kIOReturnTimeout;
    bool stopped = enableAsyncSchedule(false);
    if (ret == kIOReturnTimeout && stopped) {
        // the schedule is off: the retired qTDs and the queue head's overlay of the one
        // in progress hold what moved before the timeout
        for (UInt32 i = 0; i < tdCount; i++) {
            UInt32 tok = USBToHostLong(qTDAt(tdIndex[i])->flags);
            if (tok & kEHCIqTDStatusActive) {
                if (USBToHostLong(_asyncQH->currentqTDPtr) == qTDPhys(tdIndex[i])) {
                    UInt32 left = (USBToHostLong(_asyncQH->qTDFlags) & kEHCIqTDBytesMask) >>
                                  kEHCIqTDBytesShift;
                    if (left <= tdLength[i])
                        moved += tdLength[i] - left;
                }
                break;
            }
            moved += tdLength[i] - ((tok & kEHCIqTDBytesMask) >> kEHCIqTDBytesShift);
        }
        if (moved > length)
            moved = length;
    }
    // what came in before an error is the caller's too, as the length says
    *done = moved;
    if (!direct && !isWrite && moved) {
        usbDMASync(dataMem, _dmaCoherent);
        buffer->writeBytes(0, data, moved);
    }

    if (ret == kIOReturnSuccess) {
        _bulkDataToggle[address & 0x7fU][epNum][dirIndex] =
            (USBToHostLong(_asyncQH->qTDFlags) & kEHCIqTDDataToggle) ? 1 : 0;
        if (_bulkTrace)
            EHCI_Log("bulk ok addr=%u ep=%u %s len=%u moved=%u toggle=%u->%u",
                     address, epNum, isWrite ? "OUT" : "IN", length, moved, toggle,
                     _bulkDataToggle[address & 0x7fU][epNum][dirIndex]);
    } else if (ret == kIOUSBPipeStalled) {
        _bulkDataToggle[address & 0x7fU][epNum][dirIndex] = 0;
        EHCI_Log("bulk STALL addr=%u ep=%u %s len=%u moved=%u qhFlags=%08x",
                 address, epNum, isWrite ? "OUT" : "IN", length, moved,
                 USBToHostLong(_asyncQH->qTDFlags));
    } else if (ret == kIOReturnTimeout) {
        UInt32 qhFlags = USBToHostLong(_asyncQH->qTDFlags);
        UInt32 td0     = USBToHostLong(qTDAt(0)->flags);
        EHCI_Log("bulk timeout addr=%u ep=%u %s len=%u maxpkt=%u toggle=%u "
                 "qhFlags=%08x td0=%08x qhCaps=%08x cur=%08x td0phys=%08x sts=%08x",
                 address, epNum, isWrite ? "OUT" : "IN", length,
                 (unsigned)maxPacket, toggle, qhFlags, td0,
                 USBToHostLong(_asyncQH->endpointCaps),
                 USBToHostLong(_asyncQH->currentqTDPtr), qTDPhys(0), opRead32(kEHCIUSBSts));
        // packets already sent moved the device's toggle, keep ours in step
        _bulkDataToggle[address & 0x7fU][epNum][dirIndex] = (qhFlags & kEHCIqTDDataToggle) ? 1 : 0;
        ret = kIOUSBTransactionTimeout;
    }

    _asyncQH->nextqTDPtr = HostToUSBLong(kEHCIqTDTerminate);
    _asyncQH->qTDFlags = HostToUSBLong(kEHCIqTDStatusHalted);

    if (direct) {
        _bulkDMA->clearMemoryDescriptor(true);
    } else {
        dataMem->complete();
        dataMem->release();
    }
    return ret;
}

UInt32 AppleUSBEHCI::portRead32(UInt32 port)
{
    return opRead32(kEHCIPortSCBase + (port - 1) * 4);
}

void AppleUSBEHCI::portWrite32(UInt32 port, UInt32 value)
{
    opWrite32(kEHCIPortSCBase + (port - 1) * 4, value);
}

// USB 2.0 chapter 11 hub class: descriptor type, port features and the
// wPortStatus and wPortChange bits we act on.
enum {
    kUSBHubDescriptorType         = 0x29,
    kUSBHubClassCode              = 0x09,

    kUSBHubPortFeatureReset       = 4,
    kUSBHubPortFeaturePower       = 8,
    kUSBHubPortFeatureCConnection = 16,
    kUSBHubPortFeatureCEnable     = 17,
    kUSBHubPortFeatureCSuspend    = 18,
    kUSBHubPortFeatureCOverCurrent = 19,
    kUSBHubPortFeatureCReset      = 20,

    kUSBHubPortStatusConnection   = 0x0001,
    kUSBHubPortStatusEnable       = 0x0002,
    kUSBHubPortStatusOverCurrent  = 0x0008,
    kUSBHubPortStatusPower        = 0x0100,
    kUSBHubPortStatusLowSpeed     = 0x0200,
    kUSBHubPortStatusHighSpeed    = 0x0400,

    kUSBHubPortChangeConnection   = 0x0001,
    kUSBHubPortChangeEnable       = 0x0002,
    kUSBHubPortChangeSuspend      = 0x0004,
    kUSBHubPortChangeOverCurrent  = 0x0008,
    kUSBHubPortChangeReset        = 0x0010,
};

// how often a hub port whose device fails to enumerate is retried before waiting for a new connect
#define kEHCIHubPortRetries 3

void AppleUSBEHCI::enumThreadEntry(void *arg, wait_result_t)
{
    ((AppleUSBEHCI *)arg)->enumThreadLoop();
    thread_terminate(current_thread());
}

void AppleUSBEHCI::enumThreadLoop(void)
{
    IOSleep(300);
    while (_enumRunning) {
        for (UInt32 port = 1; port <= _rootHubPorts && port < 16; port++) {
            UInt32 status = portRead32(port);
            if (status & kEHCIPortSCChangeMask)
                portWrite32(port, status);

            bool connected = (status & kEHCIPortSCConnect) != 0;
            if (connected && !_portAddress[port]) {
                enumeratePort(port);
            } else if (!connected && _portAddress[port]) {
                EHCI_Log("port %u disconnect", port);
                UInt8 a = _portAddress[port];
                _portAddress[port] = 0;
                removeDevice(a);
            }
        }

        // Nothing else watches the ports of an external hub, so every hub found is polled
        // here at the root-port cadence. Hubs set up during this pass are picked up next time
        for (UInt32 a = 1; a < 128 && _enumRunning; a++) {
            if (_addrState[a] == kEHCIAddrLive && _hubPortCount[a])
                pollHubPorts((USBDeviceAddress)a);
        }
        IOSleep(256);
    }
}

void AppleUSBEHCI::enumeratePort(UInt32 port)
{
    UInt32 status = portRead32(port);
    if (!(status & kEHCIPortSCConnect))
        return;

    if (!(status & kEHCIPortSCPower))
        portWrite32(port, (status & ~kEHCIPortSCChangeMask) | kEHCIPortSCPower);

    portWrite32(port, (portRead32(port) & ~kEHCIPortSCChangeMask) | kEHCIPortSCReset);
    IOSleep(60);
    portWrite32(port, portRead32(port) & ~(UInt32)(kEHCIPortSCReset | kEHCIPortSCChangeMask));
    IOSleep(20);

    status = portRead32(port);
    if (!(status & kEHCIPortSCConnect)) {
        EHCI_Log("port %u disconnected during reset", port);
        return;
    }
    if (!(status & kEHCIPortSCEnabled)) {
        EHCI_Log("port %u not high-speed after reset, handing to companion status=%08x",
                 port, status);
        portWrite32(port, (status & ~kEHCIPortSCChangeMask) | kEHCIPortSCOwner);
        return;
    }

    _addrSpeed[0] = kUSBDeviceSpeedHigh;
    _addrTTHub[0] = 0;
    _addrTTPort[0] = 0;
    UInt8 devClass = 0;
    IOUSBDevice *dev = addressAndPublishDevice("port", port, 0, &devClass);
    if (!dev)
        return;

    _portAddress[port] = (UInt8)dev->GetAddress();

    // Intel PCH root ports all hang off an internal rate-matching hub, so on
    // that hardware this recursion is the only way anything else is seen.
    if (devClass == kUSBHubClassCode)
        enumerateHub(dev->GetAddress());
}

IOReturn AppleUSBEHCI::hubPortRequest(USBDeviceAddress hubAddr, UInt8 request, UInt16 feature,
                                      UInt8 port)
{
    IOUSBDevRequest req;
    bzero(&req, sizeof(req));
    req.bmRequestType = 0x23;                 /* host-to-device, class, other */
    req.bRequest = request;
    req.wValue = feature;
    req.wIndex = port;
    return controlTransfer(hubAddr, &req);
}

bool AppleUSBEHCI::hubPortStatus(USBDeviceAddress hubAddr, UInt8 port, UInt16 *status,
                                 UInt16 *change)
{
    UInt8 st[4];
    IOUSBDevRequest req;
    bzero(st, sizeof(st));
    bzero(&req, sizeof(req));
    req.bmRequestType = 0xA3;                 /* device-to-host, class, other */
    req.bRequest = kUSBRqGetStatus;
    req.wValue = 0;
    req.wIndex = port;
    req.wLength = sizeof(st);
    req.pData = st;
    if (controlTransfer(hubAddr, &req) != kIOReturnSuccess || req.wLenDone < 4)
        return false;
    *status = (UInt16)(st[0] | (st[1] << 8));
    if (change)
        *change = (UInt16)(st[2] | (st[3] << 8));
    return true;
}

void AppleUSBEHCI::enumerateHub(USBDeviceAddress hubAddr)
{
    UInt8 hubDesc[8];
    IOUSBDevRequest req;

    bzero(hubDesc, sizeof(hubDesc));
    bzero(&req, sizeof(req));
    req.bmRequestType = 0xA0;                 /* device-to-host, class, device */
    req.bRequest = kUSBRqGetDescriptor;
    req.wValue = kUSBHubDescriptorType << 8;
    req.wIndex = 0;
    req.wLength = sizeof(hubDesc);
    req.pData = hubDesc;
    if (controlTransfer(hubAddr, &req) != kIOReturnSuccess || req.wLenDone < 3) {
        EHCI_Log("hub %u GET_DESCRIPTOR(hub) failed", hubAddr);
        return;
    }

    UInt8 nports = hubDesc[2];
    /* bPwrOn2PwrGood is in 2ms units. */
    UInt32 powerGoodMs = (UInt32)hubDesc[5] * 2;
    if (nports == 0 || nports > 15) {
        EHCI_Log("hub %u implausible port count %u", hubAddr, nports);
        return;
    }
    EHCI_Log("hub %u has %u ports, pwr2good %u ms", hubAddr, nports, powerGoodMs);

    for (UInt8 p = 1; p <= nports; p++) {
        if (hubPortRequest(hubAddr, kUSBRqSetFeature, kUSBHubPortFeaturePower, p) != kIOReturnSuccess)
            EHCI_Log("hub %u port %u PORT_POWER failed", hubAddr, p);
    }
    IOSleep(powerGoodMs + 100);

    UInt8 h = hubAddr & 0x7fU;
    _hubPowerGoodMs[h] = (UInt8)(powerGoodMs > 255 ? 255 : powerGoodMs);
    for (UInt8 p = 1; p <= nports; p++) {
        _hubPortRetries[h][p] = kEHCIHubPortRetries;
        enumerateHubPort(hubAddr, p);
    }

    /* From here on the enum thread polls the ports for connect and enable changes. */
    _hubPortCount[h] = nports;
}

// Resets the device on one hub port and publishes it. Returns false when a connected device could
// not be brought up, so the caller can count retries
bool AppleUSBEHCI::enumerateHubPort(USBDeviceAddress hubAddr, UInt8 p)
{
    UInt16 portStatus = 0;
    if (!hubPortStatus(hubAddr, p, &portStatus, NULL))
        return false;
    if (!(portStatus & kUSBHubPortStatusConnection))
        return true;

    (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCConnection, p);

    if (hubPortRequest(hubAddr, kUSBRqSetFeature, kUSBHubPortFeatureReset, p) != kIOReturnSuccess) {
        EHCI_Log("hub %u port %u PORT_RESET failed", hubAddr, p);
        return false;
    }
    IOSleep(60);

    (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCReset, p);
    IOSleep(20);

    if (!hubPortStatus(hubAddr, p, &portStatus, NULL))
        return false;

    if (!(portStatus & kUSBHubPortStatusEnable)) {
        EHCI_Log("hub %u port %u not enabled after reset status=%04x",
                 hubAddr, p, portStatus);
        return false;
    }
    // a full- or low-speed device talks through the nearest high-speed hub's transaction translator
    UInt8 h = hubAddr & 0x7fU;
    if (portStatus & kUSBHubPortStatusHighSpeed) {
        _addrSpeed[0] = kUSBDeviceSpeedHigh;
        _addrTTHub[0] = 0;
        _addrTTPort[0] = 0;
    } else {
        _addrSpeed[0] = (portStatus & kUSBHubPortStatusLowSpeed) ? kUSBDeviceSpeedLow : kUSBDeviceSpeedFull;
        bool hubIsHigh = _addrSpeed[h] == kUSBDeviceSpeedHigh;
        _addrTTHub[0] = hubIsHigh ? h : _addrTTHub[h];
        _addrTTPort[0] = hubIsHigh ? (UInt8)p : _addrTTPort[h];
        EHCI_Log("hub %u port %u %s-speed, split through hub %u port %u", hubAddr, p,
                 _addrSpeed[0] == kUSBDeviceSpeedLow ? "low" : "full", _addrTTHub[0], _addrTTPort[0]);
    }

    UInt8 devClass = 0;
    IOUSBDevice *dev = addressAndPublishDevice("hub port", p, h, &devClass);
    if (!dev)
        return false;

    /* Hubs behind hubs are legal; recursion depth is bounded by the USB
     * spec's 5-tier limit and in practice by the address space. */
    if (devClass == kUSBHubClassCode)
        enumerateHub(dev->GetAddress());
    return true;
}

UInt8 AppleUSBEHCI::childOnHubPort(UInt8 hubAddr, UInt8 port)
{
    for (UInt32 a = 1; a < 128; a++) {
        if (_addrState[a] != kEHCIAddrFree && _addrParent[a] == hubAddr && _addrParentPort[a] == port)
            return (UInt8)a;
    }
    return 0;
}

// One pass over a hub's ports (USB 2.0 11.24.2.7). Every change bit seen is acknowledged. A connect
// change, a port the hub disabled (a device that reset itself or babbled, 11.8.1) or a lost
// connection takes the old device down, and a connected port without a device is enumerated
void AppleUSBEHCI::pollHubPorts(USBDeviceAddress hubAddr)
{
    UInt8 h = hubAddr & 0x7fU;
    UInt8 nports = _hubPortCount[h];
    for (UInt8 p = 1; p <= nports; p++) {
        if (_addrState[h] != kEHCIAddrLive)
            return;

        UInt16 status = 0, change = 0;
        if (!hubPortStatus(hubAddr, p, &status, &change))
            continue;

        if (change & kUSBHubPortChangeConnection)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCConnection, p);
        if (change & kUSBHubPortChangeEnable)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCEnable, p);
        if (change & kUSBHubPortChangeSuspend)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCSuspend, p);
        if (change & kUSBHubPortChangeOverCurrent)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCOverCurrent, p);
        if (change & kUSBHubPortChangeReset)
            (void)hubPortRequest(hubAddr, kUSBRqClearFeature, kUSBHubPortFeatureCReset, p);

        bool connected = (status & kUSBHubPortStatusConnection) != 0;
        UInt8 child = childOnHubPort(h, p);

        if (change)
            EHCI_Log("hub %u port %u status=%04x change=%04x device %u", hubAddr, p, status, change, child);

        if (child && ((change & kUSBHubPortChangeConnection) || !connected ||
                      !(status & kUSBHubPortStatusEnable))) {
            EHCI_Log("hub %u port %u device %u gone (%s)", hubAddr, p, child,
                     !connected ? "disconnect" :
                     (change & kUSBHubPortChangeConnection) ? "reconnect" : "port disabled");
            removeDevice(child);
            child = 0;
        }

        // Over-current switches the port off. Once the condition has cleared the port has to be
        // powered again by the host (11.11, 11.12.5), and a device behind it comes back as a connect
        if ((change & kUSBHubPortChangeOverCurrent) && !(status & kUSBHubPortStatusOverCurrent) &&
            !(status & kUSBHubPortStatusPower)) {
            EHCI_Log("hub %u port %u over-current cleared, powering the port again", hubAddr, p);
            (void)hubPortRequest(hubAddr, kUSBRqSetFeature, kUSBHubPortFeaturePower, p);
            IOSleep((UInt32)_hubPowerGoodMs[h] + 100);
            continue;
        }

        if (change & kUSBHubPortChangeConnection)
            _hubPortRetries[h][p] = kEHCIHubPortRetries;

        if (connected && !child && _hubPortRetries[h][p]) {
            // the connect debounce interval, USB 2.0 7.1.7.3
            if (change & kUSBHubPortChangeConnection)
                IOSleep(100);
            if (enumerateHubPort(hubAddr, p)) {
                _hubPortRetries[h][p] = kEHCIHubPortRetries;
            } else if (--_hubPortRetries[h][p] == 0) {
                EHCI_Log("hub %u port %u giving up until the device is plugged in again", hubAddr, p);
            }
        }
    }
}

// Round-robin over free addresses, so a just-freed address is the last to be handed out again
// and stale I/O from a driver still tearing down cannot reach a new device
UInt8 AppleUSBEHCI::allocAddress(void)
{
    for (UInt32 i = 0; i < 127; i++) {
        UInt8 a = _nextAddress++;
        if (_nextAddress > 127)
            _nextAddress = 1;
        if (_addrState[a] != kEHCIAddrFree)
            continue;
        _addrState[a] = kEHCIAddrReserved;
        _addrDevice[a] = NULL;
        _addrParent[a] = 0;
        _addrParentPort[a] = 0;
        _hubPortCount[a] = 0;
        bzero(_intrDataToggle[a], sizeof(_intrDataToggle[a]));
        bzero(_bulkDataToggle[a], sizeof(_bulkDataToggle[a]));
        return a;
    }
    return 0;
}

// Takes a device and everything behind it off the bus. The address is marked free before the
// device is terminated so a driver still polling it gets kIOReturnNoDevice instead of retrying
void AppleUSBEHCI::removeDevice(UInt8 address)
{
    UInt8 a = address & 0x7fU;
    if (!a || _addrState[a] == kEHCIAddrFree)
        return;

    _hubPortCount[a] = 0;
    for (UInt32 c = 1; c < 128; c++) {
        if (c != a && _addrState[c] != kEHCIAddrFree && _addrParent[c] == a)
            removeDevice((UInt8)c);
    }

    IOUSBDevice *dev = _addrDevice[a];
    _addrDevice[a] = NULL;
    // under the transfer lock, so once this returns no transfer to the address is in flight or starts
    {
        EHCITransferGuard guard(_transferLock, &_asyncWaiters);
        _addrState[a] = kEHCIAddrFree;
    }
    _addrParent[a] = 0;
    _addrParentPort[a] = 0;
    EHCI_Log("device %u removed", a);
    if (dev) {
        dev->terminate();
        dev->release();
    }
}

IOUSBDevice *AppleUSBEHCI::addressAndPublishDevice(const char *where, UInt32 port,
                                                   UInt8 parentHub, UInt8 *outDeviceClass)
{
    _addrMaxPacket[0] = _addrSpeed[0] == kUSBDeviceSpeedLow ? 8 : 64;
    IOUSBDeviceDescriptor devdesc;
    bzero(&devdesc, sizeof(devdesc));
    IOUSBDevRequest req;
    bzero(&req, sizeof(req));
    req.bmRequestType = 0x80;
    req.bRequest = kUSBRqGetDescriptor;
    req.wValue = kUSBDeviceDesc << 8;
    req.wIndex = 0;
    req.wLength = 8;
    req.pData = &devdesc;
    if (controlTransfer(0, &req) != kIOReturnSuccess || req.wLenDone < 8) {
        EHCI_Log("%s %u GET_DESCRIPTOR(8) failed", where, port);
        return NULL;
    }

    UInt8 maxPkt0 = devdesc.bMaxPacketSize0 ? devdesc.bMaxPacketSize0 : 64;
    UInt8 newAddr = allocAddress();
    if (!newAddr) {
        EHCI_Log("%s %u no free address", where, port);
        return NULL;
    }
    _addrParent[newAddr] = parentHub;
    _addrParentPort[newAddr] = parentHub ? (UInt8)port : 0;

    bzero(&req, sizeof(req));
    req.bmRequestType = 0x00;
    req.bRequest = kUSBRqSetAddress;
    req.wValue = newAddr;
    if (controlTransfer(0, &req) != kIOReturnSuccess) {
        EHCI_Log("%s %u SET_ADDRESS(%u) failed", where, port, newAddr);
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    IOSleep(2);

    _addrMaxPacket[newAddr] = maxPkt0;
    _addrSpeed[newAddr] = _addrSpeed[0];
    _addrTTHub[newAddr] = _addrTTHub[0];
    _addrTTPort[newAddr] = _addrTTPort[0];
    IOUSBDevice *dev = CreateAndConfigureDevice(newAddr, _addrSpeed[0], maxPkt0);
    if (!dev) {
        EHCI_Log("%s %u CreateAndConfigureDevice failed", where, port);
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    if (!dev->attach(this)) {
        dev->release();
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    if (!dev->start(this)) {
        dev->detach(this);
        dev->release();
        _addrState[newAddr] = kEHCIAddrFree;
        return NULL;
    }
    _addrDevice[newAddr] = dev;
    _addrState[newAddr] = kEHCIAddrLive;
    dev->registerService();

    if (dev->SetConfiguration(dev, 1) != kIOReturnSuccess)
        EHCI_Log("%s %u SetConfiguration failed (continuing)", where, port);

    if (outDeviceClass)
        *outDeviceClass = devdesc.bDeviceClass;

    EHCI_Log("%s %u device %u published vid=%04x pid=%04x class=%02x",
             where, port, newAddr, dev->GetVendorID(), dev->GetProductID(),
             devdesc.bDeviceClass);
    return dev;
}

void AppleUSBEHCI::releaseAsyncSchedule(void)
{
    OSSafeReleaseNULL(_qTDMap);
    OSSafeReleaseNULL(_asyncQHMap);
    if (_qTDMem) {
        _qTDMem->complete();
        _qTDMem->release();
        _qTDMem = NULL;
    }
    if (_asyncQHMem) {
        _asyncQHMem->complete();
        _asyncQHMem->release();
        _asyncQHMem = NULL;
    }
    _asyncQH = NULL;
    _qTDPool = NULL;
    _asyncQHPhys = 0;
    _qTDPoolPhys = 0;
}

void AppleUSBEHCI::releasePeriodicSchedule(void)
{
    OSSafeReleaseNULL(_intrTDMap);
    OSSafeReleaseNULL(_intrQHMap);
    OSSafeReleaseNULL(_periodicListMap);
    if (_intrTDMem) {
        _intrTDMem->complete();
        _intrTDMem->release();
        _intrTDMem = NULL;
    }
    if (_intrQHMem) {
        _intrQHMem->complete();
        _intrQHMem->release();
        _intrQHMem = NULL;
    }
    if (_periodicListMem) {
        _periodicListMem->complete();
        _periodicListMem->release();
        _periodicListMem = NULL;
    }
    _periodicList = NULL;
    _periodicListPhys = 0;
    _intrQH = NULL;
    _intrQHPhys = 0;
    _intrTDPool = NULL;
    _intrTDPoolPhys = 0;
}

void AppleUSBEHCI::releaseHardwareResources(void)
{
    if (_opRegs)
        haltController();
    releasePeriodicSchedule();
    releaseAsyncSchedule();
    if (_deviceBase) {
        _deviceBase->release();
        _deviceBase = NULL;
    }
    if (_barDesc) {
        _barDesc->release();
        _barDesc = NULL;
    }
    if (_device) {
        _device->release();
        _device = NULL;
    }
    _capRegs = NULL;
    _opRegs = NULL;
}

/*
 * Opening a pipe is bookkeeping-free here: the queue heads are reprogrammed per
 * transfer from the Endpoint the transfer call passes in. Accept everything the
 * UIM can actually carry and let an unsupported direction fail at transfer
 * time, which is where the caller can report it usefully.
 */
IOReturn AppleUSBEHCI::UIMOpenPipe(USBDeviceAddress address, UInt8 speed, Endpoint *endpoint)
{
    if (!endpoint)
        return kIOReturnSuccess;

    switch (endpoint->transferType) {
    case kUSBControl:
    case kUSBBulk:
    case kUSBInterrupt:
        return kIOReturnSuccess;
    default:
        break;
    }

    EHCI_Log("UIMOpenPipe refusing addr=%u speed=%u ep=%u type=%u dir=%u mps=%u",
             address, speed, endpoint->number, endpoint->transferType,
             endpoint->direction, endpoint->maxPacketSize);
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMClosePipe(USBDeviceAddress, Endpoint *)
{
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::UIMAbortPipe(USBDeviceAddress, Endpoint *)
{
    return kIOReturnUnsupported;
}

/*
 * CLEAR_FEATURE(ENDPOINT_HALT) resets the device's toggle to DATA0, so the host
 * side has to follow or every transfer after a stall is answered with the wrong
 * PID. Bulk-only mass storage leans on this for its error recovery.
 */
IOReturn AppleUSBEHCI::UIMClearPipeStall(USBDeviceAddress address, Endpoint *endpoint)
{
    if (!endpoint)
        return kIOReturnBadArgument;
    if (endpoint->transferType != kUSBBulk)
        return kIOReturnSuccess;

    bool isOut = (endpoint->direction == kUSBOut);
    UInt8 epNum = endpoint->number & 0x0fU;

    _bulkDataToggle[address & 0x7fU][epNum][isOut ? 1 : 0] = 0;

    IOUSBDevRequest req;
    bzero(&req, sizeof(req));
    req.bmRequestType = 0x02;               /* host-to-device, standard, endpoint */
    req.bRequest = kUSBRqClearFeature;
    req.wValue = 0;                         /* ENDPOINT_HALT */
    req.wIndex = (UInt16)(epNum | (isOut ? 0x00 : 0x80));
    req.wLength = 0;

    IOReturn ret = controlTransfer(address, &req);
    EHCI_Log("clear stall addr=%u ep=%u %s ret=%08x",
             address, epNum, isOut ? "OUT" : "IN", ret);
    return ret;
}

IOReturn AppleUSBEHCI::UIMDeviceRequest(IOUSBDevRequest *request, USBDeviceAddress address)
{
    return controlTransfer(address, request);
}

IOReturn AppleUSBEHCI::UIMReadWrite(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                                    Endpoint *endpoint, bool isWrite, UInt32 length, UInt32 *done)
{
    *done = 0;
    if (!endpoint || !buffer || length > buffer->getLength())
        return kIOReturnBadArgument;
    if (endpoint->transferType == kUSBBulk)
        return bulkTransfer(buffer, address, endpoint, isWrite, length, done);
    if (isWrite)
        return kIOReturnUnsupported;
    return interruptTransfer(buffer, address, endpoint, length, done);
}

IOReturn AppleUSBEHCI::UIMInitialize(IOService *)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMFinalize()
{
    _enumRunning = false;
    enablePeriodicSchedule(false);
    enableAsyncSchedule(false);
    runController(false);
    _uimInitialized = false;
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::UIMCreateControlEndpoint(UInt8, UInt8, UInt16, UInt8,
                                                USBDeviceAddress, int)
{
    return kIOReturnUnsupported;
}

/*
 * Endpoints are not tracked: the single async queue head is reprogrammed per
 * transfer from the Endpoint passed to UIMReadWrite. All that is needed here is
 * to start the endpoint on DATA0, as the USB spec requires after configuration.
 */
IOReturn AppleUSBEHCI::UIMCreateBulkEndpoint(UInt8 functionAddress, UInt8 endpointNumber,
                                             UInt8 direction, UInt8, UInt16,
                                             USBDeviceAddress, int)
{
    if ((direction != kUSBOut) && (direction != kUSBIn))
        return kIOReturnBadArgument;
    _bulkDataToggle[functionAddress & 0x7fU][endpointNumber & 0x0fU]
                   [(direction == kUSBOut) ? 1 : 0] = 0;
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::UIMCreateInterruptEndpoint(short, short, UInt8, short,
                                                  UInt16, short,
                                                  USBDeviceAddress, int)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMCreateIsochEndpoint(short, short, UInt32, UInt8,
                                              USBDeviceAddress, int)
{
    return kIOReturnUnsupported;
}

UInt32 AppleUSBEHCI::GetBandwidthAvailable()
{
    return _bandwidthAvailable;
}

UInt64 AppleUSBEHCI::GetFrameNumber()
{
    return _frameNumber;
}

UInt32 AppleUSBEHCI::GetFrameNumber32()
{
    return (UInt32)_frameNumber;
}

IOReturn AppleUSBEHCI::GetFrameNumberWithTime(UInt64 *frameNumber,
                                              AbsoluteTime *theTime)
{
    if (frameNumber)
        *frameNumber = GetFrameNumber();
    if (theTime)
        clock_get_uptime(theTime);
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::GatedGetFrameNumberWithTime(OSObject *owner,
                                                   void *arg0, void *arg1,
                                                   void *, void *)
{
    AppleUSBEHCI *me = OSDynamicCast(AppleUSBEHCI, owner);
    if (!me)
        return kIOReturnBadArgument;
    return me->GetFrameNumberWithTime((UInt64 *)arg0, (AbsoluteTime *)arg1);
}

IODMACommand *AppleUSBEHCI::GetNewDMACommand()
{
    return IODMACommand::withSpecification(kIODMACommandOutputHost32, 32, PAGE_SIZE,
        (IODMACommand::MappingOptions)(IODMACommand::kMapped | IODMACommand::kIterateOnly));
}

IOReturn AppleUSBEHCI::ResetControllerState()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::RestartControllerFromReset()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::SaveControllerStateForSleep()
{
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::RestoreControllerStateFromSleep()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::DozeController()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::WakeControllerFromDoze()
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMEnableAddressEndpoints(USBDeviceAddress, bool)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::UIMEnableAllEndpoints(bool)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::EnableInterruptsFromController(bool)
{
    return kIOReturnUnsupported;
}

IOReturn AppleUSBEHCI::DeallocateITD(EHCIIsochTransferDescriptorPtr)
{
    return kIOReturnSuccess;
}

IOReturn AppleUSBEHCI::DeallocateSITD(EHCISplitIsochTransferDescriptorPtr)
{
    return kIOReturnSuccess;
}
