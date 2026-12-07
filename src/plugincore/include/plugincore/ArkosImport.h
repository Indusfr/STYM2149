// STYM2149 — plugincore: import of Arkos Tracker songs (.aks) as editable patterns
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// As for a TTrak module (TTrakImport.h): the subsong is played once through by the port of Arkos Tracker 3's player
// (ymio/ArkosPlayer.h), and the register import (RegisterImport.h) turns its ticks into patterns, with what the song
// tells: each line a step (Sxx where the speed track changes it), each position a part, each line that gives a note on
// a channel a note on its track (MIDI note = Arkos note + 12; instrument 0 cuts the sound), the Song restarting at the
// subsong's loop position, the notes tuned at its reference frequency. Every PSG of the subsong (21 at most), in the
// voice mode that plays them and their Digidrum channels: Authentic 3ch to 16x3ch, a PSG a chip, or 16
// to 64 ch (see RegisterImport). What the player plays besides the registers becomes the engine's:
// - SID (Arkos Tracker 3.3): a SID Voice instrument stepping between the channel's volume and the low shelf's, with
//   the shelves' balance in 16 steps;
// - sample instruments and the event track's digidrums (unsigned 8-bit, times their amplification, at the rate of
//   the note, their loops kept; up to 255, Indus, 07/11/2026 04:51): on a DMA track per channel that plays
//   them in 16 to 64 ch; otherwise on the Digidrum track of their channel (track 4 for one), 8 on its pads.
// A subsong that plays only samples is a module instead (arkosModule).
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "plugincore/RegisterImport.h"
#include "plugincore/XmImport.h"
#include "ymio/Xm.h"

namespace stym::ymio {
struct ArkosSong;
}  // namespace stym::ymio

namespace stym::plugin {

// tune: the register frames played; layout: where each row, position and note attack falls in them.
struct ArkosTune {
    RegisterTune tune;
    RegisterLayout layout;
    std::vector<int> sampleInstruments;  // sample instrument of each sample of the tune (RegisterTune::pcm)
    std::vector<std::string> remarks;    // what the conversion leaves out (added to the import's)
};
// The ticks of a subsong (0-based) played once through (10 minutes at most) and the rows that place them.
// Plays the subsong with the Arkos player port. Allocates; message thread (import dialog callback) or tools.
ArkosTune arkosTune(const ymio::ArkosSong& song, int subsong = 0);

// Replaces patterns, Song, instruments, timing and the length of tracks 1 to 3 as importRegisters does.
RegisterImportResult importArkos(const ymio::ArkosSong& song, NonParamState& state, int subsong = 0);
// A subsong that plays only samples (sample instruments, the event track's digidrums) as a module (Indus,
// 06/11/2026 13:44: "a song made of samples on 3 voices should be imported as a .mod"): played once through, each
// position a pattern of its lines, each channel a channel of the module; a sample that starts on a line a note of its
// instrument (the sample, unsigned 8-bit times its amplification, tuned so that its first rate is a note), its volume
// in the volume column, instrument 0 or the end of a sample's notes a key off, the speed track Fxx, the replay rate
// the module's BPM (2.5 × Hz). None when a PSG instrument plays; what it leaves out in `remarks`.
std::optional<ymio::XmModule> arkosModule(const ymio::ArkosSong& song, int subsong = 0,
                                          std::vector<std::string>* remarks = nullptr);
// The import of that module as an XM's (XmImport.h), its alert "Arkos Tracker imported"; refused when a PSG
// instrument plays.
XmImportResult importArkosModule(const ymio::ArkosSong& song, int subsong, ymengine::VoiceMode mode,
                                 NonParamState& state);
// Lines of the "Arkos Tracker song imported" alert.
std::vector<std::string> arkosImportMessage(const RegisterImport& r, const std::string& fileName);

}  // namespace stym::plugin
