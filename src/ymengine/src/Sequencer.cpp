// STYM2149 — ymengine: playback of the sequencer tracks
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Transcription of the sequencer of the worklet (seqTick, swingF, laneStep, laneTrigger, polyTrigger, armSlide,
// armArpSlide, reshapeSlide, laneArpTick, cndPass, the pattern queue and the MIDI clock messages) and of the Song
// walk of the page (songArm, songOnWrap, songOnPa), which moves to the audio thread. The countdowns (gate, CUT, RTG,
// track arpeggios) are in host samples, as in the prototype; what they trigger is dated at the cycle of the sample
// (at()). Deliberate deviations.
#include <bit>
#include <bitset>
#include <cmath>
#include <limits>
#include <numeric>

#include "EngineImpl.h"

namespace stym::ymengine {

namespace {
constexpr double kNoPan = std::numeric_limits<double>::quiet_NaN();
// Lag of the track countdowns caught up at the latest after 2^30 samples (dt of laneSample on 32 bits).
constexpr int64_t kMaxLaneLag = int64_t(1) << 30;

// Division rounded towards minus infinity, and a modulo always in [0, b) (b > 0): step counts can be negative
// before the start of the playback.
int64_t floorDiv(int64_t a, int64_t b) noexcept { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int64_t modPos(int64_t a, int64_t b) noexcept {
    const int64_t r = a % b;
    return r < 0 ? r + b : r;
}
// 32-bit mix (lowbias32) of the draws tied to the playback position.
uint32_t mix32(uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
// xorshift32 (13, 17, 5) step of state s, as a value in [0, 1).
double xorshiftUnit(uint32_t& s) noexcept {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return double(s) / 4294967296.0;
}
// Track put back at rest (stop, track switched off); full: also the chord voices and the slides of the arpeggio.
void clearLane(LaneState& L, bool full) noexcept {
    L.offIn = L.cutIn = 0;
    L.drumOver = false;
    L.arpNote = -1;
    L.tiedHold = L.slidePend = L.digiSlide = false;
    L.rtLeft = 0;
    L.vibOff = false;  // the track's vibrato again
    L.vibStart = 0;
    L.lfoOff = L.modOff = L.arp = false;  // its LFO and table, no arpeggiator (items 142 to 144)
    L.modTab = 0;
    L.switchLane = nullptr;
    L.vg = false;  // no Gxx glide left for the previews after a Stop (bug review 26/11/2026)
    L.digiKit = 0;
    L.envIn = 0;
    // Step effects: no slide, fine tune nor shape any more; no step delayed nor cut to come.
    L.volSpeed = L.envSpeed = L.noiseSpeed = 0;
    L.fine = 0;
    L.sidDepth = 0;  // sxx, dxx
    L.centsB = 0;
    L.shape = 0;
    L.offset = 0;
    L.insert = L.send = -1;  // the Insert and the Send of the track, its effects
    L.fxSlot = L.masterSlot = 0;
    L.volMode = -1;  // vxx: the track's own step volume
    L.delayIn = L.cutCmdIn = 0;
    L.ownStep = -1;
    for (LaneState::Sub& u : L.sub) u.in = 0;
    L.fineLate = false;
    L.shapeLate = false;
    if (full) {
        L.arpGl = L.arpGlN = L.arpGlLeft = 0;
        L.arpGlNow = 0;
        L.polyLeft.fill(0);
        L.polyOff.fill(0);
        for (auto& sp : L.strum) sp.in = 0;
    }
}
}  // namespace

using Impl = Engine::Impl;

// Renders the slice [rSeg, rI) of the block first, so that what the caller does next applies from the current
// sample.
uint64_t Impl::at() noexcept {
    if (rOut && rSeg < rI) {
        flush(*rOut, rSeg, rI);
        rSeg = rI;
    }
    return eventCycle();
}

// One record of the sequencer log (Engine::setSeqLog), dated at the sample being rendered; dropped once the capacity
// the caller reserved is full (no allocation on the audio thread).
void Impl::seqLogPush(char op, int voice, int a, int b, double x, double y, double z, int track, double bpm,
                      int entry) noexcept {
    if (seqLog && seqLog->size() < seqLog->capacity())
        seqLog->push_back({rStart + rI, op, int16_t(voice), a, b, x, y, z, int16_t(track), bpm, int16_t(entry)});
}

// ---------------------------------------------------------------------------------------------------- Data
const SeqLane& Impl::seqLane(int track) const noexcept {
    if (seqData && seq.session) {  // the track's clip
        const int p = seq.clip[size_t(track)];
        if (p < 0) return emptySeqLane();
        const auto& l = seqData->patterns[size_t(std::min(int(p), kSeqPatterns - 1))].lanes[size_t(track)];
        return l ? *l : emptySeqLane();
    }
    if (!seqData || seq.pattern >= kSeqRestPattern) return emptySeqLane();  // Rest or NoteOff entry
    int pattern = seq.pattern;
    // Per-track variation of the Song entry played: another pattern's lane, or nothing.
    if (songActive() && seq.songPos >= 0 && seq.songPos < int(seqData->song.size()))
        for (const auto& [t, p] : seqData->song[size_t(seq.songPos)].tracks)
            if (t == track) {
                if (p < 0) return emptySeqLane();
                pattern = p;
                break;
            }
    const auto& l = seqData->patterns[size_t(std::clamp(pattern, 0, kSeqPatterns - 1))].lanes[size_t(track)];
    return l ? *l : emptySeqLane();
}

// The lane track i plays after the end of lane l (its pattern's or clip's): the next Song entry's with its variation,
// the clip queued on it in the Session view, otherwise l again (bug review 26/11/2026, the look-ahead
// of the ties read the queued pattern's own lane).
const SeqLane& Impl::nextSeqLane(int track, const SeqLane& l) const noexcept {
    if (!seqData || tracks[size_t(track)].seq.length > 0) return l;
    if (seq.session) {
        const int n = seq.clipNext[size_t(track)];
        if (n == SeqState::kNoClip) return l;
        if (n < 0) return emptySeqLane();
        const auto& q = seqData->patterns[size_t(std::min(n, kSeqPatterns - 1))].lanes[size_t(track)];
        return q ? *q : emptySeqLane();
    }
    if (seq.queued < 0) return l;
    if (seq.queued >= kSeqRestPattern) return emptySeqLane();
    int pattern = seq.queued;
    if (songActive() && seq.songQueued >= 0 && seq.songQueued < int(seqData->song.size()))
        for (const auto& [t, p] : seqData->song[size_t(seq.songQueued)].tracks)
            if (t == track) {
                if (p < 0) return emptySeqLane();
                pattern = p;
                break;
            }
    const auto& q = seqData->patterns[size_t(std::clamp(pattern, 0, kSeqPatterns - 1))].lanes[size_t(track)];
    return q ? *q : emptySeqLane();
}

// Length in steps of a pattern (1 to kSeqSteps), or of the silent pattern of a Rest / NoteOff entry.
int Impl::patternSteps(int pattern) const noexcept {
    if (pattern >= kSeqRestPattern) return std::clamp(pattern - kSeqRestPattern, 1, kSeqSteps);
    if (!seqData) return 16;
    return std::clamp(seqData->patterns[size_t(std::clamp(pattern, 0, kSeqPatterns - 1))].steps, 1, kSeqSteps);
}

// Own length of the track (polymetry), otherwise that of the pattern (in the track's own steps when they have a
// division of their own).
int Impl::trackLen(int track) const noexcept {
    const int plen = tracks[size_t(track)].seq.length;
    if (plen > 0) return std::min(plen, kSeqSteps);
    const int len = seq.session && seq.clip[size_t(track)] >= 0 ? patternSteps(seq.clip[size_t(track)]) : seq.len;
    int p = 1, q = 1;
    if (trackDiv(track, p, q)) return seqDivisionSteps(len, p, q);
    return len;
}

// The track has a division of its own (polymetry 2): one of its steps lasts p / q steps of the Song.
bool Impl::trackDiv(int track, int& p, int& q) const noexcept {
    return seqDivision(std::min<int>(global.resolution, kSeqResolutions - 1), tracks[size_t(track)].seq.division, p, q);
}

// Step that the track plays: the steps since the start in its length, as the prototype counts them (a track with its
// own length loops on its own across the patterns; a pattern picked by hand runs on from the step count);
// in the Song, a track without its own length plays each entry from its step 0, whatever the lengths of the patterns
// before it.
int Impl::trackStep(int track) const noexcept {
    int p = 1, q = 1;
    if (trackDiv(track, p, q)) return std::max(0, lanes[size_t(track)].ownStep);
    // In the Session view, its clip from the step it was launched at, as in Live (with its own length too:
    // the clip's clock, not the pattern's or the Song's, Indus 17/11/2026).
    // Its phase: the loop shifted by that many of its steps.
    const int ph = tracks[size_t(track)].seq.phase;
    // In the Session view the phase is the clip's loop start (R-1.6, Indus, 25/11/2026 14:56): the clip plays
    // from it and loops between it and its end, the steps before it no longer play.
    if (seq.session) {
        const int len = trackLen(track), from = clipStart(track);
        return from + int(modPos(seq.stepAbs - seq.clipFrom[size_t(track)], len - from));
    }
    const int plen = tracks[size_t(track)].seq.length;
    if (plen <= 0 && songActive()) return ph ? int(modPos(seq.step + ph, trackLen(track))) : seq.step;
    return int(modPos(seq.stepAbs - (plen > 0 ? trackBase(track) : 0) + ph, trackLen(track)));
}

// In the Session view, the first step of the track's clip loop: its phase, inside its length.
int Impl::clipStart(int track) const noexcept {
    return std::clamp<int>(tracks[size_t(track)].seq.phase, 0, std::max(0, trackLen(track) - 1));
}

// Where the loop of a track with its own length starts again: the Play (0), the start of the Song's entry
// played, or that of the pattern played.
int64_t Impl::trackBase(int track) const noexcept {
    switch (SeqRestart(tracks[size_t(track)].seq.restart)) {
    case SeqRestart::SongEntry: return songActive() ? seq.entryFrom : 0;
    case SeqRestart::Pattern: return seq.stepAbs - seq.step;  // each start of the pattern, its repeats too
    default: return 0;
    }
}

// Absolute note of the voice (0 = root, 1 to kSeqChordVoices = chord voices; 1-5 earlier) at step s, -1 if
// nothing (chanPayload, polyAbs).
// Drums: (octave of the track + 1) × 12 + row, OCT and TON transposing the hit.
double Impl::seqNote(const SeqLane& l, int track, int voice, int s) const noexcept {
    const int rel = voice == 0 ? l.pat[size_t(s)] : l.vpat[size_t(voice - 1)][size_t(s)];
    if (rel < 0) return -1;
    const TrackSeq& ts = tracks[size_t(track)].seq;
    if (isDrum(tracks[size_t(track)].patch.generator)) return (ts.octave + 1) * 12 + rel;
    const int code = voice == 0 ? l.oct[size_t(s)] : l.voct[size_t(voice - 1)][size_t(s)];
    // The transposition of the Song entry played, melodic tracks only.
    int tr = 0;
    if (songActive() && seq.songPos >= 0 && seq.songPos < int(seqData->song.size()))
        tr = seqData->song[size_t(seq.songPos)].transpose;
    const int n = (seqOctave(code, ts.octave) + 1) * 12 + rel;
    return tr ? std::clamp(n + tr, 0, 127) : n;
}

// Tempo played now, by priority: the host's in Host sync, a Txx / BPM-row command, the Song's tempo curve, the Song
// entry's own tempo, then the song tempo (GlobalParams::tempo).
double Impl::seqBpm() const noexcept {
    if (global.seqClock == SeqClock::Host) return std::max(1.0, host.bpm);  // tempo of the host, Song blocks included
    if (seq.cmdBpm > 0) return seq.cmdBpm;  // Txx
    if (curveBpm > 0 && songActive()) return curveBpm;  // the Song's tempo curve: under the BPM row's commands
    if (songActive()) {
        const auto& e = seqData->song[size_t(std::clamp<int>(seq.songPos, 0, int(seqData->song.size()) - 1))];
        if (e.bpm > 0) return e.bpm;
    }
    return std::max(1.0, global.tempo);
}

// Steps per quarter note and half MIDI pulses per step of the current resolution (kStepsPerBeat, kHalfPulsesPerStep).
double Impl::stepsPerBeat() const noexcept { return kStepsPerBeat[std::min<size_t>(global.resolution, kSeqResolutions - 1)]; }
int Impl::halfPulsesPerStep() const noexcept {
    return kHalfPulsesPerStep[std::min<size_t>(global.resolution, kSeqResolutions - 1)];
}

// Host samples of xx replay ticks (VBL frames), at the tempo scale of the rows (Engine::setTempoScale).
double Impl::tickSamples(int xx) const noexcept {
    return double(xx) * double(hostRate()) / vblHzD() / rowScale();
}

// Ticks cadence (tracker style) in force: chosen, and not overridden by Host sync. A row then lasts Speed ticks plus
// the groove's ticks for its step (lineTicks), counted in half pulses by lineHalves like the BPM cadence.
bool Impl::ticksTiming() const noexcept { return global.timing == SeqTiming::Ticks && global.seqClock != SeqClock::Host; }
// The replay tick of cycle c since the first step of the Play, as the replay routine counts its calls: in
// Ticks timing on the internal clock, the ticks of the rows played plus those of the row in progress; otherwise the
// VBL frames gone by, a start within a sample of a frame taken on it and any other on the next (the routine starts a
// step on a whole frame). 0 while nothing plays.
uint64_t Impl::tickNow(uint64_t c) const noexcept {
    if (!seq.on) return 0;
    if (ticksTiming() && global.seqClock == SeqClock::Internal)
        return seq.tickPos + uint64_t(std::max<long long>(0, std::llround(seq.phase + seq.lead)));
    const double frames = double(c - std::min(c, seq.startC)) * double(vblMilli()) / (clock().hz() * 1000.0);
    const double slack = vblHzD() / double(std::max<uint32_t>(1, hostRate())) + 1e-9;
    return uint64_t(std::max(0.0, std::ceil(frames - slack)));
}
// Frames played, once the sample g is played: the clock of the replay ticks moves on by the samples counted
// since the last call (those of a hold are not). At the sample where a tick's frames are due (its steps came a sample
// before), the frames the routine skips after that tick are held.
void Impl::frameClockRun(uint64_t g) noexcept {
    FrameClock& f = frameClk;
    const uint64_t sr = uint64_t(std::max<uint32_t>(1, hostRate()));
    const uint32_t dt = uint32_t(std::clamp<uint64_t>(g + 1 - std::min(f.from, g), 1, sr));
    f.from = g + 1;
    if (f.c0 == kNever) {  // the sample of the Play's first step, or the first one counted: tick 0
        f.c0 = pendingCycle();
        f.heldC = 0;
    } else {
        const double y = vblHzD() / double(sr) * dt - f.low;
        const double sum = f.phase + y;
        f.low = (sum - f.phase) - y;
        f.phase = sum;
        while (f.phase >= 1 - 1e-9) {
            f.phase -= 1;
            ++f.tick;
            f.done = false;
        }
    }
    if (f.done) return;
    f.done = true;
    if (const uint64_t skipped = global.frameOfTick(f.tick + 1) - global.frameOfTick(f.tick) - 1) frameHold(skipped);
}

// Holds the replay for `frames` VBL frames from the sample after the current one. What the tick plays first: the
// events of the voices up to where a recorder takes the tick's frame (a sample past the frame, less a cycle), so that
// the frames held are the tick's; what falls later within the tick (a gate that is not a whole number of ticks, the
// fade of a release) comes after the hold, where the routine plays it. Then every date of the voices and of the
// tracks moves by the frames held; the timers of the effects keep theirs.
void Impl::frameHold(uint64_t frames) noexcept {
    FrameClock& f = frameClk;
    const uint64_t sr = uint64_t(std::max<uint32_t>(1, hostRate())) * 1000, vbl = vblMilli();
    const uint64_t before = f.held * sr / vbl, beforeC = periodCyclesMilli(f.held, vbl);
    f.held += frames;
    const uint64_t hs = f.held * sr / vbl - before, hc = periodCyclesMilli(f.held, vbl) - beforeC;
    if (!hs) return;
    lanesCatchUp();
    at();  // the voices computed up to this sample
    if (!studio()) {
        const uint64_t slack = chips[0].cycleAtSample(1001) - chips[0].cycleAtSample(1000) - 1;  // (as the recorder's)
        const uint64_t end = f.c0 + periodCyclesMilli(f.tick, vbl) + f.heldC + slack + 1;
        const int nc = chipCount();
        for (int k = 0; k < nc; ++k) advanceChip(k, end);
        for (size_t vi = size_t(3 * nc); vi < voices.size(); ++vi) {  // (the DMA tracks' voices)
            Voice& v = voices[vi];
            while (v.on && v.nextEvent() < end) processDue(v, v.nextEvent());
        }
    }
    f.heldC += hc;
    const auto move = [&](uint64_t& t) {
        if (t != kNever) t += hc;
    };
    const auto voice = [&](Voice& v) {
        if (!v.smoothAdsr()) {  // (a smooth ADSR is read at every sample: it keeps its time)
            move(v.aT);
            move(v.stageEnd);
            move(v.stageAt);
        }
        move(v.glideStart);
        move(v.nextGlide);
        move(v.vblStart);
        move(v.nextVbl);
        move(v.vblNominal);
        move(v.vblWait);
        move(v.fadeStart);
        move(v.nextFade);
    };
    for (Voice& v : voices) voice(v);
    for (Voice& v : held) voice(v);
    f.left = hs;
    f.frozen = global.seqClock == SeqClock::Internal;
    if (!f.frozen) return;
    for (LaneState& L : lanes) {
        move(L.vgStart);
        move(L.envCurve.start);
        move(L.noiseCurve.start);
    }
    move(seq.startC);
    tickAnchorS += hs;
    for (EchoNote& e : echoes) {
        if (!e.id) continue;
        e.start += hs;
        if (e.end != kNever) e.end += hs;
    }
    if (echoDue != kNever) echoDue += hs;
}

int Impl::lineTicks(int step) const noexcept {
    const int n = std::clamp<int>(global.grooveLength, 1, kGrooveSteps);
    return std::clamp(seq.speed, 1, kSpeedMax) + std::min<int>(global.groove[size_t(modPos(step, n))], kGrooveMax);
}
int Impl::lineHalves(int step) const noexcept { return ticksTiming() ? 2 * lineTicks(step) : halfPulsesPerStep(); }
// With the MIDI clock, a resolution of an odd number of half pulses per step (1/64: 3) needs the half pulses
// counted; otherwise whole pulses suffice.
bool Impl::seqHalves() const noexcept {
    return global.seqClock == SeqClock::Midi && !ticksTiming() && halfPulsesPerStep() % 2 != 0;
}

// Swing of the prototype: 50 % = straight, 66 % = triplet shuffle, 75 % at most; ignored with the MIDI clock.
double Impl::swingFactor(int step) const noexcept {
    if (global.seqClock == SeqClock::Midi) return 1;
    const double a = swingAmount();
    return step % 2 == 0 ? a : 2 - a;
}
// Swing as a step-length factor, 1 (50 %) to 1.5 (75 %).
double Impl::swingAmount() const noexcept { return std::clamp(global.swing, 50.0, 75.0) / 50; }

// Host sync: start of step k in quarter notes (the swing lengthens the even steps and shortens the odd ones), and
// step played at a position (-1 before the start).
double Impl::stepPpq(int64_t k) const noexcept {
    const int64_t pair = floorDiv(k, 2);
    return (double(pair) * 2 + (modPos(k, 2) ? swingAmount() : 0)) / stepsPerBeat();
}
int64_t Impl::stepAt(double ppq) const noexcept {
    if (!(ppq >= 0)) return -1;
    const double u = ppq * stepsPerBeat();
    const int64_t pair = int64_t(std::floor(u / 2));
    return 2 * pair + (u - 2.0 * double(pair) >= swingAmount() ? 1 : 0);
}

// Draw tied to the playback position: the absolute step, a track or voice index and a salt that keeps the
// uses apart (1: CND, 2: Random track arpeggio, 3: seed of the slide armed by SLD, 4: seed of a slide reshaped by
// SLC), with the seed of the engine.
uint32_t Impl::seqHash(int64_t stepAbs, int a, uint32_t salt) const noexcept {
    return mix32(uint32_t(uint64_t(stepAbs)) * 0x9E3779B1u + uint32_t(a) * 0x85EBCA77u + salt * 0xC2B2AE3Du +
                 uint32_t(config.seed));
}

// CND: the step only plays if its condition passes (current cycle of the track, or draw tied to the step).
// The loop of the lane that CND counts (bug review 26/11/2026): a track of a division of its own counts its own
// steps (divRow), a clip of the Session view its loops from its launch; otherwise the steps of the sequencer.
int64_t Impl::cndCycle(int track, int len) const noexcept {
    int p = 1, q = 1;
    if (trackDiv(track, p, q)) return lanes[size_t(track)].ownPass;
    if (seq.session && seq.clip[size_t(track)] >= 0 && tracks[size_t(track)].seq.length <= 0)
        return floorDiv(seq.stepAbs - seq.clipFrom[size_t(track)], std::max(1, len - clipStart(track)));
    return floorDiv(seq.stepAbs, std::max(1, len));
}

bool Impl::cndPass(int cv, int64_t cycle, int track) const noexcept {
    const double r = double(seqHash(seq.stepAbs, track, 1)) / 4294967296.0;
    switch (cv) {
    case 1: return (cycle & 1) == 0;  // 1:2
    case 2: return (cycle & 1) == 1;  // 2:2
    case 3: return (cycle & 3) == 0;  // 1:4
    case 4: return (cycle & 3) == 3;  // 4:4
    case 5: return r < 0.25;
    case 6: return r < 0.5;
    case 7: return r < 0.75;
    default: return true;
    }
}

// Level given to the voice for a step VOL (0-15): level of the track × VOL / 15, in the order of computation of the
// prototype (the 4-bit volume depends on it in 3-channel mode); in 32-channel mode, the level of the track applies
// live (mixer) and the voice only receives the accent.
double Impl::seqLevel(int track, double vol) const noexcept {
    // The track's volume in the Song entry played: the VOL value scaled and rounded, as the exports bake it.
    if (songActive() && seq.songPos >= 0 && seq.songPos < int(seqData->song.size()))
        for (const auto& [t, pct] : seqData->song[size_t(seq.songPos)].volume)
            if (t == track) {
                vol = std::round(vol * pct / 100.0);
                break;
            }
    // A DMA track in 3-channel mode takes its level from the mixer, as in 32-channel mode.
    return (studio() || dmaTrack(track) ? 1.0 : std::clamp(tracks[size_t(track)].mix.level, 0.0, 1.0)) * vol / 15.0;
}

// Subtracted volume (Settings > Step volume): the melodic tracks of the 3-channel modes; the track's own Step
// volume first.
bool Impl::volSubtracts(int track) const noexcept {
    const int8_t cmd = lanes[size_t(track)].volMode;  // a vxx of the track first
    const bool sub = cmd >= 0 ? cmd == kVolModeSubtracted : stepVolSubtracts(global.volSubtract, tracks[size_t(track)].seq.stepVol);
    return sub && !studio() && !dmaTrack(track) && !isDrum(tracks[size_t(track)].patch.generator);
}
// The steps that VOL (0-15) takes off each frame of the notes of the track: 15 - VOL, the VOL scaled first by the
// track's volume in the Song entry played, as seqLevel does.
uint8_t Impl::seqSub(int track, double vol) const noexcept {
    if (!volSubtracts(track)) return 0;
    if (songActive() && seq.songPos >= 0 && seq.songPos < int(seqData->song.size()))
        for (const auto& [t, pct] : seqData->song[size_t(seq.songPos)].volume)
            if (t == track) {
                vol = std::round(vol * pct / 100.0);
                break;
            }
    return uint8_t(15 - std::clamp(int(std::lround(vol)), 0, 15));
}

// --------------------------------------------------------------------------------------------- Transport
void Impl::resetSeq() noexcept {
    const int pattern = seq.pattern;
    seq = SeqState{};
    seq.pattern = pattern;
    seq.len = patternSteps(pattern);
    seq.step = seq.len - 1;
    // 48 pulses per second (24 per quarter note at 120 BPM) until the MIDI clock measures the real duration.
    seq.spt = double(std::max<uint32_t>(1, hostRate())) / 48;
    lanes.fill(LaneState{});
    laneLag = laneDue = 0;
    laneArps = 0;
    panStep.fill(kNoPan);
    stepInsert.fill(kNoPan);  // no FX / SND step value: the tracks' own Insert and Send
    stepSend.fill(kNoPan);
    fxSlotNow.fill(0);  // no Yxx effects slot playing
    masterSlotNow = 0;
    hostPulse = kNoPulse;
    halfPulseIn = 0;
    clockChanged = false;
    click = Click{};
    clickCount = 0;
}

// Tracks put back at rest (stop); full: also the chord voices and the slides of the arpeggio.
void Impl::clearLanes(bool full) noexcept {
    lanesCatchUp();
    for (LaneState& L : lanes) clearLane(L, full);
}

// Track switched off (laneOn 1 → 0 of the prototype's chan message: killLane, offIn and arpNote cleared). Its steps
// no longer run (laneStep), so nothing would end a note held by TIE or SLD, the chord voices of several steps, the
// retriggers (RTG) or the arpeggio of the step: its sequencer voices are released and the track put back at rest,
// as on Stop. In 3 channels, the voice of the channel is released only if it plays this track.
void Impl::laneOff(int i, uint64_t c) noexcept {
    lanesCatchUp();
    forLaneVoices(i, [&](int vi, Voice& v) {
        if (v.tag == VoiceTag::Sequencer) {
            killLane(vi, false, c);
        } else if (!v.fading() && v.stage != 4) {  // chord voice (32-channel)
            relVoice(v, 64, c);
            seqLogPush('R', vi);
            touch(vi, c);
        }
    });
    clearLane(lanes[size_t(i)], true);
}

// Play (Engine::seqPlay) at cycle c: from Song entry `from` (-1: the Song's start or its resume point), from step
// fromStep - 1 of the pattern (0: its start), or where the last Stop left the Song (resume). No effect while playing
// or in the Synth view.
void Impl::seqStart(uint64_t c, int from, int fromStep, bool resume) noexcept {
    if (seq.on || !global.sequencer) return;  // Synth view: no patterns
    restartLfoRuns(c);  // free LFOs from the start of the playback
    // Played from a Song entry (the Song window, the YM Player): the Session view's clips give way to the Song
    // (Indus, 18/11/2026 04:44).
    if (from >= 0 && seq.session) sessionOff();
    // A Session whose clips were all stopped (Stop All) and none waits: Play goes back to the arrangement, the Song or
    // the pattern (Indus, 10/12/2026 03:01, « Quand on a fait un Stop All dans Session, Song ne fonctionne
    // plus »; the Song stayed off until the Arrangement button).
    if (seq.session) {
        bool any = false;
        for (int t = 0; t < kTracks && !any; ++t)
            any = seq.clip[size_t(t)] >= 0 || seq.clipNext[size_t(t)] >= 0;
        if (!any) sessionOff();
    }
    const bool song = songActive();
    if (song) {
        songLoopReset();
        // From an entry (YM Player): the first playable one from it, a jump being passed; none: the first.
        const auto& entries = seqData->song;
        int pos = songFirst;
        for (int k = std::max(from, 0); from >= 0 && k < int(entries.size()); ++k)
            if (entries[size_t(k)].kind != SeqSongKind::Loop) {
                pos = k;
                break;
            }
        // Play takes up the Song where the last Stop left it, a jump entry or a shorter Song excepted.
        resume = resume && from < 0 && seq.resumeOk && seq.resumePos < int(entries.size()) &&
                 entries[size_t(seq.resumePos)].kind != SeqSongKind::Loop;
        if (resume) pos = seq.resumePos;
        // A pass of a jump's section taken up where it was: only the jumps left (bug review 26/11/2026).
        if (resume && seq.resumeLoopAt > pos && seq.resumeLoopAt < int(entries.size()) &&
            entries[size_t(seq.resumeLoopAt)].kind == SeqSongKind::Loop && songLoopTarget(seq.resumeLoopAt) >= 0 &&
            songLoopTarget(seq.resumeLoopAt) <= pos) {
            seq.loopAt = seq.resumeLoopAt;
            seq.loopCount = std::clamp<int>(seq.resumeLoopCount, 0, std::max<int>(1, entries[size_t(seq.loopAt)].repeats));
        }
        seq.songPos = pos;
        seq.pattern = songEntryPattern(pos);
        seq.queued = -1;
    } else if (seq.pattern >= kSeqRestPattern) {
        seq.pattern = restFallback();  // Song left on a Rest or NoteOff entry
    }
    seq.len = patternSteps(seq.pattern);
    seq.on = true;
    seq.countLeft = 0;  // no count-in unless the Play asks for one
    seq.paused = false;
    seq.resumeHeld = false;
    seq.step = seq.len - 1;
    seq.stepAbs = -1;
    seq.clipFrom.fill(0);
    seq.clipLoops.fill(0);  // the clips from their start
    // No launch step kept from the play before: its loop counted (non-regression review 27/11/2026, N2).
    seq.clipSetAt.fill(std::numeric_limits<int64_t>::min());
    seq.entrySeen = -1;  // the loops' restart point
    // From a step of the pattern (Shift+Space): the step before it is taken as played.
    if (!song && fromStep > 1 && fromStep <= seq.len) {
        seq.step = fromStep - 2;
        seq.stepAbs = fromStep - 2;
    }
    seq.phase = 1;
    seq.phaseLow = 0;
    seq.dur = 1;
    seq.tickPos = 0;
    seq.lead = 0;
    tickAnchorT = -1;
    frameClk.phase = frameClk.low = 0;  // the frames played are counted from the Play
    frameClk.tick = 0;
    frameClk.done = false;
    frameClk.c0 = kNever;
    seq.tickFirst = true;
    seq.speed = std::clamp<int>(global.speed, 1, kSpeedMax);
    curveSpeedSet = 0;  // the TK curve sets its value again
    seq.cmdBpm = 0;  // Play starts again from the tempo of the song
    int resumeRep = 0, resumeBpm = 0;
    if (song && resume) {  // from the step that the Stop cut, at the tempo of the BPM rows before it
        const int k = std::clamp(seq.resumeStep, 0, seq.len - 1);
        if (k > 0) seq.step = seq.stepAbs = k - 1;
        seq.resumeHeld = k > 0;
        seq.cmdBpm = resumeBpm = songTempoAt(seq.songPos, k - 1);
        resumeRep = std::clamp<int>(seq.resumeRep, 0, std::max<int>(1, seqData->song[size_t(seq.songPos)].repeats) - 1);
    }
    digiCmd = filledDigiCmd();  // and from the Digidrum channel of the settings, on every machine
    digiHxxRow = {};
    // and from the STE bass and treble of the settings, gliding if a command had changed them
    for (int k = 0; k < kMaxChips; ++k)  // of each machine
        if (toneBass[size_t(k)] != setBass[size_t(k)] || toneTreble[size_t(k)] != setTreble[size_t(k)])
            applyBoardTone(k, setBass[size_t(k)], setTreble[size_t(k)], true);
    lmc.fill(Lmc{});  // and from the TOS setting of the LMC1992
    seq.clockCount = lineHalves(seq.step) - clockWeight();
    for (LaneState& L : lanes) {
        L.polyDone = -1;  // start afresh on the chords
        L.vibOff = false;  // Play starts with the vibrato of the tracks
        L.vibStart = 0;
        L.vibOrigin = 0;  // and a cycle on Free run on its first step
        L.lfoOff = L.modOff = L.arp = false;  // their LFO and table, no arpeggiator (items 142 to 144)
        L.modTab = 0;
        L.switchLane = nullptr;
    }
    if (song) {
        songArm();
        // Set after songArm, which clears it for an entry with its own tempo (review 22/11/2026, R20).
        if (resume) seq.cmdBpm = resumeBpm;
        if (resumeRep > 0) {  // in a later repeat of the entry: the next one queued for its last repeat
            seq.songRep = resumeRep;
            if (seq.songQueued < 0 && resumeRep >= int(seqData->song[size_t(seq.songPos)].repeats) - 1)
                songQueueNext(seq.songPos + 1);
        }
    }
}

// Stop at cycle c: notes of the sequencer and chords released, the queued pattern applied, the Song's position kept
// for a resumed Play; `logged`: a '!' record in the sequencer log.
void Impl::seqHalt(uint64_t c, bool logged) noexcept {
    if (!seq.on) return;
    lanesCatchUp();
    seq.on = false;
    seq.paused = false;
    seq.loopFrom = seq.loopTo = -1;  // the loop of the Piano Roll's selection ends with the playback
    if (songActive()) {  // where Play takes the Song up; the end of a Song without loop: its start
        seq.resumeOk = true;
        seq.resumePos = seq.songPos;
        // Play starts again at the start of the pattern of the stopped entry; Pause keeps the exact step
        // (Indus 13/12/2026, in place of the step that kept). A Locate sets its own step after this.
        seq.resumeRep = 0;
        seq.resumeStep = 0;
        // The pass of a jump's section the entry plays: loopCount already counts a jump queued at its start.
        songResumeLoop(seq.songPos, seq.songPass);
    }
    heldOn.fill(false);
    if (seq.queued >= 0) applyQueue();
    killTag(VoiceTag::Sequencer, false, c);
    killTag(VoiceTag::Chord, false, c);  // the chord voices are released too
    clearLanes(true);
    dropStepPans(c);
    if (logged) seqLogPush('!', -1);
}

// Engine::seqSelectPattern: when stopped the pattern changes at once (at its last step, so that Play starts at 0);
// during playback it is queued for the end of the loop (applyQueue).
void Impl::selectPattern(int pattern) noexcept {
    pattern = std::clamp(pattern, 0, kSeqPatterns - 1);
    if (!seq.on) {
        seq.pattern = pattern;
        seq.queued = -1;
        seq.len = patternSteps(pattern);
        seq.step = seq.len - 1;
        return;
    }
    if (pattern != seq.pattern) {
        seq.queued = pattern;
        return;
    }
    // The pattern playing picked again: nothing picked by hand any more, but the Song's next entry stays queued, or
    // the Song would loop on this pattern (Indus, 23/11/2026, after a state applied or a pause, the Song
    // played its current pattern again and again).
    // The entry checked against the Song as it is now: it can have shrunk or moved under the queue (review 23/11/2026,
    // B2); a jump is never queued.
    const bool ok = global.songMode && seqData && seq.songQueued >= 0 && seq.songQueued < int(seqData->song.size()) &&
                    seqData->song[size_t(seq.songQueued)].kind != SeqSongKind::Loop;
    seq.queued = ok ? songEntryPattern(seq.songQueued) : -1;
}

// Pattern switch at step 0 (applyPatQ): the whole pattern, all rows included.
void Impl::applyQueue() noexcept {
    seq.pattern = seq.queued;
    seq.queued = -1;
    seq.len = patternSteps(seq.pattern);
    if (seq.step >= seq.len) seq.step = 0;
    seqLogPush('Q', -1, seq.pattern);
}

// Walk of the Song (page of the prototype), on the audio thread.
// Start of the current entry: its repeat count restarts; an entry played once queues the next one at once.
void Impl::songArm() noexcept {
    const auto& song = seqData->song;
    seq.songPos = std::clamp<int>(seq.songPos, 0, int(song.size()) - 1);
    if (song[size_t(seq.songPos)].bpm > 0) seq.cmdBpm = 0;  // an entry with its own tempo starts at it
    if (const int sp = song[size_t(seq.songPos)].speed; sp > 0) seq.speed = std::min(sp, kSpeedMax);  // its TK
    // The TK curve set again at the start of each entry and of each repeat, the entry's own TK winning on that line
    // (S-1: the rule the exports bake, Claude's choice PROPOSED).
    curveSpeedSet = 0;
    seq.entrySpeed = song[size_t(seq.songPos)].speed > 0;
    seq.songRep = 0;
    seq.songQueued = -1;
    seq.songWraps = false;
    seq.songPass = songPassOf(seq.songPos);  // before the next entry is queued, which can take the jump
    if (song[size_t(seq.songPos)].repeats <= 1) songQueueNext(seq.songPos + 1);
}

// Queues Song entry pos: its pattern (or a Rest's silent one) becomes the pattern played at the next wrap.
void Impl::songQueue(int pos) noexcept {
    seq.queued = songEntryPattern(pos);
    seq.songQueued = pos;
}

// End of one repeat of the current entry: the next entry is queued for the start of the last repeat.
void Impl::songOnWrap() noexcept {
    const auto& song = seqData->song;
    seq.songPos = std::clamp<int>(seq.songPos, 0, int(song.size()) - 1);
    if (song[size_t(seq.songPos)].bpm > 0) seq.cmdBpm = 0;  // each repeat too
    if (const int sp = song[size_t(seq.songPos)].speed; sp > 0) seq.speed = std::min(sp, kSpeedMax);
    curveSpeedSet = 0;  // S-1
    seq.entrySpeed = song[size_t(seq.songPos)].speed > 0;
    ++seq.songRep;
    if (seq.songRep >= int(song[size_t(seq.songPos)].repeats) - 1 && seq.songQueued < 0)
        songQueueNext(seq.songPos + 1);
}

// ------------------------------------------------------------------------------------- Session view
// Indus, 16/11/2026 16:17: a clip is the pattern of one track. Launched while stopped, it plays from the next Play;
// while playing, at the next start of the pattern played (the clock of the session: its length, as a pattern queued
// in the prototype). Entering the session, the tracks go on with the pattern they were playing. A scene (track -1)
// launches the pattern on every track.
void Impl::sessionLaunch(int track, int pattern, uint64_t c, bool flip) noexcept {
    (void)c;
    pattern = std::clamp(pattern, -1, kSeqPatterns - 1);
    if (!seq.session) {
        seq.session = true;
        // The tracks go on with the pattern playing; stopped, only the clip launched plays (Indus, 21/12/2026 08:39,
        // « quand rien n'est joué et qu'on clique sur un clip, cela ne devrait être que le clip qui est joué »).
        const int cur = seq.on && seq.pattern < kSeqPatterns ? seq.pattern : -1;
        for (int t = 0; t < kTracks; ++t) {
            seq.clip[size_t(t)] = int16_t(cur);
            seq.clipNext[size_t(t)] = SeqState::kNoClip;
            seq.clipFrom[size_t(t)] = seq.on ? sessionEntryFrom(t) : 0;
            seq.clipSetAt[size_t(t)] = std::numeric_limits<int64_t>::min();  // N2
        }
        seq.songQueued = -1;
        if (seq.queued >= kSeqPatterns) seq.queued = -1;
    }
    for (int t = track < 0 ? 0 : track; t < (track < 0 ? kTracks : std::min(track + 1, kTracks)); ++t) {
        const uint64_t bit = uint64_t(1) << t;
        if (seq.on) {
            seq.clipNext[size_t(t)] = int16_t(pattern);
            seq.clipNextFlip = flip ? seq.clipNextFlip | bit : seq.clipNextFlip & ~bit;
        } else {
            seq.clip[size_t(t)] = int16_t(pattern);
            seq.clipNext[size_t(t)] = SeqState::kNoClip;
            seq.clipFrom[size_t(t)] = 0;
            seq.clipSetAt[size_t(t)] = std::numeric_limits<int64_t>::min();  // stopped: set before any step (N2)
            seq.clipFlip = flip ? seq.clipFlip | bit : seq.clipFlip & ~bit;
            seq.clipNextFlip &= ~bit;
        }
    }
}

// Where the clock of track t's clip starts when the session begins, the track going on as it played: the start of
// the pattern played; with a length of its own, a start on a multiple of that length (of p × its length with a
// division of its own p / q), so that its step does not jump (Indus, 17/11/2026).
int64_t Impl::sessionEntryFrom(int t) const noexcept {
    const int plen = tracks[size_t(t)].seq.length;
    if (plen <= 0) return seq.stepAbs - seq.step;
    int p = 1, q = 1;
    const int64_t cycle = int64_t(trackDiv(t, p, q) ? p : 1) * std::min(plen, kSeqSteps);
    return seq.stepAbs - modPos(seq.stepAbs, cycle);
}

// Session view: the clips launched for this moment (clipNext) start on their tracks at cycle c. legatoOnly:
// only the clips that take over a clip playing, at its position.
void Impl::sessionApply(uint64_t c, bool legatoOnly) noexcept {
    const bool legato = seqData && seqData->sessionLegato;
    for (int t = 0; t < kTracks; ++t) {
        const int16_t n = seq.clipNext[size_t(t)];
        if (n == SeqState::kNoClip) continue;
        if (legatoOnly && (n < 0 || seq.clip[size_t(t)] < 0)) continue;
        seq.clipNext[size_t(t)] = SeqState::kNoClip;
        const bool flip = seq.clipNextFlip >> t & 1;
        seq.clipNextFlip &= ~(uint64_t(1) << t);
        sessionSet(t, n, legato, c, flip);
    }
}

// Track t plays clip p from now (-1: stops, its notes released); legato: at the position of the clip it replaces.
void Impl::sessionSet(int t, int p, bool legato, uint64_t c, bool flip) noexcept {
    // The Alt of its launch; a follow action launches the next clip as a plain click.
    seq.clipFlip = flip && p >= 0 ? seq.clipFlip | uint64_t(1) << t : seq.clipFlip & ~(uint64_t(1) << t);
    if (p < 0 && seq.clip[size_t(t)] >= 0 && t < trackCount()) laneOff(t, c);
    const bool keep = legato && p >= 0 && seq.clip[size_t(t)] >= 0;
    seq.clip[size_t(t)] = int16_t(p);
    if (!keep) seq.clipFrom[size_t(t)] = seq.stepAbs;
    seq.clipLoops[size_t(t)] = 0;
    seq.clipSetAt[size_t(t)] = seq.stepAbs;
}

// Each step of the session: the clips launched start at the boundary their quantization asks for (wrap:
// the pattern played loops); then a clip that has just looped for the followAfter-th time goes on with the clip its
// follow action names.
void Impl::sessionStep(uint64_t c, bool wrap) noexcept {
    const SeqLaunchQuant q = seqData ? seqData->sessionQuant : SeqLaunchQuant::Pattern;
    bool at = wrap;
    if (q != SeqLaunchQuant::Pattern) {
        const int den = std::clamp<int>(global.sigDen, 1, 32), num = std::clamp<int>(global.sigNum, 1, 32);
        const int beat = std::max(1, int(jsRound(stepsPerBeat() * 4 / den)));
        at = q == SeqLaunchQuant::Step || modPos(seq.stepAbs, q == SeqLaunchQuant::Bar ? int64_t(num) * beat : beat) == 0;
    }
    // Legato with the Pattern quantization (Indus, 10/12/2026 02:15): at the wrap the clip replaced is at its
    // step 0, so Legato would change nothing: a clip taking over a clip playing switches at the next step, at its
    // position; a stop, or a clip on a silent track, still waits for the wrap.
    if (at) sessionApply(c);
    else if (q == SeqLaunchQuant::Pattern && seqData && seqData->sessionLegato) sessionApply(c, true);
    if (!seqData) return;
    for (int t = 0; t < kTracks; ++t) {
        const int p = seq.clip[size_t(t)];
        if (p < 0 || seq.clipNext[size_t(t)] != SeqState::kNoClip || seq.stepAbs <= seq.clipFrom[size_t(t)] ||
            seq.stepAbs == seq.clipSetAt[size_t(t)])
            continue;
        const SeqPattern& sp = seqData->patterns[size_t(std::min(p, kSeqPatterns - 1))];
        if (!sp.followAfter) continue;
        // A loop ends at the clip's start. A track of a division of its own (bug review 26/11/2026)
        // counts the own steps that start in this step (divRow's clock), none or several, not the last one it played.
        int64_t wraps = trackStep(t) == clipStart(t);
        if (int pd = 1, qd = 1; trackDiv(t, pd, qd)) {
            const int64_t n = seq.stepAbs - seq.clipFrom[size_t(t)], span = std::max(1, trackLen(t) - clipStart(t));
            const int64_t k0 = std::max<int64_t>(1, -floorDiv(-n * qd, pd)), k1 = -floorDiv(-(n + 1) * qd, pd);
            wraps = k1 > k0 ? floorDiv(k1 - 1, span) - floorDiv(k0 - 1, span) : 0;
        }
        if (wraps <= 0) continue;
        seq.clipLoops[size_t(t)] = uint16_t(std::min<int64_t>(seq.clipLoops[size_t(t)] + wraps, 65535));
        if (seq.clipLoops[size_t(t)] < sp.followAfter) continue;
        sessionSet(t, sessionFollow(t, p), false, c);
    }
}

// The clip that follows clip `from` on track t: among the patterns holding notes on that track.
int Impl::sessionFollow(int t, int from) noexcept {
    const SeqPattern& sp = seqData->patterns[size_t(std::min(from, kSeqPatterns - 1))];
    const auto has = [&](int p) { return bool(seqData->patterns[size_t(p)].lanes[size_t(t)]); };
    const SeqFollow a = SeqFollow(std::min<int>(sp.followAction, kSeqFollows - 1));
    switch (a) {
    case SeqFollow::Stop: return -1;
    case SeqFollow::First:
        for (int p = 0; p < kSeqPatterns; ++p)
            if (has(p)) return p;
        return from;
    case SeqFollow::Next:
    case SeqFollow::Previous:
        for (int k = 1; k < kSeqPatterns; ++k) {
            const int p = int(modPos(from + (a == SeqFollow::Next ? k : -k), kSeqPatterns));
            if (has(p)) return p;
        }
        return from;
    default: {  // Random, Other
        int n = 0;
        for (int p = 0; p < kSeqPatterns; ++p) n += has(p) && !(a == SeqFollow::Other && p == from);
        if (n == 0) return from;
        seq.followRng = seq.followRng * 1664525u + 1013904223u;
        int k = int((seq.followRng >> 8) % uint32_t(n));
        for (int p = 0; p < kSeqPatterns; ++p)
            if (has(p) && !(a == SeqFollow::Other && p == from) && k-- == 0) return p;
        return from;
    }
    }
}

// Back to the arrangement: the pattern played or the Song, at once.
void Impl::sessionOff() noexcept {
    seq.session = false;
    seq.clip = SeqState::filledClips(-1);
    seq.clipNext = SeqState::filledClips(SeqState::kNoClip);
    seq.clipFlip = seq.clipNextFlip = 0;
}

// --------------------------------------------------------------------------------- Extended Song
// A playable Song has an entry that is not a jump.
bool Impl::songActive() const noexcept { return global.songMode && seqData && songFirst >= 0 && !seq.session; }

// Pattern played by an entry: its own, or a pattern without tracks of the length of a Rest or NoteOff entry.
int Impl::songEntryPattern(int entry) const noexcept {
    const SeqSongEntry& e = seqData->song[size_t(entry)];
    if (e.kind == SeqSongKind::Rest || e.kind == SeqSongKind::NoteOff)
        return kSeqRestPattern + std::clamp<int>(e.arg, 1, kSeqSteps);
    return std::clamp<int>(e.pattern, 0, kSeqPatterns - 1);
}

// Steps of one repeat of the entry (a jump has none).
int Impl::songEntrySteps(int entry) const noexcept {
    return seqData->song[size_t(entry)].kind == SeqSongKind::Loop ? 0 : patternSteps(songEntryPattern(entry));
}

// First entry replayed by jump `entry`: arg entries back, without going back past the previous jump
// (no nesting); -1 if nothing is left to replay.
int Impl::songLoopTarget(int entry) const noexcept {
    const auto& song = seqData->song;
    int floor = 0;
    for (int k = entry - 1; k >= 0; --k)
        if (song[size_t(k)].kind == SeqSongKind::Loop) {
            floor = k + 1;
            break;
        }
    const int t = std::max(floor, entry - std::max<int>(1, song[size_t(entry)].arg));
    return t < entry ? t : -1;
}

// The pass of `entry` through the section of the jump in progress: the jumps it has taken, 0 for an entry
// outside its section or with no jump in progress. Read when the entry starts, before the next one is queued.
int Impl::songPassOf(int entry) const noexcept {
    if (!seqData || seq.loopAt < 0 || seq.loopAt >= int(seqData->song.size())) return 0;
    const int t = songLoopTarget(seq.loopAt);
    return t >= 0 && entry >= t && entry < seq.loopAt ? seq.loopCount : 0;
}

// Entry played after those before `from`: the jumps met are taken (repeats times, the count restarts when they
// are passed); after the last one, the Song resumes at its restart point (wrapped). -1: no playable entry.
int Impl::songNext(int from, bool& wrapped) noexcept {
    const auto& song = seqData->song;
    const int size = int(song.size());
    int pos = from;
    // Each jump sends back at most once before a playable entry: 2 rounds are enough to find one.
    for (int guard = 0; guard < 2 * size + 2; ++guard) {
        if (pos >= size) {
            wrapped = true;
            songLoopReset();
            pos = std::clamp<int>(seqData->songRestart, 0, size - 1);
            continue;
        }
        const SeqSongEntry& e = song[size_t(pos)];
        if (e.kind != SeqSongKind::Loop) return pos;
        const int target = songLoopTarget(pos);
        if (target >= 0 && seq.loopAt != pos) {
            seq.loopAt = pos;
            seq.loopCount = 0;
        }
        if (target >= 0 && seq.loopCount < std::max<int>(1, e.repeats)) {
            ++seq.loopCount;
            pos = target;
        } else {
            if (seq.loopAt == pos) songLoopReset();
            ++pos;
            // A loop region ending on this jump (bug review 26/11/2026): its jumps done, back to its start
            // instead of going on past it, as songQueueNext does after a playable last entry.
            if (pos == seqData->cycleTo + 1 && global.loop && global.seqClock != SeqClock::Host &&
                seqData->cycleFrom >= 0 && seqData->cycleFrom <= seqData->cycleTo && seqData->cycleTo < size) {
                songLoopReset();
                pos = seqData->cycleFrom;
            }
        }
    }
    return -1;
}

// Queues the entry played after those before `from` (songNext: jumps taken, the restart point at the end; the loop
// region of the Sequencer window first), noting whether it wraps to the restart and whether it goes back.
void Impl::songQueueNext(int from) noexcept {
    bool wrapped = false;
    const int asked = from;  // the loop region going back counts as a jump back (review 22/11/2026, R21)
    // The loop region: after its last entry, its first one, as long as Loop is on; jumps restart from zero.
    const int size = int(seqData->song.size());
    if (global.loop && global.seqClock != SeqClock::Host && seqData->cycleFrom >= 0 &&
        seqData->cycleFrom <= seqData->cycleTo && seqData->cycleTo < size && from == seqData->cycleTo + 1) {
        songLoopReset();
        from = seqData->cycleFrom;
    }
    const int next = songNext(from, wrapped);
    if (next < 0) return;
    songQueue(next);
    seq.songWraps = wrapped;
    seq.songBack = next < asked;
}

// Tempo of the BPM rows (cmdBpm) in effect at `entry` after its rows up to `step` (-1: none), as the first pass
// of the Song reaches it: the last BPM row met, in the entry then in the entries before it; an entry
// with its own tempo starts again from it (0). A jump back or the loop of the Song takes it up, so that the
// last BPM row of an outro no longer slows down the restart point.
int Impl::songTempoAt(int entry, int step) const noexcept {
    const auto& song = seqData->song;
    for (int j = std::min(entry, int(song.size()) - 1); j >= 0; --j, step = kSeqSteps - 1) {
        const SeqSongEntry& e = song[size_t(j)];
        if (e.kind == SeqSongKind::Loop) continue;
        const int pat = songEntryPattern(j);
        if (pat >= 0 && pat < kSeqPatterns) {
            const SeqPattern& p = seqData->patterns[size_t(pat)];
            for (int s = std::min({step, patternSteps(pat) - 1, kSeqSteps - 1}); s >= 0; --s)
                if (p.bpm[size_t(s)] >= kTempoCmdMin) return p.bpm[size_t(s)];
        }
        if (e.bpm > 0) return 0;
    }
    return 0;
}

// Speed (Ticks) in effect at `entry` after its rows up to `step`, as the first pass of the Song reaches it: the last
// Sxx met (on the tracks played, the entry's variations included, the last track winning), in the entry then in the
// entries before it, back to an entry with its own TK (its TK); none: the song's speed. A jump back or the loop of
// the Song takes it up, so that the Sxx of an outro no longer slow down the restart point (Indus, 17/12/2026,
// Frost Moon looped from Start kept the S0C of its last entry).
int Impl::songSpeedAt(int entry, int step) const noexcept {
    const auto& song = seqData->song;
    const int max = trackCount();
    // The tracks at the Song's step only: one with its own length, phase or division plays another of its steps
    // there, which the Replay BIN cannot follow either (review).
    std::array<bool, kTracks> counted{};
    for (int i = 0; i < max; ++i) {
        int dp = 1, dq = 1;
        const TrackParams& tr = tracks[size_t(i)];
        counted[size_t(i)] = tr.mix.enabled && tr.seq.length <= 0 && tr.seq.phase == 0 && !trackDiv(i, dp, dq);
    }
    // A lane read whole without an Sxx is not read again (review, O2): a long Song walks back over the same
    // patterns, on the audio thread, at the instant of its loop.
    std::bitset<size_t(kSeqPatterns) * kTracks> bare;
    for (int j = std::min(entry, int(song.size()) - 1); j >= 0; --j, step = kSeqSteps - 1) {
        const SeqSongEntry& e = song[size_t(j)];
        if (e.kind == SeqSongKind::Loop) continue;
        if (const int pat = songEntryPattern(j); pat >= 0 && pat < kSeqPatterns) {
            const int last = std::min({step, patternSteps(pat) - 1, kSeqSteps - 1});
            const bool whole = last == std::min(patternSteps(pat), kSeqSteps) - 1;
            // The last row with an Sxx, the last track winning on it, as seqSpeedCmd reads them.
            int bestStep = -1, best = 0;
            for (int i = max - 1; i >= 0; --i) {
                if (!counted[size_t(i)]) continue;
                int tp = pat;
                for (const auto& [t, v] : e.tracks)
                    if (t == i) {
                        tp = v;
                        break;
                    }
                if (tp < 0) continue;
                tp = std::min(tp, kSeqPatterns - 1);
                const size_t key = size_t(tp) * kTracks + size_t(i);
                if (bare[key]) continue;
                const auto& l = seqData->patterns[size_t(tp)].lanes[size_t(i)];
                if (!l) continue;
                int s = last;
                for (; s > bestStep; --s)
                    if (seqCmdParam(l->cmdAt(SeqCmd::Speed, s)) > 0) break;
                if (s > bestStep) {
                    bestStep = s;
                    best = seqCmdParam(l->cmdAt(SeqCmd::Speed, s));
                } else if (whole && bestStep < 0) {
                    bare.set(key);
                }
            }
            if (bestStep >= 0) return std::min(best, kSpeedMax);
        }
        if (e.speed > 0) return std::min<int>(e.speed, kSpeedMax);
    }
    return std::clamp<int>(global.speed, 1, kSpeedMax);
}

// Pattern played outside the Song when the Song stopped on a Rest or NoteOff entry: that of its first Pattern
// entry, otherwise the first one.
int Impl::restFallback() const noexcept {
    if (seqData)
        for (const SeqSongEntry& e : seqData->song)
            if (e.kind == SeqSongKind::Pattern) return std::clamp<int>(e.pattern, 0, kSeqPatterns - 1);
    return 0;
}

// Forgets the state of the Loop (jump) entries: the next jump counts its repeats from zero.
void Impl::songLoopReset() noexcept {
    seq.loopAt = -1;
    seq.loopCount = 0;
}

// NoteOff entry: the sequencer notes (chords included) are released, as at stop.
void Impl::songNoteOff(uint64_t c) noexcept {
    killTag(VoiceTag::Sequencer, false, c);
    killTag(VoiceTag::Chord, false, c);
    clearLanes(true);
    seqLogPush('U', -1, seq.songPos);
}

// songStep: the chosen entry becomes the entry played. Its pattern replaces the pattern played at once
// (loadPattern of the prototype), the current step kept as on a change of length (seq message); during playback,
// the entry restarts at its first repeat (songArm). The pattern that the old entry had queued is dropped: the
// prototype left it to the worklet when the new entry repeated, and the Song replayed the old sequence.
void Impl::songJump(int entry) noexcept {
    if (!seqData || songFirst < 0) return;
    if (seq.on && global.seqClock == SeqClock::Host) return;  // the host places the Song
    if (seq.session) sessionOff();  // an entry chosen in the Song leaves the Session view
    const auto& song = seqData->song;
    // A jump is not played: the playable entry that follows it, jump passed; the jumps restart from zero.
    entry = std::clamp(entry, 0, int(song.size()) - 1);
    songLoopReset();
    bool wrapped = false;
    seq.songPos = songNext(song[size_t(entry)].kind == SeqSongKind::Loop ? entry + 1 : entry, wrapped);
    songLoopReset();
    if (seq.songPos < 0) seq.songPos = songFirst;
    const int pattern = songEntryPattern(seq.songPos);
    if (!seq.on) {
        if (pattern < kSeqPatterns) selectPattern(pattern);
        seq.resumeOk = true;  // Play starts from the entry chosen
        seq.resumePos = seq.songPos;
        seq.resumeRep = seq.resumeStep = 0;
        seq.resumeLoopAt = -1;
        return;
    }
    if (song[size_t(seq.songPos)].kind == SeqSongKind::NoteOff) songNoteOff(at());
    seq.resumeHeld = false;  // another entry: its step is no longer the resume point's (R33)
    seq.pattern = pattern;
    seq.queued = -1;
    const int len = patternSteps(pattern);
    if (len != seq.len && seq.stepAbs >= 0) {
        const int64_t st = seq.stepAbs % seq.len, cyc = seq.stepAbs / seq.len;
        seq.stepAbs = cyc * len + std::min<int64_t>(st, len - 1);
        seq.step = int(seq.stepAbs % len);
    } else if (seq.step >= len) {
        seq.step = len - 1;
    }
    seq.len = len;
    if (global.songMode) songArm();
}

// A step of a Song entry, counted over its repeats: the Stop's resume point set there, then, while playing, a
// restart from it (the resume path: its repeat, its step, the tempo of the BPM rows before it).
// The jump whose section holds `entry`, as Play takes the Song up there: `pass` jumps already taken; none
// for the first pass or an entry outside any section.
void Impl::songResumeLoop(int entry, int pass) noexcept {
    seq.resumeLoopAt = -1;
    seq.resumeLoopCount = 0;
    const auto& song = seqData->song;
    if (pass <= 0) return;
    for (int k = entry + 1; k < int(song.size()); ++k)
        if (song[size_t(k)].kind == SeqSongKind::Loop) {
            const int t = songLoopTarget(k);
            if (t >= 0 && t <= entry) {
                seq.resumeLoopAt = k;
                seq.resumeLoopCount = std::min(pass, std::max<int>(1, song[size_t(k)].repeats));
            }
            return;
        }
}

void Impl::songLocate(int entry, int step, uint64_t c, int pass) noexcept {
    if (!seqData || songFirst < 0 || seqData->song.empty()) return;
    if (global.seqClock == SeqClock::Host) return;  // the host places the Song
    const auto& song = seqData->song;
    entry = std::clamp(entry, 0, int(song.size()) - 1);
    if (song[size_t(entry)].kind == SeqSongKind::Loop) {  // a jump is not played: the entry from it
        songJump(entry);
        return;
    }
    const bool playing = seq.on, paused = seq.on && seq.paused;
    if (playing) {
        if (seq.session && global.songMode) sessionOff();
        seqHalt(c, false);
    }
    const int len = std::max(1, patternSteps(songEntryPattern(entry)));
    const int reps = std::max<int>(1, song[size_t(entry)].repeats);
    step = std::clamp(step, 0, len * reps - 1);
    seq.resumeOk = true;
    seq.resumePos = entry;
    seq.resumeRep = step / len;
    seq.resumeStep = step % len;
    songResumeLoop(entry, pass);
    if (playing) seqStart(c, -1, 0, true);
    // A Locate during a Pause stays paused at the new position, silent until Play or Pause (review 22/11/2026, R37).
    if (paused && seq.on) seq.paused = true;
}

// The queued pattern has just been applied: move on in the Song. False: end of the song without loop.
bool Impl::songOnPattern(uint64_t c) noexcept {
    const int size = int(seqData->song.size());
    const bool wrapped = seq.songWraps;
    // Clamped like songArm and songOnWrap: the Song can shrink under a repeat that has queued nothing (a pattern
    // picked by hand then reaches here with the position of an entry that no longer exists).
    seq.songPos = std::clamp(seq.songQueued >= 0 ? seq.songQueued : seq.songPos, 0, size - 1);
    if (wrapped && !global.loop) {
        seq.songPos = songFirst;
        seq.songRep = 0;  // Play takes the Song up from its start
        songLoopReset();
        return false;
    }
    // Back at the restart point, the tracks' slides, fine tunes and shapes of the last entries are gone, as at the
    // first pass: an A01 of the outro faded every note of the next pass (Indus, 03/12/2026). STYMREPL does
    // the same at its loop item. The SID depth of sxx/dxx too (review 04/12/2026, C2; STYMREPL plays none).
    if (wrapped)
        for (LaneState& L : lanes) {
            L.volSpeed = L.envSpeed = L.noiseSpeed = 0;
            L.fine = 0;
            L.shape = 0;
            L.sidDepth = 0;
        }
    if (seqData->song[size_t(seq.songPos)].kind == SeqSongKind::NoteOff) songNoteOff(c);
    if (seq.songBack && seq.songQueued >= 0) seq.cmdBpm = songTempoAt(seq.songPos - 1, kSeqSteps - 1);
    if (seq.songBack && seq.songQueued >= 0 && ticksTiming()) seq.speed = songSpeedAt(seq.songPos - 1, kSeqSteps - 1);
    seq.songBack = false;
    songArm();
    return true;
}

// One global step: all the tracks advance (seqTick).
void Impl::seqTick(uint64_t c) noexcept {
    lanesCatchUp();
    // A Dxx not played yet (the host moved the next row earlier): its step plays now, before the next row. A track of
    // a division of its own keeps it until its own next row (rowOf), which this step may not start.
    for (int i = 0; i < kTracks; ++i)
        if (int p = 1, q = 1; lanes[size_t(i)].delayIn > 0 && !trackDiv(i, p, q)) lateRowNow(i, c);
    // The steps of a divided track that a rounding left for this sample: they play before the next row.
    for (int i = 0; i < kTracks; ++i)
        for (LaneState::Sub& u : lanes[size_t(i)].sub)
            if (u.in > 0) {
                u.in = 0;
                lanes[size_t(i)].ownStep = u.step;
                lanes[size_t(i)].ownPass = u.pass;
                rowOf(i, u.dur, c);
            }
    const bool first = seq.stepAbs < 0;
    if (first) seq.startC = c;  // (tickNow)
    const int was = seq.step;
    seq.step = (seq.step + 1) % seq.len;
    ++seq.stepAbs;
    seq.resumeHeld = false;  // the resume point has played (R33)
    // The selection of the Piano Roll in a loop: after its last step, its first one, every track going back
    // by as many steps; outside the Song only, in the pattern played.
    bool looped = false;
    if (!first && seq.loopFrom >= 0 && seq.loopTo < seq.len && was == seq.loopTo && !songActive() &&
        global.seqClock != SeqClock::Host) {
        seq.stepAbs -= int64_t(seq.loopTo + 1 - seq.loopFrom);
        seq.step = seq.loopFrom;
        looped = true;
    }
    if (seq.step == 0 && !looped) {
        const bool song = songActive();
        // Song: the next entry, queued at the start (songArm), waits for the end of the first one. The prototype
        // applied it from the first step and skipped the first entry.
        if (seq.queued >= 0 && !(song && first)) {
            applyQueue();
            if (song && !first && !songOnPattern(c)) {
                if (global.seqClock == SeqClock::Host) seq.parkedAt = seq.stepAbs;
                seqHalt(c);
                return;
            }
        } else if (!first) {
            if (song) songOnWrap();
            else if (!global.loop && !seq.session) {  // end of the pattern without loop: stop before replaying step 0
                if (global.seqClock == SeqClock::Host) seq.parkedAt = seq.stepAbs;
                seqHalt(c);
                return;
            }
        }
    }
    if (seq.session) sessionStep(c, seq.step == 0 && !looped);  // the clips launched, followed
    // Where the Song's entry played started: the tracks whose loop starts again there. Each new pass of an
    // entry (its step 0, first repeat, not the Piano Roll's loop) starts it again, the Song coming back to the same
    // entry too: a one-entry Song looping, a loop to the entry played.
    if (songActive() && (seq.songPos != seq.entrySeen || (seq.step == 0 && !looped && seq.songRep == 0))) {
        seq.entrySeen = seq.songPos;
        seq.entryFrom = seq.stepAbs - seq.step - int64_t(std::max(0, seq.songRep)) * seq.len;
    }

    // Real duration of the step (swing included): gate, slides, retriggers (according to the resolution).
    // Host sync: the parity of the swing follows the position of the host (absolute step).
    // Ticks: the row lasts its replay ticks (Free run) or its pulses (MIDI clock), without swing.
    // The automated parameters of this step, before its speed, tempo and notes.
    if (stepHook && stepEngine) stepHook(stepUser, *stepEngine);
    // The Song's TK curve: the speed it sets where its value changes and at the start of each entry and
    // repeat (S-1), before the row's own Sxx; the entry's own TK wins on its first line.
    if (curveSpeed > 0 && songActive() && curveSpeed != curveSpeedSet) {
        curveSpeedSet = curveSpeed;
        if (!seq.entrySpeed) seq.speed = curveSpeed;
    }
    seq.entrySpeed = false;
    if (ticksTiming()) seqSpeedCmd();  // Sxx of the row: its duration follows the new speed
    else if (global.seqClock == SeqClock::Internal) seqTempoCmd();  // Txx of the row: likewise
    const int swingStep = global.seqClock == SeqClock::Host ? int(modPos(seq.stepAbs, 2)) : seq.step;
    // The Player's Speed shortens or lengthens the row in the internal clock.
    const double stepSamp = global.seqClock == SeqClock::Midi ? lineHalves(seq.step) * seq.spt / 2
                            : (ticksTiming()
                                   ? double(hostRate()) * lineTicks(seq.step) / vblHzD()
                                   : double(hostRate()) * 60 / (seqBpm() * stepsPerBeat()) * swingFactor(swingStep)) /
                                  rowScale();
    if (seqLog) {  // nominal tempo of the step (MIDI exports)
        // (frames played, the ticks per second are the VBL frames the replay plays)
        const double bpm = ticksTiming() ? 60.0 * vblHzD() * global.framesRatio() /
                                               (std::clamp(seq.speed, 1, kSpeedMax) * stepsPerBeat())
                                         : seqBpm();
        seqLogPush('@', -1, seq.step, int(seq.stepAbs), seq.pattern, stepSamp / global.framesRatio(), 0, -1, bpm,
                   songActive() ? seq.songPos : -1);
    }
    if (global.metronome) metroTick();
    const int max = trackCount();
    ++songRow;  // 
    for (int i = 0; i < max; ++i) {
        int p = 1, q = 1;
        if (trackDiv(i, p, q)) divRow(i, stepSamp, c);
        else rowOf(i, stepSamp, c);
    }
    // The Master's settings of the SND cells: the last track that plays one, like the BPM of several tracks.
    masterSlotNow = 0;
    for (int i = 0; i < max; ++i)
        if (tracks[size_t(i)].mix.enabled && lanes[size_t(i)].masterSlot > 0) masterSlotNow = lanes[size_t(i)].masterSlot;
}

// The step of track i (stepSamp: its length in samples).
void Impl::rowOf(int i, double stepSamp, uint64_t c) noexcept {
    // VIB, LFO, MOD and ARP are known before the notes of the row (their VBL frames play them from the attack).
    LaneState& L = lanes[size_t(i)];
    if (L.delayIn > 0) lateRowNow(i, c);  // the Dxx of its row before (a track of its own division)
    ++L.rowSerial;
    // A note in the step, which a hit of the Digidrum track on its channel gives way to with the Digidrum priority
    // Note: from the data, as the .SYR's fields of the row (its Dxx or its CND aside).
    if (const int st = trackStep(i); st >= 0 && seqLane(i).pat[size_t(st)] >= 0) L.noteRow = songRow;
    laneSwitches(i, c);
    // Dxx: the step of the row starts at tick xx, the rest of the row being its length; a tick beyond
    // the row is ignored. Its Fxx waits for it.
    const uint16_t delayCmd = lineCmd(i, SeqCmd::Delay);
    const double late = tickSamples(seqCmdParam(delayCmd));
    laneLineCmds(i, stepSamp, c, late > 0 && late < stepSamp);
    if (late > 0 && late < stepSamp) {
        L.delayIn = std::max<int64_t>(1, int64_t(std::floor(late)));
        L.delayRest = stepSamp - double(L.delayIn);
        // The routine's clock for the late step (as below for a step on its row): the ages of its note's
        // release then count in ticks as the routine's, not in cycles, which a hold of the frames moves by a few.
        int dp = 1, dq = 1;
        const bool own = ticksTiming() && global.seqClock == SeqClock::Internal && tempoScale == 1 && !trackDiv(i, dp, dq);
        const int xx = seqCmdParam(delayCmd);
        L.delayPos16 = own ? (int64_t(seq.tickPos) + xx) << 16 : -1;
        L.delayTicks = std::max(1, lineTicks(seq.step) - xx);
        L.delayStep = stepSamp;
    } else {
        // The routine's clock: only for the internal clock in Ticks, at its own speed, with no Dxx.
        // Not for a track with its own division (polymetry 2): its steps fall inside the Song's step, where the
        // routine plays them at their own position; the samples keep it (review 27/11/2026).
        int dp = 1, dq = 1;
        const bool own = ticksTiming() && global.seqClock == SeqClock::Internal && tempoScale == 1 && !trackDiv(i, dp, dq);
        stepPos16 = relPos16 = own ? int64_t(seq.tickPos) << 16 : -1;  // a note released by the step: at its start
        // (or at its gate, which the routine reaches a sample before the step: the samples may not)
        if (stepPos16 >= 0 && L.offIn > 0 && L.offPos16 >= 0 && L.offPos16 < stepPos16) relPos16 = L.offPos16;
        laneStep(i, stepSamp, c);
        stepPos16 = relPos16 = -1;
    }
    laneCmd(i, stepSamp, c);
}

// Polymetry 2 (Indus, 16/11/2026 08:16-08:18): a track whose steps last p / q steps of the Song plays its own
// step k at k × p / q steps since the start of the playback, those that fall in the Song's step that starts here: the
// first at once when it starts with it, the others counted down within the step (its length shared out as the
// swing and the tempo give it). Its lane is read at its own step: with its own length, k modulo that length; in a
// pattern, k less the first of its steps in the pattern.
void Impl::divRow(int i, double stepSamp, uint64_t c) noexcept {
    int p = 1, q = 1;
    trackDiv(i, p, q);
    LaneState& L = lanes[size_t(i)];
    // In the Session view, the clock of the clip (from its launch; Legato: that of the clip it replaced) and the clip
    // looped on its own length, as in Live (Indus, 17/11/2026).
    const bool clipClock = seq.session;
    const int plen = tracks[size_t(i)].seq.length;
    const int64_t n = clipClock ? seq.stepAbs - seq.clipFrom[size_t(i)] : seq.stepAbs - (plen > 0 ? trackBase(i) : 0),
                  from = n - seq.step;
    const int ph = tracks[size_t(i)].seq.phase;
    const auto ceilDiv = [](int64_t a, int64_t b) { return -floorDiv(-a, b); };
    const int64_t k0 = ceilDiv(n * q, p), k1 = ceilDiv((n + 1) * q, p), kPat = ceilDiv(from * q, p);
    const int len = trackLen(i);
    const double dur = stepSamp * p / q;
    int queued = 0;
    for (int64_t k = k0; k < k1; ++k) {
        // Its own step: k on its own length or clip, otherwise within the pattern; then its phase (modPos leaves a step
        // already in [0, len) as it is).
        const int64_t own = plen > 0 || clipClock ? k : std::clamp<int64_t>(k - kPat, 0, len - 1);
        // In the Session view, the loop between the clip's start and its end.
        const int from = clipClock ? clipStart(i) : 0;
        const int step = clipClock ? from + int(modPos(own, len - from)) : int(modPos(own + ph, len));
        const double off = double(k * p - n * q) / q * stepSamp;
        // The loop it belongs to (CND, bug review 26/11/2026): its own steps counted, not the Song's.
        const int64_t pass = clipClock ? floorDiv(own, std::max(1, len - from)) : floorDiv(plen > 0 ? own + ph : k, len);
        if (off < 1) {
            L.ownStep = step;
            L.ownPass = pass;
            rowOf(i, dur, c);
        } else if (queued < LaneState::kSubs) {
            LaneState::Sub& u = L.sub[size_t(queued++)];
            u.in = std::max<int64_t>(1, int64_t(std::floor(off)));
            u.step = step;
            u.dur = dur;
            u.pass = pass;
        }
    }
}

// One sample: clock (internal or host), then countdowns and arpeggios of each track (process of the
// prototype). dt: samples elapsed since the last call (more than one with Quantize to VBL, which only calls at
// frame boundaries).
void Impl::seqSample(uint32_t dt) noexcept {
    // Quantize to VBL (bug review 26/11/2026): the frame that went by belongs to the countdowns before the step
    // it ends starts; a countdown that step arms (CUT, Dxx, Rxx, gate) lost it at once, a frame short.
    const bool frame = dt > 1 && global.quantizeVbl;
    // The frame gone by is counted down by the tracks before the clock takes it: the ticks it will add (tickNow).
    seq.lead = frame && seq.on && global.seqClock == SeqClock::Internal && seq.countLeft == 0 && !seq.paused && ticksTiming()
                   ? vblHzD() / double(hostRate()) * dt * tempoScale
                   : 0.0;
    if (frame) {
        laneLag += dt;
        const uint32_t lag = uint32_t(std::min<int64_t>(laneLag, kMaxLaneLag));
        laneLag = 0;
        const int max = trackCount();
        for (int i = 0; i < max; ++i) laneSample(i, laneArps >> i & 1u ? dt : lag);
    }
    if (halfPulseIn > 0 && (halfPulseIn -= double(dt)) <= 0) {  // MIDI clock: between two clocks
        halfPulse(at());
        seqIncStale = true;
    }
    if (global.seqClock == SeqClock::Host) {
        hostClock(dt);
        seqIncStale = true;
    } else if (seq.on && global.seqClock == SeqClock::Internal && seq.countLeft > 0 && !seq.paused) {
        countInSample(dt);  // the count-in holds the first step
        seqIncStale = true;
    }
    // A pause holds the clock where it is.
    if (seq.on && global.seqClock == SeqClock::Internal && seq.countLeft == 0 && !seq.paused) {
        // BPM: phase in steps (duration of the step: its swing factor); Ticks: phase in replay ticks.
        // The quotient kept until something can change it (seqIncStale; optimisation review 27/11/2026, OA11): two
        // divisions and the tempo's calls at every sample otherwise. The same operands in the same order.
        if (seqIncStale) {
            seqIncTicks = ticksTiming();
            seqIncQ = (seqIncTicks ? vblHzD() : seqBpm() / 60 * stepsPerBeat()) / double(hostRate());
            seqIncStale = false;
        }
        const bool ticks = seqIncTicks;
        const double inc = seqIncQ * dt * tempoScale;  // the Player's Speed
        if (ticks) {
            // A compensated (Kahan) sum: at 960 Hz and 48 kHz, the plain sum of 0.02 a sample drifted by more than
            // the slack below after about a minute, and rows of Eastenders.sndh started a sample late.
            const double y = inc - seq.phaseLow;
            const double sum = seq.phase + y;
            seq.phaseLow = (sum - seq.phase) - y;
            seq.phase = sum;
            seq.lead = 0;
        } else {
            seq.phase += inc;  // BPM: the plain sum of the prototype, whose crossings the engine follows
        }
        // Ticks: the sums of vblHz / hostRate can fall a hair short of a whole tick (60 / 44100 is not exact in
        // binary); the step starts at the sample of its tick, not one later, after the VBL frame of the voices has
        // read the step before. BPM keeps the crossing of the prototype.
        const double slack = ticks ? 1e-9 : 0;
        while (seq.phase >= seq.dur - slack) {
            seq.phase -= seq.dur;
            if (ticks && !seq.tickFirst) seq.tickPos += uint64_t(std::max(1.0, std::round(seq.dur)));
            seq.tickFirst = false;
            tickAnchorT = ticks && tempoScale == 1 ? int64_t(seq.tickPos) : -1;
            tickAnchorS = samples - base + (rOut && rI > rSeg ? rI - rSeg : 0);
            tickAnchorPh = seq.phase;
            seqTick(at());
            seqIncStale = true;  // (Txx, the Song's entry, the step hook)
            if (!seq.on) break;
            seq.dur = ticks ? lineTicks(seq.step) : swingFactor(seq.step);
        }
    }
    if (frame) {
        laneDue = lanesDue(laneArps);
        return;
    }
    laneLag += dt;
    if (laneLag < laneDue && laneLag < kMaxLaneLag) {  // no countdown reaches zero: the tracks that arpeggiate only
        const int max = trackCount();
        for (uint64_t m = laneArps; m; m &= m - 1)
            if (const int i = std::countr_zero(m); i < max) laneSample(i, dt);
        return;
    }
    const uint32_t lag = uint32_t(laneLag);
    laneLag = 0;
    const int max = trackCount();
    for (int i = 0; i < max; ++i) laneSample(i, laneArps >> i & 1u ? dt : lag);
    laneDue = lanesDue(laneArps);
}

// Deadline of the tracks: samples until the first countdown that reaches zero (CUT, retrigger, gate, gate of the
// chord voices) of a track that does not arpeggiate; those that arpeggiate (arps) run at each sample (phase and slide
// advance at each sample, as in the prototype; the release of the last note of an arpeggio depends on the render of
// its voice).
int64_t Impl::lanesDue(uint64_t& arps) const noexcept {
    int64_t due = std::numeric_limits<int64_t>::max();
    arps = 0;
    const int max = trackCount();
    for (int i = 0; i < max; ++i) {
        const LaneState& L = lanes[size_t(i)];
        if (L.arpNote >= 0 || L.arpLastSet || (L.arpGl && L.arpGlLeft > 0)) {
            arps |= uint64_t(1) << i;
            continue;
        }
        if (L.cutIn > 0) due = std::min(due, L.cutIn);
        if (L.rtLeft > 0) due = std::min(due, L.rtClk);
        if (L.envIn > 0) due = std::min(due, L.envIn);
        if (L.delayIn > 0) due = std::min(due, L.delayIn);
        for (const LaneState::Sub& u : L.sub)
            if (u.in > 0) due = std::min(due, u.in);
        if (L.cutCmdIn > 0) due = std::min(due, L.cutCmdIn);
        if (L.offIn > 0) due = std::min(due, L.offIn);
        for (const int64_t p : L.polyOff)
            if (p > 0) due = std::min(due, p);
        for (const LaneState::Strum& sp : L.strum)
            if (sp.in > 0) due = std::min(due, sp.in);
    }
    return due;
}

// Tracks up to date before they are read or changed: the samples elapsed since the last run, where no countdown
// reached zero, are counted down; the run of the current sample is forced (deadline to be reviewed).
void Impl::lanesCatchUp() noexcept {
    laneDue = 0;
    if (laneLag == 0) return;
    const uint32_t lag = uint32_t(laneLag);
    laneLag = 0;
    const int max = trackCount();
    for (int i = 0; i < max; ++i)
        if (!(laneArps >> i & 1u)) laneSample(i, lag);  // (those that arpeggiate are up to date)
}

// Host sync, at each sample: pulses of the arpeggios, then sequencer steps at the step boundaries of the position
// of the host. A jump of the host (start, loop, move) relocates the sequencer (hostLocate).
void Impl::hostClock(uint32_t dt) noexcept {
    if (!host.playing) {
        if (seq.on) seqHalt(at());
        seq.parkedAt = -1;
        hostPulse = kNoPulse;
        return;
    }
    const double pps = std::max(1.0, host.bpm) / 60 / double(hostRate());  // quarter notes per sample
    const double ppq = host.ppq + (double(rI) + 0.5) * pps;  // a boundary falls on the nearest sample
    // Half pulses (48 per quarter note) of the arpeggios set to the clock. Start or jump: the keyboard
    // arpeggio restarts on the grid of the host (half pulse played only if the position falls on it); the tracks,
    // relocated just after by hostLocate, do not receive any.
    const int64_t q = int64_t(std::floor(ppq * 48));
    if (q != hostPulse) {
        const bool fresh = hostPulse == kNoPulse;
        if (!fresh && q > hostPulse && q - hostPulse <= int64_t(double(dt) * pps * 48) + 1) {
            // Tracks: every half pulse for an odd division, the whole pulses otherwise.
            for (int64_t j = hostPulse + 1; j <= q; ++j)
                if (arpHalves() || j % 2 == 0) arpPulse(at(), j, true, arpHalves() ? 1 : 2);
        } else {
            if (fresh) arp.idx = -1;  // start of the host: like MIDI Start
            if (ppq * 48 - double(q) < pps * 48) arpPulse(at(), q, false);
        }
        hostPulse = q;
    }
    if (!global.sequencer) return;  // Synth view: the arpeggios follow the host, the patterns stay silent
    const int64_t k = stepAt(ppq);
    if (!seq.on) {
        if (seq.parkedAt >= 0 && k >= seq.parkedAt) return;  // end without loop passed: silence
        hostLocate(k, ppq, pps);
        return;
    }
    if (k == seq.stepAbs) return;
    const int64_t ahead = k - seq.stepAbs;
    // Steps the host can have moved on in dt samples, plus one: a larger leap is a jump.
    const int64_t maxAhead = 1 + int64_t(std::ceil(double(dt) * pps * stepsPerBeat()));
    if (ahead > 0 && ahead <= maxAhead) {
        for (int64_t j = 0; j < ahead && seq.on; ++j) seqTick(at());
        return;
    }
    if (ahead == -1 && stepPpq(seq.stepAbs) - ppq < 2 * pps) return;  // jitter of the host around a boundary
    hostLocate(k, ppq, pps);
}

// Start or jump of the host: the sequencer notes are released, the state becomes that after step k - 1, and step
// k plays at once if the position is on its start (within one sample), otherwise playback resumes at the next
// step (no note begun).
void Impl::hostLocate(int64_t k, double ppq, double pps) noexcept {
    lanesCatchUp();
    const uint64_t c = at();
    if (seq.on) {
        killTag(VoiceTag::Sequencer, false, c);
        killTag(VoiceTag::Chord, false, c);
        clearLanes(true);
        dropStepPans(c);
    }
    for (LaneState& L : lanes) L.polyDone = -1;
    seq.parkedAt = -1;
    const bool onStart = k >= 0 && ppq - stepPpq(k) < pps;
    if (!locateTo(onStart ? k - 1 : k)) {  // Song without loop: beyond the end
        seq.on = false;
        seq.parkedAt = std::max<int64_t>(0, k);
        return;
    }
    seq.on = true;
    if (onStart) seqTick(c);
}

// State of the sequencer after absolute step last (-1: before the start): step of the pattern, or entry, repeat and
// step of the Song, with the next entry queued as the walk of the Song would have done. False: beyond the end of a
// Song without loop. Extended Song: the jumps unrolled in order, then the looped restart.
bool Impl::locateTo(int64_t last) noexcept {
    seq.stepAbs = std::max<int64_t>(last, -1);
    seq.resumeHeld = false;
    const bool song = songActive();
    if (!song) {  // without loop, the pattern plays once from the start of the host
        if (seq.pattern >= kSeqRestPattern) seq.pattern = restFallback();
        seq.len = patternSteps(seq.pattern);
        // The Session view plays on without Loop, as seqTick does (bug review 26/11/2026).
        if (!global.loop && !seq.session && last >= seq.len) return false;
        seq.step = last < 0 ? seq.len - 1 : int(modPos(last, seq.len));
        return true;
    }
    const auto& entries = seqData->song;
    const int size = int(entries.size());
    songLoopReset();
    seq.songWraps = false;
    if (last < 0) {
        seq.songPos = songFirst;
        seq.pattern = songEntryPattern(songFirst);
        seq.queued = -1;
        seq.len = patternSteps(seq.pattern);
        seq.step = seq.len - 1;
        songArm();
        return true;
    }
    auto span = [&](int i) { return int64_t(songEntrySteps(i)) * std::max<int>(1, entries[size_t(i)].repeats); };
    // Steps of the entries replayed by jump i (once), 0 without a section.
    auto section = [&](int i, int target) {
        int64_t n = 0;
        for (int j = target; j < i; ++j) n += span(j);
        return n;
    };
    // Steps played before the first arrival at entry `entry` (size: the whole first pass).
    auto offset = [&](int entry) {
        int64_t n = 0;
        for (int k = 0; k < entry; ++k) {
            if (entries[size_t(k)].kind != SeqSongKind::Loop) {
                n += span(k);
                continue;
            }
            const int t = songLoopTarget(k);
            if (t >= 0) n += int64_t(std::max<int>(1, entries[size_t(k)].repeats)) * section(k, t);
        }
        return n;
    };
    const int64_t total = offset(size);
    int64_t pos = last;
    if (pos >= total) {
        if (!global.loop) return false;
        // After the first pass, the Song restarts from its restart point, jumps reset: one cycle.
        int64_t from = offset(std::clamp<int>(seqData->songRestart, 0, size - 1));
        if (total - from <= 0) from = 0;
        pos = from + (pos - total) % (total - from);
    }
    int i = 0;
    while (i < size) {
        const SeqSongEntry& e = entries[size_t(i)];
        if (e.kind == SeqSongKind::Loop) {
            const int t = songLoopTarget(i);
            const int64_t S = t >= 0 ? section(i, t) : 0, R = std::max<int>(1, e.repeats);
            if (S > 0 && pos < R * S) {  // in a repeat: jump in progress, the replayed section
                seq.loopAt = i;
                seq.loopCount = int(pos / S) + 1;
                pos %= S;
                i = t;
                continue;
            }
            pos -= R * S;
            ++i;
            continue;
        }
        if (pos < span(i)) break;
        pos -= span(i);
        ++i;
    }
    if (i >= size) return false;
    const int steps = songEntrySteps(i);
    seq.songPos = i;
    seq.pattern = songEntryPattern(i);
    seq.len = steps;
    seq.songRep = int(pos / steps);
    seq.step = int(pos % steps);
    seq.songPass = songPassOf(i);
    seq.queued = seq.songQueued = -1;
    seq.songBack = false;
    seq.cmdBpm = songTempoAt(i, seq.step);  // the tempo of the BPM rows played before the position
    if (seq.songRep >= std::max<int>(1, entries[size_t(i)].repeats) - 1) songQueueNext(i + 1);
    return true;
}

// Count-in before a recording (Indus, 18/11/2026 14:09): `bars` bars of beats of the metronome, whether it is
// on or not, the first step of the playback after them. The beats follow the signature and the tempo the playback
// starts at (BPM, or the speed of the rows in Ticks).
double Impl::countBeatSamples() const noexcept {
    const int den = std::clamp<int>(global.sigDen, 1, 32);
    const double steps = stepsPerBeat() * 4.0 / den;  // steps in a beat, as metroTick counts them
    const double stepSec = ticksTiming() ? double(std::clamp(seq.speed, 1, kSpeedMax)) / vblHzD()
                                         : 60.0 / (seqBpm() * stepsPerBeat());
    return std::max(1.0, double(hostRate()) * steps * stepSec / std::max(1e-6, tempoScale));
}

void Impl::countInStart(int bars) noexcept {
    seq.countBar = std::clamp<int>(global.sigNum, 1, 32);
    seq.countTotal = seq.countLeft = bars * seq.countBar;
    if (seq.countLeft <= 0) return;
    seq.countWait = countBeatSamples();
    if (clickCount < int(clickAt.size())) clickAt[size_t(clickCount++)] = {rI, true};  // the first beat at once
}

void Impl::countInSample(uint32_t dt) noexcept {
    seq.countWait -= double(dt);
    while (seq.countLeft > 0 && seq.countWait <= 0) {
        if (--seq.countLeft == 0) break;  // the last beat over: the first step plays now
        seq.countWait += countBeatSamples();
        const int k = seq.countTotal - seq.countLeft;
        if (clickCount < int(clickAt.size())) clickAt[size_t(clickCount++)] = {rI, k % seq.countBar == 0};
    }
}

// Metronome: one beep per beat, higher on the first beat of the bar. Beats are counted from the start of the
// pattern (prototype), or from the bar of the host in Host sync.
void Impl::metroTick() noexcept {
    const bool hostSig = global.seqClock == SeqClock::Host;
    const int num = std::clamp<int>(hostSig ? host.sigNum : global.sigNum, 1, 32);
    const int den = std::clamp<int>(hostSig ? host.sigDen : global.sigDen, 1, 32);
    // Steps per beat (a 1/den note) and position in steps from the start of the count.
    const int beat = std::max(1, int(jsRound(stepsPerBeat() * 4 / den)));
    const int64_t bar = int64_t(num) * beat;
    int64_t pos = seq.step;
    if (hostSig) pos = seq.stepAbs - (host.hasBar ? int64_t(jsRound(host.barPpq * stepsPerBeat())) : 0);
    if (modPos(pos, beat) != 0) return;
    if (clickCount < int(clickAt.size())) clickAt[size_t(clickCount++)] = {rI, modPos(pos, bar) == 0};
}

// Beeps of the metronome queued by metroTick during this block, each started at its sample (see Click).
void Impl::renderClicks(const Outputs& out, uint32_t n) noexcept {
    int next = 0;
    const double sr = double(hostRate());
    // Level 0 to 100 %. 100 % six times what reached full scale at the peak of the first beat of the bar
    // (Indus, 15/11/2026 17:55, « Double au moins (voire triple) le volume maximum du métronome »
    // before), the beep then softly saturated (tanh) so that it never passes full scale: its decay is what gets louder,
    // about 2.4 times the RMS level of before (+7.5 dB).
    const double level = 15.0 * std::min<int>(global.metronomeLevel, 100) / 100.0;
    for (uint32_t i = 0; i < n; ++i) {
        while (next < clickCount && clickAt[size_t(next)].first <= i) {
            const bool first = clickAt[size_t(next++)].second;
            click.on = true;
            click.phase = 0;
            // The beep of the bar an octave higher (Indus, 15/11/2026 18:16, 1760 Hz before).
            click.inc = 2 * 3.141592653589793 * (first ? 3520 : 880) / sr;
            click.gain = first ? 0.4 : 0.24;
            click.ramp = std::max<uint32_t>(1, uint32_t(jsRound(0.045 * sr)));
            click.len = std::max<uint32_t>(click.ramp, uint32_t(jsRound(0.05 * sr)));
            click.mul = std::pow(0.0001 / click.gain, 1.0 / click.ramp);
            click.t = 0;
        }
        if (!click.on) continue;
        const float x = float(std::tanh(level * click.gain * std::sin(click.phase)));
        if (out.click) {
            out.click[i] += x;
        } else {
            out.left[i] += x;
            out.right[i] += x;
        }
        click.phase += click.inc;
        if (click.t < click.ramp) click.gain *= click.mul;
        if (++click.t >= click.len) click.on = false;
    }
    clickCount = 0;
}

// ----------------------------------------------------------------------------------------------- Voices
// Digidrum priority Note (Indus, 09/12/2026): in the 3-channel modes, the hit of Digidrum track i on `note`
// gives way when the track of its channel holds a note in this row of the Song, as STYMREPL reads the fields of the
// row: an active track, not at a division of its own, whatever its CND and its Dxx.
bool Impl::digiYields(int i, double note) const noexcept {
    if (!global.digiNoteFirst || studio() || dmaTrack(i) || !laneDigi(i)) return false;
    const TrackPatch& src = tracks[size_t(i)].patch;
    if (src.generator != Generator::Digidrum) return false;
    const int k = chipOfTrack(i);
    const int ch =
        digiChannelOf(k, digiSlotOf(src, note, padSlot, true, &digiPadsOf(src, VoiceTag::Sequencer, i)), true);
    if (ch < 0 || ch > 2) return false;
    const int max = trackCount();
    for (int y = 0; y < max; ++y) {
        if (y == i || chipOfTrack(y) != k || dmaTrack(y) || laneDigi(y) || laneVoice(y) != k * 3 + ch) continue;
        int p = 1, q = 1;
        return tracks[size_t(y)].mix.enabled && !trackDiv(y, p, q) && lanes[size_t(y)].noteRow == songRow;
    }
    return false;
}

// ins: instrument of the step (INS row), 0 for the sound of the track.
void Impl::laneTrigger(int i, double note, double level, int gen, double drumTr, int ins, uint64_t c) noexcept {
    const Instrument* x = instrument(ins);
    if (!studio() && !dmaTrack(i) && laneDigi(i)) {
        // A Digidrum note takes the ST channel of its sample, or that of the Digidrum track: the note
        // the track still plays on another channel stops there.
        const int g = laneGen(i, ins, gen);
        const TrackPatch& src = x ? x->patch : tracks[size_t(i)].patch;
        const bool digi = (g >= 0 ? Generator(g) : src.generator) == Generator::Digidrum;
        const int k = chipOfTrack(i);
        const int own =
            digi ? digiChannelOf(k, digiSlotOf(src, note, padSlot, true, &digiPadsOf(src, VoiceTag::Sequencer, i)), true)
                 : -1;
        const int was = laneVoice(i);
        laneDigiCh[size_t(i)] = int8_t(own);
        const int now = laneVoice(i);
        if (now != was && voices[size_t(was)].track == i) killLane(was, true, c);
    }
    const int vi = laneVoice(i);
    Voice& v = voices[size_t(vi)];
    // 16 to 64 channels: a Chipdrum hit with a release goes on to its release on a chord voice of the track.
    if (studio() && v.on && v.track == i && drumRelMs(v) > 0) laneTail(i, c);
    if (!studio() && !dmaTrack(i)) {
        // A Digidrum hit that takes the channel of a note held by another track keeps that note, which plays on at
        // the end of the hit (Indus, 10/11/2026 16:55); a hit after a hit keeps the note the first one took.
        // In Ticks only,: the prototype, which had no Ticks, dropped the note (kept in BPM).
        if (ticksTiming() && laneDigi(i) && v.on && v.tag == VoiceTag::Sequencer && v.track != i && !isDrum(v.gen) &&
            !v.fading() && v.stage != 4) {
            held[size_t(vi)] = v;
            heldOn[size_t(vi)] = true;
        } else if (!(laneDigi(i) && v.on && v.track == i)) {
            heldOn[size_t(vi)] = false;
        }
        v.chip = vi / 3;
        v.channel = vi % 3;
    }
    setupVoice(v, note, lanePatch(i, ins).volume, VoiceTag::Sequencer, i, level, c, laneGen(i, ins, gen), drumTr,
               x ? &x->patch : nullptr);
    v.ins = uint16_t(x ? ins : 0);
    seqLogPush('T', vi, int(v.gen), 0, note, level, v.drumTr, i);
    touch(vi, c);
    if (!studio()) updateMutes(c);
}

// A CUT (`cut`: Cxx, the CUT row of the drums, the end of a hit) with Fade in 16 to 64 channels fades the voice out in
// 5 ms (or the length set), to silence, a DMA sample without loop too (Indus, 30/10/2026 03:31-03:35).
void Impl::killLane(int vi, bool hard, uint64_t c, bool cut) noexcept {
    Voice& v = voices[size_t(vi)];
    if (!v.on || v.tag != VoiceTag::Sequencer || v.fading() || (!hard && v.stage == 4)) return;
    if (!hard && drumRelMs(v) > 0) relVoice(v, 32, c);  // the end of a Chipdrum hit with a release
    else if (cut && softCut()) hardFade(v, 64, c, cutFadeRate());
    else if (hard) hardFade(v, 8, c);
    else relVoice(v, 32, c);
    seqLogPush('K', vi, hard ? 1 : 0);
    touch(vi, c);
}

// MIX of the step (SRC row): 1 Tone, 2 Noise, 3 Tone+Noise with the volume mode of the note; 4 Env, 5 Tone+Env,
// 6 Noise+Env, 7 Tone+Noise+Env with the volume on the envelope (sixth DAW test, item 79); 8 Off, neither
// square nor noise. Not applicable to the drums, the Sync Buzzer and DMA.
void Impl::applyMix(int vi, int m, uint64_t c) noexcept {
    Voice& v = voices[size_t(vi)];
    if (!m || isDrum(v.gen) || v.gen == Generator::SyncBuzzer || v.gen == Generator::Dma) return;
    const int bits = seqMixBits(m);
    v.toneOn = (bits & 1) != 0;
    v.noiseOn = (bits & 2) != 0;
    v.envVolume = seqMixEnv(m) || v.baseEnv;
    seqLogPush('M', vi, v.toneOn, v.noiseOn);
    touch(vi, c);
}

// On a tie: MIX of the step if it is set, otherwise back to the mix of the track (or of the sounding instrument).
void Impl::applyMixDef(int vi, int track, int ins, int m, uint64_t c) noexcept {
    Voice& v = voices[size_t(vi)];
    if (isDrum(v.gen) || v.gen == Generator::SyncBuzzer || v.gen == Generator::Dma) return;
    if (m) {
        applyMix(vi, m, c);
        return;
    }
    if (v.mixOv) return;  // the MIX row of the table holds this frame: it comes back to the sound by itself
    v.toneOn = lanePatch(track, ins).toneOn;
    v.noiseOn = lanePatch(track, ins).noiseOn;
    v.envVolume = v.baseEnv;
    seqLogPush('M', vi, v.toneOn, v.noiseOn);
    touch(vi, c);
}

// FX on a tie or a slide: change of generator without retriggering.
void Impl::liveFx(int vi, int track, int ins, int fxv, uint64_t c) noexcept {
    if (!fxv) return;
    Voice& v = voices[size_t(vi)];
    const int eff = kSeqFxGen[size_t(std::min(fxv, kSeqFxMax))];
    if (eff < 0 || eff == int(Generator::Chipdrum) || eff == int(v.gen) || isDrum(v.gen) || v.gen == Generator::Dma) return;
    v.gen = Generator(eff);
    if (v.gen == Generator::SyncBuzzer) {
        v.envVolume = true;
        v.toneOn = v.noiseOn = false;  // its EP as set, above 3200 too
    } else {
        const TrackPatch& p = lanePatch(track, ins);
        v.envVolume = p.envelopeVolume;
        v.toneOn = p.toneOn;
        v.noiseOn = p.noiseOn;
        v.envPeriod = p.envPeriod;
    }
    v.sidHigh = true;
    v.wavePos = 0;
    v.shape = v.trackShape;
    primeBuzz(v);
    v.baseGen = v.gen;  // the GEN row of the sequences comes back to it
    v.genOv = false;
    tuneEnv(v, applyPitch(v));
    startTimer(v, c);
    seqLogPush('F', vi, eff);
    touch(vi, c);
}

// -------------------------------------------------------------------------------------- Chord voices
bool Impl::polyAny(const SeqLane& l, int st) const noexcept {
    for (const auto& vp : l.vpat)
        if (vp[size_t(st)] >= 0) return true;
    return false;
}

// each chord voice lasts its steps (rows dur2-dur6), counted at the start of each step of the track.
void Impl::polyAge(int i, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    for (int k = 0; k < kSeqChordVoices; ++k) {
        if (L.polyLeft[size_t(k)] <= 0 || --L.polyLeft[size_t(k)] > 0) continue;
        const int vi = kLaneVoices + i * kSeqChordVoices + k;
        Voice& v = voices[size_t(vi)];
        if (!v.on) continue;
        relVoice(v, 64, c);
        seqLogPush('R', vi);
        touch(vi, c);
    }
}

// Voices 2 to 8 of the step (32-channel, polyphonic tracks): seven voices per track, one per rank, lent to another
// rank while their own note is still held or in its release.
void Impl::polyTrigger(int i, const SeqLane& l, int st, double level, int mix, int64_t gateHold, double drumTr,
                       int ins, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    // Already handled for this row. Counted by row, not by seq.stepAbs (bug review 26/11/2026): the Piano Roll's
    // selection loop plays a step number again and a track of a faster division plays several rows in one step.
    if (L.polyDone == L.rowSerial) return;
    L.polyDone = L.rowSerial;
    if (!studio()) return;  // 3-channel: only one channel per track
    const Instrument* x = instrument(ins);
    const TrackPatch& p = x ? x->patch : tracks[size_t(i)].patch;
    if (p.mono) return;
    const bool drum = isDrum(tracks[size_t(i)].patch.generator);
    // Deviation: the note of rank k takes the voice of rank k while it is silent; when an earlier note
    // of the track still holds it (its steps are not over) or is in its release there, it takes a silent rank,
    // otherwise the oldest of the ranks in their release, which gives way, so that overlapping notes all sound to the
    // end of their release. The prototype gave each rank one voice, and the new note cut the one there. When every
    // rank is held, the note takes its own, as before; the hits of a kit keep their rank.
    const auto chordVoice = [&](int k) -> const Voice& {
        return voices[size_t(kLaneVoices + i * kSeqChordVoices + k)];
    };
    std::array<double, kSeqChordVoices> notes{};
    std::array<int, kSeqChordVoices> rank{};
    std::array<bool, kSeqChordVoices> taken{};
    for (int k = 0; k < kSeqChordVoices; ++k) {
        notes[size_t(k)] = seqNote(l, i, k + 1, st);
        rank[size_t(k)] = -1;
        if (notes[size_t(k)] >= 0 && (drum || (L.polyLeft[size_t(k)] <= 0 && !chordVoice(k).on))) {  // its own rank
            rank[size_t(k)] = k;
            taken[size_t(k)] = true;
        }
    }
    for (int k = 0; k < kSeqChordVoices; ++k) {
        if (notes[size_t(k)] < 0 || rank[size_t(k)] >= 0) continue;
        int best = -1;
        for (int j = 0; j < lentRanks; ++j) {
            if (taken[size_t(j)] || L.polyLeft[size_t(j)] > 0) continue;
            if (!chordVoice(j).on) {
                best = j;
                break;
            }
            if (best < 0 || chordVoice(j).age < chordVoice(best).age) best = j;
        }
        rank[size_t(k)] = best >= 0 ? best : k;
        taken[size_t(rank[size_t(k)])] = true;
    }
    // uxx: the voices one after the other, by pitch, xx - 15 ticks apart (up: the lowest first).
    const int su = seqCmdParam(l.cmdAt(SeqCmd::Strum, st)) - kStrumCmdCenter;
    std::array<int, kSeqChordVoices> order{};
    if (su != 0 && l.cmdAt(SeqCmd::Strum, st)) {
        std::array<int, kSeqChordVoices> byPitch{};
        int n = 0;
        for (int r = 0; r < kSeqChordVoices; ++r)
            if (notes[size_t(r)] >= 0) byPitch[size_t(n++)] = r;
        // An insertion sort (stable, without allocation: std::stable_sort takes a buffer from the heap, not in the
        // audio thread).
        const auto before = [&](int a, int b) {
            return su > 0 ? notes[size_t(a)] < notes[size_t(b)] : notes[size_t(a)] > notes[size_t(b)];
        };
        for (int m = 1; m < n; ++m) {
            const int voice = byPitch[size_t(m)];
            int j = m;
            for (; j > 0 && before(voice, byPitch[size_t(j - 1)]); --j) byPitch[size_t(j)] = byPitch[size_t(j - 1)];
            byPitch[size_t(j)] = voice;
        }
        for (int j = 0; j < n; ++j) order[size_t(byPitch[size_t(j)])] = j + 1;
    }
    for (int r = 0; r < kSeqChordVoices; ++r) {
        const double note = notes[size_t(r)];
        if (note < 0) continue;
        const int k = rank[size_t(r)];
        const int d = std::max(1, int(l.vdur[size_t(r)][size_t(st)]));
        L.strum[size_t(k)].in = 0;
        const int64_t late = order[size_t(r)] ? int64_t(std::floor(tickSamples(order[size_t(r)] * std::abs(su)))) : 0;
        if (late > 0) {  // started by laneSample when its countdown ends
            LaneState::Strum& sp = L.strum[size_t(k)];
            sp = {late, note, level, drumTr, mix, ins, d, gateHold};
            L.polyLeft[size_t(k)] = drum ? 0 : d;  // the rank is held from now on
            continue;
        }
        polyStart(i, k, note, level, mix, gateHold, drumTr, ins, d, c);
    }
}

// One chord voice of a step on rank k (polyTrigger, or later for a strum).
void Impl::polyStart(int i, int k, double note, double level, int mix, int64_t gateHold, double drumTr, int ins,
                     int dur, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    const Instrument* x = instrument(ins);
    const TrackPatch& p = x ? x->patch : tracks[size_t(i)].patch;
    const bool drum = isDrum(tracks[size_t(i)].patch.generator);
    const int vi = kLaneVoices + i * kSeqChordVoices + k;
    Voice& v = voices[size_t(vi)];
    setupVoice(v, note, p.volume, VoiceTag::Chord, i, level, c, laneGen(i, ins, -1), drum ? drumTr : 1,
               x ? &x->patch : nullptr);
    v.ins = uint16_t(x ? ins : 0);
    seqLogPush('T', vi, int(v.gen), 1, note, level, v.drumTr, i);
    touch(vi, c);
    applyMixDef(vi, i, ins, mix, c);
    // The hits of a kit play to the end; a one-step melodic voice follows the gate, otherwise lasts its steps.
    L.polyLeft[size_t(k)] = drum ? 0 : dur;
    L.polyOff[size_t(k)] = !drum && dur == 1 ? gateHold : 0;
}

// Polyphonic track in 16 to 64 channels (24/10/2026): before a new note, the note of the track's voice moves,
// as it sounds (its envelope, its channel and its share of the buses), to a chord voice of the track, where it goes on
// to its release, or carries on with it; the track's voice is then free for the new note. A chord voice that no chord
// note holds: a silent one, otherwise the oldest of those in their release, which gives way. False (the note is cut, as
// in the prototype) on a Monophonic track, in the 3-channel modes, for a drum, a note without release or one already
// fading, and when the chords hold all seven voices.
bool Impl::laneTail(int i, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    const int vi = laneVoice(i);
    Voice& v = voices[size_t(vi)];
    // A Chipdrum hit with a release moves too, released or in its release, so that the next hit leaves it its
    // tail.
    const bool drumTail = v.on && v.tag == VoiceTag::Sequencer && drumRelMs(v) > 0;
    if (!studio() || !v.on || v.tag != VoiceTag::Sequencer ||
        (!drumTail && (lanePatch(i, L.ins).mono || v.fading() || isDrum(v.gen) || !v.adsrOn || v.rel <= 0)))
        return false;
    int ti = -1, tk = -1;
    for (int k = 0; k < lentRanks; ++k) {
        if (L.polyLeft[size_t(k)] > 0) continue;  // a note of a chord still holds it
        const int j = kLaneVoices + i * kSeqChordVoices + k;
        const Voice& t = voices[size_t(j)];
        if (!t.on) {
            ti = j;
            tk = k;
            break;
        }
        if ((t.stage == 4 || t.fading()) && (ti < 0 || t.age < voices[size_t(ti)].age)) {
            ti = j;
            tk = k;
        }
    }
    if (ti < 0) return false;
    Voice& t = voices[size_t(ti)];
    if (t.on) {  // its share of the buses goes first
        t.on = false;
        seqLogPush('O', ti);
        touch(ti, c);
    }
    t = v;
    vch[size_t(ti)] = vch[size_t(vi)];
    t.tag = VoiceTag::Chord;
    v.on = false;  // the buses now hold the tail's share, the same
    v.echoId = 0;
    v.cL = v.cR = v.sL = v.sR = v.cM = v.sM = v.cMeter = v.cMeterD = 0;
    touch(vi, c);
    L.polyLeft[size_t(tk)] = 0;
    L.polyOff[size_t(tk)] = 0;
    relVoice(t, 32, c);  // the repeats of its echo end with it
    seqLogPush('R', ti);
    touch(ti, c);
    return true;
}

// The Chipdrum hits with a release that the chord voices of the track play (several hits on a step) are let go with
// the track's hit, at the end of its steps or at the next hit; without a release they play to their end.
void Impl::drumChordsRelease(int i, uint64_t c) noexcept {
    for (int k = 0; k < kSeqChordVoices; ++k) {
        const int vi = kLaneVoices + i * kSeqChordVoices + k;
        Voice& v = voices[size_t(vi)];
        if (!v.on || v.track != i || v.tag != VoiceTag::Chord || v.fading() || drumRelMs(v) <= 0) continue;
        relVoice(v, 32, c);
        seqLogPush('R', vi);
        touch(vi, c);
    }
}

// Immediate silencing of the chord voices of the track (CUT of the drums, MIDI Start); a CUT (`cut`) with Fade in 16
// and 32 channels fades them out in 5 ms instead.
void Impl::hardPoly(int i, uint64_t c, bool cut) noexcept {
    LaneState& L = lanes[size_t(i)];
    const bool soft = cut && softCut();
    for (int k = 0; k < kSeqChordVoices; ++k) {
        const int vi = kLaneVoices + i * kSeqChordVoices + k;
        Voice& v = voices[size_t(vi)];
        if (v.on) {
            if (!soft) v.on = false;
            else if (!v.fading()) hardFade(v, 64, c, cutFadeRate());
            seqLogPush('O', vi);
            touch(vi, c);
        }
        L.polyLeft[size_t(k)] = 0;
        L.polyOff[size_t(k)] = 0;
        L.strum[size_t(k)].in = 0;
    }
}

// ------------------------------------------------------------------------------------------------ Slides
// Target of an SLD set at step st: the next note of the track, k steps away (empty steps held or slid in between).
int Impl::slideTarget(int i, const SeqLane& l, int st, int& k) const noexcept {
    const int len = trackLen(i);
    k = 1;
    while (k < len) {
        const size_t s = size_t((st + k) % len);
        if (l.pat[s] >= 0 || !(l.slide[s] || l.tie[s])) break;
        ++k;
    }
    return k < len ? int(seqNote(l, i, 0, (st + k) % len)) : -1;
}

// SLD on step st of track i: voice vi slides to the next note of the track (slideTarget), over the steps up to it,
// with a seed tied to the position so that a replay draws the same Random walk.
void Impl::armSlide(int vi, int i, const SeqLane& l, int st, double stepSamp, uint64_t c) noexcept {
    if (!l.slide[size_t(st)]) return;
    int k = 1;
    const int tgt = slideTarget(i, l, st, k);
    Voice& v = voices[size_t(vi)];
    if (tgt < 0 || double(tgt) == double(v.note) + v.fine) return;
    slideTo(v, tgt, std::max(1.0, stepSamp * k), c, seqHash(seq.stepAbs, vi, 3));
    seqLogPush('S', vi, int(v.glideN), int(v.curve), tgt);
    touch(vi, c);
}

// SLD on an arpeggiated step: the base of the arpeggio slides towards the next note.
void Impl::armArpSlide(int i, const SeqLane& l, int st, double stepSamp) noexcept {
    LaneState& L = lanes[size_t(i)];
    L.arpGl = 0;
    L.arpGlNow = 0;
    L.arpGlN = 0;
    if (!l.slide[size_t(st)]) return;
    int k = 1;
    const int tgt = slideTarget(i, l, st, k);
    if (tgt < 0 || tgt == L.arpNote) return;
    const double vbl = vblHzD();
    const double hz = studio() ? vbl * 16 : vbl;
    L.arpGl = tgt - L.arpNote;
    L.arpGlN = std::max(1, int(jsRound(stepSamp * k / double(hostRate()) * hz)));
    L.arpGlLeft = L.arpGlN;
    L.arpGlHz = hz;
    L.arpGlP = 0;
    L.arpGlCv = l.slc[size_t(st)];
}

// Change of curve in the middle of a slide: same target, new profile from the current pitch.
void Impl::reshapeSlide(int vi, int cv) noexcept {
    Voice& v = voices[size_t(vi)];
    // (a step of the slide due within the host sample first, as when a slide stops)
    if (glideDueNow(v, at())) glideStep(v, at());
    // Only a slide in progress takes the new profile: none, a new glide of one frame would jump.
    if (v.glide == 0 || v.nextGlide == kNever || !(v.fCur > 0) || !(v.fTarget > 0)) return;
    const uint32_t left = v.glide;
    v.f0 = v.fCur;
    v.glideN = v.glide = left;
    v.curve = SlideCurve(std::clamp(cv, 0, kSlideCurves - 1));
    v.seed = seqHash(seq.stepAbs, vi, 4);
    seqLogPush('H', vi, int(left), cv);
}

// End of the slide in progress. snap: the note has arrived, it settles on its target.
void Impl::holdGlide(int vi, bool snap, uint64_t c) noexcept {
    Voice& v = voices[size_t(vi)];
    stopGlide(v, c);
    if (snap && v.fTarget > 0 && v.fCur != v.fTarget) {
        v.fCur = v.fTarget;
        // As a slide step does: the timer's own rate (pitchedTimerHz) and the read step of a DMA sample.
        v.tp = squareTp(v, slideHz(v, PitchTarget::Square));
        if (pitchedTimer(v)) v.timerHz = pitchedTimerHz(v, slideHz(v, PitchTarget::Timer));
        else if (v.gen == Generator::Dma) v.pcmStep = slideHz(v, PitchTarget::Timer) / v.pcmRootHz;
        retuneTimer(v, c);
    }
    seqLogPush('G', vi, snap ? 1 : 0);
    touch(vi, c);
}

// Panning of the step (PAN row): replaces that of the mixer for the voices of the track; NaN: that of the mixer.
void Impl::setStepPan(int i, double pan, uint64_t c) noexcept {
    const double old = panStep[size_t(i)];
    if ((std::isnan(old) && std::isnan(pan)) || old == pan) return;
    panStep[size_t(i)] = pan;
    seqLogPush('P', i, 0, 0, std::isnan(pan) ? 9 : pan);
    refreshLive();
    if (!studio() && !dmaTrack(i)) return;  // 3-channel: mono, except the DMA tracks
    for (int v = 0; v < kVoices; ++v)
        if (voices[size_t(v)].on && voices[size_t(v)].track == i) touch(v, c);
}

// Stop or jump of the host: the tracks take the panning of the mixer again, but the sequencer notes being released
// keep that of their PAN row to the end (a stereo song stays stereo while it stops). Their Insert and Send too.
void Impl::dropStepPans(uint64_t c) noexcept {
    for (Voice& v : voices)
        if (v.on && v.track >= 0 && v.tag != VoiceTag::Manual && v.tag != VoiceTag::Arp && std::isnan(v.panHeld))
            v.panHeld = panStep[size_t(v.track)];
    for (int i = 0; i < kTracks; ++i) {
        setStepPan(i, kNoPan, c);
        setStepMix(i, kNoPan, kNoPan, c);
        fxSlotNow[size_t(i)] = 0;  // their effects too
    }
    masterSlotNow = 0;
}

// FX and SND rows of the step: the Insert and the Send of track i, 0 to 1 (NaN: those of the track). The
// Insert moves in a straight line over the next render (mixTaps); a new Send reaches the voices that sound, as a pan.
void Impl::setStepMix(int i, double insert, double send, uint64_t c) noexcept {
    stepInsert[size_t(i)] = insert;
    const double old = stepSend[size_t(i)];
    if ((std::isnan(old) && std::isnan(send)) || old == send) return;
    stepSend[size_t(i)] = send;
    refreshLive();
    if (!studio()) return;  // the 3-channel modes have no send
    for (int v = 0; v < kVoices; ++v)
        if (voices[size_t(v)].on && voices[size_t(v)].track == i) touch(v, c);
}

// --------------------------------------------------------------------------------------------- One step
// Step of track i at cycle c (stepSamp: duration of the step in samples): chords, CND, RTG and PAN, then the hits of
// a drum track or the notes, ties, slides and arpeggio of a melodic track, with their gate countdowns.
void Impl::laneStep(int i, double stepSamp, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    const TrackParams& tp = tracks[size_t(i)];
    L.vg = false;
    if (!tp.mix.enabled) return;
    L.offPos16 = -1;
    const SeqLane& l = seqLane(i);
    const int vi = laneVoice(i);
    const int len = trackLen(i);
    const int st = trackStep(i);
    const size_t s = size_t(st);
    const bool drumTrack = isDrum(tp.patch.generator);
    // INS of the step, not applicable to the drums (but for the pads of a Digidrum track); 00: the
    // instrument chosen by Program Change.
    const int insStep = drumTrack ? 0 : l.ins[s] ? l.ins[s] : program[size_t(i)];
    L.rand = seqHash(seq.stepAbs, i, 2) | 1u;  // state of the Random track arpeggio (xorshift: never 0)
    if (!drumTrack) polyAge(i, c);
    double n = seqNote(l, i, 0, st);
    // VOL: a step without a note whose VOL is left at 15 sets nothing, the note held there keeps the level
    // in force (seqVolAt() gives the same from the pattern alone, for the editors and the exports).
    if (drumTrack || seqVolSet(l, st)) L.volNow = uint8_t(seqVol(l.vol[s]));
    else if (!seqHeldAt(l, st)) L.volNow = 15;  // (no note held there)
    const double lvl = seqLevel(i, L.volNow);
    L.volSub = seqSub(i, L.volNow);  // Subtracted volume
    // Gxx: the level of the step glides to that of the next step over the step, frame after frame (the notes
    // attacked here wake their VBL frames for it, laneSliding; those that sound already wake now).
    if (!drumTrack && l.cmdAt(SeqCmd::VolGlide, st)) {
        L.vg = true;
        L.vgFrom = lvl;
        const int nx = (st + 1) % len;  // (a held step where nothing is set: no glide)
        const int nextVol = seqVolSet(l, nx) ? seqVol(l.vol[size_t(nx)]) : seqHeldAt(l, nx) ? L.volNow : 15;
        L.vgTo = seqLevel(i, nextVol);
        L.vgSubFrom = L.volSub;
        L.vgSubTo = seqSub(i, nextVol);
        L.vgVolFrom = L.volNow;
        L.vgVolTo = uint8_t(std::clamp(nextVol, 0, 15));
        L.vgStart = c;
        L.vgLen = std::max<uint64_t>(1, uint64_t(stepSamp / std::max<uint32_t>(1, hostRate()) * clock().hz()));
        forLaneVoices(i, [&](int, Voice& w) {
            if (!isDrum(w.gen)) wakeVbl(w, c);
        });
    }
    // Drum hits are transposed by a ratio from the step's OCT and TON, 2^((OCT × 12 + TON) / 12).
    const double drumTr = drumTrack ? std::pow(2.0, (l.oct[s] * 12 + l.ton[s]) / 12.0) : 1.0;
    if (n < 0 && polyAny(l, st))  // chord without a root
        polyTrigger(i, l, st, lvl, l.mix[s], std::max<int64_t>(1, int64_t(std::floor(stepSamp))), drumTr, insStep, c);
    Voice* v = &voices[size_t(vi)];
    if (n >= 0 && l.cnd[s] && !cndPass(l.cnd[s], cndCycle(i, len), i)) n = -1;
    // Digidrum priority Note: a hit on the channel whose track has a note in this row is left out.
    if (n >= 0 && drumTrack && digiYields(i, n)) n = -1;
    // RTG: retriggers of the step (the sound of the step, level × 0.92).
    L.rtLeft = 0;
    if (n >= 0 && l.rtg[s] > 0) {
        const int hits = l.rtg[s] + 1;
        L.rtLeft = hits - 1;
        L.rtPeriod = std::max<int64_t>(1, int64_t(std::floor(stepSamp / hits)));
        L.rtClk = L.rtPeriod;
        // The routine's hits: every d / hits from the step's start, a sample early (up to 4 hits).
        L.rtPer16 = std::max<int64_t>(1, (int64_t(lineTicks(seq.step)) << 16) / hits);
        L.rtPos16 = stepPos16 >= 0 && !L.lateStep && hits <= 4 ? stepPos16 + L.rtPer16 - sample16() : -1;
        L.rtNote = n;
        L.rtLevel = lvl * 0.92;
        L.rtGen = drumTrack || !l.fx[s] ? -1 : kSeqFxGen[size_t(std::min<int>(l.fx[s], kSeqFxMax))];
        L.rtMix = drumTrack ? 0 : l.mix[s];
        L.rtDrumTr = drumTr;
        L.rtIns = insStep;
    }
    // PAN row: v × 10 + 101 for v from −10 to +10, so −1 to 1; 0 leaves the panning of the mixer.
    setStepPan(i, l.pnr[s] ? (l.pnr[s] - 101) / 100.0 : kNoPan, c);
    // 3-channel: a Digidrum occupies the channel of the track (stolen channel); the melodic track gives up its step.
    // (In 32-channel mode, the voice of the track is its own: a Digidrum there comes from an instrument of the
    // track.)
    // A note that the step attacks late (Dxx) takes the channel back: in the tune it comes after the hit, which it cuts
    // (Indus, 09/11/2026 07:56).
    if (!studio() && v->on && v->gen == Generator::Digidrum && tp.patch.generator != Generator::Digidrum) {
        // A note at the step where the Digidrum track stops its hit (C00) takes the channel too.
        const bool drumCut = n >= 0 && v->track >= 0 && v->track != i && lineCmd(v->track, SeqCmd::Cut) != 0 &&
                             seqCmdParam(lineCmd(v->track, SeqCmd::Cut)) == 0;
        if (!(L.lateStep && n >= 0) && !drumCut) {
            L.offIn = 0;
            // The note the hit keeps: a tied step goes on with it, its GAT ending it; any other drops it.
            if (heldOn[size_t(vi)] && held[size_t(vi)].track == i) {
                const int len = std::max(1, trackLen(i));
                const size_t next = size_t((int(s) + 1) % len);
                if (n >= 0 || !l.tie[s]) heldOn[size_t(vi)] = false;
                else if (l.gat[s] && !(l.tie[next] && l.pat[next] < 0))
                    L.offIn = std::max<int64_t>(1, int64_t(std::floor(l.gat[s] / 100.0 * stepSamp)));
            }
            return;
        }
        heldOn[size_t(vi)] = false;
        hardFade(*v, 8, c);
        touch(vi, c);
    }
    // ---- Drums (Digidrum, Chipdrum): notes = hits, CUT, VOL, OCT and TON ----
    if (drumTrack) {
        if (tp.patch.generator == Generator::Chipdrum && l.tie[s] && v->on) return;  // TIE: no retriggering
        if (l.cut[s] && n < 0 && v->on && isDrum(v->gen)) {  // CUT alone: stops the current hit
            killLane(vi, false, c, true);
            hardPoly(i, c, true);
        }
        if (n >= 0) {
            // INS of a Digidrum track: a Digidrum instrument's pads for this hit.
            const Instrument* kit = tp.patch.generator == Generator::Digidrum ? instrument(l.ins[s]) : nullptr;
            const int digiKit = kit && kit->patch.generator == Generator::Digidrum ? l.ins[s] : 0;
            // After a Digidrum hit with SLD, as a melodic note slides to the next: the next hit from the same
            // pad does not restart the sample that still plays, which goes on at this step's OCT and TON (a digidrum
            // whose rate changes during the hit). TIE keeps its meaning: the hit held over the tied steps after it.
            const bool retune = tp.patch.generator == Generator::Digidrum && L.digiSlide && v->on &&
                                v->gen == Generator::Digidrum && v->tag == VoiceTag::Sequencer && !v->fading() &&
                                v->note == int(n) && L.digiKit == digiKit;
            if (retune) {
                v->drumTr = drumTr;
                applyPitch(*v);
                retuneTimer(*v, c);
                seqLogPush('L', vi, 0, 0, v->accent);
            } else {
                L.digiKit = digiKit;
                drumChordsRelease(i, c);
                laneTrigger(i, n, lvl, -1, drumTr, 0, c);
                polyTrigger(i, l, st, lvl, l.mix[s], 0, drumTr, 0, c);
            }
            L.digiSlide = l.slide[s] != 0;
            // A hit that its step attacks late (Dxx) plays the rest of that step (stepSamp), then whole steps.
            const double whole = L.lateStep && L.delayStep > 0 ? L.delayStep : stepSamp;
            int hold = 1;  // duration of the note in the grid (one step at least)
            // In Ticks, the hold stops at the end of the pattern, whose next one is the Song's; the
            // prototype, which had no Ticks, went round the pattern.
            const int holdMax = ticksTiming() ? len - st : len;
            if (l.tie[s] || l.slide[s])  // SLD holds it too, until the next hit retunes it
                while (hold < holdMax && l.tie[size_t((st + hold) % len)] && l.pat[size_t((st + hold) % len)] < 0) ++hold;
            L.drumOver = ticksTiming() && (l.tie[s] || l.slide[s]) && hold >= holdMax;
            if (L.drumOver) {
                // Only where the next pattern's first step goes on with it (tied, no hit): the step of the pattern
                // queued next (the next Song entry), as heldStep reads it.
                const SeqLane* nl = &nextSeqLane(i, l);
                L.drumOver = nl->tie[0] && nl->pat[0] < 0 && !nl->cut[0];
            }
            // A held hit goes on until the next one when that one waits for a Dxx: the sample is not cut at
            // the start of its step.
            double late = 0;
            if ((l.tie[s] || l.slide[s]) && hold < len && l.pat[size_t((st + hold) % len)] >= 0)
                if (const uint16_t d = l.cmdAt(SeqCmd::Delay, int((st + hold) % len))) {
                    const double t = tickSamples(seqCmdParam(d));
                    if (t > 0 && t < whole) late = t;
                }
            // In Ticks, stopped a quarter of a replay tick before the step that follows: the tick that starts
            // there no longer plays it, as the tune's frame after the hit does not (the steps falling on the ticks).
            const double early = ticksTiming() ? std::min(whole, tickSamples(1)) / 4 : 0.0;
            // With SLD before a hit, the sample plays on into that step, whose hit retunes it (and cuts it in turn).
            const bool slideOn = l.slide[s] && hold < len && l.pat[size_t((st + hold) % len)] >= 0;
            L.cutIn = std::max<int64_t>(
                1, int64_t(std::floor(stepSamp + whole * (slideOn ? hold : hold - 1) + late - (slideOn ? 0 : early))));
            // Held to the end of the pattern: on into the next pattern's first step, which goes on with it or ends it.
            if (L.drumOver) L.cutIn = std::max<int64_t>(1, int64_t(std::floor(stepSamp + whole * hold)));
        } else if (L.drumOver) {
            // The first step of the pattern after a hit held to the end of the one before: tied, the hit goes
            // on over its tied steps; otherwise it stops here.
            L.drumOver = false;
            if (v->on && v->track == i && isDrum(v->gen) && L.cutIn > 0) {
                if (l.tie[s] && !l.cut[s]) {
                    int hold = 1;
                    const int holdMax = len - st;
                    while (hold < holdMax && l.tie[size_t(st + hold)] && l.pat[size_t(st + hold)] < 0) ++hold;
                    L.drumOver = hold >= holdMax;
                    double late = 0;
                    if (hold < holdMax)
                        if (const uint16_t d = l.cmdAt(SeqCmd::Delay, st + hold)) {
                            const double t = tickSamples(seqCmdParam(d));
                            if (t > 0 && t < stepSamp) late = t;
                        }
                    const double early = std::min(stepSamp, tickSamples(1)) / 4;
                    L.cutIn = std::max<int64_t>(
                        1, int64_t(std::floor(L.drumOver ? stepSamp * (hold + 1) : stepSamp * hold + late - early)));
                } else {
                    L.cutIn = 1;
                }
            }
        }
        L.offIn = 0;  // no gate: the hits play to the end
        return;
    }
    // ---- Melodic track ----
    // A note of the track's arpeggio let go by its gate or silent by its volume still holds the step.
    const bool sounding = (v->on && v->tag == VoiceTag::Sequencer && !v->fading() && v->stage != 4) ||
                          (L.arpGated && L.arpNote >= 0 && v->tag == VoiceTag::Sequencer);
    // Instrument: that of the step for an attacked note; ties, slides and a note reached by a slide
    // keep that of the sounding note.
    if (n >= 0 && !(L.slidePend && sounding)) L.ins = insStep;
    if (n >= 0) L.heldNote = n;
    const bool arpOn = laneArp(i, L.ins).on;
    const double gPct = l.gat[s] ? l.gat[s] / 100.0 : tp.seq.gate;
    const int64_t gateHold = std::max<int64_t>(1, int64_t(std::floor(gPct * stepSamp)));
    const int mix = l.mix[s];
    if (n < 0) {
        if (L.slidePend && (l.slide[s] || l.tie[s]) && sounding) {  // SLD/TIE: the tie continues
            const int cv = l.slc[s];
            if (cv && v->glide > 0 && cv != int(v->curve)) reshapeSlide(vi, cv);
            if (arpOn && L.arpGl) {  // ARP = 0: root alone, ARP = 1: resume
                const bool was = L.arpHold;
                L.arpHold = !L.arp;
                if (was && !L.arpHold) {
                    L.arpIdx = -1;
                    L.arpSch.active = L.arpGated = false;
                    L.arpDir = 1;
                    L.arpPhase = 1;
                }
            }
            applyMixDef(vi, i, L.ins, mix, c);
            liveFx(vi, i, L.ins, l.fx[s], c);
            forLaneVoices(i, [&](int k, Voice&) { relevel(k, i, L.ins, lvl, c); });  // VOL
            L.arpLvl = lvl;
            return;
        }
        if (l.tie[s] && L.tiedHold && sounding) {
            applyMixDef(vi, i, L.ins, mix, c);
            liveFx(vi, i, L.ins, l.fx[s], c);
            heldStep(i, l, s, lvl, stepSamp, arpOn, c);
            return;
        }
        L.tiedHold = L.slidePend = false;
        if (!(v->on && isDrum(v->gen))) killLane(vi, false, c);  // a drum (FX row) plays to the end
        L.arpNote = -1;
        L.offIn = 0;
        return;
    }
    if (L.slidePend && sounding) {
        // The previous note carried SLD: the slide is already armed towards this one.
        const bool arpHere = L.arp && arpOn;
        const bool arpWas = L.arpNote >= 0 || L.arpGl != 0;
        if (arpHere) holdGlide(vi, false, c);  // the arpeggio imposes the pitches
        else if (arpWas) {                      // it stops: the target note starts afresh
            holdGlide(vi, false, c);
            killLane(vi, true, c);
            laneTrigger(i, n, lvl, -1, 1, L.ins, c);
            v = &voices[size_t(vi)];
        } else if (double(v->note) + v->fine != n) {  // unexpected target: short catch-up
            slideTo(*v, int(n), std::max(1.0, std::min(double(gateHold), stepSamp) * 0.85), c,
                    seqHash(seq.stepAbs, vi, 3));
            seqLogPush('S', vi, int(v->glideN), int(v->curve), n);
            touch(vi, c);
        } else {
            holdGlide(vi, true, c);
        }
        v->slcOv = l.slc[s];
        armSlide(vi, i, l, st, stepSamp, c);
        // Hold of the target note: the duration consumed by the slide does not shorten it.
        L.offIn = std::max(L.offIn, L.arp && arpOn ? std::max<int64_t>(1, int64_t(std::floor(stepSamp))) : gateHold);
        v->accent = studio() ? lvl : 1;
        if (v->hardSync) syncRestart(*v, c);  // Hard sync: the target note restarts square and timer
        seqLogPush('L', vi, 0, 0, v->accent);
        touch(vi, c);
        applyMixDef(vi, i, L.ins, mix, c);
        liveFx(vi, i, L.ins, l.fx[s], c);
        if (L.arp && arpOn) {  // the arpeggio engages on the slid note
            L.arpNote = int(n);
            L.arpIdx = -1;
            L.arpSch.active = L.arpGated = false;
            L.arpDir = 1;
            L.arpLvl = lvl;
            L.arpMix = uint8_t(mix);
            L.arpFx = -1;
            L.arpIns = L.ins;
            L.arpPhase = 0;
            L.arpClkT = 0;
            L.arpHold = false;
            armArpSlide(i, l, st, stepSamp);
        } else {
            L.arpNote = -1;
            L.arpGl = 0;
            L.arpGlNow = 0;
            L.arpGlN = 0;
            L.arpLastSet = false;
            L.arpHold = false;
        }
    } else {
        if (!laneTail(i, c)) killLane(vi, false, c);  // a polyphonic track lets the note before go on
        L.arpNote = -1;
        const int fxv = std::min<int>(l.fx[s], kSeqFxMax);
        const int effOv = fxv ? kSeqFxGen[size_t(fxv)] : -1;
        if (L.arp && arpOn) {  // step played by the arpeggio of the track
            L.arpNote = int(n);
            L.arpIdx = -1;
            L.arpSch.active = L.arpGated = false;
            L.arpDir = 1;
            L.arpLvl = lvl;
            L.arpMix = uint8_t(mix);
            L.arpFx = effOv;
            L.arpIns = L.ins;
            L.arpHold = false;
            armArpSlide(i, l, st, stepSamp);
            L.arpPhase = 1;  // first tick at once
            L.arpClkT = std::max<int>(1, global.arpDivision) - 1;
        } else {
            L.arpLastSet = false;
            L.arpGl = 0;
            L.arpGlNow = 0;
            L.arpGlN = 0;
            L.arpHold = false;
            laneTrigger(i, n, lvl, effOv, 1, L.ins, c);
            if (Voice& w = voices[size_t(vi)]; stepPos16 >= 0 && w.on && w.vblOn && w.vblIndex == 0)
                w.pos16Base = stepPos16;  // the routine's frame 0
            applyMix(vi, mix, c);
            voices[size_t(vi)].slcOv = l.slc[s];
            armSlide(vi, i, l, st, stepSamp, c);
            polyTrigger(i, l, st, lvl, mix, gateHold, 1, L.ins, c);
        }
    }
    // SLD: slide to the next note (implicit tie); TIE: tie.
    L.slidePend = l.slide[s] != 0;
    if (l.slide[s] || l.tie[s]) {
        L.tiedHold = true;
        L.offIn = 0;
    } else {
        L.tiedHold = false;
        // An ARP step fills the whole step: the arpeggio is a continuous buzz, not a gated note.
        L.offIn = L.arp && arpOn ? std::max<int64_t>(1, int64_t(std::floor(stepSamp))) : gateHold;
        if (L.arpGl && L.arpGlN > 0)  // ARP + SLD: held over the whole slide
            L.offIn = std::max(L.offIn, int64_t(std::floor(L.arpGlN / L.arpGlHz * double(hostRate()))));
        else if (!(L.arp && arpOn) && stepPos16 >= 0)
            L.offPos16 = stepPos16 + gatePos16(gPct, lateTicks ? lateTicks : lineTicks(seq.step));  // the routine's gate
    }
}

// A step that a held note crosses (TIE, eleventh DAW test, items 134 and 136): its rows act on the
// note as on an attacked one. VOL sets the level of the sounding note, RTG strikes it again 2, 3 or 4 times in the
// step (from its start), ARP On starts the arpeggio of the track on it, or resumes it, ARP Off on the step stops it
// there and the note goes on at its own pitch (a step without ARP leaves a running arpeggio as it is, even at
// the start of a pattern), GAT on the last step of the note releases it at that share of the step. PAN, SRC, GEN and CRV were already read at each step; during a slide
// (SLD) only VOL acts.
void Impl::heldStep(int i, const SeqLane& l, size_t s, double level, double stepSamp, bool arpOn, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    // The step after it: at the end of the pattern, step 0 of the pattern queued next (the next Song entry), so that
    // a GAT on the last step of a pattern releases a note that the next pattern does not tie.
    const int len = std::max(1, trackLen(i));
    size_t next = size_t((int(s) + 1) % len);
    const SeqLane* nl = int(s) + 1 >= len ? &nextSeqLane(i, l) : &l;
    if (l.gat[s] && !(nl->tie[next] && nl->pat[next] < 0)) {
        L.offIn = std::max<int64_t>(1, int64_t(std::floor(l.gat[s] / 100.0 * stepSamp)));
        if (stepPos16 >= 0)
            L.offPos16 = stepPos16 + gatePos16(l.gat[s] / 100.0, lateTicks ? lateTicks : lineTicks(seq.step));
    }
    forLaneVoices(i, [&](int k, Voice&) { relevel(k, i, L.ins, level, c); });
    L.arpLvl = level;
    const int fxv = std::min<int>(l.fx[s], kSeqFxMax);
    if (arpOn && L.arp) {
        if (L.arpNote < 0) {  // the arpeggio starts on the held note, as on an ARP step
            L.arpNote = int(L.heldNote);
            L.arpIdx = -1;
            L.arpSch.active = L.arpGated = false;
            L.arpDir = 1;
            L.arpMix = l.mix[s];
            L.arpFx = fxv ? kSeqFxGen[size_t(fxv)] : -1;
            L.arpIns = L.ins;
            L.arpHold = false;
            L.arpPhase = 1;  // first tick at once
            L.arpClkT = std::max<int>(1, global.arpDivision) - 1;
        } else if (L.arpHold) {
            L.arpHold = false;
            L.arpIdx = -1;
            L.arpSch.active = L.arpGated = false;
            L.arpDir = 1;
            L.arpPhase = 1;
        }
    } else if (L.arpNote >= 0 && !L.arp && l.cmdAt(SeqCmd::Arpeggiator, int(s))) {  // ARP Off on this step
        L.arpNote = -1;
        L.arpLastSet = false;
        L.arpHold = false;
        L.arpGl = 0;
        L.arpGlNow = 0;
        L.arpGlN = 0;
        const int vi = laneVoice(i);
        if (Voice& v = voices[size_t(vi)]; v.on) {
            retune(v, L.heldNote, c);
            seqLogPush('N', vi, 0, 0, L.heldNote);
            touch(vi, c);
        }
    }
    L.rtLeft = 0;
    if (l.rtg[s] > 0 && L.arpNote < 0) {
        const int hits = l.rtg[s] + 1;
        L.rtLeft = hits - 1;
        L.rtPeriod = std::max<int64_t>(1, int64_t(std::floor(stepSamp / hits)));
        L.rtClk = L.rtPeriod;
        // The routine's hits: every d / hits from the step's start, a sample early (up to 4 hits).
        L.rtPer16 = std::max<int64_t>(1, (int64_t(lineTicks(seq.step)) << 16) / hits);
        L.rtPos16 = stepPos16 >= 0 && !L.lateStep && hits <= 4 ? stepPos16 + L.rtPer16 - sample16() : -1;
        L.rtNote = L.heldNote;
        L.rtLevel = level * 0.92;
        L.rtGen = fxv ? kSeqFxGen[size_t(fxv)] : -1;
        L.rtMix = l.mix[s];
        L.rtDrumTr = 1;
        L.rtIns = L.ins;
        laneTrigger(i, L.heldNote, level, L.rtGen, 1, L.ins, c);  // first hit: the start of the step
        applyMix(laneVoice(i), L.rtMix, c);
    }
}

// VOL of a held step: the level of a sounding voice of track i, as setupVoice gives it at the attack (the
// 4-bit volume of the sound lowered in 3-channel mode, the audio gain in 32-channel mode and for DMA).
void Impl::relevel(int vi, int track, int ins, double level, uint64_t c) noexcept {
    Voice& v = voices[size_t(vi)];
    if (!v.on || v.fading() || v.stage == 4) return;
    setLevel(v, track, ins, level);
    seqLogPush('A', vi, 0, 0, level);
    touch(vi, c);
}

// The level itself, also set frame after frame by a Gxx glide (the caller writes the registers). The volume
// of the current frame keeps what its table, Chip ADSR, LFO and slides make of the new level: a held step
// that left the level as it was used to write the bare volume of the sound until the next frame, a blip at each step
// of a tied note between two of its frames (BPM timing; with Ticks, a note delayed by Dxx, as a capture of the
// registers at the step's tick showed it in the imports of Indus's SNDH tunes).
void Impl::setLevel(Voice& v, int track, int ins, double level, int sub) noexcept {
    if (!v.on || v.fading() || v.stage == 4) return;
    if (studio() || v.gen == Generator::Dma) {
        v.accent = level;
    } else {
        // Subtracted volume: the steps of the new VOL, the frame's volume moved by the difference.
        const uint8_t was = v.volSub;
        v.volSub = sub >= 0 ? uint8_t(std::min(sub, 15))
                   : seqVoice(v.tag, track) && volSubtracts(track) ? lanes[size_t(track)].volSub : 0;
        const uint8_t vol = uint8_t(attenuated(lanePatch(track, ins).volume, subLevel(level, v.volSub)));
        if (vol != v.volBase || was != v.volSub) {
            // The frame's volume as it was made: the routine's integers when its table or Chip ADSR made it
            // (non-regression review 27/11/2026, N3), the bare volume otherwise.
            // less the steps of VOL taken off after it, floor 0.
            const auto made = [&](uint8_t base, uint8_t off) {
                const double m = v.frameAuthLevel ? double(authenticVolume(base, v.frameTab, v.frameAuthLevel))
                                                  : std::clamp(jsRound(base * v.frameVs), 0.0, 15.0);
                return std::max(0.0, m - off);
            };
            const double extra = double(v.vol4) - made(v.volBase, was);
            v.vol4 = uint8_t(std::clamp(made(vol, v.volSub) + extra, 0.0, 15.0));
            v.volBase = vol;
        }
        v.digiLevel = level;
        if (v.digiLevel < 1)
            for (int k = 0; k < 16; ++k) v.digiMap[size_t(k)] = uint8_t(attenuated(k, v.digiLevel));
    }
}

// -------------------------------------------------------------------------------- Commands (CMD row)
// Command of kind k on the current row of an active track (0: none).
uint16_t Impl::lineCmd(int i, SeqCmd k) const noexcept {
    if (!tracks[size_t(i)].mix.enabled) return 0;
    return seqLane(i).cmdAt(k, trackStep(i));
}

// Switches of the row: Vxx, Lxx, Mxx and Jxx hold from their step until the next one of their kind (twelfth
// DAW test, items 142 to 144). Each pattern starts as Play does (vibrato, LFO and table of the track, no arpeggiator):
// a track that enters another pattern takes the state of the last switch of each kind before its step in it (the
// step counter of the prototype runs on from one pattern to the next). ARP flags turned into Jxx play as the flags did.
void Impl::laneSwitches(int i, uint64_t at) noexcept {
    if (!tracks[size_t(i)].mix.enabled) return;
    LaneState& L = lanes[size_t(i)];
    const SeqLane& l = seqLane(i);
    const int s = trackStep(i);
    const bool chase = &l != L.switchLane;
    L.switchLane = &l;
    if (chase) L.vibOff = L.lfoOff = L.modOff = L.arp = false;
    if (chase) L.vibStart = L.modTab = 0;
    // FX and SND rows: each pass of the track starts with its own Insert and Send, as Play does, and its own
    // effects.
    if (chase || s == 0) {
        L.insert = L.send = -1;
        L.fxSlot = L.masterSlot = 0;
        L.volMode = -1;  // and its own step volume (vxx)
    }
    // vxx (Indus, 04/12/2026 10:26-11:37): the step volume from this row on, Scaled or Subtracted, before the
    // notes of the row take their level.
    {
        uint16_t c = l.cmdAt(SeqCmd::VolMode, s);
        for (int b = s - 1; chase && !c && b >= 0; --b) c = l.cmdAt(SeqCmd::VolMode, b);
        if (c) L.volMode = int8_t(std::min(seqCmdParam(c), kVolModeCmdMax));
    }
    for (const SeqCmd k : {SeqCmd::Vibrato, SeqCmd::Lfo, SeqCmd::Mod, SeqCmd::Arpeggiator}) {
        uint16_t c = l.cmdAt(k, s);
        for (int b = s - 1; chase && !c && b >= 0; --b) c = l.cmdAt(k, b);
        if (!c) continue;
        const bool on = seqCmdParam(c) != 0;
        switch (k) {
        case SeqCmd::Vibrato:
            L.vibOff = !on;
            // Beyond 01, a chip vibrato starts the notes on step xx - 1 of its cycle.
            L.vibStart = uint8_t(on ? std::min<int>(seqCmdParam(c), 255) - 1 : 0);
            // On the row of a note whose sound has a cycle on Free run: the cycle is on step xx at the row's tick,
            // and runs on from there.
            if (on && l.cmdAt(k, s) && l.pat[size_t(s)] >= 0 &&
                lanePatch(i, l.ins[size_t(s)] ? l.ins[size_t(s)] : program[size_t(i)]).chipVib.free)
                L.vibOrigin = int64_t(tickNow(at)) - (std::min<int>(seqCmdParam(c), 255) - 1);
            break;
        case SeqCmd::Lfo: L.lfoOff = !on; break;
        case SeqCmd::Mod:
            L.modOff = !on;
            // Beyond 01, the notes attacked from this row on play the pitch table xx - 1 of the bank in place of
            // their sound's ARP, PER and FIX rows; the note that sounds keeps the one it started with.
            L.modTab = uint8_t(std::clamp(seqCmdParam(c), 1, kPitchTables + 1) - 1);
            break;
        default: L.arp = on; break;
        }
    }
    // FX and SND rows: the Insert and the Send of the track from their step on, the same way, with the
    // effects of their cell (Yxx, Uxx; none: those of the track and of MASTER FX).
    for (const SeqCmd k : {SeqCmd::Insert, SeqCmd::Send}) {
        int at = l.cmdAt(k, s) ? s : -1;
        for (int b = s - 1; chase && at < 0 && b >= 0; --b)
            if (l.cmdAt(k, b)) at = b;
        if (at < 0) continue;
        const bool ins = k == SeqCmd::Insert;
        (ins ? L.insert : L.send) = std::min(seqCmdParam(l.cmdAt(k, at)), kMixCmdMax);
        (ins ? L.fxSlot : L.masterSlot) = seqCmdParam(l.cmdAt(ins ? SeqCmd::FxSet : SeqCmd::MasterSet, at));
    }
}

// Sxx: ticks per row from this row on (Ticks cadence only). Several tracks: the last one wins, as in a tracker;
// S00 has no effect.
void Impl::seqSpeedCmd() noexcept {
    const int max = trackCount();
    for (int i = 0; i < max; ++i) {
        const uint16_t cmd = lineCmd(i, SeqCmd::Speed);
        if (seqCmdParam(cmd) == 0) continue;
        seq.speed = std::min(seqCmdParam(cmd), kSpeedMax);
        seqLogPush('V', -1, seq.speed);
    }
}

// BPM row of the pattern (Txx of the tracks until the twelfth DAW test, item 150): tempo in BPM from this step
// on (BPM cadence, internal clock), until the next one, a Song entry with its own tempo or a change of the song's
// tempo; below 32, no effect.
void Impl::seqTempoCmd() noexcept {
    if (!seqData || seq.pattern >= kSeqRestPattern) return;
    const SeqPattern& p = seqData->patterns[size_t(std::clamp(seq.pattern, 0, kSeqPatterns - 1))];
    if (const int bpm = p.bpm[size_t(std::clamp(seq.step, 0, kSeqSteps - 1))]; bpm >= kTempoCmdMin) seq.cmdBpm = bpm;
}

// Sequencer voices that play track i: its voice, then its chord voices (32-channel).
template <class F>
void Impl::forLaneVoices(int i, F&& f) noexcept {
    auto visit = [&](int vi) {
        Voice& v = voices[size_t(vi)];
        if (v.on && v.track == i && (v.tag == VoiceTag::Sequencer || v.tag == VoiceTag::Chord)) f(vi, v);
    };
    visit(laneVoice(i));
    if (studio())
        for (int k = 0; k < kSeqChordVoices; ++k) visit(kLaneVoices + i * kSeqChordVoices + k);
}

// After the notes of the row: Rxx arms the envelope retrigger at tick xx (R00: at once; a tick beyond the row is
// ignored). Zxx plays nothing: its value goes to the next frame of the register recorder (the render is run up
// to the row: the frames before are already taken), for the SNDH export; several tracks on the same row:
// the last one wins.
void Impl::laneCmd(int i, double stepSamp, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    L.envIn = 0;
    L.cutCmdIn = 0;
    // Slides: the notes that sound slide from the next frame on.
    if (L.volSpeed || L.envSpeed || L.noiseSpeed)
        forLaneVoices(i, [&](int, Voice& v) {
            if (!isDrum(v.gen)) wakeVbl(v, c);
        });
    // Cxx: the notes of the row stop at tick xx (C00: at once); a tick beyond the row is ignored.
    if (const uint16_t cut = lineCmd(i, SeqCmd::Cut)) {
        const int xx = seqCmdParam(cut);
        const double when = tickSamples(xx);
        if (xx == 0) cutLine(i, c);
        else if (when < stepSamp) L.cutCmdIn = std::max<int64_t>(1, int64_t(std::floor(when)));
    }
    if (const uint16_t sync = lineCmd(i, SeqCmd::Sync)) cap.sync = int16_t(seqCmdParam(sync));
    if (const uint16_t retrig = lineCmd(i, SeqCmd::Retrig)) {
        const int xx = seqCmdParam(retrig);
        const double when = tickSamples(xx);
        if (xx == 0) retrigEnv(i, c);
        else if (when < stepSamp) L.envIn = std::max<int64_t>(1, int64_t(std::floor(when)));
    }
}

// Rxx: R13 rewritten for the voices of the track (the envelope restarts, without retriggering the note or its tone).
void Impl::retrigEnv(int i, uint64_t c) noexcept {
    forLaneVoices(i, [&](int vi, Voice& v) {
        v.envRetrig = true;
        seqLogPush('E', vi);
        touch(vi, c);
    });
}

// VBL frames of a voice from cycle c on (a voice without modulation has none), the position of the frames
// starting there.
void Impl::wakeVbl(Voice& v, uint64_t c) const noexcept {
    if (v.vblOn) return;
    v.vblOn = true;
    v.vblMilli = vblMilli();
    v.vblStart = c;
    v.vblIndex = 0;
    v.nextVbl = c;
}

// Step effects read at the start of the row, before its notes: the speeds of the slides, the fine tune and the
// envelope shape (kept until the next command of their kind) and the DMA offset of the row's attacks. A new fine
// tune or shape reaches the notes that sound: the shape is written to R13, which restarts the envelope. `late`: the
// step of the row waits for its Dxx tick, and so does its fine tune, which bends the notes that sound then
// (the note before an imported note delayed by Dxx kept its pitch until that tick only in the tune).
void Impl::laneLineCmds(int i, double stepSamp, uint64_t c, bool late) noexcept {
    LaneState& L = lanes[size_t(i)];
    // The Ixx / Wxx in force (-1: the track's own, NaN for setStepMix), and the Yxx effects slot.
    setStepMix(i, L.insert < 0 ? kNoPan : L.insert / 100.0, L.send < 0 ? kNoPan : L.send / 100.0, c);
    fxSlotNow[size_t(i)] = L.fxSlot;
    // Hxx: the ST channel of the Digidrum track of the track's chip from this row on (3-channel modes); a
    // note it plays goes on where it is, the next one takes the new channel.
    if (const uint16_t h = lineCmd(i, SeqCmd::DigiChannel); h && !studio() && !dmaTrack(i)) {
        const int k = chipOfTrack(i), was = digiTrackChannel(k);
        for (int t = 0; t < trackCount(); ++t)
            if (!dmaTrack(t) && chipOfTrack(t) == k && laneDigi(t) && laneDigiCh[size_t(t)] < 0)
                laneDigiCh[size_t(t)] = int8_t(was);
        digiCmd[size_t(k)] = int8_t(std::min(seqCmdParam(h), kDigiChannelCmdMax));
        digiHxxRow[size_t(std::clamp(k, 0, kMaxChips - 1))] = songRow;  // its hits on this line
    }
    // bxx, txx: the STE bass and treble from this row on, for the whole output, or in Multi-PSG for the
    // machine of the track's chip; the shelves glide.
    const uint16_t bass = lineCmd(i, SeqCmd::SteBass), treble = lineCmd(i, SeqCmd::SteTreble);
    if (bass || treble) {
        const int k = studio() ? 0 : std::max(0, chipOfTrack(i));
        const int b = bass ? steToneCmdDb(seqCmdParam(bass)) : toneBass[size_t(k)];
        const int t = treble ? steToneCmdDb(seqCmdParam(treble)) : toneTreble[size_t(k)];
        if (b != toneBass[size_t(k)] || t != toneTreble[size_t(k)]) {
            (void)at();  // what came before the row with the old setting
            applyBoardTone(chipsOf(global.mode) > 1 ? k : -1, b, t, true);
        }
    }
    // gxx, lxx, rxx, mxx: the LMC1992 of the machine of the track's chip, from this row on.
    if (!studio()) {
        const int k = std::max(0, chipOfTrack(i));
        Lmc c = lmc[size_t(k)];
        if (const uint16_t g = lineCmd(i, SeqCmd::LmcMaster)) c.master = std::min(seqCmdParam(g), kLmcMasterMax);
        if (const uint16_t l = lineCmd(i, SeqCmd::LmcLeft)) c.left = std::min(seqCmdParam(l), kLmcSideMax);
        if (const uint16_t r = lineCmd(i, SeqCmd::LmcRight)) c.right = std::min(seqCmdParam(r), kLmcSideMax);
        if (const uint16_t m = lineCmd(i, SeqCmd::LmcMix)) c.mix = std::min(seqCmdParam(m), kLmcMixMax);
        if (!(c == lmc[size_t(k)])) {
            (void)at();  // what came before the row with the old setting
            lmc[size_t(k)] = c;
        }
    }
    if (const uint16_t a = lineCmd(i, SeqCmd::VolSlide)) L.volSpeed = slideSpeed(a);
    if (const uint16_t b = lineCmd(i, SeqCmd::EnvSlide)) {
        L.envSpeed = slideSpeed(b);
        armSlideCurve(i, SeqCmd::EnvSlide, L.envSpeed * kPitchSlideUnit, stepSamp, c);
    }
    if (const uint16_t n = lineCmd(i, SeqCmd::NoiseSlide)) {
        L.noiseSpeed = slideSpeed(n);
        armSlideCurve(i, SeqCmd::NoiseSlide, L.noiseSpeed * kNoiseSlideUnit, stepSamp, c);
    }
    const uint16_t offset = lineCmd(i, SeqCmd::Offset);
    L.offset = uint32_t(seqCmdParam(offset)) * kOffsetCmdFrames;
    if (const uint16_t f = lineCmd(i, SeqCmd::Fine)) {
        const double fine = (std::min(seqCmdParam(f), kFineCmdMax) - kFineCmdCenter) / 100.0;
        L.fine = fine;
        L.fineLate = late;
        if (!late) bendFine(i, c);
    }
    // sxx and dxx: from the start of the row, for the notes that sound and those to come.
    const uint16_t sdp = lineCmd(i, SeqCmd::SidDepth), tmb = lineCmd(i, SeqCmd::TimerBDetune);
    if (sdp) L.sidDepth = std::min(seqCmdParam(sdp), kSidDepthCmdMax) - kSidDepthCmdCenter;
    if (tmb) L.centsB = std::min(seqCmdParam(tmb), kTimerBCmdMax) - kTimerBCmdCenter;
    if (sdp || tmb) {
        forLaneVoices(i, [&](int vi, Voice& v) {
            if (isDrum(v.gen)) return;
            v.cmdSdp = L.sidDepth;
            if (v.cmdCentsB == L.centsB) return;
            v.cmdCentsB = L.centsB;
            retuneTimerB(v, c);
            touch(vi, c);
        });
    }
    if (const uint16_t e = lineCmd(i, SeqCmd::Shape)) {
        const int shape = seqCmdParam(e);
        if (shape < kShapeCmdMin || shape > kShapeCmdMax) return;
        L.shape = uint8_t(shape);
        // Delayed by Dxx, the shape waits for it as Fxx does (Jess's Tears On My Keyboard: the note before
        // kept its shape and period up to the delayed one).
        L.shapeLate = late;
        if (!late) applyShape(i, c);
    }
}

// Exx: the envelope shape of track i (L.shape) written to its sounding voices, which restart their envelope.
void Impl::applyShape(int i, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    L.shapeLate = false;
    forLaneVoices(i, [&](int vi, Voice& v) {
        if (isDrum(v.gen) || v.gen == Generator::Dma) return;
        v.trackShape = v.shape = L.shape;
        v.envRetrig = true;
        bendVoice(v, 0, c);  // a tuned envelope follows its new shape
        seqLogPush('E', vi);
        touch(vi, c);
    });
}

// Kxx and Qxx with a Bxy or Nxy (32-channel mode; the 3-channel modes keep the straight slides of the replay):
// the slide follows its curve from this row to the next command of its kind (the rest of the track if there is none),
// covering there what the speed (perFrame per frame) covers in a straight line. Linear: the speed per frame.
void Impl::armSlideCurve(int i, SeqCmd kind, double perFrame, double stepSamp, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    SlideCurveRun& r = kind == SeqCmd::EnvSlide ? L.envCurve : L.noiseCurve;
    r.curve = 0;
    const uint16_t k = lineCmd(i, seqSlideCurve(kind));
    if (!studio() || !k) return;
    r.curve = std::min<int>(seqCmdParam(k), int(SlideCurve::Period) - 1);  // (Period: the notes' slides)
    const SeqLane& l = seqLane(i);
    const int len = trackLen(i), st = trackStep(i);
    int span = 1;
    while (span < len && !l.cmdAt(kind, (st + span) % len)) ++span;
    const double secs = stepSamp * span / std::max<uint32_t>(1, hostRate());
    r.start = c;
    r.len = std::max<uint64_t>(1, uint64_t(secs * clock().hz()));
    r.total = perFrame * secs * vblHzD();
    r.seed = seqHash(seq.stepAbs, i, 7);
}

// Cxx: the notes of the track stop at once (a drum hit too) and the row plays nothing more: no retrigger,
// no arpeggio, the next note attacks.
void Impl::cutLine(int i, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    // (3 channels: not the note of another track that took the channel back)
    if (studio() || voices[size_t(laneVoice(i))].track == i) killLane(laneVoice(i), true, c, true);
    hardPoly(i, c, true);
    L.offIn = 0;
    L.rtLeft = 0;
    L.arpNote = -1;
    L.tiedHold = L.slidePend = L.digiSlide = false;
}

// ----------------------------------------------------------------------------------------- One sample
// Track i after dt samples: its countdowns and its arpeggio (laneCount), then the cut and the delayed step of the CMD
// row, after them so that the countdowns of a step started here are not shortened by this run.
void Impl::laneSample(int i, uint32_t dt) noexcept {
    laneCount(i, dt);
    LaneState& L = lanes[size_t(i)];
    if (L.cutCmdIn > 0 && (L.cutCmdIn -= dt) <= 0) {  // Cxx
        L.cutCmdIn = 0;
        cutLine(i, at());
    }
    for (int k = 0; k < kSeqChordVoices; ++k) {  // uxx: the chord voices strummed
        LaneState::Strum& sp = L.strum[size_t(k)];
        if (sp.in > 0 && (sp.in -= dt) <= 0) {
            sp.in = 0;
            polyStart(i, k, sp.note, sp.level, sp.mix, sp.gateHold, sp.drumTr, sp.ins, sp.dur, at());
        }
    }
    for (LaneState::Sub& u : L.sub)  // the steps of a divided track within the Song's step
        if (u.in > 0 && (u.in -= dt) <= 0) {
            u.in = 0;
            L.ownStep = u.step;
            L.ownPass = u.pass;
            rowOf(i, u.dur, at());
        }
    if (L.delayIn > 0 && (L.delayIn -= dt) <= 0) {  // Dxx: the step of the row, late
        L.delayIn = 0;
        if (L.fineLate) bendFine(i, at());
        if (L.shapeLate) applyShape(i, at());
        L.lateStep = true;
        stepPos16 = relPos16 = L.delayPos16;
        if (stepPos16 >= 0 && L.offIn > 0 && L.offPos16 >= 0 && L.offPos16 < stepPos16) relPos16 = L.offPos16;
        lateTicks = L.delayTicks;
        laneStep(i, L.delayRest, at());
        stepPos16 = relPos16 = -1;
        lateTicks = 0;
        L.lateStep = false;
    }
}

// The step of a row delayed by Dxx played now, before the next row of its track.
void Impl::lateRowNow(int i, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    L.delayIn = 0;
    if (L.fineLate) bendFine(i, c);
    if (L.shapeLate) applyShape(i, c);
    L.lateStep = true;
    laneStep(i, 1, c);
    L.lateStep = false;
}

// Fxx: the detune of track i (L.fine, cents) applied to its sounding voices by the difference with their own.
void Impl::bendFine(int i, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    L.fineLate = false;
    const double fine = L.fine;
    forLaneVoices(i, [&](int vi, Voice& v) {
        if (isDrum(v.gen) || v.cmdFine == fine) return;
        const double d = fine - v.cmdFine;
        v.cmdFine = fine;
        bendVoice(v, d, c);
        touch(vi, c);
    });
}

// Countdowns of track i (CUT, retriggers, Rxx, gate, gates of the chord voices): each acts at the cycle of the current
// sample when it reaches zero; then the slid base and the cadence of the track arpeggio advance.
void Impl::laneCount(int i, uint32_t dt) noexcept {
    LaneState& L = lanes[size_t(i)];
    if (L.cutIn > 0 && (L.cutIn -= dt) <= 0) {  // CUT: cuts even a one-shot
        L.cutIn = 0;
        // In Ticks, the end of a drum track's hit cuts its hit only: in 3 channels, once a Digidrum hit is
        // over, the melodic track of its channel takes the voice back, and the end of the hit's steps must not cut
        // that note (an imported tune plays it on). The prototype, which had no Ticks, cut it: kept in BPM.
        const int vi = laneVoice(i);
        const Voice& v = voices[size_t(vi)];
        if (!(ticksTiming() && isDrum(tracks[size_t(i)].patch.generator) && v.track != i && !isDrum(v.gen)))
            killLane(vi, false, at(), true);
        drumChordsRelease(i, at());
    }
    if (L.rtLeft > 0 && (L.rtClk -= dt) <= 0) {
        const uint64_t c = at();
        laneTrigger(i, L.rtNote, L.rtLevel, L.rtGen, L.rtDrumTr, L.rtIns, c);
        if (Voice& w = voices[size_t(laneVoice(i))]; L.rtPos16 >= 0 && w.on && w.vblOn && w.vblIndex == 0)
            w.pos16Base = L.rtPos16;  // the routine's frame 0 of the hit
        if (L.rtPos16 >= 0) L.rtPos16 += L.rtPer16;
        L.ins = L.rtIns;
        applyMix(laneVoice(i), L.rtMix, c);
        int turns = 0;
        while (L.rtLeft > 0 && L.rtClk <= 0) {  // Quantize to VBL: the hits of the same frame make only one
            if (--L.rtLeft > 0) L.rtClk += L.rtPeriod;
            ++turns;
        }
        if (turns > 1) L.rtPos16 = -1;  // (the routine plays each one)
    }
    if (L.envIn > 0 && (L.envIn -= dt) <= 0) {  // Rxx
        L.envIn = 0;
        retrigEnv(i, at());
    }
    if (L.offIn > 0 && (L.offIn -= dt) <= 0) {
        L.offIn = 0;
        const int vi = laneVoice(i);
        relPos16 = L.offPos16;  // the release at the routine's gate
        L.offPos16 = -1;
        if (!isDrum(voices[size_t(vi)].gen)) {
            killLane(vi, false, at());  // a drum plays to the end
        } else {
            voices[size_t(vi)].looping = false;  // sustain loop of a Digidrum
            if (heldOn[size_t(vi)] && held[size_t(vi)].track == i) heldOn[size_t(vi)] = false;  // its held note ends
        }
        relPos16 = -1;
        L.arpNote = -1;
    }
    for (int k = 0; k < kSeqChordVoices; ++k) {  // gate of the chord voices of a step
        if (L.polyOff[size_t(k)] <= 0 || (L.polyOff[size_t(k)] -= dt) > 0) continue;
        L.polyOff[size_t(k)] = 0;
        const int vi = kLaneVoices + i * kSeqChordVoices + k;
        const uint64_t c = at();
        Voice& v = voices[size_t(vi)];
        if (!v.on) continue;
        relVoice(v, 64, c);
        seqLogPush('R', vi);
        touch(vi, c);
    }
    // Track arpeggio: slid base (ARP + SLD), then cadence (Hz; with the MIDI clock, by pulses).
    // The end of the release is only known once the render has been run up to here (only a render can end the voice).
    // The track's voice looked up only for an arpeggio's last note (optimisation review, Indus 17/11/2026).
    bool laneRel = false;
    if (L.arpNote < 0 && L.arpLastSet) {
        const Voice& lv = voices[size_t(laneVoice(i))];
        auto releasing = [&] { return lv.on && lv.stage == 4 && !lv.fading(); };
        laneRel = releasing() && (lv.nextEvent() > pendingCycle() || (at(), L.arpNote < 0 && L.arpLastSet && releasing()));
    }
    const bool arpRun = (L.arpNote >= 0 && (L.offIn > 0 || L.tiedHold)) || laneRel;
    if (!arpRun && !(L.arpGl && L.arpGlLeft > 0)) return;
    if (L.arpGl && L.arpGlLeft > 0) {  // moving base under the arpeggio (also with the MIDI clock)
        L.arpGlP += L.arpGlHz / double(hostRate()) * dt;
        while (L.arpGlP >= 1 && L.arpGlLeft > 0) {
            L.arpGlP -= 1;
            --L.arpGlLeft;
            const double t = 1 - double(L.arpGlLeft) / L.arpGlN;
            const int cv = std::min(L.arpGlCv, kSlideCurves - 1);
            double d = L.arpGl * slideShape(t, SlideCurve(cv), 1, global.slideTable);
            if (cv == int(SlideCurve::Chromatic)) {
                d = jsRound(d);
            } else if (cv == int(SlideCurve::ScaleLocked)) {
                // Same search as slideQuantize: the nearest degree of the scale, below first at the same distance.
                const unsigned m = global.scaleMask;
                int n2 = int(jsRound(L.arpNote + d));
                if (m) {
                    const int root = global.scaleRoot;
                    for (int q = 0; q <= 6; ++q) {
                        if (m & (1u << (((n2 - q - root) % 12 + 12) % 12))) {
                            n2 -= q;
                            break;
                        }
                        if (m & (1u << (((n2 + q - root) % 12 + 12) % 12))) {
                            n2 += q;
                            break;
                        }
                    }
                }
                d = n2 - L.arpNote;
            }
            L.arpGlNow = d;
        }
    }
    // the prototype left the whole audio block here (return) when the arpeggio was suspended.
    if (!arpRun || arpOnPulses()) return;
    const TrackArp& a = laneArp(i, L.arpIns);
    const double cadence = arpRate(a.rateHz);  // Rate, or the tempo
    double rate = cadence;
    if (a.track && L.arpGl) {  // Track: the cadence rises with the pitch
        // In proportion to the slide, by the frequency ratio of its interval at most, and not past 200 Hz.
        const double want = std::pow(2.0, L.arpGl / 12.0);
        const double room = std::max(1.0, 200 / std::max(1.0, cadence));
        const double top = std::min(want, room);
        const double t = std::clamp(L.arpGlNow / L.arpGl, 0.0, 1.0);
        rate = cadence * (1 + (top - 1) * t);
    }
    L.arpPhase += rate / double(hostRate()) * dt;
    while (L.arpPhase >= 1) {
        L.arpPhase -= 1;
        const uint64_t c = at();
        laneArpTick(i, c);
        laneArpRun(i, std::min(L.arpPhase, 1.0), c);
    }
    if (L.arpSch.due(L.arpPhase)) laneArpRun(i, L.arpPhase, at());  // ratchet, gate
}

// One step of the track arpeggio (ARP flag): offsets of the table of the track on the note of the step, over its
// octaves (above, below or around the note), in the order of the mode (arpOrder). The step is then set out
// (swing, ratchet, gate, volume of the step) and its notes played by laneArpRun.
void Impl::laneArpTick(int i, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    const TrackArp& a = laneArp(i, L.arpIns);  // arpeggio of the track, or of the instrument of the step
    const int vi = laneVoice(i);
    const bool relL = L.arpNote < 0 && voices[size_t(vi)].on && voices[size_t(vi)].stage == 4 &&
                      !voices[size_t(vi)].fading();
    if (L.arpNote < 0 && !(relL && L.arpLastSet)) return;
    std::array<int, kArpSteps * kArpOctavesMax> list{};
    int n = 0;
    const int octN = a.mode == ArpMode::Table ? 1 : std::clamp<int>(a.octaves, 1, kArpOctavesMax);  // Table: literal
    const int tlen = std::clamp<int>(a.length, 1, kArpSteps);
    for (int o = 0; o < octN; ++o)
        for (int k = 0; k < tlen; ++k) list[size_t(n++)] = a.table[size_t(k)] + 12 * arpOctaveShift(a.octDir, octN, o);
    // Land: at the last tick of a slide, go back to the root to join the target.
    if (a.land && L.arpGl && L.arpGlN > 0 && !L.arpHold &&
        L.arpGlLeft <= L.arpGlHz / std::max(1.0, arpRate(a.rateHz))) {
        const double bl = (L.arpNote >= 0 ? L.arpNote : L.arpLastN) + L.arpGlNow;
        if (voices[size_t(vi)].on) {
            retune(voices[size_t(vi)], bl, c);
            seqLogPush('N', vi, 0, 0, bl);
            touch(vi, c);
        }
        L.arpIdx = -1;
        L.arpSch.active = L.arpGated = false;
        return;
    }
    if (L.arpHold) {  // suspended: held, no retriggering
        L.arpIdx = -1;
        L.arpSch.active = L.arpGated = false;
        const double bh = (L.arpNote >= 0 ? L.arpNote : L.arpLastN) + (L.arpGl ? L.arpGlNow : 0);
        if (voices[size_t(vi)].on) {
            retune(voices[size_t(vi)], bh, c);
            seqLogPush('N', vi, 0, 0, bh);
            touch(vi, c);
        }
        return;
    }
    if (L.arpIdx < 0) L.arpSteps = -1;  // the arpeggio starts again
    ++L.arpSteps;
    const ArpMode mode = a.mode == ArpMode::Table || a.mode == ArpMode::Order ? ArpMode::Up : a.mode;
    const int k = arpOrder(mode, n, L.arpIdx, L.arpDir, [&L] { return xorshiftUnit(L.rand); });
    const int off = list[size_t(k)];
    double root = L.arpNote >= 0 ? L.arpNote : L.arpLastN;
    L.arpLastN = root;
    L.arpLastSet = true;
    if (L.arpGl && L.arpGlN > 0) root += L.arpGlNow;  // glissando under the arpeggio
    if (relL) {  // release: the pitch alone
        L.arpSch.active = L.arpGated = false;
        retune(voices[size_t(vi)], root + off, c);
        seqLogPush('N', vi, 0, 0, root + off);
        touch(vi, c);
        return;
    }
    const int step = a.mode == ArpMode::Table ? k : L.arpSteps % tlen;
    ArpSched& sc = L.arpSch;
    if (sc.active && sc.open) laneArpGateOff(i, c);  // the step before ends where this one starts
    sc.active = true;
    sc.open = false;
    sc.next = 0;
    sc.count = std::clamp<int>(a.ratchet[size_t(step)], 1, kArpRatchetMax);
    sc.gate = std::clamp<int>(a.gate[size_t(step)], kArpGateMin, 100) / 100.0;
    sc.start = arpSwing(a, L.arpSteps);
    sc.note = root + off;
    sc.vel = std::min<int>(a.vol[size_t(step)], 15);  // the volume of the step, 0 to 15
}

// The track arpeggio's note let go at its gate.
void Impl::laneArpGateOff(int i, uint64_t c) noexcept {
    lanes[size_t(i)].arpSch.open = false;
    lanes[size_t(i)].arpGated = true;
    const int vi = laneVoice(i);
    Voice& v = voices[size_t(vi)];
    if (!v.on || v.fading() || v.stage == 4) return;
    relVoice(v, 64, c);
    seqLogPush('R', vi);
    touch(vi, c);
}

// The events of the track arpeggio's step due at `phase` (0 to 1 of the step).
void Impl::laneArpRun(int i, double phase, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    ArpSched& sc = L.arpSch;
    while (sc.active) {
        if (sc.open && sc.gate < 1 && sc.next > 0 && sc.offAt(sc.next - 1) <= phase + 1e-9) {
            laneArpGateOff(i, c);
            continue;
        }
        if (sc.next >= sc.count || sc.at(sc.next) > phase + 1e-9) break;
        laneArpNote(i, sc.next++ == 0, c);
        sc.open = sc.vel > 0;
        if (sc.next >= sc.count && (sc.gate >= 1 || sc.vel == 0)) sc.active = false;
    }
    if (sc.active && sc.next >= sc.count && !sc.open) sc.active = false;
}

// A note of the track arpeggio's step: the first carries the envelope and the modulation of the note before
// (grabEnv / putEnv), a ratchet note starts from the attack; volume 0: the step is silent.
void Impl::laneArpNote(int i, bool first, uint64_t c) noexcept {
    LaneState& L = lanes[size_t(i)];
    const ArpSched& sc = L.arpSch;
    const int vi = laneVoice(i);
    const Voice& was = voices[size_t(vi)];
    const bool haveEnv = first && was.on && was.adsrOn && was.stage != 4 && !was.fading();
    const uint8_t envStage = was.stage;
    const double envVal = haveEnv ? adsrAt(was, c) : 0;
    const ModCarry mod = first ? grabMod(was, c) : ModCarry{};
    killLane(vi, true, c);
    L.arpGated = sc.vel == 0;
    if (sc.vel == 0) return;
    laneTrigger(i, sc.note, L.arpLvl * sc.vel / 15.0, L.arpFx, 1, L.arpIns, c);
    Voice& nv = voices[size_t(vi)];
    bool put = false;
    if (haveEnv && nv.adsrOn) {
        enterStage(nv, envStage, envVal, c);
        put = true;
    }
    put |= putMod(nv, mod, c);
    if (put) touch(vi, c);
    applyMix(vi, L.arpMix, c);
}

// ------------------------------------------------------------------------------------------ MIDI clock
// One half pulse (48 per quarter note), from the MIDI clock (at each clock and halfway to the next) or the
// transport of the host, for the arpeggios set to the clock or synced to the tempo of the host: that of the
// keyboard, then those of the tracks (lanes). The keyboard arpeggio plays every `division` half pulses: since MIDI
// Start with the MIDI clock (count of the prototype), on the multiples of the division since the start of the host in
// Host sync (pulse: half pulse of the host). weight: half pulses it stands for (2 for a whole pulse).
void Impl::arpPulse(uint64_t c, int64_t pulse, bool lanesToo, int weight) noexcept {
    if (!arpOnPulses()) return;
    const int div = std::max<int>(1, global.arpDivision);
    if (arpEnabled() && heldCount > 0 &&
        (pulse != kNoPulse ? modPos(pulse, div) == 0 : (arp.clockTicks += weight) >= div)) {
        arp.clockTicks = 0;
        arpTick(c);
    }
    // The notes of the step (ratchet, swing) and their gates, on the half pulses.
    if (arpEnabled() && heldCount > 0) {
        const double ph = double(pulse != kNoPulse ? modPos(pulse, div) : arp.clockTicks) / div;
        if (arp.sched.due(ph)) arpRun(ph, c);
    }
    if (!lanesToo) return;
    lanesCatchUp();
    const int max = trackCount();
    for (int i = 0; i < max; ++i) {
        LaneState& L = lanes[size_t(i)];
        if (L.arpNote < 0 || !(L.offIn > 0 || L.tiedHold)) continue;
        if ((L.arpClkT += weight) >= div) {
            L.arpClkT = 0;
            laneArpTick(i, c);
        }
        const double ph = double(L.arpClkT) / div;  // ratchet, swing, gate
        if (L.arpSch.due(ph)) laneArpRun(i, ph, c);
    }
}

// The half pulse between two MIDI clocks: for an arpeggio of odd division, and for the sequencer at 1/64.
void Impl::halfPulse(uint64_t c) noexcept {
    halfPulseIn = 0;
    if (arpHalves()) arpPulse(c);
    if (seqHalves()) seqMidiPulse(c, 1);
}

// MIDI clock pulse: its duration is measured (an interval of a second or more is ignored), then it counts for the
// sequencer.
void Impl::seqMidiClock(uint64_t c) noexcept {
    const uint64_t pos = rStart + rI;
    const uint64_t dt = pos - seq.lastClock;
    if (dt > 0 && dt < hostRate()) seq.spt = 0.9 * seq.spt + 0.1 * double(dt);  // smoothed duration of a pulse
    seq.lastClock = pos;
    seqMidiPulse(c, clockWeight());
}

// A clock or the half pulse after it (weight: half pulses it stands for): the sequencer moves on when it
// follows the MIDI clock and the row has received all its half pulses.
void Impl::seqMidiPulse(uint64_t c, int weight) noexcept {
    if (global.seqClock != SeqClock::Midi || !seq.on || !seq.run) return;
    if ((seq.clockCount += weight) >= lineHalves(seq.step)) {
        seq.clockCount = 0;
        seqTick(c);
    }
}

// MIDI Start with the MIDI clock: the sequencer runs from step 0 at the next pulse (the clock count primed so that
// the first pulse starts a step), the tracks put back at rest.
void Impl::seqMidiStart() noexcept {
    if (global.seqClock != SeqClock::Midi) return;
    seq.run = true;
    seq.step = seq.len - 1;
    seq.stepAbs = -1;
    seq.entrySeen = -1;
    seq.speed = std::clamp<int>(global.speed, 1, kSpeedMax);
    curveSpeedSet = 0;  // the TK curve sets its value again
    seq.clockCount = lineHalves(seq.step) - clockWeight();
    const uint64_t c = at();
    lanesCatchUp();
    for (int i = 0; i < kTracks; ++i) hardPoly(i, c);
    clearLanes(false);
    for (LaneState& L : lanes) L.arpIdx = -1;
}

// MIDI Stop with the MIDI clock: the sequencer pauses (Continue resumes), its notes released.
void Impl::seqMidiStop(uint64_t c) noexcept {
    if (global.seqClock != SeqClock::Midi) return;
    seq.run = false;
    killTag(VoiceTag::Sequencer, false, c);
    killTag(VoiceTag::Chord, false, c);
    clearLanes(true);
}

// SPP: position in sixteenth notes (6 pulses); the next pulse is the one at this position.
void Impl::seqSongPosition(int sixteenths) noexcept {
    if (global.seqClock != SeqClock::Midi) return;
    const int64_t p = int64_t(std::max(0, sixteenths)) * 6;
    if (ticksTiming()) {
        // Ticks: rows of unequal durations (groove); position searched row by row, at the current speed.
        int64_t k = 0, start = 0;  // current row and its first pulse
        const int64_t left = p - 1;  // last pulse counted before the position
        if (left < 0) {
            seq.stepAbs = -1;
            seq.step = int(modPos(-1, seq.len));
            seq.clockCount = lineHalves(seq.step) - clockWeight();
            return;
        }
        int64_t cycle = 0;  // pulses of one pass of the pattern
        for (int st = 0; st < seq.len; ++st) cycle += lineTicks(st);
        const int64_t laps = left / cycle;
        start = laps * cycle;
        for (k = laps * seq.len;; ++k) {
            const int d = lineTicks(int(modPos(k, seq.len)));
            if (left < start + d) break;
            start += d;
        }
        seq.stepAbs = k;
        seq.step = int(modPos(k, seq.len));
        seq.clockCount = 2 * int(left - start);
        return;
    }
    // In half pulses: the last one counted before the position is the clock before it, or the half pulse
    // after that clock at 1/64.
    const int hps = halfPulsesPerStep();
    const int64_t h = 2 * p - clockWeight();
    seq.stepAbs = floorDiv(h, hps);
    seq.clockCount = int(modPos(h, hps));
    seq.step = int(modPos(seq.stepAbs, seq.len));
}

int velocityVol(int velocity, bool subtracted) noexcept {
    const double lv = std::clamp(velocity / 127.0, 0.0, 1.0);
    if (!subtracted) return std::max(1, int(std::floor(lv * 15.0 + 0.5)));
    // The engine's attenuated(15, level), the velocity's level clamped as the engine plays it live.
    const auto& t = ymcore::tables::kMixTable;
    const double want = std::log(double(t[31]) * std::max(lv, 0.05));
    int best = 1;
    double err = HUGE_VAL;
    for (int k = 1; k <= 15; ++k)
        if (const double e = std::fabs(std::log(double(t[2 * k + 1])) - want); e < err) {
            err = e;
            best = k;
        }
    return best;
}

}  // namespace stym::ymengine
