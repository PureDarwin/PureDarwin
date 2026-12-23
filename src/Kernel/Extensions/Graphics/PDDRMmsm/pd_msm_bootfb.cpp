// pd_msm_bootfb.cpp - the firmware's framebuffer, as the platform expert keeps it for the console
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <IOKit/IOPlatformExpert.h>

extern "C" int pd_msm_bootfb(uint64_t *phys, uint32_t *width, uint32_t *height, uint32_t *pitch,
                             uint32_t *depth);

extern "C" int
pd_msm_bootfb(uint64_t *phys, uint32_t *width, uint32_t *height, uint32_t *pitch, uint32_t *depth)
{
    IOPlatformExpert *pe = IOService::getPlatform();
    PE_Video video;
    
    if (pe == NULL || pe->getConsoleInfo(&video) != kIOReturnSuccess || video.v_baseAddr == 0)
        return -1;
    // initialize_screen tags a physical framebuffer in the low bits
    *phys = video.v_baseAddr & ~3UL;
    *width = (uint32_t)video.v_width;
    *height = (uint32_t)video.v_height;
    *pitch = (uint32_t)video.v_rowBytes;
    *depth = (uint32_t)video.v_depth;
    return 0;
}

// Tells drivers that share the panel's power or chip that it is up and will not be reset again
extern "C" void pd_msm_panel_ready(void)
{
    IOService::publishResource("PDInternalPanelReady", kOSBooleanTrue);
}

extern "C" void vc_sideways_console_set(vm_offset_t base);
extern "C" int switch_to_video_console(void);
extern "C" void vc_progress_set(boolean_t enable, uint32_t vc_delay);

// Gives the kernel text console a panel mounted on its side: base is the mapped scanout, lines of
// pitch bytes, width by height the upright size. The platform expert keeps no record of it, so no
// framebuffer driver takes it for one with an ordinary layout
extern "C" void pd_msm_sideways_console(void *base, uint32_t width, uint32_t height, uint32_t pitch)
{
    IOPlatformExpert *pe = IOService::getPlatform();
    PE_Video video;

    if (pe == NULL)
        return;
    bzero(&video, sizeof(video));
    video.v_baseAddr = (unsigned long)base;
    video.v_rowBytes = pitch;
    video.v_width = width;
    video.v_height = height;
    video.v_depth = 32;
    video.v_display = kPEGraphicsMode;
    video.v_scale = kPEScaleFactor1x;
    vc_sideways_console_set((vm_offset_t)base);
    vc_progress_set(FALSE, 0);
    pe->setConsoleInfo(&video, kPEReleaseScreen);
    pe->setConsoleInfo(NULL, kPETextMode);
    pe->setConsoleInfo(NULL, kPEAcquireScreen);
    pe->setConsoleInfo(NULL, kPEEnableScreen);
    switch_to_video_console();
    // the progress images know nothing of the layout
    vc_progress_set(FALSE, 0);
}

#include <IOKit/IOKitKeys.h>
#include <libkern/c++/OSArray.h>
#include <kdp/kdp_callout.h>
#include <libkern/OSKextLib.h>

#include "pd_msm_display.h"
static IOService *displayIRQ;

static void displayInterrupt(OSObject *, void *, IOService *, int)
{
    pd_msm_display_interrupt();
}

extern "C" int pd_msm_display_irq_attach(uint32_t intid)
{
    IOService *nub = new IOService;
    if (!nub || !nub->init() || !nub->attach(IOService::getPlatform())) {
        OSSafeReleaseNULL(nub);
        return -1;
    }
    const OSSymbol *gic = OSSymbol::withCString("PDArmGIC");
    OSData *vector = OSData::withBytes(&intid, sizeof(intid));
    OSArray *controllers = OSArray::withCapacity(1);
    OSArray *specifiers = OSArray::withCapacity(1);
    bool configured = gic && vector && controllers && specifiers &&
        controllers->setObject(gic) && specifiers->setObject(vector) &&
        nub->setProperty(gIOInterruptControllersKey, controllers) &&
        nub->setProperty(gIOInterruptSpecifiersKey, specifiers);
    OSSafeReleaseNULL(controllers);
    OSSafeReleaseNULL(specifiers);
    OSSafeReleaseNULL(vector);
    OSSafeReleaseNULL(gic);
    if (configured && nub->registerInterrupt(0, nub, displayInterrupt) == kIOReturnSuccess) {
        if (nub->enableInterrupt(0) == kIOReturnSuccess) {
            displayIRQ = nub;
            return 0;
        }
        nub->unregisterInterrupt(0);
    }
    nub->detach(IOService::getPlatform());
    nub->release();
    return -1;
}

extern "C" int pd_msm_display_irq_detach(void)
{
    if (displayIRQ->disableInterrupt(0) || displayIRQ->unregisterInterrupt(0))
        return -1;
    displayIRQ->detach(IOService::getPlatform());
    OSSafeReleaseNULL(displayIRQ);
    return 0;
}

static void displayDebugger(void *, kdp_event_t event)
{
    if (event == KDP_EVENT_ENTER)
        pd_msm_display_panic();
}

extern "C" int pd_msm_display_register_panic(void)
{
    static bool installed;
    if (!installed) {
        // XNU retains the function pointer permanently and offers no unregister.
        if (OSKextRetainKextWithLoadTag(OSKextGetCurrentLoadTag()) != kOSReturnSuccess)
            return -1;
        kdp_register_callout(displayDebugger, NULL);
        installed = true;
    }
    return 0;
}

// The mapping can survive presenter close and display teardown. Its reference
// keeps every physical chunk wired until IOKit drops the last mapping.
class PDMSMScanoutMemory : public IOGeneralMemoryDescriptor {
    OSDeclareDefaultStructors(PDMSMScanoutMemory)
public:
    pd_msm_bo *owner;
    void free() override {
        pd_msm_bo *bo = owner;
        IOGeneralMemoryDescriptor::free();
        if (bo)
            pd_msm_display_put(bo);
    }
};
OSDefineMetaClassAndStructors(PDMSMScanoutMemory, IOGeneralMemoryDescriptor)

extern "C" void *pd_msm_display_memory(const pd_msm_chunk *chunks, unsigned count,
    size_t bytes, pd_msm_bo *owner)
{
    IOAddressRange *ranges = IONew(IOAddressRange, count);
    if (!ranges)
        return NULL;
    unsigned used = 0;
    while (used < count && bytes) {
        size_t length = chunks[used].size < bytes ? chunks[used].size : bytes;
        ranges[used] = {chunks[used].phys, length};
        bytes -= length;
        used++;
    }
    PDMSMScanoutMemory *memory = new PDMSMScanoutMemory;
    if (memory) {
        memory->owner = NULL;
        if (!bytes && memory->initWithOptions(ranges, used, 0, NULL,
                kIOMemoryTypePhysical64 | kIOMemoryMapperNone))
            memory->owner = owner;
        else
            OSSafeReleaseNULL(memory);
    }
    IODelete(ranges, IOAddressRange, count);
    return memory;
}
