// pdnvgl.c - direct NVIDIA R580 EGL/GL compositor daemon under elftrans
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _GNU_SOURCE
#include "pdnvgl_proto.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

typedef int32_t EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLSurface;
typedef void *EGLContext;
typedef void *EGLDeviceEXT;
typedef void *EGLImageKHR;
typedef void *EGLClientBuffer;
typedef void (*__eglMustCastToProperFunctionPointerType)(void);

typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef int GLint;
typedef unsigned int GLuint;
typedef int GLsizei;
typedef float GLfloat;
typedef char GLchar;
typedef intptr_t GLsizeiptr;
typedef intptr_t GLintptr;

#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_NO_IMAGE_KHR ((EGLImageKHR)0)
#define EGL_NONE 0x3038
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_BIT 0x0008
#define EGL_OPENGL_API 0x30A2
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_EXTENSIONS 0x3055
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#define EGL_CONTEXT_OPENGL_PROFILE_MASK 0x30FD
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT 0x00000001
#define EGL_PLATFORM_DEVICE_EXT 0x313F
#define EGL_LINUX_DMA_BUF_EXT 0x3270
#define EGL_LINUX_DRM_FOURCC_EXT 0x3271
#define EGL_DMA_BUF_PLANE0_FD_EXT 0x3272
#define EGL_DMA_BUF_PLANE0_OFFSET_EXT 0x3273
#define EGL_DMA_BUF_PLANE0_PITCH_EXT 0x3274
#define DRM_FORMAT_XRGB8888 0x34325258u

#define GL_NO_ERROR 0
#define GL_FALSE 0
#define GL_TRUE 1
#define GL_TRIANGLE_STRIP 0x0005
#define GL_ONE 1
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_DEPTH_TEST 0x0B71
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_TEXTURE_2D 0x0DE1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_FLOAT 0x1406
#define GL_RED 0x1903
#define GL_RGBA 0x1908
#define GL_BGRA 0x80E1
#define GL_RGBA8 0x8058
#define GL_R8 0x8229
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE1 0x84C1
#define GL_ARRAY_BUFFER 0x8892
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_STREAM_DRAW 0x88E0
#define GL_STREAM_READ 0x88E1
#define GL_MAP_READ_BIT 0x0001
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5

/* EGL/GL function pointers loaded from libEGL.so.1 */
static __eglMustCastToProperFunctionPointerType (*p_eglGetProcAddress)(const char *);
static EGLBoolean (*p_eglInitialize)(EGLDisplay, EGLint *, EGLint *);
static EGLBoolean (*p_eglBindAPI)(EGLenum);
static EGLBoolean (*p_eglChooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *);
static EGLSurface (*p_eglCreatePbufferSurface)(EGLDisplay, EGLConfig, const EGLint *);
static EGLContext (*p_eglCreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
static EGLBoolean (*p_eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
static const char *(*p_eglQueryString)(EGLDisplay, EGLint);
static EGLint (*p_eglGetError)(void);
static EGLBoolean (*p_eglQueryDevicesEXT)(EGLint, EGLDeviceEXT *, EGLint *);
static EGLDisplay (*p_eglGetPlatformDisplayEXT)(EGLenum, void *, const EGLint *);
static EGLImageKHR (*p_eglCreateImageKHR)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *);
static EGLBoolean (*p_eglDestroyImageKHR)(EGLDisplay, EGLImageKHR);
static void (*p_glEGLImageTargetRenderbufferStorageOES)(GLenum, void *);

static const unsigned char *(*p_glGetString)(GLenum);
static GLenum (*p_glGetError)(void);
static void (*p_glViewport)(GLint, GLint, GLsizei, GLsizei);
static void (*p_glScissor)(GLint, GLint, GLsizei, GLsizei);
static void (*p_glEnable)(GLenum);
static void (*p_glDisable)(GLenum);
static void (*p_glBlendFunc)(GLenum, GLenum);
static void (*p_glPixelStorei)(GLenum, GLint);
static void (*p_glGenTextures)(GLsizei, GLuint *);
static void (*p_glDeleteTextures)(GLsizei, const GLuint *);
static void (*p_glBindTexture)(GLenum, GLuint);
static void (*p_glActiveTexture)(GLenum);
static void (*p_glTexParameteri)(GLenum, GLenum, GLint);
static void (*p_glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
static void (*p_glTexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
static void (*p_glGenFramebuffers)(GLsizei, GLuint *);
static void (*p_glDeleteFramebuffers)(GLsizei, const GLuint *);
static void (*p_glBindFramebuffer)(GLenum, GLuint);
static void (*p_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
static void (*p_glFramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint);
static GLenum (*p_glCheckFramebufferStatus)(GLenum);
static void (*p_glGenRenderbuffers)(GLsizei, GLuint *);
static void (*p_glDeleteRenderbuffers)(GLsizei, const GLuint *);
static void (*p_glBindRenderbuffer)(GLenum, GLuint);
static void (*p_glBlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static void (*p_glReadBuffer)(GLenum);
static void (*p_glReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
static void (*p_glGenBuffers)(GLsizei, GLuint *);
static void (*p_glDeleteBuffers)(GLsizei, const GLuint *);
static void (*p_glBindBuffer)(GLenum, GLuint);
static void (*p_glBufferData)(GLenum, GLsizeiptr, const void *, GLenum);
static void *(*p_glMapBufferRange)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
static GLboolean (*p_glUnmapBuffer)(GLenum);
static void (*p_glGenVertexArrays)(GLsizei, GLuint *);
static void (*p_glBindVertexArray)(GLuint);
static void (*p_glEnableVertexAttribArray)(GLuint);
static void (*p_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
static GLuint (*p_glCreateShader)(GLenum);
static void (*p_glDeleteShader)(GLuint);
static void (*p_glShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
static void (*p_glCompileShader)(GLuint);
static void (*p_glGetShaderiv)(GLuint, GLenum, GLint *);
static GLuint (*p_glCreateProgram)(void);
static void (*p_glAttachShader)(GLuint, GLuint);
static void (*p_glBindAttribLocation)(GLuint, GLuint, const GLchar *);
static void (*p_glLinkProgram)(GLuint);
static void (*p_glGetProgramiv)(GLuint, GLenum, GLint *);
static void (*p_glUseProgram)(GLuint);
static GLint (*p_glGetUniformLocation)(GLuint, const GLchar *);
static void (*p_glUniform1i)(GLint, GLint);
static void (*p_glUniform1f)(GLint, GLfloat);
static void (*p_glUniform2f)(GLint, GLfloat, GLfloat);
static void (*p_glUniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
static void (*p_glDrawArrays)(GLenum, GLint, GLsizei);
static void (*p_glFinish)(void);
static void (*p_glFlush)(void);

#define MAX_TARGETS 8
#define MAX_TEXS 64
#define MAX_MASKS 16

struct nv_target {
	uint32_t id;
	uint32_t width, height;
	GLuint tex, fbo;
};

struct nv_tex {
	uint32_t id;
	uint32_t width, height;
	GLuint tex;
};

struct nv_mask {
	uint32_t id;
	uint32_t width, height;
	GLuint tex;
};

struct nv_state {
	EGLDisplay dpy;
	EGLSurface surf;
	EGLContext ctx;
	char renderer[128];
	bool has_dmabuf;

	GLuint prog, vao, vbo;
	GLint u_image, u_mask, u_tint, u_textured, u_force_opaque, u_masked, u_mask_rect, u_target_height;
	GLuint blur_prog;
	GLint blur_dir;
	GLuint blur_tex[2], blur_fbo[2];
	int blur_w, blur_h;

	struct nv_target targets[MAX_TARGETS];
	struct nv_target *cur_target;
	struct nv_tex texs[MAX_TEXS];
	struct nv_mask masks[MAX_MASKS];

	GLuint readback_tex, readback_fbo;
	uint32_t readback_w, readback_h;
	bool readback_new;
	GLuint pack_buf;
	size_t pack_size;

	EGLImageKHR scanout_img[2];
	GLuint scanout_rb[2], scanout_fbo[2];
	int scanout_count;
	uint32_t scanout_w, scanout_h;

	uint8_t *shm;
	size_t shm_size;
};

static const char vertex_src[] =
	"#version 150\n"
	"in vec2 position; in vec2 texcoord; out vec2 uv;\n"
	"void main(){ uv=texcoord; gl_Position=vec4(position,0,1); }\n";

static const char fragment_src[] =
	"#version 150\n"
	"in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform sampler2D mask;\n"
	"uniform vec4 tint; uniform int textured; uniform int force_opaque;\n"
	"uniform int masked; uniform vec4 mask_rect; uniform float target_height;\n"
	"void main(){ pixel=textured!=0 ? texture(image,uv)*tint : tint;"
	" if(force_opaque!=0) pixel.a=1.0;"
	" if(masked!=0) pixel*=texture(mask,(vec2(gl_FragCoord.x,target_height-gl_FragCoord.y)-mask_rect.xy)/mask_rect.zw).r; }\n";

static const char blur_src[] =
	"#version 150\n"
	"in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform vec2 dir;\n"
	"void main(){ vec4 c=texture(image,uv)*0.2270270270;\n"
	" c+=(texture(image,uv+dir*1.3846153846)+texture(image,uv-dir*1.3846153846))*0.3162162162;\n"
	" c+=(texture(image,uv+dir*3.2307692308)+texture(image,uv-dir*3.2307692308))*0.0702702703;\n"
	" pixel=c; }\n";

static bool load_procs(void)
{
	void *h = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
	if (!h) {
		fprintf(stderr, "pdnvgl: dlopen libEGL.so.1: %s\n", dlerror());
		return false;
	}
#define E(fn) if (!(p_##fn = dlsym(h, #fn))) { fprintf(stderr, "pdnvgl: missing %s\n", #fn); return false; }
	E(eglGetProcAddress) E(eglInitialize) E(eglBindAPI) E(eglChooseConfig)
	E(eglCreatePbufferSurface) E(eglCreateContext) E(eglMakeCurrent)
	E(eglQueryString) E(eglGetError)
#undef E
#define G(fn) if (!(p_##fn = (void *)p_eglGetProcAddress(#fn))) { fprintf(stderr, "pdnvgl: missing %s\n", #fn); return false; }
	G(eglQueryDevicesEXT) G(eglGetPlatformDisplayEXT)
	G(glGetString) G(glGetError) G(glViewport) G(glScissor) G(glEnable) G(glDisable)
	G(glBlendFunc) G(glPixelStorei) G(glGenTextures) G(glDeleteTextures) G(glBindTexture)
	G(glActiveTexture) G(glTexParameteri) G(glTexImage2D) G(glTexSubImage2D)
	G(glGenFramebuffers) G(glDeleteFramebuffers) G(glBindFramebuffer)
	G(glFramebufferTexture2D) G(glFramebufferRenderbuffer) G(glCheckFramebufferStatus)
	G(glGenRenderbuffers) G(glDeleteRenderbuffers) G(glBindRenderbuffer)
	G(glBlitFramebuffer) G(glReadBuffer) G(glReadPixels)
	G(glGenBuffers) G(glDeleteBuffers) G(glBindBuffer) G(glBufferData)
	G(glMapBufferRange) G(glUnmapBuffer)
	G(glGenVertexArrays) G(glBindVertexArray) G(glEnableVertexAttribArray) G(glVertexAttribPointer)
	G(glCreateShader) G(glDeleteShader) G(glShaderSource) G(glCompileShader) G(glGetShaderiv)
	G(glCreateProgram) G(glAttachShader) G(glBindAttribLocation) G(glLinkProgram) G(glGetProgramiv)
	G(glUseProgram) G(glGetUniformLocation) G(glUniform1i) G(glUniform1f) G(glUniform2f) G(glUniform4f)
	G(glDrawArrays) G(glFinish) G(glFlush)
#undef G
	p_eglCreateImageKHR = (void *)p_eglGetProcAddress("eglCreateImageKHR");
	p_eglDestroyImageKHR = (void *)p_eglGetProcAddress("eglDestroyImageKHR");
	p_glEGLImageTargetRenderbufferStorageOES = (void *)p_eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
	return true;
}

static GLuint compile_shader(GLenum kind, const char *src)
{
	GLuint sh = p_glCreateShader(kind);
	GLint ok = 0;
	p_glShaderSource(sh, 1, &src, NULL);
	p_glCompileShader(sh);
	p_glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		p_glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static bool init_gl(struct nv_state *s)
{
	EGLDeviceEXT devs[8];
	EGLint ndev = 0;
	if (!p_eglQueryDevicesEXT(8, devs, &ndev) || ndev < 1) {
		fprintf(stderr, "pdnvgl: eglQueryDevicesEXT failed\n");
		return false;
	}
	s->dpy = p_eglGetPlatformDisplayEXT(EGL_PLATFORM_DEVICE_EXT, devs[0], NULL);
	EGLint maj = 0, min = 0;
	if (!s->dpy || !p_eglInitialize(s->dpy, &maj, &min)) {
		fprintf(stderr, "pdnvgl: eglInitialize failed 0x%x\n", p_eglGetError());
		return false;
	}
	const char *ext = p_eglQueryString(s->dpy, EGL_EXTENSIONS);
	s->has_dmabuf = ext && strstr(ext, "EGL_EXT_image_dma_buf_import") &&
	                p_eglCreateImageKHR && p_eglDestroyImageKHR &&
	                p_glEGLImageTargetRenderbufferStorageOES;
	p_eglBindAPI(EGL_OPENGL_API);
	EGLint cfg_attr[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
	EGLConfig cfg = NULL;
	EGLint ncfg = 0;
	if (!p_eglChooseConfig(s->dpy, cfg_attr, &cfg, 1, &ncfg) || ncfg < 1) {
		fprintf(stderr, "pdnvgl: eglChooseConfig failed\n");
		return false;
	}
	EGLint pb_attr[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
	s->surf = p_eglCreatePbufferSurface(s->dpy, cfg, pb_attr);
	EGLint ctx_attr[] = {
		EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2,
		EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE
	};
	s->ctx = p_eglCreateContext(s->dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
	if (!s->surf || !s->ctx || !p_eglMakeCurrent(s->dpy, s->surf, s->surf, s->ctx)) {
		fprintf(stderr, "pdnvgl: context init failed 0x%x\n", p_eglGetError());
		return false;
	}
	const char *rname = (const char *)p_glGetString(GL_RENDERER);
	snprintf(s->renderer, sizeof(s->renderer), "%s", rname ? rname : "NVIDIA EGL");

	GLuint vs = compile_shader(GL_VERTEX_SHADER, vertex_src);
	GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fragment_src);
	if (!vs || !fs) return false;
	s->prog = p_glCreateProgram();
	p_glAttachShader(s->prog, vs);
	p_glAttachShader(s->prog, fs);
	p_glBindAttribLocation(s->prog, 0, "position");
	p_glBindAttribLocation(s->prog, 1, "texcoord");
	p_glLinkProgram(s->prog);
	p_glDeleteShader(vs);
	p_glDeleteShader(fs);
	GLint ok = 0;
	p_glGetProgramiv(s->prog, GL_LINK_STATUS, &ok);
	if (!ok) return false;

	s->u_image = p_glGetUniformLocation(s->prog, "image");
	s->u_mask = p_glGetUniformLocation(s->prog, "mask");
	s->u_tint = p_glGetUniformLocation(s->prog, "tint");
	s->u_textured = p_glGetUniformLocation(s->prog, "textured");
	s->u_force_opaque = p_glGetUniformLocation(s->prog, "force_opaque");
	s->u_masked = p_glGetUniformLocation(s->prog, "masked");
	s->u_mask_rect = p_glGetUniformLocation(s->prog, "mask_rect");
	s->u_target_height = p_glGetUniformLocation(s->prog, "target_height");
	p_glUseProgram(s->prog);
	p_glUniform1i(s->u_image, 0);
	p_glUniform1i(s->u_mask, 1);

	vs = compile_shader(GL_VERTEX_SHADER, vertex_src);
	fs = compile_shader(GL_FRAGMENT_SHADER, blur_src);
	if (!vs || !fs) return false;
	s->blur_prog = p_glCreateProgram();
	p_glAttachShader(s->blur_prog, vs);
	p_glAttachShader(s->blur_prog, fs);
	p_glBindAttribLocation(s->blur_prog, 0, "position");
	p_glBindAttribLocation(s->blur_prog, 1, "texcoord");
	p_glLinkProgram(s->blur_prog);
	p_glDeleteShader(vs);
	p_glDeleteShader(fs);
	p_glGetProgramiv(s->blur_prog, GL_LINK_STATUS, &ok);
	if (!ok) return false;
	s->blur_dir = p_glGetUniformLocation(s->blur_prog, "dir");
	p_glUseProgram(s->blur_prog);
	p_glUniform1i(p_glGetUniformLocation(s->blur_prog, "image"), 0);

	p_glGenVertexArrays(1, &s->vao);
	p_glBindVertexArray(s->vao);
	p_glGenBuffers(1, &s->vbo);
	p_glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
	p_glEnableVertexAttribArray(0);
	p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
	p_glEnableVertexAttribArray(1);
	p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)(2 * sizeof(float)));
	p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	p_glDisable(GL_DEPTH_TEST);
	fprintf(stderr, "pdnvgl: ready on %s (%s), dmabuf=%d\n",
	        s->renderer, (const char *)p_glGetString(GL_VERSION), s->has_dmabuf);
	return true;
}

static struct nv_target *get_target(struct nv_state *s, uint32_t id, uint32_t w, uint32_t h)
{
	struct nv_target *slot = NULL;
	for (int i = 0; i < MAX_TARGETS; i++) {
		if (s->targets[i].id == id) { slot = &s->targets[i]; break; }
		if (!slot && s->targets[i].id == 0) slot = &s->targets[i];
	}
	if (!slot) slot = &s->targets[0];
	if (slot->id == id && slot->width == w && slot->height == h && slot->fbo)
		return slot;
	if (slot->fbo) p_glDeleteFramebuffers(1, &slot->fbo);
	if (slot->tex) p_glDeleteTextures(1, &slot->tex);
	p_glGenTextures(1, &slot->tex);
	p_glBindTexture(GL_TEXTURE_2D, slot->tex);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
	p_glGenFramebuffers(1, &slot->fbo);
	p_glBindFramebuffer(GL_FRAMEBUFFER, slot->fbo);
	p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, slot->tex, 0);
	slot->id = id;
	slot->width = w;
	slot->height = h;
	return slot;
}

static struct nv_target *find_target(struct nv_state *s, uint32_t id)
{
	for (int i = 0; i < MAX_TARGETS; i++)
		if (s->targets[i].id == id && s->targets[i].fbo)
			return &s->targets[i];
	return NULL;
}

static struct nv_tex *find_tex(struct nv_state *s, uint32_t id, bool create)
{
	struct nv_tex *empty = NULL;
	for (int i = 0; i < MAX_TEXS; i++) {
		if (s->texs[i].id == id) return &s->texs[i];
		if (!empty && s->texs[i].id == 0) empty = &s->texs[i];
	}
	if (!create || !empty) return NULL;
	empty->id = id;
	return empty;
}

static struct nv_mask *find_mask(struct nv_state *s, uint32_t id, bool create)
{
	struct nv_mask *empty = NULL;
	for (int i = 0; i < MAX_MASKS; i++) {
		if (s->masks[i].id == id) return &s->masks[i];
		if (!empty && s->masks[i].id == 0) empty = &s->masks[i];
	}
	if (!create) return NULL;
	if (!empty) empty = &s->masks[0];
	empty->id = id;
	return empty;
}

static void draw_quad(struct nv_state *s, GLuint fbo, int tw, int th,
                      int x, int y, int w, int h,
                      float u0, float v0, float u1, float v1,
                      GLuint tex, uint32_t color, bool opaque, bool blend,
                      bool masked, GLuint mask_tex, int mx, int my, int mw, int mh)
{
	if (w <= 0 || h <= 0 || tw <= 0 || th <= 0) return;
	float x0 = 2.f * x / tw - 1.f, x1 = 2.f * (x + w) / tw - 1.f;
	float y0 = 1.f - 2.f * y / th, y1 = 1.f - 2.f * (y + h) / th;
	float verts[] = { x0, y0, u0, v0, x0, y1, u0, v1, x1, y0, u1, v0, x1, y1, u1, v1 };

	p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	p_glViewport(0, 0, tw, th);
	p_glUseProgram(s->prog);
	p_glUniform1i(s->u_textured, tex != 0);
	p_glUniform1i(s->u_force_opaque, opaque ? 1 : 0);
	p_glUniform1i(s->u_masked, masked ? 1 : 0);
	p_glUniform1f(s->u_target_height, (float)th);
	p_glUniform4f(s->u_tint, ((color >> 16) & 255) / 255.f, ((color >> 8) & 255) / 255.f,
	              (color & 255) / 255.f, (color >> 24) / 255.f);
	if (masked) {
		p_glUniform4f(s->u_mask_rect, (float)mx, (float)my, (float)mw, (float)mh);
		p_glActiveTexture(GL_TEXTURE1);
		p_glBindTexture(GL_TEXTURE_2D, mask_tex);
	}
	p_glActiveTexture(GL_TEXTURE0);
	p_glBindTexture(GL_TEXTURE_2D, tex);
	p_glBindVertexArray(s->vao);
	p_glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
	p_glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
	if (blend) {
		p_glEnable(GL_BLEND);
		p_glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		p_glDisable(GL_BLEND);
	}
	p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static bool ensure_blur_scratch(struct nv_state *s, int sw, int sh)
{
	if (s->blur_fbo[0] && sw <= s->blur_w && sh <= s->blur_h)
		return true;
	int nw = sw > s->blur_w ? sw : s->blur_w;
	int nh = sh > s->blur_h ? sh : s->blur_h;
	for (int i = 0; i < 2; i++) {
		if (s->blur_fbo[i]) p_glDeleteFramebuffers(1, &s->blur_fbo[i]);
		if (s->blur_tex[i]) p_glDeleteTextures(1, &s->blur_tex[i]);
		p_glGenTextures(1, &s->blur_tex[i]);
		p_glBindTexture(GL_TEXTURE_2D, s->blur_tex[i]);
		p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, nw, nh, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
		p_glGenFramebuffers(1, &s->blur_fbo[i]);
		p_glBindFramebuffer(GL_FRAMEBUFFER, s->blur_fbo[i]);
		p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->blur_tex[i], 0);
	}
	s->blur_w = nw;
	s->blur_h = nh;
	return true;
}

static void blur_quad(struct nv_state *s, GLuint fbo, int tw, int th,
                      int x, int y, int w, int h,
                      float u0, float v0, float u1, float v1, GLuint tex)
{
	float x0 = 2.f * x / tw - 1.f, x1 = 2.f * (x + w) / tw - 1.f;
	float y0 = 1.f - 2.f * y / th, y1 = 1.f - 2.f * (y + h) / th;
	float verts[] = { x0, y0, u0, v0, x0, y1, u0, v1, x1, y0, u1, v0, x1, y1, u1, v1 };
	p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	p_glViewport(0, 0, tw, th);
	p_glActiveTexture(GL_TEXTURE0);
	p_glBindTexture(GL_TEXTURE_2D, tex);
	p_glBindVertexArray(s->vao);
	p_glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
	p_glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
	p_glDisable(GL_BLEND);
	p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void drop_scanout(struct nv_state *s)
{
	for (int i = 0; i < s->scanout_count; i++) {
		if (s->scanout_fbo[i]) p_glDeleteFramebuffers(1, &s->scanout_fbo[i]);
		if (s->scanout_rb[i]) p_glDeleteRenderbuffers(1, &s->scanout_rb[i]);
		if (s->scanout_img[i]) p_eglDestroyImageKHR(s->dpy, s->scanout_img[i]);
		s->scanout_fbo[i] = 0;
		s->scanout_rb[i] = 0;
		s->scanout_img[i] = EGL_NO_IMAGE_KHR;
	}
	s->scanout_count = 0;
}

static bool import_scanout(struct nv_state *s, const int *fds, int count, uint32_t w, uint32_t h, uint32_t pitch)
{
	if (!s->has_dmabuf || count < 1 || count > 2) return false;
	drop_scanout(s);
	for (int i = 0; i < count; i++) {
		EGLint attrs[] = {
			EGL_WIDTH, (EGLint)w, EGL_HEIGHT, (EGLint)h,
			EGL_LINUX_DRM_FOURCC_EXT, (EGLint)DRM_FORMAT_XRGB8888,
			EGL_DMA_BUF_PLANE0_FD_EXT, fds[i],
			EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
			EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)pitch,
			EGL_NONE
		};
		s->scanout_img[i] = p_eglCreateImageKHR(s->dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
		if (s->scanout_img[i] == EGL_NO_IMAGE_KHR) {
			fprintf(stderr, "pdnvgl: scanout dmabuf %d import failed 0x%x\n", i, p_eglGetError());
			drop_scanout(s);
			return false;
		}
		p_glGenRenderbuffers(1, &s->scanout_rb[i]);
		p_glBindRenderbuffer(GL_RENDERBUFFER, s->scanout_rb[i]);
		p_glEGLImageTargetRenderbufferStorageOES(GL_RENDERBUFFER, s->scanout_img[i]);
		p_glGenFramebuffers(1, &s->scanout_fbo[i]);
		p_glBindFramebuffer(GL_FRAMEBUFFER, s->scanout_fbo[i]);
		p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s->scanout_rb[i]);
		if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
			fprintf(stderr, "pdnvgl: scanout fbo %d incomplete\n", i);
			drop_scanout(s);
			return false;
		}
		s->scanout_count = i + 1;
	}
	s->scanout_w = w;
	s->scanout_h = h;
	fprintf(stderr, "pdnvgl: imported %d scanout dmabufs (%ux%u pitch %u)\n", count, w, h, pitch);
	return true;
}

static bool do_present(struct nv_state *s, const struct pdnvgl_cmd_present *p, const struct pdnvgl_rect *boxes, bool scanout)
{
	struct nv_target *t = find_target(s, p->target_id);
	if (!t) return false;
	int w = (int)t->width, h = (int)t->height;
	GLuint dst = 0;

	if (scanout) {
		if ((int)p->index_or_offset < 0 || (int)p->index_or_offset >= s->scanout_count)
			return false;
		dst = s->scanout_fbo[p->index_or_offset];
	} else {
		if (!s->readback_fbo || s->readback_w != t->width || s->readback_h != t->height) {
			if (s->readback_fbo) p_glDeleteFramebuffers(1, &s->readback_fbo);
			if (s->readback_tex) p_glDeleteTextures(1, &s->readback_tex);
			p_glGenTextures(1, &s->readback_tex);
			p_glBindTexture(GL_TEXTURE_2D, s->readback_tex);
			p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
			p_glGenFramebuffers(1, &s->readback_fbo);
			p_glBindFramebuffer(GL_FRAMEBUFFER, s->readback_fbo);
			p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->readback_tex, 0);
			if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
				return false;
			s->readback_w = t->width;
			s->readback_h = t->height;
			s->readback_new = true;
		}
		dst = s->readback_fbo;
	}

	int x1 = 0, y1 = 0, x2 = w, y2 = h;
	bool use_damage = !p->whole && (scanout || !s->readback_new) && p->nboxes > 0;
	if (use_damage) {
		x1 = w; y1 = h; x2 = 0; y2 = 0;
		for (uint32_t i = 0; i < p->nboxes; i++) {
			if (boxes[i].x1 < x1) x1 = boxes[i].x1;
			if (boxes[i].y1 < y1) y1 = boxes[i].y1;
			if (boxes[i].x2 > x2) x2 = boxes[i].x2;
			if (boxes[i].y2 > y2) y2 = boxes[i].y2;
		}
		if (x1 < 0) x1 = 0;
		if (y1 < 0) y1 = 0;
		if (x2 > w) x2 = w;
		if (y2 > h) y2 = h;
	}
	if (!scanout) s->readback_new = false;

	if (x2 > x1 && y2 > y1) {
		p_glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
		p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst);
		/* flip Y so scanout/readback rows run top-down */
		p_glBlitFramebuffer(x1, h - y2, x2, h - y1, x1, y2, x2, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		if (p->has_cursor) {
			struct nv_tex *ct = find_tex(s, p->cursor_tex_id, false);
			if (ct && ct->tex) {
				draw_quad(s, dst, w, h, p->cx, h - p->cy - (int)p->ch, (int)p->cw, (int)p->ch,
				          0.f, 1.f, 1.f, 0.f, ct->tex, 0xffffffffu, false, true,
				          false, 0, 0, 0, 0, 0);
			}
		}
		if (scanout) {
			p_glFinish();
		} else {
			if (!s->shm) return false;
			p_glBindFramebuffer(GL_READ_FRAMEBUFFER, s->readback_fbo);
			p_glReadBuffer(GL_COLOR_ATTACHMENT0);
			if (!s->pack_buf) p_glGenBuffers(1, &s->pack_buf);
			p_glBindBuffer(GL_PIXEL_PACK_BUFFER, s->pack_buf);

			struct pdnvgl_rect whole_box = { x1, y1, x2, y2 };
			const struct pdnvgl_rect *rlist = use_damage ? boxes : &whole_box;
			uint32_t rcount = use_damage ? p->nboxes : 1;
			size_t dst_pitch = (size_t)w * 4;
			size_t base_off = p->index_or_offset;

			for (uint32_t b = 0; b < rcount; b++) {
				int bx1 = rlist[b].x1 < x1 ? x1 : rlist[b].x1;
				int by1 = rlist[b].y1 < y1 ? y1 : rlist[b].y1;
				int bx2 = rlist[b].x2 > x2 ? x2 : rlist[b].x2;
				int by2 = rlist[b].y2 > y2 ? y2 : rlist[b].y2;
				if (bx2 <= bx1 || by2 <= by1) continue;
				size_t row = (size_t)(bx2 - bx1) * 4;
				size_t sz = row * (size_t)(by2 - by1);
				if (base_off + (size_t)by2 * dst_pitch > s->shm_size) break;
				if (sz > s->pack_size) {
					p_glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)sz, NULL, GL_STREAM_READ);
					s->pack_size = sz;
				}
				p_glReadPixels(bx1, by1, bx2 - bx1, by2 - by1, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
				const uint8_t *src = p_glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)sz, GL_MAP_READ_BIT);
				if (!src) {
					p_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
					return false;
				}
				for (int y = by1; y < by2; y++) {
					memcpy(s->shm + base_off + (size_t)y * dst_pitch + (size_t)bx1 * 4,
					       src + (size_t)(y - by1) * row, row);
				}
				p_glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
			}
			p_glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
		}
	}
	return p_glGetError() == GL_NO_ERROR;
}

static int exec_frame(struct nv_state *s, const uint8_t *buf, size_t len)
{
	size_t off = 0;
	while (off + sizeof(struct pdnvgl_cmd_hdr) <= len) {
		const struct pdnvgl_cmd_hdr *h = (const struct pdnvgl_cmd_hdr *)(buf + off);
		if (h->size < sizeof(*h) || off + h->size > len) return -1;
		switch (h->cmd) {
		case PDNVGL_CMD_SET_TARGET: {
			const struct pdnvgl_cmd_set_target *c = (const void *)h;
			s->cur_target = get_target(s, c->target_id, c->width, c->height);
			break;
		}
		case PDNVGL_CMD_UPLOAD_TEX: {
			const struct pdnvgl_cmd_upload_tex *c = (const void *)h;
			struct nv_tex *t = find_tex(s, c->tex_id, true);
			if (!t || !s->shm) break;
			if (!t->tex) {
				p_glGenTextures(1, &t->tex);
				p_glBindTexture(GL_TEXTURE_2D, t->tex);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			} else {
				p_glBindTexture(GL_TEXTURE_2D, t->tex);
			}
			p_glPixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)(c->pitch / 4));
			if (c->full_alloc || t->width != c->width || t->height != c->height) {
				if ((size_t)c->shm_offset + (size_t)c->pitch * c->height <= s->shm_size) {
					p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)c->width, (GLsizei)c->height,
					               0, GL_BGRA, GL_UNSIGNED_BYTE, s->shm + c->shm_offset);
					t->width = c->width;
					t->height = c->height;
				}
			} else if (c->w > 0 && c->h > 0) {
				if ((size_t)c->shm_offset + (size_t)c->pitch * (size_t)c->h <= s->shm_size) {
					p_glTexSubImage2D(GL_TEXTURE_2D, 0, c->x, c->y, c->w, c->h,
					                  GL_BGRA, GL_UNSIGNED_BYTE, s->shm + c->shm_offset);
				}
			}
			p_glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
			break;
		}
		case PDNVGL_CMD_UPLOAD_MASK: {
			const struct pdnvgl_cmd_upload_mask *c = (const void *)h;
			struct nv_mask *m = find_mask(s, c->mask_id, true);
			if (!m || !s->shm) break;
			if (!m->tex) {
				p_glGenTextures(1, &m->tex);
				p_glBindTexture(GL_TEXTURE_2D, m->tex);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			} else {
				p_glBindTexture(GL_TEXTURE_2D, m->tex);
			}
			if ((size_t)c->shm_offset + (size_t)c->stride * c->height <= s->shm_size) {
				p_glPixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)c->stride);
				p_glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, (GLsizei)c->width, (GLsizei)c->height,
				               0, GL_RED, GL_UNSIGNED_BYTE, s->shm + c->shm_offset);
				p_glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
				m->width = c->width;
				m->height = c->height;
			}
			break;
		}
		case PDNVGL_CMD_DESTROY_TEX: {
			const struct pdnvgl_cmd_destroy_tex *c = (const void *)h;
			struct nv_tex *t = find_tex(s, c->tex_id, false);
			if (t) {
				if (t->tex) p_glDeleteTextures(1, &t->tex);
				memset(t, 0, sizeof(*t));
			}
			break;
		}
		case PDNVGL_CMD_FILL: {
			const struct pdnvgl_cmd_fill *c = (const void *)h;
			if (s->cur_target)
				draw_quad(s, s->cur_target->fbo, (int)s->cur_target->width, (int)s->cur_target->height,
				          c->x, c->y, c->w, c->h, 0, 0, 0, 0, 0, c->color, false, false,
				          false, 0, 0, 0, 0, 0);
			break;
		}
		case PDNVGL_CMD_FILL_MASK: {
			const struct pdnvgl_cmd_fill_mask *c = (const void *)h;
			struct nv_mask *m = find_mask(s, c->mask_id, false);
			if (s->cur_target && m && m->tex)
				draw_quad(s, s->cur_target->fbo, (int)s->cur_target->width, (int)s->cur_target->height,
				          c->x, c->y, c->w, c->h, 0, 0, 0, 0, 0, c->color, false, true,
				          true, m->tex, c->mx, c->my, c->mw, c->mh);
			break;
		}
		case PDNVGL_CMD_BLIT: {
			const struct pdnvgl_cmd_blit *c = (const void *)h;
			struct nv_tex *t = find_tex(s, c->tex_id, false);
			if (s->cur_target && t && t->tex && t->width && t->height) {
				float u0 = (float)c->sx / t->width, v0 = (float)c->sy / t->height;
				float u1 = (float)(c->sx + c->sw) / t->width, v1 = (float)(c->sy + c->sh) / t->height;
				draw_quad(s, s->cur_target->fbo, (int)s->cur_target->width, (int)s->cur_target->height,
				          c->dx, c->dy, c->dw, c->dh, u0, v0, u1, v1, t->tex, 0xffffffffu,
				          c->opaque != 0, c->blend != 0, false, 0, 0, 0, 0, 0);
			}
			break;
		}
		case PDNVGL_CMD_BLIT_MASK: {
			const struct pdnvgl_cmd_blit_mask *c = (const void *)h;
			struct nv_tex *t = find_tex(s, c->tex_id, false);
			struct nv_mask *m = find_mask(s, c->mask_id, false);
			if (s->cur_target && t && t->tex && m && m->tex && t->width && t->height) {
				float u0 = (float)c->sx / t->width, v0 = (float)c->sy / t->height;
				float u1 = (float)(c->sx + c->sw) / t->width, v1 = (float)(c->sy + c->sh) / t->height;
				draw_quad(s, s->cur_target->fbo, (int)s->cur_target->width, (int)s->cur_target->height,
				          c->dx, c->dy, c->dw, c->dh, u0, v0, u1, v1, t->tex, 0xffffffffu,
				          c->opaque != 0, true, true, m->tex, c->mx, c->my, c->mw, c->mh);
			}
			break;
		}
		case PDNVGL_CMD_BLUR: {
			const struct pdnvgl_cmd_blur *c = (const void *)h;
			const struct pdnvgl_rect *boxes = (const struct pdnvgl_rect *)(c + 1);
			if (s->cur_target && c->nboxes > 0) {
				int tw = (int)s->cur_target->width, th = (int)s->cur_target->height;
				int x0 = c->ex1 - (int)c->radius, y0 = c->ey1 - (int)c->radius;
				int x1 = c->ex2 + (int)c->radius, y1 = c->ey2 + (int)c->radius;
				if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
				if (x1 > tw) x1 = tw; if (y1 > th) y1 = th;
				int bw = x1 - x0, bh = y1 - y0;
				int sw = (bw + 1) / 2, sh = (bh + 1) / 2;
				if (bw > 0 && bh > 0 && ensure_blur_scratch(s, sw, sh)) {
					float spread = c->radius / 8.f;
					p_glDisable(GL_SCISSOR_TEST);
					p_glUseProgram(s->blur_prog);
					p_glUniform2f(s->blur_dir, 0, 0);
					blur_quad(s, s->blur_fbo[0], s->blur_w, s->blur_h, 0, 0, sw, sh,
					          (float)x0 / tw, 1.f - (float)y0 / th, (float)x1 / tw, 1.f - (float)y1 / th,
					          s->cur_target->tex);
					for (int pass = 0; pass < 2; pass++) {
						p_glUniform2f(s->blur_dir, spread / s->blur_w, 0);
						blur_quad(s, s->blur_fbo[1], s->blur_w, s->blur_h, 0, 0, sw, sh,
						          0, 1, (float)sw / s->blur_w, 1.f - (float)sh / s->blur_h, s->blur_tex[0]);
						p_glUniform2f(s->blur_dir, 0, spread / s->blur_h);
						blur_quad(s, s->blur_fbo[0], s->blur_w, s->blur_h, 0, 0, sw, sh,
						          0, 1, (float)sw / s->blur_w, 1.f - (float)sh / s->blur_h, s->blur_tex[1]);
					}
					p_glUniform2f(s->blur_dir, 0, 0);
					p_glEnable(GL_SCISSOR_TEST);
					for (uint32_t i = 0; i < c->nboxes; i++) {
						p_glScissor(boxes[i].x1, th - boxes[i].y2,
						            boxes[i].x2 - boxes[i].x1, boxes[i].y2 - boxes[i].y1);
						blur_quad(s, s->cur_target->fbo, tw, th, x0, y0, bw, bh,
						          0, 1, (float)sw / s->blur_w, 1.f - (float)sh / s->blur_h, s->blur_tex[0]);
					}
					p_glDisable(GL_SCISSOR_TEST);
					p_glUseProgram(s->prog);
				}
			}
			break;
		}
		case PDNVGL_CMD_PRESENT_SCANOUT:
		case PDNVGL_CMD_PRESENT_READBACK: {
			const struct pdnvgl_cmd_present *p = (const void *)h;
			const struct pdnvgl_rect *boxes = (const struct pdnvgl_rect *)(p + 1);
			if (!do_present(s, p, boxes, h->cmd == PDNVGL_CMD_PRESENT_SCANOUT))
				return -1;
			break;
		}
		}
		off += h->size;
	}
	return 0;
}

static bool read_exact(int fd, void *buf, size_t n)
{
	uint8_t *p = buf;
	while (n > 0) {
		ssize_t r = read(fd, p, n);
		if (r <= 0) {
			if (r < 0 && errno == EINTR) continue;
			return false;
		}
		p += r;
		n -= (size_t)r;
	}
	return true;
}

static bool write_exact(int fd, const void *buf, size_t n)
{
	const uint8_t *p = buf;
	while (n > 0) {
		ssize_t r = write(fd, p, n);
		if (r <= 0) {
			if (r < 0 && errno == EINTR) continue;
			return false;
		}
		p += r;
		n -= (size_t)r;
	}
	return true;
}

static void reset_client(struct nv_state *s)
{
	drop_scanout(s);
	for (int i = 0; i < MAX_TEXS; i++) {
		if (s->texs[i].tex) p_glDeleteTextures(1, &s->texs[i].tex);
		memset(&s->texs[i], 0, sizeof(s->texs[i]));
	}
	for (int i = 0; i < MAX_MASKS; i++) {
		if (s->masks[i].tex) p_glDeleteTextures(1, &s->masks[i].tex);
		memset(&s->masks[i], 0, sizeof(s->masks[i]));
	}
	if (s->shm) {
		munmap(s->shm, s->shm_size);
		s->shm = NULL;
		s->shm_size = 0;
	}
	s->cur_target = NULL;
	s->readback_new = true;
}

static void serve_client(struct nv_state *s, int cfd)
{
	uint8_t *frame_buf = NULL;
	size_t frame_cap = 0;
	struct pdnvgl_req req;

	while (read_exact(cfd, &req, sizeof(req))) {
		if (req.magic != PDNVGL_MAGIC) break;
		switch (req.op) {
		case PDNVGL_OP_HELLO: {
			struct pdnvgl_hello_rep rep;
			memset(&rep, 0, sizeof(rep));
			rep.hdr.status = 0;
			rep.hdr.flags = s->has_dmabuf ? PDNVGL_FLAG_DMABUF : 0;
			rep.hdr.value = PDNVGL_VERSION;
			snprintf(rep.renderer, sizeof(rep.renderer), "%s", s->renderer);
			if (!write_exact(cfd, &rep, sizeof(rep))) goto done;
			break;
		}
		case PDNVGL_OP_OPEN_SHM: {
			struct pdnvgl_open_shm msg;
			struct pdnvgl_rep rep = { -1, 0, 0, 0 };
			if (req.payload_bytes != sizeof(msg) || !read_exact(cfd, &msg, sizeof(msg))) goto done;
			msg.path[sizeof(msg.path) - 1] = 0;
			if (s->shm) { munmap(s->shm, s->shm_size); s->shm = NULL; s->shm_size = 0; }
			int fd = open(msg.path, O_RDWR);
			if (fd >= 0) {
				void *p = mmap(NULL, (size_t)msg.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
				close(fd);
				if (p != MAP_FAILED) {
					s->shm = p;
					s->shm_size = (size_t)msg.size;
					rep.status = 0;
				}
			}
			if (!write_exact(cfd, &rep, sizeof(rep))) goto done;
			break;
		}
		case PDNVGL_OP_SET_SCANOUT_DMABUFS: {
			struct pdnvgl_set_scanout msg;
			struct pdnvgl_rep rep = { -1, 0, 0, 0 };
			int fds[2] = { -1, -1 };
			int nfds = 0;
			if (req.payload_bytes != sizeof(msg)) goto done;
			struct iovec iov = { &msg, sizeof(msg) };
			char cbuf[CMSG_SPACE(sizeof(int) * 2)];
			struct msghdr mh;
			memset(&mh, 0, sizeof(mh));
			mh.msg_iov = &iov;
			mh.msg_iovlen = 1;
			mh.msg_control = cbuf;
			mh.msg_controllen = sizeof(cbuf);
			ssize_t n = recvmsg(cfd, &mh, MSG_WAITALL);
			if (n != (ssize_t)sizeof(msg)) goto done;
			for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm)) {
				if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
					size_t got = (cm->cmsg_len - CMSG_LEN(0)) / sizeof(int);
					if (got > 2) got = 2;
					memcpy(fds, CMSG_DATA(cm), got * sizeof(int));
					nfds = (int)got;
				}
			}
			if (nfds == (int)msg.count && import_scanout(s, fds, nfds, msg.width, msg.height, msg.pitch))
				rep.status = 0;
			for (int i = 0; i < nfds; i++)
				if (fds[i] >= 0) close(fds[i]);
			if (!write_exact(cfd, &rep, sizeof(rep))) goto done;
			break;
		}
		case PDNVGL_OP_FRAME: {
			struct pdnvgl_rep rep = { 0, 0, 0, 0 };
			if (req.payload_bytes > 16 * 1024 * 1024) goto done;
			if (req.payload_bytes > frame_cap) {
				uint8_t *nb = realloc(frame_buf, req.payload_bytes);
				if (!nb) goto done;
				frame_buf = nb;
				frame_cap = req.payload_bytes;
			}
			if (req.payload_bytes && !read_exact(cfd, frame_buf, req.payload_bytes)) goto done;
			rep.status = exec_frame(s, frame_buf, req.payload_bytes);
			if (!write_exact(cfd, &rep, sizeof(rep))) goto done;
			break;
		}
		default:
			goto done;
		}
	}
done:
	free(frame_buf);
	reset_client(s);
}

int main(int argc, char **argv)
{
	const char *sock_path = getenv("PDNVGL_SOCK");
	if (!sock_path || !*sock_path) sock_path = PDNVGL_DEFAULT_SOCK;
	bool daemon_mode = (argc > 1 && !strcmp(argv[1], "--daemon"));

	signal(SIGPIPE, SIG_IGN);
	if (!load_procs()) return 1;
	struct nv_state s;
	memset(&s, 0, sizeof(s));
	if (!init_gl(&s)) return 1;
	if (!daemon_mode) {
		printf("pdnvgl: %s (%s) dmabuf=%d\n", s.renderer, (const char *)p_glGetString(GL_VERSION), s.has_dmabuf);
		return 0;
	}

	unlink(sock_path);
	int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (lfd < 0) { perror("pdnvgl: socket"); return 1; }
	struct sockaddr_un un;
	memset(&un, 0, sizeof(un));
	un.sun_family = AF_UNIX;
	snprintf(un.sun_path, sizeof(un.sun_path), "%s", sock_path);
	if (bind(lfd, (struct sockaddr *)&un, sizeof(un)) < 0) {
		perror("pdnvgl: bind");
		return 1;
	}
	chmod(sock_path, 0666);
	if (listen(lfd, 4) < 0) {
		perror("pdnvgl: listen");
		return 1;
	}
	fprintf(stderr, "pdnvgl: listening on %s\n", sock_path);
	for (;;) {
		int cfd = accept(lfd, NULL, NULL);
		if (cfd < 0) {
			if (errno == EINTR) continue;
			break;
		}
		serve_client(&s, cfd);
		close(cfd);
	}
	return 0;
}
