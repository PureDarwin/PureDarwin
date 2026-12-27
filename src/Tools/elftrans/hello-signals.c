// hello-signals.c - handlers, masks, the alternate stack, an interrupted read, and SSE state across a syscall
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <poll.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

static volatile sig_atomic_t got, on_alt;
static char altbuf[65536];

static void
on_usr1(int sig, siginfo_t *si, void *uc)
{
    (void)uc;
    if (sig == SIGUSR1 && si->si_signo == SIGUSR1) ++got;
}

static void
on_usr2(int sig)
{
    char here;

    (void)sig;
    on_alt = &here >= altbuf && &here < altbuf + sizeof(altbuf);
}

static void *
poke(void *target)
{
    usleep(200000);
    pthread_kill(*(pthread_t *)target, SIGUSR1);
    return NULL;
}

#ifndef __aarch64__
// what ends a child that writes where it may not, the signal blocked or ignored: 0 when it was SIGSEGV
static int
fault_ends(int ignored)
{
    int status;
    pid_t pid = fork();

    if (!pid) {
        const struct rlimit none = { 0, 0 };
        sigset_t all;

        setrlimit(RLIMIT_CORE, &none);
        // a program that has the fault again and again is ended by another signal
        alarm(10);
        sigfillset(&all);
        sigdelset(&all, SIGALRM);
        if (ignored)
            signal(SIGSEGV, SIG_IGN);
        else
            sigprocmask(SIG_BLOCK, &all, NULL);
        char *page = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        *(volatile char *)page = 1;
        _exit(0);
    }
    return waitpid(pid, &status, 0) != pid || !WIFSIGNALED(status) || WTERMSIG(status) != SIGSEGV;
}

static void *
take(void *set)
{
    int sig = 0;

    sigwait(set, &sig);
    return sig == SIGSEGV ? set : NULL;
}

static volatile int trap[4];

static void
on_trap(int sig, siginfo_t *info, void *context)
{
    ucontext_t *uc = context;

    trap[0] = sig, trap[1] = info->si_code, trap[2] = (int)uc->uc_mcontext.gregs[REG_TRAPNO];
    trap[3] = (int)uc->uc_mcontext.gregs[REG_ERR];
#ifdef __x86_64__
    uint16_t cs, ss, frame[4];
    __asm__("movw %%cs, %0; movw %%ss, %1" : "=r"(cs), "=r"(ss));
    memcpy(frame, &uc->uc_mcontext.gregs[REG_CSGSFS], sizeof(frame));
    if (frame[0] != cs || frame[3] != ss)
        trap[0] = 0;
#endif
    // each of the instructions below is two bytes long
#ifdef __i386__
    uc->uc_mcontext.gregs[REG_EIP] += 2;
#else
    uc->uc_mcontext.gregs[REG_RIP] += 2;
#endif
}

// what a handler is told of a fault: the reason, the processor's vector and the error code
static int
trap_details(void)
{
    static const int signals[] = { SIGFPE, SIGILL, SIGSEGV };
    struct sigaction sa = {0};
    int a = 1, d = 0;

    sa.sa_sigaction = on_trap;
    sa.sa_flags = SA_SIGINFO;
    for (int i = 0; i < 3; i++)
        sigaction(signals[i], &sa, NULL);

    __asm__ volatile("divl %2" : "+a"(a), "+d"(d) : "c"(0));
    if (trap[0] != SIGFPE || trap[1] != FPE_INTDIV || trap[2] != 0)
        return 1;
    __asm__ volatile("ud2" ::: "memory");
    if (trap[0] != SIGILL || trap[1] != ILL_ILLOPN || trap[2] != 6)
        return 1;
    // an interrupt a program may not raise
    __asm__ volatile("int $0x41" ::: "memory");
    if (trap[0] != SIGSEGV || trap[1] != 0x80 || trap[2] != 13 || trap[3] != 0x41 * 8 + 2)
        return 1;
    __asm__ volatile("movb %%al, (%1)" :: "a"(0), "c"(8L) : "memory");
    if (trap[0] != SIGSEGV || trap[1] != SEGV_MAPERR || trap[2] != 14 || trap[3] != 6)
        return 1;
#ifdef __x86_64__
    __asm__ volatile("movb %%al, (%1)" :: "a"(0), "c"(0xffffefffff000000UL) : "memory");
    if (trap[0] != SIGSEGV || trap[2] != 14 || trap[3] != 7)
        return 1;
#endif
#ifdef __i386__
    // back to Linux's 32-bit code segment by an interrupt's return, as Wine does
    __asm__ volatile("pushfl; pushl $0x23; pushl $1f; iret; hlt; 1:" ::: "memory", "cc");
    // and its data segment, written through
    int before, there = 1;
    __asm__ volatile("movl %%ds, %0; movl %2, %%ds; movl $5, %%ds:%1; movl %0, %%ds" : "=&r"(before), "+m"(there) : "r"(0x2b));
    __asm__ volatile("pushl %%es; movl %1, %%es; movl $0, %%es:(%2); popl %%es" : "+m"(there) : "r"(0x2b), "r"(&there));
    if (there)
        return 1;
#endif
    for (int i = 0; i < 3; i++)
        signal(signals[i], SIG_DFL);
    return 0;
}

// sent and not a fault, it waits like any other: until it is unblocked, or for a thread in sigwait
static int
sent_waits(void)
{
    struct sigaction sa = {0};
    sigset_t segv, pending;
    pthread_t other;
    void *result;

    sa.sa_handler = on_usr2;
    sigaction(SIGSEGV, &sa, NULL);
    sigemptyset(&segv);
    sigaddset(&segv, SIGSEGV);
    sigprocmask(SIG_BLOCK, &segv, NULL);
    on_alt = 2;
    if (kill(getpid(), SIGSEGV))
        return 1;
    usleep(20000);
    if (on_alt != 2 || sigpending(&pending) || !sigismember(&pending, SIGSEGV))
        return 1;
    sigprocmask(SIG_UNBLOCK, &segv, NULL);
    if (on_alt == 2)
        return 1;
    sigprocmask(SIG_BLOCK, &segv, NULL);
    if (pthread_create(&other, NULL, take, &segv))
        return 1;
    usleep(100000);
    kill(getpid(), SIGSEGV);
    pthread_join(other, &result);
    signal(SIGSEGV, SIG_DFL);
    sigprocmask(SIG_UNBLOCK, &segv, NULL);
    return result != &segv;
}
#endif

// signals for one thread of another process, each has to reach that thread and end its read
static volatile int took_by;
static int from_parent[2], to_parent[2];

static void
note_thread(int sig)
{
    (void)sig;
    took_by = (int)syscall(SYS_gettid);
}

static void *
reader(void *unused)
{
    int me = (int)syscall(SYS_gettid);
    char c, *told = unused;

    write(to_parent[1], &me, sizeof(me));
    for (;;) {
        ssize_t n = read(from_parent[0], &c, 1);
        int by = n < 0 && errno == EINTR ? took_by : -1;

        if (by != me)
            by = -1;
        write(to_parent[1], &by, sizeof(by));
        if (n == 0)
            return told;
    }
}

static int
answer(int *value)
{
    struct pollfd p = { to_parent[0], POLLIN, 0 };

    return poll(&p, 1, 5000) == 1 && read(to_parent[0], value, sizeof(*value)) == sizeof(*value);
}

static int
sent_across(void)
{
    int tids[2], by, result = 0;

    if (pipe(from_parent) || pipe(to_parent))
        return 1;
    pid_t pid = fork();
    if (!pid) {
        struct sigaction sa = { .sa_handler = note_thread };
        pthread_t other;

        alarm(60);
        close(from_parent[1]);
        sigaction(SIGUSR1, &sa, NULL);
        pthread_create(&other, NULL, reader, NULL);
        reader(NULL);
        _exit(0);
    }
    if (!answer(&tids[0]) || !answer(&tids[1]))
        result = 2;
    for (int i = 0; i < 600 && !result; i++) {
        int tid = tids[i & 1];

        if (syscall(SYS_tgkill, pid, tid, SIGUSR1))
            result = 3;
        else if (!answer(&by))
            result = 4;
        else if (by != tid)
            result = 5;
        if (result)
            printf("signal %d for thread %d of %d\n", i, tid, (int)pid);
    }
    if (!result && (syscall(SYS_tgkill, pid, tids[1] + 5000, SIGUSR1) != -1 || errno != ESRCH || syscall(SYS_tgkill, pid, tids[0], 0)))
        result = 6;
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return result;
}

int
main(void)
{
    struct sigaction sa = {0};
    sa.sa_sigaction = on_usr1;
    sa.sa_flags = SA_SIGINFO;
    if (sigaction(SIGUSR1, &sa, NULL)) return 1;
    raise(SIGUSR1);
    if (got != 1) return 2;

    // blocked, then delivered when unblocked
    sigset_t usr1;
    sigemptyset(&usr1);
    sigaddset(&usr1, SIGUSR1);
    sigprocmask(SIG_BLOCK, &usr1, NULL);
    raise(SIGUSR1);
    if (got != 1) return 3;
    sigprocmask(SIG_UNBLOCK, &usr1, NULL);
    if (got != 2) return 4;

    stack_t st = { .ss_sp = altbuf, .ss_size = sizeof(altbuf) };
    struct sigaction sb = {0};
    sb.sa_handler = on_usr2;
    sb.sa_flags = SA_ONSTACK;
    if (sigaltstack(&st, NULL) || sigaction(SIGUSR2, &sb, NULL)) return 5;
    raise(SIGUSR2);
    if (!on_alt) return 6;

    // no SA_RESTART: a signal from another thread ends a blocking read with EINTR
    int fds[2];
    pthread_t me = pthread_self(), other;
    char c;
    if (pipe(fds) || pthread_create(&other, NULL, poke, &me)) return 7;
    ssize_t n = read(fds[0], &c, 1);
    if (n != -1 || errno != EINTR || got != 3) return 8;
    pthread_join(other, NULL);

    // a syscall keeps the vector registers
    double in = 2.5, out = 0;
#ifdef __aarch64__
    __asm__ volatile("ldr d7, %1\n\tmov x8, #172\n\tsvc #0\n\tstr d7, %0"
        : "=m"(out) : "m"(in) : "x0", "x8", "d7", "memory");
#elif defined(__i386__)
    __asm__ volatile("movsd %1, %%xmm7\n\tmov $20, %%eax\n\tint $0x80\n\tmovsd %%xmm7, %0"
        : "=m"(out) : "m"(in) : "eax", "xmm7", "memory");
#else
    __asm__ volatile("movsd %1, %%xmm7\n\tmov $39, %%eax\n\tsyscall\n\tmovsd %%xmm7, %0"
        : "=m"(out) : "m"(in) : "rax", "rcx", "r11", "xmm7", "memory");
#endif
    if (out != in) return 9;

#ifndef __aarch64__
    if (fault_ends(0)) return 10;
    if (fault_ends(1)) return 11;
    if (sent_waits()) return 12;
    if (trap_details()) { printf("%d %d %d %#x\n", trap[0], trap[1], trap[2], trap[3]); return 13; }
#endif

    int across = sent_across();
    if (across) { printf("across %d\n", across); return 14; }

    puts("signals on XNU");
    return 0;
}
