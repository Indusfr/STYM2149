// STYM2149 — plugincore: the Replay BIN export
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of ReplayExport.h: the Songs of the project as a .SYR module (ymio::SyrWriter), the parts of the
// STYMREPL routine they need, and the Replay BIN that joins them.
#include "plugincore/ReplayExport.h"

#include <algorithm>
#include <memory>

#include "plugincore/Instruments.h"
#include "plugincore/Mapping.h"
#include "plugincore/SongTime.h"
#include "plugincore/SteMemory.h"
#include "ymio/CpuLoad.h"
#include "ymio/Stymrepl.h"
#include "ymio/Syr.h"

namespace stym::plugin {

namespace {

using ymengine::SeqCmd;

constexpr std::array<SeqCmd, 6> kLmcCmds = {SeqCmd::SteBass,  SeqCmd::SteTreble, SeqCmd::LmcMaster,
                                            SeqCmd::LmcLeft,  SeqCmd::LmcRight,  SeqCmd::LmcMix};

// The Songs' patterns without the commands of the LMC1992 (Microwire off).
void dropLmc(ymengine::SeqData& d) {
    for (auto& pat : d.patterns)
        for (auto& lane : pat.lanes) {
            if (!lane) continue;
            auto l = std::make_shared<ymengine::SeqLane>(*lane);
            for (const SeqCmd k : kLmcCmds) l->cmd[size_t(int(k) - 1)].fill(0);
            lane = std::move(l);
        }
}

}  // namespace

void psgAlone(ymengine::GlobalParams& g, std::vector<ymengine::TrackParams>& tracks, ymengine::SeqData* data, int chip,
              const std::bitset<kTracks>& ownTiming) {
    const ymengine::VoiceMode m = g.mode;
    const int chips = ymengine::chipsOf(m);
    if (chip < 0 || chip >= chips) return;
    const int n = 4 + ymengine::chipDmaTracks(m, g.ste, chip);
    const int first = ymengine::chipFirstTrack(m, g.ste, chip);
    // The new track of each old one (-1: none).
    std::array<int, kTracks> to{};
    to.fill(-1);
    for (int s = 0; s < n && first + s < kTracks; ++s) to[size_t(first + s)] = s;
    std::vector<ymengine::TrackParams> moved(tracks.size());
    for (auto& t : moved) t.mix.enabled = false;
    for (int t = 0; t < int(tracks.size()) && t < kTracks; ++t)
        if (to[size_t(t)] >= 0) moved[size_t(to[size_t(t)])] = tracks[size_t(t)];
    tracks = std::move(moved);
    if (data) {
        for (auto& pat : data->patterns) {
            // S-11: an Sxx that only the other PSGs' tracks hold on a line, carried onto a track kept (one
            // that holds something first, a carrier lane otherwise).
            int carrier = -1;
            for (int t = 0; t < kTracks && carrier < 0; ++t)
                if (to[size_t(t)] >= 0 && pat.lanes[size_t(t)] && !ownTiming.test(size_t(t))) carrier = t;
            for (int t = 0; t < kTracks && carrier < 0; ++t)
                if (to[size_t(t)] >= 0 && !ownTiming.test(size_t(t))) carrier = t;
            std::shared_ptr<ymengine::SeqLane> carried;
            for (int st = 0; carrier >= 0 && st < ymengine::kSeqSteps; ++st) {
                uint16_t c = 0;
                bool kept = false;
                for (int t = 0; t < kTracks && !kept; ++t)
                    if (const auto& l = pat.lanes[size_t(t)]; l)
                        if (const uint16_t v = l->cmdAt(SeqCmd::Speed, st)) {
                            if (to[size_t(t)] >= 0) kept = true;
                            else if (!c) c = v;
                        }
                if (!c || kept) continue;
                if (!carried) {
                    const auto& l = pat.lanes[size_t(carrier)];
                    carried = l ? std::make_shared<ymengine::SeqLane>(*l) : std::make_shared<ymengine::SeqLane>();
                }
                carried->setCmd(st, c);
            }
            if (carried) pat.lanes[size_t(carrier)] = std::move(carried);
            std::array<std::shared_ptr<const ymengine::SeqLane>, kTracks> lanes{};
            for (int t = 0; t < kTracks; ++t)
                if (to[size_t(t)] >= 0) lanes[size_t(to[size_t(t)])] = pat.lanes[size_t(t)];
            pat.lanes = std::move(lanes);
        }
        for (auto& e : data->song) {
            const auto keep = [&](auto& list) {
                std::erase_if(list, [&](const auto& x) { return x.first >= kTracks || to[x.first] < 0; });
                for (auto& x : list) x.first = uint8_t(to[x.first]);
            };
            keep(e.tracks);
            keep(e.volume);
        }
    }
    const bool ste = ymengine::chipIsSte(m, g.ste, chip);
    const bool mix = chip == 0 && ymengine::steMixOf(m, g.ste);
    g.ste = (ste ? 1 : 0) | (mix ? ymengine::kSteMix : 0);
    g.digidrumChannel[0] = g.digidrumChannel[size_t(chip)];
    g.chipGain[0] = g.chipGain[size_t(chip)];
    g.chipGainR[0] = g.chipGainR[size_t(chip)];
    g.mode = ymengine::VoiceMode::Authentic3;
}

ReplayModule replayModule(const ParamValues& values, const NonParamState& source, bool microwire, int psg) {
    ReplayModule out;
    // One pattern per entry in the routine: transpositions and per-track variations baked.
    NonParamState baked = source;
    // A loop that starts again at each Song entry (polymetry): played from the Play by the routine.
    std::vector<std::string> bakeNotes;
    for (int t = 0; t < ymseq::kTracks; ++t)
        if (source.seq.tracks[size_t(t)].restart == int(ymengine::SeqRestart::SongEntry))
            bakeNotes.push_back("Track " + std::to_string(t + 1) +
                                ": its loop starts again at each Song entry here, from the Play in the routine");
    const int left = bakeSongForExport(values, baked, &bakeNotes);
    // The entries that found no free pattern, said as the other losses (review 22/11/2026, R45).
    if (left)
        bakeNotes.push_back("Song entries played without their transposition, track variations, volumes or curves "
                            "(no free pattern): " + std::to_string(left) + ".");
    const NonParamState& extras = baked;
    const ymseq::Project& p = extras.seq;
    std::vector<int> order;
    for (int k = 0; k < p.songCount(); ++k)
        if (!(k == p.songIndex ? p.song : p.songBank[size_t(k)]).empty()) order.push_back(k);
    if (order.empty()) {
        out.error = "The project has no Song to export.";
        return out;
    }
    // The sequences, kept alive while the module is written.
    std::vector<std::unique_ptr<ymengine::SeqData>> data;
    ymio::SyrSource src;
    ymengine::GlobalParams g = toGlobal(values, extras.global);
    g.sequencer = true;
    g.metronome = false;
    // Multi-PSG: PSG `psg` alone, as Authentic 3ch.
    const bool alone = psg >= 0 && ymengine::chipsOf(g.mode) > 1;
    if (alone && psg >= ymengine::chipsOf(g.mode)) {
        out.error = "No such PSG.";
        return out;
    }
    ymengine::GlobalParams gPsg = g;
    if (alone) {
        std::vector<ymengine::TrackParams> none;
        psgAlone(gPsg, none, nullptr, psg);
    }
    // Each Song selected in a copy of the sequencer alone, on the heap (not the whole state on the stack).
    std::bitset<kTracks> ownTiming;  // S-11
    for (int t = 0; t < kTracks; ++t) ownTiming.set(size_t(t), p.ownTiming(t));
    auto x = std::make_unique<ymseq::Project>();
    for (const int k : order) {
        *x = p;
        if (k != p.songIndex) x->selectSong(k);
        auto d = std::make_unique<ymengine::SeqData>();
        fillSequence(*x, *d);
        if (!microwire) dropLmc(*d);
        if (alone) {
            std::vector<ymengine::TrackParams> none;
            ymengine::GlobalParams gk = g;
            psgAlone(gk, none, d.get(), psg, ownTiming);
        }
        src.songs.push_back({d.get(), alone ? gPsg : g});
        data.push_back(std::move(d));
    }
    std::vector<ymengine::TrackParams> tracks(kTracks);  // over 160 KB: on the heap
    for (int t = 0; t < kTracks; ++t) tracks[size_t(t)] = toTrack(values, t, extras.tracks[size_t(t)]);
    if (alone) {
        ymengine::GlobalParams gk = g;
        psgAlone(gk, tracks, nullptr, psg);
    }
    src.tracks = tracks;
    auto bank = std::make_unique<ymengine::InstrumentBank>();
    fillInstruments(extras, *bank);
    src.instruments = bank.get();
    const bool ste = alone ? (gPsg.ste & 1) != 0 : steMachine(values) != 0;
    const SteMemory mem = steMemory(extras, voiceMode(values), ste);
    // The samples by slot, whole (the routine plays Start to End as the slot's playback says); those past the
    // memory of the Atari left out, as the engine does not play them.
    for (size_t k = 0; k < extras.digidrums.size(); ++k) {
        src.drums.push_back(mem.digiMuted[k] ? std::span<const uint8_t>() : std::span<const uint8_t>(extras.digidrums[k]));
        src.drumSlots.push_back(extras.digiSlots[k].play);
    }
    while (!src.drums.empty() && src.drums.back().empty()) src.drums.pop_back(), src.drumSlots.pop_back();
    for (size_t k = 0; k < extras.dmaSamples.size(); ++k)
        src.dma.push_back(mem.dmaMuted[k] ? std::span<const int8_t>() : std::span<const int8_t>(extras.dmaSamples[k]));
    while (!src.dma.empty() && src.dma.back().empty()) src.dma.pop_back();
    src.dmaParams = &extras.dma;
    if (microwire && ste) {
        const int k = alone ? psg : 0;
        src.bassDb = intValue(values, machineParam(k, MachineField::Bass));
        src.trebleDb = intValue(values, machineParam(k, MachineField::Treble));
    }
    ymio::SyrWriteResult w = ymio::writeSyr(src);
    if (w.data.empty()) {
        out.error = w.error.empty() ? "Cannot write the module." : w.error;
        return out;
    }
    out.notes = w.report.lines;
    out.notes.insert(out.notes.end(), bakeNotes.begin(), bakeNotes.end());
    const std::span<const uint8_t> m = w.data;
    const uint16_t flags = ymio::syrU16(m, 4);
    out.needs.drums = (ymio::syrU16(m, 26) & (1u << ymio::kSyrDrumTrack)) != 0;
    out.needs.dma = (flags & 2) != 0;
    out.needs.ymMix = (flags & 8) != 0;
    out.needs.microwire = (flags & 4) != 0;
    out.needs.poly = (flags & (32 | 64)) != 0;  // own lengths or divisions
    out.needs.fx = (flags & 128) != 0;          // RTG, SLD, a sound LFO
    // A sound with a generator (SID, Sync Buzzer, FM Voice...: the byte at +108) moves its channel's timer.
    {
        const size_t ins = ymio::syrU16(m, 12);
        const int count = ins + 2 <= m.size() ? ymio::syrU16(m, ins) : 0;
        for (int i = 0; i < count && !out.needs.timer; ++i) {
            const size_t at = ins + 2 + 2 * size_t(i);
            if (at + 2 > m.size()) break;
            const size_t snd = ymio::syrU16(m, at);
            out.needs.timer = snd + 108 < m.size() && m[snd + 108] != 0;
        }
    }
    out.needs.timer = out.needs.timer || out.needs.drums || out.needs.ymMix;
    out.bytes = std::move(w.data);
    return out;
}

ReplayModule replaySym(const ParamValues& values, const NonParamState& extras, bool microwire, int psg) {
    ReplayModule m;
    const int chips = ymengine::chipsOf(voiceMode(values));
    if (chips < 2) return replayModule(values, extras, microwire);
    const int first = psg >= 0 ? std::min(psg, chips - 1) : 0;
    const int last = psg >= 0 ? first : chips - 1;
    std::vector<std::vector<uint8_t>> modules;
    for (int k = first; k <= last; ++k) {
        ReplayModule mk = replayModule(values, extras, microwire, k);
        if (mk.bytes.empty()) {
            m.error = "PSG " + std::to_string(k + 1) + ": " + mk.error;
            return m;
        }
        for (const std::string& n : mk.notes) m.notes.push_back("PSG " + std::to_string(k + 1) + ": " + n);
        m.needs.drums = m.needs.drums || mk.needs.drums;
        m.needs.dma = m.needs.dma || mk.needs.dma;
        m.needs.ymMix = m.needs.ymMix || mk.needs.ymMix;
        m.needs.microwire = m.needs.microwire || mk.needs.microwire;
        m.needs.timer = m.needs.timer || mk.needs.timer;
        m.needs.poly = m.needs.poly || mk.needs.poly;
        m.needs.fx = m.needs.fx || mk.needs.fx;
        modules.push_back(std::move(mk.bytes));
    }
    m.bytes = ymio::writeSym(modules, chips, first, first);
    return m;
}

ymio::StymreplMode replayMode(const ReplayBinOptions& o) noexcept {
    using M = ymio::StymreplMode;
    const bool dma = o.dma || o.microwire;  // the Microwire is in the STE's modes (MICROWIRE equ DMA)
    if (o.drums) return dma || o.ymMix ? M::Full : M::Drums;
    if (dma) return o.ymMix ? M::Full : M::Dma;
    return o.ymMix ? M::Mix : M::Ym;
}

std::string replayTimersWhy(const ReplayNeeds& needs, uint8_t timers) {
    if (needs.ymMix && !(timers & 1)) return "Sample Mix YM plays on MFP timer A: check it.";
    if (needs.timer && !(timers & 7)) return "The Songs need an MFP timer: check at least one.";
    return {};
}

size_t replayRoutineSize(const ReplayBinOptions& o, std::span<const uint8_t> module) {
    const ymio::StymreplTailorFn tailor = o.tailored ? ymio::stymreplTailor() : nullptr;
    if (tailor && !module.empty()) {
        const std::span<const uint8_t> first = ymio::symModule(module, ymio::isSym(module) ? int(module[6]) : -1);
        const std::vector<uint8_t> code = tailor(module, replayMode(o), o.smc, o.poly || ymio::stymreplPolyFor(first),
                                                 o.fx || ymio::stymreplFxFor(first), nullptr);
        if (!code.empty()) return code.size();
    }
    return ymio::stymrepl(replayMode(o), o.smc, o.poly, o.fx).size();
}

ReplayBinFile exportReplayBin(const ParamValues& values, const NonParamState& extras, ReplayBinOptions o) {
    ReplayBinFile out;
    // Multi-PSG by MIDI: the 'SYM' file of the PSGs.
    const bool multi = ymengine::chipsOf(voiceMode(values)) > 1;
    ReplayModule m = multi ? replaySym(values, extras, o.microwire, o.psg) : replayModule(values, extras, o.microwire);
    if (m.bytes.empty()) {
        out.error = m.error;
        return out;
    }
    o.drums = o.drums || m.needs.drums;
    o.dma = o.dma || m.needs.dma;
    o.ymMix = o.ymMix || m.needs.ymMix;
    o.poly = o.poly || m.needs.poly;
    o.fx = o.fx || m.needs.fx;
    if (const std::string why = replayTimersWhy(m.needs, o.timers); !why.empty()) {
        out.error = why;
        return out;
    }
    o.timers &= 7;  // none: the Songs move no timer (Indus, 16/11/2026 08:57)
    ymio::ReplayBinInfo info;
    info.mode = replayMode(o);
    info.smc = o.smc;
    info.poly = o.poly;
    info.fx = o.fx;
    info.timers = o.timers;
    info.run = o.run;  // 
    info.tailored = o.tailored;  // 
    ymio::ReplaySndhResult r = ymio::replayBin(m.bytes, info);
    if (r.data.empty()) {
        out.error = r.error;
        return out;
    }
    out.bytes = std::move(r.data);
    out.notes = std::move(m.notes);
    const std::span<const uint8_t> first = ymio::symModule(m.bytes, multi ? int(m.bytes[6]) : -1);
    out.songs = ymio::syrU16(first, 8);
    out.hz = ymio::syrU16(first, 6);
    if (o.cpuLoad && out.hz) {  // Song 1 played once, as the model counts its ticks, in VBLs of 50 Hz
        const uint64_t most = uint64_t(ymio::kCpuLoadMaxVbls + 1) * out.hz / 50 + 1;
        const uint64_t ticks = ymio::replaySongTicks(first, 1, most).value_or(0);  // 
        const uint32_t vbls = uint32_t(std::max<uint64_t>(1, (ticks * 50 + out.hz - 1) / out.hz));
        out.load = ymio::replayBinCpuLoad(out.bytes, 1, vbls).lines();
    }
    return out;
}

}  // namespace stym::plugin
