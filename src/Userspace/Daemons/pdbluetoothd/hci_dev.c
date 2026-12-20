// hci_dev.c - NimBLE's HCI transport to a PDUSBBluetooth controller, through its user client
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <IOKit/IOKitLib.h>
#include <IOKit/IODataQueueClient.h>
#include <IOKit/IOMessage.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>

#include "os/os.h"
#include "os/os_mbuf.h"
#include "nimble/ble.h"
#include "nimble/hci_common.h"
#include "nimble/nimble_npl_os_log.h"
#include "nimble/transport.h"
#include "nimble/transport_impl.h"

#include "PDBluetoothHCI.h"
#include "pdbt.h"

static io_service_t hci_service = IO_OBJECT_NULL;
static io_connect_t hci_connect = IO_OBJECT_NULL;
static IODataQueueMemory *hci_queue;
static mach_port_t hci_port = MACH_PORT_NULL;
static IONotificationPortRef hci_notify;
static io_object_t hci_interest = IO_OBJECT_NULL;
static pthread_mutex_t tx_lock = PTHREAD_MUTEX_INITIALIZER;
static void (*hci_lost)(void);

#define ACL_HANDLE_MASK 0x0fff
#define ACL_PB_MASK     0x3000
#define ACL_PB_CONT     0x1000
#define L2CAP_LE_SMP    0x0006

static uint16_t
get_le16_bytes(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

// Trace headers only: Start Encryption, LTK replies and SMP can all contain keys.
static void
trace_command(const uint8_t *cmd, size_t len, ble_npl_time_t at, int status)
{
	uint16_t opcode = get_le16_bytes(cmd);
	int handle = -1;
	switch (opcode) {
	case BLE_HCI_OP(BLE_HCI_OGF_LINK_CTRL, BLE_HCI_OCF_DISCONNECT_CMD):
	case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_START_ENCRYPT):
	case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_LT_KEY_REQ_REPLY):
	case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_LT_KEY_REQ_NEG_REPLY):
	case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_RD_REM_FEAT):
	case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_CONN_UPDATE):
		if (len >= 5)
			handle = get_le16_bytes(cmd + 3);
		break;
	}
	pdbt_log("hci: %u ms TX CMD opcode=0x%04x handle=%d send_rc=%d\n", at, opcode, handle, status);
}

static void
trace_event(const uint8_t *ev, size_t len, ble_npl_time_t at)
{
	int handle = -1, sub = -1, status = -1, opcode = -1, reason = -1, enabled = -1;
	switch (ev[0]) {
	case BLE_HCI_EVCODE_COMMAND_STATUS:
		if (len >= 6) {
			status = ev[2];
			opcode = get_le16_bytes(ev + 4);
		}
		break;
	case BLE_HCI_EVCODE_COMMAND_COMPLETE:
		if (len >= 5)
			opcode = get_le16_bytes(ev + 3);
		if (len >= 6)
			status = ev[5];
		break;
	case BLE_HCI_EVCODE_DISCONN_CMP:
	case BLE_HCI_EVCODE_ENCRYPT_CHG:
	case BLE_HCI_EVCODE_ENC_KEY_REFRESH:
		if (len >= 5) {
			status = ev[2];
			handle = get_le16_bytes(ev + 3);
		}
		if (len >= 6 && ev[0] == BLE_HCI_EVCODE_DISCONN_CMP)
			reason = ev[5];
		if (len >= 6 && ev[0] == BLE_HCI_EVCODE_ENCRYPT_CHG)
			enabled = ev[5];
		break;
	case BLE_HCI_EVCODE_LE_META:
		if (len < 3)
			break;
		sub = ev[2];
		switch (sub) {
		case BLE_HCI_LE_SUBEV_CONN_COMPLETE:
		case BLE_HCI_LE_SUBEV_ENH_CONN_COMPLETE:
		case BLE_HCI_LE_SUBEV_CONN_UPD_COMPLETE:
		case BLE_HCI_LE_SUBEV_RD_REM_USED_FEAT:
			if (len >= 6) {
				status = ev[3];
				handle = get_le16_bytes(ev + 4);
			}
			break;
		case BLE_HCI_LE_SUBEV_LT_KEY_REQ:
		case BLE_HCI_LE_SUBEV_DATA_LEN_CHG:
			if (len >= 5)
				handle = get_le16_bytes(ev + 3);
			break;
		}
		break;
	}
	char command[8] = "-";
	if (opcode >= 0)
		snprintf(command, sizeof(command), "0x%04x", (unsigned)opcode);
	pdbt_log("hci: %u ms RX EVT event=0x%02x sub=%d handle=%d cmd=%s status=%d reason=%d enabled=%d\n",
	    at, ev[0], sub, handle, command, status, reason, enabled);
}

static void
trace_smp(const uint8_t *acl, size_t len, bool rx, bool dropped, ble_npl_time_t at)
{
	static struct smp_trace_fragment {
		uint8_t header[5];  // four-byte L2CAP header and the SMP opcode
		uint8_t used;
		bool first_seen, dropped;
		ble_npl_time_t started;
	} fragments[2][ACL_HANDLE_MASK + 1];
	uint16_t hdr = get_le16_bytes(acl);
	uint16_t handle = hdr & ACL_HANDLE_MASK;
	struct smp_trace_fragment *f = &fragments[rx ? 0 : 1][handle];
	if ((hdr & ACL_PB_MASK) != ACL_PB_CONT)
		*f = (struct smp_trace_fragment){ .first_seen = true, .started = at };
	if (!f->first_seen)
		return;
	uint8_t used = f->used;
	size_t take = sizeof(f->header) - used;
	if (take > len - 4)
		take = len - 4;
	memcpy(f->header + used, acl + 4, take);
	f->used += (uint8_t)take;
	bool was_dropped = f->dropped;
	f->dropped |= dropped;
	if (f->used == sizeof(f->header) && get_le16_bytes(f->header) != 0 &&
	    get_le16_bytes(f->header + 2) == L2CAP_LE_SMP && (used < sizeof(f->header) || (dropped && !was_dropped)))
		pdbt_log("hci: %u ms %s SMP handle=%u code=0x%02x dropped=%u first_ms=%u\n",
		    at, rx ? "RX" : "TX", handle, f->header[4], f->dropped, f->started);
}

static int
ioreturn_errno(IOReturn r)
{
	switch (r) {
	case kIOReturnSuccess:
		return 0;
	case kIOReturnOffline:
	case kIOReturnNotAttached:
	case kIOReturnNoDevice:
		return -ENXIO;
	case kIOReturnExclusiveAccess:
		return -EBUSY;
	case kIOReturnNotPrivileged:
		return -EPERM;
	case kIOReturnTimeout:
		return -ETIMEDOUT;
	case kIOReturnNoMemory:
		return -ENOMEM;
	case kIOReturnBadArgument:
		return -EINVAL;
	default:
		return -EIO;
	}
}

static void
close_controller(void)
{
	if (hci_port != MACH_PORT_NULL) {
		mach_port_mod_refs(mach_task_self(), hci_port, MACH_PORT_RIGHT_RECEIVE, -1);
		hci_port = MACH_PORT_NULL;
	}
	if (hci_queue != NULL) {
		IOConnectUnmapMemory64(hci_connect, 0, mach_task_self(), (mach_vm_address_t)(uintptr_t)hci_queue);
		hci_queue = NULL;
	}
	if (hci_connect != IO_OBJECT_NULL) {
		IOServiceClose(hci_connect);
		hci_connect = IO_OBJECT_NULL;
	}
	if (hci_service != IO_OBJECT_NULL) {
		IOObjectRelease(hci_service);
		hci_service = IO_OBJECT_NULL;
	}
}

// the first controller there is: its user client, the input queue mapped, the port to wake us
int
hci_dev_open(struct pdbt_info *info)
{
	mach_vm_address_t addr = 0;
	mach_vm_size_t size = 0;
	size_t ilen = sizeof(*info);
	IOReturn r;

	hci_service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(kPDBluetoothHCIClass));
	if (hci_service == IO_OBJECT_NULL)
		return -ENOENT;
	r = IOServiceOpen(hci_service, mach_task_self(), 0, &hci_connect);
	if (r != kIOReturnSuccess)
		goto fail;
	r = IOConnectMapMemory64(hci_connect, 0, mach_task_self(), &addr, &size, kIOMapAnywhere);
	if (r != kIOReturnSuccess)
		goto fail;
	hci_queue = (IODataQueueMemory *)(uintptr_t)addr;
	hci_port = IODataQueueAllocateNotificationPort();
	if (hci_port == MACH_PORT_NULL) {
		r = kIOReturnNoMemory;
		goto fail;
	}
	r = IOConnectSetNotificationPort(hci_connect, 0, hci_port, 0);
	if (r != kIOReturnSuccess)
		goto fail;
	memset(info, 0, sizeof(*info));
	r = IOConnectCallStructMethod(hci_connect, kPDBTMethodInfo, NULL, 0, info, &ilen);
	if (r != kIOReturnSuccess)
		goto fail;
	return 0;
fail:
	close_controller();
	return ioreturn_errno(r);
}

// ---- raw use before the host runs: vendor setup and firmware loading ----

int
hci_raw_send(uint8_t type, const void *pkt, size_t len)
{
	uint32_t method = type == PDBT_H4_CMD ? kPDBTMethodSendCommand : kPDBTMethodSendACL;
	bool trace = pd_npl_trace && type == PDBT_H4_CMD && len >= 3;

	if ((type != PDBT_H4_CMD && type != PDBT_H4_ACL) || len >= PDBT_MAX_PACKET)
		return -EINVAL;
	pthread_mutex_lock(&tx_lock);
	ble_npl_time_t at = trace ? ble_npl_time_get() : 0;
	IOReturn r = IOConnectCallStructMethod(hci_connect, method, pkt, len, NULL, NULL);
	pthread_mutex_unlock(&tx_lock);
	int rc = ioreturn_errno(r);
	if (trace)
		trace_command(pkt, len, at, rc);
	return rc;
}

// waits until the queue has an entry; timeout_ms < 0: for good
static int
wait_input(int timeout_ms)
{
	struct timespec end;
	struct {
		mach_msg_header_t h;
		mach_msg_trailer_t t;
	} msg;

	clock_gettime(CLOCK_MONOTONIC, &end);
	if (timeout_ms > 0) {
		end.tv_sec += timeout_ms / 1000;
		end.tv_nsec += (long)(timeout_ms % 1000) * 1000000;
		if (end.tv_nsec >= 1000000000) {
			end.tv_sec++;
			end.tv_nsec -= 1000000000;
		}
	}
	while (!IODataQueueDataAvailable(hci_queue)) {
		mach_msg_option_t opt = MACH_RCV_MSG;
		mach_msg_timeout_t wait = MACH_MSG_TIMEOUT_NONE;

		if (timeout_ms >= 0) {
			struct timespec now;
			clock_gettime(CLOCK_MONOTONIC, &now);
			long long left = (long long)(end.tv_sec - now.tv_sec) * 1000 + (end.tv_nsec - now.tv_nsec) / 1000000;
			if (left <= 0)
				return -ETIMEDOUT;
			opt |= MACH_RCV_TIMEOUT;
			wait = (mach_msg_timeout_t)left;
		}
		kern_return_t kr = mach_msg(&msg.h, opt, 0, sizeof(msg), hci_port, wait, MACH_PORT_NULL);
		if (kr == MACH_RCV_TIMED_OUT)
			return -ETIMEDOUT;
		if (kr != KERN_SUCCESS && kr != MACH_RCV_TOO_LARGE && kr != MACH_RCV_INTERRUPTED)
			return -EIO;
	}
	return 0;
}

// the next packet, its H4 indicator first: its length, -ENXIO once the controller is gone, or
// -EOVERFLOW once the kernel lost packets for want of room
static int
next_packet(uint8_t *b, size_t cap, int timeout_ms)
{
	int r = wait_input(timeout_ms);
	uint32_t n = (uint32_t)cap;

	if (r != 0)
		return r;
	if (IODataQueueDequeue(hci_queue, b, &n) != kIOReturnSuccess || n == 0)
		return -EIO;
	if (b[0] == PDBT_H4_GONE)
		return -ENXIO;
	if (b[0] == PDBT_H4_OVERFLOW)
		return -EOVERFLOW;
	return (int)n;
}

int
hci_raw_recv(uint8_t *type, uint8_t *pkt, size_t cap, int timeout_ms)
{
	uint8_t b[PDBT_MAX_PACKET];
	int n = next_packet(b, sizeof(b), timeout_ms);

	if (n < 0)
		return n;
	*type = b[0];
	if (pd_npl_trace && *type == PDBT_H4_EVT && n >= 3)
		trace_event(b + 1, (size_t)n - 1, ble_npl_time_get());
	n--;
	if ((size_t)n > cap)
		n = (int)cap;
	memcpy(pkt, b + 1, (size_t)n);
	return n;
}

// a command and its Command Complete (or Command Status) event; the return parameters go to rsp
int
hci_raw_cmd(uint16_t opcode, const void *params, uint8_t plen, uint8_t *rsp, size_t rspcap, int timeout_ms)
{
	uint8_t c[3 + 255];

	c[0] = opcode & 0xff;
	c[1] = opcode >> 8;
	c[2] = plen;
	if (plen != 0)
		memcpy(c + 3, params, plen);
	int r = hci_raw_send(PDBT_H4_CMD, c, 3 + (size_t)plen);
	if (r != 0)
		return r;
	for (int i = 0; i < 64; i++) {
		uint8_t type, e[PDBT_MAX_PACKET];
		int n = hci_raw_recv(&type, e, sizeof(e), timeout_ms);
		if (n < 0)
			return n;
		if (type != PDBT_H4_EVT || n < 2)
			continue;
		if (e[0] == BLE_HCI_EVCODE_COMMAND_COMPLETE && n >= 5 && (e[3] | e[4] << 8) == opcode) {
			size_t m = (size_t)n - 5 < rspcap ? (size_t)n - 5 : rspcap;
			if (rsp != NULL)
				memcpy(rsp, e + 5, m);
			return (int)m;
		}
		if (e[0] == BLE_HCI_EVCODE_COMMAND_STATUS && n >= 6 && (e[4] | e[5] << 8) == opcode)
			return e[2] == 0 ? 0 : -EIO;
		// a vendor event the caller may be waiting for comes back through the hook
		if (hci_raw_event_hook != NULL)
			hci_raw_event_hook(e, n);
	}
	return -ETIMEDOUT;
}

void (*hci_raw_event_hook)(const uint8_t *evt, int len);

// ---- the host's transport ----

static void
gone(const char *why)
{
	pdbt_log("hci: controller gone (%s)\n", why);
	if (hci_lost != NULL)
		hci_lost();
}

// the controller's termination, also when its last queue entry found no room
static void
interest(void *refcon, io_service_t service, natural_t type, void *arg)
{
	(void)refcon;
	(void)service;
	(void)arg;
	if (type == kIOMessageServiceIsTerminated)
		gone("terminated");
}

// for a controller the host cannot use: drops what it still sends, returns once its queue says it went. Its
// termination ends the daemon through hci_dev_watch too, when that mark found no room.
void
hci_dev_wait_gone(void)
{
	uint8_t type, b[PDBT_MAX_PACKET];

	for (;;) {
		int n = hci_raw_recv(&type, b, sizeof(b), -1);
		if (n == -ENXIO || n == -EIO)
			return;
	}
}

// The host frees a buffer when it has handled what it carries; meanwhile the kernel queue holds
// what comes in, and if that fills, its overflow mark starts us over. A host that frees none for
// seconds is stuck: false, and we start over as after an overflow.
#define BUFFER_WAIT_MAX_MS 3000

static bool
buffer_wait(ble_npl_time_t since)
{
	struct timespec ts = { 0, 1000000 };

	if (ble_npl_time_ticks_to_ms32(ble_npl_time_get() - since) > BUFFER_WAIT_MAX_MS)
		return false;
	nanosleep(&ts, NULL);
	return true;
}

static void *
buffers_stuck(void)
{
	pdbt_log("hci: the host frees no buffer, starting over\n");
	if (hci_lost != NULL)
		hci_lost();
	return NULL;
}

enum { ACL_OTHER, ACL_NEEDS_PAIRING, ACL_DROPPED };

static bool
smp_start(const uint8_t *acl, size_t len, uint16_t hdr)
{
	// The first ACL fragment contains the L2CAP header after the four-byte HCI header.
	return (hdr & ACL_PB_MASK) != ACL_PB_CONT && len >= 8 && (acl[6] | acl[7] << 8) == L2CAP_LE_SMP;
}

static bool
drop_smp(const uint8_t *acl, size_t len, uint8_t *fragments)
{
	uint16_t hdr = acl[0] | acl[1] << 8;
	uint16_t conn = hdr & ACL_HANDLE_MASK;

	// An incomplete L2CAP header can hide the SMP CID until a continuation.
	if ((hdr & ACL_PB_MASK) != ACL_PB_CONT)
		fragments[conn] = len < 8 || smp_start(acl, len, hdr) ? ACL_NEEDS_PAIRING : ACL_OTHER;
	if (fragments[conn] == ACL_NEEDS_PAIRING && !gap_pairing_allowed(conn))
		fragments[conn] = ACL_DROPPED;
	return fragments[conn] == ACL_DROPPED;
}

static void *
rx_thread(void *arg)
{
	uint8_t b[PDBT_MAX_PACKET];
	uint8_t fragments[ACL_HANDLE_MASK + 1] = { 0 };
	(void)arg;

	for (;;) {
		int n = next_packet(b, sizeof(b), -1);
		if (n == -EOVERFLOW) {
			// the host missed a packet and is out of step with the controller
			pdbt_log("hci: packets lost in the kernel queue, starting over\n");
			if (hci_lost != NULL)
				hci_lost();
			return NULL;
		}
		if (n < 0) {
			gone(n == -ENXIO ? "removed" : strerror(-n));
			return NULL;
		}
		ble_npl_time_t at = pd_npl_trace ? ble_npl_time_get() : 0;
		if (b[0] == PDBT_H4_EVT && n >= 3) {
			size_t len = (size_t)n - 1;
			if (len > MYNEWT_VAL(BLE_TRANSPORT_EVT_SIZE)) {
				if (pd_npl_trace)
					trace_event(b + 1, len, at);
				continue;
			}
			bool adv = n >= 4 && b[1] == BLE_HCI_EVCODE_LE_META && (b[3] == BLE_HCI_LE_SUBEV_ADV_RPT ||
			    b[3] == BLE_HCI_LE_SUBEV_EXT_ADV_RPT);
			// an advertising report can go, a scan brings it again; any other event waits
			uint8_t *evt;
			ble_npl_time_t since = ble_npl_time_get();
			while ((evt = ble_transport_alloc_evt(adv)) == NULL && !adv)
				if (!buffer_wait(since))
					return buffers_stuck();
			if (evt != NULL) {
				memcpy(evt, b + 1, len);
				int sr;
				OS_ENTER_CRITICAL(sr);
				int rc = ble_transport_to_hs_evt(evt);
				OS_EXIT_CRITICAL(sr);
				if (rc != 0)
					ble_transport_free(evt);
			}
			// Post command acknowledgements to NimBLE before doing any trace I/O.
			if (pd_npl_trace)
				trace_event(b + 1, len, at);
		} else if (b[0] == PDBT_H4_ACL && n >= 5) {
			// Restoring a bond needs HCI encryption only. SMP (including a peer's Security Request)
			// is allowed only on the connection opened by btutil pair.
			bool dropped = drop_smp(b + 1, (size_t)n - 1, fragments);
			if (pd_npl_trace)
				trace_smp(b + 1, (size_t)n - 1, true, dropped, at);
			if (dropped)
				continue;
			// a packet (PDBT_MAX_PACKET at most) takes fewer blocks than the pool has, so waiting gets them
			struct os_mbuf *om;
			ble_npl_time_t since = ble_npl_time_get();
			for (;;) {
				om = ble_transport_alloc_acl_from_ll();
				if (om != NULL && os_mbuf_append(om, b + 1, (uint16_t)(n - 1)) == 0)
					break;
				if (om != NULL)
					os_mbuf_free_chain(om);
				if (!buffer_wait(since))
					return buffers_stuck();
			}
			int sr;
			OS_ENTER_CRITICAL(sr);
			ble_transport_to_hs_acl(om);
			OS_EXIT_CRITICAL(sr);
		}
	}
}

// lost: called once the controller is terminated, from the vendor setup on. -ENODEV: it is terminated already
// (a terminated service takes no interest), -EIO: it cannot be watched
int
hci_dev_watch(void (*lost)(void))
{
	dispatch_queue_t q;
	uint64_t id;
	io_service_t s;

	hci_lost = lost;
	hci_notify = IONotificationPortCreate(kIOMainPortDefault);
	q = dispatch_queue_create("org.puredarwin.pdbluetoothd.hci", DISPATCH_QUEUE_SERIAL);
	if (hci_notify == NULL || q == NULL)
		return -EIO;
	IONotificationPortSetDispatchQueue(hci_notify, q);
	if (IOServiceAddInterestNotification(hci_notify, hci_service, kIOGeneralInterest, interest, NULL,
	    &hci_interest) == kIOReturnSuccess)
		return 0;
	// matching finds registered services only: a controller it no longer finds is gone
	if (IORegistryEntryGetRegistryEntryID(hci_service, &id) != KERN_SUCCESS)
		return -ENODEV;
	s = IOServiceGetMatchingService(kIOMainPortDefault, IORegistryEntryIDMatching(id));
	if (s == IO_OBJECT_NULL)
		return -ENODEV;
	IOObjectRelease(s);
	return -EIO;
}

int
hci_dev_start(void)
{
	pthread_t t;

	// what came in before the host runs (the vendor setup's events) is not the host's; the controller
	// gone meanwhile is, the rx thread finds it first
	IODataQueueEntry *e;
	while ((e = IODataQueuePeek(hci_queue)) != NULL &&
	    !(e->size >= 1 && (e->data[0] == PDBT_H4_GONE || e->data[0] == PDBT_H4_OVERFLOW)))
		IODataQueueDequeue(hci_queue, NULL, NULL);
	if (pthread_create(&t, NULL, rx_thread, NULL) != 0)
		return -1;
	pthread_detach(t);
	return 0;
}

void
ble_transport_ll_init(void)
{
}

int
ble_transport_to_ll_cmd_impl(void *buf)
{
	struct ble_hci_cmd *cmd = buf;
	uint16_t opcode = le16toh(cmd->opcode);
	int r = hci_raw_send(PDBT_H4_CMD, cmd, sizeof(*cmd) + cmd->length);

	ble_transport_free(buf);
	if (r != 0)
		pdbt_log("hci: command %04x not sent (%s)\n", opcode, strerror(-r));
	return r == 0 ? 0 : BLE_ERR_HW_FAIL;
}

int
ble_transport_to_ll_acl_impl(struct os_mbuf *om)
{
	uint8_t b[PDBT_MAX_PACKET];
	uint16_t len = OS_MBUF_PKTLEN(om);
	int r = -EINVAL;

	if (len >= 4 && len <= sizeof(b) && os_mbuf_copydata(om, 0, len, b) == 0) {
		uint16_t hdr = b[0] | b[1] << 8;
		// A queued Security Request can reach the host after the user pairing has finished.
		bool dropped = smp_start(b, len, hdr) && !gap_pairing_allowed(hdr & ACL_HANDLE_MASK);
		ble_npl_time_t at = pd_npl_trace ? ble_npl_time_get() : 0;
		if (!dropped)
			r = hci_raw_send(PDBT_H4_ACL, b, len);
		if (pd_npl_trace)
			trace_smp(b, len, false, dropped, at);
		if (dropped) {
			os_mbuf_free_chain(om);
			return BLE_HS_EAUTHEN;
		}
	}
	os_mbuf_free_chain(om);
	if (r != 0)
		pdbt_log("hci: ACL data not sent (%s)\n", strerror(-r));
	return r == 0 ? 0 : BLE_ERR_HW_FAIL;
}

int
ble_transport_to_ll_iso_impl(struct os_mbuf *om)
{
	os_mbuf_free_chain(om);
	return BLE_ERR_UNSUPPORTED;
}
