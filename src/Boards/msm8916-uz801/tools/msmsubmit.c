// SPDX-License-Identifier: MIT
// msmsubmit: end-to-end msm uapi check, a command buffer that makes the gpu write a word to memory
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

// msm uapi structs and encodings (Mesa include/drm-uapi/msm_drm.h, MIT)
struct drm_msm_timespec { int64_t tv_sec, tv_nsec; };
struct drm_msm_gem_new { uint64_t size; uint32_t flags, handle; };
struct drm_msm_gem_info { uint32_t handle, info; uint64_t value; uint32_t len, pad; };
struct drm_msm_gem_submit_cmd { uint32_t type, submit_idx, submit_offset, size, pad, nr_relocs; uint64_t relocs; };
struct drm_msm_gem_submit_bo { uint32_t flags, handle; uint64_t presumed; };
struct drm_msm_gem_submit {
	uint32_t flags, fence, nr_bos, nr_cmds; uint64_t bos, cmds; int32_t fence_fd; uint32_t queueid;
	uint64_t in_syncobjs, out_syncobjs; uint32_t nr_in_syncobjs, nr_out_syncobjs, syncobj_stride, pad;
};
struct drm_msm_wait_fence { uint32_t fence, flags; struct drm_msm_timespec timeout; uint32_t queueid; };
struct drm_msm_submitqueue { uint32_t flags, prio, id; };

#define B 'd'
#define C 0x40
#define GEM_NEW _IOWR(B, C + 0x02, struct drm_msm_gem_new)
#define GEM_INFO _IOWR(B, C + 0x03, struct drm_msm_gem_info)
#define GEM_SUBMIT _IOWR(B, C + 0x06, struct drm_msm_gem_submit)
#define WAIT_FENCE _IOW(B, C + 0x07, struct drm_msm_wait_fence)
#define QUEUE_NEW _IOWR(B, C + 0x0A, struct drm_msm_submitqueue)

// type 3 packet with opcode CP_MEM_WRITE (0x3d) from the freedreno pm4 database
#define PKT3(op, n) ((3u << 30) | (((uint32_t)(n) - 1) << 16) | ((uint32_t)(op) << 8))

static int
bo(int fd, uint32_t size, uint32_t *handle, uint64_t *iova, volatile uint32_t **map)
{
	struct drm_msm_gem_new n = { .size = size, .flags = 0x00020000 };
	struct drm_msm_gem_info i = { .info = 1 }, o = { .info = 0 };

	if (ioctl(fd, GEM_NEW, &n) != 0)
		return -1;
	i.handle = o.handle = n.handle;
	if (ioctl(fd, GEM_INFO, &i) != 0 || ioctl(fd, GEM_INFO, &o) != 0)
		return -1;
	void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)o.value);
	if (p == MAP_FAILED)
		return -1;
	*handle = n.handle;
	*iova = i.value;
	*map = p;
	return 0;
}

int
main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : "/dev/dri/renderD128";
	int fd = open(node, O_RDWR);
	uint32_t hcmd, hdst;
	uint64_t icmd, idst;
	volatile uint32_t *cmd, *dst;

	if (fd < 0) {
		perror(node);
		return 1;
	}
	if (bo(fd, 4096, &hcmd, &icmd, &cmd) != 0 || bo(fd, 4096, &hdst, &idst, &dst) != 0) {
		printf("bo setup failed: %s\n", strerror(errno));
		return 1;
	}
	printf("cmd bo iova 0x%llx, dst bo iova 0x%llx\n", (unsigned long long)icmd,
	    (unsigned long long)idst);
	dst[0] = 0;
	cmd[0] = PKT3(0x3d, 2);
	cmd[1] = (uint32_t)idst;
	cmd[2] = 0xcafe1234;

	struct drm_msm_submitqueue q = { 0 };
	if (ioctl(fd, QUEUE_NEW, &q) != 0) {
		printf("queue: %s\n", strerror(errno));
		return 1;
	}
	struct drm_msm_gem_submit_bo bos[2] = { { .flags = 1, .handle = hcmd }, { .flags = 2, .handle = hdst } };
	struct drm_msm_gem_submit_cmd cmds[1] = { { .type = 1, .submit_idx = 0, .submit_offset = 0, .size = 12 } };
	struct drm_msm_gem_submit s = { .flags = 0x10, .nr_bos = 2, .nr_cmds = 1,
		.bos = (uintptr_t)bos, .cmds = (uintptr_t)cmds, .queueid = q.id };
	if (ioctl(fd, GEM_SUBMIT, &s) != 0) {
		printf("submit: %s\n", strerror(errno));
		return 1;
	}
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	struct drm_msm_wait_fence w = { .fence = s.fence, .queueid = q.id,
		.timeout = { now.tv_sec + 2, now.tv_nsec } };
	int r = ioctl(fd, WAIT_FENCE, &w);
	printf("fence %u: wait %s, gpu wrote 0x%08x (want 0xcafe1234)\n", s.fence,
	    r == 0 ? "ok" : strerror(errno), dst[0]);
	return dst[0] == 0xcafe1234 ? 0 : 2;
}
