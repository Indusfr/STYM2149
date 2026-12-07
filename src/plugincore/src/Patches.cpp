// STYM2149 — plugincore: Patches library (libSnap, libApply, file)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Patches.h: a track's sound to and from a patch of the prototype's library (JSON keys in its units),
// the library file, and the Track FX presets and Modulation table texts.
#include "plugincore/Patches.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "plugincore/Mapping.h"
#include "plugincore/ProjectFiles.h"

namespace stym::plugin {

using json::Value;

namespace {

// Default values of a new track of the prototype (mkCh), for the keys missing from an entry.
constexpr double kDefEp = 400;  // EP of the prototype (× 32 for the chip)

double num(const Value& o, std::string_view key, double fallback) {
    const Value* v = o.find(key);
    return v ? v->number(fallback) : fallback;
}

int flag(bool b) { return b ? 1 : 0; }

template <class Array>
Value list(const Array& a) {
    Value out = Value::array();
    for (const auto& x : a) out.push(Value(double(x)));
    return out;
}

// A row of the Modulation table: its 64 first steps, the prototype's, while the steps beyond them keep `fill`; all
// 128 otherwise.
template <class Array>
Value table(const Array& a, int fill) {
    size_t n = a.size();
    if (std::all_of(a.begin() + 64, a.end(), [fill](auto x) { return int(x) == fill; })) n = 64;
    Value out = Value::array();
    for (size_t i = 0; i < n; ++i) out.push(Value(double(a[i])));
    return out;
}

// Array of integers: completed with `fill` beyond its length (ornNorm, arpeggio table). Values are rounded and
// clamped to the element type; a non-finite one becomes `fill`.
template <class Array>
void readList(const Value& o, std::string_view key, Array& out, int fill) {
    const Value* v = o.find(key);
    const std::vector<Value> none;
    const std::vector<Value>& items = v && v->isArray() ? v->items() : none;
    using T = typename Array::value_type;
    for (size_t i = 0; i < out.size(); ++i) {
        const double x = i < items.size() ? items[i].number(fill) : fill;
        out[i] = std::isfinite(x) ? T(std::clamp<double>(std::round(x), std::numeric_limits<T>::min(),
                                                         std::numeric_limits<T>::max()))
                                  : T(fill);
    }
}

// Instrument sequences, keys specific to STYM2149: written only when not default, so that a patch without
// sequences stays the prototype's.
template <class Array>
bool allZero(const Array& a) {
    return std::all_of(a.begin(), a.end(), [](auto x) { return x == 0; });
}

// An LFO.
Value lfoValue(const ymengine::TrackLfo& lfo) {
    Value l = Value::object();
    l.set("on", Value(flag(lfo.on)));
    l.set("shape", Value(int(lfo.shape)));
    l.set("to", Value(int(lfo.target)));
    l.set("sync", Value(flag(lfo.sync)));
    l.set("hz", Value(lfo.hz));
    l.set("div", Value(int(lfo.division)));
    l.set("depth", Value(lfo.depth));
    l.set("retrig", Value(flag(lfo.retrig)));
    if (lfo.phase != 0) l.set("phase", Value(lfo.phase));  // start phase, in turns
    // LFO on a Track FX setting
    if (lfo.target == ymengine::LfoTarget::TrackFx) l.set("fx", Value(int(lfo.fxParam)));
    return l;
}
// An "lfo" object of a patch into an LFO, each value brought back into its range (missing: the default).
void readLfo(const Value& l, ymengine::TrackLfo& lfo) {
    const ymengine::TrackLfo def;
    auto finite = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    auto index = [&](std::string_view key, double fallback, int n) {
        return std::clamp(finite(std::round(num(l, key, fallback)), fallback), 0.0, double(n - 1));
    };
    lfo.on = num(l, "on", 0) != 0;
    lfo.shape = ymengine::LfoShape(index("shape", 0, ymengine::kLfoShapes));
    lfo.target = ymengine::LfoTarget(index("to", 0, ymengine::kLfoTargets));
    lfo.sync = num(l, "sync", 0) != 0;
    lfo.hz = finite(num(l, "hz", def.hz), def.hz);
    lfo.division = uint8_t(index("div", def.division, ymengine::kLfoDivisions));
    lfo.depth = finite(num(l, "depth", def.depth), def.depth);
    lfo.retrig = num(l, "retrig", 1) != 0;
    const double ph = finite(num(l, "phase", 0), 0);
    lfo.phase = ph - std::floor(ph);
    lfo.fxParam = uint8_t(index("fx", 0, ymengine::kFxModCount));  // LFO on a Track FX setting
}
// The effects of a track, its filter's envelope and key tracking: every setting, ranges
// brought back with the state (sanitize).
Value fxValue(const ymengine::TrackFx& t) {
    const ymengine::FxParams& f = t.fx;
    Value x = Value::object();
    x.set("filter", Value(int(f.filter)));
    x.set("cutoff", Value(f.cutoffHz));
    x.set("res", Value(f.resonance));
    x.set("phaser", Value(flag(f.phaser)));
    x.set("phRate", Value(f.phaserRate));
    x.set("phDepth", Value(f.phaserDepth));
    x.set("phFb", Value(f.phaserFeedback));
    x.set("phMix", Value(f.phaserMix));
    x.set("flanger", Value(flag(f.flanger)));
    x.set("flRate", Value(f.flangerRate));
    x.set("flDepth", Value(f.flangerDepth));
    x.set("flFb", Value(f.flangerFeedback));
    x.set("flMix", Value(f.flangerMix));
    x.set("tape", Value(flag(f.tape)));
    x.set("drive", Value(f.drive));
    x.set("wow", Value(f.wow));
    x.set("chorus", Value(flag(f.chorus)));
    x.set("chMode", Value(int(f.chorusMode)));
    x.set("chRate", Value(f.chorusRate));
    x.set("chDepth", Value(f.chorusDepth));
    x.set("chMix", Value(f.chorusMix));
    x.set("reverb", Value(flag(f.reverb)));
    x.set("rvSize", Value(f.reverbSize));
    x.set("rvDamp", Value(f.reverbDamp));
    x.set("rvMix", Value(f.reverbMix));
    x.set("comp", Value(flag(f.comp)));
    x.set("cpThr", Value(f.thresholdDb));
    x.set("cpRatio", Value(f.ratio));
    x.set("cpAtk", Value(f.attackMs));
    x.set("cpRel", Value(f.releaseMs));
    x.set("cpMakeup", Value(f.makeupDb));
    x.set("envOct", Value(t.envOct));
    x.set("envA", Value(t.envAttackMs));
    x.set("envD", Value(t.envDecayMs));
    x.set("envS", Value(t.envSustain));
    x.set("envR", Value(t.envReleaseMs));
    x.set("key", Value(t.keyTrack));
    x.set("mix", Value(t.mix));  // Insert
    x.set("phSync", Value(flag(f.phaserSync)));  // Sync
    x.set("phDiv", Value(int(f.phaserDiv)));
    x.set("flSync", Value(flag(f.flangerSync)));
    x.set("flDiv", Value(int(f.flangerDiv)));
    x.set("chSync", Value(flag(f.chorusSync)));
    x.set("chDiv", Value(int(f.chorusDiv)));
    x.set("drType", Value(int(f.driveType)));  // Drive
    x.set("drDrive", Value(f.driveAmount));
    x.set("drTone", Value(f.driveTone));
    x.set("drMix", Value(f.driveMix));
    // The chain: the order as the digits of its blocks ("70123456"), the Echo as an 8 at its place
    // ("701234568" by default), the Bypass, the Mix of the Compressor.
    std::string chain;
    for (uint8_t b : f.order) chain += char('0' + b);
    chain.insert(std::min<size_t>(t.echoPlace, chain.size()), 1, char('0' + ymengine::kFxBlocks));
    x.set("chain", Value(chain));
    x.set("bypass", Value(flag(f.bypass)));
    x.set("cpMix", Value(f.compMix));
    // Gate, EQ, Crusher, Delay, Width, the Mix of the Filter and the Tape, the bypass of each block, the key.
    x.set("gate", Value(flag(f.gate)));
    x.set("gtThr", Value(f.gateThresholdDb));
    x.set("gtRange", Value(f.gateRangeDb));
    x.set("gtAtk", Value(f.gateAttackMs));
    x.set("gtRel", Value(f.gateReleaseMs));
    x.set("eq", Value(flag(f.eq)));
    x.set("eqLoHz", Value(f.eqLowHz));
    x.set("eqLo", Value(f.eqLowDb));
    x.set("eqMidHz", Value(f.eqMidHz));
    x.set("eqMid", Value(f.eqMidDb));
    x.set("eqQ", Value(f.eqMidQ));
    x.set("eqHiHz", Value(f.eqHighHz));
    x.set("eqHi", Value(f.eqHighDb));
    x.set("crush", Value(flag(f.crusher)));
    x.set("crBits", Value(f.crushBits));
    x.set("crDown", Value(f.crushDown));
    x.set("crMix", Value(f.crushMix));
    x.set("delay", Value(flag(f.delay)));
    x.set("dlTime", Value(f.delayMs));
    x.set("dlFb", Value(f.delayFeedback));
    x.set("dlMix", Value(f.delayMix));
    x.set("dlSync", Value(flag(f.delaySync)));
    x.set("dlPing", Value(flag(f.delayPing)));
    x.set("dlDiv", Value(int(f.delayDiv)));
    x.set("width", Value(flag(f.width)));
    x.set("wdAmount", Value(f.widthAmount));
    x.set("wdHaas", Value(f.haasMs));
    x.set("ftMix", Value(f.filterMix));
    x.set("tpMix", Value(f.tapeMix));
    x.set("bypassed", Value(int(f.bypassMask)));
    x.set("cpKey", Value(int(f.sideChain)));
    return x;
}
// A patch's "fx" object into the track effects, key by key, every value clamped to its range (missing: the default).
void readFx(const Value& x, ymengine::TrackFx& t) {
    const ymengine::TrackFx def;
    const ymengine::FxParams& e = def.fx;
    ymengine::FxParams& f = t.fx;
    auto real = [&](std::string_view key, double fallback) {
        const double v = num(x, key, fallback);
        return std::isfinite(v) ? v : fallback;
    };
    auto on = [&](std::string_view key) { return num(x, key, 0) != 0; };
    auto index = [&](std::string_view key, int n) {
        return int(std::clamp(std::round(real(key, 0)), 0.0, double(n - 1)));
    };
    f.filter = ymengine::FilterType(index("filter", ymengine::kFilterTypes));
    f.cutoffHz = real("cutoff", e.cutoffHz);
    f.resonance = real("res", e.resonance);
    f.phaser = on("phaser");
    f.phaserRate = real("phRate", e.phaserRate);
    f.phaserDepth = real("phDepth", e.phaserDepth);
    f.phaserFeedback = real("phFb", e.phaserFeedback);
    f.phaserMix = real("phMix", e.phaserMix);
    f.flanger = on("flanger");
    f.flangerRate = real("flRate", e.flangerRate);
    f.flangerDepth = real("flDepth", e.flangerDepth);
    f.flangerFeedback = real("flFb", e.flangerFeedback);
    f.flangerMix = real("flMix", e.flangerMix);
    f.tape = on("tape");
    f.drive = real("drive", e.drive);
    f.wow = real("wow", e.wow);
    f.chorus = on("chorus");
    f.chorusMode = ymengine::ChorusMode(index("chMode", ymengine::kChorusModes));
    f.chorusRate = real("chRate", e.chorusRate);
    f.chorusDepth = real("chDepth", e.chorusDepth);
    f.chorusMix = real("chMix", e.chorusMix);
    f.reverb = on("reverb");
    f.reverbSize = real("rvSize", e.reverbSize);
    f.reverbDamp = real("rvDamp", e.reverbDamp);
    f.reverbMix = real("rvMix", e.reverbMix);
    f.comp = on("comp");
    f.thresholdDb = real("cpThr", e.thresholdDb);
    f.ratio = real("cpRatio", e.ratio);
    f.attackMs = real("cpAtk", e.attackMs);
    f.releaseMs = real("cpRel", e.releaseMs);
    f.makeupDb = real("cpMakeup", e.makeupDb);
    t.envOct = real("envOct", def.envOct);
    t.envAttackMs = real("envA", def.envAttackMs);
    t.envDecayMs = real("envD", def.envDecayMs);
    t.envSustain = real("envS", def.envSustain);
    t.envReleaseMs = real("envR", def.envReleaseMs);
    t.keyTrack = real("key", def.keyTrack);
    t.mix = real("mix", def.mix);  // Insert; without it, all through the effects
    // Sync; without it, the rates in Hz.
    auto division = [&](std::string_view key) {
        return uint8_t(std::clamp(std::round(real(key, ymengine::kFxSyncDivDefault)), 0.0,
                                  double(ymengine::kLfoDivisions - 1)));
    };
    f.phaserSync = on("phSync");
    f.phaserDiv = division("phDiv");
    f.flangerSync = on("flSync");
    f.flangerDiv = division("flDiv");
    f.chorusSync = on("chSync");
    f.chorusDiv = division("chDiv");
    // Drive; without it, off.
    f.driveType = ymengine::DriveType(index("drType", ymengine::kDriveTypes));
    f.driveAmount = real("drDrive", e.driveAmount);
    f.driveTone = real("drTone", e.driveTone);
    f.driveMix = real("drMix", e.driveMix);
    // The chain; without it, the default order. The Echo's place, its 8; without it, the last.
    t.echoPlace = ymengine::kFxBlocks;
    if (const Value* c = x.find("chain"); c && c->isString()) {
        const std::string& d = c->string();
        ymengine::FxOrder o;
        o.fill(uint8_t(ymengine::kFxBlocks));
        size_t n = 0;
        for (size_t k = 0; k < d.size() && k <= o.size(); ++k) {
            const int b = d[k] >= '0' && d[k] <= '0' + ymengine::kFxBlocks ? d[k] - '0' : -1;  // up to '='
            if (b == ymengine::kFxBlocks) t.echoPlace = uint8_t(k);
            else if (n < o.size()) o[n++] = uint8_t(b < 0 ? ymengine::kFxBlocks : b);
        }
        f.order = ymengine::fxOrder(o);
    }
    f.bypass = on("bypass");
    f.compMix = real("cpMix", e.compMix);
    // without them, off and their defaults.
    f.gate = on("gate");
    f.gateThresholdDb = real("gtThr", e.gateThresholdDb);
    f.gateRangeDb = real("gtRange", e.gateRangeDb);
    f.gateAttackMs = real("gtAtk", e.gateAttackMs);
    f.gateReleaseMs = real("gtRel", e.gateReleaseMs);
    f.eq = on("eq");
    f.eqLowHz = real("eqLoHz", e.eqLowHz);
    f.eqLowDb = real("eqLo", e.eqLowDb);
    f.eqMidHz = real("eqMidHz", e.eqMidHz);
    f.eqMidDb = real("eqMid", e.eqMidDb);
    f.eqMidQ = real("eqQ", e.eqMidQ);
    f.eqHighHz = real("eqHiHz", e.eqHighHz);
    f.eqHighDb = real("eqHi", e.eqHighDb);
    f.crusher = on("crush");
    f.crushBits = real("crBits", e.crushBits);
    f.crushDown = real("crDown", e.crushDown);
    f.crushMix = real("crMix", e.crushMix);
    f.delay = on("delay");
    f.delayMs = real("dlTime", e.delayMs);
    f.delayFeedback = real("dlFb", e.delayFeedback);
    f.delayMix = real("dlMix", e.delayMix);
    f.delaySync = on("dlSync");
    f.delayPing = on("dlPing");
    f.delayDiv = uint8_t(std::clamp(std::round(real("dlDiv", e.delayDiv)), 0.0, double(ymengine::kDelayDivisions - 1)));
    f.width = on("width");
    f.widthAmount = real("wdAmount", e.widthAmount);
    f.haasMs = real("wdHaas", e.haasMs);
    f.filterMix = real("ftMix", e.filterMix);
    f.tapeMix = real("tpMix", e.tapeMix);
    f.bypassMask = uint16_t(std::clamp(std::round(real("bypassed", 0)), 0.0, double((1 << ymengine::kFxBlocks) - 1)));
    f.sideChain = int8_t(std::clamp(std::round(real("cpKey", -1)), -1.0, double(ymengine::kTracks - 1)));
}

// Writes the Modulation table rows and the STYM2149-only sound settings of a patch, each only when it differs from the
// default, so that a patch of the prototype stays as it was.
void putSequences(Value& p, const ymengine::TrackPatch& t) {
    const ymengine::TrackPatch def;
    if (!allZero(t.rows.period)) p.set("seqPer", table(t.rows.period, 0));
    if (!allZero(t.rows.noise)) p.set("seqNP", table(t.rows.noise, 0));
    if (!allZero(t.rows.mix)) p.set("seqMix", table(t.rows.mix, 0));
    if (!allZero(t.rows.gen)) p.set("seqGen", table(t.rows.gen, 0));
    if (!allZero(t.rows.fix)) p.set("seqFix", table(t.rows.fix, 0));
    if (!allZero(t.rows.env)) p.set("seqEnv", table(t.rows.env, 0));  // ENV row
    if (!allZero(t.rows.envPer)) p.set("seqEpr", table(t.rows.envPer, 0));  // EPR row, envelope period offset
    if (!allZero(t.rows.timer)) p.set("seqTmr", table(t.rows.timer, 0));  // TMR row, timer's own rate
    if (!allZero(t.rows.sidDepth)) p.set("seqSdp", table(t.rows.sidDepth, 0));  // SDP row, SID depth
    if (!allZero(t.rows.buzzFm)) p.set("seqBfm", table(t.rows.buzzFm, 0));  // BFM row, buzzer FM
    if (t.chipVib.length) {  // chip vibrato: the period units of each step of its cycle
        Value steps = Value::array();
        for (int i = 0; i < t.chipVib.length; ++i) steps.push(Value(double(t.chipVib.delta[size_t(i)])));
        p.set("chipVib", std::move(steps));
        p.set("chipVibOn", Value(flag(t.chipVib.on)));
        if (t.chipVib.octave) p.set("chipVibOct", Value(1));
        if (t.chipVib.free) p.set("chipVibFree", Value(1));  // Free run
    }
    if (t.timerHz > 0) p.set("timerHz", Value(t.timerHz));
    if (t.fixedNote != def.fixedNote) p.set("fixNote", Value(int(t.fixedNote)));
    if (t.detuneCents != 0) p.set("detune", Value(t.detuneCents));
    if (t.analogCents != 0) p.set("analog", Value(t.analogCents));
    if (t.hardSync) p.set("hardSync", Value(1));
    if (t.link) p.set("link", Value(int(t.link)));
    if (t.pitchMatrix != def.pitchMatrix) p.set("pitchMatrix", Value(int(t.pitchMatrix)));
    if (!allZero(t.sidWave)) p.set("sidWave", list(t.sidWave));  // timer waves
    if (t.sidWaveLen != def.sidWaveLen) p.set("sidWaveLen", Value(int(t.sidWaveLen)));
    // Sine-SID phase
    if (t.sidWavePhase != def.sidWavePhase) p.set("sidWavePhase", Value(int(t.sidWavePhase)));
    // Sine-SID period
    if (t.sidWavePeriod != def.sidWavePeriod) p.set("sidWavePeriod", Value(int(t.sidWavePeriod)));
    if (t.sidWidth != def.sidWidth) p.set("sidWidth", Value(int(t.sidWidth)));  // width of the Square
    // The form of the SID wave, always beside the keys of the wave: without it, those keys are read as the
    // patches written before it (getSequences).
    if (t.sidForm != def.sidForm || p.find("sidWave") || p.find("sidWaveLen") || p.find("sidWidth"))
        p.set("sidForm", Value(int(t.sidForm)));
    if (t.fmWave != def.fmWave || t.fmWaveLen != def.fmWaveLen) {  // FM wave
        p.set("fmWave", list(t.fmWave));
        p.set("fmWaveLen", Value(int(t.fmWaveLen)));
    }
    if (t.fmScale != def.fmScale) p.set("fmScale", Value(int(t.fmScale)));  // FM Voice: Ratios or Semitones
    if (t.fmSemi != def.fmSemi) p.set("fmSemi", list(t.fmSemi));
    if (!allZero(t.buzzShapes)) p.set("buzzSteps", list(t.buzzShapes));
    if (t.buzzLen) p.set("buzzLen", Value(int(t.buzzLen)));
    if (!allZero(t.buzzSemis)) p.set("buzzSemis", list(t.buzzSemis));  // buzzer FM
    if (t.syncSquare) p.set("syncSquare", Value(1));                   // sync square
    if (t.buzzB) p.set("timerB", Value(1));                            // Timer B
    if (t.buzzBShape != def.buzzBShape) p.set("timerBShape", Value(int(t.buzzBShape)));
    if (t.buzzBCents != 0) p.set("timerBCents", Value(double(t.buzzBCents)));
    if (t.envTuned) p.set("envTuned", Value(1));  // buzzer
    if (t.envRatioN != def.envRatioN) p.set("envN", Value(int(t.envRatioN)));
    if (t.envRatioD != def.envRatioD) p.set("envD", Value(int(t.envRatioD)));
    if (t.envFineCents != 0) p.set("envFine", Value(t.envFineCents));
    if (t.ymPad) p.set("ymPad", Value(1));
    if (t.lfo != def.lfo) p.set("lfo", lfoValue(t.lfo));     // LFO
    if (t.lfo2 != def.lfo2) p.set("lfo2", lfoValue(t.lfo2));  // LFO 2
    if (t.fx != def.fx) p.set("fx", fxValue(t.fx));            // effects of the track
    if (t.subOct != def.subOct) p.set("subOct", Value(int(t.subOct)));  // sub-oscillator
    if (t.subVolume != def.subVolume) p.set("subVol", Value(int(t.subVolume)));
    // Amplitude of the Modulation grid, when wider than ±12.
    if (t.ornamentRange != def.ornamentRange) p.set("ornRange", Value(int(t.ornamentRange)));
    // Loop point, release part, NSE and VOL rows' own length and speed, when set.
    for (const auto& [key, v] : std::initializer_list<std::pair<const char*, uint8_t>>{
             {"ornLoopAt", t.ornamentLoopStart}, {"ornRelease", t.ornamentRelease}, {"ornNseLen", t.ornamentNoiseLen},
             {"ornNseRate", t.ornamentNoiseRate}, {"ornVolLen", t.ornamentVolLen}, {"ornVolRate", t.ornamentVolRate}})
        if (v) p.set(key, Value(int(v)));
    // Articulation: glide of a Mono track, pitch sweep, noise of the attack, delay of the vibrato.
    if (t.glideMs != def.glideMs) p.set("glide", Value(int(t.glideMs)));
    if (t.sweepSemis != def.sweepSemis) p.set("sweep", Value(int(t.sweepSemis)));
    if (t.sweepMs != def.sweepMs) p.set("sweepMs", Value(int(t.sweepMs)));
    if (t.attackNoise != def.attackNoise) p.set("atkNoise", Value(int(t.attackNoise)));
    if (t.vibDelayMs != def.vibDelayMs) p.set("vibDelay", Value(int(t.vibDelayMs)));
    if (t.echo != def.echo) {  // echo of the notes
        Value x = Value::object();
        x.set("on", Value(flag(t.echo.on)));
        x.set("div", Value(int(t.echo.division)));
        x.set("repeats", Value(int(t.echo.repeats)));
        x.set("drop", Value(int(t.echo.drop)));
        x.set("to", Value(int(t.echo.target)));
        p.set("echo", std::move(x));
    }
}

// Reverse of putSequences: a missing key gives the default, so a patch of the prototype loads without sequences.
void getSequences(const Value& p, ymengine::TrackPatch& t) {
    const ymengine::TrackPatch def;
    readList(p, "seqPer", t.rows.period, 0);
    readList(p, "seqNP", t.rows.noise, 0);
    readList(p, "seqMix", t.rows.mix, 0);
    readList(p, "seqGen", t.rows.gen, 0);
    readList(p, "seqFix", t.rows.fix, 0);
    readList(p, "seqEnv", t.rows.env, 0);  // clamped by sanitize
    readList(p, "seqEpr", t.rows.envPer, 0);  // clamped by sanitize
    readList(p, "seqTmr", t.rows.timer, 0);   // clamped by sanitize
    readList(p, "seqSdp", t.rows.sidDepth, 0);  // clamped by sanitize
    readList(p, "seqBfm", t.rows.buzzFm, 0);    // clamped by sanitize
    t.chipVib = {};  // clamped by sanitize
    if (const Value* c = p.find("chipVib"); c && c->isArray()) {
        readList(p, "chipVib", t.chipVib.delta, 0);
        t.chipVib.length = uint8_t(std::min<size_t>(c->items().size(), t.chipVib.delta.size()));
        t.chipVib.on = num(p, "chipVibOn", 1) != 0;
        t.chipVib.octave = num(p, "chipVibOct", 0) != 0;
        t.chipVib.free = num(p, "chipVibFree", 0) != 0;
    }
    auto finite = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    t.fixedNote = uint8_t(std::clamp(finite(std::round(num(p, "fixNote", def.fixedNote)), def.fixedNote), 0.0, 127.0));
    t.detuneCents = finite(num(p, "detune", 0), 0);
    t.timerHz = finite(num(p, "timerHz", 0), 0);  // clamped by sanitize
    t.analogCents = finite(num(p, "analog", 0), 0);
    t.hardSync = num(p, "hardSync", 0) != 0;
    t.link = uint16_t(std::clamp(finite(std::round(num(p, "link", 0)), 0), 0.0, double(ymengine::kInstruments)));
    t.pitchMatrix = uint16_t(std::clamp(finite(std::round(num(p, "pitchMatrix", def.pitchMatrix)), def.pitchMatrix),
                                        0.0, 65535.0));
    readList(p, "sidWave", t.sidWave, 0);
    readList(p, "buzzSteps", t.buzzShapes, 0);
    readList(p, "buzzSemis", t.buzzSemis, 0);  // clamped by sanitize
    t.syncSquare = num(p, "syncSquare", 0) != 0;  // square restarted by a timer
    t.buzzB = num(p, "timerB", 0) != 0;           // clamped by sanitize
    t.buzzBShape = uint8_t(std::clamp(finite(std::round(num(p, "timerBShape", def.buzzBShape)), def.buzzBShape), 0.0, 15.0));
    t.buzzBCents = float(finite(num(p, "timerBCents", 0), 0));
    auto count = [&](std::string_view key, double fallback = 0) {
        return uint8_t(std::clamp(finite(std::round(num(p, key, fallback)), fallback), 0.0, 255.0));
    };
    // The form of the SID wave. A patch without it was written before: Steps 0 or 1 (or none) was the plain
    // square, whose width counted sixteenths of its period, 8 being half and half; Steps 2 or more played the
    // bars, a Sine when sidWaveSine was lit, one cycle over the 16 bars without its period, drawn on
    // the chip's levels: the Bounce now. As in a project (State.cpp), another width becomes the Square of 16
    // Steps, the same sound.
    using ymengine::SidForm;
    const bool form = p.find("sidForm");
    const bool sine = !form && num(p, "sidWaveSine", 0) != 0;
    t.sidWaveLen = count("sidWaveLen", form ? def.sidWaveLen : 0);
    t.buzzLen = count("buzzLen");
    t.sidWavePhase = uint8_t(std::clamp(finite(std::round(num(p, "sidWavePhase", def.sidWavePhase)), def.sidWavePhase),
                                        0.0, double(ymengine::kSidWaveSteps - 1)));
    const double period = sine ? ymengine::kSidWaveSteps : def.sidWavePeriod;
    t.sidWavePeriod = uint8_t(std::clamp(finite(std::round(num(p, "sidWavePeriod", period)), period),
                                         double(ymengine::kSidWavePeriodMin), double(ymengine::kSidWaveSteps)));
    t.sidWidth = uint8_t(std::clamp(finite(std::round(num(p, "sidWidth", def.sidWidth)), def.sidWidth), 1.0,
                                    double(ymengine::kSidWidthMax)));
    if (form)
        t.sidForm = ymengine::sidFormOf(count("sidForm"));
    else {
        if (t.sidWaveLen >= 2) t.sidForm = sine ? SidForm::Bounce : SidForm::Custom;
        else if (p.find("sidWidth") && t.sidWidth != 2 * ymengine::kSidWidth) {
            t.sidForm = SidForm::Square;
            t.sidWaveLen = uint8_t(ymengine::kSidWaveSteps);
        } else t.sidForm = SidForm::Base;
        if (t.sidForm != SidForm::Square) t.sidWidth = def.sidWidth;
    }
    t.sidWaveLen = uint8_t(t.sidWaveLen < 2 ? ymengine::kSidSquareSteps
                                            : std::min<int>(t.sidWaveLen, ymengine::kSidWaveSteps));
    // FM wave: both keys or neither, the note and its octave by default.
    t.fmWave = def.fmWave;
    t.fmWaveLen = def.fmWaveLen;
    if (p.find("fmWave")) {
        readList(p, "fmWave", t.fmWave, 0);
        for (auto& v : t.fmWave) v = uint8_t(std::min<int>(v, ymengine::kFmMultipleCount - 1));
        t.fmWaveLen = uint8_t(std::clamp<int>(count("fmWaveLen", def.fmWaveLen), 1, ymengine::kSidWaveSteps));
    }
    // Its scale and the wave in semitones: Ratios and the note then its octave by default.
    t.fmScale = ymengine::fmScaleOf(count("fmScale"));
    t.fmSemi = def.fmSemi;
    if (p.find("fmSemi")) {
        readList(p, "fmSemi", t.fmSemi, 0);
        for (auto& v : t.fmSemi) v = uint8_t(std::min<int>(v, ymengine::kFmSemitoneMax));
    }
    t.envTuned = num(p, "envTuned", 0) != 0;
    t.envRatioN = uint8_t(std::clamp(finite(std::round(num(p, "envN", 1)), 1), 1.0, 255.0));
    t.envRatioD = uint8_t(std::clamp(finite(std::round(num(p, "envD", 1)), 1), 1.0, 255.0));
    t.envFineCents = finite(num(p, "envFine", 0), 0);
    t.ymPad = num(p, "ymPad", 0) != 0;
    // LFOs, effects: clamped with the state (sanitize); a patch of before has its LFO
    // as LFO 1, LFO 2 off, and no effects.
    t.lfo = def.lfo;
    if (const Value* l = p.find("lfo"); l && l->isObject()) readLfo(*l, t.lfo);
    t.lfo2 = def.lfo2;
    if (const Value* l = p.find("lfo2"); l && l->isObject()) readLfo(*l, t.lfo2);
    t.fx = def.fx;
    if (const Value* x = p.find("fx"); x && x->isObject()) readFx(*x, t.fx);
    t.subOct = uint8_t(std::clamp(finite(std::round(num(p, "subOct", 0)), 0), 0.0, double(ymengine::kSubOctMax)));
    t.subVolume = uint8_t(std::clamp(finite(std::round(num(p, "subVol", def.subVolume)), def.subVolume), 0.0, 15.0));
    // Without it, ±12, widened to the table's steps with the state (sanitize).
    t.ornamentRange = uint8_t(std::clamp(finite(std::round(num(p, "ornRange", def.ornamentRange)), def.ornamentRange),
                                         double(ymengine::kOrnamentRangeStep), double(ymengine::kOrnamentSemis)));
    // without them, none (clamped with the state, sanitize).
    auto byte = [&](std::string_view key, double hi) {
        return uint8_t(std::clamp(finite(std::round(num(p, key, 0)), 0), 0.0, hi));
    };
    t.ornamentLoopStart = byte("ornLoopAt", ymengine::kOrnamentSteps - 1);
    t.ornamentRelease = byte("ornRelease", ymengine::kOrnamentSteps - 1);
    t.ornamentNoiseLen = byte("ornNseLen", ymengine::kOrnamentSteps);
    t.ornamentNoiseRate = byte("ornNseRate", 4);
    t.ornamentVolLen = byte("ornVolLen", ymengine::kOrnamentSteps);
    t.ornamentVolRate = byte("ornVolRate", 4);
    // Articulation; clamped with the state (sanitize).
    auto art = [&](std::string_view key, double fallback, double lo, double hi) {
        return std::clamp(finite(std::round(num(p, key, fallback)), fallback), lo, hi);
    };
    t.glideMs = uint16_t(art("glide", def.glideMs, 0, ymengine::kGlideMsMax));
    t.sweepSemis = int8_t(art("sweep", 0, -ymengine::kSweepSemisMax, ymengine::kSweepSemisMax));
    t.sweepMs = uint16_t(art("sweepMs", def.sweepMs, 1, ymengine::kSweepMsMax));
    t.attackNoise = uint8_t(art("atkNoise", 0, 0, ymengine::kAttackNoiseMax));
    t.vibDelayMs = uint16_t(art("vibDelay", 0, 0, ymengine::kVibDelayMsMax));
    t.echo = def.echo;  // echo of the notes; clamped with the state (sanitize)
    if (const Value* x = p.find("echo"); x && x->isObject()) {
        auto whole = [&](std::string_view key, double fallback, double lo, double hi) {
            return std::clamp(finite(std::round(num(*x, key, fallback)), fallback), lo, hi);
        };
        t.echo.on = num(*x, "on", 0) != 0;
        t.echo.division = uint8_t(whole("div", def.echo.division, 0, ymengine::kDelayDivisions - 1));
        t.echo.repeats = uint8_t(whole("repeats", def.echo.repeats, 1, ymengine::kEchoRepeatsMax));
        t.echo.drop = uint8_t(whole("drop", def.echo.drop, 0, ymengine::kEchoDropMax));
        t.echo.target = int8_t(whole("to", -1, -1, ymengine::kTracks - 1));
    }
}

// Object member of an entry, or an empty object, so that every key then reads its default.
const Value& member(const Value& e, std::string_view key) {
    static const Value empty = Value::object();
    const Value* v = e.find(key);
    return v && v->isObject() ? *v : empty;
}

}  // namespace

bool inPatch(Track f) noexcept {
    return f != Track::On && !mixerOnly(f) && f != Track::Count;
}

PatchEntry snapPatch(const std::string& name, const ParamValues& v, const NonParamState& state, int track) {
    return snapPatch(name, v, state.tracks[size_t(track)], track);
}

PatchEntry snapPatch(const std::string& name, const ParamValues& v, const ymengine::TrackParams& x, int track) {
    auto iv = [&](Track f) { return Value(intValue(v, track, f)); };
    // Decimal setting: rounded to the decimals of its step (2.37 and not the f32 value 2.3699998...). k = 10 to the
    // number of decimals of the step: 100 for 0.01, 10 for 0.5.
    auto fv = [&](Track f) {
        const ParamSpec& s = paramSpec(paramIndex(track, f));
        const double k = std::pow(10.0, std::ceil(-std::log10(double(s.step))));
        return Value(std::round(double(value(v, track, f)) * k) / k);
    };
    // The keys of the prototype's patch object; the STYM2149 keys (dmaSlot, vibOn, putSequences) only when they differ
    // from the default, so that a plain patch stays the prototype's.
    Value p = Value::object();
    p.set("toneEn", iv(Track::Tone));
    p.set("noiseEn", iv(Track::Noise));
    p.set("mono", iv(Track::Voicing));
    p.set("NP", iv(Track::NoisePeriod));
    p.set("volMode", iv(Track::VolMode));
    p.set("vol4", iv(Track::Volume));
    p.set("EP", Value(double(intValue(v, track, Track::EnvPeriod)) / 32));
    p.set("shape", iv(Track::EnvShape));
    p.set("effect", iv(Track::Generator));
    p.set("sidRatio", fv(Track::SidRatio));
    p.set("sidVmin", iv(Track::SidVmin));
    p.set("slot", Value(int(x.patch.digidrumSlot)));
    if (x.patch.dmaSlot >= 0) p.set("dmaSlot", Value(int(x.patch.dmaSlot)));  // DMA sample
    // Digidrum of each pad, when one is not that of its number.
    if (x.patch.digiPads != ymengine::TrackPatch{}.digiPads) p.set("digiPads", list(x.patch.digiPads));
    p.set("vibDepth", iv(Track::VibDepth));
    p.set("vibRate", fv(Track::VibRate));
    // Vibrato On/Off when it is not what its absence reads: On with a depth (the prototype's vibrato, which has
    // no switch), Off without (the default).
    const int vibOn = intValue(v, track, Track::VibOn);
    if ((vibOn != 0) != (intValue(v, track, Track::VibDepth) > 0)) p.set("vibOn", Value(vibOn));
    p.set("ornOn", Value(flag(x.patch.ornamentOn)));
    p.set("ornLen", Value(int(x.patch.ornamentLength)));
    p.set("ornLoop", Value(flag(x.patch.ornamentLoop)));
    p.set("ornRate", Value(int(x.patch.ornamentRate)));
    p.set("ornTable", table(x.patch.ornamentPitch, 0));
    p.set("ornNse", table(x.patch.ornamentNoise, 0));
    p.set("ornVol", table(x.patch.ornamentVolume, 15));
    p.set("atk", iv(Track::Attack));
    p.set("dcy", iv(Track::Decay));
    p.set("sus", iv(Track::Sustain));
    p.set("rel", iv(Track::Release));
    p.set("adsrChip", iv(Track::AdsrMode));
    putSequences(p, x.patch);

    Value a = Value::object();
    a.set("on", iv(Track::ArpOn));
    a.set("rate", iv(Track::ArpRate));
    a.set("track", Value(flag(x.arp.track)));
    a.set("land", Value(flag(x.arp.land)));
    a.set("mode", Value(int(x.arp.mode)));
    a.set("oct", Value(int(x.arp.octaves)));
    a.set("table", list(x.arp.table));
    a.set("tlen", Value(int(x.arp.length)));
    // written only when not default.
    const ymengine::TrackArp d{};
    if (x.arp.octDir != d.octDir) a.set("octDir", Value(int(x.arp.octDir)));
    if (x.arp.latch) a.set("latch", Value(1));
    if (!x.arp.keySync) a.set("keySync", Value(0));
    if (x.arp.swing) a.set("swing", Value(int(x.arp.swing)));
    if (x.arp.vol != d.vol) a.set("vol", list(x.arp.vol));
    if (x.arp.gate != d.gate) a.set("gates", list(x.arp.gate));
    if (x.arp.ratchet != d.ratchet) a.set("ratchet", list(x.arp.ratchet));

    Value e = Value::object();
    e.set("name", Value(name));
    e.set("patch", std::move(p));
    e.set("arp", std::move(a));
    e.set("level", Value(double(value(v, track, Track::Level)) / 100));
    e.set("gate", Value(double(value(v, track, Track::Gate)) / 100));
    return e;
}

std::string patchName(const PatchEntry& e) {
    const Value* n = e.find("name");
    return n && n->isString() ? n->string() : std::string();
}

void renamePatch(PatchEntry& e, const std::string& name) { e.set("name", Value(name)); }

void setPatchCategory(PatchEntry& e, const std::string& category) {
    if (category.empty()) e.erase("category");
    else e.set("category", Value(category));
}

bool patchFavourite(const PatchEntry& e) {
    const Value* f = e.find("fav");
    return f && f->truthy();
}

void setPatchFavourite(PatchEntry& e, bool on) {
    if (on) e.set("fav", Value(1));
    else e.erase("fav");
}

double patchDate(const PatchEntry& e) {
    const Value* d = e.find("date");
    const double v = d && d->isNumber() ? d->number() : 0;
    return std::isfinite(v) && v > 0 ? v : 0;
}

void setPatchDate(PatchEntry& e, double seconds) {
    if (seconds > 0 && std::isfinite(seconds)) e.set("date", Value(std::floor(seconds)));
    else e.erase("date");
}

// libApply: the defaults below are those of a new track of the prototype (mkCh), for the keys an entry lacks. The
// non-automatable settings start from the track's current ones (fields that a patch does not carry stay).
PatchChange patchChange(const PatchEntry& e, const NonParamState& state, int track) {
    PatchChange c;
    c.track = state.tracks[size_t(track)];
    const Value& p = member(e, "patch");
    const Value& a = member(e, "arp");
    auto set = [&](Track f, double v) {
        const int i = paramIndex(track, f);
        c.params.emplace_back(i, clampToSpec(paramSpec(i), float(v)));
    };
    set(Track::Tone, num(p, "toneEn", 1));
    set(Track::Noise, num(p, "noiseEn", 0));
    set(Track::Voicing, num(p, "mono", 0));
    set(Track::NoisePeriod, num(p, "NP", 8));
    set(Track::VolMode, num(p, "volMode", 0));
    set(Track::Volume, num(p, "vol4", 13));
    set(Track::EnvPeriod, std::round(num(p, "EP", kDefEp) * 32));  // capped at 65535 by its range
    set(Track::EnvShape, num(p, "shape", 8));
    set(Track::Generator, num(p, "effect", 0));
    set(Track::SidRatio, num(p, "sidRatio", 1));
    set(Track::SidVmin, num(p, "sidVmin", 0));
    set(Track::VibDepth, num(p, "vibDepth", 0));
    set(Track::VibRate, num(p, "vibRate", 6));
    set(Track::VibOn, num(p, "vibOn", num(p, "vibDepth", 0) > 0 ? 1 : 0));  // as written above
    set(Track::Attack, num(p, "atk", 0));
    set(Track::Decay, num(p, "dcy", 0));
    set(Track::Sustain, num(p, "sus", 100));
    set(Track::Release, num(p, "rel", 0));
    set(Track::AdsrMode, num(p, "adsrChip", 0));
    set(Track::ArpOn, num(a, "on", 0));
    set(Track::ArpRate, num(a, "rate", 50));
    set(Track::Level, num(e, "level", 0.75) * 100);  // entry.level ?? 0.75
    set(Track::Gate, num(e, "gate", 0.5) * 100);     // entry.gate ?? 0.5

    auto toInt = [](double v, int fallback) { return std::isfinite(v) ? int(std::clamp(std::round(v), 0.0, 255.0)) : fallback; };
    ymengine::TrackPatch& t = c.track.patch;
    t.digidrumSlot = uint8_t(toInt(num(p, "slot", 0), 0));
    const double dmaSlot = num(p, "dmaSlot", -1);
    t.dmaSlot = int16_t(
        std::isfinite(dmaSlot) ? std::clamp(std::round(dmaSlot), -1.0, double(ymengine::kDmaSlotsMax - 1)) : -1);
    // Absent: the default pads (written only when they differ), as dmaSlot beside it (76).
    if (p.find("digiPads")) readList(p, "digiPads", t.digiPads, 0);  // clamped below (sanitize)
    else t.digiPads = ymengine::TrackPatch{}.digiPads;
    t.ornamentOn = num(p, "ornOn", 0) != 0;
    t.ornamentLength = uint8_t(std::max(1, toInt(num(p, "ornLen", 8), 8)));
    t.ornamentLoop = num(p, "ornLoop", 1) != 0;
    t.ornamentRate = uint8_t(std::max(1, toInt(num(p, "ornRate", 1), 1)));
    readList(p, "ornTable", t.ornamentPitch, 0);
    readList(p, "ornNse", t.ornamentNoise, 0);
    readList(p, "ornVol", t.ornamentVolume, 15);
    getSequences(p, t);
    ymengine::TrackArp& r = c.track.arp;
    r.track = num(a, "track", 0) != 0;
    r.land = num(a, "land", 0) != 0;
    r.mode = ymengine::ArpMode(toInt(num(a, "mode", 0), 0));
    r.octaves = uint8_t(std::max(1, toInt(num(a, "oct", 1), 1)));
    if (a.find("table")) {
        readList(a, "table", r.table, 0);  // table of the prototype padded with zeros up to 16
    } else {
        r.table = ymengine::TrackArp{}.table;
    }
    r.length = uint8_t(std::max(1, toInt(num(a, "tlen", 3), 3)));
    // (clamped by sanitize).
    r.octDir = ymengine::ArpOctDir(toInt(num(a, "octDir", 0), 0));
    r.latch = num(a, "latch", 0) != 0;
    r.keySync = num(a, "keySync", 1) != 0;
    r.swing = uint8_t(toInt(num(a, "swing", 0), 0));
    readList(a, "vol", r.vol, 15);
    readList(a, "gates", r.gate, 100);
    readList(a, "ratchet", r.ratchet, 1);
    sanitize(c.track);
    return c;
}

std::optional<std::vector<PatchEntry>> parsePatchLibrary(std::string_view text, std::string* error, bool* newer) {
    const std::optional<Value> v = json::parse(text, error);
    if (!v) return std::nullopt;
    if (newer) *newer = newerStymFile(*v);
    const Value* list = nullptr;
    if (v->isArray()) {
        list = &*v;
    } else if (v->isObject()) {
        const Value* kind = v->find("kind");
        const Value* patches = v->find("patches");
        if (kind && kind->isString() && kind->string() == "patchlib" && patches && patches->isArray()) list = patches;
    }
    if (!list) {
        if (error) *error = "not a patch library";
        return std::nullopt;
    }
    // Entries are kept whole, unknown keys included, so that saving the library writes them back unchanged.
    std::vector<PatchEntry> out;
    for (const Value& e : list->items()) {
        const Value* name = e.isObject() ? e.find("name") : nullptr;
        const Value* patch = e.isObject() ? e.find("patch") : nullptr;
        if (name && name->isString() && patch && patch->isObject()) out.push_back(e);
    }
    return out;
}

std::string dumpPatchLibrary(const std::vector<PatchEntry>& patches) {
    Value list = Value::array();
    for (const PatchEntry& e : patches) list.push(e);
    Value doc = Value::object();
    doc.set("kind", Value("patchlib"));
    doc.set("patches", std::move(list));
    // Keys that STYM2149 adds to the patch of the prototype (sequences, timer waves, buzzer, DMA; vibrato Off;
    // LFO; echo; Digidrums of the pads; FM wave and its scale; articulation; LFO 2, effects and sub-oscillator; the
    // amplitude of the Modulation grid; the buzzer FM and the sync square).
    static constexpr std::array<std::string_view, 49> kStymKeys = {
        "seqPer", "seqNP", "seqMix", "seqGen", "seqFix", "fixNote", "detune", "analog", "hardSync", "link",
        "pitchMatrix", "sidWave", "sidWaveLen", "sidWaveSine", "sidWavePhase", "sidWavePeriod", "sidWidth",
        "sidForm", "buzzSteps", "buzzLen", "envTuned", "envN", "envD", "envFine", "ymPad", "dmaSlot", "vibOn", "lfo",
        "echo", "digiPads", "fmWave", "fmWaveLen", "fmScale", "fmSemi", "glide", "sweep", "sweepMs", "atkNoise",
        "vibDelay", "lfo2", "fx", "subOct", "subVol", "ornRange", "buzzSemis", "syncSquare",
        "timerB", "timerBShape", "timerBCents"};
    const bool ext = std::any_of(patches.begin(), patches.end(), [](const PatchEntry& e) {
        const Value* p = e.isObject() ? e.find("patch") : nullptr;
        return p && p->isObject() &&
               std::any_of(kStymKeys.begin(), kStymKeys.end(), [p](std::string_view k) { return p->find(k); });
    });
    if (ext) markStymFile(doc);
    return json::dump(doc, 1);
}


// ------------------------------------------- Track FX presets and clipboard, Modulation table texts

namespace {
// The keys of each block (ymengine::FxBlock) in the "fx" object.
const std::vector<std::vector<std::string_view>>& fxBlockKeys() {
    static const std::vector<std::vector<std::string_view>> keys = {
        {"filter", "cutoff", "res", "envOct", "envA", "envD", "envS", "envR", "key", "ftMix"},
        {"phaser", "phRate", "phDepth", "phFb", "phMix", "phSync", "phDiv"},
        {"flanger", "flRate", "flDepth", "flFb", "flMix", "flSync", "flDiv"},
        {"tape", "drive", "wow", "tpMix"},
        {"chorus", "chMode", "chRate", "chDepth", "chMix", "chSync", "chDiv"},
        {"reverb", "rvSize", "rvDamp", "rvMix"},
        {"comp", "cpThr", "cpRatio", "cpAtk", "cpRel", "cpMakeup", "cpMix", "cpKey"},
        {"drType", "drDrive", "drTone", "drMix"},
        {"gate", "gtThr", "gtRange", "gtAtk", "gtRel"},
        {"eq", "eqLoHz", "eqLo", "eqMidHz", "eqMid", "eqQ", "eqHiHz", "eqHi"},
        {"crush", "crBits", "crDown", "crMix"},
        {"delay", "dlTime", "dlFb", "dlMix", "dlSync", "dlPing", "dlDiv"},
        {"width", "wdAmount", "wdHaas"},
    };
    return keys;
}
static_assert(ymengine::kFxBlocks == 13);
}  // namespace

std::string fxPresetText(const ymengine::TrackFx& t, int block) {
    const Value all = fxValue(t);
    Value x = Value::object();
    if (block >= 0 && block < ymengine::kFxBlocks) {
        for (const std::string_view k : fxBlockKeys()[size_t(block)])
            if (const Value* v = all.find(k)) x.set(std::string(k), *v);
    } else {
        x = all;
        block = -1;
    }
    x.set("block", Value(block));
    return json::dump(x);
}

int fxPresetBlock(std::string_view text) {
    const std::optional<Value> v = json::parse(text);
    if (!v || !v->isObject()) return -2;
    const Value* b = v->find("block");
    if (!b || !b->isNumber()) return -2;
    const double n = b->number();
    return n >= -1 && n < ymengine::kFxBlocks && n == std::floor(n) ? int(n) : -2;
}

bool applyFxPreset(std::string_view text, ymengine::TrackFx& t) {
    const std::optional<Value> v = json::parse(text);
    if (!v || !v->isObject() || fxPresetBlock(text) < -1) return false;
    Value merged = fxValue(t);
    for (const auto& [k, x] : v->members())
        if (k != "block") merged.set(k, x);
    ymengine::TrackParams tp;
    tp.patch.fx = t;
    readFx(merged, tp.patch.fx);
    tp.patch.fx.echoPlace = t.echoPlace;  // the Echo is not one of the effects
    tp.patch.fx.fx.solo = t.fx.solo;
    sanitize(tp);
    t = tp.patch.fx;
    return true;
}

void copyModTable(const ymengine::TrackPatch& from, ymengine::TrackPatch& to) {
    to.ornamentOn = from.ornamentOn;
    to.ornamentLength = from.ornamentLength;
    to.ornamentLoop = from.ornamentLoop;
    to.ornamentRate = from.ornamentRate;
    to.ornamentPitch = from.ornamentPitch;
    to.ornamentNoise = from.ornamentNoise;
    to.ornamentVolume = from.ornamentVolume;
    to.ornamentRange = from.ornamentRange;
    to.ornamentLoopStart = from.ornamentLoopStart;
    to.ornamentRelease = from.ornamentRelease;
    to.ornamentNoiseLen = from.ornamentNoiseLen;
    to.ornamentNoiseRate = from.ornamentNoiseRate;
    to.ornamentVolLen = from.ornamentVolLen;
    to.ornamentVolRate = from.ornamentVolRate;
    to.rows = from.rows;
}

std::string modTableText(const ymengine::TrackPatch& t, const std::string& name) {
    Value p = Value::object();
    p.set("kind", Value(std::string("stymModTable")));
    p.set("name", Value(name));
    p.set("ornOn", Value(flag(t.ornamentOn)));
    p.set("ornLen", Value(int(t.ornamentLength)));
    p.set("ornLoop", Value(flag(t.ornamentLoop)));
    p.set("ornRate", Value(int(t.ornamentRate)));
    p.set("ornTable", table(t.ornamentPitch, 0));
    p.set("ornNse", table(t.ornamentNoise, 0));
    p.set("ornVol", table(t.ornamentVolume, 15));
    p.set("ornRange", Value(int(t.ornamentRange)));
    for (const auto& [key, v] : std::initializer_list<std::pair<const char*, uint8_t>>{
             {"ornLoopAt", t.ornamentLoopStart}, {"ornRelease", t.ornamentRelease}, {"ornNseLen", t.ornamentNoiseLen},
             {"ornNseRate", t.ornamentNoiseRate}, {"ornVolLen", t.ornamentVolLen}, {"ornVolRate", t.ornamentVolRate}})
        p.set(key, Value(int(v)));
    // The sequence rows (putSequences writes the rest of the sound too: only the rows are kept).
    Value seq = Value::object();
    putSequences(seq, t);
    for (const char* k : {"seqPer", "seqNP", "seqMix", "seqGen", "seqFix", "seqEnv", "seqEpr", "seqTmr", "seqSdp",
                          "seqBfm"})
        if (const Value* v = seq.find(k)) p.set(k, *v);
    return json::dump(p);
}

bool applyModTable(std::string_view text, ymengine::TrackPatch& t, std::string* name) {
    const std::optional<Value> v = json::parse(text);
    if (!v || !v->isObject()) return false;
    const Value* k = v->find("kind");
    if (!k || !k->isString() || k->string() != "stymModTable") return false;
    const Value& p = *v;
    ymengine::TrackParams tp;
    tp.patch = t;
    ymengine::TrackPatch& x = tp.patch;
    auto toInt = [](double d, int fallback) {
        return std::isfinite(d) ? int(std::clamp(std::round(d), 0.0, 255.0)) : fallback;
    };
    x.ornamentOn = num(p, "ornOn", 1) != 0;
    x.ornamentLength = uint8_t(std::max(1, toInt(num(p, "ornLen", 8), 8)));
    x.ornamentLoop = num(p, "ornLoop", 1) != 0;
    x.ornamentRate = uint8_t(std::max(1, toInt(num(p, "ornRate", 1), 1)));
    x.ornamentPitch.fill(0);
    x.ornamentNoise.fill(0);
    x.ornamentVolume.fill(15);
    readList(p, "ornTable", x.ornamentPitch, 0);
    readList(p, "ornNse", x.ornamentNoise, 0);
    readList(p, "ornVol", x.ornamentVolume, 15);
    x.ornamentRange = uint8_t(toInt(num(p, "ornRange", ymengine::kOrnamentRangeStep), ymengine::kOrnamentRangeStep));
    x.ornamentLoopStart = uint8_t(toInt(num(p, "ornLoopAt", 0), 0));
    x.ornamentRelease = uint8_t(toInt(num(p, "ornRelease", 0), 0));
    x.ornamentNoiseLen = uint8_t(toInt(num(p, "ornNseLen", 0), 0));
    x.ornamentNoiseRate = uint8_t(toInt(num(p, "ornNseRate", 0), 0));
    x.ornamentVolLen = uint8_t(toInt(num(p, "ornVolLen", 0), 0));
    x.ornamentVolRate = uint8_t(toInt(num(p, "ornVolRate", 0), 0));
    x.rows = {};
    readList(p, "seqPer", x.rows.period, 0);
    readList(p, "seqNP", x.rows.noise, 0);
    readList(p, "seqMix", x.rows.mix, 0);
    readList(p, "seqGen", x.rows.gen, 0);
    readList(p, "seqFix", x.rows.fix, 0);
    readList(p, "seqEnv", x.rows.env, 0);
    readList(p, "seqEpr", x.rows.envPer, 0);
    readList(p, "seqTmr", x.rows.timer, 0);
    readList(p, "seqSdp", x.rows.sidDepth, 0);
    readList(p, "seqBfm", x.rows.buzzFm, 0);
    sanitize(tp);
    copyModTable(tp.patch, t);
    if (name) {
        const Value* n = p.find("name");
        *name = n && n->isString() ? n->string() : std::string();
    }
    return true;
}

}  // namespace stym::plugin
