// PDBluetoothHCI.h - the user client of a Bluetooth controller, for the host stack in userland
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// IOServiceOpen on a PDUSBBluetooth service, one client at a time.
// - kPDBTMethodSendCommand takes one HCI command, kPDBTMethodSendACL one ACL data packet, as its
//   structure input, without a packet indicator.
// - Queued packets carry the H4 packet indicator first, as on a UART (Bluetooth Core 5.4, Vol 4,
//   Part A, section 2).
// - Events and ACL data arrive in the shared IODataQueue of memory type 0 (IOConnectMapMemory64),
//   one packet per entry; the data-available message goes to the port set with
//   IOConnectSetNotificationPort (type 0). When the controller goes away, a last entry of the
//   single byte PDBT_H4_GONE is queued, and every method returns kIOReturnOffline from then on.
//   When a packet finds the queue full, the single byte PDBT_H4_OVERFLOW is queued instead and
//   nothing after it: the host has lost a packet and is out of step with the controller, so it
//   closes and starts over. Room for that last entry is always kept.
#ifndef PD_BLUETOOTH_HCI_H
#define PD_BLUETOOTH_HCI_H

#include <stdint.h>

#define kPDBluetoothHCIClass "PDUSBBluetooth"

#define PDBT_H4_GONE 0x00   // not a packet: the controller is gone
#define PDBT_H4_OVERFLOW 0xff   // not a packet: packets were lost, the queue ends here
#define PDBT_H4_CMD 0x01
#define PDBT_H4_ACL 0x02
#define PDBT_H4_SCO 0x03
#define PDBT_H4_EVT 0x04
#define PDBT_H4_ISO 0x05

// the largest packet queued, the indicator included; a sent packet is one byte shorter
#define PDBT_MAX_PACKET 4096

enum {
	kPDBTMethodSendCommand, // struct in: one command
	kPDBTMethodSendACL,     // struct in: one ACL data packet
	kPDBTMethodInfo,        // struct out: struct pdbt_info
	kPDBTMethodCount
};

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

#endif
