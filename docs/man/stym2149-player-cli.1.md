---
title: STYM2149-PLAYER-CLI
section: 1
header: STYM2149 manual
footer: STYM2149 @VERSION@
date: @DATE@
---

# NAME

stym2149-player-cli - play, list or export Atari ST music without the STYM2149 Player's window

# SYNOPSIS

**stym2149-player-cli** **\-\-play** *FILE*... [*options*]

**stym2149-player-cli** **\-\-export** *OUT* *FILE*... [*options*]

**stym2149-player-cli** **\-\-list** *FILE*...

**stym2149-player-cli** **\-\-playlist-out** *OUT.m3u* *FILE*... [*options*]

**"STYM2149 Player"** **\-\-play** | **\-\-export** *OUT* | **\-\-list** *FILE*... [*options*]  (Linux, macOS)

# DESCRIPTION

**stym2149-player-cli** is the STYM2149 Player in a terminal. It plays music on the audio output, writes it into
audio files, or tells what the files hold. Each file is rendered as the Player's Record renders it: the YM2149 and
the DMA sound of the Atari ST and STE, emulated.

On Linux and macOS, the STYM2149 Player application given the same options does the same without opening its window.
Files given without **\-\-play**, **\-\-list** or **\-\-export** open the window with them.

*FILE* is any file the Player plays: a YM dump (YM2 to YM6, YMT), an SNDH, an SC68 file, a maxYMiser, YM-Tracker,
TTrak or Arkos Tracker song, an XM, MOD, S3M or OKT module, a Replay BIN or a .SYR module of STYM2149, a STYM2149
project, or a playlist (**.m3u**, **.m3u8**:
one path per line, relative to the list's folder, **#** for comments).

# ACTIONS

**\-\-play**
:   Play the files on the audio output, one after the other. Ctrl+C stops.

**\-\-export** *OUT*
:   Render into the file *OUT* (**.wav**, **.flac**, **.mp3**; **.wav** added without extension), or, for several
    files, into the folder *OUT*, each file named as the Player's Record all names it.

**\-\-list**
:   Show each file's format, title, author, subsongs, lengths and replay rate. Several titles (a playlist) are
    numbered, then counted with their total length (a pass of each subsong played; a project's length the one its
    file holds, else measured).

**\-\-no-length**
:   With **\-\-list**, measure no project: one saved without its length counts as of unknown length.

**\-\-playlist-out** *OUT*
:   Write the list (the files and playlists given, **\-\-shuffle** and **\-\-start** applied) into the playlist *OUT*,
    as the Player's Save playlist writes it, each title by its full path; nothing is played.

**\-\-help**, **-h**
:   Show the options.

**\-\-version**, **-V**
:   Show the version.

# OPTIONS

**\-\-subsong** *N*|**all**
:   The subsong played: the file's default one otherwise; **all** plays each in turn.

**\-\-loops** *N*
:   Play each file *N* times (1 to 99; 1).

**\-\-forever**
:   Play the list again and again until Ctrl+C (**\-\-play** only).

**\-\-shuffle**
:   The titles in a random order, each once a round; with **\-\-forever**, drawn again each round.

**\-\-start** *N*
:   The list from its title *N* (1 for the first, the playlists opened); with **\-\-shuffle**, that title first.

**\-\-speed** *P*
:   The speed of a tune in percent, the pitch kept (25 to 400; 100). A project plays at its tempo.

**\-\-machine** **st**|**ste**
:   The Atari emulated: ST by default, STE for a tune that plays the DMA sound.

**\-\-volume-table** *T*
:   The volume table of a module played on the ST: **computed**, **wizzcat**, **terence**, **dnt**, **hextracker**.

**\-\-seconds** *S*
:   The length of a tune of unknown length, in seconds or *m*:*ss* (180).

**\-\-fade** *S*
:   Fade out over the last *S* seconds (0 to 30; 0).

**\-\-rate** *HZ*
:   The output rate: the audio device's own when playing, 48000 when exporting.

**\-\-format** **wav**|**flac**|**mp3**
:   The format of the files written into a folder (**wav**).

**\-\-quiet**, **-q**
:   Print nothing but the errors.

# EXIT STATUS

**0**
:   Every file played, was listed or exported.

**1**
:   A file could not be read, played or written.

**2**
:   The options were refused (the usage is shown).

**130**
:   Ctrl+C stopped it.

# FILES

*~/.config/STYM2149 Player.settings* (Linux), *~/Library/Application Support/STYM2149 Player.settings* (macOS),
*%APPDATA%\\STYM2149 Player\\STYM2149 Player.settings* (Windows)
:   The STYM2149 Player's settings: **\-\-play** uses the audio output chosen in Options > Audio settings, the system's
    default one otherwise.

*~/.config/STYM2149 Player/Preferences.settings* (Linux)
:   The Player's preferences: the YM mixing of its Settings (measured or Hatari's model).

# EXAMPLES

Play two tunes and a playlist:

    stym2149-player-cli --play tune.sndh other.ym list.m3u

Every subsong of an SNDH, twice each, on an STE:

    stym2149-player-cli --play --subsong all --loops 2 --machine ste tune.sndh

Render a tune into a FLAC file, faded out over its last 5 seconds:

    stym2149-player-cli --export tune.flac --fade 5 tune.sndh

Render several files into a folder, as MP3:

    stym2149-player-cli --export music --format mp3 *.sndh

# SEE ALSO

**stym2149-player**(1), **stym2149**(1), **stym2149-synth**(1). The STYM2149 manual (MANUAL.pdf, section 1.4),
installed with the documentation.

# AUTHOR

Pascal 'Indus' Nowak (with Claude's help). Copyright © 2026 Indus / PRISM. Licence: AGPLv3.
