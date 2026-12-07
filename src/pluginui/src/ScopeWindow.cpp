// STYM2149 — pluginui: scope of one track
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype functions openScope, closeScope, refreshScopeTitle and drawBigScope.
#include "pluginui/ScopeWindow.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "pluginui/Widgets.h"

namespace stym::pluginui {

using gemui::Rect;
namespace colors = gemui::colors;

// Starts with the flat trace of silence.
TrackScope::TrackScope() { setPoints({}); }

void TrackScope::setPoints(std::span<const float> points) {
    points_.assign(points.begin(), points.end());
    render();
}

// drawBigScope: point j at x = j / (n - 1) × W, y = H/2 - v × H × 0.9, 2 px stroke without anti-aliasing (like the
// scope of the main window). As there, a louder trace is drawn smaller, kMargin px of white between it and the frame.
// Repainted only when the picture changed. In the Color look, the main window's phosphor screen: a
// near-black screen, the green beam with its glow (Indus, 02/12/2026).
void TrackScope::render() {
    const std::span<const float> points = points_;
    const Canvas before = canvas_;
    color_ = gemui::falconLook();
    canvas_.clear(colors::kWhite);
    const size_t n = points.size();
    double peak = 0;
    for (const float v : points) peak = std::max(peak, std::abs(double(v)));
    double scale = kH * 0.9;
    if (peak * scale > kReach && std::isfinite(peak)) scale = kReach / peak;
    // Canvas position of point j; the pen's lower pixel from row kMargin + 1 to row H − 1 − kMargin.
    auto at = [&](size_t j, int& x, int& y) {
        const double v = n ? double(points[std::min(j, n - 1)]) : 0.0;  // one point: a flat line at its value
        x = n > 1 ? int(std::floor(double(j) / double(n - 1) * kW)) : (j ? kW : 0);
        y = int(std::floor(std::clamp(kH / 2.0 - v * scale, double(kMargin + 1), double(kH - 1 - kMargin))));
    };
    const size_t count = std::max<size_t>(n, 2);  // no points: the flat line from 0 to W
    int x0 = 0, y0 = 0;
    at(0, x0, y0);
    for (size_t j = 1; j < count; ++j) {
        int x1 = 0, y1 = 0;
        at(n ? j : 1, x1, y1);
        canvas_.line2(x0, y0, x1, y1, kTrace);
        x0 = x1;
        y0 = y1;
    }
    // The pen's pixels; then the screen, its dotted marks as the main window's oscilloscope (Indus, 02/12/2026,
    // the quarters of the width, the centre line and half the reach above and below it), and the trace over
    // them: black in monochrome, as the main window's, the phosphor beam with its glow in Color.
    std::vector<std::pair<int, int>> beam;
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x)
            if (canvas_.at(x, y) == kTrace) beam.emplace_back(x, y);
    canvas_.clear(color_ ? kPhosphorScreen : colors::kWhite);
    const gemui::Color mark = color_ ? kPhosphorMark : colors::kBlack;
    for (int k = 1; k < 4; ++k)
        for (int y = kMargin; y < kH - kMargin; y += 3) canvas_.pixel(kW * k / 4, y, mark);
    const int half = int(std::lround(kReach / 2));
    for (const int y : {kH / 2 - half, kH / 2, kH / 2 + half})
        for (int x = 1; x < kW; x += 3) canvas_.pixel(x, y, mark);
    if (!color_) {
        for (const auto& [x, y] : beam) canvas_.pixel(x, y, colors::kBlack);
    } else {
        const auto stroke = [&](int r, gemui::Color c) {
            for (const auto& [x, y] : beam) {
                canvas_.fill(x - r, y, 2 * r + 1, 1, c);
                if (r) canvas_.fill(x, y - r, 1, 2 * r + 1, c);
            }
        };
        stroke(2, kPhosphorHalo);
        stroke(1, kPhosphorGlow);
        stroke(0, kPhosphorCore);
    }
    if (!(canvas_ == before)) repaint();
}

void TrackScope::setLabel(std::string label) {
    if (label == label_) return;
    label_ = std::move(label);
    repaint();
}

// The 2 px black line, then the canvas inside it, its label in the corner; in the Color look an engraved
// frame and a green label on the screen, as the main window's oscilloscope.
void TrackScope::paint(gemui::Painter& p) {
    if (color_ != gemui::falconLook()) render();  // the look changed since the last trace
    const Rect r = bounds();
    canvas_.blit(p, r.inset(2));
    if (color_) engravedFrame(p, r);
    else p.frame(r, 2, colors::kBlack);
    if (!label_.empty())
        p.textAt(label_, r.x + 5, r.y + 10, 8, color_ ? kPhosphorCore : colors::kBlack, 0, gemui::Face::kSmall);
}

// Created hidden at the first window's place; openAt places it and its canvas.
ScopeWindow::ScopeWindow(int track) : track_(track) {
    add(scope_);
    add(scopeR_);
    scope_.setLabel("L");
    scopeR_.setLabel("R");
    place({double(kX), double(kY), kW, kH});
}

void ScopeWindow::setName(const std::string& name) { setTitle("SCOPE - " + name); }

// A mono track, one canvas without a label; a stereo one, L and R side by side (Indus, 02/12/2026).
void ScopeWindow::setStereo(bool stereo) {
    if (stereo == stereo_) return;
    stereo_ = stereo;
    scope_.setLabel(stereo ? "L" : "");
    if (isOpen()) layoutAt(box().x, box().y);
}

void ScopeWindow::layoutAt(double x, double y) {
    // .mixbody: canvas inline (margin of 8, 2 px border included in its 364 × 144). 14 = border and margin of the
    // window (6) + 8; 40 = title bar (32) + 8. Then the window, which place() keeps on the desktop.
    scope_.setBox({x + 14, y + 40, TrackScope::kW + 4, TrackScope::kH + 4});
    scopeR_.setVisible(stereo_);
    scopeR_.setBox({x + 14 + TrackScope::kW + 4 + kGap, y + 40, TrackScope::kW + 4, TrackScope::kH + 4});
    place({x, y, stereo_ ? kW : kWMono, kH});
}

void ScopeWindow::openAt(int n) {
    layoutAt(kX + kStep * n, kY + kStep * n);
    open();
}

}  // namespace stym::pluginui
