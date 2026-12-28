// STYM2149 — assets: raw deflate streams written (RFC 1951)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace stym::assets {

// Packs `in` into a raw deflate stream (no zlib or gzip wrapper) that inflate() reads back: LZ77 matches found along
// hash chains with one step of lazy matching, then blocks of dynamic Huffman codes (Indus, 14/12/2026 22:15:
// the .stym files small enough for a ST's floppy disks). Any standard inflater, a 68000's too, reads it.
std::vector<uint8_t> deflate(std::span<const uint8_t> in);

}  // namespace stym::assets
