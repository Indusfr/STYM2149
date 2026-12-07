// STYM2149 — ymio: VGM files (.vgm, .vgz) of an AY-3-8910 or a YM2149 read as register frames
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A VGM file is a log of the writes to sound chips with the waits between them, at 44 100 samples a second (the
// format's public specification, vgmrips.net). Here only the AY's part is kept: the header's AY8910 clock ($74,
// version 1.51 and later; bit 30 a second chip, whose writes are left out; the YM2149's pin 26 low, flag $10 at $79,
// halves the clock), the writes of command $A0, the waits ($61, $62, $63, $70-$7F, and those of the $80-$8F
// commands); the other chips' commands are skipped by their lengths. The registers as the chip holds them at the end
// of each frame (50 a second, or the header's rate at $24 when it is 60) make a YM register dump, R13 written where the
// file wrote it in the frame; the loop ($1C) gives the loop frame, the GD3 tag the title and the author. A .vgz is the
// same file packed by gzip.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "ymio/YmFile.h"

namespace stym::ymio {

// The file starts with "Vgm " (unpacked).
bool looksLikeVgm(std::span<const uint8_t> data) noexcept;

struct VgmParseResult {
    std::optional<YmFile> file;  // the AY's frames as a dump (format YM3, source "VGM")
    std::string error;           // empty if file is present
    bool secondChip = false;     // a second AY played, left out
    uint32_t otherChips = 0;     // writes to other chips, left out
};
// `maxFrames`: the frames kept at most (the rest cut).
VgmParseResult parseVgm(std::span<const uint8_t> data, uint32_t maxFrames = 60 * 600);

}  // namespace stym::ymio
