// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// What the a64x core and its x86-64 JIT link against from the parts of a64x PDPolyglot
// leaves out: guest threads share memory and the code cache, so no cross-CPU requests, and
// guest addresses are host addresses, so the JIT gets no base or limit.

#include "a64.h"

struct cpu* cpus[MAXCPU];
// atomics and barriers are real ones: guest threads run on host threads
int ncpus = 1, smp_on = 1;

u8* user_gbase;
u64 user_gsize;

void smp_post(struct cpu* from, u32 kind, u32 key, u64 v, int wait) {
  (void)from;
  (void)kind;
  (void)key;
  (void)v;
  (void)wait;
}

void smp_service(struct cpu* c) {
  c->rq_done = c->rq_posted;
}

// A store reached a page that may hold translated code: note the page and leave the
// translated code, the JIT checks the pages and flushes before its next block
void code_hit(struct cpu* c, u64 pa) {
  u64 pg = pa & ~0xfffULL;
  int i = 0;
  while (i < c->ndirty && i < DIRTY_MAX && c->dirty_pg[i] != pg) {
    i++;
  }
  if (i == c->ndirty && i < DIRTY_MAX) {
    c->dirty_pg[c->ndirty++] = pg;
  } else if (i >= DIRTY_MAX) {
    c->ndirty = DIRTY_MAX + 1;
  }
  c->jit_dirty = 1;
  c->jit_budget = 0;
}
