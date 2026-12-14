// SPDX-License-Identifier: MIT
// rtw88 registers its pci driver through linuxkpi at sysinit time

#include <sys/bus.h>

void pd_lkpi_init_hardware(void);
void pd_lkpi_skb_limit_dma32(void);

HAIKU_FBSD_WLAN_DRIVERS_GLUE(rtw88);
HAIKU_DRIVER_REQUIREMENTS(FBSD_TASKQUEUES | FBSD_WLAN);
NO_HAIKU_FBSD_MII_DRIVER();
NO_HAIKU_REENABLE_INTERRUPTS();

// linuxkpi handlers run on haiku's interrupt thread, every interrupt is passed
// there, so this only works for message interrupts that cannot be shared
int
HAIKU_CHECK_DISABLE_INTERRUPTS(device_t dev)
{
	return 1;
}

void
__haiku_init_hardware()
{
	// rtw88 tx and rx buffers must sit below 4 GB in one segment, FreeBSD's skb.mem_limit=1
	pd_lkpi_skb_limit_dma32();
	pd_lkpi_init_hardware();
}
