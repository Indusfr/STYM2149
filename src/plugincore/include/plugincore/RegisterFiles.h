// STYM2149 — plugincore: files of the register exports (STYM2149_SPEC.md §8)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// exportSongVbl, exportSongYm3, exportSongSndh and sndhBlob are the names of the prototype's functions that these
// exports replace.
// exportSongVbl, exportSongYm3 and exportSongSndh of the prototype, plus the compressed YM6 and the recorder
// take: captured frames (captureRegisters) or kept take (RegisterTake), written by the ymio
// writers, with the Digidrum and DMA samples of the project. SNDH of the Song: a subsong per Song of the project
// (sndhBlob of the prototype), DMA sound with the STE machine; that of a take has no DMA sound (the recorder
// does not take it). What the file does not render like the engine is reported in text lines for the end-of-export
// alert.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/Recorder.h"
#include "plugincore/State.h"
#include "ymio/Lzh.h"

namespace stym::plugin {

// The register formats: VBL dump as assembler source (.s), YM3 dump, YM6 in an LHA archive,
// SNDH with its 68000 replay routine, and that SNDH in an SC68 file, a track per subsong.
enum class RegisterFormat : uint8_t { Vbl, Ym3, Ym6, Sndh, Sc68 };

// What the caller decides about the file beyond its content.
struct RegisterFileOptions {
    std::string name;  // file name (YM6: name kept in the LHA archive)
    uint32_t dosTime = ymio::lzhDosTime(1980, 1, 1, 0, 0, 0);  // date of the LHA archive (YM6)
    // SNDH and SC68: the 68000 load of the file's routine measured in the emulated Atari, into
    // RegisterFile::load.
    bool cpuLoad = false;
};

// A written file, and what the end-of-export alert says about it.
struct RegisterFile {
    std::vector<uint8_t> bytes;  // empty: nothing written (see error)
    uint32_t frames = 0;         // frames of the tune (subsong 1 of the SNDH)
    uint32_t frameHz = 50;  // replay rate of the frames, in Hz
    bool truncated = false;          // Song cut at one hour (kOfflineMaxSeconds)
    std::vector<std::string> notes;  // what the file does not render like the engine
    std::string error;               // file refused by its writer (SNDH too large…)
    std::vector<std::string> load;   // the 68000 load (RegisterFileOptions::cpuLoad)
    std::string flags;               // SNDH and SC68: the letters of its FLAG tag
    std::vector<uint32_t> seconds68; // SC68: the SCTI of each track written

    double seconds() const noexcept { return frameHz ? double(frames) / double(frameHz) : 0.0; }
};

// Name offered: stym2149-song.s, .ym (YM3 and YM6), .sndh, .sc68; stym2149-take.* for the take.
std::string registerFileName(RegisterFormat format, bool take);

// Renders the Song offline (captureRegisters) then writes the file: run it on the export worker thread, never the audio
// thread.
// Song export (Authentic 3ch only): empty outside this mode, nullopt if `cancel` becomes true.
std::optional<RegisterFile> exportSongRegisters(RegisterFormat format, const ParamValues& values,
                                                const NonParamState& extras, const RegisterFileOptions& options,
                                                const std::atomic<bool>* cancel = nullptr);
// Recorder take, with the Digidrum samples of the current project.
// No render: only writes the take's frames, cheap enough for the message thread.
RegisterFile exportTake(RegisterFormat format, const RegisterTake& take, const ParamValues& values,
                        const NonParamState& extras, const RegisterFileOptions& options);

}  // namespace stym::plugin
