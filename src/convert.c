// The picture is cut into bands, one a thread: a single core took most of a 60 fps frame's time.
#include "convert.h"

#include <pthread.h>
#include <stddef.h>

#include <libswscale/swscale.h>

#define BANDS 3 // 1080 / 3 and 720 / 3 are even, as 4:2:0 needs

static struct SwsContext *g_sws[BANDS];
static int g_w, g_h;
static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_start = PTHREAD_COND_INITIALIZER, g_end = PTHREAD_COND_INITIALIZER;
static unsigned g_job;
static int g_running, g_workers = -1;
static struct
{
	const uint8_t *src[3];
	int stride[3];
	uint8_t *dst;
} g_pic;

static void band(int i)
{
	int rows = g_h / BANDS, y = i * rows;
	const uint8_t *src[3] = { g_pic.src[0] + (ptrdiff_t)y * g_pic.stride[0], g_pic.src[1] + (ptrdiff_t)(y / 2) * g_pic.stride[1],
		g_pic.src[2] + (ptrdiff_t)(y / 2) * g_pic.stride[2] };
	uint8_t *dst[1] = { g_pic.dst + (size_t)y * g_w * 4 };
	int dst_stride[1] = { g_w * 4 };
	sws_scale(g_sws[i], src, g_pic.stride, 0, rows, dst, dst_stride);
}

static void *worker(void *arg)
{
	int i = (int)(intptr_t)arg;
	unsigned done = 0;
	pthread_mutex_lock(&g_mutex);
	for(;;)
	{
		while(g_job == done)
			pthread_cond_wait(&g_start, &g_mutex);
		done = g_job;
		pthread_mutex_unlock(&g_mutex);
		band(i);
		pthread_mutex_lock(&g_mutex);
		if(--g_running == 0)
			pthread_cond_signal(&g_end);
	}
	return NULL;
}

static bool resize(int w, int h)
{
	g_w = g_h = 0;
	if(h % (BANDS * 2))
		return false;
	for(int i = 0; i < BANDS; i++)
	{
		sws_freeContext(g_sws[i]);
		g_sws[i] = sws_getContext(w, h / BANDS, AV_PIX_FMT_YUV420P, w, h / BANDS, AV_PIX_FMT_RGBA, SWS_POINT, NULL, NULL, NULL);
		if(!g_sws[i])
			return false;
		// HD is BT.709; swscale assumes BT.601 and the colours come out wrong
		sws_setColorspaceDetails(g_sws[i], sws_getCoefficients(SWS_CS_ITU709), 0, sws_getCoefficients(SWS_CS_DEFAULT), 1,
			0, 1 << 16, 1 << 16);
	}
	g_w = w;
	g_h = h;
	return true;
}

bool convert_yuv420(const uint8_t *const src[3], const int stride[3], int w, int h, uint8_t *dst)
{
	if((w != g_w || h != g_h) && !resize(w, h))
		return false;
	if(g_workers < 0)
		for(g_workers = 0; g_workers < BANDS - 1; g_workers++)
		{
			pthread_t t;
			if(pthread_create(&t, NULL, worker, (void *)(intptr_t)g_workers))
				break;
			pthread_detach(t);
		}
	pthread_mutex_lock(&g_mutex);
	for(int i = 0; i < 3; i++)
	{
		g_pic.src[i] = src[i];
		g_pic.stride[i] = stride[i];
	}
	g_pic.dst = dst;
	g_running = g_workers;
	g_job++;
	pthread_cond_broadcast(&g_start);
	pthread_mutex_unlock(&g_mutex);
	for(int i = g_workers; i < BANDS; i++) // the last band, and those without a thread
		band(i);
	pthread_mutex_lock(&g_mutex);
	while(g_running)
		pthread_cond_wait(&g_end, &g_mutex);
	pthread_mutex_unlock(&g_mutex);
	return true;
}

// cc -DCONVERT_TEST src/convert.c -lswscale -lavutil -lpthread -o convert_test && ./convert_test
#ifdef CONVERT_TEST
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int main(void)
{
	static const int sizes[][2] = { { 1920, 1080 }, { 1280, 720 }, { 1920, 1080 } };
	for(int s = 0; s < 3; s++)
	{
		int w = sizes[s][0], h = sizes[s][1], stride[3] = { w + 64, w / 2 + 32, w / 2 + 32 }, out[1] = { w * 4 };
		uint8_t *plane[3], *a = malloc((size_t)w * h * 4), *b = malloc((size_t)w * h * 4);
		for(int p = 0; p < 3; p++)
		{
			size_t n = (size_t)stride[p] * (p ? h / 2 : h);
			plane[p] = malloc(n);
			for(size_t i = 0; i < n; i++)
				plane[p][i] = rand() >> 7;
		}
		struct SwsContext *one = sws_getContext(w, h, AV_PIX_FMT_YUV420P, w, h, AV_PIX_FMT_RGBA, SWS_POINT, NULL, NULL, NULL);
		sws_setColorspaceDetails(one, sws_getCoefficients(SWS_CS_ITU709), 0, sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
		sws_scale(one, (const uint8_t *const *)plane, stride, 0, h, (uint8_t *const[]){ a }, out);
		for(int n = 0; n < 200; n++)
		{
			memset(b, n, (size_t)w * h * 4);
			assert(convert_yuv420((const uint8_t *const *)plane, stride, w, h, b));
			assert(!memcmp(a, b, (size_t)w * h * 4)); // the same as the whole picture at once
		}
		sws_freeContext(one);
		for(int p = 0; p < 3; p++)
			free(plane[p]);
		free(a);
		free(b);
	}
	printf("convert: ok\n");
	return 0;
}
#endif
