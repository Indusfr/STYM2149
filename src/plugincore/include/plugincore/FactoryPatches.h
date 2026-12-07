// STYM2149 — plugincore: factory sounds and the program list of the host
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The factory sounds are entries of the Patches library (Patches.h) built into the plugin, read-only, each with a
// category (Lead, Bass, Arp, Pad, Keys, Buzzer, Perc, FX). They make the program list that the host shows (VST3,
// AU, CLAP, LV2): program 0 is Init, the sound of a new track; program n is factory sound n - 1, named
// "Category - Name". Choosing a program loads its sound into the focused track, like a click in the Patches window.
// Source of the sounds: tools/factory/make_factory.py, which writes assets/factory/factory-sounds.jsonl, one entry a
// line; the programs read it from the Assets folder. Without it, the program list holds Init only.
#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/Patches.h"

namespace stym::plugin {

// The factory sounds, read from the Assets folder and parsed once (thread-safe), in program order.
const std::vector<PatchEntry>& factoryPatches();
// Category of an entry ("category" key), empty if it has none.
std::string patchCategory(const PatchEntry& e);
// Categories of the factory sounds, in the order they first appear.
std::vector<std::string> factoryCategories();

// Whether Authentic 3ch and Multi-PSG play the whole sound (Indus, 11/11/2026 18:03): false when it uses
// what only 16 to 64 channels play: an effect of the track, the sub-oscillator, an LFO on the pan or
// the cutoff, or a glide of its own on a Mono track. The Factory menus mark the others with a * in the
// 8x8 font after the name, and can leave them out.
bool authenticPatch(const PatchEntry& e);
// authenticPatch of factory sound k (computed once, thread-safe); false out of range.
bool factoryAuthentic(size_t k);

// Program list: Init, then the factory sounds.
int programCount();  // 1 + number of factory sounds
std::string programName(int program);  // "Init", "Lead - Square Vibrato"; empty out of range
// Entry of a program: Init is an entry without keys (every setting of a new track); out of range, Init too.
PatchEntry programEntry(int program);

// Random sound (Edit > Randomize sound): settings drawn within playable ranges from `seed`, as a Patches entry
// named "Random". A melodic generator (Chip Voice, SID Voice, Sync Buzzer, FM Voice), a source, a volume, an envelope,
// an ADSR, sometimes a vibrato, a short chord table, a sweep, noise at the attack or an echo.
PatchEntry randomPatch(uint64_t seed);

}  // namespace stym::plugin
