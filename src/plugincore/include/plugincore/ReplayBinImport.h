// STYM2149 — plugincore: import of a Replay BIN (or of its .SYR module) written by STYM2149
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The request quoted below, in English: "We should also add the possibility to import a Replay BIN that comes from
// STYM2149".
// Indus, 16/11/2026 09:20: « Il faudrait aussi ajouter la possibilité d'importer un Replay BIN provenant de
// STYM2149 ». The module (ymio/Syr.h) read back into an Authentic 3ch project, the export (SyrWriter) walked the other
// way:
// - Songs: each Song of the module (32 at most) becomes a Song of the project; its order list (the Song walked once,
//   then the pass after its restart point) gives the entries again, the same item repeated becoming one entry played
//   that many times, the restart point where the second pass starts in the first (otherwise the second pass after the
//   first, the restart point on it). An item without any stream is a Rest entry (a NoteOff entry when it says so).
// - Patterns: each distinct pattern of the module once (256 at most), its length, its BPM row and the streams of the
//   tracks of channels A, B and C: note, INS, VOL, TIE, GAT, SRC and the commands S, V, M, E, R, Z, A, N, C and F.
//   Each note names the instrument of its sound (the track's own sound when its step has no INS). The Sxx and Zxx of
//   the Digidrum track go to a free cell of tracks 1 to 3; the bxx, txx, gxx, lxx, rxx and mxx of the STE to track 1.
// - Instruments: each sound of the module one instrument, in order (255 at most), rebuilt from what the routine plays:
//   tone, noise, envelope volume, noise period, volume, envelope shape and period, Modulation table (pitch, volume,
//   noise, ENV, EPR, PER, NP, MIX, FIX, TMR) with its rate and loop, detune, vibrato and its delay, attack noise, fixed
//   note, Chip ADSR (attack, decay and sustain estimated from its levels) and release, the generator (SID and FM Voice
//   ratio from the timer pitch, FM steps, Sync Buzzer tuning estimated, own timer rate).
// - Settings: replay rate, timing (Ticks or BPM, the resolution from the steps per beat), speed, groove and tempo of
//   the first Song, the own length, gate and level of the three tracks, the STE machine.
// Not rebuilt (in the lines of the alert): the Digidrum hits and the DMA tracks (their samples are in the module, not
// the notes and the pads that gave them), the settings of the sounds that the routine does not play.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "plugincore/RegisterImport.h"

namespace stym::plugin {

// The .SYR module of a Replay BIN (the 'SYRB' header), or the data itself when it is a .SYR module; empty when
// it is neither. A Multi-PSG Song's 'SYM' file, alone or in a Replay BIN: the module of the PSG it names (its
// byte at +4), imported as Authentic 3ch.
std::span<const uint8_t> replayBinModule(std::span<const uint8_t> data) noexcept;

// Replaces patterns 0 to n-1, the Songs, instruments 0 to k-1, the timing and the own length of tracks 1 to 3 in
// `state`; nothing changes if the file is refused.
RegisterImportResult importReplayBin(std::span<const uint8_t> data, NonParamState& state);
// Lines of the "Replay BIN imported" alert.
std::vector<std::string> replayBinImportMessage(const RegisterImport& r, const std::string& fileName);

}  // namespace stym::plugin
