// STYM2149 — pluginui: pictures and colours of the Information box's demo, from ST BLIX
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Written by tools/demo/make_demo_data.py into assets/infodemo/ from the files of ST BLIX that Indus gave for the demo
// on 29/10/2026: the wooden crate of its background, its PRISM logo, the 32 × 32 font, its palettes, rasters and sine
// table; compiled into the program and decoded at their first use (Indus, 20/11/2026 21:28). Colours are Atari palette words: 3 bits per
// component, the STE's fourth (its lowest) in bit 3 of each nibble.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace stym::pluginui::demo {

struct Picture {
    int w = 0, h = 0;
    std::vector<int8_t> px;  // colour index of each pixel, row after row, -1 where it is transparent

    // Colour index of a pixel inside the picture, -1 where it is transparent.
    int at(int x, int y) const noexcept { return px[size_t(y * w + x)]; }
};

// What the demo draws, decoded once (thread-safe) from the files of assets/infodemo/ compiled in. A wrong file leaves
// its pictures transparent and its colours black, at the sizes below.
struct Data {
    Picture crate;      // 32 × 32, in wood
    Picture prismLogo;  // 207 × 29, in a logo palette
    Picture stymLogo;   // 255 × 29, in a logo palette
    std::string fontChars;           // the characters of the font, in the order of `font`
    std::vector<Picture> font;       // 32 × 32 each, in fontPalette
    std::array<uint16_t, 16> wood{};
    std::array<uint16_t, 16> fontPalette{};
    std::array<std::array<uint16_t, 16>, 8> logoPalettes{};
    std::array<uint16_t, 512> rasters{};
    std::array<uint16_t, 360> sine{};  // sin(i°) × 16384 + 16384
};
const Data& data();

}  // namespace stym::pluginui::demo
