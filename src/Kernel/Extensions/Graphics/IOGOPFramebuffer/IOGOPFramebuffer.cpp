#include "IOGOPFramebuffer.h"

#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/graphics/PDDisplayModes.h>

#include <miscfs/devfs/devfs.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/uio.h>

#define kDisplayModeID 1
#define kScaledModeID  2
#define kDepth         0
// write-combined everywhere: uncached is slow on x86, and on arm64 it is Device memory, where the unaligned
// accesses and DC ZVA of an optimised memmove fault (SIGBUS in neuswc's copy on the X Elite), Normal
// non-cacheable takes them
#define kIOGOPFBMapCacheMode kIOMapWriteCombineCache
#define kIOGOPFBCacheMode    kIOWriteCombineCache
// where IOMemoryDescriptor keeps a descriptor's own cache mode (kIOMemoryBufferCacheShift, not in the kext headers)
#define kIOGOPFBDescriptorCacheShift 28

extern "C" int switch_to_video_console(void);
extern "C" void vc_progress_set(boolean_t enable, uint32_t vc_delay);
extern "C" int devfs_is_ready(void);
extern "C" void vc_panic_console_set(vm_offset_t base, uint32_t width, uint32_t height,
    uint32_t rowbytes, uint32_t depth);
extern "C" boolean_t PE_parse_boot_argn(const char *arg_string, void *arg_ptr, int max_arg);

#define super IOFramebuffer
OSDefineMetaClassAndStructors(IOGOPFramebuffer, IOFramebuffer);

static void *gFb0Node;
static int gFb0Major = -1;
static uint8_t *gFb0Base;
static IODeviceMemory *gFb0Memory;
static IOMemoryMap *gFb0Map;
static size_t gFb0Size;
static thread_call_t gFb0RetryCall;
static IONotifier *gFb0BSDNotifier;
static unsigned gFb0RetryCount;
static bool gIOGOPDebug;
static bool gIOGOPDebugChecked;

static void fb0_publish_retry(thread_call_param_t, thread_call_param_t);
static bool fb0_iobsd_published(void *, void *, IOService *, IONotifier *);

static bool
gop_debug_enabled()
{
    if (!gIOGOPDebugChecked) {
        PE_parse_boot_argn("gop_debug", &gIOGOPDebug, sizeof(gIOGOPDebug));
        gIOGOPDebugChecked = true;
    }
    return gIOGOPDebug;
}

#define DEBUG(x, ...) do {                                      \
    if (gop_debug_enabled())                                    \
        kprintf("IOGOPFramebuffer: " x, ##__VA_ARGS__);         \
} while (0)

static void
fb0_schedule_retry()
{
    AbsoluteTime deadline;

    if (gFb0Node || !gFb0Base || !gFb0Size || gFb0RetryCount >= 30) {
        return;
    }

    if (!gFb0RetryCall) {
        gFb0RetryCall = thread_call_allocate(fb0_publish_retry, NULL);
        if (!gFb0RetryCall) {
            DEBUG("failed to allocate /dev/fb0 retry call\n");
            return;
        }
    }

    gFb0RetryCount++;
    clock_interval_to_deadline(1, kSecondScale, &deadline);
    thread_call_enter_delayed(gFb0RetryCall, deadline);
}

static int
fb0_open(dev_t, int, int, struct proc *)
{
    return gFb0Base ? 0 : ENXIO;
}

static int
fb0_close(dev_t, int, int, struct proc *)
{
    return 0;
}

static int
fb0_write(dev_t, struct uio *uio, int)
{
    off_t offset;
    user_ssize_t resid;
    size_t count;

    if (!gFb0Base || !gFb0Size) {
        return ENXIO;
    }

    offset = uio_offset(uio);
    if (offset < 0 || (uint64_t)offset >= gFb0Size) {
        return ENOSPC;
    }

    resid = uio_resid(uio);
    if (resid <= 0) {
        return 0;
    }

    count = gFb0Size - (size_t)offset;
    if ((uint64_t)resid < count) {
        count = (size_t)resid;
    }

    return uiomove((const char *)(gFb0Base + offset), (int)count, uio);
}

static struct cdevsw fb0_cdevsw =
{
    /* d_open     */ fb0_open,
    /* d_close    */ fb0_close,
    /* d_read     */ eno_rdwrt,
    /* d_write    */ fb0_write,
    /* d_ioctl    */ eno_ioctl,
    /* d_stop     */ eno_stop,
    /* d_reset    */ eno_reset,
    /* d_ttys     */ 0,
    /* d_select   */ eno_select,
    /* d_mmap     */ eno_mmap,
    /* d_strategy */ eno_strat,
    /* d_getc     */ eno_getc,
    /* d_putc     */ eno_putc,
    /* d_type     */ 0
};

static void
fb0_publish(uint8_t *physicalBase, size_t size)
{
    if (!physicalBase || !size) {
        return;
    }

    gFb0Size = size;

    if (!gFb0Map) {
        gFb0Memory = IODeviceMemory::withRange((IOPhysicalAddress)(uintptr_t)physicalBase,
                                               (IOPhysicalLength)size);
        if (!gFb0Memory) {
            DEBUG("failed to create /dev/fb0 memory descriptor for %p size=%lu\n",
                  physicalBase, (unsigned long)size);
            return;
        }

        gFb0Map = gFb0Memory->map(kIOMapAnywhere | kIOGOPFBMapCacheMode);
        if (!gFb0Map) {
            DEBUG("failed to map /dev/fb0 physical range %p size=%lu\n",
                  physicalBase, (unsigned long)size);
            gFb0Memory->release();
            gFb0Memory = 0;
            return;
        }

        gFb0Base = (uint8_t *)(uintptr_t)gFb0Map->getAddress();
        DEBUG("mapped /dev/fb0 phys=%p virt=%p size=%lu\n",
              physicalBase, gFb0Base, (unsigned long)size);
    }

    if (gFb0Node) {
        return;
    }

    if (gFb0Major < 0) {
        gFb0Major = cdevsw_add(-1, &fb0_cdevsw);
        if (gFb0Major < 0) {
            DEBUG("cdevsw_add for /dev/fb0 failed\n");
            return;
        }
    }

    if (!devfs_is_ready()) {
        if (!gFb0BSDNotifier) {
            OSDictionary *matching = IOService::resourceMatching("IOBSD");
            if (matching) {
                gFb0BSDNotifier = IOService::addMatchingNotification(gIOPublishNotification,
                                                                     matching,
                                                                     fb0_iobsd_published,
                                                                     NULL,
                                                                     NULL);
                matching->release();
            }
        }
        fb0_schedule_retry();
        return;
    }

    gFb0Node = devfs_make_node(makedev(gFb0Major, 0), DEVFS_CHAR,
                               0, 0, 0666, "fb0");
    if (!gFb0Node) {
        DEBUG("devfs_make_node for /dev/fb0 failed, retry %u\n", gFb0RetryCount);
        fb0_schedule_retry();
    } else {
        gFb0RetryCount = 0;
        DEBUG("published /dev/fb0 size=%lu\n", (unsigned long)gFb0Size);
    }
}

static void
fb0_publish_retry(thread_call_param_t, thread_call_param_t)
{
    fb0_publish(gFb0Base, gFb0Size);
}

static bool
fb0_iobsd_published(void *, void *, IOService *, IONotifier *notifier)
{
    fb0_publish(gFb0Base, gFb0Size);

    if (gFb0Node && notifier) {
        notifier->remove();
        if (gFb0BSDNotifier == notifier) {
            gFb0BSDNotifier = 0;
        }
    }

    return true;
}

static void
fb0_unpublish()
{
    if (gFb0RetryCall) {
        thread_call_cancel(gFb0RetryCall);
    }
    if (gFb0BSDNotifier) {
        gFb0BSDNotifier->remove();
        gFb0BSDNotifier = 0;
    }
    if (gFb0Node) {
        devfs_remove(gFb0Node);
        gFb0Node = 0;
    }
    if (gFb0Major >= 0) {
        cdevsw_remove(gFb0Major, &fb0_cdevsw);
        gFb0Major = -1;
    }
    if (gFb0Map) {
        gFb0Map->release();
        gFb0Map = 0;
    }
    if (gFb0Memory) {
        gFb0Memory->release();
        gFb0Memory = 0;
    }
    gFb0Base = 0;
    gFb0Size = 0;
    gFb0RetryCount = 0;
}

// true when the firmware framebuffer lies in one of this pci device's memory BARs
static bool
gop_on_device(IOPCIDevice *pci, uint64_t phys, uint64_t size)
{
    for (IOItemCount i = 0; i < pci->getDeviceMemoryCount(); i++) {
        IODeviceMemory *bar = pci->getDeviceMemoryWithIndex(i);
        if (bar == NULL)
            continue;
        uint64_t start = bar->getPhysicalAddress(), len = bar->getLength();
        if (phys >= start && phys + size <= start + len)
            return true;
    }
    return false;
}

static bool
drm_on_device(IOService *fb, IOService *gpu)
{
    if (gpu == NULL || strncmp(fb->getMetaClass()->getClassName(), "PDDRMFramebuffer", 16) != 0)
        return false;

    // PDDRMnvidia attaches through PDNVGPU, between the DRM driver and its PCI device.
    IOService *provider = fb->getProvider();
    while (provider != NULL && !OSDynamicCast(IOPCIDevice, provider))
        provider = provider->getProvider();
    return provider == gpu;
}

IOService *
IOGOPFramebuffer::probe(IOService *provider, SInt32 *score)
{
    DEBUG("probe %p\n", provider);

    // every display device matches, only the one whose BAR holds the firmware framebuffer drives it
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    IOPlatformExpert *pe = getPlatform();
    PE_Video video;
    if (pci != NULL && pe != NULL && pe->getConsoleInfo(&video) == kIOReturnSuccess && video.v_baseAddr != 0) {
        uint64_t phys = video.v_baseAddr & ~3UL;
        if (!gop_on_device(pci, phys, (uint64_t)video.v_rowBytes * video.v_height)) {
            IOLog("IOGOPFramebuffer: the firmware framebuffer at 0x%llx is not on %04x:%04x, leaving that gpu alone\n",
                  (unsigned long long)phys, pci->configRead16(kIOPCIConfigVendorID),
                  pci->configRead16(kIOPCIConfigDeviceID));
            return NULL;
        }
    }
    return this;
}

// the chipsets nvkm_device_ctor in linux 6.14's nouveau knows, NV04 through AD10x
static bool
nouveau_supports(uint32_t boot0, uint32_t *chipset)
{
    static const uint16_t known[] = {
        0x004, 0x005, 0x010, 0x011, 0x015, 0x017, 0x018, 0x01a, 0x01f, 0x020, 0x025, 0x028,
        0x02a, 0x030, 0x031, 0x034, 0x035, 0x036, 0x040, 0x041, 0x042, 0x043, 0x044, 0x045,
        0x046, 0x047, 0x049, 0x04a, 0x04b, 0x04c, 0x04e, 0x050, 0x063, 0x067, 0x068, 0x084,
        0x086, 0x092, 0x094, 0x096, 0x098, 0x0a0, 0x0a3, 0x0a5, 0x0a8, 0x0aa, 0x0ac, 0x0af,
        0x0c0, 0x0c1, 0x0c3, 0x0c4, 0x0c8, 0x0ce, 0x0cf, 0x0d7, 0x0d9, 0x0e4, 0x0e6, 0x0e7,
        0x0ea, 0x0f0, 0x0f1, 0x106, 0x108, 0x117, 0x118, 0x120, 0x124, 0x126, 0x12b, 0x130,
        0x132, 0x134, 0x136, 0x137, 0x138, 0x13b, 0x140, 0x162, 0x164, 0x166, 0x167, 0x168,
        0x172, 0x173, 0x174, 0x176, 0x177, 0x192, 0x193, 0x194, 0x196, 0x197,
    };

    *chipset = 0;
    if (boot0 == 0 || boot0 == 0xffffffff)
        return false;
    if ((boot0 & 0x1f000000) != 0)
        *chipset = (boot0 & 0x1ff00000) >> 20;
    else if ((boot0 & 0xff00fff0) == 0x20004000)
        *chipset = (boot0 & 0x00f00000) ? 0x05 : 0x04;
    for (unsigned i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (known[i] == *chipset)
            return true;
    }
    return false;
}

// boot0 from BAR 0, read only while the firmware left memory decoding on
static uint32_t
nvidia_boot0(IOPCIDevice *pci)
{
    uint32_t boot0 = 0xffffffff;

    if ((pci->configRead16(kIOPCIConfigCommand) & kIOPCICommandMemorySpace) == 0)
        return boot0;
    IOMemoryMap *map = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0, kIOMapInhibitCache);
    if (map == NULL)
        return boot0;
    if (map->getLength() >= 4)
        boot0 = *(volatile uint32_t *)map->getVirtualAddress();
    map->release();
    return boot0;
}

// the drm kext that would take this gpu over, NULL when none is expected to
static const char *
gop_drm_driver(IOPCIDevice *pci)
{
    uint16_t vendor = pci->configRead16(kIOPCIConfigVendorID);
    int on;

    if (vendor == 0x10de || vendor == 0x12d2) {
        uint32_t boot0, chipset;
        on = 0;
        PE_parse_boot_argn("pdnouveau", &on, sizeof(on));
        if (!on)
            return NULL;
        // PDDRMnouveau leaves Turing and later alone unless pdnouveau=2, except the GTX 16 cards
        uint16_t id = pci->configRead16(kIOPCIConfigDeviceID);
        bool gtx16 = (id & 0xff80) == 0x1f80 || (id & 0xff80) == 0x2180;
        if (on < 2 && id >= 0x1e00 && !gtx16)
            return NULL;
        boot0 = nvidia_boot0(pci);
        if (!nouveau_supports(boot0, &chipset)) {
            IOLog("IOGOPFramebuffer: nvidia gpu %04x:%04x (boot0 0x%08x, chipset 0x%x) is not one nouveau "
                  "supports, keeping the firmware framebuffer\n",
                  vendor, pci->configRead16(kIOPCIConfigDeviceID), boot0, chipset);
            return NULL;
        }
        return "nouveau";
    }
    if (vendor == 0x1002) {
        on = 1;
        PE_parse_boot_argn("pdamdgpu", &on, sizeof(on));
        return on ? "amdgpu" : NULL;
    }
    if (vendor == 0x8086) {
        on = 1;
        PE_parse_boot_argn("pdi915", &on, sizeof(on));
        return on ? "i915" : NULL;
    }
    return NULL;
}

// a drm driver remaps the gpu's BARs, so the firmware framebuffer stays only until it has lit a display
void
IOGOPFramebuffer::waitForDrm(IOService *provider)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);

    if (pci == NULL)
        return;

    drmName = gop_drm_driver(pci);
    if (drmName != NULL) {
        drmWaiting = true;
        drmTimeout = thread_call_allocate(drmTimedOut, this);
        if (drmTimeout != NULL) {
            uint64_t deadline;
            retain();
            clock_interval_to_deadline(15, kSecondScale, &deadline);
            thread_call_enter_delayed(drmTimeout, deadline);
        }
        IOLog("IOGOPFramebuffer: %04x:%04x, keeping the firmware framebuffer until %s lights a display\n",
              pci->configRead16(kIOPCIConfigVendorID), pci->configRead16(kIOPCIConfigDeviceID), drmName);
    } else if (pci->configRead16(kIOPCIConfigVendorID) != 0x10de) {
        return;
    }
    // A native NVIDIA framebuffer can publish from the aux KC even with nouveau disabled.
    OSDictionary *match = serviceMatching("IOFramebuffer");
    if (match != NULL) {
        drmNotifier = addMatchingNotification(gIOPublishNotification, match, drmPublished, this, NULL);
        match->release();
    }
}

// neither the console nor /dev/fb0 writes to the firmware framebuffer from here on
void
IOGOPFramebuffer::stopDrawing()
{
    fb0_unpublish();
    vc_progress_set(FALSE, 0);
    getPlatform()->setConsoleInfo(NULL, kPEDisableScreen);
}

IOReturn
IOGOPFramebuffer::callPlatformFunction(const OSSymbol *name, bool wait, void *p1, void *p2, void *p3, void *p4)
{
    if (name == NULL || !name->isEqualTo("PDGOPStopDrawing"))
        return super::callPlatformFunction(name, wait, p1, p2, p3, p4);
    if (!drmHandedOver) {
        IOLog("IOGOPFramebuffer: the gpu driver starts, the screen stays as it is until a display is lit\n");
        stopDrawing();
        // shutdown must not bring the console back to memory the driver has remapped
        drmHandedOver = true;
    }
    return kIOReturnSuccess;
}

// each drm kext's PDDRMFramebuffer<driver> registers only after its first modeset, so this is the handover point
bool
IOGOPFramebuffer::drmPublished(void *target, void *, IOService *fb, IONotifier *)
{
    IOGOPFramebuffer *self = (IOGOPFramebuffer *)target;
    bool nativeNvidia = fb->metaCast("PDDRMFramebufferNVIDIA") != NULL;

    // Nouveau can already have stopped drawing while this notification is still pending.
    if ((!self->drmWaiting && (!nativeNvidia || self->drmHandedOver)) ||
        !drm_on_device(fb, self->getProvider()))
        return true;
    self->drmWaiting = false;
    self->drmHandedOver = true;
    if (self->drmTimeout != NULL && thread_call_cancel(self->drmTimeout))
        self->release();
    IOLog("IOGOPFramebuffer: %s lit a display, handing the gpu over\n",
          nativeNvidia ? "nvidia" : self->drmName);
    self->stopDrawing();
    return true;
}

void
IOGOPFramebuffer::drmTimedOut(thread_call_param_t param, thread_call_param_t)
{
    IOGOPFramebuffer *self = (IOGOPFramebuffer *)param;
    IOService *gpu = self->getProvider();
    bool attached = false;

    if (self->drmWaiting && gpu != NULL) {
        OSIterator *it = gpu->getClientIterator();
        OSObject *client;
        while (it != NULL && (client = it->getNextObject()) != NULL) {
            if (strncmp(client->getMetaClass()->getClassName(), "PDDRM", 5) == 0)
                attached = true;
        }
        OSSafeReleaseNULL(it);
        // the drm kext leaves the reason it let go of the gpu in PDDRMStatus
        OSString *status = OSDynamicCast(OSString, gpu->getProperty("PDDRMStatus"));
        bool delayed = status != NULL && status->isEqualTo("attach delayed by pddrm_delay");
        bool pending = delayed || status == NULL || status->isEqualTo("attached, no display lit yet");
        // a driver from the aux KC probes late, so look again until it has given a reason
        // a delayed attach does not use up the checks
        if (pending && (delayed || self->drmChecks++ < 4)) {
            uint64_t deadline;
            if (self->drmChecks == 1)
                IOLog("IOGOPFramebuffer: %s did not take over within 15 s, keeping the firmware framebuffer\n",
                      self->drmName);
            clock_interval_to_deadline(15, kSecondScale, &deadline);
            self->retain();
            thread_call_enter_delayed(self->drmTimeout, deadline);
        } else {
            const char *why = status != NULL ? status->getCStringNoCopy() :
                attached ? "attached, no display lit yet" : "the driver never probed this gpu";
            IOLog("IOGOPFramebuffer: %s gave up the gpu, the firmware framebuffer keeps the display\n",
                  self->drmName);
            // a compositor waiting for the gpu driver's framebuffer reads this and stops waiting
            self->setProperty("PDDRMGaveUp", kOSBooleanTrue);
            IOLog("IOGOPFramebuffer: %s: %s\n", self->drmName, why);
        }
    }
    self->release();
}

bool
IOGOPFramebuffer::start(IOService *provider)
{
    DEBUG("start provider=%p\n", provider);

    fMode = kDisplayModeID;
    fScaleLock = IOLockAlloc();
    if (fScaleLock == NULL)
        return false;

    if (!super::start(provider)) {
        DEBUG("super::start failed\n");
        return false;
    }

    PE_Video    bootDisplay;
    IOPlatformExpert *pe = getPlatform();
    if (!pe) {
        DEBUG("getPlatform() returned null\n");
        return false;
    }
    IOReturn err = pe->getConsoleInfo( &bootDisplay);
    if (err != kIOReturnSuccess) {
        DEBUG("getConsoleInfo failed: %d\n", err);
        return false;
    }
    if (bootDisplay.v_baseAddr == 0) {
        DEBUG("no framebuffer base address\n");
        return false;
    }
    /* initialize_screen() uses the low bits to tag a physical framebuffer.
     * IODeviceMemory takes the actual aligned physical address. */
    fbBase = (void *)(bootDisplay.v_baseAddr & ~3UL);
    width  = bootDisplay.v_width;
    height = bootDisplay.v_height;
    pitch  = bootDisplay.v_rowBytes;
    bpp    = 32;
    fb0_publish((uint8_t *)fbBase, (size_t)pitch * height);

    // a compositor pauses the text console, the panic console still draws here. A drm driver that
    // takes the display registers its own scanout over this one. The map is never released, a
    // panic may still find it after the handover
    IODeviceMemory *panicMemory = IODeviceMemory::withRange((IOPhysicalAddress)(uintptr_t)fbBase,
        (IOPhysicalLength)pitch * height);
    if (panicMemory != NULL) {
        IOMemoryMap *panicMap = panicMemory->map(kIOMapAnywhere | kIOGOPFBMapCacheMode);
        panicMemory->release();
        if (panicMap != NULL)
            vc_panic_console_set((vm_offset_t)panicMap->getVirtualAddress(), width, height, pitch, 32);
    }

    DEBUG("framebuffer: %dx%d @ %p\n", width, height, fbBase);
    DEBUG("successfully started\n");

    PDDisplayModesPublish(this);
    registerService();
    waitForDrm(provider);
    return true;
}

void
IOGOPFramebuffer::stop(IOService *provider)
{
    DEBUG("stop %p\n", provider);
    drmWaiting = false;
    if (drmNotifier != NULL) {
        drmNotifier->remove();
        drmNotifier = NULL;
    }
    if (drmTimeout != NULL) {
        if (thread_call_cancel(drmTimeout))
            release();
        thread_call_free(drmTimeout);
        drmTimeout = NULL;
    }
    fb0_unpublish();
    freeScaled();
    if (fScaleLock != NULL) {
        IOLockFree(fScaleLock);
        fScaleLock = NULL;
    }
    super::stop(provider);
}

// the firmware framebuffer goes back to the kernel's text console, whatever the compositor left on it
void
IOGOPFramebuffer::restoreConsole()
{
    IOPlatformExpert *pe = getPlatform();
    PE_Video video;
    uint32_t w, h, rowBytes;

    if (pe == NULL || fbBase == NULL || drmHandedOver || consoleRestored)
        return;
    // the half-size mode stops doubling frames into vram from here on
    if (fScaleLock != NULL)
        IOLockLock(fScaleLock);
    consoleRestored = true;
    if (fScaleLock != NULL)
        IOLockUnlock(fScaleLock);

    nativeGeometry(&w, &h, &rowBytes);
    bzero(&video, sizeof(video));
    // bit 0 marks a physical address, the console maps it itself
    video.v_baseAddr = (unsigned long)fbBase | 1;
    video.v_rowBytes = rowBytes;
    video.v_width = w;
    video.v_height = h;
    video.v_depth = bpp ? bpp : 32;
    video.v_display = kPEGraphicsMode;
    video.v_scale = kPEScaleFactor1x;

    // forget the compositor's claim, come back as text and take the console off the serial line
    vc_progress_set(FALSE, 0);
    pe->setConsoleInfo(&video, kPEReleaseScreen);
    pe->setConsoleInfo(NULL, kPETextMode);
    pe->setConsoleInfo(NULL, kPEAcquireScreen);
    pe->setConsoleInfo(NULL, kPEEnableScreen);
    switch_to_video_console();
    // unpausing brings back a progress bar paused earlier, it would draw over the text
    vc_progress_set(FALSE, 0);
    IOLog("IOGOPFramebuffer: the text console has the screen back\n");
}

IOReturn
IOGOPFramebuffer::setAttribute(IOSelect attribute, uintptr_t value)
{
    if (attribute == kIOSystemPowerAttribute &&
        (value == kIOMessageSystemPagingOff || value == kIOMessageSystemWillPowerOff ||
         value == kIOMessageSystemWillRestart)) {
        restoreConsole();
        return kIOReturnSuccess;
    }
    return super::setAttribute(attribute, value);
}

void * IOGOPFramebuffer::getBaseAddress(void) { return fbBase; }
uint32_t IOGOPFramebuffer::getWidth(void) { return width; }
uint32_t IOGOPFramebuffer::getHeight(void) { return height; }
uint32_t IOGOPFramebuffer::getPitch(void) { return pitch; }
uint32_t IOGOPFramebuffer::getDepth(void) { return bpp; }

IOReturn
IOGOPFramebuffer::enableController()
{
    return kIOReturnSuccess;
}

const char *
IOGOPFramebuffer::getPixelFormats()
{
    const char *        ret;
    PE_Video            bootDisplay;

    getPlatform()->getConsoleInfo( &bootDisplay);

    switch (bootDisplay.v_depth)
    {
        case 8:
        default:
            ret = IO8BitIndexedPixels;
            break;
        case 15:
        case 16:
            ret = IO16BitDirectPixels;
            break;
        case 24:
        case 32:
            ret = IO32BitDirectPixels;
            break;
    }

    return (ret);
}

// the firmware's mode, from the boot console until start() has kept it
void
IOGOPFramebuffer::nativeGeometry(uint32_t *w, uint32_t *h, uint32_t *rowBytes)
{
    PE_Video bootDisplay;

    if (width != 0) {
        *w = width;
        *h = height;
        *rowBytes = pitch;
        return;
    }
    getPlatform()->getConsoleInfo(&bootDisplay);
    *w = static_cast<uint32_t>(bootDisplay.v_width);
    *h = static_cast<uint32_t>(bootDisplay.v_height);
    *rowBytes = bootDisplay.v_rowBytes & 0x7fff;
}

// a retina panel's firmware mode is too dense to read at 1:1, half of it each way is offered as a second mode
bool
IOGOPFramebuffer::scaledAvailable()
{
    return fbBase != NULL && bpp == 32 && width >= 2560 && (width & 1) == 0 && (height & 1) == 0;
}

bool
IOGOPFramebuffer::scaledActive()
{
    return fMode == kScaledModeID;
}

void
IOGOPFramebuffer::scaledInfo(uint64_t *w, uint64_t *h, uint64_t *rowBytes)
{
    *w = width / 2;
    *h = height / 2;
    *rowBytes = (uint64_t)(width / 2) * 4;
}

bool
IOGOPFramebuffer::allocateScaled()
{
    const vm_size_t size = (vm_size_t)(width / 2) * 4 * (height / 2);

    if (fShown != NULL)
        return true;
    for (int i = 0; i < 2; i++)
        fScaled[i] = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
            kIODirectionInOut | kIOMemoryKernelUserShared, size, PAGE_SIZE);
    fScaledAperture = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
        kIODirectionInOut | kIOMemoryKernelUserShared, size, PAGE_SIZE);
    fShown = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionInOut, size, PAGE_SIZE);
    fVRAM = IOMemoryDescriptor::withAddressRange((mach_vm_address_t)fbBase, (mach_vm_size_t)pitch * height,
        kIODirectionInOut | kIOMemoryMapperNone | (kIOGOPFBCacheMode << kIOGOPFBDescriptorCacheShift), NULL);
    if (fVRAM != NULL)
        fVRAMMap = fVRAM->map(kIOMapAnywhere | kIOGOPFBMapCacheMode);
    if (fScaled[0] == NULL || fScaled[1] == NULL || fScaledAperture == NULL || fShown == NULL || fVRAMMap == NULL) {
        freeScaled();
        return false;
    }
    for (int i = 0; i < 2; i++)
        bzero(fScaled[i]->getBytesNoCopy(), size);
    bzero(fScaledAperture->getBytesNoCopy(), size);
    return true;
}

void
IOGOPFramebuffer::freeScaled()
{
    OSSafeReleaseNULL(fScaled[0]);
    OSSafeReleaseNULL(fScaled[1]);
    OSSafeReleaseNULL(fScaledAperture);
    OSSafeReleaseNULL(fShown);
    OSSafeReleaseNULL(fVRAMMap);
    OSSafeReleaseNULL(fVRAM);
}

IOBufferMemoryDescriptor *
IOGOPFramebuffer::scaledBuffer(uint32_t index)
{
    IOBufferMemoryDescriptor *buffer = NULL;

    IOLockLock(fScaleLock);
    if (fMode == kScaledModeID && index < 2 && fScaled[index] != NULL) {
        buffer = fScaled[index];
        buffer->retain();
    }
    IOLockUnlock(fScaleLock);
    return buffer;
}

// shows buffer index: each row that differs from what is on screen is doubled into vram, from its first to
// its last changed pixel, so a frame costs one compare of the half-size image plus the pixels that changed
IOReturn
IOGOPFramebuffer::presentScaled(uint32_t index, uint64_t *sequence)
{
    const uint32_t sw = width / 2, sh = height / 2;

    if (index > 1)
        return kIOReturnBadArgument;
    IOLockLock(fScaleLock);
    if (fMode != kScaledModeID || fScaled[index] == NULL || fVRAMMap == NULL || consoleRestored) {
        IOLockUnlock(fScaleLock);
        return kIOReturnNotReady;
    }
    const uint32_t *source = (const uint32_t *)fScaled[index]->getBytesNoCopy();
    uint32_t *shown = (uint32_t *)fShown->getBytesNoCopy();
    uint8_t *vram = (uint8_t *)fVRAMMap->getVirtualAddress();

    for (uint32_t y = 0; y < sh; y++) {
        const uint32_t *from = source + (size_t)y * sw;
        uint32_t *was = shown + (size_t)y * sw;
        uint32_t first = 0, end = sw;

        if (fShownValid) {
            if (memcmp(was, from, (size_t)sw * 4) == 0)
                continue;
            while (first < end && was[first] == from[first])
                first++;
            while (end > first && was[end - 1] == from[end - 1])
                end--;
        }
        uint64_t *top = (uint64_t *)(vram + (size_t)(2 * y) * pitch) + first;
        uint64_t *bottom = (uint64_t *)(vram + (size_t)(2 * y + 1) * pitch) + first;
        for (uint32_t x = first; x < end; x++) {
            uint64_t pair = from[x] | ((uint64_t)from[x] << 32);
            top[x - first] = pair;
            bottom[x - first] = pair;
        }
        memcpy(was + first, from + first, (size_t)(end - first) * 4);
    }
    fShownValid = true;
#if defined(__i386__) || defined(__x86_64__)
    __asm__ volatile("sfence" ::: "memory");
#else
    __sync_synchronize();
#endif
    *sequence = ++fFlips;
    IOLockUnlock(fScaleLock);
    return kIOReturnSuccess;
}

IOReturn
IOGOPFramebuffer::getCurrentDisplayMode(IODisplayModeID * displayMode,
                                        IOIndex         * depth)
{
    *displayMode = fMode == kScaledModeID ? kScaledModeID : kDisplayModeID;
    *depth = kDepth;
    return kIOReturnSuccess;
}

IOReturn
IOGOPFramebuffer::setDisplayMode(IODisplayModeID displayMode,
                                 IOIndex depth)
{
    if (displayMode == kScaledModeID) {
        if (!scaledAvailable() || fScaleLock == NULL)
            return kIOReturnUnsupportedMode;
        IOLockLock(fScaleLock);
        bool ready = allocateScaled();
        if (ready) {
            fMode = kScaledModeID;
            fShownValid = false;
        }
        IOLockUnlock(fScaleLock);
        PDDisplayModesPublish(this);
        IOLog("IOGOPFramebuffer: %ux%u drawn at %ux%u and doubled%s\n", width, height, width / 2, height / 2,
              ready ? "" : ", no memory for it");
        return ready ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    if (fScaleLock != NULL) {
        IOLockLock(fScaleLock);
        fMode = kDisplayModeID;
        fShownValid = false;
        IOLockUnlock(fScaleLock);
    }
    PDDisplayModesPublish(this);
    return kIOReturnSuccess;
}

// the descriptor carries write-combining itself: IOUserClient::mapClientMemory64 replaces the cache mode a
// user client asks for with the caller's map flags, and a compositor mapping with kIOMapAnywhere alone would
// otherwise get uncached vram, at a few MB/s
IODeviceMemory *
IOGOPFramebuffer::getApertureRange(IOPixelAperture)
{
    if (fMode == kScaledModeID && fScaledAperture != NULL) {
        fScaledAperture->retain();
        return (IODeviceMemory *)fScaledAperture;
    }
    return (IODeviceMemory *)IOMemoryDescriptor::withAddressRange(
        (mach_vm_address_t)fbBase,
        (mach_vm_size_t)pitch * height,
        kIODirectionNone | kIOMemoryMapperNone | (kIOGOPFBCacheMode << kIOGOPFBDescriptorCacheShift),
        NULL
    );
}

IODeviceMemory *
IOGOPFramebuffer::getVRAMRange(void)
{
    return getApertureRange(kIOFBSystemAperture);
}

IOReturn
IOGOPFramebuffer::getInformationForDisplayMode(IODisplayModeID displayMode,
                                               IODisplayModeInformation * info)
{
    bool scaled = displayMode == kScaledModeID && scaledAvailable();

    bzero(info, sizeof(*info));

    info->nominalWidth  = scaled ? width / 2 : width;
    info->nominalHeight = scaled ? height / 2 : height;
    info->refreshRate   = 60 << 16;

    info->maxDepthIndex = kDepth;

    return kIOReturnSuccess;
}

UInt64
IOGOPFramebuffer::getPixelFormatsForDisplayMode(IODisplayModeID,
                                                IOIndex)
{
    return (UInt64)(uintptr_t)getPixelFormats();
}

IOItemCount
IOGOPFramebuffer::getDisplayModeCount(void)
{
    return scaledAvailable() ? 2 : 1;
}

IOReturn
IOGOPFramebuffer::getDisplayModes(IODisplayModeID * allDisplayModes)
{
    allDisplayModes[0] = kDisplayModeID;
    if (scaledAvailable())
        allDisplayModes[1] = kScaledModeID;
    return kIOReturnSuccess;
}

IOReturn
IOGOPFramebuffer::getPixelInformation(IODisplayModeID      displayMode,
                                      IOIndex              depth,
                                      IOPixelAperture      aperture,
                                      IOPixelInformation * info)
{
    PE_Video    bootDisplay;
    uint32_t    w, h, rowBytes;

    if (aperture || depth || (displayMode != kDisplayModeID &&
                              !(displayMode == kScaledModeID && scaledAvailable())))
    {
        return (kIOReturnUnsupportedMode);
    }

    getPlatform()->getConsoleInfo( &bootDisplay);
    nativeGeometry(&w, &h, &rowBytes);
    if (displayMode == kScaledModeID) {
        w /= 2;
        h /= 2;
        rowBytes = w * 4;
    }

    bzero( info, sizeof(*info));

    info->activeWidth           = w;
    info->activeHeight          = h;
    info->bytesPerRow           = rowBytes;
    info->bytesPerPlane         = 0;

    switch (bootDisplay.v_depth)
    {
        case 8:
        default:
            strlcpy(info->pixelFormat, IO8BitIndexedPixels, sizeof(info->pixelFormat));
            info->pixelType             = kIOCLUTPixels;
            info->componentMasks[0]     = 0xff;
            info->bitsPerPixel          = 8;
            info->componentCount        = 1;
            info->bitsPerComponent      = 8;
            break;
        case 15:
        case 16:
            strlcpy(info->pixelFormat, IO16BitDirectPixels, sizeof(info->pixelFormat));
            info->pixelType     = kIORGBDirectPixels;
            info->componentMasks[0] = 0x7c00;
            info->componentMasks[1] = 0x03e0;
            info->componentMasks[2] = 0x001f;
            info->bitsPerPixel  = 16;
            info->componentCount        = 3;
            info->bitsPerComponent      = 5;
            break;
        case 24:
        case 32:
            strlcpy(info->pixelFormat, IO32BitDirectPixels, sizeof(info->pixelFormat));
            info->pixelType     = kIORGBDirectPixels;
            info->componentMasks[0] = 0x00ff0000;
            info->componentMasks[1] = 0x0000ff00;
            info->componentMasks[2] = 0x000000ff;
            info->bitsPerPixel  = 32;
            info->componentCount        = 3;
            info->bitsPerComponent      = 8;
            break;
    }

    return (kIOReturnSuccess);
}

// the presenter neuswc knows from PDDRMFramebuffer (type 'pdpf'), in the half-size mode only: the compositor
// draws into the mapped buffer 0 or 1 and flips it, which doubles it into vram
#define kGOPPresenterType 'pdpf'

enum {
    kGOPPresenterGetInfo = 0,   // out: width, height, pitch, buffer count
    kGOPPresenterFlip = 1,      // in: buffer, out: flip count, time in ns
    kGOPPresenterMethodCount
};

class IOGOPPresenter : public IOUserClient
{
    OSDeclareDefaultStructors(IOGOPPresenter);

    IOGOPFramebuffer *fFramebuffer;

    static IOReturn getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn flip(OSObject *target, void *reference, IOExternalMethodArguments *args);

public:
    bool start(IOService *provider) override;
    IOReturn clientClose(void) override;
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;
};

OSDefineMetaClassAndStructors(IOGOPPresenter, IOUserClient);

bool
IOGOPPresenter::start(IOService *provider)
{
    fFramebuffer = OSDynamicCast(IOGOPFramebuffer, provider);
    return fFramebuffer != NULL && IOUserClient::start(provider);
}

IOReturn
IOGOPPresenter::clientClose(void)
{
    terminate();
    return kIOReturnSuccess;
}

IOReturn
IOGOPPresenter::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
    IOBufferMemoryDescriptor *buffer = fFramebuffer->scaledBuffer(type);

    if (buffer == NULL)
        return kIOReturnBadArgument;
    *memory = buffer;
    *options = 0;
    return kIOReturnSuccess;
}

IOReturn
IOGOPPresenter::getInfo(OSObject *target, void *, IOExternalMethodArguments *args)
{
    IOGOPFramebuffer *fb = ((IOGOPPresenter *)target)->fFramebuffer;

    if (!fb->scaledActive())
        return kIOReturnNotReady;
    fb->scaledInfo(&args->scalarOutput[0], &args->scalarOutput[1], &args->scalarOutput[2]);
    args->scalarOutput[3] = 2;
    return kIOReturnSuccess;
}

IOReturn
IOGOPPresenter::flip(OSObject *target, void *, IOExternalMethodArguments *args)
{
    uint64_t sequence = 0, ns;
    IOReturn err = ((IOGOPPresenter *)target)->fFramebuffer->presentScaled((uint32_t)args->scalarInput[0], &sequence);

    if (err != kIOReturnSuccess)
        return err;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    args->scalarOutput[0] = sequence;
    args->scalarOutput[1] = ns;
    return kIOReturnSuccess;
}

IOReturn
IOGOPPresenter::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
    IOExternalMethodDispatch *dispatch, OSObject *target, void *reference)
{
    static const IOExternalMethodDispatch methods[kGOPPresenterMethodCount] = {
        { &IOGOPPresenter::getInfo, 0, 0, 4, 0 },
        { &IOGOPPresenter::flip, 1, 0, 2, 0 },
    };

    if (selector >= kGOPPresenterMethodCount)
        return kIOReturnBadArgument;
    return IOUserClient::externalMethod(selector, args,
        (IOExternalMethodDispatch *)&methods[selector], this, reference);
}

// a drm driver (PDDRMFramebuffer) that drives this gpu has reprogrammed the planes
// and the aperture, so drawing into the firmware buffer no longer reaches the screen
IOReturn
IOGOPFramebuffer::newUserClient(task_t owningTask, void *security_id, UInt32 type,
    IOUserClient **clientH)
{
    if (drmHandedOver)
        return kIOReturnNotPermitted;

    if (type == kGOPPresenterType) {
        if (!scaledActive())
            return kIOReturnUnsupported;
        IOGOPPresenter *client = OSTypeAlloc(IOGOPPresenter);
        if (client == NULL)
            return kIOReturnNoMemory;
        if (!client->initWithTask(owningTask, security_id, type) || !client->attach(this) ||
            !client->start(this)) {
            client->detach(this);
            client->release();
            return kIOReturnError;
        }
        *clientH = client;
        return kIOReturnSuccess;
    }

    IOService *gpu = getProvider();
    OSDictionary *match = serviceMatching("IOFramebuffer");
    OSIterator *it = match != NULL ? getMatchingServices(match) : NULL;
    bool replaced = false;

    OSSafeReleaseNULL(match);
    if (it != NULL) {
        IOService *drm;
        // each drm kext names its framebuffer PDDRMFramebuffer or PDDRMFramebuffer<driver>
        while (!replaced && (drm = OSDynamicCast(IOService, it->getNextObject())) != NULL)
            replaced = drm_on_device(drm, gpu);
        it->release();
    }
    if (replaced) {
        IOLog("IOGOPFramebuffer: PDDRMFramebuffer drives this gpu now, refusing clients\n");
        return kIOReturnNotPermitted;
    }
    return IOFramebuffer::newUserClient(owningTask, security_id, type, clientH);
}
