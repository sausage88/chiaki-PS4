#include "hwdec.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <orbis/libkernel.h>

void logf_(const char *fmt, ...);
const char *sceKernelGetFsSandboxRandomWord(void);

/*
 * 05.08: libSceVideodec (the first PS4 decoder API), not libSceVideodec2.
 * Videodec2 (05.01-05.07, structs from shadPS4 and EVO-PLAYER-PS5 / ProsperoLight) only takes resource_type 1,
 * the compute-queue path, and sceVideodec2AllocateComputeQueue dies in our process whatever pipe/queue it is
 * given (0/0, 4/7): with the system caps Piglet needs, we apparently may not map a GPU compute queue.
 * Videodec v1 has no compute queue: CPU memory and CPU+GPU memory only. Structs: shadPS4 videodec.h.
 */

typedef struct
{
	uint64_t this_size;
	uint32_t codec_type;
	uint32_t profile;
	uint32_t max_level;
	int32_t max_frame_width;
	int32_t max_frame_height;
	int32_t max_dpb_frame_count;
	uint64_t flags;
} VdecConfig;
_Static_assert(sizeof(VdecConfig) == 0x28, "VdecConfig");

typedef struct
{
	uint64_t this_size;
	uint64_t cpu_memory_size;
	void *cpu_memory;
	uint64_t cpu_gpu_memory_size;
	void *cpu_gpu_memory;
	uint64_t max_frame_buffer_size;
	uint32_t frame_buffer_alignment;
} VdecResource;
_Static_assert(sizeof(VdecResource) == 0x38, "VdecResource");

typedef struct
{
	uint64_t this_size;
	void *handle;
	uint64_t version;
} VdecCtrl;
_Static_assert(sizeof(VdecCtrl) == 0x18, "VdecCtrl");

typedef struct
{
	uint64_t this_size;
	void *frame_buffer;
	uint64_t frame_buffer_size;
} VdecFrameBuffer;
_Static_assert(sizeof(VdecFrameBuffer) == 0x18, "VdecFrameBuffer");

typedef struct
{
	uint64_t this_size;
	uint32_t is_valid;
	uint32_t codec_type;
	uint32_t frame_width;
	uint32_t frame_pitch;
	uint32_t frame_height;
	uint32_t is_error_pic;
	uint64_t pts;
	uint64_t attached;
	uint8_t codec[64];
} VdecPicture;
_Static_assert(sizeof(VdecPicture) == 0x70, "VdecPicture");

typedef struct
{
	uint64_t this_size;
	void *au_data;
	uint64_t au_size;
	uint64_t pts;
	uint64_t dts;
	uint64_t attached;
} VdecInput;
_Static_assert(sizeof(VdecInput) == 0x30, "VdecInput");

// OpenOrbis' Videodec.h declares these `void f()`; ours carry shadPS4's signatures (not included together).
int sceVideodecQueryResourceInfo(const VdecConfig *cfg, VdecResource *res);
int sceVideodecCreateDecoder(const VdecConfig *cfg, const VdecResource *res, VdecCtrl *ctrl);
int sceVideodecDecode(VdecCtrl *ctrl, const VdecInput *in, VdecFrameBuffer *fb, VdecPicture *pic);

// Every struct the library writes sits in a zeroed static block with room to spare (a longer PS4 struct
// written over a stack one dies silently in __stack_chk_fail).
#define HWDEC_SLACK 256
#define PADDED(T, name) static union { T v; uint8_t pad[sizeof(T) + HWDEC_SLACK]; } name
PADDED(VdecConfig, g_cfg);
PADDED(VdecResource, g_res);
PADDED(VdecCtrl, g_ctrl);

#define HWDEC_INPUT_BYTES (2u << 20)
static bool g_ready;
static void *g_fb;
static uint8_t *g_in; // the AU is copied here, into CPU+GPU memory
static uint32_t g_fed, g_out, g_err;
static double g_ms, g_ms_max;
static bool g_dumped;

static double now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

// Direct memory mapped CPU+GPU read/write (prot 0x33), 16 KiB aligned.
static void *dmem(uint64_t size, int type, const char *what)
{
	if(!size)
		return NULL;
	const uint64_t align = 0x4000;
	size = (size + align - 1) & ~(align - 1);
	off_t phys = 0;
	int r = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, align, type, &phys);
	if(r < 0)
	{
		logf_("hwdec: %s: AllocateDirectMemory(%llu KB, type %d) %#x", what, (unsigned long long)(size / 1024), type, r);
		return NULL;
	}
	void *addr = NULL;
	r = sceKernelMapDirectMemory(&addr, size, 0x33, 0, phys, align);
	if(r < 0)
	{
		logf_("hwdec: %s: MapDirectMemory %#x", what, r);
		return NULL;
	}
	logf_("hwdec: %s: %llu KB type %d at %p", what, (unsigned long long)(size / 1024), type, addr);
	return addr;
}

static int load_by_path(const char *name)
{
	char path[256];
	const char *word = sceKernelGetFsSandboxRandomWord();
	snprintf(path, sizeof(path), "/%s/common/lib/%s", word ? word : "", name);
	int start = 0;
	int h = sceKernelLoadStartModule(path, 0, 0, 0, 0, &start);
	logf_("hwdec: load %s = %#x", name, (unsigned)h);
	return h;
}

bool hwdec_init(void)
{
	off_t free_start = 0;
	size_t free_size = 0;
	// OpenOrbis declares it with the two outputs by value; the real one writes through pointers
	typedef int32_t (*AvailDirect)(off_t, off_t, size_t, off_t *, size_t *);
	((AvailDirect)sceKernelAvailableDirectMemorySize)(0, sceKernelGetDirectMemorySize(), 0x4000, &free_start, &free_size);
	logf_("hwdec: direct memory %llu MB, largest free block %zu MB", (unsigned long long)(sceKernelGetDirectMemorySize() >> 20),
		free_size >> 20);
	// 05.05: loaded by path, the decoder's companion VdecCore must come first (else the first real call died)
	load_by_path("libSceVdecCore.sprx");
	if(load_by_path("libSceVideodec.sprx") < 0)
		return false;

	// No source gives v1's codec / profile / level values: try a few, naming each try before making it
	// (the error codes say which field is wrong: 0x80c10001 codec type, 0x80c1000e config info).
	static const uint32_t codecs[] = { 1, 0 };
	static const uint32_t profiles[] = { 100, 77, 0, 1 };
	static const uint32_t levels[] = { 51, 42 };
	VdecConfig *cfg = &g_cfg.v;
	VdecResource *res = &g_res.v;
	int r = -1;
	for(size_t c = 0; c < 2 && r != 0; c++)
		for(size_t p = 0; p < 4 && r != 0; p++)
			for(size_t l = 0; l < 2 && r != 0; l++)
			{
				memset(&g_cfg, 0, sizeof(g_cfg));
				memset(&g_res, 0, sizeof(g_res));
				cfg->this_size = sizeof(VdecConfig);
				cfg->codec_type = codecs[c];
				cfg->profile = profiles[p];
				cfg->max_level = levels[l];
				cfg->max_frame_width = 1280; // the stream is 720p
				cfg->max_frame_height = 720;
				// 05.12: the PS5's SPS says num_ref_frames 9 (Main, level 4.0, POC type 2); with 5 every AU was
				// ERROR_INVALID_SEQUENCE (0x80c10013, 05.11). 16 is H.264's most.
				cfg->max_dpb_frame_count = 16;
				res->this_size = sizeof(VdecResource);
				logf_("hwdec: try codec %u profile %u level %u ...", cfg->codec_type, cfg->profile, cfg->max_level);
				r = sceVideodecQueryResourceInfo(cfg, res);
				logf_("hwdec:   = %#x", (unsigned)r);
			}
	if(r != 0)
		return false;
	logf_("hwdec: needs cpu %llu KB, cpu+gpu %llu KB, frame %llu KB aligned %#x",
		(unsigned long long)(res->cpu_memory_size / 1024), (unsigned long long)(res->cpu_gpu_memory_size / 1024),
		(unsigned long long)(res->max_frame_buffer_size / 1024), res->frame_buffer_alignment);

	size_t cpu_map = (res->cpu_memory_size + 0x3fff) & ~(size_t)0x3fff;
	r = cpu_map ? sceKernelMapNamedFlexibleMemory(&res->cpu_memory, cpu_map, 0x03, 0, "ChiakiVdec") : 0;
	logf_("hwdec: cpu: MapNamedFlexibleMemory(%zu KB) = %#x at %p", cpu_map / 1024, (unsigned)r, res->cpu_memory);
	if(r != 0)
		return false;
	res->cpu_gpu_memory_size = (res->cpu_gpu_memory_size + 0x3fff) & ~0x3fffull;
	// 05.13: with all of it WB_ONION the first sceVideodecDecode never returned (05.12). Try the GPU's own
	// Garlic memory for the decoder's workspace and the frame (CPU reads of Garlic are slow, fine for a probe).
	res->cpu_gpu_memory = dmem(res->cpu_gpu_memory_size, ORBIS_KERNEL_WC_GARLIC, "cpu+gpu");
	res->max_frame_buffer_size = (res->max_frame_buffer_size + 0x3fff) & ~0x3fffull;
	g_fb = dmem(res->max_frame_buffer_size, ORBIS_KERNEL_WC_GARLIC, "frame");
	g_in = dmem(HWDEC_INPUT_BYTES, ORBIS_KERNEL_WB_ONION, "input");
	if(!res->cpu_gpu_memory || !g_fb || !g_in)
		return false;

	// 05.11: a zeroed ctrl was ERROR_STRUCT_SIZE (0x80c10002, 05.10): the real library checks the size of the
	// struct it fills in, too
	g_ctrl.v.this_size = sizeof(VdecCtrl);
	logf_("hwdec: CreateDecoder ...");
	r = sceVideodecCreateDecoder(cfg, res, &g_ctrl.v);
	logf_("hwdec:   = %#x, handle %p version %llu", (unsigned)r, g_ctrl.v.handle, (unsigned long long)g_ctrl.v.version);
	if(r != 0)
		return false;
	g_ready = true;
	return true;
}

// Does this Annex-B AU hold a picture (a slice NAL, type 1 or 5), or only parameter sets / SEI?
static bool has_slice(const uint8_t *p, size_t n)
{
	for(size_t i = 0; i + 3 < n; i++)
		if(p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1)
		{
			uint8_t t = p[i + 3] & 0x1f;
			if(t == 1 || t == 5)
				return true;
			i += 2;
		}
	return false;
}

static size_t g_held; // 05.12: bytes of a parameter-set-only AU waiting at the start of g_in for the next picture

void hwdec_probe(const uint8_t *au, size_t size)
{
	if(!g_ready || g_fed >= HWDEC_PROBE_FRAMES || g_held + size > HWDEC_INPUT_BYTES)
		return;
	// chiaki's first AU is SPS+PPS alone (40 bytes): hand it to the decoder together with the IDR that follows
	memcpy(g_in + g_held, au, size);
	size += g_held;
	if(!has_slice(au, size - g_held))
	{
		g_held = size;
		logf_("hwdec: %zu-byte AU without a slice held for the next one", size);
		return;
	}
	g_held = 0;
	PADDED(VdecInput, in);
	PADDED(VdecFrameBuffer, fb);
	PADDED(VdecPicture, pic);
	memset(&in, 0, sizeof(in));
	memset(&fb, 0, sizeof(fb));
	memset(&pic, 0, sizeof(pic));
	in.v.this_size = sizeof(VdecInput);
	in.v.au_data = g_in;
	in.v.au_size = size;
	in.v.pts = g_fed;
	in.v.dts = UINT64_MAX;
	fb.v.this_size = sizeof(VdecFrameBuffer);
	fb.v.frame_buffer = g_fb;
	fb.v.frame_buffer_size = g_res.v.max_frame_buffer_size;
	pic.v.this_size = sizeof(VdecPicture);
	if(g_fed < 3)
		logf_("hwdec: Decode #%u (%zu bytes) ...", g_fed + 1, size);
	double t0 = now_ms();
	int r = sceVideodecDecode(&g_ctrl.v, &in.v, &fb.v, &pic.v);
	double ms = now_ms() - t0;
	if(g_fed < 3)
		logf_("hwdec: Decode #%u returned %#x after %.2f ms", g_fed + 1, (unsigned)r, ms);
	g_fed++;
	g_ms += ms;
	if(ms > g_ms_max)
		g_ms_max = ms;
	if(r != 0 && g_err++ < 5)
		logf_("hwdec: Decode #%u = %#x", g_fed, (unsigned)r);
	if(r == 0 && pic.v.is_valid)
	{
		g_out++;
		if(g_out <= 3)
			logf_("hwdec: picture #%u after AU #%u: %ux%u pitch %u, error %u, %.2f ms", g_out, g_fed, pic.v.frame_width,
				pic.v.frame_height, pic.v.frame_pitch, pic.v.is_error_pic, ms);
		if(!g_dumped && g_out == 30)
		{
			FILE *f = fopen("/data/chiakips4/hw_frame.bin", "wb");
			if(f)
			{
				fwrite(g_fb, 1, g_res.v.max_frame_buffer_size, f);
				fclose(f);
			}
			g_dumped = true;
			logf_("hwdec: dumped picture 30 (%llu bytes) to /data/chiakips4/hw_frame.bin",
				(unsigned long long)g_res.v.max_frame_buffer_size);
		}
	}
	if(g_fed == HWDEC_PROBE_FRAMES)
		logf_("hwdec: %u AUs in, %u pictures out, %u errors; Decode %.2f ms avg, %.2f max", g_fed, g_out, g_err,
			g_ms / g_fed, g_ms_max);
}
