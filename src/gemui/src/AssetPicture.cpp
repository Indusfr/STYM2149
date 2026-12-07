// STYM2149 — gemui: the pictures of the Assets folder
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "gemui/AssetPicture.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>

#include "stymassets/Assets.h"

namespace stym::gemui {

std::vector<std::string> assetRows(std::string_view relative, int w, int h, bool white) {
    const assets::Picture p = assets::png(relative);
    if (p.w == 0 || (w > 0 && p.w != w) || (h > 0 && p.h != h)) return {};
    std::vector<std::string> rows(size_t(p.h), std::string(size_t(p.w), '.'));
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
            const uint32_t c = p.at(x, y);
            if ((c & 0xFF) == 0) continue;  // transparent
            if (c == 0x000000FFu) {
                rows[size_t(y)][size_t(x)] = '#';
            } else if (c == 0xFFFFFFFFu && white) {
                rows[size_t(y)][size_t(x)] = 'o';
            } else {
                return {};  // neither transparent, black nor white: the GEM look is monochrome
            }
        }
    return rows;
}

namespace {

// Length of the decimal « -?[0-9]+\.[0-9]+ » at s[i], 0 when there is none: the vertices of an outline's paths, read
// by hand where a std::regex took 0.3 ms at the first paint (optimisation review 22/11/2026, O22; the same matches,
// the leftmost first, then from the end of the one found).
size_t decimalAt(std::string_view s, size_t i) noexcept {
    const size_t from = i;
    if (i < s.size() && s[i] == '-') ++i;
    const auto digits = [&] {
        const size_t b = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        return i > b;
    };
    if (!digits() || i >= s.size() || s[i] != '.') return 0;
    ++i;
    return digits() ? i - from : 0;
}

}  // namespace

const Bitmap& AssetBitmap::bitmap() const {
    std::call_once(once_, [this] {
        // A cursor's ink: its black only, white allowed in the file (the mask's outline).
        const std::string_view lit(lit_);
        const std::vector<std::string> rows = assetRows(path_, w_, h_, true);
        const int per = (w_ + 7) / 8;
        bits_.assign(size_t(per * h_), 0);
        for (int y = 0; y < int(rows.size()); ++y)
            for (int x = 0; x < w_; ++x)
                if (lit.find(rows[size_t(y)][size_t(x)]) != std::string_view::npos)
                    bits_[size_t(y * per + x / 8)] |= uint8_t(0x80 >> (x % 8));
        bitmap_ = Bitmap{w_, h_, bits_.data(), nullptr};
        if (outlinePath_) {
            // Each <path d="..."> one polygon: its vertices « x,y » with a decimal point (M and L between them).
            const std::string svg = assets::text(outlinePath_);
            constexpr std::string_view open = "<path d=\"";
            for (size_t at = svg.find(open); at != std::string::npos;) {
                const size_t b = at + open.size(), e = svg.find('"', b);
                if (e == std::string::npos) break;
                const std::string_view d(svg.data() + b, e - b);
                for (size_t i = 0; i < d.size();) {
                    const size_t x = decimalAt(d, i);
                    const size_t y = x && i + x < d.size() && d[i + x] == ',' ? decimalAt(d, i + x + 1) : 0;
                    if (!y) {
                        ++i;
                        continue;
                    }
                    xy_.push_back(std::strtof(std::string(d.substr(i, x)).c_str(), nullptr));
                    xy_.push_back(std::strtof(std::string(d.substr(i + x + 1, y)).c_str(), nullptr));
                    i += x + 1 + y;
                }
                ends_.push_back(uint16_t(xy_.size() / 2));
                at = svg.find(open, e + 1);
            }
            if (!ends_.empty()) {
                outline_ = Outline{xy_, ends_};
                bitmap_.outline = &outline_;
            }
        }
    });
    return bitmap_;
}

const AssetImage::Pixels& AssetImage::load() const {
    std::call_once(once_, [this] {
        const assets::Picture pic = assets::png(path_);
        pixels_.w = pic.w;
        pixels_.h = pic.h;
        pixels_.px.resize(size_t(pic.w) * size_t(pic.h));
        for (int y = 0; y < pic.h; ++y)
            for (int x = 0; x < pic.w; ++x) pixels_.px[size_t(y * pic.w + x)] = 0xFF000000u | (pic.at(x, y) >> 8);
    });
    return pixels_;
}

void drawAnchored(Painter& p, const Rect& dst, const AssetImage& img, const Rect& src, int right, int bottom) {
    if (dst.w <= 0 || dst.h <= 0 || src.w <= 0 || src.h <= 0 || src.right() > img.w() || src.bottom() > img.h() ||
        src.x < 0 || src.y < 0)
        return;
    right = std::clamp(right, 0, src.w - 1);
    bottom = std::clamp(bottom, 0, src.h - 1);
    // The column (row) of src for each one of dst: from the left (top) up to the margin, then the margin's own.
    auto from = [](int d, int dn, int sn, int margin) {
        return d >= dn - margin ? sn - (dn - d) : std::min(d, sn - margin - 1);
    };
    thread_local std::vector<Color> px;  // the message thread's: no allocation once it is large enough
    px.resize(size_t(dst.w) * size_t(dst.h));
    const Color* in = img.px();
    for (int y = 0; y < dst.h; ++y) {
        const int sy = src.y + std::max(0, from(y, dst.h, src.h, bottom));
        const Color* row = in + size_t(sy) * size_t(img.w()) + size_t(src.x);
        Color* out = px.data() + size_t(y) * size_t(dst.w);
        for (int x = 0; x < dst.w; ++x) out[x] = row[std::max(0, from(x, dst.w, src.w, right))];
    }
    p.image(dst, px.data(), dst.w, dst.h);
}

}  // namespace stym::gemui
