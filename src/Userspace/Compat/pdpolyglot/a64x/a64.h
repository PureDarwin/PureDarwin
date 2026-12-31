/* Copyright (c) 2026 Jonathan McAvin, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
/*
 * a64x - arm64 machine translator for 32-bit ARM hosts.
 * Shared CPU state and interfaces.
 */
#ifndef A64_H
#define A64_H

#include <stdint.h>
#include <stddef.h>
#include <setjmp.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

typedef union {
	u8 b[16];
	u16 h[8];
	u32 s[4];
	u64 d[2];
	float f[4];
	double df[2];
} vreg;

enum { ACC_R = 0, ACC_W = 1, ACC_X = 2 };

#define TLB_SIZE 1024
#define JC_SIZE 16384		/* jump cache entries, 16 bytes each */

struct tlbent {
	u64 tag;		/* va >> 12, or ~0 when empty */
	u8 *host;		/* host page base, NULL for MMIO */
	u32 pad;		/* log2 of the mapping size */
	u64 pa;			/* physical page base */
	u32 flo, fhi;		/* JIT fast-path tag: (u32)va >> 12, va >> 32; ~0 = slow */
};

struct cpu;

/* Machine hooks. */
struct machine {
	/* user mode: map a va page, NULL if unmapped */
	u8 *(*user_page)(struct cpu *, u64 va, int acc);
	/* system mode: RAM lookup and MMIO */
	u8 *(*phys_page)(struct cpu *, u64 pa);
	int (*mmio_read)(struct cpu *, u64 pa, int size, u64 *v);
	int (*mmio_write)(struct cpu *, u64 pa, int size, u64 v);
	void (*svc)(struct cpu *, u32 imm);	/* user mode syscalls */
	int (*irq_pending)(struct cpu *);	/* system mode */
	void (*wfi)(struct cpu *);
	u64 (*counter)(struct cpu *);
	int (*sysreg)(struct cpu *, u32 key, int write, u64 *v);	/* 1 if handled */
	/* user mode, both optional: a guest fault or exception (does not return), and
	 * work noted in c->events, called between instructions */
	void (*fault)(struct cpu *, u32 ec, u32 iss, u64 far);
	void (*event)(struct cpu *);
};

struct cpu {
	u64 sp[2];		/* SP_EL0, SP_EL1: first, so the x86 JIT reaches SP_EL1 and x0-x30 with disp8 */
	u64 x[31];
	u64 pc;
	u32 nzcv;		/* bits 31:28 */
	u32 daif;		/* bits 9:6 */
	int el;
	int spsel;
	int pan;
	vreg v[32];
	u32 fpcr, fpsr;

	/* EL1 system registers */
	u64 sctlr, ttbr0, ttbr1, tcr, mair, amair, vbar, elr, spsr, esr, far, par;
	u64 tpidr0, tpidrro0, tpidr1, contextidr, cpacr, mdscr, cntkctl, actlr;
	u64 cntv_ctl, cntv_cval, cntp_ctl, cntp_cval, csselr, afsr0, afsr1;
	u64 oslar, mdccint;

	u64 excl_addr;
	int excl_valid;

	int user;		/* linux-user mode */
	struct machine *m;
	void *mctx;
	jmp_buf jb;
	u64 icount;
	int halted;
	int tlb_big;		/* TLB holds entries from mappings larger than a granule */
	int gicv3;
	int irq_dirty;		/* device or timer state changed: recheck IRQs */

	u8 *fetch_page;
	u64 fetch_tag;
	int fetch_el;
	u32 cur_insn;
	int trace;
	u64 trace_lo, trace_hi;

	/* JIT */
	int jit;
	int jit_dirty;		/* code page written: flush translations */
	u64 jtmp;		/* store value for slow-path helpers */
	u64 jtmp2;		/* atomics: the old value */
	s32 jit_budget;		/* blocks left before returning to the dispatcher */
	u32 jit_last_exit;	/* chainable exit slot of the last block, or 0 */
	void *jc;		/* jump cache: va -> translated block */
	u32 exit_kind;		/* stats: why the last block returned */
	u8 *codemap;		/* one byte per page: holds translated code */
	u64 codemap_base;
	u64 codemap_pages;
	u64 codemap_mask;	/* nonzero: codemap is indexed by page & mask, a hit only says maybe */
	u64 jit_stats[8];

	struct tlbent tlb[2][3][TLB_SIZE];	/* [el0/el1][acc]; big, keep near the end */

	/* user-half (TTBR0) TLB and jump-cache entries filled since the last
	 * flush, so an address-space switch only clears those */
#define ULOG_MAX 2048
	u16 ulog_tlb[ULOG_MAX], ulog_jc[ULOG_MAX];
	int ulog_ntlb, ulog_njc;	/* > ULOG_MAX: overflowed, scan everything */

	/* SMP: kept after the JIT-addressed fields */
	int cpu_id;
	u64 excl_val, excl_val2;	/* LDXR data, compared again by STXR */
	volatile int power;		/* PSCI: 0 off, 1 on */
	volatile int idle;		/* asleep in WFI: requests are served on wakeup */
	u64 on_pc, on_x0;		/* CPU_ON entry point and context */
	volatile u32 rq_posted, rq_done;
	volatile int rq_lock;
	int nrq;
	struct smp_req { u32 kind, key; u64 v; } rq[32];
	int kick_fd[2];
	volatile int kicked;		/* bare metal: wake from vcpu_sleep */
#define BIG_MAX 256
	u16 big_idx[BIG_MAX];		/* TLB entries from block mappings, for TLBI by VA */
	int nbig;			/* > BIG_MAX: overflowed, scan everything */
	/* code pages written since the last dispatch, for per-page invalidation */
#define DIRTY_MAX 16
	volatile int dirty_lock;
	int ndirty;			/* > DIRTY_MAX: overflowed, flush everything */
	u64 dirty_pg[DIRTY_MAX];

	/* user mode threads, one struct cpu each on one shared code cache (jit_x86_64.c) */
	volatile int events;		/* set by a signal handler: call m->event soon */
	volatile int in_code;		/* running translated code: the cache must stay */
	int jit_locked;			/* holds the translator's lock */
	u64 jit_gen;			/* cache generation the jump cache belongs to */
	void *jcx;			/* its jump cache */
	u32 svc_exit;			/* the block ended at SVC: its immediate + 1 */
	struct cpu *jnext;
};

#define MAXCPU 4
extern struct cpu *cpus[MAXCPU];
extern int ncpus, smp_on;
enum { RQ_TLBI, RQ_DROPW, RQ_FLUSH };
void smp_post(struct cpu *from, u32 kind, u32 key, u64 v, int wait);
void smp_service(struct cpu *c);
void code_hit(struct cpu *c, u64 pa);

static inline void spin_lock(volatile int *l)
{
	while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE))
		while (__atomic_load_n(l, __ATOMIC_RELAXED)) ;
}
static inline void spin_unlock(volatile int *l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }

/* host CPU features (x86: CPUID) */
struct hostcpu { u32 sig; int cx8, cmov, mmx, sse, sse2, sse3, quark, nolock; };
extern struct hostcpu hostcpu;
void hostcpu_init(void);

void cpu_reset(struct cpu *c);
void cpu_run(struct cpu *c, u64 steps);
void tlb_flush(struct cpu *c);
void cpu_take_irq(struct cpu *c);
int cpu_check_irq(struct cpu *c);
void raise_exc(struct cpu *c, u32 ec, u32 iss, u64 far, int to_far);
void undef(struct cpu *c);

/* memory access with fault handling (longjmps on fault) */
u64 mem_rd(struct cpu *c, u64 va, int size, int acc, int unpriv);
void mem_wr(struct cpu *c, u64 va, int size, u64 v, int unpriv);
u8 *mem_host(struct cpu *c, u64 va, int acc, int unpriv);

struct wlog { int on, n; struct { u64 va, v, old; int size; } e[16]; };	/* old: user mode only */
extern struct wlog wlog;
int simd_exec(struct cpu *c, u32 insn);
int simd_more(struct cpu *c, u32 insn);	/* simd_more.c: what simd.c has not */
void interp_one(struct cpu *c, u32 insn);
u32 fetch_insn(struct cpu *c, u64 va);
int jit_available(void);
void jit_init(struct cpu *c);
void jit_loop(struct cpu *c, u64 end);
void jit_note_write(struct cpu *c, u64 pa, u64 len);
/* threads: another CPU on the cache jit_init made, and one that goes away */
void jit_add_cpu(struct cpu *c);
void jit_remove_cpu(struct cpu *c);
void jit_unlock_cpu(struct cpu *c);
/* around fork: no thread is in the translator while the memory is copied */
void jit_fork_lock(struct cpu *c);
void jit_fork_unlock(struct cpu *c, int child);
/* host faults: 1 in translated code. jit_fault_state brings struct cpu up to date from
 * the host registers (in encoding order), jit_leave_pc is where the block can be left */
int jit_in_code(u64 host_pc);
int jit_fault_state(struct cpu *c, u64 host_pc, const u64 *host_regs);
u64 jit_leave_pc(void);
extern u64 jit_blocks_total, jit_inval_total;
int decode_bitmasks(int n, int imms, int immr, int sf, u64 *wmask, u64 *tmask, int logical);
int simd_ldst(struct cpu *c, u32 insn);
void fp_check(struct cpu *c);

static inline u64 sext(u64 v, int bits)
{
	return (u64)((s64)(v << (64 - bits)) >> (64 - bits));
}

#define BITS(v, hi, lo) (((v) >> (lo)) & ((1u << ((hi) - (lo) + 1)) - 1))
#define BIT(v, n) (((v) >> (n)) & 1)

#endif
