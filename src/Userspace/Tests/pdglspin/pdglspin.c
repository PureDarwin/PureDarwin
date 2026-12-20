// SPDX-License-Identifier: MIT
// pdglspin: a spinning gles2 triangle drawn by the gpu on mesa's surfaceless egl platform, read back
// each frame and shown on the console framebuffer (pdfb), scaled up to fill it

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "pdfb.h"

static const char *vs_src =
	"attribute vec2 pos;\n"
	"attribute vec3 col;\n"
	"uniform float angle;\n"
	"varying vec3 c;\n"
	"void main() {\n"
	"  float s = sin(angle), k = cos(angle);\n"
	"  gl_Position = vec4(k * pos.x - s * pos.y, (s * pos.x + k * pos.y) * 16.0 / 9.0, 0.0, 1.0);\n"
	"  c = col;\n"
	"}\n";
static const char *fs_src =
	"precision mediump float;\n"
	"varying vec3 c;\n"
	"void main() { gl_FragColor = vec4(c, 1.0); }\n";

static GLuint
shader(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	GLint ok = 0;
	char log[512];

	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		glGetShaderInfoLog(s, sizeof(log), NULL, log);
		printf("pdglspin: shader compile failed: %s\n", log);
	}
	return s;
}

static double
now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int
main(int argc, char **argv)
{
	static const GLfloat tri[] = { 0.0f, 0.5f, -0.45f, -0.3f, 0.45f, -0.3f };
	static const GLfloat col[] = { 1, 0.3f, 0, 0, 0.8f, 0.3f, 0.2f, 0.4f, 1 };
	PFNEGLGETPLATFORMDISPLAYEXTPROC get_display;
	double seconds = argc > 1 ? atof(argv[1]) : 20, t0, t;
	struct pdfb fb;
	uint32_t w, h, scale, frames = 0;
	uint8_t *px;
	EGLDisplay dpy;
	EGLContext ctx;
	EGLint major, minor;
	GLuint fbo, rb, prog;
	GLint angle;
	int checked = 0;

	if (pdfb_open(&fb) != 0) {
		printf("pdglspin: no framebuffer\n");
		return 1;
	}
	// the largest integer scale that leaves a 16:9 render size of at least 160 wide
	scale = fb.width / 320 > 0 ? fb.width / 320 : 1;
	w = fb.width / scale;
	h = fb.height / scale;
	printf("pdglspin: framebuffer %ux%u, rendering %ux%u scaled by %u\n", fb.width, fb.height, w, h, scale);

	get_display = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	if (get_display == NULL)
		return 1;
	dpy = get_display(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
	if (!eglInitialize(dpy, &major, &minor)) {
		printf("pdglspin: eglInitialize failed: 0x%x\n", eglGetError());
		return 1;
	}
	eglBindAPI(EGL_OPENGL_ES_API);
	{
		static const EGLint attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
		ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attrs);
	}
	if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
		printf("pdglspin: context failed: 0x%x\n", eglGetError());
		return 1;
	}
	printf("pdglspin: GL_RENDERER %s\n", glGetString(GL_RENDERER));

	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glGenRenderbuffers(1, &rb);
	glBindRenderbuffer(GL_RENDERBUFFER, rb);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8_OES, w, h);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		printf("pdglspin: framebuffer incomplete\n");
		return 1;
	}
	prog = glCreateProgram();
	glAttachShader(prog, shader(GL_VERTEX_SHADER, vs_src));
	glAttachShader(prog, shader(GL_FRAGMENT_SHADER, fs_src));
	glBindAttribLocation(prog, 0, "pos");
	glBindAttribLocation(prog, 1, "col");
	glLinkProgram(prog);
	glUseProgram(prog);
	angle = glGetUniformLocation(prog, "angle");
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, tri);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, col);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glViewport(0, 0, w, h);

	px = malloc((size_t)w * h * 4);
	t0 = now();
	do {
		t = now() - t0;
		glClearColor(0.05f, 0.05f, 0.15f + 0.1f * (float)sin(t), 1);
		glClear(GL_COLOR_BUFFER_BIT);
		glUniform1f(angle, (float)t);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
		if (!checked) {
			// the first frame: the centre is inside the triangle, a corner is the clear colour
			uint8_t *c = px + ((size_t)(h / 2) * w + w / 2) * 4, *k = px;
			printf("pdglspin: first frame centre %02x%02x%02x, corner %02x%02x%02x\n",
			    c[0], c[1], c[2], k[0], k[1], k[2]);
			checked = 1;
		}
		// gl rows run bottom up, so the image goes to the screen flipped back row by row
		for (uint32_t y = 0; y < h / 2; y++) {
			uint32_t *a = (uint32_t *)(px + (size_t)y * w * 4), *b = (uint32_t *)(px + (size_t)(h - 1 - y) * w * 4);
			for (uint32_t x = 0; x < w; x++) {
				uint32_t v = a[x];
				a[x] = b[x];
				b[x] = v;
			}
		}
		pdfb_blit(&fb, px, w, h, (size_t)w * 4, scale, 1);
		frames++;
	} while (now() - t0 < seconds);
	printf("pdglspin: %u frames in %.1f s, %.1f fps, glGetError 0x%x\n", frames, now() - t0,
	    frames / (now() - t0), glGetError());
	{
		// the screen's centre after the last frame, read back through the framebuffer mapping
		uint32_t v = *(volatile uint32_t *)(fb.base + (size_t)(fb.height / 2) * fb.stride + (size_t)(fb.width / 2) * 4);
		printf("pdglspin: framebuffer centre now %06x\n", v & 0xffffff);
	}
	pdfb_close(&fb);
	return 0;
}
