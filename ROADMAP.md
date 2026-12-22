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
- **02.06 verified** (2026-11-07): the PS4 is registered with the PS5 (PIN link). `make account-id` gives the PSN
  AccountID (chiaki-ng's script) and goes into `local.env`. Then, while the app runs, `make regist PIN=…`
  drops `/data/chiakips4/regist.txt`. The app links to the discovered PS5 and appends the keys to
  `/data/chiakips4/hosts.txt` (`src/regist.c`). Log: `Regist successfully received response`,
  `regist: OK, 192.168.1.52 "PS5-373"`; the screen turns cyan. What it took (02.01-02.05):
  - **chiaki-ng bug**: in the mbedtls build, `chiaki_rpcrypt_generate_iv` writes the 32-byte HMAC-SHA256 into
    `hmac[16]`. The Orbis stack protector kills the process through `__stack_chk_fail` with no signal, so the
    crash handler stays silent. Fixed by `patches/chiaki-ng/rpcrypt-hmac-size.patch`; found by replaying the
    steps on the main thread with a log line each (02.03-02.04);
  - `fcntl(F_SETFL, O_NONBLOCK)` fails on Orbis sockets (errno 13). `sceNetSetsockopt(0xffff, SO_NBIO 0x1200)`
    works (`patches/chiaki-ng/sock-nonblock.patch` → `chiakips4_socket_set_nonblock`);
  - upstream fixes live in `patches/chiaki-ng/<file>-*.patch`; `chiaki.mk` applies them to copies in
    `build/gen/patched/`, and the submodule stays clean;
  - defensive, not proven needed: a 1 MB stack for chiaki threads, a numeric-IP `getaddrinfo`, the crash handler
    on `sigaltstack`, and `boot.prev.log` kept across restarts.

- **03.02 verified** (2026-11-07): a Remote Play session with the PS5 from the `hosts.txt` keys (`src/stream.c`),
  720p30 H.264 at 10 Mbit/s. Log: `Takion connected`, `Senkusha determined outbound MTU 1454` (RTT 0.12 ms),
  `stream: CONNECTED`, `300 frames, 470 KB, 0 lost`. The `stream.h264` dump is valid H.264 (Main, level 4.0,
  SPS/PPS/IDR). No decoding yet. What it took:
  - **OpenOrbis musl `pthread_condattr_t` / `pthread_mutexattr_t` are 4 bytes; libkernel writes 8** (a pointer).
    `chiaki_cond_init` overflowed the stack and `__stack_chk_fail` killed `chiaki_session_init` silently
    (03.01). `orbis_compat.h` typedefs both pointer-sized ahead of musl, with a `_Static_assert`;
  - `IP_DONTFRAG` works (`Takion enabled Don't Fragment Bit`); `takion-dontfrag.patch` would only have
    downgraded a failure to a warning.

- **03.03 verified** (2026-11-07): the PS5 picture is on the PS4 screen. H.264 is decoded in software by PacBrew's
  FFmpeg 5.0 (`libavcodec` 59.18, `--disable-hwaccels`), the build Lumen plays 1080p with, copied from
  `lumen/third_party/pacbrew/sysroot` (`PACBREW_SYSROOT`) into `build/deps/pacbrew`; `src/video.c`. Log:
  decode 16-18 ms per 720p frame (one thread, low delay), 0 lost. But the SDL software renderer's IYUV
  upload + stretch to 1080p takes ~30 ms, so only ~10 of 30 fps reach the screen: the picture goes to the GPU
  next (Piglet GLES, as in Lumen's `piglet_gfx.c`).

- **03.04 verified** (2026-11-07): the DualShock 4 drives the PS5 (owner: "all good"). `src/input.c` polls
  `scePad` every 4 ms on its own thread (OpenOrbis' SDL 2.0.9 has no touchpad or analog triggers) and sends
  each change with `chiaki_session_set_controller_state`. The PS and Share buttons stay with the PS4 system,
  so the app still closes with PS. Touchpad click + Options = the host's PS button, touchpad click + L1 = Create.
  While a session is up, every button goes to the host. Log: ~12 fps on screen, but in busy scenes the
  decode climbs to 32-38 ms per 720p frame (10 Mbit/s): past 33 ms the decoder falls behind 30 fps.

- **03.10 verified** (2026-11-07): the picture is smooth (owner: "Smooth"). The video goes through **Piglet**, the
  PS4 system GLES2 (`src/display.c`, as Lumen's `piglet_gfx.c`). Log: getting a frame on screen 2.5-3 ms (was ~30),
  300 of 300 frames shown, decode 12-20 ms. What it took (03.05-03.09):
  - Piglet needs **system caps**: `create-fself --authinfo` (Lumen's), `ATTRIBUTE 32`, `CATEGORY gde`. With game
    caps `eglGetDisplay` gives `EGL_NO_DISPLAY` (03.05);
  - with system caps nothing loads for us: `sceSysmoduleLoadModule(RANDOM)` died (03.06), so libSceRandom is
    loaded by path from `/<sandbox word>/common/lib/`. Then the first `sceNetCtlGetInfo` was CE-34878 (03.07):
    the network is brought up by hand (NET/NETCTL internal modules, `sceNetInit`, a pool, `sceNetCtlInit`);
  - `eglSwapInterval(1)`: the first `eglSwapBuffers` never returned (03.09). At 0 it returns at once;
  - no SDL / VideoOut any more (Lumen keeps VideoOut out next to Piglet);
  - this firmware has **no runtime shader compiler** (`libSceShaccVSH.sprx` = 0x80020002, `glCompileShader`
    fails), so YUV→RGBA is swscale on the CPU (~2.5 ms for 720p) and the system's precompiled `texmap`
    shader draws it. The YUV shader path stays in for firmwares that can compile.

- **04.02 verified** (2026-11-07): PS5 sound on the PS4 (owner: "sound works"). chiaki's Opus decoder (libopus) →
  a ring buffer of at most 60 ms → `sceAudioOutOutput` in 256-sample blocks on its own thread (`src/audio.c`).
  Under the system caps, `sceAudioOutOpen` for the logged-in user is `0x809b0001`; the SYSTEM user `0xFF`
  opens (the reverse of Lumen's game-caps advice). Log: 1 underrun and 704 samples dropped while starting.

- **04.05 verified** (2026-11-07): gyro and vibration work (owner: "all good"). `scePadSetMotionSensorState`
  on; chiaki's orientation tracker (Madgwick) on top of the DS4's gyro (rad/s) and accel (g). **OpenOrbis'
  `OrbisPadData` names `vel` and `acell` the wrong way round**: `vel` is the accelerometer (at rest it reads
  (0, 1, 0)), `acell` the gyro (04.03 → 04.04). Vibration: PS5 games send DualSense haptics (stereo int16 PCM
  at 3 kHz), not rumble events, so the session presents itself as a DualSense (`enable_dualsense`) and
  `input_haptics_frame` turns the mean amplitude per channel into the DS4 motors, as chiaki-ng's
  `PushHapticsFrame` does; motors off 60 ms after the last frame. The PS5's light bar colour goes to the DS4.

- **04.08** (2026-11-07): the DualShock 4 **speaker gets nothing**: the PS5 does not send pad-speaker sound over
  Remote Play. With `enable_dualsense` on, only audio sub-types 0x00 (main Opus) and 0x02 (haptics) arrive
  (04.06, a takion probe); with it off, only 0x00, the speaker sounds still missing (owner) and no vibration
  at all (04.07). chiaki-ng has no pad-speaker path either. `enable_dualsense` stays on for the vibration.

- **05.14** (2026-11-07): **no hardware decoder for now**; FFmpeg stays. libSceVideodec2 needs a GPU compute queue
  that our system-caps process cannot allocate; libSceVideodec v1 creates its decoder, but the first Decode
  never returns. Everything tried, with the error codes: `research/README.md` (the probe code is kept there,
  not built). Along the way: Piglet's memory down to 128 + 64 MB (576 MB of direct memory left free); the PS5
  is searched for again every 2 s until a session is up (05.08: after a wakeup it missed the one search while
  booting, and the app stayed yellow); decoding drops the deblocking filter while it runs near the frame
  budget (04.09, not yet seen in a busy scene).

- **06.04 verified** (2026-11-07): **linking from the phone**, no Mac. A menu in the HL2 port's GamepadUI look
  (`src/ui/` copied from SourceEngine `ps4/source/orbis_menu_*`, `src/menu.cpp`; fonts in the PKG) lists the
  consoles (the PS4 itself left out; nothing connects on its own). ✕ on one that is not linked shows a QR code
  of a page served by the PS4 (`src/web.c`, port 8899): sign in to PSN there, paste Sony's redirect address
  and the PS5's PIN; the PS4 trades the code for tokens over **curl + mbedtls** (Mozilla roots in
  `/app0/cacert.pem`), gets the AccountID and links. Log: `psn: signed in, AccountID <AccountID>`,
  `regist: OK`. The PSN refresh token is kept in `/data/chiakips4/psn.txt` for rung 06's remote play.
  What it took:
  - **our own DNS client** (`src/chiaki/dns.c`, 1.1.1.1 / 8.8.8.8 / 9.9.9.9) behind `chiakips4_getaddrinfo`:
    the console's DNS (set in its network settings) blocks Sony, and stays that way for the system;
  - musl's **`SOCK_NONBLOCK` (04000) is Linux's**: curl ORs it into `socket()`'s type and the kernel refuses
    (every connect "failed after 0 ms"); `orbis_compat.h` undefines it, wraps `fcntl` (SO_NBIO fallback) and
    curl is built without eventfd, `_fseeki64`, `stropts.h`;
  - (06.09: the L3 + R3 chord back to the menu is gone: games use it. A game ends with the PS button or the host.)

- **06.09** (2026-11-07): the phone server lives exactly while the QR screen is up (06.07–06.08; 5 s of
  "Linked!" after a link), the QR code is 2/5 of the screen high. Linking again from scratch worked (06.08:
  AccountID, `regist: OK`), but then every session request got **`0x80108b13`**, a reason chiaki-ng does not
  know: **the PS5's Link Device (PIN) screen was still open** (owner: closing it fixed it). The PS5 does not
  always close it after a link. 06.10: `session-reason-code.patch` passes unknown codes to the app, which says
  "Close the Link Device screen on the PS5, then connect again"; the Linked notice reminds of it too.

- **06.17 verified** (2026-11-08): **1080p60** (owner: "both 30 and 60 work very well"). ← → in the list picks
  720p30 / 720p60 / 1080p30 / 1080p60 (`/data/chiakips4/settings.txt`, default 1080p60); LAN bitrates are chiaki's
  presets (10 / 15 Mbit/s), over the internet 6 / 10. Log at 1080p60: `59.9 fps, 0 lost; decode 7-10 ms (max 13.8,
  0 without deblock)`, upload+stretch 5.6 ms. What it took:
  - **slice threads**: the PS5 cuts each frame into 53-67 slices, so FFmpeg's `FF_THREAD_SLICE` with 4 threads
    decodes one frame in parallel, without the frame threading's extra frames of delay. On one thread 1080p30 took
    23-27 ms a frame and the budget guard dropped deblocking on almost every frame: the "pixels" (06.16);
    1080p60 lost frames (47-53 fps);
  - the deblock guard's budget follows the fps (33.3 / 16.7 ms); the stats line shows the real fps.

- **06.15 verified** (2026-11-08): **Remote Play over the internet** (PSN holepunch), tried at home first. In the list,
  □ on a PS5 the PSN account also knows connects through PSN; PS5s that do not answer on this network are listed
  as "Over the internet" (✕). Log: `remote: Connected through PSN` (control hole), `Punched hole for data
  connection`, Senkusha MTU 1454, `stream: 300 frames, 968 KB, 0 lost` at 720p30 / 6 Mbit/s. The session registers
  over RUDP itself, so a PS5 never linked by PIN works too. Not yet tried away from home (phone hotspot). What it
  took (06.11-06.14):
  - chiaki-ng's real `remote/holepunch.c` (`patches/chiaki-ng/remote/holepunch-orbis.patch`: candidate sockets
    through `select`, chiaki-ng's Android branch, so no libevent; no IPv6 socket, as on the Switch), `aia.c`
    without its OpenSSL half, **miniupnpc** for the router's port mapping (`scripts/build_deps.sh`);
    `src/remote.c` runs the device list and the punching on its own thread; `psn.c` refreshes the access token;
  - Sony's push servers (`*-pushcl.np.communication.playstation.net`) send only their leaf certificate; chiaki-ng
    repairs the chain over AIA with OpenSSL only. The missing intermediate (COMODO RSA Domain Validation Secure
    Server CA, until 2029-02-11) is in `assets/cacert.pem`, and curl's default CA bundle is `/app0/cacert.pem` (06.12);
  - the push websocket answered **403** until the sign-in carried a client device id: chiaki-ng's
    `psnLoginUrl()` appends `duid=` (06.13). `psn.txt` keeps it; an older sign-in gets □ "Set up internet play",
    a phone page that only signs in (no PIN);
  - **musl's `CLOCK_MONOTONIC` is Linux's 1, which the FreeBSD kernel reads as `CLOCK_VIRTUAL`** (the process's
    CPU time). Every chiaki timed wait ran on it: the 10 s wait for Ctrl before the data hole took 30+ s, and the
    PS5 hung up first (06.14). `orbis_compat.h` sets 4; curl and miniupnpc rebuilt with it. The decode timings in
    the log were CPU time too until now;
  - 06.13 died once (CE-34878, no signal) after that long wait; not seen since the clock fix.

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
   (base64) of the PSN account that owns the PS5 (chiaki-ng has a script). Done (02.06): keys in
   `/data/chiakips4/hosts.txt`, the PIN sent from the Mac. On-console PIN input (`sceImeDialog`) goes to rung 07.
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
