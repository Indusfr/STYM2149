// STYM2149 — pluginui: the Mastering page of MASTER FX
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/MasteringPanel.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <initializer_list>

#include "gemui/Controls.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "plugincore/Json.h"
#include "plugincore/Mapping.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Rect;
using plugin::Global;

namespace {

// Layout in pixels, the same as the frames of the Effects page (MasterFxWindow.cpp), with narrower sliders.
constexpr double kGap = 8, kRowMargin = 6;
constexpr double kSliderW = 110;
constexpr double kFrameInset = 6, kTop = 26, kBottom = 10, kColGap = 12, kFrameGap = 8;
constexpr double kBandGap = 6;  // between two groups of EQ or MULTIBAND COMPRESSOR, a dotted rule in it
constexpr int kLogPositions = 200;  // positions of a slider of a logarithmic parameter
constexpr const char* kOffWhy = "Master FX: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";
constexpr const char* kSendBTip = "Send B of the focused track: how much of it goes to the second send bus (Reverb B)";

// One item of the page: its host parameter, its label, its frame (MasteringPanel::Frame), a check box (the switch
// of a stage) or a slider; how its value is written (decimals, unit after the number) and the width of its field in
// characters.
struct ItemSpec {
    Global g;
    const char* label;
    int frame;
    bool check;
    int decimals;
    const char* unit;
    int chars;
    const char* tip;
};

using P = MasteringPanel;
constexpr ItemSpec kItemSpecs[MasteringPanel::kItems + 0] = {
    // EQ (point 2).
    {Global::MEq, "EQ", P::kEq, true, 0, "", 0, "Equaliser of the main output: low cut, low shelf, two mids, high shelf"},
    {Global::MEqLowCut, "Low cut", P::kEq, true, 0, "", 0, "Cuts what is below the cut frequency (24 dB per octave)"},
    {Global::MEqLowCutHz, "Freq", P::kEq, false, 0, " Hz", 6, "Frequency of the low cut"},
    {Global::MEqLowHz, "Freq", P::kEq, false, 0, " Hz", 6, "Frequency of the low shelf"},
    {Global::MEqLowGain, "Gain", P::kEq, false, 1, " dB", 7, "Gain of the low shelf"},
    {Global::MEqMid1Hz, "Freq", P::kEq, false, 0, " Hz", 8, "Frequency of the first mid band"},
    {Global::MEqMid1Gain, "Gain", P::kEq, false, 1, " dB", 7, "Gain of the first mid band"},
    {Global::MEqMid1Q, "Q", P::kEq, false, 1, "", 4, "Width of the first mid band: the higher, the narrower"},
    {Global::MEqMid2Hz, "Freq", P::kEq, false, 0, " Hz", 8, "Frequency of the second mid band"},
    {Global::MEqMid2Gain, "Gain", P::kEq, false, 1, " dB", 7, "Gain of the second mid band"},
    {Global::MEqMid2Q, "Q", P::kEq, false, 1, "", 4, "Width of the second mid band: the higher, the narrower"},
    {Global::MEqHighHz, "Freq", P::kEq, false, 0, " Hz", 8, "Frequency of the high shelf"},
    {Global::MEqHighGain, "Gain", P::kEq, false, 1, " dB", 7, "Gain of the high shelf"},
    // MULTIBAND (point 3).
    {Global::MMulti, "Multiband", P::kMulti, true, 0, "", 0, "Compressor in three bands: low, mid and high"},
    {Global::MMultiLow, "Low/Mid", P::kMulti, false, 0, " Hz", 7, "Crossover between the low and the mid bands"},
    {Global::MMultiHigh, "Mid/High", P::kMulti, false, 0, " Hz", 8, "Crossover between the mid and the high bands"},
    {Global::MBand1Thr, "Thr", P::kMulti, false, 0, " dB", 6, "Threshold of the low band"},
    {Global::MBand1Ratio, "Ratio", P::kMulti, false, 1, ":1", 6, "Ratio of the low band"},
    {Global::MBand1Gain, "Gain", P::kMulti, false, 1, " dB", 7, "Gain of the low band after its compressor"},
    {Global::MBand2Thr, "Thr", P::kMulti, false, 0, " dB", 6, "Threshold of the mid band"},
    {Global::MBand2Ratio, "Ratio", P::kMulti, false, 1, ":1", 6, "Ratio of the mid band"},
    {Global::MBand2Gain, "Gain", P::kMulti, false, 1, " dB", 7, "Gain of the mid band after its compressor"},
    {Global::MBand3Thr, "Thr", P::kMulti, false, 0, " dB", 6, "Threshold of the high band"},
    {Global::MBand3Ratio, "Ratio", P::kMulti, false, 1, ":1", 6, "Ratio of the high band"},
    {Global::MBand3Gain, "Gain", P::kMulti, false, 1, " dB", 7, "Gain of the high band after its compressor"},
    {Global::MMultiAttack, "Attack", P::kMulti, false, 1, " ms", 8, "How quickly the three compressors react"},
    {Global::MMultiRelease, "Release", P::kMulti, false, 0, " ms", 7, "How quickly the three compressors let go"},
    // WIDTH (point 4).
    {Global::MWidth, "Width", P::kWidth, true, 0, "", 0, "Stereo width of the main output (mid and side)"},
    {Global::MWidthAmount, "Amount", P::kWidth, false, 0, " %", 5, "Width: 0 % mono, 100 % as it is, 200 % twice as wide"},
    {Global::MMonoBass, "Mono bass", P::kWidth, true, 0, "", 0, "Makes what is below the frequency mono"},
    {Global::MMonoBassHz, "Below", P::kWidth, false, 0, " Hz", 6, "Frequency below which the sound is mono"},
    // LIMITER (point 1).
    {Global::MLimiter, "Limiter", P::kLimiter, true, 0, "", 0,
     "Final limiter: no peak above the ceiling, those between two samples counted (dBTP)"},
    {Global::MLimitCeiling, "Ceiling", P::kLimiter, false, 1, " dBTP", 9, "Highest level of the output, true peak"},
    {Global::MLimitLook, "Lookahead", P::kLimiter, false, 1, " ms", 6,
     "How far ahead the limiter looks: it lowers the level before a peak comes"},
    {Global::MLimitRelease, "Release", P::kLimiter, false, 0, " ms", 7, "How quickly the limiter lets go"},
    // RETURN (points 6 and 7).
    {Global::ReturnLevel, "Level", P::kReturn, false, 1, " dB", 7,
     "Level of what the send buses add: Chorus, Reverb, Delay and Reverb B"},
    {Global::ReturnLowCut, "Low cut", P::kReturn, false, 0, " Hz", 7, "Cuts the lows of the returns"},
    {Global::ReturnHighCut, "High cut", P::kReturn, false, 0, " Hz", 8, "Cuts the highs of the returns"},
    {Global::ReverbPreDelay, "Pre-delay", P::kReturn, false, 0, " ms", 6, "Time before the Reverb of send bus A starts"},
    {Global::DuckDepth, "Ducking", P::kReturn, false, 1, " dB", 7,
     "How much the returns are lowered while the dry mix plays loud (0: never)"},
    {Global::DuckRelease, "Duck release", P::kReturn, false, 0, " ms", 7, "How quickly the returns come back"},
    // SEND B (point 8).
    {Global::ReverbB, "Reverb B", P::kSendB, true, 0, "", 0,
     "Reverb of the second send bus, fed by the Send B of each track"},
    {Global::ReverbBSize, "Size", P::kSendB, false, 0, " %", 5, "Size of the room of Reverb B"},
    {Global::ReverbBDamp, "Damping", P::kSendB, false, 0, " %", 5, "How much the highs of Reverb B die away"},
    {Global::ReverbBMix, "Mix", P::kSendB, false, 0, " %", 5, "Level that Reverb B adds"},
    {Global::ReverbBPre, "Pre-delay", P::kSendB, false, 0, " ms", 6, "Time before Reverb B starts"},
};

constexpr const char* kFrameLegends[MasteringPanel::kFrames] = {"EQ",     "MULTIBAND COMPRESSOR", "WIDTH",   "LIMITER",
                                                                "RETURN", "SEND B",    "ANALYSER"};
constexpr const char* kFrameIds[MasteringPanel::kFrames] = {"fxMEqBox",    "fxMultiBox", "fxMWidthBox",   "fxLimiterBox",
                                                             "fxReturnBox", "fxSendBBox", "fxAnalyserBox"};
// The columns of the page; ANALYSER under them.
const std::vector<std::vector<int>> kColumns = {
    {P::kEq}, {P::kMulti}, {P::kWidth, P::kLimiter}, {P::kReturn, P::kSendB}};

const plugin::ParamSpec& spec(Global g) { return plugin::paramSpec(plugin::paramIndex(g)); }
// The widget id of a parameter: "fx" and its parameter id with a capital ("mEqLowHz" -> "fxMEqLowHz").
std::string idOf(Global g) {
    std::string id = spec(g).id;
    if (!id.empty()) id[0] = char(std::toupper(static_cast<unsigned char>(id[0])));
    return "fx" + id;
}
// The stage switch an item depends on (Count: none), and a second one (Low cut, Mono bass).
Global stageOf(Global g) {
    for (const ItemSpec& s : kItemSpecs) {
        if (s.g != g) continue;
        switch (s.frame) {
            case P::kEq: return g == Global::MEq ? Global::Count : Global::MEq;
            case P::kMulti: return g == Global::MMulti ? Global::Count : Global::MMulti;
            case P::kWidth: return g == Global::MWidth ? Global::Count : Global::MWidth;
            case P::kLimiter: return g == Global::MLimiter ? Global::Count : Global::MLimiter;
            case P::kSendB: return g == Global::ReverbB ? Global::Count : Global::ReverbB;
            default: return Global::Count;
        }
    }
    return Global::Count;
}
// The second switch: the low cut's frequency depends on Low cut, the mono bass frequency on Mono bass.
Global subOf(Global g) {
    if (g == Global::MEqLowCutHz) return Global::MEqLowCut;
    if (g == Global::MMonoBassHz) return Global::MMonoBass;
    return Global::Count;
}

// The groups of the presets (point 12), in the order of the chain and of the stage.
struct Group {
    const char* name;
    std::vector<Global> params;
};
// The parameters from a to b, both included: relies on their order in the Global enum (Parameters.h).
std::vector<Global> range(Global a, Global b) {
    std::vector<Global> v;
    for (int k = int(a); k <= int(b); ++k) v.push_back(Global(k));
    return v;
}
// Built once, on first use (message thread).
const std::vector<Group>& groupTable() {
    static const std::vector<Group> t = [] {
        std::vector<Group> g;
        g.push_back({"Drive", {Global::FxDist, Global::FxDistDrive, Global::FxDistTone, Global::FxDistMix}});
        g.push_back({"Filter", {Global::FxFilter, Global::FxCutoff, Global::FxResonance}});
        std::vector<Global> ph = range(Global::FxPhaser, Global::FxPhaserMix);
        ph.insert(ph.end(), {Global::FxPhaserSync, Global::FxPhaserDiv});
        g.push_back({"Phaser", ph});
        std::vector<Global> fl = range(Global::FxFlanger, Global::FxFlangerMix);
        fl.insert(fl.end(), {Global::FxFlangerSync, Global::FxFlangerDiv});
        g.push_back({"Flanger", fl});
        g.push_back({"Tape", {Global::FxTape, Global::FxDrive, Global::FxWow}});
        std::vector<Global> ch = range(Global::FxChorus, Global::FxChorusMix);
        ch.insert(ch.end(), {Global::FxChorusSync, Global::FxChorusDiv});
        g.push_back({"Chorus", ch});
        std::vector<Global> rv = range(Global::FxReverb, Global::FxReverbMix);
        rv.push_back(Global::ReverbPreDelay);
        g.push_back({"Reverb", rv});
        std::vector<Global> co = range(Global::FxComp, Global::FxMakeup);
        co.push_back(Global::FxCompMix);
        g.push_back({"Compressor", co});
        g.push_back({"Delay", range(Global::DelayOn, Global::DelayPingPong)});
        g.push_back({"EQ", range(Global::MEq, Global::MEqHighGain)});
        g.push_back({"Multiband", range(Global::MMulti, Global::MMultiRelease)});
        g.push_back({"Width", range(Global::MWidth, Global::MMonoBassHz)});
        g.push_back({"Limiter", range(Global::MLimiter, Global::MLimitRelease)});
        std::vector<Global> rt = range(Global::ReturnLevel, Global::ReturnHighCut);
        rt.insert(rt.end(), {Global::DuckDepth, Global::DuckRelease});
        g.push_back({"Return", rt});
        g.push_back({"Reverb B", range(Global::ReverbB, Global::ReverbBPre)});
        return g;
    }();
    return t;
}

// ------------------------------------------------------------------------------------------- FFT

// In-place radix-2 FFT (iterative Cooley-Tukey: bit-reversal permutation, then butterflies). a.size() must be a power
// of two (kScopeSamples).
void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    constexpr double kPi = 3.14159265358979323846;
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2 * kPi / double(len);
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1);
            for (size_t k = 0; k < len / 2; ++k) {
                const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

}  // namespace

// ------------------------------------------------------------------------------------------- analyser

// Band 0 at 20 Hz, band kBands - 1 at 20 kHz, geometric steps in between.
double SpectrumView::bandHz(int b) noexcept { return 20.0 * std::pow(1000.0, double(b) / double(kBands - 1)); }

void SpectrumView::clear() {
    for (int c = 0; c < 2; ++c) {
        level_[size_t(c)].fill(kFloorDb);
        hold_[size_t(c)].fill(kFloorDb);
        age_[size_t(c)].fill(0);
    }
    repaint();
}

void SpectrumView::setStereo(bool on) {
    if (on == stereo_) return;
    stereo_ = on;
    clear();
}

void SpectrumView::push(std::span<const float> mono, uint32_t rate) {
    std::vector<double> x(mono.begin(), mono.end());
    analyse(x, rate, 0);
    repaint();
}

void SpectrumView::push(std::span<const float> mid, std::span<const float> side, uint32_t rate) {
    if (!stereo_) {
        push(mid, rate);
        return;
    }
    std::vector<double> l(mid.size()), r(mid.size());
    for (size_t i = 0; i < mid.size(); ++i) {
        const double sd = i < side.size() ? double(side[i]) : 0.0;
        l[i] = double(mid[i]) - sd;
        r[i] = double(mid[i]) + sd;
    }
    analyse(l, rate, 0);
    analyse(r, rate, 1);
    repaint();
}

void SpectrumView::analyse(const std::vector<double>& x, uint32_t rate, int channel) {
    constexpr size_t n = plugin::kScopeSamples;
    constexpr double kPi = 3.14159265358979323846;
    std::vector<std::complex<double>> a(n);
    const size_t m = std::clamp<size_t>(x.size(), 2, n);  // the samples given; the rest zeros
    for (size_t i = 0; i < m; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * kPi * double(i) / double(m - 1));  // Hann
        const double v = i < x.size() && std::isfinite(x[i]) ? x[i] : 0.0;
        a[i] = {v * w, 0};
    }
    fft(a);
    const double fs = rate > 0 ? double(rate) : 48000.0, binHz = fs / double(n);
    // A full scale sine: a peak of n / 4 with the Hann window; 0 dB.
    const double norm = 1.0 / (double(m) * double(m) / 16.0);
    const double halfStep = std::pow(1000.0, 0.5 / double(kBands - 1));
    Bands& level = level_[size_t(channel)];
    Bands& hold = hold_[size_t(channel)];
    auto& age = age_[size_t(channel)];
    for (int b = 0; b < kBands; ++b) {
        const double f = bandHz(b), lo = f / halfStep, hi = f * halfStep;
        size_t k0 = size_t(std::max(1.0, std::ceil(lo / binHz))), k1 = size_t(std::floor(hi / binHz));
        k1 = std::min(k1, n / 2 - 1);
        double power = 0;
        if (k0 > k1) {  // no bin inside the band: the nearest one
            const size_t k = std::clamp<size_t>(size_t(std::lround(f / binHz)), 1, n / 2 - 1);
            power = std::norm(a[k]);
        } else {
            for (size_t k = k0; k <= k1; ++k) power = std::max(power, std::norm(a[k]));
        }
        const double db = f >= fs / 2 ? kFloorDb : std::clamp(10 * std::log10(power * norm + 1e-30), kFloorDb, 0.0);
        double& l = level[size_t(b)];
        l = std::max(db, l - 1.5);  // falls by 45 dB a second at 30 statuses a second
        if (l >= hold[size_t(b)] || ++age[size_t(b)] >= 60) {
            hold[size_t(b)] = l;
            age[size_t(b)] = 0;
        }
    }
}

// Bars from the bottom (kFloorDb) to the top (0 dB), the hold as a 1 px line above a bar, and a dotted grid; in
// stereo, the left channel in the left half and the right one in the right half, 4 px apart, L and R at their top
// left.
void SpectrumView::paint(gemui::Painter& p) {
    const Rect r = bounds();
    if (!stereo_) {
        paintBands(p, r, 0);
        return;
    }
    const int half = (r.w - 4) / 2;
    paintBands(p, {r.x, r.y, half, r.h}, 0);
    paintBands(p, {r.right() - half, r.y, half, r.h}, 1);
    // L and R at the top left of their halves, as on the oscilloscope (Indus, 27/11/2026): black on white,
    // green on black in the Color look.
    const bool color = gemui::falconLook();
    for (int c = 0; c < 2; ++c) {
        const std::string mark = c == 0 ? "L" : "R";
        const double w = gemui::Font::width(mark, 10, 0, gemui::Face::kSmall);
        const double x = (c == 0 ? r.x : r.right() - half) + 2 + 3;
        const int y = r.y + 2 + 9;
        p.fill(Rect{int(std::floor(x)) - 2, y - 7, int(std::ceil(w)) + 4, 9},
               color ? gemui::colors::kBlack : gemui::colors::kWhite);
        p.textAt(mark, x, y, 10, color ? gemui::rgb(0x70, 0xD8, 0x20) : gemui::colors::kBlack, 0,
                 gemui::Face::kSmall);
    }
}

namespace {

// The colour of a segment of the Color look's spectrum at height f (0 the bottom, 1 the top): green, then yellow,
// orange and red towards the top (Indus, 19/11/2026 04:37).
gemui::Color segmentColour(double f) {
    struct Stop {
        double at;
        int r, g, b;
    };
    static constexpr Stop kStops[] = {{0.00, 0x70, 0xD8, 0x20}, {0.45, 0xA8, 0xE8, 0x20}, {0.60, 0xF0, 0xE0, 0x20},
                                      {0.75, 0xF0, 0x98, 0x20}, {0.88, 0xE8, 0x48, 0x18}, {1.00, 0xD8, 0x18, 0x10}};
    f = std::clamp(f, 0.0, 1.0);
    size_t k = 1;
    while (k + 1 < std::size(kStops) && f > kStops[k].at) ++k;
    const Stop& a = kStops[k - 1];
    const Stop& b = kStops[k];
    const double t = std::clamp((f - a.at) / std::max(1e-9, b.at - a.at), 0.0, 1.0);
    const auto mix = [t](int x, int y) { return uint32_t(std::lround(x + (y - x) * t)); };
    return gemui::rgb(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b));
}

}  // namespace

// The Color look (Indus, 19/11/2026 04:37): on black, each band a column of lit segments, green at the bottom,
// yellow, orange then red at the top, the unlit ones dark grey; the hold one segment in the colour of its height.
void SpectrumView::paintSegments(gemui::Painter& p, Rect r, int channel) const {
    p.fill(r, gemui::colors::kBlack);
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    if (in.w <= 0 || in.h <= 0) return;
    constexpr int kPitch = 3;  // a segment of 2 px and a gap of 1 px
    const int rows = std::max(1, in.h / kPitch);
    const int bottom = in.y + in.h;
    const gemui::Color off = gemui::rgb(0x24, 0x24, 0x24);
    const Bands& level = level_[size_t(channel)];
    const Bands& hold = hold_[size_t(channel)];
    engravedFrame(p, r);  // the engraved outline of the Color look
    for (int b = 0; b < kBands; ++b) {
        const int x0 = in.x + b * in.w / kBands, x1 = in.x + (b + 1) * in.w / kBands;
        const int w = std::max(1, x1 - x0 - 1);
        const int lit = int(std::lround((level[size_t(b)] - kFloorDb) / -kFloorDb * rows));
        const int top = int(std::lround((hold[size_t(b)] - kFloorDb) / -kFloorDb * rows));
        for (int k = 0; k < rows; ++k) {
            const int y = bottom - (k + 1) * kPitch + 1;
            const bool on = k < lit || (k == top - 1 && top > lit + 1);
            const gemui::Color tint = bandTint(b);
            p.fill({x0, y, w, kPitch - 1},
                   !on ? off : tint ? tint : segmentColour(double(k) / std::max(1, rows - 1)));
        }
    }
    // The marks of the monochrome look (100 Hz, 1 kHz, 10 kHz, -30 and -60 dB), dotted in the dim green of the
    // oscilloscope's (Indus, 03/12/2026 10:53: « La grille de repère dans le fond de l'analyseur de spectre n'est pas
    // visible en mode color », 10:54: « Regarde ce qui est fait en mono et aussi pour l'oscilloscope en color »).
    // Each in the nearest 1 px gap of the segments, between two bands or two rows, so that no segment hides
    // them and they dim none.
    for (const double hz : {100.0, 1000.0, 10000.0}) {
        const int k = int(std::lround(std::log(hz / 20.0) / std::log(1000.0) * kBands));
        const int x = in.x + k * in.w / kBands - 1;
        for (int y = bottom - rows * kPitch; y < bottom; y += kPitch) p.pixel(x, y + 1, kPhosphorMark);
    }
    for (const double db : {-30.0, -60.0}) {
        const int y = bottom - int(std::lround((db - kFloorDb) / -kFloorDb * rows)) * kPitch;
        for (int x = in.x; x < in.x + in.w; x += 3) p.pixel(x, y, kPhosphorMark);
    }
    if (!stereo_) paintOverlay(p, in);
}

void SpectrumView::paintBands(gemui::Painter& p, Rect r, int channel) const {
    if (gemui::falconLook()) {
        paintSegments(p, r, channel);
        return;
    }
    // White in the Color look too, as the oscilloscope (Indus, 18/11/2026 05:47; in Color since).
    p.fill(r, gemui::colors::kPaper);
    p.frame(r, 2, gemui::colors::kBlack);
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    if (in.w <= 0 || in.h <= 0) return;
    const gemui::Color ink = gemui::colors::kBlack;
    // Dotted lines at 100 Hz, 1 kHz and 10 kHz, and at -30 and -60 dB.
    for (const double hz : {100.0, 1000.0, 10000.0}) {
        const int x = in.x + int(std::lround(std::log(hz / 20.0) / std::log(1000.0) * (in.w - 1)));
        for (int y = in.y; y < in.y + in.h; y += 3) p.pixel(x, y, ink);
    }
    for (const double db : {-30.0, -60.0}) {
        const int y = in.y + int(std::lround(-db / -kFloorDb * (in.h - 1)));
        for (int x = in.x; x < in.x + in.w; x += 3) p.pixel(x, y, ink);
    }
    const Bands& level = level_[size_t(channel)];
    const Bands& hold = hold_[size_t(channel)];
    for (int b = 0; b < kBands; ++b) {
        const int x0 = in.x + b * in.w / kBands, x1 = in.x + (b + 1) * in.w / kBands;
        const int w = std::max(1, x1 - x0 - 1);
        const int h = int(std::lround((level[size_t(b)] - kFloorDb) / -kFloorDb * in.h));
        if (h > 0) p.fill({x0, in.y + in.h - h, w, h}, ink);
        const int hy = int(std::lround((hold[size_t(b)] - kFloorDb) / -kFloorDb * in.h));
        if (hy > h + 1) p.fill({x0, in.y + in.h - hy, w, 1}, ink);
    }
    if (!stereo_) paintOverlay(p, in);
}

// ---- The EQ curve and the multiband over the spectrum ----

namespace {

// The gain in dB at hz of one RBJ biquad as MasterStrip designs it (MasterBiquad::design, at 48 kHz): the curve
// drawn is the one heard.
enum class Bq { HighPass, LowShelf, HighShelf, Peak };
double biquadDb(Bq kind, double f0, double q, double db, double hz) {
    constexpr double kPi = 3.141592653589793, kRate = 48000;
    f0 = std::clamp(f0, 10.0, kRate * 0.45);
    const double w = 2 * kPi * f0 / kRate, cw = std::cos(w), sw = std::sin(w);
    const double alpha = sw / (2 * std::max(q, 0.05)), A = std::pow(10.0, db / 40);
    double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;
    switch (kind) {
        case Bq::HighPass:
            B0 = (1 + cw) / 2, B1 = -(1 + cw), B2 = (1 + cw) / 2, A0 = 1 + alpha, A1 = -2 * cw, A2 = 1 - alpha;
            break;
        case Bq::Peak:
            B0 = 1 + alpha * A, B1 = -2 * cw, B2 = 1 - alpha * A, A0 = 1 + alpha / A, A1 = -2 * cw, A2 = 1 - alpha / A;
            break;
        case Bq::LowShelf: {
            const double s = 2 * std::sqrt(A) * alpha;
            B0 = A * ((A + 1) - (A - 1) * cw + s), B1 = 2 * A * ((A - 1) - (A + 1) * cw),
            B2 = A * ((A + 1) - (A - 1) * cw - s), A0 = (A + 1) + (A - 1) * cw + s, A1 = -2 * ((A - 1) + (A + 1) * cw),
            A2 = (A + 1) + (A - 1) * cw - s;
            break;
        }
        case Bq::HighShelf: {
            const double s = 2 * std::sqrt(A) * alpha;
            B0 = A * ((A + 1) + (A - 1) * cw + s), B1 = -2 * A * ((A - 1) + (A + 1) * cw),
            B2 = A * ((A + 1) + (A - 1) * cw - s), A0 = (A + 1) - (A - 1) * cw + s, A1 = 2 * ((A - 1) - (A + 1) * cw),
            A2 = (A + 1) - (A - 1) * cw - s;
            break;
        }
    }
    const std::complex<double> z1 = std::polar(1.0, -2 * kPi * hz / kRate), z2 = z1 * z1;
    const double mag = std::abs((B0 + B1 * z1 + B2 * z2) / (A0 + A1 * z1 + A2 * z2));
    return 20 * std::log10(std::max(mag, 1e-9));
}

constexpr int kPointR = 5;  // half the side of a point (11 px)

}  // namespace

void SpectrumView::setOverlay(const Overlay& o) {
    if (o == ov_) return;
    ov_ = o;
    repaint();
}

bool SpectrumView::eqShown() const noexcept { return !stereo_ && ov_.showEq && ov_.strip.eq; }

Rect SpectrumView::inner() const noexcept {
    const Rect r = bounds();
    return {r.x + 2, r.y + 2, r.w - 4, r.h - 4};
}

int SpectrumView::xOf(double hz) const noexcept {
    const Rect in = inner();
    return in.x + int(std::lround(std::log(std::clamp(hz, 20.0, 20000.0) / 20.0) / std::log(1000.0) * (in.w - 1)));
}

int SpectrumView::yOf(double db) const noexcept {
    const Rect in = inner();
    const double half = (in.h - 1) / 2.0 - kPointR;
    return in.y + int(std::lround((in.h - 1) / 2.0 - std::clamp(db, -kEqRangeDb, kEqRangeDb) / kEqRangeDb * half));
}

double SpectrumView::hzAt(double x) const {
    const Rect in = inner();
    const double f = std::clamp((x - in.x) / std::max(1, in.w - 1), 0.0, 1.0);
    return 20.0 * std::pow(1000.0, f);
}

double SpectrumView::dbAt(double y) const {
    const Rect in = inner();
    const double half = std::max(1.0, (in.h - 1) / 2.0 - kPointR);
    return std::clamp(((in.h - 1) / 2.0 - (y - in.y)) / half * kEqRangeDb, -kEqRangeDb, kEqRangeDb);
}

double SpectrumView::eqDb(double hz) const {
    const ymengine::MasterStripParams& s = ov_.strip;
    using ymengine::kMasterEqDbMax;
    const auto g = [](double db) { return std::clamp(db, -kMasterEqDbMax, kMasterEqDbMax); };
    const auto q = [](double v) { return std::clamp(v, ymengine::kMasterQMin, ymengine::kMasterQMax); };
    constexpr double kButterQ = 0.7071067811865476;
    double db = 0;
    if (s.lowCut) db += biquadDb(Bq::HighPass, s.lowCutHz, kButterQ, 0, hz);
    db += biquadDb(Bq::LowShelf, s.lowHz, kButterQ, g(s.lowDb), hz);
    db += biquadDb(Bq::Peak, s.mid1Hz, q(s.mid1Q), g(s.mid1Db), hz);
    db += biquadDb(Bq::Peak, s.mid2Hz, q(s.mid2Q), g(s.mid2Db), hz);
    db += biquadDb(Bq::HighShelf, s.highHz, kButterQ, g(s.highDb), hz);
    return db;
}

std::optional<gemui::Point> SpectrumView::eqPoint(int k) const {
    if (!eqShown()) return std::nullopt;
    const ymengine::MasterStripParams& s = ov_.strip;
    switch (k) {
        case kLowCut:
            if (!s.lowCut) return std::nullopt;
            return gemui::Point{xOf(s.lowCutHz), yOf(eqDb(s.lowCutHz))};
        case kLowShelf: return gemui::Point{xOf(s.lowHz), yOf(s.lowDb)};
        case kMid1: return gemui::Point{xOf(s.mid1Hz), yOf(s.mid1Db)};
        case kMid2: return gemui::Point{xOf(s.mid2Hz), yOf(s.mid2Db)};
        case kHighShelf: return gemui::Point{xOf(s.highHz), yOf(s.highDb)};
        default: return std::nullopt;
    }
}

// The nearest point within its square and 2 px around it; the last drawn (on top) wins a tie.
int SpectrumView::pointAt(gemui::Point p) const {
    int best = -1, bestD = 1 << 30;
    for (int k = 0; k < kEqPoints; ++k) {
        const std::optional<gemui::Point> c = eqPoint(k);
        if (!c) continue;
        const int dx = std::abs(p.x - c->x), dy = std::abs(p.y - c->y);
        if (dx > kPointR + 2 || dy > kPointR + 2) continue;
        if (dx * dx + dy * dy <= bestD) bestD = dx * dx + dy * dy, best = k;
    }
    return best;
}

gemui::Color SpectrumView::bandTint(int b) const {
    if (stereo_ || !ov_.showMulti || !ov_.strip.multi || !gemui::falconLook()) return 0;
    const double hz = bandHz(b);
    if (hz < ov_.strip.multiLowHz) return gemui::rgb(0x40, 0x90, 0xF0);   // low: blue
    if (hz < ov_.strip.multiHighHz) return gemui::rgb(0x50, 0xD0, 0x50);  // mid: green
    return gemui::rgb(0xF0, 0x98, 0x30);                                  // high: orange
}

void SpectrumView::paintOverlay(gemui::Painter& p, Rect in) const {
    if (in.w <= 0 || in.h <= 0) return;
    const bool colour = gemui::falconLook();
    const gemui::Color black = gemui::colors::kBlack, white = gemui::colors::kPaper;
    const gemui::RawText raw;  // numbers
    const Rect clip = p.clip();
    p.setClip(clip.intersect(in));
    // The multiband: the crossovers dotted, the reduction of each band from the top (18 dB: half the height).
    if (ov_.showMulti && ov_.strip.multi) {
        const double cut[] = {20, ov_.strip.multiLowHz, ov_.strip.multiHighHz, 20000};
        const gemui::Color dots = colour ? gemui::rgb(0xA0, 0xA0, 0xA0) : black;
        for (int k = 1; k <= 2; ++k) {
            const int x = xOf(cut[k]);
            for (int y = in.y; y < in.y + in.h; y += 3) p.fill({x, y, 2, 1}, dots);
        }
        static const gemui::Color kTints[3] = {gemui::rgb(0x40, 0x90, 0xF0), gemui::rgb(0x50, 0xD0, 0x50),
                                               gemui::rgb(0xF0, 0x98, 0x30)};
        for (int k = 0; k < 3; ++k) {
            const double red = std::clamp(ov_.reduction[size_t(k)], 0.0, kEqRangeDb);
            const int xa = xOf(cut[k]) + (k ? 2 : 0), xb = xOf(cut[k + 1]) - 1;
            const int h = int(std::lround(red / kEqRangeDb * (in.h / 2.0)));
            if (xb - xa < 4 || red < 0.05) continue;
            const Rect band{xa + 1, in.y, xb - xa - 2, h};
            if (colour) {
                if (h > 0) p.shade(band, kTints[k], 0.35);
                p.fill({band.x, in.y + h, band.w, 2}, kTints[k]);
            } else {
                for (int y = band.y; y < band.y + h; ++y)
                    for (int x = band.x; x < band.x + band.w; ++x)
                        if (((x + y) & 1) == 0) p.pixel(x, y, black);
                p.fill({band.x, in.y + h, band.w, 2}, black);
            }
            char t[16];
            // The decimal point whatever the locale.
            std::snprintf(t, sizeof t, "%s", gemui::formatDecimal("-%.1f", red).c_str());
            const double tw = gemui::Font::width(t, 8, 0, gemui::Face::kSmall);
            if (band.w > tw + 4) {
                const double tx = band.x + (band.w - tw) / 2;
                if (!colour) p.fill({int(tx) - 1, in.y + h + 3, int(tw) + 2, 9}, white);
                p.text(t, tx, in.y + h + 3, 8, colour ? gemui::rgb(0xE6, 0xE6, 0xE6) : black, 0, gemui::Face::kSmall);
            }
        }
    }
    if (eqShown()) {
        // 0 dB dotted, then the curve: a white halo and a black line (A) or a yellow line (B).
        const int y0 = yOf(0);
        const gemui::Color zero = colour ? gemui::rgb(0x70, 0x70, 0x70) : black;
        for (int x = in.x; x < in.x + in.w; x += 4) p.pixel(x, y0, zero);
        std::vector<int> ys(size_t(in.w));
        for (int i = 0; i < in.w; ++i) ys[size_t(i)] = yOf(eqDb(hzAt(in.x + i)));
        const gemui::Color line = colour ? gemui::rgb(0xFF, 0xEB, 0x3C) : black;
        for (int pass = colour ? 1 : 0; pass < 2; ++pass)
            for (int i = 0; i < in.w; ++i) {
                const int a = ys[size_t(i)], b = i + 1 < in.w ? ys[size_t(i + 1)] : a;
                const int top = std::min(a, b), bot = std::max(a, b);
                if (pass == 0) p.fill({in.x + i - 1, top - 2, 4, bot - top + 5}, white);
                else p.fill({in.x + i, top, 2, bot - top + 2}, line);
            }
        for (int k = 0; k < kEqPoints; ++k) {
            const std::optional<gemui::Point> c = eqPoint(k);
            if (!c) continue;
            const bool held = grabbed_ == k;
            if (colour) {  // a disc, black outline
                for (int dy = -kPointR; dy <= kPointR; ++dy) {
                    const int half = int(std::floor(std::sqrt(double(kPointR * kPointR - dy * dy)) + 0.4));
                    p.fill({c->x - half, c->y + dy, 2 * half + 1, 1}, black);
                    const int in2 = half - 1;
                    if (in2 >= 0 && std::abs(dy) < kPointR)
                        p.fill({c->x - in2, c->y + dy, 2 * in2 + 1, 1}, held ? white : line);
                }
            } else {  // a square, white with a 2 px frame (black while held)
                const Rect sq{c->x - kPointR + 1, c->y - kPointR + 1, 2 * kPointR - 1, 2 * kPointR - 1};
                p.fill(sq, held ? black : white);
                p.frame(sq, 2, black);
            }
        }
    }
    p.setClip(clip);
}

void SpectrumView::mouseDown(const gemui::MouseEvent& e) {
    const int k = pointAt(e.pos);
    if (k < 0) return;
    grabbed_ = k;
    if (onEqGrab) onEqGrab(k);
    repaint();
}

void SpectrumView::mouseDrag(const gemui::MouseEvent& e) {
    if (grabbed_ < 0) return;
    if (onEqMove) onEqMove(grabbed_, hzAt(e.pos.x), dbAt(e.pos.y));
}

void SpectrumView::mouseUp(const gemui::MouseEvent&) { mouseCancel(); }

void SpectrumView::mouseCancel() {
    if (grabbed_ < 0) return;
    grabbed_ = -1;
    if (onEqRelease) onEqRelease();
    repaint();
}

bool SpectrumView::mouseWheel(const gemui::WheelEvent& e) {
    const int k = pointAt(e.pos);
    if ((k != kMid1 && k != kMid2) || !onEqWheel || e.dy == 0) return false;
    onEqWheel(k, e.dy < 0 ? 1 : -1);
    return true;
}

gemui::Pointer SpectrumView::pointerAt(gemui::Point p) const noexcept {
    return grabbed_ >= 0 || pointAt(p) >= 0 ? gemui::Pointer::Hand : gemui::Pointer::Arrow;
}

void Goniometer::clear() {
    mid_.fill(0);
    side_.fill(0);
    corr_ = 0;
    peak_ = 0;
    repaint();
}

// Correlation of left and right (rebuilt from mid and side): sum(l·r) / sqrt(sum(l²)·sum(r²)), smoothed 70/30 with
// the previous value; kept as it was during silence.
void Goniometer::push(const std::array<float, plugin::kScopeSamples>& mid,
                      const std::array<float, plugin::kScopeSamples>& side) {
    double lr = 0, ll = 0, rr = 0, top = 0;
    for (size_t i = 0; i < mid.size(); ++i) {
        const double m = std::isfinite(mid[i]) ? mid[i] : 0.0, s = std::isfinite(side[i]) ? side[i] : 0.0;
        const double l = m - s, rt = m + s;
        lr += l * rt;
        ll += l * l;
        rr += rt * rt;
        top = std::max({top, std::fabs(m), std::fabs(s)});
    }
    const double now = ll > 1e-9 && rr > 1e-9 ? lr / std::sqrt(ll * rr) : (ll + rr > 1e-9 ? 0.0 : corr_);
    corr_ = std::clamp(0.7 * corr_ + 0.3 * now, -1.0, 1.0);
    peak_ = std::max(top, peak_ * 0.95);
    const size_t from = mid.size() - kPoints;
    for (size_t i = 0; i < size_t(kPoints); ++i) {
        mid_[i] = mid[from + i];
        side_[i] = side[from + i];
    }
    repaint();
}

// One dot per sample: side across, mid upwards, scaled so that the decaying peak fills the square.
void Goniometer::paint(gemui::Painter& p) {
    const Rect r = bounds();
    // In Color (Indus, 20/11/2026 17:21): on black as the spectrum, the axes in dark grey, the dots in green.
    const bool colour = gemui::falconLook();
    p.fill(r, colour ? gemui::colors::kBlack : gemui::colors::kWhite);
    if (colour) engravedFrame(p, r);
    else p.frame(r, 2, gemui::colors::kBlack);
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    const gemui::Color axis = colour ? gemui::rgb(0x50, 0x50, 0x50) : gemui::colors::kBlack;
    const gemui::Color ink = colour ? gemui::rgb(0x50, 0xE0, 0x40) : gemui::colors::kBlack;
    const int cx = in.x + in.w / 2, cy = in.y + in.h / 2;
    // The axes: the mid up (M), the left and the right on the diagonals, dotted.
    for (int k = -in.h / 2; k < in.h / 2; k += 3) p.pixel(cx, cy + k, axis);
    for (int k = -in.w / 2; k < in.w / 2; k += 3) {
        p.pixel(cx + k, cy + k * in.h / std::max(1, in.w), axis);
        p.pixel(cx + k, cy - k * in.h / std::max(1, in.w), axis);
    }
    const double scale = (std::min(in.w, in.h) / 2.0 - 2) / std::max(peak_ * 1.05, 0.05);
    gemui::ClipScope clip(p, in);
    for (int i = 0; i < kPoints; ++i) {
        const int x = cx + int(std::lround(side_[size_t(i)] * scale)), y = cy - int(std::lround(mid_[size_t(i)] * scale));
        p.pixel(x, y, ink);
    }
}

void CorrelationBar::set(double c) {
    c = std::clamp(std::isfinite(c) ? c : 0.0, -1.0, 1.0);
    if (std::fabs(c - c_) < 1e-4) return;
    c_ = c;
    repaint();
}

void CorrelationBar::paint(gemui::Painter& p) {
    const Rect r = bounds();
    // In Color: on dark grey as the other levels, green towards +1 (mono), yellow near 0, red below it (out of
    // phase); the 0 mark in white.
    const bool colour = gemui::falconLook();
    p.fill(r, colour ? gemui::rgb(0x30, 0x30, 0x30) : gemui::colors::kWhite);
    p.frame(r, 2, gemui::colors::kBlack);
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    const int mid = in.x + in.w / 2;
    const int at = in.x + int(std::lround((c_ + 1) / 2 * (in.w - 1)));
    const gemui::Color bar = !colour      ? gemui::colors::kBlack
                             : c_ < 0     ? gemui::rgb(0xE0, 0x20, 0x20)
                             : c_ < 0.3   ? gemui::rgb(0xF0, 0xD0, 0x20)
                                          : gemui::rgb(0x30, 0xD0, 0x30);
    p.fill({std::min(mid, at), in.y + 2, std::abs(at - mid) + 1, in.h - 4}, bar);
    p.fill({mid, in.y, 1, in.h}, colour ? gemui::colors::kPaper : gemui::colors::kBlack);  // 0
}

// ------------------------------------------------------------------------------------------- panel

MasteringPanel::MasteringPanel(MainWindow& main) : m_(main) {
    build();
    wire();
}

// Rows from kItemSpecs: a logarithmic parameter's slider runs over kLogPositions positions, a linear one over the
// parameter's own range.
void MasteringPanel::build() {
    for (int f = 0; f < kFrames; ++f) frames_[size_t(f)].setLegend(kFrameLegends[f]);
    frames_[kSendB].setHint("(Reverb B)");
    for (int i = 0; i < kItems; ++i) {
        const ItemSpec& s = kItemSpecs[i];
        Row& row = rows_[size_t(i)];
        row.label.setText(s.label);
        row.label.setTip(s.tip);
        if (s.check) {
            row.check.setCheckLook(true);
            row.check.setId(idOf(s.g));
            row.check.setTip(s.tip);
            continue;
        }
        const plugin::ParamSpec& sp = spec(s.g);
        if (sp.scale == plugin::ParamScale::Log) row.slider.setRange(0, kLogPositions, 1);
        else row.slider.setRange(sp.min, sp.max, sp.step > 0 ? sp.step : std::pow(10.0, -s.decimals));
        row.slider.setTip(s.tip);
        row.slider.setId(idOf(s.g));
        row.field.setMinChars(s.chars);
        row.field.setUnit(s.unit);
    }
    sendB_.label.setText("Send B");
    sendB_.slider.setRange(0, 100, 1);
    sendB_.slider.setTip(kSendBTip);
    sendB_.slider.setId("fxSendB");
    sendB_.field.setMinChars(5);
    sendB_.field.setUnit(" %");
    limitGr_.setTip("Gain reduction of the limiter: the further left the bar, the more it lowers the level\nA click shows "
                    "the other one, the bar or the needle (also Settings > Reduction meter)");
    limitGr_.setId("fxLimitGr");
    for (int b = 0; b < 3; ++b) {
        bandGr_[size_t(b)].setTip("Gain reduction of this band of the multiband compressor\nA click shows the other "
                                  "one, the bar or the needle (also Settings > Reduction meter)");
        bandGr_[size_t(b)].setId("fxBandGr" + std::to_string(b + 1));
    }
    // A click: the bar or the needle, as in every effects window (Indus, 23/11/2026).
    for (ReductionMeter* g : {&limitGr_, &bandGr_[0], &bandGr_[1], &bandGr_[2]})
        g->onClick = [this, g] {
            m_.host_.setPreference("reductionMeter", g->needle() ? "bar" : "needle");
            m_.refresh();
        };
    spectrum_.setTip("Spectrum of the output, 20 Hz to 20 kHz, 0 to -90 dB; dotted lines at 100 Hz, 1 kHz, 10 kHz, "
                     "-30 and -60 dB");
    gonio_.setTip("Goniometer: the mid upwards, the side across; a mono sound draws a vertical line");
    corr_.setTip("Phase correlation: +1 mono, 0 wide, -1 in opposite phase (it disappears in mono)");
    spectrum_.clear();
    showEq_.setId("fxAnalyserEq");
    showEq_.setTip("Shows the curve of the EQ over the spectrum; drag its points to set the EQ (wheel over a mid: its Q)");
    showMulti_.setId("fxAnalyserMulti");
    showMulti_.setTip("Shows the crossovers and the gain reduction of each band of the multiband over the spectrum");
    showEq_.setChecked(m_.host_.prefOn("analyserEq", true));
    showMulti_.setChecked(m_.host_.prefOn("analyserMulti", true));
    orderLab_.setTip("Order of the stages: pick the stage of each place in its menu, or drag one onto another; the "
                     "Limiter stays last");
    limiterLast_.setDim(true);
    for (int k = 0; k < 3; ++k) {
        // A pop-up menu per place, as the places of the Chain (Indus, 21/11/2026 03:21).
        orderBtn_[size_t(k)].setPopup(true);
        orderBtn_[size_t(k)].setId("fxMOrder" + std::to_string(k + 1));
        orderBtn_[size_t(k)].setTip("The stage this place plays: the one picked swaps with it (or drag onto another "
                                    "place); the main output goes through them in this order, then the Limiter");
    }
}

void MasteringPanel::addTo(gemui::Widget& window) {
    for (gemui::GroupBox& f : frames_) window.add(f);
    for (int i = 0; i < kItems; ++i) {
        Row& row = rows_[size_t(i)];
        window.add(row.label);
        if (kItemSpecs[i].check) window.add(row.check);
        else {
            window.add(row.slider);
            window.add(row.field);
        }
    }
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&sendB_.label, &sendB_.slider, &sendB_.field,
                                                                  &labLimitGr_, &limitGr_, &spectrum_, &gonio_, &corr_,
                                                                  &showEq_, &showMulti_, &orderLab_,
                                                                  &orderSep_[0], &orderSep_[1], &limiterLast_,
                                                                  &orderBtn_[0], &orderBtn_[1], &orderBtn_[2]})
        window.add(*w);
    for (gemui::Label& l : labBand_) window.add(l);
    for (int b = 0; b < 3; ++b) {
        window.add(labGr_[size_t(b)]);
        window.add(bandGr_[size_t(b)]);
    }
    for (DottedRule& r : rules_) window.add(r);
    setShown(false);
}

std::vector<gemui::Widget*> MasteringPanel::frameWidgets(int f) {
    std::vector<gemui::Widget*> ws = {&frames_[size_t(f)]};
    for (int i = 0; i < kItems; ++i) {
        if (kItemSpecs[i].frame != f) continue;
        Row& row = rows_[size_t(i)];
        ws.push_back(&row.label);
        if (kItemSpecs[i].check) ws.push_back(&row.check);
        else ws.insert(ws.end(), {&row.slider, &row.field});
    }
    // The names of the bands and the rules between them: 4 and 5 in EQ, 3 and 4 in MULTIBAND COMPRESSOR.
    if (f == kEq)
        for (int k = 0; k < 5; ++k) {
            if (k < 4) ws.push_back(&labBand_[size_t(k)]);
            ws.push_back(&rules_[size_t(k)]);
        }
    if (f == kMulti) {
        for (int b = 0; b < 3; ++b)
            ws.insert(ws.end(), {&labBand_[size_t(4 + b)], &labGr_[size_t(b)], &bandGr_[size_t(b)]});
        for (int k = 5; k < 9; ++k) ws.push_back(&rules_[size_t(k)]);
    }
    if (f == kLimiter) ws.insert(ws.end(), {&labLimitGr_, &limitGr_});
    if (f == kSendB) ws.insert(ws.end(), {&sendB_.label, &sendB_.slider, &sendB_.field});
    if (f == kAnalyser) ws.insert(ws.end(), {&spectrum_, &gonio_, &corr_, &showEq_, &showMulti_});
    return ws;
}

void MasteringPanel::setShown(bool on) {
    shown_ = on;
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&orderLab_, &orderSep_[0], &orderSep_[1],
                                                                  &limiterLast_, &orderBtn_[0], &orderBtn_[1],
                                                                  &orderBtn_[2]})
        w->setVisible(on);
    for (int f = 0; f < kFrames; ++f)
        for (gemui::Widget* w : frameWidgets(f)) w->setVisible(on);
}

void MasteringPanel::wire() {
    for (int i = 0; i < kItems; ++i) {
        const ItemSpec& s = kItemSpecs[i];
        Row& row = rows_[size_t(i)];
        if (s.check) {
            row.check.onClick = [this, i] {
                const Global g = kItemSpecs[i].g;
                if (live(i)) m_.set(g, m_.iv(g) != 0 ? 0.0f : 1.0f);
            };
            continue;
        }
        m_.bindSlider(row.slider, [this, i](double pos) { setItem(i, ofPosition(i, pos)); });
        row.field.onCommit = [this, i](const std::string& t) {
            size_t used = 0;
            const double raw = gemui::readDecimal(t, &used);
            if (used == 0 || !std::isfinite(raw) || !live(i)) return false;
            setItem(i, raw);
            return true;
        };
    }
    // The focused track's Send B: one undo step per drag or typed value, like its Send.
    m_.bindSlider(sendB_.slider, [this](double v) {
        setSendB(v, sendBArmed_);
        sendBArmed_ = false;
    });
    sendB_.slider.onGestureStart = [this, start = sendB_.slider.onGestureStart] {
        sendBArmed_ = true;
        start();
    };
    sendB_.field.onCommit = [this](const std::string& t) {
        size_t used = 0;
        const double raw = gemui::readDecimal(t, &used);
        if (used == 0 || !std::isfinite(raw) || m_.mode3()) return false;
        const double v = std::clamp(std::round(raw), 0.0, 100.0);
        if (int(v) != m_.iv(m_.cur_, plugin::Track::SendB)) setSendB(v, true);
        return true;
    };
    wireSpectrum();
    wireOrder();
}

namespace {
constexpr const char* kStageNames[3] = {"EQ", "Multiband", "Width"};
}

void MasteringPanel::setOrder(const std::array<uint8_t, 3>& order) {
    if (m_.mode3()) return;
    m_.host_.editExtras([&order](plugin::NonParamState& s) { s.global.strip.order = ymengine::masterStageOrder(order); });
    m_.pullExtras();
    m_.refresh();
}

// A stage's button dragged onto another: the two swap, as the places of a Chain.
void MasteringPanel::wireOrder() {
    for (int k = 0; k < 3; ++k) {
        gemui::Button& b = orderBtn_[size_t(k)];
        // Its menu: the three stages, the current one checked; another one picked swaps with it, as a place of
        // the Chain (FxWindow::placeMenu).
        b.onClick = [this, k] {
            if (m_.mode3()) return;
            const std::array<uint8_t, 3> now = ymengine::masterStageOrder(m_.extras_.global.strip.order);
            std::vector<gemui::MenuItem> items;
            for (uint8_t st = 0; st < 3; ++st) {
                gemui::MenuItem it;
                it.label = kStageNames[st];
                it.pick = [this, k, st] {
                    std::array<uint8_t, 3> o = ymengine::masterStageOrder(m_.extras_.global.strip.order);
                    const auto at = std::find(o.begin(), o.end(), st);
                    if (at == o.end() || *at == o[size_t(k)]) return;
                    std::swap(*at, o[size_t(k)]);
                    setOrder(o);
                };
                items.push_back(std::move(it));
            }
            m_.popup(orderBtn_[size_t(k)], std::move(items), int(now[size_t(k)]));
        };
        b.onDragMove = [this, k](gemui::Point at) {
            if (m_.mode3()) return;
            if (orderDrag_ != k) {
                orderDrag_ = k;
                const Rect r = orderBtn_[size_t(k)].bounds();
                orderGrab_ = {std::clamp(at.x - r.x, 0, r.w), std::clamp(at.y - r.y, 0, r.h)};
            }
            orderAt_ = at;
            int t = -1;
            for (int j = 0; j < 3; ++j)
                if (j != k && orderBtn_[size_t(j)].bounds().contains(at)) t = j;
            if (t != orderDrop_) {
                if (orderDrop_ >= 0) orderBtn_[size_t(orderDrop_)].setOn(false);
                orderDrop_ = t;
                if (t >= 0) orderBtn_[size_t(t)].setOn(true);
            }
            if (gemui::Widget* w = orderBtn_[0].parent()) w->repaint();
        };
        b.onDragDrop = [this, k](gemui::Point) {
            if (orderDrag_ != k || orderDrop_ < 0) return;
            std::array<uint8_t, 3> o = ymengine::masterStageOrder(m_.extras_.global.strip.order);
            std::swap(o[size_t(k)], o[size_t(orderDrop_)]);
            setOrder(o);
        };
        b.onDragEnd = [this] {
            if (orderDrop_ >= 0) orderBtn_[size_t(orderDrop_)].setOn(false);
            orderDrop_ = orderDrag_ = -1;
            if (gemui::Widget* w = orderBtn_[0].parent()) w->repaint();
        };
    }
}

void MasteringPanel::paintOver(gemui::Painter& p) const {
    if (orderDrag_ < 0) return;
    const Rect b = orderBtn_[size_t(orderDrag_)].bounds();
    const Rect r{orderAt_.x - orderGrab_.x, orderAt_.y - orderGrab_.y, b.w, b.h};
    const gemui::Color ink = gemui::colors::kBlack;
    for (int x = r.x; x < r.right(); ++x)
        for (const int y : {r.y, r.y + 1, r.bottom() - 2, r.bottom() - 1})
            if ((x + y) % 2 == 0) p.pixel(x, y, ink);
    for (int y = r.y + 2; y < r.bottom() - 2; ++y)
        for (const int x : {r.x, r.x + 1, r.right() - 2, r.right() - 1})
            if ((x + y) % 2 == 0) p.pixel(x, y, ink);
}

namespace {
// The item of a parameter in kItemSpecs.
int itemOf(Global g) {
    for (int i = 0; i < MasteringPanel::kItems; ++i)
        if (kItemSpecs[i].g == g) return i;
    return -1;
}
// The frequency and gain parameters of a point of the curve (Count: none).
std::pair<Global, Global> pointParams(int k) {
    switch (k) {
        case SpectrumView::kLowCut: return {Global::MEqLowCutHz, Global::Count};
        case SpectrumView::kLowShelf: return {Global::MEqLowHz, Global::MEqLowGain};
        case SpectrumView::kMid1: return {Global::MEqMid1Hz, Global::MEqMid1Gain};
        case SpectrumView::kMid2: return {Global::MEqMid2Hz, Global::MEqMid2Gain};
        case SpectrumView::kHighShelf: return {Global::MEqHighHz, Global::MEqHighGain};
        default: return {Global::Count, Global::Count};
    }
}
}  // namespace

// The analyser's check boxes (preferences) and the points of the EQ curve: a drag sets the frequency and the
// gain of its point, one host gesture per parameter for the whole drag; the wheel over a mid moves its Q by 10 %.
void MasteringPanel::wireSpectrum() {
    showEq_.onChange = [this](bool on) {
        m_.host_.setPreference("analyserEq", on ? "1" : "0");
        updateOverlay();
    };
    showMulti_.onChange = [this](bool on) {
        m_.host_.setPreference("analyserMulti", on ? "1" : "0");
        updateOverlay();
    };
    spectrum_.onEqGrab = [this](int k) {
        if (m_.mode3() || m_.iv(Global::MEq) == 0) return;
        eqDrag_ = k;
        m_.holdGestures_ = true;
    };
    spectrum_.onEqMove = [this](int k, double hz, double db) {
        if (eqDrag_ != k) return;
        const auto [fg, gg] = pointParams(k);
        if (fg != Global::Count) setItem(itemOf(fg), std::round(hz));
        if (gg != Global::Count) setItem(itemOf(gg), std::round(db * 10) / 10);
    };
    spectrum_.onEqRelease = [this] {
        if (eqDrag_ < 0) return;
        eqDrag_ = -1;
        m_.endHeldGestures();
    };
    spectrum_.onEqWheel = [this](int k, double steps) {
        if (m_.mode3() || m_.iv(Global::MEq) == 0) return;
        const Global q = k == SpectrumView::kMid1 ? Global::MEqMid1Q : Global::MEqMid2Q;
        setItem(itemOf(q), std::round(double(m_.pv(q)) * std::pow(1.1, steps) * 10) / 10);
    };
}

// The spectrum's overlay: the strip's settings, the check boxes, the bands' reduction as their meters show it.
void MasteringPanel::updateOverlay() {
    SpectrumView::Overlay o;
    o.showEq = showEq_.checked() && !m_.mode3();
    o.showMulti = showMulti_.checked() && !m_.mode3();
    o.strip = plugin::toGlobal(m_.values_, {}).strip;
    for (int b = 0; b < 3; ++b) o.reduction[size_t(b)] = o.strip.multi ? bandGr_[size_t(b)].level() : 0.0;
    spectrum_.setOverlay(o);
}

void MasteringPanel::setSendB(double v, bool undo) {
    if (m_.mode3()) return;
    if (undo) {
        UndoEntry e;
        e.kind = UndoEntry::Kind::Mix;
        m_.host_.session().undo.push(m_.undoEntryLike(e));
    }
    m_.set(plugin::paramIndex(m_.cur_, plugin::Track::SendB), float(v));
}

// Usable: 16 to 64 ch, its stage on, its second switch on, and Mono bass only while Width is on.
bool MasteringPanel::live(int item) const noexcept {
    if (m_.mode3()) return false;
    const Global g = kItemSpecs[item].g;
    const Global stage = stageOf(g), sub = subOf(g);
    if (stage != Global::Count && m_.iv(stage) == 0) return false;
    if (sub != Global::Count && m_.iv(sub) == 0) return false;
    if (g == Global::MMonoBass && m_.iv(Global::MWidth) == 0) return false;
    return true;
}

double MasteringPanel::position(int item, double v) const noexcept {
    const plugin::ParamSpec& s = spec(kItemSpecs[item].g);
    v = std::clamp(std::isfinite(v) ? v : double(s.min), double(s.min), double(s.max));
    if (s.scale != plugin::ParamScale::Log) return v;
    const double t = std::log(v / s.min) / std::log(double(s.max) / s.min);
    return std::clamp(std::round(t * kLogPositions), 0.0, double(kLogPositions));
}

double MasteringPanel::ofPosition(int item, double pos) const noexcept {
    const plugin::ParamSpec& s = spec(kItemSpecs[item].g);
    if (s.scale != plugin::ParamScale::Log) return pos;
    const double t = std::clamp(pos, 0.0, double(kLogPositions)) / kLogPositions;
    return s.min * std::pow(double(s.max) / s.min, t);
}

std::string MasteringPanel::text(int item, double v) const {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", kItemSpecs[item].decimals, v);
    std::string s = buf;
    if (s == "-0" || s == "-0.0") s = s.substr(1);
    return s + kItemSpecs[item].unit;
}

void MasteringPanel::setItem(int item, double v) {
    const plugin::ParamSpec& s = spec(kItemSpecs[item].g);
    m_.set(kItemSpecs[item].g, plugin::clampToSpec(s, float(v)));
}

// Every row from the parameters (a held slider and a field being typed left alone), greyed out where not live.
void MasteringPanel::refresh() {
    if (!shown_) return;
    const bool off = m_.mode3();
    for (int i = 0; i < kItems; ++i) {
        const ItemSpec& s = kItemSpecs[i];
        Row& row = rows_[size_t(i)];
        const bool on = live(i);
        row.label.setDim(!on);
        if (s.check) {
            const bool set = m_.iv(s.g) != 0;
            row.check.setOn(set);
            row.check.setText(set ? "On" : "Off");
            row.check.setEnabled(on);
            row.check.setTip(off ? kOffWhy : s.tip);
            continue;
        }
        const double v = double(plugin::value(m_.values_, s.g));
        row.slider.setEnabled(on);
        row.slider.setTip(off ? kOffWhy : s.tip);
        row.field.setDim(!on);
        if (m_.dragging_ != &row.slider) row.slider.setValue(position(i, v));
        if (!row.field.editing()) row.field.setText(text(i, v));
    }
    const int sb = m_.iv(m_.cur_, plugin::Track::SendB);
    if (m_.dragging_ != &sendB_.slider) sendB_.slider.setValue(sb);
    if (!sendB_.field.editing()) sendB_.field.setText(std::to_string(int(std::lround(sendB_.slider.value()))) + " %");
    sendB_.slider.setEnabled(!off);
    sendB_.slider.setTip(off ? kOffWhy : kSendBTip);
    sendB_.label.setDim(off);
    sendB_.field.setDim(off);
    labLimitGr_.setDim(off || m_.iv(Global::MLimiter) == 0);
    for (gemui::Label& l : labBand_) l.setDim(off || m_.iv(Global::MMulti) == 0);
    showEq_.setChecked(m_.host_.prefOn("analyserEq", true));
    showMulti_.setChecked(m_.host_.prefOn("analyserMulti", true));
    const bool needle = m_.host_.preference("reductionMeter", "bar") == "needle";
    for (ReductionMeter* g : {&limitGr_, &bandGr_[0], &bandGr_[1], &bandGr_[2]}) g->setNeedle(needle);
    const std::array<uint8_t, 3> order = ymengine::masterStageOrder(m_.extras_.global.strip.order);
    // A stage switched off greyed in its place, still picked and dragged (Indus, 23/11/2026).
    constexpr std::array<Global, 3> kStageOn = {Global::MEq, Global::MMulti, Global::MWidth};
    for (int k = 0; k < 3; ++k) {
        orderBtn_[size_t(k)].setText(kStageNames[order[size_t(k)]]);
        orderBtn_[size_t(k)].setEnabled(!off);
        orderBtn_[size_t(k)].setLookOff(!off && m_.iv(kStageOn[order[size_t(k)]]) == 0);
    }
    orderLab_.setDim(off);
    updateOverlay();
}

// The meters of the limiter and the bands (0 while their stage is off), then the analyser.
void MasteringPanel::refreshStatus(const plugin::EngineStatus& t) {
    if (!shown_) return;
    const bool off = m_.mode3();
    limitGr_.push(!off && m_.iv(Global::MLimiter) != 0 ? t.limiterReduction : 0.0);
    for (int b = 0; b < 3; ++b)
        bandGr_[size_t(b)].push(!off && m_.iv(Global::MMulti) != 0 ? t.bandReduction[size_t(b)] : 0.0);
    spectrum_.push(t.scope, t.sampleRate);
    updateOverlay();
    gonio_.push(t.scope, t.scopeSide);
    corr_.set(gonio_.correlation());
}

bool MasteringPanel::frameShown(int f, bool compact) const noexcept {
    if (!compact) return true;
    switch (f) {
        case kEq: return m_.iv(Global::MEq) != 0;
        case kMulti: return m_.iv(Global::MMulti) != 0;
        case kWidth: return m_.iv(Global::MWidth) != 0;
        case kLimiter: return m_.iv(Global::MLimiter) != 0;
        case kSendB: return m_.iv(Global::ReverbB) != 0;
        default: return true;
    }
}

// A row of a band in EQ or MULTIBAND COMPRESSOR, its short name after the band's: the frequency of the low
// cut, the EQ's bands, the compressor's three bands.
namespace {
bool indented(int item) noexcept { return (item >= 2 && item <= 12) || (item >= 16 && item <= 24); }
}  // namespace

// Frames as wide as the widest row; the columns of kColumns side by side, ending together, ANALYSER under them.
std::pair<double, double> MasteringPanel::layout(double x0, double y0, double minW, bool compact) {
    double labW = std::max(labLimitGr_.naturalWidth(), sendB_.label.naturalWidth()), valW = 0, btnW = 0;
    // The rows of a band: its name in a column of bandW, their short names after it.
    double bandW = 0, shortW = 0;
    for (const gemui::Label& l : labBand_) bandW = std::max(bandW, l.naturalWidth());
    bandW += kGap;
    for (const gemui::Label& l : labGr_) shortW = std::max(shortW, l.naturalWidth());
    for (int i = 0; i < kItems; ++i)
        if (indented(i)) shortW = std::max(shortW, rows_[size_t(i)].label.naturalWidth());
    labW = std::max(labW, bandW + shortW);
    for (int i = 0; i < kItems; ++i) {
        if (indented(i)) continue;
        labW = std::max(labW, rows_[size_t(i)].label.naturalWidth());
        if (kItemSpecs[i].check)
            for (const char* t : {"On", "Off"}) btnW = std::max(btnW, rows_[size_t(i)].check.widthFor(t));
        else valW = std::max(valW, rows_[size_t(i)].field.naturalWidth());
    }
    valW = std::max(valW, sendB_.field.naturalWidth());
    double frameW = kFrameInset + labW + kGap + std::max(kSliderW + kGap + valW, btnW) + kFrameInset;
    for (const gemui::GroupBox& f : frames_) frameW = std::max(frameW, f.legendWidth() + 2 * kFrameInset);
    // The columns kept (Compact: a column whose frames are all folded left out).
    std::vector<std::vector<int>> columns;
    for (const std::vector<int>& c : kColumns) {
        std::vector<int> kept;
        for (const int f : c) {
            const bool on = shown_ && frameShown(f, compact);
            for (gemui::Widget* w : frameWidgets(f)) w->setVisible(on);
            if (on) kept.push_back(f);
        }
        if (!kept.empty()) columns.push_back(std::move(kept));
    }
    for (gemui::Widget* w : frameWidgets(kAnalyser)) w->setVisible(shown_);
    const size_t ncol = std::max<size_t>(columns.size(), 1);
    frameW = std::max(frameW, (minW - double(ncol - 1) * kColGap) / double(ncol));
    const double rowW = frameW - 2 * kFrameInset;
    const double sliderW = rowW - labW - valW - 2 * kGap;
    auto checkRow = [&](double x, double y, Row& row) {
        const double h = row.check.naturalHeight();
        row.label.setBox({x, y + (h - 16) / 2, labW, 16});
        row.check.setBox({x + labW + kGap, y, row.check.naturalWidth(), h});
        return h;
    };
    auto sliderRow = [&](double x, double y, gemui::Label& label, gemui::Widget& middle, gemui::Widget* value,
                         double h = 16) {
        label.setBox({x, y + (h - 16) / 2, labW, 16});
        middle.setBox({x + labW + kGap, y, sliderW, h});
        if (value) value->setBox({x + labW + kGap + sliderW + kGap, y + (h - 16) / 2, valW, 16});
        return h;
    };
    // EQ and MULTIBAND COMPRESSOR: groups of rows, a band's name on its first row, a dotted rule in the
    // middle of the 6 px added between two groups.
    auto groupsOf = [&](int f, double x, double y) {
        auto item = [&](int i) {
            Row& row = rows_[size_t(i)];
            const double h =
                kItemSpecs[i].check ? checkRow(x, y, row) : sliderRow(x, y, row.label, row.slider, &row.field);
            if (indented(i)) {
                const gemui::Box b = row.label.box();
                row.label.setBox({x + bandW, b.y, labW - bandW, 16});
            }
            y += h + kRowMargin;
        };
        int rule = f == kEq ? 0 : 5;
        auto gap = [&] {
            rules_[size_t(rule++)].setBox({x, y + kBandGap / 2 - 1, rowW, 1});
            y += kBandGap;
        };
        auto band = [&](int name, std::initializer_list<int> items) {
            gap();
            labBand_[size_t(name)].setBox({x, y, bandW - kGap, 16});
            for (const int i : items) item(i);
        };
        if (f == kEq) {
            item(0);   // EQ
            gap();
            item(1);   // Low cut
            item(2);   // its frequency
            band(0, {3, 4});
            band(1, {5, 6, 7});
            band(2, {8, 9, 10});
            band(3, {11, 12});
        } else {
            for (const int i : {13, 14, 15}) item(i);  // Multiband, the two crossovers
            for (int b = 0; b < 3; ++b) {
                band(4 + b, {16 + 3 * b, 17 + 3 * b, 18 + 3 * b});
                const double h = bandGr_[size_t(b)].needle() ? ReductionMeter::kNeedleH : 16;
                sliderRow(x, y, labGr_[size_t(b)], bandGr_[size_t(b)], nullptr, h);
                bandGr_[size_t(b)].place(bandGr_[size_t(b)].box());
                labGr_[size_t(b)].setBox({x + bandW, y + (h - 16) / 2, labW - bandW, 16});
                y += h + kRowMargin;
            }
            gap();
            item(25);  // Attack
            item(26);  // Release
        }
        return y;
    };
    auto rowsOf = [&](int f, double x, double y) {
        if (f == kEq || f == kMulti) return groupsOf(f, x, y);
        for (int i = 0; i < kItems; ++i) {
            if (kItemSpecs[i].frame != f) continue;
            Row& row = rows_[size_t(i)];
            y += (kItemSpecs[i].check ? checkRow(x, y, row) : sliderRow(x, y, row.label, row.slider, &row.field)) +
                 kRowMargin;
        }
        if (f == kLimiter) {  // the needle taller, as wide in every column
            y += sliderRow(x, y, labLimitGr_, limitGr_, nullptr, limitGr_.needle() ? ReductionMeter::kNeedleH : 16) +
                 kRowMargin;
            limitGr_.place(limitGr_.box());
        }
        if (f == kSendB) y += sliderRow(x, y, sendB_.label, sendB_.slider, &sendB_.field) + kRowMargin;
        return y;
    };
    // The order of the stages on a row above the frames.
    const double yStart = y0;
    {
        double ox = x0;
        const double bh = orderBtn_[0].naturalHeight();
        double bw = 0;
        for (const char* n : kStageNames) bw = std::max(bw, orderBtn_[0].widthFor(n));
        orderLab_.setBox({ox, y0 + (bh - 16) / 2, orderLab_.naturalWidth(), 16});
        ox += orderLab_.naturalWidth() + kGap;
        for (int k = 0; k < 3; ++k) {
            orderBtn_[size_t(k)].setBox({ox, y0, bw, bh});
            ox += bw + kGap;
            if (k < 2) {
                orderSep_[size_t(k)].setBox({ox, y0 + (bh - 16) / 2, orderSep_[size_t(k)].naturalWidth(), 16});
                ox += orderSep_[size_t(k)].naturalWidth() + kGap;
            }
        }
        limiterLast_.setBox({ox, y0 + (bh - 16) / 2, limiterLast_.naturalWidth(), 16});
        y0 += bh + kFrameGap;
    }
    double bottom = y0;
    std::vector<int> lasts;
    for (size_t c = 0; c < columns.size(); ++c) {
        const double x = x0 + double(c) * (frameW + kColGap);
        double y = y0;
        for (const int f : columns[c]) {
            const double top = y, h = rowsOf(f, x + kFrameInset, top + kTop) - kRowMargin + kBottom - top;
            frames_[size_t(f)].setBox({x, top, frameW, h});
            y = top + h + kFrameGap;
        }
        bottom = std::max(bottom, y - kFrameGap);
        lasts.push_back(columns[c].back());
    }
    for (const int f : lasts) {  // the columns end together
        const gemui::Box b = frames_[size_t(f)].box();
        frames_[size_t(f)].setBox({b.x, b.y, b.w, bottom - b.y});
    }
    const double contentW = std::max(minW, double(ncol) * frameW + double(ncol - 1) * kColGap);
    // ANALYSER: the spectrum, then the goniometer, square, and the correlation under it.
    const double top = columns.empty() ? y0 : bottom + kFrameGap;
    constexpr double kGonio = 112;
    const double inner = contentW - 2 * kFrameInset;
    const double specW = std::max(60.0, inner - kGonio - kColGap);
    spectrum_.setBox({x0 + kFrameInset, top + kTop, specW, kGonio + 22});
    const double gx = x0 + kFrameInset + specW + kColGap;
    gonio_.setBox({gx, top + kTop, kGonio, kGonio});
    const double cy = top + kTop + kGonio + 6;
    corr_.setBox({gx, cy, kGonio, 16});
    // The EQ and Multiband check boxes under the spectrum.
    const double ky = top + kTop + kGonio + 22 + 4;
    showEq_.setBox({x0 + kFrameInset, ky, double(showEq_.naturalWidth()), double(showEq_.naturalHeight())});
    showMulti_.setBox({x0 + kFrameInset + showEq_.naturalWidth() + 16, ky, double(showMulti_.naturalWidth()),
                       double(showMulti_.naturalHeight())});
    const double h = kTop + kGonio + 22 + 4 + showEq_.naturalHeight() + kBottom;
    frames_[kAnalyser].setBox({x0, top, contentW, h});
    return {contentW, top + h - yStart};
}

std::optional<Rect> MasteringPanel::rectOf(std::string_view id) const {
    auto shown = [](const gemui::Widget& w) { return w.visible() ? std::optional<Rect>(w.bounds()) : std::nullopt; };
    for (int f = 0; f < kFrames; ++f)
        if (id == kFrameIds[f]) return shown(frames_[size_t(f)]);
    for (int i = 0; i < kItems; ++i) {
        const std::string n = idOf(kItemSpecs[i].g);
        const Row& row = rows_[size_t(i)];
        if (id == n) return kItemSpecs[i].check ? shown(row.check) : shown(row.slider);
        if (!kItemSpecs[i].check && id == n + "v") return shown(row.field);
    }
    const std::pair<std::string_view, const gemui::Widget*> more[] = {
        {"fxSendB", &sendB_.slider}, {"fxSendBv", &sendB_.field}, {"fxLimitGr", &limitGr_},
        {"fxBandGr1", &bandGr_[0]},  {"fxBandGr2", &bandGr_[1]},  {"fxBandGr3", &bandGr_[2]},
        {"fxSpectrum", &spectrum_},  {"fxGonio", &gonio_},        {"fxCorrelation", &corr_},
        {"fxAnalyserEq", &showEq_},  {"fxAnalyserMulti", &showMulti_}, {"fxMOrder1", &orderBtn_[0]},
        {"fxMOrder2", &orderBtn_[1]}, {"fxMOrder3", &orderBtn_[2]}};
    for (const auto& [name, w] : more)
        if (id == name) return shown(*w);
    return std::nullopt;
}

const gemui::Slider* MasteringPanel::slider(std::string_view id) const noexcept {
    if (id == "fxSendB") return &sendB_.slider;
    for (int i = 0; i < kItems; ++i)
        if (!kItemSpecs[i].check && id == idOf(kItemSpecs[i].g)) return &rows_[size_t(i)].slider;
    return nullptr;
}

const gemui::ValueField* MasteringPanel::field(std::string_view id) const noexcept {
    if (id == "fxSendBv") return &sendB_.field;
    for (int i = 0; i < kItems; ++i)
        if (!kItemSpecs[i].check && id == idOf(kItemSpecs[i].g) + "v") return &rows_[size_t(i)].field;
    return nullptr;
}

const gemui::Button* MasteringPanel::button(std::string_view id) const noexcept {
    for (int i = 0; i < kItems; ++i)
        if (kItemSpecs[i].check && id == idOf(kItemSpecs[i].g)) return &rows_[size_t(i)].check;
    for (int k = 0; k < 3; ++k)
        if (id == "fxMOrder" + std::to_string(k + 1)) return &orderBtn_[size_t(k)];
    return nullptr;
}

// ------------------------------------------------------------------------------------------- presets (point 12)

int MasteringPanel::groups() noexcept { return int(groupTable().size()); }

std::string_view MasteringPanel::groupName(int group) noexcept {
    return group >= 0 && group < groups() ? groupTable()[size_t(group)].name : "Master FX";
}

std::vector<Global> MasteringPanel::groupParams(int group) {
    if (group >= 0 && group < groups()) return groupTable()[size_t(group)].params;
    std::vector<Global> all;
    for (const Group& g : groupTable()) all.insert(all.end(), g.params.begin(), g.params.end());
    all.push_back(Global::FxBypass);
    for (int k = 0; k < plugin::kFxChainPlaces; ++k) all.push_back(Global(int(Global::FxChain1) + k));
    return all;
}

// The values are written by parameter id, so that a preset survives a change of the parameters' order.
std::string MasteringPanel::presetText(const plugin::ParamValues& values, int group) {
    plugin::json::Value o = plugin::json::Value::object();
    o.set("block", plugin::json::Value(group < 0 ? std::string("all") : std::string(groupName(group))));
    plugin::json::Value v = plugin::json::Value::object();
    for (const Global g : groupParams(group)) v.set(spec(g).id, plugin::json::Value(double(plugin::value(values, g))));
    o.set("values", std::move(v));
    return plugin::json::dump(o);
}

int MasteringPanel::presetGroup(std::string_view text) {
    const std::optional<plugin::json::Value> v = plugin::json::parse(std::string(text));
    if (!v || !v->isObject() || !v->find("block") || !v->find("block")->isString() || !v->find("values")) return -2;
    const std::string& b = v->find("block")->string();
    if (b == "all") return -1;
    for (int g = 0; g < groups(); ++g)
        if (b == groupName(g)) return g;
    return -2;
}

// Each known global parameter is set inside its own host gesture (the host records it as automation), then the
// editor refreshes. Track parameters and unknown ids are ignored.
bool MasteringPanel::applyPreset(std::string_view text) {
    if (m_.mode3() || presetGroup(text) == -2) return false;
    const std::optional<plugin::json::Value> v = plugin::json::parse(std::string(text));
    const plugin::json::Value* vals = v->find("values");
    if (!vals->isObject()) return false;
    for (const auto& [id, x] : vals->members()) {
        const int index = plugin::findParam(id);
        if (index < 0 || index >= plugin::kGlobalParams || !x.isNumber()) continue;
        const float plain = plugin::clampToSpec(plugin::paramSpec(index), float(x.number()));
        m_.host_.beginGesture(index);
        m_.host_.setParam(index, plain);
        m_.host_.endGesture(index);
        m_.values_[size_t(index)] = m_.host_.param(index);
    }
    m_.refresh();
    return true;
}

}  // namespace stym::pluginui
