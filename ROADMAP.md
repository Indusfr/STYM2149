# Roadmap

Programming: Pascal 'Indus' Nowak (with Claude's help) — Copyright © 2026 Indus / PRISM. Licence: AGPLv3 (see LICENSE).

What is planned after today's version. These are intentions, not promises: the order and the content can change,
and nothing here has a date. What is done moves to the [changelog](CHANGELOG.md). [Version française](ROADMAP.fr.md).

## 0.9.0 — being finished

The first public version, for Windows, Linux and macOS. Its functions are frozen; what is left is testing, fixing and
publishing. One exception to the freeze: a MIDI file dropped on the Tracker or the Piano Roll imports only its notes,
into the pattern and track aimed at (done).

## 1.0.0

**Hosts and formats**
- AAX, for Pro Tools.
- NKS support (Native Instruments Komplete Kontrol and Maschine: presets browsed and parameters mapped), once Native
  Instruments has agreed; the NKS preset pack would ship outside this repository if the agreement allows it.
- The General Instrument AY-3-8910 PSG emulated beside the YM2149 (its volume curve and its envelope of 16 steps), in
  STYM2149, the Player and the Synth, applications and plugins: chosen per project, and per PSG in Multi-PSG; for the
  `.AY` and VGM files and the ZX Spectrum, Amstrad CPC and MSX rips, with the ZX and CPC clocks already there.
- Furnace Tracker: import of its AY/YM songs, export to `.fur`.
- VGM files: import and export.
- `.AY` files (ZX Spectrum, Amstrad CPC, MSX): import.
- Ripped music: the formats of the Atari replay routines (Jochen Hippel, Mad Max and others), and a raw binary with
  its init and play addresses.

**Playing and working**
- Play live on a real ST or STE, or on Hatari: STYM2149 sends the registers over MIDI to a small program on the Atari,
  so that you compose in STYM2149 and hear the real chip.
- MIDI in the Player, the application and the view: drive one or more Players or Atari ST in Multi-PSG.
- One layer of commands shared by everything that drives STYM2149 from outside: the Lua scripts, the controllers, the
  MCP server and the Stream Deck's local server (each command one undo step, the same names everywhere); it comes
  first, before Lua and MCP.
- An MCP server, off by default and local only, so that an AI assistant can read and edit a project (each action one
  undo step).
- Lua scripting across the application: generative scripts (patterns, arpeggios, euclidean figures), batch work, tools
  of your own to share.
- Rendering on several processor cores in 48 and 64 channels, if measurements show that one core is not enough.
- A SNDH, SC68, YM, MOD, XM, S3M or OKT file (and the other imported formats) dropped on the Tracker or the Piano Roll
  imports only its notes, into the pattern and track aimed at, as a MIDI file already does: the same gesture, through
  the existing importers.

**The Player**
- VGM, `.AY` files and ripped music played in the Player, as it plays SNDH, SC68 and YM today.
- Every SC68 played in the Player and imported into STYM2149, the Amiga ones included, as if on an STE (or on an ST,
  converted for the YM): the Amiga routine runs in the 68000 emulator, and what it sends to Paula and the CIA timers is
  played by the STE's DMA sound, as the MOD import does, or as digis on the YM for an ST.
- MOD, XM, S3M and OKT modules played in the Player and imported into STYM2149 as if on an STE (DMA sound, with more
  than 4 voices mixed by the 68000) or on an ST (mixed for the YM), with every effect of each format played as
  faithfully.
- Play on a real ST or STE, or on Hatari, from the Player: the registers go over MIDI to the same small program on the
  Atari.
- The AY-3-8910 in the Player too (see Hosts and formats): the chip of each file chosen, or taken from the file.
- A dated History: the day and time each title began, how long it was heard, a mark when it was skipped before its
  end, a separator for each day; kept in a file of its own (about 1,000 plays, or a number of days to choose), exported
  as text or as `.m3u`, and Clear history after a confirmation.

**The GEM interface library**
- gemui in a repository of its own, under the MPL 2.0, as a shared library (`.dll`, `.so`, `.dylib`) or a static
  one; STYM2149, its Player and its Synth, applications and plugins, load it as one shared library installed once.
  The EmuTOS fonts stay under the GPL, in a package of their own.

**Getting started and installing**
- Template projects and tutorials in the Help menu (SID lead, Sync Buzzer, Digidrums, polymetry and more).
- Several audio outputs in the standalone Studio and Player: each PSG or each track on outputs of its own,
  especially for the extended YM modes and Multi-PSG.
- A check for new versions, off by default (GitHub releases only), in STYM2149, its Player and its Synth.
- Linux: AppImage or Flatpak.

**Controllers**
- A STYM2149 plugin for Elgato's Stream Deck application (every model, Original to Neo, and Stream Deck Mobile):
  its keys drawn by STYM2149 in the GEM look with the state (Play green while playing, Rec red, the patterns' names
  and colours, the knobs' page), its actions the MIDI map's commands, the Stream Deck +'s dials and touch strip for
  the tempo and the levels; it speaks to STYM2149 on this computer only (localhost). Windows and macOS, where
  Elgato's application runs. Until then, its MIDI plugins and the MIDI map do the keys, without their state.

## 1.1.0

- Export to `.AY` files (ZX Spectrum, Amstrad CPC, MSX).
- In the Player, after the Sleep timer, an action of your choice: stop, quit the Player, put the computer to sleep or
  shut it down, with a 30 second alert to cancel (standalone Player only).
- VST2, VST3 and CLAP plugins hosted in the standalone application, in 16 to 64 channels: effects on each track and on
  the Master, instrument tracks.
- A foobar2000 component that plays every file of each format, not only those STYM2149 reads today: SNDH, SC68 (Atari
  and Amiga), YM, MOD, XM, S3M, OKT, PT3, VGM, .AY, the Atari trackers, .SYR and .stym. It is built on a small playback
  library with a C API, shared with the Player and usable by other players. The foobar2000 SDK is under the BSD
  3-clause license; the combination with foobar2000 needs a license exception.

## In parallel

- A native player for the Atari ST, STE, TT, Falcon and CT60, a project of its own that goes on beside the versions
  above. It plays the SC68 files too, the Amiga ones included, as STYM2149 plays them from 1.0.

## Later

- Native drivers for the Native Instruments Maschine and Komplete Kontrol (displays, lights), and the displays of
  Ableton Push 2 and Push 3.
