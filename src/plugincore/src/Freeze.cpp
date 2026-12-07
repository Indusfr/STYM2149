// STYM2149 — plugincore: a track frozen into a DMA sample
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "plugincore/Freeze.h"

#include <algorithm>
#include <cmath>

#include "plugincore/Mapping.h"
#include "ymengine/Dma.h"

namespace stym::plugin {

FreezePlan planFreeze(const ParamValues& v, const NonParamState& s, int track) {
    FreezePlan p;
    auto refuse = [&](const char* why) {
        p.error = why;
        return p;
    };
    if (track < 0 || track >= kTracks) return refuse("No track to freeze.");
    const ymengine::VoiceMode mode = voiceMode(v);
    const ymseq::Pattern& pat = s.seq.cur();
    if (!pat.lane(track).hasNotes(pat.steps)) return refuse("The track plays no note in this pattern.");
    const bool studio = ymengine::studioMode(mode);
    const int ste = steMachine(v);
    if (!studio && dmaTrack(mode, ste, track)) return refuse("The track already plays DMA samples.");
    if (studio && ymengine::Generator(int(v[size_t(paramIndex(track, Track::Generator))])) == ymengine::Generator::Dma)
        return refuse("The track already plays DMA samples.");
    if (!studio && !ste) return refuse("Freezing needs an STE (Computer STE): its DMA plays the sample.");
    const int tracks = trackCount(v);
    for (int t = 0; t < tracks && p.target < 0; ++t) {
        if (t == track || !pat.lane(t).empty()) continue;
        if (studio ? v[size_t(paramIndex(t, Track::On))] == 0.0f : dmaTrack(mode, ste, t)) p.target = t;
    }
    if (p.target < 0)
        return refuse(studio ? "No track is off and empty in this pattern." : "No DMA track is empty in this pattern.");
    p.switchOn = studio;
    for (int k = 0; k < ymengine::kDmaSlotsMax && p.slot < 0; ++k)
        if (s.dmaSamples[size_t(k)].empty() && s.dmaNames[size_t(k)].empty()) p.slot = k;
    if (p.slot < 0) return refuse("No DMA slot is free.");
    int last = -1;
    for (int k = 0; k < int(s.instruments.size()); ++k)
        if (s.instruments[size_t(k)].used) last = k;
    if (last + 1 >= int(s.instruments.size())) return refuse("No instrument is free.");
    p.instrument = last + 1;
    return p;
}

std::vector<int8_t> freezeBytes(const TrackRender& r, bool& stereo) {
    const size_t n = std::min(r.left.size(), r.right.size());
    float peak = 0;
    stereo = false;
    for (size_t i = 0; i < n; ++i) {
        peak = std::max({peak, std::abs(r.left[i]), std::abs(r.right[i])});
        if (std::abs(r.left[i] - r.right[i]) > 1e-4f) stereo = true;
    }
    const float g = peak > 0 ? 127.0f / peak : 0.0f;
    auto q = [g](float x) { return int8_t(std::clamp(std::lround(x * g), -128L, 127L)); };
    std::vector<int8_t> out;
    out.reserve(stereo ? 2 * n : n);
    for (size_t i = 0; i < n; ++i) {
        if (stereo) {
            out.push_back(q(r.left[i]));
            out.push_back(q(r.right[i]));
        } else
            out.push_back(q(0.5f * (r.left[i] + r.right[i])));
    }
    return out;
}

void applyFreeze(const FreezePlan& p, int track, const TrackRender& r, NonParamState& s) {
    bool stereo = false;
    std::vector<int8_t> bytes = freezeBytes(r, stereo);
    const size_t slot = size_t(p.slot);
    ymengine::DmaSlot d;
    d.rate = uint8_t(kFreezeRate);
    d.stereo = stereo;
    d.root = 60;
    d.loop = false;
    s.dma.slots[slot] = d;
    s.dmaSamples[slot] = std::move(bytes);
    const std::string& name = s.trackNames[size_t(track)];
    s.dmaNames[slot] = (name.empty() ? "Freeze " + std::to_string(track + 1) : "Freeze " + name).substr(0, 16);
    Instrument& ins = s.instruments[size_t(p.instrument)];
    ins = Instrument{};
    ins.used = true;
    ins.name = s.dmaNames[slot];
    ins.patch.generator = ymengine::Generator::Dma;
    ins.patch.dmaSlot = int16_t(p.slot);
    ymseq::Pattern& pat = s.seq.cur();
    ymseq::Lane& l = pat.edit(p.target);
    l.pat[0] = 0;  // C
    l.oct[0] = int8_t(ymseq::octaveCode(4, s.seq.tracks[size_t(p.target)].octave));
    l.ins[0] = uint16_t(p.instrument + 1);
    for (int st = 0; st < pat.steps; ++st) l.tie[size_t(st)] = 1;  // HLD from the note to the last step
}

}  // namespace stym::plugin
