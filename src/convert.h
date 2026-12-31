// YUV420 -> RGBA on the CPU for display.c, as this firmware has no shader compiler.
#ifndef CHIAKIPS4_CONVERT_H
#define CHIAKIPS4_CONVERT_H

#include <stdbool.h>
#include <stdint.h>

// BT.709, limited range. dst: w * h * 4 bytes. One caller at a time. False if it could not be set up.
bool convert_yuv420(const uint8_t *const src[3], const int stride[3], int w, int h, uint8_t *dst);

#endif
