// STYM2149 — gemui: how the GEM elements are drawn
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "gemui/Look.h"

// The process-wide look settings declared in Look.h: plain globals, set and read on the message thread.

namespace stym::gemui {
namespace {
bool gPrototype = false;
Theme gTheme = Theme::St;
}

bool prototypeLook() noexcept { return gPrototype; }
void usePrototypeLook(bool on) noexcept { gPrototype = on; }

Theme theme() noexcept { return gTheme; }
void setTheme(Theme t) noexcept { gTheme = t; }

Color themed(Color c) noexcept {
    // Idempotent: a painter that maps again (frame through fill) keeps the same colour; kPaper stays itself, a white
    // one blue level below kWhite, so that it is not taken for the ST's white.
    if (gTheme != Theme::Falcon) return c == colors::kPaper ? colors::kWhite : c;
    return c == colors::kWhite ? colors::kFace : c;
}

}  // namespace stym::gemui
