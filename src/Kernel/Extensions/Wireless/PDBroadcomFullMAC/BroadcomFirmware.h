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

#ifndef BROADCOM_FIRMWARE_H
#define BROADCOM_FIRMWARE_H

#include <stddef.h>
#include <stdint.h>

#define BCM_FW_PACKED __attribute__((packed))

enum {
    BCM_DCMD_UP = 2,
    BCM_DCMD_DOWN = 3,
    BCM_DCMD_SET_INFRA = 20,
    BCM_DCMD_SET_SSID = 26,
    BCM_DCMD_DISASSOC = 52,
    BCM_DCMD_SET_PM = 86,
    BCM_DCMD_SET_AP = 118,
    BCM_DCMD_GET_BANDLIST = 140,
    BCM_DCMD_SET_SCAN_CHANNEL_TIME = 185,
    BCM_DCMD_SET_SCAN_UNASSOC_TIME = 187,
    BCM_DCMD_SET_SCAN_PASSIVE_TIME = 258,
    BCM_DCMD_GET_VAR = 262,
    BCM_DCMD_SET_VAR = 263,
};

enum {
    BCM_BAND_5G = 1,
    BCM_BAND_2G = 2,
};

enum {
    BCM_WPA_AUTH_DISABLED = 0x0000,
    BCM_WPA_AUTH_WPA_PSK = 0x0004,
    BCM_WPA_AUTH_WPA2_PSK = 0x0080,

    BCM_WSEC_NONE = 0,
    BCM_WSEC_TKIP = 2,
    BCM_WSEC_AES = 4,

    BCM_CRYPTO_ALGO_TKIP = 2,
    BCM_CRYPTO_ALGO_AES_CCM = 4,

    BCM_KEY_PRIMARY = 0x2,
};

enum {
    BCM_CHANSPEC_CHANNEL = 0x00ff,

    BCM_AC_SIDEBAND_MASK = 0x0700,
    BCM_AC_SIDEBAND_LLL = 0x0000,
    BCM_AC_SIDEBAND_LLU = 0x0100,
    BCM_AC_SIDEBAND_LUL = 0x0200,
    BCM_AC_BW_MASK = 0x3800,
    BCM_AC_BW_40 = 0x1800,
    BCM_AC_BW_80 = 0x2000,
};

enum {
    BCM_EVENT_SET_SSID = 0,
    BCM_EVENT_AUTH = 3,
    BCM_EVENT_DEAUTH = 5,
    BCM_EVENT_DEAUTH_IND = 6,
    BCM_EVENT_ASSOC = 7,
    BCM_EVENT_DISASSOC = 11,
    BCM_EVENT_DISASSOC_IND = 12,
    BCM_EVENT_LINK = 16,
    BCM_EVENT_IF = 54,
    BCM_EVENT_ESCAN_RESULT = 69,
    BCM_EVENT_COUNT = 139,

    BCM_STATUS_SUCCESS = 0,
    BCM_STATUS_ABORT = 4,
    BCM_STATUS_UNSOLICITED = 6,
    BCM_STATUS_PARTIAL = 8,

    BCM_LINK_UP_FLAG = 0x1,
};

#define BCM_ETHERTYPE_EVENT 0x886c
#define BCM_EVENT_MASK_BYTES ((BCM_EVENT_COUNT + 7) / 8)

struct BCM_FW_PACKED bcm_event_frame {
    uint8_t destination[6];
    uint8_t source[6];
    uint16_t ethertype;
    uint16_t subtype;
    uint16_t length;
    uint8_t version;
    uint8_t oui[3];
    uint16_t usr_subtype;
    uint16_t event_version;
    uint16_t flags;
    uint32_t type;
    uint32_t status;
    uint32_t reason;
    uint32_t auth_type;
    uint32_t data_length;
    uint8_t address[6];
    char ifname[16];
    uint8_t ifindex;
    uint8_t bsscfg;
};

struct BCM_FW_PACKED bcm_ssid {
    uint32_t length;
    uint8_t ssid[32];
};

struct BCM_FW_PACKED bcm_escan_results {
    uint32_t buffer_length;
    uint32_t version;
    uint16_t sync_id;
    uint16_t bss_count;
};

struct BCM_FW_PACKED bcm_bss_info {
    uint32_t version;
    uint32_t length;
    uint8_t bssid[6];
    uint16_t beacon_period;
    uint16_t capability;
    uint8_t ssid_length;
    uint8_t ssid[32];
    uint8_t reserved0;
    uint32_t rate_count;
    uint8_t rates[16];
    uint16_t chanspec;
    uint16_t atim_window;
    uint8_t dtim_period;
    uint8_t reserved1;
    int16_t rssi;
    int8_t noise;
    uint8_t ht_capable;
    uint16_t reserved2;
    uint32_t ht_capabilities;
    uint8_t control_channel;
    uint8_t reserved3[7];
    uint8_t flags;
    uint8_t reserved4[3];
    uint8_t basic_mcs[16];
    uint16_t ie_offset;
    uint16_t reserved5;
    uint32_t ie_length;
    int16_t snr;
    uint16_t reserved6;
};

#define BCM_BSS_INFO_MAX 2048

struct BCM_FW_PACKED bcm_escan {
    uint32_t version;
    uint16_t action;
    uint16_t sync_id;
    struct bcm_ssid ssid;
    uint8_t bssid[6];
    int8_t bss_type;
    uint8_t scan_type;
    int32_t probes;
    int32_t active_time;
    int32_t passive_time;
    int32_t home_time;
    uint32_t channel_count;
};

enum {
    BCM_ESCAN_VERSION = 1,
    BCM_ESCAN_START = 1,
    BCM_ESCAN_SYNC_ID = 0x1234,
    BCM_BSS_TYPE_ANY = 2,
    BCM_SCAN_ACTIVE = 0,
    BCM_SCAN_PASSIVE = 1,
};

struct BCM_FW_PACKED bcm_join {
    struct bcm_ssid ssid;
    uint8_t scan_type;
    uint8_t reserved[3];
    int32_t probes;
    int32_t active_time;
    int32_t passive_time;
    int32_t home_time;
    uint8_t bssid[6];
    uint16_t reserved2;
    uint32_t chanspec_count;
};

struct BCM_FW_PACKED bcm_set_ssid {
    struct bcm_ssid ssid;
    uint8_t bssid[6];
    uint16_t reserved;
    uint32_t chanspec_count;
};

struct BCM_FW_PACKED bcm_join_pref {
    uint8_t rssi_delta_type;
    uint8_t rssi_delta_length;
    uint8_t rssi_delta_gain;
    uint8_t rssi_delta_band;
    uint8_t rssi_type;
    uint8_t rssi_length;
    uint8_t rssi_reserved[2];
};

enum {
    BCM_JOIN_PREF_RSSI = 1,
    BCM_JOIN_PREF_RSSI_DELTA = 4,
};

struct BCM_FW_PACKED bcm_wsec_key {
    uint32_t index;
    uint32_t length;
    uint8_t data[32];
    uint32_t reserved0[18];
    uint32_t algorithm;
    uint32_t flags;
    uint32_t reserved1[3];
    uint32_t iv_initialized;
    uint32_t reserved2;
    uint32_t rx_iv_high;
    uint16_t rx_iv_low;
    uint16_t reserved3;
    uint32_t reserved4[2];
    uint8_t address[6];
    uint16_t reserved5;
};

#ifdef __cplusplus
#define BCM_FW_ASSERT(e, m) static_assert(e, m)
#else
#define BCM_FW_ASSERT(e, m) _Static_assert(e, m)
#endif

BCM_FW_ASSERT(sizeof(struct bcm_event_frame) == 72, "event frame is 72 bytes");
BCM_FW_ASSERT(sizeof(struct bcm_bss_info) == 128, "bss info is 128 bytes");
BCM_FW_ASSERT(offsetof(struct bcm_bss_info, chanspec) == 72, "chanspec at 72");
BCM_FW_ASSERT(offsetof(struct bcm_bss_info, rssi) == 78, "rssi at 78");
BCM_FW_ASSERT(offsetof(struct bcm_bss_info, flags) == 96, "flags at 96");
BCM_FW_ASSERT(offsetof(struct bcm_bss_info, ie_offset) == 116, "ie offset at 116");
BCM_FW_ASSERT(sizeof(struct bcm_escan) == 72, "escan is 72 bytes");
BCM_FW_ASSERT(sizeof(struct bcm_join) == 68, "join is 68 bytes");
BCM_FW_ASSERT(sizeof(struct bcm_set_ssid) == 48, "set ssid is 48 bytes");
BCM_FW_ASSERT(sizeof(struct bcm_wsec_key) == 164, "wsec key is 164 bytes");

#endif
