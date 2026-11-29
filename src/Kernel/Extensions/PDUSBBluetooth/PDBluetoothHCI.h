// PDBluetoothHCI.h - the /dev/bthciN interface of a Bluetooth controller, for the host stack in userland
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// One open at a time. Packets carry the H4 packet indicator first, as on a UART
// (Bluetooth Core 5.4, Vol 4, Part A, section 2). One write() is one packet: a command
// or ACL data. One read() returns one whole packet: an event or ACL data. A read with a
// buffer shorter than the packet gets the head of it, the rest is dropped.
#ifndef PD_BLUETOOTH_HCI_H
#define PD_BLUETOOTH_HCI_H

#include <stdint.h>
#include <sys/ioccom.h>

#define PDBT_H4_CMD 0x01
#define PDBT_H4_ACL 0x02
#define PDBT_H4_SCO 0x03
#define PDBT_H4_EVT 0x04
#define PDBT_H4_ISO 0x05

// the largest packet a read() returns or a write() takes, the indicator included
#define PDBT_MAX_PACKET 4096

struct pdbt_info {
	uint16_t vendor;        // idVendor
	uint16_t product;       // idProduct
	uint16_t release;       // bcdDevice
	uint8_t interface;      // bInterfaceNumber of the HCI interface
	uint8_t reserved;
	uint16_t acl_out_max;   // wMaxPacketSize of the bulk out endpoint
	uint16_t evt_max;       // wMaxPacketSize of the interrupt endpoint
	uint32_t dropped;       // input packets dropped since open, the queue was full
};

// a control transfer on the default pipe, for vendor firmware loaders
struct pdbt_ctrl {
	uint8_t bmRequestType;
	uint8_t bRequest;
	uint16_t wValue;
	uint16_t wIndex;
	uint16_t wLength;       // at most PDBT_MAX_PACKET
	uint32_t timeout_ms;    // 0: 5000
	uint32_t actual;        // out: bytes moved
	uint64_t data;          // user address of wLength bytes
};

// raw bytes to the bulk out endpoint, without an indicator (some loaders send commands there)
struct pdbt_bulk {
	uint32_t length;        // at most PDBT_MAX_PACKET
	uint32_t timeout_ms;    // 0: 5000
	uint64_t data;
};

#define PDBT_IOC_INFO  _IOR('B', 1, struct pdbt_info)
#define PDBT_IOC_CTRL  _IOWR('B', 2, struct pdbt_ctrl)
#define PDBT_IOC_BULK  _IOW('B', 3, struct pdbt_bulk)
#define PDBT_IOC_FLUSH _IO('B', 4)      // drop the queued input

#endif
