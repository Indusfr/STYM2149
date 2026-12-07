// STYM2149 — plugincore: a track frozen into a DMA sample
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Edit > Freeze track (Indus, 18/11/2026, point 5): the focused track's part of the current pattern, played once alone
// (as its stem: its level and pan, its effects, the master chain), becomes a DMA sample that a DMA track plays, and
// the track is muted. The YM voice is free for something else and the sound stays as it was, at the cost of the
// STE's memory. The render: 25 033 Hz (the DMA's default rate), stereo when the two sides differ, 8-bit at full
// scale (its peak at 127). Where it goes:
// - in Authentic 3ch and Multi-PSG, the first DMA track (an STE's, Computer STE) empty in the pattern;
// - in 16 to 64 ch, the first track that is off and empty in the pattern, switched on with the DMA generator;
// - the sample in the first free DMA slot, named after the track ("Freeze 3"); a DMA instrument after the last one
//   used, on that slot;
// - in the pattern, a C4 of that instrument at its first step, tied to its last (the slot's root note C4, played once).
#pragma once
#include <atomic>
#include <optional>
#include <string>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"

namespace stym::plugin {

inline constexpr int kFreezeRate = 2;  // index of 25 033 Hz in ymengine::kDmaRateHz

// The current pattern, one pass, with only `track` heard (the stems' isolation), at `rate` Hz; nullopt if cancelled.
// Worker thread (renders offline, allocates).
struct TrackRender {
    uint32_t rate = 0;
    std::vector<float> left, right;
};
std::optional<TrackRender> renderTrackPattern(const ParamValues& values, const NonParamState& extras, int track,
                                              uint32_t rate, const std::atomic<bool>* cancel = nullptr);

// Where the freeze goes (see above), or why it cannot: the error, a sentence for the alert.
struct FreezePlan {
    int target = -1;      // the track that plays the sample
    bool switchOn = false;  // 16 to 64 ch: the target switched on with the DMA generator
    int slot = -1;        // DMA slot
    int instrument = -1;  // instrument (0-based)
    std::string error;
};
FreezePlan planFreeze(const ParamValues& values, const NonParamState& state, int track);

// The render as the slot's bytes: 8-bit at full scale, interleaved left and right when stereo.
std::vector<int8_t> freezeBytes(const TrackRender& r, bool& stereo);

// Writes the plan into `state`: the slot, its name, the instrument and the note in the current pattern. The caller
// mutes `track` and, with switchOn, switches the target on with the DMA generator (host parameters).
void applyFreeze(const FreezePlan& plan, int track, const TrackRender& r, NonParamState& state);

}  // namespace stym::plugin
