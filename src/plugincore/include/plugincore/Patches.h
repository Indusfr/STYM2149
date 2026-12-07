// STYM2149 — plugincore: Patches library, named track sounds
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// libSnap, libApply and mkCh, cited below, are the prototype's functions that took a track's sound into a patch, loaded
// a patch into a track, and made a new track; the C++ functions here reproduce them. The prototype's localStorage is
// the browser storage where it kept the library.
// A patch is the sound of a track as the prototype stores it (libSnap): its `patch` object (source, volume,
// envelope, generator, vibrato, Modulation table, ADSR...), its `arp` object, its level and its gate, under a name.
// The library is shared by all projects: a JSON file next to the preferences file, in the export format of the
// prototype ({"kind": "patchlib", "patches": [...]}, which its Import button reads back).
//
// Units and keys of the prototype in the file: EP = chip period / 32 (a decimal number keeps the exact
// period), level and gate from 0 to 1, flags as 0 / 1. The keys that STYM2149 does not know stay in the entry and
// go back out unchanged.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plugincore/Json.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"

namespace stym::plugin {

// Everything here runs on the message thread (or an export worker) and allocates; nothing on the audio thread.
// Track parameter carried by a patch (all except On, Pan, Mute, Solo and Send, which belong to the mix).
bool inPatch(Track f) noexcept;

// Library entry: JSON object with at least "name" (text) and "patch" (object).
using PatchEntry = json::Value;

// libSnap: the sound of track `track`, named.
PatchEntry snapPatch(const std::string& name, const ParamValues& values, const NonParamState& state, int track);
// The same from the settings `x` of track `track` alone (the only part of the state it reads).
PatchEntry snapPatch(const std::string& name, const ParamValues& values, const ymengine::TrackParams& x, int track);

std::string patchName(const PatchEntry& e);  // "name" key, empty if missing
void renamePatch(PatchEntry& e, const std::string& name);  // sets the "name" key

// What the Patches window keeps with an entry, keys of STYM2149 that the prototype ignores: its category
// ("category", a text, the key of the factory sounds read by patchCategory of FactoryPatches.h; empty: none, the key
// removed), favourite ("fav": 1; off: the key removed) and the date it was saved ("date", seconds since 1970 UTC; 0:
// unknown).
void setPatchCategory(PatchEntry& e, const std::string& category);
bool patchFavourite(const PatchEntry& e);
void setPatchFavourite(PatchEntry& e, bool on);
double patchDate(const PatchEntry& e);
void setPatchDate(PatchEntry& e, double seconds);

// Track FX presets and clipboard: the effects of a track as the text of a JSON object (the keys of the
// patches' "fx" object, and "block"): the whole chain (block -1, every setting of Track FX) or the settings of one
// block (an ymengine::FxBlock). Applied, the keys present replace those of `t`, the others kept, the whole brought
// into its ranges; false (t unchanged): not such a text. fxPresetBlock: the block of a text, -1 a chain, -2 none.
std::string fxPresetText(const ymengine::TrackFx& t, int block = -1);
bool applyFxPreset(std::string_view text, ymengine::TrackFx& t);
int fxPresetBlock(std::string_view text);

// Modulation tables: the table of a sound alone (its On, length, Loop, rate, pitch, NSE and VOL steps, the
// sequence rows that play with it, its amplitude, loop point, release part and the rows' own length and speed) as the
// text of a JSON object (the keys of the patches, "kind": "stymModTable" and its "name"). Applied, it replaces the
// table of `t` (its sound otherwise kept), brought into its ranges; false (t unchanged): not such a text.
// copyModTable: the same, from one sound to another.
std::string modTableText(const ymengine::TrackPatch& t, const std::string& name);
bool applyModTable(std::string_view text, ymengine::TrackPatch& t, std::string* name = nullptr);
void copyModTable(const ymengine::TrackPatch& from, ymengine::TrackPatch& to);

// libApply: what loading an entry changes on the track: values of the patch parameters (index, plain value, within
// their ranges) and non-automatable settings of the track (ornament, Digidrum slot, arpeggio), brought back into
// their ranges. A missing key takes the default value of a new track (mkCh).
struct PatchChange {
    std::vector<std::pair<int, float>> params;  // (parameter index in the table of Parameters.h, plain value)
    ymengine::TrackParams track;  // non-automatable settings of the track after the load
};
PatchChange patchChange(const PatchEntry& e, const NonParamState& state, int track);

// Library file. Reading also accepts a bare array (the localStorage key of the prototype) and ignores entries
// without a name or without a patch; nullopt if the text is not a library. `newer`: "stym" key of a more recent
// version. Writing adds the "stym" key when a patch carries a STYM2149 key.
std::optional<std::vector<PatchEntry>> parsePatchLibrary(std::string_view text, std::string* error = nullptr,
                                                         bool* newer = nullptr);
std::string dumpPatchLibrary(const std::vector<PatchEntry>& patches);

}  // namespace stym::plugin
