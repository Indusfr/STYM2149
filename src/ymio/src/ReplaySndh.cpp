// STYM2149 — ymio: the SNDH of a .SYR module and of the replay routine STYMREPL
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Layout: BRA.W init, BRA.W stop, BRA.W play; the tags; the init stub (LEA module(PC),A0; MOVEQ #7,D1; BRA.W to the
// routine's init, D0 being the Song as an SNDH init receives its subsong); the routine; the module, on an even
// address.
#include <algorithm>

#include "Asm68k.h"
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

namespace {
StymreplTailorFn gTailor = nullptr;  // (set once, at the program's start)
}  // namespace
void setStymreplTailor(StymreplTailorFn fn) noexcept { gTailor = fn; }
StymreplTailorFn stymreplTailor() noexcept { return gTailor; }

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
    if (!info.ripper.empty()) tag("RIPP", plain(info.ripper));
    if (!info.year.empty()) tag("YEAR", plain(info.year));
    tag("CONV", "STYM2149");
    text("##"), text(songs < 10 ? "0" : ""), text(std::to_string(songs));
    // The default subsong and the subsong names, each in both forms.
    {
        std::vector<std::string> names;
        for (int k = 0; k < songs; ++k) names.push_back(size_t(k) < info.names.size() ? plain(info.names[size_t(k)]) : std::string());
        even();
        const std::vector<uint8_t> t = sndhSubsongTags(info.defaultSubsong, songs, names);
        o.insert(o.end(), t.begin(), t.end());
    }
    tag("TC", std::to_string(hz));
    // FLAG (SNDH 2.2), in the order of the specification: a, b and d the MFP timers the routine takes (it
    // takes all three, MOVEQ #7,D1 below), e the STE, g the Digidrum track, l the bass and treble (Microwire), y.
    {
        const uint16_t f = syrU16(module, 4);
        SndhFlags fl;
        fl.timer[0] = fl.timer[1] = fl.timer[2] = true;
        fl.ste = f & 1;
        fl.digi = syrU16(module, 26) & (1u << kSyrDrumTrack);
        fl.microwire = f & 4;
        tag("FLAG", "~" + sndhFlagLetters(fl));
    }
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

namespace {

// The init stub of a Replay BIN played by timer C or the VBL (Stymrepl.h), then the routine `code`, padded to
// an even size; `entry` receives the offsets (from the stub's start) of the init, stop and play the header's BRA.W
// reach, `lea` the label of the module, placed by the caller. Variables after the hooks: the vector or the VBL slot
// taken (long), the counter, the ticks per second of the source (words), busy (byte).
void runStub(m68k::Asm& a, ReplayRun run, uint8_t timers, uint16_t hz, std::span<const uint8_t> code, int module,
             uint32_t entry[3]) {
    using namespace m68k;
    constexpr int kD0 = 0, kD1 = 1, kD2 = 2, kA0 = 8, kA1 = 9;
    constexpr int kVec = 0, kAcc = 4, kThr = 6, kBusy = 8;
    const bool timerC = run == ReplayRun::TimerC;
    const int vars = a.label(), hook = a.label(), unhook = a.label(), rInit = a.label(), rStop = a.label(),
              rPlay = a.label();
    const auto saveSr = [&](int d) {  // MOVE SR,Dd; MOVE.W Dd,-(SP); ORI #$0700,SR
        a.moveFromSr(d), a.move(Size::W, dn(d), preDec(SP)), a.oriSr(0x0700);
    };
    const auto restoreSr = [&](int d) { a.move(Size::W, postInc(SP), dn(d)), a.moveToSr(d); };

    // init: D0.W the subsong. The hook taken back when init comes again without stop (else timer C chained to
    // itself, or a second VBL slot played the tune twice), the routine's init, then the hook; D0.L and A0 as the
    // routine returns them.
    entry[0] = a.pos();
    const int done = a.label();
    a.lea(pcRel(module), kA0);  // first, at +28 as in every Replay BIN: the import finds the module there
    a.movemPush(1u << kD2 | 1u << kA1);
    a.bsr(unhook);
    a.moveq(timers & 7, kD1);
    a.bsr(rInit);
    a.tst(Size::L, dn(kD0));
    a.bcc(NE, done);
    a.move(Size::L, an(kA0), preDec(SP));  // the sync byte
    saveSr(kD1);
    a.lea(pcRel(vars), kA1);
    a.clr(Size::W, disp(kA1, kAcc));
    a.bclr(0, disp(kA1, kBusy));
    if (timerC) {
        a.move(Size::W, imm(kReplayTimerCHz), disp(kA1, kThr));
        a.move(Size::L, absW(0x114), disp(kA1, kVec));
        a.lea(pcRel(hook), kA0);
        a.move(Size::L, an(kA0), absW(0x114));
    } else {
        // The screen's rate from the shifter: 71 Hz in high resolution, else 50 Hz (bit 1 of the sync mode) or 60.
        const int r60 = a.label(), rSet = a.label(), seek = a.label(), found = a.label();
        a.move(Size::W, imm(50), disp(kA1, kThr));
        a.btst(1, absW(0x820a));
        a.bcc(NE, r60);
        a.move(Size::W, imm(60), disp(kA1, kThr));
        a.bind(r60);
        a.move(Size::B, absW(0x8260), dn(kD2));
        a.andi(Size::B, 3, dn(kD2));
        a.cmpi(Size::B, 2, dn(kD2));
        a.bcc(NE, rSet);
        a.move(Size::W, imm(71), disp(kA1, kThr));
        a.bind(rSet);
        // A free slot of the VBL queue: _vblqueue ($456), nvbls ($454) longs.
        a.move(Size::L, absW(0x456), an(kA0));
        a.move(Size::W, absW(0x454), dn(kD2));
        a.subq(Size::W, 1, dn(kD2));
        a.bcc(MI, found);  // (no slot at all: refused below)
        a.bind(seek);
        a.tst(Size::L, ind(kA0));
        a.bcc(EQ, found);
        a.addq(Size::L, 4, an(kA0));
        a.dbf(kD2, seek);
        a.bind(found);
        const int take = a.label();
        a.tst(Size::W, dn(kD2));
        a.bcc(PL, take);
        restoreSr(kD1);  // none free: the routine stopped, -1
        a.addq(Size::L, 4, an(SP));
        a.bsr(rStop);
        a.moveq(-1, kD0);
        a.bra(done);
        a.bind(take);
        a.move(Size::L, an(kA0), disp(kA1, kVec));
        a.lea(pcRel(hook), kA1);
        a.move(Size::L, an(kA1), ind(kA0));
    }
    restoreSr(kD1);
    a.move(Size::L, postInc(SP), an(kA0));
    a.moveq(0, kD0);
    a.bind(done);
    a.movemPop(1u << kD2 | 1u << kA1);
    a.rts();

    // stop: the hook given back, then the routine's stop.
    entry[1] = a.pos();
    a.bsr(unhook);
    a.bra(rStop);
    // unhook: the vector or the VBL slot given back when the hook holds one (all registers kept).
    a.bind(unhook);
    {
        const int none = a.label();
        a.movemPush(1u << kD0 | 1u << kD1 | 1u << kA1);
        saveSr(kD1);
        a.lea(pcRel(vars), kA1);
        a.move(Size::L, disp(kA1, kVec), dn(kD0));
        a.bcc(EQ, none);
        a.clr(Size::L, disp(kA1, kVec));
        if (timerC) {
            a.move(Size::L, dn(kD0), absW(0x114));
        } else {
            a.move(Size::L, dn(kD0), an(kA1));
            a.clr(Size::L, ind(kA1));
        }
        a.bind(none);
        restoreSr(kD1);
        a.movemPop(1u << kD0 | 1u << kD1 | 1u << kA1);
        a.rts();
    }

    a.bind(hook);
    if (timerC) {
        // Timer C: hz added to the counter each 200 Hz interrupt, a tick past 200; the TOS's handler after it. A tick
        // still playing keeps the counter, so that the ticks after it catch up, two ticks behind at most.
        const int chain = a.label(), kept = a.label();
        a.subq(Size::L, 4, an(SP));  // room for the TOS's handler, reached by RTS
        a.movemPush(1u << kD0 | 1u << kA0);
        a.lea(pcRel(vars), kA0);
        a.addi(Size::W, hz, disp(kA0, kAcc));
        a.cmpi(Size::W, 2 * kReplayTimerCHz, disp(kA0, kAcc));
        a.bcc(LS, kept);
        a.move(Size::W, imm(2 * kReplayTimerCHz), disp(kA0, kAcc));
        a.bind(kept);
        a.cmpi(Size::W, kReplayTimerCHz, disp(kA0, kAcc));
        a.bcc(CS, chain);
        a.bset(0, disp(kA0, kBusy));
        a.bcc(NE, chain);  // (a tick still playing)
        a.subi(Size::W, kReplayTimerCHz, disp(kA0, kAcc));
        a.moveFromSr(kD0);
        a.move(Size::W, dn(kD0), preDec(SP));
        a.bclr(5, absW(0xfa11));  // timer C out of service (ISRB): timer D may interrupt the play
        a.move(Size::W, imm(0x2500), dn(kD0));
        a.moveToSr(kD0);  // IPL 5: the MFP's interrupts come in
        a.bsr(rPlay);
        restoreSr(kD0);
        a.lea(pcRel(vars), kA0);
        a.bclr(0, disp(kA0, kBusy));
        a.bind(chain);
        a.move(Size::L, disp(kA0, kVec), disp(SP, 8));
        a.movemPop(1u << kD0 | 1u << kA0);
        a.rts();
    } else {
        // VBL (the TOS keeps the registers): as many ticks as the counter holds screen frames.
        const int again = a.label(), out = a.label();
        a.lea(pcRel(vars), kA0);
        a.addi(Size::W, hz, disp(kA0, kAcc));
        a.bind(again);
        a.move(Size::W, disp(kA0, kAcc), dn(kD0));
        a.cmp(Size::W, disp(kA0, kThr), kD0);
        a.bcc(CS, out);
        a.sub(Size::W, disp(kA0, kThr), kD0);
        a.move(Size::W, dn(kD0), disp(kA0, kAcc));
        a.bsr(rPlay);
        a.lea(pcRel(vars), kA0);
        a.bra(again);
        a.bind(out);
        a.rts();
    }
    a.bind(vars);
    for (int k = 0; k < 10; ++k) a.b(0);

    // The routine, its entry points bound as its bytes go in.
    a.bind(rInit);
    entry[2] = a.pos() + kStymreplPlay;
    a.out.insert(a.out.end(), code.begin(), code.begin() + kStymreplStop);
    a.bind(rStop);
    a.out.insert(a.out.end(), code.begin() + kStymreplStop, code.begin() + kStymreplPlay);
    a.bind(rPlay);
    a.out.insert(a.out.end(), code.begin() + kStymreplPlay, code.end());
    a.align();
}

}  // namespace

size_t replayBinStubSize(ReplayRun run) {
    if (run == ReplayRun::Program) return 10;  // LEA, MOVEQ, BRA.W
    m68k::Asm a;
    const std::vector<uint8_t> code(kStymreplPlay + 2, 0);
    uint32_t entry[3];
    const int module = a.label();
    runStub(a, run, 7, 50, code, module, entry);
    return a.out.size() - code.size();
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
    const uint16_t hz = uint16_t(std::max<uint32_t>(1, syrU16(module, 6)));
    if (info.run != ReplayRun::Program && isSym(file)) {
        res.data.clear();
        res.error = "A Multi-PSG Song is played by your program alone.";
        return res;
    }
    if (info.run == ReplayRun::TimerC && hz > kReplayTimerCHz) {
        res.data.clear();
        res.error = "Timer C plays a replay rate of 200 Hz at most.";
        return res;
    }
    w((syrU16(module, 4) & 1 ? 1u : 0u) | (info.smc ? 2u : 0u) | uint32_t(info.run) << 2);
    w(info.timers & 7u);
    const size_t sizeAt = o.size();
    l(0);
    // The routine made to measure, or the variant as assembled in the repository.
    std::vector<uint8_t> tailored;
    const StymreplTailorFn tailor = info.tailored ? stymreplTailor() : nullptr;
    if (tailor) {
        tailored = tailor(file, info.mode, info.smc, info.poly || stymreplPolyFor(module),
                    info.fx || stymreplFxFor(module), &res.error);
        if (tailored.empty()) {
            res.data.clear();
            return res;
        }
    }
    const std::span<const uint8_t> code =
        tailor ? std::span<const uint8_t>(tailored)
                      : stymrepl(info.mode, info.smc, info.poly || stymreplPolyFor(module), info.fx || stymreplFxFor(module));
    if (code.empty()) {  // a binary missing from the Assets folder (review 22/11/2026, R24)
        res.data.clear();
        res.error = stymreplMissing(stymreplName(info.mode, info.smc, info.poly || stymreplPolyFor(module),
                                                 info.fx || stymreplFxFor(module)));
        return res;
    }
    // The module or the 'SYM' file after the routine, the size of the whole in the header; refused when a branch or the
    // module's LEA does not reach.
    const auto close = [&](bool reaches) {
        o.insert(o.end(), file.begin(), file.end());
        if (o.size() & 1) o.push_back(0);
        const uint32_t size = uint32_t(o.size());
        o[sizeAt] = uint8_t(size >> 24), o[sizeAt + 1] = uint8_t(size >> 16), o[sizeAt + 2] = uint8_t(size >> 8),
        o[sizeAt + 3] = uint8_t(size);
        if (far || !reaches) {
            res.data.clear();
            res.error = "The routine is too far from the module.";
        }
    };
    if (info.run != ReplayRun::Program) {  // played by timer C or the VBL
        m68k::Asm a;
        uint32_t entry[3];
        const int moduleAt = a.label();
        runStub(a, info.run, info.timers, hz, code, moduleAt, entry);
        a.bind(moduleAt);
        const size_t base = o.size();
        std::string error;
        if (!a.finish(error)) {
            res.data.clear();
            res.error = "The routine is too far from the module.";
            return res;
        }
        to(braInit, base + entry[0]);
        to(braStop, base + entry[1]);
        to(braPlay, base + entry[2]);
        o.insert(o.end(), a.out.begin(), a.out.end());
        close(true);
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
    close(at - lea <= 0x7fff);
    return res;
}

}  // namespace stym::ymio
