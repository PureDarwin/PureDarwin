// vdrmsmoke.c - the virtio-gpu drm node end to end through the virtgpu uapi, without mesa or libdrm
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm.h>
#include <virtgpu_drm.h>

#define CAPSET_VIRGL2		2
#define CAPSET_VENUS		4
#define SHMEM_SIZE		(128 * 1024)

// venus protocol command types and flags (venus-protocol vn_protocol_driver_defines.h)
#define CMD_vkEnumerateInstanceVersion		137
#define CMD_vkSetReplyCommandStreamMESA		178
#define CMD_vkSeekReplyCommandStreamMESA	179
#define CMD_GENERATE_REPLY			0x1

static int failed;

static void
check(int ok, const char *what)
{
	printf("vdrmsmoke: %-44s %s\n", what, ok ? "ok" : "FAILED");
	if (!ok) {
		printf("vdrmsmoke:   errno %d (%s)\n", errno, strerror(errno));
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

static int
param(int fd, uint64_t p)
{
	int v = -1;
	struct drm_virtgpu_getparam g = { p, (uint64_t)(uintptr_t)&v };

	return xioctl(fd, DRM_IOCTL_VIRTGPU_GETPARAM, &g) == 0 ? v : -1;
}

static size_t
put32(uint8_t *p, size_t at, uint32_t v)
{
	memcpy(p + at, &v, 4);
	return at + 4;
}

static size_t
put64(uint8_t *p, size_t at, uint64_t v)
{
	memcpy(p + at, &v, 8);
	return at + 8;
}

static void
venus(const char *node)
{
	int fd = open(node, O_RDWR | O_CLOEXEC);
	struct drm_virtgpu_context_set_param cp[2] = {
		{ VIRTGPU_CONTEXT_PARAM_CAPSET_ID, CAPSET_VENUS },
		{ VIRTGPU_CONTEXT_PARAM_NUM_RINGS, 1 },
	};
	struct drm_virtgpu_context_init ci = { 2, 0, (uint64_t)(uintptr_t)cp };
	struct drm_virtgpu_resource_create_blob bc = { 0 };
	struct drm_virtgpu_map m = { 0 };
	uint8_t caps[512] = { 0 };
	struct drm_virtgpu_get_caps gc = { CAPSET_VENUS, 0, (uint64_t)(uintptr_t)caps, sizeof(caps), 0 };

	check(fd >= 0, "open render node (venus)");
	if (fd < 0)
		return;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_GET_CAPS, &gc) == 0, "venus capset");
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_CONTEXT_INIT, &ci) == 0, "context init, venus, one ring");
	bc.blob_mem = VIRTGPU_BLOB_MEM_HOST3D;
	bc.blob_flags = VIRTGPU_BLOB_FLAG_USE_MAPPABLE;
	bc.size = SHMEM_SIZE;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_RESOURCE_CREATE_BLOB, &bc) == 0, "host3d blob");
	printf("vdrmsmoke: blob handle %u res %u\n", bc.bo_handle, bc.res_handle);
	m.handle = bc.bo_handle;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_MAP, &m) == 0, "map ioctl");
	volatile uint32_t *shm = mmap(NULL, SHMEM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)m.offset);
	check(shm != MAP_FAILED, "mmap of the blob on the drm fd");
	if (shm == MAP_FAILED) {
		close(fd);
		return;
	}
	for (uint32_t i = 0; i < SHMEM_SIZE / 4; i++)
		shm[i] = 0xa5a50000 | i;
	int same = 1;
	for (uint32_t i = 0; i < SHMEM_SIZE / 4; i++)
		same &= shm[i] == (0xa5a50000 | i);
	check(same, "cpu write/read through the mapping");
	memset((void *)shm, 0, 64);

	uint8_t cs[128];
	size_t at = 0;
	at = put32(cs, at, CMD_vkSetReplyCommandStreamMESA);
	at = put32(cs, at, 0);
	at = put64(cs, at, 1);
	at = put32(cs, at, bc.res_handle);
	at = put64(cs, at, 0);
	at = put64(cs, at, 4096);
	at = put32(cs, at, CMD_vkSeekReplyCommandStreamMESA);
	at = put32(cs, at, 0);
	at = put64(cs, at, 0);
	at = put32(cs, at, CMD_vkEnumerateInstanceVersion);
	at = put32(cs, at, CMD_GENERATE_REPLY);
	at = put64(cs, at, 1);

	struct drm_virtgpu_execbuffer eb = { 0 };
	uint32_t handles[1] = { bc.bo_handle };
	eb.flags = VIRTGPU_EXECBUF_RING_IDX | VIRTGPU_EXECBUF_FENCE_FD_OUT;
	eb.size = (uint32_t)at;
	eb.command = (uint64_t)(uintptr_t)cs;
	eb.bo_handles = (uint64_t)(uintptr_t)handles;
	eb.num_bo_handles = 1;
	eb.fence_fd = -1;
	eb.ring_idx = 0;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_EXECBUFFER, &eb) == 0 && eb.fence_fd >= 0,
	    "execbuffer on ring 0 with an out fence fd");
	struct pollfd pfd = { eb.fence_fd, POLLIN, 0 };
	check(poll(&pfd, 1, 2000) == 1, "fence fd signals");
	close(eb.fence_fd);
	struct drm_virtgpu_3d_wait w = { bc.bo_handle, 0 };
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_WAIT, &w) == 0, "wait on the blob");

	uint32_t type = shm[0], version = shm[4];
	int32_t result = (int32_t)shm[1];
	printf("vdrmsmoke: reply type %u result %d version %u.%u.%u\n", type, result, version >> 22,
	    (version >> 12) & 0x3ff, version & 0xfff);
	check(type == CMD_vkEnumerateInstanceVersion && result == 0 && (version >> 22) >= 1,
	    "host answered vkEnumerateInstanceVersion");

	// syncobj out on an empty submit, how mesa gets a signalled sync
	struct drm_syncobj_create sc = { 0, 0 };
	check(xioctl(fd, DRM_IOCTL_SYNCOBJ_CREATE, &sc) == 0, "syncobj create");
	struct drm_virtgpu_execbuffer_syncobj so = { sc.handle, 0, 0 };
	memset(&eb, 0, sizeof(eb));
	eb.flags = VIRTGPU_EXECBUF_RING_IDX;
	eb.fence_fd = -1;
	eb.syncobj_stride = sizeof(so);
	eb.num_out_syncobjs = 1;
	eb.out_syncobjs = (uint64_t)(uintptr_t)&so;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_EXECBUFFER, &eb) == 0, "empty execbuffer signalling a syncobj");
	struct drm_syncobj_wait sw = { .handles = (uint64_t)(uintptr_t)&sc.handle, .timeout_nsec = INT64_MAX,
	    .count_handles = 1 };
	check(xioctl(fd, DRM_IOCTL_SYNCOBJ_WAIT, &sw) == 0, "syncobj wait");

	// prime: export, then import on a second open of the node
	struct drm_prime_handle ph = { bc.bo_handle, DRM_CLOEXEC | DRM_RDWR, -1 };
	check(xioctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &ph) == 0 && ph.fd >= 0, "prime export");
	int fd2 = open(node, O_RDWR | O_CLOEXEC);
	struct drm_prime_handle ih = { 0, 0, ph.fd };
	check(fd2 >= 0 && xioctl(fd2, DRM_IOCTL_PRIME_FD_TO_HANDLE, &ih) == 0, "prime import on a second file");
	struct drm_virtgpu_resource_info ri = { ih.handle, 0, 0, 0 };
	check(xioctl(fd2, DRM_IOCTL_VIRTGPU_RESOURCE_INFO, &ri) == 0 && ri.res_handle == bc.res_handle,
	    "imported handle is the same resource");
	close(ph.fd);
	close(fd2);

	struct drm_gem_close gcl = { bc.bo_handle, 0 };
	munmap((void *)shm, SHMEM_SIZE);
	check(xioctl(fd, DRM_IOCTL_GEM_CLOSE, &gcl) == 0, "gem close");
	close(fd);
}

// virgl: a guest backed 2d texture written by the cpu and sent to the host
static void
virgl(const char *node)
{
	int fd = open(node, O_RDWR | O_CLOEXEC);
	struct drm_virtgpu_resource_create rc = { 0 };
	struct drm_virtgpu_map m = { 0 };

	check(fd >= 0, "open render node (virgl)");
	if (fd < 0)
		return;
	rc.target = 2;		// PIPE_TEXTURE_2D
	rc.format = 1;		// VIRGL_FORMAT_B8G8R8A8_UNORM
	rc.bind = 1 << 1;	// VIRGL_BIND_RENDER_TARGET
	rc.width = 64;
	rc.height = 64;
	rc.depth = 1;
	rc.array_size = 1;
	rc.size = 64 * 64 * 4;
	rc.stride = 64 * 4;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_RESOURCE_CREATE, &rc) == 0, "virgl 2d resource, default context");
	m.handle = rc.bo_handle;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_MAP, &m) == 0, "map ioctl");
	uint32_t *px = mmap(NULL, rc.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)m.offset);
	check(px != MAP_FAILED, "mmap of the guest backing");
	if (px != MAP_FAILED) {
		for (int i = 0; i < 64 * 64; i++)
			px[i] = 0xff00ff00;
		munmap(px, rc.size);
	}
	struct drm_virtgpu_3d_transfer_to_host t = { 0 };
	t.bo_handle = rc.bo_handle;
	t.box.w = 64;
	t.box.h = 64;
	t.box.d = 1;
	t.stride = 64 * 4;
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_TRANSFER_TO_HOST, &t) == 0, "transfer to host");
	struct drm_virtgpu_3d_wait w = { rc.bo_handle, 0 };
	check(xioctl(fd, DRM_IOCTL_VIRTGPU_WAIT, &w) == 0, "wait on the transfer");
	close(fd);
}

int
main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : "/dev/dri/renderD128";
	char name[32] = { 0 };
	struct drm_version v = { 0 };
	int fd;

	setvbuf(stdout, NULL, _IONBF, 0);
	fd = open(node, O_RDWR | O_CLOEXEC);
	check(fd >= 0, node);
	if (fd < 0) {
		printf("FAIL\n");
		return 1;
	}
	v.name = name;
	v.name_len = sizeof(name) - 1;
	check(xioctl(fd, DRM_IOCTL_VERSION, &v) == 0 && strcmp(name, "virtio_gpu") == 0, "DRM_IOCTL_VERSION");
	printf("vdrmsmoke: driver %s %d.%d.%d\n", name, v.version_major, v.version_minor, v.version_patchlevel);
	int p3d = param(fd, VIRTGPU_PARAM_3D_FEATURES), blob = param(fd, VIRTGPU_PARAM_RESOURCE_BLOB);
	int hv = param(fd, VIRTGPU_PARAM_HOST_VISIBLE), ci = param(fd, VIRTGPU_PARAM_CONTEXT_INIT);
	int caps = param(fd, VIRTGPU_PARAM_SUPPORTED_CAPSET_IDs);
	printf("vdrmsmoke: 3d %d blob %d host visible %d context init %d capsets 0x%x\n", p3d, blob, hv, ci, caps);
	check(p3d == 1, "GETPARAM 3D_FEATURES");
	close(fd);

	if (caps > 0 && (caps & (1 << CAPSET_VENUS)) != 0 && blob == 1 && hv == 1)
		venus(node);
	else
		printf("vdrmsmoke: no venus on this device, skipped\n");
	if (caps > 0 && (caps & (1 << CAPSET_VIRGL2)) != 0)
		virgl(node);
	printf(failed ? "FAIL\n" : "PASS\n");
	return failed;
}
