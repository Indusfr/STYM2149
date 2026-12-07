// STYM2149 — plugincore: export of the Song as an Arkos Tracker 3 song (.aks)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of ArkosExport.h. Sections: what a channel plays at a frame (Want), the Arkos PSG cells and
// instruments that reproduce it, then the song (lines, positions, the comparison with the capture).
#include "plugincore/ArkosExport.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <map>
#include <memory>
#include <utility>

#include "plugincore/Digidrum.h"
#include "plugincore/Mapping.h"
#include "plugincore/SongCapture.h"
#include "ymengine/Pitch.h"
#include "ymio/ArkosPlayer.h"

namespace stym::plugin {

namespace {

using ymengine::Generator;
using ymengine::RegisterFrame;
using ymio::ArkosLink;
using ymio::ArkosPsgCell;

// The clock of the PSGs of the file, in whole Hz as Arkos Tracker keeps it: that of the first machine, the Atari ST
// (PAL) or the Atari STE; set by exportArkos for the export in progress.
thread_local int kChipHz = 2'000'000;

// The registers of a PSG clocked at `fromHz`, their periods brought to kChipHz.
std::array<uint8_t, 14> reclocked(std::array<uint8_t, 14> r, double fromHz) {
    const double k = kChipHz / fromHz;
    for (int c = 0; c < 3; ++c) {
        const int tp = std::clamp(int(std::lround((r[size_t(2 * c)] | (r[size_t(2 * c + 1)] & 15) << 8) * k)), 0, 4095);
        r[size_t(2 * c)] = uint8_t(tp & 255);
        r[size_t(2 * c + 1)] = uint8_t(tp >> 8);
    }
    r[6] = uint8_t(std::clamp(int(std::lround((r[6] & 31) * k)), 0, 31));
    const int ep = std::clamp(int(std::lround((r[11] | r[12] << 8) * k)), 0, 65535);
    r[11] = uint8_t(ep & 255);
    r[12] = uint8_t(ep >> 8);
    return r;
}
constexpr int kSpeedMax = 255;       // ticks of a line
constexpr int kHeight = 128;         // lines of a position (Position::maximumPositionHeight)
constexpr int kCellsMax = 256;       // cells of an instrument (a choice: Arkos Tracker sets no limit)
constexpr int kInstrumentsMax = 255; // instruments 1 to 255 (CellConstants::maximumInstrument); 0 is the empty one
constexpr int kPitchMax = 0xFFF;     // pitch of a cell (PsgValues::minimumPitch / maximumPitch)
constexpr int kArpMax = 119;         // arpeggio of a cell (PsgValues::minimumArpeggio / maximumArpeggio)
constexpr int kSidRatioMax = 4, kSidArpMax = 12, kSidPitchMax = 24;  // PsgValues::sid*
constexpr double kNearCents = 10;    // a pitch played within this counts as the one heard
// Clocks of the PSG in a SID shelf period, as the import counts them (ArkosImport.cpp).
constexpr double kSidClocksPerPeriod = 64.0;
constexpr int kRstNote = 48;         // the note of the cells that cut a channel (any note: instrument 0 plays nothing)

double cents(double a, double b) { return a > 0 && b > 0 ? std::abs(1200 * std::log2(a / b)) : HUGE_VAL; }
std::string count(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// ---- What a channel plays at a frame ----

enum class Kind : uint8_t { Silent, Psg, Digi };

// What one channel of the chip plays at one frame, read from the captured registers and timer effects: the target that
// a cell of an Arkos instrument must reproduce.
struct Want {
    Kind kind = Kind::Silent;
    bool tone = false, noise = false, env = false, restart = false;
    int vol = 0, tp = 0, np = 0, ep = 0, shape = 8;
    bool sid = false;
    double sidHz = 0;    // cycles per second of the SID's square
    int slot = -1;       // digidrum slot
    double rate = 0;     // its samples per second
    bool start = false;  // the digidrum starts
};

// Shapes 0-3 and 4-7 play as 9 and 15 (Arkos Tracker takes 8 to 15).
int shapeOf(int shape) {
    shape &= 15;
    return shape < 4 ? 9 : shape < 8 ? 15 : shape;
}

// A Sync Buzzer whose repeating envelope already runs at a whole multiple of its timer's rate: the envelope alone plays
// it alike.
bool plainSyncBuzzer(const std::array<uint8_t, 14>& r, const RegisterFrame::Effect& e) {
    const int shape = e.value & 15;
    if (shape < 8 || (shape & 1) || !e.timer.running()) return false;
    const double hz = e.timer.hz();
    const double env = kChipHz / (256.0 * ymengine::envelopeRamps(shape) * std::max(1, r[11] | r[12] << 8));
    const double k = std::round(env / hz);
    return k >= 1 && cents(env, k * hz) <= kNearCents;
}

// Channel c (0-2) of a captured frame as a Want: a digidrum when a Digidrum timer runs on it, otherwise the PSG
// settings that the registers (mixer R7, volume R8-R10, periods, envelope) and a SID effect give it.
Want wantOf(const RegisterFrame& f, int c) {
    Want w;
    const auto& r = f.reg;
    const RegisterFrame::Effect& e = f.fx[size_t(c)];
    if (e.on && e.gen == Generator::Digidrum && e.timer.running()) {
        w.kind = Kind::Digi;
        w.slot = e.value;
        w.rate = e.timer.hz();
        w.start = e.restart;
        return w;
    }
    const uint8_t amp = r[size_t(8 + c)];
    w.tone = !(r[7] >> c & 1);
    w.noise = !(r[7] >> (3 + c) & 1);
    w.env = (amp & 16) != 0;
    w.vol = amp & 15;
    w.tp = std::max(1, r[size_t(2 * c)] | (r[size_t(2 * c + 1)] & 15) << 8);
    w.np = std::max(1, r[6] & 31);  // period 0 plays as 1
    w.ep = std::max(1, r[11] | r[12] << 8);  // period 0 plays as 1
    w.shape = shapeOf(r[13]);
    w.restart = w.env && f.r13;
    if (e.on && e.gen == Generator::Sid && e.timer.running() && !w.env) {
        // The SID Voice as the exports play it: its square, two interrupts per period (EngineImpl captureEffect).
        w.sid = true;
        w.sidHz = e.timer.hz() / 2;
        w.vol = e.value & 15;
    }
    const bool heard = w.env || (w.vol > 0 && (w.tone || w.noise || w.sid));
    if (!heard) return Want{};
    w.kind = Kind::Psg;
    if (!w.noise) w.np = 0;
    if (!w.env) {
        w.ep = 0;
        w.shape = 8;
    }
    return w;
}

// ---- Cells ----

// The period of each Arkos note at the PSG's clock and reference frequency (PsgPeriod::getPeriod), computed once.
struct Periods {
    double refHz = 0;
    int chipHz = 0;
    std::array<int, ymio::kArkosMaxNote + 1> p{};
};
// Period of every Arkos note at the reference frequency refHz, for the 2 MHz chip; cached per thread (thread_local:
// an export and a target check may run on different threads at once).
const std::array<int, ymio::kArkosMaxNote + 1>& periods(double refHz) {
    thread_local Periods t;
    if (t.refHz != refHz || t.chipHz != kChipHz) {
        t.refHz = refHz;
        t.chipHz = kChipHz;
        for (int n = 0; n <= ymio::kArkosMaxNote; ++n) t.p[size_t(n)] = ymio::arkosPeriod(kChipHz, refHz, n);
    }
    return t.p;
}

// The note nearest to a period (arpeggio from `note`) and the pitch that the cell takes off it.
struct Rel {
    int arp = 0, pitch = 0;
    bool forced = false;  // no note within reach: the period is forced
};
// A period expressed from `note` as Arkos writes it: the arpeggio (semitones, within kArpMax) of the nearest note and
// the pitch difference; forced when no note is within reach.
Rel relative(int note, int period, double refHz, int maxPeriod) {
    Rel best;
    int err = INT_MAX;
    const auto& table = periods(refHz);
    for (int a = -kArpMax; a <= kArpMax; ++a) {
        const int n = note + a;
        if (n < 0 || n > ymio::kArkosMaxNote) continue;
        const int base = table[size_t(n)];
        const int d = base - period;
        // The smallest pitch; on a tie, the smallest arpeggio.
        if (std::abs(d) < err || (std::abs(d) == err && std::abs(a) < std::abs(best.arp))) {
            err = std::abs(d);
            best = {a, d, false};
        }
    }
    if (err > kPitchMax || period > maxPeriod || period <= 0) return {0, 0, true};
    return best;
}

void setArp(int arp, int& inOctave, int& octave) {
    octave = arp >= 0 ? arp / 12 : -((-arp + 11) / 12);
    inOctave = arp - octave * 12;
}

// The primary side of a cell (the tone for the software links, the envelope for the others).
void primary(ArkosPsgCell& c, int note, int period, double refHz, int maxPeriod) {
    const Rel r = relative(note, period, refHz, maxPeriod);
    if (r.forced) {
        c.primaryPeriod = std::clamp(period, 1, maxPeriod);
        return;
    }
    setArp(r.arp, c.primaryArpeggioNoteInOctave, c.primaryArpeggioOctave);
    c.primaryPitch = r.pitch;
}
// The same for the second period of a cell (the hardware envelope's when the software period is the first).
void secondary(ArkosPsgCell& c, int note, int period, double refHz, int maxPeriod) {
    const Rel r = relative(note, period, refHz, maxPeriod);
    if (r.forced) {
        c.secondaryPeriod = std::clamp(period, 1, maxPeriod);
        return;
    }
    setArp(r.arp, c.secondaryArpeggioNoteInOctave, c.secondaryArpeggioOctave);
    c.secondaryPitch = r.pitch;
}

// The software period that the player computes for a cell (ChannelPlayer::playPsgFrame, without track pitch).
int softwarePeriodOf(const ArkosPsgCell& c, int note, double refHz) {
    if (c.primaryPeriod) return c.primaryPeriod;
    const int arp = c.primaryArpeggioNoteInOctave + 12 * c.primaryArpeggioOctave;
    const int n = std::clamp(note + arp, 0, ymio::kArkosMaxNote);
    return periods(refHz)[size_t(n)] - c.primaryPitch;
}

// The SID shelves' sum (h + l) that a cell plays from a software period (ChannelPlayer::sidPeriods, balance 50 %).
int sidSum(int period, int ratio, int arp, int pitch) {
    const bool carry = ratio == 0 ? false : (unsigned(period) & (1u << (ratio - 1))) != 0;
    int divided = int(unsigned(period) / (1u << ratio)) + (carry ? 1 : 0);
    if (arp != 0 && divided > 0) {
        double frequency = (1.0 / divided) * (kChipHz / 16.0);
        frequency *= std::pow(2, arp / 12.0);
        divided = int((kChipHz / 16.0) / frequency);
    }
    return std::clamp(divided - pitch, 0, 65535);
}

struct SidFit {
    int ratio = 2, arp = 0, pitch = 0;
    double err = HUGE_VAL;
};
// The SID settings that bring a software period nearest to the shelves' sum `want`.
SidFit fitSid(int period, double want) {
    thread_local std::map<std::pair<int, long>, SidFit> memo;
    const std::pair<int, long> key{period, std::lround(want * 64)};
    if (const auto it = memo.find(key); it != memo.end()) return it->second;
    if (memo.size() > 100'000) memo.clear();
    SidFit best;
    for (int r = 0; r <= kSidRatioMax; ++r)
        for (int a = 0; a <= kSidArpMax; ++a)
            for (int p = -kSidPitchMax; p <= kSidPitchMax; ++p) {
                const int d = sidSum(period, r, a, p);
                if (d < 2) continue;
                const double e = cents(double(d), want);
                if (e < best.err - 1e-9 || (std::abs(e - best.err) < 1e-9 && std::abs(p) + a < std::abs(best.pitch) + best.arp))
                    best = {r, a, p, e};
            }
    memo.emplace(key, best);
    return best;
}

struct CellOut {
    ArkosPsgCell cell;
    bool sidOff = false;  // the SID plays further than kNearCents from the Song's
};

// The Arkos PSG cell that plays `w` from the instrument's note: link type (software, hardware or both), volume, noise,
// periods as arpeggio and pitch, envelope shape and ratio, and the SID settings.
CellOut cellOf(const Want& w, int note, double refHz) {
    CellOut out;
    ArkosPsgCell& c = out.cell;
    if (w.kind != Kind::Psg) return out;  // silence: no sound, volume 0
    c.noise = w.noise ? w.np : 0;
    if (w.env) {
        c.hardwareEnvelope = w.shape;
        c.retrig = w.restart;
        c.volume = 15;
        if (w.tone) {
            primary(c, note, w.tp, refHz, 0xFFF);
            const int sw = softwarePeriodOf(c, note, refHz);
            // Software to hardware: the envelope from the tone period by a ratio, less a pitch.
            int bestR = -1, bestPitch = 0;
            for (int r = 0; r <= 7; ++r) {
                int hw = sw >> r;
                if (r > 0 && ((sw >> (r - 1)) & 1)) ++hw;
                const int pitch = hw - w.ep;
                if (std::abs(pitch) <= kPitchMax && (bestR < 0 || std::abs(pitch) < std::abs(bestPitch))) {
                    bestR = r;
                    bestPitch = pitch;
                }
            }
            if (bestR >= 0) {
                c.link = ArkosLink::SoftToHard;
                c.ratio = bestR;
                c.secondaryPitch = bestPitch;
            } else {
                c.link = ArkosLink::SoftAndHard;
                secondary(c, note, w.ep, refHz, 0xFFFF);
            }
        } else {
            c.link = ArkosLink::HardOnly;
            primary(c, note, std::max(1, w.ep), refHz, 0xFFFF);
        }
        return out;
    }
    c.volume = w.vol;
    c.link = w.tone ? ArkosLink::SoftOnly : ArkosLink::NoSoftNoHard;
    if (!w.sid) {
        if (w.tone) primary(c, note, w.tp, refHz, 0xFFF);
        return out;
    }
    // SID: the shelves' sum that plays its rate, from the tone period.
    c.sid = true;
    const double want = kChipHz / (kSidClocksPerPeriod * w.sidHz);
    if (!w.tone) {
        // The square is closed: the tone period is free, so that the ratio alone gives the rate.
        const int d = std::clamp(int(std::lround(want)), 1, 0xFFF);
        int r = 2;
        while (r > 0 && (d << r) > 0xFFF) --r;
        primary(c, note, std::min(0xFFF, d << r), refHz, 0xFFF);
    } else {
        primary(c, note, w.tp, refHz, 0xFFF);
    }
    const SidFit f = fitSid(softwarePeriodOf(c, note, refHz), want);
    c.sidRatio = f.ratio;
    c.sidArpeggio = f.arp;
    c.sidPitch = f.pitch;
    out.sidOff = f.err > kNearCents;
    return out;
}

// Field-by-field equality of two cells (ArkosPsgCell has no operator==).
bool sameCell(const ArkosPsgCell& a, const ArkosPsgCell& b) {
    return a.link == b.link && a.volume == b.volume && a.noise == b.noise && a.primaryPeriod == b.primaryPeriod &&
           a.primaryArpeggioNoteInOctave == b.primaryArpeggioNoteInOctave &&
           a.primaryArpeggioOctave == b.primaryArpeggioOctave && a.primaryPitch == b.primaryPitch &&
           a.ratio == b.ratio && a.hardwareEnvelope == b.hardwareEnvelope && a.secondaryPeriod == b.secondaryPeriod &&
           a.secondaryArpeggioNoteInOctave == b.secondaryArpeggioNoteInOctave &&
           a.secondaryArpeggioOctave == b.secondaryArpeggioOctave && a.secondaryPitch == b.secondaryPitch &&
           a.retrig == b.retrig && a.sid == b.sid && a.sidRatio == b.sidRatio && a.sidArpeggio == b.sidArpeggio &&
           a.sidPitch == b.sidPitch && a.sidLowShelfVolume == b.sidLowShelfVolume &&
           a.sidBalancePercent == b.sidBalancePercent;
}
bool silentCell(const ArkosPsgCell& c) { return sameCell(c, ArkosPsgCell{}); }

// A byte string that is equal for two identical instruments, to write each one once (map key).
std::string keyOf(const ymio::ArkosInstrument& ins) {
    std::string k;
    auto put = [&](int v) { k.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(ins.loop.start);
    put(ins.loop.end);
    put(ins.loop.looping);
    if (ins.sample) {
        put(ins.sampleLoop.looping);
        put(ins.frequencyHz);
        k.append(ins.name);
        k.push_back('\0');
        k.append(ins.data.begin(), ins.data.end());
    }
    for (const ArkosPsgCell& c : ins.cells)
        for (const int v : {int(c.link), c.volume, c.noise, c.primaryPeriod, c.primaryArpeggioNoteInOctave,
                            c.primaryArpeggioOctave, c.primaryPitch, c.ratio, c.hardwareEnvelope, c.secondaryPeriod,
                            c.secondaryArpeggioNoteInOctave, c.secondaryArpeggioOctave, c.secondaryPitch, int(c.retrig),
                            int(c.sid), c.sidRatio, c.sidArpeggio, c.sidPitch})
            put(v);
    return k;
}

// The instrument that plays cells [from, to) (one per tick from the attack): ended where only silence follows,
// otherwise its repeating end held by a loop.
enum class Fit : uint8_t { Ok, Silent, TooLong };
Fit fitInstrument(const std::vector<ArkosPsgCell>& all, int from, int to, ymio::ArkosInstrument& ins) {
    const ArkosPsgCell* cells = all.data() + from;
    const int len = to - from;
    int n = len;
    while (n > 0 && silentCell(cells[n - 1])) --n;
    if (n == 0) return Fit::Silent;  // nothing heard: the caller cuts the channel
    ins = ymio::ArkosInstrument{};
    if (n < len) {
        // Silence follows: the instrument ends (Arkos Tracker then plays nothing on the channel).
        if (n > kCellsMax) return Fit::TooLong;
        ins.cells.assign(cells, cells + n);
        ins.loop = {0, n - 1, false};
        return Fit::Ok;
    }
    int bestLen = INT_MAX, bestLoop = 0;
    for (int p = 1; p <= std::min(n, kCellsMax); ++p) {
        // The end repeats every p ticks from tick s on.
        int last = -1;
        for (int i = n - 1; i >= p; --i)
            if (!sameCell(cells[i], cells[i - p])) {
                last = i;
                break;
            }
        const int s = last < 0 ? 0 : last - p + 1;
        if (s + p <= kCellsMax && s + p < bestLen) {
            bestLen = s + p;
            bestLoop = s;
        }
        if (bestLen <= p) break;  // no longer period can be shorter
    }
    if (bestLen == INT_MAX) return Fit::TooLong;
    ins.cells.assign(cells, cells + bestLen);
    ins.loop = {bestLoop, bestLen - 1, true};
    return Fit::Ok;
}

// How far two instruments sound apart over `ticks` ticks from their attack (the merge beyond 255 instruments).
const ArkosPsgCell& cellAt(const ymio::ArkosInstrument& ins, int t) {
    static const ArkosPsgCell kSilent{};
    if (ins.sample || ins.cells.empty()) return kSilent;
    const int n = int(ins.cells.size());
    if (t < n) return ins.cells[size_t(t)];
    if (!ins.loop.looping) return kSilent;
    const int len = ins.loop.end - ins.loop.start + 1;
    return ins.cells[size_t(ins.loop.start + (t - n) % std::max(1, len))];
}
// How differently two instruments play over their first `ticks` ticks (infinite between a sample and a PSG instrument
// or two different samples): used to merge the least played into the closest beyond 255.
double distance(const ymio::ArkosInstrument& a, const ymio::ArkosInstrument& b, int ticks) {
    if (a.sample != b.sample) return HUGE_VAL;
    if (a.sample) return a.data == b.data ? 0 : HUGE_VAL;
    double d = 0;
    for (int t = 0; t < ticks; ++t) {
        const ArkosPsgCell& x = cellAt(a, t);
        const ArkosPsgCell& y = cellAt(b, t);
        d += std::abs(x.volume - y.volume) + (x.link != y.link ? 16 : 0) + ((x.noise > 0) != (y.noise > 0) ? 8 : 0) +
             (x.sid != y.sid ? 8 : 0) +
             std::min(16, std::abs((x.primaryArpeggioNoteInOctave + 12 * x.primaryArpeggioOctave) -
                                   (y.primaryArpeggioNoteInOctave + 12 * y.primaryArpeggioOctave))) +
             std::min(8, std::abs(x.primaryPitch - y.primaryPitch)) + (x.primaryPeriod != y.primaryPeriod ? 8 : 0);
    }
    return d;
}

// ---- The song ----

struct Row {
    int frame = 0, entry = 0, step = 0;
    bool more = false;  // a step on several lines goes on
};

struct Start {
    int note = -1;  // MIDI note of the sequencer's attack; −1: none (the sound changes kind, or plays first here)
};

// A cell of a channel's line: a note and an instrument (0: cut), or nothing.
struct Line {
    int note = -1, instrument = -1;
};

}  // namespace

namespace {

// `caps`: the capture of each chip (one PSG each), the steps those of the first.
std::optional<ArkosExportResult> convert(const std::vector<SongCapture>& caps, const ParamValues& values,
                                         const NonParamState& x, const std::string& title,
                                         const std::atomic<bool>* cancel) {
    auto cancelled = [&] { return cancel && cancel->load(std::memory_order_relaxed); };
    ArkosExportResult res;
    const SongCapture& cap = caps.front();
    const int nPsg = int(caps.size());
    const int nCh = 3 * nPsg;  // channel c: channel c % 3 of PSG c / 3
    int frames = int(cap.frames.size());
    for (const SongCapture& k : caps) frames = std::min(frames, int(k.frames.size()));
    if (frames == 0 || cap.rowFrame.empty()) {
        res.error = "The Song plays nothing.";
        return res;
    }
    const double refHz = std::clamp(toGlobal(values, x.global).a4Hz, 20.0, 20000.0);

    // What each channel plays, and what Arkos Tracker has not.
    std::vector<std::vector<Want>> wants(static_cast<size_t>(nCh));
    int fmFrames = 0, syncFrames = 0;
    for (int c = 0; c < nCh; ++c) {
        wants[size_t(c)].resize(size_t(frames));
        for (int f = 0; f < frames; ++f) {
            const RegisterFrame& fr = caps[size_t(c / 3)].frames[size_t(f)];
            wants[size_t(c)][size_t(f)] = wantOf(fr, c % 3);
            const RegisterFrame::Effect& e = fr.fx[size_t(c % 3)];
            if (e.on && e.timer.running() && e.gen == Generator::Fm) ++fmFrames;
            if (e.on && e.timer.running() && e.gen == Generator::SyncBuzzer && !plainSyncBuzzer(fr.reg, e)) ++syncFrames;
        }
    }
    // Where a line has to start within a step: a digidrum that starts or ends (an instrument changes kind).
    std::vector<bool> trigger(size_t(frames), false);
    for (int c = 0; c < nCh; ++c)
        for (int f = 1; f < frames; ++f) {
            const Want& a = wants[size_t(c)][size_t(f - 1)];
            const Want& b = wants[size_t(c)][size_t(f)];
            const bool digiA = a.kind == Kind::Digi, digiB = b.kind == Kind::Digi;
            if ((digiB && (b.start || !digiA || a.slot != b.slot)) || (digiA && !digiB && b.kind == Kind::Psg))
                trigger[size_t(f)] = true;
        }
    // Lines: the steps played (the first from frame 0), a step on several lines where a sound starts within it and
    // where it is longer than kSpeedMax frames.
    std::vector<Row> rows;
    for (size_t r = 0; r < cap.rowFrame.size(); ++r) {
        const int f0 = r == 0 ? 0 : cap.rowFrame[r];
        const int f1 = r + 1 < cap.rowFrame.size() ? cap.rowFrame[r + 1] : frames;
        for (int f = f0, from = f0; f < f1; ++f)
            if (f == f0 || trigger[size_t(f)] || f - from == kSpeedMax) {
                rows.push_back({f, cap.rowEntry[r], cap.rowStep[r], f > f0});
                from = f;
            }
    }
    const int nRows = int(rows.size());
    auto rowFrame = [&](int r) { return r < nRows ? rows[size_t(r)].frame : frames; };
    auto rowOf = [&](int f) {
        const auto it = std::upper_bound(rows.begin(), rows.end(), f, [](int v, const Row& r) { return v < r.frame; });
        return std::max(0, int(it - rows.begin()) - 1);
    };

    // The rate of the PSG's sample player: the one most digidrum frames play (to the hertz).
    std::map<int, int> rates;
    for (int c = 0; c < nCh; ++c)
        for (const Want& w : wants[size_t(c)])
            if (w.kind == Kind::Digi) ++rates[int(std::lround(w.rate))];
    int samplePlayerHz = 8000;
    {
        int most = 0;
        for (const auto& [hz, n] : rates)
            if (n > most && hz >= 100 && hz <= 100'000) {
                most = n;
                samplePlayerHz = hz;
            }
    }
    auto digiNote = [&](double rate) {
        return std::clamp(72 + int(std::lround(12 * std::log2(rate / samplePlayerHz))), 0, ymio::kArkosMaxNote);
    };

    // Where an instrument starts on each channel: an attack of the sequencer (its note), a sound that changes kind.
    std::vector<std::map<int, Start>> starts(static_cast<size_t>(nCh));
    for (int c = 0; c < nCh; ++c) {
        for (const SongAttack& a : caps[size_t(c / 3)].attacks[size_t(c % 3)]) {
            if (a.frame >= frames) continue;
            Start& s = starts[size_t(c)][rowOf(a.frame)];
            if (s.note < 0) s.note = a.note;
        }
        const std::vector<Want>& w = wants[size_t(c)];
        for (int f = 0; f < frames; ++f) {
            const bool changes = f == 0 ? w[0].kind != Kind::Silent : trigger[size_t(f)] && rowFrame(rowOf(f)) == f &&
                                                                          (w[size_t(f)].kind == Kind::Digi ||
                                                                           w[size_t(f - 1)].kind == Kind::Digi);
            if (changes) starts[size_t(c)].try_emplace(rowOf(f));
        }
        // Frames heard before the first start play from the line where they are.
        for (int f = 0; f < frames; ++f)
            if (w[size_t(f)].kind != Kind::Silent) {
                if (starts[size_t(c)].empty() || rowFrame(starts[size_t(c)].begin()->first) > f)
                    starts[size_t(c)].try_emplace(rowOf(f));
                break;
            }
    }

    ArkosExport out;
    ymio::ArkosSong& song = out.song;
    song.formatVersion = 3;
    song.title = title;
    song.comment = "Exported by STYM2149";
    {
        ymio::ArkosInstrument empty;
        empty.name = "Empty";
        empty.speed = 255;
        empty.loop = {0, 0, true};
        empty.cells.push_back(ArkosPsgCell{});
        song.instruments.push_back(std::move(empty));
    }
    song.arpeggios.emplace_back();
    song.pitches.emplace_back();

    // Instruments, found as the lines are written; their weight (frames played) for the merge beyond 255.
    std::vector<ymio::ArkosInstrument> found;
    std::vector<long> weight;
    std::vector<int> track;  // the project's track that plays it first (its name)
    std::map<std::string, int> known;
    std::map<int, int> sampleOf;  // instrument of each Digidrum slot
    auto instrumentFor = [&](ymio::ArkosInstrument ins, long played, int fromTrack) {
        const std::string key = (ins.sample ? std::string("S") : std::string("P")) + keyOf(ins);
        auto it = known.find(key);
        if (it == known.end()) {
            it = known.emplace(key, int(found.size())).first;
            found.push_back(std::move(ins));
            weight.push_back(0);
            track.push_back(fromTrack);
        }
        weight[size_t(it->second)] += played;
        return it->second;
    };
    // The track of each channel at a frame, from the sequencer's attacks.
    std::vector<std::vector<std::pair<int, int>>> trackAt(static_cast<size_t>(nCh));  // (frame, track)
    for (int c = 0; c < nCh; ++c)
        for (const SongAttack& a : caps[size_t(c / 3)].attacks[size_t(c % 3)])
            trackAt[size_t(c)].push_back({a.frame, a.track});
    auto trackOf = [&](int c, int f) {
        int t = -1;
        for (const auto& [af, tr] : trackAt[size_t(c)]) {
            if (af > f) break;
            t = tr;
        }
        return t;
    };

    std::vector<std::vector<Line>> lines(static_cast<size_t>(nCh));
    std::vector<std::vector<int>> lineFound(static_cast<size_t>(nCh));  // index in `found` of each line's instrument (−1: none, −2: cut)
    int notes = 0, sidOff = 0, digiOff = 0;
    for (int c = 0; c < nCh; ++c) {
        const std::vector<Want>& w = wants[size_t(c)];
        lines[size_t(c)].assign(size_t(nRows), Line{});
        lineFound[size_t(c)].assign(size_t(nRows), -1);
        bool sounding = false;
        int note = -1;  // Arkos note in force on the channel
        for (auto it = starts[size_t(c)].begin(); it != starts[size_t(c)].end(); ++it) {
            if (cancelled()) return std::nullopt;
            const int r0 = it->first;
            const auto next = std::next(it);
            const int r1 = next != starts[size_t(c)].end() ? next->first : nRows;
            const int fa = rowFrame(r0), fb = rowFrame(r1);
            if (it->second.note >= 0) {
                note = std::clamp(it->second.note - 12, 0, ymio::kArkosMaxNote);
                ++notes;
            }
            const bool heard = std::any_of(w.begin() + fa, w.begin() + fb, [](const Want& v) {
                return v.kind != Kind::Silent;
            });
            if (!heard) {
                // An attack that plays nothing: the channel is cut.
                if (sounding) lineFound[size_t(c)][size_t(r0)] = -2;
                sounding = false;
                continue;
            }
            sounding = true;
            if (note < 0) {
                // No attack yet: the note nearest to the first tone heard.
                note = 48;
                for (int f = fa; f < fb; ++f)
                    if (w[size_t(f)].kind == Kind::Psg && w[size_t(f)].tone) {
                        note = std::clamp(note + relative(note, w[size_t(f)].tp, refHz, 0xFFF).arp, 0,
                                          ymio::kArkosMaxNote);
                        break;
                    }
            }
            const int fromTrack = trackOf(c, fa);
            if (w[size_t(fa)].kind == Kind::Digi) {
                // A digidrum: the sample instrument of its slot, the note of its rate.
                const Want& d = w[size_t(fa)];
                const int slot = d.slot;
                auto s = sampleOf.find(slot);
                if (s == sampleOf.end()) {
                    ymio::ArkosInstrument ins;
                    ins.sample = true;
                    const DigidrumSlotState& st = x.digiSlots[size_t(std::clamp(slot, 0, ymengine::kDigidrumSlotsMax - 1))];
                    const auto& levels = x.digidrums[size_t(std::clamp(slot, 0, ymengine::kDigidrumSlotsMax - 1))];
                    ins.name = !st.name.empty() ? st.name : "Digidrum " + std::to_string(slot + 1);
                    const size_t end = st.play.end ? std::min<size_t>(st.play.end, levels.size()) : levels.size();
                    const size_t begin = std::min<size_t>(st.play.start, end);
                    std::vector<int8_t> src;
                    if (st.source.size() == levels.size())
                        src.assign(st.source.begin() + begin, st.source.begin() + end);
                    else
                        src = digidrumSourceOfLevels(std::span<const uint8_t>(levels.data() + begin, end - begin));
                    for (const int8_t v : src) ins.data.push_back(uint8_t(int(v) + 128));
                    if (ins.data.empty()) ins.data.push_back(128);
                    ins.sampleLoop = {0, int(ins.data.size()) - 1, st.play.loop};
                    ins.frequencyHz = std::clamp(int(std::lround(st.play.rateHz)), 100, 100'000);
                    ins.digiNote = digiNote(st.play.rateHz);
                    s = sampleOf.emplace(slot, instrumentFor(std::move(ins), 0, fromTrack)).first;
                }
                weight[size_t(s->second)] += fb - fa;
                const int n = digiNote(d.rate);
                digiOff += cents(ymio::arkosSampleRate(samplePlayerHz, refHz, n), d.rate) > kNearCents;
                lines[size_t(c)][size_t(r0)] = {n, -1};
                lineFound[size_t(c)][size_t(r0)] = s->second;
                continue;
            }
            // PSG instruments, as many as the cells need (the note written again with the next one).
            std::vector<ArkosPsgCell> cells;
            cells.reserve(size_t(fb - fa));
            for (int k = fa; k < fb; ++k) {
                const CellOut o = cellOf(w[size_t(k)], note, refHz);
                cells.push_back(o.cell);
                sidOff += o.sidOff;
            }
            int row = r0;
            while (row < r1) {
                if (cancelled()) return std::nullopt;
                const int f = rowFrame(row) - fa;
                ymio::ArkosInstrument ins;
                int to = r1;
                Fit fit = fitInstrument(cells, f, rowFrame(r1) - fa, ins);
                if (fit == Fit::TooLong) {
                    // The furthest line that one instrument reaches (a line, kSpeedMax frames at most, always fits).
                    int lo = row + 1, hi = r1 - 1;
                    while (lo < hi) {
                        const int mid = lo + (hi - lo + 1) / 2;
                        ymio::ArkosInstrument b;
                        if (fitInstrument(cells, f, rowFrame(mid) - fa, b) != Fit::TooLong) lo = mid;
                        else hi = mid - 1;
                    }
                    to = lo;
                    fit = fitInstrument(cells, f, rowFrame(to) - fa, ins);
                }
                if (fit == Fit::Ok) {
                    const int id = instrumentFor(std::move(ins), rowFrame(to) - rowFrame(row), fromTrack);
                    lines[size_t(c)][size_t(row)] = {note, -1};
                    lineFound[size_t(c)][size_t(row)] = id;
                } else if (row > r0) {
                    lineFound[size_t(c)][size_t(row)] = -2;  // silent from here: the channel is cut
                }
                row = to;
            }
        }
    }
    if (cancelled()) return std::nullopt;

    // Numbers: the instruments in the order they first play; beyond 255, the least played take the closest kept one.
    const int nFound = int(found.size());
    std::vector<int> into(static_cast<size_t>(nFound));
    for (int i = 0; i < nFound; ++i) into[size_t(i)] = i;
    int merged = 0;
    if (nFound > kInstrumentsMax) {
        std::vector<int> order(static_cast<size_t>(nFound));
        for (int i = 0; i < nFound; ++i) order[size_t(i)] = i;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return weight[size_t(a)] > weight[size_t(b)]; });
        std::vector<int> kept(order.begin(), order.begin() + kInstrumentsMax);
        for (size_t k = kInstrumentsMax; k < order.size(); ++k) {
            if (cancelled()) return std::nullopt;
            const int i = order[k];
            const int ticks = std::clamp(int(found[size_t(i)].cells.size()), 16, kCellsMax);
            int best = kept.front();
            double d = HUGE_VAL;
            for (const int j : kept) {
                const double dj = distance(found[size_t(i)], found[size_t(j)], ticks);
                if (dj < d) {
                    d = dj;
                    best = j;
                }
            }
            into[size_t(i)] = best;
        }
    }
    std::vector<int> number(static_cast<size_t>(nFound), 0);
    {
        // The first line where each one plays.
        std::vector<int> firstLine(static_cast<size_t>(nFound), INT_MAX);
        for (int c = 0; c < nCh; ++c)
            for (int r = 0; r < nRows; ++r) {
                const int id = lineFound[size_t(c)][size_t(r)];
                if (id >= 0) firstLine[size_t(into[size_t(id)])] = std::min(firstLine[size_t(into[size_t(id)])], r);
            }
        std::vector<int> keptIds;
        for (int i = 0; i < nFound; ++i)
            if (into[size_t(i)] == i) keptIds.push_back(i);
        std::stable_sort(keptIds.begin(), keptIds.end(),
                         [&](int a, int b) { return firstLine[size_t(a)] < firstLine[size_t(b)]; });
        std::map<int, int> perTrack;
        for (size_t k = 0; k < keptIds.size(); ++k) {
            const int id = keptIds[k];
            number[size_t(id)] = int(k) + 1;
            ymio::ArkosInstrument ins = found[size_t(id)];
            if (!ins.sample) {
                const int t = track[size_t(id)];
                const std::string base = t >= 0 && t < kTracks && !x.trackNames[size_t(t)].empty()
                                             ? x.trackNames[size_t(t)]
                                             : t >= 0 ? "Track " + std::to_string(t + 1) : std::string("Sound");
                const int n = ++perTrack[t];
                ins.name = base + " " + (n < 10 ? "0" : "") + std::to_string(n);
            } else {
                ++out.samples;
            }
            song.instruments.push_back(std::move(ins));
        }
        for (int i = 0; i < nFound; ++i) number[size_t(i)] = number[size_t(into[size_t(i)])];
        out.instruments = int(keptIds.size());
    }
    for (int c = 0; c < nCh; ++c)
        for (int r = 0; r < nRows; ++r) {
            const int id = lineFound[size_t(c)][size_t(r)];
            if (id >= 0 && into[size_t(id)] != id) ++merged;
            Line& l = lines[size_t(c)][size_t(r)];
            if (id == -2) l = {kRstNote, 0};
            else if (id >= 0) l.instrument = number[size_t(id)];
        }

    // The subsong.
    ymio::ArkosSubsong sub;
    sub.title = "Main";
    sub.replayHz = cap.hz;
    sub.digiChannel = 0;
    ymio::ArkosPsg psg;
    psg.type = ymio::ArkosPsgType::Ym;
    psg.frequencyHz = kChipHz;
    psg.referenceHz = float(refHz);
    psg.samplePlayerHz = samplePlayerHz;
    sub.psgs.assign(size_t(nPsg), psg);
    sub.sid = {true, -1, 1, 0xFFF};  // the Atari ST profile (SidPlayerProfile atariSt)
    sub.tracks.emplace_back();       // track 0: empty
    sub.speedTracks.emplace_back();  // speed track 0: empty
    std::map<std::vector<std::pair<int, int>>, int> trackIds;
    trackIds[{}] = 0;
    std::map<std::vector<int>, int> speedIds;
    speedIds[{}] = 0;
    std::map<std::vector<int>, int> patternIds;
    const bool loop = x.global.loop;
    const int restartEntry = x.seq.song.restartIndex();
    const bool loops =
        loop && std::any_of(rows.begin(), rows.end(), [&](const Row& r) { return r.entry == restartEntry; });
    int repeat = -1;
    auto lineSpeed = [&](int r) { return std::clamp(rowFrame(r + 1) - rowFrame(r), 1, kSpeedMax); };
    sub.initialSpeed = lineSpeed(0);
    int speed = sub.initialSpeed;  // the player's speed as the lines go
    for (int r0 = 0; r0 < nRows;) {
        int r1 = r0 + 1;
        while (r1 < nRows && r1 - r0 < kHeight && rows[size_t(r1)].entry == rows[size_t(r0)].entry &&
               (rows[size_t(r1)].step != 0 || rows[size_t(r1)].more))
            ++r1;
        const int position = int(sub.positions.size());
        if (loops && repeat < 0 && rows[size_t(r0)].entry == restartEntry) repeat = position;
        std::vector<int> pat(size_t(nCh + 1), 0);  // the tracks, then the speed track
        for (int c = 0; c < nCh; ++c) {
            std::vector<std::pair<int, int>> key;
            for (int r = r0; r < r1; ++r) {
                const Line& l = lines[size_t(c)][size_t(r)];
                if (l.note >= 0) key.push_back({r - r0, l.note << 16 | (l.instrument & 0xFFFF)});
            }
            auto t = trackIds.find(key);
            if (t == trackIds.end()) {
                t = trackIds.emplace(key, int(sub.tracks.size())).first;
                ymio::ArkosTrack& tr = sub.tracks.emplace_back();
                tr.cells.resize(size_t(r1 - r0));
                for (int r = r0; r < r1; ++r) {
                    const Line& l = lines[size_t(c)][size_t(r)];
                    if (l.note < 0) continue;
                    tr.cells[size_t(r - r0)].note = l.note;
                    tr.cells[size_t(r - r0)].instrument = l.instrument;
                }
            }
            pat[size_t(c)] = t->second;
        }
        // The speed where it changes, and on the first line of the song and of the loop position.
        std::vector<int> sp(size_t(r1 - r0), 0);
        bool anySpeed = false;
        for (int r = r0; r < r1; ++r) {
            const int s = lineSpeed(r);
            const bool atLoop = r == r0 && loops && position == repeat;
            if (s != speed || atLoop) {
                sp[size_t(r - r0)] = s;
                anySpeed = true;
                speed = s;
            }
        }
        if (!anySpeed) sp.clear();
        while (!sp.empty() && sp.back() == 0) sp.pop_back();
        auto st = speedIds.find(sp);
        if (st == speedIds.end()) {
            st = speedIds.emplace(sp, int(sub.speedTracks.size())).first;
            ymio::ArkosSpecialTrack& t = sub.speedTracks.emplace_back();
            for (const int v : sp) t.values.push_back(uint8_t(v));
        }
        pat[size_t(nCh)] = st->second;
        auto p = patternIds.find(pat);
        if (p == patternIds.end()) {
            p = patternIds.emplace(pat, int(sub.patterns.size())).first;
            ymio::ArkosPattern& ap = sub.patterns.emplace_back();
            ap.tracks.assign(pat.begin(), pat.begin() + nCh);
            ap.speedTrack = pat[size_t(nCh)];
            ap.eventTrack = 0;
        }
        ymio::ArkosPosition& pos = sub.positions.emplace_back();
        pos.pattern = p->second;
        pos.height = r1 - r0;
        r0 = r1;
    }
    if (loops && repeat < 0) repeat = 0;
    if (!loops) {
        // The end: a position of one line that cuts every channel, played again and again.
        std::vector<std::pair<int, int>> key{{0, kRstNote << 16}};
        auto t = trackIds.find(key);
        if (t == trackIds.end()) {
            t = trackIds.emplace(key, int(sub.tracks.size())).first;
            ymio::ArkosTrack& tr = sub.tracks.emplace_back();
            tr.cells.resize(1);
            tr.cells[0].note = kRstNote;
            tr.cells[0].instrument = 0;
        }
        ymio::ArkosPattern& ap = sub.patterns.emplace_back();
        ap.tracks.assign(size_t(nCh), t->second);
        ap.speedTrack = 0;
        ap.eventTrack = 0;
        ymio::ArkosPosition& pos = sub.positions.emplace_back();
        pos.pattern = int(sub.patterns.size()) - 1;
        pos.height = 1;
        repeat = int(sub.positions.size()) - 1;
    }
    sub.loopStart = repeat;
    sub.end = int(sub.positions.size()) - 1;
    song.subsongs.push_back(std::move(sub));
    const ymio::ArkosSubsong& s = song.subsongs.front();
    out.loops = loops;
    out.frameHz = cap.hz;
    out.seconds = double(frames) / cap.hz;
    out.notes = notes;
    out.positions = int(s.positions.size());
    out.patterns = int(s.patterns.size());
    out.tracks = int(s.tracks.size());

    // What our port of the player plays, frame by frame, against the Song.
    int otherwise = 0;
    {
        // The sample instrument of each slot, by number.
        std::map<int, int> slotOfNumber;
        for (const auto& [slot, id] : sampleOf) slotOfNumber[number[size_t(id)]] = slot;
        ymio::ArkosPlayer player(song, 0);
        std::vector<uint8_t> lastShape(static_cast<size_t>(nPsg), 0xFF);
        std::vector<bool> restartOf(static_cast<size_t>(nPsg));
        for (int f = 0; f < frames; ++f) {
            if (cancelled()) return std::nullopt;
            const ymio::ArkosTick k = player.tick();
            for (int p = 0; p < nPsg; ++p) {
                const auto& g = k.psgs[size_t(p)].reg;
                bool envelope = false;
                for (int c = 0; c < 3; ++c) envelope = envelope || g[size_t(8 + c)] == 16;
                restartOf[size_t(p)] = envelope && (k.psgs[size_t(p)].retrig || g[13] != lastShape[size_t(p)]);
                if (envelope) lastShape[size_t(p)] = g[13];
            }
            bool same = true;
            for (int cc = 0; cc < nCh && same; ++cc) {
                const auto& g = k.psgs[size_t(cc / 3)].reg;
                const bool restart = restartOf[size_t(cc / 3)];
                const int c = cc % 3;
                const Want& a = wants[size_t(cc)][size_t(f)];
                const ymio::ArkosChannelTick& ch = k.ch[size_t(cc)];
                if (a.kind == Kind::Digi) {
                    const auto it = slotOfNumber.find(ch.sample.instrument);
                    same = it != slotOfNumber.end() && it->second == a.slot;
                    continue;
                }
                if (ch.sample.instrument >= 0 && a.kind == Kind::Silent) continue;
                const bool tone = !(g[7] >> c & 1), noise = !(g[7] >> (3 + c) & 1);
                const int amp = g[size_t(8 + c)];
                const bool env = amp == 16;
                const int vol = env ? 0 : amp & 15;
                const bool heard = env || (vol > 0 && (tone || noise || ch.sid));
                if (a.kind == Kind::Silent || !heard) {
                    same = (a.kind == Kind::Silent) == !heard;
                    continue;
                }
                if (a.env != env || a.tone != tone || a.noise != noise || a.sid != ch.sid) {
                    same = false;
                    continue;
                }
                if (!env && a.vol != vol) same = false;
                if (tone && a.tp != std::max(1, g[size_t(2 * c)] | (g[size_t(2 * c + 1)] & 15) << 8)) same = false;
                if (noise && a.np != std::max(1, g[6] & 31)) same = false;
                if (env && (a.ep != std::max(1, g[11] | g[12] << 8) || a.shape != (g[13] & 15) || a.restart != restart))
                    same = false;
                if (a.sid && ch.sidHigh + ch.sidLow > 0 &&
                    cents(kChipHz / (kSidClocksPerPeriod * (ch.sidHigh + ch.sidLow)), a.sidHz) > kNearCents)
                    same = false;
            }
            otherwise += same ? 0 : 1;
        }
    }

    auto& n = out.remarks;
    if (otherwise)
        n.push_back("Frames that Arkos Tracker plays otherwise: " + std::to_string(otherwise) + " of " +
                    std::to_string(frames) + ".");
    if (merged)
        n.push_back("Notes played with the closest of the 255 instruments: " + std::to_string(merged) + ".");
    if (sidOff)
        n.push_back("SID frames beyond the reach of Arkos Tracker's SID (ratio, arpeggio, pitch): " +
                    std::to_string(sidOff) + ".");
    if (digiOff)
        n.push_back("Digidrum hits played at the nearest semitone of the sample player: " + std::to_string(digiOff) +
                    ".");
    if (fmFrames)
        n.push_back("FM Voice frames played as the note alone (Arkos Tracker has no FM): " + std::to_string(fmFrames) +
                    ".");
    if (syncFrames)
        n.push_back("Sync Buzzer frames played as the envelope alone (Arkos Tracker has no timer on the envelope): " +
                    std::to_string(syncFrames) + ".");
    if (cap.truncated) n.push_back("The song was longer than one hour and has been cut.");
    const auto tone = std::count_if(cap.frames.begin(), cap.frames.end(),
                                    [](const RegisterFrame& f) { return f.bass != 0 || f.treble != 0; });
    if (tone)
        n.push_back("STE bass and treble left out (Arkos Tracker has no command for them): " + std::to_string(tone) +
                    " frames.");
    const auto lmc = std::count_if(cap.frames.begin(), cap.frames.end(),
                                   [](const RegisterFrame& f) { return !f.lmcDefault(); });
    if (lmc)  // frames where the STE's LMC1992 volumes are not at rest
        n.push_back("STE volumes and mix left out (Arkos Tracker has no command for them): " + std::to_string(lmc) +
                    " frames.");
    if (cap.dma) n.push_back("STE DMA sound left out.");
    res.value = std::move(out);
    return res;
}

}  // namespace

namespace {

// Group g of the studio modes (tracks 4g to 4g + 3) as a project in Authentic 3ch: its tracks moved to tracks 1 to 4
// (the chip's three channels and the Digidrum track), with their parameters, settings, names and steps; the other
// tracks off and empty.
void groupProject(const ParamValues& values, const NonParamState& extras, int g, ParamValues& v, NonParamState& s) {
    v = values;
    s = extras;
    v[size_t(paramIndex(Global::VoiceMode))] = float(int(ymengine::VoiceMode::Authentic3));
    for (int t = 0; t < kTracks; ++t) {
        const int from = 4 * g + t;
        const bool in = t < 4 && from < kTracks;
        for (int f = 0; f < kTrackParams; ++f)
            v[size_t(paramIndex(t, Track(f)))] = in ? values[size_t(paramIndex(from, Track(f)))]
                                                    : values[size_t(paramIndex(t, Track(f)))];
        if (!in) v[size_t(paramIndex(t, Track::On))] = 0;
        s.tracks[size_t(t)] = in ? extras.tracks[size_t(from)] : ymengine::TrackParams{};
        s.trackNames[size_t(t)] = in ? extras.trackNames[size_t(from)] : std::string();
        s.trackInstruments[size_t(t)] = in ? extras.trackInstruments[size_t(from)] : 0;
        s.seq.tracks[size_t(t)] = in ? extras.seq.tracks[size_t(from)] : ymseq::TrackSeq{};
        for (size_t p = 0; p < s.seq.patterns.size(); ++p)
            s.seq.patterns[p].lanes[size_t(t)] = in ? extras.seq.patterns[p].lanes[size_t(from)] : nullptr;
    }
}

// Whether a capture plays anything on its three channels.
bool heardIn(const SongCapture& cap) {
    for (const RegisterFrame& f : cap.frames)
        for (int c = 0; c < 3; ++c)
            if (wantOf(f, c).kind != Kind::Silent) return true;
    return false;
}

}  // namespace

std::optional<ArkosExportResult> exportArkos(const ParamValues& values, const NonParamState& extras,
                                             const std::string& title, const std::atomic<bool>* cancel) {
    const ymengine::VoiceMode mode = voiceMode(values);
    if (extras.seq.song.entries.empty()) return ArkosExportResult{std::nullopt, "The Song is empty."};
    std::vector<SongCapture> caps;
    std::vector<std::string> remarks;
    if (!ymengine::studioMode(mode)) {
        // One PSG per chip of the Authentic mode, 1 to 16: the same render, captured once per chip. The PSGs
        // of the file play at the clock of the first machine.
        kChipHz = int(std::lround(machineClock(values, 0).hz()));
        for (int chip = 0; chip < ymengine::chipsOf(mode); ++chip) {
            std::optional<SongCapture> cap = captureSong(values, extras, cancel, chip);
            if (!cap) return std::nullopt;
            // A machine on another clock: its periods brought to the clock the PSGs of the file play at.
            if (const double hz = machineClock(values, chip).hz(); std::abs(hz - kChipHz) >= 0.5) {
                for (ymengine::RegisterFrame& f : cap->frames) f.reg = reclocked(f.reg, hz);
                remarks.push_back("PSG " + std::to_string(chip + 1) + ": periods rescaled to PSG 1's clock.");
            }
            caps.push_back(std::move(*cap));
        }
    } else {
        // 16 to 64 ch: one PSG per group of four tracks played as Authentic 3ch (Indus, 08/11/2026 12:36), the
        // groups that play nothing left out (the first one kept when none plays, for the steps).
        const int groups = (trackCount(values) + 3) / 4;
        std::vector<int> otherwise;
        std::optional<SongCapture> first;
        ParamValues v;
        auto s = std::make_unique<NonParamState>();
        for (int g = 0; g < groups; ++g) {
            groupProject(values, extras, g, v, *s);
            kChipHz = int(std::lround(chipClock(v).hz()));  // Authentic 3ch: the Atari clock of the Computer
            std::optional<SongCapture> cap = captureSong(v, *s, cancel);
            if (!cap) return std::nullopt;
            if (!heardIn(*cap)) {
                if (g == 0) first = std::move(cap);
                continue;
            }
            for (auto& a : cap->attacks)
                for (SongAttack& x : a)
                    if (x.track >= 0) x.track += 4 * g;
            for (int t = 0; t < 4 && 4 * g + t < kTracks; ++t)
                if (values[size_t(paramIndex(4 * g + t, Track::On))] >= 0.5f &&
                    effectiveGenerator(v, t) != effectiveGenerator(values, 4 * g + t))
                    otherwise.push_back(4 * g + t + 1);
            caps.push_back(std::move(*cap));
        }
        if (caps.empty() && first) caps.push_back(std::move(*first));
        remarks.push_back("Tracks played four by four as Authentic 3ch, one PSG each (the fourth as the Digidrum "
                          "track): panning, Track FX and chords left out.");
        if (!otherwise.empty()) {
            std::string l;
            for (const int t : otherwise) l += (l.empty() ? "" : ", ") + std::to_string(t);
            remarks.push_back("Tracks whose generator Authentic 3ch plays otherwise: " + l + ".");
        }
    }
    std::optional<ArkosExportResult> r = convert(caps, values, extras, title, cancel);
    if (r && r->value) r->value->remarks.insert(r->value->remarks.begin(), remarks.begin(), remarks.end());
    return r;
}

std::vector<std::string> arkosExportMessage(const ArkosExport& x, const std::string& fileName) {
    std::vector<std::string> lines = {"Arkos Tracker song exported", "", fileName};
    lines.push_back(count(x.positions, "position", "positions") + ", " + count(x.patterns, "pattern", "patterns") +
                    ", " + count(x.instruments, "instrument", "instruments") +
                    (x.samples ? " (" + count(x.samples, "sample", "samples") + ")" : std::string()) + ".");
    const std::string end = x.loops && !x.song.subsongs.empty()
                                ? "loops at position " + std::to_string(x.song.subsongs.front().loopStart + 1)
                                : std::string("plays once");
    lines.push_back(std::to_string(x.frameHz) + " Hz, " + end + ".");
    if (!x.remarks.empty()) {
        lines.push_back("");
        lines.push_back("Not as heard:");
        for (const std::string& r : x.remarks) lines.push_back("• " + r);
    }
    return lines;
}

}  // namespace stym::plugin
