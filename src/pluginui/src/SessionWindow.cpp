// STYM2149 — pluginui: Session window, the clips of the tracks launched on a grid
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// SessionGrid draws a View that SessionWindow builds from the project (patterns, tracks) and the last engine status
// (clips playing and queued), and reports the mouse through callbacks. Launches and stops reach the audio thread as
// Host::SeqCommand::Session; the clips playing are kept in the project (keepSession) so that the session is saved with
// it. The grid controller is a MIDI port read and lit from the main window's tick.
#include "pluginui/SessionWindow.h"

#include <algorithm>
#include <utility>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Desktop.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "plugincore/Mapping.h"
#include "pluginui/IconData.h"
#include "pluginui/MainWindow.h"
#include "ymseq/Pattern.h"
#include "ymseq/Timing.h"

namespace stym::pluginui {

using gemui::Rect;
namespace colors = gemui::colors;

namespace {

constexpr double kPad = 8, kGap = 8;
constexpr int kBarW = gemui::TitleBar::kBox; // the bars on the window's edges, as the Tracker's
constexpr std::array<const char*, SessionGrid::kSizes> kSizeNames = {"Small", "Medium", "Large", "Extra large"};
constexpr int kBanks = ymseq::kPatterns / ymseq::kBankSize;

std::string patternLabel(int pat) { return std::string(1, ymseq::bankLetter(pat)) + std::to_string(pat % 8 + 1); }

// ▶ of `s` pixels high, its left edge at x (filled, or its outline only).
void triangle(gemui::Painter& p, int x, int y, int s, gemui::Color c, bool hollow) {
    for (int i = 0; i < s; ++i) {
        const int w = std::max(1, (std::min(i, s - 1 - i) + 1));
        if (hollow && i > 0 && i < s - 1) {
            p.fill({x, y + i, 1, 1}, c);
            p.fill({x + w - 1, y + i, 1, 1}, c);
        } else {
            p.fill({x, y + i, w, 1}, c);
        }
    }
}

// The frame of a cell or a scene: black, 1 px; in the Color look, engraved as the Sequencer's track rules (Indus,
// 18/11/2026 08:35): a dark line over a light one on each side, a groove around it; waiting (queued), a
// black line inside it.
// The dark tint of a track colour: 65 % of the way to black.
gemui::Color darkTint(gemui::Color c) {
    auto ch = [c](int sh) { return int((c >> sh) & 0xFF) * 35 / 100; };
    return gemui::rgb(uint32_t(ch(16)), uint32_t(ch(8)), uint32_t(ch(0)));
}

// A colour light enough for black over it (luminance above 110 of 255).
bool light(gemui::Color c) {
    return 30 * int((c >> 16) & 0xFF) + 59 * int((c >> 8) & 0xFF) + 11 * int(c & 0xFF) > 11000;
}

// The « A » of the curves, as the Tracker's mark of automation: a letter of 10 × 10 drawn in a square of ink
// (full) or in a frame of ink (hollow) over `ground`.
constexpr uint8_t kCurveA[] = {0x00, 0x00, 0x0C, 0x00, 0x12, 0x00, 0x21, 0x00, 0x21, 0x00,
                               0x3F, 0x00, 0x21, 0x00, 0x21, 0x00, 0x21, 0x00, 0x00, 0x00};
const gemui::Bitmap kCurveABitmap{10, 10, kCurveA};
constexpr int kCurveMarkW = 10;
void curveMark(gemui::Painter& p, int x, int y, gemui::Color ground, bool full) {
    const gemui::Color ink = light(ground) ? gemui::colors::kBlack : gemui::colors::kWhite;
    if (full) {
        p.fill({x, y, kCurveMarkW, kCurveMarkW}, ink);
        p.bitmap(kCurveABitmap, x, y, ground == ink ? gemui::colors::kBlack : ground);
    } else {
        p.fill({x, y, kCurveMarkW, kCurveMarkW}, ground);
        p.frame({x, y, kCurveMarkW, kCurveMarkW}, 1, ink);
        p.bitmap(kCurveABitmap, x, y, ink);
    }
}

void cellFrame(gemui::Painter& p, const Rect& q, bool queued) {
    if (!gemui::falconLook()) {
        p.frame(q, queued ? 2 : 1, colors::kBlack);
        return;
    }
    constexpr gemui::Color kDark{0xFF333333};
    p.fill({q.x, q.y, q.w - 1, 1}, kDark);                 // top
    p.fill({q.x, q.y, 1, q.h - 1}, kDark);                 // left
    p.fill({q.x + 1, q.y + 1, q.w - 3, 1}, colors::kPaper);
    p.fill({q.x + 1, q.y + 1, 1, q.h - 3}, colors::kPaper);
    p.fill({q.x + 1, q.bottom() - 2, q.w - 2, 1}, kDark);  // bottom
    p.fill({q.right() - 2, q.y + 1, 1, q.h - 2}, kDark);   // right
    p.fill({q.x, q.bottom() - 1, q.w, 1}, colors::kPaper);
    p.fill({q.right() - 1, q.y, 1, q.h}, colors::kPaper);
    if (queued) p.frame({q.x + 2, q.y + 2, q.w - 4, q.h - 4}, 1, colors::kBlack);
}

// A cell whose pad is held on the controller: pressed in, darker inside a thick frame.
void pressed(gemui::Painter& p, const Rect& q) {
    p.shade(q, colors::kBlack, 0.45);
    p.frame(q, 2, colors::kBlack);
}

// Text cut to `w` pixels of the 8 × 8 font (the smallest of the window: Indus, 18/11/2026). A view, so that
// a note already held as one is not copied to be cut (O-A8).
std::string fit(std::string_view s, int w) {
    return std::string(s.substr(0, std::min(s.size(), size_t(std::max(0, w / 8)))));
}

// The text without the spaces at either end (the note of a cell, the name of a snapshot, O-A11).
std::string trimmed(std::string t) {
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    return t;
}

}  // namespace

// ------------------------------------------------------------------------------------------- SessionGrid

// Repaints only when the view changed.
void SessionGrid::setView(const View& v) {
    if (v == view_) return;
    // While clips play, only their progress and the meters move from one frame to the next: those cells alone are
    // repainted (the rest of the view unchanged, the whole grid otherwise; optimisation review 22/11/2026, O17).
    View rest = v;
    rest.progress = view_.progress;
    rest.level = view_.level;
    rest.meter = view_.meter;
    rest.hold = view_.hold;
    rest.clip = view_.clip;
    if (!(rest == view_)) {
        view_ = v;
        repaint();
        return;
    }
    const View old = std::exchange(view_, v);
    for (int c = 0; c < view_.cols; ++c) {
        const size_t k = size_t(c);
        if (old.level[k] != v.level[k] || old.meter[k] != v.meter[k] || old.hold[k] != v.hold[k] || old.clip[k] != v.clip[k])
            repaint(cellRect(c, kLevelRow));
        for (int r = 0; r < view_.rows; ++r)
            if (old.progress[size_t(r)][k] != v.progress[size_t(r)][k]) repaint(cellRect(c, r));
    }
}

void SessionGrid::setBigFont(bool big) {
    if (big == big_) return;
    big_ = big;
    repaint();
}

void SessionGrid::setCellSize(int size) {
    size = std::clamp(size, 0, kSizes - 1);
    if (size == size_) return;
    size_ = size;
    repaint();
}

// Rectangle of a cell: row -1 the header, rows 0-7 the patterns, then the stop and M/S rows; col -1 the scenes.
// The cells keep their size whatever the grid's (Indus, 18/11/2026 07:24): the size chosen (setCellSize), the
// scenes 10 px wider than a cell.
Rect SessionGrid::cellRect(int col, int row) const noexcept {
    const Rect r = bounds();
    const int cw = cellW(size_), ch = rowH(size_, big_), sw = sceneW(size_);
    const int x = col < 0 ? r.x : r.x + sw + kGap + col * (cw + kGap);
    const int w = col < 0 ? sw - kSceneSep : cw;
    if (row < 0) return {x, r.y, w, headH(big_)};
    // The stops and the M/S under the last row shown.
    if (row == kStopRow) row = view_.rows;
    else if (row == kMuteRow) row = view_.rows + 1;
    else if (row == kLevelRow) row = view_.rows + 2;
    return {x, r.y + headH(big_) + kGap + row * (ch + kGap), w, ch};
}

// Cell under pt, as cellRect numbers them; false outside.
bool SessionGrid::hit(gemui::Point pt, int& col, int& row) const noexcept {
    for (int k = -1; k < view_.rows + kFoot; ++k) {
        const int r = k < view_.rows ? k : k == view_.rows ? kStopRow : k == view_.rows + 1 ? kMuteRow : kLevelRow;
        for (int c = -1; c < view_.cols; ++c)
            if (cellRect(c, r).contains(pt)) {
                col = c;
                row = r;
                return true;
            }
    }
    return false;
}

// A cell drawn as the windows' GEM buttons (Indus, 19/11/2026 23:37 completed): the 2 px black
// outline of gemui::Button; Mono, white or in reverse video while `down`; Color, the grey face in relief inside it,
// pushed in while `down` (TOS 4.0x). Returns the ink of what is drawn on it.
static gemui::Color gemCell(gemui::Painter& p, const gemui::Rect& r, bool down) {
    if (!gemui::falconLook()) {
        p.fill(r, down ? colors::kBlack : colors::kWhite);
        p.frame(r, 2, colors::kBlack);
        return down ? colors::kWhite : colors::kBlack;
    }
    p.fill(r, down ? colors::kFaceDown : colors::kFace);
    p.frame(r, 2, colors::kBlack);
    if (down) gemui::pressedRelief(p, r.inset(2));
    else gemui::relief(p, r.inset(2), true, 1);
    return down ? colors::kPaper : colors::kBlack;
}

// Header of the track names, then each row: its scene (the pattern's name and colour), its cells (a clip black while it
// plays, framed while queued, its progress below), then the stops and the M and S.
void SessionGrid::paint(gemui::Painter& p) {
    const std::string scenesTitle = gemui::uiString("Scenes");  // translated before the names, raw
    const gemui::RawText raw;  // the names of the tracks and of the patterns
    // The 8 × 8 font, or the 16 × 8 one.
    const int px = big_ ? 16 : 12, glyphH = big_ ? 16 : 8;
    for (int c = 0; c < view_.cols; ++c) {
        const Rect h = cellRect(c, -1);
        if (view_.names[size_t(c)].empty()) continue;
        if (const gemui::Color t = view_.trackTint[size_t(c)]) p.fill({h.x, h.y + h.h - 3, h.w, 3}, t);
        const int markW = view_.automated[size_t(c)] ? kCurveMarkW + 3 : 0;  // the « A » of its curves
        p.text(fit(view_.names[size_t(c)], h.w - 2 - markW), h.x + 1, h.y + (h.h - glyphH) / 2 - 1, px, colors::kBlack, 0);
        if (markW)
            curveMark(p, h.right() - kCurveMarkW - 1, h.y + (h.h - 3 - kCurveMarkW) / 2, colors::kWhite, view_.curvesOn);
    }
    // The scenes apart from the tracks (Indus, 21/11/2026 03:36-03:51, choice D): a groove of 2 px of black
    // down the whole grid, in relief in Color, and the column's title « Scenes » in reverse video as the track names
    // of a selected cell.
    {
        const Rect top = cellRect(-1, -1), bot = cellRect(-1, kLevelRow);
        const int gx = top.right(), gw = cellRect(0, -1).x - gx, lx = gx + gw / 2 - 1;
        p.fill({lx, top.y, 2, bot.bottom() - top.y}, colors::kBlack);
        if (gemui::falconLook()) {
            p.fill({lx - 1, top.y, 1, bot.bottom() - top.y}, colors::kWhite);
            p.fill({lx + 2, top.y, 1, bot.bottom() - top.y}, colors::kShadow);
        }
        p.fill(top, colors::kBlack);
        p.text(fit(scenesTitle, top.w - 4), top.x + 3, top.y + (top.h - glyphH) / 2 - 1, px, colors::kWhite, 0);
    }
    for (int r = 0; r < view_.rows; ++r) {
        const bool row = !view_.sceneNames[size_t(r)].empty();
        // The scene: ▶ and the pattern's name, on its colour.
        const Rect s = cellRect(-1, r);
        const bool sp = view_.scenePlaying[size_t(r)];
        const gemui::Color tint = view_.sceneTint[size_t(r)];
        p.fill(s, sp ? colors::kBlack : tint ? tint : colors::kFace);
        cellFrame(p, s, false);
        const gemui::Color sc = sp ? colors::kWhite : colors::kBlack;
        if (row) {
            triangle(p, s.x + 4, s.y + (s.h - 10) / 2, 10, sc, view_.sceneQueued[size_t(r)]);
            p.text(fit(view_.sceneNames[size_t(r)], s.w - 18), s.x + 16, s.y + (s.h - glyphH) / 2, px, sc, 0);
        }
        if (view_.sceneHeld[size_t(r)]) pressed(p, s);
        for (int c = 0; c < view_.cols; ++c) {
            const Rect q = cellRect(c, r);
            const Cell k = view_.cells[size_t(r)][size_t(c)];
            if (k == Cell::None) {
                p.fill(q, colors::kShadow);
                continue;
            }
            const bool on = k == Cell::Playing || k == Cell::Stopping;
            const gemui::Color ct = view_.trackTint[size_t(c)];
            // In Color, a clip playing on a coloured track: the track's colour over its dark tint (65 % towards black;
            // Indus, 20/11/2026 02:06, colours 2); black and white otherwise.
            const bool tinted = on && ct && gemui::falconLook();
            const gemui::Color rest = tinted ? darkTint(ct) : colors::kBlack;
            // The ground of the cell, the note's folded corner drawn over it below (O-A10).
            const gemui::Color back = on ? rest : k == Cell::Empty ? colors::kWhite : ct ? ct : colors::kFace;
            p.fill(q, back);
            // How far the clip has played (Indus, 20/11/2026 01:55, choice B): the cell fills from its left,
            // the part played in the track's colour (the grey of a clip without one or in Mono), the rest dark.
            int filled = 0;
            if (const int g = view_.progress[size_t(r)][size_t(c)]; g > 0 && on) {
                filled = std::max(1, (q.w - 2) * g / 255);
                // In Mono, the grey of a clip with notes, not white (Indus, 21/11/2026 03:56).
                p.fill({q.x + 1, q.y + 1, filled, q.h - 2}, tinted ? ct : colors::kFace);
            }
            cellFrame(p, q, k == Cell::Queued);
            // The ▶ black over a light colour, white over a dark one.
            const gemui::Color under = !on ? colors::kWhite : filled >= 10 ? (tinted ? ct : colors::kFace) : rest;
            if (k != Cell::Empty)
                triangle(p, q.x + 4, q.y + (q.h - 10) / 2, 10, light(under) ? colors::kBlack : colors::kWhite,
                         k == Cell::Queued || k == Cell::Stopping);
            else  // the stop of the track, at the place of the ▶
                p.frame({q.x + 5, q.y + (q.h - 6) / 2, 6, 6}, 1, colors::kShadow);
            // Its note (Indus, 25/11/2026 04:11): a folded corner at the top right, its start written in the
            // cell when the cells are Large or Extra large.
            const int mark = view_.curves[size_t(r)][size_t(c)];
            const int markW = mark ? kCurveMarkW + 2 : 0;
            const std::string_view note = view_.noteAt(r, c);
            constexpr int kEar = 6;
            if (!note.empty()) {
                const gemui::Color ink = light(back) ? colors::kBlack : colors::kWhite;
                for (int i = 0; i < kEar; ++i) p.fill({q.right() - 1 - (kEar - i), q.y + 1 + i, kEar - i, 1}, ink);
                if (size_ >= 2) {
                    const gemui::Color tx = light(under) ? colors::kBlack : colors::kWhite;
                    p.text(fit(note, q.w - kLaunchW - kEar - 4 - markW), q.x + kLaunchW,
                           q.y + (q.h - glyphH) / 2, px, tx, 0);
                }
            }
            // The « A » of its curves, left of the note's corner: over the part played or the rest.
            if (mark) {
                const int mx = q.right() - 2 - (note.empty() ? 0 : kEar) - kCurveMarkW;
                const gemui::Color ground = on && filled >= mx + kCurveMarkW - q.x ? (tinted ? ct : colors::kFace)
                                            : on                               ? rest
                                                                               : back;
                curveMark(p, mx, q.y + (q.h - kCurveMarkW) / 2, ground, mark == 1);
            }
            if (view_.held[size_t(r)][size_t(c)]) pressed(p, q);
        }
    }
    // The clips launched (Indus, 21/11/2026 17:05): each cell waiting framed as the selection, until
    // the clips played before end and it starts.
    for (int r = 0; r < view_.rows; ++r)
        for (int c = 0; c < view_.cols; ++c)
            if (view_.cells[size_t(r)][size_t(c)] == Cell::Queued) {
                const Rect q = cellRect(c, r);
                p.frame({q.x - 3, q.y - 3, q.w + 6, q.h + 6}, 3, colors::kBlack);
                p.frame(q, 1, colors::kWhite);
            }
    // The cell selected (Indus, 20/11/2026 18:21, choice B): a black frame of 3 px around it with a white line
    // inside, its track's name in reverse video and its scene framed the same way, a cross that finds it at a glance.
    if (view_.selCol >= 0 && view_.selRow >= 0 && view_.selCol < view_.cols && view_.selRow < view_.rows) {
        const Rect q = cellRect(view_.selCol, view_.selRow);
        p.frame({q.x - 3, q.y - 3, q.w + 6, q.h + 6}, 3, colors::kBlack);
        p.frame(q, 1, colors::kWhite);
        const Rect h = cellRect(view_.selCol, -1);
        p.fill({h.x, h.y, h.w, h.h - 3}, colors::kBlack);
        p.text(fit(view_.names[size_t(view_.selCol)], h.w - 2), h.x + 1, h.y + (h.h - glyphH) / 2 - 1, px,
               colors::kWhite, 0);
        // Its scene no longer framed (Indus, 21/11/2026 17:08): only a scene launched is.
    }
    // The scene launched, framed while its clips wait; they are framed as cells waiting above.
    if (view_.selScene >= 0 && view_.selScene < view_.rows) {
        const Rect sc = cellRect(-1, view_.selScene);
        p.frame({sc.x - 3, sc.y - 3, sc.w + 6, sc.h + 6}, 3, colors::kBlack);
    }
    for (int c = 0; c < view_.cols; ++c) {
        if (view_.names[size_t(c)].empty()) continue;
        // The stop of the track: ■, pushed in (reverse video in Mono) while waiting for the next loop.
        const Rect q = cellRect(c, kStopRow);
        const Rect sq{q.x + q.w / 2 - 4, q.y + (q.h - 8) / 2, 8, 8};
        // In Color, a button in relief, pushed in while the stop waits for the end of the loop (Indus, 18/11/2026
        // 07:16).
        {
            const bool down = view_.stopQueued[size_t(c)];
            const gemui::Color ink = gemCell(p, q, down);
            p.fill(down && gemui::falconLook() ? Rect{sq.x + 1, sq.y + 1, sq.w, sq.h} : sq,
                   view_.stopped[size_t(c)] ? colors::kShadow : ink);
        }
        // M and S drawn as the Mixer's buttons (Indus, 21/11/2026 03:34; each half of the cell before):
        // the same size, font and relief, side by side in the middle of each half, reverse video or pushed in while on.
        const Rect m = cellRect(c, kMuteRow);
        const int hw = (m.w - kGap) / 2;
        msLook_.setPx(11);  // fixed, as the Mixer's, whatever the Font menu (Indus, 21/11/2026 04:03)
        msLook_.setPadding(1, 4);
        msLook_.setMinWidth(22);
        for (int i = 0; i < 2; ++i) {
            msLook_.setText(i == 0 ? "M" : "S");
            msLook_.setOn(i == 0 ? view_.mute[size_t(c)] : view_.solo[size_t(c)]);
            const int bw = std::min(hw, int(std::ceil(msLook_.naturalWidth())));
            const int bh = std::min(m.h, msLook_.naturalHeight());
            const int hx = i == 0 ? m.x : m.x + m.w - hw;
            msLook_.setBounds({hx + (hw - bw) / 2, m.y + (m.h - bh) / 2, bw, bh});
            msLook_.paint(p);
        }
        // The track's level (Indus, 21/11/2026 03:38): the Mixer's fader as a slider without arrows, the
        // track's meter in a bar under it.
        // 3 px kept on either side, so that the sliders and the meters of two tracks stand apart (Indus 04:18).
        Rect lv = cellRect(c, kLevelRow);
        lv = {lv.x + 3, lv.y, lv.w - 6, lv.h};
        const int mh = std::max(6, lv.h / 3);
        // Each an option: one alone keeps its height, centred in the row.
        const int sh = lv.h - mh - 2;
        if (view_.slider)
            paintLevelSlider(p, {lv.x, view_.vu ? lv.y : lv.y + (mh + 2) / 2, lv.w, sh}, view_.level[size_t(c)]);
        if (!view_.vu) continue;
        // The meter as the Mixer's, the Tracker's and the Sequencer window's (TrackVu): the level, the held
        // peak (a 2 px mark in Mono), red when the track clips (Color).
        const Rect bar{lv.x, view_.slider ? lv.bottom() - mh : lv.y + (lv.h - mh) / 2, lv.w, mh};
        const double pct = view_.meter[size_t(c)], hold = view_.hold[size_t(c)];
        if (gemui::falconLook()) {
            paintColourLevel(p, bar, pct, hold, view_.clip[size_t(c)], false);
        } else {
            p.frame(bar, 1, colors::kBlack);
            const Rect in = bar.inset(1);
            p.fill({in.x, in.y, int(std::lround(in.w * pct / 100)), in.h}, colors::kBlack);
            if (const int h = int(std::lround(in.w * hold / 100)); h > 1)
                p.fill({in.x + h - 2, in.y, 2, in.h}, colors::kBlack);
        }
    }
    paintController(p);
}

// The cells a grid controller covers: a 2 px frame 2 px outside them, red in the Color look, dotted black in
// Mono.
void SessionGrid::paintController(gemui::Painter& p) const {
    if (view_.ctrlCols <= 0 || view_.ctrlRows <= 0) return;
    const Rect a = cellRect(view_.ctrlScenes ? -1 : 0, 0);
    const Rect b = cellRect(view_.ctrlCols - 1, view_.ctrlRows - 1);
    // With the scenes on its last column, the frame covers them too (the scenes are the grid's first column).
    const Rect f{a.x - 2, a.y - 2, b.right() - a.x + 4, b.bottom() - a.y + 4};
    if (gemui::falconLook()) {
        p.frame(f, 2, colors::kLed);
        return;
    }
    for (int x = f.x; x < f.right(); x += 4) {
        p.fill({x, f.y, std::min(2, f.right() - x), 2}, colors::kBlack);
        p.fill({x, f.bottom() - 2, std::min(2, f.right() - x), 2}, colors::kBlack);
    }
    for (int y = f.y; y < f.bottom(); y += 4) {
        p.fill({f.x, y, 2, std::min(2, f.bottom() - y)}, colors::kBlack);
        p.fill({f.right() - 2, y, 2, std::min(2, f.bottom() - y)}, colors::kBlack);
    }
}

// Left press: a stop, M or S, the launch triangle of a cell (selected too), otherwise the cell selected and a drag
// armed; released where it was pressed, the cell launched too (Indus, 21/11/2026 03:32, a cell selected did
// nothing).
void SessionGrid::mouseDown(const gemui::MouseEvent& e) {
    drag_ = dragging_ = false;
    int c = 0, r = 0;
    if (e.button == gemui::MouseButton::Right) {  // on the Level row, the menu of the Mixer's fader
        if (!hit(e.pos, c, r) || c < 0) return;
        if (r == kLevelRow && view_.slider && onLevelMenu) onLevelMenu(c, e.pos);
        // On a cell, its menu: the note, copy, paste, clear, the editors.
        else if (r >= 0 && r < view_.rows && view_.cells[size_t(r)][size_t(c)] != Cell::None && onCellMenu)
            onCellMenu(c, r, e.pos);
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    if (!hit(e.pos, c, r) || c < 0 || r < 0) return;
    pressMods = e.mods;
    if (r == kStopRow) {
        if (onCell) onCell(c, r);
        return;
    }
    if (r == kMuteRow) {
        const Rect m = cellRect(c, r);
        if (onMuteSolo) onMuteSolo(c, e.pos.x >= m.x + m.w / 2);
        return;
    }
    if (r == kLevelRow) {  // the Level row: the slider follows the pointer, when shown
        if (!view_.slider) return;
        levelCol_ = c;
        if (onLevel) onLevel(c, levelValue(c, e.pos.x), true);
        return;
    }
    if (r >= view_.rows) return;
    if (view_.cells[size_t(r)][size_t(c)] == Cell::None) return;
    if (e.pos.x < cellRect(c, r).x + kLaunchW) {  // the ▶: the launch
        if (onSelect) onSelect(c, r);
        if (onCell) onCell(c, r);
        return;
    }
    if (onSelect) onSelect(c, r);
    drag_ = true;
    dragCol_ = c;
    dragRow_ = r;
    dragFrom_ = e.pos;
}

void SessionGrid::mouseDrag(const gemui::MouseEvent& e) {
    if (levelCol_ >= 0) {
        if (onLevel) onLevel(levelCol_, levelValue(levelCol_, e.pos.x), false);
        return;
    }
    if (drag_ && (std::abs(e.pos.x - dragFrom_.x) > 3 || std::abs(e.pos.y - dragFrom_.y) > 3)) dragging_ = true;
}

// A drag that moved drops the cell onto another (onDrop: copy).
void SessionGrid::mouseUp(const gemui::MouseEvent& e) {
    levelCol_ = -1;
    const bool was = dragging_, pressed = drag_;
    drag_ = dragging_ = false;
    if (pressed && !was) {  // a click, not a drag: the cell launched
        if (onCell) onCell(dragCol_, dragRow_);
        return;
    }
    int c = 0, r = 0;
    if (was && !hit(e.pos, c, r) && onDropOut) {  // out of the grid
        onDropOut(dragCol_, dragRow_, e.pos);
        return;
    }
    if (!was || !hit(e.pos, c, r) || c < 0 || r < 0 || r >= view_.rows) return;
    if ((c != dragCol_ || r != dragRow_) && view_.cells[size_t(r)][size_t(c)] != Cell::None && onDrop)
        onDrop(dragCol_, dragRow_, c, r);
}

// The note of the cell under p, otherwise the grid's tooltip.
std::string SessionGrid::tipAt(gemui::Point p) const {
    int c = 0, r = 0;
    if (hit(p, c, r) && c >= 0 && r >= 0 && r < view_.rows)
        if (const std::string_view note = view_.noteAt(r, c); !note.empty()) return std::string(note);
    return tip();
}

// The value of track col's Level slider under x: the thumb's centre there, 0 at the left, 100 at the right.
int SessionGrid::levelValue(int col, int x) const noexcept {
    const Rect lv = cellRect(col, kLevelRow);
    return levelSliderValue({lv.x + 3, lv.y, lv.w - 6, lv.h}, x);
}

// Double click on a cell (not on its launch triangle): open it (onOpen, with the modifiers).
void SessionGrid::mouseDoubleClick(const gemui::MouseEvent& e) {
    int c = 0, r = 0;
    if (hit(e.pos, c, r) && c >= 0 && r == kLevelRow) {  // the Level's default
        if (onLevel && view_.slider) onLevel(c, -1, true);
        return;
    }
    if (!hit(e.pos, c, r) || c < 0 || r < 0 || r >= view_.rows) return;
    if (e.pos.x < cellRect(c, r).x + kLaunchW || view_.cells[size_t(r)][size_t(c)] == Cell::None) return;
    if (onOpen) onOpen(c, r, e.mods);
}

// ------------------------------------------------------------------------------------------- SessionPads

void SessionPads::setView(const View& v) {
    if (v == view_) return;
    view_ = v;
    repaint();
}

// The name of the controller above its pads; each pad in the colour of its light (white off), a held one pressed in;
// the navigation row and the scenes column on a grey ground.
void SessionPads::paint(gemui::Painter& p) {
    const Rect r = bounds();
    // The name and the pads centred on each other (Indus, 19/11/2026 05:58), 8 px a character.
    {
        const gemui::RawText raw;  // the name of the port
        const std::string name = fit(view_.name, r.w);
        p.text(name, r.x + (r.w - 8 * int(name.size())) / 2, r.y + 1, 12, colors::kBlack, 0);
    }
    const int top = r.y + 12;
    const int pad = view_.pad;
    const int left = r.x + (r.w - (view_.cols * (pad + kGap) - kGap)) / 2;
    const bool mono = !gemui::falconLook() && !gemui::prototypeLook();
    for (int row = 0; row < view_.rows; ++row)
        for (int c = 0; c < view_.cols; ++c) {
            const size_t i = size_t(row * view_.cols + c);
            const Rect q{left + c * (pad + kGap), top + row * (pad + kGap), pad, pad};
            const bool special = (view_.nav && row == 0) || (view_.scenes && c == view_.cols - 1);
            using L = plugin::GridLight;
            const L l = i < view_.lights.size() ? view_.lights[i] : L::Off;
            gemui::Color fill = special ? colors::kFace : colors::kWhite;
            const gemui::Color tint = i < view_.tints.size() ? view_.tints[i] : gemui::Color{};
            // Monochrome (Indus, 02/12/2026, choice A): a clip light grey, playing black, stopping in a
            // 50 % checkerboard, a held pad left white in its 2 px frame.
            const bool stopping = l == L::Stopping && view_.blinkOn;
            if (l == L::Clip)
                fill = special ? colors::kBlack
                       : mono  ? gemui::rgb(0xC0, 0xC0, 0xC0)
                       : tint  ? tint
                               : gemui::rgb(0xE0, 0xC0, 0x00);
            else if (l == L::Playing || (l == L::Queued && view_.blinkOn)) fill = mono ? colors::kBlack : colors::kGreen;
            else if (stopping) fill = colors::kLed;
            if (mono && stopping) p.tile(q, gemui::tiles::halftone(colors::kBlack, colors::kWhite), {q.x, q.y});
            else p.fill(q, fill);
            p.frame(q, 1, colors::kBlack);
            if (i < view_.held.size() && view_.held[i]) {
                if (mono) p.frame(q, 2, colors::kBlack);
                else pressed(p, q);
            }
        }
}

// ------------------------------------------------------------------------------------------- SessionWindow

namespace {
constexpr std::array<const char*, ymengine::kSeqLaunchQuants> kQuantNames = {"Pattern", "Bar", "Beat", "Step"};
constexpr std::array<const char*, ymengine::kSeqFollows> kFollowNames = {"Next", "Previous", "First",
                                                                         "Random", "Other", "Stop"};
constexpr std::array<int, 6> kFollowLoops = {0, 1, 2, 4, 8, 16};
}  // namespace

// Builds and wires the controls.
SessionWindow::SessionWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), 560, 300});
    // Resizable (Indus, 18/11/2026 04:42): the grid's cells grow with the window; the room added is kept
    // (preference "sessionSize", in pixels beyond the natural size).
    if (const auto size = sizePreference(m_.host_, "sessionSize", 'x', "0x0")) {
        extraW_ = std::clamp(size->first, 0, kPrefSizeMax);
        extraH_ = std::clamp(size->second, 0, kPrefSizeMax);
    }
    setResizable(true);
    setEdgeBars(kBarW);  // GEM's bars on the edges, the size box where they cross, as the Tracker's
    onResize = [this](int w, int h) {
        extraW_ = std::max(0, w - minW_);
        extraH_ = std::max(0, h - minH_);
        m_.host_.setPreference("sessionSize", std::to_string(extraW_) + "x" + std::to_string(extraH_));
        layout();
    };
}

// Closing the editor turns the controller's lights off.
SessionWindow::~SessionWindow() { shutController(); }

void SessionWindow::shutController() {
    if (gridPort_.empty() || shut_) return;
    shut_ = true;
    for (const auto& msg : plugin::gridOff(layout_)) m_.host_.sendGrid(msg);
    stopController();
}

// Creates the controls, their ids for MIDI learn and the tests, and the scene buttons.
void SessionWindow::build() {
    setTitle("SESSION");
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
             {&arr_, "sessionArr"}, {&stopAll_, "sessionStop"}, {&song_, "sessionSong"}, {&bankL_, "sessionBankL"}, {&bankR_, "sessionBankR"},
             {&trkL_, "sessionTrkL"}, {&trkR_, "sessionTrkR"}, {&ctrl_, "sessionCtrl"}, {&quant_, "sessionQuant"},
             {&legato_, "sessionLegato"}, {&pc_, "sessionPc"}, {&rec_, "sessionRec"}, {&snaps_, "sessionSnapshots"},
             {&showCtrl_, "sessionShowCtrl"}, {&padSizeBtn_, "sessionPadSize"}, {&pads_, "sessionPads"},
             {&sizeBtn_, "sessionSize"}, {&vbar_, "sessionVBar"}, {&hbar_, "sessionHBar"},
             {&curves_, "sessionCurves"}, {&toolbarChk_, "sessionToolbar"}, {&bpm_, "sessionBpm"},
             {&bpmv_, "sessionBpmVal"}, {&tk_, "sessionTk"}, {&tkv_, "sessionTkVal"}})
        w->setId(id);
    // The song's tempo and ticks per line: the ranges of the pattern sequencer's slider and of its Speed.
    bpm_.setRange(60, 240, 0.01);
    bpm_.setTip("The tempo of the song: the entries without their own follow it");
    bpmv_.setMask("999.99");
    bpmv_.setMinChars(6);
    tk_.setRange(1, ymengine::kSpeedMax, 1);
    tk_.setTip("The ticks per line of the song: the entries without their own follow them");
    tkv_.setMask("99");
    tkv_.setMinChars(2);
    curves_.setTip("Curves: the clips play the Song's automation curves of their tracks, from the first entry of their "
                   "pattern (Alt+click on a trigger: the other way, for that launch)");
    toolbarChk_.setTip("Toolbar: a row of buttons for the actions of the cells' menu");
    // Bank as in the Piano Roll: the 4 banks of the group, 20 px, and the narrow arrows, in its 15 px font.
    for (int i = 0; i < ymseq::kBankGroup; ++i) {
        gemui::Button& b = banks_[size_t(i)];
        b.setId(std::string("sessionBank") + char('A' + i));
        b.setPx(15);
        b.setPadding(6, 5);
        b.setMinWidth(20);
    }
    for (gemui::Button* b : {&bankL_, &bankR_}) {
        b->setPx(15);
        b->setPadding(6, 2);
        b->setMinWidth(12);
    }
    hbar_.setHorizontal(true);
    sizeBtn_.setPopup(true);
    fontBtn_.setPopup(true);
    fontBtn_.setId("sessionFont");
    fontBtn_.setTip("Font of the cells: Small (8x8), or Normal (8x16) as the Tracker's (rows at least 20 px high)");
    grid_.setBigFont(m_.host_.preference("sessionFont", "8x8") == "16x8");
    sizeBtn_.setTip("Size of the cells, whatever the window's: a wider window shows more tracks");
    padSizeBtn_.setPopup(true);
    padSizeBtn_.setTip("Size of the controller drawn under the grid");
    arr_.setTip("Back to the arrangement: all the tracks play the pattern or the Song again, at once");
    stopAll_.setTip("Stops all the tracks at the next loop of the pattern");
    song_.setTip("Open the Song window and chain patterns");
    bankL_.setTip("4 banks before");
    bankR_.setTip("4 banks after");
    trkL_.setTip("Previous 8 tracks");
    trkR_.setTip("Next 8 tracks");
    ctrl_.setPopup(true);
    ctrl_.setTip("Grid controller: any grid of pads that send notes, on its MIDI port; its rows, columns and first note "
                  "are kept for that port");
    quant_.setPopup(true);
    quant_.setTip("When a clip launched starts: at the next loop of the pattern played, bar, beat, or at the next step");
    legato_.setTip("A clip launched starts at the position of the clip it replaces, not from its beginning");
    pc_.setTip("Program Change n launches the scene of pattern n (1 = A1, 0 the arrangement) instead of choosing an "
               "instrument");
    rec_.setIcon(&static_cast<const gemui::Bitmap&>(icons::kSmallRec));  // its dot, red in the Color look
    rec_.setIconColor(gemui::colors::kRecord);
    rec_.setTip("Rec: the clips launched and stopped written into the Song at their step, while it plays (right click: "
                "add at the end of the Song or replace it)");
    snaps_.setPopup(true);
    snaps_.setTip("Snapshots: the clips of every track kept under a name, launched again, or written into the Song in "
                  "order");
    showCtrl_.setTip("Show the grid controller: the cells its pads cover framed, a held pad's cell pressed in, and the "
                     "controller drawn small with its lights");
    showCtrl_.setChecked(showCtrl());
    // The help, in the 8×8 font on two lines.
    hint_.setColor(colors::kHint);
    hint_.setText("A click launches a cell or a scene (Alt: its curves the other way); double click: Piano Roll (Alt: "
                  "Tracker); drag: copy.");
    hint2_.setColor(colors::kHint);
    hint2_.setText("Right click on a cell: note, copy, curves; on a scene: name, colour, follow action.");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&arr_, &stopAll_, &song_, &bankLab_, &bankL_, &banks_[0],
                                                                   &banks_[1], &banks_[2], &banks_[3], &bankR_,
                                                                   &trkL_, &trkLab_, &trkR_, &ctrl_, &quant_,
                                                                   &legato_, &pc_, &rec_, &snaps_, &sizeBtn_, &quantLab_, &sizeLab_, &fontLab_, &fontBtn_, &showCtrl_, &padSizeBtn_, &pads_, &grid_, &songList_, &hint_,
                                                                   &hint2_, &vbar_, &hbar_, &curves_, &toolbarChk_,
                                                                   &bpmLab_, &bpm_, &bpmv_, &tkLab_, &tk_, &tkv_,
                                                                   &toolbar_})
        add(*w);
    buildToolbar();
    grid_.setCellSize(std::atoi(m_.host_.preference("sessionCells", std::to_string(SessionGrid::kMedium)).c_str()));
    bankTexts();
    for (int r = 0; r < SessionGrid::kMaxRows; ++r) {
        SessionScene& b = scenes_[size_t(r)];
        b.setId("sessionScene" + std::to_string(r + 1));
        b.setTip("Scene: this pattern on all the tracks (right click: its name, colour and follow action)");
        add(b);
    }
}

// Connects the grid's callbacks and the buttons: Arrangement, Stop all, banks, tracks, controller, quantization,
// Legato, Program Change, Capture.
void SessionWindow::wire() {
    // Closed, the Session view gives the playback back to the arrangement, the pattern played or the Song (Indus,
    // 18/11/2026 04:44); the clips kept in the project follow (keepSession).
    onClose = [this] {
        if (haveSeq_ && seq_.session) m_.host_.seqCommand(Host::SeqCommand::Session, -2, 0);
        m_.syncWindowButtons();
        m_.seq_.sessionShown();  // the Piano Roll and the Tracker out of Session
    };
    grid_.onCell = [this](int c, int r) { press(c, r, grid_.pressMods.alt); };
    grid_.onSelect = [this](int c, int r) { select(first_ + c, firstPattern() + r); };
    grid_.onMuteSolo = [this](int c, bool solo) { muteSolo(c, solo); };
    grid_.onLevelMenu = [this](int c, gemui::Point at) {  // the menu of the Mixer's fader
        if (const int t = first_ + c; t >= 0 && t < tracks()) m_.mix_.faderMenu(t, at);
    };
    grid_.onLevel = [this](int c, int v, bool start) {  // the Mixer's fader of the track
        const int t = first_ + c;
        if (t < 0 || t >= tracks()) return;
        m_.mix_.setFader(t, v < 0 ? m_.mix_.faderDefault(t) : v, start);
        updateView();
    };
    grid_.onOpen = [this](int c, int r, gemui::Modifiers mods) {
        openCell(first_ + c, firstPattern() + r, mods.alt);
    };
    grid_.onCellMenu = [this](int c, int r, gemui::Point at) {
        if (const int pat = patternAt(r); pat >= 0) cellMenu(first_ + c, pat, at);
    };
    grid_.onDrop = [this](int fc, int fr, int tc, int tr) {
        const int base = firstPattern();
        copyCell(first_ + fc, base + fr, first_ + tc, base + tr);
        select(first_ + tc, base + tr);
    };
    for (int r = 0; r < SessionGrid::kMaxRows; ++r) {
        // A scene clicked is selected too: it and its pattern's clips framed, the cell selected before not.
        scenes_[size_t(r)].onClick = [this, r] {
            if (const int pat = patternAt(r); pat >= 0) selectScene(pat);
            press(-1, r);
        };
        scenes_[size_t(r)].onContext = [this, r](gemui::Point) { sceneMenu(r); };
        // A scene dragged onto the Sequencer: an entry of its pattern there (Indus, 25/11/2026 09:17, S3).
        scenes_[size_t(r)].onDragDrop = [this, r](gemui::Point at) {
            if (const int pat = patternAt(r); pat >= 0) m_.arrange().dropScene(pat, at);
        };
    }
    // A clip dragged onto the Sequencer: the cell of its track there plays it (S3).
    grid_.onDropOut = [this](int c, int r, gemui::Point at) {
        if (const int pat = patternAt(r); pat >= 0) m_.arrange().dropClip(first_ + c, pat, at);
    };
    arr_.onClick = [this] { m_.host_.seqCommand(Host::SeqCommand::Session, -2, 0); };
    stopAll_.onClick = [this] { launch(-1, -1); };
    song_.onClick = [this] { m_.openSong(); };
    // The arrows show the 4 banks before or after, the bank in the same place (as the Piano Roll's).
    bankL_.onClick = [this] { setBank(bank_ - ymseq::kBankGroup); };
    bankR_.onClick = [this] { setBank(std::min(bank_ + ymseq::kBankGroup, kBanks - 1)); };
    for (int i = 0; i < ymseq::kBankGroup; ++i)
        banks_[size_t(i)].onClick = [this, i] { setBank(bank_ / ymseq::kBankGroup * ymseq::kBankGroup + i); };
    sizeBtn_.onClick = [this] { sizeMenu(); };
    fontBtn_.onClick = [this] { fontMenu(); };
    // The bars: the vertical one the banks, its top the first; the horizontal one the first track shown.
    vbar_.onChange = [this](double v) {  // its maximum is the first pattern of the last page shown (A-9)
        // Its last position shows the last patterns, from a row that need not start a bank (Indus, 26/11/2026 21:23,
        // point 81, choice 3: « 237-256 », no blank rows); the others a bank each.
        // The bar steps by one row (its last position need not be a multiple of 8): a move goes to the next bank in
        // its direction, so that an arrow or a notch of the wheel still moves a bank.
        const int top = int(std::lround(vbar_.max())), first = top - int(std::lround(v)), was = firstPattern();
        const int b = first > was   ? (first + ymseq::kBankSize - 1) / ymseq::kBankSize
                      : first < was ? first / ymseq::kBankSize
                                    : int(std::lround(double(first) / ymseq::kBankSize));
        if (first == was) return;
        if ((first >= top || b * ymseq::kBankSize > top) && top % ymseq::kBankSize != 0) {
            bank_ = std::clamp(top / ymseq::kBankSize, 0, kBanks - 1);
            rowFirst_ = top;
            refresh();
        } else {
            setBank(std::min(b, top / ymseq::kBankSize));
        }
    };
    hbar_.onChange = [this](double v) { setFirstTrack(int(std::lround(v))); };
    trkL_.onClick = [this] { setFirstTrack(first_ - cols_); };
    trkR_.onClick = [this] { setFirstTrack(first_ + cols_); };
    ctrl_.onClick = [this] { controllerMenu(); };
    padSizeBtn_.onClick = [this] { padSizeMenu(); };
    // The song's tempo and ticks per line, as the Sequencer's sliders set them.
    // (In Ticks timing: the speed and the frames played that give the tempo.)
    m_.bindSlider(bpm_, [this](double v) { m_.seq_.setTempo(v); });
    bpmv_.onCommit = [this](const std::string& t) {
        const std::optional<double> v = gemui::typedNumber(t);
        if (!v || !bpm_.enabled()) return false;
        m_.seq_.setTempo(std::clamp(std::round(*v * 100) / 100, bpm_.min(), bpm_.max()));
        refresh();
        return true;
    };
    const auto setTk = [this](int v) {
        v = std::clamp(v, 1, int(ymengine::kSpeedMax));
        if (v != int(m_.extras_.global.speed)) m_.seq_.edit([v](plugin::NonParamState& st) { st.global.speed = uint8_t(v); });
    };
    m_.bindSlider(tk_, [setTk](double v) { setTk(int(std::lround(v))); });
    tkv_.onCommit = [this, setTk](const std::string& t) {
        const std::optional<int> v = ymseq::parseSpeed(t);
        if (!v) return false;
        setTk(*v);
        refresh();
        return true;
    };
    quant_.onClick = [this] { quantMenu(); };
    legato_.onChange = [this](bool on) { editSession([on](auto& ss) { ss.legato = on; }); };
    showCtrl_.onChange = [this](bool on) {
        m_.host_.setPreference("sessionShowCtrl", on ? "1" : "0");
        refresh();
    };
    pc_.onChange = [this](bool on) { editSession([on](auto& ss) { ss.program = on; }); };
    curves_.onChange = [this](bool on) { editSession([on](auto& ss) { ss.curves = on; }); };
    toolbarChk_.onChange = [this](bool on) {
        m_.host_.setPreference("sessionToolbar", on ? "1" : "0");
        refresh();
    };
    rec_.onClick = [this] { setCapture(!capture_); };
    rec_.onContext = [this](gemui::Point) { recMenu(); };
    snaps_.onClick = [this] { snapshotsMenu(); };
}

int SessionWindow::tracks() const noexcept { return std::clamp(m_.voices(), 1, ymseq::kTracks); }

// The pattern of row r of the grid: from the first of the bank chosen, in order; -1 past the last.
int SessionWindow::patternAt(int r) const noexcept {
    const int p = firstPattern() + r;
    return r >= 0 && p < ymseq::kPatterns ? p : -1;
}

int SessionWindow::firstPattern() const noexcept { return rowFirst_ >= 0 ? rowFirst_ : bank_ * ymseq::kBankSize; }

void SessionWindow::setBank(int b) {
    bank_ = std::clamp(b, 0, kBanks - 1);
    rowFirst_ = -1;
    refresh();
}

// The letters and tips of the 4 banks of the group shown (as the Piano Roll's bankTexts).
void SessionWindow::bankTexts() {
    const int first = bank_ / ymseq::kBankGroup * ymseq::kBankGroup;
    for (int i = 0; i < ymseq::kBankGroup; ++i) {
        const std::string n(1, ymseq::bankName(first + i));
        banks_[size_t(i)].setText(n);
        banks_[size_t(i)].setTip("Bank " + n + ": eight patterns (" + n + "1 to " + n + "8)");
    }
}

// The bars from the bank and the tracks shown, in patterns and tracks (Indus, 25/11/2026 04:50-04:51): the
// vertical one's thumb as long as the rows of patterns shown among the 256, stepping by a bank, greyed when they all
// show at once; the horizontal one's the whole track when every column shows (O-A14).
void SessionWindow::refreshScroll() {
    // The last position shows the last rows of patterns, not rows past the 256th: the range leaves room for the rows
    // shown, so that the thumb never stands for patterns that are not there (A-9). A bank chosen by its
    // button can still go past it (the grid then ends with blank rows): the value is held inside the range.
    const int top = std::max(0, ymseq::kPatterns - std::max(1, rows_));
    vbar_.setRange(0, top, 1);
    vbar_.setPage(std::max(1, rows_), ymseq::kBankSize);
    if (rowFirst_ >= 0 && rowFirst_ != top) rowFirst_ = -1;  // the rows shown changed: back to the bank
    vbar_.setValue(std::clamp(top - firstPattern(), 0, top));
    vbar_.setEnabled(top > 0);
    const int maxFirst = std::max(0, tracks() - cols_);
    hbar_.setRange(0, maxFirst, 1);
    hbar_.setPage(std::max(1, cols_), 1);
    hbar_.setValue(std::clamp(first_, 0, maxFirst));
    hbar_.setEnabled(maxFirst > 0);
}

bool SessionWindow::tkShown() const { return m_.extras_.global.timing == ymengine::SeqTiming::Ticks; }

// Font of the cells: 8x8 or 16x8, kept as the preference "sessionFont"; named Small and Normal, as the
// Tracker's (Indus, 04/12/2026 04:51).
void SessionWindow::fontMenu() {
    std::vector<gemui::MenuItem> items;
    for (const bool big : {false, true}) {
        gemui::MenuItem it;
        it.label = big ? "Normal" : "Small";
        it.pick = [this, big] {
            grid_.setBigFont(big);
            m_.host_.setPreference("sessionFont", big ? "16x8" : "8x8");
            refresh();
        };
        items.push_back(std::move(it));
    }
    m_.trackPopup(fontBtn_, std::move(items), grid_.bigFont() ? 1 : 0);
}

// Size of the cells: Small to Extra large, kept as the preference "sessionCells".
void SessionWindow::sizeMenu() {
    std::vector<gemui::MenuItem> items;
    for (int k = 0; k < SessionGrid::kSizes; ++k) {
        gemui::MenuItem it;
        it.label = kSizeNames[size_t(k)];
        it.pick = [this, k] {
            grid_.setCellSize(k);
            m_.host_.setPreference("sessionCells", std::to_string(k));
            refresh();
        };
        items.push_back(std::move(it));
    }
    m_.trackPopup(sizeBtn_, std::move(items), grid_.cellSize());
}

// Size of the controller drawn small (Indus, 19/11/2026 06:13): Small to Extra large, kept as the preference
// "sessionPadSize".
int SessionWindow::padSize() const {
    return std::clamp(std::atoi(m_.host_.preference("sessionPadSize", "1").c_str()), 0, SessionGrid::kSizes - 1);
}
int SessionWindow::padPx() const { return SessionPads::padSize(padSize()); }
void SessionWindow::padSizeMenu() {
    std::vector<gemui::MenuItem> items;
    for (int k = 0; k < SessionGrid::kSizes; ++k) {
        gemui::MenuItem it;
        it.label = kSizeNames[size_t(k)];
        it.pick = [this, k] {
            m_.host_.setPreference("sessionPadSize", std::to_string(k));
            refresh();
        };
        items.push_back(std::move(it));
    }
    m_.trackPopup(padSizeBtn_, std::move(items), padSize());
}

void SessionWindow::setFirstTrack(int t) {
    first_ = std::clamp(t, 0, std::max(0, tracks() - cols_));
    refresh();
}

void SessionWindow::editSession(const std::function<void(ymseq::Project::SessionState&)>& fn) {
    m_.host_.editExtras([&](plugin::NonParamState& s) { fn(s.seq.session); });
    m_.pullExtras();
    refresh();
}

// track -1: all tracks (a scene); pattern -1: a stop. The pattern is created when needed so that the engine can play
// it.
void SessionWindow::launch(int track, int pattern, bool flip) {
    if (pattern >= 0) {
        m_.host_.editExtras([pattern](plugin::NonParamState& s) { s.seq.ensure(pattern); });
        m_.pullExtras();
    }
    m_.host_.seqCommand(Host::SeqCommand::Session, track, pattern, flip && pattern >= 0 ? 1 : 0);
    // Stopped, a launch starts the pattern played (its loop is the one the clips wait for).
    if (pattern >= 0 && !m_.seq_.playing()) m_.seq_.playKey(false, 0, false);
}

// A press on the grid or a pad: col -1 a scene (its pattern on all the tracks), otherwise the cell of track first_ +
// col.
void SessionWindow::press(int col, int row, bool flip) {
    const int pattern = row >= 0 && row < rows_ ? patternAt(row) : -1;
    if (col < 0) {  // a scene
        if (pattern >= 0 && m_.extras_.seq.used[size_t(pattern)]) launch(-1, pattern, flip);
        return;
    }
    launchCell(first_ + col, pattern, flip);
}

// A cell: its pattern on its track; an empty cell, or pattern -1 (the ■ of the track), stops the track.
void SessionWindow::launchCell(int track, int pattern, bool flip) {
    if (track < 0 || track >= tracks()) return;
    const SessionGrid::Cell k = pattern >= 0 && pattern < ymseq::kPatterns ? cellOf(track, pattern)
                                                                           : SessionGrid::Cell::Empty;
    if (k == SessionGrid::Cell::Empty || k == SessionGrid::Cell::None) launch(track, -1);
    else launch(track, pattern, flip);
}

int SessionWindow::clipOf(int t) const noexcept {
    return seq_.session ? int(seq_.clip[size_t(t)]) : seq_.playing ? seq_.pattern : -1;
}

int SessionWindow::nextOf(int t) const noexcept { return seq_.session ? int(seq_.clipNext[size_t(t)]) : -2; }

SessionGrid::Cell SessionWindow::cellOf(int t, int pat) const {
    using C = SessionGrid::Cell;
    if (t >= tracks() || pat < 0 || pat >= ymseq::kPatterns) return C::None;
    const ymseq::Project& pr = m_.extras_.seq;
    const auto& pt = pr.patterns[size_t(pat)];
    // A null lane is the shared empty track: it has no note, and hasNotes would read its whole length to find that
    // out (no early way out of an empty lane) for every cell of the grid, at each status (O-A1).
    const bool has = pr.used[size_t(pat)] && pt.lanes[size_t(t)] && pt.lane(t).hasNotes(std::max(1, pt.steps));
    const int clip = clipOf(t), next = nextOf(t);
    // A track without notes in the pattern stays an empty cell, played or waiting (outside the session: Indus,
    // 20/11/2026 05:11; in it, a scene launched: Indus, 21/11/2026 17:00): it plays nothing.
    if (!has) return C::Empty;
    if (seq_.playing && clip == pat)
        return next == -1 || (next >= 0 && next != pat) ? C::Stopping : C::Playing;
    return next == pat ? C::Queued : C::Clip;
}

void SessionWindow::show() {
    open();
    refresh();
    m_.seq_.sessionShown();  // the Piano Roll and the Tracker in Session
}

// ------------------------------------------------------------------------------------------- cells

// Selects a cell (keyboard target) and brings it into view: its bank and its group of 8 tracks.
void SessionWindow::select(int track, int pattern, bool keys) {
    selScene_ = -1;  // one selection at a time
    keySel_ = keys;
    selT_ = std::clamp(track, 0, tracks() - 1);
    selP_ = std::clamp(pattern, 0, ymseq::kPatterns - 1);
    // The cell in view: its bank when outside the rows shown, and its page of tracks.
    if (const int top = firstPattern(); selP_ < top || selP_ >= top + rows_) {
        bank_ = selP_ / ymseq::kBankSize;
        rowFirst_ = -1;
    }
    if (selT_ < first_ || selT_ >= first_ + cols_) first_ = selT_ / cols_ * cols_;
    refresh();
    // The Piano Roll open edits the clip selected (P1).
    m_.seq_.sessionSelected(selT_, selP_);
}

// A scene launched from elsewhere (the Tracker's grid of the session, T2): as a click on it.
void SessionWindow::launchScene(int pattern) {
    if (pattern >= 0 && pattern < ymseq::kPatterns && m_.extras_.seq.used[size_t(pattern)]) launch(-1, pattern);
}

// The scene of a pattern selected (Indus, 21/11/2026 03:33): it and the clips of the pattern framed, the cell
// selected before let go (the keys then start again from the first cell shown).
void SessionWindow::selectScene(int pattern) {
    selT_ = selP_ = -1;
    keySel_ = sceneWaited_ = false;
    selScene_ = std::clamp(pattern, 0, ymseq::kPatterns - 1);
    refresh();
}

// The track's lane of pattern fp shared into pattern tp at track tt (lanes are copy-on-write), one undo step of tp; a
// pattern created for it takes the clip's length.
void SessionWindow::copyCell(int ft, int fp, int tt, int tp) {
    const int n = tracks();
    if (ft < 0 || ft >= n || tt < 0 || tt >= n || fp < 0 || fp >= ymseq::kPatterns || tp < 0 ||
        tp >= ymseq::kPatterns || (ft == tt && fp == tp))
        return;
    const ymseq::Project& pr = m_.extras_.seq;
    const ymseq::LanePtr lane = pr.used[size_t(fp)] ? pr.patterns[size_t(fp)].lanes[size_t(ft)] : nullptr;
    const int steps = pr.used[size_t(fp)] ? pr.patterns[size_t(fp)].steps : ymseq::kDefaultSteps;
    const bool fresh = !pr.used[size_t(tp)];
    m_.seq_.pushUndoFor(tp);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        s.seq.ensure(tp);
        ymseq::Pattern& d = s.seq.patterns[size_t(tp)];
        if (fresh) d.steps = steps;  // a new pattern takes the length of the clip
        d.lanes[size_t(tt)] = lane;
        d.compact();
        // Its « Play the curves » with it, as its note (review of 26/11/2026).
        auto& off = s.seq.session.noCurves;
        if (off.contains(ymseq::Project::SessionState::cellKey(ft, fp))) off.insert(ymseq::Project::SessionState::cellKey(tt, tp));
        else off.erase(ymseq::Project::SessionState::cellKey(tt, tp));
    });
    // Its note with it; a cell without one leaves the note of the cell it is dropped on alone, which no undo
    // step would bring back (A-4).
    if (const std::string note = noteOf(ft, fp); !note.empty()) setNote(tt, tp, note);
}

// ------------------------------------------------------------------------------------------- notes

std::string SessionWindow::noteOf(int t, int p) const {
    const auto& notes = m_.extras_.seq.session.notes;
    const auto it = notes.find(ymseq::Project::SessionState::cellKey(t, p));
    return it == notes.end() ? std::string() : it->second;
}

// Trimmed and cut to kNoteMax characters, never in the middle of one (A-7); nothing written when it does not
// change.
void SessionWindow::setNote(int t, int p, const std::string& text) {
    if (t < 0 || t >= ymseq::kTracks || p < 0 || p >= ymseq::kPatterns) return;
    const std::string note = ymseq::Project::cutChars(trimmed(text), ymseq::Project::kNoteMax);
    if (note == noteOf(t, p)) return;
    editSession([&](ymseq::Project::SessionState& ss) {
        const int key = ymseq::Project::SessionState::cellKey(t, p);
        if (note.empty()) ss.notes.erase(key);
        else ss.notes[key] = note;
    });
}

// A right click on a cell (Indus, 25/11/2026 04:11): Note... and Clear note, then Copy, Paste and Clear (as
// Ctrl+C, Ctrl+V and Delete), the Piano Roll and the Tracker (as a double click); then its curves.
void SessionWindow::cellMenu(int t, int p, gemui::Point at) {
    if (t < 0 || t >= tracks() || p < 0 || p >= ymseq::kPatterns) return;
    select(t, p);
    gemui::MenuList::open(m_.desk_, cellItems(t, p), -1, {double(at.x), double(at.y), 1.0, 1.0}, false);
}

std::vector<gemui::MenuItem> SessionWindow::cellItems(int t, int p) {
    const ymseq::Project& pr = m_.extras_.seq;
    const bool notes = pr.used[size_t(p)] && pr.patterns[size_t(p)].lanes[size_t(t)];
    const std::string note = noteOf(t, p);
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem e;
    e.label = "Note...";
    e.tip = "A note on this cell, shown by a folded corner and as its tooltip";
    e.pick = [this, t, p, note] {
        gemui::Alert::Spec spec;
        spec.lines = {{"Note of this cell (blank = none):"}};
        spec.promptButtons();
        spec.inputText = note;
        spec.inputChars = ymseq::Project::kNoteMax;
        gemui::Alert::open(m_.desk_, std::move(spec), [this, t, p](int button, const std::string& text) {
            if (button == gemui::Alert::kPromptOk) setNote(t, p, text);
        });
    };
    items.push_back(e);
    e = {};
    e.label = "Clear note";
    e.disabled = note.empty();
    e.why = "This cell has no note";
    e.pick = [this, t, p] { setNote(t, p, ""); };
    items.push_back(e);
    items.push_back(gemui::MenuItem::separatorItem());
    e = {};
    e.label = "Copy";
    e.key = "^C";
    e.pick = [this, t, p] { copyToClipboard(t, p); };
    items.push_back(e);
    e = {};
    e.label = "Paste";
    e.key = "^V";
    e.disabled = !clipboard_;
    e.why = "Nothing copied";
    e.pick = [this, t, p] { pasteClipboard(t, p); };
    items.push_back(e);
    e = {};
    e.label = "Clear";
    e.key = "Del";
    e.disabled = !notes;
    e.why = "No notes in this cell";
    e.pick = [this, t, p] { clearCell(t, p); };
    items.push_back(e);
    items.push_back(gemui::MenuItem::separatorItem());
    e = {};
    e.label = "Piano Roll";
    e.pick = [this, t, p] { openCell(t, p, false); };
    items.push_back(e);
    e = {};
    e.label = "Tracker";
    e.pick = [this, t, p] { openCell(t, p, true); };
    items.push_back(e);
    // Its curves (Indus, 26/11/2026 06:25-07:13): « Play the curves », the trigger's own rule (on by default,
    // the option Curves on), and a launch the other way, as Alt+click.
    items.push_back(gemui::MenuItem::separatorItem());
    readCurves();
    const bool has = clipHasCurves(t, p);
    const char* none = !trackAutomated(t) ? "This track has no curve in the Song"
                                          : "This pattern is not in the Song: its clips have no curve";
    const bool rule = pr.session.playsCurves(t, p);
    e = {};
    e.label = "Play the curves";
    e.checkable = true;
    e.marked = has && !pr.session.noCurves.contains(ymseq::Project::SessionState::cellKey(t, p));
    e.disabled = !has;
    e.why = none;
    e.pick = [this, t, p] {
        m_.seq_.pushUndoFor(p);  // an undo step of its pattern, which holds the rule (R2)
        editSession([t, p](ymseq::Project::SessionState& ss) {
            const int key = ymseq::Project::SessionState::cellKey(t, p);
            if (!ss.noCurves.erase(key)) ss.noCurves.insert(key);
        });
    };
    items.push_back(e);
    e = {};
    e.label = rule ? "Launch without its curves" : "Launch with its curves";
    e.key = "Alt+click";
    e.disabled = !has || !notes;
    e.why = !has ? none : "No notes in this cell";
    e.pick = [this, t, p] { launchCell(t, p, true); };
    items.push_back(e);
    return items;
}

// Curves: the tracks whose parameters have curves in the Song (in Authentic 3ch and Multi-PSG, those the
// replay plays) and the patterns the Song plays, found once for the grid and the cell menu (S3).
void SessionWindow::readCurves() {
    const ymseq::Project& pr = m_.extras_.seq;
    automated_.reset();
    inSong_.reset();
    if (pr.song.automation.empty()) return;
    const bool studio = ymengine::studioMode(plugin::voiceMode(m_.values_));
    for (const ymseq::AutoLane& l : pr.song.automation)
        if (!l.points.empty() && l.param >= 0 && l.param < plugin::kParamCount &&
            (studio || plugin::authenticCurveParam(l.param)))
            if (const int t = plugin::paramSpec(l.param).track; t >= 0 && t < ymseq::kTracks) automated_.set(size_t(t));
    if (automated_.any())
        for (const ymseq::SongEntry& e : pr.song.entries)
            if (e.kind == ymseq::SongKind::Pattern && e.pat >= 0 && e.pat < ymseq::kPatterns) inSong_.set(size_t(e.pat));
}

bool SessionWindow::trackAutomated(int t) const { return t >= 0 && t < ymseq::kTracks && automated_.test(size_t(t)); }

bool SessionWindow::clipHasCurves(int t, int p) const {
    return trackAutomated(t) && p >= 0 && p < ymseq::kPatterns && inSong_.test(size_t(p));
}

// What the « A » of a trigger shows: the clip playing or launched next, from the Alt of its launch; otherwise its rule.
int SessionWindow::curveMark(int t, int p) const {
    if (t < 0 || t >= ymseq::kTracks || p < 0 || p >= ymseq::kPatterns || !automated_.test(size_t(t)) ||
        !inSong_.test(size_t(p)))
        return 0;
    bool plays = m_.extras_.seq.session.playsCurves(t, p);
    if (seq_.session && seq_.clipNext[size_t(t)] == p) plays = plays != bool(seq_.clipNextFlip >> t & 1);
    else if (seq_.session && seq_.clip[size_t(t)] == p) plays = plays != bool(seq_.clipFlip >> t & 1);
    return plays ? 1 : 2;
}

bool SessionWindow::toolbarShown() const { return m_.host_.prefOn("sessionToolbar", false); }

// The toolbar (Indus, 26/11/2026 06:18-07:13): the cell menu's actions on the cell selected, the follow
// actions of its scene.
void SessionWindow::buildToolbar() {
    using Tool = ToolBar::Tool;
    namespace ic = icons;
    // The entry of that label (or of `also`).
    const auto item = [this](std::string label, std::string also = {}) {
        return [this, label, also] {
            gemui::MenuItem out;
            if (selT_ < 0 || selP_ < 0) {
                out.disabled = true;
                out.why = "Select a cell first";
                return out;
            }
            for (gemui::MenuItem& m : cellItems(selT_, selP_))
                if (m.label == label || (!also.empty() && m.label == also)) return m;
            return out;
        };
    };
    const auto follow = [this](size_t k) {
        return [this, k] {
            gemui::MenuItem out;
            if (selP_ < 0) {
                out.disabled = true;
                out.why = "Select a cell first";
                return out;
            }
            auto items = followItems(selP_);
            if (k >= items.size()) return out;
            gemui::MenuItem m = std::move(items[k]);
            for (size_t i = 0; i < m.sub.size(); ++i) {  // the pop-up's choices, the current one marked
                m.sub[i].checkable = true;
                m.sub[i].marked = int(i) == m.subCur;
            }
            return m;
        };
    };
    toolbar_.setGroups({
        {Tool{&ic::kTbMarker.bitmap(), "", "Note of this cell: a folded corner and its tooltip", item("Note...")},
         Tool{&ic::kClipCopy.bitmap(), "", "Copy the cell: Ctrl+C", item("Copy")},
         Tool{&ic::kClipPaste.bitmap(), "", "Paste on the cell: Ctrl+V", item("Paste")},
         Tool{&ic::kTbRemove.bitmap(), "", "Clear the cell: Delete", item("Clear")}},
        {Tool{&ic::kTbPianoRoll.bitmap(), "", "Open the cell in the Piano Roll (double click)", item("Piano Roll")},
         Tool{&ic::kTbTracker.bitmap(), "", "Open the cell in the Tracker (Alt+double click)", item("Tracker")}},
        {Tool{nullptr, "Follow after", "Follow after: the loops of the scene's clips before their follow action",
              follow(0)},
         Tool{nullptr, "Follow action", "Follow action: the clip that follows the scene's clips", follow(1)}},
        {Tool{&ic::kTbCurves.bitmap(), "", "Play the curves: this trigger plays its track's curves", item("Play the curves")},
         Tool{&ic::kTbLaunchCurves.bitmap(), "", "Launch the cell with or without its curves, this time: Alt+click",
              item("Launch without its curves", "Launch with its curves")}},
    });
    toolbar_.popup = [this](gemui::Widget& anchor, std::vector<gemui::MenuItem> items) {
        m_.popup(anchor, std::move(items), -1);
    };
}

// The steps of a cell copied (Ctrl+C), with its note.
void SessionWindow::copyToClipboard(int t, int p) {
    const ymseq::Project& pr = m_.extras_.seq;
    const bool used = pr.used[size_t(p)];
    clipboard_ = used ? pr.patterns[size_t(p)].lanes[size_t(t)] : nullptr;
    clipboardSteps_ = used ? pr.patterns[size_t(p)].steps : ymseq::kDefaultSteps;
    clipboardNote_ = noteOf(t, p);
    clipboardNoCurves_ = m_.extras_.seq.session.noCurves.contains(ymseq::Project::SessionState::cellKey(t, p));
}

// The steps copied written into a cell (Ctrl+V), one undo step of its pattern; its note with them when it has one
// (A-4: a copy without a note leaves the note already there alone).
void SessionWindow::pasteClipboard(int t, int p) {
    if (!clipboard_) return;
    const bool fresh = !m_.extras_.seq.used[size_t(p)];
    m_.seq_.pushUndoFor(p);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        s.seq.ensure(p);
        ymseq::Pattern& d = s.seq.patterns[size_t(p)];
        if (fresh) d.steps = clipboardSteps_;
        d.lanes[size_t(t)] = *clipboard_;
        d.compact();
        auto& off = s.seq.session.noCurves;  // its « Play the curves » with it
        if (clipboardNoCurves_) off.insert(ymseq::Project::SessionState::cellKey(t, p));
        else off.erase(ymseq::Project::SessionState::cellKey(t, p));
    });
    if (!clipboardNote_.empty()) setNote(t, p, clipboardNote_);
}

void SessionWindow::clearCell(int t, int p) {
    const ymseq::Project& pr = m_.extras_.seq;
    if (t < 0 || t >= tracks() || p < 0 || p >= ymseq::kPatterns || !pr.used[size_t(p)] ||
        !pr.patterns[size_t(p)].lanes[size_t(t)])
        return;
    m_.seq_.pushUndoFor(p);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        s.seq.patterns[size_t(p)].lanes[size_t(t)] = nullptr;
        s.seq.session.noCurves.erase(ymseq::Project::SessionState::cellKey(t, p));  // an empty cell has no rule
    });
}

// The cell's track focused and pattern made current, then the Piano Roll (or the Tracker) opened.
void SessionWindow::openCell(int t, int p, bool tracker) {
    if (t < 0 || t >= tracks() || p < 0 || p >= ymseq::kPatterns) return;
    select(t, p);
    m_.focusTrack(t);
    m_.seq_.edit([p](plugin::NonParamState& s) { s.seq.viewBank = p / ymseq::kBankSize; });
    m_.seq_.selectPattern(p);
    if (tracker) m_.tracker_.show();
    else m_.seq_.show();
}

void SessionWindow::muteSolo(int col, bool solo) {
    const int t = first_ + col;
    if (t < 0 || t >= tracks()) return;
    m_.mix_.toggle(t, solo ? plugin::Track::Solo : plugin::Track::Mute);
    updateView();
}

// Keys of the window in front: arrows move the selected cell, Enter launches it, Delete and Backspace clear it, the
// characters (Ctrl+C/V copy, 1-8 the scenes, 0 stop all) after them.
bool SessionWindow::key(const gemui::KeyEvent& e) {
    using gemui::Key;
    const bool plain = !e.mods.ctrl && !e.mods.alt;
    const bool sel = selT_ >= 0 && selP_ >= 0;
    switch (e.key) {
    case Key::Left: case Key::Right: case Key::Up: case Key::Down: {
        // Ctrl+arrows move the frame of the grid controller (Indus, 07/12/2026 04:05): a track to the left or
        // right, a bank up or down, as its navigation pads (by its width there).
        if (e.mods.ctrl && !e.mods.alt && !e.mods.shift) {
            if (e.key == Key::Left || e.key == Key::Right) setFirstTrack(first_ + (e.key == Key::Right ? 1 : -1));
            else setBank(bank_ + (e.key == Key::Down ? 1 : -1));
            return true;
        }
        if (!plain) return false;
        const int t = sel ? selT_ : first_, p = sel ? selP_ : firstPattern();
        if (!sel) select(t, p, true);
        else
            select(t + (e.key == Key::Right) - (e.key == Key::Left), p + (e.key == Key::Down) - (e.key == Key::Up),
                   true);
        return true;
    }
    case Key::PageUp: case Key::PageDown: case Key::Home: case Key::End: {
        // Indus, 07/12/2026 04:15: PgUp/PgDn the cursor by the rows shown, Home/End to the first or last track
        // of its row; with Ctrl, the controller's frame by the tracks it shows, or to the first or last tracks.
        const bool page = e.key == Key::PageUp || e.key == Key::PageDown;
        const bool fwd = e.key == Key::PageDown || e.key == Key::End;
        if (e.mods.ctrl && !e.mods.alt && !e.mods.shift) {
            // The tracks the controller shows, whether its frame is drawn or not (Indus, 04:17).
            const int width = gridCellCols() > 0 ? gridCellCols() : std::max(1, cols_);
            setFirstTrack(page ? first_ + (fwd ? width : -width) : fwd ? tracks() : 0);
            return true;
        }
        if (!plain) return false;
        const int t = sel ? selT_ : first_, p = sel ? selP_ : firstPattern();
        if (page) select(t, p + (fwd ? rows_ : -rows_), true);
        else select(fwd ? tracks() - 1 : 0, p, true);
        return true;
    }
    case Key::Enter:
        if (!sel || !plain) return false;
        launchCell(selT_, selP_);
        return true;
    case Key::Delete: case Key::Backspace:
        if (!sel || !plain) return false;
        clearCell(selT_, selP_);
        return true;
    case Key::Character: {
        const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        if (e.mods.ctrl && !e.mods.alt && sel && c == 'C') {
            copyToClipboard(selT_, selP_);
            return true;
        }
        if (e.mods.ctrl && !e.mods.alt && sel && c == 'V' && clipboard_) {
            pasteClipboard(selT_, selP_);
            return true;
        }
        if (!plain || e.mods.shift) return false;
        if (c >= '1' && c <= '8') {  // the scenes of the bank
            press(-1, c - '1');
            return true;
        }
        if (c == '0') {
            launch(-1, -1);
            return true;
        }
        return false;
    }
    default: return false;
    }
}

// ------------------------------------------------------------------------------------------- menus

// Menu of the launch quantization: the loop of the pattern, a bar, a beat, a step.
void SessionWindow::quantMenu() {
    std::vector<gemui::MenuItem> items;
    for (int q = 0; q < ymengine::kSeqLaunchQuants; ++q) {
        gemui::MenuItem it;
        it.label = kQuantNames[size_t(q)];
        it.pick = [this, q] { editSession([q](auto& ss) { ss.quant = q; }); };
        items.push_back(std::move(it));
    }
    m_.trackPopup(quant_, std::move(items), std::clamp(m_.extras_.seq.session.quant, 0, ymengine::kSeqLaunchQuants - 1));
}

// The menu of a scene: the name and colour of its pattern and the follow action of its clips.
void SessionWindow::sceneMenu(int row) {
    const int pat = patternAt(row);
    if (pat < 0) return;
    std::vector<gemui::MenuItem> items;
    m_.seq_.patternLookItems(pat, items);
    items.push_back(gemui::MenuItem::separatorItem());
    for (gemui::MenuItem& m : followItems(pat)) items.push_back(std::move(m));
    m_.trackPopup(scenes_[size_t(row)], std::move(items), -1);
}

// Follow after and Follow action of a pattern's clips, its current choices marked.
std::vector<gemui::MenuItem> SessionWindow::followItems(int pat) {
    std::vector<gemui::MenuItem> items;
    const ymseq::Pattern& pt = m_.extras_.seq.patterns[size_t(pat)];
    const auto setFollow = [this, pat](int after, int action) {
        m_.seq_.pushUndoFor(pat);
        m_.seq_.edit([&](plugin::NonParamState& s) {
            s.seq.ensure(pat);
            ymseq::Pattern& p = s.seq.patterns[size_t(pat)];
            if (after >= 0) p.followAfter = uint8_t(after);
            if (action >= 0) p.followAction = uint8_t(action);
        });
    };
    gemui::MenuItem after;
    after.label = "Follow after";
    for (size_t i = 0; i < kFollowLoops.size(); ++i) {
        gemui::MenuItem e;
        const int n = kFollowLoops[i];
        e.label = n == 0 ? "Never" : n == 1 ? "1 loop" : std::to_string(n) + " loops";
        e.pick = [setFollow, n] { setFollow(n, -1); };
        if (pt.followAfter == n) after.subCur = int(i);
        after.sub.push_back(std::move(e));
    }
    after.subMarks = true;
    items.push_back(std::move(after));
    gemui::MenuItem action;
    action.label = "Follow action";
    for (int a = 0; a < ymengine::kSeqFollows; ++a) {
        gemui::MenuItem e;
        e.label = kFollowNames[size_t(a)];
        e.pick = [setFollow, a] { setFollow(-1, a); };
        action.sub.push_back(std::move(e));
    }
    action.subMarks = true;
    action.subCur = std::clamp(int(pt.followAction), 0, ymengine::kSeqFollows - 1);
    if (pt.followAfter == 0) {
        action.disabled = true;
        action.why = "Choose after how many loops first";
    }
    items.push_back(std::move(action));
    return items;
}

// ------------------------------------------------------------------------------------------- engine status

// At 30 Hz: the clips kept in the project when they change, Capture, then a refresh (or only the progress).
void SessionWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    const auto& s = t.seq;
    const bool changed = !haveSeq_ || s.session != seq_.session || s.playing != seq_.playing ||
                         s.pattern != seq_.pattern || s.clip != seq_.clip || s.clipNext != seq_.clipNext;
    const bool clips = haveSeq_ ? s.session != seq_.session || s.clip != seq_.clip : s.session;
    const bool moved = s.clipStep != seq_.clipStep || (!s.session && (s.step != seq_.step || s.stepAbs != seq_.stepAbs));
    // The Song's column follows the entry played.
    if (songList_.visible() && (!haveSeq_ || s.songPos != seq_.songPos || s.playing != seq_.playing ||
                                s.session != seq_.session))
        songList_.repaint();
    seq_ = s;
    haveSeq_ = true;
    if (clips) keepSession(s);
    captureStep(s);
    // The Level row follows the Mixer's faders moved elsewhere (the Mixer, the Tracker, the Sequencer window, a
    // controller).
    bool levels = false;
    const SessionGrid::View& gv = grid_.view();  // the view drawn, the tracks of the mode (O-A12)
    const int n = tracks();
    for (int c = 0; c < gv.cols; ++c) {
        const int tr = first_ + c;
        const int v = tr < n ? std::clamp(m_.mix_.faderValue(tr), 0, 100) : 0;
        if (v != gv.level[size_t(c)]) levels = true;
    }
    // The tracks' meters (Indus, 21/11/2026 16:59, they did not move, nothing filled them).
    const bool meters = isOpen() ? vu_.update(t) : (vu_.serial = t.serial, false);
    if (changed) refresh();
    else if (moved || levels || meters) updateView();
}

// The session kept in the project each time its clips change, launched again when the project is loaded.
void SessionWindow::keepSession(const ymengine::Engine::SeqStatus& s) {
    const ymseq::Project::SessionState& cur = m_.extras_.seq.session;
    if (cur.on == s.session && (!s.session || cur.clips == s.clip)) return;
    m_.host_.editExtras([&](plugin::NonParamState& st) {
        st.seq.session.on = s.session;
        if (s.session) st.seq.session.clips = s.clip;
    });
    m_.pullExtras();
}

// Rec on or off: off, the take under way ends where it is. Armed again, Replace the Song may empty it once
// more (A-3).
void SessionWindow::setCapture(bool on) {
    if (!on && take_) finishTake();
    capture_ = on;
    capHave_ = false;
    recWiped_ = false;
    refresh();
}

// Rec (Indus, 25/11/2026 04:16; Capture): while the Session plays, each new combination of clips (or
// the silence of every track) starts a segment at the step its clips started, written at once as an entry at the end
// of the Song (a Rest for a silence); the entry counts the loops as they pass. A take starts at the first clip
// launched with one undo step of the Song, emptied first with Replace the Song (once for each arming of Rec),
// and ends when the Session stops playing or Rec goes off.
void SessionWindow::captureStep(const ymengine::Engine::SeqStatus& s) {
    if (!capture_ || !s.session || !s.playing) {
        if (take_) finishTake();
        return;
    }
    const int n = tracks();
    std::array<int16_t, ymseq::kTracks> clips;
    clips.fill(-1);
    bool any = false;
    for (int t = 0; t < n; ++t) {
        clips[size_t(t)] = s.clip[size_t(t)];
        any = any || clips[size_t(t)] >= 0;
    }
    if (!take_) {
        // Nothing launched yet: the take waits for the first clip, so that arming Rec alone neither empties the Song
        // nor opens it with a Rest (A-3).
        if (!any) return;
        take_ = true;
        capHave_ = false;
        m_.song_.pushUndo();
        if (m_.extras_.seq.session.recReplace && !recWiped_) {
            recWiped_ = true;
            m_.seq_.edit([](plugin::NonParamState& st) { st.seq.song.entries.clear(); });
        }
    }
    // The position went back while the Session kept playing (a loop of the host's transport, a Locate, MIDI SPP, Play
    // from start): the segment under way is closed on the last step seen and a new one starts here, so that no length
    // is ever measured across the jump (A-2).
    bool jumped = false;
    if (capHave_ && s.stepAbs < capLast_) {
        closeSegment(capLast_ + 1);
        capHave_ = false;
        jumped = true;
    }
    capLast_ = s.stepAbs;
    if (!capHave_ || clips != capClips_) {
        // The segment starts where the clips that changed started their loop; a stop alone, at the step seen. Not
        // after a jump (N-B2): the clips were already playing before it, their loop began in the segment just
        // closed, and dating the new one from there counted those steps twice — an extra repeat in the Song, and a
        // part of a loop that was never played.
        int64_t start = s.stepAbs;
        if (!jumped)
            for (int t = 0; t < n; ++t)
                if (clips[size_t(t)] >= 0 && (!capHave_ || clips[size_t(t)] != capClips_[size_t(t)])) {
                    start = s.stepAbs - std::max<int>(0, s.clipStep[size_t(t)]);
                    break;
                }
        if (capHave_) {
            start = std::max(start, capStart_);
            closeSegment(start);
        }
        if (noRoom_) {  // the segment just closed found no slot for its part of a loop (A-8)
            recNoRoom();
            return;
        }
        capHave_ = true;
        capClips_ = clips;
        capStart_ = start;
        capEntry_ = -1;
        capRest_ = !any;
        capPat_ = any ? capturePattern(clips) : -1;
        if (any && capPat_ < 0) {  // no pattern slot free: Rec goes off instead of writing nothing more (A-8)
            noRoom_ = true;
            recNoRoom();
            return;
        }
        capSteps_ = any ? std::max(1, m_.extras_.seq.patterns[size_t(capPat_)].steps) : 1;
        m_.seq_.edit([&](plugin::NonParamState& st) {
            ymseq::SongEntry e = any ? ymseq::SongEntry{} : ymseq::SongEntry::rest(ymseq::SongKind::Rest, 1);
            if (any) e.pat = capPat_;
            st.seq.song.entries.push_back(e);
            capEntry_ = int(st.seq.song.entries.size()) - 1;
        });
        return;
    }
    if (capEntry_ < 0) return;
    const auto& entries = m_.extras_.seq.song.entries;
    if (!ourEntry(entries, capEntry_)) {
        capEntry_ = -1;  // the Song changed meanwhile
        return;
    }
    const int64_t played = std::max<int64_t>(0, s.stepAbs - capStart_);
    if (capRest_) {
        const int len = int(std::min<int64_t>(played + 1, 256));
        if (len != entries[size_t(capEntry_)].arg)
            m_.seq_.edit([&](plugin::NonParamState& st) { st.seq.song.entries[size_t(capEntry_)].arg = len; });
        return;
    }
    const int rep = int(std::min<int64_t>(played / capSteps_ + 1, ymseq::kSongRepeatMax));
    if (rep <= entries[size_t(capEntry_)].rep) return;
    m_.seq_.edit([&](plugin::NonParamState& st) { st.seq.song.entries[size_t(capEntry_)].rep = rep; });
}

// The Song entry the take is writing is still entry `at` (A-1): without this test a take would write over, or
// erase, an entry the user added, removed or brought back with undo while it was running.
bool SessionWindow::ourEntry(const std::vector<ymseq::SongEntry>& entries, int at) const noexcept {
    if (at < 0 || at >= int(entries.size())) return false;
    const ymseq::SongEntry& e = entries[size_t(at)];
    return capRest_ ? e.kind == ymseq::SongKind::Rest
                    : e.kind == ymseq::SongKind::Pattern && e.pat == capPat_;
}

// The segment written up to `end` (its first step after it): the whole loops as the entry's repeats and the part of a
// loop left as a pattern that long after it; a silence as Rests of up to 256 steps. A segment of no step goes. Its
// length never goes past the last step seen (A-2), and the entry is checked again in the state itself, where
// another window may have changed the Song since the last pull (A-1).
void SessionWindow::closeSegment(int64_t end) {
    if (capEntry_ < 0) return;
    const int at = capEntry_;
    capEntry_ = -1;
    if (!ourEntry(m_.extras_.seq.song.entries, at)) return;
    const int64_t seen = std::max(capLast_ + 1, capStart_);  // the step after the last one the take saw
    const int64_t dur = std::max<int64_t>(0, std::min(end, seen) - capStart_);
    if (capRest_) {
        m_.seq_.edit([&](plugin::NonParamState& st) {
            auto& es = st.seq.song.entries;
            if (!ourEntry(es, at)) return;
            if (dur <= 0) {
                es.erase(es.begin() + at);
                return;
            }
            es[size_t(at)].arg = int(std::min<int64_t>(dur, 256));
            for (int64_t left = dur - 256; left > 0; left -= 256)
                es.push_back(ymseq::SongEntry::rest(ymseq::SongKind::Rest, int(std::min<int64_t>(left, 256))));
        });
        return;
    }
    const int64_t full = dur / capSteps_;
    const int part = int(dur % capSteps_);
    const int partPat = part > 0 ? partPattern(capPat_, part) : -1;
    if (part > 0 && partPat < 0) noRoom_ = true;  // the part of a loop found no slot (A-8)
    m_.seq_.edit([&](plugin::NonParamState& st) {
        auto& es = st.seq.song.entries;
        if (!ourEntry(es, at)) return;
        if (full <= 0) {
            es.erase(es.begin() + at);
        } else {
            es[size_t(at)].rep = int(std::min<int64_t>(full, ymseq::kSongRepeatMax));
            for (int64_t left = full - ymseq::kSongRepeatMax; left > 0; left -= ymseq::kSongRepeatMax) {
                ymseq::SongEntry e;
                e.pat = capPat_;
                e.rep = int(std::min<int64_t>(left, ymseq::kSongRepeatMax));
                es.push_back(e);
            }
        }
        if (partPat >= 0) {
            ymseq::SongEntry e;
            e.pat = partPat;
            es.push_back(e);
        }
    });
}

// The take ends (the Session stopped, Rec off): its last segment up to the last step seen.
void SessionWindow::finishTake() {
    if (capHave_) closeSegment(capLast_ + 1);
    take_ = false;
    capHave_ = false;
    capEntry_ = -1;
    recNoRoom();  // a part of a loop left out for want of a slot (A-8)
}

// No pattern slot left for the take (A-8): Rec goes off where it is and the user is told, instead of a take
// that looks as if it were still being written. Never calls finishTake, which would close a segment again.
void SessionWindow::recNoRoom() {
    if (!noRoom_) return;
    noRoom_ = false;
    take_ = false;
    capHave_ = false;
    capEntry_ = -1;
    capture_ = false;
    refresh();
    m_.showMessage("No free pattern left: Rec is off and the take stops here.", gemui::AlertIcon::Note);
}

// The first `steps` steps of pattern `pat`: one that already holds them, or a new one in the first free slot.
int SessionWindow::partPattern(int pat, int steps) {
    const ymseq::Project& pr = m_.extras_.seq;
    if (pat < 0 || pat >= ymseq::kPatterns || !pr.used[size_t(pat)]) return -1;
    ymseq::Pattern cand = pr.patterns[size_t(pat)];
    cand.steps = std::clamp(steps, 1, cand.steps);
    cand.name.clear();
    // The steps past its length dropped (A-8): the pattern then holds no hidden note that reappears when it
    // is made longer, and it matches a pattern of that length already there instead of taking one more slot.
    for (ymseq::LanePtr& l : cand.lanes)
        if (l) {
            const auto cut = std::make_shared<ymseq::Lane>(*l);
            for (int st = cand.steps; st < ymseq::kSteps; ++st) cut->clearStep(st);
            l = cut;
        }
    for (int st = cand.steps; st < ymseq::kSteps; ++st) cand.bpm[size_t(st)] = 0;
    cand.compact();
    return patternSlot(cand);
}

// The pattern that holds `cand`: one already there with the same content, or `cand` written into the first free slot;
// -1 when every slot is used. The tail capturePattern and partPattern had in common (O-A5).
int SessionWindow::patternSlot(const ymseq::Pattern& cand) {
    const ymseq::Project& pr = m_.extras_.seq;
    int slot = -1;
    for (int i = 0; i < ymseq::kPatterns; ++i) {
        if (pr.used[size_t(i)] && pr.patterns[size_t(i)].sameContent(cand)) return i;
        if (slot < 0 && !pr.used[size_t(i)]) slot = i;
    }
    if (slot < 0) return -1;
    m_.seq_.edit([&](plugin::NonParamState& st) {
        st.seq.ensure(slot);
        ymseq::Pattern& d = st.seq.patterns[size_t(slot)];
        d.steps = cand.steps;
        d.lanes = cand.lanes;
        d.bpm = cand.bpm;
    });
    return slot;
}

// Right click on Rec: where a take goes, kept in the project.
void SessionWindow::recMenu() {
    std::vector<gemui::MenuItem> items(2);
    items[0].label = "Add at the end of the Song";
    items[0].pick = [this] { editSession([](ymseq::Project::SessionState& ss) { ss.recReplace = false; }); };
    items[1].label = "Replace the Song";
    items[1].tip = "A take empties the Song first (one undo step)";
    items[1].pick = [this] { editSession([](ymseq::Project::SessionState& ss) { ss.recReplace = true; }); };
    m_.popup(rec_, std::move(items), m_.extras_.seq.session.recReplace ? 1 : 0);
}

// ------------------------------------------------------------------------------------------- snapshots

// The clips now: those of the Session playing, a clip waiting in place of the one it replaces; stopped or outside it,
// the ones kept in the project (the status only holds the clips while it plays, A-11).
std::array<int16_t, ymseq::kTracks> SessionWindow::clipsNow() const {
    std::array<int16_t, ymseq::kTracks> c = m_.extras_.seq.session.clips;
    if (haveSeq_ && seq_.session && seq_.playing)
        for (int t = 0; t < ymseq::kTracks; ++t)
            c[size_t(t)] = seq_.clipNext[size_t(t)] >= -1 ? seq_.clipNext[size_t(t)] : seq_.clip[size_t(t)];
    for (int t = tracks(); t < ymseq::kTracks; ++t) c[size_t(t)] = -1;
    return c;
}

// False past kSnapshotsMax, so that a caller does not believe one was kept (A-10); a name is cut on a
// character boundary (A-7) and an empty one falls back on its number.
bool SessionWindow::takeSnapshot(const std::string& name) {
    const auto& snaps = m_.extras_.seq.session.snapshots;
    const int count = int(snaps.size());
    if (count >= ymseq::Project::kSnapshotsMax) return false;
    std::string label = ymseq::Project::cutChars(name, ymseq::Project::kSnapshotNameMax);
    if (label.empty()) label = "Snapshot " + std::to_string(count + 1);  // a name the user gave: never translated
    const auto clips = clipsNow();
    editSession([&](ymseq::Project::SessionState& ss) {
        if (int(ss.snapshots.size()) >= ymseq::Project::kSnapshotsMax) return;
        ymseq::Project::SessionState::Snapshot sn;
        sn.name = label;
        sn.clips = clips;
        ss.snapshots.push_back(std::move(sn));
    });
    return true;
}

// Every track's clip launched (a stop where it had none), then Play when stopped, as a scene. The clips of the tracks
// the mode no longer has are left where they are: no pattern is created for a clip that is never launched
// (A-11).
void SessionWindow::launchSnapshot(int k) {
    const auto& snaps = m_.extras_.seq.session.snapshots;
    if (k < 0 || k >= int(snaps.size())) return;
    const auto clips = snaps[size_t(k)].clips;
    const int n = tracks();
    m_.host_.editExtras([&](plugin::NonParamState& st) {
        for (int t = 0; t < n; ++t)
            if (clips[size_t(t)] >= 0) st.seq.ensure(clips[size_t(t)]);
    });
    m_.pullExtras();
    bool any = false;
    for (int t = 0; t < n; ++t) {  // O-A13
        m_.host_.seqCommand(Host::SeqCommand::Session, t, clips[size_t(t)]);
        any = any || clips[size_t(t)] >= 0;
    }
    if (any && !m_.seq_.playing()) m_.seq_.playKey(false, 0, false);
}

// Each snapshot in order as an entry at the end of the Song, its pattern holding its clips and its name as the
// entry's marker; one undo step.
void SessionWindow::snapshotsToSong() {
    const auto snaps = m_.extras_.seq.session.snapshots;
    if (snaps.empty()) return;
    m_.song_.pushUndo();
    const int n = tracks();  // O-A13
    // The entries are added in one edit (O-A7): one per snapshot meant up to sixteen pulls of the state and
    // as many full refreshes for the same result. capturePattern keeps its own edit, in the same order as before.
    std::vector<ymseq::SongEntry> add;
    for (const auto& sn : snaps) {
        bool any = false;
        for (int t = 0; t < n; ++t) any = any || sn.clips[size_t(t)] >= 0;
        ymseq::SongEntry e = ymseq::SongEntry::rest(ymseq::SongKind::Rest, ymseq::kSongRestSteps);
        if (any) {
            const int pat = capturePattern(sn.clips);
            if (pat < 0) continue;
            e = ymseq::SongEntry{};
            e.pat = pat;
        }
        // the Song keeps kSongMarkerMax bytes of a marker (State.cpp, Song::setMarker), so the cut stays
        // within them: a longer name came back shorter, cut in the middle of a character, after a save (N-B1).
        e.marker = ymseq::Project::cutChars(sn.name, ymseq::kSongMarkerMax, ymseq::kSongMarkerMax);
        add.push_back(e);
    }
    if (add.empty()) return;
    m_.seq_.edit([&](plugin::NonParamState& st) {
        auto& es = st.seq.song.entries;
        es.insert(es.end(), add.begin(), add.end());
    });
}

// Take a snapshot..., then each snapshot (Launch, Rename..., Replace with the clips now, Delete), then Snapshots to
// Song.
// The box that asks for a snapshot's name (Take a snapshot..., Rename...): the text trimmed and given to `done` when
// the user says OK (O-A6).
void SessionWindow::nameBox(const std::string& title, const std::string& text, std::function<void(std::string)> done) {
    gemui::Alert::Spec spec;
    spec.lines = {{title}};
    spec.promptButtons();
    spec.inputText = text;
    spec.inputChars = ymseq::Project::kSnapshotNameMax;
    gemui::Alert::open(m_.desk_, std::move(spec), [done = std::move(done)](int button, const std::string& t) {
        if (button != gemui::Alert::kPromptOk) return;
        done(trimmed(t));
    });
}

// One snapshot in the menu: Launch, Rename..., Replace with the clips now, Delete (O-A6).
gemui::MenuItem SessionWindow::snapshotItem(int k) {
    gemui::MenuItem m;
    m.label = std::to_string(k + 1) + " " + m_.extras_.seq.session.snapshots[size_t(k)].name;
    m.raw = true;
    gemui::MenuItem e;
    e.label = "Launch";
    e.pick = [this, k] { launchSnapshot(k); };
    m.sub.push_back(e);
    e = {};
    e.label = "Rename...";
    e.pick = [this, k, name = m_.extras_.seq.session.snapshots[size_t(k)].name] {
        nameBox("Name of the snapshot:", name, [this, k](std::string n) {
            const std::string cut = ymseq::Project::cutChars(n, ymseq::Project::kSnapshotNameMax);  // A-7
            editSession([&](ymseq::Project::SessionState& ss) {
                if (k < int(ss.snapshots.size()) && !cut.empty()) ss.snapshots[size_t(k)].name = cut;
            });
        });
    };
    m.sub.push_back(e);
    e = {};
    e.label = "Replace with the clips now";
    e.pick = [this, k] {
        const auto clips = clipsNow();
        editSession([&](ymseq::Project::SessionState& ss) {
            if (k < int(ss.snapshots.size())) ss.snapshots[size_t(k)].clips = clips;
        });
    };
    m.sub.push_back(e);
    e = {};
    e.label = "Delete";
    e.pick = [this, k] {
        editSession([&](ymseq::Project::SessionState& ss) {
            if (k < int(ss.snapshots.size())) ss.snapshots.erase(ss.snapshots.begin() + k);
        });
    };
    m.sub.push_back(e);
    return m;
}

void SessionWindow::snapshotsMenu() {
    const int count = int(m_.extras_.seq.session.snapshots.size());
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem take;
    take.label = "Take a snapshot...";
    take.tip = "Keep the clip of every track (the clips playing, or waiting to)";
    if (count >= ymseq::Project::kSnapshotsMax) {
        take.disabled = true;
        take.why = "At most " + std::to_string(ymseq::Project::kSnapshotsMax) + " snapshots: delete one first";
    }
    take.pick = [this, count] {
        nameBox("Name of the snapshot:", "Snapshot " + std::to_string(count + 1),
                [this](std::string name) { takeSnapshot(name); });
    };
    items.push_back(std::move(take));
    if (count > 0) items.push_back(gemui::MenuItem::separatorItem());
    for (int k = 0; k < count; ++k) items.push_back(snapshotItem(k));
    items.push_back(gemui::MenuItem::separatorItem());
    gemui::MenuItem song;
    song.label = "Snapshots to Song";
    song.tip = "Each snapshot in order at the end of the Song, its name as the entry's marker (one undo step)";
    if (count == 0) {
        song.disabled = true;
        song.why = "No snapshot yet";
    }
    song.pick = [this] { snapshotsToSong(); };
    items.push_back(std::move(song));
    m_.popup(snaps_, std::move(items), -1);
}

// The pattern that plays these clips: the one all the tracks play, one already holding them, or a new one (the first
// free slot) sharing their steps; -1 when there is no room.
int SessionWindow::capturePattern(const std::array<int16_t, ymseq::kTracks>& clips) {
    const ymseq::Project& pr = m_.extras_.seq;
    const int n = tracks();
    bool same = true;
    for (int t = 1; t < n; ++t) same = same && clips[size_t(t)] == clips[0];
    if (same && clips[0] >= 0) return clips[0];
    ymseq::Pattern cand;
    cand.steps = 1;
    bool bpm = false;
    for (int t = 0; t < n; ++t)
        if (const int c = clips[size_t(t)]; c >= 0 && pr.used[size_t(c)]) {
            cand.steps = std::max(cand.steps, pr.patterns[size_t(c)].steps);
            if (!bpm) cand.bpm = pr.patterns[size_t(c)].bpm;
            bpm = true;
        }
    for (int t = 0; t < n; ++t) {
        const int c = clips[size_t(t)];
        if (c < 0 || !pr.used[size_t(c)]) continue;
        const ymseq::Pattern& src = pr.patterns[size_t(c)];
        const ymseq::LanePtr& l = src.lanes[size_t(t)];
        if (!l || src.steps == cand.steps) {
            cand.lanes[size_t(t)] = l;
            continue;
        }
        auto copy = std::make_shared<ymseq::Lane>(*l);  // a shorter clip repeated over the longest one
        copy->repeat(src.steps, cand.steps);
        cand.lanes[size_t(t)] = std::move(copy);
    }
    cand.compact();
    return patternSlot(cand);
}

// ------------------------------------------------------------------------------------------- view

// The view of the grid: the names of the tracks and patterns shown, the state of each cell, the progress of the playing
// clips, the scenes playing or queued, the stops, M and S, the colours of the Color look and the selection.
SessionGrid::View SessionWindow::buildView() {
    const ymseq::Project& pr = m_.extras_.seq;
    const int n = tracks();
    first_ = std::clamp(first_, 0, std::max(0, n - cols_));
    SessionGrid::View v;
    v.cols = cols_;
    readCurves();  // the curves, once for the whole grid
    v.curvesOn = pr.session.curves;
    for (int c = 0; c < cols_; ++c) {
        const int t = first_ + c;
        if (t >= n) continue;
        v.automated[size_t(c)] = automated_.test(size_t(t));
        v.names[size_t(c)] = m_.trackName(t);
        gemui::Color tint = 0;
        if (m_.trackTint(t, tint)) v.trackTint[size_t(c)] = tint;
        v.mute[size_t(c)] = m_.iv(t, plugin::Track::Mute) != 0;
        v.solo[size_t(c)] = m_.iv(t, plugin::Track::Solo) != 0;
        v.level[size_t(c)] = uint8_t(std::clamp(m_.mix_.faderValue(t), 0, 100));
        v.meter[size_t(c)] = uint8_t(std::clamp(int(std::lround(vu_.level[size_t(t)])), 0, 100));
        v.hold[size_t(c)] = uint8_t(std::clamp(int(std::lround(vu_.hold[size_t(t)])), 0, 100));
        v.clip[size_t(c)] = vu_.clip[size_t(t)];
    }
    v.vu = m_.host_.preference("sessionVu", "1") == "1";
    v.slider = m_.host_.preference("sessionLevel", "1") == "1";
    // The clip of each track: the session's, or the pattern played on all the tracks outside it.
    v.rows = rows_;
    // A scene plays (or waits) when every track holds its pattern: the clip, and the clip to come, that all the
    // tracks share are found once instead of once per row (O-A2). kDiffer is no pattern, as the rows below
    // only ask about patterns 0 and up.
    constexpr int kDiffer = -3;
    int common = n > 0 ? clipOf(0) : kDiffer, commonNext = n > 0 ? nextOf(0) : kDiffer;
    for (int t = 1; t < n; ++t) {
        if (clipOf(t) != common) common = kDiffer;
        if (nextOf(t) != commonNext) commonNext = kDiffer;
    }
    // The notes of the cells, looked up only when there are any (O-A3).
    const auto& notes = pr.session.notes;
    for (int r = 0; r < rows_; ++r) {
        const int pat = patternAt(r);
        if (pat < 0) break;  // past the last pattern: nothing there
        const bool used = pr.used[size_t(pat)];
        if (used) {
            const std::string& name = pr.patterns[size_t(pat)].name;
            v.sceneNames[size_t(r)] = name.empty() ? patternLabel(pat) : name;
            gemui::Color tint = 0;
            if (m_.patternTint(pat, tint)) v.sceneTint[size_t(r)] = tint;
        }
        v.scenePlaying[size_t(r)] = used && n > 0 && seq_.playing && common == pat;
        v.sceneQueued[size_t(r)] = used && n > 0 && commonNext == pat;
        for (int c = 0; c < cols_; ++c) {
            const int t = first_ + c;
            v.cells[size_t(r)][size_t(c)] = cellOf(t, pat);
            if (const auto k = v.cells[size_t(r)][size_t(c)]; k != SessionGrid::Cell::None && k != SessionGrid::Cell::Empty)
                v.curves[size_t(r)][size_t(c)] = uint8_t(curveMark(t, pat));
            // Its note, only when it has one: the rows and the columns are walked in order, so the notes stay sorted
            // by their key (A-12).
            if (t < n && !notes.empty())
                if (const auto it = notes.find(ymseq::Project::SessionState::cellKey(t, pat));
                    it != notes.end() && !it->second.empty())
                    v.notes.emplace_back(SessionGrid::View::noteKey(r, c), it->second);
            if (t < n && seq_.session && seq_.playing && seq_.clip[size_t(t)] == pat && seq_.clipLen[size_t(t)] > 0)
                v.progress[size_t(r)][size_t(c)] =
                    uint8_t(std::clamp((seq_.clipStep[size_t(t)] + 1) * 255 / seq_.clipLen[size_t(t)], 1, 255));
            // The pattern or the Song playing outside the session (Indus, 20/11/2026 05:02): the same level,
            // from the step played in the pattern (a track with a length of its own: in that length).
            else if (t < n && !seq_.session && seq_.playing && seq_.pattern == pat && seq_.step >= 0) {
                const int own = pr.tracks[size_t(t)].length;
                const int len = own > 0 ? own : pr.patterns[size_t(pat)].steps;
                const int at = own > 0 && seq_.stepAbs >= 0 ? int(seq_.stepAbs % own) : seq_.step;
                if (len > 0) v.progress[size_t(r)][size_t(c)] = uint8_t(std::clamp((at + 1) * 255 / len, 1, 255));
            }
        }
    }
    for (int c = 0; c < cols_ && first_ + c < n; ++c) {
        v.stopQueued[size_t(c)] = nextOf(first_ + c) == -1;
        v.stopped[size_t(c)] = !seq_.playing || clipOf(first_ + c) < 0;
    }
    if (const int top = firstPattern();
        keySel_ && selT_ >= first_ && selT_ < first_ + cols_ && selP_ >= top && selP_ < top + rows_) {
        v.selCol = selT_ - first_;
        v.selRow = selP_ - top;
    }
    // The scene launched framed while one of its clips waits, then let go.
    if (const int top = firstPattern(); selScene_ >= top && selScene_ < top + rows_) {
        const int r = selScene_ - top;
        bool waits = v.sceneQueued[size_t(r)];
        for (int c = 0; c < cols_; ++c) waits = waits || v.cells[size_t(r)][size_t(c)] == SessionGrid::Cell::Queued;
        if (waits) v.selScene = r;
        if (waits) sceneWaited_ = true;
        else if (sceneWaited_) selScene_ = -1;
    }
    // Show controller: the cells its pads cover, and those of the pads held.
    if (showCtrl()) {
        const int top = gridCellTop(), cols = gridCellCols();
        v.ctrlCols = std::clamp(std::min(cols, n - first_), 0, cols_);
        v.ctrlRows = std::clamp(layout_.rows - top, 0, rows_);
        v.ctrlScenes = gridScenes_ && layout_.cols > 1 && !gridPatterns_ && !gridDrums_;  // B7
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < layout_.cols; ++c) {
                const size_t i = size_t(r * layout_.cols + c);
                if (i >= held_.size() || !held_[i] || r - top >= rows_) continue;
                if (c >= cols) v.sceneHeld[size_t(r - top)] = true;
                else if (c < cols_) v.held[size_t(r - top)][size_t(c)] = true;
            }
    }
    return v;
}

// Width of the controller drawn small: its pads, or its name in the 8 x 8 font when wider.
double SessionWindow::padsW() const {
    // No copy of the name to measure it (O-A9).
    const std::string_view name = gridPort_.empty() ? std::string_view("No controller") : std::string_view(gridPort_);
    return std::max(double(SessionPads::widthFor(layout_.cols, padPx())), 8.0 * double(name.size()));
}

// Never without a controller (Indus, 19/11/2026 05:47): the box is then greyed, its preference kept.
bool SessionWindow::showCtrl() const {
    return !gridPort_.empty() && m_.host_.prefOn("sessionShowCtrl", false);
}

void SessionWindow::updateView() {
    if (!isOpen() && gridPort_.empty()) return;
    const SessionGrid::View v = buildView();
    lightGrid();
    if (!isOpen()) return;
    grid_.setView(v);
    updatePads();
}

// The controller drawn small: its lights, the pads held, its name.
void SessionWindow::updatePads() {
    if (!showCtrl()) return;
    SessionPads::View pv;
    pv.rows = layout_.rows;
    pv.cols = layout_.cols;
    pv.pad = padPx();
    plugin::GridTints tints;
    {
        const TrackerGridOnce once(*this);
        pv.lights = gridLights();
        tints = gridTints();  // the clips in their tracks' colours, as on the controller, in the Color look
    }
    pv.tints.resize(tints.size());
    for (size_t i = 0; i < tints.size(); ++i)
        if (tints[i] && gemui::falconLook()) pv.tints[i] = trackColor(tints[i]);
    pv.held = held_;
    pv.held.resize(size_t(layout_.pads()));
    pv.nav = gridNav_ && layout_.rows > 1;
    // Its last column no scenes while the pads are on patterns or drums (review of 19/11/2026).
    pv.scenes = gridScenes_ && layout_.cols > 1 && !gridPatterns_ && !gridDrums_;
    pv.blinkOn = blinkOn_;
    pv.name = gridPort_.empty() ? "No controller" : cdef_ ? cdef_->name : gridPort_;
    pads_.setView(pv);
}

// Reads the project again: the view and the controller's lights, then (window open) the labels, the buttons' states and
// the layout.
void SessionWindow::refresh() {
    updateView();  // the view, the controller's lights and the controller drawn small (O-A4)
    if (!isOpen()) return;
    const int n = tracks();
    // The banks of the group shown, the bank shown on; dotted, a bank where a clip plays (as the Piano Roll's bank of the
    // pattern played); an arrow dotted when such a bank is in the groups it leads to.
    bankTexts();
    const int group = bank_ / ymseq::kBankGroup;
    std::array<bool, kBanks> playing{};
    if (seq_.session && seq_.playing)
        for (int t = 0; t < n; ++t)
            if (const int c = seq_.clip[size_t(t)]; c >= 0 && c < ymseq::kPatterns) playing[size_t(c / ymseq::kBankSize)] = true;
    bool before = false, after = false;
    for (int b = 0; b < kBanks; ++b) {
        if (!playing[size_t(b)]) continue;
        before |= b / ymseq::kBankGroup < group;
        after |= b / ymseq::kBankGroup > group;
    }
    for (int i = 0; i < ymseq::kBankGroup; ++i) {
        const int b = group * ymseq::kBankGroup + i;
        banks_[size_t(i)].setOn(b == bank_);
        banks_[size_t(i)].setPending(b != bank_ && playing[size_t(b)]);
    }
    bankL_.setPending(before);
    bankR_.setPending(after);
    trkLab_.setText("Tracks " + std::to_string(first_ + 1) + "-" + std::to_string(std::min(n, first_ + cols_)));
    bankL_.setEnabled(group > 0);
    bankR_.setEnabled((group + 1) * ymseq::kBankGroup < kBanks);
    sizeBtn_.setText(kSizeNames[size_t(grid_.cellSize())]);
    fontBtn_.setText(grid_.bigFont() ? "Normal" : "Small");
    trkL_.setEnabled(first_ > 0);
    trkR_.setEnabled(first_ + cols_ < n);
    arr_.setOn(!seq_.session);
    song_.setOn(m_.extras_.global.songMode);
    if (songList_.visible() != songListShown()) layout();  // the Song's column comes or goes with Song
    else if (songList_.visible()) songList_.repaint();
    song_.setMarked(m_.extras_.global.songMode || !m_.extras_.seq.song.entries.empty());  // a Song defined too, as in the Tracker
    const ymseq::Project::SessionState& ss = m_.extras_.seq.session;
    quant_.setText(kQuantNames[size_t(std::clamp(ss.quant, 0, ymengine::kSeqLaunchQuants - 1))]);
    legato_.setChecked(ss.legato);
    pc_.setChecked(ss.program);
    curves_.setChecked(ss.curves);
    toolbarChk_.setChecked(toolbarShown());
    if (toolbarShown()) toolbar_.refresh();
    // The tempo and the ticks per line: a held slider is not read back.
    {
        const SeqWindow::TempoShown shown = m_.seq_.tempoShown();
        if (m_.dragging_ != &bpm_) bpm_.setValue(std::clamp(shown.bpm, bpm_.min(), bpm_.max()));
        bpm_.setEnabled(!shown.locked);
        bpmv_.setDim(shown.locked);
        if (!bpmv_.editing()) bpmv_.setText(gemui::formatDecimal("%.2f", shown.bpm));
        const int speed = std::clamp<int>(m_.extras_.global.speed, 1, ymengine::kSpeedMax);
        if (m_.dragging_ != &tk_) tk_.setValue(speed);
        if (!tkv_.editing()) tkv_.setText(std::to_string(speed));
        if (tk_.visible() != tkShown()) layout();
    }
    rec_.setOn(capture_);
    snaps_.setMarked(!ss.snapshots.empty());
    showCtrl_.setChecked(showCtrl());
    showCtrl_.setEnabled(!gridPort_.empty());
    padSizeBtn_.setText(kSizeNames[size_t(padSize())]);
    padSizeBtn_.setEnabled(showCtrl());
    for (int r = 0; r < SessionGrid::kMaxRows; ++r) {
        const int pat = patternAt(r);
        scenes_[size_t(r)].setEnabled(pat >= 0 && m_.extras_.seq.used[size_t(pat)]);
    }
    ctrl_.setText(gridPort_.empty() ? "No controller"
                                     : std::to_string(layout_.cols) + " x " + std::to_string(layout_.rows) + " grid");
    layout();
}

// ------------------------------------------------------------------------------------------- grid controller

// The light of each pad of the controller: the cell it stands for (off, clip, queued blinking, playing), the scenes
// column and the navigation row with those options.
plugin::GridLights SessionWindow::gridLights() const {
    using L = plugin::GridLight;
    using C = SessionGrid::Cell;
    plugin::GridLights g(size_t(layout_.pads()), L::Off);
    const int top = gridCellTop(), cols = gridCellCols();
    const int n = tracks();
    if (!gridDrums_ && !gridPatterns_ && trackerGrid()) {  // the Tracker's Session column
        const TrackerMap k = trackerMap();
        for (int r = 0; r < layout_.rows; ++r)
            for (int c = 0; c < layout_.cols; ++c) g[size_t(r * layout_.cols + c)] = trackerLight(k, c, r);
        return g;
    }
    for (int r = 0; r < layout_.rows; ++r)
        for (int c = 0; c < layout_.cols; ++c) {
            L& l = g[size_t(r * layout_.cols + c)];
            if (r < top) {  // the navigation: lit where it leads somewhere
                const bool on = c == 0   ? bank_ > 0
                                : c == 1 ? bank_ < kBanks - 1
                                : c == 2 ? first_ > 0
                                : c == 3 ? first_ + cols < n
                                : c == 4 || (c == 5 && seq_.session);
                l = on ? L::Clip : L::Off;
                continue;
            }
            if (gridDrums_) {  // the drums: a pad held plays
                if (const int d = drumPadAt(c, r); d >= 0) {
                    const size_t i = size_t(r * layout_.cols + c);
                    l = i < held_.size() && held_[i] ? L::Playing : L::Clip;
                }
                continue;
            }
            if (gridPatterns_) {  // a whole pattern a pad
                const int p = firstPattern() + (r - top) * layout_.cols + c;
                if (p < ymseq::kPatterns && m_.extras_.seq.used[size_t(p)]) l = patternLight(p);
                continue;
            }
            const int pat = firstPattern() + r - top;  // the rows the screen shows (Indus, 27/11/2026 12:52)
            if (c >= cols) {  // the scenes
                if (pat >= ymseq::kPatterns || !m_.extras_.seq.used[size_t(pat)]) continue;
                l = patternLight(pat);
                continue;
            }
            const C k = cellOf(first_ + c, pat);
            l = k == C::Clip ? L::Clip : k == C::Playing ? L::Playing : k == C::Queued ? L::Queued
                : k == C::Stopping ? L::Stopping : L::Off;
        }
    return g;
}

// A scene's or a pattern's pad: playing when every track plays it, waiting when every track goes to it next.
plugin::GridLight SessionWindow::patternLight(int pat) const {
    using L = plugin::GridLight;
    bool all = seq_.playing, allNext = true;
    const int n = tracks();  // O-A13
    for (int t = 0; t < n; ++t) {
        all = all && clipOf(t) == pat;
        allNext = allNext && nextOf(t) == pat;
    }
    return all ? L::Playing : allNext ? L::Queued : L::Clip;
}

// The track colour of each pad that stands for a cell: its track's (1-16), 0 for the others (patterns too).
plugin::GridTints SessionWindow::gridTints() const {
    plugin::GridTints g(size_t(layout_.pads()), 0);
    if (gridPatterns_ || gridDrums_) return g;
    const int top = gridCellTop(), cols = gridCellCols();
    if (trackerGrid()) {  // the Tracker's columns
        const TrackerMap k = trackerMap();
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < std::min(cols, layout_.cols); ++c)
                if (const int t = k.track(c, cols); t >= 0 && t < plugin::kTracks)
                    g[size_t(r * layout_.cols + c)] = m_.extras_.trackColors[size_t(t)];
        return g;
    }
    const int n = tracks();
    for (int r = top; r < layout_.rows; ++r)
        for (int c = 0; c < std::min(cols, layout_.cols); ++c)
            if (const int t = first_ + c; t >= 0 && t < n && t < plugin::kTracks)
                g[size_t(r * layout_.cols + c)] = m_.extras_.trackColors[size_t(t)];
    return g;
}

// A pad pressed: the navigation row (bank -, bank +, tracks -, tracks +, stop all, arrangement), the scenes column, or
// a cell.
void SessionWindow::padPress(int col, int row) {
    const int top = gridCellTop(), cols = gridCellCols();
    held_.resize(size_t(layout_.pads()));
    if (const size_t i = size_t(row * layout_.cols + col); i < held_.size()) held_[i] = true;
    updateView();
    if (!gridDrums_ && !gridPatterns_ && trackerGrid()) {
        trackerPress(col, row);
        return;
    }
    if (row < top) {
        switch (col) {
        case 0: setBank(bank_ - 1); break;
        case 1: setBank(bank_ + 1); break;
        case 2: setFirstTrack(first_ - cols); break;
        case 3: setFirstTrack(first_ + cols); break;
        case 4: launch(-1, -1); break;
        case 5: m_.host_.seqCommand(Host::SeqCommand::Session, -2, 0); break;
        default: break;
        }
        return;
    }
    if (gridDrums_) {  // a Chipdrum or a Digidrum, as a pad of the Drum pads channel
        if (const int d = drumPadAt(col, row); d >= 0) {
            m_.host_.seqCommand(Host::SeqCommand::Pad, d, std::clamp(padVelocity_, 1, 127));
            m_.padHit(d, true, plugin::curvedVelocity(m_.values_, std::clamp(padVelocity_, 1, 127)));
            refresh();
        }
        return;
    }
    if (gridPatterns_) {  // a whole pattern
        const int p = firstPattern() + (row - top) * layout_.cols + col;
        if (p < ymseq::kPatterns && m_.extras_.seq.used[size_t(p)]) launch(-1, p);
        return;
    }
    const int pat = firstPattern() + row - top;  // as the screen
    if (pat >= ymseq::kPatterns) return;
    if (col >= cols) {
        if (m_.extras_.seq.used[size_t(pat)]) launch(-1, pat);
        return;
    }
    launchCell(first_ + col, pat);
}

// A pad released: its cell no longer pressed in.
void SessionWindow::padRelease(int col, int row) {
    if (const size_t i = size_t(row * layout_.cols + col); i < held_.size() && held_[i]) {
        held_[i] = false;
        updateView();
        if (const int d = gridDrums_ ? drumPadAt(col, row) : -1; d >= 0) {
            m_.host_.seqCommand(Host::SeqCommand::Pad, d, 0);
            m_.padHit(d, false, 0);
            refresh();
        }
    }
}

// ------------------------------------------------------------------------ the Tracker's Session column

bool SessionWindow::trackerGrid() const {
    if (trackerGridNow_) return *trackerGridNow_;
    return !gridPort_.empty() && m_.tracker().drivesGrid();
}

// Asked once for a refresh of the lights (O6): gridLights and gridTints then read it from there.
SessionWindow::TrackerGridOnce::TrackerGridOnce(const SessionWindow& w) : w_(w) {
    w_.trackerGridNow_.reset();
    w_.trackerGridNow_ = w_.trackerGrid();
}
SessionWindow::TrackerGridOnce::~TrackerGridOnce() { w_.trackerGridNow_.reset(); }

SessionWindow::TrackerMap SessionWindow::trackerMap() const {
    const TrackerOrder& o = m_.tracker().order();
    TrackerMap k{m_.tracker().shownTracks(), o.scenes(), 0, 0};
    k.colFirst = std::clamp(trkFirst_, 0, std::max(0, int(k.shown.size()) - 1));
    k.sceneFirst = std::clamp(trkScene_, 0, std::max(0, int(k.scenes.size()) - 1));
    return k;
}

int SessionWindow::TrackerMap::track(int col, int cols) const {
    const size_t i = size_t(colFirst + col);
    return col >= 0 && col < cols && i < shown.size() ? shown[i] : -1;
}

int SessionWindow::TrackerMap::scene(int row, int top) const {
    const size_t i = size_t(sceneFirst + row - top);
    return row >= top && i < scenes.size() ? scenes[i] : -1;
}

plugin::GridLight SessionWindow::trackerLight(const TrackerMap& k, int c, int r) const {
    using L = plugin::GridLight;
    using C = SessionGrid::Cell;
    const int top = gridCellTop(), cols = gridCellCols();
    if (r < top) {  // the navigation: the scenes up and down, the columns left and right, stop all, the arrangement,
                    // Shift
        const int rows = layout_.rows - top;
        const size_t i = size_t(r * layout_.cols + c);
        if (c == kShiftPad) return i < held_.size() && held_[i] ? L::Playing : L::Clip;
        const bool on = c == 0   ? k.sceneFirst > 0
                        : c == 1 ? k.sceneFirst + rows < int(k.scenes.size())
                        : c == 2 ? k.colFirst > 0
                        : c == 3 ? k.colFirst + cols < int(k.shown.size())
                        : c == 4 || (c == 5 && seq_.session);
        return on ? L::Clip : L::Off;
    }
    const int pat = k.scene(r, top);
    if (pat < 0) return L::Off;
    if (c >= cols) return patternLight(pat);  // the scenes
    const int t = k.track(c, cols);
    if (t < 0) return L::Off;
    C cell = cellOf(t, pat);
    if (const int d = m_.tracker().digiOf(t); d >= 0 && cell == C::Empty) cell = cellOf(d, pat);  // Merge Digi
    return cell == C::Clip ? L::Clip : cell == C::Playing ? L::Playing : cell == C::Queued ? L::Queued
           : cell == C::Stopping ? L::Stopping : L::Off;
}

void SessionWindow::trackerPress(int col, int row) {
    const int top = gridCellTop(), cols = gridCellCols();
    TrackerWindow& tw = m_.tracker();
    TrackerOrder& o = tw.sceneOrder();
    const int rows = std::max(1, layout_.rows - top);
    if (row < top) {
        const int nsc = int(o.scenes().size()), nshown = int(tw.shownTracks().size());
        switch (col) {
        case 0: trkScene_ = std::max(0, std::min(trkScene_, std::max(0, nsc - 1)) - rows); break;
        case 1: trkScene_ = std::clamp(trkScene_ + rows, 0, std::max(0, nsc - 1)); break;
        case 2: trkFirst_ = std::max(0, std::min(trkFirst_, std::max(0, nshown - 1)) - cols); break;
        case 3: trkFirst_ = std::clamp(trkFirst_ + cols, 0, std::max(0, nshown - 1)); break;
        case 4: launch(-1, -1); break;
        case 5: m_.host_.seqCommand(Host::SeqCommand::Session, -2, 0); break;
        default: break;
        }
        o.repaint();
        updateView();
        return;
    }
    const TrackerMap k = trackerMap();
    const int pat = k.scene(row, top);
    if (pat < 0) return;
    if (col >= cols) {  // the scene
        launchScene(pat);
        o.repaint();
        return;
    }
    const int t = k.track(col, cols);
    if (t < 0) return;
    const size_t sh = size_t(kShiftPad);  // the navigation row's Shift pad, held
    const bool shift = m_.host_.shiftHeld() || (top > 0 && layout_.cols > kShiftPad && sh < held_.size() && held_[sh]);
    if (shift) {  // the clip edited, as a double click on its square
        m_.sequencer().editClip(t, pat);
        o.sceneSel = pat;
    } else {
        o.launchColumn(t, pat);
    }
    o.repaint();
}

// The drum pads held, released (their Digidrum loops end) before the drums mode, the layout or the port changes
// (review of 19/11/2026, B4).
void SessionWindow::releaseDrumPads() {
    if (!gridDrums_) return;
    for (int r = 0; r < layout_.rows; ++r)
        for (int c = 0; c < layout_.cols; ++c) {
            const size_t i = size_t(r * layout_.cols + c);
            if (i < held_.size() && held_[i]) padRelease(c, r);
        }
}

// The drum pads on the grid: from the bottom left pad, row by row upwards, as the pads of a drum machine (on
// an 8-column grid: the Chipdrums the bottom row, the Digidrums the row above); the navigation row is not one.
int SessionWindow::drumPadAt(int col, int row) const {
    if (row < gridCellTop() || col < 0 || col >= layout_.cols) return -1;
    const int d = (layout_.rows - 1 - row) * layout_.cols + col;
    return d >= 0 && d < ymengine::kDrumPads ? d : -1;
}

void SessionWindow::lightGrid() {
    if (gridPort_.empty()) return;
    plugin::GridLights now;
    plugin::GridTints tints;
    {
        const TrackerGridOnce once(*this);
        now = gridLights();
        tints = gridTints();
    }
    const bool changed = !lit_ || *lit_ != now || !litTints_ || *litTints_ != tints;
    // A script's on_lights lights the pads itself, otherwise the file's (or the default) colours.
    if (script_ && !script_->failed() && script_->has("on_lights")) {
        if (changed || litBlink_ != blinkOn_) {
            const ScriptCall call(*this);
            script_->onLights(now, tints, layout_.rows, layout_.cols, blinkOn_);
        }
        if (script_ && script_->failed()) scriptFailed();
    } else
        for (const auto& msg : plugin::gridRender(layout_, now, blinkOn_, lit_ ? &*lit_ : nullptr, litBlink_, &tints,
                                                  litTints_ ? &*litTints_ : nullptr))
            m_.host_.sendGrid(msg);
    lit_ = now;
    litTints_ = tints;
    litBlink_ = blinkOn_;
    if (changed) stateDirty_ = true;
}

// The settings of a port, kept under its name ("grid:<port>" = "rows,cols,first note,options": 1 the scenes, 2 the
// navigation, 4 the pads on patterns), 8 x 8 from note 36 for a port never set (Indus, 16/11/2026 18:22: recognised and set again when it
// comes back).
plugin::GridLayout SessionWindow::layoutOf(const std::string& port, bool& scenes, bool& nav, bool& patterns) const {
    plugin::GridLayout g;
    const std::string v = m_.host_.preference("grid:" + port, "");
    int r = 0, c = 0, n = 0, o = 0;
    const int got = std::sscanf(v.c_str(), "%d,%d,%d,%d", &r, &c, &n, &o);
    if (got >= 3) g = plugin::GridLayout{r, c, n};
    scenes = got == 4 && (o & 1);
    nav = got == 4 && (o & 2);
    patterns = got == 4 && (o & 4);  // the pads launch patterns
    return g.clamped();
}

void SessionWindow::saveLayout() {
    if (gridPort_.empty()) return;
    m_.host_.setPreference("grid:" + gridPort_, std::to_string(layout_.rows) + "," + std::to_string(layout_.cols) +
                                                     "," + std::to_string(layout_.firstNote) + "," +
                                                     std::to_string((gridScenes_ ? 1 : 0) | (gridNav_ ? 2 : 0) | (gridPatterns_ ? 4 : 0) |
                                                                    (gridDrums_ ? 8 : 0)));
}

void SessionWindow::setLayout(const plugin::GridLayout& g) {
    releaseDrumPads();
    if (!gridPort_.empty())
        for (const auto& msg : plugin::gridOff(layout_)) m_.host_.sendGrid(msg);
    layout_ = g.clamped();
    held_.clear();
    saveLayout();
    lit_.reset();
    refresh();
}

void SessionWindow::setControllerOptions(bool scenes, bool nav) {
    gridScenes_ = scenes;
    gridNav_ = nav;
    saveLayout();
    lit_.reset();
    refresh();
}

// Opens a MIDI port as the grid controller ("" closes it), with the layout kept for it; false if it cannot be opened.
bool SessionWindow::openController(const std::string& port) {
    releaseDrumPads();
    if (!gridPort_.empty())
        for (const auto& msg : plugin::gridOff(layout_)) m_.host_.sendGrid(msg);
    if (!gridPort_.empty()) stopController();
    gridPort_.clear();
    lit_.reset();
    litTints_.reset();
    if (!m_.host_.openGridPort(port) || port.empty()) {
        m_.host_.openGridPort("");
        refresh();
        return port.empty();
    }
    gridPort_ = port;
    layout_ = layoutOf(port, gridScenes_, gridNav_, gridPatterns_);
    {  // the pads on the drums: option 8
        int r = 0, c = 0, n = 0, o = 0;
        gridDrums_ = std::sscanf(m_.host_.preference("grid:" + port, "").c_str(), "%d,%d,%d,%d", &r, &c, &n, &o) == 4 &&
                     (o & 8) && !gridPatterns_;
    }
    startController();
    refresh();  // all the lights
    return true;
}

// ------------------------------------------------------------------------------------------- controller files

// What a controller's script acts on (plugincore/ControllerScript.h): the Session, the main window's controls, the
// transport, the grid port.
class ControllerLink : public plugin::ControllerApi {
public:
    explicit ControllerLink(SessionWindow& s) : s_(s), m_(s.m_) {}
    void send(const std::vector<uint8_t>& message) override { m_.host_.sendGrid(message); }
    std::optional<double> get(const std::string& id) override {
        gemui::Widget* w = m_.findById(id);
        if (auto* sl = dynamic_cast<gemui::Slider*>(w); sl && sl->max() != sl->min())
            return (sl->value() - sl->min()) / (sl->max() - sl->min());
        if (auto* b = dynamic_cast<gemui::Button*>(w)) return b->on() ? 1.0 : 0.0;
        return std::nullopt;
    }
    bool set(const std::string& id, double v) override {
        auto* sl = dynamic_cast<gemui::Slider*>(m_.findById(id));
        if (!sl || !std::isfinite(v)) return false;
        sl->input(sl->min() + std::clamp(v, 0.0, 1.0) * (sl->max() - sl->min()));
        return true;
    }
    bool press(const std::string& id) override {
        if (id.rfind("cmd:", 0) == 0 || id.rfind("menu:", 0) == 0) return m_.runMidiCommand(id);
        auto* b = dynamic_cast<gemui::Button*>(m_.findById(id));
        if (!b || !b->enabled()) return false;
        b->click();
        return true;
    }
    void log(const std::string& text) override { s_.ctrlLog(text); }
    double timeMs() override { return m_.nowMs_; }
    std::string load(const std::string& key) override { return m_.host_.preference(storeKey(key), ""); }
    void store(const std::string& key, const std::string& value) override {
        if (key.size() <= 64 && value.size() <= 4096) m_.host_.setPreference(storeKey(key), value);
    }
    void play() override {
        if (!m_.seq_.playing()) m_.seq_.togglePlay();
    }
    void stop() override { m_.host_.seqCommand(Host::SeqCommand::Stop); }
    void record() override { m_.seq_.toggleRecord(); }
    bool playing() override { return m_.seq_.playing(); }
    bool recording() override { return m_.seq_.recording(); }
    std::pair<int, int> position() override {
        const int step = std::max(0, int(s_.seq_.step));
        return {step / 16, step % 16};
    }
    int pattern() override { return m_.currentPattern(); }
    void setPattern(int n) override {
        if (n >= 0 && n < ymseq::kPatterns) m_.host_.seqCommand(Host::SeqCommand::Select, n);
    }
    int track() override { return m_.cur_; }
    void setTrack(int t) override {
        if (t >= 0 && t < s_.tracks()) m_.focusTrack(t);
    }
    int tracks() override { return s_.tracks(); }
    void launch(int track, int row) override {
        if (track >= 0 && track < s_.tracks() && row >= 0 && row < ymseq::kPatterns) s_.launchCell(track, row);
    }
    void stopTrack(int track) override {
        if (track >= 0 && track < s_.tracks()) s_.launch(track, -1);
    }
    void scene(int row) override {
        if (row >= 0 && row < ymseq::kPatterns && m_.extras_.seq.used[size_t(row)]) s_.launch(-1, row);
    }
    std::string cellState(int track, int row) override {
        if (track < 0 || track >= s_.tracks() || row < 0 || row >= ymseq::kPatterns) return "empty";
        using C = SessionGrid::Cell;
        switch (s_.cellOf(track, row)) {
        case C::Clip: return "clip";
        case C::Playing: return "playing";
        case C::Queued: return "queued";
        case C::Stopping: return "stopping";
        default: return "empty";
        }
    }
    int bank() override { return s_.bank_; }
    void setBank(int b) override { s_.setBank(b); }
    int sessionRows() override { return s_.rows_; }
    int sessionCols() override { return s_.cols_; }
    plugin::GridLayout gridLayout() override { return s_.layout_; }
    void padPress(int col, int row) override {
        s_.padVelocity_ = 100;  // a press of the script's: at 100, not the last pad's velocity (review)
        s_.padPress(col, row);
    }
    void padRelease(int col, int row) override { s_.padRelease(col, row); }
    void refreshLights() override { s_.relight_ = true; }
    double volume(int t) override { return get("mixFad" + std::to_string(t)).value_or(0); }
    void setVolume(int t, double v) override { set("mixFad" + std::to_string(t), v); }
    bool mute(int t) override { return get("mixMute" + std::to_string(t)).value_or(0) > 0.5; }
    void setMute(int t, bool on) override {
        if (mute(t) != on) press("mixMute" + std::to_string(t));
    }
    bool solo(int t) override { return get("mixSolo" + std::to_string(t)).value_or(0) > 0.5; }
    void setSolo(int t, bool on) override {
        if (solo(t) != on) press("mixSolo" + std::to_string(t));
    }

private:
    std::string storeKey(const std::string& key) const {
        return "ctrlStore:" + (s_.cdef_ ? s_.cdef_->id : std::string()) + ":" + key;
    }
    SessionWindow& s_;
    MainWindow& m_;
};

void SessionWindow::ctrlLog(std::string line) {
    if (line.size() > 200) line.resize(200);
    ctrlLog_.push_back(std::move(line));
    if (ctrlLog_.size() > 50) ctrlLog_.erase(ctrlLog_.begin());
}

void SessionWindow::scriptFailed() {
    if (!script_) return;
    const std::string e = "Script error: " + script_->error();
    ctrlLog(e);
    m_.badge_.show(e, m_.deskH_);
}

// The port just opened: the file of the port (chosen, otherwise the one that matches), its grid for the layout (its
// options unless the user set them), its init messages, its script started.
void SessionWindow::startController() {
    cdef_.reset();
    retireScript();
    ctrlFollow_.clear();
    ctrlDecoder_.reset();
    ctrlLog_.clear();
    stateDirty_ = true;
    const std::string want = m_.host_.preference("ctrl:" + gridPort_, "");
    const plugin::ControllerDef* d = want == "-"      ? nullptr
                                     : !want.empty() ? plugin::controllerById(m_.controllers(), want)
                                                     : plugin::controllerForPort(m_.controllers(), gridPort_);
    if (!d) return;
    cdef_ = *d;
    if (cdef_->grid) {
        layout_ = *cdef_->grid;
        // Its options until the user chooses (the 4th field of "grid:<port>").
        int r = 0, c = 0, n = 0, o = 0;
        if (std::sscanf(m_.host_.preference("grid:" + gridPort_, "").c_str(), "%d,%d,%d,%d", &r, &c, &n, &o) < 4) {
            gridScenes_ = cdef_->scenes;
            gridNav_ = cdef_->navigation;
            gridPatterns_ = cdef_->patterns;
            gridDrums_ = false;
        }
    }
    for (const auto& msg : cdef_->init) m_.host_.sendGrid(msg);
    ctrlFollow_.resize(cdef_->map.size());
    if (!cdef_->script.empty()) {
        link_ = std::make_unique<ControllerLink>(*this);
        script_ = std::make_unique<plugin::ControllerScript>(*link_);
        // The chunk's top level runs in load() too: a reload it reaches only sets the script aside (non-regression
        // 23/11/2026, N5).
        bool loaded = false;
        const plugin::ControllerScript* const started = script_.get();
        {
            const ScriptCall call(*this);
            loaded = script_->load(cdef_->script, cdef_->scriptName);
        }
        if (loaded && script_ && script_.get() == started) {  // not replaced meanwhile (its own init already ran)
            const ScriptCall call(*this);
            script_->init();
        }
        if (script_ && script_->failed()) scriptFailed();
    }
}

void SessionWindow::stopController() {
    if (script_ && !script_->failed()) {
        // Set aside before its exit: a reload reached from on_exit finds no script to stop again (R60).
        const ScriptCall call(*this);
        plugin::ControllerScript& s = *script_;
        retireScript();
        s.exit();
    }
    if (cdef_)
        for (const auto& msg : cdef_->exit) m_.host_.sendGrid(msg);
    retireScript();
    cdef_.reset();
}

SessionWindow::ScriptCall::ScriptCall(SessionWindow& win) noexcept : w(win) { ++w.scriptDepth_; }

SessionWindow::ScriptCall::~ScriptCall() {
    if (--w.scriptDepth_ > 0) return;
    w.retiredScripts_.clear();  // before the links they use
    w.retiredLinks_.clear();
}

void SessionWindow::retireScript() {
    if (scriptDepth_ > 0) {
        if (script_) retiredScripts_.push_back(std::move(script_));
        if (link_) retiredLinks_.push_back(std::move(link_));
    }
    script_.reset();
    link_.reset();
}

void SessionWindow::controllersChanged() {
    if (gridPort_.empty()) return;
    const std::string port = gridPort_;
    openController(port);
}

void SessionWindow::setControllerFile(const std::string& id) {
    if (gridPort_.empty()) return;
    m_.host_.setPreference("ctrl:" + gridPort_, id);
    controllersChanged();
}

// The controller's file in its menu: Automatic (the one that matches), None, each file; reload, the folder, a copy of
// the file to the user's folder, the script's state and log.
void SessionWindow::controllerFileMenu(std::vector<gemui::MenuItem>& items) {
    const bool off = gridPort_.empty();
    const std::string want = off ? std::string() : m_.host_.preference("ctrl:" + gridPort_, "");
    gemui::MenuItem file;
    file.label = "Controller file";
    file.subMarks = true;
    const auto add = [&](std::string label, bool raw, const std::string& id) {
        gemui::MenuItem e;
        e.label = std::move(label);
        e.raw = raw;
        if (want == id) file.subCur = gemui::nextPickIndex(file.sub);
        e.pick = [this, id] { setControllerFile(id); };
        file.sub.push_back(std::move(e));
    };
    const plugin::ControllerDef* match = off ? nullptr : plugin::controllerForPort(m_.controllers(), gridPort_);
    add(match ? m_.langs_.translate("Automatic") + ": " + match->name : "Automatic", match != nullptr, "");
    add("None", false, "-");
    file.sub.push_back(gemui::MenuItem::separatorItem());
    for (const plugin::ControllerDef& d : m_.controllers())
        add((d.vendor.empty() ? d.name : d.vendor + " " + d.name) + (d.factory() ? "" : " *"), true, d.id);
    if (off) {
        file.disabled = true;
        file.why = "Choose the port of the grid first";
    }
    items.push_back(std::move(file));
    gemui::MenuItem reload;
    reload.label = "Reload controller files";
    reload.pick = [this] { m_.reloadControllers(); };
    items.push_back(std::move(reload));
    gemui::MenuItem open;
    open.label = "Open the controllers folder";
    open.disabled = m_.host_.controllersFolder().empty();
    open.why = "No folder of controllers here";
    open.pick = [this] { m_.openControllersFolder(); };
    items.push_back(std::move(open));
    gemui::MenuItem copy;
    copy.label = "Copy this file to my folder";
    copy.disabled = !cdef_ || !cdef_->factory() || m_.host_.controllersFolder().empty();
    copy.why = "No factory file in use";
    copy.pick = [this] {
        if (!cdef_) return;
        const std::string folder = m_.copyControllerToUser(cdef_->id);
        m_.badge_.show(folder.empty() ? "The file could not be copied" : "Copied to " + folder, m_.deskH_);
    };
    items.push_back(std::move(copy));
    // The script's state, its log; the files that do not read.
    gemui::MenuItem state;
    state.label = !script_ ? "Script: none" : script_->failed() ? "Script: error..." : "Script: running...";
    state.disabled = !script_ && m_.controllerErrors().empty();
    state.why = "No script and no error";
    state.pick = [this] {
        std::vector<std::string> lines;
        if (script_ && script_->failed()) lines.push_back(script_->error());
        for (const auto& [folder, error] : m_.controllerErrors()) lines.push_back(folder + ": " + error);
        const size_t from = ctrlLog_.size() > 8 ? ctrlLog_.size() - 8 : 0;
        for (size_t i = from; i < ctrlLog_.size(); ++i) lines.push_back(ctrlLog_[i]);
        if (lines.empty()) lines.push_back("Nothing logged");
        gemui::Alert::Spec spec;
        for (const std::string& l : lines) {
            // 55 characters a line, as the alerts in the 8x8 font.
            for (size_t at = 0; at < l.size(); at += 55) spec.lines.push_back({l.substr(at, 55), 12});
        }
        gemui::Alert::open(m_.desk_, std::move(spec), [](int, const std::string&) {});
    };
    items.push_back(std::move(state));
}

// Menu of the controller: the ports, the layouts (rows x columns), the first note, the scenes and navigation options.
void SessionWindow::controllerMenu() {
    std::vector<gemui::MenuItem> items;
    int checked = 0;
    gemui::MenuItem none;
    none.label = "None";
    none.pick = [this] {
        openController("");
        m_.host_.setPreference("gridPort", "");
    };
    items.push_back(std::move(none));
    for (const std::string& p : m_.host_.gridPorts()) {
        gemui::MenuItem it;
        it.label = p;
        it.raw = true;  // the name of the port
        if (p == gridPort_) checked = int(items.size());
        it.pick = [this, p] {
            if (openController(p)) m_.host_.setPreference("gridPort", p);
        };
        items.push_back(std::move(it));
    }
    items.push_back(gemui::MenuItem::separatorItem());
    controllerFileMenu(items);
    items.push_back(gemui::MenuItem::separatorItem());
    const bool off = gridPort_.empty();
    const bool fixed = cdef_ && cdef_->grid;
    const auto noPort = [off](gemui::MenuItem& m) {
        if (!off) return;
        m.disabled = true;
        m.why = "Choose the port of the grid first";
    };
    // Rows, columns and notes given by the controller's file.
    const auto noFile = [fixed](gemui::MenuItem& m) {
        if (!fixed) return;
        m.disabled = true;
        m.why = "Set by the controller's file";
    };
    // The size of the grid and its first note (Indus, 16/11/2026 18:19).
    const auto sizeMenu = [this, &noPort, &noFile](const char* label, int cur, auto set) {
        gemui::MenuItem m;
        m.label = std::string(label) + " " + std::to_string(cur);
        for (int n = 1; n <= plugin::kGridMaxSize; ++n) {
            gemui::MenuItem e;
            e.label = std::to_string(n);
            e.pick = [this, n, set] {
                plugin::GridLayout g = layout_;
                set(g, n);
                setLayout(g);
            };
            m.sub.push_back(std::move(e));
        }
        m.subMarks = true;
        m.subCur = cur - 1;
        noPort(m);
        noFile(m);
        return m;
    };
    items.push_back(sizeMenu("Rows", layout_.rows, [](plugin::GridLayout& g, int n) { g.rows = n; }));
    items.push_back(sizeMenu("Columns", layout_.cols, [](plugin::GridLayout& g, int n) { g.cols = n; }));
    gemui::MenuItem note;
    note.label = "First note " + std::to_string(layout_.firstNote) + "...";
    note.pick = [this] { firstNoteBox(); };
    noPort(note);
    noFile(note);
    items.push_back(std::move(note));
    // Its last column the scenes, its top row the navigation (point 12).
    gemui::MenuItem sc;
    sc.label = "Last column: scenes";
    sc.checkable = true;
    sc.marked = gridScenes_;
    sc.pick = [this] { setControllerOptions(!gridScenes_, gridNav_); };
    noPort(sc);
    items.push_back(std::move(sc));
    gemui::MenuItem nv;
    nv.label = "Top row: navigation";
    nv.checkable = true;
    nv.marked = gridNav_;
    nv.tip = "Its first 6 pads: bank -, bank +, tracks -, tracks +, stop all, arrangement";
    nv.pick = [this] { setControllerOptions(gridScenes_, !gridNav_); };
    noPort(nv);
    items.push_back(std::move(nv));
    // The pads launch whole patterns, one a pad from the first of the bank shown (Indus, 19/11/2026 16:40).
    gemui::MenuItem pt;
    pt.label = "Pads: patterns";
    pt.checkable = true;
    pt.marked = gridPatterns_;
    pt.tip = "Each pad a whole pattern, row by row from the first of the bank shown; off: a clip of a track";
    pt.pick = [this] {
        releaseDrumPads();
        gridPatterns_ = !gridPatterns_;
        if (gridPatterns_) gridDrums_ = false;
        setControllerOptions(gridScenes_, gridNav_);
    };
    noPort(pt);
    items.push_back(std::move(pt));
    // The pads play the drums (Indus, 19/11/2026 19:11): the 8 Chipdrums and the 8 Digidrums, from the
    // bottom left pad, as the Drum pads channel does.
    gemui::MenuItem dr;
    dr.label = "Pads: drums";
    dr.checkable = true;
    dr.marked = gridDrums_;
    dr.tip = "16 pads from the bottom left play the 8 Chipdrums then the 8 Digidrums, as the Drum pads channel";
    dr.pick = [this] {
        releaseDrumPads();
        gridDrums_ = !gridDrums_;
        if (gridDrums_) gridPatterns_ = false;
        setControllerOptions(gridScenes_, gridNav_);
    };
    noPort(dr);
    items.push_back(std::move(dr));
    m_.trackPopup(ctrl_, std::move(items), checked);
}

void SessionWindow::firstNoteBox() {
    gemui::Alert::Spec spec;
    spec.lines = {{"Note of the bottom left pad (0-127):"}};
    spec.promptButtons();
    spec.inputText = std::to_string(layout_.firstNote);
    spec.inputChars = 30;
    gemui::Alert::open(m_.desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        const auto v = gemui::typedNumber(text);
        if (!v) return;
        plugin::GridLayout g = layout_;
        g.firstNote = int(std::lround(*v));
        setLayout(g);
    });
}

void SessionWindow::tickGrid() {
    // The port chosen last ("gridPort"), opened when it is there: at the start, and again each time it comes back
    // (looked for once a second); unplugged, it is closed until then.
    const double now = m_.nowMs_;
    if (!gridStarted_ || now - portsAt_ >= 1000 || now < portsAt_) {
        gridStarted_ = true;
        portsAt_ = now;
        const std::string want = m_.host_.preference("gridPort", "");
        if (!want.empty()) {
            const auto ports = m_.host_.gridPorts();
            const bool there = std::find(ports.begin(), ports.end(), want) != ports.end();
            if (there && gridPort_ != want) openController(want);
            else if (!there && gridPort_ == want) openController("");
        }
    }
    if (gridPort_.empty()) return;
    std::vector<uint8_t> msg;
    int col = 0, row = 0;
    for (int i = 0; i < 256 && !gridPort_.empty() && m_.host_.gridMessage(msg); ++i) {
        // The script first, then the file's map, then the pads.
        if (script_ && !script_->failed()) {
            bool handled = false;
            {
                const ScriptCall call(*this);
                handled = script_->onMidi(msg);
            }
            if (script_ && script_->failed()) scriptFailed();
            if (handled) continue;
        }
        if (cdef_ && !cdef_->map.empty() && !msg.empty() && msg[0] < 0xF0 && msg.size() <= 3) {
            std::array<uint8_t, 3> m3{};
            std::copy(msg.begin(), msg.end(), m3.begin());
            bool took = false;
            for (const plugin::LearnEvent& e : ctrlDecoder_.decode(m3))
                took = m_.applyBindings(cdef_->map, ctrlFollow_, e) || took;
            if (took) continue;
        }
        padVelocity_ = msg.size() >= 3 ? msg[2] & 0x7F : 100;
        if (plugin::gridDecode(layout_, msg.data(), msg.size(), col, row)) padPress(col, row);
        else if (plugin::gridDecodeOff(layout_, msg.data(), msg.size(), col, row)) padRelease(col, row);
    }
    if (gridPort_.empty()) return;
    if (relight_) {
        relight_ = false;
        lit_.reset();
        litTints_.reset();
        lightGrid();
    }
    // The script's ticks, and on_state when the transport, the pattern, the track or the lights changed.
    if (script_ && !script_->failed()) {
        const bool playing = m_.seq_.playing(), rec = m_.seq_.recording();
        const int pattern = m_.currentPattern(), track = m_.cur_;
        if (playing != statePlaying_ || rec != stateRec_ || pattern != statePattern_ || track != stateTrack_) {
            statePlaying_ = playing;
            stateRec_ = rec;
            statePattern_ = pattern;
            stateTrack_ = track;
            stateDirty_ = true;
        }
        if (stateDirty_) {
            stateDirty_ = false;
            const ScriptCall call(*this);
            script_->onState();
        }
        if (script_ && !script_->failed()) {
            const ScriptCall call(*this);
            script_->onTick();
        }
        if (script_ && script_->failed()) scriptFailed();
    }
    // The lights that wait for the next loop blink, 4 times a second.
    const bool on = std::fmod(m_.nowMs_, 500.0) < 250.0;
    if (on != blinkOn_) {
        blinkOn_ = on;
        lightGrid();
        if (isOpen()) updatePads();
    }
}

// Places the buttons, the scenes, the grid and the bars on the edges; the window takes their size.
void SessionWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;
    double y = oy + 32 + kPad;
    double bx = x;
    const double bh = arr_.naturalHeight();
    for (gemui::Button* b : {&arr_, &stopAll_, &song_, &rec_, &snaps_}) {
        b->setBox({bx, y, b->naturalWidth(), bh});
        bx += b->naturalWidth() + kGap;
    }
    bx += kGap;
    // Bank as in the Piano Roll: its label, then < A B C D >, 6 px between the banks, 2 px beside the arrows.
    {
        const double bkH = std::max(bh, double(banks_[0].naturalHeight()));
        bankLab_.setBox({bx, y + std::round((bh - 16) / 2), bankLab_.naturalWidth(), 16});
        bx += bankLab_.naturalWidth() + kGap;
        std::vector<gemui::Button*> row{&bankL_};
        for (gemui::Button& b : banks_) row.push_back(&b);
        row.push_back(&bankR_);
        for (size_t k = 0; k < row.size(); ++k) {
            gemui::Button* b = row[k];
            b->setBox({bx, y + std::round((bh - bkH) / 2), b->naturalWidth(), bkH});
            bx += b->naturalWidth() + (k == 0 || k + 2 == row.size() ? 2 : 6);
        }
        bx += kGap;
    }
    {
        const double aw = trkL_.widthFor("<");
        trkL_.setBox({bx, y, aw, bh});
        bx += aw + 4;
        const double lw = gemui::Font::width("Tracks 57-64", 16);
        trkLab_.setBox({bx, y + std::round((bh - 16) / 2), lw, 16});
        bx += lw + 4;
        trkR_.setBox({bx, y, aw, bh});
        bx += aw + kGap;
    }
    // Curves and Toolbar at the end of the row (Indus, 26/11/2026 07:12-07:13): the window no wider.
    bx += kGap;
    for (gemui::CheckBox* c : {&curves_, &toolbarChk_}) {
        c->setBox({bx, y + std::round((bh - gemui::CheckBox::kBox) / 2), c->naturalWidth(), double(gemui::CheckBox::kBox)});
        bx += c->naturalWidth() + 2 * kGap;
    }
    bx -= kGap;
    const double row1 = bx - kGap;
    // Second row: the launch, legato, Program Change, Capture, the size of the cells, the controller.
    y += std::max(bh, double(banks_[0].naturalHeight())) + 6;
    bx = x;
    // A label then its pop-up button, as Bank (Indus, 18/11/2026 08:09): Launch [Pattern], Size [Medium].
    const auto label = [&](gemui::Label& l) {
        l.setBox({bx, y + std::round((bh - 16) / 2), l.naturalWidth(), 16});
        bx += l.naturalWidth() + kGap;
    };
    label(quantLab_);
    double qw = 0;
    for (const char* q : kQuantNames) qw = std::max(qw, quant_.widthFor(q));
    quant_.setBox({bx, y, qw, bh});
    bx += qw + kGap;
    const auto check = [&](gemui::CheckBox& c) {
        c.setBox({bx, y + std::round((bh - gemui::CheckBox::kBox) / 2), c.naturalWidth(), double(gemui::CheckBox::kBox)});
        bx += c.naturalWidth() + 2 * kGap;
    };
    check(legato_);
    check(pc_);
    bx += kGap;
    label(sizeLab_);
    double sw = 0;
    for (const char* n : kSizeNames) sw = std::max(sw, sizeBtn_.widthFor(n));
    sizeBtn_.setBox({bx, y, sw, bh});
    bx += sw + 2 * kGap;
    label(fontLab_);
    const double fw = std::max(fontBtn_.widthFor("Normal"), fontBtn_.widthFor("Small"));
    fontBtn_.setBox({bx, y, fw, bh});
    bx += fw + 2 * kGap;
    ctrl_.setBox({bx, y, std::max(ctrl_.naturalWidth(), ctrl_.widthFor("Launchpad Mini MK3")), bh});
    bx += ctrl_.box().w + kGap;
    check(showCtrl_);
    // The size of the controller drawn small, beside its check box.
    double pz = 0;
    for (const char* n : kSizeNames) pz = std::max(pz, padSizeBtn_.widthFor(n));
    bx -= kGap;
    padSizeBtn_.setBox({bx, y, pz, bh});
    bx += pz + 2 * kGap;
    bx -= kGap;
    const double row2 = bx - kGap;
    y += bh + kGap;
    // The line under the rows: the song's tempo and ticks per line, then the toolbar. The
    // sliders stay on its first line when a long translation sends groups of the toolbar to a second one.
    {
        const double lineH = toolbarShown() ? 29 : bh;  // the toolbar's row
        double tx = x;
        const auto slider = [&](gemui::Label& lab, gemui::Slider& sl, gemui::ValueField& val, double sw2, bool on) {
            for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&lab, &sl, &val}) w->setVisible(on);
            if (!on) return;
            const double sy = y + std::round((lineH - 16) / 2);
            lab.setBox({tx, sy, lab.naturalWidth(), 16});
            tx += lab.naturalWidth() + kGap;
            sl.setBox({tx, sy, sw2, 16});
            tx += sw2 + kGap;
            val.setBox({tx, sy, val.naturalWidth(), 16});
            tx += val.naturalWidth() + 2 * kGap;
        };
        slider(bpmLab_, bpm_, bpmv_, 150, true);
        slider(tkLab_, tk_, tkv_, 100, tkShown());
        toolbar_.setVisible(toolbarShown());
        double lh = lineH;
        if (toolbarShown()) lh = toolbar_.place(tx + kGap, y, std::max({row1, row2, tx + kGap + 300}) - (tx + kGap));
        y += lh + kGap;
    }
    // The grid: its cells of the size chosen whatever the window's; the room the window was given beyond its
    // natural size shows more tracks, the rest left blank.
    const int size = grid_.cellSize();
    // The Song's column at the left of the scenes while the Song button is lit, as wide as the scenes'.
    const double lw = songListShown() ? SessionGrid::sceneW(size) + kGap : 0;
    const double natW = SessionGrid::widthFor(SessionGrid::kCols, size) + lw;
    const double hintsW = std::max(hint_.naturalWidth(), hint2_.naturalWidth()) +
                          (showCtrl() ? kGap + padsW() : 0);
    const double contentW = std::max({row1 - x, row2 - x, natW, hintsW});
    const double gw = contentW + extraW_ - lw;
    const double gh = SessionGrid::heightFor(size, grid_.bigFont()) + extraH_;
    songList_.setVisible(lw > 0);
    if (lw > 0) songList_.setBox({x, y, lw - kGap, gh});
    grid_.setBox({x + lw, y, gw, gh});
    // As many tracks as the grid holds, the view rebuilt when that changes.
    if (const int cols = std::min(SessionGrid::colsFor(int(gw), size), std::max(SessionGrid::kCols, tracks()));
        cols != cols_) {
        cols_ = cols;
        first_ = std::clamp(first_, 0, std::max(0, tracks() - cols_));
        if (isOpen()) {
            grid_.setView(buildView());
            trkLab_.setText("Tracks " + std::to_string(first_ + 1) + "-" + std::to_string(std::min(tracks(), first_ + cols_)));
            trkL_.setEnabled(first_ > 0);
            trkR_.setEnabled(first_ + cols_ < tracks());
        }
    }
    // As many patterns as its height holds, the view rebuilt when that changes.
    if (const int rows = SessionGrid::rowsFor(int(gh), size, grid_.bigFont()); rows != rows_ || grid_.view().rows != rows) {
        rows_ = rows;
        if (isOpen()) grid_.setView(buildView());
        else {
            SessionGrid::View v = grid_.view();
            v.rows = rows_;
            grid_.setView(v);
        }
    }
    for (int r = 0; r < SessionGrid::kMaxRows; ++r) {
        SessionScene& b = scenes_[size_t(r)];
        b.setVisible(r < rows_ && patternAt(r) >= 0);
        if (!b.visible()) continue;
        const Rect c = grid_.cellRect(-1, r);
        b.setBox({double(c.x), double(c.y), double(c.w), double(c.h)});
    }
    y += gh + 4;
    hint_.setBox({x, y, hint_.naturalWidth(), 12});
    hint2_.setBox({x, y + 12, hint2_.naturalWidth(), 12});
    // The controller drawn small, under the grid at its right, the hints at its left.
    const bool pads = showCtrl();
    pads_.setVisible(pads);
    if (pads) {
        const double pw = padsW(), ph = SessionPads::heightFor(layout_.rows, padPx());
        pads_.setBox({x + lw + gw - pw, y, pw, ph});
        y += std::max(24.0, ph);
    } else {
        y += 24;
    }
    // The natural size (the minimum), the bars on the right and bottom edges, then the room added with the
    // size box.
    minW_ = int(std::ceil(contentW + 2 * kPad + 12 + kBarW));
    minH_ = int(std::ceil(y + kPad + 6 + kBarW - oy - extraH_));
    // The room added follows the desktop (Indus, 19/11/2026 05:50 and 05:56): in full screen, the work area
    // exactly whatever the size of the cells or the controller shown; otherwise never past it. Changed: laid out again.
    if (const gemui::Desktop* d = desktop(); d && !relayout_) {
        const int dw = d->width(), dh = d->height() - d->workTop();
        const int ew = full() ? std::max(0, dw - minW_) : std::clamp(extraW_, 0, std::max(0, dw - minW_));
        const int eh = full() ? std::max(0, dh - minH_) : std::clamp(extraH_, 0, std::max(0, dh - minH_));
        if (ew != extraW_ || eh != extraH_) {
            extraW_ = ew;
            extraH_ = eh;
            relayout_ = true;
            layout();
            relayout_ = false;
            return;
        }
    }
    const double w = minW_ + extraW_;
    const double h = y + kPad + 6 + kBarW - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    vbar_.setBounds(edgeVBar());
    hbar_.setBounds(edgeHBar());
    refreshScroll();
    placeSizeBox();
    // No repaint of the whole window here: what moved or changed repaints itself (setBox, setText...).
}

// ------------------------------------------------------------------------------------------- Song column

bool SessionWindow::songListShown() const { return m_.extras_.global.songMode; }

const ymseq::Song& SessionWindow::song() const { return m_.extras_.seq.song; }

int SessionWindow::songEntry() const {
    const int n = m_.extras_.seq.song.size();
    if (n == 0) return -1;
    return std::clamp(haveSeq_ ? seq_.songPos : m_.tracker().orderEntry(), 0, n - 1);
}

Rect SessionSongList::rowRect(int r) const {
    const Rect g = w_.grid_.cellRect(-1, r), b = bounds();
    return {b.x, g.y, b.w, g.h};
}

int SessionSongList::entryAt(gemui::Point p) const {
    const int n = w_.song().size();
    for (int r = 0; r < w_.grid_.view().rows; ++r)
        if (rowRect(r).contains(p)) return first + r < n ? first + r : -1;
    return -1;
}

void SessionSongList::paint(gemui::Painter& p) {
    const Rect b = bounds();
    const ymseq::Song& song = w_.song();
    const int n = song.size(), rows = w_.grid_.view().rows, cur = w_.songEntry();
    if (cur != seen_ && cur >= 0 && (cur < first || cur >= first + rows)) first = cur - rows / 2;
    seen_ = cur;
    first = std::clamp(first, 0, std::max(0, n - rows));
    const bool big = w_.grid_.bigFont();
    const int px = big ? 16 : 12;
    const int glyphH = big ? 16 : 12;
    const gemui::RawText raw;
    // The header as the grid's: « Song » over a rule.
    const Rect head = w_.grid_.cellRect(-1, -1);
    p.text(gemui::uiString("Song"), b.x + 4, head.y + (head.h - glyphH) / 2, px, colors::kBlack, 0);
    p.fill({b.x, head.bottom(), b.w, 1}, colors::kBlack);
    const bool arrows = w_.m_.host_.prefOn("loopArrows", false);
    const bool playing = w_.haveSeq_ && w_.seq_.playing && !w_.seq_.session;
    for (int r = 0; r < rows && first + r < n; ++r) {
        const int i = first + r;
        const Rect c = rowRect(r);
        std::string label = std::to_string(i + 1) + " " + orderLabel(song.entries[size_t(i)], arrows);
        // Cut to the column, a whole character at a time (« ↑ » is three bytes; review of 26/11/2026).
        while (!label.empty() && gemui::Font::width(label, px) > c.w - 6) {
            size_t k = label.size() - 1;
            while (k > 0 && (uint8_t(label[k]) & 0xC0) == 0x80) --k;  // the last character's first byte
            label.resize(k);
        }
        gemui::Color ink = colors::kBlack;
        if (i == cur) {
            // Green while it plays in Color; black in monochrome (Indus, 02/12/2026).
            const bool green = playing && gemui::falconLook();
            p.fill(c, green ? colors::kGreen : colors::kBlack);
            if (!green) ink = colors::kWhite;
        }
        p.text(label, c.x + 2, c.y + (c.h - glyphH) / 2, px, ink, 0);
    }
    p.fill({b.right() - 2, b.y, 2, b.h}, colors::kBlack);  // the groove before the scenes
}

void SessionSongList::mouseDown(const gemui::MouseEvent& e) {
    if (e.button != gemui::MouseButton::Left) return;
    if (const int i = entryAt(e.pos); i >= 0) {
        w_.m_.tracker().jumpEntry(i);
        repaint();
    }
}

bool SessionSongList::mouseWheel(const gemui::WheelEvent& e) {
    const int d = e.dy > 0 ? 1 : e.dy < 0 ? -1 : 0;  // dy > 0: towards the bottom (60)
    if (!d) return false;
    first = std::max(0, first + 4 * d);
    repaint();
    return true;
}

std::string SessionSongList::tipAt(gemui::Point p) const {
    const int i = entryAt(p);
    if (i < 0) return "The Song's entries, the one played lit, while Song is on. Its title in the Tracker picks how the Loops read";
    return "Song entry " + std::to_string(i + 1) + ": " + ymseq::songLabel(w_.song().entries[size_t(i)]) +
           "\nClick: jump to it";
}

// Rectangle of a control by id (captures, tests).
std::optional<Rect> SessionWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "sessionWin") return bounds();
    if (id == "sessionGrid") return grid_.bounds();
    if (id == "sessionSong") return songList_.visible() ? std::optional<Rect>(songList_.bounds()) : std::nullopt;
    if (id == "sessionBank") return bankLab_.bounds();
    if (id == "sessionTracks") return trkLab_.bounds();
    for (const gemui::Widget* w : std::initializer_list<const gemui::Widget*>{
             &arr_, &stopAll_, &song_, &bankL_, &bankR_, &banks_[0], &banks_[1], &banks_[2], &banks_[3], &trkL_, &trkR_, &ctrl_,
             &quant_, &legato_, &pc_, &rec_, &snaps_, &sizeBtn_, &fontBtn_, &showCtrl_, &padSizeBtn_, &pads_, &vbar_, &hbar_,
             &bpm_, &bpmv_, &tk_, &tkv_})
        if (w->id() == id) return w->visible() ? std::optional<Rect>(w->bounds()) : std::nullopt;
    for (const SessionScene& b : scenes_)
        if (b.id() == id) return b.visible() ? std::optional<Rect>(b.bounds()) : std::nullopt;
    return std::nullopt;
}

}  // namespace stym::pluginui
