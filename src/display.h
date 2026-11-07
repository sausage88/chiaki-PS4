// The screen (03.05). Piglet, the PS4 system GLES2 (as Lumen draws; needs the system caps in the Makefile).
// The decoded YUV420 frame goes to the GPU, which stretches it to 1080p (YUV→RGB in a shader when the
// firmware can compile one, else swscale on the CPU).
#ifndef CHIAKIPS4_DISPLAY_H
#define CHIAKIPS4_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

bool display_init(void);
const char *display_backend(void);

// One frame: the video if show_video and a frame is decoded, else a status colour with one white bar
// per host. Returns whether the video was drawn.
bool display_frame(uint8_t r, uint8_t g, uint8_t b, int bars, bool show_video);

#endif
