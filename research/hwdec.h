// The PS4 hardware H.264 decoder (rung 05): libSceVideodec v1 since 05.08 (Videodec2 needs a GPU compute queue our process cannot map). No Sony docs; the structs are shadPS4's
// (src/core/libraries/videodec/videodec.h), with static_asserts on their sizes.
// 05.01 is a probe: it sizes, creates and feeds the decoder next to FFmpeg (which still draws), logs what
// comes out, and dumps the first frame to /data/chiakips4/hw_frame.bin to read its layout on the Mac.
#ifndef CHIAKIPS4_HWDEC_H
#define CHIAKIPS4_HWDEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HWDEC_PROBE_FRAMES 300

bool hwdec_init(void);
// One access unit (Annex-B, as chiaki hands it). Logs and counts; does not touch the picture yet.
void hwdec_probe(const uint8_t *au, size_t size);

#endif
