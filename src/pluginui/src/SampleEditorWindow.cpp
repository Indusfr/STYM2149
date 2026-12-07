// STYM2149 — pluginui: the SAMPLE EDITOR, see SampleEditorWindow.h
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/SampleEditorWindow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>

#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Menu.h"
#include "pluginui/IconData.h"
#include "plugincore/Digidrum.h"
#include "plugincore/DmaSample.h"
#include "plugincore/SteMemory.h"
#include "pluginui/Host.h"
#include "pluginui/MainWindow.h"
#include "ymengine/Dma.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Color;
using gemui::Painter;
using gemui::Rect;
using plugin::FrameRange;
using plugin::SampleBuf;

namespace {

namespace colors = gemui::colors;
constexpr Color kSelColor = gemui::rgb(0xC8, 0xC8, 0xC8);
constexpr Color kSecond = gemui::rgb(0x80, 0x80, 0x80);  // the second series of an overlaid lane
constexpr Color kMid = gemui::rgb(0xB0, 0xB0, 0xB0);     // the zero line
constexpr int kHandlePx = 4;
constexpr double kJointMs = 200;  // Listen to the joint: this much around it

// A series drawn in a lane: a channel of the bytes, or a Digidrum's 4-bit values.
struct Series {
    bool nibbles = false;
    int channel = 0;
    Color color = colors::kBlack;
};
struct Lane {
    std::vector<Series> series;
    std::string label;
};

double valueOf(const SampleDoc& d, const Series& s, uint32_t f) noexcept {
    if (s.nibbles) return f < d.nibbles.size() ? (d.nibbles[f] - 7.5) / 7.5 : 0;
    const size_t n = d.buf.channels < 2 ? 1 : 2;
    const size_t i = size_t(f) * n + size_t(s.channel);
    return i < d.buf.bytes.size() ? d.buf.bytes[i] / 128.0 : 0;
}

void dottedH(Painter& p, int x0, int x1, int y, Color c) {
    for (int x = x0; x < x1; x += 2) p.pixel(x, y, c);
}
void dottedV(Painter& p, int x, int y0, int y1, Color c) {
    for (int y = y0; y < y1; y += 2) p.pixel(x, y, c);
}

std::string msText(double ms) {
    char b[32];
    if (ms < 1000) std::snprintf(b, sizeof b, "%.1f ms", ms);
    else std::snprintf(b, sizeof b, "%.3f s", ms / 1000);
    return b;
}

// "12 345": thousands apart, as the status line shows frames.
std::string grouped(uint64_t v) {
    std::string s = std::to_string(v);
    for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), " ");
    return s;
}

}  // namespace

// ----------------------------------------------------------------------------------------------------- the lanes

namespace {

std::vector<Lane> lanesOf(const SampleDoc& d, SampleEditorWindow::Lanes mode) {
    using L = SampleEditorWindow::Lanes;
    std::vector<Lane> v;
    if (!d.ref.dma) {
        const Lane src{{{false, 0, colors::kBlack}}, "8-bit source"};
        const Lane mach{{{true, 0, colors::kBlack}}, "Machine: 4-bit values"};
        switch (mode) {
        case L::Two: v = {src, mach}; break;
        case L::Overlaid: v = {Lane{{{false, 0, kSecond}, {true, 0, colors::kBlack}}, "Source and machine"}}; break;
        case L::Source: v = {src}; break;
        case L::Machine: v = {mach}; break;
        }
        return v;
    }
    if (d.buf.channels < 2) return {Lane{{{false, 0, colors::kBlack}}, "Mono"}};
    if (mode == L::Overlaid) return {Lane{{{false, 1, kSecond}, {false, 0, colors::kBlack}}, "Left and right"}};
    return {Lane{{{false, 0, colors::kBlack}}, "Left"}, Lane{{{false, 1, colors::kBlack}}, "Right"}};
}

}  // namespace

// ------------------------------------------------------------------------------------------------------ the drawing

double SampleWaveView::frameAt(int x) const noexcept {
    const Rect r = bounds();
    const double span = std::max(1.0, w_.v1_ - w_.v0_);
    return w_.v0_ + (x - r.x - 1) * span / std::max(1, r.w - 2);
}

int SampleWaveView::xOf(double frame) const noexcept {
    const Rect r = bounds();
    const double span = std::max(1.0, w_.v1_ - w_.v0_);
    return r.x + 1 + int(std::lround((frame - w_.v0_) / span * (r.w - 2)));
}

int SampleWaveView::handleAt(int x) const noexcept {
    const SampleDoc& d = w_.doc_;
    const uint32_t n = d.buf.frames();
    if (n == 0) return kNone;
    const ymengine::SampleSpan part = ymengine::sampleSpan(d.part.start, d.part.end, n);
    const ymengine::SampleSpan lp = ymengine::loopSpan(part, d.part.loopStart, d.part.loopEnd);
    int best = kNone, dist = kHandlePx + 1;
    auto test = [&](int h, uint32_t f) {
        const int dx = std::abs(xOf(f) - x);
        if (dx < dist) best = h, dist = dx;
    };
    if (d.part.loop) {
        test(kLoopStart, lp.start);
        test(kLoopEnd, lp.end);
    }
    test(kStart, part.start);
    test(kEnd, part.end);
    return best;
}

int SampleWaveView::laneValueAt(int y, int* lane) const noexcept {
    const Rect r = bounds();
    const auto lanes = lanesOf(w_.doc_, w_.lanes_);
    const int k = int(lanes.size());
    const int h = (r.h - 2) / std::max(1, k);
    const int i = std::clamp((y - r.y - 1) / std::max(1, h), 0, k - 1);
    if (lane) *lane = i;
    const int mid = r.y + 1 + i * h + h / 2;
    const double v = double(mid - y) / std::max(1, h / 2 - 3);
    return int(std::lround(std::clamp(v, -1.0, 1.0) * 127));
}

gemui::Pointer SampleWaveView::pointerAt(gemui::Point p) const noexcept {
    if (w_.pencil_ && w_.v1_ - w_.v0_ <= (bounds().w - 2) / 2.0) return gemui::Pointer::Pencil;
    if (handleAt(p.x) != kNone) return gemui::Pointer::ResizeH;
    return gemui::Pointer::Crosshair;
}

void SampleWaveView::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kPaper);
    p.frame(r, 1, colors::kBlack);
    const Rect in{r.x + 1, r.y + 1, r.w - 2, r.h - 2};
    const SampleDoc& d = w_.doc_;
    const uint32_t n = d.buf.frames();
    if (n == 0) {
        p.text("Empty slot: Import a file, or drop one here", in.x + 8, in.y + in.h / 2 - 7, 14, colors::kHint);
        return;
    }
    const Rect old = p.clip();
    p.setClip(in);
    const double v0 = w_.v0_, v1 = w_.v1_, fpp = (v1 - v0) / in.w;
    // The selection, under everything.
    if (auto s = w_.selection()) {
        const int a = std::max(in.x, xOf(s->a)), b = std::min(in.right(), xOf(s->b));
        if (b > a) p.fill({a, in.y, b - a, in.h}, kSelColor);
    }
    const auto lanes = lanesOf(d, w_.lanes_);
    const int k = int(lanes.size()), h = in.h / k;
    for (int li = 0; li < k; ++li) {
        const Rect lr{in.x, in.y + li * h, in.w, li == k - 1 ? in.h - li * h : h};
        const int mid = lr.y + lr.h / 2;
        auto yOf = [&](double v) { return mid - int(std::lround(v * (lr.h / 2 - 3))); };
        dottedH(p, lr.x, lr.right(), mid, kMid);
        if (li > 0) dottedH(p, lr.x, lr.right(), lr.y, colors::kBlack);
        for (const Series& s : lanes[size_t(li)].series) {
            if (fpp < 1) {  // frames as steps, dots with the pencil
                int lastY = -1;
                for (auto f = uint32_t(std::max(0.0, std::floor(v0))); f < n && f <= uint32_t(v1); ++f) {
                    const int xa = std::max(in.x, xOf(f)), xb = std::min(in.right(), xOf(f + 1));
                    const int y = yOf(valueOf(d, s, f));
                    p.fill({xa, y, std::max(1, xb - xa), 1}, s.color);
                    if (lastY >= 0) p.fill({xa, std::min(lastY, y), 1, std::abs(lastY - y) + 1}, s.color);
                    lastY = y;
                    if (w_.pencil_ && xb - xa >= 6) p.fill({(xa + xb) / 2 - 2, y - 2, 5, 5}, s.color);
                }
                continue;
            }
            int lastY = yOf(valueOf(d, s, uint32_t(std::clamp(v0, 0.0, double(n - 1)))));
            for (int x = 0; x < in.w; ++x) {
                const auto a = uint32_t(std::max(0.0, v0 + x * fpp));
                if (a >= n) break;
                const uint32_t b = std::min(n, std::max(a + 1, uint32_t(std::max(0.0, v0 + (x + 1) * fpp))));
                double lo = 2, hi = -2;
                for (uint32_t f = a; f < b; ++f) {
                    const double v = valueOf(d, s, f);
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                }
                int ya = yOf(hi), yb = yOf(lo);
                if (fpp < 4) ya = std::min(ya, lastY), yb = std::max(yb, lastY);
                p.fill({in.x + x, ya, 1, yb - ya + 1}, s.color);
                lastY = yOf(valueOf(d, s, b - 1));
            }
        }
        p.text(lanes[size_t(li)].label, lr.x + 4, lr.y + 3, 8, colors::kHint, 0, gemui::Face::kSmall);
    }
    // The part played: the frames outside it paler; Start and End as grey lines with a flag at the bottom.
    const ymengine::SampleSpan part = ymengine::sampleSpan(d.part.start, d.part.end, n);
    const int ps = xOf(part.start), pe = xOf(part.end);
    if (ps > in.x) p.shade({in.x, in.y, ps - in.x, in.h}, colors::kPaper, 0.55);
    if (pe < in.right()) p.shade({pe, in.y, in.right() - pe, in.h}, colors::kPaper, 0.55);
    for (const int x : {ps, pe}) {
        p.fill({x, in.y, 1, in.h}, colors::kShadow);
        const bool left = x == ps;
        for (int i = 0; i < 7; ++i)
            p.fill({left ? x : x - 7 + i, in.bottom() - 1 - i, 7 - i, 1}, colors::kShadow);
    }
    // The loop: dotted black lines with a flag at the top.
    if (d.part.loop) {
        const ymengine::SampleSpan lp = ymengine::loopSpan(part, d.part.loopStart, d.part.loopEnd);
        for (const uint32_t f : {lp.start, lp.end}) {
            const int x = xOf(f);
            dottedV(p, x, in.y, in.bottom(), colors::kBlack);
            const bool left = f == lp.start;
            for (int i = 0; i < 8; ++i) p.fill({left ? x : x - 8 + i, in.y + i, 8 - i, 1}, colors::kBlack);
        }
    }
    // The cursor, then the play head.
    if (w_.cursor_ >= v0 && w_.cursor_ <= v1) p.fill({xOf(w_.cursor_), in.y, 1, in.h}, colors::kBlack);
    if (w_.head_ >= v0 && w_.head_ <= v1) {
        const int hx = xOf(w_.head_);
        if (gemui::falconLook() || gemui::prototypeLook()) {
            p.fill({hx, in.y, 2, in.h}, colors::kGreen);
        } else {  // monochrome (Indus, 02/12/2026, choice D): black, a triangle at the top
            const Rect clip = p.clip();
            p.setClip(clip.intersect(in));
            p.fill({hx, in.y, 2, in.h}, colors::kBlack);
            for (int i = 0; i < 7; ++i) p.fill({hx - 6 + i, in.y + i, 14 - 2 * i, 1}, colors::kBlack);
            p.setClip(clip);
        }
    }
    p.setClip(old);
}

void SampleWaveView::mouseDown(const gemui::MouseEvent& e) {
    const SampleDoc& d = w_.doc_;
    const uint32_t n = d.buf.frames();
    if (n == 0) return;
    // The pencil, once a frame takes two pixels or more.
    if (w_.pencil_ && w_.v1_ - w_.v0_ <= (bounds().w - 2) / 2.0) {
        drag_ = Drag::Pencil;
        penFrame_ = uint32_t(std::clamp(frameAt(e.pos.x), 0.0, double(n - 1)));
        penValue_ = laneValueAt(e.pos.y, &penLane_);
        w_.penBegin();
        w_.penDraw(penFrame_, penValue_, penFrame_, penValue_, penLane_);
        return;
    }
    handle_ = e.mods.shift ? kNone : handleAt(e.pos.x);
    if (handle_ != kNone) {
        drag_ = Drag::Handle;
        return;
    }
    drag_ = Drag::Select;
    const double f = std::clamp(frameAt(e.pos.x), 0.0, double(n));
    if (e.mods.shift) {  // the selection extended from its far end
        const auto s = w_.selection();
        const double a = s ? s->a : w_.cursor_, b = s ? s->b : w_.cursor_;
        anchor_ = std::abs(f - a) < std::abs(f - b) ? b : a;
        w_.select(uint32_t(std::lround(std::min(anchor_, f))), uint32_t(std::lround(std::max(anchor_, f))));
        return;
    }
    anchor_ = f;
    w_.setCursor(uint32_t(std::lround(f)));
}

void SampleWaveView::mouseDrag(const gemui::MouseEvent& e) {
    const uint32_t n = w_.doc_.buf.frames();
    const double f = std::clamp(frameAt(e.pos.x), 0.0, double(n));
    switch (drag_) {
    case Drag::Select:
        w_.select(uint32_t(std::lround(std::min(anchor_, f))), uint32_t(std::lround(std::max(anchor_, f))));
        w_.cursor_ = uint32_t(std::lround(anchor_));
        break;
    case Drag::Handle: w_.handleDrag(handle_, f); break;
    case Drag::Pencil: {
        const auto pf = uint32_t(std::clamp(f, 0.0, double(n ? n - 1 : 0)));
        const int v = laneValueAt(e.pos.y, nullptr);
        w_.penDraw(penFrame_, penValue_, pf, v, penLane_);
        penFrame_ = pf;
        penValue_ = v;
        break;
    }
    case Drag::None: break;
    }
}

void SampleWaveView::mouseUp(const gemui::MouseEvent&) {
    if (drag_ == Drag::Pencil) w_.penEnd();
    if (drag_ == Drag::Handle) w_.handleDone();
    drag_ = Drag::None;
}

// A lost release, a modal box or the window closed: the pencil's or the handle's step is made, as at a release, so that
// no edit is left without its undo step and no stale start is kept for the next gesture (review 22/11/2026, R9).
void SampleWaveView::mouseCancel() {
    if (drag_ == Drag::Pencil) w_.penEnd();
    if (drag_ == Drag::Handle) w_.handleDone();
    drag_ = Drag::None;
}

void SampleWaveView::mouseDoubleClick(const gemui::MouseEvent&) {
    if (!w_.pencil_) w_.selectAll();
}

bool SampleWaveView::mouseWheel(const gemui::WheelEvent& e) {
    if (w_.doc_.buf.frames() == 0) return false;
    const double d = e.dy != 0 ? e.dy : e.dx;
    if (e.mods.shift || e.dx != 0) {
        w_.scrollTo(w_.v0_ + d / 40 * (w_.v1_ - w_.v0_) / 8);
        return true;
    }
    w_.zoom(d > 0 ? 1.25 : 0.8, frameAt(e.pos.x));
    return true;
}

// ----------------------------------------------------------------------------------------------- overview, ruler

void SampleOverview::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kPaper);
    p.frame(r, 1, colors::kBlack);
    const SampleDoc& d = w_.doc_;
    const uint32_t n = d.buf.frames();
    if (n == 0) return;
    const int w = r.w - 2, mid = r.y + r.h / 2;
    const double fpp = double(n) / w;
    const size_t ch = d.buf.channels < 2 ? 1 : 2;
    for (int x = 0; x < w; ++x) {
        int hi = 0;
        const auto a = uint32_t(x * fpp), b = std::min(n, std::max(a + 1, uint32_t((x + 1) * fpp)));
        for (size_t i = size_t(a) * ch; i < size_t(b) * ch; ++i) hi = std::max(hi, std::abs(int(d.buf.bytes[i])));
        const int hh = hi * (r.h / 2 - 2) / 128;
        p.fill({r.x + 1 + x, mid - hh, 1, 2 * hh + 1}, colors::kBlack);
    }
    const int a = r.x + 1 + int(w_.v0_ / fpp), b = r.x + 1 + int(std::ceil(w_.v1_ / fpp));
    p.shade({r.x + 1, r.y + 1, std::max(0, a - r.x - 1), r.h - 2}, colors::kPaper, 0.6);
    p.shade({b, r.y + 1, std::max(0, r.right() - 1 - b), r.h - 2}, colors::kPaper, 0.6);
    p.frame({a, r.y, std::max(3, b - a), r.h}, 2, colors::kBlack);
}

void SampleOverview::mouseDown(const gemui::MouseEvent& e) {
    const uint32_t n = w_.doc_.buf.frames();
    if (n == 0) return;
    const Rect r = bounds();
    const double f = (e.pos.x - r.x - 1) * double(n) / std::max(1, r.w - 2);
    // Inside the frame: dragged by where it was taken; outside: centred on the press.
    grab_ = f >= w_.v0_ && f <= w_.v1_ ? f - w_.v0_ : (w_.v1_ - w_.v0_) / 2;
    w_.scrollTo(f - grab_);
}

void SampleOverview::mouseDrag(const gemui::MouseEvent& e) {
    const uint32_t n = w_.doc_.buf.frames();
    if (n == 0) return;
    const Rect r = bounds();
    w_.scrollTo((e.pos.x - r.x - 1) * double(n) / std::max(1, r.w - 2) - grab_);
}

void SampleRuler::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kPaper);
    p.fill({r.x, r.bottom() - 1, r.w, 1}, colors::kBlack);
    const SampleDoc& d = w_.doc_;
    if (d.buf.frames() == 0 || d.rateHz <= 0) return;
    const double v0 = w_.v0_, v1 = w_.v1_, span = std::max(1.0, v1 - v0), inner = r.w - 2;
    // The unit in frames, then a tick every 1, 2 or 5 of its powers of ten, labels at least 60 px apart.
    using U = SampleEditorWindow::Units;
    const double unit = w_.units_ == U::Frames ? 1 : w_.units_ == U::Ms ? d.rateHz / 1000 : w_.framesPerStep();
    double step = w_.units_ == U::Steps ? 0.25 : 1;
    const double minFrames = span * 60 / inner;
    for (int i = 0; step * unit < minFrames && i < 40; ++i) step *= (i % 3 == 1 ? 2.5 : 2);
    const double minor = step / 5;
    const Rect old = p.clip();
    p.setClip(r);  // the last label stops at the ruler's edge
    for (double u = std::ceil(v0 / unit / minor) * minor; u * unit <= v1; u += minor) {
        const int x = r.x + 1 + int((u * unit - v0) / span * inner);
        const bool major = std::fabs(std::remainder(u, step)) < minor / 2;
        p.fill({x, r.bottom() - (major ? 8 : 4), 1, major ? 8 : 4}, colors::kBlack);
        if (!major) continue;
        char b[32];
        if (w_.units_ == U::Ms) std::snprintf(b, sizeof b, u >= 1000 ? "%.2f s" : "%g ms", u >= 1000 ? u / 1000 : u);
        else if (w_.units_ == U::Frames) std::snprintf(b, sizeof b, "%.0f", u);
        else std::snprintf(b, sizeof b, "%g", u + 1);  // steps counted from 1, as the grids do
        p.text(b, x + 2, r.y + 1, 8, colors::kBlack, 0, gemui::Face::kSmall);
    }
    p.setClip(old);
}

void SampleRuler::mouseDown(const gemui::MouseEvent& e) {
    const Rect r = bounds();
    const double span = std::max(1.0, w_.v1_ - w_.v0_);
    const double f = w_.v0_ + (e.pos.x - r.x - 1) * span / std::max(1, r.w - 2);
    w_.setCursor(uint32_t(std::clamp(std::lround(f), 0L, long(w_.doc_.buf.frames()))));
}


// ------------------------------------------------------------------------------------------------------- the window

namespace {

// The clipboard, shared by every slot of both kinds, with the rate of what it holds.
struct Clip {
    SampleBuf buf;
    double rateHz = 0;
    bool full = false;
};
Clip& clipboard() {
    static Clip c;
    return c;
}

constexpr size_t kUndoMax = 100;

// The part of a sample whose frames [at, at + removed) were replaced by `inserted` frames: the markers after them move,
// those inside go to `at`; 0 stays 0 (the edge).
void movePart(SamplePartState& p, uint32_t oldN, uint32_t at, uint32_t removed, uint32_t inserted) {
    auto mv = [&](uint32_t v) -> uint32_t {
        if (v <= at) return v;
        if (v >= at + removed) return v - removed + inserted;
        return at;
    };
    const bool whole = p.end == 0 || p.end >= oldN;
    p.start = mv(p.start);
    p.end = whole ? 0 : mv(p.end);
    if (p.loopStart) p.loopStart = mv(p.loopStart);
    if (p.loopEnd) p.loopEnd = mv(p.loopEnd);
}

// The part brought inside n frames, the loop inside the part, as the DMA and Digidrums windows keep them.
void fitPart(SamplePartState& p, uint32_t n) {
    p.end = std::min(p.end, n);
    const uint32_t last = p.end ? p.end : n;
    p.start = std::min(p.start, last ? last - 1 : 0);
    const ymengine::SampleSpan part = ymengine::sampleSpan(p.start, p.end, n);
    if (p.loopStart && (p.loopStart <= part.start || p.loopStart >= part.end)) p.loopStart = 0;
    if (p.loopEnd && (p.loopEnd >= part.end || p.loopEnd <= part.start)) p.loopEnd = 0;
    if (p.loopStart && p.loopEnd && p.loopEnd <= p.loopStart) p.loopEnd = 0;
    if (n == 0) p = {};
}

// A Digidrum's 8-bit bytes: its source when it matches the 4-bit values, those values turned back into bytes otherwise,
// as the Digidrums window reads them (review 22/11/2026, R28).
std::vector<int8_t> digiBytesOf(const plugin::DigidrumSlotState& s, const plugin::SharedSamples<uint8_t>& n) {
    return s.source.size() == n.size() ? s.source.vec() : plugin::digidrumSourceOf(n.span(), s.convert);
}

// A document's slot written into a state: by commit(), and for the memory check of the edits (R57).
void writeDoc(SampleDoc d, plugin::NonParamState& st) {
    fitPart(d.part, d.buf.frames());
    const auto k = size_t(d.ref.slot);
    if (d.ref.dma) {
        ymengine::DmaSlot& s = st.dma.slots[k];
        s.start = d.part.start;
        s.end = d.part.end;
        s.loop = d.part.loop;
        s.loopStart = d.part.loopStart;
        s.loopEnd = d.part.loopEnd;
        s.stereo = d.buf.channels > 1;
        for (int r = 0; r < ymengine::kDmaRates; ++r)
            if (std::fabs(ymengine::kDmaRateHz[size_t(r)] - d.rateHz) < 1) s.rate = uint8_t(r);
        st.dmaNames[k] = d.buf.bytes.empty() ? std::string() : d.name;  // the name goes with the sample
        st.dmaSamples[k] = std::move(d.buf.bytes);
        return;
    }
    plugin::DigidrumSlotState& s = st.digiSlots[k];
    s.play.start = d.part.start;
    s.play.end = d.part.end;
    s.play.loop = d.part.loop;
    s.play.loopStart = d.part.loopStart;
    s.play.loopEnd = d.part.loopEnd;
    s.play.rateHz = std::clamp(d.rateHz, ymengine::kDigidrumRateMin, ymengine::kDigidrumRateMax);
    // The bytes unchanged (Start, End, the loop): the source and the 4-bit values stay as they are, so that a Linear
    // conversion is not quantised again (review 22/11/2026, R28).
    if (d.buf.bytes == digiBytesOf(s, st.digidrums[k])) return;
    st.digidrums[k] = plugin::digidrumNibbles(d.buf.bytes, s.convert);
    s.source = std::move(d.buf.bytes);
}

// The tools of PROCESS: their name for process(), their button, and whether a box asks for a value.
struct ToolSpec {
    const char* id;
    const char* label;
    bool box;
    const char* tip;
};
constexpr std::array<ToolSpec, 10> kTools = {{
    {"normalize", "Normalize", false, "Normalize: the peak of the selection (or of everything) at full level"},
    {"gain", "Gain", true, "Gain: louder or softer, in dB; listen before OK"},
    {"fadein", "Fade in", true, "Fade in over the selection, straight or curved; listen before OK"},
    {"fadeout", "Fade out", true, "Fade out over the selection, straight or curved; listen before OK"},
    {"reverse", "Reverse", false, "Reverse: the selection played backwards"},
    {"dc", "DC offset", false, "DC offset: the mean of the selection taken out, centring it on zero"},
    {"lowpass", "Low-pass", true, "Low-pass: the treble above a cutoff taken out; listen before OK"},
    {"highpass", "High-pass", true, "High-pass: the bass below a cutoff taken out; listen before OK"},
    {"resample", "Resample", true, "Resample: the whole sample at another rate, same length and pitch; listen first"},
    {"silence", "Silence", false, "Silence: the selection set to zero"},
}};

}  // namespace

SampleEditorWindow::SampleEditorWindow(MainWindow& main) : m_(main) {
    setTitle("SAMPLE EDITOR");
    setResizable(true);
    setEdgeBars(gemui::ScrollPane::kBar);
    onResize = [this](int w, int h) {
        userW_ = std::max(int(kW), w);
        userH_ = std::max(int(kH), h);
        m_.host_.setPreference("sampleEditorSize", std::to_string(userW_) + "x" + std::to_string(userH_));
        layout();
    };
    onClose = [this] { stopListening(); };
    build();
    wire();
    int w = 0, h = 0;
    if (std::sscanf(m_.host_.preference("sampleEditorSize", "").c_str(), "%dx%d", &w, &h) == 2) {
        userW_ = std::max(int(kW), w);
        userH_ = std::max(int(kH), h);
    }
    lanes_ = Lanes(std::clamp(std::atoi(m_.host_.preference("sampleEditorLanes", "0").c_str()), 0, 3));
    units_ = Units(std::clamp(std::atoi(m_.host_.preference("sampleEditorUnits", "0").c_str()), 0, 2));
    place({double(kX), double(kY), double(userW_), double(userH_)});
}

void SampleEditorWindow::build() {
    setId("sedWin");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &slotBtn_, &load_, &undoBtn_, &redoBtn_, &cut_, &copy_, &paste_, &delete_, &silence_, &trim_,
             &pencilBtn_, &labZoom_, &zoomOut_, &zoomIn_, &zoomSel_, &zoomAll_, &overview_, &ruler_, &wave_, &status_,
             &labShow_, &showBtn_, &labRuler_, &unitsBtn_, &labListen_, &play_, &playSel_, &playCursor_, &stop_,
             &labLoopListen_, &loopListen_, &info_, &partBox_, &processBox_, &fileBox_, &infoName_, &infoRate_,
             &infoFormat_, &infoBytes_, &labMem_, &gauge_, &labStart_, &startv_, &labEnd_, &endv_, &labLoop_, &loop_,
             &labZero_, &zero_, &labFrom_, &fromv_, &labTo_, &tov_, &joint_, &import_, &export_, &advised_, &hbar_,
             &vbar_})
        add(*w);
    for (const ToolSpec& t : kTools) {
        auto b = std::make_unique<gemui::Button>(t.label);
        b->setId(std::string("sed_") + t.id);
        b->setTip(t.tip);
        add(*b);
        tools_.push_back(std::move(b));
    }
    status_.setFace(gemui::Face::kSmall);
    infoName_.setRaw(true);
    hbar_.setHorizontal(true);
    for (gemui::Button* b : {&slotBtn_, &showBtn_, &unitsBtn_, &export_}) b->setPopup(true);
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, gemui::Button*>>{
             {&labLoop_, &loop_}, {&labZero_, &zero_}, {&labLoopListen_, &loopListen_}}) {
        b->setCheckLook(true);
        l->bind(*b);
    }
    for (gemui::ValueField* f : {&startv_, &endv_, &fromv_, &tov_}) {
        f->setPx(14);
        f->setMinChars(7);
    }
    struct Named {
        const char* id;
        gemui::Widget* w;
    };
    for (const Named& n : std::initializer_list<Named>{
             {"sedSlot", &slotBtn_},     {"sedLoad", &load_},        {"sedUndo", &undoBtn_},   {"sedRedo", &redoBtn_},
             {"sedCut", &cut_},          {"sedCopy", &copy_},        {"sedPaste", &paste_},    {"sedDelete", &delete_},
             {"sedSilence", &silence_},  {"sedTrim", &trim_},        {"sedPencil", &pencilBtn_},
             {"sedZoomOut", &zoomOut_},  {"sedZoomIn", &zoomIn_},    {"sedZoomSel", &zoomSel_},
             {"sedZoomAll", &zoomAll_},  {"sedOverview", &overview_}, {"sedRuler", &ruler_},   {"sedWave", &wave_},
             {"sedShow", &showBtn_},     {"sedUnits", &unitsBtn_},   {"sedPlay", &play_},
             {"sedPlaySel", &playSel_},
             {"sedPlayCursor", &playCursor_}, {"sedStop", &stop_},   {"sedLoopListen", &loopListen_},
             {"sedStart", &startv_},     {"sedEnd", &endv_},         {"sedLoop", &loop_},      {"sedZero", &zero_},
             {"sedFrom", &fromv_},       {"sedTo", &tov_},           {"sedJoint", &joint_},    {"sedImport", &import_},
             {"sedExport", &export_},    {"sedAdvised", &advised_},  {"sedGauge", &gauge_},    {"sedHBar", &hbar_}})
        n.w->setId(n.id);
    struct Iconed {
        gemui::Button* b;
        const gemui::Bitmap* icon;
    };
    for (const Iconed& i : std::initializer_list<Iconed>{
             {&undoBtn_, &icons::kSedUndo.bitmap()},       {&redoBtn_, &icons::kSedRedo.bitmap()},
             {&cut_, &icons::kClipCut.bitmap()},           {&copy_, &icons::kClipCopy.bitmap()},
             {&paste_, &icons::kClipPaste.bitmap()},       {&delete_, &icons::kTbRemove.bitmap()},
             {&silence_, &icons::kSedSilence.bitmap()},    {&trim_, &icons::kSedTrim.bitmap()},
             {&pencilBtn_, &icons::kToolDraw.bitmap()},    {&zoomOut_, &icons::kSedZoomOut.bitmap()},
             {&zoomIn_, &icons::kSedZoomIn.bitmap()},      {&zoomSel_, &icons::kSedZoomSel.bitmap()},
             {&zoomAll_, &icons::kSedZoomAll.bitmap()},    {&play_, &icons::kSedPlay.bitmap()},
             {&playSel_, &icons::kSedPlaySel.bitmap()},    {&playCursor_, &icons::kSedPlayCursor.bitmap()},
             {&stop_, &icons::kSedStop.bitmap()}}) {
        i.b->setIcon(i.icon);
        i.b->setPadding(2, 6);  // as a .tbar button
        i.b->setMinWidth(28);
    }
    slotBtn_.setTip("The slot edited: any DMA sample or Digidrum");
    load_.setTip("Load a file into this slot (WAV, MP3, FLAC...)");
    undoBtn_.setTip("Undo the last change made here (Ctrl+Z)");
    redoBtn_.setTip("Redo it (Ctrl+Y)");
    cut_.setTip("Cut the selection to the clipboard (Ctrl+X)");
    copy_.setTip("Copy the selection to the clipboard (Ctrl+C)");
    paste_.setTip("Paste the clipboard at the cursor, or over the selection (Ctrl+V)");
    delete_.setTip("Delete the selection (Delete)");
    silence_.setTip("Insert silence at the cursor: as long as the selection, or 100 ms");
    trim_.setTip("Trim: keep the selection alone");
    pencilBtn_.setTip("Pencil: zoomed in until a frame takes two pixels, drag to redraw the frames");
    zoomOut_.setTip("Zoom out (the wheel over the drawing)");
    zoomIn_.setTip("Zoom in (the wheel over the drawing)");
    zoomSel_.setTip("Zoom on the selection");
    zoomAll_.setTip("The whole sample");
    overview_.setTip("The whole sample: drag the frame to move the view");
    ruler_.setTip("Time ruler: click to put the cursor there");
    wave_.setTip("Drag to select (Shift extends, double click: all); drag a handle to move Start, End or the loop");
    showBtn_.setTip("The lanes: the source and the machine on two lanes, overlaid, or one of them");
    unitsBtn_.setTip("The ruler in milliseconds, frames or steps of the sequencer");
    play_.setTip("Play the part, Start to End");
    playSel_.setTip("Play the selection (Space)");
    playCursor_.setTip("Play from the cursor to the end");
    stop_.setTip("Stop listening");
    loopListen_.setTip("Listen in a loop");
    startv_.setTip("Start of the part played, in frames; click to type it");
    endv_.setTip("End of the part played, in frames (excluded); click to type it");
    loop_.setTip("Loop: the loop repeats while the note is held");
    zero_.setTip("Zero: a handle stops on the nearest zero crossing (no click)");
    fromv_.setTip("First frame of the loop; click to type it");
    tov_.setTip("Frame after the last one of the loop; click to type it");
    joint_.setTip("Listen to the joint: the loop from 200 ms before its end, round and round");
    import_.setTip("Load a file into this slot (WAV, MP3, FLAC...), or drop one on the drawing");
    export_.setTip("Export the selection (or everything) as a file");
    advised_.setTip("Advised rate: the lowest rate that keeps the sound, the sample resampled to it");
    gauge_.setTip("Memory the samples take out of what the Atari leaves them");
    hbar_.setTip("The frames shown");
}

void SampleEditorWindow::wire() {
    slotBtn_.onClick = [this] { slotMenu(); };
    load_.onClick = [this] { importFile(); };
    import_.onClick = [this] { importFile(); };
    undoBtn_.onClick = [this] { undo(); };
    redoBtn_.onClick = [this] { redo(); };
    cut_.onClick = [this] { cut(); };
    copy_.onClick = [this] { copy(); };
    paste_.onClick = [this] { paste(); };
    delete_.onClick = [this] { erase(); };
    silence_.onClick = [this] {
        const auto s = selection();
        insertSilence(s ? s->size() : uint32_t(std::lround(doc_.rateHz / 10)));
    };
    trim_.onClick = [this] { trim(); };
    pencilBtn_.onClick = [this] { setPencil(!pencil_); };
    zoomOut_.onClick = [this] { zoom(2, (v0_ + v1_) / 2); };
    zoomIn_.onClick = [this] { zoom(0.5, selection() ? (selection()->a + selection()->b) / 2.0 : double(cursor_)); };
    zoomSel_.onClick = [this] { zoomSelection(); };
    zoomAll_.onClick = [this] { zoomAll(); };
    showBtn_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        const char* names[] = {"Two lanes", "Overlaid", "Source", "Machine"};
        for (int i = 0; i < (doc_.ref.dma ? 2 : 4); ++i) {
            gemui::MenuItem m;
            m.label = names[i];
            m.pick = [this, i] { setLanes(Lanes(i)); };
            items.push_back(std::move(m));
        }
        m_.popup(showBtn_, std::move(items), std::min(int(lanes_), doc_.ref.dma ? 1 : 3));
    };
    unitsBtn_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        const char* names[] = {"ms", "Frames", "Steps"};
        for (int i = 0; i < 3; ++i) {
            gemui::MenuItem m;
            m.label = names[i];
            m.pick = [this, i] { setUnits(Units(i)); };
            items.push_back(std::move(m));
        }
        m_.popup(unitsBtn_, std::move(items), int(units_));
    };
    play_.onClick = [this] { listen(0); };
    playSel_.onClick = [this] { listen(1); };
    playCursor_.onClick = [this] { listen(2); };
    stop_.onClick = [this] { stopListening(); };
    loopListen_.onClick = [this] {
        const bool on = m_.host_.preference("sampleEditorLoop", "0") != "1";
        m_.host_.setPreference("sampleEditorLoop", on ? "1" : "0");
        loopListen_.setOn(on);
    };
    loop_.onClick = [this] {
        SamplePartState p = doc_.part;
        p.loop = !p.loop;
        setPart(p);
    };
    zero_.onClick = [this] {
        m_.host_.setPreference("sampleEditorZero", snapZero() ? "0" : "1");
        updateLabels();
    };
    joint_.onClick = [this] { listenJoint(); };
    // Typed frames (proposal 12): Start, End, the loop's From and To.
    auto typed = [this](const std::string& t) -> std::optional<uint32_t> {
        try {
            const long v = std::stol(t);
            if (v < 0) return std::nullopt;
            return uint32_t(std::min<long>(v, long(doc_.buf.frames())));
        } catch (...) {
            return std::nullopt;
        }
    };
    auto field = [this, typed](gemui::ValueField& f, std::function<void(SamplePartState&, uint32_t)> set) {
        f.onCommit = [this, typed, set](const std::string& t) {
            const auto v = typed(t);
            if (!v) return false;
            SamplePartState p = doc_.part;
            set(p, *v);
            setPart(p);
            return true;
        };
    };
    field(startv_, [](SamplePartState& p, uint32_t v) { p.start = v; });
    field(endv_, [this](SamplePartState& p, uint32_t v) { p.end = v >= doc_.buf.frames() ? 0 : v; });
    field(fromv_, [](SamplePartState& p, uint32_t v) { p.loopStart = v; });
    field(tov_, [](SamplePartState& p, uint32_t v) { p.loopEnd = v; });
    for (size_t i = 0; i < kTools.size(); ++i) {
        const ToolSpec t = kTools[i];
        tools_[i]->onClick = [this, t] {
            if (t.box) processDialog(t.id);
            else process(t.id);
        };
    }
    export_.onClick = [this] { exportMenu(); };
    advised_.onClick = [this] {
        if (doc_.ref.dma) {
            const ymengine::DmaSlot& s = m_.extras_.dma.slots[size_t(doc_.ref.slot)];
            const int k = plugin::dmaAdvisedRate(doc_.buf.bytes, s.stereo, s.rate);
            process("resample", ymengine::kDmaRateHz[size_t(k)]);
        } else {
            const auto& d = m_.extras_.digiSlots[size_t(doc_.ref.slot)];
            process("resample", plugin::digiAdvisedRate(doc_.buf.bytes, doc_.rateHz, d.convert));
        }
    };
    hbar_.onChange = [this](double v) { scrollTo(v); };
}

void SampleEditorWindow::show(std::optional<SampleSlotRef> ref) {
    // Another slot: the preview of this one stopped first, while the editor still knows its kind (review 22/11/2026,
    // R27).
    if (ref && *ref != doc_.ref) stopListening();
    if (ref) last_ = *ref;
    const bool was = isOpen();
    open();
    if (!was || ref) {
        readDoc();
        zoomAll();
    }
    refresh();
}

bool SampleEditorWindow::snapZero() const { return m_.host_.preference("sampleEditorZero", "1") == "1"; }

std::optional<FrameRange> SampleEditorWindow::selection() const noexcept {
    const FrameRange r = plugin::clampRange(doc_.buf, selA_, selB_);
    if (r.size() == 0) return std::nullopt;
    return r;
}

FrameRange SampleEditorWindow::target() const noexcept {
    if (auto s = selection()) return *s;
    return {0, doc_.buf.frames()};
}

bool SampleEditorWindow::hasClipboard() noexcept { return clipboard().full; }
void SampleEditorWindow::clearClipboard() noexcept { clipboard() = Clip{}; }

// ----------------------------------------------------------------------------------------- reading and writing

void SampleEditorWindow::readDoc() {
    SampleDoc d;
    d.ref = last_;
    const auto& x = m_.extras_;
    if (d.ref.dma) {
        d.ref.slot = std::clamp(d.ref.slot, 0, ymengine::kDmaSlotsMax - 1);
        const ymengine::DmaSlot& s = x.dma.slots[size_t(d.ref.slot)];
        d.buf.bytes = x.dmaSamples[size_t(d.ref.slot)].vec();
        d.buf.channels = s.stereo ? 2 : 1;
        if (s.stereo && d.buf.bytes.size() % 2) d.buf.bytes.pop_back();
        d.part = {s.start, s.end, s.loop, s.loopStart, s.loopEnd};
        d.rateHz = ymengine::kDmaRateHz[std::min<size_t>(s.rate, ymengine::kDmaRates - 1)];
        d.name = x.dmaNames[size_t(d.ref.slot)];
    } else {
        d.ref.slot = std::clamp(d.ref.slot, 0, ymengine::kDigidrumSlotsMax - 1);
        const plugin::DigidrumSlotState& s = x.digiSlots[size_t(d.ref.slot)];
        d.nibbles = x.digidrums[size_t(d.ref.slot)].vec();
        d.buf.bytes = digiBytesOf(s, x.digidrums[size_t(d.ref.slot)]);
        d.buf.channels = 1;
        d.part = {s.play.start, s.play.end, s.play.loop, s.play.loopStart, s.play.loopEnd};
        d.rateHz = s.play.rateHz;
        d.name = s.name;
    }
    const bool other = d.ref != doc_.ref || d.buf.frames() != doc_.buf.frames();
    doc_ = std::move(d);
    last_ = doc_.ref;
    if (other && !penActive_) {
        selA_ = selB_ = 0;
        cursor_ = std::min(cursor_, doc_.buf.frames());
        zoomAll();
    }
}

void SampleEditorWindow::refresh() {
    if (!isOpen()) return;
    readDoc();
    clampView();
    layout();
    updateLabels();
}

void SampleEditorWindow::commit(const SampleDoc& d, bool undoStep) {
    if (undoStep) {
        UndoEntry e;
        e.kind = d.ref.dma ? UndoEntry::Kind::Dma : UndoEntry::Kind::Digi;
        e.index = d.ref.slot;
        e.digiBytes = !d.ref.dma;
        m_.host_.session().undo.push(m_.undoEntryLike(e));
    }
    m_.host_.editExtras([&](plugin::NonParamState& st) { writeDoc(d, st); });
    m_.pullExtras();
}

// The memory of the Atari checked first, as the DMA and Digidrums windows do (review 22/11/2026, R57): an edit
// that silences more samples asks, Cancel leaving the slot as it is; otherwise at once.
void SampleEditorWindow::commitStep(const SampleDoc& before, const SampleDoc& d, std::function<void()> then) {
    m_.confirmMemory([d](plugin::NonParamState& st) { writeDoc(d, st); },
                     [this, before, d, then = std::move(then)] {
                         undo_.push_back(before);
                         if (undo_.size() > kUndoMax) undo_.erase(undo_.begin());
                         redo_.clear();
                         commit(d, true);
                         if (then) then();
                     });
}

void SampleEditorWindow::pushOwn() {
    undo_.push_back(doc_);
    if (undo_.size() > kUndoMax) undo_.erase(undo_.begin());
    redo_.clear();
}

void SampleEditorWindow::editBuf(const std::function<void(SampleBuf&, SamplePartState&)>& fn,
                                 std::function<void()> then) {
    SampleDoc d = doc_;
    fn(d.buf, d.part);
    fitPart(d.part, d.buf.frames());
    if (d.buf == doc_.buf && d.part == doc_.part) {
        if (then) then();
        return;
    }
    commitStep(doc_, d, std::move(then));
}

void SampleEditorWindow::setPart(const SamplePartState& p0, bool push) {
    SamplePartState p = p0;
    fitPart(p, doc_.buf.frames());
    if (p == doc_.part) {
        updateLabels();  // a typed value refused: the field shows the part again
        return;
    }
    SampleDoc d = doc_;
    d.part = p;
    if (push) pushOwn();
    commit(d, push);
}

void SampleEditorWindow::undo() {
    if (undo_.empty()) return;
    SampleDoc d = undo_.back();
    undo_.pop_back();
    // The step's slot as it is now goes to Redo; another slot is shown again (its preview stopped first, R27).
    if (d.ref != doc_.ref) stopListening();
    last_ = d.ref;
    readDoc();
    redo_.push_back(doc_);
    commit(d, true);
}

void SampleEditorWindow::redo() {
    if (redo_.empty()) return;
    SampleDoc d = redo_.back();
    redo_.pop_back();
    if (d.ref != doc_.ref) stopListening();
    last_ = d.ref;
    readDoc();
    undo_.push_back(doc_);
    commit(d, true);
}

// ----------------------------------------------------------------------------------------------- view and selection

void SampleEditorWindow::clampView() {
    const double n = doc_.buf.frames();
    if (n <= 0) {
        v0_ = 0;
        v1_ = 1;
        return;
    }
    // At most the whole sample, at least 8 frames shown.
    double span = std::clamp(v1_ - v0_, std::min(8.0, n), n);
    v0_ = std::clamp(v0_, 0.0, n - span);
    v1_ = v0_ + span;
}

void SampleEditorWindow::zoomTo(double a, double b) {
    v0_ = std::min(a, b);
    v1_ = std::max(a, b);
    clampView();
    layout();
}

void SampleEditorWindow::zoom(double factor, double at) {
    const double span = (v1_ - v0_) * factor;
    const double t = v1_ > v0_ ? (at - v0_) / (v1_ - v0_) : 0.5;
    zoomTo(at - span * t, at - span * t + span);
}

void SampleEditorWindow::scrollTo(double first) {
    const double span = v1_ - v0_;
    zoomTo(first, first + span);
}

void SampleEditorWindow::zoomSelection() {
    if (auto s = selection()) zoomTo(s->a, s->b);
}

void SampleEditorWindow::zoomAll() { zoomTo(0, std::max<double>(1, doc_.buf.frames())); }

void SampleEditorWindow::select(uint32_t a, uint32_t b) {
    const FrameRange r = plugin::clampRange(doc_.buf, a, b);
    selA_ = r.a;
    selB_ = r.b;
    updateLabels();
    wave_.repaint();
}

void SampleEditorWindow::selectAll() { select(0, doc_.buf.frames()); }

void SampleEditorWindow::setCursor(uint32_t f) {
    cursor_ = std::min(f, doc_.buf.frames());
    selA_ = selB_ = cursor_;
    updateLabels();
    wave_.repaint();
    ruler_.repaint();
}

void SampleEditorWindow::setPencil(bool on) {
    pencil_ = on;
    // At a zoom where a frame takes two pixels, around the cursor.
    if (on && v1_ - v0_ > (wave_.bounds().w - 2) / 2.0) {
        const double span = std::max(8.0, (wave_.bounds().w - 2) / 8.0);
        zoomTo(cursor_ - span / 2, cursor_ + span / 2);
    }
    updateLabels();
    wave_.repaint();
}

void SampleEditorWindow::setLanes(Lanes l) {
    lanes_ = l;
    m_.host_.setPreference("sampleEditorLanes", std::to_string(int(l)));
    layout();
}

void SampleEditorWindow::setUnits(Units u) {
    units_ = u;
    m_.host_.setPreference("sampleEditorUnits", std::to_string(int(u)));
    layout();
}

double SampleEditorWindow::framesPerStep() const {
    const double bpm = std::max(20.0, double(m_.pv(plugin::Global::FreeTempo)));
    const int reso = std::clamp<int>(m_.extras_.global.resolution, 0, ymseq::kResolutionCount - 1);
    const double perBeat = ymseq::kResolutions[size_t(reso)].stepsPerBeat;
    return doc_.rateHz * 60 / (bpm * perBeat);
}

// ------------------------------------------------------------------------------------------------------- editing

void SampleEditorWindow::copy() {
    const auto s = selection();
    if (!s) return;
    Clip& c = clipboard();
    c.buf = plugin::copyFrames(doc_.buf, *s);
    c.rateHz = doc_.rateHz;
    c.full = true;
    updateLabels();
}

void SampleEditorWindow::cut() {
    if (!selection()) return;
    copy();
    erase();
}

void SampleEditorWindow::erase() {
    const auto s = selection();
    if (!s) return;
    const uint32_t n = doc_.buf.frames();
    editBuf([&](SampleBuf& b, SamplePartState& p) {
        plugin::deleteFrames(b, *s);
        movePart(p, n, s->a, s->size(), 0);
    }, [this, at = s->a] { setCursor(at); });
}

void SampleEditorWindow::paste() {
    Clip& c = clipboard();
    if (!c.full) return;
    SampleBuf in = c.buf;
    if (c.rateHz > 0 && doc_.rateHz > 0) plugin::resampleBuf(in, c.rateHz, doc_.rateHz);  // at this slot's rate
    const FrameRange r = selection() ? *selection() : FrameRange{cursor_, cursor_};
    const uint32_t n = doc_.buf.frames();
    editBuf([&](SampleBuf& b, SamplePartState& p) {
        if (b.bytes.empty()) b.channels = doc_.ref.dma ? in.channels : 1;  // an empty DMA slot takes the clip's
        plugin::pasteFrames(b, r, in);
        movePart(p, n, r.a, r.size(), in.frames());
    }, [this, a = r.a, k = in.frames()] { select(a, a + k); });
}

void SampleEditorWindow::insertSilence(uint32_t frames) {
    if (frames == 0) return;
    const uint32_t at = selection() ? selection()->a : cursor_;
    const uint32_t n = doc_.buf.frames();
    editBuf([&](SampleBuf& b, SamplePartState& p) {
        plugin::insertSilence(b, at, frames);
        movePart(p, n, at, 0, frames);
    }, [this, at, frames] { select(at, at + frames); });
}

void SampleEditorWindow::trim() {
    const auto s = selection();
    if (!s) return;
    const uint32_t n = doc_.buf.frames();
    editBuf([&](SampleBuf& b, SamplePartState& p) {
        plugin::trimFrames(b, *s);
        movePart(p, n, s->b, n - s->b, 0);
        movePart(p, s->b, 0, s->a, 0);
    }, [this] { selectAll(); });
}

namespace {

// A tool of PROCESS applied to a document: the frames `r`, or the whole sample resampled to `value` Hz (its part
// following); false if it changes nothing.
bool applyTool(SampleDoc& d, FrameRange r, std::string_view tool, double value) {
    if (tool == "resample") {
        if (!(value > 0) || std::fabs(value - d.rateHz) < 0.5 || d.buf.bytes.empty()) return false;
        const uint32_t n0 = d.buf.frames();
        plugin::resampleBuf(d.buf, d.rateHz, value);
        const double k = n0 ? double(d.buf.frames()) / n0 : 1;
        auto sc = [k](uint32_t v) { return uint32_t(std::lround(v * k)); };
        d.part = {sc(d.part.start), sc(d.part.end), d.part.loop, sc(d.part.loopStart), sc(d.part.loopEnd)};
        d.rateHz = value;
        return true;
    }
    const SampleBuf before = d.buf;
    SampleBuf& b = d.buf;
    const auto shape = value > 0 ? plugin::FadeShape::Curve : plugin::FadeShape::Linear;
    if (tool == "normalize") plugin::normalizeFrames(b, r);
    else if (tool == "gain") plugin::gainFrames(b, r, value);
    else if (tool == "fadein" || tool == "fadeout") plugin::fadeFrames(b, r, tool == "fadein", shape);
    else if (tool == "reverse") plugin::reverseFrames(b, r);
    else if (tool == "silence") plugin::silenceFrames(b, r);
    else if (tool == "dc") plugin::removeDc(b, r);
    else if (tool == "lowpass" || tool == "highpass") plugin::filterFrames(b, r, d.rateHz, value, tool == "highpass");
    return !(b == before);
}

}  // namespace

void SampleEditorWindow::process(std::string_view tool, double value) {
    SampleDoc d = doc_;
    if (!applyTool(d, target(), tool, value)) return;
    fitPart(d.part, d.buf.frames());
    const bool resample = tool == "resample";
    commitStep(doc_, d, [this, resample] {
        if (resample) zoomAll();
    });
}

void SampleEditorWindow::penBegin() {
    penActive_ = true;
    penStart_ = doc_;
}

void SampleEditorWindow::penDraw(uint32_t f0, int v0, uint32_t f1, int v1, int lane) {
    if (!penActive_) return;
    // The lane drawn on: a channel of a DMA sample, the source of a Digidrum (its machine lane in the source's units).
    const auto lanes = lanesOf(doc_, lanes_);
    int ch = -1;
    if (lane >= 0 && size_t(lane) < lanes.size() && lanes[size_t(lane)].series.size() == 1 &&
        !lanes[size_t(lane)].series[0].nibbles)
        ch = lanes[size_t(lane)].series[0].channel;
    if (!doc_.ref.dma) ch = -1;
    SampleDoc d = doc_;
    plugin::drawLine(d.buf, f0, v0, f1, v1, ch);
    if (d.buf == doc_.buf) return;
    commit(d, false);  // the step at the release
}

void SampleEditorWindow::penEnd() {
    if (!penActive_) return;
    penActive_ = false;
    if (doc_.buf == penStart_.buf) return;
    // One step of each history for the whole drag: the state before it is what Undo gives back.
    const SampleDoc now = doc_;
    undo_.push_back(penStart_);
    if (undo_.size() > kUndoMax) undo_.erase(undo_.begin());
    redo_.clear();
    commit(penStart_, false);
    commit(now, true);
}

void SampleEditorWindow::handleDrag(int handle, double frame) {
    const uint32_t n = doc_.buf.frames();
    if (n == 0) return;
    auto f = uint32_t(std::clamp(std::lround(frame), 0L, long(n)));
    // Zero: the nearest crossing, but the sample's two edges stay reachable (review 22/11/2026, R56).
    if (snapZero() && f > 0 && f < n)
        f = plugin::zeroCrossing(doc_.buf, f, uint32_t(std::max(2.0, 6 * (v1_ - v0_) / wave_.bounds().w)));
    if (!handleActive_) {
        handleActive_ = true;
        penStart_ = doc_;
    }
    SamplePartState p = doc_.part;
    const ymengine::SampleSpan part = ymengine::sampleSpan(p.start, p.end, n);
    switch (handle) {
    case SampleWaveView::kStart: p.start = std::min(f, part.end ? part.end - 1 : 0); break;
    case SampleWaveView::kEnd: p.end = f >= n ? 0 : std::max(f, part.start + 1); break;
    case SampleWaveView::kLoopStart: p.loopStart = f <= part.start ? 0 : f; break;
    case SampleWaveView::kLoopEnd: p.loopEnd = f >= part.end ? 0 : f; break;
    default: return;
    }
    fitPart(p, n);
    if (p == doc_.part) return;
    SampleDoc d = doc_;
    d.part = p;
    commit(d, false);
}

void SampleEditorWindow::handleDone() {
    if (!handleActive_) return;
    handleActive_ = false;
    if (doc_.part == penStart_.part) return;
    const SampleDoc now = doc_;
    undo_.push_back(penStart_);
    if (undo_.size() > kUndoMax) undo_.erase(undo_.begin());
    redo_.clear();
    commit(penStart_, false);
    commit(now, true);
}

// ----------------------------------------------------------------------------------------------------- listening

void SampleEditorWindow::listen(int what) {
    const uint32_t n = doc_.buf.frames();
    if (n == 0) return;
    FrameRange r;
    if (what == 0) {
        const ymengine::SampleSpan p = ymengine::sampleSpan(doc_.part.start, doc_.part.end, n);
        r = {p.start, p.end};
    } else if (what == 1) r = target();
    else r = {std::min(cursor_, n ? n - 1 : 0), n};
    if (r.size() == 0) return;
    const bool source = !doc_.ref.dma && lanes_ == Lanes::Source;
    const bool loop = m_.host_.prefOn("sampleEditorLoop", false);
    const int flags = (doc_.ref.dma ? 1 : 0) | (loop ? 2 : 0) | (source ? 4 : 0);
    m_.host_.seqCommand(Host::SeqCommand::SamplePreview, doc_.ref.slot | flags << 8, int(r.a), int(r.b));
    listening_ = true;
}

void SampleEditorWindow::listenJoint() {
    const uint32_t n = doc_.buf.frames();
    if (n == 0) return;
    const ymengine::SampleSpan p = ymengine::sampleSpan(doc_.part.start, doc_.part.end, n);
    const ymengine::SampleSpan lp = ymengine::loopSpan(p, doc_.part.loopStart, doc_.part.loopEnd);
    if (lp.size() == 0) return;
    const int flags = (doc_.ref.dma ? 1 : 0) | 2 | 8;
    m_.host_.seqCommand(Host::SeqCommand::SamplePreview, doc_.ref.slot | flags << 8, int(lp.start), int(lp.end));
    listening_ = true;
}

void SampleEditorWindow::stopListening() {
    if (!listening_) return;
    listening_ = false;
    m_.host_.seqCommand(doc_.ref.dma ? Host::SeqCommand::DmaPreview : Host::SeqCommand::DigiPreview, doc_.ref.slot,
                        1);
}

// N3 (non-regression 23/11/2026): the steps of this window name slots of the project shown when they were taken; with
// another project they would write its samples into this one, so they go with it, as the project's own history does.
void SampleEditorWindow::projectReplaced() {
    stopListening();
    penActive_ = false;  // a release still to come finds no gesture to end in the new project
    handleActive_ = false;
    undo_ = {};
    redo_ = {};
    refresh();
}

void SampleEditorWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    if (!isOpen()) return;
    const bool mine = doc_.ref.dma ? t.dmaPreview == doc_.ref.slot : t.digiPreview == doc_.ref.slot;
    const double h = mine ? (doc_.ref.dma ? t.dmaPreviewFrame : t.digiPreviewFrame) : -1;
    if (!mine && listening_ && (doc_.ref.dma ? t.dmaPreview : t.digiPreview) < 0) listening_ = false;
    if (h == head_) return;
    head_ = h;
    wave_.repaint();
}

// ------------------------------------------------------------------------------------------------------- layout

// Mock-up B (Indus, 22/11/2026 20:25): on the left, the slot's row, the tools, the overview, the ruler, the drawing as
// tall as the window lets it, the status line and Listen; on the right, the column of frames.
void SampleEditorWindow::layout() {
    const gemui::Desktop& dk = m_.desktop();
    const int ww = std::max(int(kW), std::min(userW_, dk.width()));
    const int wh = std::max(int(kH), std::min(userH_, dk.height() - dk.workTop()));
    if (bounds().w != ww || bounds().h != wh) {
        const int top = std::max(dk.workTop(), std::min(bounds().y, dk.height() - wh));
        const int lx = std::max(0, std::min(bounds().x, dk.width() - ww));
        setBox({double(lx), double(top), double(ww), double(wh)});
        titleBar().setBounds({lx + kInset, top + kInset, ww - 2 * kInset, gemui::TitleBar::kHeight});
    }
    placeSizeBox();
    updateLabels();  // the buttons' texts, which their widths follow
    const gemui::Point o = contentOrigin();
    const int bar = gemui::ScrollPane::kBar;
    const int inner = bounds().w - 2 * kInset - bar - 16;
    const int x0 = o.x + 8, ytop = o.y + 8;
    const int left = inner - kColW - 12, xr = x0 + left + 12;
    const int bottom = bounds().bottom() - kInset - bar - 8;
    auto bw = [](gemui::Button& b) { return int(std::ceil(b.naturalWidth())); };
    auto lw = [](gemui::Label& l) { return int(std::ceil(l.naturalWidth())); };
    int x = x0, y = ytop;
    auto btn = [&](gemui::Button& b, int gap = 4) {
        b.setBounds({x, y, bw(b), 22});
        x += bw(b) + gap;
    };
    auto lab = [&](gemui::Label& l, int gap = 6) {
        l.setBounds({x, y + 3, lw(l), 16});
        x += lw(l) + gap;
    };
    auto check = [&](SwitchLabel& l, gemui::Button& b, int gap = 12) {
        l.setBounds({x, y + 3, lw(l), 16});
        x += lw(l) + 4;
        btn(b, gap);
    };
    // The slot, Load, the lanes and the ruler's unit.
    btn(slotBtn_);
    btn(load_, 16);
    lab(labShow_);
    btn(showBtn_, 12);
    lab(labRuler_);
    btn(unitsBtn_, 16);
    lab(labZoom_);
    for (gemui::Button* b : {&zoomOut_, &zoomIn_, &zoomSel_}) btn(*b);
    btn(zoomAll_);
    y += 28;
    x = x0;
    btn(undoBtn_);
    btn(redoBtn_, 16);
    for (gemui::Button* b : {&cut_, &copy_, &paste_, &delete_, &silence_}) btn(*b);
    btn(trim_, 16);
    btn(pencilBtn_);
    y += 30;
    overview_.setBounds({x0, y, left, 30});
    y += 34;
    ruler_.setBounds({x0, y, left, 16});
    y += 16;
    const int listenY = bottom - 22, statusY = listenY - 18;
    wave_.setBounds({x0, y, left, std::max(60, statusY - 4 - y)});
    status_.setBounds({x0, statusY, left, 12});
    y = listenY;
    x = x0;
    lab(labListen_);
    btn(play_);
    btn(playSel_);
    btn(playCursor_);
    btn(stop_, 10);
    check(labLoopListen_, loopListen_);

    // INFO.
    int yr = ytop;
    info_.setBounds({xr, yr, kColW, 112});
    int yy = yr + 22;
    for (gemui::Label* l : {&infoName_, &infoRate_, &infoFormat_, &infoBytes_}) {
        l->setBounds({xr + 12, yy, kColW - 24, 16});
        yy += 18;
    }
    labMem_.setBounds({xr + 12, yy, lw(labMem_), 16});
    gauge_.setBounds({xr + 12 + lw(labMem_) + 6, yy + 1, std::min(170, kColW - 30 - lw(labMem_)), 14});
    yr += 122;
    // PART AND LOOP: two columns of typed frames.
    partBox_.setBounds({xr, yr, kColW, 150});
    const int fw = int(std::ceil(gemui::Font::width("0000000", 14)));
    const int l1 = std::max(lw(labStart_), lw(labFrom_)), l2 = std::max(lw(labEnd_), lw(labTo_));
    const int c1 = xr + 12, c2 = xr + 12 + (kColW - 24) / 2;
    auto row = [&](gemui::Label& la, gemui::ValueField& fa, gemui::Label& lb, gemui::ValueField& fb, int yy2) {
        la.setBounds({c1, yy2 + 3, l1, 16});
        fa.setBounds({c1 + l1 + 6, yy2 + 3, fw, 16});
        lb.setBounds({c2, yy2 + 3, l2, 16});
        fb.setBounds({c2 + l2 + 6, yy2 + 3, fw, 16});
    };
    yy = yr + 22;
    row(labStart_, startv_, labEnd_, endv_, yy);
    yy += 26;
    x = c1;
    y = yy;
    check(labLoop_, loop_, 16);
    check(labZero_, zero_);
    yy += 26;
    row(labFrom_, fromv_, labTo_, tov_, yy);
    yy += 28;
    joint_.setBounds({c1, yy, bw(joint_), 22});
    yr += 160;
    // PROCESS: two columns of tools.
    processBox_.setBounds({xr, yr, kColW, 150});
    const int tw = (kColW - 24 - 6) / 2;
    for (size_t i = 0; i < tools_.size(); ++i)
        tools_[i]->setBounds({c1 + int(i % 2) * (tw + 6), yr + 22 + int(i / 2) * 25, tw, 22});
    yr += 160;
    fileBox_.setBounds({xr, yr, kColW, 56});
    x = c1;
    y = yr + 22;
    // Their padding cut, a pixel a side at a time, when a translation does not fit the frame ("Aconselhada").
    for (gemui::Button* b : {&import_, &export_, &advised_}) b->setPadCut(0);
    for (int cut = 1; cut <= 6 && bw(import_) + bw(export_) + bw(advised_) + 8 > kColW - 24; ++cut)
        for (gemui::Button* b : {&import_, &export_, &advised_}) b->setPadCut(cut);
    btn(import_);
    btn(export_);
    btn(advised_);

    vbar_.setBounds(edgeVBar());
    hbar_.setBounds(edgeHBar());
    updateLabels();
    repaint();
}

// ------------------------------------------------------------------------------------------------------- labels

void SampleEditorWindow::updateLabels() {
    const SampleDoc& d = doc_;
    const uint32_t n = d.buf.frames();
    const bool any = n > 0;
    const auto sel = selection();
    const double rate = d.rateHz > 0 ? d.rateHz : 1;
    auto ms = [rate](double frames) { return msText(frames * 1000 / rate); };
    const std::string kind = gemui::uiString(d.ref.dma ? "DMA" : "Digidrum");
    slotBtn_.setRaw(true);
    slotBtn_.setText(kind + " " + std::to_string(d.ref.slot + 1) + (d.name.empty() ? "" : ": " + d.name));
    // INFO.
    {
        infoName_.setRaw(true);
        infoName_.setText(d.name.empty() ? gemui::uiString("No name") : d.name);
        char b[64];
        std::snprintf(b, sizeof b, "%.0f Hz, ", d.rateHz);
        infoRate_.setRaw(true);
        infoRate_.setText(std::string(b) + ms(n));
        infoFormat_.setRaw(true);
        std::string fmt;
        if (d.ref.dma) fmt = gemui::uiString(d.buf.channels > 1 ? "8-bit stereo" : "8-bit mono");
        else {
            const auto conv = m_.extras_.digiSlots[size_t(d.ref.slot)].convert;
            fmt = gemui::uiString(conv == plugin::DigiConvert::Linear ? "8-bit source, 4-bit linear"
                                                                       : "8-bit source, 4-bit YM levels");
        }
        infoFormat_.setText(fmt);
        infoBytes_.setRaw(true);
        const uint64_t bytes = d.ref.dma ? d.buf.bytes.size() : plugin::digidrumBytes(m_.extras_, d.ref.slot);
        infoBytes_.setText(grouped(bytes) + " " + gemui::uiString("bytes"));
        const plugin::SteMemory mem = m_.memory();
        labMem_.setFace(gemui::Face::kSystem);
        labMem_.setText(mem.limited ? "Memory" : "Memory: no limit in this mode");
        // In 6x6 when a translation is wider than the frame ("Speicher: keine Grenze in diesem Modus").
        if (labMem_.naturalWidth() > kColW - 24) labMem_.setFace(gemui::Face::kSmall);
        {
            Rect r = labMem_.bounds();
            r.w = std::min(kColW - 24, int(std::ceil(labMem_.naturalWidth())));
            labMem_.setBounds(r);
        }
        gauge_.setVisible(mem.limited);  // the 3-channel modes only, as in the DMA and Digidrums windows
        gauge_.set(mem.used, mem.total, mem.budget, mem.limited);
        std::vector<uint64_t> segs;
        std::vector<std::string> names;
        int chosen = -1;
        for (int i = 0; i < ymengine::kDigidrumSlotsMax; ++i)
            if (const uint64_t b2 = plugin::digidrumBytes(m_.extras_, i)) {
                if (!d.ref.dma && i == d.ref.slot) chosen = int(segs.size());
                segs.push_back(b2);
                names.push_back("Digidrum " + std::to_string(i + 1) + ": " + std::to_string(b2) + " bytes");
            }
        for (int i = 0; i < ymengine::kDmaSlotsMax; ++i)
            if (const uint64_t b2 = plugin::dmaBytes(m_.extras_, i)) {
                if (d.ref.dma && i == d.ref.slot) chosen = int(segs.size());
                segs.push_back(b2);
                names.push_back("DMA " + std::to_string(i + 1) + ": " + std::to_string(b2) + " bytes");
            }
        gauge_.setSegments(std::move(segs), std::move(names), chosen);
    }
    // The status line: the cursor, the selection, the peak of the selection (or of everything).
    {
        std::string t = gemui::uiString("Cursor") + " " + grouped(cursor_) + " (" + ms(cursor_) + ")   ";
        if (sel)
            t += gemui::uiString("Selection") + " " + grouped(sel->size()) + " " + gemui::uiString("frames") + ", " +
                 ms(sel->size()) + "   ";
        const double pk = plugin::peakDb(d.buf, target());
        char b[32];
        if (std::isfinite(pk)) std::snprintf(b, sizeof b, "%.1f dB", pk);
        else std::snprintf(b, sizeof b, "-inf dB");
        if (any) t += gemui::uiString("Peak") + " " + b;
        status_.setRaw(true);
        status_.setText(t);
    }
    // The part and the loop.
    const ymengine::SampleSpan part = ymengine::sampleSpan(d.part.start, d.part.end, n);
    const ymengine::SampleSpan lp = ymengine::loopSpan(part, d.part.loopStart, d.part.loopEnd);
    if (!startv_.editing()) startv_.setText(std::to_string(part.start));
    if (!endv_.editing()) endv_.setText(std::to_string(part.end));
    if (!fromv_.editing()) fromv_.setText(std::to_string(lp.start));
    if (!tov_.editing()) tov_.setText(std::to_string(lp.end));
    loop_.setOn(d.part.loop);
    zero_.setOn(snapZero());
    loopListen_.setOn(m_.host_.prefOn("sampleEditorLoop", false));
    for (gemui::ValueField* f : {&fromv_, &tov_}) f->setDim(!d.part.loop || !any);
    for (gemui::ValueField* f : {&startv_, &endv_}) f->setDim(!any);
    joint_.setEnabled(any && d.part.loop);
    loop_.setEnabled(any);
    // The buttons.
    for (gemui::Button* b : {&cut_, &copy_, &delete_, &trim_, &zoomSel_}) b->setEnabled(bool(sel));
    paste_.setEnabled(hasClipboard());
    undoBtn_.setEnabled(!undo_.empty());
    redoBtn_.setEnabled(!redo_.empty());
    for (gemui::Button* b : {&silence_, &pencilBtn_, &zoomOut_, &zoomIn_, &zoomAll_, &play_, &playSel_,
                             &playCursor_, &export_, &advised_})
        b->setEnabled(any);
    for (auto& b : tools_) b->setEnabled(any);
    pencilBtn_.setOn(pencil_);
    const char* lanes[] = {"Two lanes", "Overlaid", "Source", "Machine"};
    const bool mono = d.ref.dma && d.buf.channels < 2;
    showBtn_.setText(mono ? "Mono" : lanes[d.ref.dma ? std::min(int(lanes_), 1) : int(lanes_)]);
    showBtn_.setEnabled(!mono);
    const char* units[] = {"ms", "Frames", "Steps"};
    unitsBtn_.setText(units[int(units_)]);
    // The scroll bars: the frames shown along the sample; nothing to scroll up and down.
    const double span = v1_ - v0_;
    const double last = std::max(0.0, double(n) - span);
    hbar_.setRange(0, std::max(1.0, last), 1);
    hbar_.setPage(std::max(1.0, span), std::max(1.0, span * 0.8));
    hbar_.setValue(v0_);
    hbar_.setEnabled(last > 0);
    vbar_.setRange(0, 1, 1);
    vbar_.setPage(1, 1);
    vbar_.setEnabled(false);
    wave_.repaint();
    overview_.repaint();
    ruler_.repaint();
}

// ------------------------------------------------------------------------------------------------------- menus

// The slot edited: the Digidrums and the DMA samples the project shows, each with its name.
void SampleEditorWindow::slotMenu() {
    std::vector<gemui::MenuItem> items;
    int checked = -1;
    auto add = [&](bool dma, int k, const std::string& name, bool full) {
        gemui::MenuItem m;
        m.label = gemui::uiString(dma ? "DMA" : "Digidrum") + " " + std::to_string(k + 1) +
                  (name.empty() ? std::string() : ": " + name);
        m.raw = true;
        m.marked = full;
        m.pick = [this, dma, k] {
            stopListening();
            show(SampleSlotRef{dma, k});
        };
        if (doc_.ref == SampleSlotRef{dma, k}) checked = int(items.size());
        items.push_back(std::move(m));
    };
    // No DMA sample without an STE (Indus, 25/11/2026 04:37): the DMA sound exists only on that machine.
    const bool ste = m_.ste();
    const int nd = m_.slotCount(plugin::SlotKind::Digidrums), na = ste ? m_.slotCount(plugin::SlotKind::Dma) : 0;
    // The window can already be editing a DMA sample (the DMA window opens it, and Computer can go back to ST):
    // its slot stays in the list, greyed, so that the menu still shows where the window is (B-16).
    const bool kept = !ste && doc_.ref.dma;
    for (int k = 0; k < nd; ++k)
        add(false, k, m_.extras_.digiSlots[size_t(k)].name, !m_.extras_.digidrums[size_t(k)].empty());
    if (na > 0 || kept) {
        gemui::MenuItem sep;
        sep.separator = true;
        items.push_back(std::move(sep));
    }
    for (int k = 0; k < na; ++k)
        add(true, k, m_.extras_.dmaNames[size_t(k)], !m_.extras_.dmaSamples[size_t(k)].empty());
    if (kept) {
        const int k = std::clamp(doc_.ref.slot, 0, ymengine::kDmaSlotsMax - 1);
        add(true, k, m_.extras_.dmaNames[size_t(k)], !m_.extras_.dmaSamples[size_t(k)].empty());
        items.back().disabled = true;
        items.back().why = "The DMA sound needs the STE: set Computer to STE to use this sample";
    }
    checked = gemui::MenuItem::pickIndex(items, checked);  // the DMA samples after a rule
    m_.popup(slotBtn_, std::move(items), checked, true);
}

// Export: the selection (or everything) as WAV, FLAC or MP3.
void SampleEditorWindow::exportMenu() {
    std::vector<gemui::MenuItem> items;
    struct F {
        const char* label;
        plugin::SampleFileFormat f;
        const char* ext;
    };
    using Fmt = plugin::SampleFileFormat;
    for (const F& f : {F{"WAV", Fmt::Wav, "wav"}, F{"FLAC", Fmt::Flac, "flac"}, F{"MP3", Fmt::Mp3, "mp3"}}) {
        gemui::MenuItem m;
        m.label = f.label;
        m.pick = [this, f] {
            const SampleBuf b = plugin::copyFrames(doc_.buf, target());
            const std::string data = plugin::encodeSample(b, doc_.rateHz, f.f, doc_.name);
            if (data.empty()) {
                m_.showMessage("The file could not be encoded.");
                return;
            }
            Host::FileDialog d;
            d.title = std::string("Export the selection as ") + f.label;
            d.patterns = std::string("*.") + f.ext;
            const std::string base = doc_.name.empty()
                                         ? (doc_.ref.dma ? "dma " : "digidrum ") + std::to_string(doc_.ref.slot + 1)
                                         : doc_.name;
            d.name = base + "." + f.ext;
            m_.host_.chooseFileToSave(d, [this, data](const std::string& path) {
                if (path.empty()) return;
                if (!m_.host_.writeFile(path, data)) m_.showMessage("The file could not be written.");
            });
        };
        items.push_back(std::move(m));
    }
    m_.popup(export_, std::move(items), -1);
}

// Import (and Load): a file into the slot, as the DMA and Digidrums windows load one.
void SampleEditorWindow::importFile() {
    Host::FileDialog d;
    d.title = std::string(doc_.ref.dma ? "Load a DMA sample into slot " : "Load a Digidrum into slot ") +
              std::to_string(doc_.ref.slot + 1);
    d.patterns = m_.host_.audioFilePatterns() + ";*.raw;*.spl;*.sam";
    const SampleSlotRef ref = doc_.ref;
    m_.host_.choosePaths(d, false, [this, ref](const std::vector<std::string>& paths) {
        if (paths.empty()) return;
        stopListening();
        m_.loadSampleFile(ref.dma, ref.slot, paths.front());
    });
}

// The box of a tool that takes a value (Indus, 22/11/2026 19:45, proposal 10): the value on a slider, Listen hears
// the result on the selection (the slot changed meanwhile, without an undo step), Cancel gives the slot back as it
// was, OK applies the tool as one step of each undo.
void SampleEditorWindow::processDialog(std::string_view tool0) {
    if (doc_.buf.bytes.empty()) return;
    const std::string tool(tool0);
    struct State {
        SampleDoc orig;
        int value = 0;
        bool curve = false;
        bool tried = false;
    };
    auto st = std::make_shared<State>();
    st->orig = doc_;
    gemui::Alert::Spec spec;
    spec.title = "PROCESS";
    const double nyq = std::max(100.0, doc_.rateHz / 2 - 10);
    std::function<double(int)> valueOf = [](int v) { return double(v); };
    if (tool == "gain") {
        spec.lines = {{"Gain of the selection"}};
        spec.sliderLabel = "Gain";
        spec.sliderMin = -24;
        spec.sliderMax = 24;
        spec.sliderValue = 3;
        spec.sliderText = [](int v) { return (v > 0 ? "+" : "") + std::to_string(v) + " dB"; };
    } else if (tool == "fadein" || tool == "fadeout") {
        spec.lines = {{tool == "fadein" ? "Fade in over the selection" : "Fade out over the selection"}};
        spec.checks = {{"Curve (equal power)", false}};
        spec.onCheck = [st](size_t, bool on) { st->curve = on; };
    } else if (tool == "lowpass" || tool == "highpass") {
        spec.lines = {{tool == "lowpass" ? "Low-pass: the treble above the cutoff taken out"
                                         : "High-pass: the bass below the cutoff taken out"}};
        spec.sliderLabel = "Cutoff";
        spec.sliderMin = 20;
        spec.sliderMax = int(nyq);
        spec.sliderValue = tool == "lowpass" ? int(nyq / 2) : std::min(int(nyq), 120);
        spec.sliderText = [](int v) { return std::to_string(v) + " Hz"; };
    } else if (tool == "resample") {
        spec.lines = {{"Resample the whole sample: same length, same pitch"}};
        spec.sliderLabel = "Rate";
        if (doc_.ref.dma) {
            spec.sliderMin = 0;
            spec.sliderMax = ymengine::kDmaRates - 1;
            int cur = 0;
            for (int r = 0; r < ymengine::kDmaRates; ++r)
                if (std::fabs(ymengine::kDmaRateHz[size_t(r)] - doc_.rateHz) < 1) cur = r;
            spec.sliderValue = cur;
            spec.sliderText = [](int v) {
                return std::to_string(int(std::lround(ymengine::kDmaRateHz[size_t(std::clamp(v, 0, 3))]))) + " Hz";
            };
            valueOf = [](int v) { return ymengine::kDmaRateHz[size_t(std::clamp(v, 0, ymengine::kDmaRates - 1))]; };
        } else {
            spec.sliderMin = int(ymengine::kDigidrumRateMin);
            spec.sliderMax = int(ymengine::kDigidrumRateMax);
            spec.sliderValue = int(std::lround(doc_.rateHz));
            spec.sliderText = [](int v) { return std::to_string(v) + " Hz"; };
        }
    } else {
        return;
    }
    st->value = spec.sliderValue;
    spec.onSlide = [st](int v) { st->value = v; };
    spec.buttons = {"Listen", "Cancel", "OK"};
    spec.actionButton = 0;
    spec.defaultButton = 2;
    spec.escapeButton = 1;
    const FrameRange r = target();
    auto apply = [this, st, tool, r, valueOf](bool undoStep) {
        SampleDoc d = st->orig;
        const double v = tool == "fadein" || tool == "fadeout" ? (st->curve ? 1 : 0) : valueOf(st->value);
        if (!applyTool(d, r, tool, v)) {
            // A value that changes nothing: the slot as before the box, not what an earlier Listen left (review
            // 22/11/2026, R8).
            if (st->tried) commit(st->orig, false);
            return;
        }
        fitPart(d.part, d.buf.frames());
        if (!undoStep) return commit(d, false);
        // The slot as before the box, then one step of each undo after the memory check (R57).
        commit(st->orig, false);
        commitStep(st->orig, d, [this, tool] {
            if (tool == "resample") zoomAll();
        });
    };
    spec.action = [this, st, apply, tool](const std::string&) {
        apply(false);
        st->tried = true;
        listen(tool == "resample" ? 0 : 1);
        return false;
    };
    gemui::Alert::open(m_.desk_, std::move(spec), [this, st, apply](int button, const std::string&) {
        stopListening();
        if (button == 2) apply(true);
        else if (st->tried) commit(st->orig, false);
    });
}

// ------------------------------------------------------------------------------------------------------- keys

bool SampleEditorWindow::key(const gemui::KeyEvent& e) {
    if (!isOpen()) return false;
    using gemui::Key;
    if (e.mods.ctrl && !e.mods.alt) {
        const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        switch (c) {
        case 'Z': e.mods.shift ? redo() : undo(); return true;
        case 'Y': redo(); return true;
        case 'X': cut(); return true;
        case 'C': copy(); return true;
        case 'V': paste(); return true;
        case 'A': selectAll(); return true;
        default: return false;
        }
    }
    if (e.mods.alt) return false;
    switch (e.key) {
    case Key::Delete:
    case Key::Backspace: erase(); return true;
    case Key::Home:
        setCursor(0);
        scrollTo(0);
        return true;
    case Key::End:
        setCursor(doc_.buf.frames());
        scrollTo(doc_.buf.frames());
        return true;
    case Key::Character:
        if (e.ch == U' ') {
            if (listening_) stopListening();
            else listen(selection() ? 1 : 2);
            return true;
        }
        return false;
    default: return false;
    }
}

std::optional<Rect> SampleEditorWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    for (const gemui::Widget* w : children())
        if (w->id() == id) return w->bounds();
    return std::nullopt;
}

}  // namespace stym::pluginui
