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
#include <cmath>
#include <array>
#include <bitset>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "gemui/Scroll.h"
#include "pluginui/Session.h"
#include "pluginui/ToolBar.h"
#include "pluginui/Widgets.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/ControllerScript.h"
#include "plugincore/Controllers.h"
#include "plugincore/GridController.h"
#include "ymengine/Engine.h"
#include "ymseq/Pattern.h"
#include "ymseq/Project.h"

namespace stym::ymseq {
class LaneEditor;
}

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
    // Horizontal (Indus, 20/12/2026 17:16): the track names a column at the left (as wide as the scenes'
    // column), the scenes a row at the top over the groove, a column a pattern, the stops, M and S and Level columns
    // after the last one. Width of `rows` patterns, height of `cols` tracks, and what a grid w wide or h high holds.
    static constexpr int hWidthFor(int rows, int size) noexcept {
        return sceneW(size) + kGap + (rows + kFoot) * (cellW(size) + kGap);
    }
    static constexpr int hHeightFor(int cols, int size, bool big) noexcept {
        return rowH(size, big) + kSceneSep + cols * (rowH(size, big) + kGap);
    }
    static constexpr int hRowsFor(int w, int size) noexcept {
        return std::clamp((w - sceneW(size) - kGap) / (cellW(size) + kGap) - kFoot, kRows, kMaxRows);
    }
    static constexpr int hColsFor(int h, int size, bool big) noexcept {
        return std::clamp((h - rowH(size, big) - kSceneSep) / (rowH(size, big) + kGap), kCols, kMaxCols);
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
        // The rows past the empty one under the last pattern (Indus, 22/12/2026 05:01): their scene a grey
        // rectangle as the cells there, without frame, text or click.
        std::array<bool, kMaxRows> scenePast{};
        int selCol = -1, selRow = -1;  // the cell selected by the keys, when shown (not after a click)
        // The scene launched while its clips wait for the end of those played: it framed; the frame
        // of the clips is that of each cell waiting (Cell::Queued), launched by a click, a scene or a pad.
        int selScene = -1;
        // Show controller (Indus, 18/11/2026 08:14-08:19): the cells the pads cover (ctrlCols columns from the
        // first, ctrlRows rows from the top; 0: no frame) with the scenes when its last column launches them, and the
        // cells and scenes whose pad is held.
        int ctrlCols = 0, ctrlRows = 0;
        int ctrlCol = 0, ctrlRow = 0;  // its first cell among those shown
        std::vector<std::array<int, 4>> extraFrames;  // the other controllers' cells (col, row, cols, rows)
        bool ctrlScenes = false;
        std::array<std::array<bool, kMaxCols>, kMaxRows> held{};
        std::array<bool, kMaxRows> sceneHeld{};
        // The notes of the cells (Indus, 25/11/2026 04:11): a folded corner, the note as the cell's tooltip,
        // its start in the cell at the Large and Extra large sizes. Only the cells that have one, by row * kMaxCols +
        // column in order, so that a view stays small to build, copy and compare (A-12).
        std::vector<std::pair<int, std::string>> notes;
        std::vector<std::pair<int, std::string>> clipNames;  // the clips' names, sorted by noteKey as the notes
        // The Song's automation curves (Indus, 26/11/2026 06:22-07:13): an « A » on the name of a track whose
        // parameters have curves, full while the option Curves is on, hollow otherwise; on a trigger whose clip has
        // curves (its pattern in the Song), 1 full: it plays them (now, next, or when launched), 2 hollow: it does not
        // (its rule, or launched the other way with Alt); 0 none.
        std::array<bool, kMaxCols> automated{};
        bool curvesOn = false;
        std::array<std::array<uint8_t, kMaxCols>, kMaxRows> curves{};
        // Merge Digi (Indus, 22/12/2026 09:00, his pick « Pastille D »): the Digidrum track merged into the
        // column has notes in the cell, a D drawn at its right.
        std::array<std::array<bool, kMaxCols>, kMaxRows> digi{};
        static constexpr int noteKey(int row, int col) noexcept { return row * kMaxCols + col; }
        static std::string_view textAt(const std::vector<std::pair<int, std::string>>& v, int key) noexcept {
            const auto it = std::lower_bound(v.begin(), v.end(), key,
                                             [](const std::pair<int, std::string>& a, int k) { return a.first < k; });
            return it != v.end() && it->first == key ? std::string_view(it->second) : std::string_view();
        }
        std::string_view noteAt(int row, int col) const noexcept { return textAt(notes, noteKey(row, col)); }
        std::string_view nameAt(int row, int col) const noexcept { return textAt(clipNames, noteKey(row, col)); }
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
    // A row a track and a column a pattern; vertical by default.
    void setHorizontal(bool on);
    bool horizontal() const noexcept { return horiz_; }

    // Cells on the desktop (tests, captures): row -1 is the header, kStopRow the stops, kMuteRow the M and S; col -1
    // the scenes.
    gemui::Rect cellRect(int col, int row) const noexcept;
    gemui::Rect msRect(int col, bool solo) const noexcept;  // M or S in its cell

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
    // The frame of the cells a controller covers, around f (its inside): red in the Color look, dotted black in Mono;
    // the Session's, the Piano Roll's and the Sequencer's.
    static void paintFrame(gemui::Painter& p, const gemui::Rect& f);

private:
    void paintController(gemui::Painter& p) const;  // the frame of the cells a controller covers
    // Cell under p: col -1 the scenes, row -1 the header, kStopRow and kMuteRow; false outside.
    bool hit(gemui::Point p, int& col, int& row) const noexcept;
    View view_;
    int size_ = kMedium;
    bool big_ = false, horiz_ = false;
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

// A scene of the grid (its first column): a button that MIDI learn can learn ("sessionScene1" to 8), the grid painting
// it.
class SessionScene : public gemui::Button {
public:
    // Drawn by the grid; the button only carries the id that MIDI learn uses.
    SessionScene() : gemui::Button("") {}
    void paint(gemui::Painter&) override {}
};

// The Akai Fire's OLED message (SysEx 0x0E) showing 8 lines of 16 characters in the GEM 8 x 8 font.
std::vector<uint8_t> fireScreenMessage(const std::array<std::string, 8>& lines);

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
    bool barred() const;                // horizontal: its own bar against it
    int slots() const;                  // entries shown at once
    void keepInView();                  // the entry played in view, first inside the range
    // Drag and drop of entries from another window: the place nearest p (0 to the Song's size), -1 outside;
    // the bar that shows it.
    int dropAt(gemui::Point p) const;
    void showDrop(int at);
    int drop = -1;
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
    int patternEnd() const noexcept;  // the patterns shown: the last used, then one empty row
    void setFirstTrack(int t);
    // The controller's frame moved by tracks and patterns (the Session frame commands, the controller's arrows,
    // Ctrl+arrows): inside the cells shown while there is room, the grid scrolled under it only at its edges (Indus,
    // 11/12/2026 10:23).
    void moveFrame(int tracks, int patterns);
    // The frame moved by half the controller's pads in a direction (-1, 0 or 1 each): half its columns, half its rows
    // (Indus, 11/12/2026 10:54, 4 and 4 on an 8 x 8, 8 and 2 on a 16 x 4); a track and a bank when the frame
    // is not drawn.
    void stepFrame(int dx, int dy);
    // The same from the controller's arrows: as they point on the pads, turned with them.
    void stepCtrl(int dx, int dy);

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
    // A scene's menu (Indus, 22/12/2026 05:04-05:06): Launch, Stop, Copy, Cut, Paste, Clear, Duplicate, the
    // editors, Add to Song, Name, Color, the follow actions; on the empty row New pattern and Paste. The cells of the
    // empty row: New clip in Piano Roll or Tracker, Paste, Note..., New pattern. One undo step each.
    std::vector<gemui::MenuItem> sceneItems(int pattern);
    std::vector<gemui::MenuItem> emptyCellItems(int track, int pattern);
    void copyScene(int pattern);
    bool pasteScene(int pattern);
    void clearScene(int pattern);
    int duplicateScene(int pattern);  // into the first pattern not created after it: the new one, -1 none
    void createPattern(int pattern);  // created empty, made the current one
    bool sceneCopied() const noexcept { return sceneClip_.has_value(); }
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
    void ctrlScene(int pattern);  // launched and selected by a controller
    // The keys of the window in front: arrows, Enter (launch), Delete (clear), Ctrl+C / Ctrl+V, 1 to 8 (the
    // scenes of the bank), 0 (stop all). True when taken.
    bool key(const gemui::KeyEvent& e);
    // The steps of a track in a pattern copied to another track or pattern (the same lane, shared): an undo step.
    void copyCell(int fromTrack, int fromPattern, int toTrack, int toPattern);
    // Clears the steps of a track in a pattern (the lane dropped), one undo step of that pattern.
    void clearCell(int track, int pattern);
    // Duplicate and Quantize of a clip (and cmd:duplicate, cmd:quantize): its copy in the first empty
    // cell below (selected), the delays (Dxx) off its notes; false when the cell holds no clip or nothing changed.
    bool duplicateCell(int track, int pattern);
    // A new scene: the clips of scene p, or those playing (capture), in the first pattern after p with no
    // clip, selected; its pattern, -1 if none.
    int newScene(int p, bool capture);
    bool quantizeCell(int track, int pattern);
    // The knobs' page changed: the controllers' maps send their values again; showParam: a knob's or a page's
    // name and value on the screens of the controllers that have one ("display") and to their scripts (on_param).
    void knobsChanged();
    void showParam(const std::string& name, const std::string& value);
    // The check assistant (Indus, 12/12/2026 23:06, lot 3, P13), on the grid port: Check lights each pad, then
    // each button of the file, one after the other; the one pressed is noted (its message, its velocity) and the next
    // lit; Space: not lit or not there, Escape: stop. Its report is written beside the controllers
    // ("check-<id>.txt") and shown. Learn: the pads pressed one after the other from the top left, Rows x Columns of
    // them, make the file of an unknown grid ("learned-<port>/controller.json"), read at once. checkKey: Space and
    // Escape while it runs.
    void startCheck(bool learn);
    void startKeyboardLearn();
    // The keyboard's scale (Indus, 13/12/2026 00:25, lot 4): preferences "gridScale" (0 Chromatic) and
    // "gridRoot" (0 C to 11 B).
    static constexpr int kScales = 13;
    static const char* scaleName(int k) noexcept;
    int scale() const;
    int scaleRoot() const;
    int notePlaying() const;
    bool holdButton(std::string_view button, bool on);
    // A controller dedicated to a window (Indus, 16/12/2026 09:06, « dédier un contrôleur à une ou plusieurs
    // fonctions »): its port's window, "" (the window in front, as before), "session", "tracker", "sequencer",
    // "pianoroll" or "mixer" (preference "ctrlWin:<port>"); its grid works on that window whatever is in front, and a
    // pad or a button of it brings the window in front (preference "ctrlRaise:<port>", on by default).
    // Several windows a controller (Indus, 17/12/2026 21:39): a list, "tracker,pianoroll"; it works on the
    // frontmost of them that is open, the main window ("main") when none of the others is, and the window in front when
    // none of them is.
    std::string dedication(const std::string& port) const;
    void setDedication(const std::string& port, const std::string& window);
    static bool dedicatedTo(std::string_view list, std::string_view window);
    bool onMain(const std::string& port) const;  // dedicated to the main window, none of its other windows open
    bool raises(const std::string& port) const;
    void setRaises(const std::string& port, bool on);
    // The window the grid works on: the controller's own, or the frontmost of the four windows shown.
    enum class FrontWin { None, Session, Tracker, Sequencer, PianoRoll };
    FrontWin frontWin() const;
    // The scale's page on the grid (P-A6): the roots and the scales; the wheel steps them.
    bool scalePage() const noexcept { return scalePage_; }
    void toggleScalePage();
    // The Fire's ALT and Shift held, the keyboard or the drums on the grid, the scene of the frame's top row
    // launched, the accent of the pads written.
    bool altHeld() const noexcept;  // the grid's Alt, or the Mackie surface's
    // ALT held on a controller with 4 knobs (knob@0 to knob@3 in its map, no knob@4): they turn knob@4 to knob@7
    // (Indus, 27/12/2026 22:44, E1: the Fire's 4 knobs on pages of 8).
    bool altKnobs() const;
    void knobTouched(int knob, bool on);  // the Fire's knob touched or let go (E3)
    int drumPad() const { return drumPad_; }  // the drum pad whose steps the Fire shows
    bool drumSteps() const;
    bool btnHeldShift() const;
    bool keysShown() const;
    void launchFrameScene();
    void toggleAccent();
    bool accent() const;
    void stepScale(int by, bool root);
    void setScale(int k, int root);
    // Note repeat: preferences "noteRepeat" (the rate, 1 to 8: 1/4, 1/4T, 1/8, 1/8T, 1/16, 1/16T, 1/32,
    // 1/32T) and "noteRepeatOn".
    static constexpr int kRepeatRates = 8;
    static const char* repeatName(int rate) noexcept;
    int repeatRate() const;        // 0: off
    int repeatChoice() const;      // the rate chosen, on or off
    void setRepeat(int rate);      // 0: off
    void toggleRepeat();
    static constexpr int kFixedBars[] = {0, 1, 2, 4, 8};
    int fixedBars() const;
    void setFixedBars(int bars);
    // The Launchpad Pro MK3's Fixed Length: on and off (the last length, preference "sessionFixedLast");
    // with Shift, the next length of 1, 2, 4, 8 bars, on.
    void toggleFixed();
    void nextFixed();
    bool checking() const noexcept { return check_.has_value(); }
    const std::string& controllerText() const noexcept { return ctrl_.text(); }  // its button: "16 x 4 grid" (tests)
    bool checkKey(const gemui::KeyEvent& e);
    const std::vector<std::string>& checkReport() const noexcept { return checkReport_; }  // the last (tests)
    // The note of a cell: "" none; setNote keeps it in the project ("" removes it), kNoteMax characters.
    std::string noteOf(int track, int pattern) const;
    void setNote(int track, int pattern, const std::string& text);
    // The name of a clip: "" none; setName keeps it in the project, one undo step of its pattern ("" removes
    // it), kClipNameMax characters.
    std::string nameOf(int track, int pattern) const;
    void setName(int track, int pattern, const std::string& text);
    // Merge Digi (Indus, 22/12/2026 08:54, « il faudrait un affichage Merge Digi comme pour le tracker »): the
    // columns of the window and of the pads are the tracks less each Digidrum track merged into its YM voice's column,
    // as in the Tracker. columns(): how many; colTrack: the track of column position i (-1 past them);
    // colOf: the position of track t (a merged Digidrum track: its host's); digiWith: the Digidrum track merged into
    // track t's column (-1 none); viewCell: the cell as drawn, the voice's and its Digidrum track's together (digi:
    // the Digidrum track has notes there, its pastille drawn).
    int columns() const;
    int colTrack(int i) const;
    int colOf(int t) const;
    int digiWith(int t) const;
    SessionGrid::Cell viewCell(int t, int pat, bool* digi = nullptr) const;
    // The Layout menu's Merge Digi: the Tracker's option, shared.
    void setMergeDigi(bool on);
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
    const plugin::GridLayout& controllerLayout() const noexcept { return phys_; }  // as on the controller
    // The pads turned a quarter (Indus, 20/12/2026 17:05-17:16), per controller ("ctrlOrient:<port>"): the
    // Session horizontal (a row a track, a column a pattern) and the Tracker's lines vertical (a column a track, a row
    // a line). Defaults: the Session vertical, the Tracker vertical on a grid of 8 rows or more. orientable: false
    // where they do nothing (no grid, the navigation row, a track's lines).
    bool sessionHorizontal() const;
    int sessionOrient() const;  // -1 as the window's Layout (the default), 0 vertical, 1 horizontal
    bool trackerVertical() const;
    void setOrientation(int session, bool trackerVertical);  // session as sessionOrient
    bool orientable() const;
    bool rotated() const noexcept { return rotated_; }  // the pads turned now (the window in front's)
    void tickGrid();
    const std::string& gridPort() const noexcept { return gridPort_; }  // the grid's port ("" none)
    // Several controllers at once (Indus, 12/12/2026 22:36, « Plusieurs contrôleurs en même temps, chacun sur
    // sa paire de ports avec sa map, ses lumières et son script »): the first one above, the others each with all of
    // their own (port, layout, file, map, lights, script, frame), opened from the ports given the role Controller in
    // Settings > Controllers (preference "ctrlPorts", one a line), each port selected on the host (Host::selectGrid)
    // while its controller runs. A controller without a grid in its file plays its keys and passes on its other
    // messages as a keyboard, its map applied, its LEDs lit from the values of its map's controls (feedback).
    bool openExtra(const std::string& port);
    void closeExtra(const std::string& port);
    std::vector<std::string> extraPorts() const;
    const plugin::ControllerDef* extraDef(const std::string& port) const;  // an extra's file
    bool isController(const std::string& port) const;  // the first's or an extra's
    // The controllers open now (the MIDI map): each one's port, its name ("" when no file names it), and the
    // map of its file (nullptr without one). The first's first, then the extras in their order.
    struct InUse {
        std::string port, name;
        const plugin::MidiMap* map = nullptr;
    };
    std::vector<InUse> controllersInUse() const;
    // Settings > Controllers > Settings of (Indus, 26/12/2026 13:38, several grids set, each its own): the
    // controllers' ports, the first one's then the others' but the keyboards and the screens; f run with the
    // controller of `port` as the Session's own (the first one, an unknown port, or inside another: f at once).
    std::vector<std::string> settablePorts() const;
    void asController(const std::string& port, const std::function<void()>& f);
    // The role Screen (Indus, 23/12/2026 11:20-11:23): the port of a keyboard's screen (a file with
    // "screen": true, the Launchkey MK4's DAW port) opened by itself as an extra controller without its grid, its
    // script told stym.role() == "screen", while no other role is given to it ("ctrlScreen:<port>" "0": Off, "1"
    // chosen); its input need not be turned on in Audio/MIDI.
    bool isScreen(const std::string& port) const;
    bool openScreen(const std::string& port);
    // A keyboard of its own for a window (Indus, 23/12/2026 11:35): a port of the role Keyboard given a window
    // in Settings > Controllers > WINDOWS, opened as an extra controller without a file or a grid: its keys play and
    // write in that window (the Tracker's Edit, the Piano Roll's Step) whichever is in front, its messages go through
    // the MIDI map in that window's place; the role shown stays Keyboard.
    bool isKeyboard(const std::string& port) const;
    // The track of column col of the controller's frame, -1 none: the strips "@f0" to "@f7" of a grid's faders,
    // knobs and mutes, as Live's follow its session ring.
    int frameTrack(int col) const { return buttonTrack(col); }
    plugin::GridLights gridLights() const;
    // The track colour of each pad (0: none, 1-16), as gridLights (Indus, 19/11/2026 15:07).
    plugin::GridTints gridTints() const;
    int sceneTrack(int i) const;  // the track of a scene button in the Piano Roll and the Sequencer
    // The Fire's mode buttons as in FL Studio: "tracker" (STEP), "pianoroll" (NOTE, again: the keyboard),
    // "drums" (DRUM, the drums 4 x 4 and back), "session" (PERFORM), "sequencer": that window in front, and the grid
    // with it; modeOn: the one the grid is in (the buttons' lights).
    void gridMode(std::string_view mode);
    bool modeOn(std::string_view mode) const;
    static std::string_view modeOfCommand(std::string_view id);  // "cmd:modeTracker": "tracker"; empty for another
    // The second function of a key held with the controller's Shift, printed under it on the Fire: OVERVIEW
    // the Sequencer, METRONOME, TAP, LOOP REC (the loop); empty: none. Only for a map with "cmd:songMode".
    std::string_view shiftedCommand(std::string_view id) const;
    // The Fire's OLED ("display": { "screen": "fire" }): the lines shown, sent again when one changes.
    std::array<std::string, 8> screenLines() const;
    // Arrange: the grid's columns, the Song as played (Indus, 13/12/2026 11:03, « tout le contenu de la
    // répétition qui s'affiche (comme si le contrôle back n'existait pas) »): each entry, a Back left out and followed
    // by the entries it replays, pass 1, 2... (the engine's SeqStatus::songPass).
    struct SeqCol {
        int entry = 0, pass = 0;
        bool operator==(const SeqCol&) const = default;
    };
    std::vector<SeqCol> seqCols() const;
    // Centered: the Piano Roll's while it plays; the first step and the first column shown.
    bool gridCentered() const;
    // Paged: the window in front follows the line played page by page, its grid a page of pads too;
    // followPage moves the first step so (non-const, per controller in tickController).
    bool gridPaged() const;
    // The step played in the window in front, -1 none: the Tracker's own line played (the Piano Roll's
    // playhead moves only while that window is open), the Piano Roll's otherwise.
    int playedStep() const;
    void followPage();
    int stepsFirst() const;
    int entriesFirst(const std::vector<SeqCol>& cols) const;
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
    // The tab Settings > Controllers (Indus, 12/12/2026 20:45-21:01, the controllers chosen and set in one
    // place, not in the Session's menu and Options both): the entries of its menus and its actions. portItems: None and
    // the grid ports; fileItems: Automatic, None and the files; sizeItems: 1 to kGridMaxSize rows or columns.
    std::vector<gemui::MenuItem> portItems(int& checked);
    std::vector<gemui::MenuItem> fileItems(int& checked);
    std::vector<gemui::MenuItem> sizeItems(bool rows, int& checked);
    void firstNoteBox();
    void copyControllerFile();  // the factory file in use, to the user's folder
    void showControllerLog();   // the script's error, the files that do not read, the script's last lines
    bool gridScenes() const noexcept { return gridScenes_; }
    bool gridNav() const noexcept { return gridNav_; }
    // Every pad and button lit for 2 s, in the 16 track colours by column, then the lights of the window again.
    void testLights();
    bool testingLights() const noexcept { return testUntil_ > 0; }
    // A press on pad (col, row from the top) of the controller, and its release (held, its cell pressed in).
    void padPress(int col, int row);
    void padRelease(int col, int row);
    // The grid controllers as in Ableton Live (Indus, 10/12/2026 20:57-20:58, his pick « Tout, points 1 à 6 »):
    // the buttons around the grid (plugin::GridButtons). The scene buttons launch the scene of their row in the frame;
    // the track buttons stop the track's clip, mute it, solo it or arm it (the current track, which the notes played
    // record into) by the mode chosen; Volume, Pan and Sends turn the grid's columns into faders of the frame's
    // tracks (pressed again: the clips back); Session held shows the overview of the session, a pad a block of the
    // frame's size, one pressed moving the frame there; Delete, Duplicate and Quantize held, a pad clears its clip,
    // copies it to the first empty cell below or takes the delays off its notes; Shift held, a pad edits its clip;
    // Record toggles the recording, and with it an empty pad of the armed track starts a clip there.
    // Device: the columns the faders of the knobs' page (knob@0 to knob@7) on the current track.
    enum class PadMode : uint8_t { Clips, Volume, Pan, Sends, Device };
    enum class TrackMode : uint8_t { Stop, Mute, Solo, Arm };
    // The Mixer button (Indus, 13/12/2026 14:27, a grid without Volume/Pan/Sends buttons, the Launchpad MK2's
    // and S's Mixer): the scene buttons then choose Volume, Pan, Sends, Sends, Stop, Mute, Solo, Arm, as in Live; for
    // the last four, the bottom row of pads is the track buttons of a grid without them.
    bool mixerKeys_ = false;
    bool mixerRow() const noexcept;  // the bottom row of pads as track buttons
    void trackPress(int i);           // track button i, by trackMode_
    void buttonHit(const plugin::GridButtonHit& h);
    std::vector<plugin::GridButtonLight> buttonLights() const;
    PadMode padMode() const noexcept { return padMode_; }
    // Indus, 16/12/2026 05:10 (review of the Pro MK3's Volume): the faders in every window. Tracks: a column a
    // track of the frame (the Session, the keyboard, the drums, one track's lines; Pan and Sends in the Piano Roll);
    // Rows: a row a track, the pads from the left (the Sequencer, the Tracker's Lines); Steps: the Piano Roll's
    // Volume, a column the VOL of the note starting at its step.
    enum class FaderView : uint8_t { Tracks, Rows, Steps };
    FaderView faderView() const;
    TrackMode trackMode() const noexcept { return trackMode_; }
    bool overview() const noexcept { return btnHeld_[size_t(plugin::GridButton::Session)] && !seqGrid(); }

    const SessionGrid& grid() const noexcept { return grid_; }
    // The bars on the edges: the banks, the tracks.
    const gemui::ScrollBar& bankBar() const noexcept { return vbar_; }
    const gemui::ScrollBar& trackBar() const noexcept { return hbar_; }
    const gemui::ScrollBar& songBar() const noexcept { return songBar_; }
    SessionGrid& grid() noexcept { return grid_; }
    // Rectangle of a control by id: "sessionWin", "sessionGrid", "sessionArr", "sessionStop", "sessionBank",
    // "sessionTracks", "sessionBankL", "sessionBankR", "sessionBankA" to "sessionBankD" (the 4 banks of the group
    // shown), "sessionTrkL", "sessionTrkR", "sessionCtrl", "sessionQuant", "sessionLegato", "sessionPc",
    // "sessionSong", "sessionRec", "sessionSnapshots", "sessionSize", "sessionVBar", "sessionHBar", "sessionScene1" to the last row shown (O-A14).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

    // What the pads cover in the Piano Roll or the Sequencer in front, framed there as in the Session (Indus,
    // 12/12/2026 09:53): the Piano Roll, the steps col0.. (cols) by the notes row0.. (rows, from the track's C);
    // the Sequencer, the tracks col0.. by the Song entries row0... Nothing without Show controller.
    struct SeqFrame {
        // tracker: the lines along col0/cols, the tracks down row0/rows.
        bool pianoRoll = false, sequencer = false, tracker = false;
        int col0 = 0, cols = 0, row0 = 0, rows = 0;
        bool operator==(const SeqFrame&) const = default;
    };
    const SeqFrame& seqFrame() const noexcept { return seqFrame_; }
    // A controller's Rec key (Indus, 12/12/2026 10:10, « le bouton Loop Rec du contrôleur devrait gérer le
    // bouton Rec des fenêtres », the same on every controller with a Rec): the Rec of the window in front, the
    // Session's (its take into the Song) or the one of the Piano Roll, the Tracker and the Sequencer; another window
    // in front, the one of those used last. recFrontOn: that Rec armed (its light).
    void toggleRecFront();
    bool recFrontOn() const;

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
    // With buttons around the grid (point 1), the whole grid holds clips: no scenes column beside scene
    // buttons, no navigation row beside buttons.
    int gridCellCols() const noexcept {
        return layout_.cols - (gridScenes_ && layout_.buttons.scenes.empty() && layout_.cols > 1 ? 1 : 0);
    }
    plugin::GridLight patternLight(int pattern) const;  // a scene's or a pattern's pad
    plugin::GridLight padLight(int track, SessionGrid::Cell cell) const;  // a cell's pad
    // Pads, buttons and the map's lit keys off, the Fire's screen cleared.
    std::vector<plugin::GridMessage> gridAllOff();
    int gridCellTop() const noexcept { return gridNav_ && !layout_.buttons.any() && layout_.rows > 1 ? 1 : 0; }
    // The Tracker's Session column on the grid (Indus, 26/11/2026 10:09), while TrackerWindow::drivesGrid:
    // the pads' cells are its columns (from trkFirst_ among those shown) and its scenes (from trkScene_: the pads'
    // own, as the column may show all the scenes while the pads have fewer rows, 56); the navigation moves them, its 7th pad is a Shift (a pad then edits its clip, as Shift on the keyboard).
    bool trackerGrid() const;
    // The grid on the window in front (Indus, 11/12/2026 11:53, 13:13 and 15:38): the frontmost of the
    // Session, the Tracker, the Sequencer and the Piano Roll chooses (another window in front changes nothing); the
    // Sequencer shows the Song's entries by track (Arrange), the Piano Roll edits the steps of the current pattern's
    // current track (Steps); the Synth view makes the grid a keyboard in fourths playing the current sound (Keys).
    // Indus, 15:42: « Pour le piano roll/tracker/sequencer, il faut pouvoir commuter en mode clavier avec le
    // contrôleur »: the Session button or the navigation's 8th pad there switches the grid to Keys and back (kept,
    // preference "gridKeys").
    // The Tracker in front (Indus, 13/12/2026 11:12, the Fire as in FL Studio: « la fenêtre active choisi[t]
    // le mode du contrôleur »): its lines as FL's Channel Rack, a row a track, a column a line of the current pattern
    // (Lines); not while its Session column drives the grid.
    enum class SeqGridWin { None, Sequencer, PianoRoll, Keys, Tracker };
    mutable std::optional<FrontWin> frontNow_;  // frontWin while TrackerGridOnce holds (O1)
    mutable std::optional<std::string> dedNow_;
    std::vector<int> ccSeen_;  // the last value of each CC of the controller (channel * 128 + number), -1 none
    std::set<int> ccKnob_;     // the CCs found to be knobs: they never bring the window in front  // the controller's window while TrackerGridOnce holds (O2)
    FrontWin frontTop() const;      // the frontmost of the four windows, whatever the controller
    FrontWin dedicatedWin() const;  // the controller swapped in's frontmost window, open; None: none
    gemui::FloatWindow* windowOf(std::string_view key) const;  // "session"... "mixer" (not "main"); null otherwise
    void raiseDedicated(const std::vector<uint8_t>& msg);  // a pad or a button of it: its window in front
    void clampSeqView();  // Steps and Arrange inside what there is
    // The Mixer's bank on the controller swapped in (Indus, 13/12/2026 23:55): its faders "mixFad@n"
    // (ctlFaders, 0 none), the rightmost one the Master (two: L and R where the Master is stereo) when its map has no
    // Master of its own (ctlMasterCols), the others its tracks (bankWidth, 0: none, the bank of 8).
    int ctlFaders() const;
    int ctlMasterCols() const;
    int bankWidth() const { return ctlFaders() - ctlMasterCols(); }
    // The same while the controller's own map or script runs, 0 otherwise (review 14/12/2026): a map learned or
    // loaded in the MIDI Map keeps its bank of 8, its 8th fader a track.
    int ownBankWidth() const { return ownMap_ > 0 || scriptDepth_ > 0 ? bankWidth() : 0; }
    int ownMasterCols() const { return ownMap_ > 0 || scriptDepth_ > 0 ? ctlMasterCols() : 0; }
    int ownMap_ = 0;
    // The Mixer's red frame: the widest bank of the controllers open (the Mackie surface's 8, 16 with its
    // extender), whether one of them drives the Master; {0, false}: none.
    std::pair<int, bool> mixFrame();
    bool hasModeKeys() const;  // a Note button of its own in the controller's map, Live's or the Piano Roll's
    bool keysSwitchable() const;  // a window in front where the grid may be a keyboard
    void toggleKeys();
    static constexpr int kKeysPad = 7;  // the navigation's 8th pad
    bool keysOn_ = false;
    bool noteMode_ = false;  // Live's Note mode (cmd:modeKeys): the keyboard whatever the window in front
    bool chordMode_ = false;  // with noteMode_: the chords' keyboard (cmd:modeChords)
    plugin::GridLights gridLightsOf() const;  // gridLights without the keyboard's pad
    SeqGridWin seqGridWin() const;
    bool seqGrid() const { return seqGridWin() != SeqGridWin::None; }
    bool seqSteps() const { return seqGridWin() == SeqGridWin::PianoRoll; }
    // Lines: track trackFirst_ + r. `sides`: Centered while a Song plays, the patterns played before and after the
    // current one, whose lines show above its first and past its last, as the Tracker shows them.
    plugin::GridLight lineLight(int col, int r, const ymseq::LaneEditor& ed, const SongSides* sides = nullptr) const;
    void linePress(int col, int r);
    // Lines of one track ("lines": "track"): every pad a line of the current track, row after row.
    bool linesTrack() const;
    int lineTrack(int i) const;  // Lines' row i: the Tracker's column i's track, -1 none
    int lineTracks() const;      // the Tracker's columns
    std::pair<int, int> lineAt(int col, int r) const;  // the line and the track of a pad of the cells
    int lineSpan() const;                              // the lines the pads show
    plugin::GridLight seqLight(int col, int row, ymseq::LaneEditor* steps) const;  // steps: the current lane (Steps)
    void seqPress(int col, int row);
    void seqMove(int dx, int dy);  // by half the pads, as the frame; Keys: by octaves
    bool frameCanMove(int dx, int dy) const;  // an arrow lit: there is somewhere to go
    int seqRows() const noexcept { return std::max(1, layout_.rows - gridCellTop()); }
    int keysNote(int col, int row) const;  // Keys: the note of a pad, -1 outside
    std::vector<int> chordNotes(int col, int row) const;  // Chords: the notes of a pad, empty outside
    bool chords() const;  // the chords' keyboard on the grid (a percussion track keeps its pads)
    void releasePad(size_t i);  // the note (and a chord's others) pad i plays, released
    int stepFirst_ = 0, noteBase_ = 0;   // Steps: the first step shown, the row (from the track's C) of the bottom pads
    int trackerCursor_ = -1;             // the Tracker's cursor line last seen by the grid
    std::vector<int> keysHeld_;          // Keys: the note each pad pressed plays (-1 none), released with it
    std::vector<std::vector<int>> chordHeld_;  // Chords: the other notes of each pad's chord
    // The pads the port plays itself on its MIDI thread: the table sent (Host::setGridDirect), kept to send
    // it only when it changes; updateDirect works it out from the pads' modes, directPlayed follows such a pad.
    std::array<int16_t, 128> direct_{};
    bool directSent_ = false;
    void updateDirect();
    void directPlayed(const std::vector<uint8_t>& msg, int played);
    int entryFirst_ = 0;                 // Arrange: the column (seqCols) of the left one
    // Arrange: the track of the top row, its own: the Session's first_ stops where its window's columns show the last
    // track, so Down did nothing in a song of fewer tracks than the window's columns (Indus, 12/12/2026 16:39)
    int trackFirst_ = 0;
    SeqFrame seqFrame_;                  // as framed now
    bool recSession() const;             // the Rec of the window in front is the Session's
    mutable bool recSession_ = false;    // the last of those in front
    SeqFrame seqFrameNow() const;
    void updateSeqFrame(bool show);      // repaints the windows framed before and now; show: scrolls them to it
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
    mutable std::optional<TrackerMap> trackerMapNow_;  // its map while TrackerGridOnce holds (O1)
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
        ctrl_{"No controller"}, quant_{"Pattern"}, sizeBtn_{"Medium"}, fontBtn_{"Small"};
    gemui::Label fontLab_{"Font"};
    // The transport row at the bottom, the Tracker's (Indus, 22/12/2026 04:55): Play, Pause, Rec, Loop, Play
    // from the start, the Song arrows in Song mode, the metronome; the same size, the Piano Roll's buttons acting
    // (mirrored, as the Tracker's). Rec is the Session's own (rec_, the launches written into the Song).
    gemui::Button tPlay_, tPause_, tLoop_, tStart_, tPrev_, tNext_, tMetro_, tTap_;  // tTap_
    Rule tRule_, tbarSep_;  // the rule above the row, the one before the Song arrows
    std::vector<std::pair<gemui::Button*, gemui::Button*>> tMirrors_;  // a button and the Piano Roll's it shows
    void buildTransport();
    void refreshTransport();
    double placeTransport(double x, double y);  // the row from (x, y); its height
    void fontMenu();  // Small (8x8) or Normal (8x16), the preference "sessionFont"
    // Check boxes (Indus, 18/11/2026 08:19): Legato; Program Change too (Indus, 20/11/2026 17:02).
    // Capture is the Rec button. Show controller and the controller drawn small are gone (Indus,
    // 13/12/2026 20:59): the frame is always drawn.
    gemui::CheckBox legato_{"Legato"}, pc_{"Program Change"};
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
    std::vector<bool> held_;  // the pads held, row by row from the top (layout_.pads())
    bool frameShown() const;  // the controller's frame drawn: any grid controller
    std::array<gemui::Button, ymseq::kBankGroup> banks_;
    gemui::Label bankLab_{"Bank"}, trkLab_{"Tracks 1-8"}, quantLab_{"Launch"}, sizeLab_{"Size"}, layoutLab_{"Layout"};
    gemui::Button layoutBtn_{"Vertical"};  // the grid vertical or horizontal, the preference "sessionLayout"
    void layoutMenu();
    void patternColumn(int first);  // the first pattern shown, from the bar: a row or a column at a time
    // GEM's bars on the window's edges, as the Tracker's (Indus, 18/11/2026 07:20): the banks (vertical) and
    // the tracks (horizontal), greyed when everything shows.
    gemui::ScrollBar vbar_, hbar_;
    gemui::ScrollBar songBar_;  // the Song column's own bar, Horizontal
    static constexpr int kSongBarW = 14;  // narrow, in place of the column's rule
    void refreshSongBar();
    // The bank texts of the group shown, the bars from the bank and the tracks shown.
    void bankTexts();
    void refreshScroll();
    // The cell size menu, kept as the preference "sessionCells".
    void sizeMenu();
    gemui::Label hint_{"", 12}, hint2_{"", 12};
    int bank_ = 0, first_ = 0;
    // The controller's frame inside the cells shown: its first column and row from the window's first
    // track and pattern, as asked; frameCol and frameRow give them held inside the cells shown, 0 when the frame is
    // not drawn or cannot move (patterns, drums, the Tracker's column, a scenes column of the controller).
    int frameCol_ = 0, frameRow_ = 0;
    bool frameMovable() const;
    int frameCol() const;
    int frameRow() const;
    int ctrlTrack0() const { return first_ + frameCol() + joinShift_; }  // the track of the controller's first column
    // Two grids joined (Indus, 13/12/2026 00:25, lot 4): the second's frame right of the first's, moving
    // with it. joinShift_: the first's columns, while the second runs; joinW_: the second's, while the first runs.
    int joinShift_ = 0, joinW_ = 0, joinedExtra_ = -1;
    int frameW() const noexcept { return std::max(1, gridCellCols()) + joinShift_ + joinW_; }
    void updateJoin();
    int ctrlPattern0() const { return firstPattern() + frameRow(); }  // the pattern of its first row of clips
    void placeFrame(int track, int pattern);                          // its first cell there, the grid scrolled if needed
    int rowFirst_ = -1;  // the first pattern shown when it starts no bank (the bar's last position, 81)
    int firstPattern() const noexcept;
    int selT_ = -1, selP_ = -1;
    int selScene_ = -1;  // the pattern of the scene selected, -1 a cell or nothing
    bool keySel_ = false;  // the cell selected by the keys, framed; a click selects it without the frame
    // The last engine status (haveSeq_: one was received).
    ymengine::Engine::SeqStatus seq_{};
    bool haveSeq_ = false;
    // Copy of a cell (Ctrl+C): its steps and its pattern's length.
    std::optional<ymseq::LanePtr> clipboard_;
    std::optional<ymseq::LanePtr> clipboardDigi_;  // the Digidrum track merged into its column
    int clipboardSteps_ = 16;
    std::string clipboardNote_;  // its note
    std::string clipboardName_;  // its name
    void writeName(int track, int pattern, const std::string& name);  // without an undo step of its own
    // A scene copied: its clips, length, BPM row and follow actions; the tracks of the mode it was copied in,
    // and its cells' « Play the curves » off and notes (review of 22/12/2026).
    struct SceneClip {
        ymseq::Pattern pattern;
        int tracks = 0;
        std::bitset<ymseq::kTracks> noCurves;
        std::map<int, std::string> notes;  // by track
        std::map<int, std::string> names;  // by track
    };
    std::optional<SceneClip> sceneClip_;
    // The cells' « Play the curves » off and notes of scene `from` given to scene `to`; tracks below n.
    void sceneCellsTo(int from, int to, int n, SceneClip* into);
    bool canDuplicateScene(int pat) const;  // a pattern not created after it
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
    // Grid controller: its layout and options, the port open ("": none). layout_ is the grid as the window reads it,
    // phys_ as the controller has it: the same, or turned a quarter.
    plugin::GridLayout layout_, phys_;
    bool rotated_ = false;
    bool wantRotated() const;
    void syncRotation();       // layout_ turned or not as the window in front wants
    void setPhys(const plugin::GridLayout& g);
    bool gridScenes_ = false, gridNav_ = false;
    bool gridPatterns_ = false;  // the pads launch whole patterns, read with the layout
    bool gridDrums_ = false;     // the pads play the 8 Chipdrums and 8 Digidrums, read with the layout
    struct StepHold {  // the Piano Roll's pad held (P-A2)
        int s = -1, off = 0;
        size_t pad = 0;
        bool erase = false, used = false;
    };
    std::optional<StepHold> stepHold_;
    bool scalePage_ = false;
    bool projectsPage_ = false, projectsUsed_ = false;  // Projects held (P-A7)
    int scalePadAt(int col, int row) const;  // 0-11 a root, 100 + k scale k, -1 none
    void scalePress(int col, int row);
    void showScale();
    mutable std::array<int, 4> notePlayingKey_{-1, -1, -2, -1};  // notePlaying's track, pattern, step, octave
    mutable int notePlayingNote_ = -1;
    mutable double notePlayingAt_ = -1;  // the tick it was worked out in: an edit is seen at the next
    mutable int keysSounding_ = -1;  // the note the current track plays, lit on the keyboard (P-A5)
    int padVelocity_ = 100;      // the velocity of the pad being pressed (its note-on's)
    int padVol() const;  // the VOL of a pad's note: its velocity, or the accent
    int drumPadAt(int col, int row) const;  // the drum pad 0-15 of a pad, -1 none
    // The drums 4 x 4: the bottom left 4 x 4 the 16 drum pads, from the bottom left as a drum machine's; the
    // bottom two rows of the 4 x 4 at their right the 8 rates of note repeat (preference "drums4x4").
    bool drums4x4() const;
    int repeatPadAt(int col, int row) const;  // the rate 1-8 of a pad, 0 none
    // The steps of a drum pad (Indus, 27/12/2026 22:44, on the Fire): with 16 columns or more, the 8 columns
    // right of the rates the steps of the pad last touched, 8 a row from the top; a press writes or erases its hit.
    int drumStepAt(int col, int row) const;  // the step of a pad, -1 none
    bool drumStepsShown() const;  // the current track a drum track of the pad's kind (Chipdrum or Digidrum)
    void toggleDrumStep(int step);
    int drumPad_ = 0;    // the pad whose steps are shown
    int drumStep0_ = 0;  // the first step shown, by 32
    // Fixed length: a clip recorded from a pad into an empty pattern gets 1, 2, 4 or 8 bars, then Rec goes
    // off at its end and the clip plays on (preference "sessionFixed", 0 off).
    struct FixedRec {
        int track = -1, pattern = -1, steps = 0;
        int64_t start = -1;
    };
    std::optional<FixedRec> fixedRec_;
    void startFixed(int track, int pattern);
    void tickFixed();
    void releaseKeys();                     // the notes of the grid's keyboard held released
    void releaseDrumPads();                 // the drum pads held released, before the drums mode or the layout goes
    std::string gridPort_;
    std::optional<plugin::GridLights> lit_;  // the lights sent last
    // Blink of the waiting clips: the phase of the lights sent last and the current one.
    bool litBlink_ = false, blinkOn_ = false;
    // The buttons around the grid: the modes, the buttons held, the lights sent last.
    PadMode padMode_ = PadMode::Clips;
    TrackMode trackMode_ = TrackMode::Stop;
    std::array<bool, size_t(plugin::GridButton::Count)> btnHeld_{};
    std::optional<std::vector<plugin::GridButtonLight>> litButtons_;
    bool btnHeld(plugin::GridButton b) const noexcept { return btnHeld_[size_t(b)]; }
    // Clear held, or the Fire's ALT (F-A3): a pad erases.
    bool deleteHeld() const noexcept { return btnHeld(plugin::GridButton::Delete) || btnHeld(plugin::GridButton::Alt); }
    int buttonTrack(int col) const;     // the track of the frame's column col, -1 none
    int buttonPattern(int row) const;   // the pattern of the frame's pad row row, -1 none
    bool padCell(int col, int row, int& track, int& pattern) const;  // the cell of a pad of the clips
    double mixValue(const std::string& id) const;
    // "knob@n" and the bank's "mixFad@n"... as the control they stand for now ("" none).
    std::string resolvedId(const std::string& id) const;
    void pressMs(int track, plugin::Track field);  // the Mixer's M or S of a track, open or closed // a slider of the Mixer, 0 to 1 (-1: none)
    int mixSet(const std::string& id, double v);  // the parameter set, -1 none or several
    std::pair<std::string, std::string> paramText(const std::string& id) const;  // name, value
    bool trackOn(int track, plugin::Track f) const;  // its Mute or Solo on
    std::string faderId(int track) const;  // the Mixer's control of the fader mode for track
    std::string faderIdAt(int col) const;  // the control of fader column col (Device: its knob's), empty none
    struct FaderPad {
        std::string id;  // the control (empty: none, or Steps)
        int step = -1;   // Steps: the step
        int track = -1;  // the track it sets (-1: none, or the Master, a knob)
        int i = 0, n = 1;  // the pad along the fader, from 0, of n
        bool pan = false;
    };
    std::optional<FaderPad> faderPad(int col, int row) const { return faderPad(col, row, faderView()); }
    std::optional<FaderPad> faderPad(int col, int row, FaderView view) const;  // the view read once (P-O2)
    double stepVol(int step) const;  // Steps: the VOL of the note starting at step, 0 to 1; -1 none
    bool masterCol_ = false;  // Shift + Volume: the last column the Master (A7)
    FrontWin padFront_ = FrontWin::None;  // the window the faders were chosen with
    plugin::GridLight faderLight(int col, int row, FaderView view) const;
    void faderPress(int col, int row);
    plugin::GridLight overviewLight(int col, int row) const;
    void overviewPress(int col, int row);
    bool editPress(int track, int pattern);  // Delete, Duplicate, Quantize or Record held: done
    int pulse_ = 0, litPulse_ = 0;  // the playing clips' pulse at the tempo, 0 to kGridPulses - 1
    int64_t clockAt_ = -1;  // the MIDI clocks sent to a pulsing controller this playing, -1 none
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
    friend class MixerWindow;  // the red frame of the controllers' bank
    std::optional<plugin::ControllerDef> cdef_;
    std::string oled_, oledName_, oledValue_;  // the screen sent (its lines joined), the knob turned
    double oledAt_ = -1e9;        // when the Fire's screen was last sent (F-O1)
    bool oledPending_ = false;
    double oledShownAt_ = -1e9;  // when the knob's name and value were shown: cleared 1 s later (E3)
    uint8_t knobsTouched_ = 0;   // the knobs touched, a bit each: the value stays while one is (E3)
    void sendScreen();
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
    double testUntil_ = 0;  // testLights: until then (ms), every pad lit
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
    int insTrack_ = -1;   // the Insert last set by a controller and when: one undo step a gesture
    double insAt_ = 0;
    struct CheckTarget {
        int col = -1, row = -1;  // a pad (col >= 0), or a button: key
        plugin::GridKey key;
        std::string name;
        // Learn: what a button learned becomes in the file: "scenes", "tracks", a button's name ("stop"),
        // or "map:" and the command of the map ("map:cmd:sessionUp").
        std::string json;
    };
    struct Check {
        bool learn = false;
        bool keyboard = false;  // a keyboard learned: knobs, faders, buttons, no pads
        size_t at = 0;
        std::vector<CheckTarget> targets;
        std::vector<std::string> lines;
        std::vector<int> notes;  // learn: the note of each pad, from the top left
        std::vector<plugin::GridKey> keys;  // learn: the key of each button target, by target
        size_t pads = 0;  // the pads' targets, first
        int channel = 1, ok = 0, wrong = 0, missing = 0;
        std::string port;
    };
    std::optional<Check> check_;
    std::vector<std::string> checkReport_;
    void checkMessage(const std::vector<uint8_t>& msg);
    void checkNext();
    void checkPrompt();
    void finishCheck(bool stopped);
    const plugin::ControllerDef* fileForPort(const std::string& port) const;
    std::vector<std::unique_ptr<ControllerLink>> retiredLinks_;               // destroyed after the scripts
    std::vector<std::unique_ptr<plugin::ControllerScript>> retiredScripts_;

    // everything of a controller of its own, swapped with the members above while it runs (swapCtl).
    struct Ctl {
        int id = 0;  // its port on the host (Host::selectGrid; 0 the first controller's)
        std::string gridPort;
        plugin::GridLayout layout, phys;
        bool rotated = false;
        bool gridScenes = false, gridNav = false, gridPatterns = false, gridDrums = false;
        int padVelocity = 100;
        std::optional<plugin::GridLights> lit;
        bool litBlink = false;
        PadMode padMode = PadMode::Clips;
        TrackMode trackMode = TrackMode::Stop;
        std::array<bool, size_t(plugin::GridButton::Count)> btnHeld{};
        std::optional<std::vector<plugin::GridButtonLight>> litButtons;
        int litPulse = 0;
        int64_t clockAt = -1;
        std::optional<plugin::ControllerDef> cdef;
        std::string oled, oledName, oledValue;
        std::unique_ptr<ControllerLink> link;
        std::unique_ptr<plugin::ControllerScript> script;
        std::vector<plugin::MidiFollow> ctrlFollow;
        plugin::MidiDecoder ctrlDecoder;
        std::optional<plugin::GridTints> litTints;
        bool statePlaying = false, stateRec = false;
        int statePattern = -1, stateTrack = -1;
        bool stateDirty = true, relight = false;
        double testUntil = 0;
        std::vector<bool> held;
        bool keysOn = false;
        bool noteMode = false, chordMode = false, masterCol = false;
        FrontWin padFront = FrontWin::None;
        bool mixerKeys = false;  // the Mixer button's modes, per controller (review of #79, B4)
        bool screen = false;     // opened in the role Screen
        bool keyboard = false;   // a keyboard given a window
        std::vector<std::string> ctrlLog;  // its script's lines
        std::vector<int> keysHeld;
        std::vector<std::vector<int>> chordHeld;
        std::array<int16_t, 128> direct{};
        bool directSent = false;
        int stepFirst = 0, noteBase = 0, entryFirst = 0, trackFirst = 0, trkFirst = 0, trkScene = 0;
        int frameCol = 0, frameRow = 0;
        std::array<int, 4> frame{};  // its cells on the screen (col, row, cols, rows), set while it runs
        // Its own pages, step held and screen's pace (review of 16/12/2026).
        std::optional<StepHold> stepHold;
        bool scalePage = false, projectsPage = false, projectsUsed = false, oledPending = false;
        double oledAt = -1e9, oledShownAt = -1e9;
        uint8_t knobsTouched = 0;
        int drumPad = 0, drumStep0 = 0;
        std::vector<int> ccSeen;
        std::set<int> ccKnob;
    };
    std::vector<std::unique_ptr<Ctl>> extras_;
    int ctlIds_ = 0;
    bool extraNow_ = false;  // an extra controller's members swapped in
    bool screenRole_ = false;  // the controller swapped in has the role Screen
    bool keyRole_ = false;     // the controller swapped in is a keyboard given a window
    bool openOwn(const std::string& port, bool screen, bool keyboard);  // an extra of the role Screen or Keyboard
    int noteTarget() const;  // where the keyboard swapped in writes (MainWindow::noteTo_)
    void swapCtl(Ctl& c);
    template <class F> void withCtl(size_t i, F&& f);
    void tickController();  // the messages, the script and the lights of the controller swapped in
    void syncExtras();                       // the extra ports opened as they come, closed as they go
    // A controller without a grid, a keyboard given a window.
    bool gridless() const noexcept { return keyRole_ || (cdef_ && !cdef_->grid); }
    void passThrough(const std::vector<uint8_t>& msg);  // a gridless controller's message as a keyboard's
    std::array<int, 4> ctrlFrame() const;  // the controller's cells on the screen (col, row, cols, rows)
    void retireScript();  // script_ and link_ dropped, or set aside while a call into the script runs
    void scriptFailed();     // its error logged and shown
    void ctrlLog(std::string line);
};

}  // namespace stym::pluginui
