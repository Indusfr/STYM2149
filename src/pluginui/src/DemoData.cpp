// STYM2149 — pluginui: pictures and colours of the Information box's demo, from the files of assets/infodemo/
// compiled into the program
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The pictures are indexed PNGs whose pixel values are the colour indices (16: transparent; their palette is only for
// viewing them); demo.txt holds the colours, the rasters and the sine table (tools/demo/make_demo_data.py).
#include "pluginui/DemoData.h"

#include <cstdlib>
#include <mutex>
#include <span>
#include <sstream>
#include <string>

#include "stymassets/Assets.h"

namespace stym::pluginui::demo {

// The files of assets/infodemo/ as bytes (InfoDemoFiles.cpp, written by stym_embed_files of cmake/AssetsFolder.cmake).
extern const std::span<const uint8_t> kFileCratePng, kFilePrismPng, kFileStymPng, kFileFontPng, kFileDemoTxt;

namespace {

// The part [x0, x0 + w) of an indexed picture; transparent when the file is not as expected.
Picture cut(const assets::Picture& p, int x0, int w, int h) {
    Picture out{w, h, std::vector<int8_t>(size_t(w * h), -1)};
    if (p.index.empty() || p.h != h || p.w < x0 + w) return out;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int v = p.index[size_t(y * p.w + x0 + x)];
            out.px[size_t(y * w + x)] = int8_t(v < 16 ? v : -1);
        }
    return out;
}

template <size_t N>
void values(std::istringstream& line, std::array<uint16_t, N>& out, int base) {
    for (uint16_t& v : out) {
        std::string t;
        if (!(line >> t)) return;
        v = uint16_t(std::strtoul(t.c_str(), nullptr, base));
    }
}

void load(Data& d) {
    std::istringstream in(std::string(reinterpret_cast<const char*>(kFileDemoTxt.data()), kFileDemoTxt.size()));
    int logo = 0;
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream l(line);
        std::string key;
        l >> key;
        if (key == "chars") {
            l >> d.fontChars;
        } else if (key == "wood") {
            values(l, d.wood, 16);
        } else if (key == "font") {
            values(l, d.fontPalette, 16);
        } else if (key == "logo" && logo < 8) {
            values(l, d.logoPalettes[size_t(logo++)], 16);
        } else if (key == "rasters") {
            values(l, d.rasters, 16);
        } else if (key == "sine") {
            values(l, d.sine, 10);
        }
    }
    d.crate = cut(assets::decodePng(kFileCratePng), 0, 32, 32);
    d.prismLogo = cut(assets::decodePng(kFilePrismPng), 0, 207, 29);
    d.stymLogo = cut(assets::decodePng(kFileStymPng), 0, 255, 29);
    const assets::Picture font = assets::decodePng(kFileFontPng);
    for (size_t i = 0; i < d.fontChars.size(); ++i) d.font.push_back(cut(font, int(i) * 32, 32, 32));
}

}  // namespace

const Data& data() {
    static Data d;
    static std::once_flag once;
    std::call_once(once, [] { load(d); });
    return d;
}

}  // namespace stym::pluginui::demo
