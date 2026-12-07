// STYM2149 — pluginui: the application icon as pixels, for the Information box
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The 32 × 32 drawings of packaging/icon, read from icons/app/ in the Assets folder at their first use:
// 0xAARRGGBB colours row by row, 0 for a transparent pixel.
#pragma once
#include "gemui/Color.h"

namespace stym::pluginui::icons {

// A picture of w × h pixels kept for the program's life: `px` holds w × h colours, row by row from the top left.
struct AppIcon {
    int w, h;                // size in pixels
    const gemui::Color* px;  // w × h colours 0xAARRGGBB, never freed
};
// The 32 × 32 icon. MainWindow::showInfo hands it to the Information box (Alert::Spec::picture), each pixel drawn as
// a 2 × 2 square.
const AppIcon& app();
// The STYM2149 Player's (Indus, 06/11/2026 12:12): STYM2149's with a Play badge; PlayerWindow::showInfo.
const AppIcon& playerApp();
// STYM2149 Synth's (Indus, 14/11/2026 21:51): STYM2149's with a keyboard across its bottom; MainWindow::showInfo
// in STYM2149 Synth.
const AppIcon& synthApp();

}  // namespace stym::pluginui::icons
