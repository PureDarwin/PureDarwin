#include "fb.h"
#include "util.h"

#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdarg.h>
#include <sys/fileport.h>

// the display path, on stderr and the serial console, so a machine with no picture still says it
static void
fb_note(const char *format, ...)
{
	char line[256];
	va_list ap;

	va_start(ap, format);
	vsnprintf(line, sizeof(line), format, ap);
	va_end(ap);
	fputs(line, stderr);
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	if (fd >= 0) {
		write(fd, line, strlen(line));
		close(fd);
	}
}

enum {
	kIOFBGetPixelInformationSelector = 1,
	kIOFBGetCurrentDisplayModeSelector = 2,
	kIOFBSetDisplayModeSelector = 4,
	kIOFBGetDisplayModeCountSelector = 6,
	kIOFBGetDisplayModesSelector = 7,
	kIOFBVRAMMemory = 110,
	kIOFBSystemAperture = 0,
	kIOFBPresentSelector = 11,
};

struct pixel_information {
	uint32_t bytes_per_row;
	uint32_t bytes_per_plane;
	uint32_t bits_per_pixel;
	uint32_t pixel_type;
	uint32_t component_count;
	uint32_t bits_per_component;
	uint32_t component_masks[16];
	char pixel_format[64];
	uint32_t flags;
	uint32_t active_width;
	uint32_t active_height;
	uint32_t reserved[2];
};

// IOVirtIOGPU's 3D user client (IOVirtIOGPU3DShared.h), for scanning out a GPU resource directly
#define VIRTIO_GPU_3D_CONNECT_TYPE 0x76697267 /* 'virg' */
enum {
	kPDGPU_Present = 11,
	kPDGPU_SetScanoutResource = 14,
};

static struct {
	io_connect_t connection;
	bool opened, available;
	uint32_t resource;
} gpu_scanout;

static struct {
	mach_port_t master_port;
	io_service_t service;
	io_connect_t connection;
	mach_vm_address_t memory;
	mach_vm_size_t memory_length;
	uint32_t pitch;
	uint32_t bits_per_pixel;
	uint32_t *previous_pixels;
	bool previous_valid;
	// a presenter (PDDRMFramebuffer): two scanout buffers flipped at vblank
	io_connect_t presenter;
	mach_vm_address_t buffers[2];
	// rows each buffer still lacks, empty when y1 >= y2
	uint32_t pending_y1[2], pending_y2[2];
	mach_vm_size_t buffer_lengths[2];
	uint32_t *previous_buffer[2];
	bool previous_buffer_valid[2];
	bool fileport_presenter;
	bool clean_cpu_scanout;
	bool flip_busy;
	int front;
} darwin_fb;

enum {
	kPresenterType = 'pdpf',
	kPresenterGetInfo = 0,
	kPresenterFlip = 1,
	kPresenterExport = 2,
	kPresenterExportFileport = 3,
	kPresenterAcquire = 4,
	kPresenterCancel = 5,
	// PDDRMFramebuffer's hardware cursor: an image (width, height, pixels) and a position
	kPresenterCursorImage = 6,
	kPresenterCursorMove = 7,
	kPresenterTryAcquire = 8,
};

static void close_presenter(void);
static void unmap_presenter_buffers(void);

// a framebuffer that can page flip hands out a second buffer, frames then go
// to the one not on screen and flip at vblank instead of tearing
static void
open_presenter(struct swc_fb *fb)
{
	uint64_t info[4];
	uint32_t count = 4;
	int i;

	if (darwin_fb.bits_per_pixel != 32 ||
	    IOServiceOpen(darwin_fb.service, mach_task_self(), kPresenterType,
	                  &darwin_fb.presenter) != KERN_SUCCESS) {
		darwin_fb.presenter = 0;
		return;
	}
	if (IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterGetInfo, NULL, 0,
	                              info, &count) != KERN_SUCCESS || count < 4 ||
	    info[0] != fb->width || info[1] != fb->height || info[3] < 2)
		goto fail;
	darwin_fb.front = 0;
	for (i = 0; i < 2; i++) {
		if (IOConnectMapMemory64(darwin_fb.presenter, i, mach_task_self(),
		                         &darwin_fb.buffers[i], &darwin_fb.buffer_lengths[i],
		                         kIOMapAnywhere) != KERN_SUCCESS ||
		    darwin_fb.buffer_lengths[i] < (size_t)info[2] * fb->height)
			goto gpu_only;
		darwin_fb.previous_buffer[i] = malloc((size_t)fb->width * fb->height * sizeof(uint32_t));
		if (!darwin_fb.previous_buffer[i]) goto gpu_only;
		darwin_fb.previous_buffer_valid[i] = false;
		darwin_fb.pending_y1[i] = 0;
		darwin_fb.pending_y2[i] = fb->height;
	}
	darwin_fb.pitch = (uint32_t)info[2];
	fb_note("neuswc: page flipping through the framebuffer's presenter\n");
	return;
gpu_only:
	// An exported GPU buffer need not have a CPU aperture. Keep the
	// presenter available to the DMA-BUF path and use the legacy aperture
	// if GL cannot import the pair.
	unmap_presenter_buffers();
	return;
fail:
	close_presenter();
}

static void
unmap_presenter_buffers(void)
{
	int i;

	for (i = 0; i < 2; i++) {
		if (darwin_fb.buffers[i])
			IOConnectUnmapMemory64(darwin_fb.presenter, i, mach_task_self(), darwin_fb.buffers[i]);
		free(darwin_fb.previous_buffer[i]);
		darwin_fb.buffers[i] = 0;
		darwin_fb.previous_buffer[i] = NULL;
	}
}

static void
close_presenter(void)
{
	unmap_presenter_buffers();
	if (darwin_fb.presenter)
		IOServiceClose(darwin_fb.presenter);
	darwin_fb.presenter = 0;
	darwin_fb.fileport_presenter = false;
}

// draws the frame into the buffer off screen, then flips it in at vblank. Each
// buffer remembers its own last contents, so only rows that differ are copied.
static bool
present_flipped(struct swc_fb *fb)
{
	int back = 1 - darwin_fb.front;
	uint32_t *previous = darwin_fb.previous_buffer[back];
	uint8_t *base = (uint8_t *)(uintptr_t)darwin_fb.buffers[back];
	uint32_t y;
	uint32_t first_row = 0, end_row = fb->height;
	bool damaged = fb->damage_y1 < fb->damage_y2;
	int i;

	// this frame's damage is owed to both buffers until each is written and flipped
	for (i = 0; i < 2 && damaged; i++) {
		if (darwin_fb.pending_y1[i] >= darwin_fb.pending_y2[i]) {
			darwin_fb.pending_y1[i] = fb->damage_y1;
			darwin_fb.pending_y2[i] = fb->damage_y2;
			continue;
		}
		if (fb->damage_y1 < darwin_fb.pending_y1[i]) darwin_fb.pending_y1[i] = fb->damage_y1;
		if (fb->damage_y2 > darwin_fb.pending_y2[i]) darwin_fb.pending_y2[i] = fb->damage_y2;
	}
	// a flip can return before its vblank, the back buffer may be on screen until then
	if (framebuffer_acquire_back(back, true) == 0)
		return true;
	if (darwin_fb.previous_buffer_valid[back] && damaged) {
		first_row = darwin_fb.pending_y1[back];
		end_row = darwin_fb.pending_y2[back];
		if (end_row > fb->height) end_row = fb->height;
	}

	for (y = first_row; y < end_row; ++y) {
		const uint32_t *src = (const uint32_t *)((uint8_t *)fb->pixels + (size_t)y * fb->pitch);
		uint32_t *row_previous = previous + (size_t)y * fb->width;
		uint32_t first = 0, end = fb->width;
		if (darwin_fb.previous_buffer_valid[back]) {
			if (!memcmp(row_previous, src, (size_t)fb->width * 4)) continue;
			while (first < end && row_previous[first] == src[first]) first++;
			while (end > first && row_previous[end - 1] == src[end - 1]) end--;
		}
		uint8_t *dst = base + (size_t)y * darwin_fb.pitch + (size_t)first * 4;
		size_t bytes = (size_t)(end - first) * 4;
		memcpy(dst, src + first, bytes);
#if defined(__aarch64__) || defined(__arm64__)
		// The SC8280XP DPU fetches from DRAM without snooping CPU caches.
		if (darwin_fb.clean_cpu_scanout) {
			uintptr_t limit = (uintptr_t)dst + bytes;
			for (uintptr_t line = (uintptr_t)dst & ~(uintptr_t)63; line < limit; line += 64)
				__asm__ volatile("dc cvac, %0" :: "r"(line) : "memory");
		}
#endif
		memcpy(row_previous + first, src + first, (size_t)(end - first) * 4);
	}
	darwin_fb.previous_buffer_valid[back] = true;
	// A back buffer can already contain the requested frame while the
	// visible buffer still contains the preceding frame (A -> B -> A).
#if defined(__i386__) || defined(__x86_64__)
	__asm__ volatile("sfence" ::: "memory");
#elif defined(__aarch64__) || defined(__arm64__)
	__asm__ volatile("dsb sy" ::: "memory");
#else
	__sync_synchronize();
#endif
	uint64_t in = (uint64_t)back, out[2];
	uint32_t count = 2;
	if (IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterFlip, &in, 1, out, &count) != KERN_SUCCESS)
		return false;
	darwin_fb.front = back;
	darwin_fb.pending_y1[back] = darwin_fb.pending_y2[back] = 0;
	return true;
}

#include <CoreFoundation/CoreFoundation.h>

// the firmware framebuffer marks itself once the gpu driver has given up, so waiting longer is pointless
static bool
gpu_driver_gave_up(void)
{
	io_iterator_t iterator;
	io_service_t service;
	CFMutableDictionaryRef matching = IOServiceMatching("IOGOPFramebuffer");
	bool gave_up = false;

	if (!matching || IOServiceGetMatchingServices(darwin_fb.master_port, matching, &iterator) != KERN_SUCCESS)
		return false;
	while ((service = IOIteratorNext(iterator)) != IO_OBJECT_NULL) {
		CFTypeRef value = IORegistryEntryCreateCFProperty(service, CFSTR("PDDRMGaveUp"), kCFAllocatorDefault, 0);

		if (value == kCFBooleanTrue)
			gave_up = true;
		if (value)
			CFRelease(value);
		IOObjectRelease(service);
	}
	IOObjectRelease(iterator);
	return gave_up;
}

static bool
display_flag(io_service_t service, CFStringRef key, bool *value)
{
	CFTypeRef property = IORegistryEntryCreateCFProperty(service, key, kCFAllocatorDefault, 0);

	if (!property)
		return false;
	*value = property == kCFBooleanTrue;
	CFRelease(property);
	return true;
}

// how sure the driver is that a monitor is behind the framebuffer: 3 a connected built-in panel,
// 2 a connected display that answered with an EDID, 1 a driver that does not say or a display with no
// EDID, 0 an output the driver says is not connected. On a machine with two gpus the one with the
// monitor gets the desktop, not just the first one found
static int
display_score(io_service_t service)
{
	bool connected, edid = false, internal = false;

	if (!display_flag(service, CFSTR("PDDisplayConnected"), &connected))
		return 1;
	display_flag(service, CFSTR("PDDisplayEDID"), &edid);
	display_flag(service, CFSTR("PDDisplayInternal"), &internal);
	if (!connected)
		return 0;
	if (internal)
		return 3;
	return edid ? 2 : 1;
}

// opens the framebuffer most likely to have a monitor, the first found among equals, that accepts,
// one left behind by a replaced driver refuses. SWC_FRAMEBUFFER_PICK=first takes the first as before
#define FB_MAX_CANDIDATES 16
static io_service_t
open_framebuffer(io_connect_t *connection)
{
	const char *pick = getenv("SWC_FRAMEBUFFER_PICK");
	bool ranked = !pick || strcmp(pick, "first") != 0;
	io_service_t service;
	const char *framebuffer_class = getenv("SWC_FRAMEBUFFER_CLASS");
	if (!framebuffer_class || !*framebuffer_class)
		framebuffer_class = "IOFramebuffer";

	// the same choice with Apple's IOKitLib: a gpu driver's framebuffer before the firmware's
	const char *wait = getenv("SWC_WAIT_HW_FB");
	int wait_left = wait ? atoi(wait) : 0;
	for (int pass = 0; pass < 2; pass++) {
		io_iterator_t iterator;
		CFMutableDictionaryRef matching = IOServiceMatching(framebuffer_class);

		io_service_t candidates[FB_MAX_CANDIDATES];
		int scores[FB_MAX_CANDIDATES], count = 0;

		if (!matching || IOServiceGetMatchingServices(darwin_fb.master_port, matching, &iterator) != KERN_SUCCESS)
			return IO_OBJECT_NULL;
		while ((service = IOIteratorNext(iterator)) != IO_OBJECT_NULL) {
			io_name_t name = "";
			IOObjectGetClass(service, name);
			bool boot = !strcmp(name, "IOGOPFramebuffer") || !strcmp(name, "IOBootFramebuffer");

			if (boot != (pass == 1) || count == FB_MAX_CANDIDATES) {
				IOObjectRelease(service);
				continue;
			}
			// the registry order, then the best score first and the registry order among equals
			int score = ranked ? display_score(service) : 1, at = count;
			while (at > 0 && scores[at - 1] < score) {
				candidates[at] = candidates[at - 1];
				scores[at] = scores[at - 1];
				at--;
			}
			candidates[at] = service;
			scores[at] = score;
			count++;
			if (pass == 0 && ranked)
				fb_note("neuswc: %s has display score %d\n", name, score);
		}
		IOObjectRelease(iterator);
		service = IO_OBJECT_NULL;
		for (int i = 0; i < count; i++) {
			if (service == IO_OBJECT_NULL) {
				io_name_t name = "";
				IOObjectGetClass(candidates[i], name);
				kern_return_t kr = IOServiceOpen(candidates[i], mach_task_self(), 0, connection);
				fb_note("neuswc: %s %s (0x%x)\n", name, kr == KERN_SUCCESS ? "opened" : "refused", kr);
				if (kr == KERN_SUCCESS) {
					service = candidates[i];
					continue;
				}
			}
			IOObjectRelease(candidates[i]);
		}
		if (service != IO_OBJECT_NULL)
			return service;
		if (pass == 0 && wait_left > 0 && gpu_driver_gave_up()) {
			fb_note("neuswc: the gpu driver gave up, using the firmware framebuffer\n");
			wait_left = 0;
		}
		if (pass == 0 && wait_left-- > 0) {
			if (wait_left % 5 == 4)
				fb_note("neuswc: waiting for a gpu driver's framebuffer\n");
			sleep(1);
			pass = -1;
		}
	}
	return IO_OBJECT_NULL;
}

// the other displays' framebuffers, a screen each to the right of the first, drawn by copying on the cpu
#define FB_MAX_EXTRA 7
static struct {
	io_service_t service;
	io_connect_t connection;
	mach_vm_address_t memory;
	mach_vm_size_t length;
	uint32_t width, height, pitch;
	// what the cpu last wrote, so only changed spans go to the display and it is never read
	uint32_t *previous;
	bool previous_valid;
	// the display's own presenter, for a GL compositor that draws into its flip pair
	io_connect_t presenter;
	bool presenter_tried;
	int front;
} extra_fb[FB_MAX_EXTRA];
static int extra_count;

// maps a display's framebuffer at its current mode, 32 bpp only
static bool
map_extra(int i)
{
	uint64_t mode[2];
	uint32_t mode_count = 2;
	uint64_t query[3];
	struct pixel_information info;
	size_t info_size = sizeof(info);

	if (IOConnectCallScalarMethod(extra_fb[i].connection, kIOFBGetCurrentDisplayModeSelector,
	                              NULL, 0, mode, &mode_count) != KERN_SUCCESS || mode_count < 2)
		return false;
	query[0] = mode[0];
	query[1] = mode[1];
	query[2] = kIOFBSystemAperture;
	memset(&info, 0, sizeof(info));
	if (IOConnectCallMethod(extra_fb[i].connection, kIOFBGetPixelInformationSelector, query, 3,
	                        NULL, 0, NULL, NULL, &info, &info_size) != KERN_SUCCESS ||
	    info.bits_per_pixel != 32 || !info.active_width || !info.active_height)
		return false;
	if (IOConnectMapMemory64(extra_fb[i].connection, kIOFBVRAMMemory, mach_task_self(),
	                         &extra_fb[i].memory, &extra_fb[i].length, kIOMapAnywhere) != KERN_SUCCESS)
		return false;
	if ((size_t)info.active_height * info.bytes_per_row > extra_fb[i].length) {
		IOConnectUnmapMemory64(extra_fb[i].connection, kIOFBVRAMMemory, mach_task_self(), extra_fb[i].memory);
		extra_fb[i].memory = 0;
		return false;
	}
	extra_fb[i].width = info.active_width;
	extra_fb[i].height = info.active_height;
	extra_fb[i].pitch = info.bytes_per_row;
	return true;
}

// every other hardware framebuffer, in the order its driver made them, ARGON_ONE_DISPLAY=1 keeps to the first
static void
open_extra_framebuffers(void)
{
	io_iterator_t iterator;
	io_service_t service;
	io_name_t name = "";

	IOObjectGetClass(darwin_fb.service, name);
	if (getenv("ARGON_ONE_DISPLAY") || !strcmp(name, "IOGOPFramebuffer") || !strcmp(name, "IOBootFramebuffer"))
		return;
	CFMutableDictionaryRef matching = IOServiceMatching("IOFramebuffer");
	if (!matching || IOServiceGetMatchingServices(darwin_fb.master_port, matching, &iterator) != KERN_SUCCESS)
		return;
	while ((service = IOIteratorNext(iterator)) != IO_OBJECT_NULL && extra_count < FB_MAX_EXTRA) {
		int i = extra_count;

		IOObjectGetClass(service, name);
		// one kernel object has one port name in a task, so the first display compares equal
		if (service == darwin_fb.service || !strcmp(name, "IOGOPFramebuffer") ||
		    !strcmp(name, "IOBootFramebuffer") ||
		    IOServiceOpen(service, mach_task_self(), 0, &extra_fb[i].connection) != KERN_SUCCESS) {
			IOObjectRelease(service);
			continue;
		}
		extra_fb[i].service = service;
		if (!map_extra(i)) {
			fb_note("neuswc: %s has no usable mode, left out\n", name);
			IOServiceClose(extra_fb[i].connection);
			IOObjectRelease(service);
			memset(&extra_fb[i], 0, sizeof(extra_fb[i]));
			continue;
		}
		fb_note("neuswc: display %d is %s, %ux%u\n", i + 1, name, extra_fb[i].width, extra_fb[i].height);
		extra_count++;
	}
	if (service != IO_OBJECT_NULL)
		IOObjectRelease(service);
	IOObjectRelease(iterator);
}

int
framebuffer_extra_count(void)
{
	return extra_count;
}

// a premultiplied ARGB8888 image with a tight pitch for the presenter's hardware cursor, NULL for
// none; false when there is no presenter or it has no cursor
bool
framebuffer_cursor_image(const uint32_t *pixels, uint32_t width, uint32_t height)
{
	uint64_t in[2] = { pixels ? width : 0, pixels ? height : 0 };

	if (!darwin_fb.presenter)
		return false;
	return IOConnectCallMethod(darwin_fb.presenter, kPresenterCursorImage, in, 2,
	                           pixels, pixels ? (size_t)width * height * 4 : 0,
	                           NULL, NULL, NULL, NULL) == KERN_SUCCESS;
}

// the cursor image's top left on the first display, which may be partly off it
bool
framebuffer_is_virtio_gpu(void)
{
	io_name_t name = "";

	return darwin_fb.service && IOObjectGetClass(darwin_fb.service, name) == KERN_SUCCESS &&
	       strcmp(name, "IOVirtIOGPU") == 0;
}

bool
framebuffer_cursor_move(int32_t x, int32_t y)
{
	uint64_t in[2] = { (uint64_t)(int64_t)x, (uint64_t)(int64_t)y };

	if (!darwin_fb.presenter)
		return false;
	return IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterCursorMove, in, 2,
	                                 NULL, NULL) == KERN_SUCCESS;
}

bool
framebuffer_extra_size(int i, uint32_t *width, uint32_t *height)
{
	if (i < 0 || i >= extra_count || !extra_fb[i].memory)
		return false;
	*width = extra_fb[i].width;
	*height = extra_fb[i].height;
	return true;
}

// a frame for display i, rows of 32-bit pixels copied into its framebuffer. Rows are compared with
// what was written last in ordinary memory and only the changed span of each row is written, the
// framebuffer itself is never read
bool
framebuffer_extra_present(int i, const uint32_t *pixels, size_t pitch, uint32_t width, uint32_t height)
{
	if (i < 0 || i >= extra_count || !extra_fb[i].memory)
		return false;
	if (width > extra_fb[i].width)
		width = extra_fb[i].width;
	if (height > extra_fb[i].height)
		height = extra_fb[i].height;
	if (!extra_fb[i].previous) {
		extra_fb[i].previous = malloc((size_t)extra_fb[i].width * extra_fb[i].height * 4);
		extra_fb[i].previous_valid = false;
	}
	uint32_t *shadow = extra_fb[i].previous;
	bool valid = shadow && extra_fb[i].previous_valid;
	for (uint32_t y = 0; y < height; y++) {
		const uint32_t *src = (const uint32_t *)((const uint8_t *)pixels + (size_t)y * pitch);
		uint32_t *row_previous = shadow ? shadow + (size_t)y * extra_fb[i].width : NULL;
		uint32_t first = 0, end = width;

		if (valid) {
			if (!memcmp(row_previous, src, (size_t)width * 4))
				continue;
			while (first < end && row_previous[first] == src[first]) first++;
			while (end > first && row_previous[end - 1] == src[end - 1]) end--;
		}
		memcpy((uint8_t *)(uintptr_t)extra_fb[i].memory + (size_t)y * extra_fb[i].pitch + (size_t)first * 4,
		       src + first, (size_t)(end - first) * 4);
		if (row_previous)
			memcpy(row_previous + first, src + first, (size_t)(end - first) * 4);
	}
	extra_fb[i].previous_valid = shadow != NULL && width == extra_fb[i].width && height == extra_fb[i].height;
#if defined(__i386__) || defined(__x86_64__)
	__asm__ volatile("sfence" ::: "memory");
#else
	__sync_synchronize();
#endif
	return true;
}

// display i's flip pair as dma-buf fds, 2 when its presenter exported both, 0 otherwise
int
framebuffer_extra_scanout_dmabufs(int i, int *fds, uint32_t *width, uint32_t *height, uint32_t *pitch)
{
	uint64_t info[4];
	uint32_t count = 4;

	if (i < 0 || i >= extra_count)
		return 0;
	if (!extra_fb[i].presenter_tried) {
		extra_fb[i].presenter_tried = true;
		if (IOServiceOpen(extra_fb[i].service, mach_task_self(), kPresenterType,
		                  &extra_fb[i].presenter) != KERN_SUCCESS)
			extra_fb[i].presenter = 0;
		extra_fb[i].front = 0;
	}
	if (!extra_fb[i].presenter ||
	    IOConnectCallScalarMethod(extra_fb[i].presenter, kPresenterGetInfo, NULL, 0, info, &count) != KERN_SUCCESS ||
	    count < 4 || info[3] < 2)
		return 0;
	for (int b = 0; b < 2; b++) {
		uint64_t in = (uint64_t)b, out = 0;
		uint32_t n = 1;

		if (IOConnectCallScalarMethod(extra_fb[i].presenter, kPresenterExport, &in, 1, &out, &n) != KERN_SUCCESS ||
		    n != 1 || out > INT32_MAX) {
			if (b == 1)
				close(fds[0]);
			return 0;
		}
		fds[b] = (int)out;
	}
	*width = (uint32_t)info[0];
	*height = (uint32_t)info[1];
	*pitch = (uint32_t)info[2];
	return 2;
}

int
framebuffer_extra_back_index(int i)
{
	return i >= 0 && i < extra_count && extra_fb[i].presenter ? 1 - extra_fb[i].front : -1;
}

// waits until display i's last flip is on screen, so the back buffer is no longer scanned out
bool
framebuffer_extra_acquire_back(int i, int index)
{
	uint64_t in = (uint64_t)index;

	if (i < 0 || i >= extra_count || !extra_fb[i].presenter)
		return false;
	kern_return_t result = IOConnectCallScalarMethod(extra_fb[i].presenter, kPresenterAcquire, &in, 1, NULL, NULL);
	// a presenter whose flips block has no Acquire, its back buffer is always free
	return result != kIOReturnBusy;
}

bool
framebuffer_extra_flip(int i, int index)
{
	uint64_t in = (uint64_t)index, out[2];
	uint32_t count = 2;

	if (i < 0 || i >= extra_count || !extra_fb[i].presenter ||
	    IOConnectCallScalarMethod(extra_fb[i].presenter, kPresenterFlip, &in, 1, out, &count) != KERN_SUCCESS)
		return false;
	extra_fb[i].front = index;
	// buffer 0 is the one the cpu path maps, what it holds is no longer what the cpu wrote
	extra_fb[i].previous_valid = false;
	return true;
}

// the compositor now owns the screen, so the boot bar completes and the kernel stops drawing it
// turning it off repaints what was under it, which has to happen before the first frame
static void
boot_progress_done(void)
{
	int full = 1024, off = 0;

	(void)sysctlbyname("kern.progressmeter", NULL, NULL, &full, sizeof(full));
	(void)sysctlbyname("kern.progressmeterenable", NULL, NULL, &off, sizeof(off));
}

// the mode displaymode filed for this display (Settings files it there through the settings service), put
// back here before the first frame, so the compositor starts at it and does not race displaymode apply
#define SAVED_MODES_PATH "/Library/Preferences/org.puredarwin.displaymode.plist"

static uint32_t
dict_number(CFDictionaryRef dict, CFStringRef key)
{
	CFTypeRef value = CFDictionaryGetValue(dict, key);
	uint32_t n = 0;

	if (value && CFGetTypeID(value) == CFNumberGetTypeID())
		CFNumberGetValue(value, kCFNumberSInt32Type, &n);
	return n;
}

static void
property_cstring(io_service_t service, CFStringRef key, char *out, size_t len)
{
	CFTypeRef value = IORegistryEntryCreateCFProperty(service, key, kCFAllocatorDefault, 0);

	out[0] = 0;
	if (value && CFGetTypeID(value) == CFStringGetTypeID())
		CFStringGetCString(value, out, (CFIndex)len, kCFStringEncodingUTF8);
	if (value)
		CFRelease(value);
}

// as displaymode files a display: the EDID's maker, product and serial, else driver:connector
static void
saved_mode_key(io_service_t service, char *out, size_t len)
{
	CFTypeRef edid = IORegistryEntryCreateCFProperty(service, CFSTR("IODisplayEDID"), kCFAllocatorDefault, 0);

	out[0] = 0;
	if (edid && CFGetTypeID(edid) == CFDataGetTypeID() && CFDataGetLength(edid) >= 128) {
		const uint8_t *e = CFDataGetBytePtr(edid);
		uint16_t mfg = (uint16_t)(e[8] << 8 | e[9]);

		snprintf(out, len, "%c%c%c-%04x-%08x", '@' + ((mfg >> 10) & 0x1f), '@' + ((mfg >> 5) & 0x1f),
		         '@' + (mfg & 0x1f), e[10] | e[11] << 8,
		         (unsigned)(e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24));
	}
	if (edid)
		CFRelease(edid);
	if (out[0] == 0) {
		io_name_t cls = "";
		char connector[48];

		IOObjectGetClass(service, cls);
		property_cstring(service, CFSTR("PDDisplayConnectorName"), connector, sizeof(connector));
		if (connector[0] == 0)
			property_cstring(service, CFSTR("PDDisplayConnectorType"), connector, sizeof(connector));
		snprintf(out, len, "%s:%s", cls, connector[0] ? connector : "0");
	}
}

static CFDictionaryRef
copy_saved_modes(void)
{
	FILE *f = fopen(SAVED_MODES_PATH, "rb");
	uint8_t buf[65536];
	size_t n;
	CFDataRef data;
	CFPropertyListRef plist;

	if (!f)
		return NULL;
	n = fread(buf, 1, sizeof(buf), f);
	fclose(f);
	if (n == 0 || n == sizeof(buf) || !(data = CFDataCreate(kCFAllocatorDefault, buf, (CFIndex)n)))
		return NULL;
	plist = CFPropertyListCreateWithData(kCFAllocatorDefault, data, kCFPropertyListImmutable, NULL, NULL);
	CFRelease(data);
	if (plist && CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
		CFRelease(plist);
		plist = NULL;
	}
	return plist;
}

// the mode ID with this size and refresh, or the fastest of that size: from PDDisplayModes, which has
// the refresh rates, else from the pixel information of each mode the framebuffer lists
static int64_t
find_saved_mode(uint32_t width, uint32_t height, uint32_t mhz)
{
	CFTypeRef modes = IORegistryEntryCreateCFProperty(darwin_fb.service, CFSTR("PDDisplayModes"), kCFAllocatorDefault, 0);
	int64_t found = -1;
	uint32_t found_mhz = 0;

	if (modes && CFGetTypeID(modes) == CFArrayGetTypeID()) {
		for (CFIndex i = 0; i < CFArrayGetCount(modes); i++) {
			CFDictionaryRef m = CFArrayGetValueAtIndex(modes, i);

			if (CFGetTypeID(m) != CFDictionaryGetTypeID() || dict_number(m, CFSTR("Width")) != width ||
			    dict_number(m, CFSTR("Height")) != height)
				continue;
			if (dict_number(m, CFSTR("RefreshMilliHz")) == mhz) {
				found = dict_number(m, CFSTR("ID"));
				break;
			}
			if (found < 0 || dict_number(m, CFSTR("RefreshMilliHz")) > found_mhz) {
				found = dict_number(m, CFSTR("ID"));
				found_mhz = dict_number(m, CFSTR("RefreshMilliHz"));
			}
		}
		CFRelease(modes);
		return found;
	}
	if (modes)
		CFRelease(modes);

	struct fb_mode listed[64];
	int count = framebuffer_modes(listed, 64);

	for (int i = 0; i < count; i++)
		if (listed[i].width == width && listed[i].height == height)
			return listed[i].id;
	return -1;
}

static void
apply_saved_mode(void)
{
	CFDictionaryRef saved = copy_saved_modes(), all, entry;
	CFStringRef key_string;
	char key[64];
	uint64_t current[2] = {0, 0};
	uint32_t current_count = 2;

	if (!saved)
		return;
	saved_mode_key(darwin_fb.service, key, sizeof(key));
	all = CFDictionaryGetValue(saved, CFSTR("Displays"));
	key_string = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingUTF8);
	entry = all && key_string && CFGetTypeID(all) == CFDictionaryGetTypeID() ? CFDictionaryGetValue(all, key_string) : NULL;
	if (key_string)
		CFRelease(key_string);
	if (entry && CFGetTypeID(entry) == CFDictionaryGetTypeID()) {
		uint32_t width = dict_number(entry, CFSTR("Width")), height = dict_number(entry, CFSTR("Height"));
		int64_t id = find_saved_mode(width, height, dict_number(entry, CFSTR("RefreshMilliHz")));

		if (id <= 0) {
			fb_note("neuswc: %s no longer offers its saved %ux%u, left as it is\n", key, width, height);
		} else if (IOConnectCallScalarMethod(darwin_fb.connection, kIOFBGetCurrentDisplayModeSelector,
		                                     NULL, 0, current, &current_count) == KERN_SUCCESS &&
		           current[0] == (uint64_t)id) {
			fb_note("neuswc: %s is already in its saved %ux%u\n", key, width, height);
		} else {
			uint64_t mode[2] = {(uint64_t)id, 0};
			kern_return_t kr = IOConnectCallScalarMethod(darwin_fb.connection, kIOFBSetDisplayModeSelector,
			                                             mode, 2, NULL, NULL);

			fb_note("neuswc: %s to its saved %ux%u, mode %lld: %s\n", key, width, height, (long long)id,
			        kr == KERN_SUCCESS ? "done" : "refused");
		}
	}
	CFRelease(saved);
}

bool
framebuffer_initialize(struct swc_fb *fb)
{
	uint64_t mode[2] = {0, 0};
	uint32_t mode_count = 2;
	uint64_t query[3];
	struct pixel_information info;
	size_t info_size = sizeof(info);
	kern_return_t result;

	memset(&darwin_fb, 0, sizeof(darwin_fb));
	result = IOMasterPort(MACH_PORT_NULL, &darwin_fb.master_port);
	if (result != KERN_SUCCESS) {
		ERROR("Could not obtain the IOKit master port\n");
		return false;
	}
	// a gpu driver brings its head up inside start(), so let matching settle before choosing, as WindowServer does
	mach_timespec_t settle = { 20, 0 };
	IOKitWaitQuiet(darwin_fb.master_port, &settle);
	darwin_fb.service = open_framebuffer(&darwin_fb.connection);
	if (darwin_fb.service != IO_OBJECT_NULL) {
		io_name_t name = "";
		IOObjectGetClass(darwin_fb.service, name);
		darwin_fb.clean_cpu_scanout = !strcmp(name, "PDDRMFramebufferMsm");
		fb_note("neuswc: drawing to %s\n", name);
	}
	if (darwin_fb.service == IO_OBJECT_NULL) {
		ERROR("Could not open an IOFramebuffer service\n");
		goto error;
	}
	// optional mode selection uses only modes advertised by the framebuffer.
	const char *requested = getenv("SWC_DISPLAY_MODE");
	const char *requested_depth = getenv("SWC_DISPLAY_DEPTH");
	uint64_t depth = 0;
	if (requested_depth && *requested_depth) {
		if (!strcmp(requested_depth, "16")) depth = 1;
		else if (strcmp(requested_depth, "32")) { ERROR("Unsupported requested display depth\n"); goto error; }
		if (!requested || !*requested) { ERROR("Display depth requires SWC_DISPLAY_MODE\n"); goto error; }
	}
	if (requested && *requested) {
		unsigned width, height; char tail;
		uint64_t count = 0; uint32_t output_count = 1;
		uint32_t modes[256];
		bool selected = false;
		if (sscanf(requested, "%ux%u%c", &width, &height, &tail) != 2 || !width || !height ||
		    IOConnectCallScalarMethod(darwin_fb.connection, kIOFBGetDisplayModeCountSelector,
		                              NULL, 0, &count, &output_count) != KERN_SUCCESS ||
		    output_count != 1 || !count || count > 256) {
			ERROR("Invalid or unavailable requested display mode\n");
			goto error;
		}
		size_t modes_size = count * sizeof(modes[0]);
		if (IOConnectCallStructMethod(darwin_fb.connection, kIOFBGetDisplayModesSelector,
		                             NULL, 0, modes, &modes_size) != KERN_SUCCESS ||
		    modes_size != count * sizeof(modes[0])) goto error;
		for (unsigned i = 0; i < count; i++) {
			query[0] = modes[i]; query[1] = depth; query[2] = kIOFBSystemAperture;
			info_size = sizeof(info); memset(&info, 0, sizeof(info));
			if (IOConnectCallMethod(darwin_fb.connection, kIOFBGetPixelInformationSelector,
			                        query, 3, NULL, 0, NULL, NULL, &info, &info_size) != KERN_SUCCESS ||
			    info.active_width != width || info.active_height != height) continue;
			uint64_t selected_mode[2] = {modes[i], depth};
			selected = IOConnectCallScalarMethod(darwin_fb.connection, kIOFBSetDisplayModeSelector,
			                                     selected_mode, 2, NULL, NULL) == KERN_SUCCESS;
			break;
		}
		if (!selected) { ERROR("Requested display mode is not supported\n"); goto error; }
	} else {
		apply_saved_mode();
	}
	result = IOConnectCallScalarMethod(darwin_fb.connection,
	                                   kIOFBGetCurrentDisplayModeSelector,
	                                   NULL, 0, mode, &mode_count);
	if (result != KERN_SUCCESS || mode_count < 2) {
		ERROR("Could not query the current display mode\n");
		goto error;
	}
	query[0] = mode[0];
	query[1] = mode[1];
	query[2] = kIOFBSystemAperture;
	memset(&info, 0, sizeof(info));
	result = IOConnectCallMethod(darwin_fb.connection,
	                             kIOFBGetPixelInformationSelector, query, 3,
	                             NULL, 0, NULL, NULL, &info, &info_size);
	if (result != KERN_SUCCESS || (info.bits_per_pixel != 32 && info.bits_per_pixel != 16) ||
	    (info.bits_per_pixel == 16 && (info.component_masks[0] != 0xf800 ||
	     info.component_masks[1] != 0x07e0 || info.component_masks[2] != 0x001f)) ||
	    !info.active_width || !info.active_height ||
	    info.bytes_per_row < (size_t)info.active_width * (info.bits_per_pixel / 8)) {
		ERROR("Unsupported IOFramebuffer pixel layout\n");
		goto error;
	}
	result = IOConnectMapMemory64(darwin_fb.connection, kIOFBVRAMMemory,
	                              mach_task_self(), &darwin_fb.memory,
	                              &darwin_fb.memory_length, kIOMapAnywhere);
	if (result != KERN_SUCCESS ||
	    (size_t)info.active_height * info.bytes_per_row >
	        darwin_fb.memory_length) {
		ERROR("Could not map IOFramebuffer memory\n");
		goto error;
	}

	fb->width = info.active_width;
	fb->height = info.active_height;
	darwin_fb.pitch = info.bytes_per_row;
	darwin_fb.bits_per_pixel = info.bits_per_pixel;
	if ((uint64_t)fb->width * fb->height > SIZE_MAX / sizeof(uint32_t)) goto error;
	darwin_fb.previous_pixels = malloc((size_t)fb->width * fb->height * sizeof(uint32_t));
	if (!darwin_fb.previous_pixels) goto error;
	open_presenter(fb);
	if (!darwin_fb.presenter)
		fb_note("neuswc: no presenter, copying into the mapped framebuffer\n");
	fprintf(stderr, "IOFramebuffer: %ux%u %u bpp pitch %u%s\n", fb->width, fb->height,
	        info.bits_per_pixel, info.bytes_per_row,
	        darwin_fb.buffers[0] && darwin_fb.buffers[1] ? ", page flipped at vblank" : "");
	open_extra_framebuffers();
	boot_progress_done();
	return true;

error:
	framebuffer_finalize(fb);
	return false;
}

void
framebuffer_finalize(struct swc_fb *fb)
{
	(void)fb;
	for (int i = 0; i < extra_count; i++) {
		if (extra_fb[i].presenter)
			IOServiceClose(extra_fb[i].presenter);
		extra_fb[i].presenter = 0;
		extra_fb[i].presenter_tried = false;
		free(extra_fb[i].previous);
		extra_fb[i].previous = NULL;
	}
	close_presenter();
	free(darwin_fb.previous_pixels);
	if (darwin_fb.memory && darwin_fb.connection) {
		IOConnectUnmapMemory64(darwin_fb.connection, kIOFBVRAMMemory,
		                       mach_task_self(), darwin_fb.memory);
	}
	if (darwin_fb.connection) {
		IOServiceClose(darwin_fb.connection);
	}
	if (darwin_fb.service) {
		IOObjectRelease(darwin_fb.service);
	}
	if (darwin_fb.master_port) {
		mach_port_deallocate(mach_task_self(), darwin_fb.master_port);
	}
	memset(&darwin_fb, 0, sizeof(darwin_fb));
}

bool
framebuffer_present(struct swc_fb *fb)
{
	struct {
		uint32_t x;
		uint32_t y;
		uint32_t width;
		uint32_t height;
	} present = {0, 0, fb->width, fb->height};
	uint32_t y;

	if (darwin_fb.buffers[0] && darwin_fb.buffers[1]) {
		uint32_t width = fb->width, height = fb->height;

		if (present_flipped(fb))
			return true;
		// a refused flip usually means the driver relit the display with new buffers
		if (!framebuffer_reattach(fb))
			return false;
		if (fb->width != width || fb->height != height) {
			// the frame is drawn at the old size, so the drawing buffer follows before the next one
			uint32_t *pixels = calloc(fb->height, (size_t)fb->width * sizeof(*pixels));

			if (pixels) {
				free(fb->pixels);
				fb->pixels = pixels;
				fb->pitch = (size_t)fb->width * sizeof(*pixels);
			}
			fprintf(stderr, "neuswc: the display is now %ux%u, the screen follows from %ux%u\n",
			        fb->width, fb->height, width, height);
			// another client switched the mode, displaymode at boot or Settings, the screen takes the new size
			uint64_t now[2] = {0, 0};
			uint32_t now_count = 2;
			if (IOConnectCallScalarMethod(darwin_fb.connection, kIOFBGetCurrentDisplayModeSelector,
			                              NULL, 0, now, &now_count) == KERN_SUCCESS && now_count >= 1)
				fb_display_mode_changed((uint32_t)now[0]);
			return false;
		}
		return darwin_fb.buffers[0] && darwin_fb.buffers[1] ? present_flipped(fb) : framebuffer_present(fb);
	}

	bool changed = false;
	// fb_present names the rows it touched, the rest still match the previous frame
	uint32_t first_row = 0, end_row = fb->height;
	if (darwin_fb.previous_valid && fb->damage_y1 < fb->damage_y2) {
		first_row = fb->damage_y1;
		end_row = fb->damage_y2 < fb->height ? fb->damage_y2 : fb->height;
	}
	for (y = first_row; y < end_row; ++y) {
		const uint32_t *src = (const uint32_t *)((uint8_t *)fb->pixels + (size_t)y * fb->pitch);
		uint32_t *previous = darwin_fb.previous_pixels + (size_t)y * fb->width;
		uint32_t first = 0, end = fb->width;
		// compare cached RAM, never read the write-combined display aperture.
		if (darwin_fb.previous_valid) {
			if (!memcmp(previous, src, (size_t)fb->width * 4)) continue;
			while (first < end && previous[first] == src[first]) first++;
			while (end > first && previous[end - 1] == src[end - 1]) end--;
		}
		uint8_t *row = (uint8_t *)(uintptr_t)darwin_fb.memory + (size_t)y * darwin_fb.pitch;
		if (darwin_fb.bits_per_pixel == 16) {
			uint16_t *dst = (uint16_t *)row;
			for (uint32_t x = first; x < end; x++) {
				uint32_t c = src[x];
				dst[x] = ((c >> 8) & 0xf800) | ((c >> 5) & 0x07e0) | ((c >> 3) & 0x001f);
			}
		} else memcpy(row + (size_t)first * 4, src + first, (size_t)(end - first) * 4);
		memcpy(previous + first, src + first, (size_t)(end - first) * 4);
		changed = true;
	}
	darwin_fb.previous_valid = true;
	// A back buffer can already contain the requested frame while the
	// visible buffer still contains the preceding frame (A -> B -> A).
	// drain WC stores before publishing damage or returning to the event loop.
#if defined(__i386__) || defined(__x86_64__)
	__asm__ volatile("sfence" ::: "memory");
#else
	__sync_synchronize();
#endif

	/* Some Darwin framebuffer drivers expose an explicit damage operation.
	 * A directly mapped framebuffer does not require it, so unsupported is
	 * deliberately harmless. */
	(void)IOConnectCallStructMethod(darwin_fb.connection,
	                                kIOFBPresentSelector, &present,
	                                sizeof(present), NULL, NULL);
	return true;
}

// every mode the IOFramebuffer offers, sized from each mode's pixel information
int
framebuffer_modes(struct fb_mode *modes, int max)
{
	uint64_t count = 0, current[2] = {0, 0};
	uint32_t output_count = 1, current_count = 2;
	uint32_t ids[256];
	size_t ids_size;
	int found = 0;

	if (!darwin_fb.connection ||
	    IOConnectCallScalarMethod(darwin_fb.connection, kIOFBGetDisplayModeCountSelector,
	                              NULL, 0, &count, &output_count) != KERN_SUCCESS ||
	    !count || count > 256)
		return 0;
	ids_size = count * sizeof(ids[0]);
	if (IOConnectCallStructMethod(darwin_fb.connection, kIOFBGetDisplayModesSelector,
	                              NULL, 0, ids, &ids_size) != KERN_SUCCESS)
		return 0;
	IOConnectCallScalarMethod(darwin_fb.connection, kIOFBGetCurrentDisplayModeSelector,
	                          NULL, 0, current, &current_count);
	for (uint64_t i = 0; i < count && found < max; i++) {
		struct pixel_information info;
		size_t info_size = sizeof(info);
		uint64_t query[3] = {ids[i], 0, kIOFBSystemAperture};

		memset(&info, 0, sizeof(info));
		if (IOConnectCallMethod(darwin_fb.connection, kIOFBGetPixelInformationSelector,
		                        query, 3, NULL, 0, NULL, NULL, &info, &info_size) != KERN_SUCCESS ||
		    !info.active_width || !info.active_height)
			continue;
		modes[found].id = ids[i];
		modes[found].width = info.active_width;
		modes[found].height = info.active_height;
		modes[found].current = ids[i] == current[0];
		found++;
	}
	return found;
}

// maps whatever mode the display is in now, and the presenter's flip pair for it
static bool
remap_current(struct swc_fb *fb)
{
	struct pixel_information info;
	size_t info_size = sizeof(info);
	uint64_t mode[2];
	uint32_t mode_count = 2;
	uint64_t query[3];
	uint32_t *previous;

	if (IOConnectCallScalarMethod(darwin_fb.connection, kIOFBGetCurrentDisplayModeSelector,
	                              NULL, 0, mode, &mode_count) != KERN_SUCCESS || mode_count < 2)
		return false;
	query[0] = mode[0];
	query[1] = mode[1];
	query[2] = kIOFBSystemAperture;
	memset(&info, 0, sizeof(info));
	if (IOConnectCallMethod(darwin_fb.connection, kIOFBGetPixelInformationSelector,
	                        query, 3, NULL, 0, NULL, NULL, &info, &info_size) != KERN_SUCCESS ||
	    IOConnectMapMemory64(darwin_fb.connection, kIOFBVRAMMemory, mach_task_self(),
	                         &darwin_fb.memory, &darwin_fb.memory_length, kIOMapAnywhere) != KERN_SUCCESS ||
	    (size_t)info.active_height * info.bytes_per_row > darwin_fb.memory_length) {
		ERROR("Could not remap the IOFramebuffer\n");
		return false;
	}
	previous = malloc((size_t)info.active_width * info.active_height * sizeof(uint32_t));
	if (!previous)
		return false;
	free(darwin_fb.previous_pixels);
	darwin_fb.previous_pixels = previous;
	darwin_fb.previous_valid = false;
	darwin_fb.pitch = info.bytes_per_row;
	darwin_fb.bits_per_pixel = info.bits_per_pixel;
	fb->width = info.active_width;
	fb->height = info.active_height;
	open_presenter(fb);
	fprintf(stderr, "IOFramebuffer: now %ux%u %u bpp pitch %u%s\n", fb->width, fb->height,
	        info.bits_per_pixel, info.bytes_per_row,
	        darwin_fb.buffers[0] && darwin_fb.buffers[1] ? ", page flipped at vblank" : "");
	return true;
}

// the flip pair and the mapping belong to the display as it was
static void
unmap_display(void)
{
	close_presenter();
	if (darwin_fb.memory) {
		IOConnectUnmapMemory64(darwin_fb.connection, kIOFBVRAMMemory, mach_task_self(), darwin_fb.memory);
		darwin_fb.memory = 0;
	}
}

// the old mapping goes first, the driver may replace the memory behind it
bool
framebuffer_set_mode(struct swc_fb *fb, uint32_t mode_id)
{
	uint64_t mode[2] = {mode_id, 0};

	if (!darwin_fb.connection)
		return false;
	unmap_display();
	if (IOConnectCallScalarMethod(darwin_fb.connection, kIOFBSetDisplayModeSelector,
	                              mode, 2, NULL, NULL) != KERN_SUCCESS)
		ERROR("IOFramebuffer refused display mode %u\n", mode_id);
	return remap_current(fb);
}

// the driver relit the display by itself, after a hotplug, with new scanout buffers
bool
framebuffer_reattach(struct swc_fb *fb)
{
	if (!darwin_fb.connection)
		return false;
	unmap_display();
	return remap_current(fb);
}

const char *
framebuffer_name(void)
{
	return "ioframebuffer-0";
}

// a driver whose link cannot carry subpixel text (a 4:2:2 usb display) says so with
// PDSubpixelLayout = "none": 1 is WL_OUTPUT_SUBPIXEL_NONE, 0 unknown
int
framebuffer_subpixel(void)
{
	int subpixel = 0;

	if (darwin_fb.service == IO_OBJECT_NULL)
		return 0;
	CFTypeRef value = IORegistryEntryCreateCFProperty(darwin_fb.service, CFSTR("PDSubpixelLayout"),
	                                                  kCFAllocatorDefault, 0);
	if (value && CFGetTypeID(value) == CFStringGetTypeID() &&
	    CFStringCompare(value, CFSTR("none"), 0) == kCFCompareEqualTo)
		subpixel = 1;
	if (value)
		CFRelease(value);
	return subpixel;
}

bool
framebuffer_uses_virtio_gpu(void)
{
	io_name_t name = "";

	return darwin_fb.service != IO_OBJECT_NULL &&
	       IOObjectGetClass(darwin_fb.service, name) == KERN_SUCCESS &&
	       !strcmp(name, "IOVirtIOGPU");
}

// whether this framebuffer can scan out resources from its GPU
bool
framebuffer_gpu_scanout_available(void)
{
	if (gpu_scanout.opened)
		return gpu_scanout.available;
	gpu_scanout.opened = true;
	if (darwin_fb.service == IO_OBJECT_NULL)
		return false;
	// a presenter's flip pair is scanned out by the GPU that renders into it, virtio-gpu scans out
	// GL resources through its 3D client even with a presenter open
	if (!framebuffer_uses_virtio_gpu()) {
		gpu_scanout.available = darwin_fb.presenter != 0;
		return gpu_scanout.available;
	}
	gpu_scanout.available = IOServiceOpen(darwin_fb.service, mach_task_self(), VIRTIO_GPU_3D_CONNECT_TYPE,
	                                      &gpu_scanout.connection) == KERN_SUCCESS;
	return gpu_scanout.available;
}

// a 4-byte little-endian OSData id property, as PCI nubs carry vendor-id and device-id
static bool
pci_id_property(io_registry_entry_t entry, CFStringRef key, unsigned *out)
{
	CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
	const UInt8 *bytes;
	bool ok = false;

	if (value && CFGetTypeID(value) == CFDataGetTypeID() && CFDataGetLength(value) >= 2) {
		bytes = CFDataGetBytePtr(value);
		*out = bytes[0] | bytes[1] << 8;
		ok = true;
	}
	if (value)
		CFRelease(value);
	return ok;
}

// the vendor:device pair of the PCI device behind the display's framebuffer, so GL composites on that GPU
bool
framebuffer_gpu_pci_id(char *out, size_t size)
{
	io_registry_entry_t entry = darwin_fb.service, parent;
	unsigned vendor, device;
	bool found = false;

	if (entry == IO_OBJECT_NULL)
		return false;
	IOObjectRetain(entry);
	while (!found && entry != IO_OBJECT_NULL) {
		if (pci_id_property(entry, CFSTR("vendor-id"), &vendor) &&
		    pci_id_property(entry, CFSTR("device-id"), &device)) {
			snprintf(out, size, "%04x:%04x", vendor, device);
			found = true;
		}
		if (IORegistryEntryGetParentEntry(entry, kIOServicePlane, &parent) != KERN_SUCCESS)
			parent = IO_OBJECT_NULL;
		IOObjectRelease(entry);
		entry = parent;
	}
	if (entry != IO_OBJECT_NULL)
		IOObjectRelease(entry);
	return found;
}

// points the display at a GPU resource, 0 gives it back to the framebuffer
bool
framebuffer_set_scanout_resource(uint32_t resource, uint32_t width, uint32_t height)
{
	uint64_t in[3] = { resource, width, height };

	if (!framebuffer_gpu_scanout_available())
		return false;
	if (IOConnectCallScalarMethod(gpu_scanout.connection, kPDGPU_SetScanoutResource, in, 3, NULL, NULL) != KERN_SUCCESS)
		return false;
	gpu_scanout.resource = resource;
	return true;
}

// the presenter's buffers as dma-buf fds, for a renderer to draw into directly
int
framebuffer_scanout_dmabufs(int *fds, uint32_t *width, uint32_t *height, uint32_t *pitch)
{
	uint64_t info[4];
	uint32_t count = 4;
	int i;
	bool fileport_presenter = false;

	if (!darwin_fb.presenter ||
	    IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterGetInfo, NULL, 0, info, &count) != KERN_SUCCESS)
		return 0;
	for (i = 0; i < 2; i++) {
		uint64_t in = (uint64_t)i, out = 0;
		uint32_t n = 1;
		int fd = -1;
		if (IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterExport, &in, 1, &out, &n) == KERN_SUCCESS &&
		    n == 1 && out <= INT32_MAX) {
			fd = (int)out;
		} else {
			n = 1;
			if (IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterExportFileport, &in, 1, &out, &n) == KERN_SUCCESS &&
			    n == 1 && out != MACH_PORT_NULL && out <= UINT32_MAX) {
				mach_port_t port = (mach_port_t)out;
				fd = fileport_makefd(port);
				mach_port_deallocate(mach_task_self(), port);
				fileport_presenter = fd >= 0;
			}
		}
		if (fd < 0) {
			while (i-- > 0)
				close(fds[i]);
			return 0;
		}
		fds[i] = fd;
	}
	*width = (uint32_t)info[0];
	*height = (uint32_t)info[1];
	*pitch = (uint32_t)info[2];
	darwin_fb.fileport_presenter = fileport_presenter;
	return 2;
}

int
framebuffer_back_index(void)
{
	return darwin_fb.presenter ? 1 - darwin_fb.front : -1;
}

int
framebuffer_acquire_back(int index, bool wait)
{
	if (!darwin_fb.presenter)
		return 1;
	uint64_t in = (uint64_t)index;
	kern_return_t result = kIOReturnUnsupported;
	if (!wait)
		result = IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterTryAcquire, &in, 1, NULL, NULL);
	if (wait || result == kIOReturnUnsupported || result == kIOReturnBadArgument)
		result = IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterAcquire, &in, 1, NULL, NULL);
	if (result == KERN_SUCCESS)
		return 1;
	if (result == kIOReturnBusy)
		return 0;
	if (result == kIOReturnIOError)
		return -1;
	// a presenter whose flips block (virtio-gpu, older kernels) has no Acquire, its back buffer is free
	return darwin_fb.fileport_presenter ? -1 : 1;
}

void
framebuffer_cancel_back(int index)
{
	if (!darwin_fb.fileport_presenter)
		return;
	uint64_t in = (uint64_t)index;
	(void)IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterCancel, &in, 1, NULL, NULL);
}

bool
framebuffer_flip_busy(void)
{
	return darwin_fb.flip_busy;
}

// puts a buffer the GPU finished on screen at the next vblank: 1 when it flipped, 0 when the display
// cannot show it now (kIOReturnNotReady, the panel is off) and -1 when the presenter refused it
int
framebuffer_flip(int index)
{
	uint64_t in = (uint64_t)index, out[2];
	uint32_t count = 2;

	if (!darwin_fb.presenter) {
		darwin_fb.flip_busy = false;
		return -1;
	}
	kern_return_t result = IOConnectCallScalarMethod(darwin_fb.presenter, kPresenterFlip, &in, 1, out, &count);
	darwin_fb.flip_busy = (result == kIOReturnBusy);
	if (result == kIOReturnNotReady) {
		// the GPU drew into it, so the CPU path's copy of it is old
		darwin_fb.previous_buffer_valid[index] = false;
		return 0;
	}
	if (result != KERN_SUCCESS)
		return -1;
	darwin_fb.front = index;
	// the CPU path's copies of the buffers no longer match them
	darwin_fb.previous_buffer_valid[0] = darwin_fb.previous_buffer_valid[1] = false;
	for (int i = 0; i < 2; i++) {
		darwin_fb.pending_y1[i] = 0;
		darwin_fb.pending_y2[i] = UINT32_MAX;
	}
	return true;
}

// tells the host which part of the scanned out resource changed
bool
framebuffer_present_rect(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
	struct { uint32_t x, y, width, height; } present = { x, y, width, height };

	if (!gpu_scanout.available || !gpu_scanout.resource)
		return false;
	return IOConnectCallStructMethod(gpu_scanout.connection, kPDGPU_Present, &present, sizeof(present),
	                                 NULL, NULL) == KERN_SUCCESS;
}
