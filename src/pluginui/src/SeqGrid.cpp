// STYM2149 — pluginui: Piano Roll grid (#seqgrid) and overview (canvas#overMap)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Rendering: classes of refreshSeqGrid and CSS cascade of the prototype (.cell, .qtr, .bar, .offsc, .nope, .dead, .sel,
// .onc, .held, .play, .mute, .psel, .ghost, .rz…), cell by cell in DOM order. Gestures: pointerdown, pointerover,
// pointerup and contextmenu of #seqgrid, in the same order of priority. Deviations.
//
// Coordinates: a shown column col (0-63) is the absolute step viewStart + col (SeqWindow::absCol); a visual note row
// r (0 at the top) is the relative row off = viewSemi + 12 - r (rowOff), in semitones above the C of the track's
// octave. On a percussion track viewSemi is 0 and off is the instrument (0-7): only rows 5 to 12 are shown.
// refresh() reads the track once and caches the classes of every shown cell; paint() and the pointer read the cache.
//
// Gestures: mouseDown calls press() on a cell, which arms one undo step and starts at most one gesture:
//   sizing_   an edge of a note or chord voice is dragged (left: its start, otherwise its end);
//   moving_   a note or chord voice is grabbed: a drag moves it, a release without a drag acts on it (release());
//   selDrag_  1: a block of steps (Shift on a control row or a percussion track); 2: a box (rect_) drawn with Shift,
//             the Select tool or the right button (the last two also set rightSel_: a click that does not move drops
//             the box);
//   paint_    the drag goes on with what the press did: write notes, erase, give a toggle row the same value, or
//             draw VOL.
// mouseDrag calls over() only when the pointer enters another cell (pointerover); over() serves the gesture in that
// order. mouseUp calls release(), which ends it, then the context menu of a right click (contextMenu), unless that
// click erased or drew a box (erasedByRight_). Tools (EditorSession::tool): 0 Move, 1 Draw, 2 Erase, 3 Split, 4 Join,
// 5 Select.
//
// Undo: press() calls SeqWindow::armUndo, and SeqWindow::editLane pushes the pattern as it was before the gesture's
// first change, or nothing if the gesture changes nothing; the drags of sizing_ and moving_ use that step too.
// Some paths also push their own step: release() before the action of a click, the eraser drag once per
// erased note, the menus before their action. UndoHistory drops a step equal to the last one, so a pushUndo
// followed by the armed editLane still leaves a single step.
#include <algorithm>
#include <climits>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>

#include "gemui/Look.h"
#include "plugincore/Instruments.h"
#include "plugincore/Mapping.h"
#include "pluginui/IconData.h"
#include "pluginui/MainWindow.h"
#include "pluginui/SeqWindow.h"
#include "ymengine/Pitch.h"
#include "ymengine/Sequence.h"
#include "ymseq/Commands.h"
#include "ymseq/NoteTools.h"
#include "ymseq/Tracker.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

namespace {
// Rows of the chord voices held over each step of a lane, and of those ending there (SeqGrid::refresh).
struct VoiceSpans {
    std::vector<std::vector<int>> held, last;
};
}  // namespace

using gemui::Color;
using gemui::Font;
using gemui::MenuItem;
using gemui::Painter;
using gemui::Pointer;
using gemui::Rect;
using gemui::rgb;
namespace colors = gemui::colors;

namespace {

// Colours of the prototype's cell classes (.qtr beat, .offsc out of the scale, .play playhead, .sel selection, .onc
// note), of the ghost band, of the step numbers and of the VOL bar under the playhead.
constexpr Color kQtr = rgb(0xE8, 0xE8, 0xE8), kOffsc = rgb(0x9C, 0x9C, 0x9C), kOffscQtr = rgb(0x8A, 0x8A, 0x8A),
                kOffscPlay = rgb(0x00, 0x6B, 0x00), kOffscOncPlay = rgb(0x00, 0x33, 0x00),
                kSelBg = rgb(0xBF, 0xE8, 0xBF), kOncPlay = rgb(0x00, 0x55, 0x00), kGhost = rgb(0x8C, 0x8C, 0x8C),
                kGhostMuted = rgb(0xC8, 0xC8, 0xC8),
                kStepNum = rgb(0x60, 0x60, 0x60), kVolPlayBar = rgb(0x00, 0x44, 0x00);
// Label out of scale (.rl.dis, white at opacity .45 on black).
constexpr Color kLabelDis = rgb(0x73, 0x73, 0x73);
// Overview.
constexpr Color kMapOut = rgb(0xC8, 0xC8, 0xC8), kMapBar = rgb(0xE0, 0xE0, 0xE0), kMapOther = rgb(0xA8, 0xA8, 0xA8),
                kMapView = rgb(0x00, 0x00, 0xA0);

constexpr int kMapDrum = 26;  // MAP_DRUM: height of the overview's percussion band, in pixels

// Labels and help of the control rows (buildSeqGrid, FLAGHELP).
constexpr std::array<const char*, kSeqLanes> kLaneNames = {"SLT", "OCT", "TON", "INS", "CMD", "SRC", "GEN", "ARP",
                                                           "HLD", "CUT", "SLD", "CRV", "GAT", "PAN", "RTG", "CND",
                                                           "VOL", "VIB", "BPM", "ENV", "DLY", "CUT", "LFO", "MOD",
                                                           "SMP", "TUN", "TIK", "FX",  "SND"};
constexpr std::array<const char*, kSeqLanes> kLaneHelp = {
    "SLT: Digidrum slot for this step",
    "OCT: shift this step by one or more octaves",
    "TON: tune this step by semitones",
    "INS: play this note with a project instrument (Instruments window, Ctrl+T)",
    "CMD: commands of this step, click to set them (sync mark, slides); MUL: several",
    "SRC: tone, noise or both on this step; the Env entries put its volume on the envelope. Right click: its settings",
    "GEN: use another generator on this step only. Right click: its settings",
    "ARP: switch the arpeggiator of the track on or off from this step",
    "HLD: do not retrigger the drum while it still rings",
    "CUT: stop the sound on this step",
    "SLD: glide from this note to the next one",
    "CRV: glissando shape. Set it where a slide starts, or mid-slide to change it",
    "GAT: note length on this step, as a share of it",
    "PAN: stereo position of this step",
    "RTG: repeat the hit 2, 3 or 4 times inside the step",
    "CND: play this step only when the condition is met",
    "VOL: accent. Drag to draw, right click for a slider",
    "VIB: switch the vibrato of the track on or off from this step",
    "BPM: tempo of every track from this step on, until the next BPM",
    "ENV: hardware envelope shape of the track from this step on; R: the envelope restarts. Right click: its "
    "settings",
    "DLY: the notes of this step start at this tick of the line",
    "CUT: the notes of this step stop at this tick of the line",
    "LFO: switch the LFO of the track on or off from this step",
    "MOD: switch the modulation table of the track on or off from this step",
    "SMP: the DMA sample of this step starts further in",
    "TUN: fine tune of the track in cents from this step on",
    "TIK: replay ticks of each line from this step on, for every track (Ticks timing)",
    "FX: Insert of the track from this step on, until the next FX: how much of it goes through its effects (TRACK FX). "
    "Right click: the effects of this step",
    "SND: Send of the track from this step on, until the next SND: how much of it goes to the send bus (MASTER FX). "
    "Right click: the Master effects of this step",
};

// Name and values of each row in the menu of the Tracker's effect columns (Indus, 13/11/2026 23:25):
// "<abbreviation> - <name> [<values>]".
constexpr std::array<const char*, kSeqLanes> kLaneLongNames = {
    "Digidrum slot", "Octave", "Tuning", "Instrument", "Commands", "Source", "Generator", "Arpeggiator", "Hold",
    "Cut", "Slide", "Slide curve", "Gate", "Pan", "Retrigger", "Condition", "Volume", "Vibrato", "Tempo",
    "Envelope", "Delay", "Note cut", "Low frequency oscillator", "Modulation", "Sample offset", "Fine tune",
    "Ticks per line", "Insert", "Send"};
constexpr std::array<const char*, kSeqLanes> kLaneValues = {
    "1-8", "-3..+3", "-12..+12", "01-FF", "A B H K N Q Z b d g l m r s t u: 00-FF", "T N TN E TE NE TNE OFF",
    "CV SID SB CD FM", "Off On", "Off On", "Off On", "Off On",
    "LIN EXP LOG S STP SAW WOB CHR SCL OVR BNC RND CUS", "1-100 %", "L10..C..R10", "2-4",
    "1:2 2:2 1:4 4:4 25 50 75", "0-F", "Off On", "32-255", "8-F, R", "00-FF", "00-FF", "Off On", "Off On", "00-FF",
    "-100..+100", "01-FF", "0-100 %", "0-100 %"};

// Whether a control row holds a value at step i of the lane (CTL row of the folded rows).
bool laneHoldsAt(const ymseq::Lane& l, SeqLane row, int i) {
    using ymengine::SeqCmd;
    {
        const auto s = size_t(i);
        bool v = false;
        switch (row) {
        case SeqLane::Slt: v = l.slt[s] != 0; break;
        case SeqLane::Oct: v = l.oct[s] != 0; break;
        case SeqLane::Ton: v = l.ton[s] != 0; break;
        case SeqLane::Ins: v = l.ins[s] != 0; break;
        case SeqLane::Cmd: v = ymseq::cmdCellText(l, i) != "-"; break;
        case SeqLane::Mix: v = l.mix[s] != 0; break;
        case SeqLane::Fx: v = l.fx[s] != 0; break;
        case SeqLane::Afl: v = l.cmdAt(SeqCmd::Arpeggiator, i) != 0; break;
        case SeqLane::Tie: v = l.tie[s]; break;
        case SeqLane::Cut: v = l.cut[s]; break;
        case SeqLane::Slide: v = l.slide[s]; break;
        case SeqLane::Slc: v = l.slc[s] != 0; break;
        case SeqLane::Gat: v = l.gat[s] != 0; break;
        case SeqLane::Pnr: v = l.pnr[s] != 0 && l.pnr[s] != ymseq::kPanCenter; break;
        case SeqLane::Rtg: v = l.rtg[s] != 0; break;
        case SeqLane::Cnd: v = l.cnd[s] != 0; break;
        case SeqLane::Vib: v = l.cmdAt(SeqCmd::Vibrato, i) != 0; break;
        case SeqLane::Env: v = l.cmdAt(SeqCmd::Shape, i) != 0 || l.cmdAt(SeqCmd::Retrig, i) != 0; break;
        case SeqLane::Dly: v = l.cmdAt(SeqCmd::Delay, i) != 0; break;
        case SeqLane::NoteCut: v = l.cmdAt(SeqCmd::Cut, i) != 0; break;
        case SeqLane::Lfo: v = l.cmdAt(SeqCmd::Lfo, i) != 0; break;
        case SeqLane::Mod: v = l.cmdAt(SeqCmd::Mod, i) != 0; break;
        case SeqLane::Smp: v = l.cmdAt(SeqCmd::Offset, i) != 0; break;
        case SeqLane::Tun: v = l.cmdAt(SeqCmd::Fine, i) != 0; break;
        case SeqLane::Insert: v = l.cmdAt(SeqCmd::Insert, i) != 0; break;
        case SeqLane::Send: v = l.cmdAt(SeqCmd::Send, i) != 0; break;
        default: break;  // VOL, BPM and TIK are never folded
        }
        return v;
    }
}

bool isFlag(SeqLane l) noexcept {  // toggle rows (tie, slide, cut; afl was one until the twelfth DAW test, item 144)
    return l == SeqLane::Tie || l == SeqLane::Slide || l == SeqLane::Cut;
}

// Switch of a row (VIB, LFO, MOD, ARP): its text, and the command of each menu entry (No change, On, Off).
std::string switchText(uint16_t cmd) { return cmd ? (ymengine::seqCmdParam(cmd) ? "On" : "Off") : "-"; }
// The VIB row: beyond V01, the step of the chip vibrato's cycle the note starts on (Vxx: step xx).
std::string vibText(uint16_t cmd) {
    const int v = cmd ? int(ymengine::seqCmdParam(cmd)) : 0;
    return v > 1 ? std::to_string(v) : switchText(cmd);
}

// The MOD row: beyond M01, the pitch table of the bank the notes take (Mxx: table xx - 1).
std::string modText(uint16_t cmd) {
    const int v = cmd ? int(ymengine::seqCmdParam(cmd)) : 0;
    return v > 1 ? std::to_string(v - 1) : switchText(cmd);
}

int clampIdx(int v, int n) noexcept { return std::clamp(v, 0, n - 1); }


// Baseline of a text in a line box of height lineH (half-leading rounded down, like Chromium), metrics of the GEM font.
int baselineIn(double lineTop, double lineH, int px) {
    const Font::LineBox lb = Font::lineBox("0", px);
    return gemui::snap(lineTop + std::floor((lineH - lb.height()) / 2) + lb.ascent);
}

// Small text of a cell: 6×6 font, tightened by one pixel per letter beyond two characters; bold of the
// prototype (font-weight:bold) rendered by a second pass offset by one pixel.
void smallText(Painter& p, std::string_view t, double x0, double w, int baseline, Color c, bool bold = false) {
    if (t.empty()) return;
    const double sp = Font::length(t) > 2 ? -1 : 0;
    const double tw = Font::width(t, 9, sp, gemui::Face::kSmall);
    const double x = x0 + (w - tw) / 2;
    p.textAt(t, x, baseline, 9, c, sp, gemui::Face::kSmall);
    if (bold) p.textAt(t, x + 1, baseline, 9, c, sp, gemui::Face::kSmall);
}

// 3 px hatching at 135° (repeating-linear-gradient of .cell.nope), anchored in the cell: d is the distance of the
// pixel's centre from the anchor along the diagonal, white for the first 3 px of each 6 px period.
void stripes(Painter& p, const Rect& r, const Rect& anchor) {
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x) {
            const double d = (x - anchor.x + 0.5 + y - anchor.y + 0.5) / std::sqrt(2.0);
            p.pixel(x, y, std::fmod(d, 6.0) < 3 ? colors::kPaper : colors::kNopeStripe);
        }
}

// 2 px checkerboard (.cell.mute), anchored in the padding box.
void checker(Painter& p, const Rect& r, gemui::Point anchor) {
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x) {
            const int u = ((x - anchor.x) % 4 + 4) % 4, v = ((y - anchor.y) % 4 + 4) % 4;
            p.pixel(x, y, (u < 2) == (v < 2) ? colors::kBlack : colors::kPaper);
        }
}

// Background of a cell: cascade of the prototype's rules (specificity, then file order). Each bit is one class of the
// cell; a rule applies when the cell has all the classes it needs.
// The monochrome look (Indus, 02/12/2026): no green. The playhead black (a note under it grey, to be seen),
// the selection grey.
constexpr Color kMonoSel = rgb(0xC0, 0xC0, 0xC0), kMonoBox = rgb(0x80, 0x80, 0x80), kMonoOncPlay = rgb(0x70, 0x70, 0x70),
                kMonoOffscPlay = rgb(0x40, 0x40, 0x40);
Color monoCell(Color c) noexcept {
    if (c == colors::kGreen) return colors::kBlack;
    if (c == kOncPlay || c == kOffscOncPlay) return kMonoOncPlay;
    if (c == kOffscPlay) return kMonoOffscPlay;
    if (c == kSelBg) return kMonoSel;
    return c;
}
// The playhead's colour: green in Color, black in monochrome.
Color playInk() noexcept { return gemui::falconLook() ? colors::kGreen : colors::kBlack; }

enum : unsigned { kNope = 1, kQtrBit = 2, kOffscBit = 4, kPlay = 8, kOnc = 16, kDead = 32, kSel = 64, kHeld = 128 };
struct Bg {
    Color c;
    bool stripes;
};
// The colour (or stripes) of the most specific rule whose classes the cell holds, the later rule winning a tie.
Bg cellBackground(unsigned f) {
    struct Rule {
        unsigned need;  // classes of the selector besides .cell
        int spec;       // specificity: number of classes of the selector, .cell included
        Bg bg;
    };
    static const Rule rules[] = {
        // kPaper: white in Color too, the columns as in Mono (Indus, 18/11/2026 06:27).
        {0, 1, {colors::kPaper, false}},
        {kNope, 2, {colors::kPaper, true}},
        {kQtrBit, 2, {kQtr, false}},
        {kOffscBit, 2, {kOffsc, false}},
        {kOffscBit | kQtrBit, 3, {kOffscQtr, false}},
        {kOffscBit | kPlay, 3, {kOffscPlay, false}},
        {kOffscBit | kQtrBit | kPlay, 4, {kOffscPlay, false}},
        {kOffscBit | kOnc, 3, {colors::kBlack, false}},
        {kOffscBit | kQtrBit | kOnc, 4, {colors::kBlack, false}},
        {kOffscBit | kOnc | kPlay, 4, {kOffscOncPlay, false}},
        {kOffscBit | kQtrBit | kOnc | kPlay, 5, {kOffscOncPlay, false}},
        {kDead, 2, {colors::kGrey, false}},
        {kSel, 2, {kSelBg, false}},
        {kOnc, 2, {colors::kBlack, false}},
        {kPlay, 2, {colors::kGreen, false}},
        {kOnc | kPlay, 3, {kOncPlay, false}},
        {kHeld, 2, {colors::kBlack, false}},
        {kHeld | kPlay, 3, {kOncPlay, false}},
    };
    Bg bg = rules[0].bg;
    int best = 0;
    // The most specific matching rule wins; ">=" lets a later rule of the same specificity win, like the file order.
    for (const Rule& r : rules)
        if ((f & r.need) == r.need && r.spec >= best) {
            bg = r.bg;
            best = r.spec;
        }
    if (!gemui::falconLook()) bg.c = monoCell(bg.c);
    return bg;
}

// Root or chord voice that covers step c on row off of a melodic track: its start and voice (1 = root).
// Select all ^A in the grid's right-click menus, as Edit > Select all.
MenuItem selectAllItem(SeqWindow& w) {
    MenuItem m;
    m.label = "Select all ^A";
    m.pick = [&w] { w.selectAll(); };
    return m;
}

// The note or chord voice covering step c at relative row off (its start step and voice), if any.
std::optional<ymseq::SelKey> noteCovering(const ymseq::LaneEditor& ed, const ymseq::Lane& l, int c, int off) {
    if (const auto v = ed.voiceStartCovering(c, off)) return ymseq::SelKey{v->start, v->voice};
    const int st = l.pat[size_t(c)] >= 0 ? c : ed.noteStart(c);
    if (st < 0 || ed.relNote(st) != off) return std::nullopt;
    return ymseq::SelKey{st, 1};
}

// Inner shadow: 4 px green ring (cursor, selected note) or 4 px black stroke on the left (bar).
void insetShadow(Painter& p, const Rect& pad, bool ring, bool bar) {
    if (ring && !gemui::falconLook() && !gemui::prototypeLook()) {
        // Monochrome (Indus, 02/12/2026 05:06): a black frame between two white edges, seen on a note too.
        p.frame(pad, 1, colors::kWhite);
        p.frame(pad.inset(1), 2, colors::kBlack);
        p.frame(pad.inset(3), 1, colors::kWhite);
    } else if (ring) p.frame(pad, 4, colors::kGreen);
    else if (bar) p.fill({pad.x, pad.y, std::min(4, pad.w), pad.h}, colors::kBlack);
}

}  // namespace

const char* laneLongName(SeqLane l) noexcept { return kLaneLongNames[size_t(l)]; }

// ------------------------------------------------------------------------------------------- geometry

// Rows from the top of the grid: the header on the 2 px border, then each shown row after a 1 px gap (the black
// background of the grid shows through the gaps). Hidden rows take no room.
std::vector<SeqGrid::RowBox> SeqGrid::rows() const {
    std::vector<RowBox> out;
    int y = kBorder;
    out.push_back({RowBox::Kind::Header, 0, y, kHeaderH});
    y += kHeaderH;
    for (int r = 0; r < noteRows_; ++r) {
        if (!rowShown_[size_t(r)]) continue;
        y += kGap;
        out.push_back({RowBox::Kind::Note, r, y, kNoteH});
        y += kNoteH;
    }
    y += kGap;
    out.push_back({RowBox::Kind::Sep, 0, y, kSepH});
    y += kSepH;
    bool shared = false;
    for (const SeqLane lane : kSeqLaneOrder) {
        if (!laneShown_[size_t(lane)]) continue;
        // The rows shared by the tracks, TIK and BPM, behind a separator under VOL (twelfth DAW test, item 150; Indus,
        // 29/10/2026 14:12).
        if ((lane == SeqLane::Tik || lane == SeqLane::Bpm) && !shared) {
            shared = true;
            y += kGap;
            out.push_back({RowBox::Kind::Sep, 1, y, kSepH});
            y += kSepH;
        }
        if (lane == SeqLane::Vol && fold_) {  // CTL row of the folded rows
            y += kGap;
            out.push_back({RowBox::Kind::Summary, 0, y, kLaneH});
            y += kLaneH;
        }
        const int h = lane == SeqLane::Vol ? kVolH : kLaneH;
        y += kGap;
        out.push_back({RowBox::Kind::Lane, int(lane), y, h});
        y += h;
    }
    return out;
}

// Height of the grid: the bottom of its last row plus the border.
namespace {
// The note rows of the pixels `px` added to kRows (below 0, rows taken away: a desktop too low).
int rowsFor(int px) noexcept {
    constexpr int step = SeqGrid::kNoteH + SeqGrid::kGap;
    const int n = px >= 0 ? px / step : -((-px + step - 1) / step);  // whole rows, rounded down
    return std::clamp(SeqGrid::kRows + n, SeqGrid::kMinRows, SeqGrid::kMaxRows);
}
}  // namespace

int SeqGrid::extraUsedFor(int px) const noexcept {
    if (drum_) return 0;
    return (rowsFor(freed_ + px) - rowsFor(freed_)) * (kNoteH + kGap);
}

int SeqGrid::naturalHeight() const {
    const auto rs = rows();
    return rs.back().y + rs.back().h + kBorder;
}

std::optional<std::pair<int, int>> SeqGrid::noteSpan() const {
    // fitTrSlider: the first and last note rows shown only (drums: the previous measurement stays).
    if (!rowShown_[0] || !rowShown_[size_t(noteRows_ - 1)]) return std::nullopt;
    int first = -1, last = -1;
    for (const RowBox& b : rows())
        if (b.kind == RowBox::Kind::Note) {
            if (b.index == 0) first = b.y;
            if (b.index == noteRows_ - 1) last = b.y + b.h;
        }
    if (first < 0 || last < 0) return std::nullopt;
    return std::pair{first, last};
}

// 1, 2 or 4 from the session's seqZoom (x1, x1/2, x1/4).
int SeqGrid::zoom() const noexcept {
    const int z = w_.ses().seqZoom;
    return z == 2 || z == 4 ? z : 1;
}

// Cell rectangles from the row boxes (rows()), at the column's x; empty when the row is hidden.
Rect SeqGrid::noteRect(int col, int row) const {
    for (const RowBox& b : rows())
        if (b.kind == RowBox::Kind::Note && b.index == row) return {colX(col), bounds().y + b.y, cellW(col), b.h};
    return {};
}

Rect SeqGrid::laneRect(int col, SeqLane lane) const {
    for (const RowBox& b : rows())
        if (b.kind == RowBox::Kind::Lane && b.index == int(lane)) return {colX(col), bounds().y + b.y, cellW(col), b.h};
    return {};
}

// What a point hits: header (Corner, Step), row name (NoteLabel, LaneLabel) or cell (Note, Lane); Kind::None for the
// border, the gaps, the separator and the cells beyond 256 steps or the track's length.
SeqGrid::Hit SeqGrid::hitAt(gemui::Point p) const {
    // The columns where paint() draws them: shifted left while Centered scrolls smoothly, or a click lands
    // one step early (review 22/11/2026, R22). h.r is then the cell as painted.
    struct Shift {
        int& s;
        ~Shift() { s = 0; }
    } shifted{shift_};
    if (w_.fixedPlayhead() && playStep_ >= 0) {
        const int pitch = colX(1) - colX(0);
        shift_ = std::clamp(int(w_.playFrac_ * pitch), 0, std::max(0, pitch - 1));
    }
    Hit h;
    const Rect gb = bounds();
    const int lx = gb.x + kBorder + orderW_;  // the order column first, on the left (Indus, 04/12/2026 10:11)
    for (const RowBox& b : rows()) {
        const int top = gb.y + b.y;
        if (p.y < top || p.y >= top + b.h) continue;
        if (b.kind == RowBox::Kind::Sep) return h;
        // Column: labels (38 px) or cell (16 px); the one-pixel gaps are nothing.
        int col = -1;
        bool label = false;
        if (p.x >= lx && p.x < lx + kLabelW) label = true;
        else {
            const int dx = p.x - colX(0);
            if (dx < 0 || dx >= colsW()) return h;
            col = std::min(cols() - 1, dx * cols() / colsW());
            while (col > 0 && colX(col) > p.x) --col;
            while (col + 1 < cols() && colX(col + 1) <= p.x) ++col;
            if (p.x >= colX(col) + cellW(col)) return h;
        }
        // Before step 1 (fixed playhead), or after the pattern's last step: the steps of the patterns beside it
        // are shown, not edited (they would be written past the current pattern's end, past 256 steps).
        if (!label && (w_.absCol(col) < 0 || w_.absCol(col) >= w_.steps())) return h;
        const Rect r = label ? Rect{lx, top, kLabelW, b.h} : Rect{colX(col), top, cellW(col), b.h};
        h.r = r;
        h.col = col;
        switch (b.kind) {
        case RowBox::Kind::Header: h.kind = label ? Hit::Kind::Corner : Hit::Kind::Step; return h;
        case RowBox::Kind::Note:
            h.row = b.index;
            if (label) {
                h.kind = Hit::Kind::NoteLabel;
                return h;
            }
            // .dead: pointer-events:none, the press goes to the grid.
            if (cells_[size_t(col)][size_t(b.index)].dead) return Hit{};
            h.kind = Hit::Kind::Note;
            return h;
        case RowBox::Kind::Lane:
            h.lane = SeqLane(b.index);
            if (label && h.lane == SeqLane::Vol && p.y < top + kFoldH) {  // the "-" / "+"
                h.kind = Hit::Kind::Fold;
                return h;
            }
            if (label) {
                h.kind = Hit::Kind::LaneLabel;
                return h;
            }
            if (lanes_[size_t(b.index)][size_t(col)].dead) return Hit{};
            h.kind = Hit::Kind::Lane;
            return h;
        case RowBox::Kind::Sep: return Hit{};
        case RowBox::Kind::Summary:
            h.kind = label ? Hit::Kind::Fold : Hit::Kind::Summary;
            return h;
        }
    }
    return Hit{};
}

// ------------------------------------------------------------------------------------------- state

void SeqGrid::refresh() {
    // refreshSeqGrid (with updateSeqLabels and buildGhostIndex). The sound of every step worked out once for the cells
    // crossed below (cantAct), instead of once per cell from the first step.
    const std::vector<SeqWindow::StepSound> sounds = w_.stepSounds();
    w_.sounds_ = &sounds;
    struct Forget {
        const SeqWindow& w;
        ~Forget() { w.sounds_ = nullptr; }
    } forget{w_};
    const EditorSession& s = w_.ses();
    const int gen = w_.generator();
    const bool digid = gen == int(ymengine::Generator::Digidrum), ndrum = gen == int(ymengine::Generator::Chipdrum);
    drum_ = digid || ndrum;
    viewSemi_ = w_.viewSemi();
    const int VS = viewSemi_;
    const int trackOct = w_.trackOct();
    const int octBase = (trackOct + 1) * 12;  // absolute note of relative row 0 (C of the track's octave; 60 = C4)
    const int curLen = w_.length();
    const int bStep = std::max(1, w_.beatSteps()), bBar = std::max(1, w_.barSteps());
    // Held notes are drawn on every track but a Chipdrum one, whose tie row is HLD (no retrigger), not a hold.
    const bool barRows = !ndrum;
    const bool latinNames = w_.latin();
    const int sc = w_.scale(), root = w_.scaleRoot();
    const bool m3 = w_.mode3(), chords = w_.chordsPlay();
    const bool cutFades = !m3 && w_.st().global.cutFade;  // a CUT fades out
    // Deviation: the notes picked one by one and the selection box belong to the track they were made on
    // (they stayed when another track was shown, and -1/+1, < and > then edited that track at the same places).
    if (w_.cur() != selTrack_) {
        if (selTrack_ >= 0) {
            noteSel_.clear();
            rect_.reset();
        }
        selTrack_ = w_.cur();
    }

    ymseq::Lane curLane = w_.lane();
    const ymseq::LaneEditor curEd(curLane, w_.context());

    // Control rows (rowVis).
    auto show = [&](SeqLane l, bool v) { laneShown_[size_t(l)] = v; };
    show(SeqLane::Mix, !drum_);
    show(SeqLane::Fx, !drum_);
    show(SeqLane::Slide, !drum_);
    show(SeqLane::Slc, w_.crvShown());
    show(SeqLane::Afl, w_.arpShown());
    show(SeqLane::Tie, ndrum);
    show(SeqLane::Slt, false);
    show(SeqLane::Cut, false);
    show(SeqLane::Oct, drum_);
    show(SeqLane::Ton, drum_);
    show(SeqLane::Ins, w_.insShown());
    show(SeqLane::Cmd, w_.cmdShown());
    show(SeqLane::Vib, w_.vibShown());  // eleventh and twelfth DAW tests, items 132, 133, 138 to 140, 142 to 153
    show(SeqLane::Lfo, w_.lfoShown());
    show(SeqLane::Mod, w_.modShown());
    show(SeqLane::Tun, w_.tunShown());
    show(SeqLane::Bpm, w_.bpmShown());
    show(SeqLane::Env, w_.envShown());
    show(SeqLane::Dly, w_.ownRowShown(ymengine::SeqCmd::Delay));
    show(SeqLane::NoteCut, w_.ownRowShown(ymengine::SeqCmd::Cut));
    show(SeqLane::Tik, w_.ownRowShown(ymengine::SeqCmd::Speed));  // out of the CMD row
    show(SeqLane::Smp, w_.smpShown());
    show(SeqLane::Insert, w_.mixRowShown(ymengine::SeqCmd::Insert));  // FX and SND rows, in 16 to 64 ch
    show(SeqLane::Send, w_.mixRowShown(ymengine::SeqCmd::Send));
    show(SeqLane::Gat, !drum_);
    show(SeqLane::Pnr, !m3 || w_.m_.dmaTrack(w_.cur()));  // DMA track in 3-channel mode: pan
    show(SeqLane::Rtg, true);
    show(SeqLane::Cnd, true);
    show(SeqLane::Vol, true);
    // Folded (Indus, 02/11/2026 15:06-15:30): the rows above VOL hidden, their room given to more note rows on a
    // melodic track (the eight rows of a percussion track stay); "+" then tells whether one of them holds a value.
    // In their place, the CTL row (Indus, 15:32): a mark on each step where one of them holds a value. The INS row
    // stays, just above CTL, while instruments are defined in the Instruments window (Indus, 03/11/2026 20:20 and
    // 20:24); without them, an INS value left in the pattern folds into CTL like the others.
    fold_ = w_.foldRows();
    const auto& instruments = w_.st().instruments;
    const bool keepIns =
        std::any_of(instruments.begin(), instruments.end(), [](const plugin::Instrument& i) { return i.used; });
    foldData_ = false;
    folded_.clear();
    int freed = 0;
    if (fold_) {
        for (const SeqLane l : kSeqLaneOrder) {
            if (l == SeqLane::Vol) break;
            if (!laneShown_[size_t(l)] || (l == SeqLane::Ins && keepIns)) continue;
            freed += kLaneH + kGap;
            folded_.push_back(l);
            laneShown_[size_t(l)] = false;
        }
        freed -= kLaneH + kGap;  // the CTL row
        for (int i = 0; i < std::min(curLen, ymseq::kSteps) && !foldData_; ++i)
            for (const SeqLane l : folded_)
                if (laneHoldsAt(curLane, l, i)) {
                    foldData_ = true;
                    break;
                }
    }
    // A taller window adds its pixels to those the folded rows free.
    // The same bound as noteRows_ (32 here made the pixels of the folded rows count as the window's).
    freed_ = freed;
    noteRows_ = drum_ ? kRows : rowsFor(freed + extraPx_);
    extraUsed_ = extraUsedFor(extraPx_);

    // The relative row of each visual row: every one from the bottom of the view, or folded to those of
    // the scale or to the pitches the track uses (from the bottom of the view; above the highest, every row).
    {
        const int mode = drum_ ? 0 : w_.fold();
        std::vector<int> rowsUp;
        if (mode == 2) {
            std::set<int> used;
            for (const ymseq::RectNote& n : curEd.allNotes())
                if (n.s < std::max(1, curLen)) used.insert(n.row);
            for (const int o : used)
                if (o >= VS && int(rowsUp.size()) < noteRows_) rowsUp.push_back(o);
        }
        const bool scaled = mode == 1 && sc > 0 && sc < ymseq::kScaleCount && ymseq::kScales[size_t(sc)].count > 0;
        int o = rowsUp.empty() ? VS : rowsUp.back() + 1;
        for (int guard = 0; int(rowsUp.size()) < noteRows_ && guard < 4 * kMaxRows; ++o, ++guard)
            if (!scaled || ymseq::inScale(o + octBase, sc, root)) rowsUp.push_back(o);
        for (int r = 0; r < noteRows_; ++r)
            offs_[size_t(r)] = noteRows_ - 1 - r < int(rowsUp.size()) ? rowsUp[size_t(noteRows_ - 1 - r)]
                                                                      : VS + noteRows_ - 1 - r;
    }

    // Note rows (updateSeqLabels): drums, 8 usable rows.
    for (int r = 0; r < kMaxRows; ++r) {
        rowShown_[size_t(r)] = false;
        if (r >= noteRows_) continue;
        const int off = offs_[size_t(r)];
        std::string& lab = noteLabels_[size_t(r)];
        labelDis_[size_t(r)] = false;
        if (ndrum) lab = off >= 0 && off < 8 ? std::string(ymseq::kDrumNames[size_t(off)]) : "";
        else if (digid) lab = off >= 0 && off < 8 ? "Sl " + std::to_string(w_.m_.digiPad(w_.cur(), off) + 1) : "";
        else {
            const int pc = ((off % 12) + 12) % 12;
            const int oc = trackOct + int(std::floor(off / 12.0));
            lab = std::string(ymseq::noteName(pc, latinNames ? ymseq::NoteNames::Latin : ymseq::NoteNames::English)) +
                  std::to_string(oc);
            labelDis_[size_t(r)] = !ymseq::inScale(off + octBase, sc, root);
        }
        rowShown_[size_t(r)] = drum_ ? off < 8 : true;
    }

    // Centered while a Song plays: the patterns beside the current one, for the ghosts and the columns.
    // Paged too: the patterns after it.
    const SeqWindow::SongSides sides = w_.viewSides();
    buildGhosts(curEd, sides);

    // Notes picked one by one (selNotes).
    const std::vector<ymseq::SelNote> picked = noteSel_.empty() ? std::vector<ymseq::SelNote>{} : curEd.resolve(noteSel_);
    const bool hasRb = rect_.has_value();
    const ymseq::RectBounds rb = hasRb ? rectBounds() : ymseq::RectBounds{};
    // Notes the box takes (those starting in it), drawn framed over their whole length.
    const std::vector<ymseq::RectNote> boxed = hasRb && !drum_ ? curEd.rectNotes(rb) : std::vector<ymseq::RectNote>{};
    // The edit cursor on a note (Indus, 22/12/2026 04:47): its frame round the whole note, steps [curS0, curS1).
    int curS0 = -1, curS1 = -1;
    if (!drum_ && s.curRow >= 0 && s.curRow < noteRows_ && s.curStep >= 0 && s.curStep < ymseq::kSteps)
        if (const auto k = noteCovering(curEd, curLane, s.curStep, offs_[size_t(s.curRow)])) {
            curS0 = k->s;
            curS1 = k->s + std::max(1, k->v > 1 ? curEd.voiceDur(k->s, k->v) : curEd.noteLenAt(k->s));
        }

    // Each shown column c (absolute step a): its step number, then the classes of its 13 note cells and of its control
    // cells.
    // Centered while a Song plays (Indus, 14/11/2026 01:49-01:51): beyond the edges of the current pattern,
    // the steps of the pattern played before it and of the one played after it, as if they were the current one, the
    // change of pattern marked (seam); empty only before the Song's start and after its end. A track with a length
    // of its own (Indus, 16/11/2026 08:22): the view is in its steps, the playhead on the step it plays; each
    // column shows what the track plays there, its lane of the pattern then played read at the step modulo its length,
    // so that its loop goes on across the columns and into the patterns beside.
    const bool ownLoop = w_.fixedPlayhead() && w_.trackStep_ >= 0 && w_.patStep_ >= 0 &&
                         w_.proj().tracks[size_t(w_.cur())].length > 0;
    const int curSteps = w_.steps();
    // The patterns beside the current one, each where it starts in the steps of the pattern played (pp below): all
    // those before it and after it that the Song plays, as far as the view goes (Indus, 21/11/2026 03:24:
    // past the one before and the one after, a grey area was drawn). Built for those the view shows only.
    struct Seg {
        int pat = -1, start = 0, steps = 0;
        int own = 0;    // the steps the track plays of it, past which it is dead: its own length or division
        int chain = 0;  // its place in the Song from the current pattern (-1 the one before, 1 the one after...)
        ymseq::Lane lane;
        std::optional<ymseq::LaneEditor> ed;
        VoiceSpans spans;
        std::vector<SeqWindow::StepSound> sounds;  // the sounds of its steps, for cantAct (review 23/11/2026)
    };
    std::deque<Seg> segs;  // the editors hold their lane: stable addresses
    int firstStart = 0;  // where the first of those before starts: no seam there, nothing was played before it
    for (const SeqWindow::Side& d : sides.before) firstStart -= d.steps;
    {
        const int ppLo = ownLoop ? w_.patStep_ + s.viewStart - w_.trackStep_ : s.viewStart;
        const int ppHi = ppLo + builtCols();
        const auto addSeg = [&](int pat, int start, int n, int chain) {
            if (pat < 0 || start + n <= ppLo || start >= ppHi) return;  // a Rest: nothing there
            Seg& g = segs.emplace_back();
            g.chain = chain;
            g.pat = pat;
            g.start = start;
            g.steps = n;
            g.own = n;
            if (const ymseq::TrackSeq& ts = w_.proj().tracks[size_t(w_.cur())]; ts.length > 0) {
                g.own = std::min(n, ts.length);
            } else {
                int p = 1, q = 1;
                if (ymengine::seqDivision(w_.resolution(), ts.division, p, q)) g.own = ymengine::seqDivisionSteps(n, p, q);
            }
            g.lane = w_.proj().patterns[size_t(pat)].lane(w_.cur());
            ymseq::EditContext ctx = w_.context();
            ctx.length = ownLoop ? curLen : n;
            g.ed.emplace(g.lane, ctx);
        };
        int at = 0, k = 0;
        for (const SeqWindow::Side& d : sides.before) {
            at -= d.steps;
            if (at + d.steps <= ppLo) break;
            addSeg(d.pat, at, d.steps, -++k);
        }
        at = curSteps;
        k = 0;
        for (const SeqWindow::Side& d : sides.after) {
            if (at >= ppHi) break;
            addSeg(d.pat, at, d.steps, ++k);
            at += d.steps;
        }
    }
    // The chord voices of each lane, once (walked again from step 0 for every column): the rows that an earlier
    // voice holds over each step (held) and whose last step it is (last). A voice can be held up to 256 steps
    // (64 steps back only).
    const auto voiceSpans = [&](const ymseq::LaneEditor& e, bool used) {
        VoiceSpans t;
        t.held.resize(size_t(ymseq::kSteps));
        t.last.resize(size_t(ymseq::kSteps));
        if (drum_ || !used) return t;
        for (int k = 0; k < ymseq::kSteps; ++k)
            for (int v = 2; v <= ymseq::kPolyMax; ++v) {
                const auto rr = e.voiceRow(k, v);
                if (!rr) continue;
                const int end = k + e.voiceDur(k, v) - 1;
                if (end < k) continue;
                for (int j = k + 1; j <= std::min(end, ymseq::kSteps - 1); ++j) t.held[size_t(j)].push_back(*rr);
                if (end < ymseq::kSteps) t.last[size_t(end)].push_back(*rr);
            }
        return t;
    };
    const VoiceSpans curSpans = voiceSpans(curEd, true);
    for (Seg& g : segs) g.spans = voiceSpans(*g.ed, true);
    // A note held over the end of a pattern into the next one the Song plays (Indus, 18/12/2026 10:58: Xenon, subsong 3,
    // G2 into G3): its ties at the start of the next pattern drawn as its hold, in Paged and Centered alike, and no end
    // drawn at the seam. The Song around the current pattern while it plays (songSides, whatever the view shows):
    // chain 0 the current pattern, -1 the one before, 1 the one after...
    const SeqWindow::SongSides around = ownLoop ? SeqWindow::SongSides{} : w_.songSides();
    const auto chainPat = [&](int k) {
        if (k == 0) return w_.proj().current;
        const auto& v = k < 0 ? around.before : around.after;
        const size_t i = size_t(std::abs(k) - 1);
        return i < v.size() ? v[i].pat : -1;
    };
    const auto chainSteps = [&](int k) {
        if (k == 0) return curSteps;
        const auto& v = k < 0 ? around.before : around.after;
        const size_t i = size_t(std::abs(k) - 1);
        return i < v.size() ? std::clamp(v[i].steps, 1, ymseq::kSteps) : 0;
    };
    // The track's steps 0 to `a` of a lane all tied without a note: the hold of a note from before the pattern.
    const auto tiedFromStart = [](const ymseq::Lane& l, int a) {
        for (int k = 0; k <= a; ++k)
            if (l.pat[size_t(k)] >= 0 || !l.tie[size_t(k)]) return false;
        return true;
    };
    // The row of the note held into pattern `k` of the chain from the ones before it (-999: none), looked up once.
    std::map<int, int> carryMemo;
    const std::function<int(int)> carryRow = [&](int k) -> int {
        if (const auto it = carryMemo.find(k); it != carryMemo.end()) return it->second;
        int row = -999;
        const int pat = chainPat(k), prev = chainPat(k - 1), n = chainSteps(k - 1);
        if (pat >= 0 && prev >= 0 && n > 0 && !drum_) {
            ymseq::Lane l = w_.proj().patterns[size_t(prev)].lane(w_.cur());
            const ymseq::LaneEditor e(l, w_.context());
            const int last = n - 1;
            const int st = l.pat[size_t(last)] >= 0 ? last : l.tie[size_t(last)] ? e.noteStart(last) : -1;
            if (st >= 0) row = e.relNote(st);
            else if (tiedFromStart(l, last)) row = carryRow(k - 1);
        }
        carryMemo[k] = row;
        return row;
    };
    // The first step of pattern `k` of the chain holds on the note before it.
    const auto tiedIn = [&](int k) {
        const int pat = chainPat(k);
        if (pat < 0 || drum_) return false;
        const ymseq::Lane& l = w_.proj().patterns[size_t(pat)].lane(w_.cur());
        return l.pat[0] < 0 && l.tie[0];
    };
    const auto patLabel = [](int pat) {
        return std::string(1, ymseq::bankLetter(pat)) + std::to_string(pat % ymseq::kBankSize + 1);
    };

    // The column after the last one too, whether the playhead runs or not (Indus, 20/11/2026 04:53): smooth
    // scrolling paints it as soon as playback starts, before the next refresh, and it was drawn from stale cells.
    for (int c = 0; c < builtCols(); ++c) {
        const int at = s.viewStart + c;
        // The column's source: the current pattern, or the step of a pattern beside it. pp: the column's step in the
        // pattern played (that of the playhead plus the distance to it); for a track with a length of its own, the
        // track's step there is the column modulo its length.
        const int pp = ownLoop ? w_.patStep_ + at - w_.trackStep_ : at;
        const bool inCur = pp >= 0 && pp < curSteps;
        Seg* seg = nullptr;
        if (!inCur)
            for (Seg& g : segs)
                if (pp >= g.start && pp < g.start + g.steps) {
                    seg = &g;
                    break;
                }
        const bool side = seg || (ownLoop && (at < 0 || at >= curLen));
        const int a = ownLoop ? (seg || inCur ? ((at % curLen) + curLen) % curLen : -1) : seg ? pp - seg->start : at;
        chordNames_[size_t(c)].clear();
        const ymseq::Lane& lane = seg ? seg->lane : curLane;
        const ymseq::LaneEditor& ed = seg ? *seg->ed : curEd;
        // A pattern beside the current one Paged, on a track with a length of its own (Indus, 23/12/2026 10:39):
        // dead past that length too, as the current one.
        const int effLen = ownLoop ? curLen : seg ? seg->own : curLen;
        const ymseq::Pattern& srcPat = seg ? w_.proj().patterns[size_t(seg->pat)] : w_.proj().cur();
        const bool q = a >= 0 && a % bStep == 0, dead = a >= effLen, barHit = a >= 0 && a % bBar == 0;
        StepNum& sn = stepNums_[size_t(c)];
        sn.bar = barHit;
        sn.qtr = !barHit && q;
        sn.text = q && (zoom() == 1 || barHit) ? std::to_string(a + 1) : "";  // zoomed out: the bars
        // R-1.6 (Indus, 25/11/2026 14:56): in Session, the steps before the clip's loop start do not play:
        // shaded, still editable (Claude's choice PROPOSED: the start bracket dragged back plays them again).
        sn.outLoop = w_.sessionMode() && !seg && a >= 0 && a < w_.proj().tracks[size_t(w_.cur())].phase;
        // The first step of a pattern beside the current one, or the current one's first after the one before: the
        // seam, with the name of the pattern that starts there.
        // The start of each pattern beside but the first one of all (several on either side).
        sn.seam = (seg && pp == seg->start && seg->start != firstStart) || (inCur && pp == 0 && !sides.before.empty());
        if (sn.seam) sn.text = patLabel(seg ? seg->pat : w_.proj().current);
        // Beyond 256 steps (the view does not go that far), or before step 1 (a fixed playhead near the start of the
        // pattern): nothing.
        if (a < 0 || a >= ymseq::kSteps) {
            NoteCell deadNote;
            deadNote.dead = true;
            LaneCell deadLane;
            deadLane.dead = true;
            for (auto& nc : cells_[size_t(c)]) nc = deadNote;
            for (auto& ln : lanes_) ln[size_t(c)] = deadLane;
            // No CTL marks either (Indus, 17/12/2026 15:37): they were those of the step built there before.
            foldSum_[size_t(c)].clear();
            // No VOL: the column kept the level of the step built there before.
            vol_[size_t(c)] = 15;
            volHeld_[size_t(c)] = false;
            volTo_[size_t(c)] = -1;
            continue;
        }
        const size_t A = size_t(a);
        // Relative row of the root note written at this step (-999: none). Chord voices: rows of the voices that start
        // at this step (polyRows), that an earlier voice holds over it (polyHeld), whose last step it is (polyLast).
        const int noteRow = lane.pat[A] >= 0 ? (drum_ ? lane.pat[A] : ed.relNote(a)) : -999;
        std::vector<int> polyRows;
        for (int v = 2; v <= ymseq::kPolyMax; ++v)
            if (const auto rr = ed.voiceRow(a, v)) polyRows.push_back(*rr);
        const VoiceSpans& spans = seg ? seg->spans : curSpans;
        const std::vector<int>& polyHeld = spans.held[A];
        const std::vector<int>& polyLast = spans.last[A];
        auto has = [](const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); };
        // The chord that starts here, named above the step.
        if (!drum_ && noteRow != -999 && !polyRows.empty() && w_.chordNames()) {
            std::vector<int> absNotes{noteRow + octBase};
            for (const int pr : polyRows) absNotes.push_back(pr + octBase);
            chordNames_[size_t(c)] = ymseq::chordName(absNotes, sc, root);
        }
        // The root note goes on at the next step (tied, no new note there): this step is not its last.
        const int chain = seg ? seg->chain : 0;
        const bool tieNext = a + 1 < effLen ? lane.tie[A + 1] && lane.pat[A + 1] < 0
                                            : !ownLoop && a + 1 == effLen && tiedIn(chain + 1);
        // Held from the pattern before (its ties from step 1 on, no note of its own yet).
        const int carried = !ownLoop && !drum_ && barRows && lane.pat[A] < 0 && lane.tie[A] && tiedFromStart(lane, a)
                                ? carryRow(chain)
                                : -999;
        for (int r = 0; r < noteRows_; ++r) {
            const int row = offs_[size_t(r)];
            NoteCell& nc = cells_[size_t(c)][size_t(r)];
            nc = NoteCell{};
            const bool on = noteRow == row || has(polyRows, row);
            const bool polyOn = has(polyHeld, row);
            nc.nope = !drum_ && row + octBase < ymseq::kPlayLow;  // below B0: the chip no longer follows
            bool held = false, last = false, rootHeld = false;
            if (barRows && !on && lane.pat[A] < 0 && lane.tie[A]) {  // step covered by a held note
                const int st = ed.noteStart(a);
                if ((st >= 0 && ed.relNote(st) == row) || (carried != -999 && carried == row)) {
                    held = rootHeld = true;
                    last = !tieNext;
                }
            }
            if (polyOn && !on) held = true;
            if (has(polyLast, row)) last = true;
            if (on && barRows) last = !tieNext;
            if (!on && !held && !drum_) {  // beside the current pattern too (16/11/2026)
                const Ghost& g = ghosts_[size_t(c)][size_t(r)];
                nc.ghost = g.on;
                nc.gmute = g.on && !heard(g.track);
                nc.gstart = g.on && g.start;
                nc.gend = g.on && g.end;
            }
            nc.held = held;
            // The host's notes: a frame on the steps it held them, from the step played at the press.
            if (!side && !drum_ && a >= 0 && w_.m_.hostSpanTrack_ == w_.cur())
                for (const MainWindow::HostSpan& h : w_.m_.hostSpans_) {
                    if (h.pattern != w_.proj().current || h.note - octBase != row) continue;
                    if (h.start <= h.end ? a < h.start || a > h.end : a < h.start && a > h.end) continue;
                    nc.host = true;
                    nc.hstart = nc.hstart || a == h.start;
                    nc.hend = nc.hend || a == h.end;
                }
            // .rz: resize pointer (end of a note); .nend: right end of a note, which gets a white right border.
            nc.rz = !drum_ && (((on || held) && last) || (on && lane.tie[A]));
            nc.nend = last && (on || held);
            // Chord voice not played. Deviation: its held part is greyed too (it was drawn as played).
            nc.mute = !chords && (has(polyRows, row) || polyOn) && noteRow != row && !rootHeld;
            if (!side && !picked.empty() && (on || held))
                for (const ymseq::SelNote& it : picked)
                    if (it.row == row && a >= it.s && a < it.s + ed.voiceDur(it.s, it.v)) {
                        nc.psel = true;
                        break;
                    }
            if (!side && (on || held))
                for (const ymseq::RectNote& n : boxed)
                    if (n.row == row && a >= n.s && a < n.s + n.len) {
                        nc.boxed = true;
                        nc.boxFirst = a == n.s;
                        nc.boxLast = a == n.s + n.len - 1;
                        break;
                    }
            nc.offsc = !drum_ && !ymseq::inScale(row + octBase, sc, root);
            nc.sel = !side && ((!selRow_ && selA_ >= 0 && a >= blockLo() && a <= blockHi()) ||
                     (hasRb && a >= rb.a && a <= rb.b && row >= rb.r1 && row <= rb.r2));
            nc.cur = !side && r == s.curRow && (curS0 >= 0 ? a >= curS0 && a < curS1 : a == s.curStep);
            if (nc.cur && curS0 >= 0) {
                nc.curSpan = true;
                nc.curFirst = a == curS0;
                nc.curLast = a == curS1 - 1;
            }
            nc.on = on;
            nc.qtr = q;
            nc.bar = barHit && c > 0;  // first column: the black name column already marks it
            nc.dead = dead;
            nc.octave = ymseq::octaveOf(lane.oct[A], trackOct);
        }

        // Control rows.
        const bool inSel = !side && selA_ >= 0 && a >= blockLo() && a <= blockHi();
        for (int k = 0; k < kSeqLanes; ++k) {
            LaneCell& lc = lanes_[size_t(k)][size_t(c)];
            lc = LaneCell{};
            lc.qtr = q;
            lc.dead = dead;
            lc.sel = inSel && (!selRow_ || int(*selRow_) == k) && SeqLane(k) != SeqLane::Bpm;  // BPM: not a track's
        }
        auto lc = [&](SeqLane l) -> LaneCell& { return lanes_[size_t(l)][size_t(c)]; };
        lc(SeqLane::Tie).on = lane.tie[A];
        lc(SeqLane::Slide).on = lane.slide[A];
        lc(SeqLane::Cut).on = lane.cut[A];
        // the level in force, the note's on a held step where nothing is set (its bar greyed).
        vol_[size_t(c)] = ymengine::seqVolAt(lane, int(A));
        volHeld_[size_t(c)] = !drum_ && ymengine::seqHeldAt(lane, int(A)) && !ymengine::seqVolSet(lane, int(A));
        volTo_[size_t(c)] = lane.cmdAt(ymengine::SeqCmd::VolGlide, int(A))
                                ? ymengine::seqVolAt(lane, a + 1 < effLen ? int(A) + 1 : 0)
                                : -1;
        // No note on the step, nor one held over it (Indus, 04/12/2026 10:18): no level, nothing to draw; a
        // VOL already written there stays in the pattern, hidden, until a note comes back.
        if (!ymengine::seqNoteAt(lane, int(A)) && !ymengine::seqHeldAt(lane, int(A))) {
            lc(SeqLane::Vol).blocked = true;
            lc(SeqLane::Vol).why = "No note on this step: place a note to give it a volume (15 by default)";
        }
        // Texts of the SRC row: T tone, N noise, E the envelope forms, OFF for a SID Voice.
        static const std::array<const char*, 9> mixT = {"-",  "T",  "N",   "TN", "E",
                                                        "TE", "NE", "TNE", "OFF"};
        static const std::array<const char*, 6> fxT = {"-", "CV", "SID", "SB", "CD", "FM"};  // FM Voice
        static const std::array<const char*, 4> rtgT = {"-", "2", "3", "4"};
        static const std::array<const char*, 8> cndT = {"-", "1:2", "2:2", "1:4", "4:4", "25", "50", "75"};
        lc(SeqLane::Mix).text = mixT[size_t(clampIdx(lane.mix[A], 9))];
        lc(SeqLane::Fx).text = fxT[size_t(clampIdx(lane.fx[A], 6))];
        lc(SeqLane::Slt).text = lane.slt[A] ? std::to_string(std::clamp<int>(lane.slt[A], 1, 8)) : "-";
        {
            const int sv = lane.slc[A];
            const bool act = (lane.pat[A] >= 0 && lane.slide[A]) ||
                             (lane.pat[A] < 0 && (lane.slide[A] || lane.tie[A]) && ed.slideRunsAt(a));
            lc(SeqLane::Slc).text = sv ? std::string(ymseq::kSlideCurveShort[size_t(clampIdx(sv, ymengine::kSlideCurves))]) : "-";
            lc(SeqLane::Slc).dim = !act && !sv;  // a curve written there is crossed (item 145)
        }
        lc(SeqLane::Rtg).text = rtgT[size_t(clampIdx(lane.rtg[A], 4))];
        lc(SeqLane::Cnd).text = cndT[size_t(clampIdx(lane.cnd[A], 8))];
        auto sg = [](int v) { return v > 0 ? "+" + std::to_string(v) : std::to_string(v); };
        const int o = lane.oct[A];
        lc(SeqLane::Oct).text = o ? (drum_ ? sg(o) : std::to_string(o)) : "-";
        lc(SeqLane::Ton).text = lane.ton[A] ? sg(lane.ton[A]) : "-";
        // The instrument in decimal, 1 to 127 (Indus, 29/10/2026 20:50; two hexadecimal digits until then).
        lc(SeqLane::Ins).text = lane.ins[A] ? std::to_string(lane.ins[A]) : "-";
        lc(SeqLane::Cmd).text = ymseq::cmdCellText(lane, int(A));
        {  // rows of their own: On or Off, the tempo of the pattern, the
           // shape (8 to F) and R for a restart, a tick, the offset, the cents
            using ymengine::SeqCmd;
            auto param = [&](SeqCmd k) { return int(ymengine::seqCmdParam(lane.cmdAt(k, int(A)))); };
            auto number = [&](SeqCmd k) { return lane.cmdAt(k, int(A)) ? std::to_string(param(k)) : "-"; };
            lc(SeqLane::Afl).text = switchText(lane.cmdAt(SeqCmd::Arpeggiator, int(A)));
            lc(SeqLane::Vib).text = vibText(lane.cmdAt(SeqCmd::Vibrato, int(A)));
            lc(SeqLane::Lfo).text = switchText(lane.cmdAt(SeqCmd::Lfo, int(A)));
            lc(SeqLane::Mod).text = modText(lane.cmdAt(SeqCmd::Mod, int(A)));
            // The tempo row is the pattern's: its step there (a track with a length of its own).
            const int pa = ownLoop ? (seg ? pp - seg->start : pp) : a;
            const int bpm = pa >= 0 && pa < ymseq::kSteps ? int(srcPat.bpm[size_t(pa)]) : 0;
            lc(SeqLane::Bpm).text = bpm ? std::to_string(bpm) : "-";
            std::string env;
            if (lane.cmdAt(SeqCmd::Shape, int(A))) env += "0123456789ABCDEF"[param(SeqCmd::Shape) & 15];
            if (lane.cmdAt(SeqCmd::Retrig, int(A))) env += 'R';
            lc(SeqLane::Env).text = env.empty() ? "-" : env;
            lc(SeqLane::Dly).text = number(SeqCmd::Delay);
            // The tick of the CUT, followed by F when it fades out: Fade on, in 16 to 64 ch (Indus, 01/11/2026
            // 11:24-11:28).
            lc(SeqLane::NoteCut).text = number(SeqCmd::Cut);
            if (lane.cmdAt(SeqCmd::Cut, int(A)) && cutFades) lc(SeqLane::NoteCut).text += 'F';
            lc(SeqLane::Smp).text = number(SeqCmd::Offset);
            lc(SeqLane::Tik).text = number(SeqCmd::Speed);
            lc(SeqLane::Insert).text = number(SeqCmd::Insert);  // in %
            lc(SeqLane::Send).text = number(SeqCmd::Send);
            lc(SeqLane::Insert).dot = lane.cmdAt(SeqCmd::FxSet, int(A)) != 0;  // effects of its own
            lc(SeqLane::Send).dot = lane.cmdAt(SeqCmd::MasterSet, int(A)) != 0;
            if (lane.cmdAt(SeqCmd::Fine, int(A))) {
                const int ct = std::clamp(param(SeqCmd::Fine) - ymengine::kFineCmdCenter, -kFineShown, kFineShown);
                lc(SeqLane::Tun).text = ct > 0 ? "+" + std::to_string(ct) : std::to_string(ct);
            } else lc(SeqLane::Tun).text = "-";
        }
        lc(SeqLane::Gat).text = lane.gat[A] ? std::to_string(lane.gat[A]) : "-";
        {  // CTL: the folded rows holding a value at this step
            std::string& sum = foldSum_[size_t(c)];
            sum.clear();
            if (fold_ && !dead)
                for (const SeqLane l : folded_)
                    if (laneHoldsAt(lane, l, int(A))) sum += (sum.empty() ? "" : ", ") + std::string(kLaneNames[size_t(l)]);
        }
        // PAN: 0 = the channel's pan, otherwise v·10 + 101 (v from -10 to +10); C for both 0 and the centre, else
        // L1-L10 or R1-R10.
        const int pnv = lane.pnr[A];
        lc(SeqLane::Pnr).text =
            !pnv || pnv == ymseq::kPanCenter
                ? "C"
                : std::string(pnv < ymseq::kPanCenter ? "L" : "R") +
                      std::to_string(std::max(1, int(std::lround(std::abs(pnv - ymseq::kPanCenter) / 10.0))));
        // Values that cannot act there: greyed and crossed (twelfth DAW test, item 145); empty cells where
        // nothing written could act, from the sound of the step, crossed too in the length of the track (thirteenth,
        // item 165). The patterns beside the current one, Centered, as their own steps (Indus, 23/11/2026).
        if (seg && seg->sounds.empty()) {
            const SeqWindow::LaneScope own(w_, &seg->lane);
            seg->sounds = w_.stepSounds();
        }
        const SeqWindow::LaneScope scope(w_, seg ? &lane : nullptr, seg ? &seg->sounds : nullptr, seg ? &srcPat : nullptr);
        for (const SeqLane r : {SeqLane::Mix, SeqLane::Fx, SeqLane::Ins, SeqLane::Env, SeqLane::Smp, SeqLane::Gat,
                                SeqLane::Rtg, SeqLane::Cnd, SeqLane::Oct, SeqLane::Ton, SeqLane::Afl, SeqLane::Vib,
                                SeqLane::Lfo, SeqLane::Mod, SeqLane::Tun, SeqLane::Dly, SeqLane::Slc, SeqLane::Tik,
                                SeqLane::Bpm, SeqLane::Insert, SeqLane::Send}) {
            if (a < 0 || !laneShown_[size_t(r)]) continue;
            std::string why = w_.cantAct(r, a);
            if (why.empty()) continue;
            const bool empty = lc(r).text == "-";
            lc(r).nope = !empty || !dead;
            lc(r).blocked = lc(r).nope && empty;
            if (lc(r).nope) lc(r).why = std::move(why);
        }
    }
    repaint();
    if (w_.ses().overview) w_.overMap_.repaint();  // the overview follows the grid (refreshOverview)
}

bool SeqGrid::heard(int track) const {
    if (track < 0) return true;
    const MainWindow& m = w_.m_;
    if (m.iv(track, plugin::Track::Mute) != 0) return false;
    if (m.iv(track, plugin::Track::Solo) != 0) return true;
    for (int j = 0; j < m.voices(); ++j)
        if (m.iv(j, plugin::Track::Solo) != 0) return false;
    return true;
}

template <class Sides>
void SeqGrid::buildGhosts(const ymseq::LaneEditor& ed, const Sides& sides) {
    // buildGhostIndex: notes of the other melodic tracks, at the pitch of the current track. Only the playable tracks
    // count (the prototype went through the 16 tracks even in 3-channel mode).
    for (auto& col : ghosts_) col.fill(Ghost{});
    if (!w_.ses().ghost || drum_) return;
    (void)ed;
    const ymseq::Project& pr = w_.proj();
    const int cur = w_.cur(), base = (w_.trackOct() + 1) * 12, start = w_.ses().viewStart;
    // Centered while a Song plays: the patterns played before and after the current one, beside it, have their
    // ghosts too (Indus, 16/11/2026 07:45: always shown, before they are played and after), as their own notes.
    const int curSteps = w_.steps();
    // A current track with a length of its own: the columns are its steps, the step p of the pattern played
    // at column p + shift.
    const int shift = w_.fixedPlayhead() && w_.trackStep_ >= 0 && w_.patStep_ >= 0 && pr.tracks[size_t(cur)].length > 0
                          ? w_.trackStep_ - w_.patStep_
                          : 0;
    // side: a pattern beside the current one, which may be the current one again (an entry of the Song played more
    // than once; Indus, 20/11/2026 16:40, its ghosts were taken for the current pattern's and left out beyond
    // its edges).
    struct Source {
        int pat, offset;
        bool side;
    };
    std::vector<Source> sources{{pr.current, shift, false}};
    // All of them on either side, as far as the view goes.
    const int lo = start - shift, hi = lo + builtCols();
    for (int at = 0; const SeqWindow::Side& d : sides.before) {
        at -= d.steps;
        if (at + d.steps <= lo) break;
        if (d.pat >= 0 && at < hi) sources.push_back({d.pat, shift + at, true});
    }
    for (int at = curSteps; const SeqWindow::Side& d : sides.after) {
        if (at >= hi) break;
        if (d.pat >= 0 && at + d.steps > lo) sources.push_back({d.pat, shift + at, true});
        at += d.steps;
    }
    // P4 (Indus, 25/11/2026 09:17): in Session, the other clips of the same scene (the current pattern) as
    // they sound with the clip edited, each on its own loop (its length and phase), repeated over the clip's steps.
    const bool looped = w_.sessionMode() && sources.size() == 1;
    for (int j = 0; j < w_.m_.voices(); ++j) {
        if (j == cur) continue;
        const int g = int(plugin::effectiveGenerator(w_.m_.values_, j));
        if (g == int(ymengine::Generator::Digidrum) || g == int(ymengine::Generator::Chipdrum)) continue;
        const int oct = pr.tracks[size_t(j)].octave;
        if (looped) {
            const ymseq::Lane& l = pr.cur().lane(j);
            const int lenJ = std::clamp(pr.trackLength(j, w_.resolution()), 1, ymseq::kSteps);
            const int span = std::clamp(w_.length(), 1, ymseq::kSteps);
            // Each clip loops between its start (phase) and its end, as the engine plays it in Session (R-1.6).
            const int phJ = std::clamp(pr.tracks[size_t(j)].phase, 0, lenJ - 1);
            const int phC = std::clamp(pr.tracks[size_t(cur)].phase, 0, span - 1);
            // The note covering each step of the other clip (its start), -1 none; a tie does not cross its loop start.
            std::vector<int> cover(size_t(lenJ), -1);
            for (int s = phJ; s < lenJ; ++s)
                cover[size_t(s)] = l.pat[size_t(s)] >= 0 ? s
                                   : s > phJ && l.tie[size_t(s)] && cover[size_t(s - 1)] >= 0 ? cover[size_t(s - 1)]
                                                                                             : -1;
            // R-1.4: column c of the clip edited is reached c - phC of its steps after the launch (none before
            // its start); that time in the other track's steps (a division of its own, either side: p / q steps of
            // the Song per step), then its step in its own loop.
            int pC = 1, qC = 1, pJ = 1, qJ = 1;
            ymengine::seqDivision(w_.resolution(), pr.tracks[size_t(cur)].division, pC, qC);
            ymengine::seqDivision(w_.resolution(), pr.tracks[size_t(j)].division, pJ, qJ);
            const auto at = [&](int c) {
                if (c < phC) return -1;
                const int64_t e = int64_t(c - phC) * pC * qJ / (int64_t(qC) * pJ);
                return phJ + int(e % (lenJ - phJ));
            };
            const int cols = std::min(builtCols(), int(ghosts_.size()));
            for (int c = phC; c < span; ++c) {
                const int col = shift + c - start;
                if (col < 0 || col >= cols) continue;
                const int sj = at(c), st = cover[size_t(sj)];
                if (st < 0) continue;
                const int row = (ymseq::octaveOf(l.oct[size_t(st)], oct) + 1) * 12 + l.pat[size_t(st)] - base;
                const int r = rowOf(row);
                if (r < 0 || r >= noteRows_) continue;
                const int nx = at(c + 1);
                const bool last = c + 1 >= span || nx == st || cover[size_t(nx)] != st;
                ghosts_[size_t(col)][size_t(r)] = {true, sj == st || c == phC, last, int8_t(j)};
            }
            continue;
        }
        // A track with a length of its own (no division of its own) loops on its own (Indus, 24/12/2026 08:06,
        // Paged or Centered, its ghost showed in the current pattern only): each column shows the step it
        // plays there, read in the lane of the pattern then played. Stopped, the current pattern's steps past its
        // loop repeat the loop from its phase, as the Tracker shows them; playing, the engine's step
        // of the track goes on across the columns, from each start of a pattern with Restart on Pattern (and on a
        // Song entry, for the patterns beside: Claude's choice PROPOSED, the entry beside taken as another one).
        const ymseq::TrackSeq& tj = pr.tracks[size_t(j)];
        int pD = 1, qD = 1;
        if (tj.length > 0 && !ymengine::seqDivision(w_.resolution(), tj.division, pD, qD)) {
            const int lenJ = std::clamp(tj.length, 1, ymseq::kSteps);
            const int ph = std::clamp(tj.phase, 0, lenJ - 1);
            const int js = w_.tracksStep_[size_t(j)];
            const bool live = w_.patStep_ >= 0 && js >= 0;
            const auto restart = ymengine::SeqRestart(std::clamp(tj.restart, 0, ymengine::kSeqRestarts - 1));
            const int cols = std::min(builtCols(), int(ghosts_.size()));
            const auto mod = [](int64_t a, int n) { return int(((a % n) + n) % n); };
            for (const Source& src : sources) {
                const ymseq::Pattern& pat = src.side ? pr.patterns[size_t(src.pat)] : pr.cur();
                const ymseq::Lane& l = pat.lane(j);
                const int n = src.side ? std::max(1, pat.steps) : curSteps;
                const int rel = src.offset - shift;  // where it starts, in the current pattern's steps
                const bool own = restart == ymengine::SeqRestart::Pattern ||
                                 (src.side && restart == ymengine::SeqRestart::SongEntry);
                const auto stepAt = [&](int s) {
                    if (live) return own ? mod(int64_t(s) + ph, lenJ) : mod(int64_t(js) + rel + s - w_.patStep_, lenJ);
                    return s < lenJ ? s : ph + (s - lenJ) % (lenJ - ph);
                };
                // The note that covers each step (its start, -1 none): a tie does not cross the loop's start.
                int prevStep = -1, head = -1;
                for (int s = 0; s < n; ++s) {
                    const int sj = stepAt(s);
                    if (l.pat[size_t(sj)] >= 0) head = s;
                    else if (!(head >= 0 && sj == prevStep + 1 && l.tie[size_t(sj)])) head = -1;
                    prevStep = sj;
                    if (head < 0) continue;
                    const int st = stepAt(head);
                    const int row = (ymseq::octaveOf(l.oct[size_t(st)], tj.octave) + 1) * 12 + l.pat[size_t(st)] - base;
                    const int r = rowOf(row);
                    const int c = src.offset + s - start;
                    if (r < 0 || r >= noteRows_ || c < 0 || c >= cols) continue;
                    const int at = rel + s;
                    if (src.side ? at >= 0 && at < curSteps : (at < 0 || at >= curSteps) && sources.size() > 1) continue;
                    const int nx = s + 1 < n ? stepAt(s + 1) : -1;
                    const bool last = nx < 0 || l.pat[size_t(nx)] >= 0 || nx != sj + 1 || !l.tie[size_t(nx)];
                    ghosts_[size_t(c)][size_t(r)] = {true, s == head, last, int8_t(j)};
                }
            }
            continue;
        }
        for (const Source& src : sources) {
            const bool side = src.side;
            const ymseq::Pattern& pat = side ? pr.patterns[size_t(src.pat)] : pr.cur();
            const ymseq::Lane& l = pat.lane(j);
            const int len = side ? pat.steps : pr.trackLength(j);
            for (int s = 0; s < len; ++s) {
                if (l.pat[size_t(s)] < 0) continue;
                // Absolute note of the other track's root, as a relative row of the current track; d: its length in
                // steps (the tied steps that follow it).
                const int row = (ymseq::octaveOf(l.oct[size_t(s)], oct) + 1) * 12 + l.pat[size_t(s)] - base;
                int d = 1;
                while (s + d < len && l.pat[size_t(s + d)] < 0 && l.tie[size_t(s + d)]) ++d;
                const int r = rowOf(row);
                if (r < 0 || r >= noteRows_) continue;
                for (int k = 0; k < d; ++k) {
                    const int col = src.offset + s + k - start;
                    if (col < 0 || col >= std::min(builtCols(), int(ghosts_.size()))) continue;
                    // The current pattern's columns only from its own notes, a side's beyond its edges.
                    const int at = src.offset - shift + s + k;
                    const bool beyond = at < 0 || at >= curSteps;
                    if (side ? !beyond : beyond && sources.size() > 1) continue;
                    ghosts_[size_t(col)][size_t(r)] = {true, k == 0, k == d - 1, int8_t(j)};
                }
            }
        }
    }
}

// Moves the playhead to absolute step `step` (-1: none) and repaints the grid and the overview.
void SeqGrid::markStep(int step) {
    if (step == playStep_) return;
    const int old = playStep_;
    playStep_ = step;
    // The two columns alone, with the margin of two cells each side for what paint() lets overflow (the .psel
    // outline, a bar number's text); the whole grid when the Centered playhead scrolls it or playback starts or stops.
    // The whole grid too when the Centered mode changed since the last step: its drawing is all shifted.
    const bool centered = w_.fixedPlayhead(), wasCentered = centeredDrawn_;
    centeredDrawn_ = centered;
    if (centered || wasCentered || old < 0 || step < 0) {
        repaint();
    } else {
        const Rect gb = bounds();
        const int start = w_.ses().viewStart;
        for (const int s : {old, step}) {
            const int c = s - start;
            if (c < 0 || c >= paintCols()) continue;
            repaint(Rect{colX(c) - 2 * kCellW, gb.y, cellW(c) + 4 * kCellW, gb.h}.intersect(gb));
        }
    }
    if (w_.ses().overview) w_.overMap_.repaint();  // playhead of the overview
}

// Selections: each clear or set reads the grid again (refresh) so that the classes of the cells follow.
void SeqGrid::clearRect() {
    if (!rect_) return;
    rect_.reset();
    refresh();
}

void SeqGrid::clearBlock() {
    selA_ = selB_ = -1;
    selRow_.reset();
    refresh();
}

void SeqGrid::clearNoteSel() {
    if (noteSel_.empty()) return;
    noteSel_.clear();
    refresh();
}

void SeqGrid::clearSelections() {
    rect_.reset();
    rightSel_.reset();
    selA_ = selB_ = -1;
    selRow_.reset();
    noteSel_.clear();
}

// The box with its corners ordered: steps a..b, relative rows r1..r2.
ymseq::RectBounds SeqGrid::rectBounds() const {
    if (!rect_) return {};
    return {std::min(rect_->a, rect_->b), std::max(rect_->a, rect_->b), std::min(rect_->r1, rect_->r2),
            std::max(rect_->r1, rect_->r2)};
}

void SeqGrid::setNoteSel(std::vector<ymseq::SelKey> keys) {
    noteSel_ = std::move(keys);
    refresh();
}

void SeqGrid::setBlock(int a, int b) {
    selA_ = a;
    selB_ = b;
    refresh();
}

void SeqGrid::setAlt(bool alt) {
    if (alt == alt_) return;
    alt_ = alt;
}

// ------------------------------------------------------------------------------------------- drawing

// The columns shown, then those that fill the rest of the span (beyond the last whole step, or beyond 256 columns in a
// wide window) and the one smooth scrolling brings in. They are painted as the columns after the
// view: the steps that follow, dead past the pattern's end; only the cols() shown take clicks.
int SeqGrid::builtCols() const noexcept {
    const int pitch = cellW_ + kGap;  // a step of ×1
    const int fill = (span() * zoom() + pitch - 1) / pitch;
    return std::clamp(std::max(cols(), fill) + 1, 1, kBuiltCols);
}

int SeqGrid::paintCols() const noexcept { return builtCols(); }

// Paints from the cache of refresh(): labels and step numbers first, then the cells row by row, clipped to the cell
// area; columns far outside the clip are skipped.
void SeqGrid::paint(Painter& p) {
    const Rect gb = bounds();
    // Smooth scrolling: Centered while playing, the columns move left by the pixel within the step played,
    // the playhead a fixed green band in the middle that they go through.
    const bool smooth = w_.fixedPlayhead() && playStep_ >= 0;
    const int pitch = colX(1) - colX(0);
    const int off = smooth ? std::clamp(int(w_.playFrac_ * pitch), 0, std::max(0, pitch - 1)) : 0;
    const int cellsX = colX(0);
    const Rect cellsArea{cellsX, gb.y, std::max(0, gb.right() - kBorder - cellsX), gb.h};
    const Rect band{colX(cols() / 2), gb.y + kBorder, cellW(cols() / 2), gb.h - 2 * kBorder};
    const auto rs = rows();
    // Border, gaps and labels in black: only where no cell paints over it, each cell filling its own box. A
    // dead cell is blended over black (its opacity group): black under it too.
    {
        p.fill({gb.x, gb.y, cellsX - gb.x, gb.h}, colors::kBlack);                             // labels' side
        p.fill({cellsArea.right(), gb.y, gb.right() - cellsArea.right(), gb.h}, colors::kBlack);  // right border
        const gemui::ClipScope clip(p, cellsArea);
        shift_ = off;
        const int n = paintCols();
        int y = gb.y;
        for (const RowBox& b : rs) {
            if (b.kind != RowBox::Kind::Note && b.kind != RowBox::Kind::Lane && b.kind != RowBox::Kind::Summary) continue;
            const int top = gb.y + b.y;
            if (top > y) p.fill({cellsArea.x, y, cellsArea.w, top - y}, colors::kBlack);
            y = std::max(y, top + b.h);
            p.fill({cellsArea.x, top, colX(0) - cellsArea.x, b.h}, colors::kBlack);
            for (int c = 0; c < n; ++c) {
                const int x = colX(c) + cellW(c);
                p.fill({x, top, colX(c + 1) - x, b.h}, colors::kBlack);
                const bool dead = b.kind == RowBox::Kind::Note    ? cells_[size_t(c)][size_t(b.index)].dead
                                  : b.kind == RowBox::Kind::Lane ? lanes_[size_t(b.index)][size_t(c)].dead
                                                                  : lanes_[size_t(SeqLane::Vol)][size_t(c)].dead;
                if (dead) p.fill({colX(c), top, cellW(c), b.h}, colors::kBlack);
            }
            p.fill({colX(n), top, cellsArea.right() - colX(n), b.h}, colors::kBlack);
        }
        if (gb.bottom() > y) p.fill({cellsArea.x, y, cellsArea.w, gb.bottom() - y}, colors::kBlack);
        shift_ = 0;
    }
    const int lx = gb.x + kBorder + orderW_;  // the order column first, on the left (Indus, 04/12/2026 10:11)
    // Content without position (labels, step numbers), then the cells (position:relative) in DOM order.
    for (const RowBox& b : rs) {
        const Rect lab{lx, gb.y + b.y, kLabelW, b.h};
        switch (b.kind) {
        case RowBox::Kind::Header: {
            const gemui::ClipScope clip(p, cellsArea);
            shift_ = off;
            paintHeader(p, b);
            shift_ = 0;
            break;
        }
        case RowBox::Kind::Note: paintLabel(p, lab, noteLabels_[size_t(b.index)], labelDis_[size_t(b.index)]); break;
        case RowBox::Kind::Lane:
            paintLabel(p, lab, kLaneNames[size_t(b.index)], false);
            // At the top of VOL's name: "-" folds the rows above, "+" in the same place shows them again.
            if (SeqLane(b.index) == SeqLane::Vol) {
                const char* sign = fold_ ? "+" : "-";
                p.text(sign, lab.x + (lab.w - Font::width(sign, 10)) / 2, lab.y + 2, 10, colors::kWhite);
            }
            break;
        case RowBox::Kind::Summary: paintLabel(p, lab, "CTL", false); break;
        case RowBox::Kind::Sep: break;
        }
    }
    const int start = w_.ses().viewStart;
    // Cell far from the drawing area: nothing visible to paint (margin of one cell for the .psel outline and a text
    // that would overflow).
    const auto away = [&p](const Rect& r) {
        return Rect{r.x - kCellW, r.y - kCellW, r.w + 2 * kCellW, r.h + 2 * kCellW}.intersect(p.clip()).empty();
    };
    const gemui::ClipScope clip(p, cellsArea);
    shift_ = off;
    const int n = paintCols();
    for (const RowBox& b : rs) {
        if (b.kind == RowBox::Kind::Note)
            for (int c = 0; c < n; ++c) {
                const Rect r{colX(c), gb.y + b.y, cellW(c), b.h};
                if (away(r)) continue;
                const NoteCell& nc = cells_[size_t(c)][size_t(b.index)];
                const bool play = start + c == playStep_ && !smooth;
                if (nc.dead) p.beginOpacity(r, 0.35);
                paintNoteCell(p, r, nc, play);
                if (nc.dead) p.endOpacity();
                // .psel: 4 px outline at -2 px, painted with the cell (the following cells cover it).
                if (nc.psel) p.frame({r.x - 2, r.y - 2, r.w + 4, r.h + 4}, 4, colors::kBlack);
            }
        else if (b.kind == RowBox::Kind::Lane)
            for (int c = 0; c < n; ++c) {
                const Rect r{colX(c), gb.y + b.y, cellW(c), b.h};
                if (away(r)) continue;
                const bool dead = lanes_[size_t(b.index)][size_t(c)].dead;
                if (dead) p.beginOpacity(r, 0.35);
                paintLaneCell(p, r, SeqLane(b.index), c, start + c == playStep_ && !smooth);
                if (dead) p.endOpacity();
            }
        else if (b.kind == RowBox::Kind::Summary)  // CTL: a black square where a folded row holds a value
            for (int c = 0; c < n; ++c) {
                const Rect r{colX(c), gb.y + b.y, cellW(c), b.h};
                if (away(r)) continue;
                const LaneCell& ref = lanes_[size_t(SeqLane::Vol)][size_t(c)];
                const bool play = start + c == playStep_ && !smooth;
                if (ref.dead) p.beginOpacity(r, 0.35);
                // kPaper: white in Color too, its columns as in Mono (Indus, 18/11/2026 06:27). Before and after
                // the pattern, the grid's dead grey as the other rows (Indus, 17/12/2026 15:37).
                p.fill(r, play       ? playInk()
                          : ref.dead ? cellBackground((ref.qtr ? kQtrBit : 0u) | kDead).c
                          : ref.qtr  ? kQtr
                                     : colors::kPaper);
                if (!foldSum_[size_t(c)].empty())
                    p.fill({r.x + (r.w - 6) / 2, r.y + (r.h - 6) / 2, 6, 6}, play ? colors::kWhite : colors::kBlack);
                if (ref.dead) p.endOpacity();
            }
    }
    // The change of pattern while a Song plays, Centered: a red rule at the left edge of the seam's column,
    // from the step numbers down, the name of the pattern starting there in its number cell.
    // Monochrome (Indus, 02/12/2026 11:30, his pick B): the rule black, 5 px, edged in white (1 px each side;
    // 16:38: « une ligne de 5px », the 3 px black in a 5 px white band before).
    const bool mono = !gemui::falconLook() && !gemui::prototypeLook();
    for (int c = 0; c < n; ++c)
        if (stepNums_[size_t(c)].seam) {
            if (mono) {
                p.fill({colX(c) - 4, gb.y + kBorder, 7, gb.h - 2 * kBorder}, colors::kWhite);
                p.fill({colX(c) - 3, gb.y + kBorder, 5, gb.h - 2 * kBorder}, colors::kBlack);
            } else {
                p.fill({colX(c) - 2, gb.y + kBorder, 3, gb.h - 2 * kBorder}, colors::kLed);
            }
        }
    // In Session, the steps before the clip's loop start, not played, shaded.
    for (int c = 0; c < n; ++c)
        if (stepNums_[size_t(c)].outLoop)
            p.shade({colX(c), gb.y + kBorder + kHeaderH, cellW(c), gb.h - 2 * kBorder - kHeaderH}, colors::kBlack,
                    0.3);
    // The step the track's loop starts from, its phase: a rule at its column's left edge, a small triangle
    // on top.
    if (const int ph = w_.proj().tracks[size_t(w_.cur())].phase; ph > 0)
        for (int c = 0; c < n; ++c)
            if (w_.absCol(c) == ph) {
                const gemui::Color ink = gemui::falconLook() ? gemui::rgb(0x00, 0x00, 0xAA) : colors::kBlack;
                const int x = colX(c) - 1, y = gb.y + kBorder;
                p.fill({x, y, 2, gb.h - 2 * kBorder}, ink);
                for (int k = 0; k < 4; ++k) p.fill({x - 3 + k, y + k, 8 - 2 * k, 1}, ink);
                break;
            }
    paintCtrlFrame(p);
    shift_ = 0;
    // The playhead, fixed; black in monochrome, over the VOL row too, as the rest of its column
    // (Indus, 05/12/2026 22:55).
    if (smooth) p.shade(band, playInk(), gemui::falconLook() ? 0.45 : 0.6);
}

// The steps and the notes the pads of a grid controller cover, framed as in the Session (Indus, 12/12/2026 09:53,
// « Il faut un cadre de repérage de position du contrôleur comme celui de session »). An edge beyond the
// columns or the note rows shown stays out of sight; the frame over the note rows only.
void SeqGrid::paintCtrlFrame(Painter& p) const {
    const SessionWindow::SeqFrame& f = w_.m_.sessionWindow().seqFrame();
    if (!f.pianoRoll) return;
    const Rect gb = bounds();
    const int lo = f.row0, hi = f.row0 + f.rows - 1;
    int top = gb.bottom(), bottom = gb.y, offTop = INT_MIN, offBottom = INT_MAX, y0 = INT_MAX, y1 = INT_MIN;
    for (const RowBox& b : rows()) {
        if (b.kind != RowBox::Kind::Note) continue;
        const int off = rowOff(b.index), y = gb.y + b.y;
        top = std::min(top, y);
        bottom = std::max(bottom, y + b.h);
        offTop = std::max(offTop, off);
        offBottom = std::min(offBottom, off);
        if (off < lo || off > hi) continue;
        y0 = std::min(y0, y);
        y1 = std::max(y1, y + b.h);
    }
    if (top >= bottom) return;
    constexpr int kOut = 12;  // an edge out of sight: beyond the clip, frame included
    if (hi > offTop) y0 = top - kOut;
    if (lo < offBottom) y1 = bottom + kOut;
    if (y0 >= y1) return;
    const int c0 = f.col0 - w_.ses().viewStart, c1 = c0 + f.cols - 1;
    const int x0 = colX(c0), x1 = colX(c1) + cellW(c1);
    const gemui::ClipScope clip(p, Rect{gb.x, top - 4, gb.w, bottom - top + 8});
    SessionGrid::paintFrame(p, Rect{x0, y0, x1 - x0, y1 - y0});
}

bool SeqGrid::scrollCells(double fracBefore) {
    if (!w_.fixedPlayhead() || playStep_ < 0) return false;
    const int pitch = colX(1) - colX(0);
    const int offBefore = std::clamp(int(fracBefore * pitch), 0, std::max(0, pitch - 1));
    const int off = std::clamp(int(w_.playFrac_ * pitch), 0, std::max(0, pitch - 1));
    const int dx = off - offBefore;
    if (dx <= 0) return false;
    if (dx % 2 != 0) {  // an odd move: only without dead cells, whose dither would not match
        const int n = paintCols();
        for (int c = 0; c < n; ++c) {
            for (int r = 0; r < noteRows_; ++r)
                if (cells_[size_t(c)][size_t(r)].dead) return false;
            for (const auto& lane : lanes_)
                if (lane[size_t(c)].dead) return false;
        }
    }
    gemui::Desktop* desk = desktop();
    if (!desk) return false;
    const Rect gb = bounds();
    const int cellsX = colX(0);
    const Rect cellsArea = Rect{cellsX, gb.y, std::max(0, gb.right() - kBorder - cellsX), gb.h}.intersect(gb);
    if (!desk->scrollArea(*this, cellsArea, {-dx, 0})) return false;
    const Rect band{colX(cols() / 2), gb.y + kBorder, cellW(cols() / 2), gb.h - 2 * kBorder};
    repaint(Rect{band.x - dx, band.y, band.w + dx, band.h}.intersect(cellsArea));
    return true;
}

void SeqGrid::paintHeader(Painter& p, const RowBox& b) const {
    // .snum: 13 px including a 3 px bottom rule, 8 px font on an 11 px line; .bar in bold with a 4 px stroke on the
    // left; .play in green.
    const int top = bounds().y + b.y;
    const int start = w_.ses().viewStart;
    const int base = baselineIn(top, 11, 8);
    const bool narrow = zoom() > 1;  // zoomed out: the number of a bar runs over the cells after it
    const bool smooth = w_.fixedPlayhead() && playStep_ >= 0;  // the band shows the playhead
    for (int pass = 0; pass < (narrow ? 2 : 1); ++pass)
        for (int c = 0; c < paintCols(); ++c) {
            const StepNum& sn = stepNums_[size_t(c)];
            const Rect r{colX(c), top, cellW(c), b.h - 3};
            const bool play = start + c == playStep_ && !smooth;
            const Color ink = play ? colors::kWhite : sn.bar || sn.qtr ? colors::kBlack : kStepNum;
            if (pass == 1) {
                if (!sn.text.empty()) smallText(p, sn.text, r.x + 5, Font::width(sn.text, 9, -1, gemui::Face::kSmall), base, ink, sn.bar);
                continue;
            }
            p.fill(r, play ? playInk() : colors::kWhite);
            // No stroke on the first column: against the black name column, it made that column look 4 px wider
            // (third DAW test, item 24).
            if (sn.bar && c > 0) p.fill({r.x, r.y, narrow ? 2 : 4, r.h}, colors::kBlack);
            if (!narrow) smallText(p, sn.text, r.x, r.w, base, ink, sn.bar);
        }
    // The chord names: a black tag from the step where the chord starts, over the step numbers.
    for (int c = 0; c < paintCols(); ++c) {
        const std::string& name = chordNames_[size_t(c)];
        if (name.empty()) continue;
        const double tw = Font::width(name, 9, Font::length(name) > 2 ? -1 : 0, gemui::Face::kSmall);
        const Rect r{colX(c), top, int(std::ceil(tw)) + 4, b.h - 3};
        p.fill(r, colors::kBlack);
        smallText(p, name, r.x, r.w, base, colors::kWhite);
    }
    // P3 (Indus, 25/11/2026 09:17): in Session, the clip's loop, a red bracket at its start (the phase) and
    // one at its end (the track's own length), which a drag moves.
    if (w_.sessionMode())
        for (const bool end : {false, true}) {
            const int x = loopEdgeX(end);
            if (x < 0) continue;
            const int bx = end ? x - 7 : x;
            // Black in monochrome, as the changes of pattern.
            const Color ink = !gemui::falconLook() && !gemui::prototypeLook() ? colors::kBlack : colors::kLed;
            p.fill({end ? x - 3 : x, top, 3, b.h - 3}, ink);
            p.fill({bx, top, 7, 2}, ink);
            p.fill({bx, top + b.h - 5, 7, 2}, ink);
        }
}

int SeqGrid::loopEdgeX(bool end) const {
    if (!w_.sessionMode()) return -1;
    const int step = end ? w_.length() : w_.proj().tracks[size_t(w_.cur())].phase;
    const int col = step - w_.ses().viewStart;
    if (col < 0 || col > cols()) return -1;
    const int x = end ? colX(col) - gapW() : colX(col);
    return x <= bounds().right() ? x : -1;
}

bool SeqGrid::inHeader(gemui::Point p) const noexcept {
    const Rect gb = bounds();
    return p.y >= gb.y + kBorder && p.y < gb.y + kBorder + kHeaderH && p.x >= colX(0) - kGap && p.x < gb.right();
}

int SeqGrid::boundaryAt(int x) const noexcept {
    int best = 0;
    for (int c = 1; c <= cols(); ++c)
        if (std::abs(colX(c) - x) < std::abs(colX(best) - x)) best = c;
    return w_.ses().viewStart + best;
}

void SeqGrid::paintLabel(Painter& p, const Rect& r, const std::string& text, bool dis) const {
    // .rl: 10 px white text centred on black; .dis (degree out of scale) at 45 %.
    if (text.empty()) return;
    const double tw = Font::width(text, 10);
    const double lh = Font::lineBox(text, 10).height();
    p.text(text, r.x + (r.w - tw) / 2, r.y + (r.h - lh) / 2, 10, dis ? kLabelDis : colors::kWhite);
}

// Note cell in the CSS paint order: background of the class cascade (or the checkerboard of a muted voice), inset
// shadow, white borders of the note, octave digit, then the ghost band (::before).
void SeqGrid::paintNoteCell(Painter& p, const Rect& r, const NoteCell& c, bool play) const {
    unsigned f = 0;
    if (c.nope) f |= kNope;
    if (c.qtr) f |= kQtrBit;
    if (c.offsc) f |= kOffscBit;
    if (play) f |= kPlay;
    if (c.on) f |= kOnc;
    if (c.dead) f |= kDead;
    if (c.sel) f |= kSel;
    if (c.held) f |= kHeld;
    // 1 px white borders of the notes (border-box): top and bottom, left for a start, right for an end.
    const bool bt = c.on || c.held, bl = c.on, br = c.nend && (c.on || c.held);
    const Rect pad{r.x + (bl ? 1 : 0), r.y + (bt ? 1 : 0), r.w - (bl ? 1 : 0) - (br ? 1 : 0), r.h - (bt ? 2 : 0)};
    if (c.mute) {  // voice kept but muted: checkerboard on white, !important
        checker(p, r, {pad.x, pad.y});
    } else {
        const Bg bg = cellBackground(f);
        if (bg.stripes) stripes(p, r, pad);
        else p.fill(r, bg.c);
    }
    insetShadow(p, pad, (c.on && c.sel && !c.boxed) || (c.cur && !c.curSpan), c.bar);
    if (c.curSpan) {
        // The cursor round the whole note, across the gaps between its steps: 4 px green, in monochrome a
        // black frame between two white edges, as the cursor of one cell.
        const int x0 = c.curFirst ? pad.x : r.x, x1 = c.curLast ? pad.right() : r.right() + gapW();
        const auto band = [&](int in, int th, Color ink) {
            p.fill({x0, pad.y + in, x1 - x0, th}, ink);
            p.fill({x0, pad.bottom() - in - th, x1 - x0, th}, ink);
            if (c.curFirst) p.fill({pad.x + in, pad.y + in, th, pad.h - 2 * in}, ink);
            if (c.curLast) p.fill({pad.right() - in - th, pad.y + in, th, pad.h - 2 * in}, ink);
        };
        if (!gemui::falconLook() && !gemui::prototypeLook()) {
            band(0, 4, colors::kWhite);
            band(1, 2, colors::kBlack);
        } else band(0, 4, colors::kGreen);
    }
    if (c.boxed) {
        // One 4 px green frame round the whole note taken by the box: top and bottom on each of its steps and
        // across the gap to the next one, the left side on its first step, the right side on its last.
        const int x0 = c.boxFirst ? pad.x : r.x, x1 = c.boxLast ? pad.right() : r.right() + gapW();
        const Color boxInk = gemui::falconLook() ? colors::kGreen : kMonoBox;  // grey in monochrome
        p.fill({x0, pad.y, x1 - x0, 4}, boxInk);
        p.fill({x0, pad.bottom() - 4, x1 - x0, 4}, boxInk);
        if (c.boxFirst) p.fill({pad.x, pad.y, 4, pad.h}, boxInk);
        if (c.boxLast) p.fill({pad.right() - 4, pad.y, 4, pad.h}, boxInk);
    }
    if (bt) {
        p.fill({r.x, r.y, r.w, 1}, colors::kWhite);
        p.fill({r.x, r.bottom() - 1, r.w, 1}, colors::kWhite);
    }
    if (bl) p.fill({r.x, r.y, 1, r.h}, colors::kWhite);
    if (br) p.fill({r.right() - 1, r.y, 1, r.h}, colors::kWhite);
    if (c.on && r.w >= 12) {  // octave of the note: black on black, except while playing or on the checkerboard
        const Color ink = play ? colors::kWhite : colors::kBlack;
        const std::string t = std::to_string(c.octave);
        const double lh = Font::lineBox(t, 9).height();
        p.text(t, pad.x + (pad.w - Font::width(t, 9, 0, gemui::Face::kSmall)) / 2, pad.y + (pad.h - lh) / 2, 9, ink, 0,
               gemui::Face::kSmall);
    }
    if (c.ghost) {  // ::before: 12 px grey band edged with white
        Rect g{r.x, r.y + 2, r.w, r.h - 4};
        if (c.gstart) g = {g.x + 1, g.y, g.w - 1, g.h};
        if (c.gend) g = {g.x, g.y, g.w - 1, g.h};
        p.fill(g, c.gmute ? kGhostMuted : kGhost);  // a track not heard: paler
        p.fill({g.x, g.y, g.w, 1}, colors::kWhite);
        p.fill({g.x, g.bottom() - 1, g.w, 1}, colors::kWhite);
        if (c.gstart) p.fill({g.x, g.y, 1, g.h}, colors::kWhite);
        if (c.gend) p.fill({g.right() - 1, g.y, 1, g.h}, colors::kWhite);
    }
    if (c.host) {  // a 2 px frame, red in the Color look; black, or white over a note, in monochrome
        Rect g{r.x, r.y + 3, r.w, r.h - 6};
        if (c.hstart) g = {g.x + 2, g.y, g.w - 2, g.h};
        if (c.hend) g = {g.x, g.y, g.w - 2, g.h};
        const Color ink = gemui::falconLook() ? colors::kRecord : c.on || c.held ? colors::kWhite : colors::kBlack;
        p.fill({g.x, g.y, g.w, 2}, ink);
        p.fill({g.x, g.bottom() - 2, g.w, 2}, ink);
        if (c.hstart) p.fill({g.x, g.y, 2, g.h}, ink);
        if (c.hend) p.fill({g.right() - 2, g.y, 2, g.h}, ink);
    }
}

// Control cell: VOL draws a bar, the others their short text over the cell's background (play: the playhead's column).
void SeqGrid::paintLaneCell(Painter& p, const Rect& r, SeqLane lane, int col, bool play) const {
    const LaneCell& c = lanes_[size_t(lane)][size_t(col)];
    if (lane == SeqLane::Vol) {
        // .volbar: the grid's background (green while playing), 11 px bar from the bottom, 8 px value at the top, or in
        // white inside the bar when it goes above 70 %. A step that slides (Gxx) draws a ramp from its volume to
        // that of the next step, its value inside when the whole ramp goes above 70 %.
        // Monochrome (Indus, 04/12/2026 10:02): the playhead's VOL cell stays white, its grey bars could not
        // be seen on the black of the playhead, and its value is black.
        const int v = vol_[size_t(col)], to = volTo_[size_t(col)];
        const bool colour = gemui::falconLook();
        // Its background is the grid's (Indus, 05/12/2026 04:17): white, the resolution's beats in grey, the
        // steps past the pattern in the dead grey; green under the playhead in Color only.
        // Monochrome (Indus, 05/12/2026 22:55): the playhead's grey as on the rest of its column, the bar black
        // over it (a held step's light grey), the value in white (and the earlier white cell and edges dropped).
        const bool monoPlay = play && !colour;
        p.fill(r, play && colour ? playInk()
                  : monoPlay     ? kMonoOncPlay
                                 : cellBackground((c.qtr ? kQtrBit : 0u) | (c.dead ? kDead : 0u)).c);
        // The empty grid before and after the pattern (Centered, a pattern looped): no level (Indus, 04/12/2026 10:06).
        if (c.dead || c.blocked) return;  // and a step without a note
        const bool held = volHeld_[size_t(col)];  // nothing set on this held step: the note's level, greyed
        const Color bar = play && colour ? kVolPlayBar : monoPlay ? (held ? kMonoSel : colors::kBlack)
                          : held ? colors::kGrey : colors::kBlack;
        auto barH = [&](double x) { return int(std::ceil(r.h * x / 15.0 - 0.5)); };  // to the nearest pixel, halves down
        const int bw = std::min(11, r.w - 2), bx = r.w >= 16 ? r.x + 3 : r.x + (r.w - bw) / 2;  // zoomed
        if (to < 0) {
            const int bh = barH(v);
            p.fill({bx, r.bottom() - bh, bw, bh}, bar);
        } else {
            for (int k = 0; k < bw; ++k) {
                const int bh = barH(v + (to - v) * (k + 0.5) / bw);
                p.fill({bx + k, r.bottom() - bh, 1, bh}, bar);
            }
        }
        if (r.w < 12) return;
        const bool low = std::min(v, to < 0 ? v : to) * 100 > 70 * 15;
        const std::string t = std::to_string(v);
        const int base = low ? baselineIn(r.bottom() - 1 - 8, 8, 8) : baselineIn(r.y + 1, 8, 8);
        // Inside a grey bar (held step) the value is in black, white on grey being hard to read.
        const Color ink = monoPlay ? (held && low ? colors::kBlack : colors::kWhite)
                          : held && !play ? (low ? colors::kBlack : colors::kGrey)
                          : low ? colors::kWhite : colors::kBlack;
        smallText(p, t, r.x, r.w, base, ink);
        return;
    }
    if (c.nope) {
        // A value that cannot act there (twelfth DAW test, item 145): grey, crossed by a 9-pixel X; the value
        // is in the help of the cell.
        p.fill(r, play ? kOffscPlay : colors::kGrey);
        const int n = std::min(9, r.w);
        const int x0 = r.x + (r.w - n) / 2, y0 = r.y + (r.h - n) / 2;
        const Color ink = play ? colors::kWhite : colors::kBlack;
        for (int i = 0; i < n; ++i) {
            p.pixel(x0 + i, y0 + i, ink);
            p.pixel(x0 + n - 1 - i, y0 + i, ink);
        }
        return;
    }
    unsigned f = 0;
    if (c.qtr) f |= kQtrBit;
    if (play) f |= kPlay;
    if (c.on) f |= kOnc;
    if (c.dead) f |= kDead;
    if (c.sel) f |= kSel;
    p.fill(r, cellBackground(f).c);
    const Rect pad{r.x + (c.on ? 1 : 0), r.y + (c.on ? 1 : 0), r.w - (c.on ? 1 : 0), r.h - (c.on ? 2 : 0)};
    insetShadow(p, pad, c.on && c.sel, false);
    if (c.on) {
        p.fill({r.x, r.y, r.w, 1}, colors::kWhite);
        p.fill({r.x, r.bottom() - 1, r.w, 1}, colors::kWhite);
        p.fill({r.x, r.y, 1, r.h}, colors::kWhite);
    }
    // .vcell: 9 px on a centred 9 px line; .dim in grey (wins over the white of playback).
    const Color ink = c.dim ? colors::kGreyDisabled : play ? colors::kWhite : colors::kBlack;
    if (r.w >= 12) smallText(p, c.text, r.x, r.w, baselineIn(r.y + (r.h - 9) / 2.0, 9, 9) - 1, ink);
    if (c.dot) p.fill({r.right() - 3, r.y + 1, 2, 2}, ink);  // effects of its own
}

// ------------------------------------------------------------------------------------------- pointer, help

gemui::Pointer SeqGrid::pointerAt(gemui::Point pt) const noexcept {
    // Grid cursor (setSeqTool): applies to the gaps, the labels and the inert cells. Over a cell, the pointer tells
    // what a press would do there (see pressNote): move, draw, cut (Alt), resize (.rz) or nothing (.nope).
    const int tool = w_.ses().tool;
    const Pointer grid = tool == 2 ? Pointer::Crosshair
                         : tool == 3 || tool == 4 ? Pointer::ResizeH
                         : tool == 5 ? Pointer::Cell
                         : tool == 0 ? Pointer::Move
                                     : Pointer::Arrow;
    // Draw tool, a note held under the button: it can be dragged, so the hand until the release (24/10/2026).
    if (moving_ && tool == 1) return Pointer::Hand;
    // P3: a bracket of the clip's loop can be dragged.
    if (loopDrag_) return Pointer::ResizeH;
    if (w_.sessionMode() && inHeader(pt)) {
        const int zone = std::max(6, (cellW_ + kGap) / zoom() / 2);
        for (const bool end : {false, true})
            if (const int x = loopEdgeX(end); x >= 0 && std::abs(pt.x - x) <= zone) return Pointer::ResizeH;
    }
    const Hit h = hitAt(pt);
    if (drawing_ && h.cell()) return Pointer::Pencil;  // #seqgrid.drawing .cell
    switch (h.kind) {
    case Hit::Kind::LaneLabel: return Pointer::ContextMenu;
    case Hit::Kind::NoteLabel: return Pointer::Hand;  // the keyboard column: a click plays its pitch
    case Hit::Kind::Fold:
    case Hit::Kind::Summary: return Pointer::Hand;
    case Hit::Kind::Lane: {
        const LaneCell& c = lanes_[size_t(h.lane)][size_t(h.col)];
        if (c.on && tool == 0) return Pointer::Move;
        if (c.on && alt_ && !drum_) return Pointer::Scissors;
        return Pointer::Hand;
    }
    case Hit::Kind::Note: {
        const NoteCell& c = cells_[size_t(h.col)][size_t(h.row)];
        if (edgeAt(h, pt)) return Pointer::ResizeH;  // the edge of a note can be pulled (item 141)
        if (tool == 1) return Pointer::Pencil;  // #seqgrid.tool-draw .cell[data-off]
        // Select, Erase, Split and Join: the tool's own pointer over every cell, as over the gaps; it wins over Alt as
        // the tool wins in pressNote (Indus, 12/11/2026 04:30, the hand showed, as if the press drew). Split
        // and Join have nothing to cut or weld on a percussion track.
        if (tool >= 2) return drum_ && (tool == 3 || tool == 4) ? Pointer::NotAllowed : grid;
        if (tool == 0) {
            if (c.rz || c.on || c.held) return Pointer::Move;
            return c.nope ? Pointer::NotAllowed : Pointer::Hand;
        }
        if (alt_ && !drum_ && (c.on || c.held)) return c.rz ? grid : Pointer::Scissors;
        if (c.rz) return Pointer::ResizeH;
        return c.nope ? Pointer::NotAllowed : Pointer::Hand;
    }
    default: return grid;
    }
}

// Tooltip of the zone under pt: step number, keyboard column, row names, cells.
std::string SeqGrid::tipAt(gemui::Point pt) const {
    const Hit h = hitAt(pt);
    switch (h.kind) {
    case Hit::Kind::Step:
        // P3: the clip's loop in Session.
        if (w_.sessionMode())
            return "Step " + std::to_string(w_.ses().viewStart + h.col + 1) +
                   "\nSession: drag a red bracket to set where the clip's loop starts and ends\nRight click: the "
                   "pattern's length again, from its first step";
        return "Step " + std::to_string(w_.ses().viewStart + h.col + 1);
    case Hit::Kind::NoteLabel:
        if (drum_) return {};
        return "Click: listen to this pitch\nDouble click: select every note of this pitch\nRight click: Audition, Fold, "
               "Chord names";
    case Hit::Kind::Note: {
        const NoteCell& nc = cells_[size_t(h.col)][size_t(h.row)];
        if (!drum_ && nc.ghost && !nc.on && ghosts_[size_t(h.col)][size_t(h.row)].track >= 0)
            return "A note of another track\nAlt+click: open that track";
        return {};
    }
    case Hit::Kind::Fold:
        return fold_ ? "Show the control rows" : "Hide the control rows above VOL: more note rows";
    case Hit::Kind::Summary: {
        const std::string& sum = foldSum_[size_t(h.col)];
        return (sum.empty() ? std::string("CTL: no hidden control set on this step")
                            : "CTL: hidden controls set on this step: " + sum) +
               "\nClick: show the control rows";
    }
    case Hit::Kind::LaneLabel:
        if (h.lane == SeqLane::Bpm) return "BPM: one row for every track of the pattern";
        return std::string(h.lane == SeqLane::Tie ? "HLD: do not retrigger the drum while it still rings\n" : "") +
               "Right click: copy / paste this row across tracks";
    case Hit::Kind::Lane: {
        if (h.lane == SeqLane::Vol && lanes_[size_t(SeqLane::Vol)][size_t(h.col)].blocked)
            return lanes_[size_t(SeqLane::Vol)][size_t(h.col)].why;
        if (h.lane == SeqLane::Vol) {
            const int to = volTo_[size_t(h.col)];
            return "Volume " + std::to_string(vol_[size_t(h.col)]) +
                   (to >= 0 ? ", slides to " + std::to_string(to) : std::string()) +
                   (volHeld_[size_t(h.col)] ? "\nHeld step: the level of its note, until a volume is set here" : "") +
                   "\nRight click: a slider and the Slide to the next step";
        }
        const LaneCell& c = lanes_[size_t(h.lane)][size_t(h.col)];
        if (c.blocked)  // why nothing can act there (item 165)
            return std::string(kLaneHelp[size_t(h.lane)]) + "\n" + c.why;
        if (c.nope)  // what is written, and why it cannot act (item 145)
            return std::string(kLaneHelp[size_t(h.lane)]) + "\n" + c.text + ": " + c.why;
        return kLaneHelp[size_t(h.lane)];
    }
    default: return {};
    }
}

// Wheel: Ctrl steps through the zoom and the cell size; otherwise a melodic track's view moves by one semitone.
bool SeqGrid::mouseWheel(const gemui::WheelEvent& e) {
    if (e.mods.ctrl) {
        // Ctrl+wheel (Indus, 15/11/2026 17:04): one ladder through the zoom and the cell size:
        // 256, 128, 64 steps in normal cells, then large, then huge cells; up wider. The step under the
        // pointer stays under it.
        if (e.dy == 0) return true;
        const int z = zoom(), c = w_.cellSize();
        const int level = z == 4 ? 0 : z == 2 ? 1 : 2 + c;
        const int next = std::clamp(level + (e.dy > 0 ? 1 : -1), 0, 4);
        if (next == level) return true;
        const Hit before = hitAt(e.pos);
        const int at = before.col >= 0 ? w_.absCol(before.col) : -1;
        w_.setZoom(next == 0 ? 4 : next == 1 ? 2 : 1);
        w_.setCellSize(next <= 2 ? 0 : next - 2);
        if (at >= 0)
            if (const Hit after = hitAt(e.pos); after.col >= 0)
                w_.setViewStart(w_.ses().viewStart + at - w_.absCol(after.col));
        return true;
    }
    // Wheel: one semitone per notch (drums: fixed rows).
    if (drum_ || e.dy == 0) return false;
    w_.setViewBase(w_.ses().viewAbsBase + (e.dy > 0 ? -1 : 1));
    return true;
}

// ------------------------------------------------------------------------------------------- gestures

// The edge of a note grabbed for resizing: Draw tool only, melodic track, Alt not held.
std::optional<SeqGrid::Edge> SeqGrid::edgeAt(const Hit& h, gemui::Point p) const {
    const int tool = w_.ses().tool;
    // The Draw tool alone (bug of 24/10/2026): with the Move tool, the edge moves the note as its middle does.
    if (h.kind != Hit::Kind::Note || drum_ || alt_ || tool != 1) return std::nullopt;
    const int c = w_.absCol(h.col);
    ymseq::Lane copy = w_.lane();
    const ymseq::LaneEditor ed(copy, w_.context());
    const auto k = noteCovering(ed, copy, c, rowOff(h.row));
    if (!k) return std::nullopt;
    const int len = k->v >= 2 ? ed.voiceDur(k->s, k->v) : ed.noteLenAt(k->s);
    const int voice = k->v >= 2 ? k->v : 0;
    // The outer 40 % of the end steps, as in the prototype, which kept them for the Draw tool alone behind a pencil
    // pointer: the edge could not be found (twelfth DAW test, item 141). The middle of a step still moves the note.
    const int x = 5 * (p.x - h.r.x);
    if (x > 3 * h.r.w && c == k->s + len - 1) return Edge{k->s, len, voice, false};
    if (x < 2 * h.r.w && c == k->s && len > 1) return Edge{k->s, len, voice, true};
    return std::nullopt;
}

// Move or Draw tool: the note under (c, off) belongs to the box or to the picked notes.
bool SeqGrid::selectedAt(int c, int off) const {
    const int tool = w_.ses().tool;
    if (drum_ || (tool != 0 && tool != 1) || (!rect_ && noteSel_.empty())) return false;
    ymseq::Lane copy = w_.lane();
    const ymseq::LaneEditor ed(copy, w_.context());
    const auto k = noteCovering(ed, copy, c, off);
    if (!k) return false;
    if (!rect_) return std::find(noteSel_.begin(), noteSel_.end(), *k) != noteSel_.end();
    const std::vector<ymseq::RectNote> in = ed.rectNotes(rectBounds());
    return std::any_of(in.begin(), in.end(), [&](const ymseq::RectNote& n) { return n.s == k->s && n.v == k->v; });
}

// VOL level (0-15) at height y of a VOL cell: 15 at the top, 0 at the bottom, rounded to the nearest level.
int SeqGrid::volAt(const Rect& r, int y) const noexcept {
    return std::clamp(int(std::lround((1 - double(y - r.y) / std::max(1, r.h)) * 15)), 0, 15);
}

void SeqGrid::mouseDown(const gemui::MouseEvent& e) {
    // P3: in Session, a press on the step numbers near a bracket of the clip's loop drags it; the right
    // button gives the track the pattern's length and no phase again.
    loopDrag_ = 0;
    if (w_.sessionMode() && inHeader(e.pos)) {
        if (e.button == gemui::MouseButton::Right) {
            w_.resetClipLoop();  // one undo step for both, when something changes (R-1.1)
            return;
        }
        const int zone = std::max(6, (cellW_ + kGap) / zoom() / 2);
        const int xs = loopEdgeX(false), xe = loopEdgeX(true);
        const int ds = xs < 0 ? 1 << 20 : std::abs(e.pos.x - xs), de = xe < 0 ? 1 << 20 : std::abs(e.pos.x - xe);
        if (e.button == gemui::MouseButton::Left && std::min(ds, de) <= zone) {
            loopDrag_ = de <= ds ? 2 : 1;
            w_.loopUndo_ = false;
            return;
        }
    }
    // A right press on a control row's name opens its menu at once; otherwise only a cell starts a gesture, and the
    // cell pressed becomes the last one entered.
    const Hit h = hitAt(e.pos);
    if (h.kind == Hit::Kind::Fold || h.kind == Hit::Kind::Summary) {  // fold or unfold the control rows
        if (e.button == gemui::MouseButton::Left) w_.setFoldRows(!fold_);
        return;
    }
    if (h.kind == Hit::Kind::LaneLabel && e.button == gemui::MouseButton::Right) {
        if (h.lane != SeqLane::Bpm) laneLabelMenu(h);  // BPM: one row for every track already
        return;
    }
    // The keyboard column: a click plays the row's pitch; the right button, the column's menu.
    if (h.kind == Hit::Kind::NoteLabel) {
        if (e.button == gemui::MouseButton::Right) w_.keyboardMenu(h.r);
        else if (e.button == gemui::MouseButton::Left && rowShown_[size_t(h.row)]) w_.listenRow(rowOff(h.row));
        return;
    }
    // Alt+click on a note of another track: that track opens.
    if (e.mods.alt && e.button == gemui::MouseButton::Left && h.kind == Hit::Kind::Note && !drum_) {
        const NoteCell& nc = cells_[size_t(h.col)][size_t(h.row)];
        const Ghost& g = ghosts_[size_t(h.col)][size_t(h.row)];
        if (nc.ghost && g.track >= 0) {
            w_.m_.focusTrack(g.track);
            return;
        }
    }
    if (!h.cell()) return;
    pressed_ = true;
    pressAt_ = w_.stepTarget();
    button_ = e.button;
    last_ = h;
    // Alt + drag on a value row (Indus, 12/11/2026 19:54): the ramp is written on release.
    if (e.mods.alt && e.button == gemui::MouseButton::Left && h.kind == Hit::Kind::Lane &&
        (h.lane == SeqLane::Vol || h.lane == SeqLane::Pnr || h.lane == SeqLane::Gat || h.lane == SeqLane::Ton ||
         h.lane == SeqLane::Oct || h.lane == SeqLane::Rtg)) {
        ramp_ = Ramp{h.lane, w_.absCol(h.col), h.lane == SeqLane::Vol ? volAt(h.r, e.pos.y) : 15};
        return;
    }
    ramp_.reset();
    press(h, e);
}

// pointerover: the gesture is served only when the pointer enters another cell (VOL drags excepted).
void SeqGrid::mouseDrag(const gemui::MouseEvent& e) {
    if (loopDrag_) {  // P3: the bracket to the step boundary nearest to the pointer
        const int n = boundaryAt(e.pos.x);
        if (loopDrag_ == 2) w_.setClipEnd(std::max(1, n));
        else w_.setClipStart(n);
        return;
    }
    if (!pressed_) return;
    // The pattern or the track changed under the press: the gesture ends there, as if cut short, and goes on in
    // neither of them.
    if (!w_.stillOn(pressAt_)) {
        mouseCancel();
        return;
    }
    const Hit h = hitAt(e.pos);
    if (ramp_) return;  // the ramp is written on release
    // pointerover: only on entering another cell. Deviation: a drag on VOL follows the pointer inside the
    // cell too, the level being read from the height.
    const bool volDrag = paint_ && paint_->vol && h.kind == Hit::Kind::Lane && h.lane == SeqLane::Vol;
    if (h == last_ && !volDrag) return;
    last_ = h;
    over(h, e.pos);
}

// Ends the gesture (or writes the Alt ramp), then the right button's context menu.
void SeqGrid::mouseUp(const gemui::MouseEvent& e) {
    if (loopDrag_) {  // P3: the drag's undo step closed
        loopDrag_ = 0;
        w_.loopUndo_ = false;
        return;
    }
    if (!pressed_) return;
    if (!w_.stillOn(pressAt_)) {  // a click on a note would act on the note at that step of the other pattern
        mouseCancel();
        return;
    }
    pressed_ = false;
    if (ramp_) {
        endRamp(hitAt(e.pos), e.pos);
        ramp_.reset();
        return;
    }
    release();
    // Context menu on release of the right button (Windows order: pointerup then contextmenu).
    if (button_ == gemui::MouseButton::Right) contextMenu(hitAt(e.pos));
}

// The press ends without a release (an alert opened, the window closed): the gesture stops where it is. What a drag
// already wrote stays; a press that has not moved does nothing (release() would act on the note as a click), and no
// state of it is left for the next press to finish.
void SeqGrid::mouseCancel() {
    if (loopDrag_) {
        loopDrag_ = 0;
        w_.loopUndo_ = false;
    }
    if (!pressed_) return;
    pressed_ = false;
    if (!copyOrig_.empty()) {  // a Ctrl + drag cut short still copies what it moved
        const bool moved = (group_ && group_->moved && (group_->ds || group_->dr)) || (moving_ && moving_->moved);
        std::vector<ymseq::RectNote> orig = std::move(copyOrig_);
        copyOrig_.clear();
        // Written back into the pattern and track of the press, not the current ones: Follow, the Song or a focus
        // change may have switched them (review 22/11/2026, R12). The drag's own undo step covers that pattern.
        if (moved && w_.stillOn(pressAt_)) {
            w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.replaceNotes({}, orig); });
        } else if (moved && pressAt_.track >= 0 && pressAt_.track < ymseq::kTracks && pressAt_.pattern >= 0 &&
                   pressAt_.pattern < ymseq::kPatterns) {
            const SeqStepTarget at = pressAt_;
            ymseq::EditContext c = w_.contextOf(at.track);
            w_.edit([&](plugin::NonParamState& s) {
                ymseq::Project& pr = s.seq;
                const int keep = pr.current;
                pr.current = at.pattern;  // the track's length in that pattern
                c.length = pr.trackLength(at.track, c.resolution);
                pr.current = keep;
                ymseq::Pattern& p = pr.patterns[size_t(at.pattern)];
                ymseq::Lane& l = p.edit(at.track);
                ymseq::LaneEditor ed(l, c);
                ed.replaceNotes({}, orig);
                p.compact();
            });
        }
    }
    ramp_.reset();
    drawing_ = false;
    selDrag_ = 0;
    if (rightSel_ && !rightSel_->moved) rect_.reset();  // the one-cell box of the press, as release() drops it
    rightSel_.reset();
    group_.reset();
    sizing_.reset();
    moving_.reset();
    paint_.reset();
    refresh();
}

void SeqGrid::mouseDoubleClick(const gemui::MouseEvent& e) {
    const Hit h = hitAt(e.pos);
    if (h.kind == Hit::Kind::NoteLabel && !drum_ && rowShown_[size_t(h.row)]) selectPitch(rowOff(h.row));
}

// Visual row showing relative row off.
int SeqGrid::rowOf(int off) const noexcept {
    for (int r = 0; r < noteRows_; ++r)
        if (offs_[size_t(r)] == off) return r;
    return -1;
}

// Picks every note (root or chord voice) of the track at relative row off, within its length.
void SeqGrid::selectPitch(int off) {
    ymseq::Lane copy = w_.lane();
    const ymseq::LaneEditor ed(copy, w_.context());
    std::vector<ymseq::SelKey> keys;
    const int n = std::max(1, w_.length());
    for (const ymseq::RectNote& x : ed.allNotes())
        if (x.row == off && x.s < n) keys.push_back({x.s, x.v >= 2 ? ed.voiceAt(x.s, x.row) : 1});
    rect_.reset();
    selA_ = selB_ = -1;
    selRow_.reset();
    noteSel_ = std::move(keys);
    refresh();
}

void SeqGrid::resetFlag(SeqLane lane, int c) {
    // Reset of a control row (VOL: 15; CMD: all its commands).
    // BPM: the row of the pattern; ENV: the shape and the restart (twelfth DAW test, items 146, 150).
    if (lane == SeqLane::Bpm) {
        w_.setBpm(c, 0);
        return;
    }
    const ymseq::Row row = laneRow(lane);
    w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
        if (lane == SeqLane::Cmd)
            l.clearBoxCmds(c);
        else {
            l.set(row, c, lane == SeqLane::Vol ? 15 : 0);
            l.set(ymseq::rowPartner(row), c, ymseq::Lane::emptyValue(ymseq::rowPartner(row)));
        }
        return true;
    });
}

// pointerdown on a cell: the right button first, then Shift (selections), then a plain press (pressLane, pressNote).
void SeqGrid::press(const Hit& h, const gemui::MouseEvent& e) {
    w_.armUndo();  // one undo step per gesture, taken at its first change
    const int c = w_.absCol(h.col);
    const bool right = e.button == gemui::MouseButton::Right;
    if (right && h.kind == Hit::Kind::Lane && h.lane == SeqLane::Vol && selA_ < 0) {  // VOL: slider
        if (lanes_[size_t(SeqLane::Vol)][size_t(h.col)].blocked) return;  // no note there
        w_.openVol(h.r, c);
        return;
    }
    // right click on GEN, SRC or ENV: its settings window
    if (right && h.kind == Hit::Kind::Lane && selA_ < 0 && w_.openStepSound(h.lane, c)) return;
    if (right && selA_ >= 0 && c >= blockLo() && c <= blockHi()) return;  // block menu on release
    if (right && rect_ && h.kind == Hit::Kind::Note) {
        // Deviation: the box menu on release, the box kept (the right button drew a new one-cell box over
        // it, which the release dropped: the box menu never came).
        const ymseq::RectBounds rb = rectBounds();
        const int off = rowOff(h.row);
        if (c >= rb.a && c <= rb.b && off >= rb.r1 && off <= rb.r2) return;
    }
    // Any other right press: the menu, if any, comes on release (contextMenu).
    if (right) {
        if (h.kind == Hit::Kind::Lane) {  // eraser (slide possible)
            resetFlag(h.lane, c);
            paint_ = Paint::erasing();
            erasedByRight_ = true;  // no menu after a reset
            refresh();
            return;
        }
        if (!drum_) {  // mark out an area, without erasing anything
            const int off = rowOff(h.row);
            rect_ = RectSel{c, c, off, off};
            selA_ = selB_ = -1;
            selRow_.reset();
            selDrag_ = 2;
            rightSel_ = RightSel{c, off};
            refresh();
        }
        return;
    }
    // Shift: on a note, add it to (or take it from) the notes picked one by one; on an empty note cell, start a box;
    // on a control row or a percussion track, start a block of steps.
    if (e.mods.shift) {
        if (h.kind == Hit::Kind::Lane && h.lane == SeqLane::Bpm) return;  // not a row of the track: no block
        if (h.kind == Hit::Kind::Note && !drum_) {
            const int off = rowOff(h.row);
            ymseq::Lane copy = w_.lane();
            const ymseq::LaneEditor ed(copy, w_.context());
            int sS = -1, vS = 0;  // start step and voice (1 = root) of the note under the pointer
            if (const auto hv = ed.voiceStartCovering(c, off)) {  // chord voice
                sS = hv->start;
                vS = hv->voice;
            } else {
                const int s0 = copy.pat[size_t(c)] >= 0 ? c : ed.noteStart(c);
                if (s0 >= 0 && ed.relNote(s0) == off) {
                    sS = s0;
                    vS = 1;
                }
            }
            if (sS >= 0) {  // on a note: multiple selection
                rect_.reset();
                const ymseq::SelKey k{sS, vS};
                const auto it = std::find(noteSel_.begin(), noteSel_.end(), k);
                if (it != noteSel_.end()) noteSel_.erase(it);
                else noteSel_.push_back(k);
                refresh();
                return;
            }
            // The prototype added viewStart a second time (ABS(c)): fixed.
            rect_ = RectSel{c, c, off, off};
            selA_ = selB_ = -1;
            selRow_.reset();
            selDrag_ = 2;
            refresh();
            return;
        }
        selA_ = selB_ = c;  // control rows (and drums): block of steps
        selDrag_ = 1;
        selRow_ = h.kind == Hit::Kind::Lane ? std::optional(h.lane) : std::nullopt;
        refresh();
        return;
    }
    // A drag from a note of the selection moves the whole selection (twelfth DAW test, item 147: the note pressed went
    // alone); a click without a drag still ends the selection, on release.
    const bool grab = h.kind == Hit::Kind::Note && !e.mods.alt && !edgeAt(h, e.pos) && selectedAt(c, rowOff(h.row));
    if (!grab) {
        rect_.reset();  // click without Shift: end of selection
        noteSel_.clear();
    }
    copyOrig_.clear();
    if (h.kind == Hit::Kind::Lane) pressLane(h, c, e);
    else pressNote(h, c, e);
    // Ctrl + drag copies the notes dragged: the selection, or the note pressed.
    if (e.mods.ctrl && e.button == gemui::MouseButton::Left && h.kind == Hit::Kind::Note && (grab || moving_)) {
        ymseq::Lane copy = w_.lane();
        const ymseq::LaneEditor ed(copy, w_.context());
        if (grab) copyOrig_ = rect_ ? ed.rectNotes(rectBounds()) : ed.selNotes(noteSel_);
        else copyOrig_ = ed.selNotes({{moving_->from, moving_->voice ? moving_->voice : 1}});
    }
    if (!grab) return;
    if (moving_) group_ = GroupMove{c, rowOff(h.row)};
    else {
        rect_.reset();
        noteSel_.clear();
        refresh();
    }
}

// Plain press on a control cell: VOL and the toggle rows change at once and keep painting while dragged; the value
// rows open their menu or box, whose choice later takes the undo step that press() armed.
void SeqGrid::pressLane(const Hit& h, int c, const gemui::MouseEvent& e) {
    EditorSession& s = w_.ses();
    s.curStep = c;
    const SeqLane lane = h.lane;
    if (lanes_[size_t(lane)][size_t(h.col)].blocked) return;  // nothing written there could act (item 165)
    if (lane == SeqLane::Vol) {  // left click: drawing by dragging
        const int v = volAt(h.r, e.pos.y);
        w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            ymengine::seqSetVol(l, c, v);  // (a held step's level set from here on)
            return true;
        });
        paint_ = Paint::volume();
        refresh();
        return;
    }
    if (isFlag(lane)) {  // toggle, drawing by dragging
        const ymseq::Row row = laneRow(lane);
        const int val = w_.lane().get(row, c) ? 0 : 1;
        w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.set(row, c, val);
            return true;
        });
        paint_ = Paint::flagged(lane, val);
        refresh();
        return;
    }
    refresh();
    laneMenu(h, c);
}

// For the Tracker's row columns: the same menu as a click on the grid's control cell (one undo step if a value is
// picked).
void SeqWindow::openRowMenu(SeqLane lane, const gemui::Rect& cell, int s, std::function<void()> noteOff) {
    SeqGrid::Hit h;
    h.kind = SeqGrid::Hit::Kind::Lane;
    h.lane = lane;
    h.r = cell;
    armUndo();  // the pick takes the undo step, a menu closed without one none
    rowNoteOff_ = std::move(noteOff);
    grid_.laneMenu(h, s);
    rowNoteOff_ = nullptr;
}

void SeqWindow::allRowsMenu(const gemui::Rect& cell, int s, std::function<void(SeqLane)> picked) {
    // Indus, 13/11/2026 21:22: « un clic droit sur une colonne FX devrait ouvrir une fenêtre donnant accès à
    // l'intégralité des commandes du séquenceur ». The rows the Piano Roll can show on this track, whatever is
    // shown or folded there: INS and VOL have columns of their own, the CUT flag and SLT are never shown.
    const bool dr = drum(), cd = chipdrum();
    const ymseq::Lane& ln = lane();
    std::vector<MenuItem> items;
    for (const SeqLane l : kSeqLaneOrder) {
        if (l == SeqLane::Ins || l == SeqLane::Vol || l == SeqLane::Cut || l == SeqLane::Slt) continue;
        // BPM and TIK: for every track, in the Tracker's left columns (Indus, 13/11/2026 21:48).
        if (l == SeqLane::Bpm || l == SeqLane::Tik) continue;
        if (dr && (l == SeqLane::Mix || l == SeqLane::Fx || l == SeqLane::Slide || l == SeqLane::Slc ||
                   l == SeqLane::Gat))
            continue;
        if (!dr && (l == SeqLane::Oct || l == SeqLane::Ton)) continue;
        if (!cd && l == SeqLane::Tie) continue;
        MenuItem m;
        // CMD: the Commands box. The parts are translated one by one; the values, in brackets, are not.
        // "<short name> - <command letters> - <name> [values]" (Indus, 15/11/2026 23:40): the letters typed
        // in an effect column for that row (several for a row of two commands, "Cmd" for the Commands box), "--" for
        // a row the Tracker shows as a column of its own.
        std::string letters;
        const ymseq::Row row = laneRow(l);
        if (l == SeqLane::Cmd) {
            letters = "Cmd";
        } else {
            for (int k = 1; k < ymengine::kSeqCmds; ++k) {
                const auto kind = ymengine::SeqCmd(k);
                const ymseq::Row cr = ymseq::cmdRow(kind);
                if (!ymseq::trackerCmdKind(kind) || ymseq::isCmdBoxRow(cr)) continue;
                if (cr != row && cr != ymseq::rowPartner(row)) continue;
                if (!letters.empty()) letters += "/";
                letters += ymengine::kSeqCmdLetters[size_t(k)];
            }
        }
        if (letters.empty()) letters = "--";
        m.label = std::string(kLaneNames[size_t(l)]) + " - " + letters + " - " + kLaneLongNames[size_t(l)] + " [" +
                  kLaneValues[size_t(l)] + "]";
        m.tip = kLaneHelp[size_t(l)];
        m.marked = laneHoldsAt(ln, l, s);
        m.pick = [this, l, cell, s, picked] {
            if (isFlag(l)) {
                armUndo();
                const ymseq::Row row = laneRow(l);
                const int val = lane().get(row, s) ? 0 : 1;
                editLane([&](ymseq::LaneEditor&, ymseq::Lane& x) {
                    x.set(row, s, val);
                    return true;
                });
            } else {
                openRowMenu(l, cell, s);
            }
            if (picked) picked(l);
        };
        items.push_back(std::move(m));
    }
    popupAt(cell, std::move(items), -1, true);
}

void SeqGrid::laneMenu(const Hit& h, int c) {
    // Menus of the value rows (mix, fx, slt, oct, ton, slc, rtg, cnd) and dialogue boxes (gat, pnr).
    const SeqLane lane = h.lane;
    if (lane == SeqLane::Gat) {
        w_.openGate(h.r, c);
        return;
    }
    if (lane == SeqLane::Pnr) {
        w_.openPan(h.r, c);
        return;
    }
    if (lane == SeqLane::Ins) {
        insMenu(h, c);
        return;
    }
    if (lane == SeqLane::Cmd) {
        w_.askCmd(c);
        return;
    }
    if (lane == SeqLane::Bpm) {
        w_.openBpm(h.r, c);
        return;
    }
    if (lane == SeqLane::Dly || lane == SeqLane::NoteCut || lane == SeqLane::Smp || lane == SeqLane::Tun ||
        lane == SeqLane::Tik || lane == SeqLane::Insert || lane == SeqLane::Send) {
        w_.openCmdValue(h.r, c, ymseq::cmdKind(laneRow(lane)));
        return;
    }
    if (lane == SeqLane::Env) {
        envMenu(h, c);
        return;
    }
    // MOD: with pitch tables in the bank, or one written on the step, the tables too.
    if (lane == SeqLane::Mod &&
        (!w_.proj().pitchBank.empty() || ymengine::seqCmdParam(w_.lane().cmdAt(ymengine::SeqCmd::Mod, c)) > 1)) {
        modMenu(h, c);
        return;
    }
    const ymseq::Row row = laneRow(lane);
    const ymseq::Lane& l = w_.lane();
    std::vector<std::string> labels;
    int base = 0;  // value of the first entry
    std::vector<int> seps;
    std::vector<int> values;  // values of the entries when they do not follow from base
    std::vector<const gemui::Bitmap*> pics;  // icons of the entries
    switch (lane) {
    case SeqLane::Vib:  // V01 starts the vibrato of the track, V00 stops it
    case SeqLane::Lfo:  // likewise the LFO (Lxx), the modulation table (Mxx) and the arpeggiator (Jxx): items 142-144
    case SeqLane::Mod:
    case SeqLane::Afl: {
        const ymengine::SeqCmd k = ymseq::cmdKind(row);
        labels = {"No change", "On", "Off"};
        values = {0, ymengine::seqCmd(k, 1), ymengine::seqCmd(k, 0)};
        if (lane == SeqLane::Vib) {
            // The chip vibrato of the step's sound (Indus, 03/12/2026): On starts the note on the first
            // step of its cycle, Step n on that one (Vxx, xx = n); a step chosen before stays listed.
            const int steps = std::max(w_.chipVibSteps(c), int(ymengine::seqCmdParam(l.cmdAt(k, c))));
            if (steps > 1) seps = {3};
            for (int s = 2; s <= steps; ++s) {
                labels.push_back("Step " + std::to_string(s));
                values.push_back(ymengine::seqCmd(k, uint8_t(s)));
            }
        }
        break;
    }
    case SeqLane::Mix:  // the Env entries put the volume on the envelope (sixth DAW test, item 79)
        // Off, last: neither square nor noise, which only a SID Voice plays, greyed out on the other steps (Indus,
        // 03/11/2026 20:45).
        labels = {"Channel", "Tone", "Noise", "Tone+Noise", "Env", "Tone+Env", "Noise+Env", "Tone+Noise+Env", "Off"};
        seps = {ymengine::kSeqMixEnv, ymengine::kSeqMixOff};
        break;
    case SeqLane::Fx:  // FM Voice: value 5, after the Chipdrum of the imports
        labels = {"Channel", "Chip Voice", "SID Voice", "Sync Buzzer", "FM Voice"};
        values = {0, 1, 2, 3, ymengine::kSeqFxFm};
        break;
    case SeqLane::Slt:
        labels = {"Channel", "Slot 1", "Slot 2", "Slot 3", "Slot 4", "Slot 5", "Slot 6", "Slot 7", "Slot 8"};
        break;
    case SeqLane::Oct:
        if (drum_) {  // tuning of the instrument, by octaves
            labels = {"-3", "-2", "-1", "0", "+1", "+2", "+3"};
            base = -3;
        } else labels = {"Channel", "1", "2", "3", "4", "5", "6", "7"};
        break;
    case SeqLane::Ton:  // tuning by the semitone
        for (int k = -12; k <= 12; ++k) labels.push_back(k > 0 ? "+" + std::to_string(k) : std::to_string(k));
        base = -12;
        break;
    case SeqLane::Slc:
        for (const auto& n : ymseq::kSlideCurveNames) labels.emplace_back(n);
        seps.assign(ymseq::kSlideCurveSeps.begin(), ymseq::kSlideCurveSeps.end());
        break;
    case SeqLane::Rtg: labels = {"1", "2", "3", "4"}; break;  // hits within the step
    case SeqLane::Cnd: labels = {"Always", "1:2", "2:2", "1:4", "4:4", "25%", "50%", "75%"}; break;
    default: return;
    }
    std::vector<MenuItem> items;
    for (int k = 0; k < int(labels.size()); ++k) {
        if (std::find(seps.begin(), seps.end(), k) != seps.end()) items.push_back(MenuItem::separatorItem());
        MenuItem m;
        m.label = labels[size_t(k)];
        if (size_t(k) < pics.size()) m.icon = pics[size_t(k)];
        const int v = values.empty() ? base + k : values[size_t(k)];
        m.pick = [this, row, c, v, lane] {
            w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& ln) {
                ln.set(row, c, v);
                return true;
            });
            if (lane == SeqLane::Slc && v == 12) w_.m_.openCurve();  // Custom: open the editor
        };
        if (lane == SeqLane::Mix && v == ymengine::kSeqMixOff &&
            w_.stepSound(c).gen != int(ymengine::Generator::Sid)) {
            m.disabled = true;
            m.why = kSrcOffWhy;
        }
        items.push_back(std::move(m));
    }
    int checked = l.get(row, c) - base;
    if (!values.empty()) {
        const auto it = std::find(values.begin(), values.end(), l.get(row, c));
        checked = it == values.end() ? -1 : int(it - values.begin());
    }
    w_.popupAt(h.r, std::move(items), checked);
}

// MOD with a bank of pitch tables: No change, On (M01, the sound's own rows) and Off (M00), then the tables
// that hold steps, by 32 beyond 32 of them; a table written that the bank does not hold stays listed, by its number.
void SeqGrid::modMenu(const Hit& h, int c) {
    using ymengine::SeqCmd;
    const uint16_t cur = w_.lane().cmdAt(SeqCmd::Mod, c);
    const int table = cur ? int(ymengine::seqCmdParam(cur)) - 1 : -1;  // 1 and beyond: a table of the bank
    const auto entry = [this, c](std::string label, int v, bool marked) {
        MenuItem m;
        m.label = std::move(label);
        m.checkable = true;
        m.marked = marked;
        m.pick = [this, c, v] {
            w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& ln) {
                ln.set(ymseq::Row::CmdMod, c, v);
                return true;
            });
        };
        return m;
    };
    std::vector<MenuItem> items;
    items.push_back(entry("No change", 0, !cur));
    items.push_back(entry("On", ymengine::seqCmd(SeqCmd::Mod, 1), table == 0));
    items.back().tip = "The modulation table of the sound";
    items.push_back(entry("Off", ymengine::seqCmd(SeqCmd::Mod, 0), cur && table < 0));
    std::vector<MenuItem> tables;
    const int count = int(w_.proj().pitchBank.size());
    for (int k = 1; k <= std::max(count, table); ++k) {
        std::string label = w_.m_.pitchTableLabel(k);
        if (label.empty() && k != table) continue;
        MenuItem m = entry(label.empty() ? std::to_string(k) : label, ymengine::seqCmd(SeqCmd::Mod, uint8_t(k + 1)),
                           k == table);
        m.raw = true;  // a name the user gives
        m.tip = label.empty() ? "No such pitch table in the bank: the sound's own rows play"
                              : "The notes take this pitch table of the bank at their attack";
        tables.push_back(std::move(m));
    }
    if (!tables.empty()) items.push_back(MenuItem::separatorItem());
    constexpr size_t kPage = 32;
    if (tables.size() <= kPage) {
        for (MenuItem& m : tables) items.push_back(std::move(m));
    } else {
        const auto number = [](const MenuItem& m) { return m.label.substr(0, m.label.find(' ')); };
        for (size_t a = 0; a < tables.size(); a += kPage) {
            const size_t b = std::min(a + kPage, tables.size());
            MenuItem page;
            page.raw = true;
            page.checkable = true;
            page.label = number(tables[a]) + " - " + number(tables[b - 1]);
            for (size_t i = a; i < b; ++i) {
                page.marked = page.marked || tables[i].marked;
                page.sub.push_back(std::move(tables[i]));
            }
            items.push_back(std::move(page));
        }
    }
    w_.popupAt(h.r, std::move(items), -1);
}

void SeqGrid::envMenu(const Hit& h, int c) {
    // ENV (eleventh and twelfth DAW tests, items 138 and 146): the shapes of the Shape R13 menu,
    // No change keeping the shape of the track; Restart: the envelope restarts at once (R00) or at a tick of the line.
    using ymengine::SeqCmd;
    const ymseq::Lane& l = w_.lane();
    const int shape = l.cmdAt(SeqCmd::Shape, c) ? int(ymengine::seqCmdParam(l.cmdAt(SeqCmd::Shape, c))) : -1;
    const uint16_t rst = l.cmdAt(SeqCmd::Retrig, c);
    const auto write = [this, c](SeqCmd k, int v) {  // v < 0: none
        w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& ln) {
            if (v < 0) ln.clearCmd(k, c);
            else ln.setCmd(c, ymengine::seqCmd(k, uint8_t(v)));
            return true;
        });
    };
    std::vector<MenuItem> items;
    MenuItem none;
    none.label = "No change";
    none.pick = [write] { write(SeqCmd::Shape, -1); };
    items.push_back(std::move(none));
    items.push_back(MenuItem::separatorItem());
    for (int k = ymengine::kShapeCmdMin; k <= ymengine::kShapeCmdMax; ++k) {
        MenuItem m;
        m.label = std::string(1, "0123456789ABCDEF"[k]);
        m.icon = &icons::kShapes[size_t(k)].bitmap();
        m.pick = [write, k] { write(SeqCmd::Shape, k); };
        items.push_back(std::move(m));
    }
    items.push_back(MenuItem::separatorItem());
    MenuItem restart;
    restart.label = "Restart";
    restart.subMarks = true;
    restart.subCur = !rst ? 0 : ymengine::seqCmdParam(rst) ? 2 : 1;
    const std::string tick = rst && ymengine::seqCmdParam(rst) ? " " + std::to_string(ymengine::seqCmdParam(rst)) : "";
    const std::array<std::string, 3> labels = {"None", "At once", "At tick" + tick + "..."};
    for (int k = 0; k < 3; ++k) {
        MenuItem m;
        m.label = labels[size_t(k)];
        if (k < 2) m.pick = [write, k] { write(SeqCmd::Retrig, k ? 0 : -1); };
        else m.pick = [this, r = h.r, c] { w_.openCmdValue(r, c, SeqCmd::Retrig); };
        restart.sub.push_back(std::move(m));
    }
    items.push_back(std::move(restart));
    const int checked = shape < 0 ? 0 : 1 + shape - ymengine::kShapeCmdMin;
    w_.popupAt(h.r, std::move(items), checked);
}

void SeqGrid::insMenu(const Hit& h, int c) {
    // "Channel" (the sound of the track), then the instruments of the project; an emptied slot that the step still
    // points to stays in the list, checked, to be seen.
    const int cur = w_.lane().ins[size_t(c)];
    const auto& ins = w_.st().instruments;
    std::vector<MenuItem> items;
    int checked = 0;
    auto add = [&](std::string label, int v) {
        if (v == cur) checked = int(items.size());
        MenuItem m;
        m.label = std::move(label);
        m.pick = [this, c, v] {
            w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& ln) {
                ln.ins[size_t(c)] = uint16_t(v);
                return true;
            });
        };
        items.push_back(std::move(m));
    };
    add("Channel", 0);
    // A Digidrum track lists the Digidrum instruments, whose pads its hits can play.
    const bool drum = w_.drum();
    for (int k = 0; k < plugin::kInstruments; ++k) {
        const plugin::Instrument& x = ins[size_t(k)];
        if (x.used && (!drum || x.patch.generator == ymengine::Generator::Digidrum))
            add(std::to_string(k + 1) + " " + plugin::instrumentLabel(x, k), k + 1);
        else if (k + 1 == cur)
            add(std::to_string(k + 1) + (x.used ? " " + plugin::instrumentLabel(x, k) : std::string(" (empty)")), k + 1);
    }
    items.push_back(MenuItem::separatorItem());
    MenuItem open;
    open.label = "Instruments...";
    open.pick = [this] { w_.m_.instruments().show(); };
    items.push_back(std::move(open));
    // From the Tracker: a note off on the line.
    if (w_.rowNoteOff_) {
        items.push_back(MenuItem::separatorItem());
        MenuItem off;
        off.label = "Note off (===)";
        off.pick = w_.rowNoteOff_;
        items.push_back(std::move(off));
    }
    w_.popupAt(h.r, std::move(items), checked, true);
}

// Plain press on a note cell, in this order: the tools that act at once (Select, Split, Join, Erase, Move on an empty
// cell), a greyed voice promoted where chords do not play, a chord voice or a note grabbed by an edge (sizing_) or as a
// whole (moving_), then a write: new note, chord voice added or removed, new figure length, or the note removed.
// `copy` and `ed` read the track as it was at the press; changes go through SeqWindow::editLane.
void SeqGrid::pressNote(const Hit& h, int c, const gemui::MouseEvent& e) {
    EditorSession& s = w_.ses();
    const int keepStep = s.curStep, keepRow = s.curRow;  // restored if the gesture resizes
    s.curStep = c;
    s.curRow = h.row;
    const int off = rowOff(h.row);
    const int tool = s.tool;
    const bool dr = drum_;
    const bool ndrum = w_.chipdrum();
    ymseq::Lane copy = w_.lane();
    const ymseq::LaneEditor ed(copy, w_.context());
    const std::optional<Edge> edge = edgeAt(h, e.pos);

    // Active tool: it wins over the modifier gestures.
    // On a percussion track: Select marks out a block of steps, as Shift does; Split and Join, without notes
    // of a length to cut or weld, do nothing (they drew a hit).
    if (dr && tool == 5) {
        selA_ = selB_ = c;
        selDrag_ = 1;
        selRow_.reset();
        refresh();
        return;
    }
    if (dr && (tool == 3 || tool == 4)) {
        refresh();
        return;
    }
    if (tool == 5 && !dr) {  // selection frame
        rect_ = RectSel{c, c, off, off};
        selA_ = selB_ = -1;
        selRow_.reset();
        selDrag_ = 2;
        rightSel_ = RightSel{c, off};
        refresh();
        return;
    }
    if (tool == 3 && !dr) {  // scissors
        const int st = copy.pat[size_t(c)] >= 0 ? c : ed.noteStart(c);
        if (st >= 0 && ed.relNote(st) == off) w_.splitNote(st, c);
        refresh();
        return;
    }
    if (tool == 4 && !dr) {  // weld with the next note
        const int st = copy.pat[size_t(c)] >= 0 ? c : ed.noteStart(c);
        if (st >= 0 && ed.relNote(st) == off && ed.canJoin(st)) w_.joinNote(st);
        refresh();
        return;
    }
    if (tool == 2) {  // eraser: armed from the press, even on empty space
        paint_ = Paint::erasing();
        w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane&) { return e2.eraseNoteAt(c, off); });
        refresh();
        return;
    }
    if (tool == 0 && !ed.stepBusyAt(c, off)) {  // nothing to move
        refresh();
        return;
    }
    // A track that does not play chords, Monophonic or in a 3-voice mode (Indus, 28/10/2026 10:29): a click on
    // a greyed voice makes it the note played, the black one going grey.
    if (const auto hitM = ed.voiceStartCovering(c, off); hitM && !w_.chordsPlay() && !e.mods.shift) {
        if (w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane&) { return e2.promoteVoice(c, *hitM); })) {
            w_.armChan();
            w_.previewNote(dr ? off : (w_.trackOct() + 1) * 12 + off);
        }
        return;
    }
    if (!dr)
        if (const auto hit = ed.voiceStartCovering(c, off)) {  // chord voice: like the main note
            const int s2 = hit->start, v2 = hit->voice, n2 = ed.voiceDur(s2, v2);
            if (edge && edge->voice == v2) {
                sizing_ = Sizing{s2, off, n2, v2, edge->left};
                s.curStep = keepStep;  // the cursor does not follow the handle
                s.curRow = keepRow;
                paint_.reset();
                refresh();
                return;
            }
            moving_ = ymseq::LaneEditor::Moving{s2, off, n2, false, false, v2, c - s2};
            paint_.reset();
            refresh();
            return;
        }
    // On an existing note: prepare a move, act only on release.
    {
        const int st = copy.pat[size_t(c)] >= 0 ? c : (!ndrum ? ed.noteStart(c) : -1);
        const bool onNote = st >= 0 && (dr ? (st == c && copy.pat[size_t(c)] == off) : ed.relNote(st) == off);
        if (onNote) {
            if (e.mods.alt && !dr) {  // Alt: split at the clicked step
                ymseq::Lane probe = copy;
                if (ymseq::LaneEditor(probe, w_.context()).splitNote(st, c)) {
                    w_.splitNote(st, c);
                    refresh();
                    return;
                }
            }
            const int n = ndrum ? 1 : ed.noteLenAt(st);  // a held Digidrum hit moves whole
            if (edge && !edge->voice) {
                sizing_ = Sizing{st, off, n, 0, edge->left};
                s.curStep = keepStep;
                s.curRow = keepRow;
                paint_.reset();
                refresh();
                return;
            }
            moving_ = ymseq::LaneEditor::Moving{st, off, n, false, dr, 0, c - st};
            paint_.reset();
            refresh();
            return;
        }
    }
    // Snap: a press on a greyed row writes on the nearest degree of the scale; if that degree already sounds
    // at this step, the press changes nothing (it does not take the note away).
    const int put = ed.snapRow(off);
    if (put != off && ed.stepBusyAt(c, put)) {
        refresh();
        return;
    }
    // setting: the press writes (the root of the step is not on this row); otherwise it takes the root away, or gives
    // it the length of the input figure.
    const bool setting = !(copy.pat[size_t(c)] >= 0 && (dr ? copy.pat[size_t(c)] : ed.relNote(c)) == put);
    if (!dr && (w_.trackOct() + 1) * 12 + put < ymseq::kPlayLow) {  // out of the chip's range
        refresh();
        return;
    }
    std::optional<int> mainRow;
    if (copy.pat[size_t(c)] >= 0) mainRow = dr ? copy.pat[size_t(c)] : ed.relNote(c);
    else if (!dr) {  // step crossed by a held note
        const int ns = ed.noteStart(c);
        if (ns >= 0) mainRow = ed.relNote(ns);
    }
    // Polyphonic track, step already sounding at another pitch: the press toggles a chord voice on this row.
    if (setting && !w_.mono() && ed.stepBusy(c) && mainRow != put) {
        const int ex = ed.voiceAt(c, put);
        if (ex >= 2) {  // already present: remove it
            w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane&) {
                e2.delVoiceAt(c, ex);
                return true;
            });
            return;
        }
        if (ed.voiceCount(c) >= ymseq::kPolyMax || !ed.freeVoice(c)) {  // eight voices at most, seven besides the root
            refresh();
            return;
        }
        w_.armChan();
        w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane&) { return e2.addVoiceAt(c, put) != 0; });
        w_.previewNote(dr ? put : (w_.trackOct() + 1) * 12 + put);
        paint_ = Paint::notes(c, put);  // the drag lengthens this voice
        refresh();
        return;
    }
    if (setting) {
        w_.armChan();
        int pre = -1;
        const int ins = w_.m_.writeIns(w_.cur());  // Write INS
        w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane& l) {
            e2.writeNoteAt(c, put);
            if (ins) l.ins[size_t(c)] = uint16_t(ins);
            e2.writeChord(c, put);  // voices of the chosen chord
            e2.writeFigure(c);      // hold according to the chosen figure
            pre = e2.previewNote(c);
            return true;
        });
        w_.previewNote(pre);
    } else if (!ndrum && ed.figLenAt(c) != w_.figSteps()) {  // same note, other figure: resize
        w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane&) {
            e2.clearFigure(c);
            e2.writeFigure(c);
            return true;
        });
        return;
    } else {
        w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane& l) {
            l.pat[size_t(c)] = -1;
            l.oct[size_t(c)] = 0;
            e2.clearFigure(c);  // the hold goes away with the note
            return true;
        });
    }
    paint_ = setting ? Paint::notes(c, put) : Paint::erasing();
    if (tool == 1) drawing_ = true;
    refresh();
}

// pointerover: the cell entered during a press serves the gesture in progress, in this order: an edge being dragged,
// a note being moved, a box, a block of steps, then the painting started by the press.
void SeqGrid::over(const Hit& h, gemui::Point pos) {
    EditorSession& s = w_.ses();
    if (sizing_) {
        if (!h.cell()) return;
        const int c2 = w_.absCol(h.col);
        Sizing& z = *sizing_;
        z.moved = true;
        // The undo step armed by press() is pushed by the first edit that changes the lane: an edit that the lane
        // refuses no longer leaves an empty step that clears Redo.
        if (z.voice) {  // chord voice: its own duration
            if (z.left) {  // drag the start
                const int ns = std::clamp(c2, 0, z.from + z.len - 1);
                if (ns == z.from) return;
                std::optional<ymseq::VoiceHit> moved;
                const int end = z.from + z.len;
                w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
                    moved = ed.setVoiceStart(z.from, z.voice, z.row, ns);
                    return moved.has_value();
                });
                if (moved) {  // the voice may land in another voice slot: follow it, its end stays put
                    z.from = moved->start;
                    z.voice = moved->voice;
                    z.len = end - moved->start;
                }
                return;
            }
            const int n2 = std::max(1, c2 - z.from + 1);  // drag the end: the voice ends on the column entered
            ymseq::Lane copy = w_.lane();
            if (n2 == ymseq::LaneEditor(copy, w_.context()).voiceDur(z.from, z.voice)) return;
            w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.setVoiceLen(z.from, z.voice, n2); });
            return;
        }
        if (z.left) {  // drag the start
            if (c2 == z.from) return;
            int ns = -1;
            w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
                ns = ed.setNoteStart(z.from, c2);
                return ns >= 0;
            });
            if (ns >= 0) z.from = ns;
            return;
        }
        const int n = std::max(1, c2 - z.from + 1);  // drag the end: the note ends on the column entered
        ymseq::Lane copy = w_.lane();
        if (n == ymseq::LaneEditor(copy, w_.context()).noteLenAt(z.from)) return;
        w_.setNoteLen(z.from, n);
        return;
    }
    if (group_) {  // the whole selection follows the pointer, all or nothing (item 147)
        if (h.kind != Hit::Kind::Note) return;
        GroupMove& g = *group_;
        g.moved = true;  // a drag, even refused: the selection stays
        const int ds = w_.absCol(h.col) - g.col, dr = rowOff(h.row) - g.row;
        if (ds == g.ds && dr == g.dr) return;
        bool ok = false;
        if (rect_) {
            ymseq::RectBounds r = rectBounds();
            w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ok = ed.rectMove(r, ds - g.ds, dr - g.dr); });
            if (ok) rect_ = RectSel{r.a, r.b, r.r1, r.r2};  // the box follows the notes
        } else {
            std::vector<ymseq::SelKey> keys = noteSel_;
            w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
                return ok = ed.moveSel(keys, ds - g.ds, dr - g.dr);
            });
            if (ok) noteSel_ = std::move(keys);
        }
        if (!ok) return;
        g.ds = ds;
        g.dr = dr;
        refresh();
        return;
    }
    if (moving_) {
        if (h.kind != Hit::Kind::Note) return;
        ymseq::LaneEditor::Moving& m = *moving_;  // m.from, m.row: where the note is now; m.grab: step grabbed in it
        const int dcol = h.col;
        int c2 = w_.absCol(dcol);
        int off2 = rowOff(h.row);
        auto move = [&](int to, int row) {
            m.moved = true;  // gesture under way: no more deletion (one undo step for the move, armed by press())
            w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
                ed.moveNoteTo(m, to, row);
                return true;
            });
        };
        if (w_.steps() > cols()) {  // pattern wider than the grid: the view follows at the edge
            // Deviation: only when the note is pulled toward that edge (a note dragged up or down in the
            // first or last column went one step sideways at each row).
            const int want0 = c2 - m.grab;
            const int hdir = dcol == 0 && want0 < m.from ? -1 : dcol == cols() - 1 && want0 > m.from ? 1 : 0;
            if (hdir) {
                const int was = s.viewStart;
                w_.setViewStart(was + hdir);
                if (s.viewStart != was) {
                    c2 = w_.absCol(dcol);  // the note follows the scrolling
                    move(c2 - m.grab, off2);
                    return;
                }
            }
        }
        if (!drum_) {  // top or bottom edge: the view follows by a semitone
            // Deviation: only when the note is pulled toward that edge (a note dragged along the top or
            // bottom row went a semitone further at each column).
            const int dir = h.row == 0 && off2 > m.row ? 1 : h.row == noteRows_ - 1 && off2 < m.row ? -1 : 0;
            if (dir) {
                const int was = s.viewAbsBase;
                w_.setViewBase(was + dir);
                if (s.viewAbsBase != was) {
                    off2 += dir;
                    move(c2 - m.grab, off2);
                    return;
                }
            }
        }
        const int want = c2 - m.grab;  // the grabbed step follows the pointer
        if (want != m.from || off2 != m.row) {
            move(want, off2);
            // Listening to the moved note, at its new start (the prototype read the cell passed over); a chord
            // voice at its own pitch (the root of its step was heard).
            ymseq::Lane copy = w_.lane();
            w_.previewNote(m.voice ? ymseq::absoluteNote(copy, m.voice, m.from, w_.trackOct())
                                   : ymseq::LaneEditor(copy, w_.context()).previewNote(m.from));
        }
        return;
    }
    // Box: its moving corner follows the pointer (rightSel_: the pointer has left the first cell). Block: its end.
    if (selDrag_ == 2 && rect_ && h.kind == Hit::Kind::Note) {
        const int nb = w_.absCol(h.col), nr = rowOff(h.row);
        if (rightSel_ && (nb != rightSel_->from || nr != rightSel_->row)) rightSel_->moved = true;
        rect_->b = nb;
        rect_->r2 = nr;
        refresh();
        return;
    }
    if (selDrag_ && h.cell()) {
        selB_ = w_.absCol(h.col);
        refresh();
        return;
    }
    if (!paint_ || !h.cell()) return;
    Paint& pt = *paint_;
    const int c = w_.absCol(h.col);
    if (pt.vol && h.kind == Hit::Kind::Lane && h.lane == SeqLane::Vol) {  // drag on VOL
        if (lanes_[size_t(SeqLane::Vol)][size_t(h.col)].blocked) return;  // no note there
        const int v = volAt(h.r, pos.y);
        w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            ymengine::seqSetVol(l, c, v);
            return true;
        });
        return;
    }
    if (pt.erase) {
        if (h.kind == Hit::Kind::Lane) resetFlag(h.lane, c);
        else {
            const int off = rowOff(h.row);
            ymseq::Lane copy = w_.lane();
            if (ymseq::LaneEditor(copy, w_.context()).stepBusyAt(c, off)) {
                w_.pushUndo();  // eraseNoteAt of the prototype: one undo step per erased note
                w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.eraseNoteAt(c, off); });
            }
        }
        return;
    }
    // Drawing notes (pt.from, pt.row: the last note written, the anchor). To the right of the anchor on its row, the
    // drag lengthens it (a chord voice up to the next note on that row); elsewhere it writes a note, or adds a chord
    // voice to a step that already sounds, and a written note becomes the new anchor.
    if (pt.note && h.kind == Hit::Kind::Note) {
        ymseq::Lane copy = w_.lane();
        const ymseq::LaneEditor ed(copy, w_.context());
        const int off2 = ed.snapRow(rowOff(h.row));  // Snap: a greyed row paints on its degree
        if (!w_.chipdrum() && off2 == pt.row && c > pt.from) {
            const int pv = ed.voiceAt(pt.from, off2);
            if (pv >= 2) {  // chord voice: its own duration
                int end = std::min(c, w_.length() - 1);
                for (int k = pt.from + 1; k <= end; ++k)
                    if (ed.voiceAt(k, off2) >= 2 || (copy.pat[size_t(k)] >= 0 && ed.relNote(k) == off2)) {
                        end = k - 1;
                        break;
                    }
                const int from = pt.from;
                w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane& l) {
                    l.vdur[size_t(pv - 2)][size_t(from)] = uint16_t(std::max(1, end - from + 1));
                    (void)e2;
                    return true;
                });
                return;
            }
            const int from = pt.from;
            w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane&) {  // drag to the right: lengthen the note
                e2.stretchNote(from, c);
                return true;
            });
            return;
        }
        std::optional<int> here;
        if (copy.pat[size_t(c)] >= 0) here = ed.relNote(c);
        else if (!drum_) {
            const int ns = ed.noteStart(c);
            if (ns >= 0) here = ed.relNote(ns);
        }
        if (!w_.mono() && ed.stepBusy(c) && here != off2) {
            if (ed.voiceAt(c, off2) || ed.voiceCount(c) >= ymseq::kPolyMax) return;  // already there, or full
            w_.armChan();
            w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane&) { return e2.addVoiceAt(c, off2) != 0; });
            return;
        }
        w_.armChan();
        int pre = -1;
        const int ins = w_.m_.writeIns(w_.cur());  // Write INS
        w_.editLane([&](ymseq::LaneEditor& e2, ymseq::Lane& l) {
            e2.writeNoteAt(c, off2);
            if (ins) l.ins[size_t(c)] = uint16_t(ins);
            e2.writeFigure(c);
            pre = e2.previewNote(c);
            return true;
        });
        pt.from = c;  // new note: new anchor point
        pt.row = off2;
        w_.previewNote(pre);
        return;
    }
    if (pt.flag && h.kind == Hit::Kind::Lane && h.lane == *pt.flag) {
        const ymseq::Row row = laneRow(h.lane);
        const int val = pt.val;
        w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.set(row, c, val);
            return true;
        });
    }
}

// pointerup: ends the gesture. A box drawn with the right button or the Select tool is kept only if it was dragged;
// a grabbed note that was not dragged gets the action of a click.
void SeqGrid::release() {
    drawing_ = false;  // end of drawing: normal cursors
    selDrag_ = 0;
    // Ctrl + drag: the notes left behind are written back where they were.
    if (!copyOrig_.empty()) {
        const bool moved = (group_ && group_->moved && (group_->ds || group_->dr)) || (moving_ && moving_->moved);
        std::vector<ymseq::RectNote> orig = std::move(copyOrig_);
        copyOrig_.clear();
        if (moved) w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.replaceNotes({}, orig); });
    }
    if (rightSel_) {
        // Single click: no area. Area drawn with the right button: no menu (the prototype also raised this flag after a
        // frame of the Select tool, which deprived the next right click of its menu).
        if (!rightSel_->moved) rect_.reset();
        else if (button_ == gemui::MouseButton::Right) erasedByRight_ = true;
        rightSel_.reset();
        refresh();
        return;
    }
    if (group_) {
        const bool moved = group_->moved;
        group_.reset();
        if (moved) {
            moving_.reset();
            paint_.reset();
            refresh();
            return;
        }
        rect_.reset();  // a click without a drag: end of selection, then the click acts on the note
        noteSel_.clear();
    }
    if (sizing_) {
        const Sizing z = *sizing_;
        sizing_.reset();
        paint_.reset();
        if (z.moved || w_.ses().tool != 1) return;
        // Draw tool, a click on the edge without a drag: it acts as on the rest of the note (the edge used to swallow
        // it, item 141).
        moving_ = ymseq::LaneEditor::Moving{z.from, z.row, z.len, false, false, z.voice, 0};
    }
    if (moving_ && !moving_->moved && w_.ses().tool == 0) {
        // Move tool, a click without a drag (eighth DAW test, item 92): only the cursor goes there. It used to
        // act like the Draw tool, removing the note or cutting it to the length of the figure. On a held step, the cursor
        // goes to the note's start (Indus, 22/12/2026 04:47): what is typed next acts on the note.
        w_.ses().curStep = moving_->from;
        moving_.reset();
        paint_.reset();
        refresh();
        return;
    }
    if (moving_ && !moving_->moved) {  // single click: action on the note
        // A chord voice or a percussion hit is removed; a note already at the input figure's length is removed,
        // another one gets that length.
        const ymseq::LaneEditor::Moving m = *moving_;
        moving_.reset();
        paint_.reset();
        w_.pushUndo();
        const int fig = w_.figSteps();
        w_.editLane([&](ymseq::LaneEditor& ed, ymseq::Lane& l) {
            const int s = m.from;
            if (m.voice) ed.delVoiceAt(s, m.voice);  // chord voice: the click removes it
            else if (m.drum && m.len > 1) ed.cutNoteAt(s);  // held Digidrum hit: its hold with it
            else if (m.drum) l.pat[size_t(s)] = -1;
            else if (ed.figLenAt(s) == fig) {
                ed.clearFigure(s);
                l.pat[size_t(s)] = -1;
                l.oct[size_t(s)] = 0;
            } else {
                ed.clearFigure(s);
                ed.writeFigure(s);
            }
            return true;
        });
        return;
    }
    moving_.reset();
    paint_.reset();
    refresh();
}

void SeqGrid::endRamp(const Hit& h, gemui::Point pos) {
    // From the step pressed to the step released on the same row: the values at both ends drawn in a straight line on
    // the steps between (ymseq::trackerInterpolate on that row only); VOL takes the heights pressed and released.
    if (!h.cell() || h.kind != Hit::Kind::Lane || h.lane != ramp_->lane) return;
    const int c0 = ramp_->from, c1 = w_.absCol(h.col);
    const int a = std::min(c0, c1), b = std::max(c0, c1);
    if (b - a < 1) return;
    const ymseq::Row row = laneRow(ramp_->lane);
    ymseq::Lane copy = w_.lane();
    if (ramp_->lane == SeqLane::Vol) {
        ymengine::seqSetVol(copy, c0, ramp_->vol);
        ymengine::seqSetVol(copy, c1, volAt(h.r, pos.y));
    }
    ymseq::trackerInterpolate(copy, a, b, drum_);
    const ymseq::Lane now = w_.lane();
    // VOL: the steps without a note keep what they hold.
    const auto skip = [&](int s) {
        return ramp_->lane == SeqLane::Vol && !ymengine::seqNoteAt(now, s) && !ymengine::seqHeldAt(now, s);
    };
    bool changed = false;
    for (int s = a; s <= b; ++s) changed |= !skip(s) && copy.get(row, s) != now.get(row, s);
    if (!changed) return;
    w_.pushUndo();
    w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
        for (int s = a; s <= b; ++s)
            if (!skip(s)) l.set(row, s, copy.get(row, s));
        return true;
    });
    refresh();
}

// ------------------------------------------------------------------------------------------- menus

// contextmenu, after the release of a right click: nothing after a right-button erase or box; on a control row, the
// block menu if there is a block; without a box, on a note its menu (on an empty cell, Paste if a note was copied);
// then the box menu, else the block menu.
void SeqGrid::contextMenu(const Hit& h) {
    const bool gommed = erasedByRight_;  // "gommé": erased (French)
    erasedByRight_ = false;
    if (gommed) return;  // the right click has just erased
    if (!h.cell()) return;
    if (h.kind == Hit::Kind::Lane && selA_ < 0) return;  // control rows: menu if there is a block
    const int c = w_.absCol(h.col);
    if (!rect_ && h.kind == Hit::Kind::Note && !drum_) {
        const int off = rowOff(h.row);
        ymseq::Lane copy = w_.lane();
        const ymseq::LaneEditor ed(copy, w_.context());
        const int ns = ed.noteStart(c);
        const int s = copy.pat[size_t(c)] >= 0 && ed.relNote(c) == off ? c
                      : ns >= 0 && ed.relNote(ns) == off                 ? ns
                                                                         : -1;
        if (s >= 0) {
            noteMenu(h, c, s, off);
            return;
        }
        if (w_.ses().noteClip) {  // empty cell: paste here
            MenuItem m;
            m.label = "Paste note here";
            m.pick = [this, c, off] { w_.pasteNote(c, off); };
            std::vector<MenuItem> items;
            items.push_back(std::move(m));
            items.push_back(MenuItem::separatorItem());
            items.push_back(w_.toolsItem());  // Tools submenu
            items.push_back(selectAllItem(w_));
            w_.popupAt(h.r, std::move(items), -1);
            return;
        }
    }
    if (rect_) {
        rectMenu(h);
        return;
    }
    blockMenu(h, c);
}

// Right click on a note: copy, cut, longer, shorter, split, length, delete, and the Tools.
void SeqGrid::noteMenu(const Hit& h, int c, int s, int off) {
    ymseq::Lane copy = w_.lane();
    const ymseq::LaneEditor ed(copy, w_.context());
    const int n = ed.noteLenAt(s);
    const bool clip = w_.ses().noteClip.has_value(), join = ed.canJoin(s);
    std::vector<MenuItem> items;
    auto add = [&](std::string label, std::function<void()> fn) {
        MenuItem m;
        m.label = std::move(label);
        m.pick = std::move(fn);
        items.push_back(std::move(m));
    };
    // Labels of the prototype ("Longer  ]": repeated spaces are collapsed on display).
    add("Copy", [this, s] { w_.copyNote(s, false); });
    add("Cut", [this, s] { w_.copyNote(s, true); });
    add(clip ? "Paste here" : "Paste (n/a)", [this, c, off] { w_.pasteNote(c, off); });
    items.push_back(MenuItem::separatorItem());
    add("Longer ]", [this, s] {
        w_.pushUndo();
        ymseq::Lane cp = w_.lane();
        w_.setNoteLen(s, ymseq::LaneEditor(cp, w_.context()).noteLenAt(s) + 1);
    });
    add("Shorter [", [this, s] {
        w_.pushUndo();
        ymseq::Lane cp = w_.lane();
        w_.setNoteLen(s, ymseq::LaneEditor(cp, w_.context()).noteLenAt(s) - 1);
    });
    add("Split here \\", [this, s, c] { w_.splitNote(s, c); });
    add(join ? "Join with next J" : "Join with next (n/a)", [this, s] { w_.joinNote(s); });
    items.push_back(MenuItem::separatorItem());
    add("Length: " + std::to_string(n) + (n > 1 ? " steps" : " step"), [] {});
    add("Delete", [this, s] {
        w_.pushUndo();
        w_.editLane([s](ymseq::LaneEditor& e2, ymseq::Lane&) {
            e2.cutNoteAt(s);
            return true;
        });
    });
    items.push_back(MenuItem::separatorItem());
    items.push_back(w_.toolsItem());  // Tools submenu
    items.push_back(selectAllItem(w_));
    w_.popupAt(h.r, std::move(items), -1);
}

// Right click in the box: copy, cut, paste, clear, transpose by a semitone or an octave, and the Tools.
void SeqGrid::rectMenu(const Hit& h) {
    ymseq::Lane copy = w_.lane();
    const int nb = int(ymseq::LaneEditor(copy, w_.context()).rectNotes(rectBounds()).size());
    const auto& clip = w_.ses().rectClip;
    std::vector<MenuItem> items;
    auto add = [&](std::string label, std::function<void()> fn) {
        MenuItem m;
        m.label = std::move(label);
        m.pick = std::move(fn);
        items.push_back(std::move(m));
    };
    add("Copy (" + std::to_string(nb) + " notes)", [this] { w_.rectCopy(false); });
    add("Cut (" + std::to_string(nb) + ")", [this] { w_.rectCopy(true); });
    add(clip ? "Paste (" + std::to_string(clip->size()) + ")" : "Paste (n/a)", [this] { w_.rectPaste(); });
    add("Clear", [this] {
        w_.pushUndo();
        w_.rectClear();
    });
    items.push_back(MenuItem::separatorItem());
    const std::pair<const char*, int> moves[] = {{"+1 semitone", 1}, {"-1 semitone", -1}, {"+1 octave", 12},
                                                 {"-1 octave", -12}};
    for (const auto& [label, n] : moves) add(label, [this, dr = n] { w_.rectMove(0, dr); });
    items.push_back(MenuItem::separatorItem());
    items.push_back(w_.toolsItem());  // Tools submenu
    items.push_back(selectAllItem(w_));
    add("Deselect", [this] { clearRect(); });
    w_.popupAt(h.r, std::move(items), -1);
}

// Right click on the block of steps (or on a cell without one): copy, cut, paste, clear, Repeat to the end, Mutate,
// Random notes, Deselect, note length and the channel's name, then the Tools.
void SeqGrid::blockMenu(const Hit& h, int c) {
    const bool has = selA_ >= 0;
    const int n = has ? blockHi() - blockLo() + 1 : 0;
    auto upper = [](SeqLane l) {
        // Name of the row in capitals, like selRow.toUpperCase() (keys of the prototype).
        static const std::array<const char*, kSeqLanes> keys = {
            "SLT", "OCT", "TON", "INS", "CMD", "MIX", "GEN", "ARP",  "TIE", "CUT", "SLIDE", "SLC", "GAT", "PNR", "RTG",
            "CND", "VOL", "VIB", "BPM", "ENV", "DLY", "NCUT", "LFO", "MOD", "SMP", "TUN",   "TIK", "FX",  "SND"};
        return std::string(keys[size_t(l)]);
    };
    const std::string sc = selRow_ ? " " + upper(*selRow_) : "";
    const auto& clip = w_.ses().blockClip;
    std::string pc;
    if (clip && clip->row)
        for (int k = 0; k < kSeqLanes; ++k)
            if (laneRow(SeqLane(k)) == *clip->row) pc = " " + upper(SeqLane(k));
    std::vector<MenuItem> items;
    auto add = [&](std::string label, std::function<void()> fn) {
        MenuItem m;
        m.label = std::move(label);
        m.pick = std::move(fn);
        items.push_back(std::move(m));
    };
    const std::string cnt = " (" + std::to_string(n) + ")";
    add(has ? "Copy block" + sc + cnt : "Copy block (n/a)", [this, has] {
        if (has) w_.blockCopy(false);
    });
    add(has ? "Cut block" + sc + cnt : "Cut block (n/a)", [this, has] {
        if (has) w_.blockCopy(true);
    });
    add(clip ? "Paste block" + pc + " (" + std::to_string(clip->n) + ")" : "Paste block (n/a)", [this, has, c] {
        if (w_.ses().blockClip) w_.blockPaste(has ? blockLo() : c);
    });
    add(has ? "Clear block" : "Clear block (n/a)", [this, has] {
        if (has) w_.blockClear();
    });
    // Variations (Indus, 12/11/2026 18:53): the block, or the whole track without one.
    items.push_back(MenuItem::separatorItem());
    {
        MenuItem m;
        m.label = "Repeat to the end";
        if (!has || blockHi() + 1 >= w_.length()) {
            m.disabled = true;
            m.why = has ? "The block reaches the end of the track" : "Select a block of steps first";
        } else m.pick = [this] { w_.blockRepeat(); };
        items.push_back(std::move(m));
    }
    add(has ? "Mutate block" : "Mutate track", [this] { w_.blockMutate(); });
    {
        MenuItem m;
        m.label = has ? "Random notes in the block" : "Random notes on the track";
        for (int d : {25, 50, 75, 100}) {
            MenuItem it;
            it.label = std::to_string(d) + " %";
            it.raw = true;
            it.pick = [this, d] { w_.blockRandom(d); };
            m.sub.push_back(std::move(it));
        }
        items.push_back(std::move(m));
    }
    items.push_back(MenuItem::separatorItem());
    items.push_back(w_.toolsItem());  // Tools submenu
    items.push_back(selectAllItem(w_));
    add("Deselect", [this] { clearBlock(); });
    items.push_back(MenuItem::separatorItem());
    {
        MenuItem m;
        m.label = "Note length";
        m.sub = w_.figItems();
        m.subMarks = true;
        m.subCur = w_.inputFigure();
        items.push_back(std::move(m));
    }
    {
        MenuItem m;
        m.label = "Channel";
        const int maxCh = w_.m_.voices();
        for (int j = 0; j < maxCh; ++j) {
            MenuItem it;
            it.label = w_.m_.trackName(j) + " [" + w_.fxName(j) + "]";
            it.pick = [this, j] { w_.m_.focusTrack(j); };
            m.sub.push_back(std::move(it));
        }
        m.subMarks = true;
        m.subCur = w_.cur();
        items.push_back(std::move(m));
    }
    {
        MenuItem m;
        m.label = "Rename channel...";
        if (w_.mode3()) {
            m.disabled = true;
            m.why = "In the 3-channel modes each track is a voice of the chip and keeps its name (A1, B1, C1, Digi, DMA)";
        } else m.pick = [this] { w_.m_.renameTrack(w_.cur()); };
        items.push_back(std::move(m));
    }
    w_.popupAt(h.r, std::move(items), -1);
}

void SeqGrid::laneLabelMenu(const Hit& h) {
    // Copy or paste the whole row from one track to the other (rowClip).
    const ymseq::Row row = laneRow(h.lane);
    const auto& clip = w_.ses().rowClip;
    const bool same = clip && clip->first == row;
    std::vector<MenuItem> items;
    MenuItem copy;
    copy.label = "Copy row";
    copy.pick = [this, row] { w_.ses().rowClip = std::pair{row, w_.lane()}; };
    items.push_back(std::move(copy));
    MenuItem paste;
    paste.label = same ? "Paste row" : "Paste row (n/a)";
    paste.pick = [this, row, same] {
        if (!same) return;
        w_.pushUndo();
        const ymseq::Lane src = w_.ses().rowClip->second;
        w_.editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            if (ymseq::isCmdBoxRow(row))  // every kind of the CMD row, one row on screen
                for (int s = 0; s < ymseq::kSteps; ++s) l.copyBoxCmds(s, src, s);
            else
                for (int s = 0; s < ymseq::kSteps; ++s) {
                    l.set(row, s, src.get(row, s));
                    l.set(ymseq::rowPartner(row), s, src.get(ymseq::rowPartner(row), s));  // ENV: Exx and Rxx
                }
            return true;
        });
    };
    items.push_back(std::move(paste));
    if (h.lane == SeqLane::Vol) {  // the track's Step volume
        items.push_back(MenuItem::separatorItem());
        for (MenuItem& m : w_.m_.stepVolItems(w_.cur())) items.push_back(std::move(m));
    }
    w_.popupAt(h.r, std::move(items), -1);
}

// ------------------------------------------------------------------------------------------- overview

namespace {

// fillRect of a 2D canvas at fractional coordinates: coverage of each pixel, blended with what is below.
void fillF(Canvas& cv, double x, double y, double w, double h, Color c) {
    if (w <= 0 || h <= 0) return;
    const int x0 = std::max(0, int(std::floor(x))), x1 = std::min(cv.width(), int(std::ceil(x + w)));
    const int y0 = std::max(0, int(std::floor(y))), y1 = std::min(cv.height(), int(std::ceil(y + h)));
    for (int py = y0; py < y1; ++py) {
        const double cy = std::min(y + h, py + 1.0) - std::max(y, double(py));
        for (int px = x0; px < x1; ++px) {
            const double cx = std::min(x + w, px + 1.0) - std::max(x, double(px));
            const double a = std::clamp(cx * cy, 0.0, 1.0);
            if (a <= 0) continue;
            cv.pixel(px, py, a >= 1 ? c : gemui::mix(c, cv.at(px, py), a));
        }
    }
}

// The same rectangle in negative: each pixel's colour inverted, blended by its coverage.
void invertF(Canvas& cv, double x, double y, double w, double h) {
    if (w <= 0 || h <= 0) return;
    const int x0 = std::max(0, int(std::floor(x))), x1 = std::min(cv.width(), int(std::ceil(x + w)));
    const int y0 = std::max(0, int(std::floor(y))), y1 = std::min(cv.height(), int(std::ceil(y + h)));
    for (int py = y0; py < y1; ++py) {
        const double cy = std::min(y + h, py + 1.0) - std::max(y, double(py));
        for (int px = x0; px < x1; ++px) {
            const double cx = std::min(x + w, px + 1.0) - std::max(x, double(px));
            const double a = std::clamp(cx * cy, 0.0, 1.0);
            if (a <= 0) continue;
            const Color was = cv.at(px, py), neg = was ^ 0x00FFFFFFu;
            cv.pixel(px, py, a >= 1 ? neg : gemui::mix(neg, was, a));
        }
    }
}

}  // namespace

SeqOverview::Layout SeqOverview::layout() const {
    // Song mode off, or no Song: the current pattern alone, at the left edge.
    const ymseq::Project& pr = w_.proj();
    Layout L;
    const auto single = [&] {
        L.segs = {{pr.current, 0, pr.steps(), true}};
        L.origin = L.curStart = 0;
        return L;
    };
    const std::vector<ymseq::SongEntry>& es = pr.song.entries;
    if (!w_.st().global.songMode || es.empty()) return single();
    // The entry of the current pattern: the one played (its repeat and its pass through the section of a jump), or the
    // first that names it.
    int at = w_.playing_ && w_.songPos_ >= 0 && w_.songPos_ < int(es.size()) ? w_.songPos_ : -1;
    if (at >= 0 && (es[size_t(at)].kind != ymseq::SongKind::Pattern || es[size_t(at)].pat != pr.current)) at = -1;
    int rep = at >= 0 ? w_.songRep_ : 0, pass = at >= 0 ? w_.songPass_ : 0;
    if (at < 0)
        for (size_t k = 0; k < es.size() && at < 0; ++k)
            if (es[k].kind == ymseq::SongKind::Pattern && es[k].pat == pr.current) at = int(k);
    if (at < 0) return single();
    // The timeline from the Song's start as the engine plays it (Indus, 26/11/2026 04:38, in Neon Tide the
    // notes, the command rows and the overview beside the current pattern did not follow the Song): its Loop entries
    // taken, each going back to the entries it replays its number of times (Sequencer songNext and songLoopTarget),
    // as far as a window after the current pattern.
    const int playing = w_.patStep_;  // the pattern's step (a polymeter track loops on its own)
    const bool fixed = w_.fixedPlayhead() && playing >= 0;
    const int n = int(es.size());
    const auto target = [&](int j) { return pr.song.loopTarget(j); };  // first entry the jump j replays (S1)
    // Each place: its entry, repeat and pass; marked current once, the first that matches (a pass the timeline does
    // not have, as the loop region of the Sequencer makes, falls back on the entry's first pass).
    struct Place {
        int entry, rep, pass;
    };
    std::vector<Place> places;
    // Each entry's first step on the Song as written, the time line the Driver plays the curves on.
    std::vector<int> wstart(size_t(n) + 1, 0);
    for (int k = 0; k < n; ++k) {
        const ymseq::SongEntry& e = es[size_t(k)];
        wstart[size_t(k) + 1] = wstart[size_t(k)] + pr.entrySteps(e) * ymseq::Project::entryRepeats(e);
    }
    int t = 0, found = -1;
    for (int k = 0, loopAt = -1, loopCount = 0, guard = 0; k < n && guard < 1 << 16; ++guard) {
        const ymseq::SongEntry& e = es[size_t(k)];
        if (e.kind == ymseq::SongKind::Loop) {
            const int tg = target(k);
            if (tg >= 0 && loopAt != k) {
                loopAt = k;
                loopCount = 0;
            }
            if (tg >= 0 && loopCount < std::max(1, e.rep)) {
                ++loopCount;
                k = tg;
            } else {
                if (loopAt == k) loopAt = -1, loopCount = 0;
                ++k;
            }
            continue;
        }
        const int ps = loopAt >= 0 && k >= target(loopAt) && k < loopAt ? loopCount : 0;
        const int reps = ymseq::Project::entryRepeats(e);  // a Rest or a Note-off repeats too (50)
        for (int r = 0; r < reps; ++r) {
            const bool pat = e.kind == ymseq::SongKind::Pattern;
            const int len = pat ? std::max(1, pr.patterns[size_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1))].steps)
                                : std::clamp(e.arg, 1, ymseq::kSteps);
            const bool cur = found < 0 && k == at && r == std::min(rep, reps - 1) && ps == pass;
            if (cur) found = int(L.segs.size());
            L.segs.push_back({pat ? e.pat : -1, t, len, false, wstart[size_t(k)] + r * len});
            places.push_back({k, r, ps});
            t += len;
        }
        if (!w_.ses().overviewSong && found >= 0 && t > L.segs[size_t(found)].start + 4 * ymseq::kSteps) break;
        if (t > 1 << 20) break;  // a Song of huge repeats
        ++k;
    }
    if (found < 0)
        for (size_t i = 0; i < places.size() && found < 0; ++i)
            if (places[i].entry == at && places[i].rep == std::min(rep, std::max(1, es[size_t(at)].rep) - 1))
                found = int(i);
    if (found < 0) return single();
    L.segs[size_t(found)].current = true;
    L.curStart = L.segs[size_t(found)].start;
    // Moving: the current pattern at the left edge; fixed, playing: the step played in the middle. The whole Song:
    // from its start, all of it across (its Loop entries left out).
    if (w_.ses().overviewSong) {
        L.origin = 0;
        L.span = std::max(ymseq::kSteps, L.segs.empty() ? 0 : L.segs.back().start + L.segs.back().len);
        return L;
    }
    L.origin = fixed ? L.curStart + playing + w_.playFrac_ - ymseq::kSteps / 2 : L.curStart;
    // Paged while the Song plays (Indus, 23/12/2026 10:33-10:35, « Le curseur de l'overview doit retourner au
    // début lors d'un changement de clip au même moment que le curseur principal »): the left edge of the grid's page,
    // which may start on a pattern played before, so that the overview goes on over the patterns that follow
    // and comes back with the grid.
    if (!fixed && w_.pagedAhead()) L.origin = L.curStart + std::min(0, w_.ses().viewStart);
    return L;
}

void SeqOverview::paint(Painter& p) {
    // refreshOverview: fixed scale of 256 steps, B0 to C9, drum band at the bottom. In Song mode, the patterns of the
    // Song from the current one on.
    const ymseq::Project& pr = w_.proj();
    MainWindow& m = w_.m_;
    // As wide as the grid (Indus, 15/11/2026 18:29, the window made larger, the overview kept its first width).
    if (const int cw = std::max(1, bounds().w - 4); cw != canvas_.width()) canvas_ = Canvas(cw, kCanvasH);
    const double W = canvas_.width(), H = kCanvasH;
    const Layout L = layout();
    canvas_.clear(colors::kWhite);
    auto isDrum = [&](int t) {
        const int g = int(plugin::effectiveGenerator(m.values_, t));
        return g == int(ymengine::Generator::Digidrum) || g == int(ymengine::Generator::Chipdrum);
    };
    const int maxCh = m.voices();
    bool anyDrum = false;
    for (int t = 0; t < maxCh; ++t) anyDrum = anyDrum || isDrum(t);
    // DH: percussion band at the bottom (when a track is percussion), MH: height of the melodic part. x: step of the
    // timeline to pixel (256 steps across from the origin); y: absolute note to pixel (B0 at the bottom of the melodic
    // part, C9 at the top); yd: line of drum instrument k in the band.
    const double DH = anyDrum ? kMapDrum : 0, MH = H - DH;
    auto x = [&](double s) { return (s - L.origin) / L.span * W; };
    auto y = [&](double n) { return MH - (n - ymseq::kPlayLow) / double(ymseq::kMapHigh - ymseq::kPlayLow) * MH; };
    auto yd = [&](int k) { return H - DH + 3 + (k % 8) * ((DH - 6) / 7); };
    const double sw = W / L.span;  // width of a step
    const double bw = std::max(1.0, sw);
    fillF(canvas_, 0, 0, W, H, kMapOut);  // outside the pattern (or the Song)
    const int bBar = std::max(1, w_.barSteps());
    const int cur = w_.cur();
    for (const Segment& g : L.segs) {
        if (x(g.start + g.len) <= 0 || x(g.start) >= W) continue;
        fillF(canvas_, x(g.start), 0, sw * g.len, H, colors::kWhite);
        if (g.pat < 0) {  // a Rest or a Note-off of the Song
            fillF(canvas_, x(g.start), 0, sw * g.len, H, kMapBar);
            continue;
        }
        const ymseq::Pattern& pt = pr.patterns[size_t(std::clamp(g.pat, 0, ymseq::kPatterns - 1))];
        if (sw * bBar >= 3)
            for (int s = 0; s < g.len; s += bBar) fillF(canvas_, x(g.start + s), 0, 1, H, kMapBar);  // bar marks
        // The octaves as the bars (Indus, 07/12/2026 03:56): a line of the same grey at each C of the melodic part.
        for (int n = (ymseq::kPlayLow + 11) / 12 * 12; n <= ymseq::kMapHigh; n += 12)
            if (y(n) > 0 && y(n) < MH) fillF(canvas_, x(g.start), std::floor(y(n)), sw * g.len, 1, kMapBar);
        for (int pass = 0; pass < 2; ++pass)  // the other tracks first, the current one next
            for (int i = 0; i < maxCh; ++i) {
                if ((pass == 0) == (i == cur)) continue;
                if (!pt.lanes[size_t(i)]) continue;  // a lane never written: no notes (OU8)
                const ymseq::Lane& l = pt.lane(i);
                const bool drum = isDrum(i);
                const int own = pr.tracks[size_t(i)].length, oct = pr.tracks[size_t(i)].octave;
                // Step of the lane played at step k of the segment: a track with its own length (polymeter) loops on
                // its own, from the Song's start in Song mode (the engine's trackStep), as many times as the pattern
                // holds it; the others play the pattern's steps.
                const int off = L.segs.size() > 1 ? g.start : 0;
                auto src = [&](int k) { return own > 0 ? (off + k) % own : k; };
                // The current track in black in every pattern, the patterns before and after the current one too, its
                // notes twice as thick; the other tracks lighter (Indus, 02/12/2026 03:11 and 03:12).
                const Color ink = i == cur ? colors::kBlack : kMapOther;
                const double thick = i == cur ? 4 : 2;
                for (int k = 0; k < g.len; ++k) {
                    const int s = src(k);
                    if (l.pat[size_t(s)] < 0) continue;
                    int d = 1;  // duration in steps
                    while (k + d < g.len && l.pat[size_t(src(k + d))] < 0 && l.tie[size_t(src(k + d))]) ++d;
                    if (drum) {  // dedicated band, one line per instrument
                        if (DH <= 0) continue;
                        // 3 px: the lines of the band are 2.9 px apart.
                        fillF(canvas_, x(g.start + k), yd(l.pat[size_t(s)]) - (i == cur ? 0.5 : 0), std::max(1.0, sw * d),
                              i == cur ? 3 : 2, ink);
                        continue;
                    }
                    const int n = (ymseq::octaveOf(l.oct[size_t(s)], oct) + 1) * 12 + l.pat[size_t(s)];
                    if (n < ymseq::kPlayLow || n > ymseq::kMapHigh) continue;
                    fillF(canvas_, x(g.start + k), y(n) - thick / 2, std::max(1.0, sw * d), thick, ink);
                }
            }
        if (L.segs.size() > 1) fillF(canvas_, x(g.start), 0, 1, H, colors::kBlack);  // where a pattern starts
    }
    if (DH > 0) fillF(canvas_, 0, MH, W, 1, colors::kBlack);  // separation of the drums
    // Portion shown in the grid: steps across, pitches down (2 px blue frame). A drum track's grid shows its
    // instruments: the frame stays in the percussion band.
    double vy = 1, vh = H - 2;
    if (w_.drum() && DH > 0) {
        vy = MH + 1;
        vh = H - 1 - vy;
    } else if (!w_.drum()) {
        const int base = w_.ses().viewAbsBase;
        const int top = std::min(ymseq::kMapHigh, base + w_.grid().noteRows() - 1), bot = std::max(ymseq::kPlayLow, base);
        vy = std::max(1.0, y(top) - 1);
        vh = std::max(4.0, y(bot) - y(top) + 2);
        if (vy + vh > MH) vh = std::max(4.0, MH - vy);
    }
    {
        const int N = pr.steps();
        // Centered, playing: the frame goes along with the step played as the grid does (smooth scrolling); in
        // a Song the timeline moves under it instead.
        const double frac = w_.fixedPlayhead() && w_.patStep_ >= 0 ? w_.playFrac_ : 0;
        const double rx = x(L.curStart + w_.ses().viewStart + frac) + 1,
                     rw = std::max(4.0, sw * std::min(w_.grid_.cols(), std::max(N, w_.grid_.cols())) - 2);
        // Monochrome (Indus, 05/12/2026 16:16, his pick C; the earlier white frame edged in black before): the
        // 2 px frame dotted in black and white as GEM's rubber band, 2 px dashes running diagonally, seen on the black
        // notes as on the grey.
        const bool mono = !gemui::falconLook() && !gemui::prototypeLook();
        const auto side = [&](double fx, double fy, double fw, double fh) {
            if (!mono) {
                fillF(canvas_, fx, fy, fw, fh, kMapView);
                return;
            }
            const int x0 = int(std::lround(fx)), y0 = int(std::lround(fy));
            const int x1 = int(std::lround(fx + fw)), y1 = int(std::lround(fy + fh));
            for (int py = y0; py < y1; ++py)
                for (int px = x0; px < x1; ++px)
                    fillF(canvas_, px, py, 1, 1, (px + py) % 4 >= 2 ? colors::kBlack : colors::kWhite);
        };
        side(rx - 1, vy - 1, rw + 2, 2);
        side(rx - 1, vy + vh - 1, rw + 2, 2);
        side(rx - 1, vy + 1, 2, vh - 2);
        side(rx + rw - 1, vy + 1, 2, vh - 2);
    }
    const int ls = w_.patStep_;  // playhead: the pattern's step, whatever the focused track's own length
    if (ls >= 0) {
        const double px = x(L.curStart + ls + (w_.fixedPlayhead() ? w_.playFrac_ : 0)), pw = std::max(1.0, bw);
        // Monochrome: in negative, the notes under it white, the white black (Indus, 23/12/2026 10:30, « les
        // parties des notes sous le curseur de position de l'overview devraient être en négatif »); black before.
        // Color: green over them.
        if (!gemui::falconLook() && !gemui::prototypeLook()) invertF(canvas_, px, 0, pw, H);
        else fillF(canvas_, px, 0, pw, H, playInk());
    }
    const Rect b = bounds();
    p.frame(b, 2, colors::kBlack);
    canvas_.blit(p, {b.x + 2, b.y + 2, b.w - 4, b.h - 4});
}

// Right click: the overview's menu; left: the view jumps there.
void SeqOverview::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Right) {
        menu(e.pos);
        return;
    }
    jump(e.pos);
}

void SeqOverview::menu(gemui::Point pt) {
    // In Song mode: the patterns from the current one on, 256 steps across, or the whole Song.
    std::vector<gemui::MenuItem> items(2);
    items[0].label = "From the current pattern";
    items[0].pick = [this] {
        w_.ses().overviewSong = false;
        repaint();
    };
    items[1].label = "Whole Song";
    items[1].pick = [this] {
        w_.ses().overviewSong = true;
        repaint();
    };
    if (!w_.st().global.songMode || w_.proj().song.empty())
        for (gemui::MenuItem& it : items) {
            it.disabled = true;
            it.why = "Song mode off: the overview shows the current pattern";
        }
    w_.popupAt({pt.x, pt.y, 1, 1}, std::move(items), w_.ses().overviewSong ? 1 : 0);
}
void SeqOverview::mouseDrag(const gemui::MouseEvent& e) { jump(e.pos); }

void SeqOverview::jump(gemui::Point pt) {
    // Click or drag: the view centres on the point (step, and pitch for a melodic track).
    const Rect r = bounds();
    const double f = double(pt.x - r.x) / std::max(1, r.w);
    EditorSession& s = w_.ses();
    const Layout L = layout();  // in Song mode, the steps of the current pattern
    const int want = int(std::lround(f * L.span - w_.grid_.cols() / 2.0 + L.origin)) - L.curStart;
    const auto [lo, hi] = w_.viewRange();
    s.viewStart = std::clamp(want, lo, hi);
    if (!w_.drum()) {
        bool anyD = false;
        for (int t = 0; t < w_.m_.voices(); ++t) {
            const int g = int(plugin::effectiveGenerator(w_.m_.values_, t));
            anyD = anyD || g == int(ymengine::Generator::Digidrum) || g == int(ymengine::Generator::Chipdrum);
        }
        const double mh2 = std::max(1, r.h) - (anyD ? kMapDrum : 0);
        const double fy = std::clamp((pt.y - r.y) / mh2, 0.0, 1.0);
        const double note = ymseq::kMapHigh - fy * (ymseq::kMapHigh - ymseq::kPlayLow);
        // The rows centred on the note: the bottom row 6 semitones below it with 13 rows (bounds of the view's scroll
        // bar).
        s.viewAbsBase = std::clamp(int(std::lround(note)) - (w_.grid().noteRows() - 1) / 2, ymseq::kPlayLow, 108);
    }
    w_.refresh();
}

}  // namespace stym::pluginui
