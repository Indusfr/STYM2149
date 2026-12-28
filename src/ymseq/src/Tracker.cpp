// STYM2149 — ymseq: the pattern read and written as a tracker (Tracker window)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymseq/Tracker.h"
#include "ymseq/Tables.h"
#include "ymengine/Pitch.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace stym::ymseq {

using ymengine::SeqCmd;

namespace {

size_t u(int s) noexcept { return size_t(s); }
bool inLane(int s) noexcept { return s >= 0 && s < kSteps; }

// A note (root) sounds at step s: it starts there or a TIE holds it there (noteStartOf).
bool covered(const Lane& l, int s) noexcept { return inLane(s) && noteStartOf(l, s) >= 0; }

// First step after s holding a note, or n.
int nextNote(const Lane& l, int s, int n) noexcept {
    for (int k = s + 1; k < n; ++k)
        if (l.pat[u(k)] >= 0) return k;
    return n;
}

// The note sounding at s - 1 made to sound on up to step `to` (included): TIE on every step from its start, no note
// eaten (the steps up to `to` hold none).
void holdTo(Lane& l, int s, int to) noexcept {
    const int p = noteStartOf(l, s - 1);
    if (p < 0) return;
    for (int k = p; k <= to; ++k) l.tie[u(k)] = 1;
}

// The root of step s removed with its TIE run (its chord voices stay, with their own lengths). A percussion step keeps
// its OCT, a row of its own there.
void removeNote(LaneEditor& ed, Lane& l, int s, bool drum) noexcept {
    const int n = ed.noteLenAt(s);
    l.pat[u(s)] = -1;
    if (!drum) l.oct[u(s)] = 0;
    for (int k = s; k < s + n && k < kSteps; ++k) l.tie[u(k)] = 0;
}

}  // namespace

TrackerNote trackerNoteAt(const Lane& l, int s, int length, bool drum) noexcept {
    if (!inLane(s) || s >= length) return TrackerNote::Empty;
    if (l.pat[u(s)] >= 0) return TrackerNote::Note;
    if (covered(l, s)) return TrackerNote::Held;
    if (!drum && s > 0 && covered(l, s - 1)) return TrackerNote::Off;
    return TrackerNote::Empty;
}

bool trackerChord(const Lane& l, int s) noexcept {
    if (!inLane(s)) return false;
    return std::any_of(l.vpat.begin(), l.vpat.end(), [s](const auto& v) { return v[u(s)] >= 0; });
}

std::vector<std::string_view> trackerOtherRows(const Lane& l, int s, bool drum) {
    std::vector<std::string_view> out;
    if (!inLane(s)) return out;
    const size_t i = u(s);
    if (l.mix[i]) out.emplace_back("SRC");
    if (l.fx[i]) out.emplace_back("GEN");
    if (l.afl[i]) out.emplace_back("ARP");
    if (l.slide[i]) out.emplace_back("SLD");
    if (l.slc[i]) out.emplace_back("CRV");
    if (l.gat[i]) out.emplace_back("GAT");
    if (l.pnr[i]) out.emplace_back("PAN");
    if (l.rtg[i]) out.emplace_back("RTG");
    if (l.cnd[i]) out.emplace_back("CND");
    if (drum && l.oct[i]) out.emplace_back("OCT");
    if (l.ton[i]) out.emplace_back("TON");
    if (l.slt[i]) out.emplace_back("SLT");
    return out;
}

namespace {
constexpr std::array<std::string_view, kTrackerRows> kRowNames = {"SLT", "OCT", "TON", "GEN", "SRC", "SLD",
                                                                  "CRV", "CND", "RTG", "GAT", "PAN"};
constexpr std::array<Row, kTrackerRows> kRowModel = {Row::Slt, Row::Oct, Row::Ton, Row::Fx,  Row::Mix, Row::Slide,
                                                     Row::Slc, Row::Cnd, Row::Rtg, Row::Gat, Row::Pnr};
char hexc(int v) noexcept { return "0123456789ABCDEF"[v & 15]; }
}  // namespace

std::string_view trackerRowName(TrackerRow r) noexcept { return kRowNames[size_t(r)]; }
Row trackerRowModel(TrackerRow r) noexcept { return kRowModel[size_t(r)]; }
bool trackerRowOn(TrackerRow r, bool drum) noexcept { return r != TrackerRow::Oct || drum; }
bool trackerRowSigned(TrackerRow r) noexcept {
    return r == TrackerRow::Ton || r == TrackerRow::Oct || r == TrackerRow::Pan;
}

bool trackerRowSet(const Lane& l, TrackerRow r, int s) noexcept {
    return inLane(s) && l.get(trackerRowModel(r), s) != 0;
}

std::string trackerRowText(const Lane& l, TrackerRow r, int s) {
    // The Piano Roll's notation of the row (SeqGrid's cells), three characters (Indus, 13/11/2026 10:24).
    static constexpr std::array<const char*, 9> kSrc = {"", "T", "N", "TN", "E", "TE", "NE", "TNE", "OFF"};
    static constexpr std::array<const char*, 6> kGen = {"", "CV", "SID", "SB", "CD", "FM"};
    static constexpr std::array<const char*, 8> kCnd = {"", "1:2", "2:2", "1:4", "4:4", "25", "50", "75"};
    if (!trackerRowSet(l, r, s)) return "...";
    const int v = l.get(trackerRowModel(r), s);
    auto sg = [](int x) { return x > 0 ? "+" + std::to_string(x) : std::to_string(x); };
    std::string t;
    switch (r) {
    case TrackerRow::Slt: t = std::to_string(std::clamp(v, 1, 8)); break;
    case TrackerRow::Oct:
    case TrackerRow::Ton: t = sg(v); break;
    case TrackerRow::Gen: t = kGen[size_t(std::clamp(v, 0, 5))]; break;
    case TrackerRow::Src: t = kSrc[size_t(std::clamp(v, 0, 8))]; break;
    case TrackerRow::Sld: t = "On"; break;
    case TrackerRow::Crv: t = std::string(kSlideCurveShort[size_t(std::clamp(v, 0, ymengine::kSlideCurves - 1))]); break;
    case TrackerRow::Cnd: t = kCnd[size_t(std::clamp(v, 0, 7))]; break;
    case TrackerRow::Rtg: t = std::to_string(std::clamp(v, 0, 3) + 1); break;
    case TrackerRow::Gat: t = std::to_string(std::clamp(v, 0, 100)); break;
    case TrackerRow::Pan: {
        const int p = int(std::lround((v - kPanCenter) / 10.0));
        t = p == 0 ? "C" : std::string(p < 0 ? "L" : "R") + std::to_string(std::abs(p));
        break;
    }
    }
    t.resize(3, ' ');
    return t;
}

void trackerRowDigit(Lane& l, TrackerRow r, int s, int d, bool srcOff) noexcept {
    if (!inLane(s)) return;
    d &= 15;
    const Row row = trackerRowModel(r);
    const int cur = l.get(row, s);
    int v = d;
    switch (r) {
    case TrackerRow::Slt: v = std::min(d, 8); break;
    case TrackerRow::Gen: v = std::min(d, ymengine::kSeqFxMax); break;
    case TrackerRow::Src: v = std::min(d, srcOff ? ymengine::kSeqMixOff : ymengine::kSeqMixOff - 1); break;
    case TrackerRow::Sld: v = d ? 1 : 0; break;
    case TrackerRow::Crv: v = std::min(d, ymengine::kSlideCurves - 1); break;
    case TrackerRow::Cnd: v = std::min(d, 7); break;
    case TrackerRow::Rtg: v = std::clamp(d, 1, 4) - 1; break;
    case TrackerRow::Gat: {  // in decimal, as shown: a hexadecimal letter is no digit there
        if (d > 9) return;
        v = cur * 10 + d;
        if (v > 100) v = d;
        break;
    }
    case TrackerRow::Ton: v = std::min(d, 12) * (cur < 0 ? -1 : 1); break;
    case TrackerRow::Oct: v = std::min(d, 3) * (cur < 0 ? -1 : 1); break;
    case TrackerRow::Pan: {
        const bool neg = cur && cur < kPanCenter;
        v = std::min(d, 10) * (neg ? -1 : 1) * 10 + kPanCenter;
        break;
    }
    }
    l.set(row, s, v);
}

void trackerRowNegate(Lane& l, TrackerRow r, int s) noexcept {
    if (!inLane(s) || !trackerRowSigned(r)) return;
    const Row row = trackerRowModel(r);
    const int cur = l.get(row, s);
    if (r == TrackerRow::Pan) {
        if (cur) l.set(row, s, 2 * kPanCenter - cur);
        return;
    }
    l.set(row, s, -cur);
}

// Txx and Sxx are not in the effect columns: BPM and TIK, the columns of the lines on the left.
bool trackerCmdKind(SeqCmd k) noexcept {
    return k != SeqCmd::None && !ymengine::seqCmdRetired(k) && k != SeqCmd::Tempo && k != SeqCmd::Speed;
}

std::pair<int, int> trackerCmdRange(SeqCmd k) noexcept {
    namespace e = ymengine;
    switch (k) {
    case SeqCmd::Shape: return {e::kShapeCmdMin, e::kShapeCmdMax};
    case SeqCmd::Fine: return {0, e::kFineCmdMax};
    case SeqCmd::EnvCurve:
    case SeqCmd::NoiseCurve: return {0, int(ymengine::SlideCurve::Period) - 1};  // (Period: the notes')
    case SeqCmd::Insert:
    case SeqCmd::Send: return {0, e::kMixCmdMax};
    case SeqCmd::DigiChannel: return {0, e::kDigiChannelCmdMax};
    case SeqCmd::SteBass:
    case SeqCmd::SteTreble: return {0, e::kSteToneCmdMax};
    case SeqCmd::LmcMaster: return {0, e::kLmcMasterMax};
    case SeqCmd::LmcLeft:
    case SeqCmd::LmcRight: return {0, e::kLmcSideMax};
    case SeqCmd::LmcMix: return {0, e::kLmcMixMax};
    case SeqCmd::SidDepth: return {0, e::kSidDepthCmdMax};
    case SeqCmd::TimerBDetune: return {0, e::kTimerBCmdMax};
    case SeqCmd::Strum: return {0, e::kStrumCmdMax};
    case SeqCmd::VolMode: return {0, e::kVolModeCmdMax};
    default: return {0, 255};
    }
}

bool trackerCmdDigit(uint16_t& cmd, bool high, int d) noexcept {
    const SeqCmd k = ymengine::seqCmdKind(cmd);
    if (k == SeqCmd::None || d < 0 || d > 15) return false;
    const auto [lo, hi] = trackerCmdRange(k);
    const int v = ymengine::seqCmdParam(cmd);
    int w = 0;
    if (high) {
        if (d * 16 > hi || d * 16 + 15 < lo) return false;  // no low digit would give a value of the kind
        w = std::clamp(d * 16 + (v & 15), lo, hi);
    } else {
        w = (v & 0xF0) | d;
        if (w < lo || w > hi) return false;
    }
    cmd = ymengine::seqCmd(k, w);
    return true;
}

SeqCmd trackerCmdOf(char32_t letter) noexcept {
    for (int k = 1; k < ymengine::kSeqCmds; ++k)
        if (char32_t(ymengine::kSeqCmdLetters[u(k)]) == letter && trackerCmdKind(SeqCmd(k))) return SeqCmd(k);
    return SeqCmd::None;
}

std::vector<uint16_t> trackerCmds(const Lane& l, int s, SeqCmd skip) {
    std::vector<uint16_t> out;
    if (!inLane(s)) return out;
    for (int k = 1; k < ymengine::kSeqCmds; ++k)
        if (trackerCmdKind(SeqCmd(k)) && SeqCmd(k) != skip)
            if (const uint16_t c = l.cmdAt(SeqCmd(k), s)) out.push_back(c);
    return out;
}

int trackerCmdsUsed(const Lane& l, int n, SeqCmd skip) {
    int most = 0;
    for (int s = 0; s < n && inLane(s); ++s) {
        int here = 0;
        for (int k = 1; k < ymengine::kSeqCmds; ++k)
            if (trackerCmdKind(SeqCmd(k)) && SeqCmd(k) != skip && l.cmdAt(SeqCmd(k), s)) ++here;
        most = std::max(most, here);
    }
    return most;
}

bool trackerInterpolate(Lane& l, int s1, int s2, bool drum) {
    if (!inLane(s1) || !inLane(s2) || s2 - s1 < 2) return false;
    const Lane before = l;
    const auto lerp = [s1, s2](int a, int b, int s) {
        return int(std::lround(a + double(b - a) * (s - s1) / (s2 - s1)));
    };
    // (from the level in force on the first line to that of the last)
    if (const int v1 = ymengine::seqVolAt(l, s1), v2 = ymengine::seqVolAt(l, s2); v1 != v2)
        for (int s = s1 + 1; s < s2; ++s) ymengine::seqSetVol(l, s, lerp(v1, v2, s));
    for (int k = 1; k < ymengine::kSeqCmds; ++k) {
        const SeqCmd kind = SeqCmd(k);
        if (!trackerCmdKind(kind)) continue;
        const uint16_t a = l.cmdAt(kind, s1), b = l.cmdAt(kind, s2);
        if (!a || !b) continue;
        for (int s = s1 + 1; s < s2; ++s)
            l.setCmd(s, ymengine::seqCmd(kind, lerp(ymengine::seqCmdParam(a), ymengine::seqCmdParam(b), s)));
    }
    for (TrackerRow r : {TrackerRow::Ton, TrackerRow::Oct, TrackerRow::Rtg, TrackerRow::Gat, TrackerRow::Pan}) {
        if (!trackerRowSet(l, r, s1) || !trackerRowSet(l, r, s2)) continue;
        const Row row = trackerRowModel(r);
        if (r == TrackerRow::Pan) {  // on the steps of the PAN box: pnr = v·10 + 101
            const int p1 = (l.get(row, s1) - kPanCenter) / 10, p2 = (l.get(row, s2) - kPanCenter) / 10;
            for (int s = s1 + 1; s < s2; ++s) l.set(row, s, lerp(p1, p2, s) * 10 + kPanCenter);
            continue;
        }
        if (r == TrackerRow::Oct && !drum) {  // a code, not a number: -1 is octave 0 (both ends set, so neither is the track's)
            const auto oct = [](int code) { return code == -1 ? 0 : code; };
            const int o1 = oct(l.get(row, s1)), o2 = oct(l.get(row, s2));
            for (int s = s1 + 1; s < s2; ++s) {
                const int o = lerp(o1, o2, s);
                l.set(row, s, o == 0 ? -1 : o);  // octave 0 stored as -1, not as 0 = the track's
            }
            continue;
        }
        for (int s = s1 + 1; s < s2; ++s) l.set(row, s, lerp(l.get(row, s1), l.get(row, s2), s));
    }
    return !(l == before);
}

std::string trackerCmdText(uint16_t cmd) {
    const SeqCmd k = ymengine::seqCmdKind(cmd);
    if (k == SeqCmd::None) return "...";
    char buf[8];
    std::snprintf(buf, sizeof buf, "%c%02X", ymengine::kSeqCmdLetters[u(int(k))], ymengine::seqCmdParam(cmd));
    return buf;
}

void trackerSetCmd(Lane& l, int s, int column, uint16_t cmd, SeqCmd skip) noexcept {
    if (!inLane(s) || column < 0) return;
    const std::vector<uint16_t> now = trackerCmds(l, s, skip);
    // The command shown in that column goes, unless it is of the kind written (then the new value replaces it).
    if (column < int(now.size())) l.clearCmd(ymengine::seqCmdKind(now[u(column)]), s);
    if (const SeqCmd k = ymengine::seqCmdKind(cmd); trackerCmdKind(k) && k != skip) l.setCmd(s, cmd);
}

void trackerWriteNote(LaneEditor& ed, Lane& l, int s, int row) noexcept {
    const int n = ed.length();
    if (s < 0 || s >= n) return;
    const bool drum = ed.context().drum;
    auto write = [&] {
        if (drum) l.pat[u(s)] = int16_t(std::clamp(row, 0, 7));
        else ed.writeNoteAt(s, row);
    };
    switch (trackerNoteAt(l, s, n, drum)) {
    case TrackerNote::Note: write(); return;  // new pitch, same length
    case TrackerNote::Held: {
        // The note sounding here stops before it; this one holds to where it ended.
        const int p = noteStartOf(l, s);
        const int end = p + ed.noteLenAt(p) - 1;
        ed.setNoteLen(p, s - p);
        write();
        ed.setNoteLen(s, end - s + 1);
        return;
    }
    case TrackerNote::Empty:
    case TrackerNote::Off:
        write();
        if (drum) l.tie[u(s)] = 0;  // a hit: one step
        else ed.setNoteLen(s, nextNote(l, s, n) - s);
        return;
    }
}

bool trackerWriteOff(LaneEditor& ed, Lane& l, int s) noexcept {
    const int n = ed.length();
    if (s < 0 || s >= n) return false;
    const bool drum = ed.context().drum;
    switch (trackerNoteAt(l, s, n, drum)) {
    case TrackerNote::Held: {
        const int p = noteStartOf(l, s);
        ed.setNoteLen(p, s - p);
        return true;
    }
    case TrackerNote::Note: removeNote(ed, l, s, drum); return true;
    default: return false;
    }
}

bool trackerClearNote(LaneEditor& ed, Lane& l, int s) noexcept {
    const int n = ed.length();
    if (s < 0 || s >= n) return false;
    const bool drum = ed.context().drum;
    switch (trackerNoteAt(l, s, n, drum)) {
    case TrackerNote::Note: {
        const int end = s + ed.noteLenAt(s) - 1;
        removeNote(ed, l, s, drum);
        // The note before gets its steps, as if this one had never been typed (up to where it ended: a "===" after
        // it stays).
        if (!drum && covered(l, s - 1)) holdTo(l, s, end);
        return true;
    }
    case TrackerNote::Off:
        holdTo(l, s, nextNote(l, s, n) - 1);
        return true;
    default: return false;
    }
}

void trackerInsertStep(LaneEditor& ed, Lane& l, int s) noexcept {
    const int n = ed.length();
    if (s < 0 || s >= n) return;
    // The new step continues the note sounding before it when that note went on at s.
    const TrackerNote was = trackerNoteAt(l, s, n, ed.context().drum);
    const bool hold = s > 0 && covered(l, s - 1) && (was == TrackerNote::Held || was == TrackerNote::Note);
    if (s < n - 1) {
        const BlockClip moved = ed.blockCopy(s, n - 2, std::nullopt);
        ed.blockPaste(s + 1, moved);
    }
    ed.blockClear(s, s, std::nullopt);
    if (hold && !ed.context().drum) holdTo(l, s, s);
    trackerTidyTies(l, n);
}

void trackerDeleteStep(LaneEditor& ed, Lane& l, int s) noexcept {
    const int n = ed.length();
    if (s < 0 || s >= n) return;
    if (s < n - 1) {
        const BlockClip moved = ed.blockCopy(s + 1, n - 1, std::nullopt);
        ed.blockPaste(s, moved);
    }
    ed.blockClear(n - 1, n - 1, std::nullopt);
    trackerTidyTies(l, n);
}

namespace {
// Chord voice v (2 to kPolyMax) at step s: its length (vdur 0 counts as one step), whether v is a chord voice, the
// next step after s where it starts a note (n when none before step n), its length set, and its note removed.
int voiceLen(const Lane& l, int v, int s) noexcept { return std::max(1, int(l.vdur[u(v - 2)][u(s)])); }
bool voiceIn(int v) noexcept { return v >= 2 && v <= kPolyMax; }
int nextVoice(const Lane& l, int v, int s, int n) noexcept {
    for (int k = s + 1; k < n; ++k)
        if (l.vp(v, k) >= 0) return k;
    return n;
}
void setVoiceLen(Lane& l, int v, int s, int len) noexcept {
    l.vdur[u(v - 2)][u(s)] = uint16_t(std::clamp(len, 1, kSteps));
}
void removeVoice(Lane& l, int v, int s) noexcept {
    l.vp(v, s) = -1;
    l.vo(v, s) = 0;
    l.vdur[u(v - 2)][u(s)] = 0;
}
}  // namespace

int trackerVoiceStart(const Lane& l, int v, int s) noexcept {
    if (!voiceIn(v) || !inLane(s)) return -1;
    for (int k = s; k >= 0; --k)
        if (l.vp(v, k) >= 0) return k + voiceLen(l, v, k) > s ? k : -1;
    return -1;
}

TrackerNote trackerVoiceAt(const Lane& l, int v, int s, int length) noexcept {
    if (!voiceIn(v) || !inLane(s) || s >= length) return TrackerNote::Empty;
    if (l.vp(v, s) >= 0) return TrackerNote::Note;
    if (trackerVoiceStart(l, v, s) >= 0) return TrackerNote::Held;
    if (s > 0 && trackerVoiceStart(l, v, s - 1) >= 0) return TrackerNote::Off;
    return TrackerNote::Empty;
}

void trackerWriteVoice(LaneEditor& ed, Lane& l, int s, int v, int row) noexcept {
    const int n = ed.length();
    if (!voiceIn(v) || s < 0 || s >= n) return;
    switch (trackerVoiceAt(l, v, s, n)) {
    case TrackerNote::Note: ed.writeVoiceAt(s, row, v); return;  // new pitch, same length
    case TrackerNote::Held: {
        const int p = trackerVoiceStart(l, v, s);
        const int end = p + voiceLen(l, v, p);
        setVoiceLen(l, v, p, s - p);
        ed.writeVoiceAt(s, row, v);
        setVoiceLen(l, v, s, end - s);
        return;
    }
    case TrackerNote::Empty:
    case TrackerNote::Off:
        ed.writeVoiceAt(s, row, v);
        setVoiceLen(l, v, s, ed.context().drum ? 1 : nextVoice(l, v, s, n) - s);
        return;
    }
}

bool trackerVoiceOff(LaneEditor& ed, Lane& l, int s, int v) noexcept {
    const int n = ed.length();
    switch (trackerVoiceAt(l, v, s, n)) {
    case TrackerNote::Held: {
        const int p = trackerVoiceStart(l, v, s);
        setVoiceLen(l, v, p, s - p);
        return true;
    }
    case TrackerNote::Note: removeVoice(l, v, s); return true;
    default: return false;
    }
}

bool trackerClearVoice(LaneEditor& ed, Lane& l, int s, int v) noexcept {
    const int n = ed.length();
    switch (trackerVoiceAt(l, v, s, n)) {
    case TrackerNote::Note: {
        const int end = s + voiceLen(l, v, s);
        removeVoice(l, v, s);
        // The voice note before gets its steps, up to where the one removed ended.
        if (const int p = s > 0 ? trackerVoiceStart(l, v, s - 1) : -1; p >= 0 && !ed.context().drum)
            setVoiceLen(l, v, p, end - p);
        return true;
    }
    case TrackerNote::Off: {
        const int p = trackerVoiceStart(l, v, s - 1);
        if (p >= 0) setVoiceLen(l, v, p, nextVoice(l, v, s, n) - p);
        return true;
    }
    default: return false;
    }
}

int trackerVoicesUsed(const Lane& l, int n) noexcept {
    n = std::clamp(n, 0, kSteps);
    for (int v = kPolyMax; v >= 2; --v)
        for (int s = 0; s < n; ++s)
            if (l.vp(v, s) >= 0) return v - 1;
    return 0;
}

void trackerTidyTies(Lane& l, int n) noexcept {
    n = std::clamp(n, 0, kSteps);
    // held: the step before is a note or a held step whose TIE goes on into this one.
    bool goesOn = false;
    for (int k = 0; k < n; ++k) {
        if (l.pat[u(k)] >= 0) {
            goesOn = l.tie[u(k)] != 0;
            continue;
        }
        if (l.tie[u(k)] && !goesOn) l.tie[u(k)] = 0;  // no note holds it
        goesOn = l.tie[u(k)] != 0;
    }
}

bool trackerSpread(LaneEditor& ed, Lane& l, int a, int b, bool expand) noexcept {
    const int n = ed.length();
    a = std::clamp(a, 0, n - 1);
    b = std::clamp(b, a, n - 1);
    if (b == a) return false;
    const Lane before = l;
    const BlockClip clip = ed.blockCopy(a, b, std::nullopt);
    ed.blockClear(a, b, std::nullopt);
    Lane src = clip.data;
    LaneEditor se(src, ed.context());
    for (int i = 0; i < clip.n; ++i) {
        const int d = expand ? a + 2 * i : (i % 2 ? -1 : a + i / 2);
        if (d < 0 || d > b) continue;
        ed.blockPaste(d, se.blockCopy(i, i, std::nullopt));
        for (int v = 0; v < kExtraVoices; ++v) {
            uint16_t& dur = l.vdur[u(v)][u(d)];
            if (dur > 1) dur = uint16_t(expand ? std::min(2 * int(dur), kSteps) : std::max(1, (int(dur) + 1) / 2));
        }
        // Expanding, a line that holds on keeps holding over the line opened after it.
        if (expand && d + 1 <= b && src.tie[u(i)] && i + 1 < clip.n && src.pat[u(i + 1)] < 0 && src.tie[u(i + 1)])
            l.tie[u(d + 1)] = 1;
    }
    trackerTidyTies(l, n);
    return !(l == before);
}

bool trackerHumanize(Lane& l, int a, int b, uint32_t seed) noexcept {
    a = std::clamp(a, 0, kSteps - 1);
    b = std::clamp(b, a, kSteps - 1);
    std::mt19937 rng(seed);
    bool changed = false;
    for (int s = a; s <= b; ++s) {
        if (l.pat[u(s)] < 0) continue;
        const uint32_t r = rng();
        const int v = std::clamp(ymengine::seqVol(l.vol[u(s)]) + int(r % 5) - 2, 1, 15);
        if (v != ymengine::seqVol(l.vol[u(s)])) {
            l.vol[u(s)] = uint8_t(v);
            changed = true;
        }
        const int d = int((r >> 8) % 3);
        if (d && l.cmdAt(ymengine::SeqCmd::Delay, s) == 0) {
            l.set(Row::CmdDelay, s, ymengine::seqCmd(ymengine::SeqCmd::Delay, d));
            changed = true;
        }
    }
    return changed;
}

}  // namespace stym::ymseq

// ------------------------------------------------------------------------------------------- find and replace

namespace stym::ymseq {

namespace {

// A pitch class from its name at the start of `t` (English C to B, Latin Do to Si, then # or b), and the characters
// it took; -1 when there is none.
std::pair<int, size_t> pitchClass(std::string_view t) noexcept {
    static constexpr std::array<std::pair<std::string_view, int>, 14> kNames = {
        {{"sol", 7}, {"do", 0}, {"re", 2}, {"mi", 4}, {"fa", 5}, {"la", 9}, {"si", 11},
         {"c", 0}, {"d", 2}, {"e", 4}, {"f", 5}, {"g", 7}, {"a", 9}, {"b", 11}}};
    std::string low;
    for (size_t i = 0; i < t.size() && i < 3; ++i) low += char(std::tolower(static_cast<unsigned char>(t[i])));
    for (const auto& [name, pc] : kNames)
        if (low.rfind(name, 0) == 0) {
            size_t used = name.size();
            int p = pc;
            if (used < t.size() && t[used] == '#') {
                ++p;
                ++used;
            } else if (used < t.size() && t[used] == 'b') {
                // "b" after a name is a flat only when a digit or nothing follows ("Bb3", "Eb"); "b" alone is B.
                if (used + 1 == t.size() || std::isdigit(static_cast<unsigned char>(t[used + 1]))) {
                    --p;
                    ++used;
                }
            }
            return {(p + 12) % 12, used};
        }
    return {-1, 0};
}

// Value of a string of hexadecimal digits (either case); -1 when empty or with another character.
int hexValue(std::string_view t) noexcept {
    if (t.empty()) return -1;
    int v = 0;
    for (char c : t) {
        const int d = std::isdigit(static_cast<unsigned char>(c)) ? c - '0'
                      : c >= 'a' && c <= 'f'                     ? c - 'a' + 10
                      : c >= 'A' && c <= 'F'                     ? c - 'A' + 10
                                                                 : -1;
        if (d < 0) return -1;
        v = v * 16 + d;
    }
    return v;
}

std::string_view trimmed(std::string_view t) noexcept {  // without leading and trailing spaces
    while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
    while (!t.empty() && t.back() == ' ') t.remove_suffix(1);
    return t;
}

// Absolute note abs is the note searched (its pitch class with anyOctave).
bool noteMatch(int abs, const TrackerMatch& m) noexcept {
    return abs >= 0 && (m.anyOctave ? abs % 12 == m.value : abs == m.value);
}

}  // namespace

std::optional<TrackerMatch> trackerParseMatch(TrackerFindKind kind, std::string_view text) {
    text = trimmed(text);
    TrackerMatch m;
    m.kind = kind;
    if (text.empty()) return std::nullopt;
    switch (kind) {
    case TrackerFindKind::Note: {
        const auto [pc, used] = pitchClass(text);
        if (pc < 0) return std::nullopt;
        std::string_view rest = text.substr(used);
        if (!rest.empty() && rest.front() == '-') rest.remove_prefix(1);
        if (rest.empty()) {
            m.value = pc;
            m.anyOctave = true;
            return m;
        }
        if (rest.size() != 1 || !std::isdigit(static_cast<unsigned char>(rest[0]))) return std::nullopt;
        m.value = (rest[0] - '0' + 1) * 12 + pc;
        if (m.value < kPlayLow || m.value > kMapHigh) return std::nullopt;
        return m;
    }
    case TrackerFindKind::Ins: {
        const int v = text.size() <= 3 ? hexValue(text) : -1;
        if (v < 1 || v > kInstrumentMax - 1) return std::nullopt;
        m.value = v;
        return m;
    }
    case TrackerFindKind::Vol: {
        const int v = text.size() == 1 ? hexValue(text) : -1;
        if (v < 0 || v > 15) return std::nullopt;
        m.value = v;
        return m;
    }
    case TrackerFindKind::Cmd: {
        const SeqCmd k = trackerCmdOf(char32_t(static_cast<unsigned char>(text[0])));
        if (k == SeqCmd::None) return std::nullopt;
        m.value = int(k);
        const std::string_view rest = text.substr(1);
        if (rest.empty() || rest == ".." || rest == "??") return m;
        const int v = rest.size() == 2 ? hexValue(rest) : -1;
        const auto [lo, hi] = trackerCmdRange(k);
        if (v < lo || v > hi) return std::nullopt;
        m.param = v;
        return m;
    }
    }
    return std::nullopt;
}

bool trackerMatches(const Lane& l, int s, int trackOctave, bool drum, const TrackerMatch& m) noexcept {
    if (!inLane(s)) return false;
    switch (m.kind) {
    case TrackerFindKind::Note:
        if (drum) return false;
        for (int v = 1; v <= kPolyMax; ++v)
            if (l.vp(v, s) >= 0 && noteMatch(absoluteNote(l, v, s, trackOctave), m)) return true;
        return false;
    case TrackerFindKind::Ins: return l.ins[u(s)] == m.value;
    case TrackerFindKind::Vol:
        return (l.pat[u(s)] >= 0 || l.vol[u(s)] != 15) && ymengine::seqVol(l.vol[u(s)]) == m.value;
    case TrackerFindKind::Cmd: {
        const uint16_t c = l.cmdAt(SeqCmd(m.value), s);
        return c != 0 && (m.param < 0 || ymengine::seqCmdParam(c) == m.param);
    }
    }
    return false;
}

int trackerReplace(Lane& l, EditContext ctx, int a, int b, const TrackerMatch& find,
                   const std::optional<TrackerMatch>& with) {
    if (with && with->kind != find.kind) return 0;
    a = std::clamp(a, 0, kSteps - 1);
    b = std::clamp(b, a, kSteps - 1);
    ctx.snap = false;
    int count = 0;
    for (int s = a; s <= b; ++s) {
        switch (find.kind) {
        case TrackerFindKind::Note: {
            if (ctx.drum || !with) break;
            for (int v = 1; v <= kPolyMax; ++v) {
                const int abs = l.vp(v, s) >= 0 ? absoluteNote(l, v, s, ctx.trackOctave) : -1;
                if (!noteMatch(abs, find)) continue;
                const int to = with->anyOctave ? abs / 12 * 12 + with->value : with->value;
                if (to == abs) {
                    ++count;
                    continue;
                }
                if (to < kPlayLow || to > kMapHigh) continue;
                LaneEditor ed(l, ctx);
                if (ed.transposeSel({SelKey{s, v}}, to - abs) && absoluteNote(l, v, s, ctx.trackOctave) == to) ++count;
            }
            break;
        }
        case TrackerFindKind::Ins:
            if (!trackerMatches(l, s, ctx.trackOctave, ctx.drum, find)) break;
            l.ins[u(s)] = uint16_t(with ? with->value : 0);
            ++count;
            break;
        case TrackerFindKind::Vol:
            if (!trackerMatches(l, s, ctx.trackOctave, ctx.drum, find)) break;
            if (with) ymengine::seqSetVol(l, s, with->value);
            else l.vol[u(s)] = 15;
            ++count;
            break;
        case TrackerFindKind::Cmd: {
            if (!trackerMatches(l, s, ctx.trackOctave, ctx.drum, find)) break;
            const SeqCmd from = SeqCmd(find.value);
            const int param = ymengine::seqCmdParam(l.cmdAt(from, s));
            if (!with) {
                l.clearCmd(from, s);
                ++count;
                break;
            }
            const SeqCmd to = SeqCmd(with->value);
            if (to != from && l.cmdAt(to, s)) break;  // the line holds that kind already
            const auto [lo, hi] = trackerCmdRange(to);
            const int p = with->param >= 0 ? with->param : std::clamp(param, lo, hi);
            l.clearCmd(from, s);
            l.setCmd(s, ymengine::seqCmd(to, p));
            ++count;
            break;
        }
        }
    }
    return count;
}

// ------------------------------------------------------------------------------------------- volumes

bool trackerFade(Lane& l, int a, int b, bool in, int length) noexcept {
    const int n = std::clamp(length, 1, kSteps);
    a = std::clamp(a, 0, n - 1);
    b = std::clamp(b, a, n - 1);
    if (b == a) return false;
    const Lane before = l;
    // The level that sounds at each line: that of the line where the note starts or a VOL is written last.
    int level = 15;
    for (int s = 0; s < a; ++s)
        if (l.pat[u(s)] >= 0 || l.vol[u(s)] != 15) level = ymengine::seqVol(l.vol[u(s)]);
    std::vector<int> base(u(b - a + 1), -1);
    for (int s = a; s <= b; ++s) {
        if (l.pat[u(s)] >= 0 || l.vol[u(s)] != 15) level = ymengine::seqVol(l.vol[u(s)]);
        if (l.pat[u(s)] >= 0 || covered(l, s) || l.vol[u(s)] != 15) base[u(s - a)] = level;
    }
    for (int s = a; s <= b; ++s) {
        const int v = base[u(s - a)];
        if (v < 0) continue;
        const double ramp = double(s - a) / double(b - a);
        ymengine::seqSetVol(l, s, int(std::lround(v * (in ? ramp : 1.0 - ramp))));  // (an F on a held line stays an F)
    }
    return !(l == before);
}

bool trackerScaleVol(Lane& l, int a, int b, int percent) noexcept {
    a = std::clamp(a, 0, kSteps - 1);
    b = std::clamp(b, a, kSteps - 1);
    percent = std::max(0, percent);
    bool changed = false;
    for (int s = a; s <= b; ++s) {
        if (l.pat[u(s)] < 0 && l.vol[u(s)] == 15) continue;
        const int v0 = ymengine::seqVol(l.vol[u(s)]);
        const int v = std::clamp(int(std::lround(v0 * percent / 100.0)), 0, 15);
        if (v != v0) {
            ymengine::seqSetVol(l, s, v);
            changed = true;
        }
    }
    return changed;
}

// ------------------------------------------------------------------------------------------- reverse

bool trackerReverse(LaneEditor& ed, Lane& l, int a, int b) noexcept {
    const int n = ed.length();
    a = std::clamp(a, 0, n - 1);
    b = std::clamp(b, a, n - 1);
    if (b == a) return false;
    const Lane before = l;
    const BlockClip clip = ed.blockCopy(a, b, std::nullopt);
    Lane src = clip.data;
    // The line before a no longer holds a note into the block: its ties there go.
    for (int i = 0; i < clip.n && src.pat[u(i)] < 0 && src.tie[u(i)]; ++i) src.tie[u(i)] = 0;
    LaneEditor se(src, ed.context());
    // The events: a note and its held lines, or a line alone.
    std::vector<std::pair<int, int>> events;  // first line, lines
    for (int i = 0; i < clip.n;) {
        int len = 1;
        if (src.pat[u(i)] >= 0)
            while (i + len < clip.n && src.pat[u(i + len)] < 0 && src.tie[u(i + len)]) ++len;
        events.emplace_back(i, len);
        i += len;
    }
    ed.blockClear(a, b, std::nullopt);
    for (const auto& [i, len] : events) {
        ed.blockPaste(a + (clip.n - i - len), se.blockCopy(i, i + len - 1, std::nullopt));
    }
    trackerTidyTies(l, n);
    return !(l == before);
}

}  // namespace stym::ymseq
