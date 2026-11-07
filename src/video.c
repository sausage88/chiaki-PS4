#include "video.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>

#include <chiaki/thread.h>

void logf_(const char *fmt, ...);

static AVCodecContext *g_ctx;
static AVPacket *g_pkt;
static AVFrame *g_frame;

// One shared YUV420 frame: the decoder overwrites it, the main thread uploads whatever is newest.
static ChiakiMutex g_mutex;
static bool g_mutex_ok;
static uint8_t *g_yuv;
static int g_w, g_h;
static uint32_t g_seq, g_shown_seq;

static SDL_Texture *g_tex;
static int g_tex_w, g_tex_h;

static double g_dec_ms, g_up_ms;
static uint32_t g_dec_n, g_up_n;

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
	// Remote Play: one frame in, one frame out. No frame threading (it buffers frames), one slice per frame.
	g_ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
	g_ctx->flags2 |= AV_CODEC_FLAG2_FAST;
	g_ctx->thread_count = 1;
	int r = avcodec_open2(g_ctx, codec, NULL);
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
	if(g_tex)
	{
		SDL_DestroyTexture(g_tex);
		g_tex = NULL;
	}
}

static void publish(const AVFrame *f)
{
	if(f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P)
	{
		static int warned;
		if(!warned++)
			logf_("video: unexpected pixel format %d", f->format);
		return;
	}
	int w = f->width, h = f->height;
	size_t ysz = (size_t)w * h, csz = (size_t)(w / 2) * (h / 2);
	chiaki_mutex_lock(&g_mutex);
	if(w != g_w || h != g_h)
	{
		free(g_yuv);
		g_yuv = malloc(ysz + 2 * csz);
		g_w = g_yuv ? w : 0;
		g_h = g_yuv ? h : 0;
		logf_("video: frames are %dx%d", w, h);
	}
	if(g_yuv)
	{
		av_image_copy_plane(g_yuv, w, f->data[0], f->linesize[0], w, h);
		av_image_copy_plane(g_yuv + ysz, w / 2, f->data[1], f->linesize[1], w / 2, h / 2);
		av_image_copy_plane(g_yuv + ysz + csz, w / 2, f->data[2], f->linesize[2], w / 2, h / 2);
		g_seq++;
	}
	chiaki_mutex_unlock(&g_mutex);
}

bool video_push(const uint8_t *buf, size_t size)
{
	if(!g_ctx)
		return true;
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
	g_dec_ms += now_ms() - t0;
	g_dec_n++;
	return ok;
}

bool video_present(SDL_Renderer *ren)
{
	if(!g_mutex_ok)
		return false;
	chiaki_mutex_lock(&g_mutex);
	if(!g_yuv)
	{
		chiaki_mutex_unlock(&g_mutex);
		return false;
	}
	double t0 = now_ms();
	if(!g_tex || g_tex_w != g_w || g_tex_h != g_h)
	{
		if(g_tex)
			SDL_DestroyTexture(g_tex);
		g_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, g_w, g_h);
		g_tex_w = g_w;
		g_tex_h = g_h;
		if(!g_tex)
			logf_("video: SDL_CreateTexture failed: %s", SDL_GetError());
		g_shown_seq = g_seq - 1;
	}
	bool fresh = g_seq != g_shown_seq;
	if(g_tex && fresh)
	{
		size_t ysz = (size_t)g_w * g_h, csz = (size_t)(g_w / 2) * (g_h / 2);
		SDL_UpdateYUVTexture(g_tex, NULL, g_yuv, g_w, g_yuv + ysz, g_w / 2, g_yuv + ysz + csz, g_w / 2);
		g_shown_seq = g_seq;
	}
	chiaki_mutex_unlock(&g_mutex);
	if(!g_tex)
		return false;
	SDL_RenderCopy(ren, g_tex, NULL, NULL); // the software renderer stretches 720p to the window here
	if(fresh)
	{
		g_up_ms += now_ms() - t0;
		g_up_n++;
	}
	return true;
}

void video_stats(double *decode_ms, double *upload_ms, uint32_t *decoded, uint32_t *shown)
{
	*decode_ms = g_dec_n ? g_dec_ms / g_dec_n : 0;
	*upload_ms = g_up_n ? g_up_ms / g_up_n : 0;
	*decoded = g_dec_n;
	*shown = g_up_n;
	g_dec_ms = g_up_ms = 0;
	g_dec_n = g_up_n = 0;
}
