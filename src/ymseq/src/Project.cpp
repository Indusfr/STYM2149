// STYM2149 — ymseq: pattern bank, Song and sequencer settings of the tracks
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymseq/Project.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <unordered_set>
#include <memory>
#include <numeric>
#include <string>

#include "ymseq/Edit.h"

namespace stym::ymseq {

// The start and the span (all repeats) of each entry of a Song on the written time line, then its total.
namespace {
std::vector<std::pair<int, int>> songSpans(const Project& p, const Song& sg) {
    std::vector<std::pair<int, int>> out;
    int at = 0;
    for (const SongEntry& e : sg.entries) {
        const int span = p.entrySteps(e) * Project::entryRepeats(e);
        out.emplace_back(at, span);
        at += span;
    }
    out.emplace_back(at, 0);
    return out;
}
// The points sorted by step, one per step (the first kept), kAutoPointsMax at most.
void tidyPoints(std::vector<AutoPoint>& pts) {
    std::stable_sort(pts.begin(), pts.end(), [](const AutoPoint& a, const AutoPoint& b) { return a.step < b.step; });
    pts.erase(std::unique(pts.begin(), pts.end(), [](const AutoPoint& a, const AutoPoint& b) { return a.step == b.step; }),
              pts.end());
    if (pts.size() > size_t(kAutoPointsMax)) pts.resize(size_t(kAutoPointsMax));
}
}  // namespace

// A change of the patterns' lengths (Steps, Paste or Cut of a pattern, 52): each Song's automation points stay
// at their place in their entry's repeat (never past its end), those after the Song at their distance from its end.
namespace {
struct EntryTimes {
    int start = 0, span = 0, len = 0;
};
std::vector<std::vector<EntryTimes>> entryTimes(const Project& p) {
    std::vector<std::vector<EntryTimes>> out;
    auto one = [&p](const Song& sg) {
        std::vector<EntryTimes> v;
        int at = 0;
        for (const SongEntry& e : sg.entries) {
            const int len = p.entrySteps(e), span = len * Project::entryRepeats(e);
            v.push_back({at, span, len});
            at += span;
        }
        v.push_back({at, 0, 0});
        return v;
    };
    out.push_back(one(p.song));
    for (const Song& sg : p.songBank) out.push_back(one(sg));
    return out;
}
void followLengths(Project& p, const std::vector<std::vector<EntryTimes>>& was) {
    const auto now = entryTimes(p);
    auto move = [](Song& sg, const std::vector<EntryTimes>& a, const std::vector<EntryTimes>& b) {
        if (a.size() != b.size() || sg.automation.empty()) return;
        bool same = true;
        for (size_t k = 0; k < a.size() && same; ++k) same = a[k].start == b[k].start && a[k].len == b[k].len;
        if (same) return;
        for (AutoLane& l : sg.automation) {
            for (AutoPoint& q : l.points) {
                size_t k = 0;
                while (k + 1 < a.size() && q.step >= a[k].start + a[k].span) ++k;
                const int off = q.step - a[k].start;
                if (k + 1 >= a.size() || a[k].len <= 0) {
                    q.step = b[k].start + off;
                    continue;
                }
                const int r = off / a[k].len, w = off % a[k].len;
                q.step = b[k].start + r * b[k].len + std::min(w, std::max(0, b[k].len - 1));
            }
            tidyPoints(l.points);
        }
    };
    if (was.empty() || now.size() != was.size()) return;
    move(p.song, was[0], now[0]);
    for (size_t k = 0; k < p.songBank.size(); ++k) move(p.songBank[k], was[k + 1], now[k + 1]);
}
}  // namespace

void Project::setSteps(int n) {
    const auto was = entryTimes(*this);
    cur().steps = std::clamp(n, 1, kSteps);
    followLengths(*this, was);
}

void Project::fitResolution(int num, int den) {
    if (num <= 0 || den <= 0 || num == den) return;
    // The curves' time line before, each Song's.
    std::vector<std::vector<std::pair<int, int>>> before;
    before.push_back(songSpans(*this, song));
    for (const Song& sg : songBank) before.push_back(songSpans(*this, sg));
    for (int i = 0; i < kPatterns; ++i) {
        if (!used.test(size_t(i))) continue;
        Pattern& p = patterns[size_t(i)];
        for (size_t t = 0; t < p.lanes.size(); ++t)  // a track at a division of its own keeps its steps
            if (auto& l = p.lanes[t]; l && !(t < tracks.size() && tracks[t].division >= 0))
                l = std::make_shared<const Lane>(fitLane(*l, num, den));
        std::array<uint8_t, kSteps> bpm{};
        for (int s = 0; s < kSteps; ++s)
            if (const int ns = fitStep(s, num, den); p.bpm[size_t(s)] && ns < kSteps && !bpm[size_t(ns)])
                bpm[size_t(ns)] = p.bpm[size_t(s)];
        p.bpm = bpm;
        p.steps = std::clamp(fitStep(p.steps, num, den), 1, kSteps);
        p.compact();
    }
    // A track's own length scales too, up to the 256 steps.
    for (TrackSeq& t : tracks)
        if (t.length > 0 && t.division < 0) t.length = std::clamp(fitStep(t.length, num, den), 1, kSteps);
    auto fit = [&](Song& sg) {
        for (SongEntry& e : sg.entries)
            if (e.kind == SongKind::Rest || e.kind == SongKind::NoteOff)
                e.arg = std::clamp(fitStep(e.arg, num, den), 1, kSteps);
    };
    fit(song);
    for (Song& sg : songBank) fit(sg);  // the other Songs; the current one's entry is empty
    // a track that follows the pattern's steps starts its loop at a step of them.
    for (TrackSeq& t : tracks)
        if (t.phase > 0 && t.division < 0) t.phase = std::clamp(fitStep(t.phase, num, den), 0, kSteps - 1);
    // each point at the same place in its entry (scaled within it, never past its end), those after the Song
    // at the same distance (scaled) from its end.
    const auto move = [&](Song& sg, const std::vector<std::pair<int, int>>& was) {
        const auto now = songSpans(*this, sg);
        for (AutoLane& l : sg.automation) {
            for (AutoPoint& q : l.points) {
                size_t k = 0;
                while (k + 1 < was.size() && q.step >= was[k].first + was[k].second) ++k;
                const int off = fitStep(q.step - was[k].first, num, den);
                q.step = now[k].first + (k + 1 < was.size() ? std::min(off, std::max(0, now[k].second - 1)) : off);
            }
            tidyPoints(l.points);
        }
    };
    move(song, before[0]);
    for (size_t k = 0; k < songBank.size(); ++k) move(songBank[k], before[k + 1]);
}

void Project::unshareLanes() {
    std::unordered_set<const Lane*> seen;
    for (Pattern& p : patterns)
        for (LanePtr& l : p.lanes)
            if (l && !seen.insert(l.get()).second) {
                l = std::make_shared<const Lane>(*l);
                seen.insert(l.get());
            }
}

std::vector<Song> Project::allSongs() const {
    if (songBank.empty()) return {song};
    std::vector<Song> all = songBank;
    all[size_t(std::clamp(songIndex, 0, int(all.size()) - 1))] = song;
    return all;
}

void Project::setSongs(std::vector<Song> all, int at) {
    if (all.empty()) all.emplace_back();
    if (all.size() > size_t(kSongsMax)) all.resize(size_t(kSongsMax));
    songIndex = std::clamp(at, 0, int(all.size()) - 1);
    song = std::move(all[size_t(songIndex)]);
    all[size_t(songIndex)] = Song{};
    songBank = all.size() > 1 ? std::move(all) : std::vector<Song>{};
    if (songBank.empty()) songIndex = 0;
}

bool Project::selectSong(int i) {
    if (i < 0 || i >= songCount() || i == songIndex) return false;
    setSongs(allSongs(), i);
    return true;
}

int Project::addSong(Song s) {
    if (songCount() >= kSongsMax) return -1;
    std::vector<Song> all = allSongs();
    all.push_back(std::move(s));
    const int at = int(all.size()) - 1;
    setSongs(std::move(all), at);
    return at;
}

bool Project::removeSong(int i) {
    if (songCount() <= 1 || i < 0 || i >= songCount()) return false;
    std::vector<Song> all = allSongs();
    all.erase(all.begin() + i);
    // The current Song stays current; removed, the one before it takes its place (the first: the next one).
    const int cur = i < songIndex ? songIndex - 1 : i == songIndex ? std::max(0, i - 1) : songIndex;
    setSongs(std::move(all), cur);
    return true;
}

std::string Project::songName(int i) const {
    const Song* sg = i == songIndex ? &song : i >= 0 && i < int(songBank.size()) ? &songBank[size_t(i)] : nullptr;
    if (sg && !sg->name.empty()) return sg->name;
    return "Song " + std::to_string(i + 1);
}

bool Project::hasNotes() const noexcept {
    for (int i = 0; i < kPatterns; ++i)
        if (used.test(size_t(i)))
            for (const auto& l : patterns[size_t(i)].lanes)
                if (l && l->hasNotes()) return true;
    return false;
}

int Project::trackLength(int t) const noexcept {
    const int plen = tracks[size_t(std::clamp(t, 0, kTracks - 1))].length;
    return plen > 0 ? plen : steps();
}

int Project::trackLength(int t, int resolution) const noexcept {
    const TrackSeq& ts = tracks[size_t(std::clamp(t, 0, kTracks - 1))];
    if (ts.length > 0) return ts.length;
    int p = 1, q = 1;
    return ymengine::seqDivision(resolution, ts.division, p, q) ? ymengine::seqDivisionSteps(steps(), p, q) : steps();
}

long long Project::realignSteps(int resolution, int nTracks) const noexcept {
    // Each loop in steps of the Song, a fraction num / den (its length times p / q, reduced); the lcm of fractions in
    // lowest terms is the lcm of the numerators over the gcd of the denominators.
    const Pattern& pat = cur();
    long long num = std::max(1, pat.steps), den = 1;  // the pattern's own loop, which every other track follows
    for (int t = 0; t < std::min(nTracks, kTracks); ++t) {
        // A track without a length of its own follows the pattern's loop, and one that starts again at each start
        // of the pattern never drifts from it: neither adds a loop of its own (its division used to stretch
        // the pattern's length into a loop it does not play).
        const TrackSeq& ts = tracks[size_t(t)];
        if (ts.length <= 0 || ts.restart == int(ymengine::SeqRestart::Pattern)) continue;
        int p = 1, q = 1;
        ymengine::seqDivision(resolution, ts.division, p, q);
        long long a = (long long)trackLength(t, resolution) * p, b = q;
        const long long g = std::gcd(a, b);
        a /= g, b /= g;
        num = std::lcm(num, a);
        den = std::gcd(den, b);
        if (num > 1000000000LL) return 0;
    }
    const long long n = num / std::max(1LL, den);
    return n > 65536 ? 0 : std::max(1LL, n);
}

void Project::ensure(int idx) {
    if (idx < 0 || idx >= kPatterns || used.test(size_t(idx))) return;
    Pattern p;
    p.steps = steps();
    patterns[size_t(idx)] = p;
    used.set(size_t(idx));
}

bool Project::select(int idx, bool playing) {
    if (idx < 0 || idx >= kPatterns) return false;
    bankLast[size_t(idx / kBankSize)] = idx;  // back to this pattern in its bank
    if (idx == current && pending < 0) return false;
    if (idx == pending) return false;
    ensure(idx);
    if (playing)
        pending = idx;  // switch at the end of the loop (303; the prototype's "303 style" pattern banks)
    else {
        current = idx;
        pending = -1;
    }
    return true;
}

void Project::applied(int idx) {
    if (idx < 0 || idx >= kPatterns) return;
    ensure(idx);
    // The bank shown follows the player into another bank (a Song across banks, Indus 29/10/2026) when it showed the
    // bank of the pattern played until then; a bank opened by hand meanwhile stays shown.
    if (viewBank == current / kBankSize) viewBank = idx / kBankSize;
    current = idx;
    pending = -1;
}

Pattern Project::copyPattern(int idx) {
    ensure(idx);
    return patterns[size_t(std::clamp(idx, 0, kPatterns - 1))];
}

void Project::cutPattern(int idx) {
    if (idx < 0 || idx >= kPatterns) return;
    const auto was = entryTimes(*this);
    Pattern p;
    p.steps = steps();  // emptyPattern
    patterns[size_t(idx)] = p;
    used.set(size_t(idx));
    followLengths(*this, was);
}

void Project::pastePattern(int idx, const Pattern& p) {
    if (idx < 0 || idx >= kPatterns) return;
    const auto was = entryTimes(*this);
    patterns[size_t(idx)] = p;
    used.set(size_t(idx));
    followLengths(*this, was);
}

// Whether a Song entry references pattern slot k, as itself or as a track's variation.
namespace {
void markTaken(const std::vector<Song>& all, std::bitset<kPatterns>& taken) {
    for (const Song& s : all)
        for (const SongEntry& e : s.entries) {
            if (e.kind != SongKind::Pattern) continue;
            taken.set(size_t(std::clamp(e.pat, 0, kPatterns - 1)));
            for (const auto& [t, p] : e.tracks)
                if (p >= 0 && p < kPatterns) taken.set(size_t(p));
        }
}
}  // namespace

bool Project::ownTiming(int t) const noexcept {
    if (t < 0 || t >= kTracks) return false;
    const TrackSeq& ts = tracks[size_t(t)];
    return ts.length > 0 || ts.division >= 0 || ts.phase != 0;
}

bool Project::speedAt(const Pattern& p, int step) const noexcept {
    if (step < 0 || step >= kSteps) return false;
    for (int t = 0; t < kTracks; ++t)
        if (p.lanes[size_t(t)] && p.lanes[size_t(t)]->cmdAt(ymengine::SeqCmd::Speed, step)) return true;
    return false;
}

// Review 25/11/2026, S-11: on every track that holds something and follows the pattern's steps (a track of a
// length or a division of its own plays its Sxx elsewhere or not at all, SyrWriter), so that each PSG of a Multi-PSG
// export keeps it; a carrier lane on the first such track when none holds anything.
void Project::setSpeedAt(Pattern& p, int step, int ticks) const {
    if (ticks <= 0 || step < 0 || step >= kSteps) return;
    const uint16_t c = ymengine::seqCmd(ymengine::SeqCmd::Speed, std::clamp(ticks, 1, kSongSpeedMax));
    bool any = false;
    for (int t = 0; t < kTracks; ++t)
        if (p.lanes[size_t(t)] && !ownTiming(t)) {
            p.edit(t).setCmd(step, c);
            any = true;
        }
    if (any) return;
    int carrier = 0;
    while (carrier < kTracks - 1 && ownTiming(carrier)) ++carrier;
    p.edit(carrier).setCmd(step, c);
}

// Sxx at the first line of a pattern (an entry's TK), unless a track already sets the speed there: the line's
// own Sxx wins, as in the engine.
void Project::speedAtStart(Pattern& p, int ticks) const {
    if (ticks > 0 && !speedAt(p, 0)) setSpeedAt(p, 0, ticks);
}

Pattern Project::entryPattern(const SongEntry& e) const {
    Pattern p = patterns[size_t(std::clamp(e.pat, 0, kPatterns - 1))];
    if (e.kind != SongKind::Pattern) return p;
    for (const auto& [t, other] : e.tracks) {
        if (t < 0 || t >= kTracks) continue;
        p.lanes[size_t(t)] = other < 0 ? nullptr : patterns[size_t(std::clamp(other, 0, kPatterns - 1))].lanes[size_t(t)];
    }
    for (const auto& [t, pct] : e.volume) {  // the VOL row scaled
        if (t < 0 || t >= kTracks || !p.lanes[size_t(t)]) continue;
        Lane& l = p.edit(t);
        // (the steps that set a level: a held step where nothing is set follows its note)
        for (int st = 0; st < kSteps; ++st) {
            if (!ymengine::seqVolSet(l, st)) continue;
            const int v = int(std::lround(ymengine::seqVol(l.vol[size_t(st)]) * std::clamp(pct, 0, 100) / 100.0));
            if (v < 15 || l.vol[size_t(st)] != ymengine::kSeqVolFull) l.vol[size_t(st)] = uint8_t(v);
        }
    }
    return p;
}

int Project::bakeSongVariations(const std::bitset<kTracks>& drumTracks) {
    std::vector<Song> all = allSongs();
    // A free slot: never created, or created but empty and played by no entry of any Song.
    std::bitset<kPatterns> taken = used;
    markTaken(all, taken);
    // The entry's TK too: an Sxx on the first line of a pattern of its own.
    std::map<std::tuple<int, int, std::map<int, int>, std::map<int, int>, int>, int> built;
    int left = 0, next = 0;
    for (Song& s : all)
        for (SongEntry& e : s.entries) {
            if (e.kind != SongKind::Pattern || (!e.transpose && e.tracks.empty() && e.volume.empty() && !e.speed))
                continue;
            const auto key = std::make_tuple(e.pat, e.transpose, e.tracks, e.volume, e.speed);
            int slot = -1;
            if (const auto it = built.find(key); it != built.end()) slot = it->second;
            else {
                while (next < kPatterns && taken.test(size_t(next))) ++next;
                if (next >= kPatterns) {
                    ++left;
                    continue;
                }
                slot = next;
                taken.set(size_t(slot));
                Pattern p = entryPattern(e);
                speedAtStart(p, e.speed);
                patterns[size_t(slot)] = p;
                used.set(size_t(slot));
                if (e.transpose) transposePattern(slot, e.transpose, drumTracks);
                built.emplace(key, slot);
            }
            e.pat = slot;
            e.transpose = 0;
            e.speed = 0;
            e.tracks.clear();
            e.volume.clear();
        }
    setSongs(std::move(all), songIndex);
    return left;
}

int Project::freePattern() const {
    std::bitset<kPatterns> taken = used;
    markTaken(allSongs(), taken);
    for (int k = 0; k < kPatterns; ++k)
        if (!taken.test(size_t(k))) return k;
    return -1;
}

int Project::laneOnTrack(int pat, int from, int to) {
    if (pat < 0) return pat;  // silent stays silent
    pat = std::clamp(pat, 0, kPatterns - 1);
    if (from < 0 || from >= kTracks || to < 0 || to >= kTracks) return pat;
    const LanePtr& src = patterns[size_t(pat)].lanes[size_t(from)];
    const auto same = [&src](const LanePtr& l) {
        return l == src || (l && src && *l == *src);
    };
    if (from == to || same(patterns[size_t(pat)].lanes[size_t(to)])) return pat;
    if (!src || src->empty()) return kSongTrackMute;
    for (int k = 0; k < kPatterns; ++k)
        if (used.test(size_t(k)) && same(patterns[size_t(k)].lanes[size_t(to)])) return k;
    const int slot = freePattern();
    if (slot < 0) return -2;
    Pattern q;
    q.steps = patterns[size_t(pat)].steps;
    q.lanes[size_t(to)] = src;  // shared: lanes are never changed in place
    patterns[size_t(slot)] = q;
    used.set(size_t(slot));
    return slot;
}

// The Vxx, Lxx, Mxx and Jxx switches (laneSwitches): a lane that starts plays with Vxx, Lxx and Mxx on and the
// arpeggiator off, unless its first step says otherwise.
namespace {
constexpr std::array<ymengine::SeqCmd, 4> kSwitches{ymengine::SeqCmd::Vibrato, ymengine::SeqCmd::Lfo,
                                                    ymengine::SeqCmd::Mod, ymengine::SeqCmd::Arpeggiator};
uint16_t switchDefault(ymengine::SeqCmd k) noexcept {
    return ymengine::seqCmd(k, k == ymengine::SeqCmd::Arpeggiator ? 0 : 1);
}
// A switch command that leaves the switch as a lane starts it (none counts as such).
bool switchIsDefault(uint16_t c) noexcept {
    if (!c) return true;
    const bool on = ymengine::seqCmdParam(c) != 0;
    return ymengine::seqCmdKind(c) == ymengine::SeqCmd::Arpeggiator ? !on : on;
}
// The last command of kind k on steps [0, end) of a lane (0: none).
uint16_t lastCmd(const Lane& l, ymengine::SeqCmd k, int end) noexcept {
    for (int s = std::min(end, kSteps) - 1; s >= 0; --s)
        if (const uint16_t c = l.cmdAt(k, s)) return c;
    return 0;
}
}  // namespace

int Project::consolidate(int from, int to, const std::bitset<kTracks>& drumTracks) {
    const int n = song.size();
    from = std::max(0, from);
    to = std::min(to, n - 1);
    if (from > to) return -5;
    // Review 25/11/2026: what one pattern cannot play as the entries did is refused, said by its code.
    int total = 0, tempo = -1;
    bool any = false;
    for (int i = from; i <= to; ++i) {
        const SongEntry& e = song.entries[size_t(i)];
        if (e.kind == SongKind::Loop) return -3;
        // S-10: a Note-off releases the notes and starts the tracks' state again, which silent steps do not.
        if (e.kind == SongKind::NoteOff) return -6;
        // S-2: one tempo of their own for them all, the new entry's; otherwise a BPM-row command would go on after
        // the range (and hide the tempo curve) where the next entries played the Song's tempo.
        if (tempo >= 0 && e.bpm != tempo) return -4;
        tempo = e.bpm;
        const bool pat = e.kind == SongKind::Pattern;
        any = any || pat;
        const int len = pat ? std::clamp(patterns[size_t(std::clamp(e.pat, 0, kPatterns - 1))].steps, 1, kSteps)
                            : std::clamp(e.arg, 1, kSteps);
        total += len * std::max(1, e.rep);  // a Rest repeats too
        if (total > kSteps) return -2;
        if (!pat) continue;
        // S-9: a track of a length, a division or a phase of its own plays its lane its own way, not step by step.
        const Pattern q = entryPattern(e);
        for (int t = 0; t < kTracks; ++t)
            if (q.lanes[size_t(t)] && ownTiming(t)) return -7;
    }
    if (!any) return -5;
    // a jump after the range replaying from inside it would replay part of the one entry.
    for (int j = to + 1; j < n; ++j)
        if (song.entries[size_t(j)].kind == SongKind::Loop)
            if (const int t = song.loopTarget(j); t > from && t <= to) return -8;
    // S-2: an entry of its own tempo starts each repeat at it (the BPM rows' tempo dropped); a BPM-row command before
    // the last repeat would go on into the next one in a single pattern.
    if (tempo > 0)
        for (int i = from; i <= to; ++i) {
            const SongEntry& e = song.entries[size_t(i)];
            if (e.kind != SongKind::Pattern) continue;
            const Pattern& q = patterns[size_t(std::clamp(e.pat, 0, kPatterns - 1))];
            const bool last = i == to;
            const int len = std::clamp(q.steps, 1, kSteps);
            const bool rows = std::any_of(q.bpm.begin(), q.bpm.begin() + len, [](uint8_t b) { return b >= ymengine::kTempoCmdMin; });
            if (rows && (!last || e.rep > 1)) return -4;
        }
    const int slot = freePattern();
    if (slot < 0) return -1;
    Pattern out;
    out.steps = total;
    // An entry's TK at its first line, each repeat (an Sxx of its own line winning); a Rest's too (S-18).
    const auto tk = [&](int at, int speed) {
        if (speed > 0 && at < kSteps && !speedAt(out, at)) setSpeedAt(out, at, speed);
    };
    // Each entry as it plays: a scratch slot (the new one) for its transposition.
    const Pattern scratch = patterns[size_t(slot)];
    const bool wasUsed = used.test(size_t(slot));
    const auto refuse = [&](int code) {
        patterns[size_t(slot)] = scratch;
        used.set(size_t(slot), wasUsed);
        return code;
    };
    // per track, the lane the engine played last (a Rest's and a silent track's are the empty one), the last
    // switch written in the new lane and whether an Insert or a Send was.
    std::array<const Lane*, kTracks> prev{};
    std::array<bool, kTracks> started{};
    std::array<std::array<uint16_t, 4>, kTracks> last{};
    std::array<std::array<bool, 2>, kTracks> mixSeen{};
    int at = 0;
    for (int i = from; i <= to; ++i) {
        const SongEntry e = song.entries[size_t(i)];
        if (e.kind != SongKind::Pattern) {
            for (int r = 0; r < std::max(1, e.rep); ++r) {
                tk(at, e.speed);
                at += std::clamp(e.arg, 1, kSteps);
            }
            prev.fill(nullptr);
            continue;
        }
        patterns[size_t(slot)] = entryPattern(e);
        used.set(size_t(slot));
        if (e.transpose) transposePattern(slot, e.transpose, drumTracks);
        const Pattern q = patterns[size_t(slot)];
        const int len = std::clamp(q.steps, 1, kSteps);
        for (int t = 0; t < kTracks; ++t) {
            const int tp = e.trackPattern(t);
            const Lane* orig = tp < 0 ? nullptr : patterns[size_t(std::clamp(tp, 0, kPatterns - 1))].lanes[size_t(t)].get();
            const bool change = started[size_t(t)] && orig != prev[size_t(t)];
            prev[size_t(t)] = orig;
            if (!q.lanes[size_t(t)]) continue;
            if (change)  // the engine starts the switches again on another lane
                for (size_t k = 0; k < kSwitches.size(); ++k)
                    if (!q.lanes[size_t(t)]->cmdAt(kSwitches[k], 0) && !switchIsDefault(last[size_t(t)][k]) &&
                        at < kSteps) {
                        out.edit(t).setCmd(at, switchDefault(kSwitches[k]));
                        last[size_t(t)][k] = 0;
                    }
            started[size_t(t)] = true;
        }
        for (int r = 0; r < std::max(1, e.rep); ++r, at += len) {
            for (int t = 0; t < kTracks; ++t) {
                if (!q.lanes[size_t(t)]) continue;
                const Lane& src = *q.lanes[size_t(t)];
                // Each pass of a lane starts with the track's own Insert and Send, which no command can write.
                for (size_t m = 0; m < 2; ++m)
                    if (mixSeen[size_t(t)][m] && !src.cmdAt(m ? ymengine::SeqCmd::Send : ymengine::SeqCmd::Insert, 0))
                        return refuse(-8);
                Lane& l = out.edit(t);
                for (int s = 0; s < len && at + s < kSteps; ++s) l.copyStep(at + s, src, s);
                for (size_t k = 0; k < kSwitches.size(); ++k)
                    if (const uint16_t c = lastCmd(src, kSwitches[k], len)) last[size_t(t)][k] = c;
                for (size_t m = 0; m < 2; ++m)
                    if (lastCmd(src, m ? ymengine::SeqCmd::Send : ymengine::SeqCmd::Insert, len)) mixSeen[size_t(t)][m] = true;
            }
            for (int s = 0; s < len && at + s < kSteps; ++s) out.bpm[size_t(at + s)] = q.bpm[size_t(s)];
            tk(at, e.speed);
        }
    }
    out.compact();
    const Pattern& first = patterns[size_t(std::clamp(song.entries[size_t(from)].pat, 0, kPatterns - 1))];
    out.name = {};
    out.color = first.color;
    patterns[size_t(slot)] = out;
    used.set(size_t(slot));
    SongEntry merged;
    merged.origin = song.entries[size_t(from)].origin;  // the curves of the range go on with it
    merged.pat = slot;
    merged.bpm = std::max(0, tempo);  // S-2: the entries' own tempo, the new entry's
    merged.marker = song.entries[size_t(from)].marker;
    for (int i = from; i <= to; ++i) {
        const SongEntry& e = song.entries[size_t(i)];
        merged.restart = merged.restart || e.restart;
        merged.cycleIn = merged.cycleIn || e.cycleIn;
        merged.cycleOut = merged.cycleOut || e.cycleOut;
    }
    song.entries.erase(song.entries.begin() + from, song.entries.begin() + to + 1);
    song.entries.insert(song.entries.begin() + from, merged);
    return slot;
}

int Project::splitEntry(int i, int at) {
    if (i < 0 || i >= song.size()) return 0;
    const SongEntry e = song.entries[size_t(i)];
    if (e.kind != SongKind::Pattern) return 0;
    const int len = std::clamp(patterns[size_t(std::clamp(e.pat, 0, kPatterns - 1))].steps, 1, kSteps);
    const int reps = std::max(1, e.rep);
    if (at <= 0 || at >= len * reps) return 0;
    const int rep = at / len, cut = at % len;
    // Review 25/11/2026, S-9: a track of a length, a division or a phase of its own does not play its lane step
    // by step (inside a repeat), and one whose loop starts again at each Song entry would start again at the cut.
    {
        const Pattern whole = entryPattern(e);
        for (int t = 0; t < kTracks; ++t)
            if (whole.lanes[size_t(t)] && ownTiming(t) &&
                (cut != 0 || tracks[size_t(t)].restart == int(ymengine::SeqRestart::SongEntry)))
                return -7;
    }
    // The parts, in order: the repeats before, the two halves of the cut one (when it is inside a repeat), the
    // repeats after it. The first keeps the marker, the restart point and the start of the loop region, the last its
    // end.
    std::vector<SongEntry> parts;
    SongEntry base = e;
    base.marker.clear();
    base.restart = base.cycleIn = base.cycleOut = false;
    // Where each part's time was in the entry (the curves go with them).
    const auto from = [&e](int r, int st) { return SongEntryOrigin{e.origin.id, e.origin.rep + r, e.origin.step + st}; };
    if (cut == 0) {
        SongEntry a = base, b = base;
        a.rep = rep;
        b.rep = reps - rep;
        a.origin = from(0, 0);
        b.origin = from(rep, 0);
        parts = {a, b};
    } else {
        // the switches (Vxx, Lxx, Mxx, Jxx), the Insert and the Send as the engine has them at the cut. The
        // engine keeps them from one pass of a lane to the next (and from the entry before when it played the same
        // lane) and starts them again on another lane: the halves are other lanes, the repeats after them this one.
        const Pattern whole = entryPattern(e);
        std::bitset<kTracks> carried;  // the switches of the last pass go on at the cut repeat's start
        for (int t = 0; t < kTracks; ++t) {
            const Lane* mine = whole.lanes[size_t(t)].get();
            if (!mine) continue;
            bool same = rep > 0;
            if (!same && i > 0) {
                const SongEntry& p = song.entries[size_t(i - 1)];
                const int a = p.kind == SongKind::Pattern ? p.trackPattern(t) : -1, b = e.trackPattern(t);
                same = a >= 0 && b >= 0 &&
                       patterns[size_t(std::clamp(a, 0, kPatterns - 1))].lanes[size_t(t)] ==
                           patterns[size_t(std::clamp(b, 0, kPatterns - 1))].lanes[size_t(t)];
            }
            carried.set(size_t(t), same);
            if (rep + 1 >= reps) continue;
            for (const auto k : kSwitches)  // the repeats after the halves start this lane again
                if (!mine->cmdAt(k, 0) && !switchIsDefault(lastCmd(*mine, k, len))) return -8;
        }
        const int s1 = freePattern();
        if (s1 < 0) return -1;
        used.set(size_t(s1));  // taken for the second one's search
        const int s2 = freePattern();
        if (s2 < 0) {
            used.reset(size_t(s1));
            return -1;
        }
        Pattern head, tail;
        head.steps = cut;
        tail.steps = len - cut;
        for (int t = 0; t < kTracks; ++t) {
            if (!whole.lanes[size_t(t)]) continue;
            const Lane& src = *whole.lanes[size_t(t)];
            Lane& h = head.edit(t);
            for (int s = 0; s < cut; ++s) h.copyStep(s, src, s);
            Lane& tl = tail.edit(t);
            for (int s = cut; s < len; ++s) tl.copyStep(s - cut, src, s);
            const bool go = carried.test(size_t(t));
            for (const auto k : kSwitches) {
                if (const uint16_t c = lastCmd(src, k, len); go && !src.cmdAt(k, 0) && !switchIsDefault(c)) h.setCmd(0, c);
                uint16_t c = lastCmd(src, k, cut);
                if (!c && go) c = lastCmd(src, k, len);
                if (!src.cmdAt(k, cut) && !switchIsDefault(c)) tl.setCmd(0, c);
            }
            for (const bool snd : {false, true}) {  // each pass starts with the track's own: only this one's go on
                using ymengine::SeqCmd;
                const SeqCmd k = snd ? SeqCmd::Send : SeqCmd::Insert, set = snd ? SeqCmd::MasterSet : SeqCmd::FxSet;
                if (src.cmdAt(k, cut)) continue;
                for (int s = cut - 1; s >= 0; --s)
                    if (src.cmdAt(k, s)) {
                        tl.setCmd(0, src.cmdAt(k, s));
                        tl.clearCmd(set, 0);
                        tl.setCmd(0, src.cmdAt(set, s));
                        break;
                    }
            }
        }
        for (int s = 0; s < cut; ++s) head.bpm[size_t(s)] = whole.bpm[size_t(s)];
        for (int s = cut; s < len; ++s) tail.bpm[size_t(s - cut)] = whole.bpm[size_t(s)];
        head.compact();
        tail.compact();
        head.color = tail.color = whole.color;
        patterns[size_t(s1)] = head;
        patterns[size_t(s2)] = tail;
        used.set(size_t(s2));
        SongEntry plain = base;  // the halves: their variations and volumes baked
        plain.tracks.clear();
        plain.volume.clear();
        plain.rep = 1;
        if (rep > 0) {
            SongEntry a = base;
            a.rep = rep;
            a.origin = from(0, 0);
            parts.push_back(a);
        }
        SongEntry h = plain, t = plain;
        h.pat = s1;
        t.pat = s2;
        h.origin = from(rep, 0);
        t.origin = from(rep, cut);
        t.speed = 0;  // the TK goes on from the first half; the entry's own tempo stays on both
        parts.push_back(h);
        parts.push_back(t);
        if (rep + 1 < reps) {
            SongEntry b = base;
            b.rep = reps - rep - 1;
            b.origin = from(rep + 1, 0);
            parts.push_back(b);
        }
    }
    parts.front().marker = e.marker;
    parts.front().restart = e.restart;
    parts.front().cycleIn = e.cycleIn;
    parts.back().cycleOut = e.cycleOut;
    song.entries.erase(song.entries.begin() + i);
    song.entries.insert(song.entries.begin() + i, parts.begin(), parts.end());
    return 1;
}

SongEdit::SongEdit(Project& p) {
    p.song.stamp();
    const std::vector<SongEntry>& es = p.song.entries;
    for (size_t i = 0; i < es.size(); ++i) {
        const int len = p.entrySteps(es[i]), span = len * Project::entryRepeats(es[i]);
        old_.push_back({es[i].origin.id, total_, span, len});
        total_ += span;
        if (es[i].kind != SongKind::Loop) continue;
        auto& [back, ids] = loops_[es[i].origin.id];
        back = es[i].arg;
        if (const int t = p.song.loopTarget(int(i)); t >= 0)
            for (size_t k = size_t(t); k < i; ++k) ids.insert(es[k].origin.id);
    }
}

void Project::clipCurves(std::vector<SongEntry>& clip, const SongSel& sel) const {
    const SongSel s = song.normalize(sel);
    const auto spans = songSpans(*this, song);
    for (size_t k = 0; k < clip.size() && k < s.size(); ++k) {
        const auto [start, span] = spans[size_t(s[k])];
        auto c = std::make_shared<SongClipCurves>();
        for (const AutoLane& l : song.automation)
            for (const AutoPoint& q : l.points)
                if (q.step >= start && q.step < start + span) {
                    c->points.emplace_back(l.param, q);
                    c->points.back().second.step = q.step - start;
                }
        clip[k].origin.curves = c->points.empty() ? nullptr : std::move(c);
    }
}

void SongEdit::finish(Project& p) const {
    std::vector<SongEntry>& es = p.song.entries;
    std::map<uint32_t, size_t> index;
    for (size_t i = 0; i < old_.size(); ++i) index.emplace(old_[i].id, i);
    // An entry's time reaches the start of the next one still there (one more repeat takes nothing from it; an entry
    // merged with the ones after it takes theirs), or the end of the Song.
    std::vector<char> alive(old_.size(), 0);
    for (const SongEntry& e : es)
        if (const auto it = index.find(e.origin.id); e.origin.id && it != index.end()) alive[it->second] = 1;
    std::vector<int> limit(old_.size());
    for (size_t i = old_.size(), lim = size_t(total_); i-- > 0;) {
        limit[i] = int(lim);
        if (alive[i]) lim = size_t(old_[i].start);
    }
    struct Map {
        int src, end, dst;
    };
    std::vector<Map> maps;
    std::vector<std::pair<int, const SongClipCurves*>> pasted;  // the clipboard's curves
    int dst = 0;
    for (const SongEntry& e : es) {
        const int span = p.entrySteps(e) * Project::entryRepeats(e);
        if (!e.origin.id && e.origin.curves) pasted.emplace_back(dst, e.origin.curves.get());
        if (const auto it = index.find(e.origin.id); e.origin.id && it != index.end()) {
            const Old& o = old_[it->second];
            const int src = o.start + e.origin.rep * o.len + e.origin.step;
            const int end = std::min(src + span, limit[it->second]);
            if (end > src) maps.push_back({src, end, dst});
        }
        dst += span;
    }
    for (AutoLane& l : p.song.automation) {
        std::vector<AutoPoint> out;
        for (const AutoPoint& q : l.points) {
            if (q.step >= total_) {
                out.push_back(q);
                out.back().step = q.step - total_ + dst;
                continue;
            }
            for (const Map& m : maps)
                if (q.step >= m.src && q.step < m.end) {
                    out.push_back(q);
                    out.back().step = m.dst + q.step - m.src;
                }
        }
        tidyPoints(out);
        l.points = std::move(out);
    }
    for (const auto& [at, c] : pasted) {
        for (const auto& [param, q] : c->points) {
            AutoPoint put = q;
            put.step += at;
            std::vector<AutoPoint>& pts = p.song.ensureLane(param).points;
            pts.insert(pts.begin(), put);  // before the points there: the pasted one is kept
        }
    }
    if (!pasted.empty())
        for (AutoLane& l : p.song.automation) tidyPoints(l.points);
    // Indus 26/11/2026 16:01: Back N follows its section, from the first entry it replayed still there.
    for (size_t j = 0; j < es.size(); ++j) {
        SongEntry& e = es[j];
        if (e.kind != SongKind::Loop || !e.origin.id) continue;
        const auto it = loops_.find(e.origin.id);
        if (it == loops_.end() || e.arg != it->second.first || it->second.second.empty()) continue;
        size_t floor = 0;
        for (size_t k = j; k-- > 0;)
            if (es[k].kind == SongKind::Loop) {
                floor = k + 1;
                break;
            }
        for (size_t k = floor; k < j; ++k)
            if (it->second.second.contains(es[k].origin.id)) {
                e.arg = std::clamp(int(j - k), 1, 255);
                break;
            }
    }
    for (SongEntry& e : es) e.origin = {};
}

void Project::transposePattern(int idx, int semis, const std::bitset<kTracks>& drumTracks) {
    if (idx < 0 || idx >= kPatterns) return;
    ensure(idx);
    Pattern& p = patterns[size_t(idx)];
    for (int t = 0; t < kTracks; ++t) {
        if (drumTracks.test(size_t(t)) || !p.lanes[size_t(t)]) continue;  // percussion tracks keep their slots
        const int defOct = tracks[size_t(t)].octave;
        Lane& l = p.edit(t);
        for (int v = 1; v <= kPolyMax; ++v)
            for (int st = 0; st < kSteps; ++st) {
                if (l.vp(v, st) < 0) continue;
                // Absolute note (60 = C4) moved by semis, then split again into an octave clipped to 0-9 (division
                // rounded down for a negative note) and a note within it, clipped to 0-12.
                const int abs = (octaveOf(l.vo(v, st), defOct) + 1) * 12 + l.vp(v, st) + semis;
                const int no = std::clamp((abs >= 0 ? abs / 12 : -((-abs + 11) / 12)) - 1, 0, 9);
                l.vp(v, st) = int16_t(std::clamp(abs - (no + 1) * 12, 0, 12));
                l.vo(v, st) = int8_t(octaveCode(no, defOct));
            }
    }
}

void adoptStepFx(Project& p, Pattern& pat, StepFxSource& src) {
    using ymengine::SeqCmd;
    for (int t = 0; t < kTracks; ++t) {
        if (!pat.lanes[size_t(t)]) continue;
        for (const bool master : {false, true}) {
            const SeqCmd k = master ? SeqCmd::MasterSet : SeqCmd::FxSet;
            for (int s = 0; s < kSteps; ++s) {
                const int from = ymengine::seqCmdParam(pat.lane(t).cmdAt(k, s));
                if (!pat.lane(t).cmdAt(k, s)) continue;
                uint8_t& to = (master ? src.masterTo : src.fxTo)[size_t(from)];
                if (!to) {
                    const size_t n = master ? (src.master ? src.master->size() : 0) : (src.fx ? src.fx->size() : 0);
                    const size_t have = master ? p.stepMaster.size() : p.stepFx.size();
                    if (from >= 1 && size_t(from) <= n && have < size_t(ymengine::kStepFxSlots)) {
                        if (master) p.stepMaster.push_back((*src.master)[size_t(from - 1)]);
                        else p.stepFx.push_back((*src.fx)[size_t(from - 1)]);
                        to = uint8_t(have + 1);
                    }
                }
                Lane& l = pat.edit(t);
                if (to) l.setCmd(s, ymengine::seqCmd(k, to));
                else l.clearCmd(k, s);
            }
        }
        // The pitch tables of its Mxx: M02 and beyond, table xx - 1 of the file.
        for (int s = 0; s < kSteps; ++s) {
            const uint16_t c = pat.lane(t).cmdAt(SeqCmd::Mod, s);
            const int from = ymengine::seqCmdParam(c) - 1;
            if (!c || from < 1) continue;
            uint8_t& to = src.pitchTo[size_t(std::min(from, 255))];
            const bool has = src.pitch && size_t(from) <= src.pitch->size() && (*src.pitch)[size_t(from - 1)].table.length;
            if (!to && has) {
                const PitchSlot& want = (*src.pitch)[size_t(from - 1)];
                size_t at = 0, free = p.pitchBank.size();
                for (; at < p.pitchBank.size(); ++at) {
                    if (p.pitchBank[at].table == want.table) break;
                    if (!p.pitchBank[at].table.length && free == p.pitchBank.size()) free = at;
                }
                if (at == p.pitchBank.size()) {
                    at = free;
                    if (at == p.pitchBank.size() && at < size_t(ymengine::kPitchTables)) p.pitchBank.emplace_back();
                    if (at < p.pitchBank.size()) p.pitchBank[at] = want;
                }
                if (at < p.pitchBank.size()) to = uint8_t(at + 1);
            }
            pat.edit(t).setCmd(s, ymengine::seqCmd(SeqCmd::Mod, has && to ? to + 1 : 1));
        }
    }
}

}  // namespace stym::ymseq
