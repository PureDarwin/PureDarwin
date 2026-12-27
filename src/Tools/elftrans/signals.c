// signals.c - Linux signals for an elftrans guest: dispositions, masks, frames and rt_sigreturn
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include <pthread.h>
#include <signal.h>
#include <libproc.h>
#include <sys/event.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>
#include "elftrans.h"
#include "linux_nr.h"
#include "compat32.h"

#define NSIG_LINUX 65
#define SA_LINUX_ONSTACK 0x08000000UL
#define SA_LINUX_RESTART 0x10000000UL
#define SA_LINUX_NODEFER 0x40000000UL
#define SA_LINUX_RESETHAND 0x80000000UL
#define SS_LINUX_ONSTACK 1
#define SS_LINUX_DISABLE 2
#define BIT(sig) (1ULL << ((sig) - 1))

typedef struct {
    uintptr_t sp;
    int32_t flags, pad;
    uint64_t size;
} LinuxStack;

typedef struct {
    int32_t signo, error, code, pad;
    union {
        struct {
            int32_t pid;
            uint32_t uid;
        } kill;
        uintptr_t addr;
        uint8_t raw[112];
    };
} LinuxSiginfo;

#ifdef ELFTRANS_GUEST_ARM64
#define A64_FPSIMD_MAGIC 0x46508001U
#define SA_LINUX_RESTORER 0x04000000UL

typedef struct {
    uint32_t magic;
    uint32_t size;
    uint32_t fpsr;
    uint32_t fpcr;
    uint64_t vregs[64];
} LinuxFpsimdContext;

typedef struct {
    uint64_t fault_address;
    uint64_t regs[31];
    uint64_t sp;
    uint64_t pc;
    uint64_t pstate;
    uint8_t __attribute__((aligned(16))) reserved[4096];
} LinuxSigcontext;

typedef struct {
    uint64_t flags;
    uintptr_t link;
    LinuxStack stack;
    uint64_t sigmask;
    uint8_t sigmask_pad[120];
    LinuxSigcontext mcontext;
} LinuxUcontext;

typedef struct {
    LinuxSiginfo info;
    LinuxUcontext uc;
} LinuxSigframe;

_Static_assert(sizeof(LinuxSiginfo) == 128 && offsetof(LinuxUcontext, mcontext) == 176 &&
    sizeof(LinuxFpsimdContext) == 528, "Linux AArch64 signal layout");

// Built-in rt_sigreturn trampoline for AArch64 (used when SA_RESTORER is not set)
extern const char elftrans_a64_sigreturn;
extern const char elftrans_a64_sigreturn_brk;
__asm__(
    ".text\n"
    ".globl _elftrans_a64_sigreturn\n"
    ".p2align 2\n"
    "_elftrans_a64_sigreturn:\n"
    "    mov x8, #139\n"
    ".globl _elftrans_a64_sigreturn_brk\n"
    "_elftrans_a64_sigreturn_brk:\n"
    "    brk #0x515c\n");
#else
typedef struct {
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rdi, rsi, rbp, rbx, rdx, rax, rcx, rsp, rip, eflags;
    uint16_t cs, gs, fs, ss;
    uint64_t err, trapno, oldmask, cr2, fpstate, reserved[8];
} LinuxSigcontext;

typedef struct {
    uint64_t flags;
    uintptr_t link;
    LinuxStack stack;
    LinuxSigcontext mcontext;
    uint64_t sigmask;
} LinuxUcontext;

// what the handler sees: its return address (the restorer), then the context and the signal's details
typedef struct {
    uintptr_t pretcode;
    LinuxUcontext uc;
    LinuxSiginfo info;
} LinuxSigframe;

_Static_assert(sizeof(LinuxSigcontext) == 256 && sizeof(LinuxUcontext) == 304 && sizeof(LinuxSiginfo) == 128,
    "Linux x86-64 signal layout");
#endif

// real-time signals queue, each with its own details, the others are one or none
#define FIRST_QUEUED 32
typedef struct Queued {
    struct Queued *next;
    LinuxSiginfo info;
} Queued;

typedef struct {
    int tid;
    pthread_t thread;
    _Atomic uint64_t pending, mask;
    LinuxStack altstack;
    LinuxSiginfo info[FIRST_QUEUED];
    Queued *queue;
} GuestThread;

__thread int guest_in_host = 1;
static __thread GuestThread *self;
static __thread uint64_t guest_mask;
// the mask a pselect6 or rt_sigsuspend replaced for its wait, restored on the way out or by the handler's frame
static __thread uint64_t wait_saved_mask;
static __thread int wait_mask_set;
// signals for the process that every thread blocked when they came: the first thread to unblock one takes it
static _Atomic uint64_t shared_pending;
static LinuxSiginfo shared_info[FIRST_QUEUED];
static Queued *shared_queue;
static pthread_mutex_t shared_lock = PTHREAD_MUTEX_INITIALIZER;
// the queues of the threads and of the process, the last lock taken. Darwin's handlers post no real-time signal
static pthread_mutex_t queue_lock = PTHREAD_MUTEX_INITIALIZER;
static int queued;
static GuestThread *threads[4096];
// all there are, also those past the table's end. The process ends with the last
static int living;
static pthread_mutex_t threads_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t action_lock = PTHREAD_MUTEX_INITIALIZER;
static LinuxSigaction actions[NSIG_LINUX];
static uintptr_t host_text_lo, host_text_hi;

// Linux numbers to Darwin ones, 0 where Darwin has none (16 SIGSTKFLT, 30 SIGPWR, the real-time signals)
static const int native_of[32] = {
    0, SIGHUP, SIGINT, SIGQUIT, SIGILL, SIGTRAP, SIGABRT, SIGBUS,
    SIGFPE, SIGKILL, SIGUSR1, SIGSEGV, SIGUSR2, SIGPIPE, SIGALRM,
    SIGTERM, 0, SIGCHLD, SIGCONT, SIGSTOP, SIGTSTP, SIGTTIN,
    SIGTTOU, SIGURG, SIGXCPU, SIGXFSZ, SIGVTALRM, SIGPROF,
    SIGWINCH, SIGIO, 0, SIGSYS
};
static int linux_of[32];

// a signal for another guest thread rides on SIGINFO, which Linux has no number for. Darwin hands out the lowest number
// first, and this one has to come after a fault of the thread's own, or the thread is somewhere else when that is looked at
#define CARRIER SIGINFO

static sigset_t
native_mask(uint64_t mask)
{
    sigset_t set;

    sigemptyset(&set);
    for (int sig = 1; sig < 32; ++sig)
        if (native_of[sig] && sig != 5 && (mask & BIT(sig)))
            sigaddset(&set, native_of[sig]);
#ifndef __aarch64__
    // a fault whose signal is blocked would come again and again with no handler ever run (fault_unrefused). The system
    // calls of a 32-bit guest are SIGILL, and its segment loads SIGSEGV
    sigdelset(&set, SIGILL), sigdelset(&set, SIGSEGV), sigdelset(&set, SIGBUS), sigdelset(&set, SIGFPE);
#endif
    return set;
}

// SIGKILL and SIGSTOP never blocked, the native mask follows the guest's
static void
set_mask(uint64_t mask)
{
    guest_mask = mask & ~(BIT(9) | BIT(19));
    if (self)
        atomic_store(&self->mask, guest_mask);
    sigset_t set = native_mask(guest_mask);
    pthread_sigmask(SIG_SETMASK, &set, NULL);
}

#ifdef ELFTRANS_COMPAT32
void
signals_set_mask(uint64_t mask)
{
    set_mask(mask);
}
#endif

uint64_t
signals_mask(void)
{
    return guest_mask;
}

// a thread that is about to be made: known by its number from here on, glibc sets a new thread's scheduling before
// it has run at all
void *
signals_thread_new(int tid, uint64_t mask)
{
    GuestThread *t = calloc(1, sizeof(*t));

    if (!t)
        return NULL;
    t->tid = tid;
    atomic_store(&t->mask, mask);
    pthread_mutex_lock(&threads_lock);
    for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]); ++i)
        if (!threads[i]) {
            threads[i] = t;
            break;
        }
    living++;
    pthread_mutex_unlock(&threads_lock);
    return t;
}

// a thread that could not be made, or has ended: how many are left
int
signals_thread_forget(void *thread)
{
    int left;
    pthread_mutex_lock(&threads_lock);
    for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]); ++i)
        if (threads[i] == thread)
            threads[i] = NULL;
    left = --living;
    pthread_mutex_unlock(&threads_lock);
    return left;
}

// on the thread itself
void
signals_thread_start(void *thread, uint64_t mask)
{
    GuestThread *t = thread;

    if (!t) _exit(126);
    self = t;
    pthread_mutex_lock(&threads_lock);
    t->thread = pthread_self();
    pthread_mutex_unlock(&threads_lock);
    set_mask(mask);
}

// wakes another thread for what was posted to it. One that has not started yet finds it by itself
static void
nudge(GuestThread *t, int sig)
{
    if (t != self && t->thread && !(atomic_load(&t->mask) & BIT(sig)))
        pthread_kill(t->thread, CARRIER);
}

static GuestThread *thread_of(int tid);
static long post(GuestThread *t, int sig, const LinuxSiginfo *info);
// the thread's descriptor for a wait that a signal must end (signals_wake_begin)
static __thread int wake_fd = -1;

// everyone who finds a thread by its number holds threads_lock while using it, so once it is forgotten it can go. How
// many threads are left is returned
int
signals_thread_exit(void)
{
    GuestThread *t = self;
    sigset_t all;
    int left;

    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    left = signals_thread_forget(t);
    self = NULL;
    for (Queued *q; t && (q = t->queue);) {
        t->queue = q->next;
        free(q);
        __atomic_fetch_sub(&queued, 1, __ATOMIC_RELAXED);
    }
    free(t);
    if (wake_fd >= 0)
        close(wake_fd);
    return left;
}

// a signal for one thread of this process, -3 when there is none of that number
static long
post_to(int tid, int sig, const LinuxSiginfo *info)
{
    long result = -3;

    pthread_mutex_lock(&threads_lock);
    GuestThread *t = thread_of(tid);
    if (t && sig && (atomic_load(&t->mask) & BIT(sig)) && events_signal(sig, info->code, info->kill.pid, info->kill.uid))
        result = 0;
    else if (t && !(result = sig ? post(t, sig, info) : 0) && sig)
        nudge(t, sig);
    pthread_mutex_unlock(&threads_lock);
    return result;
}

// a signal for the calling thread, as the kernel raises SIGPIPE: it comes on the way out
void
signals_raise(int sig)
{
    LinuxSiginfo info = {0};

    if (!self)
        return;
    info.signo = sig, info.kill.pid = ns_pid(getpid()), info.kill.uid = getuid();
    post(self, sig, &info);
}

int
signals_has_thread(int tid)
{
    pthread_mutex_lock(&threads_lock);
    int found = thread_of(tid) != NULL;
    pthread_mutex_unlock(&threads_lock);
    return found;
}

// a signal for one thread, with details as in signals_post_process
void
signals_post_thread(int tid, int sig, int code, const void *details, size_t size)
{
    LinuxSiginfo info = {0};

    info.signo = sig, info.code = code;
    memcpy(info.raw, details, size < sizeof(info.raw) ? size : sizeof(info.raw));
    post_to(tid, sig, &info);
}

// a signal another process has for one thread of this one, 0 only asks for the thread
long
signals_post_peer(int tid, int sig, int pid, unsigned uid)
{
    LinuxSiginfo info = {0};

    if (sig < 0 || sig >= NSIG_LINUX)
        return -22;
    info.signo = sig, info.code = -6, info.kill.pid = ns_pid(pid), info.kill.uid = uid;
    return post_to(tid, sig, &info);
}

// a thread on its way into a system call that waits misses the first nudge, it gets more until it took the signal
void
signals_nudge_peer(int tid, int sig)
{
    for (int tries = 0, left = 1; left && tries < 20; tries++) {
        usleep(500);
        pthread_mutex_lock(&threads_lock);
        GuestThread *t = thread_of(tid);
        left = t && (atomic_load(&t->pending) & ~atomic_load(&t->mask) & BIT(sig));
        if (left)
            nudge(t, sig);
        pthread_mutex_unlock(&threads_lock);
    }
}

// where a signal that is no fault came from: kill, sigqueue and the like have numbers of their own on Darwin, a
// child's changes have the same
int
signals_linux_code(int code)
{
    switch (code) {
    case SI_USER: return 0;
    case SI_QUEUE: return -1;
    case SI_TIMER: return -2;
    case SI_MESGQ: return -3;
    case SI_ASYNCIO: return -4;
    default: return code;
    }
}

// the guest's thread ids, for /proc/self/task
int
signals_tids(int *out, int max)
{
    int n = 0;

    pthread_mutex_lock(&threads_lock);
    for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]) && n < max; ++i)
        if (threads[i])
            out[n++] = threads[i]->tid;
    pthread_mutex_unlock(&threads_lock);
    return n;
}

// threads_lock held
static GuestThread *
thread_of(int tid)
{
    for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]); ++i)
        if (threads[i] && threads[i]->tid == tid)
            return threads[i];
    return NULL;
}

// a real-time signal at the end of a queue whose bits are pending. A timer has one there at most, what comes on top of it
// is its overrun
static long
enqueue(Queued **queue, _Atomic uint64_t *pending, int sig, const LinuxSiginfo *info)
{
    Queued *new = malloc(sizeof(*new)), **link = queue;
    long result = 0;

    if (!new)
        return -11;
    new->next = NULL, new->info = *info;
    pthread_mutex_lock(&queue_lock);
    for (; *link; link = &(*link)->next) {
        LinuxSiginfo *old = &(*link)->info;
        int32_t timer[2], more[2];

        if (info->code != -2 || old->code != -2 || old->signo != info->signo)
            continue;
        memcpy(timer, old->raw, sizeof(timer)), memcpy(more, info->raw, sizeof(more));
        if (timer[0] != more[0])
            continue;
        timer[1] = more[1] >= INT32_MAX - 1 - timer[1] ? INT32_MAX : timer[1] + more[1] + 1;
        memcpy(old->raw, timer, sizeof(timer));
        break;
    }
    // Linux has a limit too, RLIMIT_SIGPENDING
    if (!*link && queued >= 65536) {
        result = -11;
    } else if (!*link) {
        *link = new, new = NULL;
        __atomic_fetch_add(&queued, 1, __ATOMIC_RELAXED);
        atomic_fetch_or(pending, BIT(sig));
    }
    pthread_mutex_unlock(&queue_lock);
    free(new);
    return result;
}

// the oldest one of the lowest number in set, 0 when another thread was first
static int
dequeue(Queued **queue, _Atomic uint64_t *pending, uint64_t set, LinuxSiginfo *info)
{
    Queued *taken = NULL;
    uint64_t ready;
    int sig = 0;

    pthread_mutex_lock(&queue_lock);
    if ((ready = atomic_load(pending) & set & ~(BIT(FIRST_QUEUED) - 1))) {
        int more = 0;

        sig = __builtin_ctzll(ready) + 1;
        for (Queued **link = queue; *link;) {
            Queued *q = *link;

            if (q->info.signo == sig && !taken) {
                taken = q, *link = q->next;
                continue;
            }
            more |= q->info.signo == sig;
            link = &q->next;
        }
        if (!more)
            atomic_fetch_and(pending, ~BIT(sig));
    }
    pthread_mutex_unlock(&queue_lock);
    if (!taken)
        return 0;
    *info = taken->info;
    free(taken);
    __atomic_fetch_sub(&queued, 1, __ATOMIC_RELAXED);
    return sig;
}

static long
post(GuestThread *t, int sig, const LinuxSiginfo *info)
{
    if (sig >= FIRST_QUEUED)
        return enqueue(&t->queue, &t->pending, sig, info);
    t->info[sig] = *info;
    atomic_fetch_or(&t->pending, BIT(sig));
    return 0;
}

// a signal for the process, with details Darwin's own signals cannot carry (a POSIX timer's, sigqueue's): any
// thread that does not block it, woken when it is another one, else it waits for one
long
signals_post_process(int sig, int code, const void *details, size_t size)
{
    LinuxSiginfo info = {0};
    GuestThread *found = NULL;
    long result = 0;

    info.signo = sig, info.code = code;
    memcpy(info.raw, details, size < sizeof(info.raw) ? size : sizeof(info.raw));
    pthread_mutex_lock(&threads_lock);
    for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]) && !found; ++i)
        if (threads[i] && threads[i]->thread && !(atomic_load(&threads[i]->mask) & BIT(sig)))
            found = threads[i];
    if (found) {
        result = post(found, sig, &info);
        nudge(found, sig);
    }
    pthread_mutex_unlock(&threads_lock);
    if (found)
        return result;
    if (sig >= FIRST_QUEUED) {
        result = enqueue(&shared_queue, &shared_pending, sig, &info);
    } else {
        pthread_mutex_lock(&shared_lock);
        shared_info[sig] = info;
        atomic_fetch_or(&shared_pending, BIT(sig));
        pthread_mutex_unlock(&shared_lock);
    }
    // a thread that unblocked it since the look above saw nothing pending yet
    pthread_mutex_lock(&threads_lock);
    for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]) && !found; ++i)
        if (threads[i] && threads[i]->thread && !(atomic_load(&threads[i]->mask) & BIT(sig)))
            nudge(found = threads[i], sig);
    pthread_mutex_unlock(&threads_lock);
    return result;
}

// takes one pending signal of set, this thread's own first: its number and details, 0 for none
static int
take_pending(uint64_t set, LinuxSiginfo *info)
{
    uint64_t ready;
    int sig = 0;

    if (!self)
        return 0;
    if ((ready = atomic_load(&self->pending) & set)) {
        sig = __builtin_ctzll(ready) + 1;
        if (sig >= FIRST_QUEUED)
            return dequeue(&self->queue, &self->pending, set, info);
        atomic_fetch_and(&self->pending, ~BIT(sig));
        *info = self->info[sig];
        return sig;
    }
    if (!(atomic_load(&shared_pending) & set))
        return 0;
    pthread_mutex_lock(&shared_lock);
    if ((ready = atomic_load(&shared_pending) & set)) {
        sig = __builtin_ctzll(ready) + 1;
        if (sig >= FIRST_QUEUED) {
            sig = dequeue(&shared_queue, &shared_pending, set, info);
        } else {
            atomic_fetch_and(&shared_pending, ~BIT(sig));
            *info = shared_info[sig];
        }
    }
    pthread_mutex_unlock(&shared_lock);
    return sig;
}

// a signal the thread cannot refuse, as Linux forces a SIGSYS from Syscall User Dispatch: unblocked, and back to
// the default action when it was ignored
static void
signals_force(int sig, const LinuxSiginfo *info)
{
    if (!self)
        return;
    pthread_mutex_lock(&action_lock);
    if (actions[sig].handler == 1)
        actions[sig].handler = 0;
    pthread_mutex_unlock(&action_lock);
    if (guest_mask & BIT(sig))
        set_mask(guest_mask & ~BIT(sig));
    post(self, sig, info);
}

// SIGSYS from Syscall User Dispatch: si_call_addr, si_syscall, si_arch (AUDIT_ARCH_X86_64)
void
signals_sigsys(uint64_t call_addr, int nr)
{
    LinuxSiginfo info = {0};

    info.signo = 31, info.code = 2;
    memcpy(&info.raw[0], &call_addr, 8);
    memcpy(&info.raw[8], &nr, 4);
#ifdef ELFTRANS_GUEST_ARM64
    memcpy(&info.raw[12], &(uint32_t){0xc00000b7U}, 4);
#else
    memcpy(&info.raw[12], &(uint32_t){elftrans_guest32 ? 0x40000003U : 0xc000003eU}, 4);
#endif
    signals_force(31, &info);
}

int
signals_pending(void)
{
    return self && ((atomic_load(&self->pending) | atomic_load(&shared_pending)) & ~guest_mask) != 0;
}

// default actions: ignore for these, terminate (Darwin's own default for the mapped ones) for the rest
static int
ignored_by_default(int sig)
{
    return sig == 17 || sig == 18 || sig == 23 || sig == 28 || sig == 20 || sig == 21 || sig == 22;
}

static _Noreturn void
die(int sig)
{
    int native = sig < 32 ? native_of[sig] : 0;

    procpeer_end();
    sysv_end();
    if (native) {
        sigset_t set;
        signal(native, SIG_DFL);
        sigemptyset(&set);
        sigaddset(&set, native);
        pthread_sigmask(SIG_UNBLOCK, &set, NULL);
        pthread_kill(pthread_self(), native);
    }
    _exit(128 + sig);
}

static int
on_altstack(uintptr_t sp)
{
    return self->altstack.sp && sp > self->altstack.sp && sp - self->altstack.sp <= self->altstack.size;
}

#ifndef ELFTRANS_GUEST_ARM64
// the vector, error code and address of the last fault, for the frame
static __thread uint64_t last_fault[3];

static const uint64_t *
fault_of(int sig, const LinuxSiginfo *info)
{
    static const uint64_t none[3];

    return (sig == 4 || sig == 7 || sig == 8 || sig == 11 || sig == 5) && info->code > 0 ? last_fault : none;
}
#endif

#ifdef ELFTRANS_COMPAT32
static void
build_frame32(GuestRegs *r, int sig, const LinuxSigaction *action, const LinuxSiginfo *info)
{
    int on = on_altstack(r->rsp);
    LinuxStack32 stack = { (uint32_t)self->altstack.sp, on ? SS_LINUX_ONSTACK : self->altstack.sp ? 0 : SS_LINUX_DISABLE,
        (uint32_t)self->altstack.size };
    uintptr_t at = (action->flags & SA_LINUX_ONSTACK) && self->altstack.sp && !on ?
        self->altstack.sp + self->altstack.size : r->rsp;
    uint64_t before = wait_mask_set ? wait_saved_mask : guest_mask, mask = guest_mask | action->mask;

    wait_mask_set = 0;
    if (!(action->flags & SA_LINUX_NODEFER))
        mask |= BIT(sig);
    compat32_build_frame(r, sig, action, info, before, &stack, at, fault_of(sig, info));
    set_mask(mask);
}
#endif

#ifndef __aarch64__
// a fault the guest blocks or ignores ends it: the instruction would only fault again
static void
fault_unrefused(int sig)
{
    pthread_mutex_lock(&action_lock);
    if ((guest_mask & BIT(sig)) || actions[sig].handler == 1)
        actions[sig].handler = 0;
    pthread_mutex_unlock(&action_lock);
    guest_mask &= ~BIT(sig);
    atomic_store(&self->mask, guest_mask);
}

// Darwin numbers the reasons for SIGFPE in another order, and has none for a general protection fault: SI_KERNEL then
static int
linux_fault_code(int native, uint64_t vector, int code)
{
    static const uint8_t fpe[9] = { 7, 3, 4, 5, 6, 7, 8, 1, 2 };

    if (native == SIGFPE)
        return !vector ? 1 : code >= 0 && code < 9 ? fpe[code] : 7;
    if (native == SIGILL)
        return 2;
    return (native == SIGSEGV || native == SIGBUS) && vector != 14 ? 0x80 : code;
}

// one of these that was sent, not a fault: no thread has it blocked in Darwin's eyes, so it may come to one whose guest
// does. It waits for the process then, and a thread that takes it is woken. In a signal handler, so no lock is waited for
static void
fault_signal_sent(int sig, const LinuxSiginfo *info)
{
    shared_info[sig] = *info;
    atomic_fetch_or(&shared_pending, BIT(sig));
    if (pthread_mutex_trylock(&threads_lock))
        return;
    for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]); ++i)
        if (threads[i] && threads[i]->thread && !(atomic_load(&threads[i]->mask) & BIT(sig))) {
            nudge(threads[i], sig);
            break;
        }
    pthread_mutex_unlock(&threads_lock);
}
#endif

static void
build_frame(GuestRegs *r, int sig, const LinuxSigaction *action, const LinuxSiginfo *info)
{
#ifdef ELFTRANS_COMPAT32
    if (elftrans_guest32) {
        build_frame32(r, sig, action, info);
        return;
    }
#endif
#ifdef ELFTRANS_GUEST_ARM64
    uintptr_t sp = r->sp;
    int altstack = 0;

    if ((action->flags & SA_LINUX_ONSTACK) && self->altstack.sp && !(self->altstack.flags & SS_LINUX_DISABLE) &&
        !on_altstack(sp))
        sp = self->altstack.sp + self->altstack.size, altstack = 1;
    LinuxSigframe *f = (LinuxSigframe *)((sp - sizeof(LinuxSigframe)) & ~(uintptr_t)15);
    memset(f, 0, sizeof(*f));
    f->info = *info;
    f->uc.stack = self->altstack;
    f->uc.stack.flags = altstack || on_altstack(r->sp) ? SS_LINUX_ONSTACK : self->altstack.sp ? 0 : SS_LINUX_DISABLE;
    // after a wait under a mask of its own, the handler's return brings back the mask from before the wait
    f->uc.sigmask = wait_mask_set ? wait_saved_mask : guest_mask;
    wait_mask_set = 0;
    LinuxSigcontext *m = &f->uc.mcontext;
    if (sig == 11 || sig == 7)
        m->fault_address = info->addr;
    for (int i = 0; i < 31; ++i)
        m->regs[i] = r->x[i];
    m->sp = r->sp, m->pc = r->pc, m->pstate = r->pstate;
    // FPSIMD record inside mcontext.reserved: saved layout at r->fpstate is q0..q31 (512B), fpsr (4B), fpcr (4B)
    LinuxFpsimdContext *fps = (LinuxFpsimdContext *)m->reserved;
    fps->magic = A64_FPSIMD_MAGIC;
    fps->size = sizeof(*fps);
    memcpy(fps->vregs, (const void *)r->fpstate, 512);
    memcpy(&fps->fpsr, (const char *)r->fpstate + 512, 4);
    memcpy(&fps->fpcr, (const char *)r->fpstate + 516, 4);

    uint64_t mask = guest_mask | action->mask;
    if (!(action->flags & SA_LINUX_NODEFER))
        mask |= BIT(sig);
    set_mask(mask);
    r->sp = (uintptr_t)f, r->pc = action->handler;
    r->x[0] = (uint64_t)sig, r->x[1] = (uintptr_t)&f->info, r->x[2] = (uintptr_t)&f->uc;
    r->x[30] = (action->flags & SA_LINUX_RESTORER) && action->restorer ?
        action->restorer : (uintptr_t)&elftrans_a64_sigreturn;
    r->kind = FRAME_SYSCALL;
#else
    uintptr_t sp = r->rsp;
    int altstack = 0;

    if ((action->flags & SA_LINUX_ONSTACK) && self->altstack.sp && !(self->altstack.flags & SS_LINUX_DISABLE) &&
        !on_altstack(sp))
        sp = self->altstack.sp + self->altstack.size, altstack = 1;
    else
        sp -= 128;
    uintptr_t fp = (sp - xsave_size) & ~(uintptr_t)63;
    if (r->xsave) memcpy((void *)fp, (void *)r->xsave, xsave_size);
    LinuxSigframe *f = (LinuxSigframe *)((((fp - sizeof(LinuxSigframe)) & ~(uintptr_t)15)) - 8);
    memset(f, 0, sizeof(*f));
    f->pretcode = action->restorer;
    f->uc.stack = self->altstack;
    f->uc.stack.flags = altstack || on_altstack(r->rsp) ? SS_LINUX_ONSTACK : self->altstack.sp ? 0 : SS_LINUX_DISABLE;
    LinuxSigcontext *m = &f->uc.mcontext;
    m->r8 = r->r8, m->r9 = r->r9, m->r10 = r->r10, m->r11 = r->r11;
    m->r12 = r->r12, m->r13 = r->r13, m->r14 = r->r14, m->r15 = r->r15;
    m->rdi = r->rdi, m->rsi = r->rsi, m->rbp = r->rbp, m->rbx = r->rbx;
    m->rdx = r->rdx, m->rax = r->rax, m->rcx = r->rcx, m->rsp = r->rsp, m->rip = r->rip, m->eflags = r->rflags;
    // after a wait under a mask of its own, the handler's return brings back the mask from before the wait
    uint64_t before = wait_mask_set ? wait_saved_mask : guest_mask;
    wait_mask_set = 0;
    // the selectors a program reads from the registers here, not Linux's 0x33 and 0x2b: Proton's Wine takes a frame
    // that differs from them for one of 32-bit code
#ifdef __x86_64__
    __asm__("movw %%cs, %0; movw %%ss, %1" : "=m"(m->cs), "=m"(m->ss));
#else
    m->cs = 0x33, m->ss = 0x2b;
#endif
    m->fpstate = fp, m->oldmask = before;
    m->trapno = fault_of(sig, info)[0], m->err = fault_of(sig, info)[1], m->cr2 = fault_of(sig, info)[2];
    f->uc.sigmask = before;
    f->info = *info;

    uint64_t mask = guest_mask | action->mask;
    if (!(action->flags & SA_LINUX_NODEFER))
        mask |= BIT(sig);
    set_mask(mask);
    r->rsp = (uintptr_t)f, r->rip = action->handler;
    r->rdi = (uint64_t)sig, r->rsi = (uintptr_t)&f->info, r->rdx = (uintptr_t)&f->uc, r->rax = 0;
    r->rflags &= ~(uint64_t)0x500;
#endif
}

// on the way back to the guest: one deliverable signal gets its handler, an interrupted syscall restarts or fails
void
signals_deliver(GuestRegs *r)
{
    LinuxSiginfo info;
    int sig, restart = r->kind == FRAME_SYSCALL &&
        (long)SYS_RET(r) <= LINUX_ERESTARTSYS && (long)SYS_RET(r) >= LINUX_ERESTARTNOHAND;

    while ((sig = take_pending(~guest_mask, &info))) {
        pthread_mutex_lock(&action_lock);
        LinuxSigaction action = actions[sig];
        if (action.handler > 1 && (action.flags & SA_LINUX_RESETHAND))
            actions[sig].handler = 0;
        pthread_mutex_unlock(&action_lock);
        if (action.handler == 1 || (action.handler == 0 && ignored_by_default(sig)))
            continue;
        if (action.handler == 0)
            die(sig);
        if (restart) {
            if ((long)SYS_RET(r) == LINUX_ERESTARTNOINTR ||
                ((action.flags & SA_LINUX_RESTART) && (long)SYS_RET(r) == LINUX_ERESTARTSYS)) {
#ifdef ELFTRANS_GUEST_ARM64
                r->x[0] = r->orig_x0, r->pc -= 4;
#else
                r->rax = r->orig_rax, r->rip -= 2;
#endif
            } else {
                SYS_RET(r) = (uint64_t)-4;
            }
            restart = 0;
        }
        build_frame(r, sig, &action, &info);
        return;
    }
    // interrupted with nothing to handle: the syscall runs again
    if (restart) {
#ifdef ELFTRANS_GUEST_ARM64
        r->x[0] = r->orig_x0, r->pc -= 4;
#else
        r->rax = r->orig_rax, r->rip -= 2;
#endif
    }
    if (wait_mask_set) {
        wait_mask_set = 0;
        set_mask(wait_saved_mask);
    }
}

// pselect6 and rt_sigsuspend wait under the mask they are given: it holds until the call returns, then the
// thread's own comes back (signals_deliver, or build_frame when a signal it let in gets its handler)
void
signals_wait_mask(uint64_t mask)
{
    if (!wait_mask_set)
        wait_saved_mask = guest_mask, wait_mask_set = 1;
    guest_mask = mask & ~(BIT(9) | BIT(19));
    if (self)
        atomic_store(&self->mask, guest_mask);
}

// every Darwin signal blocked until the wait itself unblocks the guest's set atomically, so one that comes after
// the caller's pending check still ends the wait. The set to wait under is returned
sigset_t
signals_wait_begin(void)
{
    sigset_t all;

    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    return native_mask(guest_mask);
}

void
signals_wait_end(void)
{
    sigset_t set = native_mask(guest_mask);

    pthread_sigmask(SIG_SETMASK, &set, NULL);
}

// poll has no form that takes a mask, so it waits on one more descriptor, a kqueue of the thread's own that the
// signal handler triggers: one that comes between the pending check and the wait still ends it
static __thread volatile int wake_on;

int
signals_wake_begin(uint64_t mask)
{
    signals_wait_mask(mask);
    if (wake_fd < 0) {
        struct kevent ev;
        int fd = kqueue();

        EV_SET(&ev, 0, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, NULL);
        if (fd >= 0 && !kevent(fd, &ev, 1, NULL, 0, NULL))
            wake_fd = fds_hide(fd);
    }
    wake_on = wake_fd >= 0;
    signals_wait_end();
    return wake_fd;
}

void
signals_wake_end(void)
{
    struct kevent ev;
    const struct timespec now = {0};

    wake_on = 0;
    if (wake_fd >= 0)
        kevent(wake_fd, NULL, 0, &ev, 1, &now);
}

static void
wake(void)
{
    struct kevent ev;
    int saved = errno;

    futex_signalled();
    if (wake_on) {
        EV_SET(&ev, 0, EVFILT_USER, 0, NOTE_TRIGGER, 0, NULL);
        kevent(wake_fd, &ev, 1, NULL, 0, NULL);
    }
    errno = saved;
}

long
sys_pause(GuestRegs *r)
{
    (void)r;
    sigset_t during = signals_wait_begin();
    while (!signals_pending())
        sigsuspend(&during);
    signals_wait_end();
    return -4;
}

long
sys_rt_sigsuspend(GuestRegs *r)
{
    const uint64_t *mask = (const uint64_t *)(uintptr_t)SYS_ARG0(r);

    if (SYS_ARG1(r) != sizeof(uint64_t))
        return -22;
    if (!mask)
        return -14;
    signals_wait_mask(*mask);
    sigset_t during = signals_wait_begin();
    while (!signals_pending())
        sigsuspend(&during);
    signals_wait_end();
    return -4;
}

long
sys_rt_sigreturn(GuestRegs *r)
{
#ifdef ELFTRANS_GUEST_ARM64
    LinuxSigframe *f = (LinuxSigframe *)(uintptr_t)r->sp;
    LinuxUcontext *uc = &f->uc;
    LinuxSigcontext *m = &uc->mcontext;

    for (int i = 0; i < 31; ++i)
        r->x[i] = m->regs[i];
    r->sp = m->sp, r->pc = m->pc;
    r->pstate = (r->pstate & ~(uint64_t)0xf0000000ULL) | (m->pstate & 0xf0000000ULL);
    const LinuxFpsimdContext *fps = (const LinuxFpsimdContext *)m->reserved;
    if (fps->magic == A64_FPSIMD_MAGIC && fps->size >= sizeof(*fps)) {
        memcpy((void *)r->fpstate, fps->vregs, 512);
        memcpy((char *)r->fpstate + 512, &fps->fpsr, 4);
        memcpy((char *)r->fpstate + 516, &fps->fpcr, 4);
    }
    r->kind = FRAME_SIGNAL;
    set_mask(uc->sigmask);
    return SYSCALL_RESTORED;
#else
    LinuxUcontext *uc = (LinuxUcontext *)(uintptr_t)r->rsp;
    LinuxSigcontext *m = &uc->mcontext;

    r->r8 = m->r8, r->r9 = m->r9, r->r10 = m->r10, r->r11 = m->r11;
    r->r12 = m->r12, r->r13 = m->r13, r->r14 = m->r14, r->r15 = m->r15;
    r->rdi = m->rdi, r->rsi = m->rsi, r->rbp = m->rbp, r->rbx = m->rbx;
    r->rdx = m->rdx, r->rax = m->rax, r->rcx = m->rcx, r->rsp = m->rsp, r->rip = m->rip;
    r->rflags = (r->rflags & ~(uint64_t)0x40dd5) | (m->eflags & 0x40dd5);
    if (m->fpstate && r->xsave)
        memcpy((void *)r->xsave, (void *)(uintptr_t)m->fpstate, xsave_size);
    r->kind = FRAME_SIGNAL;
    set_mask(uc->sigmask);
    return SYSCALL_RESTORED;
#endif
}

// Darwin has SIGBUS for an access the page's protection forbids, Linux SIGSEGV with SEGV_ACCERR (2). What stays
// SIGBUS is a page with nothing behind it, such as a mapped file's past its end (BUS_ADRERR, 2)
static int
fault_signal(int sig, uintptr_t address, int access, int *code)
{
    mach_vm_address_t at = address;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;

    if (sig != 7)
        return sig;
    *code = 2;
    if (mach_vm_region(mach_task_self(), &at, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count,
            &object) != KERN_SUCCESS)
        return 7;
    if (object != MACH_PORT_NULL)
        mach_port_deallocate(mach_task_self(), object);
    return at <= address && (info.protection & access) != access ? 11 : 7;
}

// the access a fault wanted, from the page fault's error code (x86-64) or syndrome (AArch64)
#ifdef __aarch64__
#define FAULT_ACCESS(uc) \
    (((uc)->uc_mcontext->__es.__esr >> 26) == 0x20 ? VM_PROT_EXECUTE : \
     (uc)->uc_mcontext->__es.__esr & 0x40 ? VM_PROT_WRITE : VM_PROT_READ)
#else
#define FAULT_ACCESS(uc) \
    ((uc)->uc_mcontext->__es.__err & 0x10 ? VM_PROT_EXECUTE : \
     (uc)->uc_mcontext->__es.__err & 2 ? VM_PROT_WRITE : VM_PROT_READ)
#endif

// ELFTRANS_CRASHDUMP: a fault in guest code prints its registers and the top of its stack, each value with
// the file mapped there, so a return address names the caller
static void
crash_name(uint64_t v, char *out, size_t size)
{
    char path[PATH_MAX];

    out[0] = 0;
    if (v < 0x1000 || proc_regionfilename(getpid(), v, path, sizeof(path)) <= 0)
        return;
    const char *base = strrchr(path, '/');
    snprintf(out, size, " %s", base ? base + 1 : path);
}

#ifdef __aarch64__
void
crash_dump(int code, void *address, const arm_thread_state64_t *s)
{
    char line[PATH_MAX + 96], name[PATH_MAX + 8];
    int n;

    n = snprintf(line, sizeof(line), "elftrans: crash, %d at %p\n", code, address);
    write(2, line, (size_t)n);
    for (int i = 0; i < 29; i++) {
        crash_name(s->__x[i], name, sizeof(name));
        n = snprintf(line, sizeof(line), "elftrans:   x%-2d %016llx%s\n", i, (unsigned long long)s->__x[i], name);
        write(2, line, (size_t)n);
    }
    crash_name(s->__fp, name, sizeof(name));
    n = snprintf(line, sizeof(line), "elftrans:   fp  %016llx%s\n", (unsigned long long)s->__fp, name);
    write(2, line, (size_t)n);
    crash_name(s->__lr, name, sizeof(name));
    n = snprintf(line, sizeof(line), "elftrans:   lr  %016llx%s\n", (unsigned long long)s->__lr, name);
    write(2, line, (size_t)n);
    crash_name(s->__sp, name, sizeof(name));
    n = snprintf(line, sizeof(line), "elftrans:   sp  %016llx%s\n", (unsigned long long)s->__sp, name);
    write(2, line, (size_t)n);
    crash_name(s->__pc, name, sizeof(name));
    n = snprintf(line, sizeof(line), "elftrans:   pc  %016llx%s\n", (unsigned long long)s->__pc, name);
    write(2, line, (size_t)n);
}

void host_signal(int native, siginfo_t *si, void *context);
void
host_signal(int native, siginfo_t *si, void *context)
{
    ucontext_t *uc = context;
    arm_thread_state64_t *s = &uc->uc_mcontext->__ss;
    int sig = native < 32 ? linux_of[native] : 0;
    int fault = native == SIGSEGV || native == SIGBUS || native == SIGILL || native == SIGFPE;
    uintptr_t pc = (uintptr_t)s->__pc;
    int host = !self || guest_in_host || (pc >= host_text_lo && pc < host_text_hi);

    if (host && (native == SIGSEGV || native == SIGBUS)) {
        uintptr_t to = pc, sp = (uintptr_t)s->__sp;
        if (elftrans_fault(&to, &sp)) {
            s->__pc = to, s->__sp = sp;
            return;
        }
    }
    if (fault && host) {
        char line[160];
        int n = snprintf(line, sizeof(line), "elftrans: signal %d in elftrans at %#llx address %p\n", native,
            (unsigned long long)pc, si->si_addr);
        if (n > 0) write(2, line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
        _exit(128 + native);
    }
    if ((fault || native == SIGTRAP) && !host && getenv("ELFTRANS_CRASHDUMP"))
        crash_dump(native, si->si_addr, s);
    if (!self)
        return;
    // the converter elftrans runs is no child of the guest's
    if (native == SIGCHLD && !elftrans_guest_child(si->si_pid))
        return;
    if (fault)
        sig = fault_signal(sig, (uintptr_t)si->si_addr, FAULT_ACCESS(uc), &si->si_code);
    if (sig) {
        LinuxSiginfo info = {0};
        info.signo = sig, info.code = fault ? si->si_code : signals_linux_code(si->si_code);
        if (fault) {
            info.addr = (uintptr_t)si->si_addr;
        } else {
            info.kill.pid = ns_pid(si->si_pid), info.kill.uid = si->si_uid;
            // a child's exit code or signal follows its uid
            if (sig == 17) {
                int32_t status = si->si_code == CLD_EXITED ? si->si_status : signals_linux_number(si->si_status);
                memcpy(&info.raw[8], &status, sizeof(status));
            }
        }
        post(self, sig, &info);
    }
    if (host) {
        wake();
        return;
    }
#ifdef ELFTRANS_FEX
    return;
#else
    GuestRegs g;
    for (int i = 0; i < 29; ++i) g.x[i] = s->__x[i];
    g.x[29] = s->__fp, g.x[30] = s->__lr;
    g.sp = s->__sp, g.pc = s->__pc, g.pstate = s->__cpsr;
    s->__x[19] = push_frame(&g, FRAME_SIGNAL);
    s->__sp = g.fpstate;
    s->__pc = (uint64_t)(uintptr_t)elftrans_entry;
#endif
}
#else
void
crash_dump(int code, void *address, const x86_thread_state64_t *s)
{
    static const char *const names[] = { "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp", "r8", "r9",
        "r10", "r11", "r12", "r13", "r14", "r15", "rip" };
    const uint64_t regs[] = { s->__rax, s->__rbx, s->__rcx, s->__rdx, s->__rsi, s->__rdi, s->__rbp, s->__rsp,
        s->__r8, s->__r9, s->__r10, s->__r11, s->__r12, s->__r13, s->__r14, s->__r15, s->__rip };
    char line[PATH_MAX + 96], name[PATH_MAX + 8];
    int n;

    n = snprintf(line, sizeof(line), "elftrans: crash, %d at %p\n", code, address);
    write(2, line, (size_t)n);
    for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        crash_name(regs[i], name, sizeof(name));
        n = snprintf(line, sizeof(line), "elftrans:   %-3s %016llx%s\n", names[i], (unsigned long long)regs[i], name);
        write(2, line, (size_t)n);
    }
    if (code < 32) {
        extern uint64_t elftrans_guest_fs_base(void);
        uint64_t fs = elftrans_guest_fs_base();

        n = snprintf(line, sizeof(line), "elftrans:   fs base %016llx%s\n", (unsigned long long)fs,
            fs ? "" : " (none)");
        write(2, line, (size_t)n);
        if (fs) {
            const uint64_t *tcb = (const uint64_t *)(uintptr_t)fs;

            crash_name(tcb[0], name, sizeof(name));
            n = snprintf(line, sizeof(line), "elftrans:   fs:0 %016llx%s, fs:0x10 %016llx, tid %d\n",
                (unsigned long long)tcb[0], name, (unsigned long long)tcb[2], *(const int *)(uintptr_t)(fs + 0x2d0));
            write(2, line, (size_t)n);
        }
    }
    for (int i = 0; i < (getenv("ELFTRANS_CRASHDUMP_WORDS") ? atoi(getenv("ELFTRANS_CRASHDUMP_WORDS")) : 32); i++) {
        uint64_t word;
        mach_vm_size_t got;

        // the stack may end before the words do, and a fault here would wait for the thread it is on
        if (mach_vm_read_overwrite(mach_task_self(), s->__rsp + (uint64_t)i * 8, 8, (uintptr_t)&word, &got))
            break;
        crash_name(word, name, sizeof(name));
        if (!name[0])
            continue;
        n = snprintf(line, sizeof(line), "elftrans:   [rsp+%#x] %016llx%s\n", i * 8, (unsigned long long)word, name);
        write(2, line, (size_t)n);
    }
}

// in guest code the thread goes in through elftrans_entry and gets the signal there, in elftrans or libSystem
// code it waits as pending while the host call returns EINTR
void host_signal(int native, siginfo_t *si, void *context);
void
host_signal(int native, siginfo_t *si, void *context)
{
    ucontext_t *uc = context;
    x86_thread_state64_t *s = &uc->uc_mcontext->__ss;
    int sig = native < 32 ? linux_of[native] : 0;
    int fault = native == SIGSEGV || native == SIGBUS || native == SIGILL || native == SIGFPE;
    uintptr_t rip = (uintptr_t)s->__rip;
    int host = !self || guest_in_host || (rip >= host_text_lo && rip < host_text_hi);

    // these are never blocked here, so one that was sent may come at any time. Darwin gives it the details of a fault,
    // but the thread was not in the kernel for one of the processor's 32 exceptions
    int sent = fault && uc->uc_mcontext->__es.__trapno >= 32;
    if (sent)
        fault = 0, si->si_code = SI_USER, si->si_pid = 0, si->si_uid = 0;
#ifdef ELFTRANS_COMPAT32
    if (elftrans_guest32) {
        if (fault && !host && compat32_trap(native, context))
            return;
    }
#endif
    if (fault && !host) {
        last_fault[0] = uc->uc_mcontext->__es.__trapno, last_fault[1] = uc->uc_mcontext->__es.__err;
        last_fault[2] = uc->uc_mcontext->__es.__faultvaddr;
        // Linux calls a page in the kernel's half protected, whether there is one or not
        if (last_fault[0] == 14 && last_fault[2] >> 47)
            last_fault[1] |= 1;
    }

    if (host && fault && (native == SIGSEGV || native == SIGBUS)) {
        uintptr_t to = rip, sp = (uintptr_t)s->__rsp;
        if (elftrans_fault(&to, &sp)) {
            s->__rip = to, s->__rsp = sp;
            return;
        }
    }
    if (fault && host) {
        char line[160];
        int n = snprintf(line, sizeof(line), "elftrans: signal %d in elftrans at %#llx address %p\n", native,
            (unsigned long long)rip, si->si_addr);
        if (n > 0) write(2, line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
        _exit(128 + native);
    }
    if ((fault || native == SIGTRAP) && !host && getenv("ELFTRANS_CRASHDUMP"))
        crash_dump(native, si->si_addr, s);
    if (!self)
        return;
    // the converter elftrans runs is no child of the guest's
    if (native == SIGCHLD && !elftrans_guest_child(si->si_pid))
        return;
    if (fault)
        sig = fault_signal(sig, (uintptr_t)si->si_addr, FAULT_ACCESS(uc), &si->si_code);
    if (sig) {
        LinuxSiginfo info = {0};
        info.signo = sig, info.code = fault ? si->si_code : signals_linux_code(si->si_code);
        if (fault) {
            info.code = linux_fault_code(native, last_fault[0], si->si_code);
            info.addr = info.code == 0x80 ? 0 : (uintptr_t)si->si_addr;
        } else {
            info.kill.pid = ns_pid(si->si_pid), info.kill.uid = si->si_uid;
            // a child's exit code or signal follows its uid
            if (sig == 17) {
                int32_t status = si->si_code == CLD_EXITED ? si->si_status : signals_linux_number(si->si_status);
                memcpy(&info.raw[8], &status, sizeof(status));
            }
        }
        if (sent && (guest_mask & BIT(sig)))
            fault_signal_sent(sig, &info);
        else
            post(self, sig, &info);
    }
    if (host) {
        wake();
        return;
    }
    if (fault && sig)
        fault_unrefused(sig);
#ifdef ELFTRANS_COMPAT32
    if (elftrans_guest32) {
        compat32_divert(context, FRAME_SIGNAL);
        return;
    }
#endif

    GuestRegs g;
    g.rax = s->__rax, g.rbx = s->__rbx, g.rcx = s->__rcx, g.rdx = s->__rdx;
    g.rsi = s->__rsi, g.rdi = s->__rdi, g.rbp = s->__rbp, g.rsp = s->__rsp;
    g.r8 = s->__r8, g.r9 = s->__r9, g.r10 = s->__r10, g.r11 = s->__r11;
    g.r12 = s->__r12, g.r13 = s->__r13, g.r14 = s->__r14, g.r15 = s->__r15;
    g.rip = s->__rip, g.rflags = s->__rflags;
    s->__rbx = push_frame(&g, FRAME_SIGNAL);
    s->__rsp = g.xsave;
    s->__rip = (uint64_t)(uintptr_t)elftrans_entry;
}
#endif

// SIGTRAP, once it is known not to be a syscall
void
signals_trap(int native, siginfo_t *si, void *context)
{
    host_signal(native, si, context);
}

ELFTRANS_GS_HANDLER(host_signal_gs, host_signal)

static int
install_native(int native, uintptr_t handler, uint64_t linux_flags)
{
    struct sigaction sa = {0};

    sigfillset(&sa.sa_mask);
    if (handler > 1 || native == SIGSEGV || native == SIGBUS || native == SIGILL || native == SIGFPE ||
        native == CARRIER) {
        sa.sa_sigaction = host_signal_gs;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    } else {
        sa.sa_handler = handler ? SIG_IGN : SIG_DFL;
    }
    // SA_NOCLDSTOP and SA_NOCLDWAIT
    if (native == SIGCHLD)
        sa.sa_flags |= (linux_flags & 1 ? SA_NOCLDSTOP : 0) | (linux_flags & 2 ? SA_NOCLDWAIT : 0);
    return sigaction(native, &sa, NULL);
}

int
signals_install(void)
{
    unsigned long size = 0;
    const uint8_t *text = getsegmentdata(&_mh_execute_header, "__TEXT", &size);

    host_text_lo = (uintptr_t)text, host_text_hi = (uintptr_t)text + size;
    for (int sig = 1; sig < 32; ++sig)
        if (native_of[sig])
            linux_of[native_of[sig]] = sig;
    if (install_native(SIGSEGV, 0, 0) || install_native(SIGBUS, 0, 0) || install_native(SIGILL, 0, 0) ||
        install_native(SIGFPE, 0, 0) || install_native(CARRIER, 0, 0))
        return -1;
#ifdef ELFTRANS_GUEST_ARM64
    {
        uintptr_t tramp = (uintptr_t)&elftrans_a64_sigreturn_brk;
        pthread_mutex_lock(&sites_lock);
        int rc = publish_sites(0, 0, &tramp, 1);
        pthread_mutex_unlock(&sites_lock);
        if (rc) return -1;
    }
#endif
    signals_thread_start(signals_thread_new(getpid(), 0), 0);
    return 0;
}

// fork: no other thread may hold the signal tables while the process is copied
void
signals_fork_prepare(void)
{
    pthread_mutex_lock(&action_lock);
    pthread_mutex_lock(&threads_lock);
    pthread_mutex_lock(&shared_lock);
    pthread_mutex_lock(&queue_lock);
}

void
signals_fork_parent(void)
{
    pthread_mutex_unlock(&queue_lock);
    pthread_mutex_unlock(&shared_lock);
    pthread_mutex_unlock(&threads_lock);
    pthread_mutex_unlock(&action_lock);
}

// the child: the forking thread is the only one left, with nothing pending, as a Linux child starts
void
signals_fork_child(int tid)
{
    memset(threads, 0, sizeof(threads));
    living = 1;
    if (self) {
        self->tid = tid;
        atomic_store(&self->pending, 0);
        self->queue = NULL;
        threads[0] = self;
    }
    atomic_store(&shared_pending, 0);
    shared_queue = NULL, queued = 0;
    // a kqueue does not cross a fork
    wake_fd = -1;
    pthread_mutex_unlock(&queue_lock);
    pthread_mutex_unlock(&shared_lock);
    pthread_mutex_unlock(&threads_lock);
    pthread_mutex_unlock(&action_lock);
}

// the Linux signals the guest ignores: exec keeps them ignored, and the mask, as Linux does
uint64_t
signals_ignored(void)
{
    uint64_t mask = 0;

    pthread_mutex_lock(&action_lock);
    for (int sig = 1; sig < NSIG_LINUX; ++sig)
        if (actions[sig].handler == 1)
            mask |= BIT(sig);
    pthread_mutex_unlock(&action_lock);
    return mask;
}

// CLONE_CLEAR_SIGHAND: what has a handler gets its default back, what is ignored stays ignored
void
signals_clear_handlers(void)
{
    pthread_mutex_lock(&action_lock);
    for (int sig = 1; sig < NSIG_LINUX; ++sig) {
        int native = sig < 32 ? native_of[sig] : 0;

        if (actions[sig].handler <= 1)
            continue;
        memset(&actions[sig], 0, sizeof(actions[sig]));
        if (native && sig != 5)
            install_native(native, 0, 0);
    }
    pthread_mutex_unlock(&action_lock);
}

void
signals_inherit(uint64_t mask, uint64_t ignored)
{
    pthread_mutex_lock(&action_lock);
    for (int sig = 1; sig < NSIG_LINUX; ++sig) {
        int native = sig < 32 ? native_of[sig] : 0;

        if (!(ignored & BIT(sig)) || sig == 9 || sig == 19)
            continue;
        actions[sig].handler = 1;
        if (native && sig != 5)
            install_native(native, 1, 0);
    }
    pthread_mutex_unlock(&action_lock);
    set_mask(mask);
}

// a Darwin signal number as Linux numbers it, for wait statuses
int
signals_linux_number(int native)
{
    return native > 0 && native < 32 && linux_of[native] ? linux_of[native] : native;
}

long
sys_rt_sigaction(GuestRegs *r)
{
    int sig = (int)SYS_ARG0(r);
    const LinuxSigaction *action = (const LinuxSigaction *)(uintptr_t)SYS_ARG1(r);
    LinuxSigaction *previous = (LinuxSigaction *)(uintptr_t)SYS_ARG2(r);

    if (SYS_ARG3(r) != sizeof(uint64_t) || sig < 1 || sig >= NSIG_LINUX)
        return -22;
    if (action && (sig == 9 || sig == 19))
        return -22;
    // read before the lock is taken: a bad pointer ends the call here
    LinuxSigaction wanted = {0};
    if (action)
        wanted = *action;
    pthread_mutex_lock(&action_lock);
    LinuxSigaction old = actions[sig];
    long result = 0;
    if (action) {
        int native = sig < 32 ? native_of[sig] : 0;
        // the int3 of converted sites is elftrans's own, a guest SIGTRAP disposition is kept but not installed
        if (native && sig != 5 && install_native(native, wanted.handler, wanted.flags))
            result = -linux_error(errno);
        else
            actions[sig] = wanted;
    }
    pthread_mutex_unlock(&action_lock);
    if (previous && !result)
        *previous = old;
    return result;
}

long
sys_rt_sigprocmask(GuestRegs *r)
{
    int how = (int)SYS_ARG0(r);
    const uint64_t *set = (const uint64_t *)(uintptr_t)SYS_ARG1(r);
    uint64_t *old = (uint64_t *)(uintptr_t)SYS_ARG2(r);
    uint64_t previous = guest_mask;

    if (SYS_ARG3(r) != sizeof(uint64_t))
        return -22;
    if (set) {
        if (how == 0) set_mask(guest_mask | *set);
        else if (how == 1) set_mask(guest_mask & ~*set);
        else if (how == 2) set_mask(*set);
        else return -22;
    }
    if (old) *old = previous;
    return 0;
}

long
sys_sigaltstack(GuestRegs *r)
{
    const LinuxStack *ss = (const LinuxStack *)(uintptr_t)SYS_ARG0(r);
    LinuxStack *old = (LinuxStack *)(uintptr_t)SYS_ARG1(r);

    if (old) {
        *old = self->altstack;
        old->flags = !self->altstack.sp ? SS_LINUX_DISABLE : on_altstack(GUEST_SP(r)) ? SS_LINUX_ONSTACK : 0;
    }
    if (ss) {
        if (on_altstack(GUEST_SP(r)))
            return -1;
        if (ss->flags & SS_LINUX_DISABLE)
            memset(&self->altstack, 0, sizeof(self->altstack));
        else if (ss->size < 2048)
            return -12;
        else
            self->altstack = *ss, self->altstack.flags = 0;
    }
    return 0;
}

// a signal for one guest thread: this one gets it on the way out, another is woken by its Darwin signal
static long
send_to_thread(int tid, int sig)
{
    LinuxSiginfo info = {0};

    if (tid <= 0 || sig < 0 || sig >= NSIG_LINUX) return -22;
    info.signo = sig, info.code = -6, info.kill.pid = ns_pid(getpid()), info.kill.uid = getuid();
    return post_to(tid, sig, &info);
}

long
sys_tkill(GuestRegs *r)
{
    return send_to_thread((int)SYS_ARG0(r), (int)SYS_ARG1(r));
}

long
sys_tgkill(GuestRegs *r)
{
    // another process gives it to its thread itself, Darwin would take any of them. SIGKILL, SIGCONT and SIGSTOP are for
    // all of it, and so is what comes for the main thread of a process that doesn't answer
    int pid = (int)SYS_ARG0(r), tid = (int)SYS_ARG1(r), sig = (int)SYS_ARG2(r);
    if (pid != getpid()) {
        int whole = sig == 9 || sig == 18 || sig == 19;

        if (pid <= 0 || tid <= 0 || sig < 0 || sig >= NSIG_LINUX) return -22;
        if (tid != pid || !whole) {
            long result = procpeer_signal(pid, tid, whole ? 0 : sig);
            if (result ? tid != pid : !whole) return result ? -3 : 0;
        }
        if (sig >= 32 || (sig && !native_of[sig])) return -22;
        return kill(pid, sig ? native_of[sig] : 0) ? -linux_error(errno) : 0;
    }
    return send_to_thread((int)SYS_ARG1(r), (int)SYS_ARG2(r));
}

long
sys_kill(GuestRegs *r)
{
    int pid = (int)SYS_ARG0(r), sig = (int)SYS_ARG1(r);

    if (sig < 0 || sig >= NSIG_LINUX) return -22;
    // this process: a Darwin signal for the ones with a counterpart, the guest's own threads for the others
    if (pid == getpid() && sig) {
        int32_t from[2] = { ns_pid(getpid()), (int32_t)getuid() };
        int direct = 0;
#ifndef __aarch64__
        // Darwin would leave out who sent these (host_signal)
        direct = sig == 4 || sig == 7 || sig == 8 || sig == 11;
#endif
        if (sig < 32 && native_of[sig] && !direct)
            return kill(pid, native_of[sig]) ? -linux_error(errno) : 0;
        return signals_post_process(sig, 0, from, sizeof(from));
    }
    if (sig >= 32 || (sig && !native_of[sig])) return -22;
    return kill(pid, sig ? native_of[sig] : 0) ? -linux_error(errno) : 0;
}

// signals blocked and waiting: this thread's, the process's, and those Darwin holds back for either
long
sys_rt_sigpending(GuestRegs *r)
{
    uint64_t *out = (uint64_t *)(uintptr_t)SYS_ARG0(r), mask;
    sigset_t native;

    if (SYS_ARG1(r) != sizeof(uint64_t))
        return -22;
    mask = atomic_load(&self->pending) | atomic_load(&shared_pending);
    if (!sigpending(&native))
        for (int sig = 1; sig < 32; ++sig)
            if (native_of[sig] && sigismember(&native, native_of[sig]))
                mask |= BIT(sig);
    *out = mask & guest_mask;
    return 0;
}

// rt_sigtimedwait: a signal of the set taken without its handler, waited for with the set unblocked. One whose
// disposition is the default gets elftrans's handler on the Darwin side, else the wait would end the process
long
sys_rt_sigtimedwait(GuestRegs *r)
{
    const uint64_t *set_arg = (const uint64_t *)(uintptr_t)SYS_ARG0(r);
    LinuxSiginfo *out = (LinuxSiginfo *)(uintptr_t)SYS_ARG1(r), info;
    const struct timespec *limit = (const struct timespec *)(uintptr_t)SYS_ARG2(r);
    struct timespec now, end = {0};
    int sig;

    if (SYS_ARG3(r) != sizeof(uint64_t))
        return -22;
    if (!set_arg)
        return -14;
    if (limit && (limit->tv_sec < 0 || limit->tv_nsec < 0 || limit->tv_nsec >= 1000000000))
        return -22;
    uint64_t set = *set_arg & ~(BIT(9) | BIT(19)), before = guest_mask;
    // no fault may come while every signal is blocked
    if (out)
        guest_writable(out, sizeof(*out));
    if (limit) {
        uint64_t length = guest_ns(limit->tv_sec, limit->tv_nsec);
        clock_gettime(CLOCK_MONOTONIC, &end);
        end.tv_sec += (time_t)(length / 1000000000), end.tv_nsec += (long)(length % 1000000000);
        if (end.tv_nsec >= 1000000000)
            end.tv_sec++, end.tv_nsec -= 1000000000;
    }
    pthread_mutex_lock(&action_lock);
    for (int s = 1; s < 32; ++s)
        if ((set & BIT(s)) && native_of[s] && s != 5 && actions[s].handler <= 1)
            install_native(native_of[s], 2, 0);
    pthread_mutex_unlock(&action_lock);

    long result;
    // the mask other threads see: a signal of the set may be sent to this one
    atomic_store(&self->mask, before & ~set);
    signals_wait_begin();
    sigset_t during = native_mask(before & ~set);
    for (int looked = 0;; looked = 1) {
        struct timespec left, *lp = NULL;

        if ((sig = take_pending(set, &info))) {
            if (out) *out = info;
            result = sig;
            break;
        }
        if (signals_pending()) {
            result = -4;
            break;
        }
        if (limit) {
            clock_gettime(CLOCK_MONOTONIC, &now);
            left.tv_sec = end.tv_sec - now.tv_sec, left.tv_nsec = end.tv_nsec - now.tv_nsec;
            if (left.tv_nsec < 0)
                left.tv_sec--, left.tv_nsec += 1000000000;
            // a signal Darwin holds back arrives once it is unblocked, which a pselect of no time does not do
            if (left.tv_sec < 0 || (!left.tv_sec && !left.tv_nsec)) {
                sigset_t held;
                if (looked) {
                    result = -11;
                    break;
                }
                pthread_sigmask(SIG_SETMASK, &during, &held);
                pthread_sigmask(SIG_SETMASK, &held, NULL);
                continue;
            }
            // Darwin refuses a wait of more than 100000000 seconds
            if (left.tv_sec > 100000000)
                left.tv_sec = 100000000;
            lp = &left;
        }
        pselect(0, NULL, NULL, NULL, lp, &during);
    }
    atomic_store(&self->mask, before);
    signals_wait_end();
    return result;
}

// rt_sigqueueinfo and rt_tgsigqueueinfo: the caller's own siginfo, for this process. Another process gets the
// signal without it
long
sys_rt_sigqueueinfo(GuestRegs *r)
{
    int thread = (long)SYS_NR(r) == NR_rt_tgsigqueueinfo;
    int pid = (int)SYS_ARG0(r), sig = (int)(thread ? SYS_ARG2(r) : SYS_ARG1(r));
    const LinuxSiginfo *info = (const LinuxSiginfo *)(uintptr_t)(thread ? SYS_ARG3(r) : SYS_ARG2(r));

    if (sig < 0 || sig >= NSIG_LINUX)
        return -22;
    if (!info)
        return -14;
    if (pid != getpid()) {
        if (sig >= 32 || (sig && !native_of[sig]))
            return -22;
        return kill(pid, sig ? native_of[sig] : 0) ? -linux_error(errno) : 0;
    }
    if (!sig)
        return 0;
    LinuxSiginfo copy = *info;
    copy.signo = sig;
    return thread ? post_to((int)SYS_ARG1(r), sig, &copy) : signals_post_process(sig, copy.code, copy.raw, sizeof(copy.raw));
}
