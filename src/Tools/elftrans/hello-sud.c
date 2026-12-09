// hello-sud.c - Syscall User Dispatch, ARCH_SET_GS and Mach-O code a Linux program maps, as pdlinux does
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// usage: hello-sud hello-sud-macho.dylib OFFSET-OF-probe (build-macos.sh, a macOS host)
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

static volatile char selector;
static volatile long seen_nr, seen_code, seen_arch;
static uint64_t tsd[4] = { 0, 42, 0, 0 };
extern char allowed_start[], allowed_end[];
__asm__(".text\nallowed_start:\nrestorer:\n mov $15, %eax\n syscall\n hlt\nallowed_end:\n");
extern void restorer(void);

struct ksa { void (*h)(int, siginfo_t *, void *); unsigned long flags; void (*r)(void); uint64_t mask; };

static void on_sigsys(int sig, siginfo_t *si, void *ctx)
{
    ucontext_t *uc = ctx;
    (void)sig;
    selector = 0;
    seen_nr = si->si_syscall, seen_code = si->si_code, seen_arch = si->si_arch;
    uc->uc_mcontext.gregs[REG_RAX] = 7;
    selector = 1;
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    int fd = open(argv[1], O_RDONLY);
    long off = strtol(argv[2], 0, 0);
    char *base = mmap(NULL, 1 << 20, PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, 0);
    if (base == MAP_FAILED) { puts("mmap failed"); return 3; }
    long (*probe)(void) = (long (*)(void))(base + off);

    struct ksa sa = { on_sigsys, SA_SIGINFO | 0x04000000, restorer, 0 };
    if (syscall(SYS_rt_sigaction, SIGSYS, &sa, NULL, 8)) { puts("sigaction failed"); return 4; }
    if (syscall(SYS_arch_prctl, 0x1001, tsd)) { puts("ARCH_SET_GS failed"); return 5; }
    if (prctl(59, 1, (unsigned long)allowed_start, (unsigned long)(allowed_end - allowed_start), &selector)) {
        puts("SUD failed"); return 6;
    }
    selector = 1;
    long r = probe();
    selector = 0;
    printf("probe %ld nr %#lx code %ld arch %#lx\n", r, seen_nr, seen_code, seen_arch);
    int ok = r == 7 * 1000 + 42 && seen_nr == 0x2000014 && seen_code == 2 && seen_arch == 0xc000003e;
    puts(ok ? "sud tests passed" : "sud tests FAILED");
    return !ok;
}
