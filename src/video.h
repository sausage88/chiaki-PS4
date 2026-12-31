// H.264 → YUV420 (rung 03.03). FFmpeg software decode (PacBrew libavcodec) on chiaki's video thread;
// the frames wait for display.c on the main thread.
#ifndef CHIAKIPS4_VIDEO_H
#define CHIAKIPS4_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <libavutil/frame.h>

bool video_init(void);
void video_set_fps(int fps); // 06.16: the decode budget (deblock skipping) per frame
void video_fini(void);

// chiaki's ChiakiVideoSampleCallback body: false asks the PS5 for a new keyframe.
bool video_push(const uint8_t *buf, size_t size);

// Main thread (display.c): the next YUV420 frame, NULL if there is none. The caller frees it.
AVFrame *video_take(void);

// Averages of getting a frame onto the screen: YUV -> RGBA, into the texture, draw and swap.
typedef struct
{
	double convert_ms, texture_ms, swap_ms;
	uint32_t shown;
} VideoDrawStats;
void video_note_draw(double convert_ms, double texture_ms, double swap_ms);

// Averages since the last call, for the periodic log line.
void video_stats(double *decode_ms, uint32_t *decoded, VideoDrawStats *draw);

// 04.09: since the last call: slowest decode, frames over the 33 ms budget, frames decoded without deblocking.
void video_load_stats(double *max_ms, uint32_t *over_budget, uint32_t *deblock_skipped);

#endif
