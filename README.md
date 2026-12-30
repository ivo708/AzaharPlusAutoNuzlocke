# AzaharPlus Auto-Nuzlocke

A fork of the [AzaharPlus](https://github.com/AzaharPlus/AzaharPlus) 3DS emulator that enforces **Nuzlocke challenge rules automatically** for *Pokémon Omega Ruby / Alpha Sapphire* (ORAS) and *Ultra Sun / Ultra Moon* (USUM), with anti-cheat measures. It was built for a community Nuzlocke event where the runs were scored.

All game logic lives in `src/core/poke_*.cpp/.h` (~4,700 lines of C++20) and works by reading and patching the emulated console's memory while the game runs:

| Module | What it does |
| --- | --- |
| `poke_reader` / `poke_memory` | Detects which game is running (ORAS or USUM) and reads party, box, bag and battle state from emulated RAM |
| `poke_export` | Decrypts the games' Pokémon data structures (PID-seeded block shuffle + PRNG stream cipher) and exports the team |
| `poke_capture` | One capture per route, no legendaries, evolution-line clause, Poké Balls removed outside allowed encounters, banned items stripped in battle |
| `poke_export` | Level caps per badge (several difficulty tables), automatic death handling (fainted = dead), points per death / wipe |
| `poke_antirq` | Anti rage-quit: closing the emulator mid-battle counts as a loss |

Other changes on top of AzaharPlus:

- Cheat codes, save states and other features that alter a normal playthrough are disabled.
- Save files and the points file are encrypted so they cannot be edited by hand.
- A single build supports both games.

**Building (Windows):** configure with CMake and build `build/citra.sln` in Release with Visual Studio 2022 (`regenerar_solucion.bat` regenerates the solution if the folder moves). The output is `build/bin/Release/azahar.exe`.

Licensed under GPLv2, like the upstream project.

---

<b>AzaharPlus</b> is a fork of the Azahar 3DS emulator that restores some features.

Each version is the same as the corresponding version of Azahar exept for these features:
- Support of 3DS files. If a file works with earlier Citra forks, it works with AzaharPlus.
- Ability to download system files from official servers. No need for an actual 3DS.

The Azahar logo is the property of PabloMK7 and angyartanddraw
---

![Azahar Emulator](https://azahar-emu.org/resources/images/logo/azahar-name-and-logo.svg)

![GitHub Release](https://img.shields.io/github/v/release/AzaharPlus/AzaharPlus?label=Current%20Release)
![GitHub Downloads](https://img.shields.io/github/downloads/AzaharPlus/AzaharPlus/total?logo=github&label=GitHub%20Downloads)

<b>Azahar</b> is an open-source 3DS emulator project based on Citra.

It was created from the merging of PabloMK7's Citra fork and the Lime3DS project, both of which emerged shortly after Citra was taken down.

The goal of this project is to be the de-facto platform for future development.

# Installation

### Windows

Download the latest release from [Releases](https://github.com/AzaharPlus/AzaharPlus/releases).

---

### Android

You can install the app using Obtainium:
1. Download and install Obtainium from [here](https://github.com/ImranR98/Obtainium/releases) (use the file named `app-release.apk`)
2. Open Obtainium and click 'Add App'
3. Type `https://github.com/AzaharPlus/AzaharPlus` into the 'App Source URL' section
4. Click 'Add'
5. Click 'Install'

If you wish, you can also simply install the latest APK from the [Releases](https://github.com/AzaharPlus/AzaharPlus/releases) page.

---
### Linux

It is available as an AppImage on the [Releases](https://github.com/AzaharPlus/AzaharPlus/releases) page.

# Build instructions

Please refer this repository's [wiki](https://github.com/AzaharPlus/AzaharPlus/wiki/Building-From-Source) for build instructions

# How can I contribute?

### Pull requests

If you want to implement a change and have the technical capability to do so, we would be happy to accept your contributions.

If you are contributing a new feature, it is highly suggested that you first make a Feature Request issue to discuss the addition before writing any code. This is to ensure that your time isn't wasted working on a feature which isn't deemed appropriate for the project.

After creating a pull request, please don't repeatedly merge `master` into your branch. A maintainer will update the branch for you if/ when it is appropriate to do so.

# Minimum requirements
Below are the minimum requirements to run Azahar:

### Desktop
```
Operating System: Windows 10 (64-bit), MacOS 13.4 (Ventura), or modern 64-bit Linux
CPU: x86-64/ARM64 CPU (Windows for ARM not supported). Single core performance higher than 1,800 on Passmark
GPU: OpenGL 4.3 or Vulkan 1.1 support
Memory: 2GB of RAM. 4GB is recommended
```
### Android
```
Operating System: Android 9.0+ (64-bit)
CPU: Snapdragon 835 SoC or better
GPU: OpenGL ES 3.2 or Vulkan 1.1 support
Memory: 2GB of RAM. 4GB is recommended
```
