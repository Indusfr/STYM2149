# Feuille de route

Programmation : Pascal 'Indus' Nowak (avec l'aide de Claude) — Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).

Ce qui est prévu après la version actuelle. Ce sont des intentions, pas des promesses : l'ordre et le contenu peuvent
changer, et rien ici n'a de date. Ce qui est fait passe dans le [journal des modifications](CHANGELOG.md).
[English version](ROADMAP.md).

## 0.9.0 — en cours de finition

La première version publique, pour Windows, Linux et macOS. Ses fonctions sont gelées ; restent les tests, les
corrections et la publication. Une exception au gel : un fichier MIDI lâché sur le Tracker ou le Piano Roll n'importe
que ses notes, dans le pattern et la piste visés (fait).

## 1.0.0

**Hôtes et formats**
- AAX, pour Pro Tools.
- Le support NKS (Native Instruments Komplete Kontrol et Maschine : presets parcourus et paramètres associés), après
  l'accord de Native Instruments ; le pack de presets NKS serait livré hors de ce dépôt si l'accord le permet.
- Le PSG General Instrument AY-3-8910 émulé à côté du YM2149 (sa courbe de volume et son enveloppe à 16 pas), dans
  STYM2149, le Player et le Synth, applications et plugins : choisi par projet, et par PSG en Multi-PSG ; pour les
  fichiers `.AY` et VGM et les rips ZX Spectrum, Amstrad CPC et MSX, avec les horloges ZX et CPC déjà présentes.
- Furnace Tracker : import de ses morceaux AY/YM, export en `.fur`.
- Fichiers VGM : import et export.
- Fichiers `.AY` (ZX Spectrum, Amstrad CPC, MSX) : import.
- Musiques rippées : les formats des routines de replay Atari (Jochen Hippel, Mad Max et d'autres), et un binaire brut
  avec ses adresses d'init et de play.

**Jouer et travailler**
- Jouer en direct sur un vrai ST ou STE, ou sur Hatari : STYM2149 envoie les registres par MIDI à un petit programme
  sur l'Atari ; on compose dans STYM2149 en entendant la vraie puce.
- Le MIDI dans le Player, application et vue : piloter un ou plusieurs Players ou Atari ST en Multi-PSG.
- Une couche de commandes unique, partagée par tout ce qui pilote STYM2149 de l'extérieur : les scripts Lua, les
  contrôleurs, le serveur MCP et le serveur local du Stream Deck (chaque commande une étape d'annulation, les mêmes
  noms partout) ; elle vient d'abord, avant Lua et le MCP.
- Un serveur MCP, désactivé par défaut et local seulement, pour qu'un assistant IA lise et modifie un projet (chaque
  action une étape d'annulation).
- Scripts Lua dans toute l'application : scripts génératifs (motifs, arpèges, figures euclidiennes), traitements par
  lots, outils maison à partager.
- Rendu sur plusieurs cœurs en 48 et 64 canaux, si les mesures montrent qu'un cœur ne suffit pas.
- Un fichier SNDH, SC68, YM, MOD, XM, S3M ou OKT (et les autres formats importés) lâché sur le Tracker ou le Piano
  Roll n'importe que ses notes, dans le pattern et la piste visés, comme le fait déjà un fichier MIDI : le même geste,
  par les importeurs existants.

**Le Player**
- Les fichiers VGM, `.AY` et les musiques rippées joués dans le Player, comme il joue aujourd'hui les SNDH, SC68 et YM.
- Tous les SC68 joués dans le Player et importés dans STYM2149, ceux de l'Amiga compris, comme sur un STE (ou sur un
  ST, convertis pour le YM) : la routine Amiga tourne dans l'émulateur 68000, et ce qu'elle envoie à Paula et aux
  timers CIA est joué par le son DMA du STE, comme le fait l'import MOD, ou en digis sur le YM pour un ST.
- Les modules MOD, XM, S3M et OKT joués dans le Player et importés dans STYM2149 comme sur un STE (son DMA, les voix
  au-delà de 4 mixées par le 68000) ou sur un ST (mixés pour le YM), avec tous les effets de chaque format joués avec
  la même fidélité.
- Jouer sur un vrai ST ou STE, ou sur Hatari, depuis le Player : les registres partent par MIDI vers le même petit
  programme sur l'Atari.
- L'AY-3-8910 dans le Player aussi (voir Hôtes et formats) : la puce de chaque fichier au choix, ou prise dans le
  fichier.
- Un History daté : le jour et l'heure de début de chaque titre, sa durée réellement écoutée, une marque quand il est
  passé avant sa fin, un séparateur par jour ; gardé dans un fichier à part (environ 1 000 écoutes, ou un nombre de
  jours au choix), exporté en texte ou en `.m3u`, et Clear history après confirmation.

**La bibliothèque d'interface GEM**
- gemui dans un dépôt à part, sous licence MPL 2.0, en bibliothèque partagée (`.dll`, `.so`, `.dylib`) ou statique ;
  STYM2149, son Player et son Synth, applications et plugins, la chargent comme une seule bibliothèque partagée
  installée une fois. Les polices d'EmuTOS restent sous GPL, dans un paquet à part.

**Prise en main et installation**
- Projets modèles et tutoriels dans le menu d'aide (lead SID, Sync Buzzer, Digidrums, polymétrie et d'autres).
- Plusieurs sorties audio dans le Studio et le Player autonomes : chaque PSG ou chaque piste sur ses propres
  sorties, surtout pour les modes YM étendus et le Multi-PSG.
- Une vérification des nouvelles versions, désactivée par défaut (releases GitHub seulement), dans STYM2149, son
  Player et son Synth.
- Linux : AppImage ou Flatpak.

**Contrôleurs**
- Un plugin STYM2149 pour l'application Stream Deck d'Elgato (tous les modèles, de l'Original au Neo, et Stream
  Deck Mobile) : ses touches dessinées par STYM2149 dans le style GEM avec l'état (Play vert pendant la lecture, Rec
  rouge, les noms et couleurs des patterns, la page des potentiomètres), ses actions les commandes de la MIDI map,
  les molettes et la bande tactile du Stream Deck + pour le tempo et les volumes ; il parle à STYM2149 sur cet
  ordinateur seulement (localhost). Windows et macOS, là où tourne l'application d'Elgato. D'ici là, ses plugins
  MIDI et la MIDI map font les touches, sans leur état.

## 1.1.0

- Export en fichiers `.AY` (ZX Spectrum, Amstrad CPC, MSX).
- Dans le Player, après la minuterie Sleep, une action au choix : arrêter, quitter le Player, mettre l'ordinateur en
  veille ou l'éteindre, avec une alerte de 30 secondes pour annuler (Player autonome seulement).
- Plugins VST2, VST3 et CLAP hébergés dans l'application autonome, en 16 à 64 canaux : effets sur chaque piste et sur
  le Master, pistes d'instrument.
- Un composant foobar2000 qui lit tous les fichiers de chaque format, pas seulement ceux que STYM2149 lit aujourd'hui :
  SNDH, SC68 (Atari et Amiga), YM, MOD, XM, S3M, OKT, PT3, VGM, .AY, les trackers Atari, .SYR et .stym. Il s'appuie sur
  une petite bibliothèque de lecture à API C, partagée avec le Player et utilisable par d'autres lecteurs. Le SDK
  foobar2000 est sous licence BSD 3 clauses ; la combinaison avec foobar2000 demande une exception de licence.

## En parallèle

- Un player natif pour Atari ST, STE, TT, Falcon et CT60, un projet à part qui avance à côté des versions
  ci-dessus. Il joue aussi les SC68, ceux de l'Amiga compris, comme STYM2149 les joue à partir de la 1.0.

## Plus tard

- Des pilotes natifs pour les Native Instruments Maschine et Komplete Kontrol (écrans, voyants), et les écrans des
  Ableton Push 2 et Push 3.
