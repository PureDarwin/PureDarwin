// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// What the a64x core links against and PDPolyglot does not use yet: one guest CPU
// and no JIT, so no cross-CPU requests and no translated code to invalidate.

#include "a64.h"

#include <stdio.h>
#include <stdlib.h>

struct cpu* cpus[MAXCPU];
int ncpus = 1, smp_on = 0;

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

// called only with a codemap, which the interpreter never sets up
void code_hit(struct cpu* c, u64 pa) {
  (void)c;
  (void)pa;
}

void jit_loop(struct cpu* c, u64 end) {
  (void)c;
  (void)end;
  fprintf(stderr, "pdpolyglot: the a64x JIT is not built in\n");
  abort();
}
