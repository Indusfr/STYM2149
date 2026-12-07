// STYM2149 — pluginui: the Ctrl shortcuts that the user may change
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence: AGPLv3 (see LICENSE).
#include "pluginui/Shortcuts.h"

#include "pluginui/Host.h"

#include <cctype>

namespace stym::pluginui {

const std::array<ShortcutSpec, kShortcuts>& shortcutSpecs() noexcept {
    // In the order of Shortcut; the letters of the menus earlier.
    static constexpr std::array<ShortcutSpec, kShortcuts> kSpecs = {{{"pianoRoll", "Piano Roll", 'E'},
                                                                    {"tracker", "Tracker", 'L'},
                                                                    {"sequencer", "Sequencer", 'H'},
                                                                    {"session", "Session", 'W'},
                                                                    {"song", "Song", 'G'},
                                                                    {"arpeggiator", "Arpeggiator", 'B'},
                                                                    {"mixer", "Mixer", 'M'},
                                                                    {"modulation", "Modulation", 'R'},
                                                                    {"patches", "Patches", 'P'},
                                                                    {"drumKit", "Drum kit", 'K'},
                                                                    {"instruments", "Instruments", 'T'},
                                                                    {"masterFx", "Master FX", 'U'},
                                                                    {"trackFx", "Track FX", 'J'},
                                                                    {"sampleEditor", "Sample editor", 'O'},
                                                                    {"new", "New", 'N'}}};
    return kSpecs;
}

bool shortcutReserved(char c) noexcept {
    // ^A ^C ^V ^X (the grids), ^Z ^Y (undo, redo), ^Q (quit), ^D ^F ^I (the Tracker in front).
    switch (c) {
    case 'A': case 'C': case 'V': case 'X': case 'Z': case 'Y': case 'Q': case 'D': case 'F': case 'I': return true;
    default: return false;
    }
}

ShortcutKeys::ShortcutKeys() {
    for (int i = 0; i < kShortcuts; ++i) keys_[size_t(i)] = shortcutSpecs()[size_t(i)].key;
}

void ShortcutKeys::load(const Host& host) {
    std::array<bool, 26> used{};
    auto free = [&used](char c) { return c >= 'A' && c <= 'Z' && !shortcutReserved(c) && !used[size_t(c - 'A')]; };
    std::array<char, kShortcuts> want{};
    for (int i = 0; i < kShortcuts; ++i) {
        const ShortcutSpec& s = shortcutSpecs()[size_t(i)];
        const std::string v = host.preference(std::string("key.") + std::string(s.id), std::string(1, s.key));
        char c = v.size() == 1 ? v[0] : s.key;
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
        want[size_t(i)] = c;
    }
    for (int i = 0; i < kShortcuts; ++i) {
        char c = want[size_t(i)];
        if (!free(c)) c = shortcutSpecs()[size_t(i)].key;
        if (!free(c))
            for (char k = 'A'; k <= 'Z'; ++k)
                if (free(k)) {
                    c = k;
                    break;
                }
        keys_[size_t(i)] = c;
        if (c >= 'A' && c <= 'Z') used[size_t(c - 'A')] = true;
    }
}

std::optional<Shortcut> ShortcutKeys::of(char c) const noexcept {
    for (int i = 0; i < kShortcuts; ++i)
        if (keys_[size_t(i)] == c) return Shortcut(i);
    return std::nullopt;
}

std::optional<Shortcut> ShortcutKeys::takenBy(char c, Shortcut s) const noexcept {
    const std::optional<Shortcut> t = of(c);
    if (t && *t != s) return t;
    return std::nullopt;
}

std::string ShortcutKeys::helpKey(std::string_view key, std::string_view label) const {
    for (int i = 0; i < kShortcuts; ++i) {
        const ShortcutSpec& s = shortcutSpecs()[size_t(i)];
        if (key.size() != 2 || key[0] != '^' || key[1] != s.key || label.size() < s.label.size()) continue;
        bool same = true;  // ("new project" for New)
        for (size_t k = 0; k < s.label.size() && same; ++k)
            same = std::tolower((unsigned char)label[k]) == std::tolower((unsigned char)s.label[k]);
        if (same)
            return text(Shortcut(i));
    }
    return std::string(key);
}

}  // namespace stym::pluginui
