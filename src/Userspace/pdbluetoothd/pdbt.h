// pdbt.h - pdbluetoothd: the Bluetooth LE host (Apache NimBLE) for PDUSBBluetooth controllers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PDBT_H
#define PDBT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "host/ble_hs.h"
#include "PDBluetoothHCI.h"
#include "pdbt_xpc.h"

#define PDBT_STATE_DIR "/var/db/bluetooth"

void pdbt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
const char *pdbt_addr_str(const ble_addr_t *a, char buf[32]);
void pdbt_clean_name(char *s);
int pdbt_addr_parse(const char *s, ble_addr_t *a);

// hci_dev.c
int hci_dev_open(struct pdbt_info *info);
int hci_dev_watch(void (*lost)(void));
int hci_dev_start(void);
void hci_dev_wait_gone(void);
int hci_raw_send(uint8_t type, const void *pkt, size_t len);
int hci_raw_recv(uint8_t *type, uint8_t *pkt, size_t cap, int timeout_ms);
int hci_raw_cmd(uint16_t opcode, const void *params, uint8_t plen, uint8_t *rsp, size_t rspcap, int timeout_ms);
extern void (*hci_raw_event_hook)(const uint8_t *evt, int len);

// vendor.c: firmware and setup before the host takes the controller
int vendor_setup(const struct pdbt_info *info);

// store.c: bonds and their CCCDs in PDBT_STATE_DIR/keys
void store_init(void);

// gap.c
void gap_synced(void);
void gap_autoconnect(void);
bool gap_pairing_allowed(uint16_t conn);
bool gap_bond_write_allowed(int type, const struct ble_store_value_sec *sec);
int gap_scan(int seconds, int client);
int gap_pair(const ble_addr_t *peer, long passkey, int client); // passkey -1: a random one
int gap_remove(const ble_addr_t *peer, int client);
void gap_list(int client);
void gap_status(int client);

// hogp.c: HID over GATT
void hogp_start(uint16_t conn, const ble_addr_t *peer, bool fresh, void (*ready)(uint16_t conn, int status));
void hogp_notify(uint16_t conn, uint16_t handle, struct os_mbuf *om);
void hogp_disconnected(uint16_t conn);
void hogp_forget(const ble_addr_t *peer);
const char *hogp_name(uint16_t conn);

// bthid.c: the system's HID devices, IOHIDUserDevices
#define PDBT_HID_MAX_DESCRIPTOR 4096
#define PDBT_HID_MAX_REPORT 512
#define PDBT_HID_MAX_SERVICES 4    // HID services on one peer, a system device each
int bthid_open(void);
int bthid_create(const uint8_t *map, size_t len, uint16_t vendor, uint16_t product, uint16_t version,
    uint16_t source, uint32_t location, const char *name, const char *serial);
int bthid_input(int id, const uint8_t *report, size_t len);
void bthid_destroy(int id);
// cb sends an output or feature report and calls bthid_output_done(ctx, 0 or -errno) once, when it is
// written (or could not be)
void bthid_output_cb(void (*cb)(int id, uint8_t type, uint8_t report_id, const uint8_t *data, size_t len,
    void *ctx));
void bthid_output_done(void *ctx, int status);

// ctl.c: the XPC service btutil talks to
void ctl_start(void);
void ctl_host_running(void);   // commands reach the host from now on, before that they fail at once
void ctl_reply(int client, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void ctl_done(int client);

// run fn(arg) on the host's thread
void pdbt_post(void (*fn)(void *), void *arg);

#endif
