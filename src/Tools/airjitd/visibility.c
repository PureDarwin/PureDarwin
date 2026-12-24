// visibility.c - visibility results: how many samples a pass's draws let through the depth and stencil tests
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "visibility.h"

#include <pthread.h>
#include <stdlib.h>

struct result {
  uint32_t id, off, samples, queries;
  uint64_t sum;
  // dirty: changed since it was written, ended: no more draws, stale: its place belongs to a later result
  uint8_t dirty, ended, stale;
};

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
// in the order they began
static struct result *results;
static unsigned nresults, cap;
static uint32_t last_id;

static __thread uint32_t cur;
static __thread int cur_exact;

static struct result *find(uint32_t id) {
  for (unsigned i = 0; i < nresults; i++) {
    if (results[i].id == id)
      return &results[i];
  }
  return 0;
}

// drops what nothing refers to any more
static void sweep(void) {
  unsigned n = 0;

  for (unsigned i = 0; i < nresults; i++) {
    const struct result *r = &results[i];

    if (r->queries || !r->ended || (r->dirty && !r->stale))
      results[n++] = *r;
  }
  __atomic_store_n(&nresults, n, __ATOMIC_RELAXED);
}

uint32_t pd_vis_begin(uint32_t off, unsigned samples) {
  uint32_t id = 0;

  pthread_mutex_lock(&mu);
  if (nresults == cap) {
    unsigned n = cap ? cap * 2 : 64;
    struct result *m = realloc(results, n * sizeof(*m));

    if (m)
      results = m, cap = n;
  }
  if (nresults < cap) {
    for (unsigned i = 0; i < nresults; i++) {
      if (results[i].off == off)
        results[i].stale = 1;
    }
    if (!(id = ++last_id))
      id = ++last_id;
    results[nresults] = (struct result){ .id = id, .off = off, .samples = samples ? samples : 1, .dirty = 1 };
    __atomic_store_n(&nresults, nresults + 1, __ATOMIC_RELAXED);
  }
  pthread_mutex_unlock(&mu);
  return id;
}

void pd_vis_end(uint32_t id) {
  struct result *r;

  pthread_mutex_lock(&mu);
  if ((r = find(id)))
    r->ended = 1, sweep();
  pthread_mutex_unlock(&mu);
}

void pd_vis_use(uint32_t id, int exact) {
  cur = id, cur_exact = exact;
}

uint32_t pd_vis_current(int *exact) {
  if (exact)
    *exact = cur_exact;
  return cur;
}

void pd_vis_queued(uint32_t id) {
  struct result *r;

  pthread_mutex_lock(&mu);
  if ((r = find(id)))
    r->queries++;
  pthread_mutex_unlock(&mu);
}

static void add(uint32_t id, uint64_t samples, unsigned queries) {
  struct result *r;

  pthread_mutex_lock(&mu);
  if ((r = find(id))) {
    r->queries -= queries, r->sum += samples * r->samples, r->dirty = 1;
    if (r->stale)
      sweep();
  }
  pthread_mutex_unlock(&mu);
}

void pd_vis_done(uint32_t id, uint64_t samples) {
  add(id, samples, 1);
}

void pd_vis_add(uint32_t id, uint64_t samples) {
  add(id, samples, 0);
}

int pd_vis_pending(uint32_t off, uint32_t len) {
  int hit = 0;

  if (!__atomic_load_n(&nresults, __ATOMIC_RELAXED))
    return 0;
  pthread_mutex_lock(&mu);
  for (unsigned i = 0; i < nresults && !hit; i++) {
    const struct result *r = &results[i];

    hit = !r->stale && (r->dirty || r->queries) && (uint64_t)r->off + 8 > off && r->off < (uint64_t)off + len;
  }
  pthread_mutex_unlock(&mu);
  return hit;
}

int pd_vis_take(uint32_t *off, uint64_t *samples) {
  int got = 0;

  pthread_mutex_lock(&mu);
  for (unsigned i = 0; i < nresults && !got; i++) {
    struct result *r = &results[i];

    if (r->stale || !r->dirty || r->queries)
      continue;
    *off = r->off, *samples = r->sum;
    r->dirty = 0, got = 1;
  }
  if (!got)
    sweep();
  pthread_mutex_unlock(&mu);
  return got;
}
