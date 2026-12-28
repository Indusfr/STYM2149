// STYM2149 — ymio: MP3 files of the YM Player's export
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/Mp3.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>

#include <lame.h>

namespace stym::ymio {

namespace {

constexpr size_t kChunk = 4096;  // frames per call to the encoder

// Buffer size LAME asks for: 1.25 × samples + 7200 bytes.
size_t mp3Bytes(size_t frames) noexcept { return frames + frames / 4 + 7200; }

float clipped(float x) noexcept { return std::isnan(x) ? 0.0f : std::clamp(x, -1.0f, 1.0f); }

}  // namespace

struct Mp3Writer::Lame {
    lame_t gf = nullptr;
};

// MPEG-1 layer III knows only 32, 44.1 and 48 kHz: the nearest one.
uint32_t Mp3Writer::mp3Rate(uint32_t rate) noexcept {
    if (rate <= 38050) return 32000;  // midway between 32000 and 44100
    return rate <= 46050 ? 44100 : 48000;
}

Mp3Writer::Mp3Writer(ByteSink& sink, uint32_t rate, int kbps, const AudioTags& tags)
    : sink_(sink), rate_(mp3Rate(rate)) {
    // LAME fills a table of its own on its first lame_init, without a lock: one encoder made at a time (the Player's
    // Record all writes several files at once).
    static std::mutex made;
    const std::lock_guard<std::mutex> lock(made);
    lame_t gf = lame_init();
    if (!gf) return;
    lame_set_in_samplerate(gf, int(rate_));
    lame_set_out_samplerate(gf, int(rate_));
    lame_set_num_channels(gf, 2);
    lame_set_mode(gf, JOINT_STEREO);
    lame_set_VBR(gf, vbr_off);
    lame_set_brate(gf, std::find(kBitrates.begin(), kBitrates.end(), kbps) != kBitrates.end() ? kbps : 320);
    lame_set_quality(gf, 2);
    lame_set_bWriteVbrTag(gf, 1);  // Info tag: encoder delay and padding
    // The ID3v2 tag is written here, before the first frame, so that the Info tag's place is known.
    lame_set_write_id3tag_automatic(gf, 0);
    const std::string title = tagText(tags.title), artist = tagText(tags.artist), genre = tagText(tags.genre);
    const auto gains = replayGainFields(tags);  // TXXX frames, Latin-1
    const bool id3 = !title.empty() || !artist.empty() || !genre.empty() || !gains.empty();
    if (id3) {
        id3tag_init(gf);
        id3tag_add_v2(gf);
        id3tag_v2_only(gf);
        if (!title.empty()) id3tag_set_title(gf, title.c_str());
        if (!artist.empty()) id3tag_set_artist(gf, artist.c_str());
        // TCON: the text as typed; one of ID3v1's genres by its name or number is written as LAME names it.
        if (!genre.empty()) id3tag_set_genre(gf, genre.c_str());
        for (const auto& [key, value] : gains) id3tag_set_fieldvalue(gf, ("TXXX=" + key + "=" + value).c_str());
    }
    if (lame_init_params(gf) < 0) {
        lame_close(gf);
        return;
    }
    lame_ = new Lame{gf};
    if (id3) {
        const size_t need = lame_get_id3v2_tag(gf, nullptr, 0);
        std::vector<uint8_t> tag(need);
        if (need > 0 && lame_get_id3v2_tag(gf, tag.data(), tag.size()) == need) {
            // The track's values, after "KEY\0" in their TXXX frames.
            const uint64_t base = sink_.position();
            auto find = [&](std::string_view key) -> uint64_t {
                const auto it = std::search(tag.begin(), tag.end(), key.begin(), key.end());
                const size_t at = size_t(it - tag.begin()) + key.size();
                return it == tag.end() || at >= tag.size() || tag[at] != 0 ? 0 : base + at + 1;
            };
            if (tags.trackGain) slots_ = {find(kTrackGainKey), find(kTrackPeakKey)};
            sink_.write(tag);
        }
    }
    audioStart_ = sink_.position();
    l_.resize(kChunk);
    r_.resize(kChunk);
    buf_.resize(mp3Bytes(kChunk));
}

Mp3Writer::~Mp3Writer() {
    if (lame_) lame_close(lame_->gf);
    delete lame_;
}

// The samples clipped (NaN as 0) and given to LAME; whatever MP3 frames it returns go straight to the sink.
bool Mp3Writer::write(std::span<const float> left, std::span<const float> right) {
    if (!lame_ || finished_) return false;
    const size_t n = std::min(left.size(), right.size());
    for (size_t at = 0; at < n; at += kChunk) {
        const size_t m = std::min(kChunk, n - at);
        for (size_t i = 0; i < m; ++i) {
            l_[i] = clipped(left[at + i]);
            r_[i] = clipped(right[at + i]);
        }
        const int got = lame_encode_buffer_ieee_float(lame_->gf, l_.data(), r_.data(), int(m), buf_.data(),
                                                      int(buf_.size()));
        if (got < 0) return false;
        if (got > 0 && !sink_.write(std::span<const uint8_t>(buf_).first(size_t(got)))) return false;
        frames_ += m;
    }
    return sink_.ok();
}

// lame_encode_flush gives the last frames; then the Info tag (lame_get_lametag_frame) replaces the placeholder frame
// written at audioStart_.
bool Mp3Writer::finish() {
    if (!lame_) return false;
    if (finished_) return sink_.ok();
    finished_ = true;
    const int got = lame_encode_flush(lame_->gf, buf_.data(), int(buf_.size()));
    if (got < 0) return false;
    if (got > 0 && !sink_.write(std::span<const uint8_t>(buf_).first(size_t(got)))) return false;
    // The Info tag replaces the empty frame that LAME put first.
    const size_t need = lame_get_lametag_frame(lame_->gf, nullptr, 0);
    if (need == 0) return sink_.ok();
    std::vector<uint8_t> tag(need);
    if (lame_get_lametag_frame(lame_->gf, tag.data(), tag.size()) != need) return false;
    const uint64_t end = sink_.position();
    return sink_.seek(audioStart_) && sink_.write(tag) && sink_.seek(end);
}

}  // namespace stym::ymio
