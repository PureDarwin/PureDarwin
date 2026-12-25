// Copyright (c) 2026 The PureDarwin Project
// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <sys/errno.h>
#include "pd_drm_fb.h"
#include "pd_fbsd_os.h"
#include "pd_fbsd_xnu.h"
#include "pd_msm_display.h"

extern "C" int pd_msm_bootfb(uint64_t *, uint32_t *, uint32_t *, uint32_t *, uint32_t *);
extern "C" void pdos_dma_sync_phys(uint64_t, size_t);

class PDX1E80100Display : public IOService
{
    OSDeclareDefaultStructors(PDX1E80100Display);

public:
    bool start(IOService *provider) override;
};

OSDefineMetaClassAndStructors(PDX1E80100Display, IOService);

static constexpr uint32_t kSourceLeft = 0x4014;
static constexpr uint32_t kSourceRight = 0x6014;
static constexpr uint32_t kFlush = 0x15018;
static constexpr uint32_t kFrame = 0x390ac;
// X13s CTL0 request (sc8280xp-display.md section 10.3) with the adjacent source
// bit added, verified on the inherited split (x1e80100-yoga-display.md).
static constexpr uint32_t kSplitFlush = 0x200c3;
static constexpr size_t kPage = 4096;
// The GPU driver maps its buffers into user space in whole 16 KB pages.
static constexpr size_t kGPUPage = 16384;
// Stream configuration, timing and transport registers written between
// link training and the video request in the captured DPMS wake.
static constexpr unsigned kStreamRegisters[] = {
    0x38, 0x08, 0x2c, 0x1c, 0x20, 0x24, 0x28, 0x10, 0x18, 0x30, 0x4c, 0x34,
};
static constexpr size_t kLinkWindowSize = 0x50;

struct ScanoutLayout {
    size_t bufferBytes;
    size_t allocBytes;
    size_t tableBytes;
    uint32_t iova[2];
};

struct PanelWindows {
    uint64_t ahb;
    uint64_t aux;
    uint64_t link;
};

// The eDP I2C-over-AUX transactions in x1e80100-yoga-display.md use
// the active firmware link. No PHY, clock, or video timing writes here.
class DisplayAux {
public:
    DisplayAux(volatile uint32_t *ahb, volatile uint32_t *aux) : fAHB(ahb), fAUX(aux) {}
    bool readEDID(uint8_t *data, uint32_t &length);
    bool readDPCD(uint32_t address, uint8_t *data, unsigned length);
    bool writeDPCD(uint32_t address, const uint8_t *data, unsigned length);

private:
    bool transfer(uint8_t offset, uint8_t *data);
    void header(uint32_t command, uint32_t address, unsigned length);
    bool reply(uint32_t control, uint8_t *data, unsigned length);
    bool wait(uint32_t control);
    volatile uint32_t *fAHB;
    volatile uint32_t *fAUX;
};

void DisplayAux::header(uint32_t command, uint32_t address, unsigned length)
{
    constexpr uint32_t fifo = 0x34 / 4;
    fAUX[fifo] = 0x80000000 | (command << 12) | ((address >> 16) << 8);
    fAUX[fifo] = ((address >> 8) & 0xff) << 8;
    fAUX[fifo] = (address & 0xff) << 8;
    fAUX[fifo] = (length - 1) << 8;
}

bool DisplayAux::reply(uint32_t control, uint8_t *data, unsigned length)
{
    constexpr uint32_t fifo = 0x34 / 4;
    constexpr uint32_t transaction = 0x38 / 4;
    fAUX[transaction] = control & ~0x200;
    fAUX[fifo] = 0x80000001;
    (void)fAUX[fifo];
    bool valid = true;
    for (unsigned i = 0; i < length; ++i) {
        const uint32_t word = fAUX[fifo];
        valid &= ((word >> 16) & 0xff) == i;
        data[i] = (word >> 8) & 0xff;
    }
    return valid;
}

bool DisplayAux::wait(uint32_t control)
{
    constexpr uint32_t status = 0x20 / 4;
    constexpr uint32_t maskBits = 0x24924924;
    constexpr uint32_t done = 1u << 3;
    constexpr uint32_t acknowledge = 1u << 4;
    // Clear a stale completion without touching other interrupt causes.
    if (fAHB[status] & done)
        fAHB[status] = (fAHB[status] & maskBits) | acknowledge;
    fAUX[0x4c / 4] = 0x1f;
    fAUX[0x4c / 4] = 0x9f;
    fAUX[0x4c / 4] = 0;
    fAUX[0x38 / 4] = control;
    for (unsigned tick = 0; tick < 25; ++tick) {
        const uint32_t state = fAHB[status];
        if (state & done) {
            fAHB[status] = (state & maskBits) | acknowledge;
            return true;
        }
        IOSleep(1);
    }
    return false;
}

bool DisplayAux::transfer(uint8_t offset, uint8_t *data)
{
    constexpr uint32_t fifo = 0x34 / 4;
    constexpr uint32_t transaction = 0x38 / 4;
    const uint32_t original = fAUX[transaction];
    if (original & 0x200)
        return false;

    header(0, 0x50, 1);
    fAUX[fifo] = uint32_t(offset) << 8;
    fAUX[transaction] = 0;
    bool valid = wait(0xf00);
    if (valid) {
        header(1, 0x50, 16);
        fAUX[transaction] = 0;
        valid = wait(0x700) && reply(0x700, data, 16);
    }
    fAUX[transaction] = original;
    (void)fAUX[transaction];
    return valid;
}

bool DisplayAux::readDPCD(uint32_t address, uint8_t *data, unsigned length)
{
    constexpr uint32_t transaction = 0x38 / 4;
    const uint32_t original = fAUX[transaction];
    if (length == 0 || length > 16 || address >= 0x100000 ||
        length > 0x100000 - address || (original & 0x200))
        return false;
    // This controller selects native AUX in the transaction register.
    // The FIFO read bit is the same as for the I2C-over-AUX read.
    header(1, address, length);
    fAUX[transaction] = 0;
    const bool valid = wait(0x200) && reply(0x200, data, length);
    fAUX[transaction] = original;
    (void)fAUX[transaction];
    return valid;
}

bool DisplayAux::writeDPCD(uint32_t address, const uint8_t *data, unsigned length)
{
    constexpr uint32_t transaction = 0x38 / 4;
    const uint32_t original = fAUX[transaction];
    if (length == 0 || length > 16 || address >= 0x100000 ||
        length > 0x100000 - address || (original & 0x200))
        return false;
    header(0, address, length);
    for (unsigned i = 0; i < length; ++i)
        fAUX[0x34 / 4] = uint32_t(data[i]) << 8;
    fAUX[transaction] = 0;
    const bool complete = wait(0x200);
    fAUX[transaction] = original;
    (void)fAUX[transaction];
    return complete;
}

bool DisplayAux::readEDID(uint8_t *data, uint32_t &length)
{
    constexpr uint8_t header[] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    length = 0;
    for (unsigned offset = 0; offset < 128; offset += 16) {
        if (!transfer(offset, data + offset))
            return false;
    }
    if (memcmp(data, header, sizeof(header)) != 0 || data[126] > 1)
        return false;
    const unsigned bytes = 128u * (1 + data[126]);
    for (unsigned offset = 128; offset < bytes; offset += 16) {
        if (!transfer(offset, data + offset))
            return false;
    }
    for (unsigned offset = 0; offset < bytes; offset += 128) {
        uint8_t checksum = 0;
        for (unsigned i = 0; i < 128; ++i)
            checksum += data[offset + i];
        if (checksum)
            return false;
    }
    length = bytes;
    return true;
}

static bool
scanoutLayout(const pd_drm_fb_info &info, ScanoutLayout &layout)
{
    constexpr uint64_t limit = 1ULL << 32;
    if (!info.width || !info.height || (info.width & 1) || info.width > 0xffff ||
        info.height > 0xffff || info.pitch > 0xffff || (info.pitch & 63) ||
        info.pitch < info.width * 4 || (info.phys & (kPage - 1)) || info.phys >= limit)
        return false;

    layout.bufferBytes = (size_t(info.pitch) * info.height + kPage - 1) & ~(kPage - 1);
    layout.allocBytes = (layout.bufferBytes + kGPUPage - 1) & ~(kGPUPage - 1);
    const uint64_t consoleEnd = info.phys + layout.bufferBytes;
    if (consoleEnd > limit)
        return false;
    uint64_t next = 0x200000;
    constexpr unsigned buffers = 2;
    for (unsigned i = 0; i < buffers; ++i) {
        if (next < consoleEnd && next + layout.bufferBytes > info.phys)
            next = consoleEnd;
        if (next + layout.bufferBytes > limit)
            return false;
        layout.iova[i] = static_cast<uint32_t>(next);
        next += layout.bufferBytes;
    }
    // A root page plus the intermediate and leaf tables each range can touch.
    // Shared tables only reduce this bound.
    size_t pages = 1;
    for (unsigned i = 0; i <= buffers; ++i) {
        const uint64_t base = i == buffers ? info.phys : layout.iova[i];
        const uint64_t last = base + layout.bufferBytes - 1;
        pages += 2 + (last >> 30) - (base >> 30) + (last >> 21) - (base >> 21);
    }
    layout.tableBytes = pages * kPage;
    return true;
}

static uint64_t *
scanoutChildTable(uint64_t *tables, uint64_t tablePA, size_t tablePages, size_t &next, uint64_t &entry)
{
    if (!entry) {
        if (next >= tablePages)
            return nullptr;
        entry = (tablePA + next++ * kPage) | 3;
    }
    return tables + ((entry & ~uint64_t(kPage - 1)) - tablePA) / sizeof(*tables);
}

static bool
mapScanoutFrame(uint64_t *tables, uint64_t tablePA, const ScanoutLayout &layout,
    size_t &next, uint32_t iova, uint64_t phys)
{
    if ((phys & (kPage - 1)) || phys + layout.bufferBytes > (1ULL << 36))
        return false;
    const size_t tablePages = layout.tableBytes / kPage;
    for (size_t offset = 0; offset < layout.bufferBytes; offset += kPage) {
        const uint32_t va = iova + offset;
        auto *l2 = scanoutChildTable(tables, tablePA, tablePages, next, tables[va >> 30]);
        auto *l3 = l2 ? scanoutChildTable(tables, tablePA, tablePages, next, l2[(va >> 21) & 511]) : nullptr;
        if (!l3)
            return false;
        l3[(va >> 12) & 511] = (phys + offset) | 0xe43;
    }
    return true;
}

static bool
commitScanout(volatile uint32_t *dpu, uint32_t address)
{
    const uint32_t before = dpu[kFrame / 4];
    dpu[kSourceLeft / 4] = address;
    dpu[kSourceRight / 4] = address;
    __asm__ volatile("dsb oshst" ::: "memory");
    dpu[kFlush / 4] = kSplitFlush;
    (void)dpu[kFlush / 4];
    for (unsigned tick = 0; tick < 150; ++tick) {
        if (!(dpu[kFlush / 4] & kSplitFlush) && dpu[kFrame / 4] - before >= 1)
            return true;
        IOSleep(1);
    }
    return false;
}

static bool
inheritedSplit(const volatile uint32_t *dpu, const pd_drm_fb_info &info)
{
    const uint32_t halfWidth = info.width / 2;
    const uint32_t dimensions = (info.height << 16) | halfWidth;
    if (dpu[kFlush / 4] ||
        dpu[0x15000 / 4] != 0x0100002d || dpu[0x15004 / 4] != 0x0100002d ||
        dpu[0x44004 / 4] != dimensions || dpu[0x45004 / 4] != dimensions)
        return false;
    for (unsigned half = 0; half < 2; ++half) {
        auto *s = dpu + (0x4000 + half * 0x2000) / 4;
        if (s[0] != dimensions || s[2] != half * halfWidth ||
            s[3] != s[0] || s[4] != s[2] || s[5] != info.phys ||
            s[6] || s[7] || s[8] || s[9] != info.pitch || s[10] ||
            s[12] != 0x237ff || s[13] != 0x03020001 || s[14] != 0x80000000)
            return false;
    }
    return true;
}

static bool
inheritedBank(const volatile uint32_t *smmu)
{
    if ((smmu[0] & 1) || smmu[0x20 / 4] != 0x4c017e75 ||
        smmu[0x24 / 4] != 0x6000004a || smmu[0x820 / 4] != 0x80021c00 ||
        smmu[0xc20 / 4] != 4 || smmu[0x1010 / 4] != 0x1f000 ||
        smmu[0x1810 / 4] != 1 || smmu[0x84000 / 4] != 0xe0 ||
        smmu[0x84020 / 4] || smmu[0x84024 / 4] ||
        smmu[0x84028 / 4] || smmu[0x8402c / 4])
        return false;
    for (unsigned group = 0; group < 117; ++group) {
        if (group != 8 && (smmu[0x800 / 4 + group] & (1u << 31)) &&
            (smmu[0xc00 / 4 + group] & 0x300ff) == 4)
            return false;
    }
    return true;
}

// Independent of the GPU. The CPU writes both buffers, or the GPU after an export.
static struct {
    IOLock *lock;
    IOService *service;
    volatile uint32_t *dpu;
    volatile uint32_t *smmu;
    pd_drm_fb_info info;
    pd_drm_fb_mode modes[4];
    int modeCount;
    int currentMode;
    void *ahb;
    void *aux;
    volatile uint32_t *link;
    uint32_t brightnessMax;
    unsigned brightnessBytes;
    uint32_t railGPIO[3];
    uint32_t panelEnableGPIO[3];
    uint32_t phyHandle;
    uint32_t streamClockHandle;
    uint64_t railOutput;
    uint64_t streamClockGates;
    bool railActiveHigh;
    bool panelOff;
    uint8_t linkConfig[2];
    uint8_t linkCoding[2];
    uint8_t sinkEDPConfig;
    uint64_t txPhysical[2];
    uint64_t phyPhysical, pllPhysical;
    uint32_t linkControl;
    uint32_t phyDivider;
    uint32_t streamRegisters[sizeof(kStreamRegisters) / sizeof(kStreamRegisters[0])];
    uint32_t scanoutBeforeOff;
    uint32_t brightnessBeforeOff;
    uint8_t pwmBitsBeforeOff;
    ScanoutLayout layout;
    pd_drm_fb_connector connector;
    uint8_t edid[256];
    uint32_t edidLength;
    void *pixels[2];
    uint64_t physical[2];
    bool exported[2];
    uint64_t *tables;
    uint64_t tablePA;
    uint64_t flips;
    uint32_t control, tcr2, tcr, mair;
    bool translated;
} native;

static void
disableNativeBank()
{
    auto *bank = native.smmu + 0x84000 / 4;
    bank[0] = native.control;
    (void)bank[0];
    *reinterpret_cast<volatile uint64_t *>(bank + 0x20 / 4) = 0;
    bank[0x10 / 4] = native.tcr2;
    bank[0x30 / 4] = native.tcr;
    bank[0x38 / 4] = native.mair;
    (void)bank[0x38 / 4];
    native.translated = false;
}

static bool
enableNativeBank()
{
    auto *bank = native.smmu + 0x84000 / 4;
    auto *ttbr = reinterpret_cast<volatile uint64_t *>(bank + 0x20 / 4);
    native.control = bank[0];
    native.tcr2 = bank[0x10 / 4];
    native.tcr = bank[0x30 / 4];
    native.mair = bank[0x38 / 4];
    bank[0x610 / 4] = 4;
    bank[0x7f0 / 4] = 0;
    for (unsigned retry = 0; retry < 100 && (bank[0x7f4 / 4] & 1); ++retry)
        IODelay(10);
    if (bank[0x7f4 / 4] & 1)
        return false;
    bank[0x10 / 4] = 0x38011;
    bank[0x30 / 4] = 0x800020;
    bank[0x38 / 4] = 0x44;
    *ttbr = native.tablePA | (4ULL << 48);
    __asm__ volatile("dsb oshst" ::: "memory");
    if (bank[0x10 / 4] == 0x38071 && bank[0x30 / 4] == 0x800020 &&
        bank[0x38 / 4] == 0x44 && *ttbr == (native.tablePA | (4ULL << 48))) {
        bank[0] = 0x1127;
        native.translated = bank[0] == 0x127 && !(bank[0x58 / 4] & 0xc00001fe);
    }
    if (!native.translated)
        disableNativeBank();
    return native.translated;
}

static int
nativeRestore(int display)
{
    if (display != 0)
        return -ENODEV;
    IOLockLock(native.lock);
    int result = 0;
    if (native.panelOff) {
        result = -EAGAIN;
    } else if (native.translated) {
        if (commitScanout(native.dpu, static_cast<uint32_t>(native.info.phys))) {
            disableNativeBank();
            IOLog("PDX1E80100Display: console restored after %llu native flips\n",
                (unsigned long long)native.flips);
        } else {
            // Scanout can still fetch either buffer. Keep both pages pinned.
            result = -EIO;
            IOLog("PDX1E80100Display: console restore timed out\n");
        }
    }
    IOLockUnlock(native.lock);
    return result;
}

static int
nativeFlip(int display, int index, uint64_t *sequence, uint64_t *ns)
{
    if (display != 0 || index < 0 || index >= 2)
        return -EINVAL;
    const int rendered = pd_msm_scanout_wait(index);
    if (rendered)
        return rendered;
    IOLockLock(native.lock);
    if (native.panelOff) {
        IOLockUnlock(native.lock);
        return -EAGAIN;
    }
    if (!native.translated &&
        (!inheritedSplit(native.dpu, native.info) || !inheritedBank(native.smmu) ||
        !enableNativeBank())) {
        IOLockUnlock(native.lock);
        return -EIO;
    }
    // All writers use write-combined mappings. Thus the clean at export is sufficient.
    if (!native.exported[index])
        pdos_dma_sync_phys(native.physical[index], native.layout.bufferBytes);
    const bool committed = commitScanout(native.dpu, native.layout.iova[index]);
    const uint32_t fault = native.smmu[(0x84000 + 0x58) / 4] & 0xc00001fe;
    if (committed && !fault) {
        *sequence = native.dpu[kFrame / 4];
        absolutetime_to_nanoseconds(mach_absolute_time(), ns);
        ++native.flips;
        if (native.flips == 1)
            IOLog("PDX1E80100Display: native scanout active\n");
    } else {
        IOLog("PDX1E80100Display: native commit=%u SMMU fault=%08x\n", committed, fault);
    }
    IOLockUnlock(native.lock);
    return committed && !fault ? 0 : -EIO;
}

static int nativeOnScreen(int display, pd_drm_fb_info *info)
{
    if (display != 0)
        return -ENODEV;
    IOLockLock(native.lock);
    *info = native.info;
    IOLockUnlock(native.lock);
    return 0;
}

static int nativeMode(int display, int index, pd_drm_fb_mode *mode)
{
    if (display != 0 || index < 0 || index >= native.modeCount)
        return -EINVAL;
    *mode = native.modes[index];
    return 0;
}

static int nativeConnector(int display, pd_drm_fb_connector *connector)
{
    if (display != 0)
        return -ENODEV;
    *connector = native.connector;
    return 0;
}

static IORegistryEntry *
findDisplayChild(IORegistryEntry *parent, const char *name)
{
    OSIterator *children = parent->getChildIterator(gIODTPlane);
    if (!children)
        return nullptr;
    IORegistryEntry *match = nullptr;
    while (auto *child = OSDynamicCast(IORegistryEntry, children->getNextObject())) {
        const char *childName = child->getName(gIODTPlane);
        if (childName && strcmp(childName, name) == 0) {
            match = child;
            match->retain();
            break;
        }
    }
    children->release();
    return match;
}

static bool
readCells(IORegistryEntry *node, const char *key, uint32_t *cells, unsigned count)
{
    auto *data = OSDynamicCast(OSData, node->getProperty(key));
    const size_t length = count * sizeof(*cells);
    if (!data || data->getLength() != length)
        return false;
    memcpy(cells, data->getBytesNoCopy(), length);
    return true;
}

static IORegistryEntry *
copyPhandleNode(uint32_t handle)
{
    if (!handle)
        return nullptr;
    auto *root = IORegistryEntry::fromPath("/", gIODTPlane);
    auto *nodes = root ? IORegistryIterator::iterateOver(root, gIODTPlane,
        kIORegistryIterateRecursively) : nullptr;
    IORegistryEntry *match = nullptr;
    while (nodes) {
        auto *entry = OSDynamicCast(IORegistryEntry, nodes->getNextObject());
        if (!entry)
            break;
        uint32_t phandle;
        if ((readCells(entry, "AAPL,phandle", &phandle, 1) ||
                readCells(entry, "phandle", &phandle, 1)) && phandle == handle) {
            match = entry;
            match->retain();
            break;
        }
    }
    OSSafeReleaseNULL(nodes);
    OSSafeReleaseNULL(root);
    return match;
}

static void
readPanelPowerSpecifiers(IORegistryEntry *controller, IORegistryEntry *panel)
{
    uint32_t phy, supply, panelEnable[3], railEnable[3];
    if (!readCells(controller, "phys", &phy, 1) ||
        !readCells(panel, "power-supply", &supply, 1) ||
        !readCells(panel, "enable-gpios", panelEnable, 3)) {
        IOLog("PDX1E80100Display: missing panel power specifiers\n");
        return;
    }
    auto *supplyNode = copyPhandleNode(supply);
    if (!supplyNode) {
        IOLog("PDX1E80100Display: panel supply phandle %x was not imported\n", supply);
        return;
    }
    constexpr char fixed[] = "regulator-fixed";
    auto *compatible = OSDynamicCast(OSData, supplyNode->getProperty("compatible"));
    if (compatible && compatible->getLength() >= sizeof(fixed) &&
        memcmp(compatible->getBytesNoCopy(), fixed, sizeof(fixed)) == 0 &&
        (readCells(supplyNode, "gpio", railEnable, 3) ||
            readCells(supplyNode, "gpios", railEnable, 3))) {
        memcpy(native.railGPIO, railEnable, sizeof(railEnable));
        memcpy(native.panelEnableGPIO, panelEnable, sizeof(panelEnable));
        native.phyHandle = phy;
        native.railActiveHigh = supplyNode->getProperty("enable-active-high") != nullptr;
        uint32_t clocks[10];
        if (readCells(controller, "clocks", clocks, 10) &&
            clocks[4] == clocks[6] && clocks[6] == clocks[8] &&
            clocks[5] == 0x2f && clocks[7] == 0x32 && clocks[9] == 0x33)
            native.streamClockHandle = clocks[4];
    }
    supplyNode->release();
}

static void
resolveStreamClockGates()
{
    auto *cc = copyPhandleNode(native.streamClockHandle);
    auto *ccReg = cc ? OSDynamicCast(OSData, cc->getProperty("reg")) : nullptr;
    auto *ccCompat = cc ? OSDynamicCast(OSData, cc->getProperty("compatible")) : nullptr;
    constexpr char name[] = "qcom,x1e80100-dispcc";
    uint64_t range[2];
    if (ccCompat && ccCompat->getLength() >= sizeof(name) &&
        memcmp(ccCompat->getBytesNoCopy(), name, sizeof(name)) == 0 &&
        ccReg && ccReg->getLength() >= sizeof(range)) {
        memcpy(range, ccReg->getBytesNoCopy(), sizeof(range));
        if (range[0] && range[1] >= 0x80a0)
            native.streamClockGates = range[0] + 0x8094;
    }
    OSSafeReleaseNULL(cc);
    if (!native.streamClockGates)
        IOLog("PDX1E80100Display: DPTX3 clock provider %x unavailable\n", native.streamClockHandle);
}

static void
resolvePanelRail()
{
    const uint32_t *railEnable = native.railGPIO;
    const uint32_t *panelEnable = native.panelEnableGPIO;
    auto *gpio = copyPhandleNode(railEnable[0]);
    auto *panelGPIO = copyPhandleNode(panelEnable[0]);
    auto *pmic = panelGPIO ? panelGPIO->getParentEntry(gIODTPlane) : nullptr;
    uint32_t pmicReg[2] = {}, pmicGPIOBase = 0;
    const bool havePMIC = pmic && readCells(pmic, "reg", pmicReg, 2);
    const bool havePMICGPIO = panelGPIO && readCells(panelGPIO, "reg", &pmicGPIOBase, 1);
    uint64_t registers[2] = {};
    auto *tlmm = gpio ? OSDynamicCast(OSData, gpio->getProperty("compatible")) : nullptr;
    auto *reg = gpio ? OSDynamicCast(OSData, gpio->getProperty("reg")) : nullptr;
    constexpr char tlmmName[] = "qcom,x1e80100-tlmm";
    const bool haveTLMM = tlmm && tlmm->getLength() >= sizeof(tlmmName) &&
        memcmp(tlmm->getBytesNoCopy(), tlmmName, sizeof(tlmmName)) == 0;
    if (reg && reg->getLength() >= sizeof(registers))
        memcpy(registers, reg->getBytesNoCopy(), sizeof(registers));
    if (haveTLMM && railEnable[2] == 0 &&
        panelEnable[1] == 4 && panelEnable[2] == 0 && havePMIC &&
        // The loader combines the two SPMI address cells (SID and
        // address type) into a native u64 when #size-cells is zero.
        ((pmicReg[0] == 0 && pmicReg[1] == 3) ||
            (pmicReg[0] == 3 && pmicReg[1] == 0)) &&
        havePMICGPIO && pmicGPIOBase == 0x8800) {
        const uint64_t offset = uint64_t(railEnable[1]) * 0x1000;
        if (registers[0] && registers[1] >= 8 && offset <= registers[1] - 8)
            native.railOutput = registers[0] + offset;
    }
    OSSafeReleaseNULL(panelGPIO);
    OSSafeReleaseNULL(gpio);
    if (!native.railOutput)
        IOLog("PDX1E80100Display: panel rail GPIO unavailable\n");
}

static bool
discoverConnector(IOService *mdss, pd_drm_fb_connector &connector, PanelWindows &windows)
{
    OSIterator *children = mdss->getChildIterator(gIODTPlane);
    if (!children)
        return false;
    unsigned panels = 0;
    while (auto *controller = OSDynamicCast(IORegistryEntry, children->getNextObject())) {
        auto *compat = OSDynamicCast(OSData, controller->getProperty("compatible"));
        constexpr char dpCompatible[] = "qcom,x1e80100-dp";
        if (!compat || compat->getLength() < sizeof(dpCompatible) ||
            memcmp(compat->getBytesNoCopy(), dpCompatible, sizeof(dpCompatible)) != 0)
            continue;
        IORegistryEntry *aux = findDisplayChild(controller, "aux-bus");
        if (!aux)
            continue;
        IORegistryEntry *panel = findDisplayChild(aux, "panel");
        aux->release();
        if (!panel)
            continue;
        const bool identified = panel->getProperty("compatible") != nullptr;
        if (identified)
            readPanelPowerSpecifiers(controller, panel);
        panel->release();
        if (!identified)
            continue;
        ++panels;
        const char *name = controller->getName(gIODTPlane);
        strlcpy(connector.type, "eDP", sizeof(connector.type));
        strlcpy(connector.name, name ? name : connector.type, sizeof(connector.name));
        connector.connected = connector.internal = 1;
        // The X1E80100 DP binding starts reg with the AHB, AUX, and LINK
        // windows. XNU Loader imports these two-cell address/size pairs
        // as native u64 values.
        auto *reg = OSDynamicCast(OSData, controller->getProperty("reg"));
        uint64_t handles[6];
        if (reg && reg->getLength() >= sizeof(handles)) {
            memcpy(handles, reg->getBytesNoCopy(), sizeof(handles));
            if (handles[1] >= 0x30 && handles[3] >= 0xc0) {
                windows.ahb = handles[0];
                windows.aux = handles[2];
                windows.link = handles[5] >= kLinkWindowSize ? handles[4] : 0;
            }
        }
    }
    children->release();
    return panels == 1;
}

static void
identifyPanel(const PanelWindows &windows, uint8_t *edid, uint32_t &length)
{
    if (!windows.ahb || !windows.aux)
        return;
    void *ahb = pdos_map_phys(windows.ahb, 0x30, 1);
    void *aux = pdos_map_phys(windows.aux, 0xc0, 1);
    if (ahb && aux) {
        DisplayAux display(static_cast<volatile uint32_t *>(ahb), static_cast<volatile uint32_t *>(aux));
        if (display.readEDID(edid, length))
            IOLog("PDX1E80100Display: read %u bytes of panel EDID\n", length);
        else
            IOLog("PDX1E80100Display: panel EDID not available over AUX\n");
        uint8_t receiver[16];
        if (display.readDPCD(0, receiver, sizeof(receiver)))
            IOLog("PDX1E80100Display: DPCD revision=%02x max-rate=%02x max-lanes=%u\n",
                receiver[0], receiver[1], receiver[2] & 0x1f);
    }
    native.ahb = ahb;
    native.aux = aux;
}

// The observed X1E80100 split route uses half a line per timing engine.
static constexpr uint32_t kTiming = 0x39000 / 4;
static constexpr unsigned kVerticalRegisters[] = { 0x0c, 0x1c, 0x24, 0x2c, 0x34 };

static uint32_t linkTotal(const pd_drm_fb_mode &mode)
{
    return (mode.vtotal << 16) | mode.htotal;
}

static uint32_t linkStart(const pd_drm_fb_mode &mode)
{
    return ((mode.vtotal - mode.vsync_start) << 16) | (mode.htotal - mode.hsync_start);
}

static bool
sameStream(const pd_drm_fb_mode &boot, const pd_drm_fb_mode &mode)
{
    return boot.clock_khz == mode.clock_khz && boot.htotal == mode.htotal &&
        boot.hsync_start == mode.hsync_start && boot.hsync_end == mode.hsync_end &&
        boot.vsync_start == mode.vsync_start && boot.vsync_end == mode.vsync_end &&
        boot.flags == mode.flags;
}

static void
discoverModes(const pd_drm_fb_info &info, const PanelWindows &windows)
{
    auto &boot = native.modes[0];
    boot.width = info.width;
    boot.height = info.height;
    boot.refresh = info.refresh;
    boot.preferred = 1;
    native.modeCount = 1;
    if (native.edidLength < 128)
        return;

    pd_drm_fb_mode timings[4] = {};
    unsigned count = 0;
    for (unsigned offset = 54; offset <= 108; offset += 18) {
        const uint8_t *d = native.edid + offset;
        pd_drm_fb_mode mode = {};
        mode.clock_khz = 10 * (uint32_t(d[1]) << 8 | d[0]);
        mode.width = d[2] | (uint32_t(d[4] & 0xf0) << 4);
        mode.height = d[5] | (uint32_t(d[7] & 0xf0) << 4);
        if (!mode.clock_khz || mode.width != info.width || mode.height != info.height ||
            (d[17] & 0x98) != 0x18)
            continue;
        mode.htotal = mode.width + (d[3] | (uint32_t(d[4] & 0x0f) << 8));
        mode.vtotal = mode.height + (d[6] | (uint32_t(d[7] & 0x0f) << 8));
        mode.hsync_start = mode.width + (d[8] | (uint32_t(d[11] & 0xc0) << 2));
        mode.hsync_end = mode.hsync_start + (d[9] | (uint32_t(d[11] & 0x30) << 4));
        mode.vsync_start = mode.height + ((d[10] >> 4) | (uint32_t(d[11] & 0x0c) << 2));
        mode.vsync_end = mode.vsync_start + ((d[10] & 0x0f) | (uint32_t(d[11] & 3) << 4));
        if (mode.hsync_start >= mode.hsync_end || mode.hsync_end >= mode.htotal ||
            mode.vsync_start >= mode.vsync_end || mode.vsync_end >= mode.vtotal)
            continue;
        mode.flags = ((d[17] & 2) ? PD_DRM_FB_MODE_PHSYNC : 0) |
            ((d[17] & 4) ? PD_DRM_FB_MODE_PVSYNC : 0);
        const uint64_t total = uint64_t(mode.htotal) * mode.vtotal;
        mode.refresh_mhz = (mode.clock_khz * 1000000ULL + total / 2) / total;
        mode.refresh = (mode.refresh_mhz + 500) / 1000;
        timings[count++] = mode;
        if (mode.refresh + 1 >= info.refresh && mode.refresh <= info.refresh + 1) {
            boot = mode;
            boot.preferred = 1;
        }
    }
    if (!boot.clock_khz || (boot.htotal & 1) || !windows.link || !native.ahb || !native.aux)
        return;
    auto *link = static_cast<volatile uint32_t *>(pdos_map_phys(windows.link, kLinkWindowSize, 1));
    if (!link)
        return;
    if (link[0x1c / 4] == linkTotal(boot) && link[0x20 / 4] == linkStart(boot) &&
        native.dpu[kTiming] == 1 &&
        native.dpu[kTiming + 0x0c / 4] == boot.vtotal * (boot.htotal / 2)) {
        for (unsigned i = 0; i < count; ++i) {
            const auto &mode = timings[i];
            bool duplicate = false;
            for (int j = 0; j < native.modeCount; ++j)
                duplicate |= native.modes[j].refresh_mhz == mode.refresh_mhz;
            if (!duplicate && sameStream(boot, mode) && mode.refresh >= 20 && mode.refresh <= 240)
                native.modes[native.modeCount++] = mode;
        }
    }
    if (native.modeCount > 1) {
        native.link = link;
    } else {
        IOLog("PDX1E80100Display: inherited timing DPU=%08x LINK=%08x/%08x\n",
            native.dpu[kTiming + 0x0c / 4], link[0x1c / 4], link[0x20 / 4]);
        pdos_unmap_phys(const_cast<uint32_t *>(link), kLinkWindowSize);
    }
}

struct StreamTiming {
    uint32_t total, start;
    uint32_t vertical[5];
};

static bool readNativeRefresh(const volatile uint32_t *dpu, uint32_t &refresh);

static bool
linkLocked(DisplayAux &aux, unsigned lanes)
{
    uint8_t status[3];
    if (!aux.readDPCD(0x202, status, sizeof(status))) {
        IOLog("PDX1E80100Display: could not read eDP lane status\n");
        return false;
    }
    bool locked = status[2] & 1;
    for (unsigned lane = 0; lane < lanes; ++lane)
        locked &= ((status[lane / 2] >> (4 * (lane % 2))) & 7) == 7;
    if (!locked)
        IOLog("PDX1E80100Display: eDP lane status %02x/%02x/%02x for %u lanes\n",
            status[0], status[1], status[2], lanes);
    return locked;
}

static bool
idleStream(volatile uint32_t *ahb)
{
    auto &status = ahb[0x24 / 4];
    constexpr uint32_t masks = 0x924;
    constexpr uint32_t idle = 1u << 3;
    constexpr uint32_t ack = idle << 1;
    status = (status & masks) | ack;
    native.link[1] = 0x100;
    for (unsigned tick = 0; tick < 75; ++tick) {
        uint32_t value = status;
        if (value & idle) {
            status = (value & masks) | ack;
            return true;
        }
        IOSleep(1);
    }
    return false;
}

static void
programStream(const StreamTiming &timing)
{
    auto *intf = native.dpu + kTiming;
    intf[0] = 0;
    (void)intf[0];
    for (unsigned i = 0; i < sizeof(kVerticalRegisters) / sizeof(kVerticalRegisters[0]); ++i)
        intf[kVerticalRegisters[i] / 4] = timing.vertical[i];
    native.link[0x1c / 4] = timing.total;
    native.link[0x20 / 4] = timing.start;
    __asm__ volatile("dsb oshst" ::: "memory");
    native.link[1] = 0x80;
    (void)native.link[1];
    intf[0] = 1;
    (void)intf[0];
}

static bool
streamRunning(DisplayAux &aux, unsigned lanes, const pd_drm_fb_mode &mode)
{
    uint32_t measured = 0;
    if (!readNativeRefresh(native.dpu, measured) || measured + 2 < mode.refresh ||
        measured > mode.refresh + 2) {
        IOLog("PDX1E80100Display: eDP timing measured %u Hz, expected %u Hz\n",
            measured, mode.refresh);
        return false;
    }
    if (!linkLocked(aux, lanes))
        return false;
    IOLog("PDX1E80100Display: eDP scanout measured %u Hz\n", measured);
    return true;
}

// Keep the trained link and all scanout mappings in place. With the same
// pixel clock and active region, only vertical blanking and the main-stream
// timing attributes change. Verify the sink and the running frame counter
// before reporting success to IOFramebuffer.
static int
switchTiming(int index, volatile uint32_t *ahb, volatile uint32_t *auxRegs)
{
    DisplayAux aux(ahb, auxRegs);
    uint8_t config[3];
    if (!aux.readDPCD(0x100, config, sizeof(config))) {
        IOLog("PDX1E80100Display: could not read the active eDP link configuration\n");
        return -EIO;
    }
    const unsigned lanes = config[1] & 0x1f;
    if ((config[2] & 0x0f) || (lanes != 1 && lanes != 2 && lanes != 4)) {
        IOLog("PDX1E80100Display: unexpected eDP link configuration %02x/%02x/%02x\n",
            config[0], config[1], config[2]);
        return -EIO;
    }
    if (!linkLocked(aux, lanes))
        return -EIO;

    const auto &current = native.modes[native.currentMode];
    const auto &target = native.modes[index];
    auto *intf = native.dpu + kTiming;
    StreamTiming previous = { native.link[0x1c / 4], native.link[0x20 / 4], {} };
    if (intf[0] != 1 || previous.total != linkTotal(current) ||
        previous.start != linkStart(current) ||
        intf[0x0c / 4] != current.vtotal * (current.htotal / 2)) {
        IOLog("PDX1E80100Display: active scanout timing changed before mode switch\n");
        return -EIO;
    }

    StreamTiming next = { linkTotal(target), linkStart(target), {} };
    const int64_t delta = (int64_t(target.vtotal) - current.vtotal) * (current.htotal / 2);
    // An inherited stream can leave the optional active-window bounds unset.
    const bool activeWindow = intf[0x2c / 4] || intf[0x34 / 4];
    for (unsigned i = 0; i < sizeof(kVerticalRegisters) / sizeof(kVerticalRegisters[0]); ++i) {
        const unsigned offset = kVerticalRegisters[i];
        previous.vertical[i] = intf[offset / 4];
        const int64_t value = previous.vertical[i] + (offset >= 0x2c && !activeWindow ? 0 : delta);
        if (value < 0 || value > UINT32_MAX) {
            IOLog("PDX1E80100Display: vertical timing +0x%x value=%08x delta=%lld out of range\n",
                kVerticalRegisters[i], previous.vertical[i], static_cast<long long>(delta));
            return -EIO;
        }
        next.vertical[i] = static_cast<uint32_t>(value);
    }

    if (!idleStream(ahb)) {
        native.link[1] = 0x80;
        (void)native.link[1];
        IOLog("PDX1E80100Display: eDP idle request timed out\n");
        return -EIO;
    }
    programStream(next);
    if (streamRunning(aux, lanes, target))
        return 0;

    (void)idleStream(ahb);
    programStream(previous);
    IOLog("PDX1E80100Display: timing switch failed, previous stream %s\n",
        streamRunning(aux, lanes, current) ? "restored" : "unverified");
    return -EIO;
}

static int
nativeSetMode(int display, int index, pd_drm_fb_info *info)
{
    if (display != 0 || index < 0 || index >= native.modeCount)
        return -EINVAL;
    IOLockLock(native.lock);
    int result = 0;
    if (native.panelOff) {
        result = -EAGAIN;
    } else if (index != native.currentMode) {
        result = switchTiming(index, static_cast<volatile uint32_t *>(native.ahb),
            static_cast<volatile uint32_t *>(native.aux));
        if (!result) {
            native.currentMode = index;
            native.info.refresh = native.modes[index].refresh;
        }
    }
    if (!result)
        *info = native.info;
    IOLockUnlock(native.lock);
    return result;
}

static void
discoverBrightness()
{
    if (!native.ahb || !native.aux)
        return;
    DisplayAux aux(static_cast<volatile uint32_t *>(native.ahb),
        static_cast<volatile uint32_t *>(native.aux));
    uint8_t caps[3], control[4];
    if (!aux.readDPCD(0x700, caps, sizeof(caps)) || !(caps[1] & 1) || !(caps[2] & 2) ||
        !aux.readDPCD(0x721, control, sizeof(control)) || (control[0] & 3) != 2)
        return;
    const unsigned bytes = (caps[2] & 4) ? 2 : 1;
    const unsigned bits = control[3] & 0x1f;
    if (bits == 0)
        return;
    native.brightnessBytes = bytes;
    native.brightnessMax = (1u << (bits < bytes * 8 ? bits : bytes * 8)) - 1;
}

static bool
readBrightness(DisplayAux &aux, uint32_t &level)
{
    uint8_t bytes[2] = {};
    if (!aux.readDPCD(0x722, bytes, native.brightnessBytes))
        return false;
    level = native.brightnessBytes == 2 ? (uint32_t(bytes[0]) << 8) | bytes[1] : bytes[0];
    return level <= native.brightnessMax;
}

static int
nativeGetBrightness(int display, uint32_t *level, uint32_t *minimum, uint32_t *maximum)
{
    if (display != 0 || !native.brightnessMax)
        return -ENOTSUP;
    IOLockLock(native.lock);
    DisplayAux aux(static_cast<volatile uint32_t *>(native.ahb),
        static_cast<volatile uint32_t *>(native.aux));
    const bool read = readBrightness(aux, *level);
    *maximum = native.brightnessMax;
    // the panel is dark near 0
    *minimum = (native.brightnessMax + 19) / 20;
    IOLockUnlock(native.lock);
    return read ? 0 : -EIO;
}

static int
nativeSetBrightness(int display, uint32_t level)
{
    if (display != 0 || !native.brightnessMax)
        return -ENOTSUP;
    if (level > native.brightnessMax)
        return -EINVAL;
    IOLockLock(native.lock);
    DisplayAux aux(static_cast<volatile uint32_t *>(native.ahb),
        static_cast<volatile uint32_t *>(native.aux));
    const uint8_t bytes[] = { static_cast<uint8_t>(level >> (native.brightnessBytes == 2 ? 8 : 0)),
        static_cast<uint8_t>(level) };
    uint32_t actual;
    const bool written = aux.writeDPCD(0x722, bytes, native.brightnessBytes) &&
        readBrightness(aux, actual) && actual == level;
    IOLockUnlock(native.lock);
    return written ? 0 : -EIO;
}

static bool
setPanelEnable(IOService *spmi, bool enable)
{
    const OSSymbol *function = OSSymbol::withCString("PDSetPanelEnable");
    if (!function)
        return false;
    const IOReturn result = spmi->callPlatformFunction(function, false,
        enable ? spmi : nullptr, nullptr, nullptr, nullptr);
    function->release();
    return result == kIOReturnSuccess;
}

static bool
setStreamClock(volatile uint32_t &gate, bool enable)
{
    constexpr uint32_t halt = 1u << 31;
    const uint32_t control = gate;
    if (control & ~(halt | 1u))
        return false;
    gate = (control & ~1u) | static_cast<uint32_t>(enable);
    for (unsigned retry = 0; retry < 100; ++retry) {
        const uint32_t state = gate;
        if (state == (enable ? 1u : halt))
            return true;
        IODelay(10);
    }
    IOLog("PDX1E80100Display: DPTX3 clock transition timed out state=%08x\n", gate);
    return false;
}

static bool
resolvePanelPhy()
{
    auto *phy = copyPhandleNode(native.phyHandle);
    auto *reg = phy ? OSDynamicCast(OSData, phy->getProperty("reg")) : nullptr;
    auto *compat = phy ? OSDynamicCast(OSData, phy->getProperty("compatible")) : nullptr;
    constexpr char name[] = "qcom,x1e80100-dp-phy";
    uint64_t windows[8] = {};
    if (compat && compat->getLength() >= sizeof(name) &&
        memcmp(compat->getBytesNoCopy(), name, sizeof(name)) == 0 &&
        reg && reg->getLength() >= sizeof(windows))
        memcpy(windows, reg->getBytesNoCopy(), sizeof(windows));
    OSSafeReleaseNULL(phy);
    if (!windows[0] || !windows[2] || !windows[4] || !windows[6] ||
        windows[1] < 0x19c || windows[3] < 0x88 || windows[5] < 0x88 || windows[7] < 0x1c8)
        return false;
    // The PLL ready read is in the same mapped page as the common window.
    if ((windows[6] & 0xfff) != 0)
        return false;
    native.phyPhysical = windows[0];
    native.pllPhysical = windows[6];
    native.txPhysical[0] = windows[2];
    native.txPhysical[1] = windows[4];
    return true;
}

struct RegisterWrite {
    uint16_t offset;
    uint8_t value;
};

template <size_t Count>
static void
writePhyRegisters(volatile uint32_t *registers, const RegisterWrite (&values)[Count])
{
    for (const auto &entry : values)
        registers[entry.offset / 4] = entry.value;
    (void)registers[values[Count - 1].offset / 4];
}

static bool
waitPhyStatus(volatile uint32_t &reg, uint32_t mask)
{
    for (unsigned retry = 0; retry < 40; ++retry) {
        if ((reg & mask) == mask)
            return true;
        IODelay(500);
    }
    IOLog("PDX1E80100Display: PHY readiness timeout status=%08x mask=%08x\n", reg, mask);
    return false;
}

// These settings and polls come from the two matching HBR2 DPMS traces.
// The dedicated reference clock must be running before this sequence.
static bool
initializePanelPhy(volatile uint32_t *phy, volatile uint32_t *pll,
    volatile uint32_t *tx0, volatile uint32_t *tx1, bool auxOnly)
{
    constexpr RegisterWrite auxSetup[] = {
        { 0x1c, 0x7d }, { 0x20, 0xfc }, { 0x24, 0x00 }, { 0x28, 0x13 },
        { 0x2c, 0x24 }, { 0x30, 0x00 }, { 0x34, 0x0a }, { 0x38, 0x26 },
        { 0x3c, 0x0a }, { 0x40, 0x03 }, { 0x44, 0x37 }, { 0x48, 0x03 },
        { 0x4c, 0x02 }, { 0x50, 0x02 }, { 0x54, 0x00 }, { 0x58, 0x1f },
    };
    constexpr RegisterWrite pllHBR2[] = {
        { 0xc0, 0x01 }, { 0xc4, 0x00 }, { 0xcc, 0x36 }, { 0xd0, 0x01 },
        { 0x60, 0x18 }, { 0x64, 0x02 }, { 0x17c, 0x01 }, { 0x110, 0x0b },
        { 0xe4, 0x02 }, { 0xe0, 0x0c }, { 0xe8, 0x06 }, { 0x164, 0x30 },
        { 0x3c, 0x01 }, { 0xf4, 0x07 }, { 0x120, 0x08 }, { 0x78, 0x36 },
        { 0x74, 0x16 }, { 0x70, 0x06 }, { 0x88, 0x46 }, { 0x90, 0x00 },
        { 0x94, 0x00 }, { 0x98, 0x05 }, { 0x174, 0x12 }, { 0xa0, 0x3f },
        { 0xa4, 0x00 }, { 0x140, 0x00 }, { 0x80, 0x0f }, { 0x84, 0x0e },
        { 0xbc, 0x0a }, { 0x7c, 0x14 }, { 0x13c, 0x00 }, { 0xdc, 0x1f },
        { 0x170, 0x0f }, { 0xa8, 0xa0 }, { 0xac, 0x03 }, { 0x58, 0x97 },
        { 0x5c, 0x10 },
    };
    constexpr RegisterWrite txSetup[] = {
        { 0x54, 0x03 }, { 0x00, 0x0f }, { 0x1c, 0x03 }, { 0x78, 0x01 },
        { 0x28, 0x04 },
    };
    constexpr RegisterWrite txAfterPLL[] = {
        { 0x58, 0x1f }, { 0x58, 0x04 }, { 0x5c, 0x00 }, { 0x18, 0x10 },
        { 0x44, 0x11 }, { 0x48, 0x11 }, { 0x04, 0x10 }, { 0x14, 0x1f },
        { 0x58, 0x04 }, { 0x54, 0x03 },
    };
    if (auxOnly) {
        auto *ahb = static_cast<volatile uint32_t *>(native.ahb);
        ahb[0x14 / 4] = 5;
        (void)ahb[0x14 / 4];
        IOSleep(1);
        ahb[0x14 / 4] = 0;
        (void)ahb[0x14 / 4];
        phy[0x1c / 4] = 0x65;
        pll[0xdc / 4] = 0x1f;
        phy[0x1c / 4] = 2;
        (void)phy[0x1c / 4];
        IOSleep(24);
        writePhyRegisters(phy, auxSetup);
        return true;
    }

    phy[0x1c / 4] = 0x7d;
    phy[0x20 / 4] = 0xfc;
    volatile uint32_t *transmitters[] = { tx0, tx1 };
    for (auto *tx : transmitters) {
        tx[0x84 / 4] = 0x91;
        tx[0x64 / 4] = 0;
    }
    writePhyRegisters(pll, pllHBR2);
    phy[0x7c / 4] = 5;
    phy[0xa0 / 4] = 5;
    writePhyRegisters(tx0, txSetup);
    writePhyRegisters(tx1, txSetup);
    phy[0x74 / 4] = native.phyDivider;
    phy[0x10 / 4] = 1;
    phy[0x10 / 4] = 5;
    phy[0x10 / 4] = 1;
    phy[0x10 / 4] = 9;
    pll[0x118 / 4] = 0x20;
    if (!waitPhyStatus(pll[0x1f8 / 4], 1))
        return false;
    phy[0x10 / 4] = 0x19;
    writePhyRegisters(tx0, txAfterPLL);
    writePhyRegisters(tx1, txAfterPLL);
    phy[0x14 / 4] = 0xf;
    phy[0x10 / 4] = 0x18;
    IOSleep(1);
    phy[0x10 / 4] = 0x19;
    return waitPhyStatus(phy[0xe0 / 4], 7);
}

static bool
restartPanelPhy(bool auxOnly)
{
    const uint64_t physical[] = { native.phyPhysical, native.pllPhysical,
        native.txPhysical[0], native.txPhysical[1] };
    constexpr size_t size[] = { 0xe4, 0x1fc, 0x88, 0x88 };
    void *maps[4] = {};
    bool mapped = true;
    for (unsigned i = 0; i < 4; ++i) {
        maps[i] = pdos_map_phys(physical[i], size[i], 1);
        mapped &= maps[i] != nullptr;
    }
    const bool ready = mapped && initializePanelPhy(
        static_cast<volatile uint32_t *>(maps[0]), static_cast<volatile uint32_t *>(maps[1]),
        static_cast<volatile uint32_t *>(maps[2]), static_cast<volatile uint32_t *>(maps[3]), auxOnly);
    for (unsigned i = 0; i < 4; ++i) {
        if (maps[i])
            pdos_unmap_phys(maps[i], size[i]);
    }
    return ready;
}

static bool
selectTrainingPattern(uint32_t pattern, uint32_t ready)
{
    native.link[1] = 0;
    native.link[1] = pattern;
    for (unsigned retry = 0; retry < 25; ++retry) {
        if (native.link[0x40 / 4] & ready)
            return true;
        IODelay(20);
    }
    IOLog("PDX1E80100Display: source training pattern %x did not become ready\n", pattern);
    return false;
}

// HBR2 TX level combinations observed during the Yoga DPMS cycle.
static bool
setTrainingLevel(DisplayAux &aux, volatile uint32_t *tx0, volatile uint32_t *tx1, uint8_t request)
{
    constexpr struct { uint8_t request, drive, emphasis, setting; } levels[] = {
        { 0, 0x0c, 0x0b, 0x00 },
        { 1, 0x0b, 0x10, 0x01 },
        { 5, 0x15, 0x19, 0x09 },
    };
    for (const auto &level : levels) {
        if (level.request != request)
            continue;
        volatile uint32_t *transmitters[] = { tx0, tx1 };
        for (auto *tx : transmitters) {
            tx[0x84 / 4] = 0x91;
            tx[0x14 / 4] = level.emphasis;
            tx[0x04 / 4] = level.drive;
            (void)tx[0x04 / 4];
        }
        const uint8_t lanes[] = { level.setting, level.setting, level.setting, level.setting };
        return aux.writeDPCD(0x103, lanes, sizeof(lanes));
    }
    IOLog("PDX1E80100Display: sink requested unsupported TX level %02x\n", request);
    return false;
}

static bool
trainPhase(DisplayAux &aux, volatile uint32_t *tx0, volatile uint32_t *tx1, bool equalize)
{
    for (unsigned retry = 0; retry < 5; ++retry) {
        IOSleep(equalize ? 10 : 2);
        uint8_t state[6];
        if (!aux.readDPCD(0x202, state, sizeof(state)))
            return false;
        const uint8_t mask = equalize ? 0x77 : 0x11;
        if ((state[0] & mask) == mask && (state[1] & mask) == mask &&
            (!equalize || (state[2] & 1)))
            return true;
        const uint8_t request = state[4] & 0xf;
        if (state[4] != (request | request << 4) || state[5] != state[4] ||
            !setTrainingLevel(aux, tx0, tx1, request))
            return false;
    }
    IOLog("PDX1E80100Display: panel %s did not converge\n",
        equalize ? "channel equalization" : "clock recovery");
    return false;
}

static bool
trainPanelLink(DisplayAux &aux)
{
    void *first = pdos_map_phys(native.txPhysical[0], 0x88, 1);
    void *second = pdos_map_phys(native.txPhysical[1], 0x88, 1);
    auto *tx0 = static_cast<volatile uint32_t *>(first);
    auto *tx1 = static_cast<volatile uint32_t *>(second);
    // Keep the host PHY and clocks powered, but restart the link and
    // negotiate the TX drive levels again with the restarted receiver.
    const uint32_t control = native.linkControl & ~0x01800003u;
    native.link[0] = control;
    native.link[0] = control | 2;
    (void)native.link[0];
    native.link[0] = control;
    native.link[0] = control | 1;
    constexpr uint8_t clockRecovery = 0x21;
    constexpr uint8_t equalization = 0x23;
    constexpr uint8_t normal = 0;
    const bool ready = tx0 && tx1 &&
        aux.writeDPCD(0x101, native.linkConfig + 1, 1) &&
        aux.writeDPCD(0x100, native.linkConfig, 1) &&
        aux.writeDPCD(0x107, native.linkCoding, sizeof(native.linkCoding)) &&
        aux.writeDPCD(0x10a, &native.sinkEDPConfig, 1) &&
        selectTrainingPattern(1, 0x08) && aux.writeDPCD(0x102, &clockRecovery, 1) &&
        setTrainingLevel(aux, tx0, tx1, 0) && trainPhase(aux, tx0, tx1, false) &&
        selectTrainingPattern(4, 0x20) && aux.writeDPCD(0x102, &equalization, 1) &&
        trainPhase(aux, tx0, tx1, true);
    native.link[1] = 0;
    const bool stopped = aux.writeDPCD(0x102, &normal, 1);
    if (second)
        pdos_unmap_phys(second, 0x88);
    if (first)
        pdos_unmap_phys(first, 0x88);
    if (ready && stopped)
        native.link[0] = native.linkControl;
    return ready && stopped;
}

static bool
setPanelReferenceClock(bool enable)
{
    constexpr size_t gateOffset = 0x15130;
    auto *node = IORegistryEntry::fromPath("/soc@0/clock-controller@1fc0000", gIODTPlane);
    auto *compat = node ? OSDynamicCast(OSData, node->getProperty("compatible")) : nullptr;
    auto *reg = node ? OSDynamicCast(OSData, node->getProperty("reg")) : nullptr;
    constexpr char name[] = "qcom,x1e80100-tcsr";
    uint64_t window[2] = {};
    if (compat && compat->getLength() >= sizeof(name) &&
        !memcmp(compat->getBytesNoCopy(), name, sizeof(name)) &&
        reg && reg->getLength() >= sizeof(window))
        memcpy(window, reg->getBytesNoCopy(), sizeof(window));
    OSSafeReleaseNULL(node);
    if (window[0] != 0x01fc0000 || window[1] < gateOffset + sizeof(uint32_t))
        return false;
    void *mapping = pdos_map_phys(window[0] + gateOffset, sizeof(uint32_t), 1);
    if (!mapping)
        return false;
    auto &gate = *static_cast<volatile uint32_t *>(mapping);
    const uint32_t before = gate;
    if (before <= 1)
        gate = enable ? 1 : 0;
    const uint32_t after = gate;
    pdos_unmap_phys(mapping, sizeof(uint32_t));
    return before <= 1 && after == (enable ? 1u : 0u);
}

static bool
setPanelRail(volatile uint32_t *gpio, bool enabled)
{
    const uint32_t level = enabled == native.railActiveHigh ? 2 : 0;
    gpio[1] = (gpio[1] & ~2u) | level;
    return (gpio[1] & 2) == level;
}

static bool
wakePanel(DisplayAux &aux, volatile uint32_t *gpio, volatile uint32_t *gates, IOService *spmi)
{
    if (!setStreamClock(gates[0], false) || !setStreamClock(gates[2], false) ||
        !setStreamClock(gates[1], false) || !setPanelReferenceClock(true) ||
        !restartPanelPhy(true)) {
        IOLog("PDX1E80100Display: could not restore PHY AUX setup\n");
        return false;
    }
    if (!setPanelRail(gpio, true)) {
        IOLog("PDX1E80100Display: panel rail did not turn on\n");
        return false;
    }
    IOSleep(250);
    constexpr uint8_t d0 = 1;
    bool ready = false;
    for (unsigned retry = 0; retry < 12 && !ready; ++retry) {
        uint8_t state = 0;
        const bool wrote = aux.writeDPCD(0x600, &d0, 1);
        const bool read = wrote && aux.readDPCD(0x600, &state, 1);
        ready = read && (state & 7) == d0;
        if (!ready)
            IOSleep(25);
    }
    if (!ready) {
        IOLog("PDX1E80100Display: panel AUX did not return after PHY reset\n");
        return false;
    }
    // The panel loses its PWM bit count when its supply is cut.
    // Keep the other control bits, and use the range the sink advertises.
    uint8_t pwm[3];
    constexpr uint8_t bitCountMask = 0x1f;
    if (aux.readDPCD(0x724, pwm, sizeof(pwm)) &&
        native.pwmBitsBeforeOff >= (pwm[1] & bitCountMask) &&
        native.pwmBitsBeforeOff <= (pwm[2] & bitCountMask)) {
        const uint8_t value = (pwm[0] & ~bitCountMask) | native.pwmBitsBeforeOff;
        if (!aux.writeDPCD(0x724, &value, 1))
            IOLog("PDX1E80100Display: could not restore the PWM bit count\n");
    }
    if (!restartPanelPhy(false)) {
        IOLog("PDX1E80100Display: could not restart the HBR2 PHY PLL\n");
        return false;
    }
    if (!setStreamClock(gates[1], true) || !setStreamClock(gates[2], true) ||
        !trainPanelLink(aux)) {
        IOLog("PDX1E80100Display: panel link retraining failed\n");
        return false;
    }
    if (!setStreamClock(gates[0], true))
        return false;
    for (unsigned i = 0; i < sizeof(kStreamRegisters) / sizeof(kStreamRegisters[0]); ++i)
        native.link[kStreamRegisters[i] / 4] = native.streamRegisters[i];
    auto *ahb = static_cast<volatile uint32_t *>(native.ahb);
    constexpr uint32_t videoReady = 1;
    constexpr uint32_t videoAck = 2;
    constexpr uint32_t interruptMasks = 0x924;
    ahb[0x24 / 4] = (ahb[0x24 / 4] & interruptMasks) | videoAck;
    native.link[1] = 0x80;
    (void)native.link[1];
    for (unsigned retry = 0; retry < 50 && !(ahb[0x24 / 4] & videoReady); ++retry)
        IOSleep(1);
    const uint32_t videoStatus = ahb[0x24 / 4];
    if (videoStatus & videoReady)
        ahb[0x24 / 4] = (videoStatus & interruptMasks) | videoAck;
    else
        IOLog("PDX1E80100Display: source did not acknowledge video after wake\n");
    // Restore valid frames before exposing the resumed stream to the panel.
    auto *intf = native.dpu + kTiming;
    intf[0] = 1;
    (void)intf[0];
    IOSleep(125);
    if (!commitScanout(native.dpu, native.scanoutBeforeOff) ||
        !streamRunning(aux, 4, native.modes[native.currentMode]) || !setPanelEnable(spmi, true)) {
        intf[0] = 0;
        (void)intf[0];
        native.link[1] = 0;
        native.link[0] &= ~1u;
        (void)native.link[0];
        return false;
    }
    uint8_t mode = 0;
    const bool readMode = aux.readDPCD(0x721, &mode, 1);
    mode = (mode & ~3u) | 2;
    const uint8_t brightness[] = { static_cast<uint8_t>(native.brightnessBeforeOff >> 8),
        static_cast<uint8_t>(native.brightnessBeforeOff) };
    uint32_t actual;
    if (!readMode || !aux.writeDPCD(0x721, &mode, 1) ||
        !aux.writeDPCD(0x722, brightness, sizeof(brightness)) ||
        !readBrightness(aux, actual) || actual != native.brightnessBeforeOff)
        IOLog("PDX1E80100Display: could not restore panel brightness on wake\n");
    return true;
}

static int
setPanelPowerLocked(volatile uint32_t *gpio, volatile uint32_t *gates, IOService *spmi, bool enabled)
{
    DisplayAux aux(static_cast<volatile uint32_t *>(native.ahb),
        static_cast<volatile uint32_t *>(native.aux));
    if (enabled) {
        if (!wakePanel(aux, gpio, gates, spmi)) {
            IOLog("PDX1E80100Display: panel wake did not complete\n");
            return -EIO;
        }
        native.panelOff = false;
        IOLog("PDX1E80100Display: panel enable and scanout restored\n");
        return 0;
    }

    for (unsigned i = 0; i < 3; ++i) {
        if (gates[i] != 1) {
            IOLog("PDX1E80100Display: unexpected DPTX3 clock %u state=%08x\n", i, gates[i]);
            return -ENOTSUP;
        }
    }
    if (!setPanelReferenceClock(true))
        return -ENOTSUP;
    uint8_t pwm;
    if (!aux.readDPCD(0x724, &pwm, 1))
        return -EIO;
    native.pwmBitsBeforeOff = pwm & 0x1f;
    uint8_t caps[3];
    if (!aux.readDPCD(0, caps, sizeof(caps)) || !(caps[2] & 0x40) ||
        !aux.readDPCD(0x100, native.linkConfig, sizeof(native.linkConfig)) ||
        native.linkConfig[0] != 0x14 || (native.linkConfig[1] & 0x1f) != 4 ||
        !aux.readDPCD(0x107, native.linkCoding, sizeof(native.linkCoding)) ||
        !aux.readDPCD(0x10a, &native.sinkEDPConfig, 1) ||
        !readBrightness(aux, native.brightnessBeforeOff) || !linkLocked(aux, 4)) {
        IOLog("PDX1E80100Display: could not snapshot the active HBR2 link before power off\n");
        return -EIO;
    }
    native.linkControl = native.link[0];
    auto *phy = static_cast<volatile uint32_t *>(pdos_map_phys(native.phyPhysical, 0x78, 1));
    if (!phy)
        return -EIO;
    native.phyDivider = phy[0x74 / 4];
    pdos_unmap_phys(const_cast<uint32_t *>(phy), 0x78);
    for (unsigned i = 0; i < sizeof(kStreamRegisters) / sizeof(kStreamRegisters[0]); ++i) {
        native.streamRegisters[i] = native.link[kStreamRegisters[i] / 4];
        // The firmware sets MISC1 bit 6, so the sink reads the pixel format from a VSC packet.
        // After a rail cycle the sink then decodes the stream wrongly. With the bit clear the sink
        // uses the stream attributes, and the receiver CRC matches the value before power off.
        if (kStreamRegisters[i] == 0x2c)
            native.streamRegisters[i] &= ~0x4000u;
    }
    native.scanoutBeforeOff = native.dpu[kSourceLeft / 4];
    if (native.scanoutBeforeOff != native.dpu[kSourceRight / 4])
        return -EIO;
    if (!setPanelEnable(spmi, false)) {
        IOLog("PDX1E80100Display: could not deassert panel enable\n");
        return -EIO;
    }

    if (!idleStream(static_cast<volatile uint32_t *>(native.ahb))) {
        native.link[1] = 0x80;
        (void)native.link[1];
        (void)setPanelEnable(spmi, true);
        return -EIO;
    }
    auto *intf = native.dpu + kTiming;
    intf[0] = 0;
    (void)intf[0];
    native.link[0] &= ~1u;
    (void)native.link[0];
    if (!setStreamClock(gates[0], false) || !setStreamClock(gates[2], false) ||
        !setStreamClock(gates[1], false)) {
        (void)setStreamClock(gates[1], true);
        (void)setStreamClock(gates[2], true);
        (void)setStreamClock(gates[0], true);
        native.link[0] = native.linkControl;
        native.link[1] = 0x80;
        intf[0] = 1;
        (void)setPanelEnable(spmi, true);
        return -EIO;
    }
    IOSleep(150);
    native.panelOff = true;
    if (!setPanelReferenceClock(false)) {
        IOLog("PDX1E80100Display: eDP reference clock did not stop\n");
        if (wakePanel(aux, gpio, gates, spmi))
            native.panelOff = false;
        return -EIO;
    }
    if (!setPanelRail(gpio, false)) {
        if (wakePanel(aux, gpio, gates, spmi))
            native.panelOff = false;
        return -EIO;
    }
    return 0;
}

static int
nativeSetPower(int display, int enabled)
{
    if (display != 0 || !native.link || native.brightnessBytes != 2 ||
        !native.railOutput || !native.streamClockGates || !native.txPhysical[0])
        return -ENOTSUP;
    IOLockLock(native.lock);
    int result = 0;
    if (native.panelOff == (enabled != 0)) {
        auto *match = IOService::serviceMatching("PDQcomSPMI");
        auto *spmi = match ? IOService::copyMatchingService(match) : nullptr;
        OSSafeReleaseNULL(match);
        void *mapping = pdos_map_phys(native.railOutput, 8, 1);
        void *clockMapping = pdos_map_phys(native.streamClockGates, 12, 1);
        auto *gpio = static_cast<volatile uint32_t *>(mapping);
        auto *gates = static_cast<volatile uint32_t *>(clockMapping);
        // The firmware pin must already be an enabled GPIO output.
        const uint32_t control = gpio ? gpio[0] : 0;
        const bool railEnabled = gpio && ((gpio[1] & 2) != 0) == native.railActiveHigh;
        // Power off cuts the rail, so only an active panel must have it on.
        if (spmi && gpio && gates && (railEnabled || native.panelOff) && (control & 0x23c) == 0x200) {
            result = setPanelPowerLocked(gpio, gates, spmi, enabled != 0);
        } else {
            IOLog("PDX1E80100Display: power prerequisites SPMI=%u rail-enabled=%u GPIO-control=%08x\n",
                spmi != nullptr, railEnabled, control);
            result = -ENOTSUP;
        }
        if (mapping)
            pdos_unmap_phys(mapping, 8);
        if (clockMapping)
            pdos_unmap_phys(clockMapping, 12);
        OSSafeReleaseNULL(spmi);
    }
    IOLockUnlock(native.lock);
    return result;
}

// The GPU renders into the flip pair through its own SMMU. Both buffers are
// contiguous and below the 36-bit limit of the GPU.
static int
nativeExport(int display, int index, int *fd)
{
    if (display != 0 || index < 0 || index >= 2)
        return -EINVAL;
    const int result = pd_msm_scanout_export(index, native.physical[index],
        native.layout.allocBytes, fd);
    if (!result) {
        IOLockLock(native.lock);
        native.exported[index] = true;
        IOLockUnlock(native.lock);
    }
    return result;
}

static pd_drm_fb_ops nativeOps = {
    .setup = [](pd_drm_fb_info *info) { return nativeOnScreen(0, info); },
    .display_count = [] { return 1; },
    .on_screen = nativeOnScreen,
    .mode_count = [](int display) { return display == 0 ? native.modeCount : 0; },
    .get_mode = nativeMode,
    .set_mode = nativeSetMode,
    .release = [] { (void)nativeRestore(0); },
    .buffer = [](int display, int index, uint64_t *phys) {
        if (display != 0 || index < 0 || index >= 2)
            return -EINVAL;
        *phys = native.physical[index];
        return 0;
    },
    .flip = nativeFlip,
    .export_fd = nativeExport,
    .restore_console = nativeRestore,
    .connector = nativeConnector,
    .edid = [](int display, void *data, uint32_t size) {
        if (display != 0)
            return -ENODEV;
        if (native.edidLength > size)
            return -ENOSPC;
        memcpy(data, native.edid, native.edidLength);
        return static_cast<int>(native.edidLength);
    },
    .get_brightness = nativeGetBrightness,
    .set_brightness = nativeSetBrightness,
    .set_power = nativeSetPower,
};

static bool
readNativeRefresh(const volatile uint32_t *dpu, uint32_t &refresh)
{
    const uint32_t initialFrame = dpu[kFrame / 4];
    uint32_t firstFrame = initialFrame;
    for (unsigned tick = 0; tick < 50 && firstFrame == initialFrame; ++tick) {
        IOSleep(1);
        firstFrame = dpu[kFrame / 4];
    }
    if (firstFrame == initialFrame)
        return false;

    const uint64_t start = mach_absolute_time();
    uint32_t frames = 0;
    for (unsigned tick = 0; tick < 600 && frames < 12; ++tick) {
        IOSleep(1);
        frames = dpu[kFrame / 4] - firstFrame;
    }
    uint64_t elapsed;
    absolutetime_to_nanoseconds(mach_absolute_time() - start, &elapsed);
    if (frames < 12 || elapsed == 0)
        return false;
    refresh = (frames * 1000000000ULL + elapsed / 2) / elapsed;
    return refresh >= 20 && refresh <= 240;
}

static bool
publishNative(IOService *service, IOService *provider, volatile uint32_t *dpu, pd_drm_fb_info info)
{
    // Both scanout buffers have fixed lifetime once exported to userspace.
    // Prepare them and verify the firmware state before publishing a framebuffer.
    pd_drm_fb_connector connector = {};
    PanelWindows windows = {};
    if (pd_drm_fb || !scanoutLayout(info, native.layout) || !inheritedSplit(dpu, info) ||
        !discoverConnector(provider, connector, windows) || !readNativeRefresh(dpu, info.refresh))
        return false;
    pdos_xnu_init();
    void *smmu = pdos_map_phys(0x15000000, 0x100000, 1);
    native.smmu = static_cast<volatile uint32_t *>(smmu);
    if (smmu && inheritedBank(native.smmu)) {
        native.lock = IOLockAlloc();
        native.tables = static_cast<uint64_t *>(pdos_malloc_contig(native.layout.tableBytes, kPage,
            (1ULL << 36) - 1, &native.tablePA));
        for (unsigned i = 0; i < 2; ++i)
            native.pixels[i] = pdos_malloc_contig(native.layout.allocBytes, kGPUPage,
                (1ULL << 36) - 1, &native.physical[i]);
        if (native.lock && native.tables && native.pixels[0] && native.pixels[1]) {
            bzero(native.tables, native.layout.tableBytes);
            size_t next = 1;
            if (mapScanoutFrame(native.tables, native.tablePA, native.layout, next,
                    static_cast<uint32_t>(info.phys), info.phys) &&
                mapScanoutFrame(native.tables, native.tablePA, native.layout, next,
                    native.layout.iova[0], native.physical[0]) &&
                mapScanoutFrame(native.tables, native.tablePA, native.layout, next,
                    native.layout.iova[1], native.physical[1])) {
                pdos_dma_sync_phys(native.tablePA, native.layout.tableBytes);
                native.dpu = dpu;
                native.info = info;
                native.service = service;
                identifyPanel(windows, native.edid, native.edidLength);
                discoverModes(info, windows);
                discoverBrightness();
                if (native.link && native.brightnessBytes == 2) {
                    resolvePanelRail();
                    resolveStreamClockGates();
                    if (!resolvePanelPhy())
                        IOLog("PDX1E80100Display: eDP PHY unavailable\n");
                }
                if (!native.link && !native.brightnessMax) {
                    if (native.aux)
                        pdos_unmap_phys(native.aux, 0xc0);
                    if (native.ahb)
                        pdos_unmap_phys(native.ahb, 0x30);
                    native.aux = native.ahb = nullptr;
                }
                connector.edid = native.edidLength != 0;
                native.connector = connector;
                pd_drm_fb = &nativeOps;
                return true;
            }
        }
    }
    for (void *pixels : native.pixels) {
        if (pixels)
            pdos_free_contig(pixels, native.layout.allocBytes);
    }
    if (native.tables)
        pdos_free_contig(native.tables, native.layout.tableBytes);
    if (native.lock)
        IOLockFree(native.lock);
    if (smmu)
        pdos_unmap_phys(smmu, 0x100000);
    native = {};
    return false;
}

bool
PDX1E80100Display::start(IOService *provider)
{
    if (!IOService::start(provider))
        return false;

    pd_drm_fb_info info = {};
    uint32_t depth = 0;
    if (pd_msm_bootfb(&info.phys, &info.width, &info.height, &info.pitch, &depth) != 0 || depth != 32)
        return false;

    // This is the X1E80100 DPU window from the board device tree.
    constexpr IOPhysicalAddress dpuBase = 0x0ae01000;
    constexpr IOPhysicalLength dpuSize = 0x46000;
    IODeviceMemory *memory = IODeviceMemory::withRange(dpuBase, dpuSize);
    if (!memory)
        return false;
    IOMemoryMap *mapping = memory->map(kIOMapInhibitCache);
    memory->release();
    if (!mapping)
        return false;

    auto *dpu = reinterpret_cast<volatile uint32_t *>(mapping->getVirtualAddress());
    if (dpu[0] != 0x90020000 || !publishNative(this, provider, dpu, info)) {
        mapping->release();
        IOLog("PDX1E80100Display: inherited panel scanout unsupported\n");
        return false;
    }

    // Keep the register mapping for the lifetime of the exported buffers.
    registerService();
    return true;
}
