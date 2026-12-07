// STYM2149 — DemoSongs: the six demo songs of File > Demo songs
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// "Jade Lancer" (Authentic YM, Authentic 3ch, the ST's YM alone: no Digidrum nor DMA), "Frost Moon" and
// "Red Quartz" (Authentic YM, Authentic 3ch, what the 68000 routine plays: Frost Moon a pure ST tune,
// the YM voices and the Digidrums; Red Quartz on the STE, with the DMA track), "Binary Star" (Authentic YM, Multi-PSG 2:
// an STE and an ST, the Replay BIN on two Ataris synchronised by MIDI), "Neon Tide" and "Pulse Engine" (Extended YM, 16 ch); pop, then techno. Each is a project
// file of STYM2149, src/plugincore/demos/*.stym, embedded in the application when it is built (Indus, 14/11/2026
// 05:33, cmake/DemoSongs.cmake) and read as File > Load > Project reads it, editable in the Tracker, the
// sequencer and the Song window; the Information box plays them in turn. tools/demosong holds the code that
// composed them. The songs are licensed CC BY-NC-SA 4.0 (docs/demos/LICENSE.md); this code is AGPLv3.
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"

namespace stym::plugin {

// FrostMoon, RedQuartz and BinaryStar: Authentic YM; NeonTide and PulseEngine: Extended YM. RedQuartz and PulseEngine: techno.
// The order of the Information box.
// JadeLancer: Authentic YM, last so that the others keep their values.
enum class DemoSong { FrostMoon, NeonTide, RedQuartz, PulseEngine, BinaryStar, JadeLancer };
inline constexpr int kDemoSongCount = 6;

struct DemoProject {
    ParamValues values{};
    NonParamState extras;      // sanitized
    std::string title;         // "Frost Moon": the Song's name and the project tab's (never translated)
    std::string fileName;      // "Frost_Moon": its file, Frost_Moon.stym
    bool ok = false;           // its file read (false: the values and state are the defaults)
};

// Untranslated title ("Frost Moon") and file name without extension ("Frost_Moon") of a demo song.
const char* demoSongTitle(DemoSong which) noexcept;
const char* demoSongFileName(DemoSong which) noexcept;
// The bytes of its .stym file, read from the Assets folder (demos/, cmake/DemoSongs.cmake); empty without it.
std::span<const uint8_t> demoSongFile(DemoSong which) noexcept;
// The song read from its file. A file that does not read (missing Assets folder): the default project, with the
// title. On the heap, as everything that holds a NonParamState (over 200 KB): the 1 MB stack of the main thread on
// Windows overflowed when a second demo song opened in a new tab (Indus, 14/11/2026 09:01).
std::unique_ptr<DemoProject> demoSong(DemoSong which);

}  // namespace stym::plugin
