// DualShock 4 → Remote Play (rung 05). scePad directly: OpenOrbis' SDL 2.0.9 has no touchpad and no
// analog trigger values. A thread polls every INPUT_POLL_MS and hands each change to the session.
#ifndef CHIAKIPS4_INPUT_H
#define CHIAKIPS4_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define INPUT_POLL_MS 4

// Button edges for our own menu (ORBIS_PAD_BUTTON_* bits pressed since the last call).
#define INPUT_CROSS    0x4000
#define INPUT_CIRCLE   0x2000
#define INPUT_TRIANGLE 0x1000
#define INPUT_SQUARE   0x8000
#define INPUT_OPTIONS  0x0008 // the host's home screen, while it shows protected content
#define INPUT_UP       0x0010
#define INPUT_DOWN     0x0040
#define INPUT_LEFT     0x0080 // 06.16: the video quality in the list
#define INPUT_RIGHT    0x0020

bool input_init(void);
uint32_t input_take_pressed(void);

// 04.03, from the host (stream.c's event callback): DS4 motors (left = large/low, right = small/high),
// the light bar, and the host's request to recentre the motion.
void input_rumble(uint8_t left, uint8_t right);
void input_lightbar(uint8_t r, uint8_t g, uint8_t b);
void input_motion_reset(void);
// 04.05: one DualSense haptics frame (stereo int16 PCM, 3 kHz) from the session → the DS4 motors.
void input_haptics_frame(const uint8_t *buf, size_t size);

#endif
