// STYM2149 — pluginui: oscilloscope of a track (windows scWin0 to scWin15 of the prototype), opened from the Mixer
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// One window per track, several open at the same time (openScope, closeScope): 360 × 140 canvas inside a 2 px line,
// 2 px green (#0A0) trace of the last 128 points of the track's oscilloscope, y = 70 - v × 126 (drawBigScope), drawn
// smaller when it would come closer to the frame than kMargin px (Indus, 03/11/2026 02:32).
// Title "SCOPE - " followed by the track name (scopeName, refreshScopeTitle: "TRACK 3" without a name, A, B, C,
// Digi in 3-channel mode). An opened window goes to (240 + 24 n, 200 + 24 n), n being the number of oscilloscope
// windows already open; once closed, it is forgotten (the prototype removed it from the page).
// Two canvases side by side (Indus, 23/11/2026): the left and the right side of the track after its pan, as
// the outputs receive them, "L" and "R" in their top-left corner as on the main window's oscilloscope; a mono
// track one canvas. In the Color look, the main window's phosphor screen in an engraved frame.
#pragma once
#include <vector>
#include <span>
#include <string>

#include "gemui/Controls.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

// Canvas of the window: 360 × 140, 2 px line.
class TrackScope : public gemui::Widget {
public:
    static constexpr int kW = 360, kH = 140;  // canvas size in logical pixels, inside the 2 px line
    // The pen's marker while the trace is drawn (#0a0 of the prototype); drawn black, or the phosphor beam.
    static constexpr gemui::Color kTrace = gemui::rgb(0x00, 0xAA, 0x00);
    // Rows of white between the frame and the trace, above and below, and the largest distance of the trace
    // from the centre line: the 2 px pen covers rows y − 1 and y.
    static constexpr int kMargin = 3;
    static constexpr double kReach = kH / 2 - 1 - kMargin;

    TrackScope();
    void setLabel(std::string label);  // drawn in the top-left corner
    // Points of the track's oscilloscope, from the oldest to the newest; none: flat trace (silence).
    void setPoints(std::span<const float> points);
    void paint(gemui::Painter& p) override;

private:
    void render();  // the canvas from points_, in the current look
    Canvas canvas_{kW, kH};
    std::string label_;
    std::vector<float> points_;
    bool color_ = false;  // drawn in the Color look
};

// One track's oscilloscope window, created on demand by MainWindow (MainWindow::openScope), which keeps it once made
// (message thread).
class ScopeWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 240, kY = 200, kStep = 24;  // place of the first window, offset of each further one
    // .mixbody (8 + 144 + 3 of descender + 8), frame and bar; two canvases 8 px apart.
    static constexpr double kGap = 8;
    static constexpr double kW = 392 + TrackScope::kW + 4 + kGap, kH = 201;
    static constexpr double kWMono = 392;  // one canvas, a mono track

    explicit ScopeWindow(int track);
    int track() const noexcept { return track_; }
    // Title: "SCOPE - " and the track name (the prototype showed "SCOPE-" with the name right after it, the
    // text of .tt being a flex container that drops the space).
    void setName(const std::string& name);
    // The same points on both sides, or each side's.
    void setPoints(std::span<const float> points) { setPoints(points, points); }
    void setPoints(std::span<const float> left, std::span<const float> right) {
        scope_.setPoints(left);
        scopeR_.setPoints(right);
    }
    // A stereo track shows its two sides, a mono one a single oscilloscope (Indus, 02/12/2026).
    void setStereo(bool stereo);
    bool stereo() const noexcept { return stereo_; }
    // Opens the window at the place of a new one (n: oscilloscope windows already open), in front of the others.
    void openAt(int n);

private:
    void layoutAt(double x, double y);
    int track_;  // index of the track shown, 0-based, fixed for the window's life
    TrackScope scope_, scopeR_;  // left and right sides; the left one alone for a mono track
    bool stereo_ = true;
};

}  // namespace stym::pluginui
