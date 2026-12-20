// main.c - pdbluetoothd: the Bluetooth LE host for HID devices (Apache NimBLE on a PDUSBBluetooth controller)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>

#include "nimble/nimble_port.h"
#include "nimble/nimble_npl_os_log.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "pdbt.h"

void
pdbt_log(const char *fmt, ...)
{
	char ts[32];
	time_t now = time(NULL);
	struct tm tm;
	va_list ap;

	strftime(ts, sizeof(ts), "%H:%M:%S", localtime_r(&now, &tm));
	flockfile(stderr);
	fprintf(stderr, "%s ", ts);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	funlockfile(stderr);
}

const char *
pdbt_addr_str(const ble_addr_t *a, char buf[32])
{
	snprintf(buf, 32, "%02x:%02x:%02x:%02x:%02x:%02x/%s", a->val[5], a->val[4], a->val[3], a->val[2], a->val[1],
	    a->val[0], a->type == BLE_ADDR_PUBLIC ? "public" : "random");
	return buf;
}

// a name a peer gave (advertised, or its GATT Device Name) goes to the log, a terminal and the HID
// Product: what is not printable UTF-8 (C0 and C1 controls, DEL, broken sequences) becomes '?'
void
pdbt_clean_name(char *s)
{
	unsigned char *p = (unsigned char *)s;

	while (*p != 0) {
		int n = *p < 0x80 ? 1 : (*p & 0xe0) == 0xc0 ? 2 : (*p & 0xf0) == 0xe0 ? 3 : (*p & 0xf8) == 0xf0 ? 4 : 0;
		bool ok = n > 0;
		for (int i = 1; ok && i < n; i++)
			ok = (p[i] & 0xc0) == 0x80;
		if (ok && n == 1 && (*p < 0x20 || *p == 0x7f))
			ok = false;
		if (ok && n == 2 && (p[0] < 0xc2 || (p[0] == 0xc2 && p[1] < 0xa0)))
			ok = false;
		if (!ok) {
			*p++ = '?';
			continue;
		}
		p += n;
	}
}

static int
hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c = (char)tolower((unsigned char)c);
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// aa:bb:cc:dd:ee:ff[/public|/random]; without a type a static random address (top bits 11) is random
int
pdbt_addr_parse(const char *s, ble_addr_t *a)
{
	// six pairs of hex digits, then nothing or one of the two types
	for (int i = 5; i >= 0; i--) {
		int hi = hexval(s[0]), lo = hi < 0 ? -1 : hexval(s[1]);
		if (lo < 0)
			return -1;
		a->val[i] = (uint8_t)(hi << 4 | lo);
		s += 2;
		if (i > 0 && *s++ != ':')
			return -1;
	}
	if (*s == '\0')
		a->type = (a->val[5] & 0xc0) == 0xc0 ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
	else if (strcmp(s, "/public") == 0)
		a->type = BLE_ADDR_PUBLIC;
	else if (strcmp(s, "/random") == 0)
		a->type = BLE_ADDR_RANDOM;
	else
		return -1;
	return 0;
}

struct post {
	struct ble_npl_event ev;
	void (*fn)(void *);
	void *arg;
};

static void
post_run(struct ble_npl_event *ev)
{
	struct post *p = ble_npl_event_get_arg(ev);

	p->fn(p->arg);
	free(p);
}

void
pdbt_post(void (*fn)(void *), void *arg)
{
	struct post *p = calloc(1, sizeof(*p));

	if (p == NULL)
		return;
	p->fn = fn;
	p->arg = arg;
	ble_npl_event_init(&p->ev, post_run, p);
	ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &p->ev);
}

static void
on_sync(void)
{
	ble_hs_util_ensure_addr(0);
	gap_synced();
}

static void
on_reset(int reason)
{
	pdbt_log("host: reset (%d)\n", reason);
}

static void
controller_lost(void)
{
	// the controller is gone, or the host is out of step with it: launchd (KeepAlive) starts us
	// again, and we set up whichever controller is there; from the reader's thread, so no atexit
	// handlers while the host thread runs
	pdbt_log("exiting, to start over\n");
	_exit(0);
}

static void
controller_matched(void *sem, io_iterator_t it)
{
	io_object_t o;
	bool any = false;

	while ((o = IOIteratorNext(it)) != IO_OBJECT_NULL) {
		IOObjectRelease(o);
		any = true;
	}
	if (any)
		dispatch_semaphore_signal(sem);
}

static void
drained(void *ctx)
{
	(void)ctx;
}

// the first controller we can open, waiting for one to be matched when there is none
static int
controller_open(struct pdbt_info *info)
{
	dispatch_semaphore_t sem = dispatch_semaphore_create(0);
	dispatch_queue_t q = dispatch_queue_create("org.puredarwin.pdbluetoothd.match", DISPATCH_QUEUE_SERIAL);
	IONotificationPortRef port = IONotificationPortCreate(kIOMainPortDefault);
	io_iterator_t it = IO_OBJECT_NULL;
	bool logged = false;
	int r;

	if (sem == NULL || q == NULL || port == NULL) {
		r = -ENOMEM;
		goto out;
	}
	IONotificationPortSetDispatchQueue(port, q);
	if (IOServiceAddMatchingNotification(port, kIOMatchedNotification, IOServiceMatching(kPDBluetoothHCIClass),
	    controller_matched, sem, &it) != kIOReturnSuccess) {
		pdbt_log("controller: cannot watch for one\n");
		r = -ENXIO;
		logged = true;
		goto out;
	}
	// arms the notification; what is there already is tried below anyway
	controller_matched(sem, it);
	// only a missing controller is waited for; one that is there but cannot be opened (still held by
	// an exiting instance, going away) ends the daemon, and launchd starts it again
	while ((r = hci_dev_open(info)) == -ENOENT) {
		static bool said;
		if (!said)
			pdbt_log("waiting for a controller\n");
		said = true;
		dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
	}
out:
	if (r != 0 && !logged)
		pdbt_log("controller: %s\n", strerror(-r));
	if (it != IO_OBJECT_NULL)
		IOObjectRelease(it);
	if (port != NULL)
		IONotificationPortDestroy(port);
	// a notification already on the queue still uses the semaphore: it runs before they go
	if (q != NULL) {
		dispatch_sync_f(q, NULL, drained);
		dispatch_release(q);
	}
	if (sem != NULL)
		dispatch_release(sem);
	return r;
}

int
main(int argc, char **argv)
{
	struct pdbt_info info;
	int ch;

	// -t: HCI and key-store trace, headers only, never key material
	while ((ch = getopt(argc, argv, "dvt")) != -1) {
		if (ch == 'd')
			pd_npl_log_level = PD_NPL_LOG_DEBUG;
		else if (ch == 'v')
			pd_npl_log_level = PD_NPL_LOG_INFO;
		else if (ch == 't')
			pd_npl_trace = true;
	}
	if (pd_npl_trace)
		pd_npl_log_level = PD_NPL_LOG_DEBUG;
	setvbuf(stderr, NULL, _IOLBF, 0);
	// a btutil that goes away early (| head, ^C) must not take the daemon with it
	signal(SIGPIPE, SIG_IGN);

	// btutil gets an answer while we wait for a controller too
	ctl_start();
	// _exit, as in controller_lost: the XPC queue is running, atexit handlers must not race it
	if (controller_open(&info) != 0)
		_exit(1);
	pdbt_log("controller: usb %04x:%04x\n", info.vendor, info.product);
	// its termination ends the daemon from here on, as a lost controller does; one already terminated
	// takes no notification, and it is lost the same way
	int w = hci_dev_watch(controller_lost);
	if (w == -ENODEV) {
		pdbt_log("hci: controller gone\n");
		controller_lost();
	}
	if (w != 0) {
		pdbt_log("hci: the controller cannot be watched\n");
		_exit(1);
	}
	int v = vendor_setup(&info);
	if (v == -ENODEV) {
		// no restarts while it is there: launchd starts us again once it went
		hci_dev_wait_gone();
		_exit(0);
	}
	if (v != 0) {
		pdbt_log("vendor setup failed\n");
		_exit(1);
	}
	if (bthid_open() != 0)
		pdbt_log("no IOHIDResource: HID devices will not reach the system\n");

	nimble_port_init();
	ble_hs_cfg.sync_cb = on_sync;
	ble_hs_cfg.reset_cb = on_reset;
	ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
	ble_hs_cfg.sm_bonding = 1;
	ble_hs_cfg.sm_mitm = 1;
	ble_hs_cfg.sm_sc = 1;
	ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
	ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
	ble_svc_gap_init();
	ble_svc_gatt_init();
	{
		char host[64] = "PureDarwin";
		gethostname(host, sizeof(host));
		host[sizeof(host) - 1] = 0;
		ble_svc_gap_device_name_set(host);
	}
	store_init();
	if (hci_dev_start() != 0) {
		pdbt_log("cannot start the HCI reader\n");
		_exit(1);
	}
	ctl_host_running();
	pdbt_log("running\n");
	nimble_port_run();
	return 0;
}
