/*
 * RavynXHCIPort: minimal xHCI host controller driver + USB Mass Storage
 * (bulk-only transport) enumeration.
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

#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <IOKit/IOLib.h>
#include <IOKit/storage/IOMedia.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <IOKit/IODeviceTreeSupport.h>
#include "RavynXHCIPort.h"
#include "RavynXHCIMassStorageDisk.h"
#include "RavynXHCIUSBBus.h"
#include <IOKit/usb/IOUSBDevice.h>

#if defined(__x86_64__)
// the kernel's xHCI Debug Capability console, started by the loader (pexpert/i386/pe_xhci_dbc.c).
// A host controller reset clears the DbC registers, so the controller that carries it
// is announced before HCRST, and the DbC is rebuilt once the controller is ready again
extern "C" int pd_dbc_hc_reset_begin(uint32_t rid);
extern "C" void pd_dbc_hc_reset_end(void);

static bool dbcResetBegin(IOPCIDevice *pci)
{
    if (!pci) return false;
    uint32_t rid = ((uint32_t)pci->getBusNumber() << 8) | ((uint32_t)pci->getDeviceNumber() << 3) |
                   (uint32_t)pci->getFunctionNumber();
    return pd_dbc_hc_reset_begin(rid) != 0;
}

static void dbcResetEnd(bool active)
{
    if (active) pd_dbc_hc_reset_end();
}
#else
static bool dbcResetBegin(IOPCIDevice *) { return false; }
static void dbcResetEnd(bool) {}
#endif

#define super IOService
OSDefineMetaClassAndStructors(RavynXHCIPort, IOService);

#define kAssignedAddrKey "assigned-addresses"
#define kBulkAborted 0xff   // bulk td cc for a transfer cut short by abort
#define kIsochMissedService 23 // the frame's service interval passed before the td ran
#define kRingTRBs        256 // TRBs per ring segment, last one reserved for LINK
#define kEventRingTRBs  1024 // keep event ring deep enough for high-rate isoch bursts
#define kIsocRingTRBs   1024 // TRBs per isoch ring (~128 ms even at 8000 uframes/s)
// a missed interrupt then costs a few ms
#define kEventWaitBackstopMs 2

// per-phase BOT timing, pdxhci_botprof=1 logs it every 1024 commands. fMSCLock guards it
enum { kBOTPhases = 5 };
static struct {
    bool     enabled;
    uint64_t t[kBOTPhases];
    UInt64   cmds, bytes, direct;
} gBOTProf;


#define XHCI_DMA_LOG(name, mem) \
    do { \
        if (mem) XHCI_Log("DMA %-18s virt=%p phys=%016llx len=%llu%s", \
            name, (mem)->getBytesNoCopy(), \
            (unsigned long long)(mem)->getPhysicalAddress(), \
            (unsigned long long)(mem)->getLength(), \
            ((mem)->getPhysicalAddress() > 0xFFFFFFFFULL) ? " above4G" : ""); \
        else XHCI_Log("DMA %-18s <null>", name); \
    } while (0)

#define XHCI_PORT_LOG(where, port) \
    do { \
        UInt32 _sc = portRead32((port), XHCI_PORTSC); \
        XHCI_Log("Port %u %-24s PORTSC=%08x PMSC=%08x LI=%08x CCS=%u PED=%u PP=%u PLS=%u speed=%u rw1c=%08x", \
            (port), where, _sc, portRead32((port), XHCI_PORTPMSC), \
            portRead32((port), XHCI_PORTLI), \
            !!(_sc & XHCI_PORTSC_CCS), !!(_sc & XHCI_PORTSC_PED), \
            !!(_sc & XHCI_PORTSC_PP), XHCI_PORTSC_PLS(_sc), \
            XHCI_PORTSC_SPEED(_sc), _sc & XHCI_PORTSC_RW1CS); \
    } while (0)

#define XHCI_DMA_LOG_ADDR(name, phys, len) \
    do { \
        XHCI_Log("DMA %-18s phys=%016llx len=%llu%s", \
            name, (unsigned long long)(phys), \
            (unsigned long long)(len), ((UInt64)(phys) > 0xFFFFFFFFULL) ? " above4G" : ""); \
    } while (0)

// soc controllers log through IOLog, which reaches the serial console on the arm boards
static bool gXHCIUseIOLog;

void XHCI_Log(const char *fmt, ...)
{
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf) - 1, fmt, args);
    if (gXHCIUseIOLog) IOLog("[RavynXHCIPort] %s\n", buf);
    else kprintf("[RavynXHCIPort] %s\n", buf);
}

static IOMemoryMap *
mapUsableBAR(IOPCIDevice *provider, UInt8 reg)
{
    if (!provider) return NULL;
    IODeviceMemory *range = provider->getDeviceMemoryWithRegister(reg);
    if (!range) {
        XHCI_Log("BAR%u has no IODeviceMemory range", (reg - kIOPCIConfigBaseAddress0) / 4);
        return NULL;
    }
    IOByteCount length = range->getLength();
    if (!length) {
        XHCI_Log("BAR%u IODeviceMemory has zero length; skipping provider map",
                (reg - kIOPCIConfigBaseAddress0) / 4);
        return NULL;
    }
    return range->map(kIOMapAnywhere);
}

static bool
mapBARFromAssignedAddresses(IOPCIDevice         * provider,
                            IOMemoryDescriptor ** outDesc,
                            IOMemoryMap        ** outMap)
{
    if (!provider || !outDesc || !outMap) return false;

    OSData *assigned = OSDynamicCast(OSData, provider->copyProperty(kAssignedAddrKey));
    if (!assigned) {
        XHCI_Log("no assigned-addresses property");
        return false;
    }

    const uint32_t kEntrySize = sizeof(IOPCIPhysicalAddress);
    const uint8_t * bytes = (const uint8_t *)assigned->getBytesNoCopy();
    const uint32_t len = (uint32_t)assigned->getLength();

    for (uint32_t off = 0; off + kEntrySize <= len; off += kEntrySize) {
        const IOPCIPhysicalAddress *a = (const IOPCIPhysicalAddress *)(bytes + off);
        const uint8_t reg = a->physHi.s.registerNum;
        uint64_t base0 = ((uint64_t)a->physMid << 32) | a->physLo;
        uint64_t size0 = ((uint64_t)a->lengthHi << 32) | a->lengthLo;
        XHCI_Log("assigned-addresses reg=%u space=%u base=%p size=%llu",
                (reg - kIOPCIConfigBaseAddress0) / 4, a->physHi.s.space,
                (void *)(uintptr_t)base0, (uint64_t)size0);
        if (reg != kIOPCIConfigBaseAddress0)
            continue;
        if (a->physHi.s.space == 1) continue; // I/O space

        uint64_t base = base0;
        uint64_t size = size0;
        if (!base || !size) continue;
        if (size < 0x2000) size = 0x2000;

        IOMemoryDescriptor *desc = IOMemoryDescriptor::withPhysicalAddress(
            (IOPhysicalAddress)base, (IOByteCount)size, kIODirectionNone | kIOMemoryMapperNone);
        if (!desc) continue;
        IOMemoryMap *map = desc->map(kIOMapAnywhere);
        if (!map) { desc->release(); continue; }

        *outDesc = desc;
        *outMap = map;
        assigned->release();
        return true;
    }
    assigned->release();
    return false;
}

// firmware such as QEMU's can leave BAR0 unassigned, so size and program it ourselves. the fallback
// base sits past the MCFG ECAM window (0xE0000000-0xF0000000), a normally unused gap on q35
#define MMIO32_FALLBACK_BASE 0xF0000000ULL

static IOPCIDevice *
parentBridge(IOPCIDevice *provider)
{
    IOService *bus = provider->getProvider();
    return bus ? OSDynamicCast(IOPCIDevice, bus->getProvider()) : NULL;
}

// behind a PCI-to-PCI bridge a BAR only decodes inside the bridge's memory window. firmware puts the
// Thunderbolt 3 xHCIs of a MacBookPro13,3 at the window base, which is where Linux finds them
static bool
bridgeWindowBase(IOPCIDevice *bridge, uint64_t size, uint64_t *outBase)
{
    const uint32_t range = bridge->configRead32(kPCI2PCIMemoryRange);
    const uint64_t base = (uint64_t)(range & 0xFFF0U) << 16;
    const uint64_t limit = (uint64_t)(range & 0xFFF00000U) | 0xFFFFFU;
    const uint64_t aligned = (base + (size - 1)) & ~(size - 1);
    XHCI_Log("bridge memory window 0x%llx-0x%llx", (unsigned long long)base, (unsigned long long)limit);
    if (base > limit || aligned + (size - 1) > limit) return false;
    *outBase = aligned;
    return true;
}

// a function in D3hot does not decode its BARs, and with No_Soft_Reset clear the move to D0 resets
// them, so wake it before the BAR is sized and programmed
static void
wakeToD0(IOPCIDevice *dev, const char *what)
{
    UInt8 pm = 0;
    if (!dev->findPCICapability(kIOPCIPowerManagementCapability, &pm) || !pm) return;
    const uint16_t pmcsr = dev->configRead16(pm + 4);
    if ((pmcsr & kPCIPMCSPowerStateMask) == kPCIPMCSPowerStateD0) return;
    XHCI_Log("%s in D%u (PMCSR=%04x), moving it to D0", what,
            (unsigned)(pmcsr & kPCIPMCSPowerStateMask), (unsigned)pmcsr);
    dev->configWrite16(pm + 4, pmcsr & ~(uint16_t)(kPCIPMCSPowerStateMask | kPCIPMCSPMEStatus));
    IOSleep(10);
}

// always size the BAR, real hardware needs more than a fixed 0x2000 window and doorbell access past
// the mapping faults. a nonzero *outBase is kept, otherwise a new base is programmed
static bool
sizeAndAssignBAR0(IOPCIDevice *provider, uint64_t *outBase, uint64_t *outSize)
{
    const bool haveBase = (*outBase != 0);
    const uint16_t cmd = provider->configRead16(kIOPCIConfigCommand);
    provider->configWrite16(kIOPCIConfigCommand, cmd & ~(uint16_t)0x2 /* memory space */);

    const uint32_t origBar0 = provider->configRead32(kIOPCIConfigBaseAddress0);
    const uint32_t origBar1 = provider->configRead32(kIOPCIConfigBaseAddress1);
    const bool is64 = (origBar0 & 0x6) == 0x4;

    provider->configWrite32(kIOPCIConfigBaseAddress0, 0xFFFFFFFFU);
    uint32_t sizeMaskLo = provider->configRead32(kIOPCIConfigBaseAddress0);
    uint32_t sizeMaskHi = 0xFFFFFFFFU;
    if (is64) {
        provider->configWrite32(kIOPCIConfigBaseAddress1, 0xFFFFFFFFU);
        sizeMaskHi = provider->configRead32(kIOPCIConfigBaseAddress1);
    }

    uint64_t mask = ((uint64_t)sizeMaskHi << 32) | (sizeMaskLo & ~0xFU);
    uint64_t size = mask ? (~mask + 1) : 0;
    XHCI_Log("BAR0 sizing: is64=%d sizeMaskLo=%08x sizeMaskHi=%08x -> size=0x%llx",
            is64, sizeMaskLo, sizeMaskHi, (unsigned long long)size);

    // restore the original BARs before reprogramming, origBar0/origBar1 hold the real base when haveBase is true
    provider->configWrite32(kIOPCIConfigBaseAddress0, origBar0);
    if (is64) provider->configWrite32(kIOPCIConfigBaseAddress1, origBar1);

    if (!size || size > 0x10000000ULL /* 256MB sanity cap */) {
        provider->configWrite16(kIOPCIConfigCommand, cmd);
        return false;
    }

    uint64_t base = *outBase;
    if (!haveBase) {
        IOPCIDevice *bridge = parentBridge(provider);
        if (!bridge || !bridgeWindowBase(bridge, size, &base))
            base = (MMIO32_FALLBACK_BASE + (size - 1)) & ~(size - 1);
        provider->configWrite32(kIOPCIConfigBaseAddress0, (uint32_t)(base & 0xFFFFFFF0U) | (origBar0 & 0xFU));
        if (is64) provider->configWrite32(kIOPCIConfigBaseAddress1, (uint32_t)(base >> 32));
    }

    provider->configWrite16(kIOPCIConfigCommand, cmd | 0x2 /* memory space */ | 0x4 /* bus master */);

    XHCI_Log("BAR0 %s base=0x%llx size=0x%llx", haveBase ? "sized" : "assigned",
            (unsigned long long)base, (unsigned long long)size);
    *outBase = base;
    *outSize = size;
    return true;
}

static bool
mapBARFromConfig(IOPCIDevice         * provider,
                 IOMemoryDescriptor ** outDesc,
                 IOMemoryMap        ** outMap)
{
    if (!provider || !outDesc || !outMap) return false;
    IOPCIDevice *bridge = parentBridge(provider);
    if (bridge) wakeToD0(bridge, "bridge");
    wakeToD0(provider, "controller");
    const uint16_t cmd  = provider->configRead16(kIOPCIConfigCommand);
    const uint32_t bar0 = provider->configRead32(kIOPCIConfigBaseAddress0);
    const uint32_t bar1 = provider->configRead32(kIOPCIConfigBaseAddress1);
    XHCI_Log("config fallback CMD=%04x BAR0=%08x BAR1=%08x", cmd, bar0, bar1);
    uint64_t phys = 0;
    uint64_t size = 0x2000;
    if (!(bar0 & 0x1) && bar0 != 0xffffffffU && (bar0 & ~0xfU)) {
        phys = (uint64_t)(bar0 & ~0xfU);
        if ((bar0 & 0x6) == 0x4) phys |= ((uint64_t)bar1 << 32);
    }
    {
        XHCI_Log("config fallback: %s BAR0, sizing it", phys ? "have" : "no");
        uint64_t base = phys, realSize = 0;
        if (!sizeAndAssignBAR0(provider, &base, &realSize)) {
            XHCI_Log("config fallback: BAR0 sizing failed");
            if (!phys) return false;
            // fall back to the hardcoded minimum for an assigned BAR whose size couldn't be determined
        } else {
            phys = base;
            size = realSize;
        }
    }

    IOMemoryDescriptor *desc = IOMemoryDescriptor::withPhysicalAddress(
        (IOPhysicalAddress)phys, (IOByteCount)size, kIODirectionNone | kIOMemoryMapperNone);
    if (!desc) return false;
    IOMemoryMap *map = desc->map(kIOMapAnywhere);
    if (!map) { desc->release(); return false; }
    *outDesc = desc;
    *outMap = map;
    return true;
}

// a dwc3 core, published by the platform expert from inside its vendor wrapper
#define kDWC3Compatible     "snps,dwc3"
#define kTegraXHCIName      "pd,tegra210-xhci"
// the allwinner a733's usb3.1 wrapper node, its dwc3 is a child the platform expert does not publish
#define kA733DWC3Compatible "allwinner,sunxi-plat-dwc3"

static bool
isCompatible(IOService *provider, const char *compat)
{
    OSString *s = OSString::withCStringNoCopy(compat);
    bool ok = s != NULL && provider->compareName(s);

    OSSafeReleaseNULL(s);
    return ok;
}

IOService *
RavynXHCIPort::probe(IOService *provider, SInt32 *score)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci && !isCompatible(provider, kDWC3Compatible) &&
        !isCompatible(provider, kA733DWC3Compatible) &&
        strcmp(provider->getName(), kTegraXHCIName) != 0)
        return NULL;
    if (score) *score += 1000;
    return super::probe(provider, score);
}

#define kDWC3_GCTL          0xc110
#define kDWC3_GCTL_PRTCAP(v)    (((v) >> 12) & 3)   // port compat direction, 1 = host
#define kDWC3_GSNPSID       0xc120
#define kDWC3_USB31_ID      0x3331                  // GSNPSID[31:16] of a DWC_usb31 core
#define kDWC3_GUSB2PHYCFG   0xc200
#define kDWC3_GUSB3PIPECTL  0xc2c0

#define kInterruptControllerWaitNS (5ULL * 1000 * 1000 * 1000)

// the gic's spi controller registers from a thread of its own and publishes its device tree
// name as a resource once it can deliver. a nub's interrupt is usable after that
static bool
interruptControllerReady(IOService *provider)
{
    OSArray *names = OSDynamicCast(OSArray, provider->getProperty("IOInterruptControllers"));
    OSString *parent = names ? OSDynamicCast(OSString, names->getObject(0)) : NULL;
    OSDictionary *match;
    IOService *found = NULL;

    if (!parent) return false;
    match = IOService::resourceMatching(parent);
    if (match) {
        found = IOService::waitForMatchingService(match, kInterruptControllerWaitNS);
        match->release();
    }
    if (!found) return false;
    found->release();
    return true;
}

// a dwc3 core the firmware leaves clocked, powered, in host mode and halted across ExitBootServices
// (as on the x13s), so nothing here writes. a gated clock hangs the first read, so it is logged first
bool RavynXHCIPort::startDWC3(IOService *provider)
{
    fBARMap = provider->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
    if (!fBARMap || fBARMap->getLength() < kDWC3_GSNPSID + 4) {
        XHCI_Log("dwc3: %s has no usable reg", provider->getName());
        return false;
    }
    volatile UInt32 *dwc = (volatile UInt32 *)fBARMap->getVirtualAddress();

    XHCI_Log("dwc3: first read of the core at %016llx",
             (unsigned long long)fBARMap->getPhysicalAddress());
    UInt32 id = dwc[kDWC3_GSNPSID / 4];
    UInt32 gctl = dwc[kDWC3_GCTL / 4];
    XHCI_Log("dwc3: GSNPSID=%08x GCTL=%08x GUSB2PHYCFG=%08x GUSB3IPECTL=%08x",
             id, gctl, dwc[kDWC3_GUSB2PHYCFG / 4], dwc[kDWC3_GUSB3PIPECTL / 4]);
    if ((id >> 16) != kDWC3_USB31_ID) {
        XHCI_Log("dwc3: not a usb31 core, leaving it alone");
        return false;
    }
    if (kDWC3_GCTL_PRTCAP(gctl) != 1) {
        XHCI_Log("dwc3: core is not in host mode, leaving it alone");
        return false;
    }
    // HCCPARAMS1.AC64 is set, so buffers may sit above 4 GiB. Page alignment keeps each
    // one off cache lines the cpu shares with anything else, which dmaFlush relies on
    fDMAMask = 0xFFFFFFFFFFFFF000ULL;

    UInt32 poll = 0;
    if (PE_parse_boot_argn("pdxhci_poll", &poll, sizeof(poll)) && poll)
        XHCI_Log("dwc3: pdxhci_poll set, polled");
    else if (!interruptControllerReady(provider))
        XHCI_Log("dwc3: %s has no usable interrupt, polled", provider->getName());
    else
        fPlatformInterrupt = true;
    return true;
}

// allwinner a733 usb3.1 drd (dwc3) as a usb2-only host. register facts: A733 user manual v1.00
// (UM) and the arm pck-600 trm r0p4 (PPU registers). dwc3 global bits: FreeBSD dwc3.h (BSD-2).
// order: power domain, serdes subsystem reset and config clock, the controller's ccu clocks and
// reset, the subsystem's bus clocks and pipe clock select, usb2 phy power-up, phy reset release,
// then a dwc3 core soft reset into host mode. reset before gate follows UM 4.1.4.4
#define kA733DRDPhys        0x06A00000ULL   // UM 18.4.4.1 USB3P1_DRD, xhci at +0, dwc3 globals at +0xc100
#define kA733DRDLen         0x00100000ULL
#define kA733U2PHYPhys      0x06B00000ULL   // UM 18.4.5, usb2 phy application registers
#define kA733SubsysPhys     0x06C00000ULL   // UM 18.2.5 SERDES_SUBSYS_APP
#define kA733CCUPhys        0x02002000ULL
#define kA733PPUPhys        0x07060000ULL   // UM memory map, one pck-600 ppu per 4 KB
// the dwc3 node's power-domains cell in the board's device tree is 8
#define kA733PPUDomain      8
#define kPPU_PWPR           0x000           // pck-600 trm table 3-1
#define kPPU_PWSR           0x008
#define kPPU_ON             0x8u            // read back on the board for powered domains
// ccu, UM 4.1.6.199-209 and 4.1.6.82/83
#define kCCU_AHB_MAT        0x05c0
#define kAHB_SERDES         (1u << 8)
#define kCCU_MBUS_MAT       0x05e0
#define kMBUS_SERDES        (1u << 28)
#define kCCU_USB2_U2_REF    0x1348          // 31 gate, 26:24 src 0 = 24 MHz
#define kCCU_USB2_SUSPEND   0x1350          // 31 gate, 24 src 1 = 24 MHz
#define kCCU_USB2_MF        0x1354          // 31 gate, 26:24 src 0 = 24 MHz
#define kCCU_USB2_BGR       0x135c          // 16 reset, 1 = deassert
#define kCCU_USB2_U2_PIPE   0x1364          // 31 gate, 26:24 src 0 = 24 MHz
#define kCCU_SERDES_CFG     0x13c0          // 31 gate, 26:24 src 0 = 24 MHz
#define kCCU_SERDES_BGR     0x13c4          // 16 reset, 1 = deassert
#define kCCU_GATE           (1u << 31)
#define kCCU_RST            (1u << 16)
// SUBSYS_USB3P1_BGR, UM 18.2.6.2
#define kSUBSYS_USB3P1_BGR  0x0008
#define kUSB3P1_PIPE_CCU    (1u << 20)      // pipe clock from the ccu, the usb2-only case
#define kUSB3P1_ACLK_EN     (1u << 17)
#define kUSB3P1_HCLK_EN     (1u << 16)
#define kUSB3P1_U2PHY_RSTN  (1u << 4)
// U2P0_PHYCTL, UM 18.4.5.2 (default 0x0002_2418)
#define kU2PHY_PHYCTL       0x10
#define kU2PHY_OTGDISABLE   (1u << 10)
#define kU2PHY_VBUSVLDEXT   (1u << 5)
#define kU2PHY_VBUSVLDSEL   (1u << 4)
#define kU2PHY_SIDDQ        (1u << 3)
// dwc3 globals, FreeBSD dwc3.h
#define kDWC3_GCTL_CORESOFTRESET (1u << 11)
#define kDWC3_GCTL_PRTCAPDIR_MASK (3u << 12)
#define kDWC3_GCTL_PRTCAP_HOST (1u << 12)
#define kDWC3_GUSB2PHYCFG_SUSPHY (1u << 6)
#define kDWC3_GUSB2PHYCFG_ENBLSLPM (1u << 8)
#define kDWC3_GUSB3PIPECTL_SUSPHY (1u << 17)

static IOMemoryMap *
a733Map(UInt64 phys, UInt64 len)
{
    IODeviceMemory *mem = IODeviceMemory::withRange(phys, len);
    if (!mem) return NULL;
    IOMemoryMap *map = mem->map(kIOMapInhibitCache);
    mem->release();
    return map;
}

#define A733_RD(b, o)       (((volatile UInt32 *)(b))[(o) / 4])
#define A733_WR(b, o, v)    (((volatile UInt32 *)(b))[(o) / 4] = (v))

bool RavynXHCIPort::startA733(IOService *provider)
{
    IOMemoryMap *ccuMap = a733Map(kA733CCUPhys, 0x2000);
    IOMemoryMap *ppuMap = a733Map(kA733PPUPhys + kA733PPUDomain * 0x1000, 0x1000);
    IOMemoryMap *subMap = a733Map(kA733SubsysPhys, 0x1000);
    IOMemoryMap *phyMap = a733Map(kA733U2PHYPhys, 0x1000);
    bool ok = false;

    if (!ccuMap || !ppuMap || !subMap || !phyMap) {
        XHCI_Log("a733: cannot map the ccu, ppu, subsystem or phy");
        goto out;
    }
    {
    volatile UInt8 *ccu = (volatile UInt8 *)ccuMap->getVirtualAddress();
    volatile UInt8 *ppu = (volatile UInt8 *)ppuMap->getVirtualAddress();
    volatile UInt8 *sub = (volatile UInt8 *)subMap->getVirtualAddress();
    volatile UInt8 *phy = (volatile UInt8 *)phyMap->getVirtualAddress();

    XHCI_Log("a733: before: ppu%u %08x/%08x ahb %08x mbus %08x serdes %08x/%08x usb2 bgr %08x subsys %08x phyctl %08x",
             kA733PPUDomain, A733_RD(ppu, kPPU_PWPR), A733_RD(ppu, kPPU_PWSR), A733_RD(ccu, kCCU_AHB_MAT),
             A733_RD(ccu, kCCU_MBUS_MAT), A733_RD(ccu, kCCU_SERDES_CFG), A733_RD(ccu, kCCU_SERDES_BGR),
             A733_RD(ccu, kCCU_USB2_BGR), A733_RD(sub, kSUBSYS_USB3P1_BGR), A733_RD(phy, kU2PHY_PHYCTL));

    if ((A733_RD(ppu, kPPU_PWSR) & 0xf) != kPPU_ON) {
        A733_WR(ppu, kPPU_PWPR, (A733_RD(ppu, kPPU_PWPR) & ~0xfu) | kPPU_ON);
        for (int i = 0; i < 1000 && (A733_RD(ppu, kPPU_PWSR) & 0xf) != kPPU_ON; i++) IODelay(10);
        if ((A733_RD(ppu, kPPU_PWSR) & 0xf) != kPPU_ON) {
            XHCI_Log("a733: power domain %u stays off (%08x)", kA733PPUDomain, A733_RD(ppu, kPPU_PWSR));
            goto out;
        }
    }
    if ((A733_RD(ccu, kCCU_AHB_MAT) & kAHB_SERDES) == 0 || (A733_RD(ccu, kCCU_MBUS_MAT) & kMBUS_SERDES) == 0) {
        XHCI_Log("a733: serdes ahb or mbus gate is off, not touching the controller");
        goto out;
    }

    // serdes subsystem: reset released, then its config clock (UM 4.1.4.4: reset first, then the gate)
    A733_WR(ccu, kCCU_SERDES_BGR, A733_RD(ccu, kCCU_SERDES_BGR) | kCCU_RST);
    A733_WR(ccu, kCCU_SERDES_CFG, kCCU_GATE);
    // the controller's clocks from 24 MHz, then its reset
    A733_WR(ccu, kCCU_USB2_U2_REF, kCCU_GATE);
    A733_WR(ccu, kCCU_USB2_SUSPEND, kCCU_GATE | (1u << 24));
    A733_WR(ccu, kCCU_USB2_MF, kCCU_GATE);
    A733_WR(ccu, kCCU_USB2_U2_PIPE, kCCU_GATE);
    A733_WR(ccu, kCCU_USB2_BGR, A733_RD(ccu, kCCU_USB2_BGR) | kCCU_RST);
    IODelay(10);

    // subsystem bus clocks with the pipe clock from the ccu, the phy still in reset
    A733_WR(sub, kSUBSYS_USB3P1_BGR, (A733_RD(sub, kSUBSYS_USB3P1_BGR) & ~((1u << 21) | kUSB3P1_U2PHY_RSTN)) |
            kUSB3P1_PIPE_CCU | kUSB3P1_ACLK_EN | kUSB3P1_HCLK_EN);
    IODelay(10);

    // usb2 phy: host, vbus valid from the external comparator source, powered up, then out of reset
    UInt32 ctl = A733_RD(phy, kU2PHY_PHYCTL);
    ctl |= kU2PHY_OTGDISABLE | kU2PHY_VBUSVLDEXT | kU2PHY_VBUSVLDSEL;
    ctl &= ~kU2PHY_SIDDQ;
    A733_WR(phy, kU2PHY_PHYCTL, ctl);
    IODelay(100);
    A733_WR(sub, kSUBSYS_USB3P1_BGR, A733_RD(sub, kSUBSYS_USB3P1_BGR) | kUSB3P1_U2PHY_RSTN);
    IODelay(1000);

    XHCI_Log("a733: after: serdes %08x/%08x usb2 bgr %08x u2ref %08x pipe %08x subsys %08x phyctl %08x",
             A733_RD(ccu, kCCU_SERDES_CFG), A733_RD(ccu, kCCU_SERDES_BGR), A733_RD(ccu, kCCU_USB2_BGR),
             A733_RD(ccu, kCCU_USB2_U2_REF), A733_RD(ccu, kCCU_USB2_U2_PIPE), A733_RD(sub, kSUBSYS_USB3P1_BGR),
             A733_RD(phy, kU2PHY_PHYCTL));
    }

    fBARMap = a733Map(kA733DRDPhys, kA733DRDLen);
    if (!fBARMap) {
        XHCI_Log("a733: cannot map the controller");
        goto out;
    }
    {
    volatile UInt32 *dwc = (volatile UInt32 *)fBARMap->getVirtualAddress();
    UInt32 id = dwc[kDWC3_GSNPSID / 4];
    XHCI_Log("a733: GSNPSID=%08x GCTL=%08x GUSB2PHYCFG=%08x GUSB3PIPECTL=%08x", id, dwc[kDWC3_GCTL / 4],
             dwc[kDWC3_GUSB2PHYCFG / 4], dwc[kDWC3_GUSB3PIPECTL / 4]);
    if ((id >> 16) != kDWC3_USB31_ID) {
        XHCI_Log("a733: no usb31 core answering");
        goto out;
    }
    // core soft reset into host mode, the phys kept out of suspend
    dwc[kDWC3_GCTL / 4] |= kDWC3_GCTL_CORESOFTRESET;
    IODelay(100);
    dwc[kDWC3_GUSB2PHYCFG / 4] &= ~(kDWC3_GUSB2PHYCFG_SUSPHY | kDWC3_GUSB2PHYCFG_ENBLSLPM);
    dwc[kDWC3_GUSB3PIPECTL / 4] &= ~kDWC3_GUSB3PIPECTL_SUSPHY;
    dwc[kDWC3_GCTL / 4] = (dwc[kDWC3_GCTL / 4] & ~(kDWC3_GCTL_PRTCAPDIR_MASK | kDWC3_GCTL_CORESOFTRESET)) |
                          kDWC3_GCTL_PRTCAP_HOST;
    IODelay(1000);
    XHCI_Log("a733: host mode: GCTL=%08x GUSB2PHYCFG=%08x GUSB3PIPECTL=%08x", dwc[kDWC3_GCTL / 4],
             dwc[kDWC3_GUSB2PHYCFG / 4], dwc[kDWC3_GUSB3PIPECTL / 4]);
    }
    XHCI_Log("a733: polled (the dwc3 child node's interrupt is not published)");
    ok = true;
out:
    OSSafeReleaseNULL(ccuMap);
    OSSafeReleaseNULL(ppuMap);
    OSSafeReleaseNULL(subMap);
    OSSafeReleaseNULL(phyMap);
    return ok;
}

// tegra x1: PDTegraXUSB has powered the host, set up the pads and started the falcon, its
// nub carries only the xhci window and the host interrupt
bool RavynXHCIPort::startTegra(IOService *provider)
{
    fBARMap = provider->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
    if (!fBARMap) {
        XHCI_Log("tegra: %s has no xhci window", provider->getName());
        return false;
    }
    XHCI_Log("tegra: xhci at %016llx, caplength/version %08x",
             (unsigned long long)fBARMap->getPhysicalAddress(),
             ((volatile UInt32 *)fBARMap->getVirtualAddress())[0]);

    UInt32 poll = 0;
    if (PE_parse_boot_argn("pdxhci_poll", &poll, sizeof(poll)) && poll)
        XHCI_Log("tegra: pdxhci_poll set, polled");
    else if (!interruptControllerReady(provider))
        XHCI_Log("tegra: %s has no usable interrupt, polled", provider->getName());
    else
        fPlatformInterrupt = true;
    return true;
}

void RavynXHCIPort::dmaFlush(const volatile void *va, UInt64 len) const
{
    if (!fNonCoherent || !va || !len) return;
#if defined(__arm64__)
    UInt64 p = (UInt64)va & ~63ULL;
    UInt64 end = (UInt64)va + len;

    for (; p < end; p += 64) {
        __asm__ volatile ("dc civac, %0" :: "r"(p) : "memory");
    }
    __asm__ volatile ("dsb sy" ::: "memory");
#endif
}

void RavynXHCIPort::dmaFlushContexts()
{
    if (!fNonCoherent) return;
    if (fDCBAA) dmaFlush(fDCBAA, (fMaxSlots + 1) * sizeof(UInt64));
    for (UInt32 i = 1; i < 64; i++) {
        if (fSlots[i].inputCtxMem) dmaFlush(fSlots[i].inputCtxMem->getBytesNoCopy(), inputCtxBytes());
        if (fSlots[i].deviceCtxMem) dmaFlush(fSlots[i].deviceCtxMem->getBytesNoCopy(), deviceCtxBytes());
    }
}

static bool
boardHas(const char *prop, const char *want)
{
    IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
    OSData *d = root != NULL ? OSDynamicCast(OSData, root->getProperty(prop)) : NULL;
    const char *c = d != NULL ? (const char *)d->getBytesNoCopy() : NULL;
    bool found = false;

    for (size_t off = 0; c != NULL && !found && off < d->getLength(); off += strlen(c + off) + 1)
        found = strcmp(c + off, want) == 0;
    OSSafeReleaseNULL(root);
    return found;
}

// the x1e80100 adsp takes over the usb-c ports when it boots, so the host controllers wait for PDQcomPAS
static void
waitForAdsp(void)
{
    uint64_t t0, t1, ns;
    IOService *svc;
    OSDictionary *match;

    if (!boardHas("pd,board-compatible", "qcom,x1e80100") && !boardHas("compatible", "qcom,x1e80100"))
        return;
    IOLog("RavynXHCIPort: waiting up to 20 s for the adsp (PDQcomADSP)\n");
    clock_get_uptime(&t0);
    match = IOService::resourceMatching("PDQcomADSP");
    svc = match != NULL ? IOService::waitForMatchingService(match, 20ULL * NSEC_PER_SEC) : NULL;
    clock_get_uptime(&t1);
    absolutetime_to_nanoseconds(t1 - t0, &ns);
    IOLog("RavynXHCIPort: adsp %s after %llu ms\n", svc != NULL ? "ready" : "wait timed out", ns / 1000000);
    OSSafeReleaseNULL(match);
    OSSafeReleaseNULL(svc);
}

bool RavynXHCIPort::start(IOService *provider)
{
    if (!OSDynamicCast(IOPCIDevice, provider) && isCompatible(provider, kDWC3Compatible))
        waitForAdsp();
    fPCI = OSDynamicCast(IOPCIDevice, provider);
    fProvider = provider;
    fDMAMask = fPCI ? 0xFFFFFFFFFFFFFFFFULL : 0xFFFFFFFFULL;
    fNonCoherent = (fPCI == NULL);
    gXHCIUseIOLog = gXHCIUseIOLog || fNonCoherent;
    if (!fPCI) XHCI_Log("start on %s", provider->getName());
    if (!super::start(provider)) return false;

    fProvider->retain();
    if (fPCI) {
        fPCI->setMemoryEnable(true);
        fPCI->setBusMasterEnable(true);
    }

    fCmdLock = IOLockAlloc();
    if (!fCmdLock) {
        XHCI_Log("Failed to alloc command lock");
        return false;
    }
    fEventLock = IOLockAlloc();
    if (!fEventLock) {
        XHCI_Log("Failed to alloc event lock");
        return false;
    }
    bzero(fXferDone, sizeof(fXferDone));
    fCmdDonePending = false;

    fWorkLoop = NULL;
    fInterruptSource = NULL;
    fInterruptsEnabled = false;
    fPlatformInterrupt = false;
    fEventWaitLock = NULL;
    fDeliverLock = NULL;
    fMSCLock = NULL;
    fMSCDMA = NULL;
    fEventWaitChannel = 0;
    fEventGeneration = 0;
    fPortChangePending = false;
    fHotplugWaitChannel = 0;
    fUSBBus = NULL;

    if (fPCI) {
        uint16_t vendor = fPCI->configRead16(kIOPCIConfigVendorID);
        uint16_t device = fPCI->configRead16(kIOPCIConfigDeviceID);
        uint32_t classCode = fPCI->configRead32(kIOPCIConfigRevisionID) >> 8;
        XHCI_Log("start provider=%p pci%x,%x pciclass,%06x", provider, vendor, device, classCode);

        fBARMap = mapUsableBAR(fPCI, kIOPCIConfigBaseAddress0);
        if (!fBARMap) mapBARFromAssignedAddresses(fPCI, &fBARDesc, &fBARMap);
        if (!fBARMap) mapBARFromConfig(fPCI, &fBARDesc, &fBARMap);
    } else if (isCompatible(provider, kDWC3Compatible)) {
        if (!startDWC3(provider)) return false;
    } else if (isCompatible(provider, kA733DWC3Compatible)) {
        if (!startA733(provider)) return false;
    } else if (strcmp(provider->getName(), kTegraXHCIName) == 0) {
        if (!startTegra(provider)) return false;
    }
    if (!fBARMap) {
        XHCI_Log("Failed to map BAR0!");
        return false;
    }

    fCapRegs = (volatile UInt8 *)fBARMap->getVirtualAddress();
    fBARLength = (UInt64)fBARMap->getLength();

    // nothing read here is trustworthy until the window decodes. a BAR in an unassigned bridge aperture
    // reads all ones, giving CAPLENGTH 0xff and doorbell/runtime pointers outside the mapping
    UInt32 capId = capRead32(XHCI_CAPLENGTH);
    UInt8 capLength = (UInt8)(capId & 0xff);
    if (capId == 0xFFFFFFFFU || capId == 0) {
        XHCI_Log("BAR0 not decoding (CAPLENGTH/HCIVERSION=%08x), refusing to attach", capId);
        return false;
    }
    if (capLength < 0x20 || (UInt64)capLength + XHCI_PORTREGS_BASE > fBARLength) {
        XHCI_Log("bad CAPLENGTH %u for a 0x%llx-byte BAR, refusing to attach",
                capLength, (unsigned long long)fBARLength);
        return false;
    }
    fOpRegs = fCapRegs + capLength;

    UInt32 hcsp1 = capRead32(XHCI_HCSPARAMS1);
    UInt32 hccp1 = capRead32(XHCI_HCCPARAMS1);
    fMaxSlots = XHCI_HCSP1_MAXSLOTS(hcsp1);
    fMaxPorts = XHCI_HCSP1_MAXPORTS(hcsp1);
    fContextSize = XHCI_HCCP1_CSZ(hccp1) ? 64 : 32;
    if (hcsp1 == 0xFFFFFFFFU || fMaxSlots == 0 || fMaxPorts == 0 ||
        (UInt64)capLength + XHCI_PORTREGS_BASE +
        (UInt64)fMaxPorts * XHCI_PORTREGS_SIZE > fBARLength) {
        XHCI_Log("implausible HCSPARAMS1=%08x (slots=%u ports=%u) for a 0x%llx-byte BAR, "
                "refusing to attach", hcsp1, fMaxSlots, fMaxPorts,
                (unsigned long long)fBARLength);
        return false;
    }

    UInt32 dboff = capRead32(XHCI_DBOFF) & ~0x3U;
    UInt32 rtsoff = capRead32(XHCI_RTSOFF) & ~0x1FU;
    // the doorbell array and the runtime regs (header plus interrupter 0) must fit in the mapping or the first access faults
    if ((UInt64)dboff + ((UInt64)fMaxSlots + 1) * 4 > fBARLength ||
        (UInt64)rtsoff + 0x40 > fBARLength) {
        XHCI_Log("DBOFF=%x/RTSOFF=%x outside the 0x%llx-byte BAR, refusing to attach",
                dboff, rtsoff, (unsigned long long)fBARLength);
        return false;
    }
    fDBRegs = fCapRegs + dboff;
    fRTRegs = fCapRegs + rtsoff;

    XHCI_Log("caplen=%u maxslots=%u maxports=%u ctxsize=%u dboff=%x rtsoff=%x",
            capLength, fMaxSlots, fMaxPorts, fContextSize, dboff, rtsoff);
    XHCI_Log("HCSPARAMS1=%08x HCCPARAMS1=%08x AC64=%u CSZ=%u xECP=%x",
            hcsp1, hccp1, XHCI_HCCP1_AC64(hccp1), XHCI_HCCP1_CSZ(hccp1),
            XHCI_HCCP1_XECP(hccp1));
    XHCI_Log("HCSPARAMS2=%08x HCSPARAMS3=%08x HCCPARAMS2=%08x PAGESIZE=%08x",
            capRead32(XHCI_HCSPARAMS2), capRead32(XHCI_HCSPARAMS3),
            capRead32(XHCI_HCCPARAMS2), opRead32(XHCI_PAGESIZE));

    claimBIOSOwnership();

    if (!resetController()) {
        XHCI_Log("controller reset failed");
        return false;
    }
    XHCI_Log("checkpoint after resetController: USBCMD=%08x USBSTS=%08x",
            opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));

    parseExtendedCapabilities();

    if (!setupDCBAA() || !setupCommandRing() || !setupEventRing()) {
        XHCI_Log("ring/DCBAA setup failed");
        return false;
    }
    XHCI_Log("checkpoint after ring/DCBAA setup: USBCMD=%08x USBSTS=%08x",
            opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));

    // an msi vector when the pci nub offers one (sources after intx at 0, as in IOVirtIOGPU), else intx.
    // waiters poll serviceEventRing() anyway, so a failure just leaves fInterruptsEnabled false
    fEventWaitLock = IOLockAlloc();
    fDeliverLock = IORecursiveLockAlloc();
    fMSCLock = IOLockAlloc();
    fUASLock = IOLockAlloc();
    fBOTCBWMem = fBOTCSWMem = fBOTDataMem = NULL;
    fBOTCommands = fBOTBytes = 0;
    {
        UInt32 prof = 0;
        gBOTProf.enabled = PE_parse_boot_argn("pdxhci_botprof", &prof, sizeof(prof)) && prof;
    }
    fBOTTime = 0;
    int irqSource = 0, irqType = 0;
    if (fPCI) {
        int type = 0;
        for (int i = 1; i < 8 && fPCI->getInterruptType(i, &type) == kIOReturnSuccess; i++) {
            if (type & kIOInterruptTypePCIMessaged) { irqSource = i; break; }
        }
        fPCI->getInterruptType(irqSource, &irqType);
    }
    // pdxhci_poll=1 also keeps a PCI controller polled, so a VM waits the way the laptop's controllers do
    UInt32 polled = 0;
    if (fPCI && PE_parse_boot_argn("pdxhci_poll", &polled, sizeof(polled)) && polled)
        XHCI_Log("pdxhci_poll set, polled");
    else
        polled = 0;
    fWorkLoop = (fEventWaitLock && !polled && (fPCI || fPlatformInterrupt)) ? IOWorkLoop::workLoop() : NULL;
    if (fWorkLoop) {
        fIrqSource = irqSource;
        fInterruptSource = IOInterruptEventSource::interruptEventSource(
            this, &RavynXHCIPort::interruptOccurredStatic, fProvider, irqSource);
        if (fInterruptSource && fWorkLoop->addEventSource(fInterruptSource) == kIOReturnSuccess) {
            fInterruptSource->enable();
            opWrite32(XHCI_USBCMD, opRead32(XHCI_USBCMD) | XHCI_USBCMD_INTE);
            fInterruptsEnabled = true;
            XHCI_Log("using %s interrupt (source %d type %x)",
                     !fPCI ? "device tree" : (irqType & kIOInterruptTypePCIMessaged) ? "MSI" : "INTx",
                     irqSource, irqType);
        } else {
            if (fInterruptSource) { fInterruptSource->release(); fInterruptSource = NULL; }
            XHCI_Log("interrupt source %d registration failed, event ring stays polling-only", irqSource);
        }
    }

    // CONFIG.MaxSlotsEn
    opWrite32(XHCI_CONFIG, fMaxSlots);
    XHCI_Log("checkpoint after CONFIG write: USBCMD=%08x USBSTS=%08x",
            opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));

    // run
    opWrite32(XHCI_USBCMD, opRead32(XHCI_USBCMD) | XHCI_USBCMD_RS);
    XHCI_Log("checkpoint after RS write: USBCMD=%08x USBSTS=%08x",
            opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));

    bzero(fMSC, sizeof(fMSC));
    bzero(fDiskNubs, sizeof(fDiskNubs));
    bzero(fBulk, sizeof(fBulk));
    bzero(fSlots, sizeof(fSlots));
    bzero(fSlotRootPort, sizeof(fSlotRootPort));
    bzero(fUSBDeviceNubs, sizeof(fUSBDeviceNubs));
    bzero(fSlotRoute, sizeof(fSlotRoute));
    bzero(fHubs, sizeof(fHubs));
    bzero(fPortOccupied, sizeof(fPortOccupied));
    bzero(fResetTries, sizeof(fResetTries));

    fUSBBus = OSTypeAlloc(RavynXHCIUSBBus);
    if (fUSBBus && !fUSBBus->initWithPort(this)) {
        fUSBBus->release();
        fUSBBus = NULL;
    }
    if (!fUSBBus)
        XHCI_Log("failed to create RavynXHCIUSBBus - generic USB devices (composite etc) won't be published");

    checkInterruptDelivery();

    scanPorts();

    registerService();

    fHotplugRunning = true;
    thread_t hpThread = THREAD_NULL;
    if (kernel_thread_start((thread_continue_t)&RavynXHCIPort::hotplugThread, this, &hpThread) == KERN_SUCCESS) {
        thread_deallocate(hpThread);
    } else {
        XHCI_Log("failed to start hotplug poll thread");
        fHotplugRunning = false;
    }
    // a restart or the watchdog deadline halts the controller so no dma outlives this kernel
    setProperty("pd-quiesce", true);
    fRestartNotifier = registerPrioritySleepWakeInterest(&RavynXHCIPort::restartHandler, this, NULL);
    return true;
}

void RavynXHCIPort::stop(IOService *provider)
{
    if (fRestartNotifier) { fRestartNotifier->remove(); fRestartNotifier = NULL; }
    quiesce("stop");
    super::stop(provider);
}

// run/stop off, wait for halted, then a host controller reset
void RavynXHCIPort::quiesce(const char *why)
{
    UInt32 sts = 0;

    if (fQuiesced) return;
    fQuiesced = true;
    fHotplugRunning = false;
    if (fOpRegs) {
        opWrite32(XHCI_USBCMD, opRead32(XHCI_USBCMD) & ~(XHCI_USBCMD_RS | XHCI_USBCMD_INTE));
        for (int i = 0; i < 2000 && !(opRead32(XHCI_USBSTS) & XHCI_USBSTS_HCH); i++) {
            IODelay(10);
        }
        bool dbc = dbcResetBegin(fPCI);
        opWrite32(XHCI_USBCMD, opRead32(XHCI_USBCMD) | XHCI_USBCMD_HCRST);
        for (int i = 0; i < 10000 && (opRead32(XHCI_USBCMD) & XHCI_USBCMD_HCRST); i++) {
            IODelay(10);
        }
        dbcResetEnd(dbc);
        sts = opRead32(XHCI_USBSTS);
    }
    IOLog("RavynXHCIPort: quiesced for %s, USBCMD=%08x USBSTS=%08x\n", why,
          fOpRegs ? opRead32(XHCI_USBCMD) : 0, sts);
}

IOReturn RavynXHCIPort::restartHandler(void *target, void *, UInt32 messageType,
                                       IOService *, void *, vm_size_t)
{
    if (messageType == kIOMessageSystemWillRestart || messageType == kIOMessageSystemWillPowerOff)
        ((RavynXHCIPort *)target)->quiesce(messageType == kIOMessageSystemWillRestart ? "restart" : "power off");
    return kIOReturnSuccess;
}

IOReturn RavynXHCIPort::message(UInt32 type, IOService *provider, void *argument)
{
    if (type == kIOMessageSystemWillRestart || type == kIOMessageSystemWillPowerOff) {
        quiesce("watchdog deadline");
        return kIOReturnSuccess;
    }
    return super::message(type, provider, argument);
}

void RavynXHCIPort::free()
{
    fBulkStop = true;
    for (int i = 0; i < 16; i++) {
        if (fDiskNubs[i]) { fDiskNubs[i]->release(); fDiskNubs[i] = NULL; }
    }
    for (int slot = 0; slot < 64; slot++)
        OSSafeReleaseNULL(fUSBDeviceNubs[slot]);
    if (fWorkLoop && fInterruptSource)
        fWorkLoop->removeEventSource(fInterruptSource);
    if (fInterruptSource) { fInterruptSource->release(); fInterruptSource = NULL; }
    if (fWorkLoop) { fWorkLoop->release(); fWorkLoop = NULL; }
    if (fEventWaitLock) { IOLockFree(fEventWaitLock); fEventWaitLock = NULL; }
    if (fDeliverLock) { IORecursiveLockFree(fDeliverLock); fDeliverLock = NULL; }
    if (fMSCLock) { IOLockFree(fMSCLock); fMSCLock = NULL; }
    OSSafeReleaseNULL(fBOTCBWMem);
    OSSafeReleaseNULL(fBOTCSWMem);
    OSSafeReleaseNULL(fBOTDataMem);
    OSSafeReleaseNULL(fMSCDMA);
    if (fUSBBus) { fUSBBus->release(); fUSBBus = NULL; }

    if (fCmdLock) { IOLockFree(fCmdLock); fCmdLock = NULL; }
    if (fEventLock) { IOLockFree(fEventLock); fEventLock = NULL; }
    if (fBARMap) { fBARMap->release(); fBARMap = NULL; }
    if (fBARDesc) { fBARDesc->release(); fBARDesc = NULL; }
    if (fProvider) { fProvider->release(); fProvider = NULL; }
    super::free();
}

bool RavynXHCIPort::resetController()
{
    // stop if running
    if (!(opRead32(XHCI_USBSTS) & XHCI_USBSTS_HCH)) {
        opWrite32(XHCI_USBCMD, opRead32(XHCI_USBCMD) & ~XHCI_USBCMD_RS);
        for (int i = 0; i < 2000 && !(opRead32(XHCI_USBSTS) & XHCI_USBSTS_HCH); i++)
            IOSleep(1);
    }

    bool dbc = dbcResetBegin(fPCI);
    opWrite32(XHCI_USBCMD, opRead32(XHCI_USBCMD) | XHCI_USBCMD_HCRST);
    for (int i = 0; i < 2000; i++) {
        if (!(opRead32(XHCI_USBCMD) & XHCI_USBCMD_HCRST) &&
            !(opRead32(XHCI_USBSTS) & XHCI_USBSTS_CNR)) {
            dbcResetEnd(dbc);
            return true;
        }
        IOSleep(1);
    }
    XHCI_Log("reset timed out USBCMD=%08x USBSTS=%08x", opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));
    dbcResetEnd(dbc);
    return false;
}

void RavynXHCIPort::claimBIOSOwnership()
{
    UInt32 hccp1 = capRead32(XHCI_HCCPARAMS1);
    UInt32 off = XHCI_HCCP1_XECP(hccp1) * 4;

    for (int guard = 0; guard < 64 && off > 0 && (UInt64)off + 16 <= fBARLength; guard++) {
        UInt32 cap = *(volatile UInt32 *)(fCapRegs + off);
        UInt32 id = XHCI_XECP_ID(cap);
        UInt32 next = XHCI_XECP_NEXT(cap);

        if (id == XHCI_XECP_ID_LEGACY_SUPPORT) {
            volatile UInt32 *legSup = (volatile UInt32 *)(fCapRegs + off);
            volatile UInt32 *legCtl = (volatile UInt32 *)(fCapRegs + off + XHCI_LEGACY_CONTROL_STATUS);
            UInt32 before = *legSup;

            XHCI_Log("Legacy Support cap at %x before=%08x ctl=%08x", off, before, *legCtl);
            *legSup = before | XHCI_LEGACY_OS_OWNED;
            for (int i = 0; i < 1000; i++) {
                UInt32 now = *legSup;
                if ((now & XHCI_LEGACY_OS_OWNED) && !(now & XHCI_LEGACY_BIOS_OWNED)) {
                    break;
                }
                IOSleep(1);
            }

            // disable legacy SMI sources after handoff, left armed they can keep firmware in the path on some PCs
            *legCtl = 0;
            XHCI_Log("Legacy Support cap after=%08x ctl=%08x", *legSup, *legCtl);
        }

        if (!next) break;
        off += next * 4;
    }
}

void RavynXHCIPort::parseExtendedCapabilities()
{
    for (UInt32 i = 0; i < 64; i++) { fPortMajorRev[i] = 0; fPairedPort[i] = 0xFF; }

    UInt32 hccp1 = capRead32(XHCI_HCCPARAMS1);
    UInt32 xecpWords = XHCI_HCCP1_XECP(hccp1);
    if (!xecpWords) {
        XHCI_Log("no Extended Capabilities list; falling back to PORTSC.Speed guesses for port pairing");
        return;
    }

    // extended capabilities are relative to the MMIO base (fCapRegs)
    UInt32 off = xecpWords * 4;
    UInt8  usb2Ports[64]; UInt32 nUsb2 = 0;
    UInt8  usb3Ports[64]; UInt32 nUsb3 = 0;

    for (int guard = 0; guard < 64 && off > 0 && (UInt64)off + 16 <= fBARLength; guard++) {
        UInt32 dw0 = *(volatile UInt32 *)(fCapRegs + off);
        UInt32 id = XHCI_XECP_ID(dw0);
        UInt32 next = XHCI_XECP_NEXT(dw0);

        if (id == XHCI_XECP_ID_SUPPORTED_PROTOCOL) {
            UInt32 dw2 = *(volatile UInt32 *)(fCapRegs + off + 8);
            UInt32 majorRev = XHCI_SP_MAJOR_REV(dw0);
            UInt32 portOffset = XHCI_SP_PORT_OFFSET(dw2); // 1-based
            UInt32 portCount = XHCI_SP_PORT_COUNT(dw2);
            XHCI_Log("Extended Cap: Supported Protocol major=%u ports=[%u..%u]",
                    majorRev, portOffset, portOffset + portCount - 1);
            for (UInt32 p = portOffset; p < portOffset + portCount && p <= 64; p++) {
                UInt32 idx0 = p - 1; // 0-based
                if (idx0 >= 64) continue;
                fPortMajorRev[idx0] = (UInt8)majorRev;
                if (majorRev == 2 && nUsb2 < 64) usb2Ports[nUsb2++] = (UInt8)idx0;
                else if (majorRev == 3 && nUsb3 < 64) usb3Ports[nUsb3++] = (UInt8)idx0;
            }
        }

        if (!next) break;
        off += next * 4;
    }

    // the companion map is best-effort, for diagnostics only. USB3 hubs expose a SuperSpeed hub and a
    // USB2 companion hub, and the boot stick may show only on the USB2 view, so both views are scanned
    if (nUsb2 == nUsb3 && nUsb2 > 0) {
        for (UInt32 i = 0; i < nUsb2; i++) {
            fPairedPort[usb2Ports[i]] = usb3Ports[i];
            fPairedPort[usb3Ports[i]] = usb2Ports[i];
            XHCI_Log("Paired port %u (USB2) <-> port %u (USB3)", usb2Ports[i], usb3Ports[i]);
        }
    } else if (nUsb2 > 0 || nUsb3 > 0) {
        XHCI_Log("USB2 (%u) / USB3 (%u) root-port counts differ; scanning protocol views independently",
                nUsb2, nUsb3);
    }
}

bool RavynXHCIPort::setupDCBAA()
{
    UInt64 mask = fDMAMask;
    fDCBAAMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        (fMaxSlots + 1) * sizeof(UInt64), mask);
    if (!fDCBAAMem) return false;
    fDCBAA = (volatile UInt64 *)fDCBAAMem->getBytesNoCopy();
    bzero((void *)fDCBAA, (fMaxSlots + 1) * sizeof(UInt64));
    dmaFlush(fDCBAA, (fMaxSlots + 1) * sizeof(UInt64));
    XHCI_DMA_LOG("DCBAA", fDCBAAMem);
    opWrite64(XHCI_DCBAAP, fDCBAAMem->getPhysicalAddress());
    XHCI_Log("DCBAAP programmed=%016llx readback=%016llx",
            (unsigned long long)fDCBAAMem->getPhysicalAddress(),
            (unsigned long long)opRead64(XHCI_DCBAAP));

    // real silicon needs scratchpad pages: with a nonzero HCSPARAMS2 count, DCBAA[0] must point at their
    // address array before any command, or Enable Slot halts the controller with USBSTS.HSE
    UInt32 hcsp2 = capRead32(XHCI_HCSPARAMS2);
    UInt32 maxScratchHi = (hcsp2 >> 21) & 0x1F;
    UInt32 maxScratchLo = (hcsp2 >> 27) & 0x1F;
    UInt32 maxScratchpadBufs = (maxScratchHi << 5) | maxScratchLo;
    XHCI_Log("HCSPARAMS2=%08x maxScratchpadBufs=%u", hcsp2, maxScratchpadBufs);

    if (maxScratchpadBufs > 0) {
        // every buffer the controller asks for, it uses entries past a short array as scratch
        fScratchpadBufMem = IONew(IOBufferMemoryDescriptor *, maxScratchpadBufs);
        if (!fScratchpadBufMem) return false;
        bzero(fScratchpadBufMem, maxScratchpadBufs * sizeof(IOBufferMemoryDescriptor *));
        fScratchpadCount = maxScratchpadBufs;
        fScratchpadArrayMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
            maxScratchpadBufs * sizeof(UInt64), mask);
        if (!fScratchpadArrayMem) return false;
        XHCI_DMA_LOG("scratchArray", fScratchpadArrayMem);
        volatile UInt64 *scratchArray = (volatile UInt64 *)fScratchpadArrayMem->getBytesNoCopy();
        bzero((void *)scratchArray, maxScratchpadBufs * sizeof(UInt64));

        for (UInt32 i = 0; i < maxScratchpadBufs; i++) {
            IOBufferMemoryDescriptor *buf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
                kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, 0x1000, mask);
            if (!buf) return false;
            bzero((void *)buf->getBytesNoCopy(), 0x1000);
            dmaFlush(buf->getBytesNoCopy(), 0x1000);
            scratchArray[i] = buf->getPhysicalAddress();
            fScratchpadBufMem[i] = buf;
            if (i < 4 || i + 1 == maxScratchpadBufs) {
                XHCI_Log("scratch[%u]=%016llx%s", i,
                        (unsigned long long)scratchArray[i],
                        (scratchArray[i] > 0xFFFFFFFFULL) ? " above4G" : "");
            }
        }
        fDCBAA[0] = fScratchpadArrayMem->getPhysicalAddress();
        dmaFlush(scratchArray, maxScratchpadBufs * sizeof(UInt64));
        dmaFlush(fDCBAA, sizeof(UInt64));
        XHCI_Log("DCBAA[0] scratch array=%016llx",
                (unsigned long long)fDCBAA[0]);
    }
    return true;
}

bool RavynXHCIPort::allocRing(IOBufferMemoryDescriptor **outMem, volatile XHCITRB **outVirt, UInt32 trbCount)
{
    // Align each power-of-two segment to its size so it cannot cross a 64 KiB boundary.
    const UInt64 bytes = (UInt64)trbCount * sizeof(XHCITRB);
    if (!bytes || bytes > 65536 || (bytes & (bytes - 1))) return false;
    const UInt64 mask = fDMAMask & ~(bytes - 1);
    IOBufferMemoryDescriptor *mem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, bytes, mask);
    if (!mem) return false;
    volatile XHCITRB *virt = (volatile XHCITRB *)mem->getBytesNoCopy();
    bzero((void *)virt, bytes);
    dmaFlush(virt, bytes);
    *outMem = mem;
    *outVirt = virt;
    return true;
}

bool RavynXHCIPort::setupCommandRing()
{
    if (!allocRing(&fCmdRingMem, &fCmdRing, kRingTRBs)) return false;
    XHCI_DMA_LOG("cmdRing", fCmdRingMem);
    fCmdRingEnqueue = 0;
    fCmdRingCycle = 1;

    // link the last TRB back to TRB 0, toggle cycle
    UInt64 base = fCmdRingMem->getPhysicalAddress();
    fCmdRing[kRingTRBs - 1].param = base;
    fCmdRing[kRingTRBs - 1].status = 0;
    fCmdRing[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE; dmaFlush(&fCmdRing[kRingTRBs - 1], sizeof(XHCITRB));

    opWrite64(XHCI_CRCR, (base & ~0xFULL) | XHCI_CRCR_RCS);
    XHCI_Log("CRCR programmed=%016llx readback=%016llx link[param=%016llx control=%08x]",
            (unsigned long long)((base & ~0xFULL) | XHCI_CRCR_RCS),
            (unsigned long long)opRead64(XHCI_CRCR),
            (unsigned long long)fCmdRing[kRingTRBs - 1].param,
            fCmdRing[kRingTRBs - 1].control);
    return true;
}

bool RavynXHCIPort::setupEventRing()
{
    if (!allocRing(&fEventRingMem, &fEventRing, kEventRingTRBs)) return false;
    XHCI_DMA_LOG("eventRing", fEventRingMem);
    fEventRingDequeue = 0;
    fEventRingCycle = 1;

    UInt64 mask = fDMAMask;
    fERSTMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, 16, mask);
    if (!fERSTMem) return false;
    XHCI_DMA_LOG("ERST", fERSTMem);
    volatile UInt32 *erst = (volatile UInt32 *)fERSTMem->getBytesNoCopy();
    UInt64 ringBase = fEventRingMem->getPhysicalAddress();
    erst[0] = (UInt32)(ringBase & 0xFFFFFFFFU);
    erst[1] = (UInt32)(ringBase >> 32);
    erst[2] = kEventRingTRBs;
    erst[3] = 0;
    dmaFlush(erst, 16);

    rtWrite32(XHCI_RT_IR0 + XHCI_IR_ERSTSZ, 1);
    rtWrite64(XHCI_RT_IR0 + XHCI_IR_ERDP, ringBase);
    rtWrite64(XHCI_RT_IR0 + XHCI_IR_ERSTBA, fERSTMem->getPhysicalAddress());
    XHCI_Log("ERST entry base=%016llx size=%u ERSTBA=%016llx ERDP=%016llx",
            (unsigned long long)ringBase, kEventRingTRBs,
            (unsigned long long)rtRead64(XHCI_RT_IR0 + XHCI_IR_ERSTBA),
            (unsigned long long)rtRead64(XHCI_RT_IR0 + XHCI_IR_ERDP));

    // set IMAN.IE in case some silicon ties event posting to it
    rtWrite32(XHCI_RT_IR0 + XHCI_IR_IMAN, XHCI_IMAN_IE);
    // the reset value moderates interrupts to one per millisecond, which every synchronous
    // transfer would pay for. Bulk TDs raise one event each, so nothing needs the delay
    rtWrite32(XHCI_RT_IR0 + XHCI_IR_IMOD, 0);
    return true;
}

void RavynXHCIPort::pushTRB(volatile XHCITRB *ring, UInt32 &enqueue, UInt8 &cycle, UInt32 ringSizeTRBs,
                            UInt64 param, UInt32 status, UInt32 control)
{
    ring[enqueue].param = param;
    ring[enqueue].status = status;
    ring[enqueue].control = control | (cycle ? TRB_CYCLE : 0);
    dmaFlush(&ring[enqueue], sizeof(XHCITRB));
    enqueue++;
    if (enqueue == ringSizeTRBs - 1) {
        // the LINK TRB sits at ringSizeTRBs-1, toggle our cycle and loop. a TD continuing past it needs
        // the chain bit on the link too (xhci 1.1 4.11.5.1)
        ring[enqueue].control = (ring[enqueue].control & ~(TRB_CYCLE | TRB_CH)) | (control & TRB_CH) |
                                (cycle ? TRB_CYCLE : 0);
        dmaFlush(&ring[enqueue], sizeof(XHCITRB));
        enqueue = 0;
        cycle ^= 1;
    }
}

void RavynXHCIPort::interruptOccurredStatic(OSObject *owner, IOInterruptEventSource *sender, int count)
{
    RavynXHCIPort *self = OSDynamicCast(RavynXHCIPort, owner);
    if (!self)
        return;
    self->interruptOccurred(sender, count);
}

void RavynXHCIPort::interruptOccurred(IOInterruptEventSource *sender, int count)
{
    // USBSTS.EINT then IMAN.IP are write-1-to-clear (xhci 1.1 5.4.2). a level-triggered line stays
    // asserted until IP is clear
    opWrite32(XHCI_USBSTS, XHCI_USBSTS_EINT);
    UInt32 iman = rtRead32(XHCI_RT_IR0 + XHCI_IR_IMAN);
    rtWrite32(XHCI_RT_IR0 + XHCI_IR_IMAN, iman);

    serviceEventRing(true);
}

// tells a dead msi (interrupts stop counting) from a slow device (interrupts and events keep coming)
void RavynXHCIPort::logInterruptState(const char *why)
{
    IOLockLock(fEventLock);
    UInt32 intr = fIntrCount, intrEv = fIntrEvents, polled = fPolledEvents, torn = fTornEvents;
    uint64_t last = fLastIntrTime;
    IOLockUnlock(fEventLock);
    uint64_t ns = 0;
    if (last) absolutetime_to_nanoseconds(mach_absolute_time() - last, &ns);
    XHCI_Log("%s: msi=%d interrupts=%u (events %u) polled events=%u torn reads=%u last interrupt %llu ms ago "
             "IMAN=%08x ERDP=%016llx USBSTS=%08x",
             why, fInterruptsEnabled, intr, intrEv, polled, torn, last ? ns / 1000000ULL : 0ULL,
             rtRead32(XHCI_RT_IR0 + XHCI_IR_IMAN), (unsigned long long)rtRead64(XHCI_RT_IR0 + XHCI_IR_ERDP),
             opRead32(XHCI_USBSTS));
}

// whether an event's trb pointer falls in the td registered for this endpoint
bool RavynXHCIPort::eventInTD(UInt32 slot, UInt32 dci, UInt64 trb) const
{
    const XferCompletion &x = fXferDone[slot][dci];
    if (!x.matchActive) return true;
    if (trb < x.matchRingBase || trb >= x.matchRingBase + kRingTRBs * sizeof(XHCITRB)) return false;
    UInt32 idx = (UInt32)((trb - x.matchRingBase) / sizeof(XHCITRB));
    return ((idx + kRingTRBs - x.matchStart) % kRingTRBs) < x.matchCount;
}

void RavynXHCIPort::serviceEventRing(bool fromInterrupt)
{
    // sole event ring consumer: files each completion into the per-(slot,DCI) table or the command
    // slot, so concurrent waiters never discard each other's events
    bool portChange = false, filed = false;
    UInt32 consumed = 0;

    IOLockLock(fEventLock);
    if (fromInterrupt) {
        fIntrCount++;
        fLastIntrTime = mach_absolute_time();
    }
    for (;;) {
        dmaFlush(&fEventRing[fEventRingDequeue], sizeof(XHCITRB));
        // the cycle bit first, the rest only after it: the controller's write can land between two
        // loads, and a param read before it is the previous lap's trb pointer
        UInt64 earlyParam = fEventRing[fEventRingDequeue].param;
        UInt32 evControl = fEventRing[fEventRingDequeue].control;
        if ((evControl & TRB_CYCLE) != (fEventRingCycle ? TRB_CYCLE : 0))
            break; // ring empty (cycle bit doesn't match producer)
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        UInt64 evParam   = fEventRing[fEventRingDequeue].param;
        UInt32 evStatus  = fEventRing[fEventRingDequeue].status;
        if (earlyParam != evParam) {
            fTornEvents++;
            XHCI_Log("event %u read while the controller wrote it, trb %016llx was %016llx",
                     fEventRingDequeue, (unsigned long long)evParam, (unsigned long long)earlyParam);
        }
        consumed++;

        UInt32 type = TRB_TYPE(evControl);
        if (type == TRB_TYPE_CMD_COMPLETION) {
            fCmdDoneParam   = evParam;
            fCmdDoneCC      = TRB_CC(evStatus);
            fCmdDoneSlot    = TRB_GET_SLOT(evControl);
            fCmdDonePending = true;
            filed = true;
        } else if (type == TRB_TYPE_TRANSFER_EVENT) {
            UInt32 slot = TRB_GET_SLOT(evControl);
            UInt32 dci  = (evControl >> 16) & 0x1F; // endpoint ID field
            if (slot < 64 && fUAS[slot] && dci > 1) {
                uasEvent(slot, dci, evParam, evStatus);
                filed = true;
            } else if (slot < 64 && dci < 32 && fBulk[slot][dci]) {
                recordBulkEvent(slot, dci, evParam, evStatus);
                filed = true;   // the bulk thread sleeps on fEventWaitChannel too
            } else if (slot < 64 && dci < 32 && !eventInTD(slot, dci, evParam)) {
                // a late event for an abandoned td, not the one being waited for
                XHCI_Log("dropping stale transfer event slot=%u dci=%u trb=%016llx cc=%u",
                        slot, dci, (unsigned long long)evParam, TRB_CC(evStatus));
            } else if (slot < 64 && dci < 32) {
                if (dci == 1 && TRB_CC(evStatus) == TRB_CC_SHORT_PACKET) {
                    fXferDone[slot][dci].shortResidual = evStatus & 0xffffff;
                    fXferDone[slot][dci].shortTRB = evParam;
                }
                fXferDone[slot][dci].cc      = TRB_CC(evStatus);
                fXferDone[slot][dci].param   = evParam;
                fXferDone[slot][dci].status  = evStatus;
                fXferDone[slot][dci].control = evControl;
                fXferDone[slot][dci].pending = true;
                filed = true;
            }
        } else if (type == TRB_TYPE_PORT_STATUS_CHG) {
            XHCI_Log("port status change event, port %u", (UInt32)(evParam >> 24) & 0xff);
            portChange = true;
        }

        fEventRingDequeue++;
        if (fEventRingDequeue == kEventRingTRBs) { fEventRingDequeue = 0; fEventRingCycle ^= 1; }
        // write ERDP.EHB as 1 to acknowledge, real hardware posts no new events until it's cleared
        UInt64 newErdp = fEventRingMem->getPhysicalAddress() + fEventRingDequeue * sizeof(XHCITRB);
        rtWrite64(XHCI_RT_IR0 + XHCI_IR_ERDP, (newErdp & ~0xFULL) | XHCI_ERDP_EHB);
    }
    if (fromInterrupt) fIntrEvents += consumed;
    else fPolledEvents += consumed;
    // a poll can drain the event an interrupt was raised for before the controller sets EHB, and
    // with EHB left set the interrupter never fires again, so an empty pass clears it too
    if (!consumed && (rtRead32(XHCI_RT_IR0 + XHCI_IR_ERDP) & XHCI_ERDP_EHB)) {
        UInt64 erdp = fEventRingMem->getPhysicalAddress() + fEventRingDequeue * sizeof(XHCITRB);
        rtWrite64(XHCI_RT_IR0 + XHCI_IR_ERDP, (erdp & ~0xFULL) | XHCI_ERDP_EHB);
    }
    IOLockUnlock(fEventLock);

    // every waiter wakes: a completion this thread filed may belong to any of them
    if ((filed || portChange) && fEventWaitLock) {
        IOLockLock(fEventWaitLock);
        if (filed) {
            fEventGeneration++;
            IOLockWakeup(fEventWaitLock, &fEventWaitChannel, false);
        }
        if (portChange) {
            fPortChangePending = true;
            IOLockWakeup(fEventWaitLock, &fHotplugWaitChannel, true);
        }
        IOLockUnlock(fEventWaitLock);
    }
}

// one no-op command, then whether its completion raised an interrupt
bool RavynXHCIPort::interruptFires()
{
    IOLockLock(fEventLock);
    UInt32 before = fIntrCount;
    IOLockUnlock(fEventLock);
    UInt8 cc = 0;
    if (!doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_NOOP_CMD), &cc, NULL, 500))
        return false;
    // the waiter may have drained the event first, the interrupt still counts once it lands
    for (int i = 0; i < 50; i++) {
        IOLockLock(fEventLock);
        UInt32 now = fIntrCount;
        IOLockUnlock(fEventLock);
        if (now != before) return true;
        IOSleep(1);
    }
    return false;
}

// a controller whose interrupt never arrives: every BOT command then waits for the 2 ms backstop in
// each of its three phases. Seen after OVMF put BAR0 above 4 GiB, the nub had no range for it and
// the MSI-X table in BAR0 was never written. Try the other sources of the nub, a pin one with MSI off
void RavynXHCIPort::checkInterruptDelivery()
{
    if (!fInterruptsEnabled || !fWorkLoop || !fInterruptSource)
        return;
    if (interruptFires())
        return;
    // the capability list as the device has it: msi (05) and msi-x (11) control words, and the command register
    UInt8 msiOff = 0, msixOff = 0;
    if (fPCI) {
        UInt8 p = fPCI->configRead8(0x34) & 0xfc;
        for (int n = 0; p && n < 48; n++) {
            UInt8 id = fPCI->configRead8(p);
            if (id == 0x05) msiOff = p;
            if (id == 0x11) msixOff = p;
            p = fPCI->configRead8((UInt8)(p + 1)) & 0xfc;
        }
        XHCI_Log("no interrupt from source %d: command=%04x msi@%02x control=%04x msi-x@%02x control=%04x",
                 fIrqSource, fPCI->configRead16(0x04), msiOff, msiOff ? fPCI->configRead16((UInt8)(msiOff + 2)) : 0,
                 msixOff, msixOff ? fPCI->configRead16((UInt8)(msixOff + 2)) : 0);
    }
    for (int src = 0; src < 8; src++) {
        if (src == fIrqSource) continue;
        int type = 0;
        if (fProvider->getInterruptType(src, &type) != kIOReturnSuccess)
            break;
        // a pin interrupt is only sent with msi and msi-x off and the command register's disable bit clear
        if (fPCI && !(type & kIOInterruptTypePCIMessaged)) {
            if (msiOff) fPCI->configWrite16((UInt8)(msiOff + 2), fPCI->configRead16((UInt8)(msiOff + 2)) & ~0x0001);
            if (msixOff) fPCI->configWrite16((UInt8)(msixOff + 2), fPCI->configRead16((UInt8)(msixOff + 2)) & ~0x8000);
            fPCI->configWrite16(0x04, fPCI->configRead16(0x04) & ~0x0400);
        }
        IOInterruptEventSource *es = IOInterruptEventSource::interruptEventSource(
            this, &RavynXHCIPort::interruptOccurredStatic, fProvider, src);
        if (!es) continue;
        if (fWorkLoop->addEventSource(es) != kIOReturnSuccess) { es->release(); continue; }
        fInterruptSource->disable();
        es->enable();
        if (interruptFires()) {
            fWorkLoop->removeEventSource(fInterruptSource);
            fInterruptSource->release();
            fInterruptSource = es;
            fIrqSource = src;
            XHCI_Log("interrupt source %d (type %x) fires, using it", src, type);
            return;
        }
        es->disable();
        fWorkLoop->removeEventSource(es);
        es->release();
        fInterruptSource->enable();
    }
    XHCI_Log("no interrupt source fires, completions wait for the %u ms backstop", (unsigned)kEventWaitBackstopMs);
}

UInt32 RavynXHCIPort::eventGeneration()
{
    if (!fEventWaitLock) return 0;
    IOLockLock(fEventWaitLock);
    UInt32 generation = fEventGeneration;
    IOLockUnlock(fEventWaitLock);
    return generation;
}


// read the generation before draining the ring: if anything is filed after that, the generation
// has moved and this returns at once, so a wakeup between the check and the sleep isn't lost
void RavynXHCIPort::sleepForEvent(UInt32 generation, uint64_t until, uint64_t since)
{
    uint64_t backstop;

    if (!fInterruptsEnabled) {
        // Nothing wakes a polled controller's waiter. Each phase of a disk command finishes in microseconds,
        // and a 1 ms sleep for every phase made a command take over 3 ms: look again soon at first, and
        // only for a slow transfer sleep a whole millisecond. pdxhci_fastpoll=0 gives the old wait
        static int fast = -1;
        if (fast < 0) {
            UInt32 on = 1;
            PE_parse_boot_argn("pdxhci_fastpoll", &on, sizeof(on));
            fast = on != 0;
        }
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time() - since, &ns);
        if (!fast || ns >= 5 * NSEC_PER_MSEC || !fEventWaitLock)
            IOSleep(1);
        else if (ns < 200 * NSEC_PER_USEC)
            IODelay(5);
        else {
            clock_interval_to_deadline(50, kMicrosecondScale, &backstop);
            IOLockLock(fEventWaitLock);
            IOLockSleepDeadline(fEventWaitLock, &fEventWaitChannel, backstop, THREAD_UNINT);
            IOLockUnlock(fEventWaitLock);
        }
        return;
    }
    clock_interval_to_deadline(kEventWaitBackstopMs, kMillisecondScale, &backstop);
    IOLockLock(fEventWaitLock);
    if (fEventGeneration == generation)
        IOLockSleepDeadline(fEventWaitLock, &fEventWaitChannel, until < backstop ? until : backstop, THREAD_UNINT);
    IOLockUnlock(fEventWaitLock);
}

bool RavynXHCIPort::doCommand(UInt64 param, UInt32 status, UInt32 controlNoCycle,
                              UInt8 *outCC, UInt32 *outSlotId, UInt64 timeoutMs)
{
    IOLockLock(fCmdLock);

    // the TRB address lets us match the completion to this command. a late completion for an earlier
    // timed-out command was misattributed to the next one on real hardware
    UInt64 cmdTRBPhys = fCmdRingMem->getPhysicalAddress() + (UInt64)fCmdRingEnqueue * sizeof(XHCITRB);

    fCmdDonePending = false;
    dmaFlushContexts();
    pushTRB(fCmdRing, fCmdRingEnqueue, fCmdRingCycle, kRingTRBs, param, status, controlNoCycle);
    ringDoorbell(0, 0);

    bool ok = false;
    uint64_t deadline;
    clock_interval_to_deadline((UInt32)timeoutMs, kMillisecondScale, &deadline);
    uint64_t since = mach_absolute_time();
    for (;;) {
        UInt32 generation = eventGeneration();
        serviceEventRing();
        if (fCmdDonePending && fCmdDoneParam == cmdTRBPhys) {
            if (outCC) *outCC = fCmdDoneCC;
            if (outSlotId) *outSlotId = fCmdDoneSlot;
            fCmdDonePending = false;
            ok = true;
            break;
        }
        if (mach_absolute_time() >= deadline) break;
        sleepForEvent(generation, deadline, since);
    }
    // a command that never completes holds the ring, every later one queues behind it (xhci 1.2 4.6.1.2)
    if (!ok)
        abortCommandRing((unsigned)TRB_TYPE(controlNoCycle));
    dmaFlushContexts();
    IOLockUnlock(fCmdLock);
    if (!ok) {
        // dump enough state to tell a lost doorbell, a halted controller or a stopped command ring from an empty event ring
        UInt32 usbcmd = opRead32(XHCI_USBCMD);
        UInt32 usbsts = opRead32(XHCI_USBSTS);
        UInt64 crcr = opRead64(XHCI_CRCR);
        UInt64 erdp = rtRead64(XHCI_RT_IR0 + XHCI_IR_ERDP);
        UInt32 iman = rtRead32(XHCI_RT_IR0 + XHCI_IR_IMAN);
        UInt64 evParamDbg   = fEventRing[fEventRingDequeue].param;
        UInt32 evStatusDbg  = fEventRing[fEventRingDequeue].status;
        UInt32 evControlDbg = fEventRing[fEventRingDequeue].control;
        XHCI_Log("doCommand timed out (type=%u) USBCMD=%08x USBSTS=%08x CRCR=%016llx "
                "ERDP=%016llx IMAN=%08x deqIdx=%u expectCycle=%u eventAt[param=%016llx "
                "status=%08x control=%08x]",
                (unsigned)TRB_TYPE(controlNoCycle), usbcmd, usbsts,
                (unsigned long long)crcr, (unsigned long long)erdp, iman,
                fEventRingDequeue, fEventRingCycle,
                (unsigned long long)evParamDbg, evStatusDbg, evControlDbg);
    }
    return ok;
}

// abort the running command and wait for the ring to stop, the next doorbell restarts it at the following TRB
void RavynXHCIPort::abortCommandRing(unsigned type)
{
    uint64_t deadline;
    UInt64 crcr = opRead64(XHCI_CRCR);

    if (!(crcr & XHCI_CRCR_CRR))
        return;
    // the pointer bits are ignored while the ring runs, CA alone asks for the abort
    opWrite64(XHCI_CRCR, XHCI_CRCR_CA);
    clock_interval_to_deadline(5000, kMillisecondScale, &deadline);
    while (mach_absolute_time() < deadline) {
        serviceEventRing();
        crcr = opRead64(XHCI_CRCR);
        if (!(crcr & XHCI_CRCR_CRR))
            break;
        IOSleep(1);
    }
    // the aborted command's completion and the ring stopped event are drained above, neither matches a waiter
    serviceEventRing();
    fCmdDonePending = false;
    XHCI_Log("aborted stuck command (type=%u): ring %s, CRCR=%016llx", type,
             (crcr & XHCI_CRCR_CRR) ? "still running" : "stopped", (unsigned long long)crcr);
}

bool RavynXHCIPort::waitTransferEvent(UInt32 slotId, UInt32 epDCI, UInt8 *outCC, UInt32 timeoutMs,
                                      UInt32 *outResidual, UInt64 *outTRB)
{
    if (slotId >= 64 || epDCI >= 32) return false;
    uint64_t deadline, reringInterval, rering;
    clock_interval_to_deadline(timeoutMs, kMillisecondScale, &deadline);
    nanoseconds_to_absolutetime(50 * NSEC_PER_MSEC, &reringInterval);
    rering = mach_absolute_time() + reringInterval;
    uint64_t since = mach_absolute_time();
    for (;;) {
        UInt32 generation = eventGeneration();
        serviceEventRing();
        IOLockLock(fEventLock);
        if (fXferDone[slotId][epDCI].pending) {
            if (outCC) *outCC = fXferDone[slotId][epDCI].cc;
            if (outResidual) *outResidual = fXferDone[slotId][epDCI].status & 0xffffff;
            if (outTRB) *outTRB = fXferDone[slotId][epDCI].param;
            fXferDone[slotId][epDCI].pending = false;
            IOLockUnlock(fEventLock);
            return true;
        }
        IOLockUnlock(fEventLock);
        // re-ring the doorbell periodically: real hardware can strand a TD whose doorbell raced the TRB
        // store. harmless if the transfer is progressing
        uint64_t now = mach_absolute_time();
        if (now >= deadline) return false;
        if (now >= rering) {
            ringDoorbell(slotId, epDCI);
            rering = now + reringInterval;
        }
        sleepForEvent(generation, deadline < rering ? deadline : rering, since);
    }
}

void RavynXHCIPort::scanPorts()
{
    // power every port on, PP is read-write and isn't guaranteed set after HCRST, then let devices settle
    // before the first connect-status read
    for (UInt32 p = 0; p < fMaxPorts; p++) {
        UInt32 portsc = portRead32(p, XHCI_PORTSC);
        if (!(portsc & XHCI_PORTSC_PP)) {
            portWrite32(p, XHCI_PORTSC, (portsc & ~(XHCI_PORTSC_RW1CS | XHCI_PORTSC_PR)) | XHCI_PORTSC_PP);
        }
    }
    XHCI_Log("checkpoint after port power-up loop: USBCMD=%08x USBSTS=%08x",
            opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));
    IOSleep(20);

    // a hub powered from vbus we only just switched on needs time to come up before its reset
    if (fVbusOnAt) {
        uint64_t ns;

        absolutetime_to_nanoseconds(mach_absolute_time() - fVbusOnAt, &ns);
        if (ns < 1000000000ULL) IOSleep((UInt32)((1000000000ULL - ns) / 1000000ULL));
    }

    // poll a few rounds for CCS, a device still attaching doesn't show it on the first pass
    bool seen[64] = { false };
    for (int pass = 0; pass < 10; pass++) {
        bool anyNew = false;

        // USB3-view ports first, without marking paired USB2 ports consumed: USB3 hubs expose a separate
        // USB2 companion hub, and boot media or keyboards may be present only there
        for (UInt32 p = 0; p < fMaxPorts && p < 64; p++) {
            if (seen[p] || fPortMajorRev[p] != 3) continue;
            UInt32 portsc = portRead32(p, XHCI_PORTSC);
            if (!(portsc & XHCI_PORTSC_CCS)) continue;
            seen[p] = true;
            anyNew = true;
            fPortOccupied[p] = true;
            XHCI_Log("Port %u connected, portsc=%08x speed=%u", p, portsc, XHCI_PORTSC_SPEED(portsc));
            if (!resetAndEnumeratePort(p) && ++fResetTries[p] < 5) fPortOccupied[p] = false;
        }

        // then USB2 and unknown ports, skipping one whose USB3 pair was enumerated in this same pass.
        // qemu-xhci reports one device on both views at once, which would attach it twice
        for (UInt32 p = 0; p < fMaxPorts && p < 64; p++) {
            if (seen[p] || fPortMajorRev[p] == 3) continue;
            if (fPairedPort[p] != 0xFF && fPortOccupied[fPairedPort[p]] && seen[fPairedPort[p]]) continue;
            UInt32 portsc = portRead32(p, XHCI_PORTSC);
            if (!(portsc & XHCI_PORTSC_CCS)) continue;
            seen[p] = true;
            anyNew = true;
            fPortOccupied[p] = true;
            XHCI_Log("Port %u connected, portsc=%08x speed=%u", p, portsc, XHCI_PORTSC_SPEED(portsc));
            if (!resetAndEnumeratePort(p) && ++fResetTries[p] < 5) fPortOccupied[p] = false;
        }

        if (!anyNew && pass > 0) break;
        IOSleep(50);
    }
}

// hotplug poll: nothing reads PORTSC.CCS from a port change event alone, so this thread re-reads
// every root port and enumerates new connects. removal is handled elsewhere
void RavynXHCIPort::hotplugThread(void *arg, wait_result_t)
{
    RavynXHCIPort *self = (RavynXHCIPort *)arg;
    self->hotplugLoop();
    thread_terminate(current_thread());
}

void RavynXHCIPort::hotplugLoop()
{
    while (fHotplugRunning) {
        for (UInt32 p = 0; p < fMaxPorts && p < 64; p++) {
            UInt32 portsc = portRead32(p, XHCI_PORTSC);
            bool connected = (portsc & XHCI_PORTSC_CCS) != 0;

            if (!connected) {
                // a change bit left set blocks the ports next status change event
                if (portsc & XHCI_PORTSC_RW1CS)
                    portWrite32(p, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_PR) & ~XHCI_PORTSC_PED);
                if (fPortOccupied[p])
                    handleRootPortDisconnect(p, portsc);
                fPortOccupied[p] = false;   // allow a future replug on this port
                fResetTries[p] = 0;
                continue;
            }
            if (fPortOccupied[p]) continue;

            fPortOccupied[p] = true;
            XHCI_Log("hotplug: Port %u connected, portsc=%08x speed=%u",
                    p, portsc, XHCI_PORTSC_SPEED(portsc));
            // a failed reset is retried from here a few times
            if (!resetAndEnumeratePort(p) && ++fResetTries[p] < 5) fPortOccupied[p] = false;
        }
        pollHubPorts();
        if (fInterruptsEnabled) {
            // a port status change event ends the wait early, the deadline still covers hubs
            AbsoluteTime deadline;
            clock_interval_to_deadline(500, kMillisecondScale, &deadline);
            IOLockLock(fEventWaitLock);
            if (!fPortChangePending)
                IOLockSleepDeadline(fEventWaitLock, &fHotplugWaitChannel, deadline, THREAD_UNINT);
            fPortChangePending = false;
            IOLockUnlock(fEventWaitLock);
        } else {
            IOSleep(500);
        }
    }
}

void RavynXHCIPort::pollHubPorts()
{
    for (UInt32 slot = 1; slot < 64; ++slot) {
        HubDevice &hub = fHubs[slot];
        if (!hub.valid) continue;
        for (UInt8 port = 1; port <= hub.numPorts && port <= 15; ++port) {
            UInt32 status = 0;
            if (!hubGetPortStatus(slot, port, &status)) continue;
            UInt32 bit = 1U << (port - 1), route = 0, mask = 0;
            if (!pdUSBChildRoute(hub.route, port, &route, &mask)) continue;
            bool connected = (status & USB_HUB_PORT_CONNECTION) != 0;
            bool wasConnected = (hub.connected & bit) != 0;
            bool changed = (status & (1U << 16)) != 0;
            if ((!connected && wasConnected) || changed) {
                disconnectUSBDevices(hub.rootPort, route, mask);
                hub.attempted &= ~bit;
                hub.retries[port - 1] = 0;
            }
            if (changed)
                hubClearPortFeature(slot, port, USB_HUB_FEAT_C_PORT_CONNECTION);
            if (connected) hub.connected |= bit;
            else hub.connected &= ~bit;
            if (connected && !(hub.attempted & bit) && hub.retries[port - 1] < 3) {
                ++hub.retries[port - 1];
                XHCI_Log("hotplug: hub slot=%u port=%u connected route=%05x", slot, port, route);
                if (enumerateHubPort(slot, hub.rootPort, hub.route, port, hub.superSpeed, hub.depth))
                    hub.attempted |= bit;
            }
        }
    }
}

void RavynXHCIPort::disconnectUSBDevices(UInt32 rootPort, UInt32 route, UInt32 mask)
{
    // children are allocated after their hub, so stop them before removing the hub
    for (int slot = 63; slot > 0; --slot) {
        if (fSlotRootPort[slot] != rootPort || (fSlotRoute[slot] & mask) != route)
            continue;
        bool matched = fUSBDeviceNubs[slot] || fHubs[slot].valid;
        // mass storage has no IOUSBDevice nub: retire its fMSC entry under the BOT lock,
        // which waits out a command in flight. later commands fail with no device
        RavynXHCIMassStorageDisk *disk = NULL;
        if (fMSCLock) {
            IOLockLock(fMSCLock);
            for (int i = 0; i < 16; i++) {
                if (!fMSC[i].valid || fMSC[i].slotId != (UInt32)slot) continue;
                fMSC[i].valid = false;
                disk = fDiskNubs[i];
                fDiskNubs[i] = NULL;
                matched = true;
            }
            IOLockUnlock(fMSCLock);
        }
        if (disk) {
            // not synchronous. the block storage stack above it may still be failing I/O back
            disk->terminate(kIOServiceRequired);
            disk->release();
        }
        if (!matched) continue;
        fHubs[slot].valid = false;
        IOUSBDevice *dev = fUSBDeviceNubs[slot];
        fUSBDeviceNubs[slot] = NULL;
        if (dev) {
            dev->terminate(kIOServiceRequired | kIOServiceSynchronous);
            dev->release();
        }
        if (disableSlot(slot)) {
            freeSlotResources(slot);
            XHCI_Log("hotplug: removed USB slot=%u route=%05x", slot, fSlotRoute[slot]);
        } else {
            XHCI_Log("hotplug: slot=%u retaining DMA after failed Disable Slot", slot);
        }
    }
}

void RavynXHCIPort::handleRootPortDisconnect(UInt32 port0based, UInt32 portsc)
{
    XHCI_Log("hotplug: Port %u disconnected, portsc=%08x", port0based, portsc);
    disconnectUSBDevices(port0based, 0, 0);
}

bool RavynXHCIPort::resetAndEnumeratePort(UInt32 port0based)
{
    UInt32 portsc = portRead32(port0based, XHCI_PORTSC);
    UInt32 preservedSpeed = 0;
    bool enabled = false;
    XHCI_PORT_LOG("entry", port0based);

    if ((portsc & XHCI_PORTSC_PED) &&
        (fPortMajorRev[port0based] == 3 || XHCI_PORTSC_SPEED(portsc) == 4)) {
        // a SuperSpeed root port already enabled after start must not be reset: on Intel 8086:31a8 a hot or
        // warm reset drops the trained link for good, so go straight to slot enumeration
        XHCI_Log("Port %u: SuperSpeed link already enabled, skipping reset (portsc=%08x)",
                port0based, portsc);
        enabled = true;
        preservedSpeed = XHCI_PORTSC_SPEED(portsc);
        if (portsc & XHCI_PORTSC_RW1CS) {
            portWrite32(port0based, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_PR) & ~XHCI_PORTSC_PED);
            portsc = portRead32(port0based, XHCI_PORTSC);
        }
        XHCI_PORT_LOG("after SS change clear", port0based);
        goto enumerate;
    }

    // clear stale RW1C change bits first so the post-reset read can tell a fresh PRC from an old one,
    // then issue the reset as a separate write
    if (portsc & XHCI_PORTSC_RW1CS) {
        XHCI_Log("Port %u: clearing stale change bits before reset, portsc=%08x",
                port0based, portsc);
        // write back as read with PR cleared: writing only the RW1C bits zeroes PP and powers the port off.
        // the same applies to the post-reset clear below
        portWrite32(port0based, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_PR) & ~XHCI_PORTSC_PED);
        portsc = portRead32(port0based, XHCI_PORTSC);
        XHCI_PORT_LOG("after stale clear", port0based);
    }

    portWrite32(port0based, XHCI_PORTSC, ((portsc & ~XHCI_PORTSC_RW1CS) & ~XHCI_PORTSC_PED) | XHCI_PORTSC_PR);
    XHCI_PORT_LOG("after PR write", port0based);
    XHCI_Log("Port %u: checkpoint right after PR write: USBCMD=%08x USBSTS=%08x",
            port0based, opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));

    for (int i = 0; i < 1000; i++) {
        portsc = portRead32(port0based, XHCI_PORTSC);
        if (portsc & XHCI_PORTSC_PED) { enabled = true; break; }
        IOSleep(2);
    }
    XHCI_Log("Port %u: checkpoint after enable-poll (enabled=%d): USBCMD=%08x USBSTS=%08x",
            port0based, enabled, opRead32(XHCI_USBCMD), opRead32(XHCI_USBSTS));
    XHCI_PORT_LOG("after enable poll", port0based);
    // clear change bits (RW1C) keeping PP, with PED forced to 0 since writing PED as 1 disables the port
    portWrite32(port0based, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_PR) & ~XHCI_PORTSC_PED);
    XHCI_PORT_LOG("after post-reset clear", port0based);

    if (!enabled && fPortMajorRev[port0based] == 3) {
        // a SuperSpeed port whose hot reset didn't take (often after HCRST with a device attached) gets a
        // warm reset (WPR), as PORTSC.CAS hints
        XHCI_Log("Port %u: Hot Reset didn't enable a SuperSpeed port, trying Warm Reset", port0based);
        portsc = portRead32(port0based, XHCI_PORTSC);
        portWrite32(port0based, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_RW1CS) | XHCI_PORTSC_WPR);
        for (int i = 0; i < 1000; i++) {
            portsc = portRead32(port0based, XHCI_PORTSC);
            if (portsc & XHCI_PORTSC_PED) { enabled = true; break; }
            IOSleep(2);
        }
        XHCI_Log("Port %u: checkpoint after Warm Reset (enabled=%d): portsc=%08x",
                port0based, enabled, portsc);
        portWrite32(port0based, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_PR) & ~XHCI_PORTSC_PED);
        XHCI_PORT_LOG("after warm clear", port0based);
    }

    if (!enabled) {
        XHCI_Log("Port %u reset: never became enabled, portsc=%08x", port0based, portsc);
        return false;
    }

enumerate:
    XHCI_PORT_LOG("pre-enumerate", port0based);
    UInt32 livePortsc = portRead32(port0based, XHCI_PORTSC);
    if (!(livePortsc & XHCI_PORTSC_CCS) || !(livePortsc & XHCI_PORTSC_PED)) {
        XHCI_Log("Port %u: not connected/enabled before enumeration, skipping (portsc=%08x)",
                port0based, livePortsc);
        return false;
    }
    UInt32 speed = preservedSpeed ? preservedSpeed : XHCI_PORTSC_SPEED(livePortsc);
    XHCI_Log("Port %u enabled, speed=%u", port0based, speed);

    if (speed == 0) {
        // skip an invalid port speed ID. Enable Slot on such a port times out and leaves stale ring state
        // that breaks enumeration of the next port
        XHCI_Log("Port %u: invalid speed, skipping enumeration", port0based);
        return false;
    }

    return tryEnumerateMassStorage(port0based, speed);
}

bool RavynXHCIPort::enableSlot(UInt32 *outSlotId)
{
    UInt8 cc = 0;
    UInt32 slot = 0;
    if (!doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_ENABLE_SLOT), &cc, &slot)) return false;
    if (cc != TRB_CC_SUCCESS) {
        XHCI_Log("Enable Slot failed cc=%u", cc);
        return false;
    }
    *outSlotId = slot;
    return true;
}

bool RavynXHCIPort::disableSlot(UInt32 slotId)
{
    UInt8 cc = 0;

    if (slotId == 0 || slotId >= 64) return false;

    if (!doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_DISABLE_SLOT) | TRB_SET_SLOT(slotId),
                   &cc, NULL, 1000)) {
        XHCI_Log("Disable Slot timed out slot=%u", slotId);
        return false;
    }
    if (cc != TRB_CC_SUCCESS) {
        XHCI_Log("Disable Slot failed slot=%u cc=%u", slotId, cc);
        return false;
    }

    fDCBAA[slotId] = 0;
    return true;
}

void RavynXHCIPort::freeSlotResources(UInt32 slotId)
{
    if (slotId == 0 || slotId >= 64) return;

    uasTeardown(slotId);

    // a reused slot must not inherit the old device's td filters
    IOLockLock(fEventLock);
    bzero(fXferDone[slotId], sizeof(fXferDone[slotId]));
    IOLockUnlock(fEventLock);

    for (UInt32 dci = 2; dci < 32; ++dci) {
        IOLockLock(fEventLock);
        BulkEndpoint *be = fBulk[slotId][dci];
        if (be) {
            if (be->isoch && be->valid)
                OSDecrementAtomic(&fIsochOpen);
            be->valid = false;
            for (UInt32 i = 0; i < be->count; i++) {
                if (be->isoch) {
                    IsocTD &itd = be->itd[(be->head + i) % kIsocMaxTDs];
                    if (!itd.done) itd.aborted = itd.done = true;
                    continue;
                }
                BulkTD &td = be->td[(be->head + i) % kBulkMaxTDs];
                if (!td.done) { td.cc = kBulkAborted; td.done = true; }
            }
        }
        IOLockUnlock(fEventLock);
        if (!be) continue;
        deliverBulkCompletions();
        IOLockLock(fEventLock);
        fBulk[slotId][dci] = NULL;
        waitEndpointIdle(be);
        IOLockUnlock(fEventLock);
        releaseEndpoint(be);
    }

    SlotResources &sr = fSlots[slotId];
    if (sr.deviceCtxMem) { sr.deviceCtxMem->release(); sr.deviceCtxMem = NULL; }
    if (sr.inputCtxMem)  { sr.inputCtxMem->release();  sr.inputCtxMem = NULL; }
    OSSafeReleaseNULL(sr.ep0PendingMem);
    sr.ep0NeedsRecovery = false;
    if (sr.ep0RingMem)  { sr.ep0RingMem->release();  sr.ep0RingMem = NULL; sr.ep0Ring = NULL; }
    if (sr.bulkInRingMem) {
        sr.bulkInRingMem->release();
        sr.bulkInRingMem = NULL;
        sr.bulkInRing = NULL;
    }
    if (sr.bulkOutRingMem) {
        sr.bulkOutRingMem->release();
        sr.bulkOutRingMem = NULL;
        sr.bulkOutRing = NULL;
    }
    fDCBAA[slotId] = 0;
}

// bring up EP0 and assign the address with the speed-derived max packet size. Intel 31a8 fails every
// EP0 transfer after a BSR Address Device, so the BSR probe isn't used
bool RavynXHCIPort::addressDevice(UInt32 slotId, UInt32 port0based, UInt32 routeString,
                                  UInt32 speed, UInt16 &maxPacket0,
                                  UInt32 parentHubSlot, UInt32 parentPortNum)
{
    SlotResources &sr = fSlots[slotId];
    UInt64 mask = fDMAMask;
    fSlotRootPort[slotId] = (UInt8)port0based;
    fSlotRoute[slotId] = routeString;

    sr.deviceCtxMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        deviceCtxBytes(), mask);
    sr.inputCtxMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
        inputCtxBytes(), mask);
    if (!sr.deviceCtxMem || !sr.inputCtxMem) return false;
    bzero((void*)sr.deviceCtxMem->getBytesNoCopy(), deviceCtxBytes());
    bzero((void*)sr.inputCtxMem->getBytesNoCopy(), inputCtxBytes());
    XHCI_DMA_LOG("deviceCtx", sr.deviceCtxMem);
    XHCI_DMA_LOG("inputCtx", sr.inputCtxMem);

    if (!allocRing(&sr.ep0RingMem, &sr.ep0Ring, kRingTRBs)) return false;
    XHCI_DMA_LOG("ep0Ring", sr.ep0RingMem);
    sr.ep0Enqueue = 0;
    sr.ep0Cycle = 1;
    {
        UInt64 base = sr.ep0RingMem->getPhysicalAddress();
        sr.ep0Ring[kRingTRBs - 1].param = base;
        sr.ep0Ring[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE; dmaFlush(&sr.ep0Ring[kRingTRBs - 1], sizeof(XHCITRB));
    }

    fDCBAA[slotId] = sr.deviceCtxMem->getPhysicalAddress();
    XHCI_Log("DCBAA[%u]=%016llx DCBAAP=%016llx",
            slotId,
            (unsigned long long)fDCBAA[slotId],
            (unsigned long long)opRead64(XHCI_DCBAAP));

    // default EP0 max packet size until the device descriptor gives the real one. full-speed uses 64 so
    // keyboards with a 64-byte EP0 don't fault the first GET_DESCRIPTOR
    UInt16 defaultMaxPkt = 8;
    switch (speed) {
        case 1: defaultMaxPkt = 64;  break; // full speed
        case 2: defaultMaxPkt = 8;   break; // low speed
        case 3: defaultMaxPkt = 64;  break; // high speed
        case 4: defaultMaxPkt = 512; break; // super speed
        default: defaultMaxPkt = 8;  break;
    }

    if (!sendAddressDeviceCommand(slotId, port0based, routeString, speed, defaultMaxPkt, false,
                                  parentHubSlot, parentPortNum))
        return false;

    maxPacket0 = defaultMaxPkt;
    return true;
}

bool RavynXHCIPort::sendAddressDeviceCommand(UInt32 slotId, UInt32 port0based, UInt32 routeString,
                                             UInt32 speed, UInt16 maxPkt, bool bsr,
                                             UInt32 parentHubSlot, UInt32 parentPortNum)
{
    SlotResources &sr = fSlots[slotId];
    void *ic = sr.inputCtxMem->getBytesNoCopy();
    bzero(ic, inputCtxBytes());
    inputCtl(ic)->dropFlags = 0;
    inputCtl(ic)->addFlags = (1U << 0) /* slot ctx */ | (1U << 1) /* EP0 ctx */;

    inputSlot(ic)->dword0 = (routeString & 0xFFFFFU) |
                      (speed << SLOT_CTX_SPEED_SHIFT) |
                      (1U << SLOT_CTX_ENTRIES_SHIFT);
    inputSlot(ic)->dword1 = ((port0based + 1) << SLOT_CTX_ROOTPORT_SHIFT);
    // parent hub slot/port are only for LS/FS devices behind a HS hub (TT routing) and must be 0 otherwise.
    // a bogus TT reference (an SS hub's slot) wedged the command ring for every later command
    inputSlot(ic)->dword2 = ((parentHubSlot & 0xFFU) << SLOT_CTX_PARENT_SLOT_SHIFT) |
                      ((parentPortNum & 0xFFU) << SLOT_CTX_PARENT_PORT_SHIFT);
    inputSlot(ic)->dword3 = 0;

    inputEp(ic, 1)->dword0 = 0;
    inputEp(ic, 1)->dword1 = EP_CTX_CERR(3) | (EP_TYPE_CONTROL << EP_CTX_TYPE_SHIFT) |
                       ((UInt32)maxPkt << EP_CTX_MAXPKT_SHIFT);
    inputEp(ic, 1)->trDequeuePtr = sr.ep0RingMem->getPhysicalAddress() | 1 /* DCS */;
    inputEp(ic, 1)->avgTrbLen_maxEsitLo = 8;

    UInt8 cc = 0;
    UInt32 slotOut = 0;
    UInt32 control = TRB_SET_TYPE(TRB_TYPE_ADDRESS_DEVICE) | TRB_SET_SLOT(slotId);
    if (bsr) control |= TRB_ADDR_DEV_BSR;
    bool ok = doCommand(sr.inputCtxMem->getPhysicalAddress(), 0, control, &cc, &slotOut, 1000);
    if (!ok || cc != TRB_CC_SUCCESS) {
        XHCI_Log("Address Device (bsr=%d) failed slot=%u port=%u route=%x cc=%u",
                bsr, slotId, port0based, routeString, cc);
        return false;
    }
    return true;
}

bool RavynXHCIPort::controlTransfer(UInt32 slotId, const USBSetupPacket &setup,
                                    void *buf, UInt16 len, bool in, UInt32 *done)
{
    if (done) *done = 0;
    if (!slotId || slotId >= 64 || (len && !buf)) return false;
    SlotResources &sr = fSlots[slotId];
    if (!sr.ep0RingMem || (sr.ep0NeedsRecovery && !recoverEP0(slotId))) return false;

    IOBufferMemoryDescriptor *xferMem = NULL;
    UInt64 dataTRBPhys = 0;
    if (len > 0) {
        UInt64 mask = fDMAMask;
        xferMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, len, mask);
        if (!xferMem) return false;
        if (!in) bcopy(buf, xferMem->getBytesNoCopy(), len);
        else bzero(xferMem->getBytesNoCopy(), len);
        dmaFlush(xferMem->getBytesNoCopy(), len);
    }

    UInt32 start = sr.ep0Enqueue;
    // setup stage: the 8-byte setup packet goes directly in TRB.param (IDT)
    UInt64 ep0Base = sr.ep0RingMem->getPhysicalAddress();
    UInt64 setupParam;
    bcopy(&setup, &setupParam, sizeof(setupParam));
    UInt32 trt = (len == 0) ? TRB_SETUP_TRT_NO_DATA : (in ? TRB_SETUP_TRT_IN_DATA : TRB_SETUP_TRT_OUT_DATA);
    pushTRB(sr.ep0Ring, sr.ep0Enqueue, sr.ep0Cycle, kRingTRBs,
           setupParam, 8, TRB_SET_TYPE(TRB_TYPE_SETUP_STAGE) | TRB_IDT | (trt << TRB_SETUP_TRT_SHIFT));

    if (xferMem) {
        dataTRBPhys = ep0Base + (UInt64)sr.ep0Enqueue * sizeof(XHCITRB);
        pushTRB(sr.ep0Ring, sr.ep0Enqueue, sr.ep0Cycle, kRingTRBs,
               xferMem->getPhysicalAddress(), len,
               TRB_SET_TYPE(TRB_TYPE_DATA_STAGE) | (in ? TRB_DIR_IN | TRB_ISP : 0));
    }

    // status stage direction is opposite the data direction, IN if there is no data
    UInt32 statusDir = (len > 0 && !in) ? TRB_DIR_IN : (len > 0 ? 0 : TRB_DIR_IN);
    UInt64 statusTRBPhys = ep0Base + (UInt64)sr.ep0Enqueue * sizeof(XHCITRB);
    pushTRB(sr.ep0Ring, sr.ep0Enqueue, sr.ep0Cycle, kRingTRBs,
           0, 0, TRB_SET_TYPE(TRB_TYPE_STATUS_STAGE) | statusDir | TRB_IOC);

    // Ignore late events from an earlier request, including one interrupted by Stop Endpoint.
    IOLockLock(fEventLock);
    XferCompletion &x = fXferDone[slotId][1];
    bzero(&x, sizeof(x));
    x.matchActive = true;
    x.matchRingBase = ep0Base;
    x.matchStart = start;
    x.matchCount = (sr.ep0Enqueue + kRingTRBs - start) % kRingTRBs;
    IOLockUnlock(fEventLock);
    ringDoorbell(slotId, XHCI_DB_TARGET_CONTROL_EP0);

    UInt8 cc = 0;
    UInt64 eventTRB = 0;
    bool ok = waitTransferEvent(slotId, 1, &cc, 1000, NULL, &eventTRB);
    // a short data stage can complete before the status stage, so keep the dma storage
    // and start no other control request until status completes
    if (ok && cc == TRB_CC_SHORT_PACKET && eventTRB == dataTRBPhys)
        ok = waitTransferEvent(slotId, 1, &cc, 1000, NULL, &eventTRB);
    if (!ok || eventTRB != statusTRBPhys || cc != TRB_CC_SUCCESS) {
        // A timeout gives no ownership guarantee. Keep even a failed recovery's DMA
        // buffer with the slot until the ring can be advanced or the slot is disabled.
        sr.ep0PendingMem = xferMem;
        sr.ep0NeedsRecovery = true;
        bool recovered = recoverEP0(slotId);
        XHCI_Log("control failed slot=%u req=%u type=%02x value=%04x index=%04x cc=%u timeout=%d recovered=%d",
                 slotId, setup.bRequest, setup.bmRequestType, setup.wValue, setup.wIndex, cc, !ok, recovered);
        return false;
    }

    IOLockLock(fEventLock);
    UInt32 residual = dataTRBPhys && x.shortTRB == dataTRBPhys ? x.shortResidual : 0;
    IOLockUnlock(fEventLock);
    UInt32 actual = pdUSBTransferredLength(len, residual);
    if (xferMem) {
        if (in && residual <= len) {
            dmaFlush(xferMem->getBytesNoCopy(), len);
            bcopy(xferMem->getBytesNoCopy(), buf, actual);
        }
        xferMem->release();
    }
    if (residual > len) return false;
    if (done) *done = actual;
    return true;
}

bool RavynXHCIPort::configureBulkEndpoints(UInt32 slotId, UInt8 inEp, UInt16 inMaxPkt,
                                           UInt8 outEp, UInt16 outMaxPkt, UInt8 inBurst, UInt8 outBurst)
{
    SlotResources &sr = fSlots[slotId];
    void *ic = sr.inputCtxMem->getBytesNoCopy();
    bzero(ic, inputCtxBytes());

    // DCI = endpoint number * 2 + (dir_in ? 1 : 0), index into ep[] is DCI - 1
    UInt32 inDCI = inEp * 2 + 1;
    UInt32 outDCI = outEp * 2;
    UInt32 maxDCI = (inDCI > outDCI) ? inDCI : outDCI;

    inputCtl(ic)->addFlags = (1U << 0) /* slot */ | (1U << inDCI) | (1U << outDCI);

    // copy the current slot context forward, bump context entries
    void *dc = sr.deviceCtxMem->getBytesNoCopy();
    *inputSlot(ic) = *deviceSlot(dc);
    inputSlot(ic)->dword0 = (inputSlot(ic)->dword0 & ~((UInt32)0x1F << SLOT_CTX_ENTRIES_SHIFT)) |
                      (maxDCI << SLOT_CTX_ENTRIES_SHIFT);

    if (!allocRing(&sr.bulkInRingMem, &sr.bulkInRing, kRingTRBs)) return false;
    sr.bulkInEnqueue = 0; sr.bulkInCycle = 1;
    sr.bulkInRing[kRingTRBs - 1].param = sr.bulkInRingMem->getPhysicalAddress();
    sr.bulkInRing[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE; dmaFlush(&sr.bulkInRing[kRingTRBs - 1], sizeof(XHCITRB));

    if (!allocRing(&sr.bulkOutRingMem, &sr.bulkOutRing, kRingTRBs)) return false;
    sr.bulkOutEnqueue = 0; sr.bulkOutCycle = 1;
    sr.bulkOutRing[kRingTRBs - 1].param = sr.bulkOutRingMem->getPhysicalAddress();
    sr.bulkOutRing[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE; dmaFlush(&sr.bulkOutRing[kRingTRBs - 1], sizeof(XHCITRB));

    inputEp(ic, inDCI)->dword1 = EP_CTX_CERR(3) | (EP_TYPE_BULK_IN << EP_CTX_TYPE_SHIFT) |
                               ((UInt32)(inBurst & 0xf) << 8) | ((UInt32)inMaxPkt << EP_CTX_MAXPKT_SHIFT);
    inputEp(ic, inDCI)->trDequeuePtr = sr.bulkInRingMem->getPhysicalAddress() | 1;
    // average TRB length is a scheduling hint, bulk TRBs here are pages or 64 KiB runs (xhci 1.2 4.14.1.1)
    inputEp(ic, inDCI)->avgTrbLen_maxEsitLo = 3072;

    inputEp(ic, outDCI)->dword1 = EP_CTX_CERR(3) | (EP_TYPE_BULK_OUT << EP_CTX_TYPE_SHIFT) |
                                ((UInt32)(outBurst & 0xf) << 8) | ((UInt32)outMaxPkt << EP_CTX_MAXPKT_SHIFT);
    inputEp(ic, outDCI)->trDequeuePtr = sr.bulkOutRingMem->getPhysicalAddress() | 1;
    inputEp(ic, outDCI)->avgTrbLen_maxEsitLo = 3072;

    UInt8 cc = 0;
    UInt32 slotOut = 0;
    bool ok = doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
                        TRB_SET_TYPE(TRB_TYPE_CONFIGURE_EP) | TRB_SET_SLOT(slotId),
                        &cc, &slotOut, 1000);
    if (!ok || cc != TRB_CC_SUCCESS) {
        XHCI_Log("Configure Endpoint failed slot=%u cc=%u", slotId, cc);
        return false;
    }
    return true;
}

// a normal TRB's length field is 17 bits, so chain TRBs (TRB_CH on all but the last, IOC on the last)
// for one transfer event per TD. an overflowed length once corrupted large pagein reads
#define kMaxTRBTransferBytes 0x10000U

#define kMaxTDTRBs          160U

// a table one transfer needs, on the heap: the storage stack above a transfer is deep enough
// that a few KiB of tables on the kernel stack overflowed it
template <typename T> struct PDXferTable {
    T *v;
    explicit PDXferTable(UInt32 n) : v((T *)IOMalloc(n * sizeof(T))), n(n) {}
    ~PDXferTable() { if (v) IOFree(v, n * sizeof(T)); }
    PDXferTable(const PDXferTable &) = delete;
    PDXferTable &operator=(const PDXferTable &) = delete;
private:
    UInt32 n;
};
struct PDXferTRBSpan { UInt32 idx, off, len; };

bool RavynXHCIPort::bulkTransfer(UInt32 slotId, UInt8 epNum, bool in,
                                 IOBufferMemoryDescriptor *xferMem, UInt32 len, UInt32 timeoutMs,
                                 UInt32 *outActual, UInt8 *outCC)
{
    XferSeg seg = { xferMem->getPhysicalAddress(), len };
    bool leaked = false;
    bool ok = bulkTransferSegs(slotId, epNum, in, &seg, 1, xferMem, len, timeoutMs, outActual, outCC, &leaked);
    // the controller may still write it, so the buffer is leaked and never reused, botBufferDone drops it from its cache
    if (leaked)
        xferMem->retain();
    return ok;
}

// trbs a run list takes, one per 64 KiB window each run touches
static UInt32 pdXferTRBs(const RavynXferSeg *segs, UInt32 nseg)
{
    UInt32 n = 0;
    for (UInt32 i = 0; i < nseg; i++)
        n += (UInt32)(((segs[i].addr & (kMaxTRBTransferBytes - 1)) + segs[i].len + kMaxTRBTransferBytes - 1) /
                      kMaxTRBTransferBytes);
    return n;
}

bool RavynXHCIPort::bulkTransferSegs(UInt32 slotId, UInt8 epNum, bool in, const XferSeg *segs, UInt32 nseg,
                                     IOBufferMemoryDescriptor *xferMem, UInt32 len, UInt32 timeoutMs,
                                     UInt32 *outActual, UInt8 *outCC, bool *outLeaked)
{
    SlotResources &sr = fSlots[slotId];
    volatile XHCITRB *ring = in ? sr.bulkInRing : sr.bulkOutRing;
    UInt32 &enqueue = in ? sr.bulkInEnqueue : sr.bulkOutEnqueue;
    UInt8 &cycle = in ? sr.bulkInCycle : sr.bulkOutCycle;
    UInt32 dci = in ? (epNum * 2 + 1) : (epNum * 2);
    IOBufferMemoryDescriptor *ringMem = in ? sr.bulkInRingMem : sr.bulkOutRingMem;
    if (!ringMem || !sr.deviceCtxMem) {
        XHCI_Log("slot %u bulk %s endpoint has no ring, transfer refused", slotId, in ? "in" : "out");
        if (outActual) *outActual = 0;
        if (outCC) *outCC = 0;
        if (outLeaked) *outLeaked = false;
        return false;
    }
    UInt64 ringBase = ringMem->getPhysicalAddress();

    // the endpoint's max packet size, as the controller holds it, for the TD Size field
    void *dc = sr.deviceCtxMem->getBytesNoCopy();
    dmaFlush(deviceEp(dc, dci), sizeof(XHCIEndpointContext));
    UInt32 maxPkt = (deviceEp(dc, dci)->dword1 >> EP_CTX_MAXPKT_SHIFT) & 0xffff;
    UInt32 tdPackets = maxPkt ? (len + maxPkt - 1) / maxPkt : 0;

    if (outActual) *outActual = 0;
    if (outCC) *outCC = 0;
    if (outLeaked) *outLeaked = false;

    // one TRB per 64 KiB window the buffer touches. The TD must fit in the ring and the table below.
    UInt64 needed = pdXferTRBs(segs, nseg);
    if (needed > kMaxTDTRBs || needed > kRingTRBs - 2) {
        XHCI_Log("bulk transfer of %u bytes needs %llu TRBs, more than a TD holds", len, needed);
        return false;
    }

    // ring index, offset and length of each trb, so a short packet maps back to a byte count
    PDXferTable<PDXferTRBSpan> trbTable(kMaxTDTRBs);
    PDXferTRBSpan *trbs = trbTable.v;
    if (!trbs)
        return false;
    UInt32 ntrb = 0;
    UInt32 start = enqueue;
    UInt32 remaining = len;
    UInt32 offset = 0;
    UInt32 segIdx = 0, segOff = 0;
    if (xferMem) dmaFlush(xferMem->getBytesNoCopy(), len);
    do {
        UInt64 addr = segs[segIdx].addr + segOff;
        UInt32 chunk = segs[segIdx].len - segOff;
        // a TRB's buffer may not cross a 64 KiB boundary (xHCI 1.1 6.4.1.1)
        UInt32 toBoundary = kMaxTRBTransferBytes - (UInt32)(addr & (kMaxTRBTransferBytes - 1));
        if (chunk > toBoundary) chunk = toBoundary;
        if (chunk > remaining) chunk = remaining;
        segOff += chunk;
        if (segOff == segs[segIdx].len) { segIdx++; segOff = 0; }
        bool isLast = (offset + chunk >= len);
        // packets left in the TD after this TRB, at most 31, and 0 on the last (xHCI 1.1 4.11.2.4)
        UInt32 tdSize = 0;
        if (!isLast && maxPkt) {
            UInt32 left = tdPackets - (offset + chunk) / maxPkt;
            tdSize = left > 31 ? 31 : left;
        }
        trbs[ntrb].idx = enqueue;
        trbs[ntrb].off = offset;
        trbs[ntrb].len = chunk;
        ntrb++;
        // isp on every in trb so a short read reports where it stopped
        pushTRB(ring, enqueue, cycle, kRingTRBs,
               addr, chunk | TRB_TD_SIZE(tdSize),
               TRB_SET_TYPE(TRB_TYPE_NORMAL) | (isLast ? TRB_IOC : TRB_CH) | (in ? TRB_ISP : 0));
        offset += chunk;
        remaining -= chunk;
    } while (remaining > 0);

    // accept only events from this td, then start it
    IOLockLock(fEventLock);
    XferCompletion &x = fXferDone[slotId][dci];
    x.pending = false;
    x.matchActive = true;
    x.matchRingBase = ringBase;
    x.matchStart = start;
    x.matchCount = (enqueue + kRingTRBs - start) % kRingTRBs;
    IOLockUnlock(fEventLock);
    ringDoorbell(slotId, dci);

    UInt8 cc = 0;
    UInt32 residual = 0;
    UInt64 evTRB = 0;
    bool done = waitTransferEvent(slotId, dci, &cc, timeoutMs, &residual, &evTRB);
    if (!done) {
        dmaFlush(deviceEp(dc, dci), sizeof(XHCIEndpointContext));
        XHCI_Log("bulk transfer timed out slot=%u ep=%u dci=%u in=%d len=%u "
                "epState=%u ctrlrDeq=%016llx ringBase=%016llx enq=%u USBSTS=%08x",
                slotId, epNum, dci, in, len,
                (unsigned)(deviceEp(dc, dci)->dword0 & 0x7),
                (unsigned long long)deviceEp(dc, dci)->trDequeuePtr,
                (unsigned long long)ringBase, enqueue, opRead32(XHCI_USBSTS));
        logInterruptState("bulk timeout");
        UInt32 sts = opRead32(XHCI_USBSTS);
        if (sts & XHCI_USBSTS_HCH) {
            // a halted controller does no dma, so the caller may free the buffer
            XHCI_Log("controller halted%s%s, USBSTS=%08x", (sts & XHCI_USBSTS_HCE) ? ", host controller error" : "",
                     (sts & XHCI_USBSTS_HSE) ? ", host system error" : "", sts);
            return false;
        }
        // a halted endpoint fails the stop, abortFailedTD resets it instead
        if (!stopRing(slotId, dci, ringBase + (UInt64)enqueue * sizeof(XHCITRB), cycle) &&
            !abortFailedTD(slotId, epNum, in)) {
            if (outLeaked) *outLeaked = true;
            XHCI_Log("slot %u dci %u did not stop, keeping its %u-byte buffer", slotId, dci, len);
            return false;
        }
        // the td can still complete while the endpoint is being stopped
        // the stop itself reports the td as stopped, which is still a failure
        done = waitTransferEvent(slotId, dci, &cc, 1, &residual, &evTRB);
        if (!done || (cc != TRB_CC_SUCCESS && cc != TRB_CC_SHORT_PACKET)) return false;
        XHCI_Log("bulk transfer slot=%u ep=%u completed during abort cc=%u", slotId, epNum, cc);
    }
    if (outCC) *outCC = cc;
    if (xferMem) dmaFlush(xferMem->getBytesNoCopy(), len);
    if (cc != TRB_CC_SUCCESS && cc != TRB_CC_SHORT_PACKET) {
        XHCI_Log("bulk transfer failed slot=%u ep=%u in=%d len=%u cc=%u USBSTS=%08x", slotId, epNum, in, len,
                cc, opRead32(XHCI_USBSTS));
        // any halting code (stall, transaction, babble, buffer) leaves the endpoint halted
        abortFailedTD(slotId, epNum, in);
        return false;
    }

    UInt32 actual = len;
    UInt32 evIdx = (UInt32)((evTRB - ringBase) / sizeof(XHCITRB));
    for (UInt32 i = 0; i < ntrb; i++) {
        if (trbs[i].idx != evIdx) continue;
        actual = trbs[i].off + (residual < trbs[i].len ? trbs[i].len - residual : 0);
        break;
    }
    if (outActual) *outActual = actual;
    return true;
}

bool RavynXHCIPort::recoverEP0(UInt32 slotId)
{
    SlotResources &sr = fSlots[slotId];
    UInt64 deq = sr.ep0RingMem->getPhysicalAddress() + (UInt64)sr.ep0Enqueue * sizeof(XHCITRB);
    dmaFlushContexts();
    UInt32 state = deviceEp(sr.deviceCtxMem->getBytesNoCopy(), 1)->dword0 & 7;
    if (state == 2 || state == 4) { // halted or error
        UInt8 cc = 0;
        UInt32 ep = TRB_SET_SLOT(slotId) | TRB_SET_EP(1);
        if (!doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_RESET_EP) | ep, &cc, NULL, 500) || cc != TRB_CC_SUCCESS)
            return false;
        if (!doCommand(deq | sr.ep0Cycle, 0, TRB_SET_TYPE(TRB_TYPE_SET_TR_DEQUEUE) | ep, &cc, NULL, 500) ||
            cc != TRB_CC_SUCCESS)
            return false;
    } else if (!stopRing(slotId, 1, deq, sr.ep0Cycle)) {
        return false;
    }
    OSSafeReleaseNULL(sr.ep0PendingMem);
    sr.ep0NeedsRecovery = false;
    return true;
}

// take a running endpoint's TDs back: stop it, then move its dequeue pointer past them
// the caller collects any event the stop raced with
bool RavynXHCIPort::stopRing(UInt32 slotId, UInt32 dci, UInt64 deq, UInt8 cycle)
{
    UInt32 slotOut = 0;
    UInt8 cc = 0;

    if (!doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_STOP_EP) | TRB_SET_SLOT(slotId) | TRB_SET_EP(dci), &cc, &slotOut, 1000))
        return false;
    // a context state error means the endpoint had already left the running state
    if (cc != TRB_CC_SUCCESS && cc != TRB_CC_CONTEXT_STATE)
        return false;
    if (!doCommand(deq | cycle, 0, TRB_SET_TYPE(TRB_TYPE_SET_TR_DEQUEUE) | TRB_SET_SLOT(slotId) | TRB_SET_EP(dci),
                   &cc, &slotOut, 1000) || cc != TRB_CC_SUCCESS)
        return false;
    serviceEventRing();
    return true;
}

bool RavynXHCIPort::abortFailedTD(UInt32 slotId, UInt8 epNum, bool in)
{
    SlotResources &sr = fSlots[slotId];
    UInt32 dci = in ? (epNum * 2 + 1) : (epNum * 2);
    if (!(in ? sr.bulkInRingMem : sr.bulkOutRingMem)) return false;
    UInt64 deq = (in ? sr.bulkInRingMem : sr.bulkOutRingMem)->getPhysicalAddress() +
                 (UInt64)(in ? sr.bulkInEnqueue : sr.bulkOutEnqueue) * sizeof(XHCITRB);
    UInt8 cycle = in ? sr.bulkInCycle : sr.bulkOutCycle;
    UInt8 cc1 = 0, cc2 = 0;
    UInt32 slotOut = 0;

    dmaFlushContexts();
    UInt32 state = deviceEp(sr.deviceCtxMem->getBytesNoCopy(), dci)->dword0 & 0x7;
    bool reset = false;
    if (state == 1 /* running */) {
        // stop before the dequeue moves, the td may finish meanwhile
        doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_STOP_EP) | TRB_SET_SLOT(slotId) | TRB_SET_EP(dci),
                  &cc1, &slotOut, 500);
        dmaFlushContexts();
        state = deviceEp(sr.deviceCtxMem->getBytesNoCopy(), dci)->dword0 & 0x7;
    }
    if (state == 2 /* halted */ || state == 4 /* error */) {
        doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_RESET_EP) | TRB_SET_SLOT(slotId) | TRB_SET_EP(dci),
                  &cc1, &slotOut, 500);
        reset = true;
    }
    doCommand(deq | cycle, 0, TRB_SET_TYPE(TRB_TYPE_SET_TR_DEQUEUE) | TRB_SET_SLOT(slotId) | TRB_SET_EP(dci),
              &cc2, &slotOut, 500);

    // reset endpoint zeroes the host sequence number, so the device toggle must be cleared too
    bool cleared = false;
    if (reset) {
        USBSetupPacket clear;
        bzero(&clear, sizeof(clear));
        clear.bmRequestType = 0x02;
        clear.bRequest = 1;     // CLEAR_FEATURE(ENDPOINT_HALT)
        clear.wIndex = (UInt16)(epNum | (in ? 0x80 : 0));
        cleared = controlTransfer(slotId, clear, NULL, 0, false);
    }
    XHCI_Log("slot %u ep %u%s abandoned td: state=%u %s cc=%u, set dequeue cc=%u, clear feature %d",
            slotId, epNum, in ? " in" : " out", state, reset ? "reset" : "stop", cc1, cc2, cleared);
    return cc2 == TRB_CC_SUCCESS;
}

void RavynXHCIPort::recoverHaltedEndpoint(UInt32 slotId, UInt8 epNum, bool in)
{
    abortFailedTD(slotId, epNum, in);
}

bool RavynXHCIPort::markSlotAsHub(UInt32 slotId, UInt8 numPorts, bool multiTT,
                                  UInt8 intrEp, UInt16 intrMaxPkt, UInt8 intrInterval)
{
    SlotResources &sr = fSlots[slotId];
    void *ic = sr.inputCtxMem->getBytesNoCopy();
    void *dc = sr.deviceCtxMem->getBytesNoCopy();
    bzero(ic, inputCtxBytes());

    inputCtl(ic)->addFlags = (1U << 0); // slot context always updated
    *inputSlot(ic) = *deviceSlot(dc);
    inputSlot(ic)->dword0 |= SLOT_CTX_HUB_BIT;
    if (multiTT) inputSlot(ic)->dword0 |= SLOT_CTX_MTT_BIT;
    inputSlot(ic)->dword1 = (inputSlot(ic)->dword1 & ~((UInt32)0xFFU << SLOT_CTX_NUMPORTS_SHIFT)) |
                      ((UInt32)numPorts << SLOT_CTX_NUMPORTS_SHIFT);

    // configure the hub's status change endpoint with the Hub bit. real silicon fails every Address
    // Device behind a hub with cc=4 until it is configured, even though it is never polled
    if (intrEp != 0 && intrEp < 16 && allocRing(&sr.bulkInRingMem, &sr.bulkInRing, kRingTRBs)) {
        sr.bulkInEnqueue = 0;
        sr.bulkInCycle = 1;
        sr.bulkInRing[kRingTRBs - 1].param = sr.bulkInRingMem->getPhysicalAddress();
        sr.bulkInRing[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE; dmaFlush(&sr.bulkInRing[kRingTRBs - 1], sizeof(XHCITRB));

        UInt32 intrDCI = intrEp * 2 + 1;
        inputCtl(ic)->addFlags |= (1U << intrDCI);
        UInt16 maxPkt = intrMaxPkt ? intrMaxPkt : 8;
        UInt32 speed = (inputSlot(ic)->dword0 >> SLOT_CTX_SPEED_SHIFT) & 15;
        inputEp(ic, intrDCI)->dword0 = (UInt32)pdUSBInterruptInterval(speed, intrInterval) << 16;
        inputEp(ic, intrDCI)->dword1 = EP_CTX_CERR(3) | (EP_TYPE_INTERRUPT_IN << EP_CTX_TYPE_SHIFT) |
                                     ((UInt32)maxPkt << EP_CTX_MAXPKT_SHIFT);
        inputEp(ic, intrDCI)->trDequeuePtr = sr.bulkInRingMem->getPhysicalAddress() | 1;
        inputEp(ic, intrDCI)->avgTrbLen_maxEsitLo = ((UInt32)maxPkt << 16) | maxPkt;

        UInt32 maxDCI = (inputSlot(ic)->dword0 >> SLOT_CTX_ENTRIES_SHIFT) & 0x1F;
        if (intrDCI > maxDCI) {
            inputSlot(ic)->dword0 = (inputSlot(ic)->dword0 & ~((UInt32)0x1F << SLOT_CTX_ENTRIES_SHIFT)) |
                              (intrDCI << SLOT_CTX_ENTRIES_SHIFT);
        }
    }

    UInt8 cc = 0;
    UInt32 slotOut = 0;
    bool ok = doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
                        TRB_SET_TYPE(TRB_TYPE_CONFIGURE_EP) | TRB_SET_SLOT(slotId),
                        &cc, &slotOut, 1000);
    if (!ok || cc != TRB_CC_SUCCESS) {
        XHCI_Log("markSlotAsHub failed slot=%u cc=%u", slotId, cc);
        return false;
    }
    return true;
}

bool RavynXHCIPort::hubGetDescriptor(UInt32 slotId, bool superSpeed, void *buf, UInt16 len)
{
    USBSetupPacket setup = { USB_HUB_REQTYPE_GET_HUB_DESC, USB_REQ_GET_DESCRIPTOR,
        (UInt16)((superSpeed ? USB_DESC_HUB_SS : USB_DESC_HUB) << 8), 0, len };
    return controlTransfer(slotId, setup, buf, len, true);
}

// USB 3.x SET_HUB_DEPTH (wValue = 0-based tier). SuperSpeed hubs route nothing to their ports until
// it is sent, even at depth 0. runs after SET_CONFIGURATION, before port power and enumeration
bool RavynXHCIPort::hubSetDepth(UInt32 slotId, UInt16 depth)
{
    USBSetupPacket setup = { USB_HUB_REQTYPE_SET_HUB_DEPTH, USB_REQ_SET_HUB_DEPTH,
        depth, 0, 0 };
    return controlTransfer(slotId, setup, NULL, 0, false);
}

bool RavynXHCIPort::hubSetPortFeature(UInt32 slotId, UInt8 port1based, UInt16 feature)
{
    USBSetupPacket setup = { USB_HUB_REQTYPE_SET_PORT_FEAT, 3 /* SET_FEATURE */,
        feature, port1based, 0 };
    return controlTransfer(slotId, setup, NULL, 0, false);
}

bool RavynXHCIPort::hubClearPortFeature(UInt32 slotId, UInt8 port1based, UInt16 feature)
{
    USBSetupPacket setup = { USB_HUB_REQTYPE_CLEAR_PORT_FEAT, 1 /* CLEAR_FEATURE */,
        feature, port1based, 0 };
    return controlTransfer(slotId, setup, NULL, 0, false);
}

bool RavynXHCIPort::hubGetPortStatus(UInt32 slotId, UInt8 port1based, UInt32 *outStatus)
{
    USBSetupPacket setup = { USB_HUB_REQTYPE_GET_PORT_STATUS, 0 /* GET_STATUS */,
        0, port1based, 4 };
    UInt32 status = 0;
    if (!controlTransfer(slotId, setup, &status, 4, true)) return false;
    if (outStatus) *outStatus = status;
    return true;
}

bool RavynXHCIPort::enumerateHubPort(UInt32 hubSlotId, UInt32 rootPort0based, UInt32 hubRouteString,
                                     UInt8 port1based, bool superSpeedHub, int depth)
{
    if (depth >= 2) {
        XHCI_Log("Hub slot=%u port=%u: depth limit reached (%d), skipping", hubSlotId, port1based, depth);
        return false;
    }

    hubSetPortFeature(hubSlotId, port1based, USB_HUB_FEAT_PORT_POWER);
    IOSleep(20);

    UInt32 status = 0;
    bool connected = false;
    for (int i = 0; i < 10; i++) {
        if (!hubGetPortStatus(hubSlotId, port1based, &status)) break;
        if (status & USB_PORTSTATUS_CONNECTION) { connected = true; break; }
        IOSleep(25);
    }
    if (!connected) {
        XHCI_Log("Hub slot=%u port=%u: no connection, status=%08x", hubSlotId, port1based, status);
        return false;
    }
    XHCI_Log("Hub slot=%u port=%u: device connected, status=%08x", hubSlotId, port1based, status);

    // a hub only trains the link and leaves an SS device in Powered state, so always issue PORT_RESET or
    // Address Device fails with cc=4. C_RESET and C_BH_RESET both count as completion
    hubClearPortFeature(hubSlotId, port1based, USB_HUB_FEAT_C_PORT_CONNECTION);
    if (!hubSetPortFeature(hubSlotId, port1based, USB_HUB_FEAT_PORT_RESET)) return false;

    bool resetDone = false;
    for (int i = 0; i < 25; i++) {
        if (!hubGetPortStatus(hubSlotId, port1based, &status)) break;
        if (status & (USB_PORTCHANGE_C_RESET | USB_PORTCHANGE_C_BH_RESET)) { resetDone = true; break; }
        IOSleep(10);
    }
    hubClearPortFeature(hubSlotId, port1based, USB_HUB_FEAT_C_PORT_RESET);
    hubClearPortFeature(hubSlotId, port1based, USB_HUB_FEAT_C_BH_PORT_RESET);
    if (!resetDone || !(status & USB_PORTSTATUS_CONNECTION)) {
        XHCI_Log("Hub slot=%u port=%u: reset never completed, status=%08x", hubSlotId, port1based, status);
        return false;
    }

    // TRSTRCY: the device needs recovery time after reset before SET_ADDRESS, real silicon fails with cc=4 without it
    IOSleep(50);

    UInt32 speed;
    if (superSpeedHub) {
        speed = 4;
    } else if (status & USB_PORTSTATUS_HIGH_SPEED) {
        speed = 3;
    } else if (status & USB_PORTSTATUS_LOW_SPEED) {
        speed = 2;
    } else {
        speed = 1; // full speed
    }
    XHCI_Log("Hub slot=%u port=%u: reset complete, speed=%u status=%08x", hubSlotId, port1based, speed, status);

    // route string nibbles go tier by tier from the least significant (tier 1 = below the root port),
    // so OR this port's nibble at the next free tier of the hub's route
    UInt32 routeString = 0;
    for (int nib = 0; nib < 5; nib++) {
        if (((hubRouteString >> (nib * 4)) & 0xF) == 0) {
            routeString = hubRouteString | ((UInt32)(port1based & 0xF) << (nib * 4));
            break;
        }
    }

    UInt32 slotId = 0;
    if (!enableSlot(&slotId)) return false;
    XHCI_Log("Hub slot=%u port=%u: slot %u enabled, route=%05x", hubSlotId, port1based, slotId, routeString);

    UInt16 maxPkt0 = 8;
    // TT routing applies only to LS/FS devices whose parent is a HS hub, SS hub ports are SuperSpeed-only
    bool needsTT = !superSpeedHub && (speed == 1 || speed == 2);
    UInt32 ttHubSlot = needsTT ? hubSlotId : 0;
    UInt32 ttPortNum = needsTT ? port1based : 0;
    if (!addressDevice(slotId, rootPort0based, routeString, speed, maxPkt0, ttHubSlot, ttPortNum)) {
        if (disableSlot(slotId))
            freeSlotResources(slotId);
        return false;
    }

    if (!enumerateSlotDevice(slotId, rootPort0based, routeString, speed, depth + 1, maxPkt0)) {
        if (disableSlot(slotId))
            freeSlotResources(slotId);
        return false;
    }
    return true;
}

// for an addressed slot, recurse into a hub's ports or look for a bulk-only MSC interface and publish a disk nub
bool RavynXHCIPort::enumerateSlotDevice(UInt32 slotId, UInt32 rootPort0based, UInt32 routeString,
                                        UInt32 speed, int depth, UInt16 maxPkt0)
{
    USBDeviceDescriptor devDesc;
    bzero(&devDesc, sizeof(devDesc));
    USBSetupPacket getDevDesc8 = { 0x80, USB_REQ_GET_DESCRIPTOR,
                                  (UInt16)(USB_DESC_DEVICE << 8), 0, 8 };
    if (!controlTransfer(slotId, getDevDesc8, &devDesc, 8, true)) return false;
    if (devDesc.bMaxPacketSize0 && devDesc.bMaxPacketSize0 != maxPkt0 && speed != 4) {
        if (!evaluateEP0MaxPacket(slotId, devDesc.bMaxPacketSize0)) return false;
    }
    USBSetupPacket getDevDesc = { 0x80, USB_REQ_GET_DESCRIPTOR,
                                  (UInt16)(USB_DESC_DEVICE << 8), 0, sizeof(devDesc) };
    if (!controlTransfer(slotId, getDevDesc, &devDesc, sizeof(devDesc), true)) return false;
    XHCI_Log("slot %u (route=%05x): device class=%02x subclass=%02x proto=%02x vid=%04x pid=%04x cfgs=%u",
            slotId, routeString, devDesc.bDeviceClass, devDesc.bDeviceSubClass,
            devDesc.bDeviceProtocol, devDesc.idVendor, devDesc.idProduct, devDesc.bNumConfigurations);

    if (devDesc.bNumConfigurations == 0) return false;

    // read the config descriptor header for wTotalLength, then the full blob
    USBConfigDescriptor cfgHdr;
    bzero(&cfgHdr, sizeof(cfgHdr));
    USBSetupPacket getCfgHdr = { 0x80, USB_REQ_GET_DESCRIPTOR,
                                (UInt16)(USB_DESC_CONFIGURATION << 8), 0, sizeof(cfgHdr) };
    if (!controlTransfer(slotId, getCfgHdr, &cfgHdr, sizeof(cfgHdr), true)) {
        XHCI_Log("slot %u: config descriptor header read failed", slotId);
        return false;
    }

    // composites with audio and vendor interfaces run past 512 bytes, wTotalLength is 16 bits
    UInt16 totalLen = cfgHdr.wTotalLength;
    if (totalLen < sizeof(cfgHdr) || totalLen > 4096) {
        XHCI_Log("slot %u: config descriptor length %u not usable", slotId, totalLen);
        return false;
    }

    uint8_t *cfgBuf = (uint8_t *)IOMalloc(totalLen);
    if (!cfgBuf) return false;
    USBSetupPacket getCfgFull = { 0x80, USB_REQ_GET_DESCRIPTOR,
                                 (UInt16)(USB_DESC_CONFIGURATION << 8), 0, totalLen };
    if (!controlTransfer(slotId, getCfgFull, cfgBuf, totalLen, true)) {
        XHCI_Log("slot %u: config descriptor read of %u bytes failed", slotId, totalLen);
        IOFree(cfgBuf, totalLen);
        return false;
    }
    UInt8 cfgValue = cfgHdr.bConfigurationValue;

    // note the hub's interrupt IN endpoint while the blob is at hand. real silicon forwards nothing to
    // the hub's ports (cc=4) until it is configured, even though it is never polled
    UInt8 hubIntrEp = 0;
    UInt16 hubIntrMaxPkt = 0;
    UInt8 hubIntrInterval = 0;
    {
        UInt32 off = 0;
        bool inHubIface = false;
        while (off + 2 <= totalLen) {
            UInt8 len = cfgBuf[off];
            UInt8 type = cfgBuf[off + 1];
            if (len < 2 || off + len > totalLen) break;
            if (type == 4 && len >= sizeof(USBInterfaceDescriptor)) {
                USBInterfaceDescriptor *ifd = (USBInterfaceDescriptor *)(cfgBuf + off);
                inHubIface = (ifd->bInterfaceClass == USB_DEV_CLASS_HUB);
            } else if (type == 5 && inHubIface && len >= sizeof(USBEndpointDescriptor)) {
                USBEndpointDescriptor *epd = (USBEndpointDescriptor *)(cfgBuf + off);
                if ((epd->bmAttributes & USB_EP_TYPE_MASK) == 3 /* interrupt */ &&
                    (epd->bEndpointAddress & USB_EP_DIR_IN) && !hubIntrEp) {
                    hubIntrEp = epd->bEndpointAddress & USB_EP_ADDR_MASK;
                    hubIntrMaxPkt = epd->wMaxPacketSize;
                    hubIntrInterval = epd->bInterval;
                }
            }
            off += len;
        }
    }
    IOFree(cfgBuf, totalLen);

    // only hubs and bulk-only disks are configured here, both in their first configuration
    USBSetupPacket setCfg = { 0x00, USB_REQ_SET_CONFIGURATION, cfgValue, 0, 0 };

    if (devDesc.bDeviceClass == USB_DEV_CLASS_HUB) {
        if (!controlTransfer(slotId, setCfg, NULL, 0, false)) {
            XHCI_Log("slot %u: SET_CONFIGURATION %u failed", slotId, cfgValue);
            return false;
        }
        if (depth >= 4) {
            XHCI_Log("slot %u: hub nesting too deep (depth=%d), not descending further", slotId, depth);
            return false;
        }
        bool superSpeedHub = (devDesc.bDeviceProtocol == USB_HUB_PROTO_SUPERSPEED);
        if (superSpeedHub && !hubSetDepth(slotId, (UInt16)depth)) {
            XHCI_Log("slot %u: SET_HUB_DEPTH(%d) failed", slotId, depth);
            return false;
        }
        UInt8 hubDescBuf[16];
        bzero(hubDescBuf, sizeof(hubDescBuf));
        if (!hubGetDescriptor(slotId, superSpeedHub, hubDescBuf, sizeof(hubDescBuf))) {
            XHCI_Log("slot %u: hub descriptor read failed", slotId);
            return false;
        }
        UInt8 numPorts = hubDescBuf[2];
        UInt32 powerGoodMs = ((UInt32)hubDescBuf[5]) * 2;
        if (powerGoodMs < 100) powerGoodMs = 100;
        if (powerGoodMs > 1000) powerGoodMs = 1000;
        XHCI_Log("slot %u: %s hub, %u downstream ports, intrEp=%u(%u), powerGood=%ums",
                slotId, superSpeedHub ? "SuperSpeed" : "USB2", numPorts,
                hubIntrEp, hubIntrMaxPkt, powerGoodMs);
        if (numPorts == 0 || numPorts > 32) return false;

        bool multiTT = (!superSpeedHub && devDesc.bDeviceProtocol == 2);
        if (!markSlotAsHub(slotId, numPorts, multiTT, hubIntrEp, hubIntrMaxPkt, hubIntrInterval))
            return false;

        for (UInt8 p = 1; p <= numPorts; p++)
            hubSetPortFeature(slotId, p, USB_HUB_FEAT_PORT_POWER);
        IOSleep(powerGoodMs);

        HubDevice &hub = fHubs[slotId];
        bzero(&hub, sizeof(hub));
        hub.valid = true;
        hub.superSpeed = superSpeedHub;
        hub.rootPort = (UInt8)rootPort0based;
        hub.numPorts = numPorts;
        hub.route = routeString;
        hub.depth = (UInt8)depth;
        for (UInt8 p = 1; p <= numPorts && p <= 15; p++) {
            if (enumerateHubPort(slotId, rootPort0based, routeString, p, superSpeedHub, depth))
                hub.attempted |= 1U << (p - 1);
            UInt32 status = 0;
            if (hubGetPortStatus(slotId, p, &status) && (status & USB_HUB_PORT_CONNECTION))
                hub.connected |= 1U << (p - 1);
        }
        return true; // an empty hub is still configured and must remain available for hotplug
    }

    // not a hub: look for a mass storage SCSI bulk-only interface and its endpoints, refetching the freed config blob
    cfgBuf = (uint8_t *)IOMalloc(totalLen);
    if (!cfgBuf) return false;
    if (!controlTransfer(slotId, getCfgFull, cfgBuf, totalLen, true)) { IOFree(cfgBuf, totalLen); return false; }

    bool foundMSC = false;
    UInt8 bulkInEp = 0, bulkOutEp = 0;
    UInt16 bulkInMaxPkt = 0, bulkOutMaxPkt = 0;
    UInt8 bulkInBurst = 0, bulkOutBurst = 0;
    // the bulk endpoint a SuperSpeed companion descriptor that follows belongs to, 0 none, 1 in, 2 out
    int lastBulk = 0;
    UInt8 mscIface = 0;
    // any interface that is not the disk: then the device is a composite and every interface needs publishing
    bool otherIface = false;
    // an interface with a UAS setting: a drive may offer only that
    int uasIface = -1;

    UInt32 off = 0;
    bool inMSCInterface = false;
    while (off + 2 <= totalLen) {
        UInt8 len = cfgBuf[off];
        UInt8 type = cfgBuf[off + 1];
        if (len < 2 || off + len > totalLen) break;

        if (type == 4 /* interface */ && len >= sizeof(USBInterfaceDescriptor)) {
            USBInterfaceDescriptor *ifd = (USBInterfaceDescriptor *)(cfgBuf + off);
            inMSCInterface = (ifd->bInterfaceClass == USB_IF_CLASS_MASS_STORAGE &&
                              ifd->bInterfaceSubClass == USB_IF_SUBCLASS_SCSI &&
                              ifd->bInterfaceProtocol == USB_IF_PROTOCOL_BULK_ONLY);
            if (inMSCInterface && !foundMSC) mscIface = ifd->bInterfaceNumber;
            if (inMSCInterface) foundMSC = true;
            else if (ifd->bInterfaceClass == USB_IF_CLASS_MASS_STORAGE &&
                     ifd->bInterfaceSubClass == USB_IF_SUBCLASS_SCSI && ifd->bInterfaceProtocol == 0x62)
                uasIface = ifd->bInterfaceNumber;
            else if (ifd->bAlternateSetting == 0) otherIface = true;
        } else if (type == 0x30 /* superspeed endpoint companion */ && len >= 6) {
            // bMaxBurst is packets per burst minus one, at most 15 (usb 3.2 9.6.7)
            UInt8 burst = cfgBuf[off + 2] & 0xf;
            if (lastBulk == 1) bulkInBurst = burst;
            else if (lastBulk == 2) bulkOutBurst = burst;
            lastBulk = 0;
        } else if (type == 5 /* endpoint */ && len >= sizeof(USBEndpointDescriptor)) {
            USBEndpointDescriptor *epd = (USBEndpointDescriptor *)(cfgBuf + off);
            lastBulk = 0;
            if (inMSCInterface && (epd->bmAttributes & USB_EP_TYPE_MASK) == USB_EP_TYPE_BULK) {
                if (epd->bEndpointAddress & USB_EP_DIR_IN) {
                    bulkInEp = epd->bEndpointAddress & USB_EP_ADDR_MASK;
                    bulkInMaxPkt = epd->wMaxPacketSize;
                    bulkInBurst = 0;
                    lastBulk = 1;
                } else {
                    bulkOutEp = epd->bEndpointAddress & USB_EP_ADDR_MASK;
                    bulkOutMaxPkt = epd->wMaxPacketSize;
                    bulkOutBurst = 0;
                    lastBulk = 2;
                }
            }
        }
        off += len;
    }
    // a drive with no bulk-only setting can be used only with UAS (with pdxhci_uas=1)
    UInt32 uasOn = 0;
    PE_parse_boot_argn("pdxhci_uas", &uasOn, sizeof(uasOn));
    bool uasOnly = !foundMSC && uasIface >= 0 && !otherIface && uasOn;
    if (uasOnly) mscIface = (UInt8)uasIface;

    // the descriptors are kept until the disk's transport is chosen
    bool uas = uasOnly || (foundMSC && bulkInEp && bulkOutEp && !otherIface), uasOk = true;
    uint8_t *uasCfg = NULL;
    if (uas) uasCfg = cfgBuf;
    else IOFree(cfgBuf, totalLen);

    if (!uasOnly && (!foundMSC || !bulkInEp || !bulkOutEp || otherIface)) {
        if (foundMSC && otherIface)
            XHCI_Log("slot %u: mass storage beside other interfaces; publishing generic USB device", slotId);
        else
            XHCI_Log("slot %u: no bulk-only mass storage interface found; publishing generic USB device", slotId);

        // other device types go to the generic IOUSBController/IOUSBDevice stack for personality matching.
        // they stay unconfigured until their driver calls SetConfiguration(): a SET_CONFIGURATION sent
        // here as well put an AX88179A in its vendor configuration, and the driver's switch to CDC NCM
        // then made it re-enumerate with that configuration only
        if (!fUSBBus) return false;

        // xhci speed ids 1 full, 2 low, 3 high, 4 super (xhci 1.2 table 7-13) to iousb's 0 low .. 3 super
        static const UInt8 kIOUSBSpeed[] = { kUSBDeviceSpeedFull, kUSBDeviceSpeedFull, kUSBDeviceSpeedLow, kUSBDeviceSpeedHigh, kUSBDeviceSpeedSuper };
        UInt8 usbSpeed = speed < 5 ? kIOUSBSpeed[speed] : kUSBDeviceSpeedSuper;
        IOUSBDevice *dev = fUSBBus->CreateAndConfigureDevice(slotId, usbSpeed, devDesc.bMaxPacketSize0);
        if (!dev) {
            XHCI_Log("slot %u: generic IOUSBDevice creation failed", slotId);
            return false;
        }
        if (!dev->attach(this)) {
            dev->release();
            return false;
        }
        if (!dev->start(this)) {
            dev->detach(this);
            dev->release();
            return false;
        }
        // IOUSBCompositeDriver calls SetConfiguration() itself, a second call here configured each device
        // twice and published duplicate interfaces (doubled HID input)
        fUSBDeviceNubs[slotId] = dev;
        dev->registerService();

        return true;
    }
    // the companion is only valid on a SuperSpeed link (xhci speed id 4 and up)
    if (speed < 4) bulkInBurst = bulkOutBurst = 0;
    XHCI_Log("slot %u: MSC interface found, bulkIn=ep%u(%u burst %u) bulkOut=ep%u(%u burst %u)",
            slotId, bulkInEp, bulkInMaxPkt, bulkInBurst, bulkOutEp, bulkOutMaxPkt, bulkOutBurst);

    if (!controlTransfer(slotId, setCfg, NULL, 0, false)) {
        XHCI_Log("slot %u: SET_CONFIGURATION %u failed", slotId, cfgValue);
        if (uasCfg) IOFree(uasCfg, totalLen);
        return false;
    }
    // UAS when asked for and offered, else bulk-only. Both use the same disk nub
    if (!(uas && uasStart(slotId, mscIface, uasCfg, totalLen, speed)) &&
        (uasOnly || !configureBulkEndpoints(slotId, bulkInEp, bulkInMaxPkt, bulkOutEp, bulkOutMaxPkt, bulkInBurst, bulkOutBurst)))
        uasOk = false;
    if (uasCfg) IOFree(uasCfg, totalLen);
    if (!uasOk)
        return false;

    // record and publish the nub, RavynXHCIMassStorageDisk fills capacity via SCSI INQUIRY/READ CAPACITY
    int idx = -1;
    for (int i = 0; i < 16; i++) if (!fMSC[i].valid) { idx = i; break; }
    if (idx < 0) return false;

    MSCDevice &m = fMSC[idx];
    bzero(&m, sizeof(m));
    m.valid = true;
    m.slotId = slotId;
    m.portNum = (UInt8)rootPort0based;
    m.bulkInEp = bulkInEp;
    m.bulkOutEp = bulkOutEp;
    m.bulkMaxPacket = bulkInMaxPkt;
    m.bulkOutMaxPacket = bulkOutMaxPkt;
    m.bulkInBurst = bulkInBurst;
    m.bulkOutBurst = bulkOutBurst;
    m.iface = mscIface;
    m.cfgValue = cfgValue;
    m.bulkOutMaxPacket = bulkOutMaxPkt;

    RavynXHCIMassStorageDisk *disk = new RavynXHCIMassStorageDisk;
    if (!disk) return false;
    if (!disk->initWithPort(this, idx) || !disk->attach(this)) {
        disk->release();
        return false;
    }
    fDiskNubs[idx] = disk;
    if (!disk->start(this)) {
        XHCI_Log("slot %u: nub start() failed", slotId);
        disk->detach(this);
        disk->release();
        fDiskNubs[idx] = NULL;
        return false;
    }
    disk->registerService();
    return true;
}

bool RavynXHCIPort::evaluateEP0MaxPacket(UInt32 slotId, UInt16 maxPkt)
{
    SlotResources &sr = fSlots[slotId];
    void *ic = sr.inputCtxMem->getBytesNoCopy();
    bzero(ic, inputCtxBytes());
    inputCtl(ic)->addFlags = (1u << 1);
    inputEp(ic, 1)->dword1 = EP_CTX_CERR(3) | (EP_TYPE_CONTROL << EP_CTX_TYPE_SHIFT) |
                             ((UInt32)maxPkt << EP_CTX_MAXPKT_SHIFT);
    UInt8 cc = 0;
    bool ok = doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
                        TRB_SET_TYPE(TRB_TYPE_EVALUATE_CONTEXT) | TRB_SET_SLOT(slotId),
                        &cc, NULL, 1000);
    XHCI_Log("slot %u: evaluate ep0 mps=%u cc=%u", slotId, maxPkt, cc);
    return ok && cc == TRB_CC_SUCCESS;
}

// full enumeration: Enable Slot -> Address -> GET_DESCRIPTOR -> hub or MSC
bool RavynXHCIPort::tryEnumerateMassStorage(UInt32 port0based, UInt32 speed)
{
    if (speed == 0) {
        speed = XHCI_PORTSC_SPEED(portRead32(port0based, XHCI_PORTSC));
    }

    UInt32 slotId = 0;
    if (!enableSlot(&slotId)) return false;
    XHCI_Log("Port %u: slot %u enabled", port0based, slotId);

    UInt16 maxPkt0 = 8;
    if (!addressDevice(slotId, port0based, 0, speed, maxPkt0)) {
        if (disableSlot(slotId))
            freeSlotResources(slotId);
        return false;
    }

    if (!enumerateSlotDevice(slotId, port0based, 0, speed, 0, maxPkt0)) {
        if (disableSlot(slotId))
            freeSlotResources(slotId);
        return false;
    }
    return true;
}

// one BOT command at a time. unplug takes the lock to retire the device, so a command
// either finishes first or finds the fMSC entry gone
IOReturn RavynXHCIPort::botTransfer(UInt32 slotId,
                                    const void *cbwCB, UInt8 cbwLen,
                                    UInt32 dataLen, bool dataIn,
                                    IOMemoryDescriptor *buffer, UInt64 bufOff,
                                    bool allowShort)
{
    if (!fMSCLock) return kIOReturnNoMemory;
    IOReturn uasResult;
    for (int tries = 0; uasTransfer(slotId, cbwCB, cbwLen, dataLen, dataIn, buffer, bufOff, allowShort, &uasResult); tries++) {
        if (uasResult != kIOReturnBusy || tries >= 2000) return uasResult;
        IOSleep(tries < 10 ? 1 : 10);   // the drive's queue is full
    }
    IOLockLock(fMSCLock);
    uint64_t start = mach_absolute_time();
    IOReturn ret = botTransferLocked(slotId, cbwCB, cbwLen, dataLen, dataIn, buffer, bufOff, allowShort);
    fBOTTime += mach_absolute_time() - start;
    fBOTBytes += dataLen;
    // every 4096 commands, not just the first: a one-shot report says nothing about later I/O
    bool report = ((++fBOTCommands % 4096) == 0);
    bool prof = (gBOTProf.enabled && (fBOTCommands % 1024) == 0);
    IOLockUnlock(fMSCLock);
    if (report) logBOTState("every 4096 commands");
    if (prof) logBOTProfile();
    return ret;
}

void RavynXHCIPort::logBOTProfile()
{
    uint64_t ns[kBOTPhases];
    IOLockLock(fMSCLock);
    UInt64 cmds = gBOTProf.cmds, bytes = gBOTProf.bytes, direct = gBOTProf.direct;
    for (int i = 0; i < kBOTPhases; i++) absolutetime_to_nanoseconds(gBOTProf.t[i], &ns[i]);
    bzero(&gBOTProf.t, sizeof(gBOTProf.t));
    gBOTProf.cmds = gBOTProf.bytes = gBOTProf.direct = 0;
    IOLockUnlock(fMSCLock);
    if (!cmds) return;
    XHCI_Log("bot profile: %llu commands %llu KiB (%llu direct), us per command cbw %llu map %llu data %llu csw %llu unmap %llu",
             cmds, bytes / 1024, direct, ns[0] / 1000 / cmds, ns[1] / 1000 / cmds, ns[2] / 1000 / cmds,
             ns[3] / 1000 / cmds, ns[4] / 1000 / cmds);
}

void RavynXHCIPort::logBOTState(const char *why)
{
    IOLockLock(fMSCLock);
    UInt64 cmds = fBOTCommands, bytes = fBOTBytes;
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(fBOTTime, &ns);
    IOLockUnlock(fMSCLock);
    XHCI_Log("bot %s: %llu commands %llu KiB, %llu us per command", why, cmds, bytes / 1024,
             cmds ? ns / 1000 / cmds : 0ULL);
    logInterruptState(why);
}

// flash sticks can take seconds to commit a write before they send the csw
#define kBOTDataTimeoutMs 20000

// the cached buffer when len fits, allocated on first use, else a one-off one
IOBufferMemoryDescriptor *RavynXHCIPort::botBuffer(IOBufferMemoryDescriptor **cache, UInt32 cacheLen, UInt32 len)
{
    if (cache && len <= cacheLen) {
        if (!*cache)
            *cache = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
                kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, cacheLen, fDMAMask);
        if (*cache) return *cache;
    }
    return IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, len, fDMAMask);
}

// bulkTransfer retains a buffer the controller may still write, so the cache lets go of it
void RavynXHCIPort::botBufferDone(IOBufferMemoryDescriptor **cache, IOBufferMemoryDescriptor *mem)
{
    if (!mem) return;
    if (cache && mem == *cache) {
        if (mem->getRetainCount() <= 1) return;
        *cache = NULL;
    }
    mem->release();
}

bool RavynXHCIPort::mapClientSegs(IODMACommand *&dma, IOMemoryDescriptor *buffer, UInt64 off, UInt32 len, bool in,
                                  XferSeg *segs, UInt32 *nseg)
{
    if (fNonCoherent || !buffer || off + len > buffer->getLength())
        return false;
    if (!dma) {
        UInt8 bits = (fDMAMask >> 32) ? 64 : 32;
        dma = IODMACommand::withSpecification(kIODMACommandOutputHost64, bits, 0, IODMACommand::kMapped);
        if (!dma) return false;
    }
    if (dma->setMemoryDescriptor(buffer, false) != kIOReturnSuccess)
        return false;
    if (dma->prepare(off, len) != kIOReturnSuccess) {
        dma->clearMemoryDescriptor(false);
        return false;
    }

    UInt32 n = 0;
    UInt64 pos = off;
    bool ok = true;
    while (pos < off + len) {
        IODMACommand::Segment64 seg;
        UInt32 cnt = 1;
        if (dma->gen64IOVMSegments(&pos, &seg, &cnt) != kIOReturnSuccess || cnt != 1 || !seg.fLength ||
            n == kMaxTDTRBs) {
            ok = false;
            break;
        }
        // neighbours that touch are one run
        if (n && segs[n - 1].addr + segs[n - 1].len == seg.fIOVMAddr) {
            segs[n - 1].len += (UInt32)seg.fLength;
        } else {
            segs[n].addr = seg.fIOVMAddr;
            segs[n].len = (UInt32)seg.fLength;
            n++;
        }
    }
    if (ok && pdXferTRBs(segs, n) > kMaxTDTRBs) ok = false;
    if (!ok) {
        dma->clearMemoryDescriptor(true);
        return false;
    }
    *nseg = n;
    return true;
}

IOReturn RavynXHCIPort::botTransferLocked(UInt32 slotId,
                                          const void *cbwCB, UInt8 cbwLen,
                                          UInt32 dataLen, bool dataIn,
                                          IOMemoryDescriptor *buffer, UInt64 bufOff,
                                          bool allowShort)
{
    int idx = -1;
    for (int i = 0; i < 16; i++) if (fMSC[i].valid && fMSC[i].slotId == slotId) { idx = i; break; }
    if (idx < 0) return kIOReturnNoDevice;
    MSCDevice &m = fMSC[idx];
    // a failed port reset leaves the bulk rings freed, the stick is gone until it is replugged
    if (!fSlots[slotId].bulkInRingMem || !fSlots[slotId].bulkOutRingMem) return kIOReturnNoDevice;

    // SYNCHRONIZE CACHE (10) and (16). A stick without the command fails it every time, once a second with a
    // file system that syncs: the caller gets the same answer without the traffic and the log line
    const UInt8 op = cbwLen ? *(const UInt8 *)cbwCB : 0;
    const bool flush = dataLen == 0 && (op == 0x35 || op == 0x91);
    if (flush && m.flushRefused >= 3) return kIOReturnIOError;

    static volatile SInt32 gTag = 0;
    UInt32 tag = (UInt32)OSIncrementAtomic(&gTag) + 1;

    IOBufferMemoryDescriptor *cbwMem = botBuffer(&fBOTCBWMem, sizeof(USBBOTCommandBlockWrapper),
                                                 sizeof(USBBOTCommandBlockWrapper));
    if (!cbwMem) return kIOReturnNoMemory;
    USBBOTCommandBlockWrapper *cbw = (USBBOTCommandBlockWrapper *)cbwMem->getBytesNoCopy();
    bzero(cbw, sizeof(*cbw));
    cbw->dCBWSignature = BOT_CBW_SIGNATURE;
    cbw->dCBWTag = tag;
    cbw->dCBWDataTransferLength = dataLen;
    cbw->bmCBWFlags = dataIn ? 0x80 : 0x00;
    cbw->bCBWLUN = 0;
    cbw->bCBWCBLength = cbwLen;
    bcopy(cbwCB, cbw->CBWCB, cbwLen);

    uint64_t tp = mach_absolute_time(), tn;
#define BOT_PHASE(i) do { tn = mach_absolute_time(); gBOTProf.t[i] += tn - tp; tp = tn; } while (0)
    UInt8 cc = 0;
    bool ok = bulkTransfer(slotId, m.bulkOutEp, false, cbwMem, sizeof(*cbw), 2000, NULL, &cc);
    botBufferDone(&fBOTCBWMem, cbwMem);
    BOT_PHASE(0);
    if (!ok) {
        XHCI_Log("BOT tag=%u cbw failed cc=%u", tag, cc);
        botResetRecovery(idx);
        return kIOReturnIOError;
    }

    IOBufferMemoryDescriptor *xferMem = NULL;
    UInt32 moved = 0;
    if (dataLen > 0) {
        // reads and writes go straight to and from the client's pages, the small commands bounce
        PDXferTable<RavynXferSeg> segTable(kMaxTDTRBs);
        RavynXferSeg *segs = segTable.v;
        UInt32 nseg = 0;
        // without the table the transfer bounces, as a short read does
        bool direct = segs && !allowShort && mapClientSegs(fMSCDMA, buffer, bufOff, dataLen, dataIn, segs, &nseg);
        BOT_PHASE(1);
        if (direct) gBOTProf.direct++;
        if (direct) {
            bool leaked = false;
            ok = bulkTransferSegs(slotId, dataIn ? m.bulkInEp : m.bulkOutEp, dataIn, segs, nseg, NULL,
                                  dataLen, kBOTDataTimeoutMs, &moved, &cc, &leaked);
            // the mapping is closed either way, the caller completes its buffer next and that panics on an open one
            fMSCDMA->clearMemoryDescriptor(true);
            if (leaked) {
                // the controller may still write it, so the pages stay wired for good
                buffer->retain();
                buffer->prepare();
            }
        } else {
            xferMem = botBuffer(&fBOTDataMem, kBOTMaxTransferBytes, dataLen);
            if (!xferMem) {
                // the device is waiting for a data phase that will never come
                botResetRecovery(idx);
                return kIOReturnNoMemory;
            }
            if (!dataIn && buffer) buffer->readBytes(bufOff, xferMem->getBytesNoCopy(), dataLen);
            else bzero(xferMem->getBytesNoCopy(), dataLen);

            ok = bulkTransfer(slotId, dataIn ? m.bulkInEp : m.bulkOutEp, dataIn, xferMem, dataLen, kBOTDataTimeoutMs, &moved, &cc);
        }
        if (!ok && cc != TRB_CC_STALL) {
            XHCI_Log("BOT tag=%u data %s failed cc=%u", tag, dataIn ? "in" : "out", cc);
            botBufferDone(&fBOTDataMem, xferMem);
            botResetRecovery(idx);
            return kIOReturnIOError;
        }
        // a stalled data phase still ends with a csw (bot 6.7.2), the halt is already cleared
        if (!ok) moved = 0;
        BOT_PHASE(2);
    }

    // the csw, read again once if the first attempt stalls (bot 6.7.2)
    IOReturn ret = kIOReturnIOError;
    bool needReset = true;
    IOBufferMemoryDescriptor *cswMem = botBuffer(&fBOTCSWMem, sizeof(USBBOTCommandStatusWrapper),
                                                 sizeof(USBBOTCommandStatusWrapper));
    if (cswMem) {
        USBBOTCommandStatusWrapper *csw = (USBBOTCommandStatusWrapper *)cswMem->getBytesNoCopy();
        UInt32 cswLen = 0;
        bool got = false;
        for (int attempt = 0; attempt < 2 && !got; attempt++) {
            bzero(csw, sizeof(*csw));
            got = bulkTransfer(slotId, m.bulkInEp, true, cswMem, sizeof(*csw), kBOTDataTimeoutMs, &cswLen, &cc);
            if (!got && cc != TRB_CC_STALL) break;
        }
        // the device answered but its completion event was lost, the ring is already stopped past it
        dmaFlush(csw, sizeof(*csw));
        if (!got && csw->dCSWSignature == BOT_CSW_SIGNATURE && csw->dCSWTag == tag) {
            XHCI_Log("BOT tag=%u csw arrived without its completion event, accepting it", tag);
            got = true;
            cswLen = sizeof(*csw);
        }
        if (!got || cswLen != sizeof(*csw) || csw->dCSWSignature != BOT_CSW_SIGNATURE || csw->dCSWTag != tag) {
            XHCI_Log("BOT tag=%u bad csw got=%d len=%u sig=%08x tag=%08x cc=%u",
                    tag, got, cswLen, csw->dCSWSignature, csw->dCSWTag, cc);
        } else if (csw->bCSWStatus == 0) {
            needReset = false;
            UInt32 residue = csw->dCSWDataResidue;
            if (residue <= dataLen && dataLen - residue < moved) moved = dataLen - residue;
            if (flush) m.flushRefused = 0;
            if (moved == dataLen || allowShort) ret = kIOReturnSuccess;
            else XHCI_Log("BOT tag=%u short transfer %u of %u residue=%u", tag, moved, dataLen, residue);
        } else if (csw->bCSWStatus == 1) {
            // command failed, the device stays in step so no reset is needed
            needReset = false;
            if (!flush) XHCI_Log("BOT tag=%u command 0x%02x failed residue=%u", tag, op, csw->dCSWDataResidue);
            else if (++m.flushRefused == 3) XHCI_Log("%s %s refuses to flush its cache, not asked again", m.vendor, m.product);
        } else {
            XHCI_Log("BOT tag=%u phase error status=%u", tag, csw->bCSWStatus);
        }
        botBufferDone(&fBOTCSWMem, cswMem);
    }
    if (needReset) botResetRecovery(idx);
    BOT_PHASE(3);

    if (ret == kIOReturnSuccess && dataIn && buffer && xferMem) {
        // bytes the device never sent stay zero
        if (moved < dataLen) bzero((UInt8 *)xferMem->getBytesNoCopy() + moved, dataLen - moved);
        buffer->writeBytes(bufOff, xferMem->getBytesNoCopy(), dataLen);
    }
    botBufferDone(&fBOTDataMem, xferMem);
    BOT_PHASE(4);
#undef BOT_PHASE
    gBOTProf.cmds++;
    gBOTProf.bytes += dataLen;
    return ret;
}

void RavynXHCIPort::botResetRecovery(UInt32 mscIndex)
{
    MSCDevice &m = fMSC[mscIndex];
    UInt32 slotId = m.slotId;
    SlotResources &sr = fSlots[slotId];
    if (!sr.inputCtxMem || !sr.deviceCtxMem || !sr.bulkInRingMem || !sr.bulkOutRingMem) return;

    // idle both rings first
    abortFailedTD(slotId, m.bulkInEp, true);
    abortFailedTD(slotId, m.bulkOutEp, false);

    USBSetupPacket rst;
    bzero(&rst, sizeof(rst));
    rst.bmRequestType = 0x21;
    rst.bRequest = 0xFF;    // bulk-only mass storage reset
    rst.wIndex = m.iface;
    bool resetOk = controlTransfer(slotId, rst, NULL, 0, false);

    // dropping and re-adding both endpoints zeroes the host sequence numbers
    UInt32 inDCI = m.bulkInEp * 2 + 1;
    UInt32 outDCI = m.bulkOutEp * 2;
    void *ic = sr.inputCtxMem->getBytesNoCopy();
    void *dc = sr.deviceCtxMem->getBytesNoCopy();
    dmaFlushContexts();
    bzero(ic, inputCtxBytes());
    inputCtl(ic)->dropFlags = (1U << inDCI) | (1U << outDCI);
    inputCtl(ic)->addFlags = (1U << 0) | (1U << inDCI) | (1U << outDCI);
    *inputSlot(ic) = *deviceSlot(dc);
    *inputEp(ic, inDCI) = *deviceEp(dc, inDCI);
    *inputEp(ic, outDCI) = *deviceEp(dc, outDCI);
    inputEp(ic, inDCI)->dword0 &= ~0x7U;
    inputEp(ic, outDCI)->dword0 &= ~0x7U;
    inputEp(ic, inDCI)->trDequeuePtr = (sr.bulkInRingMem->getPhysicalAddress() +
        (UInt64)sr.bulkInEnqueue * sizeof(XHCITRB)) | sr.bulkInCycle;
    inputEp(ic, outDCI)->trDequeuePtr = (sr.bulkOutRingMem->getPhysicalAddress() +
        (UInt64)sr.bulkOutEnqueue * sizeof(XHCITRB)) | sr.bulkOutCycle;
    UInt8 cc = 0;
    UInt32 slotOut = 0;
    doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
              TRB_SET_TYPE(TRB_TYPE_CONFIGURE_EP) | TRB_SET_SLOT(slotId), &cc, &slotOut, 1000);

    // and the device side of both endpoints
    bool clearIn = false, clearOut = false;
    USBSetupPacket clear;
    bzero(&clear, sizeof(clear));
    clear.bmRequestType = 0x02;
    clear.bRequest = 1;     // CLEAR_FEATURE(ENDPOINT_HALT)
    clear.wIndex = (UInt16)(m.bulkInEp | 0x80);
    clearIn = controlTransfer(slotId, clear, NULL, 0, false);
    clear.wIndex = m.bulkOutEp;
    clearOut = controlTransfer(slotId, clear, NULL, 0, false);
    XHCI_Log("usbdisk%u reset recovery: reset %d, endpoints reconfigured cc=%u, clear in %d out %d",
            mscIndex, resetOk, cc, clearIn, clearOut);

    // a stick that no longer answers its control endpoint only comes back through a port reset
    if ((!resetOk || !clearIn || !clearOut) && !botPortReset(mscIndex))
        XHCI_Log("usbdisk%u port reset failed, I/O to it now fails until it is replugged", mscIndex);
}

// reset the root port and bring the device back in the same slot, so the disk above it stays attached
bool RavynXHCIPort::botPortReset(UInt32 mscIndex)
{
    MSCDevice &m = fMSC[mscIndex];
    UInt32 slotId = m.slotId;
    UInt32 port = m.portNum;
    SlotResources &sr = fSlots[slotId];
    if (!sr.inputCtxMem || !sr.deviceCtxMem || !sr.ep0RingMem) return false;
    if (fSlotRoute[slotId] != 0) {
        XHCI_Log("usbdisk%u: behind a hub, no root port to reset", mscIndex);
        return false;
    }

    void *dc = sr.deviceCtxMem->getBytesNoCopy();
    dmaFlushContexts();
    UInt32 speed = (deviceSlot(dc)->dword0 >> SLOT_CTX_SPEED_SHIFT) & 0xF;
    UInt16 maxPkt0 = (UInt16)((deviceEp(dc, 1)->dword1 >> EP_CTX_MAXPKT_SHIFT) & 0xffff);

    // the same writes as resetAndEnumeratePort: change bits cleared first, PED written as 0
    UInt32 portsc = portRead32(port, XHCI_PORTSC);
    if (portsc & XHCI_PORTSC_RW1CS)
        portWrite32(port, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_PR) & ~XHCI_PORTSC_PED);
    portsc = portRead32(port, XHCI_PORTSC);
    portWrite32(port, XHCI_PORTSC, ((portsc & ~XHCI_PORTSC_RW1CS) & ~XHCI_PORTSC_PED) | XHCI_PORTSC_PR);
    bool enabled = false;
    for (int i = 0; i < 500; i++) {
        portsc = portRead32(port, XHCI_PORTSC);
        if ((portsc & XHCI_PORTSC_PED) && !(portsc & XHCI_PORTSC_PR)) { enabled = true; break; }
        IOSleep(2);
    }
    portWrite32(port, XHCI_PORTSC, (portsc & ~XHCI_PORTSC_PR) & ~XHCI_PORTSC_PED);
    if (!enabled || !(portsc & XHCI_PORTSC_CCS)) {
        XHCI_Log("usbdisk%u port reset: port %u not enabled, portsc=%08x", mscIndex, port, portsc);
        return false;
    }
    // the device needs 10 ms after reset before it takes a SET_ADDRESS (usb 2.0 9.2.6.3)
    IOSleep(20);

    // back to the default state: every endpoint but ep0 is disabled and the address is dropped
    UInt8 cc = 0;
    UInt32 slotOut = 0;
    bool resetOk = doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_RESET_DEVICE) | TRB_SET_SLOT(slotId), &cc, &slotOut, 1000) &&
                   cc == TRB_CC_SUCCESS;

    if (!resetOk) {
        XHCI_Log("usbdisk%u port reset: reset device failed cc=%u", mscIndex, cc);
        return false;
    }
    OSSafeReleaseNULL(sr.ep0PendingMem);
    sr.ep0NeedsRecovery = false;

    // a fresh ep0 ring, Address Device takes its dequeue pointer from the input context
    bzero((void *)sr.ep0Ring, kRingTRBs * sizeof(XHCITRB));
    sr.ep0Enqueue = 0;
    sr.ep0Cycle = 1;
    sr.ep0Ring[kRingTRBs - 1].param = sr.ep0RingMem->getPhysicalAddress();
    sr.ep0Ring[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE;
    dmaFlush(sr.ep0Ring, kRingTRBs * sizeof(XHCITRB));

    if (!sendAddressDeviceCommand(slotId, port, 0, speed, maxPkt0, false, 0, 0)) {
        XHCI_Log("usbdisk%u port reset: address failed", mscIndex);
        return false;
    }
    IOSleep(2);

    USBSetupPacket setCfg = { 0x00, USB_REQ_SET_CONFIGURATION, m.cfgValue, 0, 0 };
    bool cfgOk = controlTransfer(slotId, setCfg, NULL, 0, false);

    // the controller dropped the bulk endpoints, so their rings are free to replace
    if (sr.bulkInRingMem) { sr.bulkInRingMem->release(); sr.bulkInRingMem = NULL; sr.bulkInRing = NULL; }
    if (sr.bulkOutRingMem) { sr.bulkOutRingMem->release(); sr.bulkOutRingMem = NULL; sr.bulkOutRing = NULL; }
    bool epOk = cfgOk && configureBulkEndpoints(slotId, m.bulkInEp, m.bulkMaxPacket, m.bulkOutEp,
                                                m.bulkOutMaxPacket ? m.bulkOutMaxPacket : m.bulkMaxPacket,
                                                m.bulkInBurst, m.bulkOutBurst);
    XHCI_Log("usbdisk%u port reset: port %u speed %u, set configuration %d, endpoints %d",
             mscIndex, port, speed, cfgOk, epOk);
    return epOk;
}

// generic bulk endpoints: one ring per endpoint, transfers queue and complete
// on the bulk thread, which also polls the event ring when msi is missing
bool RavynXHCIPort::openBulkEndpoint(UInt32 slotId, UInt8 epNum, bool in, UInt16 maxPkt)
{
    return openTransferEndpoint(slotId, epNum, in, maxPkt, false, 0);
}

bool RavynXHCIPort::openInterruptEndpoint(UInt32 slotId, UInt8 epNum, UInt16 maxPkt, UInt8 bInterval)
{
    return openTransferEndpoint(slotId, epNum, true, maxPkt, true, bInterval);
}

bool RavynXHCIPort::openTransferEndpoint(UInt32 slotId, UInt8 epNum, bool in, UInt16 maxPkt, bool interrupt,
                                         UInt8 bInterval)
{
    if (!slotId || slotId >= 64 || !epNum || epNum >= 16)
        return false;
    // an interrupt endpoint's wMaxPacketSize carries the transactions per microframe in bits 11-12
    UInt16 packet = maxPkt & 0x7ff;
    UInt32 transactions = interrupt ? 1 + ((maxPkt >> 11) & 3) : 1;
    if (interrupt && (!packet || packet > 1024 || transactions > 3))
        return false;
    SlotResources &sr = fSlots[slotId];
    if (!sr.inputCtxMem || !sr.deviceCtxMem)
        return false;
    UInt32 dci = epNum * 2 + (in ? 1 : 0);
    // one open already is kept; one going away with its slot is not replaced here
    IOLockLock(fEventLock);
    BulkEndpoint *open = fBulk[slotId][dci];
    bool openValid = open && open->valid;
    IOLockUnlock(fEventLock);
    if (open)
        return openValid;

    BulkEndpoint *be = IONew(BulkEndpoint, 1);
    if (!be) return false;
    bzero(be, sizeof(*be));
    if (!allocRing(&be->ringMem, &be->ring, kRingTRBs)) {
        IODelete(be, BulkEndpoint, 1);
        return false;
    }
    be->in = in;
    be->slotId = slotId;
    be->dci = dci;
    be->interrupt = interrupt;
    be->maxPkt = packet;
    be->ringTRBs = kRingTRBs;
    be->cycle = 1;
    be->ring[kRingTRBs - 1].param = be->ringMem->getPhysicalAddress();
    be->ring[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE;
    dmaFlush(&be->ring[kRingTRBs - 1], sizeof(XHCITRB));

    void *ic = sr.inputCtxMem->getBytesNoCopy();
    bzero(ic, inputCtxBytes());
    inputCtl(ic)->addFlags = (1U << 0) | (1U << dci);
    *inputSlot(ic) = *deviceSlot(sr.deviceCtxMem->getBytesNoCopy());
    UInt32 entries = (inputSlot(ic)->dword0 >> SLOT_CTX_ENTRIES_SHIFT) & 0x1f;
    if (dci > entries) entries = dci;
    inputSlot(ic)->dword0 = (inputSlot(ic)->dword0 & ~(0x1fU << SLOT_CTX_ENTRIES_SHIFT)) |
                           (entries << SLOT_CTX_ENTRIES_SHIFT);
    if (interrupt) {
        UInt32 speed = (inputSlot(ic)->dword0 >> SLOT_CTX_SPEED_SHIFT) & 0xf;
        UInt32 esit = packet * transactions;
        inputEp(ic, dci)->dword0 = (UInt32)pdUSBInterruptInterval(speed, bInterval) << 16;
        inputEp(ic, dci)->dword1 = EP_CTX_CERR(3) | (EP_TYPE_INTERRUPT_IN << EP_CTX_TYPE_SHIFT) |
            ((transactions - 1) << 8) | ((UInt32)packet << EP_CTX_MAXPKT_SHIFT);
        inputEp(ic, dci)->avgTrbLen_maxEsitLo = (esit << 16) | esit;
    } else {
        inputEp(ic, dci)->dword1 = EP_CTX_CERR(3) |
            ((in ? EP_TYPE_BULK_IN : EP_TYPE_BULK_OUT) << EP_CTX_TYPE_SHIFT) |
            ((UInt32)packet << EP_CTX_MAXPKT_SHIFT);
        inputEp(ic, dci)->avgTrbLen_maxEsitLo = 1024;
    }
    inputEp(ic, dci)->trDequeuePtr = be->ringMem->getPhysicalAddress() | 1;

    UInt8 cc = 0;
    UInt32 slotOut = 0;
    bool ok = doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
        TRB_SET_TYPE(TRB_TYPE_CONFIGURE_EP) | TRB_SET_SLOT(slotId), &cc, &slotOut, 1000);
    if (!ok || cc != TRB_CC_SUCCESS) {
        XHCI_Log("%s: configure slot=%u ep=%u in=%d failed cc=%u", interrupt ? "intr" : "bulk", slotId, epNum,
            in, cc);
        be->ringMem->release();
        IODelete(be, BulkEndpoint, 1);
        return false;
    }
    be->valid = true;
    IOLockLock(fEventLock);
    fBulk[slotId][dci] = be;
    IOLockUnlock(fEventLock);
    XHCI_Log("%s: slot=%u ep=%u in=%d maxPkt=%u ready", interrupt ? "intr" : "bulk", slotId, epNum, in,
        be->maxPkt);

    if (!fBulkThreadStarted) {
        thread_t t;
        fBulkThreadStarted = true;
        if (kernel_thread_start((thread_continue_t)&RavynXHCIPort::bulkThread, this, &t) == KERN_SUCCESS)
            thread_deallocate(t);
        else
            fBulkThreadStarted = false;
    }
    return true;
}

IOReturn RavynXHCIPort::submitBulk(UInt32 slotId, UInt8 epNum, bool in, IOMemoryDescriptor *buffer,
                                   UInt32 len, IOUSBCompletion *completion)
{
    if (!slotId || slotId >= 64 || !epNum || epNum >= 16 || !buffer || !completion)
        return kIOReturnBadArgument;
    // len 0 is a zero length packet, OUT only
    if ((!len && in) || len > kMaxTRBTransferBytes || len > buffer->getLength())
        return kIOReturnBadArgument;
    UInt32 dci = epNum * 2 + (in ? 1 : 0);

    // Reserve room for a full last packet from an interrupt IN endpoint. The caller gets at most len.
    IOLockLock(fEventLock);
    BulkEndpoint *peek = fBulk[slotId][dci];
    UInt32 packet = in && peek && peek->valid && peek->interrupt ? peek->maxPkt : 0;
    IOLockUnlock(fEventLock);
    UInt32 xfer = packet ? ((len + packet - 1) / packet) * packet : len;
    if (xfer > kMaxTRBTransferBytes)
        return kIOReturnBadArgument;

    // aligned to a power of two at least its size, so it can't cross a 64 KiB boundary: a small
    // interrupt read takes one page, not a 64 KiB aligned run
    UInt64 align = PAGE_SIZE;
    while (align < xfer)
        align <<= 1;
    IOBufferMemoryDescriptor *bounce = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, xfer ? xfer : 1, fDMAMask & ~(align - 1));
    if (!bounce) return kIOReturnNoMemory;
    if (!in && buffer->readBytes(0, bounce->getBytesNoCopy(), len) != len) {
        bounce->release();
        return kIOReturnIOError;
    }
    dmaFlush(bounce->getBytesNoCopy(), xfer);

    IOLockLock(fEventLock);
    BulkEndpoint *be = fBulk[slotId][dci];
    IOReturn rc = kIOReturnSuccess;
    if (!be || !be->valid || be->isoch || (in && be->interrupt ? be->maxPkt : 0) != packet)
        rc = kIOReturnNotOpen;
    else if (be->broken)
        rc = kIOReturnNotResponding;
    else if (be->closing || be->count == kBulkMaxTDs)
        rc = kIOReturnNoResources;
    if (rc != kIOReturnSuccess) {
        IOLockUnlock(fEventLock);
        bounce->release();
        return rc;
    }
    BulkTD &td = be->td[(be->head + be->count) % kBulkMaxTDs];
    td.completion = *completion;
    td.client = buffer;
    buffer->retain();
    td.bounce = bounce;
    td.len = xfer;
    td.want = len;
    td.done = false;
    td.cc = 0;
    td.residual = 0;
    td.trbPhys = be->ringMem->getPhysicalAddress() + (UInt64)be->enqueue * sizeof(XHCITRB);
    pushTRB(be->ring, be->enqueue, be->cycle, kRingTRBs, bounce->getPhysicalAddress(), xfer,
            TRB_SET_TYPE(TRB_TYPE_NORMAL) | TRB_IOC | (in ? TRB_ISP : 0));
    be->count++;
    // an abort in progress rings it after its Set TR Dequeue, the stopped ring must not restart before;
    // under the lock, so an abort that starts now can't have its Stop Endpoint overtaken by this doorbell
    if (!be->busy)
        ringDoorbell(slotId, dci);
    IOLockUnlock(fEventLock);
    return kIOReturnSuccess;
}

// IOUSBIsocFrame stores only the low 16 bits of an IOReturn.
static UInt16 isochFrameStatus(IOReturn status)
{
    return (UInt16)status;
}

// called from serviceEventRing with fEventLock held
bool RavynXHCIPort::recordBulkEvent(UInt32 slot, UInt32 dci, UInt64 param, UInt32 status)
{
    BulkEndpoint *be = fBulk[slot][dci];
    if (!be) return false;
    if (be->isoch) {
        for (UInt32 i = 0; i < be->count; i++) {
            IsocTD &td = be->itd[(be->head + i) % kIsocMaxTDs];
            if (td.done) continue;
            for (UInt32 f = 0; f < td.numFrames; f++) {
                if (td.trbPhys[f] != param) continue;
                UInt32 cc = TRB_CC(status), residual = status & 0xffffff;
                UInt16 req = td.frames[f].frReqCount;
                bool okCC = (cc == TRB_CC_SUCCESS || cc == TRB_CC_SHORT_PACKET);

                td.frames[f].frActCount = (!okCC || residual > req) ? 0 : (UInt16)(req - residual);
                // short and missed-service frames still count, the stream goes on
                td.frames[f].frStatus = isochFrameStatus(okCC ? kIOReturnSuccess :
                    cc == kIsochMissedService ? kIOReturnUnderrun : kIOReturnIOError);
                td.trbPhys[f] = 0;
                if (f + 1 == td.numFrames) {
                    // Only the last frame has IOC. Earlier frames without events completed in full.
                    for (UInt32 j = 0; j < f; j++) {
                        if (td.trbPhys[j] != 0) {
                            td.frames[j].frActCount = td.frames[j].frReqCount;
                            td.frames[j].frStatus = kIOReturnSuccess;
                            td.trbPhys[j] = 0;
                        }
                    }
                    td.done = true;
                }
                return true;
            }
        }
        return true;
    }
    for (UInt32 i = 0; i < be->count; i++) {
        BulkTD &td = be->td[(be->head + i) % kBulkMaxTDs];
        if (td.done || td.trbPhys != param) continue;
        td.cc = TRB_CC(status);
        td.residual = status & 0xffffff;
        td.done = true;
        break;
    }
    return true;
}

void RavynXHCIPort::deliverBulkCompletions()
{
    IORecursiveLockLock(fDeliverLock);
    for (UInt32 slot = 1; slot < 64; slot++) {
        for (UInt32 dci = 2; dci < 32; dci++) {
            IOLockLock(fEventLock);
            bool isoch = fBulk[slot][dci] && fBulk[slot][dci]->isoch;
            IOLockUnlock(fEventLock);
            if (isoch) {
                deliverIsochCompletions(slot, dci);
                continue;
            }
            for (;;) {
                IOLockLock(fEventLock);
                BulkEndpoint *be = fBulk[slot][dci];
                if (!be || !be->count || !be->td[be->head].done) {
                    IOLockUnlock(fEventLock);
                    break;
                }
                BulkTD td = be->td[be->head];
                be->head = (be->head + 1) % kBulkMaxTDs;
                be->count--;
                bool in = be->in;
                UInt8 epNum = (UInt8)(dci / 2);
                // errors in a row on this endpoint: the 1st, 2nd, 4th, 8th... are logged
                bool failed = td.cc != TRB_CC_SUCCESS && td.cc != TRB_CC_SHORT_PACKET && td.cc != kBulkAborted &&
                    td.cc != TRB_CC_STOPPED && td.cc != TRB_CC_STOPPED_LENGTH;
                UInt32 errors = failed ? ++be->errors : 0;
                if (!failed && td.cc != kBulkAborted)
                    be->errors = 0;
                IOLockUnlock(fEventLock);

                UInt32 actual = td.residual > td.len ? 0 : td.len - td.residual;
                IOReturn ret;
                if (td.cc == TRB_CC_SUCCESS || td.cc == TRB_CC_SHORT_PACKET) {
                    ret = kIOReturnSuccess;
                    if (actual > td.want) {
                        actual = td.want;
                        ret = kIOReturnOverrun;
                    }
                    if (in && actual) {
                        dmaFlush(td.bounce->getBytesNoCopy(), actual);
                        td.client->writeBytes(0, td.bounce->getBytesNoCopy(), actual);
                    }
                } else {
                    actual = 0;
                    // 26 and 27 are the controller's stopped codes, a deliberate stop
                    ret = (td.cc == kBulkAborted || td.cc == TRB_CC_STOPPED || td.cc == TRB_CC_STOPPED_LENGTH) ? kIOReturnAborted :
                          td.cc == TRB_CC_STALL ? kIOUSBPipeStalled : kIOReturnIOError;
                }
                td.bounce->release();
                td.client->release();
                // a halted ring holds every later transfer, so flush it and let the driver resubmit (an
                // overrun completed on the controller, its ring runs on)
                if (ret != kIOReturnSuccess && ret != kIOReturnAborted && ret != kIOReturnOverrun) {
                    if ((errors & (errors - 1)) == 0)
                        XHCI_Log("bulk: slot=%u ep=%u in=%d cc=%u, resetting (error %u in a row)", slot, epNum, in,
                                 td.cc, errors);
                    abortBulk(slot, epNum, in, true);
                }
                if (td.completion.action)
                    (*td.completion.action)(td.completion.target, td.completion.parameter, ret, td.want - actual);
            }
        }
    }
    IORecursiveLockUnlock(fDeliverLock);
}

IOReturn RavynXHCIPort::abortBulk(UInt32 slotId, UInt8 epNum, bool in, bool reset)
{
    if (!slotId || slotId >= 64 || !epNum || epNum >= 16)
        return kIOReturnBadArgument;
    UInt32 dci = epNum * 2 + (in ? 1 : 0);
    // busy keeps the endpoint from being freed under us, and its doorbell quiet until the ring is moved
    IOLockLock(fEventLock);
    BulkEndpoint *be = fBulk[slotId][dci];
    if (!be || !be->valid) {
        IOLockUnlock(fEventLock);
        return kIOReturnSuccess;
    }
    be->busy++;
    // one at a time: an earlier abort's Set TR Dequeue must not land after ours and rewind the ring
    while (be->aborting)
        IOLockSleep(fEventLock, &be->aborting, THREAD_UNINT);
    be->aborting = true;
    bool live = be->valid;
    IOLockUnlock(fEventLock);

    UInt8 cc = 0;
    UInt32 slotOut = 0;
    // a halted endpoint refuses stop, a running one refuses reset
    if (live && (!doCommand(0, 0, TRB_SET_TYPE(reset ? TRB_TYPE_RESET_EP : TRB_TYPE_STOP_EP) |
                   TRB_SET_SLOT(slotId) | TRB_SET_EP(dci), &cc, &slotOut, 1000) || cc != TRB_CC_SUCCESS))
        doCommand(0, 0, TRB_SET_TYPE(reset ? TRB_TYPE_STOP_EP : TRB_TYPE_RESET_EP) |
                  TRB_SET_SLOT(slotId) | TRB_SET_EP(dci), &cc, &slotOut, 1000);
    serviceEventRing();

    // the ring is the controller's while the endpoint runs: if neither command stopped it, its tds and
    // their bounce buffers stay queued and complete as the controller runs them
    bool running = false;
    if (live && fSlots[slotId].deviceCtxMem) {
        dmaFlushContexts();
        running = (deviceEp(fSlots[slotId].deviceCtxMem->getBytesNoCopy(), dci)->dword0 & 0x7) == 1;
    }
    if (running) {
        XHCI_Log("abort slot=%u ep=%u in=%d: the endpoint still runs (cc=%u), its transfers stay queued", slotId,
                 epNum, in, cc);
        IOLockLock(fEventLock);
        be->aborting = false;
        IOLockWakeup(fEventLock, &be->aborting, false);
        if (--be->busy == 0)
            IOLockWakeup(fEventLock, &be->busy, false);
        IOLockUnlock(fEventLock);
        return kIOReturnNotResponding;
    }

    // the ring resumes just past the tds aborted here, a td queued after this lands right there
    IOLockLock(fEventLock);
    UInt64 next = be->ringMem->getPhysicalAddress() + (UInt64)be->enqueue * sizeof(XHCITRB);
    UInt8 cycle = be->cycle;
    for (UInt32 i = 0; i < be->count; i++) {
        if (be->isoch) {
            IsocTD &itd = be->itd[(be->head + i) % kIsocMaxTDs];
            if (!itd.done) itd.aborted = itd.done = true;
            continue;
        }
        BulkTD &td = be->td[(be->head + i) % kBulkMaxTDs];
        if (td.done) continue;
        td.cc = kBulkAborted;
        td.done = true;
    }
    bool valid = be->valid;
    IOLockUnlock(fEventLock);
    bool ok = !valid || (doCommand(next | cycle, 0, TRB_SET_TYPE(TRB_TYPE_SET_TR_DEQUEUE) |
                         TRB_SET_SLOT(slotId) | TRB_SET_EP(dci), &cc, &slotOut, 1000) && cc == TRB_CC_SUCCESS);

    // a td its client queued meanwhile waits for this doorbell; not if the stopped ring was not moved past
    // the aborted tds, the doorbell would run them again, into bounce buffers freed by now: the endpoint
    // then takes nothing until an abort moves its ring, and what was queued meanwhile ends aborted
    IOLockLock(fEventLock);
    be->broken = !ok;
    if (!ok) {
        XHCI_Log("abort slot=%u ep=%u in=%d: set dequeue failed cc=%u, no transfers until it succeeds", slotId,
                 epNum, in, cc);
        for (UInt32 i = 0; i < be->count; i++) {
            if (be->isoch) {
                IsocTD &itd = be->itd[(be->head + i) % kIsocMaxTDs];
                if (!itd.done) itd.aborted = itd.done = true;
                continue;
            }
            BulkTD &td = be->td[(be->head + i) % kBulkMaxTDs];
            if (!td.done) { td.cc = kBulkAborted; td.done = true; }
        }
    }
    bool kick = false;
    for (UInt32 i = 0; i < be->count && !kick; i++)
        kick = be->isoch ? !be->itd[(be->head + i) % kIsocMaxTDs].done : !be->td[(be->head + i) % kBulkMaxTDs].done;
    kick = kick && ok && be->valid && !be->closing && be->busy == 1;
    be->aborting = false;
    IOLockWakeup(fEventLock, &be->aborting, false);
    if (--be->busy == 0)
        IOLockWakeup(fEventLock, &be->busy, false);
    // under the lock, as in submitBulk: no other abort's Stop Endpoint can come between
    if (kick)
        ringDoorbell(slotId, dci);
    IOLockUnlock(fEventLock);
    // the aborted tds are done: the bulk thread delivers them now, not at its next poll
    wakeBulkThread();
    return ok ? kIOReturnSuccess : kIOReturnIOError;
}

void RavynXHCIPort::wakeBulkThread()
{
    if (!fEventWaitLock)
        return;
    IOLockLock(fEventWaitLock);
    fEventGeneration++;
    IOLockWakeup(fEventWaitLock, &fEventWaitChannel, false);
    IOLockUnlock(fEventWaitLock);
}

// with fEventLock held: an abort still using the endpoint finishes before it is freed
void RavynXHCIPort::waitEndpointIdle(BulkEndpoint *be)
{
    while (be->busy)
        IOLockSleep(fEventLock, &be->busy, THREAD_UNINT);
}

void RavynXHCIPort::bulkSyncDone(volatile UInt32 *result, IOReturn status, UInt32 remaining)
{
    IOLockLock(fEventWaitLock);
    result[0] = (UInt32)status;
    result[1] = remaining;
    result[2] = 1;
    IOLockWakeup(fEventWaitLock, (event_t)result, false);
    IOLockUnlock(fEventWaitLock);
}

static void pdBulkSyncDone(void *target, void *parameter, IOReturn status, UInt32 remaining)
{
    ((RavynXHCIPort *)target)->bulkSyncDone((volatile UInt32 *)parameter, status, remaining);
}

// the bulk thread delivers the completion and wakes the caller, which sleeps until then; only on that
// thread itself, or once it has stopped, does the caller drain the event ring
IOReturn RavynXHCIPort::bulkSync(UInt32 slotId, UInt8 epNum, bool in, IOMemoryDescriptor *buffer,
                                 UInt32 len, UInt32 timeoutMs, UInt32 *done)
{
    volatile UInt32 result[3] = { 0, 0, 0 };
    IOUSBCompletion c = { this, &pdBulkSyncDone, (void *)result };
    if (done) *done = 0;
    IOReturn ret = submitBulk(slotId, epNum, in, buffer, len, &c);
    if (ret != kIOReturnSuccess)
        return ret;
    uint64_t deadline = 0;
    if (timeoutMs)
        clock_interval_to_deadline(timeoutMs, kMillisecondScale, &deadline);
    bool aborted = false;
    for (;;) {
        // the bulk thread, or a completion being delivered on another thread, can't wait for the bulk
        // thread; after the timeout's abort the caller doesn't either, the bulk thread may be stuck
        bool self = fBulkStop || current_thread() == fBulkThread || IORecursiveLockHaveLock(fDeliverLock);
        if (self) {
            serviceEventRing();
            deliverBulkCompletions();
        } else if (aborted && IORecursiveLockTryLock(fDeliverLock)) {
            serviceEventRing();
            deliverBulkCompletions();
            IORecursiveLockUnlock(fDeliverLock);
        }
        uint64_t until;
        clock_interval_to_deadline(self ? 1 : 100, kMillisecondScale, &until);
        if (deadline && !aborted && deadline < until)
            until = deadline;
        IOLockLock(fEventWaitLock);
        if (!result[2])
            IOLockSleepDeadline(fEventWaitLock, (event_t)result, until, THREAD_UNINT);
        bool finished = result[2];
        IOLockUnlock(fEventWaitLock);
        if (finished)
            break;
        if (deadline && !aborted && mach_absolute_time() >= deadline) {
            abortBulk(slotId, epNum, in, false);
            aborted = true;
        }
    }
    if (done) *done = len - result[1];
    return (IOReturn)result[0] == kIOReturnAborted && aborted ? kIOUSBTransactionTimeout : (IOReturn)result[0];
}

void RavynXHCIPort::releaseEndpoint(BulkEndpoint *be)
{
    if (be->isoch && be->valid)
        OSDecrementAtomic(&fIsochOpen);
    be->ringMem->release();
    if (be->itd)
        IODelete(be->itd, IsocTD, kIsocMaxTDs);
    IODelete(be, BulkEndpoint, 1);
}

UInt32 RavynXHCIPort::microframeIndex()
{
    return rtRead32(XHCI_RT_MFINDEX) & 0x3fff;
}

// endpoint context for isochronous (xhci 1.2 6.2.3): no error count, the interval is a power of two
// in 125 us steps, a full-speed bInterval counts frames of eight of those
bool RavynXHCIPort::openIsochEndpoint(UInt32 slotId, UInt8 epNum, bool in, UInt16 maxPkt, UInt8 bInterval, UInt8 usbSpeed,
                                      UInt8 epMult, UInt8 maxBurst, UInt16 bytesPerInterval)
{
    if (!slotId || slotId >= 64 || !epNum || epNum >= 16)
        return false;
    SlotResources &sr = fSlots[slotId];
    if (!sr.inputCtxMem || !sr.deviceCtxMem)
        return false;
    UInt32 dci = epNum * 2 + (in ? 1 : 0);
    UInt32 size = maxPkt & 0x7ff, mult = (maxPkt >> 11) & 3, burst = 0;
    // the pipe's size already counts a high-speed endpoint's transactions, its mult and burst come apart
    if (bytesPerInterval && maxPkt) {
        mult = epMult & 3;
        burst = usbSpeed == kUSBDeviceSpeedSuper ? maxBurst & 15 : 0;
        size = usbSpeed == kUSBDeviceSpeedSuper ? maxPkt : maxPkt / (mult + 1);
        if (size > 1024)
            size = 1024;
    }
    // a high-speed endpoint's extra transactions go in Max Burst Size, Mult is SuperSpeed only (xhci 1.2 6.2.3.4)
    if (usbSpeed != kUSBDeviceSpeedSuper) {
        burst = mult;
        mult = 0;
    }

    // Keep the old ring attached until the controller has dropped its context.
    IOLockLock(fEventLock);
    BulkEndpoint *old = fBulk[slotId][dci];
    if (old && (!old->isoch || !old->valid || old->closing)) {
        IOLockUnlock(fEventLock);
        return false;
    }
    if (old)
        old->closing = true;
    IOLockUnlock(fEventLock);
    if (old) {
        if (abortBulk(slotId, epNum, in, false) == kIOReturnNotResponding) {
            IOLockLock(fEventLock);
            old->closing = false;
            IOLockUnlock(fEventLock);
            return false;
        }
        deliverBulkCompletions();
    }
    dmaFlushContexts();
    void *dc = sr.deviceCtxMem->getBytesNoCopy();
    if ((deviceEp(dc, dci)->dword0 & 7) != 0) {
        // closing an alternate interface drops the isoch endpoint in the xhc to release bandwidth
        void *ic = sr.inputCtxMem->getBytesNoCopy();
        bzero(ic, inputCtxBytes());
        inputCtl(ic)->dropFlags = (1U << dci);
        inputCtl(ic)->addFlags = (1U << 0);
        *inputSlot(ic) = *deviceSlot(dc);
        UInt32 entries = 1;
        for (UInt32 e = 31; e >= 2; e--) {
            if (e != dci && (deviceEp(dc, e)->dword0 & 0x7) != 0) {
                entries = e;
                break;
            }
        }
        inputSlot(ic)->dword0 = (inputSlot(ic)->dword0 & ~(0x1fU << SLOT_CTX_ENTRIES_SHIFT)) |
                               (entries << SLOT_CTX_ENTRIES_SHIFT);
        UInt8 cc = 0;
        UInt32 slotOut = 0;
        bool ok = doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
            TRB_SET_TYPE(TRB_TYPE_CONFIGURE_EP) | TRB_SET_SLOT(slotId), &cc, &slotOut, 1000);
        if (!ok || cc != TRB_CC_SUCCESS) {
            XHCI_Log("isoch: drop slot=%u ep=%u in=%d failed cc=%u", slotId, epNum, in, cc);
            if (old) {
                // Allow a later close or reopen to retry the drop, but no new I/O.
                IOLockLock(fEventLock);
                old->broken = true;
                old->closing = false;
                IOLockUnlock(fEventLock);
            }
            return false;
        }
    }
    if (old) {
        IOLockLock(fEventLock);
        fBulk[slotId][dci] = NULL;
        waitEndpointIdle(old);
        IOLockUnlock(fEventLock);
        releaseEndpoint(old);
    }
    if (!size)
        return true;

    BulkEndpoint *be = IONew(BulkEndpoint, 1);
    if (!be) return false;
    bzero(be, sizeof(*be));
    be->itd = IONew(IsocTD, kIsocMaxTDs);
    if (!be->itd || !allocRing(&be->ringMem, &be->ring, kIsocRingTRBs)) {
        if (be->itd) IODelete(be->itd, IsocTD, kIsocMaxTDs);
        IODelete(be, BulkEndpoint, 1);
        return false;
    }
    bzero(be->itd, sizeof(IsocTD) * kIsocMaxTDs);
    be->isoch = true;
    be->in = in;
    be->slotId = slotId;
    be->dci = dci;
    be->maxPkt = size;
    be->maxBurst = burst;
    be->ringTRBs = kIsocRingTRBs;
    be->cycle = 1;
    be->ring[kIsocRingTRBs - 1].param = be->ringMem->getPhysicalAddress();
    be->ring[kIsocRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE;
    dmaFlush(&be->ring[kIsocRingTRBs - 1], sizeof(XHCITRB));

    UInt32 interval = bInterval ? bInterval - 1 : 0;
    if (usbSpeed == kUSBDeviceSpeedFull || usbSpeed == kUSBDeviceSpeedLow)
        interval += 3;
    if (interval > 15) interval = 15;
    UInt32 esit = size * (mult + 1) * (burst + 1);
    if (bytesPerInterval && bytesPerInterval < esit)
        esit = bytesPerInterval;

    void *ic = sr.inputCtxMem->getBytesNoCopy();
    bzero(ic, inputCtxBytes());
    inputCtl(ic)->addFlags = (1U << 0) | (1U << dci);
    *inputSlot(ic) = *deviceSlot(dc);
    UInt32 entries = (inputSlot(ic)->dword0 >> SLOT_CTX_ENTRIES_SHIFT) & 0x1f;
    if (dci > entries) entries = dci;
    inputSlot(ic)->dword0 = (inputSlot(ic)->dword0 & ~(0x1fU << SLOT_CTX_ENTRIES_SHIFT)) |
                           (entries << SLOT_CTX_ENTRIES_SHIFT);
    inputEp(ic, dci)->dword0 = (interval << 16) | (mult << 8) | ((esit >> 16) << 24);
    inputEp(ic, dci)->dword1 = ((in ? EP_TYPE_ISOCH_IN : EP_TYPE_ISOCH_OUT) << EP_CTX_TYPE_SHIFT) |
        (size << EP_CTX_MAXPKT_SHIFT) | (burst << 8);
    inputEp(ic, dci)->trDequeuePtr = be->ringMem->getPhysicalAddress() | 1;
    inputEp(ic, dci)->avgTrbLen_maxEsitLo = ((esit & 0xffff) << 16) | (esit & 0xffff);

    UInt8 cc = 0;
    UInt32 slotOut = 0;
    bool ok = doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
        TRB_SET_TYPE(TRB_TYPE_CONFIGURE_EP) | TRB_SET_SLOT(slotId), &cc, &slotOut, 1000);
    if (!ok || cc != TRB_CC_SUCCESS) {
        XHCI_Log("isoch: configure slot=%u ep=%u in=%d failed cc=%u", slotId, epNum, in, cc);
        releaseEndpoint(be);
        return false;
    }
    be->valid = true;
    IOLockLock(fEventLock);
    fBulk[slotId][dci] = be;
    OSIncrementAtomic(&fIsochOpen);
    IOLockUnlock(fEventLock);
    XHCI_Log("isoch: slot=%u ep=%u in=%d maxPkt=%u mult=%u burst=%u esit=%u interval=%u ready", slotId, epNum, in, size, mult,
             burst, esit, interval);

    if (!fBulkThreadStarted) {
        thread_t t;
        fBulkThreadStarted = true;
        if (kernel_thread_start((thread_continue_t)&RavynXHCIPort::bulkThread, this, &t) == KERN_SUCCESS)
            thread_deallocate(t);
        else
            fBulkThreadStarted = false;
    }
    return true;
}

// one isoch TD per frame, laid out back to back in a bounce buffer, each started as soon as the
// endpoint's previous one is done (SIA) so a queue of transfers plays without gaps
IOReturn RavynXHCIPort::submitIsoch(UInt32 slotId, UInt8 epNum, bool in, IOMemoryDescriptor *buffer, UInt32 numFrames,
                                    IOUSBIsocFrame *frames, IOUSBCompletion *completion)
{
    if (!slotId || slotId >= 64 || !epNum || epNum >= 16 || !buffer || !frames || !completion)
        return kIOReturnBadArgument;
    if (!numFrames || numFrames > kIsocMaxFrames)
        return kIOReturnBadArgument;
    UInt32 dci = epNum * 2 + (in ? 1 : 0), len = 0;
    for (UInt32 f = 0; f < numFrames; f++)
        len += frames[f].frReqCount;
    if (!len || len > kMaxTRBTransferBytes || len > buffer->getLength())
        return kIOReturnBadArgument;

    IOBufferMemoryDescriptor *bounce = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, len, fDMAMask & ~0xFFFFULL);
    if (!bounce) return kIOReturnNoMemory;
    if (!in && buffer->readBytes(0, bounce->getBytesNoCopy(), len) != len) {
        bounce->release();
        return kIOReturnIOError;
    }
    dmaFlush(bounce->getBytesNoCopy(), len);

    IOLockLock(fEventLock);
    BulkEndpoint *be = fBulk[slotId][dci];
    // the ring holds ringTRBs - 1 TRBs, keep the in-flight frames below that
    UInt32 queued = 0;
    for (UInt32 i = 0; be && i < be->count; i++)
        queued += be->itd[(be->head + i) % kIsocMaxTDs].numFrames;
    if (!be || !be->valid || be->closing || be->broken || !be->isoch || be->count == kIsocMaxTDs ||
        queued + numFrames >= be->ringTRBs - 1) {
        IOLockUnlock(fEventLock);
        bounce->release();
        return !be || !be->valid ? kIOReturnNotOpen : be->broken ? kIOReturnNotResponding : kIOReturnNoResources;
    }
    IsocTD &td = be->itd[(be->head + be->count) % kIsocMaxTDs];
    td.completion = *completion;
    td.client = buffer;
    buffer->retain();
    td.bounce = bounce;
    td.frames = frames;
    td.numFrames = numFrames;
    td.len = len;
    td.done = td.aborted = false;
    UInt64 phys = bounce->getPhysicalAddress();
    for (UInt32 f = 0; f < numFrames; f++) {
        UInt32 n = frames[f].frReqCount;
        bool last = (f + 1 == numFrames);
        frames[f].frActCount = 0;
        frames[f].frStatus = isochFrameStatus(kIOReturnNotReady);
        td.trbPhys[f] = be->ringMem->getPhysicalAddress() + (UInt64)be->enqueue * sizeof(XHCITRB);
        // the TD's packets in bursts (xhci 1.2 4.11.2.3): burst count less one, and the last burst's packets less one
        UInt32 packets = be->maxPkt ? (n + be->maxPkt - 1) / be->maxPkt : 1, per = be->maxBurst + 1u;
        if (!packets)
            packets = 1;
        UInt32 tbc = (packets + per - 1) / per - 1, tlbpc = packets % per ? packets % per - 1 : per - 1;
        pushTRB(be->ring, be->enqueue, be->cycle, be->ringTRBs, phys, n,
                TRB_SET_TYPE(TRB_TYPE_ISOCH) | (last ? TRB_IOC : 0) | TRB_SIA | (in ? TRB_ISP : 0) |
                ((tbc & 3) << 7) | ((tlbpc & 15) << 16));
        phys += n;
    }
    be->count++;
    // an abort in progress rings it after its Set TR Dequeue, the stopped ring must not restart before;
    // under the lock, so an abort that starts now can't have its Stop Endpoint overtaken by this doorbell
    if (!be->busy)
        ringDoorbell(slotId, dci);
    IOLockUnlock(fEventLock);
    return kIOReturnSuccess;
}

void RavynXHCIPort::deliverIsochCompletions(UInt32 slot, UInt32 dci)
{
    for (;;) {
        IOLockLock(fEventLock);
        BulkEndpoint *be = fBulk[slot][dci];
        if (!be || !be->count || !be->itd[be->head].done) {
            IOLockUnlock(fEventLock);
            return;
        }
        IsocTD td = be->itd[be->head];
        be->head = (be->head + 1) % kIsocMaxTDs;
        be->count--;
        bool in = be->in;
        IOLockUnlock(fEventLock);

        UInt32 moved = 0, offset = 0;
        IOReturn ret = td.aborted ? kIOReturnAborted : kIOReturnSuccess;
        for (UInt32 f = 0; f < td.numFrames; f++) {
            if (td.aborted && td.frames[f].frStatus == isochFrameStatus(kIOReturnNotReady))
                td.frames[f].frStatus = isochFrameStatus(kIOReturnAborted);
            if (in && td.frames[f].frActCount) {
                dmaFlush((UInt8 *)td.bounce->getBytesNoCopy() + offset, td.frames[f].frActCount);
                td.client->writeBytes(offset, (UInt8 *)td.bounce->getBytesNoCopy() + offset, td.frames[f].frActCount);
            }
            if (!td.aborted && td.frames[f].frStatus != kIOReturnSuccess &&
                td.frames[f].frStatus != isochFrameStatus(kIOReturnUnderrun))
                ret = kIOReturnIOError;
            moved += td.frames[f].frActCount;
            offset += td.frames[f].frReqCount;
        }
        td.bounce->release();
        td.client->release();
        if (td.completion.action)
            (*td.completion.action)(td.completion.target, td.completion.parameter, ret, td.len - moved);
    }
}

void RavynXHCIPort::bulkThread(void *arg, wait_result_t)
{
    RavynXHCIPort *self = (RavynXHCIPort *)arg;
    self->fBulkThread = current_thread();
    while (!self->fBulkStop) {
        // an event filed while this thread delivered would wake nobody, so it only sleeps on an unchanged generation
        UInt32 generation = self->eventGeneration();
        self->serviceEventRing();
        self->deliverBulkCompletions();
        // an open isochronous ring also polls every 2 ms, a lost interrupt then costs one packet of slack
        AbsoluteTime deadline;
        clock_interval_to_deadline(self->fInterruptsEnabled && !self->fIsochOpen ? 20 : 2, kMillisecondScale, &deadline);
        IOLockLock(self->fEventWaitLock);
        if (self->fEventGeneration == generation)
            IOLockSleepDeadline(self->fEventWaitLock, &self->fEventWaitChannel, deadline, THREAD_UNINT);
        IOLockUnlock(self->fEventWaitLock);
    }
    thread_terminate(current_thread());
}

#include "RavynXHCIUAS.inl"
