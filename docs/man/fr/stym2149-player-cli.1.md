---
title: STYM2149-PLAYER-CLI
section: 1
header: Manuel de STYM2149
footer: STYM2149 @VERSION@
date: @DATE@
---

# NOM

stym2149-player-cli - jouer, lister ou exporter de la musique Atari ST sans la fenêtre du STYM2149 Player

# SYNOPSIS

**stym2149-player-cli** **\-\-play** *FICHIER*... [*options*]

**stym2149-player-cli** **\-\-export** *SORTIE* *FICHIER*... [*options*]

**stym2149-player-cli** **\-\-list** *FICHIER*...

**stym2149-player-cli** **\-\-playlist-out** *SORTIE.m3u* *FICHIER*... [*options*]

**"STYM2149 Player"** **\-\-play** | **\-\-export** *SORTIE* | **\-\-list** *FICHIER*... [*options*]  (Linux, macOS)

# DESCRIPTION

**stym2149-player-cli** est le STYM2149 Player dans un terminal. Il joue la musique sur la sortie audio, l'écrit dans
des fichiers audio, ou dit ce que contiennent les fichiers. Chaque fichier est rendu comme le rend l'enregistrement
(Record) du Player : le YM2149 et le son DMA des Atari ST et STE, émulés.

Sous Linux et macOS, l'application STYM2149 Player lancée avec les mêmes options fait de même sans ouvrir sa fenêtre.
Des fichiers donnés sans **\-\-play**, **\-\-list** ni **\-\-export** ouvrent la fenêtre avec eux.

*FICHIER* est tout fichier que joue le Player : un dump YM (YM2 à YM6, YMT), un SNDH, un fichier SC68, un morceau
maxYMiser, YM-Tracker, TTrak ou Arkos Tracker, un module XM, MOD, S3M ou OKT, un Replay BIN ou un module .SYR de STYM2149, un projet
STYM2149, ou une liste de lecture (**.m3u**, **.m3u8** : un chemin par ligne, relatif au dossier de la liste, **#** pour les commentaires).

# ACTIONS

**\-\-play**
:   Joue les fichiers sur la sortie audio, l'un après l'autre. Ctrl+C arrête.

**\-\-export** *SORTIE*
:   Rend dans le fichier *SORTIE* (**.wav**, **.flac**, **.mp3** ; **.wav** ajouté sans extension) ou, pour plusieurs
    fichiers, dans le dossier *SORTIE*, chaque fichier nommé comme les nomme Record all du Player.

**\-\-list**
:   Affiche le format, le titre, l'auteur, les sous-morceaux, les durées et la fréquence de replay de chaque fichier.
    Plusieurs titres (une liste de lecture) sont numérotés, puis comptés avec leur durée totale (une passe de chaque
    sous-morceau joué ; la durée d'un projet celle que tient son fichier, sinon mesurée).

**\-\-no-length**
:   Avec **\-\-list**, ne mesure aucun projet : un projet enregistré sans sa durée compte comme de durée inconnue.

**\-\-playlist-out** *SORTIE*
:   Écrit la liste (fichiers et listes donnés, **\-\-shuffle** et **\-\-start** appliqués) dans la liste de lecture
    *SORTIE*, comme l'écrit Save playlist du Player, chaque titre par son chemin complet ; rien n'est joué.

**\-\-help**, **-h**
:   Affiche les options.

**\-\-version**, **-V**
:   Affiche la version.

# OPTIONS

**\-\-subsong** *N*|**all**
:   Le sous-morceau joué : sinon celui du fichier par défaut ; **all** les joue chacun à son tour.

**\-\-loops** *N*
:   Joue chaque fichier *N* fois (1 à 99 ; 1).

**\-\-forever**
:   Rejoue la liste jusqu'à Ctrl+C (**\-\-play** seulement).

**\-\-shuffle**
:   Les titres dans un ordre tiré au sort, chacun une fois par tour ; avec **\-\-forever**, un nouveau tirage à chaque
    tour.

**\-\-start** *N*
:   La liste à partir de son titre *N* (1 pour le premier, listes de lecture ouvertes) ; avec **\-\-shuffle**, ce titre
    d'abord.

**\-\-speed** *P*
:   La vitesse d'un morceau en pour cent, hauteur conservée (25 à 400 ; 100). Un projet joue à son tempo.

**\-\-machine** **st**|**ste**
:   L'Atari émulé : ST par défaut, STE pour un morceau qui joue le son DMA.

**\-\-volume-table** *T*
:   La table de volume d'un module joué sur le ST : **computed**, **wizzcat**, **terence**, **dnt**, **hextracker**.

**\-\-seconds** *S*
:   La durée d'un morceau de durée inconnue, en secondes ou *m*:*ss* (180).

**\-\-fade** *S*
:   Fondu en sortie sur les *S* dernières secondes (0 à 30 ; 0).

**\-\-rate** *HZ*
:   La fréquence de sortie : celle du périphérique audio pour jouer, 48000 pour exporter.

**\-\-format** **wav**|**flac**|**mp3**
:   Le format des fichiers écrits dans un dossier (**wav**).

**\-\-quiet**, **-q**
:   N'affiche que les erreurs.

# CODE DE RETOUR

**0**
:   Chaque fichier a été joué, listé ou exporté.

**1**
:   Un fichier n'a pas pu être lu, joué ou écrit.

**2**
:   Les options ont été refusées (l'usage est affiché).

**130**
:   Ctrl+C l'a arrêté.

# FICHIERS

*~/.config/STYM2149 Player.settings* (Linux), *~/Library/Application Support/STYM2149 Player.settings* (macOS),
*%APPDATA%\\STYM2149 Player\\STYM2149 Player.settings* (Windows)
:   Les réglages du STYM2149 Player : **\-\-play** utilise la sortie audio choisie dans Options > Audio settings, sinon
    celle du système.

*~/.config/STYM2149 Player/Preferences.settings* (Linux)
:   Les préférences du Player : le mixage YM de ses Settings (mesuré ou modèle de Hatari).

# EXEMPLES

Jouer deux morceaux et une liste de lecture :

    stym2149-player-cli --play tune.sndh other.ym list.m3u

Chaque sous-morceau d'un SNDH, deux fois chacun, sur un STE :

    stym2149-player-cli --play --subsong all --loops 2 --machine ste tune.sndh

Rendre un morceau en FLAC, avec un fondu sur ses 5 dernières secondes :

    stym2149-player-cli --export tune.flac --fade 5 tune.sndh

Rendre plusieurs fichiers dans un dossier, en MP3 :

    stym2149-player-cli --export musique --format mp3 *.sndh

# VOIR AUSSI

**stym2149-player**(1), **stym2149**(1), **stym2149-synth**(1). Le manuel de STYM2149 (MANUAL.fr.pdf, section 1.4),
installé avec la documentation.

# AUTEUR

Pascal 'Indus' Nowak (avec l'aide de Claude). Copyright © 2026 Indus / PRISM. Licence : AGPLv3.
