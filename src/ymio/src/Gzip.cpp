// STYM2149 — ymio: gzip members (YM-Tracker songs)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/Gzip.h"

#include <algorithm>
#include <array>

#include "stymassets/Inflate.h"
#include "ymio/Zip.h"

namespace stym::ymio {

namespace {

GunzipResult refuse(std::string why) {
    GunzipResult r;
    r.error = std::move(why);
    return r;
}

}  // namespace

// The deflate decoder itself lives in the assets library, which the interface uses for its PNG pictures.
std::optional<std::vector<uint8_t>> inflate(std::span<const uint8_t> in, size_t maxBytes, size_t* used) {
    return assets::inflate(in, maxBytes, used);
}

GunzipResult gunzip(std::span<const uint8_t> file, size_t maxBytes) {
    // Header: 1F 8B, method 8 (deflate), flags, time (4), extra flags, operating system; then the optional fields
    // that the flags announce: extra field (2-byte length), name and comment (ending with a zero byte), header CRC.
    if (file.size() < 18 || file[0] != 0x1F || file[1] != 0x8B) return refuse("Not a gzip stream.");
    if (file[2] != 8) return refuse("Unknown gzip compression method.");
    const uint8_t flags = file[3];
    if (flags & 0xE0) return refuse("Unknown gzip header flags.");
    size_t at = 10;
    if (flags & 4) {  // FEXTRA
        if (at + 2 > file.size()) return refuse("The gzip header is cut.");
        at += 2 + size_t(file[at] | file[at + 1] << 8);
    }
    for (const uint8_t f : {uint8_t(8), uint8_t(16)}) {  // FNAME, FCOMMENT
        if (!(flags & f)) continue;
        while (at < file.size() && file[at]) ++at;
        ++at;
    }
    if (flags & 2) at += 2;  // FHCRC
    if (at >= file.size()) return refuse("The gzip header is cut.");
    size_t used = 0;
    std::optional<std::vector<uint8_t>> data = inflate(file.subspan(at), maxBytes, &used);
    if (!data) return refuse("The compressed data are damaged or too large.");
    at += used;
    if (at + 8 > file.size()) return refuse("The gzip stream is cut.");
    const auto u32 = [&](size_t p) {
        return uint32_t(file[p]) | uint32_t(file[p + 1]) << 8 | uint32_t(file[p + 2]) << 16 | uint32_t(file[p + 3]) << 24;
    };
    if (u32(at) != crc32(*data)) return refuse("The gzip checksum does not match.");
    if (u32(at + 4) != uint32_t(data->size())) return refuse("The gzip length does not match.");
    GunzipResult r;
    r.data = std::move(data);
    return r;
}

// 10-byte header (method 8, no flags, time 0, OS 255), stored blocks of at most 65535 bytes, then the CRC-32 and the
// size modulo 2^32, both little-endian. Empty data gives one empty final block.
std::vector<uint8_t> gzipStore(std::span<const uint8_t> data) {
    std::vector<uint8_t> out = {0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 255};
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(data.size() - at, 0xFFFF);
        const bool last = at + n == data.size();
        out.push_back(last ? 1 : 0);  // BFINAL, BTYPE 00 (stored)
        out.push_back(uint8_t(n));
        out.push_back(uint8_t(n >> 8));
        out.push_back(uint8_t(~n));
        out.push_back(uint8_t(~n >> 8));
        out.insert(out.end(), data.begin() + std::ptrdiff_t(at), data.begin() + std::ptrdiff_t(at + n));
        at += n;
    } while (at < data.size());
    const uint32_t crc = crc32(data), size = uint32_t(data.size());
    for (const uint32_t v : {crc, size})
        for (int k = 0; k < 4; ++k) out.push_back(uint8_t(v >> (8 * k)));
    return out;
}

}  // namespace stym::ymio
