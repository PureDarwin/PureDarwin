// pdcrash.c - a crash backtrace for programs PureDarwin has no debugger for: inserted with
// DYLD_INSERT_LIBRARIES=/usr/lib/pdcrash.dylib, it catches SIGILL, SIGSEGV, SIGBUS, SIGABRT, SIGTRAP and
// SIGFPE and prints the faulting pc and the frame-pointer chain, each frame as image + offset (and the
// nearest exported symbol), so hidden functions can be found offline with the image's symbol table
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <dlfcn.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ucontext.h>
#include <unistd.h>

static void
say(const char *s)
{
	(void)write(2, s, strlen(s));
}

static void
frame(int n, uintptr_t pc)
{
	char line[512];
	Dl_info di;

	if (dladdr((void *)pc, &di) && di.dli_fbase != NULL)
		snprintf(line, sizeof(line), "pdcrash: #%-2d 0x%016lx %s + 0x%lx (%s + 0x%lx)\n", n, (unsigned long)pc,
		    di.dli_fname, (unsigned long)(pc - (uintptr_t)di.dli_fbase),
		    di.dli_sname != NULL ? di.dli_sname : "?",
		    di.dli_saddr != NULL ? (unsigned long)(pc - (uintptr_t)di.dli_saddr) : 0ul);
	else
		snprintf(line, sizeof(line), "pdcrash: #%-2d 0x%016lx ?\n", n, (unsigned long)pc);
	say(line);
}

static void
handler(int sig, siginfo_t *si, void *ctx)
{
	ucontext_t *uc = ctx;
	uintptr_t pc = uc->uc_mcontext->__ss.__pc, lr = uc->uc_mcontext->__ss.__lr;
	uintptr_t fp = uc->uc_mcontext->__ss.__fp;
	char line[160];

	snprintf(line, sizeof(line), "pdcrash: signal %d (%s) at pc 0x%lx, fault address %p, pid %d\n", sig,
	    strsignal(sig), (unsigned long)pc, si->si_addr, getpid());
	say(line);
	// only where the pc is in an image: a jump to 0 (a NULL function pointer) would fault again here,
	// with the signal blocked, and wedge the process instead of reporting it
	{
		Dl_info di;

		if (pc >= 0x1000 && dladdr((void *)pc, &di) && di.dli_fbase != NULL) {
			snprintf(line, sizeof(line), "pdcrash: instruction 0x%08x\n", *(volatile uint32_t *)pc);
			say(line);
		}
	}
	frame(0, pc);
	frame(1, lr);
	// the frame-pointer chain: [fp] the caller's fp, [fp + 8] the return address
	for (int n = 2; n < 64 && fp != 0 && (fp & 7) == 0; n++) {
		uintptr_t next = ((uintptr_t *)fp)[0], ret = ((uintptr_t *)fp)[1];

		if (ret == 0)
			break;
		frame(n, ret);
		if (next <= fp)
			break;
		fp = next;
	}
	signal(sig, SIG_DFL);
	raise(sig);
}

__attribute__((constructor)) static void
install(void)
{
	static const int sigs[] = { SIGILL, SIGSEGV, SIGBUS, SIGABRT, SIGTRAP, SIGFPE };
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = handler;
	// SA_RESETHAND: a fault inside the handler kills the process rather than wedging it
	sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
	for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
		sigaction(sigs[i], &sa, NULL);
}
