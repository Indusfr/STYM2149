// STYM2149 — plugincore: the editing of a sample by the SAMPLE EDITOR
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The SAMPLE EDITOR (Indus, 22/11/2026 19:45, the 14 proposals; 20:25, mock-up B) edits a DMA sample (signed bytes,
// left and right interleaved in stereo) or the 8-bit source of a Digidrum the same way: on frames, a frame holding one
// byte per channel. Every function works on the frames [a, b) of a selection (clamped to the sample, a > b swapped),
// both channels of a stereo sample together. Message thread only: they allocate.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace stym::plugin {

// A sample being edited: its bytes and its channels (1 or 2).
struct SampleBuf {
    std::vector<int8_t> bytes;
    int channels = 1;
    uint32_t frames() const noexcept { return uint32_t(bytes.size() / size_t(channels < 2 ? 1 : 2)); }
    bool operator==(const SampleBuf&) const = default;
};

// Frames [a, b) brought inside the sample, a <= b.
struct FrameRange {
    uint32_t a = 0, b = 0;
    uint32_t size() const noexcept { return b - a; }
    bool operator==(const FrameRange&) const = default;
};
FrameRange clampRange(const SampleBuf& s, uint32_t a, uint32_t b) noexcept;

// The frames of a range copied out (the clipboard), removed (Cut, Delete), kept alone (Trim), replaced by silence
// (Silence) or with `frames` frames of silence inserted at `at` (Insert silence). Paste inserts `clip` at `at`, or
// in place of the range when it is not empty; a mono clip pasted into stereo goes to both sides, a stereo one into mono
// is mixed.
SampleBuf copyFrames(const SampleBuf& s, FrameRange r);
void deleteFrames(SampleBuf& s, FrameRange r);
void trimFrames(SampleBuf& s, FrameRange r);
void silenceFrames(SampleBuf& s, FrameRange r) noexcept;
void insertSilence(SampleBuf& s, uint32_t at, uint32_t frames);
void pasteFrames(SampleBuf& s, FrameRange r, const SampleBuf& clip);

// The tools of PROCESS on a range: Normalize (its peak at ±127), Gain (dB, clipped), Fade in and Fade out
// (linear, or a curve: an equal-power quarter of a sine), Reverse, DC offset (the mean taken out), low-pass and
// high-pass (cutoff in Hz at the sample's rate, as the Digidrums' filters).
enum class FadeShape : uint8_t { Linear, Curve };
void normalizeFrames(SampleBuf& s, FrameRange r) noexcept;
void gainFrames(SampleBuf& s, FrameRange r, double db) noexcept;
void fadeFrames(SampleBuf& s, FrameRange r, bool in, FadeShape shape) noexcept;
void reverseFrames(SampleBuf& s, FrameRange r) noexcept;
void removeDc(SampleBuf& s, FrameRange r) noexcept;
void filterFrames(SampleBuf& s, FrameRange r, double rateHz, double cutHz, bool highPass);
// The whole sample taken from `fromHz` to `toHz` (linear interpolation): its length in time and its pitch kept.
void resampleBuf(SampleBuf& s, double fromHz, double toHz);

// The pencil: frame `f` of channel `ch` (-1: every channel) set to `v`, and the frames between two points of
// a drag drawn as a line.
void drawFrame(SampleBuf& s, uint32_t f, int ch, int v) noexcept;
void drawLine(SampleBuf& s, uint32_t f0, int v0, uint32_t f1, int v1, int ch) noexcept;

// The peak of a range in dB of full scale (a byte at ±128: 0 dB; -inf when silent), over every channel.
double peakDb(const SampleBuf& s, FrameRange r) noexcept;

// The frame nearest to `at` within `radius` where the channels' mean crosses zero; `at` if none (Zero).
uint32_t zeroCrossing(const SampleBuf& s, uint32_t at, uint32_t radius) noexcept;

// The frames as a file (Export): WAV (8 bits, the sample's rate), FLAC (16 bits, the sample's rate) or MP3
// (192 kbit/s at 44.1 kHz, LAME's MPEG-1 rates leaving out the Atari's); empty if the encoder failed.
enum class SampleFileFormat : uint8_t { Wav, Flac, Mp3 };
std::string encodeSample(const SampleBuf& s, double rateHz, SampleFileFormat f, std::string_view title = {});

}  // namespace stym::plugin
