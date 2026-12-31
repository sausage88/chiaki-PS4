# chiaki PS4 🎮

**Play a PS5 from a PS4 with Remote Play.**

This is an unofficial [chiaki-ng](https://github.com/streetpea/chiaki-ng) client that runs **on the PS4 itself**. The PS4 finds your PS5 on the home network, or reaches it over the internet through PSN, and you play with a DualShock 4: picture, sound, gyro and vibration.

It is not an emulator. The PS5 still runs the game; the PS4 is the screen and the controller.

> 🧪 **Early release.** Tried on a PS4 Slim and a PS5 Pro at home. Expect bugs. Reports help a lot (see *Contact* below).

Not endorsed by Sony. chiaki-ng is AGPL-3.0, and so is this port.

---

## ⚡ What You Get

* **Remote Play on the PS4.** 720p or 1080p, 30 or 60 fps. Default is 1080p60.
* **LAN or internet.** Same network: the PS5 shows up in the list. Away from home: PSN holepunch, the same idea as chiaki-ng on a PC.
* **Link from your phone.** Scan the QR code on the TV, sign in to PSN on the phone, enter the PS5 PIN. No PC needed for a normal install.
* **DualShock 4.** Sticks, triggers, touchpad, gyro, vibration, light bar.
* **Host PS and Share.** The PS4 keeps its own PS and Share buttons. Touchpad click + Options is the host's PS; touchpad click + L1 is Create.

---

## 🚀 Installation

You need: a PS4 with **GoldHEN**, a PS5 with Remote Play turned on, and a PSN account that owns that PS5.

1. From the **Releases** section of this repository download `ChiakiPS4.pkg`.
2. Install it on the PS4 with GoldHEN: **Settings → Debug Settings → Game → Package Installer**.
3. Start **chiaki PS4** from the home screen.

The PKG is the whole app. There is no extra game content to copy.

### Link the PS5

1. On the PS5: **Settings → System → Remote Play → Link Device**. Leave the PIN on screen.
2. On the PS4, pick the PS5 in the list and press ✕. A QR code appears.
3. Scan it with your phone. Sign in to PSN, paste Sony's redirect address, type the PIN.
4. Close the Link Device screen on the PS5 if it is still open, then connect.

After that the PS5 stays linked. Data and logs live in `/data/chiakips4`.

### Play

* **✕** connect on the LAN, or over the internet if the PS5 is not on this network.
* **□** on a LAN PS5: play it over the internet through PSN.
* **← →** picture quality: 720p30 / 720p60 / 1080p30 / 1080p60.
* **△** search again.
* **○** back / cancel.
* Leave a game with the **PS** button (the app closes) or when the host ends the session.
* YouTube, films and other protected content cannot be streamed: the app pauses until it is closed. **Options** goes to the PS5 home screen.

Internet play needs a PSN sign-in that includes a device id. An older sign-in gets **□ Set up internet play**.

---

## 🔧 Build (macOS / Linux)

Needs OpenOrbis v0.5.4 in `~/OpenOrbis/PS4Toolchain`, brew `llvm` + `lld`, and Lumen's PacBrew FFmpeg sysroot (`PACBREW_SYSROOT`, default `~/repositories/lumen/third_party/pacbrew/sysroot`).

```bash
git clone --recurse-submodules https://github.com/sausage88/chiaki-PS4.git
cd chiaki-PS4
git submodule update --init third_party/chiaki-ng third_party/mbedtls third_party/opus \
  third_party/json-c third_party/libevent third_party/miniupnp
git -C third_party/chiaki-ng submodule update --init \
  third-party/nanopb third-party/jerasure third-party/gf-complete third-party/curl
make -j$(sysctl -n hw.ncpu)    # → ChiakiPS4.pkg
```

`third_party/chiaki-ng` stays a clean submodule. Orbis fixes live in `patches/` or in `src/` overrides of the same path.

On Linux pass the LLVM folder, `make LLVM_BIN=/usr/lib/llvm-18/bin`, with clang, lld and llvm-ar in it. PkgTool needs OpenSSL 1.1.

Console upload (optional): `PS4_HOST` / `PS4_FTP_PORT` in `local.env` (gitignored), then `make upload` and `make fetch-log`.

Status and internals: [ROADMAP.md](ROADMAP.md).

---

## ✉️ Contact
Questions, bug reports, results on other consoles: **apsausage@gmail.com**

---

## ⚖️ Disclaimer
This is a non-commercial fan project. It is not affiliated with, endorsed by, or connected to Sony Interactive Entertainment. PlayStation, PS4, PS5, DualShock and Remote Play are trademarks of Sony Interactive Entertainment.

Source code: [github.com/sausage88/chiaki-PS4](https://github.com/sausage88/chiaki-PS4), under the [GNU Affero General Public License v3](LICENSE).

---

## Support the Project ☕
If you appreciate my work and want to support the development of this port and future homebrew projects for the PlayStation scene, feel free to drop a donation! It is completely optional but highly appreciated.

* USDT (Network: TRC-20): `TTWDNBNeMJmLyzf5CxhUqrgQynZDgAUZCz`
* Bitcoin (Network: BTC): `1NbMq2pqSR8zdFpLB4H4nQXbxPwzZctaVL`
* Ethereum (Network: ERC-20): `0x93cd7ebc2204a59d6ddd14870470b9069d3666ad`
* Litecoin (Network: LTC): `LN4L3zbrkmGyGKJjG97oWwQXq8ojZSWJAC`

Thank you for supporting the PlayStation Homebrew community! 🎮
