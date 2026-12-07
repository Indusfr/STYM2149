// STYM2149 — plugincore: the target format of a project
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of TargetFormat.h: the rules of each target format, the reasons shown for greyed-out settings, the
// list of issues and their removal, and the dry-run export.
#include "plugincore/TargetFormat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

#include "plugincore/ArkosExport.h"
#include "plugincore/Mapping.h"
#include "plugincore/MaxYmExport.h"
#include "plugincore/TTrakExport.h"
#include "plugincore/YmtExport.h"
#include "ymengine/Pitch.h"

namespace stym::plugin {

using ymengine::Generator;
using ymengine::SeqCmd;
using ymengine::VoiceMode;

namespace {

std::string why(TargetFormat t, std::string_view what) {
    return "Target format " + std::string(targetName(t)) + ": " + std::string(what);
}

bool ste3(TargetFormat t) noexcept { return t == TargetFormat::MaxYm; }  // keeps an STE (bass and treble)
bool atariClockOnly(TargetFormat t) noexcept {
    return t == TargetFormat::MaxYm || t == TargetFormat::TTrak || t == TargetFormat::YmTracker;
}
bool loopsLost(TargetFormat t) noexcept {
    return t == TargetFormat::MaxYm || t == TargetFormat::TTrak || t == TargetFormat::YmTracker;
}

// Name of a generator as the interface shows it, for the reasons and the issue lines.
std::string_view generatorName(Generator g) noexcept {
    switch (g) {
    case Generator::Chip: return "Chip Voice";
    case Generator::Sid: return "SID Voice";
    case Generator::Digidrum: return "Digidrum";
    case Generator::SyncBuzzer: return "Sync Buzzer";
    case Generator::Chipdrum: return "Chipdrum";
    case Generator::Dma: return "DMA";
    case Generator::Fm: return "FM Voice";
    }
    return "";
}

// The commands YM-Tracker has no effect for (YmtExport.cpp).
constexpr std::array kYmtLostCommands = {SeqCmd::PitchSlide, SeqCmd::EnvSlide,  SeqCmd::NoiseSlide, SeqCmd::Offset,
                                         SeqCmd::Fine,       SeqCmd::Lfo,       SeqCmd::VolGlide,   SeqCmd::EnvCurve,
                                         SeqCmd::NoiseCurve, SeqCmd::Sync,      SeqCmd::SteBass,    SeqCmd::SteTreble,
                                         SeqCmd::LmcMaster,  SeqCmd::LmcLeft,   SeqCmd::LmcRight,   SeqCmd::LmcMix,
                                         // Sxx, dxx, uxx
                                         SeqCmd::SidDepth,   SeqCmd::TimerBDetune, SeqCmd::Strum};

// The replay rates a target plays: those it does, or the nearest it does to `hz`.
bool vblAllowed(TargetFormat t, double hz) noexcept {
    switch (t) {
    case TargetFormat::MaxYm: return std::lround(hz) <= 255;
    case TargetFormat::TTrak: {
        const long r = std::lround(hz);
        return std::abs(hz - double(r)) < 1e-6 && (r == 50 || r == 100 || r == 150 || r == 200);
    }
    case TargetFormat::YmTracker: return hz <= 100 + 1e-6;
    default: return true;
    }
}
// The replay rate nearest to `hz` that target t plays.
double nearestVbl(TargetFormat t, double hz) noexcept {
    switch (t) {
    case TargetFormat::MaxYm: return std::min(hz, 255.0);
    case TargetFormat::TTrak: {
        double best = 50;
        for (const double r : {50.0, 100.0, 150.0, 200.0})
            if (std::abs(r - hz) < std::abs(best - hz)) best = r;
        return best;
    }
    case TargetFormat::YmTracker: return std::min(hz, 100.0);
    default: return hz;
    }
}

// The rate played by the VBL parameters (its preset as named, or VblHz).
double vblOf(const ParamValues& v) noexcept {
    const int c = intValue(v, Global::VblRate);
    if (c >= 0 && c < kVblCustom) return double(kVblMilliRates[size_t(c)]) / 1000;
    return double(value(v, Global::VblHz));
}
// Sets the VBL Rate parameter to the preset of `hz`, or to Custom with that frequency.
void setVbl(ParamValues& v, double hz) noexcept {
    for (size_t i = 0; i < kVblRates.size(); ++i)
        if (std::abs(double(kVblRates[i]) - hz) < 1e-6) {
            v[size_t(paramIndex(Global::VblRate))] = float(i);
            return;
        }
    v[size_t(paramIndex(Global::VblRate))] = float(kVblCustom);
    v[size_t(paramIndex(Global::VblHz))] = float(hz);
}

std::string trackLabel(const ParamValues& v, int t) {
    const std::string n = authenticTrackName(voiceMode(v), steMachine(v), t, true);
    return n.empty() ? "Track " + std::to_string(t + 1) : n;
}

// The features of a sound that `t` cannot export, in their order.
std::vector<TargetFeature> lostFeatures(TargetFormat t, const ymengine::TrackPatch& p) {
    std::vector<TargetFeature> out;
    if (t != TargetFormat::YmTracker) return out;
    if (p.lfo.on || p.lfo2.on) out.push_back(TargetFeature::Lfo);
    if (p.echo.on) out.push_back(TargetFeature::Echo);
    if (p.detuneCents != 0 || p.analogCents != 0) out.push_back(TargetFeature::Detune);
    if (p.ymPad) out.push_back(TargetFeature::YmPad);
    if (p.hardSync) out.push_back(TargetFeature::HardSync);
    if (p.link) out.push_back(TargetFeature::Link);
    if (p.envTuned && p.envFineCents != 0) out.push_back(TargetFeature::BuzzerFine);
    if (p.ornamentOn) {
        const int len = std::clamp<int>(p.ornamentLength, 1, ymengine::kOrnamentSteps);
        bool rows = false, noise = false;
        for (int i = 0; i < len; ++i) {
            const auto k = size_t(i);
            noise = noise || p.ornamentNoise[k];
            rows = rows || p.rows.noise[k] || p.rows.mix[k] || p.rows.gen[k] || p.rows.fix[k] || p.rows.env[k] ||
                   p.rows.envPer[k] || p.rows.timer[k];
        }
        if (rows) out.push_back(TargetFeature::TableRows);
        if (noise) out.push_back(TargetFeature::TableNoise);
    }
    return out;
}
// Switches off in a sound every feature that target t cannot export (removeTargetIssues).
void clearFeatures(TargetFormat t, ymengine::TrackPatch& p) {
    for (const TargetFeature f : lostFeatures(t, p)) {
        switch (f) {
        case TargetFeature::Lfo: p.lfo.on = p.lfo2.on = false; break;
        case TargetFeature::Echo: p.echo.on = false; break;
        case TargetFeature::Detune: p.detuneCents = p.analogCents = 0; break;
        case TargetFeature::YmPad: p.ymPad = false; break;
        case TargetFeature::HardSync: p.hardSync = false; break;
        case TargetFeature::Link: p.link = 0; break;
        case TargetFeature::BuzzerFine: p.envFineCents = 0; break;
        case TargetFeature::TableRows:
            p.rows.noise.fill(0);
            p.rows.mix.fill(0);
            p.rows.gen.fill(0);
            p.rows.fix.fill(0);
            p.rows.env.fill(0);
            p.rows.envPer.fill(0);
            p.rows.timer.fill(0);
            break;
        case TargetFeature::TableNoise: p.ornamentNoise.fill(0); break;
        default: break;
        }
    }
}

// The tracks a project plays (switched on), within those of its mode.
std::vector<int> playedTracks(const ParamValues& v) {
    std::vector<int> out;
    for (int t = 0; t < std::min(trackCount(v), kTracks); ++t)
        if (intValue(v, t, Track::On)) out.push_back(t);
    return out;
}

// The step cells `t` cannot export in one track of one pattern: what they are, counted; `clear` empties them.
bool laneLost(TargetFormat t, ymseq::Lane& l, int steps, bool clear, std::map<std::string, int>& counts) {
    bool changed = false;
    auto lost = [&](const std::string& what) { ++counts[what]; };
    for (int s = 0; s < steps; ++s) {
        const auto ss = size_t(s);
        for (int k = 1; k <= ymengine::kSeqCmdKinds; ++k) {
            const auto kind = SeqCmd(k);
            if (!l.cmdAt(kind, s) || targetWhyCommand(t, kind).empty()) continue;
            lost(std::string{ymengine::kSeqCmdLetters[size_t(k)], 'x', 'x'} + " commands");
            if (clear) l.clearCmd(kind, s), changed = true;
        }
        if (const int fx = std::min<int>(l.fx[ss], ymengine::kSeqFxMax); fx > 0) {
            const int g = ymengine::kSeqFxGen[size_t(fx)];
            if (g >= 0 && !targetWhyGenerator(t, Generator(g)).empty()) {
                lost("GEN steps " + std::string(generatorName(Generator(g))));
                if (clear) l.fx[ss] = 0, changed = true;
            }
        }
        if (t == TargetFormat::YmTracker) {
            if (l.cnd[ss]) {
                lost("CND steps");
                if (clear) l.cnd[ss] = 0, changed = true;
            }
            if (l.rtg[ss]) {
                lost("RTG steps");
                if (clear) l.rtg[ss] = 0, changed = true;
            }
            if (l.mix[ss]) {
                lost("SRC steps");
                if (clear) l.mix[ss] = 0, changed = true;
            }
            for (int c = 0; c < ymengine::kSeqChordVoices; ++c)
                if (l.vpat[size_t(c)][ss] >= 0) {
                    lost("Chord notes");
                    if (clear) {
                        l.vpat[size_t(c)][ss] = -1;
                        l.voct[size_t(c)][ss] = 0;
                        l.vdur[size_t(c)][ss] = 0;
                        changed = true;
                    }
                }
        }
    }
    return changed;
}

// Every lane of every created pattern, on the tracks a project plays: what `t` cannot export there, counted, and
// (clear) emptied; the DMA tracks of an STE whose notes maxYMiser leaves out, emptied too.
void scanPatterns(const ParamValues& v, NonParamState& s, TargetFormat t, bool clear,
                  std::map<std::string, int>& counts) {
    const VoiceMode mode = voiceMode(v);
    const int ste = steMachine(v);
    const std::vector<int> tracks = playedTracks(v);
    for (int p = 0; p < ymseq::kPatterns; ++p) {
        if (!s.seq.used[size_t(p)]) continue;
        ymseq::Pattern& pat = s.seq.patterns[size_t(p)];
        const int steps = std::clamp(pat.steps, 1, ymseq::kSteps);
        for (const int tr : tracks) {
            if (!pat.lanes[size_t(tr)]) continue;
            if (ste && dmaTrack(mode, ste, tr) && !targetWhyDma(t).empty()) {
                if (pat.lanes[size_t(tr)]->hasNotes(steps)) {
                    ++counts["Notes on DMA tracks (patterns)"];
                    if (clear) pat.lanes[size_t(tr)] = nullptr;
                }
                continue;
            }
            ymseq::Lane copy = *pat.lanes[size_t(tr)];
            if (laneLost(t, copy, steps, clear, counts) && clear) pat.edit(tr) = copy;
        }
        if (clear) pat.compact();
    }
}

}  // namespace

TargetFormat targetOf(const NonParamState& s) noexcept {
    return s.target < kTargetFormats ? TargetFormat(s.target) : TargetFormat::None;
}

std::string_view targetName(TargetFormat t) noexcept {
    switch (t) {
    case TargetFormat::MaxYm: return "maxYMiser";
    case TargetFormat::TTrak: return "TTrak";
    case TargetFormat::YmTracker: return "YM-Tracker";
    case TargetFormat::Arkos: return "Arkos Tracker";
    default: return "None";
    }
}

std::string_view targetTag(TargetFormat t) noexcept {
    switch (t) {
    case TargetFormat::MaxYm: return "MYM";
    case TargetFormat::TTrak: return "TTRK";
    case TargetFormat::YmTracker: return "YMT";
    case TargetFormat::Arkos: return "AKS";
    default: return "";
    }
}

std::string_view targetFeatureName(TargetFeature f) noexcept {
    switch (f) {
    case TargetFeature::Lfo: return "LFO";
    case TargetFeature::Echo: return "Echo";
    case TargetFeature::Detune: return "Detune and Analog";
    case TargetFeature::YmPad: return "YM Pad";
    case TargetFeature::HardSync: return "Hard sync";
    case TargetFeature::Link: return "Link";
    case TargetFeature::BuzzerFine: return "buzzer fine tune";
    case TargetFeature::TableRows: return "NP, MIX, GEN, FIX, ENV, EPR and TMR table rows";
    case TargetFeature::TableNoise: return "noise steps of tables";
    case TargetFeature::DigidrumLoop: return "Digidrum loops";
    default: return "";
    }
}

std::string targetWhyMode(TargetFormat t, VoiceMode mode) {
    const int chips = chipCount(mode);
    switch (t) {
    case TargetFormat::MaxYm:
    case TargetFormat::TTrak: return chips == 1 ? "" : why(t, "Authentic 3ch only");
    case TargetFormat::YmTracker: return chips == 1 || chips == 2 ? "" : why(t, "Authentic 3ch or Multi-PSG 2 only");
    case TargetFormat::Arkos: return chips >= 1 ? "" : why(t, "Authentic 3ch or Multi-PSG only");
    default: return "";
    }
}

std::string targetWhySte(TargetFormat t) {
    return t == TargetFormat::None || ste3(t) ? "" : why(t, "Atari ST only");
}

std::string targetWhyDma(TargetFormat t) { return t == TargetFormat::None ? "" : why(t, "no STE DMA sound"); }

std::string targetWhySteTone(TargetFormat t) {
    return t == TargetFormat::None || ste3(t) ? "" : why(t, "no STE bass and treble");
}

std::string targetWhyClock(TargetFormat t, int clockChoice) {
    if (!atariClockOnly(t) || (clockChoice >= kClockAtariSt && clockChoice <= kClockAtariSte)) return "";
    return why(t, "the Atari ST and STE clocks only");
}

std::string targetWhyTimerFree(TargetFormat t) {
    return t == TargetFormat::MaxYm || t == TargetFormat::TTrak ? why(t, "MFP timer only") : "";
}

std::string targetWhyVbl(TargetFormat t, double hz) {
    if (vblAllowed(t, hz)) return "";
    switch (t) {
    case TargetFormat::MaxYm: return why(t, "replay rates up to 255 Hz");
    case TargetFormat::TTrak: return why(t, "replay at 50, 100, 150 or 200 Hz");
    default: return why(t, "replay rates up to 100 Hz");
    }
}

std::string targetWhyA4(TargetFormat t, double hz) {
    return t == TargetFormat::YmTracker && std::abs(hz - ymengine::kA4Hz) > 1e-9 ? why(t, "A4 at 440 Hz only") : "";
}

std::string targetWhySwing(TargetFormat t) { return t == TargetFormat::YmTracker ? why(t, "no swing") : ""; }

std::string targetWhyGenerator(TargetFormat t, Generator g) {
    switch (t) {
    case TargetFormat::YmTracker:
        if (g == Generator::Fm || g == Generator::Chipdrum) return why(t, "no " + std::string(generatorName(g)));
        return "";
    case TargetFormat::Arkos:
        if (g == Generator::Fm || g == Generator::SyncBuzzer) return why(t, "no " + std::string(generatorName(g)));
        return "";
    default: return "";
    }
}

std::string targetWhyCommand(TargetFormat t, SeqCmd k) {
    const std::string name{ymengine::kSeqCmdLetters[size_t(k)], 'x', 'x'};
    if (t == TargetFormat::YmTracker) {
        if (std::find(kYmtLostCommands.begin(), kYmtLostCommands.end(), k) != kYmtLostCommands.end())
            return why(t, "no " + name + " command");
        return "";
    }
    if ((k == SeqCmd::SteBass || k == SeqCmd::SteTreble) && !targetWhySteTone(t).empty())
        return why(t, "no " + name + " command");
    // The LMC1992's volumes and mix: the native project and its SNDH; maxYMiser's U command sends the
    // volumes, not the mix.
    if (t == TargetFormat::MaxYm && k == SeqCmd::LmcMix) return why(t, "no " + name + " command");
    if (t != TargetFormat::None && t != TargetFormat::MaxYm &&
        (k == SeqCmd::LmcMaster || k == SeqCmd::LmcLeft || k == SeqCmd::LmcRight || k == SeqCmd::LmcMix))
        return why(t, "no " + name + " command");
    return "";
}

std::string targetWhyRow(TargetFormat t, ymseq::Row r) {
    if (t != TargetFormat::YmTracker) return "";
    switch (r) {
    case ymseq::Row::Cnd: return why(t, "no CND row");
    case ymseq::Row::Rtg: return why(t, "no RTG row");
    case ymseq::Row::Mix: return why(t, "no SRC row");
    default: return "";
    }
}

std::string targetWhyFeature(TargetFormat t, TargetFeature f) {
    if (f == TargetFeature::DigidrumLoop) return loopsLost(t) ? why(t, "no Digidrum loops") : "";
    return t == TargetFormat::YmTracker ? why(t, "no " + std::string(targetFeatureName(f))) : "";
}

std::vector<std::string> targetIssues(const ParamValues& v, const NonParamState& s, TargetFormat t) {
    std::vector<std::string> out;
    if (t == TargetFormat::None) return out;
    const VoiceMode mode = voiceMode(v);
    if (!targetWhyMode(t, mode).empty()) out.push_back("Voices: " + voiceModeName(mode));
    const int chips = std::max(1, chipCount(mode));
    for (int c = 0; c < chips; ++c) {
        const std::string psg = chips > 1 ? " of PSG " + std::to_string(c + 1) : "";
        const bool ste = intValue(v, machineParam(c, MachineField::Computer)) != 0;
        if (ste && !targetWhySte(t).empty()) out.push_back("Computer" + psg + ": STE");
        if (ste && !targetWhySteTone(t).empty() &&
            (intValue(v, machineParam(c, MachineField::Bass)) != 0 ||
             intValue(v, machineParam(c, MachineField::Treble)) != 0))
            out.push_back("STE bass and treble" + psg);
        const int clock = clockPlayed(v, c);  // the Authentic modes: the Atari one of the machine
        if (!targetWhyClock(t, clock).empty()) {
            const auto& names = paramSpec(paramIndex(machineParam(c, MachineField::Clock))).choices;
            out.push_back("Chip clock" + psg + ": " +
                          std::string(names[size_t(std::clamp(clock, 0, int(names.size()) - 1))]));
        }
    }
    if (intValue(v, Global::Timer) != 0 && !targetWhyTimerFree(t).empty()) out.push_back("Timer: Free");
    if (const double hz = vblOf(v); !targetWhyVbl(t, hz).empty()) out.push_back("VBL rate: " + vblHzText(hz) + " Hz");
    if (const double a4 = value(v, Global::A4Hz); !targetWhyA4(t, a4).empty())
        out.push_back("Tuning A4: " + vblHzText(a4) + " Hz");
    if (intValue(v, Global::Swing) != 50 && s.global.timing != ymengine::SeqTiming::Ticks &&
        !targetWhySwing(t).empty())
        out.push_back("Swing: " + std::to_string(intValue(v, Global::Swing)) + " %");

    // Sounds: the tracks played, then the instruments.
    for (const int tr : playedTracks(v)) {
        const Generator g = effectiveGenerator(v, tr);
        if (!targetWhyGenerator(t, g).empty()) out.push_back(trackLabel(v, tr) + ": " + std::string(generatorName(g)));
        for (const TargetFeature f : lostFeatures(t, s.tracks[size_t(tr)].patch))
            out.push_back(trackLabel(v, tr) + ": " + std::string(targetFeatureName(f)));
    }
    for (int i = 0; i < ymengine::kInstruments; ++i) {
        const Instrument& in = s.instruments[size_t(i)];
        if (!in.used) continue;
        const std::string name = "Instrument " + std::to_string(i + 1);
        if (!targetWhyGenerator(t, in.patch.generator).empty())
            out.push_back(name + ": " + std::string(generatorName(in.patch.generator)));
        for (const TargetFeature f : lostFeatures(t, in.patch))
            out.push_back(name + ": " + std::string(targetFeatureName(f)));
    }
    if (loopsLost(t)) {
        int loops = 0;
        for (int i = 0; i < ymengine::kDigidrumSlotsMax; ++i)
            loops += !s.digidrums[size_t(i)].empty() && s.digiSlots[size_t(i)].play.loop;
        if (loops) out.push_back("Looped Digidrums: " + std::to_string(loops));
    }

    // Steps.
    std::map<std::string, int> counts;
    scanPatterns(v, const_cast<NonParamState&>(s), t, false, counts);  // clear false: nothing is written
    for (const auto& [what, n] : counts) out.push_back(what + ": " + std::to_string(n));
    return out;
}

void removeTargetIssues(ParamValues& v, NonParamState& s, TargetFormat t) {
    if (t == TargetFormat::None) return;
    const VoiceMode mode = voiceMode(v);
    auto set = [&](Global g, float x) { v[size_t(paramIndex(g))] = x; };
    std::map<std::string, int> counts;
    // The steps first, while the DMA tracks of an STE are still where they are.
    scanPatterns(v, s, t, true, counts);
    const int chips = std::max(1, chipCount(mode));
    for (int c = 0; c < chips; ++c) {
        if (!targetWhySteTone(t).empty()) {
            set(machineParam(c, MachineField::Bass), 0);
            set(machineParam(c, MachineField::Treble), 0);
        }
        if (!targetWhySte(t).empty() && intValue(v, machineParam(c, MachineField::Computer)) != 0) {
            set(machineParam(c, MachineField::Computer), 0);
            clockFollowsComputer(v, c);  // Atari ST
        }
        if (!targetWhyClock(t, clockPlayed(v, c)).empty())  // the Atari clock of the machine
            set(machineParam(c, MachineField::Clock),
                float(atariClockOf(intValue(v, machineParam(c, MachineField::Computer)) > 0)));
    }
    if (!targetWhyTimerFree(t).empty()) set(Global::Timer, 0);
    if (const double hz = vblOf(v); !targetWhyVbl(t, hz).empty()) setVbl(v, nearestVbl(t, hz));
    if (!targetWhyA4(t, value(v, Global::A4Hz)).empty()) set(Global::A4Hz, float(ymengine::kA4Hz));
    if (!targetWhySwing(t).empty()) set(Global::Swing, 50);
    for (const int tr : playedTracks(v)) {
        const int gi = paramIndex(tr, Track::Generator);
        if (!targetWhyGenerator(t, Generator(int(std::lround(v[size_t(gi)])))).empty())
            v[size_t(gi)] = float(int(Generator::Chip));
        clearFeatures(t, s.tracks[size_t(tr)].patch);
    }
    for (int i = 0; i < ymengine::kInstruments; ++i) {
        Instrument& in = s.instruments[size_t(i)];
        if (!in.used) continue;
        if (!targetWhyGenerator(t, in.patch.generator).empty()) in.patch.generator = Generator::Chip;
        clearFeatures(t, in.patch);
    }
    if (loopsLost(t))
        for (auto& slot : s.digiSlots) slot.play.loop = false;
}

std::optional<TargetCheck> checkTargetExport(const ParamValues& v, const NonParamState& s, TargetFormat t,
                                             const std::atomic<bool>* cancel) {
    TargetCheck out;
    switch (t) {
    case TargetFormat::MaxYm: {
        const auto r = exportMaxYm(v, s, cancel);
        if (!r) return std::nullopt;
        out.error = r->error;
        if (r->value) out.remarks = r->value->remarks;
        return out;
    }
    case TargetFormat::TTrak: {
        const auto r = exportTtrak(v, s, "Check", cancel);
        if (!r) return std::nullopt;
        out.error = r->error;
        if (r->value) out.remarks = r->value->remarks;
        return out;
    }
    case TargetFormat::YmTracker: {
        const YmtExportResult r = exportYmt(v, s, "Check");
        if (cancel && cancel->load(std::memory_order_relaxed)) return std::nullopt;
        out.error = r.error;
        if (r.value) out.remarks = r.value->remarks;
        return out;
    }
    case TargetFormat::Arkos: {
        const auto r = exportArkos(v, s, "Check", cancel);
        if (!r) return std::nullopt;
        out.error = r->error;
        if (r->value) out.remarks = r->value->remarks;
        return out;
    }
    default: return std::nullopt;
    }
}

}  // namespace stym::plugin
