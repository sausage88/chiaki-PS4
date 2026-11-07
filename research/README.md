# Hardware H.264 decode on the PS4: what was tried (05.01–05.13)

Not built. `hwdec_videodec_v1.c` / `hwdec.h` are the last probe (05.13), kept for the day the app runs
without Piglet's system caps. The build decodes with FFmpeg (`src/video.c`).

## libSceVideodec2 (05.01–05.07)

Structs: shadPS4 `src/core/libraries/videodec/videodec2.h`; the working call order and values:
EVO-PLAYER-PS5 `projects/evoplayer/media/include/sce/sce_videodec2.h`, lifted from ProsperoLight
(Moonlight on a PS5, decodes this way on hardware).

- Load `libSceVdecCore.sprx`, then `libSceVideoDecoderArbitration.sprx` and `libSceVideodec2.sprx`, by path from
  `/<sandbox word>/common/lib/` (with system caps `sceSysmoduleLoadModule` dies). Without VdecCore, the first real
  call died.
- `resource_type` must be 1 (the compute-queue path); 0, 2, 3, 4 are `0x811d0203` RESOURCE_TYPE.
  AVC: `profile` 100, `max_level` 51, DPB -1, depth 1, affinity 0x3F, priority 700.
- A NULL `compute_queue` crashes `QueryDecoderMemoryInfo`. `QueryComputeMemoryInfo` works (4692 KB), but
  **`AllocateComputeQueue` dies in our process with any pipe/queue (0/0, 4/7)**.

## libSceVideodec v1 (05.08–05.13)

Structs: shadPS4 `videodec.h` (config 0x28, resource 0x38, ctrl 0x18, frame buffer 0x18, picture 0x70, input 0x30).

- `codec_type` 0 is AVC (1 is `0x80c10001` CODEC_TYPE). 720p, DPB 16: cpu 29.7 MB (flexible memory),
  cpu+gpu 70.5 MB (direct), frame 1.5 MB.
- Piglet with Lumen's 512 + 250 MB left too little direct memory (`0x80020023`); 128 + 64 MB leaves 576 MB free.
- The ctrl struct needs `this_size` set going in (else `0x80c10002` STRUCT_SIZE).
- The PS5's SPS: Main, level 4.0, POC type 2, **num_ref_frames 9**: DPB 5 gave `0x80c10013` INVALID_SEQUENCE.
- With DPB 16, the AU of SPS+PPS joined to the IDR: **the first `sceVideodecDecode` never returns**, then
  CE-34878. Same with the workspace and frame in WB_ONION or WC_GARLIC.

## CATEGORY gd instead of gde (05.15)

With `--authinfo` and `ATTRIBUTE 32` kept: Piglet fails (`eglGetDisplay` → EGL_NO_DISPLAY), so it needs `gde`.
As a game the process gets **4608 MB** of direct memory (768 MB as `gde`). The v1 decoder is created as before and
its first Decode still never returns: the category is not what blocks it (with no Piglet, nothing in the process
drives the GPU at all).

## Reading

Both APIs reach the GPU (Videodec2: a compute queue; Videodec v1 has a `SHADER_CONTEXT_POINTER` error), and in
our process (system caps, which Piglet needs) GPU work of our own does not run. Next try, if ever: an app with
game caps (no Piglet), Videodec2 as ProsperoLight does it, NV12 → RGBA + scale on the CPU (swscale) into
VideoOut buffers. Worth it only if that conversion fits ~10 ms per frame.
