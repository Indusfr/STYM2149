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
#include <cctype>
#include <cstring>
#include <utility>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Desktop.h"
#include "gemui/Font.h"
#include "gemui/FontData.h"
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

// Merge Digi (Indus, 22/12/2026 09:00, his pick « Pastille D »): a D on a square, the Digidrum track's hits in
// the cell; in Color the orange of the Tracker's hit bar, in Mono the ink of the cell's ground.
constexpr uint8_t kDigiD[] = {0x00, 0x00, 0x3C, 0x00, 0x22, 0x00, 0x21, 0x00, 0x21, 0x00,
                              0x21, 0x00, 0x21, 0x00, 0x22, 0x00, 0x3C, 0x00, 0x00, 0x00};
const gemui::Bitmap kDigiDBitmap{10, 10, kDigiD};
constexpr gemui::Color kDigiMarkColor = gemui::rgb(0xC8, 0x5A, 0x00);
void digiMark(gemui::Painter& p, int x, int y, gemui::Color ground) {
    if (gemui::falconLook()) {
        p.fill({x, y, kCurveMarkW, kCurveMarkW}, kDigiMarkColor);
        p.bitmap(kDigiDBitmap, x, y, gemui::colors::kWhite);
        return;
    }
    const gemui::Color ink = light(ground) ? gemui::colors::kBlack : gemui::colors::kWhite;
    p.fill({x, y, kCurveMarkW, kCurveMarkW}, ink);
    p.bitmap(kDigiDBitmap, x, y, ground == ink ? gemui::colors::kBlack : ground);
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

void SessionGrid::setHorizontal(bool on) {
    if (on == horiz_) return;
    horiz_ = on;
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
// M or S of a column: the Mixer's size (11 px, 22 px wide at least), 2 px apart, the pair in the middle of
// its cell.
Rect SessionGrid::msRect(int col, bool solo) const noexcept {
    static const std::pair<int, int> size = [] {
        gemui::Button b{"M"};
        b.setPx(11);
        b.setPadding(1, 4);
        b.setMinWidth(22);
        return std::pair{int(std::ceil(b.naturalWidth())), int(b.naturalHeight())};
    }();
    const Rect m = cellRect(col, kMuteRow);
    const int bw = std::min((m.w - 2) / 2, size.first), bh = std::min(m.h, size.second);
    const int x = m.x + (m.w - 2 * bw - 2) / 2;
    return {solo ? x + bw + 2 : x, m.y + (m.h - bh) / 2, bw, bh};
}

Rect SessionGrid::cellRect(int col, int row) const noexcept {
    const Rect r = bounds();
    const int cw = cellW(size_), ch = rowH(size_, big_), sw = sceneW(size_);
    if (horiz_) {  // the names a column at the left, the scenes a row at the top, a column a pattern
        if (row == kStopRow) row = view_.rows;
        else if (row == kMuteRow) row = view_.rows + 1;
        else if (row == kLevelRow) row = view_.rows + 2;
        const int x = row < 0 ? r.x : r.x + sw + kGap + row * (cw + kGap);
        const int w = row < 0 ? sw : cw;
        if (col < 0) return {x, r.y, w, ch};
        return {x, r.y + ch + kSceneSep + col * (ch + kGap), w, ch};
    }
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
    if (horiz_) {  // the groove under the row of the scenes, « Scenes » in its corner at the left
        const Rect top = cellRect(-1, -1), end = cellRect(-1, kLevelRow);
        const int gy = top.bottom(), ly = gy + kSceneSep / 2 - 1;
        p.fill({top.x, ly, end.right() - top.x, 2}, colors::kBlack);
        if (gemui::falconLook()) {
            p.fill({top.x, ly - 1, end.right() - top.x, 1}, colors::kWhite);
            p.fill({top.x, ly + 2, end.right() - top.x, 1}, colors::kShadow);
        }
        p.fill(top, colors::kBlack);
        p.text(fit(scenesTitle, top.w - 4), top.x + 3, top.y + (top.h - glyphH) / 2 - 1, px, colors::kWhite, 0);
    } else {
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
        if (view_.scenePast[size_t(r)]) {  // past the empty row: grey as the cells there, no frame
            p.fill(s, colors::kShadow);
            for (int c = 0; c < view_.cols; ++c) p.fill(cellRect(c, r), colors::kShadow);
            continue;
        }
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
            const bool digi = view_.digi[size_t(r)][size_t(c)];
            const int markW = (mark ? kCurveMarkW + 2 : 0) + (digi ? kCurveMarkW + 2 : 0);
            const std::string_view note = view_.noteAt(r, c), name = view_.nameAt(r, c);
            constexpr int kEar = 6;
            if (!note.empty()) {
                const gemui::Color ink = light(back) ? colors::kBlack : colors::kWhite;
                for (int i = 0; i < kEar; ++i) p.fill({q.right() - 1 - (kEar - i), q.y + 1 + i, kEar - i, 1}, ink);
            }
            // Large and Extra large: the clip's name written in it (Indus, 23/12/2026 04:35, « 1+2 »), its
            // note's start otherwise; cut before the marks, which keep their room.
            if (const std::string_view label = name.empty() ? note : name; size_ >= 2 && !label.empty()) {
                const gemui::Color tx = light(under) ? colors::kBlack : colors::kWhite;
                p.text(fit(label, q.w - kLaunchW - (note.empty() ? 0 : kEar) - 4 - markW), q.x + kLaunchW,
                       q.y + (q.h - glyphH) / 2, px, tx, 0);
            }
            // The « A » of its curves, left of the note's corner: over the part played or the rest.
            if (mark) {
                const int mx = q.right() - 2 - (note.empty() ? 0 : kEar) - kCurveMarkW;
                const gemui::Color ground = on && filled >= mx + kCurveMarkW - q.x ? (tinted ? ct : colors::kFace)
                                            : on                               ? rest
                                                                               : back;
                curveMark(p, mx, q.y + (q.h - kCurveMarkW) / 2, ground, mark == 1);
            }
            // The D of the Digidrum track merged into the column, left of the « A » and of the note's corner.
            if (digi) {
                const int dx = q.right() - 2 - (note.empty() ? 0 : kEar) - (mark ? kCurveMarkW + 2 : 0) - kCurveMarkW;
                const gemui::Color ground = on && filled >= dx + kCurveMarkW - q.x ? (tinted ? ct : colors::kFace)
                                            : on                               ? rest
                                                                               : back;
                digiMark(p, dx, q.y + (q.h - kCurveMarkW) / 2, ground);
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
    // The scene selected, framed as a cell selected: 3 px black, a white line inside; its clips
    // waiting are framed as cells waiting above.
    if (view_.selScene >= 0 && view_.selScene < view_.rows) {
        const Rect sc = cellRect(-1, view_.selScene);
        p.frame({sc.x - 3, sc.y - 3, sc.w + 6, sc.h + 6}, 3, colors::kBlack);
        p.frame(sc, 1, colors::kWhite);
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
        // the same size, font and relief, reverse video or pushed in while on; side by side 2 px apart, as the Mixer's,
        // in the middle of the cell (Indus, 23/12/2026 09:17).
        msLook_.setPx(11);  // fixed, as the Mixer's, whatever the Font menu (Indus, 21/11/2026 04:03)
        msLook_.setPadding(1, 4);
        msLook_.setMinWidth(22);
        for (int i = 0; i < 2; ++i) {
            msLook_.setText(i == 0 ? "M" : "S");
            msLook_.setOn(i == 0 ? view_.mute[size_t(c)] : view_.solo[size_t(c)]);
            msLook_.setBounds(msRect(c, i == 1));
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

// The cells a grid controller covers: a frame 4 px thick (Indus, 11/12/2026 11:12, mock-up B; 2 px
// before) around them, over the 2 px between the cells, red in the Color look, dotted black in Mono (4 px dashes).
void SessionGrid::paintController(gemui::Painter& p) const {
    // The other controllers': blue in the Color look, 2 px, dotted in Mono, under the first's.
    for (const auto& [c0, r0, cs, rs] : view_.extraFrames) {
        if (cs <= 0 || rs <= 0) continue;
        const Rect a = cellRect(c0, r0), b = cellRect(c0 + cs - 1, r0 + rs - 1);
        const Rect f{a.x - 2, a.y - 2, b.right() - a.x + 4, b.bottom() - a.y + 4};
        if (gemui::falconLook()) {
            p.frame(f, 2, gemui::rgb(0x30, 0x70, 0xE0));
            continue;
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
    if (view_.ctrlCols <= 0 || view_.ctrlRows <= 0) return;
    const Rect a = cellRect(view_.ctrlScenes ? -1 : view_.ctrlCol, view_.ctrlRow);
    const Rect b = cellRect(view_.ctrlCol + view_.ctrlCols - 1, view_.ctrlRow + view_.ctrlRows - 1);
    // With the scenes on its last column, the frame covers them too (the scenes are the grid's first column; its
    // first row when horizontal).
    paintFrame(p, Rect{a.x, a.y, b.right() - a.x, b.bottom() - a.y});
}

void SessionGrid::paintFrame(gemui::Painter& p, const Rect& in) {
    constexpr int kT = 4;  // thickness and dash
    const Rect f{in.x - kT, in.y - kT, in.w + 2 * kT, in.h + 2 * kT};
    if (gemui::falconLook()) {
        p.frame(f, kT, colors::kLed);
        return;
    }
    for (int x = f.x; x < f.right(); x += 2 * kT) {
        p.fill({x, f.y, std::min(kT, f.right() - x), kT}, colors::kBlack);
        p.fill({x, f.bottom() - kT, std::min(kT, f.right() - x), kT}, colors::kBlack);
    }
    for (int y = f.y; y < f.bottom(); y += 2 * kT) {
        p.fill({f.x, y, kT, std::min(kT, f.bottom() - y)}, colors::kBlack);
        p.fill({f.right() - kT, y, kT, std::min(kT, f.bottom() - y)}, colors::kBlack);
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
    if (r == kMuteRow) {  // on M or on S only
        for (const bool solo : {false, true})
            if (msRect(c, solo).contains(e.pos) && onMuteSolo) onMuteSolo(c, solo);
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

// The name and the note of the cell under p, otherwise the grid's tooltip.
std::string SessionGrid::tipAt(gemui::Point p) const {
    int c = 0, r = 0;
    if (hit(p, c, r) && c >= 0 && r >= 0 && r < view_.rows) {
        const std::string_view name = view_.nameAt(r, c), note = view_.noteAt(r, c);
        if (!name.empty() && !note.empty()) return std::string(name) + "\n" + std::string(note);
        if (!name.empty() || !note.empty()) return std::string(name.empty() ? note : name);
    }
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
    if (shut_ || (gridPort_.empty() && extras_.empty())) return;
    shut_ = true;
    const auto shut = [this] {
        if (gridPort_.empty()) return;
        releaseKeys();  // the keyboard's notes still held (review of 11/12/2026)
        for (const auto& msg : gridAllOff()) m_.host_.sendGrid(msg);
        stopController();
    };
    for (size_t i = 0; i < extras_.size(); ++i) withCtl(i, shut);  // every controller
    shut();
}

// Creates the controls, their ids for MIDI learn and the tests, and the scene buttons.
void SessionWindow::build() {
    setTitle("SESSION");
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
             {&arr_, "sessionArr"}, {&stopAll_, "sessionStop"}, {&song_, "sessionSong"}, {&bankL_, "sessionBankL"}, {&bankR_, "sessionBankR"},
             {&trkL_, "sessionTrkL"}, {&trkR_, "sessionTrkR"}, {&ctrl_, "sessionCtrl"}, {&quant_, "sessionQuant"},
             {&legato_, "sessionLegato"}, {&pc_, "sessionPc"}, {&rec_, "sessionRec"}, {&snaps_, "sessionSnapshots"},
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
    // The Song column's own bar in Horizontal (Indus, 23/12/2026 03:01-03:06, « A mais avec un ascenseur »,
    // « contre le trait vertical de song »; the earlier row replaced): narrow, in place of the column's rule.
    songBar_.setId("sessionSongBar");
    songBar_.setClosed(true);
    songBar_.setVisible(false);
    songBar_.setTip("Scroll the Song's entries: an arrow by one entry, a click beside the thumb by the entries shown");
    songBar_.onChange = [this](double v) {  // the maximum at the top of a vertical bar: the first entries there
        songList_.first = int(std::lround(songBar_.max() - v));
        songList_.repaint();
    };
    sizeBtn_.setPopup(true);
    fontBtn_.setPopup(true);
    fontBtn_.setId("sessionFont");
    layoutBtn_.setPopup(true);
    layoutBtn_.setId("sessionLayout");
    layoutBtn_.setTip("Layout of the grid: Vertical, a column a track and a row a pattern; Horizontal, a row a track "
                      "and a column a pattern");
    grid_.setHorizontal(m_.host_.preference("sessionLayout", "v") == "h");
    fontBtn_.setTip("Font of the cells: Small (8x8), or Normal (8x16) as the Tracker's (rows at least 20 px high)");
    grid_.setBigFont(m_.host_.preference("sessionFont", "8x8") == "16x8");
    sizeBtn_.setTip("Size of the cells, whatever the window's: a wider window shows more tracks");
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
    buildTransport();  // Rec among the transport's buttons
    rec_.setTip("Rec: the clips launched and stopped written into the Song at their step, while it plays (right click: "
                "add at the end of the Song or replace it)");
    snaps_.setPopup(true);
    snaps_.setTip("Snapshots: the clips of every track kept under a name, launched again, or written into the Song in "
                  "order");
    // The help, in the 8×8 font on two lines.
    hint_.setColor(colors::kHint);
    hint_.setText("A click launches a cell or a scene (Alt: its curves the other way); double click: Piano Roll (Alt: "
                  "Tracker); drag: copy.");
    hint2_.setColor(colors::kHint);
    hint2_.setText("Right click on a cell: note, copy, curves; on a scene: launch, copy, duplicate, name, colour, follow action.");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&arr_, &stopAll_, &song_, &bankLab_, &bankL_, &banks_[0],
                                                                   &banks_[1], &banks_[2], &banks_[3], &bankR_,
                                                                   &trkL_, &trkLab_, &trkR_, &ctrl_, &quant_,
                                                                   &legato_, &pc_, &rec_, &snaps_, &sizeBtn_, &quantLab_, &sizeLab_, &fontLab_, &fontBtn_, &layoutLab_, &layoutBtn_, &grid_, &songList_, &songBar_, &hint_,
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
    grid_.onSelect = [this](int c, int r) { select(colTrack(first_ + c), firstPattern() + r); };
    grid_.onMuteSolo = [this](int c, bool solo) { muteSolo(c, solo); };
    grid_.onLevelMenu = [this](int c, gemui::Point at) {  // the menu of the Mixer's fader
        if (const int t = colTrack(first_ + c); t >= 0 && t < tracks()) m_.mix_.faderMenu(t, at);
    };
    grid_.onLevel = [this](int c, int v, bool start) {  // the Mixer's fader of the track
        const int t = colTrack(first_ + c);
        if (t < 0 || t >= tracks()) return;
        m_.mix_.setFader(t, v < 0 ? m_.mix_.faderDefault(t) : v, start);
        updateView();
    };
    grid_.onOpen = [this](int c, int r, gemui::Modifiers mods) {
        openCell(colTrack(first_ + c), firstPattern() + r, mods.alt);
    };
    grid_.onCellMenu = [this](int c, int r, gemui::Point at) {
        if (const int pat = patternAt(r); pat >= 0) cellMenu(colTrack(first_ + c), pat, at);
    };
    grid_.onDrop = [this](int fc, int fr, int tc, int tr) {
        const int base = firstPattern();
        copyCell(colTrack(first_ + fc), base + fr, colTrack(first_ + tc), base + tr);
        select(colTrack(first_ + tc), base + tr);
    };
    for (int r = 0; r < SessionGrid::kMaxRows; ++r) {
        // A scene clicked is selected too: it and its pattern's clips framed, the cell selected before not.
        scenes_[size_t(r)].onClick = [this, r] {
            const int pat = patternAt(r);
            if (pat < 0 || !m_.extras_.seq.used[size_t(pat)]) return;  // the empty row: its menu only
            selectScene(pat);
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
        if (const int pat = patternAt(r); pat >= 0) m_.arrange().dropClip(colTrack(first_ + c), pat, at);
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
    layoutBtn_.onClick = [this] { layoutMenu(); };
    // The bars: the vertical one the banks, its top the first; the horizontal one the first track shown.
    // Horizontal: the horizontal bar the patterns, from its left, the vertical one the tracks, from its top.
    vbar_.onChange = [this](double v) {  // its maximum is the first pattern of the last page shown (A-9)
        const int top = int(std::lround(vbar_.max()));
        if (grid_.horizontal()) setFirstTrack(top - int(std::lround(v)));
        else patternColumn(top - int(std::lround(v)));  // a row at a time too (Indus, 08:37)
    };
    hbar_.onChange = [this](double v) {
        if (grid_.horizontal()) patternColumn(int(std::lround(v)));
        else setFirstTrack(int(std::lround(v)));
    };
    trkL_.onClick = [this] { setFirstTrack(first_ - cols_); };
    trkR_.onClick = [this] { setFirstTrack(first_ + cols_); };
    ctrl_.onClick = [this] { controllerMenu(); };
    // The song's tempo and ticks per line, as the Sequencer's sliders set them.
    // (In Ticks timing: the speed and the frames played that give the tempo.)
    m_.bindSlider(bpm_, [this](double v) { m_.seq_.setTempo(v); });
    bpm_.arrowTo = [this](double v, int dir) { return m_.seq_.tempoArrow(v, dir); };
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
    pc_.onChange = [this](bool on) { editSession([on](auto& ss) { ss.program = on; }); };
    curves_.onChange = [this](bool on) { editSession([on](auto& ss) { ss.curves = on; }); };
    toolbarChk_.onChange = [this](bool on) {
        m_.host_.setPreference("sessionToolbar", on ? "1" : "0");
        refresh();
    };
    rec_.onClick = [this] {
        setCapture(!capture_);
        refreshTransport();
    };
    rec_.onContext = [this](gemui::Point) { recMenu(); };
    snaps_.onClick = [this] { snapshotsMenu(); };
}

int SessionWindow::tracks() const noexcept { return std::clamp(m_.voices(), 1, ymseq::kTracks); }

// Merge Digi: the Tracker's table of the merged tracks (TrackerWindow::merge), the same option.
int SessionWindow::columns() const {
    const int n = tracks();
    const TrackerWindow& tw = m_.tracker();
    if (!tw.mergeDigi()) return n;
    int k = 0;
    for (int t = 0; t < n; ++t)
        if (tw.mergeHost(t) < 0) ++k;
    return k;
}

int SessionWindow::colTrack(int i) const {
    const int n = tracks();
    if (i < 0) return -1;
    const TrackerWindow& tw = m_.tracker();
    if (!tw.mergeDigi()) return i < n ? i : -1;
    for (int t = 0; t < n; ++t)
        if (tw.mergeHost(t) < 0 && i-- == 0) return t;
    return -1;
}

int SessionWindow::colOf(int t) const {
    const TrackerWindow& tw = m_.tracker();
    if (!tw.mergeDigi()) return t;
    if (const int h = tw.mergeHost(t); h >= 0) t = h;
    int k = 0;
    for (int u = 0; u < t && u < tracks(); ++u)
        if (tw.mergeHost(u) < 0) ++k;
    return k;
}

int SessionWindow::digiWith(int t) const { return t >= 0 && t < tracks() ? m_.tracker().digiOf(t) : -1; }

// The voice's cell, or the Digidrum track's where the voice has no notes; the one that plays first otherwise (playing,
// stopping, waiting, a clip).
SessionGrid::Cell SessionWindow::viewCell(int t, int pat, bool* digi) const {
    using C = SessionGrid::Cell;
    const C k = cellOf(t, pat);
    const int d = digiWith(t);
    const C kd = d >= 0 ? cellOf(d, pat) : C::None;
    const bool has = kd != C::None && kd != C::Empty;
    if (digi) *digi = has;
    if (!has) return k;
    if (k == C::Empty || k == C::None) return kd;
    const auto rank = [](C x) { return x == C::Playing ? 4 : x == C::Stopping ? 3 : x == C::Queued ? 2 : 1; };
    return rank(kd) > rank(k) ? kd : k;
}

void SessionWindow::setMergeDigi(bool on) {
    m_.tracker().setMergeDigi(on);
    first_ = 0;
    refresh();
}

// The pattern of row r of the grid: from the first of the bank chosen, in order; -1 past the last.
int SessionWindow::patternAt(int r) const noexcept {
    const int p = firstPattern() + r;
    return r >= 0 && p < patternEnd() ? p : -1;
}

// The patterns the Session shows (Indus, 20/12/2026 16:59, « une seule ligne de vide en dessous de celles avec
// des patterns »): up to the last one used, then one empty row for a new clip; A1 alone in an empty project.
int SessionWindow::patternEnd() const noexcept {
    const auto& used = m_.extras_.seq.used;
    for (int p = ymseq::kPatterns - 1; p >= 0; --p)
        if (used[size_t(p)]) return std::min(p + 2, ymseq::kPatterns);
    return 1;
}

int SessionWindow::firstPattern() const noexcept { return rowFirst_ >= 0 ? rowFirst_ : bank_ * ymseq::kBankSize; }

void SessionWindow::setBank(int b) {
    bank_ = std::clamp(b, 0, (patternEnd() - 1) / ymseq::kBankSize);  // no bank past the empty row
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
    const int top = std::max(0, patternEnd() - std::max(1, rows_));  // to the empty row
    // The rows shown changed: a first row past the last position goes back to it (a first row inside the range is one
    // the controller's frame scrolled to).
    if (rowFirst_ > top) rowFirst_ = top;
    const int maxFirst = std::max(0, columns() - cols_);
    // Horizontal: the patterns on the horizontal bar from its left, the tracks on the vertical one.
    gemui::ScrollBar& pb = grid_.horizontal() ? hbar_ : vbar_;
    gemui::ScrollBar& tb = grid_.horizontal() ? vbar_ : hbar_;
    pb.setRange(0, top, 1);
    pb.setPage(std::max(1, rows_), ymseq::kBankSize);
    pb.setValue(std::clamp(grid_.horizontal() ? firstPattern() : top - firstPattern(), 0, top));
    pb.setEnabled(top > 0);
    tb.setRange(0, maxFirst, 1);
    tb.setPage(std::max(1, cols_), 1);
    tb.setValue(std::clamp(grid_.horizontal() ? maxFirst - first_ : first_, 0, maxFirst));
    tb.setEnabled(maxFirst > 0);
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

// The bar of the patterns (Indus, 21/12/2026 08:35-08:37, « l'ascenseur devrait fonctionner par colonne et non
// par page », « aussi valable pour le layout vertical… une ligne à la fois »): a column at a time when horizontal, a row
// at a time when vertical, from any pattern up to the last position (a bank each before).
void SessionWindow::patternColumn(int first) {
    const int top = std::max(0, patternEnd() - std::max(1, rows_));
    first = std::clamp(first, 0, top);
    if (first == firstPattern()) return;
    bank_ = std::clamp(first / ymseq::kBankSize, 0, kBanks - 1);
    rowFirst_ = first % ymseq::kBankSize ? first : -1;
    refresh();
}

// The grid vertical or horizontal (Indus, 20/12/2026 17:16), kept as the preference "sessionLayout".
void SessionWindow::layoutMenu() {
    std::vector<gemui::MenuItem> items;
    for (const bool h : {false, true}) {
        gemui::MenuItem it;
        it.label = h ? "Horizontal" : "Vertical";
        it.pick = [this, h] {
            grid_.setHorizontal(h);
            m_.host_.setPreference("sessionLayout", h ? "h" : "v");
            cols_ = rows_ = -1;  // counted again for the new layout
            refresh();
        };
        items.push_back(std::move(it));
    }
    // Merge Digi: the Tracker's option, the Digidrum track shown in its YM voice's column.
    items.push_back(gemui::MenuItem::separatorItem());
    gemui::MenuItem merge;
    merge.label = "Merge Digi";
    merge.tip = "The Digidrum track in the column of the YM voice that plays it, a D on the cells with its hits, as in "
                "the Tracker";
    merge.marked = m_.extras_.seq.trackerMergeDigi;
    if (ymengine::studioMode(plugin::voiceMode(m_.values_))) {
        merge.disabled = true;
        merge.why = "Authentic 3ch and Multi-PSG only: the Digidrum track is a track of its own";
    } else merge.pick = [this] { setMergeDigi(!m_.extras_.seq.trackerMergeDigi); };
    items.push_back(std::move(merge));
    m_.trackPopup(layoutBtn_, std::move(items), grid_.horizontal() ? 1 : 0);
}

void SessionWindow::setFirstTrack(int t) {
    first_ = std::clamp(t, 0, std::max(0, columns() - cols_));
    refresh();
}

// The frame moves inside the cells shown only when it is drawn and its pads are clips without a scenes column of the
// controller (that column is the window's first, left of the cells).
bool SessionWindow::frameMovable() const {
    return frameShown() && !gridPatterns_ && !gridDrums_ && gridCellCols() == layout_.cols && !trackerGrid() &&
           !seqGrid();
}

int SessionWindow::frameCol() const {
    if (!frameMovable()) return 0;
    return std::clamp(frameCol_, 0, std::max(0, cols_ - frameW()));  // the two grids joined inside
}

int SessionWindow::frameRow() const {
    if (!frameMovable()) return 0;
    return std::clamp(frameRow_, 0, std::max(0, rows_ - std::max(1, layout_.rows - gridCellTop())));
}

// Indus, 11/12/2026 10:23: « s'il y a de la place dans la grille, c'est le cadre qui doit changer de position
// sur la grille et non la grille sous le cadre ». The frame's first cell goes to track t and pattern p; the grid
// scrolls only as far as needed to show the whole frame (by tracks, and by banks for the rows, as before).
void SessionWindow::placeFrame(int t, int p) {
    // Two grids joined: the frame of both, from the first's column.
    t -= joinShift_;
    const int w = frameW(), h = std::max(1, layout_.rows - gridCellTop());
    // t a column position: the tracks less the merged Digidrum ones.
    t = std::clamp(t, 0, std::max(0, columns() - w));
    p = std::clamp(p, 0, std::max(0, patternEnd() - h));  // its bottom row on the empty one at the most
    if (!frameMovable()) {
        first_ = std::clamp(t, 0, std::max(0, columns() - cols_));
        setBank(p / ymseq::kBankSize);  // refreshes
        return;
    }
    if (t < first_ || w > cols_) first_ = std::clamp(t, 0, std::max(0, columns() - cols_));
    else if (t + w > first_ + cols_) first_ = std::clamp(t + w - cols_, 0, std::max(0, columns() - cols_));
    frameCol_ = std::max(0, t - first_);
    // The rows scroll as far as needed, by rows: a half step of the frame need not start a bank.
    const int top = firstPattern();
    const auto topRow = [this](int r) {
        r = std::clamp(r, 0, std::max(0, patternEnd() - std::max(1, rows_)));
        bank_ = std::clamp(r / ymseq::kBankSize, 0, kBanks - 1);
        rowFirst_ = r % ymseq::kBankSize ? r : -1;
    };
    if (p < top || h > rows_) topRow(p);
    else if (p + h > top + rows_) topRow(p + h - rows_);
    frameRow_ = std::max(0, p - firstPattern());
    refresh();
}

void SessionWindow::moveFrame(int dt, int dp) { placeFrame(ctrlTrack0() + dt, ctrlPattern0() + dp); }

void SessionWindow::stepFrame(int dx, int dy) {
    if (drumSteps() && dy == 0) {  // the drum pad's steps, 32 at a time
        if (frameCanMove(dx, 0)) drumStep0_ += dx < 0 ? -32 : 32;
        lightGrid();
        return;
    }
    if (seqGrid()) {  // the steps, the notes or the entries shown
        seqMove(dx, dy);
        return;
    }
    if (!frameMovable()) {
        moveFrame(dx, dy * ymseq::kBankSize);
        return;
    }
    const int w = std::max(1, gridCellCols() / 2), h = std::max(1, (layout_.rows - gridCellTop()) / 2);
    moveFrame(dx * w, dy * h);
}

void SessionWindow::stepCtrl(int dx, int dy) {
    if (rotated_) std::swap(dx, dy);  // the pads turned a quarter: their up and down go along the tracks
    stepFrame(dx, dy);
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
    // Merge Digi: the Digidrum track merged into the column launched or stopped with its voice, as the
    // Tracker's Session column does (T-1.5).
    if (const int d = track >= 0 ? digiWith(track) : -1; d >= 0)
        m_.host_.seqCommand(Host::SeqCommand::Session, d, pattern, flip && pattern >= 0 ? 1 : 0);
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
    launchCell(colTrack(first_ + col), pattern, flip);
}

// A cell: its pattern on its track; an empty cell, or pattern -1 (the ■ of the track), stops the track.
void SessionWindow::launchCell(int track, int pattern, bool flip) {
    if (track < 0 || track >= tracks()) return;
    const SessionGrid::Cell k = pattern >= 0 && pattern < ymseq::kPatterns ? viewCell(track, pattern)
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
    if (t < 0 || t >= tracks() || pat < 0 || pat >= ymseq::kPatterns) return C::None;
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
    selT_ = colTrack(std::clamp(colOf(track), 0, columns() - 1));  // a merged Digidrum track: its column's
    selP_ = std::clamp(pattern, 0, patternEnd() - 1);
    // The cell in view: its bank when outside the rows shown, and its page of tracks.
    if (const int top = firstPattern(); selP_ < top || selP_ >= top + rows_) {
        bank_ = selP_ / ymseq::kBankSize;
        rowFirst_ = -1;
    }
    if (const int sc = colOf(selT_); sc < first_ || sc >= first_ + cols_) first_ = sc / cols_ * cols_;
    refresh();
    // The Piano Roll open edits the clip selected (P1).
    m_.seq_.sessionSelected(selT_, selP_);
}

// A scene launched from elsewhere (the Tracker's grid of the session, T2): as a click on it.
void SessionWindow::launchScene(int pattern) {
    if (pattern >= 0 && pattern < ymseq::kPatterns && m_.extras_.seq.used[size_t(pattern)]) launch(-1, pattern);
}

// A scene launched by a controller (its scene pad or button, a script): selected too, framed as when clicked (Indus,
// 13/12/2026 21:28, « le cadre noir autour d'un bouton scène sélectionné doit aussi être affiché quand il est
// sélectionné par un contrôleur »).
void SessionWindow::ctrlScene(int pattern) {
    if (pattern < 0 || pattern >= ymseq::kPatterns || !m_.extras_.seq.used[size_t(pattern)]) return;
    selectScene(pattern);
    launch(-1, pattern);
}

// The scene of a pattern selected (Indus, 21/11/2026 03:33): it and the clips of the pattern framed, the cell
// selected before let go (the keys then start again from the first cell shown).
void SessionWindow::selectScene(int pattern) {
    selT_ = selP_ = -1;
    keySel_ = false;
    selScene_ = std::clamp(pattern, 0, patternEnd() - 1);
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
    // Merge Digi: the Digidrum track merged into the column goes with it, into the one merged there.
    const int df = digiWith(ft), dt = digiWith(tt);
    const ymseq::LanePtr dlane = df >= 0 && pr.used[size_t(fp)] ? pr.patterns[size_t(fp)].lanes[size_t(df)] : nullptr;
    const int steps = pr.used[size_t(fp)] ? pr.patterns[size_t(fp)].steps : ymseq::kDefaultSteps;
    const bool fresh = !pr.used[size_t(tp)];
    m_.seq_.pushUndoFor(tp);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        s.seq.ensure(tp);
        ymseq::Pattern& d = s.seq.patterns[size_t(tp)];
        if (fresh) d.steps = steps;  // a new pattern takes the length of the clip
        d.lanes[size_t(tt)] = lane;
        if (df >= 0 && dt >= 0 && dt != tt) d.lanes[size_t(dt)] = dlane;
        d.compact();
        // Its « Play the curves » with it, as its note (review of 26/11/2026).
        auto& off = s.seq.session.noCurves;
        if (off.contains(ymseq::Project::SessionState::cellKey(ft, fp))) off.insert(ymseq::Project::SessionState::cellKey(tt, tp));
        else off.erase(ymseq::Project::SessionState::cellKey(tt, tp));
    });
    // Its note with it; a cell without one leaves the note of the cell it is dropped on alone, which no undo
    // step would bring back (A-4).
    if (const std::string note = noteOf(ft, fp); !note.empty()) setNote(tt, tp, note);
    writeName(tt, tp, nameOf(ft, fp));  // its name with its notes, in the same undo step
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

// ------------------------------------------------------------------------------------------- clip names

std::string SessionWindow::nameOf(int t, int p) const {
    const auto& names = m_.extras_.seq.session.names;
    const auto it = names.find(ymseq::Project::SessionState::cellKey(t, p));
    return it == names.end() ? std::string() : it->second;
}

// Trimmed and cut to kClipNameMax characters, never in the middle of one; nothing written when it does not change.
void SessionWindow::writeName(int t, int p, const std::string& text) {
    if (t < 0 || t >= ymseq::kTracks || p < 0 || p >= ymseq::kPatterns) return;
    const std::string name = ymseq::Project::cutChars(trimmed(text), ymseq::Project::kClipNameMax);
    if (name == nameOf(t, p)) return;
    m_.seq_.edit([&](plugin::NonParamState& s) {
        const int key = ymseq::Project::SessionState::cellKey(t, p);
        if (name.empty()) s.seq.session.names.erase(key);
        else s.seq.session.names[key] = name;
    });
    refresh();
}

void SessionWindow::setName(int t, int p, const std::string& text) {
    if (t < 0 || t >= ymseq::kTracks || p < 0 || p >= ymseq::kPatterns) return;
    if (ymseq::Project::cutChars(trimmed(text), ymseq::Project::kClipNameMax) == nameOf(t, p)) return;
    m_.seq_.pushUndoFor(p);
    writeName(t, p, text);
}

// A right click on a cell (Indus, 25/11/2026 04:11): Note... and Clear note, then Copy, Paste and Clear (as
// Ctrl+C, Ctrl+V and Delete), the Piano Roll and the Tracker (as a double click); then its curves.
void SessionWindow::cellMenu(int t, int p, gemui::Point at) {
    if (t < 0 || t >= tracks() || p < 0 || p >= ymseq::kPatterns) return;
    select(t, p);
    gemui::MenuList::open(m_.desk_, m_.extras_.seq.used[size_t(p)] ? cellItems(t, p) : emptyCellItems(t, p), -1,
                          {double(at.x), double(at.y), 1.0, 1.0}, false);
}

std::vector<gemui::MenuItem> SessionWindow::cellItems(int t, int p) {
    const ymseq::Project& pr = m_.extras_.seq;
    const int dg = digiWith(t);  // Merge Digi: its Digidrum track's hits count as its notes
    const bool notes = pr.used[size_t(p)] && (pr.patterns[size_t(p)].lanes[size_t(t)] ||
                                              (dg >= 0 && pr.patterns[size_t(p)].lanes[size_t(dg)]));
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
    // Its name (Indus, 23/12/2026 04:18-04:35): written in the cell from Large, in its tooltip and on its block
    // in the Sequencer.
    e = {};
    e.label = "Name...";
    e.tip = "The name of this clip, written in the cell from the Large size, in its tooltip and on its block in the "
            "Sequencer";
    e.disabled = !notes;
    e.why = "This cell plays nothing: no clip to name";
    e.pick = [this, t, p] {
        gemui::Alert::Spec spec;
        spec.lines = {{"Name of this clip (blank = none):"}};
        spec.promptButtons();
        spec.inputText = nameOf(t, p);
        spec.inputChars = ymseq::Project::kClipNameMax;
        gemui::Alert::open(m_.desk_, std::move(spec), [this, t, p](int button, const std::string& text) {
            if (button == gemui::Alert::kPromptOk) setName(t, p, text);
        });
    };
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
    // The scene selected: its menu's actions in a pop-up.
    const auto scene = [this] {
        gemui::MenuItem m;
        m.label = "Scene";
        if (selScene_ < 0) {
            m.disabled = true;
            m.why = "Select a scene first";
            return m;
        }
        m.sub = sceneItems(selScene_);
        return m;
    };
    toolbar_.setGroups({
        {Tool{&ic::kTbNewPattern.bitmap(), "",
              "New pattern: its scene, and an entry after the selected Song entry (at the end without one); made the "
              "current one",
              [this] { return m_.arrange().newPatternTool(); }}},
        {Tool{&ic::kTbMarker.bitmap(), "", "Note of this cell: a folded corner and its tooltip", item("Note...")},
         Tool{&ic::kClipCopy.bitmap(), "", "Copy the cell: Ctrl+C", item("Copy")},
         Tool{&ic::kClipPaste.bitmap(), "", "Paste on the cell: Ctrl+V", item("Paste")},
         Tool{&ic::kTbRemove.bitmap(), "", "Clear the cell: Delete", item("Clear")}},
        {Tool{&ic::kTbPianoRoll.bitmap(), "", "Open the cell in the Piano Roll (double click)", item("Piano Roll")},
         Tool{&ic::kTbTracker.bitmap(), "", "Open the cell in the Tracker (Alt+double click)", item("Tracker")}},
        {Tool{nullptr, "Scene", "The scene selected: launch, stop, copy, paste, clear, duplicate, open, add to the "
                                "Song, name, colour, follow actions", scene}},
        {Tool{nullptr, "Follow after", "Follow after: the loops of the scene's clips before their follow action",
              follow(0)},
         Tool{nullptr, "Follow action", "Follow action: the clip that follows the scene's clips", follow(1)}},
        {Tool{&ic::kTbCurves.bitmap(), "", "Play the curves: this trigger plays its track's curves", item("Play the curves")},
         Tool{&ic::kTbLaunchCurves.bitmap(), "", "Launch the cell with or without its curves, this time: Alt+click",
              item("Launch without its curves", "Launch with its curves")}},
    });
    // Merge Digi at the right of the bar, out of the Settings (Indus, 24/12/2026 02:49-02:52).
    toolbar_.setCheck({"Merge Digi",
                       "Merge Digi (of the project): the Digidrum track in the column of the YM voice that plays it, a D on "
                       "the cells with its hits, as in the Tracker",
                       [this] { return m_.extras_.seq.trackerMergeDigi; },
                       [this] {
                           return std::string(!ymengine::studioMode(plugin::voiceMode(m_.values_))
                                                  ? ""
                                                  : "Authentic 3ch and Multi-PSG only: the Digidrum track is a track of "
                                                    "its own");
                       },
                       [this](bool on) { setMergeDigi(on); }});
    toolbar_.popup = [this](gemui::Widget& anchor, std::vector<gemui::MenuItem> items) {
        m_.popup(anchor, std::move(items), -1);
    };
}

// The steps of a cell copied (Ctrl+C), with its note.
void SessionWindow::copyToClipboard(int t, int p) {
    const ymseq::Project& pr = m_.extras_.seq;
    const bool used = pr.used[size_t(p)];
    clipboard_ = used ? pr.patterns[size_t(p)].lanes[size_t(t)] : nullptr;
    // Merge Digi: the Digidrum track merged into the column with it.
    clipboardDigi_.reset();
    if (const int d = digiWith(t); d >= 0) clipboardDigi_ = used ? pr.patterns[size_t(p)].lanes[size_t(d)] : nullptr;
    clipboardSteps_ = used ? pr.patterns[size_t(p)].steps : ymseq::kDefaultSteps;
    clipboardNote_ = noteOf(t, p);
    clipboardName_ = nameOf(t, p);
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
        if (const int dd = digiWith(t); dd >= 0 && clipboardDigi_) d.lanes[size_t(dd)] = *clipboardDigi_;
        d.compact();
        auto& off = s.seq.session.noCurves;  // its « Play the curves » with it
        if (clipboardNoCurves_) off.insert(ymseq::Project::SessionState::cellKey(t, p));
        else off.erase(ymseq::Project::SessionState::cellKey(t, p));
    });
    if (!clipboardNote_.empty()) setNote(t, p, clipboardNote_);
    writeName(t, p, clipboardName_);  // its name, in the paste's undo step
}

void SessionWindow::clearCell(int t, int p) {
    const ymseq::Project& pr = m_.extras_.seq;
    const int dg = digiWith(t);  // Merge Digi: the Digidrum track merged into the column too
    if (t < 0 || t >= tracks() || p < 0 || p >= ymseq::kPatterns || !pr.used[size_t(p)] ||
        (!pr.patterns[size_t(p)].lanes[size_t(t)] && (dg < 0 || !pr.patterns[size_t(p)].lanes[size_t(dg)])))
        return;
    m_.seq_.pushUndoFor(p);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        s.seq.patterns[size_t(p)].lanes[size_t(t)] = nullptr;
        if (dg >= 0) s.seq.patterns[size_t(p)].lanes[size_t(dg)] = nullptr;
        s.seq.session.noCurves.erase(ymseq::Project::SessionState::cellKey(t, p));  // an empty cell has no rule
        s.seq.session.names.erase(ymseq::Project::SessionState::cellKey(t, p));  // nor a name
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
    const int t = colTrack(first_ + col);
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
            // The controller's frame, inside the cells shown while there is room.
            // Horizontal: left and right along the patterns, up and down along the tracks.
            int dx = (e.key == Key::Right) - (e.key == Key::Left), dy = (e.key == Key::Down) - (e.key == Key::Up);
            if (grid_.horizontal()) std::swap(dx, dy);
            stepFrame(dx, dy);  // by half the controller's pads
            return true;
        }
        if (!plain) return false;
        const int t = sel ? selT_ : colTrack(first_), p = sel ? selP_ : firstPattern();
        int dt = (e.key == Key::Right) - (e.key == Key::Left), dp = (e.key == Key::Down) - (e.key == Key::Up);
        if (grid_.horizontal()) std::swap(dt, dp);
        if (!sel) select(t, p, true);
        else select(colTrack(std::clamp(colOf(t) + dt, 0, columns() - 1)), p + dp, true);  // by columns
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
            if (page) moveFrame(fwd ? width : -width, 0);  // the frame first, the grid at its edges
            else placeFrame(fwd ? columns() : 0, ctrlPattern0());
            return true;
        }
        if (!plain) return false;
        const int t = sel ? selT_ : colTrack(first_), p = sel ? selP_ : firstPattern();
        if (page) select(t, p + (fwd ? rows_ : -rows_), true);
        else select(colTrack(fwd ? columns() - 1 : 0), p, true);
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
// A right click on a scene (Indus, 22/12/2026 05:04, « un clique droit devrait ouvrir un menu avec des choix
// comme c'est la cas pour les clips »).
void SessionWindow::sceneMenu(int row) {
    const int pat = patternAt(row);
    if (pat < 0) return;
    m_.trackPopup(scenes_[size_t(row)], sceneItems(pat), -1);
}

std::vector<gemui::MenuItem> SessionWindow::sceneItems(int pat) {
    std::vector<gemui::MenuItem> items;
    if (pat < 0 || pat >= ymseq::kPatterns) return items;
    const ymseq::Project& pr = m_.extras_.seq;
    gemui::MenuItem e;
    const auto add = [&items](gemui::MenuItem& m) {
        items.push_back(std::move(m));
        m = {};
    };
    if (!pr.used[size_t(pat)]) {  // the empty row: a pattern to create there
        e.label = "New pattern";
        e.tip = "Creates this pattern, empty, and makes it the current one";
        e.pick = [this, pat] { createPattern(pat); };
        add(e);
        e.label = "Paste";
        e.disabled = !sceneCopied();
        e.why = "No scene copied";
        e.pick = [this, pat] { pasteScene(pat); };
        add(e);
        return items;
    }
    bool any = false, plays = false;
    for (int t = 0; t < tracks(); ++t) {
        any = any || pr.patterns[size_t(pat)].lanes[size_t(t)];
        plays = plays || clipOf(t) == pat || nextOf(t) == pat;
    }
    e.label = "Launch";
    e.tip = "Launches the scene: this pattern's clips on every track";
    e.pick = [this, pat] {
        selectScene(pat);
        launchScene(pat);
    };
    add(e);
    e.label = "Stop";
    e.tip = "Stops the tracks that play or wait for this scene's clips";
    e.disabled = !plays;
    e.why = "None of its clips plays";
    e.pick = [this, pat] {
        for (int t = 0; t < tracks(); ++t)
            if (clipOf(t) == pat || nextOf(t) == pat) launch(t, -1);
    };
    add(e);
    items.push_back(gemui::MenuItem::separatorItem());
    e.label = "Copy";
    e.tip = "Copies the scene's clips, its length, its BPM row and its follow actions";
    e.pick = [this, pat] { copyScene(pat); };
    add(e);
    e.label = "Cut";
    e.disabled = !any;
    e.why = "No clip in this scene";
    e.pick = [this, pat] {
        copyScene(pat);
        clearScene(pat);
    };
    add(e);
    e.label = "Paste";
    e.disabled = !sceneCopied();
    e.why = "No scene copied";
    e.pick = [this, pat] { pasteScene(pat); };
    add(e);
    e.label = "Clear";
    e.disabled = !any;
    e.why = "No clip in this scene";
    e.pick = [this, pat] { clearScene(pat); };
    add(e);
    e.label = "Duplicate";
    e.tip = "A copy of the scene into the first pattern not created after it, a new scene below";
    e.disabled = !canDuplicateScene(pat);
    e.why = "Every pattern after it is created";
    e.pick = [this, pat] { duplicateScene(pat); };
    add(e);
    items.push_back(gemui::MenuItem::separatorItem());
    const int t0 = std::clamp(m_.cur_, 0, std::max(0, tracks() - 1));
    e.label = "Piano Roll";
    e.tip = "Opens the pattern in the Piano Roll, on the current track";
    e.pick = [this, t0, pat] { openCell(t0, pat, false); };
    add(e);
    e.label = "Tracker";
    e.tip = "Opens the pattern in the Tracker";
    e.pick = [this, t0, pat] { openCell(t0, pat, true); };
    add(e);
    e.label = "Add to Song";
    e.tip = "An entry of this pattern after the Song entry selected, or at the end";
    e.pick = [this, pat] {
        const ymseq::SongSel sel = m_.extras_.seq.song.normalize(m_.song_.selection());
        m_.arrange().insertPattern(sel.empty() ? m_.extras_.seq.song.size() - 1 : sel.back(), pat);
    };
    add(e);
    items.push_back(gemui::MenuItem::separatorItem());
    m_.seq_.patternLookItems(pat, items);
    items.push_back(gemui::MenuItem::separatorItem());
    for (gemui::MenuItem& m : followItems(pat)) items.push_back(std::move(m));
    return items;
}

// The menu of a cell of the empty row (Indus, 22/12/2026 05:06, « il faut aussi qu'il y ait un menu
// spécifiques pour les cases de la ligne vide du dessous »).
std::vector<gemui::MenuItem> SessionWindow::emptyCellItems(int t, int p) {
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem e;
    const auto add = [&items](gemui::MenuItem& m) {
        items.push_back(std::move(m));
        m = {};
    };
    const auto create = [this, t, p](bool tracker) {
        createPattern(p);
        openCell(t, p, tracker);
    };
    e.label = "New clip in Piano Roll";
    e.tip = "Creates the pattern and opens this track's clip in the Piano Roll";
    e.pick = [create] { create(false); };
    add(e);
    e.label = "New clip in Tracker";
    e.tip = "Creates the pattern and opens this track's clip in the Tracker";
    e.pick = [create] { create(true); };
    add(e);
    items.push_back(gemui::MenuItem::separatorItem());
    e.label = "Paste";
    e.key = "^V";
    e.disabled = !clipboard_;
    e.why = "Nothing copied";
    e.pick = [this, t, p] { pasteClipboard(t, p); };
    add(e);
    // Note... as on the other cells.
    for (gemui::MenuItem& m : cellItems(t, p))
        if (m.label == "Note...") {
            items.push_back(std::move(m));
            break;
        }
    items.push_back(gemui::MenuItem::separatorItem());
    e.label = "New pattern";
    e.tip = "Creates this pattern, empty, and makes it the current one";
    e.pick = [this, p] { createPattern(p); };
    add(e);
    return items;
}

void SessionWindow::copyScene(int pat) {
    if (pat < 0 || pat >= ymseq::kPatterns) return;
    SceneClip clip;
    clip.pattern = m_.extras_.seq.patterns[size_t(pat)];
    clip.pattern.name.clear();
    clip.pattern.color = 0;
    clip.tracks = tracks();
    for (int t = clip.tracks; t < ymseq::kTracks; ++t) clip.pattern.lanes[size_t(t)] = nullptr;  // the tracks of the mode
    sceneCellsTo(pat, -1, clip.tracks, &clip);
    sceneClip_ = std::move(clip);
}

// Its cells' « Play the curves » off and notes, as a cell's copy (review of 22/12/2026):
// read from scene `from` (into `into` when given), or written to scene `to` from `into`.
void SessionWindow::sceneCellsTo(int from, int to, int n, SceneClip* into) {
    using Key = ymseq::Project::SessionState;
    if (to < 0) {  // read
        if (!into) return;
        for (int t = 0; t < n; ++t) {
            into->noCurves.set(size_t(t), m_.extras_.seq.session.noCurves.contains(Key::cellKey(t, from)));
            if (std::string note = noteOf(t, from); !note.empty()) into->notes[t] = std::move(note);
            if (std::string name = nameOf(t, from); !name.empty()) into->names[t] = std::move(name);
        }
        return;
    }
    if (!into) return;
    m_.seq_.edit([&](plugin::NonParamState& s) {
        auto& off = s.seq.session.noCurves;
        for (int t = 0; t < n; ++t) {
            if (into->noCurves.test(size_t(t))) off.insert(Key::cellKey(t, to));
            else off.erase(Key::cellKey(t, to));
        }
    });
    // A cell without a note leaves the note there alone (A-4).
    for (const auto& [t, note] : into->notes) setNote(t, to, note);
    for (int t = 0; t < n; ++t) {  // the names as the cells' steps: the scene's, none where it had none
        const auto it = into->names.find(t);
        writeName(t, to, it == into->names.end() ? std::string() : it->second);
    }
}

// The scene copied written over this pattern's clips (its name and colour kept), on the tracks of the mode it was
// copied in only (the others' clips stay): one undo step.
bool SessionWindow::pasteScene(int pat) {
    if (!sceneClip_ || pat < 0 || pat >= ymseq::kPatterns) return false;
    m_.seq_.pushUndoFor(pat);
    SceneClip& clip = *sceneClip_;
    const ymseq::Pattern& c = clip.pattern;
    const int n = std::min(clip.tracks, ymseq::kTracks);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        s.seq.ensure(pat);
        ymseq::Pattern& d = s.seq.patterns[size_t(pat)];
        d.steps = c.steps;
        for (int t = 0; t < n; ++t) d.lanes[size_t(t)] = c.lanes[size_t(t)];
        d.bpm = c.bpm;
        d.followAfter = c.followAfter;
        d.followAction = c.followAction;
        d.compact();
    });
    sceneCellsTo(-1, pat, n, &clip);
    return true;
}

void SessionWindow::clearScene(int pat) {
    const ymseq::Project& pr = m_.extras_.seq;
    if (pat < 0 || pat >= ymseq::kPatterns || !pr.used[size_t(pat)]) return;
    m_.seq_.pushUndoFor(pat);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        ymseq::Pattern& d = s.seq.patterns[size_t(pat)];
        for (int t = 0; t < ymseq::kTracks; ++t) {
            d.lanes[size_t(t)] = nullptr;
            s.seq.session.noCurves.erase(ymseq::Project::SessionState::cellKey(t, pat));
        }
    });
}

bool SessionWindow::canDuplicateScene(int pat) const {
    const ymseq::Project& pr = m_.extras_.seq;
    for (int k = pat + 1; k < ymseq::kPatterns; ++k)
        if (!pr.used[size_t(k)]) return true;
    return false;
}

int SessionWindow::duplicateScene(int pat) {
    const ymseq::Project& pr = m_.extras_.seq;
    if (pat < 0 || pat >= ymseq::kPatterns || !pr.used[size_t(pat)]) return -1;
    int q = -1;
    for (int k = pat + 1; k < ymseq::kPatterns && q < 0; ++k)
        if (!pr.used[size_t(k)]) q = k;
    if (q < 0) return -1;
    const ymseq::Pattern c = pr.patterns[size_t(pat)];
    SceneClip cells;
    sceneCellsTo(pat, -1, ymseq::kTracks, &cells);
    m_.seq_.pushUndoFor(q);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        s.seq.ensure(q);
        ymseq::Pattern& d = s.seq.patterns[size_t(q)];
        d = c;
        d.name.clear();  // its label (B3...) rather than a second one of the same name
    });
    sceneCellsTo(-1, q, ymseq::kTracks, &cells);  // its cells' curves rule and notes with it
    selectScene(q);
    return q;
}

void SessionWindow::createPattern(int pat) {
    if (pat < 0 || pat >= ymseq::kPatterns) return;
    if (!m_.extras_.seq.used[size_t(pat)]) {
        m_.seq_.pushUndoFor(pat);
        m_.seq_.edit([pat](plugin::NonParamState& s) { s.seq.ensure(pat); });
    }
    if (!(m_.seq_.playing() && m_.extras_.global.songMode) && pat != m_.extras_.seq.current) m_.seq_.selectPattern(pat);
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
    const bool changed = !haveSeq_ || s.session != seq_.session || s.playing != seq_.playing || s.paused != seq_.paused ||
                         s.pattern != seq_.pattern || s.clip != seq_.clip || s.clipNext != seq_.clipNext;
    const bool clips = haveSeq_ ? s.session != seq_.session || s.clip != seq_.clip : s.session;
    const bool moved = s.clipStep != seq_.clipStep || (!s.session && (s.step != seq_.step || s.stepAbs != seq_.stepAbs));
    // The Song's column follows the entry played.
    if (songList_.visible() && (!haveSeq_ || s.songPos != seq_.songPos || s.playing != seq_.playing ||
                                s.session != seq_.session))
        songList_.repaint();
    seq_ = s;
    haveSeq_ = true;
    refreshSongBar();  // the entry played kept in view
    if (clips) keepSession(s);
    captureStep(s);
    // The Level row follows the Mixer's faders moved elsewhere (the Mixer, the Tracker, the Sequencer window, a
    // controller).
    bool levels = false;
    const SessionGrid::View& gv = grid_.view();  // the view drawn, the tracks of the mode (O-A12)
    const int n = tracks();
    for (int c = 0; c < gv.cols; ++c) {
        const int tr = colTrack(first_ + c);
        const int v = tr >= 0 && tr < n ? std::clamp(m_.mix_.faderValue(tr), 0, 100) : 0;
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
    // Fixed length (Indus, 13/12/2026 00:25, lot 4): a clip recorded from a pad.
    gemui::MenuItem fx;
    fx.label = "Fixed length";
    fx.tip = "A clip recorded from a pad of the controller into an empty pattern: its length, then Rec off at its end";
    fx.subMarks = true;
    for (const int b : kFixedBars) {
        gemui::MenuItem e;
        e.label = b == 0 ? "Off" : b == 1 ? "1 bar" : std::to_string(b) + " bars";
        e.pick = [this, b] { setFixedBars(b); };
        if (b == fixedBars()) fx.subCur = int(fx.sub.size());
        fx.sub.push_back(std::move(e));
    }
    items.push_back(gemui::MenuItem::separatorItem());
    items.push_back(std::move(fx));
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
    first_ = std::clamp(first_, 0, std::max(0, columns() - cols_));
    SessionGrid::View v;
    v.cols = cols_;
    readCurves();  // the curves, once for the whole grid
    v.curvesOn = pr.session.curves;
    // The track of each column shown: the tracks less the merged Digidrum ones, -1 past them.
    std::array<int, SessionGrid::kMaxCols> colT{};
    for (int c = 0; c < cols_ && c < SessionGrid::kMaxCols; ++c) colT[size_t(c)] = colTrack(first_ + c);
    for (int c = 0; c < cols_; ++c) {
        const int t = colT[size_t(c)];
        if (t < 0 || t >= n) continue;
        v.automated[size_t(c)] = automated_.test(size_t(t));
        // A merged column names both tracks, as the Tracker's head (« C + Digi »), while the Digidrum
        // track has a hit in a pattern.
        const int dg = digiWith(t);
        v.names[size_t(c)] = dg >= 0 && m_.tracker().digiUsed(dg) ? m_.trackName(t) + " + " + m_.trackName(dg) : m_.trackName(t);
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
    const auto& names = pr.session.names;
    for (int r = 0; r < rows_; ++r) {
        const int pat = patternAt(r);
        if (pat < 0) {  // past the last pattern: nothing there, the scenes grey
            for (int q = r; q < rows_; ++q) v.scenePast[size_t(q)] = true;
            break;
        }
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
            const int t = colT[size_t(c)];
            if (t < 0) {
                v.cells[size_t(r)][size_t(c)] = SessionGrid::Cell::None;
                continue;
            }
            bool digi = false;
            v.cells[size_t(r)][size_t(c)] = viewCell(t, pat, &digi);
            v.digi[size_t(r)][size_t(c)] = digi;
            if (const auto k = v.cells[size_t(r)][size_t(c)]; k != SessionGrid::Cell::None && k != SessionGrid::Cell::Empty)
                v.curves[size_t(r)][size_t(c)] = uint8_t(curveMark(t, pat));
            // Its note, only when it has one: the rows and the columns are walked in order, so the notes stay sorted
            // by their key (A-12).
            if (t < n && !notes.empty())
                if (const auto it = notes.find(ymseq::Project::SessionState::cellKey(t, pat));
                    it != notes.end() && !it->second.empty())
                    v.notes.emplace_back(SessionGrid::View::noteKey(r, c), it->second);
            // Its name, as its note; a cell emptied elsewhere (its notes taken off in the Tracker or the Piano
            // Roll) shows none, the name kept for an undo.
            if (const auto k = v.cells[size_t(r)][size_t(c)];
                t < n && !names.empty() && k != SessionGrid::Cell::None && k != SessionGrid::Cell::Empty)
                if (const auto it = names.find(ymseq::Project::SessionState::cellKey(t, pat));
                    it != names.end() && !it->second.empty())
                    v.clipNames.emplace_back(SessionGrid::View::noteKey(r, c), it->second);
            // A merged column: the voice's clip, or the Digidrum track's when only it plays this pattern.
            const int pt = t < n && seq_.session && seq_.clip[size_t(t)] != pat && digiWith(t) >= 0 &&
                                   seq_.clip[size_t(digiWith(t))] == pat
                               ? digiWith(t)
                               : t;
            if (pt < n && seq_.session && seq_.playing && seq_.clip[size_t(pt)] == pat && seq_.clipLen[size_t(pt)] > 0)
                v.progress[size_t(r)][size_t(c)] =
                    uint8_t(std::clamp((seq_.clipStep[size_t(pt)] + 1) * 255 / seq_.clipLen[size_t(pt)], 1, 255));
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
    for (int c = 0; c < cols_; ++c) {
        const int t = colT[size_t(c)];
        if (t < 0 || t >= n) break;
        // A merged column: stopped when the voice and its Digidrum track both are.
        const int d = digiWith(t);
        v.stopQueued[size_t(c)] = nextOf(t) == -1 && (d < 0 || nextOf(d) == -1 || clipOf(d) < 0);
        v.stopped[size_t(c)] = !seq_.playing || (clipOf(t) < 0 && (d < 0 || clipOf(d) < 0));
    }
    if (const int top = firstPattern();
        keySel_ && colOf(selT_) >= first_ && colOf(selT_) < first_ + cols_ && selP_ >= top && selP_ < top + rows_) {
        v.selCol = colOf(selT_) - first_;
        v.selRow = selP_ - top;
    }
    // The scene selected framed as a cell selected, until another selection (Indus, 12/12/2026 10:31, « Lors
    // de la sélection d'une scène, il faudrait qu'il y ait le cadre noir comme sur les clips »; only while its clips
    // waited before).
    if (const int top = firstPattern(); selScene_ >= top && selScene_ < top + rows_) v.selScene = selScene_ - top;
    // The cells its pads cover, and those of the pads held; the other controllers'. Always, whatever
    // Show controller (Indus, 13/12/2026 20:57, « Cette option ne devrait pas avoir d'impact sur l'affichage du
    // cadre rouge »).
    for (const auto& c : extras_)
        if (!c->gridPort.empty() && !(c->cdef && !c->cdef->grid)) v.extraFrames.push_back(c->frame);
    if (frameShown()) {
        const int top = gridCellTop(), cols = gridCellCols();
        v.ctrlCol = frameCol();
        v.ctrlRow = frameRow();
        v.ctrlCols = std::clamp(std::min(cols, columns() - ctrlTrack0()), 0, cols_ - v.ctrlCol);
        v.ctrlRows = std::clamp(layout_.rows - top, 0, rows_ - v.ctrlRow);
        // The scenes column only when the controller's last column launches them (not with buttons).
        v.ctrlScenes = cols < layout_.cols && !gridPatterns_ && !gridDrums_;  // B7
        // A pad held marks its cell only where the pads are the clips: not as faders, the overview or another
        // window's grid (Indus, 16/12/2026 04:43, the faders' pads drew a « curseur » in the Session).
        const bool cells = padMode_ == PadMode::Clips && !overview() && !seqGrid() && !gridDrums_;
        for (int r = top; r < layout_.rows && cells; ++r)
            for (int c = 0; c < layout_.cols; ++c) {
                const size_t i = size_t(r * layout_.cols + c);
                const int vr = r - top + v.ctrlRow, vc = c + v.ctrlCol;
                if (i >= held_.size() || !held_[i] || vr >= rows_) continue;
                if (c >= cols) v.sceneHeld[size_t(vr)] = true;
                else if (vc < cols_) v.held[size_t(vr)][size_t(vc)] = true;
            }
    }
    return v;
}

// The controller's frame, with any grid controller.
bool SessionWindow::frameShown() const { return !gridPort_.empty() && !gridless(); }

void SessionWindow::updateView() {
    // The last patterns emptied: the rows shown go back to the empty row.
    if (const int end = patternEnd(); firstPattern() > 0 && firstPattern() >= end) {
        bank_ = (end - 1) / ymseq::kBankSize;
        rowFirst_ = -1;
    }
    if (extraNow_) {  // another controller's: its lights only, the window shows the first's
        lightGrid();
        return;
    }
    if (!isOpen() && gridPort_.empty()) return;
    const SessionGrid::View v = buildView();
    lightGrid();
    if (!isOpen()) return;
    grid_.setView(v);
}

// Reads the project again: the view and the controller's lights, then (window open) the labels, the buttons' states and
// the layout.
void SessionWindow::refresh() {
    updateView();  // the view, the controller's lights and the controller drawn small (O-A4)
    if (!isOpen()) return;
    setTitle(m_.projectTitled("SESSION", "", bounds().w));  // the project's title after it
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
    trkLab_.setText("Tracks " + std::to_string(colTrack(first_) + 1) + "-" + std::to_string(colTrack(std::min(columns(), first_ + cols_) - 1) + 1));  // the first and last tracks shown (a merged Digidrum track inside)
    bankL_.setEnabled(group > 0);
    const int lastBank = (patternEnd() - 1) / ymseq::kBankSize;  // the empty row's
    bankR_.setEnabled((group + 1) * ymseq::kBankGroup <= lastBank);
    for (int i = 0; i < ymseq::kBankGroup; ++i) banks_[size_t(i)].setEnabled(group * ymseq::kBankGroup + i <= lastBank);
    sizeBtn_.setText(kSizeNames[size_t(grid_.cellSize())]);
    fontBtn_.setText(grid_.bigFont() ? "Normal" : "Small");
    layoutBtn_.setText(grid_.horizontal() ? "Horizontal" : "Vertical");
    trkL_.setEnabled(first_ > 0);
    trkR_.setEnabled(first_ + cols_ < columns());
    arr_.setOn(!seq_.session);
    song_.setOn(m_.extras_.global.songMode);
    if (songList_.visible() != songListShown()) layout();  // the Song's column comes or goes with Song
    else if (songList_.visible()) {
        songList_.repaint();
        refreshSongBar();
    }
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
        bpmLab_.setDim(shown.locked);  // the label greyed with its slider
        if (!bpmv_.editing()) bpmv_.setText(gemui::formatDecimal("%.2f", shown.bpm));
        const int speed = std::clamp<int>(m_.extras_.global.speed, 1, ymengine::kSpeedMax);
        if (m_.dragging_ != &tk_) tk_.setValue(speed);
        if (!tkv_.editing()) tkv_.setText(std::to_string(speed));
        if (tk_.visible() != tkShown()) layout();
    }
    refreshTransport();
    snaps_.setMarked(!ss.snapshots.empty());
    for (int r = 0; r < SessionGrid::kMaxRows; ++r) {
        const int pat = patternAt(r);
        scenes_[size_t(r)].setEnabled(pat >= 0);  // the empty row's too, for its menu
    }
    ctrl_.setText(gridPort_.empty() ? "No controller"
                                     : std::to_string(phys_.cols) + " x " + std::to_string(phys_.rows) + " grid");  // B3
    layout();
}

// ------------------------------------------------------------------------------------------- grid controller

// The light of each pad of the controller: the cell it stands for (off, clip, queued blinking, playing), the scenes
// column and the navigation row with those options.
plugin::GridLights SessionWindow::gridLights() const {
    plugin::GridLights g = gridLightsOf();
    // The navigation's 8th pad where the grid may be a keyboard: lit, green while it is one.
    if (gridCellTop() > 0 && kKeysPad < layout_.cols && keysSwitchable())
        g[size_t(kKeysPad)] = keysOn_ ? plugin::GridLight::Playing : plugin::GridLight::Clip;
    return g;
}

plugin::GridLights SessionWindow::gridLightsOf() const {
    using L = plugin::GridLight;
    plugin::GridLights g(size_t(layout_.pads()), L::Off);
    const int top = gridCellTop(), cols = gridCellCols();
    if (projectsPage_) {  // a pad a project open, the current one lit (P-A7)
        const int n = m_.projectCount(), cur = m_.projectIndex();
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < cols; ++c)
                if (const int i = (r - top) * cols + c; i < n) g[size_t(r * layout_.cols + c)] = i == cur ? L::Playing : L::Clip;
        return g;
    }
    if (scalePage_) {  // the roots and the scales, the ones chosen lit (P-A6)
        const int scale = std::clamp(std::atoi(m_.host_.preference("gridScale", "0").c_str()), 0, kScales - 1);
        const int root = scaleRoot();
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < cols; ++c)
                if (const int k = scalePadAt(c, r); k >= 0)
                    g[size_t(r * layout_.cols + c)] = k == root || k == 100 + scale ? L::Playing : L::Clip;
        return g;
    }
    // The faders over any grid, the window in front's included (Indus, 16/12/2026 05:10, B1, B4).
    if (padMode_ != PadMode::Clips && !overview()) {
        const FaderView view = faderView();  // once for all the pads (P-O2)
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < cols; ++c) g[size_t(r * layout_.cols + c)] = faderLight(c, r, view);
        return g;
    }
    if (seqGrid()) {  // the window in front's: the lane read once for all the pads
        std::optional<ymseq::Lane> copy;
        std::optional<ymseq::LaneEditor> ed;
        if (seqSteps()) ed.emplace(copy.emplace(m_.seq_.lane()), m_.seq_.context());
        keysSounding_ = -1;  // the keyboard: the note the track plays lit (P-A5)
        if (seqGridWin() == SeqGridWin::Keys && !chords() && !m_.drumTrack()) keysSounding_ = notePlaying();  // O1
        if (seqGridWin() == SeqGridWin::Tracker) {  // Lines: each row's lane read once
            const ymseq::Pattern& pat = m_.extras_.seq.cur();
            // Centered while it plays (Indus, 23/12/2026 05:54): the patterns beside, as the Tracker draws them.
            std::optional<SongSides> sides;
            if (gridCentered() && playedStep() >= 0) sides = m_.seq_.songSides();
            const SongSides* sp = sides ? &*sides : nullptr;
            if (linesTrack()) {  // one track's lines
                ymseq::Lane lane = pat.lane(m_.cur_);
                const ymseq::LaneEditor le(lane, m_.seq_.contextOf(m_.cur_));
                for (int r = top; r < layout_.rows; ++r)
                    for (int c = 0; c < cols; ++c) g[size_t(r * layout_.cols + c)] = lineLight(c, r - top, le, sp);
                for (int c = 0; c < std::min(5, layout_.cols) && top > 0; ++c) g[size_t(c)] = L::Clip;
                return g;
            }
            for (int r = top; r < layout_.rows; ++r) {
                const int t = lineTrack(trackFirst_ + r - top);  // the Tracker's columns
                if (t < 0) break;
                ymseq::Lane lane = pat.lane(t);
                const ymseq::LaneEditor le(lane, m_.seq_.contextOf(t));
                for (int c = 0; c < cols; ++c) g[size_t(r * layout_.cols + c)] = lineLight(c, r - top, le, sp);
            }
            for (int c = 0; c < std::min(5, layout_.cols) && top > 0; ++c) g[size_t(c)] = L::Clip;
            return g;
        }
        for (int r = 0; r < layout_.rows; ++r)
            for (int c = 0; c < layout_.cols; ++c) {
                L& l = g[size_t(r * layout_.cols + c)];
                if (r >= top) {
                    l = seqLight(c, r, ed ? &*ed : nullptr);
                    continue;
                }
                // The navigation: the four arrows lit, and Stop all.
                l = c < 5 ? L::Clip : L::Off;
            }
        return g;
    }
    // The overview of the session; the faders above.
    if (!gridDrums_ && !gridPatterns_ && overview()) {
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < cols; ++c) g[size_t(r * layout_.cols + c)] = overviewLight(c, r);
        return g;
    }
    if (!gridDrums_ && !gridPatterns_ && trackerGrid()) {  // the Tracker's Session column
        const TrackerMap k = trackerMap();
        for (int r = 0; r < layout_.rows; ++r)
            for (int c = 0; c < layout_.cols; ++c) g[size_t(r * layout_.cols + c)] = trackerLight(k, c, r);
        return g;
    }
    std::optional<std::array<int8_t, 32>> drumLane;  // the drum pad's steps: -1 none, 0 empty, 1 a hit
    for (int r = 0; r < layout_.rows; ++r)
        for (int c = 0; c < layout_.cols; ++c) {
            L& l = g[size_t(r * layout_.cols + c)];
            if (r < top) {  // the navigation: lit where it leads somewhere
                const bool on = c == 0   ? ctrlPattern0() > 0
                                : c == 1 ? ctrlPattern0() / ymseq::kBankSize < kBanks - 1
                                : c == 2 ? ctrlTrack0() > 0
                                : c == 3 ? ctrlTrack0() + cols < columns()
                                : c == 4 || (c == 5 && seq_.session);
                l = on ? L::Clip : L::Off;
                continue;
            }
            if (gridDrums_) {  // the drums: a pad held plays
                if (const int d = drumPadAt(c, r); d >= 0) {
                    const size_t i = size_t(r * layout_.cols + c);
                    // With its steps shown, the pad chosen at full, the others dimmed.
                    l = i < held_.size() && held_[i] ? L::Playing : drumSteps() && d != drumPad_ ? L::Held : L::Clip;
                } else if (const int s = drumStepAt(c, r); s >= 0) {  // its steps
                    if (!drumLane) {
                        drumLane.emplace();
                        if (drumStepsShown()) {
                            ymseq::Lane copy = m_.seq_.lane();
                            const ymseq::LaneEditor e(copy, m_.seq_.context());
                            for (int k = 0; k < 32; ++k)
                                (*drumLane)[size_t(k)] = drumStep0_ + k >= m_.seq_.length() ? -1
                                                         : e.stepBusyAt(drumStep0_ + k, drumPad_ % 8) ? 1 : 0;
                        } else drumLane->fill(-1);
                    }
                    const int k = (*drumLane)[size_t(s - drumStep0_)];
                    const bool played = k >= 0 && m_.seq_.playing() && m_.seq_.grid().playStep() == s;
                    l = k < 0 ? L::Off : played ? L::Playing : k > 0 ? L::Clip : L::Off;
                } else if (const int q = repeatPadAt(c, r); q > 0) {  // the rates of note repeat
                    l = repeatRate() == q ? L::Playing : L::Clip;
                }
                continue;
            }
            if (gridPatterns_) {  // a whole pattern a pad
                const int p = firstPattern() + (r - top) * layout_.cols + c;
                if (p < ymseq::kPatterns && m_.extras_.seq.used[size_t(p)]) l = patternLight(p);
                continue;
            }
            // The rows the screen shows (Indus, 27/11/2026 12:52), from the frame's.
            const int pat = ctrlPattern0() + r - top;
            if (c >= cols) {  // the scenes
                if (pat >= ymseq::kPatterns || !m_.extras_.seq.used[size_t(pat)]) continue;
                l = patternLight(pat);
                continue;
            }
            // A merged column: the voice and its Digidrum track as one pad.
            const int t = colTrack(ctrlTrack0() + c);
            l = t < 0 ? L::Off : padLight(t, viewCell(t, pat));
        }
    if (mixerRow())  // the track buttons on the bottom row: lit where the mode is on for the track
        for (int c = 0; c < cols && c < layout_.cols; ++c) {
            const int t = buttonTrack(c);
            L& l = g[size_t((layout_.rows - 1) * layout_.cols + c)];
            if (t < 0) {
                l = L::Off;
                continue;
            }
            switch (trackMode_) {
            case TrackMode::Stop: {
                const int p = seq_.playing ? clipOf(t) : -1;
                const SessionGrid::Cell k = p >= 0 ? cellOf(t, p) : SessionGrid::Cell::Empty;
                l = k == SessionGrid::Cell::Stopping ? L::Stopping : k == SessionGrid::Cell::Playing ? L::Playing : L::Clip;
                break;
            }
            case TrackMode::Mute: l = trackOn(t, plugin::Track::Mute) ? L::Clip : L::Playing; break;
            case TrackMode::Solo: l = trackOn(t, plugin::Track::Solo) ? L::Playing : L::Clip; break;
            case TrackMode::Arm: l = t == m_.cur_ ? L::Playing : L::Clip; break;
            }
        }
    return g;
}

// The light of a cell's pad. A clip that another clip of its track will replace keeps playing, pulsing, the new one
// blinking green (Indus, 11/12/2026 11:16, as in Ableton Live); a clip that stops alone blinks red.
// On the armed track while Rec records the clips, a clip playing records (Indus, 12/12/2026 10:26):
// pulsing between red and its colour; one waiting to start recording, red (steady: the red blink is the stop's).
plugin::GridLight SessionWindow::padLight(int t, SessionGrid::Cell k) const {
    using L = plugin::GridLight;
    using C = SessionGrid::Cell;
    const bool rec = t == m_.cur_ && m_.seq_.recording();
    switch (k) {
    case C::Clip: return L::Clip;
    case C::Playing: return rec ? L::Recording : L::Playing;
    case C::Stopping: return nextOf(t) >= 0 ? (rec ? L::Recording : L::Playing) : L::Stopping;
    case C::Queued: return rec ? L::RecQueued : L::Queued;
    default: return L::Off;
    }
}

// ------------------------------------------------------------- the grid on the window in front --

namespace {
// Window a drawn after window b among the windows of the desktop (in front of it), or b not shown beside it.
bool inFront(const gemui::FloatWindow& a, const gemui::FloatWindow& b) {
    if (!b.isOpen() || !a.parent() || b.parent() != a.parent()) return true;
    const auto& v = a.parent()->children();
    return std::find(v.begin(), v.end(), static_cast<const gemui::Widget*>(&a)) >
           std::find(v.begin(), v.end(), static_cast<const gemui::Widget*>(&b));
}
}  // namespace

SessionWindow::FrontWin SessionWindow::frontWin() const {
    if (frontNow_) return *frontNow_;
    if (const FrontWin d = dedicatedWin(); d != FrontWin::None) return d;
    return frontTop();
}

std::string SessionWindow::dedication(const std::string& port) const {
    if (port.empty()) return {};
    if (dedNow_ && port == gridPort_) return *dedNow_;
    return m_.host_.preference("ctrlWin:" + port, "");  // read each time otherwise: Cancel in Settings gives it back
}

void SessionWindow::setDedication(const std::string& port, const std::string& window) {
    m_.host_.setPreference("ctrlWin:" + port, window);
    relight_ = true;
    for (auto& c : extras_) c->relight = true;
}

// Off by default for a keyboard given a window: it writes there whichever window is in front.
bool SessionWindow::raises(const std::string& port) const {
    const bool key = (port == gridPort_ && keyRole_) || isKeyboard(port);
    return m_.host_.preference("ctrlRaise:" + port, key ? "0" : "1") != "0";
}

void SessionWindow::setRaises(const std::string& port, bool on) { m_.host_.setPreference("ctrlRaise:" + port, on ? "1" : "0"); }

bool SessionWindow::dedicatedTo(std::string_view list, std::string_view window) {
    for (size_t a = 0; a <= list.size();) {
        size_t b = list.find(',', a);
        if (b == std::string_view::npos) b = list.size();
        if (list.substr(a, b - a) == window) return true;
        a = b + 1;
    }
    return false;
}

gemui::FloatWindow* SessionWindow::windowOf(std::string_view key) const {
    auto& self = const_cast<SessionWindow&>(*this);
    return key == "session"     ? static_cast<gemui::FloatWindow*>(&self)
           : key == "tracker"   ? static_cast<gemui::FloatWindow*>(&m_.tracker())
           : key == "sequencer" ? static_cast<gemui::FloatWindow*>(&m_.arrange())
           : key == "pianoroll" ? static_cast<gemui::FloatWindow*>(&m_.seq_)
           : key == "mixer"     ? static_cast<gemui::FloatWindow*>(&m_.mixer())
                                : nullptr;
}

bool SessionWindow::onMain(const std::string& port) const {
    const std::string d = dedication(port);
    if (!dedicatedTo(d, "main")) return false;
    for (const char* k : {"session", "tracker", "sequencer", "pianoroll"})
        if (dedicatedTo(d, k) && windowOf(k)->isOpen()) return false;
    return true;
}

SessionWindow::FrontWin SessionWindow::dedicatedWin() const {
    const std::string d = dedication(gridPort_);
    if (d.empty()) return FrontWin::None;
    // The frontmost of its windows that is open; none open: the window in front, until a pad opens one.
    const gemui::FloatWindow* best = nullptr;
    FrontWin w = FrontWin::None;
    constexpr std::pair<const char*, FrontWin> kWins[] = {{"session", FrontWin::Session},
                                                          {"tracker", FrontWin::Tracker},
                                                          {"sequencer", FrontWin::Sequencer},
                                                          {"pianoroll", FrontWin::PianoRoll}};
    for (const auto& [key, f] : kWins)
        if (const gemui::FloatWindow* win = windowOf(key); dedicatedTo(d, key) && win->isOpen() && (!best || inFront(*win, *best))) {
            best = win;
            w = f;
        }
    return w;
}

// A pad or a button of a dedicated controller (a note played, a CC at 127 that is no fader's or knob's): its window
// opened and in front, once.
void SessionWindow::raiseDedicated(const std::vector<uint8_t>& msg) {
    if (msg.size() != 3) return;
    const uint8_t kind = msg[0] & 0xF0;
    bool use = kind == 0x90 && msg[2] > 0;
    if (kind == 0xB0) {
        // A knob, not a button (review): a CC that sent a value between 0 and 127, or 127 twice without
        // 0 between (a relative knob turned back, as the Komplete Kontrol's), or a range of the map. A button is known
        // by its release (127 then 0): the first press counts at its release, the next ones at once; a
        // relative knob's first step back (127) brings nothing. Kept in ccKnob_ too, at k + 16 * 128.
        constexpr int kButton = 16 * 128;
        const size_t k = size_t(msg[0] & 0x0F) * 128 + (msg[1] & 0x7F);
        if (k >= ccSeen_.size()) ccSeen_.resize(16 * 128, -1);
        const int was = ccSeen_[k];
        ccSeen_[k] = msg[2];
        if (msg[2] != 0 && msg[2] != 127) ccKnob_.insert(int(k));
        else if (msg[2] == 127 && was == 127) ccKnob_.insert(int(k));
        const bool knob = ccKnob_.count(int(k)) > 0, button = ccKnob_.count(int(k) + kButton) > 0;
        bool press = !knob && msg[2] == 127 && button;
        if (!knob && msg[2] == 0 && was == 127 && !button) {  // the first release: a button
            ccKnob_.insert(int(k) + kButton);
            press = true;
        }
        if (press) {
            use = true;
            if (cdef_)
                for (const plugin::MidiBinding& b : cdef_->map)
                    if (b.range && b.key == "CC" + std::to_string(msg[1])) use = false;
        }
    }
    if (!use) return;
    const std::string d = dedication(gridPort_);
    if (d.empty() || !raises(gridPort_)) return;
    // Dedicated to the main window too, none of its other windows open: the grid plays the main window's keyboard,
    // no window is opened (review).
    if (onMain(gridPort_)) return;
    // Several windows: one of them already in front, nothing; otherwise the frontmost of them that is open,
    // or the first of them (in the order of the WINDOWS frame) when none is.
    const gemui::FloatWindow* top = gemui::FloatWindow::topmost(m_);
    gemui::FloatWindow *win = nullptr, *first = nullptr;
    for (const char* k : {"session", "tracker", "sequencer", "pianoroll", "mixer"}) {
        if (!dedicatedTo(d, k)) continue;
        gemui::FloatWindow* w = windowOf(k);
        if (w == top && w->isOpen()) return;
        if (!first) first = w;
        if (w->isOpen() && (!win || inFront(*w, *win))) win = w;
    }
    if (!win) win = first;
    if (win && (!win->isOpen() || top != win)) {
        m_.showWindow(win);
        m_.syncWindowButtons();
    }
}

SessionWindow::FrontWin SessionWindow::frontTop() const {
    // The frontmost of the four windows shown (Indus, 11/12/2026 15:38: « celui de la fenêtre active »).
    const gemui::FloatWindow& tr = m_.tracker();
    const gemui::FloatWindow& ar = m_.arrange();
    const gemui::FloatWindow& pr = m_.seq_;
    const gemui::FloatWindow* best = nullptr;
    // A window set to None in Settings > Controllers > WINDOWS (Indus, 16/12/2026 14:44): no controller on
    // it, the grid stays on the frontmost of the others.
    const auto off = [this](const char* key) { return m_.host_.preference(std::string("ctrlWinOff:") + key, "") == "1"; };
    const bool offs[] = {off("session"), off("tracker"), off("sequencer"), off("pianoroll")};
    int i = 0;
    for (const gemui::FloatWindow* w : {static_cast<const gemui::FloatWindow*>(this), &tr, &ar, &pr})
        if (!offs[i++] && w->isOpen() && (!best || inFront(*w, *best))) best = w;
    return best == &ar   ? FrontWin::Sequencer
           : best == &pr ? FrontWin::PianoRoll
           : best == &tr ? FrontWin::Tracker
           : best        ? FrontWin::Session
                         : FrontWin::None;
}

int SessionWindow::ctlFaders() const {
    if (!cdef_) return 0;
    int n = 0;
    for (const plugin::MidiBinding& b : cdef_->map)
        if (b.id.compare(0, 7, "mixFad@") == 0 && b.id.size() > 7 && std::isdigit(static_cast<unsigned char>(b.id[7])))
            n = std::max(n, std::atoi(b.id.c_str() + 7) + 1);
    return n;
}

int SessionWindow::ctlMasterCols() const {
    const int n = ctlFaders();
    if (n < 4 || std::any_of(cdef_->map.begin(), cdef_->map.end(),
                             [](const plugin::MidiBinding& b) { return b.id.compare(0, 9, "mixMaster") == 0; }))
        return 0;
    return m_.mix_.twoMasters() && !m_.mix_.masterMono() ? 2 : 1;
}

std::pair<int, bool> SessionWindow::mixFrame() {
    int width = 0;
    bool master = false;
    const auto one = [&] {
        if (gridPort_.empty()) return;
        width = std::max(width, bankWidth());
        master = master || ctlMasterCols() > 0;
    };
    one();
    for (size_t i = 0; i < extras_.size(); ++i) withCtl(i, one);
    if (!m_.surface_.port().empty()) width = std::max(width, 8);
    return {width, master};
}

bool SessionWindow::hasModeKeys() const {
    return cdef_ && std::any_of(cdef_->map.begin(), cdef_->map.end(),
                                [](const plugin::MidiBinding& b) { return b.id == "cmd:modeKeys" || b.id == "cmd:modePianoRoll"; });
}

bool SessionWindow::keysSwitchable() const {
    if (gridPort_.empty() || gridDrums_ || gridPatterns_ || m_.synth()) return false;
    const FrontWin f = frontWin();
    return f == FrontWin::Tracker || f == FrontWin::Sequencer || f == FrontWin::PianoRoll;
}

void SessionWindow::toggleKeys() {
    keysOn_ = !keysOn_;
    m_.host_.setPreference("gridKeys", keysOn_ ? "1" : "0");
    releaseKeys();  // the notes of the pads still held
    lightGrid();
}

SessionWindow::SeqGridWin SessionWindow::seqGridWin() const {
    if (gridPort_.empty() || gridDrums_ || gridPatterns_) return SeqGridWin::None;
    // A controller dedicated to the main window: the keyboard in fourths, as in the Synth view.
    if (m_.synth() || noteMode_ || onMain(gridPort_)) return SeqGridWin::Keys;
    const FrontWin f = frontWin();
    if (keysOn_ && (f == FrontWin::Tracker || f == FrontWin::Sequencer || f == FrontWin::PianoRoll))
        return SeqGridWin::Keys;
    // The Piano Roll's steps whatever its Step, its frame and arrows with them (Indus, 23/12/2026 18:09, « Le
    // cadre rouge de zone du contrôleur n'apparaît plus sur la grille du piano roll »; showed the keyboard).
    if (f == FrontWin::Tracker && !m_.tracker().drivesGrid()) return SeqGridWin::Tracker;
    return f == FrontWin::Sequencer ? SeqGridWin::Sequencer : f == FrontWin::PianoRoll ? SeqGridWin::PianoRoll
                                                                                      : SeqGridWin::None;
}

void SessionWindow::gridMode(std::string_view mode) {
    stepHold_.reset();
    scalePage_ = false;
    padMode_ = PadMode::Clips;  // the faders left for the mode chosen
    const auto plain = [this] {  // the clips or the steps again: no drums, no keyboard
        if (gridDrums_) {
            releaseDrumPads();
            gridDrums_ = false;
            setControllerOptions(gridScenes_, gridNav_);
        }
        if (keysOn_) toggleKeys();
        releaseKeys();
        noteMode_ = chordMode_ = false;
    };
    if (mode == "keys") {  // Live's Note: the keyboard on the grid and back to the window's own grid
        const bool was = noteMode_ && !chordMode_;
        plain();
        noteMode_ = !was;
    } else if (mode == "chords") {  // Live's Chord: the chords' keyboard and back, from the notes' too
        const bool was = noteMode_ && chordMode_;
        plain();
        noteMode_ = chordMode_ = !was;
    } else if (mode == "drums") {
        releaseDrumPads();
        const bool was = gridDrums_ && m_.host_.preference("drums4x4", "0") == "1";
        m_.host_.setPreference("drums4x4", was ? "0" : "1");
        gridDrums_ = !was;
        if (gridDrums_) gridPatterns_ = false;
        setControllerOptions(gridScenes_, gridNav_);
    } else if (mode == "pianoroll") {
        // Again with the Piano Roll in front: the keyboard and back, as FL's NOTE.
        if (!gridDrums_ && frontWin() == FrontWin::PianoRoll) toggleKeys();
        else {
            plain();
            m_.seq_.show();
        }
    } else if (mode == "tracker") {
        plain();
        m_.tracker().show();
    } else if (mode == "sequencer") {
        plain();
        m_.arrange().show();
    } else if (mode == "session") {
        plain();
        show();
    } else return;
    lightGrid();
}

namespace {
// The Akai Fire's OLED: 128 x 64 pixels in 8 bands of 8 rows, sent as 7-bit bytes; the 56 bits of 7 columns of
// a band go into 8 bytes in the Fire's own order, by row then column (SysEx 0x0E « write OLED »). The rows of this
// table were the columns before (Indus, 13/12/2026 21:00, « une bouillie de pixels »), which also wrote past
// the end of the bitmap for the last two columns.
constexpr uint8_t kFireBits[8][7] = {{13, 19, 25, 31, 37, 43, 49}, {0, 20, 26, 32, 38, 44, 50},
                                     {1, 7, 27, 33, 39, 45, 51},   {2, 8, 14, 34, 40, 46, 52},
                                     {3, 9, 15, 21, 41, 47, 53},   {4, 10, 16, 22, 28, 48, 54},
                                     {5, 11, 17, 23, 29, 35, 55},  {6, 12, 18, 24, 30, 36, 42}};

// UTF-8 to code points, '?' for a broken sequence.
std::u32string decodeUtf8(std::string_view s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (n < 0 || i + size_t(n) >= s.size() + (n == 0 ? 1 : 0)) {
            out += U'?';
            ++i;
            continue;
        }
        char32_t cp = n == 0 ? c : c & (0x3F >> n);
        for (int k = 1; k <= n; ++k) cp = cp << 6 | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3F);
        out += cp;
        i += size_t(n) + 1;
    }
    return out;
}
}  // namespace

std::vector<uint8_t> fireScreenMessage(const std::array<std::string, 8>& lines) {
    constexpr int kBytes = (128 * 64 + 6) / 7;  // 1171
    std::vector<uint8_t> bits(size_t(kBytes), 0);
    const auto plot = [&](int x, int y) {
        const int X = x + 128 * (y / 8), b = kFireBits[y % 8][X % 7];
        bits.at(size_t(X / 7 * 8 + b / 7)) |= uint8_t(1u << (b % 7));  // never past the bitmap
    };
    for (int line = 0; line < 8; ++line) {
        const std::u32string text = decodeUtf8(lines[size_t(line)]);
        for (int k = 0; k < 16 && k < int(text.size()); ++k) {
            const uint8_t* rows = gemui::fontdata::data().s8x8[gemui::Font::glyph(text[size_t(k)])];
            for (int r = 0; r < 8; ++r)
                for (int x = 0; x < 8; ++x)
                    if (rows[r] >> (7 - x) & 1) plot(k * 8 + x, line * 8 + r);
        }
    }
    const int len = 4 + kBytes;
    std::vector<uint8_t> m = {0xF0, 0x47, 0x7F, 0x43, 0x0E, uint8_t(len >> 7), uint8_t(len & 0x7F), 0x00, 0x07, 0x00, 0x7F};
    m.insert(m.end(), bits.begin(), bits.end());
    m.push_back(0xF7);
    return m;
}

std::array<std::string, 8> SessionWindow::screenLines() const {
    // The knobs' page of this controller, whoever asks for the screen (Indus, 28/12/2026 06:02, sent again
    // every 5 s, or cleared, outside its own messages, it showed the main window's page, « Knobs Sound », then its own).
    struct Owner {
        MainWindow& m;
        std::string was;
        Owner(MainWindow& w, const std::string& port) : m(w), was(w.knobOwner_) {
            if (!port.empty()) m.knobOwner_ = port;
        }
        ~Owner() { m.knobOwner_ = was; }
        Owner(const Owner&) = delete;
        Owner& operator=(const Owner&) = delete;
    } owner(m_, gridPort_);
    std::array<std::string, 8> l;
    const SeqGridWin w = seqGridWin();
    const FrontWin f = frontWin();
    // The pad's instrument, as its pad shows it (review of 27/12/2026, E2).
    l[0] = gridDrums_ && drumSteps()      ? "DRUM  " + m_.drumPadLabel(drumPad_)
           : gridDrums_                    ? "DRUM  4 x 4"
           : w == SeqGridWin::Tracker    ? "STEP  Tracker"
           : w == SeqGridWin::PianoRoll  ? "NOTE  Piano Roll"
           : w == SeqGridWin::Keys       ? "NOTE  Keyboard"
           : w == SeqGridWin::Sequencer  ? "Sequencer"
           : f == FrontWin::Session      ? "PERFORM Session"
                                         : "STYM2149";
    char t[24];
    std::snprintf(t, sizeof t, "Track %02d", m_.cur_ + 1);
    l[2] = t;
    l[3] = "Pattern " + patternLabel(m_.currentPattern()) + (m_.extras_.global.songMode ? "  Song" : "");
    // The knobs' page and its four knobs, always (F-A7).
    l[1] = std::string("Knobs ") + MainWindow::knobPageName(m_.knobPage());
    const int k0 = altKnobs() ? 4 : 0;  // ALT held: the page's knobs 5 to 8 (E1)
    for (int k = 0; k < 4; ++k) {
        std::string n = m_.paramName("knob@" + std::to_string(k0 + k));
        if (const size_t sp = n.find(' '); sp != std::string::npos && sp > 0 && n.size() > 3) n = n.substr(0, sp);
        l[4] += (n + "   ").substr(0, 3) + (k < 3 ? " " : "");
    }
    l[5] = oledName_.substr(0, 64);
    l[6] = oledValue_.substr(0, 64);
    // With its decimals, as the Tempo bubble (E2); Play within the line's 16 characters (review of 27/12/2026,
    // B4, S1).
    l[7] = MainWindow::tempoText(m_.seq_.tempo()) + " BPM";
    if (m_.seq_.playing())
        for (const char* play : {"  > Play", " > Play", " >"})
            if (l[7].size() + std::strlen(play) <= 16) {
                l[7] += play;
                break;
            }
    return l;
}

void SessionWindow::sendScreen() {
    if (gridPort_.empty() || !cdef_ || !cdef_->display || cdef_->display->screen != "fire") return;
    const std::array<std::string, 8> l = screenLines();
    std::string key;
    for (const std::string& s : l) key += s + '\n';
    if (key == oled_) {
        oledPending_ = false;
        return;
    }
    // At most 20 screens a second, about 1.2 KB of SysEx each (F-O1); the last one sent by tickGrid.
    if (m_.nowMs_ - oledAt_ < 50 && m_.nowMs_ >= oledAt_) {
        oledPending_ = true;
        return;
    }
    oledAt_ = m_.nowMs_;
    oledPending_ = false;
    oled_ = std::move(key);
    m_.host_.sendGrid(fireScreenMessage(l));
}

std::string_view SessionWindow::shiftedCommand(std::string_view id) const {
    // The Fire's ALT + GRID ◀ ▶: the previous or next window, as FL's window jog.
    if (cdef_ && altHeld() && id == "cmd:sessionRight") return "cmd:nextWindow";
    if (cdef_ && altHeld() && id == "cmd:sessionLeft") return "cmd:prevWindow";
    if (!btnHeld(plugin::GridButton::Shift) || !cdef_) return {};
    if (id == "cmd:nextProject") return "cmd:save";  // the Pro MK3's Projects, with Shift Save (Indus, 13/12/2026)
    if (id == "cmd:frameRight") return "cmd:sessionDown";  // Shift + the wheel: a row
    if (id == "cmd:frameLeft") return "cmd:sessionUp";
    if (id == "cmd:fixedLength") return "cmd:fixedLengthNext";  // the next length
    // The Fire by its screen (S2: a map with cmd:songMode before, which the FLkey 2's has too).
    const bool fire = cdef_->display && cdef_->display->screen == "fire";
    if (!fire) {
        if (id == "cmd:modePianoRoll") return "cmd:scalePage";  // the Pro MK3's Shift + Note: the scales (P-A6)
        return {};
    }
    // As printed on the Fire and done by FL Studio (F-C4).
    if (id == "cmd:modeTracker") return "cmd:accent";        // ACCENT
    if (id == "cmd:modePianoRoll") return "cmd:snap";        // SNAP
    if (id == "cmd:playStop") return "cmd:recWait";          // WAIT
    if (id == "cmd:stop") return "cmd:countIn";              // COUNTDOWN
    if (id == "cmd:instruments") return "cmd:undo";          // UNDO
    if (id == "cmd:modeSession") return "cmd:modeSequencer";  // OVERVIEW
    if (id == "cmd:songMode") return "cmd:metronome";         // METRONOME
    if (id == "cmd:modeDrums") return "cmd:tapTempo";         // TAP
    if (id == "cmd:record") return "cmd:loop";                // LOOP REC
    return {};
}

std::string_view SessionWindow::modeOfCommand(std::string_view id) {
    if (id == "cmd:modeTracker") return "tracker";
    if (id == "cmd:modePianoRoll") return "pianoroll";
    if (id == "cmd:modeDrums") return "drums";
    if (id == "cmd:modeSession") return "session";
    if (id == "cmd:modeSequencer") return "sequencer";
    if (id == "cmd:modeKeys") return "keys";
    if (id == "cmd:modeChords") return "chords";
    return {};
}

bool SessionWindow::modeOn(std::string_view mode) const {
    if (gridPort_.empty()) return false;
    if (mode == "drums") return gridDrums_;
    if (gridDrums_) return false;
    if (mode == "keys") return noteMode_ && !chordMode_;
    if (mode == "chords") return noteMode_ && chordMode_;
    if (noteMode_) return false;
    const SeqGridWin w = seqGridWin();
    if (mode == "pianoroll") return w == SeqGridWin::PianoRoll || (w == SeqGridWin::Keys && frontWin() == FrontWin::PianoRoll);
    if (mode == "tracker") return frontWin() == FrontWin::Tracker;
    if (mode == "sequencer") return frontWin() == FrontWin::Sequencer;
    if (mode == "session") return frontWin() == FrontWin::Session;
    return false;
}

namespace {
// The scales of the grid's keyboard, from the root.
struct ScaleSpec {
    const char* name;
    std::vector<int> steps;
};
const std::vector<ScaleSpec>& scales() {
    static const std::vector<ScaleSpec> k = {
        {"Chromatic", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}},
        {"Major", {0, 2, 4, 5, 7, 9, 11}},
        {"Minor", {0, 2, 3, 5, 7, 8, 10}},
        {"Dorian", {0, 2, 3, 5, 7, 9, 10}},
        {"Phrygian", {0, 1, 3, 5, 7, 8, 10}},
        {"Lydian", {0, 2, 4, 6, 7, 9, 11}},
        {"Mixolydian", {0, 2, 4, 5, 7, 9, 10}},
        {"Locrian", {0, 1, 3, 5, 6, 8, 10}},
        {"Harmonic minor", {0, 2, 3, 5, 7, 8, 11}},
        {"Melodic minor", {0, 2, 3, 5, 7, 9, 11}},
        {"Major pentatonic", {0, 2, 4, 7, 9}},
        {"Minor pentatonic", {0, 3, 5, 7, 10}},
        {"Blues", {0, 3, 5, 6, 7, 10}},
    };
    return k;
}
const std::vector<int>& scaleSteps(int k) { return scales()[size_t(std::clamp(k, 0, int(scales().size()) - 1))].steps; }

// The rates of note repeat, in beats.
constexpr std::array<const char*, 8> kRepeatNames = {"1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T"};
constexpr std::array<double, 8> kRepeatBeats = {1.0, 2.0 / 3, 0.5, 1.0 / 3, 0.25, 1.0 / 6, 0.125, 1.0 / 12};
}  // namespace

const char* SessionWindow::scaleName(int k) noexcept {
    return k >= 0 && k < kScales ? scales()[size_t(k)].name : "";
}

int SessionWindow::scale() const {
    return std::clamp(std::atoi(m_.host_.preference("gridScale", "0").c_str()), 0, kScales - 1);
}

int SessionWindow::scaleRoot() const {
    return std::clamp(std::atoi(m_.host_.preference("gridRoot", "0").c_str()), 0, 11);
}

// A grid button held as if pressed, by its name ("delete", "alt"...): a script's, the Mackie's Alt.
bool SessionWindow::holdButton(std::string_view button, bool on) {
    for (int b = int(plugin::GridButton::Stop); b < int(plugin::GridButton::Count); ++b)
        if (const char* n = plugin::gridButtonName(plugin::GridButton(b)); n && button == n) {
            btnHeld_[size_t(b)] = on;
            return true;
        }
    return false;
}

// The MIDI note the current track plays now, -1 none (the Launchkey's drum pads, scripts).
// Worked out once a tick (review, O1, B1: an edit of the step playing seen at the next tick): the lane
// is copied to read it.
int SessionWindow::notePlaying() const {
    if (!m_.seq_.playing()) return -1;
    const int ps = m_.seq_.grid().playStep();
    const std::array<int, 4> key{m_.cur_, m_.seq_.proj().current, ps, m_.seq_.trackOct()};
    if (key == notePlayingKey_ && notePlayingAt_ == m_.nowMs_) return notePlayingNote_;
    notePlayingKey_ = key;
    notePlayingAt_ = m_.nowMs_;
    ymseq::Lane lane = m_.seq_.lane();
    const ymseq::LaneEditor le(lane, m_.seq_.context());
    const int at = ps >= 0 ? le.noteStart(ps) : -1;
    return notePlayingNote_ = at >= 0 ? (m_.seq_.trackOct() + 1) * 12 + le.relNote(at) : -1;
}

void SessionWindow::setScale(int k, int root) {
    releaseKeys();
    m_.host_.setPreference("gridScale", std::to_string(std::clamp(k, 0, kScales - 1)));
    m_.host_.setPreference("gridRoot", std::to_string(std::clamp(root, 0, 11)));
    relight_ = true;
    for (auto& c : extras_) c->relight = true;
}

const char* SessionWindow::repeatName(int rate) noexcept {
    return rate >= 1 && rate <= kRepeatRates ? kRepeatNames[size_t(rate - 1)] : "Off";
}

int SessionWindow::repeatChoice() const {
    return std::clamp(std::atoi(m_.host_.preference("noteRepeat", "5").c_str()), 1, kRepeatRates);
}

int SessionWindow::repeatRate() const { return m_.host_.preference("noteRepeatOn", "0") == "1" ? repeatChoice() : 0; }

void SessionWindow::setRepeat(int rate) {
    if (rate > 0) m_.host_.setPreference("noteRepeat", std::to_string(std::clamp(rate, 1, kRepeatRates)));
    m_.host_.setPreference("noteRepeatOn", rate > 0 ? "1" : "0");
    m_.showParam(m_.langs_.translate("Note repeat"), m_.langs_.translate(repeatName(repeatRate())));
    relight_ = true;
    for (auto& c : extras_) c->relight = true;
}

void SessionWindow::toggleRepeat() { setRepeat(repeatRate() > 0 ? 0 : repeatChoice()); }

int SessionWindow::fixedBars() const {
    const int b = std::atoi(m_.host_.preference("sessionFixed", "0").c_str());
    return std::find(std::begin(kFixedBars), std::end(kFixedBars), b) != std::end(kFixedBars) ? b : 0;
}

void SessionWindow::setFixedBars(int bars) { m_.host_.setPreference("sessionFixed", std::to_string(bars)); }

namespace {
// As the Rec menu's Fixed length shows it.
std::string barsText(int bars) { return bars <= 0 ? "Off" : bars == 1 ? "1 bar" : std::to_string(bars) + " bars"; }
}  // namespace

// Indus, 16/12/2026 04:32 (the Launchpad Pro MK3's Fixed Length as in Live).
void SessionWindow::toggleFixed() {
    const int b = fixedBars();
    if (b > 0) m_.host_.setPreference("sessionFixedLast", std::to_string(b));
    const int last = std::atoi(m_.host_.preference("sessionFixedLast", "1").c_str());
    setFixedBars(b > 0 ? 0 : std::find(std::begin(kFixedBars) + 1, std::end(kFixedBars), last) != std::end(kFixedBars) ? last : 1);
    m_.showParam(m_.langs_.translate("Fixed length"), m_.langs_.translate(barsText(fixedBars())));
    lightGrid();
}

void SessionWindow::nextFixed() {
    const int b = fixedBars();
    const int* it = std::upper_bound(std::begin(kFixedBars) + 1, std::end(kFixedBars), b);
    const int next = it == std::end(kFixedBars) ? kFixedBars[1] : *it;
    setFixedBars(next);
    m_.host_.setPreference("sessionFixedLast", std::to_string(next));
    m_.showParam(m_.langs_.translate("Fixed length"), m_.langs_.translate(barsText(next)));
    lightGrid();
}

// an empty pattern gets the length chosen before the recording starts, and the take is followed to its end.
void SessionWindow::startFixed(int track, int pattern) {
    fixedRec_.reset();
    const int bars = fixedBars();
    if (bars <= 0 || pattern < 0 || pattern >= ymseq::kPatterns) return;
    const int steps = std::clamp(bars * std::max(1, m_.seq_.barSteps()), 1, ymseq::kSteps);
    if (!m_.extras_.seq.used[size_t(pattern)]) {  // a pattern no track uses yet: its length is free
        m_.host_.editExtras([&](plugin::NonParamState& st) {
            st.seq.ensure(pattern);
            st.seq.patterns[size_t(pattern)].steps = steps;
        });
        m_.pullExtras();
    }
    fixedRec_ = FixedRec{track, pattern, std::max(1, m_.extras_.seq.patterns[size_t(pattern)].steps), -1};
}

void SessionWindow::tickFixed() {
    if (!fixedRec_) return;
    FixedRec& f = *fixedRec_;
    if (!m_.seq_.recording() || !haveSeq_) {  // Rec off by hand
        if (!m_.seq_.recording()) fixedRec_.reset();
        return;
    }
    if (!seq_.playing || f.track < 0 || f.track >= ymseq::kTracks || clipOf(f.track) != f.pattern || seq_.stepAbs < 0) {
        if (f.start >= 0) fixedRec_.reset();  // another clip, or stopped: no longer this take
        return;
    }
    // From the clip's first step on, its length: Rec off, the clip plays on.
    if (f.start < 0) {  // the clip's first step
        f.start = seq_.stepAbs - std::max(0, int(seq_.clipStep[size_t(f.track)]));
        return;
    }
    if (seq_.stepAbs - f.start >= f.steps) {
        fixedRec_.reset();
        m_.seq_.toggleRecord();
    }
}

// Keys: a semitone a pad to the right, a fourth a row up from the bottom left pad, the C of the keyboard's octave
// (as the Push); a percussion track: its pads, 8 from the bottom left.
int SessionWindow::keysNote(int col, int row) const {
    const int r = row - gridCellTop(), cols = gridCellCols();
    if (r < 0 || col < 0 || col >= cols) return -1;
    const int up = seqRows() - 1 - r;
    if (m_.drumTrack()) {
        const int pad = up * cols + col;
        return pad < 8 ? MainWindow::kPadNote + pad : -1;
    }
    // From the root of the scale: chromatic, a semitone a pad and a fourth a row; in a scale, its notes
    // only, a degree a pad and three a row (as the Push's In key).
    const int base = (m_.baseOct_ + 1) * 12 + scaleRoot();
    const int k = scale();
    if (k <= 0) return base + col + 5 * up;
    const std::vector<int>& sc = scaleSteps(k);
    const int d = col + 3 * up, n = int(sc.size());
    return base + 12 * (d / n) + sc[size_t(d % n)];
}

bool SessionWindow::chords() const { return chordMode_ && seqGridWin() == SeqGridWin::Keys && !m_.drumTrack(); }

// Chords (Indus, 16/12/2026 04:32, the Launchpad Pro MK3's Chord as in Live): a column a degree of the scale
// of Settings > Controllers (the major scale when it is chromatic), from the root of the keyboard's octave; the lower
// half of the rows the triads, the upper half the seventh chords, each row of a half the next inversion (the bottom
// row of a half in root position). The chord's notes stacked in thirds of the scale (every other degree).
std::vector<int> SessionWindow::chordNotes(int col, int row) const {
    const int r = row - gridCellTop(), cols = gridCellCols(), rows = seqRows();
    if (r < 0 || col < 0 || col >= cols) return {};
    const int up = rows - 1 - r, half = std::max(1, rows / 2);
    const bool seventh = rows > 1 && up >= half;
    const int size = seventh ? 4 : 3, inv = (seventh ? up - half : up) % (size + 1);
    static const std::vector<int> kMajor = {0, 2, 4, 5, 7, 9, 11};
    const std::vector<int>& sc = scale() > 0 ? scaleSteps(scale()) : kMajor;
    const int n = int(sc.size()), base = (m_.baseOct_ + 1) * 12 + scaleRoot();
    const auto degree = [&](int d) { return base + 12 * (d / n) + sc[size_t(d % n)]; };
    std::vector<int> v;
    for (int k = 0; k < size; ++k) v.push_back(degree(col + 2 * k));
    // Inversion i: the i lowest notes an octave up; past the last, the root position an octave up.
    for (int k = 0; k < inv; ++k) v[size_t(k % size)] += 12;
    std::sort(v.begin(), v.end());
    v.erase(std::remove_if(v.begin(), v.end(), [](int x) { return x < 0 || x > 127; }), v.end());
    return v;
}

void SessionWindow::releasePad(size_t i) {
    if (i < keysHeld_.size() && keysHeld_[i] >= 0) m_.release(std::exchange(keysHeld_[i], -1));
    if (i < chordHeld_.size())
        for (const int n : std::exchange(chordHeld_[i], {})) m_.release(n);
}

// Steps: column c the step stepFirst_ + c of the current track, row r the note noteBase_ + (rows - 1 - r) from the
// track's C (a percussion track: its pads' rows); a note lit in the track's colour, the step played lit green.
// Arrange: column c the Song entry entryFirst_ + c, row r the track trackFirst_ + r, as the Sequencer shows them (Indus,
// 12/12/2026 10:33, « le sens de l'édition sur les contrôleurs est vertical [...] au lieu de horizontal »; a
// column a track, a row an entry before); a cell that plays notes lit, the entry played green, a silent track's cell
// dark.
plugin::GridLight SessionWindow::seqLight(int col, int row, ymseq::LaneEditor* steps) const {
    using L = plugin::GridLight;
    const int top = gridCellTop(), r = row - top;
    if (r < 0 || col < 0 || col >= gridCellCols()) return L::Off;
    const ymseq::Project& pr = m_.extras_.seq;
    if (seqGridWin() == SeqGridWin::Keys) {  // the C lit, a note held green
        const int n = chords() ? [&] { const auto v = chordNotes(col, row); return v.empty() ? -1 : v[0]; }()
                               : keysNote(col, row);
        if (n < 0) return L::Off;
        if (std::find(keysHeld_.begin(), keysHeld_.end(), n) != keysHeld_.end()) return L::Playing;
        if (n == keysSounding_) return L::Playing;  // the note the track plays (P-A5)
        return m_.drumTrack() || (n - scaleRoot()) % 12 == 0 ? L::Clip : L::Off;  // the root lit
    }
    if (steps) {
        const int s = stepsFirst() + col, off = noteBase_ + (seqRows() - 1 - r);
        if (s < 0 || s >= m_.seq_.length()) return L::Off;
        const bool played = m_.seq_.playing() && m_.seq_.grid().playStep() == s;
        if (played) return L::Playing;
        // A note's start at full, the steps it holds dimmed (Indus, 13/12/2026 10:49).
        return steps->stepHeldAt(s, off) ? L::Held : steps->stepBusyAt(s, off) ? L::Clip : L::Off;
    }
    const std::vector<SeqCol> cols = seqCols();
    const int c = entriesFirst(cols) + col, t = trackFirst_ + r;  // as on the screen, a Back unrolled
    if (c < 0 || c >= int(cols.size()) || t >= tracks()) return L::Off;
    const int e = cols[size_t(c)].entry;
    const ymseq::SongEntry& en = pr.song.entries[size_t(e)];
    if (en.kind != ymseq::SongKind::Pattern) return L::Off;
    const int p = en.trackPattern(t);
    if (p < 0 || p >= ymseq::kPatterns || !pr.used[size_t(p)]) return L::Off;
    const auto& lane = pr.patterns[size_t(p)].lanes[size_t(t)];
    if (!lane || !lane->hasNotes(std::max(1, pr.patterns[size_t(p)].steps))) return L::Off;
    return m_.arrange().playedEntry() == e && m_.arrange().playedPass() == cols[size_t(c)].pass ? L::Playing : L::Clip;
}

// Centered (Indus, 13/12/2026 11:08, the Piano Roll's Centered on the grid, « Oui pour le piano roll et pour
// le sequenceur »): while it plays, the step or the column played stays in the middle of the grid and the rest moves
// under it; stopped, the pages the arrows choose. The Piano Roll's own setting (seqPlayhead "fixed", Follow on).
bool SessionWindow::gridCentered() const {
    // The Tracker's own setting in front of the Piano Roll's.
    if (seqGridWin() == SeqGridWin::Tracker) return m_.tracker().centeredNow();
    return m_.seq_.fixedPlayhead();
}

bool SessionWindow::gridPaged() const {
    const SeqGridWin w = seqGridWin();
    return w == SeqGridWin::Tracker ? m_.tracker().pagedNow() : w == SeqGridWin::PianoRoll && m_.seq_.pagedPlayhead();
}

// The line played past the pads: the next page of them (the one before at the loop), from the first step the arrows
// left, as the window's Paged.
int SessionWindow::playedStep() const {
    if (seqGridWin() == SeqGridWin::Tracker) return m_.tracker().playedStep();
    return m_.seq_.playing() ? m_.seq_.grid().playStep() : -1;
}

// The Tracker in front (Indus, 22/12/2026 23:32, « la grille n'a pas l'air d'afficher tous les pas »): its line
// played followed page by page even without Follow (16 pads cannot stay behind), and, stopped, the page of its cursor
// when the cursor leaves the pads (the arrows free to move the lines while it stays still).
void SessionWindow::followPage() {
    const bool tracker = seqGrid() && seqGridWin() == SeqGridWin::Tracker;
    if (tracker && !gridCentered() && playedStep() < 0) {
        const int row = m_.tracker().cursorRow(), span = lineSpan();
        if (row == trackerCursor_) return;
        trackerCursor_ = row;
        if (span <= 0 || (row >= stepFirst_ && row < stepFirst_ + span)) return;
        stepFirst_ = row / span * span;
        lightGrid();
        return;
    }
    if (!tracker && !gridPaged()) return;
    if (tracker && gridCentered()) return;
    const int ps = playedStep();
    const int span = tracker ? lineSpan() : gridCellCols();
    if (ps < 0 || span <= 0 || (ps >= stepFirst_ && ps < stepFirst_ + span)) return;
    const int d = ps - stepFirst_;
    stepFirst_ += (d >= 0 ? d / span : -((-d + span - 1) / span)) * span;
    lightGrid();
}

int SessionWindow::stepsFirst() const {
    if (!gridCentered()) return stepFirst_;
    const int span = seqGridWin() == SeqGridWin::Tracker ? lineSpan() : gridCellCols();
    // The step played on the 4th column of 8 (Indus, 16/12/2026 05:12, « la colonne verte de position [doit
    // être] sur la colonne 4 et non la 5 du contrôleur »): the column left of the middle.
    return playedStep() - (span - 1) / 2;
}

int SessionWindow::entriesFirst(const std::vector<SeqCol>& cols) const {
    if (!gridCentered() || m_.arrange().playedEntry() < 0) return entryFirst_;
    const SeqCol played{m_.arrange().playedEntry(), m_.arrange().playedPass()};
    const auto it = std::find(cols.begin(), cols.end(), played);
    return it == cols.end() ? entryFirst_ : int(it - cols.begin()) - gridCellCols() / 2;
}

// Lines: column c the line stepsFirst() + c of the current pattern, row r the track trackFirst_ + r; a note's
// start lit, the lines it holds dimmed, the line played green.
plugin::GridLight SessionWindow::lineLight(int col, int r, const ymseq::LaneEditor& ed,
                                          const SongSides* sides) const {
    using L = plugin::GridLight;
    const auto [s, t] = lineAt(col, r);
    if (t < 0 || t >= tracks()) return L::Off;
    if ((s < 0 || s >= m_.seq_.steps()) && sides) {
        // Above line 0, the pattern played before (its last lines); past the last line, the one played after:
        // the Song's patterns as laid out, the nearest first, else the engine's own neighbours.
        const ymseq::Project& pr = m_.extras_.seq;
        const ymseq::Pattern* p = nullptr;
        int at = 0;
        const auto pick = [&](const std::vector<SongSide>& v, int neighbour, int o, bool before) {
            if (v.empty() || v.front().pat != neighbour) {
                if (neighbour < 0 || neighbour >= ymseq::kPatterns) return;
                const ymseq::Pattern& q = pr.patterns[size_t(neighbour)];
                if (o < q.steps) {
                    p = &q;
                    at = before ? q.steps - 1 - o : o;
                }
                return;
            }
            for (const SongSide& d : v) {
                const int len = std::max(1, d.steps);
                if (o < len) {
                    if (d.pat < 0 || d.pat >= ymseq::kPatterns) return;  // a Rest: dark
                    p = &pr.patterns[size_t(d.pat)];
                    at = before ? len - 1 - o : o;
                    return;
                }
                o -= len;
            }
        };
        if (s < 0) pick(sides->before, sides->prev, -s - 1, true);
        else pick(sides->after, sides->next, s - m_.seq_.steps(), false);
        if (!p || at < 0 || at >= p->steps || !p->lanes[size_t(t)]) return L::Off;
        const ymseq::Lane& l = p->lane(t);
        switch (ymseq::trackerNoteAt(l, at, p->steps, m_.seq_.contextOf(t).drum)) {
        case ymseq::TrackerNote::Note: return L::Clip;
        case ymseq::TrackerNote::Held: return L::Held;
        default: return L::Off;
        }
    }
    if (s < 0 || s >= m_.seq_.steps()) return L::Off;
    if (playedStep() == s) return L::Playing;
    const int start = ed.noteStart(s);
    return start == s ? L::Clip : start >= 0 ? L::Held : L::Off;
}

// Lines: a pad puts a note on its line (the track's C, or the first drum; the input figure's length), or takes off the
// note that starts there; its track becomes the current one, as a channel touched in FL's Channel Rack.
void SessionWindow::linePress(int col, int r) {
    const auto [s, t] = lineAt(col, r);
    if (s < 0 || s >= m_.seq_.steps() || t < 0 || t >= tracks()) return;
    if (t != m_.cur_) m_.focusTrack(t);
    bool added = false;
    // The last note played, not always the octave's root (P-C2); its VOL from the pad's velocity (P-C1).
    const int base = (m_.seq_.trackOct() + 1) * 12;
    const int rel = m_.seq_.drum() || m_.lastNote() < 0 ? 0 : std::clamp(m_.lastNote() - base, -base, 127 - base);
    m_.seq_.pushUndo();
    m_.seq_.editLane([&](ymseq::LaneEditor& e, ymseq::Lane& l) {
        if (e.noteStart(s) == s) return e.eraseNoteAt(s, e.relNote(s));
        e.writeNoteAt(s, rel);
        e.writeFigure(s);
        l.set(ymseq::Row::Vol, s, padVol());
        added = true;
        return true;
    });
    if (added) {
        m_.seq_.armChan();
        m_.seq_.previewNote(m_.seq_.drum() ? 0 : base + rel);
    }
    m_.seq_.refresh();
    lightGrid();
}

bool SessionWindow::linesTrack() const { return layout_.linesTrack && seqGridWin() == SeqGridWin::Tracker; }

// Lines' rows, the Tracker's columns (Indus, 23/12/2026 17:41, « il y a trois colonnes de pads [...] mais la
// ligne verte du curseur fait 5 pads »): the tracks that have a column of their own, a Digidrum track merged into its
// YM voice's and a track the Tracker does not show left out; -1 past them.
int SessionWindow::lineTrack(int i) const {
    const std::vector<int>& c = m_.tracker().trackColumns();
    return i >= 0 && i < int(c.size()) ? c[size_t(i)] : -1;
}
int SessionWindow::lineTracks() const { return int(m_.tracker().trackColumns().size()); }

std::pair<int, int> SessionWindow::lineAt(int col, int r) const {
    if (linesTrack()) return {stepsFirst() + r * gridCellCols() + col, m_.cur_};
    return {stepsFirst() + col, lineTrack(trackFirst_ + r)};
}

int SessionWindow::lineSpan() const { return linesTrack() ? gridCellCols() * seqRows() : gridCellCols(); }

std::vector<SessionWindow::SeqCol> SessionWindow::seqCols() const {
    const ymseq::Song& song = m_.extras_.seq.song;
    std::vector<SeqCol> v;
    v.reserve(song.entries.size());
    for (int i = 0; i < song.size(); ++i) {
        if (song.entries[size_t(i)].kind != ymseq::SongKind::Loop) {
            v.push_back({i, 0});
            continue;
        }
        const int t = song.loopTarget(i);  // no Back inside its section
        if (t < 0) continue;
        for (int pass = 1; pass <= std::max(1, song.entries[size_t(i)].rep); ++pass)
            for (int k = t; k < i; ++k) v.push_back({k, pass});
    }
    return v;
}

// Steps: a pad writes a note there (the length of the input figure), or takes off the note it shows, one undo step;
// Arrange: a pad plays the Song from its entry, Shift + pad makes the track silent in the entry or plays it again.
void SessionWindow::seqPress(int col, int row) {
    clampSeqView();
    const int r = row - gridCellTop();
    if (r < 0 || col < 0 || col >= gridCellCols()) return;
    if (seqGridWin() == SeqGridWin::Keys) {  // the note played as from the keyboard, until the pad is released
        std::vector<int> notes = chords() ? chordNotes(col, row) : std::vector<int>{keysNote(col, row)};
        if (notes.empty() || notes[0] < 0) return;
        keysHeld_.resize(size_t(layout_.pads()), -1);
        chordHeld_.resize(size_t(layout_.pads()));
        const size_t i = size_t(row * layout_.cols + col);
        releasePad(i);
        keysHeld_[i] = notes[0];
        chordHeld_[i].assign(notes.begin() + 1, notes.end());  // a chord's others
        for (const int n : notes) m_.press(n, std::clamp(padVelocity_, 1, 127), false);
        lightGrid();
        return;
    }
    if (seqGridWin() == SeqGridWin::Tracker) {
        linePress(col, r);
        return;
    }
    if (seqSteps()) {
        using B = plugin::GridButton;
        const int s = stepsFirst() + col, off = noteBase_ + (seqRows() - 1 - r);  // the step shown
        if (s < 0 || s >= m_.seq_.length()) return;
        // The Piano Roll's steps written only with its Step lit (his choice « Écrire seulement avec Step »).
        if (seqGridWin() == SeqGridWin::PianoRoll && !m_.seq_.ses().stepRec) return;
        // A pad held on the same row: its note up to this step, as in Live (P-A2).
        if (stepHold_ && stepHold_->off == off && s > stepHold_->s) {
            const int from = stepHold_->s;
            stepHold_->used = true;
            m_.seq_.pushUndo();
            m_.seq_.editLane([&](ymseq::LaneEditor& e, ymseq::Lane&) {
                const int at = e.noteStart(from);
                if (at < 0) return false;
                e.setNoteLen(at, s - at + 1);
                return true;
            });
            m_.seq_.refresh();
            lightGrid();
            return;
        }
        // Clear, Duplicate, Quantise held: that note erased, copied after itself, its delay (Dxx) taken off (P-A3).
        if (deleteHeld() || btnHeld(B::Duplicate) || btnHeld(B::Quantize)) {
            m_.seq_.pushUndo();
            m_.seq_.editLane([&](ymseq::LaneEditor& e, ymseq::Lane& l) {
                if (!e.stepBusyAt(s, off)) return false;
                const int at = std::max(0, e.noteStart(s));
                if (deleteHeld()) return e.eraseNoteAt(s, off);
                if (btnHeld(B::Quantize)) {
                    if (l.get(ymseq::Row::CmdDelay, at) == 0) return false;
                    l.set(ymseq::Row::CmdDelay, at, 0);
                    return true;
                }
                const int len = std::max(1, e.noteLenAt(at)), to = at + len;
                if (to >= e.length() || e.stepBusy(to)) return false;
                const int vol = l.get(ymseq::Row::Vol, at);
                e.writeNoteAt(to, e.relNote(at));
                e.setNoteLen(to, std::min(len, e.length() - to));
                l.set(ymseq::Row::Vol, to, vol);
                return true;
            });
            m_.seq_.refresh();
            lightGrid();
            return;
        }
        // A note there is taken off at the release, unless the pad set a length meanwhile (P-A2).
        if (stepHold_ && stepHold_->pad == size_t(row * layout_.cols + col)) return;
        StepHold h;
        h.s = s;
        h.off = off;
        h.pad = size_t(row * layout_.cols + col);
        {
            ymseq::Lane copy = m_.seq_.lane();
            const ymseq::LaneEditor e(copy, m_.seq_.context());
            h.erase = e.stepBusyAt(s, off);
        }
        stepHold_ = h;
        if (h.erase) return;
        bool added = false;
        m_.seq_.pushUndo();
        m_.seq_.editLane([&](ymseq::LaneEditor& e, ymseq::Lane& l) {
            if (e.stepBusyAt(s, off)) return false;
            e.writeNoteAt(s, off);
            e.writeFigure(s);
            l.set(ymseq::Row::Vol, s, padVol());  // the pad's velocity (P-C1)
            added = true;
            return true;
        });
        if (added) {
            m_.seq_.armChan();
            m_.seq_.previewNote(m_.seq_.drum() ? off : (m_.seq_.trackOct() + 1) * 12 + off);
        }
        m_.seq_.refresh();
        lightGrid();
        return;
    }
    const std::vector<SeqCol> cols = seqCols();
    const int c = entriesFirst(cols) + col, t = trackFirst_ + r;  // as on the screen, a Back unrolled
    if (c < 0 || c >= int(cols.size()) || t >= tracks()) return;
    const int e = cols[size_t(c)].entry, pass = cols[size_t(c)].pass;
    const ymseq::SongEntry& en = m_.extras_.seq.song.entries[size_t(e)];
    // Clear or Duplicate held: the entry taken off the Song, or copied after itself (P-A4).
    if (deleteHeld() || btnHeld(plugin::GridButton::Duplicate)) {
        const bool del = deleteHeld();
        m_.song_.edit([&](ymseq::Song& sg) {
            if (del) sg.remove({e}, e);
            else sg.duplicate({e});
        });
        m_.arrange().refresh();
        lightGrid();
        return;
    }
    if (btnHeld(plugin::GridButton::Shift) || m_.host_.shiftHeld()) {
        if (en.kind != ymseq::SongKind::Pattern) return;
        const int to = en.trackPattern(t) == ymseq::kSongTrackMute ? ymseq::kSongTrackMute - 1 : ymseq::kSongTrackMute;
        m_.song_.edit([&](ymseq::Song& sg) { sg.setTrackPattern({e}, t, to); });
    } else {
        m_.song_.setSelection({e}, e);
        // A pass replayed: from it, as a click on it in the Sequencer.
        if (pass == 0 || !m_.seq_.playing() || !m_.extras_.global.songMode) m_.seq_.playFromEntry(e);
        if (pass > 0 && m_.seq_.playing() && m_.seqClock() != ymengine::SeqClock::Host)
            m_.host_.seqCommand(Host::SeqCommand::Locate, e, 0, pass);
    }
    m_.arrange().refresh();
    lightGrid();
}

// Steps and Arrange kept inside what there is (review of 11/12/2026): a pattern made shorter, another
// track, entries taken off the Song would otherwise leave the grid dark until it is moved.
void SessionWindow::clampSeqView() {
    if (!seqGrid()) return;
    if (seqSteps()) {
        stepFirst_ = std::clamp(stepFirst_, 0, std::max(0, m_.seq_.length() - 1));
        const int lo = m_.seq_.drum() ? 0 : -12 * m_.seq_.trackOct(),
                  hi = m_.seq_.drum() ? 15 : 12 * (9 - m_.seq_.trackOct());
        noteBase_ = std::clamp(noteBase_, lo, std::max(lo, hi - seqRows() + 1));
    } else if (seqGridWin() == SeqGridWin::Tracker) {
        stepFirst_ = std::clamp(stepFirst_, 0, std::max(0, m_.seq_.steps() - 1));
        trackFirst_ = std::clamp(trackFirst_, 0, std::max(0, lineTracks() - seqRows()));
    } else if (seqGridWin() == SeqGridWin::Sequencer) {
        entryFirst_ = std::clamp(entryFirst_, 0, std::max(0, int(seqCols().size()) - 1));
        trackFirst_ = std::clamp(trackFirst_, 0, std::max(0, tracks() - seqRows()));
    }
}

SessionWindow::SeqFrame SessionWindow::seqFrameNow() const {
    SeqFrame f;
    if (!frameShown()) return f;
    const SeqGridWin w = seqGridWin();
    if (w == SeqGridWin::PianoRoll) {
        f.pianoRoll = true;
        const int first = stepsFirst();  // Centered: the steps around the one played
        if (gridCentered() && playedStep() >= 0) {
            // Centered while it plays: all its columns, over the clip before or after too, as in the Tracker
            // (Indus, 23/12/2026 09:39, « même problème de cadre lors du changement de clip »).
            f.col0 = first;
            f.cols = gridCellCols();
        } else {
            f.col0 = std::max(0, first);
            f.cols = std::clamp(std::min(m_.seq_.length(), first + gridCellCols()) - f.col0, 0, gridCellCols());
        }
        f.row0 = noteBase_;
        f.rows = seqRows();
    } else if (w == SeqGridWin::Sequencer) {
        f.sequencer = true;  // the tracks down the rows, the entries along the columns
        f.col0 = trackFirst_;
        f.cols = std::clamp(tracks() - f.col0, 0, seqRows());
        const std::vector<SeqCol> cols = seqCols();
        const int first = entriesFirst(cols);  // columns, around the one played Centered
        f.row0 = std::max(0, first);
        f.rows = std::clamp(std::min(int(cols.size()), first + gridCellCols()) - f.row0, 0, gridCellCols());
    } else if (w == SeqGridWin::Tracker) {
        // The lines and the tracks the pads cover (Indus, 21/12/2026 03:49, « il faudrait le cadre rouge
        // correspondant à la position du contrôleur »); a track's lines only, the current one, on a FLkey.
        f.tracker = true;
        const int first = stepsFirst(), span = lineSpan();
        if (gridCentered() && playedStep() >= 0) {
            // Centered while it plays, the pads show the patterns beside: the frame keeps its lines over
            // them, not cut at the pattern's edge (Indus, 23/12/2026 09:27, « en mode song, le cadre diminue
            // au changement de pattern »).
            f.col0 = first;
            f.cols = span;
        } else {
            f.col0 = std::max(0, first);
            f.cols = std::clamp(std::min(m_.seq_.steps(), first + span) - f.col0, 0, span);
        }
        if (linesTrack()) {
            f.row0 = m_.cur_;
            f.rows = 1;
        } else if (const int last = std::min(trackFirst_ + seqRows(), lineTracks()) - 1; last >= trackFirst_) {
            // The tracks of the columns covered, a merged Digidrum track between them without a column.
            f.row0 = lineTrack(trackFirst_);
            f.rows = lineTrack(last) - f.row0 + 1;
        }
    }
    if (f.cols <= 0 || f.rows <= 0) return {};
    return f;
}

bool SessionWindow::recSession() const {
    const FrontWin f = frontWin();
    if (f == FrontWin::Session) recSession_ = true;
    else if (f != FrontWin::None) recSession_ = false;
    return recSession_;
}

void SessionWindow::toggleRecFront() {
    if (recSession()) setCapture(!capture_);
    else m_.seq_.toggleRecord();
    lightGrid();
}

bool SessionWindow::recFrontOn() const { return recSession() ? capture_ : m_.seq_.recording(); }

void SessionWindow::updateSeqFrame(bool show) {
    const SeqFrame now = seqFrameNow();
    if (now == seqFrame_ && !show) return;
    const SeqFrame was = seqFrame_;
    seqFrame_ = now;
    if (show && now.pianoRoll) m_.seq_.showCtrlFrame();
    if (show && now.sequencer) m_.arrange().showCtrlFrame();
    if (show && now.tracker) m_.tracker().showCtrlFrame();
    if (was.pianoRoll || now.pianoRoll) m_.seq_.repaintGrid();
    if (was.sequencer || now.sequencer) m_.arrange().repaintView();
    if (was.tracker || now.tracker) m_.tracker().repaintGrid();
}

void SessionWindow::seqMove(int dx, int dy) {
    const int w = std::max(1, gridCellCols() / 2), h = std::max(1, seqRows() / 2);
    if (seqGridWin() == SeqGridWin::Keys) {  // up and down: an octave, as the keyboard's buttons
        if (dy) m_.setBaseOctave(std::clamp(m_.baseOct_ - dy, 0, 9));
        lightGrid();
        return;
    }
    if (seqSteps()) {
        // Up: higher notes; a percussion track's rows from 0, a melodic one within the octaves of the notes.
        stepFirst_ += dx * w;
        noteBase_ -= dy * h;
    } else if (linesTrack()) {  // the lines by half the pads, up and down the track
        stepFirst_ += dx * std::max(1, lineSpan() / 2);
        if (const int t = std::clamp(m_.cur_ + dy, 0, std::max(0, tracks() - 1)); dy && t != m_.cur_) m_.focusTrack(t);
    } else if (seqGridWin() == SeqGridWin::Tracker) {  // the lines, the tracks
        stepFirst_ += dx * w;
        trackFirst_ += dy * h;
    } else {  // left and right the entries, up and down the tracks
        entryFirst_ += dx * w;
        trackFirst_ += dy * h;
    }
    lightGrid();  // clampSeqView first
    updateSeqFrame(true);  // the window scrolled to show the frame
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
    if (overview() || scalePage_ || projectsPage_) return g;
    const int top = gridCellTop(), cols = gridCellCols();
    // The faders in their tracks' colours, wherever they are; the Master's left white.
    if (padMode_ != PadMode::Clips) {
        const FaderView view = faderView();
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < std::min(cols, layout_.cols); ++c)
                if (const std::optional<FaderPad> f = faderPad(c, r, view)) {
                    const int t = padMode_ == PadMode::Device ? m_.cur_ : f->track;
                    if (t >= 0 && t < plugin::kTracks) g[size_t(r * layout_.cols + c)] = m_.extras_.trackColors[size_t(t)];
                }
        return g;
    }
    if (gridPatterns_ || gridDrums_) return g;
    if (seqGrid()) {  // Steps: the current track's colour; Arrange: each row its track's
        const SeqGridWin sw = seqGridWin();
        const bool steps = sw != SeqGridWin::Sequencer && sw != SeqGridWin::Tracker;  // Lines: by track
        // The step played without the track's colour: the position bar green, never mistaken for notes (Indus,
        // 13/12/2026 10:50).
        const int ps = sw == SeqGridWin::PianoRoll || sw == SeqGridWin::Tracker ? playedStep() : -1;
        const int played = ps >= 0 ? ps - stepsFirst() : -1;
        const bool one = linesTrack();  // one track's lines, row after row
        for (int r = top; r < layout_.rows; ++r)
            for (int c = 0; c < std::min(cols, layout_.cols); ++c)
                if (const int t = steps || one                ? m_.cur_
                                  : sw == SeqGridWin::Tracker ? lineTrack(trackFirst_ + r - top)
                                                              : trackFirst_ + r - top;
                    (one ? (r - top) * cols + c : c) != played && t >= 0 && t < tracks() && t < plugin::kTracks)
                    g[size_t(r * layout_.cols + c)] = m_.extras_.trackColors[size_t(t)];
        return g;
    }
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
            if (const int t = colTrack(ctrlTrack0() + c); t >= 0 && t < n && t < plugin::kTracks)
                g[size_t(r * layout_.cols + c)] = m_.extras_.trackColors[size_t(t)];
    return g;
}

// A pad pressed: the navigation row (bank -, bank +, tracks -, tracks +, stop all, arrangement), the scenes column, or
// a cell.
// The scale's page (P-A6, the Pro MK3's Shift + Note, the Fire's wheel pushed in NOTE): the pads from the top
// left, the 12 roots C to B, then from the next row the scales of the keyboard.
int SessionWindow::scalePadAt(int col, int row) const {
    const int top = gridCellTop(), cols = std::max(1, gridCellCols());
    if (row < top || col < 0 || col >= cols) return -1;
    const int i = (row - top) * cols + col, scales = (12 + cols - 1) / cols * cols;
    if (i < 12) return i;
    if (i >= scales && i < scales + kScales) return 100 + i - scales;
    return -1;
}

void SessionWindow::scalePress(int col, int row) {
    const int k = scalePadAt(col, row);
    if (k < 0) return;
    const int scale = std::clamp(std::atoi(m_.host_.preference("gridScale", "0").c_str()), 0, kScales - 1);
    if (k < 100) setScale(scale, k);
    else setScale(k - 100, scaleRoot());
    showScale();
    lightGrid();
}

void SessionWindow::stepScale(int by, bool root) {
    const int scale = std::clamp(std::atoi(m_.host_.preference("gridScale", "0").c_str()), 0, kScales - 1);
    if (root) setScale(scale, (scaleRoot() + by + 12) % 12);
    else setScale((scale + by + kScales) % kScales, scaleRoot());
    showScale();
    lightGrid();
}

void SessionWindow::showScale() {
    static constexpr const char* kRoots[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int scale = std::clamp(std::atoi(m_.host_.preference("gridScale", "0").c_str()), 0, kScales - 1);
    m_.showParam(m_.langs_.translate("Scale"),
                 std::string(kRoots[scaleRoot()]) + " " + m_.langs_.translate(scaleName(scale)));
}

void SessionWindow::toggleScalePage() {
    scalePage_ = !scalePage_;
    if (scalePage_) showScale();
    lightGrid();
}

bool SessionWindow::btnHeldShift() const { return btnHeld(plugin::GridButton::Shift) || m_.host_.shiftHeld(); }
bool SessionWindow::altHeld() const noexcept { return btnHeld_[size_t(plugin::GridButton::Alt)] || m_.surface_.altDown(); }

bool SessionWindow::altKnobs() const {
    if (!cdef_ || gridPort_.empty() || !btnHeld_[size_t(plugin::GridButton::Alt)]) return false;
    bool four = false;
    for (const plugin::MidiBinding& b : cdef_->map) {
        if (b.id == "knob@4") return false;
        if (b.id == "knob@3") four = true;
    }
    return four;
}

void SessionWindow::knobTouched(int knob, bool on) {
    if (knob < 0 || knob > 3) return;
    const uint8_t bit = uint8_t(1u << knob);
    knobsTouched_ = on ? uint8_t(knobsTouched_ | bit) : uint8_t(knobsTouched_ & ~bit);
    if (!on) oledShownAt_ = m_.nowMs_;  // its value for 1 s more
}
bool SessionWindow::keysShown() const { return gridDrums_ || seqGridWin() == SeqGridWin::Keys; }
void SessionWindow::launchFrameScene() {
    if (gridPort_.empty()) return;
    ctrlScene(ctrlPattern0());
    lightGrid();
}
// Accent (the Fire's Shift + STEP, as in FL Studio): a pad hit hard writes the loudest VOL, softer the usual one.
void SessionWindow::toggleAccent() { m_.host_.setPreference("gridAccent", accent() ? "0" : "1"); }
bool SessionWindow::accent() const { return m_.host_.preference("gridAccent", "0") == "1"; }
int SessionWindow::padVol() const {
    if (accent()) return padVelocity_ >= 64 ? 15 : 12;
    return std::clamp(int(std::lround(padVelocity_ * 15.0 / 127)), 1, 15);
}

void SessionWindow::padPress(int col, int row) {
    const int top = gridCellTop(), cols = gridCellCols();
    if (scalePage_) {
        scalePress(col, row);
        return;
    }
    if (projectsPage_) {  // P-A7
        if (row >= top && col < cols)
            if (const int i = (row - top) * cols + col; i < m_.projectCount()) {
                projectsUsed_ = true;
                if (i != m_.projectIndex()) m_.switchProject(i);
                lightGrid();
            }
        return;
    }
    // The faders, whatever the grid shows under them (Indus, 16/12/2026 05:10, B1, B4).
    if (padMode_ != PadMode::Clips && !overview() && row >= top && col < cols) {
        faderPress(col, row);
        return;
    }
    held_.resize(size_t(layout_.pads()));
    if (const size_t i = size_t(row * layout_.cols + col); i < held_.size()) held_[i] = true;
    updateView();
    if (row < top && col == kKeysPad && keysSwitchable()) {  // the keyboard on and off
        toggleKeys();
        return;
    }
    if (seqGrid()) {  // the window in front's, before the Session's modes
        if (row >= top) {
            if (col < cols) seqPress(col, row);
            return;
        }
        switch (col) {
        case 0: seqMove(0, -1); break;
        case 1: seqMove(0, 1); break;
        case 2: seqMove(-1, 0); break;
        case 3: seqMove(1, 0); break;
        case 4: launch(-1, -1); break;
        default: break;
        }
        return;
    }
    // The overview, the faders, the buttons held.
    if (!gridDrums_ && !gridPatterns_ && row >= top && col < cols) {
        if (overview()) {
            overviewPress(col, row);
            return;
        }
        if (row == layout_.rows - 1 && mixerRow()) {  // the track buttons
            trackPress(col);
            lightGrid();
            return;
        }
        if (int t = -1, p = -1; padCell(col, row, t, p) && editPress(t, p)) return;
    }
    if (!gridDrums_ && !gridPatterns_ && trackerGrid()) {
        trackerPress(col, row);
        return;
    }
    if (row < top) {
        switch (col) {
        case 0: stepFrame(0, -1); break;  // by half the controller's pads
        case 1: stepFrame(0, 1); break;
        case 2: stepFrame(-1, 0); break;
        case 3: stepFrame(1, 0); break;
        case 4: launch(-1, -1); break;
        case 5: m_.host_.seqCommand(Host::SeqCommand::Session, -2, 0); break;
        default: break;
        }
        return;
    }
    if (gridDrums_) {  // a Chipdrum or a Digidrum, as a pad of the Drum pads channel
        if (const int q = repeatPadAt(col, row); q > 0) {  // a rate of note repeat; again: off
            setRepeat(repeatRate() == q ? 0 : q);
            return;
        }
        if (const int s = drumStepAt(col, row); s >= 0) {  // a step of the pad chosen
            toggleDrumStep(s);
            return;
        }
        if (const int d = drumPadAt(col, row); d >= 0) {
            if (drumSteps() && d != drumPad_) {  // its steps shown from now on
                drumPad_ = d;
                lightGrid();
            }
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
    const int pat = ctrlPattern0() + row - top;  // as the screen, from the frame's row
    if (pat >= ymseq::kPatterns) return;
    if (col >= cols) {
        ctrlScene(pat);
        return;
    }
    launchCell(colTrack(ctrlTrack0() + col), pat);
}

// A pad released: its cell no longer pressed in.
void SessionWindow::padRelease(int col, int row) {
    // The Piano Roll's pad released (P-A2): its note taken off when it held one and set no length.
    if (stepHold_ && stepHold_->pad == size_t(row * layout_.cols + col)) {
        const StepHold h = *stepHold_;
        stepHold_.reset();
        if (h.erase && !h.used && seqSteps()) {
            m_.seq_.pushUndo();
            m_.seq_.editLane([&](ymseq::LaneEditor& e, ymseq::Lane&) { return e.eraseNoteAt(h.s, h.off); });
            m_.seq_.refresh();
            lightGrid();
        }
    }
    // Keys: the note of the pad released, even when the view changed since.
    if (const size_t i = size_t(row * layout_.cols + col); i < keysHeld_.size() && keysHeld_[i] >= 0) {
        releasePad(i);
        lightGrid();
    }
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
    // The Sequencer or the Piano Roll in front of the Tracker, or the Synth view, takes the grid.
    return !gridPort_.empty() && m_.tracker().drivesGrid() && !seqGrid();
}

// Asked once for a refresh of the lights (O6): gridLights and gridTints then read it from there.
SessionWindow::TrackerGridOnce::TrackerGridOnce(const SessionWindow& w) : w_(w) {
    w_.trackerGridNow_.reset();
    w_.trackerMapNow_.reset();
    // The window in front too, asked by every pad (review of 11/12/2026, O1).
    w_.frontNow_.reset();
    w_.dedNow_.reset();
    w_.dedNow_ = w_.dedication(w_.gridPort_);  // read once for every pad (review, O2)
    w_.frontNow_ = w_.frontWin();
    w_.trackerGridNow_ = w_.trackerGrid();
    // The map too, for the buttons' tracks and patterns (review of 10/12/2026, O1).
    if (*w_.trackerGridNow_) w_.trackerMapNow_ = w_.trackerMap();
}
SessionWindow::TrackerGridOnce::~TrackerGridOnce() {
    w_.frontNow_.reset();
    w_.dedNow_.reset();
    w_.trackerGridNow_.reset();
    w_.trackerMapNow_.reset();
}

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
    int ct = t;
    C cell = cellOf(t, pat);
    if (const int d = m_.tracker().digiOf(t); d >= 0 && cell == C::Empty) cell = cellOf(ct = d, pat);  // Merge Digi
    return padLight(ct, cell);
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
        ctrlScene(pat);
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
// The notes of the grid's keyboard still held, released when the port, the layout or the pads' mode changes
// or the editor closes (review of 11/12/2026): their pads' releases would no longer come.
void SessionWindow::releaseKeys() {
    for (size_t i = 0; i < std::max(keysHeld_.size(), chordHeld_.size()); ++i) releasePad(i);
}

void SessionWindow::releaseDrumPads() {
    releaseKeys();
    if (!gridDrums_) return;
    for (int r = 0; r < layout_.rows; ++r)
        for (int c = 0; c < layout_.cols; ++c) {
            const size_t i = size_t(r * layout_.cols + c);
            if (i < held_.size() && held_[i]) padRelease(c, r);
        }
}

// ------------------------------------------------------------- the buttons around the grid, as in Live

int SessionWindow::buttonTrack(int col) const {
    const int cols = gridCellCols();
    if (col < 0 || col >= cols) return -1;
    if (trackerGrid()) return trackerMapNow_ ? trackerMapNow_->track(col, cols) : trackerMap().track(col, cols);
    return colTrack(ctrlTrack0() + col);  // a merged Digidrum track: its voice's column
}

int SessionWindow::buttonPattern(int row) const {
    const int top = gridCellTop();
    if (row < top || row >= layout_.rows) return -1;
    if (trackerGrid()) return trackerMapNow_ ? trackerMapNow_->scene(row, top) : trackerMap().scene(row, top);
    const int p = ctrlPattern0() + row - top;
    return p < patternEnd() ? p : -1;
}

bool SessionWindow::padCell(int col, int row, int& track, int& pattern) const {
    track = buttonTrack(col);
    pattern = buttonPattern(row);
    return track >= 0 && pattern >= 0;
}

double SessionWindow::mixValue(const std::string& id) const {
    if (id.compare(0, 6, "mixIns") == 0 && id.size() > 6 && std::isdigit(static_cast<unsigned char>(id[6]))) {
        const int t = std::atoi(id.c_str() + 6);  // the Insert, from the track's sound, the Mixer open or not
        return t >= 0 && t < tracks() && t < plugin::kTracks ? m_.mix_.insertOf(t) / 100 : -1;
    }
    if (id == "mixMaster") {  // A7
        const int p = plugin::paramIndex(plugin::Global::Master);
        const plugin::ParamSpec& sp = plugin::paramSpec(p);
        return sp.max > sp.min ? (m_.values_[size_t(p)] - sp.min) / (sp.max - sp.min) : -1;
    }
    // The Mixer closed: its sliders are not kept up to date, the values from the parameters (Indus, 13/12/2026 21:31,
    // « une fois le volume sélectionné, le contrôleur devrait afficher le niveau des volumes du mixer et non
    // une grille vide »).
    if (!m_.mix_.isOpen() || id.compare(0, 8, "mixSendB") == 0)  // Send B: no slider of its own
        for (const auto& [prefix, f] : {std::pair{std::string_view("mixFad"), plugin::Track::Level},
                                        std::pair{std::string_view("mixPan"), plugin::Track::Pan},
                                        std::pair{std::string_view("mixSend"), plugin::Track::Send},
                                        std::pair{std::string_view("mixSendB"), plugin::Track::SendB}})
            if (id.size() > prefix.size() && id.compare(0, prefix.size(), prefix) == 0 &&
                std::isdigit(static_cast<unsigned char>(id[prefix.size()]))) {
                const int t = std::atoi(id.c_str() + prefix.size());
                if (t < 0 || t >= tracks() || t >= plugin::kTracks) return -1;
                if (f == plugin::Track::Pan) return (m_.iv(t, f) + 100) / 200.0;
                if (f == plugin::Track::Level && !m_.mix_.panned(t)) return m_.iv(t, plugin::Track::Volume) / 15.0;
                return m_.iv(t, f) / 100.0;
            }
    const auto* sl = dynamic_cast<const gemui::Slider*>(m_.findById(id));
    if (!sl || sl->max() == sl->min()) return -1;
    return (sl->value() - sl->min()) / (sl->max() - sl->min());
}

std::string SessionWindow::resolvedId(const std::string& id) const {
    if (id.compare(0, 5, "knob@") == 0) return m_.knobTarget(id);
    if (id.find('@') == std::string::npos) return id;
    return m_.bankId(id);
}

void SessionWindow::pressMs(int track, plugin::Track field) { m_.mix_.pressMs(track, field, {}); }

int SessionWindow::mixSet(const std::string& id, double v) {
    // A track's volume, pan or send: its parameter itself, the Mixer open or not (Indus, 16/12/2026 04:43, « on
    // voit bien les colonnes de volume dans le contrôleur mais [...] n'agit pas sur les slider de volume »: the closed
    // Mixer's sliders, never laid out, had no range of their own).
    v = std::clamp(v, 0.0, 1.0);
    if (id.compare(0, 6, "mixIns") == 0 && id.size() > 6 && std::isdigit(static_cast<unsigned char>(id[6]))) {
        // The Insert: as its Mixer slider, only where the track has effects on; one undo step a gesture
        // (the same track within a second).
        const int t = std::atoi(id.c_str() + 6);
        if (t < 0 || t >= tracks() || t >= plugin::kTracks || !m_.mix_.insertLive(t)) return -1;
        if (t != insTrack_ || m_.nowMs_ - insAt_ > 1000 || m_.nowMs_ < insAt_) m_.mix_.pushTrackUndo(t);
        insTrack_ = t;
        insAt_ = m_.nowMs_;
        m_.mix_.setInsert(t, std::round(v * 100));
        return -1;
    }
    if (id == "mixMaster") {  // the Master column (A7)
        const int p = plugin::paramIndex(plugin::Global::Master);
        const plugin::ParamSpec& sp = plugin::paramSpec(p);
        m_.set(p, float(std::lround(sp.min + v * (sp.max - sp.min))));
        return p;
    }
    for (const auto& [prefix, f] : {std::pair{std::string_view("mixFad"), plugin::Track::Level},
                                    std::pair{std::string_view("mixPan"), plugin::Track::Pan},
                                    std::pair{std::string_view("mixSend"), plugin::Track::Send},
                                    std::pair{std::string_view("mixSendB"), plugin::Track::SendB}})  // L-A1
        if (id.size() > prefix.size() && id.compare(0, prefix.size(), prefix) == 0 &&
            std::isdigit(static_cast<unsigned char>(id[prefix.size()]))) {
            const int t = std::atoi(id.c_str() + prefix.size());
            if (t < 0 || t >= tracks() || t >= plugin::kTracks) return -1;
            int p = plugin::paramIndex(t, f);
            float x = float(std::lround(v * 100));
            if (f == plugin::Track::Pan) x = float(std::lround(v * 200 - 100));
            else if (f == plugin::Track::Level && !m_.mix_.panned(t)) {
                p = plugin::paramIndex(t, plugin::Track::Volume);
                x = float(std::lround(v * 15));
            }
            m_.set(p, x);
            // A stereo DMA track not linked: both sides.
            if (f == plugin::Track::Level && m_.mix_.stereo(t) && m_.iv(t, plugin::Track::Link) == 0) {
                m_.set(plugin::paramIndex(t, plugin::Track::LevelR), x);
                return -1;
            }
            return p;
        }
    if (auto* sl = dynamic_cast<gemui::Slider*>(m_.findById(id)); sl && sl->enabled())
        return m_.controlInput(*sl, sl->min() + v * (sl->max() - sl->min()));  // recorded as a knob's
    return -1;
}

std::pair<std::string, std::string> SessionWindow::paramText(const std::string& id) const {
    // A control's name and value for a script's screen (stym.param).
    const std::string r = resolvedId(id);
    const double v = mixValue(r);
    if (v < 0) return {};
    // The value as the Mixer and the bubble show it: a pan -100 to 100, a chip volume 0 to 15, a level or a send in
    // percent, a slider its own value (whole, or two decimals at most).
    double x = v * 100;
    if (r == "mixMaster") {
        const plugin::ParamSpec& sp = plugin::paramSpec(plugin::paramIndex(plugin::Global::Master));
        x = sp.min + v * (sp.max - sp.min);
    } else if (r.compare(0, 6, "mixPan") == 0) x = v * 200 - 100;
    else if (r.compare(0, 6, "mixFad") == 0) {
        const int t = std::atoi(r.c_str() + 6);
        if (t >= 0 && t < plugin::kTracks && !m_.mix_.panned(t)) x = v * 15;
    } else if (r.compare(0, 7, "mixSend") != 0 && r.compare(0, 6, "mixIns") != 0) {
        const auto* sl = dynamic_cast<const gemui::Slider*>(m_.findById(r));
        if (!sl) return {};
        x = sl->value();
    }
    char buf[32];
    if (std::abs(x - std::round(x)) < 1e-6) std::snprintf(buf, sizeof buf, "%ld", std::lround(x));
    else std::snprintf(buf, sizeof buf, "%.2f", x);
    return {m_.paramName(id), buf};
}

bool SessionWindow::trackOn(int t, plugin::Track f) const {
    return t >= 0 && t < plugin::kTracks && m_.values_[size_t(plugin::paramIndex(t, f))] > 0.5f;
}

std::string SessionWindow::faderId(int track) const {
    const char* kind = padMode_ == PadMode::Pan ? "mixPan" : padMode_ == PadMode::Sends ? "mixSend" : "mixFad";
    return kind + std::to_string(track);
}

// Device (Indus, 16/12/2026 04:37, the Launchpad Pro MK3's Device as in Live): column c the knob c of the page
// of Settings > Controllers > Knobs (knob@c), a strip of the bank as the Mixer's control it moves.
std::string SessionWindow::faderIdAt(int col) const {
    if (padMode_ != PadMode::Device) {
        const int t = buttonTrack(col);
        return t < 0 ? std::string() : faderId(t);
    }
    if (col < 0 || col >= std::min(8, gridCellCols())) return {};
    std::string id = m_.knobTarget("knob@" + std::to_string(col));
    if (id.find('@') != std::string::npos) id = m_.bankId(id);
    return id;
}

namespace {
// The value of fader pad i (0 at the bottom) of n: Volume and Sends from 0 to 1; Pan from left to right, the two pads
// of the middle (one for an odd n) at the centre, as Live's pan faders.
double faderValue(int i, int n, bool pan) {
    if (n <= 1) return 1;
    if (!pan || n < 4) return double(i) / (n - 1);
    const int h = n / 2;  // pads below the centre's upper pad
    if (i < h) return 0.5 * i / (h - 1);
    const int up = n - h;
    return up <= 1 ? 1 : 0.5 + 0.5 * (i - h) / (up - 1);
}
}  // namespace

SessionWindow::FaderView SessionWindow::faderView() const {
    if (padMode_ == PadMode::Device) return FaderView::Tracks;
    const SeqGridWin w = seqGridWin();
    if (w == SeqGridWin::PianoRoll && padMode_ == PadMode::Volume) return FaderView::Steps;
    if (w == SeqGridWin::Sequencer || (w == SeqGridWin::Tracker && !linesTrack())) return FaderView::Rows;
    return FaderView::Tracks;
}

double SessionWindow::stepVol(int step) const {
    if (step < 0 || step >= m_.seq_.length()) return -1;
    const ymseq::Lane& lane = m_.seq_.lane();
    if (ymseq::noteStartOf(lane, step) != step) return -1;
    return std::clamp(lane.get(ymseq::Row::Vol, step), 0, 15) / 15.0;
}

std::optional<SessionWindow::FaderPad> SessionWindow::faderPad(int col, int row, FaderView view) const {
    const int top = gridCellTop(), cols = gridCellCols(), rows = layout_.rows - top;
    if (row < top || row >= layout_.rows || col < 0 || col >= cols) return std::nullopt;
    FaderPad f;
    switch (view) {
    case FaderView::Steps:
        f.step = stepsFirst() + col;
        if (stepVol(f.step) < 0) return std::nullopt;
        f.track = m_.cur_;
        f.n = rows;
        f.i = rows - 1 - (row - top);
        return f;
    case FaderView::Rows:  // a row a track, from the left
        f.track = seqGridWin() == SeqGridWin::Tracker ? lineTrack(trackFirst_ + row - top) : trackFirst_ + row - top;
        if (f.track < 0 || f.track >= tracks()) return std::nullopt;
        f.id = faderId(f.track);
        f.n = cols;
        f.i = col;
        break;
    case FaderView::Tracks:
        if (padMode_ == PadMode::Volume && masterCol_ && col == cols - 1) f.id = "mixMaster";  // A7
        else {
            f.id = faderIdAt(col);
            if (padMode_ != PadMode::Device) f.track = buttonTrack(col);
        }
        if (f.id.empty()) return std::nullopt;
        f.n = rows;
        f.i = rows - 1 - (row - top);
        break;
    }
    f.pan = padMode_ == PadMode::Pan || f.id.compare(0, 6, "mixPan") == 0;
    // Device: a setting below and above 0 (detune, pan, sweep...) centred as a pan (P-A8).
    if (!f.pan && padMode_ == PadMode::Device)
        if (const auto* sl = dynamic_cast<const gemui::Slider*>(m_.findById(f.id)))
            f.pan = sl->min() < 0 && sl->max() > 0;
    return f;
}

// A fader's pad (point 4): lit from the bottom up to the value (Volume, Sends), from the centre to it (Pan,
// the centre's pads dimmed); along the row from the left in the Sequencer and the Tracker's Lines.
plugin::GridLight SessionWindow::faderLight(int col, int row, FaderView view) const {
    using L = plugin::GridLight;
    const std::optional<FaderPad> f = faderPad(col, row, view);
    if (!f) return L::Off;
    // A track that plays nothing: its fader dark (Indus, 26/12/2026 19:26), still played.
    if (f->step < 0 && f->track >= 0 && !m_.trackUsed(f->track)) return L::Off;
    const double v = f->step >= 0 ? stepVol(f->step) : mixValue(f->id);
    if (v < 0) return L::Off;
    const int i = f->i, n = f->n;
    const bool pan = f->pan;
    const double pv = faderValue(i, n, pan), eps = 1e-6;
    if (!pan) return v > eps && pv <= v + 0.5 / std::max(1, n - 1) ? L::Playing : L::Off;
    const bool centre = std::abs(pv - 0.5) < eps;
    if (v < 0.5 - eps) return pv < 0.5 && pv >= v - eps ? L::Playing : centre ? L::Clip : L::Off;
    if (v > 0.5 + eps) return pv > 0.5 && pv <= v + eps ? L::Playing : centre ? L::Clip : L::Off;
    return centre ? L::Playing : L::Off;
}

// A pad of a fader: one undo step, recorded in the Song's curve while Rec plays it (A6); with Shift, the
// value half way to the pad below, finer with 8 pads.
void SessionWindow::faderPress(int col, int row) {
    const std::optional<FaderPad> f = faderPad(col, row);
    if (!f) return;
    double v = faderValue(f->i, f->n, f->pan);
    if (btnHeld(plugin::GridButton::Shift) || m_.host_.shiftHeld())
        v = f->i > 0 ? (v + faderValue(f->i - 1, f->n, f->pan)) / 2 : v / 2;
    if (f->step >= 0) {  // the VOL of the Piano Roll's note (A1)
        if (!m_.seq_.ses().stepRec) return;  // written only with Step lit, as the pads (review)
        const int vol = int(std::lround(std::clamp(v, 0.0, 1.0) * 15));
        m_.seq_.pushUndo();
        m_.seq_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.set(ymseq::Row::Vol, f->step, vol);
            return true;
        });
        m_.seq_.refresh();
        m_.showParam(m_.langs_.translate("VOL"), std::to_string(vol));
        lightGrid();
        return;
    }
    // One undo step: a chip channel's Volume is a setting of its track, the rest the Mixer's.
    if (f->track >= 0 && padMode_ == PadMode::Volume && !m_.mix_.panned(f->track)) m_.mix_.pushTrackUndo(f->track);
    else m_.mix_.pushUndo();
    const int param = mixSet(f->id, v);
    if (param >= 0 && f->id.compare(0, 3, "mix") == 0) m_.recordMove(param, m_.values_[size_t(param)]);
    if (padMode_ == PadMode::Device)  // what it moved, in the bubble, as a knob of the page
        if (const auto* sl = dynamic_cast<const gemui::Slider*>(m_.findById(f->id))) {
            const double x = sl->value();
            char buf[32];
            if (std::abs(x - std::round(x)) < 1e-6) std::snprintf(buf, sizeof buf, "%ld", std::lround(x));
            else std::snprintf(buf, sizeof buf, "%.2f", x);
            m_.showParam(m_.paramName("knob@" + std::to_string(col)), buf);
        }
    lightGrid();
}

// The overview (point 5): each pad a block of the frame's size, its tracks from the column, its rows of
// patterns from the row (the page of blocks holding the frame); playing where a clip of it plays, blinking for the
// frame, dimmed where it holds clips.
plugin::GridLight SessionWindow::overviewLight(int col, int row) const {
    using L = plugin::GridLight;
    const int top = gridCellTop(), cols = std::max(1, gridCellCols()), rows = std::max(1, layout_.rows - top);
    const int t0 = col * cols, page = ctrlPattern0() / rows / rows * rows, p0 = (page + row - top) * rows;
    if (t0 >= columns() || p0 >= ymseq::kPatterns) return L::Off;
    if (const int ft = ctrlTrack0(), fp = ctrlPattern0(); ft >= t0 && ft < t0 + cols && fp >= p0 && fp < p0 + rows)
        return L::Queued;
    // A clip playing: only the cell each track plays is read; then the first clip found is enough (review of
    // 10/12/2026, O2). The columns: the tracks less the merged Digidrum ones, each with its own.
    const int t1 = std::min(t0 + cols, columns()), p1 = std::min(p0 + rows, ymseq::kPatterns);
    for (int i = t0; i < t1 && seq_.playing; ++i)
        for (const int t : {colTrack(i), digiWith(colTrack(i))})
            if (const int c = t >= 0 ? clipOf(t) : -1; c >= p0 && c < p1)
                if (const SessionGrid::Cell k = cellOf(t, c);
                    k == SessionGrid::Cell::Playing || k == SessionGrid::Cell::Stopping)
                    return L::Playing;
    for (int i = t0; i < t1; ++i)
        for (int p = p0; p < p1; ++p)
            if (const SessionGrid::Cell k = viewCell(colTrack(i), p);
                k != SessionGrid::Cell::Empty && k != SessionGrid::Cell::None)
                return L::Clip;
    return L::Off;
}

void SessionWindow::overviewPress(int col, int row) {
    const int top = gridCellTop(), cols = std::max(1, gridCellCols()), rows = std::max(1, layout_.rows - top);
    const int t0 = col * cols, page = ctrlPattern0() / rows / rows * rows, p0 = (page + row - top) * rows;
    if (t0 >= columns() || p0 >= ymseq::kPatterns) return;
    placeFrame(t0, p0 / ymseq::kBankSize * ymseq::kBankSize);  // the frame there, the grid scrolled if needed
    lightGrid();
}

bool SessionWindow::duplicateCell(int t, int p) {
    using C = SessionGrid::Cell;
    if (t < 0 || t >= tracks() || p < 0 || p >= ymseq::kPatterns) return false;
    const C k = viewCell(t, p);  // a merged column: the voice and its Digidrum track
    if (k == C::Empty || k == C::None) return false;
    for (int q = p + 1; q < ymseq::kPatterns; ++q)
        if (viewCell(t, q) == C::Empty) {
            copyCell(t, p, t, q);
            select(t, q);
            return true;
        }
    return false;
}

int SessionWindow::newScene(int p, bool capture) {
    using C = SessionGrid::Cell;
    const int n = tracks();
    if (p < 0 || p >= ymseq::kPatterns) return -1;
    std::vector<int> from(size_t(n), -1);
    bool any = false;
    const bool playing = capture && seq_.playing;
    for (int t = 0; t < n; ++t) {
        const int f = playing ? clipOf(t) : p;
        const C k = cellOf(t, f);
        if (f >= 0 && k != C::Empty && k != C::None) from[size_t(t)] = f, any = true;
    }
    if (!any) return -1;
    for (int q = p + 1; q < ymseq::kPatterns; ++q) {
        bool empty = true;
        for (int t = 0; t < n && empty; ++t) {
            const C k = cellOf(t, q);
            empty = k == C::Empty || k == C::None;
        }
        if (!empty) continue;
        for (int t = 0; t < n; ++t)
            if (from[size_t(t)] >= 0) copyCell(t, from[size_t(t)], t, q);
        selectScene(q);
        lightGrid();
        return q;
    }
    return -1;
}

void SessionWindow::trackPress(int i) {
    if (const int t = buttonTrack(i); t >= 0) switch (trackMode_) {
        case TrackMode::Stop: launch(t, -1); break;
        case TrackMode::Mute: m_.mix_.toggle(t, plugin::Track::Mute); break;
        case TrackMode::Solo: m_.mix_.toggle(t, plugin::Track::Solo); break;
        case TrackMode::Arm: m_.focusTrack(t); break;
        }
}

bool SessionWindow::mixerRow() const noexcept {
    return mixerKeys_ && padMode_ == PadMode::Clips && layout_.buttons.tracks.empty() && !gridDrums_ && !gridPatterns_ &&
           !seqGrid() && !overview() && layout_.rows - gridCellTop() > 1;
}

bool SessionWindow::quantizeCell(int t, int p) {
    if (t < 0 || t >= tracks() || p < 0 || p >= ymseq::kPatterns) return false;
    const ymseq::Project& pr = m_.extras_.seq;
    if (!pr.patterns[size_t(p)].lanes[size_t(t)]) return false;
    const ymseq::Lane& from = *pr.patterns[size_t(p)].lanes[size_t(t)];
    bool any = false;
    for (int s = 0; s < ymseq::kSteps && !any; ++s) any = from.get(ymseq::Row::CmdDelay, s) != 0;
    if (!any) return false;
    m_.seq_.pushUndoFor(p);
    m_.seq_.edit([&](plugin::NonParamState& st) {
        auto l = std::make_shared<ymseq::Lane>(*st.seq.patterns[size_t(p)].lanes[size_t(t)]);
        for (int s = 0; s < ymseq::kSteps; ++s) l->set(ymseq::Row::CmdDelay, s, 0);
        st.seq.patterns[size_t(p)].lanes[size_t(t)] = std::move(l);
    });
    return true;
}

// A pad of a clip with a button held (point 6): Shift edits the clip, Delete clears it, Duplicate copies it to
// the first empty cell below, Quantize takes the delays (Dxx) off its notes; Record on, an empty cell of the armed
// (current) track starts a clip there that the notes played record into. False: the pad does as without them.
bool SessionWindow::editPress(int t, int p) {
    using B = plugin::GridButton;
    using C = SessionGrid::Cell;
    if (btnHeld(B::Shift)) {
        m_.sequencer().editClip(t, p);
        return true;
    }
    const C k = cellOf(t, p);
    const bool clip = k != C::Empty && k != C::None;
    if (deleteHeld()) {
        if (clip) clearCell(t, p);
        refresh();
        return true;
    }
    if (btnHeld(B::Duplicate)) {
        if (clip) duplicateCell(t, p);
        refresh();
        return true;
    }
    if (btnHeld(B::Quantize)) {
        if (clip) quantizeCell(t, p);
        refresh();
        return true;
    }
    if (!clip && m_.seq_.recording() && t == m_.cur_) {
        select(t, p);
        startFixed(t, p);
        launch(t, p);
        return true;
    }
    return false;
}

// A button pressed or released.
void SessionWindow::buttonHit(const plugin::GridButtonHit& h) {
    using B = plugin::GridButton;
    btnHeld_[size_t(h.button)] = h.press;
    // Shift and Alt lit while held, the Fire's screen with ALT's knobs (E1, S3).
    // Only where it shows: a file with heldOnly, or ALT turning the knobs (review of 27/12/2026, O1).
    if ((h.button == B::Shift || h.button == B::Alt) &&
        (layout_.buttons.heldOnly || (h.button == B::Alt && cdef_ && cdef_->display && cdef_->display->screen == "fire")))
        lightGrid();
    // Projects (P-A7): held, a pad a project open; released without one, the next project; Shift +
    // Projects (Save), the current one saved.
    if (h.button == B::Projects) {
        if (h.press) {
            if (btnHeld(B::Shift) || m_.host_.shiftHeld()) {
                projectsPage_ = false;
                m_.runMidiCommand("cmd:save");
                return;
            }
            projectsPage_ = true;
            projectsUsed_ = false;
        } else if (projectsPage_) {
            projectsPage_ = false;
            if (!projectsUsed_) m_.runMidiCommand("cmd:nextProject");
        }
        lightGrid();
        return;
    }
    // A controller with a Note button of its own (cmd:modeKeys: the Launchpads): Session brings the Session in front, as
    // in Live, from the keyboard, the Piano Roll (its Sequencer button) or the Sequencer (Indus, 13/12/2026 21:38,
    // « Un clic sur le bouton Session après avoir cliqué sur le bouton Sequencer ne retourne pas le contrôleur
    // en mode Session »); held there, the overview as before.
    if (h.press && h.button == B::Session && hasModeKeys() && (noteMode_ || keysOn_ || frontWin() != FrontWin::Session)) {
        btnHeld_[size_t(h.button)] = false;
        gridMode("session");
        return;
    }
    if (h.press && h.button == B::Session && noteMode_) {  // out of Live's Note mode: the window's own grid
        gridMode("keys");
        return;
    }
    if (h.press && h.button == B::Session && keysSwitchable()) {  // the keyboard on and off
        toggleKeys();
        return;
    }
    if (!h.press) {
        if (h.button == B::Session) lightGrid();  // the overview left
        return;
    }
    if (seqGrid()) {  // the window in front's: no overview, a scene loops its entry in the Sequencer
        if (h.button == B::Session) return;  // no overview there
        // The entries along the columns: a track button (under a column) loops its entry.
        if (h.button == B::Track && seqGridWin() == SeqGridWin::Sequencer) {
            const std::vector<SeqCol> cols = seqCols();
            if (const int c = entriesFirst(cols) + h.index; c >= 0 && c < int(cols.size())) {
                const int e = cols[size_t(c)].entry;
                m_.song_.loopEntries(e, e);
                m_.arrange().refresh();
            }
            lightGrid();
            return;
        }
        // The scene buttons as the Fire's Mute/Solo (Indus, 13/12/2026 10:53, « les boutons Mute/Solo doivent
        // fonctionner avec leur fonction native »): the track of their row in the Sequencer, the current track in the
        // Piano Roll, muted or heard again; with Shift, soloed.
        if (h.button == B::Scene) {
            if (const int t = sceneTrack(h.index); t >= 0) {
                m_.mix_.toggle(t, btnHeld(B::Shift) || m_.host_.shiftHeld() ? plugin::Track::Solo : plugin::Track::Mute);
                lightGrid();
            }
            return;
        }
    }
    switch (h.button) {
    case B::Scene:
        if (mixerKeys_) {  // the mixer's modes
            static constexpr PadMode kPads[] = {PadMode::Volume, PadMode::Pan, PadMode::Sends, PadMode::Sends};
            if (h.index < 4) {
                padMode_ = padMode_ == kPads[h.index] ? PadMode::Clips : kPads[h.index];
                padFront_ = frontWin();
            }
            else if (h.index < 8) {
                padMode_ = PadMode::Clips;
                trackMode_ = TrackMode(h.index - 4);
            }
            break;
        }
        if (const int p = buttonPattern(h.index + gridCellTop()); p >= 0) {
            // A new scene as in Live: Duplicate + scene, its clips copied; Shift + scene, Capture and Insert
            // Scene, the clips playing (stopped: that scene's) copied; into the first pattern after it with no clip.
            if (btnHeld(B::Duplicate)) newScene(p, false);
            else if (btnHeld(B::Shift)) newScene(p, true);
            else ctrlScene(p);
        }
        break;
    case B::Track: trackPress(h.index); break;
    case B::Mixer:
        mixerKeys_ = !mixerKeys_;
        if (!mixerKeys_) padMode_ = PadMode::Clips;
        break;
    case B::Stop: case B::Mute: case B::Solo: case B::Arm:
        // Shift + Record Arm: Undo, Shift + Mute: Redo, as printed on the Launchpad Pro MK3 (Indus, 13/12/2026 21:40,
        // « Les boutons Undo (Shift+Record Arm) et Redo (Shift+Mute) ne fonctionnent pas »).
        if (btnHeld(B::Shift) && (h.button == B::Arm || h.button == B::Mute)) {
            m_.runMidiCommand(h.button == B::Arm ? "cmd:undo" : "cmd:redo");
            break;
        }
        trackMode_ = TrackMode(int(h.button) - int(B::Stop));
        padMode_ = PadMode::Clips;
        break;
    case B::Volume: case B::Pan: case B::Sends: {
        // Shift + Volume: the Master on the last column, or no longer (A7).
        if (h.button == B::Volume && (btnHeld(B::Shift) || m_.host_.shiftHeld())) {
            masterCol_ = !masterCol_;
            padMode_ = PadMode::Volume;
        } else {
            const PadMode m = PadMode(1 + int(h.button) - int(B::Volume));
            padMode_ = padMode_ == m ? PadMode::Clips : m;
        }
        padFront_ = frontWin();  // chosen with this window
        break;
    }
    // Device: the knobs' page as faders; again, the next page; Shift + Device (Tempo), tap tempo.
    case B::Device:
        if (btnHeld(B::Shift) || m_.host_.shiftHeld()) m_.runMidiCommand("cmd:tapTempo");
        else if (padMode_ == PadMode::Device) m_.runMidiCommand("cmd:knobPage");
        else {
            padMode_ = PadMode::Device;
            padFront_ = frontWin();
        }
        break;
    // The Rec of the window in front; Shift + Record, the clips' recording of an armed track in the
    // Session too.
    case B::Record:
        if (btnHeld(B::Shift) || m_.host_.shiftHeld()) m_.seq_.toggleRecord();
        else toggleRecFront();
        break;
    case B::StopAll: launch(-1, -1); break;
    default: break;
    }
    refresh();
    lightGrid();
}

// The lights of the buttons: the scenes as the scenes column's pads; the track buttons by the mode (Stop:
// dimmed red while the track plays, blinking while it stops; Mute: yellow when heard; Solo: blue when soloed; Arm:
// red on the current track); the mode chosen lit in its colour, the others dimmed; a button held lit.
// The track of scene button i where the Piano Roll or the Sequencer is in front: the row's in the Sequencer,
// the current one in the Piano Roll; -1 none.
int SessionWindow::sceneTrack(int i) const {
    const SeqGridWin w = seqGridWin();
    const int t = w == SeqGridWin::Sequencer                     ? trackFirst_ + i
                  : w == SeqGridWin::Tracker && !linesTrack() ? lineTrack(trackFirst_ + i)
                                                              : m_.cur_;
    return i >= 0 && i < layout_.rows - gridCellTop() && t >= 0 && t < tracks() ? t : -1;
}

std::vector<plugin::GridButtonLight> SessionWindow::buttonLights() const {
    using L = plugin::GridLight;
    using B = plugin::GridButton;
    constexpr uint8_t kRed = 1, kOrange = 2, kYellow = 4, kGreen = 6, kBlue = 10, kPurple = 12, kGrey = 16;
    const plugin::GridButtons& bt = layout_.buttons;
    std::vector<plugin::GridButtonLight> v;
    const int top = gridCellTop();
    if (seqGrid()) {  // Arrange: the track buttons the entries of the columns, the one played green
                      // (); the scenes off; Steps: none
        const SeqCol played{m_.arrange().playedEntry(), m_.arrange().playedPass()};
        const std::vector<SeqCol> cols = seqCols();
        const int n = int(cols.size());
        const bool arrange = seqGridWin() == SeqGridWin::Sequencer;
        // The scenes the Mute/Solo of their track: lit while it is heard, blue when soloed.
        for (size_t i = 0; i < bt.scenes.size(); ++i) {
            const int t = sceneTrack(int(i));
            const bool solo = t >= 0 && trackOn(t, plugin::Track::Solo);
            v.push_back({bt.scenes[i], t < 0 ? L::Off : solo || !trackOn(t, plugin::Track::Mute) ? L::Playing : L::Off,
                         solo ? kBlue : kGreen});
        }
        for (size_t i = 0; i < bt.tracks.size() && arrange; ++i) {
            const int c = entriesFirst(cols) + int(i);
            v.push_back({bt.tracks[i], c < 0 || c >= n ? L::Off : cols[size_t(c)] == played ? L::Playing : L::Clip, kGreen});
        }
    } else if (mixerKeys_) {  // the mixer's modes
        static constexpr uint8_t kTints[] = {kGreen, kOrange, kPurple, kPurple, kRed, kYellow, kBlue, kRed};
        for (size_t i = 0; i < bt.scenes.size() && i < 8; ++i) {
            const bool on = i < 4 ? padMode_ == (i == 0   ? PadMode::Volume
                                                 : i == 1 ? PadMode::Pan
                                                          : PadMode::Sends)
                                  : padMode_ == PadMode::Clips && int(trackMode_) == int(i) - 4;
            v.push_back({bt.scenes[i], on ? L::Playing : L::Clip, kTints[i]});
        }
    } else
    for (size_t i = 0; i < bt.scenes.size(); ++i) {
        const int p = buttonPattern(int(i) + top);
        v.push_back({bt.scenes[i], p >= 0 && m_.extras_.seq.used[size_t(p)] ? patternLight(p) : L::Off, kGreen});
    }
    for (size_t i = 0; i < bt.tracks.size() && seqGridWin() != SeqGridWin::Sequencer; ++i) {
        const int t = buttonTrack(int(i));
        plugin::GridButtonLight b{bt.tracks[i]};
        // Off under a track that plays nothing, as the Launch Control XL 3's (Indus, 27/12/2026 21:40).
        if (t >= 0 && m_.trackUsed(t)) switch (trackMode_) {
            case TrackMode::Stop:
                // Only a clip really playing (review of 10/12/2026, the Song played outside the session lit
                // every track's).
                if (const SessionGrid::Cell k = seq_.playing && clipOf(t) >= 0 ? cellOf(t, clipOf(t))
                                                                               : SessionGrid::Cell::Empty;
                    k == SessionGrid::Cell::Playing || k == SessionGrid::Cell::Stopping) {
                    // Red while it plays (white when it does not), blinking while it stops.
                    b.light = k == SessionGrid::Cell::Stopping ? L::Stopping : L::Playing;
                    b.tint = kRed;
                }
                break;
            case TrackMode::Mute:
                b = {bt.tracks[i], trackOn(t, plugin::Track::Mute) ? L::Off : L::Playing, kYellow};
                break;
            case TrackMode::Solo:
                b = {bt.tracks[i], trackOn(t, plugin::Track::Solo) ? L::Playing : L::Clip, kBlue};
                break;
            case TrackMode::Arm: b = {bt.tracks[i], t == m_.cur_ ? L::Playing : L::Clip, kRed}; break;
            }
        v.push_back(b);
    }
    const auto mode = [&](B b, bool on, uint8_t tint) {
        if (bt.key(b).valid()) v.push_back({bt.key(b), on ? L::Playing : L::Clip, tint});
    };
    const bool clips = padMode_ == PadMode::Clips;
    mode(B::Stop, clips && trackMode_ == TrackMode::Stop, kRed);
    mode(B::Mute, clips && trackMode_ == TrackMode::Mute, kYellow);
    mode(B::Solo, clips && trackMode_ == TrackMode::Solo, kBlue);
    mode(B::Arm, clips && trackMode_ == TrackMode::Arm, kRed);
    mode(B::Volume, padMode_ == PadMode::Volume, kGreen);
    mode(B::Pan, padMode_ == PadMode::Pan, kOrange);
    mode(B::Sends, padMode_ == PadMode::Sends, kPurple);
    mode(B::Device, padMode_ == PadMode::Device, kBlue);
    mode(B::Mixer, mixerKeys_, kGreen);
    for (const B b : {B::Shift, B::Session, B::Delete, B::Duplicate, B::Quantize, B::StopAll})
        if (b != B::Shift || !bt.heldOnly)
            mode(b, b == B::Session && keysSwitchable() ? keysOn_ : btnHeld(b), b == B::Session && keysSwitchable() ? kGreen : kGrey);
    // Shift and Alt off at rest, lit while held (the Fire's: « plus lisible »).
    for (const B b : {B::Shift, B::Alt})
        if (bt.heldOnly && bt.key(b).valid()) v.push_back({bt.key(b), btnHeld(b) ? L::Playing : L::Off, kGrey});
    mode(B::Record, recFrontOn(), kRed);
    // The transport and the frame's arrows of the controller's file map, lit as Live lights them (Indus, 11/12/2026
    // 11:40, « Le bouton play du Launchpad Pro MK3 n'est pas allumé »): Play green while playing, dimmed
    // otherwise; Stop dimmed red; Record red while recording, dimmed otherwise; an arrow dimmed where the frame can go.
    // A key already lit as a button is left to it.
    // A controller whose script lights its transport (the Fire) keeps it; its arrows are lit here all the same, off
    // where the frame cannot go, in the Session, the Piano Roll, the Sequencer and the keyboard alike (Indus,
    // 12/12/2026 16:36, « les boutons de déplacement du cadre rouge devraient être éteints quand il est
    // impossible de déplacer le cadre rouge »; 16:41: the Launchpad Pro MK3's left arrow stayed off in the Sequencer).
    const bool scripted = script_ && !script_->failed() && script_->has("on_state");
    if (const plugin::ControllerDef* def = controllerDef()) {
        for (const plugin::MidiBinding& b : def->map) {
            int n = 0;
            const int kind = plugin::midiKeyKind(b.key, n);
            if (kind != 0 && kind != 1) continue;
            const plugin::GridKey k{uint8_t(kind == 1 ? 1 : 2), uint8_t(n)};
            if (std::any_of(v.begin(), v.end(), [&](const plugin::GridButtonLight& l) { return l.key == k; }))
                continue;
            const std::string& id = b.id;
            const auto arrow = [&](int dx, int dy) {
                if (rotated_) std::swap(dx, dy);  // as the pads point
                v.push_back({k, frameCanMove(dx, dy) ? L::Clip : L::Off, kGrey});
            };
            if (id == "cmd:sessionLeft") arrow(-1, 0);
            else if (id == "cmd:sessionRight") arrow(1, 0);
            else if (id == "cmd:sessionUp") arrow(0, -1);
            else if (id == "cmd:sessionDown") arrow(0, 1);
            // The Fire's PATTERN ▲ ▼ (Indus, 20/12/2026 16:57, « reste allumé quand le cadre a atteint la limite
            // haute »): the frame's rows in the Session in front, off at its edge as the arrows; elsewhere the pattern
            // (the clip of the track in Session mode), off where there is none before or after.
            else if (id == "cmd:patternUp" || id == "cmd:patternDown") {
                const int dy = id == "cmd:patternDown" ? 1 : -1;
                const SeqWindow& sq = m_.seq_;
                const bool frame = isOpen() && gemui::FloatWindow::topmost(m_) == this && !seqGrid();
                const bool can = frame                 ? (rotated_ ? frameCanMove(dy, 0) : frameCanMove(0, dy))
                                 : sq.sessionMode()    ? sq.adjacentClip(dy) >= 0
                                 : dy < 0              ? sq.proj().current > 0
                                                       : sq.proj().current + 1 < ymseq::kPatterns;
                v.push_back({k, can ? L::Clip : L::Off, kGrey});
            }
            // The modes of the window in front: the one the grid is in lit, the others dimmed.
            else if (const std::string_view m = modeOfCommand(id); !m.empty())
                v.push_back({k, modeOn(m) ? L::Playing : L::Clip, kYellow});
            else if (id == "cmd:songMode") v.push_back({k, m_.extras_.global.songMode ? L::Playing : L::Clip, kYellow});
            else if (id == "cmd:fixedLength") v.push_back({k, fixedBars() > 0 ? L::Playing : L::Clip, kYellow});
            else if (id == "cmd:instruments") v.push_back({k, m_.instruments().isOpen() ? L::Playing : L::Clip, kYellow});
            else if (id == "cmd:mixerWindow") v.push_back({k, m_.mixer().isOpen() ? L::Playing : L::Clip, kYellow});
            else if (id == "cmd:nextProject" || id == "cmd:prevProject")  // lit when another project is open
                v.push_back({k, m_.projectCount() > 1 ? L::Clip : L::Off, kYellow});
            else if (scripted) continue;
            else if (id == "cmd:playStop") v.push_back({k, seq_.playing ? L::Playing : L::Clip, kGreen});
            else if (id == "cmd:stop") v.push_back({k, L::Clip, kRed});
            else if (id == "cmd:record") v.push_back({k, recFrontOn() ? L::Playing : L::Clip, kRed});
        }
    }
    return v;
}

// Whether the arrows can move what the grid shows: the Session's frame within the tracks and patterns; the
// Piano Roll's steps and notes, the Sequencer's entries and tracks; the keyboard's octave (up and down only).
bool SessionWindow::frameCanMove(int dx, int dy) const {
    if (drumSteps()) return dy == 0 && dx != 0 && (dx < 0 ? drumStep0_ > 0 : drumStep0_ + 32 < m_.seq_.length());
    const SeqGridWin sw = seqGridWin();
    if (sw == SeqGridWin::Keys) return dx == 0 && (dy < 0 ? m_.baseOct_ < 9 : m_.baseOct_ > 0);
    const int cols = std::max(1, gridCellCols()), rows = seqRows();
    if (sw == SeqGridWin::PianoRoll) {
        const int lo = m_.seq_.drum() ? 0 : -12 * m_.seq_.trackOct(), hi = m_.seq_.drum() ? 15 : 12 * (9 - m_.seq_.trackOct());
        if (dx) return dx < 0 ? stepFirst_ > 0 : stepFirst_ + cols < m_.seq_.length();
        return dy < 0 ? noteBase_ + rows - 1 < hi : noteBase_ > lo;
    }
    if (linesTrack()) {
        if (dx) return dx < 0 ? stepFirst_ > 0 : stepFirst_ + lineSpan() < m_.seq_.steps();
        return dy < 0 ? m_.cur_ > 0 : m_.cur_ + 1 < tracks();
    }
    if (sw == SeqGridWin::Tracker) {
        if (dx) return dx < 0 ? stepFirst_ > 0 : stepFirst_ + cols < m_.seq_.steps();
        return dy < 0 ? trackFirst_ > 0 : trackFirst_ + rows < lineTracks();
    }
    if (sw == SeqGridWin::Sequencer) {
        if (dx) return dx < 0 ? entryFirst_ > 0 : entryFirst_ + cols < int(seqCols().size());
        return dy < 0 ? trackFirst_ > 0 : trackFirst_ + rows < tracks();
    }
    const int t0 = ctrlTrack0(), p0 = ctrlPattern0();
    if (dx) return dx < 0 ? t0 > 0 : t0 + cols < columns();
    return dy < 0 ? p0 > 0 : p0 + rows < patternEnd();  // the frame's bottom down to the empty row
}

// The drum pads on the grid: from the bottom left pad, row by row upwards, as the pads of a drum machine (on
// an 8-column grid: the Chipdrums the bottom row, the Digidrums the row above); the navigation row is not one.
int SessionWindow::drumPadAt(int col, int row) const {
    if (row < gridCellTop() || col < 0 || col >= layout_.cols) return -1;
    if (drums4x4()) {
        const int up = layout_.rows - 1 - row;
        return col < 4 && up < 4 ? up * 4 + col : -1;
    }
    const int d = (layout_.rows - 1 - row) * layout_.cols + col;
    return d >= 0 && d < ymengine::kDrumPads ? d : -1;
}

bool SessionWindow::drums4x4() const {
    return gridDrums_ && layout_.cols >= 4 && layout_.rows - gridCellTop() >= 4 &&
           m_.host_.preference("drums4x4", "0") == "1";
}

bool SessionWindow::drumSteps() const { return drums4x4() && layout_.cols >= 16; }

int SessionWindow::drumStepAt(int col, int row) const {
    if (!drumSteps() || row < gridCellTop() || col < 8 || col >= 16) return -1;
    const int r = row - gridCellTop();
    return r < 4 ? drumStep0_ + r * 8 + (col - 8) : -1;
}

// A Chipdrum pad (0-7) on a Chipdrum track, a Digidrum pad (8-15) on a Digidrum track, as their hits are recorded.
bool SessionWindow::drumStepsShown() const {
    const int g = m_.generator();
    return g == int(drumPad_ < ymengine::kDrumSlots ? ymengine::Generator::Chipdrum : ymengine::Generator::Digidrum);
}

// A hit of the pad written on the step, or erased, one undo step. A drum track holds one hit a step (its row the
// instrument): another pad's hit there is replaced, as recording does.
void SessionWindow::toggleDrumStep(int step) {
    if (!drumStepsShown() || step < 0 || step >= m_.seq_.length()) return;
    const int row = drumPad_ % ymengine::kDrumSlots;
    m_.seq_.pushUndo();
    m_.seq_.editLane([&](ymseq::LaneEditor& e, ymseq::Lane& l) {
        if (e.stepBusyAt(step, row)) return e.eraseNoteAt(step, row);
        e.recordAt(step, MainWindow::kPadNote + row, padVelocity_);
        l.set(ymseq::Row::Vol, step, padVol());
        return true;
    });
    m_.seq_.refresh();
    lightGrid();
}

int SessionWindow::repeatPadAt(int col, int row) const {
    if (!drums4x4() || layout_.cols < 8 || row < gridCellTop()) return 0;
    const int up = layout_.rows - 1 - row;
    return col >= 4 && col < 8 && up < 2 ? up * 4 + (col - 4) + 1 : 0;
}

// The pads played on the MIDI thread (Indus, 12/12/2026 22:36, « Pads lus sur le fil MIDI, pas à 30 Hz : les
// notes des modes clavier et batterie partent tout de suite vers le moteur avec leur horodatage ; l'interface ne fait
// que les lumières »): the keyboard's pads (in the Tracker, the Sequencer, the Piano Roll or the Synth view) and the
// drum pads, each by the note it sends. Not while a script reads the messages first (on_midi), nor with the Latch, nor
// for a note that a button or the file's map takes before the pads: those stay the interface's, as before.
void SessionWindow::updateDirect() {
    std::array<int16_t, 128> t;
    t.fill(-1);
    const bool scriptMidi = script_ && !script_->failed() && script_->has("on_midi");
    if (!gridPort_.empty() && !scriptMidi && !m_.latch_ && testUntil_ == 0 && !check_ && gridless()) {
        // A keyboard's keys, on channel 1 only: another channel kept through the interface (review B2).
        for (int n = 0; n < 128; ++n) t[size_t(n)] = int16_t(0x500 | n);
    } else if (!gridPort_.empty() && !scriptMidi && !m_.latch_ && testUntil_ == 0 && !check_) {
        // A chord's pad plays several notes: through the window, not the port's table.
        // The faders over the keyboard or the drums: the pads through the window.
        const bool faders = padMode_ != PadMode::Clips || scalePage_ || projectsPage_;  // those pages too
        const bool keys = seqGridWin() == SeqGridWin::Keys && !chords() && !faders, drums = gridDrums_ && !faders;
        const int top = gridCellTop(), cols = gridCellCols();
        for (int r = top; r < layout_.rows && (keys || drums); ++r)
            for (int c = 0; c < layout_.cols; ++c) {
                const int note = layout_.noteOf(c, r);
                if (note < 0 || note > 127) continue;
                if (keys) {
                    const int n = c < cols ? keysNote(c, r) : -1;
                    if (n >= 0 && n <= 127 && (m_.drumTrack() || (n >= 23 && n <= 120)))  // B0 to C9 (press)
                        t[size_t(note)] = int16_t(0x100 | n);
                } else if (const int d = drumPadAt(c, r); d >= 0) {
                    t[size_t(note)] = int16_t(0x200 | d);
                }
            }
    }
    if (!gridPort_.empty()) {
        const auto drop = [&](const plugin::GridKey& k) {
            if (k.kind == 1) t[size_t(k.number & 0x7F)] = -1;
        };
        for (const plugin::GridKey& k : layout_.buttons.scenes) drop(k);
        for (const plugin::GridKey& k : layout_.buttons.tracks) drop(k);
        for (const plugin::GridKey& k : layout_.buttons.keys) drop(k);
        if (cdef_)
            for (const plugin::MidiBinding& b : cdef_->map) {
                int n = 0;
                if (plugin::midiKeyKind(b.key, n) == 1 && n >= 0 && n < 128) t[size_t(n)] = -1;
            }
        if (keyRole_)  // a keyboard given a window: the notes of the MIDI map through it
            for (const plugin::MidiBinding& b : m_.midiActive_) {
                int n = 0;
                if (plugin::midiKeyKind(b.key, n) == 1 && n >= 0 && n < 128) t[size_t(n)] = -1;
            }
    }
    if (directSent_ && t == direct_) return;
    direct_ = t;
    directSent_ = true;
    m_.host_.setGridDirect(t);
}

// A pad already played on the MIDI thread: its note held or let go, its drum pad lit, as padPress and
// padRelease do, the sound aside.
void SessionWindow::directPlayed(const std::vector<uint8_t>& msg, int played) {
    if (gridless()) {  // a keyboard's key
        const bool on = msg.size() >= 3 && (msg[0] & 0xF0) == 0x90 && msg[2] > 0;
        const int was = std::exchange(m_.noteTo_, noteTarget());  // a keyboard given a window
        if (on) m_.press(played & 0xFF, std::clamp(msg[2] & 0x7F, 1, 127), false, true);
        else m_.release(played & 0xFF, true);
        m_.noteTo_ = was;
        return;
    }
    int col = 0, row = 0;
    const bool press = plugin::gridDecode(layout_, msg.data(), msg.size(), col, row);
    if (!press && !plugin::gridDecodeOff(layout_, msg.data(), msg.size(), col, row)) return;
    const size_t i = size_t(row * layout_.cols + col);
    const int target = played & 0xFF, velocity = std::clamp(msg.size() >= 3 ? msg[2] & 0x7F : 100, 1, 127);
    held_.resize(size_t(layout_.pads()));
    if (i < held_.size()) held_[i] = press;
    updateView();
    if (played & 0x200) {  // a drum pad
        // Its steps shown from now on, as a press read here (review of 27/12/2026).
        if (const int d = drumPadAt(col, row); press && d >= 0 && drumSteps() && d != drumPad_) {
            drumPad_ = d;
            lightGrid();
        }
        m_.padHit(target, press, press ? plugin::curvedVelocity(m_.values_, velocity) : 0);
        refresh();
        return;
    }
    keysHeld_.resize(size_t(layout_.pads()), -1);
    if (press) {
        if (i < keysHeld_.size()) {
            if (keysHeld_[i] >= 0 && keysHeld_[i] != target) m_.release(keysHeld_[i]);
            keysHeld_[i] = target;
        }
        m_.press(target, velocity, false, true);
    } else {
        if (i < keysHeld_.size() && keysHeld_[i] == target) keysHeld_[i] = -1;
        m_.release(target, true);
    }
    lightGrid();
}

// Every pad and button off, the map's keys lit by buttonLights too.
std::vector<plugin::GridMessage> SessionWindow::gridAllOff() {
    std::vector<plugin::GridMessage> out;
    if (cdef_ && cdef_->display && cdef_->display->screen == "fire") {  // its screen cleared
        out.push_back(fireScreenMessage({}));
        oled_.clear();  // drawn again when it comes back
    }
    if (!gridless())  // no pads to a keyboard's port
        for (auto& m : plugin::gridOff(layout_)) out.push_back(std::move(m));
    if (litButtons_) {
        std::vector<plugin::GridButtonLight> off;
        for (const auto& b : *litButtons_) off.push_back({b.key});
        for (auto& m : plugin::gridButtonRender(layout_, off, false, nullptr, false)) out.push_back(std::move(m));
    }
    return out;
}

void SessionWindow::lightGrid() {
    // Another window in front: the faders left, its own grid shown (Indus, 16/12/2026 05:10).
    if (const FrontWin f = frontWin(); f != padFront_) {
        padFront_ = f;
        if (padMode_ != PadMode::Clips && padMode_ != PadMode::Device) padMode_ = PadMode::Clips;
    }
    syncRotation();
    clampSeqView();
    // The drum pad's steps on a page that still exists, the pattern shorter (review of 27/12/2026).
    if (drumStep0_ > 0 && drumStep0_ >= m_.seq_.length()) drumStep0_ = std::max(0, (m_.seq_.length() - 1) / 32 * 32);
    if (!extraNow_) updateSeqFrame(false);  // the frame of the Piano Roll or the Sequencer follows the window in front
    updateDirect();
    if (gridPort_.empty()) return;
    sendScreen();  // what the window in front, the track or the pattern changed on the Fire's OLED
    plugin::GridLights now;
    plugin::GridTints tints;
    std::vector<plugin::GridButtonLight> buttons;
    {
        const TrackerGridOnce once(*this);
        if (!gridless()) {  // a controller without a grid: only the keys of its map
            now = gridLights();
            tints = gridTints();
        }
        buttons = buttonLights();  // the map's transport keys too, without buttons
    }
    // Test the lights: every pad and button lit, a track colour a column.
    if (testUntil_ > 0) {
        using L = plugin::GridLight;
        for (size_t i = 0; i < now.size(); ++i) {
            now[i] = L::Clip;
            if (i < tints.size()) tints[i] = uint8_t(1 + int(i) % std::max(1, layout_.cols) % 16);
        }
        buttons.clear();
        const plugin::GridButtons& bt = layout_.buttons;
        uint8_t c = 1;
        const auto lit = [&](plugin::GridKey k) {
            if (!k.valid()) return;
            buttons.push_back({k, L::Clip, c});
            c = uint8_t(c % 16 + 1);
        };
        for (const plugin::GridKey& k : bt.scenes) lit(k);
        for (const plugin::GridKey& k : bt.tracks) lit(k);
        for (size_t b = size_t(plugin::GridButton::Stop); b < size_t(plugin::GridButton::Count); ++b)
            lit(bt.key(plugin::GridButton(b)));
    }
    // The check assistant: only the pad or the button to press, green; nothing while learning.
    if (check_ && !extraNow_) {
        std::fill(now.begin(), now.end(), plugin::GridLight::Off);
        std::fill(tints.begin(), tints.end(), uint8_t(0));
        buttons.clear();
        if (!check_->learn && check_->at < check_->targets.size()) {
            const CheckTarget& c = check_->targets[check_->at];
            if (c.col >= 0) {
                const size_t i = size_t(c.row * layout_.cols + c.col);
                if (i < now.size()) now[i] = plugin::GridLight::Playing;
            } else {
                buttons.push_back({c.key, plugin::GridLight::Playing, 0});
            }
        }
    }
    const bool changed = !lit_ || *lit_ != now || !litTints_ || *litTints_ != tints;
    // A script's on_lights lights the pads itself, otherwise the file's (or the default) colours.
    if (script_ && !script_->failed() && script_->has("on_lights")) {
        // The check's last button put out before the script lights again.
        if (!check_ && litButtons_) {
            for (const auto& msg : plugin::gridButtonRender(layout_, {}, blinkOn_, &*litButtons_, litBlink_))
                m_.host_.sendGrid(msg);
            litButtons_.reset();
        }
        if (changed || litBlink_ != blinkOn_ || litPulse_ != pulse_) {
            const ScriptCall call(*this);
            script_->onLights(now, tints, layout_.rows, layout_.cols, blinkOn_, pulse_);
        }
        if (script_ && script_->failed()) scriptFailed();
        // The check's button lit even so (Indus's check of the Exquis, 14/12/2026 02:35): the script lights
        // the pads only, its scenes, tracks and Stop all stayed dark.
        if (check_ && !extraNow_) {
            for (const auto& msg : plugin::gridButtonRender(layout_, buttons, blinkOn_,
                                                            litButtons_ ? &*litButtons_ : nullptr, litBlink_))
                m_.host_.sendGrid(msg);
            litButtons_ = std::move(buttons);
        }
    } else
    {
        for (const auto& msg : plugin::gridBatch(layout_, plugin::gridRender(layout_, now, blinkOn_, lit_ ? &*lit_ : nullptr,
                                                                             litBlink_, &tints,
                                                                             litTints_ ? &*litTints_ : nullptr, pulse_,
                                                                             litPulse_)))
            m_.host_.sendGrid(msg);  // the RGB colours in one SysEx where the file says so
        // The buttons around it, and the map's transport keys.
        if (!buttons.empty() || litButtons_) {
            for (const auto& msg : plugin::gridButtonRender(layout_, buttons, blinkOn_,
                                                            litButtons_ ? &*litButtons_ : nullptr, litBlink_))
                m_.host_.sendGrid(msg);
            litButtons_ = std::move(buttons);
        }
    }
    lit_ = now;
    litTints_ = tints;
    litBlink_ = blinkOn_;
    litPulse_ = pulse_;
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
    m_.host_.setPreference("grid:" + gridPort_, std::to_string(phys_.rows) + "," + std::to_string(phys_.cols) +
                                                     "," + std::to_string(phys_.firstNote) + "," +
                                                     std::to_string((gridScenes_ ? 1 : 0) | (gridNav_ ? 2 : 0) | (gridPatterns_ ? 4 : 0) |
                                                                    (gridDrums_ ? 8 : 0)));
}

void SessionWindow::setLayout(const plugin::GridLayout& g) {
    releaseDrumPads();
    if (!gridPort_.empty())
        for (const auto& msg : gridAllOff()) m_.host_.sendGrid(msg);
    setPhys(g.clamped());
    held_.clear();
    saveLayout();
    lit_.reset();
    litButtons_.reset();
    refresh();
}

// ------------------------------------------------------------------- the pads turned a quarter

void SessionWindow::setPhys(const plugin::GridLayout& g) {
    phys_ = g;
    layout_ = g;
    rotated_ = false;  // turned again by syncRotation at the next lights
}

namespace {
// "ctrlOrient:<port>" = "<session horizontal>,<tracker vertical>"; -1 a field not set (its default).
std::pair<int, int> orientPref(const Host& h, const std::string& port) {
    int a = -1, b = -1;
    std::sscanf(h.preference("ctrlOrient:" + port, "").c_str(), "%d,%d", &a, &b);
    return {a, b};
}
}  // namespace

// As the window by default (Indus, 22/12/2026 23:36, « en layout horizontal, le [Launchpad Pro] 3 reste en
// vertical »): the pads turn with the window's Layout unless the controller's own setting says otherwise.
int SessionWindow::sessionOrient() const {
    return gridPort_.empty() ? -1 : std::clamp(orientPref(m_.host_, gridPort_).first, -1, 1);
}

bool SessionWindow::sessionHorizontal() const {
    if (gridPort_.empty()) return false;
    const int v = sessionOrient();
    return v < 0 ? grid_.horizontal() : v == 1;
}

bool SessionWindow::trackerVertical() const {
    if (gridPort_.empty()) return false;
    const int v = orientPref(m_.host_, gridPort_).second;
    return v < 0 ? phys_.rows >= 8 : v == 1;  // the Fire's 4 rows keep their 16 lines across
}

void SessionWindow::setOrientation(int session, bool trackerVertical) {
    if (gridPort_.empty()) return;
    m_.host_.setPreference("ctrlOrient:" + gridPort_,
                           std::to_string(std::clamp(session, -1, 1)) + "," + (trackerVertical ? "1" : "0"));
    lightGrid();
}

bool SessionWindow::orientable() const {
    return !gridPort_.empty() && !gridless() && !(gridNav_ && !phys_.buttons.any() && phys_.rows > 1);
}

bool SessionWindow::wantRotated() const {
    // Never while the pads are checked or learnt, on the drums, the patterns, the scales or the projects.
    if (!orientable() || check_ || gridDrums_ || gridPatterns_ || scalePage_ || projectsPage_) return false;
    if (seqGrid()) return seqGridWin() == SeqGridWin::Tracker && !phys_.linesTrack && trackerVertical();
    return sessionHorizontal();
}

void SessionWindow::syncRotation() {
    const bool r = wantRotated();
    if (r == rotated_) return;
    releaseDrumPads();
    rotated_ = r;
    layout_ = r ? phys_.transposed() : phys_;
    held_.clear();
    lit_.reset();  // every pad and button lit again, each where it now is
    litButtons_.reset();
    litTints_.reset();
}

void SessionWindow::setControllerOptions(bool scenes, bool nav) {
    gridScenes_ = scenes;
    gridNav_ = nav;
    saveLayout();
    lit_.reset();
    litButtons_.reset();
    refresh();
}

// Opens a MIDI port as the grid controller ("" closes it), with the layout kept for it; false if it cannot be opened.
bool SessionWindow::openController(const std::string& port) {
    // A port another controller has is taken from it.
    if (!extraNow_ && !port.empty())
        for (const auto& c : extras_)
            if (c->gridPort == port) {
                closeExtra(port);
                break;
            }
    releaseDrumPads();
    if (!gridPort_.empty())
        for (const auto& msg : gridAllOff()) m_.host_.sendGrid(msg);
    if (!gridPort_.empty()) stopController();
    gridPort_.clear();
    btnHeld_.fill(false);  // a button held as the port changes is let go (review of 10/12/2026)
    lit_.reset();
    litButtons_.reset();
    litTints_.reset();
    if (!m_.host_.openGridPort(port) || port.empty()) {
        m_.host_.openGridPort("");
        refresh();
        return port.empty();
    }
    gridPort_ = port;
    setPhys(layoutOf(port, gridScenes_, gridNav_, gridPatterns_));
    {  // the pads on the drums: option 8
        int r = 0, c = 0, n = 0, o = 0;
        gridDrums_ = std::sscanf(m_.host_.preference("grid:" + port, "").c_str(), "%d,%d,%d,%d", &r, &c, &n, &o) == 4 &&
                     (o & 8) && !gridPatterns_;
    }
    keysOn_ = m_.host_.preference("gridKeys", "0") == "1";  // the keyboard on the grid
    oled_.clear();  // a Fire plugged in again: its screen drawn again (review of #79)
    startController();
    refresh();  // all the lights
    return true;
}

// ------------------------------------------------------------------------- several controllers at once

void SessionWindow::swapCtl(Ctl& c) {
    using std::swap;
    swap(gridPort_, c.gridPort);
    swap(layout_, c.layout);
    swap(phys_, c.phys);
    swap(rotated_, c.rotated);
    swap(gridScenes_, c.gridScenes);
    swap(gridNav_, c.gridNav);
    swap(gridPatterns_, c.gridPatterns);
    swap(gridDrums_, c.gridDrums);
    swap(padVelocity_, c.padVelocity);
    swap(lit_, c.lit);
    swap(litBlink_, c.litBlink);
    swap(padMode_, c.padMode);
    swap(trackMode_, c.trackMode);
    swap(btnHeld_, c.btnHeld);
    swap(litButtons_, c.litButtons);
    swap(litPulse_, c.litPulse);
    swap(clockAt_, c.clockAt);
    swap(cdef_, c.cdef);
    swap(link_, c.link);
    swap(script_, c.script);
    swap(ctrlFollow_, c.ctrlFollow);
    swap(ctrlDecoder_, c.ctrlDecoder);
    swap(litTints_, c.litTints);
    swap(statePlaying_, c.statePlaying);
    swap(stateRec_, c.stateRec);
    swap(statePattern_, c.statePattern);
    swap(stateTrack_, c.stateTrack);
    swap(stateDirty_, c.stateDirty);
    swap(relight_, c.relight);
    swap(testUntil_, c.testUntil);
    swap(held_, c.held);
    swap(keysOn_, c.keysOn);
    swap(noteMode_, c.noteMode);
    swap(chordMode_, c.chordMode);
    swap(masterCol_, c.masterCol);
    swap(padFront_, c.padFront);
    swap(chordHeld_, c.chordHeld);
    swap(mixerKeys_, c.mixerKeys);
    swap(screenRole_, c.screen);
    swap(keyRole_, c.keyboard);
    swap(keysHeld_, c.keysHeld);
    swap(direct_, c.direct);
    swap(directSent_, c.directSent);
    swap(stepFirst_, c.stepFirst);
    swap(noteBase_, c.noteBase);
    swap(entryFirst_, c.entryFirst);
    swap(oled_, c.oled);
    swap(oledName_, c.oledName);
    swap(oledValue_, c.oledValue);
    swap(trackFirst_, c.trackFirst);
    swap(trkFirst_, c.trkFirst);
    swap(trkScene_, c.trkScene);
    swap(frameCol_, c.frameCol);
    swap(frameRow_, c.frameRow);
    swap(stepHold_, c.stepHold);  // B2
    swap(scalePage_, c.scalePage);
    swap(projectsPage_, c.projectsPage);
    swap(projectsUsed_, c.projectsUsed);
    swap(oledPending_, c.oledPending);
    swap(oledAt_, c.oledAt);
    swap(oledShownAt_, c.oledShownAt);
    swap(knobsTouched_, c.knobsTouched);
    swap(drumPad_, c.drumPad);
    swap(drumStep0_, c.drumStep0);
    swap(ccSeen_, c.ccSeen);
    swap(ccKnob_, c.ccKnob);
    swap(ctrlLog_, c.ctrlLog);  // its own log
}

// Runs f with extra controller i swapped in and its port selected on the host; the first one back after.
template <class F> void SessionWindow::withCtl(size_t i, F&& f) {
    if (i >= extras_.size() || extraNow_) return;
    Ctl& c = *extras_[i];
    // The second of two grids joined: the first's frame, shifted by its columns; where it moves it, both go.
    const bool joined = int(i) == joinedExtra_;
    const int col = frameCol_, row = frameRow_, w = std::max(1, gridCellCols()), wasW = joinW_;
    swapCtl(c);
    if (joined) {
        frameCol_ = col;
        frameRow_ = row;
        joinShift_ = w;
    }
    joinW_ = 0;
    extraNow_ = true;
    m_.host_.selectGrid(c.id);
    f();
    if (!gridPort_.empty()) c.frame = ctrlFrame();
    m_.host_.selectGrid(0);
    extraNow_ = false;
    const int nowCol = frameCol_, nowRow = frameRow_;
    joinShift_ = 0;
    joinW_ = wasW;
    swapCtl(c);
    if (joined) {
        frameCol_ = nowCol;
        frameRow_ = nowRow;
    }
}

// The first extra controller of the same file and size as the first one, joined to it when the option is on.
void SessionWindow::updateJoin() {
    const int was = joinedExtra_;
    joinedExtra_ = -1;
    joinW_ = 0;
    if (m_.host_.preference("ctrlJoin", "1") == "1" && cdef_ && cdef_->grid && !extraNow_)
        for (size_t i = 0; i < extras_.size(); ++i) {
            const Ctl& c = *extras_[i];
            if (c.cdef && c.cdef->grid && c.cdef->id == cdef_->id && c.layout.rows == layout_.rows &&
                c.layout.cols == layout_.cols && !c.gridPatterns && !c.gridDrums) {
                joinedExtra_ = int(i);
                joinW_ = std::max(1, c.layout.cols - (c.gridScenes && c.layout.buttons.scenes.empty() && c.layout.cols > 1 ? 1 : 0));
                break;
            }
        }
    if (was != joinedExtra_) {  // the lights where the frames are now
        relight_ = true;
        for (auto& c : extras_) c->relight = true;
        updateView();
    }
}

const plugin::ControllerDef* SessionWindow::extraDef(const std::string& port) const {
    for (const auto& c : extras_)
        if (c->gridPort == port) return c->cdef ? &*c->cdef : nullptr;
    return nullptr;
}

// The ports of the role Controller (preference "ctrlPorts"): not the screens nor the keyboards.
std::vector<std::string> SessionWindow::extraPorts() const {
    std::vector<std::string> v;
    for (const auto& c : extras_)
        if (!c->screen && !c->keyboard) v.push_back(c->gridPort);
    return v;
}

bool SessionWindow::isController(const std::string& port) const {
    if (port.empty()) return false;
    if (port == gridPort_) return true;
    for (const auto& c : extras_)
        if (c->gridPort == port) return true;
    return false;
}

std::vector<SessionWindow::InUse> SessionWindow::controllersInUse() const {
    std::vector<InUse> out;
    if (extraNow_) return out;  // an extra's members swapped in: asked again after its tick
    const auto add = [&out](const std::string& port, const std::optional<plugin::ControllerDef>& d) {
        if (port.empty()) return;
        InUse u{port, {}, nullptr};
        if (d) {
            u.name = d->vendor.empty() ? d->name : d->vendor + " " + d->name;
            if (!d->map.empty()) u.map = &d->map;
        }
        out.push_back(std::move(u));
    };
    add(gridPort_, cdef_);
    for (const auto& c : extras_) add(c->gridPort, c->cdef);
    return out;
}

bool SessionWindow::isScreen(const std::string& port) const {
    for (const auto& c : extras_)
        if (c->gridPort == port) return c->screen;
    return false;
}

bool SessionWindow::isKeyboard(const std::string& port) const {
    for (const auto& c : extras_)
        if (c->gridPort == port) return c->keyboard;
    return false;
}

bool SessionWindow::openScreen(const std::string& port) { return openOwn(port, true, false); }

bool SessionWindow::openOwn(const std::string& port, bool screen, bool keyboard) {
    if (port.empty() || isController(port) || extras_.size() >= 15 || extraNow_) return false;
    extras_.push_back(std::make_unique<Ctl>());
    extras_.back()->id = ++ctlIds_;
    extras_.back()->screen = screen;
    extras_.back()->keyboard = keyboard;
    bool ok = false;
    withCtl(extras_.size() - 1, [&] { ok = openController(port); });
    if (!ok) extras_.pop_back();
    updateView();
    return ok;
}

std::vector<std::string> SessionWindow::settablePorts() const {
    std::vector<std::string> out;
    if (!gridPort_.empty()) out.push_back(gridPort_);
    for (const auto& c : extras_)
        if (!c->gridPort.empty() && !c->keyboard && !c->screen) out.push_back(c->gridPort);
    return out;
}

void SessionWindow::asController(const std::string& port, const std::function<void()>& f) {
    if (!extraNow_ && !port.empty() && port != gridPort_)
        for (size_t i = 0; i < extras_.size(); ++i)
            if (extras_[i]->gridPort == port) return withCtl(i, f);
    f();
}

bool SessionWindow::openExtra(const std::string& port) {
    if (port.empty() || isController(port) || extras_.size() >= 15 || extraNow_) return false;
    extras_.push_back(std::make_unique<Ctl>());
    extras_.back()->id = ++ctlIds_;
    bool ok = false;
    withCtl(extras_.size() - 1, [&] { ok = openController(port); });  // closes the host's port when it fails
    if (!ok) extras_.pop_back();
    updateView();
    return ok;
}

// Closed: its keys released, its lights off, its script stopped, its port closed.
void SessionWindow::closeExtra(const std::string& port) {
    for (size_t i = 0; i < extras_.size(); ++i) {
        if (extras_[i]->gridPort != port) continue;
        withCtl(i, [&] { openController(""); });
        extras_.erase(extras_.begin() + std::ptrdiff_t(i));
        updateView();
        return;
    }
}

// The ports given the role Controller beside the first (preference "ctrlPorts"), opened when they are there, closed
// when they go; looked at with the first one, once a second.
void SessionWindow::syncExtras() {
    std::vector<std::string> want;
    {
        const std::string v = m_.host_.preference("ctrlPorts", "");
        size_t a = 0;
        while (a < v.size()) {
            size_t b = v.find('\n', a);
            if (b == std::string::npos) b = v.size();
            if (b > a && v.compare(a, b - a, gridPort_) != 0) want.push_back(v.substr(a, b - a));
            a = b + 1;
        }
    }
    const auto ports = m_.host_.gridPorts();
    const auto there = [&](const std::string& p) { return std::find(ports.begin(), ports.end(), p) != ports.end(); };
    // The screens: every port present whose file says "screen", unless it has another role or Off.
    // In the standalone application only (review): in a host, the DAW's own script may hold the DAW port.
    std::vector<std::string> screens;
    const auto all = m_.host_.standalone() ? m_.host_.allGridPorts() : std::vector<std::string>{};
    for (const std::string& p : all) {
        if (p == gridPort_ || std::find(want.begin(), want.end(), p) != want.end()) continue;
        if (m_.host_.preference("ctrlScreen:" + p, "") == "0" || m_.surface_.port() == p || m_.surface_.choice() == p ||
            m_.surfaceXt_.port() == p || m_.surfaceXt_.choice() == p) continue;
        const plugin::ControllerDef* d = fileForPort(p);
        if (d && d->screen) screens.push_back(p);
    }
    const auto listed = [](const std::vector<std::string>& v, const std::string& p) {
        return std::find(v.begin(), v.end(), p) != v.end();
    };
    // The keyboards given a window: the other ports there with a window of their own.
    // In the standalone application only (review): in a host, the DAW gives the keyboard to the track too.
    std::vector<std::string> keys;
    for (const std::string& p : m_.host_.standalone() ? ports : std::vector<std::string>{})
        if (p != gridPort_ && !listed(want, p) && !listed(screens, p) && !dedication(p).empty() &&
            m_.surface_.port() != p && m_.surface_.choice() != p && m_.surfaceXt_.port() != p &&
            m_.surfaceXt_.choice() != p)
            keys.push_back(p);
    std::vector<std::string> open;
    for (const auto& c : extras_) open.push_back(c->gridPort);
    for (const std::string& p : open) {
        const bool screen = isScreen(p), key = isKeyboard(p);
        if (screen   ? !listed(all, p) || !listed(screens, p)
            : key    ? !there(p) || !listed(keys, p)
                     : !there(p) || !listed(want, p))
            closeExtra(p);
    }
    for (const std::string& p : want)
        if (there(p) && !isController(p)) openExtra(p);
    for (const std::string& p : screens)
        if (!isController(p)) openScreen(p);
    for (const std::string& p : keys)
        if (!isController(p)) openOwn(p, false, true);
}

int SessionWindow::noteTarget() const {
    if (!keyRole_) return 0;
    switch (dedicatedWin()) {
    case FrontWin::Tracker: return 1;
    case FrontWin::PianoRoll: return 2;
    case FrontWin::None: return onMain(gridPort_) ? 3 : 0;
    default: return 3;
    }
}

// The cells of the controller swapped in on the screen, as its frame covers them.
std::array<int, 4> SessionWindow::ctrlFrame() const {
    const int top = gridCellTop(), cols = gridCellCols(), n = columns();
    const int c0 = frameCol() + joinShift_, r0 = frameRow();
    return {c0, r0, std::clamp(std::min(cols, n - ctrlTrack0()), 0, std::max(0, cols_ - c0)),
            std::clamp(layout_.rows - top, 0, rows_ - r0)};
}

void SessionWindow::knobsChanged() {
    const auto resend = [this] {
        for (plugin::MidiFollow& f : ctrlFollow_) f.sent = -1;
    };
    resend();
    for (size_t i = 0; i < extras_.size(); ++i) withCtl(i, resend);
}

void SessionWindow::showParam(const std::string& name, const std::string& value) {
    const auto one = [&] {
        if (gridPort_.empty()) return;
        if (cdef_ && cdef_->display) {
            const plugin::ControllerDef::Display& d = *cdef_->display;
            if (!d.screen.empty()) {  // the Fire's OLED
                oledName_ = name;
                oledValue_ = value;
                oledShownAt_ = m_.nowMs_;
                sendScreen();
            }
            if (!d.name.empty()) m_.host_.sendGrid(plugin::displayMessage(d.name, name, d.width));
            if (!d.value.empty()) m_.host_.sendGrid(plugin::displayMessage(d.value, value, d.width));
        }
        // Not from inside a script's own call (a page it chose): on_param would call it again.
        if (script_ && !script_->failed() && scriptDepth_ == 0) {
            const ScriptCall call(*this);
            script_->onParam(name, value);
        }
        if (script_ && script_->failed()) scriptFailed();
    };
    one();
    for (size_t i = 0; i < extras_.size(); ++i) withCtl(i, one);
}

// A message of a controller without a grid that neither its script nor its map took: played as a keyboard's (its
// notes, pitch bend, pressure, the controls not learned), on the track played from the keyboard.
void SessionWindow::passThrough(const std::vector<uint8_t>& msg) {
    if (msg.empty() || msg[0] >= 0xF0 || msg.size() > 3) return;
    const int st = msg[0] & 0xF0;
    const int d1 = msg.size() > 1 ? msg[1] & 0x7F : 0, d2 = msg.size() > 2 ? msg[2] & 0x7F : 0;
    // To the engine as from a MIDI input, the channel kept (Indus, 14/12/2026 01:30, « Quelque soit ce qui
    // est défini dans MPE Slide, c'est toujours le Pitch qui est modifié »: on channel 1 as the screen's, the MPE
    // members' notes, bends and CC74 were not theirs); the keys lit and recorded as the screen's.
    // With Latch on, the notes as the screen's (the Latch holds them).
    const bool note = st == 0x90 || st == 0x80;
    if (note && m_.latch_) {
        if (st == 0x90 && d2 > 0) m_.press(d1, d2, false);
        else m_.release(d1);
        return;
    }
    if (note || st == 0xA0 || st == 0xB0 || st == 0xD0 || st == 0xE0)
        m_.host_.controllerMidi(msg[0], uint8_t(d1), uint8_t(d2));
    if (st == 0xE0 || (st == 0xB0 && d1 == 1)) m_.followWheel({msg[0], uint8_t(d1), uint8_t(d2)});
    const int was = std::exchange(m_.noteTo_, noteTarget());  // a keyboard given a window
    if (st == 0x90 && d2 > 0) m_.press(d1, d2, false, true);
    else if (note) m_.release(d1, true);
    m_.noteTo_ = was;
}

// ------------------------------------------------------------------------------------------- controller files

// What a controller's script acts on (plugincore/ControllerScript.h): the Session, the main window's controls, the
// transport, the grid port.
class ControllerLink : public plugin::ControllerApi {
public:
    explicit ControllerLink(SessionWindow& s) : s_(s), m_(s.m_) {}
    void send(const std::vector<uint8_t>& message) override { m_.host_.sendGrid(message); }
    void keyboard(const std::vector<uint8_t>& message) override { s_.passThrough(message); }
    std::optional<double> get(const std::string& id) override {
        // The Mixer's levels, pans and sends from the parameters while it is closed: a relative
        // knob turns from the value heard, not from a slider not kept up to date.
        if (const std::string r = s_.resolvedId(id);
            r.compare(0, 6, "mixFad") == 0 || r.compare(0, 6, "mixPan") == 0 || r.compare(0, 7, "mixSend") == 0)
            if (const double v = s_.mixValue(r); v >= 0) return v;
        gemui::Widget* w = m_.findById(id);
        if (auto* sl = dynamic_cast<gemui::Slider*>(w); sl && sl->max() != sl->min())
            return (sl->value() - sl->min()) / (sl->max() - sl->min());
        if (auto* b = dynamic_cast<gemui::Button*>(w)) return b->on() ? 1.0 : 0.0;
        return std::nullopt;
    }
    bool set(const std::string& id, double v) override {
        // The Mixer's levels, pans and sends as parameters, the Mixer open or not (a closed Mixer's sliders
        // have no range of their own,); recorded while Rec plays.
        if (const std::string r = s_.resolvedId(id);
            std::isfinite(v) && (r.compare(0, 6, "mixFad") == 0 || r.compare(0, 6, "mixPan") == 0 ||
                                 r.compare(0, 7, "mixSend") == 0)) {
            if (const int p = s_.mixSet(r, v); p >= 0) m_.recordMove(p, m_.values_[size_t(p)]);
            return true;
        }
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
    void record() override { m_.sessionWindow().toggleRecFront(); }
    bool playing() override { return m_.seq_.playing(); }
    bool recording() override { return m_.sessionWindow().recFrontOn(); }
    bool metronome() override { return m_.seq_.metronome(); }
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
    std::string patternName(int p) override { return p >= 0 && p < ymseq::kPatterns ? patternLabel(p) : std::string(); }
    bool patternUsed(int p) override { return m_.patternOccupied(p); }
    std::string trackName(int t) override { return t >= 0 && t < s_.tracks() ? m_.trackName(t) : std::string(); }
    bool trackUsed(int t) override { return t >= 0 && t < s_.tracks() && m_.trackUsed(t); }
    void launch(int track, int row) override {
        if (track >= 0 && track < s_.tracks() && row >= 0 && row < ymseq::kPatterns) s_.launchCell(track, row);
    }
    void stopTrack(int track) override {
        if (track == -1) s_.launch(-1, -1);  // every track: Stop all
        else if (track >= 0 && track < s_.tracks()) s_.launch(track, -1);
    }
    void scene(int row) override {
        s_.ctrlScene(row);
    }
    int playingClip(int track) override {
        if (track < 0 || track >= s_.tracks() || !s_.seq_.playing) return -1;
        return s_.clipOf(track);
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
    void padPress(int col, int row, int velocity) override {
        s_.padVelocity_ = velocity;  // a press of the script's: its own velocity, not the last pad's (review)
        s_.padPress(col, row);
    }
    void padRelease(int col, int row) override { s_.padRelease(col, row); }
    void refreshLights() override { s_.relight_ = true; }
    double volume(int t) override { return std::max(0.0, s_.mixValue("mixFad" + std::to_string(t))); }
    void setVolume(int t, double v) override {
        if (std::isfinite(v)) s_.mixSet("mixFad" + std::to_string(t), v);
    }
    // From the parameters, as the Mixer's M and S do, open or closed (Indus, 13/12/2026 23:48, « Les boutons
    // Mutes et Solo des pistes n'ont aucune action »: the Mixer's buttons, not kept up to date while it is closed).
    bool mute(int t) override { return s_.trackOn(t, plugin::Track::Mute); }
    void setMute(int t, bool on) override {
        if (t >= 0 && t < s_.tracks() && mute(t) != on) s_.pressMs(t, plugin::Track::Mute);
    }
    bool solo(int t) override { return s_.trackOn(t, plugin::Track::Solo); }
    void setSolo(int t, bool on) override {
        if (t >= 0 && t < s_.tracks() && solo(t) != on) s_.pressMs(t, plugin::Track::Solo);
    }
    std::array<int, 4> frame() override {
        if (s_.seqGrid() && s_.seqGridWin() != SessionWindow::SeqGridWin::Keys) {
            const SessionWindow::SeqFrame f = s_.seqFrameNow();
            return {f.col0, f.row0, f.cols, f.rows};
        }
        return {s_.ctrlTrack0(), s_.ctrlPattern0(), s_.gridCellCols(), std::max(0, s_.layout_.rows - s_.gridCellTop())};
    }
    bool frameCanMove(int dx, int dy) override { return s_.frameCanMove(dx, dy); }
    void placeFrame(int col, int row) override {
        if (s_.seqGrid()) return;
        s_.placeFrame(std::clamp(col, 0, std::max(0, s_.columns() - 1)), std::clamp(row, 0, ymseq::kPatterns - 1));
        s_.lightGrid();
    }
    bool hold(const std::string& button, bool on) override { return s_.holdButton(button, on); }
    bool canUndo() override { return m_.host_.session().undo.canUndo(); }
    bool canRedo() override { return m_.host_.session().undo.canRedo(); }
    int trackColor(int t) override {
        return t >= 0 && t < s_.tracks() ? int(m_.extras_.trackColors[size_t(t)]) : 0;
    }
    int notePlaying() override { return s_.notePlaying(); }
    double tempo() override { return m_.seq_.tempo(); }
    void setTempo(double bpm) override {
        if (bpm >= 20 && bpm <= 999 && std::lround(bpm) != std::lround(m_.seq_.tempo())) m_.setTempo(bpm);
    }
    std::pair<int, int> keyScale() override { return {s_.scale(), s_.scaleRoot()}; }
    void setKeyScale(int scale, int root) override {
        if (scale != s_.scale() || root != s_.scaleRoot()) s_.setScale(scale, root);
    }
    void moveFrame(int dx, int dy) override { s_.stepCtrl(dx, dy); }  // as the pads point
    std::string role() override { return s_.screenRole_ ? "screen" : "controller"; }
    std::string window() override {
        if (m_.synth()) return "synth";
        switch (s_.frontWin()) {
        case SessionWindow::FrontWin::Session: return "session";
        case SessionWindow::FrontWin::Tracker: return "tracker";
        case SessionWindow::FrontWin::Sequencer: return "sequencer";
        case SessionWindow::FrontWin::PianoRoll: return "pianoroll";
        default: return "none";
        }
    }
    int mixerBank() override { return m_.surface_.firstTrack(); }
    int mixerWidth() override { return s_.bankWidth() > 0 ? s_.bankWidth() : 8; }
    void setMixerBank(int first) override { m_.moveMixBank(first - m_.surface_.firstTrack()); }
    int knobPage() override { return m_.knobPage(); }
    void setKnobPage(int page) override { m_.setKnobPage(page); }
    int knobPages() override { return MainWindow::knobPages(); }
    std::string knobPageName(int page) override { return MainWindow::knobPageName(page); }
    std::pair<std::string, std::string> param(const std::string& id) override { return s_.paramText(id); }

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
    if (keyRole_) return;  // a keyboard: no file
    const std::string want = m_.host_.preference("ctrl:" + gridPort_, "");
    const plugin::ControllerDef* d = want == "-"      ? nullptr
                                     : !want.empty() ? plugin::controllerById(m_.controllers(), want)
                                                     : fileForPort(gridPort_);
    if (!d) return;
    cdef_ = *d;
    if (screenRole_) cdef_->grid.reset();  // its screen only, as a keyboard
    if (cdef_->grid) {
        setPhys(*cdef_->grid);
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

// The entries of the tab Settings > Controllers; a pick applies at once, as the Session's menu did.
std::vector<gemui::MenuItem> SessionWindow::portItems(int& checked) {
    std::vector<gemui::MenuItem> items;
    checked = 0;
    gemui::MenuItem none;
    none.label = "None";
    none.pick = [this] {
        openController("");
        m_.host_.setPreference("gridPort", "");
        m_.host_.setPreference("gridAuto", "0");  // no grid opened by itself any more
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
    return items;
}

// Automatic (the one that matches), None, each file (the user's marked *).
std::vector<gemui::MenuItem> SessionWindow::fileItems(int& checked) {
    std::vector<gemui::MenuItem> items;
    checked = -1;
    const std::string want = gridPort_.empty() ? std::string() : m_.host_.preference("ctrl:" + gridPort_, "");
    const auto add = [&](std::string label, bool raw, const std::string& id) {
        gemui::MenuItem e;
        e.label = std::move(label);
        e.raw = raw;
        if (want == id) checked = gemui::nextPickIndex(items);
        e.pick = [this, id] { setControllerFile(id); };
        items.push_back(std::move(e));
    };
    const plugin::ControllerDef* match = gridPort_.empty() ? nullptr : fileForPort(gridPort_);
    add(match ? m_.langs_.translate("Automatic") + ": " + match->name : "Automatic", match != nullptr, "");
    add("None", false, "-");
    items.push_back(gemui::MenuItem::separatorItem());
    for (const plugin::ControllerDef& d : m_.controllers())
        add((d.vendor.empty() ? d.name : d.vendor + " " + d.name) + (d.factory() ? "" : " *"), true, d.id);
    return items;
}

std::vector<gemui::MenuItem> SessionWindow::sizeItems(bool rows, int& checked) {
    std::vector<gemui::MenuItem> items;
    for (int n = 1; n <= plugin::kGridMaxSize; ++n) {
        gemui::MenuItem e;
        e.label = std::to_string(n);
        e.raw = true;
        e.pick = [this, n, rows] {
            plugin::GridLayout g = phys_;  // as on the controller, not as turned (review)
            (rows ? g.rows : g.cols) = n;
            setLayout(g);
        };
        items.push_back(std::move(e));
    }
    checked = (rows ? phys_.rows : phys_.cols) - 1;
    return items;
}

void SessionWindow::copyControllerFile() {
    if (!cdef_) return;
    const std::string folder = m_.copyControllerToUser(cdef_->id);
    m_.badge_.show(folder.empty() ? "The file could not be copied" : "Copied to " + folder, m_.deskH_);
}

void SessionWindow::showControllerLog() {
    std::vector<std::string> lines;
    if (script_ && script_->failed()) lines.push_back(script_->error());
    for (const auto& [folder, error] : m_.controllerErrors()) lines.push_back(folder + ": " + error);
    const size_t from = ctrlLog_.size() > 8 ? ctrlLog_.size() - 8 : 0;
    for (size_t i = from; i < ctrlLog_.size(); ++i) lines.push_back(ctrlLog_[i]);
    // Nothing: what shows here, and where the notes received do (Indus, 26/12/2026 14:07, « rien dans les
    // logs » as the Exquis's keys were pressed).
    if (lines.empty()) {
        gemui::Alert::Spec spec;
        spec.lines = {{"The script wrote nothing."},
                      {"Its stym.log() and print() lines and its errors show here;", 12},
                      {"the notes and pads received show in the MIDI monitor.", 12}};
        gemui::Alert::open(m_.desk_, std::move(spec), [](int, const std::string&) {});
        return;
    }
    gemui::Alert::Spec spec;
    for (const std::string& l : lines) {
        // 55 characters a line, as the alerts in the 8x8 font.
        for (size_t at = 0; at < l.size(); at += 55) spec.lines.push_back({l.substr(at, 55), 12});
    }
    gemui::Alert::open(m_.desk_, std::move(spec), [](int, const std::string&) {});
}

// ------------------------------------------------------------------------------------------- check

namespace {
std::string keyText(plugin::GridKey k) {
    return (k.kind == 1 ? "note " : "CC ") + std::to_string(k.number);
}
// A file name from a port's: letters and digits, the others '-', in lower case.
std::string slug(std::string_view s) {
    std::string out;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c)) out += char(std::tolower(c));
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? std::string("controller") : out;
}
}  // namespace

// The file of a port: the one its name matches; an unknown port given the role Controller (not the grid port, a
// generic grid of Rows x Columns) with no grid size chosen for it, the generic keyboard (Indus, 13/12/2026 14:18):
// its knobs, faders and transport by the numbers most keyboards send.
const plugin::ControllerDef* SessionWindow::fileForPort(const std::string& port) const {
    if (const plugin::ControllerDef* d = plugin::controllerForPort(m_.controllers(), port)) return d;
    if (!extraNow_ || !m_.host_.preference("grid:" + port, "").empty()) return nullptr;  // a grid
    return plugin::controllerById(m_.controllers(), "generic-keyboard");
}

// Learn a keyboard: its 8 knobs, its 9 faders, then its transport and track buttons, Space where there is
// none; written as <controllers folder>/learned-<port>/controller.json, without a grid.
void SessionWindow::startKeyboardLearn() {
    if (gridPort_.empty() || extraNow_) return;
    Check c;
    c.learn = true;
    c.keyboard = true;
    c.port = gridPort_;
    for (int i = 0; i < 8; ++i)
        c.targets.push_back({-1, -1, {}, "knob " + std::to_string(i + 1), "map:knob@" + std::to_string(i)});
    for (int i = 0; i < 9; ++i)
        c.targets.push_back({-1, -1, {}, "fader " + std::to_string(i + 1),
                             i < 8 ? "map:mixFad@" + std::to_string(i) : std::string("map:mixMaster")});
    for (const auto& [name, id] : {std::pair<const char*, const char*>{"play button", "cmd:playStop"},
                                   {"stop button", "cmd:stop"},
                                   {"record button", "cmd:record"},
                                   {"loop button", "cmd:loop"},
                                   {"previous track button", "cmd:prevTrack"},
                                   {"next track button", "cmd:nextTrack"}})
        c.targets.push_back({-1, -1, {}, name, std::string("map:") + id});
    c.keys.resize(c.targets.size());
    c.lines.push_back("Learn a keyboard: port " + gridPort_);
    check_ = std::move(c);
    syncRotation();  // the pads as on the controller from the first message (review)
    relight_ = true;
    checkPrompt();
}

void SessionWindow::startCheck(bool learn) {
    if (gridPort_.empty() || extraNow_) return;
    Check c;
    c.learn = learn;
    c.port = gridPort_;
    // The pads as on the controller: the check never turns them (review).
    const plugin::GridLayout& g = phys_;
    for (int r = 0; r < g.rows; ++r)
        for (int col = 0; col < g.cols; ++col)
            c.targets.push_back({col, r, {}, "pad " + std::to_string(col + 1) + "," + std::to_string(r + 1)});
    c.pads = c.targets.size();
    if (learn) {
        // The buttons around the grid then (Indus, 13/12/2026 00:25, lot 4): the scenes from the top, the
        // tracks from the left, the named ones, the arrows and Play of the map; Space where there is none.
        for (int r = 0; r < g.rows; ++r)
            c.targets.push_back({-1, -1, {}, "scene button " + std::to_string(r + 1), "scenes"});
        for (int col = 0; col < g.cols; ++col)
            c.targets.push_back({-1, -1, {}, "track button " + std::to_string(col + 1), "tracks"});
        for (size_t b = size_t(plugin::GridButton::Stop); b < size_t(plugin::GridButton::Count); ++b)
            if (const char* name = plugin::gridButtonName(plugin::GridButton(b)))
                c.targets.push_back({-1, -1, {}, std::string(name) + " button", name});
        for (const auto& [name, id] : {std::pair<const char*, const char*>{"up arrow", "cmd:sessionUp"},
                                       {"down arrow", "cmd:sessionDown"},
                                       {"left arrow", "cmd:sessionLeft"},
                                       {"right arrow", "cmd:sessionRight"},
                                       {"play button", "cmd:playStop"}})
            c.targets.push_back({-1, -1, {}, name, std::string("map:") + id});
        c.keys.resize(c.targets.size());
    } else {
        const plugin::GridButtons& bt = g.buttons;
        for (size_t i = 0; i < bt.scenes.size(); ++i)
            if (bt.scenes[i].valid()) c.targets.push_back({-1, -1, bt.scenes[i], "scene " + std::to_string(i + 1)});
        for (size_t i = 0; i < bt.tracks.size(); ++i)
            if (bt.tracks[i].valid()) c.targets.push_back({-1, -1, bt.tracks[i], "track " + std::to_string(i + 1)});
        for (size_t b = size_t(plugin::GridButton::Stop); b < size_t(plugin::GridButton::Count); ++b)
            if (const plugin::GridKey k = bt.key(plugin::GridButton(b)); k.valid())
                c.targets.push_back({-1, -1, k, plugin::gridButtonName(plugin::GridButton(b))});
    }
    c.lines.push_back(std::string(learn ? "Learn" : "Check") + ": " + (cdef_ ? cdef_->name + " (" + cdef_->id + ")" : std::string("no file")) +
                      ", port " + gridPort_ + ", " + std::to_string(g.rows) + " x " + std::to_string(g.cols));
    check_ = std::move(c);
    syncRotation();  // the pads as on the controller from the first message (review)
    relight_ = true;
    checkPrompt();
}

void SessionWindow::checkPrompt() {
    if (!check_) return;
    const Check& c = *check_;
    const std::string n = std::to_string(c.at + 1) + "/" + std::to_string(c.targets.size());
    const CheckTarget& t = c.targets[c.at];
    std::string text;
    if (c.learn && t.col >= 0)
        text = "Learn " + n + ": press the pad of column " + std::to_string(t.col + 1) + ", row " +
               std::to_string(t.row + 1) + " from the top left - Space: none there, Esc: stop";
    else if (c.learn)  // a button; a knob or a fader of a keyboard
        text = "Learn " + n + ": " + (t.name.rfind("knob", 0) == 0 ? "turn" : t.name.rfind("fader", 0) == 0 ? "move" : "press") +
               " the " + t.name + " - Space: none, Esc: write the file now";
    else
        text = "Check " + n + ": press what is lit (" + t.name + ") - Space: not lit, Esc: stop";
    m_.badge_.show(text, m_.deskH_);
}

void SessionWindow::checkNext() {
    if (!check_) return;
    ++check_->at;
    relight_ = true;
    if (check_->at >= check_->targets.size()) finishCheck(false);
    else checkPrompt();
}

void SessionWindow::checkMessage(const std::vector<uint8_t>& msg) {
    if (!check_ || msg.size() < 3 || msg[0] >= 0xF0) return;
    const int st = msg[0] & 0xF0, d1 = msg[1] & 0x7F, d2 = msg[2] & 0x7F;
    if (!((st == 0x90 || st == 0xB0) && d2 > 0)) return;  // a press: a note on or a CC above 0
    Check& c = *check_;
    const CheckTarget& t = c.targets[c.at];
    const std::string got = plugin::midiHex(std::vector<uint8_t>(msg.begin(), msg.begin() + 3));
    const std::string chan = " channel " + std::to_string((msg[0] & 0x0F) + 1) + ", velocity " + std::to_string(d2);
    if (c.learn && t.col < 0) {  // a button: a note or a CC
        const plugin::GridKey k{uint8_t(st == 0x90 ? 1 : 2), uint8_t(d1)};
        // A knob turned sends many: the ones learned already are left for the next target.
        if (std::any_of(c.keys.begin(), c.keys.begin() + long(c.at), [&](const plugin::GridKey& x) { return x == k; }))
            return;
        c.keys[c.at] = k;
        c.lines.push_back(t.name + ": " + keyText(c.keys[c.at]) + chan);
        ++c.ok;
    } else if (c.learn) {
        if (st != 0x90) return;  // the pads send notes
        if (c.notes.empty()) c.channel = (msg[0] & 0x0F) + 1;
        c.notes.push_back(d1);
        c.lines.push_back(t.name + ": note " + std::to_string(d1) + chan);
        ++c.ok;
    } else {
        int col = 0, row = 0;
        bool right = false;
        if (t.col >= 0) right = st == 0x90 && plugin::gridDecode(layout_, msg.data(), msg.size(), col, row) &&
                                col == t.col && row == t.row;
        else right = (t.key.kind == 1 && st == 0x90 && d1 == t.key.number) ||
                     (t.key.kind == 2 && st == 0xB0 && d1 == t.key.number);
        const std::string want = t.col >= 0 ? "note " + std::to_string(layout_.noteOf(t.col, t.row)) : keyText(t.key);
        c.lines.push_back(t.name + " (" + want + "): " + (right ? "OK " : "GOT ") + got + "," + chan);
        ++(right ? c.ok : c.wrong);
    }
    checkNext();
}

bool SessionWindow::checkKey(const gemui::KeyEvent& e) {
    if (!check_) return false;
    if (e.key == gemui::Key::Escape) {
        finishCheck(true);
        return true;
    }
    if (e.key == gemui::Key::Character && e.ch == U' ') {
        Check& c = *check_;
        const CheckTarget& t = c.targets[c.at];
        c.lines.push_back(t.name + ": " + (c.learn ? "none" : "not lit or not there"));
        if (c.learn && t.col >= 0) c.notes.push_back(-1);
        ++c.missing;
        checkNext();
        return true;
    }
    return true;  // the other keys wait
}

void SessionWindow::finishCheck(bool stopped) {
    if (!check_) return;
    Check c = std::move(*check_);
    check_.reset();
    relight_ = true;
    m_.badge_.setVisible(false);
    std::string total = std::to_string(c.ok) + " OK";
    if (!c.learn) total += ", " + std::to_string(c.wrong) + " other, " + std::to_string(c.missing) + " not lit";
    if (stopped) total += ", stopped at " + std::to_string(c.at + 1) + "/" + std::to_string(c.targets.size());
    c.lines.push_back(total);
    const std::string folder = m_.host_.controllersFolder();
    std::string written;
    // Learn stopped among the buttons: the file of the pads and the buttons learned so far.
    const bool padsDone = c.learn && c.notes.size() >= c.pads;
    if (stopped && padsDone) stopped = false;
    if (c.keyboard && c.ok > 0) {  // a keyboard learned: its map only, whatever was learned before Esc
        std::string name;
        for (const char ch : c.port)
            if (ch != '"' && ch != '\\' && static_cast<unsigned char>(ch) >= 0x20) name += ch;
        const std::string id = "learned-" + slug(c.port);
        std::string map;
        for (size_t i = 0; i < c.targets.size() && i < c.keys.size(); ++i) {
            if (!c.keys[i].valid()) continue;
            const std::string target = c.targets[i].json.substr(4);
            const bool range = target.rfind("cmd:", 0) != 0;
            map += std::string(map.empty() ? "" : ",\n") + "    { \"key\": \"" + (c.keys[i].kind == 1 ? "Note" : "CC") +
                   std::to_string(c.keys[i].number) + "\", \"id\": \"" + target + "\"" + (range ? ", \"range\": true" : "") +
                   " }";
        }
        const std::string json = "{\n  \"format\": 1,\n  \"id\": \"" + id + "\",\n  \"name\": \"" + name +
                                 " (learned)\",\n  \"ports\": { \"in\": [\"" + name + "\"], \"out\": [\"" + name +
                                 "\"] },\n  \"map\": [\n" + map + "\n  ]\n}\n";
        c.lines.push_back(json);
        if (!folder.empty() && m_.host_.makeFolder(folder + "/" + id) &&
            m_.host_.writeFile(folder + "/" + id + "/controller.json", json)) {
            written = folder + "/" + id + "/controller.json";
            m_.reloadControllers();
        }
    } else if (c.learn && !stopped && c.ok > 0) {
        // The file of the grid learned: its pads' notes, row by row from the top; its ports, the one it came on.
        const plugin::GridLayout& g = phys_;
        std::string notes;
        for (int r = 0; r < g.rows; ++r) {
            notes += r ? ",\n      [" : "\n      [";
            for (int col = 0; col < g.cols; ++col) {
                const int n = c.notes[size_t(r * g.cols + col)];
                notes += (col ? ", " : "") + std::to_string(n < 0 ? 0 : n);
            }
            notes += "]";
        }
        std::string name;
        for (const char ch : c.port)
            if (ch != '"' && ch != '\\' && static_cast<unsigned char>(ch) >= 0x20) name += ch;
        const std::string id = "learned-" + slug(c.port);
        // The buttons learned: the scenes and the tracks in order up to the first one missing, the named
        // ones, and the arrows and Play in the map.
        const auto key = [](plugin::GridKey k) {
            return std::string("\"") + (k.kind == 1 ? "Note" : "CC") + std::to_string(k.number) + "\"";
        };
        std::string buttons, map;
        for (const char* list : {"scenes", "tracks"}) {
            std::string v;
            for (size_t i = c.pads; i < c.targets.size() && i < c.keys.size(); ++i) {
                if (c.targets[i].json != list) continue;
                if (!c.keys[i].valid()) break;
                v += (v.empty() ? "" : ", ") + key(c.keys[i]);
            }
            if (!v.empty()) buttons += std::string(buttons.empty() ? "" : ",\n") + "      \"" + list + "\": [" + v + "]";
        }
        for (size_t i = c.pads; i < c.targets.size() && i < c.keys.size(); ++i) {
            const std::string& j = c.targets[i].json;
            if (!c.keys[i].valid() || j == "scenes" || j == "tracks") continue;
            if (j.rfind("map:", 0) == 0)
                map += std::string(map.empty() ? "" : ",\n") + "    { \"key\": " + key(c.keys[i]) + ", \"id\": \"" +
                       j.substr(4) + "\" }";
            else
                buttons += std::string(buttons.empty() ? "" : ",\n") + "      \"" + j + "\": " + key(c.keys[i]);
        }
        const std::string json = "{\n  \"format\": 1,\n  \"id\": \"" + id + "\",\n  \"name\": \"" + name +
                                 " (learned)\",\n  \"ports\": { \"in\": [\"" + name + "\"], \"out\": [\"" + name +
                                 "\"] },\n  \"grid\": {\n    \"rows\": " + std::to_string(g.rows) +
                                 ",\n    \"cols\": " + std::to_string(g.cols) + ",\n    \"channel\": " +
                                 std::to_string(c.channel) + ",\n    \"notes\": [" + notes + "\n    ]" +
                                 (buttons.empty() ? std::string() : ",\n    \"buttons\": {\n" + buttons + "\n    }") +
                                 "\n  }" + (map.empty() ? std::string() : ",\n  \"map\": [\n" + map + "\n  ]") +
                                 "\n}\n";
        c.lines.push_back(json);
        if (!folder.empty() && m_.host_.makeFolder(folder + "/" + id) &&
            m_.host_.writeFile(folder + "/" + id + "/controller.json", json)) {
            written = folder + "/" + id + "/controller.json";
            m_.reloadControllers();
        }
    } else if (!c.learn && !folder.empty()) {
        std::string text;
        for (const std::string& l : c.lines) text += l + "\n";
        const std::string path = folder + "/check-" + (cdef_ ? cdef_->id : slug(c.port)) + ".txt";
        if (m_.host_.writeFile(path, text)) written = path;
    }
    checkReport_ = c.lines;
    gemui::Alert::Spec spec;
    spec.lines.push_back({total, 12});
    if (!written.empty())
        for (size_t at = 0; at < written.size(); at += 55) spec.lines.push_back({written.substr(at, 55), 12});
    else if (c.learn && !stopped) spec.lines.push_back({"The file could not be written", 12});
    gemui::Alert::open(m_.desk_, std::move(spec), [](int, const std::string&) {});
}

void SessionWindow::testLights() {
    if (gridPort_.empty()) return;
    testUntil_ = m_.nowMs_ + 2000;
    relight_ = true;
}

// Menu of the controller: what serves while playing, the pads on patterns or drums, and the window of the controllers
// (Indus, 12/12/2026 20:46, the port, the file, the size and the options moved there).
void SessionWindow::controllerMenu() {
    std::vector<gemui::MenuItem> items;
    const bool off = gridPort_.empty();
    const auto noPort = [off](gemui::MenuItem& m) {
        if (!off) return;
        m.disabled = true;
        m.why = "Choose the port of the grid first";
    };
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
    dr.marked = gridDrums_ && m_.host_.preference("drums4x4", "0") != "1";
    dr.pick = [this] {
        releaseDrumPads();
        const bool was = gridDrums_ && m_.host_.preference("drums4x4", "0") != "1";
        m_.host_.setPreference("drums4x4", "0");
        gridDrums_ = !was;
        if (gridDrums_) gridPatterns_ = false;
        setControllerOptions(gridScenes_, gridNav_);
    };
    noPort(dr);
    items.push_back(std::move(dr));
    // The drums 4 x 4 (Indus, 13/12/2026 00:25, lot 4), the rates of note repeat beside them.
    gemui::MenuItem d4;
    d4.label = "Pads: drums 4 x 4";
    d4.checkable = true;
    d4.marked = gridDrums_ && m_.host_.preference("drums4x4", "0") == "1";
    d4.tip = "The bottom left 4 x 4 pads play the 8 Chipdrums then the 8 Digidrums; the 8 pads at their right choose "
             "the rate of note repeat";
    d4.pick = [this] {
        releaseDrumPads();
        const bool was = gridDrums_ && m_.host_.preference("drums4x4", "0") == "1";
        m_.host_.setPreference("drums4x4", was ? "0" : "1");
        gridDrums_ = !was;
        if (gridDrums_) gridPatterns_ = false;
        setControllerOptions(gridScenes_, gridNav_);
    };
    noPort(d4);
    items.push_back(std::move(d4));
    items.push_back(gemui::MenuItem::separatorItem());
    gemui::MenuItem win;
    win.label = "Controllers...";
    win.pick = [this] { m_.openControllers(); };
    items.push_back(std::move(win));
    m_.trackPopup(ctrl_, std::move(items), -1);
}

void SessionWindow::firstNoteBox() {
    gemui::Alert::Spec spec;
    spec.lines = {{"Note of the bottom left pad (0-127):"}};
    spec.promptButtons();
    spec.inputText = std::to_string(phys_.firstNote);
    spec.inputChars = 30;
    gemui::Alert::open(m_.desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        const auto v = gemui::typedNumber(text);
        if (!v) return;
        plugin::GridLayout g = phys_;  // B1
        g.firstNote = int(std::lround(*v));
        setLayout(g);
        m_.settings_.refresh();  // Settings > Controllers shows it
    });
}

void SessionWindow::tickGrid() {
    updateSeqFrame(false);  // another window in front: the frame of the Piano Roll or the Sequencer
    // The port chosen last ("gridPort"), opened when it is there: at the start, and again each time it comes back
    // (looked for once a second); unplugged, it is closed until then.
    const double now = m_.nowMs_;
    if (!gridStarted_ || now - portsAt_ >= 1000 || now < portsAt_) {
        gridStarted_ = true;
        portsAt_ = now;
        const std::vector<std::string> had = settablePorts();
        const std::string want = m_.host_.preference("gridPort", "");
        if (!want.empty()) {
            const auto ports = m_.host_.gridPorts();
            const bool there = std::find(ports.begin(), ports.end(), want) != ports.end();
            if (there && gridPort_ != want) openController(want);
            else if (!there && gridPort_ == want) openController("");
        } else if (gridPort_.empty() && m_.host_.preference("gridAuto", "") != "0") {
            // None chosen yet: the first port whose controller file has a grid opens by itself, at the start or as it
            // is plugged in (Indus, 12/12/2026, lot 1); None chosen in Settings > Controllers stops it.
            for (const std::string& p : m_.host_.gridPorts()) {
                const plugin::ControllerDef* d = plugin::controllerForPort(m_.controllers(), p);
                if (!d || !d->grid || p == m_.surface_.port() || isScreen(p)) continue;  // a screen kept
                if (openController(p)) m_.host_.setPreference("gridPort", p);
                break;
            }
        }
        syncExtras();  // the other controllers
        // A controller plugged in or out: Settings > Controllers shows it at once, open or not (Indus, 27/12/2026
        // 21:06, the unplugged one stayed in its window).
        if (settablePorts() != had) m_.settings_.refresh();
    }
    // The lights that wait for the next loop blink, 4 times a second; the clips playing pulse at the tempo (Indus,
    // 10/12/2026 02:20-02:29): full at each beat, dimmer by steps until the next, from the steps played.
    const bool on = std::fmod(m_.nowMs_, 500.0) < 250.0;
    int pulse = 0;
    if (haveSeq_ && seq_.playing && seq_.stepAbs >= 0) {
        const double beat = std::max(1, m_.seq_.beatSteps());
        const double at = std::fmod(double(seq_.stepAbs) + std::clamp(seq_.stepFrac, 0.0, 1.0), beat) / beat;
        pulse = std::clamp(int(at * plugin::kGridPulses), 0, plugin::kGridPulses - 1);
    }
    blinkOn_ = on;
    pulse_ = pulse;
    updateJoin();
    tickFixed();
    if (!gridPort_.empty() && wantRotated() != rotated_) lightGrid();  // turned as the window in front wants
    if (!gridPort_.empty()) tickController();
    // The other controllers, each with its own port, file, lights and script.
    bool moved = false;
    for (size_t i = 0; i < extras_.size(); ++i) {
        const std::array<int, 4> was = extras_[i]->frame;
        withCtl(i, [&] { tickController(); });
        moved = moved || extras_[i]->frame != was;
    }
    // Their frames shown where they are now (a joined one moves with the first).
    if (moved) updateView();
}

// The controller swapped in (the first, or an extra one): its messages, its script, its clock and its lights.
void SessionWindow::tickController() {
    if (gridPort_.empty()) return;
    followPage();
    if (oledPending_) sendScreen();  // its screen held back by its rate (F-O1), each controller's
    if (cdef_ && cdef_->display && cdef_->display->screen == "fire") {
        // The knob's name and value gone 1 s after, unless a knob is touched (E3).
        if ((!oledName_.empty() || !oledValue_.empty()) && knobsTouched_ == 0 && m_.nowMs_ - oledShownAt_ >= 1000) {
            oledName_.clear();
            oledValue_.clear();
            sendScreen();
        }
        // Sent again every 5 s: the Fire turns its screen off after about 10 s without one (Indus, 27/12/2026 22:41,
        // B1).
        if (m_.nowMs_ - oledAt_ >= 5000) {
            oled_.clear();
            sendScreen();
        }
    }
    // Its own knobs' page while it runs.
    struct Owner {
        MainWindow& m;
        std::string was;
        Owner(MainWindow& w, const std::string& port) : m(w), was(w.knobOwner_) { m.knobOwner_ = port; }
        ~Owner() { m.knobOwner_ = was; }
        Owner(const Owner&) = delete;
        Owner& operator=(const Owner&) = delete;
    } owner(m_, gridPort_);
    std::vector<uint8_t> msg;
    int col = 0, row = 0;
    for (int i = 0; i < 256 && !gridPort_.empty() && m_.host_.gridMessage(msg); ++i) {
        if (!check_ || extraNow_) raiseDedicated(msg);  // its window in front
        if (const int played = m_.host_.gridPlayed(); played >= 0) {  // played on the MIDI thread
            directPlayed(msg, played);
            continue;
        }
        if (check_ && !extraNow_) {  // the check assistant takes every message
            checkMessage(msg);
            continue;
        }
        // MIDI learn first (Indus, 26/12/2026 19:39, the Launch Control XL 3 learned on the main window's ADSR,
        // its knobs moved nothing): a control armed takes the message, and what was learned wins over the script and
        // the file, which took the knobs they use themselves (its pans, sends and knobs' page) before the learn saw them.
        if (!msg.empty() && msg.size() <= 3) {
            std::array<uint8_t, 3> m3{};
            std::copy(msg.begin(), msg.end(), m3.begin());
            if (m_.takeLearned(m3, gridPort_)) continue;  // its port kept with what is learned
        }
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
        // The buttons around the grid before the file's map.
        if (const plugin::GridButtonHit h = plugin::gridButtonDecode(layout_, msg.data(), msg.size());
            h.button != plugin::GridButton::None) {
            buttonHit(h);
            continue;
        }
        if (cdef_ && !cdef_->map.empty() && !msg.empty() && msg[0] < 0xF0 && msg.size() <= 3) {
            std::array<uint8_t, 3> m3{};
            std::copy(msg.begin(), msg.end(), m3.begin());
            bool took = false;
            ++ownMap_;  // its bank (review B1)
            for (const plugin::LearnEvent& e : ctrlDecoder_.decode(m3))
                took = m_.applyBindings(cdef_->map, ctrlFollow_, e) || took;
            --ownMap_;
            if (took) continue;
        }
        if (gridless()) {  // a keyboard's
            // A keyboard given a window: its messages through the MIDI map, in that window's place.
            if (keyRole_ && !msg.empty() && msg[0] < 0xF0 && msg.size() <= 3) {
                std::array<uint8_t, 3> m3{};
                std::copy(msg.begin(), msg.end(), m3.begin());
                bool took = false;  // an armed control took it above (review)
                for (plugin::LearnEvent& e : ctrlDecoder_.decode(m3)) {
                    e.port = gridPort_;
                    took = m_.applyMidiEvent(e) || took;
                }
                if (took) continue;
            }
            passThrough(msg);
            continue;
        }
        // A pad's pressure where the interface plays the keyboard (a script, the Latch): to the note it holds;
        // the channel's to every one.
        if (msg.size() == 3 && (msg[0] & 0xF0) == 0xA0) {
            for (int r = 0; r < layout_.rows; ++r)
                for (int c = 0; c < layout_.cols; ++c)
                    if (layout_.noteOf(c, r) == (msg[1] & 0x7F))
                        if (const size_t i = size_t(r * layout_.cols + c); i < keysHeld_.size() && keysHeld_[i] >= 0)
                            m_.host_.screenMidi(0xA0, uint8_t(keysHeld_[i]), uint8_t(msg[2] & 0x7F));
            continue;
        }
        if (msg.size() == 2 && (msg[0] & 0xF0) == 0xD0) {
            if (std::any_of(keysHeld_.begin(), keysHeld_.end(), [](int n) { return n >= 0; }))
                m_.host_.screenMidi(0xD0, uint8_t(msg[1] & 0x7F), 0);
            continue;
        }
        padVelocity_ = msg.size() >= 3 ? msg[2] & 0x7F : 100;
        if (plugin::gridDecode(layout_, msg.data(), msg.size(), col, row)) padPress(col, row);
        else if (plugin::gridDecodeOff(layout_, msg.data(), msg.size(), col, row)) padRelease(col, row);
    }
    if (gridPort_.empty()) return;
    // Note repeat on the pads played on the MIDI thread: the period of the rate at the tempo, and where the
    // beat is while playing.
    {
        const int rate = repeatRate();
        const double bpm = haveSeq_ && seq_.bpm > 0 ? seq_.bpm : m_.seq_.tempo();
        const double beatMs = 60000.0 / std::clamp(bpm, 20.0, 999.0);
        double phase = -1;
        if (haveSeq_ && seq_.playing && seq_.stepAbs >= 0) {
            const double beat = std::max(1, m_.seq_.beatSteps());
            phase = std::fmod((double(seq_.stepAbs) + std::clamp(seq_.stepFrac, 0.0, 1.0)) / beat, 1.0);
        }
        // The pads only: a keyboard's keys held are never struck again (B2 of the review of 13/12/2026).
        m_.host_.setGridRepeat(rate > 0 && !gridless() ? beatMs * kRepeatBeats[size_t(rate - 1)] : 0, phase, beatMs);
    }
    if (testUntil_ > 0 && (m_.nowMs_ >= testUntil_ || m_.nowMs_ + 2000 < testUntil_)) {  // the test over
        testUntil_ = 0;
        relight_ = true;
    }
    if (relight_) {
        relight_ = false;
        lit_.reset();
        litButtons_.reset();
        litTints_.reset();
        lightGrid();
    }
    // The script's ticks, and on_state when the transport, the pattern, the track or the lights changed.
    if (script_ && !script_->failed()) {
        const bool playing = m_.seq_.playing(), rec = recFrontOn();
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
    // A controller pulsing its pads itself (pulseChannel) follows the MIDI clock it receives (review of 10/12/2026,
    // Push 2/3, APC mini mk2, APC40 mk2 and Launchpad MK2 pulsed at their own rate): 24 clocks a beat from the
    // steps played, those due since the last tick; a jump (a seek, a loop) only sets the count again. A controller
    // with a script too (Indus, 27/12/2026 17:45, the Launchkey Mini MK4's clips playing stayed still green, its
    // pulse waiting for the clock).
    if (layout_.pulseChannel > 0 && !gridPort_.empty() && haveSeq_ && seq_.playing && seq_.stepAbs >= 0) {
        const double beat = std::max(1, m_.seq_.beatSteps());
        const int64_t due = int64_t(std::floor((double(seq_.stepAbs) + std::clamp(seq_.stepFrac, 0.0, 1.0)) * 24.0 / beat));
        if (clockAt_ >= 0 && due > clockAt_ && due - clockAt_ <= 24)
            for (int64_t k = clockAt_; k < due; ++k) m_.host_.sendGrid({0xF8});
        clockAt_ = due;
    } else
        clockAt_ = -1;
    // A controller without a grid: its LEDs from the values of its map's controls (each its own, no longer
    // the one feedback port of the MIDI map; a grid's keys are lit as buttons); its lights when the
    // blink or the pulse moved on.
    if (gridless() && cdef_) m_.sendMapFeedback(cdef_->map, ctrlFollow_, [this](const std::vector<uint8_t>& m) { m_.host_.sendGrid(m); });
    if (litBlink_ != blinkOn_ || litPulse_ != pulse_) lightGrid();
}

// The transport row (Indus, 22/12/2026 04:55, « la barre de bouton Play/Pause/Rec/... comme celle du tracker
// et donc, enlever le bouton rec »): the Piano Roll's buttons mirrored as in the Tracker, Rec the Session's.
void SessionWindow::buildTransport() {
    SeqWindow& q = m_.seq_;
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
             {&tPlay_, "sessionPlay"}, {&tPause_, "sessionPause"}, {&tLoop_, "sessionLoop"}, {&tStart_, "sessionStart"},
             {&tPrev_, "sessionPrev"}, {&tNext_, "sessionNext"}, {&tMetro_, "sessionMetro"}, {&tTap_, "sessionTap"}})
        w->setId(id);
    add(tRule_);
    add(tbarSep_);
    for (auto [mine, seq] : std::initializer_list<std::pair<gemui::Button*, gemui::Button*>>{
             {&tPlay_, &q.play_}, {&tPause_, &q.pause_}, {&tLoop_, &q.loop_}, {&tStart_, &q.start_},
             {&tPrev_, &q.prev_}, {&tNext_, &q.next_}, {&tMetro_, &q.metro_}, {&tTap_, &q.tap_}}) {
        tMirrors_.emplace_back(mine, seq);
        add(*mine);
        gemui::Button& b = *mine;
        gemui::Button& from = *seq;
        b.onClick = [this, &from] {
            if (from.onClick) from.onClick();
            refreshTransport();
        };
        b.onContext = [this, &b, &from](gemui::Point at) {
            m_.seq_.anchorFor_ = &b;
            if (from.onContext) from.onContext(at);
            m_.seq_.anchorFor_ = nullptr;
        };
        if (from.icon()) {
            b.setIcon(from.icon());
            b.setPadding(7, 14);  // .tbar.big .btn, as the Tracker's
            b.setMinWidth(46);
        }
    }
    tTap_.setText(q.tap_.text());  // Tap right of the metronome, as in the Piano Roll
    tTap_.setMinWidth(38);
    tTap_.setTip(q.tap_.tip());
    // Rec: the Session's, drawn as the Piano Roll's, its dot red in the Color look.
    if (q.rec_.icon()) rec_.setIcon(q.rec_.icon());
    rec_.setText("");
    rec_.setIconColor(gemui::colors::kRecord);
    rec_.setPadding(7, 14);
    rec_.setMinWidth(46);
}

void SessionWindow::refreshTransport() {
    SeqWindow& q = m_.seq_;
    if (!q.isOpen()) q.refreshTransport();  // its buttons brought up to date while its window is closed
    for (auto [mine, seq] : tMirrors_) {
        gemui::Button& b = *mine;
        const gemui::Button& from = *seq;
        if (from.icon()) b.setIcon(from.icon());
        if (!from.text().empty() || !from.icon()) b.setText(from.text());
        b.setOn(from.on());
        b.setEnabled(from.enabled());
        b.setTip(from.tip());
    }
    rec_.setOn(capture_);
    const bool nav = m_.extras_.global.songMode && !m_.extras_.seq.song.empty();
    if (nav != tPrev_.visible()) layout();
}

// Play, Pause, Rec and Loop 38 px wide and 6 px apart, Play from the start after them, then in Song mode a rule and
// the Song arrows, then the metronome 14 px away: the Tracker's sizes (placeTransportRow).
double SessionWindow::placeTransport(double x, double y) {
    constexpr double kTransW = 38, kArrowW = 30, kH = 38;
    const bool nav = m_.extras_.global.songMode && !m_.extras_.seq.song.empty();
    double bx = x;
    for (gemui::Button* b : {&tPlay_, &tPause_, &rec_, &tLoop_}) {
        b->setBox({bx, y, kTransW, kH});
        bx += kTransW + 6;
    }
    tbarSep_.setVisible(nav);
    for (gemui::Button* b : {&tPrev_, &tNext_}) b->setVisible(nav);
    if (nav) {
        tbarSep_.setBox({bx + 6, y, 2, kH});
        bx += 6 + 2 + 6 + 6;
    }
    for (gemui::Button* b : {&tStart_, &tPrev_, &tNext_}) {
        if (!b->visible()) continue;
        b->setBox({bx, y, kArrowW, kH});
        bx += kArrowW + 6;
    }
    bx += 14 - 6;
    // The metronome and Tap as wide as the transport, 4 px apart, as in the Piano Roll.
    tMetro_.setBox({bx, y, kTransW, kH});
    tTap_.setBox({bx + kTransW + 4, y, kTransW, kH});
    return kH;
}

// Places the buttons, the scenes, the grid and the bars on the edges; the window takes their size.
void SessionWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;
    double y = oy + 32 + kPad;
    double bx = x;
    const double bh = arr_.naturalHeight();
    for (gemui::Button* b : {&arr_, &stopAll_, &song_, &snaps_}) {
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
    label(layoutLab_);
    const double lyw = std::max(layoutBtn_.widthFor("Vertical"), layoutBtn_.widthFor("Horizontal"));
    layoutBtn_.setBox({bx, y, lyw, bh});
    bx += lyw + 2 * kGap;
    ctrl_.setBox({bx, y, std::max(ctrl_.naturalWidth(), ctrl_.widthFor("Launchpad Mini MK3")), bh});
    bx += ctrl_.box().w + kGap;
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
    // Horizontal: the column too, its own narrow bar against it in place of its rule, then a space before the
    // tracks' names.
    const bool horiz = grid_.horizontal();
    const bool songBar = horiz && songListShown();
    const double listW = SessionGrid::sceneW(size) - (songBar ? 2 : 0);
    const double lw = !songListShown() ? 0 : songBar ? listW + kSongBarW + kGap : listW + kGap;
    const double natW = (horiz ? SessionGrid::hWidthFor(SessionGrid::kRows, size)
                               : SessionGrid::widthFor(SessionGrid::kCols, size)) + lw;
    const double hintsW = std::max(hint_.naturalWidth(), hint2_.naturalWidth());
    const double contentW = std::max({row1 - x, row2 - x, natW, hintsW});
    const double gw = contentW + extraW_ - lw;
    double gh = (horiz ? SessionGrid::hHeightFor(SessionGrid::kCols, size, grid_.bigFont())
                       : SessionGrid::heightFor(size, grid_.bigFont())) + extraH_;
    songList_.setVisible(lw > 0);
    songBar_.setVisible(songBar);
    if (lw > 0) songList_.setBox({x, y, listW, gh});
    if (songBar) songBar_.setBox({x + listW, y, double(kSongBarW), gh});
    grid_.setBox({x + lw, y, gw, gh});
    // As many tracks as the grid holds, the view rebuilt when that changes.
    if (const int cols = std::min(horiz ? SessionGrid::hColsFor(int(gh), size, grid_.bigFont())
                                        : SessionGrid::colsFor(int(gw), size),
                                  std::max(SessionGrid::kCols, columns()));
        cols != cols_) {
        cols_ = cols;
        first_ = std::clamp(first_, 0, std::max(0, columns() - cols_));
        if (isOpen()) {
            grid_.setView(buildView());
            trkLab_.setText("Tracks " + std::to_string(colTrack(first_) + 1) + "-" + std::to_string(colTrack(std::min(columns(), first_ + cols_) - 1) + 1));
            trkL_.setEnabled(first_ > 0);
            trkR_.setEnabled(first_ + cols_ < columns());
        }
    }
    // As many patterns as its height holds, the view rebuilt when that changes.
    if (const int rows = horiz ? SessionGrid::hRowsFor(int(gw), size) : SessionGrid::rowsFor(int(gh), size, grid_.bigFont());
        rows != rows_ || grid_.view().rows != rows) {
        rows_ = rows;
        if (isOpen()) grid_.setView(buildView());
        else {
            SessionGrid::View v = grid_.view();
            v.rows = rows_;
            grid_.setView(v);
        }
    }
    if (songBar) refreshSongBar();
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
    y += 24;
    // The transport at the bottom under a rule, as in the Tracker: the rule 10 px above the row.
    y += 8;
    tRule_.setBox({x, y, contentW + extraW_, 2});
    y += 10;
    y += placeTransport(x, y);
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
    const Rect b = bounds();
    if (barred()) {  // Horizontal: rows of the tracks' height from under the scenes' row, as many as it holds
        const Rect head = w_.grid_.cellRect(-1, -1);
        const int y0 = head.bottom() + SessionGrid::kSceneSep;
        return {b.x, y0 + r * (head.h + SessionGrid::kGap), b.w, head.h};
    }
    const Rect g = w_.grid_.cellRect(-1, r);
    return {b.x, g.y, b.w, g.h};
}

bool SessionSongList::barred() const { return w_.grid_.horizontal(); }

int SessionSongList::slots() const {
    if (!barred()) return w_.grid_.view().rows;  // the patterns shown
    const Rect head = w_.grid_.cellRect(-1, -1);
    const int y0 = head.bottom() + SessionGrid::kSceneSep;
    return std::max(1, (bounds().bottom() - y0 + SessionGrid::kGap) / (head.h + SessionGrid::kGap));
}

// The entry played kept in view when it changes, the first entry held inside the range.
void SessionSongList::keepInView() {
    const int n = w_.song().size(), rows = slots(), cur = w_.songEntry();
    if (cur != seen_ && cur >= 0 && (cur < first || cur >= first + rows)) first = cur - rows / 2;
    seen_ = cur;
    first = std::clamp(first, 0, std::max(0, n - rows));
}

// The Song column's bar: an entry a step, a page the entries shown.
void SessionWindow::refreshSongBar() {
    if (!songBar_.visible()) return;
    songList_.keepInView();
    const int rows = std::max(1, songList_.slots()), top = std::max(0, song().size() - rows);
    songBar_.setRange(0, top, 1);
    songBar_.setPage(rows, rows);
    songBar_.setValue(top - songList_.first);
    songBar_.setEnabled(top > 0);
}

int SessionSongList::dropAt(gemui::Point p) const {
    if (!visible() || !bounds().contains(p)) return -1;
    const int n = w_.song().size(), rows = slots();
    for (int r = 0; r < rows; ++r) {
        const Rect c = rowRect(r);
        if (p.y < c.y + c.h / 2) return std::min(first + r, n);
    }
    return std::min(first + rows, n);
}

void SessionSongList::showDrop(int at) {
    if (at == drop) return;
    drop = at;
    repaint();
}

int SessionSongList::entryAt(gemui::Point p) const {
    const int n = w_.song().size();
    for (int r = 0; r < slots(); ++r)
        if (rowRect(r).contains(p)) return first + r < n ? first + r : -1;
    return -1;
}

void SessionSongList::paint(gemui::Painter& p) {
    const Rect b = bounds();
    const ymseq::Song& song = w_.song();
    const int n = song.size(), rows = slots(), cur = w_.songEntry();
    keepInView();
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
    // An entry dragged from another window: a 3 px bar where it goes.
    if (drop >= first && drop <= first + rows) {
        const int k = drop - first;
        const Rect c = rowRect(std::min(k, std::max(0, rows - 1)));
        const bool after = k >= rows || drop >= n;
        const Rect last = rowRect(std::max(0, std::min(n - first, rows) - 1));
        p.fill({b.x, (after ? last.bottom() : c.y) - 2, b.w - 2, 3}, colors::kBlack);
    }
    if (!barred()) p.fill({b.right() - 2, b.y, 2, b.h}, colors::kBlack);  // the groove before the scenes (the bar's)
}

void SessionSongList::mouseDown(const gemui::MouseEvent& e) {
    // A right click: the menu of the entry, as in the Tracker's Song column; after the last one, the patterns
    // to add at the end.
    if (e.button == gemui::MouseButton::Right) {
        const int n = w_.song().size();
        for (int r = 0; r < slots(); ++r) {
            const Rect c = rowRect(r);
            if (!c.contains(e.pos) || first + r > n) continue;
            const int line = first + r;
            w_.m_.songEntryMenu(line, {double(c.x), double(c.y), double(c.w), double(c.h)},
                                [this, line] { w_.m_.tracker().jumpEntry(line); });
            repaint();
            return;
        }
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    if (const int i = entryAt(e.pos); i >= 0) {
        w_.m_.tracker().jumpEntry(i);
        repaint();
    }
}

bool SessionSongList::mouseWheel(const gemui::WheelEvent& e) {
    const int d = e.dy > 0 ? 1 : e.dy < 0 ? -1 : 0;  // dy > 0: towards the bottom (60)
    if (!d) return false;
    first = std::max(0, first + (barred() ? d : 4 * d));  // with its bar, an entry a notch, as the bar
    keepInView();
    repaint();
    w_.refreshSongBar();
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
             &quant_, &legato_, &pc_, &rec_, &snaps_, &sizeBtn_, &fontBtn_, &vbar_, &hbar_, &songBar_,
             &bpm_, &bpmv_, &tk_, &tkv_})
        if (w->id() == id) return w->visible() ? std::optional<Rect>(w->bounds()) : std::nullopt;
    for (const SessionScene& b : scenes_)
        if (b.id() == id) return b.visible() ? std::optional<Rect>(b.bounds()) : std::nullopt;
    return std::nullopt;
}

}  // namespace stym::pluginui
