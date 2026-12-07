// STYM2149 — plugincore: times of the Song's entries (Song window)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Where each entry of the Song starts and how long it lasts, in seconds and in bars, as the sequencer plays it with
// its own clock (Free run): BPM timing from the song's tempo, the entries' own tempos and the BPM rows (held from one
// entry to the next); Ticks timing from the speed, the Sxx of the lines and the groove at the replay rate.
// Swing evens out over two steps. A jump (Loop entry) replays its section: the entries after it start later, and the
// total counts the section as many times as it is played. Approximate in Ticks timing for Dxx and the Txx-free
// specials, exact otherwise.
#pragma once
#include <string>
#include <vector>

#include "plugincore/State.h"

namespace stym::plugin {

// Timing of one Song entry, as computed by songTimes.
struct SongEntryTime {
    double start = 0;    // seconds from the start of the Song, first time the entry is reached
    double seconds = 0;  // one pass of the entry, its repeats included (0: a jump)
    int bar = 1, beat = 1;  // where it starts (1-based)
    int bpmIn = 0;    // the BPM row tempo held when it starts (0: none)
    int speedIn = 0;  // Ticks timing: the speed when it starts
    // The speed (Ticks timing) and the tempo (BPM timing) of its first line, its TK, BPM rows and the Song's curves
    // included (review 25/11/2026, S-12); 0: the other timing.
    int speedStart = 0;
    double bpmStart = 0;
};

// The timing of the whole current Song.
struct SongTimes {
    std::vector<SongEntryTime> entries;  // one per entry of the current Song
    double total = 0;                    // the whole Song once, jumps included
    int bars = 0;                        // its length in whole bars (rounded up)
};

// Computes the timing of the current Song of `state` without rendering any audio (cheap: walks the entries and their
// patterns). Message thread (Song window, Player view, exports).
SongTimes songTimes(const NonParamState& state);
// The same with the globals the engine plays with (toGlobal of the parameters over state.global): the tempo, the mode
// and the machine are parameters, which state.global does not follow (the interface showed the Song's times
// and its BPM row at state.global's 120 BPM whatever the tempo set).
SongTimes songTimes(const NonParamState& state, const ymengine::GlobalParams& globals);

// "m:ss" (and "h:mm:ss" from one hour).
std::string clockText(double seconds);

// Entries `from` to `to` of the current Song made the whole Song (WAV render of a range): the first one starts
// at the tempo (or Ticks speed) in force there, the jumps reach back no further than the range, and the restart point
// and the loop region are dropped. False when the range holds no entry.
bool keepSongRange(NonParamState& state, int from, int to);

// For the formats that play one pattern per entry (the replay routine, YMT): the transpositions and the
// per-track variations of the Song entries baked into patterns of their own (Project::bakeSongVariations),
// the percussion tracks of `values` left untransposed. Returns the entries left as they were (no free pattern).
// Both bake functions edit `state`, a copy the export owns, never the project the editor shows.
// `notes` (optional) gets what the bake leaves out or changes.
int bakeSongForExport(const ParamValues& values, NonParamState& state, std::vector<std::string>* notes = nullptr);
// Polymetry (bakeSongForExport calls it first): a track's phase baked into its rows (the loop rotated in every
// pattern), and a loop of its own length that starts again at each start of the pattern unrolled over the pattern's
// steps (the track then follows the pattern's length). A loop that starts again at each Song entry is left as it is:
// returns the tracks left so (the exports play them from the Play).
int bakePolymetryForExport(NonParamState& state);
// The automation curves of the Songs baked into the rows, in Authentic 3ch and Multi-PSG (bakeSongForExport
// calls it): each Pattern entry, at each of its repeats, a pattern of its own where the curves change
// something (one entry per repeat when the repeats differ, a Loop counting them): the Gate curve a GAT on the notes
// without one; the sound curves (Volume, Vibrato depth and rate, Noise period, Env period and shape) an instrument
// of the track's sound at their values on the notes without INS, the value at the note's start; the Tempo curve, in
// BPM timing, the BPM row where its rounded value changes. The step's own values win; the tracks of their own
// length or division are left out (said in `notes`). The tempo curve is written as the engine plays it:
// under a BPM row of the pattern, held until an entry of a tempo of its own, and within the BPM rows' 32-255
// (said in `notes`). Returns the entries left as they were (no free pattern).
int bakeCurvesForExport(const ParamValues& values, NonParamState& state, std::vector<std::string>* notes = nullptr);

}  // namespace stym::plugin
