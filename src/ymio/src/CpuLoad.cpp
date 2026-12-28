// STYM2149 — ymio: the 68000 load of an exported routine
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/CpuLoad.h"

#include <AtariMachine.h>

#include <algorithm>
#include <cstdio>

#include "ymio/Sndh.h"
#include "ymio/Stymrepl.h"
#include "ymio/Syr.h"

namespace stym::ymio {

namespace {

constexpr uint32_t kRate = 100000;            // the machine's samples: the timers served at 100 kHz
constexpr double kCpuClock = 8021247.0;       // the ST's 68000 (Sndh.cpp)
constexpr double kSamplesPerVbl = kRate * double(kStVblCycles) / kCpuClock;
constexpr uint32_t kBinBase = 0x10000;

// "12 345"
std::string grouped(uint64_t v) {
    std::string s = std::to_string(v);
    for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(size_t(i), " ");
    return s;
}
// "12.3 %": a number of cycles as a share of a PAL VBL.
std::string percent(uint64_t cycles) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f %%", 100.0 * double(cycles) / double(kStVblCycles));
    for (char* p = b; *p; ++p)  // a point whatever the locale of the host
        if (*p == ',') *p = '.';
    return b;
}

// Adds the cycles of VBL `v` (counted - before) to the load.
void addVbl(CpuLoad& l, uint64_t cycles) {
    l.total += cycles;
    l.worst = std::max(l.worst, uint32_t(std::min<uint64_t>(cycles, UINT32_MAX)));
    ++l.vbls;
}

// A Replay BIN of a slave's 'SYM' file (its PSG byte not 0) would only measure its wait for the master's MIDI clock
// (mplay): in the copy measured, the file plays that PSG's module as the master, PSG 1 (review 22/11/2026, R23).
// The module is found by the init stub: BRA.W at +0, then LEA module(PC),A0.
void asMaster(std::vector<uint8_t>& bin) {
    const auto u16 = [&](size_t at) { return at + 2 <= bin.size() ? uint32_t(bin[at] << 8 | bin[at + 1]) : 0u; };
    if (u16(0) != 0x6000) return;
    const size_t stub = 2 + size_t(int16_t(u16(2)));
    if (u16(stub) != 0x41fa) return;
    const size_t at = stub + 2 + size_t(int16_t(u16(stub + 2)));
    if (at >= bin.size()) return;
    uint8_t* f = bin.data() + at;
    if (!isSym(std::span<const uint8_t>(f, bin.size() - at)) || f[4] == 0) return;
    const int i = int(f[4]) - int(f[6]);
    if (i < 0 || i >= f[7] || at + kSymHeaderSize + 4 * size_t(i) + 4 > bin.size()) return;
    std::copy_n(f + kSymHeaderSize + 4 * size_t(i), 4, f + kSymHeaderSize);  // its module, the table's first entry
    f[4] = 0;
    f[6] = 0;
}

}  // namespace

std::vector<std::string> CpuLoad::lines() const {
    if (!vbls) return {"68000 load: not measured (the routine did not run in the emulated Atari)."};
    std::vector<std::string> out = {
        "68000 load, ST/STE at 8 MHz" + std::string(cut ? " (the first 3 minutes):" : ":"),
        "average " + grouped(average()) + " cycles a VBL (" + percent(average()) + "), worst " + grouped(worst) +
            " (" + percent(worst) + ")."};
    if (worst > kStVblCycles) out.push_back("The busiest VBLs need more time than a VBL has.");
    out.push_back("Estimate: cycles rounded as on the ST, timer interrupts included.");
    if (hooked) out.push_back("Not counted: the timer C or VBL hook that calls the play.");
    return out;
}

// The file played by an SndhCapture of its own at kRate, its cycle count on, VBL after VBL (the events are dropped).
CpuLoad sndhCpuLoad(std::span<const uint8_t> file, int subsong, uint32_t vbls) {
    CpuLoad l;
    const SndhParseResult p = parseSndh(file);
    if (!p.file) return l;
    l.cut = vbls > kCpuLoadMaxVbls;
    vbls = std::min(vbls, kCpuLoadMaxVbls);
    SndhCapture c(*p.file, subsong, kRate);
    if (!c.ok()) return l;
    c.countCycles(true);
    std::vector<SndhEvent> events;
    double end = 0;
    for (uint32_t v = 0; v < vbls; ++v) {
        const uint64_t before = c.countedCycles();
        end += kSamplesPerVbl;
        events.clear();
        if (!c.run(uint64_t(end), events)) break;
        addVbl(l, c.countedCycles() - before);
    }
    return l;
}

// The Replay BIN loaded at $10000, its init called with the subsong in D0, then its play (+8) at the rate of its
// header word +16, the machine computing each sample in between (timer interrupts included); counted per VBL.
CpuLoad replayBinCpuLoad(std::span<const uint8_t> bin, int subsong, uint32_t vbls) {
    CpuLoad l;
    if (bin.size() < kReplayBinHeader) return l;
    const uint32_t hz = uint32_t(bin[16] << 8 | bin[17]);
    if (!hz) return l;
    l.hooked = (bin[20] << 8 | bin[21]) >> 2 & 3;  // the header's flags, bits 2-3: ReplayRun
    l.cut = vbls > kCpuLoadMaxVbls;
    vbls = std::min(vbls, kCpuLoadMaxVbls);
    const AtariMachinePtr m = newAtariMachine();  // (Sndh.h)
    startMachine(*m, kRate);  // under the lock a SNDH capture shares (Ym2149c::Reset draws from a global generator)
    m->MuteVoices(7);
    std::vector<uint8_t> copy(bin.begin(), bin.end());
    asMaster(copy);
    if (!m->Upload(copy.data(), kBinBase, uint32_t(copy.size()))) return l;
    // A BIN played by the VBL takes a slot of the TOS's VBL queue: one of 8, empty, at $700. (The machine
    // runs no timer C: the play is called here at the replay rate whatever plays it on the Atari.)
    for (uint32_t a = 0x700; a < 0x720; a += 2) m->memWrite16(a, 0);
    m->memWrite16(0x456, 0), m->memWrite16(0x458, 0x700), m->memWrite16(0x454, 8);
    if (!m->Jsr(kBinBase, uint32_t(subsong))) return l;
    m->SetCycleCount(true, true);
    m->SetSynth(false);  // the chip's synthesis left out: the cycles do not depend on it
    const double perTick = double(kRate) / double(hz);
    double nextTick = 0, end = 0;
    uint64_t sample = 0;
    for (uint32_t v = 0; v < vbls; ++v) {
        const uint64_t before = m->CountedCycles();
        end += kSamplesPerVbl;
        for (; double(sample) < end; ++sample) {
            if (double(sample) >= nextTick) {
                if (!m->Jsr(kBinBase + 8, 0)) return l;
                nextTick += perTick;
            }
            m->ComputeNextSample();
        }
        m->MidiClearSent();  // the MIDI clock of a Multi-PSG master
        addVbl(l, m->CountedCycles() - before);
    }
    return l;
}

}  // namespace stym::ymio
