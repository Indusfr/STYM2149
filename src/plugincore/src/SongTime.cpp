// STYM2149 — plugincore: times of the Song's entries (Song window)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of SongTime.h: the timing of the Song entries computed from the sequencer settings without rendering,
// and the baking of transpositions, variations and curves for the exports.
#include "plugincore/SongTime.h"

#include <bitset>

#include "plugincore/Mapping.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <tuple>

namespace stym::plugin {

namespace {
using ymseq::SongKind;
}

SongTimes songTimes(const NonParamState& st) { return songTimes(st, st.global); }

SongTimes songTimes(const NonParamState& st, const ymengine::GlobalParams& g) {
    SongTimes out;
    const ymseq::Project& p = st.seq;
    const auto& entries = p.song.entries;
    const int n = int(entries.size());
    out.entries.resize(size_t(n));
    if (n == 0) return out;
    const bool ticks = g.timing == ymengine::SeqTiming::Ticks;
    const double spb = ymengine::kStepsPerBeat[std::min<size_t>(g.resolution, ymengine::kSeqResolutions - 1)];
    // (the ticks per second: the VBL frames the replay plays)
    const double vbl = std::max(1.0, g.vblMilliHz ? g.vblMilliHz / 1000.0 : double(g.vblHz)) * g.framesRatio();
    const double stepsPerBar = spb * std::max(1, int(g.sigNum)) * 4.0 / std::max(1, int(g.sigDen));
    const int grooveN = std::clamp<int>(g.grooveLength, 1, ymengine::kGrooveSteps);

    // The time line of the curves, as the Driver plays them: each entry from the end of the one before, a
    // Loop of no length. The TK curve (in steps) and the tempo curve as the engine takes them (review 25/11/2026,
    // S-12).
    std::vector<int64_t> lineAt(size_t(n), 0);
    for (int i = 0, at = 0; i < n; ++i) {
        const ymseq::SongEntry& e = entries[size_t(i)];
        lineAt[size_t(i)] = at;
        at += p.entrySteps(e) * ymseq::Project::entryRepeats(e);  // a Rest repeats too
    }
    // Bug review 26/11/2026: the Sxx as the engine reads them (seqSpeedCmd): on the tracks of the mode, the
    // entry's variations played, the last one of the line winning (a track's On is a parameter, not known
    // here: every track counts).
    const int trackN = std::min(ymseq::kTracks, ymengine::studioMode(g.mode) ? ymengine::studioTracks(g.mode)
                                                                              : ymengine::authenticTracks(g.mode, g.ste));
    // The engine's songTempoAt(entry, last step): the tempo of the BPM rows up to `entry`, taken up after a jump back,
    // back to an entry of a tempo of its own (0).
    const auto tempoAt = [&](int entry) {
        for (int j = std::min(entry, n - 1); j >= 0; --j) {
            const ymseq::SongEntry& e = entries[size_t(j)];
            if (e.kind == SongKind::Loop) continue;
            if (e.kind == SongKind::Pattern) {
                const ymseq::Pattern& q = p.patterns[size_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1))];
                for (int s = std::clamp(q.steps, 1, ymseq::kSteps) - 1; s >= 0; --s)
                    if (q.bpm[size_t(s)] >= ymengine::kTempoCmdMin) return int(q.bpm[size_t(s)]);
            }
            if (e.bpm > 0) return 0;
        }
        return 0;
    };
    // The engine's songSpeedAt(entry, last step): the speed of the Sxx up to `entry` (the last track winning), taken up
    // after a jump back, back to an entry of a TK of its own; none: the song's speed.
    const auto speedAt = [&](int entry) {
        for (int j = std::min(entry, n - 1); j >= 0; --j) {
            const ymseq::SongEntry& e = entries[size_t(j)];
            if (e.kind == SongKind::Loop) continue;
            if (e.kind == SongKind::Pattern) {
                const ymseq::Pattern& q = p.patterns[size_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1))];
                for (int s = std::clamp(q.steps, 1, ymseq::kSteps) - 1; s >= 0; --s)
                    for (int t = trackN - 1; t >= 0; --t) {
                        const int tp = e.trackPattern(t);
                        if (tp < 0) continue;
                        const ymseq::LanePtr& l = p.patterns[size_t(std::clamp(tp, 0, ymseq::kPatterns - 1))].lanes[size_t(t)];
                        if (const int v = l ? ymengine::seqCmdParam(l->cmdAt(ymengine::SeqCmd::Speed, s)) : 0; v > 0)
                            return std::min(v, ymengine::kSpeedMax);
                    }
            }
            if (e.speed > 0) return std::min<int>(e.speed, ymengine::kSpeedMax);
        }
        return std::clamp<int>(g.speed, 1, ymengine::kSpeedMax);
    };
    const auto curve = [&](int param) -> const ymseq::AutoLane* {
        const ymseq::AutoLane* l = p.song.lane(param);
        return l && !l->points.empty() ? l : nullptr;
    };
    const ymseq::AutoLane* tkCurve = ticks ? curve(ymseq::kAutoTicks) : nullptr;
    const ymseq::AutoLane* bpmCurve = ticks ? nullptr : curve(ymseq::kAutoTempo);

    // One pass of entry i from the tempo state `cmd` (the BPM row held) and `speed` (Ticks): its seconds and steps;
    // `speed0` and `bpm0`, those of its first line.
    int cmd = 0, speed = std::clamp<int>(g.speed, 1, ymengine::kSpeedMax);
    int speed0 = 0;
    double bpm0 = 0;
    auto pass = [&](int i, double& steps) {
        const ymseq::SongEntry& e = entries[size_t(i)];
        steps = 0;
        if (e.kind == SongKind::Loop) return 0.0;
        if (e.bpm > 0) cmd = 0;  // an entry with its own tempo starts at it
        const bool pat = e.kind == SongKind::Pattern;
        const ymseq::Pattern* pt = pat ? &p.patterns[size_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1))] : nullptr;
        const int len = pat ? std::clamp(pt->steps, 1, ymseq::kSteps) : std::clamp(e.arg, 1, ymseq::kSteps);
        double sec = 0;
        for (int r = 0; r < std::max(1, e.rep); ++r) {
            if (r > 0 && e.bpm > 0) cmd = 0;  // each repeat too
            const bool own = ticks && e.speed > 0;
            if (own) speed = std::clamp(e.speed, 1, ymengine::kSpeedMax);  // its TK, each repeat
            int curveSet = 0;  // the TK curve set again at each repeat, the entry's TK winning on its line (S-1)
            for (int s = 0; s < len; ++s) {
                const double x = double(lineAt[size_t(i)] + int64_t(r) * len + s);
                if (ticks) {
                    if (tkCurve)
                        if (const int c = int(std::clamp(std::lround(tkCurve->valueAt(x, true)), 1L, long(ymengine::kSpeedMax)));
                            c != curveSet) {
                            curveSet = c;
                            if (!(own && s == 0)) speed = c;
                        }
                    if (pt)
                        for (int t = 0; t < trackN; ++t) {
                            const int tp = e.trackPattern(t);
                            if (tp < 0) continue;
                            const ymseq::LanePtr& l = p.patterns[size_t(std::clamp(tp, 0, ymseq::kPatterns - 1))].lanes[size_t(t)];
                            // (an empty track has no Sxx: O12; S00 changes nothing)
                            if (const int v = l ? ymengine::seqCmdParam(l->cmdAt(ymengine::SeqCmd::Speed, s)) : 0; v > 0)
                                speed = std::min(v, ymengine::kSpeedMax);
                        }
                    if (r == 0 && s == 0) speed0 = speed;
                    const int k = speed + std::min<int>(g.groove[size_t(s % grooveN)], ymengine::kGrooveMax);
                    sec += k / vbl;
                } else {
                    if (pt && pt->bpm[size_t(s)] >= ymengine::kTempoCmdMin) cmd = pt->bpm[size_t(s)];
                    const double bpm = cmd > 0                                             ? cmd
                                       : bpmCurve && bpmCurve->valueAt(x, false) > 0 ? double(bpmCurve->valueAt(x, false))
                                       : e.bpm > 0                                         ? e.bpm
                                                                                           : std::max(1.0, g.tempo);
                    if (r == 0 && s == 0) bpm0 = bpm;
                    sec += 60.0 / (bpm * spb);
                }
            }
            steps += len;
        }
        return sec;
    };

    // The first pass in the Song's order, the jumps taken (each jump's section replayed its times, as the
    // sequencer's songNext does).
    std::vector<bool> reached(size_t(n), false);
    double t = 0, stepsAt = 0;
    int loopAt = -1, loopCount = 0;
    for (int pos = 0, guard = 0; pos < n && guard < 1 << 20; ++guard) {
        const ymseq::SongEntry& e = entries[size_t(pos)];
        if (e.kind == SongKind::Loop) {
            int floor = 0;
            for (int k = pos - 1; k >= 0; --k)
                if (entries[size_t(k)].kind == SongKind::Loop) {
                    floor = k + 1;
                    break;
                }
            const int target = std::max(floor, pos - std::max(1, e.arg));
            if (loopAt != pos) {
                loopAt = pos;
                loopCount = 0;
            }
            if (target < pos && loopCount < std::max(1, e.rep)) {
                ++loopCount;
                pos = target;
                cmd = tempoAt(target - 1);  // the engine takes the BPM rows' tempo up again
                if (ticks) speed = speedAt(target - 1);  // and the Sxx' speed
            } else {
                loopAt = -1;
                loopCount = 0;
                if (!reached[size_t(pos)]) {
                    reached[size_t(pos)] = true;
                    auto& et = out.entries[size_t(pos)];
                    et.start = t;
                    const double bars = stepsAt / stepsPerBar;
                    et.bar = int(std::floor(bars + 1e-9)) + 1;
                    et.beat = int(std::floor((bars - (et.bar - 1)) * std::max(1, int(g.sigNum)) + 1e-9)) + 1;
                }
                ++pos;
            }
            continue;
        }
        double steps = 0;
        const int cmdIn = cmd, speedIn = speed;
        const double sec = pass(pos, steps);
        if (!reached[size_t(pos)]) {
            reached[size_t(pos)] = true;
            auto& et = out.entries[size_t(pos)];
            et.bpmIn = cmdIn;
            et.speedIn = speedIn;
            et.speedStart = ticks ? speed0 : 0;
            et.bpmStart = ticks ? 0 : bpm0;
            et.start = t;
            et.seconds = sec;
            const double bars = stepsAt / stepsPerBar;
            et.bar = int(std::floor(bars + 1e-9)) + 1;
            et.beat = int(std::floor((bars - (et.bar - 1)) * std::max(1, int(g.sigNum)) + 1e-9)) + 1;
        }
        t += sec;
        stepsAt += steps;
        ++pos;
    }
    out.total = t;
    out.bars = int(std::ceil(stepsAt / stepsPerBar - 1e-9));
    return out;
}

bool keepSongRange(NonParamState& st, int from, int to) {
    ymseq::Song& song = st.seq.song;
    const int n = song.size();
    from = std::max(from, 0);
    to = std::min(to, n - 1);
    if (n == 0 || from > to) return false;
    const SongTimes t = songTimes(st);
    const SongEntryTime& at = t.entries[size_t(from)];
    std::vector<ymseq::SongEntry> part(song.entries.begin() + from, song.entries.begin() + to + 1);
    for (int k = 0; k < int(part.size()); ++k) {
        ymseq::SongEntry& e = part[size_t(k)];
        e.restart = e.cycleIn = e.cycleOut = false;
        if (e.kind == SongKind::Loop) e.arg = std::clamp(e.arg, 1, std::max(1, k));
    }
    ymseq::SongEntry& first = part.front();
    if (first.kind != SongKind::Loop && first.bpm == 0 && at.bpmIn > 0) first.bpm = at.bpmIn;
    if (at.speedIn > 0) st.global.speed = uint8_t(at.speedIn);
    // Bug review 26/11/2026: the curves as they are over the range, its start at 0 (the value there kept by a
    // point of its own), the points before and after it dropped.
    int begin = 0, span = 0;
    for (int k = 0; k <= to; ++k) {
        const ymseq::SongEntry& e = song.entries[size_t(k)];
        (k < from ? begin : span) += st.seq.entrySteps(e) * ymseq::Project::entryRepeats(e);
    }
    for (ymseq::AutoLane& l : song.automation) {
        if (l.points.empty()) continue;
        bool stepped = l.param == ymseq::kAutoTicks;
        if (l.param >= 0 && l.param < kParamCount) {
            const ParamSpec& spec = paramSpec(l.param);
            stepped = spec.kind == ParamKind::Bool || spec.kind == ParamKind::Choice;
        }
        std::vector<ymseq::AutoPoint> pts;
        auto before = std::find_if(l.points.rbegin(), l.points.rend(), [begin](const ymseq::AutoPoint& q) { return q.step <= begin; });
        if (before != l.points.rend() && before->step < begin) {
            ymseq::AutoPoint q = *before;
            q.step = 0;
            q.value = l.valueAt(begin, stepped);
            if (q.shape == ymseq::AutoShape::Smooth || q.shape == ymseq::AutoShape::Curve) q.shape = ymseq::AutoShape::Linear;
            pts.push_back(q);
        } else if (before == l.points.rend()) {  // before the first point the value is the first one's
            ymseq::AutoPoint q = l.points.front();
            q.step = 0;
            pts.push_back(q);
        }
        for (const ymseq::AutoPoint& q : l.points)
            if (q.step >= begin && q.step < begin + span) {
                pts.push_back(q);
                pts.back().step -= begin;
            }
        if (pts.size() > 1 && pts[0].step == pts[1].step) pts.erase(pts.begin());
        l.points = std::move(pts);
    }
    song.entries = std::move(part);
    return true;
}

std::string clockText(double seconds) {
    const long s = std::lround(std::max(0.0, seconds));
    char buf[24];
    if (s >= 3600) std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(buf, sizeof buf, "%ld:%02ld", s / 60, s % 60);
    return buf;
}

int bakePolymetryForExport(NonParamState& state) {
    int left = 0;
    ymseq::Project& p = state.seq;
    const int res = state.global.resolution;
    for (int t = 0; t < ymseq::kTracks; ++t) {
        ymseq::TrackSeq& ts = p.tracks[size_t(t)];
        const auto restart = ymengine::SeqRestart(ts.restart);
        if (ts.phase == 0 && restart == ymengine::SeqRestart::Play) continue;
        if (restart == ymengine::SeqRestart::SongEntry) {
            ++left;
            ts.restart = 0;
        }
        const bool unroll = restart == ymengine::SeqRestart::Pattern && ts.length > 0;
        int dp = 1, dq = 1;
        const bool div = ymengine::seqDivision(res, ts.division, dp, dq);
        for (int q = 0; q < ymseq::kPatterns; ++q) {
            ymseq::Pattern& pat = p.patterns[size_t(q)];
            if (!p.used.test(size_t(q)) || !pat.lanes[size_t(t)]) continue;
            const int patLen = div ? ymengine::seqDivisionSteps(pat.steps, dp, dq) : std::max(1, pat.steps);
            const int loop = ts.length > 0 ? ts.length : patLen;
            const ymseq::Lane src = *pat.lanes[size_t(t)];
            ymseq::Lane& l = pat.edit(t);
            // Its steps read from the loop: from its phase, over the loop (rotated) or over the pattern (unrolled).
            const int n = unroll ? patLen : loop;
            for (int s = 0; s < n; ++s) l.copyStep(s, src, (s + ts.phase) % loop);
            pat.compact();
        }
        if (unroll) {
            ts.length = 0;
            state.tracks[size_t(t)].seq.length = 0;
        }
        ts.phase = 0;
        ts.restart = 0;
        state.tracks[size_t(t)].seq.phase = 0;
        state.tracks[size_t(t)].seq.restart = 0;
    }
    return left;
}

namespace {
// Review 25/11/2026, S-3: the order lists of the exports carry no speed, so in Ticks timing a Rest whose TK
// or the TK curve sets the speed while it plays becomes a pattern entry, an empty pattern of its
// length (Sxx on its first line for its TK); a Note-off keeps its release on a first line of its own, the rest of it
// such a pattern (its TK one line late, Claude's choice PROPOSED; one of one line gives its TK to the entry after it).
// The Loops count the entries again. Returns the entries left as they were for want of a free pattern.
int restsAsPatterns(const ParamValues& values, NonParamState& state) {
    ymseq::Project& p = state.seq;
    std::vector<ymseq::Song> all = p.allSongs();
    const bool studio = ymengine::studioMode(voiceMode(values));
    std::bitset<ymseq::kPatterns> taken = p.used;
    for (const ymseq::Song& sg : all)
        for (const ymseq::SongEntry& e : sg.entries) {
            if (e.kind != SongKind::Pattern) continue;
            taken.set(size_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1)));
            for (const auto& [t, q] : e.tracks)
                if (q >= 0 && q < ymseq::kPatterns) taken.set(size_t(q));
        }
    std::map<std::pair<int, int>, int> made;  // steps, ticks -> the pattern
    int next = 0, left = 0;
    const auto slotFor = [&](int steps, int ticks) {
        if (const auto it = made.find({steps, ticks}); it != made.end()) return it->second;
        while (next < ymseq::kPatterns && taken.test(size_t(next))) ++next;
        if (next >= ymseq::kPatterns) return -1;
        ymseq::Pattern q;
        q.steps = steps;
        if (ticks > 0) p.setSpeedAt(q, 0, ticks);
        p.patterns[size_t(next)] = q;
        p.used.set(size_t(next));
        taken.set(size_t(next));
        return made[{steps, ticks}] = next++;
    };
    for (ymseq::Song& sg : all) {
        const ymseq::AutoLane* l = sg.lane(ymseq::kAutoTicks);
        const bool curve = !studio && l && !l->points.empty();
        std::vector<ymseq::SongEntry> out;
        std::vector<int> firstOf;
        int carry = 0;  // the TK of a Note-off of one line, for the entry after it
        bool changed = false;
        for (const ymseq::SongEntry& src : sg.entries) {
            firstOf.push_back(int(out.size()));
            ymseq::SongEntry e = src;
            if (e.kind != SongKind::Loop && carry) {
                if (!e.speed) e.speed = carry;
                carry = 0;
                changed = true;
            }
            const bool rest = e.kind == SongKind::Rest, off = e.kind == SongKind::NoteOff;
            if ((rest || off) && (e.speed > 0 || curve)) {
                const int len = std::clamp(e.arg, 1, ymseq::kSteps);
                if (rest || (len > 1 && e.rep <= 1)) {
                    const int q = slotFor(rest ? len : len - 1, e.speed);
                    if (q < 0) {
                        if (e.speed > 0) ++left;
                    } else {
                        changed = true;
                        ymseq::SongEntry n = e;
                        n.kind = SongKind::Pattern;
                        n.pat = q;
                        n.arg = 0;
                        n.speed = 0;
                        if (off) {  // its release on its first line, then the rest
                            ymseq::SongEntry first = e;
                            first.arg = 1;
                            first.speed = 0;
                            first.cycleOut = false;
                            out.push_back(first);
                            n.marker.clear();
                            n.restart = n.cycleIn = false;
                        }
                        out.push_back(std::move(n));
                        continue;
                    }
                } else if (e.speed > 0) {
                    carry = e.speed;
                    e.speed = 0;
                    changed = true;
                }
            }
            out.push_back(std::move(e));
        }
        if (carry) ++left;  // a Note-off of one line last: its TK lost
        if (!changed) continue;
        // A Loop replays as many entries as before it.
        for (size_t i = 0; i < sg.entries.size(); ++i) {
            const ymseq::SongEntry& e = sg.entries[i];
            if (e.kind != SongKind::Loop || i == 0) continue;
            const int back = std::clamp(e.arg, 1, int(i));
            out[size_t(firstOf[i])].arg = std::clamp(firstOf[i] - firstOf[i - size_t(back)], 1, 255);
        }
        sg.entries = std::move(out);
    }
    p.setSongs(std::move(all), p.songIndex);
    return left;
}
}  // namespace

int bakeSongForExport(const ParamValues& values, NonParamState& state, std::vector<std::string>* notes) {
    bakePolymetryForExport(state);
    std::bitset<ymseq::kTracks> drums;
    for (int t = 0; t < ymseq::kTracks; ++t) {
        const ymengine::Generator g = effectiveGenerator(values, t);
        drums.set(size_t(t), g == ymengine::Generator::Digidrum || g == ymengine::Generator::Chipdrum);
    }
    // The entries' TK plays in Ticks timing only: in BPM timing it makes no pattern of its own.
    if (state.global.timing != ymengine::SeqTiming::Ticks) {
        std::vector<ymseq::Song> all = state.seq.allSongs();
        for (ymseq::Song& sg : all)
            for (ymseq::SongEntry& e : sg.entries) e.speed = 0;
        state.seq.setSongs(std::move(all), state.seq.songIndex);
    }
    int left = state.global.timing == ymengine::SeqTiming::Ticks ? restsAsPatterns(values, state) : 0;
    left += state.seq.bakeSongVariations(drums);
    return left + bakeCurvesForExport(values, state, notes);
}

int bakeCurvesForExport(const ParamValues& values, NonParamState& state, std::vector<std::string>* notes) {
    if (ymengine::studioMode(voiceMode(values))) return 0;
    ymseq::Project& p = state.seq;
    std::vector<ymseq::Song> all = p.allSongs();
    bool any = false;
    for (const ymseq::Song& s : all)
        for (const ymseq::AutoLane& l : s.automation) any = any || !l.points.empty();
    if (!any) return 0;
    const bool bpmTiming = state.global.timing == ymengine::SeqTiming::Bpm;
    const bool gateAll = value(values, Global::GateAll) >= 0.5f;
    // A free pattern: never created, or played by no entry of any Song (as bakeSongVariations finds them).
    std::bitset<ymseq::kPatterns> taken = p.used;
    for (const ymseq::Song& s : all)
        for (const ymseq::SongEntry& e : s.entries)
            if (e.kind == SongKind::Pattern) taken.set(size_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1)));
    int nextPat = 0, nextIns = 0, left = 0;
    // The sounds of the tracks at the values of their curves, one instrument each (the notes without INS).
    std::map<std::pair<int, std::vector<float>>, int> sounds;
    const auto soundOf = [&](int t, const std::vector<std::pair<int, float>>& set) -> int {
        std::vector<float> key;
        for (const auto& [i, v] : set) key.push_back(float(i)), key.push_back(v);
        if (const auto it = sounds.find({t, key}); it != sounds.end()) return it->second;
        while (nextIns < ymengine::kInstruments && state.instruments[size_t(nextIns)].used) ++nextIns;
        if (nextIns >= ymengine::kInstruments) return -1;
        ParamValues v = values;
        for (const auto& [i, x] : set) v[size_t(i)] = clampToSpec(paramSpec(i), x);
        const ymengine::TrackParams tp = toTrack(v, t, state.tracks[size_t(t)]);
        Instrument& ins = state.instruments[size_t(nextIns)];
        ins = Instrument{};
        ins.used = true;
        ins.name = "Curve " + std::to_string(nextIns + 1);
        ins.patch = tp.patch;
        ins.arp = tp.arp;
        ins.level = double(value(v, t, Track::Level)) / 100;
        ins.gate = double(value(v, t, Track::Gate)) / 100;
        return sounds[{t, key}] = nextIns++;
    };
    // The patterns built: the source pattern and the values of the curves at each of its steps.
    std::map<std::pair<int, std::vector<int>>, int> built;
    // What the bake leaves out or changes: the tracks whose curves are left out, a tempo outside the rows'.
    std::set<int> skipped;
    bool tempoClamped = false;
    for (ymseq::Song& song : all) {
        std::vector<const ymseq::AutoLane*> lanes;
        for (const ymseq::AutoLane& l : song.automation) {
            if (l.points.empty()) continue;
            if (l.param == ymseq::kAutoTempo   ? bpmTiming
                : l.param == ymseq::kAutoTicks ? !bpmTiming
                                               : authenticCurveParam(l.param))
                lanes.push_back(&l);
        }
        if (lanes.empty()) continue;
        // The time line of the curves, as the Driver plays them: each entry from the end of the one before.
        std::vector<ymseq::SongEntry> out;
        std::vector<int> firstOf, lastOf;  // the entries made from each one
        int at = 0;
        // The BPM row held by the engine in the written order (seqBpm: a row hides the curve until an entry of a
        // tempo of its own).
        int held = 0;
        for (const ymseq::SongEntry& e : song.entries) {
            firstOf.push_back(int(out.size()));
            if (e.kind != SongKind::Pattern) {
                at += p.entrySteps(e) * ymseq::Project::entryRepeats(e);  // a Rest repeats too
                if (e.kind != SongKind::Loop && e.bpm > 0) held = 0;
                out.push_back(e);
                lastOf.push_back(int(out.size()) - 1);
                continue;
            }
            const int src = std::clamp(e.pat, 0, ymseq::kPatterns - 1);
            const ymseq::Pattern& pat = p.patterns[size_t(src)];
            const int len = std::max(1, pat.steps), reps = std::max(1, e.rep);
            std::vector<int> slots;
            for (int r = 0; r < reps; ++r) {
                if (e.bpm > 0) held = 0;  // an entry of its own tempo starts at it, each repeat
                std::vector<float> key;
                for (const ymseq::AutoLane* l : lanes) {
                    const bool stepped = l->param == ymseq::kAutoTicks ||
                                         (l->param != ymseq::kAutoTempo &&
                                          (paramSpec(l->param).kind == ParamKind::Bool ||
                                           paramSpec(l->param).kind == ParamKind::Choice));
                    for (int s = 0; s < len; ++s) key.push_back(l->valueAt(double(at + s), stepped));
                }
                at += len;
                // Gate: GAT on the notes without one. The sound: an instrument of the track's sound at the curves'
                // values on the notes without INS (the value at the note's start). Tempo: the BPM row where its value
                // changes. The step's own values win. What changes, written down, finds a pattern built the same.
                ymseq::Pattern q = pat;
                std::vector<int> what;
                size_t k = 0;
                std::map<int, std::vector<std::pair<int, std::vector<float>>>> trackSet;  // track -> param, values
                for (const ymseq::AutoLane* l : lanes) {
                    const float* v = key.data() + k;
                    k += size_t(len);
                    if (l->param == ymseq::kAutoTicks) {
                        // An Sxx where its value changes and on the first line of each pattern (each entry, each
                        // repeat), as the engine sets it (review 25/11/2026, S-1): the curve's value followed
                        // on every line, a line's own Sxx (the entry's TK baked on line 0 too) winning there and kept
                        // until the curve moves. On every track that follows the pattern's steps (S-11).
                        int lastTk = -1;
                        for (int s = 0; s < len; ++s) {
                            const int tk = int(std::clamp(std::lround(v[s]), 1L, long(ymengine::kSpeedMax)));
                            if (tk != lastTk && !p.speedAt(q, s)) {
                                p.setSpeedAt(q, s, tk);
                                what.insert(what.end(), {-2, s, tk});
                            }
                            lastTk = tk;
                        }
                        continue;
                    }
                    if (l->param == ymseq::kAutoTempo) {
                        int lastBpm = -1;
                        for (int s = 0; s < len; ++s) {
                            const long raw = std::lround(v[s]);
                            const int b = int(std::clamp(raw, long(ymengine::kTempoCmdMin), 255L));
                            if (q.bpm[size_t(s)] >= ymengine::kTempoCmdMin) {
                                lastBpm = held = q.bpm[size_t(s)];
                            } else if (held > 0) {
                                continue;  // under the row's tempo, the curve plays nothing
                            } else if (b != lastBpm) {
                                tempoClamped = tempoClamped || b != raw;
                                q.bpm[size_t(s)] = uint8_t(lastBpm = b);
                                what.insert(what.end(), {-1, s, b});
                            }
                        }
                        continue;
                    }
                    const ParamSpec& spec = paramSpec(l->param);
                    const int t = spec.track;
                    if (t < 0 || t >= ymseq::kTracks || !q.lanes[size_t(t)]) continue;
                    if (p.tracks[size_t(t)].length > 0 || p.tracks[size_t(t)].division >= 0) {
                        skipped.insert(t);
                        continue;
                    }
                    if (Track(spec.field) == Track::Gate) {
                        if (gateAll) continue;
                        for (int s = 0; s < len; ++s)
                            if (q.lane(t).pat[size_t(s)] >= 0 && !q.lane(t).gat[size_t(s)]) {
                                const int g = int(std::clamp(std::lround(v[s]), 5L, 95L));
                                q.edit(t).gat[size_t(s)] = uint8_t(g);
                                what.insert(what.end(), {t, s, -g});
                            }
                        continue;
                    }
                    trackSet[t].push_back({l->param, std::vector<float>(v, v + len)});
                }
                for (const auto& [t, sets] : trackSet)
                    for (int s = 0; s < len; ++s) {
                        if (q.lane(t).pat[size_t(s)] < 0 || q.lane(t).ins[size_t(s)]) continue;
                        std::vector<std::pair<int, float>> set;
                        bool differs = false;
                        for (const auto& [i, vs] : sets) {
                            set.push_back({i, clampToSpec(paramSpec(i), vs[size_t(s)])});
                            differs = differs || set.back().second != clampToSpec(paramSpec(i), values[size_t(i)]);
                        }
                        if (!differs) continue;  // the track's own sound
                        if (const int ins = soundOf(t, set); ins >= 0) {
                            q.edit(t).ins[size_t(s)] = uint16_t(ins + 1);
                            what.insert(what.end(), {t, s, ins + 1});
                        }
                    }
                int slot = src;
                if (!what.empty()) {
                    if (const auto it = built.find({src, what}); it != built.end()) slot = it->second;
                    else {
                        while (nextPat < ymseq::kPatterns && taken.test(size_t(nextPat))) ++nextPat;
                        if (nextPat < ymseq::kPatterns) {
                            slot = nextPat;
                            taken.set(size_t(slot));
                            q.compact();
                            p.patterns[size_t(slot)] = std::move(q);
                            p.used.set(size_t(slot));
                            built[{src, what}] = slot;
                        } else {
                            ++left;
                        }
                    }
                }
                slots.push_back(slot);
            }
            // The same pattern at each repeat: one entry with its repeats; otherwise one entry per repeat.
            if (std::all_of(slots.begin(), slots.end(), [&](int x) { return x == slots.front(); })) {
                ymseq::SongEntry n = e;
                n.pat = slots.front();
                out.push_back(n);
            } else {
                for (int r = 0; r < reps; ++r) {
                    ymseq::SongEntry n = e;
                    n.rep = 1;
                    n.pat = slots[size_t(r)];
                    if (r > 0) n.restart = n.cycleIn = false, n.marker.clear();
                    if (r < reps - 1) n.cycleOut = false;
                    out.push_back(n);
                }
            }
            lastOf.push_back(int(out.size()) - 1);
        }
        // A Loop replays the entries before it: as many of the new ones.
        for (size_t i = 0; i < song.entries.size(); ++i) {
            const ymseq::SongEntry& e = song.entries[i];
            // A Loop first in the Song has nothing to replay, and the engine skips it (review 22/11/2026, R41: the
            // clamp below had an empty range).
            if (e.kind != SongKind::Loop || i == 0) continue;
            const int back = std::clamp(e.arg, 1, int(i));
            ymseq::SongEntry& n = out[size_t(firstOf[i])];
            n.arg = std::clamp(firstOf[i] - firstOf[i - size_t(back)], 1, 255);
        }
        song.entries = std::move(out);
    }
    p.setSongs(std::move(all), p.songIndex);
    if (notes) {
        for (const int t : skipped)
            notes->push_back("Track " + std::to_string(t + 1) +
                             ": its curves left out (a length or a division of its own)");
        if (tempoClamped) notes->push_back("Tempo curve written within 32-255 BPM (the BPM rows' range)");
    }
    return left;
}

}  // namespace stym::plugin
