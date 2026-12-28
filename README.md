# STYM2149

*[Version française](README.fr.md)*

Software instrument and music workstation that emulates the YM2149F sound chip of the Atari ST (and STE), with an Atari GEM interface: a plugin (VST3, VST2, CLAP, LV2) and a standalone application. Three programs come from the same sources:

- **STYM2149**: the whole instrument, with its Synth, Studio and Player views.
- **STYM2149 Player**: the Player view on its own, a player of Atari ST music (SNDH, SC68, YM, trackers, modules) with a playlist, and its command line `stym2149-player-cli` ([manual, 1.4](docs/MANUAL.md#14-stym2149-player)).
- **STYM2149 Synth**: the Synth view on its own, as an instrument plugin and a standalone application, without the sequencer, Song, Tracker, Mixer or Player ([manual, 1.5](docs/MANUAL.md#15-stym2149-synth)).

Programming: Pascal 'Indus' Nowak (with Claude's help) — Copyright © 2026 Indus / PRISM. Licence: AGPLv3.

- **Voice modes**: Authentic 3ch (one YM, its Digidrum track and, on an STE, its DMA track: what a real Atari plays), Multi-PSG 2 to 16 (several Ataris, each an ST or an STE with its own settings), 16, 32, 48 or 64 tracks with polyphony; Atari ST, STE, ZX Spectrum and Amstrad CPC clocks; Raw, ST and STE output chains, STE bass and treble.
- **Sounds**: timer effects of the Atari ST (SID, Sync Buzzer with YM Pad, FM, Digidrums), tuned buzzer, STE DMA sound and Sample Mix (eight sample tracks mixed by the 68000), FM Voice, ADSR, pitch and Modulation tables, two LFOs per sound, arpeggiator, slides with curves, retrigger, echo of the notes and delay; 1024 factory sounds.
- **Studio**: step sequencer with Piano Roll, Tracker, Sequencer (the Song on a time line), Session view with grid controllers (Launchpad, Push, APC, Fire…), Song with markers and loops, polymetry, Euclid, automation; 4096 instruments, Patches, Drum Kit, Digidrums and DMA sample editors with the memory of the Atari; Mixer, Track FX and Master FX with mastering.
- **MIDI**: routing per track, MPE, velocity and aftertouch curves, MIDI learn, controller scripts (Lua) and Mackie Control; 2285 host parameters with stable IDs; patterns, songs and settings are saved with the project.
- **Files**: player of SNDH, SC68, YM, PT3, VGM, maxYMiser, YM-Tracker, Arkos Tracker and TTrak tunes and XM, MOD, S3M and OKT modules; import of MIDI files, tracker songs and modules (Quartet too), and of SNDH, SC68 and YM tunes as editable patterns; export of MIDI, WAV and stems, FLAC and MP3 (Player), VBL, YM3, YM6, SNDH and SC68 for a real ST or STE, maxYMiser, YM-Tracker, TTrak and Arkos Tracker songs, and Replay BIN: the 68000 replay routine STYMREPL with the Songs, for a demo or a game.
- Interface in English, French, German, Spanish, Portuguese and Italian; six demo songs.
- No network access, no telemetry: STYM2149 never connects to anything.

The [user manual](docs/MANUAL.md) explains installation and every window.

## Install

Version 0.9.0 is the first public build, for Windows (x64, and x86 for 32-bit hosts), Linux (x64) and macOS 11 or later (universal: Apple Silicon and Intel). AAX comes with 1.0.0. STYM2149, the STYM2149 Player and STYM2149 Synth each have their installer and packages, and install side by side.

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

### macOS 11 or later (Apple Silicon or Intel)

`STYM2149-0.9.0-macos.pkg` installs STYM2149 for every user: the application in `/Applications`, the AU, VST3, VST2 and CLAP in `/Library/Audio/Plug-Ins`, a check box for each. `STYM2149-Suite-0.9.0-macos.pkg` installs STYM2149, STYM2149 Synth and the STYM2149 Player together. The installers are not signed with a Developer ID: the first time, macOS refuses to open one; open **System Settings > Privacy & Security** and click **Open Anyway**. Everything is universal (arm64 and x86_64), built and checked on GitHub's Macs (auval, pluginval at level 10, clap-validator).

Without the installer, `STYM2149-macOS-universal.zip` holds the bundles: copy each one to its folder.

| Bundle | Folder |
|---|---|
| `STYM2149.component` (AU) | `~/Library/Audio/Plug-Ins/Components` |
| `STYM2149.vst3` | `~/Library/Audio/Plug-Ins/VST3` |
| `STYM2149.vst` (VST2) | `~/Library/Audio/Plug-Ins/VST` |
| `STYM2149.clap` | `~/Library/Audio/Plug-Ins/CLAP` |
| `STYM2149.app` (standalone application) | `/Applications` |

The bundles are signed ad hoc but not notarised. Before the first start, remove the quarantine that the download put on them, otherwise macOS says that they are damaged:

```sh
xattr -dr com.apple.quarantine ~/Downloads/STYM2149-macOS
```

Then let your host rescan its plugins. The zip also holds an AAX bundle, not signed for Pro Tools, which does not load it.

### STYM2149 Player and STYM2149 Synth

The same way: `STYM2149-Player-0.9.0-windows-x64-setup.exe` (or the portable `.zip`) and `STYM2149-Synth-0.9.0-windows-x64-setup.exe` on Windows; the `stym2149-player` and `stym2149-synth` packages (`.deb`, `.rpm`) or their archives on Linux; `STYM2149-Player-0.9.0-macos.pkg` and `STYM2149-Synth-0.9.0-macos.pkg` (or their zips) on macOS. Details in the manual, sections [1.4](docs/MANUAL.md#14-stym2149-player) and [1.5](docs/MANUAL.md#15-stym2149-synth).

## Build

Requirements: CMake 3.22 or later, a C++20 compiler (GCC 11 or later, Clang 16, MSVC 2022 or Xcode 15), Git. Ninja for the `linux` preset.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSTYM_BUILD_PLUGIN=ON
cmake --build build --parallel --target STYM2149_All STYM2149_CLAP STYM2149Player_All STYM2149PlayerCli STYM2149Synth_All STYM2149Synth_CLAP
```

With presets: `cmake --preset linux` (Ninja, Release, folder `build-linux`), `cmake --preset windows` (Visual Studio 2022 x64, folder `build-windows`) or `cmake --preset windows-x86` (Visual Studio 2022 Win32, folder `build-windows-x86`), then `cmake --build --preset` with the same name; add `-DSTYM_BUILD_PLUGIN=ON` to the configuration to build the programs. Without that option, only the libraries of the core are built.

### Plugin and programs

CMake downloads JUCE 8.0.15 and clap-juce-extensions at verified commits. Targets: `STYM2149` and `STYM2149Synth` (plugins and standalone applications), `STYM2149Player` and `STYM2149PlayerCli` (applications). Formats: VST3, VST2, LV2, CLAP and Standalone on Linux; VST3, VST2, CLAP and Standalone on Windows x64 and x86 (`-A Win32`; AAX is compiled for x64 but not shipped yet); AU, VST3, VST2, CLAP and Standalone on macOS. The VST2 format is built without Steinberg's VST2 SDK, from the headers of `third_party/vst2-juce`, checked against Xaymar's clean-room SDK (`third_party/vst2sdk`, BSD-3-Clause). Output in `build/src/plugin/STYM2149_artefacts/Release/` (and `STYM2149Player_artefacts`, `STYM2149Synth_artefacts`). On Linux, JUCE needs the development packages of ALSA, JACK, FreeType, Fontconfig and X11.

Packages: `packaging/linux/make_tarball.sh`, `make_player_tarball.sh` and `make_synth_tarball.sh` build the Linux archives, `packaging/linux/make_packages.py` the RPM and DEB packages of the three programs (the RPM needs rpmbuild); `packaging/windows/STYM2149.iss`, `STYM2149Player.iss` and `STYM2149Synth.iss` are the Inno Setup 6 scripts of the Windows installers.

### Assets and replay routine

- `assets`: the icons (PNG), GEM fonts (BDF) and data (factory sounds, Information demo) of the interface as files of their own, read by the programs from their Assets folder when they start (`assets/README.md`).
- `tools/replay`: reassembles the 68000 replay routine STYMREPL (`src/ymio/replay/STYMREPL.S`) after a change: `cmake -P tools/replay/build.cmake` (needs the GNU 68000 assembler, package `binutils-m68k-linux-gnu`).

## Documentation

- [User manual](docs/MANUAL.md) ([français](docs/MANUAL.fr.md))
- [Architecture guide](docs/ARCHITECTURE.md), [file format](docs/FILE_FORMAT.md), [MIDI controllers](docs/CONTROLLERS.md) ([français](docs/CONTROLLERS.fr.md))
- PDF manuals: [English](docs/MANUAL.pdf), [français](docs/MANUAL.fr.pdf); man pages in `docs/man`
- [Comparison with ymVST, YM520, Plogue chipsounds and AYUNA](docs/comparison/comparison.md), as of 8 December 2026 ([PDF](docs/comparison/comparison.pdf); [français](docs/comparison/comparison.fr.md))
- [Roadmap](ROADMAP.md) ([français](ROADMAP.fr.md)), [changelog](CHANGELOG.md)

## No warranty

STYM2149 is free software, given for free and provided as is, without any warranty (sections 15 and 16 of the GNU
AGPLv3): no feature is guaranteed, the MIDI controllers included. Most controller files were written from their
makers' guides; the status of each is in the [MIDI controllers manual](docs/CONTROLLERS.md), 4.1. Product names are
trademarks of their owners; STYM2149 is not affiliated with them.

## Licence

GNU Affero General Public License v3 (see [LICENSE](LICENSE)). The emulation builds on AtariAudio by Leonard/Oxygene (Arnaud Carré) and ym2149-rs by slippyex, both MIT; SNDH files are played by AtariAudio's Atari machine with Karl Stenerud's Musashi 68000 emulator (MIT), SC68 files with the replays of sc68 by Benjamin Gerard (GPL v3); LHA decompression is ported from pylzh by Hirofumi Ukawa (Apache-2.0); the GEM fonts and the desktop icons come from EmuTOS (GPL); the plugin uses JUCE 8 under the AGPLv3. Every component and its licence: [THIRD_PARTY.md](THIRD_PARTY.md); licence texts in [third_party/licenses](third_party/licenses).
