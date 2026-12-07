// STYM2149 — pluginui: Polymetry window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/PolymetryWindow.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <sstream>

#include "gemui/Controls.h"
#include "gemui/Look.h"
#include "gemui/Menu.h"
#include "pluginui/IconData.h"
#include "pluginui/MainWindow.h"
#include "ymengine/Sequence.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Rect;
namespace colors = gemui::colors;

namespace {
constexpr double kPad = 8, kGap = 6;
constexpr int kPresetSteps[5] = {3, 5, 6, 7, 12};
constexpr const char* kPresetLabels[7] = {"3", "5", "6", "7", "12", "x2", "/2"};
constexpr const char* kRestartLabels[3] = {"Play", "Entry", "Pattern"};

// Repeated spaces collapsed to one (the menu labels of the resolutions, as the Resolution menu shows them).
std::string collapse(std::string_view s) {
    std::string out;
    for (char c : s)
        if (c != ' ' || out.empty() || out.back() != ' ') out += c;
    return out;
}

// A value with at most two decimals, without trailing zeros ("3", "1.5", "0.25").
std::string shortNumber(double v) {
    char b[32];
    // The decimal point whatever the locale.
    std::snprintf(b, sizeof b, "%s", gemui::formatDecimal("%.2f", v).c_str());
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

// The undo step of the window: a Grid step of `s` (every pattern, the Songs, the resolution and the timing,
// as MainWindow::undoEntryLike makes it) with the tracks' divisions, phases and restarts.
UndoEntry gridEntry(const plugin::NonParamState& s) {
    UndoEntry u;
    u.kind = UndoEntry::Kind::Grid;
    u.polymetry = true;
    const ymseq::Project& p = s.seq;
    u.index = s.global.resolution;
    u.timing = s.global.timing;
    u.patterns.assign(p.patterns.begin(), p.patterns.end());
    u.used = p.used;
    u.songs = p.allSongs();
    u.current = p.songIndex;
    for (int t = 0; t < ymseq::kTracks; ++t) {
        const ymseq::TrackSeq& ts = p.tracks[size_t(t)];
        u.lengths[size_t(t)] = ts.length;
        u.divisions[size_t(t)] = ts.division;
        u.phases[size_t(t)] = ts.phase;
        u.restarts[size_t(t)] = ts.restart;
    }
    return u;
}
}  // namespace

// ------------------------------------------------------------------------------------------------ LoopBar

void LoopBar::set(int step, int len) {
    if (step == step_ && len == len_) return;
    step_ = step;
    len_ = len;
    repaint();
}

void LoopBar::paint(gemui::Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    p.frame(r, 1, colors::kBlack);
    if (step_ < 0 || len_ <= 0) return;
    const int w = std::max(1, (r.w - 2) * (step_ + 1) / len_);
    p.fill({r.x + 1, r.y + 1, w, r.h - 2}, gemui::falconLook() ? gemui::rgb(0x00, 0x88, 0x00) : colors::kBlack);
}

// ------------------------------------------------------------------------------------------------ the window

PolymetryWindow::PolymetryWindow(MainWindow& main) : m_(main) {
    build();
    place({double(kX), double(kY), 480, 400});
}

void PolymetryWindow::build() {
    setTitle("POLYMETRY");
    unit_.setPopup(true);
    unit_.setId("polyUnit");
    unit_.setTip("Unit of the lengths: the track's own steps, beats or bars; 5/8 typed is five eighths");
    unit_.onClick = [this] { unitMenu(); };
    longer_.setPopup(true);
    longer_.setId("polyLonger");
    longer_.setTip("A longer loop: the steps after the old end left empty, or the loop repeated to fill them");
    longer_.onClick = [this] { longerMenu(); };
    shorter_.setPopup(true);
    shorter_.setId("polyShorter");
    shorter_.setTip("A shorter loop: the notes past the new end kept (heard again if it grows back) or cut");
    shorter_.onClick = [this] { shorterMenu(); };
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labUnit_, &unit_, &labLonger_, &longer_,
                                                                   &labShorter_, &shorter_, &labPresets_})
        add(*w);
    for (int k = 0; k < 7; ++k) {
        gemui::Button& b = presets_[size_t(k)];
        b.setText(kPresetLabels[k]);
        b.setId("polyPreset" + std::to_string(k));
        b.setTip(k < 5 ? "Give this length to the checked tracks, or to the focused one, in the unit shown"
                 : k == 5 ? "Double the length of the checked tracks, or of the focused one"
                          : "Halve the length of the checked tracks, or of the focused one");
        b.onClick = [this, k] { preset(k); };
        add(b);
    }
    fav_.setPopup(true);
    fav_.setId("polyFav");
    fav_.setTip("Lengths kept as favourites: add the focused track's, or give one to the checked tracks");
    fav_.onClick = [this] { favMenu(); };
    add(fav_);
    // The column titles in the 8x8 font (Indus, 19/11/2026).
    for (gemui::Label* l : {&hTrack_, &hLen_, &hGlobal_, &hDiv_, &hPhase_, &hRestart_, &hLoop_}) add(*l);
    for (int r = 0; r < kRows; ++r) {
        Row& w = rows_[size_t(r)];
        const std::string n = std::to_string(r);
        w.sel.setId("polySel" + n);
        w.sel.setTip("Checked: the presets and the values typed on a checked track go to every checked track");
        w.sel.onChange = [this, r](bool on) { setChecked(trackAt(r), on); };
        w.name.setId("polyName" + n);
        w.name.setRaw(true);
        w.name.setTip("Make this track the focused one");
        w.name.onClick = [this, r] { m_.focusTrack(trackAt(r)); };
        w.len.setId("polyLen" + n);
        w.len.setMinChars(5);
        w.len.setTip("The track's own length, in the unit shown (5/8: five eighths); it loops on it while the others "
                     "go on");
        w.len.onCommit = [this, r](const std::string& t) {
            // In beats or bars, each target gets the same time in its own steps.
            const int tr = trackAt(r);
            const auto typed = parseTyped(t);
            if (!typed || !stepsFor(tr, *typed)) return false;
            std::vector<std::pair<int, int>> lens;
            for (int k : targets(tr)) lens.push_back({k, stepsFor(k, *typed).value_or(1)});
            setLengths(lens);
            return true;
        };
        w.global.setId("polyGlobal" + n);
        w.global.setTip("Checked: the track follows the pattern's length; unchecked: a length of its own, the one played now");
        w.global.onChange = [this, r](bool on) {  // a check box under the Global title
            const int t = trackAt(r);
            setLength(t, on ? 0 : m_.seq_.proj().trackLength(t, m_.extras_.global.resolution));
        };
        w.div.setPopup(true);
        w.div.setId("polyDiv" + n);
        w.div.setTip("The length of the track's steps: the Song's resolution or one of its own");
        w.div.onClick = [this, r] { divMenu(trackAt(r), rows_[size_t(r)].div); };
        w.phase.setId("polyPhase" + n);
        w.phase.setMinChars(3);
        w.phase.setTip("Phase: the step the loop starts from, to slide it without moving the notes");
        w.phase.onCommit = [this, r](const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (!v) return false;
            setPhase(trackAt(r), int(std::lround(*v)));
            return true;
        };
        w.restart.setPopup(true);
        w.restart.setId("polyRestart" + n);
        w.restart.setTip("When the loop starts again: from the Play only, at each Song entry, or at each start of "
                         "the pattern");
        w.restart.onClick = [this, r] { restartMenu(trackAt(r), rows_[size_t(r)].restart); };
        w.bar.setId("polyBar" + n);
        w.bar.setTip("Where the track is in its loop");
        for (gemui::Widget* x : std::initializer_list<gemui::Widget*>{&w.sel, &w.name, &w.len, &w.global, &w.div,
                                                                       &w.phase, &w.restart, &w.bar})
            add(*x);
    }
    prev_.setId("polyPrev");
    prev_.setTip("The tracks before");
    prev_.onClick = [this] { setPage(page_ - 1); };
    next_.setId("polyNext");
    next_.setTip("The tracks after");
    next_.onClick = [this] { setPage(page_ + 1); };
    realign_.setId("polyRealign");
    listen_.setId("polyListen");
    listen_.setIcon(&icons::kSmallPlay.bitmap());
    listen_.setTip("Play the pattern in a loop to hear the tracks against each other (Space)");
    listen_.onClick = [this] { m_.seq_.togglePlay(); };
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&prev_, &pageLab_, &next_, &realign_, &listen_})
        add(*w);
    okCancel_.build(*this, "poly",
                    "Cancel: put back the tracks' lengths, steps, phases, restarts and notes as they were when the window "
                    "opened, then close it",
                    [this] { ok(); }, [this] { cancel(); });
    // The close box keeps the changes, as OK (with their undo step).
    onClose = [this] { finish(); };
}

void PolymetryWindow::show() {
    page_ = std::clamp(m_.cur_ / kRows, 0, std::max(0, (m_.voices() - 1) / kRows));
    // Opened again while open: the state to go back to stays the first one.
    if (!isOpen() || !before_) {
        forgetOpening();
        before_ = m_.extras_.seq.tracks;
    }
    open();
    refresh();
}

void PolymetryWindow::ok() {
    finish();
    close();
}

// One undo step for everything the window changed since it opened (Indus): the state as it is, the window's
// changes put back; none when it changed nothing.
void PolymetryWindow::finish() {
    if (!before_) return;
    auto then = std::make_unique<plugin::NonParamState>(m_.extras_);
    putBack(*then);
    UndoEntry e = gridEntry(*then);
    if (!(e == gridEntry(m_.extras_))) m_.seq_.ses().undo.push(std::move(e));
    forgetOpening();
}

void PolymetryWindow::forgetOpening() {
    before_.reset();
    touched_.fill(false);
    lanes_.clear();
    wrote_.clear();
}

// Only what the window changed comes back: the notes recorded meanwhile stay, `used` never shrinks. One undo
// step of the state before the Cancel, so that Undo brings the cancelled changes back.
void PolymetryWindow::cancel() {
    if (before_) {
        UndoEntry was = gridEntry(m_.extras_);
        m_.seq_.edit([this](plugin::NonParamState& s) { putBack(s, true); });
        if (!(was == gridEntry(m_.extras_))) m_.seq_.ses().undo.push(std::move(was));
    }
    forgetOpening();
    close();
}

void PolymetryWindow::forget() {
    forgetOpening();
    close();
}

void PolymetryWindow::putBack(plugin::NonParamState& s, bool keepRecorded) const {
    if (!before_) return;
    for (int t = 0; t < ymseq::kTracks; ++t) {
        if (!touched_[size_t(t)]) continue;
        const ymseq::TrackSeq& b = (*before_)[size_t(t)];
        ymseq::TrackSeq& ts = s.seq.tracks[size_t(t)];
        ts.length = b.length;
        ts.division = b.division;
        ts.phase = b.phase;
        ts.restart = b.restart;
        if (size_t(t) < s.tracks.size()) {
            ymengine::TrackSeq& e = s.tracks[size_t(t)].seq;
            e.length = b.length;
            e.division = b.division;
            e.phase = b.phase;
            e.restart = b.restart;
        }
    }
    for (const auto& [at, lane] : lanes_) {
        if (at.first < 0 || at.first >= ymseq::kPatterns || at.second < 0 || at.second >= ymseq::kTracks) continue;
        ymseq::LanePtr& now = s.seq.patterns[size_t(at.first)].lanes[size_t(at.second)];
        // Cancel: a lane changed since the window last wrote it (notes recorded or drawn meanwhile) is kept as it is,
        // those notes with it (review 22/11/2026, R61).
        if (keepRecorded) {
            const auto w = wrote_.find(at);
            const ymseq::LanePtr expected = w != wrote_.end() ? w->second : ymseq::LanePtr{};
            const bool same = now == expected || (now && expected && *now == *expected);
            if (!same) continue;
        }
        now = lane;
    }
}

// ---------------------------------------------------------------------------------------- preferences

PolymetryWindow::Unit PolymetryWindow::unit() const {
    const std::string u = m_.host_.preference("polyUnit", "steps");
    return u == "beats" ? Unit::Beats : u == "bars" ? Unit::Bars : Unit::Steps;
}
void PolymetryWindow::setUnit(Unit u) {
    m_.host_.setPreference("polyUnit", u == Unit::Beats ? "beats" : u == Unit::Bars ? "bars" : "steps");
    refresh();
}
bool PolymetryWindow::repeatLonger() const { return m_.host_.preference("polyLonger", "empty") == "repeat"; }
bool PolymetryWindow::cutShorter() const { return m_.host_.preference("polyShorter", "keep") == "cut"; }
void PolymetryWindow::setRepeatLonger(bool on) {
    m_.host_.setPreference("polyLonger", on ? "repeat" : "empty");
    refresh();
}
void PolymetryWindow::setCutShorter(bool on) {
    m_.host_.setPreference("polyShorter", on ? "cut" : "keep");
    refresh();
}

std::vector<int> PolymetryWindow::favourites() const {
    std::vector<int> out;
    std::stringstream ss(m_.host_.preference("polyFavs", ""));
    for (std::string item; std::getline(ss, item, ',');)
        if (const auto v = gemui::typedNumber(item); v && *v >= 1 && *v <= ymseq::kSteps) out.push_back(int(*v));
    return out;
}

// ---------------------------------------------------------------------------------------- units

double PolymetryWindow::stepsPerBeat(int t) const {
    const int div = m_.seq_.proj().tracks[size_t(t)].division;
    const int res = std::clamp<int>(m_.extras_.global.resolution, 0, ymengine::kSeqResolutions - 1);
    return ymengine::kStepsPerBeat[size_t(div >= 0 && div < ymengine::kSeqResolutions ? div : res)];
}
double PolymetryWindow::beatsPerBar() const {
    const auto& g = m_.extras_.global;
    return std::max(0.25, g.sigNum * 4.0 / std::max<int>(1, g.sigDen));
}

std::string PolymetryWindow::lengthText(int t) const {
    const int n = m_.seq_.proj().trackLength(t, m_.extras_.global.resolution);
    switch (unit()) {
    case Unit::Beats: return shortNumber(n / stepsPerBeat(t));
    case Unit::Bars: return shortNumber(n / stepsPerBeat(t) / beatsPerBar());
    default: return std::to_string(n);
    }
}

std::optional<PolymetryWindow::Typed> PolymetryWindow::parseTyped(const std::string& text) const {
    if (const size_t sl = text.find('/'); sl != std::string::npos) {  // a fraction of a whole note: 5/8, 3/4
        const auto a = gemui::typedNumber(text.substr(0, sl)), b = gemui::typedNumber(text.substr(sl + 1));
        if (!a || !b || *b <= 0) return std::nullopt;
        return Typed{*a * 4.0 / *b, true};
    }
    const auto v = gemui::typedNumber(text);
    if (!v) return std::nullopt;
    if (unit() == Unit::Steps) return Typed{*v, false};
    return Typed{unit() == Unit::Bars ? *v * beatsPerBar() : *v, true};
}

std::optional<int> PolymetryWindow::stepsFor(int t, const Typed& v) const {
    if (!v.beats) return std::clamp(int(std::lround(v.value)), 1, ymseq::kSteps);
    const long n = std::lround(v.value * stepsPerBeat(t));
    if (n < 1) return std::nullopt;
    return int(std::min<long>(n, ymseq::kSteps));
}

std::optional<int> PolymetryWindow::parseLength(int t, const std::string& text) const {
    const auto v = parseTyped(text);
    return v ? stepsFor(t, *v) : std::nullopt;
}

// ---------------------------------------------------------------------------------------- edits

std::vector<int> PolymetryWindow::targets(int t) const {
    std::vector<int> out;
    if (checked(t))
        for (int k = 0; k < m_.voices(); ++k)
            if (checked(k)) out.push_back(k);
    if (out.empty()) out.push_back(t);
    return out;
}

std::vector<int> PolymetryWindow::presetTargets() const {
    std::vector<int> out;
    for (int k = 0; k < m_.voices(); ++k)
        if (checked(k)) out.push_back(k);
    if (out.empty()) out.push_back(m_.cur_);
    return out;
}

void PolymetryWindow::setLength(int t, int n) {
    std::vector<std::pair<int, int>> lens;
    for (int k : targets(t)) lens.push_back({k, n});
    setLengths(lens);
}

void PolymetryWindow::setLengths(const std::vector<std::pair<int, int>>& lengths) {
    const int res = m_.extras_.global.resolution;
    const bool grow = repeatLonger(), cut = cutShorter();
    m_.seq_.edit([&](plugin::NonParamState& s) {
        for (const auto& [k, n] : lengths) {
            touch(k);
            const int oldOwn = s.seq.tracks[size_t(k)].length;
            const int nn = std::clamp(n, 0, ymseq::kSteps);
            s.seq.tracks[size_t(k)].length = nn;
            s.tracks[size_t(k)].seq.length = nn;
            const int now = s.seq.trackLength(k, res);
            // The track's loop in pattern q: its own length, or the one pattern q's length gives it (69: a
            // track that followed the pattern had in each pattern that pattern's length, not the current one's).
            const int division = s.seq.tracks[size_t(k)].division;
            const auto loopIn = [res, division](int own, int steps) {
                if (own > 0) return own;
                int p = 1, q = 1;
                return ymengine::seqDivision(res, division, p, q) ? ymengine::seqDivisionSteps(steps, p, q) : steps;
            };
            // The notes: the loop repeated after its old end, or those past its new end cut, in every pattern.
            for (int q = 0; q < ymseq::kPatterns; ++q) {
                ymseq::Pattern& pat = s.seq.patterns[size_t(q)];
                if (!s.seq.used.test(size_t(q)) || !pat.lanes[size_t(k)]) continue;
                const int was = loopIn(oldOwn, std::max(1, pat.steps)), len = loopIn(nn, std::max(1, pat.steps));
                if (!((len > was && grow) || (len < was && cut))) continue;
                // Cancel puts back this lane as it was before the window first changed it.
                if (before_) lanes_.try_emplace({q, k}, pat.lanes[size_t(k)]);
                if (len > was) {
                    pat.edit(k).repeat(was, len);
                } else {
                    ymseq::Lane& l = pat.edit(k);
                    for (int st = len; st < was; ++st) l.clearStep(st);
                }
                pat.compact();
                if (before_) wrote_[{q, k}] = pat.lanes[size_t(k)];  // what Cancel expects to find there (R61)
            }
            // The phase stays inside the loop.
            int& ph = s.seq.tracks[size_t(k)].phase;
            ph = std::min(ph, std::max(0, now - 1));
            s.tracks[size_t(k)].seq.phase = ph;
        }
    });
    refresh();
}

void PolymetryWindow::setDivision(int t, int div) {
    const std::vector<int> ts = targets(t);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        for (int k : ts) {
            touch(k);
            s.seq.tracks[size_t(k)].division = div;
            s.tracks[size_t(k)].seq.division = div;
        }
    });
    refresh();
}

void PolymetryWindow::setPhase(int t, int phase) {
    const int res = m_.extras_.global.resolution;
    const std::vector<int> ts = targets(t);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        for (int k : ts) {
            touch(k);
            const int len = s.seq.trackLength(k, res);
            const int ph = ((phase % len) + len) % len;  // -1: the last step
            s.seq.tracks[size_t(k)].phase = ph;
            s.tracks[size_t(k)].seq.phase = ph;
        }
    });
    refresh();
}

void PolymetryWindow::setRestart(int t, int restart) {
    const std::vector<int> ts = targets(t);
    m_.seq_.edit([&](plugin::NonParamState& s) {
        for (int k : ts) {
            touch(k);
            s.seq.tracks[size_t(k)].restart = restart;
            s.tracks[size_t(k)].seq.restart = restart;
        }
    });
    refresh();
}

void PolymetryWindow::preset(int k) {
    const int res = m_.extras_.global.resolution;
    // Every checked track, even when the focused one is not; each in its own steps for beats and bars.
    const std::vector<int> ts = presetTargets();
    std::vector<std::pair<int, int>> lens;
    if (k < 5) {
        const auto typed = parseTyped(std::to_string(kPresetSteps[k]));
        if (!typed) return;
        for (int x : ts)
            if (const auto n = stepsFor(x, *typed)) lens.push_back({x, *n});
    } else {
        // x2 and /2: each target from its own length.
        for (int x : ts) {
            const int cur = m_.seq_.proj().trackLength(x, res);
            lens.push_back({x, std::clamp(k == 5 ? cur * 2 : cur / 2, 1, ymseq::kSteps)});
        }
    }
    if (!lens.empty()) setLengths(lens);
}

void PolymetryWindow::setChecked(int t, bool on) {
    if (t < 0 || t >= int(sel_.size())) return;
    sel_[size_t(t)] = on;
    refresh();
}

void PolymetryWindow::setPage(int p) {
    const int pages = std::max(1, (m_.voices() + kRows - 1) / kRows);
    page_ = std::clamp(p, 0, pages - 1);
    refresh();
}

// ---------------------------------------------------------------------------------------- realignment

long long PolymetryWindow::realign() const {
    return m_.seq_.proj().realignSteps(m_.extras_.global.resolution, m_.voices());
}

std::string PolymetryWindow::realignText() const {
    const long long n = realign();
    if (n == 0) return "All tracks meet again after more than 65536 steps";
    const int res = std::clamp<int>(m_.extras_.global.resolution, 0, ymengine::kSeqResolutions - 1);
    const double bars = double(n) / ymengine::kStepsPerBeat[size_t(res)] / beatsPerBar();
    return "All tracks meet again after " + std::to_string(n) + " steps (" + shortNumber(bars) +
           (bars == 1 ? " bar)" : " bars)");
}

// ---------------------------------------------------------------------------------------- menus

void PolymetryWindow::unitMenu() {
    std::vector<gemui::MenuItem> items;
    static constexpr const char* kNames[] = {"Steps", "Beats", "Bars"};
    for (int i = 0; i < 3; ++i) {
        gemui::MenuItem m;
        m.label = kNames[i];
        m.pick = [this, i] { setUnit(Unit(i)); };
        items.push_back(std::move(m));
    }
    m_.popup(unit_, std::move(items), int(unit()));
}

void PolymetryWindow::longerMenu() {
    std::vector<gemui::MenuItem> items;
    for (int i = 0; i < 2; ++i) {
        gemui::MenuItem m;
        m.label = i ? "Repeat" : "Empty";
        m.pick = [this, i] { setRepeatLonger(i == 1); };
        items.push_back(std::move(m));
    }
    m_.popup(longer_, std::move(items), repeatLonger() ? 1 : 0);
}

void PolymetryWindow::shorterMenu() {
    std::vector<gemui::MenuItem> items;
    for (int i = 0; i < 2; ++i) {
        gemui::MenuItem m;
        m.label = i ? "Cut" : "Keep";
        m.pick = [this, i] { setCutShorter(i == 1); };
        items.push_back(std::move(m));
    }
    m_.popup(shorter_, std::move(items), cutShorter() ? 1 : 0);
}

void PolymetryWindow::divMenu(int t, gemui::Widget& anchor) {
    const int div = m_.seq_.proj().tracks[size_t(t)].division;
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem song;
    song.label = "Song's resolution";
    song.pick = [this, t] { setDivision(t, -1); };
    items.push_back(std::move(song));
    items.push_back(gemui::MenuItem::separatorItem());
    int checked = div < 0 ? 0 : -1;
    for (int k = 0; k < ymseq::kResolutionCount; ++k) {
        const int i = ymseq::kResolutionOrder[size_t(k)];
        if (k == ymseq::kResolutionSep) items.push_back(gemui::MenuItem::separatorItem());
        if (i == div) checked = 1 + k;  // counted among the entries, the separators left out (MenuList)
        gemui::MenuItem e;
        e.label = collapse(ymseq::kResolutions[size_t(i)].name);
        e.pick = [this, t, i] { setDivision(t, i); };
        items.push_back(std::move(e));
    }
    m_.popup(anchor, std::move(items), checked);
}

void PolymetryWindow::restartMenu(int t, gemui::Widget& anchor) {
    static constexpr const char* kNames[] = {"From the Play", "At each Song entry", "At each start of the pattern"};
    std::vector<gemui::MenuItem> items;
    for (int i = 0; i < 3; ++i) {
        gemui::MenuItem m;
        m.label = kNames[i];
        m.pick = [this, t, i] { setRestart(t, i); };
        items.push_back(std::move(m));
    }
    m_.popup(anchor, std::move(items), m_.seq_.proj().tracks[size_t(t)].restart);
}

void PolymetryWindow::favMenu() {
    const int t = m_.cur_;
    const int cur = m_.seq_.proj().trackLength(t, m_.extras_.global.resolution);
    std::vector<int> favs = favourites();
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem add;
    add.label = "Add " + std::to_string(cur) + " steps";
    add.disabled = std::find(favs.begin(), favs.end(), cur) != favs.end();
    add.pick = [this, cur] {
        std::vector<int> f = favourites();
        f.push_back(cur);
        std::sort(f.begin(), f.end());
        std::string s;
        for (int v : f) s += (s.empty() ? "" : ",") + std::to_string(v);
        m_.host_.setPreference("polyFavs", s);
    };
    items.push_back(std::move(add));
    if (!favs.empty()) items.push_back(gemui::MenuItem::separatorItem());
    for (int v : favs) {
        gemui::MenuItem m;
        m.label = std::to_string(v) + " steps";
        m.raw = true;
        m.pick = [this, v] {  // every checked track, even when the focused one is not
            std::vector<std::pair<int, int>> lens;
            for (int x : presetTargets()) lens.push_back({x, v});
            setLengths(lens);
        };
        items.push_back(std::move(m));
    }
    if (!favs.empty()) {
        items.push_back(gemui::MenuItem::separatorItem());
        gemui::MenuItem clr;
        clr.label = "Clear the favourites";
        clr.pick = [this] { m_.host_.setPreference("polyFavs", ""); };
        items.push_back(std::move(clr));
    }
    m_.popup(fav_, std::move(items), -1);
}

// ---------------------------------------------------------------------------------------- refresh, layout

void PolymetryWindow::refresh() {
    if (!isOpen()) return;
    const ymseq::Project& pr = m_.seq_.proj();
    const int n = m_.voices();
    page_ = std::clamp(page_, 0, std::max(0, (n - 1) / kRows));
    static constexpr const char* kUnits[] = {"Steps", "Beats", "Bars"};
    unit_.setText(kUnits[int(unit())]);
    longer_.setText(repeatLonger() ? "Repeat" : "Empty");
    shorter_.setText(cutShorter() ? "Cut" : "Keep");
    for (int r = 0; r < kRows; ++r) {
        Row& w = rows_[size_t(r)];
        const int t = trackAt(r);
        const bool shown = t < n;
        for (gemui::Widget* x : std::initializer_list<gemui::Widget*>{&w.sel, &w.name, &w.len, &w.global, &w.div,
                                                                       &w.phase, &w.restart, &w.bar})
            x->setVisible(shown);
        if (!shown) continue;
        const ymseq::TrackSeq& ts = pr.tracks[size_t(t)];
        w.sel.setChecked(checked(t));
        w.name.setText(m_.trackName(t));
        w.name.setSelected(t == m_.cur_);
        if (!w.len.editing()) w.len.setText(lengthText(t));
        w.len.setDim(ts.length <= 0);
        w.global.setChecked(ts.length <= 0);
        w.div.setText(ts.division < 0 ? std::string("Song") : collapse(ymseq::kResolutions[size_t(ts.division)].label));
        if (!w.phase.editing()) w.phase.setText(std::to_string(ts.phase));
        w.restart.setText(kRestartLabels[std::clamp(ts.restart, 0, 2)]);
    }
    const int first = page_ * kRows + 1, last = std::min(n, first + kRows - 1);
    pageLab_.setText("Tracks " + std::to_string(first) + "-" + std::to_string(last));
    prev_.setEnabled(page_ > 0);
    next_.setEnabled(last < n);
    realign_.setText(realignText());
    layout();
}

void PolymetryWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    if (!isOpen()) return;
    const auto& s = t.seq;
    listen_.setIcon(s.playing ? &icons::kSmallStop.bitmap() : &icons::kSmallPlay.bitmap());
    listen_.setOn(s.playing);
    for (int r = 0; r < kRows; ++r) {
        const int tr = trackAt(r);
        if (tr >= ymengine::kTracks) continue;
        rows_[size_t(r)].bar.set(s.playing ? s.trackStep[size_t(tr)] : -1, s.trackLen[size_t(tr)]);
    }
}

void PolymetryWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x0 = ox + 14;
    double y = oy + 32 + kPad;
    const double bh = unit_.naturalHeight();
    const auto label = [&](gemui::Label& l, double x) {
        l.setBox({x, y + std::round((bh - 16) / 2), l.naturalWidth(), 16});
        return x + l.naturalWidth() + kPad;
    };
    double x = label(labUnit_, x0);
    const double uw = std::max({unit_.widthFor("Steps"), unit_.widthFor("Beats"), unit_.widthFor("Bars")});
    unit_.setBox({x, y, uw, bh});
    x += uw + 2 * kPad;
    x = label(labLonger_, x);
    const double lw = std::max(longer_.widthFor("Empty"), longer_.widthFor("Repeat"));
    longer_.setBox({x, y, lw, bh});
    x += lw + 2 * kPad;
    x = label(labShorter_, x);
    const double sw = std::max(shorter_.widthFor("Keep"), shorter_.widthFor("Cut"));
    shorter_.setBox({x, y, sw, bh});
    double right = x + sw;
    y += bh + kGap;
    x = label(labPresets_, x0);
    for (gemui::Button& b : presets_) {
        b.setBox({x, y, b.naturalWidth(), bh});
        x += b.naturalWidth() + 2;
    }
    x += kPad;
    fav_.setBox({x, y, fav_.naturalWidth(), bh});
    right = std::max(right, x + fav_.naturalWidth());
    y += bh + kGap + 2;
    // Columns of the rows.
    const double adv = gemui::Font::advance(16);
    double nameW = 0;
    for (int r = 0; r < kRows; ++r) nameW = std::max(nameW, rows_[size_t(r)].name.widthFor(m_.trackName(trackAt(r))));
    nameW = std::max({nameW, 60.0, hTrack_.naturalWidth()});
    const double cSel = x0, cName = cSel + gemui::CheckBox::kBox + kPad, cLen = cName + nameW + kPad;
    // Each column at least as wide as its 8x8 title.
    const double lenW = std::max(5 * adv + 4, hLen_.naturalWidth()), cGlobal = cLen + lenW + kPad;
    const double gW = std::max<double>(gemui::CheckBox::kBox, hGlobal_.naturalWidth()), cDiv = cGlobal + gW + kPad;
    double dW = rows_[0].div.widthFor("Song");
    for (const auto& r : ymseq::kResolutions) dW = std::max(dW, rows_[0].div.widthFor(collapse(r.label)));
    dW = std::max(dW, hDiv_.naturalWidth());
    const double cPhase = cDiv + dW + kPad, phW = std::max(3 * adv + 4, hPhase_.naturalWidth()), cRestart = cPhase + phW + kPad;
    double rW = 0;
    for (const char* s : kRestartLabels) rW = std::max(rW, rows_[0].restart.widthFor(s));
    rW = std::max(rW, hRestart_.naturalWidth());
    const double cBar = cRestart + rW + kPad, barW = 80;
    hTrack_.setBox({cName, y, hTrack_.naturalWidth(), 12});
    hLen_.setBox({cLen, y, hLen_.naturalWidth(), 12});
    hGlobal_.setBox({cGlobal, y, hGlobal_.naturalWidth(), 12});
    hDiv_.setBox({cDiv, y, hDiv_.naturalWidth(), 12});
    hPhase_.setBox({cPhase, y, hPhase_.naturalWidth(), 12});
    hRestart_.setBox({cRestart, y, hRestart_.naturalWidth(), 12});
    hLoop_.setBox({cBar, y, hLoop_.naturalWidth(), 12});
    y += 12 + 4;
    const double rh = bh;
    for (int r = 0; r < kRows; ++r) {
        Row& w = rows_[size_t(r)];
        if (!w.name.visible()) continue;
        const double ty = y + std::round((rh - 16) / 2);
        w.sel.setBox({cSel, ty, double(gemui::CheckBox::kBox), 16});
        w.name.setBox({cName, y, nameW, rh});
        w.len.setBox({cLen, ty, lenW, 16});
        w.global.setBox({cGlobal + std::round((gW - gemui::CheckBox::kBox) / 2), ty, double(gemui::CheckBox::kBox), 16});
        w.div.setBox({cDiv, y, dW, rh});
        w.phase.setBox({cPhase, ty, phW, 16});
        w.restart.setBox({cRestart, y, rW, rh});
        w.bar.setBox({cBar, y + std::round((rh - 10) / 2), barW, 10});
        y += rh + 2;
    }
    right = std::max(right, cBar + barW);
    y += kGap;
    prev_.setBox({x0, y, prev_.naturalWidth(), bh});
    double px = x0 + prev_.naturalWidth() + kPad;
    const double plw = gemui::Font::width("Tracks 64-64", 16);
    pageLab_.setBox({px, y + std::round((bh - 16) / 2), plw, 16});
    px += plw + kPad;
    next_.setBox({px, y, next_.naturalWidth(), bh});
    const double lw2 = listen_.naturalWidth();
    listen_.setBox({right - lw2, y, lw2, bh});
    y += bh + kGap;
    realign_.setBox({x0, y, right - x0, 12});
    y += 12 + kGap + 4;
    // Cancel and OK centred under the rows, as in the boxes of GEM.
    y = okCancel_.layout(x0, right, y, bh);
    const double w = right - ox + kPad + 6;
    const double h = y + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    // No repaint of the whole window here: what moved or changed repaints itself (setBox, setText...).
}

std::optional<Rect> PolymetryWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "polyWin") return bounds();
    std::optional<Rect> out;
    std::function<void(const gemui::Widget&)> find = [&](const gemui::Widget& w) {
        if (out) return;
        if (w.id() == id && w.visible()) out = w.bounds();
        for (const gemui::Widget* c : w.children()) find(*c);
    };
    for (const gemui::Widget* c : children()) find(*c);
    return out;
}

}  // namespace stym::pluginui
