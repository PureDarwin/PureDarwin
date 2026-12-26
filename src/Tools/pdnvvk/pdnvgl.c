// pdnvgl.c - direct NVIDIA R580 EGL/GL compositor daemon under elftrans
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include "pdnvgl_proto.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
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
#include <unistd.h>
#include <vulkan/vulkan.h>

typedef int32_t EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLSurface;
typedef void *EGLContext;
typedef void *EGLDeviceEXT;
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
typedef uint64_t GLuint64;

#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_NONE 0x3038
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_BIT 0x0008
#define EGL_OPENGL_API 0x30A2
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#define EGL_CONTEXT_OPENGL_PROFILE_MASK 0x30FD
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT 0x00000001
#define EGL_PLATFORM_DEVICE_EXT 0x313F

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
#define GL_EXTENSIONS 0x1F03
#define GL_NUM_EXTENSIONS 0x821D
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
#define GL_TEXTURE_TILING_EXT 0x9580
#define GL_DEDICATED_MEMORY_OBJECT_EXT 0x9581
#define GL_OPTIMAL_TILING_EXT 0x9584
#define GL_HANDLE_TYPE_OPAQUE_FD_EXT 0x9586
#define GL_LAYOUT_COLOR_ATTACHMENT_EXT 0x958E
#define GL_LAYOUT_TRANSFER_SRC_EXT 0x9592
#define GL_NUM_DEVICE_UUIDS_EXT 0x9596
#define GL_DEVICE_UUID_EXT 0x9597
#define GL_UUID_SIZE_EXT 16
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
static EGLint (*p_eglGetError)(void);
static EGLBoolean (*p_eglQueryDevicesEXT)(EGLint, EGLDeviceEXT *, EGLint *);
static EGLDisplay (*p_eglGetPlatformDisplayEXT)(EGLenum, void *, const EGLint *);

static const unsigned char *(*p_glGetString)(GLenum);
static const unsigned char *(*p_glGetStringi)(GLenum, GLuint);
static void (*p_glGetIntegerv)(GLenum, GLint *);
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
static void (*p_glGetUnsignedBytei_vEXT)(GLenum, GLuint, unsigned char *);
static void (*p_glCreateMemoryObjectsEXT)(GLsizei, GLuint *);
static void (*p_glDeleteMemoryObjectsEXT)(GLsizei, const GLuint *);
static void (*p_glMemoryObjectParameterivEXT)(GLuint, GLenum, const GLint *);
static void (*p_glImportMemoryFdEXT)(GLuint, GLuint64, GLenum, GLint);
static void (*p_glTexStorageMem2DEXT)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLuint, GLuint64);
static void (*p_glGenSemaphoresEXT)(GLsizei, GLuint *);
static void (*p_glDeleteSemaphoresEXT)(GLsizei, const GLuint *);
static void (*p_glImportSemaphoreFdEXT)(GLuint, GLenum, GLint);
static void (*p_glWaitSemaphoreEXT)(GLuint, GLuint, const GLuint *, GLuint, const GLuint *, const GLenum *);
static void (*p_glSignalSemaphoreEXT)(GLuint, GLuint, const GLuint *, GLuint, const GLuint *, const GLenum *);

#define MAX_TARGETS 8
#define MAX_TEXS 128
#define MAX_MASKS 16
#define VK_SCANOUT_SLOTS 2
#define MAX_SCANOUT_RECTS 256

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
	GLint u_image, u_mask, u_tint, u_textured, u_force_opaque, u_masked, u_mask_rect, u_target_height, u_swap_rb;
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

	/* Persistent Vulkan context and per-client scanout interop */
	bool has_gl_mem_fd;
	bool has_gl_sem_fd;
	bool vk_init_tried;
	bool vk_ok;
	bool vk_has_mod;
	bool vk_has_sem_fd;
	bool vk_sem_ok;
	bool vk_stg_dedicated;
	void *vk_lib;
	PFN_vkGetInstanceProcAddr p_vkGetInstanceProcAddr;
	VkInstance vk_inst;
	VkPhysicalDevice vk_pd;
	VkPhysicalDeviceMemoryProperties vk_mp;
	uint32_t vk_qfam;
	VkDevice vk_dev;
	VkQueue vk_queue;
	VkCommandPool vk_pool;
	VkCommandBuffer vk_cmd;
	VkFence vk_fence;

	PFN_vkDestroyInstance p_vkDestroyInstance;
	PFN_vkGetDeviceProcAddr p_vkGetDeviceProcAddr;
	PFN_vkDestroyDevice p_vkDestroyDevice;
	PFN_vkGetDeviceQueue p_vkGetDeviceQueue;
	PFN_vkCreateCommandPool p_vkCreateCommandPool;
	PFN_vkDestroyCommandPool p_vkDestroyCommandPool;
	PFN_vkAllocateCommandBuffers p_vkAllocateCommandBuffers;
	PFN_vkResetCommandBuffer p_vkResetCommandBuffer;
	PFN_vkBeginCommandBuffer p_vkBeginCommandBuffer;
	PFN_vkEndCommandBuffer p_vkEndCommandBuffer;
	PFN_vkQueueSubmit p_vkQueueSubmit;
	PFN_vkCreateFence p_vkCreateFence;
	PFN_vkDestroyFence p_vkDestroyFence;
	PFN_vkWaitForFences p_vkWaitForFences;
	PFN_vkResetFences p_vkResetFences;
	PFN_vkDeviceWaitIdle p_vkDeviceWaitIdle;
	PFN_vkCreateImage p_vkCreateImage;
	PFN_vkDestroyImage p_vkDestroyImage;
	PFN_vkGetImageMemoryRequirements p_vkGetImageMemoryRequirements;
	PFN_vkBindImageMemory p_vkBindImageMemory;
	PFN_vkCreateBuffer p_vkCreateBuffer;
	PFN_vkDestroyBuffer p_vkDestroyBuffer;
	PFN_vkGetBufferMemoryRequirements p_vkGetBufferMemoryRequirements;
	PFN_vkBindBufferMemory p_vkBindBufferMemory;
	PFN_vkAllocateMemory p_vkAllocateMemory;
	PFN_vkFreeMemory p_vkFreeMemory;
	PFN_vkGetMemoryFdKHR p_vkGetMemoryFdKHR;
	PFN_vkGetMemoryFdPropertiesKHR p_vkGetMemoryFdPropertiesKHR;
	PFN_vkCreateSemaphore p_vkCreateSemaphore;
	PFN_vkDestroySemaphore p_vkDestroySemaphore;
	PFN_vkGetSemaphoreFdKHR p_vkGetSemaphoreFdKHR;
	PFN_vkCmdPipelineBarrier p_vkCmdPipelineBarrier;
	PFN_vkCmdCopyImageToBuffer p_vkCmdCopyImageToBuffer;

	VkBuffer vk_scanout_buf[VK_SCANOUT_SLOTS];
	VkDeviceMemory vk_scanout_mem[VK_SCANOUT_SLOTS];
	VkImage vk_stg_img;
	VkDeviceMemory vk_stg_mem;
	GLuint gl_stg_mem, gl_stg_tex, scanout_fbo;
	VkSemaphore vk_gl_sem, vk_done_sem;
	GLuint gl_vk_sem, gl_done_sem;
	int scanout_count;
	uint32_t scanout_w, scanout_h, scanout_pitch;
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
	"uniform int masked; uniform vec4 mask_rect; uniform float target_height; uniform int swap_rb;\n"
	"void main(){ pixel=textured!=0 ? texture(image,uv)*tint : tint;"
	" if(force_opaque!=0) pixel.a=1.0;"
	" if(masked!=0) pixel*=texture(mask,(vec2(gl_FragCoord.x,target_height-gl_FragCoord.y)-mask_rect.xy)/mask_rect.zw).r;"
	" if(swap_rb!=0) pixel=pixel.bgra; }\n";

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
	E(eglGetError)
#undef E
#define G(fn) if (!(p_##fn = (void *)p_eglGetProcAddress(#fn))) { fprintf(stderr, "pdnvgl: missing %s\n", #fn); return false; }
	G(eglQueryDevicesEXT) G(eglGetPlatformDisplayEXT)
	G(glGetString) G(glGetStringi) G(glGetIntegerv) G(glGetError) G(glViewport) G(glScissor) G(glEnable) G(glDisable)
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
	p_glGetUnsignedBytei_vEXT = (void *)p_eglGetProcAddress("glGetUnsignedBytei_vEXT");
	p_glCreateMemoryObjectsEXT = (void *)p_eglGetProcAddress("glCreateMemoryObjectsEXT");
	p_glDeleteMemoryObjectsEXT = (void *)p_eglGetProcAddress("glDeleteMemoryObjectsEXT");
	p_glMemoryObjectParameterivEXT = (void *)p_eglGetProcAddress("glMemoryObjectParameterivEXT");
	p_glImportMemoryFdEXT = (void *)p_eglGetProcAddress("glImportMemoryFdEXT");
	p_glTexStorageMem2DEXT = (void *)p_eglGetProcAddress("glTexStorageMem2DEXT");
	p_glGenSemaphoresEXT = (void *)p_eglGetProcAddress("glGenSemaphoresEXT");
	p_glDeleteSemaphoresEXT = (void *)p_eglGetProcAddress("glDeleteSemaphoresEXT");
	p_glImportSemaphoreFdEXT = (void *)p_eglGetProcAddress("glImportSemaphoreFdEXT");
	p_glWaitSemaphoreEXT = (void *)p_eglGetProcAddress("glWaitSemaphoreEXT");
	p_glSignalSemaphoreEXT = (void *)p_eglGetProcAddress("glSignalSemaphoreEXT");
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
	s->u_swap_rb = p_glGetUniformLocation(s->prog, "swap_rb");
	p_glUseProgram(s->prog);
	p_glUniform1i(s->u_image, 0);
	p_glUniform1i(s->u_mask, 1);
	p_glUniform1i(s->u_swap_rb, 0);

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
	{
		GLint next = 0;
		bool has_mem = false, has_mem_fd = false;
		bool has_sem = false, has_sem_fd = false;
		p_glGetIntegerv(GL_NUM_EXTENSIONS, &next);
		for (GLint i = 0; i < next; i++) {
			const char *e = (const char *)p_glGetStringi(GL_EXTENSIONS, (GLuint)i);
			if (!e) continue;
			if (!strcmp(e, "GL_EXT_memory_object")) has_mem = true;
			else if (!strcmp(e, "GL_EXT_memory_object_fd")) has_mem_fd = true;
			else if (!strcmp(e, "GL_EXT_semaphore")) has_sem = true;
			else if (!strcmp(e, "GL_EXT_semaphore_fd")) has_sem_fd = true;
		}
		s->has_gl_mem_fd = has_mem && has_mem_fd &&
		                   p_glCreateMemoryObjectsEXT && p_glDeleteMemoryObjectsEXT &&
		                   p_glImportMemoryFdEXT && p_glTexStorageMem2DEXT;
		s->has_gl_sem_fd = has_sem && has_sem_fd &&
		                   p_glGenSemaphoresEXT && p_glDeleteSemaphoresEXT &&
		                   p_glImportSemaphoreFdEXT && p_glWaitSemaphoreEXT && p_glSignalSemaphoreEXT;
		s->has_dmabuf = s->has_gl_mem_fd;
	}
	fprintf(stderr, "pdnvgl: ready on %s (%s), vk_dmabuf=%d sem_fd=%d\n",
	        s->renderer, (const char *)p_glGetString(GL_VERSION), s->has_dmabuf, s->has_gl_sem_fd);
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
                      bool masked, GLuint mask_tex, int mx, int my, int mw, int mh,
                      bool swap_rb)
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
	p_glUniform1i(s->u_swap_rb, swap_rb ? 1 : 0);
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

static uint32_t find_mem_type(uint32_t mask, const VkPhysicalDeviceMemoryProperties *mp,
                              VkMemoryPropertyFlags prefer)
{
	for (uint32_t i = 0; i < mp->memoryTypeCount; i++) {
		if ((mask & (1u << i)) && (mp->memoryTypes[i].propertyFlags & prefer) == prefer)
			return i;
	}
	for (uint32_t i = 0; i < mp->memoryTypeCount; i++) {
		if (mask & (1u << i))
			return i;
	}
	return UINT32_MAX;
}

static bool has_vk_ext(const VkExtensionProperties *props, uint32_t count, const char *name)
{
	for (uint32_t i = 0; i < count; i++) {
		if (!strcmp(props[i].extensionName, name))
			return true;
	}
	return false;
}

static void drop_scanout(struct nv_state *s)
{
	if (s->vk_ok && s->vk_dev != VK_NULL_HANDLE && s->p_vkDeviceWaitIdle)
		s->p_vkDeviceWaitIdle(s->vk_dev);

	s->vk_sem_ok = false;
	if (s->gl_vk_sem && p_glDeleteSemaphoresEXT) {
		p_glDeleteSemaphoresEXT(1, &s->gl_vk_sem);
		s->gl_vk_sem = 0;
	}
	if (s->gl_done_sem && p_glDeleteSemaphoresEXT) {
		p_glDeleteSemaphoresEXT(1, &s->gl_done_sem);
		s->gl_done_sem = 0;
	}
	if (s->scanout_fbo) {
		p_glDeleteFramebuffers(1, &s->scanout_fbo);
		s->scanout_fbo = 0;
	}
	if (s->gl_stg_tex) {
		p_glDeleteTextures(1, &s->gl_stg_tex);
		s->gl_stg_tex = 0;
	}
	if (s->gl_stg_mem && p_glDeleteMemoryObjectsEXT) {
		p_glDeleteMemoryObjectsEXT(1, &s->gl_stg_mem);
		s->gl_stg_mem = 0;
	}

	if (s->vk_dev != VK_NULL_HANDLE) {
		if (s->vk_gl_sem != VK_NULL_HANDLE && s->p_vkDestroySemaphore) {
			s->p_vkDestroySemaphore(s->vk_dev, s->vk_gl_sem, NULL);
			s->vk_gl_sem = VK_NULL_HANDLE;
		}
		if (s->vk_done_sem != VK_NULL_HANDLE && s->p_vkDestroySemaphore) {
			s->p_vkDestroySemaphore(s->vk_dev, s->vk_done_sem, NULL);
			s->vk_done_sem = VK_NULL_HANDLE;
		}
		if (s->vk_stg_img != VK_NULL_HANDLE && s->p_vkDestroyImage) {
			s->p_vkDestroyImage(s->vk_dev, s->vk_stg_img, NULL);
			s->vk_stg_img = VK_NULL_HANDLE;
		}
		if (s->vk_stg_mem != VK_NULL_HANDLE && s->p_vkFreeMemory) {
			s->p_vkFreeMemory(s->vk_dev, s->vk_stg_mem, NULL);
			s->vk_stg_mem = VK_NULL_HANDLE;
		}
		for (int i = 0; i < VK_SCANOUT_SLOTS; i++) {
			if (s->vk_scanout_buf[i] != VK_NULL_HANDLE && s->p_vkDestroyBuffer) {
				s->p_vkDestroyBuffer(s->vk_dev, s->vk_scanout_buf[i], NULL);
				s->vk_scanout_buf[i] = VK_NULL_HANDLE;
			}
			if (s->vk_scanout_mem[i] != VK_NULL_HANDLE && s->p_vkFreeMemory) {
				s->p_vkFreeMemory(s->vk_dev, s->vk_scanout_mem[i], NULL);
				s->vk_scanout_mem[i] = VK_NULL_HANDLE;
			}
		}
	}
	s->scanout_count = 0;
	s->scanout_w = 0;
	s->scanout_h = 0;
	s->scanout_pitch = 0;
}

static void destroy_vk(struct nv_state *s)
{
	drop_scanout(s);
	if (s->vk_dev != VK_NULL_HANDLE) {
		if (s->p_vkDeviceWaitIdle) s->p_vkDeviceWaitIdle(s->vk_dev);
		if (s->vk_fence != VK_NULL_HANDLE && s->p_vkDestroyFence) {
			s->p_vkDestroyFence(s->vk_dev, s->vk_fence, NULL);
			s->vk_fence = VK_NULL_HANDLE;
		}
		if (s->vk_pool != VK_NULL_HANDLE && s->p_vkDestroyCommandPool) {
			s->p_vkDestroyCommandPool(s->vk_dev, s->vk_pool, NULL);
			s->vk_pool = VK_NULL_HANDLE;
		}
		if (s->p_vkDestroyDevice)
			s->p_vkDestroyDevice(s->vk_dev, NULL);
		s->vk_dev = VK_NULL_HANDLE;
	}
	s->vk_cmd = VK_NULL_HANDLE;
	s->vk_queue = VK_NULL_HANDLE;
	if (s->vk_inst != VK_NULL_HANDLE && s->p_vkDestroyInstance) {
		s->p_vkDestroyInstance(s->vk_inst, NULL);
		s->vk_inst = VK_NULL_HANDLE;
	}
	if (s->vk_lib) {
		dlclose(s->vk_lib);
		s->vk_lib = NULL;
	}
	s->vk_ok = false;
}

static bool ensure_vk(struct nv_state *s)
{
	if (s->vk_init_tried)
		return s->vk_ok;
	s->vk_init_tried = true;

	s->vk_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!s->vk_lib) {
		fprintf(stderr, "pdnvgl: dlopen libvulkan.so.1 failed: %s\n", dlerror());
		return false;
	}
	s->p_vkGetInstanceProcAddr = dlsym(s->vk_lib, "vkGetInstanceProcAddr");
	if (!s->p_vkGetInstanceProcAddr) {
		fprintf(stderr, "pdnvgl: missing vkGetInstanceProcAddr\n");
		destroy_vk(s);
		return false;
	}

	PFN_vkCreateInstance p_vkCreateInstance =
		(PFN_vkCreateInstance)s->p_vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance");
	if (!p_vkCreateInstance) {
		fprintf(stderr, "pdnvgl: missing vkCreateInstance\n");
		destroy_vk(s);
		return false;
	}

	VkApplicationInfo app = {
		.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
		.pApplicationName = "pdnvgl",
		.apiVersion = VK_API_VERSION_1_2,
	};
	VkInstanceCreateInfo ici = {
		.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
		.pApplicationInfo = &app,
	};
	VkResult vr = p_vkCreateInstance(&ici, NULL, &s->vk_inst);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkCreateInstance=%d\n", vr);
		destroy_vk(s);
		return false;
	}

#define VKI(fn) PFN_##fn p_##fn = (PFN_##fn)s->p_vkGetInstanceProcAddr(s->vk_inst, #fn)
	VKI(vkEnumeratePhysicalDevices);
	VKI(vkGetPhysicalDeviceProperties);
	VKI(vkGetPhysicalDeviceProperties2);
	VKI(vkGetPhysicalDeviceMemoryProperties);
	VKI(vkGetPhysicalDeviceQueueFamilyProperties);
	VKI(vkEnumerateDeviceExtensionProperties);
	VKI(vkGetPhysicalDeviceExternalBufferProperties);
	VKI(vkGetPhysicalDeviceImageFormatProperties2);
	VKI(vkCreateDevice);
	s->p_vkDestroyInstance = (PFN_vkDestroyInstance)s->p_vkGetInstanceProcAddr(s->vk_inst, "vkDestroyInstance");
	s->p_vkGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)s->p_vkGetInstanceProcAddr(s->vk_inst, "vkGetDeviceProcAddr");
#undef VKI
	if (!s->p_vkDestroyInstance || !s->p_vkGetDeviceProcAddr || !p_vkEnumeratePhysicalDevices ||
	    !p_vkGetPhysicalDeviceProperties || !p_vkGetPhysicalDeviceMemoryProperties ||
	    !p_vkGetPhysicalDeviceQueueFamilyProperties || !p_vkEnumerateDeviceExtensionProperties ||
	    !p_vkCreateDevice) {
		fprintf(stderr, "pdnvgl: missing required Vulkan instance functions\n");
		destroy_vk(s);
		return false;
	}

	VkPhysicalDevice pds[8];
	uint32_t npd = 8;
	if (p_vkEnumeratePhysicalDevices(s->vk_inst, &npd, pds) != VK_SUCCESS || npd == 0) {
		fprintf(stderr, "pdnvgl: no Vulkan physical devices (npd=%u)\n", npd);
		destroy_vk(s);
		return false;
	}

	uint8_t gl_uuid[GL_UUID_SIZE_EXT];
	bool have_gl_uuid = false;
	if (p_glGetUnsignedBytei_vEXT) {
		GLint nu = 0;
		while (p_glGetError() != GL_NO_ERROR) {}
		p_glGetIntegerv(GL_NUM_DEVICE_UUIDS_EXT, &nu);
		if (nu > 0) {
			p_glGetUnsignedBytei_vEXT(GL_DEVICE_UUID_EXT, 0, gl_uuid);
			if (p_glGetError() == GL_NO_ERROR)
				have_gl_uuid = true;
		}
	}

	VkPhysicalDevice pd = VK_NULL_HANDLE;
	VkPhysicalDeviceProperties pdp;
	if (have_gl_uuid && p_vkGetPhysicalDeviceProperties2) {
		for (uint32_t i = 0; i < npd; i++) {
			VkPhysicalDeviceIDProperties idp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES };
			VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &idp };
			p_vkGetPhysicalDeviceProperties2(pds[i], &p2);
			if (memcmp(idp.deviceUUID, gl_uuid, VK_UUID_SIZE) == 0) {
				pd = pds[i];
				break;
			}
		}
	}
	if (pd == VK_NULL_HANDLE) {
		pd = pds[0];
		for (uint32_t i = 0; i < npd; i++) {
			p_vkGetPhysicalDeviceProperties(pds[i], &pdp);
			if (pdp.vendorID == 0x10de) {
				pd = pds[i];
				break;
			}
		}
	}
	s->vk_pd = pd;
	p_vkGetPhysicalDeviceProperties(pd, &pdp);
	p_vkGetPhysicalDeviceMemoryProperties(pd, &s->vk_mp);

	uint32_t nq = 0;
	p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, NULL);
	VkQueueFamilyProperties qprops[16];
	if (nq > 16) nq = 16;
	p_vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qprops);
	bool found_q = false;
	for (uint32_t i = 0; i < nq; i++) {
		if (qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
			s->vk_qfam = i;
			found_q = true;
			break;
		}
	}
	if (!found_q) {
		for (uint32_t i = 0; i < nq; i++) {
			if (qprops[i].queueFlags & VK_QUEUE_TRANSFER_BIT) {
				s->vk_qfam = i;
				found_q = true;
				break;
			}
		}
	}
	if (!found_q) {
		fprintf(stderr, "pdnvgl: no usable Vulkan queue family\n");
		destroy_vk(s);
		return false;
	}

	uint32_t next = 0;
	p_vkEnumerateDeviceExtensionProperties(pd, NULL, &next, NULL);
	VkExtensionProperties *eprops = next ? calloc(next, sizeof(*eprops)) : NULL;
	if (eprops) p_vkEnumerateDeviceExtensionProperties(pd, NULL, &next, eprops);
	bool has_mem_fd = eprops && has_vk_ext(eprops, next, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
	bool has_dmabuf = eprops && has_vk_ext(eprops, next, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME);
	bool has_sem_fd = eprops && has_vk_ext(eprops, next, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME);
	s->vk_has_mod = eprops && has_vk_ext(eprops, next, VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME);
	s->vk_has_sem_fd = has_sem_fd && s->has_gl_sem_fd;
	free(eprops);
	if (!has_mem_fd || !has_dmabuf) {
		fprintf(stderr, "pdnvgl: missing Vulkan external memory extensions (mem_fd=%d dmabuf=%d)\n",
		        has_mem_fd, has_dmabuf);
		destroy_vk(s);
		return false;
	}

	if (p_vkGetPhysicalDeviceExternalBufferProperties) {
		VkPhysicalDeviceExternalBufferInfo ebi = {
			.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
			.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
			.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
		};
		VkExternalBufferProperties ebp = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES };
		p_vkGetPhysicalDeviceExternalBufferProperties(pd, &ebi, &ebp);
		if ((ebp.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) == 0) {
			fprintf(stderr, "pdnvgl: Vulkan dma-buf buffer import not supported\n");
			destroy_vk(s);
			return false;
		}
	}

	if (p_vkGetPhysicalDeviceImageFormatProperties2) {
		VkPhysicalDeviceExternalImageFormatInfo eifi = {
			.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
			.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
		};
		VkPhysicalDeviceImageFormatInfo2 ifi = {
			.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
			.pNext = &eifi,
			.format = VK_FORMAT_R8G8B8A8_UNORM,
			.type = VK_IMAGE_TYPE_2D,
			.tiling = VK_IMAGE_TILING_OPTIMAL,
			.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		};
		VkExternalImageFormatProperties eifp = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES };
		VkImageFormatProperties2 ifp = { .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &eifp };
		vr = p_vkGetPhysicalDeviceImageFormatProperties2(pd, &ifi, &ifp);
		if (vr != VK_SUCCESS ||
		    (eifp.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) == 0) {
			fprintf(stderr, "pdnvgl: Vulkan R8G8B8A8 staging opaque fd export not supported (%d, 0x%x)\n",
			        vr, eifp.externalMemoryProperties.externalMemoryFeatures);
			destroy_vk(s);
			return false;
		}
		s->vk_stg_dedicated =
			(eifp.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) != 0;
	}

	const char *dexts[3] = {
		VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
		VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
	};
	uint32_t ndexts = 2;
	if (s->vk_has_sem_fd)
		dexts[ndexts++] = VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME;
	float prio = 1.0f;
	VkDeviceQueueCreateInfo qci = {
		.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
		.queueFamilyIndex = s->vk_qfam,
		.queueCount = 1,
		.pQueuePriorities = &prio,
	};
	VkDeviceCreateInfo dci = {
		.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
		.queueCreateInfoCount = 1,
		.pQueueCreateInfos = &qci,
		.enabledExtensionCount = ndexts,
		.ppEnabledExtensionNames = dexts,
	};
	vr = p_vkCreateDevice(pd, &dci, NULL, &s->vk_dev);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkCreateDevice=%d\n", vr);
		destroy_vk(s);
		return false;
	}

#define VKD(fn) s->p_##fn = (PFN_##fn)s->p_vkGetDeviceProcAddr(s->vk_dev, #fn)
	VKD(vkDestroyDevice);
	VKD(vkGetDeviceQueue);
	VKD(vkCreateCommandPool);
	VKD(vkDestroyCommandPool);
	VKD(vkAllocateCommandBuffers);
	VKD(vkResetCommandBuffer);
	VKD(vkBeginCommandBuffer);
	VKD(vkEndCommandBuffer);
	VKD(vkQueueSubmit);
	VKD(vkCreateFence);
	VKD(vkDestroyFence);
	VKD(vkWaitForFences);
	VKD(vkResetFences);
	VKD(vkDeviceWaitIdle);
	VKD(vkCreateImage);
	VKD(vkDestroyImage);
	VKD(vkGetImageMemoryRequirements);
	VKD(vkBindImageMemory);
	VKD(vkCreateBuffer);
	VKD(vkDestroyBuffer);
	VKD(vkGetBufferMemoryRequirements);
	VKD(vkBindBufferMemory);
	VKD(vkAllocateMemory);
	VKD(vkFreeMemory);
	VKD(vkGetMemoryFdKHR);
	VKD(vkGetMemoryFdPropertiesKHR);
	VKD(vkCreateSemaphore);
	VKD(vkDestroySemaphore);
	VKD(vkGetSemaphoreFdKHR);
	VKD(vkCmdPipelineBarrier);
	VKD(vkCmdCopyImageToBuffer);
#undef VKD
	if (s->vk_has_sem_fd &&
	    (!s->p_vkCreateSemaphore || !s->p_vkDestroySemaphore || !s->p_vkGetSemaphoreFdKHR))
		s->vk_has_sem_fd = false;

	if (!s->p_vkDestroyDevice || !s->p_vkGetDeviceQueue || !s->p_vkCreateCommandPool ||
	    !s->p_vkDestroyCommandPool || !s->p_vkAllocateCommandBuffers || !s->p_vkResetCommandBuffer ||
	    !s->p_vkBeginCommandBuffer || !s->p_vkEndCommandBuffer || !s->p_vkQueueSubmit ||
	    !s->p_vkCreateFence || !s->p_vkDestroyFence || !s->p_vkWaitForFences ||
	    !s->p_vkResetFences || !s->p_vkDeviceWaitIdle || !s->p_vkCreateImage ||
	    !s->p_vkDestroyImage || !s->p_vkGetImageMemoryRequirements || !s->p_vkBindImageMemory ||
	    !s->p_vkCreateBuffer || !s->p_vkDestroyBuffer || !s->p_vkGetBufferMemoryRequirements ||
	    !s->p_vkBindBufferMemory || !s->p_vkAllocateMemory || !s->p_vkFreeMemory ||
	    !s->p_vkGetMemoryFdKHR || !s->p_vkGetMemoryFdPropertiesKHR ||
	    !s->p_vkCmdPipelineBarrier || !s->p_vkCmdCopyImageToBuffer) {
		fprintf(stderr, "pdnvgl: missing required Vulkan device functions\n");
		destroy_vk(s);
		return false;
	}

	s->p_vkGetDeviceQueue(s->vk_dev, s->vk_qfam, 0, &s->vk_queue);

	VkCommandPoolCreateInfo cpci = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
		.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
		.queueFamilyIndex = s->vk_qfam,
	};
	vr = s->p_vkCreateCommandPool(s->vk_dev, &cpci, NULL, &s->vk_pool);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkCreateCommandPool=%d\n", vr);
		destroy_vk(s);
		return false;
	}

	VkCommandBufferAllocateInfo cbai = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.commandPool = s->vk_pool,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = 1,
	};
	vr = s->p_vkAllocateCommandBuffers(s->vk_dev, &cbai, &s->vk_cmd);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkAllocateCommandBuffers=%d\n", vr);
		destroy_vk(s);
		return false;
	}

	VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
	vr = s->p_vkCreateFence(s->vk_dev, &fci, NULL, &s->vk_fence);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkCreateFence=%d\n", vr);
		destroy_vk(s);
		return false;
	}

	s->vk_ok = true;
	fprintf(stderr, "pdnvgl: vk ready on '%s' (qfam=%u sem_fd=%d)\n", pdp.deviceName, s->vk_qfam, s->vk_has_sem_fd);
	return true;
}

static bool vk_begin_cmd(struct nv_state *s)
{
	VkResult vr = s->p_vkResetFences(s->vk_dev, 1, &s->vk_fence);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkResetFences=%d\n", vr);
		return false;
	}
	vr = s->p_vkResetCommandBuffer(s->vk_cmd, 0);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkResetCommandBuffer=%d\n", vr);
		return false;
	}
	VkCommandBufferBeginInfo cbi = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	vr = s->p_vkBeginCommandBuffer(s->vk_cmd, &cbi);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkBeginCommandBuffer=%d\n", vr);
		return false;
	}
	return true;
}

static bool vk_submit_and_wait(struct nv_state *s, VkSemaphore wait_sem, VkSemaphore sig_sem)
{
	VkResult vr = s->p_vkEndCommandBuffer(s->vk_cmd);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkEndCommandBuffer=%d\n", vr);
		return false;
	}
	VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
	VkSubmitInfo si = {
		.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		.waitSemaphoreCount = wait_sem != VK_NULL_HANDLE ? 1 : 0,
		.pWaitSemaphores = wait_sem != VK_NULL_HANDLE ? &wait_sem : NULL,
		.pWaitDstStageMask = wait_sem != VK_NULL_HANDLE ? &wait_stage : NULL,
		.commandBufferCount = 1,
		.pCommandBuffers = &s->vk_cmd,
		.signalSemaphoreCount = sig_sem != VK_NULL_HANDLE ? 1 : 0,
		.pSignalSemaphores = sig_sem != VK_NULL_HANDLE ? &sig_sem : NULL,
	};

	vr = s->p_vkQueueSubmit(s->vk_queue, 1, &si, s->vk_fence);

	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkQueueSubmit=%d\n", vr);
		return false;
	}
	vr = s->p_vkWaitForFences(s->vk_dev, 1, &s->vk_fence, VK_TRUE, UINT64_MAX);

	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkWaitForFences=%d\n", vr);
		return false;
	}
	return true;
}

static void vk_barrier_stg(struct nv_state *s, VkImageLayout old_l, VkImageLayout new_l,
                           VkAccessFlags src_a, VkAccessFlags dst_a,
                           VkPipelineStageFlags src_s, VkPipelineStageFlags dst_s)
{
	VkImageMemoryBarrier imb = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.srcAccessMask = src_a,
		.dstAccessMask = dst_a,
		.oldLayout = old_l,
		.newLayout = new_l,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = s->vk_stg_img,
		.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
	};
	s->p_vkCmdPipelineBarrier(s->vk_cmd, src_s, dst_s, 0, 0, NULL, 0, NULL, 1, &imb);
}

static bool import_vk_scanout_buf(struct nv_state *s, int fd, VkDeviceSize size,
                                  VkBuffer *out_buf, VkDeviceMemory *out_mem)
{
	VkMemoryFdPropertiesKHR fdp = { .sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR };
	VkResult vr = s->p_vkGetMemoryFdPropertiesKHR(s->vk_dev,
	                                              VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
	                                              fd, &fdp);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkGetMemoryFdPropertiesKHR(fd=%d)=%d\n", fd, vr);
		return false;
	}

	VkExternalMemoryBufferCreateInfo emb = {
		.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
	};
	VkBufferCreateInfo bci = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
		.pNext = &emb,
		.size = size,
		.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	};
	vr = s->p_vkCreateBuffer(s->vk_dev, &bci, NULL, out_buf);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkCreateBuffer(scanout)=%d\n", vr);
		return false;
	}

	VkMemoryRequirements req;
	s->p_vkGetBufferMemoryRequirements(s->vk_dev, *out_buf, &req);
	uint32_t mtype = find_mem_type(req.memoryTypeBits & fdp.memoryTypeBits,
	                               &s->vk_mp, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	if (mtype == UINT32_MAX) {
		fprintf(stderr, "pdnvgl: no compatible memory type for scanout dmabuf (req=0x%x fd=0x%x)\n",
		        req.memoryTypeBits, fdp.memoryTypeBits);
		return false;
	}

	int dfd = dup(fd);
	if (dfd < 0) {
		fprintf(stderr, "pdnvgl: dup(scanout fd=%d) failed: %s\n", fd, strerror(errno));
		return false;
	}
	VkMemoryDedicatedAllocateInfo dai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
		.buffer = *out_buf,
	};
	VkImportMemoryFdInfoKHR imi = {
		.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
		.pNext = &dai,
		.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
		.fd = dfd,
	};
	VkMemoryAllocateInfo mai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext = &imi,
		.allocationSize = req.size,
		.memoryTypeIndex = mtype,
	};
	vr = s->p_vkAllocateMemory(s->vk_dev, &mai, NULL, out_mem);
	if (vr != VK_SUCCESS) {
		close(dfd);
		fprintf(stderr, "pdnvgl: vkAllocateMemory(scanout)=%d\n", vr);
		return false;
	}
	vr = s->p_vkBindBufferMemory(s->vk_dev, *out_buf, *out_mem, 0);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkBindBufferMemory(scanout)=%d\n", vr);
		return false;
	}
	return true;
}

static bool create_vk_gl_sem(struct nv_state *s, VkSemaphore *out_vk, GLuint *out_gl)
{
	VkExportSemaphoreCreateInfo esci = {
		.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
		.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT,
	};
	VkSemaphoreCreateInfo sci = {
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
		.pNext = &esci,
	};
	VkResult vr = s->p_vkCreateSemaphore(s->vk_dev, &sci, NULL, out_vk);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkCreateSemaphore=%d\n", vr);
		return false;
	}
	VkSemaphoreGetFdInfoKHR sgfi = {
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
		.semaphore = *out_vk,
		.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT,
	};
	int sem_fd = -1;
	vr = s->p_vkGetSemaphoreFdKHR(s->vk_dev, &sgfi, &sem_fd);
	if (vr != VK_SUCCESS || sem_fd < 0) {
		fprintf(stderr, "pdnvgl: vkGetSemaphoreFdKHR=%d\n", vr);
		return false;
	}
	while (p_glGetError() != GL_NO_ERROR) {}
	p_glGenSemaphoresEXT(1, out_gl);
	p_glImportSemaphoreFdEXT(*out_gl, GL_HANDLE_TYPE_OPAQUE_FD_EXT, sem_fd);
	GLenum err = p_glGetError();
	if (err != GL_NO_ERROR) {
		close(sem_fd);
		fprintf(stderr, "pdnvgl: glImportSemaphoreFdEXT=0x%x\n", err);
		return false;
	}
	return true;
}

static bool create_vk_gl_staging(struct nv_state *s, uint32_t w, uint32_t h)
{
	if (s->vk_stg_dedicated && !p_glMemoryObjectParameterivEXT) {
		fprintf(stderr, "pdnvgl: GL_DEDICATED_MEMORY_OBJECT_EXT proc missing\n");
		return false;
	}

	VkExternalMemoryImageCreateInfo emi = {
		.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
	};
	VkImageCreateInfo ici = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.pNext = &emi,
		.imageType = VK_IMAGE_TYPE_2D,
		.format = VK_FORMAT_R8G8B8A8_UNORM,
		.extent = { w, h, 1 },
		.mipLevels = 1,
		.arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
	};
	VkResult vr = s->p_vkCreateImage(s->vk_dev, &ici, NULL, &s->vk_stg_img);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkCreateImage(staging)=%d\n", vr);
		return false;
	}

	VkMemoryRequirements req;
	s->p_vkGetImageMemoryRequirements(s->vk_dev, s->vk_stg_img, &req);
	uint32_t mtype = find_mem_type(req.memoryTypeBits, &s->vk_mp, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	if (mtype == UINT32_MAX) {
		fprintf(stderr, "pdnvgl: no device-local memory type for staging image\n");
		return false;
	}

	bool use_ded = s->vk_stg_dedicated || (p_glMemoryObjectParameterivEXT != NULL);
	VkMemoryDedicatedAllocateInfo dai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
		.image = s->vk_stg_img,
	};
	VkExportMemoryAllocateInfo emai = {
		.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
		.pNext = use_ded ? &dai : NULL,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
	};
	VkMemoryAllocateInfo mai = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
		.pNext = &emai,
		.allocationSize = req.size,
		.memoryTypeIndex = mtype,
	};
	vr = s->p_vkAllocateMemory(s->vk_dev, &mai, NULL, &s->vk_stg_mem);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkAllocateMemory(staging)=%d\n", vr);
		return false;
	}
	vr = s->p_vkBindImageMemory(s->vk_dev, s->vk_stg_img, s->vk_stg_mem, 0);
	if (vr != VK_SUCCESS) {
		fprintf(stderr, "pdnvgl: vkBindImageMemory(staging)=%d\n", vr);
		return false;
	}

	VkMemoryGetFdInfoKHR mgfi = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
		.memory = s->vk_stg_mem,
		.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT,
	};
	int stg_fd = -1;
	vr = s->p_vkGetMemoryFdKHR(s->vk_dev, &mgfi, &stg_fd);
	if (vr != VK_SUCCESS || stg_fd < 0) {
		fprintf(stderr, "pdnvgl: vkGetMemoryFdKHR(staging)=%d\n", vr);
		return false;
	}

	while (p_glGetError() != GL_NO_ERROR) {}
	p_glCreateMemoryObjectsEXT(1, &s->gl_stg_mem);
	if (use_ded) {
		GLint one = GL_TRUE;
		p_glMemoryObjectParameterivEXT(s->gl_stg_mem, GL_DEDICATED_MEMORY_OBJECT_EXT, &one);
	}
	p_glImportMemoryFdEXT(s->gl_stg_mem, (GLuint64)req.size, GL_HANDLE_TYPE_OPAQUE_FD_EXT, stg_fd);
	GLenum err = p_glGetError();
	if (err != GL_NO_ERROR) {
		close(stg_fd);
		fprintf(stderr, "pdnvgl: glImportMemoryFdEXT failed 0x%x\n", err);
		return false;
	}

	p_glGenTextures(1, &s->gl_stg_tex);
	p_glBindTexture(GL_TEXTURE_2D, s->gl_stg_tex);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_TILING_EXT, GL_OPTIMAL_TILING_EXT);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	p_glTexStorageMem2DEXT(GL_TEXTURE_2D, 1, GL_RGBA8, (GLsizei)w, (GLsizei)h, s->gl_stg_mem, 0);

	p_glGenFramebuffers(1, &s->scanout_fbo);
	p_glBindFramebuffer(GL_FRAMEBUFFER, s->scanout_fbo);
	p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->gl_stg_tex, 0);
	err = p_glGetError();
	GLenum fb_stat = p_glCheckFramebufferStatus(GL_FRAMEBUFFER);
	p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
	p_glBindTexture(GL_TEXTURE_2D, 0);
	if (err != GL_NO_ERROR || fb_stat != GL_FRAMEBUFFER_COMPLETE) {
		fprintf(stderr, "pdnvgl: staging FBO failed err=0x%x status=0x%x\n", err, fb_stat);
		return false;
	}

	if (s->vk_has_sem_fd &&
	    create_vk_gl_sem(s, &s->vk_gl_sem, &s->gl_vk_sem) &&
	    create_vk_gl_sem(s, &s->vk_done_sem, &s->gl_done_sem))
		s->vk_sem_ok = true;
	else
		s->vk_sem_ok = false;

	if (!vk_begin_cmd(s)) {
		fprintf(stderr, "pdnvgl: vk init layout begin failed\n");
		return false;
	}
	vk_barrier_stg(s, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
	               0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
	               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
	/* Pre-signal vk_done_sem so frame 0 glWaitSemaphoreEXT finds vk_stg_img ready in COLOR_ATTACHMENT. */
	if (!vk_submit_and_wait(s, VK_NULL_HANDLE, s->vk_sem_ok ? s->vk_done_sem : VK_NULL_HANDLE)) {
		fprintf(stderr, "pdnvgl: vk init layout submit failed\n");
		return false;
	}
	fprintf(stderr, "pdnvgl: staging sync=%s\n", s->vk_sem_ok ? "EXT_semaphore_fd" : "glFinish");
	return true;
}

static bool import_scanout(struct nv_state *s, const int *fds, int count, uint32_t w, uint32_t h, uint32_t pitch)
{
	if (!s->has_gl_mem_fd || count < 1 || count > VK_SCANOUT_SLOTS ||
	    w == 0 || h == 0 || pitch < w * 4 || (pitch % 4) != 0)
		return false;

	drop_scanout(s);
	if (!ensure_vk(s))
		return false;

	VkDeviceSize buf_sz = (VkDeviceSize)pitch * h;
	for (int i = 0; i < count; i++) {
		if (fds[i] < 0 || !import_vk_scanout_buf(s, fds[i], buf_sz, &s->vk_scanout_buf[i], &s->vk_scanout_mem[i])) {
			drop_scanout(s);
			return false;
		}
		s->scanout_count = i + 1;
	}

	if (!create_vk_gl_staging(s, w, h)) {
		drop_scanout(s);
		return false;
	}

	s->scanout_w = w;
	s->scanout_h = h;
	s->scanout_pitch = pitch;
	fprintf(stderr, "pdnvgl: imported %d scanout dmabufs via Vulkan (%ux%u pitch %u)\n", count, w, h, pitch);
	return true;
}

static bool present_scanout_vk(struct nv_state *s, const struct nv_target *t,
                               const struct pdnvgl_cmd_present *p,
                               const struct pdnvgl_rect *boxes, bool use_damage)
{
	int idx = (int)p->index_or_offset;
	if (!s->vk_ok || idx < 0 || idx >= s->scanout_count || !s->scanout_fbo) {
		fprintf(stderr, "pdnvgl: present_scanout_vk invalid state vk_ok=%d idx=%d count=%d fbo=%u\n",
		        s->vk_ok, idx, s->scanout_count, s->scanout_fbo);
		return false;
	}

	int tw = (int)t->width, th = (int)t->height;
	int sw = (int)s->scanout_w, sh = (int)s->scanout_h;
	int cw = tw < sw ? tw : sw;
	int ch = th < sh ? th : sh;
	if (cw <= 0 || ch <= 0)
		return true;

	struct pdnvgl_rect whole_box = { 0, 0, cw, ch };
	bool split_boxes = use_damage && p->nboxes > 0 && p->nboxes <= MAX_SCANOUT_RECTS;
	const struct pdnvgl_rect *rlist = split_boxes ? boxes : &whole_box;
	uint32_t rcount = split_boxes ? p->nboxes : 1;

	VkBufferImageCopy regions[MAX_SCANOUT_RECTS];
	uint32_t nreg = 0;

	for (uint32_t b = 0; b < rcount; b++) {
		int bx1 = rlist[b].x1 < 0 ? 0 : rlist[b].x1;
		int by1 = rlist[b].y1 < 0 ? 0 : rlist[b].y1;
		int bx2 = rlist[b].x2 > cw ? cw : rlist[b].x2;
		int by2 = rlist[b].y2 > ch ? ch : rlist[b].y2;
		if (bx2 <= bx1 || by2 <= by1)
			continue;
		uint32_t rw = (uint32_t)(bx2 - bx1);
		uint32_t rh = (uint32_t)(by2 - by1);

		regions[nreg++] = (VkBufferImageCopy){
			.bufferOffset = (VkDeviceSize)by1 * s->scanout_pitch + (VkDeviceSize)bx1 * 4,
			.bufferRowLength = s->scanout_pitch / 4,
			.bufferImageHeight = 0,
			.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
			.imageOffset = { bx1, by1, 0 },
			.imageExtent = { rw, rh, 1 },
		};
	}
	if (nreg == 0)
		return true;

	struct nv_tex *ct = NULL;
	int cur_x1 = 0, cur_y1 = 0, cur_x2 = 0, cur_y2 = 0;
	bool draw_cursor = false;
	if (p->has_cursor && p->cw > 0 && p->ch > 0) {
		ct = find_tex(s, p->cursor_tex_id, false);
		if (ct && ct->tex) {
			cur_x1 = p->cx < 0 ? 0 : p->cx;
			cur_y1 = p->cy < 0 ? 0 : p->cy;
			cur_x2 = p->cx + (int)p->cw > cw ? cw : p->cx + (int)p->cw;
			cur_y2 = p->cy + (int)p->ch > ch ? ch : p->cy + (int)p->ch;
			if (cur_x2 > cur_x1 && cur_y2 > cur_y1) {
				for (uint32_t r = 0; r < nreg; r++) {
					int rx1 = regions[r].imageOffset.x;
					int ry1 = regions[r].imageOffset.y;
					int rx2 = rx1 + (int)regions[r].imageExtent.width;
					int ry2 = ry1 + (int)regions[r].imageExtent.height;
					if (rx1 < cur_x2 && cur_x1 < rx2 && ry1 < cur_y2 && cur_y1 < ry2) {
						draw_cursor = true;
						break;
					}
				}
			}
		}
	}

	if (s->vk_sem_ok) {
		GLenum color_layout = GL_LAYOUT_COLOR_ATTACHMENT_EXT;
		p_glWaitSemaphoreEXT(s->gl_done_sem, 0, NULL, 1, &s->gl_stg_tex, &color_layout);
	}
	p_glDisable(GL_SCISSOR_TEST);
	/* Render top-down and swap R<->B into the GL_RGBA8 staging target so raw texel copy yields DRM XRGB8888. */
	for (uint32_t r = 0; r < nreg; r++) {
		int bx1 = regions[r].imageOffset.x;
		int by1 = regions[r].imageOffset.y;
		int bx2 = bx1 + (int)regions[r].imageExtent.width;
		int by2 = by1 + (int)regions[r].imageExtent.height;
		draw_quad(s, s->scanout_fbo, sw, sh, bx1, sh - by2, bx2 - bx1, by2 - by1,
		          (float)bx1 / tw, 1.f - (float)by2 / th, (float)bx2 / tw, 1.f - (float)by1 / th,
		          t->tex, 0xffffffffu, false, false, false, 0, 0, 0, 0, 0, true);
	}
	if (draw_cursor) {
		draw_quad(s, s->scanout_fbo, sw, sh, cur_x1, sh - cur_y2, cur_x2 - cur_x1, cur_y2 - cur_y1,
		          (float)cur_x1 / tw, 1.f - (float)cur_y2 / th, (float)cur_x2 / tw, 1.f - (float)cur_y1 / th,
		          t->tex, 0xffffffffu, false, false, false, 0, 0, 0, 0, 0, true);
		draw_quad(s, s->scanout_fbo, sw, sh, p->cx, sh - p->cy - (int)p->ch, (int)p->cw, (int)p->ch,
		          0.f, 1.f, 1.f, 0.f, ct->tex, 0xffffffffu, false, true, false, 0, 0, 0, 0, 0, true);
	}

	if (s->vk_sem_ok) {
		GLenum xfer_layout = GL_LAYOUT_TRANSFER_SRC_EXT;
		p_glSignalSemaphoreEXT(s->gl_vk_sem, 0, NULL, 1, &s->gl_stg_tex, &xfer_layout);
		p_glFlush();
	} else {
		p_glFinish();
	}

	GLenum err = p_glGetError();
	if (err != GL_NO_ERROR) {
		fprintf(stderr, "pdnvgl: present_scanout_vk GL error 0x%x (sem=%d)\n", err, s->vk_sem_ok);
		s->vk_sem_ok = false;
		return false;
	}

	if (!vk_begin_cmd(s))
		return false;
	if (!s->vk_sem_ok) {
		vk_barrier_stg(s, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
		               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
	}
	s->p_vkCmdCopyImageToBuffer(s->vk_cmd, s->vk_stg_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
	                            s->vk_scanout_buf[idx], nreg, regions);
	vk_barrier_stg(s, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
	               VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
	               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
	VkBufferMemoryBarrier bmb = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
		.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.buffer = s->vk_scanout_buf[idx],
		.offset = 0,
		.size = VK_WHOLE_SIZE,
	};
	s->p_vkCmdPipelineBarrier(s->vk_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
	                          0, 0, NULL, 1, &bmb, 0, NULL);

	return vk_submit_and_wait(s, s->vk_sem_ok ? s->vk_gl_sem : VK_NULL_HANDLE,
	                          s->vk_sem_ok ? s->vk_done_sem : VK_NULL_HANDLE);
}

static bool do_present(struct nv_state *s, const struct pdnvgl_cmd_present *p, const struct pdnvgl_rect *boxes, bool scanout)
{
	struct nv_target *t = find_target(s, p->target_id);
	if (!t) return false;
	if (scanout)
		return present_scanout_vk(s, t, p, boxes, !p->whole && p->nboxes > 0);

	int w = (int)t->width, h = (int)t->height;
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

	int x1 = 0, y1 = 0, x2 = w, y2 = h;
	bool use_damage = !p->whole && !s->readback_new && p->nboxes > 0;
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
	s->readback_new = false;

	if (x2 > x1 && y2 > y1) {
		p_glBindFramebuffer(GL_READ_FRAMEBUFFER, t->fbo);
		p_glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s->readback_fbo);
		/* flip Y so readback rows run top-down */
		p_glBlitFramebuffer(x1, h - y2, x2, h - y1, x1, y2, x2, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		if (p->has_cursor) {
			struct nv_tex *ct = find_tex(s, p->cursor_tex_id, false);
			if (ct && ct->tex) {
				draw_quad(s, s->readback_fbo, w, h, p->cx, h - p->cy - (int)p->ch, (int)p->cw, (int)p->ch,
				          0.f, 1.f, 1.f, 0.f, ct->tex, 0xffffffffu, false, true,
				          false, 0, 0, 0, 0, 0, false);
			}
		}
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
			uint32_t uw = c->full_alloc ? c->width : (uint32_t)c->w;
			uint32_t uh = c->full_alloc ? c->height : (uint32_t)c->h;
			int32_t ux = c->full_alloc ? 0 : c->x;
			int32_t uy = c->full_alloc ? 0 : c->y;
			p_glPixelStorei(GL_UNPACK_ROW_LENGTH, (c->pitch == uw * 4) ? 0 : (GLint)(c->pitch / 4));

			if (t->width != c->width || t->height != c->height) {
				if ((size_t)c->shm_offset + (size_t)c->pitch * c->height <= s->shm_size) {
					p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)c->width, (GLsizei)c->height,
					               0, GL_BGRA, GL_UNSIGNED_BYTE, s->shm + c->shm_offset);
					t->width = c->width;
					t->height = c->height;
				}
			} else if (uw > 0 && uh > 0) {
				if ((size_t)c->shm_offset + (size_t)c->pitch * uh <= s->shm_size) {
					p_glTexSubImage2D(GL_TEXTURE_2D, 0, ux, uy, (GLsizei)uw, (GLsizei)uh,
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
				if (m->width == c->width && m->height == c->height)
					p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)c->width, (GLsizei)c->height,
					                  GL_RED, GL_UNSIGNED_BYTE, s->shm + c->shm_offset);
				else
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
				          false, 0, 0, 0, 0, 0, false);
			break;
		}
		case PDNVGL_CMD_FILL_MASK: {
			const struct pdnvgl_cmd_fill_mask *c = (const void *)h;
			struct nv_mask *m = find_mask(s, c->mask_id, false);
			if (s->cur_target && m && m->tex)
				draw_quad(s, s->cur_target->fbo, (int)s->cur_target->width, (int)s->cur_target->height,
				          c->x, c->y, c->w, c->h, 0, 0, 0, 0, 0, c->color, false, true,
				          true, m->tex, c->mx, c->my, c->mw, c->mh, false);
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
				          c->opaque != 0, c->blend != 0, false, 0, 0, 0, 0, 0, false);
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
				          c->opaque != 0, true, true, m->tex, c->mx, c->my, c->mw, c->mh, false);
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
				if (x0 < 0) x0 = 0;
				if (y0 < 0) y0 = 0;
				if (x1 > tw) x1 = tw;
				if (y1 > th) y1 = th;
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

static volatile sig_atomic_t g_stop;
static int stop_pipe[2] = { -1, -1 };

static void on_stop_signal(int sig)
{
	int saved_errno = errno;
	(void)sig;
	g_stop = 1;
	if (stop_pipe[1] >= 0) {
		while (write(stop_pipe[1], "", 1) < 0 && errno == EINTR) {}
	}
	errno = saved_errno;
}

// Wake a socket wait even when a driver thread receives the stop signal.
static bool retry_io(int fd, short events)
{
	if (g_stop) return false;
	if (errno == EINTR) return true;
	if (errno != EAGAIN && errno != EWOULDBLOCK) return false;

	struct pollfd fds[] = { { fd, events, 0 }, { stop_pipe[0], POLLIN, 0 } };
	int n;
	do {
		n = poll(fds, 2, -1);
	} while (n < 0 && errno == EINTR && !g_stop);
	return n > 0 && !g_stop && !fds[1].revents &&
	       (fds[0].revents & (events | POLLERR | POLLHUP));
}

static bool read_exact(int fd, void *buf, size_t n)
{
	uint8_t *p = buf;
	while (n > 0 && !g_stop) {
		ssize_t r = read(fd, p, n);
		if (r <= 0) {
			if (r < 0 && retry_io(fd, POLLIN)) continue;
			return false;
		}
		p += r;
		n -= (size_t)r;
	}
	return !g_stop;
}

static bool write_exact(int fd, const void *buf, size_t n)
{
	const uint8_t *p = buf;
	while (n > 0 && !g_stop) {
		ssize_t r = write(fd, p, n);
		if (r <= 0) {
			if (r < 0 && retry_io(fd, POLLOUT)) continue;
			return false;
		}
		p += r;
		n -= (size_t)r;
	}
	return !g_stop;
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

	s->readback_new = true;
	s->cur_target = NULL;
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
			ssize_t n;
			do {
				if (g_stop) goto done;
				n = recvmsg(cfd, &mh, 0);
			} while (n < 0 && retry_io(cfd, POLLIN));
			if (n <= 0) goto done;
			for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm)) {
				if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
					size_t got = (cm->cmsg_len - CMSG_LEN(0)) / sizeof(int);
					if (got > 2) got = 2;
					memcpy(fds, CMSG_DATA(cm), got * sizeof(int));
					nfds = (int)got;
				}
			}
			bool complete = read_exact(cfd, (uint8_t *)&msg + n, sizeof(msg) - (size_t)n);
			if (complete && nfds == (int)msg.count &&
			    import_scanout(s, fds, nfds, msg.width, msg.height, msg.pitch))
				rep.status = 0;
			for (int i = 0; i < nfds; i++)
				if (fds[i] >= 0) close(fds[i]);
			if (!complete) goto done;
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

static void cleanup_state(struct nv_state *s)
{
	reset_client(s);
	destroy_vk(s);
	for (int i = 0; i < MAX_TARGETS; i++) {
		if (s->targets[i].fbo) p_glDeleteFramebuffers(1, &s->targets[i].fbo);
		if (s->targets[i].tex) p_glDeleteTextures(1, &s->targets[i].tex);
		memset(&s->targets[i], 0, sizeof(s->targets[i]));
	}
	for (int i = 0; i < 2; i++) {
		if (s->blur_fbo[i]) p_glDeleteFramebuffers(1, &s->blur_fbo[i]);
		if (s->blur_tex[i]) p_glDeleteTextures(1, &s->blur_tex[i]);
		s->blur_fbo[i] = 0;
		s->blur_tex[i] = 0;
	}
	if (s->readback_fbo) { p_glDeleteFramebuffers(1, &s->readback_fbo); s->readback_fbo = 0; }
	if (s->readback_tex) { p_glDeleteTextures(1, &s->readback_tex); s->readback_tex = 0; }
	if (s->pack_buf) { p_glDeleteBuffers(1, &s->pack_buf); s->pack_buf = 0; }
	if (s->vbo) { p_glDeleteBuffers(1, &s->vbo); s->vbo = 0; }
}

int main(int argc, char **argv)
{
	const char *sock_path = getenv("PDNVGL_SOCK");
	if (!sock_path || !*sock_path) sock_path = PDNVGL_DEFAULT_SOCK;
	bool daemon_mode = (argc > 1 && !strcmp(argv[1], "--daemon"));

	if (daemon_mode && pipe2(stop_pipe, O_NONBLOCK | O_CLOEXEC) < 0) {
		perror("pdnvgl: pipe2");
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_stop_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	if (!load_procs()) return 1;
	struct nv_state s;
	memset(&s, 0, sizeof(s));
	if (!init_gl(&s)) return 1;
	if (!daemon_mode) {
		printf("pdnvgl: %s (%s) dmabuf=%d\n", s.renderer, (const char *)p_glGetString(GL_VERSION), s.has_dmabuf);
		cleanup_state(&s);
		return 0;
	}

	unlink(sock_path);
	int lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
	if (lfd < 0) { perror("pdnvgl: socket"); cleanup_state(&s); return 1; }
	struct sockaddr_un un;
	memset(&un, 0, sizeof(un));
	un.sun_family = AF_UNIX;
	snprintf(un.sun_path, sizeof(un.sun_path), "%s", sock_path);
	if (bind(lfd, (struct sockaddr *)&un, sizeof(un)) < 0) {
		perror("pdnvgl: bind");
		close(lfd);
		cleanup_state(&s);
		return 1;
	}
	chmod(sock_path, 0666);
	if (listen(lfd, 4) < 0) {
		perror("pdnvgl: listen");
		close(lfd);
		cleanup_state(&s);
		return 1;
	}
	fprintf(stderr, "pdnvgl: listening on %s\n", sock_path);
	while (!g_stop) {
		int cfd = accept4(lfd, NULL, NULL, SOCK_NONBLOCK);
		if (cfd < 0) {
			if (retry_io(lfd, POLLIN)) continue;
			break;
		}
		serve_client(&s, cfd);
		close(cfd);
	}
	close(lfd);
	unlink(sock_path);
	cleanup_state(&s);
	return 0;
}
