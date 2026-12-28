// STYM2149 — plugincore: project instruments (named track sound, exchange with the Patches library)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Instruments.h: instruments as patches, their renumbering, the bank file and the engine's instrument
// bank.
#include "plugincore/Instruments.h"

#include "plugincore/Mapping.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace stym::plugin {

namespace {

// Values of the parameters of track `t` carried by an instrument.
void putValues(ParamValues& v, int t, const Instrument& ins) {
    const ymengine::TrackPatch& p = ins.patch;
    auto set = [&](Track f, double x) {
        const int i = paramIndex(t, f);
        v[size_t(i)] = clampToSpec(paramSpec(i), float(x));
    };
    set(Track::Tone, p.toneOn ? 1 : 0);
    set(Track::Noise, p.noiseOn ? 1 : 0);
    set(Track::Voicing, p.mono ? 1 : 0);
    set(Track::NoisePeriod, p.noisePeriod);
    set(Track::VolMode, p.envelopeVolume ? 1 : 0);
    set(Track::Volume, p.volume);
    set(Track::EnvPeriod, p.envPeriod);
    set(Track::EnvShape, p.envShape);
    set(Track::Generator, int(p.generator));
    set(Track::SidRatio, p.sidRatio);
    set(Track::SidVmin, p.sidMinVolume);
    set(Track::VibDepth, p.vibratoCents);
    set(Track::VibRate, p.vibratoHz);
    set(Track::VibOn, p.vibratoOn ? 1 : 0);
    set(Track::Attack, p.attackMs);
    set(Track::Decay, p.decayMs);
    set(Track::Sustain, p.sustainPct);
    set(Track::Release, p.releaseMs);
    set(Track::AdsrMode, p.adsrChip ? 1 : 0);
    set(Track::ArpOn, ins.arp.on ? 1 : 0);
    set(Track::ArpRate, ins.arp.rateHz);
    set(Track::Level, ins.level * 100);
    set(Track::Gate, ins.gate * 100);
}

}  // namespace

std::string cleanInstrumentName(std::string_view name) {
    std::string out;
    for (char c : name)
        if (c >= 0x20 && c <= 0x7e) out += c;
    const size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    out = out.substr(a, out.find_last_not_of(' ') - a + 1);
    if (out.size() > kInstrumentNameMax) out.resize(kInstrumentNameMax);
    // The cut may end on a space: trimmed again.
    const size_t b = out.find_last_not_of(' ');
    out.resize(b + 1);
    return out;
}

std::string instrumentLabel(const Instrument& ins, int slot) {
    return ins.name.empty() ? "Instrument " + std::to_string(slot + 1) : ins.name;
}

Instrument captureInstrument(const std::string& name, const ParamValues& values, const NonParamState& state, int track) {
    return instrumentFromEntry(snapPatch(name, values, state, track));
}

Instrument instrumentWithSetting(const Instrument& ins, Track field, float plain) {
    ParamValues v = defaultValues();  // 16 to 64 channels, an STE: every generator kept (instrumentFromEntry)
    v[size_t(paramIndex(Global::Computer))] = 1;
    putValues(v, 0, ins);
    const int i = paramIndex(0, field);
    v[size_t(i)] = clampToSpec(paramSpec(i), plain);
    ymengine::TrackParams base;
    base.patch = ins.patch;
    base.arp = ins.arp;
    const ymengine::TrackParams t = toTrack(v, 0, base);
    Instrument out = ins;
    out.patch = t.patch;
    out.arp = t.arp;
    out.gate = double(value(v, 0, Track::Gate)) / 100;  // the level stays the instrument's
    return out;
}

// The instrument is put on track 0 of a default project and taken with snapPatch, so that its entry is exactly what
// the Patches library writes for a track. Only the track's settings are made, not a whole project state (its 4096
// instruments, 12 MB, made for each instrument of every save: 1.4 ms each; optimisation review 22/11/2026, O8).
PatchEntry instrumentEntry(const Instrument& ins) {
    ParamValues v = defaultValues();
    putValues(v, 0, ins);
    ymengine::TrackParams t;
    t.patch = ins.patch;
    t.arp = ins.arp;
    return snapPatch(ins.name, v, t, 0);
}

// The reverse: the entry loaded on track 0 of a default project (libApply), then read back as engine settings
// (toTrack), in a mode and machine where every generator is allowed.
Instrument instrumentFromEntry(const PatchEntry& e) {
    static const NonParamState kFresh;  // new tracks (mkCh)
    const PatchChange c = patchChange(e, kFresh, 0);
    ParamValues v = defaultValues();  // 16 to 64 channels: the generator stays the entry's
    for (const auto& [i, x] : c.params) v[size_t(i)] = x;
    v[size_t(paramIndex(Global::Computer))] = 1;  // STE machine: the DMA type stays too
    const ymengine::TrackParams t = toTrack(v, 0, c.track);
    Instrument ins;
    ins.used = true;
    ins.name = cleanInstrumentName(patchName(e));
    ins.patch = t.patch;
    ins.arp = t.arp;
    ins.level = double(value(v, 0, Track::Level)) / 100;
    ins.gate = double(value(v, 0, Track::Gate)) / 100;
    return ins;
}

PatchChange instrumentChange(const Instrument& ins, const NonParamState& state, int track) {
    return patchChange(instrumentEntry(ins), state, track);
}

void fillInstruments(const NonParamState& state, ymengine::InstrumentBank& out) {
    for (int k = 0; k < kInstruments; ++k) {
        const Instrument& src = state.instruments[size_t(k)];
        ymengine::Instrument& dst = out[size_t(k)];
        dst.used = src.used;
        dst.patch = src.patch;
        dst.arp = src.arp;
    }
}

// ------------------------------------------------------------------------------------- bank tools

std::vector<int> instrumentUse(const NonParamState& state) {
    std::vector<int> use(size_t(kInstruments), 0);
    for (const ymseq::Pattern& p : state.seq.patterns)
        for (const ymseq::LanePtr& l : p.lanes) {
            if (!l) continue;
            for (const uint16_t n : l->ins)
                if (n > 0 && n <= kInstruments) ++use[size_t(n - 1)];
        }
    // The instrument chained at the end of a table in Hold (TrackPatch::link) is played too: by a used instrument
    // (not by itself) or a track's sound (review 22/11/2026, R7). Only an instrument that is played chains one: from
    // the steps and the tracks' sounds, link after link, so that "Remove unused" takes a whole unused chain at once
    // (non-regression 23/11/2026, N8).
    std::vector<int> todo;
    for (int k = 0; k < kInstruments; ++k)
        if (use[size_t(k)] > 0) todo.push_back(k + 1);
    auto chained = [&](uint16_t n, int self) {
        if (n == 0 || n > kInstruments || int(n) == self) return;
        if (use[size_t(n - 1)]++ == 0) todo.push_back(n);  // newly played: its own link next
    };
    for (const ymengine::TrackParams& t : state.tracks) chained(t.patch.link, 0);
    while (!todo.empty()) {
        const int k = todo.back();
        todo.pop_back();
        const auto& x = state.instruments[size_t(k - 1)];
        if (x.used) chained(x.patch.link, k);
    }
    return use;
}

void remapInstruments(NonParamState& state, const std::vector<uint16_t>& map) {
    auto to = [&map](uint16_t n) { return n > 0 && n < map.size() ? map[n] : n; };
    for (ymseq::Pattern& p : state.seq.patterns)
        for (int t = 0; t < int(p.lanes.size()); ++t) {
            const ymseq::LanePtr& l = p.lanes[size_t(t)];
            if (!l || std::none_of(l->ins.begin(), l->ins.end(), [&](uint16_t n) { return to(n) != n; })) continue;
            ymseq::Lane& e = p.edit(t);  // copied only when a number changes
            for (uint16_t& n : e.ins) n = to(n);
        }
    for (uint16_t& n : state.trackInstruments) n = to(n);
    // The chained instruments (TrackPatch::link) follow too (review 22/11/2026, R7).
    // Written only where a number changes: a write copies the shared instruments (HeapArray).
    const auto& bank = std::as_const(state.instruments);
    for (int k = 0; k < kInstruments; ++k)
        if (const uint16_t n = bank[size_t(k)].patch.link; to(n) != n) state.instruments[size_t(k)].patch.link = to(n);
    for (ymengine::TrackParams& t : state.tracks) t.patch.link = to(t.patch.link);
    state.audition.patch.link = to(state.audition.patch.link);
}

bool compactInstruments(NonParamState& state) {
    std::vector<uint16_t> map(size_t(kInstruments) + 1, 0);
    std::vector<Instrument> kept;
    bool moved = false;
    for (int k = 0; k < kInstruments; ++k) {
        if (!state.instruments[size_t(k)].used) continue;
        kept.push_back(state.instruments[size_t(k)]);
        map[size_t(k + 1)] = uint16_t(kept.size());
        moved = moved || int(kept.size()) != k + 1;
    }
    if (!moved) return false;
    for (int k = 0; k < kInstruments; ++k)
        state.instruments[size_t(k)] = size_t(k) < kept.size() ? std::move(kept[size_t(k)]) : Instrument{};
    remapInstruments(state, map);
    return true;
}

void swapInstruments(NonParamState& state, int a, int b) {
    if (a == b || a < 0 || b < 0 || a >= kInstruments || b >= kInstruments) return;
    std::swap(state.instruments[size_t(a)], state.instruments[size_t(b)]);
    std::vector<uint16_t> map(size_t(std::max(a, b)) + 2);
    for (size_t n = 0; n < map.size(); ++n) map[n] = uint16_t(n);
    map[size_t(a + 1)] = uint16_t(b + 1);
    map[size_t(b + 1)] = uint16_t(a + 1);
    remapInstruments(state, map);
}

std::string dumpInstrumentBank(const NonParamState& state) {
    std::vector<PatchEntry> entries;
    for (int k = 0; k < kInstruments; ++k) {
        const Instrument& ins = state.instruments[size_t(k)];
        if (!ins.used) continue;
        Instrument named = ins;
        named.name = instrumentLabel(ins, k);
        PatchEntry e = instrumentEntry(named);
        e.set("slot", json::Value(k + 1));
        entries.push_back(std::move(e));
    }
    return dumpPatchLibrary(entries);
}

std::optional<std::vector<std::pair<int, Instrument>>> parseInstrumentBank(std::string_view text, bool* newer) {
    const auto lib = parsePatchLibrary(text, nullptr, newer);
    if (!lib) return std::nullopt;
    std::vector<std::pair<int, Instrument>> out;
    for (const PatchEntry& e : *lib) {
        int slot = -1;
        if (const json::Value* v = e.find("slot")) {
            const double n = v->number(0);
            if (n >= 1 && n <= kInstruments && n == std::floor(n)) slot = int(n) - 1;
        }
        out.emplace_back(slot, instrumentFromEntry(e));
    }
    return out;
}

}  // namespace stym::plugin
