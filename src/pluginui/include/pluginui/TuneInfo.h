// STYM2149 — pluginui: what the Player view's playlist shows of a file, its subsongs and their lengths
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The playlist lists the subsongs of a file under its name, shifted to the right (Indus, 05/11/2026 02:26), and
// the length of each title in a column at the right (02:27); in the place of the file's name, its author and
// title when it tells them, and the names of its subsongs (02:57). A YM dump or an SNDH file tells all that in
// its header, read at once (readTuneInfo: the tune as the YM Player reads it, plugin::loadYmTune). A project or a
// tracker module has a single "subsong", whose length is measured as the YM Player measures it
// (plugin::measureProject), on a thread: infoJob builds that work on the message thread, from copies.
#pragma once
#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"

namespace stym::pluginui {

// What the playlist knows of a file, kept by path in PlayerView and in the preference "playerLengths".
struct TuneInfo {
    int subsongs = 1;             // 1 for a project or a module
    int defaultSubsong = 1;       // 1-based
    std::vector<double> seconds;  // length of one pass of each subsong; 0: unknown (an SNDH without TIME or FRMS)
    // What a loop plays again of each subsong, in seconds (Indus, 23/12/2026 16:05): a YM dump's from its loop
    // frame, a tune measured from its loop found; 0 or none: the whole pass, as the player counts Per title then; -1
    // the same, known to have no loop (not read again).
    std::vector<double> again;
    std::string title, author;    // from the file's tags, blanks collapsed; empty: none
    std::vector<std::string> names;  // name of each subsong (an SNDH's !#SN); empty: none
    bool operator==(const TuneInfo&) const = default;
};

// A YM dump (LHA archive included) or an SNDH file (Ice-packed or not): its subsongs, their lengths and names, its
// title and author. Nothing for another file, or one the player refuses.
std::optional<TuneInfo> readTuneInfo(std::string_view bytes, const std::string& fileName);

// What the Information of a playlist's title shows of its file besides TuneInfo (Indus, 24/12/2026 11:51), read
// when it opens; English parts, which the caller translates one by one (the tags stay as they are).
struct TuneSheet {
    std::vector<std::string> format;  // "SNDH", "ICE packed", "9 kB"
    std::string replay;               // "Timer C at 50 Hz", "VBL at 50 Hz"; empty: none (a project, a module)
    std::string machine;              // "ST (YM2149)", "STE (YM2149 + DMA)", "Amstrad CPC (AY-3-8912)"...
    std::string year, ripper, converter;  // an SNDH's tags, blanks collapsed; empty: none
    std::vector<bool> tagged;  // each subsong's length told by the file (not measured)
};
TuneSheet readTuneSheet(std::string_view bytes, const std::string& fileName);

// A STYM2149 file, an XM, MOD, S3M or OKT module, a YM-Tracker song, a TTrak module or an Arkos Tracker song: its title
// and author (a module's name; a TTrak module's title and author) and its length in seconds as the YM Player plays it
// (from the start of its Song), 0 if it cannot be measured; run on a worker thread, it stops early when `cancel`
// turns true. `values` and `base`: the project's settings and state, which a module is converted over as File > Play
// does it. Empty (no job) for another file: a YM dump or an SNDH (readTuneInfo), a maxYMiser song (its voiceset is
// another file: its length is known once played).
using InfoJob = std::function<TuneInfo(const std::atomic<bool>& cancel)>;
// Built on the message thread; the job owns its copies (`bytes` moved in), so it may outlive the caller's data.
InfoJob infoJob(std::string bytes, const plugin::ParamValues& values, const plugin::NonParamState& base);
// A file infoJob reads, by its content (a quick look, nothing converted).
bool measurable(std::string_view bytes);

// A tag as the playlist keeps it: control characters as blanks, blanks collapsed, none at the ends.
std::string tagText(std::string_view tag);

// The text of a file in the playlist: "author - title", the title alone, or "author - file" without a title;
// the file's name when the tune tells neither.
std::string tuneLine(const TuneInfo* info, const std::string& fileName);

// Text of a length in the playlist: "m:ss" (3:07) or seconds ("187"), rounded down; "" if unknown.
std::string lengthText(double seconds, bool minutes);

}  // namespace stym::pluginui
