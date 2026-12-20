// v3-capture.c - on linux on the X13s, what per-file page tables need from the reference driver:
// MSM_INFO_SET_IOVA's rules, two processes using the same gpu address for different buffers, and a
// ring with both processes' page table switches in it (for the devcoredump)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
//
// build on linux (linux-libc-dev provides drm.h):
//     cc -O2 -Wall -I/usr/include/drm -I../../include/uapi/drm -o v3-capture v3-capture.c
// on PureDarwin it ships as /usr/sbin/v3-capture (nix/pkgs/gpu/msmsync.nix), for the same runs: the
// rules output of the two systems should match line for line (msm-uapi.md lists the one deliberate
// difference, a failed move keeping its mapping)
// run:
//     ./v3-capture rules                  SET_IOVA's answers, one line per case
//     ./v3-capture same-iova [seconds]    two processes, the same addresses, their own data (default 60)
//     ./v3-capture alternate [n] [--hang] two processes taking turns, n submits each (default 4); with
//                                         --hang the last submit never ends, so the kernel writes a
//                                         devcoredump whose ring holds every switch
// node: /dev/dri/renderD128, or V3_NODE in the environment
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <drm.h>
#include <msm_drm.h>

#define CP_WAIT_REG_MEM 0x3c
#define CP_MEM_WRITE    0x3d

static const char *node(void) { return getenv("V3_NODE") ? getenv("V3_NODE") : "/dev/dri/renderD128"; }

static int
xopen(void)
{
	int fd = open(node(), O_RDWR | O_CLOEXEC);

	if (fd < 0) {
		perror(node());
		exit(1);
	}
	return fd;
}

static uint32_t
odd_parity(uint32_t v)
{
	return (0x9669 >> (0xf & (v ^ (v >> 4) ^ (v >> 8) ^ (v >> 12) ^ (v >> 16) ^ (v >> 20) ^ (v >> 24) ^
	    (v >> 28)))) & 1;
}

static uint32_t
pkt7(uint32_t opcode, uint32_t count)
{
	return 0x70000000 | count | odd_parity(count) << 15 | (opcode & 0x7f) << 16 | odd_parity(opcode) << 23;
}

static uint64_t
param(int fd, uint32_t p)
{
	struct drm_msm_param q = { .pipe = MSM_PIPE_3D0, .param = p };

	return ioctl(fd, DRM_IOCTL_MSM_GET_PARAM, &q) == 0 ? q.value : 0;
}

static int
bo_new(int fd, uint32_t size, uint32_t *handle)
{
	struct drm_msm_gem_new n = { .size = size, .flags = MSM_BO_WC };

	if (ioctl(fd, DRM_IOCTL_MSM_GEM_NEW, &n) != 0)
		return -errno;
	*handle = n.handle;
	return 0;
}

static void
bo_close(int fd, uint32_t handle)
{
	struct drm_gem_close c = { .handle = handle };

	ioctl(fd, DRM_IOCTL_GEM_CLOSE, &c);
}

// 0 or -errno, as the ioctl answered
static int
info(int fd, uint32_t handle, uint32_t what, uint64_t *value)
{
	struct drm_msm_gem_info i = { .handle = handle, .info = what, .value = *value };

	if (ioctl(fd, DRM_IOCTL_MSM_GEM_INFO, &i) != 0)
		return -errno;
	*value = i.value;
	return 0;
}

static int
set_iova(int fd, uint32_t handle, uint64_t iova)
{
	return info(fd, handle, MSM_INFO_SET_IOVA, &iova);
}

static uint64_t
get_iova(int fd, uint32_t handle)
{
	uint64_t v = 0;

	return info(fd, handle, MSM_INFO_GET_IOVA, &v) == 0 ? v : (uint64_t)-1;
}

static void *
bo_map(int fd, uint32_t handle, uint32_t size)
{
	uint64_t off = 0;
	void *p;

	if (info(fd, handle, MSM_INFO_GET_OFFSET, &off) != 0)
		return NULL;
	p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)off);
	return p == MAP_FAILED ? NULL : p;
}

// by name, so the output of a run on linux and one on PureDarwin (other errno numbers) compare
static const char *
err(int e)
{
	static const struct { int e; const char *name; } names[] = {
		{ ENOSPC, "ENOSPC" }, { EBUSY, "EBUSY" }, { EINVAL, "EINVAL" }, { ENOENT, "ENOENT" },
		{ ENOMEM, "ENOMEM" }, { EFAULT, "EFAULT" }, { ETIMEDOUT, "ETIMEDOUT" }, { EPERM, "EPERM" },
		{ EACCES, "EACCES" }, { EAGAIN, "EAGAIN" }, { ENODEV, "ENODEV" }, { E2BIG, "E2BIG" },
	};
	static char buf[64];

	if (e == 0)
		return "0";
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		if (names[i].e == -e)
			return names[i].name;
	snprintf(buf, sizeof(buf), "errno %d", -e);
	return buf;
}

// MARK: - rules

#define SZ	0x10000u	// every buffer in the rules is 64 KiB

static void
rule(const char *what, int e)
{
	printf("rules: %-62s %s\n", what, err(e));
}

// a fresh buffer at iova: the answer, and the buffer closed again unless keep
static int
fresh(int fd, uint64_t iova, uint32_t size, uint32_t *keep)
{
	uint32_t h;
	int e = bo_new(fd, size, &h);

	if (e == 0)
		e = set_iova(fd, h, iova);
	if (keep != NULL && e == 0)
		*keep = h;
	else
		bo_close(fd, h);
	return e;
}

// is [iova, iova + SZ) free in fd's space: a probe buffer there, closed again
static const char *
probe(int fd, uint64_t iova)
{
	int e = fresh(fd, iova, SZ, NULL);

	return e == 0 ? "free" : err(e);
}

static void
rules(void)
{
	int fd = xopen(), fd2;
	uint64_t start = param(fd, MSM_PARAM_VA_START), size = param(fd, MSM_PARAM_VA_SIZE), end = start + size;
	uint64_t base = start + 0x10000000ull;	// clear of anything a kernel could have placed
	uint32_t a, b;
	char what[160];

	printf("rules: VA_START 0x%llx VA_SIZE 0x%llx PP_PGTABLE %llu\n", (unsigned long long)start,
	    (unsigned long long)size, (unsigned long long)param(fd, MSM_PARAM_PP_PGTABLE));

	// 1. placement against one buffer that stays at base the whole time
	rule("A: a 64 KiB buffer at base (VA_START + 256 MiB)", fresh(fd, base, SZ, &a));
	snprintf(what, sizeof(what), "  GET_IOVA(A) answers 0x%llx", (unsigned long long)get_iova(fd, a));
	rule(what, 0);
	rule("B at exactly A's address", fresh(fd, base, SZ, NULL));
	rule("B overlapping A's start (base - 60 KiB)", fresh(fd, base - SZ + 0x1000, SZ, NULL));
	rule("B overlapping A's end (base + 60 KiB)", fresh(fd, base + SZ - 0x1000, SZ, NULL));
	rule("B right after A (base + 64 KiB)", fresh(fd, base + SZ, SZ, NULL));
	rule("B right before A (base - 64 KiB)", fresh(fd, base - SZ, SZ, NULL));
	snprintf(what, sizeof(what), "  GET_IOVA(A) still answers 0x%llx", (unsigned long long)get_iova(fd, a));
	rule(what, 0);

	// 2. alignment and range, each on a fresh buffer in empty space
	rule("unaligned by one byte (base + 2 MiB + 1)", fresh(fd, base + 0x200001, SZ, NULL));
	rule("aligned to 2 KiB only (base + 2 MiB + 2 KiB)", fresh(fd, base + 0x200800, SZ, NULL));
	rule("aligned to 4 KiB, not 64 KiB (base + 2 MiB + 4 KiB)", fresh(fd, base + 0x201000, SZ, NULL));
	rule("4 KiB below VA_START", fresh(fd, start - 0x1000, SZ, NULL));
	rule("the last 64 KiB of the range (end - 64 KiB)", fresh(fd, end - SZ, SZ, NULL));
	rule("crossing the end (end - 4 KiB)", fresh(fd, end - 0x1000, SZ, NULL));
	rule("at the end (VA_START + VA_SIZE)", fresh(fd, end, SZ, NULL));
	rule("in the TTBR1 half (1 << 48)", fresh(fd, 1ull << 48, SZ, NULL));
	rule("a 5000-byte buffer (base + 16 MiB)", fresh(fd, base + 0x1000000, 5000, &b));
	snprintf(what, sizeof(what), "  then a buffer at base + 16 MiB + 4 KiB: %s", probe(fd, base + 0x1001000));
	rule(what, 0);
	bo_close(fd, b);

	// 3. changing an address: A has base
	rule("A again at the same address", set_iova(fd, a, base));
	rule("A moved to base + 4 MiB", set_iova(fd, a, base + 0x400000));
	snprintf(what, sizeof(what), "  GET_IOVA(A) answers 0x%llx; base is %s, base + 4 MiB is %s",
	    (unsigned long long)get_iova(fd, a), probe(fd, base), probe(fd, base + 0x400000));
	rule(what, 0);
	bo_close(fd, a);

	// 4. clearing with 0
	rule("C at base + 8 MiB", fresh(fd, base + 0x800000, SZ, &a));
	rule("C set to 0 (clear?)", set_iova(fd, a, 0));
	snprintf(what, sizeof(what), "  base + 8 MiB is then %s", probe(fd, base + 0x800000));
	rule(what, 0);
	rule("C given base + 12 MiB after the clear", set_iova(fd, a, base + 0xc00000));
	snprintf(what, sizeof(what), "  GET_IOVA(C) answers 0x%llx", (unsigned long long)get_iova(fd, a));
	rule(what, 0);
	bo_close(fd, a);
	rule("address 0 on a fresh buffer", fresh(fd, 0, SZ, NULL));

	// 5. closing frees the address
	rule("D at base + 20 MiB, then closed", fresh(fd, base + 0x1400000, SZ, NULL));
	snprintf(what, sizeof(what), "  base + 20 MiB is then %s", probe(fd, base + 0x1400000));
	rule(what, 0);

	// 6. the kernel's own picks against chosen addresses
	if (bo_new(fd, SZ, &b) == 0) {
		uint64_t k = get_iova(fd, b);

		snprintf(what, sizeof(what), "E: GET_IOVA first (kernel picked 0x%llx), then SET_IOVA base + 24 MiB",
		    (unsigned long long)k);
		rule(what, set_iova(fd, b, base + 0x1800000));
		snprintf(what, sizeof(what), "  then SET_IOVA(E) to the picked address itself");
		rule(what, set_iova(fd, b, k));
		snprintf(what, sizeof(what), "  a buffer at the picked address 0x%llx: %s", (unsigned long long)k,
		    probe(fd, k));
		rule(what, 0);
		bo_close(fd, b);
	}
	if (fresh(fd, base + 0x2000000, SZ, &b) == 0) {
		snprintf(what, sizeof(what), "F: chosen base + 32 MiB, then GET_IOVA(F) answers 0x%llx",
		    (unsigned long long)get_iova(fd, b));
		rule(what, 0);
		bo_close(fd, b);
	}

	// 7. another open of the node, and a dma-buf between the two
	fd2 = xopen();
	rule("G at base + 40 MiB in the first open", fresh(fd, base + 0x2800000, SZ, &a));
	snprintf(what, sizeof(what), "  base + 40 MiB in a second open of the node is %s", probe(fd2, base + 0x2800000));
	rule(what, 0);
	{
		struct drm_prime_handle ex = { .handle = a, .flags = DRM_CLOEXEC | DRM_RDWR };
		struct drm_prime_handle im = { 0 };

		if (ioctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &ex) == 0) {
			im.fd = ex.fd;
			if (ioctl(fd2, DRM_IOCTL_PRIME_FD_TO_HANDLE, &im) == 0) {
				rule("G imported into the second open, given base + 48 MiB there",
				    set_iova(fd2, im.handle, base + 0x3000000));
				snprintf(what, sizeof(what), "  GET_IOVA(G) in the first open still answers 0x%llx",
				    (unsigned long long)get_iova(fd, a));
				rule(what, 0);
				rule("  the importer giving it base + 40 MiB as well, after closing that",
				    (set_iova(fd2, im.handle, 0), set_iova(fd2, im.handle, base + 0x2800000)));
			} else
				rule("dma-buf import", -errno);
			close(ex.fd);
		} else
			rule("dma-buf export", -errno);
	}
	// the same buffer imported back into its own open is the same handle
	close(fd2);
	bo_close(fd, a);
	close(fd);
}

// MARK: - submits

struct client {
	int fd;
	uint32_t ib, dst, queue;
	uint32_t *ibp;
	volatile uint32_t *dstp;
	uint64_t ib_iova, dst_iova;
};

// a client with its ib and dst at the given addresses (the same in every process)
static int
client_new(struct client *c, uint64_t ib_iova, uint64_t dst_iova)
{
	struct drm_msm_submitqueue q = { 0 };
	int e;

	c->fd = xopen();
	c->ib_iova = ib_iova;
	c->dst_iova = dst_iova;
	if ((e = bo_new(c->fd, SZ, &c->ib)) != 0 || (e = bo_new(c->fd, SZ, &c->dst)) != 0 ||
	    (e = set_iova(c->fd, c->ib, ib_iova)) != 0 || (e = set_iova(c->fd, c->dst, dst_iova)) != 0)
		return e;
	if ((c->ibp = bo_map(c->fd, c->ib, SZ)) == NULL || (c->dstp = bo_map(c->fd, c->dst, SZ)) == NULL)
		return -ENOMEM;
	if (ioctl(c->fd, DRM_IOCTL_MSM_SUBMITQUEUE_NEW, &q) != 0)
		return -errno;
	c->queue = q.id;
	return 0;
}

// one submit writing value into dst word 0, or (hang) waiting forever for dst word 1 to be 0xdeadbeef;
// the fence back
static int
client_submit(struct client *c, uint32_t value, int hang, uint32_t *fence)
{
	struct drm_msm_gem_submit_bo bos[2] = {
		{ .flags = MSM_SUBMIT_BO_READ, .handle = c->ib },
		{ .flags = MSM_SUBMIT_BO_WRITE, .handle = c->dst },
	};
	struct drm_msm_gem_submit_cmd cmd = { .type = MSM_SUBMIT_CMD_BUF, .submit_idx = 0 };
	struct drm_msm_gem_submit s = {
		.flags = MSM_PIPE_3D0, .nr_bos = 2, .bos = (uintptr_t)bos, .nr_cmds = 1, .cmds = (uintptr_t)&cmd,
		.queueid = c->queue,
	};
	uint32_t *p = c->ibp, n = 0;

	if (!hang) {
		p[n++] = pkt7(CP_MEM_WRITE, 3);
		p[n++] = (uint32_t)c->dst_iova;
		p[n++] = (uint32_t)(c->dst_iova >> 32);
		p[n++] = value;
	} else {
		// FUNCTION WRITE_EQ (3), POLL_MEMORY (bit 4), address, ref, mask, delay [XML pm4]
		uint64_t a = c->dst_iova + 4;

		c->dstp[1] = 0;
		p[n++] = pkt7(CP_WAIT_REG_MEM, 6);
		p[n++] = 3 | 1 << 4;
		p[n++] = (uint32_t)a;
		p[n++] = (uint32_t)(a >> 32);
		p[n++] = 0xdeadbeef;
		p[n++] = 0xffffffff;
		p[n++] = 0x10;
	}
	cmd.size = n * 4;
	__sync_synchronize();
	if (ioctl(c->fd, DRM_IOCTL_MSM_GEM_SUBMIT, &s) != 0)
		return -errno;
	*fence = s.fence;
	return 0;
}

static double
mono_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

// MSM_WAIT_FENCE with an absolute CLOCK_MONOTONIC deadline, as Mesa passes it; a failure says how
// long it took, which tells a deadline already past (the clocks disagree) from a gpu that is stuck
static int
client_wait(struct client *c, uint32_t fence, int seconds)
{
	struct timespec now;
	struct drm_msm_wait_fence w = { .fence = fence, .queueid = c->queue };
	double t0 = mono_ms();
	int e;

	clock_gettime(CLOCK_MONOTONIC, &now);
	w.timeout.tv_sec = now.tv_sec + seconds;
	w.timeout.tv_nsec = now.tv_nsec;
	e = ioctl(c->fd, DRM_IOCTL_MSM_WAIT_FENCE, &w) == 0 ? 0 : -errno;
	if (e != 0)
		printf("wait: fence %u answered %s after %.1f ms (deadline %lld.%09ld)\n", fence, err(e), mono_ms() - t0,
		    (long long)w.timeout.tv_sec, (long)w.timeout.tv_nsec);
	return e;
}

#define IB_IOVA		0x100200000ull
#define DST_IOVA	0x100300000ull

// one process of same-iova: write its own values at the shared addresses, check it reads them back
static int
same_iova_child(int id, int seconds)
{
	struct client c;
	time_t end = time(NULL) + seconds;
	unsigned long ok = 0, bad = 0;
	uint32_t v = (uint32_t)id << 28, fence;
	int e;

	if ((e = client_new(&c, IB_IOVA, DST_IOVA)) != 0) {
		printf("same-iova: process %d: setup %s\n", id, err(e));
		return 1;
	}
	while (time(NULL) < end) {
		c.dstp[0] = 0;
		v = (v & 0xf0000000u) | ((v + 1) & 0x0fffffffu);
		if ((e = client_submit(&c, v, 0, &fence)) != 0) {
			printf("same-iova: process %d: submit %lu: %s\n", id, ok + bad, err(e));
			return 1;
		}
		if ((e = client_wait(&c, fence, 5)) != 0) {
			printf("same-iova: process %d: wait for submit %lu (fence %u): %s; dst reads 0x%08x, wrote 0x%08x\n",
			    id, ok + bad, fence, err(e), c.dstp[0], v);
			return 1;
		}
		if (c.dstp[0] == v)
			ok++;
		else if (bad++ < 5)
			printf("same-iova: process %d: read 0x%08x, wrote 0x%08x\n", id, c.dstp[0], v);
	}
	printf("same-iova: process %d (pid %d): %lu submits read back their own value, %lu did not\n", id, getpid(),
	    ok, bad);
	return bad != 0 || ok == 0;
}

static int
same_iova(int seconds)
{
	int status, failed = 0;

	printf("same-iova: two processes, ib at 0x%llx and dst at 0x%llx in each, %d s\n",
	    (unsigned long long)IB_IOVA, (unsigned long long)DST_IOVA, seconds);
	for (int i = 1; i <= 2; i++)
		if (fork() == 0)
			_exit(same_iova_child(i, seconds));
	while (wait(&status) > 0)
		failed |= !WIFEXITED(status) || WEXITSTATUS(status) != 0;
	printf("same-iova: %s\n", failed ? "FAILED" : "ok");
	return failed;
}

// two processes take turns through a pair of pipes, so the ring alternates A, B, A, B
static int
alternate(int n, int hang)
{
	int ab[2], ba[2], status;
	char t = 0;

	if (pipe(ab) != 0 || pipe(ba) != 0)
		return 1;
	for (int id = 0; id < 2; id++) {
		if (fork() != 0)
			continue;
		int in = id == 0 ? ba[0] : ab[0], out = id == 0 ? ab[1] : ba[1];
		struct client c;
		uint32_t fence;
		int e;

		if ((e = client_new(&c, IB_IOVA, DST_IOVA)) != 0) {
			printf("alternate: process %d: setup %s\n", id, err(e));
			_exit(1);
		}
		for (int i = 0; i < n; i++) {
			if (id == 1 || i > 0)
				(void)read(in, &t, 1);
			e = client_submit(&c, 0xa0000000u | id << 16 | i, 0, &fence);
			e = e ? e : client_wait(&c, fence, 5);
			printf("alternate: process %d (pid %d) submit %d fence %u: %s, read 0x%08x\n", id, getpid(), i,
			    fence, err(e), c.dstp[0]);
			fflush(stdout);
			(void)write(out, &t, 1);
		}
		if (hang && id == 0) {
			(void)read(in, &t, 1);
			e = client_submit(&c, 0, 1, &fence);
			printf("alternate: process 0 submitted the hang (fence %u): %s; waiting for the kernel's recovery\n",
			    fence, err(e));
			fflush(stdout);
			e = client_wait(&c, fence, 20);
			printf("alternate: hang wait answered %s; the devcoredump is in /sys/class/devcoredump\n", err(e));
		}
		_exit(0);
	}
	while (wait(&status) > 0)
		;
	return 0;
}

int
main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc > 1 && strcmp(argv[1], "rules") == 0) {
		rules();
		return 0;
	}
	if (argc > 1 && strcmp(argv[1], "same-iova") == 0)
		return same_iova(argc > 2 ? atoi(argv[2]) : 60);
	if (argc > 1 && strcmp(argv[1], "alternate") == 0) {
		int n = argc > 2 && argv[2][0] != '-' ? atoi(argv[2]) : 4;

		return alternate(n, argc > 2 && strcmp(argv[argc - 1], "--hang") == 0);
	}
	fprintf(stderr, "usage: %s rules | same-iova [seconds] | alternate [n] [--hang]\n", argv[0]);
	return 2;
}
