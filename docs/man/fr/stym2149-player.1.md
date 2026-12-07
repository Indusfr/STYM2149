---
title: STYM2149-PLAYER
section: 1
header: Manuel de STYM2149
footer: STYM2149 @VERSION@
date: @DATE@
---

# NOM

stym2149-player - le STYM2149 Player, lecteur de musique Atari ST

# SYNOPSIS

**stym2149-player** [*FICHIER*...]

**stym2149-player** **\-\-play** | **\-\-export** *SORTIE* | **\-\-list** *FICHIER*... [*options*]

# DESCRIPTION

Le STYM2149 Player joue la musique des Atari ST et STE dans une fenêtre dessinée comme le bureau GEM de l'Atari :
dumps YM, fichiers SNDH et SC68, morceaux maxYMiser, YM-Tracker, TTrak et Arkos Tracker, modules XM, MOD, S3M et
OKT, projets STYM2149 et listes de lecture (**.m3u**, **.m3u8**), sur un YM2149 émulé et le son DMA du STE. Il
enregistre ce qu'il joue en fichiers WAV, FLAC ou MP3.

Les fichiers donnés sur la ligne de commande s'ouvrent dans sa fenêtre, comme s'ils y étaient déposés. Un second
lancement avec des fichiers les donne au Player déjà ouvert, qui passe au premier plan. Les options commençant par
**-** et les fichiers absents sont ignorés.

Sous Linux et macOS, **\-\-play**, **\-\-list**, **\-\-export**, **\-\-help** ou **\-\-version** jouent, listent ou
exportent les fichiers dans le terminal sans ouvrir la fenêtre : voir **stym2149-player-cli**(1) pour ces options.

# FICHIERS

*~/.config/STYM2149 Player.settings*
:   Les réglages de la fenêtre : sa place, sa sortie audio (Options > Audio settings), les derniers fichiers.

*~/.config/STYM2149 Player/Preferences.settings*
:   Les préférences d'Options > Settings.

*/usr/share/STYM2149 Player/Languages*, *~/.local/share/STYM2149 Player/Languages*
:   Les langues de l'interface et des bulles d'aide (**.po**).

# VOIR AUSSI

**stym2149-player-cli**(1), **stym2149**(1), **stym2149-synth**(1). Le manuel de STYM2149 (MANUAL.fr.pdf, sections
1.4 et 4.5), installé avec la documentation.

# AUTEUR

Pascal 'Indus' Nowak (avec l'aide de Claude). Copyright © 2026 Indus / PRISM. Licence : AGPLv3.
