// STYM2149 — ymio: writing SC68 files
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// See Sc68.h: the chunks that parseSc68 (and sc68's file68.c) read, in the order sc68's file68_save writes them.
#include <algorithm>
#include <cstring>

#include "ymio/Sc68.h"

namespace stym::ymio {

namespace {

// Builds the chunk list: "SC" + two-letter id + 32-bit little-endian size + data.
class Chunks {
public:
    void raw(const char* id, std::span<const uint8_t> data) {
        out_.insert(out_.end(), {'S', 'C', uint8_t(id[0]), uint8_t(id[1])});
        put32(uint32_t(data.size()));
        out_.insert(out_.end(), data.begin(), data.end());
    }
    void text(const char* id, const std::string& s) {
        std::vector<uint8_t> d(s.begin(), s.end());
        d.push_back(0);
        raw(id, d);
    }
    void number(const char* id, uint32_t v) {
        const uint8_t d[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
        raw(id, d);
    }
    std::vector<uint8_t>& bytes() { return out_; }

private:
    void put32(uint32_t v) { out_.insert(out_.end(), {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}); }
    std::vector<uint8_t> out_;
};

}  // namespace

// Layout written, the chunks of the format's specification (sc68.atari.org/developers_fileformat.html): the
// signature, "SC68" (its size covers all the chunks), the disk chunks (FN, "???" for no title as the specification's
// default, DF, TG year, ripper and converter of sc68 3), then per subsong MU, MN (named), AN (the author, the composer when none) and CN (the composer, "???" for none), D0, FQ (not 50 Hz), FR (0:
// unknown), TI (its seconds, when FR is known), LP (1, or -1 for a subsong that loops), TY and, for the first track
// only, DA; then EF. Chunk sizes are little-endian 32 bits; strings end with a zero.
std::vector<uint8_t> sc68File(std::span<const uint8_t> sndh, const Sc68WriteInfo& info) {
    Chunks c;
    c.text("FN", info.title.empty() ? std::string("???") : info.title);
    const size_t tracks = std::clamp<size_t>(info.frames.size(), 1, size_t(kSc68MaxTracks));
    if (info.defaultSubsong > 1 && size_t(info.defaultSubsong) <= tracks) c.number("DF", uint32_t(info.defaultSubsong - 1));
    // sc68 3's tags: an older loader skips them as any other chunk (the specification).
    auto tag = [&](const char* key, const std::string& value) {
        if (value.empty()) return;
        std::vector<uint8_t> d(key, key + std::strlen(key) + 1);
        d.insert(d.end(), value.begin(), value.end());
        d.push_back(0);
        c.raw("TG", d);
    };
    tag("year", info.year);
    tag("ripper", info.ripper);
    tag("converter", info.converter.empty() ? std::string("STYM2149") : info.converter);
    const std::string composer = info.composer.empty() ? std::string("???") : info.composer;
    const std::string author = info.author.empty() ? composer : info.author;
    const uint32_t hw = kSc68Ym | (info.ste ? kSc68Dma | kSc68Lmc : 0u);
    const uint32_t hz = std::max<uint32_t>(1, info.frameHz);
    for (size_t i = 0; i < tracks; ++i) {
        c.raw("MU", {});
        if (i < info.names.size() && !info.names[i].empty()) c.text("MN", info.names[i]);
        c.text("AN", author);
        c.text("CN", composer);
        c.number("D0", uint32_t(i + 1));
        if (info.frameHz != 50) c.number("FQ", info.frameHz);
        const uint32_t frames = i < info.frames.size() ? info.frames[i] : 0;
        c.number("FR", frames);
        if (frames) c.number("TI", sc68Seconds(frames, hz));
        c.number("LP", i < info.loops.size() && info.loops[i] ? 0xffffffffu : 1u);
        c.number("TY", hw);
        if (i == 0) c.raw("DA", sndh);
    }
    c.raw("EF", {});
    const char id[] = "SC68 Music-file / (c) (BeN)jamin Gerard / SasHipA-Dev  ";
    std::vector<uint8_t> f(id, id + sizeof(id));  // with its zero
    const uint32_t n = uint32_t(c.bytes().size() + 8);
    f.insert(f.end(), {'S', 'C', '6', '8', uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24)});
    f.insert(f.end(), c.bytes().begin(), c.bytes().end());
    return f;
}

}  // namespace stym::ymio
