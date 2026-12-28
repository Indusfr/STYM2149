// STYM2149 — plugincore: MIDI import and export of the File menu
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of MidiFiles.h: the MIDI file import (SMF 0/1 to patterns and Song), then the export
// (MidiExportCapture reads the sequencer log of an offline render).
#include "plugincore/MidiFiles.h"

#include <algorithm>
#include <bitset>
#include <cmath>

#include "plugincore/Mapping.h"

namespace stym::plugin {

using ymengine::Engine;
using ymengine::Generator;
using ymengine::VoiceMode;

namespace {

// Math.round of the prototype.
int64_t jsRound(double x) noexcept { return int64_t(std::floor(x + 0.5)); }

}  // namespace

// GM_SLOT of the prototype, test for test: a note outside the table goes to a kit row of the same kind. Some tests
// can no longer match after the table lookup; they are kept as the prototype wrote them.
int gmSlot(int n) noexcept {
    for (size_t i = 0; i < kGmDrum.size(); ++i)
        if (kGmDrum[i] == n) return int(i);
    if (n <= 37) return 0;                 // low: kick
    if (n == 39 || n == 40) return 2;      // clap / snare
    if (n <= 41) return 1;
    if (n == 42 || n == 44) return n == 44 ? 5 : 3;
    if (n == 46) return 4;
    if (n <= 50) return 6;
    return 7;
}

std::vector<int> midiImportTracks(VoiceMode mode, int ste) {
    if (const int chips = chipsOf(mode); chips > 0) {  // the three voices of each chip
        std::vector<int> voices;
        for (int k = 0; k < chips; ++k)
            for (int v = 0; v < 3; ++v) voices.push_back(ymengine::chipTrack(mode, ste, k, v));
        return voices;
    }
    std::vector<int> all(size_t(studioTracks(mode)));
    for (int t = 0; t < studioTracks(mode); ++t) all[size_t(t)] = t;
    return all;
}

MidiPlan midiImportPlan(const ymio::SmfSong& song, VoiceMode mode, const MidiImportOptions& options) {
    MidiPlan plan;
    plan.track.fill(-1);
    for (const ymio::SmfNote& n : song.notes) ++plan.notes[size_t(n.channel & 15)];
    // Channels → tracks, in order of appearance in the note list (readSmf adds a note when it closes). A file with one
    // channel fills the focused track, as drums when that track plays Chipdrum or Digidrum, whatever the
    // channel. Otherwise the melodic channels, then channel 10, on the tracks of the mode.
    std::vector<int> chans;
    for (const ymio::SmfNote& n : song.notes)
        if (std::find(chans.begin(), chans.end(), n.channel) == chans.end()) chans.push_back(n.channel);
    if (chans.empty()) return plan;
    const bool one = chans.size() == 1 && options.track >= 0 && options.track < kTracks;
    plan.drumChannel = one && options.trackDrums ? chans[0] : 9;
    const bool percussion = std::find(chans.begin(), chans.end(), plan.drumChannel) != chans.end();
    // Digidrum in 3 channels: channel 10 on a Digidrum track (the focused track's chip, or the first chip),
    // after the channels of the chips; otherwise on the next track of the mode.
    const bool digidrumTrack = percussion && !(one && options.trackDrums) && options.drums == Generator::Digidrum &&
                               !studioMode(mode);
    if (one) {
        const ymengine::TrackRole r = ymengine::trackRole(mode, options.ste, options.track);
        plan.track[size_t(chans[0])] = !digidrumTrack ? options.track
                                       : r.ym()       ? ymengine::chipTrack(mode, options.ste, r.chip, 3)
                                                      : kMidiDigidrumTrack;
        return plan;
    }
    std::vector<int> order;
    for (int c : chans)
        if (c != 9) order.push_back(c);
    if (percussion && !digidrumTrack) order.push_back(9);
    const std::vector<int> tracks = midiImportTracks(mode, options.ste);
    for (size_t i = 0; i < order.size() && i < tracks.size(); ++i) plan.track[size_t(order[i])] = tracks[i];
    if (digidrumTrack) plan.track[9] = kMidiDigidrumTrack;
    return plan;
}

std::optional<MidiImport> importMidi(std::span<const uint8_t> file, VoiceMode mode, ymseq::Project& project,
                                     const MidiImportOptions& options) {
    const std::optional<ymio::SmfSong> m = ymio::readSmf(file);
    if (!m || m->notes.empty()) return std::nullopt;
    const double spq = m->division / std::max(options.stepsPerQuarter, 0.25);  // ticks per step
    auto st = [spq](int64_t t) { return jsRound(double(t) / spq); };
    int64_t total = 0;
    // Each note holds a step at least: a short last note quantised onto the last bar's end still gets its step
    // (bug review 26/11/2026).
    for (const ymio::SmfNote& n : m->notes)
        total = std::max({total, st(n.end), std::max<int64_t>(0, st(n.start)) + 1});
    // The patterns from the current one. Their length: that of the file in whole bars, in one pattern
    // up to 256 steps, otherwise in patterns of the most bars that 256 steps hold, the last one of the bars left; or
    // (prototype) that of the current pattern. As many patterns as the file needs, up to the last one (32).
    const int first = std::clamp(options.first >= 0 ? options.first : project.current, 0, ymseq::kPatterns - 1),
              room = ymseq::kPatterns - first;
    // Without fit: the length of the first pattern taken (the current one unless the box chose another).
    int N = project.used.test(size_t(first)) || first == project.current ? project.patterns[size_t(first)].steps
                                                                          : project.steps(),
        lastN = N, nPat = 1;
    if (options.fit) {
        const int bar = std::clamp(options.barSteps, 1, ymseq::kSteps);
        const int64_t length = std::max<int64_t>(bar, (total + bar - 1) / bar * bar);
        N = length <= ymseq::kSteps ? int(length) : ymseq::kSteps / bar * bar;
        nPat = int(std::clamp<int64_t>((length + N - 1) / N, 1, room));
        lastN = int(std::min<int64_t>(N, length - int64_t(nPat - 1) * N));
    } else {
        nPat = int(std::clamp<int64_t>((total + N - 1) / N, 1, room));
    }
    // Channels → tracks (midiImportPlan), or those of the box.
    const MidiPlan plan = midiImportPlan(*m, mode, options);
    const int drumCh = plan.drumChannel;
    std::vector<int> order, tracks;
    if (!options.pick) {
        // In the plan's order: the order in which the channels' notes close, as before.
        std::vector<int> chans;
        for (const ymio::SmfNote& n : m->notes)
            if (std::find(chans.begin(), chans.end(), n.channel) == chans.end()) chans.push_back(n.channel);
        for (int c : chans)
            if (plan.track[size_t(c)] >= 0 && c != drumCh) order.push_back(c);
        if (plan.track[size_t(drumCh)] >= 0) order.push_back(drumCh);
    } else {
        for (int c = 0; c < 16; ++c)
            if (plan.notes[size_t(c)] > 0 && options.channels[size_t(c)] >= 0 &&
                options.channels[size_t(c)] < kTracks)
                order.push_back(c);
    }
    for (int c : order) {
        int t = options.pick ? options.channels[size_t(c)] : plan.track[size_t(c)];
        if (options.pick && c == drumCh && options.drums == Generator::Digidrum && !studioMode(mode)) {
            const ymengine::TrackRole role = ymengine::trackRole(mode, options.ste, t);
            if (role.ym()) t = ymengine::chipTrack(mode, options.ste, role.chip, 3);  // the chip's Digidrum track
        }
        tracks.push_back(t);
    }
    // The tracks' names: the first named channel of each.
    std::array<std::string, kTracks> names{};
    if (options.nameTracks)
        for (size_t i = 0; i < order.size(); ++i)
            if (const int t = tracks[i]; t >= 0 && t < kTracks && names[size_t(t)].empty())
                names[size_t(t)] = options.names[size_t(order[i])];
    const bool percussion = plan.notes[size_t(drumCh)] > 0;
    // Several channels on one track (the box): their notes go to the same rows.
    std::vector<int> uniq;
    std::vector<size_t> laneOf;
    for (int t : tracks) {
        auto it = std::find(uniq.begin(), uniq.end(), t);
        if (it == uniq.end()) {
            laneOf.push_back(uniq.size());
            uniq.push_back(t);
        } else {
            laneOf.push_back(size_t(it - uniq.begin()));
        }
    }

    // The rows of each imported channel over the whole file (nPat × N steps), cut into patterns afterwards. A step
    // without a note is -1 at VOL 15.
    struct Rows {
        std::vector<int16_t> pat;
        std::vector<int8_t> oct;
        std::vector<uint8_t> tie, vol;
    };
    const size_t T = size_t(nPat - 1) * size_t(N) + size_t(lastN);
    std::vector<Rows> lanes(uniq.size(), Rows{std::vector<int16_t>(T, -1), std::vector<int8_t>(T, 0),
                                               std::vector<uint8_t>(T, 0), std::vector<uint8_t>(T, 15)});
    for (const ymio::SmfNote& n : m->notes) {
        const auto it = std::find(order.begin(), order.end(), n.channel);
        if (it == order.end()) continue;
        const size_t i = size_t(it - order.begin());
        const int64_t a = std::max<int64_t>(0, st(n.start)), b = std::max(a + 1, st(n.end));
        if (a >= int64_t(T)) continue;
        Rows& L = lanes[laneOf[i]];
        const auto s0 = size_t(a);
        if (n.channel == drumCh) {
            L.pat[s0] = int16_t(gmSlot(n.note));
            L.oct[s0] = 0;
        } else {
            // MIDI note = 12 × (octave + 1) + semitone; a note below octave 0 becomes the C of octave 0.
            const int oc = std::clamp(n.note / 12 - 1, 0, 9);
            L.pat[s0] = int16_t(std::clamp(n.note - (oc + 1) * 12, 0, 12));
            // Deviation: octCode; the prototype wrote oc (0: octave of the track).
            L.oct[s0] = int8_t(ymseq::octaveCode(oc, project.tracks[size_t(tracks[i])].octave));
            // The steps the note holds get a tie unless a note already starts there.
            for (int64_t s = a + 1; s < std::min<int64_t>(b, int64_t(T)); ++s)
                if (L.pat[size_t(s)] < 0) L.tie[size_t(s)] = 1;
            // Deviation: TIE also on the first step of a held note (stretchNote), otherwise it did not hold.
            if (std::min<int64_t>(b, int64_t(T)) > a + 1) L.tie[s0] = 1;
        }
        // (Subtracted, the YM tracks of the 3-channel modes; bug review 04/12/2026)
        const bool sub = ymengine::stepVolSubtracts(options.volSubtract, project.tracks[size_t(tracks[i])].stepVol) &&
                         !studioMode(mode) && n.channel != drumCh &&  // the track's own Step volume first
                         !dmaTrack(mode, options.ste, tracks[i]);
        const int velocity = options.velocities ? n.velocity : 127;
        L.vol[s0] = uint8_t(sub ? ymengine::velocityVol(velocity, true)
                                : std::clamp<int64_t>(jsRound(velocity / 127.0 * 15), 1, 15));
        // The held steps set nothing: the note keeps its velocity over its whole length (wrote it on
        // each of them).
    }

    MidiImport r;
    r.names = names;
    r.tracks = int(uniq.size());
    r.first = first;
    r.patterns = nPat;
    r.steps = N;
    r.lastSteps = lastN;
    r.bpm = m->bpm;
    r.truncated = total > int64_t(T);
    r.percussion = percussion;
    std::bitset<kTracks> filled;
    for (size_t i = 0; i < order.size(); ++i) {
        filled.set(size_t(tracks[i]));
        r.on[size_t(tracks[i])] = true;
        r.drum[size_t(tracks[i])] = order[i] == drumCh;
        // The filled tracks play the whole pattern; merged, they keep their own length.
        if (!options.merge) project.tracks[size_t(tracks[i])].length = 0;
    }
    // The tracks the file fills are replaced in the patterns it takes; the others keep their notes. A pattern
    // whose other tracks hold notes keeps its length when the file's part is shorter (the part then repeats over it),
    // and takes the part's length when it is longer (the other tracks then repeat their steps over the added ones);
    // otherwise it takes the part's length, as before.
    for (int k = 0; k < nPat; ++k) {
        const size_t idx = size_t(first + k);
        ymseq::Pattern p =
            project.used.test(idx) || int(idx) == project.current ? project.patterns[idx] : ymseq::Pattern{};
        const int part = k == nPat - 1 ? lastN : N;
        // Merged, the filled tracks' own notes count as the others' do.
        bool others = false;
        for (int t = 0; t < kTracks && !others; ++t)
            others = (options.merge || !filled.test(size_t(t))) && p.lane(t).hasNotes(p.steps);
        r.kept |= others;
        const int steps = others ? std::max(p.steps, part) : part;
        if (others && steps > p.steps) {
            for (int t = 0; t < kTracks; ++t)
                if ((options.merge || !filled.test(size_t(t))) && !p.lane(t).empty()) p.edit(t).repeat(p.steps, steps);
            for (int s = p.steps; s < steps; ++s) p.bpm[size_t(s)] = p.bpm[size_t(s % p.steps)];
        }
        p.steps = steps;
        for (size_t u = 0; u < uniq.size(); ++u) {
            const Rows& L = lanes[u];
            if (options.merge) {
                // a note of the file takes the place of the notes of its step (its other rows stay); its held
                // steps tie up to the next note of the track.
                ymseq::Lane& l = p.edit(uniq[u]);
                bool hold = false;
                for (int s = 0; s < part; ++s) {
                    const size_t g = size_t(k) * size_t(N) + size_t(s);
                    const auto ss = size_t(s);
                    if (L.pat[g] >= 0) {
                        l.pat[ss] = L.pat[g];
                        l.oct[ss] = L.oct[g];
                        l.tie[ss] = L.tie[g];
                        l.vol[ss] = L.vol[g];
                        for (size_t v = 0; v < l.vpat.size(); ++v) {
                            l.vpat[v][ss] = -1;
                            l.voct[v][ss] = 0;
                            l.vdur[v][ss] = 0;
                        }
                        hold = L.tie[g] != 0;
                    } else if (hold && L.tie[g]) {
                        if (l.pat[ss] >= 0) hold = false;
                        else l.tie[ss] = 1;
                    } else {
                        hold = false;
                    }
                }
                continue;
            }
            p.lanes[size_t(uniq[u])] = nullptr;
            ymseq::Lane& l = p.edit(uniq[u]);
            for (int s = 0; s < part; ++s) {
                const size_t g = size_t(k) * size_t(N) + size_t(s);
                l.pat[size_t(s)] = L.pat[g];
                l.oct[size_t(s)] = L.oct[g];
                l.tie[size_t(s)] = L.tie[g];
                l.vol[size_t(s)] = L.vol[g];
            }
            l.repeat(part, steps);
        }
        p.compact();
        project.patterns[idx] = std::move(p);
        project.used.set(idx);
    }
    // The Song: one entry per pattern taken when it was empty; otherwise it stays. A tempo outside the range
    // of the free tempo is carried by those entries (deviation).
    if (project.song.entries.empty() && options.song) {
        const int entryBpm = r.bpm == std::clamp(r.bpm, 60, 240) ? 0 : r.bpm;
        for (int k = 0; k < nPat; ++k)
            project.song.entries.push_back({first + k, 1, entryBpm, ymseq::SongKind::Pattern, 0, false});
        r.song = true;
    }
    return r;
}

std::optional<MidiNotes> importMidiNotes(std::span<const uint8_t> file, VoiceMode mode, ymseq::Project& project,
                                         const MidiNotesOptions& options) {
    const std::optional<ymio::SmfSong> m = ymio::readSmf(file);
    if (!m || m->notes.empty() || options.track < 0 || options.track >= kTracks) return std::nullopt;
    const double spq = m->division / std::max(options.stepsPerQuarter, 0.25);  // ticks per step
    // Channels in their order (1, 2, ...: the tracks follow them), then the track of each.
    std::vector<int> chans;
    for (const ymio::SmfNote& n : m->notes)
        if (std::find(chans.begin(), chans.end(), n.channel) == chans.end()) chans.push_back(n.channel);
    std::sort(chans.begin(), chans.end());
    const bool drumTrack = options.drums[size_t(options.track)];
    const bool hasTen = std::find(chans.begin(), chans.end(), 9) != chans.end();
    std::vector<int> order;
    if (chans.size() == 1) order = chans;
    else if (drumTrack && hasTen) order = {9};
    else
        for (int c : chans)
            if (c != 9) order.push_back(c);
    std::vector<int> tracks = {options.track};
    if (order.size() > 1) {
        const std::vector<int> all = midiImportTracks(mode, options.ste);
        auto it = std::find(all.begin(), all.end(), options.track);
        if (it != all.end())
            for (++it; it != all.end() && tracks.size() < order.size(); ++it) tracks.push_back(*it);
    }
    MidiNotes r;
    r.truncated = order.size() > tracks.size() || order.size() < chans.size();
    order.resize(std::min(order.size(), tracks.size()));

    const int idx = std::clamp(project.current, 0, ymseq::kPatterns - 1);
    ymseq::Pattern p = project.patterns[size_t(idx)];
    const int from = std::max(0, options.step);
    for (size_t i = 0; i < order.size(); ++i) {
        const int t = tracks[i];
        const ymseq::TrackSeq& tr = project.tracks[size_t(t)];
        // A track with a division of its own (polymetry 2) counts its steps at that division.
        const double tspq =
            tr.division >= 0 && tr.division < int(ymengine::kSeqResolutions)
                ? m->division / std::max(ymengine::kStepsPerBeat[size_t(tr.division)], 0.25)
                : spq;
        auto st = [tspq](int64_t t) { return jsRound(double(t) / tspq); };
        const int end = tr.length > 0 ? std::min(tr.length, p.steps) : p.steps;  // the track's own length
        const bool drum = options.drums[size_t(t)];
        std::vector<const ymio::SmfNote*> notes;
        int64_t last = from;  // first step after the file's notes on this track
        for (const ymio::SmfNote& n : m->notes)
            if (n.channel == order[i]) {
                notes.push_back(&n);
                const int64_t a = std::max<int64_t>(0, st(n.start));
                last = std::max({last, from + st(n.end), from + a + 1});
            }
        ymseq::Lane& l = p.edit(t);
        auto clearNotes = [&l](int s) {
            l.pat[size_t(s)] = -1;
            l.oct[size_t(s)] = 0;
            l.tie[size_t(s)] = 0;
            l.vol[size_t(s)] = 15;
            for (size_t v = 0; v < l.vpat.size(); ++v) {
                l.vpat[v][size_t(s)] = -1;
                l.voct[v][size_t(s)] = 0;
                l.vdur[v][size_t(s)] = 0;
            }
        };
        if (options.replace)
            for (int64_t s = from; s < std::min<int64_t>(last, end); ++s) clearNotes(int(s));
        for (const ymio::SmfNote* n : notes) {
            const int64_t a = from + std::max<int64_t>(0, st(n->start));
            if (a >= end) {
                r.truncated = true;
                continue;
            }
            const auto s0 = size_t(a);
            clearNotes(int(a));
            if (drum) {
                l.pat[s0] = int16_t(gmSlot(n->note));
            } else {
                const int oc = std::clamp(n->note / 12 - 1, 0, 9);
                l.pat[s0] = int16_t(std::clamp(n->note - (oc + 1) * 12, 0, 12));
                l.oct[s0] = int8_t(ymseq::octaveCode(oc, tr.octave));
            }
            const bool sub = ymengine::stepVolSubtracts(options.volSubtract, tr.stepVol) && !studioMode(mode) &&
                             !drum && !dmaTrack(mode, options.ste, t);
            l.vol[s0] = uint8_t(sub ? ymengine::velocityVol(n->velocity, true)
                                    : std::clamp<int64_t>(jsRound(n->velocity / 127.0 * 15), 1, 15));
            ++r.notes;
        }
        // Held notes, once every start is written (readSmf lists them by their end): a tie on the first step and on
        // the following ones up to the next note.
        if (!drum)
            for (const ymio::SmfNote* n : notes) {
                const int64_t a = from + std::max<int64_t>(0, st(n->start));
                const int64_t b = std::min<int64_t>(std::max(a + 1, from + st(n->end)), end);
                if (a >= end || b <= a + 1) continue;
                int64_t s = a + 1;
                for (; s < b && l.pat[size_t(s)] < 0; ++s) l.tie[size_t(s)] = 1;
                if (s > a + 1) l.tie[size_t(a)] = 1;
            }
        r.filled[size_t(t)] = true;
        ++r.tracks;
    }
    if (r.notes == 0) return std::nullopt;
    p.compact();
    project.patterns[size_t(idx)] = std::move(p);
    project.used.set(size_t(idx));
    return r;
}

float midiImportTempo(const MidiImport& r) noexcept { return float(std::clamp(r.bpm, 60, 240)); }

std::vector<std::string> midiImportMessage(const MidiImport& r, const std::string& fileName) {
    auto plural = [](int n, const char* word) { return std::to_string(n) + ' ' + word + (n > 1 ? "s" : ""); };
    // The last pattern shorter: its length after the others'.
    const std::string last = r.lastSteps != r.steps ? " (the last of " + std::to_string(r.lastSteps) + ")" : "";
    std::vector<std::string> lines = {"MIDI imported", "", fileName,
                                      plural(r.tracks, "track") + ", " + plural(r.patterns, "pattern") + " of " +
                                          std::to_string(r.steps) + " steps" + last + ", " + std::to_string(r.bpm) +
                                          " BPM."};
    if (r.truncated) lines.emplace_back("The file was longer and has been truncated.");
    if (r.kept) lines.emplace_back("The other tracks and the tempo stay.");  // merged with other tracks
    return lines;
}

// ------------------------------------------------------------------------------------------------------- Export

MidiExportCapture::MidiExportCapture(const ParamValues& values, const NonParamState& extras, uint32_t sampleRate)
    : rate_(std::max<uint32_t>(1, sampleRate)) {
    const VoiceMode mode = voiceMode(values);
    const int ste = steMachine(values);
    studio_ = studioMode(mode);
    for (int t = 0; t < kTracks; ++t) {
        const Generator g = effectiveGenerator(values, t);
        drum_[size_t(t)] = g == Generator::Digidrum || g == Generator::Chipdrum;
        octave_[size_t(t)] = extras.tracks[size_t(t)].seq.octave;
        // Level of an attack: VOL / 15, multiplied in 3 channels by the track level (except DMA track).
        gain_[size_t(t)] = studio_ || dmaTrack(mode, ste, t) ? 1.0 : std::clamp(toMix(values, t).level, 0.0, 1.0);
        const std::string& n = extras.trackNames[size_t(t)];
        name_[size_t(t)] = n.empty() ? "STYM2149 ch" + std::to_string(t + 1) : n;
    }
    sigNum_ = extras.global.sigNum;
    sigDen_ = extras.global.sigDen;
    bpm_ = std::max(1.0, double(value(values, Global::FreeTempo)));
    slideTo_.fill(-1);
}

// Tick of a sample: the start of the current tempo segment plus the time since, at the segment tempo.
double MidiExportCapture::tickAt(uint64_t sample) const noexcept {
    return segTick_ + (double(sample) - double(segSample_)) * bpm_ * kMidiPpq / (60.0 * rate_);
}

int MidiExportCapture::keyFor(int track, double note) const noexcept {
    if (drum_[size_t(track)]) {  // kit row: note - (octave + 1) × 12 (seqNote of the engine)
        const int row = int(jsRound(note)) - (octave_[size_t(track)] + 1) * 12;
        return kGmDrum[size_t(((row % 8) + 8) % 8)];
    }
    return int(std::clamp<int64_t>(jsRound(note), 0, 127));
}

void MidiExportCapture::start(int voice, int track, int key, int velocity, uint64_t sample) {
    Open& o = open_[size_t(voice)];
    o.on = true;
    o.track = track;
    o.key = key;
    o.velocity = std::clamp(velocity, 1, 127);
    o.tick = uint32_t(std::max<int64_t>(0, jsRound(tickAt(sample))));
    o.drumOff = -1;
    if (drum_[size_t(track)]) {  // half step (the current step: no tempo change before its end)
        const double half = segTick_ + (double(sample) + stepSamples_ / 2 - double(segSample_)) * bpm_ * kMidiPpq /
                                           (60.0 * rate_);
        o.drumOff = jsRound(half);
    }
    notes_[size_t(track)].push_back(ymio::smfNoteOn(o.tick, 0, key, o.velocity));
}

// A percussion note ends at its half step at the latest; every note lasts one tick at least.
void MidiExportCapture::close(int voice, uint64_t sample) {
    Open& o = open_[size_t(voice)];
    if (!o.on) return;
    int64_t off = jsRound(tickAt(sample));
    if (o.drumOff >= 0) off = std::min(off, o.drumOff);
    off = std::max<int64_t>(off, int64_t(o.tick) + 1);
    notes_[size_t(o.track)].push_back(ymio::smfNoteOff(uint32_t(off), 0, o.key));
    o.on = false;
}

void MidiExportCapture::closeAll(uint64_t sample) {
    for (int v = 0; v < Engine::kVoices; ++v) close(v, sample);
}

void MidiExportCapture::feed(std::span<const Engine::SeqLogRecord> log) {
    for (const Engine::SeqLogRecord& r : log) {
        const int v = r.voice;
        const bool voice = v >= 0 && v < Engine::kVoices;
        switch (r.op) {
        case '@':
            stepSamples_ = r.y;
            // The tempo meta event holds microseconds per quarter note on 3 bytes. The segment takes the tempo of the
            // rounded value, so that the ticks follow the tempo written.
            if (r.bpm > 0) {
                const auto us = uint32_t(std::clamp<int64_t>(jsRound(60e6 / r.bpm), 1, 0xFFFFFF));
                if (us != us_) {  // new segment of the tempo map
                    segTick_ = tickAt(r.sample);
                    segSample_ = r.sample;
                    us_ = us;
                    bpm_ = 60e6 / us;
                    tempo_.push_back(ymio::smfTempo(uint32_t(std::max<int64_t>(0, jsRound(segTick_))), us));
                }
            }
            break;
        case 'T':
            if (!voice || r.track < 0 || r.track >= kTracks) break;
            // A new attack ends the previous note of the voice. The logged level includes the track level in
            // 3 channels: divided by it, it gives VOL / 15 back.
            close(v, r.sample);
            slideTo_[size_t(v)] = -1;
            start(v, r.track, keyFor(r.track, r.x),
                  int(jsRound(r.y / std::max(gain_[size_t(r.track)], 1e-9) * 127)), r.sample);
            break;
        case 'K':
        case 'R':
        case 'O':
            if (!voice) break;
            close(v, r.sample);
            slideTo_[size_t(v)] = -1;
            break;
        case 'S':
            if (voice) slideTo_[size_t(v)] = int(std::clamp<int64_t>(jsRound(r.x), 0, 127));
            break;
        case 'L':  // arrival of a slide: the arrival note, at the accent logged in x (16 to 64 channels)
            if (voice && open_[size_t(v)].on && slideTo_[size_t(v)] >= 0 && !drum_[size_t(open_[size_t(v)].track)] &&
                slideTo_[size_t(v)] != open_[size_t(v)].key) {
                // In 16 to 64 channels the arrival note takes its velocity from the record's z; otherwise it keeps the
                // velocity of the note it replaces.
                const Open o = open_[size_t(v)];
                close(v, r.sample);
                start(v, o.track, slideTo_[size_t(v)], studio_ ? int(jsRound(r.x * 127)) : o.velocity, r.sample);
            }
            if (voice) slideTo_[size_t(v)] = -1;
            break;
        case 'N':  // pitch changed without attack (held arpeggio or one that returns to its base)
            if (voice && open_[size_t(v)].on && !drum_[size_t(open_[size_t(v)].track)]) {
                const Open o = open_[size_t(v)];
                const int key = int(std::clamp<int64_t>(jsRound(r.x), 0, 127));
                if (key != o.key) {
                    close(v, r.sample);
                    start(v, o.track, key, o.velocity, r.sample);
                }
            }
            break;
        case 'U':  // Note-off entry of the Song: everything is released
        case '!':  // stop
            closeAll(r.sample);
            break;
        default: break;
        }
    }
}

void MidiExportCapture::finish(uint64_t endSample) { closeAll(endSample); }

int MidiExportCapture::tracks() const noexcept {
    int n = 0;
    for (const auto& e : notes_) n += e.empty() ? 0 : 1;
    return n;
}

bool MidiExportCapture::hasNotes(int track) const noexcept {
    return track >= 0 && track < kTracks && !notes_[size_t(track)].empty();
}

std::vector<uint8_t> MidiExportCapture::file(int only) const {
    std::vector<std::vector<ymio::SmfEvent>> out;
    std::vector<ymio::SmfEvent> head;
    // SMF writes the denominator as a power of two: another denominator gets no time signature.
    if (sigDen_ > 0 && (sigDen_ & (sigDen_ - 1)) == 0) head.push_back(ymio::smfTimeSignature(0, sigNum_, sigDen_));
    if (tempo_.empty()) head.push_back(ymio::smfTempo(0, uint32_t(jsRound(60e6 / bpm_))));
    head.insert(head.end(), tempo_.begin(), tempo_.end());
    out.push_back(std::move(head));
    // Melodic tracks take channels 1 to 9 then 11 to 16 in order (the last ones share channel 16).
    int mch = 0;
    for (int t = 0; t < kTracks; ++t) {
        if (notes_[size_t(t)].empty()) continue;
        const bool drum = drum_[size_t(t)];
        const int ch = drum ? 9 : (mch == 9 ? ++mch : mch);  // channel 10: GM percussion
        if (!drum) mch = std::min(15, mch + 1);
        if (only >= 0 && t != only) continue;  // MIDI track: the channel counted, the track left out
        std::vector<ymio::SmfEvent> ev = notes_[size_t(t)];
        for (ymio::SmfEvent& e : ev) e.bytes[0] = uint8_t((e.bytes[0] & 0xF0) | ch);
        // At the same tick, note offs (0x80) come before note ons (0x90): a note repeated at once is not cut by the
        // end of the previous one.
        std::stable_sort(ev.begin(), ev.end(), [](const ymio::SmfEvent& a, const ymio::SmfEvent& b) {
            return a.tick != b.tick ? a.tick < b.tick : (a.bytes[0] & 0xF0) < (b.bytes[0] & 0xF0);
        });
        ev.insert(ev.begin(), ymio::smfTrackName(0, name_[size_t(t)]));
        out.push_back(std::move(ev));
    }
    return ymio::writeSmf(kMidiPpq, out);
}

std::optional<MidiExport> exportMidi(OfflineRender::Source source, const ParamValues& values,
                                     const NonParamState& extras, const std::atomic<bool>* cancel, int onlyTrack) {
    // The rate of the render only sets the time resolution of the note positions.
    constexpr uint32_t kRate = 48000;
    // The pattern with tracks of their own lengths (polymetry): played until they all meet again, as a Song
    // of that pattern repeated (64 times at most).
    std::optional<NonParamState> unfolded;
    if (source == OfflineRender::Source::Pattern) {
        const ymseq::Project& pr = extras.seq;
        const long long n = pr.realignSteps(extras.global.resolution);
        const int steps = std::max(1, pr.steps());
        if (n > steps && n % steps == 0 && n / steps <= 64) {
            unfolded = extras;
            ymseq::SongEntry e;
            e.pat = pr.current;
            e.rep = int(n / steps);
            unfolded->seq.song.entries = {e};
            source = OfflineRender::Source::Song;
        }
    }
    OfflineRender render(source, kRate, values, unfolded ? *unfolded : extras);
    MidiExportCapture capture(render.values(), render.extras(), kRate);
    const auto max = uint64_t(kOfflineMaxSeconds * kRate);
    MidiExport out;
    while (!render.finished()) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return std::nullopt;
        if (render.position() >= max) {
            out.truncated = true;
            break;
        }
        const uint32_t n = render.advance(uint32_t(std::min<uint64_t>(OfflineRender::kChunk, max - render.position())));
        capture.feed(render.log());
        if (n == 0 && !render.finished()) break;  // no progress: stop rather than loop
    }
    capture.finish(render.position());
    out.bytes = capture.file(onlyTrack);
    out.tracks = onlyTrack >= 0 ? (capture.hasNotes(onlyTrack) ? 1 : 0) : capture.tracks();
    out.seconds = double(render.position()) / kRate;
    return out;
}

}  // namespace stym::plugin
