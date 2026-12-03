// nimble/ble.h for the host test: NimBLE's address type and its comparison, nothing else
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDBT_TEST_NIMBLE_BLE_H
#define PDBT_TEST_NIMBLE_BLE_H

#include <stdint.h>
#include <string.h>

typedef struct {
	uint8_t type;
	uint8_t val[6];
} ble_addr_t;

static inline int
ble_addr_cmp(const ble_addr_t *a, const ble_addr_t *b)
{
	return a->type != b->type ? a->type - b->type : memcmp(a->val, b->val, sizeof(a->val));
}

#endif
