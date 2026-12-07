// STYM2149 — ymengine: the mastering stage of MASTER FX, after its chain
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Master FX additions (Indus, 16/11/2026 20:16), on the main output after the chain of MASTER FX, in a fixed
// order:
// - EQ: a low cut (Butterworth, 12 dB per octave), a low shelf, two peaks and a high shelf (RBJ's cookbook), worked
//   out once per block (their settings move only between blocks).
// - Multiband: three bands split by Linkwitz-Riley crossovers (two Butterworth sections, 24 dB per octave); the low
//   band through an allpass at the upper crossover so that the three add up flat. Each band compressed by its peak
//   (threshold, ratio, gain), the attack and release shared; the deepest reduction of each kept for a meter.
// - Width: mid and side, the side times Width; Mono bass takes the side away below its frequency (the side minus its
//   Linkwitz-Riley low part).
// - Limiter: the peak of each sample and of three points between it and the next (cubic, the peaks between the
//   samples), a gain that reaches the ceiling over the lookahead before the peak (the sound delayed as much), held
//   while a later peak needs it, back in Release; a last clip at the ceiling.
// Each stage fades in and out over 10 ms like the blocks of the chain; while a stage is off and faded out it costs
// nothing.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "ymengine/Params.h"

namespace stym::ymengine::detail {

// A biquad (transposed direct form II), one per side.
struct MasterBiquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;  // coefficients normalised by a0
    std::array<double, 2> z1{}, z2{};               // state per side (0 left, 1 right)
    // One sample x of side c (0 or 1); tiny states are flushed to 0 to avoid denormals in the tails.
    double run(int c, double x) noexcept {
        const double y = b0 * x + z1[size_t(c)];
        z1[size_t(c)] = b1 * x - a1 * y + z2[size_t(c)];
        z2[size_t(c)] = b2 * x - a2 * y;
        if (std::fabs(z1[size_t(c)]) < 1e-20) z1[size_t(c)] = 0;
        if (std::fabs(z2[size_t(c)]) < 1e-20) z2[size_t(c)] = 0;
        return y;
    }
    void clear() noexcept {  // silences the state, keeps the coefficients
        z1.fill(0);
        z2.fill(0);
    }
    enum class Kind { LowPass, HighPass, LowShelf, HighShelf, Peak, AllPass };
    // Sets the coefficients from the RBJ Audio EQ Cookbook formulas: frequency hz (clamped to 10 Hz .. 0.45 × rate),
    // quality q (shelves: slope via alpha), gain db (shelves and peak only). No allocation; audio thread.
    void design(Kind kind, double rate, double hz, double q, double db) noexcept {
        constexpr double kPi = 3.141592653589793;
        hz = std::clamp(hz, 10.0, rate * 0.45);
        const double w = 2 * kPi * hz / rate, cw = std::cos(w), sw = std::sin(w);
        const double alpha = sw / (2 * std::max(q, 0.05)), A = std::pow(10.0, db / 40);
        double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;
        switch (kind) {
        case Kind::LowPass:
            B0 = (1 - cw) / 2, B1 = 1 - cw, B2 = (1 - cw) / 2, A0 = 1 + alpha, A1 = -2 * cw, A2 = 1 - alpha;
            break;
        case Kind::HighPass:
            B0 = (1 + cw) / 2, B1 = -(1 + cw), B2 = (1 + cw) / 2, A0 = 1 + alpha, A1 = -2 * cw, A2 = 1 - alpha;
            break;
        case Kind::AllPass:
            B0 = 1 - alpha, B1 = -2 * cw, B2 = 1 + alpha, A0 = 1 + alpha, A1 = -2 * cw, A2 = 1 - alpha;
            break;
        case Kind::Peak:
            B0 = 1 + alpha * A, B1 = -2 * cw, B2 = 1 - alpha * A, A0 = 1 + alpha / A, A1 = -2 * cw, A2 = 1 - alpha / A;
            break;
        case Kind::LowShelf: {
            const double s = 2 * std::sqrt(A) * alpha;
            B0 = A * ((A + 1) - (A - 1) * cw + s), B1 = 2 * A * ((A - 1) - (A + 1) * cw),
            B2 = A * ((A + 1) - (A - 1) * cw - s), A0 = (A + 1) + (A - 1) * cw + s, A1 = -2 * ((A - 1) + (A + 1) * cw),
            A2 = (A + 1) + (A - 1) * cw - s;
            break;
        }
        case Kind::HighShelf: {
            const double s = 2 * std::sqrt(A) * alpha;
            B0 = A * ((A + 1) + (A - 1) * cw + s), B1 = -2 * A * ((A - 1) + (A + 1) * cw),
            B2 = A * ((A + 1) + (A - 1) * cw - s), A0 = (A + 1) - (A - 1) * cw + s, A1 = 2 * ((A - 1) - (A + 1) * cw),
            A2 = (A + 1) - (A - 1) * cw - s;
            break;
        }
        }
        b0 = B0 / A0, b1 = B1 / A0, b2 = B2 / A0, a1 = A1 / A0, a2 = A2 / A0;
    }
};

// Owned by the engine (Engine::Impl::strip): prepare() allocates outside the audio thread; set(), process() and the
// meter reads run on the audio thread without allocation.
class MasterStrip {
public:
    static constexpr double kButterQ = 0.7071067811865476;  // 1/√2: Q of a Butterworth second-order section

    // Allocates the limiter's delay and peak queue for the host rate; then reset().
    void prepare(uint32_t hostRate) {
        rate_ = double(std::max<uint32_t>(1, hostRate));
        fade_ = 1 / (0.010 * rate_);
        // The limiter's delay: the longest lookahead, rounded up to a power of two.
        uint32_t size = 1;
        while (size < uint32_t(kLimitLookMax / 1000 * rate_) + 8) size <<= 1;
        lookL_.assign(size, 0.0f);
        lookR_.assign(size, 0.0f);
        lookMask_ = size - 1;
        queue_.assign(size, {0, 1.0});
        prepared_ = true;
        reset();
    }
    // Silence at once: every stage cleared, the fades at their target.
    void reset() noexcept {
        for (int s = 0; s < kStages; ++s) {
            clear(s);
            amt_[size_t(s)] = target(s);
        }
    }
    // Settings for the next blocks (each stage fades towards on or off over 10 ms).
    void set(const MasterStripParams& p) noexcept { p_ = p; }
    // A stage is on or still fading: process() has work to do.
    bool live() const noexcept {
        if (!prepared_) return false;
        for (int s = 0; s < kStages; ++s)
            if (amt_[size_t(s)] > 0 || target(s) > 0) return true;
        return false;
    }
    // The deepest reduction of the limiter and of each band since the last call, in dB (0 or less).
    double takeLimiterDb() noexcept {
        const double r = limPeak_;
        limPeak_ = 0;
        return r;
    }
    double takeBandDb(int b) noexcept {
        const double r = bandPeak_[size_t(std::clamp(b, 0, kMultiBands - 1))];
        bandPeak_[size_t(std::clamp(b, 0, kMultiBands - 1))] = 0;
        return r;
    }
    // Processes n samples of the main output in place, stage by stage in the fixed order.
    void process(float* l, float* r, uint32_t n) noexcept {
        if (!live()) return;
        // EQ, Multiband and Width in the order chosen, the Limiter last.
        const std::array<uint8_t, 3> o = masterStageOrder(p_.order);
        for (const int s : {int(o[0]), int(o[1]), int(o[2]), 3}) {
            const double t = target(s);
            double& a = amt_[size_t(s)];
            if (a <= 0 && t <= 0) continue;
            switch (s) {
            case 0: eq(l, r, n, a, t); break;
            case 1: multi(l, r, n, a, t); break;
            case 2: width(l, r, n, a, t); break;
            default: limiter(l, r, n, a, t); break;
            }
            if (a <= 0 && t <= 0) clear(s);
        }
    }

private:
    static constexpr int kStages = 4;  // EQ, Multiband, Width, Limiter
    // 1 when stage s is switched on, 0 when off: where its fade amount (amt_) heads.
    double target(int s) const noexcept {
        switch (s) {
        case 0: return p_.eq ? 1 : 0;
        case 1: return p_.multi ? 1 : 0;
        case 2: return p_.width ? 1 : 0;
        default: return p_.limiter ? 1 : 0;
        }
    }
    // One sample of a stage's fade: amount a moves towards t by fade_ (10 ms from 0 to 1).
    double step(double& a, double t) const noexcept {
        if (a < t) a = std::min(t, a + fade_);
        else if (a > t) a = std::max(t, a - fade_);
        return a;
    }
    // Silences the state of stage s (filters, envelopes, limiter delay) once it is off and faded out.
    void clear(int s) noexcept {
        switch (s) {
        case 0:
            for (MasterBiquad& b : eqF_) b.clear();
            break;
        case 1:
            for (MasterBiquad& b : xo_) b.clear();
            bandEnv_.fill(0);
            break;
        case 2:
            for (MasterBiquad& b : bassF_) b.clear();
            break;
        default:
            std::fill(lookL_.begin(), lookL_.end(), 0.0f);
            std::fill(lookR_.begin(), lookR_.end(), 0.0f);
            hist_ = {};
            gain_ = 1;
            qHead_ = qTail_ = 0;
            pos_ = 0;
            break;
        }
    }

    // ------------------------------------------------------------------------------------------- EQ
    void eq(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        using K = MasterBiquad::Kind;
        const double q1 = std::clamp(p_.mid1Q, kMasterQMin, kMasterQMax), q2 = std::clamp(p_.mid2Q, kMasterQMin, kMasterQMax);
        // design() sets the coefficients alone: the state of the filters goes on.
        eqF_[0].design(K::HighPass, rate_, std::clamp(p_.lowCutHz, kMasterLowCutMin, kMasterLowCutMax), kButterQ, 0);
        eqF_[1].design(K::LowShelf, rate_, std::clamp(p_.lowHz, kMasterLowMin, kMasterLowMax), kButterQ,
             std::clamp(p_.lowDb, -kMasterEqDbMax, kMasterEqDbMax));
        eqF_[2].design(K::Peak, rate_, std::clamp(p_.mid1Hz, kMasterMidMin, kMasterMidMax), q1,
             std::clamp(p_.mid1Db, -kMasterEqDbMax, kMasterEqDbMax));
        eqF_[3].design(K::Peak, rate_, std::clamp(p_.mid2Hz, kMasterMidMin, kMasterMidMax), q2,
             std::clamp(p_.mid2Db, -kMasterEqDbMax, kMasterEqDbMax));
        eqF_[4].design(K::HighShelf, rate_, std::clamp(p_.highHz, kMasterHighMin, kMasterHighMax), kButterQ,
             std::clamp(p_.highDb, -kMasterEqDbMax, kMasterEqDbMax));
        const bool cut = p_.lowCut;
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            double x[2] = {double(l[i]), double(r[i])};
            for (int c = 0; c < 2; ++c) {
                double y = x[c];
                if (cut) y = eqF_[0].run(c, y);
                for (int k = 1; k < 5; ++k) y = eqF_[size_t(k)].run(c, y);
                x[c] = x[c] + (y - x[c]) * w;
            }
            l[i] = float(x[0]);
            r[i] = float(x[1]);
        }
    }

    // ------------------------------------------------------------------------------------------- Multiband
    // xo_: [0..1] low pass at the lower crossover (two sections), [2..3] high pass there; [4..5] low pass at the upper
    // crossover, [6..7] high pass there; [8] the allpass of the low band at the upper crossover (an LR4 allpass: a
    // second-order allpass of Q 0.5 twice, approximated by one of Butterworth Q, enough here).
    void multi(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        using K = MasterBiquad::Kind;
        const double lo = std::clamp(p_.multiLowHz, kMultiLowMin, kMultiLowMax);
        const double hi = std::clamp(std::max(p_.multiHighHz, lo * 1.5), kMultiHighMin, kMultiHighMax);
        // design() sets the coefficients alone: the state of the filters goes on.
        auto keep = [this](int k, K kind, double hz, double q) { xo_[size_t(k)].design(kind, rate_, hz, q, 0); };
        for (int k : {0, 1}) keep(k, K::LowPass, lo, kButterQ);
        for (int k : {2, 3}) keep(k, K::HighPass, lo, kButterQ);
        for (int k : {4, 5}) keep(k, K::LowPass, hi, kButterQ);
        for (int k : {6, 7}) keep(k, K::HighPass, hi, kButterQ);
        keep(8, K::AllPass, hi, 0.5);
        keep(9, K::AllPass, hi, 0.5);
        const double att = std::exp(-1 / (std::clamp(p_.multiAttackMs, kFxAttackMin, kFxAttackMax) / 1000 * rate_));
        const double rel = std::exp(-1 / (std::clamp(p_.multiReleaseMs, kFxReleaseMin, kFxReleaseMax) / 1000 * rate_));
        // quiet: 0.1 % (about 0.009 dB) under the threshold as a level; below it the band is not compressed, without
        // the logarithm (optimisation review 22/11/2026, O4).
        std::array<double, kMultiBands> thr{}, slope{}, gain{}, quiet{};
        for (int b = 0; b < kMultiBands; ++b) {
            thr[size_t(b)] = std::clamp(p_.bandThr[size_t(b)], kFxThresholdMin, kFxThresholdMax);
            quiet[size_t(b)] = std::pow(10.0, thr[size_t(b)] / 20) * 0.999;
            slope[size_t(b)] = 1 / std::clamp(p_.bandRatio[size_t(b)], kFxRatioMin, kFxRatioMax) - 1;
            gain[size_t(b)] = std::clamp(p_.bandGain[size_t(b)], -kMultiGainMax, kMultiGainMax);
        }
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            double band[kMultiBands][2];
            for (int c = 0; c < 2; ++c) {
                const double x = c == 0 ? double(l[i]) : double(r[i]);
                double low = xo_[1].run(c, xo_[0].run(c, x));
                const double rest = xo_[3].run(c, xo_[2].run(c, x));
                low = xo_[9].run(c, xo_[8].run(c, low));
                band[0][c] = low;
                band[1][c] = xo_[5].run(c, xo_[4].run(c, rest));
                band[2][c] = xo_[7].run(c, xo_[6].run(c, rest));
            }
            double out[2] = {0, 0}, dry[2] = {0, 0};
            for (int b = 0; b < kMultiBands; ++b) {
                const double peak = std::max(std::fabs(band[b][0]), std::fabs(band[b][1]));
                double gr = 0;
                if (peak + 1e-9 >= quiet[size_t(b)]) {
                    const double over = 20 * std::log10(peak + 1e-9) - thr[size_t(b)];
                    gr = over > 0 ? slope[size_t(b)] * over : 0;
                }
                double& e = bandEnv_[size_t(b)];
                e = gr + (e - gr) * (gr < e ? att : rel);
                bandPeak_[size_t(b)] = std::min(bandPeak_[size_t(b)], e * w);
                const double g = std::pow(10.0, (e + gain[size_t(b)]) / 20);
                for (int c = 0; c < 2; ++c) {
                    out[c] += band[b][c] * g;
                    dry[c] += band[b][c];
                }
            }
            // Faded as the sum of the bands, compressed or not (the bands always split, so that the fade is clean).
            l[i] = float(dry[0] + (out[0] - dry[0]) * w);
            r[i] = float(dry[1] + (out[1] - dry[1]) * w);
        }
    }

    // ------------------------------------------------------------------------------------------- Width
    void width(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        using K = MasterBiquad::Kind;
        const double wa = std::clamp(p_.widthAmount, 0.0, kFxWidthMax);
        const bool mono = p_.monoBass;
        const double hz = std::clamp(p_.monoBassHz, kMonoBassMin, kMonoBassMax);
        for (MasterBiquad& b : bassF_) b.design(K::LowPass, rate_, hz, kButterQ, 0);  // the state goes on
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            const double m = (double(l[i]) + double(r[i])) / 2;
            const double s0 = (double(l[i]) - double(r[i])) / 2;
            double s = s0 * wa;
            if (mono) s -= bassF_[1].run(0, bassF_[0].run(0, s));
            s = s0 + (s - s0) * w;
            l[i] = float(m + s);
            r[i] = float(m - s);
        }
    }

    // ------------------------------------------------------------------------------------------- Limiter
    // The peak between samples x1 and x2 (with x0 before and x3 after): the largest of three cubic points.
    static double between(double x0, double x1, double x2, double x3) noexcept {
        double m = 0;
        for (const double f : {0.25, 0.5, 0.75}) {
            const double c0 = x1, c1 = 0.5 * (x2 - x0), c2 = x0 - 2.5 * x1 + 2 * x2 - 0.5 * x3,
                         c3 = 0.5 * (x3 - x0) + 1.5 * (x1 - x2);
            m = std::max(m, std::fabs(((c3 * f + c2) * f + c1) * f + c0));
        }
        return m;
    }
    void limiter(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double ceil = std::pow(10.0, std::clamp(p_.ceilingDb, kLimitCeilingMin, 0.0) / 20);
        const uint32_t look =
            std::clamp(uint32_t(std::clamp(p_.lookMs, kLimitLookMin, kLimitLookMax) / 1000 * rate_), 1u, lookMask_ - 4);
        const double rel = std::exp(-1 / (std::clamp(p_.limitReleaseMs, kLimitReleaseMin, kLimitReleaseMax) / 1000 * rate_));
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            // The new sample's peak, with those between it and the sample before (that one's next is known now).
            for (int c = 0; c < 2; ++c) {
                auto& h = hist_[size_t(c)];
                h[0] = h[1], h[1] = h[2], h[2] = h[3];
                h[3] = c == 0 ? double(l[i]) : double(r[i]);
            }
            double pk = std::max(std::fabs(hist_[0][3]), std::fabs(hist_[1][3]));
            for (int c = 0; c < 2; ++c) {
                const auto& h = hist_[size_t(c)];
                pk = std::max(pk, between(h[0], h[1], h[2], h[3]));
            }
            // The gain this peak needs, kept with its time while a smaller gain is needed later (a minimum over the
            // lookahead, as a monotonic queue).
            const double need = pk > ceil ? ceil / pk : 1.0;
            while (qTail_ != qHead_ && queue_[(qTail_ - 1) & lookMask_].second >= need) --qTail_;
            queue_[qTail_ & lookMask_] = {count_ + look, need};
            ++qTail_;
            while (qTail_ != qHead_ && queue_[qHead_ & lookMask_].first < count_) ++qHead_;
            const double want = qTail_ == qHead_ ? 1.0 : queue_[qHead_ & lookMask_].second;
            // Down towards it over the lookahead (it is reached by the time the peak comes out), up in Release.
            if (want < gain_) gain_ = std::max(want, gain_ - (gain_ - want) * 4.0 / double(look));
            else gain_ = want + (gain_ - want) * rel;
            gain_ = std::min(gain_, 1.0);
            lookL_[pos_] = l[i];
            lookR_[pos_] = r[i];
            const uint32_t back = (pos_ - look) & lookMask_;
            pos_ = (pos_ + 1) & lookMask_;
            ++count_;
            const double dl = lookL_[back], dr = lookR_[back];
            double g = gain_;
            limPeak_ = std::min(limPeak_, 20 * std::log10(std::max(g, 1e-6)) * w);
            double yl = std::clamp(dl * g, -ceil, ceil), yr = std::clamp(dr * g, -ceil, ceil);
            // Faded in and out against the sound as it comes (the stage skipped once off: no delay then).
            const double xl = lookL_[(pos_ - 1) & lookMask_], xr = lookR_[(pos_ - 1) & lookMask_];
            l[i] = float(xl + (yl - xl) * w);
            r[i] = float(xr + (yr - xr) * w);
        }
    }

    MasterStripParams p_;
    double rate_ = 44100, fade_ = 1.0 / 441;  // host rate; fade step per sample
    bool prepared_ = false;
    std::array<double, kStages> amt_{};       // fade amount of each stage, 0 to 1
    std::array<MasterBiquad, 5> eqF_{};       // low cut, low shelf, two peaks, high shelf
    std::array<MasterBiquad, 10> xo_{};       // crossover sections of the multiband (see multi())
    std::array<double, kMultiBands> bandEnv_{}, bandPeak_{};  // band envelopes; deepest reduction for the meters
    std::array<MasterBiquad, 2> bassF_{};     // Mono bass: the low part of the side (Linkwitz-Riley)
    std::vector<float> lookL_, lookR_;        // limiter's lookahead delay lines
    uint32_t lookMask_ = 0, pos_ = 0;
    uint64_t count_ = 0;                      // samples through the limiter, the time base of queue_
    std::array<std::array<double, 4>, 2> hist_{};  // last four samples per side, for the cubic inter-sample peaks
    double gain_ = 1, limPeak_ = 0;           // limiter gain now; deepest reduction since the last read (dB)
    // The gains needed over the lookahead and when, increasing from head to tail (a monotonic queue in a ring).
    std::vector<std::pair<uint64_t, double>> queue_;
    uint32_t qHead_ = 0, qTail_ = 0;
};

}  // namespace stym::ymengine::detail
