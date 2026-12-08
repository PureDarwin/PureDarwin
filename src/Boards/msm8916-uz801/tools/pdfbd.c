// SPDX-License-Identifier: MIT
// pdfbd: streams PDVirtualFramebuffer to /dev/pdfb, so whatever draws there (neuswc) shows in pdfbview
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

#include <IOKit/IOKitLib.h>
#include <mach/mach.h>

#include "pdfb_proto.h"
#include "pdfb_tx.h"

// the streamer user client of PDVirtualFramebuffer
#define kStreamerType	'pdvs'
enum { kStreamerGetInfo = 0, kStreamerWait = 1, kStreamerInput = 2 };
#define kBuffers	3

static int fd = -1;
static struct pdfb_tx tx;
static volatile uint32_t acked;
static uint32_t sent;
static io_connect_t conn;

// x11 keysym to usb hid usage, the keys a terminal and a desktop need
static uint8_t
keysym_usage(uint32_t ks)
{
	static const struct { uint32_t ks; uint8_t usage; } map[] = {
		{ 0xff0d, 0x28 }, { 0xff1b, 0x29 }, { 0xff08, 0x2a }, { 0xff09, 0x2b }, { 0x20, 0x2c },
		{ 0x2d, 0x2d }, { 0x3d, 0x2e }, { 0x5b, 0x2f }, { 0x5d, 0x30 }, { 0x5c, 0x31 },
		{ 0x3b, 0x33 }, { 0x27, 0x34 }, { 0x60, 0x35 }, { 0x2c, 0x36 }, { 0x2e, 0x37 },
		{ 0x2f, 0x38 }, { 0xffe5, 0x39 }, { 0xff63, 0x49 }, { 0xff50, 0x4a }, { 0xff55, 0x4b },
		{ 0xffff, 0x4c }, { 0xff57, 0x4d }, { 0xff56, 0x4e }, { 0xff53, 0x4f }, { 0xff51, 0x50 },
		{ 0xff54, 0x51 }, { 0xff52, 0x52 }, { 0xffe3, 0xe0 }, { 0xffe1, 0xe1 }, { 0xffe9, 0xe2 },
		{ 0xffeb, 0xe3 }, { 0xffe4, 0xe4 }, { 0xffe2, 0xe5 }, { 0xffea, 0xe6 }, { 0xffec, 0xe7 },
		{ 0xfe03, 0xe6 },
	};

	if (ks >= 'a' && ks <= 'z')
		return (uint8_t)(0x04 + ks - 'a');
	if (ks >= '1' && ks <= '9')
		return (uint8_t)(0x1e + ks - '1');
	if (ks == '0')
		return 0x27;
	if (ks >= 0xffbe && ks <= 0xffc9)
		return (uint8_t)(0x3a + ks - 0xffbe);
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (map[i].ks == ks)
			return map[i].usage;
	return 0;
}

static void
push(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e)
{
	uint64_t in[5] = { a, b, c, d, e };

	IOConnectCallScalarMethod(conn, kStreamerInput, in, 5, NULL, NULL);
}

// the compositor takes relative motion: the viewer's absolute pointer goes as steps, and the
// first one pins it to the corner so both agree from then on
static void
pointer(int x, int y, uint32_t xmask)
{
	static int px = -1, py = -1;
	static uint32_t last;
	// x11 has middle second and right third, hid the other way round
	uint8_t buttons = (xmask & 1) | (xmask & 2 ? 4 : 0) | (xmask & 4 ? 2 : 0);

	if (px < 0) {
		// 12 full steps cover the 640x480 screen with room, more only fill the event queue
		for (int i = 0; i < 12; i++)
			push(2, buttons, (uint64_t)(int64_t)-127, (uint64_t)(int64_t)-127, 0);
		px = py = 0;
	}
	int dx = x - px, dy = y - py;
	do {
		int sx = dx > 127 ? 127 : dx < -127 ? -127 : dx;
		int sy = dy > 127 ? 127 : dy < -127 ? -127 : dy;
		push(2, buttons, (uint64_t)(int64_t)sx, (uint64_t)(int64_t)sy, 0);
		dx -= sx;
		dy -= sy;
	} while (dx || dy);
	px = x;
	py = y;
	// the wheel comes as buttons 4 and 5 going down
	uint32_t pressed = xmask & ~last;
	if (pressed & 8)
		push(2, buttons, 0, 0, 1);
	if (pressed & 16)
		push(2, buttons, 0, 0, (uint64_t)(int64_t)-1);
	last = xmask;
}

// acks pace the stream, a viewer's hello asks for a whole frame
static void *
read_host(void *arg)
{
	static unsigned char buf[4096];

	// blocking reads on a thread of their own: a key goes in as it arrives, not at the next frame
	for (;;) {
		ssize_t n = read(fd, buf, sizeof(buf));
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return NULL;
		for (ssize_t off = 0; off + (ssize_t)sizeof(struct pdfb_header) <= n;) {
			struct pdfb_header h;
			memcpy(&h, buf + off, sizeof(h));
			if (h.magic != PDFB_MAGIC)
				break;
			if (h.type == PDFB_ACK)
				acked = h.seq;
			if (h.type == PDFB_HELLO)
				pdfb_tx_refresh(&tx);
			if (h.type == PDFB_INPUT && h.length >= sizeof(struct pdfb_input)) {
				struct pdfb_input in;
				memcpy(&in, buf + off + sizeof(h), sizeof(in));
				uint8_t usage = in.kind == PDFB_KEY ? keysym_usage(in.code) : 0;
				if (usage)
					push(1, usage, in.value != 0, 0, 0);
				if (in.kind == PDFB_POINTER)
					pointer(in.x, in.y, in.value);
			}
			off += sizeof(h) + h.length;
		}
	}
}

int
main(int argc, char **argv)
{
	uint32_t format = PDFB_XRGB8888;
	mach_vm_address_t map[kBuffers] = { 0 };
	mach_vm_size_t len[kBuffers];

	setvbuf(stdout, NULL, _IOLBF, 0);
	for (int i = 1; i < argc; i++)
		if (strcmp(argv[i], "-f") == 0 && i + 1 < argc)
			format = strcmp(argv[++i], "565") == 0 ? PDFB_RGB565 : PDFB_XRGB8888;

	// the framebuffer comes up with the kernel, the gadget's node with usb: wait for both
	io_service_t service = IO_OBJECT_NULL;
	for (int tries = 0; service == IO_OBJECT_NULL && tries < 60; tries++) {
		service = IOServiceGetMatchingService(kIOMasterPortDefault,
		    IOServiceMatching("PDVirtualFramebuffer"));
		if (service == IO_OBJECT_NULL)
			sleep(1);
	}
	if (service == IO_OBJECT_NULL || IOServiceOpen(service, mach_task_self(), kStreamerType, &conn) != KERN_SUCCESS) {
		fprintf(stderr, "pdfbd: no PDVirtualFramebuffer (boot with pdvfb=WWWWHHHH)\n");
		return 1;
	}
	for (int i = 0; i < kBuffers; i++) {
		if (IOConnectMapMemory64(conn, i, mach_task_self(), &map[i], &len[i], kIOMapAnywhere) != KERN_SUCCESS) {
			fprintf(stderr, "pdfbd: cannot map buffer %d\n", i);
			return 1;
		}
	}
	while ((fd = open("/dev/pdfb", O_RDWR)) < 0)
		sleep(1);

	uint64_t info[5];
	uint32_t w = 0, h = 0, pitch = 0;
	uint64_t seq = 0;
	int started = 0;
	for (uint32_t frame = 1;; frame++) {
		uint32_t count = 5;
		if (IOConnectCallScalarMethod(conn, kStreamerGetInfo, NULL, 0, info, &count) != KERN_SUCCESS) {
			fprintf(stderr, "pdfbd: framebuffer gone\n");
			return 1;
		}
		// a mode change: the stream restarts at the new size
		if (!started || info[0] != w || info[1] != h) {
			if (started)
				pdfb_tx_stop(&tx);
			w = (uint32_t)info[0];
			h = (uint32_t)info[1];
			pitch = (uint32_t)info[2];
			if (pdfb_tx_start(&tx, fd, w, h, format) != 0) {
				perror("pdfbd: start");
				return 1;
			}
			// the reader can ask the sender for whole frames only once there is one
			if (!started) {
				pthread_t reader;
				pthread_create(&reader, NULL, read_host, NULL);
			}
			started = 1;
			printf("pdfbd: streaming %ux%u\n", w, h);
		}
		// a flip, or a quarter second for a client drawing into the aperture without one
		uint64_t in[2] = { seq, 250 }, out[2];
		uint32_t n = 2;
		if (IOConnectCallScalarMethod(conn, kStreamerWait, in, 2, out, &n) != KERN_SUCCESS)
			return 1;
		seq = out[0];
		uint32_t front = (uint32_t)out[1] < kBuffers ? (uint32_t)out[1] : 2;

		for (int waited = 0; sent > acked + 2 && waited < 100; waited++)
			usleep(1000);
		unsigned char *dst = pdfb_tx_frame(&tx);
		if (dst == NULL) {
			perror("pdfbd: write");
			return 1;
		}
		const unsigned char *src = (const unsigned char *)(uintptr_t)map[front];
		for (uint32_t y = 0; y < h; y++) {
			const uint32_t *s = (const uint32_t *)(src + (size_t)y * pitch);
			if (format == PDFB_RGB565) {
				uint16_t *d = (uint16_t *)(dst + (size_t)y * w * 2);
				for (uint32_t x = 0; x < w; x++) {
					uint32_t v = s[x];
					d[x] = (uint16_t)(((v >> 8) & 0xf800) | ((v >> 5) & 0x07e0) | ((v >> 3) & 0x001f));
				}
			} else {
				memcpy(dst + (size_t)y * w * 4, s, (size_t)w * 4);
			}
		}
		pdfb_tx_submit(&tx, frame);
		sent = frame;
	}
}
