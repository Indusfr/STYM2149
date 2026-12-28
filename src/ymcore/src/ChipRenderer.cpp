// STYM2149 — ymcore
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The RawBox and Retro modes and the DC removal follow Ym2149c::ComputeNextSample and Ym2149c::dcAdjust of
// AtariAudio 1.26 (© 2026 Arnaud Carré, MIT licence).
#include "ymcore/ChipRenderer.h"

#include <algorithm>
#include <cmath>

namespace stym::ymcore {

namespace {
// ceil(s × num / den) without overflow as long as den × num fits in 64 bits.
uint64_t mulDivCeil(uint64_t s, uint64_t num, uint64_t den) noexcept {
    const uint64_t q = s / den, r = s % den;
    return q * num + (r * num + den - 1) / den;
}
}  // namespace

void ChipRenderer::prepare(const RenderConfig& config) {
    config_ = config;
    chip_.setConfig(config.chip);
    const MasterClock clk = config.chip.clock;
    // AtariAudio works with an integer clock: clk/8 rounded down (2 000 000 → 250 000).
    clk8_ = uint32_t((clk.num / clk.den) / 8);
    // The sinc resampler takes the exact internal step rate, num / (den × 8) Hz, as its input rate.
    if (config.mode == OutputMode::Raw) resampler_.prepare(clk.num, uint64_t(clk.den) * 8, config.hostRate, config.resampler);
    dcBuf_.assign(size_t(1) << kDcBits, 0);
    dcBufFixed_.assign(size_t(1) << kDcBits, 0);
    // C10 filters each internal step; the other board filters run on the host-rate output.
    const BoardConfig& b = config.board;
    c10_.prepare(clk.hz() / 8, b.pullUpOhm, b.pullDownOhm, b.c10Farad);
    sideC10L_.prepare(clk.hz() / 8, b.pullUpOhm, b.pullDownOhm, b.c10Farad);
    sideC10R_.prepare(clk.hz() / 8, b.pullUpOhm, b.pullDownOhm, b.c10Farad);
    highPass_ = FirstOrder::highPass(b.highPassHz, config.hostRate);
    mixPole_ = FirstOrder::lowPass(b.mixPoleHz, config.hostRate);
    bass_ = FirstOrder::lowShelf(lmc1992Step(b.bassDb), b.bassHz, config.hostRate);
    treble_ = FirstOrder::highShelf(lmc1992Step(b.trebleDb), b.trebleHz, config.hostRate);
    // The side: the board's filters, or a 20 Hz high-pass in the place of the DC removal.
    if (config.side) {
        if (config.mode == OutputMode::Raw)
            sideRs_.prepare(clk.num, uint64_t(clk.den) * 8, config.hostRate, config.resampler);
        const bool board = b.chain != BoardChain::Raw;
        sideHp_ = FirstOrder::highPass(board ? b.highPassHz : 20.0, config.hostRate);
        sideMix_ = mixPole_;
        sideBass_ = bass_;
        sideTreble_ = treble_;
    }
    const uint16_t* mix = tables::mixTable(config.chip.mix);
    for (int v = 0; v < 3; ++v)
        for (int l = 0; l < 32; ++l) alone_[size_t(v)][size_t(l)] = float(mix[uint32_t(l) << (5 * v)]);
    // The focus: the output's table shared, only its history allocated; its filters as the side's.
    if (config.mode == OutputMode::Raw) focusRs_.prepareLike(resampler_);
    focusHp_ = FirstOrder::highPass(b.chain != BoardChain::Raw ? b.highPassHz : 20.0, config.hostRate);
    focusMix_ = mixPole_;
    focusBass_ = bass_;
    focusTreble_ = treble_;
    focusMask_ = 0;
    reset();
}

void ChipRenderer::setBoardTone(int bassDb, int trebleDb, bool glide) noexcept {
    BoardConfig& b = config_.board;
    b.bassDb = bassDb;
    b.trebleDb = trebleDb;
    const uint32_t n = glide ? uint32_t(glideMs_ * 0.001 * config_.hostRate + 0.5) : 0;
    bass_.glide(FirstOrder::lowShelf(lmc1992Step(bassDb), b.bassHz, config_.hostRate), n);
    treble_.glide(FirstOrder::highShelf(lmc1992Step(trebleDb), b.trebleHz, config_.hostRate), n);
    if (config_.side) {
        sideBass_.glide(FirstOrder::lowShelf(lmc1992Step(bassDb), b.bassHz, config_.hostRate), n);
        sideTreble_.glide(FirstOrder::highShelf(lmc1992Step(trebleDb), b.trebleHz, config_.hostRate), n);
    }
    focusBass_.glide(FirstOrder::lowShelf(lmc1992Step(bassDb), b.bassHz, config_.hostRate), n);
    focusTreble_.glide(FirstOrder::highShelf(lmc1992Step(trebleDb), b.trebleHz, config_.hostRate), n);
}

float ChipRenderer::sideOf(int level) const noexcept {
    if (pan_[0] == 0 && pan_[1] == 0 && pan_[2] == 0) return 0;
    const uint16_t lv = chip_.levels();
    const float a = alone_[0][lv & 31u], b = alone_[1][lv >> 5 & 31u], c = alone_[2][lv >> 10 & 31u];
    const float sum = a + b + c;
    return sum > 0 ? float(level) * (pan_[0] * a + pan_[1] * b + pan_[2] * c) / sum : 0.0f;
}

float ChipRenderer::sideFiltered(double v) noexcept {
    v = sideHp_.process(v);
    if (config_.board.chain == BoardChain::STE) v = sideTreble_.process(sideBass_.process(sideMix_.process(v)));
    return float(v);
}

void ChipRenderer::setFocus(uint8_t mask) noexcept {
    mask &= 7u;
    if (mask && !focusMask_) {  // back: from silence, in time with the output
        if (config_.mode == OutputMode::Raw) {
            focusRs_.reset();
            focusRs_.joinPositionOf(resampler_);
        }
        focusHp_.reset();
        focusMix_.reset();
        focusBass_.reset();
        focusTreble_.reset();
        holdFocus_ = 0;
    }
    focusMask_ = mask;
}

float ChipRenderer::focusOf() const noexcept {
    const uint16_t lv = chip_.levels();
    float v = 0;
    for (unsigned c = 0; c < 3; ++c)
        if ((focusMask_ >> c) & 1u) v += alone_[c][(lv >> (5 * c)) & 31u];
    return v;
}

float ChipRenderer::focusFiltered(double v) noexcept {
    v = focusHp_.process(v);
    if (config_.board.chain == BoardChain::STE) v = focusTreble_.process(focusBass_.process(focusMix_.process(v)));
    return float(v);
}

void ChipRenderer::reset() noexcept {
    chip_.reset();
    queue_.clear();
    nextDueTick_ = UINT64_MAX;
    ticks_ = samples_ = forced_ = 0;
    inner_ = 0;
    holdRaw_ = 0;
    holdBoard_ = 0;
    std::fill(dcBuf_.begin(), dcBuf_.end(), int16_t(0));
    std::fill(dcBufFixed_.begin(), dcBufFixed_.end(), int64_t(0));
    dcPos_ = 0;
    dcSum_ = 0;
    dcSumFixed_ = 0;
    c10_.reset();
    highPass_.reset();
    mixPole_.reset();
    bass_.reset();
    treble_.reset();
    if (config_.mode == OutputMode::Raw) resampler_.reset();
    focusMask_ = 0;  // the focus starts again with its next setFocus
    if (config_.side) {
        if (config_.mode == OutputMode::Raw) sideRs_.reset();
        sideHp_.reset();
        sideMix_.reset();
        sideBass_.reset();
        sideTreble_.reset();
        holdSide_ = 0;
    }
}

// Muted (setMuted): the same steps counted and the same writes applied at their step, without running the chip, the
// resamplers or the filters; silence out. The exports that only read the registers or the notes spent most of their
// time here (optimisation review 22/11/2026, O1).
void ChipRenderer::renderMuted(float* out, uint32_t n, uint16_t* levels) noexcept {
    const bool side = config_.side;
    if (config_.mode == OutputMode::Raw) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t need = resampler_.inputNeeded();
            if (ticks_ < need) {
                const uint64_t from = ticks_;
                for (; ticks_ < need; ++ticks_) applyDue();
                resampler_.skip(need - from);
                if (side) sideRs_.skip(need - from);
            }
            // Muted: moves on, gives 0 (its position alone, without the call of pull(): OA2).
            resampler_.skipOutputs(1);
            if (side) sideRs_.skipOutputs(1);
            out[i] = 0.0f;
            if (levels) levels[i] = chip_.levels();
        }
        return;
    }
    const uint32_t host = config_.hostRate;
    for (uint32_t i = 0; i < n; ++i) {
        for (; inner_ < clk8_; inner_ += host) {
            applyDue();
            ++ticks_;
        }
        inner_ -= clk8_;
        out[i] = 0.0f;
        if (levels) levels[i] = chip_.levels();
    }
}

// The sound kept again after a mute (setMuted): the registers stay, the rest starts again from silence.
void ChipRenderer::restartAfterMute() noexcept {
    chip_.restart();
    focusMask_ = 0;  // the focus too, from its next setFocus
    if (config_.mode == OutputMode::Raw) resampler_.clearHistory();
    holdRaw_ = 0;
    holdBoard_ = 0;
    std::fill(dcBuf_.begin(), dcBuf_.end(), int16_t(0));
    std::fill(dcBufFixed_.begin(), dcBufFixed_.end(), int64_t(0));
    dcPos_ = 0;
    dcSum_ = 0;
    dcSumFixed_ = 0;
    c10_.reset();
    highPass_.reset();
    mixPole_.reset();
    bass_.reset();
    treble_.reset();
    if (config_.side) restartSide();
}

void ChipRenderer::restartSide() noexcept {
    if (config_.mode == OutputMode::Raw) sideRs_.clearHistory();
    sideHp_.reset();
    sideMix_.reset();
    sideBass_.reset();
    sideTreble_.reset();
    // From the mix's own C10, so that both sides start where the output is.
    sideC10L_.setState(c10_.state());
    sideC10R_.setState(c10_.state());
    holdSide_ = 0;
}

void ChipRenderer::write(uint64_t masterCycle, uint8_t reg, uint8_t value) noexcept {
    if (queue_.full()) {
        const RegisterWrite& w = queue_.front();
        chip_.writeRegister(w.reg, w.value);
        queue_.pop();
        ++forced_;
    }
    queue_.push(masterCycle, reg, value);
    nextDueTick_ = dueTick(queue_.front().cycle);
}

uint64_t ChipRenderer::cycleAtSample(uint64_t sample) const noexcept {
    const MasterClock clk = config_.chip.clock;
    // Raw: the exact instant s / host rate, rounded up to the next internal step: 8 × ceil(s × clk / (8 × host)).
    if (config_.mode == OutputMode::Raw) return 8 * mulDivCeil(sample, clk.num, uint64_t(clk.den) * 8 * config_.hostRate);
    // RawBox / Retro: sample s starts at step ceil(s × clk8 / host rate) (AtariAudio loop, valid as long as the
    // host rate does not exceed clk/8).
    return 8 * mulDivCeil(sample, clk8_, config_.hostRate);
}

// Subtracts the mean of the last 2 048 outputs (this one included) from the output; the sum is kept up to date by
// removing the value that leaves the ring and adding the one that enters it.
int16_t ChipRenderer::dcAdjust(int16_t v) noexcept {
    dcSum_ -= dcBuf_[dcPos_];
    dcSum_ += v;
    dcBuf_[dcPos_] = v;
    dcPos_ = (dcPos_ + 1) & ((1u << kDcBits) - 1);
    return int16_t(int32_t(v) - (dcSum_ >> kDcBits));
}

// Inline: one call per sample and chip (optimisation review 27/11/2026, OA10).
inline float ChipRenderer::dcAdjustFloat(float v) noexcept {
    // Exact sum in fixed point (16 fraction bits): no drift over long durations. floor(y) without std::floor (a
    // library call on x86-64 without SSE4.1), as TickStreamOutput::dcAdjust: the truncation, one less below
    // zero off a whole number.
    const double y = double(v) * 65536.0 + 0.5;
    int64_t fixed = int64_t(y);
    if (double(fixed) > y) --fixed;
    dcSumFixed_ -= dcBufFixed_[dcPos_];
    dcSumFixed_ += fixed;
    dcBufFixed_[dcPos_] = fixed;
    dcPos_ = (dcPos_ + 1) & ((1u << kDcBits) - 1);
    return float(double(v) - double(dcSumFixed_) / double(int64_t(1) << (kDcBits + 16)));
}

void ChipRenderer::render(float* out, uint32_t n, uint16_t* levels) noexcept {
    constexpr float kScale = 1.0f / 32768.0f;
    const bool dc = config_.dc == DcFilter::MovingAverage;
    const bool board = config_.board.chain != BoardChain::Raw;
    const bool c10 = config_.board.chain == BoardChain::ST;
    // A stereo-width side output is rendered too, while a pan is set; otherwise its resampler moves
    // on in step (skipSide) and the side is 0.
    const bool side = config_.side && panOn_;
    const bool skipSide = config_.side && !panOn_;
    float* sideOut = sideOut_;
    if (sideOut) sideOut_ += n;
    if (side && sideRestart_) restartSide();
    sideRestart_ = false;
    if (sideOut && !side && !muted_) std::fill(sideOut, sideOut + n, 0.0f);
    const bool focus = focusMask_ != 0;  // the channels of a focused track
    float* focusOut = focusOut_;
    if (focusOut) focusOut_ += n;
    if (muted_) {
        renderMuted(out, n, levels);
        if (sideOut) std::fill(sideOut, sideOut + n, 0.0f);
        if (focusOut) std::fill(focusOut, focusOut + n, 0.0f);
        focusMask_ = 0;  // its resampler not kept in step: back from silence
        samples_ += n;
        return;
    }
    switch (config_.mode) {
    case OutputMode::Raw:
        // Runs the chip as far as the resampler needs for its next output (the writes are applied just before the
        // step they are due at), then pulls that output. The board chains replace the DC filter.
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t need = resampler_.inputNeeded();
            while (ticks_ < need) {
                applyDue();
                const int level = chip_.tick();
                resampler_.push(c10 ? float(c10_.process(level)) : float(level));
                if (side) sideRs_.push(float(sideIn(level)));
                else if (skipSide) sideRs_.skip(1);
                if (focus) focusRs_.push(focusOf());
                ++ticks_;
            }
            float y = resampler_.pull();
            if (board) y = float(boardPost(y));
            else if (dc) y = dcAdjustFloat(y);
            out[i] = y * kScale;
            if (side) {
                const float s = sideFiltered(sideRs_.pull()) * kScale;
                if (sideOut) sideOut[i] = s;
            } else if (skipSide) {
                sideRs_.skipOutputs(1);
            }
            if (focus) {
                const float f = focusFiltered(focusRs_.pull()) * kScale;
                if (focusOut) focusOut[i] = f;
            }
            if (levels) levels[i] = chip_.levels();
        }
        break;
    case OutputMode::RawBox:
    case OutputMode::Retro: {
        // AtariAudio's loop: each sample runs internal steps until the phase accumulator reaches clk8 (clk8 / host
        // steps per sample on average); RawBox averages them, Retro keeps the last one.
        const bool box = config_.mode == OutputMode::RawBox;
        const uint32_t host = config_.hostRate;
        if (board) {
            // ST and STE chains: same steps and same average, in floating point after C10.
            for (uint32_t i = 0; i < n; ++i) {
                double acc = 0, last = holdBoard_, sacc = 0, slast = holdSide_, facc = 0, flast = holdFocus_;
                int count = 0;
                // At least one step while the host rate is at most clk8 (AtariAudio's do-while, bit for bit); above it
                // (a slow clock, 384 kHz), a sample may have no step of its own: it holds the last level.
                while (inner_ < clk8_) {
                    applyDue();
                    const int level = chip_.tick();
                    last = c10 ? c10_.process(level) : double(level);
                    acc += last;
                    if (side) {
                        slast = sideIn(level);
                        sacc += slast;
                    }
                    if (focus) {
                        flast = focusOf();
                        facc += flast;
                    }
                    ++count;
                    ++ticks_;
                    inner_ += host;
                }
                inner_ -= clk8_;
                holdBoard_ = last;
                out[i] = float(boardPost(box && count > 0 ? acc / count : last)) * kScale;
                if (side) {
                    holdSide_ = slast;
                    const float sv = sideFiltered(box && count > 0 ? sacc / count : slast) * kScale;
                    if (sideOut) sideOut[i] = sv;
                }
                if (focus) {
                    holdFocus_ = flast;
                    const float f = focusFiltered(box && count > 0 ? facc / count : flast) * kScale;
                    if (focusOut) focusOut[i] = f;
                }
                if (levels) levels[i] = chip_.levels();
            }
            break;
        }
        // Raw chain: integer arithmetic, as AtariAudio computes it (bit-for-bit comparisons).
        for (uint32_t i = 0; i < n; ++i) {
            int acc = 0, count = 0, last = holdRaw_;
            double sacc = 0, slast = holdSide_, facc = 0, flast = holdFocus_;
            while (inner_ < clk8_) {  // as above
                applyDue();
                last = chip_.tick();
                acc += last;
                if (side) {
                    slast = sideOf(last);
                    sacc += slast;
                }
                if (focus) {
                    flast = focusOf();
                    facc += flast;
                }
                ++count;
                ++ticks_;
                inner_ += host;
            }
            inner_ -= clk8_;
            holdRaw_ = last;
            int16_t v = int16_t(box && count > 0 ? acc / count : last);
            if (dc) v = dcAdjust(v);
            out[i] = float(v) * kScale;
            if (side) {
                holdSide_ = slast;
                const float sv = sideFiltered(box && count > 0 ? sacc / count : slast) * kScale;
                if (sideOut) sideOut[i] = sv;
            }
            if (focus) {
                holdFocus_ = flast;
                const float f = focusFiltered(box && count > 0 ? facc / count : flast) * kScale;
                if (focusOut) focusOut[i] = f;
            }
            if (levels) levels[i] = chip_.levels();
        }
        break;
    }
    }
    samples_ += n;
}

}  // namespace stym::ymcore
