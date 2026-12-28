/* SPDX-License-Identifier: MIT */
// GPU-backed WLD renderer for PureDarwin's native Radeon scanout.
#define _DARWIN_C_SOURCE 1
#define GL_GLEXT_PROTOTYPES 1
#include "wld-private.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <stdarg.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/sysctl.h>
#include <unistd.h>

// EGL and GL load on first use: libgallium is large, and a CPU-composited session must not wait for it at launch
#define GL_FUNCS(X) \
	X(eglBindAPI) \
	X(eglChooseConfig) \
	X(eglCreateContext) \
	X(eglCreatePbufferSurface) \
	X(eglDestroyContext) \
	X(eglDestroySurface) \
	X(eglGetCurrentContext) \
	X(eglGetError) \
	X(eglGetPlatformDisplay) \
	X(eglGetProcAddress) \
	X(eglInitialize) \
	X(eglMakeCurrent) \
	X(eglTerminate) \
	X(glActiveTexture) \
	X(glAttachShader) \
	X(glBindAttribLocation) \
	X(glBindBuffer) \
	X(glBindFramebuffer) \
	X(glBindRenderbuffer) \
	X(glBindTexture) \
	X(glBindVertexArray) \
	X(glBlendFunc) \
	X(glBlitFramebuffer) \
	X(glBufferData) \
	X(glCheckFramebufferStatus) \
	X(glClear) \
	X(glClearColor) \
	X(glCompileShader) \
	X(glCreateProgram) \
	X(glCreateShader) \
	X(glDeleteBuffers) \
	X(glDeleteFramebuffers) \
	X(glDeleteProgram) \
	X(glDeleteRenderbuffers) \
	X(glDeleteShader) \
	X(glDeleteTextures) \
	X(glDeleteVertexArrays) \
	X(glDisable) \
	X(glDrawArrays) \
	X(glEnable) \
	X(glEnableVertexAttribArray) \
	X(glFinish) \
	X(glFlush) \
	X(glFramebufferRenderbuffer) \
	X(glFramebufferTexture2D) \
	X(glGenBuffers) \
	X(glGenFramebuffers) \
	X(glGenRenderbuffers) \
	X(glGenTextures) \
	X(glGenVertexArrays) \
	X(glGetError) \
	X(glGetProgramiv) \
	X(glGetShaderiv) \
	X(glGetString) \
	X(glGetUniformLocation) \
	X(glLinkProgram) \
	X(glMapBufferRange) \
	X(glPixelStorei) \
	X(glReadBuffer) \
	X(glReadPixels) \
	X(glScissor) \
	X(glShaderSource) \
	X(glTexImage2D) \
	X(glTexParameteri) \
	X(glTexSubImage2D) \
	X(glUniform1f) \
	X(glUniform1i) \
	X(glUniform2f) \
	X(glUniform4f) \
	X(glUnmapBuffer) \
	X(glUseProgram) \
	X(glVertexAttribPointer) \
	X(glViewport) \

#define GL_DECLARE(name) static __typeof__(name) *p_##name;
GL_FUNCS(GL_DECLARE)

static bool load_gl(void)
{
	static int state;
	if(state) return state>0;
	state=-1;
	void *egl=dlopen("/usr/lib/libEGL.1.dylib",RTLD_NOW|RTLD_GLOBAL);
	void *gl=dlopen("/usr/lib/libGL.1.dylib",RTLD_NOW|RTLD_GLOBAL);
	if(!egl || !gl) {
		fprintf(stderr,"neuwld: no GL libraries: %s\n",dlerror());
		return false;
	}
#define GL_LOAD(name) \
	if(!(p_##name=dlsym(gl,#name)) && !(p_##name=dlsym(egl,#name))) { \
		fprintf(stderr,"neuwld: no %s\n",#name); \
		return false; \
	}
	GL_FUNCS(GL_LOAD)
	state=1;
	return true;
}

#define eglBindAPI p_eglBindAPI
#define eglChooseConfig p_eglChooseConfig
#define eglCreateContext p_eglCreateContext
#define eglCreatePbufferSurface p_eglCreatePbufferSurface
#define eglDestroyContext p_eglDestroyContext
#define eglDestroySurface p_eglDestroySurface
#define eglGetCurrentContext p_eglGetCurrentContext
#define eglGetError p_eglGetError
#define eglGetPlatformDisplay p_eglGetPlatformDisplay
#define eglGetProcAddress p_eglGetProcAddress
#define eglInitialize p_eglInitialize
#define eglMakeCurrent p_eglMakeCurrent
#define eglTerminate p_eglTerminate
#define glActiveTexture p_glActiveTexture
#define glAttachShader p_glAttachShader
#define glBindAttribLocation p_glBindAttribLocation
#define glBindBuffer p_glBindBuffer
#define glBindFramebuffer p_glBindFramebuffer
#define glBindRenderbuffer p_glBindRenderbuffer
#define glBindTexture p_glBindTexture
#define glBindVertexArray p_glBindVertexArray
#define glBlendFunc p_glBlendFunc
#define glBlitFramebuffer p_glBlitFramebuffer
#define glBufferData p_glBufferData
#define glCheckFramebufferStatus p_glCheckFramebufferStatus
#define glClear p_glClear
#define glClearColor p_glClearColor
#define glCompileShader p_glCompileShader
#define glCreateProgram p_glCreateProgram
#define glCreateShader p_glCreateShader
#define glDeleteBuffers p_glDeleteBuffers
#define glDeleteFramebuffers p_glDeleteFramebuffers
#define glDeleteProgram p_glDeleteProgram
#define glDeleteRenderbuffers p_glDeleteRenderbuffers
#define glDeleteShader p_glDeleteShader
#define glDeleteTextures p_glDeleteTextures
#define glDeleteVertexArrays p_glDeleteVertexArrays
#define glDisable p_glDisable
#define glDrawArrays p_glDrawArrays
#define glEnable p_glEnable
#define glEnableVertexAttribArray p_glEnableVertexAttribArray
#define glFinish p_glFinish
#define glFlush p_glFlush
#define glFramebufferRenderbuffer p_glFramebufferRenderbuffer
#define glFramebufferTexture2D p_glFramebufferTexture2D
#define glGenBuffers p_glGenBuffers
#define glGenFramebuffers p_glGenFramebuffers
#define glGenRenderbuffers p_glGenRenderbuffers
#define glGenTextures p_glGenTextures
#define glGenVertexArrays p_glGenVertexArrays
#define glGetError p_glGetError
#define glGetProgramiv p_glGetProgramiv
#define glGetShaderiv p_glGetShaderiv
#define glGetString p_glGetString
#define glGetUniformLocation p_glGetUniformLocation
#define glLinkProgram p_glLinkProgram
#define glMapBufferRange p_glMapBufferRange
#define glPixelStorei p_glPixelStorei
#define glReadBuffer p_glReadBuffer
#define glReadPixels p_glReadPixels
#define glScissor p_glScissor
#define glShaderSource p_glShaderSource
#define glTexImage2D p_glTexImage2D
#define glTexParameteri p_glTexParameteri
#define glTexSubImage2D p_glTexSubImage2D
#define glUniform1f p_glUniform1f
#define glUniform1i p_glUniform1i
#define glUniform2f p_glUniform2f
#define glUniform4f p_glUniform4f
#define glUnmapBuffer p_glUnmapBuffer
#define glUseProgram p_glUseProgram
#define glVertexAttribPointer p_glVertexAttribPointer
#define glViewport p_glViewport

struct gl_target {
	struct wld_buffer *buffer;
	GLuint texture, fbo;
};

// a slot lives as long as its buffer: the buffer's destructor frees the slot, and the next upload
// deletes the texture of a free slot
struct gl_upload {
	struct wld_destructor destructor;
	struct wld_buffer *buffer;
	GLuint texture;
	bool valid;
	// the pixels of buffer that changed after the last upload, initialized while buffer is set
	pixman_region32_t changed;
};

struct gl_mask {
	GLuint texture;
	unsigned generation;
	uint64_t used;
};

struct gl_renderer {
	struct wld_renderer base;
	EGLDisplay display;
	EGLSurface surface;
	EGLContext context;
	GLuint program, vao, vbo, upload;
	GLuint active_upload;
	struct gl_upload **uploads;
	unsigned upload_count;
	GLuint present_texture, present_fbo;
	uint32_t present_width, present_height;
	// reads back go through their own copy, so a second display never touches what the first scans out
	GLuint readback_texture, readback_fbo;
	uint32_t readback_width, readback_height;
	bool readback_new;
	// the pack buffer read backs go through, kept so its storage and cpu mapping outlive a frame
	GLuint pack_buffer;
	size_t pack_size;
	GLint use_texture, opaque, color;
	GLint u_masked, u_mask_rect, u_target_height;
	// the a8 masks by generation, one in texture unit 1 while masked draws run. One texture per
	// generation, so a mask is not written again while earlier draws of the frame still read it
	struct gl_mask masks[16];
	uint64_t mask_serial;
	bool mask_active;
	// blur: a gaussian program and two half-size ping-pong textures
	GLuint blur_program, blur_tex[2], blur_fbo[2];
	GLint blur_dir;
	int blur_w, blur_h;
	// the magnifier's program, made when it is first used
	GLuint scale_program;
	GLint scale_size, scale_factor;
	bool scale_failed;
	// two for each display, and two more for the one that is zoomed
	struct gl_target targets[4 + 2 * WLD_GL_MAX_OUTPUTS];
	struct gl_target *target;
	// the scanout copy changed size, so the next present is whole and its resource id is new
	bool present_new;
	uint32_t present_resource;
	// the display's own buffers imported from dma-bufs, the composite is blitted straight into one
	// one pair per display, output 0 is the first display, the others are extra displays
	struct gl_scanout {
		EGLImageKHR image[2];
		GLuint rb[2], fbo[2];
		int fd[2];
		int count;
		uint32_t width, height;
	} scanout[WLD_GL_MAX_OUTPUTS];
	bool failed;
	bool nvk;
	unsigned presents, fail_after;
	// a robust context reports a GPU reset instead of Mesa aborting the compositor, reset_after simulates one
	GLenum (*reset_status)(void);
	unsigned reset_after;
	// the device the display was opened on, for the log
	char device[96];
};

static const char vertex_source[] =
    "#version 150\n"
    "in vec2 position; in vec2 texcoord; out vec2 uv;\n"
    "void main(){ uv=texcoord; gl_Position=vec4(position,0,1); }\n";
// mask_rect places an a8 mask on the target in top-left pixels, for shadows and rounded corners
static const char fragment_source[] =
    "#version 150\n"
    "in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform sampler2D mask;\n"
    "uniform vec4 tint; uniform int textured; uniform int force_opaque;\n"
    "uniform int masked; uniform vec4 mask_rect; uniform float target_height;\n"
    "void main(){ pixel=textured!=0 ? texture(image,uv)*tint : tint;"
    " if(force_opaque!=0) pixel.a=1.0;"
    " if(masked!=0) pixel*=texture(mask,(vec2(gl_FragCoord.x,target_height-gl_FragCoord.y)-mask_rect.xy)/mask_rect.zw).r; }\n";

// 9 taps along dir, the weights of a gaussian with sigma about 2 texels
static const char blur_source[] =
    "#version 150\n"
    "in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform vec2 dir;\n"
    "void main(){ vec4 c=texture(image,uv)*0.2270270270;\n"
    " c+=(texture(image,uv+dir*1.3846153846)+texture(image,uv-dir*1.3846153846))*0.3162162162;\n"
    " c+=(texture(image,uv+dir*3.2307692308)+texture(image,uv-dir*3.2307692308))*0.0702702703;\n"
    " pixel=c; }\n";

// uv in pixels of the image: one sample, moved onto the pixel's centre except where the target pixel straddles two
static const char scale_source[] =
    "#version 150\n"
    "in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform vec2 size; uniform float factor;\n"
    "void main(){ vec2 t=uv-0.5; vec2 i=floor(t);\n"
    " vec2 f=clamp((t-i-0.5)*factor+0.5,0.0,1.0);\n"
    " pixel=texture(image,clamp(i+f+0.5,vec2(0.5),size-0.5)/size); }\n";

// ARGON_GFX_TRACE: each renderer call, to find one that stalls
static int gl_trace(void)
{
	// ARGON_GFX_TRACE=2 also traces each fill and blit, any other value is level 1
	static int on=-1;
	if(on<0) {
		const char *v=getenv("ARGON_GFX_TRACE");
		on=v ? (atoi(v)>1 ? atoi(v) : 1) : 0;
	}
	return on;
}

static inline struct gl_renderer *gl_renderer(struct wld_renderer *base)
{
	return (struct gl_renderer *)base;
}

// on a gl 3.1 context the same shaders compile as glsl 1.40, nothing in them needs 1.50
static bool glsl_140;
// a gl 2.1 context (nv30 and nv40 under nouveau) takes them rewritten as glsl 1.20
static bool glsl_120;

// copies src into out with every from replaced by to
static void replace_all(char *out, size_t size, const char *src, const char *from, const char *to)
{
	size_t n = 0, from_len = strlen(from), to_len = strlen(to);

	while (*src && n + 1 < size) {
		if (!strncmp(src, from, from_len) && n + to_len < size) {
			memcpy(out + n, to, to_len);
			n += to_len;
			src += from_len;
		} else
			out[n++] = *src++;
	}
	out[n] = 0;
}

// the 1.50 sources as glsl 1.20: attribute and varying, gl_FragColor and texture2D
static void glsl_120_source(GLenum kind, const char *source, char *out, size_t size)
{
	char a[2048], b[2048];
	const char *body = source + sizeof("#version 150\n") - 1;

	if (kind == GL_VERTEX_SHADER) {
		replace_all(a, sizeof(a), body, "in vec2", "attribute vec2");
		replace_all(b, sizeof(b), a, "out vec2", "varying vec2");
	} else {
		replace_all(a, sizeof(a), body, "in vec2", "varying vec2");
		replace_all(b, sizeof(b), a, " out vec4 pixel;", "");
	}
	replace_all(a, sizeof(a), b, "texture(", "texture2D(");
	snprintf(out, size, "#version 120\n%s%s", kind == GL_FRAGMENT_SHADER ? "#define pixel gl_FragColor\n" : "", a);
}

static GLuint compile(GLenum kind, const char *source)
{
	GLuint shader = glCreateShader(kind);
	GLint ok = 0;
	const char *sources[2] = { "#version 140\n", source + sizeof("#version 150\n") - 1 };
	char rewritten[2304];
	const char *source_120 = rewritten;

	if (glsl_120) {
		glsl_120_source(kind, source, rewritten, sizeof(rewritten));
		glShaderSource(shader, 1, &source_120, NULL);
	} else if (glsl_140)
		glShaderSource(shader, 2, sources, NULL);
	else
		glShaderSource(shader, 1, &source, NULL);
	glCompileShader(shader);
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (!ok) { glDeleteShader(shader); return 0; }
	return shader;
}

static bool make_current(struct gl_renderer *r)
{
	return eglMakeCurrent(r->display, r->surface, r->surface, r->context);
}

// the render node of a pci device from kern.pd_dri.devices, by "vvvv:dddd" or its bus id "pci:..."
static bool pci_render_node(const char *want, char *path, size_t size)
{
	char *text, *line, *next;
	size_t len = 0;
	bool found = false;

	if (sysctlbyname("kern.pd_dri.devices", NULL, &len, NULL, 0) != 0 || !len) return false;
	text = malloc(len + 1);
	if (!text) return false;
	if (sysctlbyname("kern.pd_dri.devices", text, &len, NULL, 0) != 0) { free(text); return false; }
	text[len] = 0;
	for (line = text; line && *line && !found; line = next) {
		unsigned minor, vendor, device;
		char id[64], pair[16];

		next = strchr(line, '\n');
		if (next) *next++ = 0;
		if (sscanf(line, "%u %63s %x %x", &minor, id, &vendor, &device) != 4 || minor < 128) continue;
		snprintf(pair, sizeof(pair), "%04x:%04x", vendor, device);
		if (strcasecmp(want, pair) && strcmp(want, id)) continue;
		snprintf(path, size, "/dev/dri/renderD%u", minor);
		found = true;
	}
	free(text);
	return found;
}

EXPORT bool wld_gl_pci_render_node(const char *pci, char *path, size_t size)
{
	return pci && pci_render_node(pci, path, size);
}

// an egl device by its render node or primary node path, or the software one
static EGLDeviceEXT find_device(const char *node, bool software)
{
	PFNEGLQUERYDEVICESEXTPROC query_devices = (void *)eglGetProcAddress("eglQueryDevicesEXT");
	PFNEGLQUERYDEVICESTRINGEXTPROC query_string = (void *)eglGetProcAddress("eglQueryDeviceStringEXT");
	EGLDeviceEXT devices[16];
	EGLint count = 0;

	if (!query_devices || !query_string || !query_devices(16, devices, &count)) return EGL_NO_DEVICE_EXT;
	for (EGLint i = 0; i < count; i++) {
		const char *ext = query_string(devices[i], EGL_EXTENSIONS);
		const char *file;

		if (software) {
			if (ext && strstr(ext, "EGL_MESA_device_software")) return devices[i];
			continue;
		}
		if (ext && strstr(ext, "EGL_EXT_device_drm_render_node")) {
			file = query_string(devices[i], EGL_DRM_RENDER_NODE_FILE_EXT);
			if (file && !strcmp(file, node)) return devices[i];
		}
		if (ext && strstr(ext, "EGL_EXT_device_drm")) {
			file = query_string(devices[i], EGL_DRM_DEVICE_FILE_EXT);
			if (file && !strcmp(file, node)) return devices[i];
		}
	}
	return EGL_NO_DEVICE_EXT;
}

// ARGON_GPU: auto (mesa's default), soft (llvmpipe), a render node, a pci id, or a gallium driver name
static EGLDisplay open_display(struct gl_renderer *r, const char *gpu)
{
	char node[64];
	EGLDeviceEXT device;
	EGLDisplay display;

	if (!gpu || !*gpu || !strcmp(gpu, "auto")) {
		snprintf(r->device, sizeof(r->device), "auto");
		return eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
	}
	if (!strcmp(gpu, "soft") || !strcmp(gpu, "llvmpipe")) {
		// the device platform's software device, and llvmpipe ahead of virpipe in mesa's sw list
		setenv("GALLIUM_DRIVER", "llvmpipe", 1);
		setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
		device = find_device(NULL, true);
		snprintf(r->device, sizeof(r->device), "soft (%s)", device ? "egl software device" : "surfaceless");
		if (device) {
			display = eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, NULL);
			if (display != EGL_NO_DISPLAY) return display;
		}
		return eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
	}
	if (!strncmp(gpu, "/dev/", 5))
		snprintf(node, sizeof(node), "%s", gpu);
	else if (!strncmp(gpu, "renderD", 7) || !strncmp(gpu, "card", 4))
		snprintf(node, sizeof(node), "/dev/dri/%s", gpu);
	else if (!pci_render_node(gpu, node, sizeof(node))) {
		if (strchr(gpu, ':')) {
			fprintf(stderr, "neuwld: ARGON_GPU %s: no such pci device in kern.pd_dri.devices\n", gpu);
			return EGL_NO_DISPLAY;
		}
		// virpipe, zink and the other sw-winsys drivers have no node
		setenv("GALLIUM_DRIVER", gpu, 1);
		if (!strcmp(gpu, "zink")) {
			setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1);
			device = find_device(NULL, true);
			snprintf(r->device, sizeof(r->device), "gallium zink (%s)", device ? "egl software device" : "surfaceless");
			if (device) {
				display = eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, NULL);
				if (display != EGL_NO_DISPLAY) return display;
			}
		} else {
			snprintf(r->device, sizeof(r->device), "gallium %s", gpu);
		}
		return eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
	}
	device = find_device(node, false);
	if (!device) {
		fprintf(stderr, "neuwld: ARGON_GPU %s: no egl device for %s\n", gpu, node);
		return EGL_NO_DISPLAY;
	}
	snprintf(r->device, sizeof(r->device), "%s", node);
	return eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, NULL);
}

static bool initialize(struct gl_renderer *r, const char *gpu)
{
	EGLConfig config;
	EGLint count;
	const EGLint config_attr[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
	const EGLint surface_attr[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
	const EGLint context_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 3,
		EGL_CONTEXT_MINOR_VERSION, 2, EGL_CONTEXT_OPENGL_PROFILE_MASK,
		EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
	r->display = open_display(r, gpu);
	// each step says why it failed, so a machine that falls back to the CPU leaves the reason in the log
	if (r->display == EGL_NO_DISPLAY) {
		fprintf(stderr, "neuwld: no EGL display, error 0x%x\n", eglGetError());
		return false;
	}
	if (!eglInitialize(r->display, NULL, NULL)) {
		fprintf(stderr, "neuwld: eglInitialize failed, error 0x%x\n", eglGetError());
		return false;
	}
	if (!eglBindAPI(EGL_OPENGL_API) || !eglChooseConfig(r->display, config_attr, &config, 1, &count) || !count) {
		fprintf(stderr, "neuwld: no EGL config for desktop GL, error 0x%x\n", eglGetError());
		return false;
	}
	r->surface = eglCreatePbufferSurface(r->display, config, surface_attr);
	// asked for first with reset notification: a non-robust radeonsi context aborts the process when the GPU is reset
	// (amdgpu_ctx_set_sw_reset_status), a robust one reports it and the compositor falls back to the CPU
	if (!getenv("ARGON_GFX_NO_ROBUST")) {
		const EGLint robust_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 3,
			EGL_CONTEXT_MINOR_VERSION, 2, EGL_CONTEXT_OPENGL_PROFILE_MASK,
			EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY,
			EGL_LOSE_CONTEXT_ON_RESET, EGL_NONE };
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, robust_attr);
	}
	if (r->context == EGL_NO_CONTEXT)
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, context_attr);
	else
		fprintf(stderr, "neuwld: robust context, a GPU reset is reported\n");
	// a gpu with core 3.1 but not 3.2 (freedreno's a3xx): the same renderer, glsl 1.40
	if (r->context == EGL_NO_CONTEXT) {
		const EGLint context_31[] = { EGL_CONTEXT_MAJOR_VERSION, 3,
			EGL_CONTEXT_MINOR_VERSION, 1, EGL_CONTEXT_OPENGL_PROFILE_MASK,
			EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, context_31);
		glsl_140 = r->context != EGL_NO_CONTEXT;
	}
	// no core profile at all: mesa's compatibility context, 2.1 on nv30, with its fbo, blit and vao extensions
	if (r->context == EGL_NO_CONTEXT) {
		const EGLint context_21[] = { EGL_CONTEXT_MAJOR_VERSION, 2, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE };
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, context_21);
		glsl_120 = r->context != EGL_NO_CONTEXT;
		if (glsl_120)
			fprintf(stderr, "neuwld: no gl 3.1, compositing on a gl 2.1 context with glsl 1.20\n");
	}
	if (r->surface == EGL_NO_SURFACE || r->context == EGL_NO_CONTEXT || !make_current(r)) {
		fprintf(stderr, "neuwld: no GL %s, error 0x%x\n", r->surface == EGL_NO_SURFACE ? "surface" :
		        r->context == EGL_NO_CONTEXT ? "context" : "current context", eglGetError());
		return false;
	}
	GLuint vs = compile(GL_VERTEX_SHADER, vertex_source);
	GLuint fs = compile(GL_FRAGMENT_SHADER, fragment_source);
	if (!vs || !fs) return false;
	r->program = glCreateProgram();
	glAttachShader(r->program, vs);
	glAttachShader(r->program, fs);
	glBindAttribLocation(r->program, 0, "position");
	glBindAttribLocation(r->program, 1, "texcoord");
	glLinkProgram(r->program);
	glDeleteShader(vs); glDeleteShader(fs);
	GLint linked = 0;
	glGetProgramiv(r->program, GL_LINK_STATUS, &linked);
	if (!linked) return false;
	vs = compile(GL_VERTEX_SHADER, vertex_source);
	fs = compile(GL_FRAGMENT_SHADER, blur_source);
	if (!vs || !fs) return false;
	r->blur_program = glCreateProgram();
	glAttachShader(r->blur_program, vs);
	glAttachShader(r->blur_program, fs);
	glBindAttribLocation(r->blur_program, 0, "position");
	glBindAttribLocation(r->blur_program, 1, "texcoord");
	glLinkProgram(r->blur_program);
	glDeleteShader(vs); glDeleteShader(fs);
	glGetProgramiv(r->blur_program, GL_LINK_STATUS, &linked);
	if (!linked) return false;
	r->blur_dir = glGetUniformLocation(r->blur_program, "dir");
	glUseProgram(r->blur_program);
	glUniform1i(glGetUniformLocation(r->blur_program, "image"), 0);
	r->use_texture = glGetUniformLocation(r->program, "textured");
	r->opaque = glGetUniformLocation(r->program, "force_opaque");
	r->color = glGetUniformLocation(r->program, "tint");
	r->u_masked = glGetUniformLocation(r->program, "masked");
	r->u_mask_rect = glGetUniformLocation(r->program, "mask_rect");
	r->u_target_height = glGetUniformLocation(r->program, "target_height");
	glUseProgram(r->program);
	glUniform1i(glGetUniformLocation(r->program, "image"), 0);
	glUniform1i(glGetUniformLocation(r->program, "mask"), 1);
	glUniform1i(r->u_masked, 0);
	glGenVertexArrays(1, &r->vao);
	glBindVertexArray(r->vao);
	glGenBuffers(1, &r->vbo);
	glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
	glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void *)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void *)(2*sizeof(float)));
	glGenTextures(1, &r->upload);
	glBindTexture(GL_TEXTURE_2D, r->upload);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glDisable(GL_DEPTH_TEST);
	return glGetError() == GL_NO_ERROR;
}

static void draw(struct gl_renderer *r, int x, int y, int width, int height,
                 float u0, float v0, float u1, float v1, GLuint texture,
                 uint32_t color, bool opaque, bool blend)
{
	if (!r->target || width <= 0 || height <= 0) return;
	int tw = (int)r->target->buffer->width;
	int th = (int)r->target->buffer->height;
	float x0 = 2.f*x/tw - 1.f, x1 = 2.f*(x+width)/tw - 1.f;
	float y0 = 1.f - 2.f*y/th, y1 = 1.f - 2.f*(y+height)/th;
	float vertices[] = { x0,y0,u0,v0, x0,y1,u0,v1,
	                     x1,y0,u1,v0, x1,y1,u1,v1 };
	glBindFramebuffer(GL_FRAMEBUFFER, r->target->fbo);
	glViewport(0, 0, tw, th);
	glUseProgram(r->program);
	glUniform1i(r->use_texture, texture != 0);
	glUniform1i(r->opaque, opaque);
	glUniform1i(r->u_masked, r->mask_active);
	glUniform1f(r->u_target_height, (float)th);
	glUniform4f(r->color, ((color>>16)&255)/255.f, ((color>>8)&255)/255.f,
	            (color&255)/255.f, (color>>24)/255.f);
	glBindTexture(GL_TEXTURE_2D, texture);
	glBindVertexArray(r->vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
	if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
	else glDisable(GL_BLEND);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// each slot keeps a copy of one buffer. The first draw uploads all of the buffer, after that only the
// pixels that wld_damage_buffer reported. A draw from an unchanged buffer does not upload.
// boxes gets the number of boxes uploaded, -1 for all of the buffer
static bool upload_buffer(struct gl_renderer *r, struct wld_buffer *src, int *boxes);

// ARGON_GFX_TRACE: each upload's size, box count (-1 for all of the buffer) and time
static bool upload(struct gl_renderer *r, struct wld_buffer *src)
{
	struct timespec t0,t1;
	int boxes=0;
	bool ok;

	if(!gl_trace()) return upload_buffer(r,src,&boxes);
	clock_gettime(CLOCK_MONOTONIC,&t0);
	ok=upload_buffer(r,src,&boxes);
	clock_gettime(CLOCK_MONOTONIC,&t1);
	if(boxes)
		fprintf(stderr,"ARGON-GL upload %ux%u boxes %d, %ld us\n",src?src->width:0,src?src->height:0,boxes,
		        (long)((t1.tv_sec-t0.tv_sec)*1000000+(t1.tv_nsec-t0.tv_nsec)/1000));
	return ok;
}


// the dma-buf import steps and failures, on stderr
static void dmabuf_trace(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

// a client's dma-buf imported as a texture of the renderer's own context: drawn from in place, nothing is uploaded
struct gl_dmabuf {
	struct buffer base;
	struct gl_renderer *renderer;
	EGLImageKHR image;
	GLuint texture;
};

static bool dmabuf_map(struct buffer *buffer) { return false; }
static bool dmabuf_unmap(struct buffer *buffer) { return true; }

static void dmabuf_destroy(struct buffer *buffer)
{
	struct gl_dmabuf *d=(struct gl_dmabuf *)buffer;
	PFNEGLDESTROYIMAGEKHRPROC destroy_image=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");

	if(make_current(d->renderer)) {
		if(d->texture) glDeleteTextures(1,&d->texture);
		eglMakeCurrent(d->renderer->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	}
	if(d->image!=EGL_NO_IMAGE_KHR && destroy_image) destroy_image(d->renderer->display,d->image);
	free(d);
}

static const struct wld_buffer_impl gl_dmabuf_impl={ .map=dmabuf_map, .unmap=dmabuf_unmap, .destroy=dmabuf_destroy };

static void upload_slot_destroy(struct wld_destructor *destructor)
{
	struct gl_upload *slot=CONTAINER_OF(destructor,struct gl_upload,destructor);
	slot->buffer=NULL;
	pixman_region32_fini(&slot->changed);
}

// a free slot, or a new one when all are in use
static struct gl_upload *upload_slot(struct gl_renderer *r)
{
	for (unsigned i=0; i<r->upload_count; i++)
		if (!r->uploads[i]->buffer) return r->uploads[i];
	struct gl_upload **uploads=realloc(r->uploads,(r->upload_count+1)*sizeof(*uploads));
	if (!uploads) return NULL;
	r->uploads=uploads;
	struct gl_upload *slot=calloc(1,sizeof(*slot));
	if (!slot) return NULL;
	slot->destructor.destroy=upload_slot_destroy;
	r->uploads[r->upload_count++]=slot;
	return slot;
}

static bool upload_buffer(struct gl_renderer *r, struct wld_buffer *src, int *boxes)
{
	if (src && src->impl==&gl_dmabuf_impl) {
		r->active_upload=((struct gl_dmabuf *)src)->texture;
		return true;
	}
	if (!src || !src->width || !src->height || src->width > UINT32_MAX/4 ||
	    src->pitch < src->width*4) return false;
	struct gl_upload *slot=NULL;
	for (unsigned i=0; i<r->upload_count; i++) {
		struct gl_upload *s=r->uploads[i];
		if (s->buffer == src) slot=s;
		else if (!s->buffer && s->texture) {
			glDeleteTextures(1,&s->texture);
			s->texture=0;
		}
	}
	if (!slot) {
		if (!(slot=upload_slot(r))) return false;
		slot->buffer=src;
		slot->valid=false;
		pixman_region32_init(&slot->changed);
		wld_buffer_add_destructor(src,&slot->destructor);
		glGenTextures(1,&slot->texture);
		glBindTexture(GL_TEXTURE_2D,slot->texture);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,src->width,src->height,
		             0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
	}
	r->active_upload=slot->texture;
	if (slot->valid && !pixman_region32_not_empty(&slot->changed)) return true;
	if (!wld_map(src)) return false;
	glBindTexture(GL_TEXTURE_2D,slot->texture);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, src->pitch / 4);
	if (!slot->valid) {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, src->width, src->height,
		                GL_BGRA, GL_UNSIGNED_BYTE, src->map);
		slot->valid=true;
		*boxes=-1;
	} else {
		int count;
		const pixman_box32_t *b=pixman_region32_rectangles(&slot->changed,&count);
		// many small boxes cost more as separate uploads than their extents as one
		if (count > 16) {
			b=pixman_region32_extents(&slot->changed);
			count=1;
		}
		for (int i=0; i<count; i++) {
			int x1=b[i].x1<0?0:b[i].x1, y1=b[i].y1<0?0:b[i].y1;
			int x2=b[i].x2>(int)src->width?(int)src->width:b[i].x2;
			int y2=b[i].y2>(int)src->height?(int)src->height:b[i].y2;
			if (x2<=x1 || y2<=y1) continue;
			glTexSubImage2D(GL_TEXTURE_2D, 0, x1, y1, x2-x1, y2-y1, GL_BGRA, GL_UNSIGNED_BYTE,
			                (const uint8_t *)src->map + (size_t)y1*src->pitch + (size_t)x1*4);
			++*boxes;
		}
	}
	pixman_region32_clear(&slot->changed);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	wld_unmap(src);
	GLenum err=glGetError();
	if (err != GL_NO_ERROR) {
		fprintf(stderr,"neuwld: upload failed, gl 0x%x\n",err);
		r->failed=true;
		return false;
	}
	return true;
}

static void damage_buffer(struct wld_renderer *base, struct buffer *buffer, pixman_region32_t *region)
{
	struct gl_renderer *r=gl_renderer(base);
	for (unsigned i=0; i<r->upload_count; i++) {
		struct gl_upload *slot=r->uploads[i];
		if (slot->buffer != &buffer->base) continue;
		if (region) pixman_region32_union(&slot->changed,&slot->changed,region);
		else slot->valid=false;
		return;
	}
}

static void copy_box(struct gl_renderer *r, struct wld_buffer *src,
                     int32_t dx, int32_t dy, pixman_box32_t b, bool blend)
{
	int w = b.x2-b.x1, h = b.y2-b.y1;
	if (w <= 0 || h <= 0) return;
	int tw = (int)r->target->buffer->width, th = (int)r->target->buffer->height;
	int x0 = b.x1+dx, y0=b.y1+dy;
	int x1 = b.x2+dx, y1=b.y2+dy;
	if (x1<=0 || y1<=0 || x0>=tw || y0>=th) return;
	int sx=x0<0?0:x0, sy=y0<0?0:y0;
	int ex=x1>tw?tw:x1, ey=y1>th?th:y1;
	glEnable(GL_SCISSOR_TEST);
	glScissor(sx, th-ey, ex-sx, ey-sy);
	draw(r, x0,y0,w,h, (float)b.x1/src->width, (float)b.y1/src->height,
	     (float)b.x2/src->width, (float)b.y2/src->height,
	     r->active_upload, 0xffffffffu, src->format==WLD_FORMAT_XRGB8888, blend);
	glDisable(GL_SCISSOR_TEST);
}

static uint32_t capabilities(struct wld_renderer *base, struct buffer *buffer)
{
	(void)base; (void)buffer;
	return WLD_CAPABILITY_READ;
}

static void free_target(struct gl_renderer *r, struct gl_target *t)
{
	if (r->target==t) r->target=NULL;
	glDeleteFramebuffers(1,&t->fbo); glDeleteTextures(1,&t->texture);
	wld_buffer_unreference(t->buffer);
	t->buffer=NULL; t->fbo=t->texture=0;
}

// a target whose buffer only the renderer still holds belongs to a surface that is gone, as after a mode
// switch, so its slot, texture and buffer are freed
static void drop_orphaned_targets(struct gl_renderer *r)
{
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++) {
		struct gl_target *t=&r->targets[i];
		if (t->buffer && ((struct buffer *)t->buffer)->ref==1) free_target(r,t);
	}
}

static bool set_target(struct wld_renderer *base, struct buffer *buffer)
{
	struct gl_renderer *r=gl_renderer(base);
	if (!make_current(r)) return false;
	if (!buffer) { r->target=NULL; return true; }
	drop_orphaned_targets(r);
	// freed slots leave holes, so a buffer already in a later slot has to be found before an empty one is taken
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++)
		if (r->targets[i].buffer == &buffer->base) { r->target=&r->targets[i]; return true; }
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++) {
		struct gl_target *t=&r->targets[i];
		if (t->buffer) continue;
		t->buffer=&buffer->base;
		wld_buffer_reference(t->buffer);
		glGenTextures(1,&t->texture);
		glBindTexture(GL_TEXTURE_2D,t->texture);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
		glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,buffer->base.width,
		             buffer->base.height,0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
		glGenFramebuffers(1,&t->fbo);
		glBindFramebuffer(GL_FRAMEBUFFER,t->fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t->texture,0);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
			free_target(r,t);
			r->target=NULL;
			return false;
		}
		glViewport(0,0,buffer->base.width,buffer->base.height);
		glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
		r->target=t;
		return true;
	}
	r->target=NULL;
	return false;
}

static void fill_rectangle(struct wld_renderer *base, uint32_t color,
                           int32_t x,int32_t y,uint32_t w,uint32_t h)
{
	if(gl_trace()>1) fprintf(stderr,"ARGON-GL fill\n");
	draw(gl_renderer(base),x,y,w,h,0,0,0,0,0,color,false,false);
}

static void fill_region(struct wld_renderer *base,uint32_t color,pixman_region32_t *region)
{
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	for(int i=0;i<count;i++) fill_rectangle(base,color,boxes[i].x1,boxes[i].y1,
	                                     boxes[i].x2-boxes[i].x1,boxes[i].y2-boxes[i].y1);
}

static void copy_rectangle(struct wld_renderer *base,struct buffer *buffer,
                           int32_t dx,int32_t dy,int32_t sx,int32_t sy,uint32_t w,uint32_t h)
{
	struct gl_renderer *r=gl_renderer(base);
	pixman_box32_t box={sx,sy,sx+(int32_t)w,sy+(int32_t)h};
	if (!r->target || !w || !h || !upload(r,&buffer->base)) return;
	copy_box(r,&buffer->base,dx-sx,dy-sy,box,false);
}

static void copy_region(struct wld_renderer *base,struct buffer *buffer,
                        int32_t dx,int32_t dy,pixman_region32_t *region)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	if (!r->target || !count || !upload(r,&buffer->base)) return;
	for(int i=0;i<count;i++) copy_box(r,&buffer->base,dx,dy,boxes[i],false);
}

static void blend_region(struct wld_renderer *base,struct buffer *buffer,
                         int32_t dx,int32_t dy,pixman_region32_t *region)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	if (!r->target || !count || !upload(r,&buffer->base)) return;
	for(int i=0;i<count;i++) copy_box(r,&buffer->base,dx,dy,boxes[i],true);
}

// draws a textured quad with the bound program into an fbo of the given size, top-left pixel coordinates
static void quad(struct gl_renderer *r, GLuint fbo, int fw, int fh, int x, int y, int w, int h,
                 float u0, float v0, float u1, float v1, GLuint texture, bool blend)
{
	float x0 = 2.f*x/fw - 1.f, x1 = 2.f*(x+w)/fw - 1.f;
	float y0 = 1.f - 2.f*y/fh, y1 = 1.f - 2.f*(y+h)/fh;
	float vertices[] = { x0,y0,u0,v0, x0,y1,u0,v1, x1,y0,u1,v0, x1,y1,u1,v1 };

	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glViewport(0, 0, fw, fh);
	glBindTexture(GL_TEXTURE_2D, texture);
	glBindVertexArray(r->vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
	if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
	else glDisable(GL_BLEND);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// the ping-pong textures grow to the largest blurred area seen
static bool blur_scratch(struct gl_renderer *r, int w, int h)
{
	if (w <= r->blur_w && h <= r->blur_h)
		return true;
	w = w > r->blur_w ? w : r->blur_w, h = h > r->blur_h ? h : r->blur_h;
	for (int i = 0; i < 2; i++) {
		if (!r->blur_tex[i]) {
			glGenTextures(1, &r->blur_tex[i]);
			glGenFramebuffers(1, &r->blur_fbo[i]);
		}
		glBindTexture(GL_TEXTURE_2D, r->blur_tex[i]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
		glBindFramebuffer(GL_FRAMEBUFFER, r->blur_fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r->blur_tex[i], 0);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
			return false;
	}
	r->blur_w = w, r->blur_h = h;
	return true;
}

// downsample the padded area to half size, gaussian across then down, upsample back inside the region
static void blur_region(struct wld_renderer *base, pixman_region32_t *region, uint32_t radius)
{
	if(gl_trace()) fprintf(stderr,"ARGON-GL blur radius %u\n",radius);
	struct gl_renderer *r = gl_renderer(base);
	int tw, th, x0, y0, x1, y1, w, h, sw, sh, count;
	pixman_box32_t *e, *boxes;
	float spread;

	if (!r->target || !pixman_region32_not_empty(region))
		return;
	tw = (int)r->target->buffer->width, th = (int)r->target->buffer->height;
	e = pixman_region32_extents(region);
	x0 = e->x1 - (int)radius, y0 = e->y1 - (int)radius;
	x1 = e->x2 + (int)radius, y1 = e->y2 + (int)radius;
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > tw ? tw : x1, y1 = y1 > th ? th : y1;
	w = x1 - x0, h = y1 - y0;
	sw = (w + 1) / 2, sh = (h + 1) / 2;
	if (w <= 0 || h <= 0 || !blur_scratch(r, sw, sh))
		return;

	// one tap step at half size covers radius/4 full-size pixels per side
	spread = radius / 8.f;
	glDisable(GL_SCISSOR_TEST);
	glUseProgram(r->blur_program);
	glUniform2f(r->blur_dir, 0, 0);
	quad(r, r->blur_fbo[0], r->blur_w, r->blur_h, 0, 0, sw, sh,
	     (float)x0/tw, 1.f - (float)y0/th, (float)x1/tw, 1.f - (float)y1/th, r->target->texture, false);
	for (int pass = 0; pass < 2; pass++) {
		glUniform2f(r->blur_dir, spread / r->blur_w, 0);
		quad(r, r->blur_fbo[1], r->blur_w, r->blur_h, 0, 0, sw, sh,
		     0, 1, (float)sw/r->blur_w, 1.f - (float)sh/r->blur_h, r->blur_tex[0], false);
		glUniform2f(r->blur_dir, 0, spread / r->blur_h);
		quad(r, r->blur_fbo[0], r->blur_w, r->blur_h, 0, 0, sw, sh,
		     0, 1, (float)sw/r->blur_w, 1.f - (float)sh/r->blur_h, r->blur_tex[1], false);
	}

	glUniform2f(r->blur_dir, 0, 0);
	glEnable(GL_SCISSOR_TEST);
	boxes = pixman_region32_rectangles(region, &count);
	for (int i = 0; i < count; i++) {
		glScissor(boxes[i].x1, th - boxes[i].y2, boxes[i].x2 - boxes[i].x1, boxes[i].y2 - boxes[i].y1);
		quad(r, r->target->fbo, tw, th, x0, y0, w, h,
		     0, 1, (float)sw/r->blur_w, 1.f - (float)sh/r->blur_h, r->blur_tex[0], false);
	}
	glDisable(GL_SCISSOR_TEST);
	glUseProgram(r->program);
}

static bool scale_program(struct gl_renderer *r)
{
	GLuint vs, fs;
	GLint linked = 0;

	if (r->scale_program || r->scale_failed)
		return !r->scale_failed;
	r->scale_failed = true;
	vs = compile(GL_VERTEX_SHADER, vertex_source);
	fs = compile(GL_FRAGMENT_SHADER, scale_source);
	if (vs && fs) {
		r->scale_program = glCreateProgram();
		glAttachShader(r->scale_program, vs);
		glAttachShader(r->scale_program, fs);
		glBindAttribLocation(r->scale_program, 0, "position");
		glBindAttribLocation(r->scale_program, 1, "texcoord");
		glLinkProgram(r->scale_program);
		glGetProgramiv(r->scale_program, GL_LINK_STATUS, &linked);
	}
	if (vs) glDeleteShader(vs);
	if (fs) glDeleteShader(fs);
	if (!linked) {
		fprintf(stderr, "neuwld: no magnifier shader, the screen cannot zoom\n");
		return false;
	}
	r->scale_size = glGetUniformLocation(r->scale_program, "size");
	r->scale_factor = glGetUniformLocation(r->scale_program, "factor");
	glUseProgram(r->scale_program);
	glUniform1i(glGetUniformLocation(r->scale_program, "image"), 0);
	r->scale_failed = false;
	return true;
}

static bool draw_scaled(struct wld_renderer *base, struct buffer *src, float scale, int32_t offset_x, int32_t offset_y,
                        pixman_region32_t *region, bool blend)
{
	struct gl_renderer *r = gl_renderer(base);
	uint32_t w = src->base.width, h = src->base.height;
	GLuint texture = 0;
	bool composite = false;
	pixman_box32_t *boxes;
	int tw, th, count;

	if (!r->target || r->failed || !scale_program(r))
		return false;
	// a composite is already a texture, with its rows bottom up
	for (unsigned i = 0; i < ARRAY_LENGTH(r->targets); i++)
		if (r->targets[i].buffer == &src->base) {
			texture = r->targets[i].texture;
			composite = true;
		}
	if (!texture) {
		if (!upload(r, &src->base))
			return false;
		texture = r->active_upload;
	}
	tw = (int)r->target->buffer->width, th = (int)r->target->buffer->height;
	glUseProgram(r->scale_program);
	glUniform2f(r->scale_size, w, h);
	glUniform1f(r->scale_factor, scale);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glEnable(GL_SCISSOR_TEST);
	boxes = pixman_region32_rectangles(region, &count);
	for (int i = 0; i < count; i++) {
		int x1 = boxes[i].x1 < 0 ? 0 : boxes[i].x1, y1 = boxes[i].y1 < 0 ? 0 : boxes[i].y1;
		int x2 = boxes[i].x2 > tw ? tw : boxes[i].x2, y2 = boxes[i].y2 > th ? th : boxes[i].y2;
		float u0 = (x1 + offset_x) / scale, u1 = (x2 + offset_x) / scale;
		float v0 = (y1 + offset_y) / scale, v1 = (y2 + offset_y) / scale;

		if (x2 <= x1 || y2 <= y1)
			continue;
		glScissor(x1, th - y2, x2 - x1, y2 - y1);
		quad(r, r->target->fbo, tw, th, x1, y1, x2 - x1, y2 - y1,
		     u0, composite ? h - v0 : v0, u1, composite ? h - v1 : v1, texture, blend);
	}
	glDisable(GL_SCISSOR_TEST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glUseProgram(r->program);
	return true;
}

static void draw_text(struct wld_renderer *base,struct font *font,uint32_t color,
                      int32_t x,int32_t y,const char *text,uint32_t length,
                      struct wld_extents *extents)
{
	struct gl_renderer *r=gl_renderer(base);
	uint32_t advance=0;
	if (length==(uint32_t)-1) length=strlen(text);
	while(length) {
		uint32_t codepoint;
		int used=FcUtf8ToUcs4((const FcChar8 *)text,&codepoint,length);
		if(used<=0 || !codepoint) break;
		text+=used; length-=used;
		FT_UInt index=FT_Get_Char_Index(font->face,codepoint);
		if(!font_ensure_glyph(font,index)) continue;
		struct glyph *g=font->glyphs[index];
		FT_Bitmap *bitmap=&g->bitmap;
		if(bitmap->width && bitmap->rows && bitmap->width<=256 && bitmap->rows<=256) {
			size_t pixels=(size_t)bitmap->width*bitmap->rows;
			uint32_t *argb=malloc(pixels*4);
			if(argb) {
				for(unsigned yy=0;yy<bitmap->rows;yy++) for(unsigned xx=0;xx<bitmap->width;xx++) {
					uint8_t alpha=bitmap->pixel_mode==FT_PIXEL_MODE_GRAY ?
						bitmap->buffer[yy*bitmap->pitch+xx] :
						bitmap->pixel_mode==FT_PIXEL_MODE_MONO ?
						((bitmap->buffer[yy*bitmap->pitch+xx/8]>>(7-xx%8))&1)*255 : 0;
					uint32_t a=alpha*(color>>24)/255;
					argb[yy*bitmap->width+xx]=(a<<24)|
						((((color>>16)&255)*a/255)<<16)|
						((((color>>8)&255)*a/255)<<8)|((color&255)*a/255);
				}
				glBindTexture(GL_TEXTURE_2D,r->upload);
				glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,bitmap->width,bitmap->rows,
				             0,GL_BGRA,GL_UNSIGNED_BYTE,argb);
				draw(r,x+advance+g->x,y+g->y,bitmap->width,bitmap->rows,
				     0,0,1,1,r->upload,0xffffffffu,false,true);
				free(argb);
			}
		}
		advance+=g->advance;
	}
	if(extents) extents->advance=advance;
}

// the mask into texture unit 1. A generation not in the cache goes into the least recently used texture
static bool bind_mask(struct gl_renderer *r, pixman_image_t *mask, unsigned generation, int32_t x, int32_t y)
{
	int w=pixman_image_get_width(mask), h=pixman_image_get_height(mask);
	struct gl_mask *m=NULL, *oldest=&r->masks[0];
	for(unsigned i=0;i<ARRAY_LENGTH(r->masks);i++) {
		if(r->masks[i].texture && r->masks[i].generation==generation) { m=&r->masks[i]; break; }
		if(r->masks[i].used<oldest->used) oldest=&r->masks[i];
	}
	glActiveTexture(GL_TEXTURE1);
	if(m) glBindTexture(GL_TEXTURE_2D,m->texture);
	else {
		m=oldest;
		if(!m->texture) {
			glGenTextures(1,&m->texture);
			glBindTexture(GL_TEXTURE_2D,m->texture);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
		} else glBindTexture(GL_TEXTURE_2D,m->texture);
		glPixelStorei(GL_UNPACK_ROW_LENGTH,pixman_image_get_stride(mask));
		// gl 2.1 has no red-only textures, luminance samples as (l,l,l,1) so the shader's .r still reads it
		if(glsl_120)
			glTexImage2D(GL_TEXTURE_2D,0,GL_LUMINANCE,w,h,0,GL_LUMINANCE,GL_UNSIGNED_BYTE,pixman_image_get_data(mask));
		else
			glTexImage2D(GL_TEXTURE_2D,0,GL_R8,w,h,0,GL_RED,GL_UNSIGNED_BYTE,pixman_image_get_data(mask));
		glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
		m->generation=generation;
	}
	m->used=++r->mask_serial;
	glActiveTexture(GL_TEXTURE0);
	glUseProgram(r->program);
	glUniform4f(r->u_mask_rect,(float)x,(float)y,(float)w,(float)h);
	r->mask_active=true;
	return glGetError()==GL_NO_ERROR;
}

// a window's rounded corners, its buffer through the corner mask
static void blend_region_mask(struct wld_renderer *base, struct buffer *buffer, int32_t dst_x, int32_t dst_y,
                              pixman_region32_t *region, pixman_image_t *mask, unsigned generation,
                              int32_t mask_x, int32_t mask_y)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	if(!r->target || !count || !upload(r,&buffer->base) || !bind_mask(r,mask,generation,mask_x,mask_y)) {
		r->mask_active=false;
		return;
	}
	for(int i=0;i<count;i++) copy_box(r,&buffer->base,dst_x,dst_y,boxes[i],true);
	r->mask_active=false;
}

// a window's shadow, black through the soft shadow mask
static void fill_region_mask(struct wld_renderer *base, uint32_t color, pixman_region32_t *region,
                             pixman_image_t *mask, unsigned generation, int32_t mask_x, int32_t mask_y)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	if(!r->target || !bind_mask(r,mask,generation,mask_x,mask_y)) {
		r->mask_active=false;
		return;
	}
	for(int i=0;i<count;i++)
		draw(r,boxes[i].x1,boxes[i].y1,boxes[i].x2-boxes[i].x1,boxes[i].y2-boxes[i].y1,0,0,0,0,0,color,false,true);
	r->mask_active=false;
}

static void flush(struct wld_renderer *base)
{
	(void)base;
	glFlush();
}

static void drop_scanout(struct gl_renderer *r);

static void destroy(struct wld_renderer *base)
{
	struct gl_renderer *r=gl_renderer(base);
	if(r->context!=EGL_NO_CONTEXT && make_current(r)) {
		drop_scanout(r);
		for(unsigned i=0;i<ARRAY_LENGTH(r->targets);i++) {
			struct gl_target *t=&r->targets[i];
			if(!t->buffer) continue;
			glDeleteFramebuffers(1,&t->fbo); glDeleteTextures(1,&t->texture);
			wld_buffer_unreference(t->buffer);
		}
		glDeleteTextures(1,&r->upload);
		for (unsigned i=0;i<ARRAY_LENGTH(r->masks);i++)
			if(r->masks[i].texture) glDeleteTextures(1,&r->masks[i].texture);
		for (unsigned i=0;i<r->upload_count;i++)
			if(r->uploads[i]->texture) glDeleteTextures(1,&r->uploads[i]->texture);
		if(r->present_fbo) glDeleteFramebuffers(1,&r->present_fbo);
		if(r->present_texture) glDeleteTextures(1,&r->present_texture);
		if(r->readback_fbo) glDeleteFramebuffers(1,&r->readback_fbo);
		if(r->readback_texture) glDeleteTextures(1,&r->readback_texture);
		if(r->pack_buffer) glDeleteBuffers(1,&r->pack_buffer);
		for (int i=0;i<2;i++) {
			if(r->blur_fbo[i]) glDeleteFramebuffers(1,&r->blur_fbo[i]);
			if(r->blur_tex[i]) glDeleteTextures(1,&r->blur_tex[i]);
		}
		if(r->blur_program) glDeleteProgram(r->blur_program);
		if(r->scale_program) glDeleteProgram(r->scale_program);
		glDeleteBuffers(1,&r->vbo);
		glDeleteVertexArrays(1,&r->vao); glDeleteProgram(r->program);
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	}
	// the buffers can outlive the renderer, so their destructor lists must not point to the slots
	for (unsigned i=0;i<r->upload_count;i++) {
		struct gl_upload *slot=r->uploads[i];
		if(slot->buffer) {
			wld_buffer_remove_destructor(slot->buffer,&slot->destructor);
			pixman_region32_fini(&slot->changed);
		}
		free(slot);
	}
	free(r->uploads);
	if(r->context!=EGL_NO_CONTEXT) eglDestroyContext(r->display,r->context);
	if(r->surface!=EGL_NO_SURFACE) eglDestroySurface(r->display,r->surface);
	if(r->display!=EGL_NO_DISPLAY) eglTerminate(r->display);
	free(r);
}

static const struct wld_renderer_impl gl_impl={
	.capabilities=capabilities, .set_target=set_target,
	.fill_rectangle=fill_rectangle, .fill_region=fill_region,
	.copy_rectangle=copy_rectangle, .copy_region=copy_region,
	.blend_region=blend_region, .blur_region=blur_region, .draw_scaled=draw_scaled, .draw_circle=wld_draw_circle,
	.draw_line=wld_draw_line, .draw_text=draw_text,
	.flush=flush, .destroy=destroy,
	.blend_region_mask=blend_region_mask, .fill_region_mask=fill_region_mask,
	.damage_buffer=damage_buffer,
};

EXPORT struct wld_renderer *wld_gl_create_renderer(void)
{
	return wld_gl_create_renderer_on(getenv("ARGON_GPU"));
}

EXPORT struct wld_renderer *wld_gl_create_renderer_on(const char *gpu)
{
	if(!load_gl()) return NULL;
	struct gl_renderer *r=calloc(1,sizeof(*r));
	if(!r) return NULL;
	r->display=EGL_NO_DISPLAY; r->surface=EGL_NO_SURFACE;
	r->context=EGL_NO_CONTEXT;
	if(!initialize(r,gpu)) {
		fprintf(stderr,"neuwld: gpu %s: no GL context on %s\n",gpu&&*gpu?gpu:"auto",r->device[0]?r->device:"any device");
		destroy(&r->base);
		return NULL;
	}
	const char *name=(const char *)glGetString(GL_RENDERER);
	r->nvk=name && strstr(name,"(MESA_NVK)");
	fprintf(stderr,"neuwld: gpu %s on %s, GL_RENDERER %s\n",gpu&&*gpu?gpu:"auto",r->device,name);
	const char *fail_after=getenv("ARGON_GFX_FAIL_AFTER");
	r->fail_after=fail_after?(unsigned)atoi(fail_after):0;
	const char *reset_after=getenv("ARGON_GFX_RESET_AFTER");
	r->reset_after=reset_after?(unsigned)atoi(reset_after):0;
	r->reset_status=(GLenum (*)(void))eglGetProcAddress("glGetGraphicsResetStatus");
	if(!r->reset_status) r->reset_status=(GLenum (*)(void))eglGetProcAddress("glGetGraphicsResetStatusARB");
	if(!r->reset_status) r->reset_status=(GLenum (*)(void))eglGetProcAddress("glGetGraphicsResetStatusKHR");
	renderer_initialize(&r->base,&gl_impl);
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return &r->base;
}

static int native_fence_fd(struct gl_renderer *r)
{
	PFNEGLCREATESYNCKHRPROC create=(PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
	PFNEGLDESTROYSYNCKHRPROC destroy=(PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
	PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_fence=
		(PFNEGLDUPNATIVEFENCEFDANDROIDPROC)eglGetProcAddress("eglDupNativeFenceFDANDROID");
	if (!create || !destroy || !dup_fence) return -1;
	EGLSyncKHR sync=create(r->display,EGL_SYNC_NATIVE_FENCE_ANDROID,NULL);
	if (sync==EGL_NO_SYNC_KHR) return -1;
	glFlush();
	int fd=dup_fence(r->display,sync);
	destroy(r->display,sync);
	return fd;
}

EXPORT bool wld_gl_buffer_release_fence(struct wld_renderer *base, struct wld_buffer *buffer, int *fence_fd)
{
	if (fence_fd)
		*fence_fd=-1;
	if (!base || base->impl!=&gl_impl || buffer->impl!=&gl_dmabuf_impl)
		return true;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_dmabuf *d=(struct gl_dmabuf *)buffer;
	if (d->renderer!=r)
		return true;

	bool current=make_current(r);
	// A failed bind preserves the old context. If needed, try binding without the pbuffer.
	if (!current && eglGetCurrentContext()!=r->context &&
	    !eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,r->context)) {
		fprintf(stderr,"neuwld: cannot bind the GL context to finish dma-buf reads (EGL error 0x%x)\n",eglGetError());
		return false;
	}
	if (current && fence_fd)
		*fence_fd=native_fence_fd(r);
	if (!fence_fd || *fence_fd<0)
		glFinish();
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return true;
}

// Let KMS wait on the write fence through the scanout BO's reservation object.
static bool fence_scanout(struct gl_renderer *r, int fd)
{
	struct { uint32_t flags; int32_t fd; } fence={.flags=2,.fd=native_fence_fd(r)}; // DMA_BUF_SYNC_WRITE
	if (fence.fd<0) return false;
	bool ok=ioctl(fd,_IOW('b',3,typeof(fence)),&fence)==0; // DMA_BUF_IOCTL_IMPORT_SYNC_FILE
	close(fence.fd);
	return ok;
}

// composite one screen and its cursor into the scanout copy, inside damage only (NULL for all)
// with pixels the damaged rows are read back too, for a framebuffer the GPU can not scan out
static enum wld_gl_present_result present_to_scanout(struct wld_renderer *base, struct wld_buffer *buffer,
                                                     struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                     const pixman_region32_t *damage,
                                                     uint32_t *pixels, size_t pitch, bool top_down,
                                                     GLuint into, int scanout_fd)
{
	struct gl_renderer *r=gl_renderer(base);
	if(!buffer || r->failed || !make_current(r)) {
		fprintf(stderr,"neuwld: present failed, buffer %p failed %d egl 0x%x\n",(void *)buffer,r->failed,eglGetError());
		return WLD_GL_PRESENT_FAILED;
	}
	// ARGON_GFX_FAIL_AFTER=N: lose the context after N presents, to test the fallback
	if(++r->presents > r->fail_after && r->fail_after) r->failed=true;
	// a GPU reset: nothing this context holds is valid any more, neuswc composites on the CPU from here
	// ARGON_GFX_RESET_AFTER=N reports one after N presents, to test this path where no reset can be forced
	if(!r->failed) {
		GLenum status=r->reset_status ? r->reset_status() : GL_NO_ERROR;
		if(status==GL_NO_ERROR && r->reset_after && r->presents > r->reset_after) status=GL_UNKNOWN_CONTEXT_RESET;
		if(status!=GL_NO_ERROR) {
			fprintf(stderr,"neuwld: the GPU was reset (status 0x%x), the GL context is lost\n",status);
			r->failed=true;
			return WLD_GL_PRESENT_FAILED;
		}
	}
	for(unsigned i=0;i<ARRAY_LENGTH(r->targets) && !r->failed;i++) {
		struct gl_target *t=&r->targets[i];
		if(t->buffer!=buffer) continue;
		// a read back lands in its own copy, the present copy is what direct scanout shows
		bool readback=pixels && !into;
		GLuint *copy_fbo=readback?&r->readback_fbo:&r->present_fbo;
		GLuint *copy_texture=readback?&r->readback_texture:&r->present_texture;
		uint32_t *copy_width=readback?&r->readback_width:&r->present_width;
		uint32_t *copy_height=readback?&r->readback_height:&r->present_height;
		bool *copy_new=readback?&r->readback_new:&r->present_new;
		if(!into && (!*copy_fbo || *copy_width!=buffer->width || *copy_height!=buffer->height)) {
			if(*copy_fbo) glDeleteFramebuffers(1,copy_fbo);
			if(*copy_texture) glDeleteTextures(1,copy_texture);
			glGenTextures(1,copy_texture);
			glBindTexture(GL_TEXTURE_2D,*copy_texture);
			glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,buffer->width,buffer->height,
			             0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
			glGenFramebuffers(1,copy_fbo);
			glBindFramebuffer(GL_FRAMEBUFFER,*copy_fbo);
			glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
			                       GL_TEXTURE_2D,*copy_texture,0);
			if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) break;
			*copy_width=buffer->width; *copy_height=buffer->height;
			*copy_new=true;
			if(!readback) r->present_resource=0;
		}
		int w=(int)buffer->width, h=(int)buffer->height;
		int x1=0, y1=0, x2=w, y2=h;
		bool use_damage=damage && (into || !*copy_new);
		if(use_damage) {
			const pixman_box32_t *e=pixman_region32_extents((pixman_region32_t *)damage);
			if(!pixman_region32_not_empty((pixman_region32_t *)damage)) x2=y2=0;
			else {
				x1=e->x1<0?0:e->x1; y1=e->y1<0?0:e->y1;
				x2=e->x2>w?w:e->x2; y2=e->y2>h?h:e->y2;
			}
		}
		if(!into) *copy_new=false;
		GLuint dst=into?into:*copy_fbo;
		// ARGON_GFX_TRACE: the damage boxes, the box drawn and how long the blit and the read take
		struct timespec ts0,ts1,ts2;
		int nboxes=0;
		if(gl_trace()) {
			if(damage) pixman_region32_rectangles((pixman_region32_t *)damage,&nboxes);
			clock_gettime(CLOCK_MONOTONIC,&ts0);
		}
		if(x2>x1 && y2>y1) {
			// the composite's rows run bottom up like any GL framebuffer, the scanout copy's top down
			// as the display reads memory, so the blit flips them
			if(gl_trace()>1) fprintf(stderr,"ARGON-GL blit %d,%d-%d,%d from fbo %u to %u\n",x1,y1,x2,y2,t->fbo,dst);
			glBindFramebuffer(GL_READ_FRAMEBUFFER,t->fbo);
			glBindFramebuffer(GL_DRAW_FRAMEBUFFER,dst);
			if(top_down)
				glBlitFramebuffer(x1,h-y2,x2,h-y1, x1,y2,x2,y1, GL_COLOR_BUFFER_BIT,GL_NEAREST);
			else
				glBlitFramebuffer(x1,h-y2,x2,h-y1, x1,h-y2,x2,h-y1, GL_COLOR_BUFFER_BIT,GL_NEAREST);
			GLenum blit_err=glGetError();
			if(blit_err!=GL_NO_ERROR) {
				fprintf(stderr,"neuwld: blit to %s failed, gl 0x%x\n",into?"scanout":"present copy",blit_err);
				r->failed=true;
			}
			if(cursor && upload(r,cursor)) {
				struct wld_buffer dummy={.width=buffer->width,.height=buffer->height};
				struct gl_target overlay={.buffer=&dummy,.fbo=dst};
				struct gl_target *saved=r->target;
				r->target=&overlay;
				// draw() places top-left coordinates for a bottom-up target, so mirror the cursor too
				if(top_down)
					draw(r,cursor_x,h-cursor_y-(int)cursor->height,cursor->width,cursor->height,
					     0,1,1,0,r->active_upload,0xffffffffu,false,true);
				else
					draw(r,cursor_x,cursor_y,cursor->width,cursor->height,
					     0,0,1,1,r->active_upload,0xffffffffu,false,true);
				r->target=saved;
			}
			if(gl_trace()) clock_gettime(CLOCK_MONOTONIC,&ts1);
			if(gl_trace()>1) fprintf(stderr,"ARGON-GL blitted, cursor done, reading %d\n",pixels!=NULL);
			if(pixels) {
				glBindFramebuffer(GL_READ_FRAMEBUFFER,*copy_fbo);
				glReadBuffer(GL_COLOR_ATTACHMENT0);
				// each damage box through one pack buffer that lives as long as the renderer: a fresh
				// staging buffer per read costs a new cpu mapping, which is slow on some drivers
				int n=1;
				pixman_box32_t whole={x1,y1,x2,y2};
				const pixman_box32_t *boxes=&whole;
				if(use_damage && pixman_region32_not_empty((pixman_region32_t *)damage))
					boxes=pixman_region32_rectangles((pixman_region32_t *)damage,&n);
				if(!r->pack_buffer) glGenBuffers(1,&r->pack_buffer);
				glBindBuffer(GL_PIXEL_PACK_BUFFER,r->pack_buffer);
				for(int b=0;b<n;b++) {
					int bx1=boxes[b].x1<x1?x1:boxes[b].x1, by1=boxes[b].y1<y1?y1:boxes[b].y1;
					int bx2=boxes[b].x2>x2?x2:boxes[b].x2, by2=boxes[b].y2>y2?y2:boxes[b].y2;
					if(bx2<=bx1 || by2<=by1) continue;
					size_t row=(size_t)(bx2-bx1)*4, size=row*(size_t)(by2-by1);
					if(size>r->pack_size) {
						glBufferData(GL_PIXEL_PACK_BUFFER,(GLsizeiptr)size,NULL,GL_STREAM_READ);
						r->pack_size=size;
					}
					// the present copy's rows run top down when top_down, bottom up otherwise
					int ry=top_down?by1:h-by2;
					glReadPixels(bx1,ry,bx2-bx1,by2-by1,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
					const uint8_t *src=glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,(GLsizeiptr)size,GL_MAP_READ_BIT);
					if(!src) {
						fprintf(stderr,"neuwld: pack buffer map failed, gl 0x%x\n",glGetError());
						r->failed=true;
						break;
					}
					for(int y=by1;y<by2;y++) {
						const uint8_t *line=src+(size_t)(top_down?y-by1:by2-1-y)*row;
						memcpy((uint8_t *)pixels+(size_t)y*pitch+(size_t)bx1*4,line,row);
					}
					glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
				}
				glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
				if(gl_trace()>1) fprintf(stderr,"ARGON-GL read back\n");
				if(gl_trace()) {
					clock_gettime(CLOCK_MONOTONIC,&ts2);
					fprintf(stderr,"ARGON-GL readback %d boxes, box %dx%d, blit %ld us, read %ld us\n",nboxes,x2-x1,y2-y1,
					        (long)((ts1.tv_sec-ts0.tv_sec)*1000000+(ts1.tv_nsec-ts0.tv_nsec)/1000),
					        (long)((ts2.tv_sec-ts1.tv_sec)*1000000+(ts2.tv_nsec-ts1.tv_nsec)/1000));
				}
			} else if(into) {
				struct timespec t0,t1;
				if(gl_trace()) clock_gettime(CLOCK_MONOTONIC,&t0);
				bool fenced=scanout_fd>=0 && fence_scanout(r,scanout_fd);
				if(!fenced) glFinish();
				if(gl_trace()) {
					clock_gettime(CLOCK_MONOTONIC,&t1);
					fprintf(stderr,"ARGON-GL scanout %s %ld us\n",fenced?"fence":"finish",
					        (long)((t1.tv_sec-t0.tv_sec)*1000000+(t1.tv_nsec-t0.tv_nsec)/1000));
				}
			} else glFlush();
		}
		GLenum err=glGetError();
		if(err!=GL_NO_ERROR) {
			fprintf(stderr,"neuwld: present failed, gl 0x%x\n",err);
			r->failed=true;
		}
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
		if(r->failed) return WLD_GL_PRESENT_FAILED;
		return pixels ? WLD_GL_PRESENT_READ_BACK : WLD_GL_PRESENT_ON_GPU;
	}
	fprintf(stderr,"neuwld: present failed, %s\n",r->failed?"context lost":"buffer is no render target");
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return WLD_GL_PRESENT_FAILED;
}

extern bool wld_nvgl_is(struct wld_renderer *base);
extern bool wld_nvgl_set_scanout_dmabufs(struct wld_renderer *base, const int *fds, int count,
                                         uint32_t width, uint32_t height, uint32_t pitch);
extern enum wld_gl_present_result wld_nvgl_present_damage(struct wld_renderer *base, struct wld_buffer *buffer,
                                                          struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                          const pixman_region32_t *damage, uint32_t *pixels, size_t pitch);
extern enum wld_gl_present_result wld_nvgl_present_scanout(struct wld_renderer *base, struct wld_buffer *buffer,
                                                           struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                           const pixman_region32_t *damage, int index);
extern const char *wld_nvgl_renderer_name(struct wld_renderer *base);

EXPORT enum wld_gl_present_result wld_gl_present_damage(struct wld_renderer *base, struct wld_buffer *buffer,
                                                       struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                       const pixman_region32_t *damage,
                                                       uint32_t *pixels, size_t pitch)
{
	if (wld_nvgl_is(base)) return wld_nvgl_present_damage(base, buffer, cursor, cursor_x, cursor_y, damage, pixels, pitch);
	return present_to_scanout(base,buffer,cursor,cursor_x,cursor_y,damage,pixels,pitch,true,0,-1);
}

EXPORT bool wld_gl_readback(struct wld_renderer *base, struct wld_buffer *buffer, uint32_t *pixels, size_t pitch)
{
	if (base->impl!=&gl_impl && !wld_nvgl_is(base)) return false;
	return wld_gl_present_damage(base,buffer,NULL,0,0,NULL,pixels,pitch)==WLD_GL_PRESENT_READ_BACK;
}

EXPORT int wld_gl_query_dmabuf_modifiers(struct wld_renderer *base, uint32_t format, int max, uint64_t *modifiers)
{
	if (base->impl!=&gl_impl || !gl_renderer(base)->nvk) return -1;
	struct gl_renderer *r=gl_renderer(base);
	PFNEGLQUERYDMABUFMODIFIERSEXTPROC query=
		(PFNEGLQUERYDMABUFMODIFIERSEXTPROC)eglGetProcAddress("eglQueryDmaBufModifiersEXT");
	EGLuint64KHR mods[32];
	EGLBoolean external[32];
	EGLint count=0;
	int n=0;
	if (max>(int)ARRAY_LENGTH(mods)) max=ARRAY_LENGTH(mods);
	if (max<=0 || !query || !query(r->display,(EGLint)format,max,mods,external,&count)) return 0;
	// NVK reports one plane for these RGB formats. The compositor uses GL_TEXTURE_2D.
	for (int i=0;i<count && i<max;i++)
		if (!external[i] && mods[i]!=0x00ffffffffffffffull) modifiers[n++]=mods[i];
	return n;
}

static void drop_output(struct gl_renderer *r, int output)
{
	PFNEGLDESTROYIMAGEKHRPROC destroy_image=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
	struct gl_scanout *o=&r->scanout[output];

	for(int i=0;i<o->count;i++) {
		if(o->fd[i]>=0) close(o->fd[i]);
		if(o->fbo[i]) glDeleteFramebuffers(1,&o->fbo[i]);
		if(o->rb[i]) glDeleteRenderbuffers(1,&o->rb[i]);
		if(o->image[i]!=EGL_NO_IMAGE_KHR && destroy_image) destroy_image(r->display,o->image[i]);
		o->fbo[i]=o->rb[i]=0;
		o->image[i]=EGL_NO_IMAGE_KHR;
	}
	o->count=0;
}

static void drop_scanout(struct gl_renderer *r)
{
	for(int i=0;i<WLD_GL_MAX_OUTPUTS;i++)
		drop_output(r,i);
}

// the display's XRGB8888 linear buffers as render targets, count 0 drops them again
// output names the display, 0 the first one
EXPORT bool wld_gl_set_output_dmabufs(struct wld_renderer *base, int output, const int *fds, int count,
                                      uint32_t width, uint32_t height, uint32_t pitch)
{
	if (wld_nvgl_is(base))
		return output==0 && wld_nvgl_set_scanout_dmabufs(base, fds, count, width, height, pitch);
	if (output<0 || output>=WLD_GL_MAX_OUTPUTS) return false;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_scanout *o=&r->scanout[output];
	PFNEGLCREATEIMAGEKHRPROC create_image=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
	PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC target_storage=
		(PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
	bool ok=true;
	GLenum status=0,glerr=GL_NO_ERROR;

	if(!make_current(r)) return false;
	drop_output(r,output);
	if(count>2 || (count && (!create_image || !target_storage))) ok=false;
	for(int i=0;i<count && ok;i++) {
		const EGLint attr[]={ EGL_WIDTH,(EGLint)width, EGL_HEIGHT,(EGLint)height,
			EGL_LINUX_DRM_FOURCC_EXT,0x34325258, // XR24
			EGL_DMA_BUF_PLANE0_FD_EXT,fds[i], EGL_DMA_BUF_PLANE0_OFFSET_EXT,0,
			EGL_DMA_BUF_PLANE0_PITCH_EXT,(EGLint)pitch,
			EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,0, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,0, EGL_NONE };
		o->count=i+1;
		o->fd[i]=r->nvk ? fcntl(fds[i],F_DUPFD_CLOEXEC,0) : -1;
		o->image[i]=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,attr);
		if(o->image[i]==EGL_NO_IMAGE_KHR) {
			// without a modifier the driver takes the buffer's own layout, linear here
			EGLint plain[ARRAY_LENGTH(attr)];
			memcpy(plain,attr,sizeof(attr));
			plain[12]=EGL_NONE;
			fprintf(stderr,"neuwld: dma-buf import with a linear modifier failed (egl 0x%x), trying without\n",eglGetError());
			o->image[i]=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,plain);
		}
		if(o->image[i]==EGL_NO_IMAGE_KHR) { ok=false; break; }
		glGenRenderbuffers(1,&o->rb[i]);
		glBindRenderbuffer(GL_RENDERBUFFER,o->rb[i]);
		target_storage(GL_RENDERBUFFER,o->image[i]);
		glGenFramebuffers(1,&o->fbo[i]);
		glBindFramebuffer(GL_FRAMEBUFFER,o->fbo[i]);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,o->rb[i]);
		status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
		glerr=glGetError();
		ok=status==GL_FRAMEBUFFER_COMPLETE && glerr==GL_NO_ERROR;
	}
	if(!ok) {
		fprintf(stderr,"neuwld: dma-buf import failed, egl 0x%x gl 0x%x fbo 0x%x\n",eglGetError(),glerr,status);
		drop_output(r,output);
	}
	o->width=width; o->height=height;
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return ok;
}

EXPORT bool wld_gl_set_scanout_dmabufs(struct wld_renderer *base, const int *fds, int count,
                                       uint32_t width, uint32_t height, uint32_t pitch)
{
	return wld_gl_set_output_dmabufs(base,0,fds,count,width,height,pitch);
}

// a dma-buf of another process as a buffer drawn from in place. NULL when the driver will not import it (a layout it cannot sample)
EXPORT struct wld_buffer *wld_gl_import_dmabuf(struct wld_renderer *base, int fd, uint32_t width, uint32_t height, uint32_t format,
                                               uint32_t pitch, uint32_t offset, uint64_t modifier)
{
	if (wld_nvgl_is(base)) return NULL;
	struct gl_renderer *r=gl_renderer(base);
	PFNEGLCREATEIMAGEKHRPROC create_image=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
	PFNGLEGLIMAGETARGETTEXTURE2DOESPROC target=(PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
	struct gl_dmabuf *d;
	// the driver takes the layout it made the buffer with when the modifier is not named
	const bool named=modifier!=0x00ffffffffffffffull;
	// Zink on NVK resolves an implicit modifier to LINEAR, even for a tiled BO.
	if (r->nvk && !named) return NULL;
	const EGLint attr[]={ EGL_WIDTH,(EGLint)width, EGL_HEIGHT,(EGLint)height,
		EGL_LINUX_DRM_FOURCC_EXT,(EGLint)format,
		EGL_DMA_BUF_PLANE0_FD_EXT,fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT,(EGLint)offset,
		EGL_DMA_BUF_PLANE0_PITCH_EXT,(EGLint)pitch,
		EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,(EGLint)(modifier&0xffffffffu), EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,(EGLint)(modifier>>32),
		EGL_NONE };
	EGLint plain[ARRAY_LENGTH(attr)];

	if(!create_image || !target || !width || !height || !make_current(r)) {
		dmabuf_trace("neuwld: cannot import a client dma-buf (EGL %p %p, context %d)\n",(void *)create_image,(void *)target,0);
		return NULL;
	}
	d=calloc(1,sizeof(*d));
	if(!d) { eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT); return NULL; }
	memcpy(plain,attr,sizeof(attr));
	plain[12]=EGL_NONE;
	d->renderer=r;
	d->image=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,named ? attr : plain);
	if(d->image==EGL_NO_IMAGE_KHR) {
		dmabuf_trace("neuwld: no EGLImage for a client dma-buf %ux%u fourcc %x modifier %llx pitch %u offset %u, egl 0x%x\n",width,height,format,
		        (unsigned long long)modifier,pitch,offset,eglGetError());
		free(d);
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
		return NULL;
	}
	glGetError();
	glGenTextures(1,&d->texture);
	glBindTexture(GL_TEXTURE_2D,d->texture);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
	target(GL_TEXTURE_2D,d->image);
	if(glGetError()!=GL_NO_ERROR) {
		dmabuf_trace("neuwld: a client dma-buf image does not bind as a texture\n");
		glDeleteTextures(1,&d->texture);
		d->texture=0;
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
		dmabuf_destroy(&d->base);
		return NULL;
	}
	if(getenv("NEUWLD_TRACE")) {
		// what the import holds, a corner of it read through a framebuffer
		GLuint fbo; uint32_t px[4]={0};
		glGenFramebuffers(1,&fbo);
		glBindFramebuffer(GL_FRAMEBUFFER,fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,d->texture,0);
		GLenum st=glCheckFramebufferStatus(GL_FRAMEBUFFER);
		glReadPixels(width/2,height/2,2,2,GL_BGRA,GL_UNSIGNED_BYTE,px);
		dmabuf_trace("neuwld: imported dma-buf %ux%u fourcc %x modifier %llx pitch %u offset %u: fbo 0x%x, middle pixels %08x %08x gl 0x%x\n",
		        width,height,format,(unsigned long long)modifier,pitch,offset,st,px[0],px[1],glGetError());
		glBindFramebuffer(GL_FRAMEBUFFER,0);
		glDeleteFramebuffers(1,&fbo);
	}
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	buffer_initialize(&d->base,&gl_dmabuf_impl,width,height,format==0x34325258 ? WLD_FORMAT_XRGB8888 : WLD_FORMAT_ARGB8888,pitch);
	return &d->base.base;
}

// composite into a scanout buffer, with its GPU write fence ready for KMS on return
EXPORT enum wld_gl_present_result wld_gl_present_output(struct wld_renderer *base, int output, struct wld_buffer *buffer,
                                                        struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                        const pixman_region32_t *damage, int index)
{
	if (wld_nvgl_is(base))
		return output==0 ? wld_nvgl_present_scanout(base, buffer, cursor, cursor_x, cursor_y, damage, index) : WLD_GL_PRESENT_FAILED;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_scanout *o=output>=0 && output<WLD_GL_MAX_OUTPUTS ? &r->scanout[output] : NULL;

	if(!o || index<0 || index>=o->count || buffer->width!=o->width || buffer->height!=o->height) {
		fprintf(stderr,"neuwld: no scanout target %d of output %d for %ux%u\n",index,output,buffer->width,buffer->height);
		return WLD_GL_PRESENT_FAILED;
	}
	return present_to_scanout(base,buffer,cursor,cursor_x,cursor_y,damage,NULL,0,true,o->fbo[index],o->fd[index]);
}

EXPORT enum wld_gl_present_result wld_gl_present_scanout(struct wld_renderer *base, struct wld_buffer *buffer,
                                                         struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                         const pixman_region32_t *damage, int index)
{
	return wld_gl_present_output(base,0,buffer,cursor,cursor_x,cursor_y,damage,index);
}

// GL interop's view of a texture, version 2 of Mesa's mesa_glinterop.h, which Mesa does not install
struct gl_interop_in {
	uint32_t version;
	unsigned target, obj, miplevel;
	uint32_t access, out_driver_data_size;
	void *out_driver_data;
};
struct gl_interop_out {
	uint32_t version;
	int dmabuf_fd;
	unsigned internal_format;
	ptrdiff_t buf_offset, buf_size;
	unsigned view_minlevel, view_numlevels, view_minlayer, view_numlayers;
	uint32_t out_driver_data_written, width, height, depth, stride;
	uint64_t modifier;
};

// the virtio-gpu resource behind the scanout copy, 0 when the driver can not say (not virgl)
EXPORT uint32_t wld_gl_scanout_resource(struct wld_renderer *base)
{
	if (wld_nvgl_is(base)) return 0;
	struct gl_renderer *r=gl_renderer(base);
	int (*export_object)(EGLDisplay, EGLContext, struct gl_interop_in *, struct gl_interop_out *);
	uint32_t resource=0;

	if(r->present_resource || !r->present_texture)
		return r->present_resource;
	// libEGL exports it, eglGetProcAddress may hand back a dispatch stub for an unknown name instead
	export_object=dlsym(RTLD_DEFAULT,"MesaGLInteropEGLExportObject");
	if(!export_object || !make_current(r))
		return 0;
	struct gl_interop_in in={ .version=2, .target=GL_TEXTURE_2D, .obj=r->present_texture,
	                          .access=0, .out_driver_data_size=sizeof(resource), .out_driver_data=&resource };
	struct gl_interop_out out={ .version=2, .dmabuf_fd=-1 };
	if(export_object(r->display,r->context,&in,&out)!=0 || out.out_driver_data_written<sizeof(resource))
		resource=0;
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	r->present_resource=resource;
	return resource;
}

// the render node the renderer draws on, so clients can draw on the same GPU: the node ARGON_GPU or the display named,
// else the one EGL reports for the display (EGL_EXT_device_query), NULL with no node (software, vtest)
EXPORT const char *wld_gl_renderer_render_node(struct wld_renderer *base)
{
	static char node[96];
	// pdnvgl draws in its own process on the NVIDIA blob, there is no render node to hand clients
	if (wld_nvgl_is(base)) return NULL;
	struct gl_renderer *r=gl_renderer(base);
	PFNEGLQUERYDISPLAYATTRIBEXTPROC query_display=(void *)eglGetProcAddress("eglQueryDisplayAttribEXT");
	PFNEGLQUERYDEVICESTRINGEXTPROC query_string=(void *)eglGetProcAddress("eglQueryDeviceStringEXT");
	EGLAttrib device=0;

	if(!strncmp(r->device,"/dev/dri/renderD",16)) return r->device;
	if(query_display && query_string && query_display(r->display,EGL_DEVICE_EXT,&device) && device) {
		const char *ext=query_string((EGLDeviceEXT)device,EGL_EXTENSIONS);
		const char *file=ext && strstr(ext,"EGL_EXT_device_drm_render_node") ?
			query_string((EGLDeviceEXT)device,EGL_DRM_RENDER_NODE_FILE_EXT) : NULL;

		if(file && !strncmp(file,"/dev/dri/renderD",16)) {
			snprintf(node,sizeof(node),"%s",file);
			return node;
		}
	}
	return NULL;
}

// what the renderer runs on, for the log and to turn down software rasterisers
EXPORT const char *wld_gl_renderer_name(struct wld_renderer *base)
{
	if (wld_nvgl_is(base)) return wld_nvgl_renderer_name(base);
	static char name[128];
	struct gl_renderer *r=gl_renderer(base);

	if(!make_current(r)) return "";
	snprintf(name,sizeof(name),"%s",(const char *)glGetString(GL_RENDERER));
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return name;
}

