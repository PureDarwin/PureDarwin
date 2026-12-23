// msmsync.c - PDDRMmsm's binary syncobjs end to end through the msm uapi, without mesa or libdrm
// (x13s-vulkan-runbook.md V2 gate): out syncobjs, in syncobjs with reset, a sync file export
// that is polled and selected on while its fence is still pending, and a chain of submits each
// waiting on the one before
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include <drm.h>
#include <msm_drm.h>

#define CP_MEM_WRITE	0x3d
#define FOREVER		INT64_MAX	// SYNCOBJ_WAIT's deadline: the alarm below bounds every wait

static int fd = -1, failed;
static const char *step = "start";

static void
check(int ok, const char *what)
{
	printf("msmsync: %-52s %s\n", what, ok ? "ok" : "FAILED");
	if (!ok) {
		printf("msmsync:   errno %d (%s)\n", errno, strerror(errno));
		failed = 1;
	}
}

// a wait that never returns is the failure this tool is looking for: say so instead of hanging
static void
on_alarm(int sig)
{
	char msg[160];
	int n = snprintf(msg, sizeof(msg), "msmsync: %-52s FAILED (hung for 10 s)\n", step);

	(void)sig;
	(void)write(1, msg, n);
	_exit(2);
}

static void
on_usr1(int sig)
{
	(void)sig;
}

static void
begin(const char *what)
{
	step = what;
	alarm(10);
}

static int
xioctl(unsigned long req, void *arg)
{
	int r;

	do
		r = ioctl(fd, req, arg);
	while (r == -1 && (errno == EINTR || errno == EAGAIN));
	return r;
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

struct bo {
	uint32_t handle;
	uint64_t iova;
	void *cpu;
	size_t size;
};

static int
bo_new(struct bo *b, size_t size)
{
	struct drm_msm_gem_new n = { .size = size, .flags = MSM_BO_WC };
	struct drm_msm_gem_info iova = { .info = MSM_INFO_GET_IOVA }, off = { .info = MSM_INFO_GET_OFFSET };

	if (xioctl(DRM_IOCTL_MSM_GEM_NEW, &n) != 0)
		return -1;
	b->handle = iova.handle = off.handle = n.handle;
	b->size = size;
	if (xioctl(DRM_IOCTL_MSM_GEM_INFO, &iova) != 0 || xioctl(DRM_IOCTL_MSM_GEM_INFO, &off) != 0)
		return -1;
	b->iova = iova.value;
	b->cpu = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)off.value);
	return b->cpu == MAP_FAILED ? -1 : 0;
}

static struct bo ib, dst, big;
static uint32_t queue;

// one ib: CP_MEM_WRITE of value into dst's word slot, at ib's dword at (4 dwords per slot)
static uint32_t
ib_write(uint32_t at, uint32_t slot, uint32_t value)
{
	uint32_t *p = (uint32_t *)ib.cpu + at;
	uint64_t a = dst.iova + slot * 4ull;

	p[0] = pkt7(CP_MEM_WRITE, 3);
	p[1] = (uint32_t)a;
	p[2] = (uint32_t)(a >> 32);
	p[3] = value;
	return at * 4;
}

static uint32_t
marker(uint32_t slot)
{
	return ((volatile uint32_t *)dst.cpu)[slot];
}

// a submit of ib's slot, with in and out syncobjs (handle 0 for none)
static int
submit(uint32_t slot, uint32_t value, uint32_t in, uint32_t in_flags, uint32_t out)
{
	struct drm_msm_gem_submit_bo bos[2] = {
		{ .flags = MSM_SUBMIT_BO_READ, .handle = ib.handle },
		{ .flags = MSM_SUBMIT_BO_WRITE, .handle = dst.handle },
	};
	struct drm_msm_gem_submit_cmd cmd = {
		.type = MSM_SUBMIT_CMD_BUF, .submit_idx = 0, .submit_offset = ib_write(slot * 4, slot, value),
		.size = 16,
	};
	struct drm_msm_syncobj sin = { .handle = in, .flags = in_flags }, sout = { .handle = out };
	struct drm_msm_gem_submit s = {
		.flags = MSM_PIPE_3D0 | MSM_SUBMIT_NO_IMPLICIT | (in ? MSM_SUBMIT_SYNCOBJ_IN : 0) |
		    (out ? MSM_SUBMIT_SYNCOBJ_OUT : 0),
		.nr_bos = 2, .bos = (uintptr_t)bos, .nr_cmds = 1, .cmds = (uintptr_t)&cmd, .queueid = queue,
		.in_syncobjs = (uintptr_t)&sin, .nr_in_syncobjs = in ? 1 : 0,
		.out_syncobjs = (uintptr_t)&sout, .nr_out_syncobjs = out ? 1 : 0,
		.syncobj_stride = sizeof(struct drm_msm_syncobj),
	};

	((volatile uint32_t *)dst.cpu)[slot] = 0;
	__sync_synchronize();
	return xioctl(DRM_IOCTL_MSM_GEM_SUBMIT, &s);
}

// a job long enough to still be running when the cpu looks: the big ib (CP_MEM_WRITEs of 16000
// dwords over dst, again and again) LONG_PASSES times in one submit, its fence into out. The cp
// writes about 85 MB/s this way (X13s, 8 December 2026): 64 passes took 3.1 s, 16 take about 0.8
#define BIG_SIZE	(4u << 20)
#define BIG_WORDS	16000u
#define LONG_PASSES	16

static void
big_fill(void)
{
	uint32_t *p = big.cpu, at = 0;

	while (at + 3 + BIG_WORDS <= BIG_SIZE / 4) {
		p[at++] = pkt7(CP_MEM_WRITE, 2 + BIG_WORDS);
		p[at++] = (uint32_t)dst.iova;
		p[at++] = (uint32_t)(dst.iova >> 32);
		for (uint32_t i = 0; i < BIG_WORDS; i++)
			p[at++] = 0x0b16b00u + i;
	}
	big.size = at * 4;     // the length the cmds run
}

static int
submit_long(uint32_t out)
{
	struct drm_msm_gem_submit_bo bos[2] = {
		{ .flags = MSM_SUBMIT_BO_READ, .handle = big.handle },
		{ .flags = MSM_SUBMIT_BO_WRITE, .handle = dst.handle },
	};
	struct drm_msm_gem_submit_cmd cmds[LONG_PASSES];
	struct drm_msm_syncobj sout = { .handle = out };
	struct drm_msm_gem_submit s = {
		.flags = MSM_PIPE_3D0 | MSM_SUBMIT_NO_IMPLICIT | MSM_SUBMIT_SYNCOBJ_OUT,
		.nr_bos = 2, .bos = (uintptr_t)bos, .nr_cmds = LONG_PASSES, .cmds = (uintptr_t)cmds, .queueid = queue,
		.out_syncobjs = (uintptr_t)&sout, .nr_out_syncobjs = 1, .syncobj_stride = sizeof(sout),
	};

	for (int i = 0; i < LONG_PASSES; i++)
		cmds[i] = (struct drm_msm_gem_submit_cmd){ .type = MSM_SUBMIT_CMD_BUF, .size = (uint32_t)big.size };
	return xioctl(DRM_IOCTL_MSM_GEM_SUBMIT, &s);
}

static int
export_sync_file(uint32_t h)
{
	struct drm_syncobj_handle e = { .handle = h, .flags = DRM_SYNCOBJ_HANDLE_TO_FD_FLAGS_EXPORT_SYNC_FILE, .fd = -1 };

	return xioctl(DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD, &e) == 0 ? e.fd : -1;
}

static uint32_t
syncobj_new(uint32_t flags)
{
	struct drm_syncobj_create c = { .flags = flags };

	return xioctl(DRM_IOCTL_SYNCOBJ_CREATE, &c) == 0 ? c.handle : 0;
}

static void
syncobj_destroy(uint32_t h)
{
	struct drm_syncobj_destroy d = { .handle = h };

	(void)xioctl(DRM_IOCTL_SYNCOBJ_DESTROY, &d);
}

// 0 once it signalled; timeout 0 asks without waiting
static int
syncobj_wait_flags(uint32_t h, int64_t timeout, uint32_t flags)
{
	struct drm_syncobj_wait w = {
		.handles = (uintptr_t)&h, .count_handles = 1, .timeout_nsec = timeout,
		.flags = DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL | flags,
	};

	return xioctl(DRM_IOCTL_SYNCOBJ_WAIT, &w);
}

static int
syncobj_wait(uint32_t h, int64_t timeout)
{
	return syncobj_wait_flags(h, timeout, 0);
}

// an absolute deadline ms from now, on CLOCK_MONOTONIC as Mesa computes one
static int64_t
deadline_in(int ms)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec * 1000000000ll + t.tv_nsec + (int64_t)ms * 1000000ll;
}

static double
now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

int
main(int argc, char **argv)
{
	const char *node = argc > 1 ? argv[1] : "/dev/dri/renderD128";
	int chain = argc > 2 ? atoi(argv[2]) : 1000;
	struct drm_get_cap cap = { .capability = DRM_CAP_SYNCOBJ };
	struct drm_msm_submitqueue q = { .flags = 0, .prio = 0 };
	uint32_t a, b, c;

	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGALRM, on_alarm);
	signal(SIGUSR1, on_usr1);
	begin("open");
	fd = open(node, O_RDWR | O_CLOEXEC);
	check(fd >= 0, node);
	if (fd < 0)
		return 1;
	check(xioctl(DRM_IOCTL_GET_CAP, &cap) == 0 && cap.value == 1, "DRM_CAP_SYNCOBJ is 1");
	cap.capability = DRM_CAP_SYNCOBJ_TIMELINE;
	check(xioctl(DRM_IOCTL_GET_CAP, &cap) == 0 && cap.value == 0, "DRM_CAP_SYNCOBJ_TIMELINE is 0 (not offered)");
	check(xioctl(DRM_IOCTL_MSM_SUBMITQUEUE_NEW, &q) == 0, "submitqueue");
	queue = q.id;
	if (bo_new(&ib, 65536) != 0 || bo_new(&dst, 65536) != 0 || bo_new(&big, BIG_SIZE) != 0) {
		check(0, "buffers");
		return 1;
	}

	// 1. a submit with an out syncobj, waited on with SYNCOBJ_WAIT
	begin("out syncobj");
	a = syncobj_new(0);
	check(a != 0, "SYNCOBJ_CREATE");
	check(syncobj_wait(a, 0) == -1 && errno == EINVAL, "an empty syncobj has nothing to wait on (EINVAL)");
	check(submit(0, 0xc0ffee01, 0, 0, a) == 0, "submit with an out syncobj");
	check(syncobj_wait(a, FOREVER) == 0, "SYNCOBJ_WAIT on it returns");
	check(marker(0) == 0xc0ffee01, "the gpu wrote the submit's marker before it signalled");

	// 2. a second submit takes it as an in syncobj with MSM_SYNCOBJ_RESET
	begin("in syncobj with reset");
	b = syncobj_new(0);
	check(submit(1, 0xc0ffee02, a, MSM_SYNCOBJ_RESET, b) == 0, "submit waiting on it, with MSM_SYNCOBJ_RESET");
	check(syncobj_wait(b, FOREVER) == 0 && marker(1) == 0xc0ffee02, "its out syncobj signals, marker written");
	check(syncobj_wait(a, 0) == -1 && errno == EINVAL, "the in syncobj was reset (empty again)");
	check(submit(2, 0xc0ffee03, b, 0, 0) == 0, "submit waiting on one without reset");
	check(syncobj_wait(b, 0) == 0, "that one keeps its signalled fence");
	c = syncobj_new(DRM_SYNCOBJ_CREATE_SIGNALED);
	check(submit(3, 0xc0ffee04, c, 0, a) == 0 && syncobj_wait(a, FOREVER) == 0 && marker(3) == 0xc0ffee04,
	    "an in syncobj created signalled does not block");
	errno = 0;
	{
		struct drm_msm_syncobj bad = { .handle = a, .point = 1 };
		struct drm_msm_gem_submit s = {
			.flags = MSM_PIPE_3D0 | MSM_SUBMIT_SYNCOBJ_OUT, .out_syncobjs = (uintptr_t)&bad,
			.nr_out_syncobjs = 1, .syncobj_stride = sizeof(bad), .queueid = queue,
		};

		check(ioctl(fd, DRM_IOCTL_MSM_GEM_SUBMIT, &s) == -1 && errno == EINVAL,
		    "a timeline point is refused (EINVAL)");
	}

	// 3. an export to a sync file with SYNCOBJ_HANDLE_TO_FD, then polled: once while its fence is
	// pending, so poll has to sleep and be woken, and once after, for each of poll, select, kevent
	begin("sync file export");
	big_fill();
	check(submit(4, 0xc0ffee05, 0, 0, b) == 0, "submit with an out syncobj to export");
	{
		int sfd = export_sync_file(b);
		struct pollfd p = { .fd = sfd, .events = POLLIN };

		check(sfd >= 0, "SYNCOBJ_HANDLE_TO_FD, sync file");
		check(poll(&p, 1, 5000) == 1 && (p.revents & POLLIN) != 0, "the sync file polls readable");
		check(marker(4) == 0xc0ffee05, "and the gpu had written the marker");
		if (sfd >= 0)
			close(sfd);
	}
	for (int how = 0; how < 2; how++) {
		const char *name = how == 0 ? "poll" : "select";
		char what[80];
		int sfd, pending, r;
		double t0;

		begin(name);
		if (submit_long(b) != 0 || (sfd = export_sync_file(b)) < 0) {
			check(0, "a long submit and its sync file");
			continue;
		}
		{
			struct pollfd p = { .fd = sfd, .events = POLLIN };

			pending = poll(&p, 1, 0) == 0;
		}
		t0 = now_ms();
		if (how == 0) {
			struct pollfd p = { .fd = sfd, .events = POLLIN };

			r = poll(&p, 1, 5000) == 1 && (p.revents & POLLIN) != 0;
		} else {
			fd_set rd;
			struct timeval tv = { .tv_sec = 5 };

			FD_ZERO(&rd);
			FD_SET(sfd, &rd);
			r = select(sfd + 1, &rd, NULL, NULL, &tv) == 1 && FD_ISSET(sfd, &rd);
		}
		printf("msmsync: %s: fence %s when it started, ready after %.2f ms\n", name,
		    pending ? "pending" : "already signalled", now_ms() - t0);
		snprintf(what, sizeof(what), "%s wakes on a pending sync file", name);
		check(r && now_ms() - t0 < 4000, what);
		snprintf(what, sizeof(what), "%s: the fence was pending (the wake was tested)", name);
		check(pending, what);
		check(syncobj_wait(b, 0) == 0, "and its syncobj agrees");
		close(sfd);
	}

	// a chain, each submit waiting on (and resetting) the one before: the pattern of a queue
	// of semaphore waits, and the ring under a steady load of syncobj traffic
	begin("chain");
	{
		uint32_t s[2] = { syncobj_new(DRM_SYNCOBJ_CREATE_SIGNALED), syncobj_new(0) };
		double t0 = now_ms();
		int ok = s[0] != 0 && s[1] != 0, i;

		for (i = 0; ok && i < chain; i++) {
			alarm(10);
			ok = submit(8 + i % 64, 0x5000 + i, s[i & 1], MSM_SYNCOBJ_RESET, s[(i + 1) & 1]) == 0;
		}
		ok = ok && syncobj_wait(s[chain & 1], FOREVER) == 0 && marker(8 + (chain - 1) % 64) == 0x5000u + chain - 1;
		printf("msmsync: chain of %d submits in %.1f ms (%.1f us each)\n", i, now_ms() - t0,
		    i ? (now_ms() - t0) * 1e3 / i : 0.0);
		check(ok, "chained submits, each waiting on the last");
		syncobj_destroy(s[0]);
		syncobj_destroy(s[1]);
	}
	// finite deadlines, as vkWaitForFences passes them: measured against the clock userspace uses
	// (the kernel's uptime ran 26.6 s ahead, so they all expired at once)
	begin("finite deadlines");
	{
		uint32_t never = syncobj_new(0);
		double t0, ms;
		int r;

		check(submit_long(b) == 0, "a long submit for a finite wait");
		t0 = now_ms();
		r = syncobj_wait(b, deadline_in(3000));
		ms = now_ms() - t0;
		printf("msmsync: finite wait on a pending fence: %s after %.1f ms\n", r == 0 ? "signalled" : strerror(errno), ms);
		check(r == 0 && ms > 1.0, "a 3 s deadline waits for a pending fence (not an instant timeout)");
		t0 = now_ms();
		r = syncobj_wait_flags(never, deadline_in(300), DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT);
		ms = now_ms() - t0;
		printf("msmsync: finite wait on a syncobj that never gets a fence: %s after %.1f ms\n",
		    r == 0 ? "signalled" : strerror(errno), ms);
		// ETIME itself, as mesa's vk_drm_syncobj tests for: ETIMEDOUT reads as an error there
		check(r == -1 && errno == ETIME && ms > 250 && ms < 2000, "a 300 ms deadline times out (ETIME) after about 300 ms");

		// a signal ends a wait that nothing else would. The child sends several, in case the first is early
		begin("signal");
		pid_t child = fork();
		if (child == 0) {
			for (int i = 0; i < 20; i++) {
				usleep(100000);
				kill(getppid(), SIGUSR1);
			}
			_exit(0);
		}
		struct drm_syncobj_wait w = {
			.handles = (uintptr_t)&never, .count_handles = 1, .timeout_nsec = FOREVER,
			.flags = DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT,
		};
		t0 = now_ms();
		r = child > 0 ? ioctl(fd, DRM_IOCTL_SYNCOBJ_WAIT, &w) : 0;
		int error = errno;
		ms = now_ms() - t0;
		if (child > 0) {
			kill(child, SIGKILL);
			waitpid(child, NULL, 0);
		}
		printf("msmsync: a wait without a deadline: %s after %.1f ms\n", r == 0 ? "returned" : strerror(error), ms);
		errno = error;
		check(r == -1 && error == EINTR, "a signal ends a wait without a deadline (EINTR)");
		syncobj_destroy(never);
	}
	alarm(0);

	// 4. needs the gpu stopped under a queued submit, which nothing from userspace can do yet
	printf("msmsync: %-52s %s\n", "a stopped gpu errors its queued fences", "not run here (host test)");
	syncobj_destroy(a);
	syncobj_destroy(b);
	syncobj_destroy(c);
	printf("msmsync: %s\n", failed ? "FAILED" : "all passed");
	return failed;
}
