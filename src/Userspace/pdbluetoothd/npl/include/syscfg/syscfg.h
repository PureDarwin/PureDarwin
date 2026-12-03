// syscfg.h - the host's settings: NimBLE's defaults (porting/nimble), then what a desktop host needs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_NIMBLE_SYSCFG_H
#define PD_NIMBLE_SYSCFG_H

// every value in NimBLE's list is set only when not set before, so ours come first

// a central and observer: it scans, connects and pairs, it does not advertise
#define MYNEWT_VAL_BLE_ROLE_PERIPHERAL 0
#define MYNEWT_VAL_BLE_ROLE_BROADCASTER 0
#define MYNEWT_VAL_BLE_MAX_CONNECTIONS 8

// The transport drops unsolicited SMP packets before passing ACL buffers to the host.
#define MYNEWT_VAL_BLE_HS_FLOW_CTRL 0

// bonding with LE Secure Connections or legacy pairing; the host shows a passkey the keyboard types
#define MYNEWT_VAL_BLE_SM_BONDING 1
#define MYNEWT_VAL_BLE_SM_SC 1
#define MYNEWT_VAL_BLE_SM_LEGACY 1
#define MYNEWT_VAL_BLE_SM_MITM 1
#define MYNEWT_VAL_BLE_SM_IO_CAP BLE_HS_IO_DISPLAY_ONLY
#define MYNEWT_VAL_BLE_SM_OUR_KEY_DIST 0x03
#define MYNEWT_VAL_BLE_SM_THEIR_KEY_DIST 0x03
#define MYNEWT_VAL_BLE_SM_MAX_PROCS 2
#define MYNEWT_VAL_BLE_STORE_MAX_BONDS 16
#define MYNEWT_VAL_BLE_STORE_MAX_CCCDS 64

// GATT client work for several report characteristics at once
#define MYNEWT_VAL_BLE_GATT_MAX_PROCS 16
#define MYNEWT_VAL_BLE_ATT_PREFERRED_MTU 247

// buffers: a controller event can be 255 bytes; the reader waits for a free one, so there are
// enough that only a host stalled for far longer than its 2 s command timeout runs them out
#define MYNEWT_VAL_MSYS_1_BLOCK_COUNT 64
#define MYNEWT_VAL_BLE_TRANSPORT_EVT_SIZE 257
#define MYNEWT_VAL_BLE_TRANSPORT_EVT_COUNT 32
#define MYNEWT_VAL_BLE_TRANSPORT_EVT_DISCARDABLE_COUNT 32
#define MYNEWT_VAL_BLE_TRANSPORT_ACL_FROM_LL_COUNT 64

// the controller is on the other side of the PDUSBBluetooth user client
#define MYNEWT_VAL_BLE_TRANSPORT_LL__native 0
#define MYNEWT_VAL_BLE_TRANSPORT_LL__custom 1
#define MYNEWT_VAL_BLE_TRANSPORT_LL__socket 0

#include_next <syscfg/syscfg.h>

#endif
