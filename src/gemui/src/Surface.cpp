// STYM2149 — gemui: framebuffer
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The framebuffer of Surface.h.
#include "gemui/Surface.h"

#include <cstring>

#include <algorithm>

namespace stym::gemui {

Surface::Surface(int width, int height, Color fill) { resize(width, height, fill); }

void Surface::resize(int width, int height, Color fill) {
    w_ = std::max(0, width);
    h_ = std::max(0, height);
    px_.assign(size_t(w_) * size_t(h_), fill);
}

void Surface::copy(const Rect& from, Point d) noexcept {
    const Rect src = from.intersect(bounds()).intersect(bounds().translated(-d.x, -d.y));
    if (src.empty()) return;
    // Rows from the bottom when moving down, so that an overlapping copy reads each row before it is written.
    const size_t n = size_t(src.w) * sizeof(Color);
    for (int k = 0; k < src.h; ++k) {
        const int y = d.y > 0 ? src.bottom() - 1 - k : src.y + k;
        std::memmove(row(y + d.y) + src.x + d.x, row(y) + src.x, n);
    }
}

}  // namespace stym::gemui
