// STYM2149 — ymcore: a Digidrum seen in the levels of the chip's channels (Indus, 12/11/2026 03:05)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A routine plays a sample on a YM channel by writing its volume register thousands of times a second. Its levels then
// go through many values within a few milliseconds, where a tone, a SID or a software volume envelope (once a frame)
// plays two or three: a window of kDigiWindow samples (about 5 ms at 48 kHz) in which a channel takes kDigiLevels
// distinct 5-bit levels or more marks it. The hardware envelope also goes through its levels: the caller leaves out a
// channel in envelope mode (bit 4 of its volume register). A note's fade steps its volume down as fast: the caller
// spares the channels that faded in the levels fed, in the windows closed by them and in the one left open.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>

namespace stym::ymcore {

inline constexpr uint32_t kDigiWindow = 256;
inline constexpr int kDigiLevels = 5;

// Levels of the 3 channels per sample (5 bits each, channel c at bit 5c), fed in order; the channels seen playing a
// sample since the last take().
class DigiDetect {
public:
    void feed(const uint16_t* levels, size_t n, uint8_t spare = 0) noexcept {
        spare_ = spare;
        for (size_t i = 0; i < n; ++i) {
            for (unsigned c = 0; c < 3; ++c) masks_[c] |= 1u << (levels[i] >> (5 * c) & 31u);
            if (++count_ == kDigiWindow) close();
        }
        carry_ |= spare;
        spare_ = 0;
    }
    void feed(uint16_t level) noexcept { feed(&level, 1); }
    // Bit c: channel c played a sample; then reset.
    uint8_t take() noexcept {
        const uint8_t d = seen_;
        seen_ = 0;
        return d;
    }

private:
    void close() noexcept {
        for (unsigned c = 0; c < 3; ++c) {
            if (std::popcount(masks_[c]) >= kDigiLevels && !((spare_ | carry_) >> c & 1u)) seen_ |= uint8_t(1u << c);
            masks_[c] = 0;
        }
        count_ = 0;
        carry_ = 0;
    }
    uint32_t masks_[3] = {0, 0, 0};
    uint32_t count_ = 0;
    uint8_t seen_ = 0;
    uint8_t spare_ = 0, carry_ = 0;  // channels spared: in the levels being fed; in the window left open by a feed
};

}  // namespace stym::ymcore
