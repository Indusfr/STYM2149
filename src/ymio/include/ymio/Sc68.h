// STYM2149 — ymio: reading SC68 files
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// An SC68 file (the format of Benjamin Gerard's sc68 player) holds the 68000 music of one disk: chunks "SC" + two
// letters + a 32-bit little-endian size, after the signature "SC68 Music-file / (c) (BeN)jamin Gerard / SasHipA-Dev  "
// and its zero (56 bytes), or "SC68 M2" and its zero (8 bytes); the whole file may be gzip- or Ice-packed. The layout
// is the one that file68.c of sc68 reads (file68_load), written again here, with bounds on every read:
// - disk chunks: SC68 (base: size of the rest), FN (album), AN (artist), CN (composer), DF (default track, from 0),
//   TG (key and value of a tag: year, ripper, converter…), EF (end);
// - from each MU (a new track): MN (title), AN, CN, RE (name of an external replay), D0 (value of d0 at the init, by
//   default the track number), AT (load address, by default $10000), FQ (play calls per second, by default 50), FR
//   (length in frames), TI (length in seconds), LP and LF (loops), TY (hardware: bit 0 YM, 1 STE DMA, 2 Amiga, 4
//   LMC1992, 5-8 MFP timers), FX (a sound effect), DA (music data; a track without one takes the previous track's).
// Each track becomes a subsong played by the AtariAudio machine of the SNDH (Sndh.h): its external replay (if any)
// then its data loaded at its address, the init at that address with d0 its D0, d1 0 on an STE (1 otherwise), d2 the
// data size, d6 its rate class (0 below 75 Hz, 1 below 150 Hz, 2 above), a0 the address of the data and a6 that of the
// replay, as libsc68's run_music_init passes them; the play at the address + 8. An Amiga track (Paula) is refused.
#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ymio/Sndh.h"

namespace stym::ymio {

// Hardware flags of a track (TY chunk).
inline constexpr uint32_t kSc68Ym = 1u << 0, kSc68Dma = 1u << 1, kSc68Amiga = 1u << 2, kSc68Lmc = 1u << 4;
inline constexpr uint32_t kSc68LoadAddress = 0x10000;  // SC68_LOADADDR
inline constexpr int kSc68MaxTracks = 63;               // SC68_MAX_TRACK

// True if the data is an SC68 file: its signature, or a gzip or Ice file whose unpacked data starts with it.
bool looksLikeSc68(std::span<const uint8_t> data) noexcept;
// Packed data (gzip or Ice) unpacked, once for every parser (review of 13/11/2026); nullopt when not packed, or damaged.
std::optional<std::vector<uint8_t>> unpackedTune(std::span<const uint8_t> data);
// The file as an SndhFile of format Sc68 (one SndhStart per track), or the reason it cannot be played.
SndhParseResult parseSc68(std::span<const uint8_t> data);

// Writing: an SC68 file holding an SNDH that STYM2149 wrote (SndhWriter.h), one track per subsong. The SNDH
// is the data of the first track, the others take it (no DA chunk); each track has its d0 (the subsong number, as the
// SNDH's init expects), its rate (FQ, left out at 50 Hz) and length (FR), its hardware (TY: YM, plus DMA and LMC1992
// on an STE), its name (MN) when it has one. Loaded at sc68's $10000, where the SNDH runs as at any address.
struct Sc68WriteInfo {
    std::string title, composer;
    std::string author;  // SCAN; empty: the composer, as SCCN's default is SCAN
    uint32_t frameHz = 50;  // play calls per second of every track (FQ)
    bool ste = false;  // STE machine: TY gets the DMA and LMC1992 bits
    std::vector<uint32_t> frames;     // length of each subsong in frames (FR, TI)
    std::vector<std::string> names;   // name of each subsong (empty: none)
    std::vector<bool> loops;          // each subsong that loops for ever (LP -1; 1 otherwise)
    // The disk's tags of sc68 3 (TG year, ripper, converter, each when not empty; skipped by the older loaders, which
    // pass over any other chunk) and DF, the default track (1-based here; written when not 1).
    std::string year, ripper, converter;
    int defaultSubsong = 1;  // DF chunk, 1-based here
};
// The SC68 file (not packed) holding `sndh`. Pure function, runs on the export worker.
std::vector<uint8_t> sc68File(std::span<const uint8_t> sndh, const Sc68WriteInfo& info);

// A track's SCTI: its SCFR frames at SCFQ Hz, in seconds rounded, 1 at least; 0 for unknown frames.
inline uint32_t sc68Seconds(uint32_t frames, uint32_t frameHz) {
    const uint32_t hz = frameHz ? frameHz : 1;
    return frames ? std::max<uint32_t>(1, (frames + hz / 2) / hz) : 0;
}

// The external replay named in an RE chunk (in any case; sc68's file name without ".bin"): one of the 94 replays of
// sc68's data68/Replay (GPL v3, third_party/sc68) embedded in STYM2149; empty if none is.
std::span<const uint8_t> sc68Replay(std::string_view name) noexcept;

}  // namespace stym::ymio
