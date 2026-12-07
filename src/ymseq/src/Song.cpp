// STYM2149 — ymseq: arrangement (Song)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymseq/Song.h"

#include <algorithm>
#include <cmath>

#include "ymseq/Pattern.h"

namespace stym::ymseq {

namespace {
using It = std::vector<SongEntry>::difference_type;
It d(int i) noexcept { return It(i); }
}  // namespace

std::string songLabel(const SongEntry& e) {
    std::string out = e.restart ? "L:" : "";
    switch (e.kind) {
        case SongKind::Pattern: {
            const int p = std::clamp(e.pat, 0, kPatterns - 1);
            out += std::string(1, bankLetter(p)) + std::to_string(p % 8 + 1);
            if (e.transpose) out += (e.transpose > 0 ? "+" : "") + std::to_string(e.transpose);  // "A1+3"
            if (!e.tracks.empty() || !e.volume.empty()) out += "*";  // a track varies
            break;
        }
        case SongKind::Rest: out += "Rest" + std::to_string(e.arg); break;
        case SongKind::NoteOff: out += "Off" + std::to_string(e.arg); break;
        case SongKind::Loop: out += "Back" + std::to_string(e.arg); break;
    }
    return out + "x" + std::to_string(e.rep);
}

float AutoLane::valueAt(double step, bool stepped) const noexcept {
    if (points.empty()) return 0;
    if (step <= points.front().step) return points.front().value;
    if (step >= points.back().step) return points.back().value;
    const auto it = std::upper_bound(points.begin(), points.end(), step,
                                     [](double s, const AutoPoint& p) { return s < double(p.step); });
    const size_t i = size_t(it - points.begin()) - 1;  // the segment from point i to point i + 1
    const AutoPoint& a = points[i];
    const AutoPoint& b = points[i + 1];
    if (stepped || b.step == a.step || a.shape == AutoShape::Hold) return a.value;
    const double h = double(b.step - a.step), f = (step - a.step) / h, dv = double(b.value) - a.value;
    switch (a.shape) {
        case AutoShape::Curve: {
            const double k = std::clamp(a.tension, -kAutoTensionMax, kAutoTensionMax) / 20.0;
            if (k == 0) break;
            return float(a.value + dv * (std::exp(k * f) - 1) / (std::exp(k) - 1));
        }
        case AutoShape::Smooth: {
            // Fritsch-Carlson: the slopes of the segments around each end, a flat tangent at a peak or a valley, and
            // no tangent above three times the slope (no overshoot).
            const auto slope = [&](size_t j) {
                return (double(points[j + 1].value) - points[j].value) / std::max(1, points[j + 1].step - points[j].step);
            };
            const double d = slope(i);
            const auto tangent = [&](size_t j) {  // at point j
                if (j == 0 || j + 1 >= points.size()) return d;
                const double d0 = slope(j - 1), d1 = slope(j);
                if (d0 * d1 <= 0) return 0.0;
                return 2.0 / (1.0 / d0 + 1.0 / d1);  // harmonic mean
            };
            double m0 = tangent(i), m1 = tangent(i + 1);
            if (d == 0) m0 = m1 = 0;
            else {
                m0 = std::clamp(m0 / d, 0.0, 3.0) * d;
                m1 = std::clamp(m1 / d, 0.0, 3.0) * d;
            }
            const double f2 = f * f, f3 = f2 * f;
            return float((2 * f3 - 3 * f2 + 1) * a.value + (f3 - 2 * f2 + f) * h * m0 + (-2 * f3 + 3 * f2) * b.value +
                         (f3 - f2) * h * m1);
        }
        default: break;
    }
    return float(a.value + dv * f);
}

void AutoLane::set(int step, float value) {
    step = std::max(0, step);
    const auto it = std::lower_bound(points.begin(), points.end(), step,
                                     [](const AutoPoint& p, int s) { return p.step < s; });
    if (it != points.end() && it->step == step) it->value = value;
    else if (int(points.size()) < kAutoPointsMax) {
        AutoPoint p{step, value};
        if (it != points.begin()) p.shape = (it - 1)->shape, p.tension = (it - 1)->tension;  // as the segment it splits
        points.insert(it, p);
    }
}

void AutoLane::setShape(int step, AutoShape shape, int tension) {
    for (AutoPoint& p : points)
        if (p.step == step) {
            p.shape = shape;
            p.tension = shape == AutoShape::Curve ? std::clamp(tension, -kAutoTensionMax, kAutoTensionMax) : 0;
        }
}

void AutoLane::smoothAll() {
    for (AutoPoint& p : points) p.shape = AutoShape::Smooth, p.tension = 0;
}

bool AutoLane::erase(int step) {
    const auto it = std::find_if(points.begin(), points.end(), [step](const AutoPoint& p) { return p.step == step; });
    if (it == points.end()) return false;
    points.erase(it);
    return true;
}

AutoLane* Song::lane(int param) noexcept {
    for (AutoLane& l : automation)
        if (l.param == param) return &l;
    return nullptr;
}

const AutoLane* Song::lane(int param) const noexcept {
    for (const AutoLane& l : automation)
        if (l.param == param) return &l;
    return nullptr;
}

AutoLane& Song::ensureLane(int param) {
    if (AutoLane* l = lane(param)) return *l;
    automation.push_back({param, {}});
    return automation.back();
}

int Song::restartIndex() const noexcept {
    for (int i = 0; i < size(); ++i)
        if (entries[size_t(i)].restart) return i;
    return 0;
}

SongSel Song::normalize(const SongSel& sel) const {
    SongSel s;
    for (int x : sel)
        if (x >= 0 && x < size()) s.push_back(x);
    std::sort(s.begin(), s.end());
    s.erase(std::unique(s.begin(), s.end()), s.end());
    return s;
}

void Song::add(int pat, bool separate) {
    if (!entries.empty() && !entries.back().special() && entries.back().pat == pat && !separate)
        ++entries.back().rep;  // same pattern: increment
    else
        entries.push_back({pat, 1, 0});  // Shift+Add: separate entry
}

void Song::append(int pat) { entries.push_back({pat, 1, 0}); }

int Song::insertAfter(int cursor, int pat) {
    const int at = entries.empty() ? 0 : std::clamp(cursor + 1, 0, size());
    entries.insert(entries.begin() + d(at), SongEntry{pat, 1, 0});
    return at;
}

int Song::insertEntryAfter(int cursor, const SongEntry& e) {
    const int at = entries.empty() ? 0 : std::clamp(cursor + 1, 0, size());
    SongEntry n = e;
    n.origin = {};
    n.restart = n.cycleIn = n.cycleOut = false;
    n.marker.clear();
    entries.insert(entries.begin() + d(at), n);
    return at;
}

int Song::remove(const SongSel& sel, int cursor) {
    if (entries.empty()) return 0;
    SongSel s = normalize(sel);
    if (s.empty() && cursor >= 0 && cursor < size()) s.push_back(cursor);
    erase(s);
    return std::max(0, std::min(cursor, size() - 1));
}

int Song::duplicateAt(int cursor) {
    if (cursor < 0 || cursor >= size()) return cursor;
    SongEntry e = entries[size_t(cursor)];
    e.restart = e.cycleIn = e.cycleOut = false;
    e.marker.clear();
    e.origin = {};  // new material
    entries.insert(entries.begin() + d(cursor + 1), e);
    return cursor + 1;
}

SongSel Song::duplicate(const SongSel& sel) {
    const SongSel s = normalize(sel);
    if (s.empty()) return s;
    const std::vector<SongEntry> items = copy(s);
    const int at = s.back() + 1;  // the block after its end
    entries.insert(entries.begin() + d(at), items.begin(), items.end());
    SongSel out;
    for (int n = 0; n < int(items.size()); ++n) out.push_back(at + n);
    return out;
}

int Song::loopTarget(int j) const noexcept {
    if (j < 0 || j >= size()) return -1;
    int floor = 0;
    for (int k = j - 1; k >= 0; --k)
        if (entries[size_t(k)].kind == SongKind::Loop) {
            floor = k + 1;
            break;
        }
    const int t = std::max(floor, j - std::max(1, entries[size_t(j)].arg));
    return t < j ? t : -1;
}

int Song::isolateRepeat(int i, int rep) {
    if (i < 0 || i >= size()) return i;
    const SongEntry e = entries[size_t(i)];
    if (e.kind != SongKind::Pattern || e.rep <= 1) return i;
    rep = std::clamp(rep, 0, e.rep - 1);
    SongEntry base = e;
    base.marker.clear();
    base.restart = base.cycleIn = base.cycleOut = false;
    std::vector<SongEntry> parts;
    if (rep > 0) {
        parts.push_back(base);
        parts.back().rep = rep;
    }
    const int at = i + int(parts.size());
    parts.push_back(base);
    parts.back().rep = 1;
    if (rep + 1 < e.rep) {
        parts.push_back(base);
        parts.back().rep = e.rep - rep - 1;
    }
    parts.front().marker = e.marker;
    parts.front().restart = e.restart;
    parts.front().cycleIn = e.cycleIn;
    parts.back().cycleOut = e.cycleOut;
    // Each part where its repeats were in the entry's time.
    for (size_t k = 0, r = 0; k < parts.size(); r += size_t(parts[k].rep), ++k) parts[k].origin.rep = e.origin.rep + int(r);
    const int added = int(parts.size()) - 1;
    // The jumps after it that replay entry i replay its parts.
    for (int l = i + 1; l < size(); ++l) {
        SongEntry& j = entries[size_t(l)];
        if (j.kind == SongKind::Loop && l - j.arg <= i) j.arg = std::min(255, j.arg + added);
    }
    entries.erase(entries.begin() + d(i));
    entries.insert(entries.begin() + d(i), parts.begin(), parts.end());
    return at;
}

void Song::setRepeat(const SongSel& sel, int rep) {
    for (int x : normalize(sel)) entries[size_t(x)].rep = std::clamp(rep, 1, kSongRepeatMax);
}

void Song::incRepeat(int i) {
    if (i >= 0 && i < size()) entries[size_t(i)].rep = std::min(kSongRepeatMax, entries[size_t(i)].rep + 1);
}

void Song::decRepeat(int i) {
    if (i >= 0 && i < size()) entries[size_t(i)].rep = std::max(1, entries[size_t(i)].rep - 1);
}

void Song::setTempo(const SongSel& sel, std::optional<int> bpm) {
    for (int x : normalize(sel))
        if (entries[size_t(x)].kind != SongKind::Loop)
            entries[size_t(x)].bpm = bpm ? std::clamp(*bpm, kSongBpmMin, kSongBpmMax) : 0;
}

void Song::setSpeed(const SongSel& sel, std::optional<int> ticks) {
    for (int x : normalize(sel))
        if (entries[size_t(x)].kind != SongKind::Loop)
            entries[size_t(x)].speed = ticks ? std::clamp(*ticks, 1, kSongSpeedMax) : 0;
}

void Song::setTranspose(const SongSel& sel, int semis) {
    for (int x : normalize(sel))
        if (entries[size_t(x)].kind == SongKind::Pattern)
            entries[size_t(x)].transpose = std::clamp(semis, -kSongTransposeMax, kSongTransposeMax);
}

void Song::setTrackPattern(const SongSel& sel, int t, int pattern) {
    if (t < 0 || t >= kTracks) return;
    for (int x : normalize(sel)) {
        SongEntry& e = entries[size_t(x)];
        if (e.kind != SongKind::Pattern) continue;
        if (pattern < kSongTrackMute || pattern == e.pat || pattern >= kPatterns) e.tracks.erase(t);
        else e.tracks[t] = pattern;
    }
}

void Song::setTrackVolume(const SongSel& sel, int t, int pct) {
    if (t < 0 || t >= kTracks) return;
    pct = std::clamp(pct, 0, 100);
    for (int x : normalize(sel)) {
        SongEntry& e = entries[size_t(x)];
        if (e.kind != SongKind::Pattern) continue;
        if (pct == 100) e.volume.erase(t);
        else e.volume[t] = pct;
    }
}

SongSel Song::uses(int pat) const {
    SongSel out;
    for (int i = 0; i < size(); ++i)
        if (entries[size_t(i)].kind == SongKind::Pattern && entries[size_t(i)].pat == pat) out.push_back(i);
    return out;
}

void Song::setPattern(const SongSel& sel, int pat) {
    if (pat < 0 || pat >= kPatterns) return;
    for (int x : normalize(sel))
        if (entries[size_t(x)].kind == SongKind::Pattern) entries[size_t(x)].pat = pat;
}

void Song::setLength(const SongSel& sel, int steps) {
    for (int x : normalize(sel)) {
        SongEntry& e = entries[size_t(x)];
        if (e.kind == SongKind::Rest || e.kind == SongKind::NoteOff) e.arg = std::clamp(steps, 1, kSteps);
    }
}

void Song::setLoopBack(const SongSel& sel, int back) {
    for (int x : normalize(sel)) {
        SongEntry& e = entries[size_t(x)];
        if (e.kind == SongKind::Loop) e.arg = std::clamp(back, 1, kSongLoopMax);
    }
}

void Song::toggleRestart(int i) {
    if (i < 0 || i >= size()) return;
    // Only the mark that counts (the first one) is removed by a toggle; a later entry that also carries one keeps it
    // as the only mark. Either way, at most one mark is left.
    const bool was = entries[size_t(i)].restart && restartIndex() == i;
    for (SongEntry& e : entries) e.restart = false;
    entries[size_t(i)].restart = !was;
}

std::pair<int, int> Song::cycleRange() const noexcept {
    int from = -1;
    for (int i = 0; i < size(); ++i) {
        const SongEntry& e = entries[size_t(i)];
        if (from < 0 && e.cycleIn) from = i;
        if (from >= 0 && e.cycleOut) return {from, i};
    }
    return {-1, -1};
}

void Song::setCycle(int from, int to) {
    for (SongEntry& e : entries) e.cycleIn = e.cycleOut = false;
    if (from < 0 || to < 0 || entries.empty()) return;
    if (from > to) std::swap(from, to);
    from = std::min(from, size() - 1);
    to = std::min(to, size() - 1);
    entries[size_t(from)].cycleIn = true;
    entries[size_t(to)].cycleOut = true;
}

void Song::setMarker(int i, std::string_view text) {
    if (i < 0 || i >= size()) return;
    entries[size_t(i)].marker = std::string(text.substr(0, size_t(kSongMarkerMax)));
}

std::vector<SongEntry> Song::take(const SongSel& sel) const {
    std::vector<SongEntry> out;
    for (int x : normalize(sel)) out.push_back(entries[size_t(x)]);
    return out;
}

std::vector<SongEntry> Song::copy(const SongSel& sel) const {
    std::vector<SongEntry> out = take(sel);
    for (SongEntry& e : out) {
        e.restart = e.cycleIn = e.cycleOut = false;
        e.marker.clear();
        e.origin = {};  // new material where it is pasted
    }
    return out;
}

void Song::stamp() {
    static uint32_t next = 0;
    for (SongEntry& e : entries) e.origin = {++next ? next : ++next, 0, 0};
}

void Song::erase(const SongSel& sel) {
    const SongSel s = normalize(sel);
    for (auto it = s.rbegin(); it != s.rend(); ++it) entries.erase(entries.begin() + d(*it));
}

SongSel Song::pasteAfter(int after, const std::vector<SongEntry>& clip) {
    SongSel out;
    if (clip.empty()) return out;
    const int at = std::clamp(after + 1, 0, size());
    entries.insert(entries.begin() + d(at), clip.begin(), clip.end());
    for (int n = 0; n < int(clip.size()); ++n) {
        // New material, with the curves of the clipboard's entry.
        SongEntryOrigin& o = entries[size_t(at + n)].origin;
        o.id = 0;
        o.rep = o.step = 0;
        out.push_back(at + n);
    }
    return out;
}

bool Song::moveLeft(SongSel& sel) {
    const SongSel s = normalize(sel);
    if (s.empty() || s.front() <= 0) return false;
    // Each selected entry, from the first, swaps with the entry before it: a run of selected entries moves as a block
    // and the entry it passes lands after it. moveRight does the same from the last.
    for (int x : s) {  // block to the left
        const SongEntry e = entries[size_t(x)];
        entries.erase(entries.begin() + d(x));
        entries.insert(entries.begin() + d(x - 1), e);
    }
    sel.clear();
    for (int x : s) sel.push_back(x - 1);
    return true;
}

bool Song::moveRight(SongSel& sel) {
    const SongSel s = normalize(sel);
    if (s.empty() || s.back() >= size() - 1) return false;
    for (auto it = s.rbegin(); it != s.rend(); ++it) {
        const SongEntry e = entries[size_t(*it)];
        entries.erase(entries.begin() + d(*it));
        entries.insert(entries.begin() + d(*it + 1), e);
    }
    sel.clear();
    for (int x : s) sel.push_back(x + 1);
    return true;
}

bool Song::dragMove(SongSel& sel, int from, int drop) {
    if (from < 0 || from >= size() || drop < 0 || drop >= size() || drop == from) return false;
    const SongSel cur = normalize(sel);
    const bool multi = std::find(cur.begin(), cur.end(), from) != cur.end() && cur.size() > 1;
    const SongSel s = multi ? cur : SongSel{from};
    if (std::find(s.begin(), s.end(), drop) != s.end()) return false;
    const std::vector<SongEntry> items = take(s);
    // Index of the drop target once the moved entries are erased (minus those in front of it); the entries land after
    // the target when dragged from before it, otherwise in front of it.
    const int before = int(std::count_if(s.begin(), s.end(), [drop](int x) { return x < drop; }));
    erase(s);
    const int at = std::clamp(drop - before + (from < drop ? 1 : 0), 0, size());
    entries.insert(entries.begin() + d(at), items.begin(), items.end());
    sel.clear();
    for (int n = 0; n < int(items.size()); ++n) sel.push_back(at + n);
    return true;
}

}  // namespace stym::ymseq
