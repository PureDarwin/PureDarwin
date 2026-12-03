// hogp.c - HID over GATT, the report host role (Bluetooth HID over GATT Profile 1.0, HID Service 1.0)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// After encryption: find the HID services, for each its characteristics, each report's Report
// Reference and CCCD and the report map, then read the PnP ID and the name, put the services in
// report mode, enable the input reports, and make a system HID device per service (a keyboard with
// a touchpad has two). What was found is kept per peer, so a bonded device that comes back is a HID
// device again as soon as the link is encrypted. A Service Changed indication (Core 6.0, Vol 3,
// Part G, 7.1) drops what was kept and finds it all again.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "os/os_mbuf.h"

#include "pdbt.h"

enum {
	UUID_GATT_SERVICE = 0x1801,
	UUID_SERVICE_CHANGED = 0x2a05,
	UUID_HID_SERVICE = 0x1812,
	UUID_DEVICE_NAME = 0x2a00,
	UUID_HID_INFO = 0x2a4a,
	UUID_REPORT_MAP = 0x2a4b,
	UUID_REPORT = 0x2a4d,
	UUID_PROTOCOL_MODE = 0x2a4e,
	UUID_PNP_ID = 0x2a50,
	UUID_CCCD = 0x2902,
	UUID_REPORT_REF = 0x2908,
	MAX_REPORTS = 24,
	MAX_CHRS = 40,
	MAX_SVCS = PDBT_HID_MAX_SERVICES,
	MAX_CONNS = MYNEWT_VAL(BLE_MAX_CONNECTIONS),
};

enum { REPORT_INPUT = 1, REPORT_OUTPUT = 2, REPORT_FEATURE = 3 };

struct report {
	uint16_t val, cccd, ref, end;
	uint8_t id, type, props;
};

// one HID service instance, a device of its own
struct hid_svc {
	uint16_t start, end, map_handle, proto;
	uint16_t nreports;
	struct report reports[MAX_REPORTS];
	uint32_t maplen;
	uint8_t map[PDBT_HID_MAX_DESCRIPTOR];
};

// what is cached per peer, as it is in the file
struct hid_info {
	uint32_t magic;
	uint16_t vendor, product, version, source;
	uint16_t nsvcs;
	uint16_t sc_val, sc_cccd;       // Service Changed, 0 if the device has none
	char name[64];
	struct hid_svc svcs[MAX_SVCS];
};

#define HID_CACHE_MAGIC 0x50444833u     // "PDH3"

struct hid_conn {
	bool used;
	uint16_t conn;
	ble_addr_t peer;
	int hid[MAX_SVCS];              // the system's devices, one per service
	bool ids[MAX_SVCS];
	int ndevs;
	int step, svc, index;
	int enabled, cccd_err;          // input reports with notifications on; the last failure
	bool cached;                    // the cache had it: after the MTU exchange, straight to S_PROTO
	bool running;                   // between hogp_start (or a restart) and finish
	bool restart;                   // the services changed: find them again once the current request is done
	uint8_t restarts;               // on this link, a peer that keeps changing them is no longer followed
	uint16_t sc_handle;             // Service Changed's value, kept across a restart (its handle does not move)
	uint16_t gatt_start, gatt_end, sc_end;
	struct ble_gatt_chr chrs[MAX_CHRS];
	int nchrs;
	// a notification carries ATT_MTU-3 bytes at most, so one that long may be a cut report: it is
	// read whole; one read at a time, the reports waiting for one by bit
	uint32_t long_pending[MAX_SVCS];
	uint32_t long_whole[MAX_SVCS];  // read whole once and as long as the notification: not cut
	bool long_busy, long_stale;
	int long_svc, long_rep;
	uint16_t long_len;
	uint8_t long_buf[PDBT_HID_MAX_REPORT];
	struct hid_info info;
	void (*ready)(uint16_t conn, int status);
};

static struct hid_conn conns[MAX_CONNS];

enum {
	S_MTU, S_SVC, S_CHRS, S_DSCS, S_REFS, S_MAP, S_NEXT_SVC, S_PNP, S_NAME, S_GATT_SVC, S_GATT_CHRS, S_GATT_DSCS,
	S_SAVE, S_PROTO, S_SC_ON, S_CCCDS, S_DEVICE,
};

static void next_step(struct hid_conn *h);

static struct hid_conn *
find(uint16_t conn)
{
	for (int i = 0; i < MAX_CONNS; i++)
		if (conns[i].used && conns[i].conn == conn)
			return &conns[i];
	return NULL;
}

static void
cache_path(const ble_addr_t *a, char *p, size_t n)
{
	snprintf(p, n, PDBT_STATE_DIR "/%02x%02x%02x%02x%02x%02x-%u.hid", a->val[5], a->val[4], a->val[3], a->val[2],
	    a->val[1], a->val[0], a->type);
}

static void
cache_save(struct hid_conn *h)
{
	char p[128], tmp[136];
	cache_path(&h->peer, p, sizeof(p));
	snprintf(tmp, sizeof(tmp), "%s.new", p);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0)
		return;
	h->info.magic = HID_CACHE_MAGIC;
	bool ok = write(fd, &h->info, sizeof(h->info)) == (ssize_t)sizeof(h->info);
	close(fd);
	if (!ok || rename(tmp, p) != 0)
		unlink(tmp);
}

static bool
cache_load(struct hid_conn *h)
{
	char p[128];
	cache_path(&h->peer, p, sizeof(p));
	int fd = open(p, O_RDONLY);
	if (fd < 0)
		return false;
	ssize_t n = read(fd, &h->info, sizeof(h->info));
	close(fd);
	h->info.name[sizeof(h->info.name) - 1] = 0;
	if (n != (ssize_t)sizeof(h->info) || h->info.magic != HID_CACHE_MAGIC || h->info.nsvcs == 0 ||
	    h->info.nsvcs > MAX_SVCS)
		return false;
	for (int i = 0; i < h->info.nsvcs; i++)
		if (h->info.svcs[i].nreports > MAX_REPORTS || h->info.svcs[i].maplen > PDBT_HID_MAX_DESCRIPTOR)
			return false;
	return true;
}

void
hogp_forget(const ble_addr_t *peer)
{
	char p[128];
	cache_path(peer, p, sizeof(p));
	unlink(p);
}

// does the report map give reports ids (Report ID, a global item, HID 1.11 section 6.2.2.7)
static bool
map_uses_ids(const uint8_t *m, size_t n)
{
	size_t i = 0;

	while (i < n) {
		uint8_t b = m[i];
		if (b == 0xfe) {
			if (i + 2 >= n)
				break;
			i += 3 + m[i + 1];
			continue;
		}
		size_t size = (b & 3) == 3 ? 4 : (b & 3);
		if ((b & 0xfc) == 0x84)
			return true;
		i += 1 + size;
	}
	return false;
}

static void
drop_devices(struct hid_conn *h)
{
	for (int i = 0; i < MAX_SVCS; i++) {
		if (h->hid[i] >= 0)
			bthid_destroy(h->hid[i]);
		h->hid[i] = -1;
	}
	h->ndevs = 0;
}

static void
finish(struct hid_conn *h, int status)
{
	void (*ready)(uint16_t, int) = h->ready;

	h->running = false;
	h->ready = NULL;
	if (ready != NULL)
		ready(h->conn, status);
	else if (status != 0) {
		// a discovery after Service Changed: the device has nothing that works on this link now
		pdbt_log("hogp: finding the services again failed, disconnecting\n");
		ble_gap_terminate(h->conn, BLE_ERR_REM_USER_CONN_TERM);
	}
}

// everything found on this link is stale: the system's devices go, discovery starts over
static void
rediscover(struct hid_conn *h)
{
	pdbt_log("hogp: the services changed, finding them again\n");
	h->restart = false;
	h->running = true;
	drop_devices(h);
	memset(h->long_pending, 0, sizeof(h->long_pending));
	memset(h->long_whole, 0, sizeof(h->long_whole));
	h->long_stale = h->long_busy;
	h->cached = false;
	memset(h->ids, 0, sizeof(h->ids));
	h->gatt_start = h->gatt_end = h->sc_end = 0;
	h->nchrs = 0;
	h->svc = h->index = 0;
	memset(&h->info, 0, sizeof(h->info));
	h->info.sc_val = h->sc_handle;
	h->step = S_SVC;
	next_step(h);
}

static void
fail(struct hid_conn *h, const char *what, int status)
{
	pdbt_log("hogp: %s failed (%d)\n", what, status);
	if (h->restart) {
		rediscover(h);
		return;
	}
	finish(h, status ? status : BLE_HS_EUNKNOWN);
}

static bool
done_or_error(struct hid_conn *h, const struct ble_gatt_error *e, const char *what)
{
	if (e->status == 0)
		return false;
	if (e->status == BLE_HS_EDONE) {
		h->step++;
		next_step(h);
	} else {
		fail(h, what, e->status);
	}
	return true;
}

// ---- the steps ----

// a GATT callback's connection: gone (ENOTCONN, the procedures of a link that broke), or a slot
// another link took since, is no reason to move a state machine on
static struct hid_conn *
live(uint16_t conn, const struct ble_gatt_error *e, void *arg)
{
	struct hid_conn *h = arg;

	if (!h->used || h->conn != conn || e->status == BLE_HS_ENOTCONN)
		return NULL;
	return h;
}

static void next_after_mtu(struct hid_conn *h);

static int
mtu_cb(uint16_t conn, const struct ble_gatt_error *e, uint16_t mtu, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);
	(void)mtu;

	if (h != NULL)
		next_after_mtu(h);
	return 0;
}

static int
svc_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_svc *s, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	struct hid_info *in = &h->info;
	if (e->status == 0 && s != NULL) {
		// a device with more services than the room for would come up without some of its reports
		if (in->nsvcs == MAX_SVCS) {
			pdbt_log("hogp: the device has more than %d HID services\n", MAX_SVCS);
			fail(h, "service discovery", BLE_HS_ENOMEM);
			return BLE_HS_ENOMEM;   // ends the discovery, with no further callback
		}
		in->svcs[in->nsvcs].start = s->start_handle;
		in->svcs[in->nsvcs].end = s->end_handle;
		in->nsvcs++;
		return 0;
	}
	if (e->status == BLE_HS_EDONE && in->nsvcs == 0) {
		fail(h, "no HID service,", BLE_HS_ENOENT);
		return 0;
	}
	h->svc = 0;
	done_or_error(h, e, "service discovery");
	return 0;
}

static int
chr_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_chr *c, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	struct hid_svc *sv = &h->info.svcs[h->svc];
	if (e->status == 0 && c != NULL) {
		// a service with more than the room for is no device to make: reports would be missing
		if (h->nchrs == MAX_CHRS) {
			pdbt_log("hogp: the HID service has more than %d characteristics\n", MAX_CHRS);
			fail(h, "characteristic discovery", BLE_HS_ENOMEM);
			return BLE_HS_ENOMEM;   // ends the discovery, with no further callback
		}
		h->chrs[h->nchrs++] = *c;
		return 0;
	}
	if (e->status == BLE_HS_EDONE) {
		for (int i = 0; i < h->nchrs; i++) {
			const struct ble_gatt_chr *c2 = &h->chrs[i];
			uint16_t u = ble_uuid_u16(&c2->uuid.u);
			uint16_t end = i + 1 < h->nchrs ? h->chrs[i + 1].def_handle - 1 : sv->end;
			if (u == UUID_REPORT_MAP)
				sv->map_handle = c2->val_handle;
			else if (u == UUID_PROTOCOL_MODE)
				sv->proto = c2->val_handle;
			else if (u == UUID_REPORT) {
				if (sv->nreports == MAX_REPORTS) {
					pdbt_log("hogp: the HID service has more than %d reports\n", MAX_REPORTS);
					fail(h, "characteristic discovery", BLE_HS_ENOMEM);
					return 0;
				}
				struct report *r = &sv->reports[sv->nreports++];
				memset(r, 0, sizeof(*r));
				r->val = c2->val_handle;
				r->end = end;
				r->props = c2->properties;
			}
		}
		pdbt_log("hogp: service %d: %d characteristics, %u reports\n", h->svc, h->nchrs, sv->nreports);
		if (sv->map_handle == 0) {
			fail(h, "no report map,", BLE_HS_ENOENT);
			return 0;
		}
	}
	done_or_error(h, e, "characteristic discovery");
	return 0;
}

static int
dsc_cb(uint16_t conn, const struct ble_gatt_error *e, uint16_t chr_val, const struct ble_gatt_dsc *d, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);
	(void)chr_val;

	if (h == NULL)
		return 0;
	struct hid_svc *sv = &h->info.svcs[h->svc];
	struct report *r = &sv->reports[h->index];
	if (e->status == 0 && d != NULL) {
		uint16_t u = ble_uuid_u16(&d->uuid.u);
		if (u == UUID_REPORT_REF)
			r->ref = d->handle;
		else if (u == UUID_CCCD)
			r->cccd = d->handle;
		return 0;
	}
	if (e->status == BLE_HS_EDONE) {
		// the next report's descriptors, or the next step
		if (++h->index < sv->nreports) {
			next_step(h);
			return 0;
		}
		h->index = 0;
	}
	done_or_error(h, e, "descriptor discovery");
	return 0;
}

static int
ref_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);
	uint8_t v[2] = { 0, 0 };

	if (h == NULL)
		return 0;
	struct report *r = &h->info.svcs[h->svc].reports[h->index];
	if (e->status != 0) {
		fail(h, "report reference read", e->status);
		return 0;
	}
	os_mbuf_copydata(a->om, 0, OS_MBUF_PKTLEN(a->om) < 2 ? OS_MBUF_PKTLEN(a->om) : 2, v);
	r->id = v[0];
	r->type = v[1];
	h->index++;
	next_step(h);
	return 0;
}

static int
map_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	struct hid_svc *sv = &h->info.svcs[h->svc];
	if (e->status == 0 && a != NULL) {
		uint16_t n = OS_MBUF_PKTLEN(a->om);
		// a map that does not fit is no device to make: a cut one would describe other reports
		if (a->offset + n > sizeof(sv->map)) {
			pdbt_log("hogp: the report map is larger than %d bytes\n", PDBT_HID_MAX_DESCRIPTOR);
			fail(h, "report map read", BLE_HS_ENOMEM);
			return BLE_HS_ENOMEM;   // ends the read, with no further callback
		}
		os_mbuf_copydata(a->om, 0, n, sv->map + a->offset);
		if (a->offset + n > sv->maplen)
			sv->maplen = a->offset + n;
		return 0;
	}
	if (e->status == BLE_HS_EDONE)
		pdbt_log("hogp: service %d: report map %u bytes\n", h->svc, sv->maplen);
	done_or_error(h, e, "report map read");
	return 0;
}

// optional reads: a missing PnP ID or name is no failure
static int
pnp_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	if (e->status == 0 && a != NULL) {
		uint8_t v[7];
		if (OS_MBUF_PKTLEN(a->om) >= 7 && os_mbuf_copydata(a->om, 0, 7, v) == 0) {
			h->info.source = v[0];
			h->info.vendor = (uint16_t)(v[1] | v[2] << 8);
			h->info.product = (uint16_t)(v[3] | v[4] << 8);
			h->info.version = (uint16_t)(v[5] | v[6] << 8);
		}
		return 0;
	}
	h->step++;
	next_step(h);
	return 0;
}

static int
name_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	if (e->status == 0 && a != NULL) {
		uint16_t n = OS_MBUF_PKTLEN(a->om);
		if (n >= sizeof(h->info.name))
			n = sizeof(h->info.name) - 1;
		os_mbuf_copydata(a->om, 0, n, h->info.name);
		h->info.name[n] = 0;
		pdbt_clean_name(h->info.name);
		return 0;
	}
	h->step++;
	next_step(h);
	return 0;
}

static int
cccd_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);
	(void)a;

	if (h == NULL)
		return 0;
	if (e->status != 0) {
		pdbt_log("hogp: service %d: enabling report %u failed (%d)\n", h->svc,
		    h->info.svcs[h->svc].reports[h->index].id, e->status);
		h->cccd_err = e->status;
	} else {
		h->enabled++;
	}
	h->index++;
	next_step(h);
	return 0;
}

// Service Changed, in the GATT service: optional, a device without it has a database that does not change
static int
gatt_svc_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_svc *s, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	if (e->status == 0 && s != NULL) {
		if (h->gatt_start == 0) {
			h->gatt_start = s->start_handle;
			h->gatt_end = s->end_handle;
		}
		return 0;
	}
	h->step = h->gatt_start != 0 ? S_GATT_CHRS : S_SAVE;
	next_step(h);
	return 0;
}

static int
gatt_chr_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_chr *c, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	if (e->status == 0 && c != NULL) {
		// the characteristic after Service Changed ends its descriptors
		if (h->info.sc_val != 0 && h->sc_end == h->gatt_end && c->def_handle > h->info.sc_val)
			h->sc_end = c->def_handle - 1;
		if (ble_uuid_u16(&c->uuid.u) == UUID_SERVICE_CHANGED && (c->properties & BLE_GATT_CHR_PROP_INDICATE)) {
			h->info.sc_val = h->sc_handle = c->val_handle;
			h->sc_end = h->gatt_end;
		}
		return 0;
	}
	h->step = h->info.sc_val != 0 && h->info.sc_val < h->sc_end ? S_GATT_DSCS : S_SAVE;
	next_step(h);
	return 0;
}

static int
gatt_dsc_cb(uint16_t conn, const struct ble_gatt_error *e, uint16_t chr_val, const struct ble_gatt_dsc *d, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);
	(void)chr_val;

	if (h == NULL)
		return 0;
	if (e->status == 0 && d != NULL) {
		if (ble_uuid_u16(&d->uuid.u) == UUID_CCCD)
			h->info.sc_cccd = d->handle;
		return 0;
	}
	h->step = S_SAVE;
	next_step(h);
	return 0;
}

static int
sc_on_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);
	(void)a;

	if (h == NULL)
		return 0;
	if (e->status != 0)
		pdbt_log("hogp: enabling Service Changed failed (%d)\n", e->status);
	h->step = S_CCCDS;
	next_step(h);
	return 0;
}

static void
next_after_mtu(struct hid_conn *h)
{
	h->index = 0;
	h->step = h->cached ? S_PROTO : S_SVC;
	next_step(h);
}

static void
make_device(struct hid_conn *h)
{
	struct hid_info *in = &h->info;
	char serial[32];

	pdbt_addr_str(&h->peer, serial);
	_Static_assert(PDBT_HID_MAX_SERVICES <= 4, "the location's top byte counts the services");
	for (int i = 0; i < in->nsvcs; i++) {
		struct hid_svc *sv = &in->svcs[i];
		h->ids[i] = map_uses_ids(sv->map, sv->maplen);
		h->hid[i] = bthid_create(sv->map, sv->maplen, in->vendor, in->product, in->version, in->source,
		    // one location per HID service: 0x2b, 0x2c... and the address's low 24 bits
		    (0x2bu + (uint32_t)i) << 24 | ((uint32_t)h->peer.val[2] << 16) | ((uint32_t)h->peer.val[1] << 8) |
		    h->peer.val[0],
		    in->name[0] ? in->name : "Bluetooth LE HID", serial);
		if (h->hid[i] < 0) {
			int rc = h->hid[i];
			drop_devices(h);
			fail(h, "creating the HID device", rc);
			return;
		}
		h->ndevs = i + 1;
		pdbt_log("hogp: %s is HID device %d (%04x:%04x)\n", in->name, h->hid[i], in->vendor, in->product);
	}
	finish(h, 0);
}

static void
next_step(struct hid_conn *h)
{
	struct hid_info *in = &h->info;
	struct hid_svc *sv = &in->svcs[h->svc];
	ble_uuid16_t u = BLE_UUID16_INIT(0);
	int rc = 0;

	if (h->restart) {
		rediscover(h);
		return;
	}
	switch (h->step) {
	case S_MTU:
		rc = ble_gattc_exchange_mtu(h->conn, mtu_cb, h);
		if (rc == BLE_HS_EALREADY) {
			next_after_mtu(h);
			return;
		}
		break;
	case S_SVC:
		u.value = UUID_HID_SERVICE;
		rc = ble_gattc_disc_svc_by_uuid(h->conn, &u.u, svc_cb, h);
		break;
	case S_CHRS:
		h->nchrs = 0;
		rc = ble_gattc_disc_all_chrs(h->conn, sv->start, sv->end, chr_cb, h);
		break;
	case S_DSCS:
		// a report characteristic that ends at its value has no descriptors to find
		while (h->index < sv->nreports && sv->reports[h->index].val >= sv->reports[h->index].end)
			h->index++;
		if (h->index >= sv->nreports) {
			h->index = 0;
			h->step++;
			next_step(h);
			return;
		}
		rc = ble_gattc_disc_all_dscs(h->conn, sv->reports[h->index].val, sv->reports[h->index].end, dsc_cb, h);
		break;
	case S_REFS:
		while (h->index < sv->nreports && sv->reports[h->index].ref == 0)
			h->index++;
		if (h->index >= sv->nreports) {
			h->index = 0;
			h->step++;
			next_step(h);
			return;
		}
		rc = ble_gattc_read(h->conn, sv->reports[h->index].ref, ref_cb, h);
		break;
	case S_MAP:
		sv->maplen = 0;
		rc = ble_gattc_read_long(h->conn, sv->map_handle, 0, map_cb, h);
		break;
	case S_NEXT_SVC:
		// the next service's characteristics, or what the device has once
		h->index = 0;
		if (++h->svc < in->nsvcs) {
			h->step = S_CHRS;
		} else {
			h->svc = 0;
			h->step++;
		}
		next_step(h);
		return;
	case S_PNP:
		u.value = UUID_PNP_ID;
		rc = ble_gattc_read_by_uuid(h->conn, 1, 0xffff, &u.u, pnp_cb, h);
		break;
	case S_NAME:
		u.value = UUID_DEVICE_NAME;
		rc = ble_gattc_read_by_uuid(h->conn, 1, 0xffff, &u.u, name_cb, h);
		break;
	case S_GATT_SVC:
		u.value = UUID_GATT_SERVICE;
		rc = ble_gattc_disc_svc_by_uuid(h->conn, &u.u, gatt_svc_cb, h);
		break;
	case S_GATT_CHRS:
		rc = ble_gattc_disc_all_chrs(h->conn, h->gatt_start, h->gatt_end, gatt_chr_cb, h);
		break;
	case S_GATT_DSCS:
		rc = ble_gattc_disc_all_dscs(h->conn, h->info.sc_val, h->sc_end, gatt_dsc_cb, h);
		break;
	case S_SAVE:
		for (int i = 0; i < in->nsvcs; i++)
			for (int j = 0; j < in->svcs[i].nreports; j++) {
				const struct report *r = &in->svcs[i].reports[j];
				pdbt_log("hogp: service %d report %u type %u value %u cccd %u\n", i, r->id, r->type, r->val,
				    r->cccd);
			}
		cache_save(h);
		h->step++;
		next_step(h);
		return;
	case S_PROTO:
		// Report protocol mode (HIDS 1.0, 3.6); without response, as the service defines it
		for (int i = 0; i < in->nsvcs; i++)
			if (in->svcs[i].proto != 0) {
				uint8_t mode = 1;
				ble_gattc_write_no_rsp_flat(h->conn, in->svcs[i].proto, &mode, 1);
			}
		h->svc = h->index = 0;
		h->enabled = h->cccd_err = 0;
		h->step++;
		next_step(h);
		return;
	case S_SC_ON:
		// indications on; a bonded server keeps this, written again like the input reports' CCCDs
		if (in->sc_cccd == 0) {
			h->step++;
			next_step(h);
			return;
		}
		{
			static const uint8_t indicate[2] = { 2, 0 };
			rc = ble_gattc_write_flat(h->conn, in->sc_cccd, indicate, 2, sc_on_cb, h);
		}
		break;
	case S_CCCDS:
		// every service's input reports, in turn
		while (h->svc < in->nsvcs) {
			sv = &in->svcs[h->svc];
			if (h->index >= sv->nreports) {
				h->svc++;
				h->index = 0;
			} else if (sv->reports[h->index].type != REPORT_INPUT || sv->reports[h->index].cccd == 0) {
				h->index++;
			} else {
				break;
			}
		}
		if (h->svc >= in->nsvcs) {
			// a device none of whose input reports could be turned on would sit there silent
			if (h->enabled == 0) {
				fail(h, "enabling the input reports", h->cccd_err ? h->cccd_err : BLE_HS_ENOTSUP);
				return;
			}
			h->svc = 0;
			h->step++;
			next_step(h);
			return;
		}
		{
			static const uint8_t notify[2] = { 1, 0 };
			rc = ble_gattc_write_flat(h->conn, sv->reports[h->index].cccd, notify, 2, cccd_cb, h);
		}
		break;
	case S_DEVICE:
		make_device(h);
		return;
	}
	if (rc != 0)
		fail(h, "a GATT request", rc);
}

void
hogp_start(uint16_t conn, const ble_addr_t *peer, bool fresh, void (*ready)(uint16_t conn, int status))
{
	struct hid_conn *h = find(conn);

	if (h != NULL && h->ndevs > 0) {
		ready(conn, 0);
		return;
	}
	// encrypted again (a key refresh) while the services are being found: that goes on, and says when it is done
	if (h != NULL && h->running) {
		if (h->ready == NULL)
			h->ready = ready;
		return;
	}
	if (h == NULL) {
		for (int i = 0; i < MAX_CONNS && h == NULL; i++)
			if (!conns[i].used)
				h = &conns[i];
		if (h == NULL) {
			ready(conn, BLE_HS_ENOMEM);
			return;
		}
	}
	memset(h, 0, sizeof(*h));
	h->used = true;
	h->conn = conn;
	h->peer = *peer;
	for (int i = 0; i < MAX_SVCS; i++)
		h->hid[i] = -1;
	h->ready = ready;
	h->running = true;
	// the ATT MTU is 23 again on every link: exchanged first, a cached device's too
	h->step = S_MTU;
	if (!fresh && cache_load(h)) {
		pdbt_log("hogp: %s from the cache\n", h->info.name);
		h->cached = true;
		h->sc_handle = h->info.sc_val;
	} else {
		memset(&h->info, 0, sizeof(h->info));
	}
	next_step(h);
}

// ---- input reports ----

static void
deliver(struct hid_conn *h, int svc, int rep, const uint8_t *data, size_t n)
{
	uint8_t b[1 + PDBT_HID_MAX_REPORT];
	const struct report *r = &h->info.svcs[svc].reports[rep];
	size_t off = 0;

	if (h->hid[svc] < 0)
		return;
	if (h->ids[svc])
		b[off++] = r->id;
	// a cut report would be read as another one: not passed on
	if (n > PDBT_HID_MAX_REPORT) {
		pdbt_log("hogp: report %u of %zu bytes is longer than %d, dropped\n", r->id, n, PDBT_HID_MAX_REPORT);
		return;
	}
	memcpy(b + off, data, n);
	bthid_input(h->hid[svc], b, off + n);
}

static void long_next(struct hid_conn *h);

static void
long_done(struct hid_conn *h, int status)
{
	if (!h->long_stale && h->ndevs > 0) {
		if (status == 0) {
			// no longer than the notification: the report is that long, its notifications are whole
			uint16_t mtu = ble_att_mtu(h->conn);
			if (mtu > 3 && h->long_len == mtu - 3)
				h->long_whole[h->long_svc] |= 1u << h->long_rep;
			deliver(h, h->long_svc, h->long_rep, h->long_buf, h->long_len);
		} else
			pdbt_log("hogp: reading report %u whole failed (%d)\n",
			    h->info.svcs[h->long_svc].reports[h->long_rep].id, status);
	}
	h->long_busy = h->long_stale = false;
	long_next(h);
}

static int
long_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg)
{
	struct hid_conn *h = live(conn, e, arg);

	if (h == NULL)
		return 0;
	if (e->status == 0 && a != NULL) {
		uint16_t n = OS_MBUF_PKTLEN(a->om);
		if (a->offset + n > sizeof(h->long_buf)) {
			long_done(h, BLE_HS_ENOMEM);
			return BLE_HS_ENOMEM;   // ends the read, with no further callback
		}
		os_mbuf_copydata(a->om, 0, n, h->long_buf + a->offset);
		if (a->offset + n > h->long_len)
			h->long_len = a->offset + n;
		return 0;
	}
	long_done(h, e->status == BLE_HS_EDONE ? 0 : e->status);
	return 0;
}

static void
long_next(struct hid_conn *h)
{
	for (int i = 0; i < h->info.nsvcs && !h->long_busy; i++)
		while (h->long_pending[i] != 0 && !h->long_busy) {
			int j = __builtin_ctz(h->long_pending[i]);
			h->long_pending[i] &= ~(1u << j);
			h->long_svc = i;
			h->long_rep = j;
			h->long_len = 0;
			int rc = ble_gattc_read_long(h->conn, h->info.svcs[i].reports[j].val, 0, long_cb, h);
			if (rc == 0)
				h->long_busy = true;
			else
				pdbt_log("hogp: reading report %u whole failed (%d)\n", h->info.svcs[i].reports[j].id, rc);
		}
}

void
hogp_notify(uint16_t conn, uint16_t handle, struct os_mbuf *om)
{
	struct hid_conn *h = find(conn);
	uint8_t b[PDBT_HID_MAX_REPORT];

	if (h == NULL)
		return;
	if (h->sc_handle != 0 && handle == h->sc_handle) {
		// the cache is stale whatever range the indication names; the running request ends first
		hogp_forget(&h->peer);
		if (h->restarts >= 4) {
			pdbt_log("hogp: the services changed again, ignored after %u restarts on this link\n", h->restarts);
			return;
		}
		h->restarts++;
		if (h->running)
			h->restart = true;
		else
			rediscover(h);
		return;
	}
	if (h->ndevs == 0)
		return;
	for (int i = 0; i < h->info.nsvcs; i++)
		for (int j = 0; j < h->info.svcs[i].nreports; j++) {
			struct report *r = &h->info.svcs[i].reports[j];
			if (r->val != handle || r->type != REPORT_INPUT)
				continue;
			uint16_t n = OS_MBUF_PKTLEN(om);
			uint16_t mtu = ble_att_mtu(conn);
			// as long as a notification can be: the rest of the report is read (the value read is the
			// latest, so one read stands for every such notification that came meanwhile)
			if (mtu > 3 && n == mtu - 3 && (r->props & BLE_GATT_CHR_PROP_READ) &&
			    !(h->long_whole[i] & (1u << j))) {
				h->long_pending[i] |= 1u << j;
				long_next(h);
				return;
			}
			if (n > sizeof(b)) {
				pdbt_log("hogp: report %u of %u bytes is longer than %d, dropped\n", r->id, n, PDBT_HID_MAX_REPORT);
				return;
			}
			os_mbuf_copydata(om, 0, n, b);
			deliver(h, i, j, b, n);
			return;
		}
}

// ---- output and feature reports, from the system (the keyboard's LEDs) ----

static int
output_written(uint16_t conn, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *ctx)
{
	(void)conn;
	(void)attr;
	bthid_output_done(ctx, error->status == 0 ? 0 : -EIO);
	return 0;
}

static void
output(int id, uint8_t type, uint8_t report_id, const uint8_t *data, size_t len, void *ctx)
{
	for (int i = 0; i < MAX_CONNS; i++) {
		struct hid_conn *h = &conns[i];
		if (!h->used)
			continue;
		for (int s = 0; s < h->info.nsvcs && s < h->ndevs; s++) {
			if (h->hid[s] != id)
				continue;
			uint8_t want = type == 2 ? REPORT_FEATURE : REPORT_OUTPUT;
			const struct hid_svc *sv = &h->info.svcs[s];
			for (int j = 0; j < sv->nreports; j++) {
				const struct report *r = &sv->reports[j];
				if (r->type != want || r->id != report_id)
					continue;
				if (report_id != 0 && len > 0 && data[0] == report_id) {
					data++;
					len--;
				}
				// an attribute value is 512 bytes at most (Core 6.0, Vol 3, Part F, 3.2.9)
				if (len > 512) {
					bthid_output_done(ctx, -EMSGSIZE);
					return;
				}
				uint16_t mtu = ble_att_mtu(h->conn);
				bool fits = mtu > 3 && len <= (size_t)mtu - 3;
				int rc;
				if (fits && (r->props & BLE_GATT_CHR_PROP_WRITE_NO_RSP)) {
					rc = ble_gattc_write_no_rsp_flat(h->conn, r->val, data, (uint16_t)len);
					bthid_output_done(ctx, rc == 0 ? 0 : -EIO);
					return;
				}
				if (fits) {
					rc = ble_gattc_write_flat(h->conn, r->val, data, (uint16_t)len, output_written, ctx);
				} else {
					// longer than one request carries: the long write, which takes the mbuf in any case
					struct os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
					rc = om != NULL ? ble_gattc_write_long(h->conn, r->val, 0, om, output_written, ctx) :
					    BLE_HS_ENOMEM;
				}
				if (rc != 0)
					bthid_output_done(ctx, -EIO);
				return;
			}
			bthid_output_done(ctx, -ENOENT);
			return;
		}
	}
	bthid_output_done(ctx, -ENOENT);
}

void
hogp_disconnected(uint16_t conn)
{
	struct hid_conn *h = find(conn);

	if (h == NULL)
		return;
	drop_devices(h);
	h->used = false;
}

const char *
hogp_name(uint16_t conn)
{
	struct hid_conn *h = find(conn);

	return h != NULL && h->info.name[0] ? h->info.name : NULL;
}

__attribute__((constructor)) static void
hogp_init(void)
{
	bthid_output_cb(output);
}
