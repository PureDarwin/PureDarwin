// SPDX-License-Identifier: MIT
// pdgldemo: gles2 on the gpu, offscreen through egl surfaceless, each frame streamed to /dev/pdfb
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "pdfb_proto.h"
#include "pdfb_tx.h"

static int fd = -1;
static uint32_t W = 640, H = 480, format = PDFB_RGB565;
static uint32_t acked, sent;
static float spin = 0.03f;
static struct pdfb_tx tx;

static double
now_ms(void)
{
	struct timeval t;
	gettimeofday(&t, NULL);
	return t.tv_sec * 1e3 + t.tv_usec / 1e3;
}

// acks pace the stream, keys change the spin, so the input path shows too
static void
read_host(void)
{
	static unsigned char buf[4096];
	fd_set rs;
	struct timeval tv = { 0, 0 };

	FD_ZERO(&rs);
	FD_SET(fd, &rs);
	while (select(fd + 1, &rs, NULL, NULL, &tv) > 0) {
		ssize_t n = read(fd, buf, sizeof(buf));
		if (n <= 0)
			return;
		for (ssize_t off = 0; off + (ssize_t)sizeof(struct pdfb_header) <= n;) {
			struct pdfb_header h;
			memcpy(&h, buf + off, sizeof(h));
			if (h.magic != PDFB_MAGIC)
				break;
			if (h.type == PDFB_ACK)
				acked = h.seq;
			if (h.type == PDFB_HELLO)
				pdfb_tx_refresh(&tx);
			if (h.type == PDFB_INPUT && h.length >= sizeof(struct pdfb_input)) {
				struct pdfb_input in;
				memcpy(&in, buf + off + sizeof(h), sizeof(in));
				if (in.kind == PDFB_KEY && in.value && in.code == 0xff52)	// up
					spin *= 1.5f;
				if (in.kind == PDFB_KEY && in.value && in.code == 0xff54)	// down
					spin /= 1.5f;
			}
			off += sizeof(h) + h.length;
		}
		FD_SET(fd, &rs);
	}
}

static GLuint
shader(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	GLint ok = 0;

	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetShaderInfoLog(s, sizeof(log), NULL, log);
		fprintf(stderr, "pdgldemo: shader: %s\n", log);
		exit(1);
	}
	return s;
}

static const char *vs =
	"attribute vec2 pos; attribute vec3 col; uniform float a; varying vec3 c;\n"
	"void main() {\n"
	"  float s = sin(a), k = cos(a);\n"
	"  gl_Position = vec4(pos.x * k - pos.y * s, -(pos.x * s + pos.y * k), 0.0, 1.0);\n"
	"  c = col;\n"
	"}\n";
static const char *fs =
	"precision mediump float; varying vec3 c; uniform float t;\n"
	"void main() { gl_FragColor = vec4(c * (0.75 + 0.25 * sin(t + gl_FragCoord.x * 0.05)), 1.0); }\n";

int
main(int argc, char **argv)
{
	int frames = -1;

	setvbuf(stdout, NULL, _IOLBF, 0);
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
			sscanf(argv[++i], "%ux%u", &W, &H);
		else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc)
			frames = atoi(argv[++i]);
		else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc)
			format = strcmp(argv[++i], "8888") == 0 ? PDFB_XRGB8888 : PDFB_RGB565;
	}

	PFNEGLGETPLATFORMDISPLAYEXTPROC get_display =
	    (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	EGLDisplay dpy = get_display(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
	EGLint major, minor;
	if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &major, &minor)) {
		fprintf(stderr, "pdgldemo: no egl display\n");
		return 1;
	}
	eglBindAPI(EGL_OPENGL_ES_API);
	static const EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ctx_attr);
	if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
		fprintf(stderr, "pdgldemo: no gles context\n");
		return 1;
	}
	printf("pdgldemo: %s, %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));

	GLuint rb, fbo;
	glGenRenderbuffers(1, &rb);
	glBindRenderbuffer(GL_RENDERBUFFER, rb);
	glRenderbufferStorage(GL_RENDERBUFFER, format == PDFB_RGB565 ? GL_RGB565 : GL_RGBA8_OES, W, H);
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		fprintf(stderr, "pdgldemo: framebuffer incomplete\n");
		return 1;
	}
	GLuint prog = glCreateProgram();
	glAttachShader(prog, shader(GL_VERTEX_SHADER, vs));
	glAttachShader(prog, shader(GL_FRAGMENT_SHADER, fs));
	glBindAttribLocation(prog, 0, "pos");
	glBindAttribLocation(prog, 1, "col");
	glLinkProgram(prog);
	glUseProgram(prog);
	GLint ua = glGetUniformLocation(prog, "a"), ut = glGetUniformLocation(prog, "t");
	static const GLfloat tri[] = { 0.0f, 0.8f, -0.7f, -0.6f, 0.7f, -0.6f };
	static const GLfloat col[] = { 1, 0.2f, 0.2f, 0.2f, 1, 0.2f, 0.2f, 0.4f, 1 };
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, tri);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, col);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glViewport(0, 0, W, H);
	// the gl can often hand back the stream's own format, straight into the sender's buffer
	GLint rf = 0, rt = 0;
	glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_FORMAT, &rf);
	glGetIntegerv(GL_IMPLEMENTATION_COLOR_READ_TYPE, &rt);
	const char *ext = (const char *)glGetString(GL_EXTENSIONS);
	int direct = format == PDFB_RGB565 ? rf == GL_RGB && rt == GL_UNSIGNED_SHORT_5_6_5 :
	    ext != NULL && strstr(ext, "GL_EXT_read_format_bgra") != NULL;
	printf("pdgldemo: read format 0x%x type 0x%x, %s\n", rf, rt, direct ? "direct" : "converted");

	fd = open("/dev/pdfb", O_RDWR);
	if (fd < 0) {
		perror("/dev/pdfb");
		return 1;
	}
	unsigned char *px = malloc((size_t)W * H * 4);
	if (pdfb_tx_start(&tx, fd, W, H, format) != 0) {
		perror("pdgldemo: start");
		return 1;
	}

	struct timeval t0, t1;
	uint64_t b0 = 0;
	double t_pace = 0, t_draw = 0, t_buf = 0, t_read = 0;
	float angle = 0;
	gettimeofday(&t0, NULL);
	for (uint32_t seq = 1; frames < 0 || (int)seq <= frames; seq++) {
		double ta = now_ms();
		read_host();
		for (int waited = 0; sent > acked + 2 && waited < 100; waited++) {
			usleep(1000);
			read_host();
		}
		double tb = now_ms();
		angle += spin;
		glClearColor(0.05f, 0.05f, 0.1f, 1);
		glClear(GL_COLOR_BUFFER_BIT);
		glUniform1f(ua, angle);
		glUniform1f(ut, angle * 3);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		double tc = now_ms();
		// the scene is drawn upside down, so gl's bottom up rows are the stream's top down
		unsigned char *out = pdfb_tx_frame(&tx);
		if (out == NULL) {
			perror("pdgldemo: write");
			return 1;
		}
		double td = now_ms();
		if (direct) {
			glReadPixels(0, 0, W, H, format == PDFB_RGB565 ? GL_RGB : GL_BGRA_EXT,
			    format == PDFB_RGB565 ? GL_UNSIGNED_SHORT_5_6_5 : GL_UNSIGNED_BYTE, out);
		} else {
			glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
			const unsigned char *s = px;
			for (size_t i = 0; i < (size_t)W * H; i++, s += 4) {
				if (format == PDFB_RGB565)
					((uint16_t *)out)[i] = (uint16_t)((s[0] >> 3) << 11 | (s[1] >> 2) << 5 | (s[2] >> 3));
				else
					((uint32_t *)out)[i] = (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2];
			}
		}
		pdfb_tx_submit(&tx, seq);
		double te = now_ms();
		// where a frame's time goes: pacing, drawing, a free buffer, readback (which waits on the gpu)
		t_pace += tb - ta;
		t_draw += tc - tb;
		t_buf += td - tc;
		t_read += te - td;
		sent = seq;
		if (seq % 60 == 0) {
			gettimeofday(&t1, NULL);
			double s = (t1.tv_sec - t0.tv_sec) + (t1.tv_usec - t0.tv_usec) / 1e6;
			uint64_t b1 = pdfb_tx_bytes(&tx);
			printf("pdgldemo: %.1f fps, %.1f MB/s, ms per frame: pace %.1f draw %.1f buffer %.1f read %.1f\n",
			    60 / s, (b1 - b0) / s / 1e6, t_pace / 60, t_draw / 60, t_buf / 60, t_read / 60);
			t_pace = t_draw = t_buf = t_read = 0;
			t0 = t1;
			b0 = b1;
		}
	}
	pdfb_tx_drain(&tx);
	return 0;
}
