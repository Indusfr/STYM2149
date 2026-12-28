// STYM2149 — pluginui: elements specific to the main window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Geometry follows the browser's so that the drawings match the prototype's captures: canvases are drawn at their own
// size and scaled into their box (Canvas), and CSS boxes keep the browser's layout units (1/64 px, floor64) before
// being snapped to whole pixels. Most setters repaint only when what the widget shows changes.
#include "gemui/Look.h"
#include "pluginui/Widgets.h"
#include "pluginui/Host.h"
#include "pluginui/MixerWindow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include "gemui/AssetPicture.h"
#include "gemui/Desktop.h"
#include "gemui/Font.h"
#include "gemui/Language.h"

namespace stym::pluginui {

using gemui::Box;
using gemui::Color;
using gemui::Font;
using gemui::Painter;
using gemui::Point;
using gemui::Rect;
using gemui::snap;
namespace colors = gemui::colors;

namespace {

// Edge of a layout box in 1/64 of a pixel, truncated (Chromium layout units).
double floor64(double v) noexcept { return std::floor(v * 64) / 64; }

}  // namespace

// ------------------------------------------------------------------------------------------------ Canvas

Canvas::Canvas(int w, int h) : w_(w), h_(h), px_(size_t(w) * size_t(h), colors::kWhite) {}

void Canvas::clear(Color c) { std::fill(px_.begin(), px_.end(), c); }

void Canvas::pixel(int x, int y, Color c) noexcept {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
    px_[size_t(y * w_ + x)] = c;
}

void Canvas::fill(int x, int y, int w, int h, Color c) noexcept {
    const int x0 = std::max(0, x), x1 = std::min(w_, x + w), y1 = std::min(h_, y + h);
    if (x0 >= x1) return;
    for (int j = std::max(0, y); j < y1; ++j) {
        Color* row = px_.data() + size_t(j) * size_t(w_);
        std::fill(row + x0, row + x1, c);
    }
}

// Integer Bresenham for every octant: err tracks the distance to the ideal line, and each step moves in x, in y or in
// both. Both ends are drawn.
void Canvas::line(int x0, int y0, int x1, int y1, Color c) noexcept {
    const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

// Same walk as line(), with a 2 × 2 square at each point.
void Canvas::line2(int x0, int y0, int x1, int y1, Color c) noexcept {
    const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        fill(x0 - 1, y0 - 1, 2, 2, c);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

// Monospaced: character i starts at x + i × advance, spaces included. Each glyph row is a 16-bit mask whose most
// significant bit is the leftmost pixel; gl.top places the rows relative to the baseline.
void Canvas::text(std::string_view s, double x, int baseline, int px, Color c, gemui::Face face) {
    int i = 0;
    for (size_t pos = 0; pos < s.size(); ++i) {
        const char32_t cp = gemui::nextCodepoint(s, pos);
        if (cp == ' ') continue;
        const gemui::GlyphPos g = gemui::glyphPos(x + i * Font::advance(px, face));
        const Font::Raster gl = Font::raster(px, Font::glyph(cp), g.quarter, face);
        for (int r = 0; r < gl.count; ++r)
            for (int b = 0; b < 16; ++b)
                if (gl.bits(r) & (0x8000 >> b)) pixel(g.x + gl.shift + b, baseline + gl.top + r, c);
    }
}

void Canvas::blit(Painter& p, const Rect& r) const { p.image(r, px_.data(), w_, h_); }

void engravedFrame(Painter& p, const Rect& r) noexcept {
    const gemui::Color dark{0xFF333333}, light = colors::kPaper;  // as ArrangeWindow's trackRule
    // Dark then light, from the outside in on the top and left, as a rule seen from above; light then dark on the
    // bottom and right, so that the groove reads the same all round.
    p.fill({r.x, r.y, r.w, 1}, dark);
    p.fill({r.x, r.y, 1, r.h}, dark);
    p.fill({r.x + 1, r.y + 1, r.w - 2, 1}, light);
    p.fill({r.x + 1, r.y + 1, 1, r.h - 2}, light);
    p.fill({r.x, r.bottom() - 1, r.w, 1}, light);
    p.fill({r.right() - 1, r.y, 1, r.h}, light);
    p.fill({r.x + 1, r.bottom() - 2, r.w - 2, 1}, dark);
    p.fill({r.right() - 2, r.y + 1, 1, r.h - 2}, dark);
}

// ------------------------------------------------------------------------------------------------- Scope

// Color look (Indus, 19/11/2026): a green phosphor trace with its glow on a near-black screen, no ghost
// traces, the graticule in dim green; the monochrome look keeps the black pen on white.
// (The colours: kPhosphorScreen and the others, Widgets.h.)

Scope::Scope() {
    graticule(0, 920);
    flat(0, 920);
}

// Dotted marks on the screen, under the trace, as the spectrum analyser's (Indus, 27/11/2026): the quarters of the
// width, the centre line and half the reach above and below it; dim green in the Color look.
void Scope::graticule(int x0, int w) {
    const gemui::Color ink = drawnColor_ ? kPhosphorMark : colors::kBlack;
    const int h = canvas_.height();
    for (int k = 1; k < 4; ++k) {
        const int x = x0 + w * k / 4;
        for (int y = kMargin; y < h - kMargin; y += 3) canvas_.pixel(x, y, ink);  // the rows across: 24, 45, 66
    }
    const int half = int(std::lround(kReach / 2));  // 21
    for (const int y : {45 - half, 45, 45 + half})
        for (int x = x0 + 1; x < x0 + w; x += 3) canvas_.pixel(x, y, ink);
}  // flat trace on the centre line until samples come

void Scope::flat(int x0, int w) {
    if (!drawnColor_) {
        canvas_.fill(x0, 44, w, 2, colors::kBlack);
        return;
    }
    canvas_.fill(x0, 42, w, 6, kPhosphorHalo);
    canvas_.fill(x0, 43, w, 4, kPhosphorGlow);
    canvas_.fill(x0, 44, w, 2, kPhosphorCore);
}

void Scope::place(const Box& b) {
    setBox(b);
    const int w = std::max(16, int(std::lround(b.w)) - 24);
    if (w == canvas_.width()) return;
    canvas_ = Canvas(w, 90);
    drawn_ = false;
    if (!mid_.empty()) {
        redraw();
        return;
    }
    drawnColor_ = gemui::falconLook();
    if (drawnColor_) canvas_.clear(kPhosphorScreen);
    graticule(0, w);
    flat(0, w);
}

void Scope::setSamples(std::span<const float> mid, std::span<const float> side, double gain, bool trigger) {
    // The same trace as the last one drawn (silence, a stopped engine): neither redrawn nor repainted.
    if (drawn_ && drawnColor_ == gemui::falconLook() && gain == gain_ && trigger == trigger_ && splitLeftRight_ == drawnLeftRight_ &&
        splitRightLeft_ == drawnRightLeft_ && std::equal(mid.begin(), mid.end(), mid_.begin(), mid_.end()) &&
        std::equal(side.begin(), side.end(), side_.begin(), side_.end()))
        return;
    mid_.assign(mid.begin(), mid.end());
    side_.assign(side.begin(), side.end());
    gain_ = gain;
    trigger_ = trigger;
    redraw();
}

void Scope::setMerge(bool merge) {
    if (merge == merge_) return;
    merge_ = merge;
    redraw();
}

void Scope::setStereo(bool stereo) {
    if (stereo == stereo_) return;
    stereo_ = stereo;
    redraw();
}

void Scope::redraw() {
    render();
    repaint();
}

void Scope::render() {
    drawnColor_ = gemui::falconLook();
    const int w = canvas_.width();
    split_ = stereo_ && !merge_;
    // The screen and its dotted marks, drawn once per size, look and split, then copied under each trace.
    const int half = split_ ? splitHalf(w) : 0;
    if (back_.width() != w || back_.height() != canvas_.height() || backColor_ != int(drawnColor_) ||
        backHalf_ != half) {
        canvas_.clear(drawnColor_ ? kPhosphorScreen : colors::kWhite);
        if (!split_) {
            graticule(0, w);
        } else {
            graticule(0, half);
            graticule(w - half, half);
        }
        back_ = canvas_;
        backColor_ = int(drawnColor_);
        backHalf_ = half;
    } else {
        canvas_ = back_;
    }
    // Left = mid − side, right = mid + side, in two halves apart; paint frames each one. Without side samples,
    // the same trace on both sides.
    std::vector<float> left, right;
    if (split_) {
        const bool side = side_.size() == mid_.size();
        left.resize(mid_.size());
        right.resize(mid_.size());
        for (size_t i = 0; i < mid_.size(); ++i) {
            const float s = side ? side_[i] : 0.f;
            left[i] = mid_[i] - s;
            right[i] = mid_[i] + s;
        }
    }
    // One scale for the whole trace, both halves included: full scale (±1 / gain) spans ±40.5 px around the centre
    // (y = 45), less when the highest or the lowest point drawn would come closer to the frame than kMargin.
    double peak = 0;
    const auto measure = [&](std::span<const float> v) {
        const auto [start, count] = window(v);
        for (int i = 0; i < count; ++i) peak = std::max(peak, std::abs(double(v[size_t(start + i)])));
    };
    if (split_) {
        measure(left);
        measure(right);
    } else {
        measure(mid_);
    }
    double scale = gain_ * 90 * 0.45;
    if (peak * scale > kReach && std::isfinite(peak)) scale = kReach / peak;
    if (!split_) {
        trace(mid_, 0, w, scale);
    } else {
        trace(left, 0, half, scale);
        trace(right, w - half, half, scale);
    }
    drawn_ = true;
    drawnLeftRight_ = splitLeftRight_;
    drawnRightLeft_ = splitRightLeft_;
}

std::pair<int, int> Scope::window(std::span<const float> buf) const noexcept {
    const int n = int(buf.size());
    // Trigger: the first rising zero crossing in the first half, so that a steady wave stands still from one
    // update to the next; none found, the trace starts at sample 0.
    int start = 0;
    if (trigger_)
        for (int i = 1; i < n / 2; ++i)
            if (buf[size_t(i - 1)] <= 0 && buf[size_t(i)] > 0) {
                start = i;
                break;
            }
    return {start, trigger_ ? std::min(1024, n - start) : n};
}

void Scope::trace(std::span<const float> buf, int x0, int w, double scale) {
    if (buf.empty()) {
        flat(x0, w);
        return;
    }
    const auto [start, count] = window(buf);
    // Rows of the pen's lower pixel: kMargin rows of white above and below the trace.
    constexpr double kTop = kMargin + 1, kBottom = 89 - kMargin;
    std::vector<std::pair<int, int>> pts(size_t(std::max(0, count)));
    for (int i = 0; i < count; ++i) {
        // Without a trigger the last point ends at the right edge.
        const double x = x0 + double(i) / std::max(1, trigger_ ? count : count - 1) * (trigger_ ? w : w - 1);
        const double y = 45 - double(buf[size_t(start + i)]) * scale;
        pts[size_t(i)] = {int(std::floor(x)), int(std::floor(std::clamp(y, kTop, kBottom)))};
    }
    // The pixels of the Bresenham walks of line2 between successive points (each point once: a pen is drawn the same
    // whatever the order of the squares of one colour; optimisation review 22/11/2026, O14).
    const int cw = canvas_.width(), ch = canvas_.height();
    std::vector<uint8_t> seen(size_t(cw) * size_t(ch), 0);
    std::vector<std::pair<int, int>> walk;
    walk.reserve(pts.size() * 2);
    const auto visit = [&](int x, int y) {
        if (x >= 0 && y >= 0 && x < cw && y < ch) {
            uint8_t& s = seen[size_t(y) * size_t(cw) + size_t(x)];
            if (s) return;
            s = 1;
        }
        walk.emplace_back(x, y);
    };
    for (size_t i = 0; i < pts.size(); ++i) {
        auto [ax, ay] = pts[i == 0 ? 0 : i - 1];
        const auto [bx, by] = pts[i];
        const int dx = std::abs(bx - ax), sx = ax < bx ? 1 : -1;
        const int dy = -std::abs(by - ay), sy = ay < by ? 1 : -1;
        int err = dx + dy;
        for (;;) {
            visit(ax, ay);
            if (ax == bx && ay == by) break;
            const int e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                ax += sx;
            }
            if (e2 <= dx) {
                err += dx;
                ay += sy;
            }
        }
    }
    // The pen moved by up to r px left, right, up and down: a 2 x 2 square at each, i.e. a (2r + 2) x 2 band and a
    // 2 x (2r + 2) band around the point.
    const auto stroke = [&](int r, gemui::Color c) {
        for (const auto& [x, y] : walk) {
            canvas_.fill(x - 1 - r, y - 1, 2 * r + 2, 2, c);
            if (r) canvas_.fill(x - 1, y - 1 - r, 2, 2 * r + 2, c);
        }
    };
    if (!drawnColor_) {
        stroke(0, colors::kBlack);
        return;
    }
    // Glow first, wide and dim, then narrower and brighter, the beam last.
    stroke(2, kPhosphorHalo);
    stroke(1, kPhosphorGlow);
    stroke(0, kPhosphorCore);
}

std::pair<Rect, Rect> Scope::splitFrames() const noexcept {
    const Rect r = bounds(), in = r.inset(2);
    const int w = canvas_.width(), half = splitHalf(w);
    const auto sx = [&](int cx) { return in.x + int(std::lround(double(cx) * in.w / w)); };
    const int leftEnd = sx(half), rightStart = sx(w - half);
    if (splitLeftRight_ > 0 && splitRightLeft_ > splitLeftRight_)  // on the columns above
        return {Rect{r.x, r.y, splitLeftRight_, r.h}, Rect{r.x + splitRightLeft_, r.y, r.w - splitRightLeft_, r.h}};
    return {Rect{r.x, r.y, leftEnd + 2 - r.x, r.h}, Rect{rightStart - 2, r.y, r.right() - rightStart + 2, r.h}};
}

void Scope::paint(Painter& p) {
    const Rect r = bounds();
    const Rect in = r.inset(2);
    if (drawnColor_ != gemui::falconLook()) render();  // the look changed since the last trace
    canvas_.blit(p, in);
    const auto frame = [&](const Rect& f) {
        if (drawnColor_) engravedFrame(p, f);
        else p.frame(f, 2, colors::kBlack);
    };
    if (!split_) {
        frame(r);
        return;
    }
    // Two frames with white between them, as two oscilloscopes side by side.
    const auto [left, right] = splitFrames();
    p.fill(Rect{left.right(), r.y, right.x - left.right(), r.h}, colors::kWhite);
    frame(left);
    frame(right);
    // L and R at the top left of their halves, on white, as on a stereo DMA sample.
    {
        const int half = splitHalf(canvas_.width());
        for (int c = 0; c < 2; ++c) {
            const std::string mark = c == 0 ? "L" : "R";
            const double w = Font::width(mark, 10, 0, gemui::Face::kSmall);
            const int cx = c == 0 ? 0 : canvas_.width() - half;
            const double x = in.x + 3 + std::floor(double(cx) * in.w / canvas_.width());
            const int y = in.y + 9;
            if (drawnColor_) {  // green on a box of the screen's colour
                p.fill(Rect{int(std::floor(x)) - 2, y - 7, int(std::ceil(w)) + 4, 9}, kPhosphorScreen);
                p.textAt(mark, x, y, 10, kPhosphorCore, 0, gemui::Face::kSmall);
                continue;
            }
            p.fill(Rect{int(std::floor(x)) - 2, y - 7, int(std::ceil(w)) + 4, 9}, colors::kWhite);
            p.textAt(mark, x, y, 10, colors::kBlack, 0, gemui::Face::kSmall);
        }
    }
}

// ---------------------------------------------------------------------------------------- RegisterMonitor

void RegisterMonitor::setValues(const std::array<uint8_t, 8>& v) {
    if (v == values_) return;
    values_ = v;
    repaint();
}

void RegisterMonitor::setInfo(std::string info) {
    if (info == info_) return;
    info_ = std::move(info);
    repaint();
}

// Columns of the grid (14 equal columns, CSS 14 × 1fr, in 940 px), edges in 1/64 of a pixel. Left edge of column k (0
// to 14), inside the 2 px border.
double RegisterMonitor::columnX(int k) const noexcept {
    const double inner = box().w - 4;
    return box().x + 2 + floor64(inner * k / 14);
}

void RegisterMonitor::setChannel(int channel) {
    channel = std::clamp(channel, 0, 2);
    if (channel == channel_) return;
    channel_ = channel;
    repaint();
}

void RegisterMonitor::setComputer(std::string computer) {
    if (computer == computer_) return;
    computer_ = std::move(computer);
    repaint();
}

Rect RegisterMonitor::infoRect() const noexcept {
    const double x0 = columnX(8), x1 = columnX(computer_.empty() ? 14 : 13);
    return Box{x0, box().y + 2 + 16, x1 - x0, 20}.snapped();
}

// Two rows of cells over the 14 columns: the headers in reverse video, then the values. Columns 0 to 7 are the eight
// registers of setValues (those of A, B or C as setChannel chose), 8 to 13 (or 12) the info text, 13 the computer.
void RegisterMonitor::paint(Painter& p) {
    static constexpr const char* kHeads[8] = {"R0 TPlo", "R1 TPhi", "R6 NP",    "R7 MIX",
                                              "R8 VOL",  "R11 EPlo", "R12 EPhi", "R13 SHP"};
    // Channel B or C: its tone period and volume registers.
    static constexpr const char* kChannelHeads[3][3] = {
        {"R0 TPlo", "R1 TPhi", "R8 VOL"}, {"R2 TPlo", "R3 TPhi", "R9 VOL"}, {"R4 TPlo", "R5 TPhi", "R10 VOL"}};
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    p.frame(r, 2, colors::kBlack);
    const double top = box().y + 2;
    const double headH = 16, valH = 20;
    // Cell over columns k0 to k1: black for a header, a 2 px rule on its right unless it is the last, text centred.
    auto cell = [&](int k0, int k1, double y, double h, bool head, bool last, const std::string& text) {
        const double x0 = columnX(k0), x1 = columnX(k1);
        const Rect c = Box{x0, y, x1 - x0, h}.snapped();
        if (head) p.fill(c, colors::kBlack);
        if (!last) p.fill({c.right() - 2, c.y, 2, c.h}, colors::kBlack);
        // Headers in the 6×6 font: "R11 EPlo" in 8×8 would fill the whole cell.
        const double content = x1 - x0 - (last ? 0 : 2);
        // A value too long for its cell in the 8×16 font (the info text in a long language): in 6×6 too.
        const bool small = head || Font::width(text, 14) > content - 4;
        const int px = small ? 10 : 14;
        const gemui::Face face = small ? gemui::Face::kSmall : gemui::Face::kSystem;
        const double tx = x0 + (content - Font::width(text, px, 0, face)) / 2;
        p.text(text, tx, y + (small && !head ? 7 : 3), px, head ? colors::kWhite : colors::kBlack, 0, face);
    };
    char hex[5];
    for (int k = 0; k < 8; ++k) {
        const char* head = k == 0 ? kChannelHeads[channel_][0] : k == 1 ? kChannelHeads[channel_][1]
                         : k == 4 ? kChannelHeads[channel_][2] : kHeads[k];
        cell(k, k + 1, top, headH, true, false, head);
        std::snprintf(hex, sizeof hex, "$%02X", unsigned(values_[size_t(k)]));
        cell(k, k + 1, top + headH, valH, false, false, hex);
    }
    const int end = computer_.empty() ? 14 : 13;
    cell(8, end, top, headH, true, false, "YM2149F REGISTER MONITOR");
    cell(8, end, top + headH, valH, false, computer_.empty(), info_);
    if (!computer_.empty()) {  // the Player view's COMPUTER cell, ST or STE
        cell(13, 14, top, headH, true, false, "COMPUTER");
        const gemui::RawText raw;  // ST, STE: names of machines
        cell(13, 14, top + headH, valH, false, true, computer_);
    }
}

// -------------------------------------------------------------------------------------------- VoiceLeds

// `shown` rounded up to the next layout: 16, 32, 48 or 64 LEDs.
void VoiceLeds::setState(const std::array<bool, kCount>& on, int available, int shown) {
    shown = shown > 48 ? 64 : shown > 32 ? 48 : shown > 16 ? 32 : 16;
    if (on == on_ && available == available_ && shown == shown_) return;
    on_ = on;
    available_ = available;
    shown_ = shown;
    repaint();
}

void VoiceLeds::paint(Painter& p) {
    // 32 ch: two rows of sixteen, voices 1-16 then 17-32, every 8 px (6 px LED, 1 px frame, 2 px gap), the rows 16 px
    // apart. 48 and 64 ch: three rows 10 px apart (LEDs 8 px high) and four rows 7 px apart (6 × 6 px), within
    // the 28 px of the two rows. The other modes: two rows of eight, voices 1-8 then 9-16, every 16 px (12 px LED, 2 px
    // frame, 4 px gap), the rows 16 px apart.
    const bool narrow = shown_ > 16;
    const int perRow = narrow ? 16 : 8, pitch = narrow ? 8 : 16;
    const int rows = (shown_ + perRow - 1) / perRow;
    const double rowPitch = rows > 3 ? 7 : rows > 2 ? 10 : 16, h = rows > 3 ? 6 : rows > 2 ? 8 : 12;
    for (int i = 0; i < shown_; ++i) {
        const double x = box().x + (i % perRow) * pitch, y = box().y + (i / perRow) * rowPitch;
        const Rect c = Box{x, y, narrow ? 6.0 : 12.0, h}.snapped();
        const bool off = i >= available_;
        const bool fade = off && (gemui::falconLook() || gemui::prototypeLook());  // monochrome: a weave
        if (fade) p.beginOpacity(c, 0.25);
        if (gemui::falconLook()) {
            // In relief (Indus, 15/11/2026 16:21): a dome lit from the top left, in a 1 px black frame.
            const bool lit = on_[size_t(i)];
            const auto mix = [](gemui::Color a, gemui::Color b, double t) {
                const auto ch = [&](int s) {
                    return uint8_t(std::lround(((a >> s) & 0xFF) * (1 - t) + ((b >> s) & 0xFF) * t));
                };
                return gemui::rgb(ch(16), ch(8), ch(0));
            };
            const gemui::Color base = lit ? colors::kLed : gemui::rgb(0x50, 0x10, 0x10);
            p.fill(c, base);
            p.frame(c, 1, colors::kBlack);
            const Rect in{c.x + 1, c.y + 1, c.w - 2, c.h - 2};
            const int t = in.w >= 8 ? 2 : 1;
            p.fill({in.x, in.y, in.w - t, t}, mix(base, colors::kPaper, lit ? 0.55 : 0.3));
            p.fill({in.x, in.y + t, t, in.h - 2 * t}, mix(base, colors::kPaper, lit ? 0.4 : 0.2));
            p.fill({in.x, in.bottom() - t, in.w, t}, mix(base, colors::kBlack, 0.5));
            p.fill({in.right() - t, in.y, t, in.h - t}, mix(base, colors::kBlack, 0.4));
            if (lit && in.w >= 8) p.fill({in.x + t + 1, in.y + t + 1, 2, 2}, colors::kPaper);  // the glint
        } else if (gemui::prototypeLook()) {
            p.fill(c, on_[size_t(i)] ? colors::kLed : colors::kLedOff);
            p.frame(c, narrow ? 1 : 2, colors::kBlack);
        } else {
            // Monochrome (Indus, 02/12/2026 05:12): lit, black with a curved glint at the top left; off, white
            // in its frame; without a channel, a 50 % checkerboard in its frame.
            const int fw = narrow ? 1 : 2;
            const Rect in = c.inset(fw);
            if (off) {
                p.fill(in, colors::kWhite);
                for (int y = in.y; y < in.bottom(); ++y)
                    for (int x = in.x; x < in.right(); ++x)
                        if ((x - c.x + y - c.y) % 2 == 0) p.pixel(x, y, colors::kBlack);  // anchored on the LED
            } else if (on_[size_t(i)]) {
                p.fill(c, colors::kBlack);
                const int gx = c.x + (narrow ? 2 : 3), gy = c.y + (narrow ? 2 : 3);
                const int across = std::min(3, std::max(1, c.w - 5)), down = std::min(4, std::max(1, c.h - 6));
                p.fill({gx, gy, across, 1}, colors::kWhite);        // the glint's top, to the right
                p.fill({gx, gy + 2, 1, down}, colors::kWhite);      // and down the left side
                if (across > 1) p.pixel(gx + 1, gy + 1, colors::kWhite);  // the bend
            } else {
                p.fill(in, colors::kWhite);
            }
            if (!on_[size_t(i)] || off) p.frame(c, fw, colors::kBlack);
        }
        if (fade) p.endOpacity();
    }
}

// ---------------------------------------------------------------------------------------------- MidiLog

// The scroll bar is a child: its value is the number of lines scrolled back (0 at the bottom, the most recent).
MidiLog::MidiLog() {
    add(bar_);
    bar_.setRange(0, 0, 1);
    bar_.onChange = [this](double v) {
        back_ = int(std::lround(v));
        repaint();
    };
}

// The oldest lines beyond the new count leave at once; the repeat counter is reset since its lines may be gone.
void MidiLog::setKept(int lines) {
    kept_ = std::max(1, lines);
    if (lines_.size() <= size_t(kept_)) return;
    dropFront(lines_.size() - size_t(kept_));
    last_.clear();  // its lines may have left
    back_ = std::min(back_, maxBack());
    syncBar();
    repaint();
}

void MidiLog::dropFront(size_t n) {
    n = std::min(n, lines_.size());
    lines_.erase(lines_.begin(), lines_.begin() + std::ptrdiff_t(n));
    stamps_.erase(stamps_.begin(), stamps_.begin() + std::ptrdiff_t(n));
    wholes_.erase(wholes_.begin(), wholes_.begin() + std::ptrdiff_t(n));
    base_ += (long long)n;
    if (hasSelection()) {
        // The part of the selection still kept; none when all of it left.
        const long long lo = std::min(selA_, selB_), hi = std::max(selA_, selB_);
        if (hi < base_) selectNone();
        else if (lo < base_) (selA_ < selB_ ? selA_ : selB_) = base_;
    }
}

void MidiLog::addLine(std::string line, double stamp) {
    lines_.push_back(std::move(line));
    stamps_.push_back(stamp);
    wholes_.emplace_back();
    if (lines_.size() > size_t(kept_)) dropFront(1);
    // Scrolled back: the lines shown stay put, until they leave the buffer (back_ clamped by push).
    if (back_ > 0) ++back_;
}

std::string MidiLog::hexLines(std::span<const uint8_t> bytes, int length) {
    std::string out;
    char b[8];
    for (size_t i = 0; i < bytes.size(); ++i) {
        std::snprintf(b, sizeof b, "%02X", unsigned(bytes[i]));
        if (i > 0) out += i % kWholeLine == 0 ? '\n' : ' ';
        out += b;
    }
    if (length > int(bytes.size())) out += " ... (" + std::to_string(length) + " bytes)";
    return out;
}

void MidiLog::push(const std::string& message, double stamp, std::span<const uint8_t> sysEx, int length) {
    std::shared_ptr<const Whole> whole;
    if (!sysEx.empty())
        whole = std::make_shared<const Whole>(
            Whole{message.substr(0, message.find('\n')), hexLines(sysEx, std::max(length, int(sysEx.size())))});
    // Two SysEx of the same length and first bytes are the same message only with the same bytes.
    const std::string key = whole ? message + '\n' + whole->hex : message;
    // The same message again: its count, on a line of its own under it.
    if (!last_.empty() && key == last_) {
        const std::string count = "  repeated x" + std::to_string(++repeats_);
        if (repeats_ == 2) addLine(count, stamp);
        else {
            lines_.back() = count;
            stamps_.back() = stamp;
        }
    } else {
        size_t lines = 0;
        for (size_t from = 0; from <= message.size(); ++lines) {
            const size_t nl = message.find('\n', from);
            addLine(message.substr(from, nl == std::string::npos ? std::string::npos : nl - from), stamp);
            wholes_.back() = whole;
            if (nl == std::string::npos) break;
            from = nl + 1;
        }
        last_ = lines <= size_t(kept_) ? key : std::string();  // all its lines kept
        repeats_ = 1;
    }
    back_ = std::min(back_, maxBack());
    syncBar();
    repaint();
}

void MidiLog::clear() {
    base_ += (long long)lines_.size();
    lines_.clear();
    stamps_.clear();
    wholes_.clear();
    selectNone();
    last_.clear();
    repeats_ = 0;
    back_ = 0;
    syncBar();
    repaint();
}

// -------------------------------------------------------------------------------------------

bool MidiLog::hasSelection() const noexcept { return selA_ >= 0 && selB_ >= 0 && !lines_.empty(); }

void MidiLog::selectAll() {
    if (lines_.empty()) return;
    selA_ = base_;
    selB_ = base_ + (long long)lines_.size() - 1;
    repaint();
}

void MidiLog::selectNone() {
    selA_ = selB_ = -1;
    repaint();
}

std::vector<std::string> MidiLog::selectedLines() const {
    std::vector<std::string> out;
    if (!hasSelection()) return out;
    const long long lo = std::max(std::min(selA_, selB_), base_);
    const long long hi = std::min(std::max(selA_, selB_), base_ + (long long)lines_.size() - 1);
    for (long long i = lo; i <= hi; ++i) out.push_back(lines_[size_t(i - base_)]);
    return out;
}

std::string MidiLog::text(bool all, bool stamps) const {
    long long lo = base_, hi = base_ + (long long)lines_.size() - 1;
    if (!all) {
        if (!hasSelection()) return {};
        lo = std::max(std::min(selA_, selB_), base_);
        hi = std::min(std::max(selA_, selB_), hi);
    }
    std::string out;
    for (long long i = lo; i <= hi; ++i) {
        const size_t k = size_t(i - base_);
        char t[24] = "";
        if (stamps) {
            std::snprintf(t, sizeof t, "--:--:--.---");
            if (const double st = stamps_[k]; st > 0) {
                const std::time_t secs = std::time_t(st);
                std::tm tm{};
#ifdef _WIN32
                localtime_s(&tm, &secs);
#else
                localtime_r(&secs, &tm);
#endif
                std::snprintf(t, sizeof t, "%02d:%02d:%02d.%03d", tm.tm_hour, tm.tm_min, tm.tm_sec,
                              int(std::fmod(st, 1.0) * 1000) % 1000);
            }
        }
        const std::string stamp = stamps ? std::string(t) + "  " : std::string();
        // The cut line of a SysEx kept whole (its bytes, indented): every byte, kWholeLine a line.
        if (const Whole* w = wholes_[k].get(); w && !lines_[k].empty() && lines_[k][0] == ' ') {
            for (size_t from = 0; from <= w->hex.size();) {
                const size_t nl = w->hex.find('\n', from);
                out += stamp + "  " + w->hex.substr(from, nl == std::string::npos ? std::string::npos : nl - from) + '\n';
                if (nl == std::string::npos) break;
                from = nl + 1;
            }
            continue;
        }
        out += stamp + lines_[k] + '\n';
    }
    return out;
}

// Over a line of a SysEx kept whole: its first line, then its bytes, kBubbleLines lines at most.
std::string MidiLog::tipAt(gemui::Point p) const {
    const Rect r = bounds();
    const double rowsShown = double(std::min(size_t(rows()), lines_.size()));
    if (p.y < box().y + 2 || p.y >= box().y + 2 + rowsShown * kLine || p.x >= r.right() - gemui::ScrollPane::kBar)
        return Widget::tipAt(p);
    const long long at = lineAt(p);
    const Whole* w = at >= base_ && at - base_ < (long long)wholes_.size() ? wholes_[size_t(at - base_)].get() : nullptr;
    if (!w) return Widget::tipAt(p);
    std::string out = w->head;
    size_t from = 0;
    for (int n = 0; n < kBubbleLines && from <= w->hex.size(); ++n) {
        const size_t nl = w->hex.find('\n', from);
        out += '\n' + w->hex.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
        from = nl == std::string::npos ? w->hex.size() + 1 : nl + 1;
    }
    if (from <= w->hex.size()) out += "\n...";
    return out + "\nCtrl+C: copy it whole";
}

long long MidiLog::lineAt(gemui::Point p) const {
    const size_t n = std::min(size_t(rows()), lines_.size());
    if (n == 0) return -1;
    const size_t first = lines_.size() - n - size_t(back_);
    const int row = std::clamp(int(std::floor((p.y - box().y - 2) / kLine)), 0, int(n) - 1);
    return base_ + (long long)(first + size_t(row));
}

void MidiLog::mouseDown(const gemui::MouseEvent& e) {
    if (gemui::Desktop* d = desktop()) d->setKeyFocus(this);
    if (e.button == gemui::MouseButton::Right) {
        if (onMenu) onMenu(e.pos);
        return;
    }
    const long long at = lineAt(e.pos);
    if (at < 0) return;
    if (e.mods.shift && hasSelection()) selB_ = at;
    else selA_ = selB_ = at;
    repaint();
}

void MidiLog::mouseDrag(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Right || selA_ < 0) return;
    if (const long long at = lineAt(e.pos); at >= 0 && at != selB_) {
        selB_ = at;
        repaint();
    }
}

bool MidiLog::keyDown(const gemui::KeyEvent& e) {
    if (e.key != gemui::Key::Character || !e.mods.ctrl || e.mods.alt) return false;
    const char32_t c = e.code ? char32_t(e.code) : (e.ch >= U'a' && e.ch <= U'z' ? e.ch - 0x20 : e.ch);
    if (c == U'C' && hasSelection()) {
        if (onCopy) onCopy();
        return true;
    }
    if (c == U'A') {
        selectAll();
        return true;
    }
    return false;
}

int MidiLog::rows() const noexcept { return std::max(0, int((box().h - 8) / kLine)); }

void MidiLog::scrollBack(int lines) {
    back_ = std::clamp(lines, 0, maxBack());
    syncBar();
    repaint();
}

void MidiLog::place(const gemui::Box& b) {
    setBox(b);
    const Rect r = bounds();
    bar_.setBox({double(r.right() - gemui::ScrollPane::kBar), double(r.y), double(gemui::ScrollPane::kBar),
                 double(r.h)});
    back_ = std::min(back_, maxBack());
    syncBar();
}

// The scroll bar's range, page and value from the lines kept and back_.
void MidiLog::syncBar() {
    bar_.setRange(0, maxBack(), 1);
    bar_.setPage(rows(), std::max(1, rows()));
    bar_.setValue(back_);
}

bool MidiLog::mouseWheel(const gemui::WheelEvent& e) {
    if (e.dy == 0) return false;
    // Three lines a notch, back through the older ones upwards.
    scrollBack(back_ + (e.dy < 0 ? 3 : -3));
    return true;
}

// The last rows() lines before the back_ lines scrolled back, clipped to the inside left of the scroll bar.
void MidiLog::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    const Rect saved = p.clip();
    p.setClip(saved.intersect({r.x + 2, r.y + 2, r.w - 2 - gemui::ScrollPane::kBar, r.h - 4}));
    const size_t n = std::min(size_t(rows()), lines_.size());
    const size_t first = lines_.size() - n - size_t(back_);
    const long long lo = hasSelection() ? std::min(selA_, selB_) : -1, hi = hasSelection() ? std::max(selA_, selB_) : -2;
    for (size_t i = 0; i < n; ++i) {
        const long long serial = base_ + (long long)(first + i);
        const bool sel = serial >= lo && serial <= hi;  // selected: white on black
        const double y = box().y + 2 + double(i) * kLine;
        if (sel) p.fill({r.x + 2, int(y), r.w - 2 - gemui::ScrollPane::kBar, int(kLine)}, colors::kBlack);
        p.text(lines_[first + i], box().x + 6, y, 12, sel ? colors::kWhite : colors::kBlack);
    }
    p.setClip(saved);
}

void MidiLog::paintOver(Painter& p) { p.frame(bounds(), 2, colors::kBlack); }

// --------------------------------------------------------------------------------------------- Keyboard

void Keyboard::setBaseOctave(int oct) {
    oct = std::clamp(oct, 0, 9);
    if (oct == oct_) return;
    oct_ = oct;
    repaint();
}

bool Keyboard::mouseWheel(const gemui::WheelEvent& e) {
    const int dir = e.dy < 0 ? 1 : e.dy > 0 ? -1 : 0;
    if (!onWheel || !dir) return false;
    onWheel(dir);
    return true;
}

void Keyboard::setHeld(int note, bool held) {
    if (note < 0 || note > 127 || held_[size_t(note)] == held) return;
    held_[size_t(note)] = held;
    animateKeys();
    repaint();
}

void Keyboard::clearHeld() {
    held_.fill(false);
    animateKeys();
    repaint();
}

// The keys go down and up in kPressFrames frames; without a desktop (or in the ST look), at once.
void Keyboard::animateKeys() {
    gemui::Desktop* d = desktop();
    if (!d || !gemui::falconLook()) {
        for (int n = 0; n < 128; ++n) depth_[size_t(n)] = held_[size_t(n)] ? kPressFrames : 0;
        return;
    }
    if (animTimer_) return;
    d->repeat(animTimer_, 15, 15, [this, alive = alive_] {
        if (!*alive) return false;
        bool moving = false;
        for (int n = 0; n < 128; ++n) {
            uint8_t& v = depth_[size_t(n)];
            const uint8_t to = held_[size_t(n)] ? kPressFrames : 0;
            if (v == to) continue;
            v = uint8_t(v < to ? v + 1 : v - 1);
            moving = moving || v != to;
        }
        repaint();
        if (!moving) animTimer_ = 0;
        return moving;
    });
}

void Keyboard::setNoteNames(const std::array<std::string, 12>& names) {
    if (names == names_) return;  // MainWindow::refresh sets them at each change of anything
    names_ = names;
    repaint();
}

std::string Keyboard::noteName(int note) const {
    // MIDI numbering: note 60 is C4.
    return names_[size_t(note % 12)] + std::to_string(note / 12 - 1);
}

// The 48 keys of the four octaves shown (more in a wider window), each white key followed by the black key after it, with their boxes in
// desktop pixels.
std::vector<Keyboard::Key> Keyboard::keys() const {
    // Semitones of the white keys in an octave, and of the black key that follows each one (-1: none after E and B).
    static constexpr int kWhite[7] = {0, 2, 4, 5, 7, 9, 11};
    static constexpr int kBlackAfter[7] = {1, 3, -1, 6, 8, 10, -1};
    const int kbOct = firstOctave();  // usable window: C6-B9 at most with four octaves
    const int base = (kbOct + 1) * 12;
    // flex:1: the 28 white keys have the same width, to the nearest 1/64 of a pixel (Blink); the black ones are placed
    // in percent, truncated to 1/64. A key width set: the same, from 28 keys of that width.
    const double w = keyW_ > 0 ? keyW_ * 28 : box().w, keyW = keyUnit();
    const int whites = whiteKeys();
    // Wheels wider than a key: the keys after them share the rest of the box, the black ones placed as
    // above on that width.
    const bool slot = wheels_ && wheelSlot_ > 0 && whites > 2;
    const double x0 = box().x + 2 * wheelSlot(), kw = slot ? (box().x + w - x0) / (whites - 2) : keyW;
    std::vector<Key> out;
    for (int o = 0; o < octavesShown(); ++o)
        for (int k = 0; k < 7; ++k) {
            const int i = o * 7 + k;
            if (i >= whites) break;
            if (wheels_ && i < 2) continue;  // the wheels in place of C and D, C# and D# with them
            if (slot) {
                const double kx = x0 + (i - 2) * kw;
                out.push_back({base + o * 12 + kWhite[k], false, {kx, box().y, kw, box().h}});
                if (kBlackAfter[k] >= 0 && i + 1 < whites)
                    out.push_back({base + o * 12 + kBlackAfter[k], true,
                                   {floor64(kx + kw * 0.68), box().y, floor64(kw * 0.62), floor64(box().h * 0.58)}});
                continue;
            }
            out.push_back({base + o * 12 + kWhite[k], false, {box().x + i * keyW, box().y, keyW, box().h}});
            // Not after the last white key shown: it would stick out of the keyboard (a wider one).
            if (kBlackAfter[k] >= 0 && i + 1 < whites) {
                // Black key from 68 % of its white key, 62 % of a white key wide (buildKbd's inline style, which
                // overrides the 60 % of the .bk rule), 58 % of the height.
                const double left = floor64(w * (i + 0.68) / 28);
                out.push_back({base + o * 12 + kBlackAfter[k], true,
                               {box().x + left, box().y, floor64(w * 0.62 / 28), floor64(box().h * 0.58)}});
            }
        }
    return out;
}

void Keyboard::setKeyWidth(double w) {
    w = std::max(0.0, w);
    if (w == keyW_) return;
    keyW_ = w;
    repaint();
}

void Keyboard::setWheelSlot(double w) {
    w = std::max(0.0, w);
    if (w == wheelSlot_) return;
    wheelSlot_ = w;
    repaint();
}

double Keyboard::wheelSlot() const noexcept { return wheelSlot_ > 0 ? wheelSlot_ : keyUnit(); }

// Ten octaves at most, 0 to 9 (Indus, 24/12/2026 07:55, at 50 %, full, octaves up to 16 drawn): a box wider
// than ten octaves of keys of the width set makes the keys wider.
constexpr int kMaxWhiteKeys = 70;

double Keyboard::keyUnit() const noexcept {
    return keyW_ > 0 ? std::max(keyW_, std::floor(box().w / kMaxWhiteKeys * 64) / 64) : std::round(box().w / 28 * 64) / 64;
}

int Keyboard::whiteKeys() const noexcept {
    return keyW_ > 0 ? std::clamp(int((box().w + 1e-9) / keyUnit()), 28, kMaxWhiteKeys) : 28;
}

void Keyboard::setBend(int v) {
    v = std::clamp(v, -8192, 8191);
    if (v == bend_) return;
    bend_ = v;
    repaint();
}

void Keyboard::setMod(int v) {
    v = std::clamp(v, 0, 127);
    if (v == mod_) return;
    mod_ = v;
    repaint();
}

// Each wheel in the place of a white key, 8 px in from its sides, 7 px from the top and bottom.
gemui::Rect Keyboard::wheelRect(int wheel) const {
    const double keyW = wheelSlot();
    return gemui::Box{box().x + wheel * keyW + 8, box().y + 7, keyW - 16, box().h - 14}.snapped();
}

int Keyboard::wheelAt(Point pt) const {
    if (!wheels_) return -1;
    const double keyW = wheelSlot();
    if (pt.y < box().y || pt.y >= box().bottom() || pt.x < box().x || pt.x >= box().x + 2 * keyW) return -1;
    return pt.x < box().x + keyW ? 0 : 1;
}

// The wheel's value from a y in its slot (top: +8191 or 127, bottom: -8192 or 0); the callback only when it changes.
void Keyboard::wheelTo(int wheel, int y) {
    const Rect r = wheelRect(wheel);
    const double t = std::clamp(1.0 - double(y - r.y) / std::max(1, r.h - 1), 0.0, 1.0);  // 1 at the top
    if (wheel == 0) {
        const int v = std::clamp(int(std::lround((t * 2 - 1) * 8192)), -8192, 8191);
        if (v == bend_) return;
        bend_ = v;
        if (onBend) onBend(v);
    } else {
        const int v = int(std::lround(t * 127));
        if (v == mod_) return;
        mod_ = v;
        if (onMod) onMod(v);
    }
    repaint();
}

// Relative drag: the value at the press (dragT0_) moved by the distance from the press (dragY0_), not jumped to y.
void Keyboard::wheelDrag(int wheel, int y) {
    const Rect r = wheelRect(wheel);
    const double t = std::clamp(dragT0_ - double(y - dragY0_) / std::max(1, r.h - 1), 0.0, 1.0);
    wheelTo(wheel, int(std::lround(r.y + (1.0 - t) * std::max(1, r.h - 1))));
}

namespace {
// The pictures of the keys and of the wheels (Indus, 04/12/2026 05:13-05:17: « Dans les assets, on pourrait ajouter
// [...] Les touches du Clavier (mono et color), L'animation des molettes (mono et color) »), in
// assets/icons/keyboard/, drawn anchored at their top left corner (gemui::drawAnchored), the note names over them.
// Each is the largest key drawn (white 45 × 110, black 28 × 64): a narrower key keeps its right and bottom edges.
using gemui::AssetImage;
// ST look: up, held (halftone), out of the chip's range (hatched).
const AssetImage kMonoWhite[3] = {AssetImage("icons/keyboard/piano-white.png"),
                                  AssetImage("icons/keyboard/piano-white-held.png"),
                                  AssetImage("icons/keyboard/piano-white-off.png")};
const AssetImage kMonoBlack[3] = {AssetImage("icons/keyboard/piano-black.png"),
                                  AssetImage("icons/keyboard/piano-black-held.png"),
                                  AssetImage("icons/keyboard/piano-black-off.png")};
// Color look: up, half way down, down (depth 0 to kPressFrames), out of the chip's range.
const AssetImage kColorWhite[4] = {AssetImage("icons/keyboard/color-piano-white-0.png"),
                                   AssetImage("icons/keyboard/color-piano-white-1.png"),
                                   AssetImage("icons/keyboard/color-piano-white-2.png"),
                                   AssetImage("icons/keyboard/color-piano-white-off.png")};
const AssetImage kColorBlack[4] = {AssetImage("icons/keyboard/color-piano-black-0.png"),
                                   AssetImage("icons/keyboard/color-piano-black-1.png"),
                                   AssetImage("icons/keyboard/color-piano-black-2.png"),
                                   AssetImage("icons/keyboard/color-piano-black-off.png")};
// The wheels' frames, one under the other: the pitch bend's 129 (frame 64 at rest, one per 128 of the bend), the
// modulation's 128 (its value); ST then Color.
const AssetImage kWheels[2][2] = {{AssetImage("icons/keyboard/wheel-bend.png"), AssetImage("icons/keyboard/wheel-mod.png")},
                                  {AssetImage("icons/keyboard/color-wheel-bend.png"),
                                   AssetImage("icons/keyboard/color-wheel-mod.png")}};
Rect whole(const AssetImage& a) { return {0, 0, a.w(), a.h()}; }
// A colour scaled by f (0 black, 1 itself, above 1 towards white): the pads' keys in Color.
Color shade(Color c, double f) noexcept {
    auto ch = [&](int sh) {
        const double v = double((c >> sh) & 0xFF);
        const double o = f <= 1 ? v * std::max(0.0, f) : v + (255 - v) * std::min(1.0, f - 1);
        return uint32_t(std::clamp(std::lround(o), 0L, 255L));
    };
    return gemui::rgb(ch(16), ch(8), ch(0));
}
}  // namespace

// The wheel's frame in its slot: the picture of the wheel at its value.
void Keyboard::paintWheelFrame(Painter& p, int wheel, bool color) const {
    const Rect slot = wheelRect(wheel);
    const AssetImage& img = kWheels[color ? 1 : 0][wheel];
    const int frames = wheel == 0 ? 129 : 128;
    const int f = wheel == 0 ? std::clamp(int(std::lround(bend_ / 128.0)) + 64, 0, 128) : std::clamp(mod_, 0, 127);
    const int fh = img.h() / frames;
    gemui::drawAnchored(p, slot, img, {0, f * fh, img.w(), fh}, 1, 1);
}

void Keyboard::paintWheel(Painter& p, int wheel) const {
    const Rect slot = wheelRect(wheel);
    // The slot: a frame 1 px out, the wheel framed inside (its picture).
    p.frame({slot.x - 2, slot.y - 2, slot.w + 4, slot.h + 4}, 1, colors::kBlack);
    paintWheelFrame(p, wheel, false);
}

void Keyboard::paintWheelColor(Painter& p, int wheel) const {
    const Rect slot = wheelRect(wheel);
    // The slot sunk in the face, black inside; the cylinder's picture in it.
    gemui::relief(p, {slot.x - 3, slot.y - 3, slot.w + 6, slot.h + 6}, false, 2);
    p.fill({slot.x - 1, slot.y - 1, slot.w + 2, slot.h + 2}, gemui::rgb(0x20, 0x20, 0x20));
    paintWheelFrame(p, wheel, true);
}

void Keyboard::paintColor(Painter& p) {
    const auto ks = keys();
    if (wheels_) {
        const double keyW = wheelSlot();
        const Rect area = gemui::Box{box().x, box().y, 2 * keyW, box().h}.snapped();
        p.fill(area, gemui::colors::kFace);
        p.frame(area, 1, gemui::colors::kBlack);
        gemui::relief(p, {area.x + 1, area.y + 1, area.w - 2, area.h - 2}, true, 1);
        paintWheelColor(p, 0);
        paintWheelColor(p, 1);
    }
    auto nope = [](int note) { return note < kPlayLo || note > kPlayHi; };
    // A held key: tinted blue, pushed in (its front shorter, a shadow at its top), by depth_ frames out of kPressFrames:
    // the pictures of each depth; their front's height kept at the bottom.
    for (const Key& k : ks) {
        if (k.black) continue;
        const int d = nope(k.note) ? 0 : depth_[size_t(k.note)];
        const AssetImage& img = kColorWhite[nope(k.note) ? 3 : d];
        const int lip = int(std::lround(6 - 4.0 * d / kPressFrames));
        gemui::drawAnchored(p, k.box.snapped(), img, whole(img), 2, lip + 1);
        const std::string name = noteName(k.note);
        const double tw = Font::width(name, 9);
        const Color ink = nope(k.note) ? colors::kGreyDisabled : colors::kBlack;
        p.text(name, k.box.x + (k.box.w - tw) / 2, k.box.bottom() - 1 - 6 - 2 - 9 + (d >= kPressFrames ? 1 : 0), 9, ink);
    }
    for (const Key& k : ks) {
        if (!k.black) continue;
        const int d = nope(k.note) ? 0 : depth_[size_t(k.note)];
        const AssetImage& img = kColorBlack[nope(k.note) ? 3 : d];
        const int lip = int(std::lround(7 - 5.0 * d / kPressFrames));
        gemui::drawAnchored(p, k.box.snapped(), img, whole(img), 3, lip + 1);
    }
}

// The ST look: the wheels, then the white keys and the black keys over them; held keys in halftone, keys out of the
// chip's range hatched (their pictures), the note names at the bottom. The Color look is paintColor.
void Keyboard::paint(Painter& p) {
    if (gemui::falconLook()) {
        paintColor(p);
        return;
    }
    const auto ks = keys();
    if (wheels_) {
        const double keyW = wheelSlot();
        const Rect area = gemui::Box{box().x, box().y, 2 * keyW, box().h}.snapped();
        p.fill(area, colors::kWhite);
        p.fill({area.x, area.y, area.w, 2}, colors::kBlack);
        p.fill({area.x, area.bottom() - 2, area.w, 2}, colors::kBlack);
        p.fill({area.x, area.y, 1, area.h}, colors::kBlack);
        paintWheel(p, 0);
        paintWheel(p, 1);
    }
    auto nope = [](int note) { return note < kPlayLo || note > kPlayHi; };
    auto state = [&](int note) { return nope(note) ? 2 : held_[size_t(note)] ? 1 : 0; };
    for (const Key& k : ks) {
        if (k.black) continue;
        // Borders of 1 px at the sides and 2 px above and below; the patterns from the corner of the padding box.
        const AssetImage& img = kMonoWhite[state(k.note)];
        gemui::drawAnchored(p, k.box.snapped(), img, whole(img), 1, 2);
        const std::string name = noteName(k.note);
        const double tw = Font::width(name, 9);
        const Color ink = nope(k.note) ? colors::kGreyDisabled : colors::kBlack;
        // Name centred, its 9 px line above the 2 px bottom border and a 3 px margin.
        p.text(name, k.box.x + (k.box.w - tw) / 2, k.box.bottom() - 2 - 3 - 9, 9, ink);
    }
    // Black keys after all the white ones: they are drawn over them.
    for (const Key& k : ks) {
        if (!k.black) continue;
        const AssetImage& img = kMonoBlack[state(k.note)];
        gemui::drawAnchored(p, k.box.snapped(), img, whole(img), 0, 0);
    }
}

std::optional<Keyboard::Key> Keyboard::keyAt(Point pt) const {
    const auto ks = keys();
    for (const Key& k : ks)
        if (k.black && k.box.snapped().contains(pt)) return k;
    for (const Key& k : ks)
        if (!k.black && k.box.snapped().contains(pt)) return k;
    return std::nullopt;
}

int Keyboard::noteAt(Point pt) const {
    const auto k = keyAt(pt);
    return k ? k->note : -1;
}

Box Keyboard::keyBoxAt(Point pt) const {
    const auto k = keyAt(pt);
    return k ? k->box : box();
}

std::string Keyboard::tipAt(Point pt) const {
    if (const int w = wheelAt(pt); w >= 0)
        return w == 0 ? "Pitch bend: drag up or down; back to the centre on release"
                      : "Modulation wheel (CC 1): drag up or down";
    const int n = noteAt(pt);
    if (n < 0) return {};
    const std::string nm = noteName(n);
    if (n < kPlayLo || n > kPlayHi) return nm + ": out of the chip range (B0 to C9)";
    return nm;
}

// Right button: the context menu. Left button: a wheel grabbed, or a key played (onPress).
void Keyboard::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Right) {
        if (onContext) onContext(e.pos);
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    dragWheel_ = wheelAt(e.pos);
    if (dragWheel_ >= 0) {  // the value stays: only a vertical move changes it
        dragY0_ = e.pos.y;
        dragT0_ = dragWheel_ == 0 ? (bend_ + 8192) / 16383.0 : mod_ / 127.0;
        return;
    }
    dragNote_ = noteAt(e.pos);
    if (dragNote_ >= 0 && onPress) onPress(dragNote_);
}

void Keyboard::mouseDrag(const gemui::MouseEvent& e) {
    if (dragWheel_ >= 0) {
        wheelDrag(dragWheel_, e.pos.y);
        return;
    }
    if (dragNote_ < 0) return;
    const int n = noteAt(e.pos);
    if (n < 0 || n == dragNote_) return;
    // Glissando: the note follows the pointer.
    if (onRelease) onRelease(dragNote_);
    dragNote_ = n;
    if (onPress) onPress(n);
}

// The end of a press (also mouseCancel): the pitch bend wheel back to 0, the note held released.
void Keyboard::mouseUp(const gemui::MouseEvent&) {
    if (dragWheel_ == 0 && bend_ != 0) {  // the pitch bend wheel springs back
        bend_ = 0;
        if (onBend) onBend(0);
        repaint();
    }
    dragWheel_ = -1;
    if (dragNote_ >= 0 && onRelease) onRelease(dragNote_);
    dragNote_ = -1;
}

// ------------------------------------------------------------------------------------------------- Pads

void Pads::setLabels(const std::array<std::string, 8>& labels) {
    if (labels == labels_) return;
    labels_ = labels;
    repaint();
}

void Pads::setTips(const std::array<std::string, 8>& tips) { tips_ = tips; }

void Pads::setEmpty(const std::array<bool, 8>& empty) {
    if (empty == empty_) return;
    empty_ = empty;
    repaint();
}

void Pads::setHeld(int pad, bool held) {
    if (pad < 0 || pad >= 8 || held_[size_t(pad)] == held) return;
    held_[size_t(pad)] = held;
    repaint();
}

void Pads::clearHeld() {
    held_.fill(false);
    repaint();
}

Box Pads::padBox(int i) const noexcept {
    // Eight equal columns with seven 4 px gaps.
    const double w = (box().w - 7 * 4) / 8;
    return {box().x + i * (w + 4), box().y, w, box().h};
}

int Pads::padAt(Point pt) const noexcept {
    for (int i = 0; i < 8; ++i)
        if (padBox(i).snapped().contains(pt)) return i;
    return -1;
}

Box Pads::padBoxAt(Point pt) const noexcept {
    const int i = padAt(pt);
    return i >= 0 ? padBox(i) : box();
}

void Pads::paint(Painter& p) {
    for (int i = 0; i < 8; ++i) {
        const Box b = padBox(i);
        const Rect r = b.snapped();
        const bool dim = empty_[size_t(i)];
        if (dim) p.beginOpacity(r, 0.45);
        const std::string& t = labels_[size_t(i)];
        if (gemui::falconLook()) {
            // In Color, drawn as the keyboard's white keys (Indus, 20/11/2026 03:05, choice 2): the face, a
            // light left edge, a shaded right edge and the front at the bottom; struck, the keys' blue, pushed in
            // (a shorter front, a shadow at the top).
            const bool down = held_[size_t(i)];
            const Color face = down ? gemui::rgb(0x9C, 0xB8, 0xF0) : colors::kPaper;
            p.fill(r, colors::kBlack);
            const Rect in = r.inset(1);
            const int lip = down ? 2 : 6;
            p.fill(in, face);
            for (int y = 0; y < lip; ++y) p.fill({in.x, in.bottom() - lip + y, in.w, 1}, shade(face, 0.86 - 0.05 * y));
            p.fill({in.right() - 1, in.y, 1, in.h - lip}, shade(face, 0.82));
            p.fill({in.x, in.y, 1, in.h - lip}, down ? shade(face, 0.78) : colors::kPaper);
            if (down)
                for (int y = 0; y < 7; ++y) p.fill({in.x, in.y + y, in.w, 1}, shade(face, 0.55 + 0.45 * y / 7.0));
            p.text(t, b.x + (b.w - Font::width(t, 11)) / 2, b.y + (b.h - 11) / 2 - 2 + (down ? 1 : 0), 11,
                   colors::kBlack);
        } else {
            p.fill(r, held_[size_t(i)] ? colors::kGrey : colors::kWhite);
            p.frame(r, 2, colors::kBlack);
            p.text(t, b.x + (b.w - Font::width(t, 11)) / 2, b.y + (b.h - 11) / 2, 11, colors::kBlack);
        }
        if (dim) p.endOpacity();
    }
}

std::string Pads::tipAt(Point pt) const {
    const int i = padAt(pt);
    return i < 0 ? std::string() : tips_[size_t(i)];
}

void Pads::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Right) {
        if (onContext) onContext(e.pos);
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    down_ = padAt(e.pos);
    if (down_ < 0) return;
    setHeld(down_, true);
    if (onPress) onPress(down_);
}

void Pads::mouseDrag(const gemui::MouseEvent& e) {
    // The pad is released when the pointer leaves it (pointerleave of the prototype).
    if (down_ >= 0 && !padBox(down_).snapped().contains(e.pos)) mouseUp(e);
}

void Pads::mouseUp(const gemui::MouseEvent&) {
    if (down_ < 0) return;
    const int pad = down_;
    down_ = -1;
    setHeld(pad, false);
    if (onRelease) onRelease(pad);
}

// ------------------------------------------------------------------------------------------- AdsrCurve

void AdsrCurve::setShape(const Shape& s) {
    if (s == shape_) return;
    shape_ = s;
    repaint();
}

// Only the points with a stage are kept.
void AdsrCurve::setLive(std::span<const LivePoint> points) {
    std::vector<LivePoint> next;
    for (const LivePoint& pt : points)
        if (pt.stage > 0) next.push_back(pt);
    // Level changes of 2 % or less of each point within the same stage do not repaint.
    const bool same = next.size() == live_.size() &&
                      std::equal(next.begin(), next.end(), live_.begin(), [](const LivePoint& a, const LivePoint& b) {
                          return a.stage == b.stage && std::fabs(a.level - b.level) <= 0.02;
                      });
    if (same) return;
    live_ = std::move(next);
    repaint();
}

// The engine reports a stage and a level, not a time: the time is found back on the drawn shape (the attack and decay
// lines are straight, the sustain is drawn at the middle of its 400 ms).
double AdsrCurve::liveTime(const Shape& s, int stage, double level) noexcept {
    constexpr double HOLD = kHoldMs;
    const double a = s.attackMs, d0 = s.decayMs, r = s.releaseMs;
    const double sus = std::clamp(s.sustain, 0.0, 1.0), lv = std::clamp(level, 0.0, 1.0);
    const double t1 = a, t2 = a + d0, t3 = t2 + HOLD;
    // On the decay line: the time where it crosses the level.
    auto onDecay = [&] { return t1 + (d0 > 0 && sus < 1 ? (1 - lv) / (1 - sus) * d0 : 0); };
    switch (stage) {
    case 1: return a > 0 ? lv * a : 0;
    case 2: return onDecay();
    case 3: return t2 + HOLD / 2;
    case 4:
        // A note released before its sustain falls from a level above it: the point goes on down the decay line,
        // which crosses that level, then takes the release line at the sustain level (Indus, 24/10/2026 09:11).
        // A level at the sustain's (within rounding) is on the release line. With no sustain (S = 0 %), the release
        // line lies at level 0 and a released note left before its sustain (from the sustain, it stops at once): its
        // point goes down the decay line to its end, where the note stops. Under 0.5 % it jumped to the end of the
        // release line for its last milliseconds (Indus, 24/10/2026 14:58).
        if (sus <= 0 || lv > sus + 0.005) return onDecay();
        return t3 + (r <= 0 ? 0 : std::max(0.0, 1 - lv / sus) * r);
    default: return -1;
    }
}

void AdsrCurve::paint(Painter& p) {
    // Canvas of the rounded size of the box (cv.width = round(width)): 52 px high in the prototype, 74 under the ADSR
    // frame (sixth DAW test).
    const int W = int(std::lround(box().w)), H = int(std::lround(box().h));
    const int ox = snap(box().x), oy = snap(box().y);
    // Margins in canvas pixels (top and bottom, left and right, the letters' strip at the bottom) and the time drawn
    // for the sustain, in ms. The time axis spans A + D + HOLD + R; the level axis runs from BOT (0) up to PAD (1).
    constexpr double PAD = 5, PADX = 12, LAB = 11, HOLD = kHoldMs;
    const Shape& s = shape_;
    const double a = s.attackMs, d0 = s.decayMs, r = s.releaseMs;
    const double sus = std::clamp(s.sustain, 0.0, 1.0);
    const double total = a + d0 + HOLD + r;
    const double BOT = H - PAD - LAB;
    auto X = [&](double ms) { return PADX + (W - 2 * PADX) * ms / total; };
    auto Y = [&](double l) { return BOT - (BOT - PAD) * l; };
    const double t1 = a, t2 = a + d0, t3 = a + d0 + HOLD, t4 = total;
    auto px = [](double v) { return int(std::floor(v)); };  // Math.round(v) + 0.5: the pixel of v rounded
    auto rnd = [](double v) { return int(std::floor(v + 0.5)); };
    auto line = [&](int x0, int y0, int x1, int y1, Color c) {
        p.line({ox + x0, oy + y0}, {ox + x1, oy + y1}, c);
    };

    // Guides: sustain level and end of each segment.
    line(px(PADX), px(Y(sus)), px(W - PADX) - 1, px(Y(sus)), colors::kCurveGuide);
    for (double t : {t1, t2, t3}) {
        if (t <= 0 || t >= total) continue;
        line(px(X(t)), int(PAD), px(X(t)), int(BOT) - 1, colors::kCurveGuide);
    }

    // Not applicable: the ADSR ENVELOPE frame dims the whole drawing.
    const Color ink = colors::kBlack;
    int cx = rnd(X(0)), cy = rnd(Y(0));
    auto to = [&](double x, double y) {
        const int nx = rnd(x), ny = rnd(y);
        line(cx, cy, nx, ny, ink);
        cx = nx;
        cy = ny;
    };
    if (s.chip) {
        // Steps: the register takes only sixteen levels. From level l0 at time ta to l1 at tb: one riser per level
        // crossed, evenly spaced in time, as a staircase of vertical and horizontal lines.
        auto steps = [&](double ta, double tb, double l0, double l1) {
            const int n0 = int(std::lround(l0 * 15)), n1 = int(std::lround(l1 * 15));
            const int count = std::abs(n1 - n0);
            if (count == 0 || tb - ta <= 0) {
                to(X(tb), Y(l1));
                return;
            }
            const int dir = n1 > n0 ? 1 : -1;
            for (int k = 1; k <= count; ++k) {
                const int n = n0 + dir * k;
                const double t = ta + (tb - ta) * k / count;
                to(X(t), Y((n - dir) / 15.0));
                to(X(t), Y(n / 15.0));
            }
        };
        steps(0, t1, 0, 1);
        steps(t1, t2, 1, sus);
        to(X(t3), Y(sus));
        steps(t3, t4, sus, 0);
    } else {
        to(X(t1), Y(1));
        to(X(t2), Y(sus));
        to(X(t3), Y(sus));
        to(X(t4), Y(0));
    }

    // Letters under each segment wide enough (9 px GEM font; the prototype uses the system's monospaced font).
    auto letter = [&](double ta, double tb, const char* c) {
        if (X(tb) - X(ta) < 8) return;
        p.textAt(c, ox + (X(ta) + X(tb)) / 2 - 2, oy + H - 2, 9, ink);
    };
    letter(0, t1, "A");
    letter(t1, t2, "D");
    letter(t2, t3, "S");
    letter(t3, t4, "R");

    // Position of each voice sounding, the newest drawn last, over the others: the point stops on the plateau
    // as long as the note holds. The time is found back from the level, as if each segment were a straight line:
    // attack 0 → 1, decay 1 → S, the middle of the plateau for the sustain, release S → 0 (above S, the decay line:
    // liveTime).
    for (auto it = live_.rbegin(); it != live_.rend() && !s.off; ++it) {
        const double lv = std::clamp(it->level, 0.0, 1.0);
        const double t = liveTime(s, it->stage, lv);
        if (t >= 0) {
            const int x = rnd(X(std::clamp(t, 0.0, total))), y = rnd(Y(lv));
            // Green in Color, black in monochrome (Indus, 02/12/2026).
            const gemui::Color ink = gemui::falconLook() ? colors::kGreen : colors::kBlack;
            p.fill({ox + x - 1, oy + int(PAD), 3, int(BOT - PAD)}, ink);
            // Disc of radius 3.5 centred on pixel (x, y).
            for (int dy = -3; dy <= 3; ++dy)
                for (int dx = -3; dx <= 3; ++dx)
                    if (dx * dx + dy * dy <= 12) p.pixel(ox + x + dx, oy + y + dy, ink);
        }
    }
}

// --------------------------------------------------------------------------------------------- DrumWave

namespace {

// Line of text of a waveform, in the GEM 6×6 font at the screen's pixels (third DAW test, items 23 and 30): at
// the place and on the baseline it has in the design (kW × kH, stretched to the inside of the box), on a white band so
// that the drawing under it does not bite into the letters. While it is too wide, the clause after its last ", " or
// " / " goes, then the characters that do not fit.
// The line of text in the interface language, clause by clause (the parts between ", " and " / "), the sample's name
// as it is: "sample 1: kick, 40 bytes, ..." is "sample 1:", the name, then "40 bytes" and so on.
std::string captionText(std::string_view text, std::string_view name) {
    std::string out;
    size_t from = 0;
    if (const size_t at = name.empty() ? std::string_view::npos : text.find(name); at != std::string_view::npos) {
        out += gemui::uiText(text.substr(0, at));
        out += name;
        from = at + name.size();
    }
    for (;;) {
        size_t at = std::string_view::npos, len = 0;
        for (const std::string_view sep : {", ", " / "})
            if (const size_t a = text.find(sep, from); a < at) at = a, len = sep.size();
        if (at != from) out += gemui::uiText(text.substr(from, at == std::string_view::npos ? at : at - from));
        if (at == std::string_view::npos) break;
        out += text.substr(at, len);
        from = at + len;
    }
    return out;
}

// Draws `caption` (translated by captionText, with the sample's `name`) as described above captionText: 8 design
// columns in from the left, on `baseline` of the design, shortened clause by clause to fit, on its white band.
void drawCaption(Painter& p, const Rect& r, int designW, int designH, std::string_view caption, int baseline,
                 std::string_view name) {
    std::string text = captionText(caption, name);
    const gemui::RawText raw;  // translated: measured and drawn as it is
    const Rect in = r.inset(2);
    const double x = in.x + 8.0 * in.w / designW;
    const double advance = Font::advance(10, gemui::Face::kSmall);
    const size_t fit = size_t(std::max(0.0, std::floor((in.right() - 2 - x) / advance)));
    while (text.size() > fit) {
        size_t cut = 0;
        for (const char* sep : {", ", " / "})
            if (const size_t at = text.rfind(sep); at != std::string::npos) cut = std::max(cut, at);
        if (cut == 0) {
            text.resize(fit);
            break;
        }
        text.resize(cut);
    }
    const int y = in.y + int(std::lround(double(baseline) * in.h / designH));
    // Glyphs: the 6 rows up to the baseline; the band leaves 2 px around them, 1 px under.
    const int left = int(std::floor(x)) - 2;
    const int w = int(std::ceil(x + Font::width(text, 10, 0, gemui::Face::kSmall))) + 1 - left;
    p.fill(Rect{left, y - 7, w, 9}.intersect(in), colors::kWhite);
    p.textAt(text, x, y, 10, colors::kBlack, 0, gemui::Face::kSmall);
}

// Row v of the design (designH rows) in the inside of the box.
int rowIn(const Rect& in, int designH, double v) { return in.y + int(std::lround(v * in.h / designH)); }

// Part of the inside of the box between rows top and bottom of the design (bottom excluded).
Rect bandIn(const Rect& in, int designH, int top, int bottom) {
    const int t = rowIn(in, designH, top);
    return {in.x, t, in.w, rowIn(in, designH, bottom) - t};
}

// Empty slot: the 352 × 8 frame at row y0 of the design (columns 4 to 356 of 360), in the inside of the box.
void drawEmptyFrame(Painter& p, const Rect& in, int designH, int y0) {
    const int x0 = in.x + int(std::lround(4.0 * in.w / 360)), x1 = in.x + int(std::lround(356.0 * in.w / 360));
    const int t = rowIn(in, designH, y0), b = rowIn(in, designH, y0 + 8);
    p.frame({x0, t, x1 - x0 + 1, b - t + 1}, 1, colors::kBlack);
}

// Column of sample i of n in `area`, the one drawWave draws it in.
int columnOf(const Rect& area, size_t n, size_t i) noexcept {
    const size_t w = size_t(std::max(1, area.w));
    const size_t c = n >= w ? i * w / n : (2 * i + 1) * w / (2 * n);
    return area.x + int(std::min(c, w - 1));
}

// A sample drawn over the columns of `area` at the painter's pixels (26/10/2026): before, a canvas of 360
// columns stretched into the box dropped or doubled columns and rows (a third of them in the GENERATOR frame), and its
// columns did not join, so the curve looked chopped. Now, with at least as many samples as columns, column x covers its
// samples, [n x / w, n (x + 1) / w), and the last one of the column before, from the lowest to the highest: the
// columns join where the wave jumps. With fewer samples, a line joins each sample to the next one (anti-aliased by
// the plugin's painter). level(i): height of sample i, 0 at the bottom of the area and 1 at its top;
// played(a, b): whether samples [a, b) are inside the part played (black), otherwise grey.
template <class Level, class Played>
void drawWave(Painter& p, const Rect& area, size_t n, Level level, Played played) {
    if (n == 0 || area.empty()) return;
    const auto y = [&area](double v) {
        return area.y + int(std::lround((1 - std::clamp(v, 0.0, 1.0)) * (area.h - 1)));
    };
    const auto ink = [&played](size_t a, size_t b) { return played(a, b) ? colors::kBlack : colors::kGreyDisabled; };
    const size_t w = size_t(area.w);
    if (n == 1) {
        p.fill({area.x, y(level(0)), area.w, 1}, ink(0, 1));
    } else if (n < w) {
        for (size_t i = 0; i + 1 < n; ++i)
            p.line({columnOf(area, n, i), y(level(i))}, {columnOf(area, n, i + 1), y(level(i + 1))}, ink(i, i + 1));
    } else {
        for (size_t x = 0; x < w; ++x) {
            const size_t a = n * x / w, b = std::max(a + 1, n * (x + 1) / w);
            double lo = level(a), hi = lo;
            for (size_t i = a ? a - 1 : 0; i < b; ++i) {
                lo = std::min(lo, level(i));
                hi = std::max(hi, level(i));
            }
            const int top = y(hi);
            p.fill({area.x + int(x), top, 1, y(lo) - top + 1}, ink(a, b));
        }
    }
}

// The part played of n samples, under the sample: grey lines at Start and End across `area` and the
// row above it, joined along that row when the part loops. Nothing when the part is not valid, or is the whole sample
// without a loop.
void drawPart(Painter& p, const Rect& area, size_t n, uint32_t start, uint32_t end, bool loop) {
    if (end <= start || end > n || (start == 0 && end == n && !loop)) return;
    const int xa = columnOf(area, n, start), xb = columnOf(area, n, end - 1);
    p.fill({xa, area.y - 1, 1, area.h + 1}, colors::kHint);
    p.fill({xb, area.y - 1, 1, area.h + 1}, colors::kHint);
    if (loop) p.fill({xa, area.y - 1, xb - xa + 1, 1}, colors::kHint);
}

}  // namespace

DrumWave::DrumWave() { setSample(0, {}); }

// The caption "slot n: name, N smp @ R Hz / 4-bit" ("slot n: empty"), its baseline moved for an empty slot.
void DrumWave::setSample(int slot, std::span<const uint8_t> data, double rateHz, std::string_view name) {
    nibbles_.assign(data.begin(), data.end());
    name_ = name;
    const std::string head = "slot " + std::to_string(slot + 1) + ": ";
    // The name first: the clauses after it go first when the line is too wide (drawCaption).
    const std::string named = head + (name.empty() ? "" : std::string(name) + ", ");
    if (data.empty()) {
        // An empty slot plays nothing: the "built-in DrumNoise" text of the prototype was wrong.
        caption_ = head + "empty";
        baseline_ = 14;
    } else {
        caption_ = named + std::to_string(data.size()) + " smp @ " + std::to_string(std::lround(rateHz)) +
                   " Hz / 4-bit";
        baseline_ = 10;
    }
    repaint();
}

void DrumWave::paint(Painter& p) {
    const Rect r = bounds();
    const Rect in = r.inset(2);
    p.frame(r, 2, colors::kBlack);
    p.fill(in, colors::kWhite);
    if (nibbles_.empty()) {
        drawEmptyFrame(p, in, kH, 20);  // strokeRect(4, 20, 352, 8) of the prototype
    } else {
        // The 4-bit values (0 at the bottom, 15 at the top) under the line of text, rows 13 to 46 of the design.
        drawWave(p, bandIn(in, kH, 13, 47), nibbles_.size(), [this](size_t i) { return nibbles_[i] / 15.0; },
                 [](size_t, size_t) { return true; });
    }
    drawCaption(p, r, kW, kH, caption_, baseline_, name_);
}

// -------------------------------------------------------------------------------------- EditableWave

void EditableWave::setPart(bool loop, uint32_t start, uint32_t end, bool whole) {
    loop_ = loop;
    start_ = start;
    end_ = end;
    if (whole) {
        viewA_ = 0;
        viewB_ = count();
        loopA_ = start;
        loopB_ = end;
    }
}

void EditableWave::setLoopPart(uint32_t loopStart, uint32_t loopEnd) {
    if (loopStart == loopA_ && loopEnd == loopB_) return;
    loopA_ = loopStart;
    loopB_ = loopEnd;
    repaint();
}

// The view's span scaled by `factor` (16 frames at least, the whole sample at most), keeping frame `at` under the same
// fraction of the width.
void EditableWave::zoom(double factor, double at) {
    const auto n = double(count());
    if (n < 2) return;
    const double a = viewA_, b = viewB_, span = std::clamp((b - a) * factor, std::min(n, 16.0), n);
    const double t = b > a ? std::clamp((at - a) / (b - a), 0.0, 1.0) : 0.5;
    double na = at - span * t;
    na = std::clamp(na, 0.0, n - span);
    viewA_ = uint32_t(std::lround(na));
    viewB_ = uint32_t(std::min(n, std::round(na + span)));
    if (viewB_ <= viewA_) viewB_ = std::min(uint32_t(n), viewA_ + 1);
    repaint();
}

void EditableWave::scroll(double frames) {
    const auto n = int64_t(count());
    const int64_t span = int64_t(viewB_) - int64_t(viewA_);
    const int64_t a = std::clamp<int64_t>(int64_t(viewA_) + std::llround(frames), 0, std::max<int64_t>(0, n - span));
    viewA_ = uint32_t(a);
    viewB_ = uint32_t(a + span);
    repaint();
}

void EditableWave::showAll() {
    viewA_ = 0;
    viewB_ = count();
    repaint();
}

int EditableWave::columnAt(uint32_t value) const noexcept {
    const size_t n = viewB_ - viewA_;
    if (n == 0) return area().x;
    const int64_t i = std::clamp<int64_t>(int64_t(value) - int64_t(viewA_), 0, int64_t(n) - 1);
    return columnOf(area(), n, size_t(i));
}

uint32_t EditableWave::valueAt(int x) const noexcept {
    const Rect r = area();
    const size_t n = viewB_ - viewA_;
    if (n == 0 || r.w <= 0) return viewA_;
    const double t = std::clamp(double(x - r.x) / double(r.w), 0.0, 1.0);
    return viewA_ + uint32_t(std::min<double>(double(n) - 1, std::floor(t * double(n))));
}

// The handles in the order they are tried (the loop's first when `loopFirst`, Shift held): the nearest within 4 px
// wins, ties going to the first tried. End handles are at their last frame (end - 1).
int EditableWave::handleAt(int x, bool loopFirst) const noexcept {
    const size_t n = count();
    if (!editable() || n == 0 || end_ <= start_ || end_ > n) return kNone;
    const auto inView = [this](uint32_t v) { return v >= viewA_ && v < viewB_; };
    struct H {
        int id;
        uint32_t v;
    };
    std::vector<H> hs;
    const bool loops = loop_ && loopB_ > loopA_;
    if (loops && loopFirst) hs = {{kLoopStart, loopA_}, {kLoopEnd, loopB_ - 1}, {kStart, start_}, {kEnd, end_ - 1}};
    else hs = {{kStart, start_}, {kEnd, end_ - 1}};
    if (loops && !loopFirst) {
        hs.push_back({kLoopStart, loopA_});
        hs.push_back({kLoopEnd, loopB_ - 1});
    }
    int best = kNone, dist = 5;
    for (const H& h : hs) {
        if (!inView(h.v)) continue;
        const int d = std::abs(columnAt(h.v) - x);
        if (d < dist) {
            dist = d;
            best = h.id;
        }
    }
    return best;
}

gemui::Pointer EditableWave::pointerAt(gemui::Point p) const noexcept {
    if (!editable()) return gemui::Pointer::Arrow;
    return grabbed_ != kNone || handleAt(p.x, false) != kNone ? gemui::Pointer::ResizeH : gemui::Pointer::Hand;
}

std::pair<uint32_t, uint32_t> EditableWave::view() const noexcept {
    const uint32_t all = count();
    const uint32_t a = std::min<uint32_t>(viewA_, all), b = std::clamp<uint32_t>(viewB_, a, all);
    return {a, b};
}

bool EditableWave::played(uint32_t a, size_t i, size_t j) const noexcept {
    const bool part = end_ > start_ && end_ <= count();
    return !part || (a + j > start_ && a + i < end_);
}

void EditableWave::paintPart(Painter& p, const Rect& band) const {
    const uint32_t all = count();
    const auto [a, b] = view();
    const size_t n = b - a;
    const bool part = end_ > start_ && end_ <= all;
    const bool whole = a == 0 && b == all;
    const bool ownLoop = loop_ && part && (loopA_ != start_ || loopB_ != end_) && loopB_ > loopA_;
    if (whole) {
        drawPart(p, band, all, start_, end_, loop_ && !ownLoop);
    } else if (part && !(start_ == 0 && end_ == all && !loop_)) {
        for (uint32_t v : {start_, end_ - 1})
            if (v >= a && v < b) p.fill({columnOf(band, n, v - a), band.y - 1, 1, band.h + 1}, colors::kHint);
    }
    if (ownLoop) {
        // The loop's own lines: black, dashed, joined along the row above the band.
        int xa = -1, xb = -1;
        for (uint32_t v : {loopA_, loopB_ - 1}) {
            if (v < a || v >= b) continue;
            const int x = columnOf(band, n, v - a);
            (v == loopA_ ? xa : xb) = x;
            for (int y = band.y - 1; y < band.y + band.h; y += 2) p.fill({x, y, 1, 1}, colors::kBlack);
        }
        const int x0 = loopA_ < a ? band.x : xa, x1 = loopB_ - 1 >= b ? band.right() - 1 : xb;
        if (x0 >= 0 && x1 >= x0) p.fill({x0, band.y - 1, x1 - x0 + 1, 1}, colors::kBlack);
    }
}

void EditableWave::mouseDown(const gemui::MouseEvent& e) {
    grabbed_ = e.button == gemui::MouseButton::Left ? handleAt(e.pos.x, e.mods.shift) : kNone;
    if (grabbed_ != kNone && onHandleStart) onHandleStart(grabbed_);
}

void EditableWave::mouseDrag(const gemui::MouseEvent& e) {
    if (grabbed_ == kNone) return;
    uint32_t v = valueAt(e.pos.x);
    if (grabbed_ == kEnd || grabbed_ == kLoopEnd) ++v;  // the frame after the last one played
    if (onHandle) onHandle(grabbed_, v);
}

void EditableWave::mouseUp(const gemui::MouseEvent& e) {
    if (grabbed_ != kNone) {
        grabbed_ = kNone;
        if (onHandleEnd) onHandleEnd();
        return;
    }
    if (editable() && e.button == gemui::MouseButton::Left && bounds().contains(e.pos) && onClick) onClick();
}

void EditableWave::mouseCancel() {
    if (grabbed_ == kNone) return;
    grabbed_ = kNone;
    if (onHandleEnd) onHandleEnd();
}

bool EditableWave::mouseWheel(const gemui::WheelEvent& e) {
    if (!editable() || count() < 2) return false;
    const double d = e.dy != 0 ? e.dy : e.dx;
    if (d == 0) return false;
    const double span = double(viewB_ - viewA_);
    if (e.mods.shift || e.dx != 0) scroll((d > 0 ? 1 : -1) * std::max(1.0, span / 8));
    else zoom(d > 0 ? 1.25 : 0.8, double(valueAt(e.pos.x)));
    return true;
}

// ------------------------------------------------------------------------------------------- DmaWave

DmaWave::DmaWave(bool loads) : loads_(loads) {
    if (loads_) setTip("Click to load a file into this slot");
    setSample(0, {}, 25033, false);
}

// Called at each refresh of the main window or the DMA window: the widget is repainted only when the sample, its slot,
// rate, format, part or name changed (the sample is kept for that comparison and for paint).
void DmaWave::setSample(int slot, std::span<const int8_t> data, double rateHz, bool stereo, bool loop, uint32_t start,
                        uint32_t end, std::string_view name) {
    if (slot == slot_ && rateHz == rate_ && stereo == stereo_ && loop == loop_ && start == start_ && end == end_ &&
        name == name_ && std::equal(data.begin(), data.end(), bytes_.begin(), bytes_.end()))
        return;
    // A new slot or a new length: the whole sample shown.
    const bool whole = slot != slot_ || stereo != stereo_ || data.size() != bytes_.size();
    slot_ = slot;
    rate_ = rateHz;
    stereo_ = stereo;
    name_ = name;
    bytes_.assign(data.begin(), data.end());
    setPart(loop, start, end, whole);
    repaint();
    // No "sample n:" in front: the slot buttons show the number (Indus, 29/10/2026 20:47). The name first:
    // the clauses after it go first when the line is too wide (drawCaption).
    const std::string named = name.empty() ? "" : name_ + ", ";
    if (data.empty()) {
        caption_ = loads_ ? "empty - click to load a file" : "empty";
        baseline_ = 16;
        return;
    }
    const size_t frames = data.size() / (stereo ? 2 : 1);
    const bool part = end > start && end <= frames;
    caption_ = named + std::to_string(data.size()) + " bytes, " +
               gemui::formatDecimal("%.2f s", double(frames) / rateHz) + gemui::formatDecimal(" at %.0f Hz, ", rateHz) +
               (stereo ? "stereo" : "mono") + (loop && part ? ", loop" : "");
    baseline_ = 10;
}

// Rows 14 to 54 of the design under the line of text.
Rect DmaWave::area() const noexcept { return bandIn(bounds().inset(2), kH, 14, 55); }

void DmaWave::paint(Painter& p) {
    const Rect r = bounds();
    const Rect in = r.inset(2);
    p.frame(r, 2, colors::kBlack);
    p.fill(in, colors::kWhite);
    const int ch = stereo_ ? 2 : 1;
    const size_t frames = bytes_.size() / size_t(ch);
    if (frames == 0) {
        drawEmptyFrame(p, in, kH, 24);
    } else {
        // One band per channel (the left one at the top), 1 px apart; ±128 spans the band around its middle line.
        // The part played first, under the sample; only the frames of the view.
        const Rect all = area();
        paintPart(p, all);
        const auto [a, b] = view();
        const int bh = all.h / ch;
        for (int c = 0; c < ch; ++c) {
            const Rect band{all.x, all.y + c * bh, all.w, bh - (ch > 1 ? 1 : 0)};
            const int mid = band.y + int(std::lround((1 - 128 / 255.0) * (band.h - 1)));
            p.fill({band.x, mid, band.w, 1}, colors::kHint);
            // Stereo bytes are interleaved, left first.
            drawWave(
                p, band, b - a,
                [&](size_t i) { return (bytes_[(a + i) * size_t(ch) + size_t(c)] + 128) / 255.0; },
                [&](size_t i, size_t j) { return played(a, i, j); });
            // In stereo, L or R at the top right of the band, on white like the line of text: the end of a
            // sample is usually quieter than its start.
            if (ch > 1) {
                const std::string mark = c == 0 ? "L" : "R";
                const double w = Font::width(mark, 10, 0, gemui::Face::kSmall);
                const double x = in.right() - 3 - w;
                const int y = band.y + 7;
                p.fill(Rect{int(std::floor(x)) - 2, y - 7, int(std::ceil(w)) + 4, 9}.intersect(band), colors::kWhite);
                p.textAt(mark, x, y, 10, colors::kBlack, 0, gemui::Face::kSmall);
            }
        }
    }
    drawCaption(p, r, kW, kH, caption_, baseline_, name_);
}

// ------------------------------------------------------------------------------------------- DigiWave

DigiWave::DigiWave() {
    setTip("Click to load a file into this slot");
    setSample(0, {}, 7800, false, 0, 0);
}

// Returns at once when nothing changed, so that a window may call it at every refresh.
void DigiWave::setSample(int slot, std::span<const uint8_t> data, double rateHz, bool loop, uint32_t start,
                         uint32_t end, std::string_view name) {
    if (slot == slot_ && rateHz == rate_ && loop == loop_ && start == start_ && end == end_ && name == name_ &&
        std::equal(data.begin(), data.end(), nibbles_.begin(), nibbles_.end()))
        return;
    // A new slot or a new length: the whole sample shown.
    const bool whole = slot != slot_ || data.size() != nibbles_.size();
    slot_ = slot;
    rate_ = rateHz;
    name_ = name;
    nibbles_.assign(data.begin(), data.end());
    setPart(loop, start, end, whole);
    repaint();
    // No "sample n:" in front: the slot buttons show the number. The name first: the clauses after it
    // go first when the line is too wide (drawCaption).
    const std::string named = name.empty() ? "" : name_ + ", ";
    if (data.empty()) {
        caption_ = "empty - click to load a file";
        baseline_ = 24;
        return;
    }
    const size_t n = data.size();
    const bool part = end > start && end <= n;
    caption_ = named + std::to_string(n) + " values, " + gemui::formatDecimal("%.2f s", double(n) / rateHz) +
               gemui::formatDecimal(" at %.0f Hz", rateHz) + (loop && part ? ", loop" : "");
    baseline_ = 10;
}

void DigiWave::setSource(std::span<const int8_t> source, bool show) {
    if (show == showSource_ && std::equal(source.begin(), source.end(), source_.begin(), source_.end())) return;
    showSource_ = show;
    source_.assign(source.begin(), source.end());
    repaint();
}

Rect DigiWave::area() const noexcept { return bandIn(bounds().inset(2), kH, 15, 70); }

void DigiWave::paint(Painter& p) {
    const Rect r = bounds();
    const Rect in = r.inset(2);
    p.frame(r, 2, colors::kBlack);
    p.fill(in, colors::kWhite);
    const size_t all = nibbles_.size();
    if (all == 0) {
        drawEmptyFrame(p, in, kH, 32);
    } else {
        // Values from 0 (bottom) to 15 (top) on rows 15 to 69 of the design; the part played first, under the sample
        // (a valid part: the values outside it grey). Only those of the view.
        const Rect band = area();
        paintPart(p, band);
        const auto [a, b] = view();
        const size_t n = b - a;
        const auto inPart = [&](size_t i, size_t j) { return played(a, i, j); };
        if (showSource_ && source_.size() == all)
            drawWave(p, band, n, [&](size_t i) { return (source_[a + i] + 128) / 255.0; }, inPart);
        else
            drawWave(p, band, n, [&](size_t i) { return nibbles_[a + i] / 15.0; }, inPart);
    }
    drawCaption(p, r, kW, kH, caption_, baseline_, name_);
}

// ------------------------------------------------------------- Rule, LearnBadge, Layer, Paragraph: after SidWaveGrid

// ------------------------------------------------------------------------------------------------ SidWaveGrid

namespace {
constexpr double kWaveDeadAlpha = 0.3;  // like #orngrid
constexpr Color kWaveBorder = gemui::rgb(0x99, 0x99, 0x99);
constexpr const char* kWaveHex = "0123456789ABCDEF";
}  // namespace

void SidWaveGrid::setState(const State& s) {
    if (s == st_) return;
    st_ = s;
    repaint();
}

Rect SidWaveGrid::cellRect(int step) const noexcept {
    const Rect r = bounds();
    return {r.x + step * (kCellW + kGap), r.y, kCellW, kBarH};
}

void SidWaveGrid::paint(Painter& p) {
    const Rect r = bounds();
    // Baseline of the digits: centred in each kDigitH strip under the bars.
    const Font::LineBox lb = Font::lineBox("0", 9);
    const int baseline = snap(r.y + kBarH + kGap + std::floor((kDigitH - lb.height()) / 2) + lb.ascent);
    const bool twoDigits = digitRows() > 1;
    for (int c = 0; c < kSteps; ++c) {
        const bool dead = c >= st_.length;  // beyond Steps (Base: its two steps)
        auto shade = [dead](Color k) { return dead ? gemui::mix(k, colors::kWhite, kWaveDeadAlpha) : k; };
        const Rect cr = cellRect(c);
        p.fill(cr, colors::kWhite);
        p.frame(cr, 1, shade(kWaveBorder));
        const int v = std::min<int>(st_.wave[size_t(c)], max_);
        const Rect in{cr.x + 1, cr.y + 1, cr.w - 2, cr.h - 2};
        const int h = std::min(in.h, notch_ * (v + (floor_ ? 1 : 0)));
        if (h > 0) p.fill({in.x, in.bottom() - h, in.w, h}, shade(colors::kBlack));
        if (!twoDigits) {
            if (v > 15) continue;
            // Volume in hexadecimal under the column (centred 6×6 text).
            const std::string t(1, kWaveHex[v]);
            const double dw = Font::width(t, 9, 0, gemui::Face::kSmall);
            p.textAt(t, cr.x + (cr.w - dw) / 2, baseline, 9, shade(colors::kBlack), 0, gemui::Face::kSmall);
            continue;
        }
        // Semitones: two hexadecimal digits, as wide as the column, so the odd steps on a second row lest
        // neighbouring values run together; centred under the column and kept inside the grid at both ends.
        const std::string t{kWaveHex[(v >> 4) & 15], kWaveHex[v & 15]};
        const double dw = Font::width(t, 9, 0, gemui::Face::kSmall);
        const double x = std::clamp(cr.x + (cr.w - dw) / 2, double(r.x), r.x + kWidth - dw);
        p.textAt(t, x, baseline + (c % 2) * kDigitH, 9, shade(colors::kBlack), 0, gemui::Face::kSmall);
    }
}

// Column under the point, the digit strip included; the 1 px gaps between columns belong to none.
int SidWaveGrid::stepAt(Point p) const noexcept {
    const Rect r = bounds();
    const int rx = int(std::floor(p.x)) - r.x;
    const int ry = int(std::floor(p.y)) - r.y;
    if (rx < 0 || ry < 0 || ry >= height()) return -1;
    const int c = rx / (kCellW + kGap);
    if (c >= kSteps || rx % (kCellW + kGap) >= kCellW) return -1;
    return c;
}

int SidWaveGrid::valueAt(double y) const noexcept {
    // 3 px per notch from the bottom of the bar (the FM wave's scale: 5 px over a floor): the top of the
    // column is the highest value.
    const Rect r = bounds();
    const double fromBottom = (r.y + kBarH - 1) - y;
    return std::clamp(int(std::ceil(fromBottom / notch_)) - (floor_ ? 1 : 0), 0, max_);
}

void SidWaveGrid::mouseDown(const gemui::MouseEvent& e) {
    const int c = stepAt(e.pos);
    if (c < 0 || st_.square) return;
    if (e.button == gemui::MouseButton::Right) {  // its slider, or the step returns to 0
        if (onMenu) onMenu(c, cellRect(c));
        else if (onSet) onSet(c, 0);
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    painting_ = true;
    if (onSet) onSet(c, valueAt(e.pos.y));
}

void SidWaveGrid::mouseDrag(const gemui::MouseEvent& e) {
    if (!painting_) return;
    const int c = stepAt(e.pos);
    if (c < 0) return;
    const int v = valueAt(e.pos.y);
    if (v != st_.wave[size_t(c)] && onSet) onSet(c, v);
}

void SidWaveGrid::mouseUp(const gemui::MouseEvent&) { painting_ = false; }

bool SidWaveGrid::mouseWheel(const gemui::WheelEvent& e) {
    const int c = stepAt(e.pos);
    if (c < 0 || e.dy == 0) return false;
    if (st_.square) return true;
    const int v = std::clamp(st_.wave[size_t(c)] + (e.dy < 0 ? 1 : -1), 0, max_);
    if (v == st_.wave[size_t(c)]) return true;
    if (onWheel) onWheel(c, v);
    else if (onSet) onSet(c, v);
    return true;
}

gemui::Pointer SidWaveGrid::pointerAt(Point p) const noexcept {
    return stepAt(p) >= 0 && !st_.square ? gemui::Pointer::Hand : gemui::Pointer::Arrow;
}

std::string SidWaveGrid::tipAt(Point p) const {
    const int c = stepAt(p);
    if (c < 0) return {};
    if (tipFor) return tipFor(c, st_.wave[size_t(c)]);
    const std::string head = "Step " + std::to_string(c + 1) + ": volume " + std::to_string(st_.wave[size_t(c)]);
    if (st_.square)
        return head + ". Square wave: the note's volume, then SID min vol. Choose Custom in the menu to draw a wave.";
    if (c >= st_.length) return head + " (after the wave end). Drag to draw, wheel to adjust.";
    return head + ". Drag to draw, wheel to adjust, right click for a slider.";
}

void Rule::paint(Painter& p) { p.fill(bounds(), colors::kBlack); }

void DottedRule::paint(Painter& p) {
    const Rect r = bounds();
    for (int x = r.x; x < r.x + r.w; x += 2) p.pixel(x, r.y, colors::kBlack);
}

void MemoryGauge::set(uint64_t used, uint64_t total, uint64_t budget, bool limited) {
    budget = std::max<uint64_t>(budget, 1);
    if (used == used_ && total == total_ && budget == budget_ && limited == limited_) return;
    used_ = used;
    total_ = total;
    budget_ = budget;
    limited_ = limited;
    repaint();
}

void MemoryGauge::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    p.frame(r, 2, colors::kBlack);
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    const bool over = limited_ && total_ > budget_;
    const uint64_t shown = over ? budget_ : std::min(limited_ ? used_ : total_, budget_);
    const int w = int(double(in.w) * double(shown) / double(budget_) + 0.5);
    p.fill({in.x, in.y, std::clamp(w, 0, in.w), in.h},
           over ? colors::kClip : limited_ ? colors::kBlack : colors::kGrey);
    // The slots: the chosen one in grey, a white notch after each one wide enough to be seen.
    if (seg_.empty() || in.w <= 0) return;
    const double scale = double(in.w) / double(std::max<uint64_t>(budget_, total_));
    double x = in.x;
    for (size_t k = 0; k < seg_.size(); ++k) {
        const double x1 = x + double(seg_[k]) * scale;
        const int a = int(std::lround(x)), b = std::min(in.right(), int(std::lround(x1)));
        if (int(k) == chosen_ && b > a) p.fill({a, in.y, std::max(1, b - a), in.h}, colors::kHint);
        if (b - a >= 3 && b < in.right()) p.fill({b - 1, in.y, 1, in.h}, colors::kWhite);
        x = x1;
    }
}

void MemoryGauge::setSegments(std::vector<uint64_t> bytes, std::vector<std::string> names, int chosen) {
    if (bytes == seg_ && names == segNames_ && chosen == chosen_) return;
    seg_ = std::move(bytes);
    segNames_ = std::move(names);
    chosen_ = chosen;
    repaint();
}

int MemoryGauge::segmentAt(int x) const noexcept {
    const Rect r = bounds();
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    if (seg_.empty() || in.w <= 0) return -1;
    const double scale = double(in.w) / double(std::max<uint64_t>(budget_, total_));
    double at = in.x;
    for (size_t k = 0; k < seg_.size(); ++k) {
        at += double(seg_[k]) * scale;
        if (x < at) return int(k);
    }
    return -1;
}

std::string MemoryGauge::tipAt(gemui::Point p) const {
    const int k = segmentAt(p.x);
    if (k < 0 || size_t(k) >= segNames_.size()) return tip();
    return segNames_[size_t(k)];
}

LearnBadge::LearnBadge() {
    setOnTop(true);
    setVisible(false);
    add(label_);
}

// Sized to its text, 8 px from the left and bottom edges of the desktop, and brought in front of the windows.
void LearnBadge::show(std::string text, int deskH) {
    constexpr int kBorder = 2, kPadY = 4, kPadX = 10;
    label_.setText(std::move(text));
    const int w = int(std::ceil(label_.naturalWidth())) + 2 * (kBorder + kPadX);
    const int h = label_.naturalHeight() + 2 * (kBorder + kPadY);
    setBounds({8, deskH - 8 - h, w, h});
    label_.setBounds({8 + kBorder + kPadX, deskH - 8 - h + kBorder + kPadY, w - 2 * (kBorder + kPadX),
                      label_.naturalHeight()});
    setVisible(true);
    toFront();
    repaint();
}

void LearnBadge::paint(Painter& p) {
    p.fill(bounds(), colors::kWhite);
    p.frame(bounds(), 2, colors::kBlack);
}

void Layer::setOpacity(double a) {
    if (a == opacity_) return;
    opacity_ = a;
    repaint();
}

void Paragraph::setText(std::string t) {
    if (t == text_) return;
    text_ = std::move(t);
    repaint();
}

void Paragraph::setLineHeight(double h) {
    lineHeight_ = h;
    repaint();
}

std::vector<std::string> Paragraph::lines() const {
    // Chromium line breaks: at spaces (removed at the end of a line), after a hyphen between two letters ("per-step")
    // and at line breaks (<br>).
    // The font is monospaced: the width is counted in characters. Each paragraph between two "\n" is cut into
    // segments (up to a space, or up to and including such a hyphen), added to the line while they fit.
    // The text is translated whole, then cut: the lines are drawn as they are.
    const int maxChars = std::max(1, int(box().w / Font::advance(12, gemui::Face::kSmall)));
    auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
    const std::string text = raw_ ? text_ : gemui::uiString(text_);
    const gemui::RawText raw;
    std::vector<std::string> out;
    size_t from = 0;
    while (from <= text.size()) {
        const size_t nl = std::min(text.find('\n', from), text.size());
        const std::string_view para = std::string_view(text).substr(from, nl - from);
        std::string line, sep;
        const size_t n = para.size();
        size_t pos = 0;
        while (pos < n) {
            size_t end = pos;
            bool space = false;
            for (; end < n; ++end) {
                if (para[end] == ' ') {
                    space = true;
                    break;
                }
                if (para[end] == '-' && end > pos && letter(para[end - 1]) && end + 1 < n && letter(para[end + 1])) {
                    ++end;
                    break;
                }
            }
            const std::string seg(para.substr(pos, end - pos));
            const std::string tryLine = line + sep + seg;
            if (!line.empty() && Font::length(tryLine) > maxChars) {
                out.push_back(line);
                line = seg;
            } else {
                line = tryLine;
            }
            sep = space ? " " : "";
            pos = space ? end + 1 : end;
        }
        if (!line.empty()) out.push_back(line);
        from = nl + 1;
    }
    return out;
}

void Paragraph::setRaw(bool raw) {
    if (raw == raw_) return;
    raw_ = raw;
    repaint();
}

double Paragraph::naturalWidth() const {
    // Width without wrapping (max-content): the longest line between two breaks.
    const gemui::RawText raw(raw_);
    double w = 0;
    size_t from = 0;
    while (from <= text_.size()) {
        const size_t nl = std::min(text_.find('\n', from), text_.size());
        w = std::max(w, Font::width(std::string_view(text_).substr(from, nl - from), 12, 0, gemui::Face::kSmall));
        from = nl + 1;
    }
    return w;
}

int Paragraph::lineCount() const { return int(lines().size()); }

void Paragraph::paint(Painter& p) {
    // 12 px text centred in each line (half-leading of the browser).
    const auto ls = lines();
    const gemui::RawText raw;
    const double lead = (lineHeight_ - 12) / 2;
    for (size_t i = 0; i < ls.size(); ++i)
        p.text(ls[i], box().x, box().y + lead + lineHeight_ * double(i), 12, colors::kHint, 0, gemui::Face::kSmall);
}

// ------------------------------------------------------------------------------------------- track colours

namespace {
struct NamedColor {
    const char* name;
    Color c;
};
constexpr std::array<NamedColor, plugin::kTrackColors> kTrackPalette = {{
    {"Red", gemui::rgb(0xE0, 0x58, 0x58)},     {"Orange", gemui::rgb(0xF0, 0x90, 0x40)},
    {"Amber", gemui::rgb(0xF0, 0xB8, 0x38)},   {"Yellow", gemui::rgb(0xE8, 0xE0, 0x48)},
    {"Lime", gemui::rgb(0xB0, 0xD8, 0x48)},    {"Green", gemui::rgb(0x60, 0xC0, 0x60)},
    {"Teal", gemui::rgb(0x48, 0xB8, 0xA0)},    {"Cyan", gemui::rgb(0x58, 0xC8, 0xE0)},
    {"Sky", gemui::rgb(0x70, 0xA8, 0xF0)},     {"Blue", gemui::rgb(0x68, 0x80, 0xE8)},
    {"Indigo", gemui::rgb(0x90, 0x80, 0xE8)},  {"Violet", gemui::rgb(0xB0, 0x78, 0xE0)},
    {"Magenta", gemui::rgb(0xD8, 0x70, 0xC8)}, {"Pink", gemui::rgb(0xF0, 0x98, 0xB8)},
    {"Brown", gemui::rgb(0xB8, 0x88, 0x58)},   {"Grey", gemui::rgb(0x98, 0x98, 0x98)},
}};
}  // namespace

bool colorMode(const Host& host) { return host.preference("look", kColorModeDefault) == "falcon"; }

bool applyLookPreference(const Host& host) {
    const gemui::Theme t = colorMode(host) ? gemui::Theme::Falcon : gemui::Theme::St;
    if (t == gemui::theme()) return false;
    gemui::setTheme(t);
    return true;
}

Color trackColor(int index) noexcept {
    return index >= 1 && index <= plugin::kTrackColors ? kTrackPalette[size_t(index - 1)].c : Color{};
}

const char* trackColorName(int index) noexcept {
    return index >= 1 && index <= plugin::kTrackColors ? kTrackPalette[size_t(index - 1)].name : "None";
}

// ------------------------------------------------------------------------------------------- level slider

namespace {
// 14 px wide, or as wide as the slider is thick when it is thicker (the Sequencer's).
int levelThumbW(const gemui::Rect& tr) noexcept { return std::min(std::max(14, tr.h), tr.w / 3); }
}  // namespace

void paintLevelSlider(gemui::Painter& p, const gemui::Rect& tr, int pct) {
    if (tr.w <= 0 || tr.h <= 0) return;
    p.fill(tr, colors::kWhite);
    p.tile(tr, gemui::tiles::sliderDots(), {tr.x, tr.y});
    p.frame(tr, 2, colors::kBlack);
    const int tw = levelThumbW(tr);
    const gemui::Rect th{tr.x + (tr.w - tw) * std::clamp(pct, 0, 100) / 100, tr.y, tw, tr.h};
    p.fill(th, colors::kWhite);
    if (gemui::falconLook()) {
        p.frame(th, 1, colors::kBlack);
        gemui::relief(p, th.inset(1), true, 1);
    } else {
        p.frame(th, 2, colors::kBlack);
    }
}

int levelSliderValue(const gemui::Rect& tr, int x) noexcept {
    const int tw = levelThumbW(tr);
    const int span = std::max(1, tr.w - tw);
    return std::clamp((x - tr.x - tw / 2) * 100 / span, 0, 100);
}

// The same slider over any range (the BPM and TK sliders of the Sequencer): the value under x, a whole one.
int levelSliderValue(const gemui::Rect& tr, int x, int lo, int hi) noexcept {
    const int tw = levelThumbW(tr);
    const int span = std::max(1, tr.w - tw);
    const int at = std::clamp(x - tr.x - tw / 2, 0, span);
    return lo + (at * (hi - lo) + span / 2) / span;
}

// ------------------------------------------------------------------------------------------- TrackVu

// Each track's level is the louder of its two peaks in percent (vuPct); the hold falls 50 % a second, counted in
// statuses (30 a second) since the last one read, at most a second's worth; a peak at 0.999 or more is a clip.
bool TrackVu::update(const plugin::EngineStatus& t) {
    const uint64_t steps = serial ? std::clamp<uint64_t>(t.serial - serial, 0, 30) : 1;
    serial = t.serial;
    const double fall = 50.0 / 30.0 * double(steps);
    bool moved = false;
    for (size_t i = 0; i < level.size(); ++i) {
        const double pk = std::max(t.peak[i], t.peakR[i]);
        const double pct = MixerWindow::vuPct(pk);
        const double h = pct > hold[i] ? pct : std::max(0.0, hold[i] - fall);
        const bool c = pk >= 0.999;
        if (pct != level[i] || h != hold[i] || c != clip[i]) moved = true;
        level[i] = pct;
        hold[i] = h;
        clip[i] = c;
    }
    return moved;
}

void paintColourLevel(gemui::Painter& p, gemui::Rect in, double fill, double hold, bool clip, bool vertical) {
    p.fill(in, gemui::rgb(0x30, 0x30, 0x30));
    const int len = vertical ? in.h : in.w;
    const auto lit = [&](double pct) { return std::clamp(int(std::lround(len * pct / 100.0)), 0, len); };
    // A segment [a, b) of the length, from the left or the bottom.
    const auto seg = [&](int a, int b, gemui::Color c) {
        if (b <= a) return;
        if (vertical) p.fill({in.x, in.bottom() - b, in.w, b - a}, c);
        else p.fill({in.x + a, in.y, b - a, in.h}, c);
    };
    const int n = lit(fill), h = lit(hold);
    const int g = lit(70), y = lit(90);
    seg(0, std::min(n, g), gemui::rgb(0x30, 0xD0, 0x30));
    seg(g, std::min(n, y), gemui::rgb(0xF0, 0xD0, 0x20));
    seg(y, n, gemui::rgb(0xE0, 0x20, 0x20));
    if (h > 1) seg(h - 2, h, clip || h > y ? gemui::rgb(0xE0, 0x20, 0x20) : colors::kPaper);
}

void TrackVu::paint(gemui::Painter& p, gemui::Rect bar, int t, bool vertical) const {
    if (t < 0 || t >= int(level.size())) return;
    p.frame(bar, 1, colors::kBlack);
    const gemui::Rect in = bar.inset(1);
    if (gemui::falconLook()) {
        paintColourLevel(p, in, level[size_t(t)], hold[size_t(t)], clip[size_t(t)], vertical);
        return;
    }
    p.fill(in, colors::kWhite);
    const int len = vertical ? in.h : in.w;
    const auto lit = [&](double pct) { return std::clamp(int(std::lround(len * pct / 100.0)), 0, len); };
    const int n = lit(level[size_t(t)]), h = lit(hold[size_t(t)]);
    const auto seg = [&](int a, int b) {
        if (b <= a) return;
        if (vertical) p.fill({in.x, in.bottom() - b, in.w, b - a}, colors::kBlack);
        else p.fill({in.x + a, in.y, b - a, in.h}, colors::kBlack);
    };
    seg(0, n);
    if (h > 1) seg(h - 2, h);
}

// ------------------------------------------------------------------------------------------- needle dial

// The colour look (Indus, 15/11/2026 16:40-16:54): a bezel of a black outline, 1 px raised, 1 px sunken and a
// black line around the face, yellow as a VU meter's (Indus, 22/11/2026 19:18, white before); the red zone
// thick, a red needle with its shadow.
void paintNeedleDial(gemui::Painter& p, const gemui::Rect& r, std::span<const DialMark> marks, double redFrom,
                     double redTo, double needle, double hold, bool showHold) {
    const bool colour = gemui::falconLook();
    if (colour) {
        p.fill(r, gemui::colors::kFace);
        p.frame(r, 1, gemui::colors::kBlack);
        gemui::relief(p, r.inset(1), true, 1);
        gemui::relief(p, r.inset(2), false, 1);
        p.frame(r.inset(3), 1, gemui::colors::kBlack);
    }
    const int edge = colour ? 4 : 2;
    const gemui::Rect in{r.x + edge, r.y + edge, r.w - 2 * edge, r.h - 2 * edge};
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kFrom = 50 * kPi / 180, kSpan = 80 * kPi / 180;
    const double cx = in.x + in.w / 2.0, cy = in.y + in.h + 18.0;  // the pivot, 18 px below the inner bottom edge
    const double radius = cy - (in.y + 15.0);                      // the top of the arc 15 px below the inner top
    const auto angle = [&](double u) { return kFrom + kSpan * (1 - std::clamp(u, 0.0, 1.0)); };
    const auto at = [&](double a, double rho) {
        return gemui::Point{int(std::lround(cx + rho * std::cos(a))), int(std::lround(cy - rho * std::sin(a)))};
    };
    if (colour) p.fill(in, kDialFace);
    const gemui::Color ink = gemui::colors::kBlack;
    const gemui::Color red = gemui::rgb(0xD0, 0x20, 0x20);
    const gemui::Color needleInk = colour ? red : ink;
    // The arc, in steps of 2°.
    for (int k = 0; k < 40; ++k) {
        const double u = 1 - (k + 0.5) / 40;
        const bool deep = colour && u > redFrom && u < redTo;
        p.line(at(kFrom + kSpan * k / 40, radius), at(kFrom + kSpan * (k + 1) / 40, radius), deep ? red : ink,
               deep ? 3 : 1);
    }
    for (const DialMark& m : marks) {
        const double a = angle(m.at);
        p.line(at(a, radius + 1), at(a, radius + 3), ink, 2);
        const double tw = gemui::Font::width(m.text, 8, 0, gemui::Face::kSmall);
        const gemui::Point c = at(a, radius + 9);
        p.textAt(m.text, c.x - tw / 2 + m.nudge, c.y + 3, 8, ink, 0, gemui::Face::kSmall);
    }
    // The needle, from where it enters the meter at its bottom edge, and the hold mark; in colour, their shadow 2 px
    // to the right and 2 px down, kept inside the face (Indus, 15/11/2026 16:54).
    const double a = angle(needle);
    const double base = (cy - (in.y + in.h - 1)) / std::sin(a);
    const double h = angle(hold);
    if (colour) {
        const gemui::Color shade = gemui::colors::kShadow;
        const auto off = [](gemui::Point q) { return gemui::Point{q.x + 2, q.y + 2}; };
        // The shadow of the needle stops 2 px above the bottom edge, so it never runs onto the bezel.
        const double shadowBase = (cy - (in.y + in.h - 3)) / std::sin(a);
        p.line(off(at(a, shadowBase)), off(at(a, radius - 2)), shade, 2);
        if (showHold) p.line(off(at(h, radius - 7)), off(at(h, radius - 2)), shade, 2);
    }
    p.line(at(a, base), at(a, radius - 2), needleInk, 2);
    if (showHold) p.line(at(h, radius - 7), at(h, radius - 2), needleInk, 2);
    p.fill({int(std::lround(cx)) - 6, in.y + in.h - 3, 12, 3}, ink);  // the top of the needle's housing
}

std::optional<std::pair<int, int>> sizePreference(const Host& host, std::string_view key, char sep,
                                                  std::string_view fallback) {
    const std::string size = host.preference(key, fallback);
    const size_t at = size.find(sep);
    if (at == std::string::npos) return std::nullopt;
    return std::pair{std::atoi(size.c_str()), std::atoi(size.c_str() + at + 1)};
}

// The key of a title for the Windows menu: lower case, the accented letters of the GEM font as their base
// letter, the other characters as they are.
std::string windowSortKey(std::string_view title) {
    static constexpr std::string_view kFrom = "àáâãäåçèéêëìíîïñòóôõöùúûüýÿÀÁÂÃÄÅÇÈÉÊËÌÍÎÏÑÒÓÔÕÖÙÚÛÜÝ";
    static constexpr std::string_view kTo = "aaaaaaceeeeiiiinooooouuuuyyaaaaaaceeeeiiiinooooouuuuy";
    std::string key;
    size_t pos = 0;
    while (pos < title.size()) {
        const char32_t c = gemui::nextCodepoint(title, pos);
        if (c < 0x80) {
            key += char(std::tolower(int(c)));
            continue;
        }
        size_t k = 0, at = 0;
        bool mapped = false;
        while (at < kFrom.size()) {
            if (gemui::nextCodepoint(kFrom, at) == c) {
                key += kTo[k];
                mapped = true;
                break;
            }
            ++k;
        }
        if (!mapped) key += "\x7f";  // after the letters
    }
    return key;
}

void sortWindowsMenu(std::vector<gemui::FloatWindow*>& windows, size_t n) {
    n = std::min(n, windows.size());
    std::vector<std::pair<std::string, gemui::FloatWindow*>> keyed;
    keyed.reserve(n);
    for (size_t i = 0; i < n; ++i)
        keyed.emplace_back(windowSortKey(gemui::uiText(windows[i]->titleBar().title())), windows[i]);
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < n; ++i) windows[i] = keyed[i].second;
}

}  // namespace stym::pluginui
