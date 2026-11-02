# Roadmap

One PKG per rung (bump `VERSION` in the Makefile). A rung is verified by the console log, then committed as
`chiakiPs4 XX.YY verified: …`.

## Where it stands

- **00.01 verified** (2026-11-03): the eboot boots, shows an SDL2 screen and broadcasts the
  discovery `SRCH` on 9302 (PS5) and 987 (PS4). The answers go to `/data/chiakips4/boot.log`. The screen
  turns green when a PS5 answers. Cross rescans. Log: `PS5 192.168.1.52 "PS5-373" (200 Ok)`. The PS4 also
  answers itself (`PS4 192.168.1.100 "PS4-696"`): its own Remote Play service hears the broadcast. Filter
  out our own address in the host list.
- **01.05 verified** (2026-11-03): chiaki-lib (LAN, no PSN) runs on the PS4. `chiaki.mk`
  builds it without CMake; `scripts/build_deps.sh` cross-builds mbedtls 2.28.9 + opus 1.5.2
  (`cmake/orbis.cmake`). Log: `chiaki_lib_init: Success`, `ecdh: ok, pub 65 bytes`, and through
  `chiaki_discovery_*`: `PS5 192.168.1.52 "PS5-373" standby fw=14220000`.
  What it took (01.01-01.04):
  - libSceRandom must be loaded: `sceSysmoduleLoadModule(ORBIS_SYSMODULE_RANDOM)`. Unloaded, the first
    `sceRandomGetRandomNumber` hangs with no signal (01.02);
  - libc `getifaddrs` fails on Orbis ("Protocol not supported"); `src/chiaki/orbis_compat.h` (force-included)
    swaps in one interface from `sceNetCtlGetInfo` (01.03-01.05);
  - also in `orbis_compat.h`: `IP_DONTFRAG` (not yet tried by the kernel: first session),
    `pthread_clockjoin_np` → `pthread_timedjoin_np`. `holepunch_stub.c`: holepunch + aia;
  - OpenOrbis `signal.h`: the `sa_sigaction` macro names a missing member; use `__sa_handler.__sa_sigaction`;
  - the discovery ports 9303-9311 are taken on the PS4 (its own Remote Play): chiaki-lib binds 9312.

## Rungs

1. **00.0x: discovery and network.** Confirm that the PS4 broadcast reaches the PS5 Pro and the reply comes back.
2. **01.xx: chiaki-lib builds for Orbis.** Build `lib/src/*.c` with our Makefile, without CMake:
   - crypto: mbedtls (`CHIAKI_LIB_ENABLE_MBEDTLS`, as in chiaki-ng's Switch port). Build it from source; OpenOrbis
     has no OpenSSL;
   - `config.h` from `lib/config.h.in` by hand; protobuf: nanopb (`lib/protobuf/*.proto` → `.pb.c`);
   - FEC: jerasure + gf-complete (submodules) need building without SIMD probes;
   - LAN first: `remote/holepunch.c`, `remote/rudp.c` are left out and `src/holepunch_stub.c` stands in
     (on the LAN `session->holepunch_session` is NULL, so they are never called). They come back at rung 06
     (PSN) with their deps: curl (mbedtls TLS), json-c, libevent (core), miniupnpc. The submodules are
     already in `third_party/`;
   - `thread.c` → pthread (OpenOrbis has it), `random.c` → `sceKernelGetRandom` or `/dev/urandom`.
   - Opus: build libopus from source, or stub audio until rung 4.
3. **02.xx: registration.** On the PS5: Settings → System → Remote Play → Link Device → PIN. Plus the AccountID
   (base64) of the PSN account that owns the PS5 (chiaki-ng has a script). Store it in `/data/chiakips4/hosts.json`.
   PIN input: `sceImeDialog` (as in SourceEngine `orbis_ime.cpp`).
4. **03.xx: session and video.** `chiaki_session_start` → frames arrive in the `video_sample_cb`.
   Decoding: the PS4 hardware decoder through `sceVideodec2` (H.264; the PS4 Slim cannot do HEVC, so ask
   the PS5 for `CHIAKI_CODEC_H264`, 720p/1080p at 30/60). Output: NV12 → VideoOut (shader or CPU
   conversion to start with). Fallback: FFmpeg built for software decoding (720p30 is probably the limit on the Jaguar).
5. **04.xx: audio.** Opus → `sceAudioOut` 48 kHz stereo.
6. **05.xx: input.** `scePad` → `ChiakiControllerState` (sticks, triggers, touchpad, motion).
7. **06.xx: away from home through PSN.** The PSN token (OAuth refresh token of the PS5 owner's account) is
   obtained once on the Mac in chiaki-ng (Settings → PSN login) and copied to
   `/data/chiakips4/psn.json`. The PS4 does not sign in to PSN itself: it only makes HTTPS requests to Sony
   with that token, as chiaki-ng on a PC does. Then `chiaki_holepunch_*` → session over RUDP.
   Test: PS4 on a phone hotspot, PS5 at home.
8. **07.xx: UI.** Host list, PIN and AccountID entry, bitrate/resolution choice, exit from the stream with a button chord.

## Risks

- `sceVideodec2` has no documentation; OpenOrbis only has the header. Plan B is FFmpeg software decoding.
- Latency: hardware decode plus VideoOut flip should fit in ~30 ms; the network is the PS5's business.
- The PS4 runs offline (GoldHEN). The PS5 gets the AccountID of the PSN account that owns it, so the PS4 itself needs no PSN.
