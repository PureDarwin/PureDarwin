// PDBluetoothHIDUser.h - /dev/bthid: HID devices whose reports come from a userland host stack
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// One open at a time; closing it removes every device made through it. A device is made from its
// report descriptor, takes input reports by ioctl, and its output and feature reports (keyboard LEDs)
// come back as read() records: a struct pdbt_hid_output, then its bytes.
#ifndef PD_BLUETOOTH_HID_USER_H
#define PD_BLUETOOTH_HID_USER_H

#include <stdint.h>
#include <sys/ioccom.h>

#define PDBT_HID_MAX_DESCRIPTOR 4096
#define PDBT_HID_MAX_REPORT 512
#define PDBT_HID_MAX_DEVICES 16

struct pdbt_hid_create {
	uint64_t descriptor;        // user address of the report descriptor
	uint32_t descriptor_len;
	uint16_t vendor;
	uint16_t product;
	uint16_t version;
	uint16_t vendor_source;     // 1: Bluetooth SIG company id, 2: USB-IF vendor id (Device ID profile)
	uint32_t location;          // unique per device, from its address
	char name[64];
	char serial[32];            // the device address as text
	uint32_t id;                // out: the device
};

struct pdbt_hid_input {
	uint32_t id;
	uint32_t length;            // the report, its id first when the descriptor uses ids
	uint64_t data;
};

struct pdbt_hid_output {
	uint32_t id;
	uint8_t type;               // 1 output, 2 feature (IOHIDReportType)
	uint8_t report_id;
	uint16_t length;            // bytes after this header
};

#define PDBT_HID_CREATE  _IOWR('H', 1, struct pdbt_hid_create)
#define PDBT_HID_INPUT   _IOW('H', 2, struct pdbt_hid_input)
#define PDBT_HID_DESTROY _IOW('H', 3, uint32_t)

#endif
