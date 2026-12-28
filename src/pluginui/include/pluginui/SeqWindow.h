// STYM2149 — pluginui: Piano Roll window (#seqWin of the prototype) and its grid (#seqgrid)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The window edits the current channel's track in the current pattern (ymseq::Project of the non-automatable state):
// tools and clipboard, length, tempo, gate, swing, scale, time signature, resolution, input note value and chord,
// 64-column grid, view transposition (a scroll bar at the window's right edge), transport, banks and
// patterns. Behaviours taken from the prototype's functions
// named in the comments (buildSeqGrid, refreshSeqGrid, markStep, grid gestures, row menus, transport, banks).
// Positions and sizes: the prototype's CSS boxes at 100 % (window at 36, 96).
//
// The editing state specific to the screen (tool, view, cursor, clipboard, undo) is kept by the host
// (EditorSession); the selections live only as long as the plugin window.
#pragma once
#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "gemui/Scroll.h"
#include "plugincore/State.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/Layout.h"
#include "pluginui/OrderColumn.h"
#include "pluginui/Session.h"
#include "pluginui/ToolBar.h"
#include "pluginui/KeysPanel.h"
#include "pluginui/MixerWindow.h"
#include "pluginui/Widgets.h"
#include "ymseq/Edit.h"

namespace stym::pluginui {

class MainWindow;
class SeqWindow;

// Control rows of the grid, in DOM order (buildSeqGrid); INS and CMD before SRC. The rows of
// the eleventh and twelfth DAW tests come after them in the enumeration (stable values: blocks, clipboards) and take
// their place on screen through kSeqLaneOrder: VIB (Vxx, item 132), BPM (item 133; the row of the
// pattern, item 150), ENV (Exx and Rxx, items 138 and 146), DLY (Dxx, item 139), the Note
// Cut row CUT (Cxx, item 140; the Cut flag of the prototype stays hidden), LFO (Lxx, item 142), MOD
// (Mxx, item 143), SMP (Oxx, item 152), TUN (Fxx, item 153) and TIK (Sxx, out of the CMD row).
// ARP holds Jxx (item 144). FX (Ixx, the Insert of the track) and SND (Wxx, its Send) from a step on
// (Indus, 03/11/2026 20:28-20:33).
enum class SeqLane : uint8_t {
    Slt, Oct, Ton, Ins, Cmd, Mix, Fx, Afl, Tie, Cut, Slide, Slc, Gat, Pnr, Rtg, Cnd, Vol, Vib, Bpm, Env, Dly, NoteCut,
    Lfo, Mod, Smp, Tun, Tik, Insert, Send
};
inline constexpr int kSeqLanes = 29;
// Order on screen, by what the rows do to the note (thirteenth DAW test, item 166): its pitch (OCT, TON, TUN);
// its sound (INS, GEN, then SRC, ENV and SMP, which GEN decides); its modulations (ARP, VIB, LFO, MOD); its slide
// (SLD, CRV); its timing in the step (CND, DLY, RTG, GAT, HLD, CUT); the other commands (CMD); its place in the mix
// (PAN, SND, FX, VOL: the order of the Mixer's Pan, Send and Insert); then the cadence: TIK, the ticks of a
// line, and BPM, shared by the tracks, under it behind a separator (item 150).
inline constexpr std::array<SeqLane, kSeqLanes> kSeqLaneOrder = {
    SeqLane::Slt,     SeqLane::Oct, SeqLane::Ton, SeqLane::Tun,  SeqLane::Ins,    SeqLane::Fx,  SeqLane::Mix,
    SeqLane::Env,     SeqLane::Smp, SeqLane::Afl, SeqLane::Vib,  SeqLane::Lfo,    SeqLane::Mod, SeqLane::Slide,
    SeqLane::Slc,     SeqLane::Cnd, SeqLane::Dly, SeqLane::Rtg,  SeqLane::Gat,    SeqLane::Tie, SeqLane::Cut,
    SeqLane::NoteCut, SeqLane::Cmd, SeqLane::Pnr, SeqLane::Send, SeqLane::Insert, SeqLane::Vol, SeqLane::Tik,
    SeqLane::Bpm};
// Model row carried by a control row.
ymseq::Row laneRow(SeqLane l) noexcept;
// Name of a control row in words, in English ("Digidrum slot"), for the menus that give it after its short name.
const char* laneLongName(SeqLane l) noexcept;
// TUN: cents typed and shown, two digits and a sign in the cell (the engine takes ±100).
inline constexpr int kFineShown = 99;
// Why Off of the track's Source and of the SRC row is greyed out or crossed off a SID Voice.
inline constexpr const char* kSrcOffWhy =
    "Off: only a SID Voice plays without square and noise (the volume wave of its timer)";

// Track and pattern a step popup, a cell menu or a grid gesture was opened on (SeqWindow::stepTarget): it writes only
// while they are still the current ones (Song playback, focus automation, a state read again or an undo of another
// pattern can change them under it).
struct SeqStepTarget {
    int track = -1, pattern = -1;
};

// .seqgrid: 38 px label column then 64 columns of 16 px, 1 px gap on a black background, 2 px line; header of the
// step numbers (13 px, 3 px bottom rule), 13 note rows of 16 px (8 for a percussion track), 4 px separator, control
// rows of 13 px and VOL of 44 px. The gaps between the columns and between the rows are 2 px (Indus, 26/10/2026).
class SeqGrid : public gemui::Widget {
public:
    static constexpr int kCols = 64;  // NCOLS, at zoom ×1
    // Zoom (Indus, 12/11/2026 19:54): ×1, ×½ or ×¼, 64, 128 or 256 columns in the same width.
    static constexpr int kMaxCols = 4 * kCols;
    // The cache holds more columns than shown: those that fill the rest of the span at the right, beyond the last
    // whole step or the 256 columns, and the one smooth scrolling brings in (Indus, 20/11/2026 16:14 and 16:32,
    // a black band there, in Centered and after a change of size). Twice kMaxCols: a span up to twice the
    // widest that 256 columns need.
    static constexpr int kBuiltCols = 2 * kMaxCols + 1;
    static constexpr int kRows = 13;  // note rows, control rows shown
    // Note rows at most, the control rows folded (Indus, 02/11/2026 15:06-15:30): the room of the hidden rows
    // goes to more note rows, the window keeping its height.
    // Every note the grid scrolls through, B0 to C9, on a desktop tall enough (Indus, 24/12/2026 07:55, at 50 %,
    // full, as many rows as at 75 %; 64 before, 32 before the window could grow).
    static constexpr int kMaxRows = 108 - ymseq::kPlayLow + 1;
    // Note rows at least on a desktop too low for kRows with what is shown under them (zoomed 125 % to 200 %, the
    // keyboard on; Indus, 24/12/2026 07:45-07:51): the window fits, the rows scroll.
    static constexpr int kMinRows = 4;
    static constexpr int kFoldH = 14;  // the "-" at the top of the VOL row's name
    static constexpr int kBorder = 2, kGap = 2, kLabelW = 38, kCellW = 16;
    static constexpr int kHeaderH = 13, kNoteH = 16, kSepH = 4, kLaneH = 13, kVolH = 44;
    static constexpr int kWidth = 2 * kBorder + kLabelW + kCols * (kCellW + kGap);  // 1194

    // The grid of window `win`: it reads the project and the session through it and writes only through its edit
    // helpers (editLane, edit, pushUndo), on the message thread.
    explicit SeqGrid(SeqWindow& win) : w_(win) {}

    // Height according to the rows shown.
    int naturalHeight() const;
    // Note rows shown (kRows, more with the control rows folded on a melodic track).
    int noteRows() const noexcept { return noteRows_; }
    // A taller window: the pixels it adds to the grid, more note rows on a melodic track (refresh); the
    // pixels those rows take. Below 0, fewer rows than kRows, down to kMinRows, on a desktop too low.
    void setExtraHeight(int px) noexcept { extraPx_ = px; }
    int extraUsed() const noexcept { return extraUsed_; }
    int extraHeight() const noexcept { return extraPx_; }
    // The pixels that extraHeight(px) would take, with the rows shown now.
    int extraUsedFor(int px) const noexcept;
    // Cell size (Indus, 14/11/2026 09:33): the width of a note cell at ×1, kCellW (Normal), 24 (Large) or 32
    // (Huge); the columns shown, the room of the window divided by it.
    void setCellWidth(int px) noexcept { cellW_ = std::max(kCellW, px); }
    int cellWidth() const noexcept { return cellW_; }
    int columns() const noexcept { return cols(); }
    // The room of the columns, from the label column to the right border (64 × 18 px in a window of its minimum
    // width, more in a wider one): more columns there.
    int span() const noexcept {
        return std::max(kCols * (kCellW + kGap), bounds().w - 2 * kBorder - kLabelW - orderW_);
    }
    // The order column left of the keyboard: orderW px left for it, the columns after it.
    void setOrderWidth(int px) noexcept { orderW_ = std::max(0, px); }
    int orderWidth() const noexcept { return orderW_; }
    // The control rows above VOL folded, in their place the CTL row; one of them holds a value on the pattern.
    bool folded() const noexcept { return fold_; }
    bool foldedData() const noexcept { return foldData_; }
    // Top of the first and bottom of the last note row (fitTrSlider), from the top of the grid; empty when the first
    // row is hidden (percussion).
    std::optional<std::pair<int, int>> noteSpan() const;

    // Playhead (markStep, -1: none).
    void markStep(int step);
    // Smooth scrolling in Centered between two steps, nothing else changed: the cells move left by the pixels
    // the position went past since `fracBefore`, as a copy of what is drawn (Desktop::scrollArea); the fixed band and
    // the strip of it the cells carried along are painted again. False (nothing done) for a move of an odd number of
    // pixels with dead cells shown (their dither would not match), or when the cells cannot be copied.
    bool scrollCells(double fracBefore);
    int playStep() const noexcept { return playStep_; }
    // Column c as drawn (tests): its step number (or the name of the pattern starting there), the change of pattern
    // of a Song played Centered, a note at note row r.
    const std::string& stepText(int c) const { return stepNums_[size_t(c)].text; }
    bool seamAt(int c) const { return stepNums_[size_t(c)].seam; }
    bool noteAt(int c, int r) const { return cells_[size_t(c)][size_t(r)].on; }
    bool deadAt(int c, int r) const { return cells_[size_t(c)][size_t(r)].dead; }  // tests
    bool ghostAt(int c, int r) const { return cells_[size_t(c)][size_t(r)].ghost; }  // Ghost on (tests)
    bool heldAt(int c, int r) const { return cells_[size_t(c)][size_t(r)].held; }  // a note held over it (tests)
    bool noteEndAt(int c, int r) const { return cells_[size_t(c)][size_t(r)].nend; }  // a note's last step (tests)
    // Columns where relative row off shows a note of the host (tests).
    int hostCols(int off) const noexcept {
        const int r = rowOf(off);
        int n = 0;
        for (int c = 0; r >= 0 && c < paintCols(); ++c) n += cells_[size_t(c)][size_t(r)].host ? 1 : 0;
        return n;
    }
    bool outOfLoopAt(int c) const { return stepNums_[size_t(c)].outLoop; }  // shaded before the loop start
    // The chord name drawn above column c, the label of note row r, its relative row.
    const std::string& chordText(int c) const { return chordNames_[size_t(c)]; }
    const std::string& rowLabel(int r) const { return noteLabels_[size_t(r)]; }
    int offOfRow(int r) const noexcept { return rowOff(r); }
    // Every note of the track at relative row `off` picked (double click on the keyboard column).
    void selectPitch(int off);
    // Reads the state again (ghosts included).
    void refresh();
    // P3: in Session, the start (end false: the phase) and the end of the clip's loop drawn in the step
    // numbers' row, a drag moving them; their x on the desktop, -1 when not shown.
    int loopEdgeX(bool end) const;

    // Selections.
    // Three kinds: the box (rect_, steps x note rows), the block of steps (selA_ to selB_, every row or one control
    // row) and the notes picked one by one with Shift (noteSel_). Steps are absolute, rows relative (rowOff).
    bool hasRect() const noexcept { return rect_.has_value(); }
    bool hasBlock() const noexcept { return selA_ >= 0; }
    void clearRect();
    void clearBlock();
    void clearNoteSel();
    void clearSelections();
    ymseq::RectBounds rectBounds() const;
    const std::vector<ymseq::SelKey>& noteSel() const noexcept { return noteSel_; }
    void setNoteSel(std::vector<ymseq::SelKey> keys);
    void setBlock(int a, int b);
    int blockLo() const noexcept { return std::min(selA_, selB_); }
    int blockHi() const noexcept { return std::max(selA_, selB_); }
    std::optional<SeqLane> blockRow() const noexcept { return selRow_; }
    // Alt held: scissors on the notes (setCutCursor).
    void setAlt(bool alt);

    // Rectangle of a note cell (visual row 0-12) or of a control cell, in desktop coordinates; empty if the row is
    // hidden.
    gemui::Rect noteRect(int col, int row) const;
    gemui::Rect laneRect(int col, SeqLane lane) const;
    // Text of a control cell (shown column).
    const std::string& laneText(int col, SeqLane lane) const { return lanes_[size_t(lane)][size_t(col)].text; }
    // Control cell greyed and crossed: its value cannot act there (item 145).
    bool laneCrossed(int col, SeqLane lane) const { return lanes_[size_t(lane)][size_t(col)].nope; }
    bool laneBlocked(int col, SeqLane lane) const { return lanes_[size_t(lane)][size_t(col)].blocked; }
    bool laneDot(int col, SeqLane lane) const { return lanes_[size_t(lane)][size_t(col)].dot; }  // own effects

    // gemui::Widget overrides: painting, the mouse gestures (state machine at the top of SeqGrid.cpp), the pointer
    // shape of each zone and the tooltips.
    void paint(gemui::Painter& p) override;
    // Opaque: paint() first fills its whole box, so the window's face under it is not painted.
    bool covers(const gemui::Rect& r) const noexcept override { return bounds().intersect(r) == r; }
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    void mouseDoubleClick(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;
    std::string tipAt(gemui::Point p) const override;

private:
    void paintCtrlFrame(gemui::Painter& p) const;  // the steps and notes the pads cover
    friend class SeqWindow;
    friend class SeqOverview;  // the columns shown at the zoom

    // What the mouse hits.
    struct Hit {
        // Fold: the "-" at the top of the VOL row's name, or the name of the CTL row; Summary: a cell of the CTL row.
        enum class Kind : uint8_t { None, Corner, Step, NoteLabel, LaneLabel, Note, Lane, Fold, Summary } kind = Kind::None;
        int col = -1;    // shown column (0-63)
        int row = -1;    // visual note row (0 at the top)
        SeqLane lane = SeqLane::Vol;
        gemui::Rect r;   // cell hit
        bool cell() const noexcept { return kind == Kind::Note || kind == Kind::Lane; }
        bool operator==(const Hit& o) const noexcept {
            return kind == o.kind && col == o.col && row == o.row && lane == o.lane;
        }
    };
    // What lies under point p (desktop coordinates).
    Hit hitAt(gemui::Point p) const;

    // Rows shown, from top to bottom.
    struct RowBox {
        enum class Kind : uint8_t { Header, Note, Sep, Lane, Summary } kind;  // Summary: CTL
        int index;     // visual note row (0-12) or SeqLane
        int y, h;      // from the top of the grid (line included)
    };
    std::vector<RowBox> rows() const;
    int zoom() const noexcept;  // 1, 2 or 4 columns where ×1 has one
    // A wider window shows more columns of the same width (Indus, 14/11/2026 09:28): as many steps of
    // ×1 as the span holds (64 at the minimum width with Normal cells), times the zoom, 256 at most (ymseq::kSteps).
    // The width of a step of ×1 is the cell size chosen (Cell size) and its gap.
    int cols() const noexcept {
        return std::min(kMaxCols, std::max(1, span() / (cellW_ + kGap)) * zoom());
    }
    // The width that the columns take (the rest of the span, under one step, stays empty at the right).
    int colsW() const noexcept { return cols() * (cellW_ + kGap) / zoom(); }
    // Gap between two columns: 1 px at x1/4, kGap otherwise. colX: left edge of shown column col, in desktop
    // coordinates (shift_ applied while smooth scrolling).
    int gapW() const noexcept { return zoom() == 4 ? 1 : kGap; }
    int colX(int col) const noexcept {
        return bounds().x + kBorder + kLabelW + orderW_ + kGap + col * (cellW_ + kGap) / zoom() - shift_;
    }
    // Smooth scrolling, Centered while playing (Indus, 15/11/2026 23:04): the columns painted shift_ px to
    // the left, how far the step played has gone; one column more at the right to fill the gap it leaves.
    int paintCols() const noexcept;
    // The columns refresh() fills: one more than shown, the one smooth scrolling brings in.
    int builtCols() const noexcept;
    // Width drawn for column col: up to the next column, less the gap (the columns of x1/2 and x1/4 may differ by
    // 1 px).
    int cellW(int col) const noexcept { return colX(col + 1) - colX(col) - gapW(); }
    // Relative row (off) of a visual row; with Fold, the rows shown skip the others.
    int rowOff(int r) const noexcept {
        return r >= 0 && r < noteRows_ ? offs_[size_t(r)] : viewSemi_ + noteRows_ - 1 - r;
    }
    // Visual row of a relative row, -1 when it is not shown.
    int rowOf(int off) const noexcept;

    // Classes of a cell (refreshSeqGrid), read again at each refresh. Note cell: on (.onc) a note starts here; held a
    // held note covers it; nend its last step; rz resize pointer; mute chord voice not played (checkerboard); psel note
    // picked with Shift (black outline); offsc row out of the scale; sel in the block or the box; cur edit cursor; qtr
    // beat; bar first step of a bar; dead beyond the track's length; nope below B0 (hatched); ghost, gstart, gend: a
    // note of another track at this pitch, its first and last step.
    struct NoteCell {
        bool on = false, held = false, nend = false, rz = false, mute = false, psel = false, offsc = false,
             sel = false, cur = false, qtr = false, bar = false, dead = false, nope = false;
        bool ghost = false, gstart = false, gend = false;
        bool gmute = false;  // the ghost's track is not heard (its M, or the S of others): paler
        bool host = false, hstart = false, hend = false;  // a note the host plays there, its first, last step
        // Step of a note the selection box takes, its first and its last step: one green frame round the whole note.
        bool boxed = false, boxFirst = false, boxLast = false;
        // The edit cursor on a note (Indus, 22/12/2026 04:47): one frame round the whole note, its first and
        // last step.
        bool curSpan = false, curFirst = false, curLast = false;
        int octave = 0;  // digit shown on a note (octOf)
    };
    // Control cell: its short text, on (toggle row set), dim (CRV value with no slide running at that step).
    struct LaneCell {
        std::string text;
        bool on = false, dim = false, sel = false, qtr = false, dead = false;
        bool nope = false;  // a value that cannot act there: greyed and crossed (twelfth DAW test, item 145)
        // Empty, and nothing written there could act (thirteenth DAW test, item 165): crossed, a click opens
        // nothing.
        bool blocked = false;
        bool dot = false;  // FX and SND: the cell has effects of its own
        std::string why;   // nope or blocked: why (SeqWindow::cantAct of the cell's own pattern and step)
    };
    struct StepNum {
        std::string text;
        bool qtr = false, bar = false;
        bool seam = false;  // a pattern of the Song starts at this step: text holds its name
        bool outLoop = false;  // in Session, a step before the clip's loop start: not played
    };
    // Fills ghosts_ from the other melodic tracks of the pattern (Ghost button); `sides`: refresh's songSides (the
    // Song's layout made once, optimisation review 27/11/2026, OU9), a SeqWindow::SongSides. A template only because
    // SeqWindow is declared after this class; defined and used in SeqGrid.cpp alone.
    template <class Sides>
    void buildGhosts(const ymseq::LaneEditor& ed, const Sides& sides);
    // Painting helpers of paint(): a note cell, a control cell (play: in the playhead's column), the step-number
    // header and a row label (dis: greyed).
    void paintNoteCell(gemui::Painter& p, const gemui::Rect& r, const NoteCell& c, bool play) const;
    void paintLaneCell(gemui::Painter& p, const gemui::Rect& r, SeqLane lane, int col, bool play) const;
    void paintHeader(gemui::Painter& p, const RowBox& b) const;
    void paintLabel(gemui::Painter& p, const gemui::Rect& r, const std::string& text, bool dis) const;

    // Gestures (pointerdown, pointerover, pointerup, contextmenu of #seqgrid).
    void press(const Hit& h, const gemui::MouseEvent& e);
    void pressLane(const Hit& h, int c, const gemui::MouseEvent& e);
    void pressNote(const Hit& h, int c, const gemui::MouseEvent& e);
    void over(const Hit& h, gemui::Point pos);
    void release();
    void contextMenu(const Hit& h);
    void noteMenu(const Hit& h, int c, int s, int off);
    void rectMenu(const Hit& h);
    void blockMenu(const Hit& h, int c);
    void laneLabelMenu(const Hit& h);
    void laneMenu(const Hit& h, int c);
    void insMenu(const Hit& h, int c);  // INS row: the track's sound or an instrument of the project
    void envMenu(const Hit& h, int c);  // ENV row: the shape and the restart of the envelope
    void modMenu(const Hit& h, int c);  // MOD row with pitch tables in the bank: No change, On, Off, the tables
    // Right click on a toggle or value row: its value back to the default (VOL 15, CMD every command, BPM none).
    void resetFlag(SeqLane lane, int c);
    // VOL value 0-15 from the pointer's height y in VOL cell r (top 15, bottom 0).
    int volAt(const gemui::Rect& r, int y) const noexcept;
    // Edge of a note or chord voice under the pointer, Move and Draw tools (twelfth DAW test, item 141): the outer
    // 40 % of its first step (its start, when it lasts more than one step) or of its last step (its end).
    struct Edge {
        int from, len, voice;  // voice: 0 = root, 2..6 = chord voice
        bool left;
    };
    std::optional<Edge> edgeAt(const Hit& h, gemui::Point p) const;
    // Note of the selection box or of the picked notes at step c, row off (Move and Draw tools): a drag from it moves
    // the whole selection (item 147).
    bool selectedAt(int c, int off) const;

    SeqWindow& w_;
    int playStep_ = -1;
    bool centeredDrawn_ = false;  // markStep: the Centered playhead at the last step drawn

    // Cache of refresh().
    bool drum_ = false;
    int viewSemi_ = 0;
    int noteRows_ = kRows;
    std::array<int, kMaxRows> offs_{};  // relative row of each visual row (rowOff)
    int extraPx_ = 0, extraUsed_ = 0, freed_ = 0;
    int cellW_ = kCellW;
    int orderW_ = 0;  // the order column's room
    mutable int shift_ = 0;  // smooth-scroll offset in px, set only while painting
    bool fold_ = false, foldData_ = false;
    std::vector<SeqLane> folded_;                 // the rows folded away
    std::array<std::string, kBuiltCols> foldSum_{};  // CTL: names of the folded rows holding a value, per column
    std::array<bool, kMaxRows> rowShown_{};
    std::array<bool, kSeqLanes> laneShown_{};
    // On the heap: 4 × 64 columns and those beyond them.
    std::vector<std::array<NoteCell, kMaxRows>> cells_ = std::vector<std::array<NoteCell, kMaxRows>>(kBuiltCols);
    std::vector<std::array<LaneCell, kBuiltCols>> lanes_ = std::vector<std::array<LaneCell, kBuiltCols>>(kSeqLanes);
    std::array<int, kBuiltCols> vol_{};  // the level in force on the step: its own, or its note's on a held step
    // A held step where no VOL is set (Indus, 03/12/2026: « les niveaux de volume s'ajustent ou bien sont
    // désactivés jusque la note/note off suivante. Un niveau se réactive à une modification »): its bar greyed.
    std::array<bool, kBuiltCols> volHeld_{};
    std::array<int, kBuiltCols> volTo_{};  // Gxx: VOL of the next step that the step glides to, -1: no glide
    std::array<StepNum, kBuiltCols> stepNums_{};
    std::array<std::string, kBuiltCols> chordNames_{};  // name of the chord starting at each shown column
    std::array<std::string, kMaxRows> noteLabels_{};
    std::array<bool, kMaxRows> labelDis_{};
    // Ghosts: notes of the other melodic tracks at the same pitch (buildGhostIndex), per shown cell.
    struct Ghost {
        bool on = false, start = false, end = false;
        int8_t track = -1;  // the track it comes from (Alt+click opens it)
    };
    bool heard(int track) const;  // not muted, and soloed when some track is
    std::vector<std::array<Ghost, kMaxRows>> ghosts_ = std::vector<std::array<Ghost, kMaxRows>>(kBuiltCols);

    // Selections (selA, selB, selRow, rectSel, noteSel) and gestures in progress (moving, sizing, paint, rightSel); the
    // gesture state machine is described at the top of SeqGrid.cpp. Steps are absolute, rows relative (rowOff).
    int selA_ = -1, selB_ = -1;      // block of steps: first step pressed and step reached (-1: no block)
    std::optional<SeqLane> selRow_;  // block limited to one control row; none: every row
    int selDrag_ = 0;                // drag in progress: 0 none, 1 block of steps, 2 box
    struct RectSel {
        int a, b, r1, r2;  // box: steps and rows of its first corner (a, r1) and of its moving corner (b, r2)
    };
    std::optional<RectSel> rect_;
    std::vector<ymseq::SelKey> noteSel_;  // notes picked one by one with Shift (start step and voice)
    // Box started by the right button or the Select tool: its first cell; moved once the pointer has left it.
    struct RightSel {
        int from, row;
        bool moved = false;
    };
    std::optional<RightSel> rightSel_;
    // Ctrl + drag: the notes as they were at the press, written back in their place when the drag moved
    // them, so that the drag copies them.
    std::vector<ymseq::RectNote> copyOrig_;
    bool erasedByRight_ = false;  // the right button erased or drew a box: no context menu on its release
    // Edge of a note or chord voice being dragged: start step, row, length, voice (0: root), left: its start rather
    // than its end.
    struct Sizing {
        int from, row, len, voice = 0;
        bool left = false;
        bool moved = false;  // the pointer left the step pressed
    };
    std::optional<Sizing> sizing_;
    struct GroupMove {
        int col, row;  // step and row pressed
        int ds = 0, dr = 0;  // move already made
        bool moved = false;  // the pointer left the step pressed
    };
    std::optional<GroupMove> group_;
    std::optional<ymseq::LaneEditor::Moving> moving_;  // note or chord voice grabbed (moved: the drag has begun)
    // Painting continued by the drag: erase, VOL from the pointer's height, notes (from, row: the last note written,
    // that a drag to its right lengthens), or a toggle row set to val.
    struct Paint {
        bool erase = false, vol = false, note = false;
        std::optional<SeqLane> flag;
        int val = 0, from = 0, row = 0;
        static Paint erasing() {
            Paint p;
            p.erase = true;
            return p;
        }
        static Paint volume() {
            Paint p;
            p.vol = true;
            return p;
        }
        static Paint flagged(SeqLane lane, int val) {
            Paint p;
            p.flag = lane;
            p.val = val;
            return p;
        }
        static Paint notes(int from, int row) {
            Paint p;
            p.note = true;
            p.from = from;
            p.row = row;
            return p;
        }
    };
    std::optional<Paint> paint_;
    bool drawing_ = false;  // pencil stroke in progress (pencil cursor everywhere)
    bool alt_ = false;      // Alt held: scissors
    Hit last_;              // cell hovered during the gesture (pointerover comes only on entering)
    bool pressed_ = false;
    // Alt + drag on VOL, PAN, GAT, TON, OCT or RTG: a straight line from the step pressed to the step released.
    struct Ramp {
        SeqLane lane;
        int from = 0, vol = 15;
    };
    std::optional<Ramp> ramp_;
    // End of an Alt + drag: writes the straight line from ramp_->from to the step under h.
    void endRamp(const Hit& h, gemui::Point pos);
    SeqStepTarget pressAt_;  // track and pattern of the press: the gesture ends if either changes under it
    gemui::MouseButton button_ = gemui::MouseButton::Left;
    int selTrack_ = -1;     // track of noteSel_ and rect_
    // P3: the loop's start (1) or end (2) dragged in the step numbers' row, 0 none; the step boundary nearest
    // to x (absolute), and whether p lies in that row.
    int loopDrag_ = 0;
    int boundaryAt(int x) const noexcept;
    bool inHeader(gemui::Point p) const noexcept;
};

// canvas#overMap: the whole pattern (256 steps, B0 to C9), one line per note, current channel in black, the others in
// grey, percussion band, blue frame of the view, playhead; a click or a drag moves the view.
class SeqOverview : public gemui::Widget {
public:
    static constexpr int kCanvasW = SeqGrid::kWidth - 4, kCanvasH = 104;  // 38 + 64 × 18, inside a 2 px line
    // Reads the project and the view through `win` (the Piano Roll window that holds it).
    explicit SeqOverview(SeqWindow& win) : w_(win) {}
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    gemui::Pointer pointer() const noexcept override { return gemui::Pointer::Crosshair; }

    // In Song mode (Indus, 13/11/2026 11:02-11:03): the patterns of the Song one after the other, the current
    // one first and those after it as far as the overview goes; with Centered while it plays, the playhead in the
    // middle and the Song scrolling under it. `start`: step of the Song timeline at a segment's first step.
    struct Segment {
        int pat = -1;  // -1: a Rest or Note-off of the Song (no notes)
        int start = 0, len = 0;
        bool current = false;  // the pattern edited and played (the view and the playhead are in it)
        int written = 0;       // its first step on the Song as written: the curves' time line (Driver)
    };
    struct Layout {
        std::vector<Segment> segs;
        // Step of the timeline at the overview's left edge; with the Centered playhead, how far the step played has
        // gone too, so that the overview scrolls as smoothly as the grid (Indus, 20/11/2026 16:46).
        double origin = 0;
        int curStart = 0;  // step of the timeline where the current pattern starts
        int span = 256;  // steps across the overview: 256, or the whole Song
    };
    // Segments drawn: the current pattern alone (256 steps) outside Song mode, the Song's patterns in Song mode.
    Layout layout() const;

private:
    // Click or drag: the view centres on point p (its step, and its pitch on a melodic track).
    void jump(gemui::Point p);
    void menu(gemui::Point p);  // right click: from the current pattern, or the whole Song
    SeqWindow& w_;
    Canvas canvas_{kCanvasW, kCanvasH};
};

// The Piano Roll window, a member of MainWindow that lives as long as the editor (message thread only). It also
// holds the undo entry points of the whole editor (undo, redo, applyUndo).
class SeqWindow : public gemui::FloatWindow, public OrderHost {
public:
    // Settings > Sequencer playhead Fixed (Indus, 13/11/2026): while it plays with Follow, the playhead stays
    // in the middle of the grid, which scrolls under it; before step 1 and after the last, empty columns.
    bool fixedPlayhead() const;
    // Follow without the fixed playhead, while playing: the view goes page by page (the controller's grid too).
    bool pagedPlayhead() const;

    // While a Song plays (Indus, 14/11/2026 01:49-01:51): the pattern played before the current one and the
    // one played after it, shown beyond its edges by the grid and the Tracker with Centered, so that playback scrolls
    // on without a gap; -1 for none (before the Song's first pattern, after its last, a Rest or a Note-off).
    // When the window is wider than those three (Indus, 21/11/2026 03:24 and 03:53): all the entries of the
    // Song before and after it, nearest first, as the overview lays them out (its Loop entries left out); a Rest or a
    // Note-off as pattern -1 for its length.
    using Side = SongSide;  // Session.h: the grid's lines read them too (O2)
    using SongSides = pluginui::SongSides;
    SongSides songSides() const;
    // Paged while a Song plays (Indus, 02/12/2026 11:07): past the current pattern's last step, the grid and the
    // Tracker show the patterns that follow it, as the overview does; nothing before it, a page starting at step 1.
    bool pagedAhead() const;
    // The patterns beside the current one that the grid and the Tracker show: songSides Centered, its patterns after
    // the current one Paged, none otherwise.
    SongSides viewSides() const;
    bool toolbarShown() const;  // the Toolbar check box
    ToolBar& toolbar() noexcept { return toolbar_; }  // tests
    // The focused track's lanes the grid shows: the current pattern's, and Centered in a Song those of the patterns
    // beside it.
    std::vector<const ymseq::Lane*> shownLanes() const;
    // The BPM rows the grid shows, the same way.
    std::vector<const ymseq::Pattern*> shownPatterns() const;
    // #seqWin: top 96, 112 + 64 × 17 px wide; 64 px wider with the 2 px gaps of the grid, so 4 px from the
    // left of the desktop instead of 36.
    // Wider by the bar on the right edge, as thick as the title bar's boxes.
    static constexpr int kEdgeBar = gemui::TitleBar::kBox;  // the window's scroll bars
    static constexpr int kX = 4, kY = 96, kW = SeqGrid::kWidth + 70 + kEdgeBar;

    // Builds every control and wires it; nothing is shown before show().
    explicit SeqWindow(MainWindow& main);

    // Resizable (Indus, 14/11/2026 00:30): wider, the grid shows more columns of the same width;
    // taller, a melodic track shows more note rows. Never smaller than its size before (kW, the height its rows give),
    // the size kept in the preferences ("seqSize": the width and the height added).
    int minWidth() const override { return kW + orderRoom(); }

    // The order column at the left of the note grid (Indus, 04/12/2026 04:31-04:33, « Pas à gauche du clavier
    // mais à gauche de la grille de notes », « On peut y mettre la partie Session avec la bascule Song/Session comme
    // dans le tracker »): the Tracker's column (TrackerOrder), between the keyboard and the notes, the window wider by
    // it so that the grid keeps its columns. Shown as the Tracker's: Settings > Piano Roll order list (« seqOrder »),
    // with a Song, in Session, or once a view was picked from its title (« seqColumn »: Song or Session; before any
    // pick, the Session in Session mode).
    bool orderShown() const;
    int orderRoom() const { return orderShown() ? order_.width() : 0; }  // its width, 0 hidden
    TrackerOrder& order() noexcept { return order_; }  // tests
    MainWindow& orderMain() const override { return m_; }
    const ymseq::Project& orderProject() const override { return proj(); }
    int orderHeadH() const override { return kOrderHeadH; }
    int orderTitleY() const override { return 2; }
    int orderRowH() const override { return 16; }
    int orderBottomH() const override { return 0; }
    bool orderSmallFont() const override { return false; }
    bool orderSession() const override;
    void orderMenu(const gemui::Rect& at) override;
    int orderSongPos() const override { return orderPos_; }
    bool orderPlaying() const override { return playing_; }
    void jumpEntry(int i) override;
    std::vector<int> orderColumns() const override;
    int orderCursorColumn() const override { return cur(); }
    std::string orderColumnName(int t) const override;
    int minHeight() const override { return bounds().h - padH_ - std::max(0, grid_.extraUsed()); }

    // Opens the window (openSeqWin).
    void show();
    // State read again (parameters, non-automatable state).
    void refresh();
    // Sequencer engine status: playing, played step, pattern switched by the player.
    void refreshEngineStatus(const plugin::EngineStatus& t);
    // The sequencer plays, as the last engine status said.
    bool playing() const noexcept { return playing_; }
    // The frame of the pads of a grid controller: repaintGrid when it changes, showCtrlFrame scrolls the
    // steps and the notes to show it whole (not the steps while Centered follows the playback).
    void repaintGrid() { grid_.repaint(); }
    void showCtrlFrame();
    void hostChanged();  // the host's notes shown live changed: the grid built again
    // Paused: the playback held, its position kept, as the last engine status said or Pause just pressed.
    bool paused() const noexcept { return playing_ && paused_; }
    // Pause: the playback held (the notes cut) or taken up; with the internal clock only.
    void togglePause();
    bool canPause() const;  // playing on the internal clock
    bool recording() const noexcept { return rec_.on(); }  // Rec armed (a controller's script)

    // Keys of the prototype specific to the sequencer (order of its keydown handler): true = taken.
    bool clipKey(const gemui::KeyEvent& e);    // ^A ^C ^X ^V: select all, then editClip
    bool noteKey(const gemui::KeyEvent& e);    // note under the cursor: ] [ \ J
    bool rectKey(const gemui::KeyEvent& e);    // rectangular selection: arrows, Delete, Escape
    bool hasRect() const noexcept { return grid_.hasRect(); }
    void keysMod(int v) { keys_.kbd.setMod(v); }  // modulation wheel 0-127 drawn on the keys panel
    void keysBend(int v) { keys_.kbd.setBend(v); }  // pitch bend wheel -8192 to 8191 drawn there
    int keysOctave() const noexcept { return keys_.kbd.baseOctave(); }  // keys' octave (tests)
    const gemui::Button& songButton() const noexcept { return song_; }  // marked while a Song exists (tests)
    const KeysPanel& keys() const noexcept { return keys_; }
    // Cell size: 0 Normal, 1 Large, 2 Huge (preference "seqCell").
    int cellSize() const;
    void setCellSize(int size);
    bool cursorKey(const gemui::KeyEvent& e);  // ← → ↑ ↓, Enter, Delete when the window is open
    void togglePlay(int countIn = 0);          // Play / Stop (CC 82 on screen); countIn: bars before
    void noteForRec();                         // Rec waiting for the first note: playback starts
    void toggleSnap();                         // the Piano Roll's Snap (the Fire's Shift + NOTE)
    bool snapOn() const;
    // Space, Shift+Space, Ctrl+Space (Indus, 12/11/2026 18:24): playing, any of them... Space stops; otherwise
    // Space plays the pattern (song: the Song, its window in front), Shift+Space the pattern from fromStep, Ctrl+Space
    // the Song; Shift and Ctrl restart while playing.
    void playKey(bool song, int fromStep, bool restart);
    void restartSong();  // the Sequencer's Start: the Song from its first entry
    void transportStart();                     // Play from start (transportStart)
    void playFromEntry(int entry);             // the Song played from an entry, stopped or not
    // The steps shown, "1-64" (tests; the hidden label that held it is gone, the edge bar tells them).
    std::string viewSpan() const;
    void toggleRecord();                       // Rec: arming the recording starts playback
    // Loop and metronome switches of the sequencer settings (non-automatable state, no undo step).
    void toggleLoop();
    bool metronome() const { return st().global.metronome; }  // the metronome heard
    void setSongFromStart(bool start);  // Loop from of the Song and Sequencer windows
    // Its pop-up menu under `anchor` (Start, Loop point), its tip, and the width of its button (its widest choice).
    void loopFromMenu(gemui::Widget& anchor);
    static constexpr const char* kLoopFromTip =
        "Loop from: at its end the Song plays again from its Start or from its Loop point, while listening (the "
        "exports have their own; the SNDH and the replay routine keep the loop point)";
    static double loopFromWidth();
    void toggleMetro();                        // M
    // Step (Piano Roll) and Edit (Tracker), the notes played written at the cursor, on or off; Capture: the
    // notes played on the current track while the sequencer played without Rec, its last loop, written into the
    // current pattern at the steps they were played (one undo step; stopped: one step after the other, a chord on one
    // step); false when there is none.
    void toggleStepRec();
    bool capture();
    double tempo() const;  // the tempo shown (BPM)
    void pickPattern(int slot);                // 1-8: pattern of the shown bank
    void stepPattern(int by);                  // ^Up, ^Down: the previous or next pattern, its bank shown
    void pickEmptyPattern();                   // the first empty pattern after the current one
    void clonePattern();
    int songPos() const noexcept { return songPos_; }  // the Song entry played, -1 none
    bool shortcutKey(const gemui::KeyEvent& e);  // Alt+Q/A, Shift+Alt+Q/A, ^Up, ^Down
    // Piano Roll tools (Indus, 15/11/2026 20:59, « Tous »). They act on the box, the picked notes
    // or, without a selection, the whole track; one undo step each, all or nothing (a message when the notes do not
    // fit). The notes written become the picked notes when there was a selection.
    std::vector<ymseq::RectNote> scopeNotes(bool& selection) const;
    // Runs f on scopeNotes() and writes what it returns in their place: one undo step, false (nothing written) when the
    // notes do not fit.
    bool applyTool(const std::function<std::vector<ymseq::RectNote>(std::vector<ymseq::RectNote>)>& f);
    // The Tools submenu ("Tools (selection)" or "Tools (whole track)") for the menus of the grid.
    gemui::MenuItem toolsItem();
    void duplicateNotes();       // Ctrl+D: the notes copied just after themselves
    void pasteRepeated();        // the box clipboard pasted again and again from the cursor to the end of the track
    // Boxes of Tools > Fixed length and Tools > Humanize.
    void fixedLengthPrompt();
    void humanizePrompt();
    void humanize(int strength, uint32_t seed);  // VOL +- strength, DLY 0 to strength ticks, at random
    void transposeDegree(int dir);               // one degree of the scale (a semitone without one)
    // Keyboard column: a click plays the pitch of its row, whatever Audition says; the right button opens
    // the menu of the column (Audition, Fold, Chord names).
    void listenRow(int off);
    void keyboardMenu(const gemui::Rect& at);
    // Audition (preference seqAudition, on by default): the notes written, moved or picked sound.
    bool audition() const;
    // Fold: 0 every row, 1 the rows of the scale, 2 the pitches the track uses.
    int fold() const noexcept;
    void setFold(int mode);
    // Chord names above the steps (preference seqChordNames, on by default).
    bool chordNames() const;
    // The diatonic chord of degree k (0-6) of the scale written at the cursor (the Chord menu).
    void writeDegreeChord(int k);
    // The selection played in a loop (Ctrl+Space): its steps, from the first to the last; false without a
    // selection.
    bool playSelection();
    // Space with the Euclid box open (Indus, 18/11/2026 07:39): its Play/Stop instead of the sequencer's.
    bool euclidListenKey();
    void pickBank(int bank);                   // Shift+1-4: a bank of the group shown
    void showBank(int bank);                   // bank 0-31 and its last pattern (the Launch black keys)
    void moveBankGroup(int by);                // the 4 banks before (-1) or after (+1)
    // Edit > Undo and Redo of the whole editor: the history of the EditorSession holds every kind of step (pattern,
    // Song, sound, mixer...); applyUndo puts one back.
    void undo();
    void redo();
    // Edit menu: cut, copy, paste (editClip) and what they target (editCutState).
    // The selection box, the block of steps, otherwise the note under the cursor; Paste without a selection puts the
    // clipboard filled last at the cursor.
    struct CutState {
        bool cut = false, paste = false;
        std::string what;  // "Selection", "Block" or "Note"
    };
    CutState cutState() const;
    void editClip(int act);  // 0 copy, 1 cut, 2 paste
    // Edit > Select all, ^A: every note of the track in a box (a block of all the steps on a percussion track,
    // whose rows are instruments).
    void selectAll();
    // Input from the keyboard or MIDI (stepRecord, recordNote): true if the note was written.
    bool stepRecord(int note, int velocity);
    // Rec while playing: the note written at the step played (RecNote).
    void recordNote(int note, int velocity);
    // Key released: the note it recorded while playing keeps the time the key was held.
    void recordRelease(int note);
    // Alt held or released (scissors cursor).
    void setAlt(bool alt) { grid_.setAlt(alt); }

    // Rectangle of a control by the prototype's id (captures, tests); "seqTrProto": where the prototype's slider of
    // the view stood, beside the grid.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Control by the same id (tests), plus "bpmVal" and "swingVal" (values of the tempo and the swing) and
    // "seqScrollv" (steps shown by the scrolling).
    // Tap tempo: a tap at `ms` (a steady clock); from the second tap, the tempo is the mean gap of the last
    // taps (up to 8), kept within the BPM slider's range; a pause of more than 2 s starts again. Nothing while the
    // tempo comes from MIDI, the host or the ticks (the BPM slider greyed out).
    void tapTempo(double ms);
    const gemui::Widget* widgetOf(std::string_view id) const;
    const SeqOverview& overview() const noexcept { return overMap_; }  // captures, tests
    const SeqGrid& grid() const noexcept { return grid_; }
    // The step of the focused track under p on the grid (a column of the steps, its notes or its rows), -1 elsewhere:
    // where a MIDI file dropped writes its notes.
    int dropStep(gemui::Point p) const;

    // Effects of an FX (SND) cell, the step windows of TRACK FX and MASTER FX: the cell at step s of track t of
    // pattern p. newSlot: the change starts a click, a typed value or a drag; the cell then gets a new slot of the
    // project, a copy of what it plays, in one undo step of its pattern, and fn changes that slot (else the slot it
    // has). False when the cell no longer holds its Insert (Send), or no slot is left (an alert says so).
    bool editStepFx(int p, int t, int s, bool master, bool newSlot,
                    const std::function<void(ymengine::TrackFx&)>& fn);
    // The Send of an SND cell (MASTER FX of a step), 0 to 100; undo: one undo step of its pattern first.
    bool setStepSend(int p, int t, int s, int v, bool undo);
    // The Euclidean generator's window, null before its first opening (tests, captures).
    gemui::FloatWindow* euclidWindow() noexcept { return euclidWin_.get(); }
    // The project replaced (New, Load, another tab, a demo, the host's state; MainWindow calls it each time): the
    // Euclidean generator and the Polymetry window closed without their Cancel, their state of the opening forgotten,
    // and the Step Sound window and the effects windows of a cell closed with theirs.
    void projectReplaced();
    // How long step s of the Euclid's Listen lasts, as the sequencer plays it: Ticks timing (speed and
    // groove), or the tempo with the swing.
    double euclidStepMs(int s) const;

    // The Piano Roll for Session (Indus, 25/11/2026 09:17, P1 to P6). In Session while the Session window is
    // open or its clips play (Claude's choice PROPOSED): the clip edited is the current pattern on the focused track,
    // a cell of the Session grid (pattern × track); the title says « Clip A3 - Bass ».
    bool sessionMode() const;
    void sessionShown();  // the Session window opened or closed: this window and the Tracker laid out again
    bool sessionPlays() const noexcept { return sessionOn_; }  // the last status: the Session view plays
    // P1: the cell selected in the Session window edited here, while this window is open (the track focused, the
    // pattern made current without launching anything; the cells of a pattern not created yet left out).
    void sessionSelected(int track, int pattern);
    // The clip of track `track` and pattern `pattern` edited: the track focused, the pattern made current (stopped: as
    // a pick of its button; playing: in place, nothing queued nor launched). P2 then waits for the track's next clip.
    void editClip(int track, int pattern);
    // P2: while the Session view plays, the clip the focused track plays is followed (Follow on in this window or in
    // the Tracker), each time the track launches another clip; its own length and loop give the playhead
    // (EngineStatus::trackStep), shown only while the clip edited is the one that plays.
    // P3: the start (phase) and the end (own length) of the focused track's loop, by the mouse in the step numbers'
    // row: one undo step per drag (a Grid step of the polymetry); 0 for the end: the pattern's length.
    // In the Session view the start is a true loop start (R-1.6, Indus, 25/11/2026 14:56): the clip loops
    // between the two brackets, the steps before the start do not play. resetClipLoop: the right button, both back
    // in one undo step (R-1.1).
    void setClipEnd(int steps);
    void setClipStart(int step);
    void resetClipLoop();
    // P5: in the toolbar while in Session: this clip launched on its track, the track stopped, Rec in overdub (the
    // clip launched if it does not play, Rec armed; pressed again, Rec off).
    void launchThisClip();
    void stopThisTrack();
    void toggleOverdub();
    // P6: Ctrl+Up and Ctrl+Down go to the previous or next clip of the track (a pattern where it has notes).
    int adjacentClip(int dir) const;  // the pattern, -1 none
    // Item 6: the height added by the size box for the note rows of a melodic track (YM, DMA), which a
    // percussion track does not show: the window then takes the height of its content only, and gets the height
    // asked back on a melodic track (the preference "seqSize" keeps it).
    int extraHeightAsked() const noexcept { return extraH_; }

private:
    std::function<void()> rowNoteOff_;  // while openRowMenu builds the INS menu: its Note off entry
    friend class MainWindow;
    friend class SurfaceLink;
    friend class SeqGrid;
    friend class SeqOverview;
    friend class SongWindow;
    friend class StepSoundWindow;
    friend class TrackerWindow;
    friend class SessionWindow;
    friend class InstrumentsWindow;  // the octave of an Alt+click
    friend class PolymetryWindow;
    friend class ModulationWindow;   // the octave of Listen
    friend class PatchesWindow;      // the octave of an Alt+click
    friend class ArrangeWindow;
    friend class ArrangeView;
    friend class TrackerGrid;

    // Reading.
    const plugin::NonParamState& st() const noexcept;
    // Shortcuts into the state read from the host and into the EditorSession. cur(): the focused track (0-based);
    // lane(): its lane in the current pattern; stepTarget()/stillOn(): see SeqStepTarget.
    const ymseq::Project& proj() const noexcept;
    const ymseq::Lane& lane() const noexcept;
    gemui::Desktop& desk() const noexcept;
    EditorSession& ses() const noexcept;
    int cur() const noexcept;
    using StepTarget = SeqStepTarget;
    StepTarget stepTarget() const noexcept;
    bool stillOn(StepTarget t) const noexcept;
    // Octave of the focused track (Track::octave of the project); generator(): its generator (ymengine::Generator);
    // drum(): a percussion track (Chipdrum or Digidrum), chipdrum(): the Chipdrum one; mode3(): an Authentic 3-channel
    // voice mode (not Studio); mono(): Voicing Mono.
    int trackOct() const noexcept;
    int length() const noexcept;  // CH[cur].plen || GLOB.steps
    int steps() const noexcept;   // GLOB.steps
    int generator() const noexcept;
    bool drum() const noexcept;
    bool chipdrum() const noexcept;
    bool mode3() const noexcept;
    bool mono() const noexcept;
    // Chord voices (PAT2 to PAT6) played: polyphonic track in 32-channel mode, like polyTrigger of the engine.
    // Elsewhere the grid greys them out and the piano, the keyboard drawing and the pads do not light them.
    bool chordsPlay() const noexcept;
    bool arpOn() const noexcept;
    bool insShown() const noexcept;  // INS row: melodic track, and an instrument exists or the track names one
    bool cmdShown() const;           // CMD row: "Step command rows" preference, or a command of its box written
    bool cmdPreference() const;      // "Step command rows" preference (on by default)
    // Control rows above VOL folded: preference "seqFoldRows", off by default; set by the "-" / "+" of the grid
    // and by the Control rows entry of the Resolution menu.
    bool foldRows() const;
    void setFoldRows(bool fold);
    int topRow() const noexcept { return grid_.noteRows() - 1; }  // visual row of the highest note
    // The relative row of the edit cursor's visual row: the one drawn there, folded or not (53).
    int cursorRowOff() const noexcept;
    // Rows of the eleventh and twelfth DAW tests: shown with the preference when they can act, and wherever a value of
    // theirs is written, so that it can be cleared (crossed when it cannot act, item 145). VIB, LFO and MOD (items 132,
    // 142, 143) on melodic tracks; ENV (items 138, 146) on melodic tracks; DLY, CUT and TUN (items 139, 140, 153); SMP
    // on DMA tracks (item 152); BPM in the standalone application (items 133, 150), for the BPM row of the pattern.
    // ARP follows the arpeggiator of the track, as in the prototype (item 144).
    bool vibShown() const;
    bool bpmShown() const;
    bool envShown() const;
    bool arpShown() const;
    bool lfoShown() const;
    bool modShown() const;
    bool smpShown() const;
    bool tunShown() const;
    bool mixRowShown(ymengine::SeqCmd k) const;  // FX and SND
    bool crvShown() const;  // an SLD cell lit, or a curve written
    bool ownRowShown(ymengine::SeqCmd k) const;  // the preference, or a command of kind k written in the track
    bool written(ymengine::SeqCmd k) const;      // a command of kind k written in the track
    bool envPlays() const;  // Env source, Sync Buzzer, an Env entry of SRC or a Sync Buzzer step of GEN
    // The sound of step s as the engine plays it (thirteenth DAW test, item 165): the generator of its note (of
    // a note written there on a rest step), and how the note of the track goes through the step.
    struct StepSound {
        int gen = 0;               // ymengine::Generator
        bool attack = false;       // a note starts there (root or chord voice)
        bool held = false;         // a note started earlier sounds on (TIE, or the steps of a slide)
        bool slid = false;         // held while it slides to the next note (SLD): only VOL acts
        bool slideTarget = false;  // a root that a slide reaches: no new attack
        bool continues = false;    // the note goes on after the step (TIE, or SLD towards the next note)
        int ins = 0;               // instrument of the note (INS, 1 to 127), 0 for the sound of the track
    };
    StepSound stepSound(int s) const;
    // Steps of the chip vibrato's cycle of the sound step s plays (its instrument, or the track's sound), 0 without
    // one.
    int chipVibSteps(int s) const;
    // Every step's sound (kSteps of them) in one pass: SeqGrid::refresh asks the sound of each cell, and stepSound
    // alone plays the track from its first step each time. While sounds_ points to them, stepSound reads them.
    std::vector<StepSound> stepSounds() const;
    StepSound stepSoundsTo(int s, std::vector<StepSound>* all) const;
    mutable const std::vector<StepSound>* sounds_ = nullptr;
    // lane() of another pattern for the time of a scope (the Centered grid's patterns beside the current one: what
    // their steps cannot act on, Indus 23/11/2026), with the sounds of its steps (nullptr: worked out from it)
    // and its pattern (its BPM row) in place of the current ones (review 23/11/2026, B7 and B8).
    struct LaneScope {
        LaneScope(const SeqWindow& w, const ymseq::Lane* l, const std::vector<StepSound>* sounds = nullptr,
                  const ymseq::Pattern* pat = nullptr) noexcept
            : w_(w), was_(w.laneOver_), sounds_(w.sounds_), pat_(w.patOver_) {
            if (!l) return;
            w.laneOver_ = l;
            w.sounds_ = sounds;
            w.patOver_ = pat;
        }
        ~LaneScope() {
            w_.laneOver_ = was_;
            w_.sounds_ = sounds_;
            w_.patOver_ = pat_;
        }
        LaneScope(const LaneScope&) = delete;
        LaneScope& operator=(const LaneScope&) = delete;
        const SeqWindow& w_;
        const ymseq::Lane* was_;
        const std::vector<StepSound>* sounds_;
        const ymseq::Pattern* pat_;
    };
    // A slide of the CMD box (Axy, Bxy, Nxy) written at step s can move a note of the track.
    bool slideActs(ymengine::SeqCmd kind, int s) const;
    // What the sound of step s forbids to a row, written or not (item 165: the cell is crossed even empty).
    std::string stepBlocks(SeqLane lane, int s) const;
    // Why the value of a row at step s cannot act there (item 145: the cell is greyed and crossed); empty if it can.
    // An empty cell gets the reasons of stepBlocks only.
    std::string cantAct(SeqLane lane, int s) const;
    // Replay ticks of a line at the current tempo (Ticks timing: ticks per line; BPM timing: the line at the tempo of
    // the sequencer), at least 1.
    int lineTicks() const noexcept;
    // Settings of the sequencer: scale index and root (0-11), signature and resolution indexes; beatSteps, barSteps and
    // figSteps: steps of a beat, a bar and the input note value at that resolution.
    int scale() const noexcept;
    int scaleRoot() const noexcept;
    int signature() const noexcept;
    int resolution() const noexcept;
    int viewSemi() const noexcept;  // curViewSemi
    int beatSteps() const noexcept;
    int barSteps() const noexcept;
    int figSteps() const noexcept;
    // Note length written: the one chosen, or Step while it is not a whole number of steps of the resolution.
    int inputFigure() const noexcept;
    // Note names Do Re Mi (noteNames preference) rather than C D E; noteName: name of a pitch class 0-11; absName: name
    // and octave of an absolute MIDI note.
    bool latin() const;
    std::string noteName(int pitchClass) const;
    std::string absName(int absNote) const;
    // What the ymseq editors need to know of the focused track (length, scale, kind, voicing...).
    ymseq::EditContext context() const;
    ymseq::EditContext contextOf(int track) const;  // that of another track (Euclid on several tracks)
    int absCol(int col) const noexcept { return ses().viewStart + col; }  // ABS

    // Writing.
    // Change of the non-automatable state through the host (Host::editExtras), read back at once (pullExtras), which
    // refreshes the windows. No undo step.
    void edit(const std::function<void(plugin::NonParamState&)>& fn);
    // Ticks rate: Resolution menu, input boxes of the speed and the groove.
    void resolutionMenu();
    // Resolution i chosen (BPM rate); with notes in the patterns, an alert first asks whether they fit the new grid.
    void setResolution(int i);
    // Own step division of track t: -1 = the Song's resolution, else a resolution index.
    void setTrackDivision(int t, int div);
    // Ticks timing: boxes of the speed (ticks per line) and of the groove.
    void askSpeed();
    void askGroove();
    // The tempo the BPM controls show (the Sequencer's and the Session's sliders too), and whether it is
    // locked: the measured one with the MIDI clock ("ext "), the host's with Host sync ("host "); the one the ticks
    // give in Ticks timing, which the controls set (no prefix); the song's otherwise.
    struct TempoShown {
        double bpm = 120;
        bool locked = false;
        const char* prefix = "";
    };
    TempoShown tempoShown() const;
    // The tempo set by a BPM control (the Sequencer's and the Session's too): the song's tempo, a parameter; in Ticks
    // timing on the free clock (ticksRun), the speed and the frames played that give it or the closest tempo
    // (Indus, 03/12/2026, ymseq::ticksForBpm), which the controls then show.
    bool ticksRun() const;
    void setTempo(double bpm);
    // Where a BPM slider's arrow goes from `bpm` (Indus, 12/12/2026 04:21, « les boutons flèches du slider BPM
    // ne fonctionnent pas »; a step of 0.01 BPM did not show, and in Ticks timing gave the same speed): the next whole
    // BPM, or in Ticks timing the next tempo the ticks can play.
    double tempoArrow(double bpm, int dir) const;
    // CMD row: box of the commands of step s (CmdBox, tenth DAW test).
    void askCmd(int s);
    // Text box of `chars` characters with `message` above it; ok receives the text when it is confirmed.
    void prompt(const std::string& message, const std::string& text, int chars,
                std::function<void(const std::string&)> ok);
    // Editing of the current track of the current pattern (the empty track is removed afterwards); returns what fn
    // returns.
    bool editLane(const std::function<bool(ymseq::LaneEditor&, ymseq::Lane&)>& fn);
    void armChan();                     // first note: the track must sound
    void previewNote(int note);         // absolute note (melodic) or row (percussion); silent with Audition off
    void playPitch(int note, int velocity = 127);  // the same, whatever Audition says (keyboard column)
    void previewStep(int s);            // note of step s (root)
    void pushUndo();                    // step of the current pattern (pushUndo of the prototype)
    // Undo step of a grid gesture, taken by editLane at its first change only (a click that changes
    // nothing no longer empties Redo).
    void armUndo() noexcept { undoArmed_ = true; }
    void pushUndoFor(int idx);  // step of pattern idx (pattern menus, which may target another pattern)
    // Undo step holding pattern idx as it is now (an empty pattern of the current length if it was never created).
    UndoEntry patternEntry(int idx) const;
    // Current state of the object that step e describes (curEntryLike): UndoHistory skips the steps equal to it and
    // keeps it for Redo. Pattern and Song here, the other kinds in MainWindow.
    UndoEntry entryLike(const UndoEntry& e) const;
    void applyUndo(const UndoEntry& e);  // puts back a step of any kind (applyUndoEntry)

    int userW_ = kW, extraH_ = 0, padH_ = 0;  // width asked, height added and its part under the content

    // Building, layout, refresh.
    // build creates the widgets and adds them, wire connects their callbacks, layout places them for the window's size.
    void build();
    void wire();
    void layout();
    // The transport row's widgets, for placeTransportRow.
    TransportRow transportRow() {
        return {play_,    pause_,   rec_,     loop_,    start_,   prev_,    next_,     tbarSep_,
                metro_,   launch_,  labLaunch_, labTrack_, trackSel_, insOpen_, insNum_, labBank_,
                bankPrev_, banks_,  bankNext_,  labPattern_, pats_,  &mute_,  &solo_, &tap_};
    }
    // Partial refreshes called by refresh(): the controls of rows 1 to 4, the transport, the pattern and bank buttons,
    // the clipboard buttons.
    void refreshControls();
    void refreshTransport();
    void refreshPatterns();
    void refreshClips();
    void setTool(int tool);        // 0 Move, 1 Draw, 2 Erase, 3 Split, 4 Join, 5 Select
    void ensureVisible();          // shows the page of 64 steps that holds the edit cursor
    void setViewStart(int start);  // first step shown, kept inside the pattern
    // Range of the first step shown (viewStart): inside the pattern, or around it with a fixed playhead.
    std::pair<int, int> viewRange() const;
    void setViewBase(int base);    // absolute note of the bottom row, 23 (B0) to 108
    // Sizes the view transposition bar to the note rows (noteSpan) and sets its range.
    void fitTrSlider();
    // Popup menu under a control or a cell; checked: entry marked (-1: none).
    void popup(gemui::Widget& anchor, std::vector<gemui::MenuItem> items, int checked);
    // columns: a long list (the 127 instruments) in as many columns as the desktop's height needs.
    void popupAt(const gemui::Rect& anchor, std::vector<gemui::MenuItem> items, int checked, bool columns = false);
    std::vector<gemui::MenuItem> figItems();  // input note values (FIGS), with their length in steps

    // Actions.
    // Makes pattern idx the current one (the one edited and, stopped, played next); patternMenu: menu of a pattern
    // button.
    void selectPattern(int idx);
    void patternMenu(int slot);
    // Name... and Color of pattern idx, entries of the pattern menus of this window and of the Song window;
    // one undo step of the pattern each.
    void patternLookItems(int idx, std::vector<gemui::MenuItem>& items);
    void patNamePrompt(int idx);
    void clipNamePrompt(int idx);  // the name of the clip of the current track in pattern idx
    void setPatternColor(int idx, int k);
    void patCopy(int idx);   // patCopy, patCut, patPaste (menus of the pattern buttons)
    void patCut(int idx);
    void patPaste(int idx);
    // Track-wide actions of row 1: Clear (asks first), transpose by semis, rotate the steps one step left or right.
    void clearLaneAsk();
    void transposeLane(int semis);
    void rotateLane(int dir);
    // Copy (cut) and paste of the note starting at step s (paste: at step s, row `row`); rect*: the selection box;
    // block*: the block of steps. Each writes one undo step.
    void copyNote(int s, bool cut);
    bool pasteNote(int s, int row);
    void rectCopy(bool cut);
    void rectPaste();
    void rectClear();
    void rectMove(int ds, int dr);
    void blockCopy(bool cut);
    void blockClear();
    void blockPaste(int at);
    // The block menu's variations: the block, or the whole track without one (Repeat: a block).
    void setZoom(int z);  // zoom of the grid: 1, 2 or 4 columns per x1 step
    void blockRepeat();
    void blockMutate();
    void blockRandom(int density);
    uint32_t seed_ = 0;  // the draws of Mutate and Random notes: set by the tests, otherwise taken from the clock
    // The note covering step s: split at step `at`, joined with the next one, given n steps.
    void splitNote(int s, int at);
    void joinNote(int s);
    void setNoteLen(int s, int n);
    int noteUnderCursor() const;  // editTargetNote
    // What the toolbar's buttons depend on between two edits (O3): the selection, notes in the scope, a
    // percussion track, notes copied with a box, a note under the edit cursor, anything selected.
    using ToolKey = std::array<bool, 6>;
    std::optional<ToolKey> toolKey_;
    // Euclid window for the focused track.
    void openEuclid();
    // openVolMenu; onTyped: keys typed while it is open set the value, Enter then calls it (the Tracker)
    void openVol(const gemui::Rect& cell, int s, std::function<void()> onTyped = {});
    // Right click on a GEN, SRC or ENV cell that holds a value: the window of the settings it brings into play
    // (24/10/2026); false for an empty cell (the right button erases, as before).
    bool openStepSound(SeqLane row, int s);
    void openGate(const gemui::Rect& cell, int s);  // gatPopup
    void openPan(const gemui::Rect& cell, int s);   // panPopup
    // The menu or box of a value row at step s of the current track, under `cell` (the Tracker's row columns).
    // noteOff: an entry "Note off (===)" at the end of the INS menu (the Tracker's).
    void openRowMenu(SeqLane lane, const gemui::Rect& cell, int s, std::function<void()> noteOff = {});
    // Every row and command a step of the track can take, in the order of the rows, from one menu (the Tracker's effect
    // columns): a flag (SLD, HLD) switches, CMD opens the Commands box, the others the row's own menu
    // or box; picked(lane) after a pick. Entries holding a value at the step are checked.
    void allRowsMenu(const gemui::Rect& cell, int s, std::function<void(SeqLane)> picked);
    // Value of a command with a row of its own (DLY, CUT, SMP, TUN, the restart tick of ENV): slider, field, None and
    // Set. The cell is taken by value: the Restart submenu of ENV calls this from a menu pick that closePopups()
    // destroys, with the cell it holds.
    void openCmdValue(gemui::Rect cell, int s, ymengine::SeqCmd k);
    // BPM row of the pattern (item 150): the same popup, for every track.
    void openBpm(const gemui::Rect& cell, int s);
    // « Value… » of an automation point: the box of the Piano Roll for the same command (BPM for the tempo,
    // VOL for the volume, Gate), a list for an On/Off or a choice, a slider and a field otherwise. set gets the value
    // chosen, remove takes the point out (None, Remove).
    void openAutoValue(const gemui::Rect& anchor, int param, float value, std::function<void(float)> set,
                       std::function<void()> remove);
    void setBpm(int s, int bpm);  // 0: none; one undo step per gesture
    std::string fxName(int track) const;            // FXNAMES[effect of the track]

    MainWindow& m_;
    // The keyboard or pads under the window, shown by Keys (preference seqKeys).
    KeysPanel keys_{m_};
    gemui::Button keysBtn_{"Keys"};
    // The keys panel is shown (preference seqKeys).
    bool keysShown() const;
    // The Tracker's copy of a control clicked: the menu or popup opens under it.
    gemui::Widget* anchorFor_ = nullptr;
    bool undoArmed_ = false;
    bool playing_ = false;
    bool paused_ = false;
    mutable const ymseq::Lane* laneOver_ = nullptr;     // LaneScope
    mutable const ymseq::Pattern* patOver_ = nullptr;  // LaneScope
    // The Song entry played and its repeat (the overview in Song mode); the step seen last, to count repeats.
    int songPos_ = -1, songRep_ = 0, songStep_ = -1;
    int songPass_ = 0;  // its pass through the section of a jump, as the engine says
    // Centered while a Song plays: the patterns played before and after the current one (-1: none, the
    // Song's start or end, or a Rest), and the pattern the last status played.
    int prevPat_ = -1, nextPat_ = -1, lastPat_ = -1;
    std::array<int, 3> aheadKey_{};  // Paged in a Song: on, the entry, its repeat, at the last status
    // Paged in a Song (Indus, 11/12/2026 19:54): the page goes on across the next patterns shown whole, the
    // current one starting pageLead_ steps into it (the view at -pageLead_); aheadPat_: the pattern played at the last
    // status.
    int pageLead_ = 0, aheadPat_ = -1;
    // Hidden while the window has no room for them, at the fewest note rows (Indus, 24/12/2026 07:51 card:
    // « Vue d'ensemble, puis clavier »): the overview first, then the keys; worked out again at each layout.
    bool overCrowded_ = false, keysCrowded_ = false, relayout_ = false;
    int patStep_ = -1;  // step of the pattern played (the overview's playhead), -1 stopped
    int trackStep_ = -1;  // step the focused track plays (its own length: modulo it), -1 stopped
    // Each track's step in its loop, from the engine (-1 stopped): the ghosts of a track of its own length in the
    // patterns beside the current one (Indus, 24/12/2026 08:06).
    std::array<int16_t, ymseq::kTracks> tracksStep_{};
    double playFrac_ = 0;  // how far into the step played, 0 to 1
    double externalBpm_ = 0;
    // Notes recorded while playing: the key, where it was written (track, pattern, step, voice: 1 the
    // root, 2-6 a chord voice), the absolute step of the press and the part of that step already gone (0-1). A note
    // stays after its key is released until the next step, so that the keys of a chord a little apart join it.
    struct RecNote {
        int note = 0, track = 0, pattern = 0, step = 0, voice = 1;
        int64_t abs = 0;
        double phase = 0;
        int len = 1;        // length written, in steps
        bool held = true;
        bool hit = false;   // percussion: one step, whatever the key
    };
    std::vector<RecNote> recNotes_;
    // Notes played without Rec: the step played (-1 stopped), when, the length held (steps; -1 held), for
    // capture().
    struct CapNote {
        int note = 0, velocity = 0, track = 0, pattern = 0, step = -1, len = -1;
        int64_t abs = -1;
        double ms = 0;
    };
    std::vector<CapNote> capNotes_;
    void captureNote(int note, int velocity);
    void captureRelease(int note);
    int64_t recAbs_ = -1;                   // absolute step played
    int recStep_ = -1;                      // step played on the focused track, the window open or not
    double recStepAt_ = 0, recStepMs_ = 0;  // when it began (MainWindow::tick time) and how long the one before lasted
    double recPhase() const noexcept;       // part of the played step gone, 0 when its length is not known yet
    // Follows the step played (engine status) to time and lengthen the notes recorded; recordLength writes the
    // length n of a recorded note.
    void recordClock(const ymengine::Engine::SeqStatus& s);
    void recordHold();                      // held notes brought to the played step
    void recordLength(RecNote& r, int n);
    std::function<void()> euclidSync_;  // Euclid open: the note follows the cursor
    std::function<void()> euclidListen_;  // Euclid open: its Play/Stop (Space)
    std::function<bool()> euclidSame_;    // Euclid open: the track it was built for is still the focused one
    std::function<void()> euclidRefresh_;  // Euclid open: its Undo greyed once the pattern changed
    // The Euclidean generator's window, after the functions above: its destruction clears them.
    std::unique_ptr<gemui::FloatWindow> euclidWin_;
    double euclidBpm(int s) const;        // the tempo the pattern plays step s at (Listen)


    // Row 1: tools, clipboard, actions.
    std::array<gemui::Button, 6> tools_;
    std::array<gemui::Button, 3> clips_;
    gemui::Button stepRec_{"Step"}, clear_{"Clear"}, euclid_{"Euclid"}, rotL_{"<"}, rotR_{">"}, trDn_{"-1"},
        trUp_{"+1"}, trOctDn_{"Oct-"}, trOctUp_{"Oct+"}, follow_{"Follow"}, plen_{"Len ="}, song_{"Song"};
    // Rows 2 and 3. BPM: "Tempo" in the prototype (fifth DAW test, item 46).
    gemui::Label labSteps_{"Steps"}, labBpm_{"BPM"}, labGate_{"Gate"}, labSwing_{"Swing"}, gatePct_{"%"},
        swingPct_{"%"};
    gemui::Slider steps_, bpm_, gate_, swing_;
    gemui::ValueField stepsv_, bpmv_, gatev_, swingv_;
    // Global gate (not in the prototype): when lit, the Gate slider sets the gate of every track.
    gemui::Button gateAll_{"All"};
    // Tap tempo (Indus, 25/11/2026 22:12): clicked on the beat, the tempo follows the last taps.
    gemui::Button tap_{"Tap"};
    std::vector<double> taps_;  // ms of the last taps (8 at most), dropped after a 2 s pause
    // The track's instrument, as at the bottom of the GENERATOR frame (Indus, 01/11/2026 20:21): the
    // Instruments window and the number, whose menu loads an instrument into the track. On the transport's row,
    // between Track and Bank (Indus, 20:43).
    gemui::Button insOpen_{"Instrument"}, insNum_;
    // Row 4.
    gemui::Label labScale_{"Scale"}, labSig_{"Signature"}, labReso_{"Resolution"}, labNote_{"Note"},
        labChord_{"Chord"}, labPoly_{"Voicing"};
    gemui::Button scaleRoot_, scaleSel_, scaleSnap_{"Snap"}, sig_, reso_, fig_, chord_, poly_, ghost_{"Ghost"},
        over_{"Overview"};
    // Grid and view transposition.
    SeqGrid grid_{*this};
    TrackerOrder order_{*this};  // between the keyboard and the notes
    static constexpr int kOrderHeadH = 22;  // its title and rule
    int orderPos_ = 0;  // the Song entry played, or last jumped to, for it
    int engSongPos_ = -1;  // the engine's Song entry at the last status: a change of it moves orderPos_
    gemui::ScrollBar tr_;  // at the right edge of the window
    gemui::Box trProto_;   // the prototype's place of it, beside the grid (captures)
    int trHeight_ = 180;  // .trwrap as long as it has not been measured (fitTrSlider)
    int trTop_ = 8;
    // Scrolling of a pattern of more than 64 steps.
    gemui::ScrollBar scroll_;  // the steps, on the window's bottom edge
    // Transport, banks, patterns.
    Rule sep_, tbarSep_;
    gemui::Button play_, pause_, rec_, loop_, start_, prev_, next_, metro_;  // pause_
    gemui::Button launch_{"Launch"};  // MIDI keys pick the patterns and banks
    gemui::Button toTracker_{"Tracker"};  // opens the Tracker, pressed while it is open
    // The names of the switches shown as check boxes (Indus, 22/11/2026 16:01).
    SwitchLabel labKeys_{"Keys"}, labSnap_{"Snap"}, labGhost_{"Ghost"}, labOver_{"Overview"}, labLaunch_{"Launch"};
    SwitchLabel labStep_{"Step"};  // Step a check box (Indus, 23/12/2026 10:03)
    // The toolbar (Indus, 26/11/2026): the actions of the grid's menus and of Tools, under the Scale row, shown
    // by the Toolbar check box (preference seqToolbar, off by default).
    ToolBar toolbar_;
    SwitchLabel labToolbar_{"Toolbar"};
    gemui::Button toolbarBtn_;
    std::optional<gemui::MenuItem> toolsCache_;  // the Tools submenu, built once for a refresh of the bar
    void buildToolbar();
    gemui::MenuItem toolEntry(std::string_view label);
    // Session: the track and the clip seen last (P2 follows a change of them), the clips of the last status.
    int followTrack_ = -1, followClip_ = -2;
    bool sessionOn_ = false;  // the last status: the Session view plays
    std::array<int16_t, ymseq::kTracks> sessionClips_{};
    bool followsSession() const;  // Follow on here, or in the Tracker
    // P5: the clip's buttons on the Steps row, shown in Session.
    gemui::Label labClip_{"Clip"};
    gemui::Button clipLaunch_{"Launch"}, clipStop_{"Stop track"}, clipRec_{"Overdub"};
    // Capture host, in a plugin: on the Steps row, before Tracker.
    gemui::Button capture_{"Capture host"};
    bool hostRec_ = false;  // the note being recorded comes from the host with Capture host on
    void refreshClipButtons();
    // P3: a drag of the loop's start or end in the step numbers' row; the undo step pushed once per drag.
    bool loopUndo_ = false;
    std::string clipTitle() const;  // « Clip A3 - Bass » (P1); its name when it has one
    // Track edited, between Launch and Bank (Indus, 28/10/2026 10:31): its name; the menu lists the tracks.
    gemui::Label labTrack_{"Track"};
    gemui::Button trackSel_;
    // M and S of the track edited (Indus, 08/12/2026 03:23): the Mute and Solo of the Mixer, with its Ctrl and
    // Alt clicks and F9, F10 as in the Tracker.
    MixButton mute_{"M"}, solo_{"S"};
    void pressMix(bool solo, gemui::Modifiers mods);
    gemui::Label labBank_{"Bank"}, labPattern_{"Pattern"};
    std::array<gemui::Button, ymseq::kBankGroup> banks_;  // the banks of the group shown
    gemui::Button bankPrev_{"<"}, bankNext_{">"};          // the group before, after
    std::array<gemui::Button, 8> pats_;
    // Texts of the bank buttons for the group shown.
    void bankTexts();
    // Overview (no legend).
    SeqOverview overMap_{*this};
};

}  // namespace stym::pluginui
