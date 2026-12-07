// STYM2149 — plugincore: the grid controller of the Session view, a generic grid of notes
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of GridController.h: pad decoding and the note-on messages that light the pads.
#include "plugincore/GridController.h"

#include <algorithm>

namespace stym::plugin {

GridLayout GridLayout::clamped() const noexcept {
    GridLayout g;
    g.rows = std::clamp(rows, 1, kGridMaxSize);
    g.cols = std::clamp(cols, 1, kGridMaxSize);
    if (notes.size() == size_t(g.pads()) && g.rows == rows && g.cols == cols) {
        g.notes = notes;
        for (int& n : g.notes) n = std::clamp(n, 0, 127);
    } else {
        // From firstNote: at most 128 pads, the rows beyond them dropped (review 22/11/2026, R40: 16 × 16 pads gave
        // the clamp below an empty range and negative notes).
        g.rows = std::min(g.rows, 128 / g.cols);
    }
    g.firstNote = std::clamp(firstNote, 0, std::max(0, 128 - g.rows * g.cols));
    g.channel = std::clamp(channel, 1, 16);
    for (size_t i = 0; i < trackColors.size(); ++i) g.trackColors[i] = std::clamp(trackColors[i], -1, 127);
    g.pulseChannel = std::clamp(pulseChannel, 0, 16);
    g.rgb = rgb;
    for (int& b : g.rgb) b = std::clamp(b, kRgbBlue, 255);
    g.rgbMax = std::clamp(rgbMax, 1, 255);
    for (size_t i = 0; i < colors.size(); ++i) g.colors[i] = std::clamp(colors[i], 0, 127);
    return g;
}

int GridLayout::noteOf(int col, int row) const noexcept {
    if (!notes.empty()) return notes[size_t(row * cols + col)];
    return firstNote + (rows - 1 - row) * cols + col;
}

int GridLayout::padOf(int note) const noexcept {
    if (!notes.empty()) {
        const auto it = std::find(notes.begin(), notes.end(), note);
        return it == notes.end() ? -1 : int(it - notes.begin());
    }
    const int k = note - firstNote;
    if (k < 0 || k >= pads()) return -1;
    return (rows - 1 - k / cols) * cols + k % cols;
}

bool gridDecode(const GridLayout& g, const uint8_t* d, size_t n, int& col, int& row) noexcept {
    if (n < 3 || (d[0] & 0xF0) != 0x90 || d[2] == 0) return false;
    const int p = g.padOf(d[1]);
    if (p < 0) return false;
    col = p % g.cols;
    row = p / g.cols;
    return true;
}

bool gridDecodeOff(const GridLayout& g, const uint8_t* d, size_t n, int& col, int& row) noexcept {
    if (n < 3 || !((d[0] & 0xF0) == 0x80 || ((d[0] & 0xF0) == 0x90 && d[2] == 0))) return false;
    const int p = g.padOf(d[1]);
    if (p < 0) return false;
    col = p % g.cols;
    row = p / g.cols;
    return true;
}

int gridVelocity(const GridLayout& g, GridLight l, bool blinkOn) noexcept {
    switch (l) {
    case GridLight::Clip: return g.colors[1];
    case GridLight::Playing: return g.colors[2];
    case GridLight::Queued: return blinkOn ? g.colors[3] : g.colors[0];
    case GridLight::Stopping: return blinkOn ? g.colors[4] : g.colors[0];
    default: return g.colors[0];
    }
}

int gridVelocity(GridLight l, bool blinkOn) noexcept {
    switch (l) {
    case GridLight::Clip: return 13;
    case GridLight::Playing: return 21;
    case GridLight::Queued: return blinkOn ? 21 : 0;
    case GridLight::Stopping: return blinkOn ? 5 : 0;
    default: return 0;
    }
}

// A clip in its track's colour when the layout gives that colour's velocity: lit in it, playing in it on the pulse
// channel (or `colors` playing without one), waiting to start or to stop blinking between `colors` and it.
std::pair<int, int> gridPadLight(const GridLayout& g, GridLight l, int tint, bool blinkOn) noexcept {
    const int tc = tint >= 1 && tint <= 16 ? g.trackColors[size_t(tint - 1)] : -1;
    if (tc < 0 || l == GridLight::Off) return {g.channel, gridVelocity(g, l, blinkOn)};
    switch (l) {
    case GridLight::Playing:
        return g.pulseChannel > 0 ? std::pair{g.pulseChannel, tc} : std::pair{g.channel, g.colors[2]};
    case GridLight::Queued: return {g.channel, blinkOn ? g.colors[3] : tc};
    case GridLight::Stopping: return {g.channel, blinkOn ? g.colors[4] : tc};
    default: return {g.channel, tc};
    }
}

// A clip dimmed to a quarter in its track's colour (yellow without one), a playing clip at full (green without one),
// a clip waiting to start blinking between both, one waiting to stop between red and dimmed.
uint32_t gridPadRgb(GridLight l, int tint, bool blinkOn) noexcept {
    const uint32_t full = tint >= 1 && tint <= 16 ? kGridTrackRgb[size_t(tint - 1)] : 0;
    const auto dim = [](uint32_t c) { return (c >> 2) & 0x3F3F3F; };
    const uint32_t clip = full ? dim(full) : 0x3C3000;
    const uint32_t playing = full ? full : 0x00FF00;
    switch (l) {
    case GridLight::Clip: return clip;
    case GridLight::Playing: return playing;
    case GridLight::Queued: return blinkOn ? playing : clip;
    case GridLight::Stopping: return blinkOn ? 0xFF0000 : clip;
    default: return 0;
    }
}

namespace {
// The RGB message of the pad at (col, row) in colour c.
GridMessage rgbMessage(const GridLayout& g, int col, int row, uint32_t c) {
    GridMessage m;
    const auto scale = [&](uint32_t v) { return uint8_t((v * uint32_t(g.rgbMax) + 127) / 255); };
    for (const int b : g.rgb) switch (b) {
        case GridLayout::kRgbNote: m.push_back(uint8_t(g.noteOf(col, row))); break;
        case GridLayout::kRgbIndex: m.push_back(uint8_t(row * g.cols + col)); break;
        case GridLayout::kRgbRed: m.push_back(scale((c >> 16) & 0xFF)); break;
        case GridLayout::kRgbGreen: m.push_back(scale((c >> 8) & 0xFF)); break;
        case GridLayout::kRgbBlue: m.push_back(scale(c & 0xFF)); break;
        default: m.push_back(uint8_t(b)); break;
        }
    return m;
}
}  // namespace

std::vector<GridMessage> gridRender(const GridLayout& g, const GridLights& now, bool blinkOn,
                                    const GridLights* before, bool blinkBefore, const GridTints* tints,
                                    const GridTints* tintsBefore) {
    std::vector<GridMessage> out;
    if (!g.rgb.empty()) {
        if (before && before->size() != now.size()) before = nullptr;
        if (tints && tints->size() != now.size()) tints = nullptr;
        if (tintsBefore && (!before || tintsBefore->size() != before->size())) tintsBefore = nullptr;
        for (int r = 0; r < g.rows; ++r)
            for (int c = 0; c < g.cols; ++c) {
                const size_t i = size_t(r * g.cols + c);
                if (i >= now.size()) return out;
                const uint32_t col = gridPadRgb(now[i], tints ? (*tints)[i] : 0, blinkOn);
                if (before && gridPadRgb((*before)[i], tintsBefore ? (*tintsBefore)[i] : 0, blinkBefore) == col)
                    continue;
                out.push_back(rgbMessage(g, c, r, col));
            }
        return out;
    }
    if (before && before->size() != now.size()) before = nullptr;
    if (tints && tints->size() != now.size()) tints = nullptr;
    if (tintsBefore && (!before || tintsBefore->size() != before->size())) tintsBefore = nullptr;
    for (int r = 0; r < g.rows; ++r)
        for (int c = 0; c < g.cols; ++c) {
            const size_t i = size_t(r * g.cols + c);
            if (i >= now.size()) return out;
            const auto [ch, v] = gridPadLight(g, now[i], tints ? (*tints)[i] : 0, blinkOn);
            if (before && gridPadLight(g, (*before)[i], tintsBefore ? (*tintsBefore)[i] : 0, blinkBefore) ==
                              std::pair{ch, v})
                continue;
            out.push_back({uint8_t(0x90 | (ch - 1)), uint8_t(g.noteOf(c, r)), uint8_t(v)});
        }
    return out;
}

std::vector<GridMessage> gridOff(const GridLayout& g) {
    return gridRender(g, GridLights(size_t(g.pads()), GridLight::Off), false, nullptr, false);
}

}  // namespace stym::plugin
