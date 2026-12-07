// STYM2149 — ymio: reading Quartet songs (.4V score and .SET samples), alone or inside an SNDH
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Quartet (Microdeal, 1989): four voices of samples mixed by the 68000. No public description of its files is known;
// what is read here was worked out from the replay routine that the SNDH conversions carry ("Grazey's Multi Quartet
// Player") and checked against it in the Atari machine of the SNDH import:
// - .4V, the score: 16 bytes of header (word: the mix rate, an index into the routine's table of timer A rates, about
//   one kHz each; word; word: ticks per line; bytes: the time signature, 4 4 for 4/4; then zeros), then for each of
//   the four voices, one after the other, records of 12 bytes (word command, word length in ticks, long x, long y):
//   'P' plays the sample of the voice at the rate step x (16.16, 1.0 = one byte of the sample per sample mixed);
//   'R' is a rest; 'S' slides from the rate step played to x by y each tick; 'V' takes the sample y / 4 of the set;
//   'l' opens a loop and 'L' closes it, played the high word of y more times (99: for ever); 'F' ends the voice,
//   which starts again. The voices tick once per call of the replay (the SNDH's TC200: 200 times a second).
// - .SET, the samples: 2 bytes, 20 names of 7 bytes (6 characters and a 0), 20 longs (offset of each sample from the
//   start of the set, 0: none), and at each offset a long loop start (16.16, -1: no loop), a long length (16.16) and
//   the bytes, unsigned 8-bit.
// The song comes out in the shape of an XM module (ymio/Xm.h), so that the XM import converts it to DMA tracks: one
// channel per voice, one instrument per sample of the set, the line of the score's ticks per line, the notes at the
// sample's rate (all of Quartet's rate steps are equal-tempered semitones from 1.0, its C-4), a slide as a 3xx to its
// note (SLD), the voices looped to the longest one (a loop played for ever ends a voice's length).
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "ymio/Xm.h"

namespace stym::ymio {

inline constexpr int kQuartetVoices = 4;
inline constexpr int kQuartetSamples = 20;
inline constexpr int kQuartetTickHz = 200;  // the voices' tick: the replay's calls

// A .4V score: a header of sound values and four voices of valid records, each ended by 'F'.
bool looksLikeQuartetScore(std::span<const uint8_t> file) noexcept;
// A .SET: its names and at least one sample whose header holds within the data.
bool looksLikeQuartetSet(std::span<const uint8_t> file) noexcept;
// The mix rate of the score's rate index (the routine's timer A at 2.4576 MHz / 4 / its table); 16 (16 168 Hz)
// beyond the table.
double quartetRateHz(int index) noexcept;

// Reads a score and its set into the XM shape (XmParseResult::error: "Not a Quartet score.", "Not a Quartet sample
// set."). Pure function, no shared state.
XmParseResult parseQuartet(std::span<const uint8_t> score, std::span<const uint8_t> set);

// The Quartet songs inside an SNDH's unpacked image: its scores in the order of the file (one per subsong) and its
// set, each span running to the end of the image. Nothing when the image holds no score or no set.
struct QuartetParts {
    std::vector<std::span<const uint8_t>> scores;
    std::span<const uint8_t> set;
};
std::optional<QuartetParts> quartetIn(std::span<const uint8_t> image);

}  // namespace stym::ymio
