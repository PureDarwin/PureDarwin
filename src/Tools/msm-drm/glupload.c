// glupload.c - times GL texture uploads the way neuwld does them (gl.c upload_buffer), to compare
// a driver against Linux on the same GPU and Mesa release (the slowdown
// while dragging a window)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
//   glupload [iterations]      GL uploads, as neuwld does them
//   glupload cpu               the cpu's clock, from a chain of dependent adds (one a cycle)
//   glupload mem               read and write bandwidth from a cache-sized buffer up to DRAM, and
//                              memcpy of the box at chunk sizes from 4 KB to one call
//   glupload bo [iterations]   no Mesa: memcpy into and out of an msm buffer the driver maps, by
//                              caching mode, against the same copy in ordinary memory
//
// No EGL or GL headers: libEGL is opened at run time (GLUPLOAD_EGL names it) and every GL call comes
// from eglGetProcAddress, so the same source builds on Linux and PureDarwin. A GL 3.2 core context on
// a surfaceless display with a 1x1 pbuffer, as neuwld makes. Each case prints the median and 90th
// percentile of the GL call and of the glFinish after it, in ms, and the call's rate in MB/s.
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

typedef void *EGLDisplay, *EGLConfig, *EGLSurface, *EGLContext;
typedef int32_t EGLint;
typedef unsigned EGLBoolean, EGLenum;
typedef unsigned GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef char GLchar;
typedef unsigned char GLubyte;

#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_BIT 0x0008
#define EGL_NONE 0x3038
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_OPENGL_API 0x30A2
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#define EGL_CONTEXT_OPENGL_PROFILE_MASK 0x30FD
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT 0x1

#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA8 0x8058
#define GL_BGRA 0x80E1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_NEAREST 0x2600
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_TRIANGLE_STRIP 0x0005
#define GL_NO_ERROR 0

#define EGL_FUNCS(X) \
	X(void *, eglGetProcAddress, (const char *)) \
	X(EGLDisplay, eglGetPlatformDisplay, (EGLenum, void *, const intptr_t *)) \
	X(EGLBoolean, eglInitialize, (EGLDisplay, EGLint *, EGLint *)) \
	X(EGLBoolean, eglBindAPI, (EGLenum)) \
	X(EGLBoolean, eglChooseConfig, (EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *)) \
	X(EGLSurface, eglCreatePbufferSurface, (EGLDisplay, EGLConfig, const EGLint *)) \
	X(EGLContext, eglCreateContext, (EGLDisplay, EGLConfig, EGLContext, const EGLint *)) \
	X(EGLBoolean, eglMakeCurrent, (EGLDisplay, EGLSurface, EGLSurface, EGLContext))
#define GL_FUNCS(X) \
	X(const GLubyte *, glGetString, (GLenum)) \
	X(GLenum, glGetError, (void)) \
	X(void, glGenTextures, (GLsizei, GLuint *)) \
	X(void, glBindTexture, (GLenum, GLuint)) \
	X(void, glTexParameteri, (GLenum, GLenum, GLint)) \
	X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
	X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
	X(void, glPixelStorei, (GLenum, GLint)) \
	X(void, glFinish, (void)) \
	X(void, glFlush, (void)) \
	X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
	X(void, glBindFramebuffer, (GLenum, GLuint)) \
	X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
	X(GLenum, glCheckFramebufferStatus, (GLenum)) \
	X(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
	X(GLuint, glCreateShader, (GLenum)) \
	X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
	X(void, glCompileShader, (GLuint)) \
	X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
	X(GLuint, glCreateProgram, (void)) \
	X(void, glAttachShader, (GLuint, GLuint)) \
	X(void, glLinkProgram, (GLuint)) \
	X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
	X(void, glUseProgram, (GLuint)) \
	X(void, glGenVertexArrays, (GLsizei, GLuint *)) \
	X(void, glBindVertexArray, (GLuint)) \
	X(void, glDrawArrays, (GLenum, GLint, GLsizei))

#define DECLARE(ret, name, args) static ret (*name) args;
EGL_FUNCS(DECLARE)
GL_FUNCS(DECLARE)

// the screen and the window-sized box a drag step uploads from each surface under it
// (neuswc trace: damage 117,526-831,1021)
enum { W = 1920, H = 1200, BX = 128, BY = 526, BW = 704, BH = 496 };

static double
now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static int
cmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return x < y ? -1 : x > y;
}

static void
report(const char *name, double *call, double *finish, int n, double bytes)
{
	qsort(call, n, sizeof(*call), cmp);
	qsort(finish, n, sizeof(*finish), cmp);
	double med = call[n / 2];
	printf("%-28s call %7.2f ms (p90 %7.2f)  finish %7.2f ms (p90 %7.2f)  %7.0f MB/s\n", name, med,
	       call[n * 9 / 10], finish[n / 2], finish[n * 9 / 10], med > 0 ? bytes / 1e6 / (med / 1e3) : 0);
}

// keeps a copy whose result nothing reads from being optimised away
static void
consume(void *p)
{
	__asm__ volatile("" : : "r"(p) : "memory");
}

// the msm uapi's buffer calls (include/uapi/drm/msm_drm.h); small enough that Linux and Darwin
// encode the ioctl numbers alike
struct msm_gem_new { uint64_t size; uint32_t flags, handle; };
struct msm_gem_info { uint32_t handle, info; uint64_t value; uint32_t len, pad; };
#define MSM_BO_CACHED 0x00010000
#define MSM_BO_WC 0x00020000
#define MSM_BO_CACHED_COHERENT 0x00080000
#define IOCTL_MSM_GEM_NEW _IOWR('d', 0x40 + 0x02, struct msm_gem_new)
#define IOCTL_MSM_GEM_INFO _IOWR('d', 0x40 + 0x03, struct msm_gem_info)

static int
bo_test(int n)
{
	int fd = open("/dev/dri/renderD128", O_RDWR);
	size_t box = (size_t)BW * BH * 4, full = (size_t)W * H * 4;
	uint8_t *src = malloc(full), *dst = malloc(full);
	double *call = calloc(n, sizeof(double)), *none = calloc(n, sizeof(double));
	const struct { const char *name; uint32_t flags; } modes[] = {
		{ "write-combined (MSM_BO_WC)", MSM_BO_WC },
		{ "cached-coherent", MSM_BO_CACHED_COHERENT },
		{ "cached (MSM_BO_CACHED)", MSM_BO_CACHED },
	};

	if (fd < 0) {
		perror("glupload: /dev/dri/renderD128");
		return 1;
	}
	memset(src, 0x5a, full);
	memset(dst, 0, full);
	for (int i = 0; i < n; i++) {
		double t0 = now_ms();
		memcpy(dst, src, box);
		consume(dst);
		call[i] = now_ms() - t0;
	}
	report("ordinary memory, box write", call, none, n, box);
	for (unsigned m = 0; m < sizeof(modes) / sizeof(*modes); m++) {
		struct msm_gem_new req = { .size = full, .flags = modes[m].flags };
		if (ioctl(fd, IOCTL_MSM_GEM_NEW, &req) != 0) {
			printf("%-28s not offered (%s)\n", modes[m].name, strerror(errno));
			continue;
		}
		struct msm_gem_info info = { .handle = req.handle, .info = 0 };
		void *map = MAP_FAILED;
		if (ioctl(fd, IOCTL_MSM_GEM_INFO, &info) == 0)
			map = mmap(NULL, full, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)info.value);
		if (map == MAP_FAILED) {
			printf("%-28s allocated, but cannot be mapped (%s)\n", modes[m].name, strerror(errno));
			continue;
		}
		char name[64];
		for (int i = 0; i < n; i++) {
			double t0 = now_ms();
			memcpy(map, src, box);
			consume(map);
			call[i] = now_ms() - t0;
		}
		snprintf(name, sizeof(name), "%.18s, box write", modes[m].name);
		report(name, call, none, n, box);
		for (int i = 0; i < n; i++) {
			double t0 = now_ms();
			memcpy(map, src, full);
			consume(map);
			call[i] = now_ms() - t0;
		}
		snprintf(name, sizeof(name), "%.18s, full write", modes[m].name);
		report(name, call, none, n, full);
		for (int i = 0; i < n; i++) {
			double t0 = now_ms();
			memcpy(dst, map, box);
			consume(dst);
			call[i] = now_ms() - t0;
		}
		snprintf(name, sizeof(name), "%.18s, box read", modes[m].name);
		report(name, call, none, n, box);
		munmap(map, full);
	}
	return 0;
}

// GB/s over a buffer of bytes: reads summed 8 bytes at a time, writes as 16-byte stores
static void
mem_sweep(void)
{
	static const size_t sizes[] = { 64 << 10, 1 << 20, 8 << 20, 64 << 20 };
	uint64_t *buf = malloc(64 << 20);
	memset(buf, 1, 64 << 20);
	for (unsigned k = 0; k < sizeof(sizes) / sizeof(*sizes); k++) {
		size_t words = sizes[k] / 8;
		int reps = (int)((256 << 20) / sizes[k]);
		double best_r = 1e9, best_w = 1e9;
		for (int round = 0; round < 5; round++) {
			uint64_t sum = 0;
			double t0 = now_ms();
			for (int r = 0; r < reps; r++)
				for (size_t i = 0; i < words; i += 4)
					sum += buf[i] + buf[i + 1] + buf[i + 2] + buf[i + 3];
			double t1 = now_ms();
			consume(&sum);
			for (int r = 0; r < reps; r++)
				for (size_t i = 0; i < words; i += 4) {
					buf[i] = (uint64_t)r;
					buf[i + 1] = (uint64_t)r;
					buf[i + 2] = (uint64_t)r;
					buf[i + 3] = (uint64_t)r;
				}
			consume(buf);
			double t2 = now_ms();
			if (t1 - t0 < best_r)
				best_r = t1 - t0;
			if (t2 - t1 < best_w)
				best_w = t2 - t1;
		}
		double bytes = (double)sizes[k] * reps;
		printf("mem %6zu KB: read %6.1f GB/s, write %6.1f GB/s\n", sizes[k] >> 10, bytes / best_r / 1e6,
		       bytes / best_w / 1e6);
	}
	// the box's 1.4 MB copied in chunks, to find where memcpy takes a slow path
	size_t box = (size_t)BW * BH * 4;
	uint8_t *src = malloc(box), *dst = malloc(box);
	memset(src, 3, box);
	memset(dst, 0, box);
	for (size_t chunk = 4096; ; chunk *= 4) {
		if (chunk > box)
			chunk = box;
		double best = 1e9;
		for (int round = 0; round < 20; round++) {
			double t0 = now_ms();
			for (size_t o = 0; o < box; o += chunk)
				memcpy(dst + o, src + o, o + chunk > box ? box - o : chunk);
			consume(dst);
			double t = now_ms() - t0;
			if (t < best)
				best = t;
		}
		printf("memcpy of the box in %7zu-byte chunks: %.3f ms, %.1f GB/s\n", chunk, best, box / best / 1e6);
		if (chunk == box)
			break;
	}
}

// each add waits for the one before, so on these cores the chain runs one add a cycle
static int
cpu_test(void)
{
	const uint64_t iterations = 50000000;
	for (int run = 0; run < 8; run++) {
		uint64_t x = 0;
		double t0 = now_ms();
		for (uint64_t i = 0; i < iterations; i++)
			__asm__ volatile("add %0, %0, #1\n\tadd %0, %0, #1\n\tadd %0, %0, #1\n\tadd %0, %0, #1\n\t"
			                 "add %0, %0, #1\n\tadd %0, %0, #1\n\tadd %0, %0, #1\n\tadd %0, %0, #1"
			                 : "+r"(x));
		double ms = now_ms() - t0;
		printf("cpu run %d: %llu dependent adds in %.1f ms, about %.0f MHz\n", run,
		       (unsigned long long)x, ms, x / (ms * 1e3));
	}
	return 0;
}

static GLuint
shader(GLenum type, const char *source)
{
	GLuint s = glCreateShader(type);
	GLint ok = 0;

	glShaderSource(s, 1, &source, NULL);
	glCompileShader(s);
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		fprintf(stderr, "glupload: shader does not compile\n");
		exit(1);
	}
	return s;
}

int
main(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "cpu") == 0)
		return cpu_test();
	if (argc > 1 && strcmp(argv[1], "mem") == 0) {
		mem_sweep();
		return 0;
	}
	if (argc > 1 && strcmp(argv[1], "bo") == 0) {
		int n = argc > 2 ? atoi(argv[2]) : 60;
		return bo_test(n < 10 ? 10 : n);
	}
	int n = argc > 1 ? atoi(argv[1]) : 60;
	const char *names[] = { getenv("GLUPLOAD_EGL"), "libEGL.so.1", "/usr/lib/libEGL.1.dylib", "libEGL.dylib" };
	void *egl = NULL;

	if (n < 10)
		n = 10;
	for (unsigned i = 0; i < sizeof(names) / sizeof(*names) && !egl; i++)
		if (names[i])
			egl = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
	if (!egl) {
		fprintf(stderr, "glupload: no libEGL (%s)\n", dlerror());
		return 1;
	}
#define LOAD_EGL(ret, name, args) \
	if (!(name = (ret(*) args)dlsym(egl, #name))) { fprintf(stderr, "glupload: no %s\n", #name); return 1; }
	EGL_FUNCS(LOAD_EGL)
	EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
	const EGLint config_attr[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
		EGL_NONE };
	const EGLint surface_attr[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
	const EGLint context_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2,
		EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
	EGLConfig config;
	EGLint count = 0;
	if (!dpy || !eglInitialize(dpy, NULL, NULL) || !eglBindAPI(EGL_OPENGL_API) ||
	    !eglChooseConfig(dpy, config_attr, &config, 1, &count) || !count) {
		fprintf(stderr, "glupload: no surfaceless EGL display with a GL pbuffer config\n");
		return 1;
	}
	EGLSurface surface = eglCreatePbufferSurface(dpy, config, surface_attr);
	EGLContext context = eglCreateContext(dpy, config, NULL, context_attr);
	if (!surface || !context || !eglMakeCurrent(dpy, surface, surface, context)) {
		fprintf(stderr, "glupload: no GL 3.2 core context\n");
		return 1;
	}
#define LOAD_GL(ret, name, args) \
	if (!(name = (ret(*) args)eglGetProcAddress(#name))) { fprintf(stderr, "glupload: no %s\n", #name); return 1; }
	GL_FUNCS(LOAD_GL)
	printf("glupload: %s, %s, %d iterations\n", (const char *)glGetString(GL_RENDERER),
	       (const char *)glGetString(GL_VERSION), n);

	// the source, a client's shared-memory buffer: ordinary cached memory
	uint32_t *src = malloc((size_t)W * H * 4), *dst = malloc((size_t)W * H * 4);
	double *call = calloc(n, sizeof(double)), *finish = calloc(n, sizeof(double));
	for (size_t i = 0; i < (size_t)W * H; i++)
		src[i] = 0xff000000u | (uint32_t)(i * 2654435761u >> 8);
	const uint32_t *box = src + (size_t)BY * W + BX;

	// the texture as neuwld makes one for a client buffer
	GLuint tex, target, fbo;
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
	// a render target the texture is drawn into, as a frame draws a surface
	glGenTextures(1, &target);
	glBindTexture(GL_TEXTURE_2D, target);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		fprintf(stderr, "glupload: render target incomplete\n");
		return 1;
	}
	glViewport(0, 0, W, H);
	GLuint program = glCreateProgram(), vao;
	glAttachShader(program, shader(GL_VERTEX_SHADER,
		"#version 150\nout vec2 uv;\nvoid main() {\n"
		"  uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
		"  gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);\n}\n"));
	glAttachShader(program, shader(GL_FRAGMENT_SHADER,
		"#version 150\nuniform sampler2D image;\nin vec2 uv;\nout vec4 color;\n"
		"void main() { color = texture(image, uv); }\n"));
	glLinkProgram(program);
	GLint linked = 0;
	glGetProgramiv(program, GL_LINK_STATUS, &linked);
	if (!linked) {
		fprintf(stderr, "glupload: program does not link\n");
		return 1;
	}
	glUseProgram(program);
	glGenVertexArrays(1, &vao);
	glBindVertexArray(vao);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_BGRA, GL_UNSIGNED_BYTE, src);
	glFinish();

	// the cpu alone: the box's rows into a dense buffer
	for (int i = 0; i < n; i++) {
		double t0 = now_ms();
		for (int y = 0; y < BH; y++)
			memcpy(dst + (size_t)y * BW, box + (size_t)y * W, BW * 4);
		consume(dst);
		call[i] = now_ms() - t0;
		finish[i] = 0;
	}
	report("cpu copy of the box", call, finish, n, BW * BH * 4.0);

	// the whole texture, the gpu idle
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	for (int i = 0; i < n; i++) {
		double t0 = now_ms();
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_BGRA, GL_UNSIGNED_BYTE, src);
		double t1 = now_ms();
		glFinish();
		call[i] = t1 - t0, finish[i] = now_ms() - t1;
	}
	report("full texture, idle", call, finish, n, W * H * 4.0);

	// the box with the source pitch, as neuwld uploads a damage box, the gpu idle
	glPixelStorei(GL_UNPACK_ROW_LENGTH, W);
	for (int i = 0; i < n; i++) {
		double t0 = now_ms();
		glTexSubImage2D(GL_TEXTURE_2D, 0, BX, BY, BW, BH, GL_BGRA, GL_UNSIGNED_BYTE, box);
		double t1 = now_ms();
		glFinish();
		call[i] = t1 - t0, finish[i] = now_ms() - t1;
	}
	report("box, idle", call, finish, n, BW * BH * 4.0);

	// the box right after a draw that samples the texture, flushed but not finished: a compositor's
	// next frame uploading into a texture the last one is still reading
	for (int i = 0; i < n; i++) {
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		glFlush();
		double t0 = now_ms();
		glTexSubImage2D(GL_TEXTURE_2D, 0, BX, BY, BW, BH, GL_BGRA, GL_UNSIGNED_BYTE, box);
		double t1 = now_ms();
		glFinish();
		call[i] = t1 - t0, finish[i] = now_ms() - t1;
	}
	report("box after a draw", call, finish, n, BW * BH * 4.0);

	// the box from a shared-memory buffer mapped as a Wayland compositor maps a client's wl_shm pool
	{
		char name[64];
		snprintf(name, sizeof(name), "/glupload.%d", (int)getpid());
		int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
		uint32_t *shm = MAP_FAILED;
		if (fd >= 0) {
			shm_unlink(name);
			if (ftruncate(fd, (off_t)W * H * 4) == 0)
				shm = mmap(NULL, (size_t)W * H * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		}
		if (shm == MAP_FAILED) {
			printf("%-28s no shared memory (%s)\n", "box from shm", strerror(errno));
		} else {
			memcpy(shm, src, (size_t)W * H * 4);
			const uint32_t *sbox = shm + (size_t)BY * W + BX;
			for (int i = 0; i < n; i++) {
				double t0 = now_ms();
				glTexSubImage2D(GL_TEXTURE_2D, 0, BX, BY, BW, BH, GL_BGRA, GL_UNSIGNED_BYTE, sbox);
				double t1 = now_ms();
				glFinish();
				call[i] = t1 - t0, finish[i] = now_ms() - t1;
			}
			report("box from shm, idle", call, finish, n, BW * BH * 4.0);
			munmap(shm, (size_t)W * H * 4);
		}
		if (fd >= 0)
			close(fd);
	}

	// a stream of frames: draw, upload, flush, never waiting; the time per frame
	double t_start = now_ms();
	for (int i = 0; i < n; i++) {
		double t0 = now_ms();
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		glTexSubImage2D(GL_TEXTURE_2D, 0, BX, BY, BW, BH, GL_BGRA, GL_UNSIGNED_BYTE, box);
		glFlush();
		call[i] = now_ms() - t0;
		finish[i] = 0;
	}
	glFinish();
	report("frames: draw, box, flush", call, finish, n, BW * BH * 4.0);
	printf("%-28s %7.2f ms per frame, including the final finish\n", "frames, wall time",
	       (now_ms() - t_start) / n);

	// a draw alone, to tell the upload from the rendering it waits behind
	for (int i = 0; i < n; i++) {
		double t0 = now_ms();
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		glFlush();
		double t1 = now_ms();
		glFinish();
		call[i] = t1 - t0, finish[i] = now_ms() - t1;
	}
	report("full-screen draw alone", call, finish, n, W * H * 4.0);

	GLenum err = glGetError();
	if (err != GL_NO_ERROR)
		printf("glupload: gl error 0x%x\n", err);
	return err != GL_NO_ERROR;
}
