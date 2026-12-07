// STYM2149 — gemui: the images of GEM's alerts, drawn by Indus, read from icons/alerts/ in the Assets
// folder at their first use
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "gemui/AlertIcons.h"

#include <mutex>
#include <string>
#include <vector>

#include "gemui/AssetPicture.h"

namespace stym::gemui {

namespace {

// '#' black, 'o' white, '.' transparent; all transparent without the file.
struct Icon {
    std::once_flag once;
    std::vector<std::string> rows;
    std::array<const char*, kAlertIconSize> ptrs{};
};

const std::array<const char*, kAlertIconSize>* load(Icon& icon, const char* path) {
    std::call_once(icon.once, [&] {
        icon.rows = assetRows(path, kAlertIconSize, kAlertIconSize);
        if (icon.rows.empty()) icon.rows.assign(kAlertIconSize, std::string(kAlertIconSize, '.'));
        for (int y = 0; y < kAlertIconSize; ++y) icon.ptrs[size_t(y)] = icon.rows[size_t(y)].c_str();
    });
    return &icon.ptrs;
}

}  // namespace

const std::array<const char*, kAlertIconSize>* alertIconRows(AlertIcon icon) noexcept {
    static Icon note, question, stop;
    switch (icon) {
    case AlertIcon::Note: return load(note, "icons/alerts/note.png");
    case AlertIcon::Question: return load(question, "icons/alerts/question.png");
    case AlertIcon::Stop: return load(stop, "icons/alerts/stop.png");
    case AlertIcon::None: break;
    }
    return nullptr;
}

}  // namespace stym::gemui
