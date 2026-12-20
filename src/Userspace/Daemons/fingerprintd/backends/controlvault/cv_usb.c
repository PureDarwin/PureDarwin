// cv_usb.c - frames to and from PDControlVault through its user client
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "cv_usb.h"
#include "PDControlVaultShared.h"

#include <IOKit/IOKitLib.h>
#include <IOKit/IODataQueueClient.h>
#include <mach/mach.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

static io_connect_t conn = IO_OBJECT_NULL;
static IODataQueueMemory *queue;
static mach_vm_address_t queue_addr;
static mach_vm_size_t queue_size;
static mach_port_t port = MACH_PORT_NULL;
static int lost;
static uint8_t entry[sizeof(struct pdcv_entry) + PDCV_MAX_FRAME];

static int
usb_send(void *ctx, const uint8_t *f, size_t n)
{
	(void)ctx;
	if (lost || n > PDCV_MAX_FRAME)
		return -1;
	return IOConnectCallStructMethod(conn, kPDCVMethodSend, f, n, NULL, NULL) == kIOReturnSuccess ? 0 : -1;
}

static int
take(uint8_t *buf, size_t cap, size_t *n)
{
	uint32_t size = sizeof(entry);
	struct pdcv_entry h;

	if (IODataQueueDequeue(queue, entry, &size) != kIOReturnSuccess || size < sizeof(h))
		return CVT_ERROR;
	memcpy(&h, entry, sizeof(h));
	if (h.len != size - sizeof(h) || h.len > cap)
		return CVT_ERROR;
	memcpy(buf, entry + sizeof(h), h.len);
	*n = h.len;
	switch (h.kind) {
	case PDCV_ENTRY_FRAME:
		return CVT_FRAME;
	case PDCV_ENTRY_EVENT:
		return CVT_EVENT;
	case PDCV_ENTRY_DROPPED:
		return CVT_DROPPED;
	case PDCV_ENTRY_GONE:
		lost = 1;
		return CVT_GONE;
	case PDCV_ENTRY_OVERFLOW:
		lost = 1;
		return CVT_OVERFLOW;
	}
	return CVT_ERROR;
}

static int
usb_recv(void *ctx, int ms, uint8_t *buf, size_t cap, size_t *n)
{
	struct {
		mach_msg_header_t h;
		mach_msg_trailer_t t;
	} msg;

	(void)ctx;
	*n = 0;
	if (lost)
		return CVT_GONE;
	if (IODataQueueDataAvailable(queue))
		return take(buf, cap, n);
	memset(&msg, 0, sizeof(msg));
	kern_return_t kr = mach_msg(&msg.h, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(msg), port,
	    (mach_msg_timeout_t)(ms < 0 ? 0 : ms), MACH_PORT_NULL);
	if (kr == MACH_RCV_TIMED_OUT && !IODataQueueDataAvailable(queue))
		return CVT_TIMEOUT;
	if (kr != MACH_MSG_SUCCESS && kr != MACH_RCV_TIMED_OUT && kr != MACH_RCV_TOO_LARGE)
		return CVT_ERROR;
	if (!IODataQueueDataAvailable(queue))
		return CVT_TIMEOUT;
	return take(buf, cap, n);
}

static int64_t
usb_now(void *ctx)
{
	struct timespec ts;

	(void)ctx;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void
usb_sleep(void *ctx, int ms)
{
	(void)ctx;
	usleep((useconds_t)ms * 1000);
}

static void
usb_log(void *ctx, const char *fmt, ...)
{
	va_list ap;

	(void)ctx;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

int
cv_usb_open(uint32_t service, struct cv_transport *t)
{
	kern_return_t kr;

	if (service == IO_OBJECT_NULL)
		return -1;
	kr = IOServiceOpen(service, mach_task_self(), 0, &conn);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "cv: the device would not open: 0x%x\n", kr);
		return -1;
	}
	if (IOConnectMapMemory64(conn, 0, mach_task_self(), &queue_addr, &queue_size, kIOMapAnywhere) != KERN_SUCCESS) {
		cv_usb_close();
		return -1;
	}
	queue = (IODataQueueMemory *)(uintptr_t)queue_addr;
	port = IODataQueueAllocateNotificationPort();
	if (port == MACH_PORT_NULL || IOConnectSetNotificationPort(conn, 0, port, 0) != KERN_SUCCESS) {
		cv_usb_close();
		return -1;
	}
	lost = 0;
	t->ctx = NULL;
	t->send = usb_send;
	t->recv = usb_recv;
	t->now_ms = usb_now;
	t->sleep_ms = usb_sleep;
	t->log = usb_log;
	return 0;
}

int
cv_usb_lost(void)
{
	return lost;
}

void
cv_usb_close(void)
{
	if (queue_addr)
		IOConnectUnmapMemory64(conn, 0, mach_task_self(), queue_addr);
	queue_addr = 0;
	queue = NULL;
	if (conn != IO_OBJECT_NULL)
		IOServiceClose(conn);
	conn = IO_OBJECT_NULL;
	if (port != MACH_PORT_NULL)
		mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_RECEIVE, -1);
	port = MACH_PORT_NULL;
}
