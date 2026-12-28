// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Vector registers must survive everything the kernel does to a thread, and never show another thread's contents.
// avx512test [seconds per part] [threads] [parts, such as 147]. Without AVX-512 the same parts run with ymm registers only.
#include <errno.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct {
	uint64_t zmm[32][8];
	uint64_t k[8];
	uint32_t mxcsr, pad[15];
} State;

// offsets are in hold.S
typedef struct {
	const State *in;
	State *out;
	_Atomic uint32_t *flag;         // stay until it is set
	uint64_t spins;
	uint64_t nr, a1, a2, a3;        // a system call with the registers live
	char *touch;                    // pages to fault in
	uint64_t pages;
	uint64_t ret, ret2, failed;
	_Atomic uint32_t *ready;
} Hold;
_Static_assert(offsetof(State, k) == 2048 && offsetof(State, mxcsr) == 2112 && offsetof(Hold, ready) == 104, "hold.S");

void hold512(Hold *h);
void hold256(Hold *h);
void store512(State *s);
void load512(const State *s);

#define UNIX(n) (0x2000000ULL + (n))
#define SYS_fork_raw UNIX(2)
#define SYS_getppid_raw UNIX(39)
#define SYS_pthread_kill_raw UNIX(328)
#define SWTCH_PRI 0x100003bULL           // mach trap 59, gives the processor away

static int have512, threads = 16, seconds = 10;
static _Atomic uint64_t failures, checks, seeds = 1, handled;
static _Atomic int stop;
extern char **environ;

static double
now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

// every word names its owner, so a wrong one tells whose registers leaked
static uint64_t
word(uint64_t seed, int reg, int lane)
{
	return (seed << 24) | 0xa50000ULL | (uint64_t)(reg << 8) | (uint64_t)lane;
}

static void
fill(State *s, uint64_t seed)
{
	memset(s, 0, sizeof(*s));
	for (int r = 0; r < 32; r++)
		for (int l = 0; l < 8; l++)
			s->zmm[r][l] = word(seed, r, l);
	for (int r = 0; r < 8; r++)
		s->k[r] = word(seed, 0x40 + r, 0);
	// rounding, flush to zero and denormals are zero, every exception stays masked
	s->mxcsr = 0x1f80 | (uint32_t)(seed & 3) << 13 | (uint32_t)(seed >> 2 & 1) << 15 | (uint32_t)(seed >> 3 & 1) << 6;
}

static void
wrong(const char *what, const char *reg, int n, int lane, uint64_t got, uint64_t want)
{
	if (atomic_fetch_add(&failures, 1) < 40)
		printf("FAIL %s: %s%d[%d] is %016llx, not %016llx\n", what, reg, n, lane, (unsigned long long)got,
		    (unsigned long long)want);
}

static void
check(const char *what, const State *got, const State *want, int wide)
{
	atomic_fetch_add(&checks, 1);
	for (int r = 0; r < (wide ? 32 : 16); r++)
		for (int l = 0; l < (wide ? 8 : 4); l++)
			if (got->zmm[r][l] != want->zmm[r][l])
				wrong(what, "zmm", r, l, got->zmm[r][l], want->zmm[r][l]);
	for (int r = 0; wide && r < 8; r++)
		if (got->k[r] != want->k[r])
			wrong(what, "k", r, 0, got->k[r], want->k[r]);
	if ((got->mxcsr & ~0x3fU) != (want->mxcsr & ~0x3fU))
		wrong(what, "mxcsr", 0, 0, got->mxcsr, want->mxcsr);
}

// state no C code of a new thread or handler touches, so it has to be the initial one
static void
check_clean(const char *what, const State *got)
{
	atomic_fetch_add(&checks, 1);
	for (int r = 0; r < 32; r++)
		for (int l = r < 16 ? 4 : 0; l < 8; l++)
			if (got->zmm[r][l] != 0)
				wrong(what, "zmm", r, l, got->zmm[r][l], 0);
	for (int r = 0; r < 8; r++)
		if (got->k[r] != 0)
			wrong(what, "k", r, 0, got->k[r], 0);
}

static void
hold(const char *what, Hold *h, int wide)
{
	State in, out;

	fill(&in, atomic_fetch_add(&seeds, 1));
	memset(&out, 0, sizeof(out));
	h->in = &in, h->out = &out;
	(wide ? hold512 : hold256)(h);
	check(what, &out, &in, wide);
}

static void
part(const char *name, uint64_t before, double start)
{
	printf("%-34s %10llu checks %6.1f s, %llu failures so far\n", name,
	    (unsigned long long)(atomic_load(&checks) - before), now() - start, (unsigned long long)atomic_load(&failures));
	fflush(stdout);
}

static void
run_threads(const char *name, void *(*body)(void *), int count)
{
	pthread_t t[256];
	uint64_t before = atomic_load(&checks);
	double start = now();

	atomic_store(&stop, 0);
	for (int i = 0; i < count; i++)
		if (pthread_create(&t[i], NULL, body, (void *)(intptr_t)i))
			abort();
	while (now() - start < seconds)
		usleep(20000);
	atomic_store(&stop, 1);
	for (int i = 0; i < count; i++)
		pthread_join(t[i], NULL);
	part(name, before, start);
}

// 1: preemption, giving the processor away, page faults. Every other thread stays with ymm
static void *
switching(void *arg)
{
	int id = (int)(intptr_t)arg, wide = have512 && !(id & 1);
	size_t length = 64 * 4096;

	for (int i = 0; !atomic_load(&stop); i++) {
		Hold h = { .spins = (uint64_t)(i % 7) * 300 };
		if (i % 5 == 1) h.nr = SWTCH_PRI;
		if (i % 5 == 2) h.nr = SYS_getppid_raw;
		if (i % 5 == 3) {
			h.touch = mmap(NULL, length, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
			if (h.touch == MAP_FAILED) abort();
			h.pages = 64;
		}
		if (i % 500 == 4) h.spins = 200000;
		hold(wide ? "switch zmm" : "switch ymm", &h, wide);
		if (h.pages) munmap(h.touch, length);
	}
	if (have512 && !wide) {
		// ymm threads have to be plain AVX threads still, or the mixed case was not tested
		x86_avx512_state64_t s;
		mach_msg_type_number_t n = x86_AVX512_STATE64_COUNT;
		if (thread_get_state(mach_thread_self(), x86_AVX512_STATE64, (thread_state_t)&s, &n) == KERN_SUCCESS)
			printf("note: a ymm thread was promoted by a library\n");
	}
	return NULL;
}

// 2: signals sent by the thread itself with the registers live, nested up to 3 deep
// written before the first signal, its first use allocates memory and a handler may interrupt that
static __thread volatile int depth;

static void
handler(int sig, siginfo_t *info, void *context)
{
	State s;
	int saved = errno;

	(void)info, (void)context;
	if (have512) {
		store512(&s);
		check_clean("handler entry", &s);
	}
	atomic_fetch_add(&handled, 1);
	if (depth < 2) {
		depth++;
		Hold h = { .spins = 50, .nr = SYS_pthread_kill_raw, .a1 = pthread_mach_thread_np(pthread_self()),
			.a2 = (uint64_t)(sig == SIGUSR1 ? SIGUSR2 : SIGUSR1) };
		hold("nested handler", &h, have512);
		depth--;
	} else {
		fill(&s, 0xdeadbeef);
		if (have512) load512(&s);
	}
	errno = saved;
}

static void
own_altstack(void)
{
	// the frame ends right below a page that cannot be read
	size_t size = 256 * 1024;
	char *p = mmap(NULL, size + 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	stack_t st = { .ss_sp = p, .ss_size = size };

	if (p == MAP_FAILED || mprotect(p + size, 4096, PROT_NONE) || sigaltstack(&st, NULL)) abort();
}

static void *
signals_self(void *arg)
{
	int id = (int)(intptr_t)arg, wide = have512 && !(id & 1);

	depth = 0;
	if (id & 2) own_altstack();
	while (!atomic_load(&stop)) {
		Hold h = { .spins = 100, .nr = SYS_pthread_kill_raw, .a1 = pthread_mach_thread_np(pthread_self()), .a2 = SIGUSR1 };
		hold("signal", &h, wide);
		if (h.failed) wrong("pthread_kill", "errno", 0, 0, h.ret, 0);
	}
	return NULL;
}

// 3: signals from outside, at any instruction
static void *
signals_storm(void *arg)
{
	static pthread_t target[256];
	static _Atomic int ready[256];
	int id = (int)(intptr_t)arg;

	if (id >= threads) {
		for (int i = id; !atomic_load(&stop); i++)
			if (atomic_load(&ready[i % threads]))
				pthread_kill(target[i % threads], i & 1 ? SIGUSR1 : SIGUSR2);
		atomic_fetch_add(&ready[255], 1);
		return NULL;
	}
	depth = 0;
	if (id & 2) own_altstack();
	target[id] = pthread_self();
	atomic_store(&ready[id], 1);
	while (!atomic_load(&stop)) {
		Hold h = { .spins = 3000 };
		hold("signal storm", &h, have512 && !(id & 1));
	}
	// the senders are done before a target may go away
	while (atomic_load(&ready[255]) < 2) usleep(1000);
	return NULL;
}

// 4: a thread whose first AVX-512 instruction is in a handler on an alternate stack
static void
first_use_handler(int sig)
{
	State s;

	(void)sig;
	fill(&s, 0xbad5eed);
	load512(&s);
	atomic_fetch_add(&handled, 1);
}

static void *
first_use_in_handler(void *arg)
{
	State in, out, after;
	(void)arg;
	own_altstack();
	Hold h = { .in = &in, .out = &out, .nr = SYS_pthread_kill_raw, .a1 = pthread_mach_thread_np(pthread_self()), .a2 = SIGWINCH };

	fill(&in, atomic_fetch_add(&seeds, 1));
	memset(&out, 0, sizeof(out));
	hold256(&h);
	store512(&after);
	check("first use in a handler", &out, &in, 0);
	check_clean("after a handler with first use", &after);
	// Darwin wants a size here too
	stack_t st = { .ss_flags = SS_DISABLE, .ss_size = SIGSTKSZ }, old;
	if (sigaltstack(&st, &old) || munmap(old.ss_sp, old.ss_size + 4096)) abort();
	return NULL;
}

// 5: a new thread starts clean, its save area had another owner before
static void *
new_thread(void *arg)
{
	State s;

	(void)arg;
	store512(&s);
	check_clean("new thread", &s);
	Hold h = { .spins = 50, .nr = SWTCH_PRI };
	hold("new thread", &h, 1);
	fill(&s, atomic_fetch_add(&seeds, 1));
	load512(&s);
	return NULL;
}

static void
short_threads(const char *name, void *(*body)(void *))
{
	uint64_t before = atomic_load(&checks);
	double start = now();

	while (now() - start < seconds) {
		pthread_t t[32];
		for (int i = 0; i < 32; i++)
			if (pthread_create(&t[i], NULL, body, NULL)) abort();
		for (int i = 0; i < 32; i++)
			pthread_join(t[i], NULL);
	}
	part(name, before, start);
}

// 6: both sides of a fork have the registers, and a program started from it has none of them
static void
forks(const char *self)
{
	uint64_t before = atomic_load(&checks), n = 0;
	double start = now();

	for (; now() - start < seconds; n++) {
		uint64_t failed = atomic_load(&failures);
		Hold h = { .spins = 10, .nr = SYS_fork_raw };
		hold("fork", &h, have512);
		if (h.failed) { wrong("fork", "errno", 0, 0, h.ret, 0); break; }
		if (h.ret2 == 1) {
			// the child of a raw fork, only system calls from here on
			State s;
			if (atomic_load(&failures) != failed) _exit(3);
			if (n % 8 || !have512) _exit(0);
			fill(&s, 0xeec);
			load512(&s);
			execl(self, self, "--clean", (char *)NULL);
			_exit(4);
		}
		int status = -1;
		if (waitpid((pid_t)h.ret, &status, 0) < 0 || status != 0)
			wrong("fork child", "status", 0, 0, (uint64_t)(unsigned)status, 0);
	}
	part("fork and exec", before, start);
}

// 7: reading and writing the registers of another thread
struct target {
	_Atomic uint32_t ready, go;
	State in, out;
	int wide;
};

static void *
state_target(void *arg)
{
	struct target *t = arg;
	Hold h = { .in = &t->in, .out = &t->out, .flag = &t->go, .ready = &t->ready };

	(t->wide ? hold512 : hold256)(&h);
	return NULL;
}

static void
to_flavor(x86_avx512_state64_t *f, const State *s)
{
	for (int r = 0; r < 16; r++) {
		memcpy((char *)&f->__fpu_xmm0 + r * 16, &s->zmm[r][0], 16);
		memcpy((char *)&f->__fpu_ymmh0 + r * 16, &s->zmm[r][2], 16);
		memcpy((char *)&f->__fpu_zmmh0 + r * 32, &s->zmm[r][4], 32);
		memcpy((char *)&f->__fpu_zmm16 + r * 64, &s->zmm[r + 16][0], 64);
	}
	memcpy(&f->__fpu_k0, s->k, 64);
	f->__fpu_mxcsr = s->mxcsr;
}

static void
from_flavor(State *s, const x86_avx512_state64_t *f)
{
	memset(s, 0, sizeof(*s));
	for (int r = 0; r < 16; r++) {
		memcpy(&s->zmm[r][0], (const char *)&f->__fpu_xmm0 + r * 16, 16);
		memcpy(&s->zmm[r][2], (const char *)&f->__fpu_ymmh0 + r * 16, 16);
		memcpy(&s->zmm[r][4], (const char *)&f->__fpu_zmmh0 + r * 32, 32);
		memcpy(&s->zmm[r + 16][0], (const char *)&f->__fpu_zmm16 + r * 64, 64);
	}
	memcpy(s->k, &f->__fpu_k0, 64);
	s->mxcsr = f->__fpu_mxcsr;
}

static void
expect_kr(const char *what, kern_return_t got, kern_return_t want)
{
	if (got != want) wrong(what, "kr", 0, 0, (uint64_t)got, (uint64_t)want);
}

static void
thread_states(void)
{
	uint64_t before = atomic_load(&checks);
	double start = now();

	for (int i = 0; now() - start < seconds; i++) {
		struct target *t = calloc(1, sizeof(*t));
		State want, seen;
		x86_avx512_state64_t f;
		mach_msg_type_number_t n = x86_AVX512_STATE64_COUNT, a = x86_AVX_STATE64_COUNT, x = x86_FLOAT_STATE64_COUNT;
		pthread_t p;

		t->wide = have512 && i % 4 != 3;
		fill(&t->in, atomic_fetch_add(&seeds, 1));
		fill(&want, atomic_fetch_add(&seeds, 1));
		if (pthread_create(&p, NULL, state_target, t)) abort();
		while (!atomic_load(&t->ready)) sched_yield();
		thread_t port = pthread_mach_thread_np(p);
		expect_kr("suspend", thread_suspend(port), 0);
		memset(&f, 0x55, sizeof(f));
		if (!t->wide) {
			// the kernel gives and takes AVX-512 state only for a thread that has it, and leaves this one alone
			if (have512) {
				expect_kr("get avx512 of an avx thread", thread_get_state(port, x86_AVX512_STATE64, (thread_state_t)&f, &n), KERN_FAILURE);
				to_flavor(&f, &want);
				f.__fpu_fcw = *(__typeof__(f.__fpu_fcw) *)&(uint16_t){ 0x37f };
				expect_kr("set avx512 of an avx thread", thread_set_state(port, x86_AVX512_STATE64, (thread_state_t)&f, x86_AVX512_STATE64_COUNT), KERN_FAILURE);
			}
			expect_kr("get avx", thread_get_state(port, x86_AVX_STATE64, (thread_state_t)&f, &a), 0);
			from_flavor(&seen, &f);
			check("get avx of an avx thread", &seen, &t->in, 0);
			to_flavor(&f, &want);
			expect_kr("set avx", thread_set_state(port, x86_AVX_STATE64, (thread_state_t)&f, x86_AVX_STATE64_COUNT), 0);
		} else {
			expect_kr("get avx512", thread_get_state(port, x86_AVX512_STATE64, (thread_state_t)&f, &n), 0);
			from_flavor(&seen, &f);
			check("get avx512", &seen, &t->in, 1);
			to_flavor(&f, &want);
			if (i % 4 == 0) {
				expect_kr("set avx512", thread_set_state(port, x86_AVX512_STATE64, (thread_state_t)&f, x86_AVX512_STATE64_COUNT), 0);
			} else if (i % 4 == 1) {
				// the lower flavors leave the rest as it was
				expect_kr("set avx", thread_set_state(port, x86_AVX_STATE64, (thread_state_t)&f, x86_AVX_STATE64_COUNT), 0);
				for (int r = 0; r < 32; r++)
					for (int l = r < 16 ? 4 : 0; l < 8; l++)
						want.zmm[r][l] = t->in.zmm[r][l];
				memcpy(want.k, t->in.k, sizeof(want.k));
			} else {
				expect_kr("set float", thread_set_state(port, x86_FLOAT_STATE64, (thread_state_t)&f, x), 0);
				for (int r = 0; r < 32; r++)
					for (int l = r < 16 ? 2 : 0; l < 8; l++)
						want.zmm[r][l] = t->in.zmm[r][l];
				memcpy(want.k, t->in.k, sizeof(want.k));
			}
		}
		expect_kr("resume", thread_resume(port), 0);
		if (i & 8) usleep(100);
		atomic_store(&t->go, 1);
		pthread_join(p, NULL);
		check("set state", &t->out, &want, t->wide);
		free(t);
	}
	part("thread_get_state, thread_set_state", before, start);
}

static int
sysctl_int(const char *name)
{
	int v = 0;
	size_t n = sizeof(v);
	return sysctlbyname(name, &v, &n, NULL, 0) ? -1 : v;
}

// 8: what the system announces has to be what an instruction does
static void
announced(void)
{
	pid_t pid = fork();
	int status;

	if (pid == 0) {
		State s;
		signal(SIGILL, SIG_DFL);
		store512(&s);
		_exit(0);
	}
	waitpid(pid, &status, 0);
	int works = WIFEXITED(status) && WEXITSTATUS(status) == 0;
	printf("hw.optional: avx2_0 %d avx512f %d cd %d dq %d bw %d vl %d ifma %d vbmi %d, instruction %s\n",
	    sysctl_int("hw.optional.avx2_0"), sysctl_int("hw.optional.avx512f"), sysctl_int("hw.optional.avx512cd"),
	    sysctl_int("hw.optional.avx512dq"), sysctl_int("hw.optional.avx512bw"), sysctl_int("hw.optional.avx512vl"),
	    sysctl_int("hw.optional.avx512ifma"), sysctl_int("hw.optional.avx512vbmi"), works ? "works" : "is refused");
	if (works != have512) wrong("announced", "avx512f", 0, 0, (uint64_t)have512, (uint64_t)works);
}

int
main(int argc, char **argv)
{
	// without SA_NODEFER the third level would wait for the first to end, and then start it again
	struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER };
	int cpus = sysctl_int("hw.ncpu");

	have512 = sysctl_int("hw.optional.avx512f") == 1 && sysctl_int("hw.optional.avx512bw") == 1;
	if (argc > 1 && !strcmp(argv[1], "--clean")) {
		State s;
		store512(&s);
		check_clean("new program", &s);
		return atomic_load(&failures) != 0;
	}
	const char *parts = argc > 3 ? argv[3] : "1234567";
	if (argc > 1) seconds = atoi(argv[1]);
	threads = argc > 2 ? atoi(argv[2]) : cpus * 4;
	if (threads < 4 || threads > 200 || seconds < 1) return 2;
	printf("%d processors, %d threads, %d s each part, %s\n", cpus, threads, seconds, have512 ? "AVX-512" : "AVX only");
	announced();

	sigaction(SIGUSR1, &sa, NULL), sigaction(SIGUSR2, &sa, NULL);
	if (strchr(parts, '1')) run_threads("switches, faults, mixed threads", switching, threads);
	if (strchr(parts, '2')) run_threads("signals, nested, alternate stack", signals_self, threads);
	if (strchr(parts, '3')) run_threads("signals from other threads", signals_storm, threads + 2);
	if (have512) {
		struct sigaction first = { .sa_handler = first_use_handler, .sa_flags = SA_ONSTACK };
		sigaction(SIGWINCH, &first, NULL);
		if (strchr(parts, '4')) short_threads("first use in a handler", first_use_in_handler);
		if (strchr(parts, '5')) short_threads("short threads, area reuse", new_thread);
	}
	if (strchr(parts, '6')) forks(argv[0]);
	if (strchr(parts, '7')) thread_states();
	printf("%s: %llu checks, %llu handlers, %llu failures\n", atomic_load(&failures) ? "FAILED" : "PASSED",
	    (unsigned long long)atomic_load(&checks), (unsigned long long)atomic_load(&handled),
	    (unsigned long long)atomic_load(&failures));
	return atomic_load(&failures) != 0;
}
