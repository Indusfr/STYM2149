// STYM2149 — pluginui: the application icons, read from icons/app/ in the Assets folder
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The 32 × 32 PNG files of packaging/icon, copied into the Assets folder by cmake/AssetsFolder.cmake.
#include "pluginui/AppIcon.h"

#include <mutex>
#include <vector>

#include "stymassets/Assets.h"

namespace stym::pluginui::icons {

namespace {

// Each icon read once: 0xAARRGGBB colours, 0 for a transparent pixel; 32 × 32 transparent pixels without the file.
struct Loaded {
    std::once_flag once;
    std::vector<gemui::Color> px;
    AppIcon icon{0, 0, nullptr};
};

const AppIcon& load(Loaded& l, const char* path) {
    std::call_once(l.once, [&] {
        const assets::Picture p = assets::png(path);
        const int w = p.w ? p.w : 32, h = p.w ? p.h : 32;
        l.px.assign(size_t(w * h), 0);
        for (int y = 0; y < p.h; ++y)
            for (int x = 0; x < p.w; ++x) {
                const uint32_t c = p.at(x, y);  // 0xRRGGBBAA
                l.px[size_t(y * w + x)] = (c & 0xFF) == 0 ? 0u : (c & 0xFF) << 24 | c >> 8;
            }
        l.icon = AppIcon{w, h, l.px.data()};
    });
    return l.icon;
}

}  // namespace

const AppIcon& app() {
    static Loaded l;
    return load(l, "icons/app/STYM2149-32.png");
}
const AppIcon& playerApp() {
    static Loaded l;
    return load(l, "icons/app/STYM2149Player-32.png");
}
const AppIcon& synthApp() {
    static Loaded l;
    return load(l, "icons/app/STYM2149Synth-32.png");
}

}  // namespace stym::pluginui::icons
