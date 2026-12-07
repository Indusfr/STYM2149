// STYM2149 — plugincore: what the XM/MOD/S3M/OKT and YM-Tracker imports share (internal header)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Both imports had their own copy; one here since the optimisation review (Indus, 17/11/2026).
#pragma once
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "ymseq/Song.h"

namespace stym::plugin::importcommon {

// The Song: one entry per position played (visits: pattern, speed, bpm), its pattern stymOf[pattern] (-1: dropped),
// repeats grouped; outside Ticks, a tempo of its own (tempoOf(speed, bpm)) when it is not the project's or when the
// BPM row has commands (tempoCmds), clamped to the Song's range (counted in tempoClamped). The visit restartVisit
// starts an entry of its own, the restart point.
template <class Visits, class TempoOf>
ymseq::Song songOfVisits(const Visits& visits, const std::vector<int>& stymOf, bool ticks, float tempo,
                         bool tempoCmds, int restartVisit, TempoOf&& tempoOf, int& tempoClamped) {
    ymseq::Song song;
    int restartEntry = -1;
    for (size_t i = 0; i < visits.size(); ++i) {
        const int k = stymOf[size_t(visits[i].pattern)];
        if (k < 0) continue;
        int bpm = 0;
        if (!ticks) {
            const long t = tempoOf(visits[i].speed, visits[i].bpm);
            if (t != long(tempo) || tempoCmds) {
                bpm = int(std::clamp(t, long(ymseq::kSongBpmMin), long(ymseq::kSongBpmMax)));
                tempoClamped += bpm != t;
            }
        }
        const bool restart = int(i) == restartVisit;
        if (!song.entries.empty() && !restart && song.entries.back().pat == k && song.entries.back().bpm == bpm &&
            song.entries.back().rep < ymseq::kSongRepeatMax) {
            ++song.entries.back().rep;
            continue;
        }
        if (restart) restartEntry = song.size();
        song.entries.push_back({k, 1, bpm, ymseq::SongKind::Pattern, 0, false});
    }
    if (restartEntry > 0) song.entries[size_t(restartEntry)].restart = true;
    return song;
}

// "Effects left out: name (times), ..." four per line, a continuation line starting with a space.
// Called at the end of an import (message thread) to list, in the alert, the module effects that have no equivalent.
inline void appendEffectsLeftOut(std::vector<std::string>& n, const std::map<std::string, int>& effects) {
    if (effects.empty()) return;
    std::string line = "Effects left out: ";
    int inLine = 0;
    for (const auto& [name, times] : effects) {
        if (inLine == 4) {
            n.push_back(line + ",");
            line = " ";
            inLine = 0;
        }
        line += (inLine ? ", " : "") + name + " (" + std::to_string(times) + ")";
        ++inLine;
    }
    n.push_back(line + ".");
}

}  // namespace stym::plugin::importcommon
