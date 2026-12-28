// pdpanel.h - the built-in screen's brightness and power, for the command and the desktop
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PDPANEL_H
#define PDPANEL_H

#include <IOKit/IOKitLib.h>

struct pdpanel {
	io_service_t level_service, power_service;	// 0 when nothing controls it, they can be different drivers
	int percent;		// 0 is the panel's lowest visible level
	int on;
	uint32_t key_seed;	// changes with every press of a brightness key
};

// 0 when the machine has a panel to control. pdpanel_close gives the services back
int pdpanel_open(struct pdpanel *p);
// reads the current values again
void pdpanel_refresh(struct pdpanel *p);
void pdpanel_close(struct pdpanel *p);

// kIOReturnNotPrivileged for anyone but root and the person logged in at the screen
kern_return_t pdpanel_set_percent(struct pdpanel *p, int percent);
kern_return_t pdpanel_set_power(struct pdpanel *p, int on);

// calls changed on the main run loop for every change of a panel, and once at the start and whenever one appears.
// One watcher for a program, 0 when it is set up
int pdpanel_watch(void (*changed)(void *context), void *context);

#endif
