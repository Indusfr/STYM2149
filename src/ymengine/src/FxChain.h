// STYM2149 — ymengine: a chain of effects, on the main stereo output and on each track (Indus, 02/11/2026 12:45;
// 03/11/2026 01:36-01:46)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The same blocks in both places, in this order:
// - Drive (Indus, 04/11/2026 02:23): a gain then a curve of its type (Saturation: tanh; Overdrive: tanh from a
//   bias, gentler and asymmetric; Distortion: a soft-kneed clip at 1; Fuzz: the same clip, at 1 above and 0.35
//   below), the DC that an asymmetric curve adds removed (10 Hz), a one-pole low-pass for its Tone; the level kept (a
//   peak of kDriveRefLevel comes out at that level whatever the drive), mixed with the dry signal by its Mix.
// - Filter: a state-variable filter (topology-preserving, trapezoidal integration) for LP12, BP12 (unity gain at its
//   peak), HP12 and Notch; LP24, two of them in series (the resonance on the first, the second at Q 0.707); Comb, a
//   feedback comb whose delay is one period of the cutoff (the resonance its feedback, the level kept at its peaks).
//   The cutoff can be moved in octaves over each block (process: the envelope, the key and the LFO of a track).
// - Phaser: six first-order allpasses per side whose frequency sweeps from 200 Hz up to Depth × 6 octaves at Rate
//   (a triangle, the right side a quarter of a turn behind), with feedback, mixed with the dry signal.
// - Flanger: a delay of 0.3 ms plus up to 7 ms swept by a triangle at Rate, with feedback, mixed with the dry signal.
// - Tape: gain then an asymmetric tanh (a little even harmonic content), the DC that it adds removed (10 Hz), the
//   treble rolled off as the drive rises (one-pole, 18 kHz down to 8 kHz), a level of 0.5 kept; wow and flutter read
//   the signal from a short delay line whose time moves at 0.6 Hz and 7 Hz.
// - Chorus: delay lines of 12 ms plus up to 6 ms moved by sines (the right side a quarter of a turn behind), mixed with
//   the dry signal. Free: one line at Rate and Depth. Slow and Fast: one line at a fixed 0.5 or 0.83 Hz. Slow+Fast:
//   both lines at once. Ensemble: three lines a third of a turn apart, each moved by a slow (0.6 Hz) and a fast (6 Hz)
//   wobble.
// - Reverb: eight lowpass-feedback combs and four allpasses per side (the classic Schroeder-Moorer design; delays
//   scaled from 44.1 kHz, the right side 23 samples longer), size = feedback, damping = treble lost in the combs.
// - Compressor: linked stereo, peak level in dB, soft knee 6 dB, attack and release applied to the gain reduction,
//   make-up gain, its Mix against the dry sound (parallel compression); the reduction is read for a meter
//   (reductionDb).
// Each block fades in and out over 10 ms when it is switched on or off (no click) and its state is cleared once silent;
// with every block off, process() returns at once.
// The chain (Indus, 05/11/2026 13:46-14:11): the blocks play in the order of FxParams::order. A Bypass, or a
// new order, fades the whole chain out to the dry sound over 10 ms (the new order taking its place there), then back
// in over 10 ms; bypassed, the blocks do not play and their state is cleared. prepare() allocates outside the audio thread, set() and process()
// run on it.
// The send bus of the Master (Indus, 03/11/2026 19:37) uses a chain of its own through processSends(): the
// Chorus and the Reverb fed side by side by the sends, each giving back its wet signal alone (its Mix the level
// returned), added to the mix.
// The blocks (Indus, 16/11/2026 20:12), on the tracks:
// - Gate: the peak level against Threshold; below it the gain falls by Range dB (80: shut, less: an expander),
//   opening in Attack and closing in Release, as a gain in dB.
// - EQ: three biquads (RBJ's cookbook) per side, a low shelf, a peak of its Q and a high shelf, worked out once per
//   block (their settings move only between blocks).
// - Crusher: each sample held for Down samples (a fraction kept from one to the next), then rounded to Bits bits, mixed
//   with the dry signal.
// - Delay: a line lent by the engine (setDelayLines: a pool of kFxDelayLines), its time in ms or a division
//   of the tempo, the feedback crossed from side to side with Ping-pong, mixed with the dry signal; no line: no echo.
// - Width: mid and side, the side times Width; the right side read Haas ms later from a short line.
// And for every block: a Mix of the Filter and the Tape; a block bypassed alone (bypassMask) or not the one soloed
// fades out like one switched off (fxBlockHeard); the key of the Compressor can be another track's sound (setKey);
// the peaks before and after the chain are kept for meters (takeLevels).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "ymengine/Params.h"

namespace stym::ymengine::detail {

class FxChain {
public:
    // Filter, Phaser, Flanger, Tape, Chorus, Reverb, Compressor, then Drive, then Gate, EQ, Crusher, Delay
    // and Width: the numbering of FxBlock, which indexes amt_ and the switch of run().
    static constexpr int kBlocks = kFxBlocks;
    static constexpr int kDrive = int(FxBlock::Drive);

    // The blocks whose lines can be lent by the engine instead of owned (borrowLines): Flanger, Tape, Chorus and
    // Reverb, in this order (their index among them: lentIndex).
    static constexpr std::array<int, 4> kLentBlocks = {int(FxBlock::Flanger), int(FxBlock::Tape), int(FxBlock::Chorus),
                                                       int(FxBlock::Reverb)};
    static constexpr int lentIndex(int b) noexcept { return b >= 2 && b <= 5 ? b - 2 : -1; }

    // Allocates every delay line for the host rate (reverb combs scaled from 44.1 kHz) and clears the blocks. Not on
    // the audio thread. allowPreDelay() must come before it for the pre-delay line, borrowLines() for lines lent.
    void prepare(uint32_t hostRate) {
        rate_ = double(std::max<uint32_t>(1, hostRate));
        // The reverb's combs and all-passes too stop growing at kFxLineRateMax (Params.h): a shorter room above it.
        const double s = std::min(rate_, kFxLineRateMax) / 44100.0;
        size_t reverb = 0;
        for (int side = 0; side < 2; ++side) {
            for (size_t k = 0; k < kCombs.size(); ++k)
                reverb += comb_[size_t(side)][k].size = size_t(std::max(1.0, (kCombs[k] + side * kSpread) * s));
            for (size_t k = 0; k < kAllpasses.size(); ++k)
                reverb += all_[size_t(side)][k].size = size_t(std::max(1.0, (kAllpasses[k] + side * kSpread) * s));
        }
        // Delay lines, powers of two: the comb filter (one period of 20 Hz), the chorus (up to 20 ms), the tape (up to
        // 12 ms) and the flanger (up to 8 ms).
        // At most kFxLineRateMax (Params.h): above it the reads wrap within the ring (tap() masks every index).
        const double lineRate = std::min(rate_, kFxLineRateMax);  // read once (O-C10)
        auto ring = [lineRate](double ms) {
            uint32_t size = 1;
            while (size < uint32_t(ms / 1000 * lineRate) + 4) size <<= 1;
            return size;
        };
        combMask_ = ring(1000.0 / kFxCutoffMin) - 1;
        chorusMask_ = ring(24) - 1;
        tapeMask_ = ring(14) - 1;
        flangerMask_ = ring(9) - 1;
        haasMask_ = ring(kFxHaasMaxMs + 2) - 1;
        haasLine_.assign(haasMask_ + 1, 0.0f);
        if (preCapable_) {  // the pre-delay of the Reverb, the send buses only
            preMask_ = ring(kPreDelayMaxMs + 2) - 1;
            preLine_.assign(preMask_ + 1, 0.0f);
        }
        for (auto& l : combLine_) l.assign(combMask_ + 1, 0.0f);
        lineSize_ = {2 * size_t(flangerMask_ + 1), 2 * size_t(tapeMask_ + 1), 2 * size_t(chorusMask_ + 1), reverb};
        if (borrows_) {  // none until the engine lends them
            own_.clear();
            own_.shrink_to_fit();
            for (const int b : kLentBlocks) setLines(b, nullptr);
        } else {
            size_t all = 0;
            for (const size_t n : lineSize_) all += n;
            own_.assign(all, 0.0f);
            float* at = own_.data();
            for (const int b : kLentBlocks) {
                setLines(b, at);
                at += lineSize_[size_t(lentIndex(b))];
            }
        }
        (void)sineTable();  // made here, never on the audio thread
        fade_ = 1 / (0.01 * rate_);
        dcA_ = std::exp(-2 * kPi * 10 / rate_);
        amt_.fill(0);
        for (int b = 0; b < kBlocks; ++b) clear(b);
        order_ = fxOrder(p_.order);
        chain_ = chainTarget();
        prepared_ = true;
        pristine_ = true;
        quiet_ = false;
    }
    // Silence at once (reset, change of mode): every block cleared, the fades at their target.
    void reset() noexcept {
        for (int b = 0; b < kBlocks; ++b) {
            clear(b);
            amt_[size_t(b)] = target(b);
        }
        order_ = fxOrder(p_.order);
        chain_ = chainTarget();
        pristine_ = true;
        quiet_ = false;
    }
    // Silence at once with every block off: those on fade in again from the next process().
    void clearAll() noexcept {
        // A chain that has not played since it was last cleared: its lines and states are zero still, only the fades
        // and the order go back (the engine cleared its 64 track chains twice at each reset and change of mode, up to
        // 180 KB of lines each at 48 kHz; optimisation review 27/11/2026, OA8). Lent lines are cleared when lent.
        if (pristine_) {
            filterType_ = p_.filter;  // (what clear(0) sets besides its zeros)
        } else {
            for (int b = 0; b < kBlocks; ++b) clear(b);
            pristine_ = true;
        }
        amt_.fill(0);
        order_ = fxOrder(p_.order);
        chain_ = chainTarget();
        quiet_ = false;
    }
    // Whether set(p) would leave the chain as it is, silent (see markQuiet): the engine then skips both (OA9).
    bool quietWith(const FxParams& p) const noexcept { return quiet_ && std::memcmp(&p_, &p, sizeof p) == 0; }
    // The chain was found not live() just after set(): with the same settings it stays so, and set() changes nothing
    // (live() depends on the settings, the fades, the order and the crossfade, which only set(), reset(), clearAll(),
    // prepare() and a live chain's process() move).
    void markQuiet() noexcept { quiet_ = true; }
    // Settings of the next blocks. While silent (every block off and faded out), the chain takes its order and its
    // Bypass at once: an effect switched on while bypassed stays out.
    void set(const FxParams& p) noexcept {
        quiet_ = false;
        p_ = p;
        if (std::all_of(amt_.begin(), amt_.end(), [](double a) { return a <= 0; })) {
            order_ = fxOrder(p_.order);
            chain_ = chainTarget();
        }
    }
    // The lines of the Flanger, the Tape, the Chorus and the Reverb lent by the engine rather than owned (the tracks'
    // chains: 64 of them, each owning about 130 KB of these at 48 kHz, most never played; optimisation review
    // 27/11/2026, OA15). Before prepare(). A block without its lines lets the sound through, as the Delay does.
    void borrowLines() noexcept { borrows_ = true; }
    // Floats of block b's lines (b one of kLentBlocks), after prepare().
    size_t linesSize(int b) const noexcept { return lineSize_[size_t(lentIndex(b))]; }
    // Block b's lines: linesSize(b) floats, cleared, lent by the engine; nullptr: none.
    void setLines(int b, float* mem) noexcept {
        const int li = lentIndex(b);  // the switch by index among the lent blocks (review 27/11/2026, OP12)
        if (li < 0) return;
        lines_[size_t(li)] = mem;
        float* at = mem;
        auto take = [&](size_t n) {
            float* m = at;
            if (at) at += n;
            return m;
        };
        switch (li) {
        case 0:  // Flanger
            for (auto& l : flangerLine_) l = take(flangerMask_ + 1);
            break;
        case 1:  // Tape
            for (auto& l : tapeLine_) l = take(tapeMask_ + 1);
            break;
        case 2:  // Chorus
            for (auto& l : chorusLine_) l = take(chorusMask_ + 1);
            break;
        default:  // 3: Reverb
            for (int side = 0; side < 2; ++side) {
                for (Comb& c : comb_[size_t(side)]) c.buf = take(c.size);
                for (Allpass& c : all_[size_t(side)]) c.buf = take(c.size);
            }
            break;
        }
    }
    bool hasLines(int b) const noexcept { return lines_[size_t(lentIndex(b))] != nullptr; }
    // Whether block b is off and faded out (its lines can go back to the engine).
    bool linesIdle(int b) const noexcept { return amt_[size_t(b)] <= 0 && target(b) <= 0; }
    // Delay lines of the Delay block: two rings of mask + 1 samples lent by the engine, cleared; nullptr: none
    // (the block then lets the sound through).
    void setDelayLines(float* l, float* r, uint32_t mask) noexcept {
        delayL_ = l;
        delayR_ = r;
        delayMask_ = mask;
        delayPos_ = 0;
        delayTime_ = -1;
    }
    bool hasDelayLines() const noexcept { return delayL_ != nullptr; }  // the engine has lent it lines
    // Whether the Delay block is off and faded out (its lines can go back to the engine).
    bool delayIdle() const noexcept { return amt_[size_t(FxBlock::Delay)] <= 0 && target(int(FxBlock::Delay)) <= 0; }
    // Key of the Compressor for the next process(): n peak levels (max of both sides), nullptr: its own.
    void setKey(const float* key) noexcept { key_ = key; }
    // Peaks of the sound before and after the chain since the last call (meters).
    void takeLevels(float& in, float& out) noexcept {
        in = inPeak_;
        out = outPeak_;
        inPeak_ = outPeak_ = 0;
    }
    // The pre-delay of the Reverb: allowed before prepare() (a line of kPreDelayMaxMs), then set in ms.
    void allowPreDelay() noexcept { preCapable_ = true; }
    void setPreDelay(double ms) noexcept { preMs_ = std::clamp(ms, 0.0, kPreDelayMaxMs); }
    // Tempo of the Sync of the Phaser, the Flanger and the Chorus, in beats per minute.
    void setBpm(double bpm) noexcept { bpm_ = std::isfinite(bpm) && bpm > 0 ? bpm : 120; }
    // Whether process() has anything to do: a block on, or one still fading out; not once bypassed.
    bool live() const noexcept {
        if (!prepared_ || (p_.bypass && chain_ <= 0)) return false;
        for (int b = 0; b < kBlocks; ++b)
            if (amt_[size_t(b)] > 0 || target(b) > 0) return true;
        return false;
    }
    // Gain reduction of the compressor in dB (0 or less), for a meter: its deepest since the last call.
    double takeReductionDb() noexcept {
        const double r = grPeak_;
        grPeak_ = grDb_;
        return r;
    }

    // The curve of a Drive type at x (after its gain), and that gain at amount d (0 to 1): 0 to 24, 32, 40 and 50 dB.
    static double shape(DriveType type, double x) noexcept {
        // A clip at 1 with a soft knee: x / (1 + x^8)^(1/8), three square roots.
        const auto clip = [](double v) {
            const double v2 = v * v, v4 = v2 * v2;
            return v / std::sqrt(std::sqrt(std::sqrt(1 + v4 * v4)));
        };
        switch (type) {
        case DriveType::Overdrive: return std::tanh(0.6 * x + 0.3) / 0.6 - std::tanh(0.3) / 0.6;
        case DriveType::Distortion: return clip(x);
        case DriveType::Fuzz: return x >= 0 ? clip(x) : 0.35 * clip(x / 0.35);
        default: return std::tanh(x);
        }
    }
    // Linear gain before the curve: amount d (0 to 1) maps in dB to 0 .. the type's top (24, 32, 40 or 50 dB).
    static double driveGain(DriveType type, double d) noexcept {
        const double topDb = type == DriveType::Overdrive    ? 32
                             : type == DriveType::Distortion ? 40
                             : type == DriveType::Fuzz       ? 50
                                                             : 24;
        return std::pow(10.0, std::clamp(d, 0.0, 1.0) * topDb / 20);
    }

    // Send bus: the Chorus and the Reverb of these settings fed side by side by the n samples of inL and inR,
    // their wet signals alone (times their Mix) added to outL and outR; tmpL and tmpR hold n samples. The other blocks
    // are not played.
    void processSends(const float* inL, const float* inR, float* outL, float* outR, uint32_t n, float* tmpL,
                      float* tmpR) noexcept {
        if (!live()) return;
        pristine_ = false;
        wetOnly_ = true;
        for (const int b : {4, 5}) {
            const double t = target(b);
            double& a = amt_[size_t(b)];
            if (a <= 0 && t <= 0) continue;
            if (!hasLines(b)) {  // (a send bus owns its lines: never)
                for (uint32_t i = 0; i < n; ++i) step(a, t);
                continue;
            }
            std::copy(inL, inL + n, tmpL);
            std::copy(inR, inR + n, tmpR);
            if (b == 4) chorus(tmpL, tmpR, n, a, t);
            else reverb(tmpL, tmpR, n, a, t);
            for (uint32_t i = 0; i < n; ++i) {
                outL[i] += tmpL[i];
                outR[i] += tmpR[i];
            }
            if (a <= 0 && t <= 0) clear(b);
        }
        wetOnly_ = false;
    }

    // The effects on the n samples of left and right, in place. modFrom and modTo: octaves added to the filter's
    // cutoff at the first and after the last sample (the envelope, the key and the LFO of a track), in a straight line.
    // Steady, the blocks in their order; while the Bypass or a new order fades the chain, slices of at most
    // kSlice samples, each mixed with a copy of its dry sound.
    void process(float* left, float* right, uint32_t n, double modFrom = 0, double modTo = 0) noexcept {
        if (!live()) return;
        pristine_ = false;
        float pin = 0;
        for (uint32_t i = 0; i < n; ++i) pin = std::max({pin, std::fabs(left[i]), std::fabs(right[i])});
        inPeak_ = std::max(inPeak_, pin);
        processChain(left, right, n, modFrom, modTo);
        float pout = 0;
        for (uint32_t i = 0; i < n; ++i) pout = std::max({pout, std::fabs(left[i]), std::fabs(right[i])});
        outPeak_ = std::max(outPeak_, pout);
        key_ = nullptr;
    }

private:
    // process() without the meters: straight through run() when the chain is steady, otherwise slice by slice with
    // the crossfade against the dry sound (Bypass, new order).
    void processChain(float* left, float* right, uint32_t n, double modFrom, double modTo) noexcept {
        if (chain_ >= 1 && chainTarget() >= 1) return run(left, right, n, modFrom, modTo);
        const float* const key = key_;  // the key follows the slices
        for (uint32_t i = 0; i < n;) {
            if (key) key_ = key + i;
            if (chain_ <= 0 && order_ != fxOrder(p_.order)) order_ = fxOrder(p_.order);  // silent: the new order
            const double t = chainTarget();
            const uint32_t k = std::min(kSlice, n - i);
            if (chain_ <= 0 && t <= 0) {  // bypassed: the dry sound, the blocks cleared
                for (int b = 0; b < kBlocks; ++b) clear(b);
                return;
            }
            const double from = modFrom + (modTo - modFrom) * i / n, to = modFrom + (modTo - modFrom) * (i + k) / n;
            std::copy(left + i, left + i + k, dryL_.begin());
            std::copy(right + i, right + i + k, dryR_.begin());
            run(left + i, right + i, k, from, to);
            for (uint32_t j = 0; j < k; ++j) {
                const auto w = float(step(chain_, t));
                left[i + j] = dryL_[j] + (left[i + j] - dryL_[j]) * w;
                right[i + j] = dryR_[j] + (right[i + j] - dryR_[j]) * w;
            }
            i += k;
        }
    }

    static constexpr uint32_t kSlice = 64;  // samples of a slice while the chain fades
    // Where the chain fades to: 0 bypassed, or for a new order to take the place of the one playing; 1 otherwise.
    double chainTarget() const noexcept { return p_.bypass || order_ != fxOrder(p_.order) ? 0 : 1; }
    // The blocks on n samples, in the order playing.
    void run(float* left, float* right, uint32_t n, double modFrom, double modTo) noexcept {
        for (const uint8_t b : order_) {
            const double t = target(b);
            double& a = amt_[size_t(b)];
            if (a <= 0 && t <= 0) continue;
            if (lentIndex(b) >= 0 && !hasLines(b)) {  // no lines lent: the sound through (OA15)
                for (uint32_t i = 0; i < n; ++i) step(a, t);
                if (a <= 0 && t <= 0) clear(b);
                continue;
            }
            switch (b) {
            case 0: filter(left, right, n, a, t, modFrom, modTo); break;
            case 1: phaser(left, right, n, a, t); break;
            case 2: flanger(left, right, n, a, t); break;
            case 3: tape(left, right, n, a, t); break;
            case 4: chorus(left, right, n, a, t); break;
            case 5: reverb(left, right, n, a, t); break;
            case 6: compressor(left, right, n, a, t); break;
            case 7: drive(left, right, n, a, t); break;
            case 8: gate(left, right, n, a, t); break;
            case 9: eq(left, right, n, a, t); break;
            case 10: crusher(left, right, n, a, t); break;
            case 11: delayBlock(left, right, n, a, t); break;
            default: width(left, right, n, a, t); break;
            }
            if (a <= 0 && t <= 0) clear(b);
        }
    }

    static constexpr double kPi = 3.141592653589793;
    // Reverb delay lengths in samples at 44.1 kHz, the classic Freeverb tunings (Jezar's public-domain Freeverb);
    // kSpread: samples added on the right side for stereo decorrelation.
    static constexpr std::array<int, 8> kCombs = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static constexpr std::array<int, 4> kAllpasses = {556, 441, 341, 225};
    static constexpr int kSpread = 23;
    bool wetOnly_ = false;  // in processSends: the Chorus and the Reverb give their wet signal alone
    static constexpr int kPhaserStages = 6;    // first-order allpasses per side
    static constexpr uint32_t kCoefEvery = 8;  // samples between two updates of a moving coefficient

    // On, not bypassed alone and the block soloed when one is (fxBlockHeard).
    double target(int b) const noexcept { return fxBlockHeard(p_, FxBlock(b)) ? 1 : 0; }
    // One step of a fade towards t.
    double step(double& a, double t) const noexcept {
        if (a < t) a = std::min(t, a + fade_);
        else if (a > t) a = std::max(t, a - fade_);
        return a;
    }
    static double flush(double x) noexcept { return std::fabs(x) < 1e-15 ? 0.0 : x; }  // no denormals in the tails
    // sin(2π x) for x >= 0, from a table of kSineSteps points a turn read linearly (within 4e-7 of std::sin): the
    // LFOs of the Chorus and the Tape called std::sin at each sample, for each line and side, about a tenth of the
    // render of a song rich in effects (optimisation review 27/11/2026, OA21; the sound changes by that much).
    static constexpr uint32_t kSineSteps = 4096;
    static const std::array<float, kSineSteps + 1>& sineTable() noexcept {
        static const std::array<float, kSineSteps + 1> table = [] {
            std::array<float, kSineSteps + 1> t{};
            for (uint32_t k = 0; k <= kSineSteps; ++k) t[k] = float(std::sin(2 * kPi * double(k) / kSineSteps));
            return t;
        }();
        return table;
    }
    static double sine(double x) noexcept {
        const double at = x * kSineSteps;
        const auto whole = uint32_t(at);  // x >= 0: the truncation is the floor
        const float* t = sineTable().data() + (whole & (kSineSteps - 1));
        return double(t[0]) + (double(t[1]) - double(t[0])) * (at - double(whole));
    }
    // Triangle from -1 to 1 at phase p (0 to 1).
    static double tri(double p) noexcept { return p < 0.5 ? 4 * p - 1 : 3 - 4 * p; }
    // Linear read of a ring buffer, d samples behind pos.
    static double tap(const float* line, uint32_t mask, uint32_t pos, double d) noexcept {
        const double size = double(mask + 1);
        // Never longer than the line (review 23/11/2026, B1: above kFxLineRateMax the flanger, chorus, tape and Haas
        // delays wrapped around a line sized for 384 kHz instead of stopping at its length).
        double at = double(pos) - std::min(d, size - 2);
        while (at < 0) at += size;
        // at >= 0 (every delay read is positive): the truncation is the floor, without a call to std::floor (a library
        // call on x86-64 without SSE4.1).
        const auto whole = uint32_t(at);
        const auto k0 = whole & mask;
        const double f = at - double(whole);
        const uint32_t k1 = (k0 + 1) & mask;
        return line[k0] + (line[k1] - line[k0]) * f;
    }

    // Silences the state of block b (filters, lines, phases) once it is off and faded out, or on a reset.
    void clear(int b) noexcept {
        switch (b) {
        case 0:
            svf_ = {};
            for (auto& l : combLine_) std::fill(l.begin(), l.end(), 0.0f);
            combPos_ = 0;
            filterType_ = p_.filter;
            break;
        case 1:
            phaserState_ = {};
            phaserLast_ = {};
            phaserPhase_ = 0;
            break;
        case 2:
            if (lines_[0]) std::fill(lines_[0], lines_[0] + lineSize_[0], 0.0f);
            flangerPos_ = 0;
            flangerPhase_ = 0;
            break;
        case 3:
            if (lines_[1]) std::fill(lines_[1], lines_[1] + lineSize_[1], 0.0f);
            tapePos_ = 0;
            tapeLp_ = {};
            tapeDcIn_ = tapeDcOut_ = {};
            wowPhase_ = flutterPhase_ = 0;
            break;
        case 4:
            if (lines_[2]) std::fill(lines_[2], lines_[2] + lineSize_[2], 0.0f);
            chorusPos_ = 0;
            chorusPhase_ = {};
            break;
        case 5:
            std::fill(preLine_.begin(), preLine_.end(), 0.0f);
            if (lines_[3]) std::fill(lines_[3], lines_[3] + lineSize_[3], 0.0f);
            for (auto& side : comb_)
                for (Comb& c : side) {
                    c.pos = 0;
                    c.store = 0;
                }
            for (auto& side : all_)
                for (Allpass& c : side) c.pos = 0;
            break;
        case 6:
            grDb_ = grPeak_ = 0;
            break;
        case 7:
            driveLp_ = driveDcIn_ = driveDcOut_ = {};
            break;
        case 8: gateDb_ = -kFxGateRangeMax; break;
        case 9: eqState_ = {}; break;
        case 10:
            crushHeld_ = {};
            crushPhase_ = 0;
            break;
        case 11:
            if (delayL_) {
                std::fill(delayL_, delayL_ + delayMask_ + 1, 0.0f);
                std::fill(delayR_, delayR_ + delayMask_ + 1, 0.0f);
            }
            delayPos_ = 0;
            delayTime_ = -1;
            delayLp_ = {};
            break;
        default:
            std::fill(haasLine_.begin(), haasLine_.end(), 0.0f);
            haasPos_ = 0;
            break;
        }
    }

    // ----------------------------------------------------------------------------------------------- filter

    // One state-variable filter (Simper's form): g = tan(π fc / fs), k = 1 / Q.
    struct Svf {
        double ic1 = 0, ic2 = 0;
        // Low, band and high of one sample.
        void run(double x, double a1, double a2, double a3, double k, double& lo, double& bp, double& hi) noexcept {
            const double v3 = x - ic2;
            const double v1 = a1 * ic1 + a2 * v3;
            const double v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = flush(2 * v1 - ic1);
            ic2 = flush(2 * v2 - ic2);
            lo = v2;
            bp = v1;
            hi = x - k * v1 - v2;
        }
    };
    // Coefficients of the state-variable filter for g = tan(π × fc / rate) and damping k = 1 / Q (Simper's
    // trapezoidal SVF).
    struct Coef {
        double a1 = 1, a2 = 0, a3 = 0, k = 2;
    };
    static Coef coef(double g, double k) noexcept {
        Coef c;
        c.k = k;
        c.a1 = 1 / (1 + g * (g + k));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        return c;
    }
    void filter(float* l, float* r, uint32_t n, double& a, double t, double modFrom, double modTo) noexcept {
        // A change of type: from silence, the state of another type would click (the fade is shorter than a period).
        if (p_.filter != FilterType::Off && p_.filter != filterType_) {
            svf_ = {};
            for (auto& line : combLine_) std::fill(line.begin(), line.end(), 0.0f);
            filterType_ = p_.filter;
        }
        const FilterType type = filterType_;
        const double res = std::clamp(p_.resonance, 0.0, 1.0);
        const double base = std::clamp(p_.cutoffHz, kFxCutoffMin, kFxCutoffMax);
        const double top = std::min(kFxCutoffMax, 0.45 * rate_);
        const double k1 = 2 - 1.94 * res, kFlat = 1.4142135623730951;
        const double fb = 0.97 * res;
        const double fmix = std::clamp(p_.filterMix, 0.0, 1.0);  // the Filter's own Mix
        if (rate_ != filterCoefs_.rate) filterCoefs_ = {};  // a new rate: worked out again
        filterCoefs_.rate = rate_;
        Coef c1, c2;
        double delay = 0;
        for (uint32_t i = 0; i < n; ++i) {
            if (i % kCoefEvery == 0) {
                const double m = modFrom + (modTo - modFrom) * double(i) / double(n);
                // The same inputs as the last time (no modulation): the same coefficients, without exp2 and tan
                // (optimisation review 22/11/2026, O3).
                FilterCoefs& fcache = filterCoefs_;
                if (!(m == fcache.m && base == fcache.base && top == fcache.top && k1 == fcache.k1)) {
                    const double fc = std::clamp(base * std::exp2(m), kFxCutoffMin, top);
                    const double g = std::tan(kPi * fc / rate_);
                    fcache = {m, base, top, k1, coef(g, k1), coef(g, kFlat),
                              std::clamp(rate_ / fc, 1.0, double(combMask_ - 2))};
                }
                c1 = fcache.c1;
                c2 = fcache.c2;
                delay = fcache.delay;
            }
            const double w = step(a, t);
            float* io[2] = {l + i, r + i};
            for (int c = 0; c < 2; ++c) {
                const double x = *io[c];
                double y = x, lo = 0, bp = 0, hi = 0;
                switch (type) {
                case FilterType::Lp12:
                    svf_[size_t(c)][0].run(x, c1.a1, c1.a2, c1.a3, c1.k, lo, bp, hi);
                    y = lo;
                    break;
                case FilterType::Lp24: {
                    svf_[size_t(c)][0].run(x, c1.a1, c1.a2, c1.a3, c1.k, lo, bp, hi);
                    const double first = lo;
                    svf_[size_t(c)][1].run(first, c2.a1, c2.a2, c2.a3, c2.k, lo, bp, hi);
                    y = lo;
                    break;
                }
                case FilterType::Bp12:
                    svf_[size_t(c)][0].run(x, c1.a1, c1.a2, c1.a3, c1.k, lo, bp, hi);
                    y = bp * c1.k;
                    break;
                case FilterType::Hp12:
                    svf_[size_t(c)][0].run(x, c1.a1, c1.a2, c1.a3, c1.k, lo, bp, hi);
                    y = hi;
                    break;
                case FilterType::Notch:
                    svf_[size_t(c)][0].run(x, c1.a1, c1.a2, c1.a3, c1.k, lo, bp, hi);
                    y = lo + hi;
                    break;
                case FilterType::Comb: {
                    auto& line = combLine_[size_t(c)];
                    const double back = tap(line.data(), combMask_, combPos_, delay);
                    const double v = x + fb * back;
                    line[combPos_] = float(flush(v));
                    y = v * (1 - fb);
                    break;
                }
                case FilterType::Off: break;
                }
                *io[c] = float(x + (y - x) * w * fmix);
            }
            combPos_ = (combPos_ + 1) & combMask_;
        }
    }

    // Cycles a second of a sweep: its rate within [lo, hi], or with Sync one cycle per division of the tempo.
    double cycleHz(bool sync, uint8_t div, double hz, double lo, double hi) const noexcept {
        if (!sync) return std::clamp(hz, lo, hi);
        const double ticks = kLfoDivisionTicks[std::min<size_t>(div, kLfoDivisions - 1)];
        return std::min(bpm_ * kLfoPpq / 60 / ticks, kFxSyncHzMax);
    }

    // ----------------------------------------------------------------------------------------------- phaser

    void phaser(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double inc = cycleHz(p_.phaserSync, p_.phaserDiv, p_.phaserRate, kFxSweepRateMin, kFxSweepRateMax) / rate_;
        const double span = 6 * std::clamp(p_.phaserDepth, 0.0, 1.0);  // octaves above 200 Hz
        const double fb = 0.9 * std::clamp(p_.phaserFeedback, -1.0, 1.0);
        const double mix = std::clamp(p_.phaserMix, 0.0, 1.0);
        std::array<double, 2> coefs{};
        for (uint32_t i = 0; i < n; ++i) {
            if (i % kCoefEvery == 0)
                for (int c = 0; c < 2; ++c) {
                    double ph = phaserPhase_ + 0.25 * c;
                    if (ph >= 1) ph -= 1;
                    const double fc = std::min(200 * std::exp2(span * 0.5 * (1 + tri(ph))), 0.45 * rate_);
                    const double tg = std::tan(kPi * fc / rate_);
                    coefs[size_t(c)] = (tg - 1) / (tg + 1);
                }
            const double w = step(a, t) * mix;
            phaserPhase_ += inc;
            if (phaserPhase_ >= 1) phaserPhase_ -= 1;
            float* io[2] = {l + i, r + i};
            for (int c = 0; c < 2; ++c) {
                const double x = *io[c];
                double y = x + fb * phaserLast_[size_t(c)];
                const double k = coefs[size_t(c)];
                for (double& z : phaserState_[size_t(c)]) {
                    const double o = k * y + z;
                    z = flush(y - k * o);
                    y = o;
                }
                phaserLast_[size_t(c)] = flush(y);
                *io[c] = float(x + (y - x) * w);
            }
        }
    }

    // ----------------------------------------------------------------------------------------------- flanger

    void flanger(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double inc =
            cycleHz(p_.flangerSync, p_.flangerDiv, p_.flangerRate, kFxSweepRateMin, kFxSweepRateMax) / rate_;
        const double base = 0.0003 * rate_, depth = std::clamp(p_.flangerDepth, 0.0, 1.0) * 0.007 * rate_;
        const double fb = 0.95 * std::clamp(p_.flangerFeedback, -1.0, 1.0);
        const double mix = std::clamp(p_.flangerMix, 0.0, 1.0);
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t) * mix;
            flangerPhase_ += inc;
            if (flangerPhase_ >= 1) flangerPhase_ -= 1;
            float* io[2] = {l + i, r + i};
            for (int c = 0; c < 2; ++c) {
                double ph = flangerPhase_ + 0.25 * c;
                if (ph >= 1) ph -= 1;
                const double x = *io[c];
                float* const line = flangerLine_[size_t(c)];
                const double y = tap(line, flangerMask_, flangerPos_, base + depth * 0.5 * (1 + tri(ph)));
                line[flangerPos_] = float(flush(x + fb * y));
                *io[c] = float(x + (y - x) * w);
            }
            flangerPos_ = (flangerPos_ + 1) & flangerMask_;
        }
    }

    // ----------------------------------------------------------------------------------------------- tape

    void tape(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double d = std::clamp(p_.drive, 0.0, 1.0), wow = std::clamp(p_.wow, 0.0, 1.0);
        const double gain = 1 + 7 * d, bias = 0.15 * d;
        const double out = 0.5 / std::tanh(gain * 0.5);  // a level of 0.5 comes out at 0.5
        const double lpA = 1 - std::exp(-2 * kPi * (18000 - 10000 * d) / rate_);
        const double tb = std::tanh(bias);
        const double wowInc = 0.6 / rate_, flutterInc = 7.0 / rate_;
        const double base = 0.006 * rate_;                             // 6 ms behind the write position
        const double depth = wow * 0.0025 * rate_, fdepth = wow * 0.00012 * rate_;
        const double tmix = std::clamp(p_.tapeMix, 0.0, 1.0);  // the Tape's own Mix
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            wowPhase_ += wowInc;
            if (wowPhase_ >= 1) wowPhase_ -= 1;
            flutterPhase_ += flutterInc;
            if (flutterPhase_ >= 1) flutterPhase_ -= 1;
            // The delay is read only with wow (below): no sines without it.
            const double dl =
                wow > 0 ? base + depth * sine(wowPhase_) + fdepth * sine(flutterPhase_) : 0;
            float* io[2] = {l + i, r + i};
            for (int c = 0; c < 2; ++c) {
                const double x = *io[c];
                float* const line = tapeLine_[size_t(c)];
                line[tapePos_] = float(x);
                // Without wow the signal is not delayed: the wet path reads the line only when the pitch moves.
                const double in = wow > 0 ? tap(line, tapeMask_, tapePos_, dl) : x;
                double y = (std::tanh(in * gain + bias) - tb) * out;
                double& dcIn = tapeDcIn_[size_t(c)];
                double& dcOut = tapeDcOut_[size_t(c)];
                const double hp = y - dcIn + dcA_ * dcOut;
                dcIn = y;
                dcOut = flush(hp);
                double& lp = tapeLp_[size_t(c)];
                lp = flush(lp + (hp - lp) * lpA);
                y = lp;
                *io[c] = float(x + (y - x) * w * tmix);
            }
            tapePos_ = (tapePos_ + 1) & tapeMask_;
        }
    }

    // ----------------------------------------------------------------------------------------------- drive

    void drive(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        if (p_.driveType != DriveType::Off) driveType_ = p_.driveType;  // fading out: the last one
        const DriveType type = driveType_ == DriveType::Off ? DriveType::Saturation : driveType_;
        const double g = driveGain(type, p_.driveAmount);
        // The level kept: the reference level comes out at its own level, the mean of its two halves (the curve of
        // the Overdrive is not symmetric).
        const double swing = shape(type, g * kDriveRefLevel) - shape(type, -g * kDriveRefLevel);
        const double out = 2 * kDriveRefLevel / swing;
        const double mix = std::clamp(p_.driveMix, 0.0, 1.0);
        const double fc = std::min(1000 * std::pow(2.0, 4.2 * std::clamp(p_.driveTone, 0.0, 1.0)), 0.45 * rate_);
        const double lpA = 1 - std::exp(-2 * kPi * fc / rate_);
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            float* io[2] = {l + i, r + i};
            for (int c = 0; c < 2; ++c) {
                const double x = *io[c];
                const double y = shape(type, g * x) * out;
                double& dcIn = driveDcIn_[size_t(c)];
                double& dcOut = driveDcOut_[size_t(c)];
                const double hp = y - dcIn + dcA_ * dcOut;
                dcIn = y;
                dcOut = flush(hp);
                double& lp = driveLp_[size_t(c)];
                lp = flush(lp + (hp - lp) * lpA);
                const double wet = x + (lp - x) * mix;
                *io[c] = float(x + (wet - x) * w);
            }
        }
    }

    // ----------------------------------------------------------------------------------------------- chorus

    // The lines of a mode: rate in Hz and depth (0 to 1) of a slow and a fast wobble, phase offset of the line.
    struct ChorusLine {
        double rate, depth, rate2, depth2, offset;
    };
    int chorusLines(std::array<ChorusLine, 3>& out) const noexcept {
        const double rate = cycleHz(p_.chorusSync, p_.chorusDiv, p_.chorusRate, kFxChorusRateMin, kFxChorusRateMax);
        const double depth = std::clamp(p_.chorusDepth, 0.0, 1.0);
        switch (p_.chorusMode) {
        case ChorusMode::Slow: out[0] = {0.5, 0.45, 0, 0, 0}; return 1;
        case ChorusMode::Fast: out[0] = {0.83, 0.45, 0, 0, 0}; return 1;
        case ChorusMode::SlowFast:
            out[0] = {0.5, 0.45, 0, 0, 0};
            out[1] = {0.83, 0.45, 0, 0, 0.5};
            return 2;
        case ChorusMode::Ensemble:
            for (int k = 0; k < 3; ++k) out[size_t(k)] = {0.6, 0.5, 6, 0.06, k / 3.0};
            return 3;
        case ChorusMode::Free: break;
        }
        out[0] = {rate, depth, 0, 0, 0};
        return 1;
    }
    void chorus(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        std::array<ChorusLine, 3> lines{};
        const int count = chorusLines(lines);
        const double base = 0.012 * rate_, span = 0.006 * rate_;
        const double mix = std::clamp(p_.chorusMix, 0.0, 1.0), share = 1.0 / count;
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t) * mix;
            for (int k = 0; k < count; ++k) {
                double& ph = chorusPhase_[size_t(2 * k)];
                double& ph2 = chorusPhase_[size_t(2 * k + 1)];
                ph += lines[size_t(k)].rate / rate_;
                if (ph >= 1) ph -= 1;
                ph2 += lines[size_t(k)].rate2 / rate_;
                if (ph2 >= 1) ph2 -= 1;
            }
            float* io[2] = {l + i, r + i};
            for (int c = 0; c < 2; ++c) {
                const double x = *io[c];
                float* const line = chorusLine_[size_t(c)];
                line[chorusPos_] = float(x);
                double y = 0;
                for (int k = 0; k < count; ++k) {
                    const ChorusLine& cl = lines[size_t(k)];
                    const double off = cl.offset + 0.25 * c;
                    double m = cl.depth * 0.5 * (1 + sine(chorusPhase_[size_t(2 * k)] + off));
                    // The fast wobble of the Ensemble only: elsewhere its depth is 0 and it added +0.
                    if (cl.depth2 != 0)
                        m += cl.depth2 * 0.5 * (1 + sine(chorusPhase_[size_t(2 * k + 1)] + off));
                    y += tap(line, chorusMask_, chorusPos_, base + span * std::min(m, 1.0)) * share;
                }
                *io[c] = float(wetOnly_ ? y * w : x + (y - x) * w);
            }
            chorusPos_ = (chorusPos_ + 1) & chorusMask_;
        }
    }

    // ----------------------------------------------------------------------------------------------- reverb

    // Their lines: size floats at buf, in the chain's lines of the Reverb (setLines).
    struct Comb {
        float* buf = nullptr;
        size_t size = 1, pos = 0;
        double store = 0;
        double run(double x, double fb, double damp) noexcept {
            const double y = buf[pos];
            store = flush(y * (1 - damp) + store * damp);
            buf[pos] = float(x + store * fb);
            if (++pos >= size) pos = 0;
            return y;
        }
    };
    struct Allpass {
        float* buf = nullptr;
        size_t size = 1, pos = 0;
        double run(double x) noexcept {
            const double b = buf[pos];
            buf[pos] = float(flush(x + b * 0.5));
            if (++pos >= size) pos = 0;
            return b - x;
        }
    };
    void reverb(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double fb = 0.7 + 0.28 * std::clamp(p_.reverbSize, 0.0, 1.0);
        const double damp = 0.4 * std::clamp(p_.reverbDamp, 0.0, 1.0);
        const double mix = std::clamp(p_.reverbMix, 0.0, 1.0);
        const uint32_t pre = preLine_.empty() ? 0 : std::min(preMask_ - 1, uint32_t(preMs_ / 1000 * rate_));
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            double in = (double(l[i]) + double(r[i])) * 0.015;  // mono input at Freeverb's fixed gain (0.015)
            // The Reverb's input delayed by its pre-delay. The line is written at 0 too, so that raising the
            // pre-delay again reads recent input, not a burst recorded long ago (review 22/11/2026, R35).
            if (!preLine_.empty()) {
                preLine_[prePos_] = float(in);
                if (pre > 0) in = preLine_[(prePos_ - pre) & preMask_];
                prePos_ = (prePos_ + 1) & preMask_;
            }
            double out[2] = {0, 0};
            for (int c = 0; c < 2; ++c) {
                for (Comb& cb : comb_[size_t(c)]) out[c] += cb.run(in, fb, damp);
                for (Allpass& ap : all_[size_t(c)]) out[c] = ap.run(out[c]);
            }
            // Dry and wet: at Mix 0 the dry signal alone, at 1 the wet one alone (×3, about the level of the input).
            // On the send bus, the wet one alone.
            const double dryG = wetOnly_ ? 0 : 1 - mix * w, wetG = 3 * mix * w;
            l[i] = float(l[i] * dryG + out[0] * wetG);
            r[i] = float(r[i] * dryG + out[1] * wetG);
        }
    }

    // ----------------------------------------------------------------------------------------------- compressor

    void compressor(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double thr = std::clamp(p_.thresholdDb, kFxThresholdMin, kFxThresholdMax);
        const double slope = 1 / std::clamp(p_.ratio, kFxRatioMin, kFxRatioMax) - 1;
        const double att = std::exp(-1 / (std::clamp(p_.attackMs, kFxAttackMin, kFxAttackMax) / 1000 * rate_));
        const double rel = std::exp(-1 / (std::clamp(p_.releaseMs, kFxReleaseMin, kFxReleaseMax) / 1000 * rate_));
        const double makeup = std::clamp(p_.makeupDb, 0.0, kFxMakeupMax);
        const double mix = std::clamp(p_.compMix, 0.0, 1.0);  // parallel compression: wet share
        constexpr double knee = 6;
        // Below this level (0.1 % under the bottom of the knee, about 0.009 dB: far more than the error of log10), the
        // reduction is 0 without the logarithm (optimisation review 22/11/2026, O2).
        const double quiet = std::pow(10.0, (thr - knee / 2) / 20) * 0.999;
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            // The key: another track's sound when one is given, its own otherwise.
            const double peak = key_ ? double(key_[i]) : std::max(std::fabs(double(l[i])), std::fabs(double(r[i])));
            double gr = 0;
            if (peak + 1e-9 >= quiet) {
                const double over = 20 * std::log10(peak + 1e-9) - thr;
                if (2 * over >= knee) gr = slope * over;
                else if (2 * over > -knee) gr = slope * (over + knee / 2) * (over + knee / 2) / (2 * knee);
            }
            // Attack while the reduction deepens, release while it eases.
            const double c = gr < grDb_ ? att : rel;
            grDb_ = gr + (grDb_ - gr) * c;
            grPeak_ = std::min(grPeak_, grDb_ * w);
            // Compressed and dry mixed, faded in as a gain in dB (all compressed: the gain of the reduction).
            const double wet = std::pow(10.0, (grDb_ + makeup) / 20);
            const double gw = mix >= 1 ? wet : 1 - mix + mix * wet;
            const double g = w == 1 ? gw : std::pow(gw, w);  // faded in: x^1 is x, without pow
            l[i] = float(l[i] * g);
            r[i] = float(r[i] * g);
        }
    }

    // -----------------------------------------------------------------------------------------------

    void gate(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double thr = std::clamp(p_.gateThresholdDb, kFxGateThresholdMin, 0.0);
        const double range = std::clamp(p_.gateRangeDb, 0.0, kFxGateRangeMax);
        // dB per sample: Range opened in Attack, closed in Release.
        const double up = std::max(range, 1.0) / std::max(1.0, std::clamp(p_.gateAttackMs, 0.1, 500.0) / 1000 * rate_);
        const double down =
            std::max(range, 1.0) / std::max(1.0, std::clamp(p_.gateReleaseMs, 1.0, 5000.0) / 1000 * rate_);
        // The threshold as a level, 0.1 % (about 0.009 dB) either side: clearly below it shut, clearly above it open,
        // without the logarithm; only in between is it computed as before (optimisation review 22/11/2026, O2).
        const double lin = std::pow(10.0, thr / 20), shut = lin * 0.999, open = lin * 1.001;
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            const double peak = std::max(std::fabs(double(l[i])), std::fabs(double(r[i]))) + 1e-9;
            const bool above = peak < shut ? false : peak >= open ? true : 20 * std::log10(peak) >= thr;
            const double want = above ? 0 : -range;
            if (gateDb_ < want) gateDb_ = std::min(want, gateDb_ + up);
            else if (gateDb_ > want) gateDb_ = std::max(want, gateDb_ - down);
            // Open (0 dB): 1, without pow.
            // Held at a level (closed with a Range under 80 dB): its gain kept, not computed again (O2).
            if (gateDb_ != gatePowDb_ && gateDb_ > -kFxGateRangeMax + 0.01 && gateDb_ != 0) {
                gatePowDb_ = gateDb_;
                gatePow_ = std::pow(10.0, gateDb_ / 20);
            }
            const double g = gateDb_ <= -kFxGateRangeMax + 0.01 ? 0 : gateDb_ == 0 ? 1 : gatePow_;
            const double gw = 1 + (g - 1) * w;
            l[i] = float(l[i] * gw);
            r[i] = float(r[i] * gw);
        }
    }

    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    };
    // RBJ cookbook: a low shelf (S = 1), a peak of its Q, a high shelf (S = 1).
    Biquad eqCoef(int kind, double hz, double db, double q) const noexcept {
        const double A = std::pow(10.0, db / 40), w0 = 2 * kPi * std::min(hz, 0.45 * rate_) / rate_;
        const double cs = std::cos(w0), sn = std::sin(w0);
        Biquad c;
        double a0 = 1;
        if (kind == 1) {
            const double alpha = sn / (2 * q);
            c.b0 = 1 + alpha * A;
            c.b1 = -2 * cs;
            c.b2 = 1 - alpha * A;
            a0 = 1 + alpha / A;
            c.a1 = -2 * cs;
            c.a2 = 1 - alpha / A;
        } else {
            const double alpha = sn / 2 * std::sqrt(2.0), sq = 2 * std::sqrt(A) * alpha;
            const double sgn = kind == 0 ? 1 : -1;  // low shelf, high shelf
            c.b0 = A * ((A + 1) - sgn * (A - 1) * cs + sq);
            c.b1 = sgn * 2 * A * ((A - 1) - sgn * (A + 1) * cs);
            c.b2 = A * ((A + 1) - sgn * (A - 1) * cs - sq);
            a0 = (A + 1) + sgn * (A - 1) * cs + sq;
            c.a1 = -sgn * 2 * ((A - 1) + sgn * (A + 1) * cs);
            c.a2 = (A + 1) + sgn * (A - 1) * cs - sq;
        }
        c.b0 /= a0;
        c.b1 /= a0;
        c.b2 /= a0;
        c.a1 /= a0;
        c.a2 /= a0;
        return c;
    }
    void eq(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const std::array<Biquad, 3> c = {
            eqCoef(0, std::clamp(p_.eqLowHz, kFxEqLowMin, kFxEqLowMax), std::clamp(p_.eqLowDb, -kFxEqDbMax, kFxEqDbMax), 0.707),
            eqCoef(1, std::clamp(p_.eqMidHz, kFxEqMidMin, kFxEqMidMax), std::clamp(p_.eqMidDb, -kFxEqDbMax, kFxEqDbMax),
                   std::clamp(p_.eqMidQ, kFxEqQMin, kFxEqQMax)),
            eqCoef(2, std::clamp(p_.eqHighHz, kFxEqHighMin, kFxEqHighMax),
                   std::clamp(p_.eqHighDb, -kFxEqDbMax, kFxEqDbMax), 0.707)};
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            float* io[2] = {l + i, r + i};
            for (int ch = 0; ch < 2; ++ch) {
                const double x = *io[ch];
                double y = x;
                for (int k = 0; k < 3; ++k) {
                    // Transposed direct form II.
                    auto& z = eqState_[size_t(ch)][size_t(k)];
                    const Biquad& b = c[size_t(k)];
                    const double o = b.b0 * y + z[0];
                    z[0] = flush(b.b1 * y - b.a1 * o + z[1]);
                    z[1] = flush(b.b2 * y - b.a2 * o);
                    y = o;
                }
                *io[ch] = float(x + (y - x) * w);
            }
        }
    }

    void crusher(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double bits = std::clamp(p_.crushBits, kFxCrushBitsMin, kFxCrushBitsMax);
        const double levels = std::exp2(bits - 1);  // steps on each side of 0
        const double inc = 1 / std::clamp(p_.crushDown, 1.0, kFxCrushDownMax);
        const double mix = std::clamp(p_.crushMix, 0.0, 1.0);
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t) * mix;
            crushPhase_ += inc;
            const bool take = crushPhase_ >= 1 || inc >= 1;
            if (crushPhase_ >= 1) crushPhase_ -= std::floor(crushPhase_);
            float* io[2] = {l + i, r + i};
            for (int ch = 0; ch < 2; ++ch) {
                const double x = *io[ch];
                if (take) crushHeld_[size_t(ch)] = std::round(std::clamp(x, -1.0, 1.0) * levels) / levels;
                *io[ch] = float(x + (crushHeld_[size_t(ch)] - x) * w);
            }
        }
    }

    // Time of the Delay block in samples: Time in ms, or a division of the tempo.
    double delaySamples() const noexcept {
        const double ms = p_.delaySync
                              ? 60000.0 / bpm_ * kDelayDivisionBeats[std::min<size_t>(p_.delayDiv, kDelayDivisions - 1)]
                              : std::clamp(p_.delayMs, kFxDelayMinMs, kFxDelayMaxMs);
        return std::clamp(ms / 1000 * rate_, 1.0, double(delayMask_) - 2);
    }
    void delayBlock(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        if (!delayL_) {  // no line lent: the sound through
            step(a, t);
            for (uint32_t i = 1; i < n; ++i) step(a, t);
            return;
        }
        const double want = delaySamples();
        if (delayTime_ < 0) delayTime_ = want;
        const double fb = std::clamp(p_.delayFeedback, 0.0, kFxDelayFeedbackMax);
        const double mix = std::clamp(p_.delayMix, 0.0, 1.0);
        const bool ping = p_.delayPing;
        const double glide = 1 / (0.05 * rate_);  // a new time reached in about 50 ms, without a click
        const double lpA = 1 - std::exp(-2 * kPi * 8000 / rate_);  // the echoes a little darker each time
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t) * mix;
            delayTime_ += (want - delayTime_) * glide;
            const auto readLine = [&](const float* line) {
                double at = double(delayPos_) - delayTime_;
                const double size = double(delayMask_ + 1);
                while (at < 0) at += size;
                const auto whole = uint32_t(at);  // at >= 0: the truncation is the floor
                const auto k0 = whole & delayMask_;
                const double f = at - double(whole);
                return line[k0] + (line[(k0 + 1) & delayMask_] - line[k0]) * f;
            };
            const double el = readLine(delayL_), er = readLine(delayR_);
            delayLp_[0] = flush(delayLp_[0] + (el - delayLp_[0]) * lpA);
            delayLp_[1] = flush(delayLp_[1] + (er - delayLp_[1]) * lpA);
            const double xl = l[i], xr = r[i];
            // Ping-pong: what comes back on one side feeds the other, the input going in on the left alone.
            const double inL = ping ? (xl + xr) * 0.5 + fb * delayLp_[1] : xl + fb * delayLp_[0];
            const double inR = ping ? fb * delayLp_[0] : xr + fb * delayLp_[1];
            delayL_[delayPos_] = float(flush(inL));
            delayR_[delayPos_] = float(flush(inR));
            delayPos_ = (delayPos_ + 1) & delayMask_;
            l[i] = float(xl + el * w);
            r[i] = float(xr + er * w);
        }
    }

    void width(float* l, float* r, uint32_t n, double& a, double t) noexcept {
        const double wd = std::clamp(p_.widthAmount, 0.0, kFxWidthMax);
        const double haas = std::clamp(p_.haasMs, 0.0, kFxHaasMaxMs) / 1000 * rate_;
        for (uint32_t i = 0; i < n; ++i) {
            const double w = step(a, t);
            const double xl = l[i], xr = r[i];
            haasLine_[haasPos_] = float(xr);
            const double dr = haas > 0 ? tap(haasLine_.data(), haasMask_, haasPos_, haas) : xr;
            haasPos_ = (haasPos_ + 1) & haasMask_;
            const double m = (xl + dr) * 0.5, sd = (xl - dr) * 0.5 * wd;
            const double yl = m + sd, yr = m - sd;
            l[i] = float(xl + (yl - xl) * w);
            r[i] = float(xr + (yr - xr) * w);
        }
    }

    FxParams p_;
    // The chain: the order playing, its share against the dry sound (fading), the dry sound of a slice.
    FxOrder order_ = kFxOrderDefault;
    double chain_ = 1;
    std::array<float, kSlice> dryL_{}, dryR_{};
    double rate_ = 48000, fade_ = 0.002, dcA_ = 0.999;  // host rate; fade step per sample (10 ms); 10 Hz DC pole
    double bpm_ = 120;
    bool prepared_ = false;
    bool preCapable_ = false;  // allowPreDelay() was called: the Reverb's pre-delay line exists
    std::vector<float> preLine_;
    uint32_t preMask_ = 0, prePos_ = 0;
    double preMs_ = 0;
    std::array<double, kBlocks> amt_{};  // fade amount of each block, 0 (out) to 1 (in)
    // Filter.
    std::array<std::array<Svf, 2>, 2> svf_{};
    FilterType filterType_ = FilterType::Off;
    // pristine_: no process() since the last clearAll(), reset() or prepare(), every line and state still zero (OA8);
    // quiet_: see markQuiet (OA9).
    bool pristine_ = false, quiet_ = false;
    std::array<std::vector<float>, 2> combLine_;
    uint32_t combMask_ = 0, combPos_ = 0;
    // Phaser.
    std::array<std::array<double, kPhaserStages>, 2> phaserState_{};
    std::array<double, 2> phaserLast_{};
    double phaserPhase_ = 0;
    // Flanger.
    std::array<float*, 2> flangerLine_{};
    uint32_t flangerMask_ = 0, flangerPos_ = 0;
    double flangerPhase_ = 0;
    // Tape.
    std::array<float*, 2> tapeLine_{};
    uint32_t tapeMask_ = 0, tapePos_ = 0;
    std::array<double, 2> tapeLp_{}, tapeDcIn_{}, tapeDcOut_{};
    double wowPhase_ = 0, flutterPhase_ = 0;
    // Chorus: the phases of the slow and fast wobbles of its lines.
    std::array<float*, 2> chorusLine_{};
    uint32_t chorusMask_ = 0, chorusPos_ = 0;
    std::array<double, 6> chorusPhase_{};
    // Reverb.
    std::array<std::array<Comb, 8>, 2> comb_;
    std::array<std::array<Allpass, 4>, 2> all_;
    // The lines of the kLentBlocks (OA15): lines_[i] at lineSize_[i] floats, in own_ or lent (borrows_), nullptr none.
    bool borrows_ = false;
    std::vector<float> own_;
    std::array<float*, 4> lines_{};
    std::array<size_t, 4> lineSize_{};
    // Compressor.
    double grDb_ = 0, grPeak_ = 0;
    // Drive.
    DriveType driveType_ = DriveType::Off;
    std::array<double, 2> driveLp_{}, driveDcIn_{}, driveDcOut_{};
    // The blocks of the tracks added: Gate gain (dB), EQ biquad states, Crusher hold, the lent Delay lines,
    // the Haas line; then the Compressor's key and the meters' peaks.
    double gateDb_ = -kFxGateRangeMax;
    double gatePowDb_ = 0, gatePow_ = 1;  // the last gain worked out: 10^(gatePowDb_ / 20) (O2)
    // The filter's last coefficients and their inputs (O3); m NaN: none yet.
    struct FilterCoefs {
        double m = std::numeric_limits<double>::quiet_NaN(), base = 0, top = 0, k1 = 0;
        Coef c1, c2;
        double delay = 1;
        double rate = 0;
    };
    FilterCoefs filterCoefs_;
    std::array<std::array<std::array<double, 2>, 3>, 2> eqState_{};
    std::array<double, 2> crushHeld_{};
    double crushPhase_ = 0;
    float *delayL_ = nullptr, *delayR_ = nullptr;
    uint32_t delayMask_ = 0, delayPos_ = 0;
    double delayTime_ = -1;
    std::array<double, 2> delayLp_{};
    std::vector<float> haasLine_;
    uint32_t haasMask_ = 0, haasPos_ = 0;
    const float* key_ = nullptr;
    float inPeak_ = 0, outPeak_ = 0;
};

// lentIndex numbers kLentBlocks in their order, and no other block (review 27/11/2026, OP12).
static_assert(FxChain::lentIndex(FxChain::kLentBlocks[0]) == 0 && FxChain::lentIndex(FxChain::kLentBlocks[1]) == 1 &&
              FxChain::lentIndex(FxChain::kLentBlocks[2]) == 2 && FxChain::lentIndex(FxChain::kLentBlocks[3]) == 3 &&
              FxChain::lentIndex(int(FxBlock::Phaser)) < 0 && FxChain::lentIndex(int(FxBlock::Comp)) < 0);

}  // namespace stym::ymengine::detail
