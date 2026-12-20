// bondgate.h - which key writes NimBLE may store: the decision gap.c makes, kept apart so a host test can
// run it on its own (tests/pdbluetoothd/bondgate_test.c)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDBT_BONDGATE_H
#define PDBT_BONDGATE_H

#include <stdbool.h>
#include "nimble/ble.h"

struct pdbt_bondgate {
	bool pairing;           // a pairing btutil asked for has its link: set for each write
	ble_addr_t peer;        // the address btutil gave it
	ble_addr_t id;          // the identity its link came up as: an RPA a stored IRK resolved
	ble_addr_t fresh;       // where it first wrote a key with nothing stored there
	bool fresh_valid;
};

// A pairing starts: forget the last one's addresses.
void pdbt_bondgate_pair(struct pdbt_bondgate *g, const ble_addr_t *peer);

// A key half is written at addr. have: that half is stored there, same: with the same keys, other: the
// other half is stored there, active: a connection uses the bond at addr. Returns whether it may be stored.
bool pdbt_bondgate_allow(struct pdbt_bondgate *g, const ble_addr_t *addr, bool have, bool same, bool other,
    bool active);

// The store may have no room for another bond: before a pairing starts (overflow false; NimBLE counts every
// security procedure as a bond to come, stored: the bonds it holds, of max), or when a key half finds none
// (overflow true). bonded: the device has a bond, which its new keys replace in place. Returns whether it may go
// on: no bond is removed to make room, so a new device is refused until btutil removes one.
bool pdbt_bondgate_room(bool overflow, bool bonded, int stored, int max);

#endif
