// STYM2149 — pluginui: Arrange window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The Song as it is (ymseq::Song, no new format), drawn on a time line: the entries one after the other, each repeat a
// block as long as its pattern (a Rest or a Note-off as long as its steps, a Loop a mark between them). The changes go
// through the Song window's undo step (SongWindow::pushUndo) and the Piano Roll's edit().
#include "pluginui/ArrangeWindow.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <climits>
#include <cmath>
#include <memory>
#include <numeric>

#include "gemui/Language.h"
#include "gemui/Look.h"
#include "gemui/Menu.h"
#include "plugincore/Mapping.h"
#include "pluginui/IconData.h"
#include "pluginui/MainWindow.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

namespace {
// An edit after isolateReps: its undo step joins the one taken there; the skip is dropped when it is done,
// whether the edit took a step or not.
struct UndoMerge {
    SongWindow& song;
    ~UndoMerge() { song.skipUndoOnce(false); }
};
}  // namespace

using gemui::Button;
using gemui::Rect;
namespace colors = gemui::colors;

namespace {

// The transport of the Piano Roll and the Tracker (Indus, 15/11/2026 18:24; the Song window's small ones
// before): their big icons, Play, Rec and Loop 52 × 38 px, the start arrow 34 px wide.
void bigButton(Button& b, const gemui::Bitmap& icon, const char* tip) {
    b.setIcon(&icon);
    b.setPadding(7, 14);  // as SeqWindow's bigButton
    b.setMinWidth(34);
    b.setTip(tip);
}

constexpr gemui::Color kBlockFill{0xFFDDDDDD};
// The pattern blocks of the tracks a little lighter: grey in mono, the track's colour a quarter towards white.
constexpr gemui::Color kBlockLight{0xFFE6E6E6};
constexpr double kNotesLift = 0.25;
constexpr gemui::Color kRowRule{0xFFAAAAAA};
// The rule between two track rows (Indus, 16/11/2026 06:54): a darker grey in the Mono look; in the Color look, an
// engraved line, a dark one over a light one.
void trackRule(gemui::Painter& p, int x, int y, int w) {
    if (gemui::falconLook()) {
        p.fill({x, y, w, 1}, gemui::Color{0xFF333333});
        p.fill({x, y + 1, w, 1}, colors::kPaper);  // a white the Color look keeps white
    } else {
        p.fill({x, y, w, 1}, gemui::Color{0xFF808080});
    }
}

// The notes and lines a loop of its own plays again.
constexpr gemui::Color kPolyGrey{0xFF808080};

std::string patternLabel(int pat) { return std::string(1, ymseq::bankLetter(pat)) + std::to_string(pat % 8 + 1); }

// The pattern of an entry, within the bank (a file may carry a number past it).
int entryPattern(const ymseq::SongEntry& e) { return std::clamp(e.pat, 0, ymseq::kPatterns - 1); }

// The last character of a UTF-8 text taken off, whole (an accented letter is two bytes).
void popChar(std::string& s) {
    while (!s.empty() && (uint8_t(s.back()) & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}

}  // namespace

// ------------------------------------------------------------------------------------------- window

// Builds the controls, then takes back the size (arrangeSize), the zoom (arrangeZoom) and the row height (arrangeRows)
// kept in the preferences.
ArrangeWindow::ArrangeWindow(MainWindow& main) : m_(main) {
    build();
    place({double(kX), double(kY), double(kW), double(kH)});
    if (const auto size = sizePreference(m_.host_, "arrangeSize", 'x')) {
        userW_ = std::clamp(size->first, int(kW), kPrefSizeMax);
        userH_ = std::clamp(size->second, int(kH), kPrefSizeMax);
    }
    zoom_ = std::clamp(std::atoi(m_.host_.preference("arrangeZoom", std::to_string(kZoomDefault)).c_str()), 0, kZoomCount - 1);
    rowSize_ = std::clamp(std::atoi(m_.host_.preference("arrangeRows", "1").c_str()), 0, kRowSizes - 1);
    setResizable(true);
    setEdgeBars(kBarW);
    onResize = [this](int w, int h) {
        userW_ = std::max(int(kW), w);
        userH_ = std::max(int(kH), h);
        m_.host_.setPreference("arrangeSize", std::to_string(userW_) + "x" + std::to_string(userH_));
        layout();
    };
    onClose = [this] {
        map_.grab_ = -1;  // nothing held once closed (review 27/11/2026, Q2)
        barHeld_ = false;
        m_.syncWindowButtons();
    };
}

// Creates the transport (Play, Rec, Loop, start: the Piano Roll's), the zoom and Fit buttons, the buttons that open the
// Piano Roll, the Tracker and the Song window, the position label, the view and the scroll bars, and wires them.
void ArrangeWindow::build() {
    setTitle("SEQUENCER");  // « ARRANGE » renamed (Indus, 14/11/2026 14:02)
    for (Button* b : {&play_, &pause_, &rec_, &loop_, &start_}) add(*b);
    bigButton(play_, icons::kBigPlay, "Play");
    bigButton(pause_, icons::kBigPause, "Pause: the notes cut, the position kept; Pause or Play goes on");
    bigButton(rec_, icons::kBigRec, "Record while playing");
    rec_.setIconColor(colors::kRecord);  // red in the Color look
    bigButton(loop_, icons::kBigLoop, "Loop");
    bigButton(start_, icons::kBigStart, "Play from start");
    play_.onClick = [this] { m_.seq_.playKey(true, 0, false); };  // the Song, as the Song window's Play
    pause_.onClick = [this] { m_.seq_.togglePause(); };
    rec_.onClick = [this] { m_.seq_.toggleRecord(); };
    loop_.onClick = [this] { m_.seq_.toggleLoop(); };
    start_.onClick = [this] { m_.seq_.restartSong(); };  // the Song from its first entry
    add(fromSel_);  // Loop from
    fromSel_.setPopup(true);
    fromSel_.setTip(SeqWindow::kLoopFromTip);
    fromSel_.onClick = [this] { m_.seq_.loopFromMenu(fromSel_); };
    add(labZoom_);
    for (Button* b : {&zoomOut_, &zoomIn_}) {
        b->setMinWidth(24);
        add(*b);
    }
    zoomOut_.setTip("Fewer pixels per bar: more of the Song shown (also Ctrl+wheel)");
    zoomIn_.setTip("More pixels per bar: the blocks wider (also Ctrl+wheel)");
    zoomOut_.onClick = [this] { setZoom(zoom_ - 1); };
    zoomIn_.onClick = [this] { setZoom(zoom_ + 1); };
    add(fit_);
    fit_.setTip("The whole Song in the window, and every track when they fit");
    fit_.onClick = [this] { fitSong(); };
    // The tools of the track rows (Indus, 25/11/2026 09:17), as the Piano Roll's buttons.
    const std::pair<Button*, const gemui::Bitmap*> tools[] = {{&toolSel_, &icons::kToolSelect.bitmap()},
                                                             {&toolDraw_, &icons::kToolDraw.bitmap()},
                                                             {&toolErase_, &icons::kToolErase.bitmap()}};
    for (const auto& [b, icon] : tools) {
        b->setIcon(icon);
        b->setPadding(5, 8);
        b->setMinWidth(30);
        add(*b);
    }
    toolSel_.setTip("Select: click a cell (Shift: a rectangle, Ctrl: one more); drag a cell onto another to copy it");
    toolDraw_.setTip("Draw: the current pattern painted on the cells of a track. Right click: choose the pattern");
    toolErase_.setTip("Erase: the cells of a track made silent");
    toolSel_.onClick = [this] { setTool(Tool::Select); };
    toolDraw_.onClick = [this] { setTool(Tool::Draw); };
    toolErase_.onClick = [this] { setTool(Tool::Erase); };
    toolDraw_.onContext = [this](gemui::Point) {  // the patterns created, the current one marked
        using gemui::MenuItem;
        std::vector<MenuItem> list;
        const ymseq::Project& p = m_.extras_.seq;
        for (int k = 0; k < ymseq::kPatterns; ++k) {
            if (!p.used.test(size_t(k))) continue;
            MenuItem m;
            m.label = patternLabel(k);
            m.raw = true;
            m.checkable = true;
            m.marked = k == drawPattern();
            // The tool's own pattern (review 25/11/2026, S-5): while the Song plays, the Song's next entry
            // stays queued, the pattern made current only when stopped.
            m.pick = [this, k] {
                drawPattern_ = k;
                if (!(m_.seq_.playing() && m_.extras_.global.songMode) && k != m_.extras_.seq.current)
                    m_.seq_.selectPattern(k);
                setTool(Tool::Draw);
            };
            list.push_back(std::move(m));
        }
        const Rect b = toolDraw_.bounds();
        gemui::MenuList::open(m_.desk_, std::move(list), -1, {double(b.x), double(b.y), double(b.w), double(b.h)}, false,
                              true);
    };
    // The magnetic grid: Bar, Beat or Step.
    add(snap_);
    snap_.setTip("Snap: the grid the cursor, the cuts and the curves' points snap to");
    snap_.onClick = [this] {
        using gemui::MenuItem;
        std::vector<MenuItem> list;
        static const char* names[] = {"Bar", "Beat", "Step"};
        for (int k = 0; k < 3; ++k) {
            MenuItem m;
            m.label = names[k];
            m.checkable = true;
            m.marked = int(snap()) == k;
            m.pick = [this, k] { setSnap(Snap(k)); };
            list.push_back(std::move(m));
        }
        const Rect b = snap_.bounds();
        gemui::MenuList::open(m_.desk_, std::move(list), -1, {double(b.x), double(b.y), double(b.w), double(b.h)}, false);
    };
    for (Button* b : {&pianoRoll_, &tracker_, &song_}) add(*b);
    pianoRoll_.setTip("Open the selected block in the Piano Roll");
    tracker_.setTip("Open the selected block in the Tracker");
    song_.setTip("Open the Song window: add, repeat and delete the entries");
    pianoRoll_.onClick = [this] {
        if (sel_ >= 0) openItem(sel_, m_.cur_);
        else m_.seq_.show();
    };
    tracker_.onClick = [this] {
        if (sel_ >= 0) selectItem(sel_, m_.cur_);
        m_.tracker_.show();
    };
    song_.onClick = [this] { m_.openSong(); };
    // The toolbar (Indus, 26/11/2026 04:20-05:37): Split and Consolidate, then the blocks' menu on the
    // selection; each action refreshes the window.
    {
        using T = ToolBar::Tool;
        std::vector<std::vector<T>> groups;
        groups.push_back({T{&icons::kTbNewPattern.bitmap(), "",
                            "New pattern: an empty pattern after the selected entry (at the end without one), made the "
                            "current one",
                            [this] { return newPatternTool(); }}});
        groups.push_back({T{&icons::kToolSplit.bitmap(), "", "Split the block at the play head or the cursor: Shift+Ctrl+E",
                            [this] {
                                gemui::MenuItem m;
                                if (items().empty()) {
                                    m.disabled = true;
                                    m.why = "The Song is empty";
                                } else m.pick = [this] { splitAtCursor(); };
                                return m;
                            }},
                          T{&icons::kTbConsolidate.bitmap(), "",
                            "Consolidate the selected blocks into one pattern: Shift+Ctrl+J", [this] {
                                gemui::MenuItem m;
                                if (items().empty()) {
                                    m.disabled = true;
                                    m.why = "The Song is empty";
                                } else m.pick = [this] { consolidateSelection(); };
                                return m;
                            }}});
        for (auto& g : m_.song_.entryToolGroups(false)) groups.push_back(std::move(g));
        for (auto& g : groups)
            for (T& t : g)
                // A repeat selected alone: made an entry of its own first, the action built again on it.
                // Cells selected: cellsTool.
                t.item = [this, g = std::move(t.item)] {
                    const std::function<gemui::MenuItem()> f = [this, g] { return cellsTool(g); };
                    gemui::MenuItem m = f();
                    // A copy changes nothing in the Song: the repeat alone kept as one repeat in the clipboard.
                    const bool copy = m.label.rfind("Copy", 0) == 0;
                    if (m.pick) m.pick = [this, f, copy, p = std::move(m.pick)] {
                        if (oneRep_.empty() || copy) {
                            p();
                            if (copy && cells_.empty()) oneRepClip(m_.extras_.seq.song.normalize(m_.song_.selection()));
                        } else {
                            const UndoMerge merge{m_.song_};
                            isolateReps();
                            if (const gemui::MenuItem again = f(); again.pick) again.pick();
                        }
                        refresh();
                    };
                    for (size_t k = 0; k < m.sub.size(); ++k)
                        if (m.sub[k].pick) m.sub[k].pick = [this, f, k, p = std::move(m.sub[k].pick)] {
                            if (oneRep_.empty()) {
                                p();
                            } else {
                                const UndoMerge merge{m_.song_};
                                isolateReps();
                                if (const gemui::MenuItem again = f(); k < again.sub.size() && again.sub[k].pick)
                                    again.sub[k].pick();
                            }
                            refresh();
                        };
                    return m;
                };
        toolbar_.setGroups(std::move(groups));
    }
    toolbar_.popup = [this](gemui::Widget& anchor, std::vector<gemui::MenuItem> items) {
        m_.popup(anchor, std::move(items), -1);
    };
    // The Song window's actions built once for all the buttons; on the cells' entries when cells are selected
    // (not once per button).
    toolbar_.beforeRefresh = [this] {
        if (cells_.empty()) return m_.song_.beginTools();
        ymseq::SongSel es;
        for (const Cell& c : cells_) es.push_back(c.first);
        es = m_.extras_.seq.song.normalize(es);
        std::swap(m_.song_.sel_, es);
        m_.song_.beginTools();
        std::swap(m_.song_.sel_, es);
    };
    toolbar_.afterRefresh = [this] { m_.song_.endTools(); };
    toolbarBtn_.setCheckLook(true);
    labToolbar_.bind(toolbarBtn_);
    toolbarBtn_.setTip("Toolbar: a row of buttons for the actions of the blocks' menu");
    toolbarBtn_.onClick = [this] {
        m_.host_.setPreference("arrangeToolbar", toolbarShown() ? "0" : "1");
        refresh();
    };
    add(pos_);
    add(pos2_);
    pos_.setPx(12);
    sep_.setId("arrSep");
    add(sep_);
    add(view_);
    view_.setId("arrView");
    vbar_.setId("arrTracks");
    hbar_.setId("arrBars");
    hbar_.setHorizontal(true);
    vbar_.setTip("The tracks shown");
    hbar_.setTip("The bars shown");
    add(vbar_);
    add(hbar_);
    add(toolbar_);
    add(labToolbar_);  // over the corner of the view, under « Markers »
    add(toolbarBtn_);
    // The overview: its band above the time line, its box on the Song line of the headers' column.
    overviewBtn_.setCheckLook(true);
    labOverview_.bind(overviewBtn_);
    overviewBtn_.setId("arrOverview");
    overviewBtn_.setTip("Overview: the whole Song above the time line");
    overviewBtn_.onClick = [this] {
        m_.host_.setPreference("arrangeOverview", overviewShown() ? "0" : "1");
        refresh();
    };
    map_.setId("arrMap");
    add(map_);
    add(labOverview_);
    add(overviewBtn_);
    // The vertical bar: the first track at the top (the bar's maximum at the top).
    vbar_.onChange = [this](double v) { scrollTracks(int(std::lround(vbar_.max() - v))); };
    hbar_.onChange = [this](double v) {
        if (playing_) followHeld_ = true;  // moved by hand while playing: it stays
        scrollBars(int(std::lround(v)));
    };
    hbar_.onGestureStart = [this] { barHeld_ = true; };
    hbar_.onGestureEnd = [this] { barHeld_ = false; };
}

// Opens it in front, laid out and read again.
void ArrangeWindow::show() {
    open();
    layout();
    refresh();
    m_.syncWindowButtons();
}

bool ArrangeWindow::toolbarShown() const { return m_.host_.prefOn("arrangeToolbar", false); }
bool ArrangeWindow::overviewShown() const { return m_.host_.preference("arrangeOverview", "1") == "1"; }

int ArrangeWindow::voices() const noexcept { return std::clamp(m_.voices(), 1, ymseq::kTracks); }
int ArrangeWindow::barSteps() const { return std::max(1, m_.seq_.barSteps()); }
int ArrangeWindow::beatSteps() const { return std::max(1, m_.seq_.beatSteps()); }
bool ArrangeWindow::tkShown() const { return m_.extras_.global.timing == ymengine::SeqTiming::Ticks; }
int ArrangeWindow::tracksTop() const {
    return ArrangeView::kRulerH + ArrangeView::kSongH + ArrangeView::kTempoH + (tkShown() ? ArrangeView::kTkH : 0);
}

// Places the controls for the size asked (within the desktop): the button row, then the view with the scroll bars on
// the window's right and bottom edges.
void ArrangeWindow::layout() {
    const gemui::Desktop& d = m_.desktop();
    const int w = std::max(int(kW), std::min(userW_, d.width()));
    const int h = std::max(int(kH), std::min(userH_, d.height() - d.workTop()));
    if (bounds().h != h || bounds().w != w) {
        const int top = std::max(d.workTop(), std::min(bounds().y, d.height() - h));
        const int leftX = std::max(0, std::min(bounds().x, d.width() - w));
        setBox({double(leftX), double(top), double(w), double(h)});
        titleBar().setBounds({leftX + kInset, top + kInset, w - 2 * kInset, gemui::TitleBar::kHeight});
    }
    placeSizeBox();
    const gemui::Point o = contentOrigin();
    const int W = bounds().w - 2 * kInset - kBarW;
    int x = o.x + 8;
    const int y = o.y + 8, rowH = 38;  // the height of the big transport (24 before)
    auto put = [&](gemui::Widget& wd, int width, int hh, int gap) {
        wd.setBounds({x, y + (rowH - hh) / 2, width, hh});
        x += width + gap;
    };
    for (Button* b : {&play_, &pause_, &rec_, &loop_}) put(*b, 52, 38, 6);
    put(start_, 34, 38, 6);
    put(fromSel_, int(std::ceil(SeqWindow::loopFromWidth())), int(fromSel_.naturalHeight()), 6);
    x += 10;
    put(labZoom_, int(std::ceil(labZoom_.naturalWidth())), 16, 6);
    put(zoomOut_, int(zoomOut_.naturalWidth()), int(zoomOut_.naturalHeight()), 4);
    put(zoomIn_, int(zoomIn_.naturalWidth()), int(zoomIn_.naturalHeight()), 4);
    put(fit_, int(fit_.naturalWidth()), int(fit_.naturalHeight()), 10);
    for (Button* b : {&toolSel_, &toolDraw_, &toolErase_})
        put(*b, 30, int(b->naturalHeight()), b == &toolErase_ ? 8 : 2);
    // As wide as its longest label, so that it does not move when the grid changes.
    // Its value alone (Bar, Beat, Step), the room left for the information text (Claude's choice PROPOSED).
    const int snapW = int(std::ceil(std::max({snap_.widthFor("Bar"), snap_.widthFor("Beat"), snap_.widthFor("Step")})));
    put(snap_, snapW, int(snap_.naturalHeight()), 10);
    for (Button* b : {&pianoRoll_, &tracker_, &song_})
        put(*b, int(b->naturalWidth()), int(b->naturalHeight()), b == &song_ ? 12 : 6);
    // Two lines: bar and beat, then BPM, TK and the time.
    const int pw = std::max(0, o.x + W - 8 - x);
    pos_.setBounds({x, y + rowH / 2 - 14, pw, 13});
    pos2_.setBounds({x, y + rowH / 2 + 1, pw, 13});
    pos_.setAlign(gemui::Label::Align::Right);
    pos2_.setAlign(gemui::Label::Align::Right);
    // The toolbar under the row.
    int ty = y + rowH + 8;
    toolbar_.setVisible(toolbarShown());
    if (toolbarShown()) ty += int(std::ceil(toolbar_.place(o.x + 8, ty - 2, W - 16))) + 6;
    sep_.setBounds({o.x, ty, W, 2});
    int vy = ty + 2;
    // The overview's band between the rule and the time line.
    map_.setVisible(overviewShown());
    if (!map_.visible()) map_.grab_ = -1;  // hidden while held (Q2)
    if (overviewShown()) {
        map_.setBounds({o.x, vy, W, ArrangeMap::kH});
        vy += ArrangeMap::kH;
    }
    view_.setBounds({o.x, vy, W, bounds().bottom() - kInset - kBarW - vy});
    // Toolbar and its box in the corner of the view, on the Bars line, at its right.
    {
        const int bw = int(std::ceil(toolbarBtn_.naturalWidth())), lw = int(std::ceil(labToolbar_.naturalWidth()));
        // Each box and its label centred in its line, inside its rules (Indus, 27/11/2026 09:47).
        // Toolbar on the line of « Bars », level with it (Indus, 27/11/2026 10:22).
        const int bh = std::min(int(toolbarBtn_.naturalHeight()), ArrangeView::kBarsH - 4);
        const int bx = o.x + ArrangeView::kHeadW - 8 - bw, by = vy + 2 + (ArrangeView::kBarsH - 2 - bh) / 2;
        toolbarBtn_.setBounds({bx, by, bw, bh});
        labToolbar_.setBounds({bx - 6 - lw, vy + 2, lw, 16});
        // Overview and its box under them, on the Song line.
        const int ow = int(std::ceil(overviewBtn_.naturalWidth())), olw = int(std::ceil(labOverview_.naturalWidth()));
        const int oh = std::min(int(overviewBtn_.naturalHeight()), ArrangeView::kSongH - 4);
        const int ox = o.x + ArrangeView::kHeadW - 8 - ow, oy = vy + ArrangeView::kRulerH + (ArrangeView::kSongH - oh) / 2;
        overviewBtn_.setBounds({ox, oy, ow, oh});
        labOverview_.setBounds({ox - 6 - olw, vy + ArrangeView::kRulerH + (ArrangeView::kSongH - 16) / 2, olw, 16});
    }
    vbar_.setBounds(edgeVBar());
    hbar_.setBounds(edgeHBar());
    refreshBars();
    repaint();
}

void ArrangeWindow::refresh() {
    if (!isOpen()) return;
    setTitle(m_.projectTitled("SEQUENCER", "", bounds().w));  // the project's title after it
    // The Song changed elsewhere (Song window, undo, a file): the selection follows its entry, as the Song window
    // keeps it, rather than the index of a block that may now be another entry's.
    if (!(m_.extras_.seq.song == seenSong_)) {
        const ymseq::Song before = std::move(seenSong_);
        seenSong_ = m_.extras_.seq.song;
        const auto sel = cells_;  // syncSelection keeps the cells
        syncSelection();
        cells_ = sel;
        // Review 25/11/2026, S-15: entries added or removed (an undo, the Song window), the cells' numbers
        // name other entries: none kept; otherwise those whose entry is no longer a pattern entry of the same pattern.
        if (before.size() != seenSong_.size()) {
            cells_.clear();
            anchor_ = {-1, -1};
        }
        std::erase_if(cells_, [&](const Cell& c) {
            if (c.first >= seenSong_.size() || c.first >= before.size()) return true;
            const ymseq::SongEntry &a = before.entries[size_t(c.first)], &b = seenSong_.entries[size_t(c.first)];
            return b.kind != ymseq::SongKind::Pattern || a.kind != b.kind || a.pat != b.pat;
        });
        // The repeats selected alone: only where the entry is still the same one with that repeat.
        if (before.size() != seenSong_.size()) oneRep_.clear();
        std::erase_if(oneRep_, [&](const auto& kv) {
            const auto [en, r] = kv;
            if (en < 0 || en >= seenSong_.size() || en >= before.size()) return true;
            const ymseq::SongEntry &a = before.entries[size_t(en)], &b = seenSong_.entries[size_t(en)];
            return b.kind != ymseq::SongKind::Pattern || a.pat != b.pat || r >= b.rep || b.rep <= 1;
        });
    }
    // A shorter Song, or another Song of the bank: the cursor stays inside it (71).
    cursorStep_ = std::clamp(cursorStep_, 0, std::max(0, songSteps() - 1));
    refreshTransport();
    toolbarBtn_.setOn(toolbarShown());
    overviewBtn_.setOn(overviewShown());
    layout();  // the desktop's size may have changed; the bars follow
    if (toolbarShown()) toolbar_.refresh();
    view_.repaint();
}

// The selected item follows the Song window's selection: its first entry, at the repeat selected before when it still
// exists.
void ArrangeWindow::syncSelection() {
    const auto all = items();
    const ymseq::SongSel& ss = m_.song_.selection();
    sel_ = -1;
    // A repeat selected alone stays so while its entry is selected (its column or one of its cells).
    std::erase_if(oneRep_, [&](const auto& kv) {
        if (std::find(ss.begin(), ss.end(), kv.first) != ss.end()) return false;
        return std::none_of(cells_.begin(), cells_.end(), [&](const Cell& c) { return c.first == kv.first; });
    });
    // Cells selected: the entry of the first one clicked.
    const int want = !ss.empty() ? ss.front() : !cells_.empty() ? anchor_.first : -1;
    if (want < 0) return;
    for (int i = 0; i < int(all.size()); ++i)
        if (all[size_t(i)].entry == want && (sel_ < 0 || all[size_t(i)].rep == selRep_)) {
            sel_ = i;
            if (all[size_t(i)].rep == selRep_) break;
        }
}

// Play, Rec and Loop follow the sequencer (Play disabled in Host sync), the zoom buttons their limits, the marks of the
// Song, Piano Roll and Tracker buttons; the position label shows the bar and beat played.
void ArrangeWindow::refreshTransport() {
    const bool host = m_.seqClock() == ymengine::SeqClock::Host;
    const bool held = m_.seq_.paused(), playing = m_.seq_.playing() && !held;  // paused: Play goes on
    play_.setIcon(playing ? &icons::kBigStop.bitmap() : &icons::kBigPlay.bitmap());
    play_.setOn(playing);
    play_.setEnabled(!host);
    play_.setTip(host      ? "Host sync: the host transport starts and stops the sequencer"
                 : held    ? "Play: go on from the pause"
                 : playing ? "Stop"
                           : "Play");
    pause_.setOn(held);
    pause_.setEnabled(m_.seq_.canPause());
    rec_.setOn(m_.host_.session().record);
    loop_.setOn(m_.extras_.global.loop);
    fromSel_.setText(m_.extras_.global.songFromStart ? "Start" : "Loop point");
    start_.setEnabled(!host);
    zoomOut_.setEnabled(zoom_ > 0);
    zoomIn_.setEnabled(zoom_ < kZoomCount - 1);
    // The small square of what is on (Indus, 15/11/2026 18:20,): Song while Song mode is
    // on or a Song is defined, Piano Roll and Tracker while the pattern plays.
    song_.setMarked(m_.extras_.global.songMode || !m_.seq_.proj().song.empty());
    pianoRoll_.setMarked(seqPlaying_);
    tracker_.setMarked(seqPlaying_);
    // Where the play head is, or the cursor when stopped.
    {
        std::string pt = posText();
        if (gemui::Font::width(pt, 12) > pos_.bounds().w) pt = posText(true);  // a long translation
        pos_.setText(std::move(pt));
    }
    // The second line in 6x6 when the 8x8 one does not fit beside the buttons of a translation.
    {
        std::string pt = posText2();
        pos2_.setFace(gemui::Font::width(pt, 12) > pos2_.bounds().w ? gemui::Face::kSmall : gemui::Face::kSystem);
        pos2_.setText(std::move(pt));
    }
    toolSel_.setOn(tool_ == Tool::Select);
    toolDraw_.setOn(tool_ == Tool::Draw);
    toolErase_.setOn(tool_ == Tool::Erase);
    static const char* snaps[] = {"Bar", "Beat", "Step"};
    snap_.setText(snaps[int(snap())]);
}

// The Song unrolled: each repeat of a pattern entry an item as long as its pattern, a Rest or Note-off as long as its
// steps, a Loop an item of no length. Expanded, each Loop followed by the passes it replays.
namespace {
std::vector<ArrangeWindow::LoopSpan> loopSpans(const ymseq::Song& song, const std::vector<ArrangeWindow::Item>& v) {
    std::vector<ArrangeWindow::LoopSpan> out;
    for (int i = 0; i < int(v.size()); ++i) {
        const ArrangeWindow::Item& it = v[size_t(i)];
        if (it.len != 0 || song.entries[size_t(it.entry)].kind != ymseq::SongKind::Loop) continue;
        const int t = song.loopTarget(it.entry);  // S1
        if (t < 0) continue;
        int from = -1, len = 0;
        for (const ArrangeWindow::Item& s : v)
            if (s.entry >= t && s.entry < it.entry) {
                if (from < 0) from = s.start;
                len += s.len;
            }
        if (len > 0) out.push_back({i, it.start, from, len, std::max(1, song.entries[size_t(it.entry)].rep)});
    }
    return out;
}
}  // namespace

const ArrangeWindow::Timeline& ArrangeWindow::timeline() const {
    const ymseq::Project& p = m_.extras_.seq;
    const ymseq::Song& song = p.song;
    const auto stepsOf = [&](const ymseq::SongEntry& e) {
        return e.kind == ymseq::SongKind::Pattern ? p.patterns[size_t(entryPattern(e))].steps : 0;
    };
    // The cache, compared in place: its patterns' lengths entry by entry, then the entries (optimisation review
    // 27/11/2026, OU10: a vector of the lengths was built for every look).
    if (timeline_ && timeline_->steps.size() == song.entries.size()) {
        bool same = true;
        for (size_t i = 0; i < song.entries.size() && same; ++i) same = timeline_->steps[i] == stepsOf(song.entries[i]);
        if (same && timeline_->entries == song.entries) {
            // The Loops shown expanded: the same, or the passes laid out again.
            bool openSame = true;
            for (size_t k = 0; k < timeline_->spans.size() && openSame; ++k)
                openSame = (timeline_->open[k] != 0) ==
                           loopOpen(timeline_->written[size_t(timeline_->spans[k].item)].entry);
            if (openSame) return *timeline_;
        }
    }
    std::vector<int> steps;
    steps.reserve(song.entries.size());
    for (const ymseq::SongEntry& e : song.entries) steps.push_back(stepsOf(e));
    Timeline t;
    t.entries = song.entries;
    t.steps = std::move(steps);
    std::vector<Item> v = itemsOf(p, song);
    t.spans = loopSpans(song, v);
    for (const LoopSpan& l : t.spans) t.open.push_back(loopOpen(v[size_t(l.item)].entry) ? 1 : 0);
    for (const LoopSpan& l : t.spans) {
        v[size_t(l.item)].passes = l.rep + 1;
        v[size_t(l.item)].from = l.from;
    }
    // Expanded: each Loop followed by the passes it replays, the items after it moved on.
    std::vector<Item>& out = t.played;
    out.reserve(v.size() * 2);
    int shift = 0;
    size_t next = 0;  // the next Loop of spans
    for (int i = 0; i < int(v.size()); ++i) {
        Item c = v[size_t(i)];
        c.start += shift;
        if (next < t.spans.size() && t.spans[next].item == i && !t.open[next]) {  // folded: its bracket
            c.from = t.spans[next++].from + shift;
            out.push_back(c);
            continue;
        }
        if (next < t.spans.size() && t.spans[next].item == i) {
            const LoopSpan& l = t.spans[next++];
            c.from = l.from + shift;  // no Loop inside its section: moved on as much as the Loop
            out.push_back(c);
            int at = c.start;
            for (int pass = 1; pass <= l.rep; ++pass)
                for (const Item& s : v)
                    if (s.len > 0 && s.start >= l.from && s.start < l.at) {
                        Item g = s;
                        g.start = at;
                        g.pass = pass;
                        g.passes = l.rep + 1;
                        out.push_back(g);
                        at += s.len;
                    }
            shift += l.len * l.rep;
            continue;
        }
        out.push_back(c);
    }
    t.written = std::move(v);
    timeline_ = std::move(t);
    return *timeline_;
}

const std::vector<ArrangeWindow::Item>& ArrangeWindow::items() const {
    const Timeline& t = timeline();
    return t.spans.empty() ? t.written : t.played;
}

bool ArrangeWindow::expanded() const { return m_.host_.prefOn("arrangeExpand", false); }

void ArrangeWindow::setExpanded(bool on) {
    if (on == expanded() && loopFlip_.empty()) return;
    // The cursor stays on its place of the Song (a pass replayed: the same place on the first).
    const int written = int(writtenStep(cursorStep_));
    m_.host_.setPreference("arrangeExpand", on ? "1" : "0");
    loopFlip_.clear();  // every Loop as the button says
    cursorStep_ = shownStep(written);
    syncSelection();  // the items' numbers change
    refresh();
}

int ArrangeWindow::playedStep(int written) const {
    int add = 0;
    for (const LoopSpan& l : timeline().spans)
        if (written >= l.at) add += l.len * l.rep;
    return written + add;
}

int ArrangeWindow::shownStep(int written) const {
    const Timeline& t = timeline();
    int add = 0;
    for (size_t k = 0; k < t.spans.size(); ++k)
        if (t.open[k] && written >= t.spans[k].at) add += t.spans[k].len * t.spans[k].rep;
    return written + add;
}

int ArrangeWindow::playedOfShown(int shown) const {
    const Timeline& t = timeline();
    int extra = 0, shift = 0;
    for (size_t k = 0; k < t.spans.size(); ++k) {
        const LoopSpan& l = t.spans[k];
        if (shown - shift < l.at) break;
        if (t.open[k]) shift += l.len * l.rep;
        else extra += l.len * l.rep;
    }
    return shown + extra;
}

// The tags of the Loops in the Markers strip, as ArrangeView::paint draws them: « x2 » at the end of a folded Loop's
// bracket, « »2/2 » at the start of each pass of an expanded one (that pass's Loop: the Loop item before it).
int ArrangeWindow::loopTagAt(gemui::Point p) const {
    const Rect r = view_.bounds();
    const int y = r.y + ArrangeView::kRulerH - 4;
    if (p.y < y - 13 || p.y >= y - 1 || p.x < r.x + ArrangeView::kHeadW) return -1;
    const std::vector<Item>& all = items();
    int loop = -1;  // the last Loop item met
    for (size_t k = 0; k < all.size(); ++k) {
        const Item& it = all[k];
        if (it.len == 0 && it.passes > 0) loop = it.entry;
        if (it.len == 0 && it.passes > 0 && !loopOpen(it.entry)) {
            const int x1 = stepX(it.start) - 1;
            const int tw = int(gemui::Font::width("x" + std::to_string(it.passes), 12)) + 4;
            if (p.x >= x1 - 1 - tw && p.x < x1 - 1) return it.entry;
        } else if (it.pass > 0 && (k == 0 || all[k - 1].pass != it.pass) && loop >= 0) {
            const int x = stepX(it.start);
            const std::string tag = "\u00bb" + std::to_string(it.pass + 1) + "/" + std::to_string(it.passes);
            const int tw = int(gemui::Font::width(tag, 12)) + 4;
            if (p.x >= x && p.x < x + tw) return loop;
        }
    }
    return -1;
}

// The Loops turned are kept by their rank among the Song's Loops, with the Song and its number of Loops at that time
// (review 04/12/2026, C1): an entry added or removed before a Loop keeps its turn; a Loop added or removed,
// or another Song, puts every Loop back as the button says.
int ArrangeWindow::loopRank(int entry) const {
    const ymseq::Song& s = m_.extras_.seq.song;
    if (entry < 0 || entry >= s.size() || s.entries[size_t(entry)].kind != ymseq::SongKind::Loop) return -1;
    int rank = 0;
    for (int k = 0; k < entry; ++k) rank += s.entries[size_t(k)].kind == ymseq::SongKind::Loop ? 1 : 0;
    return rank;
}

int ArrangeWindow::songLoops() const {
    int n = 0;
    for (const ymseq::SongEntry& e : m_.extras_.seq.song.entries) n += e.kind == ymseq::SongKind::Loop ? 1 : 0;
    return n;
}

bool ArrangeWindow::flipsLive() const {
    return flipSong_ == m_.extras_.seq.songIndex && flipLoops_ == songLoops();
}

bool ArrangeWindow::loopOpen(int entry) const {
    const int rank = loopRank(entry);
    return expanded() != (rank >= 0 && flipsLive() && std::binary_search(loopFlip_.begin(), loopFlip_.end(), rank));
}

void ArrangeWindow::toggleLoop(int entry) {
    const int rank = loopRank(entry);
    if (rank < 0) return;
    const int written = int(writtenStep(cursorStep_));
    if (!flipsLive()) {
        loopFlip_.clear();
        flipSong_ = m_.extras_.seq.songIndex;
        flipLoops_ = songLoops();
    }
    const auto it = std::lower_bound(loopFlip_.begin(), loopFlip_.end(), rank);
    if (it != loopFlip_.end() && *it == rank) loopFlip_.erase(it);
    else loopFlip_.insert(it, rank);
    cursorStep_ = shownStep(written);
    syncSelection();  // the items' numbers change
    refresh();
}

double ArrangeWindow::writtenStep(double shown, int* pass) const {
    if (pass) *pass = 0;
    const Timeline& t = timeline();
    int shift = 0;
    for (size_t k = 0; k < t.spans.size(); ++k) {
        const LoopSpan& l = t.spans[k];
        if (!t.open[k]) continue;  // folded: no pass on the time line
        if (shown < l.at + shift) break;
        const double in = shown - (l.at + shift);  // into the passes replayed after this Loop
        if (in < double(l.len) * l.rep) {
            const int k = int(in / l.len);
            if (pass) *pass = k + 1;
            return l.from + (in - double(k) * l.len);
        }
        shift += l.len * l.rep;
    }
    return shown - shift;
}

std::vector<ArrangeWindow::Item> ArrangeWindow::itemsOf(const ymseq::Project& p, const ymseq::Song& song) {
    std::vector<Item> out;
    int at = 0;
    for (int i = 0; i < song.size(); ++i) {
        const ymseq::SongEntry& e = song.entries[size_t(i)];
        switch (e.kind) {
        case ymseq::SongKind::Pattern: {
            const int len = std::max(1, p.patterns[size_t(entryPattern(e))].steps);
            for (int r = 0; r < std::max(1, e.rep); ++r) {
                out.push_back({i, r, at, len, true});
                at += len;
            }
            break;
        }
        case ymseq::SongKind::Loop: out.push_back({i, 0, at, 0, false}); break;
        default:  // Rest, Note-off: their steps, repeated like the engine does (50)
            for (int r = 0; r < std::max(1, e.rep); ++r) {
                out.push_back({i, r, at, std::max(1, e.arg), false});
                at += std::max(1, e.arg);
            }
            break;
        }
    }
    return out;
}

int ArrangeWindow::songSteps() const {
    const auto& all = items();
    return all.empty() ? 0 : all.back().start + all.back().len;
}

int ArrangeWindow::rowsShown() const {
    return std::max(1, (view_.bounds().h - tracksTop()) / rowH());
}

int ArrangeWindow::barsShown() const {
    return std::max(1, (view_.bounds().w - ArrangeView::kHeadW) / kZooms[size_t(zoom_)]);
}

// Range and page of the horizontal bar (bars of the Song, one more at the end), and of the vertical one (tracks and
// lanes).
void ArrangeWindow::refreshBars() {
    const int bars = (songSteps() + barSteps() - 1) / barSteps();
    const int lastBar = std::max(0, bars + 1 - barsShown());
    firstBar_ = std::clamp(firstBar_, 0, lastBar);
    hbar_.setRange(0, std::max(1, lastBar), 1);
    hbar_.setPage(barsShown(), barsShown());
    hbar_.setValue(firstBar_);
    hbar_.setEnabled(lastBar > 0);
    const int lastTrack = std::max(0, int(rows().size()) - rowsShown());
    firstTrack_ = std::clamp(firstTrack_, 0, lastTrack);
    vbar_.setRange(0, std::max(1, lastTrack), 1);
    vbar_.setPage(rowsShown(), rowsShown());
    vbar_.setValue(vbar_.max() - firstTrack_);
    vbar_.setEnabled(lastTrack > 0);
}

int ArrangeWindow::rowH() const noexcept { return kRowHeights[size_t(rowSize_)]; }

void ArrangeWindow::setRowSize(int k) {
    // The tracks' height (Indus, 15/11/2026 18:22, Ctrl+Shift+wheel): 20 to 160 px, a preference.
    k = std::clamp(k, 0, kRowSizes - 1);
    if (k == rowSize_) return;
    rowSize_ = k;
    m_.host_.setPreference("arrangeRows", std::to_string(k));
    refreshBars();
    view_.repaint();
}

void ArrangeWindow::setZoom(int z) {
    z = std::clamp(z, 0, kZoomCount - 1);
    if (z == zoom_) return;
    zoom_ = z;
    m_.host_.setPreference("arrangeZoom", std::to_string(z));
    refresh();
}

// Scrolling to a first bar or a first track, kept within the Song and the rows; repaints when it moved.
void ArrangeWindow::scrollBars(int bar) {
    const int before = firstBar_;
    firstBar_ = bar;
    refreshBars();
    if (firstBar_ != before) {
        view_.repaint();
        if (map_.visible()) map_.repaint();  // its frame
    }
}

void ArrangeWindow::scrollTracks(int track) {
    const int before = firstTrack_;
    firstTrack_ = track;
    refreshBars();
    if (firstTrack_ != before) view_.repaint();
}

// The Song entries by the tracks the pads of a grid controller cover in front (Indus, 12/12/2026 09:53): from
// the first item of its first entry to the end of its last entry's (their repeats too), from its first track's row to
// its last one's bottom; the passes a Back replays as the grid's columns, in the view as played.
namespace {
struct FrameSpan {
    int x0 = INT_MAX, x1 = INT_MIN, start = INT_MAX, rowFirst = INT_MAX, rowLast = INT_MIN;
};
}  // namespace

static FrameSpan frameSpan(const ArrangeWindow& w, const SessionWindow::SeqFrame& f,
                           const std::vector<ArrangeWindow::Item>& all,
                           const std::vector<SessionWindow::SeqCol>& cols) {
    FrameSpan s;
    // The columns of the grid, the passes a Back replays among them: an entry whose Loop is expanded has an
    // item per pass, matched pass by pass; folded, its one item stands for all its passes. Each Loop as it is shown,
    // not as the button says (Indus, 13/12/2026 21:20, one Loop expanded alone made the frame 10 entries wide
    // instead of 8).
    const auto first = cols.begin() + std::clamp(f.row0, 0, int(cols.size())),
               last = cols.begin() + std::clamp(f.row0 + f.rows, 0, int(cols.size()));
    std::vector<char> replayed;  // by entry: an item of a pass replayed shown
    for (const ArrangeWindow::Item& it : all)
        if (it.pass > 0 && it.entry >= 0) {
            if (size_t(it.entry) >= replayed.size()) replayed.resize(size_t(it.entry) + 1, 0);
            replayed[size_t(it.entry)] = 1;
        }
    const auto unrolled = [&](int e) { return e >= 0 && size_t(e) < replayed.size() && replayed[size_t(e)]; };
    for (const ArrangeWindow::Item& it : all) {
        if (it.len == 0 || std::none_of(first, last, [&](const SessionWindow::SeqCol& c) {
                return c.entry == it.entry && (c.pass == it.pass || !unrolled(it.entry));
            }))
            continue;
        s.start = std::min(s.start, it.start);
        s.x0 = std::min(s.x0, w.stepX(it.start));
        s.x1 = std::max(s.x1, w.stepX(it.start + it.len));
    }
    for (int t = f.col0; t < f.col0 + f.cols; ++t)
        if (const int k = w.rowOf(t, -1); k >= 0) {
            s.rowFirst = std::min(s.rowFirst, k);
            s.rowLast = std::max(s.rowLast, k);
        }
    return s;
}

Rect ArrangeWindow::ctrlFrameRect() const {
    const SessionWindow::SeqFrame& f = m_.sessionWindow().seqFrame();
    if (!f.sequencer) return {};
    const FrameSpan s = frameSpan(*this, f, items(), m_.sessionWindow().seqCols());
    if (s.x0 >= s.x1 || s.rowFirst > s.rowLast) return {};
    const int y0 = view_.bounds().y + tracksTop() + (s.rowFirst - firstTrack_) * rowH();
    return {s.x0, y0, s.x1 - s.x0, (s.rowLast - s.rowFirst + 1) * rowH()};
}

void ArrangeWindow::showCtrlFrame() {
    const SessionWindow::SeqFrame& f = m_.sessionWindow().seqFrame();
    if (!f.sequencer || !isOpen()) return;
    const FrameSpan s = frameSpan(*this, f, items(), m_.sessionWindow().seqCols());
    if (s.x0 >= s.x1 || s.rowFirst > s.rowLast) return;
    const Rect v = view_.bounds();
    if (s.x0 < v.x + ArrangeView::kHeadW || s.x1 > v.right()) scrollBars(s.start / std::max(1, barSteps()));
    if (s.rowFirst < firstTrack_) scrollTracks(s.rowFirst);
    else if (s.rowLast >= firstTrack_ + rowsShown()) scrollTracks(std::min(s.rowFirst, s.rowLast - rowsShown() + 1));
}

// Follows the sequencer at 30 Hz: the play head in Song mode (entry, repeat, step), the view scrolled to keep it in
// sight while playing, the VU meters, and the transport when playback starts or stops.
// As the Tracker's Song (Indus, 22/11/2026 15:31).
void ArrangeWindow::syncOpenButtons() {
    pianoRoll_.setOn(m_.seq_.isOpen());
    tracker_.setOn(m_.tracker_.isOpen());
    song_.setOn(m_.extras_.global.songMode);
}

void ArrangeWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    if (isOpen() && toolbarShown()) {
        // Compared in place, copied only when it changed (optimisation review, no set built 30 times a second).
        if (!toolKey_ || std::get<0>(*toolKey_) != cells_ || std::get<1>(*toolKey_) != oneRep_ ||
            std::get<2>(*toolKey_) != cellClip_.empty()) {
            toolKey_ = ToolKey{cells_, oneRep_, cellClip_.empty()};
            toolbar_.refresh();
        }
    }
    const auto& s = t.seq;
    const bool song = m_.extras_.global.songMode;
    const bool was = playing_;
    const int x0 = playX_;
    playing_ = s.playing && song;
    songPos_ = s.songPos;
    songRep_ = s.songRep;
    songPass_ = s.songPass;
    step_ = s.step;
    // The tempo and the ticks per line played, for the information text.
    const bool tempoMoved = s.bpm != playBpm_ || s.speed != playSpeed_;
    playBpm_ = s.bpm;
    playSpeed_ = s.speed;
    playX_ = -1;  // closed, then opened again at a stop: no old play head
    const int step0 = playStep_;
    playStep_ = -1;
    const bool seqWas = seqPlaying_;
    seqPlaying_ = s.playing;  // the pattern or the Song
    if (!isOpen()) {
        vu_.serial = t.serial;
        return;
    }
    // The information text once the play head is known (review 25/11/2026, S-7: before it, the cursor's).
    bool transport = seqWas != seqPlaying_ || (tempoMoved && playing_);
    // Stopped: the cursor where Play takes the Song up, the engine's resume point once it moved (a
    // Stop, the Song's end, an entry chosen elsewhere: S-6).
    const std::array<int, 3> resume{s.resumePos, s.resumeRep, s.resumeStep};
    if (!playing_ && song && resume != seenResume_) {
        seenResume_ = resume;
        int at = 0;
        if (s.resumePos >= 0)
            for (const Item& it : items())
                if (it.entry == s.resumePos && it.rep == std::max(0, s.resumeRep) && it.len > 0) {
                    at = it.start + std::clamp(s.resumeStep, 0, it.len - 1);
                    break;
                }
        if (at != cursorStep_) {
            repaintMapCursor(cursorStep_, at);  // the overview's cursor: its two strips alone (OP2)
            cursorStep_ = at;
            transport = true;
            view_.repaint();
        }
    }
    // Draw's pattern (S-5): the one current when the Song starts, kept while it plays; picked in its menu, kept after.
    if (playing_ && !was && drawPattern_ < 0) drawPattern_ = -2 - m_.extras_.seq.current;
    if (playing_ && !was) followHeld_ = false;  // Play: the view follows again
    // The tracks' VU meters (Indus, 15/11/2026 18:31): the heads' column repainted when one moved....
    // and when a fader moved elsewhere (the Mixer, the Session, a controller), for the volume sliders.
    bool levels = false;
    for (int k = 0; k < plugin::kTracks; ++k) {
        const int v = k < voices() ? m_.mix_.faderValue(k) : -1;
        if (v != shownLevel_[size_t(k)]) {
            shownLevel_[size_t(k)] = v;
            levels = true;
        }
    }
    if (vu_.update(t) || levels) {
        const Rect v = view_.bounds();
        view_.repaint({v.x, v.y + tracksTop(), ArrangeView::kHeadW, std::max(0, v.h - tracksTop())});
    }
    // The BPM and TK sliders: what they show changed elsewhere (the pattern sequencer, the Session, the host).
    if (const std::array<double, 2> rows{rowSliderValue(false) + (rowSliderLocked(false) ? 1000 : 0), rowSliderValue(true)};
        rows != shownRow_) {
        shownRow_ = rows;
        const Rect v = view_.bounds();
        view_.repaint({v.x, v.y + ArrangeView::kRulerH + ArrangeView::kSongH, v.w, ArrangeView::kTempoH + ArrangeView::kTkH});
    }
    if (playing_ && step_ >= 0) {
        // Expanded, the pass played (one the time line has not, as the loop region makes: the first).
        const auto& all = items();
        if (const Item* on = playedItem(all)) {
            const Item& it = *on;
            {
                const int at = it.start + std::min(step_, it.len - 1);
                // The view follows the play head a page at a time; moved by hand, it waits for the head.
                const int bar = at / barSteps();
                const bool inView = bar >= firstBar_ && bar < firstBar_ + barsShown();
                // Not while the overview's frame or the scroll bar's thumb is held (review 27/11/2026, Q3).
                if (followHeld_ && inView && map_.grab_ < 0 && !barHeld_) followHeld_ = false;
                if (!followHeld_ && !inView) scrollBars(bar);
                playX_ = stepX(at);
                playStep_ = at;
            }
        }
    }
    if (!playing_ && was && drawPattern_ <= -2) drawPattern_ = -1;
    // The overview's play head: its old and new strips alone (optimisation review 27/11/2026, OU5); the
    // rest of the overview depends on the Song and the view, which repaint it whole when they change.
    // At Play and Stop, the whole of it: the cursor goes or comes back (review 27/11/2026, R2). Otherwise nothing
    // when the head stays on its pixels (OP1).
    if (map_.visible()) {
        if (was != playing_) {
            map_.repaint();
        } else if (step0 != playStep_) {
            const Rect h0 = step0 >= 0 ? map_.headStrip(step0) : Rect{}, h1 = map_.headStrip(playStep_);
            if (step0 < 0 || h0.x != h1.x) {
                if (step0 >= 0) map_.repaint(h0);
                if (playStep_ >= 0) map_.repaint(h1);
            }
        }
    }
    if (was != playing_) {
        refreshTransport();
        view_.repaint();
    } else if (x0 != playX_) {  // the play head moved: its old and new 2 px strips alone
        refreshTransport();
        const Rect v = view_.bounds();
        for (const int x : {x0, playX_})
            if (x >= 0) view_.repaint({x, v.y, 2, v.h});  // into the Bars ruler too
    } else if (transport) {
        refreshTransport();
    }
}

// Geometry of the time line: x of a step (zoom: pixels per bar, scrolled by firstBar_), the Song row's block of an
// item, a track's header, its VU meter, M and S, and its block.
// The button of the view as played, after « Bars ».
Rect ArrangeWindow::expandRect() const {
    const Rect r = view_.bounds();
    return {r.x + 56, r.y + 3, 15, 13};
}

int ArrangeWindow::stepX(int step) const {
    const Rect r = view_.bounds();
    return r.x + ArrangeView::kHeadW +
           int(std::floor((double(step) / barSteps() - firstBar_) * kZooms[size_t(zoom_)]));
}

Rect ArrangeWindow::songBlock(int item) const {
    const auto& all = items();
    if (item < 0 || item >= int(all.size())) return {};
    return songBlockOf(all[size_t(item)]);
}

Rect ArrangeWindow::songBlockOf(const Item& it) const {
    const Rect r = view_.bounds();
    const int y = r.y + ArrangeView::kRulerH + 2;
    if (it.len == 0) return {stepX(it.start) - 3, y, 6, ArrangeView::kSongH - 4};  // a Loop: a mark
    const int x0 = stepX(it.start), x1 = stepX(it.start + it.len);
    return {x0 + 1, y, std::max(2, x1 - x0 - 2), ArrangeView::kSongH - 4};
}

Rect ArrangeWindow::headRect(int track) const {
    const Rect r = view_.bounds();
    if (track < 0 || track >= voices()) return {};
    const int row = rowOf(track, -1) - firstTrack_;
    if (row < 0 || row >= rowsShown()) return {};
    return {r.x, r.y + tracksTop() + row * rowH(), ArrangeView::kHeadW - 2,
            rowH() - 1};
}

// Its VU meter, left of M; none when the option Sequencer VU meters is off (Indus, 22/11/2026). As
// tall as the row, 2 px from its edges (Indus, 02/12/2026 01:46; as tall as M before).
Rect ArrangeWindow::vuRect(int track) const {
    const Rect m = muteRect(track, false);
    if (m.w <= 0 || !vuShown()) return {};
    const Rect h = headRect(track);
    return {m.x - 10, h.y + 2, 6, h.h - 4};
}

bool ArrangeWindow::vuShown() const { return m_.host_.preference("seqVu", "1") == "1"; }

bool ArrangeWindow::sliderShown() const { return m_.host_.preference("seqLevel", "1") == "1"; }

Rect ArrangeWindow::muteRect(int track, bool solo) const {
    const Rect h = headRect(track);
    if (h.w <= 0) return {};
    return {h.x + ArrangeView::kHeadW - 46 + (solo ? 21 : 0), h.y + (h.h - ArrangeView::kMuteW) / 2 - headLift(track),
            ArrangeView::kMuteW, ArrangeView::kMuteW};
}

// The volume slider's thickness follows the row's (Indus, 02/12/2026 01:48): 7 px in a row of 30, a fifth
// of the row, 24 px at most.
int ArrangeWindow::levelH(int track) const { return std::clamp((headRect(track).h + 1) / 5 + 1, 7, 24); }

// Without the slider, the name, M, S and the meter stay centred; with it, they go up by half its thickness.
int ArrangeWindow::headLift(int track) const {
    return sliderShown() && headRect(track).h >= 28 ? (levelH(track) + 1) / 2 : 0;
}

Rect ArrangeWindow::levelRect(int track) const {
    const Rect h = headRect(track);
    if (h.h < 28 || !sliderShown()) return {};
    const Rect v = vuRect(track);
    const int right = v.w > 0 ? v.x - 6 : muteRect(track, false).x - 6;  // up to M without the meter
    const int lh = levelH(track);
    return {h.x + 5, h.bottom() - lh - 1, right - (h.x + 5), lh};
}

// The BPM and TK sliders, after the row's name: 9 px thick in rows of 16.
Rect ArrangeWindow::rowSliderRect(bool tk) const {
    if (tk && !tkShown()) return {};
    const Rect r = view_.bounds();
    const int ty = r.y + ArrangeView::kRulerH + ArrangeView::kSongH + (tk ? ArrangeView::kTempoH : 0);
    return {r.x + 32, ty + 4, 92, (tk ? ArrangeView::kTkH : ArrangeView::kTempoH) - 7};
}

Rect ArrangeWindow::rowValueRect(bool tk) const {
    const Rect s = rowSliderRect(tk);
    if (s.w <= 0) return {};
    return {s.right() + 4, s.y - 3, view_.bounds().x + ArrangeView::kHeadW - 4 - (s.right() + 4), s.h + 5};
}

bool ArrangeWindow::rowSliderLocked(bool tk) const { return !tk && m_.seq_.tempoShown().locked; }

double ArrangeWindow::rowSliderValue(bool tk) const {
    return tk ? double(std::clamp<int>(m_.extras_.global.speed, 1, ymengine::kSpeedMax)) : m_.seq_.tempoShown().bpm;
}

// A whole tempo without its decimals (120), the others with two (120.50), as the pattern sequencer's field.
std::string ArrangeWindow::rowSliderText(bool tk) const {
    const double v = rowSliderValue(tk);
    if (tk || std::abs(v - std::round(v)) < 0.005) return std::to_string(std::lround(v));
    return gemui::formatDecimal("%.2f", v);
}

void ArrangeWindow::setRowSlider(bool tk, double value) {
    if (rowSliderLocked(tk)) return;
    if (tk) {
        const int v = std::clamp(int(std::lround(value)), 1, int(ymengine::kSpeedMax));
        if (v == int(m_.extras_.global.speed)) return;
        m_.seq_.edit([v](plugin::NonParamState& st) { st.global.speed = uint8_t(v); });
    } else {
        const plugin::ParamSpec& sp = plugin::paramSpec(plugin::paramIndex(plugin::Global::FreeTempo));
        const double v = std::clamp(std::round(value * 100) / 100, double(kRowBpmMin), std::min(double(kRowBpmMax), double(sp.max)));
        // In Ticks timing: the speed and the frames played that give it.
        if (!m_.seq_.ticksRun() && v == double(m_.pv(plugin::Global::FreeTempo))) return;
        m_.seq_.setTempo(v);
    }
    view_.repaint();
}

void ArrangeWindow::dragRowSlider(int x) {
    if (rowDrag_ < 0) return;
    const bool tk = rowDrag_ == 1;
    const Rect sr = rowSliderRect(tk);
    if (sr.w <= 0) return;
    setRowSlider(tk, levelSliderValue(sr, x, tk ? 1 : kRowBpmMin, tk ? int(ymengine::kSpeedMax) : kRowBpmMax));
}

Rect ArrangeWindow::trackBlock(int item, int track) const {
    const auto& all = items();
    if (item < 0 || item >= int(all.size())) return {};
    return trackBlockOf(all[size_t(item)], track);
}

Rect ArrangeWindow::trackBlockOf(const Item& it, int track) const { return trackBlockOf(it, track, headRect(track)); }

Rect ArrangeWindow::trackBlockOf(const Item& it, int track, const Rect& h) const {
    if (h.w <= 0 || !it.pattern) return {};
    const ymseq::Project& p = m_.extras_.seq;
    const ymseq::SongEntry& e = p.song.entries[size_t(it.entry)];
    const int tp = e.trackPattern(track);  // per-track variation: a silent track keeps its block
    // A pattern given to the track here keeps its block too, even without notes on it (Indus, 25/11/2026 09:12, point
    // 12, « la case reste définitivement vide »).
    if (tp != ymseq::kSongTrackMute && tp == e.pat) {
        const ymseq::Pattern& own = p.patterns[size_t(entryPattern(e))];
        const ymseq::Pattern& pat = p.patterns[size_t(std::clamp(tp, 0, ymseq::kPatterns - 1))];
        // A lane never written has no notes: not read through (optimisation review 27/11/2026, OU4).
        if (!pat.lanes[size_t(track)] || !pat.lane(track).hasNotes(own.steps)) return {};
    }
    const int x0 = stepX(it.start), x1 = stepX(it.start + it.len);
    return {x0 + 1, h.y + 2, std::max(2, x1 - x0 - 2), h.h - 4};
}

// The item under x on the time line, -1 outside.
int ArrangeWindow::itemAt(int x) const {
    const auto& all = items();
    // A Loop takes the two pixels between the blocks around it (stepX - 1 and stepX, drawn as a gap), not the first
    // pixels of the block after it; at the Song's end, its whole mark.
    const int end = all.empty() ? 0 : all.back().start + all.back().len;
    for (int i = 0; i < int(all.size()); ++i) {
        const Item& it = all[size_t(i)];
        if (it.len != 0) continue;
        const int lx = stepX(it.start);
        if (it.start >= end ? std::abs(x - lx) <= 3 : x >= lx - 1 && x <= lx) return i;
    }
    for (int i = 0; i < int(all.size()); ++i) {
        const Item& it = all[size_t(i)];
        if (it.len != 0 && x >= stepX(it.start) && x < stepX(it.start + it.len)) return i;
    }
    return -1;
}

int ArrangeWindow::lanes() const { return int(m_.extras_.seq.song.automation.size()); }

bool ArrangeWindow::authenticAutomatable(int param) {
    return param == ymseq::kAutoTempo || param == ymseq::kAutoTicks || plugin::authenticCurveParam(param);
}

// Automation lanes: the range of a lane (the parameter's own, the tempo's around its points), stepped or smooth, and
// the conversions between values and the y of its row.
void ArrangeWindow::laneRange(int k, float& lo, float& hi) const {
    const ymseq::AutoLane& lane = m_.extras_.seq.song.automation[size_t(k)];
    if (lane.param == ymseq::kAutoTempo) {
        lo = 60, hi = 200;
        for (const ymseq::AutoPoint& p : lane.points) lo = std::min(lo, p.value), hi = std::max(hi, p.value);
        return;
    }
    if (lane.param == ymseq::kAutoTicks) {
        lo = 1, hi = float(ymseq::kSongSpeedMax);
        return;
    }
    if (lane.param >= 0 && lane.param < plugin::kParamCount) {
        lo = plugin::paramSpec(lane.param).min;
        hi = plugin::paramSpec(lane.param).max;
        return;
    }
    lo = 0, hi = 1;
}

bool ArrangeWindow::laneStepped(int k) const {
    const ymseq::AutoLane& lane = m_.extras_.seq.song.automation[size_t(k)];
    if (lane.param == ymseq::kAutoTicks) return true;  // whole ticks, in steps
    if (!ymengine::studioMode(plugin::voiceMode(m_.values()))) return true;  // played a step at a time
    if (lane.param < 0 || lane.param >= plugin::kParamCount) return false;
    const auto kind = plugin::paramSpec(lane.param).kind;
    return kind == plugin::ParamKind::Bool || kind == plugin::ParamKind::Choice;
}

namespace {
// y of value v in a lane's row lr of range [lo, hi]; the curve's paint computes the row and the range once per lane,
// not at each column (optimisation review 22/11/2026, O13).
int yIn(const Rect& lr, float lo, float hi, float v) noexcept {
    const double f = hi > lo ? std::clamp((v - lo) / double(hi - lo), 0.0, 1.0) : 0.5;
    return lr.y + 3 + int(std::lround((1.0 - f) * (lr.h - 7)));
}
}  // namespace

int ArrangeWindow::laneY(int k, float v) const {
    float lo = 0, hi = 1;
    laneRange(k, lo, hi);
    return yIn(laneRect(k), lo, hi, v);
}

float ArrangeWindow::laneValue(int k, int y) const {
    const Rect lr = laneRect(k);
    float lo = 0, hi = 1;
    laneRange(k, lo, hi);
    const double f = std::clamp(1.0 - double(y - lr.y - 3) / std::max(1, lr.h - 7), 0.0, 1.0);
    float v = float(lo + f * (hi - lo));
    const ymseq::AutoLane& lane = m_.extras_.seq.song.automation[size_t(k)];
    if (lane.param >= 0 && lane.param < plugin::kParamCount) v = plugin::clampToSpec(plugin::paramSpec(lane.param), v);
    else if (lane.param == ymseq::kAutoTicks) v = std::round(std::clamp(v, 1.0f, float(ymseq::kSongSpeedMax)));
    else v = std::round(std::clamp(v, float(ymseq::kSongBpmMin), float(ymseq::kSongBpmMax)));
    return v;
}

double ArrangeWindow::stepAtXf(int x) const {
    const Rect r = view_.bounds();
    return (double(x - r.x - ArrangeView::kHeadW) / kZooms[size_t(zoom_)] + firstBar_) * barSteps();
}

// Step of the time line under x (stepAtXf with its fraction).
int ArrangeWindow::stepAtX(int x) const {
    const Rect r = view_.bounds();
    const double bars = double(x - r.x - ArrangeView::kHeadW) / kZooms[size_t(zoom_)] + firstBar_;
    return std::max(0, int(std::lround(bars * barSteps())));
}

// Point of lane k under p (the last drawn first), -1 none.
int ArrangeWindow::lanePointAt(int k, gemui::Point p) const {
    const auto& pts = m_.extras_.seq.song.automation[size_t(k)].points;
    for (int i = int(pts.size()) - 1; i >= 0; --i) {
        const int x = stepX(shownStep(pts[size_t(i)].step)), y = laneY(k, pts[size_t(i)].value);
        if (std::abs(p.x - x) <= 4 && std::abs(p.y - y) <= 4) return i;
    }
    return -1;
}

// Menu of a lane or of one of its points: remove the point, smooth all, remove the curve, and the shapes.
void ArrangeWindow::laneMenu(int k, int point, gemui::Point at) {
    using gemui::MenuItem;
    const ymseq::AutoLane lane = m_.extras_.seq.song.automation[size_t(k)];
    const int param = lane.param;
    std::vector<MenuItem> list;
    if (point >= 0) {
        const ymseq::AutoPoint pt = lane.points[size_t(point)];
        // « Value… »: the box of the Piano Roll for the same command, else one for the parameter.
        MenuItem val;
        val.label = "Value...";
        val.pick = [this, param, step = pt.step, value = pt.value, at] {
            if (param == ymseq::kAutoTicks) {  // the TK curve: a box of the ticks, 1 to 31
                gemui::Alert::Spec spec;
                spec.lines = {{"Ticks per line from this point on, 1 to 31:"}};
                spec.promptButtons();
                spec.inputText = std::to_string(int(std::lround(value)));
                spec.inputChars = 3;
                gemui::Alert::open(m_.desk_, std::move(spec), [this, step, snap = m_.extras_.seq.song](
                                                                  int button, const std::string& text) {
                    if (button != gemui::Alert::kPromptOk || !(m_.extras_.seq.song == snap)) return;
                    char* end = nullptr;
                    const long v = std::strtol(text.c_str(), &end, 10);
                    if (end == text.c_str()) return;
                    m_.song_.edit([&](ymseq::Song& g) {
                        if (ymseq::AutoLane* l = g.lane(ymseq::kAutoTicks))
                            l->set(step, float(std::clamp<long>(v, 1, ymseq::kSongSpeedMax)));
                    });
                    refresh();
                });
                return;
            }
            const Rect anchor{at.x, at.y, 1, 1};
            // One undo step for the box, as SeqWindow::setBpm: the VOL box sets the point at every move of
            // its slider, and each set pushed a step of its own (up to 15 of the 50 kept for one drag).
            auto first = std::make_shared<bool>(true);
            m_.seq_.openAutoValue(
                anchor, param, value,
                [this, param, step, first](float v) {
                    const auto fn = [&](ymseq::Song& g) {
                        if (ymseq::AutoLane* l = g.lane(param)) l->set(step, v);
                    };
                    if (*first) m_.song_.edit(fn);
                    else m_.seq_.edit([&fn](plugin::NonParamState& s) { fn(s.seq.song); });
                    *first = false;
                    refresh();
                },
                [this, param, step] {
                    m_.song_.edit([&](ymseq::Song& g) {
                        if (ymseq::AutoLane* l = g.lane(param)) l->erase(step);
                        std::erase_if(g.automation, [](const ymseq::AutoLane& x) { return x.points.empty(); });
                    });
                    refreshBars();
                    refresh();
                });
        };
        list.push_back(std::move(val));
        list.push_back(MenuItem::separatorItem());
        // The shape of the segment from this point (Indus, 16/11/2026 06:57).
        static const char* names[] = {"Linear", "Smooth", "Hold", "Curve"};
        for (int s = 0; s < ymseq::kAutoShapes; ++s) {
            MenuItem m;
            m.label = names[s];
            m.checkable = true;
            m.marked = int(pt.shape) == s;
            m.pick = [this, param, step = pt.step, s] {
                m_.song_.edit([&](ymseq::Song& g) {
                    if (ymseq::AutoLane* l = g.lane(param))
                        l->setShape(step, ymseq::AutoShape(s), s == int(ymseq::AutoShape::Curve) ? 50 : 0);
                });
                refresh();
            };
            list.push_back(std::move(m));
        }
        list.push_back(MenuItem::separatorItem());
        MenuItem del;
        del.label = "Remove the point";
        del.pick = [this, param, step = pt.step] {
            m_.song_.edit([&](ymseq::Song& g) {
                if (ymseq::AutoLane* l = g.lane(param)) l->erase(step);
                std::erase_if(g.automation, [](const ymseq::AutoLane& x) { return x.points.empty(); });
            });
            refresh();
        };
        list.push_back(std::move(del));
        list.push_back(MenuItem::separatorItem());
    }
    MenuItem smooth;
    smooth.label = "Smooth all";
    smooth.pick = [this, param] {
        m_.song_.edit([&](ymseq::Song& g) {
            if (ymseq::AutoLane* l = g.lane(param)) l->smoothAll();
        });
        refresh();
    };
    list.push_back(std::move(smooth));
    MenuItem rm;
    rm.label = "Remove this curve";
    rm.pick = [this, param] {
        m_.song_.edit([&](ymseq::Song& g) {
            std::erase_if(g.automation, [param](const ymseq::AutoLane& x) { return x.param == param; });
        });
        refreshBars();
        refresh();
    };
    list.push_back(std::move(rm));
    list.push_back(MenuItem::separatorItem());
    MenuItem under;  // where the lanes go
    under.label = "Automation under its track";
    under.checkable = true;
    under.marked = autoUnder();
    under.pick = [this] { setAutoUnder(!autoUnder()); };
    list.push_back(std::move(under));
    gemui::MenuList::open(m_.desk_, std::move(list), -1, {double(at.x), double(at.y), 1.0, 1.0}, false);
}

// "Automate" submenu of track t's menu: the parameters a curve can drive (the tempo too), a new lane for each.
gemui::MenuItem ArrangeWindow::automateItem(int t) {
    using gemui::MenuItem;
    MenuItem sub;
    sub.label = "Automate";
    const bool studio = ymengine::studioMode(plugin::voiceMode(m_.values()));
    const auto& lanes = m_.extras_.seq.song.automation;
    const auto add = [&](int param, std::string label) {
        MenuItem m;
        m.label = std::move(label);
        m.checkable = true;
        m.marked = std::any_of(lanes.begin(), lanes.end(), [param](const auto& l) { return l.param == param; });
        if (int(lanes.size()) >= ymseq::kAutoLanesMax && !m.marked) {
            m.disabled = true;
            m.why = "64 curves at most";
        }
        m.pick = [this, param] {
            const bool had = m_.extras_.seq.song.lane(param) != nullptr;
            // A new curve starts with one point: the value now, at the start of the Song.
            const float now = param == ymseq::kAutoTempo   ? float(std::lround(m_.pv(plugin::Global::FreeTempo)))
                              : param == ymseq::kAutoTicks ? float(std::clamp<int>(m_.extras_.global.speed, 1, ymseq::kSongSpeedMax))
                                                           : m_.values()[size_t(param)];
            m_.song_.edit([&](ymseq::Song& g) {
                if (had) std::erase_if(g.automation, [param](const ymseq::AutoLane& x) { return x.param == param; });
                else g.ensureLane(param).set(0, now);
            });
            // A new curve shown, its track's lanes with it, and in view.
            if (!had && param >= 0) {  // Tempo and Ticks belong to no track (51)
                const int t = plugin::paramSpec(param).track;
                if (t >= 0 && t < ymseq::kTracks && !autoShown(t))
                    m_.seq_.edit([t](plugin::NonParamState& s) { s.seq.tracks[size_t(t)].autoHidden = false; });
            }
            refreshBars();
            if (!had) {
                const int row = rowOf(-1, this->lanes() - 1);
                if (row >= 0 && (row < firstTrack_ || row >= firstTrack_ + rowsShown()))
                    scrollTracks(std::max(0, row - rowsShown() + 1));
            }
            refresh();
        };
        sub.sub.push_back(std::move(m));
    };
    // The BPM and TK rows' curves (Indus, 25/11/2026 09:12, point 15): the tempo in linear ramps, the ticks
    // per line in steps; TK plays in Ticks timing only.
    add(ymseq::kAutoTempo, "BPM");
    add(ymseq::kAutoTicks, "TK");
    if (!tkShown() && !sub.sub.back().marked) {
        sub.sub.back().disabled = true;
        sub.sub.back().why = "The ticks per line play in Ticks timing only (the resolution menu of the Piano Roll)";
    }
    sub.sub.push_back(MenuItem::separatorItem());
    for (int i = 0; i < plugin::kParamCount; ++i) {
        const plugin::ParamSpec& s = plugin::paramSpec(i);
        if (s.track != t || !s.automatable) continue;
        if (!studio && !authenticAutomatable(i)) continue;  // what the replay routine plays
        // The parameter's name without its track ("T1 Volume": "Volume"), as the host shows it (not translated).
        std::string name = s.name;
        if (const size_t sp = name.find(' '); sp != std::string::npos && name[0] == 'T' && sp > 1 &&
                                             std::all_of(name.begin() + 1, name.begin() + long(sp), ::isdigit))
            name.erase(0, sp + 1);
        add(i, name);
        sub.sub.back().raw = true;
    }
    return sub;
}

// The rows: the tracks, each with its lanes under it or all the lanes after them, a hidden track's left out.
int ArrangeWindow::laneTrack(int k) const {
    const auto& a = m_.extras_.seq.song.automation;
    if (k < 0 || k >= int(a.size())) return -1;
    const int param = a[size_t(k)].param;
    if (param < 0 || param >= plugin::kParamCount) return -1;  // the tempo
    const int t = plugin::paramSpec(param).track;
    return t >= 0 && t < voices() ? t : -1;
}
int ArrangeWindow::trackLanes(int t) const {
    int n = 0;
    for (int k = 0; k < lanes(); ++k) n += laneTrack(k) == t;
    return n;
}
bool ArrangeWindow::autoUnder() const { return m_.host_.preference("arrangeAutoUnder", "1") == "1"; }
void ArrangeWindow::setAutoUnder(bool under) {
    m_.host_.setPreference("arrangeAutoUnder", under ? "1" : "0");
    refreshBars();
    view_.repaint();
}
bool ArrangeWindow::autoShown(int t) const {
    return t < 0 || t >= ymseq::kTracks || !m_.extras_.seq.tracks[size_t(t)].autoHidden;
}
// The button of a track with lanes (Indus, 18/11/2026 07:59): its lanes shown or hidden; Ctrl+click, those of every
// track, all hidden when this one's are shown, all shown otherwise. Kept in the project (TrackSeq::autoHidden).
void ArrangeWindow::toggleAuto(int t, bool every) {
    if (t < 0 || t >= voices()) return;
    const bool hide = autoShown(t);
    const int n = voices();
    m_.seq_.edit([t, every, hide, n](plugin::NonParamState& s) {
        for (int k = every ? 0 : t; k < (every ? n : t + 1); ++k) s.seq.tracks[size_t(k)].autoHidden = hide;
    });
    refreshBars();
    view_.repaint();
}
std::vector<ArrangeWindow::Row> ArrangeWindow::rows() const {
    if (paintRows_) return *paintRows_;
    std::vector<Row> out;
    const int n = voices(), L = lanes();
    out.reserve(size_t(n + L));
    std::vector<int> owner(static_cast<size_t>(L), -1);
    for (int k = 0; k < L; ++k) owner[size_t(k)] = laneTrack(k);
    const bool under = autoUnder();
    for (int t = 0; t < n; ++t) {
        out.push_back({t, -1});
        if (under && autoShown(t))
            for (int k = 0; k < L; ++k)
                if (owner[size_t(k)] == t) out.push_back({-1, k});
    }
    for (int k = 0; k < L; ++k)
        if (owner[size_t(k)] < 0 || (!under && autoShown(owner[size_t(k)]))) out.push_back({-1, k});
    return out;
}
int ArrangeWindow::rowOf(int track, int lane) const {
    std::vector<Row> made;
    const std::vector<Row>& all = paintRows_ ? *paintRows_ : (made = rows());
    for (int i = 0; i < int(all.size()); ++i)
        if (lane >= 0 ? all[size_t(i)].lane == lane : all[size_t(i)].track == track && all[size_t(i)].lane < 0) return i;
    return -1;
}

// Row of lane k, empty when hidden or scrolled out; laneAt and trackAt find the row under y.
Rect ArrangeWindow::laneRect(int k) const {
    const Rect r = view_.bounds();
    const int row = k < 0 || k >= lanes() ? -1 : rowOf(-1, k) - firstTrack_;
    if (row < 0 || row >= rowsShown() || rowOf(-1, k) < 0) return {};
    return {r.x, r.y + tracksTop() + row * rowH(), r.w, rowH() - 1};
}

int ArrangeWindow::laneAt(int y) const {
    const Rect r = view_.bounds();
    const int top = r.y + tracksTop();
    if (y < top || (y - top) / rowH() >= rowsShown()) return -1;
    const auto all = rows();
    const int i = firstTrack_ + (y - top) / rowH();
    return i < int(all.size()) ? all[size_t(i)].lane : -1;
}

int ArrangeWindow::trackAt(int y) const {
    const Rect r = view_.bounds();
    const int top = r.y + tracksTop();
    if (y < top || (y - top) / rowH() >= rowsShown()) return -1;
    const auto all = rows();
    const int i = firstTrack_ + (y - top) / rowH();
    return i < int(all.size()) && all[size_t(i)].lane < 0 ? all[size_t(i)].track : -1;
}

Rect ArrangeWindow::autoRect(int track) const {
    const Rect h = headRect(track);
    if (h.w <= 0 || trackLanes(track) == 0) return {};
    return {h.x + ArrangeView::kHeadW - 71, h.y + (h.h - 12) / 2 - headLift(track), 12, 12};
}

// Selects the entry of item i (the Song window's selection too), makes its pattern current and focuses track `track`.
void ArrangeWindow::selectItem(int item, int track, bool one) {
    const auto all = items();
    if (item < 0 || item >= int(all.size())) return;
    const Item& it = all[size_t(item)];
    sel_ = item;
    selRep_ = it.rep;
    cells_.clear();  // the column, not cells
    oneRep_.clear();
    if (one && it.pattern && m_.extras_.seq.song.entries[size_t(it.entry)].rep > 1) oneRep_[it.entry] = it.rep;
    anchor_ = {it.entry, -1};
    m_.song_.setSelection({it.entry}, it.entry);  // the Song window shows the same entry
    // During the Song's playback, the pattern played stays as it is: selectPattern would queue this one, which the
    // Song would then play instead of its next entry.
    if (it.pattern && !(m_.seq_.playing() && m_.extras_.global.songMode)) {
        const int pat = m_.extras_.seq.song.entries[size_t(it.entry)].pat;
        if (pat != m_.extras_.seq.current) m_.seq_.selectPattern(pat);
    }
    if (track >= 0 && track != m_.cur_) m_.focusTrack(track);
    view_.repaint();
}

void ArrangeWindow::openItem(int item, int track) {
    // On a track row, its cell: the pattern it plays (its variation) is the one opened.
    const auto all = items();
    if (track >= 0 && item >= 0 && item < int(all.size()) && all[size_t(item)].pattern)
        selectCell(all[size_t(item)].entry, track, false, false);
    else selectItem(item, track);
    m_.seq_.show();
}

// Plays the Song from the entry of item i (a click on the ruler).
void ArrangeWindow::playFrom(int item) {
    const auto all = items();
    if (item < 0 || item >= int(all.size())) return;
    const int entry = all[size_t(item)].entry;
    m_.song_.setSelection({entry}, entry);
    m_.seq_.playFromEntry(entry);
    refresh();
}

bool ArrangeWindow::locateAt(int x) {
    if (!m_.seq_.playing() || !m_.extras_.global.songMode || m_.seqClock() == ymengine::SeqClock::Host) return false;
    const auto all = items();
    const int item = itemAt(x);
    if (item < 0 || !all[size_t(item)].pattern) return false;
    const Item& it = all[size_t(item)];
    const int s = std::clamp(int(std::floor(stepAtXf(x))) - it.start, 0, std::max(0, it.len - 1));
    m_.song_.setSelection({it.entry}, it.entry);
    m_.host_.seqCommand(Host::SeqCommand::Locate, it.entry, it.rep * it.len + s, it.pass);  // its pass too
    refresh();
    return true;
}

// Moves the entry of fromItem to the place of toItem in the Song (one undo step, as the Song window's drag).
bool ArrangeWindow::moveEntry(int fromItem, int toItem) {
    if (fromItem < 0 || toItem < 0 || fromItem >= int(items().size()) || toItem >= int(items().size())) return false;
    // The repeat selected alone moves alone: an entry of its own first, its block still item fromItem.
    const UndoMerge merge{m_.song_};
    isolateReps();
    const auto all = items();
    const int from = all[size_t(fromItem)].entry, to = all[size_t(toItem)].entry;
    if (from == to) return false;
    ymseq::Song next = m_.extras_.seq.song;
    // The selection moves together when the block dragged is in it.
    ymseq::SongSel s = entrySelected(from) ? next.normalize(m_.song_.selection()) : ymseq::SongSel{from};
    if (std::find(s.begin(), s.end(), to) != s.end()) return false;
    const ymseq::SongSel moved = s;
    if (!next.dragMove(s, from, to)) return false;
    m_.song_.pushUndo();  // skipped after isolateReps
    // Redone on the Song itself so that the curves and the jumps follow the entries (49).
    m_.seq_.edit([&moved, from, to](plugin::NonParamState& st) {
        const ymseq::SongEdit ed(st.seq);
        ymseq::SongSel t = moved;
        st.seq.song.dragMove(t, from, to);
        ed.finish(st.seq);
    });
    // The entry moved stays selected: its first block (refresh follows the Song window's selection).
    selRep_ = 0;
    m_.song_.setSelection(s, s.empty() ? 0 : s.front());
    seenSong_ = m_.extras_.seq.song;
    syncSelection();
    refresh();
    return true;
}

void ArrangeWindow::toggleMix(int track, bool solo) {
    if (track < 0 || track >= voices()) return;
    m_.toggleTrackMix(track, solo);
    view_.repaint();
}

// Ctrl+Z, Ctrl+Y and a state set by the host leave a menu open: the entry, item and selection indices it captured
// would then name other entries, so its picks act only on the Song it was opened on, as SongWindow::entryItems does
// (review 22/11/2026, R29).
void ArrangeWindow::onlyOnThisSong(std::vector<gemui::MenuItem>& list) const {
    gemui::pickOnlyWhile(list, [this, snap = std::make_shared<const ymseq::Song>(m_.extras_.seq.song)] {
        return m_.extras_.seq.song == *snap;
    });
}

// Right click on a block: open in the Piano Roll or the Tracker, then the Song window's menu of the entry.
void ArrangeWindow::blockMenu(int item, int track, gemui::Point at) {
    const auto all = items();
    if (item < 0 || item >= int(all.size())) return;
    const Item it = all[size_t(item)];
    // On a track: the cell, or the selected cells of that track when it is one of them; the menus of the Song
    // window then act on their entries, the cells staying selected. On the Song row: the column.
    bool cellsKept = false;
    if (track >= 0 && it.pattern) {
        if (!cellSelected(it.entry, track) || !repSelected(it.entry, it.rep))
            selectCell(it.entry, track, false, false, it.rep);
        ymseq::SongSel es;
        for (const Cell& c : cells_)
            if (c.second == track) es.push_back(c.first);
        m_.song_.setSelection(m_.extras_.seq.song.normalize(es), it.entry);
        sel_ = item;
        selRep_ = it.rep;
        cellsKept = true;
    } else {
        // The repeat pressed alone, unless its whole entry is the selection (Alt+click before).
        const bool whole = entrySelected(it.entry) && oneRep(it.entry) < 0 && m_.song_.selection().size() == 1;
        selectItem(item, track, !whole);
    }
    using gemui::MenuItem;
    std::vector<MenuItem> list;
    MenuItem piano;
    piano.label = "Open in Piano Roll";
    piano.pick = [this, item, track] { openItem(item, track >= 0 ? track : m_.cur_); };
    MenuItem trk;
    trk.label = "Open in Tracker";
    trk.pick = [this] { m_.tracker_.show(); };
    if (!it.pattern) {
        for (MenuItem* m : {&piano, &trk}) {
            m->disabled = true;
            m->why = "A rest, note-off or loop entry has no pattern";
        }
    }
    list.push_back(std::move(piano));
    list.push_back(std::move(trk));
    list.push_back(MenuItem::separatorItem());
    // New pattern and the patterns to insert before or after the entry.
    for (MenuItem& m : newPatternItems(it.entry)) list.push_back(std::move(m));
    list.push_back(MenuItem::separatorItem());
    // The track pressed, in this entry: its pattern, silent, or another pattern's.
    if (track >= 0) {
        // A cell is one repeat of its entry (Indus, 26/11/2026 05:46): alone, that repeat becomes an entry of
        // its own, the other repeats keep what they play.
        MenuItem v = m_.song_.trackVariationItem(it.entry, track, it.rep);
        for (MenuItem& m : v.sub)
            if (m.pick) m.pick = [this, f = std::move(m.pick)] {
                f();
                refresh();
            };
        list.push_back(std::move(v));
        // Authentic 3ch and Multi-PSG (Indus, 16/11/2026): the track's volume in this entry, baked at export.
        if (!ymengine::studioMode(plugin::voiceMode(m_.values()))) {
            MenuItem vol = m_.song_.trackVolumeItem(it.entry, track, it.rep);
            if (vol.pick) vol.pick = [this, f = std::move(vol.pick)] {
                f();
                refresh();
            };
            list.push_back(std::move(vol));
        }
    }
    // Cut here (snapped to the grid) and Consolidate (Indus, 25/11/2026 09:17, S5).
    if (it.pattern) {
        list.push_back(MenuItem::separatorItem());
        MenuItem cut;
        cut.label = "Split here";
        cut.key = "\u2191^E";  // Shift + Ctrl + E (S-4)
        const int step = snapStep(stepAtXf(at.x));
        if (step <= it.start - it.rep * it.len || step >= it.start - it.rep * it.len + it.len *
                                                          std::max(1, m_.extras_.seq.song.entries[size_t(it.entry)].rep)) {
            cut.disabled = true;
            cut.why = "The grid puts the cut at the start or the end of the entry";
        } else cut.pick = [this, step] { splitAt(step); };
        list.push_back(std::move(cut));
        MenuItem con;
        con.label = "Consolidate";
        con.key = "\u2191^J";
        con.pick = [this] { consolidateSelection(); };
        list.push_back(std::move(con));
    }
    // The Song window's menu of that entry (one undo step per action); the time line follows the Song.
    std::vector<MenuItem> songItems = m_.song_.entryItems(it.entry);
    if (!oneRep_.empty()) isolatePicks(songItems, it.entry, cellsKept ? track : -1);
    for (MenuItem& m : songItems) {
        if (m.pick) m.pick = [this, f = std::move(m.pick)] {
            f();
            refresh();
        };
        list.push_back(std::move(m));
    }
    if (cellsKept) m_.song_.setSelection({}, it.entry);  // the picks keep the entries they were built on
    onlyOnThisSong(list);
    gemui::MenuList::open(m_.desk_, std::move(list), -1, {double(at.x), double(at.y), 1.0, 1.0}, false);
}

// Tempo the entry starts at: its own Tempo, else the BPM row of its pattern, else the Song's.
int ArrangeWindow::entryTempo(int entry, const plugin::SongTimes& times) const {
    const auto& entries = m_.extras_.seq.song.entries;
    if (entry < 0 || entry >= int(entries.size())) return 0;
    if (entries[size_t(entry)].bpm > 0) return entries[size_t(entry)].bpm;
    if (size_t(entry) < times.entries.size() && times.entries[size_t(entry)].bpmIn > 0)
        return times.entries[size_t(entry)].bpmIn;
    // The song's tempo, a parameter; in Ticks timing, the one its ticks per line give.
    return int(std::lround(tkShown() ? m_.seq_.tempoShown().bpm : double(m_.pv(plugin::Global::FreeTempo))));
}

// Click on the tempo row: the Song window's Tempo box for the entry of item i.
void ArrangeWindow::tempoAt(int item) {
    const auto all = items();
    if (item < 0 || item >= int(all.size()) || all[size_t(item)].len == 0) return;
    selectItem(item, -1);
    m_.song_.tempoPrompt({all[size_t(item)].entry});
}

// Track menu (as the Tracker heads'): rename, track on, colour, Automate, copy and paste settings.
void ArrangeWindow::headMenu(int t) {
    if (t < 0 || t >= voices()) return;
    using gemui::MenuItem;
    std::vector<MenuItem> items;
    MenuItem rn;
    rn.label = "Rename...";
    if (m_.mode3()) {
        rn.disabled = true;
        rn.why = "In the 3-channel modes each track is a voice of the chip and keeps its name (A1, B1, C1, Digi, DMA)";
    } else rn.pick = [this, t] { m_.renameTrack(t); };
    items.push_back(std::move(rn));
    items.push_back(MenuItem::separatorItem());
    MenuItem on;
    on.label = "Track on";
    on.checkable = true;
    on.marked = m_.iv(t, plugin::Track::On) != 0;
    on.pick = [this, t] { m_.set(plugin::paramIndex(t, plugin::Track::On), m_.iv(t, plugin::Track::On) ? 0.0f : 1.0f); };
    items.push_back(std::move(on));
    // The track's colour, in the colour look only.
    if (gemui::falconLook()) items.push_back(m_.trackColorItem(t));
    for (int k = 0; k < 2; ++k) {
        MenuItem mx;
        mx.label = k ? "Solo" : "Mute";
        mx.checkable = true;
        mx.marked = m_.iv(t, k ? plugin::Track::Solo : plugin::Track::Mute) != 0;
        mx.pick = [this, t, k] { toggleMix(t, k == 1); };
        items.push_back(std::move(mx));
    }
    items.push_back(MenuItem::separatorItem());
    items.push_back(automateItem(t));  // the Song's curves
    {
        MenuItem show;  // its lanes shown or hidden
        show.label = "Show automation";
        show.checkable = true;
        show.marked = autoShown(t);
        if (trackLanes(t) == 0) {
            show.disabled = true;
            show.why = "No curve on this track";
        }
        show.pick = [this, t] { toggleAuto(t, false); };
        items.push_back(std::move(show));
        MenuItem under;  // where the lanes go
        under.label = "Automation under its track";
        under.checkable = true;
        under.marked = autoUnder();
        under.pick = [this] { setAutoUnder(!autoUnder()); };
        items.push_back(std::move(under));
    }
    items.push_back(MenuItem::separatorItem());
    MenuItem cp;
    cp.label = "Copy settings";
    cp.pick = [this, t] { m_.copyTrack(t); };
    items.push_back(std::move(cp));
    MenuItem ps;
    ps.label = "Paste settings";
    ps.pick = [this, t] { m_.pasteTrack(t); };
    items.push_back(std::move(ps));
    const Rect h = headRect(t);
    gemui::MenuList::open(m_.desk_, std::move(items), -1, {double(h.x), double(h.y), double(h.w), double(h.h)}, false);
}

// ------------------------------------------------------------------------------------------- selection

bool ArrangeWindow::entrySelected(int entry) const {
    const ymseq::SongSel& s = m_.song_.selection();
    return std::find(s.begin(), s.end(), entry) != s.end();
}

// Ctrl+click: the entry of item i in or out of the selection; one: its repeat alone when it goes in.
void ArrangeWindow::toggleItem(int item, bool one) {
    const auto all = items();
    if (item < 0 || item >= int(all.size())) return;
    const int entry = all[size_t(item)].entry;
    ymseq::SongSel s = m_.song_.selection();
    oneRep_.erase(entry);
    if (const auto at = std::find(s.begin(), s.end(), entry); at != s.end()) {
        s.erase(at);
    } else {
        s.push_back(entry);
        if (one && all[size_t(item)].pattern && m_.extras_.seq.song.entries[size_t(entry)].rep > 1)
            oneRep_[entry] = all[size_t(item)].rep;
    }
    std::sort(s.begin(), s.end());
    sel_ = item;
    selRep_ = all[size_t(item)].rep;
    cells_.clear();
    anchor_ = {entry, -1};
    m_.song_.setSelection(s, entry);
    view_.repaint();
}

// The entries of the items whose blocks cross [x0, x1] selected (the lasso).
void ArrangeWindow::selectSpan(int x0, int x1) {
    if (x0 > x1) std::swap(x0, x1);
    const auto all = items();
    ymseq::SongSel s;
    int first = -1;
    for (int i = 0; i < int(all.size()); ++i) {
        const Item& it = all[size_t(i)];
        const int a = stepX(it.start), b = it.len ? stepX(it.start + it.len) : a + 1;
        if (b <= x0 || a > x1) continue;
        if (s.empty() || s.back() != it.entry) s.push_back(it.entry);
        if (first < 0) first = i;
    }
    s = m_.extras_.seq.song.normalize(s);
    cells_.clear();
    oneRep_.clear();  // the lasso: whole entries
    sel_ = first;
    selRep_ = first >= 0 ? all[size_t(first)].rep : 0;
    m_.song_.setSelection(s, s.empty() ? m_.song_.cursor() : s.front());
    view_.repaint();
}

void ArrangeWindow::selectAll() {
    ymseq::SongSel s;
    for (int i = 0; i < m_.extras_.seq.song.size(); ++i) s.push_back(i);
    sel_ = s.empty() ? -1 : 0;
    selRep_ = 0;
    cells_.clear();
    oneRep_.clear();
    m_.song_.setSelection(s, 0);
    view_.repaint();
}

// ------------------------------------------------------------------------------------------- one repeat

bool ArrangeWindow::repSelected(int entry, int rep) const {
    const auto f = oneRep_.find(entry);
    return f == oneRep_.end() || f->second == rep;
}

int ArrangeWindow::oneRep(int entry) const {
    const auto f = oneRep_.find(entry);
    return f == oneRep_.end() ? -1 : f->second;
}

// A copy of a repeat selected alone: that one repeat in the Song's clipboard (S the entries as the copy took them).
void ArrangeWindow::oneRepClip(const ymseq::SongSel& S) {
    auto& clip = m_.host_.session().songClip;
    if (!clip) return;
    for (size_t k = 0; k < S.size() && k < clip->size(); ++k)
        if (oneRep(S[k]) >= 0) (*clip)[k].rep = 1;
}

std::vector<int> ArrangeWindow::isolateReps(const std::map<int, int>& extra, bool withSelection) {
    const ymseq::Song& song = m_.extras_.seq.song;
    const int n = song.size();
    std::vector<int> to(size_t(std::max(0, n)));
    std::iota(to.begin(), to.end(), 0);
    std::map<int, int> reps = withSelection ? oneRep_ : std::map<int, int>{};
    for (const auto& [e, r] : extra) reps.emplace(e, r);
    std::map<int, int> kept = withSelection ? std::map<int, int>{} : oneRep_;
    oneRep_.clear();
    std::erase_if(reps, [&](const auto& kv) {
        const auto [e, r] = kv;
        return e < 0 || e >= n || song.entries[size_t(e)].kind != ymseq::SongKind::Pattern ||
               song.entries[size_t(e)].rep <= 1 || r < 0 || r >= song.entries[size_t(e)].rep;
    });
    if (reps.empty()) {
        oneRep_ = std::move(kept);
        return to;
    }
    // Where each entry goes: after an isolated entry, the parts it added (its repeats before and after the one).
    for (int e = 0, shift = 0; e < n; ++e) {
        const auto f = reps.find(e);
        if (f == reps.end()) {
            to[size_t(e)] = e + shift;
            continue;
        }
        const int r = f->second, all = song.entries[size_t(e)].rep;
        to[size_t(e)] = e + shift + (r > 0 ? 1 : 0);
        shift += (r > 0 ? 1 : 0) + (r + 1 < all ? 1 : 0);
    }
    // What the edit's refresh would clear (another Song for it), taken first and given back where it went.
    const std::set<Cell> cells0 = cells_;
    const Cell anchor0 = anchor_;
    const ymseq::SongSel sel0 = m_.song_.selection();
    const int cursor0 = m_.song_.cursor(), item0 = sel_;
    m_.song_.pushUndo();
    m_.seq_.edit([&reps](plugin::NonParamState& st) {
        const ymseq::SongEdit ed(st.seq);  // the curves follow the entries
        for (auto it = reps.rbegin(); it != reps.rend(); ++it) st.seq.song.isolateRepeat(it->first, it->second);
        ed.finish(st.seq);
    });
    m_.song_.skipUndoOnce(true);  // the caller's edit joins this step
    seenSong_ = m_.extras_.seq.song;  // before the selection: a refresh would take the cells for another Song's
    const auto moved = [&](int e) { return e >= 0 && e < n ? to[size_t(e)] : e; };
    std::set<Cell> cells;
    for (const Cell& c : cells0) cells.insert({moved(c.first), c.second});
    cells_ = std::move(cells);
    anchor_ = {moved(anchor0.first), anchor0.second};
    ymseq::SongSel sel;
    for (const int e : sel0) sel.push_back(moved(e));
    m_.song_.setSelection(sel, moved(cursor0));
    cells_ = [&] {  // setSelection's refresh may have dropped them
        std::set<Cell> c;
        for (const Cell& x : cells0) c.insert({moved(x.first), x.second});
        return c;
    }();
    sel_ = item0;  // the same block: the items are the same, one per repeat
    // A repeat still selected alone (withSelection false): in the part of its entry that holds it now.
    for (const auto& [e, r] : kept) {
        if (e < 0 || e >= n) continue;
        int at = to[size_t(e)], rep = r;
        if (const auto f = reps.find(e); f != reps.end()) {
            if (r == f->second) continue;  // that very repeat: an entry of one repeat now
            if (r < f->second) --at;
            else ++at, rep = r - f->second - 1;
        }
        const ymseq::Song& now = m_.extras_.seq.song;
        if (at >= 0 && at < now.size() && now.entries[size_t(at)].rep > 1) oneRep_[at] = rep;
    }
    const auto all = items();
    if (sel_ >= 0 && sel_ < int(all.size())) selRep_ = all[size_t(sel_)].rep;
    return to;
}

gemui::MenuItem ArrangeWindow::cellsTool(const std::function<gemui::MenuItem()>& f) {
    if (cells_.empty()) return f();
    ymseq::SongSel es;
    for (const Cell& c : cells_) es.push_back(c.first);
    es = m_.extras_.seq.song.normalize(es);
    std::swap(m_.song_.sel_, es);  // the tool built on the cells' entries (its picks keep them), the selection kept
    gemui::MenuItem m = f();
    std::swap(m_.song_.sel_, es);
    const auto is = [&m](std::string_view p) { return m.label.rfind(p, 0) == 0; };
    std::function<void()> cell;
    if (is("Copy")) cell = [this] { copyCells(false); };
    else if (is("Cut")) cell = [this] {
        const UndoMerge merge{m_.song_};
        isolateReps();
        copyCells(true);
    };
    else if (is("Paste")) {
        if (!cellClip_.empty()) cell = [this] { pasteCells(); };
    } else if (is("Duplicate")) cell = [this] { duplicateCells(); };
    else if (is("Remove")) cell = [this] { deleteCells(); };
    else return m;
    m.pick = cell;
    m.disabled = !cell;
    m.why = cell ? std::string() : std::string("No cells copied: copy cells first");
    return m;
}

void ArrangeWindow::isolatePicks(std::vector<gemui::MenuItem>& list, int entry, int track,
                                 const std::vector<size_t>& path) {
    for (size_t k = 0; k < list.size(); ++k) {
        std::vector<size_t> at = path;
        at.push_back(k);
        if (!list[k].sub.empty()) isolatePicks(list[k].sub, entry, track, at);
        if (!list[k].pick) continue;
        if (list[k].label.rfind("Copy", 0) == 0) {  // a copy changes nothing: the repeat alone in the clipboard
            list[k].pick = [this, p = std::move(list[k].pick)] {
                p();
                oneRepClip(m_.extras_.seq.song.normalize(m_.song_.selection()));
            };
            continue;
        }
        list[k].pick = [this, entry, track, at] {
            const UndoMerge merge{m_.song_};
            const std::vector<int> to = isolateReps();
            const int e = entry >= 0 && entry < int(to.size()) ? to[size_t(entry)] : entry;
            if (track >= 0) {  // the entries of the cells of that track, as blockMenu gave them
                ymseq::SongSel es;
                for (const Cell& c : cells_)
                    if (c.second == track) es.push_back(c.first);
                m_.song_.setSelection(m_.extras_.seq.song.normalize(es), e);
            }
            std::vector<gemui::MenuItem> again = m_.song_.entryItems(e);
            std::vector<gemui::MenuItem>* in = &again;
            gemui::MenuItem* m = nullptr;
            for (const size_t i : at) {
                if (i >= in->size()) return;
                m = &(*in)[i];
                in = &m->sub;
            }
            if (m && m->pick) m->pick();  // the same place: the menu has the same items for one entry or its part
            if (track >= 0) m_.song_.setSelection({}, e);
        };
    }
}

// ------------------------------------------------------------------------------------------- keys

// Keys when the window is in front: Ctrl+A/C/X/V/D on the selected entries (the Song window's clipboard), arrows, Home
// and End (Shift extends the selection), Delete, Insert (the current pattern after the selection), Enter (open in the
// Piano Roll), + and - (one repeat more or less on the selected entries).
bool ArrangeWindow::key(const gemui::KeyEvent& e) {
    using gemui::Key;
    if (!isOpen() || e.mods.alt) return false;
    const ymseq::Song& song = m_.extras_.seq.song;
    int n = song.size();
    const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
    const bool chr = e.key == Key::Character;
    SongWindow& sw = m_.song_;
    ymseq::SongSel S = song.normalize(sw.selection());
    int cur = S.empty() ? std::clamp(sw.cursor(), 0, std::max(0, n - 1)) : S.front();
    // Before an edit, the repeats selected alone made entries of their own, in its undo step.
    const UndoMerge merge{sw};
    const auto isolate = [&] {
        if (oneRep_.empty()) return;
        isolateReps();
        n = m_.extras_.seq.song.size();
        S = m_.extras_.seq.song.normalize(sw.selection());
        cur = S.empty() ? std::clamp(sw.cursor(), 0, std::max(0, n - 1)) : S.front();
    };
    const auto after = [this] {
        seenSong_ = m_.extras_.seq.song;
        syncSelection();
        refresh();
    };
    // The entry `to` selected (Shift: the selection stretched to it from the first selected).
    const auto go = [&](int to) {
        if (!n) return true;
        to = std::clamp(to, 0, n - 1);
        ymseq::SongSel s;
        if (e.mods.shift && !S.empty()) {
            const int a = std::min(S.front(), to), b = std::max(S.back(), to);
            for (int i = a; i <= b; ++i) s.push_back(i);
        } else s = {to};
        sw.setSelection(s, to);
        selRep_ = 0;
        oneRep_.clear();
        syncSelection();
        // The view follows the entry.
        for (const Item& it : items())
            if (it.entry == to) {
                const int bar = it.start / barSteps();
                if (bar < firstBar_ || bar >= firstBar_ + barsShown()) scrollBars(bar);
                break;
            }
        view_.repaint();
        return true;
    };
    // The selected cells first: the clipboard, Delete and the arrows act on them.
    const bool onCells = !cells_.empty();
    // Split at the play head or the cursor; consolidate. Shift+Ctrl (review 25/11/2026, S-4): Ctrl+E
    // and Ctrl+J stay the shortcuts of the windows (Piano Roll, Track FX, or the letters the user gave them).
    if (e.mods.ctrl && e.mods.shift && chr && (c == 'E' || c == 'J')) {
        if (c == 'E') splitAtCursor();
        else consolidateSelection();
        return true;
    }
    if (onCells && e.mods.ctrl && chr && (c == 'C' || c == 'X' || c == 'V' || c == 'D')) {
        if (c != 'C') isolate();  // a copy changes nothing: the cells' patterns are the same in every repeat
        if (c == 'C' || c == 'X') copyCells(c == 'X');
        else if (c == 'V') pasteCells();
        else duplicateCells();
        return true;
    }
    if (onCells && !e.mods.ctrl && (e.key == Key::Delete || e.key == Key::Backspace)) {
        isolate();
        deleteCells();
        return true;
    }
    if (onCells && !e.mods.ctrl &&
        (e.key == Key::Left || e.key == Key::Right || e.key == Key::Up || e.key == Key::Down)) {
        // The cell next to the first one clicked, of a pattern entry.
        int en = anchor_.first, tr = anchor_.second;
        if (e.key == Key::Up || e.key == Key::Down) tr = std::clamp(tr + (e.key == Key::Down ? 1 : -1), 0, voices() - 1);
        else
            for (int k = en + (e.key == Key::Right ? 1 : -1); k >= 0 && k < n; k += e.key == Key::Right ? 1 : -1)
                if (song.entries[size_t(k)].kind == ymseq::SongKind::Pattern) {
                    en = k;
                    break;
                }
        if (en >= 0 && en < n) selectCell(en, tr, false, false);
        return true;
    }
    if (e.mods.ctrl) {
        if (!chr) return false;
        switch (c) {
        case 'A': selectAll(); return true;
        case 'C':
        case 'X':
            if (!n) return true;
            if (c == 'X') isolate();
            if (S.empty()) S = {cur};
            m_.host_.session().songClip = song.copy(S);
            oneRepClip(S);
            m_.extras_.seq.clipCurves(*m_.host_.session().songClip, S);  // the curves go with them
            if (c == 'X') {
                sw.edit([&S](ymseq::Song& s) { s.erase(S); });
                sw.setSelection({}, std::min(cur, std::max(0, m_.extras_.seq.song.size() - 1)));
                after();
            }
            return true;
        case 'V': {
            const auto& clip = m_.host_.session().songClip;
            if (!clip || clip->empty()) return true;
            const std::vector<ymseq::SongEntry> copy = *clip;
            isolate();  // pasted after the repeat selected alone
            ymseq::SongSel out;
            const int at = n ? (S.empty() ? cur : S.back()) : -1;
            sw.edit([&](ymseq::Song& s) { out = s.pasteAfter(at, copy); });
            sw.setSelection(out, out.empty() ? 0 : out.front());
            after();
            return true;
        }
        case 'D': {
            if (!n) return true;
            isolate();
            if (S.empty()) S = {cur};
            ymseq::SongSel out;
            sw.edit([&](ymseq::Song& s) { out = s.duplicate(S); });
            sw.setSelection(out, out.empty() ? 0 : out.front());
            after();
            return true;
        }
        default: return false;
        }
    }
    switch (e.key) {
    case Key::Left: return go((S.empty() ? cur + 1 : S.front()) - 1);
    case Key::Right: return go((S.empty() ? cur - 1 : S.back()) + 1);
    case Key::Home: return go(0);
    case Key::End: return go(n - 1);
    case Key::Delete:
    case Key::Backspace: {
        if (!n || S.empty()) return true;
        isolate();
        int next = cur;
        sw.edit([&](ymseq::Song& s) { next = s.remove(S, cur); });
        sw.setSelection({}, next);
        after();
        return true;
    }
    case Key::Insert:
        isolate();
        insertPattern(n ? (S.empty() ? cur : S.back()) : -1, m_.extras_.seq.current);
        return true;
    case Key::Enter: {
        const auto all = items();
        if (sel_ >= 0 && sel_ < int(all.size()) && all[size_t(sel_)].pattern) openItem(sel_, m_.cur_);
        return true;
    }
    default: break;
    }
    if (chr && (e.ch == U'+' || e.ch == U'=' || e.ch == U'-' || e.ch == U'_')) {
        if (!n) return true;
        isolate();
        if (S.empty()) S = {cur};
        const bool up = e.ch == U'+' || e.ch == U'=';
        sw.edit([&](ymseq::Song& s) {
            for (int i : S) up ? s.incRepeat(i) : s.decRepeat(i);
        });
        after();
        return true;
    }
    return false;
}

// ------------------------------------------------------------------------------------------- creating

// Entry of the last item starting at or before x, -1 none.
int ArrangeWindow::entryBefore(int x) const {
    int out = -1;
    for (const Item& it : items())
        if (stepX(it.start) <= x) out = it.entry;
    return out;
}

// Inserts an entry of pattern pat (pat < 0: a new pattern, the first one never created) after afterEntry; one undo
// step. Returns the pattern inserted, -1 when every pattern is created already.
int ArrangeWindow::insertPattern(int afterEntry, int pat) {
    if (pat < 0) {  // a new pattern: the first one not created
        const ymseq::Project& p = m_.extras_.seq;
        for (int k = 0; k < ymseq::kPatterns && pat < 0; ++k)
            if (!p.used.test(size_t(k))) pat = k;
        if (pat < 0) return -1;
        m_.seq_.edit([pat](plugin::NonParamState& st) { st.seq.ensure(pat); });
    }
    int at = 0;
    m_.song_.edit([&](ymseq::Song& s) { at = s.insertAfter(afterEntry, pat); });
    m_.song_.setSelection({at}, at);
    selRep_ = 0;
    oneRep_.clear();
    seenSong_ = m_.extras_.seq.song;
    syncSelection();
    refresh();
    return pat;
}

// New pattern (Indus, 22/12/2026 04:36-04:38): an empty pattern inserted after the entry, then the current one
// (not while the Song plays, which would queue it instead of its next entry).
void ArrangeWindow::newPattern(int afterEntry) {
    const int pat = insertPattern(afterEntry, -1);
    if (pat >= 0 && !(m_.seq_.playing() && m_.extras_.global.songMode) && pat != m_.extras_.seq.current)
        m_.seq_.selectPattern(pat);
}

// The toolbars' New pattern: greyed when every pattern is created.
gemui::MenuItem ArrangeWindow::newPatternTool() {
    gemui::MenuItem m;
    if (m_.extras_.seq.used.all()) {
        m.disabled = true;
        m.why = "Every pattern is created already";
    } else m.pick = [this] { m_.newPatternAfterSelection(); };
    return m;
}

std::vector<gemui::MenuItem> ArrangeWindow::insertItems(int after) {
    using gemui::MenuItem;
    std::vector<MenuItem> list;
    MenuItem fresh;
    fresh.label = "New pattern";
    fresh.pick = [this, after] { newPattern(after); };
    if (m_.extras_.seq.used.all()) {
        fresh.disabled = true;
        fresh.why = "Every pattern is created already";
    }
    list.push_back(std::move(fresh));
    const ymseq::Project& p = m_.extras_.seq;
    bool any = false;
    for (int k = 0; k < ymseq::kPatterns; ++k) {
        if (!p.used.test(size_t(k))) continue;
        if (!any) list.push_back(MenuItem::separatorItem());
        any = true;
        MenuItem m;
        m.label = patternLabel(k);
        m.raw = true;
        m.pick = [this, after, k] { insertPattern(after, k); };
        list.push_back(std::move(m));
    }
    return list;
}

std::vector<gemui::MenuItem> ArrangeWindow::newPatternItems(int entry) {
    using gemui::MenuItem;
    std::vector<MenuItem> list;
    MenuItem fresh = insertItems(entry).front();  // New pattern, right after the entry
    list.push_back(std::move(fresh));
    MenuItem before;
    before.label = "Insert pattern before";
    before.sub = insertItems(entry - 1);
    list.push_back(std::move(before));
    MenuItem after;
    after.label = "Insert pattern after";
    after.sub = insertItems(entry);
    list.push_back(std::move(after));
    return list;
}

// Menu of the patterns to add after an entry: New pattern, then those created.
void ArrangeWindow::addMenu(gemui::Point at, int afterEntry) {
    std::vector<gemui::MenuItem> list = insertItems(afterEntry);
    onlyOnThisSong(list);  // afterEntry names an entry of this Song (non-regression 23/11/2026, N4)
    gemui::MenuList::open(m_.desk_, std::move(list), -1, {double(at.x), double(at.y), 1.0, 1.0}, false, true);
}

// Repeats of a pattern entry so that its end reaches x (right edge dragged); no undo step here, the drag takes it
// (resizeUndo_).
bool ArrangeWindow::setRepeatAt(int entry, int x) {
    const ymseq::Song& song = m_.extras_.seq.song;
    if (entry < 0 || entry >= song.size() || song.entries[size_t(entry)].kind != ymseq::SongKind::Pattern) return false;
    int start = -1, len = 1;
    for (const Item& it : items())
        if (it.entry == entry) {
            start = it.start;
            len = std::max(1, it.len);
            break;
        }
    if (start < 0) return false;
    const double px = double(kZooms[size_t(zoom_)]) / barSteps();  // pixels per step
    const double steps = (x - stepX(start)) / px;
    const int rep = std::clamp(int(std::lround(steps / len)), 1, ymseq::kSongRepeatMax);
    if (rep == song.entries[size_t(entry)].rep) return false;
    m_.seq_.edit([entry, rep](plugin::NonParamState& st) {
        const ymseq::SongEdit ed(st.seq);  // the curves after it keep their place in the music (49)
        st.seq.song.entries[size_t(entry)].rep = rep;
        ed.finish(st.seq);
    });
    seenSong_ = m_.extras_.seq.song;
    syncSelection();
    refresh();
    return true;
}

// ------------------------------------------------------------------- loop region and markers

// The entry under x; before the Song its first, after it its last.
int ArrangeWindow::entryAtX(int x) const {
    const auto& all = items();
    if (all.empty()) return -1;
    if (const int i = itemAt(x); i >= 0) return all[size_t(i)].entry;
    return x < stepX(all.front().start) ? all.front().entry : all.back().entry;
}

namespace {
// Steps of an entry on the time line: from its first item's start to its last item's end.
std::pair<int, int> entrySpan(const std::vector<ArrangeWindow::Item>& all, int entry) {
    int a = -1, b = -1;
    for (const ArrangeWindow::Item& it : all)
        if (it.entry == entry && it.pass == 0) {  // as written (expanded: not its passes replayed)
            if (a < 0) a = it.start;
            b = it.start + it.len;
        }
    return {a, b};
}
}  // namespace

// Drag and drop of entries from another window (Indus, 22/12/2026 03:26): before the entry under the pointer,
// after it past its middle; before the first or after the last one beyond them.
int ArrangeWindow::songDropAt(gemui::Point p) const {
    const Rect v = view_.bounds();
    if (!isOpen() || !v.contains(p) || p.x < v.x + ArrangeView::kHeadW || p.y < v.y + ArrangeView::kRulerH) return -1;
    const auto& all = items();
    const int n = m_.extras_.seq.song.size();
    if (all.empty()) return n;
    const int item = itemAt(p.x);
    if (item < 0) return p.x < stepX(all.front().start) ? 0 : n;
    const int e = all[size_t(item)].entry;
    const auto [a, b] = entrySpan(all, e);
    if (a < 0) return e;
    return p.x * 2 >= stepX(a) + stepX(b) && all[size_t(item)].len > 0 ? e + 1 : e;
}

void ArrangeWindow::showSongDrop(int at) {
    if (at == extDrop_) return;
    extDrop_ = at;
    view_.repaint();
}

// The x of the bar of a drop at `at` (0 to the Song's size), -1 off the time line.
int ArrangeWindow::dropX(int at) const {
    const auto& all = items();
    if (at < 0 || all.empty()) return -1;
    if (at >= m_.extras_.seq.song.size()) return stepX(all.back().start + all.back().len);
    const int a = entrySpan(all, at).first;
    return a < 0 ? -1 : stepX(a);
}

// The loop region on entries fromEntry..toEntry (-1: none), one undo step when it changes; setCycleSpan sets it from
// two x and switches Loop on.
void ArrangeWindow::setCycle(int fromEntry, int toEntry) {
    const ymseq::Song& song = m_.extras_.seq.song;
    if (fromEntry >= 0 && song.cycleRange() == std::pair{std::min(fromEntry, toEntry), std::max(fromEntry, toEntry)})
        return;
    if (fromEntry < 0 && song.cycleRange().first < 0) return;
    m_.song_.edit([fromEntry, toEntry](ymseq::Song& s) { s.setCycle(fromEntry, toEntry); });
    seenSong_ = m_.extras_.seq.song;
    refresh();
}

void ArrangeWindow::setCycleSpan(int x0, int x1) {
    const int a = entryAtX(std::min(x0, x1)), b = entryAtX(std::max(x0, x1));
    if (a < 0 || b < 0) return;
    setCycle(a, b);
    if (!m_.extras_.global.loop) m_.seq_.toggleLoop();  // a region drawn is meant to be looped
    refreshTransport();
}

// Rectangles of the loop region and of an entry's marker in the strip under the bars.
gemui::Rect ArrangeWindow::cycleRect() const {
    const auto [from, to] = m_.extras_.seq.song.cycleRange();
    if (from < 0) return {};
    const auto& all = items();
    const int a = entrySpan(all, from).first, b = entrySpan(all, to).second;
    if (a < 0 || b < 0) return {};
    const Rect r = view_.bounds();
    const int x0 = stepX(a), x1 = std::max(x0 + 3, stepX(b));
    // In the Bars ruler, at its bottom (Indus, 25/11/2026 09:12, point 13), as in the DAWs.
    return {x0, r.y + ArrangeView::kBarsH - ArrangeView::kLoopH, x1 - x0, ArrangeView::kLoopH};
}

gemui::Rect ArrangeWindow::markerRect(int entry) const {
    const ymseq::Song& song = m_.extras_.seq.song;
    if (entry < 0 || entry >= song.size() || song.entries[size_t(entry)].marker.empty()) return {};
    const int a = entrySpan(items(), entry).first;
    if (a < 0) return {};
    const Rect r = view_.bounds();
    const int w = 6 + 8 * int(song.entries[size_t(entry)].marker.size());
    // After the flag of the loop point on the same entry.
    const Rect lp = song.restartIndex() == entry ? loopPointRect() : Rect{};
    return {lp.w > 0 ? lp.right() + 4 : stepX(a), r.y + ArrangeView::kBarsH + 1, w, ArrangeView::kRulerH - ArrangeView::kBarsH - 8};
}

// The loop point among the markers (Indus, 07/12/2026 03:58): a flag « L: » on the entry where the Song goes
// back at its end, as the Song writes it; set in the Song window, not dragged. Empty without a loop point.
gemui::Rect ArrangeWindow::loopPointRect() const {
    const ymseq::Song& song = m_.extras_.seq.song;
    const int i = song.restartIndex();
    if (i < 0 || i >= song.size() || !song.entries[size_t(i)].restart) return {};
    const int a = entrySpan(items(), i).first;
    if (a < 0) return {};
    const Rect r = view_.bounds();
    // After the name of a marker of an entry before that reaches over it.
    int x = stepX(a);
    for (int k = 0; k < i; ++k)
        if (const Rect m = markerRect(k); m.w > 0 && m.x < x && m.right() + 4 > x) x = m.right() + 4;
    return {x, r.y + ArrangeView::kBarsH + 1, 6 + 8 * 2, ArrangeView::kRulerH - ArrangeView::kBarsH - 8};
}

// Box of the name of the section marker on an entry (empty: no marker).
void ArrangeWindow::markerPrompt(int entry) {
    const ymseq::Song& song = m_.extras_.seq.song;
    if (entry < 0 || entry >= song.size()) return;
    gemui::Alert::Spec spec;
    spec.lines = {{"Name of the section that starts here (blank = none):"}};
    spec.promptButtons();
    spec.inputText = song.entries[size_t(entry)].marker;
    spec.inputChars = ymseq::kSongMarkerMax;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, entry, n = song.size()](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || m_.extras_.seq.song.size() != n) return;
        const bool none = std::all_of(text.begin(), text.end(), [](char c) { return c == ' '; });
        m_.song_.edit([&](ymseq::Song& s) { s.setMarker(entry, none ? std::string_view{} : std::string_view{text}); });
        seenSong_ = m_.extras_.seq.song;
        refresh();
    });
}

// Right click in the strip: loop region and markers of the entry there.
void ArrangeWindow::stripMenu(int item, gemui::Point at) {
    const auto all = items();
    using gemui::MenuItem;
    std::vector<MenuItem> list;
    const ymseq::Song& song = m_.extras_.seq.song;
    const int entry = item >= 0 && item < int(all.size()) ? all[size_t(item)].entry : -1;
    MenuItem mk;
    mk.label = "Marker...";
    if (entry < 0) {
        mk.disabled = true;
        mk.why = "No entry of the Song here";
    } else mk.pick = [this, entry] { markerPrompt(entry); };
    list.push_back(std::move(mk));
    MenuItem rm;
    rm.label = "Remove marker";
    if (entry < 0 || song.entries[size_t(entry)].marker.empty()) {
        rm.disabled = true;
        rm.why = "No marker on this entry";
    } else rm.pick = [this, entry] {
        m_.song_.edit([entry](ymseq::Song& s) { s.setMarker(entry, {}); });
        refresh();
    };
    list.push_back(std::move(rm));
    // The loop point on this entry (Indus, 07/12/2026 22:02), as the Song window's menu: set, or cleared where
    // it is already.
    MenuItem lp;
    const bool here = entry >= 0 && song.entries[size_t(entry)].restart && song.restartIndex() == entry;
    lp.label = here ? "Clear loop point" : "Set loop point";
    if (entry < 0) {
        lp.disabled = true;
        lp.why = "No entry of the Song here";
    } else if (song.entries[size_t(entry)].kind == ymseq::SongKind::Loop) {
        lp.disabled = true;
        lp.why = "A loop entry cannot be the loop point";
    } else lp.pick = [this, entry] {
        m_.song_.edit([entry](ymseq::Song& s) { s.toggleRestart(entry); });
        seenSong_ = m_.extras_.seq.song;
        refresh();
    };
    list.push_back(std::move(lp));
    list.push_back(MenuItem::separatorItem());
    MenuItem one;
    one.label = "Loop this entry";
    if (entry < 0) {
        one.disabled = true;
        one.why = "No entry of the Song here";
    } else one.pick = [this, entry] {
        setCycle(entry, entry);
        if (!m_.extras_.global.loop) m_.seq_.toggleLoop();
        refreshTransport();
    };
    list.push_back(std::move(one));
    const ymseq::SongSel sel = m_.song_.selection();
    MenuItem ls;
    ls.label = "Loop the selection";
    if (sel.empty()) {
        ls.disabled = true;
        ls.why = "No entry selected";
    } else ls.pick = [this, a = sel.front(), b = sel.back()] {
        setCycle(a, b);
        if (!m_.extras_.global.loop) m_.seq_.toggleLoop();
        refreshTransport();
    };
    list.push_back(std::move(ls));
    MenuItem cl;
    cl.label = "Clear the loop region";
    if (song.cycleRange().first < 0) {
        cl.disabled = true;
        cl.why = "No loop region";
    } else cl.pick = [this] { setCycle(-1, -1); };
    list.push_back(std::move(cl));
    onlyOnThisSong(list);
    gemui::MenuList::open(m_.desk_, std::move(list), -1, {double(at.x), double(at.y), 1.0, 1.0}, false);
}

// ------------------------------------------------------------------------------------------- zoom to fit

// The widest zoom where the whole Song fits in the view, scrolled to its start; « tout afficher »: the tallest
// rows where every row fits too, the rows kept as they are when none does.
void ArrangeWindow::fitSong() {
    const int avail = view_.bounds().h - tracksTop(), nRows = int(rows().size());
    for (int k = kRowSizes - 1; k >= 0; --k)
        if (nRows * kRowHeights[size_t(k)] <= avail) {
            setRowSize(k);
            scrollTracks(0);
            break;
        }
    const int bars = std::max(1, (songSteps() + barSteps() - 1) / barSteps());
    const int width = view_.bounds().w - ArrangeView::kHeadW;
    int z = 0;
    for (int k = kZoomCount - 1; k >= 0; --k)
        if (bars * kZooms[size_t(k)] <= width) {
            z = k;
            break;
        }
    setZoom(z);
    scrollBars(0);
}

// Rectangle of a control by its id (captures, tests).
std::optional<Rect> ArrangeWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "arrWin") return bounds();
    if (id == "arrExpand") return expandRect();
    const struct {
        std::string_view id;
        const gemui::Widget* w;
    } named[] = {{"arrView", &view_},       {"arrTracks", &vbar_},   {"arrBars", &hbar_},  {"arrPlay", &play_}, {"arrPause", &pause_},
                 {"arrZoomOut", &zoomOut_}, {"arrZoomIn", &zoomIn_}, {"arrPiano", &pianoRoll_},
                 {"arrTracker", &tracker_}, {"arrSong", &song_},     {"arrPos", &pos_},
                 {"arrFit", &fit_},         {"arrPos2", &pos2_},     {"arrToolSelect", &toolSel_},
                 {"arrToolDraw", &toolDraw_}, {"arrToolErase", &toolErase_}, {"arrSnap", &snap_},
                 {"arrMap", &map_},        {"arrOverview", &overviewBtn_}};
    for (const auto& n : named)
        if (n.id == id) return n.w->showing() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    return std::nullopt;
}

// ------------------------------------------------------------------------------------------- the view

// Paints the ruler and the strip, the Song row, the tempo row, the tracks (header and blocks with a miniature of the
// notes), the lasso, the automation lanes and the play head, clipped to the view.
void ArrangeView::paint(gemui::Painter& p) {
    // The rows made once for the whole paint (O20).
    const std::vector<ArrangeWindow::Row> rows = w_.rows();
    struct RowsScope {
        const ArrangeWindow& w;
        ~RowsScope() { w.paintRows_ = nullptr; }
    } rowsScope{w_};
    w_.paintRows_ = &rows;
    const Rect r = bounds();
    const ymseq::Project& pr = w_.m_.extras_.seq;
    const auto& all = w_.items();  // the Song is not edited while it paints (OU10)
    const int barW = ArrangeWindow::kZooms[size_t(w_.zoom_)];
    const int gx = r.x + kHeadW, gy = r.y + w_.tracksTop();
    p.fill(r, colors::kWhite);
    const Rect clipBefore = p.clip();
    p.setClip(clipBefore.intersect(r));
    // Ruler: a tick on each bar, the number where it fits (every bar from 48 px, every 4 below, every 8 at 12 px).
    const int every = barW >= 48 ? 1 : barW >= 24 ? 4 : 8;
    p.text("Bars", r.x + 6, r.y + 2, 16, colors::kBlack);
    // The button of the view as played, after « Bars »: arrows out while folded (expand the Loops), in
    // reverse video with arrows in while expanded (fold them back).
    const bool expanded = w_.expanded();
    {
        const Rect ib = w_.expandRect();
        p.fill(ib, expanded ? colors::kBlack : colors::kWhite);
        p.frame(ib, 1, colors::kBlack);
        const gemui::Color ink = expanded ? colors::kWhite : colors::kBlack;
        for (int i = 0; i < 4; ++i) {
            const int h = expanded ? 3 - i : i;
            p.fill({ib.x + 2 + i, ib.y + 6 - h, 1, 2 * h + 1}, ink);
            p.fill({ib.right() - 3 - i, ib.y + 6 - h, 1, 2 * h + 1}, ink);
        }
        p.fill({ib.x + 6, ib.y + 6, 3, 1}, ink);
    }
    // The bars numbered as played (Indus 26/11/2026 08:50): folded, the passes of the Loops before a bar counted;
    // expanded, the time line is the Song as played.
    const int bs = std::max(1, w_.barSteps());
    for (int b = w_.firstBar_; gx + (b - w_.firstBar_) * barW < r.right(); ++b) {
        const int x = gx + (b - w_.firstBar_) * barW;
        const bool major = b % every == 0;
        // Every 4th bar 2 px wide, as the overview's marks (Indus, 27/11/2026 10:26).
        p.fill({x, r.y + (major ? 3 : 12), b % 4 == 0 ? 2 : 1, major ? kBarsH - 3 : kBarsH - 12}, colors::kBlack);
        if (major) {
            const gemui::RawText raw;
            const int played = w_.playedOfShown(b * bs);  // the Loops folded counted
            p.text(std::to_string(played / bs + 1), x + 3, r.y + 2, 12, colors::kBlack);
        }
    }
    p.fill({r.x, r.y + kRulerH - 1, r.w, 1}, colors::kBlack);
    // The loop region (in the Bars ruler): a band at its bottom, black while Loop is on, a frame
    // otherwise; the cursor where Play starts, a triangle under the bar numbers. The strip under the bars:
    // the markers, a flag and their name, the one dragged at the entry under the pointer.
    p.text("Markers", r.x + 6, r.y + kBarsH, 12, colors::kBlack);
    {
        p.setClip(clipBefore.intersect(Rect{gx, r.y, std::max(0, r.right() - gx), r.h}));
        Rect c = w_.cycleRect();
        if (w_.cycleDrag_) {
            const int x0 = std::min(w_.cycleX0_, w_.cycleX1_), x1 = std::max(w_.cycleX0_, w_.cycleX1_);
            c = {x0, r.y + kBarsH - kLoopH, std::max(1, x1 - x0), kLoopH};
        }
        if (c.w > 0) {
            if (w_.m_.extras_.global.loop || w_.cycleDrag_) p.fill(c, colors::kBlack);
            else {
                p.fill(c, colors::kWhite);
                p.frame(c, 1, colors::kBlack);
            }
        }
        if (!w_.playing_ && !all.empty()) {
            const int cx = w_.stepX(w_.cursorStep_);
            for (int i = 0; i < 4; ++i) p.fill({cx - 3 + i, r.y + kBarsH - kLoopH - 4 + i, 7 - 2 * i, 1}, colors::kBlack);
        }
        if (const Rect m = w_.loopPointRect(); m.w > 0 && m.x < r.right()) {
            p.fill({m.x, m.y + 1, 2, m.h - 1}, colors::kBlack);
            p.fill({m.x + 2, m.y + 1, 3, 3}, colors::kBlack);
            const gemui::RawText raw;
            p.text("L:", m.x + 6, m.y, 12, colors::kBlack);
        }
        for (int i = 0; i < pr.song.size(); ++i) {
            Rect m = w_.markerRect(i);
            if (m.w == 0) continue;
            if (i == w_.markerDrag_ && w_.markerTo_ >= 0)
                for (const ArrangeWindow::Item& it : all)
                    if (it.entry == w_.markerTo_) {
                        m.x = w_.stepX(it.start);
                        break;
                    }
            if (m.x >= r.right()) continue;
            p.fill({m.x, m.y + 1, 2, m.h - 1}, colors::kBlack);
            p.fill({m.x + 2, m.y + 1, 3, 3}, colors::kBlack);
            const gemui::RawText raw;
            p.text(pr.song.entries[size_t(i)].marker, m.x + 6, m.y, 12, colors::kBlack);
        }
        // The Loops. Folded: a bracket at the bottom of the strip from the first entry replayed (an arrow back
        // there) to the Loop, the times the section plays in a tag, « x2 ». Expanded: where each pass replayed starts,
        // a tag « »2/2 » (the pass of its section's passes).
        for (size_t k = 0; k < all.size(); ++k) {
            const ArrangeWindow::Item& it = all[k];
            const int y = r.y + kRulerH - 4;
            const gemui::RawText raw;
            if (it.len == 0 && it.passes > 0 && !w_.loopOpen(it.entry)) {
                const int x0 = w_.stepX(it.from) + 1, x1 = w_.stepX(it.start) - 1;
                if (x1 < gx || x0 >= r.right()) continue;
                p.fill({x0, y, x1 - x0, 1}, colors::kBlack);
                p.fill({x1 - 1, y - 6, 2, 7}, colors::kBlack);
                for (int i = 0; i < 4; ++i) p.fill({x0 + i, y - i, 1, 2 * i + 1}, colors::kBlack);
                const std::string tag = "x" + std::to_string(it.passes);
                const int tw = int(gemui::Font::width(tag, 12)) + 4;
                p.fill({x1 - 1 - tw, y - 13, tw, 12}, colors::kBlack);
                p.text(tag, x1 - tw + 1, y - 13, 12, colors::kWhite);
            } else if (it.pass > 0 && (k == 0 || all[k - 1].pass != it.pass)) {
                const int x = w_.stepX(it.start);
                if (x >= r.right()) continue;
                const std::string tag = "\u00bb" + std::to_string(it.pass + 1) + "/" + std::to_string(it.passes);
                const int tw = int(gemui::Font::width(tag, 12)) + 4;
                p.fill({x, y - 13, tw, 12}, colors::kBlack);
                p.text(tag, x + 2, y - 13, 12, colors::kWhite);
            }
        }
        p.setClip(clipBefore.intersect(r));
    }
    // Song row: the entries, their label in the block.
    p.text("Song", r.x + 6, r.y + kRulerH + 4, 16, colors::kBlack);
    if (all.empty()) {
        p.text("The Song is empty: add patterns from the Song window (Ctrl+G).", gx + 8, r.y + kRulerH + 4, 16,
               colors::kBlack);
    }
    // The blocks inside the time line: one that starts before it does not cover the names.
    const Rect lineClip = clipBefore.intersect(Rect{gx, r.y, std::max(0, r.right() - gx), r.h});
    p.setClip(lineClip);
    for (int i = 0; i < int(all.size()); ++i) {
        const ArrangeWindow::Item& it = all[size_t(i)];
        const Rect b = w_.songBlockOf(it);
        if (b.right() < gx || b.x >= r.right()) continue;
        const ymseq::SongEntry& e = pr.song.entries[size_t(it.entry)];
        const bool sel = w_.entrySelected(it.entry) && w_.repSelected(it.entry, it.rep);  // its repeat
        const bool drop = w_.dragMoved_ && i == w_.dragTo_;
        if (it.len == 0) {  // a Loop: a mark
            if (it.passes > 0 && w_.loopOpen(it.entry)) {  // expanded: a thin rule, its passes after it
                p.fill({b.x + 2, b.y - 2, 2, b.h + 4}, colors::kBlack);
                continue;
            }
            p.fill(b, colors::kBlack);
            continue;
        }
        p.fill(b, sel ? colors::kBlack : colors::kWhite);
        p.frame(b, drop ? 2 : 1, colors::kBlack);
        if (it.pass > 0)  // a pass replayed, dotted
            for (int y = b.y + 1; y < b.bottom() - 1; y += 2)
                for (int x = b.x + 1 + (y & 2); x < b.right() - 1; x += 4) p.fill({x, y, 1, 1}, colors::kBlack);
        const gemui::RawText raw;
        std::string label = it.pattern ? patternLabel(entryPattern(e)) : e.kind == ymseq::SongKind::Rest ? "-" : "^";
        if (it.pattern && e.rep > 1) label += " " + std::to_string(it.rep + 1) + "/" + std::to_string(e.rep);
        if (it.pass > 0) label += " \u00bb" + std::to_string(it.pass + 1);  // its pass
        if (gemui::Font::width(label, 12) + 6 <= b.w)
            p.text(label, b.x + 3, b.y + 4, 12, sel ? colors::kWhite : colors::kBlack);
    }
    // The BPM row (« Tempo » before: Indus, 25/11/2026 09:12, point 14): each entry's tempo where it
    // starts, black when the entry has its own, grey when it follows the song's (or its BPM rows'); a click sets it.
    p.setClip(clipBefore.intersect(r));
    {
        const int ty = r.y + kRulerH + kSongH;
        p.fill({r.x, ty, r.w, 1}, kRowRule);
        p.text("BPM", r.x + 6, ty + 1, 12, w_.rowSliderLocked(false) ? gemui::rgb(0x80, 0x80, 0x80) : colors::kBlack);
        // Its slider and the value it sets, the TK row's below: grey where it is locked.
        const auto rowSlider = [&](bool tk) {
            const Rect sr = w_.rowSliderRect(tk);
            if (sr.w <= 0) return;
            const int lo = tk ? 1 : ArrangeWindow::kRowBpmMin, hi = tk ? int(ymengine::kSpeedMax) : ArrangeWindow::kRowBpmMax;
            const double v = std::clamp(w_.rowSliderValue(tk), double(lo), double(hi));
            // Locked, greyed like a disabled slider, with the row's name before it (Indus, 22/12/2026 04:51).
            const bool locked = w_.rowSliderLocked(tk);
            if (locked) p.beginOpacity(sr, gemui::kOpacitySliderOff);
            paintLevelSlider(p, sr, int(std::lround((v - lo) * 100 / (hi - lo))));
            if (locked) p.endOpacity();
            const gemui::RawText raw;
            p.text(w_.rowSliderText(tk), sr.right() + 5, sr.y - 3, 12,
                   w_.rowSliderLocked(tk) ? gemui::rgb(0x80, 0x80, 0x80) : colors::kBlack);
        };
        rowSlider(false);
        p.setClip(lineClip);
        const plugin::SongTimes& times = w_.times();
        int last = -1;
        for (int i = 0; i < int(all.size()); ++i) {
            const ArrangeWindow::Item& it = all[size_t(i)];
            if (it.len == 0 || it.rep > 0) continue;
            const ymseq::SongEntry& e = pr.song.entries[size_t(it.entry)];
            const int bpm = w_.entryTempo(it.entry, times);
            if (bpm == last && !e.bpm) continue;
            last = bpm;
            const int x = w_.stepX(it.start);
            if (x >= r.right()) break;
            const gemui::RawText raw;
            const std::string t = std::to_string(bpm);
            p.fill({x, ty + 3, 1, kTempoH - 5}, e.bpm ? colors::kBlack : kRowRule);
            p.text(t, x + 3, ty + 1, 12, e.bpm ? colors::kBlack : gemui::rgb(0x80, 0x80, 0x80));
        }
        p.setClip(clipBefore.intersect(r));
        // The TK row (Indus, 25/11/2026 09:12-09:34, point 14b), in Ticks timing: the ticks per line each entry
        // starts with, black when it sets its own, grey when the speed goes on.
        if (w_.tkShown()) {
            const int ky = ty + kTempoH;
            p.fill({r.x, ky, r.w, 1}, kRowRule);
            p.text("TK", r.x + 6, ky + 1, 12, colors::kBlack);
            rowSlider(true);
            p.setClip(lineClip);
            int lastTk = -1;
            for (int i = 0; i < int(all.size()); ++i) {
                const ArrangeWindow::Item& it = all[size_t(i)];
                if (it.len == 0 || it.rep > 0) continue;
                const ymseq::SongEntry& e = pr.song.entries[size_t(it.entry)];
                const int tk = e.speed > 0 ? e.speed
                               : size_t(it.entry) < times.entries.size() && times.entries[size_t(it.entry)].speedIn > 0
                                   ? times.entries[size_t(it.entry)].speedIn
                                   : int(w_.m_.extras_.global.speed);
                if (tk == lastTk && !e.speed) continue;
                lastTk = tk;
                const int x = w_.stepX(it.start);
                if (x >= r.right()) break;
                const gemui::RawText raw;
                p.fill({x, ky + 3, 1, kTkH - 5}, e.speed ? colors::kBlack : kRowRule);
                p.text(std::to_string(tk), x + 3, ky + 1, 12, e.speed ? colors::kBlack : gemui::rgb(0x80, 0x80, 0x80));
            }
            p.setClip(clipBefore.intersect(r));
        }
    }
    p.fill({r.x, gy - 2, r.w, 2}, colors::kBlack);
    // Track rows: header (number, name, M and S), then the blocks where the pattern plays something.
    for (int t = 0; t < w_.voices(); ++t) {
        const Rect h = w_.headRect(t);
        if (h.h <= 0) continue;  // hidden by the scroll (rows of the lanes between the tracks)
        if (Rect{r.x, h.y - h.h, r.w, 3 * h.h}.intersect(clipBefore).empty()) continue;  // far from the area
        const bool focus = t == w_.m_.cur_;
        // The header (name, M and S, meter, slider) only where the area meets it: the play head's strips leave it
        // out (optimisation review 27/11/2026, OU3). Its row is near the area already (the culling above).
        const bool headIn = clipBefore.x < h.right() + 4 && clipBefore.right() > h.x - 4;
        if (focus && headIn) p.fill(h, colors::kBlack);
        if (gemui::Color tint{}; headIn && w_.m_.trackTint(t, tint)) p.fill({h.x, h.y, 4, h.h}, tint);  // its colour
        const gemui::Color fg = focus ? colors::kWhite : colors::kBlack;
        if (headIn) {
            // The track's number, then its name; unnamed, its generator, as in the Piano Roll's title (translated).
            const bool own = w_.m_.trackNamed(t) || w_.m_.mode3();
            std::string name = own ? w_.m_.trackName(t) : w_.m_.seq_.fxName(t);
            const gemui::RawText raw(own);
            if (name == std::to_string(t + 1)) name.clear();
            const Rect ab = w_.autoRect(t);  // the show/hide button of its lanes
            while (!name.empty() && gemui::Font::width(name, 16) > kHeadW - 30 - 58 - (ab.w > 0 ? 16 : 0)) popChar(name);
            if (ab.w > 0) {
                // A triangle: down while its lanes show, right when hidden; a GEM button in the colour look.
                const bool shown = w_.autoShown(t);
                gemui::Color ink = fg;
                if (gemui::falconLook()) ink = gemui::gemButtonFace(p, ab, false);
                else {
                    p.fill(ab, focus ? colors::kBlack : colors::kWhite);
                    p.frame(ab, 1, fg);
                }
                const int cx = ab.x + ab.w / 2, cy = ab.y + ab.h / 2;
                for (int i = 0; i < 4; ++i) {
                    if (shown) p.fill({cx - 3 + i, cy - 2 + i, 7 - 2 * i, 1}, ink);
                    else p.fill({cx - 2 + i, cy - 3 + i, 1, 7 - 2 * i}, ink);
                }
            }
            // Centred in the row, whatever its height; up a little over the volume slider.
            const int ty = h.y + (h.h - 16) / 2 - w_.headLift(t);
            p.text(name, h.x + 30, ty, 16, fg);
            const gemui::RawText rawNumbers;
            p.text(std::to_string(t + 1), h.x + 6, ty, 16, fg);
            for (int k = 0; k < 2; ++k) {
                const Rect mb = w_.muteRect(t, k == 1);
                const bool on = w_.m_.iv(t, k ? plugin::Track::Solo : plugin::Track::Mute) != 0;
                // The colour look: GEM buttons of TOS 4.0x, raised, pressed while on (Indus, 16/11/2026 08:24).
                if (gemui::falconLook()) {
                    const gemui::Color ink = gemui::gemButtonFace(p, mb, on);
                    p.text(k ? "S" : "M", mb.x + 4, mb.y, 16, ink);
                    continue;
                }
                p.fill(mb, on ? colors::kBlack : colors::kWhite);
                p.frame(mb, 1, focus && !on ? colors::kWhite : colors::kBlack);
                p.text(k ? "S" : "M", mb.x + 4, mb.y, 16, on ? colors::kWhite : colors::kBlack);
            }
            // Its VU meter, left of M: from the bottom, as the Mixer's; a white frame on the focused row.
            if (const Rect vr = w_.vuRect(t); vr.w > 0) {
                w_.vu_.paint(p, vr, t, true);
                if (focus) p.frame(vr, 1, colors::kWhite);
            }
            // Its volume slider.
            if (const Rect lr = w_.levelRect(t); lr.w > 0) paintLevelSlider(p, lr, w_.m_.mix_.faderValue(t));
        }
        trackRule(p, r.x, h.bottom(), r.w);  // under the header too
        p.setClip(lineClip);
        const int trackOct = pr.tracks[size_t(t)].octave;
        // The octave stored is a code (0: the track's octave, -1: octave 0), as the Piano Roll reads it.
        const auto noteOf = [&](const ymseq::Lane& lane, int s) {
            return lane.pat[size_t(s)] + 12 * ymseq::octaveOf(lane.oct[size_t(s)], trackOct);
        };
        const Rect lineArea = p.clip();
        for (int i = 0; i < int(all.size()); ++i) {
            const ArrangeWindow::Item& it = all[size_t(i)];
            // A block, its frame and the dotted frame of an empty cell lie between x0 - 3 and x1 + 3: one outside the
            // area draws nothing there, and is not looked at (optimisation review 27/11/2026, OU3).
            if (const int x0 = w_.stepX(it.start), x1 = w_.stepX(it.start + it.len);
                x1 + 3 <= lineArea.x || x0 - 3 >= lineArea.right())
                continue;
            const Rect blk = w_.trackBlockOf(it, t, h);
            // A cell selected, or its whole column: a frame of 3 px; an empty one, dotted; the cell a drag of
            // another one would copy to, a dotted frame too.
            const bool sel = it.pattern && (w_.entrySelected(it.entry) || w_.cellSelected(it.entry, t)) &&
                             w_.repSelected(it.entry, it.rep);  // its repeat alone
            const bool target = w_.cellMoved_ && w_.cellTo_ == ArrangeWindow::Cell{it.entry, t} &&
                                (w_.cellToRep_ < 0 || w_.cellToRep_ == it.rep);
            if (blk.w <= 0) {
                if ((sel || target) && it.pattern) {
                    const int x0 = w_.stepX(it.start) + 1, x1 = w_.stepX(it.start + it.len) - 1;
                    const Rect c{x0, h.y + 2, std::max(2, x1 - x0), h.h - 4};
                    if (c.right() >= gx && c.x < r.right())
                        for (int k = 0; k < 2 * (c.w + c.h); k += 2) {
                            const int x = k < c.w ? c.x + k : k < c.w + c.h ? c.right() - 1 : k < 2 * c.w + c.h ? c.right() - 1 - (k - c.w - c.h) : c.x;
                            const int y = k < c.w ? c.y : k < c.w + c.h ? c.y + (k - c.w) : k < 2 * c.w + c.h ? c.bottom() - 1 : c.bottom() - 1 - (k - 2 * c.w - c.h);
                            p.fill({x, y, 1, 1}, colors::kBlack);
                        }
                }
                continue;
            }
            if (blk.right() < gx || blk.x >= r.right()) continue;
            const ymseq::SongEntry& se = pr.song.entries[size_t(it.entry)];
            const ymseq::Pattern& pat = pr.patterns[size_t(entryPattern(se))];
            const int tp = se.trackPattern(t);
            const int frameW = sel ? 3 : target ? 2 : 1;
            if (tp == ymseq::kSongTrackMute) {  // silent in this entry: a hatched empty block
                p.fill(blk, colors::kWhite);
                for (int d = 0; d < blk.w + blk.h; d += 4)
                    for (int y = 0; y < blk.h; ++y) {
                        const int x = d - y;
                        if (x >= 0 && x < blk.w) p.fill({blk.x + x, blk.y + y, 1, 1}, colors::kBlack);
                    }
                p.frame(blk, frameW, colors::kBlack);
                continue;
            }
            const ymseq::Pattern& own = pr.patterns[size_t(std::clamp(tp, 0, ymseq::kPatterns - 1))];
            const ymseq::Lane& lane = own.lane(t);
            gemui::Color tint{};
            // The track's colour, a little lighter so that the notes stand out (Indus, 27/11/2026 04:48,
            // « on éclaircit UN PEU en color et mono »).
            p.fill(blk, w_.m_.trackTint(t, tint) ? gemui::mix(colors::kWhite, tint, kNotesLift) : kBlockLight);
            p.frame(blk, frameW, colors::kBlack);
            // As the Session's clips (Indus, 25/11/2026 09:17, S6): the pattern's name in a corner (in reverse
            // video when it is another pattern's lane), its note of the Session a folded corner, its
            // text under the name in rows of 40 px and more.
            const ymseq::TrackSeq& tsq = pr.tracks[size_t(t)];
            const int ownLen = tsq.length > 0 && tsq.division < 0 ? std::min(tsq.length, ymseq::kSteps) : 0;
            const bool poly = ownLen > 0 && ownLen != pat.steps;
            const std::string tag = poly ? std::to_string(ownLen) + "/" + std::to_string(pat.steps) : std::string();
            int tagX = blk.x + 1;  // where the polymetry's tag goes: after the name shown
            {
                const gemui::RawText raw;
                // The Session's name of this clip in place of the pattern's (Indus, 23/12/2026 04:35, « 1+2 »),
                // cut so that the polymetry's tag keeps its room, never the tag.
                const auto& names = pr.session.names;
                const auto cn = names.find(ymseq::Project::SessionState::cellKey(t, tp));
                const std::string name = cn != names.end() && !cn->second.empty() ? cn->second
                                         : own.name.empty()                       ? patternLabel(tp)
                                                                                  : own.name;
                const int nw = int(gemui::Font::width(name, 12));
                const int tagRoom = tag.empty() ? 0 : int(gemui::Font::width(tag, 12)) + 4 + 4;
                if (blk.h >= 24 || tp != se.pat) {
                    std::string shown = name;
                    while (!shown.empty() && gemui::Font::width(shown, 12) + 6 + tagRoom > blk.w) popChar(shown);
                    if (!shown.empty()) {
                        const int sw = std::min(nw, int(gemui::Font::width(shown, 12)));
                        tagX = blk.x + 3 + sw + 4;
                        if (tp != se.pat) p.fill({blk.x + 1, blk.y + 1, sw + 4, 13}, colors::kBlack);
                        p.text(shown, blk.x + 3, blk.y + 1, 12, tp != se.pat ? colors::kWhite : colors::kBlack);
                    }
                }
                const auto& notes = pr.session.notes;
                if (const auto n = notes.find(ymseq::Project::SessionState::cellKey(t, tp)); n != notes.end() &&
                                                                                       !n->second.empty()) {
                    constexpr int kEar = 6;
                    for (int i = 0; i < kEar && blk.w > 2 * kEar; ++i)
                        p.fill({blk.right() - 1 - (kEar - i), blk.y + 1 + i, kEar - i, 1}, colors::kBlack);
                    if (blk.h >= 40) {
                        std::string note = n->second;
                        while (!note.empty() && gemui::Font::width(note, 12) + 6 > blk.w) popChar(note);
                        p.text(note, blk.x + 3, blk.y + 14, 12, colors::kBlack);
                    }
                }
            }
            if (const int pct = se.trackVolume(t); pct != 100) {  // the track's volume here, bottom right
                const gemui::RawText raw;
                const std::string v = std::to_string(pct) + "%";
                const int vw = int(gemui::Font::width(v, 12)) + 4;
                if (vw + 2 <= blk.w) {
                    p.fill({blk.right() - 1 - vw, blk.bottom() - 14, vw, 13}, colors::kBlack);
                    p.text(v, blk.right() - vw + 1, blk.bottom() - 14, 12, colors::kWhite);
                }
            }
            // Miniature: a bar per note as long as the note (its hold, as the Piano Roll draws it), 3 px high
            // (4 in rows of 40 px and more) and 2 px wide at least; its height by pitch over the room under the name
            // line (and the Session note's line), a single pitch in the middle.
            const bool named = blk.h >= 24 || tp != se.pat;
            const bool noted = blk.h >= 40 && pr.session.notes.count(ymseq::Project::SessionState::cellKey(t, tp)) &&
                               !pr.session.notes.at(ymseq::Project::SessionState::cellKey(t, tp)).empty();
            const int barH = blk.h >= 40 ? 4 : 3;
            const int top = blk.y + (noted ? 28 : named ? 15 : 2), bottom = blk.bottom() - 3;
            // A track with a loop of its own (polymetry, Indus, 22/12/2026 03:53): past its length the loop
            // plays again from its phase, as the Tracker's Centered shows it; those notes in grey, a dotted
            // rule where each loop ends, and its length over the pattern's in a tag after the pattern's name.
            const int ph = poly ? std::clamp(tsq.phase, 0, ownLen - 1) : 0;
            const auto srcOf = [&](int s) {  // the step of the lane that plays at step s of the block
                return !poly || s < ownLen ? s : ph + (s - ownLen) % std::max(1, ownLen - ph);
            };
            int lo = 1 << 20, hi = -(1 << 20);
            for (int s = 0; s < (poly ? std::min(ownLen, pat.steps) : pat.steps); ++s)
                if (lane.pat[size_t(s)] >= 0) {
                    const int n = noteOf(lane, s);
                    lo = std::min(lo, n);
                    hi = std::max(hi, n);
                }
            const int room = std::max(0, bottom - top - barH);  // y range of a bar's top
            const int steps = std::max(1, pat.steps);
            const auto colX = [&](int s) { return blk.x + 2 + (blk.w - 4) * s / steps; };
            const auto padAt = [&](int s) { return lane.pat[size_t(srcOf(s))]; };
            const auto tieAt = [&](int s) { return lane.tie[size_t(srcOf(s))]; };
            const gemui::Color grey = gemui::rgb(0x80, 0x80, 0x80);
            for (int s = 0; s < pat.steps; ++s) {
                if (padAt(s) < 0) continue;
                const int n = noteOf(lane, srcOf(s));
                int d = 1;  // its hold (LaneEditor::noteLenAt)
                if (tieAt(s))
                    while (s + d < pat.steps && padAt(s + d) < 0 && tieAt(s + d)) ++d;
                const int ny = hi == lo ? top + room / 2 : top + room - room * (n - lo) / (hi - lo);
                const int nx = colX(s);
                // A note right after it: a gap of 1 px between them, so that two notes alike that follow
                // each other stay two (Indus, 27/11/2026 04:49).
                const bool follows = s + d < pat.steps && padAt(s + d) >= 0;
                const int end = colX(s + d) - (follows ? 1 : 0);
                const int right = std::min(std::max(end, nx + (follows ? 1 : 2)), blk.right() - 2);
                if (right > nx && room >= 0 && bottom - top >= barH)
                    p.fill({nx, ny, right - nx, barH}, poly && s >= ownLen ? grey : colors::kBlack);
            }
            if (poly) {
                // Where each loop ends inside the block: a dotted rule.
                for (int e = ownLen; e < pat.steps; e += std::max(1, ownLen - ph)) {
                    const int x = colX(e);
                    for (int y = blk.y + 2; y < blk.bottom() - 2; y += 2) p.fill({x, y, 1, 1}, colors::kBlack);
                }
                const gemui::RawText raw;
                const int tw = int(gemui::Font::width(tag, 12)) + 4;
                // After the name shown, on its line.
                const int tx = named ? tagX : blk.x + 1;
                if (tx + tw + 2 <= blk.right()) {
                    p.fill({tx, blk.y + 1, tw, 13}, colors::kBlack);
                    p.text(tag, tx + 2, blk.y + 1, 12, colors::kWhite);
                }
            }
            if (it.pass > 0)  // a pass replayed, washed out with white dots
                for (int y = blk.y + 1; y < blk.bottom() - 1; ++y)
                    for (int x = blk.x + 1 + (y & 1); x < blk.right() - 1; x += 2) p.fill({x, y, 1, 1}, colors::kWhite);
        }
        p.setClip(clipBefore.intersect(r));
    }
    p.fill({gx - 2, r.y, 2, r.h}, colors::kBlack);
    // Where an entry dragged from another window goes, or one dragged here: a 3 px bar down the Song row and
    // the tracks.
    if (const int dx = w_.dropX(w_.extDrop_); dx >= gx && dx < r.right()) {
        p.setClip(lineClip);
        p.fill({dx - 1, r.y + kRulerH, 3, r.h - kRulerH}, colors::kBlack);
        p.setClip(clipBefore.intersect(r));
    }
    // The lasso: a dotted frame from where it was pressed to the pointer.
    if (w_.lasso_) {
        const int x0 = std::min(w_.lassoFrom_.x, w_.lassoTo_.x), x1 = std::max(w_.lassoFrom_.x, w_.lassoTo_.x);
        const int y0 = std::min(w_.lassoFrom_.y, w_.lassoTo_.y), y1 = std::max(w_.lassoFrom_.y, w_.lassoTo_.y);
        p.setClip(lineClip);
        for (int x = x0; x <= x1; x += 2) {
            p.fill({x, y0, 1, 1}, colors::kBlack);
            p.fill({x, y1, 1, 1}, colors::kBlack);
        }
        for (int y = y0; y <= y1; y += 2) {
            p.fill({x0, y, 1, 1}, colors::kBlack);
            p.fill({x1, y, 1, 1}, colors::kBlack);
        }
        p.setClip(clipBefore.intersect(r));
    }
    // Automation lanes: the parameter's name in the header, its curve over the time line; a point per value
    // set, the line between two (a switch or a choice in steps); the value before the first and after the last held.
    for (int k = 0; k < w_.lanes(); ++k) {
        const Rect lr = w_.laneRect(k);
        if (lr.h <= 0) continue;
        const ymseq::AutoLane& lane = pr.song.automation[size_t(k)];
        const bool tempo = lane.param == ymseq::kAutoTempo;
        const plugin::ParamSpec* spec =
            !tempo && lane.param >= 0 && lane.param < plugin::kParamCount ? &plugin::paramSpec(lane.param) : nullptr;
        const int track = spec ? spec->track : -1;
        gemui::Color tint{};
        const bool tinted = w_.m_.trackTint(track, tint);
        const Rect h{lr.x, lr.y, kHeadW - 2, lr.h};
        p.fill(h, kBlockFill);
        if (tinted) p.fill({h.x, h.y, 4, h.h}, tint);
        {
            const bool tk = lane.param == ymseq::kAutoTicks;
            std::string name = tempo ? std::string("BPM") : tk ? std::string("TK") : spec ? spec->name : std::string("?");
            const gemui::RawText raw(!tempo && !tk);
            // Under its track: indented, as a part of it.
            const int indent = w_.autoUnder() && track >= 0 ? 16 : 8;
            while (!name.empty() && gemui::Font::width(name, 12) > kHeadW - 6 - indent) popChar(name);
            p.text(name, h.x + indent, h.y + (h.h - 12) / 2, 12, colors::kBlack);
        }
        p.setClip(lineClip.intersect({gx, lr.y, r.right() - gx, lr.h}));
        p.fill({gx, lr.y, r.right() - gx, lr.h}, colors::kWhite);
        for (int x = gx; x < r.right(); x += 4) p.fill({x, lr.y + lr.h / 2, 1, 1}, kRowRule);  // the middle, dotted
        // The curve as it plays: its shapes sampled a pixel at a time; in steps where it is played a step at a time
        // (Authentic 3ch, Multi-PSG: a value per step) or for a switch or a choice.
        const bool stepped = w_.laneStepped(k);
        const bool perStep = !ymengine::studioMode(plugin::voiceMode(w_.m_.values()));
        const bool choice = spec && (spec->kind == plugin::ParamKind::Bool || spec->kind == plugin::ParamKind::Choice);
        const gemui::Color ink = tinted ? tint : colors::kBlack;
        if (!lane.points.empty()) {
            float lo = 0, hi = 1;
            w_.laneRange(k, lo, hi);
            int py = -1;
            // The columns of the clip only, from the one before it (where the line comes from; drawn outside the clip),
            // O13.
            const int xEnd = std::min(r.right(), p.clip().right());
            for (int x = std::max(gx, p.clip().x - 1); x < xEnd; ++x) {
                double st = w_.writtenStep(w_.stepAtXf(x));  // expanded: the curve again in each pass
                if (stepped && perStep) st = std::floor(st);
                const int y = yIn(lr, lo, hi, lane.valueAt(st, choice));
                if (py < 0) py = y;
                const int y0 = std::min(py, y), y1 = std::max(py, y);
                p.fill({x, y0, 1, y1 - y0 + 2}, ink);
                p.fill({x, y, 1, 2}, ink);
                py = y;
            }
            for (const ymseq::AutoPoint& pt : lane.points) {  // the points, over the line
                const int x = w_.stepX(w_.shownStep(pt.step)), y = yIn(lr, lo, hi, pt.value);
                p.fill({x - 3, y - 2, 7, 6}, colors::kWhite);
                p.frame({x - 3, y - 2, 7, 6}, 1, colors::kBlack);
            }
        }
        // Expanded: the passes replayed washed out, their points edited on the first pass.
        if (expanded)
            for (const ArrangeWindow::Item& it : all) {
                if (it.pass == 0 || it.len == 0) continue;
                const int x0 = std::max(gx, w_.stepX(it.start)), x1 = std::min(r.right(), w_.stepX(it.start + it.len));
                for (int y = lr.y + 1; y < lr.bottom() - 1; ++y)
                    for (int x = x0 + ((x0 + y) & 1); x < x1; x += 2) p.fill({x, y, 1, 1}, colors::kWhite);
            }
        p.setClip(clipBefore.intersect(r));
        trackRule(p, r.x, lr.bottom(), r.w);
    }
    // The frame of a grid controller's pads, inside the cells it covers (their tops under the BPM row).
    if (const Rect cf = w_.ctrlFrameRect(); !cf.empty()) {
        p.setClip(clipBefore.intersect(Rect{gx, gy, std::max(0, r.right() - gx), std::max(0, r.bottom() - gy)}));
        SessionGrid::paintFrame(p, cf.inset(4));
        p.setClip(clipBefore.intersect(r));
    }
    // The play head.
    // From the top of the Bars ruler (Indus, 20/11/2026 04:06) to the bottom.
    if (w_.playX_ >= gx && w_.playX_ < r.right()) p.fill({w_.playX_, r.y, 2, r.h}, colors::kBlack);
    p.setClip(clipBefore);
}

// A press, by zone: an automation lane (point, segment tension, menu), a track header (M, S, menu), the BPM and TK
// rows' headers (their menu), the ruler (the cursor, the loop region and its edges), the strip (markers, loop region),
// the BPM and TK rows, then on a track row the tools, a right edge (repeats; Alt: copies), a cell
// (select, drag a copy) or an empty place (lasso); on the Song row, an entry (its column) or a lasso.
void ArrangeView::mouseDown(const gemui::MouseEvent& e) {
    const Rect r = bounds();
    if (w_.expandRect().contains(e.pos)) {  // the view as played, or folded
        if (e.button == gemui::MouseButton::Left) w_.setExpanded(!w_.expanded());
        return;
    }
    if (const int loop = w_.loopTagAt(e.pos); loop >= 0 && e.button == gemui::MouseButton::Left) {
        w_.toggleLoop(loop);
        return;
    }
    w_.dragFrom_ = w_.dragTo_ = -1;
    w_.dragMoved_ = false;
    w_.cellFrom_ = w_.cellTrack_ = -1;
    w_.cellTo_ = {-1, -1};
    w_.cellToRep_ = -1;
    w_.cellMoved_ = false;
    // A curve: click, a point there (or the one pressed, to drag); right click, its menu; Alt + drag, the
    // tension of the segment pressed (its shape Curve).
    if (const int k = w_.laneAt(e.pos.y); k >= 0) {
        if (e.pos.x < r.x + kHeadW) {
            if (e.button == gemui::MouseButton::Right) w_.laneMenu(k, -1, e.pos);
            return;
        }
        const int param = w_.m_.extras_.seq.song.automation[size_t(k)].param;
        int pt = w_.lanePointAt(k, e.pos);
        if (e.button == gemui::MouseButton::Right) {
            w_.laneMenu(k, pt, e.pos);
            return;
        }
        w_.laneUndo_ = false;
        w_.laneTension_ = false;
        // Expanded: a pass replayed shows its section's curve, edited on its first pass.
        int pass = 0;
        const double written = w_.writtenStep(w_.stepAtXf(e.pos.x), &pass);
        if (pt < 0 && pass > 0) return;
        if (pt < 0 && e.mods.alt) {  // the segment under the pointer: its starting point
            const auto& pts = w_.m_.extras_.seq.song.automation[size_t(k)].points;
            const int step = int(std::lround(written));
            for (int i = int(pts.size()) - 2; i >= 0; --i)
                if (pts[size_t(i)].step <= step) {
                    pt = i;
                    break;
                }
            if (pt < 0) return;
            w_.laneTension_ = true;
            w_.laneTension0_ = pts[size_t(pt)].shape == ymseq::AutoShape::Curve ? pts[size_t(pt)].tension : 0;
            w_.laneY0_ = e.pos.y;
        } else if (pt < 0) {  // a new point, the value under the pointer, on the grid
            const int step = w_.snapStep(written);
            const float v = w_.laneValue(k, e.pos.y);
            w_.m_.song_.edit([&](ymseq::Song& g) {
                if (ymseq::AutoLane* l = g.lane(param)) l->set(step, v);
            });
            w_.laneUndo_ = true;
            const auto& pts = w_.m_.extras_.seq.song.automation[size_t(k)].points;
            for (int i = 0; i < int(pts.size()); ++i)
                if (pts[size_t(i)].step == step) pt = i;
        }
        w_.laneDrag_ = k;
        w_.lanePoint_ = pt;
        repaint();
        return;
    }
    // The BPM row and the TK row: a click sets the entry's value; right click, the row's menu (its
    // curve), on its header too.
    const int rowsTop = r.y + kRulerH + kSongH;
    if (e.pos.y >= rowsTop && e.pos.y < r.y + w_.tracksTop()) {
        const bool tk = e.pos.y >= rowsTop + kTempoH;
        if (e.button == gemui::MouseButton::Right) {
            w_.rowMenu(tk, e.pos);
            return;
        }
        // The row's slider: the song's tempo or its ticks per line, dragged.
        if (const Rect sr = w_.rowSliderRect(tk); sr.contains(e.pos) && e.button == gemui::MouseButton::Left) {
            if (w_.rowSliderLocked(tk)) return;
            w_.rowDrag_ = tk ? 1 : 0;
            w_.dragRowSlider(e.pos.x);
            return;
        }
        if (e.pos.x < r.x + kHeadW) return;
        if (const int item = w_.itemAt(e.pos.x); item >= 0) tk ? w_.tkAt(item) : w_.tempoAt(item);
        return;
    }
    if (e.pos.x < r.x + kHeadW) {
        const int t = w_.trackAt(e.pos.y);
        if (t < 0) return;
        if (w_.autoRect(t).contains(e.pos) && e.button == gemui::MouseButton::Left) {
            w_.toggleAuto(t, e.mods.ctrl);
            return;
        }
        for (int k = 0; k < 2; ++k)
            if (w_.muteRect(t, k == 1).contains(e.pos)) {
                w_.toggleMix(t, k == 1);
                return;
            }
        if (const Rect lr = w_.levelRect(t); lr.contains(e.pos)) {  // its volume slider
            if (e.button == gemui::MouseButton::Right) {  // the menu of the Mixer's fader
                w_.m_.mix_.faderMenu(t, e.pos);
                return;
            }
            if (e.button != gemui::MouseButton::Left) return;
            w_.levelDrag_ = t;
            w_.m_.mix_.setFader(t, levelSliderValue(lr, e.pos.x), true);
            repaint(w_.headRect(t));
            return;
        }
        w_.m_.focusTrack(t);
        repaint();
        if (e.button == gemui::MouseButton::Right) w_.headMenu(t);
        return;
    }
    const int item = w_.itemAt(e.pos.x);
    // The ruler (Indus 25/11/2026 09:12, point 13): an edge of the loop region dragged; a drag elsewhere, a new
    // loop region; a click, the cursor (stopped), the play head (the Song playing), Loop on or off (on the region).
    if (e.pos.y < r.y + kBarsH) {
        if (e.button == gemui::MouseButton::Right) {
            w_.stripMenu(item, e.pos);
            return;
        }
        w_.loopEdge_ = -1;
        w_.rulerPress_ = std::max(0, item) + 1;  // a press (0: none)
        w_.rulerMoved_ = false;
        w_.cycleX0_ = w_.cycleX1_ = e.pos.x;
        // An edge of the loop region: dragged once the pointer moved more than 3 px (review 25/11/2026, S-8; a
        // click there is a click on the ruler), the other edge staying, the region drawn from it.
        if (const Rect c = w_.cycleRect(); c.w > 0 && e.pos.y >= c.y - 4) {
            if (std::abs(e.pos.x - c.x) <= 3) w_.loopEdge_ = 0;
            else if (std::abs(e.pos.x - c.right()) <= 3) w_.loopEdge_ = 1;
            if (w_.loopEdge_ >= 0) w_.cycleX0_ = w_.loopEdge_ == 0 ? c.right() : c.x;
        }
        return;
    }
    if (e.pos.y < r.y + kRulerH) {  // the strip: a marker dragged, the loop region drawn, the menu
        if (e.button == gemui::MouseButton::Right) {
            w_.stripMenu(item, e.pos);
            return;
        }
        for (int i = 0; i < w_.m_.extras_.seq.song.size(); ++i)
            if (w_.markerRect(i).contains(e.pos)) {
                w_.markerDrag_ = i;
                w_.markerTo_ = -1;
                return;
            }
        w_.cycleDrag_ = true;
        w_.cycleX0_ = w_.cycleX1_ = e.pos.x;
        return;
    }
    const int t = w_.trackAt(e.pos.y);
    if (e.button == gemui::MouseButton::Right) {
        if (item >= 0) w_.blockMenu(item, t, e.pos);
        else if (e.pos.x >= r.x + kHeadW && e.pos.y >= r.y + kRulerH) {  // after the Song's end: the patterns to add
            const int n = w_.m_.extras_.seq.song.size();
            w_.addMenu(e.pos, n - 1);
        }
        return;
    }
    const auto all = w_.items();
    const bool songRow = e.pos.y < r.y + kRulerH + kSongH;
    // The tools Draw and Erase on a track row: a stroke, one undo step.
    if (!songRow && t >= 0 && w_.tool_ != ArrangeWindow::Tool::Select) {
        w_.stroke_ = true;
        w_.strokeUndo_ = false;
        w_.strokeTrack_ = t;
        w_.strokeLast_ = {-1, -1};
        w_.strokeAt(e.pos.x);
        return;
    }
    // The block under the pointer: in the Song row, or the track's own (an empty place of a track's row is not one).
    const Rect blk = item < 0 ? Rect{} : songRow ? w_.songBlock(item) : w_.trackBlock(item, t);
    const bool onBlock = blk.w > 0 && blk.contains(e.pos);
    // The right edge of the last block of a pattern entry, 4 px, sets the repeats; looked for before the
    // item under the pointer, since a Loop mark at the Song's end covers the last block's edge too. With Alt:
    // the cell's pattern copied on the cells after it (a track row), the entry copied after itself (the Song row).
    for (int i = 0; i < int(all.size()); ++i) {
        const auto& it = all[size_t(i)];
        if (!it.pattern || it.pass > 0 || (i + 1 < int(all.size()) && all[size_t(i + 1)].entry == it.entry)) continue;
        const Rect b = songRow ? w_.songBlockOf(it) : w_.trackBlockOf(it, t);  // not a copy of the list each (OU11)
        if (b.w > 0 && b.contains(e.pos) && e.pos.x >= b.right() - 4) {
            w_.resizeEntry_ = it.entry;
            w_.resizeUndo_ = false;
            w_.resizeAlt_ = e.mods.alt;
            w_.resizeTrack_ = songRow ? -1 : t;
            if (e.mods.alt) w_.resizeFrom_ = w_.m_.extras_.seq.song;
            return;
        }
    }
    if (songRow) {
        // The Song row: its column (Indus, 25/11/2026 09:12, point 5); Shift, the entries from the first clicked;
        // Ctrl, one added or taken out.
        if (item >= 0 && e.mods.shift) {
            w_.selectEntryRange(item);
            return;
        }
        w_.pressAlt_ = e.mods.alt;  // Alt: the whole group of repeats
        if (item >= 0 && e.mods.ctrl) {
            w_.toggleItem(item, !e.mods.alt);
            return;
        }
        if (!onBlock) {  // the lasso; a click without moving selects as before
            w_.lasso_ = true;
            w_.lassoFrom_ = w_.lassoTo_ = e.pos;
            w_.pressItem_ = item;
            w_.pressTrack_ = -1;
            return;
        }
        const int entry = all[size_t(item)].entry;
        // A block of a selection of several: they stay selected for a drag; a click alone selects it alone (mouseUp).
        w_.keepSel_ = w_.entrySelected(entry) && w_.repSelected(entry, all[size_t(item)].rep) &&
                      w_.m_.song_.selection().size() > 1;
        if (w_.keepSel_) {
            w_.sel_ = item;
            w_.selRep_ = all[size_t(item)].rep;
            w_.pressTrack_ = -1;
        } else w_.selectItem(item, -1, !e.mods.alt);
        w_.dragFrom_ = item;
        w_.dragAt_ = e.pos;
        return;
    }
    // A track row (Indus, 25/11/2026 09:12, point 4): the cell alone; Shift, the rectangle; Ctrl, in or out.
    const bool cell = item >= 0 && t >= 0 && all[size_t(item)].pattern;
    w_.pressAlt_ = e.mods.alt;  // Alt: the cells of the whole group of repeats
    const int rep = item >= 0 && !e.mods.alt ? all[size_t(item)].rep : -1;
    if (cell && (e.mods.shift || e.mods.ctrl)) {
        w_.selectCell(all[size_t(item)].entry, t, e.mods.shift, e.mods.ctrl, rep);
        return;
    }
    if (!onBlock) {  // the lasso of cells; a click without moving selects the cell (empty) there
        w_.lasso_ = true;
        w_.lassoFrom_ = w_.lassoTo_ = e.pos;
        w_.pressItem_ = item;
        w_.pressTrack_ = t;
        return;
    }
    const int entry = all[size_t(item)].entry;
    // A cell of several selected: they stay selected; a click alone selects it alone (mouseUp). A drag copies it onto
    // another cell.
    w_.keepSel_ = w_.cellSelected(entry, t) && w_.repSelected(entry, all[size_t(item)].rep) && w_.cells_.size() > 1;
    if (!w_.keepSel_) w_.selectCell(entry, t, false, false, rep);
    w_.sel_ = item;
    w_.cellFrom_ = entry;
    w_.cellTrack_ = t;
    w_.pressItem_ = item;
    w_.pressTrack_ = t;
    w_.dragAt_ = e.pos;
}

// Drag, by what the press started: a curve point, the ruler (loop region, its edges), a marker, a stroke of a tool, the
// right edge (repeats or copies), the lasso, an entry of the Song row (the drop target shown) or a cell (the cell it
// would be copied to).
void ArrangeView::mouseDrag(const gemui::MouseEvent& e) {
    if (w_.rowDrag_ >= 0) {  // the BPM or TK slider
        w_.dragRowSlider(e.pos.x);
        return;
    }
    if (w_.levelDrag_ >= 0) {  // a track's volume slider
        if (const Rect lr = w_.levelRect(w_.levelDrag_); lr.w > 0) {
            w_.m_.mix_.setFader(w_.levelDrag_, levelSliderValue(lr, e.pos.x), false);
            repaint(w_.headRect(w_.levelDrag_));
        }
        return;
    }
    if (w_.laneDrag_ >= 0 && w_.laneDrag_ < w_.lanes()) {  // a point of a curve, or its segment's tension
        const int k = w_.laneDrag_;
        auto& song = w_.m_.extras_.seq.song;
        const ymseq::AutoLane& lane = song.automation[size_t(k)];
        if (w_.lanePoint_ < 0 || w_.lanePoint_ >= int(lane.points.size())) return;
        if (!w_.laneUndo_) {
            w_.m_.song_.pushUndo();
            w_.laneUndo_ = true;
        }
        const int param = lane.param;
        const ymseq::AutoPoint old = lane.points[size_t(w_.lanePoint_)];
        if (w_.laneTension_) {
            const int t = std::clamp(w_.laneTension0_ + (e.pos.y - w_.laneY0_), -ymseq::kAutoTensionMax, ymseq::kAutoTensionMax);
            w_.m_.seq_.edit([&](plugin::NonParamState& st) {
                ymseq::Song& g = st.seq.song;
                if (ymseq::AutoLane* l = g.lane(param)) l->setShape(old.step, ymseq::AutoShape::Curve, t);
            });
        } else {
            // Between its neighbours, one step apart at least; on the grid.
            const auto& pts = lane.points;
            const int i = w_.lanePoint_;
            const int lo = i > 0 ? pts[size_t(i - 1)].step + 1 : 0;
            const int hi = i + 1 < int(pts.size()) ? pts[size_t(i + 1)].step - 1 : 1 << 20;
            int pass = 0;
            const double written = w_.writtenStep(w_.stepAtXf(e.pos.x), &pass);
            if (pass > 0) return;  // not into a pass replayed
            const int step = std::clamp(w_.snapStep(written), lo, std::max(lo, hi));
            const float v = w_.laneValue(k, e.pos.y);
            w_.m_.seq_.edit([&](plugin::NonParamState& st) {
                ymseq::Song& g = st.seq.song;
                if (ymseq::AutoLane* l = g.lane(param)) {
                    if (i >= int(l->points.size())) return;
                    ymseq::AutoPoint& p = l->points[size_t(i)];
                    p.step = step;
                    p.value = v;
                }
            });
        }
        repaint();
        return;
    }
    if (w_.rulerPress_ > 0) {  // a new loop region (or an edge of it, S-8), once moved
        if (!w_.rulerMoved_ && std::abs(e.pos.x - w_.cycleX1_) <= 3) return;
        w_.rulerMoved_ = w_.cycleDrag_ = true;
        if (w_.loopEdge_ >= 0) w_.rulerPress_ = 0;  // the edge's drag from here on
        w_.cycleX1_ = e.pos.x;
        repaint();
        return;
    }
    if (w_.cycleDrag_) {
        w_.cycleX1_ = e.pos.x;
        repaint();
        return;
    }
    if (w_.markerDrag_ >= 0) {
        const int to = w_.entryAtX(e.pos.x);
        if (to != w_.markerTo_) {
            w_.markerTo_ = to;
            repaint();
        }
        return;
    }
    if (w_.stroke_) {
        w_.strokeAt(e.pos.x);
        return;
    }
    if (w_.resizeEntry_ >= 0) {  // the repeats or the copies, one undo step for the whole drag
        if (!w_.resizeUndo_) {
            w_.m_.song_.pushUndo();
            w_.resizeUndo_ = true;
        }
        if (!w_.resizeAlt_) w_.setRepeatAt(w_.resizeEntry_, e.pos.x);
        else if (w_.resizeTrack_ >= 0) w_.extendCell(w_.resizeFrom_, w_.resizeEntry_, w_.resizeTrack_, e.pos.x);
        else w_.duplicateEntryTo(w_.resizeFrom_, w_.resizeEntry_, e.pos.x);
        return;
    }
    if (w_.lasso_) {
        w_.lassoTo_ = e.pos;
        repaint();
        return;
    }
    if (w_.cellFrom_ >= 0) {  // a cell dragged: the cell under the pointer, the target
        if (!w_.cellMoved_ && std::abs(e.pos.x - w_.dragAt_.x) <= 5 && std::abs(e.pos.y - w_.dragAt_.y) <= 5) return;
        w_.cellMoved_ = true;
        const int item = w_.itemAt(e.pos.x), t = w_.trackAt(e.pos.y);
        const auto all = w_.items();
        ArrangeWindow::Cell to{-1, -1};
        int toRep = -1;  // the repeat under the pointer alone, Alt pressed: all of them
        if (item >= 0 && t >= 0 && all[size_t(item)].pattern) {
            to = {all[size_t(item)].entry, t};
            if (!w_.pressAlt_) toRep = all[size_t(item)].rep;
        }
        if (to != w_.cellTo_ || toRep != w_.cellToRep_) {
            w_.cellTo_ = to;
            w_.cellToRep_ = toRep;
            repaint();
        }
        return;
    }
    if (w_.dragFrom_ < 0) return;
    if (!w_.dragMoved_ && std::abs(e.pos.x - w_.dragAt_.x) <= 5 && std::abs(e.pos.y - w_.dragAt_.y) <= 5) return;
    w_.dragMoved_ = true;
    // Over another window that shows the Song: it comes in front and shows where the entry goes.
    w_.otherDrop_ = w_.m_.songDragOver(e.pos, &w_);
    const int to = w_.otherDrop_ >= 0 ? -1 : w_.itemAt(e.pos.x);
    if (to != w_.dragTo_) {
        w_.dragTo_ = to;
        repaint();
    }
}

// Release: ends the gesture (the ruler clicked or the loop region drawn, a marker moved, the stroke ended, the lasso
// selected, the entry moved or the cell copied, a click on a block of a selection selects it alone).
void ArrangeView::mouseUp(const gemui::MouseEvent& e) {
    if (w_.rowDrag_ >= 0) {
        w_.rowDrag_ = -1;
        return;
    }
    if (w_.levelDrag_ >= 0) {
        w_.levelDrag_ = -1;
        return;
    }
    if (w_.laneDrag_ >= 0) {
        w_.laneDrag_ = w_.lanePoint_ = -1;
        w_.refresh();
        return;
    }
    if (w_.rulerPress_ > 0) {
        const int item = w_.rulerPress_ - 1;
        const bool moved = w_.rulerMoved_;
        w_.rulerPress_ = 0;
        w_.rulerMoved_ = w_.cycleDrag_ = false;
        w_.loopEdge_ = -1;
        if (moved) w_.setCycleSpan(w_.cycleX0_, e.pos.x);
        else if (const Rect c = w_.cycleRect(); c.w > 0 && c.contains(e.pos)) w_.m_.seq_.toggleLoop();
        else if (w_.locateAt(e.pos.x)) {
        } else if (w_.m_.seq_.playing()) {
            if (w_.itemAt(e.pos.x) >= 0) w_.playFrom(item);
        } else w_.placeCursor(e.pos.x);
        w_.refreshTransport();
        repaint();
        return;
    }
    if (w_.cycleDrag_) {  // a click without moving changes nothing
        w_.cycleDrag_ = false;
        const int edge = w_.loopEdge_;
        w_.loopEdge_ = -1;
        if (edge >= 0) w_.setCycleEdge(edge, e.pos.x);
        else if (std::abs(e.pos.x - w_.cycleX0_) > 3) w_.setCycleSpan(w_.cycleX0_, e.pos.x);
        repaint();
        return;
    }
    if (w_.markerDrag_ >= 0) {
        const int from = w_.markerDrag_, to = w_.markerTo_;
        w_.markerDrag_ = w_.markerTo_ = -1;
        if (to >= 0 && to != from) w_.moveMarker(from, to);
        repaint();
        return;
    }
    if (w_.stroke_) {
        w_.stroke_ = false;
        w_.strokeTrack_ = -1;
        w_.refresh();
        return;
    }
    if (w_.resizeEntry_ >= 0) {
        w_.resizeEntry_ = -1;
        w_.resizeAlt_ = false;
        w_.resizeTrack_ = -1;
        repaint();
        return;
    }
    if (w_.lasso_) {
        w_.lasso_ = false;
        const bool moved = std::abs(e.pos.x - w_.lassoFrom_.x) > 3 || std::abs(e.pos.y - w_.lassoFrom_.y) > 3;
        const auto all = w_.items();
        const int t = w_.pressTrack_, item = w_.pressItem_;
        if (t >= 0) {  // a track row: cells
            if (moved) w_.selectCellSpan(w_.lassoFrom_, e.pos);
            else if (item >= 0 && all[size_t(item)].pattern)
                w_.selectCell(all[size_t(item)].entry, t, false, false, w_.pressAlt_ ? -1 : all[size_t(item)].rep);
            else {
                w_.m_.song_.setSelection({}, w_.m_.song_.cursor());
                w_.cells_.clear();
                w_.sel_ = -1;
            }
        } else if (moved) w_.selectSpan(w_.lassoFrom_.x, e.pos.x);
        else if (item >= 0) w_.selectItem(item, -1, !w_.pressAlt_);
        else {
            w_.m_.song_.setSelection({}, w_.m_.song_.cursor());
            w_.cells_.clear();
            w_.sel_ = -1;
        }
        repaint();
        return;
    }
    if (w_.cellFrom_ >= 0) {  // a cell dropped onto another: its pattern copied there
        const int from = w_.cellFrom_, track = w_.cellTrack_;
        const ArrangeWindow::Cell to = w_.cellTo_;
        const int toRep = w_.cellToRep_;
        const bool moved = w_.cellMoved_;
        w_.cellFrom_ = w_.cellTrack_ = -1;
        w_.cellTo_ = {-1, -1};
        w_.cellToRep_ = -1;
        w_.cellMoved_ = false;
        if (moved && to.first >= 0) w_.copyCellTo(from, track, to.first, to.second, toRep);
        else if (!moved && w_.keepSel_) {
            const auto all = w_.items();
            const int it = w_.pressItem_;
            w_.selectCell(from, track, false, false,
                          !w_.pressAlt_ && it >= 0 && it < int(all.size()) ? all[size_t(it)].rep : -1);
        }
        w_.keepSel_ = false;
        repaint();
        return;
    }
    const int from = w_.dragFrom_, to = w_.dragTo_, other = w_.otherDrop_;
    const bool moved = w_.dragMoved_;
    w_.dragFrom_ = w_.dragTo_ = -1;
    w_.dragMoved_ = false;
    w_.otherDrop_ = -1;
    if (moved) w_.m_.songDragOver({-1 << 20, -1 << 20}, &w_);  // the other window's bar goes
    // Dropped on another window: a copy of the entry there, Shift: the entry itself.
    if (moved && from >= 0 && other >= 0) {
        const auto all = w_.items();
        if (from < int(all.size())) w_.m_.song_.dropEntry(all[size_t(from)].entry, -1, other, e.mods.shift);
        w_.keepSel_ = false;
        w_.refresh();
        repaint();
        return;
    }
    if (moved && from >= 0 && to >= 0) w_.moveEntry(from, to);
    else if (!moved && from >= 0 && w_.keepSel_) w_.selectItem(from, -1, !w_.pressAlt_);
    w_.keepSel_ = false;
    repaint();
}

bool ArrangeView::escapeCancels() const noexcept { return w_.dragFrom_ >= 0 && w_.dragMoved_; }

// The press ended without a release: every gesture dropped, nothing written (a stroke keeps what it painted).
void ArrangeView::mouseCancel() {
    w_.laneDrag_ = w_.lanePoint_ = -1;
    w_.levelDrag_ = -1;
    w_.rowDrag_ = -1;
    if (w_.dragMoved_) w_.m_.songDragOver({-1 << 20, -1 << 20}, &w_);
    w_.otherDrop_ = -1;
    w_.dragFrom_ = w_.dragTo_ = -1;
    w_.dragMoved_ = false;
    w_.lasso_ = false;
    w_.resizeEntry_ = -1;
    w_.resizeAlt_ = false;
    w_.resizeTrack_ = -1;
    w_.cycleDrag_ = false;
    w_.keepSel_ = false;
    w_.cellFrom_ = w_.cellTrack_ = -1;
    w_.cellTo_ = {-1, -1};
    w_.cellToRep_ = -1;
    w_.cellMoved_ = false;
    w_.stroke_ = false;
    w_.strokeTrack_ = -1;
    w_.rulerPress_ = 0;
    w_.rulerMoved_ = false;
    w_.loopEdge_ = -1;
    w_.markerDrag_ = w_.markerTo_ = -1;
    repaint();
}

// Double click: the strip, a marker's name; an empty place of the Song row, the patterns to add; a block, opened in the
// Piano Roll (on a track row, its cell's pattern).
void ArrangeView::mouseDoubleClick(const gemui::MouseEvent& e) {
    if (e.pos.x < bounds().x + kHeadW) {  // a track's volume slider: the fader's default
        for (const bool tk : {false, true})  // the value of the BPM or TK slider: typed
            if (w_.rowValueRect(tk).contains(e.pos)) {
                w_.rowValuePrompt(tk);
                return;
            }
        if (const int t = w_.trackAt(e.pos.y); t >= 0 && w_.levelRect(t).contains(e.pos)) {
            w_.m_.mix_.setFader(t, w_.m_.mix_.faderDefault(t), true);
            repaint(w_.headRect(t));
        }
        return;
    }
    if (e.pos.x < bounds().x + kHeadW || e.pos.y < bounds().y + kBarsH) return;
    if (e.pos.y < bounds().y + kRulerH) {  // the strip: the marker of the entry there
        if (const int i = w_.itemAt(e.pos.x); i >= 0) w_.markerPrompt(w_.items()[size_t(i)].entry);
        return;
    }
    const int item = w_.itemAt(e.pos.x);
    // An empty place (after the Song's end): the patterns to add there.
    if (item < 0) {
        const int n = w_.m_.extras_.seq.song.size();
        w_.addMenu(e.pos, n ? std::max(w_.entryBefore(e.pos.x), n - 1) : -1);
        return;
    }
    if (!w_.items()[size_t(item)].pattern) return;
    const bool songRow = e.pos.y < bounds().y + kRulerH + kSongH;
    if (!songRow && w_.tool_ != ArrangeWindow::Tool::Select) return;  // a stroke of Draw or Erase
    w_.openItem(item, songRow ? -1 : w_.trackAt(e.pos.y));
}

bool ArrangeView::mouseWheel(const gemui::WheelEvent& e) {
    // Ctrl+wheel (Indus, 15/11/2026 16:58): the zoom, up for wider bars, the bar under the
    // pointer kept under it (over the track heads, the first bar shown stays).
    if (e.mods.ctrl && e.mods.shift) {  // the tracks' height, up taller
        const double d = e.dy != 0 ? e.dy : e.dx;
        if (d != 0) w_.setRowSize(w_.rowSize_ + (d > 0 ? 1 : -1));
        return true;
    }
    if (e.mods.ctrl) {
        if (e.dy == 0) return true;
        const int gx = bounds().x + kHeadW;
        const int dxPx = std::max(0, e.pos.x - gx);
        const int before = ArrangeWindow::kZooms[size_t(w_.zoom_)];
        const int bar = w_.firstBar_ + dxPx / before;
        w_.setZoom(w_.zoom_ + (e.dy > 0 ? 1 : -1));
        const int after = ArrangeWindow::kZooms[size_t(w_.zoom_)];
        if (after != before) w_.scrollBars(bar - dxPx / after);
        return true;
    }
    const double dx = e.mods.shift ? e.dy : e.dx, dy = e.mods.shift ? 0.0 : e.dy;
    if (dx != 0) w_.scrollBars(w_.firstBar_ + (dx > 0 ? 1 : -1));
    if (dy != 0) w_.scrollTracks(w_.firstTrack_ + (dy > 0 ? 1 : -1));
    return true;
}

// Tooltip of the zone under p.
std::string ArrangeView::tipAt(gemui::Point p) const {
    const Rect r = bounds();
    if (w_.expandRect().contains(p))
        return w_.expanded() ? "Fold the Loops: each one a bracket with the times its entries play"
                             : "Show the Song as played: the entries each Loop plays again drawn after it";
    if (const int loop = w_.loopTagAt(p); loop >= 0)
        return w_.loopOpen(loop) ? "Click: fold this Loop, a bracket with the times its entries play"
                                 : "Click: show this Loop as played, the entries it plays again drawn after it";
    // A pass replayed (expanded): shown, edited on the entries as written.
    const int under = p.x >= r.x + kHeadW && p.y >= r.y + kRulerH ? w_.itemAt(p.x) : -1;
    const bool replayed = under >= 0 && w_.items()[size_t(under)].pass > 0;
    if (w_.laneAt(p.y) >= 0)
        return p.x < r.x + kHeadW ? "The parameter this curve of the Song sets over time. Right click: its menu"
               : replayed         ? "A Loop plays this part of the curve again: edit its points the first time it plays"
                                  : "Click: add a point. Drag a point: move it. Alt+drag: bend the line. Right click on a point: its shape";
    if (replayed && p.y < r.y + kRulerH + kSongH)
        return "Played again by the Loop before it (\u00bb2: the second time). Click: select the entry; what you change "
               "changes it everywhere";
    // The BPM row and the TK row.
    const int rowsTop = r.y + kRulerH + kSongH;
    if (p.y >= rowsTop && p.y < r.y + w_.tracksTop()) {
        const bool tk = p.y >= rowsTop + kTempoH;
        if (w_.rowSliderRect(tk).contains(p) || w_.rowValueRect(tk).contains(p)) {
            if (tk)
                return "The ticks per line of the song: the entries without their own follow them. Double click on "
                       "the value: type it";
            const ymengine::SeqClock clock = w_.m_.seqClock();
            return clock == ymengine::SeqClock::Midi   ? "The tempo comes from the MIDI clock"
                   : clock == ymengine::SeqClock::Host ? "The tempo comes from the host"
                   : w_.rowSliderLocked(false)
                       ? "Ticks timing: the tempo comes from the replay rate and the ticks per line"
                       : "The tempo of the song: the entries without their own follow it. Double click on the value: "
                         "type it";
        }
        if (p.x < r.x + kHeadW)
            return tk ? "The ticks per line of each entry (Sxx). Right click: automate them"
                      : "The tempo of each entry. Right click: automate it";
        return tk ? "The ticks per line of each entry (the Tracker's TK): in black its own, in grey the one it goes on "
                    "with. Click: set it. Right click: the menu"
                  : "The tempo of each entry: in black its own, in grey the one it goes on with. Click: set it. Right "
                    "click: the menu";
    }
    if (p.x < r.x + kHeadW) {
        const int t = w_.trackAt(p.y);
        if (t < 0) return {};
        if (w_.autoRect(t).contains(p))
            return "Show or hide the automation curves of this track. Ctrl+click: those of every track";
        if (w_.muteRect(t, false).contains(p)) return "Mute this track (the Mixer's M)";
        if (w_.muteRect(t, true).contains(p)) return "Solo this track (the Mixer's S)";
        if (w_.levelRect(t).contains(p))
            return "The track's volume (the Mixer's fader). Double click: its default. Right click: its menu";
        return "Click: focus the track";
    }
    if (p.y < r.y + kBarsH) {
        if (const Rect c = w_.cycleRect(); c.w > 0 && p.y >= c.y - 4 &&
                                           (std::abs(p.x - c.x) <= 3 || std::abs(p.x - c.right()) <= 3))
            return "Drag: move this edge of the loop region";
        if (const Rect c = w_.cycleRect(); c.contains(p)) return "The loop region. Click: Loop on or off";
        return "Click: the cursor, where Play starts (the Song playing: the play head goes there). Drag: the loop "
               "region. Right click: the menu";
    }
    if (p.y < r.y + kRulerH) {
        for (int i = 0; i < w_.m_.extras_.seq.song.size(); ++i)
            if (w_.markerRect(i).contains(p)) return "Drag: move this marker to another entry. Double click: rename it";
        if (w_.loopPointRect().contains(p)) return "Loop point: where the Song goes back to at its end";
        return "Drag: the loop region, played in a loop while Loop is on. Double click: a marker. Right click: the menu";
    }
    const int item = w_.itemAt(p.x);
    const bool songRow = p.y < r.y + kRulerH + kSongH;
    if (!songRow && w_.tool_ == ArrangeWindow::Tool::Draw)
        return "Draw: click or drag over the cells to make them play the current pattern";
    if (!songRow && w_.tool_ == ArrangeWindow::Tool::Erase) return "Erase: click or drag over the cells to make them silent";
    if (item < 0) return "Double click: add a pattern here. Drag: select the entries crossed";
    if (songRow)
        return "Click: select the entry (its column); Shift+click: up to here; Ctrl+click: add it or take it out. Double "
               "click: open it in the Piano Roll. Drag: move the selection; its right edge: the repeats (Alt: copies)";
    if (const int t = w_.trackAt(p.y); t >= 0) {
        const auto& all = w_.items();
        if (const int pat = w_.cellPattern(all[size_t(item)].entry, t); pat >= 0) {
            // The Session's name and note of this clip.
            const auto& ss = w_.m_.extras_.seq.session;
            const int key = ymseq::Project::SessionState::cellKey(t, pat);
            const auto nm = ss.names.find(key);
            const auto it = ss.notes.find(key);
            const std::string name = nm != ss.names.end() ? nm->second : std::string();
            const std::string note = it != ss.notes.end() ? it->second : std::string();
            if (!name.empty() && !note.empty()) return name + "\n" + note;
            if (!name.empty() || !note.empty()) return name.empty() ? note : name;
        }
    }
    return "Click: select this cell; Shift+click: the rectangle; Ctrl+click: add it or take it out. Double click: open "
           "it in the Piano Roll. Drag: copy it onto another cell; its right edge: the repeats (Alt: copies after it)";
}

// ---- The overview ----

Rect ArrangeMap::area() const {
    const Rect r = bounds();
    return {r.x + ArrangeView::kHeadW, r.y + 4, std::max(1, r.w - ArrangeView::kHeadW - 6), std::max(1, r.h - 8)};
}

int ArrangeMap::steps() const {
    return std::max({w_.songSteps(), w_.barsShown() * w_.barSteps(), 1});
}

Rect ArrangeMap::headStrip(int step) const {
    // 4 px: white, 2 px black, white, over the whole band; kept clear of the frame's edges so it shows at the Song's
    // start and end too.
    const Rect r = bounds(), a = area();
    const int x = std::clamp(a.x + int(int64_t(step) * a.w / steps()), a.x + 3, a.right() - 5);
    return {x - 3, r.y + 1, 8, r.h - 2};  // with room for its two triangles
}

void ArrangeMap::paint(gemui::Painter& p) {
    const Rect r = bounds();
    const Rect a = area();
    p.fill(r, colors::kWhite);
    p.text("Overview", r.x + 6, r.y + 2, 16, colors::kBlack);
    const ymseq::Project& pr = w_.m_.extras_.seq;
    const int T = steps(), n = w_.voices(), bs = std::max(1, w_.barSteps());
    const bool falcon = gemui::falconLook();
    const auto xAt = [&](int step) { return a.x + int(int64_t(step) * a.w / T); };
    // A line per track, where its pattern plays something in each block: the track's colour, black without one. Only
    // the tracks that play somewhere in the Song get a line, so that the lines stay apart.
    const auto plays = [&](const ymseq::SongEntry& e, int t) {
        const int tp = e.trackPattern(t);
        if (tp == ymseq::kSongTrackMute) return false;
        const ymseq::Pattern& pat = pr.patterns[size_t(std::clamp(tp, 0, ymseq::kPatterns - 1))];
        // A lane never written has no notes (OU4).
        return pat.lanes[size_t(t)] && pat.lane(t).hasNotes(pr.patterns[size_t(entryPattern(e))].steps);
    };
    const auto& all = w_.items();
    // The tracks each item plays, asked once per Song entry, its repeats and passes alike (OU5; review 27/11/2026,
    // OP7): bit t of played_[i]. The vectors kept from one paint to the next (OP8).
    static_assert(ymseq::kTracks <= 64);
    const size_t entries = pr.song.entries.size();
    byEntry_.assign(entries, ~uint64_t(0));
    played_.assign(all.size(), 0);
    for (size_t i = 0; i < all.size(); ++i) {
        const ArrangeWindow::Item& it = all[i];
        if (!it.pattern || it.len <= 0 || it.entry < 0 || size_t(it.entry) >= entries) continue;
        uint64_t& m = byEntry_[size_t(it.entry)];
        if (m == ~uint64_t(0)) {
            m = 0;
            for (int t = 0; t < n; ++t)
                if (plays(pr.song.entries[size_t(it.entry)], t)) m |= uint64_t(1) << t;
        }
        played_[i] = m;
    }
    uint64_t any = 0;
    for (const uint64_t m : played_) any |= m;
    // Each track's row (-1: none), and each row's top, height and colour, once (OP5).
    std::array<int, ymseq::kTracks> row{};
    row.fill(-1);
    int rows = 0;
    for (uint64_t m = any; m; m &= m - 1) row[size_t(std::countr_zero(m))] = rows++;
    const auto rowY = [&](int k) { return a.y + 1 + k * (a.h - 2) / std::max(1, rows); };
    struct Line {
        int y = 0, h = 0;
        gemui::Color c{};
    };
    std::array<Line, ymseq::kTracks> line{};
    lines_.fill({0, 0});
    for (uint64_t m = any; m; m &= m - 1) {
        const int t = std::countr_zero(m), k = row[size_t(t)];
        const int y0 = rowY(k), y1 = rowY(k + 1);
        // No line between them any more (Indus, 27/11/2026 23:32; grey or in relief before): side by
        // side in the Color look, their colours telling them apart; in mono 1 px of white apart when they are 3 px
        // high or more, or they would make one black band.
        const int sep = !falcon && y1 - y0 >= 3 ? 1 : 0;
        gemui::Color tint{};
        line[size_t(t)] = {y0, std::max(1, y1 - y0 - sep), w_.m_.trackTint(t, tint) ? tint : colors::kBlack};
        lines_[size_t(t)] = {y0, y1 - y0};
    }
    // A mark on the bars (Indus, 27/11/2026 10:14, 10:26 and 11:03): every 4 bars, as the thicker ticks of
    // the Bars ruler, or every 8, 16... where they would come closer than 6 px; a plain line, grey between the tracks'
    // lines and over them white in mono, dark grey all along in the Color look.
    marks_.clear();
    {
        int every = 4;
        while (every < 1024 && int64_t(every) * bs * a.w < int64_t(6) * T) every *= 2;
        for (int b = every; int64_t(b) * bs < T; b += every) marks_.push_back(xAt(b * bs));
    }
    // In mono, grey under the lines and white over them; in the Color look the same dark grey over and under: drawn
    // once, after the lines (OP4).
    if (!falcon)
        for (const int x : marks_) p.fill({x, a.y + 1, 1, a.h - 2}, gemui::Color{0xFF808080});
    const Rect clip = p.clip();
    for (size_t i = 0; i < all.size(); ++i) {
        const ArrangeWindow::Item& it = all[i];
        if (!played_[i]) continue;
        const int x0 = xAt(it.start), w = std::max(1, xAt(it.start + it.len) - x0);
        if (x0 + w <= clip.x || x0 >= clip.right()) continue;  // outside the area painted
        // The marks over this item, found once (OP3).
        const auto m0 = falcon ? marks_.end() : std::lower_bound(marks_.begin(), marks_.end(), x0);
        const auto m1 = falcon ? marks_.end() : std::lower_bound(m0, marks_.end(), x0 + w);
        for (uint64_t m = played_[i]; m; m &= m - 1) {  // the tracks it plays alone (OP6)
            const int t = std::countr_zero(m);
            const Line& l = line[size_t(t)];
            p.fill({x0, l.y, w, l.h}, l.c);
            // A loop of its own shorter than the pattern (polymetry, Indus, 22/12/2026 04:15): the part played
            // again in grey, as the blocks' notes, a notch of the band's white where each loop ends (none
            // closer than 3 px).
            const ymseq::TrackSeq& tsq = pr.tracks[size_t(t)];
            const int own = tsq.length > 0 && tsq.division < 0 ? tsq.length : 0;
            if (own > 0 && own < it.len) {
                const int gx = xAt(it.start + own);
                if (gx < x0 + w) p.fill({gx, l.y, x0 + w - gx, l.h}, kPolyGrey);
                const int ph = std::clamp(tsq.phase, 0, own - 1), loop = std::max(1, own - ph);
                if (int64_t(loop) * a.w >= int64_t(3) * T)
                    for (int e = own; e < it.len; e += loop) p.fill({xAt(it.start + e), l.y, 1, l.h}, colors::kWhite);
            }
            for (auto x = m0; x != m1; ++x) p.fill({*x, l.y, 1, l.h}, colors::kWhite);
        }
    }
    if (falcon)
        for (const int x : marks_) p.fill({x, a.y + 1, 1, a.h - 2}, gemui::Color{0xFF333333});
    p.frame(a, 1, colors::kBlack);
    // The part the time line shows: a black frame with a white one inside.
    const int v0 = std::clamp(xAt(w_.firstBar_ * bs), a.x, a.right() - 2);
    const int v1 = std::clamp(xAt((w_.firstBar_ + w_.barsShown()) * bs), v0 + 2, a.right());
    const Rect v{v0, r.y + 1, v1 - v0, r.h - 3};
    p.frame(v, 2, colors::kBlack);
    if (v.w > 4 && v.h > 4) p.frame({v.x + 2, v.y + 2, v.w - 4, v.h - 4}, 1, colors::kWhite);
    // The play head (Indus, 27/11/2026): 2 px black between two white lines, over the whole band, with a
    // triangle at its top and its bottom, so that it stands out of the tracks' black lines and of the frame; stopped,
    // the cursor where Play takes the Song up, the same with its black dashed, as the ruler's only with a Song
    // (review 27/11/2026, Q4).
    if (w_.playing_ ? w_.playStep_ >= 0 : !all.empty()) {
        const Rect h = headStrip(w_.playing_ ? w_.playStep_ : w_.cursorStep_);
        const int hx = h.x + 3;  // its 2 black px
        p.fill({hx - 1, h.y, 4, h.h}, colors::kWhite);
        if (w_.playing_) {
            p.fill({hx, h.y, 2, h.h}, colors::kBlack);
        } else {
            for (int y = h.y; y < h.bottom(); y += 4) p.fill({hx, y, 2, std::min(2, h.bottom() - y)}, colors::kBlack);
        }
        // The triangles, outlined white: 6, 4 and 2 px wide, pointing in (one loop, OP9).
        for (int i = 0; i < 4; ++i) {
            const int wo = 8 - 2 * i, yt = a.y + 1 + i, yb = a.bottom() - 2 - i;
            p.fill({hx + 1 - wo / 2, yt, wo, 1}, colors::kWhite);
            p.fill({hx + 1 - wo / 2, yb, wo, 1}, colors::kWhite);
            if (i < 3) {
                p.fill({hx + 2 - wo / 2, yt, wo - 2, 1}, colors::kBlack);
                p.fill({hx + 2 - wo / 2, yb, wo - 2, 1}, colors::kBlack);
            }
        }
    }
    p.fill({r.x, r.bottom() - 1, r.w, 1}, colors::kBlack);
}

void ArrangeWindow::repaintMapCursor(int from, int to) {
    if (!map_.visible() || playing_ || from == to) return;
    map_.repaint(map_.headStrip(from));
    map_.repaint(map_.headStrip(to));
}

int ArrangeMap::stepAt(int x) const {
    const Rect a = area();
    return int(int64_t(std::clamp(x - a.x, 0, a.w)) * steps() / a.w);
}

// The frame taken where it was pressed (Indus, 27/11/2026 09:42): inside it, it moves with the pointer without
// a jump; outside, it is centred there first, then follows.
void ArrangeMap::moveTo(int x) {
    const int bs = w_.barSteps();
    w_.scrollBars(int(std::lround(double(stepAt(x) - grab_) / bs)));
}

void ArrangeMap::mouseDown(const gemui::MouseEvent& e) {
    if (e.pos.x < area().x) return;
    if (w_.playing_) w_.followHeld_ = true;  // moved by hand while playing: it stays
    const int bs = w_.barSteps(), s = stepAt(e.pos.x);
    const int f0 = w_.firstBar_ * bs, f1 = (w_.firstBar_ + w_.barsShown()) * bs;
    if (s < f0 || s >= f1) w_.scrollBars(s / bs - w_.barsShown() / 2);
    grab_ = s - w_.firstBar_ * bs;
}

void ArrangeMap::mouseDrag(const gemui::MouseEvent& e) {
    if (grab_ >= 0) moveTo(e.pos.x);
}

void ArrangeMap::mouseUp(const gemui::MouseEvent&) { grab_ = -1; }

// The release lost (a modal box, another press): the frame let go (review 27/11/2026, Q2).
void ArrangeMap::mouseCancel() { grab_ = -1; }

std::string ArrangeMap::tipAt(gemui::Point p) const {
    if (p.x < area().x) return {};
    std::string tip = "The whole Song: drag the frame to move the view, or click elsewhere to centre it there";
    // The line of a track with a loop of its own: its length first.
    for (int t = 0; t < ymseq::kTracks; ++t) {
        const auto [y, h] = lines_[size_t(t)];
        if (h <= 0 || p.y < y || p.y >= y + h) continue;
        const ymseq::TrackSeq& tsq = w_.m_.extras_.seq.tracks[size_t(t)];
        if (tsq.length > 0 && tsq.division < 0)
            tip = "Own loop of " + std::to_string(tsq.length) + " steps\n" + tip;
        break;
    }
    return tip;
}

}  // namespace stym::pluginui
