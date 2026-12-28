// STYM2149 — ymio: MP3 files of the YM Player's export
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// MP3 encoded by LAME 3.100 (third_party/lame, Indus's choice of WAV, FLAC and MP3 on 04/11/2026 07:42): MPEG-1
// layer III, joint stereo, constant bitrate, LAME's quality 2 (its "high quality" setting), written as the render
// goes like the WAV exports. The first frame is LAME's Info tag (encoder delay and padding, so that players that read
// it play the file without the silence MP3 adds at both ends), rewritten at finish() (seek back); an ID3v2 tag before
// it carries the title, artist and genre when given. The samples are clipped at ±1 (NaN as 0) like the WAV conversion.
#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "ymio/ByteSink.h"
#include "ymio/Flac.h"

namespace stym::ymio {

// Streaming MP3 encoder over a ByteSink: construct, write() the render in pieces, then finish(). Used from one
// thread at a time (the export worker); the sink must outlive the writer and is committed by the caller.
class Mp3Writer {
public:
    // Constant bitrates offered by the export (kbit/s).
    static constexpr std::array<int, 4> kBitrates = {128, 192, 256, 320};
    // MPEG-1 rates: another rate is taken as the nearest of 32000, 44100 and 48000 Hz (mp3Rate).
    static uint32_t mp3Rate(uint32_t rate) noexcept;

    // Writes the ID3v2 tag (when there are tags) at the sink's current position. ok() is false if LAME refused
    // the settings; the writer then writes nothing.
    Mp3Writer(ByteSink& sink, uint32_t rate, int kbps, const AudioTags& tags = {});
    ~Mp3Writer();
    Mp3Writer(const Mp3Writer&) = delete;
    Mp3Writer& operator=(const Mp3Writer&) = delete;

    bool ok() const noexcept { return lame_ != nullptr; }
    // False if the sink or the encoder failed.
    bool write(std::span<const float> left, std::span<const float> right);
    // Flushes the encoder, then writes the final Info tag over the first frame and goes back to the end of the file.
    bool finish();
    uint64_t frames() const noexcept { return frames_; }  // stereo frames given to write()
    // After finish(): the track's ReplayGain over its values in the ID3v2 tag, when the tags asked for them.
    bool setReplayGain(double db, double peak) { return slots_.write(sink_, db, peak); }
    uint32_t rate() const noexcept { return rate_; }  // the MPEG-1 rate actually encoded (mp3Rate)

private:
    struct Lame;  // lame_global_flags, kept out of the header
    Lame* lame_ = nullptr;
    ByteSink& sink_;
    uint32_t rate_;
    uint64_t audioStart_ = 0;  // position of the first MP3 frame (the Info tag's place)
    ReplayGainSlots slots_;    // the track's ReplayGain values in the ID3v2 tag
    uint64_t frames_ = 0;
    bool finished_ = false;
    std::vector<float> l_, r_;  // input converted for LAME (clipped, NaN as 0)
    std::vector<uint8_t> buf_;  // LAME's output buffer
};

}  // namespace stym::ymio
