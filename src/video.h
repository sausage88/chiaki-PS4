// H.264 → YUV420 (rung 03.03). FFmpeg software decode (PacBrew libavcodec) on chiaki's video thread;
// the newest frame waits for display.c on the main thread.
#ifndef CHIAKIPS4_VIDEO_H
#define CHIAKIPS4_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool video_init(void);
void video_set_fps(int fps); // 06.16: the decode budget (deblock skipping) per frame
void video_fini(void);

// chiaki's ChiakiVideoSampleCallback body: false asks the PS5 for a new keyframe.
bool video_push(const uint8_t *buf, size_t size);

// Main thread (display.c): the newest decoded YUV420 frame (Y w*h, then U, V at w/2*h/2), held locked
// until video_frame_unlock. fresh: not handed out before. False if nothing decoded yet.
bool video_frame_lock(const uint8_t **yuv, int *w, int *h, bool *fresh);
void video_frame_unlock(void);
void video_note_upload(double ms); // display.c: time to get a fresh frame onto the screen

// Averages since the last call, for the periodic log line. upload_ms = display.c getting a fresh frame on screen.
void video_stats(double *decode_ms, double *upload_ms, uint32_t *decoded, uint32_t *shown);

// 04.09: since the last call: slowest decode, frames over the 33 ms budget, frames decoded without deblocking.
void video_load_stats(double *max_ms, uint32_t *over_budget, uint32_t *deblock_skipped);

#endif
