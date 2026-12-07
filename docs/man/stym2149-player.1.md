---
title: STYM2149-PLAYER
section: 1
header: STYM2149 manual
footer: STYM2149 @VERSION@
date: @DATE@
---

# NAME

stym2149-player - the STYM2149 Player, an Atari ST music player

# SYNOPSIS

**stym2149-player** [*FILE*...]

**stym2149-player** **\-\-play** | **\-\-export** *OUT* | **\-\-list** *FILE*... [*options*]

# DESCRIPTION

The STYM2149 Player plays the music of the Atari ST and STE in a window drawn as the Atari GEM desktop: YM dumps,
SNDH and SC68 files, maxYMiser, YM-Tracker, TTrak and Arkos Tracker songs, XM, MOD, S3M and OKT modules, STYM2149
projects and playlists (**.m3u**, **.m3u8**), on an emulated YM2149 and the STE's DMA sound. It records what it plays
into WAV, FLAC or MP3 files.

The files given on the command line open in its window, as if dropped on it. A second start with files gives them
to the Player already running, which comes to the front. Options starting with **-** and missing files are left out.

On Linux and macOS, **\-\-play**, **\-\-list**, **\-\-export**, **\-\-help** or **\-\-version** play, list or export
the files in the terminal without opening the window: see **stym2149-player-cli**(1) for these options.

# FILES

*~/.config/STYM2149 Player.settings*
:   The window's settings: its place, its audio output (Options > Audio settings), the last files.

*~/.config/STYM2149 Player/Preferences.settings*
:   The preferences of Options > Settings.

*/usr/share/STYM2149 Player/Languages*, *~/.local/share/STYM2149 Player/Languages*
:   The interface and tooltip languages (**.po**).

# SEE ALSO

**stym2149-player-cli**(1), **stym2149**(1), **stym2149-synth**(1). The STYM2149 manual (MANUAL.pdf, sections 1.4
and 4.5), installed with the documentation.

# AUTHOR

Pascal 'Indus' Nowak (with Claude's help). Copyright © 2026 Indus / PRISM. Licence: AGPLv3.
