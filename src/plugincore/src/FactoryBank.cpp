// STYM2149 — plugincore: factory sounds, program list and random sound
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of FactoryPatches.h: the factory sounds read from the Assets folder and parsed once, the
// host's program list, the check of what the Authentic modes play, and the random sound.
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string>

#include "plugincore/FactoryPatches.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "stymassets/Assets.h"

namespace stym::plugin {

using json::Value;

const std::vector<PatchEntry>& factoryPatches() {
    static const std::vector<PatchEntry> all = [] {
        std::vector<PatchEntry> out;
        // One JSON object a line; a line that does not parse is left out.
        std::istringstream in(assets::text("factory/factory-sounds.jsonl"));
        for (std::string line; std::getline(in, line);)
            if (auto v = json::parse(line); v && v->isObject()) out.push_back(std::move(*v));
        return out;
    }();
    return all;
}

std::string patchCategory(const PatchEntry& e) {
    const Value* c = e.isObject() ? e.find("category") : nullptr;
    return c && c->isString() ? c->string() : std::string();
}

std::vector<std::string> factoryCategories() {
    std::vector<std::string> out;
    for (const PatchEntry& e : factoryPatches()) {
        const std::string c = patchCategory(e);
        if (std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
    }
    return out;
}

bool authenticPatch(const PatchEntry& e) {
    static const auto blank = std::make_unique<const NonParamState>();  // on the heap (over 100 KB)
    const PatchChange c = patchChange(e, *blank, 0);
    const ymengine::TrackPatch& t = c.track.patch;
    bool mono = false;
    for (const auto& [i, v] : c.params)
        if (i == paramIndex(0, Track::Voicing)) mono = v >= 0.5f;
    auto studioLfo = [](const ymengine::TrackLfo& l) { return l.on && ymengine::lfoTargetStudio(l.target); };
    return !t.fx.fx.any() && t.subOct == 0 && !studioLfo(t.lfo) && !studioLfo(t.lfo2) &&
           !(mono && t.glideMs != ymengine::kGlideMsDefault);
}

bool factoryAuthentic(size_t k) {
    static const std::vector<bool> all = [] {
        std::vector<bool> out;
        for (const PatchEntry& e : factoryPatches()) out.push_back(authenticPatch(e));
        return out;
    }();
    return k < all.size() && all[k];
}

int programCount() { return 1 + int(factoryPatches().size()); }

std::string programName(int program) {
    if (program == 0) return "Init";
    if (program < 0 || program >= programCount()) return {};
    const PatchEntry& e = factoryPatches()[size_t(program - 1)];
    const std::string c = patchCategory(e);
    return c.empty() ? patchName(e) : c + " - " + patchName(e);
}

PatchEntry programEntry(int program) {
    if (program >= 1 && program < programCount()) return factoryPatches()[size_t(program - 1)];
    Value e = Value::object();
    e.set("name", Value("Init"));
    e.set("patch", Value::object());
    return e;
}

namespace {

// splitmix64: a small generator whose draws only depend on the seed (the same seed, the same sound).
struct Draw {
    uint64_t s;
    uint64_t next() noexcept {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    int in(int lo, int hi) noexcept { return lo + int(next() % uint64_t(hi - lo + 1)); }  // lo to hi, both included
    bool chance(int percent) noexcept { return in(1, 100) <= percent; }
    template <class T, size_t N>
    T pick(const std::array<T, N>& a) noexcept {
        return a[size_t(in(0, int(N) - 1))];
    }
};

Value ints(std::initializer_list<int> xs) {
    Value a = Value::array();
    for (int x : xs) a.push(Value(x));
    return a;
}

}  // namespace

PatchEntry randomPatch(uint64_t seed) {
    Draw d{seed};
    Value p = Value::object();
    // Generator: Chip Voice twice as often as the others.
    constexpr std::array<int, 5> kGens = {0, 0, 1, 3, 6};
    const int gen = d.pick(kGens);
    p.set("effect", Value(gen));
    p.set("vol4", Value(d.in(11, 15)));
    if (gen == 0) {  // Chip Voice: tone, tone + noise, sometimes the hardware envelope as its volume
        const bool noise = d.chance(20);
        p.set("noiseEn", Value(noise ? 1 : 0));
        p.set("NP", Value(d.in(1, 12)));
        if (d.chance(15)) {
            p.set("volMode", Value(1));
            constexpr std::array<int, 4> kShapes = {8, 10, 12, 14};
            p.set("shape", Value(d.pick(kShapes)));
            p.set("EP", Value(d.in(20, 400)));
        }
    } else if (gen == 1) {  // SID Voice: the prototype's square, or a pulse of the Square form
        if (d.chance(50)) {
            p.set("toneEn", Value(0));
            p.set("sidForm", Value(1));
            p.set("sidWaveLen", Value(8));
            p.set("sidWidth", Value(d.in(1, 4)));
        } else {
            constexpr std::array<double, 5> kRatios = {0.5, 1, 1.01, 2, 0.99};
            p.set("sidRatio", Value(d.pick(kRatios)));
            p.set("sidVmin", Value(d.in(0, 9)));
        }
    } else if (gen == 3) {  // Sync Buzzer, tuned to the note
        p.set("envTuned", Value(1));
        constexpr std::array<int, 4> kShapes = {8, 10, 12, 14};
        p.set("shape", Value(d.pick(kShapes)));
        constexpr std::array<std::array<int, 2>, 4> kRatios = {{{1, 1}, {1, 2}, {2, 1}, {3, 2}}};
        const auto r = d.pick(kRatios);
        p.set("envN", Value(r[0]));
        p.set("envD", Value(r[1]));
    } else {  // FM Voice: two or four steps of ratios
        constexpr std::array<std::array<int, 4>, 5> kWaves = {
            {{1, 3, 1, 3}, {0, 1, 0, 1}, {1, 5, 1, 5}, {1, 2, 3, 4}, {1, 6, 1, 6}}};
        const auto w = d.pick(kWaves);
        Value wave = Value::array();
        for (int k = 0; k < 16; ++k) wave.push(Value(w[size_t(k % 4)]));
        p.set("fmWave", std::move(wave));
        p.set("fmWaveLen", Value(d.chance(50) ? 2 : 4));
    }
    // ADSR: a plucked sound, a held one or a pad.
    const int kind = d.in(0, 2);
    p.set("atk", Value(kind == 2 ? d.in(200, 900) : d.in(0, 20)));
    p.set("dcy", Value(d.in(50, 800)));
    p.set("sus", Value(kind == 0 ? d.in(0, 30) : d.in(50, 100)));
    p.set("rel", Value(d.in(30, kind == 2 ? 1500 : 300)));
    p.set("adsrChip", Value(d.chance(30) ? 1 : 0));
    if (d.chance(45)) {
        p.set("vibOn", Value(1));
        p.set("vibDepth", Value(d.in(8, 35)));
        p.set("vibRate", Value(double(d.in(8, 14)) / 2));
        p.set("vibDelay", Value(d.in(0, 4) * 100));
    }
    // A chord played by the table (one note per replay tick), now and then.
    if (d.chance(20)) {
        constexpr std::array<std::array<int, 3>, 5> kChords = {{{0, 4, 7}, {0, 3, 7}, {0, 7, 12}, {0, 5, 7}, {0, 12, 0}}};
        const auto c = d.pick(kChords);
        p.set("ornOn", Value(1));
        p.set("ornLen", Value(c[2] == 0 && c[1] == 12 ? 2 : 3));
        p.set("ornLoop", Value(1));
        p.set("ornRate", Value(d.in(1, 2)));
        p.set("ornTable", ints({c[0], c[1], c[2]}));
    }
    // Articulation and echo.
    if (d.chance(20)) {
        p.set("sweep", Value(d.chance(70) ? d.in(2, 24) : -d.in(2, 12)));
        p.set("sweepMs", Value(d.in(20, 300)));
    }
    if (gen != 3 && d.chance(20)) p.set("atkNoise", Value(d.in(1, 3)));
    if (d.chance(15)) {
        Value x = Value::object();
        x.set("on", Value(1));
        x.set("div", Value(d.in(2, 6)));
        x.set("repeats", Value(d.in(2, 4)));
        x.set("drop", Value(d.in(2, 5)));
        x.set("to", Value(-1));
        p.set("echo", std::move(x));
    }
    Value e = Value::object();
    e.set("name", Value("Random"));
    e.set("patch", std::move(p));
    return e;
}

}  // namespace stym::plugin
