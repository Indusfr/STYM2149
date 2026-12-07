// STYM2149 — pluginui: Arpeggiator window (#arpWin of the prototype), arpeggio of the focused track
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// On / Off (not applicable on a percussion track), mode (Up, Down, UpDn, Order, Random, Table), rate in Hz with Track
// and Land, or a menu of divisions of the MIDI clock or of the tempo with "MIDI ext" or Sync, octaves (except
// in Table mode), and in Table
// mode: number of steps, menu of the 39 chords that fills the table, grid of 16 steps by 25 semitones (#arpgrid).
// Additions (Indus, 16/11/2026, the 13 points retained): Latch and Key sync, Swing while synced, four
// octaves and their direction, the modes Converge, Diverge, UpDn+ (the ends repeated) and Walk, offsets -12 to +24, a
// volume, a gate and a ratchet per step (rows under the table, shown in every mode with the step played, a click
// plays the step), the table's tools (shift, transpose, reverse, mirror, copy, paste; drawn with the mouse), a library
// of tables, and the * of what STYMREPL does not play (the whole arpeggiator: the ARP row of a Replay BIN).
// Positions and sizes: the prototype's CSS boxes at 100 % (window at 80, 100, as wide as its content).
//
// On and rate are host parameters (ArpOn, the track's ArpRate); the division is a setting of the project in the state
// (GlobalParams::arpDivision); mode, octaves, Track, Land and table live in the non-automatable state
// (ymengine::TrackArp). Each setting is one undo step of the track.
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "pluginui/OkCancel.h"
#include "plugincore/Parameters.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/Widgets.h"
#include "ymengine/Params.h"

namespace stym::pluginui {

class MainWindow;

// The Table mode's grid (.seqgrid.arpgrid): 2 px line, 26 px label column ("+24" at the top to "-12" at the bottom
// now, in the
// small font), 16 columns of 20 px and 37 rows of 7 px separated by a 1 px black rule. Cell: white, #E8E8E8 every 4
// steps (.qtr), the row of +0 in #E8E8E8 too; table note (.onc) black with a white edge at the top, bottom and left;
// played step (.play) green, #005500 on a note; beyond the length (.dim) at 35 % over black; keyboard cursor (.cur):
// green frame inside the border.
class ArpGrid : public gemui::Widget {
public:
    // Offsets -12 to +24 (+0 to +24 before, the prototype +0 to +15). Row 0 at the top is +24.
    static constexpr int kSteps = ymengine::kArpSteps;
    static constexpr int kTop = ymengine::kArpOffsetMax, kRows = ymengine::kArpOffsetMax - ymengine::kArpOffsetMin + 1;
    static constexpr int kLabelW = 26, kCellW = 20, kCellH = 7, kBorder = 2;  // pixels; 1 px rule between cells
    static constexpr int kWidth = kBorder * 2 + kLabelW + kSteps * (kCellW + 1);    // 366
    static constexpr int kHeight = kBorder * 2 + kRows * kCellH + (kRows - 1);     // 299
    static constexpr gemui::Color kQtr = gemui::rgb(0xE8, 0xE8, 0xE8);        // every 4th step and the +0 row
    static constexpr gemui::Color kPlayNote = gemui::rgb(0x00, 0x55, 0x00);   // the played step's note
    static constexpr gemui::Color kPlayMono = gemui::rgb(0xA8, 0xA8, 0xA8);   // the played step in monochrome
    static constexpr int offsetOf(int row) noexcept { return kTop - row; }    // row -> semitones
    static constexpr int rowOf(int offset) noexcept { return kTop - offset; }  // semitones -> row

    // Table, length, played step (-1: none) and cursor (step, row 0 at the top = +24). The grid only draws this copy;
    // repaints only on a change.
    void setState(const std::array<int8_t, kSteps>& table, int length, int play, int cursorStep, int cursorRow);
    // Rectangle of a cell (step, row) on the desktop.
    gemui::Rect cellRect(int step, int row) const noexcept;

    // Press on a cell of a step within the length, then each step the pointer is dragged over (drawn): offset
    // to write at that step; `first`: the press.
    std::function<void(int step, int offset, bool first)> onWrite;

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;

private:
    // Step and row of the cell under p, -1 on a rule or the label column; `clamp`: the nearest cell (a drag).
    int stepAt(gemui::Point p, int* row, bool clamp = false) const noexcept;

    std::array<int8_t, kSteps> table_{};  // offset of each step in semitones
    int length_ = 0, play_ = -1, curStep_ = 0, curRow_ = kTop;
    int lastStep_ = -1, lastRow_ = -1;  // cell drawn last in a drag
};

// The rows of the steps under the table: VOL (0 to 15, a bar), GAT (10 to 100 %, a bar), RAT (1 to 4
// notes in the step), shown in every mode with the step played (green). Click or drag in a cell of VOL or GAT: the
// height of the pointer in it sets the value; RAT: a click turns 1 to 4 (right click backwards), a drag gives the
// others the value of the first. A click also plays the step (onAudition).
class ArpRows : public gemui::Widget {
public:
    static constexpr int kSteps = ymengine::kArpSteps, kRows = 3, kVol = 0, kGate = 1, kRatchet = 2;  // row indexes
    static constexpr int kLabelW = ArpGrid::kLabelW, kCellW = ArpGrid::kCellW, kCellH = 16, kBorder = 2;
    static constexpr int kWidth = ArpGrid::kWidth;
    static constexpr int kHeight = kBorder * 2 + kRows * kCellH + (kRows - 1);  // 54

    void setState(const ymengine::TrackArp& a, int play);  // a copy of the arpeggio; repaints only on a change
    gemui::Rect cellRect(int step, int row) const noexcept;  // on the desktop
    // Value of a row at a step.
    static int value(const ymengine::TrackArp& a, int row, int step) noexcept;

    std::function<void(int row, int step, int value)> onSet;  // a value to write (the window clamps and stores it)
    std::function<void(int step)> onAudition;                 // a left click: play the step
    // A right click on a VOL or GAT cell: the Piano Roll's box of that row, opened by the window.
    std::function<void(int row, int step, const gemui::Rect& cell)> onMenu;

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;
    std::string tipAt(gemui::Point p) const override;  // the row's tooltip, its label and its cells

private:
    // Step and row under p (-1: none), *fy the pointer's height in the cell, 0 at the top to 1 at the bottom.
    int stepAt(gemui::Point p, int* row, double* fy) const noexcept;
    int valueAt(int row, double fy) const noexcept;  // VOL 0-15, GAT 10-100 in steps of 5, from the height

    ymengine::TrackArp arp_;
    int play_ = -1;
    int dragRow_ = -1, dragValue_ = 0;  // the row of the drag and, for RAT, the value given to the other steps
};

// The Arpeggiator window, a member of MainWindow (message thread); it always shows the focused track.
class ArpWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 80, kY = 100;  // opening position on the desktop (#arpWin: left 80, top 100)

    explicit ArpWindow(MainWindow& main);

    // Opens the window in front of the others (openArpWin).
    void show();
    // The title (even while closed), then every control from the focused track's parameters and arpeggio, and the
    // layout. Called by MainWindow::refresh.
    void refresh();
    // The step the engine plays (EngineStatus::arpStep), green in the grid and the rows.
    void refreshEngineStatus(const plugin::EngineStatus& t);

    // Table from the keyboard, with the window in front and the arpeggio on (the prototype's keydown handler): arrows
    // (without Shift) for the cursor, Enter to write the step (the length grows up to it). true = key taken.
    bool tableKey(const gemui::KeyEvent& e);

    // Rectangle of a control by the prototype's id (captures, tests): "arpWin", "arpOn", "arpModeSel", "arpRate",
    // "arpRatev", "arpGlideRate", "arpLand", "arpDiv", "arpOct1" to "arpOct4", "arpLen", "arpLenv", "chordSel",
    // "arpgrid"; "arpLatch", "arpKeySync", "arpSwing", "arpSwingv", "arpOctDir", "arpTools", "arpLib",
    // "arpRows", "arpNote".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    const ArpGrid& grid() const noexcept { return grid_; }
    const ArpRows& rows() const noexcept { return rows_; }

    // also those of the menus (tests).
    enum class Tool { ShiftLeft, ShiftRight, Up, Down, OctaveUp, OctaveDown, Reverse, Mirror, Copy, Paste };
    // One undo step of the track (Copy none). Shift and Reverse move the four rows over the length; Up, Down and the
    // octaves transpose the offsets (clamped); Mirror turns them upside down between the lowest and highest used.
    void tool(Tool t);
    void setStepValue(int row, int step, int value);  // a row of ArpRows
    void audition(int step);                          // the step played on the focused track
    void saveToLibrary(const std::string& name);  // '|' and control characters removed; a name already there replaced
    void loadFromLibrary(int index);              // the table and its rows (not the mode) into the focused track
    void removeFromLibrary(int index);
    std::vector<std::string> libraryNames() const;  // sorted by name, as saved

private:
    void build();   // creates the widgets, their MIDI-learn ids and tooltips
    void wire();    // On and Rate to host parameters, the rest to editArp; Division to the project's GlobalParams
    void layout();  // rows of controls, the grid (Table mode) and the step rows; resizes the window
    bool drum() const noexcept;  // the focused track is a percussion track (no arpeggio)
    bool on() const noexcept;  // On state shown (Off on a percussion track)
    const ymengine::TrackArp& arp() const noexcept;
    // Changes the focused track's arpeggio in the state, one undo step of the track.
    void editArp(const std::function<void(ymengine::TrackArp&)>& fn);
    void setLength(int n);  // clamped to 1-16; no change, no undo step
    void refreshGrid();     // the grid's and the rows' copies, with the cursor from EditorSession (arpCur, arpRow)
    // The library: one table a line in the preference "arpLibrary": name|length|offsets|volumes|gates|
    // ratchets, the values of the 16 steps separated by commas.
    struct LibEntry {
        std::string name;
        ymengine::TrackArp arp;
    };
    std::vector<LibEntry> library() const;
    void storeLibrary(const std::vector<LibEntry>& lib);

    MainWindow& m_;  // owner
    gemui::Button on_{"Off"};  // a check box after labOn_ (Indus, 19/11/2026)
    gemui::Label labOn_{"On"};
    gemui::Label hint_{"50 Hz = VBL rate", 12};
    gemui::Label labMode_{"Mode"}, labRate_{"Rate"}, labDiv_{"Division"}, labOct_{"Octaves"}, labSteps_{"Steps"};
    gemui::Button mode_;
    gemui::Button sync_{"Sync"};  // Arp Sync: Rate in Hz, or the tempo with Division
    gemui::Slider rate_;
    gemui::ValueField ratev_;
    gemui::Label hz_{"Hz"};
    gemui::Button track_{"Track"}, land_{"Land"};
    gemui::Button div_;  // division: a menu button, without Tick with Sync
    gemui::Button oct_;  // a menu of 1 to 4 octaves (Indus, 23/11/2026 15:28, point 8; four buttons before)
    gemui::Button octDir_;  // Up, Down, Both
    gemui::Slider len_;
    gemui::ValueField lenv_;
    gemui::Button chord_{"Chord..."};
    ArpGrid grid_;
    gemui::Label gridHint_{"Semitone offsets, applied to the last played note.", 12};
    gemui::Button latch_{"Latch"}, keySync_{"Key sync"};
    gemui::Label labSwing_{"Swing"}, pct_{"%"};
    gemui::Slider swing_;
    gemui::ValueField swingv_;
    gemui::Button tools_{"Tools"}, lib_{"Library"};
    // The switches' names, their boxes after them in a column at the right.
    SwitchLabel labSync_{"Sync"}, labTrack_{"Track"}, labLand_{"Land"}, labLatch_{"Latch"}, labKeySync_{"Key sync"};
    ArpRows rows_;
    gemui::Label note_{"* STYMREPL: Random and Walk play Up, VOL 0 or 15, no GAT, RAT.", 12};
    std::optional<ymengine::TrackArp> clip_;  // Copy
    int play_ = -1;  // played step (engine status)
    OkCancel okCancel_;
};

}  // namespace stym::pluginui
