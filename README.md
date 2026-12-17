<div align="center">

<img src="launcher/icon.jpg" alt="Ridge Racer Slipstream Premium" width="160">

# ridgeracer_nx

**Ridge Racer Slipstream Premium for Nintendo Switch**

An unofficial Nintendo Switch native wrapper for the 32-bit Android release of  
**Ridge Racer Slipstream Premium**, the fan mod by Techboy1997 of Ridge Racer Slipstream (Namco Bandai Games / Invictus Games, 2013).

[![Nintendo Switch](https://img.shields.io/badge/Nintendo_Switch-Homebrew-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](#)
[![Version](https://img.shields.io/badge/Version-0.1.2-4C8BF5?style=for-the-badge)](#)
[![Architecture](https://img.shields.io/badge/AArch32-32--bit_Native-6A1B9A?style=for-the-badge)](#)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg?style=for-the-badge)](LICENSE)

</div>

---

## About

`ridgeracer_nx` is a native wrapper that runs the 32-bit ARM Android build of **Ridge Racer Slipstream 2.3.7** (`com.namcobandaigames.ridgeracerss`, versionCode 2314, armeabi-v7a) on Nintendo Switch.

> [!IMPORTANT]
> **This port was made and tested with the *Ridge Racer Slipstream Premium* mod by Techboy1997**, which is based on the last Android release, 2.3.7. The mod keeps the original package name and versionCode and the game's own native libraries, so an unmodified 2.3.7 copy is expected to work too, but it has not been tested. Older versions (another versionCode, another OBB name) will not work.

It loads the game's original `libRidgeRacer.so` (Invictus Games' own engine, a NativeActivity) together with its FMOD Ex sound libraries, and recreates what Android and the game's Java side did: the OpenGL ES 2 context, the activity and its input queue, the game controller the game polls, the expansion file (OBB), the intro movie, the sound output and the answers the game asks of a phone.

Because the Tegra X1 CPU in the Nintendo Switch natively supports 32-bit ARM (AArch32) execution, the game code runs **directly on the hardware at full native speed**, with no CPU emulation.

> [!NOTE]
> **No game code or assets are included in this repository or in the release.**  
> Users must supply their own legitimate copy of the game's APK and its OBB file.

---

## Features

- **Full Native Performance:** Runs natively on the Switch ARM Cortex-A57 CPU in AArch32 mode, at up to 60 frames a second.
- **Hardware-Accelerated Graphics:** OpenGL ES 2 via `mesa32` (Nouveau), with the game's ETC1 texture set.
- **Controller & Touchscreen:** The game's own gamepad support (made for Android controllers) is fed by the Switch buttons: menus with the D-Pad, racing with the triggers and the stick. Touch works as on mobile, pedals and all. Handheld Joy-Con and a controller work at the same time.
- **Sound:** The game's music and effects through FMOD Ex, played on the Switch's audio output.
- **Intro movie:** The intro (H.264 MP4) plays at the start (decoded by FFmpeg, LGPL). Any button or a touch skips it, and the press does not reach the language screen behind it.
- **Saves & HOME menu:** Your career, cars and settings are saved in the game's folder on the SD card; HOME and sleep pause and resume the game.
- **SaltyNX overlays:** With [SaltyNX](https://github.com/masagrator/SaltyNX) installed, the frame rate and resolution show in Status Monitor and its forks (written by the android32 runtime's `rt_saltynx.c`).
- **One NRO:** The game is a single 32-bit NRO (android32 v2): start it from Sphaira's Homebrew list, or make a HOME menu forwarder for it. Hold **+** and **−** together for a second to close it.

---

## Requirements

### For Players
- A Nintendo Switch running **Atmosphère** custom firmware.
- [Sphaira](https://github.com/NaGaa95/sphaira/releases) **1.1.3 or newer**, opened from its own forwarder (not from the Album or hbmenu): it starts 32-bit NROs.
- A copy of **Ridge Racer Slipstream 2.3.7** for Android (tested with Techboy1997's Premium mod of it) (`com.namcobandaigames.ridgeracerss`, versionCode 2314), the APK with `lib/armeabi-v7a/libRidgeRacer.so` inside. The name of the APK does not matter.
- Its expansion file, `main.2314.com.namcobandaigames.ridgeracerss.obb` (about 1 GB), from `Android/obb/com.namcobandaigames.ridgeracerss/` on an Android device. The APK alone does not contain the tracks, cars and sounds.
- **Using the Techboy1997 Premium mod?** It comes as two APKs: the game APK (about 32 MB) and an *OBB Installer* APK (about 1 GB). Copy only the game APK to the Switch. The OBB is inside the installer: open it with 7-Zip, open `assets/apkobb.zip` inside it, and extract `main.2314.com.namcobandaigames.ridgeracerss.obb`. (If the installer APK ends up in the folder anyway, the port ignores it: it only uses the APK that contains `libRidgeRacer.so`.)

---

## Installation Guide

1. Download the latest release from the [Releases](../../releases) tab:
   - `ridgeracer_nx_0.1.2.zip`
2. Copy the `switch/ridgeracer_nx/` folder from the ZIP to the root of your SD card, so you get:
   ```text
   sdmc:/switch/ridgeracer_nx/
   ```
3. Place your APK and your OBB inside that folder:
   - `ridgeracer_nx.nro` is already there (from the ZIP).
   - Copy your APK into `sdmc:/switch/ridgeracer_nx/` (the name of the apk does not matter).
   - Copy the OBB file into `sdmc:/switch/ridgeracer_nx/obb/`, keeping its name.
4. The final folder structure on your SD card must look like:
   ```text
   sdmc:/switch/ridgeracer_nx/
   ├── ridgeracer_nx.nro
   ├── your-game.apk
   └── obb/
       └── main.2314.com.namcobandaigames.ridgeracerss.obb
   ```
5. Launch **Sphaira** on your Switch:
   - Navigate to **Homebrew** › **Ridge Racer Slipstream** and start it, or
   - choose **Install Forwarder** there and launch the game from its HOME Menu icon.

> [!NOTE]
> The NRO is a 32-bit program: hbmenu cannot start it (it closes at once), and Sphaira opened from the Album shows `Nro32NeedsForwarder`. Install a forwarder for Sphaira itself (**Homebrew** › **sphaira** › **Options** › **Install Forwarder**) and open Sphaira from that HOME Menu icon, or start the game from its own forwarder.

To close the game, hold **+** and **−** together for a second (or use HOME › Close): it returns to Sphaira, or to HOME when started from a forwarder. The game saves as you go.

The first start unpacks the game's libraries from the APK (a few seconds, with a progress bar; again only when the APK changes). Loading a race takes a little longer than on a phone: the tracks are read from the 1 GB OBB on the SD card.

---

## Controls

| Input | Menus | Racing |
| :--- | :--- | :--- |
| **Touchscreen** | Tap (identical to the mobile version) | The on-screen pedals, steering and nitro |
| **Left Stick** | | Steer |
| **D-Pad** | ← / → move between items, ↑ / ↓ previous / next | ← / → steer |
| **A** | Confirm | Gas |
| **ZR** | | Gas |
| **B** | Back | Brake (and reverse when stopped) |
| **ZL** | | Brake |
| **L / R / Y** | | Nitro |
| **X** | | Change the camera |
| **+ / − (Plus / Minus)** | | Pause menu |
| **+ and − held for a second** | Close the game | Close the game |

The intro movie is skipped with any button or a touch.

---

## Configuration

`config.ini` is written to `sdmc:/switch/ridgeracer_nx/` on the first start. Changes apply the next time the game starts.

<details>
<summary>All options</summary>

| Section | Option | Values |
| :--- | :--- | :--- |
| `[controls]` | `touch_screen` | `true` / `false` |
| `[display]` | `resolution` | `auto` (1080 if docked when the game starts), `720`, `1080`: the size the game renders at |
| `[performance]` | `boost_cpu_when_loading` | CPU at 1785 MHz until the first picture |
| `[debug]` | `gl_selftest`, `boot_log_on_screen`, `log_java_calls`, `log_input` | for bug reports |

</details>

If something goes wrong, `debug.log` and `crash.log` are written next to `config.ini`. For a bug report, turn on `log_input` or `log_java_calls` and send the log.

---

## Not in This Port

The online parts are switched off: multiplayer, the game's server (news, special offers, friends), Facebook, Google Play, the store and the ads. The game's Java side answers as a phone with no network, so career, arcade and quick races play offline.

### Fixes to the game itself
- **The OBB read by several threads at once.** The engine reads every file from one shared handle on the OBB, with a seek and then a read and no lock, while more than one thread loads. On a phone the gap between the two is tiny; on the SD card it is not, and files came back wrong (missing textures, a black car). Here each thread keeps its own place in the OBB (`source/rr_obbio.c`).
- **A crash in the tutorial.** A tap on the tutorial's info bar sets a text label that the game's layout does not have; the call is skipped when the label is missing (`source/rr_patches.c`).
- **A crash when moving the right stick on the add-on screen.** The game turns the right stick into four extra menu moves, but its menus only know the four D-Pad directions, and the lookup for any other move read outside its table. Those moves now lead nowhere (`source/rr_patches.c`).
- **Get Now could only be touched.** After an upgrade or a car is ordered, its Buy button is replaced by Get Now, which the game never added to the D-Pad navigation, and the navigation is not rebuilt when an order is placed. The Buy button's place now presses Get Now while it is shown, on the upgrade screen and on the machine screen, and is checked again on every D-Pad move, so A works there (`source/rr_patches.c`).
- **The machine screen lost the cursor after Get Now on a car.** The game handled that press as if it came from the upgrade screen and built the upgrade screen's D-Pad navigation, so the D-Pad did nothing until you left the machine screen and came back. The port now keeps the machine screen's navigation and rebuilds it once the car has arrived.
- **Get Now did nothing in a normal save.** The Premium mod makes deliveries free and instant by emptying `PlayerProfile::GetItemDeliverySpeedUpCost`, but that leaves the price it should return unset, so Get Now compared leftover stack data against the player's money and often did nothing (the mod also removed the "can't afford" popup). The function now returns a real price of zero (`source/rr_patches.c`).

---

## Building from Source

### Prerequisites
- Linux (Ubuntu / Debian / Linux Mint recommended), or Windows with PowerShell
- **Docker**
- Git

> [!IMPORTANT]
> **On Windows, run `git config --global core.autocrlf false` before cloning.** With `autocrlf=true` the runtime's scripts and Makefiles are checked out with CRLF line endings and do not run in the Linux container.

### Build Instructions

1. **Clone the repository with submodules:**
   ```bash
   git clone --recursive https://github.com/iqbalriz/ridgeracer_nx.git
   cd ridgeracer_nx
   ```

2. **Pull the required Docker toolchains:**
   ```bash
   docker pull ghcr.io/vita2hos/devcontainer/vita2hos
   ```

3. **Set up `libnx32`, `mesa32` and `ffmpeg32`:**
   - Compile `libnx32` next to this folder (the build looks for `../libnx32/prefix`):
     ```bash
     git clone https://github.com/aks796/libnx32.git ../libnx32
     ../libnx32/build.sh
     ```
   - Download the prebuilt `mesa32` release into `portlibs32/`:
     ```bash
     tools/get_portlibs.sh
     ```
     (On Windows: `tools\get_portlibs.ps1`.)
   - Build `ffmpeg32` (the intro; FFmpeg 7.1.1, LGPL, downloaded and checked by its script) with the H.264 decoder, and copy its `lib/` and `include/` into `portlibs32/` (all three libraries: `libavformat`, `libavcodec`, `libavutil`):
     ```bash
     git clone https://github.com/aks796/ffmpeg32.git ../ffmpeg32
     ../ffmpeg32/build.sh
     cp -rf ../ffmpeg32/prefix/lib ../ffmpeg32/prefix/include portlibs32/
     ```
     Without it the port builds and runs, but the intro is skipped.

4. **Compile the game NRO:**
   ```bash
   ./build.sh nro
   ```
   (On Windows: `.\build.ps1 nro`.) This makes `ridgeracer_nx.nro`, the 32-bit game itself. `./build.sh` alone makes an ExeFS (`ridgeracer_nx.nsp`), used only for testing in an emulator.

---

## Credits & Acknowledgments

- **Namco Bandai Games** and **Invictus Games**: Original creators of the game. Ridge Racer is a trademark of Bandai Namco Entertainment.
- **[aks796](https://github.com/aks796)**: For the [`android32`](https://github.com/aks796/android32) runtime, [`libnx32`](https://github.com/aks796/libnx32), [`mesa32`](https://github.com/aks796/mesa32), [`ffmpeg32`](https://github.com/aks796/ffmpeg32), and the [`flappybirdsfamily_nx`](https://github.com/aks796/flappybirdsfamily_nx) reference port this family of ports started from.
- **[aks796](https://github.com/aks796)** again, for the movie player of [`pvz_touch_nx`](https://github.com/aks796/pvz_touch_nx) (`pvz_video.c`, MIT), which `rr_video.c` is adapted from.
- **FFmpeg**: The MP4 demuxer and the H.264 and AAC decoders that play the intro (LGPL v2.1+, linked statically; source at ffmpeg.org).
- **[masagrator](https://github.com/masagrator)**: For SaltyNX and its NX-FPS shared block, which the overlays read.
- **[StevensND](https://github.com/StevensND)**: For documenting in [`nfsmw-nx`](https://github.com/StevensND/nfsmw-nx) how a homebrew program can feed SaltyNX's overlays; the android32 runtime's `rt_saltynx.c` (GPL-3.0) is a port of that template.
- **Firelight Technologies**: FMOD Ex, the game's own sound engine (part of the game, not of this project).
- **Andy Nguyen (TheOfficialFloW) & fgsfds**: Dynamic `.so` loader implementations.
- **xerpi**: For `vita2hos`, pioneer of AArch32 native execution on Switch.
- **Switchbrew**: For `libnx` and tools.
- **ITotalJustice**: For Sphaira.
- **Rich Geldreich**: For `miniz` (MIT), which reads the APK.

---

## License

This project's own source is licensed under the [MIT License](LICENSE). The released NRO also contains the android32 runtime's `rt_saltynx.c`, which is GPL-3.0 (a port of StevensND's nfsmw-nx SaltyNX template), so the NRO as a whole is distributed under the GPL-3.0; its full source is this repository with its `runtime` submodule. It also links FFmpeg statically (LGPL v2.1+, source at ffmpeg.org).
The game is by Namco Bandai Games and Invictus Games. This project is not affiliated with or endorsed by Bandai Namco Entertainment, Invictus Games or Nintendo.
