---
title: STYM2149-SYNTH
section: 1
header: STYM2149 manual
footer: STYM2149 @VERSION@
date: @DATE@
---

# NAME

stym2149-synth - STYM2149 Synth, the YM2149 (Atari ST) synthesizer, as a standalone application

# SYNOPSIS

**stym2149-synth** [*FILE*...]

# DESCRIPTION

STYM2149 Synth is the Synth view of STYM2149 on its own: the YM2149F and the STE's DMA sound played from MIDI or
from its on-screen keyboard, with STYM2149's sounds, its 1024 factory sounds, its arpeggiator, modulation and
effects, without sequencer, tracker or player. It is a plugin for a DAW (VST3, VST2, CLAP, LV2), and this standalone
application. Its presets and projects are STYM2149's.

The files given on the command line open in the window as if dropped on it.

# FILES

*~/.config/STYM2149 Synth.settings*
:   The application's settings: its audio and MIDI devices, its window.

*~/.config/STYM2149 Synth/Preferences.settings*
:   The preferences of Options > Settings.

*/usr/share/STYM2149 Synth/Languages*, *~/.local/share/STYM2149 Synth/Languages*
:   The interface and tooltip languages (**.po**).

# SEE ALSO

**stym2149**(1), **stym2149-player**(1). The STYM2149 manual (MANUAL.pdf, section 1.5), installed with the
documentation.

# AUTHOR

Pascal 'Indus' Nowak (with Claude's help). Copyright © 2026 Indus / PRISM. Licence: AGPLv3.
