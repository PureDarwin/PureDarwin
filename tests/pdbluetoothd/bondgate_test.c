// bondgate_test.c - pdbluetoothd's bond gate against a store written in NimBLE's order
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Runs on the build host (the bluetooth package builds and runs it), or by hand:
//   cc -std=c11 -I tests/pdbluetoothd -I src/Userspace/Daemons/pdbluetoothd tests/pdbluetoothd/bondgate_test.c
//       src/Userspace/Daemons/pdbluetoothd/bondgate.c && ./a.out
//
// A pairing ends in ble_sm_persist_keys(), which stores our half of the keys and then the device's, both at
// the identity address the device sent, or at its link's address if it sent none.

#include <stdio.h>
#include "bondgate.h"

enum { OURS, PEERS };
static struct { ble_addr_t addr; int key[2]; bool used; } store[8];
static ble_addr_t active[8];
static int nactive, failures;

static int
find(const ble_addr_t *a)
{
	for (int i = 0; i < 8; i++)
		if (store[i].used && ble_addr_cmp(&store[i].addr, a) == 0)
			return i;
	return -1;
}

// gap_bond_write_allowed(), then the write if allowed
static bool
write_half(struct pdbt_bondgate *g, bool pairing, const ble_addr_t *a, int half, int key)
{
	int i = find(a);
	bool have = i >= 0 && store[i].key[half] != 0, other = i >= 0 && store[i].key[!half] != 0;
	bool on = false;
	for (int j = 0; j < nactive; j++)
		on |= ble_addr_cmp(&active[j], a) == 0;
	g->pairing = pairing;
	if (!pdbt_bondgate_allow(g, a, have, have && store[i].key[half] == key, other, on))
		return false;
	if (i < 0) {
		for (i = 0; i < 8 && store[i].used; i++)
			;
		if (i == 8)
			return pdbt_bondgate_room(true, false, 8, 8);
	}
	store[i].used = true;
	store[i].addr = *a;
	store[i].key[half] = key;
	return true;
}

static int
stored(void)
{
	int used = 0;
	for (int i = 0; i < 8; i++)
		used += store[i].used;
	return used;
}

// ble_sm_chk_store_overflow(), as a pairing starts: is there room for one more bond. NimBLE counts its security
// procedures as bonds to come, procs: the pairing's own and any other, such as a bonded device's encryption
static bool
pair_start(struct pdbt_bondgate *g, const ble_addr_t *peer, int procs)
{
	if (stored() + procs >= 8 && !pdbt_bondgate_room(false, find(peer) >= 0, stored(), 8))
		return false;
	pdbt_bondgate_pair(g, peer);
	return true;
}

// ble_sm_persist_keys()
static bool
persist(struct pdbt_bondgate *g, const ble_addr_t *at, int key)
{
	return write_half(g, true, at, OURS, key) && write_half(g, true, at, PEERS, key + 1);
}

static void
check(bool ok, const char *what)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	failures += !ok;
}

static ble_addr_t
addr(uint8_t type, uint8_t last)
{
	return (ble_addr_t){ type, { last, 0x11, 0x22, 0x33, 0x44, 0xc0 } };
}

int
main(void)
{
	struct pdbt_bondgate g;
	ble_addr_t kbd = addr(1, 1), mouse = addr(1, 2), rpa = addr(1, 0x43), id = addr(1, 3);

	pdbt_bondgate_pair(&g, &kbd);
	check(persist(&g, &kbd, 10), "a new device stores both halves at the address btutil gave");

	pdbt_bondgate_pair(&g, &mouse);
	check(persist(&g, &mouse, 20), "a second device stores its bond beside the first");

	pdbt_bondgate_pair(&g, &rpa);
	check(persist(&g, &id, 30), "a device that came up on an unresolved RPA stores both halves at its identity");
	check(store[find(&id)].key[PEERS] == 31, "its second half is the one stored");

	pdbt_bondgate_pair(&g, &kbd);
	check(persist(&g, &kbd, 40), "the same device paired again replaces its own bond");

	pdbt_bondgate_pair(&g, &rpa);
	check(!persist(&g, &mouse, 50), "a pairing cannot write over another device's bond with its identity");
	check(store[find(&mouse)].key[OURS] == 20 && store[find(&mouse)].key[PEERS] == 21, "that bond is unchanged");

	pdbt_bondgate_pair(&g, &rpa);
	ble_addr_t fresh = addr(1, 4);
	check(write_half(&g, true, &fresh, OURS, 60), "a pairing's first half to an empty address");
	check(!write_half(&g, true, &mouse, PEERS, 61), "does not open another bonded address to it");

	nactive = 1;
	active[0] = kbd;
	pdbt_bondgate_pair(&g, &kbd);
	check(!persist(&g, &kbd, 70), "a bond in use by a connection is not replaced by a pairing");
	nactive = 0;

	check(!write_half(&g, false, &mouse, PEERS, 80), "without a pairing a stored bond does not change");
	check(write_half(&g, false, &mouse, PEERS, 21), "the same keys written again are fine");

	int last = 0;
	for (uint8_t d = 5; d < 9; d++) {
		ble_addr_t a = addr(1, d);
		if (stored() == 7)
			last += pair_start(&g, &a, 2);
		pdbt_bondgate_pair(&g, &a);
		persist(&g, &a, 100 + 2 * d);
	}
	ble_addr_t ninth = addr(1, 9);
	check(last == 1 && stored() == 8, "one free place takes a new device while a bonded one encrypts");
	check(!pair_start(&g, &ninth, 1), "with the store full a new device's pairing is refused");
	check(find(&kbd) >= 0 && find(&mouse) >= 0 && find(&id) >= 0, "and no bond is removed for it");
	check(pair_start(&g, &mouse, 1) && persist(&g, &mouse, 90), "a bonded device pairs again in place");
	pdbt_bondgate_pair(&g, &ninth);
	check(!write_half(&g, true, &ninth, OURS, 92) && find(&ninth) < 0, "a key half with no room is not stored");

	printf("bondgate: %s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
	return failures != 0;
}
