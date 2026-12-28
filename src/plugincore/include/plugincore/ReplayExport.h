// STYM2149 — plugincore: the Replay BIN export, the 68000 routine STYMREPL with the project's Songs
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE). The routine and the .SYR format are MIT.
//
// File > Export > Song > Replay BIN (Indus, 12/11/2026 01:29-01:40): the routine assembled with the parts chosen in
// the export's box (as the EQUs of STYMREPL.S choose them), its init stub and the .SYR module of every Song of the
// project, one subsong each, in one position-independent block (ymio::replayBin).
#pragma once
#include <bitset>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "ymio/Stymrepl.h"

namespace stym::plugin {

// What the Songs need from the routine: the Digidrum track, DMA tracks, the sample tracks mixed for the YM, and the
// STE's bass, treble and LMC1992 commands (through the Microwire; bxx, txx, gxx, lxx, rxx, mxx).
// Computed from the Songs by replayModule, and used to widen the options.
struct ReplayNeeds {
    // The Songs play the Digidrum track, the DMA tracks, the sample tracks mixed on the YM, the STE's Microwire
    // commands.
    bool drums = false, dma = false, ymMix = false, microwire = false;
    // An MFP timer: a sound that moves one (SID, Sync Buzzer, FM Voice...), the Digidrum track, or Sample Mix YM, which
    // plays on timer A (Indus, 16/11/2026 08:57).
    bool timer = false;
    bool poly = false;  // a channel's track with a length or a division of its own (polymetry)
    bool fx = false;    // notes with effects the routine plays apart (RTG)
};
// Why the timers chosen cannot play the Songs (empty: they can): none while the Songs need one, or no timer A for
// Sample Mix YM.
std::string replayTimersWhy(const ReplayNeeds& needs, uint8_t timers);

// The parts of the routine the box keeps (each one the Songs need stays on), the variant with self-modifying code,
// the MFP timers it may take. Without Microwire the module leaves the LMC1992 alone: the STE's settings (its CPX) are
// kept, the Songs' bxx to mxx and the Settings' bass and treble left out.
struct ReplayBinOptions {
    // Parts kept; smc: the self-modifying-code variant.
    bool drums = true, dma = true, ymMix = true, microwire = true, smc = false;
    bool poly = false;  // POLY: the tracks with a length or a division of their own
    bool fx = false;    // the routine with the effects of the notes (STYF)
    bool tailored = false;  // the routine made to measure for the module: the parts it uses alone
    uint8_t timers = 7;  // bit 0 timer A, bit 1 B, bit 2 D
    ymio::ReplayRun run = ymio::ReplayRun::Program;  // what plays it: the program, timer C, the VBL
    // Multi-PSG by MIDI: -1 the module of every PSG in the 'SYM' file (each Atari loads the same block and
    // plays the PSG of its byte at +4 of the file, or the one its init is given); n the module of PSG n + 1 alone,
    // for an Atari with little memory. Ignored in Authentic 3ch.
    int psg = -1;
    bool cpuLoad = false;  // the 68000 load of the BIN measured in the emulated Atari, into ReplayBinFile::load
};

// The module of the project's Songs (those with entries, in their order), and what it does not play as the engine
// does. Empty with an error outside Authentic 3ch.
struct ReplayModule {
    std::vector<uint8_t> bytes;  // the module's bytes (.SYR); empty: see error
    std::vector<std::string> notes;  // what the module does not play as the engine does, for the alert
    std::string error;  // why nothing was written
    ReplayNeeds needs;  // what the Songs need from the routine
};
// Multi-PSG: `psg` 0 to n - 1 gives the module of that PSG alone, played as Authentic 3ch (psgAlone); -1
// in Multi-PSG gives the error of a mode other than Authentic 3ch.
ReplayModule replayModule(const ParamValues& values, const NonParamState& extras, bool microwire = true, int psg = -1);

// Multi-PSG by MIDI: the 'SYM' file (ymio::writeSym) of every PSG (psg -1; the file's PSG byte 0, the
// master) or of PSG psg + 1 alone (its byte that PSG), the needs of all of them, the notes of each prefixed with its
// PSG. Outside Multi-PSG: replayModule.
ReplayModule replaySym(const ParamValues& values, const NonParamState& extras, bool microwire = true, int psg = -1);

// The Songs of PSG `chip` of a Multi-PSG mode as Authentic 3ch: its tracks moved to those of PSG 1 (A, B, C,
// the Digidrum track, then its DMA track, or the eight sample tracks of PSG 1 with Sample Mix), the other tracks off
// and empty, its machine (STE or ST), Digidrum channel and level in place of PSG 1's. The engine plays the result on
// its one chip as it played that PSG. The Sxx of the other PSGs' tracks go onto one of its tracks that follows the
// pattern's steps (not in `ownTiming`, the tracks of a length, a division or a phase of their own), so that its module
// keeps the speed of the Song (review 25/11/2026, S-11).
void psgAlone(ymengine::GlobalParams& g, std::vector<ymengine::TrackParams>& tracks, ymengine::SeqData* data, int chip,
              const std::bitset<kTracks>& ownTiming = {});

// The routine's mode for the parts kept (the smallest of the five that has them).
ymio::StymreplMode replayMode(const ReplayBinOptions& o) noexcept;
// Size of the routine alone, in bytes.
// The size of the routine; made to measure (o.tailored), that for `module` (the module or 'SYM' file exported).
size_t replayRoutineSize(const ReplayBinOptions& o, std::span<const uint8_t> module = {});

struct ReplayBinFile {
    std::vector<uint8_t> bytes;  // empty: see error
    std::vector<std::string> notes;  // what the routine does not play as the engine does
    std::string error;
    int songs = 0;  // Songs (subsongs) in the module
    uint32_t hz = 50;  // replay rate, in Hz
    std::vector<std::string> load;  // ReplayBinOptions::cpuLoad: Song 1 (Multi-PSG: the file as PSG 1 plays it)
};
// The Replay BIN; the options are widened to what the Songs need.
// In Multi-PSG: the 'SYM' file of the PSGs (options.psg), the routine widened to what any of them needs; the
// notes of each PSG prefixed with its name.
// Builds the module (no audio render, except the 68000 load measurement when cpuLoad is set): message thread or export
// worker; allocates.
ReplayBinFile exportReplayBin(const ParamValues& values, const NonParamState& extras, ReplayBinOptions options);

}  // namespace stym::plugin
