// STYM2149 — gemui: GEM font data, read from the BDF fonts of the Assets folder (src/FontData.cpp)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace stym::gemui::fontdata {

// Glyphs: ASCII 0x20-0x7E (index 0-94), then the GEM glyphs U+E001-U+E008 (95-102: up, down, right, left arrows,
// close box, size box, full-screen box, check mark), then two characters of the Atari ST encoding that the prototype
// takes from its fallback font: musical note ♪ (103) and bullet • (104), then the AZERTY and QWERTZ key
// legends of the keyboard drawing: ù, ², Ö, Ä, Ü, ß, ´ (105-111), then the accented letters and signs of the
// Atari ST encoding for the translated tooltips (112-150), then the infinity sign ∞ (151, « Per title » of the Player).
inline constexpr int kGlyphCount = 152;
// Characters of the fallback font, from index kFallbackFirst: their code points, in order.
inline constexpr int kFallbackFirst = 103;
inline constexpr int kLatinFirst = 112;  // accented letters of the tooltips: measurements of the GEM font
inline constexpr int kFallbackCount = kGlyphCount - kFallbackFirst;
inline constexpr int kSizeCount = 9;  // 8 to 16 px
inline constexpr int kQuarters = 4;   // origin of a glyph at a quarter of a pixel (as in Skia)

struct Size {
    int px;      // CSS font size
    int adv64;   // advance in 1/64 px
    int asc64;   // ascent in 1/64 px
    int desc64;  // descent in 1/64 px
    int top;     // first row, relative to the baseline (negative: above)
    int rows;    // rows per glyph
    // Glyphs rasterised with the origin at q/4 of a pixel: kGlyphCount × rows rows of 16 bits, bit 15 = column 0, to
    // be shifted further by shift[q] columns to the right (0 for the fonts read from the Assets folder; gemshot's
    // tables of the prototype share sets between quarters).
    const uint16_t* bits[kQuarters];
    int shift[kQuarters];
};

// GEM's 8×8 and 6×6 system fonts: small texts. The same 152 characters; one-byte rows, bit 7 = column 0, the
// last row for the descenders, the one before just above the baseline.
inline constexpr int k8x8MaxPx = 12;  // 8×8 font from 8 to 12 px
inline constexpr int k8x8Rows = 8;
inline constexpr int k8x8Advance = 8;
inline constexpr int k8x8Top = -7;  // first row, relative to the baseline
inline constexpr int k6x6Rows = 6;
inline constexpr int k6x6Advance = 6;
inline constexpr int k6x6Top = -5;

// The fonts, read from the Assets folder at the first call: fonts/gem-8x16.bdf rasterised at each size from
// 8 px (sizes[0]) to 16 px (sizes[8]) with the origin at each quarter of a pixel, as the browser drew the prototype's
// font (tools/gemfont/README.md); fonts/gem-8x8.bdf and gem-6x6.bdf as they are. Read once (thread-safe), then never
// changed. A font that is missing or does not have the expected cell and characters (assets/README.md) leaves its
// glyphs blank, `ok` false and `error` saying why; the metrics do not depend on the files.
struct Data {
    Size sizes[kSizeCount]{};
    char32_t fallbackCodes[kFallbackCount]{};  // code points of the characters from kFallbackFirst, in order
    uint8_t s8x8[kGlyphCount][k8x8Rows]{};
    uint8_t s6x6[kGlyphCount][k6x6Rows]{};
    bool ok = false;
    std::string error;
    std::vector<uint16_t> rows;  // the glyphs of sizes[].bits
};
const Data& data();

}  // namespace stym::gemui::fontdata
