// pdbt_xpc.h - pdbluetoothd's XPC service, for btutil
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A request is a dictionary: PDBT_KEY_COMMAND and that command's keys. The service answers on the
// same connection with one message per line of output (PDBT_KEY_LINE), the last one carrying
// PDBT_KEY_DONE. Root only.
#ifndef PDBT_XPC_H
#define PDBT_XPC_H

#define PDBT_SERVICE "org.puredarwin.bluetoothd"

#define PDBT_KEY_COMMAND "command"
#define PDBT_KEY_SECONDS "seconds"  // int64, scan
#define PDBT_KEY_ADDRESS "address"  // string, pair and remove: aa:bb:cc:dd:ee:ff[/public|/random]
#define PDBT_KEY_PASSKEY "passkey"  // int64, pair: the passkey to type, 0..999999
#define PDBT_KEY_LINE "line"        // string, a line of output
#define PDBT_KEY_DONE "done"        // bool, the command is over

#define PDBT_CMD_SCAN "scan"
#define PDBT_CMD_PAIR "pair"
#define PDBT_CMD_REMOVE "remove"
#define PDBT_CMD_LIST "list"
#define PDBT_CMD_STATUS "status"

#endif
