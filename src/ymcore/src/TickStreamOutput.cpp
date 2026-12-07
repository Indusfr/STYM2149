// STYM2149 — ymcore: output chain of a stream at the internal step
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymcore/TickStreamOutput.h"

#include <algorithm>
#include <cmath>

namespace stym::ymcore {

void TickStreamOutput::prepare(const RenderConfig& config) {
    if (config.mode == OutputMode::Raw) {
        const MasterClock clk = config.chip.clock;
        resampler_.prepare(clk.num, uint64_t(clk.den) * 8, config.hostRate, config.resampler);
    }
    prepareChain(config);
}

void TickStreamOutput::prepareLike(const TickStreamOutput& other) {
    if (other.config_.mode == OutputMode::Raw) resampler_.prepareLike(other.resampler_);
    prepareChain(other.config_);
}

void TickStreamOutput::prepareChain(const RenderConfig& config) {
    config_ = config;
    const MasterClock clk = config.chip.clock;
    clk8_ = uint32_t((clk.num / clk.den) / 8);
    dcBuf_.assign(size_t(1) << kDcBits, 0);
    const BoardConfig& b = config.board;
    c10_.prepare(clk.hz() / 8, b.pullUpOhm, b.pullDownOhm, b.c10Farad);
    highPass_ = FirstOrder::highPass(b.highPassHz, config.hostRate);
    mixPole_ = FirstOrder::lowPass(b.mixPoleHz, config.hostRate);
    bass_ = FirstOrder::lowShelf(lmc1992Step(b.bassDb), b.bassHz, config.hostRate);
    treble_ = FirstOrder::highShelf(lmc1992Step(b.trebleDb), b.trebleHz, config.hostRate);
    reset();
}

void TickStreamOutput::setBoardTone(int bassDb, int trebleDb, bool glide) noexcept {
    BoardConfig& b = config_.board;
    b.bassDb = bassDb;
    b.trebleDb = trebleDb;
    const uint32_t n = glide ? uint32_t(glideMs_ * 0.001 * config_.hostRate + 0.5) : 0;
    bass_.glide(FirstOrder::lowShelf(lmc1992Step(bassDb), b.bassHz, config_.hostRate), n);
    treble_.glide(FirstOrder::highShelf(lmc1992Step(trebleDb), b.trebleHz, config_.hostRate), n);
}

void TickStreamOutput::reset() noexcept {
    ticks_ = 0;
    inner_ = 0;
    hold_ = 0;
    std::fill(dcBuf_.begin(), dcBuf_.end(), int64_t(0));
    dcPos_ = 0;
    dcSum_ = 0;
    dcLive_ = 0;
    c10_.reset();
    highPass_.reset();
    mixPole_.reset();
    bass_.reset();
    treble_.reset();
    if (config_.mode == OutputMode::Raw) resampler_.reset();
}

// Same step count, accumulator and resampler phase as `other`, but an empty history and fresh filters: from now on
// both buses produce sample n from the same internal steps.
void TickStreamOutput::joinSilent(const TickStreamOutput& other) noexcept {
    reset();
    ticks_ = other.ticks_;
    inner_ = other.inner_;
    if (config_.mode == OutputMode::Raw) resampler_.joinPositionOf(other.resampler_);
}

uint64_t TickStreamOutput::ticksNeeded(uint32_t samples) const noexcept {
    if (samples == 0) return ticks_;
    // Raw: the resampler knows how far its window reaches for the last of these samples.
    if (config_.mode == OutputMode::Raw) return std::max(ticks_, resampler_.inputNeededAfter(samples - 1));
    // AtariAudio loop: each sample consumes steps until the accumulator exceeds clk8.
    uint64_t t = ticks_;
    uint32_t inner = inner_;
    const uint32_t host = config_.hostRate;
    for (uint32_t i = 0; i < samples; ++i) {
        while (inner < clk8_) {  // none for a sample above clk8
            ++t;
            inner += host;
        }
        inner -= clk8_;
    }
    return t;
}

// Same moving average as ChipRenderer::dcAdjustFloat, with 32 fraction bits instead of 16. Inline: one call per bus and
// sample.
inline float TickStreamOutput::dcAdjust(float v) noexcept {
    // A NaN or an infinity converted to int64 is undefined, and stayed in the average for 2 048 samples.
    if (!std::isfinite(v)) v = 0.0f;
    // floor(y) without std::floor (a library call on x86-64 without SSE4.1): the truncation, one less below
    // zero off a whole number.
    const double y = double(v) * 4294967296.0 + 0.5;
    int64_t fixed = int64_t(y);
    if (double(fixed) > y) --fixed;
    dcSum_ -= dcBuf_[dcPos_];
    dcSum_ += fixed;
    dcBuf_[dcPos_] = fixed;
    if (fixed != 0) dcLive_ = 1u << kDcBits;
    else if (dcLive_) --dcLive_;
    dcPos_ = (dcPos_ + 1) & ((1u << kDcBits) - 1);
    return float(double(v) - double(dcSum_) / double(int64_t(1) << (kDcBits + 32)));
}

// Muted (setMuted): the same steps consumed, none read; silence out (optimisation review 22/11/2026, O1).
void TickStreamOutput::renderMuted(float* out, uint32_t n) noexcept {
    if (config_.mode == OutputMode::Raw) {
        // The inputs of the n outputs skipped at once, then their positions (optimisation review 27/11/2026, OA2).
        if (n == 0) return;
        const uint64_t need = std::max(ticks_, resampler_.inputNeededAfter(n - 1));
        resampler_.skip(need - ticks_);
        ticks_ = need;
        resampler_.skipOutputs(n);  // muted: moves on, gives 0
        std::fill(out, out + n, 0.0f);
        return;
    }
    const uint32_t host = config_.hostRate;
    for (uint32_t i = 0; i < n; ++i) {
        for (; inner_ < clk8_; inner_ += host) ++ticks_;
        inner_ -= clk8_;
        out[i] = 0.0f;
    }
}

// The sound kept again after a mute: the steps go on, the history and the filters start from silence.
void TickStreamOutput::restartAfterMute() noexcept {
    if (config_.mode == OutputMode::Raw) resampler_.clearHistory();
    hold_ = 0;
    std::fill(dcBuf_.begin(), dcBuf_.end(), int64_t(0));
    dcPos_ = 0;
    dcSum_ = 0;
    dcLive_ = 0;
    c10_.reset();
    highPass_.reset();
    mixPole_.reset();
    bass_.reset();
    treble_.reset();
}

void TickStreamOutput::render(const float* ticks, uint64_t firstTick, float* out, uint32_t n) noexcept {
    if (muted_) {
        renderMuted(out, n);
        return;
    }
    const bool dc = config_.dc == DcFilter::MovingAverage;
    const bool board = config_.board.chain != BoardChain::Raw;
    const bool c10 = config_.board.chain == BoardChain::ST;
    // Value of internal step t, through C10 on the ST chain (at the internal step, like ChipRenderer).
    auto at = [&](uint64_t t) {
        const float x = ticks[t - firstTick];
        return c10 ? c10_.process(x) : double(x);
    };
    switch (config_.mode) {
    case OutputMode::Raw:
        // A silent bus (optimisation review 27/11/2026, OA1): no board chain, the moving average and the resampler's
        // ring all zero, the next window silent, and every step these samples read zero: each sample would be +0
        // (a silent window gives +0, and dcAdjust(+0) on a zero ring gives +0). The steps are skipped (the ring stays
        // zero), the positions and the average's index move on.
        if (!board && dcLive_ == 0 && n > 0 && resampler_.quiet()) {
            const uint64_t end = std::max(ticks_, resampler_.inputNeededAfter(n - 1));
            const float* x = ticks + (ticks_ - firstTick);
            const size_t len = size_t(end - ticks_);
            bool zero = true;
            for (size_t k = 0; k < len; ++k) zero &= x[k] == 0.0f;
            if (zero) {
                resampler_.skip(end - ticks_);
                ticks_ = end;
                resampler_.skipOutputs(n);
                std::fill(out, out + n, 0.0f);
                if (dc) dcPos_ = (dcPos_ + n) & ((1u << kDcBits) - 1);
                break;
            }
        }
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t need = resampler_.inputNeeded();
            for (; ticks_ < need; ++ticks_) resampler_.push(float(at(ticks_)));
            float y = resampler_.pull();
            if (board) y = float(boardPost(y));
            else if (dc) y = dcAdjust(y);
            out[i] = y;
        }
        break;
    case OutputMode::RawBox:
    case OutputMode::Retro: {
        // AtariAudio's loop, as in ChipRenderer::render: average (RawBox) or last (Retro) of the steps of each sample.
        const bool box = config_.mode == OutputMode::RawBox;
        const uint32_t host = config_.hostRate;
        for (uint32_t i = 0; i < n; ++i) {
            double acc = 0, last = hold_;
            int count = 0;
            // At least one step while the host rate is at most clk8; above it, the last level held.
            while (inner_ < clk8_) {
                last = at(ticks_);
                acc += last;
                ++count;
                ++ticks_;
                inner_ += host;
            }
            inner_ -= clk8_;
            hold_ = last;
            float y = float(box && count > 0 ? acc / count : last);
            if (board) y = float(boardPost(y));
            else if (dc) y = dcAdjust(y);
            out[i] = y;
        }
        break;
    }
    }
}

}  // namespace stym::ymcore
