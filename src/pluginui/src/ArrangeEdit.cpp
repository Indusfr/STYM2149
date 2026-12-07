// STYM2149 — pluginui: Sequencer window, its cells and tools
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 25/11/2026 09:12 and 09:17 (« Tu implémentes tout ce que tu as proposé »): the Sequencer inspired by the
// Session. A cell is an entry of the Song on a track: selected one by one (S1), copied by a drag or onto another
// track of the same family (S2), dropped from the Session (S3), painted or erased (S4); the entries cut at the cursor
// and consolidated (S5); the cursor and the curves snapped to a grid (S8); the information text with the tempo, the
// ticks and the time (point 1); the TK row (point 14b). Every change is one undo step of the Song (SongWindow::pushUndo);
// the patterns a change creates stay after an undo, unused (Claude's choice PROPOSED).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "gemui/Language.h"
#include "gemui/Menu.h"
#include "plugincore/Mapping.h"
#include "pluginui/ArrangeWindow.h"
#include "pluginui/MainWindow.h"
#include "ymseq/Tables.h"
#include "ymseq/Timing.h"

namespace stym::pluginui {

namespace {
// An edit after isolateReps joins its undo step; the skip dropped when it is done.
struct UndoMerge {
    SongWindow& song;
    ~UndoMerge() { song.skipUndoOnce(false); }
};
}  // namespace

using gemui::Rect;

namespace {
// Steps of entry `entry` on the time line `all`: its first item's start and its last item's end; {-1, -1} without one.
std::pair<int, int> spanOf(const std::vector<ArrangeWindow::Item>& all, int entry) {
    int a = -1, b = -1;
    for (const ArrangeWindow::Item& it : all)
        if (it.entry == entry && it.pass == 0) {  // as written (expanded: not its passes replayed)
            if (a < 0) a = it.start;
            b = it.start + it.len;
        }
    return {a, b};
}
int clampPattern(int p) { return std::clamp(p, 0, ymseq::kPatterns - 1); }
constexpr int kSongEntriesMax = 65535;  // the entries a Song may have, the cells painted or pasted past its end
}  // namespace

// ------------------------------------------------------------------------------------- information

// The Song's times, computed again only when the Song, the timing or the sequencer's state (the patterns' lengths,
// BPM rows and Sxx: review 25/11/2026, S-13) changed.
const plugin::SongTimes& ArrangeWindow::times() const {
    // The globals the engine plays with: the tempo, the mode and the machine are parameters.
    const ymengine::GlobalParams g = plugin::toGlobal(m_.values_, m_.extras_.global);
    char key[200];
    std::snprintf(key, sizeof key, "%d %g %d %d %u %u %d %d %d %d %d %llu", int(g.timing), g.tempo, int(g.speed),
                  int(g.resolution), unsigned(g.vblHz), unsigned(g.vblMilliHz), int(g.sigNum), int(g.sigDen),
                  int(g.grooveLength), int(g.mode), int(g.ste), (unsigned long long)m_.extrasVersion_);
    std::string k = key;
    for (const uint8_t v : g.groove) k += char('a' + v % 26);
    if (k != timesKey_ || !(timesSong_ == m_.extras_.seq.song)) {
        timesKey_ = std::move(k);
        timesSong_ = m_.extras_.seq.song;
        times_ = plugin::songTimes(m_.extras_, g);
    }
    return times_;
}

// Bar and beat at the play head (the cursor when stopped): « Bar 5  Beat 3.2 (1/16) », the beat followed by the step
// in it and the resolution (Indus, 25/11/2026 09:12, point 1: « beat devrait avoir la valeur de résolution affichée
// derrière »; Claude's choice PROPOSED: the step in the beat, then the resolution's value in brackets).
// The item the engine plays: its entry and repeat, and expanded the pass played (the first when the time line
// has not that pass, as the loop region makes). The same as the play head (63).
const ArrangeWindow::Item* ArrangeWindow::playedItem(const std::vector<Item>& all) const {
    const Item* on = nullptr;
    for (const Item& it : all)
        if (it.entry == songPos_ && it.rep == songRep_ && it.len > 0 && (!on || it.pass == songPass_)) {
            on = &it;
            if (it.pass == songPass_) break;  // a folded Loop: its first pass, the only one
        }
    return on;
}

std::string ArrangeWindow::posText(bool compact) const {
    if (m_.extras_.seq.song.empty()) return {};
    int at = std::max(0, cursorStep_);
    if (playing_ && playX_ >= 0) {
        const auto& all = items();
        if (const Item* it = playedItem(all)) at = it->start + std::clamp(step_, 0, std::max(0, it->len - 1));
    }
    // Numbered as the ruler: as played (the passes of the Loops before it counted) in the folded view (63).
    at = playedOfShown(at);
    const int bar = at / barSteps() + 1, inBar = at % barSteps();
    const int beat = inBar / beatSteps() + 1, sub = inBar % beatSteps() + 1;
    const std::string reso(ymseq::kResolutions[size_t(std::clamp(m_.seq_.resolution(), 0, ymseq::kResolutionCount - 1))].label);
    // Compact, "7.3.1 (1/16)": when the words of the interface language do not fit before the buttons.
    if (compact) return std::to_string(bar) + "." + std::to_string(beat) + "." + std::to_string(sub) + " (" + reso + ")";
    return "Bar " + std::to_string(bar) + "  Beat " + std::to_string(beat) + "." + std::to_string(sub) + " (" + reso + ")";
}

// The tempo, the ticks per line (Ticks timing) and the time there: « BPM 125  Tk 6  0:12.3 ». Playing, the engine's
// tempo and speed; stopped, those the entry at the cursor starts with. Ticks timing: the tempo the ticks make.
std::string ArrangeWindow::posText2() const {
    const auto& all = items();
    if (all.empty()) return {};
    int at = std::max(0, cursorStep_);
    int entry = -1, rep = 0, inEntry = 0;
    const bool live = playing_ && playX_ >= 0;
    const Item* played = live ? playedItem(all) : nullptr;
    for (const Item& it : all)
        // Stopped, a Loop (no length) is not the entry at the cursor: the one after it, at the same step (S-14).
        if (live ? &it == played : it.len > 0 && at >= it.start && at < it.start + it.len) {
            if (live) at = it.start + std::clamp(step_, 0, std::max(0, it.len - 1));
            entry = it.entry;
            rep = it.rep;
            inEntry = rep * it.len + (at - it.start);
            break;
        }
    if (entry < 0) {  // at the Song's end: its last entry's end
        entry = all.back().entry;
        const auto [a, b] = spanOf(all, entry);
        inEntry = std::max(0, b - std::max(0, a));
    }
    const plugin::SongTimes& t = times();
    const ymengine::GlobalParams& g = m_.extras_.global;
    const bool ticks = tkShown();
    // Stopped: those of the entry's first line, its TK, BPM rows and the Song's curves included (S-12).
    const plugin::SongEntryTime* et0 = size_t(entry) < t.entries.size() ? &t.entries[size_t(entry)] : nullptr;
    int speed = 0;
    if (ticks) {
        const ymseq::SongEntry& e = m_.extras_.seq.song.entries[size_t(entry)];
        speed = live && playSpeed_ > 0      ? playSpeed_
                : et0 && et0->speedStart > 0 ? et0->speedStart
                : e.speed > 0                ? e.speed
                : et0 && et0->speedIn > 0    ? et0->speedIn
                                             : int(g.speed);
    }
    double bpm = ticks                         ? ymseq::ticksBpm(1000.0 / std::max(1e-6, m_.msPerTick()), speed, m_.seq_.resolution())
                 : live && playBpm_ > 0        ? playBpm_
                 : et0 && et0->bpmStart > 0    ? et0->bpmStart
                                               : double(entryTempo(entry, t));
    // The time: where the entry starts, and its part played, at the entry's own pace.
    double sec = 0;
    if (size_t(entry) < t.entries.size()) {
        const plugin::SongEntryTime& et = t.entries[size_t(entry)];
        const auto [a, b] = spanOf(all, entry);
        const int len = std::max(1, b - a);
        sec = et.start + et.seconds * std::clamp(double(inEntry) / len, 0.0, 1.0);
    }
    char clock[32];
    const long tenths = std::lround(std::max(0.0, sec) * 10);
    std::snprintf(clock, sizeof clock, "%ld:%02ld.%ld", tenths / 600, tenths / 10 % 60, tenths % 10);
    char tempo[16];
    if (std::abs(bpm - std::round(bpm)) < 0.05) std::snprintf(tempo, sizeof tempo, "%ld", std::lround(bpm));
    else std::snprintf(tempo, sizeof tempo, "%.1f", bpm);
    return ticks ? "BPM " + std::string(tempo) + "  Tk " + std::to_string(speed) + "  " + clock
                 : "BPM " + std::string(tempo) + "  " + clock;
}

// ------------------------------------------------------------------------------------- cells

bool ArrangeWindow::cellSelected(int entry, int track) const { return cells_.count({entry, track}) > 0; }

int ArrangeWindow::cellPattern(int entry, int track) const {
    const ymseq::Song& song = m_.extras_.seq.song;
    if (entry < 0 || entry >= song.size() || song.entries[size_t(entry)].kind != ymseq::SongKind::Pattern) return -2;
    return song.entries[size_t(entry)].trackPattern(track);
}

// Click: the cell alone; Shift: the rectangle from the first one clicked (pattern entries only); Ctrl: in or out. The
// Song window's selection is emptied (the column is not selected), the cell's pattern made current (not while the
// Song plays) and its track focused.
void ArrangeWindow::selectCell(int entry, int track, bool shift, bool ctrl, int rep) {
    const ymseq::Song& song = m_.extras_.seq.song;
    if (entry < 0 || entry >= song.size() || track < 0 || track >= voices()) return;
    // The repeat clicked alone when its entry has several; one repeat per entry: another one of the same
    // entry takes the whole group.
    const bool one = rep >= 0 && song.entries[size_t(entry)].rep > 1;
    if (shift && anchor_.first >= 0 && anchor_.first < song.size() && anchor_.second >= 0) {
        cells_.clear();
        oneRep_.clear();  // the rectangle: whole entries
        const int e0 = std::min(anchor_.first, entry), e1 = std::max(anchor_.first, entry);
        const int t0 = std::min(anchor_.second, track), t1 = std::max(anchor_.second, track);
        for (int e = e0; e <= e1; ++e)
            if (song.entries[size_t(e)].kind == ymseq::SongKind::Pattern)
                for (int t = t0; t <= t1; ++t) cells_.insert({e, t});
    } else if (ctrl) {
        const bool alone = std::none_of(cells_.begin(), cells_.end(), [&](const Cell& c) {
            return c.first == entry && c.second != track;
        });
        if (!cells_.erase({entry, track})) {
            cells_.insert({entry, track});
            if (!one) oneRep_.erase(entry);
            else if (alone) oneRep_[entry] = rep;
            else if (oneRep(entry) != rep) oneRep_.erase(entry);
        } else if (alone) {
            oneRep_.erase(entry);
        }
        anchor_ = {entry, track};
    } else {
        cells_ = {{entry, track}};
        anchor_ = {entry, track};
        oneRep_.clear();
        if (one) oneRep_[entry] = rep;
    }
    m_.song_.setSelection({}, entry);
    selRep_ = 0;
    for (int i = 0; const Item& it : items()) {
        if (it.entry == entry) {
            sel_ = i;
            break;
        }
        ++i;
    }
    const int pat = cellPattern(entry, track);
    if (pat >= 0 && !(m_.seq_.playing() && m_.extras_.global.songMode) && pat != m_.extras_.seq.current)
        m_.seq_.selectPattern(pat);
    if (track != m_.cur_) m_.focusTrack(track);
    view_.repaint();
}

bool ArrangeWindow::sameFamily(int a, int b) const {
    return MainWindow::generatorFamily(plugin::effectiveGenerator(m_.values(), a)) ==
           MainWindow::generatorFamily(plugin::effectiveGenerator(m_.values(), b));
}

bool ArrangeWindow::putCell(ymseq::Project& p, int entry, int track, int pat, int from) const {
    if (entry < 0 || entry >= p.song.size() || track < 0 || track >= voices()) return false;
    if (p.song.entries[size_t(entry)].kind != ymseq::SongKind::Pattern) return false;
    int q = pat < 0 ? ymseq::kSongTrackMute : clampPattern(pat);
    if (q >= 0 && from >= 0 && from != track) {
        if (!sameFamily(from, track)) return false;
        q = p.laneOnTrack(q, from, track);
        if (q < ymseq::kSongTrackMute) return false;  // no slot free
    }
    p.song.setTrackPattern({entry}, track, q);
    return true;
}

void ArrangeWindow::appendFor(ymseq::Project& p, int track, int pat) const {
    if (pat < 0 || p.song.size() >= kSongEntriesMax) return;
    ymseq::SongEntry e;
    e.pat = clampPattern(pat);
    // The other tracks of the mode silent, and those beyond it that the pattern holds something on (review 25/11/2026,
    // S-17: another mode with more tracks would play them).
    const ymseq::Pattern& q = p.patterns[size_t(e.pat)];
    for (int t = 0; t < ymseq::kTracks; ++t)
        if (t != track && (t < voices() || q.lanes[size_t(t)])) e.tracks[t] = ymseq::kSongTrackMute;
    p.ensure(e.pat);
    p.song.entries.push_back(std::move(e));
}

void ArrangeWindow::editProject(const std::function<void(ymseq::Project&)>& fn) {
    ymseq::Project p = m_.extras_.seq;
    const ymseq::SongEdit ed(p);  // the curves and the jumps follow the entries
    fn(p);
    ed.finish(p);
    if (p.song == m_.extras_.seq.song && p.used == m_.extras_.seq.used) return;
    // Bug review 26/11/2026: an edit that creates patterns (Consolidate, Split, a track's clip) is undone
    // with them, the patterns and the Songs in one step; the others, the Songs only.
    if (p.used != m_.extras_.seq.used) {
        UndoEntry probe;
        probe.kind = UndoEntry::Kind::Grid;
        m_.host_.session().undo.push(m_.undoEntryLike(probe));
    } else {
        m_.song_.pushUndo();
    }
    commitProject(p);
    seenSong_ = m_.extras_.seq.song;
    refreshBars();
    refresh();
}

// Review 25/11/2026, S-21: the Song, and only the patterns the edit created or changed, written over the
// host's state; a pattern changed there since the window last read it (notes recorded while the Song plays) is kept.
void ArrangeWindow::commitProject(const ymseq::Project& p) {
    const ymseq::Project& was = m_.extras_.seq;
    std::vector<int> slots;
    for (int k = 0; k < ymseq::kPatterns; ++k) {
        const ymseq::Pattern &a = p.patterns[size_t(k)], &b = was.patterns[size_t(k)];
        if (p.used.test(size_t(k)) != was.used.test(size_t(k)) || !a.sameContent(b) || a.name != b.name ||
            a.color != b.color)
            slots.push_back(k);
    }
    m_.seq_.edit([&p, &slots](plugin::NonParamState& st) {
        st.seq.song = p.song;
        for (const int k : slots) {
            st.seq.patterns[size_t(k)] = p.patterns[size_t(k)];
            st.seq.used.set(size_t(k), p.used.test(size_t(k)));
        }
    });
}

// The clipboard of the cells: each one's place from the first entry and track of the selection, its pattern and its
// track. Cut: the cells made silent.
void ArrangeWindow::copyCells(bool cut) {
    if (cells_.empty()) return;
    int e0 = 1 << 30, t0 = 1 << 30;
    for (const Cell& c : cells_) e0 = std::min(e0, c.first), t0 = std::min(t0, c.second);
    cellClip_.clear();
    for (const Cell& c : cells_)
        if (const int pat = cellPattern(c.first, c.second); pat >= -1)
            cellClip_.push_back({c.first - e0, c.second - t0, pat, c.second});
    if (cut) deleteCells();
}

// Paste at the first selected cell (or the first one clicked): each cell of the clipboard at its place from there, a
// track of the same family taking the lane; past the Song's end, entries added that play only those tracks.
void ArrangeWindow::pasteCells() {
    if (cellClip_.empty()) return;
    const UndoMerge merge{m_.song_};
    isolateReps();  // onto the repeat selected alone
    int e0 = anchor_.first, t0 = anchor_.second;
    if (!cells_.empty()) {
        e0 = 1 << 30, t0 = 1 << 30;
        for (const Cell& c : cells_) e0 = std::min(e0, c.first), t0 = std::min(t0, c.second);
    }
    if (e0 < 0 || t0 < 0) return;
    std::set<Cell> out;
    const auto clip = cellClip_;
    editProject([&](ymseq::Project& p) {
        for (const ClipCell& k : clip) {
            const int e = e0 + k.de, t = t0 + k.dt;
            if (t >= voices()) continue;
            if (e >= p.song.size()) {
                const int q = k.pat >= 0 && t != k.track ? (sameFamily(k.track, t) ? p.laneOnTrack(k.pat, k.track, t) : -3)
                                                         : k.pat;
                // Never past the Song's last entry (review 25/11/2026, S-16: appendFor adds none there).
                if (q < 0 || e >= kSongEntriesMax) continue;
                for (int n = p.song.size(); p.song.size() < e; n = p.song.size()) {  // the entries between, the same way
                    appendFor(p, t, q);
                    if (p.song.size() == n) break;
                }
                if (p.song.size() == e) appendFor(p, t, q);
                if (p.song.size() <= e) continue;
                out.insert({e, t});
                continue;
            }
            if (putCell(p, e, t, k.pat, k.track)) out.insert({e, t});
        }
    });
    if (!out.empty()) {
        cells_ = out;
        anchor_ = *out.begin();
    }
    view_.repaint();
}

// Delete: the selected cells silent (kSongTrackMute).
void ArrangeWindow::deleteCells() {
    if (cells_.empty()) return;
    const UndoMerge merge{m_.song_};
    isolateReps();  // the repeat selected alone silent, the others as they are
    const auto sel = cells_;
    editProject([&](ymseq::Project& p) {
        for (const Cell& c : sel) putCell(p, c.first, c.second, ymseq::kSongTrackMute, c.second);
    });
}

// Ctrl+D: the cells copied onto the entries right after them (as many as they span), selected there.
void ArrangeWindow::duplicateCells() {
    if (cells_.empty()) return;
    const UndoMerge merge{m_.song_};
    isolateReps();  // after the repeat selected alone
    int e0 = 1 << 30, e1 = -1, t0 = 1 << 30;
    for (const Cell& c : cells_) e0 = std::min(e0, c.first), e1 = std::max(e1, c.first), t0 = std::min(t0, c.second);
    const auto keepClip = cellClip_;
    copyCells(false);
    cells_.clear();
    anchor_ = {e1 + 1, t0};
    pasteCells();
    cellClip_ = keepClip;
}

// ------------------------------------------------------------------------------------- S2, S3

bool ArrangeWindow::copyCellTo(int fromEntry, int fromTrack, int toEntry, int toTrack, int toRep) {
    const int pat = cellPattern(fromEntry, fromTrack);
    if (pat < -1 || (fromEntry == toEntry && fromTrack == toTrack && toRep < 0)) return false;
    // The repeat dropped on alone: an entry of its own first; the cell copied from stays as it is.
    const UndoMerge merge{m_.song_};
    if (toRep >= 0) {
        const std::vector<int> to = isolateReps({{toEntry, toRep}}, false);
        if (toEntry >= 0 && toEntry < int(to.size())) toEntry = to[size_t(toEntry)];
        if (fromEntry >= 0 && fromEntry < int(to.size())) fromEntry = to[size_t(fromEntry)];
    }
    if (fromEntry == toEntry && fromTrack == toTrack) return false;
    bool done = false;
    const ymseq::Song before = m_.extras_.seq.song;
    editProject([&](ymseq::Project& p) { done = putCell(p, toEntry, toTrack, pat, fromTrack); });
    if (done && m_.extras_.seq.song != before) {
        cells_ = {{toEntry, toTrack}};
        anchor_ = {toEntry, toTrack};
        view_.repaint();
        return true;
    }
    return false;
}

// The cell's pattern on the cells of its track after it, up to x, from the Song as the drag started (going back takes
// them back); past the end, entries added that play only that track.
bool ArrangeWindow::extendCell(const ymseq::Song& from, int entry, int track, int x) {
    if (entry < 0 || entry >= from.size() || from.entries[size_t(entry)].kind != ymseq::SongKind::Pattern) return false;
    const int pat = from.entries[size_t(entry)].trackPattern(track);
    int pass = 0;
    const double step = writtenStep(stepAtXf(x), &pass);  // the Song as written (expanded)
    if (pass > 0) return false;
    ymseq::Project p = m_.extras_.seq;
    p.song = from;
    const auto all = itemsOf(p, from);
    int end = all.empty() ? 0 : all.back().start + all.back().len;
    for (int k = entry + 1; k < from.size(); ++k) {
        const int a = spanOf(all, k).first;
        if (a < 0 || a >= step) break;
        putCell(p, k, track, pat, track);
    }
    for (int guard = 0; pat >= 0 && end < step && guard < 4096; ++guard) {
        appendFor(p, track, pat);
        end += std::max(1, p.patterns[size_t(clampPattern(pat))].steps);
    }
    if (p.song == m_.extras_.seq.song) return false;
    commitProject(p);  // S-21
    seenSong_ = m_.extras_.seq.song;
    refresh();
    return true;
}

// The entry copied after itself as many times as its length fits up to x (separate entries, not repeats).
bool ArrangeWindow::duplicateEntryTo(const ymseq::Song& from, int entry, int x) {
    if (entry < 0 || entry >= from.size() || from.entries[size_t(entry)].kind != ymseq::SongKind::Pattern) return false;
    const auto all = itemsOf(m_.extras_.seq, from);
    const auto [a, b] = spanOf(all, entry);
    if (a < 0) return false;
    const int len = std::max(1, b - a);
    int pass = 0;
    const double to = writtenStep(stepAtXf(x), &pass);  // the Song as written (expanded)
    if (pass > 0) return false;
    const int n = std::clamp(int(std::lround((to - b) / len)), 0, 256);
    ymseq::Song next = from;
    ymseq::SongEntry copy = from.entries[size_t(entry)];
    copy.marker.clear();
    copy.restart = copy.cycleIn = copy.cycleOut = false;
    next.entries.insert(next.entries.begin() + entry + 1, size_t(n), copy);
    if (next == m_.extras_.seq.song) return false;
    // The copies after the entry are added or removed on the Song itself, so that the curves after them keep their
    // place in the music (49); a Song changed otherwise since the drag began is replaced as before.
    const int had = m_.extras_.seq.song.size() - from.size();
    m_.seq_.edit([&next, &copy, had, n, entry](plugin::NonParamState& st) {
        std::vector<ymseq::SongEntry>& es = st.seq.song.entries;
        if (had < 0 || entry + 1 + had > int(es.size())) {
            st.seq.song = next;
            return;
        }
        const ymseq::SongEdit ed(st.seq);
        const auto at = es.begin() + entry + 1;
        if (n > had) {
            ymseq::SongEntry c = copy;
            c.origin = {};
            es.insert(at, size_t(n - had), c);
        } else {
            es.erase(at, at + (had - n));
        }
        ed.finish(st.seq);
    });
    seenSong_ = m_.extras_.seq.song;
    refresh();
    return true;
}

// A clip of the Session dropped on the time line (S3): the cell of its row there plays it (a track of the same family
// takes its lane); past the end, an entry added that plays only that track.
bool ArrangeWindow::dropClip(int track, int pattern, gemui::Point at) {
    if (!isOpen() || pattern < 0 || track < 0 || track >= voices()) return false;
    const Rect v = view_.bounds();
    if (!v.contains(at) || at.x < v.x + ArrangeView::kHeadW || at.y < v.y + tracksTop()) return false;
    if (m_.desktop().widgetAt(at) != &view_) return false;  // another window over it
    // On a track row only (review 25/11/2026, S-19: a curve's row or the place under the tracks names none).
    const int t = trackAt(at.y);
    if (t < 0) return false;
    const int item = itemAt(at.x);
    const auto all = items();
    bool done = false;
    int entry = -1;
    editProject([&](ymseq::Project& p) {
        if (item >= 0) {
            if (!all[size_t(item)].pattern) return;
            entry = all[size_t(item)].entry;
            done = putCell(p, entry, t, pattern, track);
        } else if (at.x >= stepX(songSteps())) {
            const int q = t == track ? pattern : sameFamily(track, t) ? p.laneOnTrack(pattern, track, t) : -3;
            if (q < 0) return;
            entry = p.song.size();
            appendFor(p, t, q);
            done = true;
        }
    });
    if (done) {
        cells_ = {{entry, t}};
        anchor_ = {entry, t};
        view_.repaint();
    }
    return done;
}

// A scene of the Session dropped on the time line (S3): an entry of its pattern, before the entry under the point when
// it is in its first half, after it otherwise; past the end, at the end.
bool ArrangeWindow::dropScene(int pattern, gemui::Point at) {
    if (!isOpen() || pattern < 0 || pattern >= ymseq::kPatterns) return false;
    const Rect v = view_.bounds();
    if (!v.contains(at) || at.x < v.x + ArrangeView::kHeadW || at.y < v.y + ArrangeView::kBarsH) return false;
    if (m_.desktop().widgetAt(at) != &view_) return false;
    const auto all = items();
    const int n = m_.extras_.seq.song.size();
    int after = n - 1;
    if (const int item = itemAt(at.x); item >= 0) {
        const int entry = all[size_t(item)].entry;
        const auto [a, b] = spanOf(all, entry);
        after = at.x < (stepX(a) + stepX(b)) / 2 ? entry - 1 : entry;
    } else if (n && at.x < stepX(0)) {
        after = -1;
    }
    insertPattern(after, pattern);
    return true;
}

// ------------------------------------------------------------------------------------- S4: tools

void ArrangeWindow::setTool(Tool t) {
    tool_ = t;
    refreshTransport();
    view_.repaint();
}

int ArrangeWindow::drawPattern() const {
    const int k = drawPattern_ >= 0 ? drawPattern_ : drawPattern_ <= -2 ? -2 - drawPattern_ : -1;
    return k >= 0 && k < ymseq::kPatterns && m_.extras_.seq.used.test(size_t(k)) ? k : m_.extras_.seq.current;
}

// Draw's pattern (S-5) painted on a cell; without an undo step of its own (the stroke takes one).
bool ArrangeWindow::paintCell(int entry, int track) {
    const int pat = drawPattern();
    if (cellPattern(entry, track) == pat) return false;
    ymseq::Project p = m_.extras_.seq;
    if (!putCell(p, entry, track, pat, track)) return false;
    m_.seq_.edit([&p](plugin::NonParamState& st) { st.seq.song = p.song; });
    seenSong_ = m_.extras_.seq.song;
    view_.repaint();
    return true;
}

bool ArrangeWindow::eraseCell(int entry, int track) {
    if (cellPattern(entry, track) != ymseq::kSongTrackMute && cellPattern(entry, track) >= 0) {
        m_.seq_.edit([entry, track](plugin::NonParamState& st) {
            st.seq.song.setTrackPattern({entry}, track, ymseq::kSongTrackMute);
        });
        seenSong_ = m_.extras_.seq.song;
        view_.repaint();
        return true;
    }
    return false;
}

void ArrangeWindow::strokeAt(int x) {
    const int t = strokeTrack_;
    if (t < 0 || t >= voices()) return;
    const bool draw = tool_ == Tool::Draw;
    const int cur = drawPattern();  // S-5
    const auto all = items();
    const int item = itemAt(x);
    if (item >= 0) {
        const Item& it = all[size_t(item)];
        const Cell c{it.entry, t};
        if (!it.pattern || c == strokeLast_) return;
        strokeLast_ = c;
        const int pat = cellPattern(it.entry, t);
        if (draw ? pat == cur : pat < 0) return;
        if (!strokeUndo_) {
            m_.song_.pushUndo();
            strokeUndo_ = true;
        }
        if (draw) paintCell(it.entry, t);
        else eraseCell(it.entry, t);
        return;
    }
    if (!draw || x < stepX(songSteps())) return;
    const double step = stepAtXf(x);
    ymseq::Project p = m_.extras_.seq;
    int end = songSteps();
    for (int guard = 0; end <= step && guard < 256; ++guard) {
        appendFor(p, t, cur);
        end += std::max(1, p.patterns[size_t(clampPattern(cur))].steps);
    }
    if (p.song == m_.extras_.seq.song) return;
    if (!strokeUndo_) {
        m_.song_.pushUndo();
        strokeUndo_ = true;
    }
    commitProject(p);  // S-21
    seenSong_ = m_.extras_.seq.song;
    strokeLast_ = {m_.extras_.seq.song.size() - 1, t};
    refreshBars();
    refresh();
}

void ArrangeWindow::selectCellSpan(gemui::Point a, gemui::Point b) {
    const int x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x);
    const int y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    std::set<int> tracks;
    for (int y = y0; y <= y1; ++y)
        if (const int t = trackAt(y); t >= 0) tracks.insert(t);
    std::set<Cell> out;
    for (const Item& it : items()) {
        if (!it.pattern) continue;
        const int ia = stepX(it.start), ib = stepX(it.start + it.len);
        if (ib <= x0 || ia > x1) continue;
        for (const int t : tracks) out.insert({it.entry, t});
    }
    m_.song_.setSelection({}, out.empty() ? m_.song_.cursor() : out.begin()->first);
    cells_ = out;
    oneRep_.clear();  // the lasso: whole entries
    if (!out.empty()) anchor_ = *out.begin();
    view_.repaint();
}

void ArrangeWindow::selectEntryRange(int item) {
    const auto all = items();
    if (item < 0 || item >= int(all.size())) return;
    const int entry = all[size_t(item)].entry;
    const int from = anchor_.first >= 0 && anchor_.first < m_.extras_.seq.song.size() ? anchor_.first : entry;
    ymseq::SongSel s;
    for (int e = std::min(from, entry); e <= std::max(from, entry); ++e) s.push_back(e);
    cells_.clear();
    oneRep_.clear();
    sel_ = item;
    selRep_ = all[size_t(item)].rep;
    m_.song_.setSelection(m_.extras_.seq.song.normalize(s), entry);
    view_.repaint();
}

// ------------------------------------------------------------------------------------- S5

bool ArrangeWindow::splitAt(int step) {
    const auto all = items();
    for (const Item& it : all) {
        if (!it.pattern || step < it.start || step >= it.start + it.len) continue;
        const int a = it.start - it.rep * it.len;  // the entry's start (a pass replayed: that pass's)
        int done = 0;
        editProject([&](ymseq::Project& p) { done = p.splitEntry(it.entry, step - a); });
        if (done == -1) m_.showMessage("No free pattern for the two parts of the entry", gemui::AlertIcon::Note);
        else if (done == -7)  // S-9
            m_.showMessage("A track of a length, a division or a phase of its own plays in the entry: it cannot be split",
                           gemui::AlertIcon::Note);
        else if (done == -8)
            m_.showMessage("The repeats after the cut would start the Vxx, Lxx, Mxx or Jxx switches again: split "
                           "between two repeats or write them at the pattern's first step",
                           gemui::AlertIcon::Note);
        if (done > 0) {  // the entries after it numbered again (S-15)
            cells_.clear();
            anchor_ = {-1, -1};
            view_.repaint();
        }
        return done > 0;
    }
    return false;
}

bool ArrangeWindow::splitAtCursor() {
    int at = cursorStep_;
    if (playing_ && playX_ >= 0)
        for (const Item& it : items())
            if (it.entry == songPos_ && it.rep == songRep_) {
                at = it.start + std::clamp(step_, 0, std::max(0, it.len - 1));
                break;
            }
    return splitAt(at);
}

// The selected entries (or the entries of the selected cells, or the one at the cursor), from the first to the last.
bool ArrangeWindow::consolidateSelection() {
    const UndoMerge merge{m_.song_};
    isolateReps();  // the repeat selected alone, not its whole entry
    const ymseq::Song& song = m_.extras_.seq.song;
    int a = -1, b = -1;
    for (const int e : song.normalize(m_.song_.selection())) a = a < 0 ? e : std::min(a, e), b = std::max(b, e);
    for (const Cell& c : cells_) a = a < 0 ? c.first : std::min(a, c.first), b = std::max(b, c.first);
    if (a < 0) {
        for (const Item& it : items())
            if (cursorStep_ >= it.start && cursorStep_ < it.start + std::max(1, it.len)) a = b = it.entry;
    }
    if (a < 0) return false;
    std::bitset<ymseq::kTracks> drums;
    for (int t = 0; t < ymseq::kTracks; ++t) {
        const ymengine::Generator g = plugin::effectiveGenerator(m_.values(), t);
        drums.set(size_t(t), g == ymengine::Generator::Digidrum || g == ymengine::Generator::Chipdrum);
    }
    int made = -1;
    editProject([&](ymseq::Project& p) { made = p.consolidate(a, b, drums); });
    if (made < 0) {
        // Review 25/11/2026: one message per reason (S-18), the new refusals of S-2, S-9 and S-10.
        m_.showMessage(made == -1   ? "No free pattern to consolidate the entries into"
                       : made == -2 ? "The entries last more than 256 steps: consolidate fewer of them"
                       : made == -3 ? "A loop entry (a jump back) cannot be consolidated"
                       : made == -4 ? "The entries have different tempos of their own (or a BPM row before the last "
                                      "repeat): consolidate entries of one tempo"
                       : made == -6 ? "A Note-off entry cannot be consolidated: it releases the notes"
                       : made == -7 ? "A track of a length, a division or a phase of its own plays in the entries: they "
                                      "cannot be consolidated"
                       : made == -8 ? "One pattern cannot play these entries as they are: a loop entry replays from "
                                      "inside them, or an Insert or a Send would go on where a repeat starts with the "
                                      "track's own"
                                    : "Nothing to consolidate: the entries play no pattern",
                       gemui::AlertIcon::Note);
        return false;
    }
    cells_.clear();
    m_.song_.setSelection({a}, a);
    selRep_ = 0;
    syncSelection();
    view_.repaint();
    return true;
}

// ------------------------------------------------------------------------------------- S7, S8

ArrangeWindow::Snap ArrangeWindow::snap() const {
    return Snap(std::clamp(std::atoi(m_.host_.preference("arrangeSnap", "2").c_str()), 0, 2));
}

void ArrangeWindow::setSnap(Snap s) {
    m_.host_.setPreference("arrangeSnap", std::to_string(int(s)));
    refreshTransport();
}

int ArrangeWindow::snapStep(double step) const {
    const int g = snap() == Snap::Bar ? barSteps() : snap() == Snap::Beat ? beatSteps() : 1;
    if (g <= 1) return std::max(0, int(std::floor(step)));  // the step under the pointer, as before the grid
    return std::max(0, int(std::lround(step / g)) * g);
}

// A click on the ruler, stopped: the cursor there (snapped), where Play starts (the engine's resume point).
void ArrangeWindow::placeCursor(int x) {
    const int end = songSteps();
    const int was = cursorStep_;
    // Its last step at most: the end of the Song is no place to play from, and sent no Locate (71).
    cursorStep_ = std::clamp(snapStep(stepAtXf(x)), 0, std::max(0, end - 1));
    repaintMapCursor(was, cursorStep_);  // the overview's cursor too (review 27/11/2026, R1)
    for (const Item& it : items())
        if (it.len > 0 && cursorStep_ >= it.start && cursorStep_ < it.start + it.len) {
            // Its step in the entry, its repeats counted (a pass replayed, the same place).
            m_.host_.seqCommand(Host::SeqCommand::Locate, it.entry, cursorStep_ - it.start + it.rep * it.len, it.pass);
            break;
        }
    refreshTransport();
    view_.repaint();
}

void ArrangeWindow::setCycleEdge(int edge, int x) {
    const auto [from, to] = m_.extras_.seq.song.cycleRange();
    const int e = entryAtX(x);
    if (from < 0 || e < 0) return;
    if (edge == 0) setCycle(std::min(e, to), std::max(e, to));
    else setCycle(std::min(from, e), std::max(from, e));
}

bool ArrangeWindow::moveMarker(int from, int to) {
    const ymseq::Song& song = m_.extras_.seq.song;
    if (from < 0 || to < 0 || from >= song.size() || to >= song.size() || from == to) return false;
    if (song.entries[size_t(from)].marker.empty()) return false;
    const std::string a = song.entries[size_t(from)].marker, b = song.entries[size_t(to)].marker;
    m_.song_.edit([&](ymseq::Song& s) {
        s.setMarker(to, a);
        s.setMarker(from, b);
    });
    seenSong_ = m_.extras_.seq.song;
    refresh();
    return true;
}

// ------------------------------------------------------------------------------------- TK row

void ArrangeWindow::tkAt(int item) {
    const auto all = items();
    if (item < 0 || item >= int(all.size()) || all[size_t(item)].len == 0) return;
    selectItem(item, -1);
    const int entry = all[size_t(item)].entry;
    gemui::Alert::Spec spec;
    spec.lines = {{"Ticks per line from this block on, 1 to 31 (blank = they go on):"}};
    spec.promptButtons();
    const int cur = m_.extras_.seq.song.entries[size_t(entry)].speed;
    spec.inputText = cur ? std::to_string(cur) : "";
    spec.inputChars = 3;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, entry, snap = m_.extras_.seq.song](int button,
                                                                                         const std::string& text) {
        if (button != gemui::Alert::kPromptOk || !(m_.extras_.seq.song == snap)) return;
        const bool blank = std::all_of(text.begin(), text.end(), [](char c) { return c == ' '; });
        char* end = nullptr;
        const long v = std::strtol(text.c_str(), &end, 10);
        if (!blank && end == text.c_str()) return;
        m_.song_.edit([&](ymseq::Song& s) {
            s.setSpeed({entry}, blank ? std::nullopt : std::optional<int>(int(std::clamp<long>(v, 1, ymseq::kSongSpeedMax))));
        });
        refresh();
    });
}

// A curve of the BPM row or of the TK row, added (one point: the value now, at the start) or removed.
void ArrangeWindow::toggleCurve(int param) {
    const bool had = m_.extras_.seq.song.lane(param) != nullptr;
    const float now = param == ymseq::kAutoTicks ? float(std::clamp<int>(m_.extras_.global.speed, 1, ymseq::kSongSpeedMax))
                                                 : float(std::lround(m_.pv(plugin::Global::FreeTempo)));
    if (!had && int(m_.extras_.seq.song.automation.size()) >= ymseq::kAutoLanesMax) return;
    m_.song_.edit([&](ymseq::Song& g) {
        if (had) std::erase_if(g.automation, [param](const ymseq::AutoLane& x) { return x.param == param; });
        else g.ensureLane(param).set(0, now);
    });
    refreshBars();
    if (!had) {
        const int row = rowOf(-1, lanes() - 1);
        if (row >= 0 && (row < firstTrack_ || row >= firstTrack_ + rowsShown()))
            scrollTracks(std::max(0, row - rowsShown() + 1));
    }
    refresh();
}

// Right click on the BPM or TK row: its curve, and the value of the entries.
// The value of the BPM or TK slider typed: the song's tempo, to the hundredth, or its ticks per line.
void ArrangeWindow::rowValuePrompt(bool tk) {
    if (rowSliderLocked(tk)) return;
    if (tk) {
        m_.seq_.askSpeed();
        return;
    }
    gemui::Alert::Spec spec;
    spec.lines = {{"Tempo of the song, 60 to 240 BPM:"}};
    spec.promptButtons();
    spec.inputText = rowSliderText(false);
    spec.inputChars = 6;
    gemui::Alert::open(m_.desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        const std::optional<double> v = gemui::typedNumber(text);
        if (!v || *v < kRowBpmMin || *v > kRowBpmMax) return;
        setRowSlider(false, *v);
    });
}

void ArrangeWindow::rowMenu(bool tk, gemui::Point at) {
    using gemui::MenuItem;
    std::vector<MenuItem> list;
    const int param = tk ? ymseq::kAutoTicks : ymseq::kAutoTempo;
    MenuItem a;
    a.label = "Automate";
    a.checkable = true;
    a.marked = m_.extras_.seq.song.lane(param) != nullptr;
    a.pick = [this, param] { toggleCurve(param); };
    list.push_back(std::move(a));
    if (const int item = itemAt(at.x); item >= 0 && items()[size_t(item)].len > 0) {
        MenuItem v;
        v.label = tk ? "Ticks per line..." : "Tempo...";
        v.pick = [this, item, tk] { tk ? tkAt(item) : tempoAt(item); };
        list.push_back(std::move(v));
    }
    onlyOnThisSong(list);
    gemui::MenuList::open(m_.desk_, std::move(list), -1, {double(at.x), double(at.y), 1.0, 1.0}, false);
}

}  // namespace stym::pluginui
