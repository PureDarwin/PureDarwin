// vendor.c - what a controller needs before the host resets it: its firmware, by vendor
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <string.h>
#include <unistd.h>

#include "pdbt.h"

int
vendor_setup(const struct pdbt_info *info)
{
	uint8_t r[16];

	// the controller answers at all, and with which version
	int n = hci_raw_cmd(0x1001, NULL, 0, r, sizeof(r), 2000);
	// the controller went, or the kernel lost packets: the daemon starts over
	if (n == -ENXIO || n == -EOVERFLOW) {
		pdbt_log("vendor: %04x:%04x: %s\n", info->vendor, info->product,
		    n == -ENXIO ? "the controller is gone" : "packets lost");
		return n;
	}
	if (n >= 9 && r[0] == 0)
		pdbt_log("vendor: %04x:%04x HCI %u rev %04x LMP %u manufacturer %u subversion %04x\n", info->vendor,
		    info->product, r[1], r[2] | r[3] << 8, r[4], r[5] | r[6] << 8, r[7] | r[8] << 8);
	else
		pdbt_log("vendor: %04x:%04x: no version (%d)\n", info->vendor, info->product, n);

	// The host starts with a reset and the LE commands. A controller that refuses them is BR/EDR only, or
	// waits for firmware PureDarwin does not have (Intel's start in a boot loader): nothing can use it, and
	// the host would retry its start every 100 ms. A failure can also pass (a reply lost, a controller still
	// starting), so it is tried 3 times, 1 s and 2 s apart; then said once, and nothing until it goes.
	for (int attempt = 1;; attempt++) {
		const char *what = "a reset";
		n = hci_raw_cmd(0x0c03, NULL, 0, r, sizeof(r), 2000);
		if (n >= 1 && r[0] == 0) {
			what = "LE commands";
			n = hci_raw_cmd(0x2002, NULL, 0, r, sizeof(r), 2000);
		}
		if (n == -ENXIO || n == -EOVERFLOW)
			return n;
		if (n >= 1 && r[0] == 0)
			return 0;
		if (attempt == 3) {
			pdbt_log("vendor: %04x:%04x does not take %s (%d): a Bluetooth LE host cannot use it as it is, it "
			    "may need firmware; waiting until it goes\n", info->vendor, info->product, what, n < 1 ? n : r[0]);
			return -ENODEV;
		}
		pdbt_log("vendor: %04x:%04x does not take %s (%d), trying again\n", info->vendor, info->product, what,
		    n < 1 ? n : r[0]);
		sleep((unsigned)attempt);
	}
}
