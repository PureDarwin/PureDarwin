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

#include <mach/mach_types.h>

#include <net80211/ieee80211_var.h>

#include "BroadcomFirmware.h"
#include "BroadcomWiFi.h"

extern thread_t current_thread(void);

enum {
    BCM_JOIN_SECONDS = 10,
    BCM_EVENT_BACKLOG = 512,
    BCM_SCAN_RETRY_SECONDS = 2,
    BCM_IE_BUFFER = 257,
};

struct bcm_wifi {
    struct ieee80211com ic;
    void *bus;
    int (*parent_newstate)(struct ieee80211com *, enum ieee80211_state, int);
    struct task event_task;
    struct mbuf_list events;
    struct timeout scan_retry;
    thread_t owner;
    int depth;
};

static const uint8_t bcm_channels_2ghz[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 };
static const uint8_t bcm_channels_5ghz[] = {
    36, 40, 44, 48, 52, 56, 60, 64, 100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
    149, 153, 157, 161, 165,
};
static const uint8_t bcm_oui[3] = { 0x00, 0x10, 0x18 };

static void
bcm_enter(struct bcm_wifi *sc)
{
    thread_t self = current_thread();

    if (sc->owner == self) {
        sc->depth++;
        return;
    }
    while (sc->owner != NULL)
        tsleep_nsec(&sc->owner, 0, "bcmwifi", INFSLP);
    sc->owner = self;
    sc->depth = 1;
}

static void
bcm_leave(struct bcm_wifi *sc)
{
    if (--sc->depth == 0) {
        sc->owner = NULL;
        wakeup(&sc->owner);
    }
}

static int
bcm_cmd(struct bcm_wifi *sc, uint32_t command, void *buffer, size_t length, int set)
{
    return bcm_bus_command(sc->bus, command, buffer, length, set);
}

static int
bcm_cmd_set_int(struct bcm_wifi *sc, uint32_t command, uint32_t value)
{
    uint32_t le = htole32(value);

    return bcm_cmd(sc, command, &le, sizeof(le), 1);
}

static int
bcm_var(struct bcm_wifi *sc, const char *name, void *data, size_t length, int set)
{
    size_t name_length = strlen(name) + 1;
    size_t total = name_length + length;
    uint8_t *buffer = malloc(total, M_TEMP, M_WAITOK | M_ZERO);
    int error;

    if (buffer == NULL)
        return ENOMEM;
    memcpy(buffer, name, name_length);
    if (set)
        memcpy(buffer + name_length, data, length);
    error = bcm_cmd(sc, set ? BCM_DCMD_SET_VAR : BCM_DCMD_GET_VAR, buffer, total, set);
    if (error == 0 && !set)
        memcpy(data, buffer, length);
    free(buffer, M_TEMP, total);
    return error;
}

static int
bcm_var_set_int(struct bcm_wifi *sc, const char *name, uint32_t value)
{
    uint32_t le = htole32(value);

    return bcm_var(sc, name, &le, sizeof(le), 1);
}

static int
bcm_var_get_int(struct bcm_wifi *sc, const char *name, uint32_t *value)
{
    uint32_t le = 0;
    int error = bcm_var(sc, name, &le, sizeof(le), 0);

    *value = letoh32(le);
    return error;
}

static int
bcm_chanspec_channel(uint16_t spec)
{
    int channel = spec & BCM_CHANSPEC_CHANNEL;
    int sideband = spec & BCM_AC_SIDEBAND_MASK;

    switch (spec & BCM_AC_BW_MASK) {
    case BCM_AC_BW_40:
        channel += sideband == BCM_AC_SIDEBAND_LLL ? -2 : 2;
        break;
    case BCM_AC_BW_80:
        if (sideband == BCM_AC_SIDEBAND_LLL)
            channel -= 6;
        else if (sideband == BCM_AC_SIDEBAND_LLU)
            channel -= 2;
        else if (sideband == BCM_AC_SIDEBAND_LUL)
            channel += 2;
        else
            channel += 6;
        break;
    }
    return channel;
}

static void
bcm_scan_node(struct bcm_wifi *sc, const uint8_t *bytes, size_t length)
{
    struct ieee80211com *ic = &sc->ic;
    struct ifnet *ifp = &ic->ic_if;
    const struct bcm_bss_info *bss = (const struct bcm_bss_info *)bytes;
    struct ieee80211_rxinfo rxi;
    struct ieee80211_frame *wh;
    struct ieee80211_node *ni;
    size_t ie_offset = letoh16(bss->ie_offset);
    size_t ie_length = letoh32(bss->ie_length);
    size_t frame_length = sizeof(*wh) + 12 + ie_length;
    unsigned int chunks = 1;
    uint8_t *frm;
    mbuf_t m;
    int channel;

    if (ie_offset < sizeof(*bss) || ie_offset > length || ie_length > length - ie_offset || frame_length > MCLBYTES)
        return;
    if (mbuf_allocpacket(MBUF_DONTWAIT, frame_length, &chunks, &m) != 0)
        return;
    wh = mtod(m, struct ieee80211_frame *);
    wh->i_fc[0] = IEEE80211_FC0_VERSION_0 | IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_BEACON;
    wh->i_fc[1] = IEEE80211_FC1_DIR_NODS;
    memset(wh->i_dur, 0, sizeof(wh->i_dur));
    IEEE80211_ADDR_COPY(wh->i_addr1, etherbroadcastaddr);
    IEEE80211_ADDR_COPY(wh->i_addr2, bss->bssid);
    IEEE80211_ADDR_COPY(wh->i_addr3, bss->bssid);
    memset(wh->i_seq, 0, sizeof(wh->i_seq));
    frm = (uint8_t *)(wh + 1);
    memset(frm, 0, 8);
    memcpy(frm + 8, &bss->beacon_period, 2);
    memcpy(frm + 10, &bss->capability, 2);
    memcpy(frm + 12, bytes + ie_offset, ie_length);
    M_SETLEN(m, frame_length);
    M_SETPKTLEN(m, frame_length);

    channel = bcm_chanspec_channel(letoh16(bss->chanspec));
    memset(&rxi, 0, sizeof(rxi));
    rxi.rxi_rssi = (int16_t)letoh16(bss->rssi);
    if (channel > 0 && channel <= IEEE80211_CHAN_MAX && ic->ic_channels[channel].ic_flags != 0)
        rxi.rxi_chan = channel;
    ni = ieee80211_find_rxnode(ic, wh);
    ieee80211_input(ifp, m, ni, &rxi);
    ieee80211_release_node(ic, ni);
}

static void
bcm_escan_results(struct bcm_wifi *sc, const uint8_t *data, size_t length)
{
    struct bcm_escan_results results;
    unsigned int count;

    if (length < sizeof(results))
        return;
    memcpy(&results, data, sizeof(results));
    data += sizeof(results);
    length -= sizeof(results);
    count = letoh16(results.bss_count);
    for (unsigned int i = 0; i < count && length >= sizeof(struct bcm_bss_info); i++) {
        struct bcm_bss_info bss;
        size_t bss_length;

        memcpy(&bss, data, sizeof(bss));
        bss_length = letoh32(bss.length);
        if (bss_length < sizeof(bss) || bss_length > length || bss_length > BCM_BSS_INFO_MAX)
            break;
        bcm_scan_node(sc, data, bss_length);
        data += bss_length;
        length -= bss_length;
    }
}

static int
bcm_escan_request(struct bcm_wifi *sc, int abort)
{
    struct ieee80211com *ic = &sc->ic;
    int with_ssid = !abort && (ic->ic_flags & IEEE80211_F_ASCAN) && ic->ic_des_esslen > 0 &&
        ic->ic_des_esslen <= IEEE80211_NWID_LEN;
    size_t length = sizeof(struct bcm_escan) + (abort ? sizeof(uint32_t) : 0) +
        (with_ssid ? sizeof(struct bcm_ssid) : 0);
    uint32_t channel_count = (with_ssid ? 1u << 16 : 0) | (abort ? 1 : 0);
    struct bcm_escan *p = malloc(length, M_TEMP, M_WAITOK | M_ZERO);
    struct bcm_ssid *ssid;
    int error;

    if (p == NULL)
        return ENOMEM;
    p->version = htole32(BCM_ESCAN_VERSION);
    p->action = htole16(BCM_ESCAN_START);
    p->sync_id = htole16(BCM_ESCAN_SYNC_ID);
    memset(p->bssid, 0xff, sizeof(p->bssid));
    p->bss_type = BCM_BSS_TYPE_ANY;
    p->scan_type = with_ssid ? BCM_SCAN_ACTIVE : BCM_SCAN_PASSIVE;
    p->probes = p->active_time = p->passive_time = p->home_time = htole32(-1);
    p->channel_count = htole32(channel_count);
    if (abort) {
        uint16_t none = htole16(0xffff);

        memcpy(p + 1, &none, sizeof(none));
    }
    if (with_ssid) {
        ssid = (struct bcm_ssid *)(p + 1);
        ssid->length = htole32(ic->ic_des_esslen);
        memcpy(ssid->ssid, ic->ic_des_essid, ic->ic_des_esslen);
    }
    error = bcm_var(sc, "escan", p, length, 1);
    free(p, M_TEMP, length);
    if (error != 0 && !abort)
        printf("bcmwifi: scan request failed: %d\n", error);
    return error;
}

static void
bcm_scan_retry(void *arg)
{
    struct bcm_wifi *sc = arg;
    struct ifnet *ifp = &sc->ic.ic_if;

    if ((ifp->if_flags & IFF_RUNNING) && sc->ic.ic_state == IEEE80211_S_SCAN)
        ieee80211_end_scan(ifp);
}

static uint32_t
bcm_wsec_for(enum ieee80211_cipher cipher)
{
    switch (cipher) {
    case IEEE80211_CIPHER_TKIP:
        return BCM_WSEC_TKIP;
    case IEEE80211_CIPHER_CCMP:
        return BCM_WSEC_AES;
    default:
        return 0;
    }
}

static void
bcm_join(struct bcm_wifi *sc)
{
    struct ieee80211com *ic = &sc->ic;
    struct ieee80211_node *ni = ic->ic_bss;
    struct bcm_join join;
    uint32_t wpa_auth = BCM_WPA_AUTH_DISABLED, wsec = BCM_WSEC_NONE;

    if (ic->ic_flags & IEEE80211_F_RSNON) {
        uint8_t *ie = malloc(BCM_IE_BUFFER, M_TEMP, M_WAITOK | M_ZERO);
        uint8_t *end;

        if (ni->ni_rsnprotos == IEEE80211_PROTO_WPA) {
            end = ieee80211_add_wpa(ie, ic, ni);
            wpa_auth = BCM_WPA_AUTH_WPA_PSK;
        } else {
            end = ieee80211_add_rsn(ie, ic, ni);
            wpa_auth = BCM_WPA_AUTH_WPA2_PSK;
        }
        bcm_var(sc, "wpaie", ie, end - ie, 1);
        free(ie, M_TEMP, BCM_IE_BUFFER);
        wsec = bcm_wsec_for(ni->ni_rsncipher) | bcm_wsec_for(ni->ni_rsngroupcipher);
    }
    bcm_var_set_int(sc, "wpa_auth", wpa_auth);
    bcm_var_set_int(sc, "wsec", wsec);
    bcm_var_set_int(sc, "auth", 0);
    bcm_var_set_int(sc, "mfp", 0);

    memset(&join, 0, sizeof(join));
    join.ssid.length = htole32(ic->ic_des_esslen);
    memcpy(join.ssid.ssid, ic->ic_des_essid, ic->ic_des_esslen);
    join.scan_type = 0xff;
    join.probes = join.active_time = join.passive_time = join.home_time = htole32(-1);
    IEEE80211_ADDR_COPY(join.bssid, ni->ni_bssid);
    if (bcm_var(sc, "join", &join, sizeof(join), 1) != 0) {
        struct bcm_set_ssid set;

        memset(&set, 0, sizeof(set));
        set.ssid = join.ssid;
        IEEE80211_ADDR_COPY(set.bssid, ni->ni_bssid);
        bcm_cmd(sc, BCM_DCMD_SET_SSID, &set, sizeof(set), 1);
    }
    printf("bcmwifi: joining %s on channel %u\n", ether_sprintf(ni->ni_bssid), ieee80211_chan2ieee(ic, ni->ni_chan));
}

static int
bcm_newstate(struct ieee80211com *ic, enum ieee80211_state nstate, int arg)
{
    struct bcm_wifi *sc = ic->ic_softc;
    struct ifnet *ifp = &ic->ic_if;
    int error = 0;

    bcm_enter(sc);
    if (ifp->if_flags & IFF_DEBUG)
        printf("bcmwifi: %s -> %s\n", ieee80211_state_name[ic->ic_state], ieee80211_state_name[nstate]);
    switch (nstate) {
    case IEEE80211_S_INIT:
        timeout_del(&sc->scan_retry);
        if (ic->ic_state == IEEE80211_S_SCAN)
            bcm_escan_request(sc, 1);
        error = sc->parent_newstate(ic, nstate, arg);
        break;
    case IEEE80211_S_SCAN:
        timeout_del(&sc->scan_retry);
        if (ic->ic_state > IEEE80211_S_SCAN)
            bcm_cmd(sc, BCM_DCMD_DISASSOC, NULL, 0, 1);
        if (bcm_escan_request(sc, 0) != 0)
            timeout_add_sec(&sc->scan_retry, BCM_SCAN_RETRY_SECONDS);
        if (ic->ic_state != IEEE80211_S_SCAN) {
            ieee80211_set_link_state(ic, LINK_STATE_DOWN);
            ieee80211_free_allnodes(ic, 1);
            ic->ic_state = IEEE80211_S_SCAN;
        }
        break;
    case IEEE80211_S_AUTH:
        timeout_del(&sc->scan_retry);
        ieee80211_crypto_clear_groupkeys(ic);
        ic->ic_bss->ni_rsn_supp_state = RSNA_SUPP_INITIALIZE;
        bcm_join(sc);
        ic->ic_state = IEEE80211_S_AUTH;
        if (ic->ic_flags & IEEE80211_F_RSNON)
            ic->ic_bss->ni_rsn_supp_state = RSNA_SUPP_PTKSTART;
        ic->ic_mgt_timer = BCM_JOIN_SECONDS;
        ifp->if_timer = 1;
        break;
    case IEEE80211_S_ASSOC:
        error = sc->parent_newstate(ic, nstate, arg);
        ic->ic_mgt_timer = BCM_JOIN_SECONDS;
        ifp->if_timer = 1;
        break;
    case IEEE80211_S_RUN:
        if (ic->ic_bss->ni_rates.rs_nrates == 0)
            ic->ic_bss->ni_rates = IEEE80211_IS_CHAN_5GHZ(ic->ic_bss->ni_chan) ? ieee80211_std_rateset_11a : ieee80211_std_rateset_11g;
        if (ic->ic_bss->ni_txrate >= ic->ic_bss->ni_rates.rs_nrates)
            ic->ic_bss->ni_txrate = 0;
        error = sc->parent_newstate(ic, nstate, arg);
        printf("bcmwifi: associated with %s\n", ether_sprintf(ic->ic_bss->ni_bssid));
        break;
    }
    bcm_leave(sc);
    return error;
}

static int
bcm_send_mgmt(struct ieee80211com *ic, struct ieee80211_node *ni, int type, int arg1, int arg2)
{
    return 0;
}

static int
bcm_set_key(struct ieee80211com *ic, struct ieee80211_node *ni, struct ieee80211_key *k)
{
    struct bcm_wifi *sc = ic->ic_softc;
    struct bcm_wsec_key key;
    int group = (k->k_flags & IEEE80211_KEY_GROUP) != 0;
    uint32_t wsec = 0;
    int error;

    if (k->k_flags & IEEE80211_KEY_IGTK)
        return 0;
    if ((k->k_cipher != IEEE80211_CIPHER_CCMP && k->k_cipher != IEEE80211_CIPHER_TKIP) ||
        k->k_len > sizeof(key.data) || (!group && ni == NULL))
        return EINVAL;

    bcm_enter(sc);
    if (!group)
        bcm_bus_wait_eapol(sc->bus);
    memset(&key, 0, sizeof(key));
    key.index = htole32(group ? k->k_id : 0);
    key.length = htole32(k->k_len);
    memcpy(key.data, k->k_key, k->k_len);
    key.algorithm = htole32(k->k_cipher == IEEE80211_CIPHER_CCMP ? BCM_CRYPTO_ALGO_AES_CCM : BCM_CRYPTO_ALGO_TKIP);
    if (group)
        key.flags = htole32(BCM_KEY_PRIMARY);
    else
        IEEE80211_ADDR_COPY(key.address, ni->ni_macaddr);
    error = bcm_var(sc, "wsec_key", &key, sizeof(key), 1);
    explicit_bzero(&key, sizeof(key));
    if (error == 0 && bcm_var_get_int(sc, "wsec", &wsec) == 0)
        bcm_var_set_int(sc, "wsec", wsec | bcm_wsec_for(k->k_cipher));
    bcm_leave(sc);
    if (error != 0)
        printf("bcmwifi: %s key not set: %d\n", group ? "group" : "pairwise", error);
    return error != 0 ? EIO : 0;
}

static void
bcm_delete_key(struct ieee80211com *ic, struct ieee80211_node *ni, struct ieee80211_key *k)
{
    struct bcm_wifi *sc = ic->ic_softc;
    struct bcm_wsec_key key;

    if (!(ic->ic_if.if_flags & IFF_RUNNING) || (k->k_flags & IEEE80211_KEY_IGTK))
        return;
    memset(&key, 0, sizeof(key));
    key.index = htole32((k->k_flags & IEEE80211_KEY_GROUP) ? k->k_id : 0);
    key.flags = htole32(BCM_KEY_PRIMARY);
    bcm_enter(sc);
    bcm_var(sc, "wsec_key", &key, sizeof(key), 1);
    bcm_leave(sc);
}

static void
bcm_lost(struct bcm_wifi *sc, const char *why)
{
    struct ieee80211com *ic = &sc->ic;

    if (ic->ic_state > IEEE80211_S_SCAN) {
        printf("bcmwifi: %s, scanning again\n", why);
        ieee80211_begin_scan(&ic->ic_if);
    }
}

static void
bcm_event_input(struct bcm_wifi *sc, const uint8_t *bytes, size_t length)
{
    struct ieee80211com *ic = &sc->ic;
    struct ifnet *ifp = &ic->ic_if;
    struct bcm_event_frame e;
    uint32_t type, status, reason, data_length;

    if (length < sizeof(e))
        return;
    memcpy(&e, bytes, sizeof(e));
    if (memcmp(e.oui, bcm_oui, sizeof(bcm_oui)) != 0 || betoh16(e.usr_subtype) != 1)
        return;
    type = betoh32(e.type);
    status = betoh32(e.status);
    reason = betoh32(e.reason);
    data_length = betoh32(e.data_length);
    if (data_length > length - sizeof(e))
        return;
    if ((ifp->if_flags & IFF_DEBUG) && type != BCM_EVENT_ESCAN_RESULT)
        printf("bcmwifi: event %u status %u reason %u in %s\n", type, status, reason, ieee80211_state_name[ic->ic_state]);

    switch (type) {
    case BCM_EVENT_ESCAN_RESULT:
        if (ic->ic_state != IEEE80211_S_SCAN || !(ifp->if_flags & IFF_RUNNING))
            break;
        if (status == BCM_STATUS_PARTIAL)
            bcm_escan_results(sc, bytes + sizeof(e), data_length);
        else if (status == BCM_STATUS_SUCCESS)
            ieee80211_end_scan(ifp);
        else if (status != BCM_STATUS_ABORT)
            timeout_add_sec(&sc->scan_retry, BCM_SCAN_RETRY_SECONDS);
        break;
    case BCM_EVENT_SET_SSID:
        if (status != BCM_STATUS_SUCCESS && (ic->ic_state == IEEE80211_S_AUTH || ic->ic_state == IEEE80211_S_ASSOC))
            bcm_lost(sc, "join failed");
        break;
    case BCM_EVENT_AUTH:
        if (ic->ic_state != IEEE80211_S_AUTH)
            break;
        if (status == BCM_STATUS_SUCCESS)
            ieee80211_new_state(ic, IEEE80211_S_ASSOC, -1);
        else
            bcm_lost(sc, "authentication failed");
        break;
    case BCM_EVENT_ASSOC:
        if (ic->ic_state != IEEE80211_S_ASSOC)
            break;
        if (status == BCM_STATUS_SUCCESS)
            ieee80211_new_state(ic, IEEE80211_S_RUN, -1);
        else if (status != BCM_STATUS_UNSOLICITED)
            bcm_lost(sc, "association failed");
        break;
    case BCM_EVENT_LINK:
        if ((betoh16(e.flags) & BCM_LINK_UP_FLAG) || (status == BCM_STATUS_SUCCESS && reason == 0))
            break;
        bcm_lost(sc, "link lost");
        break;
    case BCM_EVENT_DEAUTH:
    case BCM_EVENT_DEAUTH_IND:
    case BCM_EVENT_DISASSOC:
    case BCM_EVENT_DISASSOC_IND:
        bcm_lost(sc, "disconnected by the access point");
        break;
    default:
        break;
    }
}

static void
bcm_eapol_input(struct bcm_wifi *sc, mbuf_t m)
{
    struct ieee80211com *ic = &sc->ic;

    if (ic->ic_state < IEEE80211_S_ASSOC || !(ic->ic_flags & IEEE80211_F_RSNON) || ic->ic_bss == NULL) {
        m_freem(m);
        return;
    }
    ic->ic_if.if_ipackets++;
    ieee80211_eapol_key_input(ic, m, ic->ic_bss);
}

static uint16_t
bcm_ethertype(mbuf_t m)
{
    struct ether_header eh;

    if (M_PKTLEN(m) < (int)sizeof(eh))
        return 0;
    m_copydata(m, 0, sizeof(eh), &eh);
    return ntohs(eh.ether_type);
}

static void
bcm_event_task(void *arg)
{
    struct bcm_wifi *sc = arg;
    mbuf_t m;

    bcm_enter(sc);
    while ((m = ml_dequeue(&sc->events)) != NULL) {
        if (bcm_ethertype(m) == ETHERTYPE_EAPOL) {
            bcm_eapol_input(sc, m);
            continue;
        }
        bcm_event_input(sc, mtod(m, const uint8_t *), (size_t)M_PKTLEN(m));
        m_freem(m);
    }
    bcm_leave(sc);
}

static void
bcm_queue(struct bcm_wifi *sc, mbuf_t m)
{
    if (ml_len(&sc->events) >= BCM_EVENT_BACKLOG) {
        m_freem(m);
        return;
    }
    ml_enqueue(&sc->events, m);
    task_add(systq, &sc->event_task);
}

void
bcm_wifi_event(struct bcm_wifi *sc, mbuf_t m)
{
    if (bcm_ethertype(m) != BCM_ETHERTYPE_EVENT) {
        m_freem(m);
        return;
    }
    bcm_queue(sc, m);
}

void
bcm_wifi_frame(struct bcm_wifi *sc, mbuf_t m)
{
    struct ieee80211com *ic = &sc->ic;
    struct ifnet *ifp = &ic->ic_if;
    struct mbuf_list ml = MBUF_LIST_INITIALIZER();
    uint16_t type = bcm_ethertype(m);

    if (!(ifp->if_flags & IFF_RUNNING) || type == 0 || type == BCM_ETHERTYPE_EVENT) {
        m_freem(m);
        return;
    }
    if (type == ETHERTYPE_EAPOL && (ic->ic_flags & IEEE80211_F_RSNON)) {
        bcm_queue(sc, m);
        return;
    }
    if (ic->ic_state != IEEE80211_S_RUN) {
        m_freem(m);
        return;
    }
    ifp->if_ipackets++;
    ml_enqueue(&ml, m);
    if_input(ifp, &ml);
}

static int
bcm_tx_allowed(struct bcm_wifi *sc, mbuf_t m)
{
    struct ieee80211com *ic = &sc->ic;

    if (ic->ic_state == IEEE80211_S_RUN && (!(ic->ic_flags & IEEE80211_F_RSNON) || ic->ic_bss->ni_port_valid))
        return 1;
    return ic->ic_state >= IEEE80211_S_ASSOC && bcm_ethertype(m) == ETHERTYPE_EAPOL;
}

static void
bcm_start(struct ifnet *ifp)
{
    struct bcm_wifi *sc = ifp->if_softc;
    mbuf_t m;

    if (!(ifp->if_flags & IFF_RUNNING) || ifq_is_oactive(&ifp->if_snd))
        return;
    for (;;) {
        if (!bcm_bus_tx_ready(sc->bus)) {
            if (!ifq_empty(&ifp->if_snd))
                ifq_set_oactive(&ifp->if_snd);
            break;
        }
        m = ifq_dequeue(&ifp->if_snd);
        if (m == NULL)
            break;
        if (!bcm_tx_allowed(sc, m)) {
            m_freem(m);
            ifp->if_oerrors++;
            continue;
        }
        if (bcm_bus_transmit(sc->bus, m) == 0)
            ifp->if_opackets++;
        else
            ifp->if_oerrors++;
    }
}

void
bcm_wifi_tx_restart(struct bcm_wifi *sc)
{
    struct ifnet *ifp = &sc->ic.ic_if;

    ifq_clr_oactive(&ifp->if_snd);
    bcm_start(ifp);
}

static void
bcm_watchdog(struct ifnet *ifp)
{
    ifp->if_timer = 0;
    ieee80211_watchdog(ifp);
}

static int
bcm_init(struct bcm_wifi *sc)
{
    struct ieee80211com *ic = &sc->ic;
    struct ifnet *ifp = &ic->ic_if;
    uint8_t mask[BCM_EVENT_MASK_BYTES];
    static const uint32_t events[] = {
        BCM_EVENT_SET_SSID, BCM_EVENT_AUTH, BCM_EVENT_DEAUTH, BCM_EVENT_DEAUTH_IND, BCM_EVENT_ASSOC,
        BCM_EVENT_DISASSOC, BCM_EVENT_DISASSOC_IND, BCM_EVENT_LINK, BCM_EVENT_IF, BCM_EVENT_ESCAN_RESULT,
    };
    struct bcm_join_pref pref = {
        .rssi_delta_type = BCM_JOIN_PREF_RSSI_DELTA,
        .rssi_delta_length = 2,
        .rssi_delta_gain = 8,
        .rssi_delta_band = BCM_BAND_5G,
        .rssi_type = BCM_JOIN_PREF_RSSI,
        .rssi_length = 2,
    };
    int error;

    bcm_var_set_int(sc, "mpc", 1);
    bcm_var(sc, "join_pref", &pref, sizeof(pref), 1);
    memset(mask, 0, sizeof(mask));
    for (size_t i = 0; i < nitems(events); i++)
        mask[events[i] / 8] |= 1 << (events[i] % 8);
    if ((error = bcm_var(sc, "event_msgs", mask, sizeof(mask), 1)) != 0) {
        printf("bcmwifi: cannot set the event mask: %d\n", error);
        return EIO;
    }
    bcm_cmd_set_int(sc, BCM_DCMD_SET_SCAN_CHANNEL_TIME, 40);
    bcm_cmd_set_int(sc, BCM_DCMD_SET_SCAN_UNASSOC_TIME, 40);
    bcm_cmd_set_int(sc, BCM_DCMD_SET_SCAN_PASSIVE_TIME, 120);
    bcm_cmd_set_int(sc, BCM_DCMD_SET_PM, 0);
    bcm_var_set_int(sc, "txbf", 1);
    if ((error = bcm_cmd(sc, BCM_DCMD_UP, NULL, 0, 1)) != 0) {
        printf("bcmwifi: the radio did not come up: %d\n", error);
        return EIO;
    }
    bcm_cmd_set_int(sc, BCM_DCMD_SET_INFRA, 1);
    bcm_cmd_set_int(sc, BCM_DCMD_SET_AP, 0);
    bcm_var_set_int(sc, "arp_ol", 0);
    bcm_var_set_int(sc, "arpoe", 0);
    bcm_var_set_int(sc, "ndoe", 0);
    bcm_var_set_int(sc, "toe", 0);
    bcm_var_set_int(sc, "sup_wpa", 0);
    bcm_var_set_int(sc, "allmulti", 1);

    ifp->if_flags |= IFF_RUNNING;
    ifq_clr_oactive(&ifp->if_snd);
    ieee80211_begin_scan(ifp);
    return 0;
}

static void
bcm_stop(struct bcm_wifi *sc)
{
    struct ieee80211com *ic = &sc->ic;
    struct ifnet *ifp = &ic->ic_if;
    struct bcm_set_ssid none;

    ifp->if_timer = 0;
    timeout_del(&sc->scan_retry);
    ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
    ifp->if_flags &= ~IFF_RUNNING;
    ifq_clr_oactive(&ifp->if_snd);
    ifq_purge(&ifp->if_snd);
    bcm_bus_close_flow(sc->bus);
    memset(&none, 0, sizeof(none));
    bcm_cmd(sc, BCM_DCMD_SET_SSID, &none, sizeof(none), 1);
    bcm_cmd(sc, BCM_DCMD_DOWN, NULL, 0, 1);
    ml_purge(&sc->events);
}

static int
bcm_ioctl(struct ifnet *ifp, u_long command, caddr_t data)
{
    struct bcm_wifi *sc = ifp->if_softc;
    int error = 0;

    if (command != SIOCSIFFLAGS)
        return ieee80211_ioctl(ifp, command, data);
    pd80211_lock();
    bcm_enter(sc);
    if (ifp->if_flags & IFF_UP) {
        if (!(ifp->if_flags & IFF_RUNNING))
            error = bcm_init(sc);
    } else if (ifp->if_flags & IFF_RUNNING) {
        bcm_stop(sc);
    }
    bcm_leave(sc);
    pd80211_unlock();
    return error;
}

static void
bcm_add_channels(struct bcm_wifi *sc, uint32_t band, uint32_t nmode, uint32_t vhtmode)
{
    struct ieee80211com *ic = &sc->ic;

    if (band == BCM_BAND_2G) {
        for (size_t i = 0; i < nitems(bcm_channels_2ghz); i++) {
            struct ieee80211_channel *c = &ic->ic_channels[bcm_channels_2ghz[i]];

            c->ic_freq = ieee80211_ieee2mhz(bcm_channels_2ghz[i], IEEE80211_CHAN_2GHZ);
            c->ic_flags = IEEE80211_CHAN_CCK | IEEE80211_CHAN_OFDM | IEEE80211_CHAN_DYN | IEEE80211_CHAN_2GHZ;
            if (nmode)
                c->ic_flags |= IEEE80211_CHAN_HT;
        }
    } else if (band == BCM_BAND_5G) {
        for (size_t i = 0; i < nitems(bcm_channels_5ghz); i++) {
            struct ieee80211_channel *c = &ic->ic_channels[bcm_channels_5ghz[i]];

            c->ic_freq = ieee80211_ieee2mhz(bcm_channels_5ghz[i], IEEE80211_CHAN_5GHZ);
            c->ic_flags = IEEE80211_CHAN_A;
            if (nmode)
                c->ic_flags |= IEEE80211_CHAN_HT;
            if (vhtmode)
                c->ic_flags |= IEEE80211_CHAN_VHT;
        }
    }
}

struct bcm_wifi *
bcm_wifi_attach(void *bus, int debug)
{
    struct bcm_wifi *sc = malloc(sizeof(*sc), M_DEVBUF, M_WAITOK | M_ZERO);
    struct ieee80211com *ic;
    struct ifnet *ifp;
    uint32_t bands[8], nmode = 0, vhtmode = 0, count;

    if (sc == NULL)
        return NULL;
    sc->bus = bus;
    ic = &sc->ic;
    ifp = &ic->ic_if;
    ml_init(&sc->events);
    task_set(&sc->event_task, bcm_event_task, sc);
    timeout_set(&sc->scan_retry, bcm_scan_retry, sc);

    if (bcm_var(sc, "cur_etheraddr", ic->ic_myaddr, ETHER_ADDR_LEN, 0) != 0) {
        printf("bcmwifi: the firmware does not answer\n");
        free(sc, M_DEVBUF, sizeof(*sc));
        return NULL;
    }
    if (bcm_var_get_int(sc, "nmode", &nmode) != 0)
        nmode = 0;
    if (bcm_var_get_int(sc, "vhtmode", &vhtmode) != 0)
        vhtmode = 0;
    memset(bands, 0, sizeof(bands));
    if (bcm_cmd(sc, BCM_DCMD_GET_BANDLIST, bands, sizeof(bands), 0) != 0) {
        printf("bcmwifi: no band list\n");
        free(sc, M_DEVBUF, sizeof(*sc));
        return NULL;
    }
    count = letoh32(bands[0]);
    for (uint32_t i = 1; i <= count && i < nitems(bands); i++)
        bcm_add_channels(sc, letoh32(bands[i]), nmode, vhtmode);
    printf("bcmwifi: address %s, 11n %u, 11ac %u, %u bands\n", ether_sprintf(ic->ic_myaddr), nmode, vhtmode, count);

    pd80211_lock();
    ic->ic_phytype = IEEE80211_T_OFDM;
    ic->ic_opmode = IEEE80211_M_STA;
    ic->ic_state = IEEE80211_S_INIT;
    ic->ic_caps = IEEE80211_C_RSN | IEEE80211_C_SCANALL | IEEE80211_C_SCANALLBAND;
    ic->ic_sup_rates[IEEE80211_MODE_11A] = ieee80211_std_rateset_11a;
    ic->ic_sup_rates[IEEE80211_MODE_11B] = ieee80211_std_rateset_11b;
    ic->ic_sup_rates[IEEE80211_MODE_11G] = ieee80211_std_rateset_11g;
    ic->ic_ibss_chan = &ic->ic_channels[0];

    ifp->if_softc = sc;
    ifp->if_flags = IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST;
    if (debug)
        ifp->if_flags |= IFF_DEBUG;
    ifp->if_ioctl = bcm_ioctl;
    ifp->if_start = bcm_start;
    ifp->if_watchdog = bcm_watchdog;
    strlcpy(ifp->if_xname, "bcmwifi0", sizeof(ifp->if_xname));
    if_attach(ifp);
    ieee80211_ifattach(ifp);
    sc->parent_newstate = ic->ic_newstate;
    ic->ic_newstate = bcm_newstate;
    ic->ic_send_mgmt = bcm_send_mgmt;
    ic->ic_set_key = bcm_set_key;
    ic->ic_delete_key = bcm_delete_key;
    ieee80211_media_init(ifp, ieee80211_media_change, ieee80211_media_status);
    pd80211_unlock();
    return sc;
}

struct ieee80211com *
bcm_wifi_ic(struct bcm_wifi *sc)
{
    return &sc->ic;
}

void
bcm_wifi_stop(struct bcm_wifi *sc)
{
    struct ifnet *ifp = &sc->ic.ic_if;

    pd80211_lock();
    bcm_enter(sc);
    if (ifp->if_flags & IFF_RUNNING)
        bcm_stop(sc);
    bcm_leave(sc);
    pd80211_unlock();
}

void
bcm_wifi_detach(struct bcm_wifi *sc)
{
    struct ifnet *ifp = &sc->ic.ic_if;

    // The first purge waits for a running callback, which can arm its timer again, as if_slowtimo does.
    pd80211_purge(sc, sizeof(*sc));
    pd80211_lock();
    ieee80211_ifdetach(ifp);
    if_detach(ifp);
    ml_purge(&sc->events);
    pd80211_purge(sc, sizeof(*sc));
    pd80211_unlock();
    free(sc, M_DEVBUF, sizeof(*sc));
}
