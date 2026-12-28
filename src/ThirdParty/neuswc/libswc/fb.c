#include "fb.h"
#include "compositor.h"
#include "dmabuf.h"
#include "mode.h"
#include "internal.h"
#include "output.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/resource.h>
#include <string.h>
#include <wayland-server.h>
#include <wld/pixman.h>
#include <wld/wld.h>
#ifdef PD_VIRTIO_CURSOR
#include <pd_virgl_shim.h>
#endif

// how many times GL is tried on the display's own GPU before the session settles for the CPU
#define GL_START_TRIES 5

struct swc_fb swc_fb;

// the frame's damage and the cursor rectangle of the last present, so only those are copied
static struct {
	pixman_region32_t region;
	bool initialized, valid;
	int32_t cursor_x, cursor_y;
	uint32_t cursor_w, cursor_h;
	bool cursor_shown;
	struct wld_buffer *last_buffer;
	uint32_t last_width, last_height;
} fb_damage;

// a zoomed screen has the cursor in its picture, magnified like the rest
static bool fb_cursor_hidden;

void
fb_hide_cursor(bool hide)
{
	fb_cursor_hidden = hide;
}

#ifdef ENABLE_DARWIN_FB
// QEMU moves the host's pointer to each position reported for a hardware cursor. With a relative mouse
// that is motion again, so the cursor jumps. Without an image it locks the pointer to its window instead
static bool fb_cursor_relative;

bool
fb_set_cursor_relative(bool relative)
{
	relative = relative && framebuffer_is_virtio_gpu();
	if (relative == fb_cursor_relative)
		return false;
	fb_cursor_relative = relative;
	return true;
}

#endif

#ifdef PD_VIRTIO_CURSOR
static pd_virgl_conn *fb_cursor_connection;
static bool fb_cursor_image_active;
static bool fb_cursor_has_image;
static uint8_t fb_cursor_image[64 * 64 * 4];
static uint32_t fb_cursor_width, fb_cursor_height;
static uint32_t fb_cursor_hotspot_x, fb_cursor_hotspot_y;

static bool
virtio_cursor_active(void)
{
	return fb_cursor_connection && fb_cursor_image_active;
}

static bool
virtio_set_cursor(struct wld_buffer *buffer, int32_t hotspot_x,
                       int32_t hotspot_y)
{
	struct wld_buffer *cursor;
	int result;

	if (!fb_cursor_connection)
		return false;
	if (!buffer || fb_cursor_hidden) {
		result = pd_virgl_set_cursor(fb_cursor_connection, NULL, 0, 0, 0, 0);
		if (result != 0)
			goto failure;
		fb_cursor_image_active = false;
		fb_cursor_has_image = false;
		fb_cursor_width = fb_cursor_height = 0;
		return true;
	}

	cursor = buffer;
	if (fb_cursor_relative || hotspot_x < 0 || hotspot_y < 0 || hotspot_x >= 64 || hotspot_y >= 64 ||
	    cursor->width == 0 || cursor->height == 0 ||
	    cursor->width > 64 || cursor->height > 64 ||
	    cursor->pitch < cursor->width * 4 ||
	    !wld_map(cursor)) {
		(void)pd_virgl_set_cursor(fb_cursor_connection, NULL, 0, 0, 0, 0);
		fb_cursor_image_active = false;
		fb_cursor_has_image = false;
		fb_cursor_width = fb_cursor_height = 0;
		return false;
	}
	if (!cursor->map) {
		wld_unmap(cursor);
		(void)pd_virgl_set_cursor(fb_cursor_connection, NULL, 0, 0, 0, 0);
		fb_cursor_image_active = false;
		fb_cursor_has_image = false;
		fb_cursor_width = fb_cursor_height = 0;
		return false;
	}
	memset(fb_cursor_image, 0, sizeof(fb_cursor_image));
	// rows as wide as the image, which is how the device reads them
	for (unsigned y = 0; y < cursor->height; y++) {
		memcpy(fb_cursor_image + (size_t)y * cursor->width * 4,
		       (uint8_t *)cursor->map + (size_t)y * cursor->pitch,
		       (size_t)cursor->width * 4);
	}
	wld_unmap(cursor);

	result = pd_virgl_set_cursor(fb_cursor_connection, fb_cursor_image,
	                             cursor->width, cursor->height,
	                             (uint32_t)hotspot_x, (uint32_t)hotspot_y);
	if (result == 0) {
		fb_cursor_hotspot_x = (uint32_t)hotspot_x;
		fb_cursor_hotspot_y = (uint32_t)hotspot_y;
		fb_cursor_has_image = true;
		fb_cursor_image_active = true;
		fb_cursor_width = cursor->width;
		fb_cursor_height = cursor->height;
		return true;
	}

failure:
	fprintf(stderr, "neuswc: VirtIOGPU hardware cursor failed; using software cursor\n");
	(void)pd_virgl_set_cursor(fb_cursor_connection, NULL, 0, 0, 0, 0);
	pd_virgl_close(fb_cursor_connection);
	fb_cursor_connection = NULL;
	fb_cursor_image_active = false;
	fb_cursor_has_image = false;
	fb_cursor_width = fb_cursor_height = 0;
	return false;
}

static void
virtio_move_cursor(int32_t x, int32_t y, int32_t hotspot_x,
                        int32_t hotspot_y)
{
	int64_t px, py;

	if (!fb_cursor_connection || !fb_cursor_has_image)
		return;
	px = (int64_t)x + hotspot_x;
	py = (int64_t)y + hotspot_y;
	if (px < 0 || py < 0 || px >= swc_fb.width || py >= swc_fb.height) {
		if (fb_cursor_image_active &&
		    pd_virgl_set_cursor(fb_cursor_connection, NULL, 0, 0, 0, 0) != 0)
			goto failure;
		fb_cursor_image_active = false;
		return;
	}
	if (!fb_cursor_image_active) {
		if (pd_virgl_set_cursor(fb_cursor_connection, fb_cursor_image,
		                        fb_cursor_width, fb_cursor_height,
		                        fb_cursor_hotspot_x, fb_cursor_hotspot_y) != 0)
			goto failure;
		fb_cursor_image_active = true;
	}
	if (pd_virgl_move_cursor(fb_cursor_connection, (uint32_t)px,
	                         (uint32_t)py) != 0)
		goto failure;
	return;

failure:
	fprintf(stderr, "neuswc: VirtIOGPU cursor command failed; using software cursor\n");
	(void)pd_virgl_set_cursor(fb_cursor_connection, NULL, 0, 0, 0, 0);
	pd_virgl_close(fb_cursor_connection);
	fb_cursor_connection = NULL;
	fb_cursor_image_active = false;
	fb_cursor_has_image = false;
	fb_cursor_width = fb_cursor_height = 0;
}
#endif

#ifdef ENABLE_DARWIN_FB
// the presenter's hardware cursor (PDDRMFramebuffer) moves without repainting a frame
#define FB_CURSOR_MAX 64
static bool presenter_cursor_active;
static uint32_t fb_cursor_pixels[FB_CURSOR_MAX * FB_CURSOR_MAX];
static uint32_t presenter_cursor_width, presenter_cursor_height;

static void
fb_cursor_give_up(void)
{
	static bool reported;
	if (!reported) {
		fprintf(stderr, "neuswc: presenter hardware cursor unavailable; using software cursor\n");
		reported = true;
	}
	if (presenter_cursor_active)
		(void)framebuffer_cursor_image(NULL, 0, 0);
	presenter_cursor_active = false;
}

bool
fb_hardware_cursor_active(void)
{
#ifdef PD_VIRTIO_CURSOR
	if (fb_cursor_connection)
		return virtio_cursor_active();
#endif
	return presenter_cursor_active;
}

bool
fb_set_hardware_cursor(struct wld_buffer *buffer, int32_t hotspot_x,
                       int32_t hotspot_y)
{
	(void)hotspot_x;
	(void)hotspot_y;
#ifdef PD_VIRTIO_CURSOR
	if (fb_cursor_connection)
		return virtio_set_cursor(buffer, hotspot_x, hotspot_y);
#endif
	// the presenter shows it on the first display only, the others draw it themselves
	if (framebuffer_extra_count() > 0) {
		if (presenter_cursor_active)
			fb_cursor_give_up();
		return false;
	}
	if (!buffer || fb_cursor_hidden) {
		if (presenter_cursor_active && !framebuffer_cursor_image(NULL, 0, 0)) {
			fb_cursor_give_up();
			return false;
		}
		presenter_cursor_active = false;
		return true;
	}
	// too large for the presenter: this image is drawn in software, a later one may fit
	if (fb_cursor_relative || buffer->width == 0 || buffer->height == 0 || buffer->width > FB_CURSOR_MAX ||
	    buffer->height > FB_CURSOR_MAX || buffer->pitch < buffer->width * 4 ||
	    !wld_map(buffer)) {
		if (presenter_cursor_active)
			(void)framebuffer_cursor_image(NULL, 0, 0);
		presenter_cursor_active = false;
		return false;
	}
	if (!buffer->map) {
		wld_unmap(buffer);
		if (presenter_cursor_active)
			(void)framebuffer_cursor_image(NULL, 0, 0);
		presenter_cursor_active = false;
		return false;
	}
	bool same = presenter_cursor_active && presenter_cursor_width == buffer->width &&
	            presenter_cursor_height == buffer->height;
	size_t row_size = (size_t)buffer->width * 4;
	for (uint32_t y = 0; y < buffer->height; y++) {
		uint32_t *dst = fb_cursor_pixels + (size_t)y * buffer->width;
		const uint8_t *src = (const uint8_t *)buffer->map + (size_t)y * buffer->pitch;
		if (same && memcmp(dst, src, row_size) == 0)
			continue;
		same = false;
		memcpy(dst, src, row_size);
	}
	wld_unmap(buffer);
	if (same)
		return true;
	if (!framebuffer_cursor_image(fb_cursor_pixels, buffer->width, buffer->height)) {
		fb_cursor_give_up();
		return false;
	}
	presenter_cursor_active = true;
	presenter_cursor_width = buffer->width;
	presenter_cursor_height = buffer->height;
	return true;
}

void
fb_move_hardware_cursor(int32_t x, int32_t y, int32_t hotspot_x,
                        int32_t hotspot_y)
{
	(void)hotspot_x;
	(void)hotspot_y;
#ifdef PD_VIRTIO_CURSOR
	if (fb_cursor_connection) {
		virtio_move_cursor(x, y, hotspot_x, hotspot_y);
		return;
	}
#endif
	if (presenter_cursor_active && !framebuffer_cursor_move(x, y)) {
		fb_cursor_give_up();
		compositor_schedule_present();
	}
}
#endif

void
fb_set_damage(const pixman_region32_t *damage)
{
	if (!fb_damage.initialized) {
		pixman_region32_init(&fb_damage.region);
		fb_damage.initialized = true;
	}
	if (damage) {
		pixman_region32_copy(&fb_damage.region, (pixman_region32_t *)damage);
		fb_damage.valid = true;
	} else {
		fb_damage.valid = false;
	}
}

/* for the cursor */ 
static uint32_t
blend(uint32_t background, uint32_t foreground)
{
	uint32_t alpha = foreground >> 24;
	uint32_t inverse = 255 - alpha;
	uint32_t red = ((foreground >> 16) & 0xff) +
	               (((background >> 16) & 0xff) * inverse + 127) / 255;
	uint32_t green = ((foreground >> 8) & 0xff) +
	                 (((background >> 8) & 0xff) * inverse + 127) / 255;
	uint32_t blue = (foreground & 0xff) +
	                ((background & 0xff) * inverse + 127) / 255;
	return (MIN(red, 255) << 16) | (MIN(green, 255) << 8) | MIN(blue, 255);
}

#ifdef __PUREDARWIN__
// ARGON_GFX=cpu|gles|auto picks the compositor renderer
// unset defaults to gles
// auto takes GLES only on a GPU whose resources can be scanned out, and never a software rasteriser.
// ARGON_GPU=soft|<render node>|<pci id>|<gallium driver> composites on that device and reads frames back.
enum { GPU_OFF, GPU_AUTO, GPU_ON };

static struct {
	int mode;
	bool active, direct, direct_tried;
	// ARGON_GPU named a render device, which may not be the display's, so frames are read back
	const char *device;
	bool separate, vtest;
	// rendering straight into the display's flip pair, and what each buffer still lacks
	bool flip;
	bool flip_renderer_failed;
	unsigned flip_busy_streak;
	uint64_t flip_acquire_deadline;
	pixman_region32_t pending[2];
	struct wl_event_source *flip_retry;
} gpu;

static int
gpu_mode(void)
{
	const char *mode = getenv("ARGON_GFX");

	gpu.device = getenv("ARGON_GPU");
	gpu.separate = gpu.device && *gpu.device && strcmp(gpu.device, "auto");
	// gl is the default
	// set ARGON_GFX=cpu to force Pixman for comparison
	if (!mode || !*mode)
		return GPU_ON;
	if (!strcmp(mode, "cpu"))
		return GPU_OFF;
	if (!strcmp(mode, "gles") || !strcmp(mode, "gl"))
		return GPU_ON;
	return GPU_AUTO;
}

// direct nvidia r580 egl/gl via pdnvgl daemon
static struct wld_renderer *
gpu_nvgl_renderer(void)
{
	const char *sock = getenv("PDNVGL_SOCK");
	struct wld_renderer *renderer;

	if (!sock || !*sock)
		sock = "/var/run/pdnvgl.sock";
	for (int i = 0; i < 150 && access(sock, F_OK) != 0; i++)
		usleep(100000);
	if (access(sock, F_OK) != 0)
		return NULL;
	renderer = wld_gl_create_renderer_nvgl();
	if (!renderer)
		return NULL;
	gpu.vtest = true;
	fprintf(stderr, "neuswc: compositing directly on NVIDIA R580 (%s)\n", wld_gl_renderer_name(renderer));
	return renderer;
}

// zink over venus-vtest for nvidia 580
static struct wld_renderer *
gpu_venus_vtest_renderer(void)
{
	const char *sock = getenv("VTEST_SOCKET_NAME");
	const char *vn_debug = getenv("VN_DEBUG");
	struct wld_renderer *renderer;
	const char *name;

	if (!sock || !*sock)
		sock = "/tmp/.virgl_test";
	for (int i = 0; i < 50 && access(sock, F_OK) != 0; i++)
		usleep(100000);
	if (access(sock, F_OK) != 0) {
		fprintf(stderr, "neuswc: venus-vtest socket %s not ready, compositing on the CPU\n", sock);
		return NULL;
	}
	if (!vn_debug || !*vn_debug)
		setenv("VN_DEBUG", "vtest", 1);
	else if (!strstr(vn_debug, "vtest")) {
		char buf[256];
		snprintf(buf, sizeof(buf), "%s,vtest", vn_debug);
		setenv("VN_DEBUG", buf, 1);
	}
	if (!getenv("VK_DRIVER_FILES") && access("/usr/share/vulkan/icd.d/virtio_icd.x86_64.json", F_OK) == 0)
		setenv("VK_DRIVER_FILES", "/usr/share/vulkan/icd.d/virtio_icd.x86_64.json", 1);
	renderer = wld_gl_create_renderer_on("zink");
	if (!renderer) {
		fprintf(stderr, "neuswc: zink over venus-vtest failed, compositing on the CPU\n");
		return NULL;
	}
	name = wld_gl_renderer_name(renderer);
	if (strstr(name, "llvmpipe") || strstr(name, "softpipe") || strstr(name, "Software") ||
	    strstr(name, "lavapipe")) {
		fprintf(stderr, "neuswc: GL over venus-vtest is %s, a software rasteriser, compositing on the CPU\n", name);
		wld_destroy_renderer(renderer);
		return NULL;
	}
	gpu.direct_tried = true;
	gpu.flip_renderer_failed = false;
	gpu.flip_busy_streak = 0;
	gpu.vtest = true;
	fprintf(stderr, "neuswc: compositing with GL on %s (venus-vtest), read back into the framebuffer\n", name);
	return renderer;
}

static struct wld_renderer *
gpu_renderer(void)
{
	struct wld_renderer *renderer;
	const char *name;

	if (gpu.separate) {
		renderer = wld_gl_create_renderer_on(gpu.device);
		if (!renderer) {
			fprintf(stderr, "neuswc: no GL on ARGON_GPU %s, compositing on the CPU\n", gpu.device);
			return NULL;
		}
		// the frame is copied into the display's framebuffer, the minimal render-elsewhere model
		gpu.direct_tried = true;
		gpu.flip_renderer_failed = false;
		gpu.flip_busy_streak = 0;
		fprintf(stderr, "neuswc: compositing with GL on %s, read back into the framebuffer\n",
		        wld_gl_renderer_name(renderer));
		return renderer;
	}
	if (gpu.mode == GPU_AUTO && !framebuffer_gpu_scanout_available()) {
		fprintf(stderr, "neuswc: the framebuffer cannot scan out GPU resources, compositing on the CPU\n");
		return NULL;
	}
	// no GPU display and no render node means no GPU driver came up, so mesa is not worth loading
	if (!framebuffer_gpu_scanout_available() && access("/dev/dri/renderD128", F_OK) != 0) {
		fprintf(stderr, "neuswc: no GPU driver (no /dev/dri, no GPU scanout), compositing on the CPU\n");
		return NULL;
	}
	// The control node can exist even when RM did not attach to any GPU.
	if (access("/dev/nvidiactl", F_OK) == 0 && access("/dev/nvidia0", F_OK) == 0) {
		if (access("/var/run/pdnvgl.sock", F_OK) == 0 ||
		    access("/System/Library/LaunchDaemons/org.puredarwin.pdnvgl.plist", F_OK) == 0) {
			fprintf(stderr, "neuswc: NVIDIA 580 detected, starting direct GL via pdnvgl\n");
			renderer = gpu_nvgl_renderer();
			if (renderer)
				return renderer;
		}
		if (access("/tmp/.virgl_test", F_OK) == 0 ||
		    access("/System/Library/LaunchDaemons/org.puredarwin.venus-vtest.plist", F_OK) == 0) {
			fprintf(stderr, "neuswc: NVIDIA 580 detected, starting GL via zink over venus-vtest\n");
			return gpu_venus_vtest_renderer();
		}
	}
	fprintf(stderr, "neuswc: the framebuffer can scan out GPU resources, starting GL\n");
	// with several GPUs mesa's default may be one with no display, so take the display's own
	char display_gpu[16];
	renderer = NULL;
	if (framebuffer_gpu_scanout_available() && framebuffer_gpu_pci_id(display_gpu, sizeof(display_gpu))) {
		// the display can come up before its GPU can make a GL context: on an Ivy Bridge laptop the first try
		// sometimes failed and the whole session stayed on the CPU, so give it a few seconds before giving up
		for (int try = 1; try <= GL_START_TRIES; try++) {
			renderer = wld_gl_create_renderer_on(display_gpu);
			if (renderer || try == GL_START_TRIES)
				break;
			fprintf(stderr, "neuswc: GL on %s failed, try %d of %d, trying again in a second\n",
			        display_gpu, try, GL_START_TRIES);
			sleep(1);
		}
		fprintf(stderr, "neuswc: the display is on %s, GL %s there\n", display_gpu, renderer ? "started" : "failed");
	}
	if (!renderer)
		renderer = wld_gl_create_renderer();
	if (!renderer) {
		fprintf(stderr, "neuswc: no GL renderer, compositing on the CPU\n");
		return NULL;
	}
	name = wld_gl_renderer_name(renderer);
	if (strstr(name, "llvmpipe") || strstr(name, "softpipe") || strstr(name, "Software") ||
	    strstr(name, "lavapipe")) {
		fprintf(stderr, "neuswc: GL is %s, a software rasteriser, compositing on the CPU\n", name);
		wld_destroy_renderer(renderer);
		return NULL;
	}
	fprintf(stderr, "neuswc: compositing with GL on %s\n", name);
	return renderer;
}

// the render node the compositor draws on, for clients that look before they speak Wayland (Onyx2D, airjitd): one line,
// the node's path, in $XDG_RUNTIME_DIR/argon-gpu. Wayland clients get the same from linux-dmabuf's feedback. NULL removes it
static void
gpu_publish_render_node(const char *node)
{
	const char *dir = getenv("XDG_RUNTIME_DIR");
	char path[256], temporary[272];
	FILE *file;

	if (!dir || !*dir)
		return;
	snprintf(path, sizeof(path), "%s/argon-gpu", dir);
	if (!node) {
		unlink(path);
		return;
	}
	snprintf(temporary, sizeof(temporary), "%s.%d", path, (int)getpid());
	file = fopen(temporary, "w");
	if (!file)
		return;
	fprintf(file, "%s\n", node);
	if (fclose(file) != 0 || rename(temporary, path) != 0) {
		unlink(temporary);
		return;
	}
	fprintf(stderr, "neuswc: clients draw on %s, written to %s\n", node, path);
}

static void extra_drop_flip_pairs(void);

// the GPU path failed: back to pixman, the scanout back to the framebuffer, and one whole frame
static void
gpu_fall_back(const char *why)
{
	struct wld_renderer *pixman = wld_create_renderer(swc_fb.backend.context);

	fprintf(stderr, "neuswc: GL compositing failed (%s), back to the CPU\n", why);
	gpu_publish_render_node(NULL);
	if (!pixman)
		return;
	if (gpu.direct)
		framebuffer_set_scanout_resource(0, 0, 0);
	if (gpu.flip) {
		pixman_region32_fini(&gpu.pending[0]);
		pixman_region32_fini(&gpu.pending[1]);
	}
	gpu.flip = false;
	extra_drop_flip_pairs();
	wld_destroy_renderer(swc_fb.backend.renderer);
	swc_fb.backend.renderer = pixman;
	gpu.active = gpu.direct = false;
	compositor_damage_all();
}
#endif

bool
fb_initialize(void)
{
	if (!framebuffer_initialize(&swc_fb)) {
		return false;
	}
#ifdef PD_VIRTIO_CURSOR
	if (framebuffer_uses_virtio_gpu())
		fb_cursor_connection = pd_virgl_open_cursor();
	if (fb_cursor_connection)
		fprintf(stderr, "neuswc: VirtIOGPU hardware cursor available\n");
#endif
	swc_fb.pitch = (size_t)swc_fb.width * sizeof(*swc_fb.pixels);
	swc_fb.pixels = calloc(swc_fb.height, swc_fb.pitch);
	if (!swc_fb.pixels) {
		goto error0;
	}
	swc_fb.backend.context = wld_pixman_create_context();
	if (!swc_fb.backend.context) {
		goto error1;
	}
	#ifdef __PUREDARWIN__
	// a compositor killed while scanning out a GL resource leaves the display showing it
	if (framebuffer_gpu_scanout_available())
		framebuffer_set_scanout_resource(0, 0, 0);
	gpu.mode = gpu_mode();
	// a compositor that crashed left its GPU's name behind
	gpu_publish_render_node(NULL);
	if (gpu.mode != GPU_OFF) {
		swc_fb.backend.renderer = gpu_renderer();
		if (swc_fb.backend.renderer) {
			gpu.active = true;
			// a GPU client's buffers then go to the screen with no copy through memory
			// linux-dmabuf imported by this renderer (checked in a PD VM on virgl: AppKit windows reach the compositor without a read back), ARGON_DMABUF=0 turns it off
			const char *node = gpu.vtest ? NULL : wld_gl_renderer_render_node(swc_fb.backend.renderer);

			gpu_publish_render_node(node);
			if (!gpu.vtest && (!getenv("ARGON_DMABUF") || strcmp(getenv("ARGON_DMABUF"), "0") != 0))
				swc_dmabuf_create_gl(swc.display, swc_fb.backend.renderer, node);
		}
	}
	if (!swc_fb.backend.renderer) {
		// the GL attempt already said why it fell back
		if (gpu.mode == GPU_OFF)
			fprintf(stderr, "neuswc: compositing on the CPU\n");
	#endif
		swc_fb.backend.renderer = wld_create_renderer(swc_fb.backend.context);
	#ifdef __PUREDARWIN__
	}
	#endif
	if (!swc_fb.backend.renderer) {
		goto error2;
	}
	swc_fb.backend.cursor_width = 64;
	swc_fb.backend.cursor_height = 64;
	swc.backend = &swc_fb.backend;
	return true;

error2:
	wld_destroy_context(swc_fb.backend.context);
error1:
	free(swc_fb.pixels);
error0:
	framebuffer_finalize(&swc_fb);
	return false;
}

void
fb_finalize(void)
{
#ifdef ENABLE_DARWIN_FB
	if (presenter_cursor_active) {
		(void)framebuffer_cursor_image(NULL, 0, 0);
		presenter_cursor_active = false;
	}
#endif
#ifdef PD_VIRTIO_CURSOR
	if (fb_cursor_connection) {
		(void)pd_virgl_set_cursor(fb_cursor_connection, NULL, 0, 0, 0, 0);
		pd_virgl_close(fb_cursor_connection);
		fb_cursor_connection = NULL;
		fb_cursor_image_active = false;
		fb_cursor_has_image = false;
	}
#endif
#ifdef __PUREDARWIN__
	if (gpu.active)
		gpu_publish_render_node(NULL);
	if (gpu.flip_retry)
		wl_event_source_remove(gpu.flip_retry);
	gpu.flip_retry = NULL;
#endif
	wld_destroy_renderer(swc_fb.backend.renderer);
	wld_destroy_context(swc_fb.backend.context);
	free(swc_fb.pixels);
	framebuffer_finalize(&swc_fb);
}

// the displays past the first, screens to the right of it with a frame copy of their own
#define FB_MAX_EXTRA 7
static struct {
	struct screen *screen;
	uint32_t *pixels;
	size_t pitch;
	uint32_t width, height;
#ifdef __PUREDARWIN__
	// GL draws into the display's own flip pair, each buffer owes the damage it has not had yet
	bool flip, flip_tried;
	pixman_region32_t pending[2];
	// where the cursor was drawn last, it is repainted over when it moves
	bool cursor_shown;
	int32_t cursor_x, cursor_y;
	uint32_t cursor_w, cursor_h;
	uint32_t last_width, last_height;
#endif
} extra[FB_MAX_EXTRA];
static int nextra;

// screen_new puts each screen to the right of the ones already in the list
static void
fb_create_extra_screens(struct wl_list *screens)
{
	int count = framebuffer_extra_count();

	for (int i = 0; i < count && nextra < FB_MAX_EXTRA; i++) {
		struct output *output;
		struct screen *screen;
		struct mode mode;
		char name[32];
		uint32_t width, height;

		if (!framebuffer_extra_size(i, &width, &height))
			continue;
		mode_initialize_simple(&mode, width, height, 60000);
		snprintf(name, sizeof(name), "ioframebuffer-%d", i + 1);
		output = output_new_fb_modes(&mode, 1, 0, name);
		if (!output)
			continue;
		screen = screen_new(output);
		if (!screen) {
			output_destroy(output);
			continue;
		}
		screen->id = i + 1;
		output->screen = screen;
		// after the first display, which the shell takes as the main one
		wl_list_insert(screens->prev, &screen->link);
		extra[nextra].screen = screen;
		extra[nextra].width = width;
		extra[nextra].height = height;
		extra[nextra].pitch = (size_t)width * sizeof(uint32_t);
		extra[nextra].pixels = calloc(height, extra[nextra].pitch);
		fprintf(stderr, "neuswc: screen %d is %ux%u at x %d\n", i + 1, width, height,
		        screen->base.geometry.x);
		nextra++;
	}
}

bool
fb_create_screens(struct wl_list *screens)
{
	struct fb_mode found[64];
	struct mode modes[64];
	struct output *output;
	struct screen *screen;
	int count = framebuffer_modes(found, 64), current = 0;

	// every mode the framebuffer offers, the one it is in now as the preferred
	for (int i = 0; i < count; i++) {
		mode_initialize_simple(&modes[i], found[i].width, found[i].height, 60000);
		modes[i].fb_id = found[i].id;
		if (found[i].current || (found[i].width == swc_fb.width && found[i].height == swc_fb.height))
			current = i;
	}
	if (count == 0) {
		mode_initialize_simple(&modes[0], swc_fb.width, swc_fb.height, 60000);
		count = 1;
	}
	output = output_new_fb_modes(modes, count, current, framebuffer_name());
	if (!output) {
		return false;
	}
	output->subpixel = framebuffer_subpixel();
	screen = screen_new(output);
	if (!screen) {
		output_destroy(output);
		return false;
	}
	screen->id = 0;
	output->screen = screen;
	wl_list_insert(screens, &screen->link);
	fb_create_extra_screens(screens);
	return true;
}

static uint32_t adopted_mode;

// the first screen's output mode with this framebuffer id, the screen then resizes as for a switch of its own
static void
adopt_mode(void *data)
{
	struct screen *screen;
	struct output *output;
	struct mode *mode;

	(void)data;
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (screen->id != 0)
			continue;
		wl_list_for_each(output, &screen->outputs, link)
		{
			wl_array_for_each(mode, &output->modes)
			{
				if (mode->fb_id == adopted_mode) {
					if (!screen_set_mode(screen, mode))
						fprintf(stderr, "neuswc: could not follow the display to mode %u\n", adopted_mode);
					return;
				}
			}
		}
	}
	fprintf(stderr, "neuswc: the display is in mode %u, which its screen does not list\n", adopted_mode);
}

// called from inside a present, so the resize waits for the event loop
void
fb_display_mode_changed(uint32_t mode_id)
{
	adopted_mode = mode_id;
	wl_event_loop_add_idle(swc.event_loop, adopt_mode, NULL);
}

#ifdef __PUREDARWIN__
static void gpu_try_flip_pair(void);
#endif

// the backend switches first, then the composition buffer follows its new size
bool
fb_set_mode(uint32_t mode_id)
{
	uint32_t *pixels;

	if (!framebuffer_set_mode(&swc_fb, mode_id))
		return false;
#ifdef __PUREDARWIN__
	// GL still renders into the old mode's flip pair, so the new pair is imported before the next frame
	if (gpu.flip) {
		pixman_region32_fini(&gpu.pending[0]);
		pixman_region32_fini(&gpu.pending[1]);
		gpu.flip = false;
		gpu_try_flip_pair();
	}
	// the composite is a new GPU resource at the new size, the next present points the display at it
	else if (gpu.direct)
		gpu.direct = gpu.direct_tried = false;
#endif
	pixels = calloc(swc_fb.height, (size_t)swc_fb.width * sizeof(*pixels));
	if (!pixels)
		return false;
	free(swc_fb.pixels);
	swc_fb.pixels = pixels;
	swc_fb.pitch = (size_t)swc_fb.width * sizeof(*swc_fb.pixels);
	return true;
}

// ARGON_GFX_STATS: presents, pixels copied to the scanout copy and time per present, every 5 s
static struct {
	int on;
	unsigned long presents;
	unsigned long long pixels, nanos;
	struct timespec since;
	struct rusage usage;
	struct timespec frame_cpu;
	unsigned long long frame_cpu_nanos;
} fb_stats = { -1 };

static unsigned long long
thread_cpu_nanos(void)
{
	struct timespec t;

	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return (unsigned long long)t.tv_sec * 1000000000ull + t.tv_nsec;
}

void
fb_frame_begin(void)
{
	if (fb_stats.on)
		clock_gettime(CLOCK_THREAD_CPUTIME_ID, &fb_stats.frame_cpu);
}

static double
cpu_us(const struct rusage *u)
{
	return (double)(u->ru_utime.tv_sec + u->ru_stime.tv_sec) * 1e6 + u->ru_utime.tv_usec + u->ru_stime.tv_usec;
}

static void
fb_stats_add(unsigned long long pixels, const struct timespec *start)
{
	struct timespec now;

	if (fb_stats.on < 0) {
		fb_stats.on = getenv("ARGON_GFX_STATS") != NULL;
		clock_gettime(CLOCK_MONOTONIC, &fb_stats.since);
		getrusage(RUSAGE_SELF, &fb_stats.usage);
	}
	if (!fb_stats.on)
		return;
	clock_gettime(CLOCK_MONOTONIC, &now);
	fb_stats.presents++;
	fb_stats.frame_cpu_nanos += thread_cpu_nanos() -
	    ((unsigned long long)fb_stats.frame_cpu.tv_sec * 1000000000ull + fb_stats.frame_cpu.tv_nsec);
	fb_stats.pixels += pixels;
	fb_stats.nanos += (unsigned long long)(now.tv_sec - start->tv_sec) * 1000000000ull + (now.tv_nsec - start->tv_nsec);
	if (now.tv_sec - fb_stats.since.tv_sec < 5)
		return;
	struct rusage usage;
	getrusage(RUSAGE_SELF, &usage);
	// frame cpu is the compositor thread from repaint to presented, process cpu all of neuswc over the window
#ifdef __PUREDARWIN__
	const char *path = gpu.flip ? "gles-flip" : gpu.active ? "gles" : "cpu";
#else
	const char *path = "cpu";
#endif
	fprintf(stderr, "ARGON-FB %s presents %lu copied %llu Kpx present %.1f us avg frame cpu %.1f us process cpu %.1f us per frame\n",
	        path, fb_stats.presents, fb_stats.pixels / 1000,
	        fb_stats.presents ? (double)fb_stats.nanos / 1000.0 / (double)fb_stats.presents : 0.0,
	        fb_stats.presents ? (double)fb_stats.frame_cpu_nanos / 1000.0 / (double)fb_stats.presents : 0.0,
	        fb_stats.presents ? (cpu_us(&usage) - cpu_us(&fb_stats.usage)) / (double)fb_stats.presents : 0.0);
	fb_stats.usage = usage;
	fb_stats.presents = 0;
	fb_stats.pixels = fb_stats.nanos = fb_stats.frame_cpu_nanos = 0;
	fb_stats.since = now;
}

#ifdef __PUREDARWIN__
// GL renders, and the damage is read back and copied to the display: no buffer is shared between the display
// and Mesa. ARGON_GFX_READBACK=1 asks for it, and it is the default on a machine with more than one render
// node: there the flip pair's import can be rejected (amdgpu EBUSY, then Mesa aborts) when the display's gpu
// is not the first one. ARGON_GFX_FLIP=1 keeps the flip pair and direct scanout there, to test them
static bool
gpu_read_back_only(void)
{
	static int only = -1;
	int nodes = 0;
	char display_gpu[16], display_node[64];
	const char *gl_node;

	if (only >= 0)
		return only;
	for (int i = 128; i < 136; i++) {
		char path[32];

		snprintf(path, sizeof(path), "/dev/dri/renderD%d", i);
		if (access(path, F_OK) == 0)
			nodes++;
	}
	if (getenv("ARGON_GFX_READBACK")) {
		only = 1;
		return only;
	}
	if (getenv("ARGON_GFX_FLIP") || nodes <= 1) {
		only = 0;
		return only;
	}
	// with several GPUs the flip pair is shared only when GL runs on the GPU that owns it: importing
	// another GPU's pinned scanout buffer is what amdgpu turned down with EBUSY
	gl_node = (!gpu.vtest && swc_fb.backend.renderer) ? wld_gl_renderer_render_node(swc_fb.backend.renderer) : NULL;
	only = !(gl_node && framebuffer_gpu_pci_id(display_gpu, sizeof(display_gpu)) &&
	         wld_gl_pci_render_node(display_gpu, display_node, sizeof(display_node)) &&
	         !strcmp(gl_node, display_node));
	if (only)
		fprintf(stderr, "neuswc: %d render nodes and GL on %s, not on the display's GPU, reading GL frames back\n",
		        nodes, gl_node ? gl_node : "an unknown node");
	else
		fprintf(stderr, "neuswc: %d render nodes, GL is on the display's GPU (%s), sharing its flip pair\n",
		        nodes, gl_node);
	return only;
}
#endif

#ifdef __PUREDARWIN__
// the display's flip pair imported as GL render targets, so frames are composited straight into scanout memory
static void
gpu_try_flip_pair(void)
{
	int fds[2], count;
	uint32_t width, height, pitch;

	gpu.direct_tried = true;
	gpu.flip_renderer_failed = false;
	gpu.flip_busy_streak = 0;
	gpu.flip_acquire_deadline = 0;
	count = framebuffer_scanout_dmabufs(fds, &width, &height, &pitch);
	if (count != 2) {
		fprintf(stderr, "neuswc: the framebuffer did not export its flip pair\n");
		return;
	}
	gpu.flip = width == swc_fb.width && height == swc_fb.height &&
	           wld_gl_set_scanout_dmabufs(swc_fb.backend.renderer, fds, count, width, height, pitch);
	close(fds[0]);
	close(fds[1]);
	if (!gpu.flip) {
		fprintf(stderr, "neuswc: GL could not import the flip pair (%ux%u pitch %u)\n", width, height, pitch);
		return;
	}
	gpu.direct_tried = true;
	gpu.flip_renderer_failed = false;
	gpu.flip_busy_streak = 0;
	// neither buffer has been drawn yet
	pixman_region32_init_rect(&gpu.pending[0], 0, 0, swc_fb.width, swc_fb.height);
	pixman_region32_init_rect(&gpu.pending[1], 0, 0, swc_fb.width, swc_fb.height);
	fprintf(stderr, "neuswc: compositing straight into the display's flip pair\n");
}

// the driver relit the display by itself (a hotplug) with new scanout buffers, so map and import those
static bool
gpu_reattach_flip_pair(void)
{
	uint32_t width = swc_fb.width, height = swc_fb.height;
	uint32_t *pixels;

	if (!framebuffer_reattach(&swc_fb))
		return false;
	if (swc_fb.width != width || swc_fb.height != height) {
		// the cpu path draws from this buffer, it has to match the new size even before a mode switch
		pixels = calloc(swc_fb.height, (size_t)swc_fb.width * sizeof(*pixels));
		if (pixels) {
			free(swc_fb.pixels);
			swc_fb.pixels = pixels;
			swc_fb.pitch = (size_t)swc_fb.width * sizeof(*swc_fb.pixels);
		}
		fprintf(stderr, "neuswc: the display is now %ux%u, the screen keeps %ux%u until a mode switch\n",
		        swc_fb.width, swc_fb.height, width, height);
		return false;
	}
	pixman_region32_fini(&gpu.pending[0]);
	pixman_region32_fini(&gpu.pending[1]);
	gpu.flip = false;
	gpu_try_flip_pair();
	return gpu.flip;
}

static int
gpu_retry_flip(void *data)
{
	(void)data;
	compositor_schedule_present();
	return 0;
}

// the back buffer is busy until the last flip is on screen, and it keeps what it is owed, so a
// present with no new damage a moment later is enough
static void
gpu_retry_flip_later(int ms)
{
	if (!gpu.flip_retry)
		gpu.flip_retry = wl_event_loop_add_timer(swc.event_loop, gpu_retry_flip, NULL);
	if (!gpu.flip_retry || wl_event_source_timer_update(gpu.flip_retry, ms) < 0)
		compositor_damage_all();
}

// every frame's damage goes to both buffers, the back one is repainted over what it still lacks
static bool
gpu_present_flip(struct wld_buffer *buffer, struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                 pixman_region32_t *damage, bool whole, const struct timespec *start)
{
	int back = framebuffer_back_index();
	pixman_region32_t both;
	enum wld_gl_present_result result;
	bool all = whole || buffer->width != swc_fb.width || buffer->height != swc_fb.height;

	if (back < 0) {
		fprintf(stderr, "neuswc: no back buffer to composite into\n");
		return false;
	}
	for (int i = 0; i < 2; i++) {
		if (all)
			pixman_region32_union_rect(&gpu.pending[i], &gpu.pending[i], 0, 0, buffer->width, buffer->height);
		else
			pixman_region32_union(&gpu.pending[i], &gpu.pending[i], damage);
	}
	pixman_region32_init(&both);
	pixman_region32_copy(&both, &gpu.pending[back]);
	if (!pixman_region32_not_empty(&both)) {
		pixman_region32_fini(&both);
		fb_stats_add(0, start);
		return true;
	}
	int acquired = framebuffer_acquire_back(back, false);
	if (acquired <= 0) {
		pixman_region32_fini(&both);
		if (acquired == 0) {
			// Bound retries even when TryAcquire cannot take the presenter's lock.
			if (gpu.flip_acquire_deadline == 0)
				gpu.flip_acquire_deadline = (uint64_t)start->tv_sec * 1000000000ull +
				                            start->tv_nsec + 100000000ull;
			if (clock_gettime_nsec_np(CLOCK_MONOTONIC) >= gpu.flip_acquire_deadline)
				return false;
			gpu.flip_busy_streak = 0;
			gpu_retry_flip_later(2);
			return true;
		}
		return false;
	}
	gpu.flip_acquire_deadline = 0;
	gpu.flip_renderer_failed = false;
	result = wld_gl_present_scanout(swc_fb.backend.renderer, buffer, cursor, cursor_x, cursor_y,
	                                all ? NULL : &both, back);
	const pixman_box32_t *e = pixman_region32_extents(&both);
	unsigned long long pixels = (unsigned long long)(e->x2 - e->x1) * (e->y2 - e->y1);
	pixman_region32_fini(&both);
	if (result == WLD_GL_PRESENT_FAILED) {
		framebuffer_cancel_back(back);
		gpu.flip_renderer_failed = true;
		return false;
	}
	int flipped = framebuffer_flip(back);
	if (flipped == 0) {
		// the display cannot show it now (the panel is off): the buffer keeps its damage, the frame comes again
		framebuffer_cancel_back(back);
		gpu_retry_flip_later(100);
		return true;
	}
	if (flipped < 0) {
		framebuffer_cancel_back(back);
		// Transient busy flips keep the existing pair and retry next frame rather than re-importing buffers.
		if (framebuffer_flip_busy() && ++gpu.flip_busy_streak <= 30) {
			gpu_retry_flip_later(2);
			return true;
		}
		fprintf(stderr, "neuswc: the presenter refused a flip to buffer %d\n", back);
		return false;
	}
	gpu.flip_busy_streak = 0;
	pixman_region32_clear(&gpu.pending[back]);

	fb_stats_add(pixels, start);
	return true;
}

// composite on the GPU: the frame's damage and the cursor's old and new places go to the scanout
// copy, then either the display shows that GPU resource directly or the damaged rows are read back
static bool
gpu_present(struct wld_buffer *buffer, struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
            const struct timespec *start)
{
	pixman_region32_t damage;
	bool whole = !fb_damage.valid || buffer->width != fb_damage.last_width || buffer->height != fb_damage.last_height;
	enum wld_gl_present_result result;

	pixman_region32_init(&damage);
	if (whole)
		pixman_region32_init_rect(&damage, 0, 0, buffer->width, buffer->height);
	else {
		pixman_region32_copy(&damage, &fb_damage.region);
		if (fb_damage.cursor_shown)
			pixman_region32_union_rect(&damage, &damage, fb_damage.cursor_x, fb_damage.cursor_y,
			                           fb_damage.cursor_w, fb_damage.cursor_h);
		if (cursor)
			pixman_region32_union_rect(&damage, &damage, cursor_x, cursor_y, cursor->width, cursor->height);
		pixman_region32_intersect_rect(&damage, &damage, 0, 0, buffer->width, buffer->height);
	}
	fb_damage.valid = false;
	fb_damage.last_width = buffer->width;
	fb_damage.last_height = buffer->height;
	fb_damage.cursor_shown = cursor != NULL;
	if (cursor) {
		fb_damage.cursor_x = cursor_x, fb_damage.cursor_y = cursor_y;
		fb_damage.cursor_w = cursor->width, fb_damage.cursor_h = cursor->height;
	}

	// ARGON_GFX_TRACE / ARGON_GL_TRACE: each GL present's damage and outcome
	static int trace = -1;
	if (trace < 0)
		trace = getenv("ARGON_GFX_TRACE") != NULL || getenv("ARGON_GL_TRACE") != NULL;
	if (trace) {
		const pixman_box32_t *e = pixman_region32_extents(&damage);
		fprintf(stderr, "ARGON-GL present %ux%u damage %d,%d-%d,%d%s\n", buffer->width, buffer->height,
		        e->x1, e->y1, e->x2, e->y2, whole ? " whole" : "");
	}

	if (!gpu.direct_tried && !gpu_read_back_only())
		gpu_try_flip_pair();
	if (gpu.flip) {
		bool ok = gpu_present_flip(buffer, cursor, cursor_x, cursor_y, &damage, whole, start);
		// a refused flip usually means the display was relit, the new pair gets the whole frame
		if (!ok && !gpu.flip_renderer_failed && gpu_reattach_flip_pair())
			ok = gpu_present_flip(buffer, cursor, cursor_x, cursor_y, &damage, true, start);
		pixman_region32_fini(&damage);
		if (!ok)
			gpu_fall_back("flip");
		return true;
	}

	// direct scanout needs the resource id from the driver, the first present finds out
	bool read_back = !gpu.direct && gpu.direct_tried;
	if (read_back && buffer->width == swc_fb.width && buffer->height == swc_fb.height)
		result = wld_gl_present_damage(swc_fb.backend.renderer, buffer, cursor, cursor_x, cursor_y, whole ? NULL : &damage,
		                               swc_fb.pixels, swc_fb.pitch);
	else
		result = wld_gl_present_damage(swc_fb.backend.renderer, buffer, cursor, cursor_x, cursor_y, whole ? NULL : &damage,
		                               NULL, 0);
	if (trace)
		fprintf(stderr, "ARGON-GL rendered, result %d\n", result);
	if (result == WLD_GL_PRESENT_FAILED) {
		pixman_region32_fini(&damage);
		gpu_fall_back("present");
		return true;
	}

	if (!gpu.direct_tried) {
		// reading back skips direct scanout too, see gpu_read_back_only
		uint32_t resource = gpu_read_back_only() ? 0 : wld_gl_scanout_resource(swc_fb.backend.renderer);

		gpu.direct_tried = true;
	gpu.flip_renderer_failed = false;
	gpu.flip_busy_streak = 0;
		gpu.direct = resource && framebuffer_set_scanout_resource(resource, buffer->width, buffer->height);
		fprintf(stderr, "neuswc: %s\n", gpu.direct ? "scanning out the GL composite directly"
		                                          : "no direct scanout, reading the damage back");
		if (!gpu.direct) {
			// this frame went only to the GPU, so read the whole of the next one back
			fb_damage.last_width = 0;
			compositor_damage_all();
		}
	}

	pixman_box32_t *extents = pixman_region32_extents(&damage);
	bool any = pixman_region32_not_empty(&damage);
	bool ok = true;

	if (result == WLD_GL_PRESENT_ON_GPU && gpu.direct && any)
		ok = framebuffer_present_rect(extents->x1, extents->y1, extents->x2 - extents->x1, extents->y2 - extents->y1);
	else if (result == WLD_GL_PRESENT_READ_BACK && any) {
		swc_fb.damage_y1 = extents->y1;
		swc_fb.damage_y2 = extents->y2;
		ok = framebuffer_present(&swc_fb);
	}
	fb_stats_add(any ? (unsigned long long)(extents->x2 - extents->x1) * (extents->y2 - extents->y1) : 0, start);
	pixman_region32_fini(&damage);
	if (!ok)
		gpu_fall_back("scanout");
	return true;
}
#endif

#ifdef __PUREDARWIN__
// display i's flip pair imported as GL render targets, as gpu_try_flip_pair does for the first display
static void
extra_try_flip_pair(int i)
{
	int fds[2];
	uint32_t width, height, pitch;

	extra[i].flip_tried = true;
	if (gpu_read_back_only() || i + 1 >= WLD_GL_MAX_OUTPUTS)
		return;
	if (framebuffer_extra_scanout_dmabufs(i, fds, &width, &height, &pitch) != 2) {
		fprintf(stderr, "neuswc: display %d did not export its flip pair, reading its frames back\n", i + 1);
		return;
	}
	extra[i].flip = width == extra[i].width && height == extra[i].height &&
	                wld_gl_set_output_dmabufs(swc_fb.backend.renderer, i + 1, fds, 2, width, height, pitch);
	close(fds[0]);
	close(fds[1]);
	if (!extra[i].flip) {
		fprintf(stderr, "neuswc: GL could not import display %d's flip pair (%ux%u pitch %u)\n", i + 1, width, height,
		        pitch);
		return;
	}
	pixman_region32_init_rect(&extra[i].pending[0], 0, 0, extra[i].width, extra[i].height);
	pixman_region32_init_rect(&extra[i].pending[1], 0, 0, extra[i].width, extra[i].height);
	fprintf(stderr, "neuswc: compositing straight into display %d's flip pair\n", i + 1);
}

static void
extra_drop_flip_pair(int i)
{
	if (!extra[i].flip)
		return;
	extra[i].flip = false;
	pixman_region32_fini(&extra[i].pending[0]);
	pixman_region32_fini(&extra[i].pending[1]);
	wld_gl_set_output_dmabufs(swc_fb.backend.renderer, i + 1, NULL, 0, 0, 0, 0);
	// the cpu path writes buffer 0, so that one goes back on screen
	framebuffer_extra_flip(i, 0);
}

// the CPU composites from now on, every extra display gets its own buffer back
static void
extra_drop_flip_pairs(void)
{
	for (int i = 0; i < nextra; i++) {
		extra_drop_flip_pair(i);
		extra[i].flip_tried = true;
	}
}

// the frame's damage on display i, plus where the cursor was and is, NULL damage when all of it changed
static bool
extra_damage(int i, struct wld_buffer *buffer, struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
             pixman_region32_t *damage)
{
	bool whole = !fb_damage.valid || buffer->width != extra[i].last_width || buffer->height != extra[i].last_height;

	if (whole)
		pixman_region32_init_rect(damage, 0, 0, buffer->width, buffer->height);
	else {
		pixman_region32_init(damage);
		pixman_region32_copy(damage, &fb_damage.region);
		if (extra[i].cursor_shown)
			pixman_region32_union_rect(damage, damage, extra[i].cursor_x, extra[i].cursor_y,
			                           extra[i].cursor_w, extra[i].cursor_h);
		if (cursor)
			pixman_region32_union_rect(damage, damage, cursor_x, cursor_y, cursor->width, cursor->height);
		pixman_region32_intersect_rect(damage, damage, 0, 0, buffer->width, buffer->height);
	}
	fb_damage.valid = false;
	extra[i].last_width = buffer->width;
	extra[i].last_height = buffer->height;
	extra[i].cursor_shown = cursor != NULL;
	if (cursor) {
		extra[i].cursor_x = cursor_x, extra[i].cursor_y = cursor_y;
		extra[i].cursor_w = cursor->width, extra[i].cursor_h = cursor->height;
	}
	return whole;
}

// composites display i's damage straight into its back buffer on the GPU and flips it, nothing
// passes through the CPU
static bool
extra_present_flip(int i, struct wld_buffer *buffer, struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                   pixman_region32_t *damage)
{
	int back = framebuffer_extra_back_index(i);
	pixman_region32_t owed;

	if (back < 0 || buffer->width != extra[i].width || buffer->height != extra[i].height)
		return false;
	for (int b = 0; b < 2; b++)
		pixman_region32_union(&extra[i].pending[b], &extra[i].pending[b], damage);
	if (!pixman_region32_not_empty(&extra[i].pending[back]))
		return true;
	// the last flip has to be on screen before the buffer it replaced is drawn into
	if (!framebuffer_extra_acquire_back(i, back))
		return true;
	pixman_region32_init(&owed);
	pixman_region32_copy(&owed, &extra[i].pending[back]);
	enum wld_gl_present_result result = wld_gl_present_output(swc_fb.backend.renderer, i + 1, buffer, cursor,
	                                                          cursor_x, cursor_y, &owed, back);
	pixman_region32_fini(&owed);
	if (result == WLD_GL_PRESENT_FAILED || !framebuffer_extra_flip(i, back))
		return false;
	pixman_region32_clear(&extra[i].pending[back]);
	return true;
}
#endif

static bool
fb_present_extra(int i, struct wld_buffer *buffer, int32_t origin_x, int32_t origin_y)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;
	struct wld_buffer *cursor = NULL;
	int32_t cursor_x = 0, cursor_y = 0;
	uint32_t width, height;
	bool cursor_mapped = false;

	if (!buffer || !extra[i].pixels)
		return false;
	if (pointer && pointer->cursor.view.buffer && !fb_cursor_hidden) {
		cursor = pointer->cursor.buffer;
		cursor_x = pointer->cursor.view.geometry.x - origin_x;
		cursor_y = pointer->cursor.view.geometry.y - origin_y;
	}
	width = buffer->width < extra[i].width ? buffer->width : extra[i].width;
	height = buffer->height < extra[i].height ? buffer->height : extra[i].height;
#ifdef __PUREDARWIN__
	if (gpu.active) {
		pixman_region32_t damage;
		bool whole = extra_damage(i, buffer, cursor, cursor_x, cursor_y, &damage);

		if (!extra[i].flip_tried)
			extra_try_flip_pair(i);
		if (extra[i].flip) {
			bool ok = extra_present_flip(i, buffer, cursor, cursor_x, cursor_y, &damage);

			if (ok) {
				pixman_region32_fini(&damage);
				return true;
			}
			fprintf(stderr, "neuswc: display %d's flip pair failed, reading its frames back\n", i + 1);
			extra_drop_flip_pair(i);
			whole = true;
		}
		// only the damage is read back, and only rows that changed are written to the display
		bool ok = wld_gl_present_damage(swc_fb.backend.renderer, buffer, cursor, cursor_x, cursor_y,
		                                whole ? NULL : &damage, extra[i].pixels, extra[i].pitch) != WLD_GL_PRESENT_FAILED;
		pixman_region32_fini(&damage);
		return ok && framebuffer_extra_present(i, extra[i].pixels, extra[i].pitch, width, height);
	}
#endif
	if (!wld_map(buffer))
		return false;
	if (cursor)
		cursor_mapped = wld_map(cursor);
	for (uint32_t y = 0; y < height; y++) {
		const uint32_t *source = (const uint32_t *)((uint8_t *)buffer->map + (size_t)y * buffer->pitch);
		uint32_t *destination = (uint32_t *)((uint8_t *)extra[i].pixels + (size_t)y * extra[i].pitch);

		for (uint32_t x = 0; x < width; x++) {
			uint32_t pixel = source[x];
			int32_t cx = (int32_t)x - cursor_x, cy = (int32_t)y - cursor_y;

			if (cursor_mapped && cx >= 0 && cy >= 0 && (uint32_t)cx < cursor->width &&
			    (uint32_t)cy < cursor->height)
				pixel = blend(pixel, *(uint32_t *)((uint8_t *)cursor->map + (size_t)cy * cursor->pitch +
				                                   (size_t)cx * 4));
			destination[x] = pixel;
		}
	}
	if (cursor_mapped)
		wld_unmap(cursor);
	wld_unmap(buffer);
	return framebuffer_extra_present(i, extra[i].pixels, extra[i].pitch, width, height);
}

bool
fb_present(struct wld_buffer *buffer, int32_t origin_x, int32_t origin_y)
{
	struct timespec present_start;
	clock_gettime(CLOCK_MONOTONIC, &present_start);
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;
	struct wld_buffer *cursor = NULL;
	int32_t cursor_x = 0, cursor_y = 0;
	uint32_t width, height, x, y;
	bool cursor_mapped = false;

	// the first display sits at the origin, the others are found by where their screen starts
	for (int i = 0; i < nextra; i++) {
		if (extra[i].screen && extra[i].screen->base.geometry.x == origin_x &&
		    extra[i].screen->base.geometry.y == origin_y && (origin_x != 0 || origin_y != 0))
			return fb_present_extra(i, buffer, origin_x, origin_y);
	}

	#ifdef __PUREDARWIN__
	if (gpu.active) {
		if (!buffer) return false;
		if (pointer && pointer->cursor.view.buffer && !fb_cursor_hidden) {
			cursor = pointer->cursor.buffer;
			cursor_x = pointer->cursor.view.geometry.x - origin_x;
			cursor_y = pointer->cursor.view.geometry.y - origin_y;
		#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
			if (fb_hardware_cursor_active())
				cursor = NULL;
		#endif
		}
		return gpu_present(buffer, cursor, cursor_x, cursor_y, &present_start);
	}
	#endif

	if (!buffer || !wld_map(buffer)) {
		return false;
	}
	if (pointer && pointer->cursor.view.buffer && !fb_cursor_hidden) {
		cursor = pointer->cursor.buffer;
		cursor_x = pointer->cursor.view.geometry.x - origin_x;
		cursor_y = pointer->cursor.view.geometry.y - origin_y;
	#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
		if (fb_hardware_cursor_active())
			cursor = NULL;
	#endif
		if (cursor)
			cursor_mapped = wld_map(cursor);
	}

	width = buffer->width < swc_fb.width ? buffer->width : swc_fb.width;
	height = buffer->height < swc_fb.height ? buffer->height : swc_fb.height;
	if (width != swc_fb.width || height != swc_fb.height) {
		memset(swc_fb.pixels, 0, swc_fb.height * swc_fb.pitch);
	}

	// only the frame's damage and where the cursor was and is now, when the screen is otherwise unchanged
	pixman_region32_t copy;
	bool partial = fb_damage.valid && getenv("SWC_FULL_PRESENT") == NULL &&
	               width == fb_damage.last_width && height == fb_damage.last_height &&
	               width == swc_fb.width && height == swc_fb.height;

	pixman_region32_init(&copy);
	if (partial) {
		pixman_region32_copy(&copy, &fb_damage.region);
		if (fb_damage.cursor_shown)
			pixman_region32_union_rect(&copy, &copy, fb_damage.cursor_x, fb_damage.cursor_y,
			                           fb_damage.cursor_w, fb_damage.cursor_h);
		if (cursor_mapped)
			pixman_region32_union_rect(&copy, &copy, cursor_x, cursor_y, cursor->width, cursor->height);
		pixman_region32_intersect_rect(&copy, &copy, 0, 0, width, height);
	} else {
		pixman_region32_init_rect(&copy, 0, 0, width, height);
	}
	fb_damage.valid = false;
	fb_damage.last_width = width;
	fb_damage.last_height = height;
	fb_damage.cursor_shown = cursor_mapped;
	if (cursor_mapped) {
		fb_damage.cursor_x = cursor_x, fb_damage.cursor_y = cursor_y;
		fb_damage.cursor_w = cursor->width, fb_damage.cursor_h = cursor->height;
	}

	int nboxes;
	pixman_box32_t *boxes = pixman_region32_rectangles(&copy, &nboxes);
	pixman_box32_t *extents = pixman_region32_extents(&copy);

	swc_fb.damage_y1 = nboxes ? (uint32_t)extents->y1 : 0;
	swc_fb.damage_y2 = nboxes ? (uint32_t)extents->y2 : 0;
	if (!partial)
		swc_fb.damage_y1 = swc_fb.damage_y2 = 0;
	for (int i = 0; i < nboxes; i++)
	for (y = (uint32_t)boxes[i].y1; y < (uint32_t)boxes[i].y2; ++y) {
		uint32_t *source = (uint32_t *)((uint8_t *)buffer->map +
		                                (size_t)y * buffer->pitch);
		uint32_t *destination = (uint32_t *)((uint8_t *)swc_fb.pixels +
		                                     (size_t)y * swc_fb.pitch);
		for (x = (uint32_t)boxes[i].x1; x < (uint32_t)boxes[i].x2; ++x) {
			uint32_t pixel = source[x];
			int32_t cx = (int32_t)x - cursor_x;
			int32_t cy = (int32_t)y - cursor_y;
			if (cursor_mapped && cx >= 0 && cy >= 0 &&
			    (uint32_t)cx < cursor->width && (uint32_t)cy < cursor->height) {
				uint32_t foreground = *(uint32_t *)((uint8_t *)cursor->map +
				    (size_t)cy * cursor->pitch + (size_t)cx * 4);
				pixel = blend(pixel, foreground);
			}
			destination[x] = pixel;
		}
	}
	unsigned long long copied = 0;
	for (int i = 0; i < nboxes; i++)
		copied += (unsigned long long)(boxes[i].x2 - boxes[i].x1) * (unsigned long long)(boxes[i].y2 - boxes[i].y1);
	pixman_region32_fini(&copy);
	if (cursor_mapped) {
		wld_unmap(cursor);
	}
	wld_unmap(buffer);
	bool ok = (partial && nboxes == 0) || framebuffer_present(&swc_fb);
	fb_stats_add(copied, &present_start);
	return ok;
}
