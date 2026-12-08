// SPDX-License-Identifier: MIT
// pdfb_tx: board side sender, a thread that sends frame n while the app draws n + 1, damage only
#ifndef PDFB_TX_H
#define PDFB_TX_H

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "pdfb_proto.h"

// rows compared and sent together, a changed band goes as one rect over its changed columns
#define PDFB_TX_BAND	16

struct pdfb_tx {
	int fd;
	uint32_t w, h, bpp, stride, format;
	unsigned char *buf[2];		// the app fills one while the other is sent
	unsigned char *shadow;		// what the viewer has, for damage
	unsigned char *stage;		// one frame's messages, written with a single write
	int filled[2];
	uint32_t seq[2];
	int next_fill, next_send;
	int full;			// next frame goes whole: the first, or a viewer that just came
	int error, quit;
	int writing;			// a packed frame is still going out
	uint64_t bytes;			// on the wire, for the app's stats
	pthread_mutex_t lock;
	pthread_cond_t cond;
	pthread_t thread;
};

static int
pdfb_tx_write(int fd, const void *p, size_t n)
{
	const unsigned char *b = p;

	while (n > 0) {
		ssize_t r = write(fd, b, n);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		b += r;
		n -= (size_t)r;
	}
	return 0;
}

static unsigned char *
pdfb_tx_put(unsigned char *p, uint16_t type, uint32_t seq, uint32_t length)
{
	struct pdfb_header h = { PDFB_MAGIC, PDFB_VERSION, type, seq, length };

	memcpy(p, &h, sizeof(h));
	return p + sizeof(h);
}

// the first and past-the-last changed pixel of a row known to differ, 8 bytes at a time
static void
pdfb_tx_span(const unsigned char *a, const unsigned char *b, uint32_t stride, uint32_t bpp,
    uint32_t *l, uint32_t *r)
{
	uint32_t lo = 0, hi = stride;
	uint64_t x, y;

	while (lo + 8 <= hi && (memcpy(&x, a + lo, 8), memcpy(&y, b + lo, 8), x == y))
		lo += 8;
	while (lo < hi && a[lo] == b[lo])
		lo++;
	while (hi >= lo + 8 && (memcpy(&x, a + hi - 8, 8), memcpy(&y, b + hi - 8, 8), x == y))
		hi -= 8;
	while (hi > lo && a[hi - 1] == b[hi - 1])
		hi--;
	*l = lo / bpp;
	*r = (hi + bpp - 1) / bpp;
}

// damage against the shadow, packed into stage, the shadow takes what goes out
static size_t
pdfb_tx_pack(struct pdfb_tx *tx, const unsigned char *src, uint32_t seq, int full)
{
	unsigned char *p = tx->stage;
	struct pdfb_frame_end fe = { 0, PDFB_SUM_INIT };

	// a whole frame carries its mode too, so a viewer that joins late can size itself
	if (full) {
		struct pdfb_mode m = { tx->w, tx->h, tx->format };
		p = pdfb_tx_put(p, PDFB_MODE, seq, sizeof(m));
		memcpy(p, &m, sizeof(m));
		p += sizeof(m);
	}
	for (uint32_t y0 = 0; y0 < tx->h; y0 += PDFB_TX_BAND) {
		uint32_t rows = tx->h - y0 < PDFB_TX_BAND ? tx->h - y0 : PDFB_TX_BAND;
		uint32_t x0 = 0, x1 = tx->w;

		if (!full) {
			x0 = tx->w;
			x1 = 0;
			for (uint32_t y = y0; y < y0 + rows; y++) {
				const unsigned char *a = src + (size_t)y * tx->stride;
				const unsigned char *b = tx->shadow + (size_t)y * tx->stride;
				uint32_t l, r;
				if (memcmp(a, b, tx->stride) == 0)
					continue;
				pdfb_tx_span(a, b, tx->stride, tx->bpp, &l, &r);
				x0 = l < x0 ? l : x0;
				x1 = r > x1 ? r : x1;
			}
			if (x0 >= x1)
				continue;
		}
		struct pdfb_rect rc = { x0, y0, x1 - x0, rows };
		uint32_t span = rc.w * tx->bpp;
		p = pdfb_tx_put(p, PDFB_RECT, seq, sizeof(rc) + span * rows);
		memcpy(p, &rc, sizeof(rc));
		p += sizeof(rc);
		fe.rects++;
		for (uint32_t y = y0; y < y0 + rows; y++) {
			size_t off = (size_t)y * tx->stride + x0 * tx->bpp;
			memcpy(p, src + off, span);
			fe.sum = pdfb_sum(fe.sum, p, span);
			memcpy(tx->shadow + off, src + off, span);
			p += span;
		}
	}
	p = pdfb_tx_put(p, PDFB_FRAME_END, seq, sizeof(fe));
	memcpy(p, &fe, sizeof(fe));
	p += sizeof(fe);
	return (size_t)(p - tx->stage);
}

static void *
pdfb_tx_main(void *arg)
{
	struct pdfb_tx *tx = arg;

	pthread_mutex_lock(&tx->lock);
	for (;;) {
		while (!tx->quit && !tx->filled[tx->next_send])
			pthread_cond_wait(&tx->cond, &tx->lock);
		if (tx->quit)
			break;
		int i = tx->next_send, full = tx->full;
		tx->full = 0;
		pthread_mutex_unlock(&tx->lock);
		size_t n = pdfb_tx_pack(tx, tx->buf[i], tx->seq[i], full);
		// packed: the app can have the buffer back before the bytes are on the wire
		pthread_mutex_lock(&tx->lock);
		tx->filled[i] = 0;
		tx->next_send = !i;
		tx->writing = 1;
		pthread_cond_broadcast(&tx->cond);
		pthread_mutex_unlock(&tx->lock);
		int r = pdfb_tx_write(tx->fd, tx->stage, n);
		pthread_mutex_lock(&tx->lock);
		tx->writing = 0;
		tx->bytes += n;
		pthread_cond_broadcast(&tx->cond);
		if (r != 0) {
			tx->error = errno ? errno : EIO;
			pthread_cond_broadcast(&tx->cond);
			break;
		}
	}
	pthread_mutex_unlock(&tx->lock);
	return NULL;
}

// hello goes out here, before the thread owns the writes, the mode comes with the first frame
static int
pdfb_tx_start(struct pdfb_tx *tx, int fd, uint32_t w, uint32_t h, uint32_t format)
{
	unsigned char msg[sizeof(struct pdfb_header)];

	memset(tx, 0, sizeof(*tx));
	tx->fd = fd;
	tx->w = w;
	tx->h = h;
	tx->bpp = pdfb_bpp(format);
	tx->stride = w * tx->bpp;
	tx->format = format;
	tx->full = 1;
	size_t frame = (size_t)tx->stride * h;
	size_t bands = (h + PDFB_TX_BAND - 1) / PDFB_TX_BAND;
	tx->buf[0] = malloc(frame);
	tx->buf[1] = malloc(frame);
	tx->shadow = calloc(1, frame);
	tx->stage = malloc(frame + (bands + 2) * 64);	// a header and a rect or a mode per band
	if (!tx->buf[0] || !tx->buf[1] || !tx->shadow || !tx->stage)
		return -1;
	pdfb_tx_put(msg, PDFB_HELLO, 0, 0);
	if (pdfb_tx_write(fd, msg, sizeof(msg)) != 0)
		return -1;
	pthread_mutex_init(&tx->lock, NULL);
	pthread_cond_init(&tx->cond, NULL);
	return pthread_create(&tx->thread, NULL, pdfb_tx_main, tx) == 0 ? 0 : -1;
}

// a buffer to draw frame n into, in the stream's format, rows top down with no padding
static unsigned char *
pdfb_tx_frame(struct pdfb_tx *tx)
{
	pthread_mutex_lock(&tx->lock);
	while (!tx->error && tx->filled[tx->next_fill])
		pthread_cond_wait(&tx->cond, &tx->lock);
	unsigned char *b = tx->error ? NULL : tx->buf[tx->next_fill];
	pthread_mutex_unlock(&tx->lock);
	return b;
}

static int
pdfb_tx_submit(struct pdfb_tx *tx, uint32_t seq)
{
	pthread_mutex_lock(&tx->lock);
	int i = tx->next_fill, error = tx->error;
	if (!error) {
		tx->seq[i] = seq;
		tx->filled[i] = 1;
		tx->next_fill = !i;
		pthread_cond_broadcast(&tx->cond);
	}
	pthread_mutex_unlock(&tx->lock);
	errno = error;
	return error ? -1 : 0;
}

// a viewer that said hello has nothing yet: the next frame goes whole
static void
pdfb_tx_refresh(struct pdfb_tx *tx)
{
	pthread_mutex_lock(&tx->lock);
	tx->full = 1;
	pthread_mutex_unlock(&tx->lock);
}

// everything submitted is on the wire: before exit, or the next program's stream starts mid-frame
static void
pdfb_tx_drain(struct pdfb_tx *tx)
{
	pthread_mutex_lock(&tx->lock);
	while (!tx->error && (tx->filled[0] || tx->filled[1] || tx->writing))
		pthread_cond_wait(&tx->cond, &tx->lock);
	pthread_mutex_unlock(&tx->lock);
}

// drained, the thread gone and the buffers freed: a new size starts over with pdfb_tx_start
static void
pdfb_tx_stop(struct pdfb_tx *tx)
{
	pdfb_tx_drain(tx);
	pthread_mutex_lock(&tx->lock);
	tx->quit = 1;
	pthread_cond_broadcast(&tx->cond);
	pthread_mutex_unlock(&tx->lock);
	pthread_join(tx->thread, NULL);
	free(tx->buf[0]);
	free(tx->buf[1]);
	free(tx->shadow);
	free(tx->stage);
	pthread_mutex_destroy(&tx->lock);
	pthread_cond_destroy(&tx->cond);
}

static uint64_t
pdfb_tx_bytes(struct pdfb_tx *tx)
{
	pthread_mutex_lock(&tx->lock);
	uint64_t b = tx->bytes;
	pthread_mutex_unlock(&tx->lock);
	return b;
}

#endif
