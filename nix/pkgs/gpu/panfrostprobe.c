// panfrostprobe.c - asks a panfrost drm node for its gpu parameters and a mapped buffer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// ioctl numbers and structs follow mesa's include/drm-uapi/panfrost_drm.h (MIT), the write value
// job mesa's src/panfrost/genxml/v7.xml (MIT, mesa 26.2.6)

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define DRM_COMMAND_BASE	0x40

struct pan_create_bo { uint32_t size, flags, handle, pad; uint64_t offset; };
struct pan_mmap_bo { uint32_t handle, flags; uint64_t offset; };
struct pan_get_param { uint32_t param, pad; uint64_t value; };
struct pan_submit { uint64_t jc, in_syncs; uint32_t in_sync_count, out_sync; uint64_t bo_handles;
	uint32_t bo_handle_count, requirements, jm_ctx_handle, pad; };

#define PAN_SUBMIT	_IOWR('d', DRM_COMMAND_BASE + 0x00, struct pan_submit)
#define PAN_CREATE_BO	_IOWR('d', DRM_COMMAND_BASE + 0x02, struct pan_create_bo)
#define PAN_MMAP_BO	_IOWR('d', DRM_COMMAND_BASE + 0x03, struct pan_mmap_bo)
#define PAN_GET_PARAM	_IOWR('d', DRM_COMMAND_BASE + 0x04, struct pan_get_param)

static const char *const names[] = {
	"gpu_prod_id", "gpu_revision", "shader_present", "tiler_present", "l2_present",
	"stack_present", "as_present", "js_present", "l2_features", "core_features",
	"tiler_features", "mem_features", "mmu_features", "thread_features", "max_threads",
	"thread_max_workgroup_sz", "thread_max_barrier_sz", "coherency_features",
	"texture_features0", "texture_features1", "texture_features2", "texture_features3",
};

int
main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/dev/dri/renderD128";
	int fd = open(path, O_RDWR), bad = 0;

	if (fd < 0) {
		printf("panfrostprobe: open %s: %s\n", path, strerror(errno));
		return 1;
	}
	for (unsigned int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		struct pan_get_param p = { .param = i };
		if (ioctl(fd, PAN_GET_PARAM, &p) != 0) {
			printf("panfrostprobe: %s: %s\n", names[i], strerror(errno));
			bad++;
			continue;
		}
		printf("panfrostprobe: %-24s 0x%llx\n", names[i], (unsigned long long)p.value);
	}

	struct pan_create_bo bo = { .size = 65536 };
	if (ioctl(fd, PAN_CREATE_BO, &bo) != 0) {
		printf("panfrostprobe: create_bo: %s\n", strerror(errno));
		return 1;
	}
	printf("panfrostprobe: bo handle %u at gpu va 0x%llx\n", bo.handle, (unsigned long long)bo.offset);
	struct pan_mmap_bo mb = { .handle = bo.handle };
	if (ioctl(fd, PAN_MMAP_BO, &mb) != 0) {
		printf("panfrostprobe: mmap_bo: %s\n", strerror(errno));
		return 1;
	}
	volatile uint32_t *m = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)mb.offset);
	if (m == MAP_FAILED) {
		printf("panfrostprobe: mmap at 0x%llx: %s\n", (unsigned long long)mb.offset, strerror(errno));
		return 1;
	}
	m[0] = 0x600df00d;
	m[16383] = 0x12345678;
	printf("panfrostprobe: mapped bo reads back 0x%x 0x%x\n", m[0], m[16383]);

	// one write value job: header, then the payload at +32 (v7.xml Write Value Job)
	uint64_t target = bo.offset + 0x100;
	for (int i = 0; i < 64; i++)
		m[i] = 0;
	m[4] = 1u | (2u << 1) | (1u << 16);	// 64-bit descriptors, type write value, index 1
	m[8] = (uint32_t)target;
	m[9] = (uint32_t)(target >> 32);
	m[10] = 6;				// immediate 32
	m[12] = 0xcafe1234;
	struct pan_submit sb = { .jc = bo.offset, .bo_handles = (uintptr_t)&bo.handle, .bo_handle_count = 1 };
	if (ioctl(fd, PAN_SUBMIT, &sb) != 0) {
		printf("panfrostprobe: submit: %s\n", strerror(errno));
		return 1;
	}
	printf("panfrostprobe: write value job: target reads 0x%x, job status 0x%x\n", m[0x100 / 4], m[0]);
	if (m[0x100 / 4] != 0xcafe1234)
		bad++;
	printf("panfrostprobe: %s\n", bad == 0 ? "ok" : "some params failed");
	return bad != 0;
}
