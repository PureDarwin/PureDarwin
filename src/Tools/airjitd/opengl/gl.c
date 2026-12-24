// gl.c - the OpenGL executor
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE 1

#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include <pthread.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gl.h"
#include "glsl.h"
#include "../pagemod.h"
#include "../texture.h"
#include "../blend.h"
#include "../airjitd.h"
#include "../select.h"

// Resolve Mesa through private handles so eager dyld binding and ANGLE work independently.
#define PD_MESA_EGL_FUNCTIONS(X) \
  X(eglBindAPI) \
  X(eglChooseConfig) \
  X(eglCreateContext) \
  X(eglCreatePbufferSurface) \
  X(eglGetDisplay) \
  X(eglGetPlatformDisplay) \
  X(eglInitialize) \
  X(eglMakeCurrent)

#define PD_MESA_GL_FUNCTIONS(X) \
  X(glActiveTexture) \
  X(glAttachShader) \
  X(glBindAttribLocation) \
  X(glBindBuffer) \
  X(glBindBufferBase) \
  X(glBindFragDataLocation) \
  X(glBindFramebuffer) \
  X(glBindSampler) \
  X(glBindTexture) \
  X(glBindVertexArray) \
  X(glBlendColor) \
  X(glBlendEquationSeparate) \
  X(glBlendFuncSeparate) \
  X(glBufferData) \
  X(glBufferSubData) \
  X(glCheckFramebufferStatus) \
  X(glClearBufferfv) \
  X(glColorMask) \
  X(glCompileShader) \
  X(glCreateProgram) \
  X(glCreateShader) \
  X(glCullFace) \
  X(glDeleteBuffers) \
  X(glDeleteFramebuffers) \
  X(glDeleteProgram) \
  X(glDeleteSamplers) \
  X(glDeleteShader) \
  X(glDeleteTextures) \
  X(glDeleteVertexArrays) \
  X(glDepthFunc) \
  X(glDepthMask) \
  X(glDepthRange) \
  X(glDetachShader) \
  X(glDisable) \
  X(glDispatchCompute) \
  X(glDrawArraysInstanced) \
  X(glDrawElementsInstancedBaseVertex) \
  X(glEnable) \
  X(glEnableVertexAttribArray) \
  X(glFinish) \
  X(glFramebufferTexture2D) \
  X(glFrontFace) \
  X(glGenBuffers) \
  X(glGenFramebuffers) \
  X(glGenSamplers) \
  X(glGenTextures) \
  X(glGenVertexArrays) \
  X(glGetBufferSubData) \
  X(glGetError) \
  X(glGetInteger64v) \
  X(glGetIntegeri_v) \
  X(glGetIntegerv) \
  X(glGetProgramInfoLog) \
  X(glGetProgramResourceIndex) \
  X(glGetProgramiv) \
  X(glGetShaderInfoLog) \
  X(glGetShaderiv) \
  X(glGetString) \
  X(glGetUniformBlockIndex) \
  X(glGetUniformLocation) \
  X(glLinkProgram) \
  X(glMapBufferRange) \
  X(glMemoryBarrier) \
  X(glPixelStorei) \
  X(glPolygonMode) \
  X(glPolygonOffset) \
  X(glProvokingVertex) \
  X(glReadPixels) \
  X(glSamplerParameteri) \
  X(glScissor) \
  X(glShaderSource) \
  X(glShaderStorageBlockBinding) \
  X(glStencilFuncSeparate) \
  X(glStencilMaskSeparate) \
  X(glStencilOpSeparate) \
  X(glTexImage2D) \
  X(glTexImage3D) \
  X(glTexParameteri) \
  X(glUniform1i) \
  X(glUniform1ui) \
  X(glUniformBlockBinding) \
  X(glUnmapBuffer) \
  X(glUseProgram) \
  X(glVertexAttribDivisor) \
  X(glVertexAttribIPointer) \
  X(glVertexAttribPointer) \
  X(glViewport)

static struct {
#define PD_MESA_DECLARE(name) __typeof__(&name) name;
  PD_MESA_EGL_FUNCTIONS(PD_MESA_DECLARE)
  PD_MESA_GL_FUNCTIONS(PD_MESA_DECLARE)
#undef PD_MESA_DECLARE
} mesa;

static int load_mesa(void) {
  void *egl = dlopen("/usr/lib/libEGL.1.dylib", RTLD_NOW | RTLD_LOCAL);
  void *gl = dlopen("/usr/lib/libGL.1.dylib", RTLD_NOW | RTLD_LOCAL);

  if (!egl || !gl)
    goto failed;

#define PD_MESA_LOOKUP(handle, name) \
  mesa.name = (__typeof__(mesa.name))dlsym(handle, #name); \
  if (!mesa.name) goto failed;
#define PD_MESA_EGL_LOOKUP(name) PD_MESA_LOOKUP(egl, name)
  __typeof__(&eglGetProcAddress) get_proc = dlsym(egl, "eglGetProcAddress");
#define PD_MESA_GL_LOOKUP(name) \
  mesa.name = (__typeof__(mesa.name))dlsym(gl, #name); \
  if (!mesa.name && get_proc) mesa.name = (__typeof__(mesa.name))get_proc(#name); \
  if (!mesa.name) goto failed;
  PD_MESA_EGL_FUNCTIONS(PD_MESA_EGL_LOOKUP)
  PD_MESA_GL_FUNCTIONS(PD_MESA_GL_LOOKUP)
#undef PD_MESA_GL_LOOKUP
#undef PD_MESA_EGL_LOOKUP
#undef PD_MESA_LOOKUP
  return 1;

failed:
  if (gl)
    dlclose(gl);
  if (egl)
    dlclose(egl);
  return 0;
}

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static EGLDisplay display = EGL_NO_DISPLAY;
static EGLContext context = EGL_NO_CONTEXT;
static EGLSurface surface = EGL_NO_SURFACE;
static int state, hardware, compute_supported, software_allowed;
static GLint max_block, max_bindings, max_texture, max_units;
// GL 4.3: Metal buffers are shader storage blocks at a byte offset (push word), in buffers kept across draws
static int storage_mode;
static GLint64 max_storage_size;
static GLint max_storage_bindings;
static char reason[512], renderer[256];

static GLuint last_fbo, last_texture;
static uint32_t last_target, last_w, last_h, last_pitch, last_format;
static uint8_t *last_base;
static int resident_mode, gpu_newer, cpu_newer;
static GLuint present_pbo[2];
static size_t present_pbo_size[2];
static int present_pending_pbo = -1, present_next_pbo;
static void *present_pending_pixels;
static uint32_t present_pending_pitch, present_pending_w, present_pending_h;
static int present_pending_565;

struct gl_format {
  GLenum internal, format, type;
};

static struct gl_format color_format(unsigned f) {
  switch (f) {
  case PD_FMT_BGRA8:
    return (struct gl_format){ GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE };
  case PD_FMT_RGBA8:
    return (struct gl_format){ GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE };
  case PD_FMT_BGRA8_SRGB:
    return (struct gl_format){ GL_SRGB8_ALPHA8, GL_BGRA, GL_UNSIGNED_BYTE };
  case PD_FMT_RGBA8_SRGB:
    return (struct gl_format){ GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE };
  case PD_FMT_RGBA16F:
    return (struct gl_format){ GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT };
  case PD_FMT_R16F:
    return (struct gl_format){ GL_R16F, GL_RED, GL_HALF_FLOAT };
  case PD_FMT_RG16F:
    return (struct gl_format){ GL_RG16F, GL_RG, GL_HALF_FLOAT };
  case PD_FMT_R32F:
    return (struct gl_format){ GL_R32F, GL_RED, GL_FLOAT };
  case PD_FMT_RG32F:
    return (struct gl_format){ GL_RG32F, GL_RG, GL_FLOAT };
  case PD_FMT_RGBA32F:
    return (struct gl_format){ GL_RGBA32F, GL_RGBA, GL_FLOAT };
  case PD_FMT_R8:
    return (struct gl_format){ GL_R8, GL_RED, GL_UNSIGNED_BYTE };
  case PD_FMT_RG8:
    return (struct gl_format){ GL_RG8, GL_RG, GL_UNSIGNED_BYTE };
  case PD_FMT_R16:
    return (struct gl_format){ GL_R16, GL_RED, GL_UNSIGNED_SHORT };
  case PD_FMT_RG16:
    return (struct gl_format){ GL_RG16, GL_RG, GL_UNSIGNED_SHORT };
  case PD_FMT_RGBA16:
    return (struct gl_format){ GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT };
  case PD_FMT_R16UI:
    return (struct gl_format){ GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT };
  case PD_FMT_RG16UI:
    return (struct gl_format){ GL_RG16UI, GL_RG_INTEGER, GL_UNSIGNED_SHORT };
  case PD_FMT_RGBA16UI:
    return (struct gl_format){ GL_RGBA16UI, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT };
  case PD_FMT_RGBA8UI:
    return (struct gl_format){ GL_RGBA8UI, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE };
  case PD_FMT_R32UI:
    return (struct gl_format){ GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT };
  case PD_FMT_RG32UI:
    return (struct gl_format){ GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT };
  case PD_FMT_RGB10A2:
    return (struct gl_format){ GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV };
  case PD_FMT_BGR10A2:
    return (struct gl_format){ GL_RGB10_A2, GL_BGRA, GL_UNSIGNED_INT_2_10_10_10_REV };
  default:
    return (struct gl_format){ 0 };
  }
}

static int sync_target(void) {
  const char *read565;
  struct gl_format f;
  size_t row;
  uint8_t *p;
  int packed565;

  if (!gpu_newer || !last_fbo)
    return 0;

  // the 16-bit desktop scans out rgb565, so reading half the bytes is cheaper
  // opt-in because it drops the target's alpha channel
  read565 = getenv("AIRJITD_GL_READBACK_565");
  packed565 = last_format == PD_FMT_BGRA8 && read565 && !strcmp(read565, "1");
  row = (size_t)last_w * (packed565 ? 2 : tex_bpp(last_format));
  f = packed565 ? (struct gl_format){ GL_RGB, GL_RGB, GL_UNSIGNED_SHORT_5_6_5 } : color_format(last_format);

  if (!f.internal || !row)
    return -1;

  p = malloc(row * last_h);
  if (!p)
    return -1;

  mesa.glBindFramebuffer(GL_READ_FRAMEBUFFER, last_fbo);
  mesa.glPixelStorei(GL_PACK_ALIGNMENT, 1);
  mesa.glReadPixels(0, 0, last_w, last_h, f.format, f.type, p);
  mesa.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

  if (mesa.glGetError() != GL_NO_ERROR) {
    free(p);
    return -1;
  }

  for (unsigned y = 0; y < last_h; y++) {
    uint8_t *dst = last_base + last_target + (size_t)y * last_pitch;
    const uint8_t *src = p + (size_t)(last_h - 1 - y) * row;

    if (!packed565) {
      memcpy(dst, src, row);
    } else {
      for (unsigned x = 0; x < last_w; x++) {
        uint16_t v;
        unsigned blue, green, red;
        uint32_t bgra;

        memcpy(&v, src + x * 2, 2);
        blue = v & 31, green = (v >> 5) & 63, red = (v >> 11) & 31;
        bgra = 0xff000000u | ((red << 3 | red >> 2) << 16) | ((green << 2 | green >> 4) << 8) | (blue << 3 | blue >> 2);
        memcpy(dst + x * 4, &bgra, 4);
      }
    }
  }

  free(p);
  gpu_newer = 0;
  return 0;
}

static int overlaps_target(uint32_t off, uint32_t len) {
  return last_fbo && (uint64_t)off < (uint64_t)last_target + (uint64_t)last_pitch * last_h &&
         (uint64_t)last_target < (uint64_t)off + len;
}

const char *pd_gl_reason(void) {
  return reason;
}

const char *pd_gl_renderer(void) {
  return renderer;
}

int pd_gl_hardware(void) {
  return hardware;
}

void pd_gl_allow_software(void) {
  software_allowed = 1;
}

static int start(void);

int pd_gl_enabled(void) {
  return pd_backend_choose() == PD_BACKEND_OPENGL;
}

int pd_gl_available(void) {
  int rc;

  pthread_mutex_lock(&mutex);
  rc = start();
  pthread_mutex_unlock(&mutex);
  return !rc;
}

static int decline(const char *why) {
  snprintf(reason, sizeof(reason), "%s", why);
  return PD_GL_FALLBACK;
}

static int start(void) {
  EGLConfig config;
  EGLint count;
  const EGLint attrs[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                           EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
  const EGLint ctx_attrs[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2,
                               EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
  const EGLint surf_attrs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
  const EGLint compute_attrs[] = { EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 3,
                                   EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
  const char *name, *allow;
  GLint major = 0, minor = 0;

  if (state)
    return state > 0 ? 0 : PD_GL_FALLBACK;

  state = -1;

  if (!load_mesa())
    return decline("cannot load Mesa EGL and OpenGL");

  // pick an offscreen display without changing the platform glfw or appkit use for windows
  display = mesa.eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, 0);
  if (display == EGL_NO_DISPLAY)
    display = mesa.eglGetDisplay(EGL_DEFAULT_DISPLAY);

  if (display == EGL_NO_DISPLAY || !mesa.eglInitialize(display, 0, 0) || !mesa.eglBindAPI(EGL_OPENGL_API) ||
      !mesa.eglChooseConfig(display, attrs, &config, 1, &count) || !count)
    return decline("no native EGL OpenGL configuration");

  context = mesa.eglCreateContext(display, config, EGL_NO_CONTEXT, compute_attrs);
  if (context == EGL_NO_CONTEXT)
    context = mesa.eglCreateContext(display, config, EGL_NO_CONTEXT, ctx_attrs);

  surface = mesa.eglCreatePbufferSurface(display, config, surf_attrs);
  if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE || !mesa.eglMakeCurrent(display, surface, surface, context))
    return decline("cannot create OpenGL 3.2 context");

  name = (const char *)mesa.glGetString(GL_RENDERER);
  snprintf(renderer, sizeof(renderer), "%s", name ? name : "unknown");
  hardware = name && !strstr(name, "llvmpipe") && !strstr(name, "softpipe") && !strstr(name, "Software") &&
             !strstr(name, "SwiftShader");
  fprintf(stderr, "AIRJITD: OpenGL renderer %s (%s)\n", renderer, hardware ? "hardware" : "software");

  allow = getenv("AIRJITD_GL_ALLOW_SOFTWARE");
  if (!hardware && !software_allowed && (!allow || strcmp(allow, "1")))
    return decline("software OpenGL renderer refused (validation only: AIRJITD_GL_ALLOW_SOFTWARE=1)");

  mesa.glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &max_block);
  mesa.glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS, &max_bindings);
  mesa.glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
  mesa.glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &max_units);
  if (max_block < 16 || max_bindings < 1 || max_texture < 1)
    return decline("invalid OpenGL resource limits");

  mesa.glGetIntegerv(GL_MAJOR_VERSION, &major);
  mesa.glGetIntegerv(GL_MINOR_VERSION, &minor);
  compute_supported = major > 4 || (major == 4 && minor >= 3);
  pd_glsl_draw_version = major > 3 || (major == 3 && minor >= 3) ? 330 : 150;
  if (compute_supported && !getenv("AIRJITD_GL_UNIFORM_BUFFERS")) {
    GLint vs = 0, fs = 0;

    mesa.glGetInteger64v(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &max_storage_size);
    mesa.glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS, &vs);
    mesa.glGetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &fs);
    max_storage_bindings = vs < fs ? vs : fs;
    storage_mode = max_storage_bindings >= 4 && max_storage_size >= (1 << 24);
    if (storage_mode)
      pd_glsl_draw_version = 430;
  }
  state = 1;
  // jobs bind the context on whichever thread runs them, so it is left current on none
  mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  return 0;
}

static int blend_state(uint32_t b, const float *constant) {
  static const GLenum factors[] = { GL_ZERO,
                                    GL_ONE,
                                    GL_SRC_COLOR,
                                    GL_ONE_MINUS_SRC_COLOR,
                                    GL_SRC_ALPHA,
                                    GL_ONE_MINUS_SRC_ALPHA,
                                    GL_DST_COLOR,
                                    GL_ONE_MINUS_DST_COLOR,
                                    GL_DST_ALPHA,
                                    GL_ONE_MINUS_DST_ALPHA,
                                    GL_SRC_ALPHA_SATURATE,
                                    GL_CONSTANT_COLOR,
                                    GL_ONE_MINUS_CONSTANT_COLOR,
                                    GL_CONSTANT_ALPHA,
                                    GL_ONE_MINUS_CONSTANT_ALPHA };
  static const GLenum ops[] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX };
  unsigned sr, dr, sa, da, ro, ao;

  if (!(b & PD_BLEND_KNOWN)) {
    mesa.glEnable(GL_BLEND);
    mesa.glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    mesa.glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    return 0;
  }

  if (!(b & PD_BLEND_ENABLED)) {
    mesa.glDisable(GL_BLEND);
    return 0;
  }

  sr = PD_BLEND_SRC_RGB(b), dr = PD_BLEND_DST_RGB(b);
  sa = PD_BLEND_SRC_A(b), da = PD_BLEND_DST_A(b);
  ro = PD_BLEND_OP_RGB(b), ao = PD_BLEND_OP_A(b);

  if (sr >= 15 || dr >= 15 || sa >= 15 || da >= 15 || ro >= 5 || ao >= 5 || dr == PD_BF_SRC_ALPHA_SATURATED ||
      da == PD_BF_SRC_ALPHA_SATURATED)
    return decline("unsupported blend factors");

  mesa.glEnable(GL_BLEND);
  mesa.glBlendColor(constant[0], constant[1], constant[2], constant[3]);
  mesa.glBlendFuncSeparate(factors[sr], factors[dr], factors[sa], factors[da]);
  mesa.glBlendEquationSeparate(ops[ro], ops[ao]);
  return 0;
}

static int span(uint32_t off, uint64_t bytes, uint32_t size) {
  return off <= size && bytes <= (uint64_t)size - off;
}


// a GL buffer per bridge range a job bound, kept across jobs: a range inside one binds it at an offset, only
// 256 KB chunks whose pages the CPU wrote go up again (pagemod), all of them where the kernel cannot tell
#define GLRES 256
#define GLRES_CHUNK (256u << 10)
#define GLRES_BUDGET ((uint64_t)1536 << 20)
static struct glres {
  uint32_t off, size;
  GLuint obj;
  // the page generation each chunk was uploaded at, 0 for one never uploaded or reported written
  uint64_t *gens, used, scanned;
} glres[GLRES];
static uint64_t glres_clock, glres_bytes, gl_epoch = 1;
static uint8_t *glres_base;
static uint32_t glres_bsize;
static struct { uint64_t uploads, upload_bytes, created, evicted, upload_us; } glres_stats;
// where a GL draw's time goes, reported once a second
static struct { uint64_t draws, total, context, program, buffers, textures, target, attrs, draw, finish; } glprof;

static uint64_t gl_now_us(void) {
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000 + (uint64_t)ts.tv_nsec / 1000;
}

static void gltex_written(uint32_t off, uint32_t len);

static void glres_drop(struct glres *g) {
  if (!g->obj)
    return;
  mesa.glDeleteBuffers(1, &g->obj);
  free(g->gens);
  glres_bytes -= g->size;
  memset(g, 0, sizeof(*g));
}

static void glres_arena(uint8_t *base, uint32_t size) {
  if (glres_base == base && glres_bsize == size)
    return;
  for (unsigned i = 0; i < GLRES; i++)
    glres_drop(&glres[i]);
  glres_base = base, glres_bsize = size;
}

// uploads the chunks the CPU changed since they last went up
// the whole buffer is checked, once per epoch: a later binding of another part of it is then current too
static void glres_refresh(struct glres *g) {
  uint32_t first = 0, last = (g->size - 1) / GLRES_CHUNK, run = UINT32_MAX;
  int pages;

  if (g->scanned == gl_epoch)
    return;
  pages = pagemod_fresh(glres_base, glres_bsize, g->off, g->size) == 0;
  mesa.glBindBuffer(GL_COPY_WRITE_BUFFER, g->obj);
  for (uint32_t c = first; c <= last + 1; c++) {
    int stale = 0;

    if (c <= last) {
      uint32_t at = c * GLRES_CHUNK, n = g->size - at < GLRES_CHUNK ? g->size - at : GLRES_CHUNK;

      stale = !g->gens[c] || !pages || pagemod_newest(g->off + at, n) > g->gens[c];
      if (stale) {
        g->gens[c] = pages ? pagemod_now() : 0;
        if (run == UINT32_MAX)
          run = c;
      }
    }
    // one call for each run of changed chunks, at most 4 MB: zink maps a staging copy of each upload whole
    if (run != UINT32_MAX && (!stale || c + 1 - run >= (4u << 20) / GLRES_CHUNK)) {
      uint32_t stop = stale ? c + 1 : c;
      uint32_t at = run * GLRES_CHUNK, end = stop * GLRES_CHUNK < g->size ? stop * GLRES_CHUNK : g->size;

      uint64_t t0 = gl_now_us();

      mesa.glBufferSubData(GL_COPY_WRITE_BUFFER, at, end - at, glres_base + g->off + at);
      glres_stats.upload_us += gl_now_us() - t0;
      glres_stats.uploads++, glres_stats.upload_bytes += end - at;
      run = UINT32_MAX;
    }
  }
  mesa.glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
  g->scanned = pages ? gl_epoch : 0;
}

// the resident buffer holding [off, off + len), current, and where the range starts in it
static struct glres *glres_use(uint32_t off, uint32_t len, uint32_t *inner) {
  struct glres *g = 0, *free_slot = 0, *lru = 0;
  uint32_t n = len ? len : 4;

  for (unsigned i = 0; i < GLRES; i++) {
    struct glres *e = &glres[i];

    if (!e->obj) {
      if (!free_slot)
        free_slot = e;
      continue;
    }
    if (off >= e->off && (uint64_t)off + n <= (uint64_t)e->off + e->size && (!g || e->size < g->size))
      g = e;
    if (!lru || e->used < lru->used)
      lru = e;
  }
  if (!g) {
    if ((storage_mode && n > (uint64_t)max_storage_size) || n > GLRES_BUDGET)
      return 0;
    while (glres_bytes + n > GLRES_BUDGET || !free_slot) {
      struct glres *v = 0;

      for (unsigned i = 0; i < GLRES; i++) {
        if (glres[i].obj && (!v || glres[i].used < v->used))
          v = &glres[i];
      }
      if (!v)
        return 0;
      if (!free_slot)
        free_slot = v;
      glres_drop(v);
      glres_stats.evicted++;
    }
    (void)lru;
    g = free_slot;
    g->off = off, g->size = n;
    g->gens = calloc((n + GLRES_CHUNK - 1) / GLRES_CHUNK, sizeof(*g->gens));
    if (!g->gens)
      return 0;
    mesa.glGenBuffers(1, &g->obj);
    mesa.glBindBuffer(GL_COPY_WRITE_BUFFER, g->obj);
    mesa.glBufferData(GL_COPY_WRITE_BUFFER, n, NULL, GL_DYNAMIC_DRAW);
    mesa.glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
    glres_bytes += n, glres_stats.created++;
  }
  g->used = ++glres_clock;
  glres_refresh(g);
  *inner = off - g->off;
  return g;
}

// the CPU wrote [off, off + len): the chunks over it go up again
static void glres_written(uint32_t off, uint32_t len) {
  for (unsigned i = 0; i < GLRES; i++) {
    struct glres *g = &glres[i];
    uint32_t lo, hi;

    if (!g->obj || !len || (uint64_t)off >= (uint64_t)g->off + g->size || (uint64_t)off + len <= g->off)
      continue;
    lo = off > g->off ? off - g->off : 0;
    hi = (uint64_t)off + len - g->off < g->size ? off + len - g->off : g->size;
    for (uint32_t c = lo / GLRES_CHUNK; c <= (hi - 1) / GLRES_CHUNK; c++)
      g->gens[c] = 0;
    g->scanned = 0;
  }
}

// the GPU wrote [off, off + len) of g: it comes back to the bridge, and its chunks stay current
static void glres_read_back(struct glres *g, uint32_t off, uint32_t len) {
  uint32_t at = off - g->off;
  int pages = pagemod_fresh(glres_base, glres_bsize, off, len) == 0;

  gltex_written(off, len);
  mesa.glBindBuffer(GL_COPY_READ_BUFFER, g->obj);
  mesa.glGetBufferSubData(GL_COPY_READ_BUFFER, at, len, glres_base + off);
  mesa.glBindBuffer(GL_COPY_READ_BUFFER, 0);
  // the copy dirtied those pages: settled, chunks the copy covers whole are what the GPU holds
  if (pages && !pagemod_settle(off, len)) {
    for (uint32_t c = (at + GLRES_CHUNK - 1) / GLRES_CHUNK; (uint64_t)(c + 1) * GLRES_CHUNK <= at + (uint64_t)len; c++)
      g->gens[c] = pagemod_now();
  }
  // a partly covered chunk, and other residents over the same bytes, go up again
  {
    uint32_t keep_lo = at, keep_hi = at + len;
    for (unsigned i = 0; i < GLRES; i++) {
      struct glres *o = &glres[i];

      if (o == g || !o->obj)
        continue;
      if ((uint64_t)off < (uint64_t)o->off + o->size && (uint64_t)off + len > o->off) {
        uint32_t lo = off > o->off ? off - o->off : 0;
        uint32_t hi = (uint64_t)off + len - o->off < o->size ? off + len - o->off : o->size;

        for (uint32_t c = lo / GLRES_CHUNK; c <= (hi - 1) / GLRES_CHUNK; c++)
          o->gens[c] = 0;
        o->scanned = 0;
      }
    }
    if (keep_lo % GLRES_CHUNK)
      g->gens[keep_lo / GLRES_CHUNK] = 0;
    if (keep_hi % GLRES_CHUNK && keep_hi < g->size)
      g->gens[keep_hi / GLRES_CHUNK] = 0;
    g->scanned = 0;
  }
}

struct stage {
  struct a2s_reflect reflect;
  uint32_t *words;
  size_t nwords;
  uint32_t lengths[32];
  char *source;
  struct pd_gl_bindings bindings;
  GLuint shader;
};

// keep linked programs across draws, matched on the actual shader bytes
// the same metal function can have different ubo sizes, so a hash is not enough
#define PROGRAM_CACHE_SIZE 8
struct cached_program {
  GLuint program;
  unsigned age;
  uint8_t *vertex, *fragment;
  uint32_t vertex_size, fragment_size;
  uint32_t lengths[2][32];
  struct a2s_reflect reflect[2];
  struct pd_gl_bindings bindings[2];
  uint32_t samplers[2][16];
};

static struct cached_program programs[PROGRAM_CACHE_SIZE];
static unsigned program_age;

static struct cached_program *find_program(const struct PDDrawRequest *r, const uint8_t *base) {
  for (unsigned i = 0; i < PROGRAM_CACHE_SIZE; i++) {
    struct cached_program *c = &programs[i];
    const struct PDDrawExt *ext;
    uint32_t zero[16] = { 0 };
    int match = 1;

    if (!c->program || c->vertex_size != r->vmSize || c->fragment_size != r->fmSize)
      continue;

    for (unsigned k = 0; !storage_mode && k < PD_DRAW_BUFS; k++) {
      if (c->lengths[0][k] != r->vbuf[k].size / 4 + (r->vbuf[k].size % 4 != 0) ||
          c->lengths[1][k] != r->fbuf[k].size / 4 + (r->fbuf[k].size % 4 != 0))
        match = 0;
    }

    ext = pd_draw_ext(r);
    if (memcmp(c->samplers[0], ext ? ext->vsamp : zero, sizeof(zero)) || memcmp(c->samplers[1], r->samp, sizeof(zero)))
      match = 0;

    if (!match || memcmp(c->vertex, base + r->vmOff, r->vmSize) || memcmp(c->fragment, base + r->fmOff, r->fmSize))
      continue;

    c->age = ++program_age;
    return c;
  }

  return 0;
}

static int keep_program(GLuint program, const struct stage *s, const struct PDDrawRequest *r, const uint8_t *base) {
  uint8_t *v, *f;
  unsigned slot = 0;
  struct cached_program *c;
  const struct PDDrawExt *ext;

  if ((uint64_t)r->vmSize + r->fmSize > 1024 * 1024)
    return 0;

  v = malloc(r->vmSize), f = malloc(r->fmSize);
  if (!v || !f) {
    free(v);
    free(f);
    return 0;
  }

  memcpy(v, base + r->vmOff, r->vmSize);
  memcpy(f, base + r->fmOff, r->fmSize);

  for (unsigned i = 0; i < PROGRAM_CACHE_SIZE; i++) {
    if (!programs[i].program) {
      slot = i;
      break;
    }
    if (programs[i].age < programs[slot].age)
      slot = i;
  }

  c = &programs[slot];
  if (c->program)
    mesa.glDeleteProgram(c->program);

  free(c->vertex);
  free(c->fragment);
  c->program = program;
  c->age = ++program_age;
  c->vertex = v, c->fragment = f;
  c->vertex_size = r->vmSize, c->fragment_size = r->fmSize;

  for (unsigned i = 0; i < 2; i++) {
    c->reflect[i] = s[i].reflect;
    c->bindings[i] = s[i].bindings;
    memcpy(c->lengths[i], s[i].lengths, sizeof(c->lengths[i]));
  }

  ext = pd_draw_ext(r);
  if (ext)
    memcpy(c->samplers[0], ext->vsamp, sizeof(c->samplers[0]));
  else
    memset(c->samplers[0], 0, sizeof(c->samplers[0]));

  memcpy(c->samplers[1], r->samp, sizeof(c->samplers[1]));
  return 1;
}

static int translate(struct stage *s, const uint8_t *mtl, uint32_t bytes, const struct PDDrawBuffer *buffers,
                     uint32_t size, unsigned index) {
  struct a2s_options options = { .quantize_half = 1, .narrow_loads = 1, .kill_discard = 1,
                                 .set = index, .uniform_words = storage_mode ? 0 : s->lengths };

  for (unsigned i = 0; i < PD_DRAW_BUFS; i++) {
    if (!span(buffers[i].off, buffers[i].size, size))
      return decline("Metal buffer outside the arena");

    s->lengths[i] = buffers[i].size / 4 + (buffers[i].size % 4 != 0);
  }

  if (a2s_translate(mtl, bytes, &options, &s->words, &s->nwords, &s->reflect, reason, sizeof(reason)))
    return PD_GL_FALLBACK;

  if (s->reflect.stage != (index ? A2S_FRAGMENT : A2S_VERTEX))
    return decline("unexpected Metal shader stage");

  for (unsigned i = 0; i < s->reflect.nres; i++) {
    const struct a2s_resource *r = &s->reflect.res[i];

    if (r->access & A2S_WRITE || r->kind == A2S_RES_INPUT_ATTACHMENT || r->kind == A2S_RES_ATTACHMENT_IMAGE)
      return decline("writable shader resources require a newer OpenGL executor");

    if (r->kind == A2S_RES_TEXTURE && (r->metal >= PD_DRAW_TEXS || r->storage))
      return decline("unsupported shader texture binding");

    if (r->kind != A2S_RES_BUFFER)
      continue;

    if (r->metal >= PD_DRAW_BUFS)
      return decline("unsupported buffer binding");

    if (!storage_mode && (uint64_t)s->lengths[r->metal] * 16 > (uint32_t)max_block)
      return decline("Metal buffer exceeds the device's uniform block limit");
  }

  return 0;
}

static int compile(struct stage *s, const struct a2s_reflect *fragment, unsigned index, const uint32_t *samplers) {
  const char *dump;
  GLint ok;

  if (pd_glsl_source(s->words, s->nwords, &s->reflect, fragment, index, samplers, &s->bindings, 0, &s->source, reason,
                     sizeof(reason)))
    return PD_GL_FALLBACK;

  dump = getenv("AIRJITD_GL_DUMP");
  if (dump && *dump) {
    char path[1024];
    FILE *file;

    static unsigned shown;

    snprintf(path, sizeof(path), "%s/stage%u-%03u.glsl", dump, index, shown++);
    file = fopen(path, "w");
    if (file) {
      fputs(s->source, file);
      fclose(file);
    }
  }

  s->shader = mesa.glCreateShader(index ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
  if (!s->shader)
    return decline("cannot allocate OpenGL shader");

  mesa.glShaderSource(s->shader, 1, (const GLchar *const *)&s->source, 0);
  mesa.glCompileShader(s->shader);
  mesa.glGetShaderiv(s->shader, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    mesa.glGetShaderInfoLog(s->shader, sizeof(reason), 0, reason);
    return PD_GL_FALLBACK;
  }

  return 0;
}

static int bind_buffers(GLuint program, struct stage *s, unsigned stage, const struct PDDrawBuffer *buffers,
                        const uint8_t *base, GLuint *objects, unsigned *nobjects) {
  char name[96];
  uint32_t offsets[PD_DRAW_BUFS] = { 0 };

  if (storage_mode) {
    for (unsigned i = 0; i < s->reflect.nres; i++) {
      const struct a2s_resource *r = &s->reflect.res[i];
      const struct PDDrawBuffer *b;
      struct glres *g;
      GLuint index, binding;

      if (r->kind != A2S_RES_BUFFER)
        continue;
      b = &buffers[r->metal];
      snprintf(name, sizeof(name), "PDStage%uBuffer%u", stage, r->binding);
      index = mesa.glGetProgramResourceIndex(program, GL_SHADER_STORAGE_BLOCK, name);
      if (index == GL_INVALID_INDEX)
        continue;
      if (*nobjects >= (unsigned)max_storage_bindings || *nobjects >= 2 * PD_DRAW_BUFS)
        return decline("shader storage binding limit exceeded");
      if (!(g = glres_use(b->off, b->size, &offsets[r->metal])))
        return decline("no room for a resident buffer");
      binding = *nobjects;
      objects[binding] = 0, ++*nobjects;
      mesa.glShaderStorageBlockBinding(program, index, binding);
      mesa.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, g->obj);
    }
    for (unsigned i = 0; i < s->reflect.npc; i++) {
      if (s->reflect.pc[i].kind != A2S_PC_BUFFER_OFFSET)
        return decline("unexpected draw push constant");
      snprintf(name, sizeof(name), "pd_stage%u_push.word%u", stage, i);
      mesa.glUniform1ui(mesa.glGetUniformLocation(program, name),
                   s->reflect.pc[i].metal < PD_DRAW_BUFS ? offsets[s->reflect.pc[i].metal] : 0);
    }
    return 0;
  }

  for (unsigned i = 0; i < s->reflect.nres; i++) {
    const struct a2s_resource *r = &s->reflect.res[i];
    const struct PDDrawBuffer *b;
    GLuint block, binding;
    size_t bytes;
    uint8_t *padded;

    if (r->kind != A2S_RES_BUFFER)
      continue;

    b = &buffers[r->metal];
    snprintf(name, sizeof(name), "PDStage%uBuffer%u", stage, r->binding);
    block = mesa.glGetUniformBlockIndex(program, name);
    if (block == GL_INVALID_INDEX)
      continue;

    if (*nobjects >= (unsigned)max_bindings || *nobjects >= 2 * PD_DRAW_BUFS)
      return decline("uniform buffer binding limit exceeded");

    bytes = (size_t)s->lengths[r->metal] * 16;
    padded = calloc(1, bytes);
    if (!padded)
      return decline("out of memory packing a uniform buffer");

    for (unsigned word = 0; word < s->lengths[r->metal]; word++) {
      uint32_t at = word * 4, n = b->size - at < 4 ? b->size - at : 4;

      memcpy(padded + (size_t)word * 16, base + b->off + at, n);
    }

    binding = *nobjects;
    mesa.glGenBuffers(1, &objects[binding]);
    ++*nobjects;
    mesa.glBindBuffer(GL_UNIFORM_BUFFER, objects[binding]);
    mesa.glBufferData(GL_UNIFORM_BUFFER, bytes, padded, GL_STREAM_DRAW);
    free(padded);
    mesa.glUniformBlockBinding(program, block, binding);
    mesa.glBindBufferBase(GL_UNIFORM_BUFFER, binding, objects[binding]);
  }

  for (unsigned i = 0; i < s->reflect.npc; i++) {
    if (s->reflect.pc[i].kind != A2S_PC_BUFFER_OFFSET)
      return decline("unexpected draw push constant");

    snprintf(name, sizeof(name), "pd_stage%u_push.word%u", stage, i);

    // each upload starts at its metal buffer's own base
    mesa.glUniform1ui(mesa.glGetUniformLocation(program, name), 0);
  }

  return 0;
}

static GLenum address_mode(unsigned mode) {
  static const GLenum modes[] = { GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT,
                                  GL_CLAMP_TO_BORDER, GL_CLAMP_TO_BORDER };

  return modes[mode < 6 ? mode : 0];
}

// metal texture rows are addressed from row zero, so sampled textures upload in that order
// only framebuffer attachments take the render-coordinate flip
// sampled textures kept across draws: texture bytes change only through calls that report them (pd_gl_dirty), draws
// into them and compute writes, each of which marks the copies over those bytes stale
#define GLTEX 512
static struct gltex {
  struct PDDrawTex t;
  struct PDTexLayout l;
  int layout, stale;
  uint32_t off, len;
  GLenum target;
  GLuint obj;
  uint64_t used;
} gltex[GLTEX];
static uint64_t gltex_clock;
static struct { uint64_t hits, misses, upload_us; } gltex_stats;

static struct gltex *gltex_find(const struct PDDrawTex *t, const struct PDTexLayout *l, int layout) {
  static int uncached = -1;

  // AIRJITD_GL_NO_TEXCACHE=1: every draw uploads its textures again, to tell a stale copy from a wrong draw
  if (uncached < 0)
    uncached = getenv("AIRJITD_GL_NO_TEXCACHE") != NULL;
  if (uncached)
    return 0;
  for (unsigned i = 0; i < GLTEX; i++) {
    struct gltex *e = &gltex[i];

    if (e->obj && !e->stale && e->t.off == t->off && e->t.w == t->w && e->t.h == t->h && e->t.fmt == t->fmt &&
        e->t.bpr == t->bpr && e->layout == layout && (!layout || !memcmp(&e->l, l, sizeof(*l))))
      return e;
  }
  return 0;
}

// a slot for a new copy: a stale one over the same texture, a free one, else the least recently used
static struct gltex *gltex_slot(const struct PDDrawTex *t) {
  struct gltex *best = 0;

  for (unsigned i = 0; i < GLTEX; i++) {
    struct gltex *e = &gltex[i];

    if (e->obj && e->stale && e->t.off == t->off)
      return e;
    if (!e->obj && (!best || best->obj))
      best = e;
    else if (e->obj && (!best || (best->obj && e->used < best->used)))
      best = e;
  }
  return best;
}

static void gltex_written(uint32_t off, uint32_t len) {
  for (unsigned i = 0; i < GLTEX; i++) {
    struct gltex *e = &gltex[i];

    if (e->obj && len && off < e->off + e->len && e->off < off + len)
      e->stale = 1;
  }
}

static int bind_textures(GLuint program, const struct stage *stage, const struct PDDrawTex *textures,
                         const struct PDTexLayout *layouts, uint8_t *base, uint32_t size, GLuint *objects,
                         GLuint *samplers, unsigned *count) {
  static const GLenum filters[2][3] = { { GL_NEAREST, GL_NEAREST_MIPMAP_NEAREST, GL_NEAREST_MIPMAP_LINEAR },
                                        { GL_LINEAR, GL_LINEAR_MIPMAP_NEAREST, GL_LINEAR_MIPMAP_LINEAR } };

  for (unsigned i = 0; i < stage->bindings.count; i++) {
    const struct pd_gl_pair *pair = &stage->bindings.pair[i];
    const struct PDDrawTex *t;
    const struct PDTexLayout *l;
    int layout;
    unsigned levels, type, slices;
    GLenum target, internal, format, scalar, error;
    unsigned out_bpp, components, unit, mip;
    uint32_t flags;

    if (pair->texture >= PD_DRAW_TEXS || !textures)
      return decline("missing Metal texture binding");

    t = &textures[pair->texture];
    l = layouts ? &layouts[pair->texture] : 0;
    layout = l && (l->flags & PD_TEXLAYOUT_SET);
    levels = layout && l->levels ? l->levels : 1;
    type = layout ? l->type : PD_TEXTYPE_2D;
    slices = layout && l->slices ? l->slices : 1;

    if (!t->w || !t->h || t->fmt >= PD_FMT_COUNT || levels > PD_TEX_LEVELS || t->w > (unsigned)max_texture ||
        t->h > (unsigned)max_texture || slices > (unsigned)max_texture || (layout && l->samples > 1) ||
        *count + 1 >= (unsigned)max_units || *count >= 64)
      return decline("invalid sampled texture dimensions or binding limits");

    target = type == PD_TEXTYPE_2D ? GL_TEXTURE_2D :
             type == PD_TEXTYPE_2D_ARRAY ? GL_TEXTURE_2D_ARRAY :
             type == PD_TEXTYPE_CUBE ? GL_TEXTURE_CUBE_MAP :
             type == PD_TEXTYPE_3D ? GL_TEXTURE_3D : 0;
    if (!target || (type == PD_TEXTYPE_CUBE && (slices != 6 || t->w != t->h)))
      return decline("texture type is not supported by this device");

    internal = GL_RGBA32F, format = GL_RGBA, scalar = GL_FLOAT;
    out_bpp = 16, components = 4;

    if (pd_fmt_is_int(t->fmt)) {
      switch (t->fmt) {
      case PD_FMT_R32UI:
        internal = GL_R32UI, format = GL_RED_INTEGER;
        scalar = GL_UNSIGNED_INT, out_bpp = 4;
        break;
      case PD_FMT_RG32UI:
        internal = GL_RG32UI, format = GL_RG_INTEGER;
        scalar = GL_UNSIGNED_INT, out_bpp = 8;
        break;
      case PD_FMT_R16UI:
        internal = GL_R16UI, format = GL_RED_INTEGER;
        scalar = GL_UNSIGNED_SHORT, out_bpp = 2;
        break;
      case PD_FMT_RG16UI:
        internal = GL_RG16UI, format = GL_RG_INTEGER;
        scalar = GL_UNSIGNED_SHORT, out_bpp = 4;
        break;
      case PD_FMT_RGBA16UI:
        internal = GL_RGBA16UI, format = GL_RGBA_INTEGER;
        scalar = GL_UNSIGNED_SHORT, out_bpp = 8;
        break;
      case PD_FMT_RGBA8UI:
        internal = GL_RGBA8UI, format = GL_RGBA_INTEGER;
        scalar = GL_UNSIGNED_BYTE, out_bpp = 4;
        break;
      default:
        return decline("unsupported integer texture format");
      }
    }

    if (pd_fmt_is_compressed(t->fmt) && !pd_fmt_cpu_decodes(t->fmt))
      return decline("unsupported compressed texture format");

    unit = (*count)++;
    mesa.glActiveTexture(GL_TEXTURE0 + unit);
    {
      struct gltex *hit = gltex_find(t, l, layout);

      // the render target is the GPU's: its bytes in the bridge may be behind
      if (hit && !(gpu_newer && overlaps_target(hit->off, hit->len))) {
        hit->used = ++gltex_clock, gltex_stats.hits++;
        objects[unit] = 0;
        mesa.glBindTexture(target, hit->obj);
        goto sampler;
      }
    }
    uint64_t tex_t0 = gl_now_us();
    uint32_t tex_end = t->off;

    gltex_stats.misses++;
    mesa.glGenTextures(1, &objects[unit]);
    mesa.glBindTexture(target, objects[unit]);
    mesa.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    mesa.glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
    mesa.glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, levels - 1);

    for (unsigned level = 0; level < levels; level++) {
      unsigned w, h, depth, bpp, rows;
      uint32_t pitch, loff;
      uint64_t min_pitch, slice_stride, length;
      size_t bytes;
      uint8_t *pixels;

      w = t->w >> level, h = t->h >> level;
      if (!w)
        w = 1;
      if (!h)
        h = 1;

      depth = type == PD_TEXTYPE_3D ? slices >> level : type == PD_TEXTYPE_2D ? 1 : slices;
      if (!depth)
        depth = 1;

      pitch = layout ? l->level[level].bpr : t->bpr;
      loff = layout ? l->level[level].off : 0;
      bpp = tex_bpp(t->fmt);
      min_pitch = pd_fmt_is_compressed(t->fmt) ? (uint64_t)((w + 3) / 4) * bpp : (uint64_t)w * bpp;
      rows = pd_fmt_is_compressed(t->fmt) ? (h + 3) / 4 : h;
      if (!pitch)
        pitch = (uint32_t)min_pitch;
      if (pitch < min_pitch)
        return decline("sampled texture pitch is too small");

      slice_stride = type == PD_TEXTYPE_3D ? (uint64_t)pitch * rows : layout ? l->sliceBytes : 0;
      if (depth > 1 && !slice_stride)
        return decline("sampled texture has no slice stride");

      length = (uint64_t)pitch * rows;
      for (unsigned z = 0; z < depth; z++) {
        uint64_t off = (uint64_t)t->off + loff + z * slice_stride;

        if (off > UINT32_MAX || !span((uint32_t)off, length, size))
          return decline("sampled texture outside arena");

        if (gpu_newer && overlaps_target((uint32_t)off, (uint32_t)length) && sync_target())
          return PD_ERR_BUFFER;
        if (off + length > tex_end)
          tex_end = (uint32_t)(off + length);
      }

      bytes = (size_t)w * h * depth * out_bpp;
      pixels = malloc(bytes);
      if (!pixels)
        return decline("out of memory uploading sampled texture");

      for (unsigned z = 0; z < depth; z++) {
        for (unsigned y = 0; y < h; y++) {
          for (unsigned x = 0; x < w; x++) {
            const uint8_t *src = base + t->off + loff + z * slice_stride;
            uint8_t *dst = pixels + (((size_t)z * h + y) * w + x) * out_bpp;

            if (pd_fmt_is_int(t->fmt)) {
              memcpy(dst, src + (size_t)y * pitch + x * bpp, out_bpp);
            } else if (pd_fmt_is_compressed(t->fmt)) {
              pd_bc_texel(t->fmt, src, pitch, x, y, (float *)dst);
            } else {
              pd_texel_load(t->fmt, src + (size_t)y * pitch + x * bpp, (float *)dst);
            }
          }
        }
      }

      if (target == GL_TEXTURE_2D) {
        mesa.glTexImage2D(target, level, internal, w, h, 0, format, scalar, pixels);
      } else if (target == GL_TEXTURE_CUBE_MAP) {
        for (unsigned face = 0; face < 6; face++) {
          mesa.glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, internal, w, h, 0, format, scalar,
                       pixels + (size_t)face * w * h * out_bpp);
        }
      } else {
        mesa.glTexImage3D(target, level, internal, w, h, depth, 0, format, scalar, pixels);
      }

      free(pixels);
    }

    // kept for later draws, the slot's old copy goes
    {
      struct gltex *e = gltex_slot(t);

      if (e) {
        if (e->obj)
          mesa.glDeleteTextures(1, &e->obj);
        e->t = *t, e->layout = layout, e->stale = 0;
        if (layout)
          e->l = *l;
        e->off = t->off, e->len = tex_end - t->off, e->target = target;
        e->obj = objects[unit], e->used = ++gltex_clock;
        objects[unit] = 0;
      }
      gltex_stats.upload_us += gl_now_us() - tex_t0;
    }

  sampler:
    flags = pair->flags ? pair->flags : 0xc0000000u;
    mip = PD_SAMP_MIP(flags);
    mesa.glGenSamplers(1, &samplers[unit]);
    mesa.glSamplerParameteri(samplers[unit], GL_TEXTURE_MIN_FILTER, filters[!!(flags & 1)][mip < 3 ? mip : 0]);
    mesa.glSamplerParameteri(samplers[unit], GL_TEXTURE_MAG_FILTER, flags & 4 ? GL_LINEAR : GL_NEAREST);
    mesa.glSamplerParameteri(samplers[unit], GL_TEXTURE_WRAP_S, address_mode((flags >> 8) & 15));
    mesa.glSamplerParameteri(samplers[unit], GL_TEXTURE_WRAP_T, address_mode((flags >> 12) & 15));
    mesa.glSamplerParameteri(samplers[unit], GL_TEXTURE_WRAP_R, address_mode((flags >> 16) & 15));
    mesa.glBindSampler(unit, samplers[unit]);
    mesa.glUniform1i(mesa.glGetUniformLocation(program, pair->name), unit);

    error = mesa.glGetError();
    if (error != GL_NO_ERROR) {
      snprintf(reason, sizeof(reason), "texture upload failed: 0x%04x", error);
      return PD_GL_FALLBACK;
    }
  }

  return 0;
}

static const GLenum compare_functions[8] = { GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL,
                                             GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS };
static const GLenum stencil_operations[8] = { GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR,
                                              GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP };

struct depth_pixel {
  float depth;
  uint32_t stencil;
};

static int depth_upload(const struct PDDrawTex *t, uint8_t *base, uint32_t size, GLuint *object,
                        struct depth_pixel **pixels) {
  unsigned bpp = tex_bpp(t->fmt);

  if ((!pd_fmt_is_depth(t->fmt) && !pd_fmt_has_stencil(t->fmt)) || !bpp || t->bpr < (uint64_t)t->w * bpp ||
      !span(t->off, (uint64_t)t->bpr * t->h, size))
    return decline("invalid depth/stencil attachment");

  if (gpu_newer && overlaps_target(t->off, t->bpr * t->h) && sync_target())
    return PD_ERR_BUFFER;

  *pixels = malloc((size_t)t->w * t->h * sizeof(**pixels));
  if (!*pixels)
    return decline("out of memory staging depth/stencil");

  for (unsigned y = 0; y < t->h; y++) {
    for (unsigned x = 0; x < t->w; x++) {
      const uint8_t *p = base + t->off + (size_t)(t->h - 1 - y) * t->bpr + x * bpp;
      struct depth_pixel *d = *pixels + (size_t)y * t->w + x;

      d->depth = pd_fmt_is_depth(t->fmt) ? pd_depth_load(t->fmt, p) : 1;
      d->stencil = pd_fmt_has_stencil(t->fmt) ? pd_stencil_load(t->fmt, p) : 0;
    }
  }

  mesa.glGenTextures(1, object);
  mesa.glBindTexture(GL_TEXTURE_2D, *object);
  mesa.glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH32F_STENCIL8, t->w, t->h, 0, GL_DEPTH_STENCIL,
               GL_FLOAT_32_UNSIGNED_INT_24_8_REV, *pixels);
  mesa.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, *object, 0);
  return 0;
}

static int raster_state(const struct PDDrawRequest *r, const struct PDDrawExt *ext) {
  unsigned cull;

  mesa.glDisable(GL_DEPTH_TEST);
  mesa.glDepthMask(GL_FALSE);
  mesa.glDisable(GL_STENCIL_TEST);
  mesa.glDisable(GL_CULL_FACE);
  mesa.glDisable(GL_SCISSOR_TEST);
  mesa.glDisable(GL_DEPTH_CLAMP);
  mesa.glDisable(GL_POLYGON_OFFSET_FILL);
  mesa.glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
  mesa.glFrontFace(GL_CW);
  if (!ext)
    return 0;

  mesa.glFrontFace(ext->raster & PD_RASTER_CCW ? GL_CCW : GL_CW);
  cull = ext->raster & 3;
  if (cull > 2)
    return decline("invalid cull mode");

  if (cull) {
    mesa.glEnable(GL_CULL_FACE);
    mesa.glCullFace(cull == 1 ? GL_FRONT : GL_BACK);
  }

  if (ext->raster & PD_RASTER_LINES)
    mesa.glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

  if (ext->raster & PD_RASTER_CLAMP)
    mesa.glEnable(GL_DEPTH_CLAMP);

  if (ext->raster & PD_RASTER_SCISSOR) {
    if (ext->scissor[2] > INT32_MAX || ext->scissor[3] > INT32_MAX)
      return decline("invalid scissor size");

    mesa.glEnable(GL_SCISSOR_TEST);
    mesa.glScissor(ext->scissor[0], (GLint)((int64_t)r->th - ext->scissor[1] - ext->scissor[3]), ext->scissor[2],
              ext->scissor[3]);
  }

  if (ext->depthBiasClamp)
    return decline("depth bias clamping needs a newer OpenGL extension");

  if (ext->depthBias || ext->depthSlope) {
    mesa.glEnable(GL_POLYGON_OFFSET_FILL);
    mesa.glPolygonOffset(ext->depthSlope, ext->depthBias);
  }

  if (ext->depth.w && (ext->depthState & PD_DEPTH_SET)) {
    mesa.glEnable(GL_DEPTH_TEST);
    mesa.glDepthFunc(compare_functions[ext->depthState & 7]);
    mesa.glDepthMask(!!(ext->depthState & PD_DEPTH_WRITE));
  }

  if (ext->depth.w && ((ext->stencil[0] | ext->stencil[1]) & PD_STENCIL_ON)) {
    mesa.glEnable(GL_STENCIL_TEST);
    for (unsigned side = 0; side < 2; side++) {
      uint32_t st = ext->stencil[side];
      GLenum face = side ? GL_BACK : GL_FRONT;

      mesa.glStencilFuncSeparate(face, st & PD_STENCIL_ON ? compare_functions[st & 7] : GL_ALWAYS,
                            (ext->stencilRef >> (side * 8)) & 255, (st >> 12) & 255);
      mesa.glStencilMaskSeparate(face, (st >> 20) & 255);
      mesa.glStencilOpSeparate(face, stencil_operations[(st >> 3) & 7], stencil_operations[(st >> 6) & 7],
                          stencil_operations[(st >> 9) & 7]);
    }
  }

  return 0;
}

static int bind_attributes(const struct PDDrawRequest *r, const struct PDDrawExt *ext,
                           const struct a2s_reflect *reflect, const uint8_t *base, GLuint *objects,
                           unsigned *count) {
  static const struct {
    unsigned n, bytes;
    char kind;
  } formats[56] = {
    [1] = { 2, 1, 'u' },  [2] = { 3, 1, 'u' },  [3] = { 4, 1, 'u' },  [4] = { 2, 1, 's' },
    [5] = { 3, 1, 's' },  [6] = { 4, 1, 's' },  [7] = { 2, 1, 'U' },  [8] = { 3, 1, 'U' },
    [9] = { 4, 1, 'U' },  [10] = { 2, 1, 'S' }, [11] = { 3, 1, 'S' }, [12] = { 4, 1, 'S' },
    [13] = { 2, 2, 'u' }, [14] = { 3, 2, 'u' }, [15] = { 4, 2, 'u' }, [16] = { 2, 2, 's' },
    [17] = { 3, 2, 's' }, [18] = { 4, 2, 's' }, [19] = { 2, 2, 'U' }, [20] = { 3, 2, 'U' },
    [21] = { 4, 2, 'U' }, [22] = { 2, 2, 'S' }, [23] = { 3, 2, 'S' }, [24] = { 4, 2, 'S' },
    [25] = { 2, 2, 'h' }, [26] = { 3, 2, 'h' }, [27] = { 4, 2, 'h' }, [28] = { 1, 4, 'f' },
    [29] = { 2, 4, 'f' }, [30] = { 3, 4, 'f' }, [31] = { 4, 4, 'f' }, [32] = { 1, 4, 's' },
    [33] = { 2, 4, 's' }, [34] = { 3, 4, 's' }, [35] = { 4, 4, 's' }, [36] = { 1, 4, 'u' },
    [37] = { 2, 4, 'u' }, [38] = { 3, 4, 'u' }, [39] = { 4, 4, 'u' }, [40] = { 4, 4, 'A' },
    [41] = { 4, 4, 'B' }, [42] = { 4, 1, 'C' }, [45] = { 1, 1, 'u' }, [46] = { 1, 1, 's' },
    [47] = { 1, 1, 'U' }, [48] = { 1, 1, 'S' }, [49] = { 1, 2, 'u' }, [50] = { 1, 2, 's' },
    [51] = { 1, 2, 'U' }, [52] = { 1, 2, 'S' }, [53] = { 1, 2, 'h' }
  };
  GLint max;
  uint64_t vertex_max;

  if (!reflect->nvin)
    return 0;

  if (!ext)
    return decline("stage-in shader has no vertex descriptor");

  mesa.glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &max);
  vertex_max = r->count ? (uint64_t)ext->firstVertex + r->count - 1 : 0;
  if (r->indexed) {
    vertex_max = 0;
    for (unsigned i = 0; i < r->count; i++) {
      uint32_t value = 0;
      int64_t adjusted;

      memcpy(&value, base + r->indexOff + (size_t)i * r->indexBytes, r->indexBytes);
      adjusted = (int64_t)value + ext->baseVertex;
      if (adjusted < 0)
        return decline("negative vertex buffer index");

      if ((uint64_t)adjusted > vertex_max)
        vertex_max = adjusted;
    }
  }

  for (unsigned i = 0; i < reflect->nvin; i++) {
    unsigned loc = reflect->vin[i].location;
    const struct PDVertexAttr *at;
    const struct PDVertexLayout *layout;
    const struct PDDrawBuffer *b;
    unsigned n, bytes, width;
    char kind;
    uint64_t index, offset;
    GLuint object;
    uint32_t buffer_start;
    GLenum type;

    if (loc >= PD_VERTEX_ATTRS || loc >= (unsigned)max)
      return decline("vertex attribute limit exceeded");

    at = &ext->attr[loc];
    if (at->buffer >= PD_VERTEX_ATTRS || at->format >= 56 || !formats[at->format].n)
      return decline("invalid vertex descriptor");

    layout = &ext->layout[at->buffer];
    b = &r->vbuf[at->buffer];
    n = formats[at->format].n, bytes = formats[at->format].bytes;
    kind = formats[at->format].kind;
    width = kind == 'A' || kind == 'B' ? 4 : n * bytes;
    index = layout->step == 0 ? 0 :
            layout->step == 2 ? ext->baseInstance + ((r->instances ? r->instances : 1) - 1) / (layout->rate ? layout->rate : 1) :
            vertex_max;
    if ((uint64_t)at->offset + index * layout->stride + width > b->size || layout->stride > INT32_MAX)
      return decline("vertex attribute reads outside its buffer");

    {
      uint32_t inner;
      struct glres *g = glres_use(b->off, b->size, &inner);

      if (!g)
        return decline("no room for a resident vertex buffer");
      object = g->obj;
      mesa.glBindBuffer(GL_ARRAY_BUFFER, object);
      buffer_start = inner;
    }

    type = kind == 'h' ? GL_HALF_FLOAT :
           kind == 'f' ? GL_FLOAT :
           kind == 'A' ? GL_INT_2_10_10_10_REV :
           kind == 'B' ? GL_UNSIGNED_INT_2_10_10_10_REV :
           kind == 's' || kind == 'S' ? (bytes == 1 ? GL_BYTE : bytes == 2 ? GL_SHORT : GL_INT) :
           bytes == 1 ? GL_UNSIGNED_BYTE : bytes == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
    offset = buffer_start + at->offset + (layout->step == 2 ? (uint64_t)ext->baseInstance * layout->stride : 0);

    if (reflect->vin[i].elem != 'f') {
      mesa.glVertexAttribIPointer(loc, n, type, layout->stride, (void *)(uintptr_t)offset);
    } else {
      mesa.glVertexAttribPointer(loc, kind == 'C' ? GL_BGRA : n, type,
                            kind == 'U' || kind == 'S' || kind == 'A' || kind == 'B' || kind == 'C', layout->stride,
                            (void *)(uintptr_t)offset);
    }

    mesa.glVertexAttribDivisor(loc, layout->step == 0 ? UINT32_MAX : layout->step == 2 ? (layout->rate ? layout->rate : 1) : 0);
    mesa.glEnableVertexAttribArray(loc);
  }

  return 0;
}

int pd_gl_draw(struct PDDrawRequest *r, uint8_t *base, uint32_t size) {
  static const GLenum primitive[] = { GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP };
  struct stage stages[2] = { 0 };
  GLuint program = 0, fbo = 0, texture = 0, vao = 0, indices = 0, buffers[2 * PD_DRAW_BUFS] = { 0 };
  unsigned nbuf = 0, ntex = 0, nattrs = 0;
  GLuint attribute_objects[32] = { 0 };
  GLuint tex_objects[64] = { 0 }, sampler_objects[64] = { 0 };
  uint8_t *pixels = 0;
  GLuint depth_object = 0;
  struct depth_pixel *depth_pixels = 0;
  int rc = PD_GL_FALLBACK, cached = 0, borrowed = 0;
  const struct PDDrawExt *ext = pd_draw_ext(r);
  struct cached_program *hit;
  struct gl_format target_format;
  size_t row, bytes;
  GLenum format, pixel_type, error;
  GLint linked;
  double vx, vy, vw, vh;
  unsigned mask;
  GLsizei instances;
  uint32_t index_start = 0;

  uint64_t tp = gl_now_us(), t_start = tp;

  pthread_mutex_lock(&mutex);
  if (start())
    goto done;

  reason[0] = 0;
  if (!mesa.eglMakeCurrent(display, surface, surface, context)) {
    decline("cannot bind OpenGL executor context");
    goto done;
  }

  while (mesa.glGetError() != GL_NO_ERROR) {
  }

  mesa.glPixelStorei(GL_PACK_ALIGNMENT, 1);
  mesa.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  mesa.glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

  if (!base || !r->tw || !r->th || r->tw > (unsigned)max_texture || r->th > (unsigned)max_texture ||
      r->tbpr < (uint64_t)r->tw * tex_bpp(r->tfmt) || !span(r->targetOff, (uint64_t)r->tbpr * r->th, size) ||
      !span(r->vmOff, r->vmSize, size) || !span(r->fmOff, r->fmSize, size)) {
    decline("invalid draw ranges or dimensions");
    goto done;
  }
  if (!r->fmSize) {
    decline("no fragment function");
    goto done;
  }

  if ((!color_format(r->tfmt).internal) || r->count > 0x7fffffffu || r->instances > 0x7fffffffu ||
      r->prim > PD_PRIM_TRIANGLE_STRIP) {
    decline("draw format or primitive is not supported yet");
    goto done;
  }

  for (unsigned i = 0; pd_draw_more(ext) && i < PD_DRAW_HIGH_TEXS; i++) {
    if (ext->ftexHigh[i].w || ext->vtexHigh[i].w || (i < 4 && ext->rtHigh[i].w)) {
      decline("texture slots past 15 and attachments past 3 are not supported yet");
      goto done;
    }
  }

  if (r->rt[1].w || r->rt[2].w || r->rt[3].w || (ext && (ext->raster & PD_RASTER_NOCOLOR))) {
    decline("extended raster state is not supported yet");
    goto done;
  }

  if (r->indexed && ((r->indexBytes != 2 && r->indexBytes != 4) ||
                     !span(r->indexOff, (uint64_t)r->count * r->indexBytes, size))) {
    decline("invalid index buffer");
    goto done;
  }

  for (unsigned i = 0; i < PD_DRAW_BUFS; i++) {
    if (!span(r->vbuf[i].off, r->vbuf[i].size, size) || !span(r->fbuf[i].off, r->fbuf[i].size, size)) {
      decline("Metal buffer outside the arena");
      goto done;
    }
  }

  for (unsigned i = 0; i < PD_DRAW_BUFS; i++) {
    if (gpu_newer && (overlaps_target(r->vbuf[i].off, r->vbuf[i].size) ||
                      overlaps_target(r->fbuf[i].off, r->fbuf[i].size))) {
      if (sync_target()) {
        rc = PD_ERR_BUFFER;
        goto done;
      }
    }
  }

  if (gpu_newer && r->indexed && overlaps_target(r->indexOff, r->count * r->indexBytes) && sync_target()) {
    rc = PD_ERR_BUFFER;
    goto done;
  }

  glprof.context += gl_now_us() - tp, tp = gl_now_us();
  glres_arena(base, size);
  hit = find_program(r, base);
  if (hit) {
    program = hit->program;
    cached = 1;
    for (unsigned i = 0; i < 2; i++) {
      stages[i].reflect = hit->reflect[i];
      stages[i].bindings = hit->bindings[i];
      memcpy(stages[i].lengths, hit->lengths[i], sizeof(stages[i].lengths));
    }
  } else {
    if (translate(&stages[0], base + r->vmOff, r->vmSize, r->vbuf, size, 0) ||
        translate(&stages[1], base + r->fmOff, r->fmSize, r->fbuf, size, 1))
      goto done;

    if (a2s_relocate(stages[1].words, &stages[1].reflect, &stages[0].reflect) != stages[1].reflect.nvar) {
      decline("fragment varyings do not match the vertex stage");
      goto done;
    }

    if (compile(&stages[0], &stages[1].reflect, 0, ext ? ext->vsamp : 0) || compile(&stages[1], 0, 1, r->samp))
      goto done;

    program = mesa.glCreateProgram();
    mesa.glAttachShader(program, stages[0].shader);
    mesa.glAttachShader(program, stages[1].shader);
    for (unsigned i = 0; i < 4; i++) {
      char output[32];

      snprintf(output, sizeof(output), "pd_color%u", i);
      mesa.glBindFragDataLocation(program, i, output);
    }

    for (unsigned i = 0; i < stages[0].reflect.nvin; i++) {
      char name[64];
      unsigned loc = stages[0].reflect.vin[i].location;

      snprintf(name, sizeof(name), "pd_attribute%u", loc);
      mesa.glBindAttribLocation(program, loc, name);
    }

    mesa.glLinkProgram(program);
    mesa.glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
      mesa.glGetProgramInfoLog(program, sizeof(reason), 0, reason);
      goto done;
    }

    mesa.glDetachShader(program, stages[0].shader);
    mesa.glDetachShader(program, stages[1].shader);
    cached = keep_program(program, stages, r, base);
  }

  glprof.program += gl_now_us() - tp, tp = gl_now_us();
  mesa.glUseProgram(program);
  mesa.glUniform1i(mesa.glGetUniformLocation(program, "SPIRV_Cross_BaseInstance"), ext ? ext->baseInstance : 0);
  mesa.glUniform1i(mesa.glGetUniformLocation(program, "SPIRV_Cross_BaseVertex"), ext ? ext->baseVertex : 0);
  if (bind_buffers(program, &stages[0], 0, r->vbuf, base, buffers, &nbuf) ||
      bind_buffers(program, &stages[1], 1, r->fbuf, base, buffers, &nbuf))
    goto done;

  glprof.buffers += gl_now_us() - tp, tp = gl_now_us();
  rc = bind_textures(program, &stages[0], ext ? ext->vtex : 0, ext ? ext->vtexLayout : 0, base, size, tex_objects,
                     sampler_objects, &ntex);
  if (!rc)
    rc = bind_textures(program, &stages[1], r->ftex, ext ? ext->ftexLayout : 0, base, size, tex_objects,
                       sampler_objects, &ntex);
  if (rc)
    goto done;

  glprof.textures += gl_now_us() - tp, tp = gl_now_us();
  rc = PD_GL_FALLBACK;
  mesa.glActiveTexture(GL_TEXTURE0 + ntex);
  target_format = color_format(r->tfmt);
  row = (size_t)r->tw * tex_bpp(r->tfmt), bytes = row * r->th;
  if (r->tbpr < row) {
    decline("render target pitch is too small");
    goto done;
  }

  format = target_format.format;
  pixel_type = target_format.type;
  borrowed = resident_mode && last_fbo && !cpu_newer && last_base == base && last_target == r->targetOff &&
             last_w == r->tw && last_h == r->th && last_pitch == r->tbpr && last_format == r->tfmt;
  if (borrowed) {
    fbo = last_fbo, texture = last_texture;
    mesa.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  } else {
    if (sync_target()) {
      rc = PD_ERR_BUFFER;
      goto done;
    }

    pixels = malloc(bytes);
    if (!pixels) {
      decline("out of memory staging render target");
      goto done;
    }

    for (unsigned y = 0; y < r->th; y++) {
      memcpy(pixels + (size_t)y * row, base + r->targetOff + (size_t)(r->th - 1 - y) * r->tbpr, row);
    }

    mesa.glGenTextures(1, &texture);
    mesa.glBindTexture(GL_TEXTURE_2D, texture);
    mesa.glTexImage2D(GL_TEXTURE_2D, 0, target_format.internal, r->tw, r->th, 0, format, pixel_type, pixels);
    mesa.glGenFramebuffers(1, &fbo);
    mesa.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    mesa.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
  }

  if (ext && ext->depth.w) {
    if (ext->depth.w != r->tw || ext->depth.h != r->th) {
      decline("attachment dimensions do not match");
      goto done;
    }

    rc = depth_upload(&ext->depth, base, size, &depth_object, &depth_pixels);
    if (rc)
      goto done;

    rc = PD_GL_FALLBACK;
  }

  if (mesa.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
    decline("incomplete OpenGL render target");
    goto done;
  }

  glprof.target += gl_now_us() - tp, tp = gl_now_us();
  mesa.glGenVertexArrays(1, &vao);
  mesa.glBindVertexArray(vao);
  if (bind_attributes(r, ext, &stages[0].reflect, base, attribute_objects, &nattrs))
    goto done;

  if (r->indexed) {
    struct glres *g = glres_use(r->indexOff, r->count * r->indexBytes, &index_start);

    if (!g) {
      decline("no room for a resident index buffer");
      goto done;
    }
    mesa.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->obj);
  }

  glprof.attrs += gl_now_us() - tp, tp = gl_now_us();
  vx = r->viewport[0], vy = r->viewport[1];
  vw = r->viewport[2], vh = r->viewport[3];
  if (vw <= 0 || vh <= 0) {
    vx = vy = 0;
    vw = r->tw, vh = r->th;
  }

  mesa.glViewport((GLint)vx, (GLint)(r->th - vy - vh), (GLsizei)vw, (GLsizei)vh);
  mesa.glDepthRange(r->viewport[4], r->viewport[5]);
  mesa.glDisable(GL_DEPTH_TEST);
  mesa.glDisable(GL_STENCIL_TEST);
  mesa.glDisable(GL_CULL_FACE);
  mesa.glDisable(GL_BLEND);
  mesa.glDisable(GL_SCISSOR_TEST);
  mesa.glDisable(GL_DITHER);
  if (r->tfmt == PD_FMT_BGRA8_SRGB || r->tfmt == PD_FMT_RGBA8_SRGB)
    mesa.glEnable(GL_FRAMEBUFFER_SRGB);
  else
    mesa.glDisable(GL_FRAMEBUFFER_SRGB);

  if (raster_state(r, ext))
    goto done;

  mesa.glProvokingVertex(GL_FIRST_VERTEX_CONVENTION);
  if (blend_state(r->blend, ext ? ext->blendColor : pd_blend_constant))
    goto done;

  mask = r->blend & PD_BLEND_KNOWN ? PD_BLEND_MASK(r->blend) : PD_MASK_ALL;
  mesa.glColorMask(!!(mask & PD_MASK_RED), !!(mask & PD_MASK_GREEN), !!(mask & PD_MASK_BLUE), !!(mask & PD_MASK_ALPHA));
  instances = r->instances ? r->instances : 1;
  if (r->indexed)
    mesa.glDrawElementsInstancedBaseVertex(primitive[r->prim], r->count, r->indexBytes == 4 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                                      (void *)(uintptr_t)index_start, instances, ext ? ext->baseVertex : 0);
  else
    mesa.glDrawArraysInstanced(primitive[r->prim], ext ? ext->firstVertex : 0, r->count, instances);

  error = mesa.glGetError();
  if (error != GL_NO_ERROR) {
    snprintf(reason, sizeof(reason), "OpenGL draw failed: 0x%04x", error);
    if (resident_mode)
      rc = PD_ERR_BUFFER;
    goto done;
  }

  glprof.draw += gl_now_us() - tp, tp = gl_now_us();
  if (depth_object)
    mesa.glReadPixels(0, 0, r->tw, r->th, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV, depth_pixels);

  if (!resident_mode)
    mesa.glReadPixels(0, 0, r->tw, r->th, format, pixel_type, pixels);

  // only a readback needs the GPU done: glReadPixels into client memory waits for it already
  if (depth_object || !resident_mode)
    mesa.glFinish();
  error = mesa.glGetError();
  if (error != GL_NO_ERROR) {
    snprintf(reason, sizeof(reason), "OpenGL readback failed: 0x%04x", error);
    if (resident_mode)
      rc = PD_ERR_BUFFER;
    goto done;
  }

  if (depth_object) {
    const struct PDDrawTex *t = &ext->depth;
    unsigned bpp = tex_bpp(t->fmt);

    for (unsigned y = 0; y < t->h; y++) {
      for (unsigned x = 0; x < t->w; x++) {
        struct depth_pixel *d = depth_pixels + (size_t)(t->h - 1 - y) * t->w + x;
        uint8_t *p = base + t->off + (size_t)y * t->bpr + x * bpp;

        if (pd_fmt_is_depth(t->fmt))
          pd_depth_store(t->fmt, p, d->depth);
        if (pd_fmt_has_stencil(t->fmt))
          pd_stencil_store(t->fmt, p, d->stencil);
      }
    }

    mesa.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
  }

  for (unsigned y = 0; !resident_mode && y < r->th; y++) {
    memcpy(base + r->targetOff + (size_t)y * r->tbpr, pixels + (size_t)(r->th - 1 - y) * row, row);
  }

  if (!borrowed && last_fbo)
    mesa.glDeleteFramebuffers(1, &last_fbo);
  if (!borrowed && last_texture)
    mesa.glDeleteTextures(1, &last_texture);

  last_fbo = fbo, last_texture = texture;
  last_target = r->targetOff, last_pitch = r->tbpr;
  last_w = r->tw, last_h = r->th;
  last_format = r->tfmt, last_base = base;
  gpu_newer = resident_mode, cpu_newer = 0;
  fbo = texture = 0;
  rc = 0;
  // copies of textures over the target's bytes are old now
  gltex_written(r->targetOff, (uint32_t)((uint64_t)r->tbpr * r->th));
  if (ext && ext->depth.w)
    gltex_written(ext->depth.off, ext->depth.bpr * ext->depth.h);
  glprof.finish += gl_now_us() - tp;
  glprof.draws++, glprof.total += gl_now_us() - t_start;

done:
  if (state > 0) {
    mesa.glBindVertexArray(0);
    mesa.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    mesa.glUseProgram(0);
    if (depth_object)
      mesa.glDeleteTextures(1, &depth_object);
    if (nattrs)
      mesa.glDeleteBuffers(nattrs, attribute_objects);
    if (indices)
      mesa.glDeleteBuffers(1, &indices);

    for (unsigned i = 0; i < ntex; i++)
      mesa.glBindSampler(i, 0);

    if (ntex) {
      mesa.glDeleteTextures(ntex, tex_objects);
      mesa.glDeleteSamplers(ntex, sampler_objects);
    }

    if (nbuf)
      mesa.glDeleteBuffers(nbuf, buffers);
    if (vao)
      mesa.glDeleteVertexArrays(1, &vao);
    if (fbo && !borrowed)
      mesa.glDeleteFramebuffers(1, &fbo);
    if (texture && !borrowed)
      mesa.glDeleteTextures(1, &texture);
    if (program && !cached)
      mesa.glDeleteProgram(program);

    for (unsigned i = 0; i < 2; i++) {
      if (stages[i].shader)
        mesa.glDeleteShader(stages[i].shader);
    }
  }

  if (display != EGL_NO_DISPLAY && context != EGL_NO_CONTEXT)
    mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

  free(depth_pixels);
  free(pixels);
  for (unsigned i = 0; i < 2; i++) {
    free(stages[i].words);
    free(stages[i].source);
  }

  pthread_mutex_unlock(&mutex);
  return rc;
}

int pd_gl_present(uint32_t target) {
  int rc = -1;
  int (*present)(void);

  pthread_mutex_lock(&mutex);
  if (state != 1 || !hardware || !last_fbo || target != last_target)
    goto done;

  present = (int (*)(void))dlsym(RTLD_DEFAULT, "pd_radeon_present");
  if (!present || !mesa.eglMakeCurrent(display, surface, surface, context))
    goto done;

  mesa.glBindFramebuffer(GL_FRAMEBUFFER, last_fbo);
  rc = present();
  mesa.glBindFramebuffer(GL_FRAMEBUFFER, 0);
  mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

done:
  pthread_mutex_unlock(&mutex);
  return rc;
}

static int read_present_target(void *destination, uint32_t pitch) {
  static int gpu_readback_checked;
  static int (*gpu_readback)(void *, unsigned);
  const char *read565;
  int packed565;
  size_t row;
  uint8_t *scratch;

  if (!destination || pitch < (uint64_t)last_w * 4 || (pitch & 3))
    return -1;

  read565 = getenv("AIRJITD_GL_READBACK_565");
  packed565 = read565 && !strcmp(read565, "1");
  mesa.glBindFramebuffer(GL_READ_FRAMEBUFFER, last_fbo);
  mesa.glPixelStorei(GL_PACK_ALIGNMENT, 1);

  // a gpu copy straight into the destination avoids cpu reads over the vram aperture
  if (!gpu_readback_checked) {
    const char *off;

    gpu_readback_checked = 1;
    off = getenv("AIRJITD_GL_CPU_READBACK");
    if (!off || strcmp(off, "1"))
      gpu_readback = (int (*)(void *, unsigned))dlsym(RTLD_DEFAULT, "pd_radeon_readback");
  }

  if (gpu_readback && !packed565 && gpu_readback(destination, pitch) == 0)
    return 0;

  if (packed565) {
    uint16_t *packed;
    int ok;

    row = (size_t)last_w * 2;
    packed = malloc(row * last_h);
    if (!packed)
      return -1;

    mesa.glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    mesa.glReadPixels(0, 0, last_w, last_h, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, packed);
    ok = mesa.glGetError() == GL_NO_ERROR;
    if (ok) {
      for (unsigned y = 0; y < last_h; y++) {
        uint8_t *dst = (uint8_t *)destination + (size_t)y * pitch;
        const uint16_t *src = (const uint16_t *)((const uint8_t *)packed + (size_t)(last_h - 1 - y) * row);

        for (unsigned x = 0; x < last_w; x++) {
          uint16_t v = src[x];
          unsigned blue = v & 31, green = (v >> 5) & 63, red = (v >> 11) & 31;
          uint32_t bgra = 0xff000000u | ((red << 3 | red >> 2) << 16) | ((green << 2 | green >> 4) << 8) |
                          (blue << 3 | blue >> 2);

          memcpy(dst + x * 4, &bgra, 4);
        }
      }
    }

    free(packed);
    return ok ? 0 : -1;
  }

  mesa.glPixelStorei(GL_PACK_ROW_LENGTH, (GLint)(pitch / 4));
  mesa.glReadPixels(0, 0, last_w, last_h, GL_BGRA, GL_UNSIGNED_BYTE, destination);
  mesa.glPixelStorei(GL_PACK_ROW_LENGTH, 0);
  if (mesa.glGetError() != GL_NO_ERROR)
    return -1;

  // gl rows start at the bottom, so flip in place with one row of scratch
  row = (size_t)last_w * 4;
  scratch = malloc(row);
  if (!scratch)
    return -1;

  for (unsigned y = 0; y < last_h / 2; y++) {
    uint8_t *top = (uint8_t *)destination + (size_t)y * pitch;
    uint8_t *bottom = (uint8_t *)destination + (size_t)(last_h - 1 - y) * pitch;

    memcpy(scratch, top, row);
    memcpy(top, bottom, row);
    memcpy(bottom, scratch, row);
  }

  free(scratch);
  return 0;
}

int pd_gl_present_copy(uint32_t off, void *destination, uint32_t pitch) {
  static int reported_present_state;
  int rc = 1, supported;

  pthread_mutex_lock(&mutex);
  supported = state == 1 && hardware && gpu_newer && !cpu_newer && last_fbo && off == last_target &&
              last_format == PD_FMT_BGRA8 && pitch >= (uint64_t)last_w * 4;
  if (!supported && !reported_present_state && getenv("INDIUM_PD_TRACE_PRESENT")) {
    fprintf(stderr,
            "pd-gl: direct present unavailable: state=%d hw=%d gpu_newer=%d cpu_newer=%d fbo=%u off=%08x target=%08x format=%u pitch=%u width=%u\n",
            state, hardware, gpu_newer, cpu_newer, last_fbo, off, last_target, last_format, pitch, last_w);
    reported_present_state = 1;
  }

  if (!supported)
    goto done;

  if (!mesa.eglMakeCurrent(display, surface, surface, context)) {
    rc = -1;
    goto done;
  }

  rc = read_present_target(destination, pitch) ? -1 : 0;
  mesa.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

done:
  pthread_mutex_unlock(&mutex);
  return rc;
}

static int decode_present_pixels(const void *source, void *destination, uint32_t pitch, uint32_t width,
                                 uint32_t height, int packed565) {
  size_t row;
  uint8_t *scratch;

  if (!source || !destination || pitch < (uint64_t)width * 4)
    return 0;

  if (packed565) {
    row = (size_t)width * 2;
    for (unsigned y = 0; y < height; y++) {
      uint8_t *dst = (uint8_t *)destination + (size_t)y * pitch;
      const uint16_t *src = (const uint16_t *)((const uint8_t *)source + (size_t)(height - 1 - y) * row);

      for (unsigned x = 0; x < width; x++) {
        uint16_t v = src[x];
        unsigned blue = v & 31, green = (v >> 5) & 63, red = (v >> 11) & 31;
        uint32_t bgra = 0xff000000u | ((red << 3 | red >> 2) << 16) | ((green << 2 | green >> 4) << 8) |
                        (blue << 3 | blue >> 2);

        memcpy(dst + x * 4, &bgra, 4);
      }
    }

    return 1;
  }

  row = (size_t)width * 4;
  scratch = malloc(row);
  if (!scratch)
    return 0;

  for (unsigned y = 0; y < height / 2; y++) {
    uint8_t *top = (uint8_t *)destination + (size_t)y * pitch;
    uint8_t *bottom = (uint8_t *)destination + (size_t)(height - 1 - y) * pitch;

    memcpy(scratch, top, row);
    memcpy(top, bottom, row);
    memcpy(bottom, scratch, row);
  }

  free(scratch);
  return 1;
}

int pd_gl_present_copy_async(uint32_t off, void *destination, uint32_t pitch, void **ready, uint32_t *ready_w,
                             uint32_t *ready_h) {
  int rc = 1, supported, packed565, index;
  const char *read565;
  size_t bytes;

  if (ready)
    *ready = NULL;
  if (ready_w)
    *ready_w = 0;
  if (ready_h)
    *ready_h = 0;

  pthread_mutex_lock(&mutex);
  supported = destination && state == 1 && hardware && gpu_newer && !cpu_newer && last_fbo && off == last_target &&
              last_format == PD_FMT_BGRA8 && pitch >= (uint64_t)last_w * 4;
  if (!supported && present_pending_pbo < 0)
    goto done;

  if (!mesa.eglMakeCurrent(display, surface, surface, context)) {
    rc = -1;
    goto done;
  }

  if (present_pending_pbo >= 0) {
    size_t pending_bytes;
    void *mapped;
    int ok;

    index = present_pending_pbo;
    mesa.glBindBuffer(GL_PIXEL_PACK_BUFFER, present_pbo[index]);
    pending_bytes = (size_t)present_pending_w * present_pending_h * (present_pending_565 ? 2 : 4);
    mapped = mesa.glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)pending_bytes, GL_MAP_READ_BIT);
    ok = mapped && decode_present_pixels(mapped, present_pending_pixels, present_pending_pitch, present_pending_w,
                                         present_pending_h, present_pending_565);
    if (mapped && mesa.glUnmapBuffer(GL_PIXEL_PACK_BUFFER) != GL_TRUE)
      ok = 0;

    mesa.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    if (ready)
      *ready = present_pending_pixels;
    if (ready_w)
      *ready_w = present_pending_w;
    if (ready_h)
      *ready_h = present_pending_h;

    present_pending_pbo = -1;
    present_pending_pixels = NULL;
    if (!ok) {
      rc = -1;
      goto detach;
    }
  }

  if (!supported) {
    rc = 1;
    goto detach;
  }

  read565 = getenv("AIRJITD_GL_READBACK_565");
  packed565 = read565 && !strcmp(read565, "1");
  bytes = (size_t)last_w * last_h * (packed565 ? 2 : 4);
  index = present_next_pbo;
  if (!present_pbo[index])
    mesa.glGenBuffers(1, &present_pbo[index]);

  mesa.glBindBuffer(GL_PIXEL_PACK_BUFFER, present_pbo[index]);
  if (present_pbo_size[index] < bytes) {
    mesa.glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)bytes, NULL, GL_STREAM_READ);
    present_pbo_size[index] = bytes;
  }

  while (mesa.glGetError() != GL_NO_ERROR) {
  }

  mesa.glBindFramebuffer(GL_READ_FRAMEBUFFER, last_fbo);
  mesa.glPixelStorei(GL_PACK_ALIGNMENT, 1);
  mesa.glPixelStorei(GL_PACK_ROW_LENGTH, 0);
  if (packed565)
    mesa.glReadPixels(0, 0, last_w, last_h, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, (void *)0);
  else
    mesa.glReadPixels(0, 0, last_w, last_h, GL_BGRA, GL_UNSIGNED_BYTE, (void *)0);

  mesa.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  mesa.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  if (mesa.glGetError() != GL_NO_ERROR) {
    rc = -1;
    goto detach;
  }

  present_pending_pbo = index;
  present_pending_pixels = destination;
  present_pending_pitch = pitch;
  present_pending_w = last_w;
  present_pending_h = last_h;
  present_pending_565 = packed565;
  present_next_pbo = 1 - index;
  rc = 2;

detach:
  mesa.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
  mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

done:
  pthread_mutex_unlock(&mutex);
  return rc;
}

int pd_gl_sync(uint32_t off, uint32_t len) {
  int rc = 0;

  pthread_mutex_lock(&mutex);
  if (gpu_newer && overlaps_target(off, len)) {
    if (!mesa.eglMakeCurrent(display, surface, surface, context)) {
      rc = -1;
    } else {
      rc = sync_target();
      mesa.glBindFramebuffer(GL_FRAMEBUFFER, 0);
      mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
  }

  pthread_mutex_unlock(&mutex);
  return rc;
}

void pd_gl_dirty(uint32_t off, uint32_t len) {
  pthread_mutex_lock(&mutex);
  glres_written(off, len);
  gltex_written(off, len);
  if (overlaps_target(off, len)) {
    cpu_newer = 1;
    gpu_newer = 0;
  }

  pthread_mutex_unlock(&mutex);
}

// a command buffer ended: the CPU may write shared memory before the next one, pages are asked about again
void pd_gl_finish(void) {
  static uint64_t last;
  uint64_t now = gl_now_us();

  pthread_mutex_lock(&mutex);
  gl_epoch++;
  pagemod_epoch();
  if (now - last >= 1000000) {
    fprintf(stderr, "AIRJITD: gl %llu draws %llu ms: context %llu program %llu buffers %llu textures %llu target %llu "
            "attributes %llu draw %llu readback/finish %llu; residents %llu new %llu evicted, %llu uploads %llu MB %llu ms; "
            "textures %llu hits %llu new %llu ms\n",
            (unsigned long long)glprof.draws, (unsigned long long)glprof.total / 1000,
            (unsigned long long)glprof.context / 1000, (unsigned long long)glprof.program / 1000,
            (unsigned long long)glprof.buffers / 1000, (unsigned long long)glprof.textures / 1000,
            (unsigned long long)glprof.target / 1000, (unsigned long long)glprof.attrs / 1000,
            (unsigned long long)glprof.draw / 1000, (unsigned long long)glprof.finish / 1000,
            (unsigned long long)glres_stats.created, (unsigned long long)glres_stats.evicted,
            (unsigned long long)glres_stats.uploads, (unsigned long long)(glres_stats.upload_bytes >> 20),
            (unsigned long long)glres_stats.upload_us / 1000, (unsigned long long)gltex_stats.hits,
            (unsigned long long)gltex_stats.misses, (unsigned long long)gltex_stats.upload_us / 1000);
    memset(&glprof, 0, sizeof(glprof)), memset(&glres_stats, 0, sizeof(glres_stats));
    memset(&gltex_stats, 0, sizeof(gltex_stats));
    last = now;
  }
  pthread_mutex_unlock(&mutex);
}

void pd_gl_set_resident(int on) {
  if (!on && pd_gl_sync(0, UINT32_MAX))
    return;

  pthread_mutex_lock(&mutex);
  resident_mode = !!on;
  pthread_mutex_unlock(&mutex);
}

int pd_gl_compute(struct PDComputeRequest *r, uint8_t *base, uint32_t size) {
  struct a2s_reflect reflect = { 0 };
  uint32_t *words = 0;
  size_t nwords = 0;
  struct pd_gl_bindings bindings = { 0 };
  char *source = 0;
  GLuint shader = 0, program = 0, buffer = 0;
  uint8_t *packed = 0;
  uint32_t lo = UINT32_MAX, hi = 0, length, inner[PD_CS_BUFS + 1] = { 0 };
  struct glres *res_of[PD_CS_BUFS] = { 0 }, *span_res = 0;
  int shared = 0;
  int rc = PD_GL_FALLBACK;
  uint64_t threads = 1;
  GLuint groups[3];
  GLint limit, ok, max_ssbo;
  GLint64 max_storage;
  struct a2s_options options = { .quantize_half = 1, .narrow_loads = 1, .quad_memory = 1, .kill_discard = 1 };
  const char *dump;

  pthread_mutex_lock(&mutex);
  if (start())
    goto done;

  if (!compute_supported) {
    decline("OpenGL compute requires version 4.3; using CPU on this device");
    goto done;
  }

  if (!mesa.eglMakeCurrent(display, surface, surface, context)) {
    decline("cannot bind OpenGL executor context");
    goto done;
  }

  while (mesa.glGetError() != GL_NO_ERROR) {
  }

  if (!span(r->mOff, r->mSize, size)) {
    decline("compute shader outside arena");
    goto done;
  }

  mesa.glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &limit);
  for (unsigned i = 0; i < 3; i++) {
    GLint axis, maxgroups;
    uint64_t g;

    mesa.glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, i, &axis);
    mesa.glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, i, &maxgroups);
    if (!r->tpg[i] || r->tpg[i] > (unsigned)axis || !r->grid[i] || r->grid[i] > UINT32_MAX) {
      decline("invalid compute dimensions");
      goto done;
    }

    threads *= r->tpg[i];
    g = r->threads ? (r->grid[i] + r->tpg[i] - 1) / r->tpg[i] : r->grid[i];
    if (g > (unsigned)maxgroups) {
      decline("compute grid exceeds device limit");
      goto done;
    }

    groups[i] = g;
  }

  if (threads > (unsigned)limit) {
    decline("compute group exceeds device limit");
    goto done;
  }

  if (a2s_translate(base + r->mOff, r->mSize, &options, &words, &nwords, &reflect, reason, sizeof(reason)))
    goto done;

  if (reflect.stage != A2S_KERNEL || reflect.quad_order || reflect.imageblock_bytes) {
    decline("unsupported compute workgroup layout");
    goto done;
  }

  for (unsigned i = 0; i < reflect.nres; i++) {
    const struct a2s_resource *res = &reflect.res[i];
    const struct PDDrawBuffer *b;

    if (res->kind != A2S_RES_BUFFER || res->metal >= PD_CS_BUFS) {
      decline("compute image resources require image binding support");
      goto done;
    }

    b = &r->buf[res->metal];
    if (!b->size || !span(b->off, b->size, size)) {
      decline("invalid compute buffer");
      goto done;
    }

    if (b->off < lo)
      lo = b->off;
    if (b->off + b->size > hi)
      hi = b->off + b->size;
  }

  if (lo == UINT32_MAX)
    lo = hi = 0;

  // buffers over shared bytes share one resident buffer, so a write through one is seen through the other
  length = hi - lo;
  mesa.glGetInteger64v(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &max_storage);
  for (unsigned i = 0; i < reflect.nres && !shared; i++) {
    for (unsigned j = i + 1; j < reflect.nres; j++) {
      const struct PDDrawBuffer *a = &r->buf[reflect.res[i].metal], *b = &r->buf[reflect.res[j].metal];

      if (a->off < b->off + b->size && b->off < a->off + a->size)
        shared = 1;
    }
  }
  if (shared && (length > (uint64_t)max_storage)) {
    decline("compute buffer span exceeds device limit");
    goto done;
  }

  if (sync_target()) {
    rc = PD_ERR_BUFFER;
    goto done;
  }

  if (pd_glsl_source(words, nwords, &reflect, 0, 2, r->samp, &bindings, r, &source, reason, sizeof(reason)))
    goto done;

  dump = getenv("AIRJITD_GL_DUMP");
  if (dump && *dump) {
    char path[1024];
    FILE *f;

    snprintf(path, sizeof(path), "%s/compute.glsl", dump);
    f = fopen(path, "w");
    if (f) {
      fputs(source, f);
      fclose(f);
    }
  }

  shader = mesa.glCreateShader(GL_COMPUTE_SHADER);
  mesa.glShaderSource(shader, 1, (const GLchar *const *)&source, 0);
  mesa.glCompileShader(shader);
  mesa.glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    mesa.glGetShaderInfoLog(shader, sizeof(reason), 0, reason);
    goto done;
  }

  program = mesa.glCreateProgram();
  mesa.glAttachShader(program, shader);
  mesa.glLinkProgram(program);
  mesa.glGetProgramiv(program, GL_LINK_STATUS, &ok);
  if (!ok) {
    mesa.glGetProgramInfoLog(program, sizeof(reason), 0, reason);
    goto done;
  }

  mesa.glUseProgram(program);
  glres_arena(base, size);
  mesa.glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &max_ssbo);
  if (shared && !(span_res = glres_use(lo, length, &inner[PD_CS_BUFS]))) {
    decline("no room for a resident compute buffer");
    goto done;
  }
  for (unsigned i = 0; i < reflect.nres; i++) {
    unsigned m = reflect.res[i].metal;

    if (shared) {
      res_of[m] = span_res, inner[m] = inner[PD_CS_BUFS] + r->buf[m].off - lo;
    } else if (!(res_of[m] = glres_use(r->buf[m].off, r->buf[m].size, &inner[m]))) {
      decline("no room for a resident compute buffer");
      goto done;
    }
  }

  for (unsigned i = 0; i < reflect.nres; i++) {
    char name[96];
    GLuint index;

    snprintf(name, sizeof(name), "PDStage2Buffer%u", reflect.res[i].binding);
    index = mesa.glGetProgramResourceIndex(program, GL_SHADER_STORAGE_BLOCK, name);
    if (index == GL_INVALID_INDEX)
      continue;

    if (i >= (unsigned)max_ssbo) {
      decline("compute buffer binding limit");
      goto done;
    }

    mesa.glShaderStorageBlockBinding(program, index, i);
    mesa.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, res_of[reflect.res[i].metal]->obj);
  }

  for (unsigned i = 0; i < reflect.npc; i++) {
    uint32_t value = 0;
    const struct a2s_pc *p = &reflect.pc[i];
    char name[96];

    if (p->kind == A2S_PC_BUFFER_OFFSET) {
      value = p->metal < PD_CS_BUFS ? inner[p->metal] : 0;
    } else {
      unsigned axis = p->kind - A2S_PC_GRID_X;
      uint64_t v = r->threads ? r->grid[axis] : r->grid[axis] * r->tpg[axis];

      if (v > UINT32_MAX) {
        decline("compute grid overflow");
        goto done;
      }

      value = v;
    }

    snprintf(name, sizeof(name), "pd_stage2_push.word%u", i);
    mesa.glUniform1ui(mesa.glGetUniformLocation(program, name), value);
  }

  if (mesa.glGetError() != GL_NO_ERROR) {
    decline("compute binding failed");
    goto done;
  }

  mesa.glDispatchCompute(groups[0], groups[1], groups[2]);
  mesa.glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT);

  // what it wrote comes back (glGetBufferSubData waits for the dispatch), nothing else does
  for (unsigned i = 0; i < reflect.nres; i++) {
    if (reflect.res[i].access & A2S_WRITE) {
      const struct PDDrawBuffer *b = &r->buf[reflect.res[i].metal];

      glres_read_back(res_of[reflect.res[i].metal], b->off, b->size);
      if (mesa.glGetError() != GL_NO_ERROR) {
        decline("compute execution/readback failed");
        goto done;
      }
      if (overlaps_target(b->off, b->size)) {
        cpu_newer = 1;
        gpu_newer = 0;
      }
    }
  }

  rc = 0;

done:
  if (state > 0) {
    mesa.glUseProgram(0);
    if (buffer)
      mesa.glDeleteBuffers(1, &buffer);
    if (program)
      mesa.glDeleteProgram(program);
    if (shader)
      mesa.glDeleteShader(shader);
  }

  if (display != EGL_NO_DISPLAY && context != EGL_NO_CONTEXT)
    mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

  free(source);
  free(words);
  free(packed);
  pthread_mutex_unlock(&mutex);
  return rc;
}

int pd_gl_clear(const struct PDDrawTex *t, const float color[4], uint8_t *base, uint32_t size) {
  int rc = 0;
  GLuint fbo = 0, texture = 0;
  int borrowed = 0;
  struct gl_format format;

  pthread_mutex_lock(&mutex);
  if (!resident_mode || !pd_gl_enabled() || start() || !base || !t->w || !t->h || t->w > (unsigned)max_texture ||
      t->h > (unsigned)max_texture || pd_fmt_is_int(t->fmt) || t->bpr < (uint64_t)t->w * tex_bpp(t->fmt) ||
      !span(t->off, (uint64_t)t->bpr * t->h, size))
    goto done;

  format = color_format(t->fmt);
  if (!format.internal || !mesa.eglMakeCurrent(display, surface, surface, context))
    goto done;

  while (mesa.glGetError() != GL_NO_ERROR) {
  }

  borrowed = last_fbo && last_target == t->off && last_w == t->w && last_h == t->h && last_pitch == t->bpr &&
             last_format == t->fmt && last_base == base;
  if (borrowed) {
    fbo = last_fbo, texture = last_texture;
  } else {
    if (sync_target())
      goto done;

    mesa.glActiveTexture(GL_TEXTURE0);
    mesa.glGenTextures(1, &texture);
    mesa.glBindTexture(GL_TEXTURE_2D, texture);
    mesa.glTexImage2D(GL_TEXTURE_2D, 0, format.internal, t->w, t->h, 0, format.format, format.type, 0);
    mesa.glGenFramebuffers(1, &fbo);
    mesa.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    mesa.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
  }

  mesa.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  if (mesa.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    goto done;

  mesa.glDisable(GL_SCISSOR_TEST);
  mesa.glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  if (t->fmt == PD_FMT_BGRA8_SRGB || t->fmt == PD_FMT_RGBA8_SRGB)
    mesa.glEnable(GL_FRAMEBUFFER_SRGB);
  else
    mesa.glDisable(GL_FRAMEBUFFER_SRGB);

  mesa.glClearBufferfv(GL_COLOR, 0, color);
  mesa.glFinish();
  if (mesa.glGetError() != GL_NO_ERROR)
    goto done;

  if (!borrowed && last_fbo)
    mesa.glDeleteFramebuffers(1, &last_fbo);
  if (!borrowed && last_texture)
    mesa.glDeleteTextures(1, &last_texture);

  last_fbo = fbo, last_texture = texture;
  last_target = t->off, last_pitch = t->bpr;
  last_w = t->w, last_h = t->h;
  last_format = t->fmt, last_base = base;
  gpu_newer = 1, cpu_newer = 0;
  fbo = texture = 0;
  rc = 1;

done:
  if (state > 0) {
    mesa.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (fbo && !borrowed)
      mesa.glDeleteFramebuffers(1, &fbo);
    if (texture && !borrowed)
      mesa.glDeleteTextures(1, &texture);
  }

  if (display != EGL_NO_DISPLAY && context != EGL_NO_CONTEXT)
    mesa.eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

  pthread_mutex_unlock(&mutex);
  return rc;
}
