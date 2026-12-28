// STYM2149 — plugincore: the sound of an Atari monitor's speaker, for the Player's listening
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The ST played its sound through the small amplifier and speaker of its monitor (Indus, 06/11/2026 03:13-03:33).
// Two sizes, estimated from the speaker and cabinet of each family, not measured (the 19-inch monitors, SM194
// and TTM194/195, have no speaker: Indus, 06/11/2026 03:52):
// - 12-inch (SC1224, SM124, SM125): a small speaker in a shallow cabinet; few basses, a boxy middle, early saturation;
// - 14-inch (SC1425, SC1435, SM144, SM146, SM147): a larger speaker; more basses and treble, less saturation.
// Each model is a second-order high-pass (the cabinet's resonance in its Q), a peak (the cone's middle), a
// second-order low-pass (the cone's top) and the amplifier's soft clipping (c × tanh(x / c)). Each channel goes
// through its own chain, as two such monitors would play it, so that Stereo ABC and ACB stay stereo whatever the
// speaker (Indus, 26/12/2026 12:00, in the place's monitor summed to mono); Mono is the same on both.
// A change of model cross-fades over one block.
#pragma once
#include <array>
#include <cstdint>

namespace stym::plugin {

// Monitor speaker model applied to the plugin's final output (owned by the Driver). prepare() on the message thread or
// with the audio thread stopped; process() on the audio thread, no allocation, no lock.
class MonitorSpeaker {
public:
    // kDirect: no speaker (the signal unchanged); kModels: count
    enum Model : int { kDirect = 0, kMonitor12, kMonitor14, kModels };

    // Filter settings of one model (see the file comment). Frequencies in Hz, gains in dB.
    struct Voicing {
        double highPassHz, highPassQ;  // basses cut by the cabinet
        double peakHz, peakQ, peakDb;  // the cone's middle
        double lowPassHz, lowPassQ;    // treble cut by the cone
        double clip;                   // amplifier: c × tanh(x / c)
    };
    static const Voicing& voicing(Model m) noexcept;  // constant table; kDirect has a neutral voicing

    // Audio thread stopped (or not yet started).
    void prepare(uint32_t sampleRate) noexcept;
    // Audio thread: the samples of `left` and `right` (the same pointer, or right null, for mono) through the model,
    // the last model's sound faded out over the block when it changed.
    void process(Model m, float* left, float* right, uint32_t n) noexcept;
    // A new stream: model m from its first sample, without the fade of a change (an export, review of 24/12/2026).
    void start(Model m) noexcept;
    Model model() const noexcept { return now_; }  // last model processed

private:
    // Transposed direct form II biquad; coefficients set by prepare(), state z1, z2.
    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;
        double run(double x) noexcept {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    // One model's chain: high-pass, peak, low-pass, then the soft clip.
    struct Chain {
        Biquad hp, peak, lp;
        double clip = 1;
        void reset() noexcept { hp.z1 = hp.z2 = peak.z1 = peak.z2 = lp.z1 = lp.z2 = 0; }
        double run(double x) noexcept;
    };
    double sample(int m, int ch, double x) noexcept;  // through model m, channel ch (kDirect: x)

    uint32_t rate_ = 48000;
    std::array<std::array<Chain, 2>, kModels> chains_{};  // left, right
    Model now_ = kDirect;
};

}  // namespace stym::plugin
