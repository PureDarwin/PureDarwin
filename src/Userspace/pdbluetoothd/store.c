// store.c - bonds (our and the peer's keys) and CCCDs kept in PDBT_STATE_DIR/keys across restarts
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// NimBLE's RAM store holds them while the host runs; every change is written out whole,
// to a new file renamed over the old one.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "nimble/nimble_npl_os_log.h"
#include "store/config/ble_store_config.h"

void ble_store_config_init(void); // not in its header: sysinit calls it on Mynewt

#include "bondgate.h"
#include "pdbt.h"

#define KEYS PDBT_STATE_DIR "/keys"

struct keys_header {
	char magic[8];
	uint32_t sec_size;
	uint32_t cccd_size;
};

static bool loading;

static size_t
value_size(int type)
{
	return type == BLE_STORE_OBJ_TYPE_CCCD ? sizeof(struct ble_store_value_cccd) : sizeof(struct ble_store_value_sec);
}

static int
save_one(int type, union ble_store_value *val, void *cookie)
{
	FILE *f = cookie;
	uint8_t t = (uint8_t)type;

	fwrite(&t, 1, 1, f);
	fwrite(val, value_size(type), 1, f);
	return 0;
}

static void
save(void)
{
	struct keys_header h = { "PDBTKEY1", sizeof(struct ble_store_value_sec), sizeof(struct ble_store_value_cccd) };
	int fd = open(KEYS ".new", O_WRONLY | O_CREAT | O_TRUNC, 0600);
	FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;

	if (f == NULL) {
		pdbt_log("store: cannot write %s: %s\n", KEYS ".new", strerror(errno));
		if (fd >= 0)
			close(fd);
		return;
	}
	fwrite(&h, sizeof(h), 1, f);
	ble_store_iterate(BLE_STORE_OBJ_TYPE_OUR_SEC, save_one, f);
	ble_store_iterate(BLE_STORE_OBJ_TYPE_PEER_SEC, save_one, f);
	ble_store_iterate(BLE_STORE_OBJ_TYPE_CCCD, save_one, f);
	bool ok = fflush(f) == 0 && fsync(fd) == 0 && !ferror(f);
	int err = ok ? 0 : errno;
	if (fclose(f) != 0 && ok) {
		ok = false;
		err = errno;
	}
	if (ok && rename(KEYS ".new", KEYS) != 0) {
		ok = false;
		err = errno;
	}
	if (!ok) {
		pdbt_log("store: cannot save the keys: %s\n", strerror(err ? err : EIO));
		unlink(KEYS ".new");
	}
}

static int
store_write(int type, const union ble_store_value *val)
{
	bool peer_key = type == BLE_STORE_OBJ_TYPE_PEER_SEC;
	bool sec = peer_key || type == BLE_STORE_OBJ_TYPE_OUR_SEC;
	bool rejected = sec && !gap_bond_write_allowed(type, &val->sec);
	int rc = rejected ? BLE_HS_EAUTHEN : ble_store_config_write(type, val);
	if (pd_npl_trace && peer_key) {
		char s[32];
		pdbt_log("store: %u ms peer=%s gate_rejected=%u status=%d ltk_present=%u auth=%u sc=%u\n",
		    ble_npl_time_get(), pdbt_addr_str(&val->sec.peer_addr, s), rejected, rc,
		    val->sec.ltk_present, val->sec.authenticated, val->sec.sc);
	}

	if (rc == 0 && !loading)
		save();
	return rc;
}

static int
store_delete(int type, const union ble_store_key *key)
{
	int rc = ble_store_config_delete(type, key);

	if (rc == 0 && !loading)
		save();
	return rc;
}

static void
load(void)
{
	struct keys_header h;
	union ble_store_value v;
	uint8_t t;
	int n = 0;
	FILE *f = fopen(KEYS, "r");

	if (f == NULL)
		return;
	if (fread(&h, sizeof(h), 1, f) != 1 || memcmp(h.magic, "PDBTKEY1", 8) != 0 ||
	    h.sec_size != sizeof(struct ble_store_value_sec) || h.cccd_size != sizeof(struct ble_store_value_cccd)) {
		pdbt_log("store: %s is not ours, ignored\n", KEYS);
		fclose(f);
		return;
	}
	loading = true;
	while (fread(&t, 1, 1, f) == 1) {
		if (t < BLE_STORE_OBJ_TYPE_OUR_SEC || t > BLE_STORE_OBJ_TYPE_CCCD ||
		    fread(&v, value_size(t), 1, f) != 1)
			break;
		if (ble_store_config_write(t, &v) == 0)
			n++;
	}
	loading = false;
	fclose(f);
	pdbt_log("store: %d records\n", n);
}

// A full store: the bond gate's rule, in place of NimBLE's removing the oldest bond
static int
store_status(struct ble_store_status_event *ev, void *arg)
{
	struct ble_gap_conn_desc d;
	struct ble_store_key_sec k = { 0 };
	struct ble_store_value_sec v;
	bool bonded = false;
	int stored = MYNEWT_VAL(BLE_STORE_MAX_BONDS);

	(void)arg;
	if (ev->event_code != BLE_STORE_EVENT_FULL && ev->event_code != BLE_STORE_EVENT_OVERFLOW)
		return BLE_HS_EUNKNOWN;
	if (ev->event_code == BLE_STORE_EVENT_FULL && ble_gap_conn_find(ev->full.conn_handle, &d) == 0) {
		k.peer_addr = d.peer_id_addr;
		bonded = ble_store_read_peer_sec(&k, &v) == 0;
	}
	if (ev->event_code == BLE_STORE_EVENT_FULL && ble_store_util_count(ev->full.obj_type, &stored) != 0)
		stored = MYNEWT_VAL(BLE_STORE_MAX_BONDS);
	if (pdbt_bondgate_room(ev->event_code == BLE_STORE_EVENT_OVERFLOW, bonded, stored,
	    MYNEWT_VAL(BLE_STORE_MAX_BONDS)))
		return 0;
	if (ev->event_code == BLE_STORE_EVENT_OVERFLOW && ev->overflow.obj_type == BLE_STORE_OBJ_TYPE_CCCD) {
		pdbt_log("store: no room for another subscription (%d), it is not kept\n",
		    MYNEWT_VAL(BLE_STORE_MAX_CCCDS));
		return BLE_HS_ESTORE_CAP;
	}
	pdbt_log("store: no room for another bond (%d), a new pairing is refused; btutil can remove one\n",
	    MYNEWT_VAL(BLE_STORE_MAX_BONDS));
	return BLE_HS_ESTORE_CAP;
}

void
store_init(void)
{
	mkdir(PDBT_STATE_DIR, 0700);
	ble_store_config_init();
	ble_hs_cfg.store_write_cb = store_write;
	ble_hs_cfg.store_delete_cb = store_delete;
	ble_hs_cfg.store_status_cb = store_status;
	load();
}
