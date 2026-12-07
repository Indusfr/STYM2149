// STYM2149 — pluginui: the Ctrl shortcuts that the user may change
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence: AGPLv3 (see LICENSE).
//
// Indus, 18/11/2026 (Paris), « OK pour les points 1 à 5 et 7 à 9 » (point 4: editable keyboard shortcuts). The Ctrl
// shortcuts of the main window that open a window or start a new project take the letter of a preference each
// ("key.<id>", Options > Settings > Keys); the others keep theirs (undo, redo, select all, copy, cut, paste, quit,
// Shortcuts, and the letters that a window in front takes: ^D, ^F, ^I). A letter is never given to two of them: in
// the Settings menu, the letter of another shortcut swaps the two. The menus, the Shortcuts window and the keys follow
// the letters.
#pragma once
#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace stym::pluginui {

class Host;

enum class Shortcut : int {
    PianoRoll, Tracker, Sequencer, Session, Song, Arpeggiator, Mixer, Modulation, Patches, DrumKit, Instruments,
    MasterFx, TrackFx, SampleEditor, New, kCount
};
inline constexpr int kShortcuts = int(Shortcut::kCount);

struct ShortcutSpec {
    std::string_view id;     // the preference is "key." + id
    std::string_view label;  // the menu entry it opens (English, translated when shown)
    char key;                // its letter by default
};
const std::array<ShortcutSpec, kShortcuts>& shortcutSpecs() noexcept;

// Letters no shortcut of the list may take (those of the fixed shortcuts and of the windows in front).
bool shortcutReserved(char c) noexcept;

class ShortcutKeys {
public:
    ShortcutKeys();  // the letters by default
    // Reads the preferences again: a letter that is not A to Z, reserved, or taken by a shortcut before it in the list
    // leaves that one at its letter by default, or at the first letter free.
    void load(const Host& host);
    char key(Shortcut s) const noexcept { return keys_[size_t(s)]; }
    // "^E", as the menus show it.
    std::string text(Shortcut s) const { return std::string("^") + key(s); }
    std::optional<Shortcut> of(char c) const noexcept;  // the shortcut of an upper-case letter, if any
    // The shortcut whose letter is `c`, other than `s` (which a Settings entry swaps with `s`).
    std::optional<Shortcut> takenBy(char c, Shortcut s) const noexcept;
    // The text of a key of the Shortcuts window: the letter of the shortcut that `label` names, if `key` is its
    // letter by default ("^E" and "Piano Roll"); `key` otherwise.
    std::string helpKey(std::string_view key, std::string_view label) const;

    bool operator==(const ShortcutKeys&) const = default;

private:
    std::array<char, kShortcuts> keys_{};
};

}  // namespace stym::pluginui
