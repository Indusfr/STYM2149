// STYM2149 — gemui: the pictures of the Assets folder
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The icons of the interface are PNG files of the Assets folder (assets/README.md): black (#000000), white (#FFFFFF)
// and transparent pixels only, read when first drawn. The keys and wheels of the keyboards are colour pictures
// (AssetImage).
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Painter.h"

namespace stym::gemui {

// One string per row: '#' black, 'o' white, '.' transparent; empty when the file is missing, is not w × h (when they
// are given, > 0) or has another colour (or white when `white` is false).
std::vector<std::string> assetRows(std::string_view relative, int w = 0, int h = 0, bool white = true);

// A picture whose bits are read from the Assets folder at its first use: `bitmap` stays valid for the program's life.
// For the icons named by the code (pluginui/IconData.h): their sizes are fixed, the file only gives the pixels. With
// `outline`, an SVG file of the Assets folder whose paths (absolute coordinates « x,y », one polygon per <path>) give
// the Bitmap's outline, filled by a painter at another scale (the Atari logo).
class AssetBitmap {
public:
    AssetBitmap(const char* relative, int w, int h, const char* lit = "#", const char* outline = nullptr) noexcept
        : path_(relative), lit_(lit), outlinePath_(outline), w_(w), h_(h) {}
    AssetBitmap(const AssetBitmap&) = delete;
    AssetBitmap& operator=(const AssetBitmap&) = delete;
    const Bitmap& bitmap() const;
    operator const Bitmap&() const { return bitmap(); }  // NOLINT: drawn where a Bitmap is expected
    int w() const noexcept { return w_; }
    int h() const noexcept { return h_; }

private:
    const char* path_;
    const char* lit_;
    const char* outlinePath_;
    int w_, h_;
    mutable std::once_flag once_;
    mutable std::vector<uint8_t> bits_;
    mutable Bitmap bitmap_;
    mutable std::vector<float> xy_;
    mutable std::vector<uint16_t> ends_;
    mutable Outline outline_;
};

// A colour picture of the Assets folder, read at its first use (the keys of the keyboards and the frames of
// their wheels, Indus 04/12/2026). Opaque: its alpha is ignored. Empty (0 × 0) when the file is missing or not a PNG.
class AssetImage {
public:
    explicit AssetImage(const char* relative) noexcept : path_(relative) {}
    AssetImage(const AssetImage&) = delete;
    AssetImage& operator=(const AssetImage&) = delete;
    int w() const { return load().w; }
    int h() const { return load().h; }
    const Color* px() const { return load().px.data(); }  // row after row

private:
    struct Pixels {
        int w = 0, h = 0;
        std::vector<Color> px;
    };
    const Pixels& load() const;
    const char* path_;
    mutable std::once_flag once_;
    mutable Pixels pixels_;
};

// The part `src` of `img` drawn into `dst`, anchored at its top left corner: the last `right` columns and
// `bottom` rows of dst take those of src, the others src's first ones, so that a key narrower or shorter than its
// picture keeps its edges and its patterns stay where the drawing code put them (the hatching and the halftone start
// at the key's corner). A dst wider (taller) than src repeats src's column (row) before its margin. Nothing drawn
// while the picture is missing.
void drawAnchored(Painter& p, const Rect& dst, const AssetImage& img, const Rect& src, int right, int bottom);

}  // namespace stym::gemui
