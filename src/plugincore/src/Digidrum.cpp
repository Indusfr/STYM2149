// STYM2149 — plugincore: Digidrum sample from a decoded audio file, Digidrum editor
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Digidrum.h: loading an audio file into 4-bit Digidrum values and an 8-bit source, the Linear and YM
// levels conversions, the editor's tools, and the WAV writer of a sample.
#include "plugincore/Digidrum.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

#include "ymcore/Ym2149.h"

namespace stym::plugin {

namespace {

// Values of `channel` resampled to `rateHz`: floor(size × ratio), the whole file (the 3 s of the prototype lifted,
// the memory of the Atari limiting the samples).
size_t resampledSize(std::span<const float> channel, double sampleRate, double rateHz) noexcept {
    if (channel.empty() || !(sampleRate > 0) || !(rateHz > 0) || !std::isfinite(rateHz / sampleRate)) return 0;
    return size_t(std::floor(double(channel.size()) * (rateHz / sampleRate)));
}

// Linear resampling of the prototype at rate `rateHz`; `put(i, v)` receives each value. The output has
// resampledSize values, and a value that is not finite counts as 0.
template <class Put>
size_t resample(std::span<const float> channel, double sampleRate, double rateHz, Put put) {
    const size_t n = resampledSize(channel, sampleRate, rateHz);
    const double ratio = rateHz / sampleRate;
    auto at = [&](size_t i) {
        const float v = i < channel.size() ? channel[i] : 0.0f;
        return std::isfinite(v) ? double(v) : 0.0;
    };
    for (size_t i = 0; i < n; ++i) {
        const double x = double(i) / ratio;
        const auto i0 = size_t(x);
        const double fr = x - double(i0);
        put(i, at(i0) * (1 - fr) + at(i0 + 1) * fr);
    }
    return n;
}

// Math.round (half up), as in the prototype.
int8_t toByte(double v) noexcept { return int8_t(std::clamp(std::floor(v * 127 + 0.5), -128.0, 127.0)); }

// Output of a single channel at volume n (level 2n + 1 of the measured mixing table), from 0 (n = 0) to 1 (n = 15).
const std::array<double, 16>& ymLevels() noexcept {
    static const std::array<double, 16> table = [] {
        std::array<double, 16> t{};
        const double lo = ymcore::tables::kMixTable[1], hi = ymcore::tables::kMixTable[31];
        for (int n = 0; n < 16; ++n) t[size_t(n)] = (ymcore::tables::kMixTable[2 * n + 1] - lo) / (hi - lo);
        return t;
    }();
    return table;
}

}  // namespace

std::string_view digiStereoName(DigiStereo s) noexcept {
    return s == DigiStereo::Left ? "left" : s == DigiStereo::Right ? "right" : "mix";
}

DigiStereo digiStereoOf(std::string_view name) noexcept {
    return name == "left" ? DigiStereo::Left : name == "right" ? DigiStereo::Right : DigiStereo::Mix;
}

std::vector<float> digidrumChannel(std::span<const float> left, std::span<const float> right, DigiStereo s) {
    if (right.empty() || s == DigiStereo::Left) return {left.begin(), left.end()};
    if (s == DigiStereo::Right) return {right.begin(), right.end()};
    std::vector<float> out(std::min(left.size(), right.size()));
    for (size_t i = 0; i < out.size(); ++i) out[i] = (left[i] + right[i]) * 0.5f;
    return out;
}

std::vector<uint8_t> toDigidrum(std::span<const float> channel, double sampleRate, double rateHz) {
    std::vector<uint8_t> out(resampledSize(channel, sampleRate, rateHz));
    resample(channel, sampleRate, rateHz, [&](size_t i, double v) {
        out[i] = uint8_t(std::clamp(std::floor(v * 7.5 + 7.5 + 0.5), 0.0, 15.0));  // Math.round: half up
    });
    return out;
}

std::vector<int8_t> toDigidrumSource(std::span<const float> channel, double sampleRate, double rateHz) {
    std::vector<int8_t> out(resampledSize(channel, sampleRate, rateHz));
    resample(channel, sampleRate, rateHz, [&](size_t i, double v) { out[i] = toByte(v); });
    return out;
}

uint8_t digidrumNibble(int8_t source, DigiConvert mode) noexcept {
    // -128 counts as -127, so that v stays within -1..1.
    const double v = std::max(-1.0, source / 127.0);
    if (mode == DigiConvert::Linear) return uint8_t(std::clamp(std::floor(v * 7.5 + 7.5 + 0.5), 0.0, 15.0));
    // The source mapped to 0..1, like the levels; on a tie, the lower level wins.
    const auto& lv = ymLevels();
    const double target = (v + 1) / 2;
    int best = 0;
    for (int n = 1; n < 16; ++n)
        if (std::abs(lv[size_t(n)] - target) < std::abs(lv[size_t(best)] - target)) best = n;
    return uint8_t(best);
}

std::vector<uint8_t> digidrumNibbles(std::span<const int8_t> source, DigiConvert mode) {
    std::vector<uint8_t> out(source.size());
    for (size_t i = 0; i < source.size(); ++i) out[i] = digidrumNibble(source[i], mode);
    return out;
}

std::vector<int8_t> digidrumSourceOf(std::span<const uint8_t> nibbles) {
    std::vector<int8_t> out(nibbles.size());
    for (size_t i = 0; i < nibbles.size(); ++i) out[i] = toByte((std::min<int>(nibbles[i], 15) - 7.5) / 7.5);
    return out;
}

std::vector<int8_t> digidrumSourceOfLevels(std::span<const uint8_t> nibbles) {
    static const std::array<int8_t, 16> table = [] {
        std::array<int8_t, 16> t{};
        const auto& lv = ymLevels();
        for (int n = 0; n < 16; ++n) {
            const double want = lv[size_t(n)] * 2 - 1;  // the level placed on -1..1, as the conversion does
            int best = -128;
            for (int b = -128; b <= 127; ++b) {
                if (digidrumNibble(int8_t(b), DigiConvert::YmLevels) != n) continue;
                if (digidrumNibble(int8_t(best), DigiConvert::YmLevels) != n ||
                    std::abs(b / 127.0 - want) < std::abs(best / 127.0 - want))
                    best = b;
            }
            t[size_t(n)] = int8_t(best);
        }
        return t;
    }();
    std::vector<int8_t> out(nibbles.size());
    for (size_t i = 0; i < nibbles.size(); ++i) out[i] = table[std::min<size_t>(nibbles[i], 15)];
    return out;
}

void digiNormalize(std::vector<int8_t>& s) noexcept {
    int peak = 0;
    for (int8_t b : s) peak = std::max(peak, std::abs(int(b)));
    if (peak == 0) return;
    const double g = 127.0 / peak;
    for (int8_t& b : s) b = int8_t(std::clamp(std::floor(b * g + 0.5), -128.0, 127.0));
}

void digiReverse(std::vector<int8_t>& s) noexcept { std::reverse(s.begin(), s.end()); }

ymengine::DigidrumSlot digidrumEngineSlot(const DigidrumSlotState& s) noexcept {
    ymengine::DigidrumSlot p = s.play;
    p.rest = digidrumNibble(0, s.convert);
    return p;
}

// The gain goes from 1 on the first sample down to 1/n on the last one.
void digiFadeOut(std::vector<int8_t>& s) noexcept {
    const size_t n = s.size();
    for (size_t i = 0; i < n; ++i) s[i] = int8_t(std::floor(s[i] * double(n - i) / double(n) + 0.5));
}

// ------------------------------------------------------------------------------------------- more tools

void digiFadeIn(std::vector<int8_t>& s) noexcept {
    const size_t n = s.size();
    for (size_t i = 0; i < n; ++i) s[i] = int8_t(std::floor(s[i] * double(i + 1) / double(n) + 0.5));
}

namespace {

int8_t byteOf(double v) noexcept { return int8_t(std::clamp(std::lround(v), -128L, 127L)); }

// Two RBJ biquads of Q 0.707 in a row, low-pass or high-pass, over the source.
void biquad2(std::vector<int8_t>& s, double rateHz, double cutHz, bool high) {
    if (s.empty() || rateHz <= 0) return;
    const double fc = std::clamp(cutHz, 10.0, rateHz * 0.45);
    const double w = 2 * 3.14159265358979323846 * fc / rateHz, cw = std::cos(w), alpha = std::sin(w) / (2 * 0.7071);
    const double a0 = 1 + alpha;
    const double b0 = (high ? (1 + cw) / 2 : (1 - cw) / 2) / a0, b1 = (high ? -(1 + cw) : 1 - cw) / a0, b2 = b0;
    const double a1 = -2 * cw / a0, a2 = (1 - alpha) / a0;
    std::vector<double> x(s.begin(), s.end());
    for (int pass = 0; pass < 2; ++pass) {
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (double& v : x) {
            const double y = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1;
            x1 = v;
            y2 = y1;
            y1 = y;
            v = y;
        }
    }
    for (size_t i = 0; i < s.size(); ++i) s[i] = byteOf(x[i]);
}

int peakOf(std::span<const int8_t> s) noexcept {
    int p = 0;
    for (int8_t v : s) p = std::max(p, std::abs(int(v)));
    return p;
}

}  // namespace

void digiLowPass(std::vector<int8_t>& s, double rateHz, double cutHz) { biquad2(s, rateHz, cutHz, false); }
void digiHighPass(std::vector<int8_t>& s, double rateHz, double cutHz) { biquad2(s, rateHz, cutHz, true); }

void digiCompress(std::vector<int8_t>& s, double rateHz) {
    const int peak = peakOf(s);
    if (peak == 0) return;
    const double thr = peak / 2.0, ratio = 3, release = std::exp(-1 / (0.05 * std::max(rateHz, 1.0)));
    std::vector<double> y(s.size());
    double env = 0, top = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const double a = std::abs(double(s[i]));
        env = std::max(a, env * release);
        const double g = env > thr ? (thr + (env - thr) / ratio) / env : 1;
        y[i] = s[i] * g;
        top = std::max(top, std::abs(y[i]));
    }
    const double makeup = top > 0 ? peak / top : 1;  // the peak given back
    for (size_t i = 0; i < s.size(); ++i) s[i] = byteOf(y[i] * makeup);
}

void digiDither(std::vector<int8_t>& s, uint32_t seed) noexcept {
    constexpr double kStep = 127 / 7.5;  // one 4-bit step in source units
    uint32_t r = seed ? seed : 1;
    auto next = [&r] {
        r = r * 1664525u + 1013904223u;
        return double(r >> 8) / double(1u << 24);
    };
    for (int8_t& v : s) v = byteOf(v + (next() - next()) * kStep);
}

ymengine::SampleSpan digiSoundSpan(std::span<const int8_t> s, int threshold) noexcept {
    size_t a = 0, b = s.size();
    while (a < b && std::abs(int(s[a])) <= threshold) ++a;
    while (b > a && std::abs(int(s[b - 1])) <= threshold) --b;
    if (a == b) return {0, 0};
    return {uint32_t(a), uint32_t(b)};
}

uint32_t digiZeroCrossing(std::span<const int8_t> s, uint32_t at, uint32_t radius) noexcept {
    const auto n = int64_t(s.size());
    if (n == 0) return at;
    auto crosses = [&](int64_t i) {
        if (i < 0 || i >= n) return false;
        if (s[size_t(i)] == 0) return true;
        return i > 0 && (s[size_t(i - 1)] < 0) != (s[size_t(i)] < 0);
    };
    for (int64_t d = 0; d <= int64_t(radius); ++d) {
        if (crosses(int64_t(at) - d)) return uint32_t(int64_t(at) - d);
        if (crosses(int64_t(at) + d)) return uint32_t(int64_t(at) + d);
    }
    return at;
}

std::vector<int8_t> digidrumSourceOf(std::span<const uint8_t> nibbles, DigiConvert mode) {
    return mode == DigiConvert::YmLevels ? digidrumSourceOfLevels(nibbles) : digidrumSourceOf(nibbles);
}

double digiAdvisedRate(std::span<const int8_t> s, double rateHz, DigiConvert mode) {
    const double lo = ymengine::kDigidrumRateMin;
    if (s.empty() || rateHz <= lo) return std::clamp(rateHz, lo, ymengine::kDigidrumRateMax);
    double energy = 0;
    for (int8_t v : s) energy += double(v) * v;
    if (energy == 0) return std::max(lo, std::floor(rateHz / 100) * 100);
    // What the 4-bit conversion loses, as a 4-bit value read back as a source byte (the steps of 127 / 7.5).
    const std::vector<uint8_t> n = digidrumNibbles(s, mode);
    const std::vector<int8_t> back = digidrumSourceOf(n, mode);
    double loss4 = 0;
    for (size_t i = 0; i < s.size(); ++i) loss4 += double(s[i] - back[i]) * (s[i] - back[i]);
    const double allowed = std::max(loss4, energy * 1e-4);
    // Candidate rates from the lowest up: the first whose low-pass at its half loses no more than the conversion.
    const std::vector<int8_t> src(s.begin(), s.end());
    for (double r = lo; r < rateHz; r = std::round(r * 1.1 / 100) * 100) {
        std::vector<int8_t> f = src;
        biquad2(f, rateHz, r / 2, false);
        double loss = 0;
        for (size_t i = 0; i < f.size(); ++i) loss += double(f[i] - src[i]) * (f[i] - src[i]);
        if (loss <= allowed) return r;
    }
    return std::max(lo, std::floor(rateHz / 100) * 100);
}

std::string digiWav(std::span<const int8_t> s, double rateHz, int channels) {
    const auto rate = uint32_t(std::clamp(std::lround(rateHz), 1L, 1000000L));
    const uint16_t ch = channels == 2 ? 2 : 1;
    auto n = uint32_t(std::min<size_t>(s.size(), 0x7fffff00u));
    n -= n % ch;  // whole frames
    std::string w;
    auto u32 = [&w](uint32_t v) {
        for (int k = 0; k < 4; ++k) w += char((v >> (8 * k)) & 0xff);
    };
    auto u16 = [&w](uint16_t v) {
        w += char(v & 0xff);
        w += char(v >> 8);
    };
    w += "RIFF";
    u32(36 + n + (n & 1));
    w += "WAVEfmt ";
    u32(16);
    u16(1);  // PCM
    u16(ch);  // mono or stereo, left first
    u32(rate);
    u32(rate * ch);  // bytes per second
    u16(ch);         // block
    u16(8);     // bits
    w += "data";
    u32(n);
    for (uint32_t i = 0; i < n; ++i) w += char(uint8_t(int(s[i]) + 128));
    if (n & 1) w += char(0);
    return w;
}

std::string cleanDigidrumName(std::string_view name) {
    std::string out;
    for (char c : name)
        if (c >= 0x20 && c <= 0x7e) out += c;
    const size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    // Edge spaces removed, cut to 16 characters, then the spaces the cut may leave at the end removed.
    out = out.substr(a, std::min(out.find_last_not_of(' ') - a + 1, kDigidrumNameMax));
    return out.substr(0, out.find_last_not_of(' ') + 1);
}

}  // namespace stym::plugin
