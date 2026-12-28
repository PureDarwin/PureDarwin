// PDDisplayPanel.cpp - the built-in screen's brightness and power, one nub whichever driver controls them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeysPrivate.h>
#include <IOKit/IOMessage.h>
#include <IOKit/graphics/PDDisplayPanel.h>
#include <libkern/OSAtomic.h>

OSDefineMetaClassAndStructors(PDDisplayPanel, IOService);

// a panel stays for good once it is published, so the input path can read this without a lock
#define kMaxPanels	4
static PDDisplayPanel *sPanels[kMaxPanels];
static volatile SInt32 sPanelCount;

// the key that ran the command, or a hand leaving the mouse, must not wake the screen it just turned off
#define kWakeGraceMs	1000
#define kRepeatDelayMs	400
#define kRepeatMs	70
// a release that got lost ends with the level at its limit and no endless timer
#define kMaxRepeats	40
// a laptop may report one press through its keyboard and through ACPI
#define kSamePressMs	100

class PDDisplayPanelClient : public IOUserClient
{
	OSDeclareDefaultStructors(PDDisplayPanelClient);

	PDDisplayPanel *fPanel;

	static IOReturn setLevel(OSObject *target, void *reference, IOExternalMethodArguments *args);
	static IOReturn setPower(OSObject *target, void *reference, IOExternalMethodArguments *args);

public:
	bool start(IOService *provider) override;
	IOReturn clientClose(void) override;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
		IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;
};

OSDefineMetaClassAndStructors(PDDisplayPanelClient, IOUserClient);

PDDisplayPanel *
PDDisplayPanel::publish(IOService *provider, const PDDisplayPanelOps *ops, void *context,
	const char *source, uint32_t priority)
{
	PDDisplayPanel *panel = OSTypeAlloc(PDDisplayPanel);

	if (panel == NULL || !panel->init()) {
		OSSafeReleaseNULL(panel);
		return NULL;
	}
	panel->fOps = ops;
	panel->fContext = context;
	panel->fSource = source;
	panel->fPriority = priority;
	if (!panel->attach(provider)) {
		panel->release();
		return NULL;
	}
	if (!panel->start(provider)) {
		panel->detach(provider);
		panel->release();
		return NULL;
	}
	return panel;
}

bool
PDDisplayPanel::start(IOService *provider)
{
	uint32_t hardware = 0;

	if (fOps == NULL || !IOService::start(provider))
		return false;
	fLock = IOLockAlloc();
	fWorkCall = thread_call_allocate(work, this);
	fRepeatCall = thread_call_allocate(repeat, this);
	if (fLock == NULL || fWorkCall == NULL || fRepeatCall == NULL)
		return false;

	fOn = true;
	fHasLevel = fOps->getLevel != NULL && fOps->setLevel != NULL &&
		fOps->getLevel(fContext, &hardware, &fMinimum, &fMaximum) == kIOReturnSuccess && fMaximum > fMinimum;
	if (!fHasLevel && fOps->setPower == NULL)
		return false;
	if (fHasLevel) {
		if (hardware < fMinimum)
			hardware = fMinimum;
		if (hardware > fMaximum)
			hardware = fMaximum;
		fLevel = (uint32_t)(((uint64_t)(hardware - fMinimum) * kPDDisplayPanelRange + (fMaximum - fMinimum) / 2) /
			(fMaximum - fMinimum));
	}

	setProperty("PanelSource", fSource);
	setProperty("PanelPriority", fPriority, 32);
	setProperty("PanelHasLevel", fHasLevel);
	setProperty("PanelCanPowerOff", fOps->setPower != NULL);
	setProperty("PanelRange", kPDDisplayPanelRange, 32);
	publishState();

	SInt32 slot = OSIncrementAtomic(&sPanelCount);
	if (slot >= kMaxPanels) {
		OSDecrementAtomic(&sPanelCount);
		return false;
	}
	retain();
	OSSynchronizeIO();
	sPanels[slot] = this;
	IOLog("PDDisplayPanel: %s panel, level %u in %u to %u, power %s\n", fSource, hardware, fMinimum, fMaximum,
		fOps->setPower != NULL ? "yes" : "no");
	registerService();
	return true;
}

void
PDDisplayPanel::free()
{
	if (fWorkCall != NULL)
		thread_call_free(fWorkCall);
	if (fRepeatCall != NULL)
		thread_call_free(fRepeatCall);
	if (fLock != NULL)
		IOLockFree(fLock);
	IOService::free();
}

void
PDDisplayPanel::publishState()
{
	setProperty("PanelLevel", fLevel, 32);
	setProperty("PanelOn", (bool)fOn);
	setProperty("PanelKeySeed", fKeySeed, 32);
	messageClients(kIOMessageServicePropertyChange);
}

// the panel that takes the level, or the power: the best driver that can do it
PDDisplayPanel *
PDDisplayPanel::best(bool level)
{
	PDDisplayPanel *found = NULL;

	for (int i = 0; i < kMaxPanels; i++) {
		PDDisplayPanel *p = sPanels[i];

		if (p == NULL || !(level ? p->fHasLevel : p->fOps->setPower != NULL))
			continue;
		if (found == NULL || p->fPriority > found->fPriority)
			found = p;
	}
	return found;
}

// fLock held
IOReturn
PDDisplayPanel::applyLevel(uint32_t level)
{
	uint32_t hardware = fMinimum + (uint32_t)(((uint64_t)level * (fMaximum - fMinimum) + kPDDisplayPanelRange / 2) /
		kPDDisplayPanelRange);

	return fOps->setLevel(fContext, hardware);
}

IOReturn
PDDisplayPanel::setLevel(uint32_t level)
{
	IOReturn ret = kIOReturnSuccess;

	if (!fHasLevel)
		return kIOReturnUnsupported;
	if (level > kPDDisplayPanelRange)
		return kIOReturnBadArgument;
	IOLockLock(fLock);
	// a dark panel gets its level when it comes back, some drivers would light the backlight for it
	if (fOn)
		ret = applyLevel(level);
	if (ret == kIOReturnSuccess)
		fLevel = level;
	IOLockUnlock(fLock);
	if (ret == kIOReturnSuccess)
		publishState();
	else
		IOLog("PDDisplayPanel: %s refused level %u (0x%x)\n", fSource, level, ret);
	return ret;
}

// fLock held
IOReturn
PDDisplayPanel::applyPower(bool on)
{
	IOReturn ret = fOps->setPower(fContext, on);
	uint64_t now;

	// nobody can see an error message on a dark screen, so on gets a second try
	if (ret != kIOReturnSuccess && on) {
		IOSleep(200);
		ret = fOps->setPower(fContext, on);
	}
	if (ret != kIOReturnSuccess)
		return ret;
	if (on && fHasLevel)
		(void)applyLevel(fLevel);
	clock_get_uptime(&now);
	if (!on)
		fOffTime = now;
	OSSynchronizeIO();
	fOn = on;
	return ret;
}

IOReturn
PDDisplayPanel::setPower(bool on)
{
	IOReturn ret = kIOReturnSuccess;

	if (fOps->setPower == NULL)
		return kIOReturnUnsupported;
	IOLockLock(fLock);
	bool changed = fOn != on;
	if (changed)
		ret = applyPower(on);
	IOLockUnlock(fLock);
	if (ret != kIOReturnSuccess)
		IOLog("PDDisplayPanel: %s could not turn the panel %s (0x%x)\n", fSource, on ? "on" : "off", ret);
	else if (changed) {
		IOLog("PDDisplayPanel: panel %s\n", on ? "on" : "off");
		publishState();
	}
	return ret;
}

void
PDDisplayPanel::powerChanged(bool on)
{
	IOLockLock(fLock);
	bool changed = fOn != on;
	if (changed) {
		uint64_t now;

		clock_get_uptime(&now);
		if (!on)
			fOffTime = now;
		fOn = on;
		if (on && fHasLevel)
			(void)applyLevel(fLevel);
	}
	IOLockUnlock(fLock);
	if (changed)
		publishState();
}

// from the input drivers for every event, so it does nothing but look while the screens are on
void
PDDisplayPanel::activity()
{
	for (int i = 0; i < kMaxPanels; i++) {
		PDDisplayPanel *p = sPanels[i];
		uint64_t now, grace;

		if (p == NULL || p->fOn)
			continue;
		clock_get_uptime(&now);
		clock_interval_to_absolutetime_interval(kWakeGraceMs, kMillisecondScale, &grace);
		if (now - p->fOffTime < grace)
			continue;
		if (OSCompareAndSwap(0, 1, &p->fWake))
			thread_call_enter(p->fWorkCall);
	}
}

void
PDDisplayPanel::brightnessKey(bool up, int state)
{
	PDDisplayPanel *p = best(true);

	if (state == 0) {
		if (p != NULL)
			p->fHeld = 0;
		return;
	}
	// on a dark screen the key only wakes it
	PDDisplayPanel *power = best(false);
	if (power != NULL && !power->fOn) {
		activity();
		return;
	}
	// a PS/2 keyboard repeats the press while the key is held
	if (p == NULL || (state == 1 && p->fHeld == (up ? 1 : -1)))
		return;

	static uint64_t sLast;
	static int sLastState;
	uint64_t now, same;
	clock_get_uptime(&now);
	clock_interval_to_absolutetime_interval(kSamePressMs, kMillisecondScale, &same);
	bool twice = state != sLastState && now - sLast < same;
	sLast = now;
	sLastState = state;
	if (twice)
		return;
	OSAddAtomic(up ? 1 : -1, &p->fSteps);
	thread_call_enter(p->fWorkCall);
	if (state == 1) {
		p->fHeld = up ? 1 : -1;
		p->fRepeats = 0;
		p->scheduleRepeat(kRepeatDelayMs);
	}
}

void
PDDisplayPanel::scheduleRepeat(uint32_t ms)
{
	uint64_t deadline;

	clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
	thread_call_enter_delayed(fRepeatCall, deadline);
}

void
PDDisplayPanel::repeat(thread_call_param_t param, thread_call_param_t)
{
	PDDisplayPanel *self = (PDDisplayPanel *)param;
	int held = self->fHeld;

	if (held == 0 || self->fRepeats >= kMaxRepeats) {
		self->fHeld = 0;
		return;
	}
	self->fRepeats = self->fRepeats + 1;
	OSAddAtomic(held, &self->fSteps);
	thread_call_enter(self->fWorkCall);
	self->scheduleRepeat(kRepeatMs);
}

void
PDDisplayPanel::work(thread_call_param_t param, thread_call_param_t)
{
	PDDisplayPanel *self = (PDDisplayPanel *)param;

	if (OSCompareAndSwap(1, 0, &self->fWake))
		(void)self->setPower(true);

	SInt32 steps = self->fSteps;
	OSAddAtomic(-steps, &self->fSteps);
	if (steps == 0 || !self->fHasLevel)
		return;

	// from a level between two steps the first press goes to the next one, close to a step counts as on it
	const int32_t size = kPDDisplayPanelRange / kPDDisplayPanelSteps;
	int32_t at = (int32_t)self->fLevel, step = (at + size / 2) / size, off = at - step * size;
	if (off > size / 4 && steps < 0)
		step++;
	else if (off < -size / 4 && steps > 0)
		step--;
	step += steps;
	if (step < 0)
		step = 0;
	if (step > kPDDisplayPanelSteps)
		step = kPDDisplayPanelSteps;
	// the seed changes even at the limit, so the desktop shows that the key was heard
	self->fKeySeed++;
	(void)self->setLevel((uint32_t)step * kPDDisplayPanelRange / kPDDisplayPanelSteps);
}

IOReturn
PDDisplayPanel::callPlatformFunction(const OSSymbol *name, bool wait, void *param1, void *param2, void *param3,
	void *param4)
{
	if (name->isEqualTo("PDPanelActivity")) {
		activity();
		return kIOReturnSuccess;
	}
	// the power button on a dark screen turns it on, and is spent if that worked
	if (name->isEqualTo("PDPanelWake")) {
		bool woke = false;

		for (int i = 0; i < kMaxPanels; i++) {
			PDDisplayPanel *p = sPanels[i];

			if (p != NULL && !p->fOn && p->setPower(true) == kIOReturnSuccess)
				woke = true;
		}
		*(bool *)param1 = woke;
		return kIOReturnSuccess;
	}
	if (name->isEqualTo("PDPanelBrightnessKey")) {
		brightnessKey(param1 != NULL, (int)(uintptr_t)param2);
		return kIOReturnSuccess;
	}
	return IOService::callPlatformFunction(name, wait, param1, param2, param3, param4);
}

bool
PDDisplayPanel::mayControl(task_t task)
{
	return IOUserClient::clientHasPrivilege(task, kIOClientPrivilegeAdministrator) == kIOReturnSuccess ||
		IOUserClient::clientHasPrivilege(task, kIOClientPrivilegeConsoleUser) == kIOReturnSuccess;
}

// the form with properties, the one without loses the reason of a refusal
IOReturn
PDDisplayPanel::newUserClient(task_t owningTask, void *securityID, UInt32 type, OSDictionary *,
	IOUserClient **handler)
{
	if (type != 0)
		return kIOReturnUnsupported;
	if (!mayControl(owningTask))
		return kIOReturnNotPrivileged;

	PDDisplayPanelClient *client = OSTypeAlloc(PDDisplayPanelClient);
	if (client == NULL)
		return kIOReturnNoMemory;
	if (!client->initWithTask(owningTask, securityID, type) || !client->attach(this)) {
		client->release();
		return kIOReturnError;
	}
	if (!client->start(this)) {
		client->detach(this);
		client->release();
		return kIOReturnError;
	}
	*handler = client;
	return kIOReturnSuccess;
}

bool
PDDisplayPanelClient::start(IOService *provider)
{
	fPanel = OSDynamicCast(PDDisplayPanel, provider);
	return fPanel != NULL && IOUserClient::start(provider);
}

IOReturn
PDDisplayPanelClient::clientClose(void)
{
	terminate();
	return kIOReturnSuccess;
}

IOReturn
PDDisplayPanelClient::setLevel(OSObject *target, void *, IOExternalMethodArguments *args)
{
	if (args->scalarInput[0] > kPDDisplayPanelRange)
		return kIOReturnBadArgument;
	return ((PDDisplayPanelClient *)target)->fPanel->setLevel((uint32_t)args->scalarInput[0]);
}

IOReturn
PDDisplayPanelClient::setPower(OSObject *target, void *, IOExternalMethodArguments *args)
{
	if (args->scalarInput[0] > 1)
		return kIOReturnBadArgument;
	return ((PDDisplayPanelClient *)target)->fPanel->setPower(args->scalarInput[0] == 1);
}

IOReturn
PDDisplayPanelClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
	IOExternalMethodDispatch *, OSObject *, void *reference)
{
	static const IOExternalMethodDispatch methods[kPDDisplayPanelMethodCount] = {
		{ &PDDisplayPanelClient::setLevel, 1, 0, 0, 0 },
		{ &PDDisplayPanelClient::setPower, 1, 0, 0, 0 },
	};

	if (selector >= kPDDisplayPanelMethodCount)
		return kIOReturnBadArgument;
	// asked again on every call, a client can outlive its person's session
	if (!PDDisplayPanel::mayControl(current_task()))
		return kIOReturnNotPrivileged;
	return IOUserClient::externalMethod(selector, args, (IOExternalMethodDispatch *)&methods[selector], this,
		reference);
}

// a panel the firmware controls: PDACPIPlatform finds it, this gives it the same face as any other
class PDDisplayPanelACPI : public PDDisplayPanel
{
	OSDeclareDefaultStructors(PDDisplayPanelACPI);

	static IOReturn getLevel(void *context, uint32_t *level, uint32_t *minimum, uint32_t *maximum);
	static IOReturn setLevel(void *context, uint32_t level);

public:
	bool start(IOService *provider) override;
};

OSDefineMetaClassAndStructors(PDDisplayPanelACPI, PDDisplayPanel);

IOReturn
PDDisplayPanelACPI::getLevel(void *context, uint32_t *level, uint32_t *minimum, uint32_t *maximum)
{
	return ((IOService *)context)->callPlatformFunction("PDBacklightGet", false, level, minimum, maximum, NULL);
}

IOReturn
PDDisplayPanelACPI::setLevel(void *context, uint32_t level)
{
	return ((IOService *)context)->callPlatformFunction("PDBacklightSet", false, (void *)(uintptr_t)level, NULL,
		NULL, NULL);
}

bool
PDDisplayPanelACPI::start(IOService *provider)
{
	static const PDDisplayPanelOps ops = { getLevel, setLevel, NULL };

	fOps = &ops;
	fContext = provider;
	fSource = "ACPI";
	fPriority = kPDDisplayPanelPriorityFirmware;
	return PDDisplayPanel::start(provider);
}
