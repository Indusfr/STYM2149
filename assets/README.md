# assets — fonts, icons and data of the interface

Programming: Pascal 'Indus' Nowak (with Claude's help) — Copyright © 2026 Indus / PRISM.

The pictures, the bitmap fonts and the data that STYM2149, STYM2149 Player and STYM2149 Synth draw and play with, as
files of their own: PNG pictures and BDF fonts that any image editor or font tool opens, and text files. The programs
do not carry them in their binaries: they read them from their **Assets** folder when they start (see
[The Assets folder](#the-assets-folder)).

## Fonts (`fonts/`)

| File | Font | Characters | Licence |
|---|---|---|---|
| `gem-8x16.bdf` | GEM 8×16 system font of the Atari ST (EmuTOS `bios/fnt_st_8x16.c`) | 152 | GPL-2.0-or-later (EmuTOS) |
| `gem-8x8.bdf` | GEM 8×8 system font (EmuTOS `bios/fnt_st_8x8.c`) | 152 | GPL-2.0-or-later (EmuTOS) |
| `gem-6x6.bdf` | GEM 6×6 system font, the SMALL font of the AES (EmuTOS `bios/fnt_st_6x6.c`) | 152 | GPL-2.0-or-later (EmuTOS) |

Fixed pitch; each glyph fills its cell. The 152 characters, by Unicode code point: printable ASCII (U+0020 to U+007E);
the GEM glyphs in the private use area, U+E001 to U+E008 (up, down, right and left arrows, close box, size box,
full box, check mark: characters 0x01 to 0x08 of the Atari ST encoding); then ♪ and •, the engravings ù ² Ö Ä Ü ß ´
of the AZERTY and QWERTZ keyboards, and the accented letters and signs of the Atari ST encoding used by the translated
texts; last, ∞ (0xDF, the Player's Per title). Glyphs from EmuTOS, commit `02c2db75fc875265c1449efea014450466cf20b7` (© The EmuTOS development team,
<https://emutos.sourceforge.io>).

The interface writes its text with the 8×16 font from 8 to 16 px: `src/gemui/src/FontData.cpp` rasterises it at each
size when the program starts, its
pixels as squares, the origin at 0, ¼, ½ and ¾ of a pixel, as the browser drew the prototype's font
(`tools/gemfont/README.md`). The 8×8 and 6×6 fonts are drawn as they are, for the small texts.

## Icons (`icons/`)

Black (`#000000`), white (`#FFFFFF`) and transparent pixels only, drawn one to one (the editor enlarges them pixel
by pixel).

| Folder | Pictures | Size | Origin, licence |
|---|---|---|---|
| `envelope/` | the 16 envelope shapes of register R13, `shape-0` to `shape-f` | 36 × 16 | prototype's SVGs rasterised without antialiasing; AGPLv3 |
| `sequencer/` | tools (move, draw, erase, split, join, select) and clipboard (copy, cut, paste) | 15 × 15 | idem |
| `transport/` | play, stop, rec, loop, metronome, start, previous, next: `-20` (Piano Roll, Sequencer) and `-11` (Song) | 20 × 20, 11 × 11 | idem |
| `note-values/` | note lengths of the Note menu: step, 1/1 to 1/64, dotted, triplets | 36 × 16 | idem |
| `cursors/` | mouse pointers: pencil, scissors, GEM bee; black the ink, white the outline; hot spots in `hotspots.txt` | 18, 22, 24 | idem |
| `alerts/` | images of the alert boxes: note (!), question (?), stop | 32 × 32 | drawn by Indus after the Atari TOS; AGPLv3 |
| `desktop/` | floppy disk and trash of the desktop: black the picture, white its mask | 32 × 32 | EmuTOS `desk/icon.rsc` (icons by Christian Quante), GPL |
| `desktop/` | project, tune and playlist of the desktop (`project`, `tune`, `playlist`): black the picture, white its mask | 32 × 32 | STYM2149's own; AGPLv3 |
| `menu/` | the Atari logo of the menu bar: `fuji.png` at 100 %, `fuji.svg` its outline, filled at other scales | 17 × 14 | outline of the Simple Icons Atari logo (CC0 1.0), fitted; the logo is a trademark of Atari |

### The keyboards (`icons/keyboard/`)

The keys of the piano keyboard and of the Computer Keyboard and the frames of the pitch bend and modulation wheels,
in the ST look (the names without a prefix) and in the Color look (`color-`), drawn one to one, opaque, in any colour.
Each key is the largest one drawn: a narrower or shorter key takes the picture from its top left corner and
keeps its right and bottom edges (`gemui::drawAnchored`), so the hatching and the halftone start at the key's corner
as before. The note names and the engravings are drawn over them by the program.

| Files | Pictures | Size |
|---|---|---|
| `piano-white`, `-held`, `-off`; `piano-black`, `-held`, `-off` | white and black keys of the ST look: up, held (halftone), out of the chip's range (hatched) | 45 × 110, 28 × 64 |
| `color-piano-white-0` to `-2`, `-off`; `color-piano-black-0` to `-2`, `-off` | the Color look's keys at each depth of their press (0 up, 2 down), and out of the range | 45 × 110, 28 × 64 |
| `wheel-bend`, `wheel-mod`, `color-wheel-bend`, `color-wheel-mod` | the wheels' frames one under the other: the pitch bend's 129 (frame 64 at rest, one per 128 of the bend), the modulation's 128 (its value) | 28 × 96 a frame |
| `key-dead`, `key-note`, `-held`, `-off`, `key-sharp`, `-held`, `-off`, `key-octave`, `key-shortcut`, `key-octave-digit`, `-current` | the Computer Keyboard's keys by role: none, note, sharp, octave (Z, X), shortcut, keypad digit (the current octave) | 114 × 82, 39 × 39, 265 × 39, 82 × 39 |
| the same with `color-` | the Color look's keycaps in the hole of the case (2 px around the key) | 4 px more each way |

Drawn from the program's own drawing of the keys; AGPLv3.

The application icons are those of `packaging/icon/` (`STYM2149-32.png`, `STYM2149Synth-32.png`,
`STYM2149Player-32.png`), copied to `icons/app/` of the Assets folder.

## Data

| Folder | Files | Read by |
|---|---|---|
| `factory/` | `factory-sounds.jsonl`: the 1024 factory sounds, one JSON object a line, written by `tools/factory/make_factory.py` | `plugincore::factoryPatches` (`FactoryBank.cpp`) |
| `infodemo/` | the demo of the Information box: `crate.png`, `prism.png`, `stym.png` and `font.png`, indexed PNG files (palette index 16 transparent), and `demo.txt`, its ST/STE palettes and sine table; written by `tools/demo/make_demo_data.py` from ST BLIX. **Compiled into the programs**, not in the Assets folder (Indus, 20/11/2026: `stym_embed_files` of `cmake/AssetsFolder.cmake`) | `pluginui::demo::data()` (`DemoData.cpp`) |

## The Assets folder

CMake assembles the folder in the build directory, `<build>/Assets` (`cmake/AssetsFolder.cmake`):

| In Assets | From |
|---|---|
| `fonts/`, `icons/`, `factory/` | this folder, as it is (not this README nor `infodemo/`, compiled in) |
| `icons/app/` | `packaging/icon/*-32.png` |
| `demos/` | the demo songs, `src/plugincore/demos` |
| `sc68/` | the replays of sc68, `third_party/sc68/Replay` |
| `stymrepl/` | the STYMREPL binaries, `src/ymio/replay` |
| `controllers/<id>/` | the factory controllers, `src/plugincore/controllers` |

The plugin targets copy it beside their artefacts (`<base>_artefacts/<config>/Assets`), and on macOS into each bundle
(`Contents/Resources/Assets`). The installers, archives and packages install it next to `Languages`:

| System | Assets folder |
|---|---|
| Windows | the data folder chosen in the installer (`C:\ProgramData\STYM2149\Assets` by default; `STYM2149 Synth`, `STYM2149 Player` for the others), or `Assets` next to the program (the Player's .zip) |
| macOS | `/Library/Application Support/<program>/Assets`, else the bundle's `Contents/Resources/Assets` |
| Linux | `~/.local/share/<program>/Assets` (`install.sh`), `/usr/share/<program>/Assets` (.deb, .rpm), or `Assets` next to the program (extracted archive) |

The program takes the first of these places that holds `fonts/gem-8x16.bdf` (`src/plugin/DataFolders.cpp`); the
environment variable `STYM2149_ASSETS` names another folder, and the tests and tools of the build read
`<build>/Assets`. Without it the editor draws a message on its window that names the place where the folder is
expected, and the program checks the form of each file as it reads it (names, sizes, cells, characters): a file
that does not match is left out (a blank picture, no glyph) rather than read wrongly.

## Changing a file

Edit the file of `assets/`, then build again: CMake copies it to `<build>/Assets` (the files are not compiled, so
nothing else is rebuilt; a file of `infodemo/` is compiled again into the programs). An installed program takes a changed file when it starts again. The names, sizes and
number of the pictures and characters are those the code expects (above, and `tests/unit/test_assets.cpp`).

The files themselves were made from their original sources by `tools/gemfont/extract.mjs` (8×16, checked against
the prototype's TrueType font), `tools/gemfont/emutos_small.mjs` (8×8, 6×6), `tools/icon/make_desk_icons.py`
(EmuTOS desktop icons), `tools/icon/make_fuji_data.py` (Atari logo) and the prototype capture tools (the other icons);
`tools/assets/files.py` reads and writes the PNG files for the Python scripts.
