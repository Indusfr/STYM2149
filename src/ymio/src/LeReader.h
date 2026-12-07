// STYM2149 — ymio: little-endian reads of the XM and S3M parsers (internal header)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Bounded little-endian reader shared by the XM and S3M parsers (Xm.cpp, S3m.cpp), whose formats are little-endian
// (PC trackers).
//
// Both parsers had their own copy; one here since the optimisation review (Indus, 17/11/2026).
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace stym::ymio::detail {

// Little-endian reads that return 0 beyond the end of the file; the parser checks each block with has() first.
class LeReader {
public:
    explicit LeReader(std::span<const uint8_t> b) : b_(b) {}
    size_t size() const noexcept { return b_.size(); }
    // N bytes at `at` are in the data (no overflow).
    bool has(size_t at, size_t n) const noexcept { return at <= b_.size() && n <= b_.size() - at; }
    uint8_t u8(size_t at) const noexcept { return has(at, 1) ? b_[at] : 0; }
    uint16_t u16(size_t at) const noexcept { return uint16_t(u8(at) | u8(at + 1) << 8); }
    uint32_t u32(size_t at) const noexcept { return uint32_t(u16(at)) | uint32_t(u16(at + 2)) << 16; }
    // Fixed-length text, cut at the first zero, trailing spaces removed.
    std::string text(size_t at, size_t n) const {
        std::string s;
        for (size_t i = 0; i < n && has(at + i, 1) && b_[at + i]; ++i) s += char(b_[at + i]);
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    }

private:
    std::span<const uint8_t> b_;
};

}  // namespace stym::ymio::detail
