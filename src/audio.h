// Sound (rung 04). chiaki's Opus decoder (libopus) hands 48 kHz stereo PCM in 10 ms frames to a ring
// buffer; a thread feeds sceAudioOut in AUDIO_GRAIN-sample blocks. The ring is kept short (AUDIO_MAX_MS)
// so the sound stays in step with the picture.
#ifndef CHIAKIPS4_AUDIO_H
#define CHIAKIPS4_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AUDIO_RATE   48000
#define AUDIO_GRAIN  256  // samples per sceAudioOutOutput (5.3 ms)
#define AUDIO_MAX_MS 60   // more than this queued: drop the oldest

bool audio_init(void);

// chiaki's ChiakiOpusDecoder callbacks (session's audio thread).
void audio_settings_cb(uint32_t channels, uint32_t rate, void *user);
void audio_frame_cb(int16_t *buf, size_t samples_count, void *user);

// For the periodic log line: underruns (silence blocks) and dropped samples since the last call.
void audio_stats(uint32_t *underruns, uint32_t *dropped);

#endif
