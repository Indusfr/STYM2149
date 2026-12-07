// STYM2149 — ymseq: Euclidean generator
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymseq/Euclid.h"

#include <algorithm>

namespace stym::ymseq {

// Bjorklund's algorithm (E. Bjorklund, SNS timing, 2003; Toussaint's "Euclidean rhythms"), in the grouping form of
// the prototype so that the rotation of the figure matches it cell for cell.
std::vector<int> bjorklund(int K, int N) {
    if (K <= 0 || N <= 0) return std::vector<int>(size_t(std::max(0, N)), 0);
    if (K >= N) return std::vector<int>(size_t(N), 1);
    // Bjorklund's grouping, as the prototype writes it: a starts as K groups [1], b (the remainder) as N - K groups
    // [0]. Each pass appends b[i] to a[i] for the first min(|a|, |b|) groups; the groups left over on either side
    // become the new remainder. It stops when at most one remainder group is left; a then b, concatenated, give the
    // figure.
    std::vector<std::vector<int>> a, b;
    for (int i = 0; i < K; ++i) a.push_back({1});
    for (int i = 0; i < N - K; ++i) b.push_back({0});
    while (b.size() > 1) {
        const size_t n = std::min(a.size(), b.size());
        std::vector<std::vector<int>> na, nb;
        for (size_t i = 0; i < n; ++i) {
            std::vector<int> x = a[i];
            x.insert(x.end(), b[i].begin(), b[i].end());
            na.push_back(std::move(x));
        }
        if (a.size() > n)
            for (size_t i = n; i < a.size(); ++i) nb.push_back(a[i]);
        else
            for (size_t i = n; i < b.size(); ++i) nb.push_back(b[i]);
        a = std::move(na);
        b = std::move(nb);
    }
    std::vector<int> out;
    for (const auto& x : a) out.insert(out.end(), x.begin(), x.end());
    for (const auto& x : b) out.insert(out.end(), x.begin(), x.end());
    return out;
}

EuclidFigure euclidFigure(int steps, int pulses, int rotate, int accents, bool invert, bool mirror) {
    EuclidFigure f;
    const int S = std::clamp(steps, kEuclidMinSteps, kEuclidMaxSteps);
    const int K = std::clamp(pulses, 0, S), R = ((rotate % S) + S) % S;
    f.steps = S;
    f.pulses = K;
    f.rotate = R;
    std::vector<int> base = bjorklund(K, S);
    if (invert)
        for (int& c : base) c = c ? 0 : 1;
    // Rotation: cell i shows cell i - R of the base figure (modulo S), so the hits move R steps later.
    f.hits.resize(size_t(S));
    for (int i = 0; i < S; ++i) f.hits[size_t(i)] = base[size_t((((i - R) % S) + S) % S)];
    if (mirror) std::reverse(f.hits.begin(), f.hits.end());
    const int count = int(std::count(f.hits.begin(), f.hits.end(), 1));
    const int A = std::min(accents, count);
    if (A > 0) {  // accents spread over the hits
        // E(A, hits) over the hits in their order: the j-th hit (after rotation) takes cell j of that figure.
        const std::vector<int> am = bjorklund(A, count);
        f.accents.assign(size_t(S), 0);
        size_t j = 0;
        for (int i = 0; i < S; ++i)
            if (f.hits[size_t(i)]) {
                f.accents[size_t(i)] = j < am.size() ? am[j] : 0;
                ++j;
            }
    }
    return f;
}

int euclidVolume(EuclidAccent curve, bool accent) noexcept {
    if (accent) return 15;
    return curve == EuclidAccent::Strong ? 7 : curve == EuclidAccent::Soft ? 12 : 10;
}

int euclidCondition(int probability) noexcept {
    return probability >= 100 ? 0 : probability >= 75 ? 7 : probability >= 50 ? 6 : 5;
}

std::vector<int> euclidHits(const std::vector<EuclidLayer>& layers, int n, int shift) {
    std::vector<int> out(size_t(std::max(0, n)), 0);
    for (size_t li = 0; li < layers.size() && li < size_t(kEuclidLayers); ++li) {
        const EuclidFigure f = layers[li].figure(shift);
        for (int s = 0; s < n; ++s) {
            const size_t i = size_t(s % f.steps);
            if (!f.hits[i]) continue;
            out[size_t(s)] |= 1 << li;
            if (!f.accents.empty() && f.accents[i]) out[size_t(s)] |= 1 << (8 + li);
        }
    }
    return out;
}

namespace {

uint32_t mix32(uint32_t x) noexcept {  // a small hash: the random velocity of a step, the same for the same seed
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

// Writes `value` as the root of step s for the target (see EuclidTarget).
void writeRoot(LaneEditor& e, Lane& l, int s, EuclidTarget target, int value) {
    if (target == EuclidTarget::Melodic)
        e.writeNoteAt(s, value);
    else if (target == EuclidTarget::Digidrum) {  // the row played is the slot (Chan: the track's own)
        l.pat[size_t(s)] = int16_t(std::clamp(value > 0 ? value - 1 : e.context().digidrumSlot, 0, 7));
        l.slt[size_t(s)] = uint8_t(value);
    } else {
        l.pat[size_t(s)] = int16_t(value);
    }
}

// The common Apply: (1) without Merge, the track emptied of notes and of what an earlier Apply wrote; (2) the mask of
// the steps each layer hits, repeated over the track; (3) per hit step, the root from the first layer that hits (the
// notes sequence or chord for the first layer), chord voices from the later ones, VOL, CND and the swing's Dxx;
// (4) the lengths of the notes; (5) the rests filled.
void applyLayers(LaneEditor& e, Lane& l, const std::vector<EuclidFigure>& figs, const std::vector<int>& values,
                 EuclidTarget target, const EuclidOptions& o, bool merge) {
    const int N0 = e.length();
    const bool digid = target == EuclidTarget::Digidrum, mel = target == EuclidTarget::Melodic;
    if (!merge)
        for (int s = 0; s < N0; ++s) {
            l.pat[size_t(s)] = -1;
            l.tie[size_t(s)] = 0;
            l.oct[size_t(s)] = 0;
            if (digid) l.slt[size_t(s)] = 0;
            for (int v = 2; v <= kPolyMax; ++v) e.delVoiceAt(s, v);
            // What an earlier Apply wrote with its notes: their volume, condition and swing.
            l.vol[size_t(s)] = 15;
            l.cnd[size_t(s)] = 0;
            l.clearCmd(ymengine::SeqCmd::Delay, s);
        }
    if (figs.empty()) return;
    bool anyAccent = false;
    for (const EuclidFigure& f : figs) anyAccent = anyAccent || !f.accents.empty();
    // The steps where a layer hits.
    std::vector<int> mask(size_t(N0), 0), accent(size_t(N0), 0);
    for (size_t li = 0; li < figs.size(); ++li) {
        const EuclidFigure& f = figs[li];
        if (f.steps <= 0 || f.hits.empty()) continue;
        for (int s = 0; s < N0; ++s) {  // the pattern repeats over the track
            const size_t i = size_t(s % f.steps);
            if (!f.hits[i]) continue;
            mask[size_t(s)] |= 1 << li;
            if (!f.accents.empty() && f.accents[i]) accent[size_t(s)] = 1;
        }
    }
    const int cnd = euclidCondition(o.probability);
    const int vr = std::clamp(o.velRandom, 0, 15);
    const bool writeVol = anyAccent || vr > 0;
    auto volAt = [&](int s, bool acc) {
        const int base = anyAccent ? euclidVolume(o.accent, acc) : 15;
        const int down = vr > 0 ? int(mix32(o.seed * 0x9E3779B9u + uint32_t(s) * 0x85EBCA6Bu) % uint32_t(vr + 1)) : 0;
        return std::clamp(base - down, 0, 15);
    };
    int k = 0;  // hits of the first layer so far: the note of the sequence, the inversion of the chord
    for (int s = 0; s < N0; ++s) {
        const int m = mask[size_t(s)];
        if (!m) continue;
        const size_t u = size_t(s);
        bool rootDone = false;
        for (size_t li = 0; li < figs.size(); ++li) {
            if (!(m & (1 << li))) continue;
            if (!rootDone) {
                if (mel && li == 0 && !o.notes.empty()) {
                    const int n = int(o.notes.size());
                    if (o.chord) {  // all the notes, turned by one inversion per hit
                        const int j = k % n;
                        for (int i = 0; i < n; ++i) {
                            const int row = o.notes[size_t((i + j) % n)] + (i + j >= n ? 12 : 0);
                            if (i == 0)
                                e.writeNoteAt(s, row);
                            else if (e.freeVoice(s))
                                e.addVoiceAt(s, row);
                        }
                    } else {
                        e.writeNoteAt(s, o.notes[size_t(k % n)]);
                    }
                } else {
                    writeRoot(e, l, s, target, values[li]);
                }
                if (li == 0) ++k;
                rootDone = true;
            } else if (mel && e.freeVoice(s) && e.voiceAt(s, e.snapRow(values[li])) == 0 &&
                       e.relNote(s) != e.snapRow(values[li])) {
                e.addVoiceAt(s, values[li]);  // a later layer on the same step: a chord voice
            }
        }
        if (writeVol) l.vol[u] = uint8_t(volAt(s, accent[u] != 0));
        l.cnd[u] = uint8_t(cnd);  // the hit's own condition and timing, those of a note it replaces gone
        if (o.swing > 0 && (s % 2) == 1)
            l.setCmd(s, ymengine::seqCmd(ymengine::SeqCmd::Delay, std::clamp(o.swing, 1, 255)));
        else
            l.clearCmd(ymengine::SeqCmd::Delay, s);
    }
    // Length of the notes (melodic): up to the next hit, or a number of steps that does not reach it.
    if (mel && o.length != EuclidLength::Step)
        for (int s = 0; s < N0; ++s) {
            if (!mask[size_t(s)]) continue;
            int next = s + 1;
            while (next < N0 && !mask[size_t(next)]) ++next;
            int len = next - s;
            if (o.length == EuclidLength::Steps) len = std::min(len, std::max(1, o.lengthSteps));
            if (len > 1) e.setNoteLen(s, len);
        }
    // Rests filled with a second note, at the volume of an unaccented hit.
    if (o.fill)
        for (int s = 0; s < N0; ++s) {
            if (mask[size_t(s)] || e.stepBusy(s)) continue;
            writeRoot(e, l, s, target, o.fillValue);
            if (writeVol) l.vol[size_t(s)] = uint8_t(volAt(s, false));
        }
}

}  // namespace

void euclidApply(LaneEditor& e, Lane& l, const std::vector<EuclidLayer>& layers, EuclidTarget target,
                 const EuclidOptions& o, bool merge) {
    std::vector<EuclidFigure> figs;
    std::vector<int> values;
    for (size_t i = 0; i < layers.size() && i < size_t(kEuclidLayers); ++i) {
        figs.push_back(layers[i].figure(o.shift));
        values.push_back(layers[i].value);
    }
    applyLayers(e, l, figs, values, target, o, merge);
}

void euclidApply(LaneEditor& e, Lane& l, const EuclidFigure& f, EuclidTarget target, int value, bool merge) {
    applyLayers(e, l, {f}, {value}, target, EuclidOptions{}, merge);
}

namespace {
// A step of the first n that held a note (root, tie or chord voice) in `lane` differs in `after`: its pitch,
// octave, tie or a chord voice changed.
bool replaces(const Lane& lane, const Lane& after, int n) {
    for (int s = 0; s < n; ++s) {
        const size_t u = size_t(s);
        bool voices = false, changed = false;
        for (int v = 0; v < kExtraVoices; ++v) {
            voices = voices || lane.vpat[size_t(v)][u] >= 0;
            changed = changed || lane.vpat[size_t(v)][u] != after.vpat[size_t(v)][u] ||
                      lane.voct[size_t(v)][u] != after.voct[size_t(v)][u] ||
                      lane.vdur[size_t(v)][u] != after.vdur[size_t(v)][u];
        }
        if (!(lane.pat[u] >= 0 || lane.tie[u] || voices)) continue;  // nothing written at this step
        changed = changed || lane.pat[u] != after.pat[u] || lane.oct[u] != after.oct[u] || lane.tie[u] != after.tie[u];
        if (changed) return true;
    }
    return false;
}
}  // namespace

bool euclidReplacesNotes(const Lane& lane, const EditContext& ctx, const EuclidFigure& f, EuclidTarget target,
                         int value, bool merge) {
    Lane after = lane;
    LaneEditor ed(after, ctx);
    euclidApply(ed, after, f, target, value, merge);
    return replaces(lane, after, ed.length());
}

bool euclidReplacesNotes(const Lane& lane, const EditContext& ctx, const std::vector<EuclidLayer>& layers,
                         EuclidTarget target, const EuclidOptions& options, bool merge) {
    Lane after = lane;
    LaneEditor ed(after, ctx);
    euclidApply(ed, after, layers, target, options, merge);
    return replaces(lane, after, ed.length());
}

}  // namespace stym::ymseq
