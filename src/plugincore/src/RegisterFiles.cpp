// STYM2149 — plugincore: files of the register exports (STYM2149_SPEC.md §8)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of RegisterFiles.h: captured frames or a recorder take written as VBL source, YM3, YM6 (LHA), SNDH or
// SC68 by the ymio writers, with the notes for the end-of-export alert.
#include "plugincore/RegisterFiles.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <span>

#include "plugincore/Mapping.h"
#include "plugincore/RegisterExport.h"
#include "plugincore/SteMemory.h"
#include "ymio/CpuLoad.h"
#include "ymio/Sc68.h"
#include "ymio/SndhWriter.h"
#include "ymio/YmWriter.h"

namespace stym::plugin {

namespace {

using ymengine::DmaFrame;
using ymengine::Generator;
using ymengine::RegisterFrame;

// Chip clock of the ST, which the formats without a clock field assume.
constexpr ymcore::MasterClock kAtariClock{2'000'000, 1};

std::string count(uint32_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string mhz(const ymcore::MasterClock& c) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g MHz", c.hz() / 1e6);
    for (char* p = buf; *p; ++p)  // a point whatever the locale of the host
        if (*p == ',') *p = '.';
    return buf;
}

// Clocks are fractions num / den: compared by cross-multiplication.
bool sameClock(const ymcore::MasterClock& a, const ymcore::MasterClock& b) {
    return uint64_t(a.num) * b.den == uint64_t(b.num) * a.den;
}

// Voice frames that use a timer effect (SID, Sync Buzzer, Digidrum): VBL and YM3 cannot carry them, so they are
// frozen there.
uint32_t timerFrames(std::span<const RegisterFrame> frames) {
    uint32_t n = 0;
    for (const RegisterFrame& f : frames)
        for (const RegisterFrame::Effect& e : f.fx)
            n += e.on && (e.gen == Generator::Sid || e.gen == Generator::SyncBuzzer || e.gen == Generator::Digidrum);
    return n;
}

// Voice frames of the FM Voice: only the SNDH plays its steps; the YM formats keep the note's period, which the
// frame holds.
uint32_t fmFrames(std::span<const RegisterFrame> frames) {
    uint32_t n = 0;
    for (const RegisterFrame& f : frames)
        for (const RegisterFrame::Effect& e : f.fx) n += e.on && e.gen == Generator::Fm;
    return n;
}

uint32_t dmaFrames(std::span<const DmaFrame> dma) {
    uint32_t n = 0;
    for (const DmaFrame& d : dma) n += d.on;
    return n;
}

// Slots up to the last sample of the project.
template <class Samples>
size_t usedSlots(const Samples& all) {
    size_t n = 0;
    for (size_t k = 0; k < all.size(); ++k)
        if (!all[k].empty()) n = k + 1;
    return n;
}

// The part of each Digidrum that the engine plays, Start to End: a player plays its sample from the beginning.
// Those that do not fit in the memory of the Atari are left out (empty), the engine not playing them.
std::vector<std::span<const uint8_t>> digidrums(const NonParamState& x, const SteMemory& mem) {
    std::vector<std::span<const uint8_t>> out(usedSlots(x.digidrums));
    for (size_t k = 0; k < out.size(); ++k) {
        if (mem.digiMuted[k]) continue;
        const std::span<const uint8_t> all = x.digidrums[k];
        const ymengine::DigidrumSlot& p = x.digiSlots[k].play;
        const ymengine::SampleSpan part = ymengine::sampleSpan(p.start, p.end, uint32_t(all.size()));
        out[k] = all.subspan(part.start, part.size());
    }
    return out;
}

// The frames to write, from a Song capture or from a recorder take.
struct Source {
    std::span<const RegisterFrame> frames;
    std::span<const DmaFrame> dma;
    // SNDH of several Songs: the other Songs, after `frames` (the first Song); names of the subsongs.
    std::vector<std::pair<std::span<const RegisterFrame>, std::span<const DmaFrame>>> more;
    std::vector<std::string> names;
    std::vector<bool> loops;  // each Song with a restart point (FRMS 0)
    uint32_t frameHz = 50;
    ymcore::MasterClock clock = kAtariClock;
    bool ste = false;
    bool take = false;
};

// Writes one format, and lists for the alert what the file does not render like the engine.
RegisterFile write(RegisterFormat format, const Source& s, const ParamValues& values, const NonParamState& x,
                   const RegisterFileOptions& o) {
    RegisterFile out;
    out.frames = uint32_t(s.frames.size());
    out.frameHz = s.frameHz;
    if (s.frames.empty()) {
        out.error = "Nothing to export: no frames.";
        return out;
    }
    // An Atari clock: 2 MHz, as the files assume, or that of an Atari ST or STE, which play them so.
    const bool atari = sameClock(s.clock, kAtariClock) || sameClock(s.clock, ymcore::clocks::kAtariStfPal) ||
                       sameClock(s.clock, ymcore::clocks::kAtariSte);
    const uint32_t frozen = timerFrames(s.frames), fm = fmFrames(s.frames), dma = dmaFrames(s.dma);
    const SteMemory mem = steMemory(x, voiceMode(values), steMachine(values));
    // The SC68 holds the SNDH: what one plays, the other plays.
    const bool sndh = format == RegisterFormat::Sndh || format == RegisterFormat::Sc68;
    if (!sndh && dma)
        out.notes.push_back("DMA sound of the STE is not in this format: " + count(dma, "frame", "frames") + ".");
    if (!sndh) {  // only the SNDH sends them to the LMC1992
        const auto tone = std::count_if(s.frames.begin(), s.frames.end(),
                                        [](const RegisterFrame& f) { return f.bass != 0 || f.treble != 0; });
        if (tone) out.notes.push_back("STE bass and treble are not in this format: " + count(uint32_t(tone), "frame", "frames") + ".");
        const auto lmc = std::count_if(s.frames.begin(), s.frames.end(),
                                       [](const RegisterFrame& f) { return !f.lmcDefault(); });
        if (lmc)
            out.notes.push_back("STE volumes and mix (LMC1992) are not in this format: " +
                                count(uint32_t(lmc), "frame", "frames") + ".");
    }
    if (!sndh && fm)
        out.notes.push_back("FM Voice frames played as the note alone: " + std::to_string(fm) + ".");
    if (s.take && s.ste && sndh)
        out.notes.push_back("The Recorder keeps no DMA sound: the SNDH has none.");
    switch (format) {
    case RegisterFormat::Vbl: {
        ymio::VblInfo info;
        info.frameHz = s.frameHz;
        if (s.take) {
            info.label = "recorder take";
            info.bpm = 0;
        } else {
            info.label = "song: " + count(uint32_t(x.seq.song.entries.size()), "entry", "entries");
            info.bpm = double(value(values, Global::FreeTempo));
        }
        const std::string text = ymio::vblSource(s.frames, info);
        out.bytes.assign(text.begin(), text.end());
        if (frozen) out.notes.push_back("Timer effects frozen: " + count(frozen, "voice frame", "voice frames") + ".");
        if (!atari) out.notes.push_back("Periods are for the " + mhz(s.clock) + " chip clock, not an Atari ST or STE.");
        break;
    }
    case RegisterFormat::Ym3: {
        out.bytes = ymio::ym3File(s.frames);
        if (frozen) out.notes.push_back("Timer effects frozen: " + count(frozen, "voice frame", "voice frames") + ".");
        if (!atari) out.notes.push_back("YM3 has no clock: players assume 2 MHz, not " + mhz(s.clock) + ".");
        if (s.frameHz != 50)
            out.notes.push_back("YM3 has no replay rate: players assume 50 Hz, not " + std::to_string(s.frameHz) + " Hz.");
        break;
    }
    case RegisterFormat::Ym6: {
        ymio::Ym6Info info;
        info.frameHz = s.frameHz;
        info.clock = s.clock;
        info.title = s.take ? "STYM2149 take" : "STYM2149 song";  // "PRISM song" of sndhBlob
        info.comment = "Made with STYM2149";
        if (!s.take) {  // the project's headers
            if (!x.tags.title.empty()) info.title = x.tags.title;
            info.author = x.tags.composer;
        }
        info.digidrums = digidrums(x, mem);
        ymio::Ym6Report rep;
        const std::vector<uint8_t> ym6 = ymio::ym6File(s.frames, info, &rep);
        out.bytes = ymio::packLzh(o.name.empty() ? registerFileName(format, s.take) : o.name, ym6, o.dosTime);
        if (rep.droppedEffects)
            out.notes.push_back("Timer effects frozen (two per frame at most): " +
                                count(rep.droppedEffects, "voice frame", "voice frames") + ".");
        if (rep.frozenDrums)
            out.notes.push_back("Digidrums a YM player cannot resume: " +
                                count(rep.frozenDrums, "voice frame", "voice frames") + ".");
        break;
    }
    case RegisterFormat::Sndh:
    case RegisterFormat::Sc68: {
        ymio::SndhWriteInfo info;
        info.frameHz = s.frameHz;
        info.clock = s.clock;
        info.ste = s.ste && !s.take;  // a take has no DMA sound to play
        info.microwire = s.ste;       // the bass and treble of a take too
        info.title = s.take ? "STYM2149 take" : "STYM2149 song";  // "PRISM song" of sndhBlob
        if (!s.take) {  // the project's headers
            const TuneTags& g = x.tags;
            if (!g.title.empty()) info.title = g.title;
            info.composer = g.composer;
            info.ripper = g.ripper;
            info.year = g.year;
            info.converter = g.converter;
            info.defaultSubsong = g.defaultSubsong;
        }
        info.digidrums = digidrums(x, mem);
        info.dma.resize(usedSlots(x.dmaSamples));
        for (size_t k = 0; k < info.dma.size(); ++k) {
            // The bytes up to End: the capture gives the first frame read, Start included. Those that do not
            // fit in the memory of the STE are left out.
            const ymengine::DmaSlot& d = x.dma.slots[k];
            if (mem.dmaMuted[k]) {
                info.dma[k] = {{}, d.rate, d.stereo, d.loop};
                continue;
            }
            const std::span<const int8_t> all = x.dmaSamples[k];
            const size_t ch = d.stereo ? 2 : 1;
            const ymengine::SampleSpan part = ymengine::sampleSpan(d.start, d.end, uint32_t(all.size() / ch));
            info.dma[k] = {all.first(part.end * ch), d.rate, d.stereo, d.loop};
        }
        std::vector<ymio::SndhSubsong> subs = {{s.frames, s.dma}};
        for (const auto& [f, d] : s.more) subs.push_back({f, d});
        for (size_t k = 0; k < subs.size() && k < s.loops.size(); ++k) subs[k].loops = s.loops[k];
        info.names = s.names;
        ymio::SndhWriteResult w = ymio::sndhFile(subs, info);
        if (!w.error.empty()) {  // no file: the notes would have nothing to describe
            out.error = w.error;
            out.notes.clear();
            return out;
        }
        out.bytes = std::move(w.data);
        out.flags = w.flags;
        if (o.cpuLoad) {  // Song 1 of the SNDH (the SC68 holds the same one), its frames as VBLs of 50 Hz
            const uint32_t vbls = uint32_t((uint64_t(s.frames.size()) * 50 + s.frameHz - 1) / std::max(1u, s.frameHz));
            out.load = ymio::sndhCpuLoad(out.bytes, 1, std::max(1u, vbls)).lines();
        }
        if (format == RegisterFormat::Sc68) {
            ymio::Sc68WriteInfo sc;
            sc.title = info.title;
            sc.composer = info.composer;
            if (!s.take) sc.author = x.tags.author;  // SCAN
            sc.frameHz = info.frameHz;
            sc.ste = info.ste;
            sc.names = info.names;
            sc.year = info.year;
            sc.ripper = info.ripper;
            sc.converter = info.converter;
            sc.defaultSubsong = info.defaultSubsong;
            for (const ymio::SndhSubsong& sub : subs) sc.loops.push_back(sub.loops);
            for (const ymio::SndhSubsong& sub : subs) sc.frames.push_back(uint32_t(sub.frames.size()));
            if (subs.size() > size_t(ymio::kSc68MaxTracks))
                out.notes.push_back("SC68 holds 63 tracks at most: " + std::to_string(subs.size() - size_t(ymio::kSc68MaxTracks)) +
                                    " Songs left out.");
            out.bytes = ymio::sc68File(out.bytes, sc);
            for (size_t i = 0; i < sc.frames.size() && i < size_t(ymio::kSc68MaxTracks); ++i)
                out.seconds68.push_back(ymio::sc68Seconds(sc.frames[i], sc.frameHz));
        }
        const ymio::SndhReport& r = w.report;
        if (r.clampedPeriods)
            out.notes.push_back("Periods rescaled to 2 MHz and clamped: " + std::to_string(r.clampedPeriods) + ".");
        if (r.droppedEffects)
            out.notes.push_back("Timer effects without sample or timer: " +
                                count(r.droppedEffects, "voice frame", "voice frames") + ".");
        if (r.heldDrums)
            out.notes.push_back("Digidrum loops end with their sample: " +
                                count(r.heldDrums, "voice frame", "voice frames") + ".");
        if (r.dmaOverlap)
            out.notes.push_back("Overlapping DMA notes (one channel, the latest plays): " +
                                count(r.dmaOverlap, "frame", "frames") + ".");
        if (r.dmaChanges)
            out.notes.push_back("DMA pitch or volume kept from the attack: " + count(r.dmaChanges, "frame", "frames") +
                                ".");
        if (r.dmaDropped)
            out.notes.push_back("DMA notes not played (empty slot): " + count(r.dmaDropped, "frame", "frames") + ".");
        if (r.toneDropped)
            out.notes.push_back("STE bass, treble, volumes and mix left out: " + count(r.toneDropped, "frame", "frames") + ".");
        if (r.dmaTruncated)
            out.notes.push_back("DMA samples cut at 512 KB: " + std::to_string(r.dmaTruncated) + ".");
        break;
    }
    }
    return out;
}

}  // namespace

std::string registerFileName(RegisterFormat format, bool take) {
    // prism-ym2149-song.s, .ym, .sndh of the prototype.
    std::string name = take ? "stym2149-take" : "stym2149-song";
    switch (format) {
    case RegisterFormat::Vbl: return name + ".s";
    case RegisterFormat::Ym3:
    case RegisterFormat::Ym6: return name + ".ym";
    case RegisterFormat::Sndh: return name + ".sndh";
    case RegisterFormat::Sc68: return name + ".sc68";
    }
    return name;
}

std::optional<RegisterFile> exportSongRegisters(RegisterFormat format, const ParamValues& values,
                                                const NonParamState& extras, const RegisterFileOptions& options,
                                                const std::atomic<bool>* cancel) {
    // The SNDH (exportSongSndh): a subsong per Song of the project with entries, in their order, then the
    // current pattern; the other formats: the current Song.
    std::vector<RegisterCapture> songs;
    std::vector<std::string> names;
    std::vector<bool> loops;
    const ymseq::Project& p = extras.seq;
    std::vector<int> order;
    if ((format == RegisterFormat::Sndh || format == RegisterFormat::Sc68) && p.songCount() > 1) {
        for (int k = 0; k < p.songCount(); ++k)
            if (!(k == p.songIndex ? p.song : p.songBank[size_t(k)]).empty()) order.push_back(k);
    }
    if (order.empty()) order.push_back(p.songIndex);
    for (const int k : order) {
        std::optional<RegisterCapture> c;
        if (k == p.songIndex) {
            c = captureRegisters(OfflineRender::Source::Song, values, extras, cancel);
        } else {
            const auto x = std::make_unique<NonParamState>(extras);  // on the heap, not the stack
            x->seq.selectSong(k);
            c = captureRegisters(OfflineRender::Source::Song, values, *x, cancel);
        }
        if (!c) return std::nullopt;
        if (c->take.empty()) {  // the capture is empty outside Authentic 3ch
            RegisterFile out;
            out.error = "Register dumps carry three YM voices: switch to Authentic 3ch.";
            return out;
        }
        songs.push_back(std::move(*c));
        const ymseq::Song& sg = k == p.songIndex ? p.song : p.songBank[size_t(k)];
        names.push_back(sg.name);
        loops.push_back(std::any_of(sg.entries.begin(), sg.entries.end(), [](const ymseq::SongEntry& e) { return e.restart; }));
    }
    // Only the Songs: a project with one Song gives an SNDH with one subsong (Indus, 10/11/2026; the current
    // pattern was subsong 2).
    const RegisterCapture* song = &songs.front();
    Source s;
    s.frames = song->take.frames;
    s.dma = song->dma;
    for (size_t k = 1; k < songs.size(); ++k) s.more.emplace_back(songs[k].take.frames, songs[k].dma);
    s.names = std::move(names);
    s.loops = std::move(loops);
    s.frameHz = song->take.frameHz;
    s.clock = {song->take.clockNum, song->take.clockDen};
    s.ste = steMachine(values);
    RegisterFile out = write(format, s, values, extras, options);
    out.truncated = std::any_of(songs.begin(), songs.end(), [](const RegisterCapture& c) { return c.truncated; });
    return out;
}

RegisterFile exportTake(RegisterFormat format, const RegisterTake& take, const ParamValues& values,
                        const NonParamState& extras, const RegisterFileOptions& options) {
    Source s;
    s.frames = take.frames;
    s.frameHz = take.frameHz;
    s.clock = {take.clockNum, take.clockDen};
    s.ste = steMachine(values);
    s.take = true;
    return write(format, s, values, extras, options);
}

}  // namespace stym::plugin
