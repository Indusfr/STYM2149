// STYM2149 — gemui: the images of GEM's alerts, drawn by Indus
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The note (!), the question (?) and the stop sign of form_alert, 32 × 32, drawn by Indus in the manner of the
// Atari TOS (Neochrome file ICONS.NEO, 10/11/2026): '#' black, 'o' white, '.' transparent.
#pragma once
#include <array>

#include "gemui/Alert.h"

namespace stym::gemui {

inline constexpr int kAlertIconSize = 32;
// The rows of the image of `icon` (None: nullptr).
const std::array<const char*, kAlertIconSize>* alertIconRows(AlertIcon icon) noexcept;

}  // namespace stym::gemui
