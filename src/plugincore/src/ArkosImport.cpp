// STYM2149 — plugincore: import of Arkos Tracker songs (.aks) as editable patterns
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of ArkosImport.h: the subsong played by the Arkos player port into a RegisterTune and its layout, then
// the register import; a subsong of samples only goes through the XM import (arkosModule).
#include "plugincore/ArkosImport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>

#include "ymengine/Dma.h"
#include "ymengine/Params.h"
#include "ymio/Arkos.h"
#include "ymio/ArkosPlayer.h"
#include "ymio/Xm.h"

namespace stym::plugin {

using ymengine::Generator;

namespace {

// Clocks of the PSG in a SID shelf period (the timer of Arkos Tracker's SID counts periods of 64 clocks).
constexpr double kSidClocksPerPeriod = 64.0;

// The 8-bit signed source of a sample instrument: its unsigned bytes around 128, times its amplification, up to
// `end` (the end of its loop).
std::vector<int8_t> sampleSource(const ymio::ArkosInstrument& ins, size_t end) {
    std::vector<int8_t> s;
    end = std::min(end, ins.data.size());
    s.reserve(end);
    const double amp = ins.amplification > 0 ? ins.amplification : 1.0;
    for (size_t i = 0; i < end; ++i)
        s.push_back(int8_t(std::clamp(int(std::lround((int(ins.data[i]) - 128) * amp)), -128, 127)));
    return s;
}

// The registers of a PSG clocked at `fromHz`, their periods brought to a PSG clocked at `toHz`.
std::array<uint8_t, 14> reclocked(std::array<uint8_t, 14> r, double fromHz, double toHz) {
    if (fromHz <= 0 || std::abs(fromHz - toHz) < 0.5) return r;
    const double k = toHz / fromHz;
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

// A sample that plays on a channel: where it is, at what rate.
struct SampleRun {
    int instrument = -1;
    double pos = 0, rate = 0;
    bool start = false, loop = false, priority = false;
    bool done = false;  // played to its end: silent until it starts again
};

}  // namespace

ArkosTune arkosTune(const ymio::ArkosSong& song, int subsong) {
    ArkosTune out;
    RegisterTune& t = out.tune;
    RegisterLayout& l = out.layout;
    subsong = std::clamp(subsong, 0, int(song.subsongs.size()) - 1);
    const ymio::ArkosSubsong& sub = song.subsongs[size_t(subsong)];
    t.title = song.title;
    if (!sub.title.empty() && song.subsongs.size() > 1) t.title += (t.title.empty() ? "" : " - ") + sub.title;
    t.author = !song.author.empty() ? song.author : song.composer;
    t.rate = uint32_t(std::clamp<long>(std::lround(sub.replayHz), 1, 1000));
    t.rateHz = sub.replayHz;  // played by the Custom VBL rate to the hundredth
    const ymio::ArkosPsg& psg = sub.psgs.front();
    t.clockHz = psg.frequencyHz;
    // Every PSG, 21 at most: their 63 voices within the 64 tracks; 16 at most play one chip each.
    const int chips = int(std::min<size_t>(sub.psgs.size(), size_t(kRegisterImportMaxTracks / 3)));
    const int channels = 3 * chips;
    t.moreChips.resize(size_t(chips - 1));
    if (int(sub.psgs.size()) > chips)
        out.remarks.push_back("PSGs " + std::to_string(chips + 1) + " to " + std::to_string(sub.psgs.size()) +
                              " left out (" + std::to_string(sub.channels() - channels) + " channels).");
    const size_t max = size_t(kRegisterImportMaxSeconds) * t.rate;
    ymio::ArkosPlayer p(song, subsong);
    std::vector<int> stepAt(sub.positions.size(), -1);  // first step (line) of each position played
    std::vector<SampleRun> run(static_cast<size_t>(channels));
    std::map<int, int> slotOf;  // sample (RegisterTune::pcm) of each sample instrument, by 2 × instrument + loop
    bool extraSamples = false;
    std::vector<uint8_t> lastShape(static_cast<size_t>(chips), 0xFF);
    while (p.loops() == 0) {
        if (t.frames.size() == max) {
            ++t.cutFrames;  // counted up to the loop, or up to twice the limit
            if (t.cutFrames >= max) break;
            p.tick();
            continue;
        }
        const ymio::ArkosTick k = p.tick();
        const int frame = int(t.frames.size());
        if (k.rowStart) {
            if (k.line == 0 || l.partSteps.empty()) {
                if (stepAt[size_t(k.position)] < 0) stepAt[size_t(k.position)] = int(l.stepFrames.size());
                l.partSteps.push_back(0);
            }
            l.stepFrames.push_back(0);
            ++l.partSteps.back();
        }
        ++l.stepFrames.back();
        std::vector<std::array<TimerEffect, 3>*> effects(static_cast<size_t>(chips));
        for (int q = 0; q < chips; ++q) {
            const ymio::ArkosPsgTick& regs = k.psgs[size_t(q)];
            const std::array<uint8_t, 14> reg = reclocked(regs.reg, sub.psgs[size_t(q)].frequencyHz, t.clockHz);
            // The envelope restarts where a channel that plays it retrigs it, or where its shape changes (R13
            // written).
            bool envelope = false;
            for (int c = 0; c < 3; ++c) envelope = envelope || regs.reg[size_t(8 + c)] == 16;
            const bool restart = envelope && (regs.retrig || regs.reg[13] != lastShape[size_t(q)]);
            if (envelope) lastShape[size_t(q)] = regs.reg[13];
            if (q == 0) {
                t.frames.push_back(reg);
                t.restart.push_back(restart);
                effects[0] = &t.effects.emplace_back();
            } else {
                RegisterTune::Chip& more = t.moreChips[size_t(q - 1)];
                more.frames.push_back(reg);
                more.restart.push_back(restart);
                effects[size_t(q)] = &more.effects.emplace_back();
            }
        }
        for (int c = 0; c < channels; ++c) {
            const ymio::ArkosChannelTick& ch = k.ch[size_t(c)];
            const ymio::ArkosPsgTick& regs = k.psgs[size_t(c / 3)];
            const double clockHz = sub.psgs[size_t(c / 3)].frequencyHz;
            // A note starts on each line that gives one (not the goal of a glide); instrument 0 cuts the sound.
            if (ch.note >= 0 && !ch.glide)
                l.rows.push_back({c, frame, ch.playing == 0 ? -1 : std::min(127, ch.note + 12)});
            TimerEffect& x = (*effects[size_t(c / 3)])[size_t(c % 3)];
            if (ch.sid && ch.sidHigh > 0 && ch.sidLow > 0) {
                // The volume steps between the channel's (high shelf) and the low shelf's: 2 steps when the shelves
                // last as long, otherwise 16 steps that keep their balance.
                const int high = ch.sidHigh, low = ch.sidLow;
                const int steps = high == low ? 2 : 16;
                const int up = steps == 2 ? 1 : std::clamp(int(std::lround(16.0 * high / (high + low))), 1, 15);
                const int vol = regs.reg[size_t(8 + c % 3)] & 15;
                const uint8_t lowLevel =
                    uint8_t(vol > 0 ? std::clamp(int(std::lround(15.0 * ch.sidLowVolume / vol)), 0, 15) : 0);
                x.gen = Generator::Sid;
                x.steps = uint8_t(steps);
                for (int i = 0; i < steps; ++i) x.wave[size_t(i)] = i < up ? 15 : lowLevel;
                x.hz = steps * clockHz / (kSidClocksPerPeriod * (high + low));
            }
            // Samples: a digidrum of the event track plays to its end; a sample instrument as long as it is played.
            SampleRun& r = run[size_t(c)];
            const ymio::ArkosSamplePlay& s = ch.sample;
            if (s.instrument >= 0 && (s.priority || !r.priority || r.instrument < 0)) {
                if (s.start || r.instrument != s.instrument) {
                    r.instrument = s.instrument;
                    r.pos = 0;
                    r.start = true;
                    r.done = false;
                }
                r.rate = s.rate;
                r.loop = s.loop;
                r.priority = s.priority;
            } else if (s.instrument < 0 && !r.priority) {
                r.instrument = -1;
            }
            if (r.instrument < 0 || r.done) continue;
            const ymio::ArkosInstrument& ins = song.instruments[size_t(r.instrument)];
            const ymio::ArkosLoop& lp = ins.sampleLoop;
            const double end = lp.looping ? double(std::min<int>(lp.end + 1, int(ins.data.size())))
                                          : double(ins.data.size());
            const bool loops = r.loop && lp.looping && lp.length() > 0;
            if (r.pos >= end) {
                if (!loops) {
                    r.done = true;
                    r.priority = false;
                    continue;
                }
                // The sample goes on in its loop, as the engine's slot plays it.
                r.pos = lp.start + std::fmod(r.pos - end, double(lp.length()));
            }
            const int key = 2 * r.instrument + loops;
            auto slot = slotOf.find(key);
            if (slot == slotOf.end()) {
                if (t.pcm.size() >= size_t(ymengine::kDmaSlotsMax)) {
                    extraSamples = true;
                    r.pos += r.rate / t.rate;
                    continue;
                }
                slot = slotOf.emplace(key, int(t.pcm.size())).first;
                RegisterTune::Pcm& smp = t.pcm.emplace_back();
                smp.name = ins.name;
                smp.bytes = sampleSource(ins, loops ? size_t(end) : ins.data.size());
                smp.loopStart = loops ? lp.start : -1;
                out.sampleInstruments.push_back(r.instrument);
            }
            x = {};
            x.gen = Generator::Digidrum;
            x.sample = uint8_t(slot->second);
            x.hz = r.rate;
            x.start = r.start;
            r.start = false;
            r.pos += r.rate / t.rate;
        }
    }
    if (p.loops() > 0 && p.line() == 0 && size_t(p.position()) < stepAt.size() && stepAt[size_t(p.position())] >= 0)
        l.loopStep = stepAt[size_t(p.position())];
    t.loopFrame = -1;
    l.a4Hz = psg.referenceHz;
    if (extraSamples)
        out.remarks.push_back("Samples beyond " + std::to_string(ymengine::kDmaSlotsMax) + " left out.");
    return out;
}

std::optional<ymio::XmModule> arkosModule(const ymio::ArkosSong& song, int subsong, std::vector<std::string>* remarks) {
    if (song.subsongs.empty()) return std::nullopt;
    subsong = std::clamp(subsong, 0, int(song.subsongs.size()) - 1);
    const ymio::ArkosSubsong& sub = song.subsongs[size_t(subsong)];
    const int channels = std::min(sub.channels(), ymio::kXmMaxChannels);
    const double c4Hz = 8363;
    // A hit of a sample: its instrument and rate (the note comes once each instrument's tuning is known).
    struct Hit {
        int instrument = -1;
        double rate = 0;
        int volume = -1;  // 0-15; -1: unchanged
        bool cut = false;
        int delay = 0;       // ticks after the start of the line (EDx)
        bool glide = false;  // the pitch of the sounding note at this line, reached from the line before (3xx)
    };
    struct Part {
        int position = 0;
        std::vector<std::vector<Hit>> rows;  // row by row, a hit per channel
        std::vector<int> speed;             // speed set at the row (0: unchanged)
    };
    std::vector<Part> parts;
    std::vector<int> partAt(sub.positions.size(), -1);  // first part of each position played
    std::map<int, double> firstRate;                      // first rate of each sample instrument played
    std::vector<int> playing(size_t(channels), -1), volume(size_t(channels), -1);
    std::vector<double> rate(size_t(channels), 0);
    int lastSpeed = -1, glides = 0, offRow = 0, tick = 0;
    const size_t max = size_t(kRegisterImportMaxSeconds) * size_t(std::max(1.0, sub.replayHz));
    size_t ticks = 0;
    ymio::ArkosPlayer p(song, subsong);
    while (p.loops() == 0 && ticks++ < max) {
        const ymio::ArkosTick k = p.tick();
        for (int c = 0; c < channels; ++c) {
            const ymio::ArkosChannelTick& ch = k.ch[size_t(c)];
            // A PSG instrument that plays: not a song of samples.
            if (ch.playing > 0 && size_t(ch.playing) < song.instruments.size() &&
                !song.instruments[size_t(ch.playing)].sample && !ch.sample.priority && ch.sample.instrument < 0)
                return std::nullopt;
        }
        tick = k.rowStart ? 0 : tick + 1;
        if (k.rowStart) {
            if (k.line == 0 || parts.empty()) {
                if (size_t(k.position) < partAt.size() && partAt[size_t(k.position)] < 0)
                    partAt[size_t(k.position)] = int(parts.size());
                parts.push_back({k.position, {}, {}});
            }
            parts.back().rows.emplace_back(size_t(channels));
            parts.back().speed.push_back(k.speed != lastSpeed ? k.speed : 0);
            lastSpeed = k.speed;
        }
        if (parts.empty()) continue;
        std::vector<Hit>& row = parts.back().rows.back();
        for (int c = 0; c < channels; ++c) {
            const ymio::ArkosSamplePlay& s = k.ch[size_t(c)].sample;
            Hit& h = row[size_t(c)];
            if (s.instrument >= 0 && (s.start || s.instrument != playing[size_t(c)])) {
                // Started after the start of the line: EDx, one start per line and channel.
                if (h.instrument >= 0 || tick > 15) {
                    ++offRow;
                    continue;
                }
                h.instrument = s.instrument;
                h.rate = s.rate;
                h.volume = s.volume;
                h.delay = tick;
                h.glide = false;
                playing[size_t(c)] = s.instrument;
                volume[size_t(c)] = s.volume;
                rate[size_t(c)] = s.rate;
                firstRate.emplace(s.instrument, s.rate);
            } else if (s.instrument >= 0) {
                // The pitch moves within the note: at each line, a note at the new pitch reached by a slide
                // from the line before (3xx); between lines, the slide goes through it.
                if (k.rowStart && std::abs(s.rate - rate[size_t(c)]) > 0.5) {
                    h.instrument = s.instrument;
                    h.rate = s.rate;
                    h.glide = true;
                    rate[size_t(c)] = s.rate;
                }
                if (k.rowStart && s.volume != volume[size_t(c)]) {
                    h.volume = s.volume;
                    volume[size_t(c)] = s.volume;
                }
            } else if (playing[size_t(c)] >= 0 && k.rowStart) {
                h.cut = true;
                playing[size_t(c)] = -1;
            }
        }
    }
    if (firstRate.empty()) return std::nullopt;

    ymio::XmModule m;
    m.name = song.title;
    if (!sub.title.empty() && song.subsongs.size() > 1) m.name += (m.name.empty() ? "" : " - ") + sub.title;
    m.tracker = "Arkos Tracker";
    m.channels = channels;
    m.c4Hz = c4Hz;
    m.tempo = std::clamp(sub.initialSpeed, 1, 31);
    m.bpm = std::clamp(int(std::lround(sub.replayHz * 2.5)), 32, 255);
    // Instruments: each sample instrument played, tuned so that its first rate is a note.
    std::map<int, int> xmIns;
    std::map<int, double> fraction;  // semitones of its first rate beyond a note
    for (const auto& [ins, r0] : firstRate) {
        const ymio::ArkosInstrument& a = song.instruments[size_t(ins)];
        const double semis = 12 * std::log2(r0 / c4Hz);
        const double frac = semis - std::round(semis);
        fraction[ins] = frac;
        ymio::XmInstrument x;
        x.name = a.name;
        ymio::XmSample smp;
        smp.name = a.name;
        smp.finetune = int8_t(std::clamp(int(std::lround(frac * 128)), -128, 127));
        const double amp = a.amplification > 0 ? a.amplification : 1.0;
        smp.data.reserve(a.data.size());
        for (const uint8_t b : a.data)
            smp.data.push_back(int16_t(std::clamp(int(std::lround((int(b) - 128) * amp)), -128, 127) * 256));
        if (a.sampleLoop.looping && a.sampleLoop.length() > 0) {
            smp.loopType = 1;
            smp.loopStart = uint32_t(std::max(0, a.sampleLoop.start));
            smp.loopLength = uint32_t(std::min<int>(a.sampleLoop.length(), int(a.data.size()) - a.sampleLoop.start));
        }
        x.samples.push_back(std::move(smp));
        xmIns[ins] = int(m.instruments.size()) + 1;
        m.instruments.push_back(std::move(x));
    }
    // Patterns: one per position played, the same ones shared; the order restarts at the loop position.
    int beyond = 0, speedLost = 0;
    std::vector<int> patternOf(parts.size(), -1);
    std::vector<int> lastNote(size_t(channels), -1);  // the note each channel plays, line after line
    for (size_t i = 0; i < parts.size(); ++i) {
        const Part& part = parts[i];
        ymio::XmPattern pat;
        pat.rows = std::clamp(int(part.rows.size()), 1, ymio::kXmMaxRows);
        pat.cells.assign(size_t(pat.rows * channels), ymio::XmCell{});
        for (int r = 0; r < pat.rows && r < int(part.rows.size()); ++r) {
            for (int c = 0; c < channels; ++c) {
                const Hit& h = part.rows[size_t(r)][size_t(c)];
                ymio::XmCell& x = pat.cells[size_t(r * channels + c)];
                if (h.cut) x.note = ymio::kXmKeyOff;
                if (h.instrument >= 0) {
                    const int n = 49 + int(std::lround(12 * std::log2(h.rate / c4Hz) - fraction[h.instrument]));
                    if (h.glide) {
                        // Within a semitone of the note: nothing to slide to. The first line of a pattern has no line
                        // before it to slide from.
                        if (r == 0) ++glides;
                        if (r == 0 || n == lastNote[size_t(c)]) {
                            // Its volume is kept all the same (bug review 26/11/2026).
                            if (h.volume >= 0) x.volume = uint8_t(0x10 + std::lround(h.volume * 64.0 / 15));
                            continue;
                        }
                        x.effect = 0x3;
                        x.param = 0xFF;
                    } else if (h.delay > 0) {
                        x.effect = 0xE;
                        x.param = uint8_t(0xD0 | h.delay);
                    }
                    beyond += n < 1 || n > 96;
                    x.note = uint8_t(std::clamp(n, 1, 96));
                    x.instrument = uint8_t(xmIns[h.instrument]);
                    lastNote[size_t(c)] = n;
                }
                if (h.volume >= 0) x.volume = uint8_t(0x10 + std::lround(h.volume * 64.0 / 15));
            }
            // Fxx on the first channel of the line whose effect is free (3xx and EDx take theirs).
            if (const int sp = part.speed[size_t(r)]; sp > 0 && r + i > 0) {
                int c = 0;
                while (c < channels && pat.cells[size_t(r * channels + c)].effect != 0) ++c;
                if (c == channels) {
                    ++speedLost;
                } else {
                    ymio::XmCell& x = pat.cells[size_t(r * channels + c)];
                    x.effect = 0xF;
                    x.param = uint8_t(std::clamp(sp, 1, 31));
                }
            }
        }
        for (size_t q = 0; q < m.patterns.size() && patternOf[i] < 0; ++q)
            if (m.patterns[q].rows == pat.rows && m.patterns[q].cells == pat.cells) patternOf[i] = int(q);
        if (patternOf[i] < 0) {
            patternOf[i] = int(m.patterns.size());
            m.patterns.push_back(std::move(pat));
        }
        m.order.push_back(uint8_t(std::min(patternOf[i], 255)));
    }
    if (p.loops() > 0 && size_t(p.position()) < partAt.size() && partAt[size_t(p.position())] >= 0)
        m.restart = partAt[size_t(p.position())];
    if (remarks) {
        if (glides) remarks->push_back("Pitch changes within a sample's note left out: " + std::to_string(glides) + ".");
        if (speedLost) remarks->push_back("Speed changes left out: " + std::to_string(speedLost) + ".");
        if (offRow) remarks->push_back("Samples started between lines left out: " + std::to_string(offRow) + ".");
        if (beyond) remarks->push_back("Notes beyond C-0 to B-7 brought within: " + std::to_string(beyond) + ".");
        if (sub.channels() > channels)
            remarks->push_back("Channels beyond 64 left out: " + std::to_string(sub.channels() - channels) + ".");
    }
    return m;
}

XmImportResult importArkosModule(const ymio::ArkosSong& song, int subsong, ymengine::VoiceMode mode,
                                 NonParamState& state) {
    std::vector<std::string> remarks;
    const std::optional<ymio::XmModule> m = arkosModule(song, subsong, &remarks);
    if (!m) {
        XmImportResult out;
        out.error = "The song plays PSG instruments: it is imported as patterns of the chip.";
        return out;
    }
    XmImportResult out = importModule(*m, ModuleFormat::Arkos, mode, state);
    if (out.import) out.import->notes.insert(out.import->notes.begin(), remarks.begin(), remarks.end());
    return out;
}

RegisterImportResult importArkos(const ymio::ArkosSong& song, NonParamState& state, int subsong) {
    const ArkosTune m = arkosTune(song, subsong);
    RegisterImportResult r = importRegisters(m.tune, m.layout, state);
    if (r.import) r.import->remarks.insert(r.import->remarks.begin(), m.remarks.begin(), m.remarks.end());
    return r;
}

std::vector<std::string> arkosImportMessage(const RegisterImport& r, const std::string& fileName) {
    std::vector<std::string> lines = registerImportMessage(r, fileName, false);
    lines[0] = "Arkos Tracker song imported";
    return lines;
}

}  // namespace stym::plugin
