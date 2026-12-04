// bondgate.c - which key writes NimBLE may store
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A stored bond (either half of it) changes only in the pairing btutil asked for, of that device, while it is
// not connected otherwise. NimBLE stores a pairing's keys at the identity address the device sent, ours first,
// then the device's: a device that came up on an RPA nothing resolved writes its first half to an address
// that is neither the one btutil gave nor its link's, so the address that first half went to, empty before,
// takes the second half too. An address with a bond stays closed to a pairing that is not of that device.

#include "bondgate.h"

void
pdbt_bondgate_pair(struct pdbt_bondgate *g, const ble_addr_t *peer)
{
	*g = (struct pdbt_bondgate){ .peer = *peer, .id = *peer };
}

bool
pdbt_bondgate_allow(struct pdbt_bondgate *g, const ble_addr_t *addr, bool have, bool same, bool other,
    bool active)
{
	if (!have && !other) {
		if (g->pairing && !g->fresh_valid) {
			g->fresh = *addr;
			g->fresh_valid = true;
		}
		return true;
	}
	if (have && same)
		return true;
	if (!g->pairing || active)
		return false;
	return ble_addr_cmp(addr, &g->peer) == 0 || ble_addr_cmp(addr, &g->id) == 0 ||
	    (g->fresh_valid && ble_addr_cmp(addr, &g->fresh) == 0);
}

bool
pdbt_bondgate_room(bool overflow, bool bonded, int stored, int max)
{
	return !overflow && (bonded || stored < max);
}
