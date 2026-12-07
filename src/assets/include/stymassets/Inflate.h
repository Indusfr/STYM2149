// STYM2149 — assets: raw deflate streams (RFC 1951)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace stym::assets {

// Unpacks a raw deflate stream; nullopt when it is damaged or would exceed maxBytes. `used`, when given, receives the
// number of input bytes the stream took (the data after it: a gzip trailer, the next member of an archive).
std::optional<std::vector<uint8_t>> inflate(std::span<const uint8_t> in, size_t maxBytes, size_t* used = nullptr);

}  // namespace stym::assets
