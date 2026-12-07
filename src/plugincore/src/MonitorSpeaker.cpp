// STYM2149 — plugincore: the sound of an Atari monitor's speaker
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of MonitorSpeaker.h: the voicings of the monitor models, the RBJ biquad design and the per-sample
// chain. process() runs on the audio thread.
#include "plugincore/MonitorSpeaker.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace stym::plugin {

namespace {

// Estimates, to be measured against recordings of the monitors.
// Columns: high-pass Hz and Q, peak Hz, Q and dB, low-pass Hz and Q, clip level (1 = full scale).
constexpr std::array<MonitorSpeaker::Voicing, MonitorSpeaker::kModels> kVoicings = {{
    {20, 0.707, 1000, 1, 0, 20000, 0.707, 1},  // Direct: not used
    {260, 1.1, 1000, 1.4, 6, 4500, 0.8, 0.45},  // 12-inch: small cabinet, early saturation
    {180, 0.9, 1400, 1.2, 4, 6000, 0.75, 0.6},  // 14-inch: larger speaker
}};

// Coefficients of the RBJ cookbook, normalised by a0.
void set(auto& f, double b0, double b1, double b2, double a0, double a1, double a2) noexcept {
    f.b0 = b0 / a0;
    f.b1 = b1 / a0;
    f.b2 = b2 / a0;
    f.a1 = a1 / a0;
    f.a2 = a2 / a0;
}

}  // namespace

const MonitorSpeaker::Voicing& MonitorSpeaker::voicing(Model m) noexcept {
    return kVoicings[size_t(std::clamp(int(m), 0, int(kModels) - 1))];
}

double MonitorSpeaker::Chain::run(double x) noexcept {
    const double y = lp.run(peak.run(hp.run(x)));
    return clip * std::tanh(y / clip);
}

// Designs the three biquads of each model for the rate (RBJ cookbook high-pass, peaking EQ and low-pass); frequencies
// are kept below 0.45 × rate so that a model stays stable at 8 kHz.
void MonitorSpeaker::prepare(uint32_t sampleRate) noexcept {
    rate_ = std::max<uint32_t>(8000, sampleRate);
    const double nyq = 0.45 * double(rate_);
    for (int m = 1; m < kModels; ++m) {
        const Voicing& v = kVoicings[size_t(m)];
        Chain& c = chains_[size_t(m)];
        const auto w = [&](double hz) { return 2 * std::numbers::pi * std::min(hz, nyq) / double(rate_); };
        {
            const double w0 = w(v.highPassHz), cs = std::cos(w0), al = std::sin(w0) / (2 * v.highPassQ);
            set(c.hp, (1 + cs) / 2, -(1 + cs), (1 + cs) / 2, 1 + al, -2 * cs, 1 - al);
        }
        {
            const double w0 = w(v.peakHz), cs = std::cos(w0), al = std::sin(w0) / (2 * v.peakQ);
            const double a = std::pow(10.0, v.peakDb / 40);
            set(c.peak, 1 + al * a, -2 * cs, 1 - al * a, 1 + al / a, -2 * cs, 1 - al / a);
        }
        {
            const double w0 = w(v.lowPassHz), cs = std::cos(w0), al = std::sin(w0) / (2 * v.lowPassQ);
            set(c.lp, (1 - cs) / 2, 1 - cs, (1 - cs) / 2, 1 + al, -2 * cs, 1 - al);
        }
        c.clip = v.clip;
        c.reset();
    }
}

double MonitorSpeaker::sample(int m, double x) noexcept { return m == kDirect ? x : chains_[size_t(m)].run(x); }

void MonitorSpeaker::process(Model m, float* left, float* right, uint32_t n) noexcept {
    m = Model(std::clamp(int(m), 0, int(kModels) - 1));
    if (!left || n == 0) return;
    if (m == kDirect && now_ == kDirect) return;  // nothing to do: the signal passes unchanged
    const Model was = now_;
    if (m != was && m != kDirect) chains_[size_t(m)].reset();  // starts from rest, faded in
    if (right == left) right = nullptr;
    for (uint32_t i = 0; i < n; ++i) {
        // The speaker is mono: one cone for both channels; Direct keeps the stereo.
        const double mono = right ? 0.5 * (double(left[i]) + double(right[i])) : double(left[i]);
        const double y = sample(m, mono);
        if (m == was) {
            left[i] = float(y);
            if (right) right[i] = float(y);
            continue;
        }
        const double g = double(i + 1) / double(n);  // model change: linear cross-fade over the block
        const double ol = was == kDirect ? double(left[i]) : sample(was, mono);
        const double orr = was == kDirect ? (right ? double(right[i]) : ol) : ol;
        const double nl = m == kDirect ? double(left[i]) : y;
        const double nr = m == kDirect ? (right ? double(right[i]) : nl) : y;
        left[i] = float(ol + (nl - ol) * g);
        if (right) right[i] = float(orr + (nr - orr) * g);
    }
    now_ = m;
}

}  // namespace stym::plugin
