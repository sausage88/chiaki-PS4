#include "chiaki/orbis_compat.h" // 06.15: FreeBSD CLOCK_MONOTONIC
#include "video.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <libavcodec/avcodec.h>

#include <chiaki/thread.h>


void logf_(const char *fmt, ...);

static AVCodecContext *g_ctx;
static AVPacket *g_pkt;
static AVFrame *g_frame;

// The decoded frames waiting for the main thread, oldest first. Two: the network delivers some in pairs, and
// with a single one the second overwrote the first. Full: the oldest goes, so the delay cannot grow.
#define QUEUE 2
static ChiakiMutex g_mutex;
static bool g_mutex_ok;
static AVFrame *g_queue[QUEUE];
static int g_queued, g_w, g_h;

static double g_dec_ms;
static uint32_t g_dec_n;
static VideoDrawStats g_draw;

// 04.09: the Jaguar decodes a 720p 10 Mbit/s frame in 12-20 ms, but busy scenes reach 32-42 ms, past the
// 33 ms of a 30 fps frame. The deblocking filter is ~25% of that, so while the running average nears the
// budget it is skipped (AVDISCARD_ALL: blockier picture, same latency), and restored once it is calm again.
// 06.16: the budget follows the stream's fps (video_set_fps): 33.3 ms at 30, 16.7 at 60
static double g_budget_ms = 33.3;
#define DEC_BUDGET_MS   g_budget_ms
#define SKIP_ON_MS      (g_budget_ms * 0.78) // average above this: skip deblocking
#define SKIP_OFF_MS     (g_budget_ms * 0.45) // average (with deblocking skipped) below this: deblock again

void video_set_fps(int fps)
{
	g_budget_ms = 1000.0 / (fps > 0 ? fps : 30);
}
#define DEC_AVG_WEIGHT  0.1  // running average over ~10 frames
static double g_dec_avg, g_dec_max;
static uint32_t g_over, g_skipped;
static bool g_skip_deblock;

static double now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

bool video_init(void)
{
	if(!g_mutex_ok)
		g_mutex_ok = chiaki_mutex_init(&g_mutex, false) == CHIAKI_ERR_SUCCESS;
	const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
	if(!codec)
	{
		logf_("video: no H.264 decoder in libavcodec");
		return false;
	}
	g_ctx = avcodec_alloc_context3(codec);
	g_pkt = av_packet_alloc();
	g_frame = av_frame_alloc();
	if(!g_ctx || !g_pkt || !g_frame)
	{
		logf_("video: alloc failed");
		video_fini();
		return false;
	}
	// Remote Play: one frame in, one frame out. No frame threading (it buffers frames, +1 frame of delay each).
	// 06.17: slice threads (no delay): 1080p took 23-27 ms a frame on one thread, deblocking dropped.
	// They only help if the PS5 cuts frames into several slices; video_push logs how many.
	g_ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
	g_ctx->flags2 |= AV_CODEC_FLAG2_FAST;
	g_ctx->thread_count = 4;
	g_ctx->thread_type = FF_THREAD_SLICE;
	int r = avcodec_open2(g_ctx, codec, NULL);
	if(r >= 0)
		logf_("video: threads %d, active type %d (2 = slice)", g_ctx->thread_count, g_ctx->active_thread_type);
	if(r < 0)
	{
		logf_("video: avcodec_open2 failed: %d", r);
		video_fini();
		return false;
	}
	logf_("video: %s ready (libavcodec %u.%u.%u)", codec->name, LIBAVCODEC_VERSION_MAJOR, LIBAVCODEC_VERSION_MINOR,
		LIBAVCODEC_VERSION_MICRO);
	return true;
}

void video_fini(void)
{
	avcodec_free_context(&g_ctx);
	av_packet_free(&g_pkt);
	av_frame_free(&g_frame);
}

static void publish(AVFrame *f)
{
	if(f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P)
	{
		static int warned;
		if(!warned++)
			logf_("video: unexpected pixel format %d", f->format);
		return;
	}
	AVFrame *mine = av_frame_alloc();
	if(!mine)
		return;
	av_frame_move_ref(mine, f); // no copy: the decoder takes another buffer
	chiaki_mutex_lock(&g_mutex);
	if(mine->width != g_w || mine->height != g_h)
	{
		g_w = mine->width;
		g_h = mine->height;
		logf_("video: frames are %dx%d, matrix %d, range %d", g_w, g_h, mine->colorspace, mine->color_range); // 1 = BT.709, 1 = limited
	}
	if(g_queued == QUEUE)
	{
		av_frame_free(&g_queue[0]);
		memmove(g_queue, g_queue + 1, (QUEUE - 1) * sizeof(g_queue[0]));
		g_queued--;
	}
	g_queue[g_queued++] = mine;
	chiaki_mutex_unlock(&g_mutex);
}

bool video_push(const uint8_t *buf, size_t size)
{
	if(!g_ctx)
		return true;
	// 06.17: slices per frame (NAL types 1 / 5) of the first keyframes, for the slice threads
	static int keyframes_logged;
	if(keyframes_logged < 3)
	{
		int slices = 0, idr = 0;
		for(size_t i = 0; i + 4 < size; i++)
			if(buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1)
			{
				int t = buf[i + 3] & 0x1f;
				slices += t == 1 || t == 5;
				idr |= t == 5;
				i += 2;
			}
		if(idr)
		{
			logf_("video: keyframe %zu bytes, %d slice(s)", size, slices);
			keyframes_logged++;
		}
		else if(keyframes_logged == 0 && slices)
		{
			static int p_logged;
			if(p_logged++ < 2)
				logf_("video: frame %zu bytes, %d slice(s)", size, slices);
		}
	}
	double t0 = now_ms();
	g_pkt->data = (uint8_t *)buf;
	g_pkt->size = (int)size;
	int r = avcodec_send_packet(g_ctx, g_pkt);
	if(r < 0)
	{
		logf_("video: send_packet %d", r);
		return false;
	}
	bool ok = true;
	for(;;)
	{
		r = avcodec_receive_frame(g_ctx, g_frame);
		if(r == AVERROR(EAGAIN) || r == AVERROR_EOF)
			break;
		if(r < 0)
		{
			logf_("video: receive_frame %d", r);
			ok = false;
			break;
		}
		publish(g_frame);
	}
	double ms = now_ms() - t0;
	g_dec_ms += ms;
	g_dec_n++;
	if(ms > g_dec_max)
		g_dec_max = ms;
	if(ms > DEC_BUDGET_MS)
		g_over++;
	if(g_skip_deblock)
		g_skipped++;
	g_dec_avg = g_dec_avg ? g_dec_avg + DEC_AVG_WEIGHT * (ms - g_dec_avg) : ms;
	if(!g_skip_deblock && g_dec_avg > SKIP_ON_MS)
	{
		g_skip_deblock = true;
		g_ctx->skip_loop_filter = AVDISCARD_ALL;
		logf_("video: decode avg %.1f ms, deblocking off", g_dec_avg);
	}
	else if(g_skip_deblock && g_dec_avg < SKIP_OFF_MS)
	{
		g_skip_deblock = false;
		g_ctx->skip_loop_filter = AVDISCARD_DEFAULT;
		logf_("video: decode avg %.1f ms, deblocking on", g_dec_avg);
	}
	return ok;
}

AVFrame *video_take(void)
{
	if(!g_mutex_ok)
		return NULL;
	AVFrame *f = NULL;
	chiaki_mutex_lock(&g_mutex);
	if(g_queued)
	{
		f = g_queue[0];
		memmove(g_queue, g_queue + 1, (QUEUE - 1) * sizeof(g_queue[0]));
		g_queued--;
	}
	chiaki_mutex_unlock(&g_mutex);
	return f;
}

void video_note_draw(double convert_ms, double texture_ms, double swap_ms)
{
	g_draw.convert_ms += convert_ms;
	g_draw.texture_ms += texture_ms;
	g_draw.swap_ms += swap_ms;
	g_draw.shown++;
}

void video_stats(double *decode_ms, uint32_t *decoded, VideoDrawStats *draw)
{
	*decode_ms = g_dec_n ? g_dec_ms / g_dec_n : 0;
	*decoded = g_dec_n;
	*draw = g_draw;
	if(draw->shown)
	{
		draw->convert_ms /= draw->shown;
		draw->texture_ms /= draw->shown;
		draw->swap_ms /= draw->shown;
	}
	memset(&g_draw, 0, sizeof(g_draw));
	g_dec_ms = 0;
	g_dec_n = 0;
}

void video_load_stats(double *max_ms, uint32_t *over_budget, uint32_t *deblock_skipped)
{
	*max_ms = g_dec_max;
	*over_budget = g_over;
	*deblock_skipped = g_skipped;
	g_dec_max = 0;
	g_over = g_skipped = 0;
}
