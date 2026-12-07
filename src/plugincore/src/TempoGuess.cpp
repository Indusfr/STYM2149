// STYM2149 — plugincore: tempo, resolution and time signature of an imported tune
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of TempoGuess.h: the five tempo estimators, the vote that combines them, and the audio render they
// listen to.
#include "plugincore/TempoGuess.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>

#include "MiniBpm.h"
#include "dsp/onsets/DetectionFunction.h"
#include "dsp/tempotracking/DownBeat.h"
#include "dsp/tempotracking/TempoTrackV2.h"
#include "plugincore/YmTune.h"
#include "ymseq/Pattern.h"
#include "ymcore/ChipRenderer.h"

namespace stym::plugin {

std::string_view tempoEstimatorName(TempoEstimator e) noexcept {
    switch (e) {
    case TempoEstimator::Grid: return "grid";
    case TempoEstimator::Accents: return "accents";
    case TempoEstimator::Repeats: return "repeats";
    case TempoEstimator::QmDsp: return "qm-dsp";
    case TempoEstimator::MiniBpm: return "minibpm";
    }
    return "?";
}

TempoAudio renderTempoAudio(const std::shared_ptr<const YmTune>& tune, int subsong, double seconds) {
    TempoAudio out;
    if (!tune) return out;
    ymcore::RenderConfig rc;
    rc.hostRate = uint32_t(out.rate);
    rc.mode = ymcore::OutputMode::RawBox;
    YmPlayback p(tune, subsong, rc);
    const size_t n = size_t(std::max(0.0, seconds) * out.rate);
    out.samples.resize(n);
    for (size_t done = 0; done < n;) {
        const uint32_t k = uint32_t(std::min<size_t>(1024, n - done));
        p.render(out.samples.data() + done, k, true);
        done += k;
    }
    return out;
}

namespace {

// Weights of the estimators (before the bench sets them).
constexpr double kWeightGrid = 0.5, kWeightAccents = 1.0, kWeightQm = 1.0, kWeightMini = 0.8;
constexpr double kBpmMin = 50, kBpmMax = 220;  // beats looked for
constexpr double kPriorBpm = 120, kPriorOctaves = 0.6;
constexpr double kSame = 0.04;                  // two lengths within 4 % are the same
constexpr double kAccentSeconds = 240, kRepeatSeconds = 120, kRepeatLagSeconds = 24;

// Linear interpolation of a series at a fractional index (0 beyond its ends).
double at(const std::vector<double>& v, double x) noexcept {
    if (x < 0) return 0;
    const size_t i = size_t(x);
    if (i + 1 >= v.size()) return i < v.size() ? v[i] : 0;
    const double f = x - double(i);
    return v[i] * (1 - f) + v[i + 1] * f;
}

// How much a vote for a beat of `v` frames supports a beat of `h`: 1 the same, less for the simple ratios.
double related(double v, double h) noexcept {
    if (v <= 0 || h <= 0) return 0;
    struct Ratio {
        double r, w;
    };
    static constexpr Ratio kRatios[] = {{1, 1},      {2, 0.5},   {0.5, 0.5},  {3, 0.3},   {1.0 / 3, 0.3},
                                        {1.5, 0.3},  {2.0 / 3, 0.3}, {4, 0.25}, {0.25, 0.25}};
    const double q = v / h;
    double best = 0;
    for (const Ratio& r : kRatios)
        if (std::abs(q / r.r - 1) < kSame) best = std::max(best, r.w);
    return best;
}

// Peaks of a curve sampled at x0 + i dx: the highest local maxima, at least `apart` (relative) from each other.
std::vector<std::pair<double, double>> peaks(const std::vector<double>& c, double x0, double dx, int most) {
    std::vector<std::pair<double, double>> all;  // value, x
    for (size_t i = 1; i + 1 < c.size(); ++i)
        if (c[i] > 0 && c[i] >= c[i - 1] && c[i] > c[i + 1]) all.push_back({c[i], x0 + double(i) * dx});
    std::sort(all.begin(), all.end(), [](auto a, auto b) { return a.first > b.first; });
    std::vector<std::pair<double, double>> out;
    for (const auto& p : all) {
        bool near = false;
        for (const auto& q : out) near = near || std::abs(p.second / q.second - 1) < 0.05;
        if (!near) out.push_back(p);
        if (int(out.size()) == most) break;
    }
    return out;
}

// Autocorrelation of the accents for lags 0 to `lags` - 1, per frame of overlap, the mean taken out, 1 at lag 0.
std::vector<double> autocorrelation(const std::vector<float>& o, size_t n, size_t lags) {
    std::vector<double> r(lags, 0);
    if (n < 2) return r;
    std::vector<size_t> on;
    double mean = 0;
    for (size_t i = 0; i < n; ++i)
        if (o[i] != 0) {
            on.push_back(i);
            mean += o[i];
        }
    mean /= double(n);
    for (size_t a = 0; a < on.size(); ++a)
        for (size_t b = a; b < on.size() && on[b] - on[a] < lags; ++b) r[on[b] - on[a]] += double(o[on[a]]) * o[on[b]];
    for (size_t l = 0; l < lags && l < n; ++l) r[l] = r[l] / double(n - l) - mean * mean;
    const double r0 = r[0];
    if (r0 <= 0) return std::vector<double>(lags, 0);
    for (double& x : r) x /= r0;
    return r;
}

// Share of the frames that play the same as `l` frames later, for lags 0 to `lags` - 1.
std::vector<double> repeats(const std::vector<uint32_t>& s, size_t n, size_t lags) {
    std::vector<double> m(lags, 0);
    for (size_t l = 1; l < lags && l < n; ++l) {
        size_t same = 0;
        for (size_t i = 0; i + l < n; ++i) same += s[i] == s[i + l];
        m[l] = double(same) / double(n - l);
    }
    return m;
}

// Beats in a bar that a curve of lags (autocorrelation or repeats) suggests for a beat of b frames: 3 where it is
// higher at 3, 6 and 9 beats than at 4, 8 and 16 by 20 %, otherwise 4; and that ratio.
std::pair<int, double> barFrom(const std::vector<double>& c, double b) {
    auto mean3 = [&](double x, double y, double z) { return (at(c, x * b) + at(c, y * b) + at(c, z * b)) / 3; };
    const double s3 = mean3(3, 6, 9), s4 = mean3(4, 8, 16);
    const double ratio = s4 > 1e-9 ? s3 / s4 : s3 > 1e-9 ? 2 : 1;
    return {ratio > 1.2 ? 3 : 4, ratio};
}

// The reading of a beat of `b` frames on steps of `step` frames at `rate` frames per second, `beats` to the bar;
// stepsPerBeat 0 where the beat is not a whole number of steps that a resolution writes.
TempoReading reading(double b, double step, double rate, int beats) {
    TempoReading x;
    x.framesPerBeat = b;
    const int k = int(std::lround(b / step));
    if (k < 1 || std::abs(b / step / k - 1) > kSame) {
        x.stepsPerBeat = 0;
        x.bpm = 60 * rate / b;
        return x;
    }
    x.stepsPerBeat = k;
    // A beat of 3, 6 or 12 steps: a dotted quarter, in 6/8, 9/8 or 12/8; otherwise a quarter, in 3/4 or 4/4.
    const bool compound = k % 3 == 0;
    const int perQuarter = compound ? 2 * k / 3 : k;
    static constexpr std::pair<int, int> kResos[] = {{1, 0}, {2, 1}, {4, 2}, {8, 3}, {16, 7}};
    x.resolution = -1;
    for (const auto& [steps, index] : kResos)
        if (steps == perQuarter) x.resolution = index;
    if (x.resolution < 0) x.stepsPerBeat = 0;
    x.bpm = 60 * rate / (compound ? b * 2 / 3 : b);
    x.sigNum = compound ? 3 * beats : beats;
    x.sigDen = compound ? 8 : 4;
    x.barSteps = k * beats;
    return x;
}

}  // namespace

TempoGuess guessTempo(const RegisterTune& t, const RegisterGrid& grid, const TempoAudio* audio) {
    TempoGuess g;
    const double rate = t.tickHz();  // (the frames of a tune read as ticks: those its routine plays)
    const double step = grid.fractional() ? double(grid.grooveFrames) / grid.grooveSteps
                                          : double(std::max(1, grid.framesPerStep));
    const double bMin = 60 * rate / kBpmMax, bMax = 60 * rate / kBpmMin;
    auto vote = [&](TempoEstimator e, double b, double w) {
        if (!(b > 0) || !(w > 0) || !std::isfinite(b) || !std::isfinite(w)) return;  // (never an endless loop below)
        // Brought into the range by octaves (a reading at 30 BPM is one at 60).
        while (b > bMax) b /= 2;
        while (b < bMin) b *= 2;
        g.votes.push_back({e, b, w});
        if (g.beatOf[size_t(e)] == 0) g.beatOf[size_t(e)] = b;
    };

    // Grid: four steps to the beat, as the import assumed; a quarter of its weight where that is no beat at all (a
    // replay faster than its rows: steps of a tick or two).
    const bool plausible = 4 * step >= bMin && 4 * step <= bMax;
    vote(TempoEstimator::Grid, 4 * step, kWeightGrid * grid.aligned / 100.0 * (plausible ? 1 : 0.25));

    // Accents: a comb over the autocorrelation of the weighted attacks, the beat at 1 to 4 times its length.
    const RegisterAccents acc = registerAccents(t);
    const size_t nAcc = std::min(acc.all.size(), size_t(kAccentSeconds * rate));
    const size_t lags = std::min(nAcc / 2 + 1, size_t(std::ceil(16 * bMax)) + 2);
    const std::vector<double> ac = autocorrelation(acc.all, nAcc, std::max<size_t>(lags, 2));
    {
        const double dx = 0.25;
        std::vector<double> comb;
        for (double b = bMin; b <= bMax; b += dx) {
            // The beat and its multiples, each weighted by 1 / k: an even comb prefers half time (every other beat
            // is a beat too).
            double c = 0;
            for (int k = 1; k <= 4; ++k) c += at(ac, k * b) / k;
            // The tempo prior too, as qm-dsp weights its own comb: the bars repeat more than the beats in most
            // tunes, and the comb alone would find half time.
            const double octaves = std::log2(60 * rate / b / kPriorBpm) / kPriorOctaves;
            comb.push_back(c / (1 + 1 / 2.0 + 1 / 3.0 + 1 / 4.0) * std::exp(-0.5 * octaves * octaves));
        }
        const auto top = peaks(comb, bMin, dx, 3);
        if (!top.empty() && top[0].first > 0.02) {
            const double share[] = {1, 0.5, 0.33};
            for (size_t i = 0; i < top.size(); ++i)
                vote(TempoEstimator::Accents, top[i].second, kWeightAccents * share[i] * top[i].first / top[0].first);
        }
    }

    // Repeats: what the frames play again, for the bar.
    const size_t nRep = std::min(acc.state.size(), size_t(kRepeatSeconds * rate));
    const std::vector<double> rep =
        repeats(acc.state, nRep, std::min(nRep / 2 + 1, size_t(kRepeatLagSeconds * rate)));

    // QmDsp and MiniBpm, on the audio.
    double qmFirstBeat = -1;           // frame of qm-dsp's first downbeat (4 beats to the bar), -1: none
    std::vector<double> qmBeats;       // its beats, in frames
    if (audio && audio->samples.size() > size_t(10 * audio->rate)) {
        const double sr = audio->rate;
        constexpr int kHop = 512, kFrame = 1024;
        DFConfig dc{};
        dc.stepSize = kHop;
        dc.frameLength = kFrame;
        dc.DFType = DF_COMPLEXSD;
        dc.dbRise = 3;
        dc.adaptiveWhitening = false;
        dc.whiteningRelaxCoeff = -1;
        dc.whiteningFloor = -1;
        DetectionFunction df(dc);
        std::vector<double> d, buf(static_cast<size_t>(kFrame));
        const std::vector<float>& s = audio->samples;
        for (size_t i = 0; i + kFrame <= s.size(); i += kHop) {
            for (size_t j = 0; j < size_t(kFrame); ++j) buf[j] = s[i + j];
            d.push_back(df.processTimeDomain(buf.data()));
        }
        if (d.size() > 8) {
            // As qm-vamp-plugins' BeatTrack calls it: the first two values left out, the periods sized as the
            // function.
            d.erase(d.begin(), d.begin() + 2);
            std::vector<double> bp(d.size(), 0.0), tempi, beats;
            TempoTrackV2 tt(float(sr), kHop);
            tt.calculateBeatPeriod(d, bp, tempi);
            tt.calculateBeats(d, bp, beats);
            const double toFrames = kHop / sr * rate;  // (the two values left out: 2 hops later)
            for (const double b : beats) qmBeats.push_back((b + 2) * toFrames);
            if (qmBeats.size() >= 8) {
                std::vector<double> gaps;
                for (size_t i = 1; i < qmBeats.size(); ++i) gaps.push_back(qmBeats[i] - qmBeats[i - 1]);
                std::vector<double> sorted = gaps;
                std::nth_element(sorted.begin(), sorted.begin() + std::ptrdiff_t(sorted.size() / 2), sorted.end());
                const double med = sorted[sorted.size() / 2];
                size_t steady = 0;
                for (const double x : gaps) steady += std::abs(x / med - 1) < 0.05;
                vote(TempoEstimator::QmDsp, med, kWeightQm * double(steady) / double(gaps.size()));
            }
            // The first beat of its bars, 4 beats to the bar, on the beats it found.
            if (beats.size() >= 8) {
                constexpr size_t kDecimation = 16;
                DownBeat db(float(sr), kDecimation, kHop);
                db.setBeatsPerBar(4);
                std::vector<float> block(static_cast<size_t>(kHop));
                for (size_t i = 0; i + kHop <= s.size(); i += kHop) {
                    std::copy(s.begin() + std::ptrdiff_t(i), s.begin() + std::ptrdiff_t(i + kHop), block.begin());
                    db.pushAudioBlock(block.data());
                }
                size_t len = 0;
                const float* down = db.getBufferedAudio(len);
                std::vector<int> downbeats;
                db.findDownBeats(down, len, beats, downbeats);
                if (!downbeats.empty() && size_t(downbeats[0]) < beats.size())
                    qmFirstBeat = (beats[size_t(downbeats[0])] + 2) * toFrames;
            }
        }
        breakfastquay::MiniBPM mb(static_cast<float>(sr));
        mb.setBPMRange(kBpmMin, kBpmMax);
        const double bpm = mb.estimateTempoOfSamples(s.data(), int(s.size()));
        if (bpm > 0) {
            vote(TempoEstimator::MiniBpm, 60 * rate / bpm, kWeightMini);
            const std::vector<double> more = mb.getTempoCandidates();
            const double share[] = {0.4, 0.25};
            for (size_t i = 1; i < more.size() && i <= 2; ++i)
                if (more[i] > 0) vote(TempoEstimator::MiniBpm, 60 * rate / more[i], kWeightMini * share[i - 1]);
        }
    }

    // The hypotheses: each vote, its simple ratios, and the beats of 1 to 16 steps, put on the grid where they fall
    // within kSame of it.
    std::vector<double> hyp;
    static constexpr double kMul[] = {1, 2, 0.5, 1.5, 2.0 / 3, 3, 1.0 / 3, 4, 0.25};
    for (const TempoVote& v : g.votes)
        for (const double m : kMul) hyp.push_back(v.framesPerBeat * m);
    for (const int k : {1, 2, 3, 4, 6, 8, 12, 16}) hyp.push_back(k * step);
    for (double& h : hyp) {
        const double k = std::round(h / step);
        if (k >= 1 && std::abs(h / step / k - 1) < kSame) h = k * step;
        else if (std::abs(h - std::round(h)) < 0.01 * h) h = std::round(h);  // a whole number of frames
    }
    std::sort(hyp.begin(), hyp.end());
    std::vector<double> uniq;
    for (const double h : hyp)
        if (h >= bMin * (1 - kSame) && h <= bMax * (1 + kSame) && (uniq.empty() || h / uniq.back() - 1 > 0.01))
            uniq.push_back(h);
    double totalWeight = 0;
    for (const TempoVote& v : g.votes) totalWeight += v.weight;
    struct Scored {
        double b, total, support;
    };
    std::vector<Scored> scored;
    for (const double h : uniq) {
        double support = 0;
        for (const TempoVote& v : g.votes) support += v.weight * related(v.framesPerBeat, h);
        const double octaves = std::log2(60 * rate / h / kPriorBpm) / kPriorOctaves;
        double total = support * std::exp(-0.5 * octaves * octaves);
        // A beat that the grid of the notes cuts into a resolution's steps, rather than one that needs other steps.
        const TempoReading x = reading(h, step, rate, 4);
        if (x.stepsPerBeat == 0) total *= 0.7;
        // A beat of three steps (6/8, 12/8) only where the votes say so clearly: most tunes are in 4/4 (Indus,
        // 13/11/2026 22:48).
        if (x.sigDen == 8) total *= 0.6;
        scored.push_back({h, total, support});
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) { return a.total > b.total; });
    g.grid = grid;
    if (scored.empty() || totalWeight <= 0) {
        g.best = reading(4 * step, step, rate, 4);
        return g;
    }

    // The steps of the beat kept: 4 (sixteenth notes, the trackers' way; Indus, 13/11/2026: the grid on the drums and
    // the 4/4), otherwise 8 or 2 (or 3, 6, 12 for a beat of three), the first whose grid puts about as many note
    // starts on a step as the finest of them less 10 %, at least 60 %; the notes off the steps (ornaments, echoes)
    // then start late (Dxx), as the grid follows the beat (Indus, 13/11/2026). A beat of a fractional number of frames: a groove over 1 to 4 beats.
    const double beatKept = scored[0].b;
    struct Cut {
        int k;
        RegisterGrid grid;
    };
    std::vector<Cut> cuts;
    const bool three = [&] {
        const int k = int(std::lround(beatKept / step));
        return k >= 3 && k % 3 == 0 && std::abs(beatKept / step / k - 1) < kSame && k % 4 != 0;
    }();
    // (two arrays of their own: an initializer_list picked by ?: would die before the loop reads it)
    static constexpr int kThree[] = {3, 6, 12}, kFour[] = {4, 8, 2, 16};
    for (const int k : three ? std::span<const int>(kThree) : std::span<const int>(kFour)) {
        for (int m = 1; m <= 4; ++m) {
            const double f = beatKept * m;
            if (std::abs(f - std::round(f)) > 0.05 || k * m > ymengine::kGrooveSteps * 4) continue;
            RegisterGrid c = registerGridOf(t, int(std::lround(f)), k * m);
            if (c.framesPerStep > 0) cuts.push_back({k, c});
            break;
        }
    }
    // The notes' own grid, where it cuts the beat into one of those numbers of steps.
    {
        const TempoReading own = reading(beatKept, step, rate, 4);
        const std::vector<int> ks = three ? std::vector<int>{3, 6, 12} : std::vector<int>{4, 8, 2, 16};
        if (own.stepsPerBeat > 0 && std::find(ks.begin(), ks.end(), own.stepsPerBeat) != ks.end()) {
            bool known = false;
            for (const Cut& c : cuts) known = known || c.k == own.stepsPerBeat;
            if (!known) cuts.push_back({own.stepsPerBeat, grid});
            std::stable_sort(cuts.begin(), cuts.end(), [&](const Cut& a, const Cut& b) {
                return std::find(ks.begin(), ks.end(), a.k) < std::find(ks.begin(), ks.end(), b.k);
            });
        }
    }
    int finest = 0;
    for (const Cut& c : cuts) finest = std::max(finest, c.grid.aligned);
    const Cut* pick = nullptr;
    for (const Cut& c : cuts)
        if (!pick && c.grid.aligned >= 60 && c.grid.aligned >= finest - 10)
            pick = &c;
    double stepKept = step;
    if (pick) {
        g.grid = pick->grid;
        stepKept = beatKept / pick->k;
    }

    // The bar of a beat: Accents and Repeats, each its own ratio of 3 beats against 4.
    auto barOf = [&](double b) {
        const auto [a, ra] = barFrom(ac, b);
        const auto [r, rr] = barFrom(rep, b);
        return std::sqrt(ra * rr) > 1.15 ? 3 : 4;
    };
    for (size_t i = 0; i < scored.size() && i < 4; ++i) {
        TempoReading x = reading(scored[i].b, i == 0 ? stepKept : scored[i].b / 4, rate, barOf(scored[i].b));
        x.score = scored[i].total / std::max(1e-12, scored[0].total + (scored.size() > 1 ? scored[1].total : 0));
        if (i == 0) g.best = x;
        else g.alternatives.push_back(x);
    }
    g.barOf[size_t(TempoEstimator::Accents)] = barFrom(ac, g.best.framesPerBeat).first;
    g.barOf[size_t(TempoEstimator::Repeats)] = barFrom(rep, g.best.framesPerBeat).first;
    g.beatOf[size_t(TempoEstimator::Repeats)] = 0;  // it votes on the bar only

    // Confidence: how much of the votes support the beat kept, and how far ahead of the next it is; below the
    // threshold where no grid cuts the beat into steps.
    // (each estimator counted once, by its vote that supports the beat most: its second peaks are not doubts)
    double agreeing = 0, voting = 0;
    for (int e = 0; e < kTempoEstimators; ++e) {
        double best = 0, top = 0;
        for (const TempoVote& v : g.votes)
            if (int(v.from) == e) {
                best = std::max(best, v.weight * related(v.framesPerBeat, scored[0].b));
                top = std::max(top, v.weight);
            }
        agreeing += best;
        voting += top;
    }
    const double agreement = voting > 0 ? agreeing / voting : 0;
    const double margin = scored.size() > 1 ? (scored[0].total - scored[1].total) / scored[0].total : 1;
    g.confidence = int(std::lround(100 * std::clamp(0.6 * agreement + 0.4 * margin, 0.0, 1.0)));
    if (!pick || g.best.stepsPerBeat == 0) {
        g.confidence = std::min(g.confidence, kTempoConfidenceMin - 1);
        g.grid = grid;
    }

    // What the import takes from the guess, when it is sure enough: the resolution and signature, and patterns of
    // four bars (64 steps of 1/16 in 4/4, as trackers write them; fewer bars beyond 256 steps), of whole groove
    // cycles too.
    g.grid.tempoConfidence = g.confidence;
    g.grid.tempoBpm = g.best.bpm;
    if (g.use()) {
        g.grid.resolution = g.best.resolution;
        g.grid.sigNum = g.best.sigNum;
        g.grid.sigDen = g.best.sigDen;
        int unit = std::max(1, g.best.barSteps);
        if (g.grid.fractional() && std::lcm(unit, g.grid.grooveSteps) <= 128) unit = std::lcm(unit, g.grid.grooveSteps);
        int bars = 4 * std::max(1, g.best.barSteps) / unit;
        while (bars > 1 && bars * unit > ymseq::kSteps) --bars;
        g.grid.stepsPerPattern = std::max(1, bars) * unit;
    }

    // The first step of the bars: where the bass and the attacks fall the most, every bar, and qm-dsp's downbeat.
    if (g.best.stepsPerBeat > 0) {
        const int bar = g.best.barSteps;
        std::vector<double> score(size_t(bar), 0);
        int steps = 0;
        while (g.grid.stepFrame(steps) < int(nAcc)) ++steps;
        for (int k = 0; k < steps; ++k) {
            const int f = g.grid.stepFrame(k);
            if (f < 0 || size_t(f) >= nAcc) continue;
            score[size_t(k % bar)] += 3.0 * acc.bass[size_t(f)] + acc.drums[size_t(f)] + acc.all[size_t(f)];
        }
        const double top = *std::max_element(score.begin(), score.end());
        if (qmFirstBeat >= 0 && top > 0) {
            int k = 0;
            while (k + 1 < steps && g.grid.stepFrame(k + 1) <= qmFirstBeat) ++k;
            if (std::abs(g.grid.stepFrame(k) - qmFirstBeat) > stepKept / 2 && k + 1 < steps) ++k;
            score[size_t(k % bar)] += 0.3 * top;
        }
        int best = 0;
        for (int d = 0; d < bar; ++d)
            if (score[size_t(d)] > score[size_t(best)]) best = d;
        g.downbeatStep = best;
    }
    return g;
}

}  // namespace stym::plugin
