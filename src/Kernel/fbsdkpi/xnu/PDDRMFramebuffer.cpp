// SPDX-License-Identifier: MIT
// the IOFramebuffer face of a drm kext, one per lit display, its aperture is that display's pinned
// scanout buffer. the console, neuswc and WindowServer draw straight into what KMS shows

#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/graphics/IOFramebuffer.h>
#include <IOKit/graphics/PDDisplayPanel.h>
#include <kern/thread_call.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>

#include "pd_drm_fb.h"

extern "C" const char *pd_driver_last_error(void);
extern "C" int switch_to_video_console(void);
extern "C" void vc_progress_set(boolean_t enable, uint32_t vc_delay);
extern "C" void vc_panic_console_set(vm_offset_t base, uint32_t width, uint32_t height,
	uint32_t rowbytes, uint32_t depth);

// set at power-off and restart once the console has the screen back, a presenter flips no more after it
static volatile bool pd_drm_console_back;

// kernel mappings of display 0's scanout buffers for the panic console: the one that lit it, the
// flip pair and a console buffer of its own. A panic can not map anything, so they are made here
#define kPDPanicMaps 3
static struct {
	uint64_t key;		// physical address, or the descriptor for drivers with buffer_memory
	IOMemoryMap *map;
} pd_panic_maps[kPDPanicMaps];
static unsigned pd_panic_next;
static IOLock *pd_panic_lock;



// display mode ids are the client's mode indices plus one
#define kDepth		0

class PDDRMFramebuffer : public IOFramebuffer
{
	OSDeclareDefaultStructors(PDDRMFramebuffer);

	struct pd_drm_fb_info fInfo;
	IODisplayModeID fMode;
	// which of the display client's displays this is, display 0 makes the others' framebuffers
	int fDisplay;
	IOService *fProvider;
	IOFBInterruptProc fConnectProc;
	OSObject *fConnectTarget;
	void *fConnectRef;

	thread_call_t fSwitchCall;
	int fSwitchTo;

	static void displayChanged(void *context);
	static void switchTest(thread_call_param_t self, thread_call_param_t);
	void spawnDisplays();
	void restoreConsole();
	void panicConsoleForget();
	void publishPanel();
	void panelRelit();
	static IOReturn panelGetLevel(void *context, uint32_t *level, uint32_t *minimum, uint32_t *maximum);
	static IOReturn panelSetLevel(void *context, uint32_t level);
	static IOReturn panelSetPower(void *context, bool on);

	PDDisplayPanel *fPanel;
	PDDisplayPanelOps fPanelOps;

public:
	// points the panic console at the buffer on screen, index is the flip buffer or -1 for
	// what on_screen reports
	void panicConsoleShow(int index);
	int display() const { return fDisplay; }
	// the mode list, the EDID and the connector as registry properties, for displaymode
	void publishModes();
	// a switch asked for from user space, IOGraphics and the compositor hear it as a connector change
	IOReturn userSetMode(IODisplayModeID displayMode);
	IOReturn userAddMode(const struct pd_drm_fb_mode *timing, IODisplayModeID *displayMode);
	IOReturn userSetEDID(const void *data, uint32_t size);
	IOReturn userSetPower(uint64_t enabled);
	bool start(IOService *provider) override;
	void stop(IOService *provider) override;
	IOReturn registerForInterruptType(IOSelect interruptType, IOFBInterruptProc proc,
		OSObject *target, void *ref, void **interruptRef) override;
	IOReturn unregisterInterrupt(void *interruptRef) override;
	IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
		IOUserClient **handler) override;

	IOReturn enableController() override;
	const char *getPixelFormats() override;
	IOReturn getCurrentDisplayMode(IODisplayModeID *displayMode, IOIndex *depth) override;
	IOReturn setDisplayMode(IODisplayModeID displayMode, IOIndex depth) override;
	IODeviceMemory *getApertureRange(IOPixelAperture aperture) override;
	IODeviceMemory *getVRAMRange(void) override;
	IOReturn getInformationForDisplayMode(IODisplayModeID displayMode,
		IODisplayModeInformation *info) override;
	UInt64 getPixelFormatsForDisplayMode(IODisplayModeID displayMode, IOIndex depth) override;
	IOReturn getPixelInformation(IODisplayModeID displayMode, IOIndex depth,
		IOPixelAperture aperture, IOPixelInformation *info) override;
	IOReturn getDisplayModes(IODisplayModeID *allDisplayModes) override;
	IOItemCount getDisplayModeCount(void) override;
	// shutdown and restart give the screen back to the text console
	IOReturn setAttribute(IOSelect attribute, uintptr_t value) override;
};

OSDefineMetaClassAndStructors(PDDRMFramebuffer, IOFramebuffer);

// with debug=0x8 kprintf reaches serial, the screen and the log buffer by itself,
// IOLog as well would print every line twice
static bool
pd_pddrm_fb_log_kprintf(void)
{
	int debug = 0;
	return PE_parse_boot_argn("debug", &debug, sizeof(debug)) && (debug & 0x8) != 0;
}
#define PDDRM_FB_LOG(fmt, ...) do { if (pd_pddrm_fb_log_kprintf()) kprintf(fmt, ##__VA_ARGS__); else IOLog(fmt, ##__VA_ARGS__); } while (0)

bool
PDDRMFramebuffer::start(IOService *provider)
{
	OSNumber *index = OSDynamicCast(OSNumber, getProperty("PDDRMDisplay"));

	fDisplay = index != NULL ? (int)index->unsigned32BitValue() : 0;
	fProvider = provider;
	if (pd_drm_fb == NULL) {
		PDDRM_FB_LOG("PDDRMFramebuffer: the drm kext has no display client\n");
		if (provider->getProvider() != NULL)
			provider->getProvider()->setProperty("PDDRMStatus", "no display client (the gpu has no heads)");
		return false;
	}
	// display 0 probes and lights them all, the others find theirs already lit
	int error = fDisplay == 0 ? pd_drm_fb->setup(&fInfo) : pd_drm_fb->on_screen(fDisplay, &fInfo);
	if (error != 0 && fDisplay != 0) {
		PDDRM_FB_LOG("PDDRMFramebuffer: display %d is not lit (%d)\n", fDisplay, error);
		return false;
	}
	if (error != 0) {
		PDDRM_FB_LOG("PDDRMFramebuffer: no display lit (%d)\n", error);
		IOService *gpu = provider->getProvider();
		char why[224];
		// the display client returns ENODEV when no connector reports a display
		if (error == -19 || error == 19)
			snprintf(why, sizeof(why), "%s", pd_driver_last_error());
		else
			snprintf(why, sizeof(why), "modeset failed (%d): %s", error, pd_driver_last_error());
		if (gpu != NULL)
			gpu->setProperty("PDDRMStatus", why);
		return false;
	}
	fMode = 1;
	pd_drm_fb->changed = displayChanged;
	pd_drm_fb->changed_context[fDisplay] = this;
	if (!IOFramebuffer::start(provider)) {
		pd_drm_fb->changed_context[fDisplay] = NULL;
		if (fDisplay == 0)
			pd_drm_fb->release();
		return false;
	}
	PDDRM_FB_LOG("PDDRMFramebuffer: display %d %ux%u@%u pitch %u at phys 0x%llx, %d modes\n", fDisplay,
		fInfo.width, fInfo.height, fInfo.refresh, fInfo.pitch, fInfo.phys, pd_drm_fb->mode_count(fDisplay));
	// neuswc picks the framebuffer with a monitor behind it when there are several gpus
	struct pd_drm_fb_connector connector;
	if (pd_drm_fb->connector != NULL && pd_drm_fb->connector(fDisplay, &connector) == 0) {
		setProperty("PDDisplayConnectorType", connector.type);
		setProperty("PDDisplayConnected", connector.connected != 0);
		setProperty("PDDisplayEDID", connector.edid != 0);
		setProperty("PDDisplayInternal", connector.internal != 0);
	}
	publishModes();
	registerService();
	publishPanel();
	if (fDisplay == 0) {
		if (pd_panic_lock == NULL)
			pd_panic_lock = IOLockAlloc();
		panicConsoleShow(-1);
		spawnDisplays();
	}

	// IOGOPFramebuffer stays registered: terminating an IOFramebuffer from another driver's
	// start panics in IOFramebuffer::terminate, and neuswc picks this one over it

	// bring-up: pdfb_switch=WWWWHHHH switches to that mode 40 s after start,
	// through setDisplayMode, then has IOGraphics resense the display
	int want = 0;
	if (PE_parse_boot_argn("pdfb_switch", &want, sizeof(want)) && want > 0) {
		struct pd_drm_fb_mode mode;
		for (int i = 0; i < pd_drm_fb->mode_count(fDisplay); i++) {
			if (pd_drm_fb->get_mode(fDisplay, i, &mode) == 0 && (int)mode.width == want / 10000 &&
			    (int)mode.height == want % 10000) {
				fSwitchTo = i + 1;
				break;
			}
		}
		if (fSwitchTo != 0) {
			uint64_t deadline;
			fSwitchCall = thread_call_allocate(switchTest, this);
			clock_interval_to_deadline(40, kSecondScale, &deadline);
			thread_call_enter_delayed(fSwitchCall, deadline);
		}
	}
	return true;
}

void
PDDRMFramebuffer::switchTest(thread_call_param_t param, thread_call_param_t)
{
	PDDRMFramebuffer *self = (PDDRMFramebuffer *)param;

	IOLog("PDDRMFramebuffer: switch test to mode %d\n", self->fSwitchTo);
	if (self->setDisplayMode(self->fSwitchTo, kDepth) == kIOReturnSuccess &&
	    self->fConnectProc != NULL)
		self->fConnectProc(self->fConnectTarget, self->fConnectRef);
}

void
PDDRMFramebuffer::stop(IOService *provider)
{
	if (fSwitchCall != NULL) {
		thread_call_cancel_wait(fSwitchCall);
		thread_call_free(fSwitchCall);
		fSwitchCall = NULL;
	}
	if (fDisplay == 0)
		panicConsoleForget();
	if (pd_drm_fb != NULL) {
		pd_drm_fb->changed_context[fDisplay] = NULL;
		// the buffers belong to the display client, display 0 hands them all back
		if (fDisplay == 0)
			pd_drm_fb->release();
	}
	IOFramebuffer::stop(provider);
}

// display 0 makes a framebuffer for every lit display that has none yet, on the same gpu
void
PDDRMFramebuffer::spawnDisplays()
{
	for (int i = 1; i < pd_drm_fb->display_count() && i < PD_DRM_FB_MAX_DISPLAYS; i++) {
		struct pd_drm_fb_info info;

		if (pd_drm_fb->changed_context[i] != NULL || pd_drm_fb->on_screen(i, &info) != 0)
			continue;

		PDDRMFramebuffer *fb = OSTypeAlloc(PDDRMFramebuffer);

		if (fb == NULL || !fb->init()) {
			OSSafeReleaseNULL(fb);
			continue;
		}
		fb->setProperty("PDDRMDisplay", i, 32);
		if (!fb->attach(fProvider))
			PDDRM_FB_LOG("PDDRMFramebuffer: display %d could not attach\n", i);
		else if (!fb->start(fProvider)) {
			PDDRM_FB_LOG("PDDRMFramebuffer: display %d did not start\n", i);
			fb->detach(fProvider);
		}
		fb->release();
	}
}

// the client re-probed after a connector change and lit the preferred mode
void
PDDRMFramebuffer::displayChanged(void *context)
{
	PDDRMFramebuffer *self = (PDDRMFramebuffer *)context;
	struct pd_drm_fb_mode mode;

	if (pd_drm_fb->on_screen(self->fDisplay, &self->fInfo) != 0) {
		bzero(&self->fInfo, sizeof(self->fInfo));
		IOLog("PDDRMFramebuffer: display %d went dark\n", self->fDisplay);
	} else if (pd_drm_fb->get_mode(self->fDisplay, 0, &mode) == 0) {
		IOLog("PDDRMFramebuffer: display %d changed, now %ux%u@%u\n", self->fDisplay, mode.width,
			mode.height, mode.refresh);
	}
	self->fMode = 1;
	self->panicConsoleShow(-1);
	self->publishModes();
	self->panelRelit();
	self->publishPanel();
	if (self->fConnectProc != NULL)
		self->fConnectProc(self->fConnectTarget, self->fConnectRef);
	// a monitor that was plugged in gets its framebuffer
	if (self->fDisplay == 0)
		self->spawnDisplays();
}

void
PDDRMFramebuffer::panicConsoleShow(int index)
{
	struct pd_drm_fb_info info;
	IOMemoryDescriptor *md = NULL;
	IOMemoryMap *map = NULL, *old = NULL;
	uint64_t key = 0, phys;
	IOByteCount size;
	unsigned i;

	if (fDisplay != 0 || pd_drm_fb == NULL || pd_panic_lock == NULL || pd_drm_console_back)
		return;
	IOLockLock(pd_panic_lock);
	// nothing on screen we know of means no panic console rather than a stale one
	vc_panic_console_set(0, 0, 0, 0, 0);
	if (pd_drm_fb->on_screen(fDisplay, &info) != 0 || info.width == 0 || info.height == 0)
		goto out;
	size = (IOByteCount)info.pitch * info.height;
	if (index >= 0 && pd_drm_fb->buffer_memory != NULL) {
		// the descriptor comes with a reference for the caller
		md = static_cast<IOMemoryDescriptor *>(pd_drm_fb->buffer_memory(fDisplay, index));
		if (md == NULL)
			goto out;
		key = (uintptr_t)md;
	} else if (index >= 0) {
		if (pd_drm_fb->buffer(fDisplay, index, &phys) != 0)
			goto out;
		key = phys;
	} else
		key = info.phys;
	if (key == 0)
		goto out;

	for (i = 0; i < kPDPanicMaps; i++) {
		if (pd_panic_maps[i].map != NULL && pd_panic_maps[i].key == key &&
		    pd_panic_maps[i].map->getLength() >= size) {
			map = pd_panic_maps[i].map;
			break;
		}
	}
	if (map == NULL) {
		if (md == NULL) {
			IODeviceMemory *dm = IODeviceMemory::withRange(key, size);
			if (dm == NULL)
				goto out;
			map = dm->map(kIOMapAnywhere | kIOMapWriteCombineCache);
			dm->release();
		} else if (md->getLength() >= size)
			map = md->map(kIOMapAnywhere | kIOMapWriteCombineCache);
		if (map == NULL)
			goto out;
		i = pd_panic_next++ % kPDPanicMaps;
		old = pd_panic_maps[i].map;
		pd_panic_maps[i].key = key;
		pd_panic_maps[i].map = map;
	}
	// the scanout is XRGB8888, which the console writes as 32 bit pixels
	vc_panic_console_set((vm_offset_t)map->getVirtualAddress(), info.width, info.height,
		info.pitch, 32);
out:
	IOLockUnlock(pd_panic_lock);
	// the console no longer points at an evicted map, so it can go
	OSSafeReleaseNULL(old);
	OSSafeReleaseNULL(md);
}

void
PDDRMFramebuffer::panicConsoleForget()
{
	if (pd_panic_lock == NULL)
		return;
	IOLockLock(pd_panic_lock);
	vc_panic_console_set(0, 0, 0, 0, 0);
	for (unsigned i = 0; i < kPDPanicMaps; i++) {
		OSSafeReleaseNULL(pd_panic_maps[i].map);
		pd_panic_maps[i].key = 0;
	}
	IOLockUnlock(pd_panic_lock);
}

// the display shows the buffer that lit it again and the kernel's text console draws there
void
PDDRMFramebuffer::restoreConsole()
{
	IOPlatformExpert *pe = getPlatform();
	struct pd_drm_fb_info info;
	uint64_t sequence, ns;
	PE_Video video;

	if (pe == NULL || pd_drm_fb == NULL || pd_drm_console_back)
		return;
	pd_drm_console_back = true;
	vc_panic_console_set(0, 0, 0, 0, 0);
	// the shutdown messages need a lit screen
	if (pd_drm_fb->set_power != NULL && pd_drm_fb->get_power != NULL && !pd_drm_fb->get_power(fDisplay))
		(void)pd_drm_fb->set_power(fDisplay, 1);
	if (pd_drm_fb->cursor_image)
		(void)pd_drm_fb->cursor_image(fDisplay, NULL, 0, 0);
	if (pd_drm_fb->restore_console)
		(void)pd_drm_fb->restore_console(fDisplay);
	else
		(void)pd_drm_fb->flip(fDisplay, 0, &sequence, &ns);
	if (pd_drm_fb->on_screen(fDisplay, &info) != 0 || info.phys == 0)
		return;

	bzero(&video, sizeof(video));
	// bit 0 marks a physical address, the console maps it itself
	video.v_baseAddr = (unsigned long)info.phys | 1;
	video.v_rowBytes = info.pitch;
	video.v_width = info.width;
	video.v_height = info.height;
	video.v_depth = 32;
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
	IOLog("PDDRMFramebuffer: the text console has the screen back on display %d\n", fDisplay);
}

IOReturn
PDDRMFramebuffer::setAttribute(IOSelect attribute, uintptr_t value)
{
	if (attribute == kIOSystemPowerAttribute &&
	    (value == kIOMessageSystemPagingOff || value == kIOMessageSystemWillPowerOff ||
	     value == kIOMessageSystemWillRestart)) {
		// the console lives on the first display
		if (fDisplay == 0)
			restoreConsole();
		return kIOReturnSuccess;
	}
	return IOFramebuffer::setAttribute(attribute, value);
}

IOReturn
PDDRMFramebuffer::registerForInterruptType(IOSelect interruptType, IOFBInterruptProc proc,
	OSObject *target, void *ref, void **interruptRef)
{
	if (interruptType != kIOFBConnectInterruptType)
		return kIOReturnUnsupported;
	fConnectProc = proc;
	fConnectTarget = target;
	fConnectRef = ref;
	*interruptRef = (void *)&fConnectProc;
	return kIOReturnSuccess;
}

IOReturn
PDDRMFramebuffer::unregisterInterrupt(void *interruptRef)
{
	if (interruptRef != (void *)&fConnectProc)
		return kIOReturnBadArgument;
	fConnectProc = NULL;
	return kIOReturnSuccess;
}

IOReturn
PDDRMFramebuffer::enableController()
{
	return kIOReturnSuccess;
}

const char *
PDDRMFramebuffer::getPixelFormats()
{
	return IO32BitDirectPixels;
}

IOReturn
PDDRMFramebuffer::getCurrentDisplayMode(IODisplayModeID *displayMode, IOIndex *depth)
{
	*displayMode = fMode;
	*depth = kDepth;
	return kIOReturnSuccess;
}

IOReturn
PDDRMFramebuffer::setDisplayMode(IODisplayModeID displayMode, IOIndex depth)
{
	if (depth != kDepth || displayMode < 1 || displayMode > pd_drm_fb->mode_count(fDisplay))
		return kIOReturnUnsupportedMode;
	if (displayMode == fMode)
		return kIOReturnSuccess;

	struct pd_drm_fb_info info;
	int error = pd_drm_fb->set_mode(fDisplay, (int)displayMode - 1, &info);
	if (error != 0) {
		IOLog("PDDRMFramebuffer: mode %d failed (%d)\n", (int)displayMode, error);
		return kIOReturnError;
	}
	fInfo = info;
	fMode = displayMode;
	panicConsoleShow(-1);
	IOLog("PDDRMFramebuffer: mode %d is %ux%u@%u at phys 0x%llx\n", (int)displayMode,
		fInfo.width, fInfo.height, fInfo.refresh, fInfo.phys);
	publishModes();
	panelRelit();
	return kIOReturnSuccess;
}

static void
pd_dict_set_number(OSDictionary *dict, const char *key, uint64_t value)
{
	OSNumber *number = OSNumber::withNumber(value, 64);

	if (number != NULL) {
		dict->setObject(key, number);
		number->release();
	}
}

IOReturn
PDDRMFramebuffer::panelGetLevel(void *context, uint32_t *level, uint32_t *minimum, uint32_t *maximum)
{
	return pd_drm_fb->get_brightness(((PDDRMFramebuffer *)context)->fDisplay, level, minimum, maximum) == 0 ?
		kIOReturnSuccess : kIOReturnError;
}

IOReturn
PDDRMFramebuffer::panelSetLevel(void *context, uint32_t level)
{
	return pd_drm_fb->set_brightness(((PDDRMFramebuffer *)context)->fDisplay, level) == 0 ?
		kIOReturnSuccess : kIOReturnError;
}

IOReturn
PDDRMFramebuffer::panelSetPower(void *context, bool on)
{
	int error = pd_drm_fb->set_power(((PDDRMFramebuffer *)context)->fDisplay, on);

	return error == 0 ? kIOReturnSuccess : error == -ENOTSUP ? kIOReturnUnsupported : kIOReturnIOError;
}

// the nub the brightness command, the desktop and the keys use, for a built-in screen
void
PDDRMFramebuffer::publishPanel()
{
	struct pd_drm_fb_connector connector;

	if (fPanel != NULL || pd_drm_fb->connector == NULL || pd_drm_fb->connector(fDisplay, &connector) != 0 ||
	    !connector.internal)
		return;
	fPanelOps.getLevel = pd_drm_fb->get_brightness != NULL ? panelGetLevel : NULL;
	fPanelOps.setLevel = pd_drm_fb->set_brightness != NULL ? panelSetLevel : NULL;
	fPanelOps.setPower = pd_drm_fb->set_power != NULL ? panelSetPower : NULL;
	fPanel = PDDisplayPanel::publish(this, &fPanelOps, this, "driver", kPDDisplayPanelPriorityDriver);
}

// a mode change or a new monitor lights a panel that was off
void
PDDRMFramebuffer::panelRelit()
{
	if (fPanel != NULL && pd_drm_fb->get_power != NULL)
		fPanel->powerChanged(pd_drm_fb->get_power(fDisplay) != 0);
}

IOReturn
PDDRMFramebuffer::userSetPower(uint64_t enabled)
{
	if (!pd_drm_fb->set_power)
		return kIOReturnUnsupported;
	if (enabled > 2)
		return kIOReturnBadArgument;
	if (fPanel != NULL) {
		IOReturn ret = fPanel->setPower(enabled == 1);
		if (enabled == 2 && ret == kIOReturnSuccess) {
			IOSleep(2000);
			ret = fPanel->setPower(true);
		}
		return ret;
	}
	int result = pd_drm_fb->set_power(fDisplay, enabled == 1);
	if (enabled == 2 && result == 0) {
		IOSleep(2000);
		result = pd_drm_fb->set_power(fDisplay, 1);
		if (result != 0)
			result = pd_drm_fb->set_power(fDisplay, 1);
	}
	if (result == -ENOTSUP)
		return kIOReturnUnsupported;
	return result == 0 ? kIOReturnSuccess : kIOReturnIOError;
}

// PDDisplayModes: one dictionary per mode, ID as setDisplayMode takes it. IODisplayEDID: what the
// connector reads now, an override included
void
PDDRMFramebuffer::publishModes()
{
	int count = pd_drm_fb->mode_count(fDisplay);
	OSArray *modes = OSArray::withCapacity(count > 0 ? count : 1);

	if (modes == NULL)
		return;
	for (int i = 0; i < count; i++) {
		struct pd_drm_fb_mode mode;
		OSDictionary *dict;

		bzero(&mode, sizeof(mode));
		if (pd_drm_fb->get_mode(fDisplay, i, &mode) != 0 || (dict = OSDictionary::withCapacity(16)) == NULL)
			continue;
		pd_dict_set_number(dict, "ID", i + 1);
		pd_dict_set_number(dict, "Width", mode.width);
		pd_dict_set_number(dict, "Height", mode.height);
		pd_dict_set_number(dict, "RefreshMilliHz", mode.refresh_mhz != 0 ? mode.refresh_mhz : mode.refresh * 1000);
		dict->setObject("Preferred", mode.preferred ? kOSBooleanTrue : kOSBooleanFalse);
		dict->setObject("Current", i + 1 == fMode ? kOSBooleanTrue : kOSBooleanFalse);
		if (mode.clock_khz != 0) {
			pd_dict_set_number(dict, "PixelClockKHz", mode.clock_khz);
			pd_dict_set_number(dict, "HSyncStart", mode.hsync_start);
			pd_dict_set_number(dict, "HSyncEnd", mode.hsync_end);
			pd_dict_set_number(dict, "HTotal", mode.htotal);
			pd_dict_set_number(dict, "VSyncStart", mode.vsync_start);
			pd_dict_set_number(dict, "VSyncEnd", mode.vsync_end);
			pd_dict_set_number(dict, "VTotal", mode.vtotal);
			pd_dict_set_number(dict, "Flags", mode.flags);
		}
		modes->setObject(dict);
		dict->release();
	}
	setProperty("PDDisplayModes", modes);
	modes->release();
	setProperty("PDDisplayModeControl", (pd_drm_fb->add_mode != NULL || count > 1) ? "drm" : "drm-fixed");

	struct pd_drm_fb_connector connector;
	bzero(&connector, sizeof(connector));
	if (pd_drm_fb->connector != NULL && pd_drm_fb->connector(fDisplay, &connector) == 0 && connector.name[0] != 0)
		setProperty("PDDisplayConnectorName", connector.name);

	if (pd_drm_fb->edid != NULL) {
		uint32_t size = 4096;
		void *buf = IOMalloc(size);
		int len = buf != NULL ? pd_drm_fb->edid(fDisplay, buf, size) : -1;
		if (len > 0) {
			OSData *data = OSData::withBytes(buf, (unsigned int)len);
			if (data != NULL) {
				setProperty("IODisplayEDID", data);
				data->release();
			}
		} else if (len == 0) {
			removeProperty("IODisplayEDID");
		}
		if (buf != NULL)
			IOFree(buf, size);
	}
}

IOReturn
PDDRMFramebuffer::userSetMode(IODisplayModeID displayMode)
{
	IOReturn ret = setDisplayMode(displayMode, kDepth);

	if (ret == kIOReturnSuccess && fConnectProc != NULL)
		fConnectProc(fConnectTarget, fConnectRef);
	return ret;
}

IOReturn
PDDRMFramebuffer::userAddMode(const struct pd_drm_fb_mode *timing, IODisplayModeID *displayMode)
{
	if (pd_drm_fb->add_mode == NULL)
		return kIOReturnUnsupported;
	int index = pd_drm_fb->add_mode(fDisplay, timing);
	if (index < 0) {
		IOLog("PDDRMFramebuffer: display %d refused a custom mode (%d)\n", fDisplay, index);
		return index == -22 ? kIOReturnBadArgument : kIOReturnError;
	}
	*displayMode = index + 1;
	publishModes();
	return kIOReturnSuccess;
}

// the probe that follows reports back through displayChanged, which publishes the new modes
IOReturn
PDDRMFramebuffer::userSetEDID(const void *data, uint32_t size)
{
	if (pd_drm_fb->set_edid == NULL)
		return kIOReturnUnsupported;
	int error = pd_drm_fb->set_edid(fDisplay, data, size);
	if (error != 0) {
		IOLog("PDDRMFramebuffer: display %d EDID override failed (%d)\n", fDisplay, error);
		return error == -22 ? kIOReturnBadArgument : kIOReturnError;
	}
	return kIOReturnSuccess;
}

IODeviceMemory *
PDDRMFramebuffer::getApertureRange(IOPixelAperture aperture)
{
	if (aperture != kIOFBSystemAperture)
		return NULL;
	return IODeviceMemory::withRange(fInfo.phys, (IOPhysicalLength)fInfo.pitch * fInfo.height);
}

IODeviceMemory *
PDDRMFramebuffer::getVRAMRange(void)
{
	return getApertureRange(kIOFBSystemAperture);
}

IOReturn
PDDRMFramebuffer::getInformationForDisplayMode(IODisplayModeID displayMode,
	IODisplayModeInformation *info)
{
	struct pd_drm_fb_mode mode;

	bzero(&mode, sizeof(mode));
	if (pd_drm_fb->get_mode(fDisplay, (int)displayMode - 1, &mode) != 0)
		return kIOReturnUnsupportedMode;
	bzero(info, sizeof(*info));
	info->nominalWidth = mode.width;
	info->nominalHeight = mode.height;
	// 16.16 Hz, exact when the driver gives the refresh in mHz
	info->refreshRate = mode.refresh_mhz != 0 ? (UInt32)(((uint64_t)mode.refresh_mhz << 16) / 1000) :
		mode.refresh << 16;
	info->maxDepthIndex = kDepth;
	return kIOReturnSuccess;
}

UInt64
PDDRMFramebuffer::getPixelFormatsForDisplayMode(IODisplayModeID displayMode, IOIndex depth)
{
	return 0;
}

IOReturn
PDDRMFramebuffer::getPixelInformation(IODisplayModeID displayMode, IOIndex depth,
	IOPixelAperture aperture, IOPixelInformation *info)
{
	struct pd_drm_fb_mode mode;

	if (aperture != kIOFBSystemAperture || depth != kDepth ||
	    pd_drm_fb->get_mode(fDisplay, (int)displayMode - 1, &mode) != 0)
		return kIOReturnUnsupportedMode;

	// XRGB8888, which is 32 bit direct pixels in memory order b, g, r, x. The
	// client's buffers are packed, so the pitch follows from the width.
	bzero(info, sizeof(*info));
	info->activeWidth = mode.width;
	info->activeHeight = mode.height;
	info->bytesPerRow = mode.width * 4;
	// the lit mode draws in the area all displays share, which can be smaller than the mode
	if (displayMode == fMode) {
		info->activeWidth = fInfo.width;
		info->activeHeight = fInfo.height;
		info->bytesPerRow = fInfo.pitch;
	}
	strlcpy(info->pixelFormat, IO32BitDirectPixels, sizeof(info->pixelFormat));
	info->pixelType = kIORGBDirectPixels;
	info->componentMasks[0] = 0x00ff0000;
	info->componentMasks[1] = 0x0000ff00;
	info->componentMasks[2] = 0x000000ff;
	info->bitsPerPixel = 32;
	info->componentCount = 3;
	info->bitsPerComponent = 8;
	return kIOReturnSuccess;
}

IOReturn
PDDRMFramebuffer::getDisplayModes(IODisplayModeID *allDisplayModes)
{
	int count = pd_drm_fb->mode_count(fDisplay);

	for (int i = 0; i < count; i++)
		allDisplayModes[i] = i + 1;
	return kIOReturnSuccess;
}

IOItemCount
PDDRMFramebuffer::getDisplayModeCount(void)
{
	return pd_drm_fb->mode_count(fDisplay);
}

// the presenter (type kPDDRMPresenterType): a compositor draws into the mapped back buffer
// of a flip pair (memory types 0 and 1) and flips it at the next vblank, which stops tearing
#define kPDDRMPresenterType	'pdpf'

enum {
	kPDDRMPresenterGetInfo = 0,	// out: width, height, pitch, buffer count
	kPDDRMPresenterFlip = 1,	// in: buffer, out: vblank sequence, time in ns
	kPDDRMPresenterExport = 2,	// in: buffer, out: a dma-buf fd of the caller
	kPDDRMPresenterExportFileport = 3,	// another presenter's method, unsupported here
	kPDDRMPresenterAcquire = 4,	// in: buffer, waits until the last flip is on screen
	kPDDRMPresenterCancel = 5,	// in: buffer, nothing to give back here
	kPDDRMPresenterCursorImage = 6,	// in: width, height, struct: ARGB8888 premultiplied pixels,
					// pitch width * 4; a zero size removes the cursor
	kPDDRMPresenterCursorMove = 7,	// in: x, y of the image's top left, signed
	kPDDRMPresenterTryAcquire = 8,	// in: buffer, checks whether the previous flip completed
	kPDDRMPresenterMethodCount
};

// the largest cursor image a presenter takes
#define kPDDRMPresenterCursorMax	64

class PDDRMPresenter : public IOUserClient
{
	OSDeclareDefaultStructors(PDDRMPresenter);

	PDDRMFramebuffer *fFramebuffer;

	static IOReturn getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn flip(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn exportBuffer(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn unsupported(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn acquire(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn tryAcquire(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn cancel(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn cursorImage(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn cursorMove(OSObject *target, void *reference, IOExternalMethodArguments *args);

public:
	bool start(IOService *provider) override;
	IOReturn clientClose(void) override;
	IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options,
		IOMemoryDescriptor **memory) override;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
		IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;
};

OSDefineMetaClassAndStructors(PDDRMPresenter, IOUserClient);

bool
PDDRMPresenter::start(IOService *provider)
{
	fFramebuffer = OSDynamicCast(PDDRMFramebuffer, provider);
	if (fFramebuffer == NULL || !IOUserClient::start(provider))
		return false;
	IOLog("PDDRMFramebuffer: presenter opened\n");
	return true;
}

// whatever the presenter left on screen, the console's buffer comes back
IOReturn
PDDRMPresenter::clientClose(void)
{
	uint64_t sequence, ns;

	int error = 0;
	// a cursor the presenter left would stay over the console
	if (pd_drm_fb && pd_drm_fb->cursor_image)
		(void)pd_drm_fb->cursor_image(fFramebuffer->display(), NULL, 0, 0);
	if (pd_drm_fb && pd_drm_fb->wait_flip)
		(void)pd_drm_fb->wait_flip(fFramebuffer->display());
	if (pd_drm_fb && pd_drm_fb->restore_console)
		error = pd_drm_fb->restore_console(fFramebuffer->display());
	else if (pd_drm_fb != NULL)
		pd_drm_fb->flip(fFramebuffer->display(), 0, &sequence, &ns);
	fFramebuffer->panicConsoleShow(pd_drm_fb && pd_drm_fb->restore_console ? -1 : 0);
	terminate();
	return error ? kIOReturnIOError : kIOReturnSuccess;
}

IOReturn
PDDRMPresenter::clientMemoryForType(UInt32 type, IOOptionBits *options,
	IOMemoryDescriptor **memory)
{
	struct pd_drm_fb_info info;
	uint64_t phys;

	if (pd_drm_fb && type <= 1 && pd_drm_fb->buffer_memory) {
		*options = kIOMapWriteCombineCache;
		*memory = static_cast<IOMemoryDescriptor *>(pd_drm_fb->buffer_memory(fFramebuffer->display(), type));
		return *memory ? kIOReturnSuccess : kIOReturnNoMemory;
	}
	if (pd_drm_fb == NULL || type > 1 || pd_drm_fb->on_screen(fFramebuffer->display(), &info) != 0 ||
	    pd_drm_fb->buffer(fFramebuffer->display(), (int)type, &phys) != 0)
		return kIOReturnBadArgument;
	*memory = IODeviceMemory::withRange(phys, (IOPhysicalLength)info.pitch * info.height);
	*options = kIOMapWriteCombineCache;
	return *memory != NULL ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn
PDDRMPresenter::getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	struct pd_drm_fb_info info;
	int display = ((PDDRMPresenter *)target)->fFramebuffer->display();

	if (pd_drm_fb->on_screen(display, &info) != 0)
		return kIOReturnNotReady;
	args->scalarOutput[0] = info.width;
	args->scalarOutput[1] = info.height;
	args->scalarOutput[2] = info.pitch;
	args->scalarOutput[3] = 2;
	return kIOReturnSuccess;
}

IOReturn
PDDRMPresenter::flip(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	uint64_t sequence, ns;

	static uint64_t sFlips, sLastNs;

	int display = ((PDDRMPresenter *)target)->fFramebuffer->display();

	if (pd_drm_console_back)
		return kIOReturnNotReady;
	// -EAGAIN: the display cannot show a frame now (the panel is off). The client tries again later
	int error = pd_drm_fb->flip(display, (int)args->scalarInput[0], &sequence, &ns);
	if (error == -EAGAIN)
		return kIOReturnNotReady;
	if (error != 0) {
		static uint64_t sRefused;

		if (++sRefused <= 5 || sRefused % 1000 == 0)
			IOLog("PDDRMFramebuffer: flip to buffer %llu refused with %d, number %llu\n",
				args->scalarInput[0], error, sRefused);
		return error == -EBUSY ? kIOReturnBusy : kIOReturnError;
	}
	// a panic draws into the buffer this flip put on screen
	((PDDRMPresenter *)target)->fFramebuffer->panicConsoleShow((int)args->scalarInput[0]);
	// a sign of life: the first flips, then one line per thousand
	if (++sFlips <= 3 || sFlips % 1000 == 0)
		IOLog("PDDRMFramebuffer: flip %llu to buffer %llu at vblank %llu, %llu us after the last\n",
			sFlips, args->scalarInput[0], sequence, sLastNs != 0 ? (ns - sLastNs) / 1000 : 0);
	sLastNs = ns;
	args->scalarOutput[0] = sequence;
	args->scalarOutput[1] = ns;
	return kIOReturnSuccess;
}

IOReturn
PDDRMPresenter::exportBuffer(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	int fd;

	if (pd_drm_fb->export_fd == NULL || args->scalarInput[0] > 1)
		return kIOReturnUnsupported;
	int ret = pd_drm_fb->export_fd(((PDDRMPresenter *)target)->fFramebuffer->display(),
		(int)args->scalarInput[0], &fd);
	if (ret != 0) {
		IOLog("PDDRMFramebuffer: exporting buffer %llu failed (%d)\n", args->scalarInput[0], ret);
		return kIOReturnError;
	}
	args->scalarOutput[0] = (uint64_t)fd;
	return kIOReturnSuccess;
}

IOReturn
PDDRMPresenter::unsupported(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	return kIOReturnUnsupported;
}

// a flip returns before its vblank, so the buffer it replaced may still be on screen until then
IOReturn
PDDRMPresenter::acquire(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	if (args->scalarInput[0] > 1)
		return kIOReturnBadArgument;
	if (pd_drm_fb->wait_flip == NULL)
		return kIOReturnSuccess;
	return pd_drm_fb->wait_flip(((PDDRMPresenter *)target)->fFramebuffer->display()) == 0 ?
		kIOReturnSuccess : kIOReturnBusy;
}

IOReturn
PDDRMPresenter::tryAcquire(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	if (args->scalarInput[0] > 1)
		return kIOReturnBadArgument;
	if (pd_drm_fb->try_wait_flip == NULL)
		return kIOReturnUnsupported;
	int ret = pd_drm_fb->try_wait_flip(((PDDRMPresenter *)target)->fFramebuffer->display());
	return ret == 0 ? kIOReturnSuccess : ret == -EBUSY ? kIOReturnBusy : kIOReturnIOError;
}

IOReturn
PDDRMPresenter::cancel(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	return args->scalarInput[0] > 1 ? kIOReturnBadArgument : kIOReturnSuccess;
}

// the pixels come inline up to 4 KB and in a memory descriptor above that
IOReturn
PDDRMPresenter::cursorImage(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	if (pd_drm_fb->cursor_image == NULL || pd_drm_console_back)
		return kIOReturnUnsupported;
	uint64_t width = args->scalarInput[0], height = args->scalarInput[1];
	int display = ((PDDRMPresenter *)target)->fFramebuffer->display();
	if (width == 0 || height == 0)
		return pd_drm_fb->cursor_image(display, NULL, 0, 0) ? kIOReturnError : kIOReturnSuccess;
	if (width > kPDDRMPresenterCursorMax || height > kPDDRMPresenterCursorMax)
		return kIOReturnBadArgument;
	IOByteCount bytes = (IOByteCount)(width * height * 4);
	IOMemoryDescriptor *descriptor = args->structureInputDescriptor;
	if ((descriptor ? descriptor->getLength() : args->structureInputSize) != bytes)
		return kIOReturnBadArgument;
	const uint32_t *pixels = (const uint32_t *)args->structureInput;
	void *copy = NULL;
	if (descriptor != NULL) {
		copy = IOMalloc(bytes);
		if (copy == NULL)
			return kIOReturnNoMemory;
		IOReturn ret = descriptor->prepare(kIODirectionOut);
		if (ret == kIOReturnSuccess) {
			if (descriptor->readBytes(0, copy, bytes) != bytes)
				ret = kIOReturnVMError;
			descriptor->complete(kIODirectionOut);
		}
		if (ret != kIOReturnSuccess) {
			IOFree(copy, bytes);
			return ret;
		}
		pixels = (const uint32_t *)copy;
	}
	int error = pd_drm_fb->cursor_image(display, pixels, (uint32_t)width, (uint32_t)height);
	if (copy != NULL)
		IOFree(copy, bytes);
	return error ? kIOReturnError : kIOReturnSuccess;
}

IOReturn
PDDRMPresenter::cursorMove(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	if (pd_drm_fb->cursor_move == NULL || pd_drm_console_back)
		return kIOReturnUnsupported;
	int64_t x = (int64_t)args->scalarInput[0], y = (int64_t)args->scalarInput[1];
	if (x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX)
		return kIOReturnBadArgument;
	return pd_drm_fb->cursor_move(((PDDRMPresenter *)target)->fFramebuffer->display(),
		(int32_t)x, (int32_t)y) ? kIOReturnError : kIOReturnSuccess;
}

IOReturn
PDDRMPresenter::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
	IOExternalMethodDispatch *dispatch, OSObject *target, void *reference)
{
	static const IOExternalMethodDispatch methods[kPDDRMPresenterMethodCount] = {
		{ &PDDRMPresenter::getInfo, 0, 0, 4, 0 },
		{ &PDDRMPresenter::flip, 1, 0, 2, 0 },
		{ &PDDRMPresenter::exportBuffer, 1, 0, 1, 0 },
		{ &PDDRMPresenter::unsupported, kIOUCVariableStructureSize, kIOUCVariableStructureSize,
		  kIOUCVariableStructureSize, kIOUCVariableStructureSize },
		{ &PDDRMPresenter::acquire, 1, 0, 0, 0 },
		{ &PDDRMPresenter::cancel, 1, 0, 0, 0 },
		{ &PDDRMPresenter::cursorImage, 2, kIOUCVariableStructureSize, 0, 0 },
		{ &PDDRMPresenter::cursorMove, 2, 0, 0, 0 },
		{ &PDDRMPresenter::tryAcquire, 1, 0, 0, 0 },
	};

	if (selector >= kPDDRMPresenterMethodCount || pd_drm_fb == NULL)
		return kIOReturnBadArgument;
	return IOUserClient::externalMethod(selector, args,
		(IOExternalMethodDispatch *)&methods[selector], this, reference);
}

// the mode client (type kPDDRMModeClientType) for displaymode: switches modes, adds custom ones and
// sets an EDID override. Anyone may switch modes, as on macOS, adding modes and EDIDs takes an
// administrator. The list itself is in the PDDisplayModes property
#define kPDDRMModeClientType	'pddm'

enum {
	kPDDRMModeSet = 0,		// in: mode ID
	kPDDRMModeAdd = 1,		// struct in: pd_drm_fb_mode, out: the new mode's ID
	kPDDRMModeSetEDID = 2,		// struct in: the EDID, empty for the monitor's own
	kPDDRMModeUnused = 3,		// was the brightness, now PDDisplayPanel's
	kPDDRMModeSetPower = 4,		// in: 0 off, 1 on, 2 timed off and wake
	kPDDRMModeMethodCount
};

class PDDRMModeClient : public IOUserClient
{
	OSDeclareDefaultStructors(PDDRMModeClient);

	PDDRMFramebuffer *fFramebuffer;
	bool fAdmin;

	static IOReturn setMode(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn addMode(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn setEDID(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn setPower(OSObject *target, void *reference, IOExternalMethodArguments *args);

public:
	void setAdmin(bool admin) { fAdmin = admin; }
	bool start(IOService *provider) override;
	IOReturn clientClose(void) override;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
		IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;
};

OSDefineMetaClassAndStructors(PDDRMModeClient, IOUserClient);

bool
PDDRMModeClient::start(IOService *provider)
{
	fFramebuffer = OSDynamicCast(PDDRMFramebuffer, provider);
	return fFramebuffer != NULL && IOUserClient::start(provider);
}

IOReturn
PDDRMModeClient::clientClose(void)
{
	terminate();
	return kIOReturnSuccess;
}

IOReturn
PDDRMModeClient::setMode(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	return ((PDDRMModeClient *)target)->fFramebuffer->userSetMode((IODisplayModeID)args->scalarInput[0]);
}

IOReturn
PDDRMModeClient::addMode(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	struct pd_drm_fb_mode timing;
	IODisplayModeID id = 0;

	if (args->structureInputSize != sizeof(timing))
		return kIOReturnBadArgument;
	bcopy(args->structureInput, &timing, sizeof(timing));
	IOReturn ret = ((PDDRMModeClient *)target)->fFramebuffer->userAddMode(&timing, &id);
	args->scalarOutput[0] = (uint64_t)id;
	return ret;
}

// an EDID is 128 bytes a block, up to 4 KB comes inline
IOReturn
PDDRMModeClient::setEDID(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	if (args->structureInputDescriptor != NULL)
		return kIOReturnBadArgument;
	return ((PDDRMModeClient *)target)->fFramebuffer->userSetEDID(args->structureInput,
		args->structureInputSize);
}

IOReturn
PDDRMModeClient::setPower(OSObject *target, void *reference, IOExternalMethodArguments *args)
{
	return ((PDDRMModeClient *)target)->fFramebuffer->userSetPower(args->scalarInput[0]);
}

IOReturn
PDDRMModeClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
	IOExternalMethodDispatch *dispatch, OSObject *target, void *reference)
{
	static const IOExternalMethodDispatch methods[kPDDRMModeMethodCount] = {
		{ &PDDRMModeClient::setMode, 1, 0, 0, 0 },
		{ &PDDRMModeClient::addMode, 0, sizeof(struct pd_drm_fb_mode), 1, 0 },
		{ &PDDRMModeClient::setEDID, 0, kIOUCVariableStructureSize, 0, 0 },
		{ NULL, 0, 0, 0, 0 },
		{ &PDDRMModeClient::setPower, 1, 0, 0, 0 },
	};

	if (selector >= kPDDRMModeMethodCount || selector == kPDDRMModeUnused || pd_drm_fb == NULL)
		return kIOReturnBadArgument;
	if (selector != kPDDRMModeSet && !fAdmin)
		return kIOReturnNotPrivileged;
	return IOUserClient::externalMethod(selector, args,
		(IOExternalMethodDispatch *)&methods[selector], this, reference);
}

IOReturn
PDDRMFramebuffer::newUserClient(task_t owningTask, void *securityID, UInt32 type,
	IOUserClient **handler)
{
	if (type == kPDDRMModeClientType) {
		PDDRMModeClient *client = OSTypeAlloc(PDDRMModeClient);
		if (client == NULL)
			return kIOReturnNoMemory;
		client->setAdmin(IOUserClient::clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) ==
			kIOReturnSuccess);
		if (!client->initWithTask(owningTask, securityID, type) || !client->attach(this) ||
		    !client->start(this)) {
			client->detach(this);
			client->release();
			return kIOReturnError;
		}
		*handler = client;
		return kIOReturnSuccess;
	}
	if (type != kPDDRMPresenterType)
		return IOFramebuffer::newUserClient(owningTask, securityID, type, handler);

	PDDRMPresenter *client = OSTypeAlloc(PDDRMPresenter);
	if (client == NULL)
		return kIOReturnNoMemory;
	if (!client->initWithTask(owningTask, securityID, type) || !client->attach(this) ||
	    !client->start(this)) {
		client->detach(this);
		client->release();
		return kIOReturnError;
	}
	*handler = client;
	return kIOReturnSuccess;
}
