// STYM2149 — ymengine: STE DMA sample bank and preview of a slot
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Samples of signed bytes (mono, or stereo interleaved left then right), read where their owner keeps them (shared,
// the audio thread neither copies nor allocates) or copied into the bank by setSample (outside the audio
// thread). The DMA voices (Generator::Dma) read them; the preview of the DMA window plays their part, once or in a
// loop, at the rate of the slot or at a note played on the keyboard, at the pace of the host (byte
// held until the next one), outside the output chain like the preview of a Digidrum, through the bass and treble of
// the Microwire when asked.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "ymcore/BoardFilters.h"
#include "ymengine/Dma.h"
#include "ymengine/Params.h"

namespace stym::ymengine::detail {

// Held by the engine (Engine::Impl::dmaBank) and used on its thread: the samples are given with share or setSample,
// the DMA voices keep a pointer to the bytes of their slot (data), the preview has its own position.
class DmaBank {
public:
    // A byte at ±128 is worth ±kScale, the peak of a YM channel alone at its loudest (index 31 of the table of one
    // channel); ratio of the YM and DMA levels on the STE TO CONFIRM.
    static constexpr double kScale = 0.5;

    // Takes the slot settings, clamping rate index, root note and fine tune to their ranges (no allocation).
    void setParams(const DmaParams& p) noexcept {
        params_ = p;
        for (auto& s : params_.slots) {
            s.rate = uint8_t(std::min<int>(s.rate, kDmaRates - 1));
            s.root = uint8_t(std::min<int>(s.root, 127));
            s.cents = std::isfinite(s.cents) ? std::clamp(s.cents, -kDmaCentsMax, kDmaCentsMax) : 0.0;
        }
    }
    const DmaParams& params() const noexcept { return params_; }
    static int clampSlot(int k) noexcept { return std::clamp(k, 0, kDmaSlotsMax - 1); }  // brings k into 0..254
    const DmaSlot& slot(int k) const noexcept { return params_.slots[size_t(clampSlot(k))]; }

    // The bytes of slot k, read where they are (the owner keeps them until the slot is given again), or a copy kept
    // by the bank (setSample allocates). The preview of this slot stops; the voices playing it are stopped by the
    // engine.
    void share(int k, std::span<const int8_t> bytes) noexcept {
        if (k < 0 || k >= kDmaSlotsMax) return;
        data_[size_t(k)] = bytes.first(std::min<size_t>(bytes.size(), UINT32_MAX));
        if (preview_ == k) preview_ = -1;
    }
    // Copies the bytes into the bank, then shares the copy. Allocates: message thread only, never the audio thread.
    void setSample(int k, std::span<const int8_t> bytes) {
        if (k < 0 || k >= kDmaSlotsMax) return;
        own_[size_t(k)].assign(bytes.begin(), bytes.end());
        share(k, own_[size_t(k)]);
    }
    // The bytes of slot k (empty outside 0..kDmaSlotsMax - 1 or when none were given), and their count.
    std::span<const int8_t> bytes(int k) const noexcept {
        return k >= 0 && k < kDmaSlotsMax ? data_[size_t(k)] : std::span<const int8_t>{};
    }
    uint32_t sampleBytes(int k) const noexcept { return uint32_t(bytes(k).size()); }
    // Frames (one stereo frame: two bytes).
    uint32_t frames(int k) const noexcept {
        const uint32_t n = sampleBytes(k);
        return n && params_.slots[size_t(k)].stereo ? n / 2 : n;
    }
    // First byte of slot k (k clamped), the pointer a DMA voice keeps; null when the slot is empty.
    const int8_t* data(int k) const noexcept { return data_[size_t(clampSlot(k))].data(); }
    // Frames played of slot k, from its Start to its End.
    SampleSpan part(int k) const noexcept { return sampleSpan(slot(k).start, slot(k).end, frames(k)); }
    // Frames repeated with Loop on: the part, or the slot's loop of its own inside it.
    SampleSpan loopPart(int k) const noexcept {
        const SampleSpan p = part(k);
        const DmaSlot& s = slot(k);
        return s.loopStart || s.loopEnd ? loopSpan(p, s.loopStart, s.loopEnd) : p;
    }

    // Preview: from Start to End, read again at each block; with the slot's Loop on, the part repeats until
    // the preview is stopped or Loop goes off, otherwise it plays once. Only one at a time.
    // `ratio`: the speed of a note played on the keyboard against the root note, 1 at the root.
    void preview(int k, double ratio = 1) noexcept {
        const SampleSpan p = part(k);
        if (p.size() == 0) return;
        preview_ = k;
        pos_ = p.start;
        looping_ = slot(k).loop;
        ranged_ = false;
        ratio_ = std::isfinite(ratio) && ratio > 0 ? std::min(ratio, 64.0) : 1.0;
        for (auto& f : tone_) f.reset();
    }
    // Preview of frames [from, to) of slot k, whatever its part, once or in a loop (the SAMPLE EDITOR): the
    // slot's Loop does not stop it.
    // `fromEnd` (Listen to the joint): it starts `fromEnd` frames before `to`, then loops from `from`.
    void previewRange(int k, uint32_t from, uint32_t to, bool loop, uint32_t fromEnd = 0) noexcept {
        const uint32_t n = frames(k);
        to = std::min(to, n);
        if (from >= to) return;
        preview_ = k;
        ratio_ = 1;
        for (auto& f : tone_) f.reset();
        range_ = {from, to};
        rangeLoop_ = loop;
        ranged_ = true;
        pos_ = fromEnd ? std::max(from, to > fromEnd ? to - fromEnd : 0) : from;
    }
    // Bass and treble of the LMC1992 (dB, each brought to its 2 dB grid) applied to the preview, or none.
    void setPreviewTone(bool on, int bassDb, int trebleDb, double hostRate) noexcept {
        toneOn_ = on && (ymcore::lmc1992Step(bassDb) != 0 || ymcore::lmc1992Step(trebleDb) != 0);
        if (!toneOn_) return;
        const ymcore::BoardConfig b;
        tone_[0] = tone_[2] = ymcore::FirstOrder::lowShelf(ymcore::lmc1992Step(bassDb), b.bassHz, hostRate);
        tone_[1] = tone_[3] = ymcore::FirstOrder::highShelf(ymcore::lmc1992Step(trebleDb), b.trebleHz, hostRate);
    }
    // Stops the preview; the slot previewed (-1: none) and its current frame, for the DMA window's play cursor.
    void stopPreview() noexcept { preview_ = -1; }
    int previewSlot() const noexcept { return preview_; }
    double previewFrame() const noexcept { return pos_; }
    double previewRate(int k) const noexcept { return kDmaRateHz[slot(k).rate] * std::pow(2.0, slot(k).cents / 1200); }
    // Adds n host samples of the preview to l (and r, otherwise to l alone: average of the two channels), centred.
    void mixPreview(float* l, float* r, uint32_t n, double hostRate, double scale) noexcept {
        if (preview_ < 0) return;
        const DmaSlot& s = params_.slots[size_t(preview_)];
        if (ranged_) {
            range_.end = std::min(range_.end, frames(preview_));  // the slot shortened meanwhile
            if (range_.start >= range_.end) {
                preview_ = -1;
                return;
            }
        } else if (s.loop) looping_ = true;
        else if (looping_) {
            preview_ = -1;
            return;
        }
        const SampleSpan p = ranged_ ? range_ : part(preview_), lp = ranged_ ? range_ : loopPart(preview_);
        const bool loops = ranged_ ? rangeLoop_ : s.loop;
        const int8_t* d = data_[size_t(preview_)].data();
        // Frames of the sample per host sample: its rate, raised by its fine tune and by the note.
        const double inc = kDmaRateHz[s.rate] * std::pow(2.0, s.cents / 1200) * ratio_ / hostRate;
        // A byte at ±128 is worth ±kScale × √½ (centred, constant-power panning), in the mix unit `scale`.
        const double k = kScale / 128.0 * 0.7071067811865476 * scale;
        for (uint32_t i = 0; i < n; ++i) {
            auto f = uint32_t(pos_);
            const uint32_t end = loops && lp.size() ? lp.end : p.end;
            if (f >= end && loops && lp.size()) {
                pos_ = lp.start + std::fmod(pos_ - lp.end, double(lp.size()));
                f = uint32_t(pos_);
            }
            if (f >= end) {
                preview_ = -1;
                return;
            }
            double a = s.stereo ? d[2 * f] : d[f];
            double b = s.stereo ? d[2 * f + 1] : a;
            if (toneOn_) {  // the shelves of the Microwire
                a = tone_[1].process(tone_[0].process(a));
                b = s.stereo ? tone_[3].process(tone_[2].process(b)) : a;
            }
            if (r) {
                l[i] += float(a * k);
                r[i] += float(b * k);
            } else {
                l[i] += float((a + b) * 0.5 * k);
            }
            pos_ += inc;
        }
    }

private:
    DmaParams params_{};
    std::array<std::span<const int8_t>, kDmaSlotsMax> data_{};  // bytes of each slot
    std::array<std::vector<int8_t>, kDmaSlotsMax> own_{};      // those copied by setSample
    int preview_ = -1;  // slot being previewed, -1: none
    double pos_ = 0;    // frame of the preview (fractional)
    bool looping_ = false;  // the slot's Loop was on during the preview, which stops when Loop goes off
    double ratio_ = 1;      // speed of the note played
    bool ranged_ = false, rangeLoop_ = false;  // previewRange: its frames and its loop
    SampleSpan range_{};
    bool toneOn_ = false;   // bass and treble of the Microwire on the preview
    std::array<ymcore::FirstOrder, 4> tone_{};  // bass then treble, left then right
};

}  // namespace stym::ymengine::detail
