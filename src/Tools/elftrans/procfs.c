// procfs.c - the /proc and /sys files Linux programs read, made from what Darwin reports
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdarg.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "elftrans.h"

extern char **environ;

char guest_exe[PATH_MAX];
const char *const *guest_argv;
int guest_argc;

typedef struct {
    char *p;
    size_t n, cap;
} Buf;

__attribute__((format(printf, 2, 3))) static void
put(Buf *b, const char *fmt, ...)
{
    va_list ap;
    int n;

    for (;;) {
        va_start(ap, fmt);
        n = vsnprintf(b->p ? b->p + b->n : NULL, b->p ? b->cap - b->n : 0, fmt, ap);
        va_end(ap);
        if (n < 0)
            return;
        if (b->p && b->n + (size_t)n < b->cap)
            break;
        b->cap = (b->cap + (size_t)n + 1) * 2;
        if (!(b->p = realloc(b->p, b->cap)))
            _exit(126);
    }
    b->n += (size_t)n;
}

static int
ncpu(void)
{
    int n = 1;
    size_t len = sizeof(n);

    sysctlbyname("hw.logicalcpu", &n, &len, NULL, 0);
    return n > 0 ? n : 1;
}

static void
sysctl_string(const char *name, char *out, size_t size)
{
    size_t len = size;

    if (sysctlbyname(name, out, &len, NULL, 0))
        out[0] = 0;
}

static long
sysctl_long(const char *name)
{
    long v = 0;
    size_t len = sizeof(v);

    sysctlbyname(name, &v, &len, NULL, 0);
    return v;
}

// Darwin's feature names upper case, Linux's lower case, with a few spelled differently
#if !defined(__aarch64__)
static void
cpu_flags(Buf *b)
{
    static const char *const names[] = { "machdep.cpu.features", "machdep.cpu.leaf7_features",
                                         "machdep.cpu.extfeatures" };
    char s[2048];

    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        char *tok, *save;

        sysctl_string(names[i], s, sizeof(s));
        for (tok = strtok_r(s, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
            char *c;

            for (c = tok; *c; c++) {
                if (*c >= 'A' && *c <= 'Z')
                    *c = (char)(*c - 'A' + 'a');
                else if (*c == '.')
                    *c = '_';
            }
            if (!strcmp(tok, "sse4_1") || !strcmp(tok, "sse4_2") || !strcmp(tok, "avx1_0"))
                put(b, " %s", strcmp(tok, "avx1_0") ? tok : "avx");
            else if (!strcmp(tok, "sse3"))
                put(b, " pni");
            else
                put(b, " %s", tok);
        }
    }
}

#endif

static void
gen_cpuinfo(Buf *b)
{
#ifdef ELFTRANS_GUEST_ARM64
    int n = ncpu();
    for (int i = 0; i < n; i++) {
        put(b, "processor\t: %d\nBogoMIPS\t: 48.00\n"
            "Features\t: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics fphp asimdhp cpuid asimdrdm lrcpc dcpop asimddp\n"
            "CPU implementer\t: 0x61\nCPU architecture: 8\nCPU variant\t: 0x0\nCPU part\t: 0x000\nCPU revision\t: 0\n\n", i);
    }
#elif defined(ELFTRANS_FEX)
    int n = ncpu();
    for (int i = 0; i < n; i++) {
        put(b, "processor\t: %d\nvendor_id\t: GenuineIntel\ncpu family\t: 6\nmodel\t\t: 158\n"
            "model name\t: FEXCore x86_64 (PureDarwin)\nstepping\t: 0\ncpu MHz\t\t: 2400.000\n"
            "cache size\t: 4096 KB\nphysical id\t: 0\nsiblings\t: %d\ncore id\t\t: %d\ncpu cores\t: %d\n"
            "apicid\t\t: %d\nfpu\t\t: yes\nfpu_exception\t: yes\ncpuid level\t: 13\nwp\t\t: yes\n"
            "flags\t\t: fpu vme de pse tsc msr pae mce cx8 apic sep mtrr pge mca cmov pat pse36 clflush mmx fxsr sse sse2 ss ht syscall nx lm constant_tsc rep_good nopl pni pclmulqdq ssse3 cx16 sse4_1 sse4_2 popcnt aes xsave rdrand\n"
            "bogomips\t: 4800.00\nclflush size\t: 64\ncache_alignment\t: 64\n"
            "address sizes\t: 48 bits physical, 48 bits virtual\npower management:\n\n", i, n, i, n, i);
    }
#else
    char brand[128], vendor[32];
    int n = ncpu(), cores = (int)sysctl_long("machdep.cpu.core_count");
    long mhz = sysctl_long("hw.cpufrequency") / 1000000;

    sysctl_string("machdep.cpu.brand_string", brand, sizeof(brand));
    sysctl_string("machdep.cpu.vendor", vendor, sizeof(vendor));
    if (cores <= 0)
        cores = n;
    for (int i = 0; i < n; i++) {
        put(b, "processor\t: %d\nvendor_id\t: %s\ncpu family\t: %ld\nmodel\t\t: %ld\nmodel name\t: %s\n", i, vendor,
            sysctl_long("machdep.cpu.family"), sysctl_long("machdep.cpu.model"), brand);
        put(b, "stepping\t: %ld\ncpu MHz\t\t: %ld.000\ncache size\t: %ld KB\nphysical id\t: 0\nsiblings\t: %d\n",
            sysctl_long("machdep.cpu.stepping"), mhz ? mhz : 1000, sysctl_long("hw.l2cachesize") / 1024, n);
        put(b, "core id\t\t: %d\ncpu cores\t: %d\napicid\t\t: %d\nfpu\t\t: yes\nfpu_exception\t: yes\n", i % cores,
            cores, i);
        put(b, "cpuid level\t: 13\nwp\t\t: yes\nflags\t\t:");
        cpu_flags(b);
        put(b, "\nbogomips\t: %ld.00\nclflush size\t: 64\ncache_alignment\t: 64\n", (mhz ? mhz : 1000) * 2);
        put(b, "address sizes\t: 48 bits physical, 48 bits virtual\npower management:\n\n");
    }
#endif
}

static void
gen_meminfo(Buf *b)
{
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    uint64_t total = (uint64_t)sysctl_long("hw.memsize"), page = (uint64_t)getpagesize(), free_kb = 0, avail_kb = 0,
             cached_kb = 0;

    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
        free_kb = (uint64_t)vm.free_count * page / 1024;
        cached_kb = (uint64_t)vm.external_page_count * page / 1024;
        avail_kb = (uint64_t)(vm.free_count + vm.inactive_count + vm.purgeable_count) * page / 1024;
    }
    put(b, "MemTotal:       %8llu kB\nMemFree:        %8llu kB\nMemAvailable:   %8llu kB\n",
        (unsigned long long)(total / 1024), (unsigned long long)free_kb, (unsigned long long)avail_kb);
    put(b, "Buffers:               0 kB\nCached:         %8llu kB\nSwapCached:            0 kB\n",
        (unsigned long long)cached_kb);
    put(b, "SwapTotal:             0 kB\nSwapFree:              0 kB\nShmem:                 0 kB\n");
    put(b, "CommitLimit:    %8llu kB\nVmallocTotal:   34359738367 kB\nHugePages_Total:       0\n"
        "Hugepagesize:       2048 kB\n", (unsigned long long)(total / 1024));
}

static void
gen_stat(Buf *b)
{
    processor_info_array_t info;
    mach_msg_type_number_t count;
    natural_t n = 0;
    struct timeval boot;
    size_t len = sizeof(boot);
    unsigned long long all[4] = { 0 };

    if (host_processor_info(mach_host_self(), PROCESSOR_CPU_LOAD_INFO, &n, &info, &count) != KERN_SUCCESS)
        n = 0;
    for (natural_t i = 0; i < n; i++) {
        for (int s = 0; s < 4; s++)
            all[s] += (unsigned)info[i * CPU_STATE_MAX + s];
    }
    // Darwin's states are user, system, idle and nice, Linux's lines are user nice system idle
    put(b, "cpu  %llu %llu %llu %llu 0 0 0 0 0 0\n", all[CPU_STATE_USER], all[CPU_STATE_NICE], all[CPU_STATE_SYSTEM],
        all[CPU_STATE_IDLE]);
    for (natural_t i = 0; i < n; i++) {
        integer_t *c = &info[i * CPU_STATE_MAX];

        put(b, "cpu%u %u %u %u %u 0 0 0 0 0 0\n", i, c[CPU_STATE_USER], c[CPU_STATE_NICE], c[CPU_STATE_SYSTEM],
            c[CPU_STATE_IDLE]);
    }
    if (n)
        vm_deallocate(mach_task_self(), (vm_address_t)info, count * sizeof(*info));
    if (sysctlbyname("kern.boottime", &boot, &len, NULL, 0))
        boot.tv_sec = 0;
    put(b, "intr 0\nctxt 0\nbtime %ld\nprocesses 0\nprocs_running 1\nprocs_blocked 0\n", (long)boot.tv_sec);
}

static double
uptime(void)
{
    struct timeval boot, now;
    size_t len = sizeof(boot);

    if (sysctlbyname("kern.boottime", &boot, &len, NULL, 0))
        return 0;
    gettimeofday(&now, NULL);
    return (double)(now.tv_sec - boot.tv_sec) + (now.tv_usec - boot.tv_usec) / 1e6;
}

// the guest's memory map changes only through its own calls: the text is made again after one of them, a walk of
// the regions costs a kernel call each and some programs read maps in a loop
_Atomic unsigned elftrans_maps_generation = 1;
static pthread_mutex_t maps_lock = PTHREAD_MUTEX_INITIALIZER;
static Buf maps_cache;
static unsigned maps_cached;

static void gen_maps(Buf *b);

// maps with the counts each region carries in smaps: what is resident, none of it swapped
static void
gen_smaps(Buf *b)
{
    Buf m = { 0 };

    gen_maps(&m);
    for (char *line = m.p, *next; line && line < m.p + m.n; line = next) {
        unsigned long long lo, hi;
        next = memchr(line, '\n', (size_t)(m.p + m.n - line));
        next = next ? next + 1 : m.p + m.n;
        put(b, "%.*s", (int)(next - line), line);
        if (sscanf(line, "%llx-%llx", &lo, &hi) != 2)
            continue;
        mach_vm_address_t a = lo;
        mach_vm_size_t size;
        natural_t depth = 0;
        vm_region_submap_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;
        unsigned long long rss = 0;
        if (mach_vm_region_recurse(mach_task_self(), &a, &size, &depth, (vm_region_recurse_info_t)&info, &count) ==
                KERN_SUCCESS && a == lo)
            rss = (unsigned long long)info.pages_resident * (unsigned long long)vm_page_size / 1024;
        put(b, "Size: %llu kB\nRss: %llu kB\nPrivate_Clean: 0 kB\nPrivate_Dirty: %llu kB\nSwap: 0 kB\n",
            (hi - lo) / 1024, rss, info.share_mode == SM_SHARED ? 0 : rss);
    }
    free(m.p);
}

static void gen_maps_uncached(Buf *b);

// the file names of mapped regions, by range and VM object, as /proc/self/maps last found them
typedef struct {
    uint64_t lo, hi, offset;
    uint32_t object;
    char *path;
} RegionName;
#define REGION_NAMES 4096
static RegionName region_names[REGION_NAMES];
static unsigned region_name_count;

static RegionName *
region_name_find(uint64_t lo, uint64_t hi, uint32_t object)
{
    for (unsigned i = 0; i < region_name_count; i++)
        if (region_names[i].lo == lo && region_names[i].hi == hi && region_names[i].object == object)
            return &region_names[i];
    return NULL;
}

static void
region_name_add(uint64_t lo, uint64_t hi, uint32_t object, uint64_t offset, const char *path)
{
    if (region_name_count == REGION_NAMES)
        return;
    char *copy = strdup(path);
    if (copy)
        region_names[region_name_count++] = (RegionName){ lo, hi, offset, object, copy };
}

// the guest mapped, unmapped or changed [lo, hi): names of regions there are found again
void
procfs_forget_regions(uint64_t lo, uint64_t hi)
{
    pthread_mutex_lock(&maps_lock);
    for (unsigned i = 0; i < region_name_count;) {
        if (region_names[i].lo < hi && region_names[i].hi > lo) {
            free(region_names[i].path);
            region_names[i] = region_names[--region_name_count];
        } else {
            i++;
        }
    }
    pthread_mutex_unlock(&maps_lock);
}

static void
gen_maps(Buf *b)
{
    pthread_mutex_lock(&maps_lock);
    unsigned generation = elftrans_maps_generation;
    if (maps_cached != generation) {
        maps_cache.n = 0;
        gen_maps_uncached(&maps_cache);
        maps_cached = generation;
    }
    if (maps_cache.n)
        put(b, "%.*s", (int)maps_cache.n, maps_cache.p);
    pthread_mutex_unlock(&maps_lock);
}

static void
gen_maps_uncached(Buf *b)
{
    mach_vm_address_t addr = 0;
    mach_vm_size_t size;
    natural_t depth = 0;

    for (;;) {
        // the short form: the full one counts each region's resident pages, slow over the large reservations
        vm_region_submap_short_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_SUBMAP_SHORT_INFO_COUNT_64;
        char path[PATH_MAX];

        if (mach_vm_region_recurse(mach_task_self(), &addr, &size, &depth, (vm_region_recurse_info_t)&info, &count) !=
            KERN_SUCCESS)
            break;
        // the host's shared library cache and what is above it are elftrans's own, a walk through them costs a
        // kernel call per region on every read
        if (addr >= 0x7ff800000000ULL)
            break;
        if (info.is_submap) {
            depth++;
            continue;
        }
        if (info.user_tag == LOW_SPACE_TAG && addr < GUEST_HI) {
            addr += size;
            continue;
        }
#ifdef ELFTRANS_COMPAT32
        // a 32-bit guest has the low 4 GB, and of them what it mapped
        if (elftrans_guest32) {
            if (addr >= GUEST_HI)
                break;
            mach_vm_address_t end = addr + size;
            if (!compat32_region(&addr, &size)) {
                addr = end;
                continue;
            }
        }
#endif
        // the mapped file, through proc_pidinfo: libSystem has no proc_regionfilename export
        struct proc_regionwithpathinfo rp;

        // a file mapping shows the file the guest opened (not elftrans's converted copy) and the offset in it
        unsigned long long offset = 0;

        path[0] = 0;
        // only a file-backed region has a path, the lookup is a kernel call per region: kept per region until the
        // guest maps over it
        RegionName *known = info.external_pager ? region_name_find(addr, addr + size, info.object_id) : NULL;
        if (known) {
            snprintf(path, sizeof(path), "%s", known->path);
            offset = known->offset;
        } else if (info.external_pager &&
            proc_pidinfo(getpid(), PROC_PIDREGIONPATHINFO, addr, &rp, sizeof(rp)) == (int)sizeof(rp) &&
            rp.prp_prinfo.pri_address <= addr && rp.prp_vip.vip_path[0]) {
            char shm_name[PATH_MAX];
            const char *guest = elftrans_shm_guest_name(rp.prp_vip.vip_path, shm_name, sizeof(shm_name));
            snprintf(path, sizeof(path), "%s", guest ? guest : elftrans_source_of(rp.prp_vip.vip_path));
            offset = rp.prp_prinfo.pri_offset + (addr - rp.prp_prinfo.pri_address);
            ns_guest_name(path, sizeof(path));
            region_name_add(addr, addr + size, info.object_id, offset, path);
        }
        put(b, "%08llx-%08llx %c%c%c%c %08llx 00:00 0", (unsigned long long)addr, (unsigned long long)(addr + size),
            info.protection & VM_PROT_READ ? 'r' : '-', info.protection & VM_PROT_WRITE ? 'w' : '-',
            info.protection & VM_PROT_EXECUTE ? 'x' : '-', info.share_mode == SM_SHARED ? 's' : 'p', offset);
        put(b, path[0] ? "                          %s\n" : "\n", path);
        addr += size;
    }
}

static const char *
comm(void)
{
    const char *name = guest_argc ? guest_argv[0] : guest_exe, *slash = strrchr(name, '/');

    return slash ? slash + 1 : name;
}

// the program's own threads, those that serve it here are not among them
static int
threads(void)
{
    int tids[1024], n = signals_tids(tids, 1024);

    return n > 0 ? n : 1;
}

static void
rss(uint64_t *virt, uint64_t *res)
{
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;

    *virt = *res = 0;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) == KERN_SUCCESS)
        *virt = info.virtual_size, *res = info.resident_size;
}

static void
gen_status(Buf *b)
{
    uint64_t virt, res;
    char name[16];

    rss(&virt, &res);
    snprintf(name, sizeof(name), "%s", comm());
    put(b, "Name:\t%s\nUmask:\t0022\nState:\tR (running)\nTgid:\t%d\nNgid:\t0\nPid:\t%d\nPPid:\t%d\n", name, ns_pid(getpid()),
        ns_pid(getpid()), ns_parent_pid());
    put(b, "TracerPid:\t0\nUid:\t%d\t%d\t%d\t%d\nGid:\t%d\t%d\t%d\t%d\nFDSize:\t256\n", ns_uid(getuid()), ns_uid(geteuid()),
        ns_uid(geteuid()), ns_uid(geteuid()), ns_gid(getgid()), ns_gid(getegid()), ns_gid(getegid()), ns_gid(getegid()));
    put(b, "VmPeak:\t%llu kB\nVmSize:\t%llu kB\nVmHWM:\t%llu kB\nVmRSS:\t%llu kB\nThreads:\t%d\n",
        (unsigned long long)(virt / 1024), (unsigned long long)(virt / 1024), (unsigned long long)(res / 1024),
        (unsigned long long)(res / 1024), threads());
    put(b, "SigQ:\t0/0\nSigPnd:\t0000000000000000\nShdPnd:\t0000000000000000\nSigBlk:\t%016llx\n",
        (unsigned long long)signals_mask());
    put(b, "SigIgn:\t%016llx\nSigCgt:\t0000000000000000\nCapInh:\t0000000000000000\nCapPrm:\t0000000000000000\n",
        (unsigned long long)signals_ignored());
    put(b, "CapEff:\t0000000000000000\nCapBnd:\t000001ffffffffff\nSeccomp:\t0\nCpus_allowed_list:\t0-%d\n",
        ncpu() - 1);
}

// the 52 fields of /proc/pid/stat, in clock ticks of 100 Hz
static void
gen_pidstat(Buf *b)
{
    struct rusage ru;
    uint64_t virt, res;
    long ticks_u, ticks_s;

    getrusage(RUSAGE_SELF, &ru);
    rss(&virt, &res);
    ticks_u = ru.ru_utime.tv_sec * 100 + ru.ru_utime.tv_usec / 10000;
    ticks_s = ru.ru_stime.tv_sec * 100 + ru.ru_stime.tv_usec / 10000;
    put(b, "%d (%.15s) R %d %d %d 0 -1 4194304 %ld 0 %ld 0 %ld %ld 0 0 20 0 %d 0 %ld %llu %llu", ns_pid(getpid()), comm(),
        ns_parent_pid(), ns_pid(getpgrp()), ns_pid(getsid(0)), ru.ru_minflt, ru.ru_majflt, ticks_u, ticks_s, threads(),
        (long)((uptime() - 0) * 100), (unsigned long long)virt, (unsigned long long)(res / (uint64_t)getpagesize()));
    put(b, " 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n");
}

static void
gen_cmdline(Buf *b)
{
    for (int i = 0; i < guest_argc; i++) {
        put(b, "%s", guest_argv[i]);
        put(b, "%c", 0);
    }
}

static void
gen_environ(Buf *b)
{
    for (char **e = environ; *e; e++) {
        put(b, "%s", *e);
        put(b, "%c", 0);
    }
}

// the name a mount has seen from this process's root, which may be another mount (chroot): NULL when it is outside it
static const char *
mount_name(const struct statfs *m, const char *root)
{
    size_t n = strlen(root);

    if (!strcmp(root, "/"))
        return m->f_mntonname;
    if (strncmp(m->f_mntonname, root, n) || (m->f_mntonname[n] && m->f_mntonname[n] != '/'))
        return NULL;
    return m->f_mntonname[n] ? m->f_mntonname + n : "/";
}

// /proc/self/mountinfo names each mount and its parent by number, /proc/mounts does not
static void
list_mounts(Buf *b, int numbered)
{
    struct statfs *m, top;
    int n = getmntinfo(&m, MNT_NOWAIT), id = 21;
    const char *root = statfs("/", &top) ? "/" : top.f_mntonname, *name;

    for (int i = 0; i < n; i++) {
        const char *mode = m[i].f_flags & MNT_RDONLY ? "ro" : "rw";
        struct stat st;

        if (!(name = mount_name(&m[i], root)))
            continue;
        if (!numbered) {
            put(b, "%s %s %s %s 0 0\n", m[i].f_mntfromname, name, m[i].f_fstypename, mode);
            continue;
        }
        if (stat(name, &st))
            continue;
        put(b, "%d %d %d:%d / %s %s,relatime - %s %s %s\n", strcmp(name, "/") ? id : 20, strcmp(name, "/") ? 20 : 1,
            (int)major(st.st_dev), (int)minor(st.st_dev), name, mode, m[i].f_fstypename, m[i].f_mntfromname, mode);
        id++;
    }
    if (numbered)
        put(b, "%d 20 0:4 / /proc rw,relatime - proc proc rw\n%d 20 0:5 / /sys ro,relatime - sysfs sysfs ro\n", id, id + 1);
    else
        put(b, "proc /proc proc rw 0 0\nsysfs /sys sysfs ro 0 0\n");
}

static void
gen_mount_list(Buf *b, int numbered)
{
    char *own = ns_active() ? ns_mounts(numbered) : NULL;

    if (own)
        put(b, "%s", own);
    else
        list_mounts(b, numbered);
    free(own);
}

static void gen_mounts(Buf *b) { gen_mount_list(b, 0); }
static void gen_mountinfo(Buf *b) { gen_mount_list(b, 1); }

static void
gen_ids(Buf *b, int kind)
{
    char text[1024];

    ns_map_text(kind, text, sizeof(text));
    put(b, "%s", text);
}

static void gen_uid_map(Buf *b) { gen_ids(b, 0); }
static void gen_gid_map(Buf *b) { gen_ids(b, 1); }
static void gen_setgroups(Buf *b) { gen_ids(b, 2); }

static void
gen_cpulist(Buf *b)
{
    int n = ncpu();

    if (n > 1)
        put(b, "0-%d\n", n - 1);
    else
        put(b, "0\n");
}

typedef enum { F_FILE, F_DIR, F_LINK } Kind;

typedef struct {
    const char *path;
    Kind kind;
    void (*gen)(Buf *);
    const char *text;
} Node;

static void gen_uptime(Buf *b) { double u = uptime(); put(b, "%.2f %.2f\n", u, u * ncpu()); }
static void gen_loadavg(Buf *b) { double l[3] = { 0 }; getloadavg(l, 3); put(b, "%.2f %.2f %.2f 1/%d %d\n", l[0], l[1], l[2], threads(), getpid()); }
static void gen_comm(Buf *b) { put(b, "%.15s\n", comm()); }
static void gen_pid_max(Buf *b) { put(b, "%d\n", 99999); }
static void gen_hostname(Buf *b) { char h[256]; if (ns_hostname(h, sizeof(h))) strcpy(h, "localhost"); put(b, "%s\n", h); }

// the majors NVIDIA's libraries look up: nvidia-caps is the major of PDNVLoader's capability nodes and
// nvidia-uvm PDNVUVM's, each there only when its nodes are
static void
gen_devices(Buf *b)
{
    struct stat st;

    put(b, "Character devices:\n  1 mem\n  4 tty\n  5 /dev/tty\n195 nvidia-frontend\n");
    if (!stat("/dev/nvidia-caps/nvidia-cap1", &st) && S_ISCHR(st.st_mode))
        put(b, "%3d nvidia-caps\n", (int)major(st.st_rdev));
    if (!stat("/dev/nvidia-uvm", &st) && S_ISCHR(st.st_mode))
        put(b, "%3d nvidia-uvm\n", (int)major(st.st_rdev));
    if (!stat("/dev/dri/card0", &st) || !stat("/dev/dri/renderD128", &st))
        put(b, "226 drm\n");
    put(b, "\nBlock devices:\n  8 sd\n");
}

static void
gen_net(Buf *b, const char *name)
{
    char *text = procnet_text(name);

    if (text)
        put(b, "%s", text);
    free(text);
}

static void gen_tcp(Buf *b) { gen_net(b, "tcp"); }
static void gen_tcp6(Buf *b) { gen_net(b, "tcp6"); }
static void gen_udp(Buf *b) { gen_net(b, "udp"); }
static void gen_udp6(Buf *b) { gen_net(b, "udp6"); }
static void gen_unix(Buf *b) { gen_net(b, "unix"); }

// relative to /proc/self or /, the self files listed with the "self/" prefix
static const Node nodes[] = {
    { "proc", F_DIR, NULL, NULL },
    { "proc/self", F_LINK, NULL, NULL },
    { "proc/thread-self", F_LINK, NULL, NULL },
    { "proc/net", F_DIR, NULL, NULL },
    { "self", F_DIR, NULL, NULL },
    { "self/fd", F_DIR, NULL, NULL },
    { "self/fdinfo", F_DIR, NULL, NULL },
    { "self/net", F_DIR, NULL, NULL },
    { "self/net/tcp", F_FILE, gen_tcp, NULL },
    { "self/net/tcp6", F_FILE, gen_tcp6, NULL },
    { "self/net/udp", F_FILE, gen_udp, NULL },
    { "self/net/udp6", F_FILE, gen_udp6, NULL },
    { "self/net/unix", F_FILE, gen_unix, NULL },
    { "self/exe", F_LINK, NULL, NULL },
    { "self/cwd", F_LINK, NULL, NULL },
    { "self/root", F_LINK, NULL, NULL },
    { "self/maps", F_FILE, gen_maps, NULL },
    { "self/smaps", F_FILE, gen_smaps, NULL },
    { "self/task", F_DIR, NULL, NULL },
    { "self/status", F_FILE, gen_status, NULL },
    { "self/stat", F_FILE, gen_pidstat, NULL },
    { "self/cmdline", F_FILE, gen_cmdline, NULL },
    { "self/environ", F_FILE, gen_environ, NULL },
    { "self/comm", F_FILE, gen_comm, NULL },
    { "self/mounts", F_FILE, gen_mounts, NULL },
    { "self/mountinfo", F_FILE, gen_mountinfo, NULL },
    { "self/uid_map", F_FILE, gen_uid_map, NULL },
    { "self/gid_map", F_FILE, gen_gid_map, NULL },
    { "self/setgroups", F_FILE, gen_setgroups, NULL },
    { "self/ns", F_DIR, NULL, NULL },
    { "self/ns/cgroup", F_LINK, NULL, NULL },
    { "self/ns/ipc", F_LINK, NULL, NULL },
    { "self/ns/mnt", F_LINK, NULL, NULL },
    // no "net": there are none to make, and Chromium's sandbox asks for one when it is listed
    { "self/ns/pid", F_LINK, NULL, NULL },
    { "self/ns/user", F_LINK, NULL, NULL },
    { "self/ns/uts", F_LINK, NULL, NULL },
    { "self/oom_score_adj", F_FILE, NULL, "0\n" },
    { "self/cgroup", F_FILE, NULL, "0::/\n" },
    { "self/limits", F_FILE, NULL, "Limit                     Soft Limit           Hard Limit           Units\n" },
    { "proc/cpuinfo", F_FILE, gen_cpuinfo, NULL },
    { "proc/meminfo", F_FILE, gen_meminfo, NULL },
    { "proc/stat", F_FILE, gen_stat, NULL },
    { "proc/uptime", F_FILE, gen_uptime, NULL },
    { "proc/loadavg", F_FILE, gen_loadavg, NULL },
    { "proc/mounts", F_FILE, gen_mounts, NULL },
    { "proc/filesystems", F_FILE, NULL, "\text4\n\tapfs\n\thfs\nnodev\tproc\nnodev\tsysfs\nnodev\ttmpfs\n" },
    { "proc/version", F_FILE, NULL, "Linux version 6.6.0-puredarwin (elftrans) #1 SMP PureDarwin elftrans\n" },
    { "proc/sys", F_DIR, NULL, NULL },
    // empty, a container covers them
    { "proc/bus", F_DIR, NULL, NULL },
    { "proc/irq", F_DIR, NULL, NULL },
    { "proc/sysrq-trigger", F_FILE, NULL, "" },
    { "proc/sys/kernel", F_DIR, NULL, NULL },
    { "proc/sys/kernel/ostype", F_FILE, NULL, "Linux\n" },
    { "proc/sys/kernel/osrelease", F_FILE, NULL, "6.6.0-puredarwin\n" },
    { "proc/sys/kernel/pid_max", F_FILE, gen_pid_max, NULL },
    { "proc/sys/kernel/hostname", F_FILE, gen_hostname, NULL },
    { "proc/sys/kernel/randomize_va_space", F_FILE, NULL, "2\n" },
    // what an id that has no name here is shown as
    { "proc/sys/kernel/overflowuid", F_FILE, NULL, "65534\n" },
    { "proc/sys/kernel/overflowgid", F_FILE, NULL, "65534\n" },
    { "proc/sys/kernel/yama", F_DIR, NULL, NULL },
    { "proc/sys/kernel/yama/ptrace_scope", F_FILE, NULL, "1\n" },
    { "proc/sys/vm", F_DIR, NULL, NULL },
    { "proc/sys/vm/overcommit_memory", F_FILE, NULL, "0\n" },
    { "proc/sys/vm/max_map_count", F_FILE, NULL, "65530\n" },
    // the lowest address mmap hands out, as Linux's default: CUDA places its reservations above it
    { "proc/sys/vm/mmap_min_addr", F_FILE, NULL, "65536\n" },
    { "proc/sys/fs", F_DIR, NULL, NULL },
    { "proc/sys/fs/inotify", F_DIR, NULL, NULL },
    { "proc/sys/fs/inotify/max_queued_events", F_FILE, NULL, "16384\n" },
    { "proc/sys/fs/inotify/max_user_instances", F_FILE, NULL, "128\n" },
    { "proc/sys/fs/inotify/max_user_watches", F_FILE, NULL, "512\n" },
    { "proc/sys/fs/file-max", F_FILE, NULL, "9223372036854775807\n" },
    { "proc/sys/fs/nr_open", F_FILE, NULL, "1048576\n" },
    // NVIDIA's driver as its user libraries look for it on Linux: loaded, and the device files are
    // PDNVLoader's own devfs nodes, which they must leave alone (ModifyDeviceFiles 0)
    // the majors Linux has for them, NVIDIA's libraries look up nvidia-caps here
    { "proc/devices", F_FILE, gen_devices, NULL },
    { "proc/driver", F_DIR, NULL, NULL },
    { "proc/driver/nvidia", F_DIR, NULL, NULL },
    { "proc/driver/nvidia/params", F_FILE, NULL,
        "ResmanDebugLevel: 4294967295\nRmLogonRC: 1\nModifyDeviceFiles: 0\nDeviceFileUID: 0\n"
        "DeviceFileGID: 0\nDeviceFileMode: 438\nInitializeSystemMemoryAllocations: 1\n"
        "UsePageAttributeTable: 4294967295\nEnableMSI: 1\nEnablePCIeGen3: 0\nMemoryPoolSize: 0\n"
        "KMallocHeapMaxSize: 0\nVMallocHeapMaxSize: 0\nIgnoreMMIOCheck: 0\nEnableStreamMemOPs: 0\n"
        "EnableUserNUMAManagement: 1\nNvLinkDisable: 0\nRmProfilingAdminOnly: 1\nPreserveVideoMemoryAllocations: 0\n"
        "EnableS0ixPowerManagement: 0\nS0ixPowerManagementVideoMemoryThreshold: 256\n"
        "DynamicPowerManagement: 3\nDynamicPowerManagementVideoMemoryThreshold: 200\n"
        "RegisterPCIDriver: 1\nEnablePCIERelaxedOrderingMode: 0\nEnableResizableBar: 0\n"
        "EnableGpuFirmware: 18\nEnableGpuFirmwareLogs: 2\nEnableDbgBreakpoint: 0\n"
        "OpenRmEnableUnsupportedGpus: 1\nDmaRemapPeerMmio: 1\nImexChannelCount: 2048\n"
        "CreateImexChannel0: 0\nGrdmaPciTopoCheckOverride: 0\nCoherentGPUMemoryMode: \"\"\n"
        "RegistryDwords: \"\"\nRegistryDwordsPerDevice: \"\"\nRmMsg: \"\"\nGpuBlacklist: \"\"\n"
        "TemporaryFilePath: \"\"\nExcludedGpus: \"\"\n" },
    // the MIG capabilities nv-caps lists on every system, minors in its table order and nothing to
    // modify, as ModifyDeviceFiles is 0
    { "proc/driver/nvidia/capabilities", F_DIR, NULL, NULL },
    { "proc/driver/nvidia/capabilities/mig", F_DIR, NULL, NULL },
    { "proc/driver/nvidia/capabilities/mig/config", F_FILE, NULL,
        "DeviceFileMinor: 1\nDeviceFileMode: 256\nDeviceFileModify: 0\n" },
    { "proc/driver/nvidia/capabilities/mig/monitor", F_FILE, NULL,
        "DeviceFileMinor: 2\nDeviceFileMode: 292\nDeviceFileModify: 0\n" },
    { "proc/driver/nvidia/version", F_FILE, NULL,
        "NVRM version: NVIDIA UNIX x86_64 Kernel Module  580.196.07  (PureDarwin PDNVLoader)\n"
        "GCC version:  \n" },
    { "sys/module", F_DIR, NULL, NULL },
    { "sys/module/nvidia", F_DIR, NULL, NULL },
    { "sys/module/nvidia/initstate", F_FILE, NULL, "live\n" },
    { "sys", F_DIR, NULL, NULL },
    { "sys/devices", F_DIR, NULL, NULL },
    { "sys/devices/system", F_DIR, NULL, NULL },
    { "sys/devices/system/cpu", F_DIR, NULL, NULL },
    { "sys/devices/system/cpu/online", F_FILE, gen_cpulist, NULL },
    { "sys/devices/system/cpu/possible", F_FILE, gen_cpulist, NULL },
    { "sys/devices/system/cpu/present", F_FILE, gen_cpulist, NULL },
    { "sys/class", F_DIR, NULL, NULL },
    { "sys/class/drm", F_DIR, NULL, NULL },
    { "sys/dev", F_DIR, NULL, NULL },
    { "sys/dev/char", F_DIR, NULL, NULL },
    { "sys/bus", F_DIR, NULL, NULL },
    { "sys/bus/pci", F_DIR, NULL, NULL },
    { "sys/bus/pci/devices", F_DIR, NULL, NULL },
    { "sys/kernel", F_DIR, NULL, NULL },
    { "sys/kernel/mm", F_DIR, NULL, NULL },
    { "sys/kernel/mm/transparent_hugepage", F_DIR, NULL, NULL },
    { "sys/kernel/mm/transparent_hugepage/enabled", F_FILE, NULL, "always madvise [never]\n" },
};

// a guest path inside /proc or /sys, as a key into nodes ("self/..." for this process), with the fd number of
// /proc/self/fd/N in *fdnum. 0 when the path is elsewhere: the host answers for it
static int
key_of(const char *path, char *key, size_t size, int *fdnum)
{
    char pid[24];
    size_t plen;
    const char *rest;

    *fdnum = -1;
    if (!path || path[0] != '/')
        return 0;
    while (path[1] == '/')
        path++;
    if (strncmp(path, "/proc", 5) && strncmp(path, "/sys", 4))
        return 0;
    if (!strncmp(path, "/sys", 4) && path[4] && path[4] != '/')
        return 0;
    if (!strncmp(path, "/proc", 5) && path[5] && path[5] != '/')
        return 0;
    snprintf(pid, sizeof(pid), "/proc/%d", ns_pid(getpid()));
    plen = strlen(pid);
    rest = NULL;
    if (!strncmp(path, "/proc/self", 10) && (!path[10] || path[10] == '/'))
        rest = path + 10;
    else if (!strncmp(path, "/proc/thread-self", 17) && (!path[17] || path[17] == '/') && path[17])
        rest = path + 17;
    else if (!strncmp(path, pid, plen) && (!path[plen] || path[plen] == '/'))
        rest = path + plen;
    if (rest) {
        snprintf(key, size, "self%s", rest);
    } else {
        snprintf(key, size, "%s", path + 1);
    }
    // /proc/net is the process's own view of the network
    if (!strncmp(key, "proc/net", 8) && (!key[8] || key[8] == '/'))
        memcpy(key, "self", 4);
    // trailing slashes off
    for (size_t n = strlen(key); n > 1 && key[n - 1] == '/'; n--)
        key[n - 1] = 0;
    // a thread's own files, /proc/self/task/TID/..., are the process's: comm, stat and status are what programs
    // read there, and threads here keep no names or states of their own
    if (!strncmp(key, "self/task/", 10)) {
        char *end;

        int tids[1024], n = signals_tids(tids, 1024), alive = 0;
        long tid = ns_host_pid((int)strtol(key + 10, &end, 10));
        for (int i = 0; i < n; i++)
            alive |= tids[i] == tid;
        // a thread that ended is no longer there, which is how a sandbox makes sure it did
        if (alive && end != key + 10 && (*end == '/' || !*end))
            memmove(key + 4, end, strlen(end) + 1);
    }
    if (!strncmp(key, "self/fd/", 8)) {
        char *end;
        long n = strtol(key + 8, &end, 10);

        if (*end || n < 0)
            return 1;
        *fdnum = (int)n;
    }
    return 1;
}

// NVIDIA's driver files are there only with PDNVLoader's /dev/nvidiactl, a Linux program elsewhere sees none
static int
present(const char *path)
{
    static int nvidia = -1;

    if (strncmp(path, "proc/driver", 11) && strncmp(path, "sys/module", 10))
        return 1;
    if (nvidia < 0)
        nvidia = access("/dev/nvidiactl", F_OK) == 0;
    return nvidia;
}

// the descriptor of a key self/fdinfo/N, -1 for others and for one that is not open
static int
fdinfo_of(const char *key)
{
    char *end;
    long n;

    if (strncmp(key, "self/fdinfo/", 12) || key[12] < '0' || key[12] > '9')
        return -1;
    n = strtol(key + 12, &end, 10);
    return *end || n > INT_MAX || fds_hidden((int)n) || fcntl((int)n, F_GETFD) < 0 ? -1 : (int)n;
}

static void
gen_fdinfo(Buf *b, int fd)
{
    off_t pos = lseek(fd, 0, SEEK_CUR);
    struct stat st;

    if (fstat(fd, &st))
        memset(&st, 0, sizeof(st));
    put(b, "pos:\t%lld\nflags:\t0%o\nmnt_id:\t20\nino:\t%llu\n", pos < 0 ? 0LL : (long long)pos,
        (unsigned)linux_status_flags(fcntl(fd, F_GETFL)) | (fcntl(fd, F_GETFD) & FD_CLOEXEC ? 0x80000u : 0u),
        (unsigned long long)(S_ISSOCK(st.st_mode) ? procnet_inode(fd) : st.st_ino));
    int ended = 0, pid = events_pidfd(fd, &ended);
    if (pid > 0) {
        // -1 once it was waited for
        if (ended && kill(pid, 0) && errno == ESRCH)
            pid = -1;
        put(b, "Pid:\t%d\nNSpid:\t%d\n", pid, pid);
    }
}

static const Node *
find(const char *key)
{
    for (unsigned i = 0; i < sizeof(nodes) / sizeof(nodes[0]); i++) {
        if (!strcmp(nodes[i].path, key))
            return present(nodes[i].path) ? &nodes[i] : NULL;
    }
    return NULL;
}

// a file holding the generated text, unlinked and at offset 0
static int
file_of(const char *text, size_t n)
{
    char path[PATH_MAX];
    const char *tmp = elftrans_tmp();
    int fd;

    snprintf(path, sizeof(path), "%s/elftrans-proc-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if ((fd = mkstemp(path)) < 0)
        return -linux_error(errno);
    unlink(path);
    if (n && write(fd, text, n) != (ssize_t)n) {
        close(fd);
        return -5;
    }
    lseek(fd, 0, SEEK_SET);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

// the directories made last, several as other threads may still read theirs
#define MADE 32
static char made[MADE][PATH_MAX];
static unsigned made_next;
static pthread_mutex_t made_lock = PTHREAD_MUTEX_INITIALIZER;

static void
unmake(char *dir)
{
    char entry[PATH_MAX];
    struct dirent *e;
    DIR *d;

    if (!dir[0])
        return;
    d = opendir(dir);
    while (d && (e = readdir(d))) {
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
            snprintf(entry, sizeof(entry), "%s/%s", dir, e->d_name);
            unlink(entry);
        }
    }
    if (d)
        closedir(d);
    rmdir(dir);
    dir[0] = 0;
}

// the process ends, and the other threads make no more: the lock is kept then. The end may come from a signal that
// arrived while the lock was held, so the wait for it is a short one
void
procfs_cleanup(int ending)
{
    for (int tries = 0; pthread_mutex_trylock(&made_lock); tries++) {
        if (tries == 200)
            return;
        usleep(1000);
    }
    for (unsigned i = 0; i < MADE; i++)
        unmake(made[i]);
    if (!ending)
        pthread_mutex_unlock(&made_lock);
}

// a directory with one empty entry per name, opened and then removed: getdents lists what was in it
static int
dir_of(const char *const *names, unsigned n)
{
    char path[PATH_MAX], entry[PATH_MAX];
    const char *tmp = elftrans_tmp();
    int fd;

    snprintf(path, sizeof(path), "%s/elftrans-dir-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (!mkdtemp(path))
        return -linux_error(errno);
    for (unsigned i = 0; i < n; i++) {
        int f;

        snprintf(entry, sizeof(entry), "%s/%s", path, names[i]);
        if ((f = open(entry, O_CREAT | O_WRONLY, 0444)) >= 0)
            close(f);
    }
    fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    int error = errno;
    // the entries stay until MADE more are made: a removed directory reads as empty
    pthread_mutex_lock(&made_lock);
    unmake(made[made_next]);
    snprintf(made[made_next], sizeof(made[0]), "%s", path);
    made_next = (made_next + 1) % MADE;
    pthread_mutex_unlock(&made_lock);
    errno = error;
    return fd < 0 ? -linux_error(errno) : fd;
}

typedef struct {
    int minor;
    char name[32];
    char slot[32];
    uint16_t vendor, device, subvendor, subdevice;
    uint8_t rev;
} DriNode;

typedef struct {
    char slot[32];
    uint16_t vendor, device, subvendor, subdevice;
    uint8_t rev;
} DriPci;

typedef struct {
    DriNode nodes[16];
    int nnodes;
    DriPci pcis[8];
    int npcis;
} DriSysfs;

static void
dri_load(DriSysfs *ds)
{
    char text[4096];
    size_t len = sizeof(text) - 1;

    memset(ds, 0, sizeof(*ds));
    if (sysctlbyname("kern.pd_dri.devices", text, &len, NULL, 0) != 0 || len == 0)
        return;
    text[len] = 0;
    for (char *p = text; p && *p; ) {
        char *nl = strchr(p, '\n');
        if (nl)
            *nl++ = 0;
        int minor = -1;
        char slot[32] = { 0 };
        unsigned int ven = 0, dev = 0, subven = 0, subdev = 0, rev = 0;
        if (sscanf(p, "%d pci:%31s 0x%x 0x%x 0x%x 0x%x 0x%x",
                   &minor, slot, &ven, &dev, &subven, &subdev, &rev) == 7 &&
            minor >= 0 && minor < 256 && ds->nnodes < 16) {
            DriNode *dn = &ds->nodes[ds->nnodes++];
            dn->minor = minor;
            if (minor >= 128)
                snprintf(dn->name, sizeof(dn->name), "renderD%d", minor);
            else
                snprintf(dn->name, sizeof(dn->name), "card%d", minor);
            snprintf(dn->slot, sizeof(dn->slot), "%s", slot);
            dn->vendor = (uint16_t)ven;
            dn->device = (uint16_t)dev;
            dn->subvendor = (uint16_t)subven;
            dn->subdevice = (uint16_t)subdev;
            dn->rev = (uint8_t)rev;

            int seen = 0;
            for (int i = 0; i < ds->npcis; i++)
                if (!strcmp(ds->pcis[i].slot, slot)) { seen = 1; break; }
            if (!seen && ds->npcis < 8) {
                DriPci *dp = &ds->pcis[ds->npcis++];
                snprintf(dp->slot, sizeof(dp->slot), "%s", slot);
                dp->vendor = (uint16_t)ven;
                dp->device = (uint16_t)dev;
                dp->subvendor = (uint16_t)subven;
                dp->subdevice = (uint16_t)subdev;
                dp->rev = (uint8_t)rev;
            }
        }
        p = nl;
    }
}

// what is in a node's own directory and the same under both names, sl is "/dev" or "/uevent"
static int
dri_node_file(const DriNode *dn, const char *sl, Kind *kind_out, Buf *file_buf)
{
    if (strcmp(sl, "/dev") && strcmp(sl, "/uevent"))
        return 0;
    *kind_out = F_FILE;
    if (file_buf && !strcmp(sl, "/dev"))
        put(file_buf, "226:%d\n", dn->minor);
    else if (file_buf)
        put(file_buf, "MAJOR=226\nMINOR=%d\nDEVNAME=dri/%s\nDEVTYPE=drm_minor\n", dn->minor, dn->name);
    return 1;
}

static const DriNode *
dri_find_node_name(const DriSysfs *ds, const char *name, size_t len)
{
    for (int i = 0; i < ds->nnodes; i++)
        if (strlen(ds->nodes[i].name) == len && !strncmp(ds->nodes[i].name, name, len))
            return &ds->nodes[i];
    return NULL;
}

static const DriNode *
dri_find_char_dev(const DriSysfs *ds, const char *name, size_t len)
{
    for (int i = 0; i < ds->nnodes; i++) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "226:%d", ds->nodes[i].minor);
        if ((size_t)n == len && !strncmp(buf, name, len))
            return &ds->nodes[i];
    }
    return NULL;
}

static const DriPci *
dri_find_pci(const DriSysfs *ds, const char *slot, size_t len)
{
    for (int i = 0; i < ds->npcis; i++)
        if (strlen(ds->pcis[i].slot) == len && !strncmp(ds->pcis[i].slot, slot, len))
            return &ds->pcis[i];
    return NULL;
}

// Resolve dynamic /sys/class/drm, /sys/dev/char/226:*, and /sys/bus/pci/devices/* paths.
// Returns 1 if matched, 0 otherwise. For F_DIR, fills dir_names/dir_store/ndir (when non-NULL);
// for F_LINK, fills link_out; for F_FILE, fills file_buf (when non-NULL).
static int
dri_sysfs_lookup(const char *key, Kind *kind_out, char *link_out, size_t link_cap,
    const char **dir_names, char dir_store[][32], int *ndir, Buf *file_buf)
{
    DriSysfs ds;
    char norm[PATH_MAX];
    const char *k = key;

    if (strncmp(k, "sys/class/drm", 13) && strncmp(k, "sys/dev/char", 12) &&
        strncmp(k, "sys/bus/pci", 11))
        return 0;

    dri_load(&ds);

    // Rewrite sys/class/drm/<node>/device[/rest] and sys/dev/char/226:<minor>/device[/rest]
    // to sys/bus/pci/devices/<slot>[/rest] when followed past "device/".
    if (!strncmp(k, "sys/class/drm/", 14)) {
        const char *seg = k + 14;
        const char *sl = strchr(seg, '/');
        const DriNode *dn = sl ? dri_find_node_name(&ds, seg, (size_t)(sl - seg)) : NULL;
        if (dn && !strncmp(sl, "/device/", 8)) {
            snprintf(norm, sizeof(norm), "sys/bus/pci/devices/%s/%s", dn->slot, sl + 8);
            k = norm;
        }
    } else if (!strncmp(k, "sys/dev/char/", 13)) {
        const char *seg = k + 13;
        const char *sl = strchr(seg, '/');
        const DriNode *dn = sl ? dri_find_char_dev(&ds, seg, (size_t)(sl - seg)) : NULL;
        if (dn && !strncmp(sl, "/device/", 8)) {
            snprintf(norm, sizeof(norm), "sys/bus/pci/devices/%s/%s", dn->slot, sl + 8);
            k = norm;
        }
    }

    if (!strcmp(k, "sys/class/drm")) {
        *kind_out = F_DIR;
        if (ndir && dir_store) {
            for (int i = 0; i < ds.nnodes && *ndir < 256; i++) {
                snprintf(dir_store[*ndir], 32, "%s", ds.nodes[i].name);
                dir_names[*ndir] = dir_store[*ndir];
                (*ndir)++;
            }
        }
        return 1;
    }
    if (!strncmp(k, "sys/class/drm/", 14)) {
        const char *seg = k + 14;
        const char *sl = strchr(seg, '/');
        size_t nlen = sl ? (size_t)(sl - seg) : strlen(seg);
        const DriNode *dn = dri_find_node_name(&ds, seg, nlen);
        if (!dn)
            return 0;
        if (!sl) {
            *kind_out = F_DIR;
            if (ndir) {
                dir_names[(*ndir)++] = "dev";
                dir_names[(*ndir)++] = "uevent";
                dir_names[(*ndir)++] = "device";
                dir_names[(*ndir)++] = "subsystem";
            }
            return 1;
        }
        if (dri_node_file(dn, sl, kind_out, file_buf))
            return 1;
        if (!strcmp(sl, "/device")) {
            *kind_out = F_LINK;
            if (link_out)
                snprintf(link_out, link_cap, "/sys/bus/pci/devices/%s", dn->slot);
            return 1;
        }
        if (!strcmp(sl, "/subsystem")) {
            *kind_out = F_LINK;
            if (link_out)
                snprintf(link_out, link_cap, "/sys/class/drm");
            return 1;
        }
        return 0;
    }

    if (!strcmp(k, "sys/dev/char")) {
        *kind_out = F_DIR;
        if (ndir && dir_store) {
            for (int i = 0; i < ds.nnodes && *ndir < 256; i++) {
                snprintf(dir_store[*ndir], 32, "226:%d", ds.nodes[i].minor);
                dir_names[*ndir] = dir_store[*ndir];
                (*ndir)++;
            }
        }
        return 1;
    }
    if (!strncmp(k, "sys/dev/char/", 13)) {
        const char *seg = k + 13;
        const char *sl = strchr(seg, '/');
        size_t nlen = sl ? (size_t)(sl - seg) : strlen(seg);
        const DriNode *dn = dri_find_char_dev(&ds, seg, nlen);
        if (!dn)
            return 0;
        if (!sl) {
            *kind_out = F_DIR;
            if (ndir) {
                dir_names[(*ndir)++] = "dev";
                dir_names[(*ndir)++] = "uevent";
                dir_names[(*ndir)++] = "device";
                dir_names[(*ndir)++] = "subsystem";
            }
            return 1;
        }
        if (dri_node_file(dn, sl, kind_out, file_buf))
            return 1;
        if (!strcmp(sl, "/device")) {
            *kind_out = F_LINK;
            if (link_out)
                snprintf(link_out, link_cap, "/sys/bus/pci/devices/%s", dn->slot);
            return 1;
        }
        if (!strcmp(sl, "/subsystem")) {
            *kind_out = F_LINK;
            if (link_out)
                snprintf(link_out, link_cap, "/sys/class/drm");
            return 1;
        }
        return 0;
    }

    if (!strcmp(k, "sys/bus/pci/devices")) {
        *kind_out = F_DIR;
        if (ndir && dir_store) {
            for (int i = 0; i < ds.npcis && *ndir < 256; i++) {
                snprintf(dir_store[*ndir], 32, "%s", ds.pcis[i].slot);
                dir_names[*ndir] = dir_store[*ndir];
                (*ndir)++;
            }
        }
        return 1;
    }
    if (!strncmp(k, "sys/bus/pci/devices/", 20)) {
        const char *seg = k + 20;
        const char *sl = strchr(seg, '/');
        size_t nlen = sl ? (size_t)(sl - seg) : strlen(seg);
        const DriPci *dp = dri_find_pci(&ds, seg, nlen);
        if (!dp)
            return 0;
        if (!sl) {
            *kind_out = F_DIR;
            if (ndir) {
                dir_names[(*ndir)++] = "vendor";
                dir_names[(*ndir)++] = "device";
                dir_names[(*ndir)++] = "subsystem_vendor";
                dir_names[(*ndir)++] = "subsystem_device";
                dir_names[(*ndir)++] = "revision";
                dir_names[(*ndir)++] = "config";
                dir_names[(*ndir)++] = "uevent";
                dir_names[(*ndir)++] = "subsystem";
                dir_names[(*ndir)++] = "drm";
            }
            return 1;
        }
        if (!strcmp(sl, "/subsystem")) {
            *kind_out = F_LINK;
            if (link_out)
                snprintf(link_out, link_cap, "/sys/bus/pci");
            return 1;
        }
        if (!strcmp(sl, "/vendor")) {
            *kind_out = F_FILE;
            if (file_buf) put(file_buf, "0x%04x\n", dp->vendor);
            return 1;
        }
        if (!strcmp(sl, "/device")) {
            *kind_out = F_FILE;
            if (file_buf) put(file_buf, "0x%04x\n", dp->device);
            return 1;
        }
        if (!strcmp(sl, "/subsystem_vendor")) {
            *kind_out = F_FILE;
            if (file_buf) put(file_buf, "0x%04x\n", dp->subvendor);
            return 1;
        }
        if (!strcmp(sl, "/subsystem_device")) {
            *kind_out = F_FILE;
            if (file_buf) put(file_buf, "0x%04x\n", dp->subdevice);
            return 1;
        }
        if (!strcmp(sl, "/revision")) {
            *kind_out = F_FILE;
            if (file_buf) put(file_buf, "0x%02x\n", dp->rev);
            return 1;
        }
        if (!strcmp(sl, "/uevent")) {
            *kind_out = F_FILE;
            if (file_buf) {
                if (dp->vendor == 0x10de) {
                    struct stat ctl, gpu;
                    int proprietary = !stat("/dev/nvidiactl", &ctl) && S_ISCHR(ctl.st_mode) &&
                                      !stat("/dev/nvidia0", &gpu) && S_ISCHR(gpu.st_mode);

                    put(file_buf, "DRIVER=%s\n", proprietary ? "nvidia" : "nouveau");
                }
                put(file_buf, "PCI_CLASS=30000\nPCI_ID=%04X:%04X\nPCI_SUBSYS_ID=%04X:%04X\nPCI_SLOT_NAME=%s\n",
                    dp->vendor, dp->device, dp->subvendor, dp->subdevice, dp->slot);
            }
            return 1;
        }
        if (!strcmp(sl, "/config")) {
            *kind_out = F_FILE;
            if (file_buf) {
                uint8_t cfg[64];
                memset(cfg, 0, sizeof(cfg));
                cfg[0] = (uint8_t)(dp->vendor & 0xff);
                cfg[1] = (uint8_t)(dp->vendor >> 8);
                cfg[2] = (uint8_t)(dp->device & 0xff);
                cfg[3] = (uint8_t)(dp->device >> 8);
                cfg[8] = dp->rev;
                cfg[11] = 0x03; // Display controller (VGA compatible)
                cfg[0x2c] = (uint8_t)(dp->subvendor & 0xff);
                cfg[0x2d] = (uint8_t)(dp->subvendor >> 8);
                cfg[0x2e] = (uint8_t)(dp->subdevice & 0xff);
                cfg[0x2f] = (uint8_t)(dp->subdevice >> 8);
                file_buf->p = malloc(sizeof(cfg));
                if (!file_buf->p)
                    _exit(126);
                memcpy(file_buf->p, cfg, sizeof(cfg));
                file_buf->n = file_buf->cap = sizeof(cfg);
            }
            return 1;
        }
        if (!strcmp(sl, "/drm")) {
            *kind_out = F_DIR;
            if (ndir && dir_store) {
                for (int i = 0; i < ds.nnodes && *ndir < 256; i++) {
                    if (!strcmp(ds.nodes[i].slot, dp->slot)) {
                        snprintf(dir_store[*ndir], 32, "%s", ds.nodes[i].name);
                        dir_names[*ndir] = dir_store[*ndir];
                        (*ndir)++;
                    }
                }
            }
            return 1;
        }
        if (!strncmp(sl, "/drm/", 5)) {
            const char *sub = sl + 5;
            const char *sub_sl = strchr(sub, '/');
            size_t sub_len = sub_sl ? (size_t)(sub_sl - sub) : strlen(sub);
            const DriNode *dn = dri_find_node_name(&ds, sub, sub_len);
            if (!dn || strcmp(dn->slot, dp->slot))
                return 0;
            if (!sub_sl) {
                *kind_out = F_DIR;
                if (ndir) {
                    dir_names[(*ndir)++] = "dev";
                    dir_names[(*ndir)++] = "uevent";
                    dir_names[(*ndir)++] = "device";
                    dir_names[(*ndir)++] = "subsystem";
                }
                return 1;
            }
            if (dri_node_file(dn, sub_sl, kind_out, file_buf))
                return 1;
            if (!strcmp(sub_sl, "/device")) {
                *kind_out = F_LINK;
                if (link_out) snprintf(link_out, link_cap, "/sys/bus/pci/devices/%s", dp->slot);
                return 1;
            }
            if (!strcmp(sub_sl, "/subsystem")) {
                *kind_out = F_LINK;
                if (link_out) snprintf(link_out, link_cap, "/sys/class/drm");
                return 1;
            }
        }
        return 0;
    }
    return 0;
}

static int
open_dir(const char *key)
{
    const char *names[256];
    char store[256][16];
    char dstore[256][32];
    int n = 0;
    size_t klen = strlen(key);
    Kind dkind;

    if (dri_sysfs_lookup(key, &dkind, NULL, 0, names, dstore, &n, NULL) && dkind == F_DIR)
        return dir_of(names, (unsigned)n);
    n = 0;

    if (!strcmp(key, "self/fd") || !strcmp(key, "self/fdinfo")) {
        int *fds, count = fds_list(&fds), rc;
        char (*text)[16] = calloc(count > 0 ? (size_t)count : 1, sizeof(*text));
        const char **all = calloc(count > 0 ? (size_t)count : 1, sizeof(*all));

        if (count < 0 || !text || !all) {
            rc = -12;
        } else {
            for (int i = 0; i < count; i++) {
                snprintf(text[i], sizeof(text[i]), "%d", fds[i]);
                all[i] = text[i];
            }
            rc = dir_of(all, (unsigned)count);
        }
        free(fds), free(text), free(all);
        return rc;
    }
    // a directory's children are the nodes one level below it
    for (unsigned i = 0; i < sizeof(nodes) / sizeof(nodes[0]) && n < 256; i++) {
        const char *p = nodes[i].path;

        if (!strncmp(p, key, klen) && p[klen] == '/' && !strchr(p + klen + 1, '/') && present(p))
            names[n++] = p + klen + 1;
    }
    if (!strcmp(key, "self/task")) {
        int tids[256];
        int k = signals_tids(tids, 256);
        for (int i = 0; i < k; i++) {
            snprintf(store[i], sizeof(store[i]), "%d", ns_pid(tids[i]));
            names[n++] = store[i];
        }
        return dir_of(names, n);
    }
    if (!strcmp(key, "proc")) {
        // this process and the others that answer for themselves
        pid_t pids[200];
        int k = procpeer_pids(pids, 200);

        for (int i = 0; i < k && n < 256; i++) {
            snprintf(store[i], sizeof(store[i]), "%d", ns_pid(pids[i]));
            names[n++] = store[i];
        }
    }
    if (!strcmp(key, "sys/devices/system/cpu")) {
        int c = ncpu();

        for (int i = 0; i < c && n < 256 && i < 200; i++) {
            snprintf(store[i + 1], sizeof(store[i + 1]), "cpu%d", i);
            names[n++] = store[i + 1];
        }
    }
    return dir_of(names, n);
}

// the directories of /proc and /sys that are open, by descriptor: a name relative to one is looked up from here
#define DIR_KEYS 65536
static char *dir_keys[DIR_KEYS];
static pthread_mutex_t dir_lock = PTHREAD_MUTEX_INITIALIZER;

const char *
procfs_at(int fd, const char *path, char *out)
{
    const char *full = path;
    char self[32];

    // the namespace's lookup has dealt with those
    if (ns_active() && path && *path == '/')
        return path;
    // what is below /proc/self/root, /proc/self/cwd and a directory in /proc/self/fd is no part of /proc
    if (path && !strncmp(path, "/proc/", 6)) {
        const char *rest = path + 6;
        size_t n;

        snprintf(self, sizeof(self), "%d", ns_pid(getpid()));
        n = !strncmp(rest, "self/", 5) ? 4 : strncmp(rest, self, strlen(self)) || rest[strlen(self)] != '/' ? 0 : strlen(self);
        if (n && !strncmp(rest + n, "/root/", 6))
            return snprintf(out, PATH_MAX, "/%s", rest + n + 6) < PATH_MAX ? out : path;
        if (n && !strncmp(rest + n, "/cwd/", 5))
            return snprintf(out, PATH_MAX, "./%s", rest + n + 5) < PATH_MAX ? out : path;
        if (n && !strncmp(rest + n, "/fd/", 4) && rest[n + 4] >= '0' && rest[n + 4] <= '9') {
            char *end;
            long number = strtol(rest + n + 4, &end, 10);

            if (*end == '/' && number <= INT_MAX && ns_below_fd((int)number, end, out))
                return out;
        }
    }

    if (fd < 0 || fd >= DIR_KEYS || !dir_keys[fd] || !path || !*path || *path == '/')
        return path;
    // a bad pointer faults here and not with the lock held
    if (strlen(path) >= PATH_MAX)
        return path;
    pthread_mutex_lock(&dir_lock);
    if (dir_keys[fd]) {
        // "." and "./" are the directory itself
        while (path[0] == '.' && (path[1] == '/' || !path[1]))
            path += path[1] ? 2 : 1;
        if (snprintf(out, PATH_MAX, "%s%s%s", dir_keys[fd], *path ? "/" : "", path) < PATH_MAX)
            full = out;
    }
    pthread_mutex_unlock(&dir_lock);
    return full;
}

// the /proc or /sys name of an open directory, 0 for a descriptor of anything else
int
procfs_dir_name(int fd, char *out)
{
    int found = 0;

    if (fd < 0 || fd >= DIR_KEYS || !dir_keys[fd])
        return 0;
    pthread_mutex_lock(&dir_lock);
    if (dir_keys[fd])
        strlcpy(out, dir_keys[fd], PATH_MAX), found = 1;
    pthread_mutex_unlock(&dir_lock);
    return found;
}

void
procfs_dup(int fd, int newfd)
{
    if (fd < 0 || fd >= DIR_KEYS || newfd < 0 || newfd >= DIR_KEYS || !dir_keys[fd])
        return;
    pthread_mutex_lock(&dir_lock);
    if (dir_keys[fd] && !dir_keys[newfd])
        dir_keys[newfd] = strdup(dir_keys[fd]);
    pthread_mutex_unlock(&dir_lock);
}

void
procfs_close(int fd)
{
    if (fd < 0 || fd >= DIR_KEYS || !dir_keys[fd])
        return;
    pthread_mutex_lock(&dir_lock);
    free(dir_keys[fd]);
    dir_keys[fd] = NULL;
    pthread_mutex_unlock(&dir_lock);
}

// a fork takes the locks along: held by the forking thread, none stays locked in the child
void
procfs_fork_prepare(void)
{
    pthread_mutex_lock(&made_lock);
    pthread_mutex_lock(&dir_lock);
    pthread_mutex_lock(&maps_lock);
}

void
procfs_fork_done(int child)
{
    // the directories are the parent's to remove
    if (child)
        for (unsigned i = 0; i < MADE; i++)
            made[i][0] = 0;
    pthread_mutex_unlock(&maps_lock);
    pthread_mutex_unlock(&dir_lock);
    pthread_mutex_unlock(&made_lock);
}

int
procfs_open(const char *path, int linux_flags, long *result)
{
    pid_t peer;
    char peer_path[PATH_MAX];

    // another process's: it answers for itself
    if (procpeer_route(path, &peer, peer_path, sizeof(peer_path))) {
        struct stat st;
        int map = ns_map_kind(peer_path + 6);

        if (map >= 0 && (linux_flags & 3)) {
            *result = ns_map_open(map, peer, linux_flags);
            return 1;
        }
        *result = procpeer_open(peer, peer_path, linux_flags);
        // names relative to it go to that process as well
        if (*result >= 0 && *result < DIR_KEYS && !fstat((int)*result, &st) && S_ISDIR(st.st_mode)) {
            pthread_mutex_lock(&dir_lock);
            free(dir_keys[*result]);
            if (asprintf(&dir_keys[*result], "/proc/%d%s", (int)peer, peer_path + 10) < 0)
                dir_keys[*result] = NULL;
            pthread_mutex_unlock(&dir_lock);
        }
        return 1;
    }
    char key[PATH_MAX];
    int fdnum;
    const Node *node;

    if (!key_of(path, key, sizeof(key), &fdnum))
        return 0;
    if (fdnum >= 0) {
        // reopening one of its own fds: what it refers to, from the start
        char real[PATH_MAX];

        if (ns_fd_path(fdnum, real) < 0) {
            struct stat held;
            int fd = -1, mode = fcntl(fdnum, F_GETFL);

            // a pipe has no path here, the same end of it again is what Linux opens
            errno = ENOENT;
            if (mode >= 0 && !fstat(fdnum, &held) && S_ISFIFO(held.st_mode) && ((mode & O_ACCMODE) == O_RDWR ||
                    (mode & O_ACCMODE) == ((linux_flags & 3) == 1 ? O_WRONLY : O_RDONLY)))
                fd = fcntl(fdnum, linux_flags & 0x80000 ? F_DUPFD_CLOEXEC : F_DUPFD, 0);
            *result = fd < 0 ? -linux_error(errno) : fd;
        } else {
            struct stat now, held;
            int fd, mode = fcntl(fdnum, F_GETFL) & O_ACCMODE;
            int wanted = (linux_flags & 3) == 0 ? O_RDONLY : (linux_flags & 3) == 1 ? O_WRONLY : O_RDWR;
            char memfd[PATH_MAX];

            if (memfd_path(fdnum, real, memfd, sizeof(memfd))) {
                fd = open(memfd, wanted | O_SHLOCK | (linux_flags & 0x80000 ? O_CLOEXEC : 0) |
                    (linux_flags & 0x200 ? O_TRUNC : 0) | (linux_flags & 0x400 ? O_APPEND : 0));
            // a file whose name is gone or now another's: the same open file again, there is no second open of it on
            // Darwin. The offset is shared and the access mode the first descriptor's, more than that one may do is refused
            } else if (stat(real, &now) ? 1 :
                !fstat(fdnum, &held) && (now.st_ino != held.st_ino || now.st_dev != held.st_dev)) {
                fd = -1, errno = EACCES;
                if (mode == O_RDWR || mode == wanted)
                    fd = fcntl(fdnum, linux_flags & 0x80000 ? F_DUPFD_CLOEXEC : F_DUPFD, 0);
                // an open starts at the beginning: Steam passes a game its environment in a deleted file it just wrote
                if (fd >= 0 && !fstat(fd, &held) && S_ISREG(held.st_mode))
                    lseek(fd, 0, SEEK_SET);
            } else {
                fd = open(real, wanted | (linux_flags & 0x80000 ? O_CLOEXEC : 0) |
                    (linux_flags & 0x800 ? O_NONBLOCK : 0) | (linux_flags & 0x200 ? O_TRUNC : 0) |
                    (linux_flags & 0x400 ? O_APPEND : 0));
            }
            *result = fd < 0 ? -linux_error(errno) : fd;
        }
        return 1;
    }
    if (!strcmp(key, "self/exe")) {
        int fd = open(guest_exe, O_RDONLY | O_CLOEXEC);

        *result = fd < 0 ? -linux_error(errno) : fd;
        return 1;
    }
    if ((fdnum = fdinfo_of(key)) >= 0) {
        Buf b = { 0 };

        gen_fdinfo(&b, fdnum);
        *result = file_of(b.p ? b.p : "", b.n);
        free(b.p);
        return 1;
    }
    if (!(node = find(key))) {
        Kind dkind;
        Buf b = { 0 };
        char target[PATH_MAX];

        if (dri_sysfs_lookup(key, &dkind, target, sizeof(target), NULL, NULL, NULL, &b)) {
            if ((linux_flags & 3) != 0) {
                free(b.p);
                *result = -13;
                return 1;
            }
            if (dkind == F_LINK) {
                char k2[PATH_MAX];
                int fd2;
                if (key_of(target, k2, sizeof(k2), &fd2)) {
                    if (dri_sysfs_lookup(k2, &dkind, NULL, 0, NULL, NULL, NULL, NULL) && dkind == F_DIR) {
                        *result = open_dir(k2);
                        return 1;
                    }
                }
                *result = -2;
                return 1;
            }
            if (dkind == F_DIR) {
                *result = open_dir(key);
                return 1;
            }
            *result = file_of(b.p ? b.p : "", b.n);
            free(b.p);
            return 1;
        }
        // per-CPU directories under /sys/devices/system/cpu exist, everything else does not
        *result = -2;
        return 1;
    }
    if ((linux_flags & 3) != 0) {
        // a thread naming itself (pthread_setname_np) writes comm: taken and dropped, threads keep no names here
        if (!strcmp(key, "self/comm")) {
            int fd = open("/dev/null", O_WRONLY);
            *result = fd < 0 ? -linux_error(errno) : fd;
            return 1;
        }
        if (ns_map_kind(key) >= 0)
            *result = ns_map_open(ns_map_kind(key), 0, linux_flags);
        else
            *result = -13;
        return 1;
    }
    if (!strncmp(key, "self/ns/", 8)) {
        char text[64];

        ns_link(key + 8, text, sizeof(text));
        *result = file_of(text, strlen(text));
        return 1;
    }
    if (!strcmp(key, "self/root") || !strcmp(key, "self/cwd")) {
        int fd = open(key[5] == 'r' ? "/" : ".", O_RDONLY | (linux_flags & 0x80000 ? O_CLOEXEC : 0));

        *result = fd < 0 ? -linux_error(errno) : fd;
        return 1;
    }
    if (node->kind == F_DIR || node->kind == F_LINK) {
        const char *name = node->kind == F_LINK ? "self" : key;

        *result = open_dir(name);
        if (*result >= 0 && *result < DIR_KEYS) {
            pthread_mutex_lock(&dir_lock);
            free(dir_keys[*result]);
            if (asprintf(&dir_keys[*result], strncmp(name, "self", 4) ? "/%s" : "/proc/%s", name) < 0)
                dir_keys[*result] = NULL;
            pthread_mutex_unlock(&dir_lock);
            if (!(linux_flags & 0x80000))
                fcntl((int)*result, F_SETFD, 0);
        }
        return 1;
    }
    {
        Buf b = { 0 };

        if (node->gen)
            node->gen(&b);
        else
            put(&b, "%s", node->text);
        *result = file_of(b.p ? b.p : "", b.n);
        free(b.p);
    }
    return 1;
}

static int
link_target(const char *key, int fdnum, char *out, size_t size)
{
    if (fdnum >= 0) {
        struct stat st;

        if (ns_fd_path(fdnum, out) >= 0) {
            char path[PATH_MAX], *name;

            if (memfd_path(fdnum, out, path, sizeof(path)) && (name = strchr(strrchr(path, '/'), ':')))
                snprintf(out, size, "/memfd%s (deleted)", name);
            else
                ns_fd_name(fdnum, out, size);
            tty_guest_path(out, size);
            return 0;
        }
        // no path: pipes and sockets are named the way Linux names them
        if (fstat(fdnum, &st))
            return -2;
        snprintf(out, size, "%s:[%llu]", S_ISFIFO(st.st_mode) ? "pipe" : S_ISSOCK(st.st_mode) ? "socket" :
                 "anon_inode", (unsigned long long)(S_ISSOCK(st.st_mode) ? procnet_inode(fdnum) : st.st_ino));
        return 0;
    }
    if (!strcmp(key, "self/exe"))
        return snprintf(out, size, "%s", ns_exe() ? ns_exe() : guest_exe) < (int)size ? 0 : -36;
    if (!strcmp(key, "self/root"))
        return snprintf(out, size, "/") < (int)size ? 0 : -36;
    if (!strncmp(key, "self/ns/", 8))
        return ns_link(key + 8, out, size) ? 0 : -2;
    if (!strcmp(key, "self/cwd") && ns_active()) {
        long length = ns_getcwd(out, size);
        return length < 0 ? (int)length : 0;
    }
    if (!strcmp(key, "self/cwd"))
        return getcwd(out, size) ? 0 : -linux_error(errno);
    if (!strcmp(key, "proc/self") || !strcmp(key, "proc/thread-self"))
        return snprintf(out, size, "%d", ns_pid(getpid())) < (int)size ? 0 : -36;
    const Node *node = find(key);
    if (node && node->kind == F_LINK && node->text)
        return snprintf(out, size, "%s", node->text) < (int)size ? 0 : -36;
    return -22;
}

int
procfs_readlink(const char *path, char *buf, size_t size, long *result)
{
    pid_t peer;
    char peer_path[PATH_MAX];

    if (procpeer_route(path, &peer, peer_path, sizeof(peer_path))) {
        *result = procpeer_readlink(peer, peer_path, buf, size);
        return 1;
    }
    char key[PATH_MAX], target[PATH_MAX];
    int fdnum, rc;
    const Node *node;

    if (!key_of(path, key, sizeof(key), &fdnum))
        return 0;
    if (fdnum < 0 && (!(node = find(key)) || node->kind != F_LINK)) {
        Kind dkind;
        if (!node && dri_sysfs_lookup(key, &dkind, target, sizeof(target), NULL, NULL, NULL, NULL)) {
            if (dkind != F_LINK) {
                *result = -22;
                return 1;
            }
            size_t n = strlen(target);
            if (n > size)
                n = size;
            memcpy(buf, target, n);
            *result = (long)n;
            return 1;
        }
        *result = node ? -22 : -2;
        return 1;
    }
    if ((rc = link_target(key, fdnum, target, sizeof(target)))) {
        *result = rc;
        return 1;
    }
    size_t n = strlen(target);

    if (n > size)
        n = size;
    memcpy(buf, target, n);
    *result = (long)n;
    return 1;
}

int
procfs_stat(const char *path, int follow, struct stat *st, long *result)
{
    pid_t peer;
    char peer_path[PATH_MAX];

    if (procpeer_route(path, &peer, peer_path, sizeof(peer_path))) {
        *result = procpeer_stat(peer, peer_path, follow, st);
        return 1;
    }
    char key[PATH_MAX], target[PATH_MAX];
    int fdnum;
    const Node *node;
    Kind kind;

    if (!key_of(path, key, sizeof(key), &fdnum))
        return 0;
    node = fdnum >= 0 ? NULL : find(key);
    if (fdnum < 0 && !node) {
        char *end;
        Kind dkind;
        // /sys/devices/system/cpu/cpuN
        if (!strncmp(key, "sys/devices/system/cpu/cpu", 26) && strtol(key + 26, &end, 10) < ncpu() && !*end &&
            end != key + 26) {
            kind = F_DIR;
        } else if (fdinfo_of(key) >= 0) {
            kind = F_FILE;
        } else if (dri_sysfs_lookup(key, &dkind, target, sizeof(target), NULL, NULL, NULL, NULL)) {
            kind = dkind;
        } else {
            *result = -2;
            return 1;
        }
    } else {
        kind = fdnum >= 0 ? F_LINK : node->kind;
    }
    if (fdnum >= 0 && follow) {
        // the open file itself, which may have no name
        *result = fstat(fdnum, st) ? -2 : 0;
        if (!*result && S_ISSOCK(st->st_mode))
            st->st_ino = procnet_inode(fdnum);
        return 1;
    }
    if (kind == F_LINK && follow) {
        long rc = 0;
        if (!node && fdnum < 0)
            dri_sysfs_lookup(key, &kind, target, sizeof(target), NULL, NULL, NULL, NULL);
        else
            rc = link_target(key, fdnum, target, sizeof(target));

        if (!rc && !strcmp(key, "proc/self"))
            kind = F_DIR;
        else if (!rc && !strncmp(key, "self/ns/", 8))
            kind = F_FILE;
        else if (!rc && (!strncmp(target, "/sys/", 5) || !strncmp(target, "/proc/", 6))) {
            if (procfs_stat(target, 0, st, result))
                return 1;
            *result = -2;
            return 1;
        } else if (rc || stat(!strcmp(key, "self/exe") ? guest_exe : target, st)) {
            *result = rc ? rc : -linux_error(errno);
            return 1;
        } else {
            *result = 0;
            return 1;
        }
    }
    memset(st, 0, sizeof(*st));
    st->st_mode = kind == F_DIR ? S_IFDIR | 0555 : kind == F_LINK ? S_IFLNK | 0777 : S_IFREG | 0444;
    st->st_nlink = kind == F_DIR ? 2 : 1;
    // a directory's links count its subdirectories, here the threads
    if (!strcmp(key, "self/task")) {
        int tids[1024];
        st->st_nlink = (nlink_t)(2 + signals_tids(tids, 1024));
    }
    st->st_uid = geteuid(), st->st_gid = getegid();
    st->st_blksize = 1024;
    st->st_ino = 0x10000 + (ino_t)(node ? node - nodes : 0);
    if (!strncmp(key, "self/ns/", 8))
        st->st_ino = ns_link(key + 8, NULL, 0);
    clock_gettime(CLOCK_REALTIME, &st->st_mtimespec);
    st->st_atimespec = st->st_ctimespec = st->st_mtimespec;
    *result = 0;
    return 1;
}

// sysinfo(2): uptime, loads in 1/65536, memory in bytes (mem_unit 1), no swap
long
procfs_sysinfo(void *out)
{
    struct {
        long uptime;
        unsigned long loads[3], totalram, freeram, sharedram, bufferram, totalswap, freeswap;
        unsigned short procs, pad;
        unsigned long totalhigh, freehigh;
        unsigned mem_unit;
        char reserved[4];
    } *si = out;
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    double l[3] = { 0 };

    _Static_assert(sizeof(*si) == 112, "Linux struct sysinfo");
    memset(si, 0, sizeof(*si));
    si->uptime = (long)uptime();
    getloadavg(l, 3);
    for (int i = 0; i < 3; i++)
        si->loads[i] = (unsigned long)(l[i] * 65536);
    si->totalram = (unsigned long)sysctl_long("hw.memsize");
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS)
        si->freeram = (unsigned long)vm.free_count * (unsigned long)getpagesize();
    si->procs = 1, si->mem_unit = 1;
    return 0;
}
