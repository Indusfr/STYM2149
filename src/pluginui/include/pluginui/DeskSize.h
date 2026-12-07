// STYM2149 — pluginui: the size of the editor's desktop
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A whole number of cells of the desktop icons across and down below the GEM menu bar (Indus, 03/11/2026 07:57),
// so that the icons of the last column and row keep about the gap of a cell from the right and bottom edges,
// as on the TOS desktop. Ten columns and twelve rows by default, 1600 × 1176 (Indus, 28/11/2026 05:10; eleven, 1080, before). Settings > Desktop columns and Desktop
// rows choose 8 to 16 columns and 10 to 16 rows. Both sides are multiples of 8, so that the editor at 100 %
// (5/8) and 80 % (1/2) has whole pixels: the cells' height is rounded up.
#pragma once
#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "pluginui/Host.h"

namespace stym::pluginui {

// Size of a desktop of `columns` × `rows` cells of the desktop icons below the GEM menu bar, the height rounded up to a
// multiple of 8.
constexpr int deskWidthFor(int columns) noexcept { return columns * gemui::DeskIcon::kCellW; }
constexpr int deskHeightFor(int rows) noexcept {
    return (gemui::MenuBar::kGemHeight + rows * gemui::DeskIcon::kCellH + 7) / 8 * 8;
}

// Bounds and defaults of the desktop size in cells (Settings > Desktop columns, Desktop rows), and the size in logical
// pixels they give.
struct DeskSize {
    static constexpr int kMinColumns = 8, kMaxColumns = 16, kMinRows = 10, kMaxRows = 16;
    static constexpr int kDefaultColumns = 10, kDefaultRows = 12;  // 12 rows (11 before)
    static constexpr int widthFor(int columns) noexcept { return deskWidthFor(columns); }
    static constexpr int heightFor(int rows) noexcept { return deskHeightFor(rows); }
    // The default desktop, 1600 × 1176 (1600 × 1080 earlier).
    static constexpr int kWidth = deskWidthFor(kDefaultColumns), kHeight = deskHeightFor(kDefaultRows);
    static_assert(deskWidthFor(1) % 8 == 0 && kHeight % 8 == 0,
                  "the editor at 100 % (5/8 of the desktop) in whole pixels");
    // Columns and rows chosen in Settings (preferences "desktopColumns" and "desktopRows"), within their bounds.
    static int preferredColumns(const Host& host);
    static int preferredRows(const Host& host);
};

}  // namespace stym::pluginui
