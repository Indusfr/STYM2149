// STYM2149 — plugincore: project instruments
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// An instrument is the sound of a track stored in the project under a name, up to kInstruments = 4096 (255
// before it), 127 slots shown by default (the count of the project in Settings). The melodic steps
// whose INS row designates it play it (sound and arpeggio; level, pan and gate stay those of the track).
// The patch of the prototype (the sound format of the Patches library, plugincore/Patches.h) is its exchange
// format: an instrument carries what a patch carries, loading it into a track is a patch load (libApply), and the
// Patches library stores instruments.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/Patches.h"
#include "plugincore/State.h"

namespace stym::plugin {

using ymengine::kInstruments;
inline constexpr size_t kInstrumentNameMax = 16;  // characters of a name (printable ASCII)

// Name brought back to the rule: printable ASCII characters, edge spaces removed, 16 characters at most.
std::string cleanInstrumentName(std::string_view name);
// Displayed name: its own, or "Instrument n" (n from 1, the slot's number) when it has none.
std::string instrumentLabel(const Instrument& ins, int slot);

// libSnap and libApply (below) are the names of the prototype's functions for taking and loading a patch.
// The sound of track `track` (libSnap), named.
Instrument captureInstrument(const std::string& name, const ParamValues& values, const NonParamState& state, int track);
// The instrument with one sound setting of a track changed, the rest its own: what a track's setting
// moved in the main window or the Mixer gives its instrument, the track's other settings left out (they need not be
// the instrument's: Frost Moon's track A, its Hat's volume table replaced by the track's flat one, sounded on).
Instrument instrumentWithSetting(const Instrument& ins, Track field, float plain);
// Entry of the Patches library, and instrument of an entry (missing keys: values of a new track).
PatchEntry instrumentEntry(const Instrument& ins);
Instrument instrumentFromEntry(const PatchEntry& e);
// What loading an instrument into track `track` changes (libApply).
PatchChange instrumentChange(const Instrument& ins, const NonParamState& state, int track);

// Steps of every pattern whose INS row names each instrument, plus the used instruments and track sounds
// that chain it (TrackPatch::link, R7): use[k] for instrument k + 1, kInstruments values.
std::vector<int> instrumentUse(const NonParamState& state);
// Renumbering of the instruments: map[n] is the new number of instrument n (1-based; 0: the steps that named
// it play their track's sound), map[0] = 0; numbers beyond the map stay. The INS rows of every pattern, the
// instruments of the tracks and the chained instruments (TrackPatch::link) follow; the slots themselves are moved by
// the caller.
void remapInstruments(NonParamState& state, const std::vector<uint16_t>& map);
// Compact: the used slots moved to 1, 2, 3... in their order, the steps and tracks renumbered. Returns
// whether anything moved.
bool compactInstruments(NonParamState& state);
// Swap of slots a and b (0-based), the steps and tracks that named either renumbered; a move of slot a to
// an empty slot b is a swap too.
void swapInstruments(NonParamState& state, int a, int b);
// Bank file of the instruments: the used slots as Patches entries with a "slot" key (1-based), in the format
// of the Patches library.
std::string dumpInstrumentBank(const NonParamState& state);
// Instruments of a bank file, with their slot (0-based; -1 when the entry names none); nullopt if it does not parse.
std::optional<std::vector<std::pair<int, Instrument>>> parseInstrumentBank(std::string_view text, bool* newer = nullptr);

// Instruments as the engine plays them.
// Fills the engine's bank (on the heap: 4096 instruments) from the project; message thread, while building the snapshot
// handed to the audio thread.
void fillInstruments(const NonParamState& state, ymengine::InstrumentBank& out);

}  // namespace stym::plugin
