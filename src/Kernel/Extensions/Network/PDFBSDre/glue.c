/*
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
 */
// FreeBSD re(4) on the fbsdkpi layer: the pci driver, and the phy drivers miibus picks from

#include <sys/bus.h>


extern driver_t *DRIVER_MODULE_NAME(re, pci);
extern driver_t *DRIVER_MODULE_NAME(rgephy, miibus);
extern driver_t *DRIVER_MODULE_NAME(rlphy, miibus);
extern driver_t *DRIVER_MODULE_NAME(ukphy, miibus);

HAIKU_FBSD_DRIVERS_GLUE(re);
HAIKU_DRIVER_REQUIREMENTS(FBSD_FAST_TASKQUEUE);
NO_HAIKU_REENABLE_INTERRUPTS();


// the realtek gigabit phys (rgephy), the 8139C+ and 810x 10/100 phys (rlphy), and the
// generic driver for anything else, the best probe wins as under FreeBSD's miibus
driver_t *
__haiku_select_miibus_driver(device_t dev)
{
	driver_t *drivers[] = {
		DRIVER_MODULE_NAME(rgephy, miibus),
		DRIVER_MODULE_NAME(rlphy, miibus),
		DRIVER_MODULE_NAME(ukphy, miibus),
		NULL
	};
	return __haiku_probe_drivers(dev, drivers);
}


// a stable locally administered address from the interface name, for parts without one
void
pd_re_gen_addr(const char *name, unsigned char *eaddr)
{
	uint32_t hash = 2166136261u;

	for (; *name != '\0'; name++)
		hash = (hash ^ (unsigned char)*name) * 16777619u;
	eaddr[0] = 0x02;
	eaddr[1] = 0x52;
	eaddr[2] = hash >> 24;
	eaddr[3] = hash >> 16;
	eaddr[4] = hash >> 8;
	eaddr[5] = hash;
}


// re takes a filter for intx, which runs without this check. only the msi and msi-x
// handler (re_intr_msi) comes through here, and that vector is the device's alone
int
HAIKU_CHECK_DISABLE_INTERRUPTS(device_t dev)
{
	return 1;
}


void
__haiku_init_hardware()
{
	driver_t *drivers[] = {
		DRIVER_MODULE_NAME(re, pci),
		NULL
	};
	_fbsd_init_hardware_pci(drivers);
}
