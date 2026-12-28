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
    g.rgbBatch = std::clamp(rgbBatch, 0, 32);
    g.rgbBatchMax = std::clamp(rgbBatchMax, 1, 106);
    g.rgbBatchLength = rgbBatch >= 2 && rgbBatchLength >= 1 && rgbBatchLength + 2 <= g.rgbBatch ? rgbBatchLength : -1;
    for (size_t i = 0; i < colors.size(); ++i) g.colors[i] = std::clamp(colors[i], i < 5 ? 0 : -1, 127);
    for (size_t i = 0; i < rgbColors.size(); ++i) g.rgbColors[i] = rgbColors[i] & 0xFFFFFF;
    g.buttons = buttons;
    g.linesTrack = linesTrack;
    if (!g.notes.empty() && index.size() == g.notes.size()) g.index = index;  // a grid turned a quarter
    return g;
}

bool GridButtons::any() const noexcept {
    return !scenes.empty() || !tracks.empty() ||
           std::any_of(keys.begin(), keys.end(), [](const GridKey& k) { return k.valid(); });
}

const char* gridButtonName(GridButton b) noexcept {
    switch (b) {
    case GridButton::Stop: return "stop";
    case GridButton::Mute: return "mute";
    case GridButton::Solo: return "solo";
    case GridButton::Arm: return "arm";
    case GridButton::Volume: return "volume";
    case GridButton::Pan: return "pan";
    case GridButton::Sends: return "sends";
    case GridButton::Shift: return "shift";
    case GridButton::Session: return "session";
    case GridButton::Delete: return "delete";
    case GridButton::Duplicate: return "duplicate";
    case GridButton::Quantize: return "quantize";
    case GridButton::Record: return "record";
    case GridButton::StopAll: return "stopAll";
    case GridButton::Mixer: return "mixer";
    case GridButton::Device: return "device";
    case GridButton::Projects: return "projects";
    case GridButton::Alt: return "alt";
    default: return nullptr;
    }
}

GridButtonHit gridButtonDecode(const GridLayout& g, const uint8_t* d, size_t n) noexcept {
    GridButtonHit h;
    if (n < 3 || !g.buttons.any()) return h;
    const int st = d[0] & 0xF0;
    GridKey k;
    if (st == 0x90 || st == 0x80) k = {1, uint8_t(d[1] & 0x7F)};
    else if (st == 0xB0) k = {2, uint8_t(d[1] & 0x7F)};
    else return h;
    const bool press = st != 0x80 && d[2] != 0;
    const GridButtons& b = g.buttons;
    for (size_t i = 0; i < b.scenes.size(); ++i)
        if (b.scenes[i] == k) return {GridButton::Scene, int(i), press};
    for (size_t i = 0; i < b.tracks.size(); ++i)
        if (b.tracks[i] == k) return {GridButton::Track, int(i), press};
    for (size_t i = size_t(GridButton::Stop); i < b.keys.size(); ++i)
        if (b.keys[i].valid() && b.keys[i] == k) return {GridButton(i), 0, press};
    return h;
}

GridLayout GridLayout::transposed() const {
    GridLayout t = *this;
    t.rows = cols;
    t.cols = rows;
    t.notes.assign(size_t(pads()), 0);
    t.index.assign(size_t(pads()), 0);
    for (int r = 0; r < t.rows; ++r)
        for (int c = 0; c < t.cols; ++c) {
            t.notes[size_t(r * t.cols + c)] = noteOf(r, c);
            t.index[size_t(r * t.cols + c)] = indexOf(r, c);
        }
    std::swap(t.buttons.scenes, t.buttons.tracks);
    return t;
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
    // Waiting for the next loop: green by turns with the clip's light (Indus, 11/12/2026 11:16, red
    // before), the clips playing pulsing at the tempo; waiting to stop, red by turns with dark.
    case GridLight::Queued: return blinkOn ? g.colors[3] : g.colors[1];
    case GridLight::Stopping: return blinkOn ? g.colors[4] : g.colors[0];
    // Recording: red by turns with the playing light; waiting to record, red.
    case GridLight::Recording: return blinkOn ? g.recColor() : g.colors[2];
    case GridLight::RecQueued: return g.recQueuedColor();
    case GridLight::Held: return g.heldColor();
    default: return g.colors[0];
    }
}

int gridVelocity(GridLight l, bool blinkOn) noexcept {
    switch (l) {
    case GridLight::Clip: return 13;
    case GridLight::Playing: return 21;
    case GridLight::Queued: return blinkOn ? 21 : 13;  // green by turns with the clip's yellow
    case GridLight::Stopping: return blinkOn ? 5 : 0;
    case GridLight::Recording: return blinkOn ? 5 : 21;
    case GridLight::RecQueued: return 5;
    case GridLight::Held: return 15;  // dim yellow
    default: return 0;
    }
}

// A clip in its track's colour when the layout gives that colour's velocity: lit in it, playing in it on the pulse
// channel (without one, it then dark), waiting to start or to stop blinking between `colors` and it.
std::pair<int, int> gridPadLight(const GridLayout& g, GridLight l, int tint, bool blinkOn, int pulse) noexcept {
    const int tc = tint >= 1 && tint <= 16 ? g.trackColors[size_t(tint - 1)] : -1;
    const bool low = l == GridLight::Playing && g.pulseChannel <= 0 && pulse >= kGridPulses / 2;
    // A clip of a track without a colour pulses too on the pulse channel (review of 10/12/2026).
    if (tc < 0 && l == GridLight::Playing && g.pulseChannel > 0) return {g.pulseChannel, g.colors[2]};
    // Without a pulse channel, a clip playing is its colour then dark at the tempo, apart from one waiting to start,
    // its colour then green (Indus, 26/12/2026 14:12, on the Exquis both blinked green).
    // A clip without a colour there, and the line or step played in the Tracker, the Sequencer and the Piano Roll:
    // green then dark (Indus, 26/12/2026 14:32, « vert/rien »); on a layout without track colours, green then
    // yellow as before.
    if (tc < 0 && l == GridLight::Playing && std::any_of(g.trackColors.begin(), g.trackColors.end(), [](int c) { return c >= 0; }))
        return {g.channel, gridVelocity(g, low ? GridLight::Off : GridLight::Playing, blinkOn)};
    if (tc < 0 || l == GridLight::Off)
        return {g.channel, gridVelocity(g, low ? GridLight::Clip : l, blinkOn)};
    switch (l) {
    case GridLight::Playing:
        return g.pulseChannel > 0 ? std::pair{g.pulseChannel, tc} : std::pair{g.channel, low ? g.colors[0] : tc};
    case GridLight::Queued: return {g.channel, blinkOn ? g.colors[3] : tc};  // green by default
    case GridLight::Stopping: return {g.channel, blinkOn ? g.colors[4] : g.colors[0]};  // red, then dark
    // Recording: red on the beat's first half, its colour on the second; waiting to record, red.
    case GridLight::Recording: return {g.channel, pulse < kGridPulses / 2 ? g.recColor() : tc};
    case GridLight::RecQueued: return {g.channel, g.recQueuedColor()};
    case GridLight::Held: return {g.channel, g.heldColor()};
    default: return {g.channel, tc};
    }
}

// A clip at full in its track's colour (yellow without one), a playing clip pulsing from full at the beat down to a
// quarter (green without one; Indus, 11/12/2026 10:48, « la luminosité pour les pads correspondant aux patterns
// allumés doit être à 100 %. Le clignotement des patterns en train d'être joué va de 25 % à 100 % »), a clip waiting to
// start blinking between green and its colour, one waiting to stop between red and dark.
uint32_t gridPadRgb(GridLight l, int tint, bool blinkOn, int pulse) noexcept {
    static const GridLayout byDefault;
    return gridPadRgb(byDefault, l, tint, blinkOn, pulse);
}

// The colours from the layout's table, kGridRgbDefaults unless its file gives others.
uint32_t gridPadRgb(const GridLayout& g, GridLight l, int tint, bool blinkOn, int pulse) noexcept {
    const auto rgb = [&](GridRgb k) { return g.rgbColors[size_t(k)]; };
    const uint32_t full = tint >= 1 && tint <= 16 ? kGridTrackRgb[size_t(tint - 1)] : 0;
    const uint32_t clip = full ? full : rgb(GridRgb::Clip);
    const uint32_t playing = full ? full : rgb(GridRgb::Playing);
    const auto quarter = [](uint32_t c) { return (c >> 2) & 0x3F3F3F; };
    // From `a` at the beat to `b` in the middle of the beat and back, by even steps.
    const auto between = [&](uint32_t a, uint32_t b) {
        const int k = gridPulseDepth(pulse), half = kGridPulses / 2;
        uint32_t out = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            const int x = int(a >> sh & 0xFF), y = int(b >> sh & 0xFF);
            out |= uint32_t(x + (y - x) * k / half) << sh;
        }
        return out;
    };
    const auto pulsed = [&](uint32_t c) { return between(c, 0); };  // full at the beat, dark in its middle
    switch (l) {
    case GridLight::Clip: return clip;
    case GridLight::Playing: return pulsed(playing);
    // Waiting to start: green by turns with the clip's colour; waiting to stop: red by turns with dark.
    case GridLight::Queued: return blinkOn ? rgb(GridRgb::Queued) : clip;
    case GridLight::Stopping: return blinkOn ? rgb(GridRgb::Stopping) : 0;
    // Recording (Indus, 12/12/2026 10:26, « un clip qui enregistre pulse entre le rouge et sa couleur »): red
    // at the beat, its colour in the middle of the beat, red again; waiting to record: red, steady (the red
    // blink is a stop's).
    case GridLight::Recording: return between(rgb(GridRgb::Recording), playing);
    case GridLight::RecQueued: return rgb(GridRgb::Recording);
    case GridLight::Held: return quarter(clip);  // a note's held step, a quarter of its start
    default: return 0;
    }
}

namespace {
// The velocity of a button's light: dimmed (buttons.dim) not active, lit in its colour (buttons.on, the track
// colour's velocity, or the layout's playing), the waiting ones blinking.
int buttonVelocity(const GridLayout& g, GridLight l, int tint, bool blink) noexcept {
    const int tc = g.buttons.on >= 0 ? g.buttons.on : tint >= 1 && tint <= 16 ? g.trackColors[size_t(tint - 1)] : -1;
    switch (l) {
    case GridLight::Clip: return g.buttons.dim;
    case GridLight::Playing: return tc >= 0 ? tc : g.colors[2];
    case GridLight::Queued: return blink ? (g.buttons.on >= 0 ? g.buttons.on : g.colors[3]) : g.buttons.dim;
    case GridLight::Stopping: return blink ? (g.buttons.on >= 0 ? g.buttons.on : g.colors[4]) : g.colors[0];
    case GridLight::RecQueued: return blink ? (g.buttons.on >= 0 ? g.buttons.on : g.recQueuedColor()) : g.colors[0];
    case GridLight::Recording: return g.recColor();
    default: return g.colors[0];
    }
}
}  // namespace

GridColor gridLightColor(const GridLayout& g, GridLight l, int tint, bool blinkOn, int pulse, bool button) noexcept {
    GridColor c;
    if (button) {
        c.channel = g.channel;
        c.velocity = std::clamp(buttonVelocity(g, l, tint, blinkOn), 0, 127);
        // A button not active white at full (Indus, 11/12/2026 11:56, every button at 100 %), active in its
        // colour, never pulsing.
        c.rgb = l == GridLight::Clip ? g.rgbColors[size_t(GridRgb::Button)] : gridPadRgb(g, l, tint, blinkOn);
        return c;
    }
    const auto [ch, v] = gridPadLight(g, l, tint, blinkOn, pulse);
    c.channel = ch;
    c.velocity = std::clamp(v, 0, 127);
    c.rgb = gridPadRgb(g, l, tint, blinkOn, pulse);
    return c;
}

namespace {
// The RGB message of the pad at (col, row) in colour c; col -1: a button, `row` its number.
GridMessage rgbMessage(const GridLayout& g, int col, int row, uint32_t c) {
    GridMessage m;
    const auto scale = [&](uint32_t v) { return uint8_t((v * uint32_t(g.rgbMax) + 127) / 255); };
    for (const int b : g.rgb) switch (b) {
        case GridLayout::kRgbNote: m.push_back(uint8_t(col < 0 ? row : g.noteOf(col, row))); break;
        case GridLayout::kRgbIndex: m.push_back(uint8_t(col < 0 ? row : g.indexOf(col, row))); break;
        case GridLayout::kRgbRed: m.push_back(scale((c >> 16) & 0xFF)); break;
        case GridLayout::kRgbGreen: m.push_back(scale((c >> 8) & 0xFF)); break;
        case GridLayout::kRgbBlue: m.push_back(scale(c & 0xFF)); break;
        default: m.push_back(uint8_t(b)); break;
        }
    return m;
}
}  // namespace

std::vector<GridMessage> gridBatch(const GridLayout& g, std::vector<GridMessage> msgs) {
    const size_t k = size_t(std::max(0, g.rgbBatch));
    if (k < 2 || msgs.size() < 2) return msgs;
    const auto fits = [k](const GridMessage& m) { return m.size() > k + 1 && m[0] == 0xF0 && m.back() == 0xF7; };
    std::vector<GridMessage> out;
    out.reserve(msgs.size());
    int in = 0;  // colours in out.back(), 0: none to add to
    for (GridMessage& m : msgs) {
        if (!fits(m)) {
            out.push_back(std::move(m));
            in = 0;
            continue;
        }
        GridMessage& last = out.empty() ? m : out.back();
        const auto shared = [&] {  // the bytes they share, the length's aside (rewritten each time)
            for (size_t i = 0; i < k; ++i)
                if (m[i] != last[i] && (g.rgbBatchLength < 0 || (i != size_t(g.rgbBatchLength) && i != size_t(g.rgbBatchLength) + 1)))
                    return false;
            return true;
        };
        if (in > 0 && in < g.rgbBatchMax && shared()) {
            last.pop_back();  // its F7
            last.insert(last.end(), m.begin() + std::ptrdiff_t(k), m.end());
            ++in;
            if (const int at = g.rgbBatchLength; at >= 1) {  // the length it gives written again (O1)
                const size_t n = last.size() - size_t(at) - 3;  // after the two bytes, up to the F7 left out
                last[size_t(at)] = uint8_t(n >> 7 & 0x7F);
                last[size_t(at) + 1] = uint8_t(n & 0x7F);
            }
        } else {
            out.push_back(std::move(m));
            in = 1;
        }
    }
    return out;
}

std::vector<GridMessage> gridRender(const GridLayout& g, const GridLights& now, bool blinkOn,
                                    const GridLights* before, bool blinkBefore, const GridTints* tints,
                                    const GridTints* tintsBefore, int pulse, int pulseBefore) {
    std::vector<GridMessage> out;
    if (!g.rgb.empty()) {
        if (before && before->size() != now.size()) before = nullptr;
        if (tints && tints->size() != now.size()) tints = nullptr;
        if (tintsBefore && (!before || tintsBefore->size() != before->size())) tintsBefore = nullptr;
        for (int r = 0; r < g.rows; ++r)
            for (int c = 0; c < g.cols; ++c) {
                const size_t i = size_t(r * g.cols + c);
                if (i >= now.size()) return out;
                const uint32_t col = gridLightColor(g, now[i], tints ? (*tints)[i] : 0, blinkOn, pulse).rgb;
                if (before && gridLightColor(g, (*before)[i], tintsBefore ? (*tintsBefore)[i] : 0, blinkBefore,
                                             pulseBefore).rgb == col)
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
            const GridColor k = gridLightColor(g, now[i], tints ? (*tints)[i] : 0, blinkOn, pulse);
            if (before) {
                const GridColor b =
                    gridLightColor(g, (*before)[i], tintsBefore ? (*tintsBefore)[i] : 0, blinkBefore, pulseBefore);
                if (b.channel == k.channel && b.velocity == k.velocity) continue;
            }
            out.push_back({uint8_t(0x90 | (k.channel - 1)), uint8_t(g.noteOf(c, r)), uint8_t(k.velocity)});
        }
    return out;
}

std::vector<GridMessage> gridOff(const GridLayout& g) {
    std::vector<GridMessage> out = gridRender(g, GridLights(size_t(g.pads()), GridLight::Off), false, nullptr, false);
    // The buttons too.
    std::vector<GridButtonLight> off;
    for (const auto* v : {&g.buttons.scenes, &g.buttons.tracks})
        for (const GridKey& k : *v) off.push_back({k});
    for (size_t i = size_t(GridButton::Stop); i < g.buttons.keys.size(); ++i)
        if (g.buttons.keys[i].valid()) off.push_back({g.buttons.keys[i]});
    for (GridMessage& m : gridButtonRender(g, off, false, nullptr, false)) out.push_back(std::move(m));
    return out;
}

std::vector<GridMessage> gridButtonRender(const GridLayout& g, const std::vector<GridButtonLight>& now, bool blinkOn,
                                          const std::vector<GridButtonLight>* before, bool blinkBefore) {
    // A button never pulses: sent steady, on the layout's channel, its colour from gridLightColor.
    const auto message = [&](const GridButtonLight& b, bool blink) {
        const GridColor c = gridLightColor(g, b.light, b.tint, blink, 0, true);
        if (!g.rgb.empty() && !g.buttons.cc) return rgbMessage(g, -1, b.key.number, c.rgb);
        return GridMessage{uint8_t((g.buttons.cc || b.key.kind == 2 ? 0xB0 : 0x90) | (g.channel - 1)), b.key.number,
                           uint8_t(c.velocity)};
    };
    if (before && before->size() != now.size()) before = nullptr;
    std::vector<GridMessage> out;
    for (size_t i = 0; i < now.size(); ++i) {
        if (!now[i].key.valid()) continue;
        GridMessage m = message(now[i], blinkOn);
        if (before && (*before)[i].key == now[i].key && message((*before)[i], blinkBefore) == m) continue;
        out.push_back(std::move(m));
    }
    return out;
}

}  // namespace stym::plugin
