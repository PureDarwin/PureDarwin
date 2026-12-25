// SPDX-License-Identifier: (MPL-2.0 OR BSD-2-Clause) AND ISC
// Copyright (c) 2026 nyg
//
// This file follows OpenBSD's bwfm driver closely and keeps its notice:
//
// Copyright (c) 2010-2016 Broadcom Corporation
// Copyright (c) 2016,2017 Patrick Wildt <patrick@blueri.se>
//
// Permission to use, copy, modify, and/or distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

#ifndef BROADCOM_PROTOCOL_H
#define BROADCOM_PROTOCOL_H

#include <stdint.h>

#define BCM_PACKED __attribute__((packed))

enum {
    kBcmChipBase = 0x18000000,
    kBcmChipID = 0x000,
    kBcmChipWatchdog = 0x080,
    kBcmChipEromPointer = 0x0fc,

    kBcmChipTypeAI = 1,
    kBcmChip43602 = 43602,
    kBcmRamBase43602 = 0x180000,

    kBcmCoreChipCommon = 0x800,
    kBcmCoreInternalMemory = 0x80e,
    kBcmCore80211 = 0x812,
    kBcmCorePMU = 0x827,
    kBcmCorePCIe2 = 0x83c,
    kBcmCoreARMCR4 = 0x83e,
    kBcmCoreGCI = 0x840,

    kBcmWrapIOControl = 0x408,
    kBcmWrapResetControl = 0x800,
    kBcmIOControlClock = 0x0001,
    kBcmIOControlForceGatedClock = 0x0002,
    kBcmIOControlCPUHalt = 0x0020,
    kBcmIOControlPhyClockEnable = 0x0004,
    kBcmIOControlPhyReset = 0x0008,
    kBcmResetControlInReset = 0x0001,

    kBcmCR4Capabilities = 0x04,
    kBcmCR4BankIndex = 0x40,
    kBcmCR4BankInfo = 0x44,
    kBcmCR4BankPDA = 0x4c,

    kBcmDescMask = 0xf,
    kBcmDescComponent = 0x1,
    kBcmDescMasterPort = 0x3,
    kBcmDescAddress = 0x5,
    kBcmDescAddress64 = 0x8,
    kBcmDescEnd = 0xf,
    kBcmSlaveTypeSlave = 0,
    kBcmSlaveTypeSlaveWrapper = 2,
    kBcmSlaveTypeMasterWrapper = 3,
    kBcmSlaveSize4K = 0,
    kBcmSlaveSize8K = 1,
    kBcmSlaveSizeDescriptor = 3,
};

enum {
    kBcmPCIWindow = 0x80,
    kBcmPCIWindowSize = 0x1000,
    kBcmPCILinkControl = 0xbc,
    kBcmPCILinkControlASPM = 0x3,

    kBcmPCIe2MailboxInt = 0x48,
    kBcmPCIe2MailboxMask = 0x4c,
    kBcmPCIe2ConfigAddress = 0x120,
    kBcmPCIe2ConfigData = 0x124,
    kBcmPCIe2HostToDevice0 = 0x140,

    kBcmMailboxFunction0 = 0x0300,
    kBcmMailboxDoorbells = 0x00ff0000,
};

enum {
    kBcmFirmwareRamSizeOffset = 0x6c,
    kBcmFirmwareRamSizeMagic = 0x534d4152,
    kBcmSeedMagic = 0xfeedc0de,
    kBcmSeedLength = 0x100,
};

enum {
    kBcmSharedFlags = 0x00,
    kBcmSharedConsole = 0x14,
    kBcmSharedMaxRxPost = 0x22,
    kBcmSharedRxDataOffset = 0x24,
    kBcmSharedDeviceMailbox = 0x2c,
    kBcmSharedRingInfo = 0x30,
    kBcmSharedScratchLength = 0x34,
    kBcmSharedScratchLow = 0x38,
    kBcmSharedScratchHigh = 0x3c,
    kBcmSharedRingUpdateLength = 0x40,
    kBcmSharedRingUpdateLow = 0x44,
    kBcmSharedRingUpdateHigh = 0x48,

    kBcmSharedVersionMask = 0xff,
    kBcmSharedVersion = 5,
    kBcmSharedIndexInHost = 0x10000,

    kBcmDeviceFirmwareHalted = 0x10000000,

    kBcmConsoleBuffer = 0x08,
    kBcmConsoleSize = 0x0c,
    kBcmConsoleWrite = 0x10,

    kBcmRingMemoryMaxItems = 0x04,
    kBcmRingMemoryItemSize = 0x06,
    kBcmRingMemoryBaseLow = 0x08,
    kBcmRingMemoryBaseHigh = 0x0c,
    kBcmRingMemoryEntry = 16,
};

struct BCM_PACKED BcmRingInfo {
    uint32_t ringMemory;
    uint32_t hostToDeviceWrite;
    uint32_t hostToDeviceRead;
    uint32_t deviceToHostWrite;
    uint32_t deviceToHostRead;
};

enum {
    kBcmMsgGeneralStatus = 0x01,
    kBcmMsgRingStatus = 0x02,
    kBcmMsgFlowCreate = 0x03,
    kBcmMsgFlowCreateDone = 0x04,
    kBcmMsgFlowDelete = 0x05,
    kBcmMsgFlowDeleteDone = 0x06,
    kBcmMsgIoctl = 0x09,
    kBcmMsgIoctlAck = 0x0a,
    kBcmMsgIoctlBufferPost = 0x0b,
    kBcmMsgIoctlDone = 0x0c,
    kBcmMsgEventBufferPost = 0x0d,
    kBcmMsgEvent = 0x0e,
    kBcmMsgTxPost = 0x0f,
    kBcmMsgTxStatus = 0x10,
    kBcmMsgRxBufferPost = 0x11,
    kBcmMsgRxDone = 0x12,
    kBcmMsgDeviceMailbox = 0x24,

    kBcmTxFlag8023 = 0x01,
};

struct BCM_PACKED BcmMsgHeader {
    uint8_t type;
    uint8_t interface;
    uint8_t flags;
    uint8_t reserved;
    uint32_t requestID;
};

struct BCM_PACKED BcmAddress {
    uint32_t low;
    uint32_t high;
};

struct BCM_PACKED BcmCompletion {
    BcmMsgHeader header;
    uint16_t status;
    uint16_t flowRing;
};

struct BCM_PACKED BcmIoctlRequest {
    BcmMsgHeader header;
    uint32_t command;
    uint16_t transaction;
    uint16_t inputLength;
    uint16_t outputLength;
    uint16_t reserved[3];
    BcmAddress buffer;
    uint32_t reserved2[2];
};

struct BCM_PACKED BcmControlBufferPost {
    BcmMsgHeader header;
    uint16_t length;
    uint16_t reserved[3];
    BcmAddress buffer;
    uint32_t reserved2[4];
};

struct BCM_PACKED BcmRxBufferPost {
    BcmMsgHeader header;
    uint16_t metadataLength;
    uint16_t dataLength;
    uint32_t reserved;
    BcmAddress metadata;
    BcmAddress data;
};

struct BCM_PACKED BcmTxPost {
    BcmMsgHeader header;
    uint8_t ethernetHeader[14];
    uint8_t flags;
    uint8_t segments;
    BcmAddress metadata;
    BcmAddress data;
    uint16_t metadataLength;
    uint16_t dataLength;
    uint32_t reserved;
};

struct BCM_PACKED BcmFlowCreate {
    BcmMsgHeader header;
    uint8_t destination[6];
    uint8_t source[6];
    uint8_t tid;
    uint8_t interfaceFlags;
    uint16_t flowRing;
    uint8_t trafficClass;
    uint8_t priority;
    uint16_t interruptVector;
    uint16_t maxItems;
    uint16_t itemSize;
    BcmAddress ring;
};

struct BCM_PACKED BcmFlowDelete {
    BcmMsgHeader header;
    uint16_t flowRing;
    uint16_t reason;
    uint32_t reserved[7];
};

struct BCM_PACKED BcmIoctlDone {
    BcmCompletion completion;
    uint16_t responseLength;
    uint16_t transaction;
    uint32_t command;
    uint32_t reserved;
};

struct BCM_PACKED BcmEventDone {
    BcmCompletion completion;
    uint16_t length;
    uint16_t sequence;
    uint16_t reserved[4];
};

struct BCM_PACKED BcmTxStatus {
    BcmCompletion completion;
    uint16_t metadataLength;
    uint16_t status;
};

struct BCM_PACKED BcmRxDone {
    BcmCompletion completion;
    uint16_t metadataLength;
    uint16_t dataLength;
    uint16_t dataOffset;
    uint16_t flags;
    uint32_t status0;
    uint32_t status1;
    uint32_t reserved;
};

struct BCM_PACKED BcmDeviceMailbox {
    BcmCompletion completion;
    uint32_t data;
    uint32_t reserved[2];
};

static_assert(sizeof(BcmIoctlRequest) == 40, "ioctl request is 40 bytes");
static_assert(sizeof(BcmControlBufferPost) == 40, "control buffer post is 40 bytes");
static_assert(sizeof(BcmRxBufferPost) == 32, "rx buffer post is 32 bytes");
static_assert(sizeof(BcmTxPost) == 48, "tx post is 48 bytes");
static_assert(sizeof(BcmFlowCreate) == 40, "flow ring create is 40 bytes");
static_assert(sizeof(BcmFlowDelete) == 40, "flow ring delete is 40 bytes");
static_assert(sizeof(BcmIoctlDone) == 24, "ioctl completion is 24 bytes");
static_assert(sizeof(BcmEventDone) == 24, "event completion is 24 bytes");
static_assert(sizeof(BcmTxStatus) == 16, "tx status is 16 bytes");
static_assert(sizeof(BcmRxDone) == 32, "rx completion is 32 bytes");

#endif
