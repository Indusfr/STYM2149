// STYM2149 — ymio: writing the .SYR module of STYMREPL
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. The .SYR format and STYMREPL are under the MIT licence.
//
// The engine's settings and Songs turned into the module that ReplayModel and the 68000 routine play: the order
// lists unrolled, the steps of each track as a stream, the sounds with their tables, and the tables of pitch and
// volume computed here with the engine's own formulas, so that the routine only adds, shifts and multiplies.
#include "ymio/Syr.h"

#include "ymio/ReplayModel.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

#include "ymcore/Ym2149.h"
#include "ymengine/Engine.h"
#include "ymengine/Mfp68901.h"
#include "ymengine/Pitch.h"

namespace stym::ymio {

using namespace ymengine;

// Adds to the count of a line of the report, or adds the line, keeping the order in which lines first appear.
void SyrReport::add(const std::string& what, int count) {
    for (size_t i = 0; i < lines.size(); ++i)
        if (lines[i] == what) {
            counts[i] += count;
            return;
        }
    lines.push_back(what);
    counts.push_back(count);
}

namespace {

// Rounds as JavaScript's Math.round does: halves go up, also below zero (-2.5 gives -2), unlike std::round.
double jsRound(double x) noexcept { return std::floor(x + 0.5); }

// The bytes of the module, big-endian as the 68000 reads them; put16 patches a word written earlier, even() pads to
// an even address.
struct Out {
    std::vector<uint8_t> b;
    void u8(int v) { b.push_back(uint8_t(v)); }
    void u16(int v) {
        b.push_back(uint8_t((v >> 8) & 0xff));
        b.push_back(uint8_t(v & 0xff));
    }
    void u32(uint32_t v) {
        u16(int(v >> 16));
        u16(int(v & 0xffff));
    }
    void put16(size_t at, int v) {
        b[at] = uint8_t((v >> 8) & 0xff);
        b[at + 1] = uint8_t(v & 0xff);
    }
    size_t here() const { return b.size(); }
    void even() {
        if (b.size() & 1) b.push_back(0);
    }
};

// The engine's attenuated(): the 4-bit volume nearest, in decibels, to `vol` at `level`.
int attenuatedVol(int vol, double level) {
    vol = std::clamp(vol, 0, 15);
    if (level >= 1) return vol;
    if (level <= 0 || vol == 0) return 0;
    const double top = ymcore::tables::kMixTable[31];
    auto tab1 = [&](int i) { return ymcore::tables::kMixTable[i] / top; };
    const double want = std::log(tab1(2 * vol + 1) * level);
    int best = 0;
    double err = HUGE_VAL;
    for (int k = 1; k <= vol; ++k)
        if (const double e = std::fabs(std::log(tab1(2 * k + 1)) - want); e < err) {
            err = e;
            best = k;
        }
    return best;
}

uint64_t mulDivCeil(uint64_t a, uint64_t b, uint64_t c) {  // a × b fits in 64 bits here (ticks × 2 000 000)
    return (a * b + c - 1) / c;
}

// Chip ADSR of a sound, tick by tick from the attack (the engine's enterStage, adsrAt and stageEvent at the chip
// clock `clk`): the level at each VBL frame of the voice, in 1/32768, up to the frame that reaches the sustain.
// `jump`: with no decay, where the attack's top falls between the last two frames (the share of the frame, in
// 1/65536, from which the level is the sustain's) and the attack's rise per frame (in 1/32768); {0, 0} otherwise
// (bug review 26/11/2026, a release there starts from the attack's level, not from a line to the sustain).
std::vector<uint16_t> adsrLevels(const TrackPatch& p, uint32_t vblMilli, ymcore::MasterClock clk, bool& capped,
                                 std::array<uint16_t, 2>& jump) {
    const double hz = clk.hz();
    const double atk = std::max(0.0, p.attackMs) / 1000 * hz, dcy = std::max(0.0, p.decayMs) / 1000 * hz;
    const double sus = std::clamp(p.sustainPct, 0.0, 100.0) / 100;
    constexpr uint64_t kNever = ~uint64_t(0);
    int stage = 0;
    double aRef = 0, aSlope = 0;
    uint64_t aT = 0, stageEnd = kNever;
    auto ceilCycles = [](double x) { return x <= 0 ? uint64_t(0) : uint64_t(std::ceil(x)); };
    auto enter = [&](int s, double a, uint64_t c) {
        for (;;) {
            stage = s;
            aRef = a;
            aT = c;
            aSlope = 0;
            stageEnd = kNever;
            if (s == 1) {
                if (a >= 1 || atk <= 0) {
                    s = 2;
                    a = 1;
                    continue;
                }
                aSlope = 1 / atk;
                stageEnd = c + ceilCycles((1 - a) * atk);
                return;
            }
            if (s == 2) {
                if (dcy <= 0 || a <= sus) {
                    s = 3;
                    a = sus;
                    continue;
                }
                aSlope = -(1 - sus) / dcy;
                stageEnd = c + ceilCycles((a - sus) * dcy / (1 - sus));
                return;
            }
            return;
        }
    };
    auto at = [&](uint64_t c) {
        if (stage == 0 || stage == 3) return aRef;
        double a = aRef + aSlope * double(c - aT);
        if (stage == 1) a = std::min(a, 1.0);
        else a = std::max(a, sus);
        return a;
    };
    enter(1, atk > 0 ? 0 : 1, 0);
    std::vector<uint16_t> out;
    jump = {0, 0};
    constexpr size_t kMax = 4096;
    uint64_t prev = 0;
    for (uint64_t m = 0;; ++m) {
        const uint64_t c = mulDivCeil(m * 1000, clk.num, uint64_t(clk.den) * std::max<uint32_t>(1, vblMilli));
        // A stage that ends before the frame changes first; at the frame's own cycle, the frame comes first.
        while (stageEnd != kNever && stageEnd < c) {
            if (stage == 1 && dcy <= 0 && sus < 1 && m > 0 && c > prev) {
                const double f = double(c - prev);
                jump[0] = uint16_t(std::clamp(std::ceil(double(stageEnd - prev) * 65536 / f), 1.0, 65535.0));
                jump[1] = uint16_t(std::clamp(std::round(32768 * f / atk), 1.0, 65535.0));
            }
            if (stage == 1) enter(2, 1, stageEnd);
            else if (stage == 2) enter(3, sus, stageEnd);
            else stageEnd = kNever;
        }
        // Rounded up: a level whose volume falls half-way (0.9 × 15) plays the engine's rounding up.
        out.push_back(uint16_t(std::clamp(std::ceil(at(c) * 32768 - 1e-9), 0.0, 32768.0)));
        prev = c;
        if (stage == 3 || out.size() >= kMax) {
            capped = stage != 3;
            if (capped) jump = {0, 0};
            break;
        }
    }
    return out;
}

struct Writer {
    const SyrSource& src;
    SyrReport& rep;
    Out o;
    std::string error;
    GlobalParams g0;  // settings of the first Song (voice mode, tick, machine)
    double vblHz = 50;
    uint32_t vblMilli = 50000;
    uint16_t trackMask = 0;

    // Sounds: each distinct TrackPatch once.
    std::vector<TrackPatch> sounds;
    std::array<int, kSyrTracks> trackSound{};
    std::array<int, kSyrTracks> ownLen{};  // own length of the channel tracks (polymetry), 0: the pattern's
    // Their own division (polymetry 2): a step of the track lasts divP / divQ steps of the Song (0: the Song's).
    std::array<int, kSyrTracks> divP{}, divQ{};
    // Streams by (track, lane): the engine resets the switches of a track when its lane changes (laneSwitches), so a
    // stream stands for one lane, never for another lane of the same content.
    std::map<std::tuple<int, const SeqLane*, int, int>, size_t> streams;  // (its length in steps, its incoming VOL)
    // VOL: the level a note held over from the pattern played before comes into each pattern with, per
    // track, as the Song plays its patterns (walkVolIn).
    using VolIn = std::array<uint8_t, kTracks>;
    std::map<std::pair<const SeqData*, int>, VolIn> volIn;
    int noteLo = 127, noteHi = 0;  // the notes of the streams
    int fineLo = 0, fineHi = 0;    // their Fxx, in 1/256 semitone
    int keyLo = 65535, keyHi = 0;  // the timer pitches the sounds may ask for
    // Digidrum hits: each distinct one once (the sample's slot, its timer, its tone period), and their streams by
    // lane, or by pattern when a melodic track of the pattern holds an Hxx.
    struct Drum {
        int slot = 0;
        uint16_t setting = 0, tone = 0;
        uint32_t start = 0, length = 0, life = 0;
        int channel = 3;
    };
    std::vector<Drum> drums;
    std::map<std::tuple<int, int, int>, int> drumIndex;
    std::map<const void*, size_t> drumStreams;

    Writer(const SyrSource& s, SyrReport& r) : src(s), rep(r) {}
    // The chip clock of the target machine: the STE's or the ST (PAL)'s, as the engine plays them.
    ymcore::MasterClock clk() const noexcept {
        return (g0.ste & 1) ? ymcore::clocks::kAtariSte : ymcore::clocks::kAtariStfPal;
    }

    const TrackPatch& trackPatch(int t) const { return src.tracks[size_t(t)].patch; }
    const TrackPatch* insPatch(int ins) const {
        if (ins <= 0 || ins > kInstruments || !src.instruments) return nullptr;
        const Instrument& x = (*src.instruments)[size_t(ins - 1)];
        return x.used ? &x.patch : nullptr;
    }
    // A sound and the track arpeggio its notes play with (off: none, the DMA and Digidrum sounds).
    std::vector<TrackArp> soundArps;
    int soundOf(const TrackPatch& p, const TrackArp* arp = nullptr) {
        const TrackArp a = arp && arp->on ? *arp : TrackArp{};
        for (size_t i = 0; i < sounds.size(); ++i)
            if (sounds[i] == p && soundArps[i] == a) return int(i);
        // The INS byte of a note holds 256 sounds (bug review 26/11/2026, the curves baked into instruments
        // can make more); the others play the first one, said in the report.
        if (sounds.size() >= 256) {
            rep.add("More than 256 sounds (tracks, instruments, curve values): the others play the first one");
            return 0;
        }
        sounds.push_back(p);
        soundArps.push_back(a);
        return int(sounds.size() - 1);
    }
    const TrackArp* insArp(int ins) const {
        if (ins <= 0 || ins > kInstruments || !src.instruments) return nullptr;
        const Instrument& x = (*src.instruments)[size_t(ins - 1)];
        return x.used ? &x.arp : nullptr;
    }
    int soundFor(int t, int ins) {
        const TrackPatch* x = insPatch(ins);
        return x ? soundOf(*x, insArp(ins)) : trackSound[size_t(t)];
    }

    // ------------------------------------------------------------------------------- Track arpeggio
    // The arpeggio of a sound (Syr.h, +134): the offsets of a turn in the order of its mode, as the engine's
    // laneArpTick() and arpOrder() walk them, and the volumes of its steps; what STYMREPL does not play, reported.
    bool arpUsed = false;  // a sound with an arpeggio on a track with Jxx: flag bit 7
    size_t arpTable(const TrackArp& a) {
        if (!a.on) return 0;
        const GlobalParams& g = src.songs.empty() ? GlobalParams{} : src.songs[0].global;
        const int octN = a.mode == ArpMode::Table ? 1 : std::clamp<int>(a.octaves, 1, kArpOctavesMax);
        const int tlen = std::clamp<int>(a.length, 1, kArpSteps);
        std::vector<int> list;
        for (int o = 0; o < octN; ++o)
            for (int k = 0; k < tlen; ++k) list.push_back(a.table[size_t(k)] + 12 * arpOctaveShift(a.octDir, octN, o));
        const int n = int(list.size());
        ArpMode m = a.mode == ArpMode::Table || a.mode == ArpMode::Order ? ArpMode::Up : a.mode;
        if (m == ArpMode::Random || m == ArpMode::Walk) {
            rep.add("Arpeggio in Random or Random walk mode: played Up");
            m = ArpMode::Up;
        }
        const int p = m == ArpMode::UpDown ? (n < 2 ? 1 : 2 * n - 2) : m == ArpMode::UpDownRep ? 2 * n : n;
        std::vector<int> ord;
        int idx = -1, dir = 1;  // the engine's walk (arpOrder, Params.h); Random and Walk are played Up
        for (int k = 0; k < p; ++k) ord.push_back(list[size_t(arpOrder(m, n, idx, dir, [] { return 0.0; }))]);
        bool vols = false, gates = false, ratchets = false;
        for (int k = 0; k < tlen; ++k) {
            vols = vols || (a.vol[size_t(k)] > 0 && a.vol[size_t(k)] < 15);
            gates = gates || a.gate[size_t(k)] < 100;
            ratchets = ratchets || a.ratchet[size_t(k)] > 1;
        }
        if (vols) rep.add("Volumes of the arpeggio's steps between 1 and 14: played at 15");
        if (gates) rep.add("Gate of the arpeggio's steps: played at 100 %");
        if (ratchets) rep.add("Ratchet of the arpeggio's steps not played");
        if (a.swing > 0 && g.arpClock == ArpClock::Tempo) rep.add("Swing of the arpeggio not played");
        if (a.track || a.land) rep.add("Track and Land of the arpeggio not played");
        if (g.arpClock == ArpClock::MidiClock) rep.add("Arpeggio on the MIDI clock: played at its Rate");
        o.even();
        const size_t at = o.here();
        const bool sync = g.arpClock == ArpClock::Tempo;
        o.u8(sync ? 1 : 0);
        o.u8(p);
        o.u8(tlen);
        o.u8(0);
        const double k = sync ? 60.0 * vblHz * 65536.0 * std::max<int>(1, g.arpDivision) / 48.0
                              : vblHz * 65536.0 / std::clamp(a.rateHz, 4.0, 200.0);
        o.u32(uint32_t(std::llround(k)));
        for (const int v : ord) o.u8(uint8_t(int8_t(std::clamp(v, -127, 127))));
        for (int j = 0; j < tlen; ++j) o.u8(a.vol[size_t(j)] == 0 ? 0 : 15);
        return at;
    }

    // ------------------------------------------------------------------------------------------- LFO
    // ------------------------------------------------------------------------------------------ Echo
    // The repeats of a sound's notes as the engine's echoAttack() counts them (none for a Sync Buzzer), the drop of
    // repeat k being k × drop steps.
    static int echoRepeats(const TrackPatch& p) {
        if (!p.echo.on || genOf(p) == kSyrGenBuzz) return 0;
        const int drop = std::clamp<int>(p.echo.drop, 0, kEchoDropMax);
        return std::min(std::clamp<int>(p.echo.repeats, 1, kEchoRepeatsMax), drop > 0 ? 14 / drop : 99);
    }
    uint16_t echoDrops = 0;  // bit j: a repeat j steps down
    bool anyRtg = false;
    static bool lfoOn(const TrackLfo& l) { return l.on && l.depth > 0; }
    static bool lfoOf(const TrackPatch& p) { return lfoOn(p.lfo) || lfoOn(p.lfo2); }
    // A sound's LFOs frame by frame from the attack (Syr.h, +124), as the engine's startLfo(), lfoFrame() and
    // lfoValue() give them, in the same arithmetic: a whole number of their cycles when one fits in kLfoFrames frames
    // (as many as fit, the table loops on the last), otherwise kLfoFrames frames that loop on the span closest to one.
    // The Random shape plays nothing; the tempo of a synced LFO is the first Song's.
    static constexpr int kLfoFrames = 256;
    size_t lfoTable(const TrackPatch& p) {
        if (!lfoOf(p)) return 0;
        struct L {
            TrackLfo set;
            double phase = 0;
        };
        std::array<L, 2> lf = {L{p.lfo, 0}, L{p.lfo2, 0}};
        const double bpm = std::max(1.0, g0.tempo);
        const auto hz = [&](const TrackLfo& l) {
            return l.sync ? bpm * kLfoPpq / 60 / kLfoDivisionTicks[std::min<size_t>(l.division, kLfoDivisions - 1)]
                          : std::clamp(l.hz, kLfoMinHz, kLfoMaxHz);
        };
        for (L& l : lf) l.phase = std::isfinite(l.set.phase) ? l.set.phase - std::floor(l.set.phase) : 0;
        const auto value = [&](L& l, double rateK, double depthK) {
            const double ph = l.phase;
            double x = 0;
            switch (l.set.shape) {
            case LfoShape::Triangle: x = ph < 0.25 ? 4 * ph : ph < 0.75 ? 2 - 4 * ph : 4 * ph - 4; break;
            case LfoShape::Sine: x = std::sin(ph * 6.283185307179586); break;
            case LfoShape::Square: x = ph < 0.5 ? 1 : -1; break;
            case LfoShape::SawUp: x = 2 * ph - 1; break;
            case LfoShape::SawDown: x = 1 - 2 * ph; break;
            case LfoShape::Random: break;
            }
            l.phase += hz(l.set) * rateK / vblHz;
            if (l.phase >= 1) l.phase -= std::floor(l.phase);
            const size_t t = std::min<size_t>(size_t(l.set.target), kLfoTargets - 1);
            return x * std::min(l.set.depth, double(kLfoDepthMax[t])) * depthK;
        };
        // The cycle: the fewest frames that hold a whole number of turns of each LFO that moves.
        int cycle = 0;
        {
            int best = kLfoFrames;
            double err = 1e9;
            for (int n = 1; n <= kLfoFrames; ++n) {
                double e = 0;
                for (const L& l : lf)
                    if (lfoOn(l.set)) {
                        const double turns = n * hz(l.set) / vblHz;
                        e = std::max(e, std::fabs(turns - std::round(turns)));
                    }
                if (e < 1e-9) {
                    cycle = n;
                    break;
                }
                if (e < err - 1e-12) err = e, best = n;
            }
            if (!cycle) cycle = best;
        }
        const int frames = cycle <= kLfoFrames ? kLfoFrames / cycle * cycle : kLfoFrames;
        bool pitch = false;
        for (const L& l : lf) pitch = pitch || (lfoOn(l.set) && (l.set.target == LfoTarget::Pitch || l.set.target == LfoTarget::SidRatio));
        o.even();
        const size_t at = o.here();
        o.u8(pitch ? 4 : 0);
        o.u8(0);
        o.u16(frames);
        for (int f = 0; f < frames; ++f) {
            double semis = 0, vol = 0, noise = 0;
            double rateK = 1, depthK = 1;
            const LfoTarget second = lf[1].set.target;
            if (lfoOn(lf[1].set) && lfoTargetLfo(second))
                (second == LfoTarget::Lfo1Rate ? rateK : depthK) = std::max(0.0, 1 + value(lf[1], 1, 1) / 100);
            for (int j = 0; j < 2; ++j) {
                if (!lfoOn(lf[size_t(j)].set) || lfoTargetLfo(lf[size_t(j)].set.target)) continue;
                const double d = j == 0 ? value(lf[0], rateK, depthK) : value(lf[1], 1, 1);
                switch (lf[size_t(j)].set.target) {
                case LfoTarget::Volume: vol += d; break;
                case LfoTarget::NoisePeriod: noise += d; break;
                case LfoTarget::Pitch: semis += d / 100; break;
                default: break;
                }
            }
            o.u8(uint8_t(int8_t(std::clamp(jsRound(vol), -15.0, 15.0))));
            o.u8(uint8_t(int8_t(std::clamp(jsRound(noise), -31.0, 31.0))));
            o.u16(int(std::lround(std::clamp(semis * 256, -32767.0, 32767.0))) & 0xffff);
        }
        o.u16(cycle <= frames ? cycle : frames);
        for (const TrackLfo* l : {&p.lfo, &p.lfo2}) {  // the settings, for the import (Syr.h)
            o.u8((l->on ? 1 : 0) | (l->sync ? 2 : 0) | (l->retrig ? 4 : 0));
            o.u8(uint8_t(l->shape));
            o.u8(uint8_t(l->target));
            o.u8(l->division);
            o.u16(int(std::lround(std::clamp(l->hz, 0.0, 65.0) * 1000)));
            o.u32(uint32_t(std::llround(std::clamp(l->depth, 0.0, 1e6) * 1000)));
            o.u16(int(std::lround((std::isfinite(l->phase) ? l->phase - std::floor(l->phase) : 0) * 65536)) & 0xffff);
            o.u8(l->fxParam);
            o.u8(0);
        }
        return at;
    }

    // ---------------------------------------------------------------------------------------------- Timers
    // The generator of a sound, as the routine plays it.
    static int genOf(const TrackPatch& p) {
        return p.generator == Generator::Sid          ? kSyrGenSid
               : p.generator == Generator::SyncBuzzer ? kSyrGenBuzz
               : p.generator == Generator::Fm         ? kSyrGenFm
                                                      : kSyrGenChip;
    }
    static int fmLenOf(const TrackPatch& p) { return std::clamp<int>(p.fmWaveLen, 1, kSyrFmSteps); }
    static double ratioOf(const TrackPatch& p) { return p.sidRatio > 0 ? p.sidRatio : 1; }
    // Interrupts of the sound's timer per period of its note (sidRate(), sidSteps(); a Sync Buzzer restarts its
    // envelope once per period, an FM Voice plays its steps in one, fmRate()), and how many of them make a period
    // of the square the exports play (captureEffect()).
    static double timerRate(const TrackPatch& p) {
        return genOf(p) == kSyrGenSid ? ratioOf(p) * sidStepsOf(p) : genOf(p) == kSyrGenFm ? ratioOf(p) * fmLenOf(p) : 1;
    }
    static double sidStepsOf(const TrackPatch& p) {
        if (genOf(p) != kSyrGenSid) return 2;
        const int n = std::clamp<int>(p.sidWaveLen, 2, kSidWaveSteps);
        return sineForm(p.sidForm) || p.sidForm == SidForm::Custom || p.sidForm == SidForm::Square ? n : 2;
    }
    // The setting the engine's capture gives for a timer asked `hz` interrupts a second (startTimer(), then
    // captureEffect(): a SID of n steps as the square of the same pitch, quantised again).
    uint16_t captured(const TrackPatch& p, double hz) const {
        if (g0.timer == TimerMode::Free) hz = hz > 0 ? clk().hz() / std::max(8.0, clk().hz() / hz) : 0;
        MfpSetting set = mfpQuantize(hz);
        const double steps = sidStepsOf(p) / 2;
        if (g0.timer == TimerMode::Free || steps != 1) set = mfpQuantize((g0.timer == TimerMode::Free ? hz : set.hz()) / steps);
        return uint16_t(set.prescaler << 8 | (set.data & 0xff));
    }
    double detuneOf(const TrackPatch& p) const {
        return std::clamp(p.detuneCents, -double(kDetuneMaxCents), double(kDetuneMaxCents)) / 100;
    }
    // The timer pitch of the sound above its note's, in 1/256 semitone: its detune, and for a SID the square the
    // exports play (two interrupts per period) at its ratio, for an FM Voice its steps at its ratio.
    int timerKey(const TrackPatch& p) const {
        const double rate = genOf(p) == kSyrGenSid ? ratioOf(p) * 2 : genOf(p) == kSyrGenFm ? ratioOf(p) * fmLenOf(p) : 1;
        return int(std::lround(256 * (detuneOf(p) + 12 * std::log2(rate))));
    }
    // The envelope of a Sync Buzzer: tuned to its note (tuneEnv()), or its period, above 3200 too.
    static double envTuneOf(const TrackPatch& p) {
        if (!p.envTuned || genOf(p) != kSyrGenBuzz) return 0;
        return double(std::clamp<int>(p.envRatioN, 1, kEnvRatioMax)) / std::clamp<int>(p.envRatioD, 1, kEnvRatioMax) *
               std::pow(2.0, std::clamp(p.envFineCents, -double(kEnvFineMax), double(kEnvFineMax)) / 1200);
    }
    static int envPeriodOf(const TrackPatch& p) {
        return p.envPeriod;
    }
    // The timer pitches a sound may ask for beside its plain notes: its table, its vibrato, the Fxx of the tracks.
    void timerRange(const TrackPatch& p) {
        if (genOf(p) == kSyrGenChip || ownTimerHz(p.timerHz) > 0 || noteLo > noteHi) return;
        int lo = fineLo, hi = fineHi;
        if (p.ornamentOn)
            for (int k = 0; k < std::min<int>(p.ornamentLength, kOrnamentSteps); ++k) {
                lo = std::min(lo, fineLo + p.ornamentPitch[size_t(k)] * 256);
                hi = std::max(hi, fineHi + p.ornamentPitch[size_t(k)] * 256);
            }
        int vib = p.vibratoOn ? int(std::lround(std::clamp(p.vibratoCents, 0.0, 200.0) * 256 / 100)) + 1 : 0;
        for (const TrackLfo* l : {&p.lfo, &p.lfo2})  // an LFO on the pitch, as deep as two
            if (lfoOn(*l) && l->target == LfoTarget::Pitch)
                vib += int(std::lround(std::min(l->depth, double(kLfoDepthMax[size_t(LfoTarget::Pitch)])) * 2 * 256 / 100)) + 1;
        // The slides: the pitches between the notes, a quarter of the range beyond with Overshoot and
        // Bounce, any with Custom.
        if (curvesUsed) {
            const int over = (curvesUsed & (1u << int(SlideCurve::Overshoot) | 1u << int(SlideCurve::Bounce)))
                                 ? (noteHi - noteLo) * 64 + 64
                                 : 0;
            const int any = (curvesUsed >> int(SlideCurve::Custom)) & 1u ? (noteHi - noteLo) * 256 : 0;
            lo = std::min(lo, -std::max(over, any) - 1);
            hi = std::max(hi, std::max(over, any) + 1);
        }
        if (lo == 0 && hi == 0 && vib == 0) return;  // plain notes: the sound's own table
        const int k = timerKey(p);
        keyLo = std::min(keyLo, noteLo * 256 + k + lo - vib - 1);
        keyHi = std::max(keyHi, noteHi * 256 + k + hi + vib + 1);
    }
    // The table of the timer pitches (header +44): for each pitch of the range, the setting mfpQuantize() gives.
    void writeTimers() {
        if (keyLo > keyHi) return;
        const int lo = std::clamp(keyLo, 0, 0xfffe) & ~63, hi = std::clamp(keyHi, 0, 0xfffe);
        const int spans = ((hi - lo) >> 6) + 1;
        const auto at = [&](int k) {
            const MfpSetting set = mfpQuantize(noteHz(k / 256.0, g0.a4Hz));
            return uint16_t(set.prescaler << 8 | (set.data & 0xff));
        };
        o.even();
        const size_t t = o.here();
        o.put16(44, int(t));
        o.u16(lo);
        o.u16(spans);
        const size_t index = o.here();
        for (int k = 0; k < spans; ++k) o.u16(0);
        uint16_t cur = at(lo);
        for (int k = lo; k < lo + spans * 64; ++k) {
            const uint16_t set = k <= 0xfffe ? at(k) : cur;
            if (set != cur) {
                o.u16(k);  // the entry before ends here
                o.u16(cur);
                cur = set;
            }
            if ((k & 63) == 0) o.put16(index + 2 * size_t((k - lo) >> 6), int(o.here() - t));
        }
        o.u16(0xffff);
        o.u16(cur);
    }

    void checkSound(const TrackPatch& p) {
        if (p.generator != Generator::Chip && genOf(p) == kSyrGenChip)
            rep.add(p.generator == Generator::Digidrum ? "Digidrum sound on a melodic track: played as Chip Voice"
                                                       : "Sound with a generator not played yet: played as Chip Voice");
        if (genOf(p) == kSyrGenBuzz && p.buzzLen > 0) rep.add("Sync Buzzer steps not played: the shape of the track");
        for (const TrackLfo* l : {&p.lfo, &p.lfo2}) {  // LFO
            if (!l->on || l->depth <= 0) continue;
            if (l->shape == LfoShape::Random) rep.add("LFO with the Random shape not played");
            if (l->target == LfoTarget::EnvPeriod || l->target == LfoTarget::SidRatio)
                rep.add("LFO on the envelope period or the SID ratio not played");
            if (!l->retrig) rep.add("LFO with Retrig Off played from its phase at each note");
        }
        if (p.sweepSemis != 0) rep.add("Sound sweep not played");
        if (p.analogCents > 0) rep.add("Sound analog randomness not played");
        if (p.link != 0) rep.add("Chained sound (Link) not played");
        if (p.ornamentOn && p.ornamentLength > 0) {
            if (p.ornamentRelease > 0 && p.ornamentRelease < p.ornamentLength)
                rep.add("Release part of a table not played: the held part only");
            if (p.ornamentNoiseLen || p.ornamentNoiseRate || p.ornamentVolLen || p.ornamentVolRate)
                rep.add("NSE or VOL row with a length or a speed of its own not played: as the table");
        }
        if ((p.pitchMatrix & kPitchMatrixAll) != kPitchMatrixDefault) rep.add("Pitch matrix other than the default");
        if (p.echo.on && echoRepeats(p) > 0) {  // 
            if (p.echo.target >= kSyrTracks) rep.add("Echo to a track other than A, B and C: played on the note's track");
            if (anyRtg) rep.add("Echo of the hits of RTG after the first not played");
        }
        for (int k = 0; k < kOrnamentSteps; ++k)
            if (p.rows.gen[size_t(k)]) {
                rep.add("GEN row of a table not played");
                break;
            }
    }

    // --------------------------------------------------------------------------------------------- Streams
    // The generator a step's GEN row gives its note (-1: none, or one the module does not play).
    static int genRowOf(const SeqLane& l, size_t i) {
        const int g = l.fx[i] ? kSeqFxGen[size_t(std::min<int>(l.fx[i], kSeqFxMax))] : -1;
        return g == int(Generator::Chip) || g == int(Generator::Sid) || g == int(Generator::SyncBuzzer) ||
                       g == int(Generator::Fm)
                   ? g
                   : -1;
    }
    // `steps`: the steps the track plays in the pattern. Past the lane's 256 (a track at a faster division of its
    // own), the stream plays its last step again at each of them, as the engine does (divRow() keeps the step below
    // trackLen()), instead of ending early: the routine would read the next bytes of the module (review 22/11/2026,
    // R50).
    // `vin`: the level a note held over from the pattern before comes with, for the steps that hold it
    // before the lane sets one.
    static int volInOf(const SeqLane& l, int vin) { return seqHeldAt(l, 0) && !seqVolSet(l, 0) ? vin : 15; }
    size_t stream(int t, const SeqLane* l, int steps, int vin = 15) {
        // (an empty track of a track with a vxx: a stream all the same, its own tables back at its first step)
        static const SeqLane kEmptyLane{};
        if (!l && t < kSyrTracks && ((volModeTracks >> t) & 1u)) l = &kEmptyLane;
        if (!l) return 0;
        const int len = std::min(steps, kSeqSteps);
        vin = volInOf(*l, vin);
        const auto key = std::make_tuple(t, l, steps, vin);
        if (const auto it = streams.find(key); it != streams.end()) return it->second;
        std::vector<uint8_t> s;
        const int oct = src.tracks[size_t(t)].seq.octave;
        auto fields = [&](int st) {
            std::vector<uint8_t> f;
            const size_t i = size_t(st);
            const int rel = l->pat[i];
            int note = -1;
            if (rel >= 0) note = std::clamp((seqOctave(l->oct[i], oct) + 1) * 12 + rel, 0, 127);
            if (note >= 0) noteLo = std::min(noteLo, note), noteHi = std::max(noteHi, note);
            // The GEN row of a note: its sound played by another generator, a sound of its own in the module.
            const int genOv = genRowOf(*l, i);
            const bool genNote = note >= 0 && genOv >= 0;
            if (note >= 0 && (l->ins[i] || genNote)) {
                int snd = soundFor(t, l->ins[i]);
                if (genNote) {
                    TrackPatch p = sounds[size_t(snd)];
                    p.generator = Generator(genOv);
                    const TrackArp a = soundArps[size_t(snd)];
                    snd = soundOf(p, &a);
                }
                if (snd != trackSound[size_t(t)]) {
                    f.push_back(kSyrIns);
                    f.push_back(uint8_t(snd));
                }
            }
            if (l->fx[i] && !genNote) rep.add(note >= 0 ? "GEN row: generator not played" : "GEN row on a held step not played");
            const bool held = note >= 0 || l->tie[i];  // VOL and SRC act on a note or a tied step only
            // VOL: the routine gives a held step the level of its fields, 15 when they name none, so each
            // one says the level in force there, the note's or the last one set since (a step held by SLD alone
            // too: the routine levels the slid note there).
            if (const int vol = seqVolAt(*l, st, vin); vol != 15 && (held || l->slide[i])) {
                f.push_back(kSyrVol);
                f.push_back(uint8_t(vol));
            }
            if (l->tie[i]) f.push_back(kSyrTie);
            const size_t next = size_t((st + 1) % len);
            const bool tiedNext = l->tie[next] && l->pat[next] < 0;
            if (l->gat[i] && (note >= 0 || (l->tie[i] && !tiedNext))) {
                const int g = std::min(65535, int(std::lround(l->gat[i] / 100.0 * 32768)));
                f.push_back(kSyrGat);
                f.push_back(uint8_t(g >> 8));
                f.push_back(uint8_t(g & 0xff));
            }
            if (l->mix[i] && held) {
                f.push_back(kSyrSrc);
                f.push_back(uint8_t(std::min<int>(l->mix[i], kSeqMixMax)));
            }
            static constexpr std::pair<SeqCmd, uint8_t> kCmds[] = {
                {SeqCmd::Speed, kSyrSpeed},     {SeqCmd::Vibrato, kSyrVib},  {SeqCmd::Mod, kSyrMod},
                {SeqCmd::Shape, kSyrShape},     {SeqCmd::Retrig, kSyrRetrig}, {SeqCmd::Sync, kSyrSync},
                {SeqCmd::VolSlide, kSyrVolSlide},
                {SeqCmd::NoiseSlide, kSyrNoiseSlide}, {SeqCmd::Cut, kSyrCut}};
            // A track of its own length enters a pattern where its loop is (polymetry): the engine then chases
            // the Vxx, Mxx and Jxx before that step back in the new lane (laneSwitches), the routine starts the stream
            // there with the switches at rest. So the steps after a non-default switch say it again (bug review
            // 26/11/2026): the same state when the lane plays on, the engine's when it enters there.
            const auto chased = [&](SeqCmd k) -> uint16_t {
                if (t >= kSyrTracks || !ownLen[size_t(t)] || l->cmdAt(k, st)) return 0;
                for (int b = int(st) - 1; b >= 0; --b)
                    if (const uint16_t c = l->cmdAt(k, b))
                        // non-default only (a Vxx beyond 01 is one: the start of a chip vibrato)
                        // (and an Mxx other than M01: off, or a table of the bank)
                        return k == SeqCmd::Vibrato ? (seqCmdParam(c) != 1 ? c : 0)
                               : k == SeqCmd::Mod   ? (modOf(c) != 1 ? c : 0)
                               : (seqCmdParam(c) != 0) == (k == SeqCmd::Arpeggiator) ? c : 0;
                return 0;
            };
            for (const auto& [k, code] : kCmds)
                if (const uint16_t c = l->cmdAt(k, st) ? l->cmdAt(k, st)
                                       : k == SeqCmd::Vibrato || k == SeqCmd::Mod ? chased(k)
                                                                                  : 0) {
                    if (k == SeqCmd::Speed && t < kSyrTracks && divQ[size_t(t)]) {
                        rep.add("Sxx of a track at a division of its own not played");
                        continue;
                    }
                    f.push_back(code);
                    if (k == SeqCmd::Mod) {  // (a table of the bank: to write)
                        const int xx = t < kSyrTracks ? modOf(c) : std::min(seqCmdParam(c), 1);
                        if (xx >= 2) bankNeeded[size_t(xx - 2)] = true;
                        f.push_back(uint8_t(xx));
                        continue;
                    }
                    f.push_back(uint8_t(seqCmdParam(c)));
                }
            // Dxx: the step plays at tick xx of its row. Only for the STYF routines (rtg, set by any Dxx): the
            // others would end the step at the code. Not on a track at a division of its own, whose steps the routine
            // reads as it plays them.
            // vxx: the tables of the track's levels from this step, its own ones again at each pass.
            if (t < kSyrTracks && ((volModeTracks >> t) & 1u)) {
                const uint16_t c = l->cmdAt(SeqCmd::VolMode, st);
                if (c || st == 0) {
                    const bool sub = c && std::min(seqCmdParam(c), kVolModeCmdMax) == kVolModeSubtracted;
                    f.push_back(kSyrVolMode);
                    const bool alt = c && sub != stepVolSubtracts(g0.volSubtract, src.tracks[size_t(t)].seq.stepVol);
                    f.push_back(uint8_t(int8_t(alt ? t - 6 : t)));  // (the table of +18: the track's, or 6 below)
                }
            }
            if (const uint16_t c = l->cmdAt(SeqCmd::Delay, st); c && seqCmdParam(c) && rtg) {
                if (t < kSyrTracks && divQ[size_t(t)]) {
                    rep.add("Dxx of a track at a division of its own not played");
                } else {
                    f.push_back(kSyrDelay);
                    f.push_back(uint8_t(std::min(seqCmdParam(c), 255)));
                }
            }
            if (const uint16_t c = l->cmdAt(SeqCmd::Fine, st)) {  // in 1/256 semitone
                const int fine = int(std::lround((std::min(seqCmdParam(c), kFineCmdMax) - kFineCmdCenter) * 2.56));
                fineLo = std::min(fineLo, fine), fineHi = std::max(fineHi, fine);
                f.push_back(kSyrFine);
                f.push_back(uint8_t((fine >> 8) & 0xff));
                f.push_back(uint8_t(fine & 0xff));
            }
            // Jxx: the track arpeggio. Only for the STYF routines (rtg, set by any J01-JFF): the STYM and
            // STYP ones read $97 as a TIE and a note; a J00 there turns off an arpeggio never on.
            if (const uint16_t c = l->cmdAt(SeqCmd::Arpeggiator, st) ? l->cmdAt(SeqCmd::Arpeggiator, st)
                                                                    : chased(SeqCmd::Arpeggiator);
                c && rtg) {
                f.push_back(kSyrArp);
                f.push_back(seqCmdParam(c) != 0 ? 1 : 0);
            }
            for (int k = 1; k <= kSeqCmdKinds; ++k) {
                const SeqCmd kind = SeqCmd(k);
                if (!l->cmdAt(kind, st)) continue;
                bool known = false;
                for (const auto& [kk, code] : kCmds) known = known || kk == kind;
                known = known || kind == SeqCmd::Fine || kind == SeqCmd::Arpeggiator || kind == SeqCmd::Delay;
                // (Hxx: in the stream of the Digidrum track)
                if (kind == SeqCmd::DigiChannel && (trackMask & (1u << kSyrDrumTrack))) known = true;
                if (lmcCmd(kind) && tone) known = true;  // their stream
                if (!known && kind != SeqCmd::Tempo)
                    rep.add(std::string("Command ") + kSeqCmdLetters[size_t(k)] + "xx not played");
            }
            // SLD: the curve (bit 7: the slide row on), the steps to the target note and that note
            // (slideTarget(): the next note, the empty steps between held by SLD or TIE; 255: none). A CRV on a
            // tied step: its curve alone, for a slide in progress; only for the STYF routines (rtg), as the STYM
            // and STYP ones read $96 as a TIE and a note (review 22/11/2026, R4).
            if (l->slide[i] || (note < 0 && l->tie[i] && l->slc[i] && rtg)) {
                int k = 1, tgt = 255;
                if (l->slide[i] && note >= 0) {
                    while (k < len) {
                        const size_t s2 = size_t((st + k) % len);
                        if (l->pat[s2] >= 0 || !(l->slide[s2] || l->tie[s2])) break;
                        ++k;
                    }
                    if (k < len && l->pat[size_t((st + k) % len)] >= 0) {
                        const size_t s2 = size_t((st + k) % len);
                        tgt = std::clamp((seqOctave(l->oct[s2], oct) + 1) * 12 + l->pat[s2], 0, 127);
                    }
                }
                const int cv = std::min<int>(l->slc[i], kSlideCurves - 1);
                if (l->slide[i] && cv == int(SlideCurve::RandomWalk)) rep.add("SLD with the Random walk curve: played Linear");
                f.push_back(kSyrSld);
                f.push_back(uint8_t(cv | (l->slide[i] ? 0x80 : 0)));
                f.push_back(uint8_t(std::min(k, 255)));
                f.push_back(uint8_t(tgt));
            }
            if (l->rtg[i] > 0 && held) {  // RTG: the note struck again
                f.push_back(kSyrRtg);
                f.push_back(uint8_t(std::min<int>(l->rtg[i], 3)));
            }
            if (l->cnd[i]) rep.add("CND (condition) not played: the step always plays");
            if (l->afl[i]) rep.add("ARP row not played");
            for (const auto& vp : l->vpat)
                if (vp[i] >= 0) {
                    rep.add("Chord voices not played (one channel per track)");
                    break;
                }
            if (note >= 0) f.insert(f.begin(), uint8_t(note));
            return f;
        };
        std::vector<std::vector<uint8_t>> all;
        all.resize(size_t(std::max(steps, len)));
        for (int k = 0; k < len; ++k) all[size_t(k)] = fields(k);
        for (size_t k = size_t(len); k < all.size(); ++k) all[k] = all[size_t(len - 1)];
        return streams[key] = pack(all);
    }
    // The steps' fields as a stream: each step ended by the count of the empty steps after it.
    size_t pack(const std::vector<std::vector<uint8_t>>& all) {
        const int len = int(all.size());
        std::vector<uint8_t> s;
        int st = 0;
        while (st < len) {
            const std::vector<uint8_t>& f = all[size_t(st)];
            s.insert(s.end(), f.begin(), f.end());
            int empties = 0;
            while (st + 1 + empties < len && empties < 255 && all[size_t(st + 1 + empties)].empty()) ++empties;
            if (empties <= kSyrEndMax) {
                s.push_back(uint8_t(kSyrEnd + empties));
            } else {
                s.push_back(kSyrEndLong);
                s.push_back(uint8_t(empties));
            }
            st += 1 + empties;
        }
        const size_t at = o.here();
        o.b.insert(o.b.end(), s.begin(), s.end());
        return at;
    }

    // -------------------------------------------------------------------------------------------- Digidrum
    DigidrumSlot drumSlot(int slot) const {
        return size_t(slot) < src.drumSlots.size() ? src.drumSlots[size_t(slot)] : DigidrumSlot{};
    }
    // The hit of a sample at note n of the Digidrum track, transposed by the step's OCT and TON (setupVoice(),
    // applyPitch() and startTimer() of a Digidrum voice); -1: no sample to play.
    int drumOf(int slot, int n, double drumTr) {
        const DigidrumSlot ds = drumSlot(slot);
        const size_t size = size_t(slot) < src.drums.size() ? src.drums[size_t(slot)].size() : 0;
        const SampleSpan part = sampleSpan(ds.start, ds.end, uint32_t(size));
        if (part.size() == 0) return -1;
        double hz = ds.rateHz * std::pow(2.0, (double(n) - ds.root + ds.cents / 100) / 12.0) * (g0.a4Hz / kA4Hz);
        if (drumTr != 1) hz *= drumTr;
        const TrackPatch& p = trackPatch(kSyrDrumTrack);
        const uint16_t setting = captured(p, hz);
        if (!(setting >> 8)) return -1;
        const uint16_t tone = tonePeriodFor(noteHz(n + detuneOf(p), g0.a4Hz), clk(), g0.noteTable, g0.a4Hz);
        const auto key = std::make_tuple(slot, int(setting), int(tone));
        if (const auto it = drumIndex.find(key); it != drumIndex.end()) return it->second;
        if (drums.size() >= size_t(kSyrMaxDrums)) {
            rep.add("More than 128 different Digidrum hits: the others not played");
            return -1;
        }
        Drum d;
        d.slot = slot;
        d.setting = setting;
        d.tone = tone;
        d.start = part.start;
        d.length = part.size();
        // Its values at the timer's rate, in ticks: the voice ends with the interrupt after the last one.
        const uint64_t period = uint64_t(kMfpPrescalers[(setting >> 8) & 7]) * ((setting & 0xff) ? (setting & 0xff) : 256);
        const uint64_t life = (uint64_t(d.length) * period * vblMilli * 65536 + 2457600ull * 1000 - 1) / (2457600ull * 1000);
        d.life = uint32_t(std::min<uint64_t>(life, 0x7fff0000u));
        d.channel = ds.channel < kDigidrumChannelTrack ? ds.channel : kDigidrumChannelTrack;
        if (ds.loop) rep.add("Digidrum sustain loop not played: the sample plays once");
        drums.push_back(d);
        return drumIndex[key] = int(drums.size() - 1);
    }
    // The stream of the Digidrum track for a pattern: its hits resolved, the Hxx of every track.
    size_t drumStream(const SeqPattern& p, int len) {
        const SeqLane* l = p.lanes[size_t(kSyrDrumTrack)].get();
        const auto hxx = [&](int t, int st) -> int {
            if (!src.tracks[size_t(t)].mix.enabled) return -1;
            const SeqLane* x = p.lanes[size_t(t)].get();
            const uint16_t h = x ? x->cmdAt(SeqCmd::DigiChannel, st) : 0;
            if (h && t < kSyrTracks && ownLen[size_t(t)])
                rep.add("Hxx of a track with its own length played at the pattern's steps");
            if (h && t < kSyrTracks && divQ[size_t(t)])
                rep.add("Hxx of a track at a division of its own played at the pattern's steps");
            return h ? std::min(seqCmdParam(h), kDigiChannelCmdMax) : -1;
        };
        bool melodic = false;
        for (int t = 0; t < kSyrTracks; ++t)
            for (int st = 0; st < len; ++st) melodic = melodic || hxx(t, st) >= 0;
        if (!l && !melodic) return 0;
        const void* key = melodic ? static_cast<const void*>(&p) : static_cast<const void*>(l);
        if (const auto it = drumStreams.find(key); it != drumStreams.end()) return it->second;
        const TrackParams& tp = src.tracks[size_t(kSyrDrumTrack)];
        std::vector<std::vector<uint8_t>> all(static_cast<size_t>(len));
        for (int st = 0; st < len; ++st) {
            std::vector<uint8_t>& f = all[size_t(st)];
            const size_t i = size_t(st);
            int ch = -1;
            for (int t = 0; t <= kSyrDrumTrack; ++t)
                if (const int h = hxx(t, st); h >= 0) ch = h;
            if (ch >= 0) {
                f.push_back(kSyrSrc);
                f.push_back(uint8_t(ch + 1));
            }
            if (!l) continue;
            // Dxx: the hit, or the CUT, of the step at tick xx; with it, C00 on the step of a hit: the hit
            // before stops at the start of the row (what the import writes). The STYF routines (rtg).
            const uint16_t dly = l->cmdAt(SeqCmd::Delay, st);
            const int late = dly && rtg ? std::min(seqCmdParam(dly), 255) : 0;
            const auto delayed = [&] {
                if (!late) return;
                f.push_back(kSyrDelay);
                f.push_back(uint8_t(late));
            };
            bool cutBefore = false;
            for (int k = 1; k <= kSeqCmdKinds; ++k) {
                const SeqCmd kind = SeqCmd(k);
                const uint16_t c = l->cmdAt(kind, st);
                if (!c || kind == SeqCmd::Tempo || kind == SeqCmd::DigiChannel) continue;
                if (lmcCmd(kind) && tone) continue;
                if (kind == SeqCmd::Speed || kind == SeqCmd::Sync) {
                    f.push_back(kind == SeqCmd::Speed ? kSyrSpeed : kSyrSync);
                    f.push_back(uint8_t(seqCmdParam(c)));
                } else if (kind == SeqCmd::Delay) {
                } else if (kind == SeqCmd::Cut && seqCmdParam(c) == 0 && late && l->pat[size_t(st)] >= 0) {
                    cutBefore = true;
                } else {
                    rep.add(std::string("Command ") + kSeqCmdLetters[size_t(k)] + "xx not played on the Digidrum track");
                }
            }
            const int rel = l->pat[i];
            if (rel < 0) {
                if (l->cut[i]) {
                    f.push_back(kSyrCut);
                    f.push_back(0);
                    delayed();
                }
                continue;
            }
            const int n = (tp.seq.octave + 1) * 12 + rel;
            // The pads of the Digidrum instrument that the INS row names, otherwise the track's.
            const TrackPatch* kit = insPatch(l->ins[i]);
            const auto& pads = kit && kit->generator == Generator::Digidrum ? kit->digiPads : tp.patch.digiPads;
            const int slot = std::min<int>(pads[size_t((n % 12 + 12) % 12 % 8)], kDigidrumSlotsMax - 1);
            const int k = drumOf(slot, n, std::pow(2.0, (l->oct[i] * 12 + l->ton[i]) / 12.0));
            if (k < 0) {
                rep.add("Digidrum hit without a sample: the hit before it stops");
                f.push_back(kSyrCut);
                f.push_back(0);
                delayed();
                continue;
            }
            f.insert(f.begin(), uint8_t(k));
            if (cutBefore) {
                f.push_back(kSyrCut);
                f.push_back(0);
            }
            delayed();
            int hold = 1;
            if (l->tie[i] || l->slide[i])
                while (hold < len && hold < 255 && l->tie[size_t((st + hold) % len)] && l->pat[size_t((st + hold) % len)] < 0)
                    ++hold;
            // A held hit goes on until the next one when that one waits for a Dxx: its ticks in the high
            // byte of the hold.
            int ext = 0;
            if ((l->tie[i] || l->slide[i]) && hold < len && l->pat[size_t((st + hold) % len)] >= 0 && rtg)
                if (const uint16_t d = l->cmdAt(SeqCmd::Delay, (st + hold) % len)) ext = std::min(seqCmdParam(d), 255);
            if (hold > 1 || ext) {
                f.push_back(kSyrGat);
                f.push_back(uint8_t(ext));
                f.push_back(uint8_t(hold));
            }
            if (l->vol[i] != 15 || std::clamp(tp.mix.level, 0.0, 1.0) < 1)
                rep.add("Level of the Digidrum hits (VOL row, level of the track) not played: the samples as they are");
            if (l->slide[i]) rep.add("SLD (slide) not played");
            if (l->rtg[i]) rep.add("RTG (retrigger) not played");
            if (l->cnd[i]) rep.add("CND (condition) not played: the step always plays");
        }
        return drumStreams[key] = pack(all);
    }

    // ------------------------------------------------------------------------------------------------- DMA
    // The DMA tracks of the STE: one voice per track, mixed by the routine. A DMA sound is a sample from the first
    // frame a note reads (the slot's Start, then the step's Oxx) to its End, at the detune of the track's sound or
    // of the instrument that names the slot.
    struct DmaSound {
        int slot = 0;
        uint32_t start = 0, length = 0;
        bool loop = false;
        double detune = 0;
        int lo = 127, hi = 0;  // the notes it plays
        uint32_t maxStep = 0;
    };
    std::vector<DmaSound> dmaSounds;
    std::map<std::tuple<int, uint32_t, long>, int> dmaIndex;
    std::array<int, kSyrDmaTracks> dmaTrackSound{};
    std::array<uint16_t, kSyrDmaTracks> dmaVols{};  // bit v: a step of the track plays at VOL v
    std::array<uint16_t, kSyrDmaTracks> dmaRtgVols{};  // bit v: a step at VOL v has RTG (the STYF routines)
    int dmaRate = 1, dmaLongest = 0;
    uint32_t dmaWords = 0;
    // Sample Mix YM: the tracks of the block mixed for the YM, played by MFP timer A at mixHz.
    bool mixYm = false;
    ymengine::MfpSetting mixTimer;
    double mixHz = 0;

    bool tone = false;  // the STE's bass and treble are in the module
    bool rtg = false;   // RTG or SLD on a channel track: flag bit 7
    // The bank of pitch tables: the first Song's, the tables an Mxx of the streams names written after the
    // sounds, their offsets after the header.
    const std::vector<ymengine::PitchTable>* bank = nullptr;
    bool bankUsed = false;
    std::vector<bool> bankNeeded;
    // Subtracted step volume: a channel track whose VOL takes steps off each frame (the engine's
    // volSubtracts: not a drum sound of the track); `volSub`: such a track has a VOL below 15, the tables of +18, of RTG
    // and of the echo then carry those steps in their high nibble (the STYF routines, VOLSUB).
    bool volSub = false;
    bool subTrack(int t) const {
        const Generator g = src.tracks[size_t(t)].patch.generator;
        return stepVolSubtracts(g0.volSubtract, src.tracks[size_t(t)].seq.stepVol) && g != Generator::Digidrum &&
               g != Generator::Chipdrum;  // the track's own Step volume first
    }
    // vxx: the channel tracks with one somewhere (bit t; flag bit 8, the tables of the other Step volume).
    uint8_t volModeTracks = 0;
    // The other Step volume than the track's own (a drum sound of the track always scales, as in the engine).
    bool altSubTrack(int t) const {
        const Generator g = src.tracks[size_t(t)].patch.generator;
        return !stepVolSubtracts(g0.volSubtract, src.tracks[size_t(t)].seq.stepVol) && g != Generator::Digidrum &&
               g != Generator::Chipdrum;
    }
    // The byte of an attenuation table: the sound's volume sv at the track's level lv × mul for VOL vol; Subtracted,
    // the level without VOL (the engine's subLevel: 1 at VOL 0) and the steps it takes off. `alt`: the table of the
    // other Step volume.
    uint8_t attByte(int t, int sv, int vol, double lv, double mul, bool alt = false) const {
        if (!(volSub && (alt ? altSubTrack(t) : subTrack(t)))) {
            const double level = lv * vol / 15.0 * mul;
            return uint8_t(level < 1 ? attenuatedVol(sv, level) : sv);
        }
        const double level = vol == 0 ? 1.0 : lv * mul;
        return uint8_t((level < 1 ? attenuatedVol(sv, level) : sv) | (15 - vol) << 4);
    }
    int bankCount() const { return bank ? int(std::min<size_t>(bank->size(), size_t(ymengine::kPitchTables))) : 0; }
    // The xx of an Mxx as the module holds it: 0 and 1, or 2 and beyond for a table of the bank that has steps (one
    // that has none plays as M01).
    int modOf(uint16_t c) const {
        const int xx = seqCmdParam(c);
        return xx < 2 || (xx - 1 <= bankCount() && (*bank)[size_t(xx - 2)].length) ? xx : 1;
    }
    uint16_t curvesUsed = 0;  // bit c: a slide of curve c
    bool lmc = false;   // and its volumes and mix (flag bit 4)
    std::map<const SeqPattern*, size_t> toneStreams;
    bool dmaOn() const { return ((trackMask >> kSyrDmaTrack0) & 0xffu) != 0; }
    int tracksOut() const { return tone ? kSyrStreams : dmaOn() ? kSyrDmaTrack0 + kSyrDmaTracks : kSyrTracks + 1; }
    // The commands of the LMC1992: bxx, txx, gxx, lxx, rxx, mxx, in the order of their codes.
    static constexpr std::array<SeqCmd, 6> kLmcCmds = {SeqCmd::SteBass,   SeqCmd::SteTreble, SeqCmd::LmcMaster,
                                                       SeqCmd::LmcLeft,   SeqCmd::LmcRight,  SeqCmd::LmcMix};
    static constexpr std::array<int, 6> kLmcMax = {kSteToneCmdMax, kSteToneCmdMax, kLmcMasterMax,
                                                   kLmcSideMax,    kLmcSideMax,    kLmcMixMax};
    static bool lmcCmd(SeqCmd k) { return std::find(kLmcCmds.begin(), kLmcCmds.end(), k) != kLmcCmds.end(); }
    // The LMC1992 commands of a pattern, whatever their track (the last track wins, as the engine reads them).
    size_t toneStream(const SeqPattern& p, int len) {
        if (const auto it = toneStreams.find(&p); it != toneStreams.end()) return it->second;
        std::vector<std::vector<uint8_t>> all(static_cast<size_t>(len));
        bool any = false;
        for (int st = 0; st < len; ++st) {
            std::array<int, 6> v;
            v.fill(-1);
            for (int t = 0; t < kSyrDmaTrack0 + kSyrDmaTracks; ++t) {
                const SeqLane* l = (trackMask >> t) & 1u ? p.lanes[size_t(t)].get() : nullptr;
                if (!l) continue;
                for (size_t k = 0; k < kLmcCmds.size(); ++k)
                    if (const uint16_t c = l->cmdAt(kLmcCmds[k], st)) v[k] = std::clamp(seqCmdParam(c), 0, kLmcMax[k]);
            }
            for (size_t k = 0; k < v.size(); ++k) {
                if (v[k] < 0) continue;
                all[size_t(st)].insert(all[size_t(st)].end(), {uint8_t(kSyrBass + k), uint8_t(v[k])});
                any = true;
            }
        }
        return toneStreams[&p] = any ? pack(all) : 0;
    }
    DmaSlot dmaSlot(int k) const {
        DmaSlot d = src.dmaParams ? src.dmaParams->slots[size_t(k)] : DmaSlot{};
        d.rate = uint8_t(std::min<int>(d.rate, kDmaRates - 1));  // as DmaBank::setParams
        d.root = uint8_t(std::min<int>(d.root, 127));
        d.cents = std::isfinite(d.cents) ? std::clamp(d.cents, -kDmaCentsMax, kDmaCentsMax) : 0.0;
        return d;
    }
    uint32_t dmaFrames(int k) const {
        const size_t size = size_t(k) < src.dma.size() ? src.dma[size_t(k)].size() : 0;
        return uint32_t(dmaSlot(k).stereo ? size / 2 : size);
    }
    // The rate of the mix and the length of a tick's buffer. The STE's sound clock is the machine's (8 010 613 Hz
    // over 320, 640 or 1280): a tick that is the VBL of a PAL STE (160 256 cycles) takes a fixed number of samples;
    // a tick from an MFP timer, about as many.
    bool dmaSetup() {
        if (mixYm) return ymMixSetup();
        dmaRate = std::clamp(src.dmaMixRate, 0, 2);
        for (;; --dmaRate) {
            const double div = double(1280 >> dmaRate);
            double samples;
            if (std::fabs(vblHz - 50) < 1e-9) samples = 160256.0 / div;
            else if (std::fabs(vblHz - 60) < 1e-9) samples = 133604.0 / div;  // NTSC VBL, on its own clock
            else samples = 8010613.0 / div / (mfpQuantize(vblHz).prescaler ? mfpQuantize(vblHz).hz() : vblHz);
            dmaWords = uint32_t(std::llround(samples / 2 * 65536));
            dmaLongest = 2 * int((dmaWords + 0xffff) >> 16);
            if (dmaLongest <= kSyrDmaBuffer) break;
            if (dmaRate == 0) {
                error = "The replay rate is too low for the DMA mix (a tick's buffer does not fit).";
                return false;
            }
            rep.add("Rate of the DMA mix lowered: a tick's buffer did not fit");
        }
        for (int k = 0; k < kSyrDmaTracks; ++k)
            dmaTrackSound[size_t(k)] = (trackMask >> (kSyrDmaTrack0 + k)) & 1u ? dmaSoundOf(kSyrDmaTrack0 + k, 0, 0) : 0;
        return true;
    }
    // Sample Mix YM: timer A at the rate of the mix (ymMixHz), halved until a tick's buffer fits; its samples per
    // tick counted as for the DMA.
    bool ymMixSetup() {
        double hz = std::clamp<double>(g0.ymMixHz, ymengine::kYmMixHzMin, ymengine::kYmMixHzMax);
        for (;; hz /= 2) {
            mixTimer = ymengine::mfpQuantize(hz);
            mixHz = mixTimer.hz();
            double samples;
            if (std::fabs(vblHz - 50) < 1e-9) samples = mixHz * 160256.0 / 8010613.0;
            else if (std::fabs(vblHz - 60) < 1e-9) samples = mixHz * 133604.0 / 8010613.0;
            else samples = mixHz / (mfpQuantize(vblHz).prescaler ? mfpQuantize(vblHz).hz() : vblHz);
            dmaWords = uint32_t(std::llround(samples / 2 * 65536));
            dmaLongest = 2 * int((dmaWords + 0xffff) >> 16);
            if (dmaLongest <= kSyrDmaBuffer) break;
            if (hz < ymengine::kYmMixHzMin) {
                error = "The replay rate is too low for the Sample Mix (a tick's buffer does not fit).";
                return false;
            }
            rep.add("Rate of the Sample Mix halved: a tick's buffer did not fit");
        }
        for (int k = 0; k < kSyrDmaTracks; ++k)
            dmaTrackSound[size_t(k)] = (trackMask >> (kSyrDmaTrack0 + k)) & 1u ? dmaSoundOf(kSyrDmaTrack0 + k, 0, 0) : 0;
        return true;
    }
    int dmaSoundOf(int t, int ins, uint32_t offset) {
        const TrackPatch* x = insPatch(ins);
        const TrackPatch& p = x ? *x : trackPatch(t);
        const int k = p.dmaSlot >= 0 ? std::min<int>(p.dmaSlot, kDmaSlotsMax - 1) : t - kSyrDmaTrack0;
        const DmaSlot d = dmaSlot(k);
        const SampleSpan part = sampleSpan(d.start, d.end, dmaFrames(k));
        const uint64_t start = uint64_t(part.start) + offset;
        const bool empty = start >= part.end;
        const double detune = detuneOf(p);
        const auto key = std::make_tuple(k, uint32_t(std::min<uint64_t>(start, part.end)), std::lround(detune * 100000));
        if (const auto it = dmaIndex.find(key); it != dmaIndex.end()) return it->second;
        if (dmaSounds.size() >= size_t(kSyrDmaMaxSounds)) {
            rep.add("More than 256 different DMA sounds: the others play the first one");
            return 0;
        }
        if (p.ornamentOn && p.ornamentLength > 0) rep.add("Table of a DMA track's sound not played");
        if (p.vibratoOn) rep.add("Vibrato of a DMA track's sound not played");
        if (p.attackMs > 0 || p.decayMs > 0 || p.sustainPct < 100 || p.releaseMs > 0)
            rep.add("ADSR of a DMA track's sound not played");
        if (d.stereo) rep.add("Stereo DMA sample played in mono");
        DmaSound sd;
        sd.slot = k;
        sd.start = std::get<1>(key);
        sd.length = empty ? 0 : uint32_t(part.end - start);
        sd.loop = d.loop && !empty;
        sd.detune = detune;
        dmaSounds.push_back(sd);
        return dmaIndex[key] = int(dmaSounds.size() - 1);
    }
    // The step of a note of a sound (applyPitch() of a DMA voice, at the rate of its slot), samples of the sound
    // per sample of the mix in 16.16; a tick moves by less than 32768 samples.
    uint32_t dmaStep(const DmaSound& sd, int note) const {
        const DmaSlot d = dmaSlot(sd.slot);
        const double rootHz = noteHz(double(d.root)) * std::pow(2.0, -d.cents / 1200);
        const double ratio = mixYm ? ymengine::kDmaRateHz[d.rate] / mixHz : std::exp2(double(d.rate) - dmaRate);
        const double step = noteHz(note + sd.detune, g0.a4Hz) / rootHz * ratio;
        const double top = double((uint64_t(32767) << 16) / uint64_t(dmaLongest));
        return uint32_t(std::clamp(std::round(step * 65536), 1.0, top));
    }
    size_t dmaStream(int t, const SeqLane* l, int len, int vin = 15) {
        if (!l) return 0;
        vin = volInOf(*l, vin);
        const auto key = std::make_tuple(t, l, len, vin);
        if (const auto it = streams.find(key); it != streams.end()) return it->second;
        const int oct = src.tracks[size_t(t)].seq.octave;
        std::vector<std::vector<uint8_t>> all(static_cast<size_t>(len));
        for (int st = 0; st < len; ++st) {
            std::vector<uint8_t>& f = all[size_t(st)];
            const size_t i = size_t(st);
            const int rel = l->pat[i];
            const int note = rel >= 0 ? std::clamp((seqOctave(l->oct[i], oct) + 1) * 12 + rel, 0, 127) : -1;
            const uint16_t off = l->cmdAt(SeqCmd::Offset, st);
            if (note >= 0) {
                const int snd = dmaSoundOf(t, l->ins[i], uint32_t(seqCmdParam(off)) * kOffsetCmdFrames);
                DmaSound& sd = dmaSounds[size_t(snd)];
                sd.lo = std::min(sd.lo, note), sd.hi = std::max(sd.hi, note);
                f.push_back(uint8_t(note));
                if (snd != dmaTrackSound[size_t(t - kSyrDmaTrack0)]) {
                    f.push_back(kSyrIns);
                    f.push_back(uint8_t(snd));
                }
            }
            const bool held = note >= 0 || l->tie[i];
            const int vol = seqVolAt(*l, st, vin);  // the level in force on a held step
            if (held) dmaVols[size_t(t - kSyrDmaTrack0)] |= uint16_t(1u << vol);
            if (vol != 15 && held) {
                f.push_back(kSyrVol);
                f.push_back(uint8_t(vol));
            }
            if (l->tie[i]) f.push_back(kSyrTie);
            if (l->rtg[i] > 0 && note >= 0 && rtg) {  // RTG: the note struck again, at 0.92 of its level
                f.push_back(kSyrRtg);
                f.push_back(uint8_t(std::min<int>(l->rtg[i], 3)));
                dmaRtgVols[size_t(t - kSyrDmaTrack0)] |= uint16_t(1u << vol);
            }
            const size_t next = size_t((st + 1) % len);
            const bool tiedNext = l->tie[next] && l->pat[next] < 0;
            if (l->gat[i] && (note >= 0 || (l->tie[i] && !tiedNext))) {
                const int g = std::min(65535, int(std::lround(l->gat[i] / 100.0 * 32768)));
                f.push_back(kSyrGat);
                f.push_back(uint8_t(g >> 8));
                f.push_back(uint8_t(g & 0xff));
            }
            for (int k = 1; k <= kSeqCmdKinds; ++k) {
                const SeqCmd kind = SeqCmd(k);
                const uint16_t c = l->cmdAt(kind, st);
                if (!c || kind == SeqCmd::Tempo || kind == SeqCmd::Offset) continue;
                if (lmcCmd(kind) && tone) continue;
                if (kind == SeqCmd::Speed || kind == SeqCmd::Sync || kind == SeqCmd::Cut) {
                    f.push_back(kind == SeqCmd::Speed ? kSyrSpeed : kind == SeqCmd::Sync ? kSyrSync : kSyrCut);
                    f.push_back(uint8_t(seqCmdParam(c)));
                } else if (kind == SeqCmd::Delay) {  // Dxx: the step at tick xx; the STYF routines
                    if (seqCmdParam(c) && rtg) {
                        f.push_back(kSyrDelay);
                        f.push_back(uint8_t(std::min(seqCmdParam(c), 255)));
                    }
                } else {
                    rep.add(std::string("Command ") + kSeqCmdLetters[size_t(k)] + "xx not played on a DMA track");
                }
            }
            if (l->mix[i] && held) rep.add("SRC row not played on a DMA track");
            if (l->slide[i]) rep.add("SLD (slide) not played");
            if (l->fx[i]) rep.add("GEN row not played");
            if (l->rtg[i] && note >= 0 && !rtg) rep.add("RTG (retrigger) not played");
            if (l->cnd[i]) rep.add("CND (condition) not played: the step always plays");
            if (l->afl[i]) rep.add("ARP row not played");
            for (const auto& vp : l->vpat)
                if (vp[i] >= 0) {
                    rep.add("Chord voices not played (one channel per track)");
                    break;
                }
        }
        return streams[key] = pack(all);
    }
    // The block of the DMA tracks; the offsets of the samples are written by writeDmaSamples().
    size_t writeDma() {
        // The volume tables: each level a VOL played on a track gives, 16 of them at most.
        std::array<std::array<int, 16>, kSyrDmaTracks> gain{}, gainRtg{};  // (the hits of RTG: 0.92)
        std::vector<int> levels;
        // Sample Mix YM: each track adds its byte × 64 / ymMix at full volume, as MVOL of the ST trackers.
        const double main = mixYm ? 64.0 / std::max<int>(1, g0.ymMix) : 1.0;
        for (int k = 0; k < kSyrDmaTracks; ++k) {
            const bool on = (trackMask >> (kSyrDmaTrack0 + k)) & 1u;
            const double lv = on ? std::clamp(src.tracks[size_t(kSyrDmaTrack0 + k)].mix.level, 0.0, 1.0) : 0;
            for (int v = 0; v < 16; ++v) {
                const long g = std::lround(lv * main * v / 15.0 * 32768);
                if (g > 32767 && on && ((dmaVols[size_t(k)] >> v) & 1u))
                    rep.add("Sample Mix main volume louder than the routine plays: the tracks at their full level");
                gain[size_t(k)][size_t(v)] = int(std::min(32767L, g));  // (a MULS)
                if (on && ((dmaVols[size_t(k)] >> v) & 1u) &&
                    std::find(levels.begin(), levels.end(), gain[size_t(k)][size_t(v)]) == levels.end())
                    levels.push_back(gain[size_t(k)][size_t(v)]);
                gainRtg[size_t(k)][size_t(v)] = int(std::min(32767L, std::lround(lv * main * v / 15.0 * 0.92 * 32768)));
                if (on && ((dmaRtgVols[size_t(k)] >> v) & 1u) &&
                    std::find(levels.begin(), levels.end(), gainRtg[size_t(k)][size_t(v)]) == levels.end())
                    levels.push_back(gainRtg[size_t(k)][size_t(v)]);
            }
        }
        std::sort(levels.begin(), levels.end());
        if (levels.size() > size_t(kSyrDmaVolumes)) {  // 16 even levels up to the loudest
            const int top = levels.back();
            levels.clear();
            for (int v = 0; v < kSyrDmaVolumes; ++v) levels.push_back(int(std::lround(top * v / 15.0)));
            rep.add("Levels of the DMA tracks rounded to 16 volumes");
        }
        levels.resize(size_t(kSyrDmaVolumes), levels.empty() ? 0 : levels.back());
        o.even();
        const size_t at = o.here();
        o.put16(52, int(at));
        if (mixYm) {
            o.u8(mixTimer.prescaler);
            o.u8(uint8_t(mixTimer.data & 0xff));  // (256 is 0)
        } else {
            o.u16(0x80 | dmaRate);
        }
        o.u32(dmaWords);
        o.u16(dmaLongest);
        o.u16(int(dmaSounds.size()));
        for (const int snd : dmaTrackSound) o.u16(snd);
        for (int k = 0; k < kSyrDmaTracks; ++k)
            o.u16(std::clamp(int(std::lround(src.tracks[size_t(kSyrDmaTrack0 + k)].seq.gate * 32768)), 0, 65535));
        const auto nearest = [&](int g) {
            int best = 0;
            for (int j = 1; j < kSyrDmaVolumes; ++j)
                if (std::abs(levels[size_t(j)] - g) < std::abs(levels[size_t(best)] - g)) best = j;
            return best;
        };
        // (the high nibble: the volume table of the hits of RTG after the first)
        for (int k = 0; k < kSyrDmaTracks; ++k)
            for (int v = 0; v < 16; ++v)
                o.u8(nearest(gain[size_t(k)][size_t(v)]) |
                     ((dmaRtgVols[size_t(k)] >> v) & 1u ? nearest(gainRtg[size_t(k)][size_t(v)]) << 4 : 0));
        for (const int g : levels) o.u16(g);
        // The sounds, their step tables after them.
        const size_t recs = o.here();
        o.b.resize(o.b.size() + dmaSounds.size() * kSyrDmaSoundSize, 0);
        for (size_t k = 0; k < dmaSounds.size(); ++k) {
            DmaSound& sd = dmaSounds[k];
            const size_t r = recs + k * kSyrDmaSoundSize;
            o.put16(r + 4, int(sd.length >> 16));
            o.put16(r + 6, int(sd.length & 0xffff));
            o.put16(r + 8, sd.loop ? 1 : 0);
            o.b[r + 12] = uint8_t(sd.slot);
            o.put16(r + 16, int(sd.start >> 16));
            o.put16(r + 18, int(sd.start & 0xffff));
            if (sd.lo > sd.hi || !sd.length) continue;
            o.put16(r + 10, int(o.here() - 4 * size_t(sd.lo)));
            for (int n = sd.lo; n <= sd.hi; ++n) {
                const uint32_t step = dmaStep(sd, n);
                sd.maxStep = std::max(sd.maxStep, step);
                o.u32(step);
            }
        }
        return at;
    }
    // The samples after the score: a sound without loop reads in the part of its slot, written once and followed by
    // silence; a looped one has its own copy from its first sample, followed by its start again.
    void writeDmaSamples(size_t dmaAt) {
        const auto mono = [&](int slot, uint32_t frame) {
            const std::span<const int8_t> d = src.dma[size_t(slot)];
            if (!dmaSlot(slot).stereo) return int(d[frame]);
            return (int(d[2 * size_t(frame)]) + int(d[2 * size_t(frame) + 1])) >> 1;
        };
        const auto pad = [&](const DmaSound& sd) { return uint32_t((uint64_t(sd.maxStep) * uint64_t(dmaLongest)) >> 16) + 2; };
        const auto place = [&](size_t k, uint32_t at) {
            const size_t r = dmaAt + kSyrDmaSounds + k * kSyrDmaSoundSize;
            o.put16(r, int(at >> 16));
            o.put16(r + 2, int(at & 0xffff));
        };
        std::map<int, std::pair<uint32_t, uint32_t>> plain;  // slot -> first frame, silence after the end
        for (const DmaSound& sd : dmaSounds) {
            if (!sd.length || sd.loop || sd.lo > sd.hi) continue;
            const auto it = plain.find(sd.slot);
            if (it == plain.end()) plain[sd.slot] = {sd.start, pad(sd)};
            else it->second = {std::min(it->second.first, sd.start), std::max(it->second.second, pad(sd))};
        }
        for (const auto& [slot, part] : plain) {
            const DmaSlot d = dmaSlot(slot);
            const uint32_t end = sampleSpan(d.start, d.end, dmaFrames(slot)).end;
            const uint32_t at = uint32_t(o.here());
            for (uint32_t f = part.first; f < end; ++f) o.u8(mono(slot, f) & 0xff);
            for (uint32_t f = 0; f < part.second; ++f) o.u8(0);
            for (size_t k = 0; k < dmaSounds.size(); ++k) {
                const DmaSound& sd = dmaSounds[k];
                if (sd.slot == slot && sd.length && !sd.loop && sd.lo <= sd.hi) place(k, at + (sd.start - part.first));
            }
        }
        for (size_t k = 0; k < dmaSounds.size(); ++k) {
            const DmaSound& sd = dmaSounds[k];
            if (!sd.length || !sd.loop || sd.lo > sd.hi) continue;
            place(k, uint32_t(o.here()));
            const uint32_t n = pad(sd);
            for (uint32_t f = 0; f < sd.length + n; ++f) o.u8(mono(sd.slot, sd.start + f % sd.length) & 0xff);
        }
        o.even();
    }
    // The routine adds the eight tracks without clipping: the model plays each Song once, and the gains of the
    // volume tables are lowered until its mix stays within the 8 bits of the STE.
    void dmaHeadroom(size_t dmaAt) {
        double scale = 1;
        std::array<int, kSyrDmaVolumes> g0s{};
        for (int v = 0; v < kSyrDmaVolumes; ++v) g0s[size_t(v)] = syrU16(o.b, dmaAt + 170 + 2 * size_t(v));
        int busiest = 0;
        for (int pass = 0; pass < 8; ++pass) {
            int lo = 0, hi = 0;
            for (int n = 1; n <= int(src.songs.size()); ++n) {
                ReplayModel model(o.b);
                if (!model.init(n, true)) continue;
                for (int tick = 0; tick < 2'000'000 && !model.ended(); ++tick) model.tick();
                lo = std::min(lo, model.dmaLow());
                hi = std::max(hi, model.dmaHigh());
                busiest = std::max(busiest, model.dmaBusiest());
            }
            if (lo >= -128 && hi <= 127) break;
            scale *= std::min(hi > 127 ? 127.0 / hi : 1.0, lo < -128 ? -128.0 / lo : 1.0) * 0.995;
            for (int v = 0; v < kSyrDmaVolumes; ++v) o.put16(dmaAt + 170 + 2 * size_t(v), int(g0s[size_t(v)] * scale));
        }
        if (scale < 1 && mixYm)
            rep.add("Sample Mix lowered to fit 8 bits (the routine adds the tracks without clipping, the table does not "
                    "clip them as the engine does)");
        else if (scale < 1)
            rep.add("DMA mix lowered to fit the 8 bits of the STE (the tracks are added without clipping)");
        // The mix on an 8 MHz 68000: about 55 cycles per voice and per sample of the buffer, as the tests of the
        // routine measure it, and for the YM about 300 more per sample for the interrupt of timer A that plays it. A
        // module whose busiest tick takes more than four fifths of the tick is reported.
        const double share = double(dmaLongest) * (55 * busiest + (mixYm ? 300 : 0)) / (8010613.0 / vblHz);
        if (share > 0.8 && mixYm)
            rep.add("Sample Mix over the machine's time: " + std::to_string(busiest) + " voices at once at " +
                    std::to_string(int(std::lround(mixHz))) + " Hz take about " +
                    std::to_string(int(std::lround(share * 100))) + " % of a tick (a lower rate of the mix, fewer voices)");
        else if (share > 0.8)
            rep.add("DMA mix over the machine's time: " + std::to_string(busiest) + " voices at once at " +
                    std::to_string(int(kDmaRateHz[size_t(dmaRate)])) + " Hz take about " +
                    std::to_string(int(std::lround(share * 100))) + " % of a tick (a lower rate of the mix, fewer voices)");
    }

    // ------------------------------------------------------------------------------------------ Order list
    struct Item {
        int pattern;  // index, or kSeqRestPattern + steps
        int bpm;
        bool noteOff;
        // Reached by a jump back (a Loop entry, the Song's loop): the tempo of the BPM rows before it (0: none), as the
        // engine takes it up (songTempoAt); -1 otherwise (bug review 26/11/2026).
        int back = -1;
        // Ticks: the speed of the Sxx before it (0 or more: the engine's songSpeedAt); -1 otherwise.
        int speedBack = -1;
    };
    // VOL: the patterns played in order, each track's level in force carried from one to the next. A
    // pattern's streams are written once, with the level of the first time it plays; a pattern that a note is held
    // into at another level later is reported.
    bool volTrack(int t) const {
        return (trackMask & (1u << t)) && !(t < kSyrTracks && (ownLen[size_t(t)] || divQ[size_t(t)]));
    }
    void walkVolIn(const SeqData& d, const std::vector<Item>& first, const std::vector<Item>& loop) {
        VolIn now;
        now.fill(15);
        const auto play = [&](const Item& it) {
            if (it.pattern >= kSeqRestPattern || it.noteOff) now.fill(15);
            if (it.pattern >= kSeqRestPattern) return;
            const SeqPattern& p = d.patterns[size_t(it.pattern)];
            const int steps = std::clamp(p.steps, 1, kSeqSteps);
            const auto [e, fresh] = volIn.try_emplace({&d, it.pattern}, now);
            for (int t = 0; t < kTracks; ++t) {
                const SeqLane* l = p.lanes[size_t(t)].get();
                if (!l || !volTrack(t)) {
                    now[size_t(t)] = 15;
                    continue;
                }
                if (!fresh && volInOf(*l, e->second[size_t(t)]) != volInOf(*l, now[size_t(t)]))
                    rep.add("VOL of a note held over from another pattern: the level of the first time the pattern plays");
                now[size_t(t)] = uint8_t(seqVolAt(*l, steps - 1, e->second[size_t(t)]));
            }
        };
        for (const Item& it : first) play(it);
        for (int pass = 0; pass < 2; ++pass)  // (the second pass: what the loop comes back with)
            for (const Item& it : loop) play(it);
    }
    // The Song walked as the engine walks it (songArm, songOnWrap, songNext): `first` the first pass, `loop` the pass
    // after its restart point.
    bool orderList(const SeqData& d, std::vector<Item>& first, std::vector<Item>& loop, int speed0) {
        const auto& song = d.song;
        const int size = int(song.size());
        int songFirst = -1;
        for (int k = 0; k < size; ++k)
            if (song[size_t(k)].kind != SeqSongKind::Loop) {
                songFirst = k;
                break;
            }
        if (songFirst < 0) return false;
        int loopAt = -1, loopCount = 0;
        auto entryPattern = [&](int e) {
            const SeqSongEntry& x = song[size_t(e)];
            if (x.kind == SeqSongKind::Rest || x.kind == SeqSongKind::NoteOff)
                return kSeqRestPattern + std::clamp<int>(x.arg, 1, kSeqSteps);
            return std::clamp<int>(x.pattern, 0, kSeqPatterns - 1);
        };
        auto loopTarget = [&](int e) {
            int floor = 0;
            for (int k = e - 1; k >= 0; --k)
                if (song[size_t(k)].kind == SeqSongKind::Loop) {
                    floor = k + 1;
                    break;
                }
            const int t = std::max(floor, e - std::max<int>(1, song[size_t(e)].arg));
            return t < e ? t : -1;
        };
        auto next = [&](int from, bool& wrapped) {
            int pos = from;
            for (int guard = 0; guard < 2 * size + 2; ++guard) {
                if (pos >= size) {
                    wrapped = true;
                    loopAt = -1;
                    loopCount = 0;
                    pos = std::clamp<int>(d.songRestart, 0, size - 1);
                    continue;
                }
                const SeqSongEntry& e = song[size_t(pos)];
                if (e.kind != SeqSongKind::Loop) return pos;
                const int target = loopTarget(pos);
                if (target >= 0 && loopAt != pos) {
                    loopAt = pos;
                    loopCount = 0;
                }
                if (target >= 0 && loopCount < std::max<int>(1, e.repeats)) {
                    ++loopCount;
                    pos = target;
                } else {
                    if (loopAt == pos) {
                        loopAt = -1;
                        loopCount = 0;
                    }
                    ++pos;
                }
            }
            return -1;
        };
        // The engine's songTempoAt(entry, last step): the last BPM row of the entries up to `entry`, back to one of a
        // tempo of its own (0).
        auto tempoAt = [&](int entry) {
            for (int j = std::min(entry, size - 1); j >= 0; --j) {
                const SeqSongEntry& x = song[size_t(j)];
                if (x.kind == SeqSongKind::Loop) continue;
                if (const int pat = entryPattern(j); pat < kSeqPatterns) {
                    const SeqPattern& p = d.patterns[size_t(pat)];
                    for (int s = std::clamp(p.steps, 1, kSeqSteps) - 1; s >= 0; --s)
                        if (p.bpm[size_t(s)] >= kTempoCmdMin) return int(p.bpm[size_t(s)]);
                }
                if (x.bpm > 0) return 0;
            }
            return 0;
        };
        // The engine's songSpeedAt(entry, last step), on the streams written: the last Sxx of the entries up to `entry`
        // (the last stream winning, as the routine reads them), back to an entry of a TK of its own; none: the song's
        // speed.
        auto speedAt = [&](int entry) {
            for (int j = std::min(entry, size - 1); j >= 0; --j) {
                const SeqSongEntry& x = song[size_t(j)];
                if (x.kind == SeqSongKind::Loop) continue;
                if (const int pat = entryPattern(j); pat < kSeqPatterns) {
                    const SeqPattern& p = d.patterns[size_t(pat)];
                    for (int s = std::clamp(p.steps, 1, kSeqSteps) - 1; s >= 0; --s)
                        for (int t = kSyrDmaTrack0 + kSyrDmaTracks - 1; t >= 0; --t) {
                            if (!volTrack(t)) continue;  // at the Song's step, as the engine (review)
                            const SeqLane* l = p.lanes[size_t(t)].get();
                            if (const int v = l ? seqCmdParam(l->cmdAt(SeqCmd::Speed, s)) : 0; v > 0)
                                return std::min(v, kSpeedMax);
                        }
                }
                if (x.speed > 0) return std::min<int>(x.speed, kSpeedMax);
            }
            return std::clamp(speed0, 1, kSpeedMax);
        };
        auto play = [&](int e, std::vector<Item>& out, bool back) {
            const SeqSongEntry& x = song[size_t(e)];
            const int reps = std::max<int>(1, x.repeats);
            for (int r = 0; r < reps; ++r)
                out.push_back({entryPattern(e), x.bpm, r == 0 && x.kind == SeqSongKind::NoteOff,
                               r == 0 && back ? tempoAt(e - 1) : -1, r == 0 && back ? speedAt(e - 1) : -1});
        };
        constexpr size_t kMaxItems = 8192;
        int pos = songFirst;
        bool wrapped = false, back = false;
        while (!wrapped) {
            play(pos, first, back);
            if (first.size() > kMaxItems) return false;
            const int asked = pos + 1;
            pos = next(asked, wrapped);
            if (pos < 0) return false;
            back = pos < asked;
        }
        wrapped = false;
        while (!wrapped) {
            play(pos, loop, back);
            if (loop.size() > kMaxItems) return false;
            const int asked = pos + 1;
            pos = next(asked, wrapped);
            if (pos < 0) return false;
            back = pos < asked;
        }
        return true;
    }

    // ---------------------------------------------------------------------------------------------- Write
    bool write() {
        if (src.songs.empty() || !src.songs[0].data) {
            error = "No Song to write.";
            return false;
        }
        if (src.songs.size() > size_t(kSyrMaxSongs)) {
            error = "Too many Songs (99 at most).";
            return false;
        }
        if (src.tracks.size() < size_t(kTracks)) {
            error = "Missing track settings.";
            return false;
        }
        g0 = src.songs[0].global;
        if (g0.mode != VoiceMode::Authentic3) {
            error = "The 68000 replay plays the Authentic 3ch mode only.";
            return false;
        }
        vblMilli = std::max<uint32_t>(1, g0.vblMilliHz ? g0.vblMilliHz : g0.vblHz * 1000);
        if (vblMilli % 1000 != 0) rep.add("Replay rate rounded to a whole number of Hz");
        vblMilli = std::max<uint32_t>(1000, (vblMilli + 500) / 1000 * 1000);
        vblHz = vblMilli / 1000.0;
        if (std::fabs(g0.a4Hz - kA4Hz) > 1e-9) rep.add("Tuning A4 other than 440 Hz: the periods are those of the tuning");
        // Frames played: the cadence of the first Song, with the Ticks timing; the STYF routines play it.
        const bool framesOn = g0.framesOn() && g0.timing == ymengine::SeqTiming::Ticks;
        if (framesOn) rtg = true;
        bank = &src.songs[0].data->pitchTables;
        bankNeeded.assign(size_t(bankCount()), false);
        for (size_t k = 1; k < src.songs.size(); ++k)
            if (src.songs[k].data && src.songs[k].data->pitchTables != *bank)
                rep.add("Pitch tables of a Song other than the first one's: the first one's");
        for (size_t k = 1; k < src.songs.size(); ++k) {
            const GlobalParams& gk = src.songs[k].global;
            const bool on = gk.framesOn() && gk.timing == ymengine::SeqTiming::Ticks;
            if (on != framesOn || (on && (gk.framesPlayed != g0.framesPlayed || gk.framesOf != g0.framesOf ||
                                          gk.framesStart() != g0.framesStart())))
                rep.add("Frames played of a Song other than the first one's: the first one's");
        }
        // One DMA track per STE; eight sample tracks with Sample Mix to the DMA, mixed by the routine. Sample
        // Mix to the YM (the 68000's mix through the YM's volume table) is not written yet.
        // Sample Mix YM: the tracks of PSG 1, greyed out, do not sound; timer A plays the mix on its channels.
        mixYm = ymengine::steMix(g0.ste) && g0.ymMix > 0;
        const bool steOn = (g0.ste & 1) != 0;
        const int dmaTracks = ymengine::steMix(g0.ste) ? kSyrDmaTracks : 1;
        for (int t = 0; t < kTracks; ++t) {
            const TrackParams& tp = src.tracks[size_t(t)];
            if (!tp.mix.enabled) continue;
            if (mixYm && t <= kSyrDrumTrack) continue;
            if (t < kSyrTracks) {
                trackMask = uint16_t(trackMask | (1u << t));
                // Its own length (polymetry): its streams that many steps, the routine looping on them.
                ownLen[size_t(t)] = tp.seq.length > 0 ? std::min(tp.seq.length, kSeqSteps) : 0;
                // Its own division (polymetry 2), at the resolution of the first Song.
                if (int dp = 1, dq = 1; seqDivision(g0.resolution, tp.seq.division, dp, dq)) {
                    divP[size_t(t)] = dp;
                    divQ[size_t(t)] = dq;
                    for (const auto& sg : src.songs)
                        if (sg.global.resolution != g0.resolution)
                            rep.add("Songs at another resolution: the tracks' own division at that of the first Song");
                }
                if (tp.mix.mute || tp.mix.solo) rep.add("Mute and solo of the mixer ignored");
            } else if (t == kSyrDrumTrack) {
                if (tp.patch.generator == Generator::Digidrum) trackMask = uint16_t(trackMask | (1u << t));
                else rep.add("Digidrum track set to another sound: not played");
                if (tp.seq.length > 0) rep.add("Own length of a track (polymetry) not played");
                if (tp.seq.division >= 0 && tp.seq.division != g0.resolution)
                    rep.add("Own division of a track (polymetry) not played");
                if (tp.mix.mute || tp.mix.solo) rep.add("Mute and solo of the mixer ignored");
            } else if ((steOn || mixYm) && t < kSyrDmaTrack0 + dmaTracks) {
                trackMask = uint16_t(trackMask | (1u << t));
                if (tp.seq.length > 0) rep.add("Own length of a track (polymetry) not played");
                if (tp.seq.division >= 0 && tp.seq.division != g0.resolution)
                    rep.add("Own division of a track (polymetry) not played");
                if (tp.mix.mute || tp.mix.solo) rep.add("Mute and solo of the mixer ignored");
                if (tp.mix.pan != 0) rep.add("Pan of the DMA tracks not played: the mix is mono");
            } else {
                rep.add("Tracks after the Digidrum track not played (DMA tracks: STE machine only)");
            }
        }
        // A Digidrum track takes the channels of the tracks' steps from the Song's: the divisions with it are
        // not played yet.
        if ((trackMask & (1u << kSyrDrumTrack)) && (divQ[0] || divQ[1] || divQ[2])) {
            rep.add("Own division of a track (polymetry) not played with a Digidrum track");
            divP = divQ = {};
        }
        // The STE's bass and treble: its settings, or a bxx or txx command anywhere.
        if (steOn) {
            tone = steToneCmdOf(src.bassDb) != 6 || steToneCmdOf(src.trebleDb) != 6;
            for (const SyrSong& s : src.songs) {
                if (!s.data) continue;
                for (const SeqPattern& p : s.data->patterns)
                    for (int t = 0; t < kSyrDmaTrack0 + kSyrDmaTracks && !lmc; ++t) {
                        const SeqLane* l = (trackMask >> t) & 1u ? p.lanes[size_t(t)].get() : nullptr;
                        for (int st = 0; l && st < kSeqSteps; ++st)
                            for (size_t k = 0; k < kLmcCmds.size(); ++k) {
                                const bool on = l->cmdAt(kLmcCmds[k], st) != 0;
                                tone = tone || on;
                                lmc = lmc || (on && k >= 2);
                            }
                    }
            }
            if (tone) trackMask = uint16_t(trackMask | (1u << kSyrToneTrack));
        }
        if (dmaOn() && !dmaSetup()) return false;
        // RTG on the channel tracks: the levels of their hits after the first, in a table of their own.
        for (const SyrSong& s : src.songs)
            for (int k = 0; s.data && k < kSeqPatterns; ++k)
                for (int t = 0; t < kSyrTracks; ++t)
                    if (const SeqLane* l = (trackMask >> t) & 1u ? s.data->patterns[size_t(k)].lanes[size_t(t)].get() : nullptr)
                        for (int st = 0; st < kSeqSteps; ++st) {
                            rtg = rtg || l->rtg[size_t(st)] > 0 || l->slide[size_t(st)];
                            // Dxx: the delayed steps of the STYF routines
                            if (const uint16_t c = l->cmdAt(SeqCmd::Delay, st); c && seqCmdParam(c)) rtg = true;
                            // Jxx on: the arpeggios of the STYF routines
                            if (const uint16_t c = l->cmdAt(SeqCmd::Arpeggiator, st); c && seqCmdParam(c)) rtg = arpUsed = true;
                            // Mxx with a table of the bank: the pitch tables of the STYF routines
                            if (const uint16_t c = l->cmdAt(SeqCmd::Mod, st); c && modOf(c) >= 2) rtg = bankUsed = true;
                            // a VOL below 15 taking its steps off: the STYF routines
                            if (subTrack(t) && seqVol(l->vol[size_t(st)]) < 15) rtg = volSub = true;
                            // a vxx: the STYF routines, the tables of both Step volumes
                            if (l->cmdAt(SeqCmd::VolMode, st)) {
                                rtg = volSub = true;
                                volModeTracks = uint8_t(volModeTracks | 1u << t);
                            }
                            anyRtg = anyRtg || l->rtg[size_t(st)] > 0;
                            if (l->slide[size_t(st)] || l->slc[size_t(st)])
                                curvesUsed = uint16_t(curvesUsed | 1u << std::min<int>(l->slc[size_t(st)], kSlideCurves - 1));
                        }
        // Dxx on the Digidrum track or on a DMA track: the STYF routines too.
        for (const SyrSong& s : src.songs)
            for (int k = 0; s.data && k < kSeqPatterns; ++k)
                for (int t = kSyrDrumTrack; t < kSyrDmaTrack0 + kSyrDmaTracks; ++t)
                    if (const SeqLane* l = (trackMask >> t) & 1u ? s.data->patterns[size_t(k)].lanes[size_t(t)].get() : nullptr)
                        for (int st = 0; st < kSeqSteps && !rtg; ++st) {
                            if (const uint16_t c = l->cmdAt(SeqCmd::Delay, st); c && seqCmdParam(c)) rtg = true;
                            // RTG on a DMA track: the STYF routines
                            if (t >= kSyrDmaTrack0 && l->rtg[size_t(st)] > 0 && l->pat[size_t(st)] >= 0) rtg = true;
                        }
        // A sound LFO or echo: the STYF routines, whatever plays it.
        for (int t = kSyrDrumTrack; t < kSyrDmaTrack0 + kSyrDmaTracks; ++t)
            if ((trackMask >> t) & 1u && trackPatch(t).echo.on)
                rep.add(t == kSyrDrumTrack ? "Echo of the Digidrum track not played" : "Echo of the DMA tracks not played");
        const auto fxSound = [&](const TrackPatch& p) {
            rtg = rtg || lfoOf(p) || echoRepeats(p) > 0 || (genOf(p) == kSyrGenBuzz && p.ymPad) ||
                  p.chipVib.active();  // chip vibrato: the STYF routines
            const int drop = std::clamp<int>(p.echo.drop, 0, kEchoDropMax);
            for (int k = 1; k <= echoRepeats(p); ++k) echoDrops = uint16_t(echoDrops | 1u << (k * drop));
        };
        for (int t = 0; t < kSyrTracks; ++t)
            if ((trackMask >> t) & 1u) fxSound(trackPatch(t));
        for (int k = 1; src.instruments && k <= kInstruments; ++k)
            if (const TrackPatch* x = insPatch(k)) fxSound(*x);
        // The sounds a GEN row derives (stream()): their echo and LFOs too, known before the header and the echo
        // tables are written (review 22/11/2026, R49).
        for (const SyrSong& s : src.songs)
            for (int k = 0; s.data && k < kSeqPatterns; ++k)
                for (int t = 0; t < kSyrTracks; ++t)
                    if (const SeqLane* l = (trackMask >> t) & 1u ? s.data->patterns[size_t(k)].lanes[size_t(t)].get() : nullptr)
                        for (size_t i = 0; i < size_t(kSeqSteps); ++i)
                            if (const int g = genRowOf(*l, i); g >= 0 && l->pat[i] >= 0) {
                                const TrackPatch* x = insPatch(l->ins[i]);
                                TrackPatch derived = x ? *x : trackPatch(t);
                                derived.generator = Generator(g);
                                fxSound(derived);
                            }
        for (int t = 0; t < kSyrTracks; ++t) {
            trackSound[size_t(t)] = soundOf(trackPatch(t), &src.tracks[size_t(t)].arp);
        }

        // Header, filled at the end.
        o.b.assign(kSyrHeaderSize, 0);
        if (bankUsed) {  // the offsets of the bank's tables, filled once they are written
            o.b[73] = uint8_t(bankCount());
            o.b.resize(kSyrHeaderSize + 2 * size_t(bankCount()), 0);
        }
        o.b[0] = 'S';
        o.b[1] = 'Y';
        o.b[2] = 'R';
        o.b[3] = kSyrVersion;
        const bool poly = ownLen[0] || ownLen[1] || ownLen[2];
        const bool div = divQ[0] || divQ[1] || divQ[2];
        o.put16(4, (steOn ? 1 : 0) | (dmaOn() ? 2 : 0) | (tone ? 4 : 0) | (mixYm && dmaOn() ? 8 : 0) | (lmc ? 16 : 0) |
                       (poly ? 32 : 0) | (div ? 64 : 0) | (rtg ? 128 : 0) | (volModeTracks ? 256 : 0));
        for (int t = 0; t < kSyrTracks; ++t) o.put16(58 + 2 * size_t(t), ownLen[size_t(t)]);
        for (int t = 0; t < kSyrTracks; ++t) {
            o.b[64 + 2 * size_t(t)] = uint8_t(divP[size_t(t)]);
            o.b[65 + 2 * size_t(t)] = uint8_t(divQ[size_t(t)]);
        }
        o.b[54] = uint8_t(tone ? steToneCmdOf(src.bassDb) : 6);
        o.b[55] = uint8_t(tone ? steToneCmdOf(src.trebleDb) : 6);
        o.put16(6, int(vblHz));
        if (framesOn) {
            o.b[70] = g0.framesPlayed;
            o.b[71] = g0.framesOf;
            o.b[72] = g0.framesStart();
        }
        o.put16(8, int(src.songs.size()));
        o.put16(20, int(std::lround(kSyrHostRate / vblHz)));
        o.put16(22, int(std::lround(65536.0 * vblHz / kSyrHostRate)));
        o.put16(24, tracksOut());
        o.b[50] = uint8_t(std::min<int>(g0.digidrumChannel[0], 2));
        o.put16(26, trackMask);
        // Digidrum priority Note, with a Digidrum track only.
        o.b[51] = g0.digiNoteFirst && ((trackMask >> kSyrDrumTrack) & 1u) ? 1 : 0;
        for (int t = 0; t < kSyrTracks; ++t) {
            const double gate = src.tracks[size_t(t)].seq.gate;
            o.put16(30 + 2 * size_t(t), std::clamp(int(std::lround(gate * 32768)), 0, 65535));
        }

        // Factors: semitones, fractions, sine.
        o.put16(28, int(o.here()));
        for (int r = 0; r < 12; ++r) o.u16(r ? int(std::lround(65536.0 * std::exp2(-r / 12.0))) : 0);
        for (int f = 0; f < 256; ++f) o.u16(f ? int(std::lround(65536.0 * std::exp2(-f / 3072.0))) : 0);
        for (int k = 0; k < 256; ++k) o.u16(int(std::lround(16384.0 * std::sin(6.283185307179586 * k / 256))) & 0xffff);
        // Semitones: the factor and the shift of 2^(-(n - 60)/12), a whole octave being a shift alone.
        o.put16(42, int(o.here()));
        for (int n = 0; n < 128; ++n) {
            const int q = n / 12, r = n % 12;
            o.u16(r ? int(std::lround(65536.0 * std::exp2(-r / 12.0))) : 32768);
            o.u16(16 + q - 5 - (r ? 0 : 1));
        }
        // Periods of the notes at the machine's chip clock, exact and in 12.4: the tune's own table of notes when
        // it has one, its periods brought to this clock, the 12.4 ones theirs times 16.
        const ymcore::MasterClock clk = this->clk();
        const NoteTable& nt = g0.noteTable;
        const auto tabled = [&](int n) { return double(nt.period[size_t(n)]) * clk.hz() / nt.clockHz; };
        o.put16(14, int(o.here()));
        for (int n = 0; n < 128; ++n) o.u16(tonePeriodFor(noteHz(n, g0.a4Hz), clk, nt, g0.a4Hz));
        o.put16(16, int(o.here()));
        for (int n = 0; n < 128; ++n)
            o.u16(int(std::min(65535.0, jsRound((nt.on() ? tabled(n) : clk.hz() / 16 / noteHz(n, g0.a4Hz)) * 16))));
        // vxx (flag bit 8): first the tables of the other Step volume, those of the notes and of the hits of
        // RTG, 6 × 256 bytes below those of +18 (the routine's slides' block stays 6 × 256 bytes above +18).
        for (int k = 0; volModeTracks && k < 2; ++k)
            for (int t = 0; t < kSyrTracks; ++t) {
                const double lv = std::clamp(src.tracks[size_t(t)].mix.level, 0.0, 1.0);
                for (int sv = 0; sv < 16; ++sv)
                    for (int vol = 0; vol < 16; ++vol) o.u8(attByte(t, sv, vol, lv, k ? 0.92 : 1.0, true));
            }
        // Attenuation of each channel track: [volume of the sound × 16 + VOL].
        o.put16(18, int(o.here()));
        for (int t = 0; t < kSyrTracks; ++t) {
            const double lv = std::clamp(src.tracks[size_t(t)].mix.level, 0.0, 1.0);
            for (int sv = 0; sv < 16; ++sv)
                for (int vol = 0; vol < 16; ++vol) o.u8(attByte(t, sv, vol, lv, 1.0));
        }
        // The hits of RTG after the first (flag bit 7): the level × 0.92, likewise.
        for (int t = 0; rtg && t < kSyrTracks; ++t) {
            const double lv = std::clamp(src.tracks[size_t(t)].mix.level, 0.0, 1.0);
            for (int sv = 0; sv < 16; ++sv)
                for (int vol = 0; vol < 16; ++vol) o.u8(attByte(t, sv, vol, lv, 0.92));
        }
        // The slides (flag bit 7): 14 offsets, one per curve (0: none, the curve computed: Linear, Stepped,
        // Chromatic, Scale-locked, Random walk played Linear), 128 s8 steps of Scale-locked, then the tables of the
        // curves used: 513 s16, the profile at t = i / 512 in 1/16384 of the interval; Period's: log2(1 + i
        // / 512) in 1/16384 octave, the routine's log2 of the periods it slides between.
        if (rtg) {
            const size_t dir = o.here();
            for (int c = 0; c < kSlideCurves; ++c) o.u16(0);
            // Scale-locked: for each note, the step to the nearest degree of the scale (below first at the same
            // distance; none without a scale), slideQuantize()'s.
            const int mask = g0.scaleMask & 0xfff, root = g0.scaleRoot % 12;
            for (int n = 0; n < 128; ++n) {
                int d = 0;
                auto in = [&](int k) { return (mask >> ((((k - root) % 12) + 12) % 12)) & 1; };
                for (int e = 0; mask && e <= 6; ++e) {
                    if (in(n - e)) {
                        d = -e;
                        break;
                    }
                    if (in(n + e)) {
                        d = e;
                        break;
                    }
                }
                o.u8(uint8_t(int8_t(d)));
            }
            // Echo: 15 offsets, one per drop j (0: none), of the volumes of a repeat j steps down, as the
            // table of +18: [track][volume of the sound][VOL], the level × tab1(31 - 2j).
            const size_t echoDir = o.here();
            for (int j = 0; j < 15; ++j) o.u16(0);
            const double top = ymcore::tables::kMixTable[31];
            for (int j = 0; j < 15; ++j) {
                if (!((echoDrops >> j) & 1u)) continue;
                const double down = ymcore::tables::kMixTable[size_t(31 - 2 * j)] / top;
                // (flag bit 8, the other Step volume's 6 × 256 bytes below, as at +18; 3 tables unused between)
                for (int t = volModeTracks ? -2 * kSyrTracks : 0; t < kSyrTracks; ++t) {
                    if (t == 0) o.put16(echoDir + 2 * size_t(j), int(o.here()));
                    const int u = (t + 2 * kSyrTracks) % kSyrTracks;
                    const double lv = std::clamp(src.tracks[size_t(u)].mix.level, 0.0, 1.0);
                    for (int sv = 0; sv < 16; ++sv)
                        for (int vol = 0; vol < 16; ++vol)
                            o.u8(t >= -kSyrTracks && t < 0 ? 0 : attByte(u, sv, vol, lv, down, t < 0));
                }
            }
            for (int c = 0; c < kSlideCurves; ++c) {
                const SlideCurve cv = SlideCurve(c);
                if (!((curvesUsed >> c) & 1u) || cv == SlideCurve::Linear || cv == SlideCurve::Stepped ||
                    cv == SlideCurve::Chromatic || cv == SlideCurve::ScaleLocked || cv == SlideCurve::RandomWalk)
                    continue;
                o.put16(dir + 2 * size_t(c), int(o.here()));
                for (int i = 0; i <= 512; ++i) {
                    const double sh = cv == SlideCurve::Period ? std::log2(1 + i / 512.0)
                                                               : slideShape(i / 512.0, cv, 0, g0.slideTable);
                    o.u16(int(std::lround(std::clamp(sh, -1.99, 1.99) * 16384)) & 0xffff);
                }
            }
        }

        // Songs.
        std::vector<size_t> songAt;
        std::vector<std::pair<size_t, std::pair<const SeqData*, int>>> patRefs;  // where to write the offset of a pattern
        for (const SyrSong& s : src.songs) {
            if (!s.data) {
                error = "A Song without data.";
                return false;
            }
            std::vector<Item> first, loop;
            if (!orderList(*s.data, first, loop, s.global.speed)) {
                error = "A Song without a pattern to play, or too long once its repeats are unrolled.";
                return false;
            }
            walkVolIn(*s.data, first, loop);
            const GlobalParams& g = s.global;
            const bool ticks = g.timing == SeqTiming::Ticks;
            if (g.timing == SeqTiming::Bpm && std::fabs(g.swing - 50) > 1e-9) rep.add("Swing not played");
            if (g.seqClock != SeqClock::Internal) rep.add("Sequencer clock other than Free run: played at its tempo");
            o.even();
            songAt.push_back(o.here());
            o.u8(g.timing == SeqTiming::Ticks ? 0 : 1);
            o.u8(std::clamp<int>(g.speed, 1, kSpeedMax));
            const int glen = std::clamp<int>(g.grooveLength, 1, kGrooveSteps);
            o.u8(glen);
            o.u8(0);
            for (int k = 0; k < kGrooveSteps; ++k) o.u8(std::min<int>(g.groove[size_t(k)], kGrooveMax));
            const double spb = kStepsPerBeat[std::min<size_t>(g.resolution, kSeqResolutions - 1)];
            o.u32(uint32_t(std::llround(60.0 * vblHz * 65536.0 / spb)));
            o.u32(uint32_t(std::llround(60.0 * vblHz * 65536.0 / (std::max(1.0, g.tempo) * spb))));
            o.u16(int(first.size() + loop.size()));
            o.u16(int(first.size()));
            for (const std::vector<Item>* list : {&first, &loop})
                for (const Item& it : *list) {
                    patRefs.push_back({o.here(), {s.data, it.pattern}});
                    o.u16(0);
                    o.u16(it.bpm);
                    // (bit 1: the BPM rows' tempo after a jump back; bits 3-7, in Ticks: the speed)
                    o.u16((it.noteOff ? 1 : 0) | (it.back >= 0 ? 2 | std::min(it.back, 255) << 8 : 0) |
                          (ticks && it.speedBack > 0 ? std::min(it.speedBack, kSpeedMax) << 3 : 0));
                }
        }
        o.even();
        o.put16(10, int(o.here()));
        for (const size_t a : songAt) o.u16(int(a));

        // Patterns (one record per Song data and pattern played).
        std::map<std::pair<const SeqData*, int>, size_t> patterns;
        for (auto& [at, key] : patRefs) {
            auto it = patterns.find(key);
            if (it == patterns.end()) {
                const SyrSong* song = nullptr;
                for (const SyrSong& s : src.songs)
                    if (s.data == key.first) song = &s;
                it = patterns.emplace(key, writePattern(*key.first, key.second, song->global)).first;
            }
            o.put16(at, int(it->second));
        }

        // Sounds (the streams may have added some).
        if (noteLo <= noteHi) o.b[46] = uint8_t(noteLo), o.b[47] = uint8_t(noteHi);
        for (const TrackPatch& p : sounds) timerRange(p);
        writeTimers();
        std::vector<size_t> soundAt(sounds.size());
        for (size_t i = 0; i < sounds.size(); ++i) {
            const size_t arpAt = rtg ? arpTable(soundArps[i]) : 0;
            soundAt[i] = writeSound(sounds[i]);
            o.put16(soundAt[i] + 134, int(arpAt));
        }
        o.even();
        o.put16(12, int(o.here()));
        o.u16(int(sounds.size()));
        for (const size_t a : soundAt) o.u16(int(a));
        for (int t = 0; t < kSyrTracks; ++t) o.put16(36 + 2 * size_t(t), trackSound[size_t(t)]);
        // The Digidrum hits, then, after the score, the part of each sample they play.
        std::vector<size_t> drumAt(drums.size());
        if (!drums.empty()) {
            o.even();
            o.put16(48, int(o.here()));
            o.u16(int(drums.size()));
            for (size_t k = 0; k < drums.size(); ++k) {
                const Drum& d = drums[k];
                drumAt[k] = o.here();
                o.u32(0);
                o.u32(d.length);
                o.u16(d.setting);
                o.u16(d.tone);
                o.u32(d.life);
                o.u8(d.channel);
                o.u8(d.slot);
            }
        }
        // The pitch tables the streams name: Syr.h, « Pitch table step ».
        for (int k = 0; bankUsed && k < bankCount(); ++k) {
            if (!bankNeeded[size_t(k)]) continue;
            const ymengine::PitchTable& pt = (*bank)[size_t(k)];
            const int end = std::min<int>(pt.length, kOrnamentSteps);
            const int loopAt = std::clamp<int>(pt.loopStart, 0, end - 1);
            o.even();
            o.put16(kSyrHeaderSize + 2 * size_t(k), int(o.here()));
            for (int j = 0; j < end; ++j) {
                const size_t i = size_t(j);
                const int next = j + 1 < end ? int(kSyrPitchStep) : pt.loop ? -int(kSyrPitchStep) * (end - 1 - loopAt) : 0;
                o.u16(next & 0xffff);
                o.u16((int(pt.pitch[i]) * 256) & 0xffff);
                o.u16(int(pt.period[i]) & 0xffff);
                o.u8(2 | (pt.fix[i] ? 1 : 0));
                o.u8(uint8_t(std::clamp<int>(pt.rate, 1, ymengine::kPitchTableRateMax)));
            }
        }
        const size_t dmaAt = dmaOn() ? writeDma() : 0;
        if (mixYm && dmaOn()) {  // the YM's volume table: a byte of the mix, the signed level it holds
            o.even();
            o.put16(56, int(o.here()));
            for (int b = 0; b < 256; ++b) {
                const std::array<uint8_t, 3> v = ymengine::ymTableVolumes(g0.ymTable, double(int8_t(uint8_t(b))));
                for (int ch = 0; ch < 3; ++ch) {  // a long to $FF8800: the register, then its volume
                    o.u8(uint8_t(8 + ch));
                    o.u8(0);
                    o.u8(v[size_t(ch)]);
                    o.u8(0);
                }
                o.u32(0);
            }
        }
        if (o.here() > 65535) {
            error = "The score does not fit in 64 KiB.";
            return false;
        }
        std::map<std::pair<int, uint32_t>, uint32_t> parts;  // (slot, start) -> offset; the longest part of each
        for (const Drum& d : drums) {
            uint32_t& len = parts[{d.slot, d.start}];
            len = std::max(len, d.length);
        }
        for (auto& [key, len] : parts) {
            const std::span<const uint8_t> smp = src.drums[size_t(key.first)].subspan(key.second, len);
            const uint32_t at = uint32_t(o.here());
            for (const uint8_t v : smp) o.u8(v & 15);
            for (size_t k = 0; k < drums.size(); ++k)
                if (drums[k].slot == key.first && drums[k].start == key.second) {
                    o.put16(drumAt[k], int(at >> 16));
                    o.put16(drumAt[k] + 2, int(at & 0xffff));
                }
        }
        o.even();
        if (dmaAt) {
            writeDmaSamples(dmaAt);
            dmaHeadroom(dmaAt);
        }
        return true;
    }

    // The steps a track at a division of its own plays in `steps` steps of the Song: seqDivisionSteps() not capped
    // at the lane's 256 steps (review 22/11/2026, R50).
    static int divSteps(int steps, int p, int q) {
        return int(std::max<long>(1, (long(steps) * q + p - 1) / p));
    }
    size_t writePattern(const SeqData& d, int pattern, const GlobalParams& g) {
        const bool rest = pattern >= kSeqRestPattern;
        const int steps = rest ? std::clamp(pattern - kSeqRestPattern, 1, kSeqSteps)
                               : std::clamp(d.patterns[size_t(pattern)].steps, 1, kSeqSteps);
        // Streams first, then the record.
        std::array<size_t, kSyrStreams> st{};
        size_t bpmRow = 0;
        if (!rest) {
            const SeqPattern& p = d.patterns[size_t(pattern)];
            VolIn vin;  // 
            vin.fill(15);
            if (const auto it = volIn.find({&d, pattern}); it != volIn.end()) vin = it->second;
            for (int t = 0; t < kSyrTracks; ++t)
                if (trackMask & (1u << t))
                    st[size_t(t)] = stream(t, p.lanes[size_t(t)].get(),
                                           ownLen[size_t(t)] ? ownLen[size_t(t)]
                                           : divQ[size_t(t)] ? divSteps(steps, divP[size_t(t)], divQ[size_t(t)])
                                                             : steps,
                                           volTrack(t) ? vin[size_t(t)] : 15);
            if (trackMask & (1u << kSyrDrumTrack)) st[size_t(kSyrDrumTrack)] = drumStream(p, steps);
            for (int t = kSyrDmaTrack0; t < kSyrDmaTrack0 + kSyrDmaTracks; ++t)
                if (trackMask & (1u << t)) st[size_t(t)] = dmaStream(t, p.lanes[size_t(t)].get(), steps, vin[size_t(t)]);
            if (tone) st[size_t(kSyrToneTrack)] = toneStream(p, steps);
            if (g.timing == SeqTiming::Bpm) {
                bool any = false;
                for (int s = 0; s < steps; ++s) any = any || p.bpm[size_t(s)] >= kTempoCmdMin;
                if (any) {
                    bpmRow = o.here();
                    for (int s = 0; s < steps; ++s) o.u8(p.bpm[size_t(s)] >= kTempoCmdMin ? p.bpm[size_t(s)] : 0);
                }
            }
        }
        o.even();
        const size_t at = o.here();
        o.u16(steps);
        o.u16(int(bpmRow));
        for (int t = 0; t < tracksOut(); ++t) o.u16(int(st[size_t(t)]));
        return at;
    }

    // The tone period of a pitch in 1/256 semitone, as ReplayModel::period() and the routine compute it.
    int periodOf(int pitch) const {
        const std::span<const uint8_t> m(o.b);
        int n = pitch >> 8, f = pitch & 255;
        if (n < 0) n = 0, f = 0;
        if (n > 127) n = 127, f = 0;
        if (f == 0) return syrU16(m, size_t(syrU16(m, 14)) + 2 * size_t(n));
        const uint32_t x = uint32_t(syrU16(m, size_t(syrU16(m, 16)) + 2 * size_t(n))) *
                           syrU16(m, size_t(syrU16(m, 28)) + 24 + 2 * size_t(f));
        return int(std::clamp<uint32_t>((x + (1u << 19)) >> 20, 1, 4095));
    }

    // A module with the bank of pitch tables: a sound that has no table gets one of a single step that
    // changes nothing, so that the routine finds the pitch of a table of the bank where it reads the sound's own.
    size_t writeSound(const TrackPatch& p) {
        if (!bankUsed || (p.ornamentOn && p.ornamentLength > 0) || genOf(p) == kSyrGenDrum) return writeTabled(p);
        TrackPatch q = p;
        q.ornamentOn = true;
        q.ornamentLength = 1;
        q.ornamentLoop = true;
        q.ornamentRate = 1;
        q.ornamentLoopStart = 0;
        q.ornamentRelease = 0;
        q.ornamentPitch[0] = 0;
        q.ornamentNoise[0] = 0;
        q.ornamentVolume[0] = 15;
        q.rows = {};
        return writeTabled(q);
    }

    size_t writeTabled(const TrackPatch& p) {
        checkSound(p);
        const bool table = p.ornamentOn && p.ornamentLength > 0;
        const int len = std::min<int>(p.ornamentLength, kOrnamentSteps);
        const bool adsr = p.attackMs > 0 || p.decayMs > 0 || p.sustainPct < 100 || p.releaseMs > 0;
        const bool release = adsr && p.releaseMs > 0;
        size_t tableAt = 0, adsrAt = 0, timersAt = 0, envAt = 0, fmAt = 0, fmNotesAt = 0;
        const bool rows = !p.rows.empty();
        const int gen = genOf(p);
        if (gen == kSyrGenFm) fmAt = fmSteps(p, fmNotesAt);
        const double own = gen != kSyrGenChip ? ownTimerHz(p.timerHz) : 0;
        if (gen != kSyrGenChip && own <= 0 && noteLo <= noteHi) {  // the timer of each note played plain
            o.even();
            timersAt = o.here() - 2 * size_t(noteLo);
            for (int n = noteLo; n <= noteHi; ++n) o.u16(captured(p, noteHz(n + detuneOf(p), g0.a4Hz) * timerRate(p)));
        }
        if (const double tune = envTuneOf(p); tune > 0 && noteLo <= noteHi) {  // the envelope period of each note
            o.even();
            envAt = o.here() - 2 * size_t(noteLo);
            for (int n = noteLo; n <= noteHi; ++n) {
                const int ep = tunedEnvPeriod(noteHz(n + detuneOf(p), g0.a4Hz) * tune, p.envShape & 15, clk());
                o.u16(ep ? ep : envPeriodOf(p));
            }
        }
        // TMR row: the own rate of the timer moved by the step, as a setting of its own. The routine finds it at the
        // end of the tick, from the step the next frame plays: each step has the setting of the one before it too,
        // and a table that holds its last step ends with a copy of it, which comes after it alone.
        bool tmr = false;
        for (int k = 0; k < len && table && own > 0; ++k) tmr = tmr || p.rows.timer[size_t(k)] != 0;
        const auto tmrOf = [&](int k) {
            const int cents = std::clamp<int>(p.rows.timer[size_t(k)], -kTimerRowCents, kTimerRowCents);
            return tmr && cents ? int(captured(p, own * std::pow(2.0, cents / 1200.0))) : 0;
        };
        // the held part only (the release part is not played), looping from the loop point.
        const int end = p.ornamentRelease > 0 && p.ornamentRelease < len ? int(p.ornamentRelease) : len;
        const int loopAt = std::clamp<int>(p.ornamentLoopStart, 0, end - 1);
        // A table that holds its last step ends with a copy of it: one entry more than `end`.
        const int held = table && tmr && !p.ornamentLoop ? 1 : 0;
        if (table) {
            o.even();
            tableAt = o.here();
            for (int j = 0; j < end + held; ++j) {
                const int k = std::min(j, end - 1);
                const size_t i = size_t(k);
                const int next = j + 1 < end + held ? int(kSyrTableStep)
                                 : p.ornamentLoop ? -int(kSyrTableStep) * (end - 1 - loopAt)
                                                  : 0;
                o.u16(next & 0xffff);
                o.u16((int(p.ornamentPitch[i]) * 256) & 0xffff);
                o.u16(std::clamp<int>(p.rows.env[i], -kEnvRowSemis, kEnvRowSemis) & 0xffff);
                o.u16(int(p.rows.envPer[i]) & 0xffff);
                o.u8(std::min<int>(p.ornamentVolume[i], 15));
                o.u8((p.ornamentNoise[i] ? 0x80 : 0) | 2 | (p.rows.fix[i] ? 1 : 0));
                o.u16(int(p.rows.period[i]) & 0xffff);
                o.u8(std::min<int>(p.rows.noise[i], 31));
                o.u8(std::min<int>(p.rows.mix[i], kChannelModes));
                o.u16(tmrOf(k));
                o.u16(tmrOf(j > 0 ? j - 1 : end - 1));
            }
        }
        const size_t lfoAt = lfoTable(p);
        // Chip vibrato (Syr.h, +136): the steps of its cycle, for the STYF routines.
        size_t chipAt = 0;
        if (rtg && p.chipVib.active()) {
            o.even();
            chipAt = o.here();
            const int n = std::min<int>(p.chipVib.length, ymengine::kChipVibSteps);
            o.u8(n);
            o.u8(uint8_t((p.chipVib.octave ? 1 : 0) | (p.chipVib.free ? 2 : 0)));  // bit 1: Free run
            for (int k = 0; k < n; ++k) o.u8(uint8_t(p.chipVib.delta[size_t(k)]));
        }
        std::vector<uint16_t> lv;
        if (adsr) {
            bool capped = false;
            std::array<uint16_t, 2> jump{};
            lv = adsrLevels(p, vblMilli, clk(), capped, jump);
            if (capped) rep.add("Attack and decay longer than 4096 ticks: cut");
            o.even();
            adsrAt = o.here();
            o.u16(int(lv.size()));
            for (const uint16_t v : lv) o.u16(v);
            o.u16(jump[0]);
            o.u16(jump[1]);
        }
        o.even();
        const size_t at = o.here();
        uint8_t flags = 0;
        // A SID has no envelope volume; a Sync Buzzer is the envelope alone.
        const bool envVol = p.envelopeVolume || gen == kSyrGenBuzz;  // a SID on the envelope too
        const bool toneOn = p.toneOn && gen != kSyrGenBuzz, noiseOn = p.noiseOn && gen != kSyrGenBuzz;
        if (toneOn) flags |= kSyrTone;
        if (noiseOn) flags |= kSyrNoise;
        if (envVol) flags |= kSyrEnv;
        if (table) flags |= kSyrTable;
        if (p.ornamentLoop) flags |= kSyrLoop;
        if (adsr) flags |= kSyrAdsr;
        if (rows) flags |= kSyrRows;
        if (release) flags |= kSyrRelease;
        o.u8(flags);
        o.u8(std::clamp<int>(p.noisePeriod, 0, 31));
        o.u8(std::clamp<int>(p.volume, 0, 15));
        o.u8(p.envShape & 15);
        o.u16(envPeriodOf(p));
        o.u8(table ? end : 0);
        const int rate = p.ornamentRate ? p.ornamentRate : 1;
        o.u8(rate);
        const int detune =
            int(std::lround(std::clamp(p.detuneCents, -double(kDetuneMaxCents), double(kDetuneMaxCents)) * 256 / 100));
        o.u16(detune & 0xffff);
        const int vibDepth = p.vibratoOn ? int(std::lround(std::clamp(p.vibratoCents, 0.0, 200.0) * 256 / 100)) : 0;
        o.u16(vibDepth);
        const double vibHz = p.vibratoHz > 0 ? p.vibratoHz : 6;
        const int vibInc = int(std::lround(65536.0 * vibHz / vblHz)) & 0xffff;
        o.u16(vibInc);
        const double delay = double(std::min<int>(p.vibDelayMs, kVibDelayMsMax)) / 1000;
        int frames = 0;
        while (double(frames) / vblHz < delay) ++frames;
        o.u16(frames);
        const int attackNoise = std::min<int>(p.attackNoise, kAttackNoiseMax);
        o.u8(attackNoise);
        const int fixedNote = std::min<int>(p.fixedNote, 127);
        o.u8(fixedNote);
        o.u16(int(tableAt));
        o.u16(int(adsrAt));
        const double rel = std::max(0.0, p.releaseMs) / 1000 * vblHz * 65536;  // ticks in 16.16
        const uint32_t rel16 = release ? uint32_t(std::clamp(std::llround(rel), 1LL, 0xffff0000LL)) : 0;
        o.u32(rel16);
        o.u16(rel16 ? int(std::clamp(std::llround(2147483648.0 / rel16), 1LL, 65535LL)) : 0);
        const int fixedPeriod = periodOf(fixedNote * 256 + detune);
        o.u16(fixedPeriod);
        // The voice at its attack, as the routine keeps it (STYMREPL.S, O_TONEON to O_VBLON).
        const auto flag = [&](bool on) { o.u8(on ? 0xff : 0); };
        const int noisePeriod = std::clamp<int>(p.noisePeriod, 0, 31);
        for (int k = 0; k < 2; ++k) {
            flag(toneOn);
            flag(noiseOn);
            flag(envVol);
        }
        o.u8(noisePeriod);
        o.u8(noisePeriod);
        o.u8(0);
        flag(gen == kSyrGenBuzz && p.ymPad);  // YM Pad, played by the STYF routines
        o.u8(0);
        flag(attackNoise > 0);
        o.u16(envPeriodOf(p));
        o.u8(p.envShape & 15);
        flag(adsr || vibDepth > 0 || attackNoise > 0 || lfoAt || chipAt);
        // The rest of the voice before its first VBL frame (O_MIXCUR to O_RELLV, then the table).
        o.u8(0);
        o.u8(0);
        o.u8(attackNoise);
        o.u8(rate);
        o.u16(0);
        o.u16(0);
        o.u16(0);
        o.u16(0);
        o.u16(0x8000);
        o.u16(0x8000);
        o.u16(int(tableAt));
        // The same after that frame, as ReplayModel::frame() plays the frame 0 of a voice whose track has the
        // table and the vibrato on: the first step of the table, the first level of the ADSR, the vibrato's first
        // phase when it has no delay.
        int pitch0 = 0, per0 = 0, vol0 = 15, env0 = 0, epr0 = 0, mix0 = 0, np0 = noisePeriod, npRow0 = 0;
        bool fix0 = false, noise0 = false;
        if (table) {
            pitch0 = int(p.ornamentPitch[0]) * 256;
            noise0 = p.ornamentNoise[0] != 0;
            env0 = std::clamp<int>(p.rows.env[0], -kEnvRowSemis, kEnvRowSemis);
            epr0 = p.rows.envPer[0];
            vol0 = std::min<int>(p.ornamentVolume[0], 15);
            if (rows) {
                mix0 = std::min<int>(p.rows.mix[0], kChannelModes);
                npRow0 = std::min<int>(p.rows.noise[0], 31);
                if (npRow0) np0 = npRow0;
                per0 = p.rows.period[0];
                fix0 = p.rows.fix[0] != 0;
            }
        }
        const uint32_t level0 = adsr && !lv.empty() ? lv[0] : 32768;
        const bool vib0 = vibDepth > 0 && frames == 0;
        const int phase0 = vib0 ? vibInc : 0;
        if (vib0) {
            const int sine = int(std::lround(16384.0 * std::sin(6.283185307179586 * (phase0 >> 8) / 256)));
            pitch0 += (sine * vibDepth) >> 14;
        }
        const bool next0 = table && rate == 1;  // the table moves on at that frame
        o.u8(0);
        o.u8(npRow0);
        o.u8(attackNoise ? attackNoise - 1 : 0);
        o.u8(next0 ? rate : table ? rate - 1 : rate);
        o.u16(1);
        o.u16(phase0);
        o.u16(env0 & 0xffff);
        o.u16(epr0 & 0xffff);
        o.u16(int(level0));
        o.u16(0x8000);
        // (the table written is `end` steps long, plus its held copy: past a table of one entry, the
        // pointer would leave it; review 22/11/2026, R3; the held copy counted, non-regression 23/11/2026, N6)
        o.u16(int(tableAt) + (next0 && end + held > 1 ? int(kSyrTableStep) : 0));
        // (a sound with a timer goes through its first frame, which may move the timer)
        const bool frames0 = table || adsr || vibDepth > 0 || attackNoise > 0;
        // (nor one with a chip vibrato: the period of its first frame depends on the note and on its Vxx)
        const bool ahead = frames0 && mix0 == 0 && gen == kSyrGenChip && !lfoAt && !chipAt;
        // (bit 1, the same with a table of the bank whose first step moves nothing, when the sound's own
        // first step has no pitch, no PER and no FIX either)
        const bool bankAhead = bankUsed && ahead && table && p.ornamentPitch[0] == 0 && per0 == 0 && !fix0;
        o.u8((ahead ? 1 : 0) | (bankAhead ? 2 : 0) | (noise0 || np0 != noisePeriod ? 0x80 : 0));
        const bool mod0 = table || vib0;
        int mode = 0, factor = 0, shift = 0;
        // The period of the pitch played (C1): mode 2 the fixed note's moved, computed here; mode 1 the
        // move of the pitch, which the routine adds to the note's.
        if (mod0 && fix0) {
            mode = 2;
            factor = std::clamp(periodOf(fixedNote * 256 + detune + pitch0) + per0, 1, 4095);
        } else if (mod0 && (pitch0 != 0 || per0 != 0)) {
            mode = 1;
            factor = pitch0 & 0xffff;
        }
        o.u8(mode);
        flag(noise0);
        o.u8(np0);
        o.u16(factor);
        o.u16(shift);
        o.u16(mode == 1 ? per0 & 0xffff : 0);
        for (uint32_t v = 0; v < 16; ++v)
            o.u8(table || adsr ? int(ymengine::authenticVolume(int(v), int(vol0), level0)) : int(v));
        o.u8(gen);
        o.u8(gen == kSyrGenFm ? 2 * fmLenOf(p) : 0);
        o.u16(int(timersAt));
        o.u16(own > 0 ? captured(p, own) : 0);
        o.u16(gen != kSyrGenChip ? timerKey(p) & 0xffff : 0);
        o.u16(int(envAt));
        o.u16(int(fmAt));
        o.u16(int(fmNotesAt));
        o.u16(tmr ? 1 : 0);
        o.u16(int(lfoAt));
        // Echo: repeats, drop, the period's numerator, the target channel.
        const int reps = echoRepeats(p);
        o.u8(reps);
        o.u8(reps ? std::clamp<int>(p.echo.drop, 0, kEchoDropMax) : 0);
        const double beats = kDelayDivisionBeats[std::min<size_t>(p.echo.division, kDelayDivisionBeats.size() - 1)];
        o.u32(reps ? uint32_t(std::llround(60.0 * vblHz * 65536.0 * beats)) : 0);
        o.u8(reps && p.echo.target >= 0 && p.echo.target < kSyrTracks ? p.echo.target : 255);
        o.u8(0);
        o.u16(0);  // the arpeggio, set by the caller
        if (rtg) o.u16(int(chipAt));  // (the modules of the other routines end their sounds here, as earlier)
        return at;
    }
    // The steps of an FM Voice (Syr.h), each period as the engine's fmPeriod() gives it: the note's divided by the
    // step's multiple and rounded, or times fmSemitoneFactor() and rounded down.
    size_t fmSteps(const TrackPatch& p, size_t& notesAt) {
        struct Step {
            uint16_t shift, add, factor;
            bool operator==(const Step&) const = default;
        };
        // (tp << shift) + add, times factor / 65536: tp / k rounded, for k of kFmMultiples (exact up to 4095).
        static constexpr Step kMultiple[8] = {{2, 0, 32768}, {1, 0, 32768}, {2, 3, 10923}, {1, 2, 16384},
                                              {1, 3, 10923}, {0, 2, 16384}, {1, 5, 6554},  {0, 3, 10923}};
        const bool semis = p.fmScale == FmScale::Semitones;
        const int n = fmLenOf(p);
        std::vector<Step> distinct;
        std::vector<uint8_t> index, value;
        for (int i = 0; i < n; ++i) {
            const int v = semis ? std::min<int>(p.fmSemi[size_t(i)], kFmSemitoneMax)
                                : std::min<int>(p.fmWave[size_t(i)], kFmMultipleCount - 1);
            value.push_back(uint8_t(v));
            const Step st = !semis ? kMultiple[v] : v ? Step{0, 0, uint16_t(fmSemitoneFactor(v))} : Step{1, 0, 32768};
            size_t k = 0;
            while (k < distinct.size() && !(distinct[k] == st)) ++k;
            if (k == distinct.size()) distinct.push_back(st);
            index.push_back(uint8_t(2 * k));
        }
        // The periods of the steps for each note played plain, as the routine computes them.
        const int low = semis ? 0 : 1;
        o.even();
        notesAt = o.here() - 2 * size_t(n) * size_t(std::min(noteLo, noteHi));
        const int detune =
            int(std::lround(std::clamp(p.detuneCents, -double(kDetuneMaxCents), double(kDetuneMaxCents)) * 256 / 100));
        for (int note = noteLo; note <= noteHi; ++note) {
            const uint32_t tp = uint32_t(periodOf(note * 256 + detune));
            for (int i = 0; i < n; ++i) {
                const Step& st = distinct[size_t(index[size_t(i)] / 2)];
                o.u16(std::clamp(int((((tp << st.shift) + st.add) * st.factor) >> 16), low, 4095));
            }
        }
        const size_t at = o.here();
        o.u8(n);
        o.u8(semis ? 1 : 0);
        for (int i = 0; i < kSyrFmSteps; ++i) o.u8(i < n ? value[size_t(i)] : 0);
        o.u16(int(distinct.size()) - 1);
        const bool straight = int(distinct.size()) == n;
        o.u16((semis ? 0 : 1) | (straight ? 2 : 0));
        for (const Step& st : distinct) {
            o.u16(st.shift);
            o.u16(st.add);
            o.u16(st.factor);
        }
        if (!straight) {
            o.u16(n - 1);
            for (const uint8_t k : index) o.u8(k);
        }
        return at;
    }
};

}  // namespace

// The whole module, or the writer's error.
SyrWriteResult writeSyr(const SyrSource& src) {
    SyrWriteResult r;
    Writer w(src, r.report);
    if (!w.write()) {
        r.error = w.error.empty() ? "Cannot write the module." : w.error;
        return r;
    }
    r.data = std::move(w.o.b);
    return r;
}

}  // namespace stym::ymio
