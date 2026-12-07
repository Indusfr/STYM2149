# STYM2149

*[Version française](README.fr.md)*

Software instrument (VST3, VST2, CLAP, LV2 and Standalone; AU and AAX to come) that emulates the YM2149F sound chip of the Atari ST, with an Atari GEM interface.

Programming: Pascal 'Indus' Nowak (with Claude's help) — Copyright © 2026 Indus / PRISM. Licence: AGPLv3.

- Up to 64 tracks: one chip with 3 voices, two chips (2 × 3 voices), 16, 32, 48 or 64 tracks; Atari ST, ZX Spectrum and Amstrad CPC clocks; Raw, ST and STE output chains.
- Timer effects of the Atari ST (SID, Sync Buzzer, FM, Digidrums), tuned buzzer, STE DMA sound, ADSR, vibrato, an LFO per track, arpeggios synchronised to the tempo, slides, an echo of the notes in every mode and a delay in 16 and 32 channels.
- 64-track step sequencer with Song, mixer, 127 instruments and instrument sequences, MIDI learn.
- 1102 host parameters, with stable IDs; patterns, songs and settings are saved with the project.
- Files: YM, SNDH, SC68, PT3 and VGM player, MIDI import and export, WAV and stems export, VBL, YM3, YM6, SNDH and SC68 export for a real ST or STE, XM, MOD, S3M and OKT import, Arkos Tracker 2 and 3 import (its player ported, MIT), YM, SNDH, SC68, PT3 and VGM import as editable patterns.
- No network access, no telemetry: STYM2149 never connects to anything.
- **STYM2149 Synth**: the Synth view on its own, as an instrument plugin and a standalone application, without the sequencer, Song, Tracker, Mixer or Player ([manual, 1.5](docs/MANUAL.md#15-stym2149-synth)).

The [user manual](docs/MANUAL.md) explains installation and every window.

## Install

Version 0.9.0 is the first public build, for Windows (x64, and x86 for 32-bit hosts) and Linux (x64). macOS and AAX come with 1.0.0.

### Windows 10 or 11 (x64 or x86)

Run `STYM2149-0.9.0-windows-setup.exe`, on 64-bit or 32-bit Windows. It installs for all users and asks for administrator rights:

| Component | Folder |
|---|---|
| VST3 | asked during installation (proposes `C:\Program Files\Common Files\VST3\PRISM`) |
| VST2 | asked during installation (proposes `C:\Program Files\VstPlugins\PRISM`) |
| CLAP | `C:\Program Files\Common Files\CLAP\STYM2149.clap` |
| 32-bit VST3, VST2 and CLAP, for 32-bit hosts | the same folders under `C:\Program Files (x86)` |
| Standalone application | `C:\Program Files\PRISM\STYM2149` (can be changed during installation) |

The VST3 and CLAP folders are the standard ones that DAWs scan by default; if STYM2149 does not appear, rescan the plugins. VST2 has no standard folder: add the one above to the host's VST2 folders if needed. Prefer VST3 or CLAP when the host offers them; VST2 is for hosts that load only VST2.

The installer is not code-signed. Windows SmartScreen may show "Windows protected your PC": click **More info**, then **Run anyway**. Uninstall from Settings > Apps.

### Linux (x86_64)

RPM package (Fedora, RHEL 9 and derivatives) or DEB package (Debian 12, Ubuntu 22.04 or later), for the whole system, in `/usr/lib/vst3`, `/usr/lib/vst`, `/usr/lib/lv2`, `/usr/lib/clap`, and the command `stym2149`:

```sh
sudo dnf install ./stym2149-0.9.0-<build>.x86_64.rpm
sudo apt install ./stym2149_0.9.0-<build>_amd64.deb
```

Or the archive, for your user only, on any distribution:

```sh
tar xzf STYM2149-0.9.0-linux-x86_64.tar.gz
cd STYM2149-0.9.0-linux-x86_64
./install.sh               # copies to ~/.vst3, ~/.vst, ~/.lv2, ~/.clap and ~/.local/bin
./install.sh --uninstall   # removes them
```

## Build

Requirements: CMake 3.22 or later, a C++20 compiler (GCC 11 or later, Clang 16, MSVC 2022 or Xcode 15), Git. Ninja for the `linux` preset.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSTYM_BUILD_PLUGIN=ON
cmake --build build --parallel --target STYM2149_All STYM2149_CLAP
```

With presets: `cmake --preset linux` (Ninja, Release, folder `build-linux`), `cmake --preset windows` (Visual Studio 2022 x64, folder `build-windows`) or `cmake --preset windows-x86` (Visual Studio 2022 Win32, folder `build-windows-x86`), then `cmake --build --preset` with the same name; add `-DSTYM_BUILD_PLUGIN=ON` to the configuration to build the programs. Without that option, only the libraries of the core are built.

### Plugin and programs

CMake downloads JUCE 8.0.15 and clap-juce-extensions at verified commits. Formats: VST3, VST2, LV2, CLAP and Standalone on Linux; VST3, VST2, CLAP and Standalone on Windows x64 and x86 (`-A Win32`; AAX is compiled for x64 but not shipped yet); AU, VST3, VST2, CLAP and Standalone on macOS. The VST2 format is built without Steinberg's VST2 SDK, from the headers of `third_party/vst2-juce`, checked against Xaymar's clean-room SDK (`third_party/vst2sdk`, BSD-3-Clause). Output in `build-plugin/src/plugin/STYM2149_artefacts/Release/`. On Linux, JUCE needs the development packages of ALSA, JACK, FreeType, Fontconfig and X11.

Packages: `packaging/linux/make_tarball.sh` builds the Linux archive, `packaging/linux/make_packages.py` the RPM and DEB packages of STYM2149 and of the STYM2149 Player (the RPM needs rpmbuild); `packaging/windows/STYM2149.iss` is the Inno Setup 6 script of the Windows installer.

### Assets and replay routine

- `assets`: the icons (PNG), GEM fonts (BDF) and data (factory sounds, Information demo) of the interface as files of their own, read by the programs from their Assets folder when they start (`assets/README.md`).
- `tools/replay`: reassembles the 68000 replay routine STYMREPL (`src/ymio/replay/STYMREPL.S`) after a change: `cmake -P tools/replay/build.cmake` (needs the GNU 68000 assembler, package `binutils-m68k-linux-gnu`).

## Documentation

- [User manual](docs/MANUAL.md) ([français](docs/MANUAL.fr.md))
- [Architecture guide](docs/ARCHITECTURE.md)
- [Changelog](CHANGELOG.md)

## Licence

GNU Affero General Public License v3 (see [LICENSE](LICENSE)). The emulation builds on AtariAudio by Leonard/Oxygene (Arnaud Carré) and ym2149-rs by slippyex, both MIT; SNDH files are played by AtariAudio's Atari machine with Karl Stenerud's Musashi 68000 emulator (MIT), SC68 files with the replays of sc68 by Benjamin Gerard (GPL v3); LHA decompression is ported from pylzh by Hirofumi Ukawa (Apache-2.0); the GEM fonts and the desktop icons come from EmuTOS (GPL); the plugin uses JUCE 8 under the AGPLv3. Every component and its licence: [THIRD_PARTY.md](THIRD_PARTY.md); licence texts in [third_party/licenses](third_party/licenses).
