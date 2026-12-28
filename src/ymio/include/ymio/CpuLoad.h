// STYM2149 — ymio: the 68000 load of an exported routine (SNDH, SC68, Replay BIN), estimated for an ST or STE at 8 MHz
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace stym::ymio {

//
// Measures how many 68000 cycles an exported 68000 routine spends per 50 Hz frame, so that the end-of-export alert can
// tell whether it fits an 8 MHz ST or STE. Called from the export worker after the file is written; pure computation,
// it runs the routine in its own emulated machine (no shared state).
//
// (Indus, 17/11/2026): the routine played in the emulated Atari (AtariAudio's 68000, Musashi), the cycles of
// each instruction rounded up to a multiple of 4 as the ST's bus does (AtariMachine::SetCycleCount; the ST's pairing
// is not counted, the estimate errs a little high), the timer interrupts with their exception included. The time is
// summed per VBL of a PAL ST (160256 cycles at 8 MHz, 50 Hz), whatever the routine's rate.
inline constexpr uint32_t kStVblCycles = 160256;
// The Songs measured up to 3 minutes (a counted instruction costs more than a plain one).
inline constexpr uint32_t kCpuLoadMaxVbls = 50 * 60 * 3;

// Result of a measure: the average and the worst VBL in 68000 cycles (compare with kStVblCycles for a percentage).
struct CpuLoad {
    uint32_t vbls = 0;     // VBLs measured (0: none, the routine did not run)
    bool cut = false;      // the Song longer than kCpuLoadMaxVbls: its first VBLs
    uint64_t total = 0;    // cycles over the VBLs measured
    uint32_t worst = 0;    // the busiest VBL
    bool hooked = false;   // a Replay BIN played by timer C or the VBL: its hook not counted
    uint32_t average() const noexcept { return vbls ? uint32_t(total / vbls) : 0; }
    // The lines of the end-of-export alert.
    std::vector<std::string> lines() const;
};

// The SNDH (or SC68) file's subsong, `vbls` VBLs long at most kCpuLoadMaxVbls.
CpuLoad sndhCpuLoad(std::span<const uint8_t> file, int subsong, uint32_t vbls);
// The Replay BIN's subsong (Stymrepl.h: init at +0, play at +8 at the rate of +16), `vbls` VBLs long.
CpuLoad replayBinCpuLoad(std::span<const uint8_t> bin, int subsong, uint32_t vbls);

}  // namespace stym::ymio
