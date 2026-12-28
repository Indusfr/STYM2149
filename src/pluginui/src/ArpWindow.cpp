// STYM2149 — pluginui: Arpeggiator window (on/off, mode, sync, rate, division, octaves, table)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype: handlers of #arpOn, #arpModeSel, #chordSel, #arpOcts, #arpGlideRate, #arpLand,
// #arpRate, #arpLen, #arpgrid and #arpDivs, refreshArpGrid, markArpStep, the Arpeggiator part of refreshUI, setClkMode,
// openArpWin, closeArpWin, the table keys of the keydown handler. Specific to STYM2149: the Sync button (Arp Sync,
// sixth DAW test), Division in place of Rate when the arpeggio follows the tempo, in a menu button with 1/32T
// and 1/64, without Tick with Sync (seventh DAW test), on the row of the mode (eighth DAW test).
#include "pluginui/ArpWindow.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"
#include "ymengine/Pitch.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Color;
using gemui::MenuItem;
using gemui::Rect;
using plugin::Global;
using plugin::Track;
namespace colors = gemui::colors;

namespace {

// Names of the modes, in the order of ymengine::ArpMode: the prototype's (ARPMODES), then those.
constexpr std::array<const char*, ymengine::kArpModeCount> kArpModes = {
    "Up", "Down", "UpDn", "Order", "Random", "Table", "Converge", "Diverge", "UpDn+", "Walk"};
constexpr std::array<const char*, ymengine::kArpModeCount> kArpModeTips = {
    "Lowest note to highest",
    "Highest note to lowest",
    "Up then down, the ends played once",
    "In the order the keys were pressed",
    "A note at random at each step",
    "The offsets of the table on the last note played",
    "The outer notes first, then inwards",
    "From the middle outwards",
    "Up then down, the top and bottom notes played twice",
    "Random walk: one note up or down at each step",
};
constexpr std::array<const char*, 3> kOctDirs = {"Up", "Down", "Both"};
constexpr std::array<const char*, 3> kOctDirTips = {
    "The octaves above the notes held",
    "The octaves below the notes held",
    "The octaves around the notes held",
};
constexpr const char* kLibPref = "arpLibrary";  // host preference of the table library (see ArpWindow::library)

// #arpDivs in a menu button: the divisions of kArpDivisionTicks in musical order (kArpDivisionOrder);
// divisions of the MIDI clock, or of the tempo with Sync, where Tick is not offered.
constexpr const char* kDivisionTip = "Arpeggio step: a division of the tempo, or of the MIDI clock (Tick: one clock pulse)";
constexpr const char* kSyncTip =
    "Sync to the tempo: one step per Division, at the host's tempo in a DAW, the sequencer's otherwise; "
    "off: Rate in Hz";
constexpr const char* kSyncMidiTip = "MIDI ext: the arpeggio follows the incoming MIDI clock";

constexpr std::array<const char*, ymengine::kArpOctavesMax> kOctaveTips = {
    "One octave: the arpeggio stays within the chord as written",
    "Two octaves: the chord repeats an octave higher before looping",
    "Three octaves: a wide sweep, at the cost of very high notes",
    "Four octaves: the widest sweep",
};
constexpr int kSmallPx = 8;  // the small font (6x6)

constexpr double kSliderW = 129;  // input[type=range]: default width, counted in the content width
// Gap between the items of a row, margin of a row, padding of .mixbody.
constexpr double kGap = 8, kRowMargin = 6, kPad = 8;
// The switches' column: 24 px from the values, one switch every 22 px.
constexpr double kColumnGap = 24, kSwitchH = 22;
constexpr double kDivMargin = 8;  // between Sync and Division on the row of the mode

// Number at the start of a typed value, rounded and brought within the slider's range; nullopt when there is none.
std::optional<double> parseValue(const gemui::Slider& s, const std::string& txt) {
    size_t used = 0;
    const double raw = gemui::readDecimal(txt, &used);
    if (used == 0 || !std::isfinite(raw)) return std::nullopt;
    return std::clamp(std::round(raw), s.min(), s.max());
}

}  // namespace

// ------------------------------------------------------------------------------------------- ArpGrid

void ArpGrid::setState(const std::array<int8_t, kSteps>& table, int length, int play, int cursorStep, int cursorRow) {
    if (table == table_ && length == length_ && play == play_ && cursorStep == curStep_ && cursorRow == curRow_)
        return;
    table_ = table;
    length_ = length;
    play_ = play;
    curStep_ = cursorStep;
    curRow_ = cursorRow;
    repaint();
}

Rect ArpGrid::cellRect(int step, int row) const noexcept {
    const Rect r = bounds();
    return {r.x + kBorder + kLabelW + 1 + step * (kCellW + 1), r.y + kBorder + row * (kCellH + 1), kCellW, kCellH};
}

void ArpGrid::paint(gemui::Painter& p) {
    // Black background: border, rules between the cells, label column. Row 0 at the top is +24 semitones; a step is lit
    // on the row of its offset. Labels in the small font, every other row.
    const Rect r = bounds();
    p.fill(r, colors::kBlack);
    const gemui::RawText raw(true);
    const bool mono = !gemui::falconLook() && !gemui::prototypeLook();
    for (int row = 0; row < kRows; ++row) {
        const int off = offsetOf(row);
        if (off % 2 == 0) {
            const Rect lab{r.x + kBorder, r.y + kBorder + row * (kCellH + 1), kLabelW, kCellH};
            const std::string t = (off > 0 ? "+" : "") + std::to_string(off);  // semitones in decimal
            const double tw = gemui::Font::width(t, kSmallPx, 0, gemui::Face::kSmall);
            p.text(t, lab.x + (lab.w - tw) / 2, lab.y + 0.5, kSmallPx, colors::kWhite, 0, gemui::Face::kSmall);
        }
        for (int c = 0; c < kSteps; ++c) {
            const Rect cr = cellRect(c, row);
            const bool dim = c >= length_;
            const bool onc = !dim && table_[size_t(c)] == off;
            const bool play = c == play_;
            const bool cur = c == curStep_ && row == curRow_;
            // .dim: the whole cell at 35 % over the black background of the grid.
            auto shade = [dim](Color k) { return dim ? gemui::mix(k, colors::kBlack, 0.35) : k; };
            // Monochrome (Indus, 02/12/2026, choice C a shade darker): the step played grey, its note black.
            const Color bg = play ? (mono ? (onc ? colors::kBlack : kPlayMono) : onc ? kPlayNote : colors::kGreen)
                             : onc ? colors::kBlack
                                   : c % 4 == 0 || off == 0 ? kQtr : colors::kWhite;
            p.fill(cr, shade(bg));
            Rect inner = cr;  // padding box (inside the border)
            if (onc) {
                p.fill({cr.x, cr.y, cr.w, 1}, colors::kWhite);
                p.fill({cr.x, cr.bottom() - 1, cr.w, 1}, colors::kWhite);
                p.fill({cr.x, cr.y, 1, cr.h}, colors::kWhite);
                inner = {cr.x + 1, cr.y + 1, cr.w - 1, cr.h - 2};
            }
            if (cur) {
                // box-shadow inset: green frame inside the padding box (2 px in rows of 7).
                const int k = 2;
                // monochrome: black, white on a note
                const Color g = shade(!mono ? colors::kGreen : onc ? colors::kWhite : colors::kBlack);
                p.fill({inner.x, inner.y, inner.w, std::min(k, inner.h)}, g);
                p.fill({inner.x, std::max(inner.y, inner.bottom() - k), inner.w, std::min(k, inner.h)}, g);
                p.fill({inner.x, inner.y, std::min(k, inner.w), inner.h}, g);
                p.fill({std::max(inner.x, inner.right() - k), inner.y, std::min(k, inner.w), inner.h}, g);
            }
        }
    }
}

int ArpGrid::stepAt(gemui::Point p, int* row, bool clamp) const noexcept {
    // Cell under the pointer; the rules and the label column are not cells (no dataset.col). clamp: the nearest cell
    // (a drag).
    const Rect r = bounds();
    int rx = int(std::floor(p.x)) - (r.x + kBorder + kLabelW + 1);
    int ry = int(std::floor(p.y)) - (r.y + kBorder);
    if (clamp) {
        rx = std::clamp(rx, 0, kSteps * (kCellW + 1) - 2);
        ry = std::clamp(ry, 0, kRows * (kCellH + 1) - 2);
        *row = std::min(ry / (kCellH + 1), kRows - 1);
        return std::min(rx / (kCellW + 1), kSteps - 1);
    }
    if (rx < 0 || ry < 0) return -1;
    const int c = rx / (kCellW + 1), k = ry / (kCellH + 1);
    if (c >= kSteps || k >= kRows || rx % (kCellW + 1) >= kCellW || ry % (kCellH + 1) >= kCellH) return -1;
    *row = k;
    return c;
}

void ArpGrid::mouseDown(const gemui::MouseEvent& e) {
    // pointerdown: writes the step if it is within the length.
    int row = 0;
    const int c = stepAt(e.pos, &row);
    lastStep_ = lastRow_ = -1;
    if (c < 0 || c >= length_) return;
    lastStep_ = c;
    lastRow_ = row;
    if (onWrite) onWrite(c, offsetOf(row), true);
}

void ArpGrid::mouseDrag(const gemui::MouseEvent& e) {
    // Drawn with the mouse: each cell the pointer moves to, within the length.
    if (lastStep_ < 0) return;
    int row = 0;
    const int c = stepAt(e.pos, &row, true);
    if (c >= length_ || (c == lastStep_ && row == lastRow_)) return;
    lastStep_ = c;
    lastRow_ = row;
    if (onWrite) onWrite(c, offsetOf(row), false);
}

gemui::Pointer ArpGrid::pointerAt(gemui::Point p) const noexcept {
    int row = 0;
    const int c = stepAt(p, &row);
    return c >= 0 && c < length_ ? gemui::Pointer::Hand : gemui::Pointer::Arrow;  // .dim: cursor:default
}

// ------------------------------------------------------------------------------------------- ArpRows

void ArpRows::setState(const ymengine::TrackArp& a, int play) {
    if (a == arp_ && play == play_) return;
    arp_ = a;
    play_ = play;
    repaint();
}

Rect ArpRows::cellRect(int step, int row) const noexcept {
    const Rect r = bounds();
    return {r.x + kBorder + kLabelW + 1 + step * (kCellW + 1), r.y + kBorder + row * (kCellH + 1), kCellW, kCellH};
}

int ArpRows::value(const ymengine::TrackArp& a, int row, int step) noexcept {
    const size_t k = size_t(std::clamp(step, 0, kSteps - 1));
    return row == kVol ? a.vol[k] : row == kGate ? a.gate[k] : a.ratchet[k];
}

// Labels VOL, GAT, RAT; each cell a bar (VOL / 15, GAT / 100) with its value written over it, or the ratchet's
// number; the played step green, every 4th step shaded, steps past the length darkened.
void ArpRows::paint(gemui::Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kBlack);
    const gemui::RawText raw(true);
    static constexpr std::array<const char*, kRows> kLabels = {"VOL", "GAT", "RAT"};
    const bool mono = !gemui::falconLook() && !gemui::prototypeLook();
    const int len = std::clamp<int>(arp_.length, 1, kSteps);
    for (int row = 0; row < kRows; ++row) {
        const Rect lab{r.x + kBorder, r.y + kBorder + row * (kCellH + 1), kLabelW, kCellH};
        const double tw = gemui::Font::width(kLabels[size_t(row)], kSmallPx, 0, gemui::Face::kSmall);
        p.text(kLabels[size_t(row)], lab.x + (lab.w - tw) / 2, lab.y + (lab.h - 6) / 2, kSmallPx, colors::kWhite, 0,
               gemui::Face::kSmall);
        for (int c = 0; c < kSteps; ++c) {
            const Rect cr = cellRect(c, row);
            const bool dim = c >= len;
            auto shade = [dim](Color k) { return dim ? gemui::mix(k, colors::kBlack, 0.35) : k; };
            const Color bg = c == play_ ? (mono ? ArpGrid::kPlayMono : colors::kGreen)
                             : c % 4 == 0 ? ArpGrid::kQtr
                                          : colors::kWhite;
            p.fill(cr, shade(bg));
            const int v = value(arp_, row, c);
            if (row == kRatchet) {
                const std::string t = std::to_string(v);
                const double w = gemui::Font::width(t, kSmallPx, 0, gemui::Face::kSmall);
                p.text(t, cr.x + (cr.w - w) / 2, cr.y + (cr.h - 6) / 2, kSmallPx, shade(colors::kBlack), 0,
                       gemui::Face::kSmall);
            } else {
                const double f = row == kVol ? v / 15.0 : v / 100.0;
                const int h = int(std::round(f * (cr.h - 2)));
                const Rect bar{cr.x + 3, cr.bottom() - 1 - h, cr.w - 6, h};
                if (h > 0) p.fill(bar, shade(colors::kBlack));
                // The value in figures too (Indus, 11/12/2026 20:16): black on the cell, in the cell's
                // colour where the bar covers it, so it reads at every height.
                // Tightened by one pixel per letter beyond two, as the Modulation's VOL: 100 within the bar.
                const std::string t = std::to_string(v);
                const double sp = t.size() > 2 ? -1 : 0;
                const double w = gemui::Font::width(t, kSmallPx, sp, gemui::Face::kSmall);
                const double tx = cr.x + (cr.w - w) / 2, ty = cr.y + (cr.h - 6) / 2;
                p.text(t, tx, ty, kSmallPx, shade(colors::kBlack), sp, gemui::Face::kSmall);
                if (h > 0) {
                    const gemui::ClipScope inBar(p, bar);
                    p.text(t, tx, ty, kSmallPx, shade(bg), sp, gemui::Face::kSmall);
                }
            }
        }
    }
}

int ArpRows::stepAt(gemui::Point p, int* row, double* fy) const noexcept {
    const Rect r = bounds();
    const int rx = int(std::floor(p.x)) - (r.x + kBorder + kLabelW + 1);
    const int ry = int(std::floor(p.y)) - (r.y + kBorder);
    if (rx < 0 || ry < 0) return -1;
    const int c = rx / (kCellW + 1), k = ry / (kCellH + 1);
    if (c >= kSteps || k >= kRows) return -1;
    *row = k;
    *fy = std::clamp(double(p.y - (r.y + kBorder + k * (kCellH + 1))) / kCellH, 0.0, 1.0);
    return c;
}

int ArpRows::valueAt(int row, double fy) const noexcept {
    if (row == kVol) return int(std::round((1 - fy) * 15));
    return std::clamp(int(std::round((1 - fy) * 18)) * 5 + 10, ymengine::kArpGateMin, 100);  // steps of 5 %
}

// Within the length only. RAT cycles 1 -> 4; VOL and GAT take the pointer's height. The right button opens the row's
// box.
void ArpRows::mouseDown(const gemui::MouseEvent& e) {
    int row = 0;
    double fy = 0;
    const int c = stepAt(e.pos, &row, &fy);
    dragRow_ = -1;
    if (c < 0 || c >= std::clamp<int>(arp_.length, 1, kSteps)) return;
    // A right click opens the row's box: VOL and GAT the Piano Roll's (Indus, 22/11/2026 13:32), RAT one as
    // VOL's (13:46).
    if (e.button == gemui::MouseButton::Right) {
        if (onMenu) onMenu(row, c, cellRect(c, row));
        return;
    }
    dragRow_ = row;
    if (row == kRatchet) {
        dragValue_ = value(arp_, row, c) % ymengine::kArpRatchetMax + 1;
    } else {
        dragValue_ = valueAt(row, fy);
    }
    if (onSet) onSet(row, c, dragValue_);
    if (onAudition && e.button == gemui::MouseButton::Left) onAudition(c);
}

// A tooltip for each row, on its label and on its cells (Indus, 22/11/2026 13:41).
std::string ArpRows::tipAt(gemui::Point p) const {
    const Rect r = bounds();
    const int ry = int(std::floor(p.y)) - (r.y + kBorder);
    if (ry < 0 || p.x < r.x) return {};
    switch (std::min(ry / (kCellH + 1), kRows - 1)) {
    case kVol:
        return "VOL: the step's volume, 0 to 15 (0: silent). Click or drag: the height of the pointer; right click: "
               "its value box";
    case kGate:
        return "GAT: how long the step's note lasts, 10 to 100 % of the step (100: held to the next step). Click or "
               "drag: the height of the pointer; right click: its value box";
    default:
        return "RAT: how many notes the step plays, 1 to 4 (ratchet). Click: one more; right click: its value box";
    }
}

// The drag stays in the row it started in: VOL and GAT follow the height, RAT copies the first value.
void ArpRows::mouseDrag(const gemui::MouseEvent& e) {
    if (dragRow_ < 0) return;
    const Rect r = bounds();
    const int rx = int(std::floor(e.pos.x)) - (r.x + kBorder + kLabelW + 1);
    const int c = std::clamp(rx / (kCellW + 1), 0, kSteps - 1);
    if (c >= std::clamp<int>(arp_.length, 1, kSteps)) return;
    int v = dragValue_;
    if (dragRow_ != kRatchet) {
        const double top = r.y + kBorder + dragRow_ * (kCellH + 1);
        v = valueAt(dragRow_, std::clamp(double(e.pos.y - top) / kCellH, 0.0, 1.0));
    }
    if (value(arp_, dragRow_, c) != v && onSet) onSet(dragRow_, c, v);
}

gemui::Pointer ArpRows::pointerAt(gemui::Point p) const noexcept {
    int row = 0;
    double fy = 0;
    const int c = stepAt(p, &row, &fy);
    return c >= 0 && c < std::clamp<int>(arp_.length, 1, kSteps) ? gemui::Pointer::Hand : gemui::Pointer::Arrow;
}

// ------------------------------------------------------------------------------------------- construction

ArpWindow::ArpWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), 177, 90});
}

// Creates and styles every control once; refresh() fills them in.
void ArpWindow::build() {
    // Prototype ids of the sliders and buttons that MIDI learn can learn.
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
            {&on_, "arpOn"}, {&mode_, "arpModeSel"}, {&sync_, "arpSync"}, {&rate_, "arpRate"},
            {&track_, "arpGlideRate"}, {&land_, "arpLand"}, {&len_, "arpLen"}, {&chord_, "chordSel"},
            {&latch_, "arpLatch"}, {&keySync_, "arpKeySync"}, {&swing_, "arpSwing"}})
        w->setId(id);
    setTitle("ARPEGGIATOR");
    // 12 px .hint: 6×6 font, at the width of the prototype's 12 px font.
    for (gemui::Label* l : {&hint_, &gridHint_, &note_}) {
        l->setFace(gemui::Face::kSmall);
        l->setColor(colors::kHint);
    }
    mode_.setTip("Order in which the notes are played");
    rate_.setRange(4, 200, 1);
    rate_.setTip("Arpeggio speed in Hz");
    ratev_.setMinChars(3);  // #arpRatev{min-width:3ch}
    ratev_.setMask("999");
    // Track and Land name the two glissando behaviours and stay in English: "Track" is translated as the noun (a
    // track of the project) elsewhere in the interface.
    track_.setRaw(true);
    land_.setRaw(true);
    track_.setTip("Slide follows: during a glissando, the arpeggio rate rises with the pitch");
    land_.setTip(
        "Land: on the last tick of a glissando, fall back to the root so the target note joins without a jump");
    div_.setTip(kDivisionTip);
    oct_.setPopup(true);
    oct_.setTip("Octaves: how many the arpeggio spans, 1 to 4");
    len_.setRange(1, ArpGrid::kSteps, 1);
    len_.setTip("Number of steps in the arpeggio table");
    lenv_.setMinChars(2);  // #arpLenv{min-width:2ch}
    lenv_.setMask("99");
    chord_.setTip("Fill the arpeggio table with a chord");
    latch_.setTip("Latch: the notes keep playing once the keys are up, until a new chord");
    keySync_.setTip("Key sync: each key pressed starts the arpeggio again from its first step (off: it keeps its place)");
    swing_.setRange(0, ymengine::kArpSwingMax, 1);
    swing_.setTip("Swing: the even steps played later, by a share of a step (0 to 75 %)");
    // What a Replay BIN plays of the arpeggio: the export report names what it leaves out.
    note_.setTip("STYMREPL plays the arpeggio on the steps of Jxx (ARP row). Random and Random walk play Up; a VOL of "
                 "1 to 14 plays 15; GAT, RAT, Swing, Track, Land and the MIDI clock are left out");
    swingv_.setMinChars(2);
    swingv_.setMask("99");
    octDir_.setTip("Where the octaves go: above, below or around the notes held");
    tools_.setTip("Shift, transpose, reverse, mirror, copy or paste the steps");
    lib_.setTip("Save the steps as a table of the library, or load one");

    on_.setCheckLook(true);  // On, then its check box (Indus, 19/11/2026 05:36)
    std::vector<gemui::Widget*> ws = {&labOn_, &on_,    &hint_,  &labMode_, &mode_,   &sync_,   &labRate_, &rate_,
                                      &ratev_, &hz_,    &track_,   &land_,   &labDiv_, &labOct_,  &labSteps_,
                                      &len_,   &lenv_,  &chord_,   &grid_,   &gridHint_, &div_,
                                      &latch_, &keySync_, &labSwing_, &swing_, &swingv_, &pct_, &octDir_,
                                      &tools_, &lib_,   &rows_,    &note_};
    ws.push_back(&oct_);
    for (gemui::Widget* w : ws) add(*w);
    // The switches as check boxes after their names (Indus, 22/11/2026 13:57): a click on the name as on the
    // box; the name greyed with it.
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, Button*>>{
             {&labSync_, &sync_}, {&labTrack_, &track_}, {&labLand_, &land_}, {&labLatch_, &latch_},
             {&labKeySync_, &keySync_}}) {
        add(*l);
        b->setCheckLook(true);
        l->bind(*b);
    }
}

// On, Sync and Rate are host parameters (MainWindow::set, bindSlider); the arpeggio's own settings go through editArp
// (one undo step of the track per gesture); Division is a project setting in NonParamState::global.
void ArpWindow::wire() {
    onClose = [this] { m_.syncWindowButtons(); };  // closeArpWin
    // OK and Cancel (Indus, 18/11/2026, point 9): Cancel puts back the arpeggio of every track the window
    // showed (On, Rate and its settings), Sync and Division.
    okCancel_.build(*this, "arp",
                    "Cancel: put back the arpeggios as they were when the window opened, on every track it showed, then "
                    "close it",
                    {},  // OK: the snapshot forgotten, the window closed (its onClose syncs the window buttons)
                    [this] {
                        const OkCancel& oc = okCancel_;
                        std::vector<int> back;  // the tracks put back (putBack forgets them)
                        for (int t = 0; t < plugin::kTracks; ++t)
                            if (oc.touched(t)) back.push_back(t);
                        okCancel_.putBack(
                            m_, {[&oc](int i) {
                                     if (i == plugin::paramIndex(Global::ArpSync)) return true;
                                     for (int t = 0; t < plugin::kTracks; ++t)
                                         if (oc.touched(t) && (i == plugin::paramIndex(t, Track::ArpOn) ||
                                                               i == plugin::paramIndex(t, Track::ArpRate)))
                                             return true;
                                     return false;
                                 },
                                 [&oc](plugin::NonParamState& now, const plugin::NonParamState& before) {
                                     now.global.arpDivision = before.global.arpDivision;
                                     for (int t = 0; t < plugin::kTracks; ++t)
                                         if (oc.touched(t)) now.tracks[size_t(t)].arp = before.tracks[size_t(t)].arp;
                                 }});
                        // The instruments of the tracks put back follow them (review 27/11/2026).
                        m_.pullExtras();
                        for (const int t : back) m_.syncInstrument(t);
                        close();
                    });
    on_.onClick = [this] {
        if (drum()) return;  // drums: not applicable
        const bool now = !on();
        m_.set(Track::ArpOn, now ? 1.0f : 0.0f);
        if (!now) m_.host_.screenMidi(0xB0, 123, 0);  // allOff: the stopped arpeggio leaves nothing sounding
    };
    mode_.setPopup(true);  // a GEM pop-up button, with its shadow
    mode_.onClick = [this] {
        // Table last, under a rule (Indus, 18/11/2026 06:35): the modes that follow the keys, then the one
        // that follows its own steps.
        std::vector<MenuItem> items;
        int cur = -1;
        auto add = [&](int i) {
            if (i == int(arp().mode)) cur = int(items.size());
            MenuItem m;
            m.label = kArpModes[size_t(i)];
            m.tip = kArpModeTips[size_t(i)];
            m.pick = [this, i] { editArp([i](ymengine::TrackArp& a) { a.mode = ymengine::ArpMode(i); }); };
            items.push_back(std::move(m));
        };
        const int table = int(ymengine::ArpMode::Table);
        for (int i = 0; i < int(kArpModes.size()); ++i)
            if (i != table) add(i);
        items.push_back(MenuItem::separatorItem());
        add(table);
        cur = MenuItem::pickIndex(items, cur);  // Table after the rule
        m_.trackPopup(mode_, std::move(items), cur);
    };
    sync_.onClick = [this] {
        if (m_.iv(Global::ArpClock) == 1) return;  // MIDI ext: the MIDI clock
        m_.set(Global::ArpSync, m_.iv(Global::ArpSync) == 1 ? 0.0f : 1.0f);
    };
    m_.bindSlider(rate_, [this](double v) { m_.set(Track::ArpRate, float(v)); });
    ratev_.onCommit = [this](const std::string& t) {
        const auto v = parseValue(rate_, t);
        if (!v) return false;
        m_.set(Track::ArpRate, float(*v));
        return true;
    };
    track_.onClick = [this] { editArp([](ymengine::TrackArp& a) { a.track = !a.track; }); };
    land_.onClick = [this] { editArp([](ymengine::TrackArp& a) { a.land = !a.land; }); };
    div_.setPopup(true);  // a GEM pop-up button, with its shadow
    div_.onClick = [this] {
        // sendClk: the musical order; Tick only on the MIDI clock, shown unchecked if a project kept it.
        const bool midi = m_.iv(Global::ArpClock) == 1;
        const int now = plugin::arpDivisionIndex(m_.extras_.global.arpDivision);
        std::vector<MenuItem> items;
        int checked = -1;
        for (const int i : plugin::kArpDivisionOrder) {
            if (i == plugin::kArpDivisionTick && !midi) continue;
            if (i == now) checked = int(items.size());
            MenuItem m;
            m.label = std::string(plugin::kArpDivisionLabels[size_t(i)]);
            // A setting of the project in the state, no longer a host parameter.
            m.pick = [this, i] {
                const uint8_t ticks = plugin::kArpDivisionTicks[size_t(i)];
                m_.host_.editExtras([ticks](plugin::NonParamState& s) { s.global.arpDivision = ticks; });
                m_.pullExtras();
            };
            items.push_back(std::move(m));
        }
        m_.popup(div_, std::move(items), checked);
    };
    oct_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (int k = 0; k < ymengine::kArpOctavesMax; ++k) {
            gemui::MenuItem m;
            m.label = std::to_string(k + 1);
            m.tip = kOctaveTips[size_t(k)];
            m.pick = [this, k] { editArp([k](ymengine::TrackArp& a) { a.octaves = uint8_t(k + 1); }); };
            items.push_back(std::move(m));
        }
        m_.trackPopup(oct_, std::move(items), std::clamp(int(arp().octaves), 1, ymengine::kArpOctavesMax) - 1);
    };

    // Step count: state that cannot be automated (the held slider is not read back).
    len_.onGestureStart = [this] { m_.dragging_ = &len_; };
    len_.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        m_.refresh();
    };
    len_.onChange = [this](double v) { setLength(int(v)); };
    lenv_.onCommit = [this](const std::string& t) {
        const auto v = parseValue(len_, t);
        if (!v) return false;
        setLength(int(*v));
        return true;
    };
    chord_.onClick = [this] {
        // An action, not a state: the menu has no checked entry; the table takes the chord, the length its number of
        // notes.
        std::vector<MenuItem> items;
        for (int i = 0; i < int(ymengine::kChords.size()); ++i) {
            MenuItem m;
            m.label = std::string(ymengine::kChords[size_t(i)].name);
            m.pick = [this, i] {
                const ymengine::Chord& c = ymengine::kChords[size_t(i)];
                editArp([&c](ymengine::TrackArp& a) {
                    a.table.fill(0);
                    for (int j = 0; j < c.count; ++j) a.table[size_t(j)] = c.offsets[size_t(j)];
                    a.length = c.count;
                });
            };
            items.push_back(std::move(m));
        }
        gemui::pickOnlyWhile(items, m_.stillFocused());  // the table of the track the menu was opened on
        // chordCols = 1: the 39 chords in as many columns as needed.
        gemui::MenuList::open(m_.desk_, std::move(items), -1, chord_.box(), false, true);
    };
    grid_.onWrite = [this](int step, int offset, bool first) {
        editArp([step, offset](ymengine::TrackArp& a) { a.table[size_t(step)] = int8_t(offset); });
        if (first) audition(step);
    };
    latch_.onClick = [this] {
        const bool now = !arp().latch;
        editArp([now](ymengine::TrackArp& a) { a.latch = now; });
        if (!now) m_.host_.screenMidi(0xB0, 123, 0);  // the notes latched let go
    };
    keySync_.onClick = [this] { editArp([](ymengine::TrackArp& a) { a.keySync = !a.keySync; }); };
    swing_.onGestureStart = [this] { m_.dragging_ = &swing_; };
    swing_.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        m_.refresh();
    };
    swing_.onChange = [this](double v) {
        if (int(v) != arp().swing) editArp([v](ymengine::TrackArp& a) { a.swing = uint8_t(v); });
    };
    swingv_.onCommit = [this](const std::string& t) {
        const auto v = parseValue(swing_, t);
        if (!v) return false;
        editArp([v](ymengine::TrackArp& a) { a.swing = uint8_t(*v); });
        return true;
    };
    octDir_.setPopup(true);
    octDir_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = 0; i < int(kOctDirs.size()); ++i) {
            MenuItem m;
            m.label = kOctDirs[size_t(i)];
            m.tip = kOctDirTips[size_t(i)];
            m.pick = [this, i] { editArp([i](ymengine::TrackArp& a) { a.octDir = ymengine::ArpOctDir(i); }); };
            items.push_back(std::move(m));
        }
        m_.trackPopup(octDir_, std::move(items), int(arp().octDir));
    };
    tools_.setPopup(true);
    tools_.onClick = [this] {
        struct T {
            const char* label;
            Tool t;
            bool sep;
        };
        static constexpr std::array<T, 10> kTools = {{{"Shift left", Tool::ShiftLeft, false},
                                                      {"Shift right", Tool::ShiftRight, false},
                                                      {"Transpose up", Tool::Up, true},
                                                      {"Transpose down", Tool::Down, false},
                                                      {"Octave up", Tool::OctaveUp, false},
                                                      {"Octave down", Tool::OctaveDown, false},
                                                      {"Reverse", Tool::Reverse, true},
                                                      {"Mirror", Tool::Mirror, false},
                                                      {"Copy", Tool::Copy, true},
                                                      {"Paste", Tool::Paste, false}}};
        std::vector<MenuItem> items;
        for (const T& t : kTools) {
            if (t.sep) {
                MenuItem sep;
                sep.separator = true;
                items.push_back(std::move(sep));
            }
            MenuItem m;
            m.label = t.label;
            m.disabled = t.t == Tool::Paste && !clip_;
            m.pick = [this, k = t.t] {
                m_.armCur();
                tool(k);
            };
            items.push_back(std::move(m));
        }
        m_.trackPopup(tools_, std::move(items), -1);
    };
    lib_.setPopup(true);
    lib_.onClick = [this] {
        std::vector<MenuItem> items;
        MenuItem save;
        save.label = "Save table...";
        save.pick = [this] {
            gemui::Alert::Spec spec;
            spec.lines = {{"Name of the table:"}};
            spec.promptButtons();
            spec.inputChars = 16;
            gemui::Alert::open(m_.desk_, std::move(spec), [this](int button, const std::string& t) {
                if (button == gemui::Alert::kPromptOk) saveToLibrary(t);
            });
        };
        items.push_back(std::move(save));
        const std::vector<std::string> names = libraryNames();
        if (!names.empty()) {
            MenuItem sep;
            sep.separator = true;
            items.push_back(std::move(sep));
            MenuItem del;
            del.label = "Delete";
            for (int i = 0; i < int(names.size()); ++i) {
                MenuItem m;
                m.label = names[size_t(i)];
                m.raw = true;
                m.pick = [this, i] {
                    m_.armCur();
                    loadFromLibrary(i);
                };
                items.push_back(m);
                m.pick = [this, i] { removeFromLibrary(i); };
                del.sub.push_back(std::move(m));
            }
            MenuItem sep2;
            sep2.separator = true;
            items.push_back(std::move(sep2));
            items.push_back(std::move(del));
        }
        gemui::pickOnlyWhile(items, m_.stillFocused());
        m_.trackPopup(lib_, std::move(items), -1);
    };
    rows_.onSet = [this](int row, int step, int value) { setStepValue(row, step, value); };
    rows_.onAudition = [this](int step) { audition(step); };
    // The Piano Roll's boxes on a right click (Indus, 22/11/2026 13:32): VOL its slider 0-15 (a right click
    // on it 15), GAT its Gate box from kArpGateMin to 100 %, Default setting 100 % back.
    rows_.onMenu = [this](int row, int step, const Rect& cell) {
        gemui::Desktop& d = m_.desktop();
        d.closePopups();
        const ymengine::TrackArp& a = arp();
        auto set = [this, row, step, t0 = m_.cur_](int v) {
            if (m_.cur_ == t0) setStepValue(row, step, v);  // not another track's table, focused meanwhile
        };
        if (row == ArpRows::kVol) {
            d.openPopup(makeVolumePopup(a.vol[size_t(step)], std::move(set), cell, d.width(), d.height()));
            return;
        }
        if (row == ArpRows::kRatchet) {  // 1 to 4 notes, a right click on the slider 1
            SliderPopupSpec spec;
            spec.min = spec.reset = 1;
            spec.max = ymengine::kArpRatchetMax;
            spec.value = a.ratchet[size_t(step)];
            spec.set = std::move(set);
            d.openPopup(makeSliderPopup(std::move(spec), cell, d.width(), d.height()));
            return;
        }
        auto apply = [this, row, step, t0 = m_.cur_](bool def, int typed) {
            if (m_.cur_ == t0) setStepValue(row, step, def ? 100 : typed);
        };
        d.openPopup(makeGatePopup(a.gate[size_t(step)], ymengine::kArpGateMin, "Default",
                                  "100 %: the note held to the next step", std::move(apply), cell, d.width()));
    };
}

// -------------------------------------------------------------------------------------------

// Clamped to the row's range: VOL 0-15, GAT kArpGateMin-100, RAT 1-kArpRatchetMax.
void ArpWindow::setStepValue(int row, int step, int value) {
    if (step < 0 || step >= ArpRows::kSteps) return;
    editArp([row, step, value](ymengine::TrackArp& a) {
        const size_t k = size_t(step);
        if (row == ArpRows::kVol) a.vol[k] = uint8_t(std::clamp(value, 0, 15));
        else if (row == ArpRows::kGate) a.gate[k] = uint8_t(std::clamp(value, ymengine::kArpGateMin, 100));
        else a.ratchet[k] = uint8_t(std::clamp(value, 1, ymengine::kArpRatchetMax));
    });
}

void ArpWindow::audition(int step) {
    // The step's note on the focused track's own sound (not through the arpeggio): middle C plus the offset of the
    // table in Table mode, at the step's volume as the arpeggio plays it (0 to 15 as an accent of 0 to 127; the
    // engine's preview level is seqLevel(track, accent × 15)); a step of volume 0 plays nothing.
    if (drum() || step < 0 || step >= ArpGrid::kSteps) return;
    const ymengine::TrackArp& a = arp();
    const int off = a.mode == ymengine::ArpMode::Table ? a.table[size_t(step)] : 0;
    const int vol = std::min<int>(a.vol[size_t(step)], 15);
    if (vol == 0) return;
    m_.host_.seqCommand(Host::SeqCommand::Preview, m_.cur_, std::clamp(60 + off, 0, 127), (vol * 127 + 7) / 15);
}

void ArpWindow::tool(Tool t) {
    using ymengine::TrackArp;
    if (t == Tool::Copy) {
        clip_ = arp();
        return;
    }
    if (t == Tool::Paste && !clip_) return;
    const TrackArp clip = clip_.value_or(TrackArp{});
    editArp([t, &clip](TrackArp& a) {
        const int len = std::clamp<int>(a.length, 1, ArpGrid::kSteps);
        auto each = [&](auto fn) {  // the four rows of the steps, over the length
            fn(a.table);
            fn(a.vol);
            fn(a.gate);
            fn(a.ratchet);
        };
        auto transpose = [&](int by) {
            for (int k = 0; k < len; ++k)
                a.table[size_t(k)] = int8_t(std::clamp(a.table[size_t(k)] + by, ymengine::kArpOffsetMin,
                                                       ymengine::kArpOffsetMax));
        };
        switch (t) {
        case Tool::ShiftLeft: each([len](auto& r) { std::rotate(r.begin(), r.begin() + 1, r.begin() + len); }); break;
        case Tool::ShiftRight:
            each([len](auto& r) { std::rotate(r.begin(), r.begin() + len - 1, r.begin() + len); });
            break;
        case Tool::Up: transpose(1); break;
        case Tool::Down: transpose(-1); break;
        case Tool::OctaveUp: transpose(12); break;
        case Tool::OctaveDown: transpose(-12); break;
        case Tool::Reverse: each([len](auto& r) { std::reverse(r.begin(), r.begin() + len); }); break;
        case Tool::Mirror: {  // upside down, within the offsets used
            const auto [lo, hi] = std::minmax_element(a.table.begin(), a.table.begin() + len);
            const int sum = *lo + *hi;
            for (int k = 0; k < len; ++k) a.table[size_t(k)] = int8_t(sum - a.table[size_t(k)]);
            break;
        }
        case Tool::Paste:
            a.table = clip.table;
            a.length = clip.length;
            a.vol = clip.vol;
            a.gate = clip.gate;
            a.ratchet = clip.ratchet;
            break;
        case Tool::Copy: break;
        }
    });
}

// Parses the preference line by line; a line with fewer than six fields or no name is skipped, values are clamped.
std::vector<ArpWindow::LibEntry> ArpWindow::library() const {
    std::vector<LibEntry> out;
    std::istringstream in(m_.host_.preference(kLibPref, ""));
    std::string line;
    while (std::getline(in, line)) {
        std::vector<std::string> f;
        std::istringstream fs(line);
        for (std::string x; std::getline(fs, x, '|');) f.push_back(x);
        if (f.size() < 6 || f[0].empty()) continue;
        LibEntry e;
        e.name = f[0];
        e.arp.length = uint8_t(std::clamp(std::atoi(f[1].c_str()), 1, ArpGrid::kSteps));
        auto row = [](const std::string& text, auto& r, int lo, int hi) {
            std::istringstream vs(text);
            size_t k = 0;
            for (std::string x; std::getline(vs, x, ',') && k < r.size(); ++k)
                r[k] = typename std::decay_t<decltype(r)>::value_type(std::clamp(std::atoi(x.c_str()), lo, hi));
        };
        row(f[2], e.arp.table, ymengine::kArpOffsetMin, ymengine::kArpOffsetMax);
        row(f[3], e.arp.vol, 0, 15);
        row(f[4], e.arp.gate, ymengine::kArpGateMin, 100);
        row(f[5], e.arp.ratchet, 1, ymengine::kArpRatchetMax);
        out.push_back(std::move(e));
    }
    return out;
}

// The format read by library(): name|length|offsets|volumes|gates|ratchets, one entry per line.
void ArpWindow::storeLibrary(const std::vector<LibEntry>& lib) {
    std::string text;
    auto row = [&text](const auto& r) {
        text += '|';
        for (size_t k = 0; k < r.size(); ++k) text += (k ? "," : "") + std::to_string(int(r[k]));
    };
    for (const LibEntry& e : lib) {
        text += e.name + "|" + std::to_string(int(e.arp.length));
        row(e.arp.table);
        row(e.arp.vol);
        row(e.arp.gate);
        row(e.arp.ratchet);
        text += '\n';
    }
    m_.host_.setPreference(kLibPref, text);
}

std::vector<std::string> ArpWindow::libraryNames() const {
    std::vector<std::string> out;
    for (const LibEntry& e : library()) out.push_back(e.name);
    return out;
}

void ArpWindow::saveToLibrary(const std::string& name) {
    std::string clean;
    for (const char ch : name)
        if (ch >= ' ' && ch != '|' && ch != 127) clean += ch;
    while (!clean.empty() && clean.back() == ' ') clean.pop_back();
    while (!clean.empty() && clean.front() == ' ') clean.erase(clean.begin());
    if (clean.empty()) return;
    std::vector<LibEntry> lib = library();
    LibEntry e{clean, arp()};
    // A table of the same name is replaced; the library in the order of the names.
    const auto same = std::find_if(lib.begin(), lib.end(), [&](const LibEntry& x) { return x.name == clean; });
    if (same != lib.end()) *same = e;
    else lib.push_back(e);
    std::stable_sort(lib.begin(), lib.end(), [](const LibEntry& x, const LibEntry& y) { return x.name < y.name; });
    storeLibrary(lib);
}

void ArpWindow::loadFromLibrary(int index) {
    const std::vector<LibEntry> lib = library();
    if (index < 0 || index >= int(lib.size())) return;
    const ymengine::TrackArp& x = lib[size_t(index)].arp;
    editArp([&x](ymengine::TrackArp& a) {
        a.table = x.table;
        a.length = x.length;
        a.vol = x.vol;
        a.gate = x.gate;
        a.ratchet = x.ratchet;
    });
}

void ArpWindow::removeFromLibrary(int index) {
    std::vector<LibEntry> lib = library();
    if (index < 0 || index >= int(lib.size())) return;
    lib.erase(lib.begin() + index);
    storeLibrary(lib);
}

// ------------------------------------------------------------------------------------------- state

bool ArpWindow::drum() const noexcept { return m_.drumTrack(); }
bool ArpWindow::on() const noexcept { return m_.iv(Track::ArpOn) != 0 && !drum(); }
const ymengine::TrackArp& ArpWindow::arp() const noexcept { return m_.extras_.tracks[size_t(m_.cur_)].arp; }

// Undo: a press in this window arms a step of the focused track (MainWindow::pressed, armCur); pushCur pushes
// it after the first setting that changes the track, and the other settings of the same gesture add nothing.
void ArpWindow::editArp(const std::function<void(ymengine::TrackArp&)>& fn) {
    const int t = m_.cur_;
    m_.host_.editExtras([t, &fn](plugin::NonParamState& s) { fn(s.tracks[size_t(t)].arp); });
    m_.pullExtras();
    m_.pushCur();    m_.syncInstrument(t);  // the instrument its steps play (review 27/11/2026)
}

void ArpWindow::setLength(int n) {
    n = std::clamp(n, 1, ArpGrid::kSteps);
    if (n == arp().length) return;
    editArp([n](ymengine::TrackArp& a) { a.length = uint8_t(n); });
}

void ArpWindow::show() {
    // openArpWin: the window comes to the front; Cancel goes back to the arpeggios as they are now.
    okCancel_.begin(m_);
    open();
    refresh();
    m_.syncWindowButtons();
}

void ArpWindow::refresh() {
    // The title, then the controls (refreshWinTitles, Arpeggiator part of refreshUI in the prototype).
    setTitle("ARPEGGIATOR - " + m_.trackName(m_.cur_));
    if (!isOpen()) return;
    okCancel_.touch(m_.cur_);
    const bool dr = drum(), o = on();
    const ymengine::TrackArp& a = arp();
    on_.setOn(o);
    on_.setText(o ? "On" : "Off");
    on_.setEnabled(!dr);
    labOn_.setDim(dr);
    on_.setTip(dr ? "Percussion tracks do not use the arpeggiator" : "Enable the arpeggiator for this channel");
    mode_.setText(kArpModes[size_t(std::min<int>(int(a.mode), ymengine::kArpModeCount - 1))]);
    // Sync: lit when the arpeggio follows the tempo; with MIDI ext, lit and greyed out (the MIDI clock).
    const bool midi = m_.iv(Global::ArpClock) == 1;
    sync_.setOn(midi || m_.iv(Global::ArpSync) == 1);
    sync_.setEnabled(!midi);
    sync_.setTip(midi ? kSyncMidiTip : kSyncTip);
    labSync_.setDim(midi);
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, Button*>>{
             {&labSync_, &sync_}, {&labTrack_, &track_}, {&labLand_, &land_}, {&labLatch_, &latch_},
             {&labKeySync_, &keySync_}})
        l->setTip(b->tip());
    const int rate = m_.iv(Track::ArpRate);
    if (m_.dragging_ != &rate_) rate_.setValue(rate);
    if (!ratev_.editing()) ratev_.setText(std::to_string(rate));
    track_.setOn(a.track);
    land_.setOn(a.land);
    const int div = plugin::arpDivisionIndex(m_.extras_.global.arpDivision);
    div_.setText(std::string(plugin::kArpDivisionLabels[size_t(div)]));
    oct_.setText(std::to_string(std::clamp(int(a.octaves), 1, ymengine::kArpOctavesMax)));
    if (m_.dragging_ != &len_) len_.setValue(a.length);
    if (!lenv_.editing()) lenv_.setText(std::to_string(a.length));
    latch_.setOn(a.latch);
    keySync_.setOn(a.keySync);
    if (m_.dragging_ != &swing_) swing_.setValue(a.swing);
    if (!swingv_.editing()) swingv_.setText(std::to_string(a.swing));
    octDir_.setText(kOctDirs[size_t(std::min<int>(int(a.octDir), 2))]);
    refreshGrid();
    layout();
}

void ArpWindow::refreshGrid() {
    const ymengine::TrackArp& a = arp();
    const EditorSession& s = m_.host_.session();
    grid_.setState(a.table, a.length, play_, s.arpCur, s.arpRow);
    rows_.setState(a, play_);
}

void ArpWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    // The played step of the table, repainted only when it moves (markArpStep, astep).
    if (t.arpStep == play_) return;
    play_ = t.arpStep;
    if (isOpen()) refreshGrid();
}

// Only with this window in front and the arpeggio on; the cursor lives in EditorSession (arpCur, arpRow).
bool ArpWindow::tableKey(const gemui::KeyEvent& e) {
    if (gemui::FloatWindow::topmost(m_) != this || !on()) return false;
    EditorSession& s = m_.host_.session();
    int dc = 0, dr = 0;
    switch (e.key) {
    case gemui::Key::Left: dc = -1; break;
    case gemui::Key::Right: dc = 1; break;
    case gemui::Key::Up: dr = -1; break;
    case gemui::Key::Down: dr = 1; break;
    case gemui::Key::Enter: {
        // The step under the cursor takes the row; the length grows up to it. One undo step (the prototype pushed the
        // undo step before writing: the key could not be undone).
        const int c = s.arpCur, off = ArpGrid::offsetOf(s.arpRow);
        m_.armCur();
        editArp([c, off](ymengine::TrackArp& a) {
            a.table[size_t(c)] = int8_t(off);
            if (c >= a.length) a.length = uint8_t(c + 1);
        });
        return true;
    }
    default: return false;
    }
    if (e.mods.shift) return false;  // Shift + arrow: channel change
    s.arpCur = std::clamp(s.arpCur + dc, 0, ArpGrid::kSteps - 1);
    s.arpRow = std::clamp(s.arpRow + dr, 0, ArpGrid::kRows - 1);
    refreshGrid();
    return true;
}

// ------------------------------------------------------------------------------------------- layout

// Rows from the top: On and the hint; Mode, Sync (and Division when synced); Rate with Track and Land, or Swing when
// synced; Latch and Key sync; the octaves (not in Table mode); Steps, Chord..., Tools and Library; the grid and its
// hint (Table mode), the step rows and the STYMREPL note. Off, only the first row shows.
void ArpWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // .mixbody content (border 2, margin 4, padding 8)
    const bool body = on();
    const bool table = arp().mode == ymengine::ArpMode::Table;
    // setClkMode: Division in place of Rate with the MIDI clock, and with Sync; Swing beside it.
    const bool divided = m_.iv(Global::ArpClock) == 1 || m_.iv(Global::ArpSync) == 1;

    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labMode_, &mode_, &sync_, &latch_, &keySync_,
                                                                  &labSteps_, &len_, &lenv_, &tools_, &lib_, &rows_,
                                                                  &note_})
        w->setVisible(body);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labRate_, &rate_, &ratev_, &hz_, &track_, &land_})
        w->setVisible(body && !divided);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labDiv_, &div_, &labSwing_, &swing_, &swingv_, &pct_})
        w->setVisible(body && divided);
    labOct_.setVisible(body && !table);
    octDir_.setVisible(body && !table);
    oct_.setVisible(body && !table);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&chord_, &grid_, &gridHint_})
        w->setVisible(body && table);

    auto lab = [](gemui::Label& l) { return FlexItem{&l, l.naturalWidth(), 16}; };
    auto btn = [](Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };

    // Two columns (Indus, 22/11/2026 13:57, choice C): on the left the values, Mode, Rate (or Swing), Octaves
    // and Steps, their labels in one column so that their sliders start together; on the right the switches
    // as check boxes after their names, one under the other: Sync, Track, Land, Latch, Key sync.
    const double sliderLabW = std::max({labMode_.naturalWidth(), labRate_.naturalWidth(), labSteps_.naturalWidth(),
                                        labSwing_.naturalWidth(), labOct_.naturalWidth()});
    auto sliderLab = [sliderLabW](gemui::Label& l) { return FlexItem{&l, sliderLabW, 16}; };
    auto fixed = [](gemui::Slider& s) { return FlexItem{&s, kSliderW, 16}; };
    auto width = [](const std::vector<FlexItem>& it) {
        double w = 0;
        for (const FlexItem& f : it) w += f.width + f.marginLeft;
        return w + kGap * double(it.size() - 1);
    };
    const double rateValW = ratev_.naturalWidth() + hz_.naturalWidth();
    const double swingValW = swingv_.naturalWidth() + pct_.naturalWidth();
    std::vector<FlexItem> rm = {sliderLab(labMode_), btn(mode_)};
    if (divided) {  // Division on the row of the mode (eighth DAW test, item 94)
        FlexItem l = lab(labDiv_);
        l.marginLeft = kDivMargin;
        rm.push_back(l);
        rm.push_back(btn(div_));
    }
    std::vector<FlexItem> rr = {sliderLab(labRate_), fixed(rate_), {nullptr, rateValW, 16}};
    if (divided) rr = {sliderLab(labSwing_), fixed(swing_), {nullptr, swingValW, 16}};
    std::vector<FlexItem> ro = {sliderLab(labOct_), btn(oct_), btn(octDir_)};
    std::vector<FlexItem> rs = {sliderLab(labSteps_), fixed(len_), {&lenv_, lenv_.naturalWidth(), 16}};
    std::vector<std::vector<FlexItem>*> left = {&rm, &rr};
    if (!table) left.push_back(&ro);
    left.push_back(&rs);
    double leftW = 0;
    for (const auto* r : left) leftW = std::max(leftW, width(*r));
    std::vector<std::pair<SwitchLabel*, Button*>> switches;
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, Button*>>{
             {&labSync_, &sync_}, {&labTrack_, &track_}, {&labLand_, &land_}, {&labLatch_, &latch_},
             {&labKeySync_, &keySync_}}) {
        l->setVisible(b->visible());
        if (b->visible()) switches.emplace_back(l, b);
    }
    double namesW = 0;
    for (const auto& [l, b] : switches) namesW = std::max(namesW, l->naturalWidth());
    const double boxW = sync_.naturalWidth();
    const double rightW = switches.empty() ? 0 : kColumnGap + namesW + kGap + boxW;

    // Content width (width:max-content): the top row, the two columns, the buttons, the grid and the rows of steps.
    double contentW = labOn_.naturalWidth() + kGap + on_.naturalWidth() + kGap + hint_.naturalWidth();
    if (body) {
        contentW = std::max({contentW, leftW + rightW,
                             (table ? chord_.naturalWidth() + kGap : 0) + tools_.naturalWidth() + kGap +
                                 lib_.naturalWidth(),
                             double(ArpRows::kWidth), note_.naturalWidth()});
        if (table) contentW = std::max({contentW, double(ArpGrid::kWidth), gridHint_.naturalWidth()});
    }

    // Rows (.row: 6 px margins collapsed between neighbouring rows).
    double y = oy + 32 + kPad + kRowMargin;
    std::vector<FlexItem> r1 = {{&labOn_, labOn_.naturalWidth(), 16}, btn(on_), {&hint_, hint_.naturalWidth(), 12 + 6}};
    const double h1 = flexRow(x, y, contentW, r1);
    hint_.setBox({r1[2].box.x, r1[2].box.y + 6, r1[2].box.w, 12});  // .hint: margin-top 6
    y += h1 + kRowMargin;
    double bottom = y;  // bottom of the content, bottom margin of the last row included
    if (body) {
        const double top = y;
        for (auto* r : left) y += flexRow(x, y, leftW, *r, kGap, false) + kRowMargin;
        // The values after the sliders, the octaves' buttons in their group.
        const FlexItem& v = rr[2];
        if (divided) {
            swingv_.setBox({v.box.x, v.box.y, swingv_.naturalWidth(), 16});
            pct_.setBox({v.box.x + swingv_.naturalWidth(), v.box.y, pct_.naturalWidth(), 16});
        } else {
            ratev_.setBox({v.box.x, v.box.y, ratev_.naturalWidth(), 16});
            hz_.setBox({v.box.x + ratev_.naturalWidth(), v.box.y, hz_.naturalWidth(), 16});
        }
        // The switches' column, from the top of the values, at the right edge.
        const double cx = x + contentW - (namesW + kGap + boxW);
        double cy = top;
        for (const auto& [l, b] : switches) {
            const double bh = b->naturalHeight();
            l->setBox({cx, cy + (bh - 16) / 2, l->naturalWidth(), 16});  // centred on its box
            b->setBox({cx + namesW + kGap, cy, boxW, bh});
            cy += kSwitchH;
        }
        y = std::max(y, cy + kRowMargin);
        double bx = x;
        for (Button* b : {&chord_, &tools_, &lib_}) {
            if (!b->visible()) continue;
            b->setBox({bx, y, b->naturalWidth(), double(b->naturalHeight())});
            bx += b->naturalWidth() + kGap;
        }
        y += tools_.naturalHeight() + 8;
        if (table) {
            grid_.setBox({x, y, double(ArpGrid::kWidth), double(ArpGrid::kHeight)});
            y += ArpGrid::kHeight + 6;
            gridHint_.setBox({x, y, gridHint_.naturalWidth(), 12});
            y += 12 + 8;
        }
        rows_.setBox({x, y, double(ArpRows::kWidth), double(ArpRows::kHeight)});
        y += ArpRows::kHeight + 6;
        note_.setBox({x, y, note_.naturalWidth(), 12});
        bottom = y + 12;
    }

    // OK and Cancel under the rest.
    bottom = okCancel_.layout(x, x + contentW, bottom + kPad + 4, 24);
    // Window: content, padding of 8, border and margin of .gwin (6 on each side).
    const double w = contentW + 2 * kPad + 12;
    const double h = bottom + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    // No repaint of the whole window here: what moved or changed repaints itself (setBox, setText...).
}

// By the prototype's ids (and those); a hidden control has no rectangle.
std::optional<Rect> ArpWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "arpWin") return bounds();
    struct Named {
        std::string_view id;
        const gemui::Widget* w;
    };
    const Named named[] = {{"arpOn", &on_},         {"arpModeSel", &mode_},   {"arpSync", &sync_},
                           {"arpRate", &rate_},     {"arpRatev", &ratev_},    {"arpGlideRate", &track_},
                           {"arpLand", &land_},     {"arpLen", &len_},        {"arpLenv", &lenv_},
                           {"chordSel", &chord_},   {"arpgrid", &grid_},      {"arpDiv", &div_},
                           {"arpLatch", &latch_},   {"arpKeySync", &keySync_}, {"arpSwing", &swing_},
                           {"arpSwingv", &swingv_}, {"arpOctDir", &octDir_}, {"arpOcts", &oct_},  {"arpTools", &tools_},
                           {"arpLib", &lib_},       {"arpRows", &rows_},      {"arpNote", &note_},
                           {"arpCancel", &okCancel_.cancelButton()}, {"arpOk", &okCancel_.okButton()},
                           // The switches' names, which a click toggles as their box does.
                           {"arpSyncName", &labSync_}, {"arpTrackName", &labTrack_}, {"arpLandName", &labLand_},
                           {"arpLatchName", &labLatch_}, {"arpKeySyncName", &labKeySync_}};
    for (const Named& n : named)
        if (id == n.id) return n.w->visible() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    return std::nullopt;
}

}  // namespace stym::pluginui
