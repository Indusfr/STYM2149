// STYM2149 — ymio: VGM files (.vgm, .vgz) of an AY-3-8910 or a YM2149 read as register frames
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/Vgm.h"

#include <algorithm>
#include <array>
#include <vector>
#include <cstring>

namespace stym::ymio {

namespace {

constexpr uint32_t kSampleRate = 44100;

uint32_t le32(std::span<const uint8_t> d, size_t at) noexcept {
    if (at + 4 > d.size()) return 0;
    return uint32_t(d[at]) | uint32_t(d[at + 1]) << 8 | uint32_t(d[at + 2]) << 16 | uint32_t(d[at + 3]) << 24;
}

// Bytes after the command byte, for the commands that are neither AY writes nor waits (0: unknown, the end).
int operands(uint8_t c) noexcept {
    if (c >= 0x30 && c <= 0x3F) return 1;
    if (c == 0x4F || c == 0x50) return 1;
    if (c >= 0x40 && c <= 0x5F) return 2;
    if (c >= 0xA1 && c <= 0xBF) return 2;
    if (c >= 0xC0 && c <= 0xDF) return 3;
    if (c >= 0xE0) return 4;
    switch (c) {
    case 0x68: return 11;
    case 0x90: case 0x91: case 0x95: return 4;
    case 0x92: return 5;
    case 0x93: return 10;
    case 0x94: return 1;
    default: return -1;
    }
}

// The GD3 tag's strings (UTF-16 little-endian, each ended by 0): track name, its Japanese, game, its Japanese,
// system, its Japanese, author, ... Kept in ASCII ('?' for the other characters).
std::vector<std::string> gd3(std::span<const uint8_t> d, size_t at) {
    std::vector<std::string> out;
    if (at + 12 > d.size() || std::memcmp(&d[at], "Gd3 ", 4) != 0) return out;
    const size_t end = std::min(d.size(), at + 12 + size_t(le32(d, at + 8)));
    std::string s;
    for (size_t i = at + 12; i + 1 < end; i += 2) {
        const unsigned ch = d[i] | d[i + 1] << 8;
        if (ch == 0) {
            out.push_back(s);
            s.clear();
        } else
            s += ch >= 32 && ch < 127 ? char(ch) : '?';
    }
    return out;
}

}  // namespace

bool looksLikeVgm(std::span<const uint8_t> d) noexcept { return d.size() >= 4 && !std::memcmp(d.data(), "Vgm ", 4); }

VgmParseResult parseVgm(std::span<const uint8_t> d, uint32_t maxFrames) {
    VgmParseResult r;
    if (!looksLikeVgm(d) || d.size() < 0x40) {
        r.error = "The VGM file is damaged.";
        return r;
    }
    const uint32_t version = le32(d, 0x08);
    // The data start first: a header field at or beyond it is data, read as 0 (the VGM specification).
    size_t pos = version >= 0x150 && le32(d, 0x34) ? 0x34 + size_t(le32(d, 0x34)) : 0x40;
    uint32_t clock = version >= 0x151 && d.size() >= 0x78 && pos >= 0x78 ? le32(d, 0x74) : 0;
    r.secondChip = (clock & 0x40000000u) != 0;
    clock &= 0x3FFFFFFFu;
    if (clock == 0) {
        r.error = "This VGM file plays no AY-3-8910 or YM2149.";
        return r;
    }
    if (d.size() > 0x79 && pos > 0x79 && (d[0x79] & 0x10)) clock /= 2;  // YM2149 pin 26 low: the clock halved
    const uint32_t rate = le32(d, 0x24) == 60 ? 60 : 50;
    const size_t loopAt = le32(d, 0x1C) ? 0x1C + size_t(le32(d, 0x1C)) : 0;
    YmFile y;
    y.format = YmFormat::YM3;
    y.source = "VGM";
    y.clock = ymcore::MasterClock{clock, 1};
    y.playerRate = uint16_t(rate);
    if (const uint32_t g = le32(d, 0x14)) {
        const std::vector<std::string> tags = gd3(d, 0x14 + size_t(g));
        if (tags.size() > 0) y.title = tags[0].empty() && tags.size() > 2 ? tags[2] : tags[0];
        if (tags.size() > 6) y.author = tags[6];
        if (tags.size() > 4) y.comment = tags[4];
    }
    std::array<uint8_t, 14> reg{};
    reg[7] = 0x3F;
    bool shape = false;
    uint64_t samples = 0;
    uint32_t frames = 0;
    int64_t loopSample = -1;
    // Frames whose end the samples reached: each the registers as they are then.
    auto flush = [&]() {
        while (frames < maxFrames && uint64_t(frames + 1) * kSampleRate <= samples * rate) {
            y.frames.resize(size_t(frames + 1) * YmFile::kStride, 0);
            uint8_t* f = &y.frames[size_t(frames) * YmFile::kStride];
            for (unsigned k = 0; k < 13; ++k) f[k] = reg[k];
            f[13] = shape ? reg[13] : 0xFF;
            shape = false;
            ++frames;
        }
    };
    while (pos < d.size() && frames < maxFrames) {
        if (pos == loopAt) loopSample = int64_t(samples);
        const uint8_t c = d[pos++];
        if (c == 0x66) break;
        if (c == 0xA0) {
            if (pos + 2 > d.size()) break;
            const uint8_t a = d[pos], v = d[pos + 1];
            pos += 2;
            if (a & 0x80) continue;  // the second chip
            const unsigned k = a & 15;
            if (k < 14) {
                // R13 kept to its 4 bits (as Pt3.cpp): a write of $FF was the dump's "no write" mark.
                reg[k] = k == 13 ? uint8_t(v & 15) : v;
                if (k == 13) shape = true;
            }
            continue;
        }
        uint32_t wait = 0;
        if (c == 0x61) {
            if (pos + 2 > d.size()) break;
            wait = d[pos] | d[pos + 1] << 8;
            pos += 2;
        } else if (c == 0x62) wait = 735;
        else if (c == 0x63) wait = 882;
        else if (c >= 0x70 && c <= 0x7F) wait = (c & 15) + 1u;
        else if (c >= 0x80 && c <= 0x8F) {
            wait = c & 15;
            ++r.otherChips;
        } else if (c == 0x67) {  // data block: $66, type, size
            if (pos + 6 > d.size()) break;
            pos += 6 + size_t(le32(d, pos + 2) & 0x7FFFFFFF);
            continue;
        } else {
            const int n = operands(c);
            if (n < 0) break;
            pos += size_t(n);
            ++r.otherChips;
            continue;
        }
        if (wait) {
            samples += wait;
            flush();
        }
    }
    // What the last frame started.
    if (frames < maxFrames && uint64_t(frames) * kSampleRate < samples * rate) {
        samples = ((uint64_t(frames) + 1) * kSampleRate + rate - 1) / rate;
        flush();
    }
    if (frames == 0) {
        r.error = "This VGM file plays no AY-3-8910 or YM2149.";
        return r;
    }
    y.frameCount = frames;
    const uint64_t loopFrame = loopSample >= 0 ? uint64_t(loopSample) * rate / kSampleRate : 0;
    y.loopFrame = loopFrame < frames ? uint32_t(loopFrame) : 0;
    r.file = std::move(y);
    return r;
}

}  // namespace stym::ymio
