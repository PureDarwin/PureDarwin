// gap.c - scanning, pairing, and connecting back to bonded HID devices whenever they advertise
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// While nothing else uses the initiator, a connection to the accept list of bonded peers is
// pending (Core 5.4, Vol 6, Part B, 4.3.5): a keyboard that wakes up advertises and is connected,
// encrypted with its stored keys, and becomes a HID device again. Bonds are made only in a pairing
// btutil asks for; any other link has to be with a bonded peer, encrypted with its keys.

#include <stdio.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"

#include "bondgate.h"
#include "pdbt.h"

#define MAX_PEERS MYNEWT_VAL(BLE_STORE_MAX_BONDS)
#define MAX_CONNS MYNEWT_VAL(BLE_MAX_CONNECTIONS)

static bool synced;
static bool busy;               // a scan or a pairing has the controller's scanner/initiator
static int pair_client = -1;
static long pair_passkey = -1; // the passkey btutil asked for, or -1 for a random one
static _Atomic uint16_t pair_conn = BLE_HS_CONN_HANDLE_NONE; // also read by the HCI transport
static bool pair_bond_rejected;
static ble_addr_t pair_peer;
static struct pdbt_bondgate gate;   // the pairing's addresses, for the key writes it may make
static int scan_client = -1;
// one scan's advertisers: the advertisement and its scan response, merged by address
struct seen_dev {
	ble_addr_t addr;
	int8_t rssi;
	bool hid, shown;
	char name[40];
};
static struct seen_dev seen[64];
static int nseen;
static bool seen_full;          // said that this scan has more advertisers than the list
static uint8_t own_addr = BLE_OWN_ADDR_PUBLIC;   // what the controller's identity is, from the host
static int scan_seconds;
static void (*pending_op)(void);     // waits for the accept-list connection to be cancelled
#define AUTO ((void *)1)

static int gap_event(struct ble_gap_event *ev, void *arg);
static void when_free(void (*op)(void));
static void pair_failed(const char *why, int status);

// ---- reconnect backoff ----

// Hold peers back from the accept list after a key or HID failure, longer after each failure
// (1 s, doubling, up to 128 s). A working HID connection resets the count.
#define HOLD_FIRST_MS 1000u
static struct {
	ble_addr_t addr;
	uint8_t fails;
	bool held;
	ble_npl_time_t until;
} backoff[MAX_PEERS];
static struct ble_npl_callout hold_timer;      // runs the accept list again when a hold ends

static int
backoff_slot(const ble_addr_t *a, bool add)
{
	int slot = -1;

	for (int i = 0; i < MAX_PEERS; i++) {
		if (backoff[i].fails != 0 && ble_addr_cmp(&backoff[i].addr, a) == 0)
			return i;
		if (backoff[i].fails == 0 && slot < 0)
			slot = i;
	}
	if (add && slot >= 0)
		backoff[slot].addr = *a;
	return add ? slot : -1;
}

// ms until the peer's hold ends, 0 if it is not held
static uint32_t
hold_left(int i)
{
	if (i < 0 || !backoff[i].held)
		return 0;
	ble_npl_stime_t left = (ble_npl_stime_t)(backoff[i].until - ble_npl_time_get());
	if (left > 0)
		return ble_npl_time_ticks_to_ms32((ble_npl_time_t)left);
	backoff[i].held = false;
	return 0;
}

static void
backoff_failed(const ble_addr_t *a, const char *why)
{
	char s[32];
	int i = backoff_slot(a, true);

	if (i < 0)
		return;
	if (backoff[i].fails < 8)
		backoff[i].fails++;
	uint32_t ms = HOLD_FIRST_MS << (backoff[i].fails - 1);
	backoff[i].until = ble_npl_time_get() + ble_npl_time_ms_to_ticks32(ms);
	backoff[i].held = true;
	pdbt_log("gap: %s: %s, retry in %u s\n", pdbt_addr_str(a, s), why, ms / 1000);
	// An accept-list connection may already be pending with this peer still in the list.
	if (!busy)
		when_free(gap_autoconnect);
}

static void
backoff_clear(const ble_addr_t *a)
{
	int i = backoff_slot(a, false);

	if (i >= 0)
		memset(&backoff[i], 0, sizeof(backoff[i]));
}

// ---- bond used by each connection ----

static struct bond {
	bool used, changed, disconnecting, restoring;
	uint16_t conn;
	ble_npl_time_t restore_start;
	int restore_status;
	struct ble_store_value_sec sec;
} bonds[MAX_CONNS];
static struct ble_npl_event bond_check_event;

static bool
read_bond(const ble_addr_t *a, struct ble_store_value_sec *v)
{
	struct ble_store_key_sec k = { .peer_addr = *a };
	return ble_store_read_peer_sec(&k, v) == 0 && v->ltk_present;
}

static bool
same_bond(const struct ble_store_value_sec *a, const struct ble_store_value_sec *b)
{
	return b->ltk_present && ble_addr_cmp(&a->peer_addr, &b->peer_addr) == 0 &&
	    a->authenticated == b->authenticated && a->key_size == b->key_size &&
	    a->ediv == b->ediv && a->rand_num == b->rand_num && memcmp(a->ltk, b->ltk, sizeof(a->ltk)) == 0;
}

static struct bond *
find_bond(uint16_t conn)
{
	for (int i = 0; i < MAX_CONNS; i++)
		if (bonds[i].used && bonds[i].conn == conn)
			return &bonds[i];
	return NULL;
}

static bool
peer_bond_active(const ble_addr_t *a)
{
	for (int i = 0; i < MAX_CONNS; i++)
		if (bonds[i].used && ble_addr_cmp(&bonds[i].sec.peer_addr, a) == 0)
			return true;
	return false;
}

static struct bond *
remember_bond(const struct ble_gap_conn_desc *d)
{
	struct ble_store_value_sec sec;
	if (!read_bond(&d->peer_id_addr, &sec))
		return NULL;
	for (int i = 0; i < MAX_CONNS; i++) {
		struct bond *b = &bonds[i];
		if (!b->used) {
			*b = (struct bond){ .used = true, .conn = d->conn_handle, .sec = sec };
			return b;
		}
	}
	return NULL;
}

static void
reject_bond(struct bond *b)
{
	if (b->disconnecting)
		return;
	b->disconnecting = true;
	backoff_failed(&b->sec.peer_addr, "the connection no longer matches its bond");
	ble_gap_terminate(b->conn, BLE_ERR_AUTH_FAIL);
}

static void
reject_pair_bond(void)
{
	uint16_t conn = pair_conn;
	// the pairing may have ended before this deferred check ran
	if (conn == BLE_HS_CONN_HANDLE_NONE)
		return;
	pair_failed("its keys would replace the bond of another device or connection", BLE_HS_EAUTHEN);
	ble_gap_terminate(conn, BLE_ERR_AUTH_FAIL);
}

static void
check_bond_writes(struct ble_npl_event *ev)
{
	(void)ev;
	if (pair_bond_rejected)
		reject_pair_bond();
	for (int i = 0; i < MAX_CONNS; i++)
		if (bonds[i].used && bonds[i].changed)
			reject_bond(&bonds[i]);
}

// the stored record and a new one hold the same keys
static bool
same_keys(const struct ble_store_value_sec *a, const struct ble_store_value_sec *b)
{
	return a->key_size == b->key_size && a->ediv == b->ediv && a->rand_num == b->rand_num &&
	    a->ltk_present == b->ltk_present && memcmp(a->ltk, b->ltk, sizeof(a->ltk)) == 0 &&
	    a->irk_present == b->irk_present && memcmp(a->irk, b->irk, sizeof(a->irk)) == 0 &&
	    a->csrk_present == b->csrk_present && memcmp(a->csrk, b->csrk, sizeof(a->csrk)) == 0 &&
	    a->authenticated == b->authenticated && a->sc == b->sc;
}

// Our keys and the peer's, as NimBLE stores them; bondgate.c decides. We are central only and start a
// pairing nowhere else, so while one runs a rejected write is its own: that pairing fails, and a bonded
// device connected meanwhile, whose keys did not change, stays. Without a pairing the write comes from a
// bonded device's own link, which then no longer matches its bond and is dropped.
bool
gap_bond_write_allowed(int type, const struct ble_store_value_sec *sec)
{
	struct ble_store_key_sec k = { .peer_addr = sec->peer_addr };
	struct ble_store_value_sec old, other;
	bool ours = type == BLE_STORE_OBJ_TYPE_OUR_SEC;
	bool have = (ours ? ble_store_read_our_sec(&k, &old) : ble_store_read_peer_sec(&k, &old)) == 0;
	bool other_half = (ours ? ble_store_read_peer_sec(&k, &other) : ble_store_read_our_sec(&k, &other)) == 0;
	gate.pairing = pair_conn != BLE_HS_CONN_HANDLE_NONE;
	if (pdbt_bondgate_allow(&gate, &sec->peer_addr, have, have && same_keys(&old, sec), other_half,
	    peer_bond_active(&sec->peer_addr)))
		return true;
	if (pair_conn != BLE_HS_CONN_HANDLE_NONE)
		pair_bond_rejected = true;
	else
		for (int i = 0; i < MAX_CONNS; i++)
			if (bonds[i].used && ble_addr_cmp(&bonds[i].sec.peer_addr, &sec->peer_addr) == 0)
				bonds[i].changed = true;
	ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &bond_check_event);
	return false;
}

// ---- connecting back ----

void
gap_autoconnect(void)
{
	ble_addr_t peers[MAX_PEERS];
	int n = 0, m = 0;

	if (!synced || busy)
		return;
	// Let the controller finish restoring encryption before starting another initiation.
	for (int i = 0; i < MAX_CONNS; i++)
		if (bonds[i].restoring)
			return;
	if (ble_store_util_bonded_peers(peers, &n, MAX_PEERS) != 0)
		return;
	uint32_t next = 0;
	for (int i = 0; i < n; i++) {
		uint32_t held = hold_left(backoff_slot(&peers[i], false));
		if (held == 0)
			peers[m++] = peers[i];
		else if (next == 0 || held < next)
			next = held;
	}
	n = m;
	if (next != 0)
		ble_npl_callout_reset(&hold_timer, ble_npl_time_ms_to_ticks32(next));
	if (n == 0)
		return;
	// the accept list cannot change while the initiator uses it; when_free() restarts it
	if (pending_op != NULL || ble_gap_conn_active())
		return;
	int rc = ble_gap_wl_set(peers, (uint8_t)n);
	if (rc != 0) {
		pdbt_log("gap: accept list: %d\n", rc);
		return;
	}
	// in the background 30 ms in 300 ms, a tenth of the radio (shared with Wi-Fi on combo chips): a
	// waking keyboard advertises fast and is found well within a second
	struct ble_gap_conn_params p = {
		.scan_itvl = 0x01e0,
		.scan_window = 0x0030,
		.itvl_min = 6,                  // 7.5 ms, what HID devices ask for
		.itvl_max = 12,
		.latency = 30,
		.supervision_timeout = 300,     // 3 s
		.min_ce_len = 0,
		.max_ce_len = 0,
	};
	rc = ble_gap_connect(own_addr, NULL, BLE_HS_FOREVER, &p, gap_event, AUTO);
	if (rc != 0 && rc != BLE_HS_EALREADY)
		pdbt_log("gap: waiting for %d bonded devices failed: %d\n", n, rc);
	else if (rc == 0)
		pdbt_log("gap: waiting for %d bonded devices\n", n);
}

static void
hold_ended(struct ble_npl_event *ev)
{
	(void)ev;
	for (int i = 0; i < MAX_PEERS; i++)
		hold_left(i);
	// the accept list in use leaves the peer out: start it over
	if (!busy)
		when_free(gap_autoconnect);
}

// op runs once the initiator is free; a pending accept-list connection is cancelled first
static void
when_free(void (*op)(void))
{
	if (pending_op != NULL || (ble_gap_conn_active() && ble_gap_conn_cancel() == 0)) {
		pending_op = op;
		return;
	}
	op();
}

static void
run_pending(void)
{
	void (*op)(void) = pending_op;

	pending_op = NULL;
	if (op != NULL)
		op();
	else
		gap_autoconnect();
}

void
gap_synced(void)
{
	ble_addr_t a = { BLE_ADDR_PUBLIC, { 0 } };
	char s[32];

	synced = true;
	static bool timer_made;
	if (!timer_made) {
		ble_npl_callout_init(&hold_timer, nimble_port_get_dflt_eventq(), hold_ended, NULL);
		ble_npl_event_init(&bond_check_event, check_bond_writes, NULL);
		timer_made = true;
	}
	if (ble_hs_id_infer_auto(0, &own_addr) != 0)
		own_addr = BLE_OWN_ADDR_PUBLIC;
	a.type = own_addr == BLE_OWN_ADDR_RANDOM ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
	if (ble_hs_id_copy_addr(a.type, a.val, NULL) == 0)
		pdbt_log("gap: controller %s\n", pdbt_addr_str(&a, s));
	gap_autoconnect();
}

// ---- after a connection is up ----

bool
gap_pairing_allowed(uint16_t conn)
{
	return conn != BLE_HS_CONN_HANDLE_NONE && conn == pair_conn;
}

static const char *
security_failure(int status)
{
	switch (status) {
	case BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING):
		return "PIN or key missing";
	case BLE_HS_HCI_ERR(BLE_ERR_CONN_TERM_MIC):
		return "link MIC verification failed";
	case BLE_HS_SM_US_ERR(BLE_SM_ERR_PASSKEY):
	case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_PASSKEY):
		return "passkey entry failed";
	case BLE_HS_SM_US_ERR(BLE_SM_ERR_AUTHREQ):
	case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_AUTHREQ):
		return "authentication requirements could not be met";
	case BLE_HS_SM_US_ERR(BLE_SM_ERR_CONFIRM_MISMATCH):
	case BLE_HS_SM_PEER_ERR(BLE_SM_ERR_CONFIRM_MISMATCH):
		return "pairing confirmation did not match";
	case BLE_HS_EAUTHEN:
	case BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_AUTHEN):
	case BLE_HS_HCI_ERR(BLE_ERR_AUTH_FAIL):
		return "authentication failed";
	case BLE_HS_EENCRYPT:
	case BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_ENC):
		return "link encryption required";
	case BLE_HS_EENCRYPT_KEY_SZ:
	case BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_KEY_SZ):
		return "encryption key is too short";
	case BLE_HS_ESTORE_CAP:
		return "no room for another bond";
	default:
		return NULL;
	}
}

static void
forget_bond(const ble_addr_t *peer)
{
	ble_store_util_delete_peer(peer);
	hogp_forget(peer);
}

static void
hid_ready(uint16_t conn, int status)
{
	struct ble_gap_conn_desc d;
	char s[32];
	bool have = ble_gap_conn_find(conn, &d) == 0;
	bool pairing = conn == pair_conn && pair_client >= 0;
	// This can run before the deferred store check. Leave the other peer's bond alone.
	if (pairing && (pair_bond_rejected || (have && peer_bond_active(&d.peer_id_addr)))) {
		reject_pair_bond();
		return;
	}
	bool missing_bond = status == 0 && pairing && (!have || !remember_bond(&d));

	if (missing_bond)
		status = BLE_HS_ENOENT;
	if (have)
		pdbt_addr_str(&d.peer_id_addr, s);
	else
		strcpy(s, "?");
	// a pairing that did not get as far as a HID device is not kept: nothing to connect back to. A
	// bonded device connected back without one is only let go, and tried again after a while: what it
	// lacks now may be passing (a firmware update, a failed read), its bond goes only when the user
	// removes it
	if (status != 0 && have && pairing) {
		pdbt_log("gap: %s: no HID device (%d), its bond is removed\n", s, status);
		forget_bond(&d.peer_id_addr);
		ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
	} else if (status != 0 && have) {
		pdbt_log("gap: %s: no HID device that works here (%d), disconnecting\n", s, status);
		backoff_failed(&d.peer_id_addr, "HID setup failed");
		ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
	}
	if (status == 0 && have)
		backoff_clear(&d.peer_id_addr);
	if (pairing) {
		const char *why = missing_bond ? "no bond key was stored" : security_failure(status);
		if (status == 0) {
			const char *name = hogp_name(conn);
			ctl_reply(pair_client, "paired %s%s%s (%s)\n", s, name ? " " : "", name ? name : "",
			    d.sec_state.authenticated ? "passkey" : "no passkey");
		} else if (why != NULL)
			ctl_reply(pair_client, "error: %s: %s (%d), not kept\n", s, why, status);
		else
			ctl_reply(pair_client, "error: %s is no HID device that works here (%d), not kept\n", s, status);
		ctl_done(pair_client);
		pair_client = -1;
		pair_conn = BLE_HS_CONN_HANDLE_NONE;
		busy = false;
		gap_autoconnect();
	}
	if (status == 0)
		pdbt_log("gap: %s ready\n", s);
}

static void
pair_failed(const char *why, int status)
{
	if (pair_client >= 0) {
		const char *reason = security_failure(status);
		if (reason != NULL)
			ctl_reply(pair_client, "error: %s: %s (%d)\n", why, reason, status);
		else
			ctl_reply(pair_client, "error: %s (%d)\n", why, status);
		ctl_done(pair_client);
	}
	pair_client = -1;
	pair_conn = BLE_HS_CONN_HANDLE_NONE;
	pair_bond_rejected = false;
	busy = false;
}

static int
gap_event(struct ble_gap_event *ev, void *arg)
{
	struct ble_gap_conn_desc d;
	struct bond *b = NULL;
	char s[32];
	switch (ev->type) {
	case BLE_GAP_EVENT_CONNECT: {
		if (ev->connect.status != 0) {
			if (arg == AUTO) {
				run_pending();
				return 0;
			}
			// not the accept list's: the pairing's
			if (pair_client >= 0 && busy && pair_conn == BLE_HS_CONN_HANDLE_NONE)
				pair_failed("no connection", ev->connect.status);
			gap_autoconnect();
			return 0;
		}
		if (ble_gap_conn_find(ev->connect.conn_handle, &d) != 0) {
			// gone again already: its disconnect event follows
			if (arg == AUTO)
				run_pending();
			return 0;
		}
		pdbt_log("gap: connected %s\n", pdbt_addr_str(&d.peer_id_addr, s));
		// the only connection not to the accept list is the one pair_now makes
		if (arg != AUTO && busy && pair_client >= 0 && pair_conn == BLE_HS_CONN_HANDLE_NONE)
			pair_conn = ev->connect.conn_handle;
		bool pairing = d.conn_handle == pair_conn;
		if (pairing)
			gate.id = d.peer_id_addr;
		if (arg == AUTO && hold_left(backoff_slot(&d.peer_id_addr, false))) {
			ble_gap_terminate(d.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
		} else if (!pairing && (b = remember_bond(&d)) == NULL) {
			// the accept list had it, its bond is gone since: no pairing here
			pdbt_log("gap: %s is not bonded, disconnecting\n", s);
			ble_gap_terminate(d.conn_handle, BLE_ERR_AUTH_FAIL);
		} else {
			// Track the restore for scheduling and diagnostics. NimBLE selects the stored LTK.
			if (b != NULL) {
				b->restoring = true;
				b->restore_start = ble_npl_time_get();
			}
			// a pairing pairs even with a device bonded already; its new keys replace the old ones
			int rc = pairing ? ble_gap_pair_initiate(d.conn_handle) : ble_gap_security_initiate(d.conn_handle);
			if (rc != 0 && rc != BLE_HS_EALREADY) {
				pdbt_log("gap: %s: starting encryption failed (%d)\n", s, rc);
				if (b != NULL)
					b->restore_status = rc;
				else
					pair_failed("starting encryption", rc);
				ble_gap_terminate(d.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
			}
		}
		if (arg == AUTO)
			run_pending();
		return 0;
	}

	case BLE_GAP_EVENT_DISCONNECT: {
		const struct ble_gap_conn_desc *closed = &ev->disconnect.conn;
		pdbt_log("gap: disconnected %s (reason 0x%x)\n",
		    pdbt_addr_str(&closed->peer_id_addr, s), ev->disconnect.reason);
		b = find_bond(closed->conn_handle);
		if (b != NULL) {
			if (b->restoring) {
				uint32_t ms = ble_npl_time_ticks_to_ms32(ble_npl_time_get() - b->restore_start);
				pdbt_log("gap: %s: link closed during stored-key encryption after %u ms\n", s, ms);
				const char *why = security_failure(b->restore_status);
				if (why == NULL)
					why = security_failure(ev->disconnect.reason);
				backoff_failed(&b->sec.peer_addr, why ? why : "stored-key encryption did not complete");
			}
			memset(b, 0, sizeof(*b));
		}
		hogp_disconnected(closed->conn_handle);
		if (closed->conn_handle == pair_conn) {
			// NimBLE can persist a bond before HID discovery finishes. Keep it only after HID is ready.
			if (closed->sec_state.bonded && !pair_bond_rejected && !peer_bond_active(&closed->peer_id_addr)) {
				pdbt_log("gap: %s: removing bond from incomplete pairing\n", s);
				forget_bond(&closed->peer_id_addr);
			}
			pair_failed("disconnected", ev->disconnect.reason);
		}
		gap_autoconnect();
		return 0;
	}

	case BLE_GAP_EVENT_ENC_CHANGE: {
		// NimBLE aborts its pending SM procedure before it delivers DISCONNECT and its real reason.
		if (ev->enc_change.status == BLE_HS_ENOTCONN)
			return 0;
		if (ble_gap_conn_find(ev->enc_change.conn_handle, &d) != 0)
			return 0;
		bool pairing = d.conn_handle == pair_conn && pair_client >= 0;
		if (pairing && (pair_bond_rejected || peer_bond_active(&d.peer_id_addr))) {
			reject_pair_bond();
			return 0;
		}
		b = find_bond(d.conn_handle);
		if (ev->enc_change.status != 0) {
			pdbt_log("gap: %s: encryption failed (%d)\n", pdbt_addr_str(&d.peer_id_addr, s),
			    ev->enc_change.status);
			if (ev->enc_change.conn_handle == pair_conn)
				pair_failed("pairing failed", ev->enc_change.status);
			else if (b != NULL && b->restoring)
				b->restore_status = ev->enc_change.status;
			else if (ev->enc_change.status == BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING))
				backoff_failed(&d.peer_id_addr, "its keys are missing");
			ble_gap_terminate(ev->enc_change.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
			return 0;
		}
		if (!pairing) {
			struct ble_store_value_sec sec;
			if (b == NULL) {
				ble_gap_terminate(d.conn_handle, BLE_ERR_AUTH_FAIL);
				return 0;
			}
			if (b->changed || b->disconnecting || !d.sec_state.encrypted || !d.sec_state.bonded ||
			    b->sec.authenticated != d.sec_state.authenticated ||
			    !read_bond(&d.peer_id_addr, &sec) || !same_bond(&b->sec, &sec)) {
				b->restoring = false;
				reject_bond(b);
				return 0;
			}
			if (b->restoring) {
				uint32_t ms = ble_npl_time_ticks_to_ms32(ble_npl_time_get() - b->restore_start);
				pdbt_log("gap: %s: restored stored-key encryption in %u ms\n", pdbt_addr_str(&d.peer_id_addr, s), ms);
				b->restoring = false;
				gap_autoconnect();
			}
		}
		pdbt_log("gap: %s encrypted%s\n", pdbt_addr_str(&d.peer_id_addr, s), d.sec_state.bonded ? ", bonded" : "");
		if (pairing)
			ctl_reply(pair_client, "encrypted, reading the HID service\n");
		hogp_start(d.conn_handle, &d.peer_id_addr, pairing, hid_ready);
		return 0;
	}

	case BLE_GAP_EVENT_PASSKEY_ACTION: {
		struct ble_sm_io io = { .action = ev->passkey.params.action };
		// a pairing nobody asked for (a peer's Security Request without keys here) makes no bond
		if (ev->passkey.conn_handle != pair_conn) {
			pdbt_log("gap: pairing outside btutil pair refused\n");
			ble_gap_terminate(ev->passkey.conn_handle, BLE_ERR_AUTH_FAIL);
			return 0;
		}
		if (io.action == BLE_SM_IOACT_DISP) {
			io.passkey = pair_passkey >= 0 ? (uint32_t)pair_passkey : (uint32_t)arc4random_uniform(1000000);
			if (pair_client >= 0)
				ctl_reply(pair_client, "passkey %06u: type it on the keyboard, then Enter\n", io.passkey);
		} else if (io.action == BLE_SM_IOACT_NUMCMP) {
			// nobody confirms the number here (the display-only IO capability never asks for it)
			pdbt_log("gap: numeric comparison refused\n");
			io.numcmp_accept = 0;
		} else {
			pdbt_log("gap: passkey action %u not supported\n", io.action);
			return 0;
		}
		ble_sm_inject_io(ev->passkey.conn_handle, &io);
		return 0;
	}

	case BLE_GAP_EVENT_NOTIFY_RX:
		b = find_bond(ev->notify_rx.conn_handle);
		if (b == NULL || (!b->changed && !b->disconnecting))
			hogp_notify(ev->notify_rx.conn_handle, ev->notify_rx.attr_handle, ev->notify_rx.om);
		return 0;

	case BLE_GAP_EVENT_CONN_UPDATE_REQ:
		return 0;

	case BLE_GAP_EVENT_MTU:
		return 0;

	default:
		return 0;
	}
}

// ---- scanning ----

static void
show(struct seen_dev *e)
{
	char s[32];

	e->shown = true;
	if (scan_client >= 0)
		ctl_reply(scan_client, "%s %4d dBm %s%s\n", pdbt_addr_str(&e->addr, s), e->rssi, e->hid ? "HID " : "",
		    e->name);
}

static int
scan_event(struct ble_gap_event *ev, void *arg)
{
	(void)arg;

	if (ev->type == BLE_GAP_EVENT_DISC) {
		struct ble_hs_adv_fields f;
		const struct ble_gap_disc_desc *d = &ev->disc;
		struct seen_dev *e = NULL;
		memset(&f, 0, sizeof(f));
		if (ble_hs_adv_parse_fields(&f, d->data, d->length_data) != 0)
			return 0;
		for (int i = 0; i < nseen && e == NULL; i++)
			if (ble_addr_cmp(&seen[i].addr, &d->addr) == 0)
				e = &seen[i];
		if (e == NULL) {
			if (nseen == (int)(sizeof(seen) / sizeof(seen[0]))) {
				if (!seen_full && scan_client >= 0)
					ctl_reply(scan_client, "more than %d advertisers: the others are not listed\n", nseen);
				seen_full = true;
				return 0;
			}
			e = &seen[nseen++];
			memset(e, 0, sizeof(*e));
			e->addr = d->addr;
		}
		e->rssi = d->rssi;
		if (f.appearance_is_present && (f.appearance & 0xffc0) == 0x03c0)
			e->hid = true;
		for (int i = 0; i < f.num_uuids16; i++)
			if (ble_uuid_u16(&f.uuids16[i].u) == 0x1812)
				e->hid = true;
		if (f.name != NULL && e->name[0] == 0) {
			snprintf(e->name, sizeof(e->name), "%.*s", f.name_len, f.name);
			pdbt_clean_name(e->name);
		}
		// a scannable advertiser without a name waits for its scan response (a keyboard puts its
		// appearance in the advertisement, its name after); the scan's end shows it if none comes
		bool scannable = d->event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
		    d->event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_IND;
		if (!e->shown && (e->name[0] != 0 || !scannable))
			show(e);
		return 0;
	}
	if (ev->type == BLE_GAP_EVENT_DISC_COMPLETE) {
		for (int i = 0; i < nseen; i++)
			if (!seen[i].shown)
				show(&seen[i]);
		if (scan_client >= 0) {
			ctl_reply(scan_client, "scan done, %d devices\n", nseen);
			ctl_done(scan_client);
		}
		scan_client = -1;
		busy = false;
		gap_autoconnect();
	}
	return 0;
}

static void
scan_now(void)
{
	struct ble_gap_disc_params p = { .itvl = 0x0060, .window = 0x0030, .passive = 0, .filter_duplicates = 1 };
	int rc = ble_gap_disc(own_addr, scan_seconds * 1000, &p, scan_event, NULL);

	if (rc != 0) {
		ctl_reply(scan_client, "error: scan (%d)\n", rc);
		ctl_done(scan_client);
		busy = false;
		scan_client = -1;
		gap_autoconnect();
	}
}

int
gap_scan(int seconds, int client)
{
	if (busy)
		return BLE_HS_EBUSY;
	busy = true;
	nseen = 0;
	seen_full = false;
	scan_client = client;
	scan_seconds = seconds;
	when_free(scan_now);
	return 0;
}

// ---- pairing ----

static void
pair_now(void)
{
	int rc = ble_gap_connect(own_addr, &pair_peer, 30000, NULL, gap_event, NULL);

	if (rc != 0) {
		pair_failed("connect", rc);
		gap_autoconnect();
	}
}

int
gap_pair(const ble_addr_t *peer, long passkey, int client)
{
	if (busy || peer_bond_active(peer))
		return BLE_HS_EBUSY;
	busy = true;
	// a bond the device has keeps working until the new pairing replaces it
	backoff_clear(peer);
	pair_peer = *peer;
	pdbt_bondgate_pair(&gate, peer);
	pair_client = client;
	pair_passkey = passkey;
	pair_conn = BLE_HS_CONN_HANDLE_NONE;
	pair_bond_rejected = false;
	ctl_reply(client, "connecting\n");
	when_free(pair_now);
	return 0;
}

int
gap_remove(const ble_addr_t *peer, int client)
{
	struct ble_gap_conn_desc d;
	(void)client;

	if (ble_gap_conn_find_by_addr(peer, &d) == 0)
		ble_gap_terminate(d.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
	hogp_forget(peer);
	backoff_clear(peer);
	int rc = ble_store_util_delete_peer(peer);
	// the accept list changes: start over without the peer
	if (!busy)
		when_free(gap_autoconnect);
	return rc;
}

void
gap_list(int client)
{
	ble_addr_t peers[MAX_PEERS];
	int n = 0;
	char s[32];

	ble_store_util_bonded_peers(peers, &n, MAX_PEERS);
	for (int i = 0; i < n; i++) {
		struct ble_gap_conn_desc d;
		bool up = ble_gap_conn_find_by_addr(&peers[i], &d) == 0;
		const char *name = up ? hogp_name(d.conn_handle) : NULL;
		ctl_reply(client, "%s %s%s%s\n", pdbt_addr_str(&peers[i], s),
		    up ? "connected" : hold_left(backoff_slot(&peers[i], false)) ? "reconnect delayed after a failure" : "bonded",
		    name ? " " : "", name ? name : "");
	}
	if (n == 0)
		ctl_reply(client, "no bonded devices\n");
}

void
gap_status(int client)
{
	ble_addr_t a = { BLE_ADDR_PUBLIC, { 0 } };
	char s[32];

	a.type = own_addr == BLE_OWN_ADDR_RANDOM ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
	ble_hs_id_copy_addr(a.type, a.val, NULL);
	ctl_reply(client, "controller %s, %s%s\n", pdbt_addr_str(&a, s), synced ? "ready" : "starting",
	    busy ? ", busy" : ble_gap_conn_active() ? ", waiting for bonded devices" : "");
}
