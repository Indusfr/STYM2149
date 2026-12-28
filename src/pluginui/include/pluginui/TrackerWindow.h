// STYM2149 — pluginui: Tracker window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The current pattern as a tracker: one line per step, one column per track (note, chord mark, INS, VOL, 1 to 4
// effect columns, mark of the rows without a letter), the BPM row of the pattern at the left. It edits the
// same data as the Piano Roll (ymseq/Tracker.h): the same pattern, focused track, undo history, transport and
// Step input, which is its Edit mode. A floating window of the Studio view, opened with ^L or the
// Tracker button of the main window; the Song stays in its window, the Tracker shows the pattern played when Follow
// is on.
//
// The cursor's track is always the focused track (MainWindow::cur_): moving the cursor to another track focuses it,
// focusing a track elsewhere moves the cursor to it. Its step, field and the first track shown are kept by the
// session (EditorSession::trackerRow, trackerField, trackerFirst).
#pragma once
#include <algorithm>
#include <array>
#include <tuple>
#include <utility>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Scroll.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/Layout.h"
#include "pluginui/OrderColumn.h"
#include "pluginui/Session.h"
#include "pluginui/ToolBar.h"
#include "pluginui/KeysPanel.h"
#include "pluginui/MixerWindow.h"
#include "pluginui/Widgets.h"
#include "ymseq/Edit.h"
#include "ymseq/Song.h"
#include "ymseq/Tracker.h"

namespace stym::pluginui {

class MainWindow;
class TrackerWindow;

// Fields of a track's column, in the cursor's order: note, its chord voices, the two digits of INS, VOL, then
// per effect column its letter and its two digits.
// After the effect columns, the Piano Roll rows that the track unfolds, one field of two characters each.
// INS: three hex digits, 001 to FFF (Indus, 14/11/2026 20:10, « Élargis la colonne INS »).
// CH (Indus, 23/12/2026 05:30): on the Digidrum track of Authentic 3ch and Multi-PSG without Merge Digi, the YM
// channel its hits play on (Hxx), one character between INS and VOL; last in the enum, its place given by trackerPos.
enum class TrackerField : uint8_t { Note, Voice, InsHi, InsMid, InsLo, Vol, FxLetter, FxHi, FxLo, Row, Ch };
// A cursor position inside one track's column: the kind of field and which column of that kind.
struct TrackerPos {
    TrackerField field = TrackerField::Note;
    // voice column of Voice (0: voice 2), effect column of FxLetter, FxHi, FxLo, row column of Row (0: the first shown)
    int column = 0;
};
// Field index (EditorSession::trackerField) → field, and back, for a track with `nv` voice columns and `fx` effect
// columns; count of the fields of a track with `fx` effect columns, `nv` voice columns and `nr` row columns.
// `ch`: 1 when the track shows the CH column, after INS.
// ins 0: no INS column, its three fields left out.
TrackerPos trackerPos(int index, int nv = 0, int fx = 4, int ch = 0, int ins = 1) noexcept;
int trackerIndex(TrackerPos p, int nv = 0, int fx = 4, int ch = 0, int ins = 1) noexcept;
inline int trackerFields(int fx, int nv = 0, int nr = 0, int ch = 0, int ins = 1) noexcept {
    return 5 + nv + ch + 3 * fx + nr - (ins > 0 ? 0 : 3);
}

// Text of a note in the Tracker (no "-"): English "C4 ", "C#4" (3 characters); Latin "Do4  ", "Sol#4" (the name, the
// octave, then spaces to 5 characters, Indus 11/11/2026 16:10); percussion "P1 " ("P1   " in Latin).
std::string trackerNoteText(int absNote, bool latin);
// Percussion: the instrument of row 0-7 ("P1" to "P8", or the drum's name on a Chipdrum track).
std::string trackerDrumText(int row, bool latin, bool chipdrum = false);

// The grid: header of the tracks above the lines (their buttons are the window's), lines of 16 px, characters of 8 px.
class TrackerGrid : public gemui::Widget {
public:
    static constexpr int kCharW = 8;
    // A line 16 px high in the system font, or 8 px in the 8x8 font (Settings > Tracker font; Indus, 12/11/2026 04:23):
    // twice as many lines, the columns as wide.
    int rowH() const;
    // Character pitch: the columns are as wide in both fonts (8 px per character), only the line height changes.
    int px() const { return rowH(); }
    // The header of the tracks above the lines: their buttons (28 px), then the names of their columns (16 px; Indus,
    // 12/11/2026 11:06).
    static constexpr int kButtonsH = 28, kLabelsH = 16;
    static constexpr int kHeadH = kButtonsH + kLabelsH;
    // The levels: under the track buttons, each track's VU meter (8 px with its frame), then its
    // volume slider (the Mixer's fader, as the Session's Level row); the header kLevelH taller while they show.
    // Each an option: the slider at kVuY without the meter; the header 10 px taller for the meter, 12 for the
    // slider, kLevelH for both.
    static constexpr int kVuY = 24, kVuH = 8, kSliderY = 34, kSliderH = 12, kLevelH = 20;
    int sliderY() const;  // kSliderY, or kVuY without the meter
    int levelsH() const;  // the height of the levels shown, from kVuY
    // The header's heights as shown: kButtonsH and kHeadH, plus the levels.
    int buttonsH() const;
    int headH() const { return buttonsH() + kLabelsH + hostH(); }
    // The HOST line under the columns' names: the notes the host holds on each track, once a note came from
    // it; 0 before.
    int hostH() const;
    // The level slider of track t's column, empty without the levels or for a track not shown.
    gemui::Rect sliderRect(int t) const;
    // Line number (3), BPM (3) and TIK (2, the ticks of a line, Indus 13/11/2026 21:48), a space between and
    // after them.
    static constexpr int kLeftChars = 11;
    // Draws the pattern of `w` and forwards the mouse to it; it holds no data of its own.
    explicit TrackerGrid(TrackerWindow& w) : w_(w) {}

    // gemui::Widget overrides: drawing, a press moves the cursor (a drag draws a block with the Select tool), a double
    // click plays a note or opens the settings of a GEN or SRC value, the wheel scrolls the lines (Shift: the tracks;
    // Alt: the value under the pointer; Ctrl: the font).
    void paint(gemui::Painter& p) override;
    // Opaque: paint() first fills its whole box, so the window's face under it is not painted.
    bool covers(const gemui::Rect& r) const noexcept override { return bounds().intersect(r) == r; }
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseDoubleClick(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    std::string tipAt(gemui::Point p) const override;

    // Lines shown, plus one for the header row: only whole lines under the header (Indus, 12/11/2026 04:07, the
    // header taller than a line, the last one went 12 px past the grid, under the horizontal bar).
    int rows() const { return 1 + std::max(1, (bounds().h - headH() - kStatusH) / rowH()); }
    // The status line under the lines (Indus, 12/11/2026 09:27-09:34): a 2 px rule, then the whole step of the
    // cursor's track in words, on 16 px, the Ln BPM column's rule carried down beside it to the horizontal bar
    // (10:56-11:12); the window 18 px taller for it, the 32 lines kept.
    static constexpr int kStatusH = 18;
    // Cell under a point: track, step and field (nullopt outside the tracks); bpm: on the BPM column.
    struct Hit {
        int track = -1, step = -1, field = 0;
        bool bpm = false;
        bool tik = false;  // the TIK column
        int mark = 0;  // 1: on the chord mark, 2: on the end mark
    };
    std::optional<Hit> hitAt(gemui::Point p) const;
    std::string labelTip(gemui::Point p) const;  // a column's name under the track buttons
    // Rectangle of a field of a track at a step (desktop coordinates), empty if not shown.
    gemui::Rect fieldRect(int track, int step, int field) const;

private:
    // The controller's red frame, over the columns shown and their widths in characters.
    void paintCtrlFrame(gemui::Painter& p, const std::vector<int>& shown, const std::vector<int>& chars) const;
    TrackerWindow& w_;
    bool dragging_ = false;
    int levelTrack_ = -1;  // the track whose level slider is dragged, -1 none
};

static_assert(TrackerOrder::kCharW == TrackerGrid::kCharW, "the order column's characters are the grid's");

class TrackerWindow : public gemui::FloatWindow, public OrderHost {
public:
    // The place and width of the Piano Roll; its height that of the Piano Roll with every control row
    // and the overview shown (Indus, 11/11/2026 18:35), then 84 px less: a grid of 32 lines in the normal font, 64 in
    // 8x8 (Indus, 12/11/2026 04:33).
    // Wider by the bar on the window's right edge, the toolbar as wide as the Piano Roll's; the bottom bar takes the
    // height the grid's own bar had; the bars as thick as the title bar's boxes, 6 px taller so that the 32
    // lines stay; 8 px taller for the Piano Roll button on the Steps row.
    static constexpr int kX = 4, kY = 96, kW = 1264 + gemui::TitleBar::kBox,
                         kH = 805 + gemui::TitleBar::kBox - 18 + TrackerGrid::kStatusH + TrackerGrid::kLabelsH;
    // Smaller down to 8 lines of the Normal font, 24 lines of 16 px fewer than its 32 (Indus, 07/12/2026 03:47, it stopped
    // at 28), the size it opens at still kH.
    static constexpr int kMinH = kH - 24 * 16;
    static constexpr int kMaxShown = 16;  // track headers at most (8 visible at 18 characters in 1264 px)

    // Builds and wires the controls, then takes back the size kept in the preference "trackerSize".
    explicit TrackerWindow(MainWindow& main);

    // Resizable (Indus, 14/11/2026 00:30): never smaller than kW × kMinH (and the keyboard under it), the size
    // kept in the preferences ("trackerSize").
    int minWidth() const override { return kW; }
    int minHeight() const override { return kMinH + keysHeight(); }

    // Opens the window in front, read again.
    void show();
    // Switching between the two views of the pattern (Indus, 11/11/2026 17:24): the other window takes this
    // one's place and its cursor step, this one closes; the data, shared, stays as it is.
    void toSequencer();
    // Song and Sequencer buttons (tests: their small square).
    const gemui::Button& songButton() const noexcept { return song_; }
    // The other way: takes the Piano Roll's place and its cursor step, and the Piano Roll closes.
    void fromSequencer();
    // Reads the pattern and the controls again (after any change of the state); refreshEngineStatus follows the step
    // and the Song entry played, the VU meters and the keys, at 30 Hz.
    void refresh();
    void refreshEngineStatus(const plugin::EngineStatus& t);
    // The lines and the tracks a grid controller's pads cover, framed in red as in the Session: showCtrlFrame
    // scrolls the view to the frame (not the lines in Centered, which follow the line played or the cursor);
    // repaintGrid draws it again.
    void showCtrlFrame();
    // The controller frame's left and right edges out of sight: a track of the frame not shown.
    std::pair<bool, bool> ctrlFrameOut(const std::vector<int>& shown) const;
    std::pair<bool, bool> ctrlFrameOut() const { return ctrlFrameOut(shownTracks()); }
    void repaintGrid() { grid_.repaint(); }
    // How the grid of a controller follows the line played (Indus, 21/12/2026 03:54, « en mode paged,
    // l'affichage sur le contrôleur se comporte comme en centered »): as this window, Centered or Paged, while playing.
    bool centeredNow() const;
    int playedStep() const noexcept { return playStep_; }  // the line played, -1 none (the grid's)
    bool pagedNow() const;
    // Keys when the window is in front: true = taken.
    bool key(const gemui::KeyEvent& e);
    // A note from MIDI or the screen keyboard, Edit mode on and the window in front of the Piano Roll: written at
    // the cursor. False when the Tracker does not take it.
    bool takesInput() const;
    bool recordNote(int note, int velocity);
    // A MIDI key released: the chord being written ends with the last key.
    void recordRelease(int note);

    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    const TrackerGrid& grid() const noexcept { return grid_; }
    const TrackerOrder& order() const noexcept { return order_; }
    TrackerOrder& order() noexcept { return order_; }  // tests
    void keysMod(int v) { keys_.kbd.setMod(v); }  // modulation wheel 0-127 drawn on the keys panel
    void keysBend(int v) { keys_.kbd.setBend(v); }  // pitch bend wheel -8192 to 8191 drawn there
    // The keys panel under the grid (tests).
    const KeysPanel& keys() const noexcept { return keys_; }

    // Tracks shown from the first one, as many as fit (the tracks that do not exist have no column).
    std::vector<int> shownTracks() const;
    // Item 11 (Indus, 25/11/2026 09:12): the track the Instrument menu loads into, its family greying the
    // others: the cursor's column, or with Merge Digi the Digidrum track merged into it when the cursor is on one of
    // its hits (Dnn in the note's place).
    int instrumentTrack() const;
    // The Tracker for Session (Indus, 25/11/2026 09:17, T1 to T4), in Session as the Piano Roll is
    // (SeqWindow::sessionMode). T1: each column shows the clip its track plays, else the one it waits for, else the
    // current pattern; the cursor's column the current pattern, the clip edited (P2 makes it the one its track plays),
    // so that the keys and MIDI write into it (T4). columnPattern: nullptr for the current pattern.
    bool sessionMode() const;
    int columnClip(int t) const;
    const ymseq::Pattern* columnPattern(int t) const;
    // T3: a column whose clip does not play in the Session has no row lit (polyRow's answer).
    static constexpr int kSilentRow = -2;
    int columnRow(int t) const noexcept { return polyRow(t); }  // the row lit in t's column (tests)
    // Merge Digi: in the 3-channel modes, the Digidrum track shown in the column of the YM voice that plays it.
    bool mergeDigi() const;              // the option on, in Authentic 3ch or Multi-PSG
    void setMergeDigi(bool on);
    int digiOf(int t) const;             // the Digidrum track merged into YM track t, -1 none
    bool digiUsed(int d) const;          // Digidrum track d has a hit in a pattern of the project
    int mergeHost(int t) const;          // the YM track that shows Digidrum track t, -1 when t is shown
    bool digiHitAt(int t, int s, const ymseq::Pattern* side = nullptr) const;  // a hit of t's merged track at line s
    // The hit shown in t's merged column at the Digidrum track's line ds, t's own line being s: none where the
    // Digidrum priority is Note and t has a note there, the note playing.
    bool digiPlayedAt(int t, int ds, int s, const ymseq::Pattern* side = nullptr) const;
    // Merge Digi (Indus, 22/12/2026 08:45): the track whose INS, VOL and effects show on t's line s (the
    // Digidrum track's line ds, -1: s), the merged Digidrum track's where its hit plays, t otherwise; fieldTrack:
    // the track the cursor's field writes (the Note field and the others: the cursor's track).
    int hitTrack(int t, int s, const ymseq::Pattern* side = nullptr, int ds = -1) const;
    // Merge Digi in the Session: of a column's two tracks, the one whose clip does not play while the other's
    // does: 1 the YM voice, 2 the Digidrum track; 0 when both play, neither, or the column hosts no hits.
    int mergeSilent(int t) const;
    // mergeSilent of every track, kept from the last engine status or layout of the heads (review,
    // O1): read by the grid's cells and polyRow, where each call went through the Digidrum track's lane.
    int silentOf(int t) const noexcept { return t >= 0 && t < int(ymseq::kTracks) ? silent_[size_t(t)] : 0; }
    void refreshSilent();
    int playRow() const noexcept { return playStep_; }  // the line played, -1 none (tests)
    const gemui::Button& headButton(size_t i) const { return heads_[i]; }  // the column heads, left to right (tests)
    int fieldTrack() const;
    // The VOL slider of a merged hit: the Digidrum track's volume at its line s, one undo step.
    void openHitVol(const gemui::Rect& cell, int d, int s);
    // Merge Digi off: the note of a YM voice or the hit of the Digidrum track at line s (the line of the
    // screen; each track at its own line there) that does not play, the other one taking the channel.
    bool unplayedAt(int t, int s, const ymseq::Pattern* side = nullptr) const;
    bool typeDigiPad(int pad);           // keypad 1-8 on a merged note column: a hit of the Digidrum track; 0 clears it
    std::string headName(int t) const;   // "A1 + Digi1" for a merged column
    // The Digidrum track of the chip of YM track t, whatever the channel its hits play on, -1 when there is none
    // (digiOf is the one whose column t hosts); a hit of a sample with a channel of its own shows in the
    // column of that channel (B-6).
    int digiTrackOf(int t) const;
    // The tracks that have a column of their own, in order: a merged Digidrum track has none (B-2); the next
    // of them from t in the direction dir (-1 when there is none that way); the column the cursor is in (its track,
    // or the host of its column when it sits on a merged track, B-1). The list belongs to the Merge Digi
    // table (O-B6): it holds until one of that table's inputs changes, which no caller does while it reads it.
    const std::vector<int>& trackColumns() const;
    int nextColumn(int t, int dir) const;
    int cursorColumn() const;
    int trackChars(int t) const;  // width of a track's column in characters, the gap after it included
    int noteChars() const;        // 3 (English) or 5 (Latin)
    int fxColumns(int t) const;     // shown: 1 to 8, Expand included
    int ownFxColumns(int t) const;  // the track's own, 1 to 8
    // Chord voice columns shown, 0 to 7: none on a percussion or Monophonic track, nor in Authentic 3ch.
    int voiceColumns(int t) const;
    bool chordColumns(int t) const;  // the track can show chord voice columns
    // Piano Roll rows unfolded as columns, in their order; the rows with a value at step s that none shows.
    std::vector<ymseq::TrackerRow> rowColumns(int t) const;
    std::vector<ymseq::TrackerRow> hiddenRows(int t, int s) const;
    // The AUTO columns: one per automation curve of the track (Settings > Tracker AUTO columns, on by default),
    // after its rows, three characters each: the curve's value at each line of the Song entry shown (the one played,
    // or last jumped to), where it changes; blank when that entry does not play the current pattern. Shown, not typed
    // into: the curves are drawn in the Sequencer window.
    std::vector<int> autoParams(int t) const;
    // Position of line s on the curves' time line (steps), nullopt when the entry shown does not play the pattern.
    std::optional<double> autoX(int s) const;
    // Three characters; sideAt: a line of a pattern beside (Centered), that pattern's first step on the
    // curves' time line.
    std::string autoText(int param, int s, std::optional<double> sideAt = std::nullopt) const;
    std::string autoLabel(int param) const;        // three characters
    int fields(int t) const;                   // fields of a track's column
    bool collapsed(int t) const;               // reduced to its note column
    void toggleCollapse(int t, bool all);      // double click on its name; Ctrl: every track
    // The whole column of track t at step s; of step s of pattern `side` (a pattern of the Song beside the current one)
    // when given, its chord and fold marks left blank.
    std::string cellText(int t, int s, const ymseq::Pattern* side = nullptr, std::optional<double> sideAt = std::nullopt) const;
    // What a track's column shows, read once for a whole paint (optimisation review 27/11/2026, OU2): cellText,
    // offScale, the marks and trackChars read the preferences and build the rows and AUTO lists again for every cell
    // otherwise, although none of them changes while a frame is painted.
    struct ColumnShape {
        bool latin = false, unfold = false, drum = false, chipdrum = false, collapsed = false;
        int noteChars = 3, fx = 1, voices = 0;
        bool ins = true;  // the INS column (none on a Digidrum track without an instrument)
        int ch = 0;  // the CH column's characters: 0 none, 2 in Authentic 3ch ("A "), 3 in Multi-PSG (C16)
        std::vector<ymseq::TrackerRow> rows;  // rowColumns
        std::vector<int> autos;               // autoParams
    };
    ColumnShape columnShape(int t) const;
    // digiStep: the step of the Digidrum track merged into the column, which keeps its own loop when the host track
    // plays one of its own (polymetry); -1: s.
    std::string cellText(const ColumnShape& c, int t, int s, const ymseq::Pattern* side,
                         std::optional<double> sideAt, int digiStep = -1) const;
    int trackChars(const ColumnShape& c, int t) const;
    // The characters of cellText that belong to a note outside the Piano Roll's Scale (bit i: character i), greyed
    // (Indus, 25/11/2026 22:17): the note and the chord voices shown; none without a scale or on a drum track.
    uint64_t offScale(int t, int s, const ymseq::Pattern* side = nullptr) const;
    // The same with the Scale and root read once by the caller (a paint asks it for every cell: B-1 of the review of
    // 25/11/2026).
    uint64_t offScale(int t, int s, const ymseq::Pattern* side, int scale, int root) const;
    uint64_t offScale(const ColumnShape& c, int t, int s, const ymseq::Pattern* side, int scale, int root) const;
    ymseq::EditContext editContext() const;  // the Sequencer's context (Scale, root...) of the edits
    std::string columnLabels(int t) const;     // the names of its columns, as wide
    // The character of its first curve column in columnLabels, -1 without one; each is 4 wide.
    int autoChar(int t) const;
    // The status line: its parts, the one of the cursor's field marked (drawn in reverse video).
    struct StatusPart {
        std::string text;
        bool cursor = false;
        int slot = 0;      // width kept for it, in pixels, so that the parts after it stay put
        bool dash = true;  // " - " before it; false: a space (the commands after "CMD :")
    };
    std::vector<StatusPart> statusParts() const;
    TrackerPos posOf(int t, int field) const;  // a field of the track
    int indexOf(int t, TrackerPos p) const;     // and back (with the CH column)
    // The CH column of the Digidrum track, the kind its effect columns leave out (Hxx, shown in CH), and the
    // channel played at a line (0 A, 1 B, 2 C), `own` when an Hxx sits on that line of the track.
    bool chColumn(int t) const;
    bool insColumn(int t) const;  // false on a Digidrum track without an instrument in the pattern
    int insChars(int t) const;    // 4 ("001 "), 0 without
    int insTrack_ = -1, insWas_ = 1;  // the cursor's track and its INS column at the last refresh (N4)
    int chChars(int t) const;  // 0, 2 or 3
    std::string chText(int t, int s, const ymseq::Pattern* side = nullptr) const;  // "A ", "B2 ", "C16"
    int chPlayed(int t, int s, const ymseq::Pattern* side = nullptr) const;  // the hit's channel, -1 none
    bool lineHxx(int t, int s, const ymseq::Pattern* side = nullptr) const;  // an Hxx of t's chip on line s
    std::function<bool(ymseq::Lane&)> chEdit(int t, int s, int v) const;   // CH typed: this hit alone
    ymengine::SeqCmd cmdSkip(int t, int s = -1, const ymseq::Pattern* side = nullptr) const;  //
    struct DigiCh {
        int channel = 0;
        bool own = false;
    };
    DigiCh digiChAt(int t, int s, const ymseq::Pattern* side = nullptr) const;
    // The channel of chip k at each line of pattern p (B1/B2/O1): from the one carried in, each line's Hxx, the
    // track furthest right winning on a line as in the engine; kept for one frame while the grid paints.
    const std::array<int8_t, ymseq::kSteps>& digiChLines(int k, const ymseq::Pattern& p) const;
    int digiChCarried(int k) const;  // the channel the current pattern starts with
    void chMenu(const gemui::Rect& cell, int t, int s);  // right click on CH
    int firstChar(int t, int field) const;      // the first field of the value at field
    int ticksAt(int s) const;  // TIK column: the line's ticks (Sxx), 0 if none
    void ticksMenu(const gemui::Rect& cell, int s, bool remove);
    int fieldChar(int t, int field) const;   // first character of a field in the track's column
    int fieldWidth(int t, int field) const;  // characters of a field

    // The cursor (tests).
    // Cursor's step, field index (in the track's fields) and track (the focused track).
    int cursorRow() const noexcept;
    int cursorField() const noexcept;
    int cursorTrack() const noexcept;
    // Block selected: tracks a..b, steps from..to (nullopt: none).
    struct Block {
        int t1, t2, s1, s2;
    };
    std::optional<Block> block() const;
    // The tracks a block edits, in order (B-7): each column from t1 to t2, the Digidrum track merged into it
    // just after it, so that a block takes what its columns show and never writes a hidden column on its own.
    std::vector<int> blockTracks(const Block& b) const;

    // Editing (keys, tests): the cursor moved, then what the keys do.
    void moveTo(int track, int row, int field);
    void moveCursor(int track, int row, int field);  // moveTo without the Audition
    void typeNote(int row);  // row relative to the track's octave (percussion: 0-7)
    // Edit mode keys at the cursor: note off, a hex digit of INS, VOL or an effect, an effect letter; clearField
    // empties the field, clearStep the whole step; insertStep pushes the steps below down, deleteStep (Backspace) pulls
    // them up. Each is one undo step of the pattern (editCursor).
    void typeOff(bool next = true);  // next: then down by the edit step (not from a menu)
    bool typeHex(int digit);
    bool typeLetter(char32_t letter);
    void clearField();
    void clearStep();
    void insertStep();
    void deleteStep();
    // ^C ^X ^V on the block (else the cursor's step); the block clipboard is the session's.
    void copyBlock(bool cut);
    void pasteBlock(bool mix = false);  // mix: only into what is empty (Alt+V)
    void blockInstrument();             // Alt+I: INS of the block, the track's instrument
    void blockSpread(bool expand);      // Alt+G / Alt+S: the lines of the block twice as far apart / closer
    void blockHumanize();               // Alt+H: VOL and a short Dxx drawn on the notes of the block
    uint32_t seed_ = 0;                 // the draws of Alt+H: set by the tests, otherwise taken from the clock
    // Delete on the block (else the cursor's step), one undo step.
    void clearBlock();
    void selectAll();  // ^A: every line of the cursor's track
    void markBlock(bool end);        // Alt+B, Alt+E
    void toggleMix(int t, bool solo);  // F9, F10 and the M and S of the heads: the mixer's Mute and Solo
    bool transposeKey(int semis);    // Alt+Q/A, Shift+Alt+Q/A: the block or the note under the cursor
    bool interpolateBlock();         // ^I
    void insertLine(bool remove);    // Shift+Insert, Shift+Backspace: on every track
    // Octave of the keyboard notes (0-8) and Edit step (lines the cursor advances after a write, 0-16): preferences
    // "trackerOctave" and "trackerStep", shared by every project.
    void setOctave(int o);
    void setEditStep(int n);
    int octave() const;
    int editStep() const;
    // Columns of a track kept in the project (TrackSeq): effect columns (1-8), voice columns, row columns (bit mask).
    void setFxColumns(int t, int n);
    void setVoiceColumns(int t, int n);
    void setRowColumns(int t, int mask);  // bit 1 << TrackerRow
    int rowMask(int t) const;
    // Expand (preference trackerExpand): every track shows the rows and voices that hold a value.
    bool unfoldAll() const;
    // With Expand, the columns a track takes in the widest of its patterns, all of the project's (Indus, 18/11/2026
    // 07:58): its width the same whatever the pattern shown, played or edited. Read again by refresh().
    struct LaneUse {
        int cmds = 0, voices = 0, rows = 0;  // effect columns used, chord voices, rows holding a value (bit mask)
    };
    LaneUse laneUse(int t) const;
    void readSongUse();
    // The marks of a line: the chord mark unfolds the voice columns of the step, the end mark the rows that
    // hold a value there. False: nothing folded there.
    bool unfoldVoices(int t, int s);
    bool unfoldRows(int t, int s);
    bool foldVoices(int t, int s);  // a click on -
    bool foldRows(int t, int s);
    // Ctrl+click on a + or a - (Indus, 13/11/2026 05:08-05:09): mark 1 the chord voices, mark 2 the rows and
    // effects of track t, unfolded (open) to all that its steps hold, or folded; with Shift+Ctrl (Indus, 13/11/2026
    // 05:10), every track the same way (everyTrack). One undo step.
    bool foldWholeTrack(int t, int mark, bool open, bool everyTrack = false);
    char voicesMark(int t, int s) const;  // + folded, - unfolded, ' '
    char endMark(int t, int s) const;
    char voicesMark(const ColumnShape& c, int t, int s) const;
    // `cmds`: the number of commands of step s (trackerCmds), counted once by cellText.
    char endMark(const ColumnShape& c, int t, int s, int cmds) const;
    // A typed - on a signed row column: its sign.
    bool typeMinus();
    // The Piano Roll's menu of the row column under the cursor (right click).
    void rowMenu(int t, int s, int field);
    void fxMenu(int t, int s, int field);  // right click on an effect column

    // Find and replace (Alt+F, Indus 15/11/2026 20:53): the value `find` of a column replaced by `with` (empty: emptied,
    // a note left as it is) in the block, the cursor's track, the pattern or every pattern of the Song; one undo step.
    // The count replaced, -1 when a value is not one of that column. findNext: the cursor to the next line after it
    // that holds the value, in the same places (the Song's patterns: the current one only), from the top after the
    // last line; false when there is none.
    enum class FindWhere : uint8_t { Block, Track, Pattern, Song };
    int replaceAll(ymseq::TrackerFindKind kind, const std::string& find, const std::string& with, FindWhere where);
    bool findNext(ymseq::TrackerFindKind kind, const std::string& find, FindWhere where);
    void findBox();
    // Fade (Alt+O out, Shift+Alt+O in) and VOL of the block in % (Alt+K, a box); without a block, from the
    // cursor to the end of the track.
    void fadeBlock(bool in);
    void scaleBlock(int percent);
    void volumeBox();
    // Alt+R: the block backwards; Alt+P: the copy pasted again and again from the cursor to the end of the track
    // (paste flood).
    void reverseBlock();
    void pasteFlood();
    // Alt+wheel on INS, VOL or an effect column: its value one up or down, within the values it takes.
    bool wheelValue(int t, int s, int field, int d);
    // Alt+L: to a line, typed in the box, in the numbering of the lines (decimal from 1, or hexadecimal from
    // 00); Ctrl+1 to 4 set a bookmark on the cursor's line, Alt+1 to 4 go to it (shown in the line numbers' column).
    void gotoLine(int line);
    void gotoBox();
    void setMark(int k);
    bool jumpMark(int k);
    int markAt(int s) const;  // the bookmark (1 to 4) of line s, 0 none
    // The help of the field under the cursor in the status line: an effect's command in words, or the
    // commands that can be typed there.
    std::string fieldHelp() const;
    // Ctrl+D: the current pattern copied to the first free pattern, which becomes current; with a Song, put
    // after the entry played (or last jumped to). Returns it, -1 when every pattern is used.
    int clonePattern();
    // Render to sample: the block (or the cursor's line to the end of the pattern) played alone into the first
    // empty DMA slot, at its rate; the slot, -1 when none is free or nothing sounds.
    void renderToSample();
    // Right click on a note column: the block's tools, the find box, the bookmarks.
    void toolsMenu(const gemui::Rect& at, int track, int step, int field);
    // The order list: shown, its entries, the one played.
    // Shown: a Song exists and Settings > Tracker order list is on; jumpEntry jumps to Song entry i through the Song
    // window (SongWindow::jump).
    bool orderShown() const;
    // The column's view (Indus, 26/11/2026 08:39): the title a menu, Song or Session, kept in the preference
    // "trackerColumn"; before any pick, the Session in Session mode and the Song otherwise. orderMenu: that menu, and
    // how the Loops read (loopArrows, shared with the Session window).
    bool orderSession() const override;
    void orderMenu(const gemui::Rect& at) override;
    // The order column's reads (OrderHost).
    MainWindow& orderMain() const override { return m_; }
    const ymseq::Project& orderProject() const override { return proj(); }
    int orderHeadH() const override;
    int orderTitleY() const override;
    int orderRowH() const override;
    int orderBottomH() const override;
    bool orderSmallFont() const override { return smallFont(); }
    int orderSongPos() const override { return songPos_; }
    bool orderPlaying() const override { return playing_; }
    std::vector<int> orderColumns() const override { return shownTracks(); }
    int orderCursorColumn() const override { return cursorColumn(); }
    int orderDigiOf(int t) const override { return digiOf(t); }
    std::string orderColumnName(int t) const override { return headName(t); }
    // The grid controller drives the column (Indus, 26/11/2026 10:09): the window open, its column shown on
    // the Session, and in front of the Session window (or that one closed). The pads then follow the column: a pad
    // column per column of the Tracker, a pad row per scene shown; sceneOrder gives the scenes' first line to move.
    bool drivesGrid() const;
    TrackerOrder& sceneOrder() noexcept { return order_; }
    int orderEntry() const noexcept { return songPos_; }
    void jumpEntry(int i) override;

    // Settings > Tracker cursor Fixed (Indus, 13/11/2026 05:12): the cursor (the line played, with Follow)
    // stays in the middle of the lines, which scroll under it; above the first line and below the last, empty lines.
    bool fixedCursor() const;
    // Centered: the loop's line that line s of track t repeats past its own length, -1 none; editRow, the
    // line an edit at the cursor writes.
    int repeatOf(int t, int s) const noexcept;
    int editRow() const noexcept;
    bool toolbarShown() const;
    ToolBar& toolbar() noexcept { return toolbar_; }
    gemui::Button& followButton() noexcept { return follow_; }  // its menu (tests, captures)
    // The tracks with a curve of the Song, whether the Tracker shows its AUTO columns or not.
    bool trackAutomated(int t) const;
    // Track t has a point of one of its curves at line s of the entry shown.
    bool autoPointAt(int t, int s) const;
    // For each of `tracks`, the lines of the entry shown with a point of one of its curves (empty: none), for a frame.
    std::vector<std::vector<bool>> autoPointLines(const std::vector<int>& tracks) const;
    // Follow > Cursor stays on its line: in Centered, the cursor keeps its line while the song plays.
    bool cursorStays() const;

private:
    friend class TrackerGrid;
    friend class MainWindow;

    // Shortcuts into the session, the project and the track kinds; voices(): tracks of the voice mode (1 to 32).
    EditorSession& ses() const noexcept;
    const ymseq::Project& proj() const noexcept;
    int voices() const noexcept;
    bool drum(int t) const noexcept;
    bool chipdrum(int t) const noexcept;  // a Chipdrum track: drums by name
    // Preferences: Latin note names, hexadecimal line numbers, the 8x8 font.
    bool latin() const;
    bool hexLines() const;
    bool smallFont() const;  // the 8x8 font
    void setSmallFont(bool small);  // Ctrl+wheel
    // The first line shown may then be before line 0 (fixedCursor): the range of firstRow_.
    std::pair<int, int> firstRange() const;
    // Lines of the pattern; trackLength: the lines track t reads (its own length or division).
    int steps() const noexcept;
    int trackLength(int t) const noexcept;
    int laneLength(int t, const ymseq::Pattern* side) const noexcept;  // in `side` or the current pattern
    // The context the ymseq editors need for track t (length, octave, kind, voicing, scale).
    ymseq::EditContext contextOf(int t) const;
    TrackerPos curPos() const;                 // the cursor's field
    // Tooltip of a cell: the track, the line, and its commands in words.
    std::string tipOf(int t, int s) const;

    // build creates the widgets, wire connects them, layout places them; keysHeight: the keys panel's height, 0 hidden.
    void build();
    void wire();
    void layout();
    void hostChanged();  // the host's notes held changed: the HOST line drawn again
    int keysHeight() const;
    int userW_ = kW, userH_ = kH;  // size asked by the size box or the full box, keyboard left out
    // The transport row's widgets, for placeTransportRow.
    TransportRow transportRow() {
        return {play_,    pause_,   rec_,     loop_,    start_,   prev_,    next_,     tbarSep_,
                metro_,   launch_,  labLaunch_, labTrack_, trackSel_, insOpen_, insNum_, labBank_,
                bankPrev_, banks_,  bankNext_,  labPattern_, pats_,  &rowMute_, &rowSolo_, &tap_};
    }
    void refreshBar(bool layOut = true);  // layOut false: the caller lays the window out
    void mirror(gemui::Button& mine, gemui::Button& seq);  // a control of the Piano Roll's on its model
    // Header buttons of the tracks shown, with their Mute and Solo; placed over the grid's columns.
    void refreshHeads();
public:
    // The VU meters under the track buttons (Settings > Tracker VU meters): shown, a track's level and held
    // peak in % of the Mixer's scale, clipping.
    bool vuShown() const;
    bool sliderShown() const;  // the option Tracker volume sliders, off by default
    const TrackVu& vu() const noexcept { return vu_; }
private:
    bool scrollLines(double fracBefore);  // smooth scrolling by a copy of the lines
    std::vector<int> litRows() const;  // the lines playback lights: the line played, each shown track's own row
    // Scroll bars from the cursor and the tracks shown; ensureVisible scrolls so that the cursor's line shows; advance
    // moves the cursor down by the Edit step (wrapping).
    void refreshScroll();
    void ensureVisible();
    void advance();
    void advanceCleared(bool here = false);  // after a value cleared: the next value on the line, else the next line
    // Menu of a track's header button: rename, track on, colour, effect and chord voice columns.
    void headMenu(int t);
    // A change of the cursor's track (one undo step first); fn returns whether it changed something.
    bool editCursor(const std::function<bool(ymseq::LaneEditor&, ymseq::Lane&)>& fn);
    // A change of several tracks of the current pattern (one undo step first).
    void editTracks(const std::function<void(ymseq::Pattern&)>& fn);

    MainWindow& m_;
    // The keyboard or pads under the window, shown by Keys (preference trackerKeys): the window taller.
    KeysPanel keys_{m_};
    gemui::Button keysBtn_{"Keys"};
    bool keysShown() const;
    // The toolbar, shown by Toolbar (preference trackerToolbar): the actions of the note columns' menu.
    ToolBar toolbar_;
    gemui::Button toolbarBtn_;
    gemui::Button orderBtn_;  // Order: the column at the left shown, the preference "trackerOrder"
    // Font: Normal (8x16) or Small (8x8), as the Session's and Settings > Tracker font (Indus, 04/12/2026 04:53),
    // the preference "trackerFont".
    gemui::Button fontBtn_{"Normal"};
    gemui::Label labFont_{"Font"};
    void fontMenu();
    // Audition (Indus, 06/12/2026 19:32-19:34): what the cursor plays when it moves onto a line, stopped: Off,
    // Track (the note of its track) or Row (every track's) ("trackerAudition"), at the right of the toolbar.
    gemui::Label labAud_{"Audition"};
    gemui::Button audBtn_{"Off"};
    void auditionMenu();
    // Off, Track and Row, the one in force marked (`at` its index): the Audition button's menu and the track head's
    // submenu (review of 24/12/2026, S1).
    std::vector<gemui::MenuItem> auditionItems(int* at = nullptr);
    void auditionMove(int fromTrack, int fromRow);  // after a move of the cursor (moveTo)
    void auditionStep(int t, int s);                // the note of track t at line s, if one starts there
    void buildToolbar();
    // The Set bookmark and Go to bookmark submenus (the menu of the note columns, the toolbar).
    gemui::MenuItem setMarkItem();
    gemui::MenuItem goMarkItem();
    // Edit mode, named Step as the Step input of the Piano Roll that it is (Indus, 11/11/2026 16:50); Euclid, Len
    // and Song: those of the Piano Roll (Indus, 11/11/2026 16:29).
    gemui::Button edit_{"Edit"}, euclid_{"Euclid"}, follow_{"Follow"}, plen_{"Len ="}, song_{"Song"}, fx_;
    // Everything unfolded (Indus, 12/11/2026 09:37): on every track the rows and chord voices that hold a value
    // shown, whatever the track's own columns (preference trackerExpand).
    gemui::Button unfold_{"Expand"};
    gemui::Label labOct_{"Octave"}, labStep_{"Step"}, labFx_{"Effects"};
    // The Piano Roll's controls on its model (Indus, 11/11/2026 16:33-16:35): the transport with the metronome,
    // the track and its instrument, the number of steps, scale, signature, resolution, note, chord and voicing; Clear,
    // Euclid, the rotation and the transposition of the track (Indus, 11/11/2026 16:48-16:50). Each button shows
    // the state of the Piano Roll's own and acts through it, its menu opening under this one.
    // Copy, Cut and Paste of the Tracker's block (^C ^X ^V), as the Piano Roll's clipboard buttons (Indus,
    // 11/11/2026 16:54); the mouse tools of the piano roll have no use here.
    std::array<gemui::Button, 3> clips_;
    // Select, the Piano Roll's tool (Indus, 12/11/2026 11:14-11:19): lit, a drag over the lines draws a
    // block; off, a click only moves the cursor. A double click selects the cursor's track. Preference trackerSelect.
    gemui::Button select_;
    bool selectTool() const;
    gemui::Button launch_{"Launch"};  // MIDI keys pick the patterns (Indus, 11/11/2026 17:00)
    gemui::Button toPiano_{"Piano Roll"};  // opens the Piano Roll, pressed while it is open
    gemui::Button capture_{"Capture host"};  // Capture host, in a plugin, on the Steps row
    // The names of the switches shown as check boxes (Indus, 22/11/2026 15:20 and 15:26).
    SwitchLabel labKeys_{"Keys"}, labSnap_{"Snap"}, labUnfold_{"Expand"}, labLaunch_{"Launch"}, labToolbar_{"Toolbar"},
        labOrder_{"Order"}, labEdit_{"Edit"};  // Edit a check box
    gemui::Button clear_{"Clear"}, rotL_{"<"}, rotR_{">"}, trDn_{"-1"}, trUp_{"+1"}, trOctDn_{"Oct-"},
        trOctUp_{"Oct+"};
    gemui::Button play_, pause_, rec_, loop_, start_, prev_, next_, metro_, trackSel_, insOpen_{"Instrument"}, insNum_,
        scaleRoot_, scaleSel_, scaleSnap_{"Snap"}, sig_, reso_, fig_, chord_, poly_;
    // M and S of the cursor's track on the transport row, the Piano Roll's, so that the two rows stay one.
    MixButton rowMute_{"M"}, rowSolo_{"S"};
    gemui::Label labSteps_{"Steps"}, labTrack_{"Track"}, labScale_{"Scale"}, labSig_{"Signature"},
        labReso_{"Resolution"}, labNote_{"Note"}, labChord_{"Chord"}, labPoly_{"Voicing"}, labBank_{"Bank"},
        labPattern_{"Pattern"};
    gemui::Slider steps_;
    gemui::ValueField stepsv_;
    // Tempo, gate and swing of the Piano Roll, on their row (Indus, 11/11/2026 16:52).
    gemui::Label labBpm_{"BPM"}, labGate_{"Gate"}, labSwing_{"Swing"}, gatePct_{"%"}, swingPct_{"%"};
    gemui::Slider bpm_, gate_, swing_;
    gemui::ValueField bpmv_, gatev_, swingv_;
    gemui::Button gateAll_{"All"};
    gemui::Button tap_{"Tap"};  // the Piano Roll's Tap tempo
    Rule sep_;     // the rule above the transport
    Rule tbarSep_;  // before the Song arrows, as in the Piano Roll
    Rule sepTop_;  // the rule above the grid (Indus, 11/11/2026 17:10)
    Rule joint_;   // the BPM column's rule carried up to it (Indus, 11/11/2026 17:31)
    struct Mirror {
        gemui::Button* mine;
        gemui::Button* seq;
    };
    std::vector<Mirror> mirrors_;
    std::array<gemui::Button, 4> banks_;
    // The groups of four banks before and after, as in the Piano Roll.
    gemui::Button bankPrev_{"<"}, bankNext_{">"};
    std::array<gemui::Button, 8> pats_;
    gemui::ValueField oct_, step_;
    // - and + beside each (Indus, 15/11/2026 15:49).
    gemui::Button octDown_{"-"}, octUp_{"+"}, stepDown_{"-"}, stepUp_{"+"};
    std::optional<std::pair<int, int>> gatTyped_;  // track and line of a GAT's first digit
    int gatPattern_ = -1;  // the pattern gatTyped_ belongs to
    int statusRight_ = 1 << 20;  // where the status line's text stops: Octave and Step after it
    // The track buttons above the columns, one per track shown; headTrack_ gives the track of each.
    std::array<gemui::Button, kMaxShown> heads_;
    // < at the left of the track buttons, > at their right (Indus, 15/11/2026 23:26-23:32): click one track,
    // right click eight, double click the list of the tracks to pick the first one shown.
    gemui::Button headPrev_{"<"}, headNext_{">"};
    // < and >: the first track shown moved by d; firstTrackMenu: the list of the tracks to pick it.
    void scrollTracks(int d);
    // What each entry of the block clipboard is: 1 a Digidrum track merged into the column before it, 0 a column
    // (N-A2). Empty, or of another size than the clipboard, when its shape is not known (a clipboard read
    // back from a saved state): nothing is then written into a merged Digidrum track.
    std::vector<uint8_t> clipDigi_;
    // The tracks a paste of `entries` entries writes, from the cursor's column, paired by kind (N-A2).
    std::vector<int> pasteTracks(size_t entries) const;
    void firstTrackMenu();
    TrackVu vu_;
    std::array<int, plugin::kTracks> shownLevel_{};  // the faders the level sliders show, to repaint them
    std::array<int, kMaxShown> headTrack_{};
    // Mute and Solo of each track shown: those of the mixer.
    std::array<gemui::Button, kMaxShown> mutes_, solos_;
    TrackerGrid grid_{*this};
    TrackerOrder order_{*this};
    int songPos_ = 0;  // the Song entry played (EngineStatus), or last jumped to
    int engSongPos_ = -1;  // the engine's Song entry at the last status: a change of it moves songPos_
    int songRep_ = 0;  // its repeat played (0 when stopped)
    friend class TrackerOrder;
    // The last search of the find box, for Alt+N; the last percentage of the volume box.
    ymseq::TrackerFindKind findKind_ = ymseq::TrackerFindKind::Note;
    FindWhere findWhere_ = FindWhere::Pattern;
    std::string findText_, findWith_;
    // What the toolbar's buttons depend on between two edits (O3): a block, nothing copied, nothing to find,
    // the bookmarks and the lines.
    using ToolKey = std::tuple<bool, bool, bool, std::array<int, 4>, int>;
    std::optional<ToolKey> toolKey_;
    int volPct_ = 50;
    // Shown by the last layout.
    bool orderOn_ = false;
    gemui::ScrollBar vbar_, hbar_;
    int barY_ = 0, headY_ = 0, gridBottom_ = 0;
    int firstRow_ = 0;  // first step shown
    int playStep_ = -1;
    std::array<int8_t, ymseq::kTracks> silent_{};  // refreshSilent (O1)
    double playFrac_ = 0;  // how far into the step played, 0 to 1: the smooth scrolling of Centered
    int64_t playAbs_ = -1;  // steps since playback started (a track with its own length loops on it), -1 stopped
    std::array<int16_t, ymseq::kTracks> trackStep_{};  // each track's step in its loop, from the engine
    int polyRow(int t) const noexcept;  // row played by a track with its own length or division, else -1
    // The clips of the last status: the grid of the session and the columns repainted when they change.
    std::array<int16_t, ymseq::kTracks> miniClip_{}, miniNext_{};
    bool miniSession_ = false;  // that status in the Session view: columnClip reads its clips (T-1.4)
    void refreshInsNum();  // the Instrument number of instrumentTrack
    bool smallFont_ = false;  // as last laid out
    // Merge Digi as last refreshed (B-11): when the option changes, whoever changed it (the track head's
    // menu, Settings, its Cancel, a change of voice mode), the cursor leaves the column that goes.
    bool mergeWas_ = false;
    // The Digidrum and DMA columns hidden with no sample of their kind loaded, unless Settings > Tracker Sample columns
    // forces them (Indus, 04/12/2026 05:35). Read by refresh(): looking at the 255 slots of each kind on every
    // call of merge() would cost the grid its look-up.
    bool hideDigi_ = false, hideDma_ = false;
    bool noDigi_ = true;  // no Digidrum sample loaded: the heads name the voice alone, read by refresh()
    // The Merge Digi table (O-B1): who merges into whom, for every track at once. The grid asked it per cell
    // and per frame, and each answer walked trackRole and chipTrack again from the parameters. `key` holds every
    // input of the table, so comparing it is enough to know the table is still right: it cannot go stale, and it is
    // rebuilt only when the mode, the machines, the option or a Digidrum channel changes.
    struct MergeKey {
        bool on = false;                                    // the option, in a 3-channel mode
        int mode = -1, ste = -1, voices = -1;               // voice mode, the STE machines, the tracks that exist
        std::array<uint8_t, ymengine::kMaxChips> channel{};  // each chip's Digidrum channel (the setting)
        bool hideDigi = false, hideDma = false;             // no sample of that kind loaded
        bool operator==(const MergeKey&) const = default;
    };
    struct MergeMap {
        MergeKey key;                               // never equal to a built one while the table is empty (mode -1)
        std::array<int8_t, ymseq::kTracks> host{};  // the YM track showing this Digidrum track, -1 (mergeHost)
        std::array<int8_t, ymseq::kTracks> own{};   // the Digidrum track merged into this column, -1 (digiOf)
        std::array<int8_t, ymseq::kTracks> digi{};  // the chip's Digidrum track, -1 (digiTrackOf)
        std::array<int8_t, ymseq::kTracks> slot{};  // trackRole(t).slot, -1 outside the mode
        std::array<int8_t, ymseq::kTracks> chip{};  // trackRole(t).chip, -1 outside the mode
        std::array<int8_t, ymseq::kTracks> head{};  // least width of a merged column in characters, 0 none (O-B2)
        std::vector<int> cols;                      // the tracks that have a column, in order (trackColumns)
    };
    const MergeMap& merge() const;
    mutable MergeMap merge_;
    // The ST channel a hit of the Digidrum track d plays on at step s, as the engine picks it (digiChannelOf): the
    // channel of its own that the sample holds, otherwise the track's (the setting; an Hxx of the pattern
    // changes that one for the engine alone, the columns do not follow it) —.
    int digiHitChannel(int d, const ymseq::Lane& l, int s, const ymseq::Pattern* side = nullptr) const;
    int digiSlotChannel(int d, const ymseq::Lane& l, int s) const;  // the sample's own channel, -1 the track's
    // The ST channels the hits of the Digidrum track d play on in the current pattern (bits 0-2), for headName; kept
    // by Digidrum track while refreshHeads runs (O5).
    int digiHitSlots(int d) const;
    mutable std::array<int8_t, ymseq::kTracks> headSlots_{};
    // digiUsed of each track (-1: not read yet), for the extras' version usedVersion_ (review of 24/12/2026, O1).
    mutable std::array<int8_t, ymseq::kTracks> used_{};
    mutable uint64_t usedVersion_ = ~uint64_t(0);
    mutable bool headSlotsOn_ = false;
    // digiChLines while the grid paints a frame (O1): one table a chip and a pattern.
    struct DigiChLines {
        const ymseq::Pattern* p = nullptr;
        int chip = -1;
        std::array<int8_t, ymseq::kSteps> ch{};
    };
    mutable std::vector<DigiChLines> digiChCache_;
    mutable bool digiChCacheOn_ = false;
    mutable DigiChLines digiChOne_;  // outside a frame: the last one, built again each call
    bool fixedCursor_ = false;  // the Fixed cursor setting, as last laid out
    bool playing_ = false;
    bool paused_ = false;  // the bar refreshed when it changes
    // Block selection: anchor (track, step); the other corner is the cursor. Kept while Shift or the mouse extends it.
    std::array<LaneUse, ymseq::kTracks> songUse_{};  // laneUse of every pattern, by readSongUse()
    std::optional<std::pair<int, int>> anchor_;
    // MIDI keys held in Edit mode: the first one written at the cursor, the others as its chord, on the same
    // line: in the voice columns of a polyphonic track, otherwise on the tracks after it.
    std::vector<int> held_;
    int chordTrack_ = -1, chordRow_ = -1;
    int selectAll_ = 0;  // 1: every line of every track; 2: every line of the cursor's track (^A, Select)
    // Alt+B and Alt+E: the start marked, and the block's other corner fixed while the cursor moves.
    std::optional<std::pair<int, int>> markBegin_, blockEnd_;
};

}  // namespace stym::pluginui
