// vkmstest.c - modesetting on the virtio-gpu card node: dumb buffers, a mode set and page flips
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm.h>
#include <drm_mode.h>
#include <drm_fourcc.h>

#define FLIPS	60

static int failed;

static void
check(int ok, const char *what)
{
	printf("vkmstest: %-40s %s\n", what, ok ? "ok" : "FAILED");
	if (!ok) {
		printf("vkmstest:   errno %d (%s)\n", errno, strerror(errno));
		failed = 1;
	}
}

static int
xioctl(int fd, unsigned long req, void *arg)
{
	int r;

	do
		r = ioctl(fd, req, arg);
	while (r == -1 && (errno == EINTR || errno == EAGAIN));
	return r;
}

struct buf {
	uint32_t handle, fb, pitch;
	uint64_t size;
	uint32_t *px;
};

static int
make_buf(int fd, uint32_t w, uint32_t h, struct buf *b)
{
	struct drm_mode_create_dumb cd = { .width = w, .height = h, .bpp = 32 };
	struct drm_mode_map_dumb md = { 0 };
	struct drm_mode_fb_cmd2 fc = { 0 };

	if (xioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) != 0)
		return -1;
	b->handle = cd.handle;
	b->pitch = cd.pitch;
	b->size = cd.size;
	md.handle = cd.handle;
	if (xioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &md) != 0)
		return -1;
	b->px = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)md.offset);
	if (b->px == MAP_FAILED)
		return -1;
	fc.width = w;
	fc.height = h;
	fc.pixel_format = DRM_FORMAT_XRGB8888;
	fc.handles[0] = cd.handle;
	fc.pitches[0] = cd.pitch;
	if (xioctl(fd, DRM_IOCTL_MODE_ADDFB2, &fc) != 0)
		return -1;
	b->fb = fc.fb_id;
	return 0;
}

static void
paint(struct buf *b, uint32_t w, uint32_t h, uint32_t frame)
{
	for (uint32_t y = 0; y < h; y++)
		for (uint32_t x = 0; x < w; x++)
			b->px[y * (b->pitch / 4) + x] = ((x * 255 / w) << 16) | ((y * 255 / h) << 8) |
			    ((x + frame * 8) / 32 % 2 ? 0xc0 : 0x30);
}

int
main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : "/dev/dri/card0";
	uint32_t crtcs[4], conns[4], encs[4], fbs[4];
	struct drm_mode_card_res res = { 0 };
	struct drm_mode_get_connector gc = { 0 };
	struct drm_mode_modeinfo modes[8];
	struct buf b[2];
	int fd;

	setvbuf(stdout, NULL, _IONBF, 0);
	fd = open(node, O_RDWR | O_CLOEXEC);
	check(fd >= 0, node);
	if (fd < 0)
		return 1;
	struct drm_set_client_cap cap = { DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1 };
	xioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap);
	check(xioctl(fd, DRM_IOCTL_SET_MASTER, NULL) == 0, "drm master");
	res.crtc_id_ptr = (uintptr_t)crtcs;
	res.connector_id_ptr = (uintptr_t)conns;
	res.encoder_id_ptr = (uintptr_t)encs;
	res.fb_id_ptr = (uintptr_t)fbs;
	res.count_crtcs = res.count_connectors = res.count_encoders = res.count_fbs = 4;
	check(xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) == 0 && res.count_crtcs >= 1 &&
	    res.count_connectors >= 1, "resources");
	printf("vkmstest: %u crtcs %u connectors %u encoders, %ux%u..%ux%u\n", res.count_crtcs,
	    res.count_connectors, res.count_encoders, res.min_width, res.min_height, res.max_width,
	    res.max_height);
	// a first call with no room probes the modes, the second fetches them
	gc.connector_id = conns[0];
	xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &gc);
	memset(&gc, 0, sizeof(gc));
	gc.connector_id = conns[0];
	gc.modes_ptr = (uintptr_t)modes;
	gc.count_modes = 8;
	check(xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &gc) == 0 && gc.count_modes >= 1, "connector modes");
	if (failed)
		return 1;
	struct drm_mode_modeinfo *m = &modes[0];
	printf("vkmstest: connector %u %s, mode %s %ux%u@%u\n", gc.connector_id,
	    gc.connection == 1 ? "connected" : "?", m->name, m->hdisplay, m->vdisplay, m->vrefresh);

	check(make_buf(fd, m->hdisplay, m->vdisplay, &b[0]) == 0 && make_buf(fd, m->hdisplay, m->vdisplay,
	    &b[1]) == 0, "two dumb buffers, mapped, as framebuffers");
	if (failed)
		return 1;
	paint(&b[0], m->hdisplay, m->vdisplay, 0);
	struct drm_mode_crtc sc = { 0 };
	sc.crtc_id = crtcs[0];
	sc.fb_id = b[0].fb;
	sc.set_connectors_ptr = (uintptr_t)&conns[0];
	sc.count_connectors = 1;
	sc.mode = *m;
	sc.mode_valid = 1;
	check(xioctl(fd, DRM_IOCTL_MODE_SETCRTC, &sc) == 0, "mode set");

	int flips = 0;
	for (int i = 1; i <= FLIPS; i++) {
		struct buf *n = &b[i & 1];
		struct drm_mode_crtc_page_flip pf = { crtcs[0], n->fb, DRM_MODE_PAGE_FLIP_EVENT, 0, i };
		struct pollfd p = { fd, POLLIN, 0 };
		char ev[256];

		paint(n, m->hdisplay, m->vdisplay, i);
		if (xioctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf) != 0)
			break;
		if (poll(&p, 1, 1000) != 1 || read(fd, ev, sizeof(ev)) < (ssize_t)sizeof(struct drm_event_vblank))
			break;
		struct drm_event_vblank *vb = (struct drm_event_vblank *)ev;
		if (vb->base.type != DRM_EVENT_FLIP_COMPLETE || vb->user_data != (uint64_t)i)
			break;
		flips++;
	}
	printf("vkmstest: %d of %d flips completed with events\n", flips, FLIPS);
	check(flips == FLIPS, "page flips");
	if (argc > 2)
		sleep(30);
	printf(failed ? "FAIL\n" : "PASS\n");
	return failed;
}
