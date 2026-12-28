# STYM2149

*[English version](README.md)*

Instrument logiciel et station musicale qui émule la puce sonore YM2149F de l'Atari ST (et du STE), avec une interface GEM de l'Atari : un plugin (VST3, VST2, CLAP, LV2) et une application autonome. Trois programmes viennent des mêmes sources :

- **STYM2149** : l'instrument complet, avec ses vues Synth, Studio et Player.
- **STYM2149 Player** : la vue Player seule, un lecteur de musique Atari ST (SNDH, SC68, YM, trackers, modules) avec liste de lecture, et sa ligne de commande `stym2149-player-cli` ([manuel, 1.4](docs/MANUAL.fr.md#14-stym2149-player)).
- **STYM2149 Synth** : la vue Synth seule, en plugin d'instrument et en application autonome, sans séquenceur, Song, Tracker, Mixer ni Player ([manuel, 1.5](docs/MANUAL.fr.md#15-stym2149-synth)).

Programming: Pascal 'Indus' Nowak (with Claude's help) — Copyright © 2026 Indus / PRISM. Licence : AGPLv3.

- **Modes de voix** : Authentic 3ch (un YM, sa piste Digidrum et, sur un STE, sa piste DMA : ce que joue un vrai Atari), Multi-PSG 2 à 16 (plusieurs Atari, chacun un ST ou un STE avec ses propres réglages), 16, 32, 48 ou 64 pistes polyphoniques ; horloges de l'Atari ST, du STE, du ZX Spectrum et de l'Amstrad CPC ; chaînes de sortie Raw, ST et STE, graves et aigus du STE.
- **Sons** : effets de timer de l'Atari ST (SID, Sync Buzzer avec YM Pad, FM, Digidrums), buzzer accordé, son DMA du STE et Sample Mix (huit pistes de samples mixées par le 68000), FM Voice, ADSR, tables de hauteur et de Modulation, deux LFO par son, arpégiateur, glissés avec courbes, retrigger, écho des notes et delay ; 1024 sons d'usine.
- **Studio** : séquenceur pas à pas avec Piano Roll, Tracker, Sequencer (le Song sur une ligne de temps), vue Session avec contrôleurs à grille (Launchpad, Push, APC, Fire…), Song avec marqueurs et boucles, polymétrie, Euclid, automation ; 4096 instruments, Patches, Drum Kit, éditeurs de samples Digidrums et DMA avec la mémoire de l'Atari ; Mixer, Track FX et Master FX avec mastering.
- **MIDI** : routage par piste, MPE, courbes de vélocité et d'aftertouch, MIDI learn, scripts de contrôleurs (Lua) et Mackie Control ; 2285 paramètres d'hôte à identifiants stables ; motifs, morceaux et réglages enregistrés avec le projet.
- **Fichiers** : lecteur de morceaux SNDH, SC68, YM, PT3, VGM, maxYMiser, YM-Tracker, Arkos Tracker et TTrak et de modules XM, MOD, S3M et OKT ; import de fichiers MIDI, de morceaux de trackers et de modules (Quartet aussi), et des morceaux SNDH, SC68 et YM en motifs éditables ; export MIDI, WAV et stems, FLAC et MP3 (Player), VBL, YM3, YM6, SNDH et SC68 pour un vrai ST ou STE, morceaux maxYMiser, YM-Tracker, TTrak et Arkos Tracker, et Replay BIN : la routine de replay 68000 STYMREPL avec les Songs, pour une démo ou un jeu.
- Interface en anglais, français, allemand, espagnol, portugais et italien ; six morceaux de démonstration.
- Aucun accès réseau, aucune télémétrie : STYM2149 ne se connecte jamais à rien.

Le [manuel d'utilisation](docs/MANUAL.fr.md) explique l'installation et chaque fenêtre.

## Installer

La version 0.9.0 est la première version publique, pour Windows (x64, et x86 pour les hôtes 32 bits), Linux (x64) et macOS 11 ou ultérieur (universel : Apple Silicon et Intel). L'AAX arrive avec la 1.0.0. STYM2149, le STYM2149 Player et STYM2149 Synth ont chacun leur installateur et leurs paquets, et s'installent côte à côte.

### Windows 10 ou 11 (x64 ou x86)

Lancez `STYM2149-0.9.0-windows-setup.exe`, sous Windows 64 bits ou 32 bits. Il installe pour tous les utilisateurs et demande des droits d'administrateur :

| Composant | Dossier |
|---|---|
| VST3 | demandé pendant l'installation (propose `C:\Program Files\Common Files\VST3\PRISM`) |
| VST2 | demandé pendant l'installation (propose `C:\Program Files\VstPlugins\PRISM`) |
| CLAP | `C:\Program Files\Common Files\CLAP\STYM2149.clap` |
| VST3, VST2 et CLAP 32 bits, pour les hôtes 32 bits | les mêmes dossiers sous `C:\Program Files (x86)` |
| Application autonome | `C:\Program Files\PRISM\STYM2149` (modifiable pendant l'installation) |

Les dossiers VST3 et CLAP sont les dossiers standards, que les DAW parcourent par défaut ; si STYM2149 n'apparaît pas, relancez la recherche des plugins. Le VST2 n'a pas de dossier standard : ajoutez au besoin celui ci-dessus aux dossiers VST2 de l'hôte. Préférez le VST3 ou le CLAP quand l'hôte les propose ; le VST2 sert aux hôtes qui ne chargent que le VST2.

L'installateur n'est pas signé numériquement. Windows SmartScreen peut afficher « Windows a protégé votre ordinateur » : cliquez sur **Informations complémentaires**, puis sur **Exécuter quand même**. Désinstallez depuis Paramètres > Applications.

### Linux (x86_64)

Paquet RPM (Fedora, RHEL 9 et dérivées) ou DEB (Debian 12, Ubuntu 22.04 ou ultérieures), pour tout le système, dans `/usr/lib/vst3`, `/usr/lib/vst`, `/usr/lib/lv2`, `/usr/lib/clap`, et la commande `stym2149` :

```sh
sudo dnf install ./stym2149-0.9.0-<build>.x86_64.rpm
sudo apt install ./stym2149_0.9.0-<build>_amd64.deb
```

Ou l'archive, pour votre utilisateur seulement, sur toute distribution :

```sh
tar xzf STYM2149-0.9.0-linux-x86_64.tar.gz
cd STYM2149-0.9.0-linux-x86_64
./install.sh               # copie dans ~/.vst3, ~/.vst, ~/.lv2, ~/.clap et ~/.local/bin
./install.sh --uninstall   # les supprime
```

### macOS 11 ou ultérieur (Apple Silicon ou Intel)

`STYM2149-0.9.0-macos.pkg` installe STYM2149 pour tous les utilisateurs : l'application dans `/Applications`, les AU, VST3, VST2 et CLAP dans `/Library/Audio/Plug-Ins`, une case pour chacun. `STYM2149-Suite-0.9.0-macos.pkg` installe ensemble STYM2149, STYM2149 Synth et le STYM2149 Player. Les installeurs ne sont pas signés avec un Developer ID : la première fois, macOS refuse d'en ouvrir un ; ouvrez **Réglages Système > Confidentialité et sécurité** et cliquez sur **Ouvrir quand même**. Tout est universel (arm64 et x86_64), construit et vérifié sur les Mac de GitHub (auval, pluginval au niveau 10, clap-validator).

Sans l'installeur, `STYM2149-macOS-universal.zip` contient les bundles : copiez chacun dans son dossier.

| Bundle | Dossier |
|---|---|
| `STYM2149.component` (AU) | `~/Library/Audio/Plug-Ins/Components` |
| `STYM2149.vst3` | `~/Library/Audio/Plug-Ins/VST3` |
| `STYM2149.vst` (VST2) | `~/Library/Audio/Plug-Ins/VST` |
| `STYM2149.clap` | `~/Library/Audio/Plug-Ins/CLAP` |
| `STYM2149.app` (application autonome) | `/Applications` |

Les bundles sont signés ad hoc mais pas notarisés. Avant le premier lancement, retirez la quarantaine que le téléchargement leur a mise, sinon macOS les dit endommagés :

```sh
xattr -dr com.apple.quarantine ~/Downloads/STYM2149-macOS
```

Faites ensuite relire ses plugins à votre hôte. Le zip contient aussi un bundle AAX, non signé pour Pro Tools, qui ne le charge pas.

### STYM2149 Player et STYM2149 Synth

De la même façon : `STYM2149-Player-0.9.0-windows-x64-setup.exe` (ou le `.zip` portable) et `STYM2149-Synth-0.9.0-windows-x64-setup.exe` sous Windows ; les paquets `stym2149-player` et `stym2149-synth` (`.deb`, `.rpm`) ou leurs archives sous Linux ; `STYM2149-Player-0.9.0-macos.pkg` et `STYM2149-Synth-0.9.0-macos.pkg` (ou leurs zips) sous macOS. Détails dans le manuel, sections [1.4](docs/MANUAL.fr.md#14-stym2149-player) et [1.5](docs/MANUAL.fr.md#15-stym2149-synth).

## Construire

Prérequis : CMake 3.22 ou ultérieur, un compilateur C++20 (GCC 11 ou ultérieur, Clang 16, MSVC 2022 ou Xcode 15), Git. Ninja pour le preset `linux`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSTYM_BUILD_PLUGIN=ON
cmake --build build --parallel --target STYM2149_All STYM2149_CLAP STYM2149Player_All STYM2149PlayerCli STYM2149Synth_All STYM2149Synth_CLAP
```

Avec les presets : `cmake --preset linux` (Ninja, Release, dossier `build-linux`), `cmake --preset windows` (Visual Studio 2022 x64, dossier `build-windows`) ou `cmake --preset windows-x86` (Visual Studio 2022 Win32, dossier `build-windows-x86`), puis `cmake --build --preset` avec le même nom ; ajoutez `-DSTYM_BUILD_PLUGIN=ON` à la configuration pour construire les programmes. Sans cette option, seules les bibliothèques du cœur sont construites.

### Plugin et programmes

CMake télécharge JUCE 8.0.15 et clap-juce-extensions à des commits vérifiés. Cibles : `STYM2149` et `STYM2149Synth` (plugins et applications autonomes), `STYM2149Player` et `STYM2149PlayerCli` (applications). Formats : VST3, VST2, LV2, CLAP et Standalone sous Linux ; VST3, VST2, CLAP et Standalone sous Windows x64 et x86 (`-A Win32` ; l'AAX est compilé en x64 mais pas encore livré) ; AU, VST3, VST2, CLAP et Standalone sous macOS. Le format VST2 est construit sans le SDK VST2 de Steinberg, avec les en-têtes de `third_party/vst2-juce`, vérifiés contre le SDK « clean room » de Xaymar (`third_party/vst2sdk`, BSD-3-Clause). Fichiers produits dans `build/src/plugin/STYM2149_artefacts/Release/` (et `STYM2149Player_artefacts`, `STYM2149Synth_artefacts`). Sous Linux, JUCE demande les paquets de développement d'ALSA, JACK, FreeType, Fontconfig et X11.

Paquets : `packaging/linux/make_tarball.sh`, `make_player_tarball.sh` et `make_synth_tarball.sh` construisent les archives Linux, `packaging/linux/make_packages.py` les paquets RPM et DEB des trois programmes (le RPM demande rpmbuild) ; `packaging/windows/STYM2149.iss`, `STYM2149Player.iss` et `STYM2149Synth.iss` sont les scripts Inno Setup 6 des installateurs Windows.

### Ressources et routine de replay

- `assets` : les icônes (PNG), les polices GEM (BDF) et les données (sons d'usine, démo de la boîte Information) de l'interface en fichiers à part entière, lus par les programmes dans leur dossier Assets au démarrage (`assets/README.md`).
- `tools/replay` : réassemble la routine de replay 68000 STYMREPL (`src/ymio/replay/STYMREPL.S`) après une modification : `cmake -P tools/replay/build.cmake` (demande l'assembleur GNU 68000, paquet `binutils-m68k-linux-gnu`).

## Documentation

- [Manuel d'utilisation](docs/MANUAL.fr.md) ([English](docs/MANUAL.md))
- [Guide d'architecture](docs/ARCHITECTURE.md) (en anglais), [format de fichier](docs/FILE_FORMAT.md) (en anglais), [contrôleurs MIDI](docs/CONTROLLERS.fr.md)
- Manuels PDF : [français](docs/MANUAL.fr.pdf), [English](docs/MANUAL.pdf) ; pages man dans `docs/man`
- [Comparatif avec ymVST, YM520, Plogue chipsounds et AYUNA](docs/comparison/comparison.fr.md), état au 8 décembre 2026 ([PDF](docs/comparison/comparison.fr.pdf) ; [English](docs/comparison/comparison.md))
- [Feuille de route](ROADMAP.fr.md) ([English](ROADMAP.md)), [journal des modifications](CHANGELOG.md)

## Pas de garantie

STYM2149 est un logiciel libre et gratuit, fourni tel quel, sans aucune garantie (articles 15 et 16 de la GNU
AGPLv3) : aucune fonction n'est garantie, contrôleurs MIDI compris. La plupart des fichiers de contrôleurs ont été
écrits d'après les guides de leurs constructeurs ; l'état de chacun est dans le
[manuel des contrôleurs MIDI](docs/CONTROLLERS.fr.md), 4.1. Les noms de produits sont des marques de leurs
propriétaires ; STYM2149 n'a aucun lien avec eux.

## Licence

GNU Affero General Public License v3 (voir [LICENSE](LICENSE)). L'émulation s'appuie sur AtariAudio de Leonard/Oxygene (Arnaud Carré) et sur ym2149-rs de slippyex, tous deux sous licence MIT ; les fichiers SNDH sont joués par la machine Atari d'AtariAudio avec l'émulateur 68000 Musashi de Karl Stenerud (MIT), les fichiers SC68 avec les replays de sc68 de Benjamin Gerard (GPL v3) ; la décompression LHA est portée de pylzh de Hirofumi Ukawa (Apache-2.0) ; les polices GEM et les icônes du bureau viennent d'EmuTOS (GPL) ; le plugin utilise JUCE 8 sous AGPLv3. Chaque composant et sa licence : [THIRD_PARTY.md](THIRD_PARTY.md) ; textes des licences dans [third_party/licenses](third_party/licenses).
