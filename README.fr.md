# STYM2149

*[English version](README.md)*

Instrument logiciel (VST3, VST2, CLAP, LV2 et Standalone ; AU et AAX à venir) qui émule la puce sonore YM2149F de l'Atari ST, avec une interface GEM de l'Atari.

Programming: Pascal 'Indus' Nowak (with Claude's help) — Copyright © 2026 Indus / PRISM. Licence : AGPLv3.

- Jusqu'à 64 pistes : une puce à 3 voix, deux puces (2 × 3 voix), 16, 32, 48 ou 64 pistes ; horloges de l'Atari ST, du ZX Spectrum et de l'Amstrad CPC ; chaînes de sortie Raw, ST et STE.
- Effets de timer de l'Atari ST (SID, Sync Buzzer, FM, Digidrums), buzzer accordé, son DMA du STE, ADSR, vibrato, un LFO par piste, arpèges synchronisés au tempo, glissés, un écho des notes dans tous les modes et un delay en 16 et 32 voies.
- Séquenceur pas à pas de 64 pistes avec Song, mixeur, 127 instruments et séquences d'instrument, MIDI learn.
- 1102 paramètres d'hôte, à identifiants stables ; motifs, morceaux et réglages enregistrés avec le projet.
- Fichiers : lecteur YM, SNDH, SC68, PT3 et VGM, import et export MIDI, export WAV et stems, export VBL, YM3, YM6, SNDH et SC68 pour un vrai ST ou STE, import XM, MOD, S3M et OKT, import Arkos Tracker 2 et 3 (son lecteur porté, MIT), import YM, SNDH, SC68, PT3 et VGM en motifs éditables.
- Aucun accès réseau, aucune télémétrie : STYM2149 ne se connecte jamais à rien.
- **STYM2149 Synth** : la vue Synth seule, en plugin d'instrument et en application autonome, sans séquenceur, Song, Tracker, Mixer ni Player ([manuel, 1.5](docs/MANUAL.fr.md#15-stym2149-synth)).

Le [manuel d'utilisation](docs/MANUAL.fr.md) explique l'installation et chaque fenêtre.

## Installer

La version 0.9.0 est la première version publique, pour Windows (x64, et x86 pour les hôtes 32 bits) et Linux (x64). macOS et l'AAX arrivent avec la 1.0.0.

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

## Construire

Prérequis : CMake 3.22 ou ultérieur, un compilateur C++20 (GCC 11 ou ultérieur, Clang 16, MSVC 2022 ou Xcode 15), Git. Ninja pour le preset `linux`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSTYM_BUILD_PLUGIN=ON
cmake --build build --parallel --target STYM2149_All STYM2149_CLAP
```

Avec les presets : `cmake --preset linux` (Ninja, Release, dossier `build-linux`), `cmake --preset windows` (Visual Studio 2022 x64, dossier `build-windows`) ou `cmake --preset windows-x86` (Visual Studio 2022 Win32, dossier `build-windows-x86`), puis `cmake --build --preset` avec le même nom ; ajoutez `-DSTYM_BUILD_PLUGIN=ON` à la configuration pour construire les programmes. Sans cette option, seules les bibliothèques du cœur sont construites.

### Plugin et programmes

CMake télécharge JUCE 8.0.15 et clap-juce-extensions à des commits vérifiés. Formats : VST3, VST2, LV2, CLAP et Standalone sous Linux ; VST3, VST2, CLAP et Standalone sous Windows x64 et x86 (`-A Win32` ; l'AAX est compilé en x64 mais pas encore livré) ; AU, VST3, VST2, CLAP et Standalone sous macOS. Le format VST2 est construit sans le SDK VST2 de Steinberg, avec les en-têtes de `third_party/vst2-juce`, vérifiés contre le SDK « clean room » de Xaymar (`third_party/vst2sdk`, BSD-3-Clause). Fichiers produits dans `build-plugin/src/plugin/STYM2149_artefacts/Release/`. Sous Linux, JUCE demande les paquets de développement d'ALSA, JACK, FreeType, Fontconfig et X11.

Paquets : `packaging/linux/make_tarball.sh` construit l'archive Linux ; `packaging/windows/STYM2149.iss` est le script Inno Setup 6 de l'installateur Windows.

### Ressources et routine de replay

- `assets` : les icônes (PNG), les polices GEM (BDF) et les données (sons d'usine, démo de la boîte Information) de l'interface en fichiers à part entière, lus par les programmes dans leur dossier Assets au démarrage (`assets/README.md`).
- `tools/replay` : réassemble la routine de replay 68000 STYMREPL (`src/ymio/replay/STYMREPL.S`) après une modification : `cmake -P tools/replay/build.cmake` (demande l'assembleur GNU 68000, paquet `binutils-m68k-linux-gnu`).

## Documentation

- [Manuel d'utilisation](docs/MANUAL.fr.md) ([English](docs/MANUAL.md))
- [Guide d'architecture](docs/ARCHITECTURE.md)
- [Journal des modifications](CHANGELOG.md)

## Licence

GNU Affero General Public License v3 (voir [LICENSE](LICENSE)). L'émulation s'appuie sur AtariAudio de Leonard/Oxygene (Arnaud Carré) et sur ym2149-rs de slippyex, tous deux sous licence MIT ; les fichiers SNDH sont joués par la machine Atari d'AtariAudio avec l'émulateur 68000 Musashi de Karl Stenerud (MIT), les fichiers SC68 avec les replays de sc68 de Benjamin Gerard (GPL v3) ; la décompression LHA est portée de pylzh de Hirofumi Ukawa (Apache-2.0) ; les polices GEM et les icônes du bureau viennent d'EmuTOS (GPL) ; le plugin utilise JUCE 8 sous AGPLv3. Chaque composant et sa licence : [THIRD_PARTY.md](THIRD_PARTY.md) ; textes des licences dans [third_party/licenses](third_party/licenses).
