// STYM2149 — plugincore: the editing of a sample by the SAMPLE EDITOR
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "plugincore/SampleEdit.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "plugincore/Digidrum.h"
#include "ymio/ByteSink.h"
#include "ymio/Flac.h"
#include "ymio/Mp3.h"

namespace stym::plugin {

namespace {

size_t chans(const SampleBuf& s) noexcept { return s.channels < 2 ? 1 : 2; }
int8_t byteOf(double v) noexcept { return int8_t(std::clamp(std::lround(v), -128L, 127L)); }

// Channel `c` of frames r, as their own sample, and back.
std::vector<int8_t> channelOf(const SampleBuf& s, FrameRange r, size_t c) {
    const size_t n = chans(s);
    std::vector<int8_t> v(r.size());
    for (uint32_t i = 0; i < r.size(); ++i) v[i] = s.bytes[(r.a + i) * n + c];
    return v;
}
void putChannel(SampleBuf& s, FrameRange r, size_t c, const std::vector<int8_t>& v) noexcept {
    const size_t n = chans(s);
    for (uint32_t i = 0; i < r.size() && i < v.size(); ++i) s.bytes[(r.a + i) * n + c] = v[i];
}

}  // namespace

FrameRange clampRange(const SampleBuf& s, uint32_t a, uint32_t b) noexcept {
    if (a > b) std::swap(a, b);
    const uint32_t n = s.frames();
    return {std::min(a, n), std::min(b, n)};
}

SampleBuf copyFrames(const SampleBuf& s, FrameRange r) {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    SampleBuf c;
    c.channels = int(n);
    c.bytes.assign(s.bytes.begin() + std::ptrdiff_t(r.a * n), s.bytes.begin() + std::ptrdiff_t(r.b * n));
    return c;
}

void deleteFrames(SampleBuf& s, FrameRange r) {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    s.bytes.erase(s.bytes.begin() + std::ptrdiff_t(r.a * n), s.bytes.begin() + std::ptrdiff_t(r.b * n));
}

void trimFrames(SampleBuf& s, FrameRange r) {
    r = clampRange(s, r.a, r.b);
    s = copyFrames(s, r);
}

void silenceFrames(SampleBuf& s, FrameRange r) noexcept {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    std::fill(s.bytes.begin() + std::ptrdiff_t(r.a * n), s.bytes.begin() + std::ptrdiff_t(r.b * n), int8_t(0));
}

void insertSilence(SampleBuf& s, uint32_t at, uint32_t frames) {
    at = std::min(at, s.frames());
    const size_t n = chans(s);
    s.bytes.insert(s.bytes.begin() + std::ptrdiff_t(at * n), size_t(frames) * n, int8_t(0));
}

void pasteFrames(SampleBuf& s, FrameRange r, const SampleBuf& clip) {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s), cn = chans(clip);
    std::vector<int8_t> in;
    in.reserve(clip.frames() * n);
    for (uint32_t f = 0; f < clip.frames(); ++f) {
        if (n == cn) {
            for (size_t c = 0; c < n; ++c) in.push_back(clip.bytes[f * cn + c]);
        } else if (n == 2) {  // mono into stereo: both sides
            in.push_back(clip.bytes[f]);
            in.push_back(clip.bytes[f]);
        } else {  // stereo into mono: mixed
            in.push_back(byteOf((clip.bytes[2 * f] + clip.bytes[2 * f + 1]) / 2.0));
        }
    }
    deleteFrames(s, r);
    s.bytes.insert(s.bytes.begin() + std::ptrdiff_t(r.a * n), in.begin(), in.end());
}

void normalizeFrames(SampleBuf& s, FrameRange r) noexcept {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    int peak = 0;
    for (size_t i = r.a * n; i < r.b * n; ++i) peak = std::max(peak, std::abs(int(s.bytes[i])));
    if (peak == 0) return;
    const double g = 127.0 / peak;
    for (size_t i = r.a * n; i < r.b * n; ++i) s.bytes[i] = byteOf(s.bytes[i] * g);
}

void gainFrames(SampleBuf& s, FrameRange r, double db) noexcept {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    const double g = std::pow(10.0, db / 20);
    for (size_t i = r.a * n; i < r.b * n; ++i) s.bytes[i] = byteOf(s.bytes[i] * g);
}

void fadeFrames(SampleBuf& s, FrameRange r, bool in, FadeShape shape) noexcept {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    const uint32_t len = r.size();
    if (len == 0) return;
    for (uint32_t i = 0; i < len; ++i) {
        // 0 to 1 over the range: the last frame of a fade in at full level, the first of a fade out too.
        const double t = len > 1 ? double(i) / double(len - 1) : 1.0;
        double g = in ? t : 1 - t;
        if (shape == FadeShape::Curve) g = std::sin(g * std::numbers::pi / 2);
        for (size_t c = 0; c < n; ++c) {
            int8_t& b = s.bytes[(r.a + i) * n + c];
            b = byteOf(b * g);
        }
    }
}

void reverseFrames(SampleBuf& s, FrameRange r) noexcept {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    for (uint32_t i = r.a, j = r.b; i + 1 < j; ++i, --j)
        for (size_t c = 0; c < n; ++c) std::swap(s.bytes[i * n + c], s.bytes[(j - 1) * n + c]);
}

void removeDc(SampleBuf& s, FrameRange r) noexcept {
    r = clampRange(s, r.a, r.b);
    if (r.size() == 0) return;
    const size_t n = chans(s);
    for (size_t c = 0; c < n; ++c) {
        double sum = 0;
        for (uint32_t f = r.a; f < r.b; ++f) sum += s.bytes[f * n + c];
        const double mean = sum / r.size();
        for (uint32_t f = r.a; f < r.b; ++f) s.bytes[f * n + c] = byteOf(s.bytes[f * n + c] - mean);
    }
}

void filterFrames(SampleBuf& s, FrameRange r, double rateHz, double cutHz, bool highPass) {
    r = clampRange(s, r.a, r.b);
    for (size_t c = 0; c < chans(s); ++c) {
        std::vector<int8_t> v = channelOf(s, r, c);
        highPass ? digiHighPass(v, rateHz, cutHz) : digiLowPass(v, rateHz, cutHz);
        putChannel(s, r, c, v);
    }
}

void resampleBuf(SampleBuf& s, double fromHz, double toHz) {
    if (!(fromHz > 0) || !(toHz > 0) || fromHz == toHz || s.bytes.empty()) return;
    const size_t n = chans(s);
    const uint32_t frames = s.frames();
    const auto out = uint32_t(std::max(1.0, std::round(frames * toHz / fromHz)));
    std::vector<int8_t> b(size_t(out) * n);
    const double step = fromHz / toHz;
    for (uint32_t i = 0; i < out; ++i) {
        const double x = i * step;
        const auto k = uint32_t(x);
        const double t = x - k;
        for (size_t c = 0; c < n; ++c) {
            const double a = k < frames ? s.bytes[k * n + c] : 0;
            const double z = k + 1 < frames ? s.bytes[(k + 1) * n + c] : 0;
            b[i * n + c] = byteOf(a + (z - a) * t);
        }
    }
    s.bytes = std::move(b);
}

void drawFrame(SampleBuf& s, uint32_t f, int ch, int v) noexcept {
    if (f >= s.frames()) return;
    const size_t n = chans(s);
    for (size_t c = 0; c < n; ++c)
        if (ch < 0 || size_t(ch) == c) s.bytes[f * n + c] = int8_t(std::clamp(v, -128, 127));
}

void drawLine(SampleBuf& s, uint32_t f0, int v0, uint32_t f1, int v1, int ch) noexcept {
    if (f0 > f1) {
        std::swap(f0, f1);
        std::swap(v0, v1);
    }
    for (uint32_t f = f0; f <= f1; ++f) {
        const double t = f1 > f0 ? double(f - f0) / double(f1 - f0) : 0.0;
        drawFrame(s, f, ch, int(std::lround(v0 + (v1 - v0) * t)));
    }
}

double peakDb(const SampleBuf& s, FrameRange r) noexcept {
    r = clampRange(s, r.a, r.b);
    const size_t n = chans(s);
    int peak = 0;
    for (size_t i = r.a * n; i < r.b * n; ++i) peak = std::max(peak, std::abs(int(s.bytes[i])));
    return peak ? 20 * std::log10(peak / 128.0) : -std::numeric_limits<double>::infinity();
}

uint32_t zeroCrossing(const SampleBuf& s, uint32_t at, uint32_t radius) noexcept {
    const uint32_t frames = s.frames();
    if (frames < 2) return at;
    const size_t n = chans(s);
    auto mean = [&](uint32_t f) {
        double v = 0;
        for (size_t c = 0; c < n; ++c) v += s.bytes[f * n + c];
        return v / double(n);
    };
    // A crossing at f: f is 0, or f and the frame before it have opposite signs.
    auto crosses = [&](uint32_t f) {
        if (f >= frames) return false;
        const double v = mean(f);
        return v == 0 || (f > 0 && (v > 0) != (mean(f - 1) > 0));
    };
    for (uint32_t d = 0; d <= radius; ++d) {
        if (at >= d && crosses(at - d)) return at - d;
        if (crosses(at + d)) return at + d;
    }
    return at;
}

std::string encodeSample(const SampleBuf& s0, double rateHz, SampleFileFormat f, std::string_view title) {
    if (s0.bytes.empty() || !(rateHz > 0)) return {};
    if (f == SampleFileFormat::Wav) return digiWav(s0.bytes, rateHz, s0.channels < 2 ? 1 : 2);
    SampleBuf s = s0;
    double rate = rateHz;
    if (f == SampleFileFormat::Mp3) {
        resampleBuf(s, rateHz, 44100);
        rate = 44100;
    }
    const uint32_t n = s.frames();
    const bool stereo = s.channels > 1;
    std::vector<float> l(n), r(n);
    for (uint32_t i = 0; i < n; ++i) {
        l[i] = s.bytes[stereo ? 2 * size_t(i) : i] / 128.0f;
        r[i] = stereo ? s.bytes[2 * size_t(i) + 1] / 128.0f : l[i];
    }
    ymio::MemorySink sink;
    ymio::AudioTags tags;
    tags.title = std::string(title);
    bool ok = false;
    if (f == SampleFileFormat::Flac) {
        ymio::FlacWriter w(sink, 16, uint32_t(std::lround(rate)), tags);
        ok = w.write(l, r) && w.finish();
    } else {
        ymio::Mp3Writer w(sink, uint32_t(rate), 192, tags);
        ok = w.ok() && w.write(l, r) && w.finish();
    }
    if (!ok || !sink.ok()) return {};
    return std::string(sink.bytes.begin(), sink.bytes.end());
}

}  // namespace stym::plugin
