// STYM2149 — pluginui: Modulation window (on/off, length, Loop / Hold, rate, Clear, grid)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype: buildOrnGrid, ornNorm, ornSet, ornNseSet, ornVolSet, refreshOrn, openOrn,
// closeOrn, the handlers of #ornOn, #ornLoop, #ornRate, #ornClear and #ornLen, the Modulation part of the keydown
// handler.
//
// The window edits the focused track's TrackPatch (ornament* fields) through editPatch, one undo step of the track per
// gesture. OrnGrid and ModTracker are passive views: refreshGrid gives them a State copy, they report presses through
// callbacks. Scroll positions and the keyboard cursor live in EditorSession (ornBase, ornFirst, ornCur, ornRow), so
// that they survive the window closing. The library, the rows shown and the tracker view are host preferences.
#include "pluginui/ModulationWindow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <type_traits>
#include <vector>

#include "gemui/Desktop.h"
#include "gemui/Language.h"
#include "plugincore/Mapping.h"
#include "plugincore/Patches.h"
#include "plugincore/ProjectFiles.h"
#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Color;
using gemui::Face;
using gemui::Font;
using gemui::MenuItem;
using gemui::Rect;
namespace colors = gemui::colors;

namespace {

constexpr double kGap = 8, kPad = 8;  // between controls; padding of the window's content (px)
constexpr int kViewGap = 4;   // between the pitch rows and their scroll bar
constexpr double kLenW = 110;  // #ornLen: style width:110px (flex:1 keeps that width within the content width)
constexpr double kDeadAlpha = 0.3;  // .oc.dead{opacity:.3}

// Baseline of a line of text of `px` in a line box of `lineH` (line-height smaller than the font: negative
// half-leading, like the browser).
int baselineIn(double lineTop, double lineH, int px) {
    const Font::LineBox lb = Font::lineBox("0", px);
    return gemui::snap(lineTop + std::floor((lineH - lb.height()) / 2) + lb.ascent);
}

// Number at the start of a typed value, rounded and brought within the slider's range; nullopt when there is none.
std::optional<double> parseValue(const gemui::Slider& s, const std::string& txt) {
    size_t used = 0;
    const double raw = gemui::readDecimal(txt, &used);
    if (used == 0 || !std::isfinite(raw)) return std::nullopt;
    return std::clamp(std::round(raw), s.min(), s.max());
}

// The release part inside the table, the loop point before it, the rows' own length within the steps (as
// plugin::sanitize).
void clampTable(ymengine::TrackPatch& p) {
    if (p.ornamentRelease >= p.ornamentLength) p.ornamentRelease = 0;
    p.ornamentLoopStart = uint8_t(std::min<int>(p.ornamentLoopStart,
                                                (p.ornamentRelease ? p.ornamentRelease : p.ornamentLength) - 1));
    p.ornamentNoiseLen = uint8_t(std::min<int>(p.ornamentNoiseLen, ymengine::kOrnamentSteps));
    p.ornamentVolLen = uint8_t(std::min<int>(p.ornamentVolLen, ymengine::kOrnamentSteps));
}

Color kZeroShade() { return gemui::rgb(0xDD, 0xDD, 0xDD); }  // the tracker's selected lines
// Monochrome: the step played and the loop point.
constexpr Color kPlayMono = gemui::rgb(0xC0, 0xC0, 0xC0), kLoopMono = gemui::rgb(0x80, 0x80, 0x80);
// The playhead's inks as the Piano Roll's: a black cell under it, the VOL bar; in monochrome a black cell grey.
constexpr Color kPlayOn = gemui::rgb(0x00, 0x55, 0x00), kPlayBar = gemui::rgb(0x00, 0x44, 0x00),
                kMonoPlay = gemui::rgb(0x70, 0x70, 0x70);

// Semitones with a "+" when positive ("+7", "0", "-3").
std::string signedSemis(int semi) { return semi > 0 ? "+" + std::to_string(semi) : std::to_string(semi); }

}  // namespace

// ------------------------------------------------------------------------------------------- OrnGrid

void OrnGrid::setState(const State& s) {
    if (s == st_) return;
    st_ = s;
    repaint();
}

// Column of a step relative to the first shown (st_.first): a step outside the 64 columns falls off the grid.
Rect OrnGrid::cellRect(int step, int row) const noexcept {
    const Rect r = bounds();
    return {r.x + kLabelW + kGap + (step - st_.first) * (kCellW + kGap), r.y + row * (kCellH + kGap), kCellW, kCellH};
}

Rect OrnGrid::noiseRect(int step) const noexcept {
    const Rect c = cellRect(step, 0);
    return {c.x, bounds().y + nseY(), kCellW, kNseH};
}

Rect OrnGrid::volumeRect(int step) const noexcept {
    const Rect c = cellRect(step, 0);
    return {c.x, bounds().y + volY(), kCellW, kVolH};
}

// Draws the pitch rows (with their labels and the out-of-view arrows), the separators, NSE, VOL and the step
// numbers, then the selection, the playhead and the keyboard cursor; the rows hidden by the Rows menu are skipped.
void OrnGrid::paint(gemui::Painter& p) {
    const Rect r = bounds();
    const Color ink = colors::kBlack;
    // Monochrome (Indus, 02/12/2026, choice C with cursor D): the cursor a white cell framed in black, the loop
    // point grey. The step played as the Piano Roll's playhead (Indus, 11/12/2026 20:10): its whole column
    // green, a black cell in dark green; in monochrome black, a black cell grey.
    const bool mono = !gemui::falconLook() && !gemui::prototypeLook();
    auto playCell = [&](const Rect& c, bool black) {
        p.fill(c, mono ? (black ? kMonoPlay : colors::kBlack) : black ? kPlayOn : colors::kGreen);
    };
    // .olab: 10 px (9 px for NSE and VOL), 9 px line box, right-aligned 2 px from the edge; 6×6 font in the 20 px
    // column.
    auto label = [&](const std::string& t, int top, int px) {
        const double tw = Font::width(t, px, 0, Face::kSmall);
        p.textAt(t, r.x + kLabelW - 2 - tw, baselineIn(top, 9, px), px, ink, 0, Face::kSmall);
    };
    // .oc cell: background, #999 border; beyond the length, the whole cell (content included) at 30 % over the white
    // background of the window.
    auto cell = [&](const Rect& c, Color bg, bool dead) {
        auto shade = [dead](Color k) { return dead ? gemui::mix(k, colors::kWhite, kDeadAlpha) : k; };
        p.fill(c, shade(bg));
        p.frame(c, 1, shade(kBorder));
    };

    // Pitch rows, from base + 24 at the top (+12 until they are scrolled); a label on every multiple of 4
    // (+12, +8 ... -12).
    const int top = semiOf(0);
    for (int row = 0; row < (st_.showPitch ? kRows : 0); ++row) {
        const int semi = semiOf(row);
        if (semi % 4 == 0) label(signedSemis(semi), r.y + row * (kCellH + kGap), 10);
        for (int c = st_.first; c < st_.first + kVisible; ++c) {
            const Rect cr = cellRect(c, row);
            const bool dead = c >= st_.length;
            const int v = st_.pitch[size_t(c)];
            const bool on = v == semi;
            const Color bg = on ? colors::kBlack : semi == 0 ? kZero : colors::kWhite;
            const bool play = c == st_.play && !dead;  // the step played
            if (play) playCell(cr, on);
            else cell(cr, bg, dead);
            if (c == st_.curStep && row == st_.curRow) {
                // box-shadow inset 4 px inside the border: the whole interior (8 × 7 px) turns green; in monochrome
                // white framed in black.
                // On the green playhead, framed in black so that it shows.
                const Color k = mono || play ? colors::kBlack : colors::kGreen;
                const Color g = dead ? gemui::mix(k, colors::kWhite, kDeadAlpha) : k;
                p.fill({cr.x + 1, cr.y + 1, cr.w - 2, cr.h - 2}, g);
                if (mono || play)
                    p.fill({cr.x + 2, cr.y + 2, cr.w - 4, cr.h - 4}, mono ? colors::kWhite : colors::kGreen);
            }
            // A step above or below the rows shown: an arrow pointing to it in the top or bottom row, 2, 4
            // and 6 px wide in the middle of the cell.
            const bool up = row == 0 && v > top, down = row == kRows - 1 && v < st_.base;
            if (up || down) {
                const Color k = dead ? gemui::mix(colors::kBlack, colors::kWhite, kDeadAlpha)
                                : play && mono ? colors::kWhite  // on the black playhead
                                               : colors::kBlack;
                for (int i = 0; i < 3; ++i) {
                    const int w = 2 + 2 * (up ? i : 2 - i);
                    p.fill({cr.x + (cr.w - w) / 2, cr.y + 3 + i, w, 1}, k);
                }
            }
        }
    }
    // Full-width separators: 3 black px, 2 px margins; between them, the sequence rows.
    p.fill({r.x, r.y + sepY() + 2, kWidth, 3}, colors::kBlack);
    if (st_.showSeq) p.fill({r.x, r.y + sep2Y() + 2, kWidth, 3}, colors::kBlack);

    // A greyed NSE row: its label and its cells faded like the steps beyond the length.
    const bool noiseOff = !st_.noiseOff.empty();
    if (!st_.showNoise) {
    } else if (noiseOff) {
        const double tw = Font::width("NSE", 9, 0, Face::kSmall);
        p.textAt("NSE", r.x + kLabelW - 2 - tw, baselineIn(r.y + nseY(), 9, 9), 9,
                 gemui::mix(ink, colors::kWhite, kDeadAlpha), 0, Face::kSmall);
    } else {
        label("NSE", r.y + nseY(), 9);
    }
    if (st_.showVol) label("VOL", r.y + volY(), 9);
    // The selection: its numbers row in reverse video.
    const auto [selLo, selHi] = selection();
    for (int c = std::max(selLo, st_.first); selLo >= 0 && c <= selHi && c < st_.first + kVisible; ++c) {
        const Rect cr = cellRect(c, 0);
        p.fill({cr.x, r.y + numY(), kCellW + kGap, kNumH}, colors::kBlack);
    }
    // The numbers of the steps: every fourth from 1, so that 128 steps shown 64 at a time can be told apart.
    for (int c = st_.first; c < st_.first + kVisible; ++c) {
        if (c % 4 != 0) continue;
        const Rect cr = cellRect(c, 0);
        const bool sel = selLo >= 0 && c >= selLo && c <= selHi;
        const Color base = sel ? colors::kWhite : ink;
        const Color k = c >= st_.length ? gemui::mix(base, sel ? colors::kBlack : colors::kWhite, kDeadAlpha) : base;
        p.fill({cr.x, r.y + numY(), 1, 2}, k);
        p.textAt(std::to_string(c + 1), cr.x, baselineIn(r.y + numY() + 2, 8, 9), 9, k, 0, Face::kSmall);
    }
    // The loop point (green) and the start of the release part (black): a 2 px bar on the left of their column,
    // through every row.
    auto marker = [&](int step, Color k) {
        if (step <= 0 || step < st_.first || step >= st_.first + kVisible) return;
        const Rect cr = cellRect(step, 0);
        p.fill({cr.x - 2, r.y, 2, numY()}, k);
    };
    if (st_.loop) marker(st_.loopAt, mono ? kLoopMono : colors::kGreen);
    marker(st_.releaseAt, colors::kBlack);
    // NSE and VOL with a length of their own: beyond it, faded like the steps beyond the table.
    const int nLen = st_.noiseLen ? st_.noiseLen : st_.length, vLen = st_.volLen ? st_.volLen : st_.length;
    const int nPlay = st_.noiseLen ? st_.playNoise : st_.play, vPlay = st_.volLen ? st_.playVol : st_.play;
    for (int c = st_.first; c < st_.first + kVisible; ++c) {
        if (st_.showNoise) {
            const bool on = st_.noise[size_t(c)] != 0, nDead = c >= nLen || noiseOff;
            if (c == nPlay && !nDead) playCell(noiseRect(c), on);
            else cell(noiseRect(c), on ? colors::kBlack : colors::kWhite, nDead);
        }
        if (!st_.showVol) continue;
        const bool dead = c >= vLen;
        const Rect vr = volumeRect(c);
        // The playhead's VOL cell as the Piano Roll's: green and a dark green bar in Color, grey and
        // a black bar with a white value in monochrome.
        const bool play = c == vPlay && !dead;
        if (play) p.fill(vr, mono ? kMonoPlay : colors::kGreen);
        else cell(vr, colors::kWhite, dead);
        auto shade = [dead](Color k) { return dead ? gemui::mix(k, colors::kWhite, kDeadAlpha) : k; };
        const Rect in{vr.x + 1, vr.y + 1, vr.w - 2, vr.h - 2};  // padding box (padding 0)
        const int v = std::min<int>(st_.volume[size_t(c)], 15);
        const int bh = int(std::ceil(in.h * v / 15.0 - 0.5));  // .vbar: height v/15 × 100 %
        if (bh > 0) p.fill({in.x, in.bottom() - bh, in.w, bh}, play && !mono ? kPlayBar : shade(colors::kBlack));
        // .vnum: 8 px, at the top (top 1 px), or in white at the bottom (bottom 1 px) when the bar goes above 70 %; 6×6
        // font centred, tightened by one pixel per letter beyond two characters.
        const bool low = v * 100 > 70 * 15;  // v / 15 > 70 %, in whole numbers
        const std::string t = std::to_string(v);
        const int base = low ? baselineIn(in.bottom() - 1 - 8, 8, 8) : baselineIn(in.y + 1, 8, 8);
        const double sp = Font::length(t) > 2 ? -1 : 0;
        const double tw = Font::width(t, 9, sp, Face::kSmall);
        const Color k = play && mono ? colors::kWhite : shade(low ? colors::kWhite : colors::kBlack);
        p.textAt(t, in.x + (in.w - tw) / 2, base, 9, k, sp, Face::kSmall);
    }
}

// Columns start after the label column and repeat every kCellW + kGap px; rows likewise, by part. The 1 px gaps, the
// separators and the place of the sequence rows (a widget of their own) belong to no part.
OrnGrid::Part OrnGrid::partAt(gemui::Point p, int* step, int* row) const noexcept {
    const Rect r = bounds();
    const int rx = int(std::floor(p.x)) - (r.x + kLabelW + kGap);
    const int ry = int(std::floor(p.y)) - r.y;
    if (rx < 0 || ry < 0) return Part::None;
    const int col = rx / (kCellW + kGap);
    if (col >= kVisible || rx % (kCellW + kGap) >= kCellW) return Part::None;
    const int c = st_.first + col;
    if (c >= kSteps) return Part::None;
    *step = c;
    if (ry < sepY()) {
        if (ry % (kCellH + kGap) >= kCellH) return Part::None;
        *row = ry / (kCellH + kGap);
        return Part::Pitch;
    }
    if (st_.showNoise && ry >= nseY() && ry < nseY() + kNseH) return Part::Noise;
    if (st_.showVol && ry >= volY() && ry < volY() + kVolH) return Part::Volume;
    if (ry >= numY() && ry < numY() + kNumH) return Part::Number;
    return Part::None;
}

int OrnGrid::levelAt(int step, double y) const noexcept {
    // lvlOf: vertical position in the box of the cell (border included) -> level 0 to 15.
    const Rect vr = volumeRect(step);
    const double t = 1 - (y - vr.y) / vr.h;
    return std::clamp(int(std::round(t * 15)), 0, 15);
}

// A press starts a stroke in the part pressed (pitch, NSE, VOL), a selection in the numbers row, or opens the VOL
// slider on a right click. The grid only calls back; the window writes.
void OrnGrid::mouseDown(const gemui::MouseEvent& e) {
    int c = 0, row = 0;
    const Part part = partAt(e.pos, &c, &row);
    if (part == Part::None || (part == Part::Noise && !st_.noiseOff.empty())) return;
    if (e.button == gemui::MouseButton::Right) {
        // contextmenu of a VOL cell: precise setting with a slider; the keyboard cursor moves to the step.
        if (part != Part::Volume) return;
        if (onCursor) onCursor(c, -1);
        if (onVolumeMenu) onVolumeMenu(c, volumeRect(c));
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    if (part == Part::Number) {
        // The selection: from the step pressed, or from the selection's anchor with Shift.
        selAnchor_ = e.mods.shift && st_.selA >= 0 ? st_.selA : c;
        paint_ = Part::Number;
        lastStep_ = c;
        if (onSelect) onSelect(selAnchor_, c);
        return;
    }
    // A left press starts a stroke in its part; an NSE stroke paints the opposite of the cell pressed.
    paint_ = part;
    lastStep_ = c;
    lastRow_ = row;
    // Shift: a straight line from the press, over the row as it is now.
    line_ = e.mods.shift && (part == Part::Pitch || part == Part::Volume);
    if (line_) {
        lineStep_ = c;
        lineValue_ = part == Part::Pitch ? semiOf(row) : levelAt(c, e.pos.y);
        linePitch_ = st_.pitch;
        lineVol_ = st_.volume;
    }
    switch (part) {
    case Part::Pitch:
        if (onCursor) onCursor(c, row);
        if (onPitch) onPitch(c, semiOf(row));
        break;
    case Part::Noise:
        noisePaint_ = !st_.noise[size_t(c)];
        if (onNoise) onNoise(c, noisePaint_);
        break;
    case Part::Volume:
        if (onCursor) onCursor(c, -1);
        if (onVolume) onVolume(c, levelAt(c, e.pos.y));
        break;
    case Part::None:
    case Part::Number: break;
    }
}

// The row as at the press, a straight line from the press's step and value to `step` and `value`.
void OrnGrid::drawLine(int step, int value) {
    const int a = std::min(lineStep_, step), b = std::max(lineStep_, step);
    const int va = lineStep_ <= step ? lineValue_ : value, vb = lineStep_ <= step ? value : lineValue_;
    auto at = [&](int k) { return b == a ? vb : int(std::lround(va + double(vb - va) * (k - a) / (b - a))); };
    if (paint_ == Part::Pitch) {
        std::array<int8_t, kSteps> row = linePitch_;
        for (int k = a; k <= b; ++k) row[size_t(k)] = int8_t(std::clamp(at(k), -ymengine::kOrnamentSemis, ymengine::kOrnamentSemis));
        if (row != st_.pitch && onPitchRow) onPitchRow(row);
    } else {
        std::array<uint8_t, kSteps> row = lineVol_;
        for (int k = a; k <= b; ++k) row[size_t(k)] = uint8_t(std::clamp(at(k), 0, 15));
        if (row != st_.volume && onVolumeRow) onVolumeRow(row);
    }
}

// The stroke goes on in the part where it started: each new cell entered is written (a VOL cell follows the height),
// a Shift line is redrawn from the press, a selection extends.
void OrnGrid::mouseDrag(const gemui::MouseEvent& e) {
    // pointerover of the cells while drawing: the pitch is drawn whatever drawing was started, NSE and VOL only in
    // their own. VOL follows the pointer inside the cell (the prototype read the position again only on entering an
    // element of the cell).
    if (paint_ == Part::None) return;
    int c = 0, row = 0;
    if (paint_ == Part::Number) {
        // The selection follows the pointer along the columns, whatever its height.
        const Rect r = bounds();
        const int rx = int(std::floor(e.pos.x)) - (r.x + kLabelW + kGap);
        c = std::clamp(st_.first + (rx < 0 ? -1 : rx / (kCellW + kGap)), 0, kSteps - 1);
        if (c != lastStep_ && onSelect) onSelect(selAnchor_, c);
        lastStep_ = c;
        return;
    }
    if (line_) {
        // The line follows the pointer's column (and its row or level), even between the cells.
        const Rect r = bounds();
        const int rx = int(std::floor(e.pos.x)) - (r.x + kLabelW + kGap);
        c = std::clamp(st_.first + (rx < 0 ? 0 : rx / (kCellW + kGap)), st_.first, st_.first + kVisible - 1);
        if (paint_ == Part::Pitch) {
            row = std::clamp(int(std::floor(e.pos.y - r.y)) / (kCellH + kGap), 0, kRows - 1);
            drawLine(c, semiOf(row));
        } else {
            drawLine(c, levelAt(c, e.pos.y));
        }
        return;
    }
    const Part part = partAt(e.pos, &c, &row);
    const bool moved = c != lastStep_ || row != lastRow_;
    if (part == Part::None || part == Part::Number) {
        lastStep_ = lastRow_ = -1;
        return;
    }
    lastStep_ = c;
    lastRow_ = part == Part::Pitch ? row : -1;
    if (part == Part::Pitch && moved) {
        if (onPitch) onPitch(c, semiOf(row));
    } else if (part == Part::Noise && paint_ == Part::Noise && moved) {
        if (onNoise) onNoise(c, noisePaint_);
    } else if (part == Part::Volume && paint_ == Part::Volume) {
        const int v = levelAt(c, e.pos.y);
        if (v != st_.volume[size_t(c)] && onVolume) onVolume(c, v);
    }
}

void OrnGrid::mouseUp(const gemui::MouseEvent&) {
    paint_ = Part::None;
    line_ = false;
    selAnchor_ = -1;
    lastStep_ = lastRow_ = -1;
}

bool OrnGrid::mouseWheel(const gemui::WheelEvent& e) {
    // Over the pitch rows (label column included): one semitone per notch, as the notes of the Piano Roll.
    const Rect r = bounds();
    if (e.dy == 0 || e.pos.y < r.y || e.pos.y >= r.y + sepY() || !onScroll) return false;
    onScroll(e.dy > 0 ? -1 : 1);
    return true;
}

gemui::Pointer OrnGrid::pointerAt(gemui::Point p) const noexcept {
    int c = 0, row = 0;
    const Part part = partAt(p, &c, &row);
    const bool off = part == Part::None || (part == Part::Noise && !st_.noiseOff.empty());
    return off ? gemui::Pointer::Arrow : gemui::Pointer::Hand;
}

std::string OrnGrid::tipAt(gemui::Point p) const {
    int c = 0, row = 0;
    switch (partAt(p, &c, &row)) {
    case Part::Pitch: {
        const int semi = semiOf(row);
        const std::string what = semi == 0 ? "no pitch shift"
                                           : signedSemis(semi) + " semitone" + (std::abs(semi) > 1 ? "s" : "");
        std::string tip = "Step " + std::to_string(c + 1) + ": " + what +
                          ". Drag to draw the pitch table, Shift+drag for a straight line.";
        // The step beyond the rows shown.
        const int v = st_.pitch[size_t(c)];
        if (v > semiOf(0) || v < st_.base)
            tip += "\nStep " + std::to_string(c + 1) + " plays " + signedSemis(v) + " semitones, " +
                   (v > st_.base ? "above the rows shown: scroll up to see it." : "below the rows shown: scroll down to see it.");
        return tip;
    }
    case Part::Noise:
        if (!st_.noiseOff.empty()) return st_.noiseOff;
        return "NSE step " + std::to_string(c + 1) + ": add noise on this tick";
    case Part::Volume:
        return "VOL step " + std::to_string(c + 1) +
               ": 4-bit level on this tick. Drag up or down to draw, Shift+drag for a straight line, right click for a slider.";
    case Part::Number:
        return "Step " + std::to_string(c + 1) +
               ": click or drag to select steps, Shift+click to extend the selection (Edit and Tools act on it)";
    case Part::None: break;
    }
    return {};
}

// ------------------------------------------------------------------------------------------- ModTracker

void ModTracker::setState(const State& s) {
    if (s == st_) return;
    st_ = s;
    repaint();
}

// Three characters: a sign (blank for 0) and two hexadecimal digits, or "%+3d" in decimal.
std::string ModTracker::pitchText(int v, bool hex) {
    char b[16];
    if (hex) std::snprintf(b, sizeof b, "%c%02X", v < 0 ? '-' : v > 0 ? '+' : ' ', unsigned(std::abs(v)));
    else std::snprintf(b, sizeof b, "%+3d", v);
    if (!hex && v == 0) return "  0";
    return b;
}

std::string ModTracker::volumeText(int v, bool hex) {
    char b[8];
    std::snprintf(b, sizeof b, hex ? "%X" : "%d", v);
    return b;
}

Rect ModTracker::cellRect(int step, int col) const noexcept {
    const Rect r = bounds();
    const int c = std::clamp(col, 0, kCols - 1);
    return {r.x + kColX[c] - 2, r.y + kHeadH + (step - st_.first) * kLineH, kColX[c + 1] - kColX[c], kLineH};
}

// Header row (STP, PIT, N, VOL), then one line per step from st_.first: its number (and L / R for the loop point and
// the release part), the three values, the cursor's cell in inverse video; steps past the length faded.
void ModTracker::paint(gemui::Painter& p) {
    const gemui::RawText raw(true);  // numbers and the column heads, the same in every language
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    p.frame(r, 1, colors::kBlack);
    constexpr int px = 12;  // the 8x8 font, as the Tracker view
    auto text = [&](const std::string& t, int x, int top, Color k) {
        p.textAt(t, r.x + x, baselineIn(top, kLineH, px), px, k, 0, Face::kSystem);
    };
    text("STP", 4, r.y + 1, colors::kBlack);
    text("PIT", kColX[0], r.y + 1, colors::kBlack);
    text("N", kColX[1], r.y + 1, colors::kBlack);
    text("VOL", kColX[2], r.y + 1, colors::kBlack);
    p.fill({r.x, r.y + kHeadH - 1, r.w, 1}, colors::kBlack);
    const auto [lo, hi] = std::pair{std::min(st_.selA, st_.selB), std::max(st_.selA, st_.selB)};
    for (int i = 0; i < kLines; ++i) {
        const int k = st_.first + i;
        if (k >= ymengine::kOrnamentSteps) break;
        const int top = r.y + kHeadH + i * kLineH;
        const bool dead = k >= st_.length;
        const bool sel = st_.selA >= 0 && k >= lo && k <= hi;
        Color ink = dead ? gemui::mix(colors::kBlack, colors::kWhite, kDeadAlpha) : colors::kBlack;
        if (sel) p.fill({r.x + 1, top, r.w - 2, kLineH}, kZeroShade());
        if (k == st_.play)  // grey in monochrome, as the grid's column
            p.fill({r.x + 1, top, r.w - 2, kLineH}, gemui::falconLook() || gemui::prototypeLook() ? colors::kGreen
                                                                                                 : kPlayMono);
        char num[8];
        std::snprintf(num, sizeof num, st_.hex ? "%02X" : "%03d", st_.hex ? k : k + 1);
        // Loop point and release part: a letter after the step.
        std::string mark = num;
        if (st_.loop && k == st_.loopAt && st_.loopAt > 0) mark += "L";
        if (k == st_.releaseAt && st_.releaseAt > 0) mark += "R";
        text(mark, 4, top, ink);
        const std::string cells[kCols] = {pitchText(st_.pitch[size_t(k)], st_.hex),
                                          st_.noiseOff ? "-" : st_.noise[size_t(k)] ? "1" : ".",
                                          volumeText(st_.volume[size_t(k)], st_.hex)};
        for (int c = 0; c < kCols; ++c) {
            const bool cur = k == st_.line && c == st_.col;
            if (cur) p.fill(cellRect(k, c), colors::kBlack);
            text(cells[c], kColX[c], top, cur ? colors::kWhite : ink);
        }
    }
}

// A click on a line moves the cursor to that step and to the column under the pointer.
void ModTracker::mouseDown(const gemui::MouseEvent& e) {
    const Rect r = bounds();
    const int line = int(std::floor(e.pos.y - r.y - kHeadH)) / kLineH;
    if (e.pos.y < r.y + kHeadH || line < 0 || line >= kLines) return;
    const int step = st_.first + line;
    if (step >= ymengine::kOrnamentSteps) return;
    const double x = e.pos.x - r.x;
    int col = 0;
    for (int c = 0; c < kCols; ++c)
        if (x >= kColX[c] - 2) col = c;
    if (onCursor) onCursor(step, col);
}

bool ModTracker::mouseWheel(const gemui::WheelEvent& e) {
    if (e.dy == 0 || !onScroll) return false;
    onScroll(e.dy > 0 ? 4 : -4);
    return true;
}

std::string ModTracker::tipAt(gemui::Point) const {
    return "The table as a tracker: one line per step. Type the pitch (digits, - for down), N for the noise, the VOL "
           "level (0 to 15, or 0 to F in hexadecimal); arrows, Page Up and Page Down move, Delete resets the step";
}

// ------------------------------------------------------------------------------------------- construction

ModulationWindow::ModulationWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), 300, 90});  // provisional size: layout() sets the real one at the first refresh
}

// Creates and styles every control once; the sequences and the LFOs add their own widgets (addTo).
void ModulationWindow::build() {
    // The content in its clipping box, the scroll bar of a cut window over it.
    add(body_);
    vbar_.setId("ornScroll");
    vbar_.setVisible(false);
    vbar_.onChange = [this](double v) { scrollContent(int(std::lround(v))); };
    // Prototype ids of the sliders and buttons that MIDI learn can learn.
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
            {&on_, "ornOn"}, {&len_, "ornLen"}, {&loop_, "ornLoop"}, {&rate_, "ornRate"}, {&clear_, "ornClear"},
            {&range_, "ornRange"}})
        w->setId(id);
    setTitle("MODULATION");
    len_.setRange(1, OrnGrid::kSteps, 1);
    len_.setTip("Number of steps in the modulation table");
    lenv_.setMinChars(3);  // up to 128 steps; #ornLenv{min-width:2ch} before
    lenv_.setMask("999");
    loop_.setTip("Loop: the table starts again after its last step; Hold: it plays once and holds its last step");
    rate_.setTip("Table speed, in VBL ticks per step");
    clear_.setTip("Clear the modulation table and its sequence rows");
    range_.setRaw(true);  // numbers, the same in every language
    range_.setTip("Amplitude of the grid: the semitones its pitch rows reach, up and down. A table imported or loaded "
                  "beyond it widens it");
    trackSel_.setId("ornTrack");
    trackSel_.setRaw(true);  // a name the user gives, or the chip's
    trackSel_.setMinWidth(40);
    trackSel_.setTip("Track edited: the one the table shows and the main window's tabs choose");
    on_.setCheckLook(true);  // On, then its check box (Indus, 19/11/2026 05:34)
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labOn_, &on_, &labLen_, &len_, &lenv_, &loop_, &rate_,
                                                                  &clear_, &range_, &sep_, &grid_})
        body_.add(*w);
    // The semitones of the pitch rows: an arrow, one semitone; the track, one octave; the thumb as long as
    // the 25 rows shown; closed, the window's padding on its right.
    view_.setId("ornView");
    view_.setRange(OrnGrid::kBaseMin, OrnGrid::kBaseMax, 1);
    view_.setPage(OrnGrid::kRows, 12);
    view_.setClosed(true);
    body_.add(view_);
    // The steps: an arrow, one step; the track, 16 steps; the thumb as long as the 64 columns shown.
    steps_.setId("ornSteps");
    steps_.setHorizontal(true);
    steps_.setClosed(true);
    steps_.setRange(0, OrnGrid::kSteps - OrnGrid::kVisible, 1);
    steps_.setPage(OrnGrid::kVisible, 16);
    steps_.setTip("Scroll the steps of the table: 64 of the 128 are shown. An arrow by 1 step, a click beside the "
                  "thumb by 16");
    body_.add(steps_);
    seqx_.addTo(body_);  // the sequences: their rows over the table, their settings below it
    body_.add(labTrack_);
    body_.add(trackSel_);
    insOpen_.setId("ornInsOpen");
    insNum_.setId("ornInsNum");
    insNum_.setPopup(true);  // a GEM pop-up, as the main window's
    insName_.setId("ornInsName");
    insOpen_.setTip("Open the Instruments window (Ctrl+T)");
    insNum_.setTip("Instrument of this track: the one last loaded into it or stored from it. Pick another to load it "
                   "into the track; --: the track plays its own sound");
    insName_.setPx(12);  // the 8x8 font
    insName_.setLeftAligned(true);
    insName_.setTip("Name of the track's instrument: type it and press Enter to rename the instrument. Without one, the "
                    "track's sound is stored in the first free slot under this name");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&insOpen_, &insNum_, &insName_}) body_.add(*w);
    // the second row (loop point, release part, NSE and VOL lengths and speeds) and the third (Listen, menus).
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
            {&loopAt_, "ornLoopAt"}, {&rel_, "ornRel"}, {&nseLen_, "ornNseLen"}, {&nseRate_, "ornNseRate"},
            {&volLen_, "ornVolLen"}, {&volRate_, "ornVolRate"}, {&listen_, "ornListen"}, {&edit_, "ornEdit"},
            {&tools_, "ornTools"}, {&shapes_, "ornShapes"}, {&rows_, "ornRows"}, {&lib_, "ornLib"},
            {&copyTo_, "ornCopy"}, {&trk_, "ornTrk"}, {&tracker_, "ornTracker"}, {&vibLen_, "ornVibLen"},
            {&vibFree_, "ornVibFree"}, {&vibOct_, "ornVibOct"}})
        w->setId(id);
    // the chip vibrato's length and its two switches, at the end of the second row.
    vibLen_.setMinChars(2);
    vibLen_.setMask("99");
    vibLen_.setTip("VIB: length of the VIB row, the sound's chip vibrato: a cycle of 1 to 32 steps in tone period units, "
                   "one step per frame, added to PER (0: none).\nIt plays with the table on or off; in a pattern, V00 "
                   "holds it and Vxx starts the notes on step xx");
    labVib_.setTip(vibLen_.tip());
    vibFree_.setCheckLook(true);
    vibOct_.setCheckLook(true);
    vibFree_.setTip("Free run: the VIB row runs on its own from Play instead of starting again with each note. Vxx on "
                    "the step of a note puts it on step xx at that step");
    vibOct_.setTip("Oct: the VIB row's units doubled at each octave below C5, a vibrato as deep in pitch on low "
                   "notes");
    labFree_.bind(vibFree_);
    labOct_.bind(vibOct_);
    for (gemui::ValueField* f : {&loopAt_, &rel_, &nseLen_, &volLen_}) f->setMinChars(3);
    loopAt_.setMask("999");
    nseLen_.setMask("999");
    volLen_.setMask("999");
    loopAt_.setTip("Loop point: the step the loop goes back to (1: the whole table). The steps before it play once, at "
                   "the attack");
    rel_.setTip("Release part: from this step to the end of the table, played once at note-off (Off: none); the held "
                "note loops up to it.\n* Not played by STYMREPL: the held part only");
    nseLen_.setTip("Length of the NSE row: steps of its own, looped or held as the table (0: the table's length).\n* Not "
                   "played by STYMREPL: the NSE row follows the table");
    volLen_.setTip("Length of the VOL row: steps of its own, looped or held as the table (0: the table's length).\n* Not "
                   "played by STYMREPL: the VOL row follows the table");
    nseRate_.setTip("Speed of the NSE row: VBL ticks per step (Table: the table's speed).\n* Not played by STYMREPL");
    volRate_.setTip("Speed of the VOL row: VBL ticks per step (Table: the table's speed).\n* Not played by STYMREPL");
    labRel_.setTip(rel_.tip());
    labNse_.setTip(nseLen_.tip());
    labVol_.setTip(volLen_.tip());
    listen_.setTip("Listen to the table: holds a C of the track's octave on this track; click again to let it go (the "
                   "release part plays)");
    edit_.setTip("The selected steps (drag in the numbers under VOL): copy, cut, paste, clear. Ctrl+C, Ctrl+X, Ctrl+V, "
                 "Delete, Ctrl+A");
    tools_.setTip("Tools on the rows: shift, reverse, mirror, scale, insert or delete steps, random values; on the "
                  "selection, or on the whole length");
    shapes_.setTip("Ready-made tables: arpeggios, vibrato, fall, tremolo, noise burst");
    rows_.setTip("Rows shown in the window");
    lib_.setTip("Library of tables: keep the table under a name, load it on any track, export it to a file or import "
                "one");
    copyTo_.setTip("Copy the table, with its sequence rows, to another track or to an instrument");
    trk_.setTip("Show the table as a tracker, to type its values at the keyboard (hexadecimal or decimal)");
    for (gemui::Button* b : {&nseRate_, &volRate_, &edit_, &tools_, &shapes_, &rows_, &lib_, &copyTo_})
        b->setPopup(true);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labLoopAt_, &loopAt_, &labRel_, &rel_, &labNse_,
                                                                  &nseLen_, &nseRate_, &labVol_, &volLen_, &volRate_,
                                                                  &listen_, &edit_, &tools_, &shapes_, &rows_, &lib_,
                                                                  &copyTo_, &trk_, &tracker_, &labVib_, &vibLen_,
                                                                  &labFree_, &vibFree_, &labOct_, &vibOct_})
        body_.add(*w);
    // the pitch table shown, in the first row, before the length, the loop and the speed that are its own.
    tab_.setId("ornTable");
    tab_.setPopup(true);
    tab_.setTip("Pitch table shown. Own: the ARP, PER and FIX rows of the track's sound. A table of the bank: rows that "
                "the notes of a pattern take in place of the sound's with Mxx (M02: table 1, M01: the sound's own, "
                "M00: the tables held); the other rows stay the sound's. Listen plays the table shown");
    labTab_.setTip(tab_.tip());
    body_.add(labTab_);
    body_.add(tab_);
    lfo_.addTo(body_);   // the LFOs below them, LFO 1 above LFO 2
    lfo2_.addTo(body_);
    add(vbar_);
}

void ModulationWindow::wire() {
    onClose = [this] {  // closeOrn; the note listened to lets go
        listen(false);
        m_.syncWindowButtons();
    };
    // OK and Cancel (Indus, 18/11/2026, point 9): Cancel puts back the table, its rows and the LFOs of every
    // track the window showed or copied to, and of the instruments it copied to.
    okCancel_.build(*this, "orn",
                    "Cancel: put back the modulation of the tracks and instruments it changed, as they were when the "
                    "window opened, then close it",
                    [this] {
                        okCancel_.end();
                        insTouched_.clear();
                        bankTouched_ = false;
                        close();
                    },
                    [this] {
                        const OkCancel& oc = okCancel_;
                        std::vector<int> back;  // the tracks put back (putBack forgets them)
                        for (int t = 0; t < plugin::kTracks; ++t)
                            if (oc.touched(t)) back.push_back(t);
                        const auto ins = insTouched_;
                        const bool bank = bankTouched_;  // the bank of pitch tables too, when it was shown
                        bankTouched_ = false;
                        okCancel_.putBack(m_, {{}, [&oc, &ins, bank](plugin::NonParamState& now,
                                                               const plugin::NonParamState& before) {
                                                   if (bank) now.seq.pitchBank = before.seq.pitchBank;
                                                   auto back = [](ymengine::TrackPatch& p, const ymengine::TrackPatch& b) {
                                                       plugin::copyModTable(b, p);
                                                       p.lfo = b.lfo;
                                                       p.lfo2 = b.lfo2;
                                                   };
                                                   for (int t = 0; t < plugin::kTracks; ++t)
                                                       if (oc.touched(t))
                                                           back(now.tracks[size_t(t)].patch, before.tracks[size_t(t)].patch);
                                                   // Each instrument where it now is: the one holding the patch
                                                   // written (its slot first; moved by Compact or a swap, another),
                                                   // none when it was changed since (67).
                                                   for (const auto& [k, wrote] : ins) {
                                                       auto& all = now.instruments;
                                                       int at = all[size_t(k)].patch == wrote ? k : -1;
                                                       for (size_t j = 0; at < 0 && j < all.size(); ++j)
                                                           if (all[j].used && all[j].patch == wrote) at = int(j);
                                                       if (at >= 0)
                                                           back(all[size_t(at)].patch, before.instruments[size_t(k)].patch);
                                                   }
                                               }});
                        insTouched_.clear();
                        // The instruments of the tracks put back follow them (review 27/11/2026).
                        m_.pullExtras();
                        for (const int t : back) m_.syncInstrument(t);
                        close();
                    },
                    &body_);
    on_.onClick = [this] {
        if (drum()) return;  // drums: not applicable
        editPatch([](ymengine::TrackPatch& p) { p.ornamentOn = !p.ornamentOn; });
    };
    // Loop / Hold: a menu of the two, as the rate beside it (Indus, 22/11/2026 15:04).
    loop_.setPopup(true);
    loop_.onClick = [this] {
        std::vector<MenuItem> items;
        for (const bool loop : {true, false}) {
            MenuItem m;
            m.label = loop ? "Loop" : "Hold";
            m.tip = loop ? "The table starts again from Loop at after its last step"
                         : "The table plays once and holds its last step";
            m.pick = [this, loop] { editPatch([loop](ymengine::TrackPatch& p) { p.ornamentLoop = loop; }); };
            items.push_back(std::move(m));
        }
        m_.trackPopup(loop_, std::move(items), patch().ornamentLoop ? 0 : 1);
    };
    trackSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    trackSel_.onClick = [this] { m_.popup(trackSel_, m_.trackItems(), m_.cur_); };  // as in the Piano Roll
    insOpen_.onClick = [this] { m_.ins_.show(); };
    m_.wireInstrument(insNum_, insName_, insNameTrack_);
    // Rate: 1 to 4 VBL frames per step; item k - 1 is checked.
    rate_.setPopup(true);  // a GEM pop-up button, with its shadow
    rate_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int k = 1; k <= 4; ++k) {
            MenuItem m;
            m.label = std::to_string(k) + "/frame";
            m.pick = [this, k] { editPatch([k](ymengine::TrackPatch& p) { p.ornamentRate = uint8_t(k); }); };
            items.push_back(std::move(m));
        }
        m_.trackPopup(rate_, std::move(items), patch().ornamentRate - 1);
    };
    range_.setPopup(true);
    range_.onClick = [this] { openRangeMenu(); };
    clear_.onClick = [this] {
        // The whole table: pitch, NSE and VOL, and the sequence rows that play with it, one undo step.
        editPatch([](ymengine::TrackPatch& p) {
            p.ornamentPitch.fill(0);
            p.ornamentNoise.fill(0);
            p.ornamentVolume.fill(15);
            p.rows = {};
        });
    };
    // Length: state that cannot be automated (the held slider is not read back); every move applies.
    len_.onGestureStart = [this] { m_.dragging_ = &len_; };
    len_.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        m_.refresh();
    };
    len_.onChange = [this](double v) { setLength(int(v)); };
    lenv_.onCommit = [this](const std::string& t) {  // makeEditable('ornLenv', sliderApply('ornLen'), '99')
        const auto v = parseValue(len_, t);
        if (!v) return false;
        setLength(int(*v));
        return true;
    };

    // Grid: the cursor is editor state (EditorSession); each write is one editPatch, and the stroke's undo step, armed
    // by the press, is pushed by its first change only (MainWindow::pushCur).
    grid_.onCursor = [this](int step, int row) {
        EditorSession& s = m_.host_.session();
        s.ornCur = step;
        if (row >= 0) s.ornRow = row;
        refreshGrid();
    };
    grid_.onScroll = [this](int d) { setView(m_.host_.session().ornBase + d); };
    view_.onChange = [this](double v) { setView(int(v)); };
    steps_.onChange = [this](double v) { setFirst(int(v)); };
    grid_.onPitch = [this](int step, int semi) {
        editPatch([step, semi](ymengine::TrackPatch& p) { p.ornamentPitch[size_t(step)] = int8_t(semi); });
    };
    grid_.onNoise = [this](int step, bool on) {
        editPatch([step, on](ymengine::TrackPatch& p) { p.ornamentNoise[size_t(step)] = on ? 1 : 0; });
    };
    grid_.onVolume = [this](int step, int v) {
        editPatch([step, v](ymengine::TrackPatch& p) { p.ornamentVolume[size_t(step)] = uint8_t(v); });
    };
    grid_.onVolumeMenu = [this](int step, const Rect& cell) {
        // openVolMenu: the value applies live (the undo step was taken on press).
        gemui::Desktop& d = m_.desktop();
        d.closePopups();
        const int v = std::min<int>(patch().ornamentVolume[size_t(step)], 15);
        auto set = [this, step, t0 = m_.cur_](int nv) {
            if (m_.cur_ != t0) return;  // another track focused under the popup (automation): not its table
            editPatch([step, nv](ymengine::TrackPatch& p) { p.ornamentVolume[size_t(step)] = uint8_t(nv); });
        };
        d.openPopup(makeVolumePopup(v, set, cell, d.width(), d.height()));
    };

    grid_.onSelect = [this](int a, int b) { select(a, b); };
    grid_.onPitchRow = [this](const std::array<int8_t, OrnGrid::kSteps>& row) {
        editPatch([&row](ymengine::TrackPatch& p) { p.ornamentPitch = row; });
    };
    grid_.onVolumeRow = [this](const std::array<uint8_t, OrnGrid::kSteps>& row) {
        editPatch([&row](ymengine::TrackPatch& p) { p.ornamentVolume = row; });
    };
    auto field = [this](gemui::ValueField& f, int lo, int hi, std::function<void(ymengine::TrackPatch&, int)> set) {
        f.onCommit = [this, lo, hi, set](const std::string& t) {
            size_t used = 0;
            const double raw = gemui::readDecimal(t, &used);
            int v = 0;
            if (used == 0 || !std::isfinite(raw)) {
                std::string l;
                for (char c : t) l += char(std::tolower(static_cast<unsigned char>(c)));
                if (l.find("off") == std::string::npos) return false;
            } else {
                v = std::clamp(int(std::lround(raw)), lo, hi);
            }
            editPatch([&set, v](ymengine::TrackPatch& p) {
                set(p, v);
                clampTable(p);
            });
            return true;
        };
    };
    // Shown from 1; stored from 0 (the loop point, the release part's first step: 0 is none).
    field(loopAt_, 1, OrnGrid::kSteps, [](ymengine::TrackPatch& p, int v) { p.ornamentLoopStart = uint8_t(std::max(v, 1) - 1); });
    field(rel_, 0, OrnGrid::kSteps, [](ymengine::TrackPatch& p, int v) { p.ornamentRelease = uint8_t(v > 1 ? v - 1 : 0); });
    field(nseLen_, 0, OrnGrid::kSteps, [](ymengine::TrackPatch& p, int v) { p.ornamentNoiseLen = uint8_t(v); });
    field(volLen_, 0, OrnGrid::kSteps, [](ymengine::TrackPatch& p, int v) { p.ornamentVolLen = uint8_t(v); });
    // a length is the chip vibrato on, 0 is none (the steps drawn stay).
    field(vibLen_, 0, ymengine::kChipVibSteps, [](ymengine::TrackPatch& p, int v) {
        p.chipVib.length = uint8_t(v);
        p.chipVib.on = v > 0;
    });
    vibFree_.onClick = [this] { editPatch([](ymengine::TrackPatch& p) { p.chipVib.free = !p.chipVib.free; }); };
    vibOct_.onClick = [this] { editPatch([](ymengine::TrackPatch& p) { p.chipVib.octave = !p.chipVib.octave; }); };
    nseRate_.onClick = [this] { openRowRateMenu(nseRate_, false); };
    volRate_.onClick = [this] { openRowRateMenu(volRate_, true); };
    listen_.onClick = [this] { listen(!listening()); };
    tab_.onClick = [this] { openTableMenu(); };
    edit_.onClick = [this] { openEditMenu(); };
    tools_.onClick = [this] { openToolsMenu(); };
    shapes_.onClick = [this] { openShapesMenu(); };
    rows_.onClick = [this] { openRowsMenu(); };
    lib_.onClick = [this] { openLibraryMenu(); };
    copyTo_.onClick = [this] { openCopyMenu(); };
    trk_.onClick = [this] { setTrackerShown(!trackerShown()); };
    tracker_.onCursor = [this](int step, int col) {
        EditorSession& s = m_.host_.session();
        s.ornCur = step;
        trkCol_ = col;
        trkNeg_ = false;
        refreshGrid();
    };
    tracker_.onScroll = [this](int d) {
        trkFirst_ = std::clamp(trkFirst_ + d, 0, OrnGrid::kSteps - ModTracker::kLines);
        refreshGrid();
    };
}

// ------------------------------------------------------------------------------------------- state

bool ModulationWindow::drum() const noexcept { return m_.drumTrack(); }
bool ModulationWindow::instrumentNameStale() const noexcept {
    return m_.desk_.keyFocus() == &insName_ && insNameTrack_ != m_.cur_;
}
bool ModulationWindow::dma() const noexcept { return m_.generator() == int(ymengine::Generator::Dma); }
bool ModulationWindow::live() const noexcept { return patch().ornamentOn && !drum(); }
// (on a pitch table of the bank, the sound with that table's rows: MainWindow::modPatch)
const ymengine::TrackPatch& ModulationWindow::patch() const noexcept { return m_.modPatch(); }

// Unlike MainWindow::editPatch, no test of a percussion track here: the controls that would edit one are disabled or
// hidden (On is refused, the table and its rows show only while live()).
void ModulationWindow::editPatch(const std::function<void(ymengine::TrackPatch&)>& fn) {
    m_.editModPatch(fn);
}

// The loop point and release part are clamped into the new length (clampTable).
void ModulationWindow::setLength(int n) {
    n = std::clamp(n, 1, OrnGrid::kSteps);
    if (n == patch().ornamentLength) return;
    editPatch([n](ymengine::TrackPatch& p) {
        p.ornamentLength = uint8_t(n);
        clampTable(p);
    });
}

// The amplitudes of the grid, the one shown checked; those under the table's highest step greyed with the
// reason, until the last step past them goes. A pick is one undo step of the track; the rows shown stay within it.
void ModulationWindow::openRangeMenu() {
    const int need = ymengine::ornamentRangeNeed(patch());
    std::vector<MenuItem> items;
    for (int r = ymengine::kOrnamentRangeStep; r <= ymengine::kOrnamentSemis; r += ymengine::kOrnamentRangeStep) {
        MenuItem m;
        m.label = "-" + std::to_string(r) + "/+" + std::to_string(r);
        m.raw = true;
        if (r < need) {
            m.disabled = true;
            m.why = "A step of the table goes beyond " + std::to_string(r) + " semitones";
        }
        m.pick = [this, r] {
            if (r == range()) return;
            editPatch([r](ymengine::TrackPatch& p) { p.ornamentRange = uint8_t(r); });
            setView(m_.host_.session().ornBase);  // within the new bounds
        };
        items.push_back(std::move(m));
    }
    m_.trackPopup(range_, std::move(items), range() / ymengine::kOrnamentRangeStep - 1);
}

// "3 Major": the number an Mxx gives it (M04 here) is one more.
std::string ModulationWindow::tableLabel(int k) const {
    const std::string label = m_.pitchTableLabel(k);
    return label.empty() ? "Own" : label;
}

void ModulationWindow::setTable(int k) {
    EditorSession& s = m_.host_.session();
    const auto& bank = m_.extras_.seq.pitchBank;
    k = k > 0 && size_t(k) <= bank.size() && bank[size_t(k) - 1].table.length ? k : 0;
    if (k == s.ornTable && k == m_.modTable()) return;
    listen(false);
    s.ornTable = k;
    s.ornTableRange = ymengine::kOrnamentRangeStep;  // (widened to what the table needs, ornamentRangeOf)
    selA_ = selB_ = -1;
    viewTrack_ = -1;  // the rows fitted to it
    refresh();
}

// Own, the tables of the bank that hold steps (by 32 beyond 32 of them), then what makes, names and deletes one. A
// table deleted leaves its slot empty: the Mxx that name the others keep their numbers.
void ModulationWindow::openTableMenu() {
    const auto& bank = m_.extras_.seq.pitchBank;
    const int cur = m_.modTable();
    std::vector<MenuItem> items;
    {
        MenuItem m;
        m.label = "Own";
        m.tip = "The ARP, PER and FIX rows of the track's sound";
        m.checkable = true;
        m.marked = cur == 0;
        m.pick = [this] { setTable(0); };
        items.push_back(std::move(m));
    }
    std::vector<MenuItem> tables;
    for (int k = 1; k <= int(bank.size()); ++k) {
        if (!bank[size_t(k) - 1].table.length) continue;
        MenuItem m;
        m.label = tableLabel(k);
        m.raw = true;
        m.checkable = true;
        m.marked = k == cur;
        m.pick = [this, k] { setTable(k); };
        tables.push_back(std::move(m));
    }
    if (!tables.empty()) {
        MenuItem sep;
        sep.separator = true;
        items.push_back(std::move(sep));
    }
    constexpr size_t kPage = 32;
    if (tables.size() <= kPage) {
        for (MenuItem& m : tables) items.push_back(std::move(m));
    } else {
        for (size_t a = 0; a < tables.size(); a += kPage) {
            const size_t b = std::min(a + kPage, tables.size());
            MenuItem page;
            page.raw = true;
            auto number = [](const MenuItem& m) { return m.label.substr(0, m.label.find(' ')); };
            page.label = number(tables[a]) + " - " + number(tables[b - 1]);
            for (size_t i = a; i < b; ++i) {
                page.marked = page.marked || tables[i].marked;
                page.sub.push_back(std::move(tables[i]));
            }
            page.checkable = true;
            items.push_back(std::move(page));
        }
    }
    {
        MenuItem sep;
        sep.separator = true;
        items.push_back(std::move(sep));
    }
    {
        MenuItem m, f;
        m.label = "New table";
        m.tip = "A new pitch table in the bank, of one step";
        f.label = "New from the sound's rows";
        f.tip = "A new pitch table with the ARP, PER and FIX rows of the track's sound, its length, loop and speed";
        if (!freeTable()) {
            m.disabled = f.disabled = true;
            m.why = f.why = "The bank is full: 254 pitch tables";
        }
        m.pick = [this] { newTable(false); };
        f.pick = [this] { newTable(true); };
        items.push_back(std::move(m));
        items.push_back(std::move(f));
    }
    {
        MenuItem r, d;
        r.label = "Rename...";
        d.label = "Delete";
        d.tip = "Empty this table: the Mxx that name it then play the sound's own rows";
        if (!cur) {
            r.disabled = d.disabled = true;
            r.why = d.why = "Choose a table of the bank first";
        }
        r.pick = [this, cur] {
            gemui::Alert::Spec spec;
            spec.lines = {{"Name of the pitch table:"}};
            spec.promptButtons();
            spec.inputText = m_.extras_.seq.pitchBank[size_t(cur) - 1].name;
            spec.inputChars = ymseq::kPitchNameMax;
            gemui::Alert::open(m_.desktop(), std::move(spec), [this](int button, const std::string& name) {
                if (button == gemui::Alert::kPromptOk) renameTable(name);
            });
        };
        d.pick = [this] { deleteTable(); };
        items.push_back(std::move(r));
        items.push_back(std::move(d));
    }
    m_.popup(tab_, std::move(items), -1);
}

// The first empty slot of the bank, or one more table; 0: the bank is full.
int ModulationWindow::freeTable() const {
    const auto& bank = m_.extras_.seq.pitchBank;
    for (int k = 1; k <= int(bank.size()); ++k)
        if (!bank[size_t(k) - 1].table.length) return k;
    return int(bank.size()) < ymengine::kPitchTables ? int(bank.size()) + 1 : 0;
}

void ModulationWindow::newTable(bool fromSound) {
    const int slot = freeTable();
    if (!slot) return;
    const ymengine::TrackPatch own = m_.extras_.tracks[size_t(m_.cur_)].patch;
    m_.editBank([slot, fromSound, &own](std::vector<ymseq::PitchSlot>& b) {
        if (size_t(slot) > b.size()) b.resize(size_t(slot));
        ymseq::PitchSlot& s = b[size_t(slot) - 1];
        s = {};
        s.name = "Pitch " + std::to_string(slot);
        s.table.length = 1;
        if (fromSound && own.ornamentOn && own.ornamentLength > 0) {
            s.table.length = own.ornamentLength;
            s.table.loop = own.ornamentLoop;
            s.table.loopStart = uint8_t(std::min<int>(own.ornamentLoopStart, own.ornamentLength - 1));
            s.table.rate = uint8_t(std::clamp<int>(own.ornamentRate, 1, ymengine::kPitchTableRateMax));
            s.table.pitch = own.ornamentPitch;
            s.table.period = own.rows.period;
            s.table.fix = own.rows.fix;
        }
    });
    setTable(slot);
}

// Printable ASCII, kPitchNameMax characters at most (as the project file keeps it).
void ModulationWindow::renameTable(const std::string& name) {
    const int cur = m_.modTable();
    if (!cur) return;
    m_.editBank([cur, &name](std::vector<ymseq::PitchSlot>& b) {
        if (size_t(cur) > b.size()) return;
        std::string n;
        for (const char c : name)
            if (c >= 32 && c < 127 && n.size() < size_t(ymseq::kPitchNameMax)) n += c;
        b[size_t(cur) - 1].name = n;
    });
    refresh();
}

void ModulationWindow::deleteTable() {
    const int cur = m_.modTable();
    if (!cur) return;
    m_.editBank([cur](std::vector<ymseq::PitchSlot>& b) {
        if (size_t(cur) > b.size()) return;
        b[size_t(cur) - 1] = {};
        while (!b.empty() && !b.back().table.length) b.pop_back();
    });
    setTable(0);
    refresh();
}

void ModulationWindow::show() {
    // openOrn: the window comes to the front, its pitch rows fitted to the table again.
    viewTrack_ = -1;
    if (!isOpen()) {
        okCancel_.end();
        insTouched_.clear();
        bankTouched_ = false;
    }
    okCancel_.begin(m_);
    open();
    refresh();
    m_.syncWindowButtons();
}

void ModulationWindow::refresh() {
    // The title, then every control from the focused track's patch (refreshWinTitles, refreshOrn). When off, the row
    // keeps the values of the track (the prototype left there those of the last track shown while on).
    setTitle("MODULATION - " + m_.trackName(m_.cur_));
    if (!isOpen()) return;
    okCancel_.touch(m_.cur_);
    const bool dr = drum(), lv = live();
    const int bank = m_.modTable();  // a pitch table of the bank shown: what belongs to the sound is greyed
    const ymengine::TrackPatch& p = patch();
    on_.setEnabled(!dr && !bank);
    labOn_.setDim(dr || bank);
    on_.setTip(dr ? "Percussion tracks do not use modulation tables"
               : bank ? "A pitch table of the bank: the notes take it with Mxx in a pattern"
                      : "Enable the modulation table for this channel");
    tab_.setEnabled(!dr);
    labTab_.setDim(dr);
    if (bank) bankTouched_ = true;
    tab_.setRaw(bank != 0);  // a name the user gives
    tab_.setText(bank ? tableLabel(bank) : "Own");
    on_.setOn(lv);
    on_.setText(lv ? "On" : "Off");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&len_, &loop_, &rate_, &clear_, &range_, &nseRate_,
                                                                  &volRate_, &listen_, &edit_, &tools_, &shapes_,
                                                                  &rows_, &lib_, &copyTo_, &trk_})
        w->setEnabled(lv);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&nseRate_, &volRate_, &lib_, &copyTo_})
        w->setEnabled(lv && !bank);
    // the second row, shown from 1 (Off: no release part; 0: the table's length).
    for (gemui::ValueField* f : {&loopAt_, &rel_, &nseLen_, &volLen_}) f->setDim(!lv);
    for (gemui::ValueField* f : {&rel_, &nseLen_, &volLen_}) {
        if (bank) f->setDim(true);
        f->setEditable(!bank);
    }
    if (!loopAt_.editing()) loopAt_.setText(std::to_string(p.ornamentLoopStart + 1));
    if (!rel_.editing()) rel_.setText(p.ornamentRelease ? std::to_string(p.ornamentRelease + 1) : "Off");
    if (!nseLen_.editing()) nseLen_.setText(std::to_string(p.ornamentNoiseLen));
    if (!volLen_.editing()) volLen_.setText(std::to_string(p.ornamentVolLen));
    // the chip vibrato plays with the table on or off; a percussion track has none, nor a DMA track, whose
    // sample has no square to add period units to.
    const bool noVib = dr || dma() || bank;
    vibLen_.setDim(noVib);
    vibLen_.setEditable(!noVib);
    labVib_.setDim(noVib);
    if (!vibLen_.editing()) vibLen_.setText(std::to_string(p.chipVib.on ? int(p.chipVib.length) : 0));
    for (gemui::Button* b : {&vibFree_, &vibOct_}) b->setEnabled(!noVib && p.chipVib.active());
    vibFree_.setOn(p.chipVib.free);
    vibOct_.setOn(p.chipVib.octave);
    labFree_.follow();
    labOct_.follow();
    auto rateText = [](int r) { return r ? std::to_string(r) + "/frame" : std::string("Table"); };
    nseRate_.setText(rateText(p.ornamentNoiseRate));
    volRate_.setText(rateText(p.ornamentVolRate));
    // Another track, the table off, or another pitch table shown.
    if (listenNote_ >= 0 && (!lv || listenTrack_ != m_.cur_ || listenTable_ != bank)) listen(false);
    listen_.setOn(listening());
    trk_.setOn(trackerShown());
    const int amp = range();
    range_.setText("-" + std::to_string(amp) + "/+" + std::to_string(amp));
    lenv_.setDim(!lv);
    labLen_.setDim(!lv);  // the label greyed with its slider
    if (m_.dragging_ != &len_) len_.setValue(p.ornamentLength);
    if (!lenv_.editing()) lenv_.setText(std::to_string(p.ornamentLength));
    loop_.setText(p.ornamentLoop ? "Loop" : "Hold");
    rate_.setText(std::to_string(std::max<int>(p.ornamentRate, 1)) + "/frame");
    trackSel_.setText(m_.trackName(m_.cur_));
    m_.showInstrument(insNum_, insName_, insNameTrack_);
    refreshGrid();
    seqx_.refresh();
    lfo_.refresh();
    lfo2_.refresh();
    layout();
}

// The scroll positions are editor state (EditorSession), kept while the window is closed.
void ModulationWindow::setView(int base) {
    EditorSession& s = m_.host_.session();
    const int amp = range();
    base = std::clamp(base, OrnGrid::baseMin(amp), OrnGrid::baseMax(amp));
    if (base == s.ornBase) return;
    s.ornBase = base;
    refreshGrid();
}

void ModulationWindow::setFirst(int first) {
    EditorSession& s = m_.host_.session();
    first = std::clamp(first, 0, OrnGrid::kSteps - OrnGrid::kVisible);
    if (first == s.ornFirst) return;
    s.ornFirst = first;
    refreshGrid();
    seqx_.refresh();
}

// Builds the State copies of the grid and the tracker from the patch, the session and the engine's playhead.
void ModulationWindow::refreshGrid() {
    const ymengine::TrackPatch& p = patch();
    EditorSession& s = m_.host_.session();
    // The bounds of the rows shown, from the amplitude; the bar, greyed at ±12 where nothing scrolls.
    const int amp = range(), lowBase = OrnGrid::baseMin(amp), highBase = OrnGrid::baseMax(amp);
    view_.setRange(lowBase, highBase, 1);
    view_.setEnabled(highBase > lowBase);
    view_.setTip("Scroll the pitch rows from -" + std::to_string(amp) + " to +" + std::to_string(amp) +
                 " semitones: an arrow by 1 semitone, a click beside the thumb by 1 octave, the wheel by 1 semitone");
    // Another track's table: the rows move to show it all when the rows shown leave out some of its steps
    // and it fits in 25 rows; otherwise to its highest step at the top. A table within the rows shown keeps them.
    if (viewTrack_ != m_.cur_) {
        viewTrack_ = m_.cur_;
        const int n = std::clamp<int>(p.ornamentLength, 1, OrnGrid::kSteps);
        const auto [lo, hi] = std::minmax_element(p.ornamentPitch.begin(), p.ornamentPitch.begin() + n);
        if (*lo < s.ornBase || *hi > s.ornBase + OrnGrid::kRows - 1) {
            const int span = *hi - *lo, rows = OrnGrid::kRows - 1;
            const int fit = span <= rows ? *lo - (rows - span) / 2 : *hi - rows;
            s.ornBase = std::clamp(fit, lowBase, highBase);
        }
    }
    s.ornBase = std::clamp(s.ornBase, lowBase, highBase);
    view_.setValue(s.ornBase);  // the same value while its thumb is dragged
    OrnGrid::State st;
    st.pitch = p.ornamentPitch;
    st.noise = p.ornamentNoise;
    st.volume = p.ornamentVolume;
    st.length = p.ornamentLength;
    s.ornFirst = std::clamp(s.ornFirst, 0, OrnGrid::kSteps - OrnGrid::kVisible);
    steps_.setValue(s.ornFirst);
    st.first = s.ornFirst;
    st.base = s.ornBase;
    st.curStep = s.ornCur;
    st.curRow = s.ornRow;
    if (dma()) st.noiseOff = "NSE: a DMA track plays a sample, without noise";
    st.play = play_;
    st.playNoise = playNoise_;
    st.playVol = playVol_;
    st.release = playRel_;
    st.loop = p.ornamentLoop;
    st.loopAt = p.ornamentLoopStart;
    st.releaseAt = p.ornamentRelease;
    st.noiseLen = p.ornamentNoiseLen;
    st.volLen = p.ornamentVolLen;
    st.selA = selA_;
    st.selB = selB_;
    st.showPitch = rowShown('P');
    st.showSeq = rowShown('S');
    // A pitch table of the bank: the NSE and VOL rows are the sound's, not shown; the step played is the
    // bank table's (refreshEngineStatus).
    const bool bank = m_.modTable() != 0;
    st.showNoise = rowShown('N') && !bank;
    st.showVol = rowShown('V') && !bank;
    grid_.setState(st);
    seqx_.setPlay(play_);
    ModTracker::State t;
    t.pitch = p.ornamentPitch;
    t.noise = p.ornamentNoise;
    t.volume = p.ornamentVolume;
    t.length = p.ornamentLength;
    t.line = s.ornCur;
    // The lines follow the cursor when it moves; the wheel may then scroll away from it.
    if (t.line != trkFollowed_) {
        if (t.line < trkFirst_) trkFirst_ = t.line;
        else if (t.line >= trkFirst_ + ModTracker::kLines) trkFirst_ = t.line - ModTracker::kLines + 1;
        trkFollowed_ = t.line;
    }
    t.first = trkFirst_;
    t.col = trkCol_;
    t.play = play_;
    t.selA = selA_;
    t.selB = selB_;
    t.loop = p.ornamentLoop;
    t.loopAt = p.ornamentLoopStart;
    t.releaseAt = p.ornamentRelease;
    t.hex = m_.host_.preference("modTrackerHex", "1") == "1";
    t.noiseOff = dma();
    tracker_.setState(t);
}

// Called by MainWindow before its own shortcuts, so that Ctrl+C/X/V/A act on the table while the window is in front.
bool ModulationWindow::frontKey(const gemui::KeyEvent& e) {
    if (!isOpen() || gemui::FloatWindow::topmost(m_) != this || !live()) return false;
    // The selection's keys: Ctrl+C, Ctrl+X, Ctrl+V, Ctrl+A, Delete on a selection, Escape.
    if (e.key == gemui::Key::Character && e.mods.ctrl && !e.mods.alt) {
        const int code = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        switch (code) {
        case 'C': copySelection(); return true;
        case 'X': cutSelection(); return true;
        case 'V': paste(); return true;
        case 'A': select(0, patch().ornamentLength - 1); return true;
        default: return false;
        }
    }
    if (e.key == gemui::Key::Escape && selA_ >= 0) {
        select(-1, -1);
        return true;
    }
    if ((e.key == gemui::Key::Delete || e.key == gemui::Key::Backspace) && selA_ >= 0 && !trackerShown()) {
        clearSelection();
        return true;
    }
    return trackerShown() && trackerKey(e);
}

bool ModulationWindow::tableKey(const gemui::KeyEvent& e) {
    if (gemui::FloatWindow::topmost(m_) != this || !live() || trackerShown()) return false;
    EditorSession& s = m_.host_.session();
    int dc = 0, dr = 0;
    switch (e.key) {
    case gemui::Key::Left: dc = -1; break;
    case gemui::Key::Right: dc = 1; break;
    case gemui::Key::Up: dr = -1; break;
    case gemui::Key::Down: dr = 1; break;
    case gemui::Key::Enter: {
        // The step under the cursor takes the pitch of the row; the length grows up to it.
        const int c = s.ornCur, semi = s.ornBase + OrnGrid::kRows - 1 - s.ornRow;
        editPatch([c, semi](ymengine::TrackPatch& p) {
            p.ornamentPitch[size_t(c)] = int8_t(semi);
            if (c >= p.ornamentLength) p.ornamentLength = uint8_t(c + 1);
        });
        return true;
    }
    case gemui::Key::Delete:
    case gemui::Key::Backspace: {
        const int c = s.ornCur;
        editPatch([c](ymengine::TrackPatch& p) {
            p.ornamentPitch[size_t(c)] = 0;
            p.ornamentNoise[size_t(c)] = 0;
            p.ornamentVolume[size_t(c)] = 15;
        });
        return true;
    }
    case gemui::Key::Character: {
        // KeyN: the physical key when the host gives it, otherwise the character.
        const int code = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        if (code != 'N' || e.mods.ctrl || e.mods.alt) return false;
        if (dma()) return true;  // no noise on a DMA track: the NSE row is greyed
        const int c = s.ornCur;
        editPatch([c](ymengine::TrackPatch& p) { p.ornamentNoise[size_t(c)] = p.ornamentNoise[size_t(c)] ? 0 : 1; });
        return true;
    }
    default: return false;
    }
    if (e.mods.shift) return false;  // Shift + arrow: channel change
    s.ornCur = std::clamp(s.ornCur + dc, 0, OrnGrid::kSteps - 1);
    // The columns follow the cursor.
    if (s.ornCur < s.ornFirst) s.ornFirst = s.ornCur;
    else if (s.ornCur >= s.ornFirst + OrnGrid::kVisible) s.ornFirst = s.ornCur - OrnGrid::kVisible + 1;
    if (dc) seqx_.refresh();
    // Past the top or bottom row, the rows scroll by one semitone.
    const int row = s.ornRow + dr;
    if (row < 0 || row >= OrnGrid::kRows)
        s.ornBase = std::clamp(s.ornBase - dr, OrnGrid::baseMin(range()), OrnGrid::baseMax(range()));
    s.ornRow = std::clamp(row, 0, OrnGrid::kRows - 1);
    refreshGrid();
    return true;
}

// ------------------------------------------------------------------------------------------- layout

// Top to bottom: the row of On, Len, Loop, Rate and Amplitude; the rows; the grid (or the tracker) with
// its scroll bars and the sequence rows laid over it; the sequences' settings, the Track and Instrument line, then
// LFO 1 and LFO 2. The window takes the height of its content.
void ModulationWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // .mixbody content (border 2, margin 4, padding 8)
    const bool body = live();
    const bool trk = body && trackerShown();
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&sep_, &grid_, &view_, &steps_})
        w->setVisible(body && !trk);
    sep_.setVisible(body);
    tracker_.setVisible(trk);
    view_.setVisible(body && !trk && rowShown('P'));

    auto btn = [](Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };
    FlexItem slider{&len_, 0, 16};
    slider.grow = 1;  // input[type=range]: flex 1

    // The amplitude's button as wide as its widest text, so that the row does not move when it changes.
    range_.setMinWidth(0);
    const std::string shown = range_.text();
    range_.setText("-96/+96");
    const double rangeW = range_.naturalWidth();
    range_.setText(shown);
    // The Pitch table button as wide as its longest text, a number and a name of kPitchNameMax characters,
    // so that the row does not move with the table shown.
    const std::string tabShown = tab_.text();
    tab_.setRaw(true);  // measured as it is, not as a text of the interface
    tab_.setText("254 " + std::string(size_t(ymseq::kPitchNameMax), 'M'));
    const double tabW = tab_.naturalWidth();
    tab_.setRaw(m_.modTable() != 0);
    tab_.setText(tabShown);
    // Content width: the row (slider at 110 px), the settings of the sequences, and when on, the grid.
    double contentW = labOn_.naturalWidth() + kGap + on_.naturalWidth() + labTab_.naturalWidth() + tabW +
                      labLen_.naturalWidth() + kLenW + lenv_.naturalWidth() + loop_.naturalWidth() +
                      rate_.naturalWidth() + rangeW + 8 * kGap;
    contentW = std::max(contentW, SequencesPanel::settingsWidth());
    if (body)
        contentW = std::max(contentW, double(OrnGrid::kWidth + kViewGap + gemui::ScrollPane::kBar));
    // The row of the menus, Tracker, Listen and Clear whole, whatever the interface language.
    {
        double menusW = 8 * kGap;
        for (const Button* b : {&edit_, &tools_, &shapes_, &rows_, &lib_, &copyTo_, &trk_, &listen_, &clear_})
            menusW += b->naturalWidth();
        contentW = std::max(contentW, menusW);
    }

    // The second row whole too (the chip vibrato's settings at its end).
    {
        double r2W = 15 * kGap + nseRate_.naturalWidth() + volRate_.naturalWidth() + vibFree_.naturalWidth() +
                     vibOct_.naturalWidth();
        for (const gemui::Label* l : {&labLoopAt_, &labRel_, &labNse_, &labVol_, &labVib_}) r2W += l->naturalWidth();
        for (const gemui::Label* l : {&labFree_, &labOct_}) r2W += l->naturalWidth();
        for (const gemui::ValueField* f : {&loopAt_, &rel_, &nseLen_, &volLen_, &vibLen_}) r2W += f->naturalWidth();
        contentW = std::max(contentW, r2W);
    }

    // Cut: the content moved up by the scroll offset, under the title bar.
    const double cy = oy - scrollY_;
    double y = cy + 32 + kPad;
    // On, the pitch table shown, then what belongs to it: its length, Loop or Hold, its speed, its amplitude.
    std::vector<FlexItem> row = {{&labOn_, labOn_.naturalWidth(), 16}, btn(on_),
                                 {&labTab_, labTab_.naturalWidth(), 16}, {&tab_, tabW, double(tab_.naturalHeight())},
                                 {&labLen_, labLen_.naturalWidth(), 16}, slider,
                                 {&lenv_, lenv_.naturalWidth(), 16}, btn(loop_), btn(rate_),
                                 {&range_, rangeW, double(range_.naturalHeight())}};
    y += flexRow(x, y, contentW, row);
    // the loop point, the release part, NSE's and VOL's lengths and speeds; then Listen and the menus.
    {
        auto lab = [](gemui::Label& l) { return FlexItem{&l, l.naturalWidth(), 16}; };
        auto fld = [](gemui::ValueField& f) { return FlexItem{&f, f.naturalWidth(), 16}; };
        std::vector<FlexItem> r2 = {lab(labLoopAt_), fld(loopAt_), lab(labRel_), fld(rel_), lab(labNse_), fld(nseLen_),
                                    btn(nseRate_), lab(labVol_), fld(volLen_), btn(volRate_),
                                    lab(labVib_), fld(vibLen_), lab(labFree_), btn(vibFree_), lab(labOct_),
                                    btn(vibOct_)};
        y += 6 + flexRow(x, y + 6, contentW, r2, kGap, false);
        // The menus on the left; Listen and Clear against the right edge; Tracker halfway between Copy to and Listen
        // (Indus, 22/11/2026 15:10).
        FlexItem trk = btn(trk_), listen = btn(listen_);
        trk.autoMargin = listen.autoMargin = true;
        std::vector<FlexItem> r3 = {btn(edit_), btn(tools_), btn(shapes_), btn(rows_), btn(lib_), btn(copyTo_),
                                    trk, listen, btn(clear_)};
        y += 6 + flexRow(x, y + 6, contentW, r3, kGap, false);
    }
    double bottom = y;
    if (trk) {
        y += 8;
        sep_.setBox({x - kPad, y, contentW + 2 * kPad, 2});
        y += 2 + 8;
        tracker_.setBox({x, y, double(ModTracker::kWidth), double(ModTracker::kHeight)});
        bottom = tracker_.box().bottom();
    } else if (body) {
        // #ornBody: 2 px rule up to the edges of the window (margin 8px -8px), grid and the sequence rows inside it.
        // Without the notes above the rule (Indus, 05/11/2026 16:51).
        y += 8;
        sep_.setBox({x - kPad, y, contentW + 2 * kPad, 2});
        y += 2 + 8;
        grid_.setBox({x, y, double(OrnGrid::kWidth), double(grid_.height())});
        // The bar along the pitch rows, at the right of the content.
        view_.setBox({x + contentW - gemui::ScrollPane::kBar, y, double(gemui::ScrollPane::kBar),
                      double(OrnGrid::kSepY - OrnGrid::kGap)});
        // Under the VOL row, the bar of the steps along their columns.
        const double sx = x + OrnGrid::kLabelW + OrnGrid::kGap;
        steps_.setBox({sx, y + grid_.height() + 4, double(OrnGrid::kWidth) - (sx - x),
                       double(gemui::ScrollPane::kBar)});
        bottom = steps_.box().bottom();
    }
    seqx_.placeRows(x, grid_.box().y + grid_.seqY(), body && !trk && rowShown('S'));
    // Their settings always, then the LFOs.
    bottom = seqx_.layout(x, bottom, contentW, kPad);
    // Track: in the pitch matrix's column, on the line of Write PER.
    {
        const gemui::Box& wr = seqx_.button("seqxVibWrite")->box();
        std::vector<FlexItem> tr = {{&labTrack_, labTrack_.naturalWidth(), 16}, btn(trackSel_)};
        flexRow(x + SequencesPanel::kMatrixX, wr.y, contentW - SequencesPanel::kMatrixX, tr, kGap, false);
        // Centred on Write PER's line.
        for (FlexItem& it : tr) it.w->setBox({it.box.x, wr.y + (wr.h - it.height) / 2, it.box.w, it.height});
        bottom = std::max(bottom, trackSel_.box().bottom());
        // The instrument: its two buttons on the same line in the pitch column, its name under them (one
        // underscore per character it takes, as in the GENERATOR frame).
        insNum_.setMinWidth(Button{"$00"}.naturalWidth());
        std::vector<FlexItem> ins = {btn(insOpen_), btn(insNum_)};
        flexRow(x, wr.y, SequencesPanel::kMatrixX - kGap, ins, kGap, false);
        const double nameW = std::round(gemui::Font::advance(insName_.px())) * plugin::kInstrumentNameMax;
        insName_.setBox({x, wr.bottom() + 6, nameW, insName_.naturalHeight()});
        bottom = std::max(bottom, insName_.box().bottom());
    }
    // LFO 1 above LFO 2 again, the window cut to the screen with its scroll bar (Indus, 06/12/2026 19:45).
    bottom = lfo_.layout(x, bottom, contentW, kPad);
    bottom = lfo2_.layout(x, bottom, contentW, kPad);
    bottom = okCancel_.layout(x, x + contentW, bottom + kPad, 24);  // OK and Cancel

    // Window: content, padding of 8, border and margin of .gwin (6 on each side). Grown past the bottom of the
    // desktop (moved low, then switched on): raised to fit by place().
    double w = contentW + 2 * kPad + 12;
    double h = bottom + kPad + 6 - cy;
    // Taller than the room on the desktop (Indus, 06/12/2026 18:43): cut to it, the scroll bar on the right edge
    // (the window that much wider), the content clipped under the title bar; laid out again at an offset within it.
    const double room = m_.windowRoom();
    const bool cut = h > room;
    const int maxScroll = cut ? int(std::ceil(h - room)) : 0;
    if (std::clamp(scrollY_, 0, maxScroll) != scrollY_) {
        scrollY_ = std::clamp(scrollY_, 0, maxScroll);
        layout();
        return;
    }
    const double inset = gemui::WindowFrame::kInset, top = oy + inset + gemui::TitleBar::kHeight;
    if (cut) {
        w += gemui::ScrollPane::kBar;
        h = room;
    }
    vbar_.setVisible(cut);
    if (cut) {
        const double inner = h - (top - oy) - inset;
        vbar_.setRange(0, maxScroll, 1);
        vbar_.setPage(inner, inner * 0.875);
        vbar_.setValue(scrollY_);
        vbar_.setBox({ox + w - inset - gemui::ScrollPane::kBar, top, double(gemui::ScrollPane::kBar), inner});
    }
    body_.setBox({ox + inset, top, w - 2 * inset - (cut ? gemui::ScrollPane::kBar : 0), h - (top - oy) - inset});
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    // No repaint of the whole window here: what moved or changed repaints itself (setBox, setText...).
}

// Cut to the room on the desktop: the content at offset y, within what overflows.
void ModulationWindow::scrollContent(int y) {
    if (y == scrollY_) return;
    scrollY_ = std::max(0, y);
    layout();
    repaint();
}

// The wheel over the window, where no control takes it: the content of a cut window scrolls.
bool ModulationWindow::mouseWheel(const gemui::WheelEvent& e) {
    if (!vbar_.visible() || e.dy == 0) return false;
    scrollContent(int(std::lround(scrollY_ + e.dy)));
    return true;
}

// -------------------------------------------------------------------------------------------

// Repaints only when a playhead moved, and only while open and on.
// The playhead only on the table shown (Indus, 11/12/2026 20:11): the focused track's newest note playing
// the track's sound or its instrument (the chained one while it sounds) for the sound's table, the bank's table it
// took (Mxx) for a pitch table of the bank.
void ModulationWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    int step = t.ornStep, noise = t.ornNoiseStep, vol = t.ornVolStep;
    bool rel = t.ornRelease;
    if (const int bank = m_.modTable()) {
        step = t.ornBank == bank ? t.ornBankStep : -1;
        noise = vol = -1;
        rel = false;
    } else if (t.ornIns != 0 && t.ornIns != m_.trackInstrument(m_.cur_)) {
        step = noise = vol = -1;
        rel = false;
    }
    if (step == play_ && noise == playNoise_ && vol == playVol_ && rel == playRel_) return;
    play_ = step;
    playNoise_ = noise;
    playVol_ = vol;
    playRel_ = rel;
    if (isOpen() && live()) refreshGrid();
}

void ModulationWindow::listen(bool on) {
    // A held C of the track's octave (the Instruments window's audition note), on the screen keyboard's way: the
    // focused track plays it, the table and its release part with it.
    // With a pitch table of the bank shown, the note takes that table: the track's played notes take it
    // while Listen holds, then none again.
    if (listenNote_ >= 0) {
        m_.host_.screenMidi(0x80, uint8_t(listenNote_), 0);
        if (listenTable_) m_.host_.seqCommand(Host::SeqCommand::ListenTable, listenTrack_, 0);
        listenNote_ = listenTrack_ = -1;
        listenTable_ = 0;
    }
    if (on && live()) {
        listenNote_ = std::clamp((m_.seq_.trackOct() + 1) * 12, 0, 127);
        listenTrack_ = m_.cur_;
        listenTable_ = m_.modTable();
        if (listenTable_) m_.host_.seqCommand(Host::SeqCommand::ListenTable, listenTrack_, listenTable_);
        m_.host_.screenMidi(0x90, uint8_t(listenNote_), 100);
    }
    listen_.setOn(listening());
}

void ModulationWindow::notesCut() {
    // No note-off: the All notes off of the panic already released it.
    if (listenTable_) m_.host_.seqCommand(Host::SeqCommand::ListenTable, listenTrack_, 0);
    listenTable_ = 0;
    listenNote_ = listenTrack_ = -1;
    listen_.setOn(false);
}

void ModulationWindow::select(int a, int b) {
    const int n = OrnGrid::kSteps - 1;
    selA_ = a < 0 || b < 0 ? -1 : std::clamp(a, 0, n);
    selB_ = a < 0 || b < 0 ? -1 : std::clamp(b, 0, n);
    refreshGrid();
}

std::pair<int, int> ModulationWindow::span() const {
    if (selA_ >= 0 && selB_ >= 0) return {std::min(selA_, selB_), std::max(selA_, selB_)};
    return {0, std::clamp<int>(patch().ornamentLength, 1, OrnGrid::kSteps) - 1};
}

void ModulationWindow::copySelection() {
    const auto [a, b] = span();
    const ymengine::TrackPatch& p = patch();
    Clip c;
    for (int k = a; k <= b; ++k) {
        c.pitch.push_back(p.ornamentPitch[size_t(k)]);
        c.noise.push_back(p.ornamentNoise[size_t(k)]);
        c.volume.push_back(p.ornamentVolume[size_t(k)]);
    }
    clip_ = std::move(c);
}

void ModulationWindow::clearSelection() {
    const auto [a, b] = span();
    editPatch([a, b](ymengine::TrackPatch& p) {
        for (int k = a; k <= b; ++k) {
            p.ornamentPitch[size_t(k)] = 0;
            p.ornamentNoise[size_t(k)] = 0;
            p.ornamentVolume[size_t(k)] = 15;
        }
    });
}

void ModulationWindow::cutSelection() {
    copySelection();
    clearSelection();
}

void ModulationWindow::paste() {
    // From the selection's first step, or from the cursor; the table grows to the last step pasted.
    if (!clip_ || clip_->pitch.empty()) return;
    const int at = selA_ >= 0 ? std::min(selA_, selB_) : m_.host_.session().ornCur;
    const Clip c = *clip_;
    editPatch([at, &c](ymengine::TrackPatch& p) {
        int last = at - 1;
        for (size_t i = 0; i < c.pitch.size() && at + int(i) < OrnGrid::kSteps; ++i) {
            const size_t k = size_t(at) + i;
            p.ornamentPitch[k] = c.pitch[i];
            p.ornamentNoise[k] = c.noise[i];
            p.ornamentVolume[k] = c.volume[i];
            last = int(k);
        }
        if (last + 1 > p.ornamentLength) p.ornamentLength = uint8_t(last + 1);
    });
}

// One generic lambda (`each`) applies the tool to a row; each row gives its "empty" value and its own Mirror (pitch
// negated, NSE inverted, VOL 15 - v), Scale x2 and Scale x1/2.
void ModulationWindow::tool(Rows rows, Tool t) {
    const auto [a, b] = span();
    const bool pitch = rows == Rows::Pitch || rows == Rows::All, noise = rows == Rows::Noise || rows == Rows::All,
               vol = rows == Rows::Volume || rows == Rows::All;
    editPatch([&](ymengine::TrackPatch& p) {
        auto each = [&](auto& row, int zero, auto mirror, auto twice, auto half) {
            auto first = row.begin() + a, last = row.begin() + b + 1;
            switch (t) {
            case Tool::ShiftLeft: std::rotate(first, first + 1, last); break;
            case Tool::ShiftRight: std::rotate(first, last - 1, last); break;
            case Tool::Reverse: std::reverse(first, last); break;
            case Tool::Mirror: std::transform(first, last, first, mirror); break;
            case Tool::Double: std::transform(first, last, first, twice); break;
            case Tool::Halve: std::transform(first, last, first, half); break;
            case Tool::Insert:  // a step at the first one, the rest pushed right (the last of the 128 is lost)
                std::rotate(first, row.end() - 1, row.end());
                *first = static_cast<std::remove_reference_t<decltype(*first)>>(zero);
                break;
            case Tool::Delete:  // the steps taken out, the rest pulled left
                std::rotate(first, last, row.end());
                std::fill(row.end() - (b - a + 1), row.end(), static_cast<std::remove_reference_t<decltype(*first)>>(zero));
                break;
            }
        };
        const int semis = ymengine::kOrnamentSemis;
        if (pitch)
            each(p.ornamentPitch, 0, [](int8_t v) { return int8_t(-v); },
                 [semis](int8_t v) { return int8_t(std::clamp(v * 2, -semis, semis)); },
                 [](int8_t v) { return int8_t(v / 2); });
        if (noise)
            each(p.ornamentNoise, 0, [](uint8_t v) { return uint8_t(v ? 0 : 1); }, [](uint8_t v) { return v; },
                 [](uint8_t v) { return v; });
        if (vol)
            each(p.ornamentVolume, 15, [](uint8_t v) { return uint8_t(15 - std::min<int>(v, 15)); },
                 [](uint8_t v) { return uint8_t(std::min(v * 2, 15)); }, [](uint8_t v) { return uint8_t(v / 2); });
        // Every row: the length follows the steps inserted or deleted, counting only those inside it; the SEQ rows,
        // Loop at, Release and the NSE and VOL rows' own lengths move with the steps (66).
        if (rows == Rows::All && (t == Tool::Insert || t == Tool::Delete)) {
            const auto shiftRow = [&](auto& row) {
                using V = std::remove_reference_t<decltype(row[0])>;
                auto first = row.begin() + a, last = row.begin() + b + 1;
                if (t == Tool::Insert) {
                    std::rotate(first, row.end() - 1, row.end());
                    *first = V{};
                } else {
                    std::rotate(first, last, row.end());
                    std::fill(row.end() - (b - a + 1), row.end(), V{});
                }
            };
            ymengine::SeqRows& q = p.rows;
            shiftRow(q.period), shiftRow(q.noise), shiftRow(q.mix), shiftRow(q.gen), shiftRow(q.fix), shiftRow(q.env);
            shiftRow(q.envPer), shiftRow(q.timer), shiftRow(q.sidDepth), shiftRow(q.buzzFm);
            // Steps of [a, b] inside a length n; where a step m of a length n goes.
            const auto inside = [a, b](int n) { return std::max(0, std::min(b, n - 1) - a + 1); };
            const auto moved = [&](int m) {
                if (t == Tool::Insert) return m >= a ? m + 1 : m;
                return m > b ? m - (b - a + 1) : m >= a ? a : m;
            };
            const int len = p.ornamentLength;
            const auto resized = [&](int n) {
                return t == Tool::Insert ? (a < n ? std::min(n + 1, OrnGrid::kSteps) : n) : std::max(1, n - inside(n));
            };
            p.ornamentLength = uint8_t(resized(len));
            if (p.ornamentLoopStart > 0) p.ornamentLoopStart = uint8_t(std::max(0, moved(p.ornamentLoopStart)));
            if (p.ornamentRelease > 0) p.ornamentRelease = uint8_t(std::max(0, moved(p.ornamentRelease)));
            if (p.ornamentNoiseLen > 0) p.ornamentNoiseLen = uint8_t(resized(p.ornamentNoiseLen));
            if (p.ornamentVolLen > 0) p.ornamentVolLen = uint8_t(resized(p.ornamentVolLen));
        }
        clampTable(p);
    });
    if (t == Tool::Delete && rows == Rows::All) select(-1, -1);
}

namespace {
constexpr int kRandomVolMin = 8, kRandomVolMax = 15;  // VOL drawn by Random (every row) and offered by Random...
}  // namespace

void ModulationWindow::randomize(Rows rows, int lo, int hi, uint32_t seed) {
    const auto [a, b] = span();
    if (lo > hi) std::swap(lo, hi);
    std::mt19937 rng(seed);
    editPatch([&](ymengine::TrackPatch& p) {
        for (int k = a; k <= b; ++k) {
            if (rows == Rows::Pitch || rows == Rows::All) {
                // Both ends inside the table's range (Min above +96 gave an empty range, 65).
                std::uniform_int_distribution<int> d(std::clamp(lo, -ymengine::kOrnamentSemis, ymengine::kOrnamentSemis),
                                                     std::clamp(hi, -ymengine::kOrnamentSemis, ymengine::kOrnamentSemis));
                p.ornamentPitch[size_t(k)] = int8_t(d(rng));
            }
            if (rows == Rows::Noise || rows == Rows::All) p.ornamentNoise[size_t(k)] = uint8_t(rng() & 1);
            if (rows == Rows::Volume || rows == Rows::All) {
                // Every row: VOL between the defaults of its own Random... box (8 to 15), lo and hi being the pitch's.
                const int vlo = rows == Rows::All ? kRandomVolMin : lo, vhi = rows == Rows::All ? kRandomVolMax : hi;
                std::uniform_int_distribution<int> d(std::clamp(vlo, 0, 15), std::clamp(vhi, 0, 15));
                p.ornamentVolume[size_t(k)] = uint8_t(d(rng));
            }
        }
    });
}

// Ready tables: arpeggios (major, minor, octave) and vibrato looped; a one-octave fall played once; a VOL tremolo; a
// short noise burst at the attack.
void ModulationWindow::shape(Shape sh) {
    editPatch([sh](ymengine::TrackPatch& p) {
        p.ornamentOn = true;
        p.ornamentPitch.fill(0);
        p.ornamentNoise.fill(0);
        p.ornamentVolume.fill(15);
        p.ornamentLoopStart = p.ornamentRelease = 0;
        p.ornamentNoiseLen = p.ornamentVolLen = p.ornamentNoiseRate = p.ornamentVolRate = 0;
        auto pitches = [&p](std::initializer_list<int> v, bool loop) {
            int k = 0;
            for (int x : v) p.ornamentPitch[size_t(k++)] = int8_t(x);
            p.ornamentLength = uint8_t(k);
            p.ornamentLoop = loop;
        };
        switch (sh) {
        case Shape::Major: pitches({0, 4, 7}, true); break;
        case Shape::Minor: pitches({0, 3, 7}, true); break;
        case Shape::Octave: pitches({0, 12}, true); break;
        case Shape::Vibrato: pitches({0, 0, 1, 1, 0, 0, -1, -1}, true); break;
        case Shape::Fall: pitches({0, -1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11, -12}, false); break;
        case Shape::Tremolo: {
            constexpr std::array<uint8_t, 4> v = {15, 12, 9, 12};
            std::copy(v.begin(), v.end(), p.ornamentVolume.begin());
            p.ornamentLength = 4;
            p.ornamentLoop = true;
            break;
        }
        case Shape::NoiseBurst: {
            constexpr std::array<uint8_t, 8> v = {15, 14, 13, 12, 12, 12, 12, 12};
            std::copy(v.begin(), v.end(), p.ornamentVolume.begin());
            for (int k = 0; k < 3; ++k) p.ornamentNoise[size_t(k)] = 1;
            p.ornamentLength = 8;
            p.ornamentLoop = false;
            break;
        }
        }
    });
}

// "modRows" holds the letters of the rows shown, "-" when none is (never empty); default "PSNV", all.
bool ModulationWindow::rowShown(char row) const {
    return m_.host_.preference("modRows", "PSNV").find(row) != std::string::npos;
}

void ModulationWindow::setRowShown(char row, bool on) {
    std::string out;
    for (char c : std::string_view("PSNV"))
        if (c == row ? on : rowShown(c)) out += c;
    m_.host_.setPreference("modRows", out.empty() ? "-" : out);
    refresh();
}

bool ModulationWindow::trackerShown() const { return m_.host_.prefOn("modTracker", false); }

void ModulationWindow::setTrackerShown(bool on) {
    m_.host_.setPreference("modTracker", on ? "1" : "0");
    refresh();
}

// One table (modTableText, its newlines removed) per line of the preference.
std::vector<std::string> ModulationWindow::library() const {
    std::vector<std::string> out;
    const std::string t = m_.host_.preference("modTables", "");
    size_t a = 0;
    while (a < t.size()) {
        size_t b = t.find('\n', a);
        if (b == std::string::npos) b = t.size();
        if (b > a) out.push_back(t.substr(a, b - a));
        a = b + 1;
    }
    return out;
}

void ModulationWindow::setLibrary(const std::vector<std::string>& v) {
    std::string t;
    for (const std::string& e : v) {
        if (!t.empty()) t += '\n';
        t += e;
    }
    m_.host_.setPreference("modTables", t);
}

std::vector<std::string> ModulationWindow::libraryNames() const {
    std::vector<std::string> out;
    for (const std::string& e : library()) {
        ymengine::TrackPatch scratch;
        std::string name;
        out.push_back(plugin::applyModTable(e, scratch, &name) ? name : std::string("?"));
    }
    return out;
}

void ModulationWindow::saveToLibrary(const std::string& name) {
    // A table of the same name is replaced; 64 at most, the oldest going first.
    std::string text = plugin::modTableText(patch(), name);
    text.erase(std::remove(text.begin(), text.end(), '\n'), text.end());
    std::vector<std::string> v = library();
    const std::vector<std::string> names = libraryNames();
    for (size_t k = 0; k < names.size(); ++k)
        if (names[k] == name) {
            v[k] = text;
            setLibrary(v);
            return;
        }
    v.push_back(text);
    if (v.size() > 64) v.erase(v.begin());
    setLibrary(v);
}

void ModulationWindow::loadFromLibrary(int k) {
    const std::vector<std::string> v = library();
    if (k < 0 || k >= int(v.size())) return;
    const std::string text = v[size_t(k)];
    editPatch([&text](ymengine::TrackPatch& p) { plugin::applyModTable(text, p); });
}

void ModulationWindow::deleteFromLibrary(int k) {
    std::vector<std::string> v = library();
    if (k < 0 || k >= int(v.size())) return;
    v.erase(v.begin() + k);
    setLibrary(v);
}

void ModulationWindow::copyToTrack(int track) {
    // One undo step per track written; the percussion tracks are left out.
    const ymengine::TrackPatch from = patch();
    for (int t = 0; t < m_.voices(); ++t) {
        if (t == m_.cur_ || (track >= 0 && t != track)) continue;
        const int g = int(plugin::effectiveGenerator(m_.values_, t));
        if (g == int(ymengine::Generator::Digidrum) || g == int(ymengine::Generator::Chipdrum)) continue;
        okCancel_.touch(t);
        UndoEntry e;
        e.kind = UndoEntry::Kind::Track;
        e.index = t;
        m_.host_.session().undo.push(m_.undoEntryLike(e));
        m_.host_.editExtras([t, &from](plugin::NonParamState& s) { plugin::copyModTable(from, s.tracks[size_t(t)].patch); });
    }
    m_.pullExtras();
}

// One undo step of the instrument slot (Kind::Instr), then the table and its sequence rows copied into its patch.
void ModulationWindow::copyToInstrument(int k) {
    if (k < 0 || k >= plugin::kInstruments || !m_.extras_.instruments[size_t(k)].used) return;
    const ymengine::TrackPatch from = patch();
    UndoEntry e;
    e.kind = UndoEntry::Kind::Instr;
    e.insSlots = {k};
    m_.host_.session().undo.push(m_.undoEntryLike(e));
    m_.host_.editExtras([k, &from](plugin::NonParamState& s) { plugin::copyModTable(from, s.instruments[size_t(k)].patch); });
    m_.pullExtras();
    if (okCancel_.snapshot().taken()) {  // the first copy to it only: Cancel puts back what it held at the opening
        const bool seen = std::any_of(insTouched_.begin(), insTouched_.end(), [k](const auto& x) { return x.first == k; });
        const ymengine::TrackPatch& now = m_.extras_.instruments[size_t(k)].patch;
        if (!seen) insTouched_.emplace_back(k, now);
        else
            for (auto& x : insTouched_)
                if (x.first == k) x.second = now;
    }
}

// NSE's or VOL's own speed: Table (0, the table's rate) or 1 to 4 VBL frames per step.
void ModulationWindow::openRowRateMenu(gemui::Button& b, bool volume) {
    std::vector<MenuItem> items;
    for (int k = 0; k <= 4; ++k) {
        MenuItem m;
        m.label = k ? std::to_string(k) + "/frame" : "Table";
        m.tip = k ? "" : "The table's speed";
        m.pick = [this, k, volume] {
            editPatch([k, volume](ymengine::TrackPatch& p) { (volume ? p.ornamentVolRate : p.ornamentNoiseRate) = uint8_t(k); });
        };
        items.push_back(std::move(m));
    }
    m_.trackPopup(b, std::move(items), volume ? patch().ornamentVolRate : patch().ornamentNoiseRate);
}

// Copy, Cut, Paste, Clear, Select all, Select none on the steps.
void ModulationWindow::openEditMenu() {
    std::vector<MenuItem> items;
    const bool sel = selA_ >= 0;
    auto add = [&items](std::string label, std::function<void()> pick, std::string why = {}) {
        MenuItem m;
        m.label = std::move(label);
        if (!why.empty()) {
            m.disabled = true;
            m.why = std::move(why);
        } else {
            m.pick = std::move(pick);
        }
        items.push_back(std::move(m));
    };
    const std::string none = sel ? "" : "No steps selected: drag in the numbers under VOL";
    add("Copy", [this] { copySelection(); }, none);
    add("Cut", [this] { cutSelection(); }, none);
    add("Paste", [this] { paste(); }, clip_ ? "" : "Nothing copied yet");
    add("Clear", [this] { clearSelection(); }, none);
    MenuItem sep;
    sep.separator = true;
    items.push_back(sep);
    add("Select all", [this] { select(0, patch().ornamentLength - 1); });
    add("Select none", [this] { select(-1, -1); }, sel ? "" : "No steps selected");
    m_.popup(edit_, std::move(items), -1);
}

// One submenu per row (Pitch, NSE, VOL, All rows) with every tool and Random; Random asks for its range (Pitch, VOL).
void ModulationWindow::openToolsMenu() {
    struct Named {
        const char* label;
        Tool t;
    };
    static constexpr Named kTools[] = {{"Shift left", Tool::ShiftLeft}, {"Shift right", Tool::ShiftRight},
                                       {"Reverse", Tool::Reverse},      {"Mirror", Tool::Mirror},
                                       {"Scale x2", Tool::Double},      {"Scale x1/2", Tool::Halve},
                                       {"Insert a step", Tool::Insert}, {"Delete the steps", Tool::Delete}};
    struct RowName {
        const char* label;
        Rows rows;
    };
    static constexpr RowName kRowNames[] = {{"Pitch", Rows::Pitch}, {"NSE", Rows::Noise}, {"VOL", Rows::Volume},
                                            {"All rows", Rows::All}};
    std::vector<MenuItem> items;
    for (const RowName& r : kRowNames) {
        MenuItem m;
        m.label = r.label;
        for (const Named& n : kTools) {
            MenuItem t;
            t.label = n.label;
            if (r.rows == Rows::Noise && (n.t == Tool::Double || n.t == Tool::Halve)) {
                t.disabled = true;
                t.why = "NSE is on or off";
            } else {
                t.pick = [this, rows = r.rows, tl = n.t] { tool(rows, tl); };
            }
            m.sub.push_back(std::move(t));
        }
        MenuItem rnd;
        rnd.label = r.rows == Rows::Noise || r.rows == Rows::All ? "Random" : "Random...";
        const Rows rows = r.rows;
        rnd.pick = [this, rows] {
            const uint32_t seed = uint32_t(std::random_device{}());
            if (rows == Rows::Noise || rows == Rows::All) {
                randomize(rows, -12, 12, seed);
                return;
            }
            gemui::Alert::Spec spec;
            spec.lines = {{rows == Rows::Pitch ? "Random pitch, in semitones:" : "Random VOL level:"}};
            spec.fields = {{"Min", rows == Rows::Pitch ? "-12" : std::to_string(kRandomVolMin), 4, 4},
                           {"Max", rows == Rows::Pitch ? "12" : std::to_string(kRandomVolMax), 4, 4}};
            spec.promptButtons();
            spec.input = false;
            gemui::Alert::open(m_.desktop(), std::move(spec), [this, rows, seed](const gemui::Alert::Result& res) {
                if (res.button != gemui::Alert::kPromptOk || res.fields.size() < 2) return;
                size_t u1 = 0, u2 = 0;
                const double lo = gemui::readDecimal(res.fields[0], &u1), hi = gemui::readDecimal(res.fields[1], &u2);
                if (!u1 || !u2 || !std::isfinite(lo) || !std::isfinite(hi)) return;
                randomize(rows, int(std::lround(lo)), int(std::lround(hi)), seed);
            });
        };
        m.sub.push_back(std::move(rnd));
        items.push_back(std::move(m));
    }
    m_.popup(tools_, std::move(items), -1);
}

void ModulationWindow::openShapesMenu() {
    struct Named {
        const char* label;
        Shape s;
    };
    static constexpr Named kShapes[] = {{"Major arpeggio", Shape::Major}, {"Minor arpeggio", Shape::Minor},
                                        {"Octave", Shape::Octave},        {"Vibrato", Shape::Vibrato},
                                        {"Fall", Shape::Fall},            {"Tremolo", Shape::Tremolo},
                                        {"Noise burst", Shape::NoiseBurst}};
    std::vector<MenuItem> items;
    for (const Named& n : kShapes) {
        MenuItem m;
        m.label = n.label;
        m.tip = "Replaces the table (its sequence rows stay)";
        m.pick = [this, s = n.s] { shape(s); };
        items.push_back(std::move(m));
    }
    m_.popup(shapes_, std::move(items), -1);
}

void ModulationWindow::openRowsMenu() {
    struct Named {
        const char* label;
        char row;
    };
    static constexpr Named kRows[] = {{"Pitch", 'P'}, {"Sequence rows", 'S'}, {"NSE", 'N'}, {"VOL", 'V'}};
    std::vector<MenuItem> items;
    for (const Named& n : kRows) {
        MenuItem m;
        m.label = n.label;
        m.checkable = true;
        m.marked = rowShown(n.row);
        m.pick = [this, row = n.row] { setRowShown(row, !rowShown(row)); };
        items.push_back(std::move(m));
    }
    m_.popup(rows_, std::move(items), -1);
}

void ModulationWindow::openLibraryMenu() {
    std::vector<MenuItem> items;
    {
        MenuItem m;
        m.label = "Keep this table...";
        m.tip = "Keep the table in the library under a name (the same name replaces it)";
        m.pick = [this] {
            gemui::Alert::Spec spec;
            spec.lines = {{"Name of the table:"}};
            spec.promptButtons();
            spec.inputText = m_.trackName(m_.cur_);
            spec.inputChars = 24;
            gemui::Alert::open(m_.desktop(), std::move(spec), [this](int button, const std::string& name) {
                if (button == gemui::Alert::kPromptOk && !name.empty()) saveToLibrary(name);
            });
        };
        items.push_back(std::move(m));
    }
    const std::vector<std::string> names = libraryNames();
    MenuItem load, del;
    load.label = "Load";
    del.label = "Delete";
    for (size_t k = 0; k < names.size(); ++k) {
        MenuItem l, d;
        l.label = d.label = names[k];
        l.raw = d.raw = true;
        l.pick = [this, k] { loadFromLibrary(int(k)); };
        d.pick = [this, k] { deleteFromLibrary(int(k)); };
        load.sub.push_back(std::move(l));
        del.sub.push_back(std::move(d));
    }
    if (names.empty()) {
        load.disabled = del.disabled = true;
        load.why = del.why = "The library is empty";
    }
    items.push_back(std::move(load));
    items.push_back(std::move(del));
    MenuItem sep;
    sep.separator = true;
    items.push_back(sep);
    {
        MenuItem m;
        m.label = "Export...";
        m.tip = "Write the table to a file";
        m.pick = [this] {
            Host::FileDialog d;
            d.title = "Export the modulation table";
            d.patterns = "*.json";
            d.name = "table.json";
            const std::string text = plugin::modTableText(patch(), m_.trackName(m_.cur_));
            m_.host_.chooseFileToSave(d, [this, text](const std::string& path) {
                const std::string file = plugin::ensureJson(path);
                if (!file.empty()) m_.writeFile(file, text);
            });
        };
        items.push_back(std::move(m));
    }
    {
        MenuItem m;
        m.label = "Import...";
        m.tip = "Read a table from a file into this track";
        m.pick = [this] {
            Host::FileDialog d;
            d.title = "Import a modulation table";
            d.patterns = "*.json";
            m_.host_.chooseFileToOpen(d, [this](const std::string& path) {
                const std::optional<std::string> text = m_.host_.readFile(path, 1u << 20);
                ymengine::TrackPatch check = patch();
                if (!text || !plugin::applyModTable(*text, check)) {
                    m_.showMessage("This file is not a modulation table.");
                    return;
                }
                editPatch([&text](ymengine::TrackPatch& p) { plugin::applyModTable(*text, p); });
            });
        };
        items.push_back(std::move(m));
    }
    m_.popup(lib_, std::move(items), -1);
}

void ModulationWindow::openCopyMenu() {
    std::vector<MenuItem> items;
    MenuItem tracks;
    tracks.label = "Track";
    for (int t = 0; t < m_.voices(); ++t) {
        if (t == m_.cur_) continue;
        MenuItem m;
        m.label = m_.trackName(t);
        m.raw = true;
        const int g = int(plugin::effectiveGenerator(m_.values_, t));
        if (g == int(ymengine::Generator::Digidrum) || g == int(ymengine::Generator::Chipdrum)) {
            m.disabled = true;
            m.why = "Percussion tracks do not use modulation tables";
        } else {
            m.pick = [this, t] { copyToTrack(t); };
        }
        tracks.sub.push_back(std::move(m));
    }
    if (tracks.sub.empty()) {
        tracks.disabled = true;
        tracks.why = "No other track";
    }
    items.push_back(std::move(tracks));
    {
        MenuItem m;
        m.label = "Every other track";
        m.tip = "The percussion tracks are left out";
        m.pick = [this] { copyToTrack(-1); };
        items.push_back(std::move(m));
    }
    MenuItem sep;
    sep.separator = true;
    items.push_back(sep);
    {
        const int n = m_.trackInstrument(m_.cur_);
        MenuItem m;
        m.label = "Track's instrument";
        if (!n) {
            m.disabled = true;
            m.why = "The track has no instrument";
        } else {
            m.pick = [this, n] { copyToInstrument(n - 1); };
        }
        items.push_back(std::move(m));
    }
    {
        MenuItem m;
        m.label = "Instrument...";
        m.tip = "Copy the table into an instrument, by its number";
        m.pick = [this] {
            gemui::Alert::Spec spec;
            spec.lines = {{"Number of the instrument:"}};
            spec.promptButtons();
            spec.inputChars = 5;
            gemui::Alert::open(m_.desktop(), std::move(spec), [this](int button, const std::string& t) {
                if (button != gemui::Alert::kPromptOk) return;
                size_t used = 0;
                const double v = gemui::readDecimal(t, &used);
                if (!used || !std::isfinite(v)) return;
                const int k = int(std::lround(v)) - 1;
                if (k < 0 || k >= plugin::kInstruments || !m_.extras_.instruments[size_t(k)].used) {
                    m_.showMessage("No instrument under this number.");
                    return;
                }
                copyToInstrument(k);
            });
        };
        items.push_back(std::move(m));
    }
    m_.popup(copyTo_, std::move(items), -1);
}

// The tracker view's keys: arrows, Enter, Page Up/Down (16 steps), Home/End move the cursor; digits (and A-F in
// hexadecimal) type the value of the cursor's cell, shifting the previous digit left until it would leave the range;
// '-' and '+' set the pitch's sign; on NSE 0, 1, N or Space; Delete resets the step.
bool ModulationWindow::trackerKey(const gemui::KeyEvent& e) {
    EditorSession& s = m_.host_.session();
    const bool hex = m_.host_.preference("modTrackerHex", "1") == "1";
    auto move = [&](int line) {
        s.ornCur = std::clamp(line, 0, OrnGrid::kSteps - 1);
        trkNeg_ = false;
        refreshGrid();
        return true;
    };
    switch (e.key) {
    case gemui::Key::Up: return move(s.ornCur - 1);
    case gemui::Key::Down:
    case gemui::Key::Enter: return move(s.ornCur + 1);
    case gemui::Key::PageUp: return move(s.ornCur - 16);
    case gemui::Key::PageDown: return move(s.ornCur + 16);
    case gemui::Key::Home: return move(0);
    case gemui::Key::End: return move(patch().ornamentLength - 1);
    case gemui::Key::Left:
    case gemui::Key::Right:
        if (e.mods.shift) return false;  // channel change
        trkCol_ = std::clamp(trkCol_ + (e.key == gemui::Key::Left ? -1 : 1), 0, ModTracker::kCols - 1);
        trkNeg_ = false;
        refreshGrid();
        return true;
    case gemui::Key::Delete:
    case gemui::Key::Backspace: {
        const int c = s.ornCur;
        editPatch([c](ymengine::TrackPatch& p) {
            p.ornamentPitch[size_t(c)] = 0;
            p.ornamentNoise[size_t(c)] = 0;
            p.ornamentVolume[size_t(c)] = 15;
        });
        return true;
    }
    case gemui::Key::Character: break;
    default: return false;
    }
    if (e.mods.ctrl || e.mods.alt) return false;
    const char32_t ch = e.ch;
    int digit = -1;
    if (ch >= '0' && ch <= '9') digit = int(ch - '0');
    else if (hex && ch >= 'a' && ch <= 'f') digit = int(ch - 'a') + 10;
    else if (hex && ch >= 'A' && ch <= 'F') digit = int(ch - 'A') + 10;
    else if (e.code >= gemui::KeyEvent::kNumpad0 && e.code < gemui::KeyEvent::kNumpad0 + 10)
        digit = e.code - gemui::KeyEvent::kNumpad0;
    const int c = s.ornCur, base = hex ? 16 : 10;
    const ymengine::TrackPatch& p = patch();
    auto write = [this, c](std::function<void(ymengine::TrackPatch&)> fn) {
        editPatch([c, &fn](ymengine::TrackPatch& q) {
            fn(q);
            if (c >= q.ornamentLength) q.ornamentLength = uint8_t(c + 1);  // the table grows up to the step typed
        });
        return true;
    };
    switch (trkCol_) {
    case 0: {
        const int v = p.ornamentPitch[size_t(c)];
        if (ch == '-' || e.code == gemui::KeyEvent::kNumpadSubtract) {
            if (v == 0) {
                trkNeg_ = !trkNeg_;
                return true;
            }
            return write([c, v](ymengine::TrackPatch& q) { q.ornamentPitch[size_t(c)] = int8_t(-v); });
        }
        if (ch == '+' || e.code == gemui::KeyEvent::kNumpadAdd)
            return write([c, v](ymengine::TrackPatch& q) { q.ornamentPitch[size_t(c)] = int8_t(std::abs(v)); });
        if (digit < 0) return false;
        const bool neg = v < 0 || (v == 0 && trkNeg_);
        int mag = std::abs(v) * base + digit;
        if (mag > ymengine::kOrnamentSemis) mag = digit;
        trkNeg_ = neg && mag == 0;  // "-" then "0": the sign waits for the next digit
        const int nv = neg ? -mag : mag;
        return write([c, nv](ymengine::TrackPatch& q) { q.ornamentPitch[size_t(c)] = int8_t(nv); });
    }
    case 1: {
        if (dma()) return true;
        const int code = e.code ? e.code : (ch < 128 ? std::toupper(int(ch)) : 0);
        int nv = -1;
        if (digit == 0 || digit == 1) nv = digit;
        else if (code == 'N' || ch == ' ') nv = p.ornamentNoise[size_t(c)] ? 0 : 1;
        if (nv < 0) return false;
        return write([c, nv](ymengine::TrackPatch& q) { q.ornamentNoise[size_t(c)] = uint8_t(nv); });
    }
    default: {
        if (digit < 0) return false;
        int nv = p.ornamentVolume[size_t(c)] * base + digit;
        if (nv > 15) nv = digit;
        if (nv > 15) return true;
        return write([c, nv](ymengine::TrackPatch& q) { q.ornamentVolume[size_t(c)] = uint8_t(nv); });
    }
    }
}

// The window's own ids, then those of the sequences and the two LFOs.
std::optional<Rect> ModulationWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "ornWin") return bounds();
    struct Named {
        std::string_view id;
        const gemui::Widget* w;
    };
    const Named named[] = {{"ornOn", &on_},     {"ornLen", &len_},     {"ornLenv", &lenv_}, {"ornLoop", &loop_},
                           {"ornRate", &rate_}, {"ornClear", &clear_}, {"ornRange", &range_}, {"orngrid", &grid_},
                           {"ornTrack", &trackSel_},
                           {"ornInsOpen", &insOpen_}, {"ornInsNum", &insNum_}, {"ornInsName", &insName_},
                           {"ornView", &view_}, {"ornSteps", &steps_},
                           {"ornLoopAt", &loopAt_}, {"ornRel", &rel_}, {"ornNseLen", &nseLen_}, {"ornNseRate", &nseRate_},
                           {"ornVolLen", &volLen_}, {"ornVolRate", &volRate_}, {"ornListen", &listen_},
                           {"ornEdit", &edit_}, {"ornTools", &tools_}, {"ornShapes", &shapes_}, {"ornRows", &rows_},
                           {"ornLib", &lib_}, {"ornCopy", &copyTo_}, {"ornTrk", &trk_}, {"ornTracker", &tracker_},
                           {"ornTable", &tab_},
                           {"ornCancel", &okCancel_.cancelButton()}, {"ornOk", &okCancel_.okButton()}};
    for (const Named& n : named)
        if (id == n.id) return n.w->visible() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    if (id.substr(0, 3) == "lfo") return id.substr(0, 4) == "lfo2" ? lfo2_.rectOf(id) : lfo_.rectOf(id);
    return seqx_.rectOf(id);
}

}  // namespace stym::pluginui
