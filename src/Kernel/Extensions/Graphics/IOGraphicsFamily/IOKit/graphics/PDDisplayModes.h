// PDDisplayModes.h - publishes an IOFramebuffer's modes as the PDDisplayModes property, the list
// displaymode reads, for drivers that have no richer one of their own
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef _PD_DISPLAY_MODES_H
#define _PD_DISPLAY_MODES_H

#include <IOKit/graphics/IOFramebuffer.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>

static inline void
PDDisplayModesSet(OSDictionary *dict, const char *key, uint64_t value)
{
	OSNumber *number = OSNumber::withNumber(value, 64);

	if (number != NULL) {
		dict->setObject(key, number);
		number->release();
	}
}

// one dictionary per mode: ID, Width, Height, RefreshMilliHz, Preferred and Current
static inline void
PDDisplayModesPublish(IOFramebuffer *fb)
{
	IOItemCount count = fb->getDisplayModeCount();
	IODisplayModeID current = 0;
	IOIndex depth = 0;

	if (count == 0 || count > 256)
		return;
	IODisplayModeID *ids = (IODisplayModeID *)IOMalloc(count * sizeof(IODisplayModeID));
	OSArray *modes = OSArray::withCapacity(count);
	if (ids != NULL && modes != NULL && fb->getDisplayModes(ids) == kIOReturnSuccess) {
		(void)fb->getCurrentDisplayMode(&current, &depth);
		for (IOItemCount i = 0; i < count; i++) {
			IODisplayModeInformation info;
			OSDictionary *dict;

			bzero(&info, sizeof(info));
			if (fb->getInformationForDisplayMode(ids[i], &info) != kIOReturnSuccess ||
			    (dict = OSDictionary::withCapacity(6)) == NULL)
				continue;
			PDDisplayModesSet(dict, "ID", (uint32_t)ids[i]);
			PDDisplayModesSet(dict, "Width", info.nominalWidth);
			PDDisplayModesSet(dict, "Height", info.nominalHeight);
			// 16.16 Hz to mHz
			PDDisplayModesSet(dict, "RefreshMilliHz", ((uint64_t)info.refreshRate * 1000 + 0x8000) >> 16);
			dict->setObject("Preferred", i == 0 ? kOSBooleanTrue : kOSBooleanFalse);
			dict->setObject("Current", ids[i] == current ? kOSBooleanTrue : kOSBooleanFalse);
			modes->setObject(dict);
			dict->release();
		}
		fb->setProperty("PDDisplayModes", modes);
		fb->setProperty("PDDisplayModeControl", "none");
	}
	if (modes != NULL)
		modes->release();
	if (ids != NULL)
		IOFree(ids, count * sizeof(IODisplayModeID));
}

#endif
