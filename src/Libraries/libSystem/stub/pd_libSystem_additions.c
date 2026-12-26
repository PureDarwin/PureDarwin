/*
 * pd_libSystem_additions.c - libSystem entry points Chromium-based apps link that the rest of libSystem lacks:
 * the generic atomics, the legacy 32-bit-inode stat and Mach-O header byte swapping,
 * and calls whose services are absent here (sandbox extensions, signposts, special ports on spawn).
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <mach/mach.h>
#include <mach-o/loader.h>
#include <mach-o/getsect.h>
#include <mach-o/dyld.h>

// sandbox extension classes
const char *const APP_SANDBOX_READ = "com.apple.app-sandbox.read";
const char *const APP_SANDBOX_READ_WRITE = "com.apple.app-sandbox.read-write";

// the generic atomics compilers call for objects with no lock-free size, behind one lock
static pthread_mutex_t sAtomicLock = PTHREAD_MUTEX_INITIALIZER;

void pd_atomic_load(size_t size, void *src, void *dest, int order) __asm("___atomic_load");
void pd_atomic_load(size_t size, void *src, void *dest, int order)
{
	pthread_mutex_lock(&sAtomicLock);
	memcpy(dest, src, size);
	pthread_mutex_unlock(&sAtomicLock);
}

void pd_atomic_store(size_t size, void *dest, void *src, int order) __asm("___atomic_store");
void pd_atomic_store(size_t size, void *dest, void *src, int order)
{
	pthread_mutex_lock(&sAtomicLock);
	memcpy(dest, src, size);
	pthread_mutex_unlock(&sAtomicLock);
}

pid_t responsibility_get_pid_responsible_for_pid(pid_t pid)
{
	return pid;
}

// no signpost consumer
void pd_os_signpost_emit_with_name_impl(void *dso, void *log, uint8_t type, uint64_t spid, const char *name,
    const char *format, uint8_t *buf, uint32_t size) __asm("__os_signpost_emit_with_name_impl");
void pd_os_signpost_emit_with_name_impl(void *dso, void *log, uint8_t type, uint64_t spid, const char *name,
    const char *format, uint8_t *buf, uint32_t size)
{
}

// Sandbox.kext grants no extensions, there is nothing to issue or consume
char *sandbox_extension_issue_file(const char *extension_class, const char *path, uint32_t flags)
{
	errno = ENOTSUP;
	return NULL;
}

int64_t sandbox_extension_consume(const char *token)
{
	errno = ENOTSUP;
	return -1;
}

int sandbox_extension_release(int64_t handle)
{
	errno = ENOTSUP;
	return -1;
}

// the spawn path here has no special port actions
int posix_spawnattr_setspecialport_np(posix_spawnattr_t *attr, mach_port_t port, int which)
{
	return ENOTSUP;
}

int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *actions, const char *path);

int posix_spawn_file_actions_addchdir(posix_spawn_file_actions_t *actions, const char *path)
{
	return posix_spawn_file_actions_addchdir_np(actions, path);
}

// the x86_64 stat with 32-bit inode numbers, filled from the 64-bit one. Only x86_64 has it: elsewhere
// stat is already _stat, and this wrapper would replace it and call itself
#if defined(__x86_64__)
struct stat_ino32 {
	dev_t st_dev;
	uint32_t st_ino;
	mode_t st_mode;
	nlink_t st_nlink;
	uid_t st_uid;
	gid_t st_gid;
	dev_t st_rdev;
	struct timespec st_atimespec, st_mtimespec, st_ctimespec;
	off_t st_size;
	blkcnt_t st_blocks;
	blksize_t st_blksize;
	uint32_t st_flags, st_gen;
	int32_t st_lspare;
	int64_t st_qspare[2];
};

int pd_stat_ino32(const char *path, struct stat_ino32 *out) __asm("_stat");
int pd_stat_ino32(const char *path, struct stat_ino32 *out)
{
	struct stat st;

	if (stat(path, &st) != 0)
		return -1;
	memset(out, 0, sizeof(*out));
	out->st_dev = st.st_dev;
	out->st_ino = (uint32_t)st.st_ino;
	out->st_mode = st.st_mode;
	out->st_nlink = st.st_nlink;
	out->st_uid = st.st_uid;
	out->st_gid = st.st_gid;
	out->st_rdev = st.st_rdev;
	out->st_atimespec = st.st_atimespec;
	out->st_mtimespec = st.st_mtimespec;
	out->st_ctimespec = st.st_ctimespec;
	out->st_size = st.st_size;
	out->st_blocks = st.st_blocks;
	out->st_blksize = st.st_blksize;
	out->st_flags = st.st_flags;
	out->st_gen = st.st_gen;
	return 0;
}
#endif

#if !PD_LIBMACHO_SWAP
// Mach-O header structures between byte orders, every field is swapped whatever order is named
static void swap32s(uint32_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++)
		p[i] = __builtin_bswap32(p[i]);
}

static void swap64s(uint64_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++)
		p[i] = __builtin_bswap64(p[i]);
}

void swap_mach_header(struct mach_header *mh, int order)
{
	swap32s((uint32_t *)mh, sizeof(*mh) / 4);
}

void swap_mach_header_64(struct mach_header_64 *mh, int order)
{
	swap32s((uint32_t *)mh, sizeof(*mh) / 4);
}

void swap_load_command(struct load_command *lc, int order)
{
	swap32s((uint32_t *)lc, 2);
}

void swap_segment_command(struct segment_command *sg, int order)
{
	swap32s(&sg->cmd, 2);
	swap32s(&sg->vmaddr, 8);
}

void swap_segment_command_64(struct segment_command_64 *sg, int order)
{
	swap32s(&sg->cmd, 2);
	swap64s(&sg->vmaddr, 4);
	swap32s((uint32_t *)&sg->maxprot, 4);
}

void swap_symtab_command(struct symtab_command *st, int order)
{
	swap32s((uint32_t *)st, sizeof(*st) / 4);
}

void swap_linkedit_data_command(struct linkedit_data_command *ld, int order)
{
	swap32s((uint32_t *)ld, sizeof(*ld) / 4);
}

// a section is 16+16 name bytes, then 32-bit fields only
void swap_section(struct section *s, uint32_t nsects, int order)
{
	for (uint32_t i = 0; i < nsects; i++)
		swap32s(&s[i].addr, 9);
}

void swap_dylib_command(struct dylib_command *dl, int order)
{
	swap32s((uint32_t *)dl, sizeof(*dl) / 4);
}
#endif

// feature flags: no domain has any turned on, so every caller takes its default path
bool _os_feature_enabled_impl(const char *domain, const char *feature)
{
	(void)domain;
	(void)feature;
	return false;
}

// thread quality of service: the spawned program runs at the default, which is what it gets anyway
int posix_spawnattr_set_qos_class_np(posix_spawnattr_t *attr, unsigned int qos_class)
{
	(void)attr;
	(void)qos_class;
	return 0;
}

// gives up the processor to another ready thread, as sched_yield does
void pthread_yield_np(void)
{
	sched_yield();
}

// the compiler's integer powers, x to the n by squaring, n negative for the reciprocal
float pd_powisf2(float x, int n) __asm("___powisf2");
float pd_powisf2(float x, int n)
{
	float r = 1;
	unsigned m = n < 0 ? 0u - (unsigned)n : (unsigned)n;

	for (; m; m >>= 1, x *= x)
		if (m & 1)
			r *= x;
	return n < 0 ? 1 / r : r;
}

double pd_powidf2(double x, int n) __asm("___powidf2");
double pd_powidf2(double x, int n)
{
	double r = 1;
	unsigned m = n < 0 ? 0u - (unsigned)n : (unsigned)n;

	for (; m; m >>= 1, x *= x)
		if (m & 1)
			r *= x;
	return n < 0 ? 1 / r : r;
}

// os_eligibility: report domains as unavailable (-1 / ENOSYS)
int os_eligibility_get_domain_answer(uint64_t domain, uint64_t *answer, uint64_t *source, void *status, void *context)
{
	(void)domain;
	if (answer) *answer = 2;
	if (source) *source = 0;
	if (status) *(void **)status = NULL;
	if (context) *(void **)context = NULL;
	return -1;
}

const char *os_eligibility_get_domain_notification_name(uint64_t domain)
{
	(void)domain;
	return NULL;
}

extern int fchdir(int fd);
extern int chdir(const char *path);

int pthread_fchdir_np(int fd)
{
	if (fd < 0)
		return 0;
	return fchdir(fd);
}

int pthread_chdir_np(const char *path)
{
	if (!path)
		return 0;
	return chdir(path);
}

int rootless_allows_task_for_pid(int pid)
{
	(void)pid;
	return 1;
}

// the BSD name of isfinite
int finite(double x)
{
	return __builtin_isfinite(x);
}
