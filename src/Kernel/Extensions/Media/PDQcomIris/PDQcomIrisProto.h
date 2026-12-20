// PDQcomIrisProto.h - the packet numbers of spec 5
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDQCOMIRISPROTO_H
#define PDQCOMIRISPROTO_H

// spec 5: packet types
enum {
	kCmdSysInit = 0x00010001,
	kCmdSysCollapse = 0x00010002,
	kCmdSys5 = 0x00010005,
	kCmdSysGet = 0x00010006,
	kCmdOpen = 0x00010007,
	kCmdClose = 0x00010008,
	kCmdSetProperty = 0x00011001,
	kCmdGiveBuffer = 0x00011002,
	kCmdLoad = 0x00211001,
	kCmdStart = 0x00211002,
	kCmdStop = 0x00211003,
	kCmdInput = 0x00211004,
	kCmdOutput = 0x00211005,
	kCmdFlush = 0x00211008,
	kCmdTakeBuffer = 0x0021100b,
	kCmdRelease = 0x0021100c,
	kCmdContinue = 0x0021100d,

	kMsgSysInit = 0x00020001,
	kMsgOpen = 0x00020006,
	kMsgClose = 0x00020007,
	kMsgSysProperty = 0x0002000a,
	kMsgEvent = 0x00021001,
	kMsgLoad = 0x00221001,
	kMsgStart = 0x00221002,
	kMsgStop = 0x00221003,
	kMsgFlush = 0x00221006,
	kMsgInput = 0x00221007,
	kMsgOutput = 0x00221008,
	kMsgRelease = 0x0022100a,
	kMsgBufferBack = 0x0022100c,

	kEventSequence = 0x01000003,    // spec 6.3
	kFlushFirst = 0x01000002,       // spec 6.5
	kFlushSecond = 0x01000004,
	kEosIova = 0xdeadb000,          // spec 5.4: the end-of-stream marker's address, never mapped
	kInputBufBytes = 0x6c0000,      // spec 5.4: the input buffer size for H.264
};

#endif
