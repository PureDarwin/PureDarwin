// process.c - the guest process's identity, priorities and scheduling, memory advice, and POSIX timers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <errno.h>
#include <grp.h>
#include <libproc.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <time.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "elftrans.h"
#include "linux_nr.h"

// setuid, setgid and their kin. Darwin has no call that names the saved id alone: it follows the effective one
long
sys_set_ids(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    uid_t a = (uid_t)SYS_ARG0(r), b = (uid_t)SYS_ARG1(r), c = (uid_t)SYS_ARG2(r), none = (uid_t)-1;
    int group = nr == NR_setgid || nr == NR_setregid || nr == NR_setresgid || nr == NR_setfsgid, rc;

    if (nr == NR_setfsuid || nr == NR_setfsgid) {
        // these return the id in force and never an error, and files follow the effective id here
        return group ? ns_gid(getegid()) : ns_uid(geteuid());
    }
    if (!ns_host_id(group, &a) || !ns_host_id(group, &b) || !ns_host_id(group, &c))
        return -22;
    if (nr == NR_setuid || nr == NR_setgid) {
        rc = group ? setgid(a) : setuid(a);
    } else {
        if (nr == NR_setresuid || nr == NR_setresgid) {
            uid_t effective = b == none ? (group ? getegid() : geteuid()) : b;
            if (c != none && c != effective)
                return -1;
        }
        uid_t real = group ? getgid() : getuid(), now = group ? getegid() : geteuid();
        // what is asked for is what there is. With both named the saved id follows, so that call is made
        if ((a == none || b == none) && (a == none || a == real) && (b == none || b == now))
            return 0;
        rc = group ? setregid(a, b) : setreuid(a, b);
    }
    return rc ? -linux_error(errno) : 0;
}

long
sys_setgroups(GuestRegs *r)
{
    int count = (int)SYS_ARG0(r);

    if (ns_groups_denied())
        return -1;
    if (count < 0 || count > NGROUPS_MAX)
        return -22;
    return setgroups(count, (const gid_t *)(uintptr_t)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

// pidfd_open, pidfd_send_signal and pidfd_getfd
long
sys_pidfd(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int fd = (int)SYS_ARG0(r), ended = 0, pid;

    if (nr == NR_pidfd_open)
        return events_pidfd_open(fd, (int)SYS_ARG1(r));
    if ((pid = events_pidfd(fd, &ended)) < 0)
        return -9;
    if (nr == NR_pidfd_getfd) {
        int target = (int)SYS_ARG1(r), copy;

        if (SYS_ARG2(r))
            return -22;
        if (ended)
            return -3;
        // Linux lets a debugger do this, Darwin gives no process another's descriptors
        if (pid != getpid())
            return -1;
        if (fds_hidden(target) || (copy = fcntl(target, F_DUPFD_CLOEXEC, 0)) < 0)
            return -9;
        events_dup(target, copy);
        net_pass_credentials(copy, net_passes_credentials(target));
        return copy;
    }
    const int32_t *info = (const int32_t *)(uintptr_t)SYS_ARG2(r);
    int sig = (int)SYS_ARG1(r);
    if (SYS_ARG3(r) || (info && info[0] != sig))
        return -22;
    if (ended) {
        siginfo_t si = {0};

        // a signal to a process that ended does nothing until it was waited for, then there is none
        if (sig < 0 || sig > 64)
            return -22;
        return !waitid(P_PID, (id_t)pid, &si, WEXITED | WNOWAIT | WNOHANG) && si.si_pid ? 0 : -3;
    }
    GuestRegs q = *r;
    SYS_ARG0(&q) = (uint64_t)pid;
    if (!info)
        return sys_kill(&q);
    SYS_NR(&q) = NR_rt_sigqueueinfo;
    return sys_rt_sigqueueinfo(&q);
}

// getpriority answers 20 minus the nice value, so that no result looks like an error
long
sys_priority(GuestRegs *r)
{
    int which = (int)SYS_ARG0(r), who = (int)SYS_ARG1(r), value;

    if (which < 0 || which > 2)
        return -22;
    // a thread's own number names the process, whose threads share one nice value
    if (which == PRIO_PROCESS && signals_has_thread(who))
        who = 0;
    if ((long)SYS_NR(r) == NR_setpriority)
        return setpriority(which, (id_t)who, (int)SYS_ARG2(r)) ? -linux_error(errno) : 0;
    errno = 0;
    value = getpriority(which, (id_t)who);
    return value == -1 && errno ? -linux_error(errno) : 20 - value;
}

// scheduling: every thread is SCHED_OTHER with priority 0. The realtime classes are refused as they are to an
// unprivileged process, and so is a CPU set that leaves processors out, which Darwin has no way to keep
long
sys_sched(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int pid = (int)SYS_ARG0(r);

    if (pid < 0)
        return -22;
    if (pid && pid != getpid() && !signals_has_thread(pid) && kill(pid, 0) && errno == ESRCH)
        return -3;
    if (nr == NR_sched_getscheduler)
        return 0;
    if (nr == NR_sched_getparam) {
        if (!SYS_ARG1(r))
            return -22;
        *(int *)(uintptr_t)SYS_ARG1(r) = 0;
        return 0;
    }
    if (nr == NR_sched_setparam) {
        const int *priority = (const int *)(uintptr_t)SYS_ARG1(r);
        return !priority || *priority ? -22 : 0;
    }
    if (nr == NR_sched_setscheduler) {
        // SCHED_RESET_ON_FORK is a flag on top of the policy
        int policy = (int)SYS_ARG1(r) & ~0x40000000;
        const int *priority = (const int *)(uintptr_t)SYS_ARG2(r);
        if (!priority)
            return -22;
        if (policy == 1 || policy == 2)
            return *priority < 1 || *priority > 99 ? -22 : -1;
        if (policy != 0 && policy != 3 && policy != 5)
            return -22;
        return *priority ? -22 : 0;
    }
    // sched_setaffinity
    const unsigned char *mask = (const unsigned char *)(uintptr_t)SYS_ARG2(r);
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    for (long cpu = 0; cpu < cpus; cpu++)
        if ((size_t)cpu / 8 >= (size_t)SYS_ARG1(r) || !(mask[cpu / 8] & (1 << (cpu % 8))))
            return -22;
    return 0;
}

long
sys_getcpu(GuestRegs *r)
{
    size_t cpu = 0;

    if (pthread_cpu_number_np(&cpu))
        cpu = 0;
    if (SYS_ARG0(r))
        *(unsigned *)(uintptr_t)SYS_ARG0(r) = (unsigned)cpu;
    if (SYS_ARG1(r))
        *(unsigned *)(uintptr_t)SYS_ARG1(r) = 0;
    return 0;
}

typedef struct {
    uint32_t version;
    int32_t pid;
} LinuxCapHeader;

typedef struct {
    uint32_t effective, permitted, inheritable;
} LinuxCapData;

// capabilities: root has them all and nobody else has any. A set cannot be made smaller
long
sys_capability(GuestRegs *r)
{
    LinuxCapHeader *header = (LinuxCapHeader *)(uintptr_t)SYS_ARG0(r);
    LinuxCapData *data = (LinuxCapData *)(uintptr_t)SYS_ARG1(r);
    // 41 capabilities, the second word's nine
    uint32_t all[2] = { geteuid() ? 0 : 0xffffffffu, geteuid() ? 0 : 0x1ffu };
    int words;

    // in a user namespace the process has its own set, which it can make smaller
    if (ns_user())
        memcpy(all, ns_caps(), sizeof(all));

    if (!header)
        return -14;
    words = header->version == 0x19980330 ? 1 : 2;
    if (words == 2 && header->version != 0x20080522 && header->version != 0x20071026) {
        // an unknown version is answered with the one there is, how libcap asks
        header->version = 0x20080522;
        return data ? -22 : 0;
    }
    if ((long)SYS_NR(r) == NR_capget) {
        if (header->pid < 0)
            return -22;
        for (int i = 0; data && i < words; i++)
            data[i].effective = data[i].permitted = all[i], data[i].inheritable = 0;
        return 0;
    }
    if (!data)
        return -14;
    if (header->pid && ns_host_pid(header->pid) != getpid() && !signals_has_thread(header->pid))
        return -1;
    if (ns_user()) {
        for (int i = 0; i < words; i++)
            if ((data[i].permitted & ~all[i]) || (data[i].effective & ~data[i].permitted))
                return -1;
        for (int i = 0; i < words; i++)
            ns_caps()[i] = data[i].effective;
        return 0;
    }
    for (int i = 0; i < words; i++)
        if (data[i].effective != all[i] || data[i].permitted != all[i] || data[i].inheritable)
            return -1;
    return 0;
}

// personality: only the plain Linux one, and asking for it
long
sys_personality(GuestRegs *r)
{
    uint32_t wanted = (uint32_t)SYS_ARG0(r);

    return wanted == 0xffffffffu || wanted == 0 ? 0 : -22;
}

// msync, mincore, mlock and munlock, mlockall and munlockall
long
sys_memory(GuestRegs *r)
{
    void *at = (void *)(uintptr_t)SYS_ARG0(r);
    size_t length = (size_t)SYS_ARG1(r);
    int flags = (int)SYS_ARG2(r), rc;

    switch ((long)SYS_NR(r)) {
    case NR_msync:
        // MS_ASYNC 1, MS_INVALIDATE 2, MS_SYNC 4
        if (((uintptr_t)at & (PAGE - 1)) || (flags & ~7) || (flags & 5) == 5)
            return -22;
        rc = msync(at, length, (flags & 4 ? MS_SYNC : MS_ASYNC) | (flags & 2 ? MS_INVALIDATE : 0));
        // Darwin has EINVAL and Linux ENOMEM for a range with a hole
        return !rc ? 0 : errno == EINVAL ? -12 : -linux_error(errno);
    case NR_mincore: {
        unsigned char *out = (unsigned char *)(uintptr_t)SYS_ARG2(r);
        if ((uintptr_t)at & (PAGE - 1))
            return -22;
        // Darwin fills in nothing for a hole, which Linux calls ENOMEM
        for (uintptr_t p = (uintptr_t)at; p < (uintptr_t)at + round_up(length);) {
            mach_vm_address_t region = p;
            mach_vm_size_t size = 0;
            vm_region_basic_info_data_64_t info;
            mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
            mach_port_t object = MACH_PORT_NULL;
            if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info,
                    &count, &object) != KERN_SUCCESS || region > p)
                return -12;
            p = region + size;
        }
        if (mincore(at, length, (char *)out))
            return -linux_error(errno);
        for (size_t i = 0; i < round_up(length) / PAGE; i++)
            out[i] = (out[i] & MINCORE_INCORE) != 0;
        return 0;
    }
    case NR_mlock2:
        // MLOCK_ONFAULT is 1
        if (flags)
            return -22;
        // fall through
    case NR_mlock: rc = mlock(at, length); break;
    case NR_munlock: rc = munlock(at, length); break;
    case NR_munlockall: return 0;
    default:
        // mlockall: Darwin has no such thing
        return -38;
    }
    return rc ? -linux_error(errno) : 0;
}

// MADV_DONTNEED on private memory of no file: Linux's next read finds zeros, which allocators count on. Darwin's
// keeps the bytes, so the pages are replaced by fresh ones of the same protection. Shared memory keeps its
// contents on both, and a private file mapping is left alone
static long
dont_need(uintptr_t at, uintptr_t end)
{
    while (at < end) {
        mach_vm_address_t region = at;
        mach_vm_size_t size = 0;
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t object = MACH_PORT_NULL;
        char name[MAXPATHLEN];

        if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count,
                &object) != KERN_SUCCESS || region > at)
            return -12;
        uintptr_t stop = region + size < end ? region + size : end;
        if (info.inheritance != VM_INHERIT_SHARE && proc_regionfilename(getpid(), at, name, sizeof(name)) <= 0) {
            int prot = (info.protection & VM_PROT_READ ? PROT_READ : 0) |
                (info.protection & VM_PROT_WRITE ? PROT_WRITE : 0) | (info.protection & VM_PROT_EXECUTE ? PROT_EXEC : 0);
            if (mmap((void *)at, stop - at, prot, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED)
                return -linux_error(errno);
        }
        at = stop;
    }
    return 0;
}

long
sys_madvise(GuestRegs *r)
{
    uintptr_t at = (uintptr_t)SYS_ARG0(r);
    size_t length = round_up((size_t)SYS_ARG1(r));
    int advice = (int)SYS_ARG2(r);

    if ((at & (PAGE - 1)) || length < (size_t)SYS_ARG1(r) || at + length < at)
        return -22;
    if (!length)
        return 0;
    switch (advice) {
    case 0: case 1: case 2: case 3:
        madvise((void *)at, length, advice);
        return 0;
    case 4:
        return dont_need(at, at + length);
    case 8:
        // MADV_FREE: the same meaning on both, the contents may go or stay
        return madvise((void *)at, length, MADV_FREE) ? -linux_error(errno) : 0;
    // DONTFORK and DOFORK are Darwin's inheritance. WIPEONFORK (18) has no counterpart and is refused
    case 10: case 11:
        return vm_inherit(mach_task_self(), at, length, advice == 10 ? VM_INHERIT_NONE : VM_INHERIT_COPY) ?
            -12 : 0;
    case 19:
        return 0;
    // MERGEABLE, UNMERGEABLE, HUGEPAGE, NOHUGEPAGE, DONTDUMP, DODUMP, COLD and PAGEOUT change nothing a program can see
    case 12: case 13: case 14: case 15: case 16: case 17: case 20: case 21:
        return 0;
    default:
        return -22;
    }
}

// POSIX timers (timer_create): one thread sleeps until the earliest is due and sends its signal. A timer whose
// signal is still pending counts an overrun, which Linux reports with the next one
#define TIMERS 128
typedef struct {
    int used, clock, notify, sig, tid;
    uint64_t value;
    uint64_t interval_ns, due_ns;
    int overrun;
} Timer;
static Timer timers[TIMERS];
static pthread_mutex_t timers_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t timers_changed = PTHREAD_COND_INITIALIZER;
static int timers_started;

typedef struct {
    uint64_t value;
    int32_t signo, notify, tid;
} LinuxSigevent;

static uint64_t
now_ns(int clock)
{
    struct timespec ts;

    clock_gettime(clock == 0 ? CLOCK_REALTIME : CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void *
timers_thread(void *arg)
{
    sigset_t all;

    (void)arg;
    elftrans_signal_stack();
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    pthread_mutex_lock(&timers_lock);
    for (;;) {
        uint64_t wait = UINT64_MAX;

        for (int i = 0; i < TIMERS; i++) {
            Timer *t = &timers[i];
            if (!t->used || !t->due_ns)
                continue;
            uint64_t now = now_ns(t->clock);
            if (now >= t->due_ns) {
                uint64_t missed = t->interval_ns ? (now - t->due_ns) / t->interval_ns : 0;
                struct { int32_t id, overrun; uint64_t value; } details = { i, 0, t->value };

                t->due_ns = t->interval_ns ? t->due_ns + (missed + 1) * t->interval_ns : 0;
                t->overrun = missed > INT_MAX ? INT_MAX : (int)missed;
                details.overrun = t->overrun;
                // SIGEV_NONE is 1, SIGEV_THREAD_ID 4. SI_TIMER is -2
                if (t->notify == 4)
                    signals_post_thread(t->tid, t->sig, -2, &details, sizeof(details));
                else if (t->notify != 1)
                    signals_post_process(t->sig, -2, &details, sizeof(details));
            }
            if (t->due_ns) {
                uint64_t left = t->due_ns > now ? t->due_ns - now : 0;
                if (left < wait)
                    wait = left;
            }
        }
        if (wait == UINT64_MAX) {
            pthread_cond_wait(&timers_changed, &timers_lock);
        } else if (wait) {
            // a second at most, the realtime clock may be set meanwhile
            struct timespec left = { 1, 0 };
            if (wait < 1000000000ull)
                left.tv_sec = 0, left.tv_nsec = (long)wait;
            pthread_cond_timedwait_relative_np(&timers_changed, &timers_lock, &left);
        }
    }
    return NULL;
}

static void
timer_read(const Timer *t, int64_t *out)
{
    uint64_t now = now_ns(t->clock), left = !t->due_ns ? 0 : t->due_ns > now ? t->due_ns - now : 1;

    out[0] = (int64_t)(t->interval_ns / 1000000000ull), out[1] = (int64_t)(t->interval_ns % 1000000000ull);
    out[2] = (int64_t)(left / 1000000000ull), out[3] = (int64_t)(left % 1000000000ull);
}

long
sys_timer(GuestRegs *r)
{
    long nr = (long)SYS_NR(r), result = 0;
    int id = (int)SYS_ARG0(r);
    Timer *t;

    if (nr == NR_timer_create) {
        const LinuxSigevent *event = (const LinuxSigevent *)(uintptr_t)SYS_ARG1(r);
        int *out = (int *)(uintptr_t)SYS_ARG2(r), clock = id;
        Timer made = { .used = 1, .sig = 14 };

        // CLOCK_REALTIME, CLOCK_MONOTONIC and CLOCK_BOOTTIME, a clock of processor time cannot be waited on here
        if (clock != 0 && clock != 1 && clock != 7)
            return clock == 2 || clock == 3 ? -95 : -22;
        made.clock = clock == 0 ? 0 : 1;
        if (event) {
            made.value = event->value, made.sig = event->signo, made.notify = event->notify, made.tid = event->tid;
            if (made.notify != 0 && made.notify != 1 && made.notify != 2 && made.notify != 4)
                return -22;
            if (made.notify != 1 && (made.sig < 1 || made.sig > 64))
                return -22;
            if (made.notify == 4 && !signals_has_thread(made.tid))
                return -22;
        }
        guest_writable(out, sizeof(*out));
        pthread_mutex_lock(&timers_lock);
        for (id = 0; id < TIMERS && timers[id].used; id++)
            ;
        if (id < TIMERS && !timers_started) {
            pthread_t thread;
            if (!pthread_create(&thread, NULL, timers_thread, NULL)) {
                pthread_detach(thread);
                timers_started = 1;
            }
        }
        if (id == TIMERS || !timers_started) {
            result = -11;
        } else {
            if (!event)
                made.value = (uint64_t)id;
            timers[id] = made;
            *out = id;
        }
        pthread_mutex_unlock(&timers_lock);
        return result;
    }

    // no fault may come with the lock held
    if (nr == NR_timer_gettime)
        guest_writable((void *)(uintptr_t)SYS_ARG1(r), 4 * sizeof(int64_t));
    if (nr == NR_timer_settime && SYS_ARG2(r))
        guest_readable((const void *)(uintptr_t)SYS_ARG2(r), 4 * sizeof(int64_t));
    if (nr == NR_timer_settime && SYS_ARG3(r))
        guest_writable((void *)(uintptr_t)SYS_ARG3(r), 4 * sizeof(int64_t));
    pthread_mutex_lock(&timers_lock);
    t = id >= 0 && id < TIMERS && timers[id].used ? &timers[id] : NULL;
    if (!t) {
        result = -22;
    } else if (nr == NR_timer_delete) {
        t->used = 0, t->due_ns = 0;
    } else if (nr == NR_timer_getoverrun) {
        result = t->overrun;
    } else if (nr == NR_timer_gettime) {
        timer_read(t, (int64_t *)(uintptr_t)SYS_ARG1(r));
    } else {
        const int64_t *in = (const int64_t *)(uintptr_t)SYS_ARG2(r);
        int64_t *old = (int64_t *)(uintptr_t)SYS_ARG3(r);

        if (!in || in[0] < 0 || in[1] < 0 || in[1] >= 1000000000 || in[2] < 0 || in[3] < 0 || in[3] >= 1000000000) {
            result = -22;
        } else {
            uint64_t first = guest_ns(in[2], in[3]), interval = guest_ns(in[0], in[1]);
            if (old)
                timer_read(t, old);
            t->interval_ns = interval, t->overrun = 0;
            // TIMER_ABSTIME is 1
            t->due_ns = !first ? 0 : (int)SYS_ARG1(r) & 1 ? first : now_ns(t->clock) + first;
            pthread_cond_signal(&timers_changed);
        }
    }
    pthread_mutex_unlock(&timers_lock);
    return result;
}

// a fork's child has none of its parent's timers, and no thread for them
void
timers_fork_child(void)
{
    pthread_mutex_init(&timers_lock, NULL);
    pthread_cond_init(&timers_changed, NULL);
    memset(timers, 0, sizeof(timers));
    timers_started = 0;
}
