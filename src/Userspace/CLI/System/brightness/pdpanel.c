// pdpanel.c - the built-in screen's brightness and power, for the command and the desktop
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "pdpanel.h"

#include <CoreFoundation/CoreFoundation.h>
#include <string.h>

// PDDisplayPanel's user client
enum { kPanelSetLevel = 0, kPanelSetPower = 1 };

static uint32_t
number(io_service_t service, CFStringRef key, uint32_t fallback)
{
	CFTypeRef value = IORegistryEntryCreateCFProperty(service, key, NULL, 0);
	int64_t n = fallback;

	if (value == NULL)
		return fallback;
	if (CFGetTypeID(value) == CFNumberGetTypeID())
		CFNumberGetValue((CFNumberRef)value, kCFNumberSInt64Type, &n);
	CFRelease(value);
	return (uint32_t)n;
}

static int
flag(io_service_t service, CFStringRef key)
{
	CFTypeRef value = IORegistryEntryCreateCFProperty(service, key, NULL, 0);
	int on = value != NULL && CFGetTypeID(value) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)value);

	if (value != NULL)
		CFRelease(value);
	return on;
}

// the panel of a graphics driver goes before the firmware's
static void
take(io_service_t *best, uint32_t *best_priority, io_service_t service, uint32_t priority)
{
	if (*best != IO_OBJECT_NULL && priority <= *best_priority)
		return;
	if (*best != IO_OBJECT_NULL)
		IOObjectRelease(*best);
	IOObjectRetain(service);
	*best = service;
	*best_priority = priority;
}

int
pdpanel_open(struct pdpanel *p)
{
	uint32_t level_priority = 0, power_priority = 0;
	io_iterator_t it;
	io_service_t service;

	memset(p, 0, sizeof(*p));
	p->on = 1;
	if (IOServiceGetMatchingServices(kIOMasterPortDefault, IOServiceMatching("PDDisplayPanel"), &it) != KERN_SUCCESS)
		return -1;
	while ((service = IOIteratorNext(it)) != IO_OBJECT_NULL) {
		uint32_t priority = number(service, CFSTR("PanelPriority"), 0);

		if (flag(service, CFSTR("PanelHasLevel")))
			take(&p->level_service, &level_priority, service, priority);
		if (flag(service, CFSTR("PanelCanPowerOff")))
			take(&p->power_service, &power_priority, service, priority);
		IOObjectRelease(service);
	}
	IOObjectRelease(it);
	if (p->level_service == IO_OBJECT_NULL && p->power_service == IO_OBJECT_NULL)
		return -1;
	pdpanel_refresh(p);
	return 0;
}

void
pdpanel_refresh(struct pdpanel *p)
{
	if (p->level_service != IO_OBJECT_NULL) {
		uint32_t range = number(p->level_service, CFSTR("PanelRange"), 0);
		uint32_t level = number(p->level_service, CFSTR("PanelLevel"), 0);

		p->percent = range != 0 ? (int)((level * 100ull + range / 2) / range) : 0;
		p->key_seed = number(p->level_service, CFSTR("PanelKeySeed"), 0);
	}
	if (p->power_service != IO_OBJECT_NULL)
		p->on = flag(p->power_service, CFSTR("PanelOn"));
}

void
pdpanel_close(struct pdpanel *p)
{
	if (p->level_service != IO_OBJECT_NULL)
		IOObjectRelease(p->level_service);
	if (p->power_service != IO_OBJECT_NULL)
		IOObjectRelease(p->power_service);
	memset(p, 0, sizeof(*p));
}

static kern_return_t
call(io_service_t service, uint32_t method, uint64_t value)
{
	io_connect_t conn = IO_OBJECT_NULL;
	kern_return_t kr;

	if (service == IO_OBJECT_NULL)
		return kIOReturnUnsupported;
	kr = IOServiceOpen(service, mach_task_self(), 0, &conn);
	if (kr != KERN_SUCCESS)
		return kr;
	kr = IOConnectCallScalarMethod(conn, method, &value, 1, NULL, NULL);
	IOServiceClose(conn);
	return kr;
}

kern_return_t
pdpanel_set_percent(struct pdpanel *p, int percent)
{
	uint32_t range;
	kern_return_t kr;

	if (p->level_service == IO_OBJECT_NULL)
		return kIOReturnUnsupported;
	if (percent < 0)
		percent = 0;
	if (percent > 100)
		percent = 100;
	range = number(p->level_service, CFSTR("PanelRange"), 0);
	kr = call(p->level_service, kPanelSetLevel, (uint64_t)range * (uint64_t)percent / 100);
	if (kr == KERN_SUCCESS)
		p->percent = percent;
	return kr;
}

kern_return_t
pdpanel_set_power(struct pdpanel *p, int on)
{
	kern_return_t kr = call(p->power_service, kPanelSetPower, on != 0);

	if (kr == KERN_SUCCESS)
		p->on = on != 0;
	return kr;
}

static IONotificationPortRef watch_port;
static void (*watch_changed)(void *);
static void *watch_context;

static void
panel_changed(void *unused, io_service_t service, uint32_t type, void *argument)
{
	(void)unused, (void)service, (void)type, (void)argument;
	watch_changed(watch_context);
}

static void
panel_arrived(void *unused, io_iterator_t it)
{
	io_service_t service;

	(void)unused;
	while ((service = IOIteratorNext(it)) != IO_OBJECT_NULL) {
		// kept for as long as the program runs, a panel never leaves
		io_object_t interest;

		IOServiceAddInterestNotification(watch_port, service, kIOGeneralInterest, panel_changed, NULL, &interest);
		IOObjectRelease(service);
	}
	watch_changed(watch_context);
}

int
pdpanel_watch(void (*changed)(void *context), void *context)
{
	io_iterator_t it;

	watch_port = IONotificationPortCreate(kIOMasterPortDefault);
	if (watch_port == NULL)
		return -1;
	watch_changed = changed;
	watch_context = context;
	CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(watch_port), kCFRunLoopCommonModes);
	if (IOServiceAddMatchingNotification(watch_port, kIOFirstMatchNotification, IOServiceMatching("PDDisplayPanel"),
	    panel_arrived, NULL, &it) != KERN_SUCCESS)
		return -1;
	// the first pass arms it
	panel_arrived(NULL, it);
	return 0;
}
