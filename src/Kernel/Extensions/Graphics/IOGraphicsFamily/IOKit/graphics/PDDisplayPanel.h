// PDDisplayPanel.h - the built-in screen's brightness and power, one nub whichever driver controls them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef _PD_DISPLAY_PANEL_H
#define _PD_DISPLAY_PANEL_H

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/thread_call.h>

// what a driver fills in, either half may be missing. Calls come from a thread that may sleep, one at a time
struct PDDisplayPanelOps {
	// in the driver's own units. minimum is the lowest level that can still be seen, never a black screen
	IOReturn (*getLevel)(void *context, uint32_t *level, uint32_t *minimum, uint32_t *maximum);
	IOReturn (*setLevel)(void *context, uint32_t level);
	// panel power, on brings the last picture back
	IOReturn (*setPower)(void *context, bool on);
};

// a graphics driver knows its panel better than the firmware does
enum {
	kPDDisplayPanelPriorityFirmware = 100,
	kPDDisplayPanelPriorityDriver = 200,
};

// levels outside the driver run from 0, the panel's minimum, to this
#define kPDDisplayPanelRange	10000
// brightness keys move the level by a 16th
#define kPDDisplayPanelSteps	16

enum {
	kPDDisplayPanelSetLevel = 0,	// in: 0 to kPDDisplayPanelRange
	kPDDisplayPanelSetPower = 1,	// in: 0 off, 1 on
	kPDDisplayPanelMethodCount
};

class PDDisplayPanel : public IOService
{
	OSDeclareDefaultStructors(PDDisplayPanel);

public:
	static PDDisplayPanel *publish(IOService *provider, const PDDisplayPanelOps *ops, void *context,
		const char *source, uint32_t priority);
	// root and the person logged in at the screen
	static bool mayControl(task_t task);

	IOReturn setLevel(uint32_t level);
	IOReturn setPower(bool on);
	// the driver turned the panel on or off by itself, for example in a mode change
	void powerChanged(bool on);

	bool start(IOService *provider) override;
	void free() override;
	IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties,
		IOUserClient **handler) override;
	// "PDPanelWake" turns dark panels on and says in the bool at param1 whether one was,
	// "PDPanelActivity" for any key or pointer event, "PDPanelBrightnessKey" with param1 1 for up and 0 for down,
	// and param2 1 for pressed, 0 for released, 2 for a press that has no release
	IOReturn callPlatformFunction(const OSSymbol *name, bool wait, void *param1, void *param2, void *param3,
		void *param4) override;
	using IOService::callPlatformFunction;

protected:
	const PDDisplayPanelOps *fOps;
	void *fContext;
	const char *fSource;
	uint32_t fPriority;

private:
	IOLock *fLock;
	thread_call_t fWorkCall, fRepeatCall;
	uint32_t fLevel, fMinimum, fMaximum;
	uint32_t fKeySeed;
	bool fHasLevel;
	volatile bool fOn;
	volatile uint64_t fOffTime;
	volatile UInt32 fWake;
	volatile SInt32 fSteps;
	volatile int fHeld, fRepeats;

	static void activity();
	static void brightnessKey(bool up, int state);
	static PDDisplayPanel *best(bool level);
	static void work(thread_call_param_t self, thread_call_param_t);
	static void repeat(thread_call_param_t self, thread_call_param_t);
	void scheduleRepeat(uint32_t ms);
	IOReturn applyLevel(uint32_t level);
	IOReturn applyPower(bool on);
	void publishState();
};

#endif
