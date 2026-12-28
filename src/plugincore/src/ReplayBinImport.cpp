// STYM2149 — plugincore: import of a Replay BIN (or of its .SYR module) written by STYM2149
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of ReplayBinImport.h: the .SYR module parsed back into Songs, patterns, instruments and settings of an
// Authentic 3ch project.
#include "plugincore/ReplayBinImport.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <map>
#include <optional>
#include <tuple>

#include "plugincore/Mapping.h"
#include "plugincore/Parameters.h"
#include "ymengine/Mfp68901.h"
#include "ymengine/Pitch.h"
#include "ymio/Stymrepl.h"
#include "ymio/Syr.h"

namespace stym::plugin {

namespace {

using namespace ymio;
using ymengine::Generator;
using ymengine::SeqCmd;
using ymengine::TrackLfo;
using ymengine::TrackPatch;

std::string count(int n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

struct Reader {
    std::span<const uint8_t> m;
    uint8_t u8(size_t at) const noexcept { return at < m.size() ? m[at] : 0; }
    uint16_t u16(size_t at) const noexcept { return syrU16(m, at); }
    int16_t s16(size_t at) const noexcept { return int16_t(syrU16(m, at)); }
    uint32_t u32(size_t at) const noexcept { return syrU32(m, at); }
};

double mfpHz(uint16_t setting) noexcept {
    const int pre = (setting >> 8) & 7, data = setting & 0xff;
    if (!pre) return 0;
    return double(ymengine::kMfpClockHz) / (double(ymengine::kMfpPrescalers[pre]) * (data ? data : 256));
}

// One field of a stream: its code and its argument (a byte, a word, or none).
struct Field {
    uint8_t code = 0;
    int arg = 0;
};
// The steps of a stream, `len` of them: the fields of each step (empty: an empty step).
std::vector<std::vector<Field>> decodeStream(const Reader& r, size_t at, int len, bool& bad) {
    std::vector<std::vector<Field>> steps(size_t(std::max(0, len)));
    if (!at) return steps;
    int st = 0;
    size_t p = at;
    while (st < len) {
        if (p >= r.m.size()) {
            bad = true;
            break;
        }
        const uint8_t c = r.m[p++];
        if (c >= kSyrEnd) {
            int empties = c - kSyrEnd;
            if (c == kSyrEndLong) empties = r.u8(p++);
            st += 1 + empties;
            continue;
        }
        Field f{c, 0};
        if (c >= 0x80) {
            if (c == kSyrGat || c == kSyrFine) f.arg = r.u16(p), p += 2;
            else if (c == kSyrSld) f.arg = r.u8(p), p += 3;  // (the curve; the target is the next note)
            else if (c != kSyrTie) f.arg = r.u8(p++);
        }
        steps[size_t(st)].push_back(f);
    }
    return steps;
}

// The track arpeggio of a sound (Syr.h, +134) as an arpeggio in Table mode: its turn in the order the
// writer gave it (offsets clamped to the table's range, the first kArpSteps steps), the volumes of its steps, its
// rate (free) or its division of the tempo (synced: `division`, 0 otherwise). `approx`: the turn did not fit.
ymengine::TrackArp soundArp(const Reader& r, size_t at, double hz, int& division, bool& approx) {
    ymengine::TrackArp a;
    division = 0;
    const size_t q0 = at + 134 < r.m.size() ? r.u16(at + 134) : 0;
    if (!q0 || q0 + 8 > r.m.size()) return a;
    const int p = r.u8(q0 + 1), q = std::max<int>(1, r.u8(q0 + 2));
    const uint32_t k = r.u32(q0 + 4);
    if (p < 1 || !k || q0 + 8 + size_t(p) + size_t(q) > r.m.size()) return a;
    a.on = true;
    a.mode = ymengine::ArpMode::Table;
    a.octaves = 1;
    a.length = uint8_t(std::min(p, ymengine::kArpSteps));
    approx = approx || p > ymengine::kArpSteps || (p % q != 0 && p > q);
    for (int j = 0; j < a.length; ++j) {
        const int v = int8_t(r.u8(q0 + 8 + size_t(j)));
        const int c = std::clamp(v, -12, 24);
        approx = approx || c != v;
        a.table[size_t(j)] = int8_t(c);
        a.vol[size_t(j)] = r.u8(q0 + 8 + size_t(p) + size_t(j % q)) ? 15 : 0;
    }
    if (r.u8(q0) & 1)  // synced: k = 60 x hz x 65536 x division / 48
        division = std::max(1, int(std::lround(k * 48.0 / (60.0 * hz * 65536.0))));
    else
        a.rateHz = std::clamp(hz * 65536.0 / k, 4.0, 200.0);
    return a;
}

// A sound of the module (Syr.h, "Sound") as the TrackPatch the writer would have written it from.
// `fx`: a module of the STYF routines (flag bit 7), whose sounds have their chip vibrato.
TrackPatch soundPatch(const Reader& r, size_t at, double hz, ymcore::MasterClock clk, int noteLo, int noteHi, double a4,
                      bool fx) {
    TrackPatch p;
    const uint8_t flags = r.u8(at);
    p.toneOn = (flags & kSyrTone) != 0;
    p.noiseOn = (flags & kSyrNoise) != 0;
    p.envelopeVolume = (flags & kSyrEnv) != 0;
    p.noisePeriod = r.u8(at + 1);
    p.volume = std::min<uint8_t>(r.u8(at + 2), 15);
    p.envShape = r.u8(at + 3) & 15;
    p.envPeriod = r.u16(at + 4);
    const int len = r.u8(at + 6);
    p.ornamentRate = std::clamp<uint8_t>(r.u8(at + 7), 1, 4);
    p.ornamentLoop = (flags & kSyrLoop) != 0;
    const int detune = r.s16(at + 8);
    p.detuneCents = detune * 100.0 / 256;
    if (const int depth = r.u16(at + 10)) {
        p.vibratoOn = true;
        p.vibratoCents = depth * 100.0 / 256;
        p.vibratoHz = r.u16(at + 12) * hz / 65536;
    }
    // The writer counts the frames whose time reaches the delay: the delay of that many frames, rounded down, gives
    // them again.
    p.vibDelayMs = uint16_t(std::min<double>(std::floor(r.u16(at + 14) * 1000.0 / hz), ymengine::kVibDelayMsMax));
    p.attackNoise = r.u8(at + 16);
    p.fixedNote = std::min<uint8_t>(r.u8(at + 17), 127);
    // The LFOs: their settings after their table.
    if (const size_t lfoAt = r.u16(at + 124)) {
        const size_t set = lfoAt + 4 + 4 * size_t(r.u16(lfoAt + 2)) + 2;
        for (int j = 0; j < 2; ++j) {
            const size_t q = set + 14 * size_t(j);
            TrackLfo& l = j == 0 ? p.lfo : p.lfo2;
            const uint8_t b = r.u8(q);
            l.on = (b & 1) != 0;
            l.sync = (b & 2) != 0;
            l.retrig = (b & 4) != 0;
            l.shape = ymengine::LfoShape(std::min<int>(r.u8(q + 1), ymengine::kLfoShapes - 1));
            l.target = ymengine::LfoTarget(std::min<int>(r.u8(q + 2), ymengine::kLfoTargets - 1));
            l.division = uint8_t(std::min<int>(r.u8(q + 3), ymengine::kLfoDivisions - 1));
            l.hz = std::clamp(r.u16(q + 4) / 1000.0, ymengine::kLfoMinHz, ymengine::kLfoMaxHz);
            l.depth = r.u32(q + 6) / 1000.0;
            l.phase = r.u16(q + 10) / 65536.0;
            l.fxParam = r.u8(q + 12);
        }
    }
    // The echo: its repeats (as the routine plays them, fewer with a large drop), the drop, the division
    // whose period the module gives in ticks per minute, the target channel.
    if (const int reps = r.u8(at + 126)) {
        p.echo.on = true;
        p.echo.repeats = uint8_t(std::min(reps, ymengine::kEchoRepeatsMax));
        p.echo.drop = uint8_t(std::min<int>(r.u8(at + 127), ymengine::kEchoDropMax));
        const double beats = r.u32(at + 128) / (60.0 * hz * 65536.0);
        size_t best = 0;
        for (size_t k = 1; k < ymengine::kDelayDivisionBeats.size(); ++k)
            if (std::abs(ymengine::kDelayDivisionBeats[k] - beats) < std::abs(ymengine::kDelayDivisionBeats[best] - beats))
                best = k;
        p.echo.division = uint8_t(best);
        const uint8_t dst = r.u8(at + 132);
        p.echo.target = dst < 3 ? int8_t(dst) : int8_t(-1);
    }
    // The chip vibrato: the steps of its cycle.
    if (const size_t chipAt = fx ? r.u16(at + 136) : 0; chipAt && r.u8(chipAt)) {
        p.chipVib.on = true;
        p.chipVib.length = uint8_t(std::min<int>(r.u8(chipAt), ymengine::kChipVibSteps));
        p.chipVib.octave = (r.u8(chipAt + 1) & 1) != 0;
        p.chipVib.free = (r.u8(chipAt + 1) & 2) != 0;
        for (int k = 0; k < p.chipVib.length; ++k) p.chipVib.delta[size_t(k)] = int8_t(r.u8(chipAt + 2 + size_t(k)));
    }
    const size_t tableAt = r.u16(at + 18), adsrAt = r.u16(at + 20);
    const uint32_t rel = r.u32(at + 22);
    const int gen = r.u8(at + 108);
    const uint16_t own = r.u16(at + 112);
    const double ownHz = mfpHz(own);
    if (own && gen != kSyrGenChip) p.timerHz = ownHz;
    // The Modulation table and its rows.
    if ((flags & kSyrTable) && tableAt && len > 0) {
        p.ornamentOn = true;
        p.ornamentLength = uint8_t(std::min(len, ymengine::kOrnamentSteps));
        for (int k = 0; k < p.ornamentLength; ++k) {
            const size_t s = tableAt + kSyrTableStep * size_t(k);
            const size_t i = size_t(k);
            p.ornamentPitch[i] =
                int8_t(std::clamp(r.s16(s + 2) / 256, -int(ymengine::kOrnamentSemis), int(ymengine::kOrnamentSemis)));
            p.rows.env[i] = int8_t(std::clamp<int>(r.s16(s + 4), -ymengine::kEnvRowSemis, ymengine::kEnvRowSemis));
            p.rows.envPer[i] = int8_t(std::clamp<int>(r.s16(s + 6), -127, 127));
            p.ornamentVolume[i] = std::min<uint8_t>(r.u8(s + 8), 15);
            const uint8_t bits = r.u8(s + 9);
            p.ornamentNoise[i] = (bits & 0x80) ? 1 : 0;
            p.rows.fix[i] = bits & 1;
            p.rows.period[i] = int8_t(std::clamp<int>(r.s16(s + 10), -127, 127));
            p.rows.noise[i] = std::min<uint8_t>(r.u8(s + 12), 31);
            p.rows.mix[i] = r.u8(s + 13);
            if (const uint16_t tmr = r.u16(s + 14); tmr && ownHz > 0)
                p.rows.timer[i] = int16_t(std::clamp<long>(std::lround(1200 * std::log2(mfpHz(tmr) / ownHz)),
                                                           -ymengine::kTimerRowCents, ymengine::kTimerRowCents));
        }
    }
    // Chip ADSR: its levels frame by frame from the attack, up to the sustain.
    const double frameMs = 1000.0 / hz;
    if (flags & kSyrAdsr) {
        std::vector<int> lv;
        if (adsrAt)
            for (int k = 0, n = r.u16(adsrAt); k < n; ++k) lv.push_back(r.u16(adsrAt + 2 + 2 * size_t(k)));
        if (!lv.empty()) {
            const double sus = lv.back() / 32768.0;
            p.sustainPct = std::clamp(sus * 100, 0.0, 100.0);
            // Attack: the slope of the last frame before the top.
            size_t top = 0;
            while (top < lv.size() && lv[top] < 32768) ++top;
            double atkMs = 0;
            if (lv[0] < 32768) {
                const size_t k = top > 1 ? top - 1 : 0;
                atkMs = k > 0 && lv[k] > 0 ? frameMs * double(k) * 32768 / lv[k] : frameMs;
                if (top >= lv.size()) atkMs = frameMs * double(lv.size());  // cut at 4096 frames
            }
            p.attackMs = atkMs;
            // Decay: from the top to the sustain, the slope of the last frame above it.
            if (sus < 1 && top < lv.size()) {
                const size_t last = lv.size() - 1;
                double dcyMs = std::max(frameMs, frameMs * double(last) - atkMs);
                if (last >= 1 && last - 1 > top) {
                    const double l = lv[last - 1] / 32768.0;
                    if (l < 1 && l > sus) dcyMs = (frameMs * double(last - 1) - atkMs) * (1 - sus) / (1 - l);
                }
                p.decayMs = std::max(0.0, dcyMs);
            }
        }
        if (flags & kSyrRelease) p.releaseMs = rel / 65536.0 / hz * 1000;
    }
    // The generator.
    const double detuneSemis = p.detuneCents / 100;
    const double keyRate = std::exp2((r.s16(at + 114) / 256.0 - detuneSemis) / 12);  // the ratio × the rate
    if (gen == kSyrGenSid) {
        p.generator = Generator::Sid;
        p.sidRatio = std::clamp(keyRate / 2, 0.25, 8.0);
    } else if (gen == kSyrGenBuzz) {
        p.generator = Generator::SyncBuzzer;
        p.toneOn = p.noiseOn = false;
        p.envelopeVolume = false;
        if (const size_t envAt = r.u16(at + 116); envAt && noteLo <= noteHi) {
            const int n = (noteLo + noteHi) / 2;
            const int ep = r.u16(envAt + 2 * size_t(n));
            const int e1 = ymengine::tunedEnvPeriod(ymengine::noteHz(n + detuneSemis, a4), p.envShape, clk);
            if (ep > 0 && e1 > 0) {
                const double tune = double(e1) / ep;
                int bn = 1, bd = 1;
                double best = 1e9;
                for (int d = 1; d <= ymengine::kEnvRatioMax; ++d)
                    for (int k = 1; k <= ymengine::kEnvRatioMax; ++k)
                        if (const double e = std::fabs(std::log2(tune * d / k)); e < best - 1e-9) best = e, bn = k, bd = d;
                p.envTuned = true;
                p.envRatioN = uint8_t(bn);
                p.envRatioD = uint8_t(bd);
                p.envFineCents = std::clamp(1200 * std::log2(tune * bd / bn), -double(ymengine::kEnvFineMax),
                                            double(ymengine::kEnvFineMax));
            }
        }
    } else if (gen == kSyrGenFm) {
        p.generator = Generator::Fm;
        if (const size_t fm = r.u16(at + 118)) {
            const int n = std::clamp<int>(r.u8(fm), 1, kSyrFmSteps);
            p.fmWaveLen = uint8_t(n);
            p.fmScale = r.u8(fm + 1) ? ymengine::FmScale::Semitones : ymengine::FmScale::Ratios;
            for (int k = 0; k < n; ++k)
                (p.fmScale == ymengine::FmScale::Semitones ? p.fmSemi : p.fmWave)[size_t(k)] = r.u8(fm + 2 + size_t(k));
            p.sidRatio = std::clamp(keyRate / n, 0.25, 8.0);
        }
    }
    return p;
}

// The level of a track (0 to 100 %) whose attenuation table is at `at` (the writer's: [volume × 16 + VOL]); -1 when
// none gives it. `subtracted`: the table carries the steps VOL takes off in its high nibble, the level without VOL in
// its low one (Subtracted step volume).
int levelOf(const Reader& r, size_t at, bool* subtracted = nullptr) {
    bool sub = false;
    for (int k = 0; k < 256 && !sub; ++k) sub = r.u8(at + size_t(k)) >= 16;
    if (subtracted) *subtracted = sub;
    for (int pct = 100; pct >= 0; --pct) {
        const double lv = pct / 100.0;
        bool same = true;
        for (int sv = 0; sv < 16 && same; ++sv)
            for (int vol = 0; vol < 16 && same; ++vol) {
                const double level = sub ? (vol == 0 ? 1.0 : lv) : lv * vol / 15.0;
                const int want = (level < 1 ? attenuatedVolume(sv, level) : sv) | (sub ? (15 - vol) << 4 : 0);
                same = r.u8(at + size_t(sv * 16 + vol)) == want;
            }
        if (same) return pct;
    }
    return -1;
}

// An item of an order list: a pattern of the project (pattern >= 0) or a Rest of `steps` steps.
struct Item {
    int pattern = -1, steps = 0, bpm = 0;
    bool noteOff = false;
};

}  // namespace

std::span<const uint8_t> replayBinModule(std::span<const uint8_t> d) noexcept {
    const auto isSyr = [](std::span<const uint8_t> m) {
        return m.size() >= kSyrHeaderSize && m[0] == 'S' && m[1] == 'Y' && m[2] == 'R' && m[3] == kSyrVersion;
    };
    if (isSyr(d)) return d;
    // A Multi-PSG Song's 'SYM' file: the module of the PSG it names, as Authentic 3ch.
    if (isSym(d)) {
        const std::span<const uint8_t> m = symModule(d);
        return isSyr(m) ? m : std::span<const uint8_t>();
    }
    if (d.size() < kReplayBinHeader + 4 || syrU32(d, 12) != kReplayBinMagic || syrU16(d, 0) != 0x6000) return {};
    // The init stub: LEA module(PC),A0 at +28, its displacement from +30.
    if (syrU16(d, kReplayBinHeader) != 0x41fa) return {};
    const size_t at = kReplayBinHeader + 2 + syrU16(d, kReplayBinHeader + 2);
    if (at >= d.size()) return {};
    std::span<const uint8_t> m = d.subspan(at);
    if (isSym(m)) m = symModule(m);
    return isSyr(m) ? m : std::span<const uint8_t>();
}

RegisterImportResult importReplayBin(std::span<const uint8_t> data, NonParamState& state) {
    RegisterImportResult out;
    const std::span<const uint8_t> m = replayBinModule(data);
    if (m.empty()) {
        out.error = "Not a Replay BIN or a .SYR module of STYM2149.";
        return out;
    }
    const Reader r{m};
    const uint16_t flags = r.u16(4);
    const int vblHz = std::max<int>(1, r.u16(6));
    const int songs = r.u16(8);
    const int tracks = r.u16(24);
    const uint16_t mask = r.u16(26);
    if (songs < 1 || songs > kSyrMaxSongs || tracks < kSyrDrumTrack + 1 || tracks > kSyrStreams) {
        out.error = "The module is damaged.";
        return out;
    }
    const ymcore::MasterClock clk = (flags & 1) ? ymcore::clocks::kAtariSte : ymcore::clocks::kAtariStfPal;
    std::array<int, kSyrTracks> ownLen{};
    if (flags & 32)
        for (int t = 0; t < kSyrTracks; ++t) ownLen[size_t(t)] = std::min<int>(r.u16(58 + 2 * size_t(t)), ymseq::kSteps);
    // Their own division (polymetry 2): a step of the track lasts divP / divQ steps of the Song.
    std::array<int, kSyrTracks> divP{}, divQ{};
    if (flags & 64)
        for (int t = 0; t < kSyrTracks; ++t)
            if (r.u8(64 + 2 * size_t(t)) && r.u8(65 + 2 * size_t(t))) {
                divP[size_t(t)] = r.u8(64 + 2 * size_t(t));
                divQ[size_t(t)] = r.u8(65 + 2 * size_t(t));
            }
    bool bad = false;
    int drumLost = 0, dmaNotes = 0, notesOut = 0, cmdLost = 0, patsLost = 0, insLost = 0;
    RegisterImport res;

    // The tuning (bug review 26/11/2026): the A4 whose tone periods are the module's table (+14, every MIDI
    // note at the chip clock), from 400 to 480 Hz by tenths, the closest to 440 Hz among those that give the most.
    // A module made from a tune with its own table of notes: no tuning gives every period, and the table
    // comes back as the project's.
    double a4 = ymengine::kA4Hz;
    state.global.noteTable = {};
    state.seq.pitchBank.clear();
    if (const size_t periodsAt = r.u16(14); periodsAt) {
        int best = -1;
        for (int k = 4000; k <= 4800; ++k) {
            const double cand = k / 10.0;
            int hits = 0;
            for (int note = 24; note < 108; ++note)
                hits += r.u16(periodsAt + 2 * size_t(note)) == ymengine::tonePeriodFor(ymengine::noteHz(note, cand), clk);
            if (hits > best || (hits == best && std::fabs(cand - ymengine::kA4Hz) < std::fabs(a4 - ymengine::kA4Hz)))
                best = hits, a4 = cand;
        }
        if (best < 108 - 24) {
            state.global.noteTable.clockHz = clk.hz();
            for (int note = 0; note < 128; ++note)
                state.global.noteTable.period[size_t(note)] = std::max<uint16_t>(r.u16(periodsAt + 2 * size_t(note)), 1);
        }
    }
    res.a4Hz = float(a4);

    // Sounds → instruments 1 to n.
    const size_t insAt = r.u16(12);
    const int sounds = insAt ? r.u16(insAt) : 0;
    const int maxIns = slotMax(SlotKind::Instruments);
    const int noteLo = r.u8(46), noteHi = r.u8(47);
    std::vector<TrackPatch> patches;
    std::vector<ymengine::TrackArp> arps;  // their track arpeggios
    int arpDivision = 0;
    bool arpApprox = false;
    for (int i = 0; i < std::min(sounds, maxIns); ++i) {
        const size_t at = r.u16(insAt + 2 + 2 * size_t(i));
        patches.push_back(soundPatch(r, at, vblHz, clk, noteLo, noteHi, a4, (flags & 0x80) != 0));
        int div = 0;
        // +134 holds an arpeggio only in a module of flag bit 7 (the STYF routines, as ReplayModel reads it).
        arps.push_back((flags & 128) ? soundArp(r, at, vblHz, div, arpApprox) : ymengine::TrackArp{});
        if (div) arpDivision = div;
    }
    if (sounds > maxIns) insLost = sounds - maxIns;

    // The bank of pitch tables: header +73 tables, the offset of each after the header (0: a table no Mxx
    // of the module names, left empty), steps of kSyrPitchStep bytes whose first word leads to the next one. A table
    // that holds its last step and one that loops on it are the same module: Hold comes back. A sound the writer
    // gave a step that changes nothing (the module's sounds all have a table) has none again.
    if (const int tables = (flags & 128) ? r.u8(73) : 0; tables > 0) {
        for (int k = 0; k < std::min(tables, ymengine::kPitchTables); ++k) {
            ymseq::PitchSlot slot;
            if (size_t at = r.u16(kSyrHeaderSize + 2 * size_t(k)); at) {
                ymengine::PitchTable& t = slot.table;
                t.rate = std::clamp<uint8_t>(r.u8(at + 7), 1, ymengine::kPitchTableRateMax);
                for (;;) {
                    const size_t i = t.length++;
                    t.pitch[i] = int8_t(
                        std::clamp(r.s16(at + 2) / 256, -int(ymengine::kOrnamentSemis), int(ymengine::kOrnamentSemis)));
                    t.period[i] = int8_t(std::clamp<int>(r.s16(at + 4), -127, 127));
                    t.fix[i] = r.u8(at + 6) & 1;
                    const int next = r.s16(at);
                    if (next == int(kSyrPitchStep) && t.length < ymengine::kOrnamentSteps) {
                        at += kSyrPitchStep;
                        continue;
                    }
                    t.loop = next < 0;
                    t.loopStart = next < 0 ? uint8_t(std::clamp(t.length - 1 + next / int(kSyrPitchStep), 0, t.length - 1)) : 0;
                    break;
                }
                slot.name = "Pitch " + std::to_string(k + 1);
            }
            state.seq.pitchBank.push_back(std::move(slot));
        }
        const TrackPatch none;
        for (TrackPatch& q : patches) {
            const bool neutral = q.ornamentOn && q.ornamentLength == 1 && q.ornamentRate == 1 && q.ornamentPitch[0] == 0 &&
                                 q.ornamentNoise[0] == 0 && q.ornamentVolume[0] == 15 && q.rows.env[0] == 0 &&
                                 q.rows.envPer[0] == 0 && q.rows.fix[0] == 0 && q.rows.period[0] == 0 &&
                                 q.rows.noise[0] == 0 && q.rows.mix[0] == 0 && q.rows.timer[0] == 0;
            if (!neutral) continue;
            q.ornamentOn = none.ornamentOn;
            q.ornamentLength = none.ornamentLength;
            q.ornamentLoop = none.ornamentLoop;
            q.ornamentVolume[0] = none.ornamentVolume[0];
        }
    }

    // The DMA sounds: one slot per sample of the project they come from (its part from the first sample a
    // note plays, in mono), the Oxx of the others; the rate and the root note from the steps of the notes played, an
    // instrument per slot and detune after the sounds of the YM.
    const size_t dmaAt = (flags & (2 | 8)) ? r.u16(52) : 0;
    struct DmaIn {
        size_t at = 0, steps = 0;
        uint32_t len = 0, first = 0;
        bool loop = false;
        int slot = 0, group = -1, oxx = 0;
        double root = -1;  // the note whose step is 1 at the slot's rate (its fine tune in the fraction); -1: none yet
    };
    struct DmaGroup {
        size_t at = 0;
        uint32_t len = 0, first = 0;
        bool loop = false;
        int slot = 0;
        double root = -1;
    };
    std::vector<DmaIn> dmaIn;
    std::vector<DmaGroup> dmaGroups;
    std::vector<std::pair<int, int>> dmaIns;  // the instruments after the YM's: group, detune in cents
    std::map<std::pair<int, int>, int> dmaInsIndex;
    std::array<int, kSyrDmaTracks> dmaTrackSound{};
    std::array<int, kSyrDmaTracks> dmaGate{};
    std::array<float, kSyrDmaTracks> dmaLevel{};
    int dmaRate = 2;
    double dmaRatio = 1;  // samples of a slot at dmaRate per sample of the mix
    std::bitset<kSyrDmaTracks> dmaUsed;
    int dmaInsLost = 0;
    if (dmaAt) {
        if (flags & 8) {  // Sample Mix YM: the mix at the rate of timer A
            const double hz = mfpHz(uint16_t((r.u8(dmaAt) << 8) | r.u8(dmaAt + 1)));
            for (int k = 1; k < ymengine::kDmaRates; ++k)
                if (std::fabs(ymengine::kDmaRateHz[size_t(k)] - hz) < std::fabs(ymengine::kDmaRateHz[size_t(dmaRate)] - hz))
                    dmaRate = k;
            if (hz > 0) dmaRatio = ymengine::kDmaRateHz[size_t(dmaRate)] / hz;
        } else {
            dmaRate = std::min(r.u16(dmaAt) & 3, ymengine::kDmaRates - 1);
        }
        const int n = std::min<int>(r.u16(dmaAt + 8), kSyrDmaMaxSounds);
        for (int k = 0; k < kSyrDmaTracks; ++k) {
            dmaTrackSound[size_t(k)] = r.u16(dmaAt + 10 + 2 * size_t(k));
            dmaGate[size_t(k)] = std::clamp<int>(int(std::lround(r.u16(dmaAt + 26 + 2 * size_t(k)) * 100.0 / 32768)), 5, 95);
            const int top = r.u8(dmaAt + 42 + 16 * size_t(k) + 15) & 15;  // the volume table of VOL F
            const double gain = r.u16(dmaAt + 170 + 2 * size_t(top)) / 32768.0;
            dmaLevel[size_t(k)] = float(std::clamp(std::lround(gain * 100), 0L, 100L));
        }
        for (int k = 0; k < n; ++k) {
            const size_t rec = dmaAt + kSyrDmaSounds + size_t(k) * kSyrDmaSoundSize;
            DmaIn d;
            d.at = r.u32(rec);
            d.len = r.u32(rec + 4);
            d.loop = (r.u16(rec + 8) & 1) != 0;
            d.steps = r.u16(rec + 10);
            d.slot = r.u8(rec + 12);
            d.first = r.u32(rec + 16);
            if (!d.len || !d.steps || d.at >= m.size()) d.len = 0;
            else d.len = uint32_t(std::min<size_t>(d.len, m.size() - d.at));
            dmaIn.push_back(d);
        }
        // A group: the sounds of one slot and loop whose first samples are Oxx apart from the first of them.
        std::map<std::pair<int, bool>, uint32_t> lowest;
        for (const DmaIn& d : dmaIn)
            if (d.len) {
                auto [it, fresh] = lowest.emplace(std::make_pair(d.slot, d.loop), d.first);
                if (!fresh) it->second = std::min(it->second, d.first);
            }
        std::map<std::tuple<int, bool, uint32_t>, int> groupOf;
        for (DmaIn& d : dmaIn) {
            if (!d.len) continue;
            uint32_t base = lowest[{d.slot, d.loop}];
            const uint32_t gap = d.first - base;
            if (gap % ymengine::kOffsetCmdFrames || gap / ymengine::kOffsetCmdFrames > 255) base = d.first;
            d.oxx = int((d.first - base) / ymengine::kOffsetCmdFrames);
            const auto key = std::make_tuple(d.slot, d.loop, base);
            if (const auto it = groupOf.find(key); it != groupOf.end()) d.group = it->second;
            else {
                d.group = groupOf[key] = int(dmaGroups.size());
                dmaGroups.push_back({0, 0, base, d.loop, d.slot, -1});
            }
        }
        // The samples of a group: those of its sound that starts first (the others start within them).
        for (const DmaIn& d : dmaIn)
            if (d.len && d.first == dmaGroups[size_t(d.group)].first) {
                DmaGroup& g = dmaGroups[size_t(d.group)];
                if (d.len > g.len) g.at = d.at, g.len = d.len;
            }
    }
    // The Digidrum hits: each a part of a slot's sample at the rate of one note; the note from the tone period
    // it leaves in the channel (the module's table of periods), the slot's rate and root from its first hit, the
    // hits of a slot at another rate transposed by OCT and TON. The pads of the track from the rows the notes play,
    // a Digidrum instrument (its pads) on the hits whose pad plays another slot.
    struct DrumIn {
        uint32_t at = 0, len = 0;
        double hz = 0;
        int note = -1, slot = 0, channel = int(ymengine::kDigidrumChannelTrack);
    };
    std::vector<DrumIn> drumIn;
    const bool drumOn = ((mask >> kSyrDrumTrack) & 1u) != 0;
    if (const size_t drumsAt = r.u16(48); drumsAt && drumOn) {
        const size_t periodsAt = r.u16(14);
        const int n = std::min<int>(r.u16(drumsAt), kSyrMaxDrums);
        for (int k = 0; k < n; ++k) {
            const size_t rec = drumsAt + 2 + kSyrDrumSize * size_t(k);
            DrumIn d;
            d.at = r.u32(rec);
            d.len = d.at < m.size() ? uint32_t(std::min<size_t>(r.u32(rec + 4), m.size() - d.at)) : 0;
            d.hz = mfpHz(r.u16(rec + 8));
            const int tone = r.u16(rec + 10);
            d.channel = std::min<int>(r.u8(rec + 16), int(ymengine::kDigidrumChannelTrack));
            d.slot = std::min<int>(r.u8(rec + 17), ymengine::kDigidrumSlotsMax - 1);
            int best = -1;
            for (int note = 0; periodsAt && note < 128; ++note)
                if (best < 0 || std::abs(r.u16(periodsAt + 2 * size_t(note)) - tone) <
                                    std::abs(r.u16(periodsAt + 2 * size_t(best)) - tone))
                    best = note;
            d.note = best;
            drumIn.push_back(d);
        }
    }
    // The octave of the Digidrum track: that of its lowest hit (a row 0 to 7 above it).
    int drumOct = state.seq.tracks[size_t(kSyrDrumTrack)].octave;
    {
        int lo = 128;
        for (const DrumIn& d : drumIn)
            if (d.len && d.note >= 0) lo = std::min(lo, d.note);
        if (lo < 128) drumOct = std::clamp(lo / 12 - 1, 0, 9);
    }
    struct DrumSlotIn {
        double hz = 0;
        int root = -1, channel = int(ymengine::kDigidrumChannelTrack);
        uint32_t at = 0, len = 0;
    };
    std::map<int, DrumSlotIn> drumSlots;
    std::array<int, ymengine::kDigidrumPads> drumPads;
    drumPads.fill(-1);
    std::vector<std::array<int, ymengine::kDigidrumPads>> drumKits;
    struct KitFix {
        int pattern = 0, step = 0, kit = 0;
    };
    std::vector<KitFix> kitFix;
    int drumNotes = 0;
    // The instrument of a note of DMA sound `snd`, 1 and after (0: the track's).
    const auto dmaNoteIns = [&](int snd, int note) -> int {
        if (snd < 0 || snd >= int(dmaIn.size())) return 0;
        DmaIn& d = dmaIn[size_t(snd)];
        if (!d.len || d.group < 0) return 0;
        if (d.root < 0) {
            const uint32_t step = r.u32((d.steps + 4 * size_t(note)) & 0xffff);
            if (!step) return 0;
            d.root = note - 12 * std::log2(step / 65536.0 / dmaRatio);
        }
        DmaGroup& g = dmaGroups[size_t(d.group)];
        if (g.root < 0) g.root = d.root;
        const int detune = int(std::clamp(std::lround((g.root - d.root) * 100), -long(ymengine::kDetuneMaxCents),
                                          long(ymengine::kDetuneMaxCents)));
        const auto key = std::make_pair(d.group, detune);
        int idx = -1;
        if (const auto it = dmaInsIndex.find(key); it != dmaInsIndex.end()) idx = it->second;
        else {
            if (int(patches.size() + dmaIns.size()) >= maxIns) {
                ++dmaInsLost;
                return 0;
            }
            idx = dmaInsIndex[key] = int(dmaIns.size());
            dmaIns.push_back(key);
        }
        return int(patches.size()) + idx + 1;
    };

    // Patterns: each distinct record once (the same pattern is written once per Song).
    std::vector<ymseq::Pattern> patterns;
    std::map<std::tuple<int, std::vector<uint8_t>, std::vector<int>>, int> patIndex;
    std::map<size_t, int> recordIndex;  // offset of a record → pattern, or -1 - steps for a Rest
    std::array<int, kSyrTracks> trackIns{};
    for (int t = 0; t < kSyrTracks; ++t) trackIns[size_t(t)] = r.u16(36 + 2 * size_t(t));
    const auto patternOf = [&](size_t rec) -> int {
        if (const auto it = recordIndex.find(rec); it != recordIndex.end()) return it->second;
        const int steps = std::clamp<int>(r.u16(rec), 1, ymseq::kSteps);
        const size_t bpmAt = r.u16(rec + 2);
        std::vector<int> streams;
        bool any = bpmAt != 0;
        for (int t = 0; t < tracks; ++t) {
            streams.push_back(r.u16(rec + 4 + 2 * size_t(t)));
            any = any || streams.back() != 0;
        }
        if (!any) return recordIndex[rec] = -1 - steps;
        std::vector<uint8_t> bpm;
        for (int s = 0; bpmAt && s < steps; ++s) bpm.push_back(r.u8(bpmAt + size_t(s)));
        auto key = std::make_tuple(steps, bpm, streams);
        if (const auto it = patIndex.find(key); it != patIndex.end()) return recordIndex[rec] = it->second;
        if (int(patterns.size()) >= ymseq::kPatterns) {
            ++patsLost;
            return recordIndex[rec] = -1 - steps;
        }
        ymseq::Pattern p;
        p.steps = steps;
        for (int s = 0; s < int(bpm.size()); ++s) p.bpm[size_t(s)] = bpm[size_t(s)];
        // Channel tracks.
        for (int t = 0; t < kSyrTracks; ++t) {
            if (!((mask >> t) & 1u) || !streams[size_t(t)]) continue;
            const int len = ownLen[size_t(t)]  ? ownLen[size_t(t)]
                            : divQ[size_t(t)] ? ymengine::seqDivisionSteps(steps, divP[size_t(t)], divQ[size_t(t)])
                                              : steps;
            const auto st = decodeStream(r, size_t(streams[size_t(t)]), len, bad);
            ymseq::Lane& l = p.edit(t);
            const int trackOct = state.seq.tracks[size_t(t)].octave;
            for (int s = 0; s < len; ++s) {
                int note = -1, ins = -1;
                const size_t i = size_t(s);
                for (const Field& f : st[i]) {
                    switch (f.code) {
                    case kSyrIns: ins = f.arg; break;
                    case kSyrVol: l.vol[i] = uint8_t(std::min(f.arg, 15)); break;
                    case kSyrSrc: l.mix[i] = uint8_t(f.arg); break;
                    case kSyrTie: l.tie[i] = 1; break;
                    case kSyrGat: l.gat[i] = uint8_t(std::clamp<long>(std::lround(f.arg * 100.0 / 32768), 1, 255)); break;
                    case kSyrFine: {
                        const int fine = int16_t(uint16_t(f.arg));
                        const int xx = int(std::lround(fine / 2.56)) + ymengine::kFineCmdCenter;
                        l.setCmd(s, ymengine::seqCmd(SeqCmd::Fine, std::clamp(xx, 0, ymengine::kFineCmdMax)));
                        break;
                    }
                    case kSyrSpeed: l.setCmd(s, ymengine::seqCmd(SeqCmd::Speed, f.arg)); break;
                    case kSyrVib: l.setCmd(s, ymengine::seqCmd(SeqCmd::Vibrato, f.arg)); break;
                    case kSyrMod: l.setCmd(s, ymengine::seqCmd(SeqCmd::Mod, f.arg)); break;
                    case kSyrShape: l.setCmd(s, ymengine::seqCmd(SeqCmd::Shape, f.arg)); break;
                    case kSyrRetrig: l.setCmd(s, ymengine::seqCmd(SeqCmd::Retrig, f.arg)); break;
                    case kSyrSync: l.setCmd(s, ymengine::seqCmd(SeqCmd::Sync, f.arg)); break;
                    case kSyrVolSlide: l.setCmd(s, ymengine::seqCmd(SeqCmd::VolSlide, f.arg)); break;
                    case kSyrNoiseSlide: l.setCmd(s, ymengine::seqCmd(SeqCmd::NoiseSlide, f.arg)); break;
                    case kSyrCut: l.setCmd(s, ymengine::seqCmd(SeqCmd::Cut, f.arg)); break;
                    case kSyrDelay: l.setCmd(s, ymengine::seqCmd(SeqCmd::Delay, f.arg)); break;
                    // vxx: for now 1 for the other Step volume than the track's (its table 6 below), 0 for
                    // its own (that of the first step: the track's own again at each pass, as the module writes it,
                    // no vxx); made Scaled or Subtracted below, once the tracks' own are known from their tables.
                    case kSyrVolMode: {
                        const bool alt = int8_t(uint8_t(f.arg)) < t;
                        if (alt || s) l.setCmd(s, ymengine::seqCmd(SeqCmd::VolMode, alt ? 1 : 0));
                        break;
                    }
                    // Retrigger, as STYMREPL plays it
                    case kSyrRtg: l.rtg[i] = uint8_t(std::clamp(f.arg, 0, 3)); break;
                    case kSyrArp: l.setCmd(s, ymengine::seqCmd(SeqCmd::Arpeggiator, f.arg ? 1 : 0)); break;
                    case kSyrSld:  // slide, as STYMREPL plays it
                        l.slide[i] = (f.arg & 0x80) ? 1 : 0;
                        l.slc[i] = uint8_t(std::min(f.arg & 0x7f, ymengine::kSlideCurves - 1));
                        break;
                    default:
                        if (f.code < 0x80) note = f.code;
                        else ++cmdLost;
                    }
                }
                if (note < 0) continue;
                // MIDI note → octave and note of the track (octaves 0 to 9; the notes outside clamped).
                const int n = std::clamp(note, 12, 119);
                if (n != note) ++notesOut;
                l.pat[i] = int16_t(n % 12);
                l.oct[i] = int8_t(ymseq::octaveCode(n / 12 - 1, trackOct));
                const int snd = ins >= 0 ? ins : trackIns[size_t(t)];
                l.ins[i] = uint16_t(snd < int(patches.size()) ? snd + 1 : 0);
            }
            // VOL: the routine's held steps name their level, 15 when they name none.
            ymengine::seqVolsFromLevels(l, len);
        }
        // The Digidrum track: its hits on rows 0 to 7, the slot's pad, OCT and TON where it plays at another
        // rate than the slot's; CUT, TIE, Hxx, Sxx and Zxx.
        if (drumOn && streams[size_t(kSyrDrumTrack)]) {
            const auto st = decodeStream(r, size_t(streams[size_t(kSyrDrumTrack)]), steps, bad);
            ymseq::Lane& l = p.edit(kSyrDrumTrack);
            for (int s = 0; s < steps; ++s) {
                const size_t i = size_t(s);
                for (const Field& f : st[i]) {
                    if (f.code < 0x80) {
                        if (f.code >= int(drumIn.size()) || !drumIn[f.code].len || drumIn[f.code].note < 0) {
                            ++drumLost;
                            continue;
                        }
                        const DrumIn& d = drumIn[f.code];
                        const int row = std::clamp(d.note - (drumOct + 1) * 12, 0, ymengine::kDigidrumPads - 1);
                        if (row != d.note - (drumOct + 1) * 12) ++notesOut;
                        DrumSlotIn& sl = drumSlots[d.slot];
                        if (sl.root < 0) sl = {d.hz, d.note, d.channel, d.at, d.len};
                        if (d.len > sl.len) sl.at = d.at, sl.len = d.len;
                        if (sl.hz > 0 && d.hz > 0) {
                            const double want = sl.hz * std::pow(2.0, (d.note - sl.root) / 12.0);
                            const int tr = int(std::lround(12 * std::log2(d.hz / want)));
                            const int oct = std::clamp(tr / 12, -3, 3);
                            l.oct[i] = int8_t(oct);
                            l.ton[i] = int8_t(std::clamp(tr - 12 * oct, -12, 12));
                        }
                        l.pat[i] = int16_t(row);
                        ++drumNotes;
                        // The pad of the row: the track's, or a Digidrum instrument's where the track's plays another
                        // slot.
                        if (drumPads[size_t(row)] < 0) drumPads[size_t(row)] = d.slot;
                        if (drumPads[size_t(row)] != d.slot) {
                            int kit = -1;
                            for (int k = 0; k < int(drumKits.size()) && kit < 0; ++k)
                                if (drumKits[size_t(k)][size_t(row)] < 0 || drumKits[size_t(k)][size_t(row)] == d.slot)
                                    kit = k;
                            if (kit < 0) {
                                kit = int(drumKits.size());
                                drumKits.emplace_back();
                                drumKits.back().fill(-1);
                            }
                            drumKits[size_t(kit)][size_t(row)] = d.slot;
                            kitFix.push_back({int(patterns.size()), s, kit});
                        }
                        continue;
                    }
                    switch (f.code) {
                    case kSyrCut:  // CUT alone; after a hit: C00, the hit before stops when that one waits
                        if (l.pat[i] >= 0) l.setCmd(s, ymengine::seqCmd(SeqCmd::Cut, 0));
                        else l.cut[i] = 1;
                        break;
                    case kSyrDelay: l.setCmd(s, ymengine::seqCmd(SeqCmd::Delay, f.arg)); break;
                    case kSyrGat:  // the hit held over the steps after it (the low byte; the high one: the Dxx of
                        l.tie[i] = 1;  // the hit it is held to, which that step carries)
                        for (int k = 1; k < (f.arg & 0xff); ++k) l.tie[size_t((s + k) % steps)] = 1;
                        break;
                    case kSyrSrc:
                        l.setCmd(s, ymengine::seqCmd(SeqCmd::DigiChannel,
                                                     std::clamp(f.arg - 1, 0, ymengine::kDigiChannelCmdMax)));
                        break;
                    case kSyrSpeed: l.setCmd(s, ymengine::seqCmd(SeqCmd::Speed, f.arg)); break;
                    case kSyrSync: l.setCmd(s, ymengine::seqCmd(SeqCmd::Sync, f.arg)); break;
                    default: ++cmdLost;
                    }
                }
            }
        }
        // The DMA tracks: their notes on tracks 5 to 12, an instrument of the sound each, Oxx where it starts
        // further in its sample.
        for (int t = kSyrDmaTrack0; dmaAt && t < std::min(tracks, kSyrDmaTrack0 + kSyrDmaTracks); ++t) {
            if (!((mask >> t) & 1u) || !streams[size_t(t)]) continue;
            const auto st = decodeStream(r, size_t(streams[size_t(t)]), steps, bad);
            ymseq::Lane& l = p.edit(t);
            const int trackOct = state.seq.tracks[size_t(t)].octave;
            for (int s = 0; s < steps; ++s) {
                int note = -1, snd = dmaTrackSound[size_t(t - kSyrDmaTrack0)];  // an INS names the note's other sound
                const size_t i = size_t(s);
                for (const Field& f : st[i]) {
                    switch (f.code) {
                    case kSyrIns: snd = f.arg; break;
                    case kSyrVol: l.vol[i] = uint8_t(std::min(f.arg, 15)); break;
                    case kSyrTie: l.tie[i] = 1; break;
                    case kSyrGat: l.gat[i] = uint8_t(std::clamp<long>(std::lround(f.arg * 100.0 / 32768), 1, 255)); break;
                    case kSyrSpeed: l.setCmd(s, ymengine::seqCmd(SeqCmd::Speed, f.arg)); break;
                    case kSyrSync: l.setCmd(s, ymengine::seqCmd(SeqCmd::Sync, f.arg)); break;
                    case kSyrCut: l.setCmd(s, ymengine::seqCmd(SeqCmd::Cut, f.arg)); break;
                    case kSyrDelay: l.setCmd(s, ymengine::seqCmd(SeqCmd::Delay, f.arg)); break;
                    case kSyrRtg: l.rtg[i] = uint8_t(std::clamp(f.arg, 0, 3)); break;  // 
                    default:
                        if (f.code < 0x80) note = f.code;
                        else ++cmdLost;
                    }
                }
                if (note < 0) continue;
                const int n = std::clamp(note, 12, 119);
                if (n != note) ++notesOut;
                l.pat[i] = int16_t(n % 12);
                l.oct[i] = int8_t(ymseq::octaveCode(n / 12 - 1, trackOct));
                l.ins[i] = uint16_t(dmaNoteIns(snd, note));
                if (snd >= 0 && snd < int(dmaIn.size()) && dmaIn[size_t(snd)].oxx)
                    l.setCmd(s, ymengine::seqCmd(SeqCmd::Offset, dmaIn[size_t(snd)].oxx));
                ++dmaNotes;
                dmaUsed.set(size_t(t - kSyrDmaTrack0));
            }
            ymengine::seqVolsFromLevels(l, steps);  // 
        }
        // The STE's bass, treble and LMC1992 commands on track 1.
        if (tracks > kSyrToneTrack && ((mask >> kSyrToneTrack) & 1u) && streams[size_t(kSyrToneTrack)]) {
            const auto st = decodeStream(r, size_t(streams[size_t(kSyrToneTrack)]), steps, bad);
            static constexpr SeqCmd kLmc[] = {SeqCmd::SteBass, SeqCmd::SteTreble, SeqCmd::LmcMaster,
                                              SeqCmd::LmcLeft, SeqCmd::LmcRight,  SeqCmd::LmcMix};
            for (int s = 0; s < steps; ++s)
                for (const Field& f : st[size_t(s)])
                    if (f.code >= kSyrBass && f.code <= kSyrLmcMix)
                        p.edit(0).setCmd(s, ymengine::seqCmd(kLmc[f.code - kSyrBass], f.arg));
            res.steTone = true;
        }
        p.compact();
        patterns.push_back(std::move(p));
        const int idx = int(patterns.size()) - 1;
        patIndex[key] = idx;
        return recordIndex[rec] = idx;
    };

    // Songs.
    const size_t songTable = r.u16(10);
    std::vector<ymseq::Song> all;
    int differ = 0, songsLost = 0;
    struct Timing {
        int timing = 0, speed = 0, glen = 0;
        std::array<uint8_t, ymengine::kGrooveSteps> groove{};
        uint32_t tempoK = 0, tempoStep = 0;
        bool operator==(const Timing&) const = default;
    };
    std::optional<Timing> first;
    for (int k = 0; k < songs; ++k) {
        if (k >= ymseq::kSongsMax) {
            ++songsLost;
            continue;
        }
        const size_t s = r.u16(songTable + 2 * size_t(k));
        Timing tm;
        tm.timing = r.u8(s);
        tm.speed = r.u8(s + 1);
        tm.glen = r.u8(s + 2);
        for (int g = 0; g < ymengine::kGrooveSteps; ++g) tm.groove[size_t(g)] = r.u8(s + 4 + size_t(g));
        tm.tempoK = r.u32(s + 20);
        tm.tempoStep = r.u32(s + 24);
        if (!first) first = tm;
        else differ += !(tm == *first);
        const int items = r.u16(s + 28), loopItem = std::min<int>(r.u16(s + 30), items);
        std::vector<Item> list;
        for (int i = 0; i < items; ++i) {
            const size_t it = s + kSyrSongSize + kSyrItemSize * size_t(i);
            Item x;
            const int pat = patternOf(r.u16(it));
            if (pat >= 0) x.pattern = pat;
            else x.steps = -1 - pat;
            x.bpm = r.u16(it + 2);
            x.noteOff = (r.u16(it + 4) & 1) != 0;
            list.push_back(x);
        }
        const auto same = [](const Item& a, const Item& b) {
            return a.pattern == b.pattern && a.steps == b.steps && a.bpm == b.bpm && a.noteOff == b.noteOff;
        };
        // The second pass found at the end of the first: the restart point there.
        const std::vector<Item> pass1(list.begin(), list.begin() + loopItem), pass2(list.begin() + loopItem, list.end());
        int restart = -1;
        for (int i = 0; i < int(pass1.size()) && !pass2.empty(); ++i)
            if (int(pass1.size()) - i == int(pass2.size()) &&
                std::equal(pass2.begin(), pass2.end(), pass1.begin() + i, same)) {
                restart = i;
                break;
            }
        ymseq::Song song;
        const auto add = [&](const std::vector<Item>& v, size_t from, size_t to, bool mark) {
            for (size_t i = from; i < to;) {
                const Item& x = v[i];
                size_t j = i + 1;
                Item more = x;
                more.noteOff = false;  // the repeats of a NoteOff entry release at their first item alone
                while (j < to && same(v[j], more) && j - i < size_t(ymseq::kSongRepeatMax)) ++j;
                ymseq::SongEntry e;
                if (x.pattern >= 0) e.pat = x.pattern;
                else {
                    e.kind = x.noteOff ? ymseq::SongKind::NoteOff : ymseq::SongKind::Rest;
                    e.arg = x.steps;
                }
                e.rep = int(j - i);
                e.bpm = x.bpm;
                e.restart = mark && i == from;
                song.entries.push_back(std::move(e));
                i = j;
            }
        };
        if (restart >= 0) {
            add(pass1, 0, size_t(restart), false);
            add(pass1, size_t(restart), pass1.size(), restart > 0);
        } else {
            add(pass1, 0, pass1.size(), false);
            add(pass2, 0, pass2.size(), true);
        }
        all.push_back(std::move(song));
    }
    if (bad) {
        out.error = "The module is damaged.";
        return out;
    }
    if (patterns.empty()) {
        out.error = "The module has no note to import.";
        return out;
    }

    // ---- Project ----
    res.patterns = int(patterns.size());
    for (size_t k = 0; k < patterns.size(); ++k) {
        state.seq.patterns[k] = std::move(patterns[k]);
        state.seq.used.set(k);
    }
    const int nSongs = int(all.size());
    state.seq.setSongs(std::move(all), 0);
    for (size_t i = 0; i < patches.size(); ++i) {
        state.instruments[i] = {};
        state.instruments[i].used = true;
        state.instruments[i].patch = patches[i];
        state.instruments[i].arp = arps[i];
    }
    if (arpDivision) {  // the arpeggios follow the tempo
        state.global.arpClock = ymengine::ArpClock::Tempo;
        state.global.arpDivision = uint8_t(std::min(arpDivision, 255));
    }
    // The DMA slots of the groups that notes play and their instruments.
    std::map<int, int> slotOf;
    for (const auto& [grp, detune] : dmaIns)
        if (!slotOf.count(grp) && int(slotOf.size()) < ymengine::kDmaSlotsMax) slotOf.emplace(grp, int(slotOf.size()));
    for (const auto& [grp, k] : slotOf) {
        const DmaGroup& g = dmaGroups[size_t(grp)];
        const int root = int(std::clamp(std::lround(g.root), 0L, 127L));
        ymengine::DmaSlot d;
        d.rate = uint8_t(dmaRate);
        d.root = uint8_t(root);
        d.loop = g.loop;
        d.cents = std::clamp((root - g.root) * 100, -ymengine::kDmaCentsMax, ymengine::kDmaCentsMax);
        state.dma.slots[size_t(k)] = d;
        state.dmaSamples[size_t(k)] = std::vector<int8_t>(reinterpret_cast<const int8_t*>(m.data() + g.at),
                                                          reinterpret_cast<const int8_t*>(m.data() + g.at + g.len));
        state.dmaNames[size_t(k)] = "DMA " + std::to_string(k + 1);
    }
    for (size_t j = 0; j < dmaIns.size(); ++j) {
        Instrument& dst = state.instruments[patches.size() + j];
        dst = Instrument{};
        dst.used = true;
        const auto it = slotOf.find(dmaIns[j].first);
        dst.name = "DMA " + std::to_string(it != slotOf.end() ? it->second + 1 : 1);
        dst.patch.generator = Generator::Dma;
        dst.patch.dmaSlot = int16_t(it != slotOf.end() ? it->second : 0);
        dst.patch.detuneCents = dmaIns[j].second;
    }
    // The Digidrum slots of the hits, at their own index: the 4-bit values the routine plays, the rate of the
    // slot's first hit at its note, the channel; the track's pads, the Digidrum instruments after the others.
    int kitsLost = 0;
    for (const auto& [slot, sl] : drumSlots) {
        DigidrumSlotState d;
        d.name = "Digi " + std::to_string(slot + 1);
        d.play.rateHz = sl.hz > 0 ? sl.hz : ymengine::kDigidrumRate;
        d.play.root = uint8_t(std::clamp(sl.root, 0, 127));
        d.play.channel = uint8_t(sl.channel);
        std::vector<uint8_t> v(m.begin() + std::ptrdiff_t(sl.at), m.begin() + std::ptrdiff_t(sl.at + sl.len));
        for (uint8_t& x : v) x &= 15;
        d.play.end = uint32_t(v.size());
        state.digidrums[size_t(slot)] = std::move(v);
        state.digiSlots[size_t(slot)] = std::move(d);
    }
    if (!drumSlots.empty()) {
        auto& pads = state.tracks[size_t(kSyrDrumTrack)].patch.digiPads;
        pads = TrackPatch{}.digiPads;
        for (int k = 0; k < ymengine::kDigidrumPads; ++k)
            if (drumPads[size_t(k)] >= 0) pads[size_t(k)] = uint8_t(drumPads[size_t(k)]);
        state.seq.tracks[size_t(kSyrDrumTrack)].octave = drumOct;
        state.seq.tracks[size_t(kSyrDrumTrack)].length = 0;
        state.global.digidrumChannel[0] = uint8_t(std::min<int>(r.u8(50), 2));
        const size_t kitAt = patches.size() + dmaIns.size();
        for (size_t k = 0; k < drumKits.size(); ++k) {
            if (int(kitAt + k) >= maxIns) {
                ++kitsLost;
                continue;
            }
            Instrument& dst = state.instruments[kitAt + k];
            dst = Instrument{};
            dst.used = true;
            dst.name = "Kit " + std::to_string(k + 1);
            dst.patch.generator = Generator::Digidrum;
            dst.patch.digiPads = pads;
            for (int q = 0; q < ymengine::kDigidrumPads; ++q)
                if (drumKits[k][size_t(q)] >= 0) dst.patch.digiPads[size_t(q)] = uint8_t(drumKits[k][size_t(q)]);
        }
        for (const KitFix& f : kitFix)
            if (int(kitAt) + f.kit < maxIns)
                state.seq.patterns[size_t(f.pattern)].edit(kSyrDrumTrack).ins[size_t(f.step)] =
                    uint16_t(kitAt + size_t(f.kit) + 1);
    }
    for (int t = 0; t < kSyrTracks; ++t) {
        state.seq.tracks[size_t(t)].length = ownLen[size_t(t)];
        state.tracks[size_t(t)].seq.length = ownLen[size_t(t)];
    }
    const Timing& tm = *first;
    state.global.timing = tm.timing ? ymengine::SeqTiming::Bpm : ymengine::SeqTiming::Ticks;
    res.ticksTiming = !tm.timing;
    state.global.speed = uint8_t(std::clamp(tm.speed, 1, int(ymengine::kSpeedMax)));
    state.global.grooveLength = uint8_t(std::clamp(tm.glen, 1, ymengine::kGrooveSteps));
    for (int g = 0; g < ymengine::kGrooveSteps; ++g) state.global.groove[size_t(g)] = tm.groove[size_t(g)];
    // Frames played: n of m calls of the routine and the start of their count (+70 to +72), with the Ticks
    // timing; 0 of 0: every call.
    // Step volume: Subtracted when a track's table carries the steps VOL takes off (below); Scaled plays the
    // others as they are.
    state.global.volSubtract = false;
    for (int t = 0; t < int(state.seq.tracks.size()); ++t) state.seq.tracks[size_t(t)].stepVol = state.tracks[size_t(t)].seq.stepVol = 0;
    state.global.framesPlayed = state.global.framesOf = state.global.framesPhase = 0;
    if (const int n = r.u8(70), m = r.u8(71); !tm.timing && n >= 1 && n < m && m <= ymengine::kFramesOfMax) {
        state.global.framesPlayed = uint8_t(n);
        state.global.framesOf = uint8_t(m);
        state.global.framesPhase = uint8_t(std::clamp<int>(r.u8(72), m - n, m - 1));
        res.framesPlayed = n;
        res.framesOf = m;
    }
    // Steps per beat: 60 × rate × 65536 / tempoK; the tempo: tempoK / tempoStep.
    if (tm.tempoK) {
        const double spb = 60.0 * vblHz * 65536 / tm.tempoK;
        size_t best = 0;
        for (size_t i = 1; i < ymengine::kStepsPerBeat.size(); ++i)
            if (std::fabs(ymengine::kStepsPerBeat[i] - spb) < std::fabs(ymengine::kStepsPerBeat[best] - spb)) best = i;
        state.global.resolution = uint8_t(best);
        // (with Ticks too: the echo's repeats follow the tempo)
        if (tm.tempoStep) res.tempo = float(double(tm.tempoK) / tm.tempoStep);
    }
    // The division of each track at the resolution found: the one whose steps last divP / divQ of the Song's.
    for (int t = 0; t < kSyrTracks; ++t) {
        int div = -1;
        for (int k = 0; divQ[size_t(t)] && k < ymengine::kSeqResolutions && div < 0; ++k)
            if (int p = 1, q = 1; ymengine::seqDivision(state.global.resolution, k, p, q) && p == divP[size_t(t)] &&
                                  q == divQ[size_t(t)])
                div = k;
        if (divQ[size_t(t)] && div < 0) res.remarks.push_back("Own division of a track not found at the Song's resolution.");
        state.seq.tracks[size_t(t)].division = div;
        state.tracks[size_t(t)].seq.division = div;
    }

    res.songs = nSongs;
    res.entries = state.seq.song.size();
    res.instruments = int(patches.size() + dmaIns.size()) + std::max(0, int(drumKits.size()) - kitsLost);
    if (!drumSlots.empty()) {
        res.digidrums = true;
        res.drumTracks = {kSyrDrumTrack};
        res.samples = int(drumSlots.size());
    }
    if (!slotOf.empty()) {
        res.dmaSlots = int(slotOf.size());
        res.dmaTrack = kSyrDmaTrack0;
        for (int k = 1; k < kSyrDmaTracks; ++k)
            if (dmaUsed.test(size_t(k))) res.sampleTracks.push_back(kSyrDmaTrack0 + k);
        // More than one DMA track, or the mix for the YM: the eight sample tracks of Sample Mix.
        if (flags & 8) res.sampleMix = int(SampleMix::Ym);
        else if (!res.sampleTracks.empty()) res.sampleMix = int(SampleMix::Dma);
        for (int k = 0; k < kSyrDmaTracks; ++k)
            if (dmaUsed.test(size_t(k)))
                res.dmaTracks.push_back({kSyrDmaTrack0 + k, dmaGate[size_t(k)], dmaLevel[size_t(k)]});
    }
    for (int k = 0; k < res.patterns; ++k)
        for (int t = kSyrDmaTrack0; t < kSyrDmaTrack0 + kSyrDmaTracks; ++t)
            for (int s = 0; s < ymseq::kSteps; ++s) res.notes += state.seq.patterns[size_t(k)].lane(t).pat[size_t(s)] >= 0;
    for (int k = 0; k < res.patterns; ++k)
        for (int t = 0; t <= kSyrDrumTrack; ++t)
            for (int s = 0; s < ymseq::kSteps; ++s) res.notes += state.seq.patterns[size_t(k)].lane(t).pat[size_t(s)] >= 0;
    res.speed = state.global.speed;
    res.vblHz = uint32_t(std::clamp<int>(vblHz, int(kVblMinHz), int(kVblMaxHz)));
    res.vblMilliHz = res.vblHz * 1000;
    res.vblRate = vblChoiceFor(res.vblHz);
    res.ste = (flags & 1) != 0;
    res.mode = ymengine::VoiceMode::Authentic3;
    // Gate and level of tracks 1 to 3.
    const size_t atten = r.u16(18);
    std::array<bool, kSyrTracks> ownSub{};  // the track's tables Subtracted
    for (int t = 0; t < kSyrTracks; ++t) {
        res.gates.push_back(std::clamp<int>(int(std::lround(r.u16(30 + 2 * size_t(t)) * 100.0 / 32768)), 5, 95));
        bool sub = false;
        res.levels.push_back(float(std::max(0, levelOf(r, atten + 256 * size_t(t), &sub))));
        if (sub) state.global.volSubtract = true;
        ownSub[size_t(t)] = sub;
    }
    // vxx: the Step volume each one gives, from the track's own; a track whose own is not the Project's
    // (a module with a vxx, flag bit 8: both kinds of tables in it) gets its own Step volume.
    if (flags & 256)
        for (int t = 0; t < kSyrTracks; ++t) {
            const bool own = ownSub[size_t(t)];
            if (own != state.global.volSubtract) {
                const int sv = int(own ? ymengine::StepVol::Subtracted : ymengine::StepVol::Scaled);
                state.seq.tracks[size_t(t)].stepVol = state.tracks[size_t(t)].seq.stepVol = sv;
            }
            for (ymseq::Pattern& p : state.seq.patterns)
                for (int st = 0; st < ymseq::kSteps; ++st)
                    if (const uint16_t c = p.lane(t).cmdAt(SeqCmd::VolMode, st)) {
                        const bool sub = ymengine::seqCmdParam(c) ? !own : own;
                        p.edit(t).setCmd(st, ymengine::seqCmd(SeqCmd::VolMode, sub ? ymengine::kVolModeSubtracted
                                                                                  : ymengine::kVolModeScaled));
                    }
        }

    auto& n = res.remarks;
    if (songsLost) n.push_back("Songs beyond " + std::to_string(ymseq::kSongsMax) + ": " + std::to_string(songsLost) + ".");
    if (differ)
        n.push_back("Songs at another speed, groove or tempo than the first, played at its: " + std::to_string(differ) + ".");
    if (patsLost)
        n.push_back("Patterns beyond " + std::to_string(ymseq::kPatterns) + ", played as rests: " + std::to_string(patsLost) + ".");
    if (insLost)
        n.push_back("Sounds beyond " + std::to_string(maxIns) + " instruments, played by the track's: " + std::to_string(insLost) + ".");
    if (notesOut) n.push_back("Notes outside octaves 0 to 9, clamped: " + std::to_string(notesOut) + ".");
    if (cmdLost) n.push_back("Commands without a free cell: " + std::to_string(cmdLost) + ".");
    if (arpApprox) n.push_back("Arpeggios rebuilt in Table mode, their turn shortened or within -12 to +24.");
    if (drumLost) n.push_back("Digidrum hits without their sample: " + std::to_string(drumLost) + ".");
    if (kitsLost)
        n.push_back("Digidrum kits beyond " + std::to_string(maxIns) + " instruments, played by the track's pads: " +
                    std::to_string(kitsLost) + ".");
    if (drumNotes) n.push_back("Digidrum samples rebuilt from the part the hits play, in 4 bits.");
    if (dmaInsLost) n.push_back("DMA notes beyond " + std::to_string(maxIns) + " instruments, played by the track's: " +
                                std::to_string(dmaInsLost) + ".");
    if (dmaNotes) n.push_back("DMA samples rebuilt in mono, from the first sample a note plays.");
    n.push_back("Sounds rebuilt from what the routine plays.");
    out.import = std::move(res);
    return out;
}

std::vector<std::string> replayBinImportMessage(const RegisterImport& r, const std::string& fileName) {
    std::vector<std::string> lines = {"Replay BIN imported", "", fileName};
    lines.push_back(count(3 + (r.digidrums ? 1 : 0) + int(r.dmaTracks.size()), "track", "tracks") + ", " + count(r.patterns, "pattern", "patterns") + ", " +
                    count(r.instruments, "instrument", "instruments") + ", " + count(r.songs, "Song", "Songs") + ".");
    if (r.tempo > 0 && !r.ticksTiming)  // a Ticks module's tempo only paces its echoes
        lines.push_back("Tempo " + std::to_string(int(std::lround(r.tempo))) + " BPM, replay at " +
                        std::to_string(r.vblHz) + " Hz, " + voiceModeName(r.mode) + ".");
    else
        lines.push_back("Ticks: speed " + std::to_string(r.speed) + " at " + std::to_string(r.vblHz) + " Hz, " +
                        voiceModeName(r.mode) + ".");
    if (!r.remarks.empty()) {
        lines.emplace_back("");
        lines.emplace_back("Not as in the module:");
        for (const std::string& x : r.remarks) lines.push_back("• " + x);
    }
    return lines;
}

}  // namespace stym::plugin
