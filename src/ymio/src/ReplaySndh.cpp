// STYM2149 — ymio: the SNDH of a .SYR module and of the replay routine STYMREPL
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Layout: BRA.W init, BRA.W stop, BRA.W play; the tags; the init stub (LEA module(PC),A0; MOVEQ #7,D1; BRA.W to the
// routine's init, D0 being the Song as an SNDH init receives its subsong); the routine; the module, on an even
// address.
#include <algorithm>

#include "ymio/ReplayModel.h"
#include "ymio/Sndh.h"
#include "ymio/Stymrepl.h"
#include "ymio/Syr.h"

namespace stym::ymio {

namespace {

// Ticks of a Song played once, at most kMaxTicks (a Song that never ends): at least 1, 0 when it does not start.
constexpr uint32_t kMaxTicks = 1u << 20;
uint32_t songTicks(std::span<const uint8_t> module, int song) {
    const std::optional<uint64_t> n = replaySongTicks(module, song, kMaxTicks);
    return n ? std::max(1u, uint32_t(*n)) : 0;
}

// The header's text: ASCII, anything else as '?'.
std::string plain(const std::string& s) {
    std::string out;
    for (const char ch : s) out.push_back(ch >= 32 && ch < 127 ? ch : '?');
    return out;
}

// The error of an export whose routine is not in the Assets folder: the file would crash the Atari.
std::string stymreplMissing(const char* name) {
    return std::string("The replay routine ") + name + ".BIN is missing from the Assets folder.";
}

}  // namespace

StymreplMode stymreplFor(std::span<const uint8_t> module) noexcept {
    const bool drums = (syrU16(module, 26) & (1u << kSyrDrumTrack)) != 0;
    // The sample tracks mixed for the YM (Sample Mix YM): the mode for them alone, the whole routine with the
    // Digidrum track or the STE's bass and treble.
    if (syrU16(module, 4) & 8) return drums || (syrU16(module, 4) & 4) ? StymreplMode::Full : StymreplMode::Mix;
    // DMA tracks, or the STE's bass and treble: the modes for the STE
    if (syrU16(module, 4) & 6) return drums ? StymreplMode::Full : StymreplMode::Dma;
    return drums ? StymreplMode::Drums : StymreplMode::Ym;
}

bool stymreplPolyFor(std::span<const uint8_t> module) noexcept { return (syrU16(module, 4) & (32 | 64)) != 0; }
bool stymreplFxFor(std::span<const uint8_t> module) noexcept { return (syrU16(module, 4) & 128) != 0; }

std::optional<uint64_t> replaySongTicks(std::span<const uint8_t> module, int song, uint64_t maxTicks) {
    ReplayModel model(module);
    if (!model.init(song, true)) return std::nullopt;
    uint64_t n = 0;
    while (n < maxTicks) {
        model.tick();
        if (model.ended()) break;
        ++n;
    }
    return n;
}

// The SNDH of a .SYR module (layout at the top of this file). Each Song's length comes from the ReplayModel played
// once (TIME and FRMS tags). A BRA.W or LEA d16(PC) displacement counts from its extension word, hence `to(at, ...)`.
ReplaySndhResult replaySndh(std::span<const uint8_t> module, const ReplaySndhInfo& info) {
    ReplaySndhResult res;
    const int songs = syrU16(module, 8);
    if (module.size() < kSyrHeaderSize || module[0] != 'S' || module[1] != 'Y' || module[2] != 'R' ||
        module[3] != kSyrVersion || songs < 1 || songs > kSyrMaxSongs) {
        res.error = "not a .SYR module";
        return res;
    }
    const uint32_t hz = std::max<uint32_t>(1, syrU16(module, 6));
    std::vector<uint8_t>& o = res.data;
    const auto w = [&](uint32_t v) { o.push_back(uint8_t(v >> 8)), o.push_back(uint8_t(v)); };
    const auto l = [&](uint32_t v) { w(v >> 16), w(v & 0xffff); };
    const auto text = [&](const std::string& s) { o.insert(o.end(), s.begin(), s.end()); };
    const auto tag = [&](const char* name, const std::string& s) { text(name), text(s), o.push_back(0); };
    const auto even = [&] { if (o.size() & 1) o.push_back(0); };
    // A BRA.W whose target is known later: the place of its displacement.
    const auto bra = [&] { w(0x6000), w(0); return o.size() - 2; };
    // A BRA.W reaches 32 767 bytes forward: past that (a long title, many names) it would jump backwards.
    bool far = false;
    const auto to = [&](size_t at, size_t target) {
        const uint32_t d = uint32_t(target - at);
        far = far || target < at || d > 0x7fff;
        o[at] = uint8_t(d >> 8), o[at + 1] = uint8_t(d);
    };

    const size_t braInit = bra(), braStop = bra(), braPlay = bra();
    text("SNDH");
    if (!info.title.empty()) tag("TITL", plain(info.title));
    if (!info.composer.empty()) tag("COMM", plain(info.composer));
    tag("CONV", "STYM2149");
    text("##"), text(songs < 10 ? "0" : ""), text(std::to_string(songs));
    if (std::any_of(info.names.begin(), info.names.end(), [](const std::string& n) { return !n.empty(); })) {
        even();
        text("!#SN");
        std::vector<std::string> names;
        size_t off = 4 + size_t(songs) * 2;
        for (int k = 0; k < songs; ++k) {
            names.push_back(size_t(k) < info.names.size() ? plain(info.names[size_t(k)]) : std::string());
            w(uint32_t(off));
            off += names.back().size() + 1;
        }
        for (const std::string& n : names) text(n), o.push_back(0);
    }
    tag("TC", std::to_string(hz));
    even();
    std::vector<uint32_t> ticks;
    for (int k = 1; k <= songs; ++k) ticks.push_back(songTicks(module, k));
    text("TIME");
    for (const uint32_t t : ticks) w(std::clamp<uint32_t>((t + hz / 2) / hz, 1, 65535));
    text("FRMS");
    for (const uint32_t t : ticks) l(t);
    text("HDNS");
    even();

    const std::span<const uint8_t> code = stymrepl(stymreplFor(module), info.smc, stymreplPolyFor(module), stymreplFxFor(module));
    if (code.empty()) {  // a binary missing from the Assets folder (review 22/11/2026, R24)
        res.data.clear();
        res.error = stymreplMissing(
            stymreplName(stymreplFor(module), info.smc, stymreplPolyFor(module), stymreplFxFor(module)));
        return res;
    }
    to(braInit, o.size());
    w(0x41fa);  // LEA module(PC),A0
    const size_t lea = o.size();
    w(0);
    w(0x7207);  // MOVEQ #7,D1: timers A, B and D
    const size_t braCode = bra();
    even();
    const size_t routine = o.size();
    to(braCode, routine + kStymreplInit);
    to(braStop, routine + kStymreplStop);
    to(braPlay, routine + kStymreplPlay);
    o.insert(o.end(), code.begin(), code.end());
    even();
    const size_t at = o.size();
    to(lea, at);
    o.insert(o.end(), module.begin(), module.end());
    even();
    if (at - lea > 0x7fff || o.size() > kSndhMaxSize - kSndhLoadAddress) {
        res.data.clear();
        res.error = "module too large for an SNDH";
    } else if (far) {
        res.data.clear();
        res.error = "header too long for an SNDH (title or subsong names)";
    }
    return res;
}

// The Replay BIN (layout in Stymrepl.h): three BRA.W, the 'SYRB' header, the init stub, the routine, then the module
// or the whole 'SYM' file.
ReplaySndhResult replayBin(std::span<const uint8_t> file, const ReplayBinInfo& info) {
    ReplaySndhResult res;
    // A Multi-PSG Song's 'SYM' file: its first module tells the Songs, the rate and the machine; the file
    // goes whole after the routine, which takes the module of its Atari's PSG.
    const std::span<const uint8_t> module = symModule(file, isSym(file) ? int(file[6]) : -1);
    const int songs = module.size() >= kSyrHeaderSize ? syrU16(module, 8) : 0;
    if (module.size() < kSyrHeaderSize || module[0] != 'S' || module[1] != 'Y' || module[2] != 'R' ||
        module[3] != kSyrVersion || songs < 1 || songs > kSyrMaxSongs) {
        res.error = "not a .SYR module";
        return res;
    }
    std::vector<uint8_t>& o = res.data;
    const auto w = [&](uint32_t v) { o.push_back(uint8_t(v >> 8)), o.push_back(uint8_t(v)); };
    const auto l = [&](uint32_t v) { w(v >> 16), w(v & 0xffff); };
    const auto bra = [&] { w(0x6000), w(0); return o.size() - 2; };
    // A BRA.W reaches 32 767 bytes forward: past that (a long title, many names) it would jump backwards.
    bool far = false;
    const auto to = [&](size_t at, size_t target) {
        const uint32_t d = uint32_t(target - at);
        far = far || target < at || d > 0x7fff;
        o[at] = uint8_t(d >> 8), o[at + 1] = uint8_t(d);
    };
    const size_t braInit = bra(), braStop = bra(), braPlay = bra();
    l(kReplayBinMagic);
    w(std::max<uint32_t>(1, syrU16(module, 6)));
    w(uint32_t(songs));
    w((syrU16(module, 4) & 1 ? 1u : 0u) | (info.smc ? 2u : 0u));
    w(info.timers & 7u);
    const size_t sizeAt = o.size();
    l(0);
    const std::span<const uint8_t> code = stymrepl(info.mode, info.smc, info.poly || stymreplPolyFor(module),
                                                          info.fx || stymreplFxFor(module));
    if (code.empty()) {  // a binary missing from the Assets folder (review 22/11/2026, R24)
        res.data.clear();
        res.error = stymreplMissing(stymreplName(info.mode, info.smc, info.poly || stymreplPolyFor(module),
                                                 info.fx || stymreplFxFor(module)));
        return res;
    }
    to(braInit, o.size());
    w(0x41fa);  // LEA module(PC),A0
    const size_t lea = o.size();
    w(0);
    w(0x7200u | (info.timers & 7u));  // MOVEQ #timers,D1
    const size_t braCode = bra();
    const size_t routine = o.size();
    to(braCode, routine + kStymreplInit);
    to(braStop, routine + kStymreplStop);
    to(braPlay, routine + (isSym(file) ? kStymreplMplay : kStymreplPlay));  // (MIDI sync)
    o.insert(o.end(), code.begin(), code.end());
    if (o.size() & 1) o.push_back(0);
    const size_t at = o.size();
    to(lea, at);
    o.insert(o.end(), file.begin(), file.end());
    if (o.size() & 1) o.push_back(0);
    const uint32_t size = uint32_t(o.size());
    o[sizeAt] = uint8_t(size >> 24), o[sizeAt + 1] = uint8_t(size >> 16), o[sizeAt + 2] = uint8_t(size >> 8),
    o[sizeAt + 3] = uint8_t(size);
    if (far || at - lea > 0x7fff) {
        res.data.clear();
        res.error = "The routine is too far from the module.";
    }
    return res;
}

}  // namespace stym::ymio
