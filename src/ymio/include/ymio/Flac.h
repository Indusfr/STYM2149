// STYM2149 — ymio: FLAC files of the YM Player's export
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A small FLAC encoder written from the format's specification (RFC 9639), for the export of the YM PLAYER window
// (Indus, 04/11/2026 07:40-07:49): stereo, 16 or 24 bits, any rate up to 655 kHz, written as the render goes like the
// WAV exports (WavWriter). Each block of 4096 frames takes the cheapest of the four stereo decorrelations
// (independent, left/side, side/right, mid/side) and, for each channel, the cheapest of the constant, verbatim and
// fixed-predictor (orders 0 to 4) subframes, its residual Rice-coded in 2^0 to 2^8 partitions. No LPC: a chip's
// square waves predict well enough with the fixed predictors. The PCM conversion is the WAV exports' (clipping at
// ±1, × (2^(n−1) − 1), truncation towards zero), so a FLAC decodes to the samples of the WAV of the same render.
// STREAMINFO is completed at finish() (seek back): frame sizes and sample count; the MD5 signature stays 0, which
// the format reads as "unknown". A VORBIS_COMMENT block carries the title, artist and genre when given.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "ymio/ByteSink.h"
#include "ymio/Wav.h"

namespace stym::ymio {

// Title, artist and genre written in the tags of a FLAC or an MP3 (empty: none; the genre: Indus, 05/11/2026 15:51).
// Printable ASCII is kept, anything else becomes '?' (the tunes' tags are bytes of the Atari ST's character
// set).
struct AudioTags {
    std::string title, artist, genre;
    // ReplayGain (Indus, 18/12/2026 16:28): REPLAYGAIN_TRACK_GAIN and _PEAK (`trackGain`), REPLAYGAIN_ALBUM_GAIN
    // and _PEAK (`albumGain`) written with values of a fixed width (replayGainText, replayPeakText), 0 dB and a peak of
    // 1, filled in once known: the track's by the writer after the render (setReplayGain), the album's in the files
    // written (patchReplayGain).
    bool trackGain = false, albumGain = false;
};

// The tag text as written: printable ASCII, '?' for the other bytes (a UTF-8 character counts once).
std::string tagText(const std::string& s);

// ReplayGain's values as written, always as wide: a gain "-05.20 dB" (−99.99 to +99.99 dB), a peak "0.987654" (0 to
// 9.999999, linear, 1 = full scale).
inline constexpr const char* kTrackGainKey = "REPLAYGAIN_TRACK_GAIN";
inline constexpr const char* kTrackPeakKey = "REPLAYGAIN_TRACK_PEAK";
inline constexpr const char* kAlbumGainKey = "REPLAYGAIN_ALBUM_GAIN";
inline constexpr const char* kAlbumPeakKey = "REPLAYGAIN_ALBUM_PEAK";
std::string replayGainText(double db);
std::string replayPeakText(double peak);
// The key/value pairs of `tags`' ReplayGain, in the order written, with their values of 0 dB and 1.
std::vector<std::pair<std::string, std::string>> replayGainFields(const AudioTags& tags);
// Writes the album's (`album`) or the track's gain and peak over the values that follow their keys in the bytes of a
// FLAC or MP3 file (the key, then '=' in a Vorbis comment or '\0' in an ID3v2 TXXX frame): false if a key is not found
// in its first 64 KiB.
bool patchReplayGain(std::span<uint8_t> bytes, bool album, double db, double peak);
// The same as places and texts (an offset in the file, the text written there), for a file patched in place from its
// head (review, O1); empty if a key is not found.
std::vector<std::pair<size_t, std::string>> replayGainPatches(std::span<const uint8_t> head, bool album, double db,
                                                              double peak);
// Where a writer put the track's values (sink positions; 0: none written).
struct ReplayGainSlots {
    uint64_t gain = 0, peak = 0;
    bool write(ByteSink& sink, double db, double top) const;  // over them (the peak `top`), the position kept
};

// Streaming FLAC encoder over a ByteSink: construct, write() the render in pieces, then finish(). Used from one
// thread at a time (the export worker); the sink must outlive the writer and is committed by the caller.
class FlacWriter {
public:
    static constexpr uint32_t kBlock = 4096;  // frames per FLAC frame (the last one may be shorter)

    // Writes "fLaC", STREAMINFO (provisional) and the tags at the sink's current position. `bits`: 16 or 24 (another
    // value is taken as 16); `rate`: 1 to 655350 Hz.
    FlacWriter(ByteSink& sink, int bits, uint32_t rate, const AudioTags& tags = {});
    // Frames are buffered and encoded by blocks of kBlock. False if the sink failed.
    bool write(std::span<const float> left, std::span<const float> right);
    // Encodes the last block, then completes STREAMINFO and goes back to the end of the file.
    bool finish();
    uint64_t frames() const noexcept { return frames_; }  // stereo frames given to write() so far
    int bits() const noexcept { return bits_; }
    // TPDF dither of a 16-bit file, as a 16-bit WAV's (B-6 of the review of 25/11/2026); nothing in 24 bits.
    void setDither(bool on) noexcept { dither_.on = on; }
    // After finish(): the track's ReplayGain over its values, when the tags asked for them. False if the sink
    // failed.
    bool setReplayGain(double db, double peak) { return slots_.write(sink_, db, peak); }

private:
    bool encodeBlock();  // encodes left_/right_ as one FLAC frame and writes it

    ByteSink& sink_;
    int bits_;
    uint32_t rate_;
    uint64_t streamInfo_ = 0;  // position of STREAMINFO's 34 bytes
    ReplayGainSlots slots_;    // the track's ReplayGain values
    uint64_t frames_ = 0;      // frames given to write()
    uint32_t frameNumber_ = 0;  // FLAC frame counter, written in each frame header (UTF-8 coded)
    uint32_t minFrame_ = 0, maxFrame_ = 0;  // bytes of the smallest and largest FLAC frames
    bool finished_ = false;
    WavDither dither_;  // its noise generator, as a WAV's (ditherPcm16)
    std::vector<int32_t> left_, right_;  // block being filled, as integers
    std::vector<uint8_t> out_;           // FLAC frame being encoded
};

}  // namespace stym::ymio
