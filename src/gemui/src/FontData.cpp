// STYM2149 — gemui: the GEM fonts read from the BDF files of the Assets folder
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Glyphs taken from EmuTOS (GPL v2 or later, emutos.github.io). Until the
// tables were C++ arrays written by tools/assets/make_assets.py; the same rules now run when the program starts.
#include "gemui/FontData.h"

#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string_view>

#include "stymassets/Assets.h"

namespace stym::gemui::fontdata {

namespace {

// The 8×16 font as the prototype's TrueType font: 1024 units an em, 64 units a pixel of the 8×16 cell.
constexpr int kUpem = 1024, kAscent = 832, kDescent = 192, kAdvance = 512;

struct Glyph {
    char32_t code = 0;
    std::vector<int> rows;  // one value per row, bit (7 - x) = column x
};

struct Bdf {
    int w = 0, h = 0, top = 0;  // cell, and its first row relative to the baseline
    std::vector<Glyph> glyphs;
    std::string error;
};

// A fixed-pitch BDF font: FONTBOUNDINGBOX gives the cell (its yoff the bottom relative to the baseline), every glyph
// fills it (BBX = the cell, DWIDTH = its width), rows in hexadecimal between BITMAP and ENDCHAR.
Bdf readBdf(std::string_view name) {
    Bdf f;
    const std::string text = assets::text(std::string("fonts/") + std::string(name));
    if (text.empty()) {
        f.error = std::string("fonts/") + std::string(name) + " is missing";
        return f;
    }
    std::istringstream in(text);
    std::string line;
    int yoff = 0;
    bool box = false, bitmap = false;
    Glyph g;
    int bbx[4] = {}, dwidth = -1;
    while (std::getline(in, line)) {
        std::istringstream l(line);
        std::string key;
        l >> key;
        if (bitmap) {
            if (key == "ENDCHAR") {
                bitmap = false;
                if (bbx[0] != f.w || bbx[1] != f.h || bbx[2] != 0 || bbx[3] != yoff || dwidth != f.w ||
                    int(g.rows.size()) != f.h) {
                    f.error = std::string(name) + ": every glyph must fill the cell (BBX, DWIDTH, rows)";
                    return f;
                }
                f.glyphs.push_back(g);
            } else {
                const int v = int(std::strtol(key.c_str(), nullptr, 16));
                const int spare = f.w < 8 ? (0x100 >> f.w) - 1 : 0;
                if (v > 0xFF || (v & spare)) {
                    f.error = std::string(name) + ": pixels outside the cell";
                    return f;
                }
                g.rows.push_back(v);
            }
        } else if (key == "FONTBOUNDINGBOX") {
            int x = 0;
            l >> f.w >> f.h >> x >> yoff;
            f.top = -(f.h + yoff);
            box = true;
        } else if (key == "STARTCHAR") {
            g = Glyph();
            dwidth = -1;
        } else if (key == "ENCODING") {
            long c = 0;
            l >> c;
            g.code = char32_t(c);
        } else if (key == "DWIDTH") {
            l >> dwidth;
        } else if (key == "BBX") {
            l >> bbx[0] >> bbx[1] >> bbx[2] >> bbx[3];
        } else if (key == "BITMAP") {
            bitmap = true;
        }
    }
    if (!box) f.error = std::string(name) + ": no FONTBOUNDINGBOX";
    return f;
}

// The characters of FontData.h, in its order: printable ASCII, then U+E001 to U+E008, then the others (any).
bool expectedCodes(const Bdf& f) {
    if (int(f.glyphs.size()) != kGlyphCount) return false;
    for (int i = 0; i < 95 + 8; ++i) {
        const char32_t want = i < 95 ? char32_t(0x20 + i) : char32_t(0xE001 + i - 95);
        if (f.glyphs[size_t(i)].code != want) return false;
    }
    return true;
}

// The rule of tools/gemfont/raster.mjs (bearing kept), as tools/assets/make_assets.py wrote it: each lit pixel
// of the 8×16 cell is a square of 64 units, row r between (12 - r) × 64 and (13 - r) × 64 units above the baseline; a
// pixel is lit when its centre is inside (non-zero rule; a centre on a vertical edge counts as right of it, on a
// horizontal edge as below it). Only the vertical edges matter for a horizontal ray. y downwards, in pixels, the
// baseline at 0. The same operations in the same order as the script, in doubles: the same bits.
void rasterize(const std::vector<int>& rows8x16, int size, double dx, uint16_t* out, int count) {
    const double k = double(size) / kUpem;
    struct Edge {
        double x0, y0, x1, y1;
    };
    std::vector<Edge> edges;
    for (int r = 0; r < int(rows8x16.size()); ++r)
        for (int x = 0; x < 8; ++x)
            if ((rows8x16[size_t(r)] >> (7 - x)) & 1) {
                const int x0 = x * 64, y1 = (13 - r) * 64;
                edges.push_back({x0 * k + dx, -(y1 - 64) * k, x0 * k + dx, -y1 * k});
                edges.push_back({(x0 + 64) * k + dx, -y1 * k, (x0 + 64) * k + dx, -(y1 - 64) * k});
            }
    const int top = -int(std::ceil(kAscent * k));
    // The edges the row's centre line crosses, tested once per row rather than per column (108 to 17 ms at start-up,
    // optimisation review 22/11/2026, O18).
    std::vector<const Edge*> crossing;
    crossing.reserve(edges.size());
    for (int i = 0; i < count; ++i) {
        const double cy = top + i + 0.5;
        crossing.clear();
        for (const Edge& e : edges)
            if (std::min(e.y0, e.y1) < cy && cy <= std::max(e.y0, e.y1)) crossing.push_back(&e);
        uint16_t bits = 0;
        for (int x = 0; x < 16; ++x) {
            const double cx = x + 0.5;
            int winding = 0;
            for (const Edge* ep : crossing) {
                const Edge& e = *ep;
                const double xi = e.x0 + ((cy - e.y0) * (e.x1 - e.x0)) / (e.y1 - e.y0);
                if (xi >= cx) winding += e.y0 > e.y1 ? 1 : -1;
            }
            if (winding) bits |= uint16_t(0x8000 >> x);
        }
        out[i] = bits;
    }
}

void load(Data& d) {
    std::string error;
    // Metrics, from the font's units (exact at every size: 64 units a pixel); the glyphs' storage, blank to start.
    size_t total = 0;
    for (int s = 0; s < kSizeCount; ++s) {
        Size& z = d.sizes[s];
        z.px = 8 + s;
        const double k = double(z.px) / kUpem;
        z.adv64 = kAdvance * z.px * 64 / kUpem;
        z.asc64 = kAscent * z.px * 64 / kUpem;
        z.desc64 = kDescent * z.px * 64 / kUpem;
        z.top = -int(std::ceil(kAscent * k));
        z.rows = int(std::ceil(kDescent * k)) + int(std::ceil(kAscent * k));
        total += size_t(kQuarters) * kGlyphCount * size_t(z.rows);
    }
    d.rows.assign(total, 0);
    size_t at = 0;
    for (Size& z : d.sizes)
        for (int q = 0; q < kQuarters; ++q) {
            z.bits[q] = d.rows.data() + at;
            z.shift[q] = 0;
            at += size_t(kGlyphCount) * size_t(z.rows);
        }

    const Bdf big = readBdf("gem-8x16.bdf");
    if (!big.error.empty()) {
        error = big.error;
    } else if (big.w != 8 || big.h != 16 || big.top != -13 || !expectedCodes(big)) {
        error = "gem-8x16.bdf: an 8 × 16 cell, 13 rows above the baseline and the 151 characters of assets/README.md";
    } else {
        for (int i = 0; i < kFallbackCount; ++i) d.fallbackCodes[i] = big.glyphs[size_t(kFallbackFirst + i)].code;
        for (Size& z : d.sizes)
            for (int q = 0; q < kQuarters; ++q)
                for (int g = 0; g < kGlyphCount; ++g)
                    rasterize(big.glyphs[size_t(g)].rows, z.px, double(q) / kQuarters,
                              const_cast<uint16_t*>(z.bits[q]) + size_t(g) * size_t(z.rows), z.rows);
    }
    const struct {
        const char* file;
        int cell, top;
        uint8_t* out;
    } smalls[] = {{"gem-8x8.bdf", 8, k8x8Top, &d.s8x8[0][0]}, {"gem-6x6.bdf", 6, k6x6Top, &d.s6x6[0][0]}};
    for (const auto& s : smalls) {
        const Bdf f = readBdf(s.file);
        if (!f.error.empty() || f.w != s.cell || f.h != s.cell || f.top != s.top || !expectedCodes(f)) {
            if (error.empty())
                error = !f.error.empty() ? f.error : std::string(s.file) + ": the cell and characters of assets/README.md";
            continue;
        }
        for (int g = 0; g < kGlyphCount; ++g)
            for (int r = 0; r < s.cell; ++r) s.out[g * s.cell + r] = uint8_t(f.glyphs[size_t(g)].rows[size_t(r)]);
    }
    d.ok = error.empty();
    d.error = error;
}

}  // namespace

// Made once, thread-safe, by the first call; the later ones cost a test of the static's guard instead of a call_once
// (every glyph measured or drawn asks for it; optimisation review 22/11/2026, O21).
const Data& data() {
    static Data d;
    static const bool loaded = (load(d), true);  // its guard: a single load, the other threads waiting for it
    (void)loaded;
    return d;
}

}  // namespace stym::gemui::fontdata
