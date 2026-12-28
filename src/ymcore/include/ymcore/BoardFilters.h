// STYM2149 — ymcore: analogue filters of the board (ST and STE output chains, §3.2)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Component values taken from Hatari (sound.c and dmaSnd.c, analyses by David Savinkoff): **TO CONFIRM**
// on hardware (no recording of a real ST). Only the values are reused, not the code (GPL).
#pragma once
#include <cstdint>

namespace stym::ymcore {

// Analogue chain after the chip. The monitor has no source with figures: not offered.
enum class BoardChain : uint8_t {
    Raw,  // chip output, no board filter. Default.
    ST,   // STF: capacitor C10 (asymmetric low-pass) then output coupling (high-pass)
    STE,  // STE: no C10; output coupling then LMC1992 bass and treble settings
};

// Component values of the chain, turned into filters by ChipRenderer::prepare and TickStreamOutput::prepare.
struct BoardConfig {
    BoardChain chain = BoardChain::Raw;
    // ST: C10 = 0.1 µF charged through the YM output (206.865 Ω, rising) and discharged through the network
    // R8 // R9 // R10 // R12 × hFE (759.1 Ω, falling): cut-offs 7 693.7 Hz and 2 096.6 Hz (Hatari, sound.c).
    double c10Farad = 0.1e-6;
    double pullUpOhm = 206.865;
    double pullDownOhm = 759.1;
    // ST and STE: first-order high-pass of the output coupling, 0 = none (Hatari, Subsonic_IIR_HPF).
    double highPassHz = 13.7;
    // STE: first-order shelves of the LMC1992, -12 to +12 dB in 2 dB steps, 0 = flat (Hatari, dmaSnd.c:
    // 8.2 nF capacitors, turnover points 118.276 Hz and 8 438.756 Hz).
    int bassDb = 0;
    int trebleDb = 0;
    double bassHz = 118.276;
    double trebleHz = 8438.756;
    // STE: the second op-amp stage after the DMA filter (520STE Field Service Manual, schematic: U507D/U507C of an
    // LF347, R502 10 kΩ ∥ C506 1 nF), where the YM is summed in through 1.8 kΩ (R507/R518): a real pole at
    // 1/(2π·10 kΩ·1 nF) on the YM and on the DMA sound, with the STE chain only. 0 = none.
    double mixPoleHz = 15915.494;
};

// Glide of the LMC1992 shelves when the bass or treble changes during playback: a setting from 0 (at
// once, as on the STE: Indus, 07/11/2026) to kToneGlideMsMax ms; about 10 ms is enough for a jump of 24 dB not to
// click (tests/unit/test_board.cpp "glide").
inline constexpr int kToneGlideMsMax = 100;

// LMC1992 gain brought to the chip's grid: clamped to ±12 dB, then 2 dB steps towards zero (3 → 2, −3 → −2).
int lmc1992Step(int db) noexcept;

// First-order RC low-pass whose resistance depends on the direction: rising when the input exceeds the output
// (the YM charges C10), falling otherwise. The input is constant during an internal step: the update
// y ← x + (y − x) · e^(−T/RC) is exact, and the direction does not change during the step.
class AsymmetricRc {
public:
    // tickHz: rate of the process() calls (the internal step, clk / 8). A zero resistance or capacitance gives no
    // filtering.
    void prepare(double tickHz, double rUpOhm, double rDownOhm, double farad) noexcept;
    void reset() noexcept { y_ = 0; }
    double state() const noexcept { return y_; }
    void setState(double y) noexcept { y_ = y; }
    double process(double x) noexcept {
        y_ = x + (y_ - x) * (x >= y_ ? aUp_ : aDown_);
        return y_;
    }
    double coefficientUp() const noexcept { return aUp_; }
    double coefficientDown() const noexcept { return aDown_; }

private:
    double aUp_ = 0, aDown_ = 0, y_ = 0;  // e^(−T/RC) for each direction; y_: last output
};

// First-order filter y = b0·x + b1·x₁ − a1·y₁, obtained from an analogue prototype by bilinear transform,
// characteristic frequency preserved (pre-warping). Frequencies fc and fs in Hz; the default object is the identity.
class FirstOrder {
public:
    // High-pass s / (s + ωc). fc ≤ 0: identity.
    static FirstOrder highPass(double fc, double fs) noexcept;
    // Low-pass ωc / (s + ωc), a real pole. fc ≤ 0 or ≥ 0.45 × fs: identity (the pole above what the host rate carries).
    static FirstOrder lowPass(double fc, double fs) noexcept;
    // First-order shelves of Zölzer (DAFX, Wiley, 2002), as in Hatari: boost
    // H = 1 + (G − 1)·ωc/(s + ωc) (bass) or 1 + (G − 1)·s/(s + ωc) (treble); cut by the inverse of the
    // boost of gain 1/G. fc is brought below 0.45 × fs.
    static FirstOrder lowShelf(double gainDb, double fc, double fs) noexcept;
    static FirstOrder highShelf(double gainDb, double fc, double fs) noexcept;

    void reset() noexcept { x1_ = y1_ = 0; }
    // New coefficients, state kept (setting changed during playback): at once, or over `samples` calls of process()
    // (glide, the coefficients go from the current ones to those of `o` along a smoothstep, 3t² − 2t³, which
    // starts and ends without a bend; a first-order filter whose pole stays inside the unit circle at both ends stays
    // stable on the way).
    void retune(const FirstOrder& o) noexcept {
        b0_ = o.b0_;
        b1_ = o.b1_;
        a1_ = o.a1_;
        left_ = 0;
    }
    void glide(const FirstOrder& o, uint32_t samples) noexcept {
        if (samples == 0) {
            retune(o);
            return;
        }
        from_[0] = b0_;
        from_[1] = b1_;
        from_[2] = a1_;
        delta_[0] = o.b0_ - b0_;
        delta_[1] = o.b1_ - b1_;
        delta_[2] = o.a1_ - a1_;
        inv_ = 1.0 / double(samples);
        left_ = samples;
    }
    bool gliding() const noexcept { return left_ != 0; }
    double process(double x) noexcept {
        if (left_ != 0) advanceGlide();
        const double y = b0_ * x + b1_ * x1_ - a1_ * y1_;
        x1_ = x;
        y1_ = y;
        return y;
    }
    bool identity() const noexcept { return b0_ == 1 && b1_ == 0 && a1_ == 0; }
    double b0() const noexcept { return b0_; }
    double b1() const noexcept { return b1_; }
    double a1() const noexcept { return a1_; }

private:
    void advanceGlide() noexcept {
        --left_;
        const double t = 1.0 - double(left_) * inv_, w = t * t * (3.0 - 2.0 * t);
        b0_ = from_[0] + delta_[0] * w;
        b1_ = from_[1] + delta_[1] * w;
        a1_ = from_[2] + delta_[2] * w;
        if (left_ == 0) {  // exactly the new coefficients
            b0_ = from_[0] + delta_[0];
            b1_ = from_[1] + delta_[1];
            a1_ = from_[2] + delta_[2];
        }
    }

    double b0_ = 1, b1_ = 0, a1_ = 0;
    double x1_ = 0, y1_ = 0;
    double from_[3] = {1, 0, 0}, delta_[3] = {0, 0, 0}, inv_ = 0;
    uint32_t left_ = 0;  // samples of glide left
};

// Second-order low-pass section y = b0·x + b1·x₁ + b2·x₂ − a1·y₁ − a2·y₂, from the analogue 1 / (s² + s·ωc/Q + ωc²)
// by bilinear transform with pre-warping; the default object is the identity.
class Biquad {
public:
    // fc ≥ 0.45 × fs (or ≤ 0): the identity, the filter above what the host rate carries.
    static Biquad lowPass(double fc, double q, double fs) noexcept;
    void reset() noexcept { x1_ = x2_ = y1_ = y2_ = 0; }
    double process(double x) noexcept {
        const double y = b0_ * x + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
        x2_ = x1_;
        x1_ = x;
        y2_ = y1_;
        y1_ = y;
        return y;
    }
    // New coefficients, the state kept.
    void retune(const Biquad& o) noexcept {
        b0_ = o.b0_, b1_ = o.b1_, b2_ = o.b2_, a1_ = o.a1_, a2_ = o.a2_;
    }

private:
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
    double x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
};

// The low-pass filters of the STE DMA sound before the YM is summed in (Atari 520STE Field Service Manual,
// 2.10 "STE digitized sound", parts list and schematic): four poles "switched" at 40 % of the sample frequency, a
// National MF4-100 (U505/U506: fourth-order Butterworth, cut-off = its clock / 100, the clock FCLK coming from the
// DMA sound chip; the 40 % is the manual's), then the first of the two "16 kHz" poles: an LF347 stage (U507A/U507B),
// a real pole, not a Butterworth pair. Its parts as drawn (R501 100 kΩ ∥ C505 1 nF) give 1.6 kHz, not 16 kHz: taken
// at 16 kHz like the second stage, À CONFIRMER on a board. The second pole is BoardConfig::mixPoleHz, on the YM too.
// At the host rate, without allocation.
class SteDmaFilter {
public:
    static constexpr double kSwitchedRatio = 0.40, kFixedHz = 15915.494;
    void prepare(double hostRate) noexcept;
    // Sample frequency of the DMA sound now playing, in Hz: the switched filter follows it (its state kept).
    void setRate(double sampleHz) noexcept;
    double rate() const noexcept { return rate_; }
    void reset() noexcept {
        for (Biquad& b : stage_) b.reset();
        pole_.reset();
    }
    double process(double x) noexcept { return pole_.process(stage_[1].process(stage_[0].process(x))); }

private:
    double fs_ = 48000, rate_ = 0;
    Biquad stage_[2];  // the switched filter in two sections
    FirstOrder pole_;  // the first op-amp stage
};

}  // namespace stym::ymcore
