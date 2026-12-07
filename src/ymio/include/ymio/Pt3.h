// STYM2149 — ymio: Pro Tracker 3 / Vortex Tracker II modules (.pt3) played frame by frame
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A PT3 module is the ZX Spectrum's most common AY tracker format (Pro Tracker 3.x, then Vortex Tracker II). Its layout
// (offsets from the start of the file, words little-endian):
// - $00: "ProTracker 3.x" (the digit at $0D is the version, 3.x; any other text, such as "Vortex Tracker II", is
//   taken as 3.6); $1E: title (32 characters); $42: author (32);
// - $63: note table (0 Pro Tracker, 1 Sound Tracker, 2 ASM or PSC, 3 "real"); $64: speed (frames per row);
//   $65: number of positions; $66: loop position; $67: the pattern table; $69: 32 sample offsets; $A9: 16 ornament
//   offsets; $C9: the positions, each a pattern × 3, ended by $FF;
// - a pattern: three offsets (channels A, B, C) of byte streams; a sample: loop, length, then 4 bytes a line (amplitude
//   slide, envelope or noise offset and envelope mask; noise mask, tone, envelope or noise accumulation, tone mask,
//   volume; a tone offset); an ornament: loop, length, then signed semitone offsets.
//
// Pt3Player does at each frame what the tracker's replay routine does (written from the format's description and the
// behaviour of the trackers, for interoperability; none of their code is reused): the rows are read every `speed`
// frames (notes, samples, ornaments, volume, envelope and noise base, and the commands glissando, portamento, sample
// and ornament offset, on-off, envelope slide, speed); then each channel's sample and ornament line gives its tone,
// volume (the version's volume table), mixer bits, noise and envelope offsets. The note tables are equal-tempered,
// each from its first period, the volume tables computed as the routine builds them.
// A Turbo Sound file (two modules for two chips) plays its first module.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "ymio/YmFile.h"

namespace stym::ymio {

inline constexpr uint32_t kPt3Clock = 1'773'400;  // the ZX Spectrum's AY
inline constexpr int kPt3Notes = 96;              // C-1 to B-8

struct Pt3Module {
    std::vector<uint8_t> data;  // the whole module (offsets are from its start)
    int version = 6;            // 3.x
    int table = 0;              // note table 0-3
    int speed = 3;              // frames per row at the start
    int length = 1;             // positions
    int loop = 0;               // loop position
    std::string title, author;
};

struct Pt3ParseResult {
    std::optional<Pt3Module> module;
    std::string error;  // empty if module is present
};

// The file starts like a PT3 module ("ProTracker 3." or "Vortex Tracker II").
bool looksLikePt3(std::span<const uint8_t> data) noexcept;
Pt3ParseResult parsePt3(std::span<const uint8_t> data);

// Period of note n (0-95) in table t (0-3) for version v.
uint16_t pt3NotePeriod(int table, int version, int note) noexcept;
// Volume of amplitude a (0-15) at channel volume v (0-15) for version `version` (3.5 and later louder).
uint8_t pt3Volume(int version, int v, int a) noexcept;

// What one frame of the routine wrote.
struct Pt3Frame {
    std::array<uint8_t, 14> reg{};
    bool shapeWritten = false;  // R13 written (the envelope restarts)
    int position = 0, row = 0;
    bool rowStart = false;
};

class Pt3Player {
public:
    explicit Pt3Player(const Pt3Module& m);
    Pt3Frame tick();
    int position() const noexcept { return pos_; }
    int loops() const noexcept { return loops_; }  // times the song went back to its loop position

private:
    struct Channel {
        size_t addr = 0;  // in the pattern stream
        size_t sample = 0, ornament = 0;  // offsets of the sample's and ornament's headers
        int samplePos = 0, ornamentPos = 0;
        int note = 0, slideToNote = 0, volume = 15;
        bool enabled = false, envelope = false, simpleGliss = true;
        int skip = 1, skipCounter = 1;
        int tone = 0, toneAcc = 0, toneSliding = 0, slideStep = 0, slideDelay = 0, slideCount = 0, toneDelta = 0;
        int ampSliding = 0, noiseSliding = 0, envSliding = 0;
        int onOff = 0, onOffDelay = 0, offOnDelay = 0;
        uint8_t amplitude = 0;
    };
    uint8_t at(size_t i) const noexcept { return i < m_.data.size() ? m_.data[i] : 0; }
    uint16_t word(size_t i) const noexcept { return uint16_t(at(i) | at(i + 1) << 8); }
    size_t sampleAt(int k) const noexcept { return word(0x69 + 2 * size_t(k & 31)); }
    size_t ornamentAt(int k) const noexcept { return word(0xA9 + 2 * size_t(k & 15)); }
    void startPosition();
    void readRow(Channel& c);
    void channelFrame(Channel& c, int& mixer);
    int freq(int note) const noexcept;

    Pt3Module m_;
    std::array<Channel, 3> ch_{};
    int pos_ = 0, row_ = 0, loops_ = 0, delay_ = 3, delayCounter_ = 1;
    int noiseBase_ = 0, addToNoise_ = 0, envBase_ = 0, addToEnv_ = 0;
    int envSlide_ = 0, envSlideAdd_ = 0, envDelay_ = 0, envDelayCounter_ = 0;
    int shape_ = -1;  // R13 written at this frame, -1: none
    bool ended_ = false;
};

// The module played once through (10 minutes at most), 50 frames a second, as a YM register dump (format YM3, R13
// $FF where it is not written) at the ZX Spectrum's clock; its loop frame where the loop position starts.
YmFile pt3ToYm(const Pt3Module& m, uint32_t maxFrames = 50 * 600);

}  // namespace stym::ymio
