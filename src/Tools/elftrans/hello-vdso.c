// hello-vdso.c - the time without a syscall: the same as with one, never going back, and signals still arrive
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static int failed;
static void
check(int ok, const char *what)
{
    if (!ok) printf("FAILED: %s\n", what), failed = 1;
}

static long long
ns(const struct timespec *t)
{
    return t->tv_sec * 1000000000ll + t->tv_nsec;
}

static void *
never_back(void *arg)
{
    struct timespec t;
    long long last = 0, at;
    for (int i = 0; i < 40000; ++i) {
        if (i % 16) clock_gettime(CLOCK_MONOTONIC, &t);
        else syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
        at = ns(&t);
        if (at < last) return (void *)1;
        last = at;
    }
    return arg;
}

static volatile sig_atomic_t rang;
static void
ring(int sig)
{
    (void)sig;
    rang++;
}

int
main(void)
{
    static const int clocks[] = { CLOCK_REALTIME, CLOCK_MONOTONIC, CLOCK_REALTIME_COARSE, CLOCK_MONOTONIC_COARSE,
        CLOCK_BOOTTIME, CLOCK_MONOTONIC_RAW, CLOCK_PROCESS_CPUTIME_ID, CLOCK_THREAD_CPUTIME_ID };
    struct timespec a, b, c;
    check(getauxval(AT_SYSINFO_EHDR) != 0, "AT_SYSINFO_EHDR");
    for (size_t i = 0; i < sizeof(clocks) / sizeof(*clocks); ++i) {
        int ok = !syscall(SYS_clock_gettime, clocks[i], &a) && !clock_gettime(clocks[i], &b) &&
            !syscall(SYS_clock_gettime, clocks[i], &c);
        if (!ok || ns(&a) > ns(&b) || ns(&b) > ns(&c))
            printf("clock %d: %lld %lld %lld\n", clocks[i], ns(&a), ns(&b), ns(&c)), failed = 1;
    }
    check(clock_gettime(99, &a) == -1, "a clock that isn't there");
    struct timeval tv;
    clock_gettime(CLOCK_REALTIME, &a), gettimeofday(&tv, NULL), clock_gettime(CLOCK_REALTIME, &b);
    long long day = tv.tv_sec * 1000000000ll + tv.tv_usec * 1000ll;
    // it has no nanoseconds
    check(day > ns(&a) - 1000 && day <= ns(&b), "gettimeofday");
    time_t now, same = time(&now);
    check(now == same && now - tv.tv_sec >= 0 && now - tv.tv_sec < 2, "time");

    pthread_t t[4];
    void *bad;
    for (int i = 0; i < 4; ++i) pthread_create(&t[i], NULL, never_back, NULL);
    for (int i = 0; i < 4; ++i) pthread_join(t[i], &bad), check(!bad, "the time went back");

    // a program that does nothing but ask for the time still gets its signals
    signal(SIGALRM, ring);
    ualarm(20000, 20000);
    clock_gettime(CLOCK_MONOTONIC, &a);
    long calls = 0;
    do {
        clock_gettime(CLOCK_MONOTONIC, &b);
        calls++;
    } while (rang < 10 && ns(&b) - ns(&a) < 5000000000ll);
    check(rang >= 10, "signals while asking for the time");
    printf("%ld ns a call\n", (long)((ns(&b) - ns(&a)) / calls));
    puts(failed ? "vdso tests failed" : "vdso tests passed");
    return failed;
}
