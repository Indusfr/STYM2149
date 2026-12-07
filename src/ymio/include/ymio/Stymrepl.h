// STYM2149 — ymio: the 68000 replay routine STYMREPL, assembled
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. STYMREPL is under the MIT licence (src/ymio/replay/STYMREPL.S).
//
// STYMREPL is the 68000 replay routine of the STYM2149 format (.SYR modules, Syr.h): this header gives its
// assembled binaries (files of the Assets folder, AssetFile.h) and builds the two files that ship it, an SNDH (replaySndh) and a Replay
// BIN (replayBin). The exports call these on their worker thread; nothing here touches the audio thread.
//
// The binary of src/ymio/replay/STYMREPL.S, position independent, its variables at its end: entry points at +0
// (init: A0 module, D0.W song, D1 MFP timers it may use; returns D0.L 0 or -1 and A0 the sync byte), +4 (stop),
// +8 (play, one tick), +12 (control: A0 the buffer the last tick mixed, D1.W its length), +16 (mplay, or play when
// the routine has no Multi-PSG by MIDI) and +20 (fplay: play without keeping any register).
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace stym::ymio {

// Offsets of the routine's entry points (BRA.W instructions at the start of the binary).
inline constexpr uint32_t kStymreplInit = 0, kStymreplStop = 4, kStymreplPlay = 8, kStymreplControl = 12;
// The play of a Multi-PSG Song's 'SYM' file, with its MIDI sync (MIDISYNC).
inline constexpr uint32_t kStymreplMplay = 16;

// The five modes of the routine (Indus, 11/11/2026), one source assembled with its DIGIDRUM, DMA and YMMIX EQUs at 1
// or 0: the whole routine (STE), without the Digidrum track nor the sample tracks (ST and STE), without the Digidrum
// track (STE), without the sample tracks (ST and STE), the sample tracks mixed for the YM alone (Sample Mix YM, ST
// and STE). init refuses (D0 = -1) a module that asks for what its mode lacks.
enum class StymreplMode : uint8_t { Full, Ym, Dma, Drums, Mix };
// The mode plays the Digidrum track.
constexpr bool stymreplDrums(StymreplMode m) noexcept { return m == StymreplMode::Full || m == StymreplMode::Drums; }
// The file of each mode, as the « Replay ST » export names it; smc: the variant with self-modifying code, for the
// 68000 alone (an ST or an STE; Indus, 11/11/2026): its SID, Digidrum and Sample Mix interrupts keep their values in
// their own instructions. It runs wrong on a 68020 or later (TT, Falcon), whose cache keeps the old code.
// The routine with POLY (polymetry, the channels' tracks with a length of their own): STYP instead of STYMR.
// The routine with the effects of the notes (RTG; SLD; the sounds' LFOs; the echo;
// the YM Pad of a Sync Buzzer), and POLY: STYF.
constexpr const char* stymreplName(StymreplMode m, bool smc = false, bool poly = false, bool fx = false) noexcept {
    if (fx && smc)
        return m == StymreplMode::Ym      ? "STYFYMS"
               : m == StymreplMode::Dma   ? "STYFDMS"
               : m == StymreplMode::Drums ? "STYFDRS"
               : m == StymreplMode::Mix   ? "STYFMXS"
                                          : "STYFREPS";
    if (fx)
        return m == StymreplMode::Ym      ? "STYFYM"
               : m == StymreplMode::Dma   ? "STYFDMA"
               : m == StymreplMode::Drums ? "STYFDRM"
               : m == StymreplMode::Mix   ? "STYFMIX"
                                          : "STYFREPL";
    if (poly && smc)
        return m == StymreplMode::Ym      ? "STYPYMS"
               : m == StymreplMode::Dma   ? "STYPDMS"
               : m == StymreplMode::Drums ? "STYPDRS"
               : m == StymreplMode::Mix   ? "STYPMXS"
                                          : "STYPREPS";
    if (poly)
        return m == StymreplMode::Ym      ? "STYPYM"
               : m == StymreplMode::Dma   ? "STYPDMA"
               : m == StymreplMode::Drums ? "STYPDRM"
               : m == StymreplMode::Mix   ? "STYPMIX"
                                          : "STYPREPL";
    if (smc)
        return m == StymreplMode::Ym      ? "STYMRYMS"
               : m == StymreplMode::Dma   ? "STYMRDMS"
               : m == StymreplMode::Drums ? "STYMRDRS"
               : m == StymreplMode::Mix   ? "STYMRMXS"
                                          : "STYMREPS";
    return m == StymreplMode::Ym      ? "STYMRYM"
           : m == StymreplMode::Dma   ? "STYMRDMA"
           : m == StymreplMode::Drums ? "STYMRDRM"
           : m == StymreplMode::Mix   ? "STYMRMIX"
                                      : "STYMREPL";
}
// The assembled binary of a variant (stymreplName), read from the Assets folder at its first use (AssetFile.h);
// thread-safe; empty without the folder.
std::span<const uint8_t> stymrepl(StymreplMode mode = StymreplMode::Full, bool smc = false, bool poly = false,
                                  bool fx = false) noexcept;
// The smallest mode that plays a module: with the Digidrum track when the module has one; Dma for the DMA tracks or
// the STE's bass and treble (flag bits 1, 2); Mix for Sample Mix YM (bit 3); Full when both kinds are needed.
StymreplMode stymreplFor(std::span<const uint8_t> module) noexcept;
// The module has tracks with a length or a division of their own (flag bits 5 and 6): the routine assembled with POLY
// plays it.
bool stymreplPolyFor(std::span<const uint8_t> module) noexcept;
// The module has notes with effects (flag bit 7: RTG, SLD, a sound LFO, echo or YM Pad): the routine assembled with them (STYF) plays it.
bool stymreplFxFor(std::span<const uint8_t> module) noexcept;

// The SNDH of a .SYR module: the header (TITL, COMM, CONV, ##, !#SN, TC at the module's rate, TIME and FRMS of each
// Song played once, HDNS), a stub that hands the module and the three MFP timers to the routine's init, the routine,
// then the module. Its init returns the address of the sync byte in A0, as the register SNDH does.
struct ReplaySndhInfo {
    std::string title, composer;
    std::vector<std::string> names;  // of the Songs, in their order (the !#SN tag, when one of them has a name)
    bool smc = false;                // the routine with self-modifying code (68000 alone)
};
struct ReplaySndhResult {
    std::vector<uint8_t> data;  // empty on error
    std::string error;  // why no file was made (empty on success)
};
// `module`: a whole .SYR file (Syr.h). Pure function.
ReplaySndhResult replaySndh(std::span<const uint8_t> module, const ReplaySndhInfo& info = {});

// The Replay BIN of a .SYR module (Indus, 12/11/2026 01:29-01:40): the routine and the module in one block,
// position independent, for an INCBIN (Devpac) or a file loaded by another program (GFA Basic, C):
//   +0  BRA.W init     D0.W the subsong (1 to n); returns D0.L 0 (or -1: the module refused) and A0 the sync byte
//   +4  BRA.W stop
//   +8  BRA.W play     once per tick, at the replay rate of +16
//   +12 'SYRB'
//   +16 u16 replay rate in Hz, u16 subsongs, u16 flags (bit 0 the STE, bit 1 self-modifying code: a 68000 alone),
//       u16 the MFP timers the routine takes (bit 0 A, bit 1 B, bit 2 D), u32 the size of the block
//   +28 the init stub (LEA module(PC),A0; MOVEQ #timers,D1; BRA.W to the routine's init), the routine, the module.
// A Multi-PSG Song: its 'SYM' file (Syr.h) in place of the module; +16 to +20 are its first module's. The
// byte of the PSG played is at +4 of the file, after the routine (every Atari loads the same block with its own PSG
// byte, or a block of one PSG alone; or init given D2.L = 'PSG' x 256 + n plays PSG n + 1). For such a file, +8 goes
// to the routine's mplay: it returns D0.L 0 a tick played, 1 no MIDI clock came (a slave: no tick), 2 the master
// stopped; the master's sends the MIDI clock, a slave's waits for it: call a slave's in a loop, not from an interrupt.
inline constexpr uint32_t kReplayBinMagic = 0x53595242;  // 'SYRB'
inline constexpr size_t kReplayBinHeader = 28;  // bytes before the init stub
struct ReplayBinInfo {
    StymreplMode mode = StymreplMode::Full;  // the variant of the routine embedded
    bool smc = false;    // the self-modifying code variant (68000 alone)
    bool poly = false;   // the routine with POLY
    bool fx = false;     // the routine with the effects of the notes
    uint8_t timers = 7;  // MFP timers A, B and D
};
// `moduleOrSym`: a .SYR module, or the 'SYM' file of a Multi-PSG Song. Pure function.
ReplaySndhResult replayBin(std::span<const uint8_t> moduleOrSym, const ReplayBinInfo& info);

// The ticks of Song `song` of a .SYR module played once by ReplayModel, at most `maxTicks` (a Song that never ends);
// nothing when the model does not start it (the SNDH's lengths and the CPU load of the Replay BIN export).
std::optional<uint64_t> replaySongTicks(std::span<const uint8_t> module, int song, uint64_t maxTicks);

}  // namespace stym::ymio
