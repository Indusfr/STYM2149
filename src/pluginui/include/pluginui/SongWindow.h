// STYM2149 — pluginui: Song window (#songWin of the prototype), chaining of the patterns
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Transport (#songTbar), Add button, banks and patterns, list of blocks (#songList: 12 columns at the width of their
// longest block, 2 px gap), selection with the mouse (Shift: several blocks), drag and drop, block menu, keyboard
// control (songKey) when the window is in front. Opening the window turns Song mode on, closing it turns it off
// (openSongWin, closeSongWin). Positions and sizes: the prototype's CSS boxes at 100 % (window at 170, 170, as wide
// as its longest content).
//
// The Song lives in the non-automatable state (ymseq::Project::song); the selection, the keyboard cursor and the
// drag in progress live only as long as the plugin window, the clipboard in the session.
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "gemui/Scroll.h"
#include "plugincore/State.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/SongTime.h"
#include "pluginui/Session.h"
#include "pluginui/ToolBar.h"
#include "pluginui/Widgets.h"
#include "ymseq/Song.h"

namespace stym::pluginui {

class MainWindow;
class SongWindow;

// Button that remembers Shift on click (ev.shiftKey of the prototype: Add, blocks).
class ShiftButton : public gemui::Button {
public:
    using gemui::Button::Button;
    // Shift was held at the last release (read by onClick).
    bool shift() const noexcept { return shift_; }
    void mouseUp(const gemui::MouseEvent& e) override {
        shift_ = e.mods.shift;
        gemui::Button::mouseUp(e);
    }

protected:
    bool shift_ = false;
};

// Block of the list: button of the prototype, at 45 % while it is dragged (.dragsrc).
class SongChip : public ShiftButton {
public:
    // Block `index` of window `w`; a press starts a drag of it (SongWindow::dragStart), a release drops it.
    SongChip(SongWindow& w, int index) : w_(w), index_(index) {}
    int index() const noexcept { return index_; }
    // Faded while the block is dragged.
    double opacity() const noexcept override;
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    bool escapeCancels() const noexcept override { return true; }

private:
    SongWindow& w_;
    int index_;
};

// A pattern button of the Song window: a click picks the pattern; dragged onto the entries, it inserts an
// entry of its pattern before the one it is dropped on, or after the last one.
class SongPatButton : public gemui::Button {
public:
    // Attaches the button to window `w` as pattern button `slot` (0-7 of the bank shown).
    void bind(SongWindow& w, int slot) {
        w_ = &w;
        slot_ = slot;
    }
    // A click picks the pattern; a drag of more than a few pixels carries it onto the entries (patDrag*).
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    bool escapeCancels() const noexcept override { return true; }

private:
    SongWindow* w_ = nullptr;
    int slot_ = 0;
};

// The Song window, a member of MainWindow (message thread). It owns one SongChip per block, created on demand and
// only hidden when the Song gets shorter.
class SongWindow : public gemui::FloatWindow {
    friend class SessionWindow;  // a take of Rec and the snapshots: one undo step of the Song

public:
    static constexpr int kX = 170, kY = 170, kMinW = 340;  // #songWin: left 170, top 170, min-width 340
    static constexpr int kColumns = 12;                    // #songList: repeat(12, max-content)
    // Scrolling and zoom: kRows rows of entries at once, the wheel scrolls them; Ctrl+wheel changes the
    // number of columns among kZoomColumns (12 by default, the preference songColumns).
    static constexpr int kRows = 6;
    static constexpr std::array<int, 6> kZoomColumns = {4, 6, 8, 12, 16, 24};

    // Builds and wires the controls; the blocks are created by refresh().
    explicit SongWindow(MainWindow& main);

    // Opens the window and turns Song mode on (openSongWin); closing it turns it off (closeSongWin).
    void show();
    // Window opened or closed according to the state's Song mode (state read back by the host), without touching
    // the state.
    void syncMode();
    // Reads the Song again (blocks, selection kept inside it, transport, patterns, times); refreshEngineStatus lights
    // the entry played and keeps it in view.
    void refresh();
    void refreshTitle();  // SONG - title - composer of Project info
    void refreshEngineStatus(const plugin::EngineStatus& t);
    bool lit(int i) const;  // the block shown pressed: played, or where Play goes on
    // Keyboard control (songKey) when the window is in front: true = key taken.
    bool songKey(const gemui::KeyEvent& e);
    void applyUndo(const UndoEntry& e);  // Song step (applyUndoEntry)

    // Rectangle of a control by the prototype's id (captures, tests): "songAdd", "songHint", "songTrPlay"... for the
    // window's transport, "songChip3" for the fourth block.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // A pattern (0-7) or bank (0-3) button of the row shown (tests: greyed when empty).
    const gemui::Button& patternButton(int i) const { return pats_[size_t(i)]; }
    const gemui::Button& bankButton(int i) const { return banks_[size_t(i)]; }
    // "Length 3:42, 96 bars..." under the blocks (tests)
    const std::string& timeText() const noexcept { return timeLab_.text(); }
    // Tooltip of block i (tests).
    std::string chipTip(int i) const { return chips_[size_t(i)]->tip(); }
    // the block's text, with its pattern's name (tests)
    const std::string& chipText(int i) const { return chips_[size_t(i)]->text(); }

    // Screen state (captures, tests).
    const ymseq::SongSel& selection() const noexcept { return sel_; }
    // Keyboard cursor: the block the arrow keys move.
    int cursor() const noexcept { return cur_; }
    void setSelection(ymseq::SongSel sel, int cursor);
    // fn on the Song and the selection s, in one undo step; with rep >= 0 and s one entry of several repeats, on that
    // repeat alone, made an entry of its own (Song::isolateRepeat), then selected.
    void editRepeat(const ymseq::SongSel& s, int rep,
                    const std::function<void(ymseq::Song&, const ymseq::SongSel&)>& fn);
    // The next undo step of the Song skipped (the Sequencer's repeats made entries of their own just took it);
    // off again once the edit is done.
    void skipUndoOnce(bool on) noexcept { skipUndo_ = on; }

    void paintOver(gemui::Painter& p) override;  // outlines of the selection, the cursor and the drag target
    // the wheel scrolls the rows of blocks, Ctrl+wheel changes the columns
    bool mouseWheel(const gemui::WheelEvent& e) override;
    // Columns of blocks shown and the first row shown (scrolling); rowsText: "Rows 1-6 of 9" when they do not all fit.
    int columns() const noexcept { return cols_; }
    int topRow() const noexcept { return top_; }
    void setColumns(int c);  // one of kZoomColumns (the nearest), kept in the preferences
    const std::string& rowsText() const noexcept { return rowsLab_.text(); }
    const gemui::ScrollBar& rowsBar() const noexcept { return rowsBar_; }  // (tests)
    gemui::ScrollBar& rowsBar() noexcept { return rowsBar_; }

    // The toolbar, shown by Toolbar (preference songToolbar), small buttons; the Sequencer's has the same
    // actions on the same selection (entryToolGroups(false)).
    bool toolbarShown() const;
    ToolBar& toolbar() noexcept { return toolbar_; }
    std::vector<std::vector<ToolBar::Tool>> entryToolGroups(bool song);
    // Around a refresh of a toolbar: the menu of the selection built once for all its buttons.
    void beginTools();
    void endTools() { toolItems_.reset(); }

private:
    ToolBar toolbar_{true};
    SwitchLabel labToolbar_{"Toolbar"};
    gemui::Button toolbarBtn_;
    std::optional<std::vector<gemui::MenuItem>> toolItems_;
    // The entry of the selection's menu whose label starts with `prefix` (one of `prefix` and `also`), greyed when
    // nothing is selected; sub: those entries as the choices of a pop-up button.
    gemui::MenuItem entryTool(std::string_view prefix, std::string_view also = {}, bool sub = false);
    friend class SongChip;
    friend class SongPatButton;
    friend class MainWindow;
    friend class SurfaceLink;
    friend class SeqWindow;
    friend class TrackerWindow;
    friend class ArrangeWindow;
    friend class ArrangeView;
    friend class TrackerOrder;  // the menu of its entries

    // The Song edited (the current one of the project's Songs) and the session.
    const ymseq::Song& song() const noexcept;
    EditorSession& ses() const noexcept;
    void edit(const std::function<void(ymseq::Song&)>& fn);  // change of the Song, one undo step before
    void pushUndo();                                          // pushSongUndo
    bool skipUndo_ = false;  // skipUndoOnce

    // build creates the widgets, wire connects them, layout places them (the width follows the longest row of blocks).
    void build();
    void wire();
    void layout();
    // One SongChip per entry, created when the Song grows, hidden when it shrinks; the transport and the pattern
    // buttons follow the Piano Roll's.
    void rebuildChips();
    void refreshTransport();
    void refreshPatterns();
    void refreshTimes();  // length of the Song and of the selection, the blocks' tooltips

    // Blocks.
    // Click on block i (Shift: adds it to or takes it from the selection); right click: its menu (entryItems).
    void clickChip(int i, bool shift);
    void chipMenu(int i);
    // The entries of block i's menu, on the selection (block i alone when outside it); the Sequencer window's block
    // menu too.
    std::vector<gemui::MenuItem> entryItems(int i);
    // Boxes of the block menu, on the selection.
    void tempoPrompt(const ymseq::SongSel& s);
    void transposePrompt(const ymseq::SongSel& s);  // a transposition per pattern entry, "A1+3"
    // Sections and loop region: the loop region set on entries a to b (Loop switched on); the section that
    // starts at entry i ends before the next marker; Play in a loop: its region, then Play from its start.
    void loopEntries(int a, int b);
    // the selected pattern entries made to play another pattern, typed A1 to f8
    void replacePrompt(const ymseq::SongSel& s);
    // Per-track variation: the submenu of track t in entry i (the selection when i is in it): the entry's
    // pattern, silent, or another pattern's lane (a prompt).
    // rep (the Sequencer's cell): the repeat of entry i pressed, made an entry of its own when it acts on that
    // entry alone (one undo step); -1: the whole entry.
    gemui::MenuItem trackVariationItem(int i, int t, int rep = -1);
    void trackPatternPrompt(const ymseq::SongSel& s, int t, int rep = -1);
    // "Volume here..." of track t in entry i (Authentic 3ch and Multi-PSG): % of its VOL row in the selection.
    gemui::MenuItem trackVolumeItem(int i, int t, int rep = -1);
    // Last entry of the section starting at entry i (before the next marker); playSection plays it in a loop;
    // sectionsItem: the Sections submenu (markers and loop region).
    int sectionEnd(int i) const;
    void playSection(int i);
    gemui::MenuItem sectionsItem();
    // Extended Song: special entry after block i, length of Rest and Note-off, entries of a jump.
    void insertSpecial(int i, const ymseq::SongEntry& e);
    void lengthPrompt(const ymseq::SongSel& s);
    void loopPrompt(const ymseq::SongSel& s);
    void jump(int i);  // Enter: jump to this block
    // Several Songs: the Song button's menu, a Song chosen (played from its start while the sequencer plays
    // in Song mode), the name prompt.
    void songMenu();
    void pickSong(int i);
    void renamePrompt();
    // Name of Song i as shown: its own, or "Song n" in the interface language.
    std::string shownName(int i) const;
    // The selection reduced to block i.
    void selectOnly(int i);
    // Drag and drop (pointerdown, pointermove, pointerover, pointerup).
    void dragStart(int i, gemui::Point at);
    void dragMove(gemui::Point at);
    bool dragEnd(bool shift = false);  // true if the gesture moved (the click that follows does not select)
    void dragCancel();  // the press ended without a release: no drop
    // Block under point p, -1 none.
    int chipAt(gemui::Point p) const;

    MainWindow& m_;
    // Transport (#songTbar, .tbar: 11 px buttons), Add, notes.
    gemui::Button play_, pause_, rec_, loop_, start_, prev_, next_;  // pause_
    gemui::Button fromSel_;  // Loop from
    Rule tbarSep_;
    ShiftButton add_{"Add"};
    Paragraph hint_, keysHint_;
    // Banks and patterns (#songBanks, #songSlots).
    gemui::Label labBank_{"Bank"}, labPattern_{"Pattern"};
    std::array<gemui::Button, ymseq::kBankGroup> banks_;  // the banks of the group shown
    gemui::Button bankPrev_{"<"}, bankNext_{">"};
    std::array<SongPatButton, 8> pats_;
    // The Song played and edited: its name; a click opens the menu of the Songs.
    gemui::Label labSong_{"Song"};
    gemui::Button songSel_;
    Rule sep_;
    // List of blocks.
    std::vector<std::unique_ptr<SongChip>> chips_;
    std::vector<std::string> labels_;  // labels shown (rebuilt when they change)
    Paragraph rowsLab_;  // "Rows 1-6 of 9: ..." when the entries take more rows than kRows
    gemui::ScrollBar rowsBar_;  // beside the blocks, when they take more rows than kRows
    int cols_ = kColumns, top_ = 0;
    bool colsRead_ = false;
    int seenCur_ = -1, seenPos_ = -1;  // cursor and entry played at the last layout: a new one is brought into view
    Paragraph timeLab_;  // "Length 3:42, 96 bars. Selection ..." under the blocks

    // Screen state: selection (songSel), keyboard cursor (songCur), played block (songPos of the player, taken at
    // once after a jump) and playback in progress.
    ymseq::SongSel sel_;
    int cur_ = 0;
    // songPos_: the entry played, as the engine status says (or the one jumped to).
    int songPos_ = 0;
    bool playing_ = false;
    // Drag (sdFrom, sdDrop, sdMoved, sdX, sdY): block grabbed and block passed over (-1: none), whether the pointer
    // has gone beyond 5 px, and where it was pressed.
    int dragFrom_ = -1, dragDrop_ = -1;
    // A pattern dragged from its button: the pattern, where its entry goes (-1 none, size(): at the end).
    int patDrag_ = -1, patDrop_ = -1;
    bool patMoved_ = false;
    // Drag and drop of entries between the windows that show the Song (Indus, 22/12/2026 03:26-03:29): where
    // an entry dragged from here would go in another window (-1 none), and here when the drag comes from another.
    int otherDrop_ = -1, extDrop_ = -1;
    void hoverOther(gemui::Point at);  // MainWindow::songDragOver from this window

public:
    // The place an entry dropped at p goes (before entry i, or after the last one), -1 outside the entries' area.
    int dropIndexAt(gemui::Point p) const;
    void showDrop(int at);  // the bar where an entry dragged from the Sequencer goes, -1 none
    // An entry inserted at `at` (0 to size): a copy of entry `from` (its settings and curves), or the entry itself
    // moved there; or a new entry of pattern `pat` when from < 0. One undo step; the new entry selected.
    void dropEntry(int from, int pat, int at, bool move);

private:
    gemui::Point patAt_{};
    // Drag of a pattern button onto the entries: start, move (drop target shown), end (true if it moved, the
    // entry then inserted).
    void patDragStart(int slot, gemui::Point at);
    void patDragMove(gemui::Point at);
    bool patDragEnd();
    bool dragMoved_ = false;
    gemui::Point dragAt_{};
    // What paintOver and the faded block of a drag are drawn from: layout repaints the whole window only when
    // it differs from the one of its last repaint (each control repaints itself when it changes).
    struct Drawn {
        gemui::Rect bounds;
        std::pair<int, int> cycle;
        int cur = 0, patDrop = -1, dragFrom = -1, dragDrop = -1;
        bool patMoved = false, dragMoved = false;
        ymseq::SongSel sel;
        std::vector<std::pair<gemui::Rect, bool>> chips;  // each block shown: its place, whether it has a marker
        bool operator==(const Drawn&) const = default;
    };
    Drawn drawn() const;
    std::optional<Drawn> drawn_;
};

}  // namespace stym::pluginui
