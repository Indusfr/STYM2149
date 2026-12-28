// STYM2149 — ymcore
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// One real chip from register writes to host samples: writes timestamped in master cycles wait in a RegisterQueue,
// the Ym2149 runs at its internal step (clk/8), and the output chain brings its levels to the host rate (sinc
// resampler, or AtariAudio's averaging), removes the DC component or applies the board filters. Used by the engine in
// the 3-channel and dual-chip modes, by the YM Player and by the tools.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "ymcore/BoardFilters.h"
#include "ymcore/ChipConfig.h"
#include "ymcore/RegisterQueue.h"
#include "ymcore/SincResampler.h"
#include "ymcore/Ym2149.h"

namespace stym::ymcore {

// From the chip (clk/8) to the host rate. The board filters are in BoardConfig.
enum class OutputMode : uint8_t {
    Raw,     // chip output, resampled without aliasing (Kaiser sinc). Default.
    RawBox,  // original decimation of AtariAudio: average of the internal steps of each sample (bit for bit)
    Retro,   // last internal step of each sample: deliberate aliasing, "raw ST" colour
};

// Removal of the DC component (the chip output is unipolar), Raw chain only: the ST and STE chains have the
// high-pass of their output coupling.
enum class DcFilter : uint8_t {
    None,
    MovingAverage,  // moving average over 2 048 output samples, like AtariAudio dcAdjust
};

// Everything prepare() needs. Changing a field means a new prepare() (allocation), except the STE bass and treble
// (setBoardTone).
struct RenderConfig {
    ChipConfig chip;
    uint32_t hostRate = 48000;  // Hz
    OutputMode mode = OutputMode::Raw;
    DcFilter dc = DcFilter::MovingAverage;
    BoardConfig board{};
    SincResampler::Design resampler{};
    // The side of the stereo width (the Player view): a second output, `side`, rendered with the chip's
    // (setPan, setSideOut). Off: none, nothing more done.
    bool side = false;
};

// One chip, its queue of timestamped writes and its output chain.
// prepare() allocates (outside the audio thread). reset(), write() and render() do not allocate, do not lock
// and make no system call (threshold S11).
//
// Timestamps: a write dated at master cycle c is applied just before the first internal step k such that
// 8k >= c (step k covers cycles [8k, 8k + 8)).
class ChipRenderer {
public:
    void prepare(const RenderConfig& config);
    void reset() noexcept;
    // Bass and treble of the STE chain (BoardConfig::bassDb, trebleDb), without allocation: the filters keep their
    // state. `glide`: the shelves move to the new setting over the time of setToneGlide (during playback);
    // otherwise, or with 0 ms, at once.
    void setBoardTone(int bassDb, int trebleDb, bool glide = false) noexcept;
    // Time of that glide, 0 to kToneGlideMsMax ms; kept by prepare.
    double toneGlideMs() const noexcept { return glideMs_; }
    void setToneGlide(double ms) noexcept { glideMs_ = ms < 0 ? 0 : ms > kToneGlideMsMax ? kToneGlideMsMax : ms; }

    // Adds a timestamped write. If the queue is full, the oldest write is applied at once to make room
    // (counter forcedWrites()).
    void write(uint64_t masterCycle, uint8_t reg, uint8_t value) noexcept;

    // Produces n mono samples (1.0 = level 32 768 of the mixing table). `levels` (optional): 5-bit levels of the
    // three channels at the last internal step of each sample (Ym2149::levels), for the meters.
    void render(float* out, uint32_t n, uint16_t* levels = nullptr) noexcept;

    // Stereo width of the voices (the Player view, Indus, 16/11/2026 22:59; RenderConfig::side): at each
    // internal step, the chip's level times the share of each voice in it (its level alone in the mixing table, over
    // theirs) times its pan, -1 right to 1 left, gives the side, through the same resampling and filters as the
    // output (the shelves and the coupling; the ST's C10 left out); left = output + side, right = output - side, the
    // mono sum the chip's own. All at 0: no side.
    // The side is worked out only while a pan is set (the Mixer's YM stereo): all at 0, its resampler kept in
    // step without running, its output 0; set again, it starts from silence, as it would have been.
    void setPan(const std::array<float, 3>& pan) noexcept {
        const bool on = pan[0] != 0 || pan[1] != 0 || pan[2] != 0;
        if (on && !panOn_) sideRestart_ = true;
        panOn_ = on;
        pan_ = pan;
    }
    // Where the next renders write the side, n values each, the pointer moving on; null: not written.
    void setSideOut(float* side) noexcept { sideOut_ = side; }
    // The channels in `mask` alone (bit c: channel c), for the spectrum analyser of a track in the 3-channel modes
    // (Indus, 04/12/2026 05:22: « l'affichage des graves de l'analyseur de spectre n'est pas correct, c'est
    // particulièrement visible avec le canal C »): each internal step, their levels alone in the mixing table,
    // brought to the host rate as the output is (the sinc resampler in Raw mode, AtariAudio's steps otherwise) and
    // filtered as the side (the coupling high-pass or 20 Hz, and the STE's stages; C10 left out). Their levels taken
    // at the host rate instead folded the chip's harmonics into the bass, with their DC. Mask 0: none, nothing more
    // done; another mask once off starts again from silence, in time with the output. A muted render turns it off.
    void setFocus(uint8_t mask) noexcept;
    // Where the next renders write the focus, n values each, the pointer moving on; null: not written.
    void setFocusOut(float* out) noexcept { focusOut_ = out; }
    bool focusOn() const noexcept { return focusMask_ != 0; }

    // Applies at once the writes due before the next internal step. No effect on the sound (they would be
    // applied just before that step); used to observe the chip state between two calls (S1).
    void flushDue() noexcept { applyDue(); }

    // Master cycle of the first internal step at the instant of sample s or after it.
    uint64_t cycleAtSample(uint64_t sample) const noexcept;

    // Delay of the sinc resampler (Raw mode), in host samples: output n carries the chip's sound at sample
    // n - latencySamples(). The other modes have none.
    uint32_t latencySamples() const noexcept { return config_.mode == OutputMode::Raw ? resampler_.latency() : 0; }
    uint64_t samplesRendered() const noexcept { return samples_; }
    uint64_t ticksRendered() const noexcept { return ticks_; }
    uint64_t forcedWrites() const noexcept { return forced_; }
    uint64_t reorderedWrites() const noexcept { return queue_.reordered(); }

    const RenderConfig& config() const noexcept { return config_; }
    Ym2149& chip() noexcept { return chip_; }
    const Ym2149& chip() const noexcept { return chip_; }
    const SincResampler& resampler() const noexcept { return resampler_; }
    // A render whose sound is not kept (Engine::setOutputMuted): the writes are applied at their step as always (the
    // registers read back are those played), but the chip is not stepped and the output is 0, in every mode. Muting
    // is meant to last (OfflineRender::advance): when the sound is kept again, the chip's generators, the
    // resamplers' history and the output filters start again from silence (restartAfterMute), not from where they
    // froze (optimisation review 22/11/2026, O1).
    void setMuted(bool muted) noexcept {
        if (muted_ && !muted) restartAfterMute();
        muted_ = muted;
        resampler_.setMuted(muted);
        sideRs_.setMuted(muted);
    }

private:
    // Applies every queued write due at or before the next internal step (ticks_).
    void applyDue() noexcept {
        while (ticks_ >= nextDueTick_) {
            const RegisterWrite& w = queue_.front();
            chip_.writeRegister(w.reg, w.value);
            queue_.pop();
            nextDueTick_ = queue_.empty() ? UINT64_MAX : dueTick(queue_.front().cycle);
        }
    }
    void renderMuted(float* out, uint32_t n, uint16_t* levels) noexcept;
    void restartAfterMute() noexcept;
    void restartSide() noexcept;  // the side's resampler history and filters back to silence
    // First internal step k with 8k >= cycle.
    static uint64_t dueTick(uint64_t cycle) noexcept { return (cycle + 7) >> 3; }
    // DC removal: integer version of the RawBox and Retro modes (AtariAudio's), floating-point version of Raw.
    int16_t dcAdjust(int16_t v) noexcept;
    float dcAdjustFloat(float v) noexcept;
    // Board filters at the host rate: coupling high-pass, then the pole of the stage where the DMA sound joins the YM
    // and the LMC1992 shelves (STE).
    double boardPost(double v) noexcept {
        v = highPass_.process(v);
        if (config_.board.chain == BoardChain::STE) v = mixPole_.process(v);
        if (config_.board.chain == BoardChain::STE) v = treble_.process(bass_.process(v));
        return v;
    }

    RenderConfig config_{};
    Ym2149 chip_;
    RegisterQueue queue_;
    SincResampler resampler_;
    uint64_t nextDueTick_ = UINT64_MAX;  // due step of the oldest queued write; UINT64_MAX when the queue is empty
    uint64_t ticks_ = 0;                 // internal steps run since reset()
    uint64_t samples_ = 0;
    uint64_t forced_ = 0;
    // AtariAudio decimation: integer internal clock clk/8 and phase accumulator (+ host rate per internal step; a
    // sample is complete each time it reaches clk8_).
    uint32_t clk8_ = 250000;
    uint32_t inner_ = 0;
    // Last level of RawBox and Retro, held by a sample without a step of its own (host rate above clk8).
    int holdRaw_ = 0;
    double holdBoard_ = 0;
    // Moving average of the DC component (2 048 values): ring of the last outputs and their running sum, integer for
    // dcAdjust, fixed point for dcAdjustFloat.
    static constexpr uint32_t kDcBits = 11;
    std::vector<int16_t> dcBuf_;
    std::vector<int64_t> dcBufFixed_;
    uint32_t dcPos_ = 0;
    int32_t dcSum_ = 0;
    int64_t dcSumFixed_ = 0;
    // ST and STE chains: C10 at the internal step, the rest at the host rate.
    AsymmetricRc c10_;
    // The ST's C10 on each side of the YM voices in stereo (Indus, 11/12/2026 20:56): left the mix plus the
    // side, right the mix minus it, each through its own C10; the side is half their difference.
    AsymmetricRc sideC10L_, sideC10R_;
    double sideIn(int level) noexcept {
        const double s = sideOf(level);
        if (config_.board.chain != BoardChain::ST) return s;
        return 0.5 * (sideC10L_.process(level + s) - sideC10R_.process(level - s));
    }
    FirstOrder highPass_, mixPole_, bass_, treble_;
    // The side: its resampler, its filters, each voice's level alone in the mixing table, the last step's
    // weight for a sample without a step of its own.
    float sideOf(int level) const noexcept;
    float sideFiltered(double v) noexcept;
    SincResampler sideRs_;
    FirstOrder sideHp_, sideMix_, sideBass_, sideTreble_;
    std::array<std::array<float, 32>, 3> alone_{};
    std::array<float, 3> pan_{};
    bool panOn_ = false, sideRestart_ = false;  // a pan set; the side to start again from silence (setPan)
    float* sideOut_ = nullptr;
    double holdSide_ = 0;
    // The focus (setFocusOut): its resampler (the output's table), its filters, its channels.
    float focusOf() const noexcept;
    float focusFiltered(double v) noexcept;
    SincResampler focusRs_;
    FirstOrder focusHp_, focusMix_, focusBass_, focusTreble_;
    uint8_t focusMask_ = 0;
    float* focusOut_ = nullptr;
    double holdFocus_ = 0;
    bool muted_ = false;  // setMuted
    double glideMs_ = 0;  // glide of a bass or treble change during playback
};

}  // namespace stym::ymcore
