// H.264 → screen (rung 03.03). FFmpeg software decode (PacBrew libavcodec) on chiaki's video thread,
// the newest YUV420 frame is handed to the main thread, which uploads it into an SDL IYUV texture.
#ifndef CHIAKIPS4_VIDEO_H
#define CHIAKIPS4_VIDEO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <SDL2/SDL.h>

bool video_init(void);
void video_fini(void);

// chiaki's ChiakiVideoSampleCallback body: false asks the PS5 for a new keyframe.
bool video_push(const uint8_t *buf, size_t size);

// Main thread: draws the newest decoded frame stretched to the window. False if none decoded yet.
bool video_present(SDL_Renderer *ren);

// Averages since the last call, for the periodic log line. upload_ms = texture upload + stretch.
void video_stats(double *decode_ms, double *upload_ms, uint32_t *decoded, uint32_t *shown);

#endif
