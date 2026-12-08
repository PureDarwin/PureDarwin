// SPDX-License-Identifier: MIT
// pdfbview: x11 window for a pdfb stream from a usb gadget, input goes back the same way
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>
#include <time.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XShm.h>
#include <libusb-1.0/libusb.h>

#include "pdfb_proto.h"

static libusb_device_handle *usb;
static int ifnum = -1;
static unsigned char ep_in, ep_out;

static Display *dpy;
static Window win;
static GC gc;
static XImage *img;
static XShmSegmentInfo shm;
static int use_shm;
static uint32_t fb_w, fb_h, fb_format;
// the window as the window manager sized it, and the frame scaled into it
static int win_w = 320, win_h = 240, sized_once;
static XImage *simg;
static XShmSegmentInfo sshm;
static int dst_x, dst_y, dst_w, dst_h;
static unsigned frames_shown;
// this frame's rects as received, against what the board says it sent
static uint32_t rx_rects, rx_sum = PDFB_SUM_INIT;
static size_t rx_skipped;
static unsigned bad_frames;
static volatile sig_atomic_t quit;

// the byte stream from the board: completions append here in order, the parser eats the front
static unsigned char stream[8 << 20];
static size_t have;
static int usb_dead;

#define RING	16
#define CHUNK	16384
static struct libusb_transfer *ring[RING];

// the first device with the pdfb interface, claimed with its two bulk endpoints
static int
open_usb(void)
{
	libusb_device **list;
	ssize_t n = libusb_get_device_list(NULL, &list);

	for (ssize_t i = 0; i < n && usb == NULL; i++) {
		struct libusb_device_descriptor dd;
		struct libusb_config_descriptor *cfg;

		if (libusb_get_device_descriptor(list[i], &dd) != 0 || dd.idVendor != PDFB_USB_VENDOR)
			continue;
		if (libusb_get_active_config_descriptor(list[i], &cfg) != 0)
			continue;
		for (int k = 0; k < cfg->bNumInterfaces && usb == NULL; k++) {
			const struct libusb_interface_descriptor *id = &cfg->interface[k].altsetting[0];
			if (id->bInterfaceClass != PDFB_IF_CLASS || id->bInterfaceSubClass != PDFB_IF_SUBCLASS ||
			    id->bInterfaceProtocol != PDFB_IF_PROTOCOL)
				continue;
			for (int e = 0; e < id->bNumEndpoints; e++) {
				unsigned char a = id->endpoint[e].bEndpointAddress;
				if ((id->endpoint[e].bmAttributes & 3) != LIBUSB_TRANSFER_TYPE_BULK)
					continue;
				if (a & LIBUSB_ENDPOINT_IN)
					ep_in = a;
				else
					ep_out = a;
			}
			if (ep_in != 0 && libusb_open(list[i], &usb) == 0) {
				ifnum = id->bInterfaceNumber;
				libusb_set_auto_detach_kernel_driver(usb, 1);
				if (libusb_claim_interface(usb, ifnum) != 0) {
					fprintf(stderr, "pdfbview: cannot claim interface %d\n", ifnum);
					libusb_close(usb);
					usb = NULL;
				}
			}
		}
		libusb_free_config_descriptor(cfg);
	}
	libusb_free_device_list(list, 1);
	return usb != NULL ? 0 : -1;
}

static void LIBUSB_CALL
out_done(struct libusb_transfer *t)
{
	free(t->buffer);
	libusb_free_transfer(t);
}

// asynchronous, so it is safe from inside a completion callback
static void
send_msg(uint16_t type, uint32_t seq, const void *payload, uint32_t len)
{
	struct pdfb_header h = { PDFB_MAGIC, PDFB_VERSION, type, seq, len };
	struct libusb_transfer *t;
	unsigned char *buf;

	if (usb == NULL || ep_out == 0 || (t = libusb_alloc_transfer(0)) == NULL)
		return;
	buf = malloc(sizeof(h) + len);
	memcpy(buf, &h, sizeof(h));
	if (len != 0)
		memcpy(buf + sizeof(h), payload, len);
	libusb_fill_bulk_transfer(t, usb, ep_out, buf, sizeof(h) + len, out_done, NULL, 500);
	if (libusb_submit_transfer(t) != 0) {
		free(buf);
		libusb_free_transfer(t);
	}
}

static XImage *
new_image(int w, int h, XShmSegmentInfo *si)
{
	int screen = DefaultScreen(dpy);
	Visual *vis = DefaultVisual(dpy, screen);
	int depth = DefaultDepth(dpy, screen);
	XImage *im;

	if (use_shm) {
		im = XShmCreateImage(dpy, vis, depth, ZPixmap, NULL, si, w, h);
		si->shmid = shmget(IPC_PRIVATE, im->bytes_per_line * im->height, IPC_CREAT | 0600);
		si->shmaddr = im->data = shmat(si->shmid, NULL, 0);
		si->readOnly = False;
		XShmAttach(dpy, si);
		shmctl(si->shmid, IPC_RMID, NULL);
	} else {
		im = XCreateImage(dpy, vis, depth, ZPixmap, 0, calloc((size_t)w * h, 4), w, h, 32, 0);
	}
	return im;
}

static void
drop_image(XImage **im, XShmSegmentInfo *si)
{
	if (*im == NULL)
		return;
	if (use_shm) {
		XShmDetach(dpy, si);
		XDestroyImage(*im);
		shmdt(si->shmaddr);
	} else {
		XDestroyImage(*im);
	}
	*im = NULL;
}

static void
free_image(void)
{
	drop_image(&img, &shm);
	drop_image(&simg, &sshm);
}

// a window and image the size of the board's framebuffer
static void
set_mode(const struct pdfb_mode *m)
{
	free_image();
	fb_w = m->width;
	fb_h = m->height;
	fb_format = m->format;
	use_shm = XShmQueryExtension(dpy);
	img = new_image(fb_w, fb_h, &shm);
	// the frame's own size only the first time, after that the window is the user's
	if (!sized_once) {
		XResizeWindow(dpy, win, fb_w, fb_h);
		sized_once = 1;
	}
	printf("pdfbview: mode %ux%u format %u\n", fb_w, fb_h, fb_format);
}

static void
put_rect(const struct pdfb_rect *r, const unsigned char *px)
{
	uint32_t bpp = pdfb_bpp(fb_format);

	if (img == NULL || r->x + r->w > fb_w || r->y + r->h > fb_h)
		return;
	for (uint32_t row = 0; row < r->h; row++) {
		uint32_t *dst = (uint32_t *)(img->data + (size_t)(r->y + row) * img->bytes_per_line) + r->x;
		const unsigned char *src = px + (size_t)row * r->w * bpp;
		if (fb_format == PDFB_XRGB8888) {
			memcpy(dst, src, (size_t)r->w * 4);
		} else {
			for (uint32_t c = 0; c < r->w; c++) {
				uint16_t v = src[2 * c] | src[2 * c + 1] << 8;
				uint32_t rr = (v >> 11) & 0x1f, gg = (v >> 5) & 0x3f, bb = v & 0x1f;
				dst[c] = ((rr << 19 | rr << 14) & 0xff0000) | ((gg << 10 | gg << 4) & 0xff00) |
				    (bb << 3 | bb >> 2);
			}
		}
	}
}

// where the frame lands in the window: as large as fits with its aspect kept, centred
static void
layout(void)
{
	if (fb_w == 0 || fb_h == 0)
		return;
	if ((uint64_t)win_w * fb_h <= (uint64_t)win_h * fb_w) {
		dst_w = win_w;
		dst_h = (int)((uint64_t)fb_h * win_w / fb_w);
	} else {
		dst_h = win_h;
		dst_w = (int)((uint64_t)fb_w * win_h / fb_h);
	}
	if (dst_w < 1)
		dst_w = 1;
	if (dst_h < 1)
		dst_h = 1;
	dst_x = (win_w - dst_w) / 2;
	dst_y = (win_h - dst_h) / 2;
}

static void
show(void)
{
	XImage *out = img;

	if (img == NULL)
		return;
	layout();
	if (dst_w != (int)fb_w || dst_h != (int)fb_h) {
		if (simg == NULL || simg->width != dst_w || simg->height != dst_h) {
			drop_image(&simg, &sshm);
			simg = new_image(dst_w, dst_h, &sshm);
		}
		// nearest neighbour, one source row lookup per destination row
		for (int y = 0; y < dst_h; y++) {
			const uint32_t *src = (const uint32_t *)(img->data +
			    (size_t)((uint64_t)y * fb_h / dst_h) * img->bytes_per_line);
			uint32_t *dst = (uint32_t *)(simg->data + (size_t)y * simg->bytes_per_line);
			for (int x = 0; x < dst_w; x++)
				dst[x] = src[(uint64_t)x * fb_w / dst_w];
		}
		out = simg;
	}
	// the borders the frame leaves free
	XSetForeground(dpy, gc, BlackPixel(dpy, DefaultScreen(dpy)));
	if (dst_y > 0) {
		XFillRectangle(dpy, win, gc, 0, 0, win_w, dst_y);
		XFillRectangle(dpy, win, gc, 0, dst_y + dst_h, win_w, win_h - dst_y - dst_h);
	}
	if (dst_x > 0) {
		XFillRectangle(dpy, win, gc, 0, 0, dst_x, win_h);
		XFillRectangle(dpy, win, gc, dst_x + dst_w, 0, win_w - dst_x - dst_w, win_h);
	}
	if (use_shm)
		XShmPutImage(dpy, win, gc, out, 0, 0, dst_x, dst_y, out->width, out->height, False);
	else
		XPutImage(dpy, win, gc, out, 0, 0, dst_x, dst_y, out->width, out->height);
	XFlush(dpy);
	frames_shown++;
}

// one complete message out of the stream
static void
handle(const struct pdfb_header *h, const unsigned char *p)
{
	switch (h->type) {
	case PDFB_HELLO:
		printf("pdfbview: board says hello (protocol %u)\n", h->version);
		// a new sender: whatever came before it belonged to the last one
		rx_rects = 0;
		rx_sum = PDFB_SUM_INIT;
		rx_skipped = 0;
		break;
	case PDFB_MODE:
		if (h->length >= sizeof(struct pdfb_mode))
			set_mode((const struct pdfb_mode *)p);
		break;
	case PDFB_RECT:
		if (h->length >= sizeof(struct pdfb_rect)) {
			put_rect((const struct pdfb_rect *)p, p + sizeof(struct pdfb_rect));
			rx_rects++;
			const struct pdfb_rect *r = (const struct pdfb_rect *)p;
			size_t span = (size_t)r->w * pdfb_bpp(fb_format);
			const unsigned char *px = p + sizeof(*r);
			for (uint32_t row = 0; row < r->h && (size_t)(row + 1) * span <= h->length - sizeof(*r); row++)
				rx_sum = pdfb_sum(rx_sum, px + row * span, span);
		}
		break;
	case PDFB_FRAME_END:
		show();
		send_msg(PDFB_ACK, h->seq, NULL, 0);
		// a frame that lost or bent bytes on the way: say so, and ask for a whole one
		if (h->length >= sizeof(struct pdfb_frame_end)) {
			struct pdfb_frame_end fe;
			memcpy(&fe, p, sizeof(fe));
			if (fe.rects != rx_rects || fe.sum != rx_sum || rx_skipped != 0) {
				if (bad_frames++ < 20)
					printf("pdfbview: frame %u damaged: %u/%u rects, sum %08x/%08x, %zu bytes skipped\n",
					    h->seq, rx_rects, fe.rects, rx_sum, fe.sum, rx_skipped);
				send_msg(PDFB_HELLO, 0, NULL, 0);
			}
		}
		rx_rects = 0;
		rx_sum = PDFB_SUM_INIT;
		rx_skipped = 0;
		break;
	}
}

static void
send_input(uint32_t kind, uint32_t code, int x, int y, uint32_t value)
{
	struct pdfb_input in = { kind, code, x, y, value };

	send_msg(PDFB_INPUT, 0, &in, sizeof(in));
}

static void
x_events(void)
{
	while (XPending(dpy)) {
		XEvent ev;
		XNextEvent(dpy, &ev);
		switch (ev.type) {
		case Expose:
			if (ev.xexpose.count == 0)
				show();
			break;
		case ConfigureNotify:
			win_w = ev.xconfigure.width;
			win_h = ev.xconfigure.height;
			break;
		case KeyPress:
		case KeyRelease:
			send_input(PDFB_KEY, XLookupKeysym(&ev.xkey, 0), 0, 0, ev.type == KeyPress);
			break;
		case ButtonPress:
		case ButtonRelease:
		case MotionNotify: {
			int x = ev.type == MotionNotify ? ev.xmotion.x : ev.xbutton.x;
			int y = ev.type == MotionNotify ? ev.xmotion.y : ev.xbutton.y;
			// window pixels to frame pixels, outside the frame clamps to its edge
			if (dst_w > 0 && dst_h > 0) {
				x = (int)((int64_t)(x - dst_x) * (int)fb_w / dst_w);
				y = (int)((int64_t)(y - dst_y) * (int)fb_h / dst_h);
				x = x < 0 ? 0 : x >= (int)fb_w ? (int)fb_w - 1 : x;
				y = y < 0 ? 0 : y >= (int)fb_h ? (int)fb_h - 1 : y;
			}
			unsigned state = ev.type == MotionNotify ? ev.xmotion.state : ev.xbutton.state;
			uint32_t mask = (state >> 8) & 0x1f;
			if (ev.type == ButtonPress && ev.xbutton.button <= 5)
				mask |= 1u << (ev.xbutton.button - 1);
			if (ev.type == ButtonRelease && ev.xbutton.button <= 5)
				mask &= ~(1u << (ev.xbutton.button - 1));
			send_input(PDFB_POINTER, 0, x, y, mask);
			break;
		}
		case ClientMessage:
			quit = 1;
			break;
		}
	}
}

static void
on_signal(int sig)
{
	quit = 1;
}

static void
parse(void)
{
	size_t off = 0;

	// whole messages off the front, a bad magic drops a byte to resync
	while (have - off >= sizeof(struct pdfb_header)) {
		struct pdfb_header h;
		memcpy(&h, stream + off, sizeof(h));
		if (h.magic != PDFB_MAGIC || h.length > sizeof(stream) - sizeof(h)) {
			off++;
			rx_skipped++;
			continue;
		}
		if (have - off < sizeof(h) + h.length)
			break;
		handle(&h, stream + off + sizeof(h));
		off += sizeof(h) + h.length;
	}
	memmove(stream, stream + off, have - off);
	have -= off;
}

static void LIBUSB_CALL
in_done(struct libusb_transfer *t)
{
	if (t->status == LIBUSB_TRANSFER_COMPLETED || t->status == LIBUSB_TRANSFER_TIMED_OUT) {
		if (have + (size_t)t->actual_length > sizeof(stream))
			{ rx_skipped += have; have = 0; }
		memcpy(stream + have, t->buffer, (size_t)t->actual_length);
		have += (size_t)t->actual_length;
		parse();
	} else if (t->status != LIBUSB_TRANSFER_CANCELLED) {
		fprintf(stderr, "pdfbview: usb transfer status %d\n", t->status);
		usb_dead = 1;
		return;
	}
	// straight back on the ring, so the host never stops asking for data
	if (!quit && !usb_dead && libusb_submit_transfer(t) != 0)
		usb_dead = 1;
}

int
main(void)
{
	Atom wm_delete;

	// line by line even into a pipe or a file
	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	if (libusb_init(NULL) != 0)
		return 1;
	while (open_usb() != 0 && !quit) {
		fprintf(stderr, "pdfbview: waiting for a pdfb device (1209 ff/50/44)\n");
		sleep(1);
	}
	if (quit)
		return 0;
	dpy = XOpenDisplay(NULL);
	if (dpy == NULL) {
		fprintf(stderr, "pdfbview: no X display\n");
		return 1;
	}
	win = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 320, 240, 0, 0, 0);
	XStoreName(dpy, win, "pdfb");
	XSelectInput(dpy, win, ExposureMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask |
	    ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
	wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	XSetWMProtocols(dpy, win, &wm_delete, 1);
	XMapWindow(dpy, win);
	gc = XCreateGC(dpy, win, 0, NULL);
	// the board reboots and comes back: the window stays, the stream starts over
	while (!quit) {
		usb_dead = 0;
		have = 0;
		send_msg(PDFB_HELLO, 0, NULL, 0);
		for (int i = 0; i < RING; i++) {
			ring[i] = libusb_alloc_transfer(0);
			libusb_fill_bulk_transfer(ring[i], usb, ep_in, malloc(CHUNK), CHUNK, in_done, NULL, 0);
			ring[i]->flags = LIBUSB_TRANSFER_FREE_BUFFER;
			libusb_submit_transfer(ring[i]);
		}
		while (!quit && !usb_dead) {
			struct timeval tv = { 0, 10000 };
			libusb_handle_events_timeout(NULL, &tv);
			x_events();
			static time_t last;
			time_t now = time(NULL);
			if (now != last) {
				if (last != 0 && frames_shown != 0)
					printf("pdfbview: %u fps shown, %u damaged so far\n", frames_shown, bad_frames);
				frames_shown = 0;
				last = now;
			}
		}
		for (int i = 0; i < RING; i++)
			libusb_cancel_transfer(ring[i]);
		for (int i = 0; i < 20; i++) {
			struct timeval tv = { 0, 10000 };
			libusb_handle_events_timeout(NULL, &tv);
		}
		for (int i = 0; i < RING; i++)
			libusb_free_transfer(ring[i]);
		libusb_release_interface(usb, ifnum);
		libusb_close(usb);
		usb = NULL;
		ep_in = ep_out = 0;
		if (quit)
			break;
		printf("pdfbview: board gone, waiting for it to come back\n");
		while (!quit && open_usb() != 0) {
			for (int i = 0; i < 50 && !quit; i++) {
				usleep(20000);
				x_events();
			}
		}
	}
	free_image();
	XCloseDisplay(dpy);
	libusb_exit(NULL);
	return 0;
}
