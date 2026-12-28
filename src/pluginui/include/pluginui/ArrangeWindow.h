// STYM2149 — pluginui: Arrange window, the Song on a time line with the tracks in rows
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 14/11/2026 (« Il faudrait une vue multi-piste comme pour le tracker ou un vrai séquenceur », then option
// « Renommer + fenêtre Arrange » at 10:06): the Song, without a new format, drawn as a DAW's arrangement. A ruler of
// bars, the Song row (one block per entry and repeat, its length that of its pattern), then one row per track: its
// number, its name, the mixer's M and S, and a block where the pattern plays something on that track, with a
// miniature of its notes. A click selects an entry and makes its pattern current; a double click opens it in the
// Piano Roll; a drag moves it in the Song (one undo step, like the Song window's drag); a click on the ruler plays from
// that entry. The scroll bars sit on the window's edges, the size box where they cross.
#pragma once
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <tuple>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "gemui/Scroll.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/SongTime.h"
#include "pluginui/ToolBar.h"
#include "pluginui/Widgets.h"
#include "ymseq/Song.h"

namespace stym::pluginui {

class MainWindow;
class ArrangeWindow;

// The time line: ruler, Song row, track rows (headers on the left).
class ArrangeView : public gemui::Widget {
public:
    // kRulerH: the bars (kBarsH), then the strip of the loop region and the markers.
    // KRowH: default track row height, see kRowHeights.
    static constexpr int kHeadW = 176, kBarsH = 20, kRulerH = 38, kSongH = 24, kRowH = 30;
    // The BPM row under the Song (« Tempo » earlier): each entry's tempo, a click sets it; the TK row
    // under it in Ticks timing, each entry's ticks per line. The tracks start under them
    // (ArrangeWindow::tracksTop).
    static constexpr int kTempoH = 16, kTkH = 16;
    // The loop region: a band at the bottom of the Bars ruler.
    static constexpr int kLoopH = 5;
    static constexpr int kMuteW = 17;

    // Draws the window's time line and forwards the mouse to it; it holds no data of its own.
    explicit ArrangeView(ArrangeWindow& w) : w_(w) {}
    // gemui::Widget overrides: painting (ruler, Song row, tempo row, tracks, automation lanes, play head), the mouse
    // gestures (select, drag an entry, lasso, loop region, right edge, curve points), wheel (scroll; Ctrl: zoom;
    // Ctrl+Shift: row height) and tooltips.
    bool acceptsMouse() const noexcept override { return true; }
    void paint(gemui::Painter& p) override;
    // Opaque: paint() first fills its whole box, so the window's face under it is not painted.
    bool covers(const gemui::Rect& r) const noexcept override { return bounds().intersect(r) == r; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    bool escapeCancels() const noexcept override;  // an entry dragged
    void mouseDoubleClick(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    std::string tipAt(gemui::Point p) const override;

private:
    ArrangeWindow& w_;
};

// The overview (Indus, 27/11/2026 04:25): the whole Song in a band above the time line, a line per track where
// its pattern plays something, the part the time line shows framed and the play head; a click or a drag there moves
// the time line. The box « Overview » (preference arrangeOverview, on by default) shows or hides it.
class ArrangeMap : public gemui::Widget {
public:
    static constexpr int kH = 58;  // 16 tracks of 3 px with their grey lines (40 before)
    explicit ArrangeMap(ArrangeWindow& w) : w_(w) {}
    bool acceptsMouse() const noexcept override { return true; }
    void paint(gemui::Painter& p) override;
    bool covers(const gemui::Rect& r) const noexcept override { return bounds().intersect(r) == r; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    std::string tipAt(gemui::Point p) const override;
    // The play head's strip at `step`, its triangles included (OU5: the strips repainted when it moves).
    gemui::Rect headStrip(int step) const;

private:
    friend class ArrangeWindow;
    ArrangeWindow& w_;
    gemui::Rect area() const;  // the Song's band, right of the headers' column
    int steps() const;         // steps across the band: the Song, or the part shown when longer
    int stepAt(int x) const;   // the step under x
    void moveTo(int x);        // the frame moved with the pointer, held where it was taken
    int grab_ = -1;            // steps from the frame's start to where it was taken, -1 when not held
    // Kept from one paint to the next (OP8): the tracks each Song entry plays (all ones: not asked yet), each item's,
    // and the x of the bar marks.
    std::vector<uint64_t> byEntry_, played_;
    std::vector<int> marks_;
    // Each track's line as last painted (y, height; height 0: none), for the tooltip of a loop of its own.
    std::array<std::pair<int, int>, ymseq::kTracks> lines_{};
};

class ArrangeWindow : public gemui::FloatWindow {
public:
    // 116 px wider for the Loop from pop-up in its transport (the position and time were cut).
    static constexpr int kX = 40, kY = 120, kW = 1216, kH = 560;
    static constexpr int kBarW = gemui::TitleBar::kBox;                       // the scroll bars on the edges
    // Pixels per bar (3 and 6; 192, twice the widest before: Indus, 25/11/2026 09:12).
    static constexpr int kZooms[] = {3, 6, 12, 24, 48, 96, 192};
    static constexpr int kZoomCount = 7;
    static constexpr int kZoomDefault = 3;                   // 24 px

    // Builds the controls; the size, the zoom and the row height come back from the preferences arrangeSize,
    // arrangeZoom and arrangeRows.
    explicit ArrangeWindow(MainWindow& main);

    // Never smaller than its first size; the size asked is kept by userW_/userH_.
    int minWidth() const override { return kW; }
    int minHeight() const override { return kH; }

    // show opens it in front; refresh reads the Song again (items, scroll bars, selection) and repaints.
    void show();
    void refresh();
    void refreshTransport();  // Play, Rec, Loop and the position (the Piano Roll's transport calls it)
    // Follows the entry and step played (the play head, only in Song mode) and the VU meters.
    void refreshEngineStatus(const plugin::EngineStatus& t);
    // Piano Roll and Tracker pressed while their window is open, Song while Song mode is on.
    void syncOpenButtons();
    // arrPiano, arrTracker, arrSong (tests); nullptr for another id.
    const gemui::Button* button(std::string_view id) const noexcept {
        return id == "arrPiano" ? &pianoRoll_ : id == "arrTracker" ? &tracker_ : id == "arrSong" ? &song_ : nullptr;
    }
    // Rectangle of a control by its id (captures, tests).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

    // The time line (steps from the start of the Song): one item per entry and repeat, a Loop a mark of no length.
    struct Item {
        int entry = 0, rep = 0, start = 0, len = 0;
        bool pattern = false;
        // The Loops: a Loop that jumps, the times its section plays (« x2 ») and the start of the section; in the
        // view as played, a pass replayed after its Loop (1, 2...: the engine's SeqStatus::songPass) and its section's
        // passes. 0 elsewhere.
        int pass = 0, passes = 0, from = 0;
    };
    // The items as written, or as played (expanded(): each Loop followed by the passes it replays, the items after it
    // moved on). The list the time line keeps (optimisation review 27/11/2026, OU10): valid until the Song changes,
    // so a caller that edits the Song while it still reads the list takes a copy.
    const std::vector<Item>& items() const;
    const Item* playedItem(const std::vector<Item>& all) const;  // the item the engine plays, or null
    // The view as played (Indus 26/11/2026 08:51, « A+B »): the button after « Bars », preference
    // arrangeExpand; folded (default), each Loop is a bracket with its count and the bars are numbered as played.
    bool expanded() const;
    void setExpanded(bool on);  // every Loop folded or expanded
    // One Loop at a time (Indus, 02/12/2026 02:33): a click on its tag in the Markers strip (« x2 » folded,
    // « »2/2 » expanded) folds or expands it alone. loopOpen: the Loop at entry `entry` shown expanded (the button's
    // state, unless that Loop was turned the other way since); toggleLoop turns it; loopTagAt: the Loop entry whose
    // tag is under p, -1 none. A view setting, not saved, not undone; the button clears it.
    bool loopOpen(int entry) const;
    void toggleLoop(int entry);
    int loopRank(int entry) const;
    int songLoops() const;
    bool flipsLive() const;
    int loopTagAt(gemui::Point p) const;
    // The step as played of a place on the time line: the passes of the Loops folded before it counted.
    int playedOfShown(int shown) const;
    // A step of the Song as written: its place on the time line (moved on by the passes before it when expanded), and
    // the step as played (the passes of the Loops before it counted: the bar numbers of the folded view).
    int shownStep(int written) const;
    int playedStep(int written) const;
    // The written step of a place on the time line; pass: 0 as written, 1... a pass replayed (expanded).
    double writtenStep(double shown, int* pass = nullptr) const;
    gemui::Rect expandRect() const;  // the button after « Bars »
    // A Loop that jumps on the written time line: its item, where it is, the start and the steps of its section, its
    // jumps.
    struct LoopSpan {
        int item, at, from, len, rep;
    };
    // Steps of the whole Song on the time line; barSteps: steps in a bar at the Piano Roll's signature and resolution.
    int songSteps() const;
    int barSteps() const;                 // the Piano Roll's signature and resolution
    int beatSteps() const;                // the same for a beat
    // The TK row shown (Ticks timing) and where the tracks start under the Song, BPM and TK rows.
    bool tkShown() const;
    int tracksTop() const;
    // The information text (Indus, 25/11/2026 09:12): bar and beat (with the step in the beat and the
    // resolution), then BPM, TK (Ticks timing) and the time, at the play head or at the cursor when stopped.
    // compact: "7.3.1 (1/16)", for a translation too long for its place.
    std::string posText(bool compact = false) const;
    std::string posText2() const;
    int zoom() const noexcept { return zoom_; }  // index in kZooms
    // Zoom index 0 to kZoomCount-1 (preference arrangeZoom).
    void setZoom(int z);
    // The tracks' height: 20, 30 (default) to 160 px, four times the tallest before (Indus, 25/11/2026 09:12),
    // Ctrl+Shift+wheel, preference arrangeRows.
    static constexpr int kRowHeights[] = {20, 30, 40, 60, 80, 120, 160};
    static constexpr int kRowSizes = 7;
    // Track row height of the size chosen; setRowSize: 0-2, kept in the preference arrangeRows.
    int rowH() const noexcept;
    void setRowSize(int k);
    // Scrolling: first bar and first track shown; scrollBars and scrollTracks move them within the Song; rowsShown and
    // barsShown: how many fit in the view.
    int firstBar() const noexcept { return firstBar_; }
    int firstTrack() const noexcept { return firstTrack_; }
    void scrollBars(int bar);
    void scrollTracks(int track);
    // The frame of the pads of a grid controller: the Song entries by the tracks they cover; repaintView
    // when it changes, showCtrlFrame scrolls the bars and the tracks to show it.
    void repaintView() { view_.repaint(); }
    void showCtrlFrame();
    gemui::Rect ctrlFrameRect() const;  // its inside, empty when nothing of it is in the Song
    int rowsShown() const;
    int barsShown() const;
    // Item index of the selected entry, -1 none.
    int selected() const noexcept { return sel_; }
    int playedEntry() const noexcept { return playing_ ? songPos_ : -1; }  // the entry played
    int playedPass() const noexcept { return playing_ ? songPass_ : -1; }  // and its pass after a Back

    // Cells (Indus, 25/11/2026 09:12-09:17): an entry on a track, selected one by one rather than the whole
    // column (a click on the Song row selects the column). Click: that cell alone; Shift+click: the rectangle from
    // the first one clicked; Ctrl+click: in or out. Copy, cut, paste, Delete (the track silent there) and Ctrl+D
    // (duplicated after them) act on them.
    using Cell = std::pair<int, int>;  // entry, track
    const std::set<Cell>& cells() const noexcept { return cells_; }
    bool cellSelected(int entry, int track) const;
    // rep: the repeat clicked, selected alone when its entry has several (-1: the whole entry, Alt+click).
    void selectCell(int entry, int track, bool shift, bool ctrl, int rep = -1);
    void copyCells(bool cut);
    void pasteCells();
    void deleteCells();
    void duplicateCells();
    // The pattern the cell plays (its variation), kSongTrackMute when silent, -2 when not a pattern entry.
    int cellPattern(int entry, int track) const;
    // What cell (entry, track) of the Song `g` becomes when it plays pattern `pat` as track `from` plays it (the cell
    // copied): the same track takes the pattern, another one of the same family a pattern holding that lane on
    // it (Project::laneOnTrack). False when nothing can (another family, a special entry, no slot free). In `p`, edited
    // by the caller.
    bool putCell(ymseq::Project& p, int entry, int track, int pat, int from) const;
    // Entries appended after the Song's end that play only track `track` (the others silent), pattern `pat`: the cells
    // painted or copied past the end.
    void appendFor(ymseq::Project& p, int track, int pat) const;
    // Same family of generators (MainWindow::generatorFamily): a cell's lane means the same there.
    bool sameFamily(int a, int b) const;
    // S2: a cell dragged onto another (its pattern copied there); the right edge of a cell dragged with Alt,
    // its pattern on the cells of its track after it up to x (past the Song's end, entries added); the right edge of
    // an entry dragged with Alt, the entry duplicated after itself up to x. From the Song as the drag started.
    // toRep: the repeat of toEntry dropped on, which alone takes the pattern (-1: all of them).
    bool copyCellTo(int fromEntry, int fromTrack, int toEntry, int toTrack, int toRep = -1);
    bool extendCell(const ymseq::Song& from, int entry, int track, int x);
    bool duplicateEntryTo(const ymseq::Song& from, int entry, int x);
    // S3: a clip of the Session dropped here (its track's cell at the entry under the point, an entry added
    // past the end), a scene (a whole entry of its pattern, inserted where it is dropped). False when the point is not
    // on the time line.
    bool dropClip(int track, int pattern, gemui::Point at);
    bool dropScene(int pattern, gemui::Point at);
    // S4: the tools of the track rows. Select; Draw, the current pattern painted on the cells crossed (past the
    // Song's end, an entry of it added for each of its lengths); Erase, the cells crossed made silent. One undo step
    // per stroke.
    enum class Tool : uint8_t { Select, Draw, Erase };
    Tool tool() const noexcept { return tool_; }
    void setTool(Tool t);
    bool paintCell(int entry, int track);
    // The pattern Draw paints (review 25/11/2026, S-5): the one picked in its menu, otherwise the current one,
    // the one current when the Song started while it plays (the current pattern follows the Song then).
    int drawPattern() const;
    bool eraseCell(int entry, int track);
    // The stroke of Draw or Erase (strokeTrack_) reaching x: the cell there painted or erased (one undo step taken at
    // its first change); Draw past the Song's end, entries of the current pattern added up to x.
    void strokeAt(int x);
    // A lasso drawn on the track rows: the cells of the entries and tracks it crosses.
    void selectCellSpan(gemui::Point a, gemui::Point b);
    // Shift+click on the Song row: the entries from the one clicked first to `entry`.
    void selectEntryRange(int item);
    // S5: the entry under the play head (the cursor when stopped) cut there, Ctrl+E; the selected entries (or
    // those of the selected cells) consolidated into one pattern.
    bool splitAt(int step);
    // The toolbar, shown by Toolbar (preference arrangeToolbar): Split and Consolidate, then the actions of the
    // blocks' menu on the selection, as the Song window's.
    bool toolbarShown() const;
    ToolBar& toolbar() noexcept { return toolbar_; }
    bool splitAtCursor();
    bool consolidateSelection();
    // S7 and S8: the cursor placed by a click on the ruler when stopped (where Play starts), snapped
    // to the grid: Bar, Beat or Step (preference arrangeSnap), which also snaps the curve points.
    int cursorStep() const noexcept { return cursorStep_; }
    void placeCursor(int x);
    enum class Snap : uint8_t { Bar, Beat, Step };
    Snap snap() const;
    void setSnap(Snap s);
    int snapStep(double step) const;
    // The loop region's edges dragged in the ruler: the entry under x becomes its first (edge 0) or last.
    void setCycleEdge(int edge, int x);
    // A marker dragged to another entry: it moves there (the one there goes to its place).
    bool moveMarker(int from, int to);
    // The TK row: a click on item `item` sets its entry's TK (blank: the speed goes on).
    void tkAt(int item);
    // The menu of the BPM or TK row's header: its curve.
    void rowMenu(bool tk, gemui::Point at);
    void toggleCurve(int param);
    int playX() const noexcept { return playX_; }  // the play head's x, -1 when it is not shown (tests)

    // Places (desktop coordinates, tests): the Song row's block of item i, a track's block of item i (empty when the
    // pattern plays nothing there), a track's header and its M and S.
    gemui::Rect songBlock(int item) const;
    gemui::Rect trackBlock(int item, int track) const;
    gemui::Rect headRect(int track) const;
    gemui::Rect muteRect(int track, bool solo) const;
    gemui::Rect vuRect(int track) const;  // its VU meter, left of M
    bool vuShown() const;  // the option Sequencer VU meters, on by default
    bool sliderShown() const;  // the option Sequencer volume sliders, on by default
    // Its volume slider (the Mixer's fader): under the number and the name, as far as the VU meter; none in
    // rows of 20 px. headLift: how far the row's number, name and buttons go up to leave it room.
    gemui::Rect levelRect(int track) const;
    int headLift(int track) const;
    int levelH(int track) const;  // the slider's thickness, following the row's
    // The sliders of the BPM row's and the TK row's headers (Indus, 03/12/2026): the tempo of the song and its
    // ticks per line, which the entries without their own follow; the value beside each, typed after a double click.
    // The BPM slider is locked where the tempo is not the song's to set (MIDI clock, Host sync, Ticks timing); the TK
    // row shows in Ticks timing only.
    gemui::Rect rowSliderRect(bool tk) const;
    gemui::Rect rowValueRect(bool tk) const;
    bool rowSliderLocked(bool tk) const;
    double rowSliderValue(bool tk) const;
    std::string rowSliderText(bool tk) const;
    void setRowSlider(bool tk, double value);
    void dragRowSlider(int x);  // the slider dragged (rowDrag_) follows the pointer
    static constexpr int kRowBpmMin = 60, kRowBpmMax = 240;  // the tempo's range, as the pattern sequencer's slider
    void rowValuePrompt(bool tk);
    const TrackVu& vu() const noexcept { return vu_; }
    int stepX(int step) const;  // x of a step of the time line
    int itemAt(int x) const;    // the item under x, -1 if none
    int trackAt(int y) const;   // the track row under y, -1 if none
    // Automation lanes (16 to 64 channels): one row each, the Song's free curves. Rows of the time line
    // (Indus, 18/11/2026 07:57-07:59): each lane under its own track or all under the tracks (preference
    // arrangeAutoUnder, "1" under its track), the lanes of a track hidden by its header's button (TrackSeq::autoHidden;
    // Ctrl+click: every track); the tempo and the global parameters at the end.
    struct Row {
        int track = -1, lane = -1;  // a track's row (lane -1) or a lane's
    };
    std::vector<Row> rows() const;
    int rowOf(int track, int lane) const;  // index in rows(), -1 when not shown
    int laneTrack(int k) const;            // the track lane k belongs to, -1 none
    int trackLanes(int t) const;           // lanes of track t
    bool autoUnder() const;
    void setAutoUnder(bool under);
    bool autoShown(int t) const;
    void toggleAuto(int t, bool every);    // its lanes shown or hidden; every: all the tracks' the same way
    gemui::Rect autoRect(int track) const; // its show/hide button, empty without a lane
    int lanes() const;
    gemui::Rect laneRect(int k) const;  // its row, header included; empty when scrolled out
    int laneAt(int y) const;            // the lane under y, -1 if none
    // Lane k's range (the parameter's; the tempo's around its points) and whether it moves in steps (a switch, a
    // choice; a curve of Authentic 3ch or Multi-PSG, played a step at a time).
    void laneRange(int k, float& lo, float& hi) const;
    bool laneStepped(int k) const;
    int laneY(int k, float v) const;     // y of value v in lane k
    float laneValue(int k, int y) const; // the value at y, in range
    double stepAtXf(int x) const;        // the time line's step under x, with its fraction
    int stepAtX(int x) const;            // the time line's step under x (0 at least)
    int lanePointAt(int k, gemui::Point p) const;  // index of the point under p, -1 if none
    void laneMenu(int k, int point, gemui::Point at);
    gemui::MenuItem automateItem(int t);  // "Automate": a curve for a parameter of track t, or the tempo
    static bool authenticAutomatable(int param);  // the parameters a curve can drive in Authentic 3ch / Multi-PSG

    // Actions (mouse, tests).
    // The entry selected, its pattern current, the track focused; one: its repeat clicked alone.
    void selectItem(int item, int track, bool one = false);
    void openItem(int item, int track);    // in the Piano Roll
    void playFrom(int item);               // a click on the ruler
    // A click on the ruler while the Song plays (Indus, 18/11/2026 08:02): the playback taken to the step under
    // x (its entry, repeat and step). False: nothing there, or not playing the Song.
    bool locateAt(int x);
    bool moveEntry(int fromItem, int toItem);  // the drag: one undo step
    // The mixer's Mute (solo: Solo) of a track, as F9/F10 in the Tracker.
    void toggleMix(int track, bool solo);
    // A track's menu: right click on its header, the menu of the Tracker's heads and the main window's tabs.
    void headMenu(int track);
    // A block's menu: right click on a block of the Song row or of a track, the block selected; open it in the
    // Piano Roll or the Tracker, then the Song window's menu of that entry (repeat, duplicate, cut, copy, paste, move,
    // remove, tempo, special entries, loop point). At: where the menu opens.
    void blockMenu(int item, int track, gemui::Point at);
    // Picks of a menu act only while the Song is the one it was opened on (review 22/11/2026, R29).
    void onlyOnThisSong(std::vector<gemui::MenuItem>& list) const;
    // The tempo row: the tempo entry `entry` starts at (its own, its BPM rows', the song's); a click on item
    // `item` sets its entry's (Tempo..., blank: the song's).
    int entryTempo(int entry, const plugin::SongTimes& times) const;
    void tempoAt(int item);

    // Several entries selected (Indus, 15/11/2026 19:36): the Song window's selection, shown here. Shift+click
    // adds or takes out an entry, a lasso from an empty place selects the entries it crosses; a drag moves them all.
    bool entrySelected(int entry) const;
    void toggleItem(int item, bool one = false);
    // One repeat (Indus, 27/11/2026 23:46): a click on a block of an entry of several repeats selects that
    // repeat alone, its column (the Song row) or its cell (a track row); Alt+click selects the entry's whole group of
    // repeats, as before. An edit of the selection (keys, drag, menu, cells) first makes each repeat selected alone an
    // entry of its own (Song::isolateRepeat, the Song playing the same), in the edit's undo step.
    bool repSelected(int entry, int rep) const;  // that repeat shown selected: the whole entry, or the one kept
    int oneRep(int entry) const;                 // the repeat of `entry` selected alone, -1 none
    // The repeats selected alone (withSelection), and `extra` (entry, repeat), made entries of their own; the
    // selection, the cells, the anchor and the repeats still selected alone follow. Returns the new index of each entry
    // as it was (the same when nothing changed). The undo step taken, the next one of the Song window is skipped
    // (SongWindow::skipUndoOnce): the caller's edit joins it.
    std::vector<int> isolateReps(const std::map<int, int>& extra = {}, bool withSelection = true);
    // The picks of the Song window's menu of `entry` (blockMenu): the repeats selected alone made entries first, then
    // the same item of the menu built again on them picked (`track` >= 0: on the cells of that track).
    void isolatePicks(std::vector<gemui::MenuItem>& list, int entry, int track, const std::vector<size_t>& path = {});
    // A tool of the toolbar (f: the Song window's) with cells selected (Indus, 28/11/2026 00:10): Copy, Cut,
    // Paste, Duplicate and Remove on the cells (their Ctrl+C, Ctrl+X, Ctrl+V, Ctrl+D and Delete), the others on the
    // cells' entries, as the block menu of a cell; without cells, f's.
    gemui::MenuItem cellsTool(const std::function<gemui::MenuItem()>& f);
    // A copy of the repeats selected alone: each one repeat in the Song's clipboard (S: the entries copied).
    void oneRepClip(const ymseq::SongSel& S);
    void selectSpan(int x0, int x1);  // the entries whose blocks cross [x0, x1]
    void selectAll();
    // The window's keys, when it is in front: arrows, Home, End (Shift extends), Ctrl+A, Ctrl+C, Ctrl+X,
    // Ctrl+V, Ctrl+D, Delete, + and -, Insert, Enter.
    bool key(const gemui::KeyEvent& e);
    // Creating here: a double click on an empty place of the Song row or after the Song opens the patterns to
    // add there (New pattern, then those created); dragging a block's right edge sets its repeats.
    void addMenu(gemui::Point at, int afterEntry);
    // -1: at the start; pat < 0: a new pattern. Returns the pattern inserted, -1 none.
    int insertPattern(int afterEntry, int pat);
    // A new pattern inserted after afterEntry, made the current one: one undo step.
    void newPattern(int afterEntry);
    // The patterns to insert after Song entry `after` (-1: at the start): New pattern, then those created.
    std::vector<gemui::MenuItem> insertItems(int after);
    // New pattern, Insert pattern before, Insert pattern after: the items of the menus of an entry.
    std::vector<gemui::MenuItem> newPatternItems(int entry);
    gemui::MenuItem newPatternTool();  // the toolbars' New pattern
    int entryBefore(int x) const;                 // the entry whose block starts at or before x, -1 if none
    bool setRepeatAt(int entry, int x);           // the entry's repeats to reach x (its right edge dragged)
    // The whole Song in the window: the widest zoom where it fits, scrolled to its start.
    void fitSong();
    // The loop region, dragged in the strip under the bars: the entries of the items under x0 and x1, Loop
    // turned on; one undo step. Its place in the strip, empty without one.
    void setCycleSpan(int x0, int x1);
    void setCycle(int fromEntry, int toEntry);  // -1: none
    gemui::Rect cycleRect() const;
    // Section markers: a name on an entry, shown in the strip; double click or right click there.
    void markerPrompt(int entry);
    gemui::Rect markerRect(int entry) const;  // its flag and name, empty without one
    gemui::Rect loopPointRect() const;        // the flag « L: » of the loop point, empty without one
    void stripMenu(int item, gemui::Point at);
    int entryAtX(int x) const;  // the entry under x, the first or last one beyond the Song, -1 when it is empty
    // Drag and drop of entries from another window: where one dropped at p goes (before the entry under it,
    // after it past its middle), -1 outside the time line; the bar that shows it.
    int songDropAt(gemui::Point p) const;
    void showSongDrop(int at);

private:
    int extDrop_ = -1;    // the bar of an entry dragged from another window
    int dropX(int at) const;
    int otherDrop_ = -1;  // where a block dragged from here goes in another window
    // The time line worked out once for a Song (O1: the curves asked for it at each pixel): kept with the
    // entries and their patterns' lengths it was made from, and made again when they change.
    struct Timeline {
        std::vector<ymseq::SongEntry> entries;
        std::vector<int> steps;
        std::vector<Item> written, played;
        std::vector<LoopSpan> spans;
        std::vector<char> open;  // per span: shown expanded
    };
    std::vector<int> loopFlip_;  // the Loops turned the other way from the button's state, sorted, by rank
    // among the Song's Loops; flipSong_, flipLoops_: the Song (songIndex) and its number of Loops when they were
    // turned; another Song or Loop count makes them stale (C1)
    int flipSong_ = -1, flipLoops_ = 0;
    mutable std::optional<Timeline> timeline_;
    const Timeline& timeline() const;


    friend class ArrangeView;
    friend class ArrangeMap;
    bool overviewShown() const;  // the box « Overview »

    // build creates the controls and wires them; layout places them for the window's size (scroll bars on the edges).
    void build();
    void layout();
    void syncSelection();  // sel_ from the Song window's selection, after the Song changed
    // The blocks of an item already listed (paint lists the items once).
    gemui::Rect songBlockOf(const Item& it) const;
    gemui::Rect trackBlockOf(const Item& it, int track) const;
    // The same with the track's header already known (headRect builds the rows again).
    gemui::Rect trackBlockOf(const Item& it, int track, const gemui::Rect& head) const;
    // Ranges and pages of the scroll bars from the Song's length and the tracks of the mode.
    void refreshBars();
    // Tracks of the voice mode (1 to 32).
    int voices() const noexcept;

    MainWindow& m_;
    gemui::Button play_, pause_, rec_, loop_, start_;  // pause_
    gemui::Button fromSel_;  // Loop from
    gemui::Label labZoom_{"Zoom"};
    gemui::Button zoomOut_{"-"}, zoomIn_{"+"};
    gemui::Button fit_{"Fit"};
    gemui::Button toolSel_, toolDraw_, toolErase_;
    gemui::Button snap_{"Step"};
    gemui::Label pos2_{"", 12};                     // the second line of the information
    gemui::Button pianoRoll_{"Piano Roll"}, tracker_{"Tracker"}, song_{"Song"};
    ToolBar toolbar_;
    // What the toolbar's buttons hang on besides the Song: the cells, the repeats selected alone and whether
    // cells were copied; the toolbar read again when it changes (a click on a cell does not refresh the window).
    using ToolKey = std::tuple<std::set<Cell>, std::map<int, int>, bool>;
    std::optional<ToolKey> toolKey_;
    SwitchLabel labToolbar_{"Toolbar"};
    gemui::Button toolbarBtn_;
    SwitchLabel labOverview_{"Overview"};
    gemui::Button overviewBtn_;
    ArrangeMap map_{*this};
    gemui::Label pos_;
    Rule sep_;
    ArrangeView view_{*this};
    gemui::ScrollBar vbar_, hbar_;

    TrackVu vu_;  // the tracks' meters
    // Index into kRowHeights.
    int rowSize_ = 1;
    bool seqPlaying_ = false;  // the sequencer plays
    // zoom_: index into kZooms; sel_ and selRep_: the item selected and its repeat.
    int zoom_ = kZoomDefault, firstBar_ = 0, firstTrack_ = 0, sel_ = -1, selRep_ = 0;
    ymseq::Song seenSong_;  // the Song when the selection was last checked (refresh)
    // Size asked by the size box, within the desktop at layout.
    int userW_ = kW, userH_ = kH;
    bool playing_ = false;
    // Play head: the Song entry and repeat played, the step, and its x (-1: not shown).
    int songPos_ = -1, songRep_ = 0, songPass_ = 0, step_ = -1, playX_ = -1;
    int playStep_ = -1;  // the play head's step on the time line, for the overview
    // The view moved by hand while the Song plays (Indus 27/11/2026, card « Reste, suivi repris au retour »):
    // it stays there, the follow taken up again once the play head is back in it, or at the next Play.
    bool followHeld_ = false;
    bool barHeld_ = false;  // the scroll bar's thumb held: the follow waits for its release (Q3)
    // The overview's stopped cursor moved from `from` to `to`: its two strips repainted (R1, OP2).
    void repaintMapCursor(int from, int to);
    // The lasso: from where it was pressed to the pointer, while it is drawn.
    bool lasso_ = false;
    gemui::Point lassoFrom_{}, lassoTo_{};
    int resizeEntry_ = -1;  // the entry whose right edge is dragged
    // the cells selected and the first one clicked (Shift extends from it); the cells' clipboard
    // (entry and track offsets, the pattern and the track it played on); the tool; the cursor; the Song as a drag of a
    // right edge with Alt started (resizeTrack_: a cell's, -1 the entry's); a cell dragged onto another; a stroke of
    // Draw or Erase (its undo step taken); the ruler pressed (a click, a new loop region, an edge of it); a marker
    // dragged; the information's tempo and TK as last played.
    std::set<Cell> cells_;
    std::map<int, int> oneRep_;  // entry -> its one repeat selected
    Cell anchor_{-1, -1};
    struct ClipCell {
        int de = 0, dt = 0, pat = 0, track = 0;
    };
    std::vector<ClipCell> cellClip_;
    Tool tool_ = Tool::Select;
    int cursorStep_ = 0;
    bool resizeAlt_ = false;
    int resizeTrack_ = -1;
    ymseq::Song resizeFrom_;
    int cellFrom_ = -1, cellTrack_ = -1;
    Cell cellTo_{-1, -1};
    int cellToRep_ = -1;  // the repeat of the cell under the pointer (-1: Alt, all of them)
    bool cellMoved_ = false;
    bool stroke_ = false, strokeUndo_ = false;
    int strokeTrack_ = -1;
    Cell strokeLast_{-1, -1};
    int rulerPress_ = 0, loopEdge_ = -1;  // rulerPress_: the item pressed + 1, 0 when none
    bool rulerMoved_ = false;
    int markerDrag_ = -1, markerTo_ = -1;
    double playBpm_ = 0;
    int playSpeed_ = 0;
    // Draw's pattern (S-5; -1 the current one, -2 - k pattern k kept while the Song plays) and the engine's
    // resume point last seen (S-6: entry, repeat, step).
    int drawPattern_ = -1;
    std::array<int, 3> seenResume_{-1, 0, 0};
    // The Song's times (posText), kept while the Song and the timing do not change.
    mutable ymseq::Song timesSong_;
    mutable plugin::SongTimes times_;
    mutable std::string timesKey_;
    const plugin::SongTimes& times() const;
    // The time line of a Song (items() of the current one).
    static std::vector<Item> itemsOf(const ymseq::Project& p, const ymseq::Song& song);
    // An edit of the sequencer's project as one undo step of the Song (the patterns it creates stay), then the view
    // read again.
    void editProject(const std::function<void(ymseq::Project&)>& fn);
    // The Song of `p` and the patterns it created or changed, written to the state (the others left as they are
    // there, S-21).
    void commitProject(const ymseq::Project& p);
    bool cycleDrag_ = false;  // the loop region drawn in the strip, from cycleX0_ to cycleX1_
    int cycleX0_ = 0, cycleX1_ = 0;
    bool resizeUndo_ = false;
    // A point of a curve dragged: its lane, its index, whether the undo step is taken; Alt: the segment's
    // tension instead (Curve), from the y pressed.
    int laneDrag_ = -1, lanePoint_ = -1, laneTension0_ = 0, laneY0_ = 0;
    // The rows while ArrangeView::paint runs (nullptr otherwise): its headRect, muteRect, laneRect... read them
    // without making them again, with the preference arrangeAutoUnder, at each call (optimisation review 22/11/2026,
    // O20).
    mutable const std::vector<Row>* paintRows_ = nullptr;
    int levelDrag_ = -1;  // the track whose volume slider is dragged, -1 none
    int rowDrag_ = -1;  // the BPM (0) or TK (1) slider dragged, -1 none
    std::array<double, 2> shownRow_{};  // the values those sliders show, to repaint them
    std::array<int, plugin::kTracks> shownLevel_{};  // the faders the volume sliders show, to repaint them
    bool laneUndo_ = false, laneTension_ = false;
    int pressItem_ = -1, pressTrack_ = -1;  // the press of a lasso or of a block of a selection
    bool pressAlt_ = false;                 // with Alt: the whole group of repeats
    bool keepSel_ = false;                  // a block of a selection of several pressed
    // The drag of a block (from the press to the release): the item pressed, the one under the pointer, whether the
    // pointer went past 5 px, where it was pressed.
    int dragFrom_ = -1, dragTo_ = -1;
    bool dragMoved_ = false;
    gemui::Point dragAt_{};
};

}  // namespace stym::pluginui
