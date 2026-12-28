// STYM2149 — pluginui: Song window (transport, Add, banks, blocks, menus, drag and drop, keyboard)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype functions quoted in comments (openSongWin, closeSongWin, refreshSong, songKey,
// buildSongPat, songAdd, songStep, gestures of #songList).
//
// The transport, banks and patterns are those of the Piano Roll (SeqWindow), shown again here. Each change of the
// Song first pushes the whole Song as one undo step (pushUndo, UndoEntry::Kind::Song), most of them through edit().
#include "pluginui/SongWindow.h"

#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <memory>

#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "pluginui/IconData.h"
#include "plugincore/Mapping.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Box;
using gemui::Button;
using gemui::Key;
using gemui::MenuItem;
using gemui::Rect;

namespace {

int mod(int a, int n) noexcept { return n > 0 ? ((a % n) + n) % n : 0; }

// Look of the small transport buttons of the window (.tbar .btn).
void smallButton(Button& b, const gemui::Bitmap& icon, const char* tip) {
    b.setIcon(&icon);
    b.setPadding(2, 6);  // .tbar .btn
    b.setMinWidth(26);
    b.setTip(tip);
}

// Label of a block (songLabel): own tempo after a quaver sign.
std::string chipLabel(const ymseq::SongEntry& e) {
    return ymseq::songLabel(e) + (e.bpm ? " ♪" + std::to_string(e.bpm) : "");
}

// Browser parseInt: leading spaces, sign, digits; nothing readable: nullopt.
std::optional<int> parseInt(const std::string& v) {
    size_t i = 0;
    while (i < v.size() && std::isspace(static_cast<unsigned char>(v[i]))) ++i;
    bool neg = false;
    if (i < v.size() && (v[i] == '+' || v[i] == '-')) neg = v[i++] == '-';
    long n = 0;
    size_t digits = 0;
    for (; i < v.size() && std::isdigit(static_cast<unsigned char>(v[i])); ++i, ++digits)
        n = std::min(n * 10 + (v[i] - '0'), 1000000L);
    if (!digits) return std::nullopt;
    return int(neg ? -n : n);
}

bool blank(const std::string& v) {
    return std::all_of(v.begin(), v.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
}

}  // namespace

// ------------------------------------------------------------------------------------------- blocks

double SongChip::opacity() const noexcept {
    // .dragsrc: the grabbed block, once the drag has started.
    return w_.dragMoved_ && w_.dragFrom_ == index_ ? 0.45 : Button::opacity();
}

void SongChip::mouseDown(const gemui::MouseEvent& e) {
    Button::mouseDown(e);
    if (e.button == gemui::MouseButton::Left) w_.dragStart(index_, e.pos);
}

void SongChip::mouseDrag(const gemui::MouseEvent& e) {
    w_.dragMove(e.pos);
}

void SongChip::mouseUp(const gemui::MouseEvent& e) {
    // pointerup of the page first, then the click of the block (no selection after a drag). The drop rebuilds the list:
    // the blocks are never destroyed, only hidden, so this block stays valid.
    const bool moved = w_.dragEnd(e.mods.shift);
    if (moved) {
        gemui::MouseEvent away = e;
        away.pos = {bounds().x - 1, bounds().y - 1};  // released "elsewhere": no click
        Button::mouseUp(away);
        return;
    }
    ShiftButton::mouseUp(e);
}

void SongChip::mouseCancel() {
    w_.dragCancel();
    ShiftButton::mouseCancel();
}

void SongPatButton::mouseDown(const gemui::MouseEvent& e) {
    Button::mouseDown(e);
    if (w_ && e.button == gemui::MouseButton::Left) w_->patDragStart(slot_, e.pos);
}

void SongPatButton::mouseDrag(const gemui::MouseEvent& e) {
    if (w_) w_->patDragMove(e.pos);
}

void SongPatButton::mouseUp(const gemui::MouseEvent& e) {
    // Dropped on the entries: no click (the pattern stays where it was).
    if (w_ && w_->patDragEnd()) {
        gemui::MouseEvent away = e;
        away.pos = {bounds().x - 1, bounds().y - 1};
        Button::mouseUp(away);
        return;
    }
    Button::mouseUp(e);
}

// The press ended without a release: no drop.
void SongPatButton::mouseCancel() {
    if (w_) {
        w_->patDrag_ = w_->patDrop_ = -1;
        w_->patMoved_ = false;
        w_->hoverOther({-1 << 20, -1 << 20});  // the other window's bar goes
        w_->repaint();
    }
    Button::mouseCancel();
}

// ------------------------------------------------------------------------------------------- construction

// Placed at the prototype's place; the width follows the content at each layout. The number of columns is read from the
// preference songColumns at the first layout.
SongWindow::SongWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), 670, 169});
}

const ymseq::Song& SongWindow::song() const noexcept { return m_.extras_.seq.song; }
EditorSession& SongWindow::ses() const noexcept { return m_.host_.session(); }

void SongWindow::build() {
    // Prototype ids of the sliders and buttons that MIDI learn can learn.
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
            {&add_, "songAdd"}, {&play_, "trPlay"}, {&pause_, "trPause"}, {&rec_, "trRec"}, {&loop_, "trLoop"}})
        w->setId(id);
    setTitle("SONG");
    for (Button* b : {&play_, &pause_, &rec_, &loop_, &start_, &prev_, &next_}) add(*b);
    add(tbarSep_);
    smallButton(play_, icons::kSmallPlay, "Play");
    smallButton(pause_, icons::kSmallPause, "Pause: the notes cut, the position kept; Pause or Play goes on");
    smallButton(rec_, icons::kSmallRec, "Record while playing");
    rec_.setIconColor(gemui::colors::kRecord);  // red in the Color look
    smallButton(loop_, icons::kSmallLoop, "Loop");
    smallButton(start_, icons::kSmallStart, "Play from start");
    smallButton(prev_, icons::kSmallPrev, "Previous song entry");
    smallButton(next_, icons::kSmallNext, "Next song entry");
    add(fromSel_);  // Loop from
    fromSel_.setPopup(true);
    fromSel_.setTip(SeqWindow::kLoopFromTip);
    fromSel_.onClick = [this] { m_.seq_.loopFromMenu(fromSel_); };
    add(add_);
    add_.setTip("Append the current pattern to the song (again = one more repeat, Shift = new entry)");
    add(hint_);
    hint_.setText("Add appends the current pattern (again = +1 repeat, Shift+Add = new entry).\n"
                  "Click selects (Shift = multi). Right click for actions.");
    hint_.setLineHeight(16.8);  // #songHint: line-height 1.4
    add(labBank_);
    add(labPattern_);
    for (int i = 0; i < ymseq::kBankGroup; ++i) {  // 20 px (30 earlier): room for the arrows on the row
        Button& b = banks_[size_t(i)];
        b.setPx(15);
        b.setPadding(6, 5);
        b.setMinWidth(20);
        add(b);
    }
    for (Button* b : {&bankPrev_, &bankNext_}) {  // 32 banks, 4 at a time, narrow as in the Sequencer
        b->setPx(15);
        b->setPadding(6, 2);
        b->setMinWidth(12);
        add(*b);
    }
    bankPrev_.setTip("4 banks before");
    bankNext_.setTip("4 banks after");
    for (int i = 0; i < 8; ++i) {
        SongPatButton& b = pats_[size_t(i)];
        b.bind(*this, i);
        b.setText(std::to_string(i + 1));
        b.setPx(15);
        b.setPadding(6, 11);
        b.setMinWidth(30);
        b.setTip("Pattern " + std::to_string(i + 1) +
                 " of the current bank\nRight click: copy, cut, paste, append it to the song, name or color it.\n"
                 "Drag it onto the entries to insert it there.");
        add(b);
    }
    add(labSong_);
    add(songSel_);
    songSel_.setPopup(true);  // a pop-up button, GEM shadow
    songSel_.setPx(15);
    songSel_.setPadding(6, 11);
    songSel_.setTip("The song played and edited: other songs of the project share its patterns (the subsongs of "
                    "its SNDH)\nClick: choose, add, rename or delete a song.");
    add(sep_);
    add(timeLab_);
    add(rowsLab_);
    // The rows of blocks beyond kRows (Indus, 07/12/2026 09:25): a GEM scroll bar beside them, the first row
    // at the top; an arrow, one row; the track, a page of kRows rows; closed, as it is not against the window's frame.
    rowsBar_.setId("songRows");
    rowsBar_.setPage(kRows, kRows);
    rowsBar_.setClosed(true);
    rowsBar_.setVisible(false);
    rowsBar_.setTip("Scroll the rows of entries: an arrow by 1 row, a click beside the thumb by 6 rows, the wheel by 1 "
                    "row");
    rowsBar_.onChange = [this](double v) {
        const int rows = (song().size() + cols_ - 1) / std::max(1, cols_);
        const int top = std::clamp(std::max(0, rows - kRows) - int(std::lround(v)), 0, std::max(0, rows - kRows));
        if (top == top_) return;
        top_ = top;
        seenCur_ = cur_;
        layout();
    };
    add(rowsBar_);
    add(keysHint_);
    add(toolbar_);
    add(labToolbar_);
    add(toolbarBtn_);
    toolbarBtn_.setCheckLook(true);
    labToolbar_.bind(toolbarBtn_);
    toolbarBtn_.setTip("Toolbar: a row of buttons for the actions of the blocks' menu");
    toolbarBtn_.onClick = [this] {  // shows or hides the toolbar
        m_.host_.setPreference("songToolbar", toolbarShown() ? "0" : "1");
        refresh();
    };
    toolbar_.setGroups(entryToolGroups(true));
    toolbar_.popup = [this](gemui::Widget& anchor, std::vector<MenuItem> items) { m_.popup(anchor, std::move(items), -1); };
    toolbar_.beforeRefresh = [this] { beginTools(); };
    toolbar_.afterRefresh = [this] { endTools(); };
    keysHint_.setText("Keys: Left/Right move, Ins/A add, Del remove, D duplicate, +/- repeats, X/C/V "
                      "cut/copy/paste, Home/End jump");
}

// Connects the transport (that of the Piano Roll, through m_.seq_), Add (Shift: a separate block), the Song menu, banks
// and patterns (right click: copy, cut, paste, add to the Song, name and colour).
void SongWindow::wire() {
    onClose = [this] {
        // closeSongWin: closing the window leaves Song mode.
        dragFrom_ = -1;
        if (m_.extras_.global.songMode)
            m_.seq_.edit([](plugin::NonParamState& s) { s.global.songMode = false; });
        m_.syncWindowButtons();
    };
    play_.onClick = [this] { m_.seq_.playKey(true, 0, false); };  // the Song
    pause_.onClick = [this] { m_.seq_.togglePause(); };
    rec_.onClick = [this] { m_.seq_.toggleRecord(); };
    loop_.onClick = [this] { m_.seq_.toggleLoop(); };
    start_.onClick = [this] { m_.seq_.transportStart(); };
    prev_.onClick = [this] { m_.songStep(-1); };
    next_.onClick = [this] { m_.songStep(1); };
    add_.onClick = [this] {
        // songAdd: same pattern as the last block → one more repeat; Shift: a separate block.
        const int pat = m_.extras_.seq.current;
        const bool separate = add_.shift();
        edit([pat, separate](ymseq::Song& s) { s.add(pat, separate); });
    };
    songSel_.onClick = [this] { songMenu(); };
    for (int i = 0; i < ymseq::kBankGroup; ++i) banks_[size_t(i)].onClick = [this, i] { m_.seq_.pickBank(i); };
    bankPrev_.onClick = [this] { m_.seq_.moveBankGroup(-1); };
    bankNext_.onClick = [this] { m_.seq_.moveBankGroup(1); };
    for (int i = 0; i < 8; ++i) {
        pats_[size_t(i)].onClick = [this, i] { m_.seq_.pickPattern(i); };
        pats_[size_t(i)].onContext = [this, i](gemui::Point) {
            const int idx = m_.extras_.seq.viewBank * ymseq::kBankSize + i;
            std::vector<MenuItem> items(5);
            items[0].label = "Copy";
            items[0].pick = [this, idx] { m_.seq_.patCopy(idx); };
            items[1].label = "Cut";
            items[1].pick = [this, idx] { m_.seq_.patCut(idx); };
            items[2].label = "Paste";
            items[2].pick = [this, idx] { m_.seq_.patPaste(idx); };
            items[3] = MenuItem::separatorItem();
            items[4].label = "Add to song";
            items[4].pick = [this, idx] { edit([idx](ymseq::Song& s) { s.append(idx); }); };
            items.push_back(MenuItem::separatorItem());
            m_.seq_.patternLookItems(idx, items);  // the pattern's Name and Colour
            gemui::MenuList::open(m_.desk_, std::move(items), -1, pats_[size_t(i)].box(), false);
        };
    }
}

// ------------------------------------------------------------------------------------------- state

// pushSongUndo: the Song as it is now. The history drops it when it equals the last step, and Undo skips a step equal
// to the current Song: a push followed by no change only empties Redo.
void SongWindow::pushUndo() {
    if (skipUndo_) {  // taken already
        skipUndo_ = false;
        return;
    }
    UndoEntry e;
    e.kind = UndoEntry::Kind::Song;
    e.songs = m_.extras_.seq.allSongs();  // every Song, so that a Song added or removed comes back too
    e.current = m_.extras_.seq.songIndex;
    ses().undo.push(std::move(e));
}

void SongWindow::edit(const std::function<void(ymseq::Song&)>& fn) {
    pushUndo();
    m_.seq_.edit([&fn](plugin::NonParamState& s) {
        const ymseq::SongEdit ed(s.seq);  // the curves and the jumps follow the entries
        fn(s.seq.song);
        ed.finish(s.seq);
    });
}

void SongWindow::editRepeat(const ymseq::SongSel& s, int rep,
                            const std::function<void(ymseq::Song&, const ymseq::SongSel&)>& fn) {
    const bool one = rep >= 0 && s.size() == 1 && s.front() >= 0 && s.front() < song().size() &&
                     song().entries[size_t(s.front())].rep > 1;
    int at = one ? s.front() : -1;
    edit([&](ymseq::Song& song) {
        if (one) at = song.isolateRepeat(s.front(), rep);
        fn(song, one ? ymseq::SongSel{at} : s);
    });
    if (one) setSelection({at}, at);
}

void SongWindow::applyUndo(const UndoEntry& e) {
    // applyUndoEntry (song): the Songs come back, the selection is emptied.
    std::vector<ymseq::Song> all = e.songs;
    const int at = e.current;
    sel_.clear();
    m_.seq_.edit([&all, at](plugin::NonParamState& st) { st.seq.setSongs(std::move(all), at); });
}

void SongWindow::show() {
    // openSongWin: Song mode switches on, the window comes to the front.
    if (!m_.extras_.global.songMode) m_.seq_.edit([](plugin::NonParamState& s) { s.global.songMode = true; });
    if (!colsRead_) {  // the zoom kept in the preferences
        colsRead_ = true;
        const std::string c = m_.host_.preference("songColumns", std::to_string(kColumns));
        int v = kColumns;
        for (const int z : kZoomColumns)
            if (c == std::to_string(z)) v = z;
        cols_ = v;
    }
    open();
    refresh();
    m_.syncWindowButtons();
}

void SongWindow::setColumns(int c) {
    int best = kZoomColumns[0];
    for (const int z : kZoomColumns)
        if (std::abs(z - c) < std::abs(best - c)) best = z;
    colsRead_ = true;
    if (best == cols_) return;
    // The first entry shown stays in view.
    const int first = top_ * cols_;
    cols_ = best;
    top_ = first / cols_;
    m_.host_.setPreference("songColumns", std::to_string(cols_));
    seenCur_ = cur_;  // the zoom does not bring the cursor into view
    layout();
}

bool SongWindow::mouseWheel(const gemui::WheelEvent& e) {
    // Wheel: the rows of entries, up for the earlier ones; Ctrl+wheel: the zoom, up for fewer, wider columns.
    const double d = e.dy != 0 ? e.dy : e.dx;
    if (d == 0) return true;
    if (e.mods.ctrl) {
        size_t k = 0;
        while (k + 1 < kZoomColumns.size() && kZoomColumns[k] < cols_) ++k;
        const size_t next = d > 0 ? (k > 0 ? k - 1 : 0) : std::min(k + 1, kZoomColumns.size() - 1);
        setColumns(kZoomColumns[next]);
        return true;
    }
    const int rows = (song().size() + cols_ - 1) / std::max(1, cols_);
    const int top = std::clamp(top_ + (d > 0 ? -1 : 1), 0, std::max(0, rows - kRows));
    if (top != top_) {
        top_ = top;
        seenCur_ = cur_;
        layout();
    }
    return true;
}

void SongWindow::syncMode() {
    // The state read back (host project) decides: Song mode on = window open.
    const bool on = m_.extras_.global.songMode;
    // In the Player view the window stays hidden, Song mode on: it opens again with the Studio view (Indus,
    // 13/11/2026 12:03).
    if (on && !isOpen() && !m_.player()) {
        open();
        refresh();
    } else if (!on && isOpen()) {
        close();
    }
}

void SongWindow::refresh() {
    // refreshSong: keyboard cursor always inside the Song, selection bounded.
    const int n = song().size();
    cur_ = n ? std::clamp(cur_, 0, n - 1) : 0;
    sel_ = song().normalize(sel_);
    if (dragFrom_ >= n) dragFrom_ = -1;
    if (!isOpen()) return;
    rebuildChips();
    refreshTransport();
    refreshPatterns();
    refreshTimes();
    toolbarBtn_.setOn(toolbarShown());
    if (toolbarShown()) toolbar_.refresh();
    layout();
    refreshTitle();
}

// The title and the composer of Projects > Project info after SONG, those given (Indus, 07/12/2026 03:53):
// "SONG - Title - Composer"; cut with "..." to the room between the close and full boxes.
void SongWindow::refreshTitle() {
    const plugin::TuneTags& g = m_.extras_.tags;
    std::string t = "SONG";
    for (const std::string* v : {&g.title, &g.composer})
        if (!blank(*v)) t += " - " + *v;
    const double room = double(bounds().w) - 2 * kInset - 2 * gemui::TitleBar::kBox - 24;
    if (t.size() > 4 && gemui::Font::width(t, 16) > room) {
        while (t.size() > 4 && gemui::Font::width(t + "...", 16) > room) t.pop_back();
        while (!t.empty() && t.back() == ' ') t.pop_back();
        t += "...";
    }
    setTitle(t);
}

bool SongWindow::toolbarShown() const { return m_.host_.prefOn("songToolbar", false); }

void SongWindow::beginTools() {
    const ymseq::SongSel S = song().normalize(sel_);
    if (S.empty()) {
        toolItems_.reset();
        return;
    }
    const int at = std::find(S.begin(), S.end(), cur_) != S.end() ? cur_ : S.front();
    toolItems_ = entryItems(at);
}

MenuItem SongWindow::entryTool(std::string_view prefix, std::string_view also, bool sub) {
    MenuItem out;
    std::vector<MenuItem> local;
    const std::vector<MenuItem>* items = toolItems_ ? &*toolItems_ : nullptr;
    if (!items && !song().normalize(sel_).empty()) {
        beginTools();
        local = std::move(*toolItems_);
        toolItems_.reset();
        items = &local;
    }
    if (!items) {
        out.disabled = true;
        out.why = song().empty() ? "The Song is empty" : "Select a block first";
        return out;
    }
    const auto match = [&](const std::string& l) {
        return l.rfind(prefix, 0) == 0 || (!also.empty() && l.rfind(also, 0) == 0);
    };
    for (const MenuItem& m : *items) {
        if (!match(m.label)) continue;
        if (!sub) return m;
        out.sub.push_back(m);
    }
    return out;
}

// The toolbar (Indus, 26/11/2026 04:20-05:37): the blocks' menu on the selection, as a right click on it.
// songWin: the Song window's (the special entries too); otherwise the Sequencer's, which adds its own first.
std::vector<std::vector<ToolBar::Tool>> SongWindow::entryToolGroups(bool songWin) {
    using Tool = ToolBar::Tool;
    namespace ic = icons;
    const auto tool = [this](const gemui::Bitmap* icon, const char* tip, std::string prefix, std::string also = {}) {
        return Tool{icon, "", tip, [this, prefix, also] { return entryTool(prefix, also); }};
    };
    const auto pop = [this](const char* text, const char* tip, std::string prefix) {
        return Tool{nullptr, text, tip, [this, prefix] { return entryTool(prefix, {}, true); }};
    };
    std::vector<std::vector<Tool>> g;
    g.push_back({pop("Repeat", "Repeats of the selected blocks: + and -", "Repeat x")});
    g.push_back({tool(&ic::kClipCopy.bitmap(), "Copy the selected blocks: C", "Copy"),
                 tool(&ic::kClipCut.bitmap(), "Cut the selected blocks: X", "Cut"),
                 tool(&ic::kClipPaste.bitmap(), "Paste after the cursor's block: V", "Paste"),
                 tool(&ic::kTbDuplicate.bitmap(), "Duplicate the selected blocks after them: D", "Duplicate"),
                 tool(&ic::kTbMoveLeft.bitmap(), "Move the selected blocks left", "Move left"),
                 tool(&ic::kTbMoveRight.bitmap(), "Move the selected blocks right", "Move right"),
                 tool(&ic::kTbRemove.bitmap(), "Remove the selected blocks: Del", "Remove")});
    std::vector<Tool> set{tool(&ic::kTbTempo.bitmap(), "Tempo of the selected blocks", "Tempo..."),
                          tool(&ic::kTbTranspose.bitmap(), "Transpose the selected blocks", "Transpose...")};
    if (songWin) set.push_back(tool(&ic::kTbAllUses.bitmap(), "Select every block of this pattern", "Select all uses"));
    set.push_back(tool(&ic::kTbReplace.bitmap(), "Replace the pattern of the selected blocks", "Replace pattern..."));
    if (!songWin) {
        set.push_back(tool(&ic::kTbMarker.bitmap(), "Marker: the name of the section that starts here", "Marker..."));
        set.push_back(tool(&ic::kTbLoop.bitmap(), "Loop the selection: the loop region on the selected blocks",
                           "Loop the selection"));
    }
    g.push_back(std::move(set));
    if (songWin) {
        g.push_back({tool(&ic::kTbMarker.bitmap(), "Marker: the name of the section that starts here", "Marker..."),
                     tool(&ic::kTbLoop.bitmap(), "Loop the selection: the loop region on the selected blocks",
                          "Loop the selection"),
                     tool(&ic::kTbNoloop.bitmap(), "Clear the loop region", "Clear the loop region")});
        g.push_back({tool(&ic::kTbRest.bitmap(), "Insert a rest after the cursor's block", "Insert rest"),
                     tool(&ic::kTbNoteoff.bitmap(), "Insert a note-off after the cursor's block", "Insert note-off"),
                     tool(&ic::kTbLoopEntry.bitmap(), "Insert a loop: a jump back to the blocks before it", "Insert loop"),
                     tool(&ic::kTbLoopPoint.bitmap(), "Loop point: where the Song goes back to at its end",
                          "Set loop point", "Clear loop point")});
    }
    g.push_back({pop("Export", "Export the selected blocks as WAV, MP3 or FLAC", "Export as")});
    return g;
}

// Durations and positions (Indus, 15/11/2026 23:25, "Tous"): the length of the Song, of the selection and
// where it starts; each block's start and length in its tooltip.
void SongWindow::refreshTimes() {
    const plugin::SongTimes t = plugin::songTimes(m_.extras_, plugin::toGlobal(m_.values_, m_.extras_.global));
    const auto& entries = song().entries;
    auto barText = [](const plugin::SongEntryTime& e) { return std::to_string(e.bar) + "." + std::to_string(e.beat); };
    for (size_t i = 0; i < chips_.size() && i < entries.size() && i < t.entries.size(); ++i) {
        const plugin::SongEntryTime& e = t.entries[i];
        // Tooltip: bar, start and length of the entry; "*" when some tracks vary in it.
        chips_[i]->setTip(entries[i].kind == ymseq::SongKind::Loop
                              ? std::string("Jump: plays the entries before it again")
                              : "Bar " + barText(e) + ", at " + plugin::clockText(e.start) + "; lasts " +
                                    plugin::clockText(e.seconds) +
                                    (entries[i].marker.empty() ? "" : "\nSection " + entries[i].marker) +
                                    (entries[i].tracks.empty()
                                         ? ""
                                         : "\n*: some tracks play another pattern or are silent here"));
    }
    std::string text = "Length " + plugin::clockText(t.total) + ", " + std::to_string(t.bars) + " bars";
    const ymseq::SongSel S = song().normalize(sel_);
    if (!S.empty() && size_t(S.back()) < t.entries.size()) {
        double sec = 0;
        for (int i : S) sec += t.entries[size_t(i)].seconds;
        const plugin::SongEntryTime& f = t.entries[size_t(S.front())];
        text += ". Selection " + plugin::clockText(sec) + ", from bar " + barText(f) + " (" +
                plugin::clockText(f.start) + ")";
    }
    timeLab_.setText(text);
}

// The block lit: the one played, and stopped in Song mode the one where Play goes on, so that the arrows show where
// they move to (Indus, 05/12/2026 05:12).
bool SongWindow::lit(int i) const {
    return i >= 0 && i == songPos_ && (playing_ || m_.extras_.global.songMode);
}

void SongWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    // The block being played is lit (window open or not, the state is kept for the next refresh).
    if (t.seq.songPos == songPos_ && t.seq.playing == playing_) return;
    songPos_ = t.seq.songPos;
    playing_ = t.seq.playing;
    if (!isOpen()) return;
    for (size_t i = 0; i < chips_.size(); ++i) chips_[i]->setOn(lit(int(i)));
    // The entry played kept in view, or the one where Play goes on.
    const int row = songPos_ / std::max(1, cols_);
    if (lit(songPos_) && (row < top_ || row >= top_ + kRows)) layout();
}

void SongWindow::rebuildChips() {
    // One button per block; the extra buttons are hidden (never destroyed: a block may be in the middle of a gesture).
    const auto& entries = song().entries;
    while (chips_.size() < entries.size()) {
        const int i = int(chips_.size());
        auto c = std::make_unique<SongChip>(*this, i);
        c->onClick = [this, i, chip = c.get()] { clickChip(i, chip->shift()); };
        c->onContext = [this, i](gemui::Point) { chipMenu(i); };
        add(*c);
        chips_.push_back(std::move(c));
    }
    for (size_t i = 0; i < chips_.size(); ++i) {
        SongChip& c = *chips_[i];
        const bool shown = i < entries.size();
        c.setVisible(shown);
        if (!shown) continue;
        // The pattern's name after its label, its colour or that of its tracks in the Color look.
        const ymseq::SongEntry& e = entries[i];
        const bool pat = e.kind == ymseq::SongKind::Pattern;
        const std::string& name =
            pat ? m_.extras_.seq.patterns[size_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1))].name : std::string();
        c.setRaw(!name.empty());
        c.setText(chipLabel(e) + (name.empty() ? "" : " " + name));
        gemui::Color tint{};
        const bool tinted = pat && m_.patternTint(e.pat, tint);  // read before the call
        c.setTint(tinted, tint);
        c.setOn(lit(int(i)));
    }
}

void SongWindow::refreshTransport() {
    // refreshTbars: like the bar of the Piano Roll; the Song arrows exist only with blocks.
    if (!isOpen()) return;
    const ymengine::GlobalParams& g = m_.extras_.global;
    const bool host = m_.seqClock() == ymengine::SeqClock::Host;
    const bool held = m_.seq_.paused(), playing = m_.seq_.playing() && !held;  // paused: Play goes on
    play_.setIcon(playing ? &icons::kSmallStop.bitmap() : &icons::kSmallPlay.bitmap());
    play_.setOn(playing);
    play_.setEnabled(!host);
    play_.setTip(host      ? "Host sync: the host transport starts and stops the sequencer"
                 : held    ? "Play: go on from the pause"
                 : playing ? "Stop"
                           : "Play");
    pause_.setOn(held);
    pause_.setEnabled(m_.seq_.canPause());
    rec_.setOn(ses().record);
    loop_.setOn(g.loop);
    fromSel_.setText(g.songFromStart ? "Start" : "Loop point");
    const bool nav = !song().empty();
    for (Button* b : {&start_, &prev_, &next_}) {
        b->setVisible(nav);
        b->setEnabled(nav && !host);
    }
    tbarSep_.setVisible(nav);
}

void SongWindow::refreshPatterns() {
    // refreshPatBtns: bank shown, bank of the current pattern (dotted), current and pending pattern.
    const ymseq::Project& p = m_.extras_.seq;
    // The Song button: the current Song's name, its number among several.
    const std::string name = shownName(p.songIndex);
    songSel_.setText(p.songCount() > 1 ? std::to_string(p.songIndex + 1) + "/" + std::to_string(p.songCount()) +
                                             " " + name
                                       : name);
    songSel_.setRaw(true);
    // Empty patterns and banks greyed, their clicks kept (Indus, 16/11/2026 00:40): no track holds a step and
    // the BPM row is empty.
    const auto emptyPattern = [&p](int idx) {
        const ymseq::Pattern& pt = p.patterns[size_t(idx)];
        for (const auto& l : pt.lanes)
            if (l && !l->empty()) return false;
        for (const uint8_t v : pt.bpm)
            if (v) return false;
        return true;
    };
    const auto emptyBank = [&](int b) {
        for (int k = 0; k < ymseq::kBankSize; ++k)
            if (!emptyPattern(b * ymseq::kBankSize + k)) return false;
        return true;
    };
    const int first = p.viewBank / ymseq::kBankGroup * ymseq::kBankGroup;
    for (int i = 0; i < ymseq::kBankGroup; ++i) {
        const int b = first + i;
        banks_[size_t(i)].setLookOff(emptyBank(b));
        const std::string n(1, ymseq::bankName(b));
        banks_[size_t(i)].setText(n);
        banks_[size_t(i)].setTip("Bank " + n + ": eight patterns (" + n + "1 to " + n + "8)");
        banks_[size_t(i)].setOn(b == p.viewBank);
        banks_[size_t(i)].setPending(p.current / ymseq::kBankSize == b && b != p.viewBank);
    }
    const int curGroup = p.current / ymseq::kBankSize / ymseq::kBankGroup, group = first / ymseq::kBankGroup;
    bankPrev_.setPending(curGroup < group);
    bankNext_.setPending(curGroup > group);
    bankPrev_.setEnabled(group > 0);
    bankNext_.setEnabled(first + ymseq::kBankGroup < ymseq::kBanks);
    for (int i = 0; i < 8; ++i) {
        const int idx = p.viewBank * ymseq::kBankSize + i;
        pats_[size_t(i)].setOn(idx == p.current);
        pats_[size_t(i)].setPending(idx == p.pending);
        pats_[size_t(i)].setLookOff(emptyPattern(idx));
        gemui::Color tint{};
        const bool tinted = m_.patternTint(idx, tint);  // read before the call
        pats_[size_t(i)].setTint(tinted, tint);  // the pattern's colour
    }
}

// ------------------------------------------------------------------------------------------- layout

// Lays the window out from its top-left corner: transport row, banks and patterns row, the list of blocks, the time and
// keys lines; the window then takes the width of its longest row.
void SongWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // .mixbody content (border 2, margin 4, margin 8)
    double y = oy + 40;        // title bar (6 + 26), margin of .mixbody (8)

    // Row 1 (flex, gap 10, centred): transport, empty span.sep, Add, note (margin-top 6, two lines).
    const bool nav = !song().empty();
    // 3 px gap, 2 px rule with margins of 4; Pause after Play.
    const double fromW = std::ceil(SeqWindow::loopFromWidth());  // Loop from after Loop
    const double tbarW = (nav ? 7 * 27 + 7 * 3 + 2 * 4 + 2 : 4 * 27 + 3 * 3) + fromW + 3;
    const double hintW = hint_.naturalWidth(), hintH = hint_.lineHeight() * 2;
    const double addW = add_.naturalWidth(), addH = add_.naturalHeight();
    const double h1 = std::max({19.0, addH, 6 + hintH});
    {
        double bx = x;
        const double by = y + (h1 - 19) / 2;
        for (Button* b : {&play_, &pause_, &rec_, &loop_}) {
            b->setBox({bx, by, 27, 19});
            bx += 27 + 3;
        }
        const double fromH = fromSel_.naturalHeight();
        fromSel_.setBox({bx, y + (h1 - fromH) / 2, fromW, fromH});
        bx += fromW + 3;
        if (nav) {
            tbarSep_.setBox({bx + 4, by, 2, 19});  // .tbar .sep: 2 px, 4 px margins
            bx += 4 + 2 + 4 + 3;
            for (Button* b : {&start_, &prev_, &next_}) {
                b->setBox({bx, by, 27, 19});
                bx += 27 + 3;
            }
        }
    }
    const double addX = x + tbarW + 10 + 10;  // gap, the empty span.sep, gap
    add_.setBox({addX, y + (h1 - addH) / 2, addW, addH});
    const double hintX = addX + addW + 10;
    hint_.setBox({hintX, y + (h1 - 6 - hintH) / 2 + 6, hintW, hintH});
    double contentW = hintX + hintW - x;
    y += h1;

    // Row 2 (margin-top 8, gap 6): banks and patterns.
    y += 8;
    const double h2 = banks_[0].naturalHeight();
    double bx = x;
    labBank_.setBox({bx, y + (h2 - 16) / 2, labBank_.naturalWidth(), 16});
    bx += labBank_.naturalWidth() + 6;
    std::vector<Button*> bankRow{&bankPrev_};
    for (Button& b : banks_) bankRow.push_back(&b);
    bankRow.push_back(&bankNext_);
    for (size_t k = 0; k < bankRow.size(); ++k) {
        Button* b = bankRow[k];
        b->setBox({bx, y, b->naturalWidth(), h2});
        bx += b->naturalWidth() + (k == 0 || k + 2 == bankRow.size() ? 2 : 6);
    }
    bx += 8;  // label margin-left 8
    labPattern_.setBox({bx, y + (h2 - 16) / 2, labPattern_.naturalWidth(), 16});
    bx += labPattern_.naturalWidth() + 6;
    for (size_t i = 0; i < pats_.size(); ++i) {
        pats_[i].setBox({bx, y, pats_[i].naturalWidth(), h2});
        bx += pats_[i].naturalWidth() + (i + 1 < pats_.size() ? 6 : 0);
    }
    // The Song button after the patterns, label margin-left 8.
    bx += 8 + 6;
    labSong_.setBox({bx, y + (h2 - 16) / 2, labSong_.naturalWidth(), 16});
    bx += labSong_.naturalWidth() + 6;
    songSel_.setBox({bx, y, songSel_.naturalWidth(), h2});
    bx += songSel_.naturalWidth() + 2;  // its GEM shadow
    contentW = std::max(contentW, bx - x);
    y += h2;
    // The toolbar under the patterns.
    toolbar_.setVisible(toolbarShown());
    if (toolbarShown()) {
        y += 8;
        y += toolbar_.place(x, y, std::max(contentW, double(kMinW) - 28));
    }

    // Rule (margin 8px -8px), placed when the width is known.
    y += 8;
    const double sepY = y;
    y += 2 + 8;

    // #songList: 12 columns (the zoom) at the width of their longest block, rows at the height of their tallest
    // block, 2 px gap; the blocks fill their cell. Block i is in column i % cols of row i / cols; kRows rows at once
    // from top_, the cursor's row and the played one brought into view when they change.
    const int n = song().size();
    const int cols = std::max(1, cols_);
    const int rows = (n + cols - 1) / cols;
    if (cur_ != seenCur_ && n > 0) {
        const int r = cur_ / cols;
        if (r < top_) top_ = r;
        if (r >= top_ + kRows) top_ = r - kRows + 1;
    }
    if (lit(songPos_) && songPos_ != seenPos_ && songPos_ < n) {
        const int r = songPos_ / cols;
        if (r < top_ || r >= top_ + kRows) top_ = std::max(0, r - kRows + 1 > top_ ? r - kRows + 1 : r);
    }
    seenCur_ = cur_;
    seenPos_ = songPos_;
    top_ = std::clamp(top_, 0, std::max(0, rows - kRows));
    std::vector<double> colW(size_t(cols), 0);
    std::vector<double> rowH(size_t(rows), 0);
    for (int i = 0; i < n; ++i) {
        const SongChip& c = *chips_[size_t(i)];
        colW[size_t(i % cols)] = std::max(colW[size_t(i % cols)], c.naturalWidth());
        rowH[size_t(i / cols)] = std::max(rowH[size_t(i / cols)], double(c.naturalHeight()));
    }
    double listW = 2 * (cols - 1);
    for (double w : colW) listW += w;
    // The scroll bar of the rows, 4 px right of the blocks.
    const bool bar = rows > kRows;
    contentW = std::max(contentW, listW + (bar ? 4 + gemui::ScrollPane::kBar : 0));
    const double listY = y;
    double ry = y;
    const int last = std::min(rows, top_ + kRows);
    for (int r = 0; r < rows; ++r) {
        const bool shown = r >= top_ && r < last;
        double cx = x;
        for (int k = 0; k < cols; ++k) {
            const int i = r * cols + k;
            if (i < n) {
                chips_[size_t(i)]->setVisible(shown);
                if (shown) chips_[size_t(i)]->setBox({cx, ry, colW[size_t(k)], rowH[size_t(r)]});
            }
            cx += colW[size_t(k)] + 2;
        }
        if (shown) ry += rowH[size_t(r)] + (r + 1 < last ? 2 : 0);
    }
    y = ry;
    rowsBar_.setVisible(bar);
    if (bar) {
        rowsBar_.setRange(0, rows - kRows, 1);
        rowsBar_.setValue(rows - kRows - top_);  // the maximum at the top: the first row
        constexpr double kBar = gemui::ScrollPane::kBar;
        rowsBar_.setBox({x + listW + 4, listY, kBar, std::max(3 * kBar, ry - listY)});
    }
    // Rows hidden: which ones are shown, under the blocks.
    rowsLab_.setVisible(rows > kRows);
    if (rows > kRows) {
        rowsLab_.setText("Rows " + std::to_string(top_ + 1) + "-" + std::to_string(last) + " of " +
                         std::to_string(rows) + ": the wheel scrolls them, Ctrl+wheel zooms");
        rowsLab_.setBox({x, y + 6, rowsLab_.naturalWidth(), 12});
        contentW = std::max(contentW, rowsLab_.naturalWidth());
        y += 6 + 12;
    }

    // Durations: one 12 px line under the blocks.
    timeLab_.setVisible(n > 0);  // nothing to time in an empty Song
    if (n > 0) {
        timeLab_.setBox({x, y + 6, timeLab_.naturalWidth(), 12});
        contentW = std::max(contentW, timeLab_.naturalWidth());
        y += 6 + 12;
    }
    // Keys (div.hint: margin-top 6, one 12 px line).
    const double keysW = keysHint_.naturalWidth();
    contentW = std::max(contentW, keysW);
    // Toolbar at the right end of that line.
    const double tbW = labToolbar_.naturalWidth() + 6 + toolbarBtn_.naturalWidth();
    contentW = std::max(contentW, keysW + 16 + tbW);
    keysHint_.setBox({x, y + 6, keysW, 12});
    const double tbY = y + 4;
    y += 6 + 12;

    // Width of the window: that of its longest content (width:max-content), 340 px at least.
    const double w = std::max(double(kMinW), contentW + 2 * 14);
    sep_.setBox({ox + 6, sepY, w - 12, 2});
    labToolbar_.setBox({ox + w - 14 - tbW, tbY, labToolbar_.naturalWidth(), 16});
    toolbarBtn_.setBox({ox + w - 14 - toolbarBtn_.naturalWidth(), tbY, toolbarBtn_.naturalWidth(),
                        double(toolbarBtn_.naturalHeight())});
    const double h = y + 8 + 4 + 2 - oy;  // margin of .mixbody (8), margin and border of .gwin (4 + 2)
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    Drawn now = drawn();
    if (drawn_ && *drawn_ == now) return;  // nothing paintOver draws has changed since the last repaint
    drawn_ = std::move(now);
    repaint();
}

SongWindow::Drawn SongWindow::drawn() const {
    Drawn d;
    d.bounds = bounds();
    d.cycle = song().cycleRange();
    d.cur = cur_;
    d.patDrop = patDrop_;
    d.dragFrom = dragFrom_;
    d.dragDrop = dragDrop_;
    d.patMoved = patMoved_;
    d.dragMoved = dragMoved_;
    d.sel = sel_;
    const int n = song().size();
    for (int i = 0; i < n && i < int(chips_.size()); ++i)
        if (chips_[size_t(i)]->visible())
            d.chips.emplace_back(chips_[size_t(i)]->bounds(), !song().entries[size_t(i)].marker.empty());
        else
            d.chips.emplace_back(gemui::Rect{}, false);
    return d;
}

void SongWindow::paintOver(gemui::Painter& p) {
    // Outlines above the neighbouring blocks, like in the browser.
    const int n = song().size();
    auto frame = [&](Rect r, int t) {
        p.fill({r.x, r.y, r.w, t}, gemui::colors::kBlack);
        p.fill({r.x, r.bottom() - t, r.w, t}, gemui::colors::kBlack);
        p.fill({r.x, r.y + t, t, r.h - 2 * t}, gemui::colors::kBlack);
        p.fill({r.right() - t, r.y + t, t, r.h - 2 * t}, gemui::colors::kBlack);
    };
    auto grow = [](Rect r, int d) { return Rect{r.x - d, r.y - d, r.w + 2 * d, r.h + 2 * d}; };
    // The loop region: a 2 px bar along the bottom of its blocks; a section's first block: a corner flag.
    const auto [ca, cb] = song().cycleRange();
    for (int i = 0; i < n; ++i) {
        if (!chips_[size_t(i)]->visible()) continue;  // a row scrolled away
        const Rect r = chips_[size_t(i)]->bounds();
        if (ca >= 0 && i >= ca && i <= cb) p.fill({r.x + 4, r.bottom() - 6, r.w - 8, 2}, gemui::colors::kBlack);
        if (!song().entries[size_t(i)].marker.empty())
            for (int k = 0; k < 6; ++k) p.fill({r.x + 4, r.y + 4 + k, 6 - k, 1}, gemui::colors::kBlack);
    }
    // .cur: 4 px inside the block.
    auto shownChip = [&](int i) { return i >= 0 && i < n && chips_[size_t(i)]->visible(); };
    if (shownChip(cur_)) frame(chips_[size_t(cur_)]->bounds(), 4);
    // A pattern dragged from its button: a 3 px bar where its entry goes.
    // An entry dragged from another window: the same bar.
    for (const int at : {patMoved_ ? patDrop_ : -1, extDrop_})
        if (at >= 0 && n > 0 && shownChip(std::min(at, n - 1))) {
            const Rect r = chips_[size_t(std::min(at, n - 1))]->bounds();
            p.fill({at < n ? r.x - 5 : r.right() + 2, r.y - 2, 3, r.h + 4}, gemui::colors::kBlack);
        }
    // .ssel: 4 px at 1 px from the block.
    for (int i : sel_)
        if (shownChip(i)) frame(grow(chips_[size_t(i)]->bounds(), 5), 4);
    // .drop: 2 px dashes at 1 px from the block passed over during a drag.
    if (dragMoved_ && dragFrom_ >= 0 && shownChip(dragDrop_) && dragDrop_ != dragFrom_) {
        const Rect r = grow(chips_[size_t(dragDrop_)]->bounds(), 3);
        for (int dx = 0; dx < r.w; dx += 12) {
            const int len = std::min(6, r.w - dx);
            p.fill({r.x + dx, r.y, len, 2}, gemui::colors::kBlack);
            p.fill({r.x + dx, r.bottom() - 2, len, 2}, gemui::colors::kBlack);
        }
        for (int dy = 0; dy < r.h; dy += 12) {
            const int len = std::min(6, r.h - dy);
            p.fill({r.x, r.y + dy, 2, len}, gemui::colors::kBlack);
            p.fill({r.right() - 2, r.y + dy, 2, len}, gemui::colors::kBlack);
        }
    }
}

// Rectangle of a control by its prototype id (captures, tests), empty when closed or hidden.
std::optional<Rect> SongWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    const std::pair<const char*, const gemui::Widget*> ids[] = {
        {"songWin", this},          {"songAdd", &add_},         {"songTrPlay", &play_}, {"songTrPause", &pause_}, {"songTrRec", &rec_},
        {"songTrLoop", &loop_},     {"songTrStart", &start_},   {"songTrPrev", &prev_}, {"songTrNext", &next_},
        {"songHint", &hint_},       {"songTime", &timeLab_}, {"songKeys", &keysHint_},       {"songSel", &songSel_},
    };
    for (const auto& [name, w] : ids)
        if (id == name) return w->visible() ? std::optional<Rect>(w->bounds()) : std::nullopt;
    // The pattern buttons, greyed when empty.
    if (id.size() == 8 && id.substr(0, 7) == "songPat" && id[7] >= '0' && id[7] <= '7')
        return pats_[size_t(id[7] - '0')].bounds();
    if (id.size() == 9 && id.substr(0, 8) == "songBank" && id[8] >= '0' && id[8] <= '3')
        return banks_[size_t(id[8] - '0')].bounds();
    if (id.substr(0, 8) == "songChip") {
        const int i = std::atoi(std::string(id.substr(8)).c_str());
        if (i >= 0 && i < song().size() && chips_[size_t(i)]->visible()) return chips_[size_t(i)]->bounds();
    }
    return std::nullopt;
}

// ------------------------------------------------------------------------------------------- block gestures

void SongWindow::setSelection(ymseq::SongSel sel, int cursor) {
    sel_ = std::move(sel);
    cur_ = cursor;
    refresh();
}

void SongWindow::selectOnly(int i) {
    sel_ = {i};
}

void SongWindow::clickChip(int i, bool shift) {
    // Click: selects; Shift: adds or removes the block; the keyboard cursor follows it.
    if (i >= song().size()) return;
    if (shift) {
        const auto it = std::find(sel_.begin(), sel_.end(), i);
        if (it != sel_.end()) sel_.erase(it);
        else sel_ = song().normalize([&] {
            auto s = sel_;
            s.push_back(i);
            return s;
        }());
    } else {
        selectOnly(i);
    }
    cur_ = i;
    refreshTimes();
    layout();
}

void SongWindow::chipMenu(int i) {
    if (i >= song().size()) return;
    // refreshSong rebuilds the list: the menu anchors on the updated block.
    gemui::MenuList::open(m_.desk_, entryItems(i), -1, chips_[size_t(i)]->box(), false);
}

// The block menu, on the selection (or block i alone): repeats, duplicate, cut, copy, paste, move, remove, tempo,
// transpose, uses and replacement of a pattern, markers and loop region, WAV export, special entries (rest, loop, loop
// point) and per-track variations.
std::vector<MenuItem> SongWindow::entryItems(int i) {
    if (i < 0 || i >= song().size()) return {};
    // Right click outside the selection: the block alone.
    if (std::find(sel_.begin(), sel_.end(), i) == sel_.end()) {
        selectOnly(i);
        repaint();
    }
    const ymseq::SongSel S = song().normalize(sel_);
    const std::string nSel = S.size() > 1 ? " (" + std::to_string(S.size()) + ")" : "";
    std::vector<MenuItem> items;
    auto item = [&](std::string label, std::function<void()> fn) {
        MenuItem m;
        m.label = std::move(label);
        m.pick = std::move(fn);
        items.push_back(std::move(m));
    };
    // One undo step per action (pushSongUndo, de-duplicated for Copy).
    // Jump: the number of jumps before continuing.
    for (int rep : ymseq::kSongRepeats)
        item("Repeat x" + std::to_string(rep), [this, S, rep] {
            edit([&](ymseq::Song& s) { s.setRepeat(S, rep); });
        });
    items.push_back(MenuItem::separatorItem());
    item("Duplicate" + nSel, [this, S] {
        ymseq::SongSel out;
        edit([&](ymseq::Song& s) { out = s.duplicate(S); });
        sel_ = out;
        refresh();
    });
    item("Cut" + nSel, [this, S] {
        ses().songClip = song().copy(S);
        m_.extras_.seq.clipCurves(*ses().songClip, S);  // the curves go with them
        edit([&](ymseq::Song& s) { s.erase(S); });
        sel_.clear();
        refresh();
    });
    item("Copy" + nSel, [this, S] {
        pushUndo();
        ses().songClip = song().copy(S);
        m_.extras_.seq.clipCurves(*ses().songClip, S);  // the curves go with them
    });
    item("Paste", [this, i] {
        if (!ses().songClip || ses().songClip->empty()) {
            pushUndo();
            return;
        }
        const std::vector<ymseq::SongEntry> clip = *ses().songClip;
        ymseq::SongSel out;
        edit([&](ymseq::Song& s) { out = s.pasteAfter(i, clip); });
        sel_ = out;
        refresh();
    });
    items.push_back(MenuItem::separatorItem());
    item("Move left", [this, S] {
        ymseq::SongSel s2 = S;
        bool moved = false;
        edit([&](ymseq::Song& s) { moved = s.moveLeft(s2); });
        if (moved) sel_ = s2;
        refresh();
    });
    item("Move right", [this, S] {
        ymseq::SongSel s2 = S;
        bool moved = false;
        edit([&](ymseq::Song& s) { moved = s.moveRight(s2); });
        if (moved) sel_ = s2;
        refresh();
    });
    item("Remove" + nSel, [this, S] {
        edit([&](ymseq::Song& s) { s.erase(S); });
        sel_.clear();
        refresh();
    });
    items.push_back(MenuItem::separatorItem());
    auto any = [&](auto pred) {
        return std::any_of(S.begin(), S.end(), [&](int x) { return pred(song().entries[size_t(x)]); });
    };
    const bool plays = any([](const ymseq::SongEntry& e) { return e.kind != ymseq::SongKind::Loop; });
    const bool rests = any([](const ymseq::SongEntry& e) {
        return e.kind == ymseq::SongKind::Rest || e.kind == ymseq::SongKind::NoteOff;
    });
    const bool loops = any([](const ymseq::SongEntry& e) { return e.kind == ymseq::SongKind::Loop; });
    auto unless = [&](bool ok, const char* why) {
        if (ok) return;
        items.back().disabled = true;
        items.back().why = why;
    };
    item("Tempo...", [this, S] { tempoPrompt(S); });
    unless(plays, "A loop plays nothing: it has no tempo");
    // Transposition of the entry: the pattern played higher or lower without a copy.
    const bool pats = any([](const ymseq::SongEntry& e) { return e.kind == ymseq::SongKind::Pattern; });
    item("Transpose...", [this, S] { transposePrompt(S); });
    unless(pats, "Only pattern entries can be transposed");
    // Uses of a pattern and its replacement: Select all uses selects every entry playing this one's pattern,
    // Replace pattern... makes the selected pattern entries play another.
    const ymseq::SongEntry& here = song().entries[size_t(i)];
    item("Select all uses", [this, i, pat = here.pat] {
        sel_ = song().uses(pat);
        cur_ = i;
        refresh();
    });
    unless(here.kind == ymseq::SongKind::Pattern, "Only pattern entries play a pattern");
    item("Replace pattern...", [this, S] { replacePrompt(S); });
    unless(pats, "Only pattern entries play a pattern");
    // Sections and loop region, as in the Sequencer window's ruler.
    items.push_back(MenuItem::separatorItem());
    item("Marker...", [this, i] { m_.arrange_.markerPrompt(i); });
    item("Loop the selection", [this, S] { loopEntries(S.front(), S.back()); });
    item("Clear the loop region", [this] {
        edit([](ymseq::Song& s) { s.setCycle(-1, -1); });
        refresh();
    });
    unless(song().cycleRange().first >= 0, "No loop region");
    // WAV render of the entries from the first selected to the last, as File > Export > Song > WAV.
    item("Export as WAV...", [this, S] { m_.exportAudio(false, true, {S.front(), S.back()}); });
    // MP3 and FLAC, as File > Export > Song > MP3 and FLAC.
    item("Export as MP3...", [this, S] { m_.exportSongCompressed(plugin::PlayerFormat::Mp3, {S.front(), S.back()}); });
    item("Export as FLAC...", [this, S] { m_.exportSongCompressed(plugin::PlayerFormat::Flac, {S.front(), S.back()}); });
    // Extended Song: special entries, their settings, loop point (restart point, named so: the
    // Player's "Loop from loop point", the 68000 routine and the SNDH export go back there at the end).
    items.push_back(MenuItem::separatorItem());
    item("Insert rest", [this, i] { insertSpecial(i, ymseq::SongEntry::rest(ymseq::SongKind::Rest)); });
    item("Insert note-off", [this, i] { insertSpecial(i, ymseq::SongEntry::rest(ymseq::SongKind::NoteOff)); });
    item("Insert loop", [this, i] {
        // The jump replays the blocks from the previous jump up to this one.
        if (i >= song().size()) return;
        int back = 1;
        while (i - back >= 0 && song().entries[size_t(i - back)].kind != ymseq::SongKind::Loop) ++back;
        insertSpecial(i, ymseq::SongEntry::loop(std::min(back, ymseq::kSongLoopMax)));
    });
    item("Length...", [this, S] { lengthPrompt(S); });
    unless(rests, "Only rest and note-off entries have a length");
    item("Loop back...", [this, S] { loopPrompt(S); });
    unless(loops, "Only loop entries jump back");
    const bool restart = song().entries[size_t(i)].restart;
    item(restart ? "Clear loop point" : "Set loop point", [this, i] {
        edit([i](ymseq::Song& s) { s.toggleRestart(i); });
        refresh();
    });
    if (song().entries[size_t(i)].kind == ymseq::SongKind::Loop) {
        items.back().disabled = true;
        items.back().why = "A loop entry cannot be the loop point";
    }
    // Ctrl+Z, Ctrl+Y and a state set by the host leave the menu open: its block indices would then name other blocks,
    // so the entries act only on the Song the menu was opened on.
    gemui::pickOnlyWhile(items, [this, snap = std::make_shared<const ymseq::Song>(song())] { return song() == *snap; });
    return items;
}

void SongWindow::transposePrompt(const ymseq::SongSel& sel) {
    // Semitones, -24 to +24; empty or 0: as written. On every selected pattern entry.
    const ymseq::SongSel S = song().normalize(sel);
    if (S.empty()) return;
    int cur0 = 0;
    for (int x : S)
        if (song().entries[size_t(x)].kind == ymseq::SongKind::Pattern) {
            cur0 = song().entries[size_t(x)].transpose;
            break;
        }
    gemui::Alert::Spec spec;
    spec.lines = {{"Transpose the pattern, -24 to +24 semitones (blank = as written):"}};
    spec.promptButtons();
    spec.inputText = cur0 ? std::to_string(cur0) : "";
    spec.inputChars = 30;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, S, snap = song()](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || song() != snap) return;
        const std::optional<int> n = blank(text) ? std::optional<int>(0) : parseInt(text);
        if (!n) return;
        edit([&](ymseq::Song& s) { s.setTranspose(S, *n); });
    });
}

void SongWindow::tempoPrompt(const ymseq::SongSel& sel) {
    // gemPrompt "Tempo for this block": empty (or unreadable) = tempo of the song, otherwise 20 to 300 BPM. The
    // selection comes from a menu: the Song may have shrunk since it opened (host state, undo).
    const ymseq::SongSel S = song().normalize(sel);
    if (S.empty()) return;
    const int cur0 = song().entries[size_t(S[0])].bpm;
    gemui::Alert::Spec spec;
    spec.lines = {{"Tempo for this block (blank = song tempo):"}};
    spec.promptButtons();
    spec.inputText = cur0 ? std::to_string(cur0) : "";
    spec.inputChars = 30;
    // The prompt writes only into the Song it was opened on (a state set by the host while it is open).
    gemui::Alert::open(m_.desk_, std::move(spec), [this, S, snap = song()](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || song() != snap) return;
        const std::optional<int> n = blank(text) ? std::nullopt : parseInt(text);
        edit([&](ymseq::Song& s) { s.setTempo(S, n); });
    });
}

std::string SongWindow::shownName(int i) const {
    // Its own name, otherwise "Song n" in the interface language.
    const ymseq::Project& p = m_.extras_.seq;
    const std::string own = p.songName(i);
    const std::string plain = "Song " + std::to_string(i + 1);
    return own == plain ? m_.langs_.translate("Song") + " " + std::to_string(i + 1) : own;
}

void SongWindow::songMenu() {
    // The Songs, the current one checked, then what changes them: each one undo step.
    const ymseq::Project& p = m_.extras_.seq;
    std::vector<MenuItem> items;
    for (int i = 0; i < p.songCount(); ++i) {
        MenuItem m;
        m.label = std::to_string(i + 1) + " " + shownName(i);
        m.raw = true;  // a name the user gave
        m.pick = [this, i] { pickSong(i); };
        items.push_back(std::move(m));
    }
    items.push_back(MenuItem::separatorItem());
    auto item = [&](std::string label, bool on, std::function<void()> fn) {
        MenuItem m;
        m.label = std::move(label);
        m.disabled = !on;
        m.pick = std::move(fn);
        items.push_back(std::move(m));
    };
    const bool room = p.songCount() < ymseq::kSongsMax;
    const bool wasPlaying = m_.seq_.playing();
    item("New song", room, [this, wasPlaying] {
        pushUndo();
        sel_.clear();
        cur_ = 0;
        m_.seq_.edit([](plugin::NonParamState& s) { s.seq.addSong({}); });
        m_.restartImportedSong(wasPlaying);
        refresh();
    });
    item("Duplicate song", room, [this, wasPlaying] {
        pushUndo();
        sel_.clear();
        m_.seq_.edit([](plugin::NonParamState& s) {
            ymseq::Song copy = s.seq.song;
            if (!copy.name.empty()) copy.name = copy.name.substr(0, size_t(ymseq::kSongNameMax) - 2) + " 2";
            s.seq.addSong(std::move(copy));
        });
        m_.restartImportedSong(wasPlaying);
        refresh();
    });
    item("Rename song...", true, [this] { renamePrompt(); });
    item("Delete song", p.songCount() > 1, [this, wasPlaying] {
        pushUndo();
        sel_.clear();
        cur_ = 0;
        m_.seq_.edit([](plugin::NonParamState& s) { s.seq.removeSong(s.seq.songIndex); });
        m_.restartImportedSong(wasPlaying);
        refresh();
    });
    items.push_back(MenuItem::separatorItem());
    items.push_back(sectionsItem());  // sections and loop region
    gemui::MenuList::open(m_.desk_, std::move(items), p.songIndex, songSel_.box(), false);
}

void SongWindow::pickSong(int i) {
    // Choosing a Song is not an edit: no undo step. Played from its start while the sequencer plays in Song mode.
    if (i == m_.extras_.seq.songIndex || i >= m_.extras_.seq.songCount()) return;
    const bool wasPlaying = m_.seq_.playing();
    sel_.clear();
    cur_ = 0;
    m_.seq_.edit([i](plugin::NonParamState& s) { s.seq.selectSong(i); });
    m_.restartImportedSong(wasPlaying);
    refresh();
}

void SongWindow::replacePrompt(const ymseq::SongSel& sel) {
    // A pattern's label, A1 to f8; one undo step for the selected pattern entries.
    const ymseq::SongSel S = song().normalize(sel);
    int first = -1;
    for (int x : S)
        if (song().entries[size_t(x)].kind == ymseq::SongKind::Pattern) {
            first = song().entries[size_t(x)].pat;
            break;
        }
    if (first < 0) return;
    gemui::Alert::Spec spec;
    spec.lines = {{"Pattern to play instead, A1 to f8:"}};
    spec.promptButtons();
    spec.inputText = std::string(1, ymseq::bankLetter(first)) + std::to_string(first % 8 + 1);
    spec.inputChars = 30;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, S, snap = song()](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || song() != snap) return;
        const int pat = ymseq::patternFromLabel(text);
        if (pat < 0) return;
        edit([&](ymseq::Song& s) { s.setPattern(S, pat); });
        refresh();
    });
}

// Submenu "This track here": the entry's own lane, silent, or the lane of another pattern (trackPatternPrompt), on the
// selection when i is in it; one undo step.
MenuItem SongWindow::trackVariationItem(int i, int t, int rep) {
    MenuItem sub;
    sub.label = "This track here";
    if (i < 0 || i >= song().size() || t < 0 || t >= ymseq::kTracks) return sub;
    if (std::find(sel_.begin(), sel_.end(), i) == sel_.end()) selectOnly(i);
    const ymseq::SongSel S = song().normalize(sel_);
    const ymseq::SongEntry& e = song().entries[size_t(i)];
    sub.disabled = e.kind != ymseq::SongKind::Pattern;
    sub.why = "A rest, note-off or loop entry has no pattern";
    const int cur0 = e.trackPattern(t);
    auto add = [&](std::string label, bool marked, std::function<void()> fn) {
        MenuItem m;
        m.label = std::move(label);
        m.checkable = true;
        m.marked = marked;
        m.pick = std::move(fn);
        sub.sub.push_back(std::move(m));
    };
    add("The entry's pattern", cur0 == e.pat, [this, S, t, rep] {
        editRepeat(S, rep, [t](ymseq::Song& s, const ymseq::SongSel& x) {
            s.setTrackPattern(x, t, ymseq::kSongTrackMute - 1);
        });
    });
    add("Silent", cur0 == ymseq::kSongTrackMute, [this, S, t, rep] {
        editRepeat(S, rep, [t](ymseq::Song& s, const ymseq::SongSel& x) { s.setTrackPattern(x, t, ymseq::kSongTrackMute); });
    });
    add("Another pattern...", cur0 >= 0 && cur0 != e.pat, [this, S, t, rep] { trackPatternPrompt(S, t, rep); });
    return sub;
}

// "Volume here...": a percentage of track t's VOL row in the selected entries.
MenuItem SongWindow::trackVolumeItem(int i, int t, int rep) {
    MenuItem m;
    m.label = "Volume here...";
    if (i < 0 || i >= song().size() || t < 0 || t >= ymseq::kTracks) return m;
    const ymseq::SongEntry& e = song().entries[size_t(i)];
    m.disabled = e.kind != ymseq::SongKind::Pattern;
    m.why = "A rest, note-off or loop entry has no pattern";
    // The selection when the menu is built, as "This track here" (64).
    if (std::find(sel_.begin(), sel_.end(), i) == sel_.end()) selectOnly(i);
    m.pick = [this, i, t, rep, S = song().normalize(sel_)] {
        gemui::Alert::Spec spec;
        spec.lines = {{"Volume of this track here, 0 to 100 % of its VOL row:"}};
        spec.promptButtons();
        spec.inputText = std::to_string(song().entries[size_t(i)].trackVolume(t));
        spec.inputChars = 3;
        gemui::Alert::open(m_.desk_, std::move(spec), [this, S, t, rep, snap = song()](int button, const std::string& text) {
            if (button != gemui::Alert::kPromptOk || song() != snap) return;
            char* end = nullptr;
            const long v = std::strtol(text.c_str(), &end, 10);
            if (end == text.c_str()) return;
            editRepeat(S, rep, [&](ymseq::Song& s, const ymseq::SongSel& x) {
                s.setTrackVolume(x, t, int(std::clamp<long>(v, 0, 100)));
            });
            refresh();
        });
    };
    return m;
}

// Box of the pattern whose lane track t plays in the selected entries (a label A1 to f8).
void SongWindow::trackPatternPrompt(const ymseq::SongSel& sel, int t, int rep) {
    const ymseq::SongSel S = song().normalize(sel);
    int first = -2;
    for (int x : S)
        if (song().entries[size_t(x)].kind == ymseq::SongKind::Pattern) {
            first = song().entries[size_t(x)].trackPattern(t);
            break;
        }
    if (first < -1) return;
    // The box starts empty, the pattern played now in its question (Indus, 25/11/2026 09:12, point 12): the
    // label typed went after the one written in it (« A1A2 »), not a pattern, dropped without a word. A label that is
    // not a pattern is said; a pattern not created yet is created (empty), as Ctrl+N would (Claude's choice PROPOSED).
    gemui::Alert::Spec spec;
    // A silent track says so (review 25/11/2026, S-20), not A1.
    if (first == ymseq::kSongTrackMute) spec.lines = {{"Pattern this track plays here, A1 to f8 (now silent):"}};
    else
        spec.lines = {{"Pattern this track plays here, A1 to f8 (now " +
                       std::string(1, ymseq::bankLetter(std::max(0, first))) + std::to_string(std::max(0, first) % 8 + 1) +
                       "):"}};
    spec.promptButtons();
    spec.inputChars = 30;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, S, t, rep, snap = song()](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || song() != snap) return;
        // The case of the letter (Indus, 28/11/2026 00:05, card « Majuscule sauf a1-f8 créés »): a lowercase
        // letter is read as its capital, unless it names a pattern a1 to f8 already created.
        int pat = ymseq::patternFromLabel(text);
        if (pat < 0 || (pat >= 26 * 8 && !m_.extras_.seq.used.test(size_t(pat)))) {
            std::string up = text;
            for (char& ch : up) ch = char(std::toupper(static_cast<unsigned char>(ch)));
            if (const int p = ymseq::patternFromLabel(up); p >= 0) pat = p;
        }
        if (pat < 0) {
            if (!text.empty()) m_.showMessage("\"" + text + "\" is not a pattern: type A1 to f8", gemui::AlertIcon::Note);
            return;
        }
        editRepeat(S, rep, [&](ymseq::Song& s, const ymseq::SongSel& x) { s.setTrackPattern(x, t, pat); });
        if (!m_.extras_.seq.used.test(size_t(pat)))
            m_.seq_.edit([pat](plugin::NonParamState& st) { st.seq.ensure(pat); });
        refresh();
    });
}

// Sets the Song's loop region (cycle) to entries a..b (one undo step if it changes) and switches Loop on.
void SongWindow::loopEntries(int a, int b) {
    const int n = song().size();
    if (n == 0) return;
    a = std::clamp(a, 0, n - 1);
    b = std::clamp(b, a, n - 1);
    if (song().cycleRange() != std::pair{a, b}) edit([a, b](ymseq::Song& s) { s.setCycle(a, b); });
    if (!m_.extras_.global.loop) m_.seq_.toggleLoop();  // a region set is meant to be looped
    refresh();
}

int SongWindow::sectionEnd(int i) const {
    const int n = song().size();
    int j = i + 1;
    while (j < n && song().entries[size_t(j)].marker.empty()) ++j;
    return j - 1;
}

void SongWindow::playSection(int i) {
    if (i < 0 || i >= song().size()) return;
    loopEntries(i, sectionEnd(i));
    if (m_.seq_.playing()) m_.seq_.togglePlay();  // stopped: the jump sets where Play goes on
    jump(i);
    m_.seq_.togglePlay();
}

gemui::MenuItem SongWindow::sectionsItem() {
    // The markers of the Song in its order: Go to (the jump of Enter) or Play in a loop.
    MenuItem sec;
    sec.label = "Sections";
    const auto& entries = song().entries;
    for (int i = 0; i < int(entries.size()); ++i) {
        if (entries[size_t(i)].marker.empty()) continue;
        MenuItem m;
        m.label = entries[size_t(i)].marker;
        m.raw = true;  // a name the user gave
        MenuItem go;
        go.label = "Go to";
        go.pick = [this, i] { jump(i); };
        MenuItem loop;
        loop.label = "Play in a loop";
        loop.pick = [this, i] { playSection(i); };
        m.sub = {std::move(go), std::move(loop)};
        sec.sub.push_back(std::move(m));
    }
    if (sec.sub.empty()) {
        sec.disabled = true;
        sec.why = "No section: Marker... in the menu of an entry starts one";
    }
    return sec;
}

void SongWindow::renamePrompt() {
    // The current Song's name, 32 characters at most; empty: "Song n".
    gemui::Alert::Spec spec;
    spec.lines = {{"Name of this song (blank = its number):"}};
    spec.promptButtons();
    spec.inputText = song().name;
    spec.inputChars = ymseq::kSongNameMax;
    gemui::Alert::open(m_.desk_, std::move(spec),
                       [this, at = m_.extras_.seq.songIndex](int button, const std::string& text) {
                           if (button != gemui::Alert::kPromptOk || m_.extras_.seq.songIndex != at) return;
                           std::string name = blank(text) ? std::string() : text;
                           if (name.size() > size_t(ymseq::kSongNameMax)) name.resize(size_t(ymseq::kSongNameMax));
                           edit([&name](ymseq::Song& s) { s.name = name; });
                           refresh();
                       });
}

// A special entry (rest, loop) inserted after block i (one undo step); the cursor and the selection go to it.
void SongWindow::insertSpecial(int i, const ymseq::SongEntry& e) {
    int at = i;
    edit([&](ymseq::Song& s) { at = s.insertEntryAfter(i, e); });
    cur_ = at;
    selectOnly(at);
    refresh();
}

void SongWindow::lengthPrompt(const ymseq::SongSel& sel) {
    // Length of the Rest and Note-off entries: 1 to 256 steps; empty or unreadable: nothing changes.
    const ymseq::SongSel S = song().normalize(sel);  // as in tempoPrompt
    const auto it = std::find_if(S.begin(), S.end(), [this](int x) {
        const ymseq::SongKind k = song().entries[size_t(x)].kind;
        return k == ymseq::SongKind::Rest || k == ymseq::SongKind::NoteOff;
    });
    if (it == S.end()) return;
    gemui::Alert::Spec spec;
    spec.lines = {{"Length of this entry, in steps (1-256):"}};
    spec.promptButtons();
    spec.inputText = std::to_string(song().entries[size_t(*it)].arg);
    spec.inputChars = 30;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, S, snap = song()](int button, const std::string& text) {
        const std::optional<int> n = parseInt(text);
        if (button != gemui::Alert::kPromptOk || !n || song() != snap) return;  // as in tempoPrompt
        edit([&](ymseq::Song& s) { s.setLength(S, *n); });
    });
}

void SongWindow::loopPrompt(const ymseq::SongSel& sel) {
    // Entries replayed by the jump, those that precede it: 1 to 255; the number of jumps is in Repeat.
    const ymseq::SongSel S = song().normalize(sel);  // as in tempoPrompt
    const auto it = std::find_if(S.begin(), S.end(),
                                 [this](int x) { return song().entries[size_t(x)].kind == ymseq::SongKind::Loop; });
    if (it == S.end()) return;
    gemui::Alert::Spec spec;
    spec.lines = {{"Entries to play again before this loop (1-255):"}};
    spec.promptButtons();
    spec.inputText = std::to_string(song().entries[size_t(*it)].arg);
    spec.inputChars = 30;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, S, snap = song()](int button, const std::string& text) {
        const std::optional<int> n = parseInt(text);
        if (button != gemui::Alert::kPromptOk || !n || song() != snap) return;  // as in tempoPrompt
        edit([&](ymseq::Song& s) { s.setLoopBack(S, *n); });
    });
}

// Drag of a block: dragStart on the press, dragMove while the button is held, dragEnd on the release (before the click
// of the block, which a drag cancels).
void SongWindow::dragStart(int i, gemui::Point at) {
    dragFrom_ = i;
    dragDrop_ = -1;
    dragMoved_ = false;
    dragAt_ = at;
}

// Drag of a pattern button: armed on press, started beyond 5 px, the drop target is the block under the pointer (or the
// end of the list); a drop inserts an entry of that pattern there, one undo step.
void SongWindow::patDragStart(int slot, gemui::Point at) {
    patDrag_ = m_.extras_.seq.viewBank * ymseq::kBankSize + slot;
    patDrop_ = -1;
    patMoved_ = false;
    patAt_ = at;
}

void SongWindow::patDragMove(gemui::Point at) {
    if (patDrag_ < 0) return;
    if (!patMoved_) {
        if (std::abs(at.x - patAt_.x) + std::abs(at.y - patAt_.y) <= 5) return;
        patMoved_ = true;
    }
    hoverOther(at);
    const int drop = otherDrop_ >= 0 ? -1 : dropIndexAt(at);
    if (drop != patDrop_) {
        patDrop_ = drop;
        repaint();
    }
}

// Over an entry: before it; elsewhere below the rule: after the last one; above it or outside: nowhere.
int SongWindow::dropIndexAt(gemui::Point at) const {
    if (!isOpen() || !bounds().contains(at)) return -1;
    const int i = chipAt(at);
    if (i >= 0) return i;
    return at.y > sep_.bounds().y ? song().size() : -1;
}

void SongWindow::showDrop(int at) {
    if (at == extDrop_) return;
    extDrop_ = at;
    repaint();
}

// A drag from this window over another one that shows the Song: it comes in front and shows where the entry
// goes (MainWindow::songDragOver).
void SongWindow::hoverOther(gemui::Point at) { otherDrop_ = m_.songDragOver(at, this); }

void SongWindow::dropEntry(int from, int pat, int at, bool move) {
    const int n = song().size();
    if (at < 0 || at > n || (from < 0 && pat < 0) || from >= n) return;
    if (move && from >= 0 && (at == from || at == from + 1)) return;  // where it is already
    int placed = at;
    edit([&](ymseq::Song& s) {
        if (from < 0) {
            s.entries.insert(s.entries.begin() + at, ymseq::SongEntry{pat, 1, 0});
            return;
        }
        // A copy carries the entry's settings and its curves (as Copy and Paste).
        const std::vector<ymseq::SongEntry> items = s.copy({from});
        s.entries.insert(s.entries.begin() + at, items.begin(), items.end());
        if (move) {
            const int old = from < at ? from : from + int(items.size());
            s.entries.erase(s.entries.begin() + old);
            if (from < at) placed = at - 1;
        }
    });
    cur_ = placed;
    selectOnly(placed);
    refresh();
}

bool SongWindow::patDragEnd() {
    const bool moved = patMoved_;
    const int pat = patDrag_, drop = patDrop_, other = otherDrop_;
    patDrag_ = patDrop_ = -1;
    patMoved_ = false;
    hoverOther({-1 << 20, -1 << 20});
    repaint();
    if (!moved) return false;
    if (pat >= 0 && drop >= 0) dropEntry(-1, pat, drop, false);
    else if (pat >= 0 && other >= 0) dropEntry(-1, pat, other, false);  // dropped on another window
    return true;
}

int SongWindow::chipAt(gemui::Point p) const {
    for (int i = 0; i < song().size(); ++i)
        if (chips_[size_t(i)]->visible() && chips_[size_t(i)]->bounds().contains(p)) return i;
    return -1;
}

// Drag of blocks: starts beyond 5 px; the block passed over is the drop target, outlined by paintOver.
void SongWindow::dragMove(gemui::Point at) {
    if (dragFrom_ < 0) return;
    if (!dragMoved_) {
        // The drag starts beyond 5 px (Manhattan distance).
        if (std::abs(at.x - dragAt_.x) + std::abs(at.y - dragAt_.y) <= 5) return;
        dragMoved_ = true;
        repaint();
    }
    // pointerover: the block passed over becomes the target; the grabbed block and empty space do not change it.
    hoverOther(at);
    const int i = otherDrop_ >= 0 ? -1 : chipAt(at);
    if (i >= 0 && i != dragFrom_ && i != dragDrop_) {
        dragDrop_ = i;
        repaint();
    }
}

// Drop: the block (or the selection it belongs to) moves to the target's place, one undo step; true if it moved, so
// that the click that follows does not select.
bool SongWindow::dragEnd(bool shift) {
    const bool moved = dragMoved_;
    const int from = dragFrom_, drop = dragDrop_, other = otherDrop_;
    dragFrom_ = dragDrop_ = -1;
    dragMoved_ = false;
    hoverOther({-1 << 20, -1 << 20});
    repaint();
    // Dropped on another window: a copy of the entry there, Shift: the entry itself.
    if (moved && from >= 0 && other >= 0) {
        dropEntry(from, -1, other, shift);
        return true;
    }
    if (moved && from >= 0 && drop >= 0 && drop != from) {
        // The block (or the whole selection it belongs to) moves to the place of the target block.
        ymseq::Song next = song();
        ymseq::SongSel s = sel_;
        if (next.dragMove(s, from, drop)) {
            pushUndo();
            // Redone on the Song itself so that the curves and the jumps follow the entries (49).
            const ymseq::SongSel before = sel_;
            m_.seq_.edit([&before, from, drop](plugin::NonParamState& st) {
                const ymseq::SongEdit ed(st.seq);
                ymseq::SongSel t = before;
                st.seq.song.dragMove(t, from, drop);
                ed.finish(st.seq);
            });
            sel_ = s;
            refresh();
        }
    }
    return moved;
}

void SongWindow::dragCancel() {
    dragFrom_ = dragDrop_ = -1;
    dragMoved_ = false;
    hoverOther({-1 << 20, -1 << 20});
    repaint();
}

// ------------------------------------------------------------------------------------------- keyboard

void SongWindow::jump(int i) {
    // songStep, Enter: this block becomes the played block, its pattern the current pattern (the player takes it at
    // once, keeping the step).
    const int n = song().size();
    if (!n) return;
    i = std::clamp(i, 0, n - 1);
    songPos_ = i;
    // Special entry: no pattern to show; the player goes through a jump.
    if (const ymseq::SongEntry& e = song().entries[size_t(i)]; !e.special()) {
        const int pat = e.pat;
        m_.seq_.edit([pat](plugin::NonParamState& s) { s.seq.applied(pat); });
    }
    m_.host_.seqCommand(Host::SeqCommand::SongJump, i);
    refresh();
}

bool SongWindow::songKey(const gemui::KeyEvent& e) {
    // songKey: only when the window is the frontmost, without Ctrl or Alt.
    if (!isOpen() || e.mods.ctrl || e.mods.alt) return false;
    if (!parent() || gemui::FloatWindow::topmost(*parent()) != this) return false;
    const int n = song().size();
    // Letter of the key: its code when the host gives one, else the character typed, in capitals.
    const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
    const bool chr = e.key == Key::Character;
    auto sel = [this] {
        selectOnly(cur_);
        seenCur_ = -1;  // a key brings the cursor into view, even where it already was
    };
    auto move = [&](int d) {
        cur_ = n ? mod(cur_ + d, n) : 0;
        sel();
        refresh();
    };
    if (e.key == Key::Right) {
        move(1);
        return true;
    }
    if (e.key == Key::Left) {
        move(-1);
        return true;
    }
    // Up and Down: the entry of the row above or below; Page Up and Page Down: kRows rows.
    if (e.key == Key::Up || e.key == Key::Down || e.key == Key::PageUp || e.key == Key::PageDown) {
        if (n == 0) return true;
        const int rows = e.key == Key::PageUp || e.key == Key::PageDown ? kRows : 1;
        const int d = (e.key == Key::Up || e.key == Key::PageUp ? -1 : 1) * rows * std::max(1, cols_);
        cur_ = std::clamp(cur_ + d, 0, n - 1);
        sel();
        refresh();
        return true;
    }
    if (e.key == Key::Home) {
        cur_ = 0;
        sel();
        refresh();
        return true;
    }
    if (e.key == Key::End) {
        cur_ = std::max(0, n - 1);
        sel();
        refresh();
        return true;
    }
    if (e.key == Key::Insert || (chr && c == 'A')) {  // the current pattern after the cursor
        const int pat = m_.extras_.seq.current;
        int at = 0;
        edit([&](ymseq::Song& s) { at = s.insertAfter(n ? cur_ : -1, pat); });
        cur_ = at;
        sel();
        refresh();
        return true;
    }
    if (e.key == Key::Delete || e.key == Key::Backspace) {
        if (!n) return true;
        const ymseq::SongSel S = sel_;
        int next = cur_;
        edit([&](ymseq::Song& s) { next = s.remove(S, cur_); });
        cur_ = next;
        sel_.clear();
        refresh();
        return true;
    }
    if (chr && c == 'D') {  // duplicate
        if (!n) return true;
        int next = cur_;
        edit([&](ymseq::Song& s) { next = s.duplicateAt(cur_); });
        cur_ = next;
        sel();
        refresh();
        return true;
    }
    // Keys = and - (Equal, Minus, and those of the numeric keypad), given by their character.
    if (chr && (e.ch == U'=' || e.ch == U'+')) {
        if (!n) return true;
        edit([this](ymseq::Song& s) { s.incRepeat(cur_); });
        return true;
    }
    if (chr && (e.ch == U'-' || e.ch == U'_')) {
        if (!n) return true;
        edit([this](ymseq::Song& s) { s.decRepeat(cur_); });
        return true;
    }
    if (chr && (c == 'X' || c == 'C')) {  // cut, copy: the selection, otherwise the block under the cursor
        if (!n) return true;
        ymseq::SongSel L = song().normalize(sel_);
        if (L.empty()) L = {cur_};
        ses().songClip = song().copy(L);
        m_.extras_.seq.clipCurves(*ses().songClip, L);
        if (c == 'X') {
            edit([&L](ymseq::Song& s) { s.erase(L); });
            cur_ = std::max(0, std::min(cur_, song().size() - 1));
            sel_.clear();
        }
        refresh();
        return true;
    }
    if (chr && c == 'V') {  // paste after the cursor
        if (!ses().songClip || ses().songClip->empty()) return true;
        const std::vector<ymseq::SongEntry> clip = *ses().songClip;
        ymseq::SongSel out;
        edit([&](ymseq::Song& s) { out = s.pasteAfter(n ? cur_ : -1, clip); });
        cur_ = out.empty() ? cur_ : out.front();
        sel();
        refresh();
        return true;
    }
    if (e.key == Key::Enter) {  // jump to this block
        if (!n) return true;
        jump(cur_);
        return true;
    }
    return false;
}

}  // namespace stym::pluginui
