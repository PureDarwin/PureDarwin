// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Copyright (c) 2026 nyg

#ifndef BROADCOM_WIFI_H
#define BROADCOM_WIFI_H

#include <stddef.h>
#include <stdint.h>
#include <sys/kpi_mbuf.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ieee80211com;
struct bcm_wifi;

int bcm_bus_command(void *bus, uint32_t command, void *buffer, size_t length, int set);
int bcm_bus_tx_ready(void *bus);
int bcm_bus_transmit(void *bus, mbuf_t m);
void bcm_bus_close_flow(void *bus);
void bcm_bus_wait_eapol(void *bus);

struct bcm_wifi *bcm_wifi_attach(void *bus, int debug);
struct ieee80211com *bcm_wifi_ic(struct bcm_wifi *sc);
void bcm_wifi_stop(struct bcm_wifi *sc);
void bcm_wifi_detach(struct bcm_wifi *sc);
void bcm_wifi_event(struct bcm_wifi *sc, mbuf_t m);
void bcm_wifi_frame(struct bcm_wifi *sc, mbuf_t m);
void bcm_wifi_tx_restart(struct bcm_wifi *sc);

#ifdef __cplusplus
}
#endif

#endif
