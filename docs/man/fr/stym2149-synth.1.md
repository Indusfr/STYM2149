---
title: STYM2149-SYNTH
section: 1
header: Manuel de STYM2149
footer: STYM2149 @VERSION@
date: @DATE@
---

# NOM

stym2149-synth - STYM2149 Synth, le synthétiseur YM2149 (Atari ST), en application autonome

# SYNOPSIS

**stym2149-synth** [*FICHIER*...]

# DESCRIPTION

STYM2149 Synth est la vue Synth de STYM2149 à elle seule : le YM2149F et le son DMA du STE joués depuis le MIDI ou
depuis son clavier à l'écran, avec les sons de STYM2149, ses 1024 sons d'usine, son arpégiateur, sa modulation et
ses effets, sans séquenceur, tracker ni lecteur. C'est un plugin pour DAW (VST3, VST2, CLAP, LV2), et cette
application autonome. Ses presets et projets sont ceux de STYM2149.

Les fichiers donnés sur la ligne de commande s'ouvrent dans la fenêtre comme s'ils y étaient déposés.

# FICHIERS

*~/.config/STYM2149 Synth.settings*
:   Les réglages de l'application : ses périphériques audio et MIDI, sa fenêtre.

*~/.config/STYM2149 Synth/Preferences.settings*
:   Les préférences d'Options > Settings.

*/usr/share/STYM2149 Synth/Languages*, *~/.local/share/STYM2149 Synth/Languages*
:   Les langues de l'interface et des bulles d'aide (**.po**).

# VOIR AUSSI

**stym2149**(1), **stym2149-player**(1). Le manuel de STYM2149 (MANUAL.fr.pdf, section 1.5), installé avec la
documentation.

# AUTEUR

Pascal 'Indus' Nowak (avec l'aide de Claude). Copyright © 2026 Indus / PRISM. Licence : AGPLv3.
