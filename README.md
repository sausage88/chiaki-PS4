# chiakiPs4

PS5/PS4 Remote Play client that runs **on a PS4** (GoldHEN, OpenOrbis), built on
[chiaki-ng](https://github.com/streetpea/chiaki-ng) (`third_party/chiaki-ng`, submodule).
Goal: play a PS5 Pro on a PS4 Slim over the home LAN.

Not endorsed by Sony. chiaki-ng is AGPL-3.0, and so is this port.

## Build (macOS / Linux)

Needs the same environment as the SourceEngine port: OpenOrbis v0.5.4 in `~/OpenOrbis/PS4Toolchain`,
brew `llvm` + `lld`.

```bash
git submodule update --init third_party/chiaki-ng
git submodule update --init third_party/mbedtls third_party/opus
git -C third_party/chiaki-ng submodule update --init third-party/nanopb third-party/jerasure third-party/gf-complete third-party/curl
make -j$(sysctl -n hw.ncpu)    # → ChiakiPS4.pkg (first run also builds mbedtls/opus and the nanopb venv)
make upload                     # GoldHEN FTP → /data/pkg/ChiakiPS4.pkg
make fetch-log                  # /data/chiakips4/boot.log → _boot_latest.log
```

Console address: `PS4_HOST` / `PS4_FTP_PORT` in `local.env` (gitignored). Without it the scripts reuse
`../SourceEngine/ps4/local.env`.

Status and plan: [ROADMAP.md](ROADMAP.md).
