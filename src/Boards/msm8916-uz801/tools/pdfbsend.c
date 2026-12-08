// SPDX-License-Identifier: MIT
// pdfbsend: board side of pdfb, streams a test pattern or a raw xrgb8888 file to /dev/pdfb
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>

#include "pdfb_proto.h"
#include "pdfb_tx.h"

static int fd;
static uint32_t W = 640, H = 480;
static uint32_t *fb;
static int ptr_x = -1, ptr_y = -1;
static uint32_t acked, sent;
static uint32_t format = PDFB_XRGB8888;
static struct pdfb_tx tx;

// fb in xrgb8888, converted into the sender's buffer in the stream's format
static void
fill(unsigned char *out)
{
	if (format == PDFB_RGB565) {
		uint16_t *t16 = (uint16_t *)out;
		for (size_t i = 0; i < (size_t)W * H; i++) {
			uint32_t v = fb[i];
			t16[i] = (uint16_t)(((v >> 8) & 0xf800) | ((v >> 5) & 0x07e0) | ((v >> 3) & 0x001f));
		}
	} else {
		memcpy(out, fb, (size_t)W * H * 4);
	}
}

// input events and acks from the host, without blocking
static void
read_host(void)
{
	static unsigned char buf[4096];
	fd_set rs;
	struct timeval tv = { 0, 0 };

	FD_ZERO(&rs);
	FD_SET(fd, &rs);
	while (select(fd + 1, &rs, NULL, NULL, &tv) > 0) {
		ssize_t n = read(fd, buf, sizeof(buf));
		if (n <= 0)
			return;
		for (ssize_t off = 0; off + (ssize_t)sizeof(struct pdfb_header) <= n;) {
			struct pdfb_header h;
			memcpy(&h, buf + off, sizeof(h));
			if (h.magic != PDFB_MAGIC)
				break;
			if (h.type == PDFB_ACK)
				acked = h.seq;
			if (h.type == PDFB_HELLO) {
				printf("pdfbsend: viewer connected\n");
				pdfb_tx_refresh(&tx);
			}
			if (h.type == PDFB_INPUT && h.length >= sizeof(struct pdfb_input)) {
				struct pdfb_input in;
				memcpy(&in, buf + off + sizeof(h), sizeof(in));
				if (in.kind == PDFB_POINTER) {
					ptr_x = in.x;
					ptr_y = in.y;
				} else {
					printf("pdfbsend: key 0x%x %s\n", in.code, in.value ? "down" : "up");
				}
			}
			off += sizeof(h) + h.length;
		}
		FD_SET(fd, &rs);
	}
}

static void
pattern(uint32_t t)
{
	for (uint32_t y = 0; y < H; y++)
		for (uint32_t x = 0; x < W; x++)
			fb[y * W + x] = ((x + t) & 0xff) << 16 | ((y + t / 2) & 0xff) << 8 | ((x ^ y) & 0xff);
}

static void
box(int bx, int by, int s, uint32_t c)
{
	for (int y = by; y < by + s; y++)
		for (int x = bx; x < bx + s; x++)
			if (x >= 0 && y >= 0 && (uint32_t)x < W && (uint32_t)y < H)
				fb[y * W + x] = c;
}

int
main(int argc, char **argv)
{
	const char *raw = NULL;
	int frames = -1;

	// line by line even into a pipe or a file
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
			sscanf(argv[++i], "%ux%u", &W, &H);
		else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc)
			format = strcmp(argv[++i], "565") == 0 ? PDFB_RGB565 : PDFB_XRGB8888;
		else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc)
			frames = atoi(argv[++i]);
		else
			raw = argv[i];
	}
	fd = open("/dev/pdfb", O_RDWR);
	if (fd < 0) {
		perror("/dev/pdfb");
		return 1;
	}
	fb = calloc((size_t)W * H, 4);
	if (pdfb_tx_start(&tx, fd, W, H, format) != 0) {
		perror("pdfbsend: start");
		return 1;
	}
	if (raw != NULL) {
		FILE *f = fopen(raw, "rb");
		if (f == NULL || fread(fb, 4, (size_t)W * H, f) != (size_t)W * H) {
			fprintf(stderr, "pdfbsend: %s is not a %ux%u xrgb8888 file\n", raw, W, H);
			return 1;
		}
		fclose(f);
	}

	struct timeval t0, t1;
	uint64_t b0 = 0;
	gettimeofday(&t0, NULL);
	for (uint32_t seq = 1; frames < 0 || (int)seq <= frames; seq++) {
		read_host();
		// at most two frames ahead of the viewer, but a lost ack only costs 100 ms, never the stream
		for (int waited = 0; sent > acked + 2 && waited < 100; waited++) {
			usleep(1000);
			read_host();
		}
		if (raw == NULL)
			pattern(seq * 3);
		// full frames for now: the pattern changes everywhere, rects are there for damage later
		if (raw == NULL)
			box((int)(seq * 4 % W), (int)(H / 2 - 20), 40, 0xffffff);
		if (ptr_x >= 0)
			box(ptr_x - 4, ptr_y - 4, 9, 0xff0000);
		unsigned char *out = pdfb_tx_frame(&tx);
		if (out == NULL) {
			perror("pdfbsend: write");
			return 1;
		}
		fill(out);
		pdfb_tx_submit(&tx, seq);
		sent = seq;
		if (seq % 30 == 0) {
			gettimeofday(&t1, NULL);
			double s = (t1.tv_sec - t0.tv_sec) + (t1.tv_usec - t0.tv_usec) / 1e6;
			uint64_t b1 = pdfb_tx_bytes(&tx);
			printf("pdfbsend: %.1f fps, %.1f MB/s\n", 30 / s, (b1 - b0) / s / 1e6);
			t0 = t1;
			b0 = b1;
		}
	}
	pdfb_tx_drain(&tx);
	return 0;
}
