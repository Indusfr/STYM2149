// STYM2149 — plugincore: sample of the STE DMA track from a file, its tools
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Loading like the Digidrums (toDigidrum): linear resampling to the slot rate (the next sample counts as 0 after the
// end), then signed bytes round(v × 127) clamped to -128..127, the whole file (bytes interleaved left then right in
// stereo; once 32 KB at most, the memory of the chosen STE now limiting the samples, SteMemory.h). Mono:
// first channel of the file, like the Digidrums; stereo: the first two (a single channel: copied). Raw file (.raw,
// .spl, .sam): bytes taken as they are.
// Destructive tools (X15: maxYMiser): Sign flips the most significant bit of each byte (signed ↔ unsigned), Gain
// multiplies by a gain in dB and clips (steps in a row from the bytes before them); Normalize, Reverse and Fade
// out are those of the Digidrums.
#pragma once
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace stym::plugin {

// All functions here allocate or edit sample vectors: message thread (DMA window, imports), never the audio thread.
// Bytes are signed 8-bit; a stereo sample interleaves left then right. Rates are in Hz.
// Sample at `targetRate`, stereo when `right` is not empty (the caller passes the same channel twice to make stereo
// from a mono file).
std::vector<int8_t> toDmaSample(std::span<const float> left, std::span<const float> right, double sampleRate,
                                double targetRate);
// Resample option of the DMA window: the bytes read at `fromHz` taken again at `toHz` by the same linear
// interpolation, so that the sample keeps its length in time and its pitch.
std::vector<int8_t> dmaResample(std::span<const int8_t> bytes, bool stereo, double fromHz, double toHz);
// Raw file; in stereo, cut to an even count so that each frame has both of its bytes.
std::vector<int8_t> dmaRaw(std::span<const uint8_t> bytes, bool stereo);
// The Sign and Gain tools (see above), in place.
void dmaSign(std::vector<int8_t>& bytes) noexcept;
void dmaGain(std::vector<int8_t>& bytes, double db) noexcept;

// A tool of the DMA window on a sample: mono, the whole sample; stereo, the channels chosen (`channels` bit 0
// left, bit 1 right), each taken out of the interleaved bytes, processed and put back, so that Reverse and Fade out
// follow the frames. Normalize gives the chosen channels one gain, keeping their balance. `db`: step of Gain.
// FadeIn, Invert (the phase: each byte negated, -128 giving 127), LowPass and HighPass (cutoff `db` in Hz, at
// the sample's rate `rateHz`).
enum class DmaTool : uint8_t { Normalize, Reverse, FadeOut, Sign, Gain, FadeIn, Invert, LowPass, HighPass };
void dmaTool(std::vector<int8_t>& bytes, bool stereo, unsigned channels, DmaTool tool, double db = 0,
             double rateHz = 0);
// A stereo sample's left and right bytes swapped.
void dmaSwapSides(std::vector<int8_t>& bytes) noexcept;
// Advised rate: the index of the lowest of the four rates, not above `rate`, whose half keeps the sound (each
// channel low-passed there loses no more than about 30 dB under its level, nor than the rounding of 8-bit bytes).
int dmaAdvisedRate(std::span<const int8_t> bytes, bool stereo, int rate);

// Gain steps in a row (-3 dB, +3 dB of the DMA and Digidrums windows): each one computed from the bytes before
// the first, with the total of the run, so that a step down after a clipped step up gives the clipped peaks back. The
// run ends when the bytes are no longer those its last step left (another tool, an undo, another slot or channels).
// Message thread: one GainRun lives in the DMA window and one in the Digidrums window.
class GainRun {
public:
    // Bytes the run's total, `db` included, applies to: `now`, the present bytes of `key` (slot and channels), when a
    // new run starts; otherwise the bytes before its first step.
    const std::vector<int8_t>& step(int key, const std::vector<int8_t>& now, double db);
    double total() const noexcept { return db_; }  // total gain of the run in dB
    void gave(std::vector<int8_t> bytes) { last_ = std::move(bytes); }  // the bytes the step left

private:
    int key_ = -1;  // slot and channels of the run (-1: none yet)
    std::vector<int8_t> base_, last_;  // base_: bytes before the first step; last_: bytes the last step left
    double db_ = 0;
};

}  // namespace stym::plugin
