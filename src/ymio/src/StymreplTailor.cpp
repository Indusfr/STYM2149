// STYM2149 — ymio: the replay routine made to measure for a module
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. AGPLv3.
//
// See Stymrepl.h (stymreplEqus, stymreplTailored). What a module uses is read from its own bytes (Syr.h): its header,
// its sounds and its streams; where they leave a doubt, the part is kept.
#include <algorithm>
#include <set>

#include "ymio/Asm68k.h"
#include "ymio/Stymrepl.h"
#include "ymio/Syr.h"

namespace stym::ymio {
namespace {

// What the modules of a file use, beyond the variant's parts.
struct Uses {
    bool drums = false, dma = false, microwire = false, ymMix = false, poly = false;
    bool echo = false, lfo = false, arp = false, pad = false, chipVib = false, delay = false, frames = false;
    bool ptab = false, volSub = false, noteFirst = false, drumHold = false;
};

// The codes of a stream (Syr.h): the steps they hold and the commands seen. A stream is read up to `steps` steps, or
// to a code no stream holds (a stream read beyond its end: what it saw there only keeps parts).
void scanStream(std::span<const uint8_t> m, size_t at, int steps, Uses& u) {
    int count = 0;
    while (count < steps && at < m.size()) {
        const uint8_t c = m[at++];
        if (c < 0x80 || c == 0x8e) continue;
        if (c >= 0xc0) {
            int empty = c - 0xc0;
            if (c == 0xff) {
                if (at >= m.size()) return;
                empty = m[at++];
            }
            count += 1 + empty;
            continue;
        }
        int args = 1;
        if (c == 0x8c || c == 0x8d) args = 2;
        else if (c == 0x96) args = 3;
        else if (c > 0x99) return;  // no stream holds it
        if (c == 0x97) u.arp = true;
        if (c == 0x98) u.delay = true;
        if (c == 0x99) u.volSub = true;
        at += size_t(args);
    }
}

void scanModule(std::span<const uint8_t> m, Uses& u) {
    if (m.size() < kSyrHeaderSize) return;
    const uint16_t flags = syrU16(m, 4);
    const uint16_t mask = syrU16(m, 26);
    u.drums = u.drums || (mask >> kSyrDrumTrack & 1u);
    u.dma = u.dma || (flags & 2);
    u.microwire = u.microwire || (flags & 4);
    u.ymMix = u.ymMix || (flags & 8);
    const bool poly = (flags & (32 | 64)) != 0;
    u.poly = u.poly || poly;
    u.frames = u.frames || m[70] || m[71];
    u.ptab = u.ptab || m[73];
    u.noteFirst = u.noteFirst || (m[51] & 1);
    const bool fx = (flags & 128) != 0;
    // The sounds (+12: u16 n, then n offsets).
    if (const size_t ins = syrU16(m, 12)) {
        const int n = syrU16(m, ins);
        for (int k = 0; k < n; ++k) {
            const size_t s = syrU16(m, ins + 2 + 2 * size_t(k));
            if (!s || s + 30 + 10 >= m.size()) continue;
            u.pad = u.pad || m[s + 39] != 0;  // (+30 the voice at its attack: its tenth byte, flag YM Pad)
            if (!fx) continue;
            u.lfo = u.lfo || syrU16(m, s + 124) != 0;
            u.echo = u.echo || m.size() <= s + 126 || m[s + 126] != 0;
            u.arp = u.arp || syrU16(m, s + 134) != 0;
            u.chipVib = u.chipVib || syrU16(m, s + 136) != 0;
        }
    }
    // Subtracted step volume: the tables of the other Step volume (flag bit 8), or a high nibble in the
    // attenuation tables of +18 and of RTG after them (flag bit 7).
    if (fx) {
        if (flags & 256) u.volSub = true;
        if (const size_t att = syrU16(m, 18)) {
            for (size_t i = att; i < att + 6 * 256 && !u.volSub; ++i)
                if (i >= m.size() || (m[i] & 0xf0)) u.volSub = true;
            // The echo's volume tables: 15 offsets at +156 of the slides' block, after the two tables.
            const size_t echoes = att + 6 * 256 + 156;
            for (int j = 0; j < 15 && !u.volSub; ++j)
                if (const size_t t = syrU16(m, echoes + 2 * size_t(j)))
                    for (size_t i = t; i < t + 768 && !u.volSub; ++i)
                        if (i >= m.size() || (m[i] & 0xf0)) u.volSub = true;
        }
    }
    // The Songs: a Digidrum track in Ticks keeps the note it takes the channel of; their streams' commands.
    const int songs = syrU16(m, 8);
    const size_t table = syrU16(m, 10);
    const int tracks = std::min<int>(syrU16(m, 24), 16);
    std::set<size_t> patterns;
    for (int s = 0; s < songs; ++s) {
        const size_t song = syrU16(m, table + 2 * size_t(s));
        if (!song || song >= m.size()) continue;
        if (m[song] == 0 && (mask >> kSyrDrumTrack & 1u)) u.drumHold = true;
        const int items = syrU16(m, song + 28);
        for (int i = 0; i < items; ++i)
            if (const size_t p = syrU16(m, song + kSyrSongSize + kSyrItemSize * size_t(i))) patterns.insert(p);
    }
    for (const size_t p : patterns) {
        const int steps = syrU16(m, p);
        for (int t = 0; t < tracks; ++t)
            if (const size_t st = syrU16(m, p + 4 + 2 * size_t(t)))
                scanStream(m, st, poly && t < 3 ? 1 << 15 : steps, u);  // (a track of its own length: to its end)
    }
}

}  // namespace

std::vector<std::pair<std::string, int32_t>> stymreplEqus(std::span<const uint8_t> file, StymreplMode mode, bool smc,
                                                          bool poly, bool fx) {
    Uses u;
    const bool sym = isSym(file);
    if (sym) {
        const int first = file[6], n = file[7];
        for (int k = 0; k < n; ++k) scanModule(symModule(file, first + k), u);
    } else {
        scanModule(file, u);
    }
    const bool drums = stymreplDrums(mode) && u.drums;
    const bool dma = (mode == StymreplMode::Full || mode == StymreplMode::Dma) && (u.dma || u.microwire);
    const bool ymMix = (mode == StymreplMode::Full || mode == StymreplMode::Mix) && u.ymMix;
    const auto on = [](bool b) { return int32_t(b ? 1 : 0); };
    return {{"DIGIDRUM", on(drums)},
            {"DMA", on(dma)},
            {"YMMIX", on(ymMix)},
            {"MICROWIRE", on(dma && u.microwire)},
            {"SMC", on(smc)},
            {"POLY", on((poly || fx) && u.poly)},
            {"RTG", on(fx)},
            {"SLD", on(fx)},
            {"LFO", on(fx && u.lfo)},
            {"ECHO", on(fx && u.echo)},
            {"ARP", on(fx && u.arp)},
            {"PAD", on(fx && u.pad)},
            {"CHIPVIB", on(fx && u.chipVib)},
            {"DELAY", on(fx && u.delay)},
            {"FRAMES", on(fx && u.frames)},
            {"PTAB", on(fx && u.ptab)},
            {"VOLSUB", on(fx && u.volSub)},
            {"NOTEFIRST", on(drums && u.noteFirst)},
            {"DRUMHOLD", on(drums && u.drumHold)},
            {"MIDISYNC", on(sym)}};
}

std::vector<uint8_t> stymreplTailored(std::span<const uint8_t> file, StymreplMode mode, bool smc, bool poly, bool fx,
                                      std::string* error) {
    const std::string_view source = stymreplSource();
    if (source.empty()) {
        if (error) *error = "STYMREPL.S is missing from the Assets folder.";
        return {};
    }
    const auto equs = stymreplEqus(file, mode, smc, poly, fx);
    Asm68kResult r = assemble68k(source, equs);
    if (!r.error.empty() && error) *error = "STYMREPL.S: " + r.error;
    return std::move(r.bytes);
}

}  // namespace stym::ymio
