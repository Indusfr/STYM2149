// STYM2149 — pluginui: Modulation window (#ornWin of the prototype), per-VBL-frame table of the focused track
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// On / Off (not applicable on a percussion track), length (1 to 128 steps, 64 shown at once), Loop / Hold, rate (1 to 4 frames per
// step), Clear, and the #orngrid grid: pitch in semitones (25 rows of the -96 to +96 of a step, scrolled by a bar on
// their right), NSE row (noise on the step) and VOL row (4-bit level), to draw with the mouse or the keyboard. Positions and sizes: the prototype's CSS boxes at 100 %
// (window at 140, 140, as wide as its content). Between the pitch and NSE, the sequence rows (sixth DAW test, item
// 72); no notes above the table (its rows and cells explain themselves in their tooltips).
//
// The table lives in the non-automatable state (ornament* fields of ymengine::TrackPatch). Each setting is one undo
// step of the track (pushCur of the prototype); a mouse stroke makes only one.
//
// The sequences (PER, NP, MIX, GEN, FIX and OUT rows inside the table, pitch settings and vibrato table below it:
// SequencesPanel), formerly a window of their own (fifth DAW test). Clear empties the sequence rows too. Under
// the pitch matrix, the Track button of the Piano Roll.
// Below them, the LFOs of the track (sixth DAW test, item 59, LfoPanel), LFO 1 then LFO 2.
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "pluginui/OkCancel.h"
#include "gemui/Scroll.h"
#include "pluginui/LfoPanel.h"
#include "pluginui/SequencesPanel.h"
#include "pluginui/Widgets.h"
#include "ymengine/Params.h"
#include "plugincore/EngineStatus.h"

namespace stym::pluginui {

class MainWindow;

// The table's grid (#orngrid), all sizes in pixels: 20 px label column and 64 columns of 10 px, spaced by 1 px: steps
// first + 1 to first + 64 of the 128. Rows: 25 of pitch (9 px, +12 at the top until
// they are scrolled: the table goes from -96 to +96 semitones, ±48 earlier; a step beyond the rows
// shown is marked by an arrow in the top or bottom row),
// 3 px black separator (2 px margins), the place of the sequence rows (SeqRowsGrid, a widget of its own laid over
// this one), a second separator, NSE (11 px), VOL (34 px), spaced by 1 px.
// Cell (.oc): 1 px #999 border, white, #DDD on row 0, black on the value; keyboard cursor: 4 px green frame inside
// the border; beyond the length (.dead): the whole cell at 30 % over the white background.
// VOL: black bar rising from the bottom (level / 15 of the height), 8 px digit at the top, or in white at the bottom
// when the bar exceeds 70 %.
// The grid draws a copy of the table (State, given by ModulationWindow::refreshGrid) and writes nothing itself: a
// press or a stroke calls the callbacks below, which edit the state and give the grid its new copy.
class OrnGrid : public gemui::Widget {
public:
    // Steps of a table (128); the pitch rows shown: kSpan semitones each side of the middle row, 25 rows.
    static constexpr int kSteps = ymengine::kOrnamentSteps, kSpan = 12, kRows = 2 * kSpan + 1;
    // Columns shown at once: 64 of the 128 steps, from State::first, scrolled by the bar under the grid.
    static constexpr int kVisible = 64;
    // Semitones of the bottom row: from -96 (the rows show -96 to -72) to +72 (+72 to +96), -12 at first; within
    // the amplitude of the table, from -range to range - 24 (baseMin, baseMax).
    static constexpr int kBaseMin = -ymengine::kOrnamentSemis, kBaseMax = ymengine::kOrnamentSemis - (kRows - 1);
    static constexpr int baseMin(int range) noexcept { return -range; }
    static constexpr int baseMax(int range) noexcept { return range - (kRows - 1); }
    // Label column, a pitch cell, the gap between cells; a separator (3 px line and 2 px margins), NSE and VOL rows.
    static constexpr int kLabelW = 20, kCellW = 10, kCellH = 9, kGap = 1;
    static constexpr int kSepH = 3 + 2 * 2, kNseH = 11, kVolH = 34;
    static constexpr int kWidth = kLabelW + kVisible * (kCellW + kGap);                                 // 724
    static constexpr int kSepY = kRows * (kCellH + kGap), kSeqY = kSepY + kSepH + kGap;                 // 250, 258
    static constexpr int kSep2Y = kSeqY + SeqRowsGrid::kHeight + kGap, kNseY = kSep2Y + kSepH + kGap;  // 504, 512
    // Under VOL, the numbers of the steps (Indus, 09/11/2026 02:46): 1, 5, 9... in the 6×6 font, from the left
    // of their column, a 2 px tick above each.
    static constexpr int kNumH = 10;
    static constexpr int kVolY = kNseY + kNseH + kGap, kNumY = kVolY + kVolH + kGap, kHeight = kNumY + kNumH;
    static constexpr gemui::Color kBorder = gemui::rgb(0x99, 0x99, 0x99);  // cell border
    static constexpr gemui::Color kZero = gemui::rgb(0xDD, 0xDD, 0xDD);    // ground of the 0-semitone row

    // Everything the grid draws, a copy of the focused track's table and of the editor's view (scroll, cursor,
    // selection), built by ModulationWindow::refreshGrid; compared with == so that an unchanged state does not repaint.
    struct State {
        std::array<int8_t, kSteps> pitch{};    // semitones, -96 to +96
        std::array<uint8_t, kSteps> noise{};   // 0 or 1
        std::array<uint8_t, kSteps> volume{};  // 0 to 15
        int length = 8;                        // steps played; the others are drawn faded
        int first = 0;                         // first step shown: 0 to kSteps - kVisible
        int base = -kSpan;                     // semitones of the bottom pitch row
        int curStep = 0, curRow = kSpan;  // keyboard cursor (row 0 at the top = base + 24)
        // Why the NSE row moves nothing on this track (a DMA track), empty when it applies: the row is drawn
        // faded, takes no click, and its tooltip gives the reason.
        std::string noiseOff;
        // the steps played (EngineStatus: the table's, NSE's and VOL's when they have a length of their own;
        // -1 none) and whether the release part is playing; the loop point (0: from the start), the release part
        // (0: none), the own lengths of NSE and VOL (0: the table's); the selection of steps (selA to selB, -1: none);
        // the rows shown (Rows menu: pitch, sequence rows, NSE, VOL).
        int play = -1, playNoise = -1, playVol = -1;
        bool release = false, loop = true;
        int loopAt = 0, releaseAt = 0, noiseLen = 0, volLen = 0;
        int selA = -1, selB = -1;
        bool showPitch = true, showSeq = true, showNoise = true, showVol = true;
        bool operator==(const State&) const = default;
    };
    // Geometry with the rows shown (Rows menu): the constants above when every row is shown.
    int sepY() const noexcept { return st_.showPitch ? kSepY : 0; }
    int seqY() const noexcept { return sepY() + kSepH + kGap; }
    int sep2Y() const noexcept { return st_.showSeq ? seqY() + SeqRowsGrid::kHeight + kGap : sepY(); }
    int nseY() const noexcept { return sep2Y() + kSepH + kGap; }
    int volY() const noexcept { return nseY() + (st_.showNoise ? kNseH + kGap : 0); }
    int numY() const noexcept { return volY() + (st_.showVol ? kVolH + kGap : 0); }
    int height() const noexcept { return numY() + kNumH; }
    // Selected steps, in order (none: {-1, -1}).
    std::pair<int, int> selection() const noexcept {
        if (st_.selA < 0 || st_.selB < 0) return {-1, -1};
        return {std::min(st_.selA, st_.selB), std::max(st_.selA, st_.selB)};
    }
    void setState(const State& s);  // repaints only when the state differs
    const State& state() const noexcept { return st_; }
    // Semitones of a pitch row (row 0 at the top).
    int semiOf(int row) const noexcept { return st_.base + kRows - 1 - row; }

    // Cells on the desktop: pitch (step, row), NSE and VOL of a step (a step outside the columns shown: off the grid).
    gemui::Rect cellRect(int step, int row) const noexcept;
    gemui::Rect noiseRect(int step) const noexcept;
    gemui::Rect volumeRect(int step) const noexcept;

    // Writes requested by the mouse (the cursor follows the press: onCursor).
    std::function<void(int step, int semitones)> onPitch;  // a pitch cell pressed or entered by the stroke
    std::function<void(int step, bool on)> onNoise;         // an NSE cell: the value of the whole stroke
    std::function<void(int step, int level)> onVolume;      // a VOL cell: 0-15 from the pointer's height
    std::function<void(int step, int row)> onCursor;  // row < 0: the row does not change
    // Wheel over the pitch rows: one semitone per notch, > 0 up.
    std::function<void(int semitones)> onScroll;
    // Right click on a VOL cell: setting with a slider (openVolMenu).
    std::function<void(int step, const gemui::Rect& cell)> onVolumeMenu;
    // a press or a drag in the numbers row selects steps (anchor, end; Shift extends the selection); Shift+drag
    // in the pitch or VOL rows draws a straight line from the press: the whole row, as it stands while drawing.
    std::function<void(int anchor, int end)> onSelect;
    std::function<void(const std::array<int8_t, kSteps>& pitch)> onPitchRow;     // the whole row with the line drawn
    std::function<void(const std::array<uint8_t, kSteps>& volume)> onVolumeRow;  // the same for VOL

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override { mouseUp({}); }  // the stroke stops where it is
    bool mouseWheel(const gemui::WheelEvent& e) override;
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;
    std::string tipAt(gemui::Point p) const override;

private:
    enum class Part : uint8_t { None, Pitch, Noise, Volume, Number };
    // Part and step under the pointer; *row: pitch row. The gaps between cells are not part of them.
    Part partAt(gemui::Point p, int* step, int* row) const noexcept;
    int levelAt(int step, double y) const noexcept;  // vertical position in a VOL cell -> 0 to 15

    State st_;
    Part paint_ = Part::None;  // stroke in progress (ornPaint)
    bool noisePaint_ = true;   // value drawn on the NSE row (ornNsePaint)
    // Cell under the pointer at the last press or drag (-1: none): a stroke writes a pitch or NSE cell on entering it.
    int lastStep_ = -1, lastRow_ = -1;
    // Shift+drag: the line's first step and value, and the row as it was at the press.
    bool line_ = false;
    int lineStep_ = 0, lineValue_ = 0;
    std::array<int8_t, kSteps> linePitch_{};
    std::array<uint8_t, kSteps> lineVol_{};
    int selAnchor_ = -1;  // a selection being dragged in the numbers row
    void drawLine(int step, int value);  // Shift+drag: sends the row with a straight line from the press to `step`
};

// the table as a tracker, one line per step: the step, the pitch, NSE and VOL, in decimal or in
// hexadecimal, typed at the keyboard (ModulationWindow::tableKey). It replaces the grid and the sequence rows while on.
// Like OrnGrid, it draws a copy (State) and writes nothing: a click moves the cursor (onCursor), the wheel scrolls.
class ModTracker : public gemui::Widget {
public:
    // Lines shown, line height and header height in pixels (8x8 font), editable columns (pitch, NSE, VOL).
    static constexpr int kLines = 40, kLineH = 12, kHeadH = 14, kCols = 3;
    static constexpr int kHeight = kHeadH + kLines * kLineH;
    static constexpr int kColX[kCols + 1] = {50, 84, 104, 136};  // pitch, NSE, VOL, end
    static constexpr int kWidth = 144;
    // The table, the first line shown, the cursor (line = step, col), the step playing, the selection, the loop and
    // release marks, the number base, and noiseOff for a DMA track (NSE shown "-").
    struct State {
        std::array<int8_t, ymengine::kOrnamentSteps> pitch{};
        std::array<uint8_t, ymengine::kOrnamentSteps> noise{};
        std::array<uint8_t, ymengine::kOrnamentSteps> volume{};
        int length = 8, first = 0, line = 0, col = 0, play = -1, selA = -1, selB = -1;
        int loopAt = 0, releaseAt = 0;
        bool hex = false, loop = true, noiseOff = false;
        bool operator==(const State&) const = default;
    };
    void setState(const State& s);  // repaints only when the state differs
    const State& state() const noexcept { return st_; }
    static std::string pitchText(int v, bool hex);   // "+12", "  0" in decimal; "+0C" in hexadecimal
    static std::string volumeText(int v, bool hex);  // one digit 0-F in hexadecimal
    gemui::Rect cellRect(int step, int col) const noexcept;  // on the desktop; a step off the lines shown is outside
    std::function<void(int step, int col)> onCursor;  // a click on a cell
    std::function<void(int lines)> onScroll;          // the wheel: 4 lines a notch, > 0 down
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    std::string tipAt(gemui::Point p) const override;

private:
    State st_;
};

// Owned by MainWindow, used on the message thread. The table lives in the focused track's patch, in MainWindow's
// non-automatable state; the window holds the grid, the sequences (SequencesPanel) and the two LFOs (LfoPanel).
class ModulationWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 140, kY = 140;  // opening position on the desktop (#ornWin: left 140, top 140)

    explicit ModulationWindow(MainWindow& main);

    // Opens the window in front of the others (openOrn).
    void show();
    // Follows the focused track (called by MainWindow::refresh); the title is kept up to date even while closed.
    void refresh();
    // Laid out again for the room on the desktop (MainWindow::windowRoom): cut with a scroll bar, or whole.
    void fitRoom() { layout(); }
    // Cut: the content's offset and the bar on the right edge (shown only then); the wheel scrolls it.
    int scrollY() const noexcept { return scrollY_; }
    const gemui::ScrollBar& edgeBar() const noexcept { return vbar_; }
    void scrollContent(int y);
    bool mouseWheel(const gemui::WheelEvent& e) override;

    // Table from the keyboard, with the window in front and the modulation on (the prototype's keydown handler):
    // arrows (without Shift) for the cursor, Enter writes the pitch (the length grows up to the step), Delete and
    // Backspace reset the step (pitch 0, no noise, VOL back to 15), N toggles the noise. true = key taken.
    bool tableKey(const gemui::KeyEvent& e);
    // Before the shortcuts of the main window, with the window in front and on: Ctrl+C, X, V, A on the
    // selection, Delete and Escape on a selection, and every key of the tracker view.
    bool frontKey(const gemui::KeyEvent& e);

    // Rectangle of a control by the prototype's id (captures, tests): "ornWin", "ornOn", "ornLen", "ornLenv",
    // "ornLoop", "ornRate", "ornClear", "orngrid", "ornTrack"; those of the sequences ("seqx..." ids, SequencesPanel::rectOf) and
    // of the LFOs ("lfo..." ids of LFO 1, "lfo2..." of LFO 2, LfoPanel::rectOf).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    const OrnGrid& grid() const noexcept { return grid_; }
    const ModTracker& tracker() const noexcept { return tracker_; }
    // The steps played, from the engine: the playhead of the grid and of the tracker.
    void refreshEngineStatus(const plugin::EngineStatus& t);
    // the row tools (Tools menu), the ready shapes (Shapes menu), the selection and its clipboard (Edit menu),
    // the library (Library menu) and the copy to a track or an instrument (Copy to menu); public for the tests.
    enum class Rows : uint8_t { Pitch, Noise, Volume, All };
    enum class Tool : uint8_t { ShiftLeft, ShiftRight, Reverse, Mirror, Double, Halve, Insert, Delete };
    enum class Shape : uint8_t { Major, Minor, Octave, Vibrato, Fall, Tremolo, NoiseBurst };
    // Each edit below is one undo step of the focused track (editPatch). Tools act on the selection, or on the
    // whole length without one (span); Insert and Delete on every row also change the length.
    void tool(Rows rows, Tool t);
    // Random values in [lo, hi] on the span (semitones for Pitch, levels for Volume); Noise random bits; All: pitch in
    // [lo, hi], NSE, and VOL from 8 to 15. `seed` makes it reproducible (tests).
    void randomize(Rows rows, int lo, int hi, uint32_t seed);
    void shape(Shape s);  // replaces the whole table with a ready shape and switches it on
    void select(int a, int b);  // -1: none
    void copySelection();   // into the window's own clipboard (not the system's), the span
    void cutSelection();
    void paste();           // at the selection's first step or the cursor; the length grows to the last step pasted
    void clearSelection();  // the span back to pitch 0, no noise, VOL 15
    bool listening() const noexcept { return listenNote_ >= 0; }
    // Holds (or releases) a C of the track's octave on the focused track through the screen keyboard's MIDI path.
    void listen(bool on);
    // Every note cut (MainWindow::panic): the note held is gone, the button goes off (review 22/11/2026, R69).
    void notesCut();
    // The pitch table shown: k of the bank, 0 the sound's own rows. A new table (of one step, or with the
    // sound's ARP, PER and FIX rows), its name, its deletion (the slot is left empty: the others keep their Mxx):
    // one undo step each.
    void setTable(int k);
    void newTable(bool fromSound);
    void renameTable(const std::string& name);
    void deleteTable();
    // The library: host preference "modTables", one table per line, shared by every project; 64 tables at most.
    void saveToLibrary(const std::string& name);  // a name already there is replaced
    void loadFromLibrary(int k);
    void deleteFromLibrary(int k);
    std::vector<std::string> libraryNames() const;  // "?" for a line that does not parse
    void copyToTrack(int track);   // -1: every other track; percussion tracks skipped; one undo step per track
    void copyToInstrument(int k);  // 0-based slot; only a used slot
    void setTrackerShown(bool on);  // preference "modTracker"
    bool trackerShown() const;
    const SequencesPanel& sequences() const noexcept { return seqx_; }
    const LfoPanel& lfo(int which = 0) const noexcept { return which ? lfo2_ : lfo_; }  // LFO 1, LFO 2
    // The instrument name is being typed for a track that is no longer the focused one (MainWindow::refresh leaves
    // the field, which stores the name for that track).
    bool instrumentNameStale() const noexcept;

private:
    void build();   // creates the widgets, their ids and tooltips; adds the sequences' and the LFOs' widgets
    void wire();    // connects the controls and the grid's callbacks to editPatch and the editor session
    void layout();  // rows of controls, the grid or the tracker, the sequences, the LFOs; resizes the window
    bool drum() const noexcept;  // the focused track is a percussion track (no modulation table)
    bool dma() const noexcept;   // a DMA track: what moves no sample is greyed (Indus, 26/10/2026)
    bool live() const noexcept;  // On state shown (Off on a percussion track)
    const ymengine::TrackPatch& patch() const noexcept;
    // Changes the focused track's table in the state, one undo step of the track.
    void editPatch(const std::function<void(ymengine::TrackPatch&)>& fn);
    void setLength(int n);  // clamped to 1-128; no change, no undo step
    // Amplitude of the grid: ±12 to ±96 semitones, never under the table's steps.
    int range() const noexcept { return ymengine::ornamentRangeOf(patch()); }
    void openRangeMenu();  // the Amplitude pop-up
    // The pitch table shown: the menu of Own and the tables of the bank, with New, New from the sound's
    // rows, Rename and Delete; setTable shows table k (0: Own).
    void openTableMenu();
    std::string tableLabel(int k) const;  // "3 Major"
    int freeTable() const;                // the slot a new table takes (0: the bank is full)
    void refreshGrid();     // the grid's copy from the patch and the keyboard cursor (EditorSession::ornCur, ornRow)
    // Pitch rows from `base` up (EditorSession::ornBase, clamped), the bar following them.
    void setView(int base);
    // Columns from step `first` (EditorSession::ornFirst, clamped), the bar under the grid following them.
    void setFirst(int first);
    // the second row of controls (loop point, release, NSE and VOL lengths and speeds) and the third (Listen
    // and the menus).
    void openRowRateMenu(gemui::Button& b, bool volume);
    void openEditMenu();
    void openToolsMenu();
    void openShapesMenu();
    void openRowsMenu();
    void openLibraryMenu();
    void openCopyMenu();
    std::pair<int, int> span() const;  // steps a tool acts on: the selection, or the whole length
    bool rowShown(char row) const;  // Rows menu (preference "modRows": letters P, S, N, V of the rows shown)
    void setRowShown(char row, bool on);
    std::vector<std::string> library() const;  // preference "modTables": one table (modTableText) per line
    void setLibrary(const std::vector<std::string>& v);
    bool trackerKey(const gemui::KeyEvent& e);  // the keys of the tracker view (typing values, moving the cursor)

    MainWindow& m_;  // owner
    // Taller than the room on the desktop (MainWindow::windowRoom), the window is cut and scrolls (Indus, 06/12/2026
    // 18:43): its content in body_, which clips it under the title bar, moved up by scrollY_; the bar on the
    // right edge.
    struct ClipBox : gemui::Widget {
        bool clipsChildren() const noexcept override { return true; }
    };
    ClipBox body_;
    gemui::ScrollBar vbar_;
    int scrollY_ = 0;
    gemui::Button on_{"Off"};  // a check box after labOn_ (Indus, 19/11/2026)
    gemui::Label labOn_{"On"};
    gemui::Label labLen_{"Len"};
    gemui::Slider len_;
    gemui::ValueField lenv_;
    gemui::Button loop_{"Loop"}, rate_{"1/frame"}, clear_{"Clear"};
    // The amplitude's menu after Clear (Indus, 05/11/2026 16:58-17:11): "-12/+12" to "-96/+96".
    gemui::Button range_{"-12/+12"};
    Rule sep_;
    OrnGrid grid_;
    // On the right of the pitch rows, the scroll bar of their semitones, as the notes of the Piano Roll.
    gemui::ScrollBar view_;
    // Under the grid, the bar of its steps: 64 columns shown of the 128.
    gemui::ScrollBar steps_;
    int viewTrack_ = -1;  // track whose table the rows were last fitted to
    // The track edited, in the middle zone under the pitch matrix: the Piano Roll's Track button (Indus, 29/10/2026
    // 10:54).
    gemui::Label labTrack_{"Track"};
    gemui::Button trackSel_;
    // The track's instrument, as at the bottom of the GENERATOR frame (Indus, 29/10/2026 14:03): in the column
    // of the note's pitch, on the line of Track, its name under it.
    gemui::Button insOpen_{"Instrument"}, insNum_;
    NameField insName_;
    int insNameTrack_ = 0;  // the track whose instrument name the field is typing (instrumentNameStale)
    // loop point, release part, own length and speed of NSE and VOL; the * after a label: not played by
    // STYMREPL.
    gemui::Label labLoopAt_{"Loop at"}, labRel_{"Release *"}, labNse_{"NSE len *"}, labVol_{"VOL len *"};
    gemui::ValueField loopAt_, rel_, nseLen_, volLen_;
    gemui::Button nseRate_{"Table"}, volRate_{"Table"};
    // The chip vibrato in the table (Indus, 03/12/2026 10:30): its VIB row is under PER (SequencesPanel); here
    // its own length (0: none), Free run (the cycle runs on its own instead of starting again with each note) and
    // the units doubled at each octave below C5. Check boxes after their names.
    // (short names: the row holds in the width of the table)
    gemui::Label labVib_{"VIB"};
    gemui::ValueField vibLen_;
    SwitchLabel labFree_{"Free run"}, labOct_{"Oct"};
    gemui::Button vibFree_{"Free run"}, vibOct_{"Oct"};
    // The pitch table the window shows (Indus, 03/12/2026): Own, the ARP, PER and FIX rows of the track's
    // sound, or a table of the project's bank, which the notes take with Mxx.
    gemui::Label labTab_{"Pitch table"};
    gemui::Button tab_{"Own"};
    gemui::Button listen_{"Listen"}, edit_{"Edit"}, tools_{"Tools"}, shapes_{"Shapes"}, rows_{"Rows"},
        lib_{"Library"}, copyTo_{"Copy to"}, trk_{"Tracker"};
    ModTracker tracker_;
    int listenNote_ = -1, listenTrack_ = -1;  // the MIDI note held by Listen and its track; -1: none
    int listenTable_ = 0;                     // the pitch table of the bank it plays, 0: the sound's rows
    int play_ = -1, playNoise_ = -1, playVol_ = -1;  // steps playing, from the engine status (-1: none)
    bool playRel_ = false;                           // the release part is playing
    // The clipboard of steps (Edit menu), the same length in the three rows.
    struct Clip {
        std::vector<int8_t> pitch;
        std::vector<uint8_t> noise, volume;
    };
    std::optional<Clip> clip_;
    int trkFirst_ = 0, trkCol_ = 0;  // tracker view: first line shown, column of the cursor
    int trkFollowed_ = -1;  // cursor line the view last scrolled to; the wheel scrolls freely until it moves
    bool trkNeg_ = false;  // '-' typed on a zero pitch: the next digit goes down
    int selA_ = -1, selB_ = -1;  // selected steps, unordered; -1: none
    SequencesPanel seqx_{m_};
    LfoPanel lfo_{m_, 0}, lfo2_{m_, 1};
    OkCancel okCancel_;
    std::vector<std::pair<int, ymengine::TrackPatch>> insTouched_;  // the instruments the table was copied to while open (Cancel)
    bool bankTouched_ = false;  // a pitch table of the bank was shown while open: Cancel puts the bank back
};

}  // namespace stym::pluginui
