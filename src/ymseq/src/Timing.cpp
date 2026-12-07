// STYM2149 — ymseq: Ticks timing of the sequencer (speed, groove, equivalent tempo)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymseq/Timing.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include "ymseq/Tables.h"

namespace stym::ymseq {

namespace {
// Separators between the values of a groove, also trimmed around a typed speed: space, tab, comma, semicolon.
bool space(char c) noexcept { return c == ' ' || c == '\t' || c == ',' || c == ';'; }

// Whole text as a decimal integer (a leading minus allowed, at most 6 characters once trimmed); nothing otherwise.
std::optional<int> parseInt(std::string_view t) {
    while (!t.empty() && space(t.front())) t.remove_prefix(1);
    while (!t.empty() && space(t.back())) t.remove_suffix(1);
    if (t.empty() || t.size() > 6) return std::nullopt;
    int v = 0;
    const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), v);
    if (ec != std::errc{} || end != t.data() + t.size()) return std::nullopt;
    return v;
}
}  // namespace

std::string grooveText(const GrooveValues& groove, int length) {
    std::string out;
    const int n = std::clamp(length, 1, ymengine::kGrooveSteps);
    for (int i = 0; i < n; ++i) {
        if (i) out += ' ';
        out += std::to_string(groove[size_t(i)]);
    }
    return out;
}

std::optional<int> parseSpeed(std::string_view text) {
    const auto v = parseInt(text);
    if (!v) return std::nullopt;
    return std::clamp(*v, 1, ymengine::kSpeedMax);
}

std::optional<Groove> parseGroove(std::string_view text) {
    Groove g;
    int n = 0;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && space(text[i])) ++i;
        if (i >= text.size()) break;
        size_t j = i;
        while (j < text.size() && !space(text[j])) ++j;
        const auto v = parseInt(text.substr(i, j - i));
        if (!v || n >= ymengine::kGrooveSteps) return std::nullopt;
        g.values[size_t(n++)] = uint8_t(std::clamp(*v, 0, ymengine::kGrooveMax));
        i = j;
    }
    g.length = std::max(n, 1);
    return g;
}

double ticksBpm(double tickHz, int speed, int resolution) noexcept {
    const double spb = kResolutions[size_t(std::clamp(resolution, 0, kResolutionCount - 1))].stepsPerBeat;
    return 60 * tickHz / (std::clamp(speed, 1, ymengine::kSpeedMax) * spb);
}

TicksTempo ticksForBpm(double vblHz, double bpm, int resolution) noexcept {
    TicksTempo t;
    vblHz = std::max(vblHz, 1e-3);
    // The ticks per line at every frame: as many as the tempo asked leaves (a rounding error apart).
    const double lines = ticksBpm(vblHz, 1, resolution) / std::max(bpm, 1e-3);
    t.speed = std::clamp(int(std::floor(lines + 1e-9)), 1, int(ymengine::kSpeedMax));
    // The share of the frames to play then: 1 at most (a tempo faster than one tick per line is not played).
    const double share = std::min(1.0, t.speed / lines);
    double best = 1 - share;  // every frame
    for (int m = 2; m <= ymengine::kFramesOfMax; ++m) {
        const int n = std::clamp(int(std::lround(share * m)), 1, m - 1);
        const double off = std::abs(double(n) / m - share);
        if (off < best - 1e-12) {
            best = off;
            t.played = n;
            t.of = m;
        }
    }
    t.bpm = ticksBpm(t.of ? vblHz * t.played / t.of : vblHz, t.speed, resolution);
    return t;
}

}  // namespace stym::ymseq
