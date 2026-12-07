// STYM2149 — plugincore: Digidrum sample from a decoded audio file, Digidrum editor
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// In short: an audio file becomes a Digidrum sample of 4-bit values (0-15) that the YM2149 plays by writing them into a
// channel's volume register. (#drumFile is the prototype's file input for Digidrums; DRUM_LEN_MAX its 3 s limit.)
// Loading as in the prototype (#drumFile): linear resampling to 7800 Hz (the next sample counts as 0 after the end),
// 4-bit quantisation round(v × 7.5 + 7.5) clamped to 0-15, the whole file (the prototype kept 3 s, DRUM_LEN_MAX; the
// memory of the Atari limits the samples). The browser first decoded the file at the rate of its audio
// context; here, we start from the rate of the file. The prototype took the first channel of a stereo file; the Stereo
// menu of the Digidrums window chooses the left one, the right one or both mixed (Indus, 29/10/2026 01:41-01:43).
//
// Digidrum editor: each slot has a name, its playback (rate at the root note, fine tune, held loop:
// ymengine::DigidrumSlot), a 4-bit conversion mode and, since loading, a signed 8-bit source at the slot rate, from
// which the 4-bit values are recomputed (conversion changed, tools). Without a source (older state), the
// source is derived from the 4-bit values by the inverse linear conversion.
// - Linear: round(s / 127 × 7.5 + 7.5), the quantisation of the prototype;
// - YM levels: the 4-bit level whose chip output (measured mixing table, a single channel, level 2n + 1)
//   is closest to the source, placed linearly between levels 0 and 15: the shape of the sample passes
//   through unchanged despite the logarithmic law of the volumes.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/SharedSamples.h"
#include "ymengine/Params.h"

namespace stym::plugin {

inline constexpr size_t kDigidrumNameMax = 16;  // characters of a slot name

// How the 4-bit values are computed from the 8-bit source (see above).
enum class DigiConvert : uint8_t { Linear, YmLevels };

// What the Digidrum editor keeps for one slot besides its 4-bit values, saved with the project.
struct DigidrumSlotState {
    std::string name;                 // 16 printable characters at most
    ymengine::DigidrumSlot play{};    // rate, root note, fine tune, loop
    DigiConvert convert = DigiConvert::YmLevels;  // as loud as the DMA
    SharedSamples<int8_t> source;     // signed 8-bit at the slot rate; empty: the 4-bit values only
    bool operator==(const DigidrumSlotState&) const = default;
};

// Channel of a stereo file that a slot loads, kept in the preferences under kDigiStereoPref as its name.
enum class DigiStereo : uint8_t { Left, Right, Mix };
inline constexpr std::string_view kDigiStereoPref = "digiStereo";
std::string_view digiStereoName(DigiStereo s) noexcept;  // "left", "right", "mix"
DigiStereo digiStereoOf(std::string_view name) noexcept;  // Mix for an unknown name
// The channel loaded: `left`, `right` (left when empty: a mono file) or their mean, as long as the shorter one.
std::vector<float> digidrumChannel(std::span<const float> left, std::span<const float> right, DigiStereo s);

// 4-bit values of the prototype (Linear) at rate `rateHz` (7800 Hz: loading as in the prototype).
std::vector<uint8_t> toDigidrum(std::span<const float> channel, double sampleRate, double rateHz = 7800);
// Signed 8-bit source at the same rate: round(v × 127) clamped to -128..127.
std::vector<int8_t> toDigidrumSource(std::span<const float> channel, double sampleRate, double rateHz = 7800);
// 4-bit value of a source byte, and those of a source.
uint8_t digidrumNibble(int8_t source, DigiConvert mode) noexcept;
std::vector<uint8_t> digidrumNibbles(std::span<const int8_t> source, DigiConvert mode);
// Source derived from 4-bit values (inverse linear conversion): round((n - 7.5) / 7.5 × 127).
std::vector<int8_t> digidrumSourceOf(std::span<const uint8_t> nibbles);
// Source of 4-bit values played as they are at the YM levels (a YM-Tracker digidrum): for each value, the byte
// nearest to the output of its level that the YmLevels conversion brings back to it.
std::vector<int8_t> digidrumSourceOfLevels(std::span<const uint8_t> nibbles);
// Source derived from 4-bit values by the inverse of conversion `mode`: the one that brings the same values back.
std::vector<int8_t> digidrumSourceOf(std::span<const uint8_t> nibbles, DigiConvert mode);
// Playback settings of a slot for the engine: `play` with the value of silence of its conversion (rest).
// Without allocation: the driver calls it on the audio thread.
ymengine::DigidrumSlot digidrumEngineSlot(const DigidrumSlotState& s) noexcept;

// All the functions of this file but digidrumEngineSlot allocate or edit whole samples: message thread (Digidrums
// window, imports), never the audio thread.
// Editor tools, on the source: Normalize (peak at ±127), Reverse, Fade out (linear over the whole sample).
void digiNormalize(std::vector<int8_t>& s) noexcept;
void digiReverse(std::vector<int8_t>& s) noexcept;
void digiFadeOut(std::vector<int8_t>& s) noexcept;

// More tools of the editor, on the source at its rate: Fade in (linear over the whole sample); low-pass and
// high-pass filters (two RBJ biquads in a row, Q 0.707: 24 dB per octave) before the 4-bit conversion, the cutoff
// kept below half the rate; a light compression (3:1 above half the peak, fast attack, 50 ms release, the peak given
// back after); a TPDF dither of one 4-bit step, from `seed` (the same each time: one undo step gives the same result).
void digiFadeIn(std::vector<int8_t>& s) noexcept;
// cutHz: cutoff in Hz; rateHz: the source's sample rate.
void digiLowPass(std::vector<int8_t>& s, double rateHz, double cutHz);
void digiHighPass(std::vector<int8_t>& s, double rateHz, double cutHz);
void digiCompress(std::vector<int8_t>& s, double rateHz);
void digiDither(std::vector<int8_t>& s, uint32_t seed = 0x2149u) noexcept;
// The values that sound: from the first to the last whose magnitude passes `threshold` (end excluded);
// {0, 0} when none does.
ymengine::SampleSpan digiSoundSpan(std::span<const int8_t> s, int threshold = 3) noexcept;
// The value nearest to `at`, within `radius`, where the source crosses zero (a sign change, or a 0); `at` if none.
uint32_t digiZeroCrossing(std::span<const int8_t> s, uint32_t at, uint32_t radius) noexcept;
// Advised rate: the lowest rate, in 100 Hz, at which the source loses no more of its sound to the band limit
// than the 4-bit conversion `mode` already does; never above `rateHz` nor below ymengine::kDigidrumRateMin.
double digiAdvisedRate(std::span<const int8_t> s, double rateHz, DigiConvert mode);
// An 8-bit WAV file (unsigned PCM) of the source at `rateHz`: mono, or with `channels` 2 the bytes of a
// stereo DMA sample, interleaved left then right.
std::string digiWav(std::span<const int8_t> s, double rateHz, int channels = 1);

// Slot name: printable characters, 16 at most, edge spaces removed.
std::string cleanDigidrumName(std::string_view name);

}  // namespace stym::plugin
