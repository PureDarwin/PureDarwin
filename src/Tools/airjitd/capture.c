// capture.c - writes a program's draws and kernels as replay files (vkreplay)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PD_METAL_CAPTURE=DIR: once DIR/go exists, the first job of each pair of stages goes to DIR/job-N.bin. Removing
// DIR/go stops it, making it again starts over
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "capture.h"

#define CAPTURE_MAGIC 0x31434a41u
#define CAPTURE_FILES 600
#define CAPTURE_BYTES (6ull << 30)

struct cap_header {
  uint32_t magic, kind, serial, reqBytes;
};

struct cap_region {
  uint32_t off, len, after, pad;
};

static const char *dir;
static int state = -1, armed;
static unsigned polls, serial, nseen;
static uint64_t written, seen[CAPTURE_FILES];
static FILE *f;

static uint64_t mix(uint64_t h, uint32_t v) {
  return (h ^ v) * 0x100000001b3ull;
}

// true for a job that has to be written, its file is open then
static int start(uint32_t kind, uint64_t key, const void *req, uint32_t bytes) {
  struct cap_header h = { CAPTURE_MAGIC, kind, 0, bytes };
  char path[1024];

  if (state < 0)
    dir = issetugid() ? NULL : getenv("PD_METAL_CAPTURE"), state = dir && *dir;
  if (!state)
    return 0;
  if (!(polls++ & 63)) {
    int go;

    snprintf(path, sizeof(path), "%s/go", dir);
    go = !access(path, F_OK);
    if (go && !armed)
      nseen = 0, written = 0;
    armed = go;
  }
  if (!armed || nseen == CAPTURE_FILES || written > CAPTURE_BYTES)
    return 0;
  for (unsigned i = 0; i < nseen; i++) {
    if (seen[i] == key)
      return 0;
  }
  seen[nseen++] = key;
  // a job that faulted left its file open
  if (f)
    fclose(f);
  h.serial = ++serial;
  snprintf(path, sizeof(path), "%s/job-%04u.bin", dir, serial);
  if (!(f = fopen(path, "wb")))
    return 0;
  fwrite(&h, sizeof(h), 1, f);
  fwrite(req, 1, bytes, f);
  return 1;
}

static void region(uint8_t *base, uint32_t size, uint32_t off, uint64_t len, uint32_t after) {
  struct cap_region r = { off, (uint32_t)len, after, 0 };

  if (!len || off >= size || len > size - off)
    return;
  fwrite(&r, sizeof(r), 1, f);
  fwrite(base + off, 1, len, f);
  written += len;
}

static void buffers(uint8_t *base, uint32_t size, const struct PDDrawBuffer *b, unsigned n, uint32_t after) {
  for (unsigned k = 0; k < n; k++)
    region(base, size, b[k].off, b[k].size, after);
}

static void textures(uint8_t *base, uint32_t size, const struct PDDrawTex *t, const struct PDTexLayout *l, unsigned n, uint32_t after) {
  for (unsigned k = 0; k < n; k++) {
    if (t[k].w)
      region(base, size, t[k].off, pd_tex_span(&t[k], l ? &l[k] : 0), after);
  }
}

static void targets(const struct PDDrawRequest *r, uint8_t *base, uint32_t size, uint32_t after) {
  const struct PDDrawExt *x = pd_draw_ext(r);

  region(base, size, r->targetOff, (uint64_t)r->tbpr * r->th, after);
  textures(base, size, &r->rt[1], 0, 3, after);
  if (x)
    textures(base, size, &x->depth, 0, 1, after);
}

int pd_capture_draw(const struct PDDrawRequest *r) {
  uint64_t key = mix(mix(mix(0xcbf29ce484222325ull, r->vfn), r->ffn), r->tfmt);

  return start(PD_JOB_DRAW, key, r, sizeof(*r));
}

int pd_capture_compute(const struct PDComputeRequest *r) {
  return start(PD_JOB_COMPUTE, mix(1, r->fn), r, sizeof(*r));
}

void pd_capture_draw_bytes(const struct PDDrawRequest *r, uint8_t *base, uint32_t size, int after) {
  const struct PDDrawExt *x = pd_draw_ext(r);

  if (!f)
    return;
  if (!after) {
    region(base, size, r->vmOff, r->vmSize, 0);
    region(base, size, r->fmOff, r->fmSize, 0);
    buffers(base, size, r->vbuf, PD_DRAW_BUFS, 0);
    buffers(base, size, r->fbuf, PD_DRAW_BUFS, 0);
    if (pd_draw_high_buffers(x, 1)) {
      buffers(base, size, x->vbufHigh, PD_DRAW_HIGH_BUFS, 0);
      buffers(base, size, x->fbufHigh, PD_DRAW_HIGH_BUFS, 0);
    }
    if (r->indexed)
      region(base, size, r->indexOff, (uint64_t)r->count * (x && r->indexBytes == 4 ? 4 : 2), 0);
    textures(base, size, r->ftex, x ? x->ftexLayout : 0, PD_DRAW_TEXS, 0);
    if (x)
      textures(base, size, x->vtex, x->vtexLayout, PD_DRAW_TEXS, 0);
  }
  targets(r, base, size, (uint32_t)after);
  if (after)
    fclose(f), f = 0;
}

void pd_capture_compute_bytes(const struct PDComputeRequest *r, uint8_t *base, uint32_t size, int after) {
  const struct PDComputeExt *x = pd_compute_ext(&r->ext);

  if (!f)
    return;
  if (!after)
    region(base, size, r->mOff, r->mSize, 0);
  buffers(base, size, r->buf, PD_CS_BUFS, (uint32_t)after);
  textures(base, size, r->tex, x ? x->texLayout : 0, PD_DRAW_TEXS, (uint32_t)after);
  if (after)
    fclose(f), f = 0;
}
