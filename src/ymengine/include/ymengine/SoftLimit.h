// STYM2149 — ymengine: the Soft Clip of the outputs
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#pragma once

#include <cmath>
#include <cstdint>

namespace stym::ymengine {

// Soft Clip (moved to the very end, Indus 18/12/2026 03:10: « Je veux le véritable son du ST en sortie
// du Master »): a protection, not a sound. Linear up to −1 dBFS, then a tanh knee that tends to full scale, with the
// same slope at the knee. A real ST's YM at the Master's 100 % and the Output's 70 % never reaches it: the only
// compression left in its sound is the chip's measured mixing table.
inline constexpr float kSoftKnee = 0.89125094f;  // −1 dBFS

inline float softLimit(float x) noexcept {
    const float a = std::fabs(x);
    if (a <= kSoftKnee) return x;
    constexpr float r = 1.0f - kSoftKnee;
    return std::copysign(kSoftKnee + r * std::tanh((a - kSoftKnee) / r), x);
}

inline void softLimit(float* x, uint32_t n) noexcept {
    if (!x) return;
    for (uint32_t i = 0; i < n; ++i) x[i] = softLimit(x[i]);
}

}  // namespace stym::ymengine
