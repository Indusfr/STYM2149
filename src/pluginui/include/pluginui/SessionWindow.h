// STYM2149 — pluginui: Session window, the clips of the tracks launched on a grid (Indus, 16/11/2026)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// After the Session view of Ableton Live (Indus, card of 16/11/2026 16:17: a clip is the pattern of one track): one
// column per track, one row per pattern of a bank (8 rows, the 8 patterns of the bank, as the 8 × 8 pads of a grid
// controller). A press on the ▶ of a cell launches the pattern on that track at the next boundary of the launch
// quantization (Launch: the loop of the pattern played, a bar, a beat or at once; Legato: from the position of the clip
// it replaces); a press on the ▶ of an empty cell or on the ■ of a column stops the track there; the first column (a
// scene) launches its pattern on all the tracks. Arrangement goes back to the pattern played or the Song on all the
// tracks, at once. Stopped, a launch starts the sequencer. The tracks of the engine each play their own pattern
// (Engine::sessionLaunch); the grid shows the ones playing (black, white ▶, their progress below) and the ones waiting
// (framed, ▶ hollow).
//
// The 13 additions of Indus, 16/11/2026 17:36: the launch quantization and legato (1, 9), Capture, which
// writes each combination of clips played as a pattern at the end of the Song (2), the progress of the clips (3), M
// and S of each column (4), a double click that opens the Piano Roll (Alt: the Tracker) on the cell (5), the keyboard
// (6), the session kept in the project (7), the follow actions of the patterns in the menu of a scene (8), copy and
// drag of a cell (10), the names and colours of the patterns on the scenes (11), the scenes and the navigation on the
// grid controller (12), MIDI learn of the scenes and Program Change n for the scene of pattern n (13).
#pragma once
#include <algorithm>
#include <array>
#include <bitset>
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
#include "pluginui/ToolBar.h"
#include "pluginui/Widgets.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/ControllerScript.h"
#include "plugincore/Controllers.h"
#include "plugincore/GridController.h"
#include "ymengine/Engine.h"
#include "ymseq/Pattern.h"
#include "ymseq/Project.h"

namespace stym::pluginui {

class MainWindow;

// The grid: header of the track names, 8 rows of cells, the row of the ■ (stop) of the tracks, the row of their M and
// S.
class SessionGrid : public gemui::Widget {
public:
    static constexpr int kCols = 8, kRows = 8;                 // tracks and patterns shown at the least
    // Patterns shown at the most: as many rows as the grid's height holds (Indus, 19/11/2026 06:04), from the
    // first of the bank chosen, the others after it in order.
    static constexpr int kMaxRows = 64;
    // Tracks shown at the most: as many as the grid's width holds (Indus, 18/11/2026 06:24).
    static constexpr int kMaxCols = 32;
    static constexpr int kCellW = 72, kCellH = 18, kSceneW = 82, kHeadH = 16, kGap = 2;
    // The groove between the scenes and the tracks (Indus, 21/11/2026 03:51, choice D), taken from the
    // scene column's width.
    static constexpr int kSceneSep = 6;
    static constexpr int kLaunchW = 16;                        // the ▶ of a cell, at its left: the launch
    // The stops and the M/S: under the last row shown (cellRect's numbers for them, whatever the rows shown).
    static constexpr int kStopRow = 1000, kMuteRow = 1001, kLevelRow = 1002;
    static constexpr int kFoot = 3;  // the rows under the patterns: stops, M and S, Level
    // Sizes of the cells (Indus, 18/11/2026 07:24): fixed whatever the window's size, chosen among four
    // (Medium: kCellW × kCellH); the window shows more tracks when wider, never bigger cells.
    static constexpr int kSizes = 4, kMedium = 1;
    static constexpr std::array<int, kSizes> kSizeW = {56, kCellW, 96, 120}, kSizeH = {14, kCellH, 24, 30};
    static constexpr int cellW(int size) noexcept { return kSizeW[size_t(std::clamp(size, 0, kSizes - 1))]; }
    static constexpr int cellH(int size) noexcept { return kSizeH[size_t(std::clamp(size, 0, kSizes - 1))]; }
    static constexpr int sceneW(int size) noexcept { return cellW(size) + kSceneW - kCellW; }
    // Width of `cols` tracks and height of the grid, in cells of `size`.
    static constexpr int widthFor(int cols, int size) noexcept { return sceneW(size) + cols * (cellW(size) + kGap); }
    static constexpr int heightFor(int size) noexcept { return kHeadH + kGap + (kRows + kFoot) * (cellH(size) + kGap); }
    // The 16 × 8 font (Indus, 18/11/2026 08:33, as the Tracker's): the header and the rows at least 20 px.
    static constexpr int kBigH = 20;
    static constexpr int headH(bool big) noexcept { return big ? kBigH : kHeadH; }
    static constexpr int rowH(int size, bool big) noexcept { return std::max(cellH(size), big ? kBigH : 0); }
    static constexpr int heightFor(int size, bool big, int rows = kRows) noexcept {
        return headH(big) + kGap + (rows + kFoot) * (rowH(size, big) + kGap);
    }
    // Rows of patterns a grid `h` px high holds: kRows at the least, kMaxRows at the most.
    static constexpr int rowsFor(int h, int size, bool big) noexcept {
        return std::clamp((h - headH(big) - kGap) / (rowH(size, big) + kGap) - kFoot, kRows, kMaxRows);
    }
    static constexpr int kWidth = kSceneW + kCols * (kCellW + kGap);
    static constexpr int kHeight = kHeadH + kGap + (kRows + kFoot) * (kCellH + kGap);
    // Tracks a grid `w` px wide holds in cells of `size`: kCols at the least, kMaxCols at the most.
    static constexpr int colsFor(int w, int size = kMedium) noexcept {
        return std::clamp((w - sceneW(size)) / (cellW(size) + kGap), kCols, kMaxCols);
    }

    // What a cell shows (filled by SessionWindow::refresh).
    enum class Cell : uint8_t { None, Empty, Clip, Queued, Playing, Stopping };
    // Everything the grid draws, built by SessionWindow from the project and the engine status; the grid writes
    // nothing.
    struct View {
        int cols = kCols;                           // tracks shown (colsFor the grid's width, the mode's tracks at most)
        int rows = kRows;                           // patterns shown (rowsFor the grid's height)
        std::array<std::string, kMaxCols> names{};  // the tracks; empty: no track there
        std::array<std::string, kMaxRows> sceneNames{};  // the patterns (their name, or "A1"); empty: none there
        std::array<std::array<Cell, kMaxCols>, kMaxRows> cells{};
        std::array<std::array<uint8_t, kMaxCols>, kMaxRows> progress{};  // a playing clip: how far, 1 to 255; 0 none
        std::array<bool, kMaxRows> sceneQueued{}, scenePlaying{};
        std::array<bool, kMaxCols> stopQueued{}, stopped{}, mute{}, solo{};
        // Each track's level, 0 to 100 as the Mixer's fader, and its meter in % of the bar: the level, the
        // held peak and the clip of the Mixer's meters (TrackVu).
        std::array<uint8_t, kMaxCols> level{}, meter{}, hold{};
        std::array<bool, kMaxCols> clip{};
        // The meters and the sliders shown: the options Session VU meters and volume sliders; one alone sits
        // centred in the Level row, which stays empty without both.
        bool vu = true, slider = true;
        // The colours of the Color look (0: none): the tracks' on their names and clips, the patterns' on the scenes.
        std::array<gemui::Color, kMaxCols> trackTint{};
        std::array<gemui::Color, kMaxRows> sceneTint{};
        int selCol = -1, selRow = -1;  // the cell selected by the keys, when shown (not after a click)
        // The scene launched while its clips wait for the end of those played: it framed; the frame
        // of the clips is that of each cell waiting (Cell::Queued), launched by a click, a scene or a pad.
        int selScene = -1;
        // Show controller (Indus, 18/11/2026 08:14-08:19): the cells the pads cover (ctrlCols columns from the
        // first, ctrlRows rows from the top; 0: no frame) with the scenes when its last column launches them, and the
        // cells and scenes whose pad is held.
        int ctrlCols = 0, ctrlRows = 0;
        bool ctrlScenes = false;
        std::array<std::array<bool, kMaxCols>, kMaxRows> held{};
        std::array<bool, kMaxRows> sceneHeld{};
        // The notes of the cells (Indus, 25/11/2026 04:11): a folded corner, the note as the cell's tooltip,
        // its start in the cell at the Large and Extra large sizes. Only the cells that have one, by row * kMaxCols +
        // column in order, so that a view stays small to build, copy and compare (A-12).
        std::vector<std::pair<int, std::string>> notes;
        // The Song's automation curves (Indus, 26/11/2026 06:22-07:13): an « A » on the name of a track whose
        // parameters have curves, full while the option Curves is on, hollow otherwise; on a trigger whose clip has
        // curves (its pattern in the Song), 1 full: it plays them (now, next, or when launched), 2 hollow: it does not
        // (its rule, or launched the other way with Alt); 0 none.
        std::array<bool, kMaxCols> automated{};
        bool curvesOn = false;
        std::array<std::array<uint8_t, kMaxCols>, kMaxRows> curves{};
        static constexpr int noteKey(int row, int col) noexcept { return row * kMaxCols + col; }
        std::string_view noteAt(int row, int col) const noexcept {
            const int key = noteKey(row, col);
            const auto it = std::lower_bound(notes.begin(), notes.end(), key,
                                             [](const std::pair<int, std::string>& a, int k) { return a.first < k; });
            return it != notes.end() && it->first == key ? std::string_view(it->second) : std::string_view();
        }
        bool operator==(const View&) const = default;
    };
    // Repaints only when the view differs from the one drawn.
    void setView(const View& v);
    const View& view() const noexcept { return view_; }
    // Size of the cells, 0 (Small) to kSizes - 1 (Extra large).
    void setCellSize(int size);
    int cellSize() const noexcept { return size_; }
    // The font of the cells: 8 × 8 (false) or 16 × 8.
    void setBigFont(bool big);
    bool bigFont() const noexcept { return big_; }

    // Cells on the desktop (tests, captures): row -1 is the header, kStopRow the stops, kMuteRow the M and S; col -1
    // the scenes.
    gemui::Rect cellRect(int col, int row) const noexcept;

    // A press on the ▶ of a cell, a stop (row kStopRow); a press elsewhere in a cell selects it; M (solo false) or S.
    std::function<void(int col, int row)> onCell, onSelect;
    // The keys held at the press that calls onCell (Alt: the clip's curves the other way).
    gemui::Modifiers pressMods{};
    std::function<void(int col, bool solo)> onMuteSolo;
    // The Level row: a press or a drag on a track's slider, its value 0-100 and whether it starts the
    // gesture (one undo step); a double click, its default (value -1).
    std::function<void(int col, int value, bool start)> onLevel;
    // A right click on a track's Level slider: the menu of the Mixer's fader (Indus, 21/11/2026 05:13).
    std::function<void(int col, gemui::Point at)> onLevelMenu;
    std::function<void(int col, int row, gemui::Modifiers mods)> onOpen;      // a double click on a cell
    std::function<void(int col, int row, gemui::Point at)> onCellMenu;          // a right click on a cell
    std::function<void(int fromCol, int fromRow, int toCol, int toRow)> onDrop;  // a cell dragged onto another
    // A cell dragged out of the grid, dropped at `at` (desktop): onto the Sequencer, a variation there.
    std::function<void(int col, int row, gemui::Point at)> onDropOut;

    // gemui::Widget overrides: drawing, a press (launch, stop, select, M, S), a drag of a cell onto another (copy), a
    // double click (open).
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override { drag_ = false; dragging_ = false; }
    void mouseDoubleClick(const gemui::MouseEvent& e) override;
    // A cell's note, otherwise the grid's tooltip.
    std::string tipAt(gemui::Point p) const override;

private:
    void paintController(gemui::Painter& p) const;  // the frame of the cells a controller covers
    // Cell under p: col -1 the scenes, row -1 the header, kStopRow and kMuteRow; false outside.
    bool hit(gemui::Point p, int& col, int& row) const noexcept;
    View view_;
    int size_ = kMedium;
    bool big_ = false;
    int levelCol_ = -1;  // the Level slider dragged, -1 none
    int levelValue(int col, int x) const noexcept;
    // The look of the Mixer's M and S (Indus, 21/11/2026 03:34): a button of its own drawn at each place.
    gemui::Button msLook_{"M"};
    bool drag_ = false, dragging_ = false;
    int dragCol_ = -1, dragRow_ = -1;
    gemui::Point dragFrom_{};
};
static_assert(SessionGrid::colsFor(SessionGrid::kWidth) == SessionGrid::kCols &&
              SessionGrid::colsFor(SessionGrid::kWidth + SessionGrid::kCellW + SessionGrid::kGap) == SessionGrid::kCols + 1 &&
              SessionGrid::widthFor(SessionGrid::kCols, SessionGrid::kMedium) == SessionGrid::kWidth &&
              SessionGrid::heightFor(SessionGrid::kMedium) == SessionGrid::kHeight);

// The controller drawn small (point 3): one square per pad in the colour of its light (yellow a clip, green
// playing, blinking while it waits, red stopping), a held pad pressed in; the navigation row and the scenes column
// marked.
class SessionPads : public gemui::Widget {
public:
    static constexpr int kPad = 12, kGap = 2;
    // Sizes of a pad (Indus, 19/11/2026 06:13): Small to Extra large, Medium kPad, as the cells'.
    static constexpr std::array<int, 4> kPadSizes = {8, kPad, 18, 24};
    static constexpr int padSize(int size) noexcept { return kPadSizes[size_t(std::clamp(size, 0, 3))]; }
    struct View {
        int rows = 0, cols = 0;
        int pad = kPad;  // side of a pad in pixels
        plugin::GridLights lights;
        std::vector<gemui::Color> tints;  // the track colour of each pad (0: none), Color look
        std::vector<bool> held;
        bool nav = false, scenes = false, blinkOn = false;
        std::string name;
        bool operator==(const View&) const = default;
    };
    void setView(const View& v);
    const View& view() const noexcept { return view_; }
    // Size for a grid of rows × cols, its name above.
    static int widthFor(int cols, int pad = kPad) noexcept { return std::max(cols * (pad + kGap) - kGap, 8 * 8); }
    static int heightFor(int rows, int pad = kPad) noexcept { return 12 + rows * (pad + kGap) - kGap; }
    void paint(gemui::Painter& p) override;

private:
    View view_;
};

// A scene of the grid (its first column): a button that MIDI learn can learn ("sessionScene1" to 8), the grid painting
// it.
class SessionScene : public gemui::Button {
public:
    // Drawn by the grid; the button only carries the id that MIDI learn uses.
    SessionScene() : gemui::Button("") {}
    void paint(gemui::Painter&) override {}
};

class SessionWindow;

// The Song's column at the left of the scenes (Indus, 26/11/2026 09:04, « Quand song est activé dans Session,
// la session joue la song (cas actuel) donc, ce n'est pas déconnant d'avoir une colonne song comme dans le tracker »):
// shown while the Session's Song button is lit (Song mode), the Song's entries one per row of the grid, the one played
// in reverse video (green while it plays); a click jumps to an entry, the wheel scrolls. The Loops read as the
// Tracker's order list says (orderLabel, the preference "loopArrows").
class SessionSongList : public gemui::Widget {
public:
    explicit SessionSongList(SessionWindow& w) : w_(w) {}
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    std::string tipAt(gemui::Point p) const override;
    int entryAt(gemui::Point p) const;  // -1: none
    gemui::Rect rowRect(int r) const;   // row r of the grid (0: the first pattern row), in this column
    int first = 0;                      // first entry shown

private:
    SessionWindow& w_;
    int seen_ = -1;  // the entry played at the last paint: kept in view when it changes
};

class ControllerLink;

class SessionWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 150, kY = 120;

    // Builds and wires the controls; the grid controller chosen last is opened by tickGrid.
    explicit SessionWindow(MainWindow& main);
    ~SessionWindow() override;  // the controller's lights off

    // Opens the window in front, read again.
    void show();
    // Follows the project (patterns, tracks); nothing while closed.
    void refresh();
    // Follows the engine (clips playing and waiting): the grid, the session kept in the project, Capture.
    void refreshEngineStatus(const plugin::EngineStatus& t);
    const SessionSongList& songList() const noexcept { return songList_; }  // the Song's column

    // A press on the grid, as SessionGrid::onCell (also the grid controllers): col -1 a scene, row kRows a stop.
    void press(int col, int row, bool flip = false);  // flip: Alt, the curves the other way
    // Bank of the patterns shown (rows) and first track shown (columns, a multiple of 8); setBank and setFirstTrack
    // clamp and refresh.
    int bank() const noexcept { return bank_; }
    int firstTrack() const noexcept { return first_; }
    void setBank(int b);
    int patternAt(int row) const noexcept;  // the pattern of a row of the grid, -1 past the last
    void setFirstTrack(int t);

    // The cell selected (a track and a pattern, -1 none), which the keyboard moves, launches, copies and clears.
    void select(int track, int pattern, bool keys = false);  // keys: framed
    int selectedTrack() const noexcept { return selT_; }
    // The toolbar, shown by Toolbar (preference sessionToolbar): the cell menu's actions and the
    // follow actions of its scene, on the cell selected.
    bool toolbarShown() const;
    ToolBar& toolbar() noexcept { return toolbar_; }
    // The BPM and TK sliders and their values (tests, captures).
    gemui::Slider& bpmSlider() noexcept { return bpm_; }
    gemui::Slider& tkSlider() noexcept { return tk_; }
    gemui::ValueField& bpmValue() noexcept { return bpmv_; }
    gemui::ValueField& tkValue() noexcept { return tkv_; }
    // The cell menu's entries (Note, Copy, Paste, Clear, the editors, the curves) and a scene's follow actions.
    std::vector<gemui::MenuItem> cellItems(int track, int pattern);
    std::vector<gemui::MenuItem> followItems(int pattern);
    int selectedScene() const noexcept { return selScene_; }
    void selectScene(int pattern);
    int selectedPattern() const noexcept { return selP_; }
    // For the Piano Roll and the Tracker in Session: the clip track t plays (-1 stopped; outside the
    // Session view, the pattern played) and the one it waits for (-1 a stop, -2 nothing), as the last engine status
    // said; whether the Session view plays; a clip launched (a cell's ▶), a track stopped, a scene launched.
    int playingClip(int t) const noexcept { return t >= 0 && t < ymseq::kTracks ? clipOf(t) : -1; }
    int queuedClip(int t) const noexcept { return t >= 0 && t < ymseq::kTracks ? nextOf(t) : -2; }
    bool sessionPlays() const noexcept { return haveSeq_ && seq_.session && seq_.playing; }
    // evenEmpty: launched though the track has no notes there (the Piano Roll's Overdub records into it).
    void launchClip(int track, int pattern, bool evenEmpty = false) {
        if (!evenEmpty) launchCell(track, pattern);
        else if (track >= 0 && track < tracks() && pattern >= 0 && pattern < ymseq::kPatterns) launch(track, pattern);
    }
    void stopTrack(int track) {
        if (track >= 0 && track < tracks()) launch(track, -1);
    }
    void launchScene(int pattern);
    // The keys of the window in front: arrows, Enter (launch), Delete (clear), Ctrl+C / Ctrl+V, 1 to 8 (the
    // scenes of the bank), 0 (stop all). True when taken.
    bool key(const gemui::KeyEvent& e);
    // The steps of a track in a pattern copied to another track or pattern (the same lane, shared): an undo step.
    void copyCell(int fromTrack, int fromPattern, int toTrack, int toPattern);
    // Clears the steps of a track in a pattern (the lane dropped), one undo step of that pattern.
    void clearCell(int track, int pattern);
    // The note of a cell: "" none; setNote keeps it in the project ("" removes it), kNoteMax characters.
    std::string noteOf(int track, int pattern) const;
    void setNote(int track, int pattern, const std::string& text);
    // The menu of a right click on a cell: its note, then copy, paste, clear and the editors.
    void cellMenu(int track, int pattern, gemui::Point at);
    // Ctrl+C and Ctrl+V of a cell: its steps and its note.
    void copyToClipboard(int track, int pattern);
    void pasteClipboard(int track, int pattern);
    // Opens the cell in the Piano Roll (the Tracker with `tracker`): its track focused, its pattern chosen.
    void openCell(int track, int pattern, bool tracker);
    // Rec (Indus, 25/11/2026 04:16; Capture before): each combination of clips played becomes an entry
    // of the Song, its pattern holding the combination (an existing one when it is the same), repeated while it plays;
    // the take follows the changes at their step (a part of a loop: a pattern that long), the silences as Rests. A
    // take is one undo step of the Song; it is added at its end, or replaces it (recReplace, the menu of Rec), which
    // empties it once for each time Rec is armed (A-3).
    void setCapture(bool on);
    bool capture() const noexcept { return capture_; }
    // The snapshots: the clip of each track kept under a name (takeSnapshot: the clips playing, or those
    // waiting, or those kept in the project when stopped); launchSnapshot launches them; snapshotsToSong writes each
    // in order as an entry at the end of the Song (one undo step). takeSnapshot: false past kSnapshotsMax
    // (A-10).
    bool takeSnapshot(const std::string& name);
    void launchSnapshot(int k);
    void snapshotsToSong();

    // Grid controller: a generic grid of notes (plugincore/GridController.h), its rows × columns and first
    // note set in the controller's menu and kept for its port (preference "grid:<port>" = "rows,cols,note,options").
    // The port opened ("" closes it; false if it cannot be), read at each tick of the main window: a pad is the cell of
    // the track first + its column and the pattern of the bank + its row (on into the next banks), its light following
    // the cell, opened or not. Options: its last column the scenes, its top row the navigation (bank -, bank +,
    // tracks -, tracks +, stop all, arrangement). The port chosen is kept as the preference "gridPort": opened again
    // with its settings at the next start and each time it is plugged back in.
    bool openController(const std::string& port);
    // Layout of the controller (rows, columns, first note) and its options (last column for the scenes, top row for the
    // navigation), kept for its port; tickGrid, called at each tick of the main window, opens the port when it comes
    // back, reads its pads and blinks the waiting clips; gridLights: the light of every pad.
    void setLayout(const plugin::GridLayout& g);
    void setControllerOptions(bool scenes, bool nav);
    const plugin::GridLayout& controllerLayout() const noexcept { return layout_; }
    void tickGrid();
    const std::string& gridPort() const noexcept { return gridPort_; }  // the grid's port ("" none)
    plugin::GridLights gridLights() const;
    // The track colour of each pad (0: none, 1-16), as gridLights (Indus, 19/11/2026 15:07).
    plugin::GridTints gridTints() const;
    // The controller's file used for the port open (plugincore/Controllers.h): the one chosen in the
    // controller's menu (preference "ctrl:<port>": its id, "-" for none), otherwise the one whose ports match. Its grid
    // replaces the layout, its init messages are sent when the port opens and its exit messages when it closes, its
    // map takes the messages the script leaves, then the pads; its script runs (ControllerScript), its errors and
    // print()s kept in controllerLog. controllersChanged: the files read again, the port opened again with them.
    const plugin::ControllerDef* controllerDef() const noexcept { return cdef_ ? &*cdef_ : nullptr; }
    const plugin::ControllerScript* controllerScript() const noexcept { return script_.get(); }
    const std::vector<std::string>& controllerLog() const noexcept { return ctrlLog_; }
    void controllersChanged();
    void setControllerFile(const std::string& id);  // "" automatic, "-" none
    // A press on pad (col, row from the top) of the controller, and its release (held, its cell pressed in).
    void padPress(int col, int row);
    void padRelease(int col, int row);

    const SessionGrid& grid() const noexcept { return grid_; }
    const SessionPads& pads() const noexcept { return pads_; }
    // The bars on the edges: the banks, the tracks.
    const gemui::ScrollBar& bankBar() const noexcept { return vbar_; }
    const gemui::ScrollBar& trackBar() const noexcept { return hbar_; }
    SessionGrid& grid() noexcept { return grid_; }
    // Rectangle of a control by id: "sessionWin", "sessionGrid", "sessionArr", "sessionStop", "sessionBank",
    // "sessionTracks", "sessionBankL", "sessionBankR", "sessionBankA" to "sessionBankD" (the 4 banks of the group
    // shown), "sessionTrkL", "sessionTrkR", "sessionCtrl", "sessionQuant", "sessionLegato", "sessionPc",
    // "sessionSong", "sessionRec", "sessionSnapshots", "sessionSize", "sessionShowCtrl", "sessionPadSize",
    // "sessionPads", "sessionVBar", "sessionHBar", "sessionScene1" to the last row shown (O-A14).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

private:
    TrackVu vu_;  // the tracks' meters of the Level row, from the engine's peaks
    // build creates the controls, wire connects them, layout places them.
    void build();
    void wire();
    void layout();
    // The natural size (layout), and the room added with the size box.
    int minWidth() const override { return minW_; }
    int minHeight() const override { return minH_; }
    int minW_ = 0, minH_ = 0, extraW_ = 0, extraH_ = 0;
    int rows_ = SessionGrid::kRows;  // patterns shown: as many as the grid's height holds
    bool relayout_ = false;  // layout() again with the room the desktop allows
    // Tracks shown: as many as the grid's width holds, the mode's tracks at most (8 at the least); the pages
    // of the < > arrows step by it.
    int cols_ = SessionGrid::kCols;
    void launch(int track, int pattern, bool flip = false);  // track -1: all (a scene); pattern -1: stop
    // Tracks of the voice mode (1 to 32).
    int tracks() const noexcept;
    // The grid's view from the project and the last status (buildView); updateView sends it to the grid and to the
    // controller's lights.
    SessionGrid::View buildView();
    void updateView();
    // State of the cell of track and pattern: no track, empty, a clip, queued, playing, stopping.
    SessionGrid::Cell cellOf(int track, int pattern) const;
    // Clip that track plays (-1: stopped; outside the Session view, the pattern played), and the clip queued next (-1:
    // a stop, -2: nothing).
    int clipOf(int track) const noexcept;
    int nextOf(int track) const noexcept;
    // A launch from a cell: its pattern, or a stop when the cell has no notes.
    void launchCell(int track, int pattern, bool flip = false);
    // Sends the lights that changed to the controller.
    void lightGrid();
    // Controller layout kept for `port` (preference "grid:<port>"), and its options; saveLayout writes it back.
    plugin::GridLayout layoutOf(const std::string& port, bool& scenes, bool& nav, bool& patterns) const;
    void saveLayout();
    // Menus and boxes of the controls: the controller (port, size, options), its first note, the launch quantization, a
    // scene's (name, colour, follow actions).
    void controllerMenu();
    void firstNoteBox();
    void quantMenu();
    void sceneMenu(int row);
    // A change of the session state kept in the project (launch quantization, legato...), then a refresh.
    void editSession(const std::function<void(ymseq::Project::SessionState&)>& fn);
    // The clips playing written into the project, so that the session is saved with it (no undo step).
    void keepSession(const ymengine::Engine::SeqStatus& s);
    // Rec: at each status, the take's segment under way written as an entry at the end of the Song
    // (captureStep); the pattern for a combination of clips (capturePattern, -1 when no slot is free), and the slot
    // that holds a pattern (patternSlot).
    void captureStep(const ymengine::Engine::SeqStatus& s);
    int capturePattern(const std::array<int16_t, ymseq::kTracks>& clips);
    int patternSlot(const ymseq::Pattern& cand);  // O-A5
    // M or S of grid column col, through the Mixer.
    void muteSolo(int col, bool solo);
    // Pad columns that are cells (the last one is the scenes with that option) and the first pad row of cells (the top
    // one is the navigation with that option).
    int gridCellCols() const noexcept { return layout_.cols - (gridScenes_ && layout_.cols > 1 ? 1 : 0); }
    plugin::GridLight patternLight(int pattern) const;  // a scene's or a pattern's pad
    int gridCellTop() const noexcept { return gridNav_ && layout_.rows > 1 ? 1 : 0; }
    // The Tracker's Session column on the grid (Indus, 26/11/2026 10:09), while TrackerWindow::drivesGrid:
    // the pads' cells are its columns (from trkFirst_ among those shown) and its scenes (from trkScene_: the pads'
    // own, as the column may show all the scenes while the pads have fewer rows, 56); the navigation moves them, its 7th pad is a Shift (a pad then edits its clip, as Shift on the keyboard).
    bool trackerGrid() const;
    // trackerGrid asked once while the lights and their colours are worked out (O6).
    mutable std::optional<bool> trackerGridNow_;
    struct TrackerGridOnce {
        explicit TrackerGridOnce(const SessionWindow& w);
        ~TrackerGridOnce();
        TrackerGridOnce(const TrackerGridOnce&) = delete;
        TrackerGridOnce& operator=(const TrackerGridOnce&) = delete;
        const SessionWindow& w_;
    };
    struct TrackerMap {  // read once per frame of lights
        std::vector<int> shown, scenes;
        int colFirst = 0, sceneFirst = 0;
        int track(int col, int cols) const;  // the track of pad column col, -1 none
        int scene(int row, int top) const;   // the scene of pad row row, -1 none
    };
    TrackerMap trackerMap() const;
    plugin::GridLight trackerLight(const TrackerMap& k, int col, int row) const;
    void trackerPress(int col, int row);
    static constexpr int kShiftPad = 6;  // in the navigation row
    int trkFirst_ = 0, trkScene_ = 0;

    MainWindow& m_;
    SessionGrid grid_;
    std::array<SessionScene, SessionGrid::kMaxRows> scenes_;
    // Bank as in the Piano Roll (Indus, 18/11/2026 07:21): its label, the arrows (bankL_, bankR_: 4 banks
    // before, after) on either side of the 4 banks of the group shown.
    // Song: opens the Song window, as in the Tracker and the Arrangement (Indus, 20/11/2026 17:26).
    gemui::Button arr_{"Arrangement"}, stopAll_{"Stop all"}, song_{"Song"}, rec_{"Rec"}, snaps_{"Snapshots"}, bankL_{"<"}, bankR_{">"}, trkL_{"<"}, trkR_{">"},
        ctrl_{"No controller"}, quant_{"Pattern"}, sizeBtn_{"Medium"}, fontBtn_{"Small"},
        padSizeBtn_{"Medium"};
    gemui::Label fontLab_{"Font"};
    void fontMenu();  // Small (8x8) or Normal (8x16), the preference "sessionFont"
    // Check boxes (Indus, 18/11/2026 08:19): Legato and Show controller (the cells its pads cover framed on
    // the grid, a held pad's cell pressed in, the controller drawn small); Program Change too (Indus, 20/11/2026
    // 17:02). Capture is the Rec button.
    gemui::CheckBox legato_{"Legato"}, pc_{"Program Change"}, showCtrl_{"Show controller"};
    // Curves and Toolbar, at the end of the first row (Indus, 26/11/2026 07:12-07:13).
    gemui::CheckBox curves_{"Curves"}, toolbarChk_{"Toolbar"};
    ToolBar toolbar_;
    void buildToolbar();
    // The song's tempo and its ticks per line (Indus, 03/12/2026), as the sliders of the Sequencer's BPM and TK
    // rows: on the toolbar's line, before its buttons (alone on it without the toolbar). The tempo is locked where it
    // is not the song's to set (MIDI clock, Host sync, Ticks timing); TK shows in Ticks timing only.
    gemui::Label bpmLab_{"BPM"}, tkLab_{"TK"};
    gemui::Slider bpm_, tk_;
    gemui::ValueField bpmv_, tkv_;
    bool tkShown() const;
    // Curves: whether track t's parameters have curves in the Song (in Authentic 3ch and Multi-PSG, those
    // the replay plays), and whether the clip of pattern p on track t has some (p in the Song); curveMark: what its
    // « A » shows (0 none, 1 it plays them, 2 it does not), from its rule, its launch and the status. They read what
    // readCurves found (S3), so they are private: buildView and cellItems call it first (R4).
    void readCurves();
    bool trackAutomated(int t) const;
    bool clipHasCurves(int t, int p) const;
    int curveMark(int t, int p) const;
    std::bitset<ymseq::kTracks> automated_;  // trackAutomated, built once per view
    std::bitset<ymseq::kPatterns> inSong_;   // the patterns the Song plays
    void recMenu();        // Add at the end of the Song / Replace the Song
    void snapshotsMenu();
    gemui::MenuItem snapshotItem(int k);  // one snapshot in that menu (O-A6)
    // The box that asks for a snapshot's name, its text trimmed (O-A6).
    void nameBox(const std::string& title, const std::string& text, std::function<void(std::string)> done);
    // The clips now: playing (or waiting to), else those kept in the project.
    std::array<int16_t, ymseq::kTracks> clipsNow() const;
    SessionPads pads_;
    std::vector<bool> held_;  // the pads held, row by row from the top (layout_.pads())
    bool showCtrl() const;
    int padSize() const;     // 0 Small to 3 Extra large
    int padPx() const;       // the side of a pad drawn
    void padSizeMenu();
    double padsW() const;
    void updatePads();
    std::array<gemui::Button, ymseq::kBankGroup> banks_;
    gemui::Label bankLab_{"Bank"}, trkLab_{"Tracks 1-8"}, quantLab_{"Launch"}, sizeLab_{"Size"};
    // GEM's bars on the window's edges, as the Tracker's (Indus, 18/11/2026 07:20): the banks (vertical) and
    // the tracks (horizontal), greyed when everything shows.
    gemui::ScrollBar vbar_, hbar_;
    // The bank texts of the group shown, the bars from the bank and the tracks shown.
    void bankTexts();
    void refreshScroll();
    // The cell size menu, kept as the preference "sessionCells".
    void sizeMenu();
    gemui::Label hint_{"", 12}, hint2_{"", 12};
    int bank_ = 0, first_ = 0;
    int rowFirst_ = -1;  // the first pattern shown when it starts no bank (the bar's last position, 81)
    int firstPattern() const noexcept;
    int selT_ = -1, selP_ = -1;
    int selScene_ = -1;  // the pattern of the scene selected, -1 a cell or nothing
    bool sceneWaited_ = false;  // the scene launched has had clips waiting: let go once none waits
    bool keySel_ = false;  // the cell selected by the keys, framed; a click selects it without the frame
    // The last engine status (haveSeq_: one was received).
    ymengine::Engine::SeqStatus seq_{};
    bool haveSeq_ = false;
    // Copy of a cell (Ctrl+C): its steps and its pattern's length.
    std::optional<ymseq::LanePtr> clipboard_;
    int clipboardSteps_ = 16;
    std::string clipboardNote_;  // its note
    bool clipboardNoCurves_ = false;  // its « Play the curves » off
    // Rec: the take started (its undo step pushed), the segment being written (capHave_: its combination, -1 clips a
    // Rest), the pattern and Song entry holding it, its length and where it started, and the last step seen.
    bool capture_ = false, capHave_ = false, take_ = false;
    std::array<int16_t, ymseq::kTracks> capClips_{};
    int capPat_ = -1, capEntry_ = -1, capSteps_ = 1;
    bool capRest_ = false;
    // Replace the Song has emptied it for this arming of Rec (A-3), and a take has run out of pattern slots
    // (A-8).
    bool recWiped_ = false, noRoom_ = false;
    int64_t capStart_ = 0, capLast_ = 0;
    void closeSegment(int64_t end);  // its repeats, a part of a loop, or a Rest's length, up to `end`
    void finishTake();
    // The Song entry the take is writing is still entry `at`: the test that keeps a take from writing over an entry
    // the user added, removed or brought back with undo meanwhile (A-1).
    bool ourEntry(const std::vector<ymseq::SongEntry>& entries, int at) const noexcept;
    void recNoRoom();  // no pattern slot left: Rec off where it is, with a message (A-8)
    int partPattern(int pattern, int steps);  // the first `steps` steps of a pattern, -1 when no slot is free
    // Grid controller: its layout and options, the port open ("": none).
    plugin::GridLayout layout_;
    bool gridScenes_ = false, gridNav_ = false;
    bool gridPatterns_ = false;  // the pads launch whole patterns, read with the layout
    bool gridDrums_ = false;     // the pads play the 8 Chipdrums and 8 Digidrums, read with the layout
    int padVelocity_ = 100;      // the velocity of the pad being pressed (its note-on's)
    int drumPadAt(int col, int row) const;  // the drum pad 0-15 of a pad, -1 none
    void releaseDrumPads();                 // the drum pads held released, before the drums mode or the layout goes
    std::string gridPort_;
    std::optional<plugin::GridLights> lit_;  // the lights sent last
    // Blink of the waiting clips: the phase of the lights sent last and the current one.
    bool litBlink_ = false, blinkOn_ = false;
    bool gridStarted_ = false;
    double portsAt_ = 0;  // when the ports were last looked at
    // The controller's file and what runs it.
    friend class ControllerLink;
    friend class SessionSongList;
    SessionSongList songList_{*this};
    bool songListShown() const;  // the Song's column: the Song button lit (Song mode)
    int songEntry() const;       // the entry the Song plays (or was last jumped to)
    const ymseq::Song& song() const;
    friend class MainWindow;  // stops the controller first in its destructor (review 22/11/2026, R30)
    std::optional<plugin::ControllerDef> cdef_;
    std::unique_ptr<ControllerLink> link_;
    std::unique_ptr<plugin::ControllerScript> script_;
    std::vector<plugin::MidiFollow> ctrlFollow_;
    plugin::MidiDecoder ctrlDecoder_;
    std::optional<plugin::GridTints> litTints_;
    std::vector<std::string> ctrlLog_;
    // What on_state last saw: the transport, the pattern, the track.
    bool statePlaying_ = false, stateRec_ = false;
    int statePattern_ = -1, stateTrack_ = -1;
    bool stateDirty_ = true;
    bool relight_ = false;  // stym.grid.refresh: every pad lit again after the messages
    void startController();  // the port just opened: the file chosen, its init sent, its script started
    void stopController();   // before the port closes: the script's exit, the exit messages
    // The editor closing (~MainWindow first, then ~SessionWindow, once): the lights off, then the script's exit and
    // the exit messages, in the order the port's closing sends them (non-regression 23/11/2026, N2).
    void shutController();
    bool shut_ = false;
    // A call into the script (review 22/11/2026, R60): a script stopped or replaced from inside its own callback (a
    // reload reached through a press) is only set aside, and destroyed once the outermost call has returned.
    struct ScriptCall {
        explicit ScriptCall(SessionWindow& win) noexcept;
        ~ScriptCall();
        ScriptCall(const ScriptCall&) = delete;
        ScriptCall& operator=(const ScriptCall&) = delete;
        SessionWindow& w;
    };
    int scriptDepth_ = 0;
    std::vector<std::unique_ptr<ControllerLink>> retiredLinks_;               // destroyed after the scripts
    std::vector<std::unique_ptr<plugin::ControllerScript>> retiredScripts_;
    void retireScript();  // script_ and link_ dropped, or set aside while a call into the script runs
    void scriptFailed();     // its error logged and shown
    void ctrlLog(std::string line);
    void controllerFileMenu(std::vector<gemui::MenuItem>& items);
};

}  // namespace stym::pluginui
