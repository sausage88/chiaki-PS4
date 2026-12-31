#include "chiaki/orbis_compat.h" // 06.15: FreeBSD CLOCK_MONOTONIC
#include "display.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>
#include <orbis/Pigletv2VSH.h>

#include <libavutil/imgutils.h>

#include "convert.h"
#include "video.h"


void logf_(const char *fmt, ...);

#define SCREEN_W 1920
#define SCREEN_H 1080
#define MIN_GAP_MS 12 // between two new frames; under the 16.7 of 60 fps, so that a late one is caught up

static double now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

/* ---------------------------------------------------------------- Piglet (GPU) ---------------------- */

const char *sceKernelGetFsSandboxRandomWord(void);

typedef struct
{
	char *ident;
	unsigned char hash[16];
	uint64_t len;
	unsigned char *code;
} OrbisShaderBlob;
extern OrbisShaderBlob scePrecompiledShaderEntries[];

static bool g_pgl;
static EGLDisplay g_dpy = EGL_NO_DISPLAY;
static EGLSurface g_surf = EGL_NO_SURFACE;
static EGLContext g_ctx = EGL_NO_CONTEXT;
static OrbisPglWindow g_win;

// Path A: YUV planes as three luminance textures, converted by our own shader (needs the runtime compiler).
static GLuint g_yuv_prog, g_tex_y, g_tex_u, g_tex_v;
static GLint g_yuv_a_pos;
// Path B: no compiler. swscale converts to RGBA on the CPU; the system's precompiled texmap shader draws it.
static GLuint g_rgb_prog, g_tex_rgba, g_tex_ui;
static int g_ui_w, g_ui_h;
static GLint g_rgb_u_model, g_rgb_u_proj, g_rgb_u_texmat, g_rgb_u_samp, g_rgb_u_opacity, g_rgb_a_vertex;
static uint8_t *g_rgba;
static int g_tex_w, g_tex_h;

static int load_sys_module(const char *name)
{
	char path[256];
	const char *word = sceKernelGetFsSandboxRandomWord();
	snprintf(path, sizeof(path), "/%s/common/lib/%s", word ? word : "", name);
	int start = 0;
	int h = sceKernelLoadStartModule(path, 0, 0, 0, 0, &start);
	logf_("display: load %s = %#x", name, (unsigned)h);
	return h;
}

static bool pgl_egl(void)
{
	OrbisPglConfig cfg;
	memset(&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.flags = ORBIS_PGL_FLAGS_USE_COMPOSITE_EXT | ORBIS_PGL_FLAGS_USE_FLEXIBLE_MEMORY | 0x60;
	cfg.processOrder = 1;
	// 05.10: Lumen's 250 + 512 MB left the hardware decoder short of 55 MB of direct memory (0x80020023, 05.09).
	// We draw one 1080p back buffer and a 720p texture: far less is plenty.
	cfg.systemSharedMemorySize = 64ull * 1024 * 1024;
	cfg.videoSharedMemorySize = 128ull * 1024 * 1024;
	cfg.maxMappedFlexibleMemory = 170ull * 1024 * 1024;
	cfg.drawCommandBufferSize = 1u * 1024 * 1024;
	cfg.lcueResourceBufferSize = 1u * 1024 * 1024;
	cfg.dbgPosCmd_0x40 = SCREEN_W;
	cfg.dbgPosCmd_0x44 = SCREEN_H;
	cfg.unk_0x5C = 2;
	if(!scePigletSetConfigurationVSH(&cfg))
	{
		logf_("display: scePigletSetConfigurationVSH failed");
		return false;
	}
	memset(&g_win, 0, sizeof(g_win));
	g_win.uWidth = SCREEN_W;
	g_win.uHeight = SCREEN_H;
	EGLint attribs[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
		EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_SAMPLE_BUFFERS, 0, EGL_SAMPLES, 0,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_NONE };
	EGLint ctx_attribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLint win_attribs[] = { EGL_RENDER_BUFFER, EGL_BACK_BUFFER, EGL_NONE };
	EGLConfig config;
	EGLint ncfg = 0, major = 0, minor = 0;
	g_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	int step = 0;
	if(g_dpy == EGL_NO_DISPLAY) step = 1;
	else if(!eglInitialize(g_dpy, &major, &minor)) step = 2;
	else if(!eglBindAPI(EGL_OPENGL_ES_API)) step = 3;
	else if(!eglChooseConfig(g_dpy, attribs, &config, 1, &ncfg) || ncfg < 1) step = 4;
	else if((g_surf = eglCreateWindowSurface(g_dpy, config, &g_win, win_attribs)) == EGL_NO_SURFACE) step = 5;
	else if((g_ctx = eglCreateContext(g_dpy, config, EGL_NO_CONTEXT, ctx_attribs)) == EGL_NO_CONTEXT) step = 6;
	else if(!eglMakeCurrent(g_dpy, g_surf, g_surf, g_ctx)) step = 7;
	if(step)
	{
		logf_("display: EGL failed at step %d, error %#x", step, eglGetError());
		return false;
	}
	// 03.10: with interval 1 the first eglSwapBuffers never returned (03.09); Lumen runs its UI at 0
	eglSwapInterval(g_dpy, 0);
	logf_("display: EGL %d.%d", major, minor);
	return true;
}

static const char *yuv_vs =
	"attribute vec2 a_pos;\n"
	"varying vec2 v_uv;\n"
	"void main() {\n"
	"  v_uv = vec2(a_pos.x * 0.5 + 0.5, 0.5 - a_pos.y * 0.5);\n"
	"  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
	"}\n";

// BT.709, limited range: what the PS5 sends for HD
static const char *yuv_fs =
	"precision mediump float;\n"
	"varying vec2 v_uv;\n"
	"uniform sampler2D s_y, s_u, s_v;\n"
	"void main() {\n"
	"  float y = 1.1644 * (texture2D(s_y, v_uv).r - 0.0625);\n"
	"  float u = texture2D(s_u, v_uv).r - 0.5;\n"
	"  float v = texture2D(s_v, v_uv).r - 0.5;\n"
	"  gl_FragColor = vec4(y + 1.7927 * v, y - 0.2132 * u - 0.5329 * v, y + 2.1124 * u, 1.0);\n"
	"}\n";

static GLuint compile(GLenum type, const char *src)
{
	GLuint sh = glCreateShader(type);
	glShaderSource(sh, 1, &src, NULL);
	glCompileShader(sh);
	GLint ok = 0;
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if(!ok)
	{
		char log[256] = "";
		glGetShaderInfoLog(sh, sizeof(log), NULL, log);
		logf_("display: shader compile failed (gl error %#x): %s", glGetError(), log);
		glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static bool pgl_yuv_program(void)
{
	GLuint vs = compile(GL_VERTEX_SHADER, yuv_vs);
	GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, yuv_fs) : 0;
	if(!fs)
	{
		if(vs)
			glDeleteShader(vs);
		return false;
	}
	g_yuv_prog = glCreateProgram();
	glAttachShader(g_yuv_prog, vs);
	glAttachShader(g_yuv_prog, fs);
	glLinkProgram(g_yuv_prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	GLint ok = 0;
	glGetProgramiv(g_yuv_prog, GL_LINK_STATUS, &ok);
	if(!ok)
	{
		logf_("display: YUV program link failed");
		glDeleteProgram(g_yuv_prog);
		g_yuv_prog = 0;
		return false;
	}
	glUseProgram(g_yuv_prog);
	glUniform1i(glGetUniformLocation(g_yuv_prog, "s_y"), 0);
	glUniform1i(glGetUniformLocation(g_yuv_prog, "s_u"), 1);
	glUniform1i(glGetUniformLocation(g_yuv_prog, "s_v"), 2);
	g_yuv_a_pos = glGetAttribLocation(g_yuv_prog, "a_pos");
	return true;
}

static bool fetch_shader(const char *name, unsigned char **code, uint64_t *len)
{
	for(OrbisShaderBlob *e = scePrecompiledShaderEntries; e->ident; e++)
		if(!strcmp(name, e->ident))
		{
			*code = e->code;
			*len = e->len;
			return true;
		}
	return false;
}

static bool pgl_rgb_program(void)
{
	unsigned char *vcode, *fcode;
	uint64_t vlen, flen;
	if(!fetch_shader("texmap/v_2.vert", &vcode, &vlen) || !fetch_shader("texmap/f_2.frag", &fcode, &flen))
	{
		logf_("display: no precompiled texmap shaders");
		return false;
	}
	GLuint vs = glCreateShader(GL_VERTEX_SHADER), fs = glCreateShader(GL_FRAGMENT_SHADER);
	g_rgb_prog = glCreateProgram();
	glShaderBinary(1, &vs, 0, vcode, (GLsizei)vlen);
	glShaderBinary(1, &fs, 0, fcode, (GLsizei)flen);
	glAttachShader(g_rgb_prog, vs);
	glAttachShader(g_rgb_prog, fs);
	glLinkProgram(g_rgb_prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	if(glGetError())
	{
		logf_("display: texmap link failed");
		return false;
	}
	g_rgb_u_model = glGetUniformLocation(g_rgb_prog, "u_modelViewMatrix");
	g_rgb_u_proj = glGetUniformLocation(g_rgb_prog, "u_projectionMatrix");
	g_rgb_u_texmat = glGetUniformLocation(g_rgb_prog, "u_textureSpaceMatrix");
	g_rgb_u_samp = glGetUniformLocation(g_rgb_prog, "s_sampler");
	g_rgb_u_opacity = glGetUniformLocation(g_rgb_prog, "u_opacity");
	g_rgb_a_vertex = glGetAttribLocation(g_rgb_prog, "a_vertex");
	return true;
}

static GLuint new_tex(void)
{
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}

static bool pgl_init(void)
{
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);
	if(load_sys_module("libScePigletv2VSH.sprx") < 0 || load_sys_module("libScePrecompiledShaders.sprx") < 0)
		return false;
	load_sys_module("libSceShaccVSH.sprx"); // the runtime shader compiler, if this firmware has it
	if(!pgl_egl())
		return false;
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	// 06.02: the menu is an RGBA texture drawn by the system's texmap shader, whatever the video takes
	if(!pgl_rgb_program())
		return false;
	g_tex_rgba = new_tex();
	g_tex_ui = new_tex();
	if(pgl_yuv_program())
	{
		g_tex_y = new_tex();
		g_tex_u = new_tex();
		g_tex_v = new_tex();
		logf_("display: piglet, YUV converted on the GPU");
	}
	else
		logf_("display: piglet, YUV converted by swscale (no shader compiler)");
	return true;
}

static void pgl_rect(int x, int y, int w, int h, float r, float g, float b)
{
	glEnable(GL_SCISSOR_TEST);
	glScissor(x, SCREEN_H - y - h, w, h);
	glClearColor(r, g, b, 1.f);
	glClear(GL_COLOR_BUFFER_BIT);
	glDisable(GL_SCISSOR_TEST);
}

// The frame into its texture(s). convert_ms: the part spent in convert.c.
static bool pgl_upload(const AVFrame *f, double *convert_ms)
{
	int w = f->width, h = f->height;
	bool resize = w != g_tex_w || h != g_tex_h;
	*convert_ms = 0;
	if(resize)
	{
		free(g_rgba);
		g_rgba = malloc((size_t)w * h * 4);
	}
	if(!g_rgba)
		return false;
	if(g_yuv_prog)
	{
		GLuint texs[3] = { g_tex_y, g_tex_u, g_tex_v };
		for(int i = 0; i < 3; i++)
		{
			int pw = i ? w / 2 : w, ph = i ? h / 2 : h;
			// GLES2 has no row length, and the decoder's lines are longer than the picture's
			av_image_copy_plane(g_rgba, pw, f->data[i], f->linesize[i], pw, ph);
			glBindTexture(GL_TEXTURE_2D, texs[i]);
			if(resize)
				glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, pw, ph, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, g_rgba);
			else
				glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, pw, ph, GL_LUMINANCE, GL_UNSIGNED_BYTE, g_rgba);
		}
	}
	else
	{
		double t0 = now_ms();
		if(!convert_yuv420((const uint8_t *const *)f->data, f->linesize, w, h, g_rgba))
			return false;
		*convert_ms = now_ms() - t0;
		glBindTexture(GL_TEXTURE_2D, g_tex_rgba);
		if(resize)
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_rgba);
		else
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, g_rgba);
	}
	g_tex_w = w;
	g_tex_h = h;
	return true;
}

static void pgl_draw_rgba(GLuint tex);

static void pgl_draw_video(void)
{
	glViewport(0, 0, SCREEN_W, SCREEN_H);
	if(g_yuv_prog)
	{
		static const GLfloat quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
		glUseProgram(g_yuv_prog);
		GLuint texs[3] = { g_tex_y, g_tex_u, g_tex_v };
		for(int i = 0; i < 3; i++)
		{
			glActiveTexture(GL_TEXTURE0 + i);
			glBindTexture(GL_TEXTURE_2D, texs[i]);
		}
		glVertexAttribPointer(g_yuv_a_pos, 2, GL_FLOAT, GL_FALSE, 0, quad);
		glEnableVertexAttribArray(g_yuv_a_pos);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		glActiveTexture(GL_TEXTURE0);
		return;
	}
	pgl_draw_rgba(g_tex_rgba);
}

// texmap: unit quad scaled to the screen in pixels (Lumen's piglet_gfx.c draw_tex)
static void pgl_draw_rgba(GLuint tex)
{
	static const GLfloat v[] = { 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0 };
	float model[16] = { 0 }, proj[16] = { 0 }, tmat[16] = { 0 };
	model[0] = SCREEN_W; model[5] = SCREEN_H; model[10] = model[15] = 1;
	proj[0] = 2.f / SCREEN_W; proj[5] = -2.f / SCREEN_H; proj[10] = -1; proj[12] = -1; proj[13] = 1; proj[15] = 1;
	tmat[0] = tmat[5] = tmat[10] = tmat[15] = 1;
	glUseProgram(g_rgb_prog);
	glUniform1f(g_rgb_u_opacity, 1.f);
	glUniformMatrix4fv(g_rgb_u_model, 1, GL_FALSE, model);
	glUniformMatrix4fv(g_rgb_u_proj, 1, GL_FALSE, proj);
	glUniformMatrix4fv(g_rgb_u_texmat, 1, GL_FALSE, tmat);
	glVertexAttribPointer(g_rgb_a_vertex, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), v);
	glEnableVertexAttribArray(g_rgb_a_vertex);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, tex);
	glUniform1i(g_rgb_u_samp, 0);
	glDrawArrays(GL_TRIANGLES, 0, 6);
}

/* ---------------------------------------------------------------- common ---------------------------- */

bool display_init(void)
{
	// 03.10: Piglet only. The SDL fallback linked VideoOut, which Lumen keeps out next to Piglet.
	g_pgl = pgl_init();
	if(!g_pgl)
		logf_("display: piglet unavailable, no screen");
	return g_pgl;
}

const char *display_backend(void)
{
	return g_pgl ? (g_yuv_prog ? "piglet-yuv" : "piglet-swscale") : "none";
}

bool display_frame(const uint32_t *ui, int ui_w, int ui_h, bool ui_dirty, bool show_video)
{
	if(!g_pgl)
		return false;
	static double last_new, last_swap;
	static bool on_screen; // the last swap showed the video
	bool fresh = false, video = false;
	double t0 = now_ms(), convert = 0, texture = 0;
	if(show_video)
	{
		// Two frames that arrive together are shown one after the other, not one on top of the other
		AVFrame *f = t0 - last_new >= MIN_GAP_MS ? video_take() : NULL;
		if(f)
		{
			last_new = t0;
			fresh = pgl_upload(f, &convert);
			av_frame_free(&f);
			texture = now_ms() - t0 - convert;
		}
		video = g_tex_w > 0;
		// Nothing new: leave the screen alone, the next frame should not wait for a needless swap
		if(video && !fresh && on_screen && t0 - last_swap < 100)
			return true;
	}
	on_screen = video;
	glViewport(0, 0, SCREEN_W, SCREEN_H);
	if(video)
		pgl_draw_video();
	else if(ui)
	{
		// 06.02: the menu canvas, uploaded only when it changed
		glBindTexture(GL_TEXTURE_2D, g_tex_ui);
		if(ui_w != g_ui_w || ui_h != g_ui_h)
		{
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ui_w, ui_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, ui);
			g_ui_w = ui_w;
			g_ui_h = ui_h;
		}
		else if(ui_dirty)
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ui_w, ui_h, GL_RGBA, GL_UNSIGNED_BYTE, ui);
		pgl_draw_rgba(g_tex_ui);
	}
	else
		pgl_rect(0, 0, SCREEN_W, SCREEN_H, 0.06f, 0.07f, 0.1f);
	double t1 = now_ms();
	if(!eglSwapBuffers(g_dpy, g_surf))
	{
		static int warned;
		if(!warned++)
			logf_("display: eglSwapBuffers error %#x", eglGetError());
	}
	last_swap = now_ms();
	if(fresh)
		video_note_draw(convert, texture, last_swap - t1);
	return video;
}
