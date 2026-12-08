// SPDX-License-Identifier: MIT
// msmparams: asks a running msm drm driver what it reports to userspace (black-box observation tool)
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

// the ioctl encodings from the drm and msm uapi (Mesa's include/drm-uapi, MIT)
struct drm_version {
	int version_major, version_minor, version_patchlevel;
	size_t name_len; char *name;
	size_t date_len; char *date;
	size_t desc_len; char *desc;
};
struct drm_msm_param { uint32_t pipe, param; uint64_t value; uint32_t len, pad; };
struct drm_msm_gem_new { uint64_t size; uint32_t flags, handle; };
struct drm_msm_gem_info { uint32_t handle, info; uint64_t value; uint32_t len, pad; };
struct drm_msm_submitqueue { uint32_t flags, prio, id; };

#define DRM_IOCTL_BASE 'd'
#define DRM_COMMAND_BASE 0x40
#define DRM_IOCTL_VERSION _IOWR(DRM_IOCTL_BASE, 0x00, struct drm_version)
#define MSM_GET_PARAM _IOWR(DRM_IOCTL_BASE, DRM_COMMAND_BASE + 0x00, struct drm_msm_param)
#define MSM_GEM_NEW _IOWR(DRM_IOCTL_BASE, DRM_COMMAND_BASE + 0x02, struct drm_msm_gem_new)
#define MSM_GEM_INFO _IOWR(DRM_IOCTL_BASE, DRM_COMMAND_BASE + 0x03, struct drm_msm_gem_info)
#define MSM_SUBMITQUEUE_NEW _IOWR(DRM_IOCTL_BASE, DRM_COMMAND_BASE + 0x0A, struct drm_msm_submitqueue)

static const char *names[] = { "", "GPU_ID", "GMEM_SIZE", "CHIP_ID", "MAX_FREQ", "TIMESTAMP",
	"GMEM_BASE", "PRIORITIES", "PP_PGTABLE", "FAULTS", "SUSPENDS", "SYSPROF", "COMM", "CMDLINE",
	"VA_START", "VA_SIZE", "HIGHEST_BANK_BIT", "RAYTRACING", "UBWC_SWIZZLE", "MACROTILE_MODE",
	"UCHE_TRAP_BASE", "HAS_PRR" };

int
main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : "/dev/dri/renderD128";
	int fd = open(node, O_RDWR);
	char name[64] = { 0 }, date[64] = { 0 }, desc[128] = { 0 };

	if (fd < 0) {
		perror(node);
		return 1;
	}
	struct drm_version v = { .name_len = sizeof(name) - 1, .name = name,
		.date_len = sizeof(date) - 1, .date = date, .desc_len = sizeof(desc) - 1, .desc = desc };
	if (ioctl(fd, DRM_IOCTL_VERSION, &v) == 0)
		printf("version %d.%d.%d name %s date %s desc %s\n", v.version_major,
		    v.version_minor, v.version_patchlevel, name, date, desc);
	for (uint32_t p = 1; p < sizeof(names) / sizeof(names[0]); p++) {
		struct drm_msm_param r = { .pipe = 0x10, .param = p };
		if (ioctl(fd, MSM_GET_PARAM, &r) == 0)
			printf("param %-16s 0x%llx (%llu)\n", names[p], (unsigned long long)r.value,
			    (unsigned long long)r.value);
		else
			printf("param %-16s error %d (%s)\n", names[p], errno, strerror(errno));
	}
	for (int i = 0; i < 3; i++) {
		struct drm_msm_gem_new n = { .size = 4096 << i, .flags = 0x00020000 };
		if (ioctl(fd, MSM_GEM_NEW, &n) != 0) {
			printf("gem_new error %d\n", errno);
			break;
		}
		struct drm_msm_gem_info iova = { .handle = n.handle, .info = 1 };
		struct drm_msm_gem_info off = { .handle = n.handle, .info = 0 };
		int a = ioctl(fd, MSM_GEM_INFO, &iova), b = ioctl(fd, MSM_GEM_INFO, &off);
		printf("bo %u size %llu: iova %s0x%llx, mmap offset %s0x%llx\n", n.handle,
		    (unsigned long long)n.size, a ? "error " : "", (unsigned long long)iova.value,
		    b ? "error " : "", (unsigned long long)off.value);
	}
	for (uint32_t prio = 0; prio < 4; prio++) {
		struct drm_msm_submitqueue q = { .flags = 0, .prio = prio };
		int r = ioctl(fd, MSM_SUBMITQUEUE_NEW, &q);
		printf("submitqueue prio %u: %s id %u\n", prio, r ? strerror(errno) : "ok", q.id);
	}
	return 0;
}
