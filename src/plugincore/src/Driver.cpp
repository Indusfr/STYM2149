// STYM2149 — plugincore: engine driver for the plugin (audio thread), without JUCE
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The implementation of Driver.h, whose file comment says what the driver does and on which thread. Reading order:
// process() at the end of this file (one audio block: new snapshot, automation, sync of the parameters, recorder,
// YM Player slot, the MIDI events rendered in segments, then the YM Player's sound); then sync, startAction and
// finishAction (voice mode changes and engine swaps behind a fade); then the YM Player (the ym* functions). What the
// audio thread runs must not allocate, lock or free: objects come and go through the Mailboxes (post/take/retire,
// then collect on the message thread).
#include "plugincore/Driver.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstring>
#include <utility>

#include "plugincore/Instruments.h"
#include "plugincore/Offline.h"
#include "plugincore/SteMemory.h"
#include "ymcore/Ym2149.h"

namespace stym::plugin {

using namespace ymengine;

namespace {

// Kinds of the queued events (Driver::Queued::type): one per engine call made by renderTo.
enum QType : uint8_t {
    qNoteOn, qNoteOff, qBend, qWheel, qAllOff, qManOff, qClock, qStart, qContinue, qStop, qSongPos,
    qSeqPlay, qSeqStop, qSeqSelect, qSeqPreview, qSeqSongJump, qDrumPreview,
    qDmaPreview,   // preview of a DMA slot; value 1: stop it
    qDigiPreview,  // preview of a Digidrum slot; value 1: stop it
    qProgram,      // Program Change
    qYmPlay,       // start of the YM Player (ymplay): manual play and sequencer released
    qPressure, qNotePressure, qMpeBend, qMpePressure, qMpeSlide,  // MIDI expression
    qPadOn, qPadOff,  // drum pads
    qKeysOff,         // the MIDI controller is gone
    qSeqPlayFrom,     // Play from a Song entry (the Sequencer window's ruler)
    qSeqLoopSteps,    // steps played in a loop (the Piano Roll's Ctrl+Space): a first, b last, a > b none
    qSeqLocate,       // a step of a Song entry (the Sequencer window's Bars): value entry << 24 | step, in
                      // 64 bits (the step on 24 bits, its repeats included)
    qSeqPause,        // a 1: pause, 0: resume
    qSamplePreview,   // a slot, b the flags of UiCommand::SamplePreview; value from + to × 2^24
    qSession,         // Session view: track (-1 all), a pattern, b 1 the track stops; value 1: back to the
                      // arrangement, 2: launched with Alt (its curves the other way)
    qListenTable      // track, a the pitch table of the bank its played notes take, 0: none
};

// Key on 31 bits: clock on 3 bits, chain and resampling on 2 bits each, then the frequency of the Custom
// clock on 23 bits, then the YM mixing on bit 30; bit 31 of the request word says whether a new
// engine is wanted. The machines of Multi-PSG are not in it: service() takes them from the parameters when they want
// the same key.
static_assert(kCustomClockMaxHz < (1 << 23));
constexpr int kActiveBit = 31;
constexpr uint64_t kKeyMask = (uint64_t(1) << 31) - 1;
uint32_t packKey(const ConfigKey& k) noexcept {
    return uint32_t(k.clock & 7) | uint32_t(k.chain & 3) << 3 | uint32_t(k.resampling & 3) << 5 |
           (k.hz & 0x7fffff) << 7 | uint32_t(k.mix & 1) << 30;  // the YM mixing, bit 30
}
ConfigKey unpackKey(uint64_t r) noexcept {
    ConfigKey k;
    k.clock = uint8_t(r & 7);
    k.chain = uint8_t((r >> 3) & 3);
    k.resampling = uint8_t((r >> 5) & 3);
    k.hz = uint32_t((r >> 7) & 0x7fffff);
    k.mix = uint8_t((r >> 30) & 1);
    return k;
}

// Rounding of the prototype (Math.round).
int jsRound(double x) noexcept { return int(std::floor(x + 0.5)); }

// Track fields of the mixer strip: applied by setTrackMix, without rebuilding the track's sound (setTrack).
bool isMixField(int f) noexcept {
    switch (Track(f)) {
    case Track::On:
    case Track::Level:
    case Track::Pan:
    case Track::Mute:
    case Track::Solo:
    case Track::Send:
    case Track::LevelR:
    case Track::MuteR:
    case Track::SoloR:
    case Track::Link:
    case Track::Mono:
    case Track::SendPre:
    case Track::SendB: return true;
    default: return false;
    }
}

// Global settings applied by setGlobal() (the others: engine configuration, STE bass and treble).
bool isEngineGlobal(int g) noexcept {
    // The machines of chips 2 to 16: the STE mask (a change of machine), the engine configuration, the tone.
    if (machineOf(Global(g)).first > 0) return false;
    switch (Global(g)) {
    case Global::ChipClock:
    case Global::ChipClockHz:
    case Global::OutputChain:
    case Global::Resampling:
    case Global::SteBass:
    case Global::SteTreble:
    case Global::SteGlide:
    case Global::Mpe:           // MPE: read by the driver
    case Global::MpeBendRange:
    case Global::DrumPads:      // drum pads: read by the driver
    case Global::VelocityCurve:  // curves of the controller: applied by the driver
    case Global::AftertouchCurve:
    case Global::Gate:  // global gate: carried by the tracks (trackGate)
    case Global::GateAll: return false;
    default: return true;
    }
}

// MPE: in the studio modes only, where every note has its own channel of the chip.
bool mpeOn(const ParamValues& v) noexcept {
    return value(v, Global::Mpe) >= 0.5f && studioMode(voiceMode(v));
}

// The same outputs from sample `at` of the block on, for a render segment that starts there.
Outputs offsetOutputs(const Outputs& o, uint32_t at) noexcept {
    Outputs r;
    r.left = o.left ? o.left + at : nullptr;
    r.right = o.right ? o.right + at : nullptr;
    for (size_t i = 0; i < r.track.size(); ++i) r.track[i] = o.track[i] ? o.track[i] + at : nullptr;
    for (size_t i = 0; i < r.chip.size(); ++i) r.chip[i] = o.chip[i] ? o.chip[i] + at : nullptr;
    r.click = o.click ? o.click + at : nullptr;
    return r;
}

}  // namespace

Driver::Driver() = default;

// The audio thread no longer runs: whatever either side still holds (mailboxes, prepared engine, snapshot, takes,
// YM Player slot) is freed here.
Driver::~Driver() {
    built_.clear();
    snapshots_.clear();
    delete incoming_;
    delete snapshot_;
    delete rec_;
    delete recIn_.exchange(nullptr);
    delete recOut_.exchange(nullptr);
    ymBox_.clear();
    delete ymSlot_;
    delete ymFade_;
    ymCustomBox_.clear();
    delete ymCustom_;
}

uint32_t Driver::fadeSamples() const noexcept {
    // Panic fade of the engine: 64 steps at 48 kHz, then the resampling delay, so that the end of the fade
    // is output before the switch.
    // ceil(64 × rate / 48000) in integers.
    const uint32_t fade = uint32_t((uint64_t(64) * setup_.sampleRate + 47999) / 48000);
    return fade + (slot_ ? slot_->engine.latencySamples() : 0) + 1;
}

// A new engine with every setting of `values` and `snap`, then prepared for `key` (allocations): message thread, or
// the audio thread outside real time. Patterns, instruments and the current pattern are given to it once it is in
// use (applySnapshotData, carrySequencer), from the snapshot of that moment.
std::unique_ptr<Driver::EngineSlot> Driver::build(const ConfigKey& key, const ParamValues& values,
                                                  const Snapshot& snap) const {
    auto s = std::make_unique<EngineSlot>();
    s->key = key;
    Engine& e = s->engine;
    ymengine::GlobalParams g = toGlobal(values, snap.state.global);
    if (fixedSeqClock_) g.seqClock = *fixedSeqClock_;
    e.setGlobal(g);
    e.setTempoScale(tempoScale_);
    for (int t = 0; t < kTracks; ++t) e.setTrack(t, toTrack(values, t, snap.state.tracks[size_t(t)]));
    e.setKit(snap.state.kit);
    for (int i = 0; i < kDigidrumSlotsMax; ++i)
        e.setDigidrumSlot(i, digidrumEngineSlot(snap.state.digiSlots[size_t(i)]));
    e.setDma(snap.state.dma);
    // The samples of `snap`, those that do not fit in the memory of the Atari left out. The engine reads them
    // where they are: before it plays, applySnapshotData points it again at those of the copy of the audio thread.
    const SteMemory mem = steMemory(snap.state, voiceMode(values), steMachine(values));
    for (int i = 0; i < kDigidrumSlotsMax; ++i)
        if (!mem.digiMuted[size_t(i)]) {
            e.shareUserSample(i, snap.state.digidrums[size_t(i)]);
            e.shareDigidrumSource(i, snap.state.digiSlots[size_t(i)].source.span());
        }
    for (int i = 0; i < kDmaSlotsMax; ++i)
        if (!mem.dmaMuted[size_t(i)]) e.shareDmaSample(i, snap.state.dmaSamples[size_t(i)]);
    s->kitVersion = snap.kitVersion;
    e.prepare(engineConfig(key, values, setup_.sampleRate, setup_.trackOutputs));
    return s;
}

void Driver::setTempoScale(double scale) noexcept {
    tempoScale_ = scale;
    if (slot_) slot_->engine.setTempoScale(scale);
}

// Global settings of the engine; outside real time (bounce, export), no metronome.
GlobalParams Driver::globalFor(const ParamValues& values) const noexcept {
    GlobalParams g = toGlobal(values, snapshot_->state.global);
    if (fixedSeqClock_) g.seqClock = *fixedSeqClock_;
    if (offline_) g.metronome = false;
    if (offline_) g.sequencer = true;  // an export plays the patterns whatever the view
    return g;
}

// Copy kept by the driver: engine instruments drawn from the state (message thread).
std::unique_ptr<Snapshot> Driver::copyOf(const Snapshot& snapshot) {
    auto s = std::make_unique<Snapshot>(snapshot);  // the state's instruments shared with the source (HeapArray)
    // Fresh, not a copy of the source's to be overwritten, and not zero-filled first: fillInstruments writes each one
    // whole (optimisation review 27/11/2026, OA16).
    s->instruments = HeapArray<ymengine::Instrument, ymengine::kInstruments>::forOverwrite();
    fillInstruments(s->state, s->instruments.array());
    s->audition = {s->state.audition.used, s->state.audition.patch, s->state.audition.arp};
    // The time line of the automation curves.
    const ymseq::Project& p = s->state.seq;
    s->autoStart.clear();
    s->autoLen.clear();
    s->patternStart.fill(-1);
    int64_t at = 0;
    for (const ymseq::SongEntry& e : p.song.entries) {
        if (e.kind == ymseq::SongKind::Pattern && e.pat >= 0 && e.pat < ymseq::kPatterns &&
            s->patternStart[size_t(e.pat)] < 0)
            s->patternStart[size_t(e.pat)] = at;
        const int len = p.entrySteps(e);
        s->autoStart.push_back(at);
        s->autoLen.push_back(len);
        at += int64_t(len) * ymseq::Project::entryRepeats(e);
    }
    return s;
}

// The Song's automation curves at the position played, before the parameters reach the engine: each curve
// sets its parameter's value for this block, the tempo curve the engine's tempo. In the 16 to 64 channel modes, while
// the Song plays; otherwise nothing (Authentic 3ch and Multi-PSG automate per entry).
void Driver::applyAutomation(ParamValues& values) noexcept {
    if (!slot_ || !snapshot_) return;
    ymengine::Engine& eng = slot_->engine;
    const auto& lanes = snapshot_->state.seq.song.automation;
    // The engine's status (about 0.4 µs: each track's step) only when there are curves (optimisation review
    // 22/11/2026, O6), once for the Session and the Song (O4).
    if (lanes.empty()) {
        eng.setTempoCurve(0);
        eng.setSpeedCurve(0);
        return;
    }
    const auto st = eng.seqStatus();
    if (sessionCurves(values, eng, st, false) || !snapshot_->state.global.songMode) {
        eng.setTempoCurve(0);
        eng.setSpeedCurve(0);
        return;
    }
    const auto& start = snapshot_->autoStart;
    if (!st.playing || st.songPos < 0 || st.songPos >= int(start.size())) {
        eng.setTempoCurve(0);
        eng.setSpeedCurve(0);
        return;
    }
    const size_t pos = size_t(st.songPos);
    // Authentic 3ch and Multi-PSG: a value per step (what the export bakes into the rows), on the parameters the
    // replay routine plays; the studio modes: the curve as drawn, between two steps too.
    const bool studio = studioMode(voiceMode(values));
    double x = double(start[pos]) + double(std::max(0, st.songRep)) * snapshot_->autoLen[pos] + std::max(0, st.step);
    if (studio) x += std::clamp(st.stepFrac, 0.0, 1.0);
    bool tempo = false, ticks = false;
    for (const ymseq::AutoLane& l : lanes) {
        if (l.points.empty()) continue;
        if (l.param == ymseq::kAutoTempo) {
            eng.setTempoCurve(l.valueAt(x, false));
            tempo = true;
        } else if (l.param == ymseq::kAutoTicks) {  // in steps, at the step played
            eng.setSpeedCurve(int(std::lround(l.valueAt(std::floor(x), true))));
            ticks = true;
        } else if (l.param >= 0 && l.param < kParamCount && (studio || authenticCurveParam(l.param))) {
            const ParamSpec& spec = paramSpec(l.param);
            const bool stepped = spec.kind == ParamKind::Bool || spec.kind == ParamKind::Choice;
            values[size_t(l.param)] = clampToSpec(spec, l.valueAt(x, stepped));
        }
    }
    if (!tempo) eng.setTempoCurve(0);
    if (!ticks) eng.setSpeedCurve(0);
}

// Session (Indus, 26/11/2026 06:25-07:13): while the session plays, each track's clip plays the curves of that
// track's parameters at its place in the first Song entry of its pattern (patternStart), when its trigger's rule says
// so (SessionState::playsCurves), the other way after an Alt+click (SeqStatus::clipFlip). The tempo, TK and global
// curves are the Song's own and stay out. atStep: the start of a step (automateStep), the engine's tracks set at once;
// returns whether the session plays (the Song's curves then left alone).
bool Driver::sessionCurves(ParamValues& values, ymengine::Engine& e, const ymengine::Engine::SeqStatus& st,
                           bool atStep) noexcept {
    if (!st.playing || !st.session) return false;
    const ymseq::Project::SessionState& ss = snapshot_->state.seq.session;
    const bool studio = studioMode(voiceMode(values));
    std::bitset<kTracks> touched;
    for (const ymseq::AutoLane& l : snapshot_->state.seq.song.automation) {
        if (l.points.empty() || l.param < 0 || l.param >= kParamCount) continue;
        if (!studio && !authenticCurveParam(l.param)) continue;
        const ParamSpec& spec = paramSpec(l.param);
        const int t = spec.track;
        if (t < 0 || t >= kTracks) continue;
        const int clip = st.clip[size_t(t)];
        if (clip < 0 || clip >= ymseq::kPatterns) continue;
        const int64_t from = snapshot_->patternStart[size_t(clip)];
        if (from < 0 || ss.playsCurves(t, clip) == bool(st.clipFlip >> t & 1)) continue;
        double x = double(from) + std::max(0, int(st.clipStep[size_t(t)]));
        if (studio && !atStep) x += std::clamp(st.stepFrac, 0.0, 1.0);
        const float v = clampToSpec(spec, l.valueAt(x, spec.kind == ParamKind::Bool || spec.kind == ParamKind::Choice));
        if (values[size_t(l.param)] == v) continue;
        values[size_t(l.param)] = v;
        if (atStep) {
            applied_[size_t(l.param)] = v;
            touched.set(size_t(t));
        }
    }
    for (int t = 0; t < kTracks; ++t)
        if (touched.test(size_t(t))) e.setTrack(t, toTrack(values, t, snapshot_->state.tracks[size_t(t)]));
    return true;
}

void Driver::stepHook(void* self, ymengine::Engine& e) noexcept { static_cast<Driver*>(self)->automateStep(e); }

// The block-start values of applyAutomation take the step played when the block starts: a step that starts within the
// block would play its first notes with the values of the step before (one step late). Here, at the start of each
// step, its values; the engine's track settings changed at once, as sync would.
void Driver::automateStep(ymengine::Engine& e) noexcept {
    if (!live_ || !snapshot_ || !slot_ || &e != &slot_->engine || !appliedValid_ || action_ != Action::None) return;
    ParamValues& values = *live_;
    const auto& lanes = snapshot_->state.seq.song.automation;
    if (lanes.empty()) return;
    // The studio modes: only the TK curve here, set at the start of the row it reaches.
    const bool studio = studioMode(voiceMode(values));
    if (studio && (!snapshot_->state.global.songMode || std::none_of(lanes.begin(), lanes.end(), [](const ymseq::AutoLane& l) {
                       return l.param == ymseq::kAutoTicks && !l.points.empty();
                   })))
        return;
    const auto st = e.seqStatus();  // once for the Session and the Song (O4)
    if (!studio && sessionCurves(values, e, st, true)) return;
    if (!snapshot_->state.global.songMode) return;
    const auto& start = snapshot_->autoStart;
    if (!st.playing || st.songPos < 0 || st.songPos >= int(start.size())) return;
    // The session playing: the Song's TK curve stays out, as applyAutomation leaves it (review of 26/11/2026:
    // set here at each row, reset there at each block, the ticks per line jumped).
    if (st.session) return;
    const size_t pos = size_t(st.songPos);
    const double x =
        double(start[pos]) + double(std::max(0, st.songRep)) * snapshot_->autoLen[pos] + std::max(0, st.step);
    std::bitset<kTracks> touched;
    for (const ymseq::AutoLane& l : lanes) {
        if (l.points.empty()) continue;
        if (l.param == ymseq::kAutoTicks) {
            e.setSpeedCurve(int(std::lround(l.valueAt(x, true))));
        } else if (studio) {
            continue;
        } else if (l.param == ymseq::kAutoTempo) {
            e.setTempoCurve(l.valueAt(x, false));
        } else if (authenticCurveParam(l.param)) {
            const ParamSpec& spec = paramSpec(l.param);
            const float v = clampToSpec(spec, l.valueAt(x, spec.kind == ParamKind::Bool || spec.kind == ParamKind::Choice));
            if (values[size_t(l.param)] == v) continue;
            values[size_t(l.param)] = v;
            applied_[size_t(l.param)] = v;
            touched.set(size_t(spec.track));
        }
    }
    for (int t = 0; t < kTracks; ++t)
        if (touched.test(size_t(t))) e.setTrack(t, toTrack(values, t, snapshot_->state.tracks[size_t(t)]));
}

void Driver::prepare(const Setup& setup, const ParamValues& values, const Snapshot& snapshot) {
    // Audio thread stopped: a running take stops with the engine that played it.
    if (rec_ && slot_) finishTake();
    built_.clear();
    snapshots_.clear();
    delete incoming_;
    incoming_ = nullptr;
    delete snapshot_;
    setup_ = setup;
    // A host that prepares at 0 Hz (probe, offline initialisation) would divide by zero in the resamplers and size
    // the buses from an infinite step: same floor as the offline renders.
    setup_.sampleRate = std::max<uint32_t>(8000, setup.sampleRate);
    latest_ = copyOf(snapshot);
    snapshot_ = new Snapshot(*latest_);  // the same instruments, shared
    monitor_.prepare(setup_.sampleRate);
    wantKey_ = configKey(values);
    slot_ = build(wantKey_, values, *snapshot_);
    applySnapshotData();
    // No engine requested, no transition, no queued event; the controllers start again from rest.
    request_.store(0);
    requestSerial_ = 0;
    builtFor_ = 0;
    action_ = Action::None;
    fadeLeft_ = 0;
    bend_.fill(0);
    wheel_.fill(0);
    wheelsHeld_ = 0;
    press_.fill(0);
    program_.fill(0);
    keyPads_.fill(0);
    qHead_ = qTail_ = 0;
    appliedValid_ = false;
    applyAll(values);
    latency_.store(slot_->engine.latencySamples());
    prepared_.store(true, std::memory_order_release);
    // YM Player: new chip with the new settings, which resumes the current playback (audio thread stopped).
    const ParamValues pv = playerValues(values);  // the Player view's Computer
    ymRenderKey_ = playerKey(pv);  // its chain locked on machine 1
    ymRender_ = engineConfig(ymRenderKey_, pv, setup_.sampleRate, 0).render;
    ymRender_.side = true;  // the stereo width
    // A playback posted while the audio was stopped, taken as takeYm() does: a new chip resumes the current playback,
    // a new tune starts its counters again.
    if (YmSlot* pending = ymBox_.take()) {
        beginYm(*pending);
        delete ymSlot_;
        ymSlot_ = pending;
    }
    ymBox_.clear();
    // A cross-fade going on stops there; its sound is rendered a chunk at a time.
    delete ymFade_;
    ymFade_ = nullptr;
    ymFadeL_.assign(OfflineRender::kChunk, 0.0f);
    ymFadeR_.assign(OfflineRender::kChunk, 0.0f);
    // Pitch Follows: the player's sound read at rate × speed and resampled to the rate, one pair of resamplers
    // per speed (the ratios speed / 100 have small denominators: exact phases, small tables).
    for (size_t i = 0; i < kYmSpeeds.size(); ++i) {
        if (kYmSpeeds[i] == 100) continue;
        YmCustomSpeed c;
        c.centi = kYmSpeeds[i] * 100;
        prepareCustomSpeed(c, setup_.sampleRate);
        ymSpeedL_[i] = std::move(c.l);
        ymSpeedR_[i] = std::move(c.r);
    }
    // A Custom speed: the one posted, at the new rate.
    if (YmCustomSpeed* c = ymCustomBox_.take()) {
        delete ymCustom_;
        ymCustom_ = c;
    }
    ymCustomBox_.clear();
    if (ymCustom_) prepareCustomSpeed(*ymCustom_, setup_.sampleRate);
    ymSpeedAt_ = -1;
    // A project played: its driver follows the host rate, from the start.
    if (ymSlot_ && ymSlot_->project && ymProject_ &&
        ymSlot_->project->sampleRate() != std::max<uint32_t>(8000, setup_.sampleRate)) {
        ymSlot_->project = projectRender();
        ymPosition_.store(0, std::memory_order_relaxed);
        ymFrames_.store(0, std::memory_order_relaxed);
        // Its pass counted again from the start, at the new rate, as takeYm() does (the old rate's samples
        // gave a wrong position).
        ymPassStart_ = ymPassBase_ = 0;
        ymProjTune_ = 0;
        ymEntry_.store(ymSlot_->project->songEntry(), std::memory_order_relaxed);
    }
    if (ymSlot_ && ymSlot_->playback && ymTune_) {
        auto p = std::make_unique<YmPlayback>(ymTune_, ymSubsong_, ymRender_, ymStream_, ymInnerSpeed(), ymVblMilli());
        p->continueFrom(*ymSlot_->playback);
        ymSlot_->playback = std::move(p);
        ymSlot_->continues = false;
        ymKey_ = wantKey_;
        ymRate_ = setup_.sampleRate;
    }
    ymBass_ = ymTreble_ = INT32_MIN;
}

// Two copies: latest_ stays here for the engines that service() builds; the other goes to the audio thread, which
// owns it until it retires it.
void Driver::publish(const Snapshot& snapshot) {
    latest_ = copyOf(snapshot);
    snapshots_.collect();
    // The audio thread's copy shares latest_'s instruments and the state's arrays, which it only reads (two
    // fills of the 4096 instruments per edit before).
    snapshots_.post(std::make_unique<Snapshot>(*latest_));
}

ParamValues Driver::playerValues(const ParamValues& values) const noexcept {
    ParamValues v = values;
    if (const int c = ymComputer_.load(std::memory_order_relaxed); c >= 0) {
        v[size_t(paramIndex(Global::Computer))] = float(std::clamp(c, 0, 1));
        clockFollowsComputer(v, 0);  // its Chip clock follows, as the menu's
    }
    return v;
}

void Driver::service(const ParamValues& values) {
    snapshots_.collect();
    built_.collect();
    ymBox_.collect();
    if (prepared()) {
        // YM Player: chain, resampling or rate changed → new chip that resumes playback.
        const ParamValues pv = playerValues(values);  // the Player view's Computer
        const ConfigKey key = playerKey(pv);  // its chain locked on machine 1
        ymRenderKey_ = key;
        ymRender_ = engineConfig(key, pv, setup_.sampleRate, 0).render;
        ymRender_.side = true;
        if (ymTune_ && (key.chain != ymKey_.chain || key.resampling != ymKey_.resampling || key.mix != ymKey_.mix ||
                       setup_.sampleRate != ymRate_))
            postYm(true);
    }
    if (!latest_) return;
    // Engine request of the audio thread: built once per request word (serial and key), then posted. The audio
    // thread checks the key of what it takes, so an engine built for an outdated request is simply handed back.
    const uint64_t r = request_.load(std::memory_order_acquire);
    if (((r >> kActiveBit) & 1) == 0 || r == builtFor_) return;
    // The key requested, with the machines of Multi-PSG of the parameters when they want it, so that the engine built
    // matches the key the audio thread wants.
    ConfigKey key = configKey(values);
    if (packKey(key) != (r & kKeyMask)) key = unpackKey(r);
    built_.post(build(key, values, *latest_));
    builtFor_ = r;
}

bool Driver::armRecorder(int chip) {
    if (recState_.load(std::memory_order_acquire) != uint8_t(RecorderState::Idle) ||
        recIn_.load(std::memory_order_acquire) || recOut_.load(std::memory_order_acquire))
        return false;
    auto b = std::make_unique<RecBuffer>();
    b->frames.resize(kRecorderMaxFrames);
    b->take.chip = uint8_t(std::clamp(chip, 0, ymengine::kMaxChips - 1));
    recChip_.store(b->take.chip, std::memory_order_relaxed);
    recFrames_.store(0, std::memory_order_relaxed);
    recStop_.store(false, std::memory_order_release);
    recState_.store(uint8_t(RecorderState::Armed), std::memory_order_release);  // before the audio thread takes it
    recIn_.store(b.release(), std::memory_order_release);
    return true;
}

void Driver::disarmRecorder() {
    // Not yet taken by the audio thread (no block rendered since): handed back at once, without frames.
    if (RecBuffer* b = recIn_.exchange(nullptr, std::memory_order_acq_rel)) {
        delete b;
        recState_.store(uint8_t(RecorderState::Idle), std::memory_order_release);
        return;
    }
    if (recState_.load(std::memory_order_acquire) != uint8_t(RecorderState::Idle))
        recStop_.store(true, std::memory_order_release);
}

std::unique_ptr<RegisterTake> Driver::takeRecording() {
    std::unique_ptr<RecBuffer> b(recOut_.exchange(nullptr, std::memory_order_acq_rel));
    if (!b) return nullptr;
    auto t = std::make_unique<RegisterTake>(std::move(b->take));
    t->frames.assign(b->frames.begin(), b->frames.begin() + std::ptrdiff_t(b->count));
    return t;
}

// ---- Audio thread ----

// Start of a block: armed take received, started when playback starts, stopped when it stops.
void Driver::runRecorder(const ParamValues& values) noexcept {
    if (!rec_) {
        rec_ = recIn_.exchange(nullptr, std::memory_order_acq_rel);
        if (!rec_) return;
        rolling_ = false;
    }
    Engine& e = slot_->engine;
    const bool stop = recStop_.exchange(false, std::memory_order_acq_rel);
    const bool playing = host_.playing || e.seqStatus().playing;
    if (rolling_) {
        if (stop || !playing || !e.capturing()) finishTake();
        else recFrames_.store(e.capturedFrames(), std::memory_order_relaxed);
        return;
    }
    if (stop) {
        finishTake();
        return;
    }
    // Armed: the take starts at the first block that plays in a 3-channel mode, outside a transition.
    if (!playing || action_ != Action::None || studioMode(voiceMode(values))) return;
    e.startCapture(rec_->take.chip, rec_->frames);
    if (!e.capturing()) return;  // chip absent (a single chip): the take stays armed
    rolling_ = true;
    rec_->take.frameHz = e.captureHz();
    // The clock of the PSG captured, not the first one's (an ST and an STE in Multi-PSG, bug review 26/11/2026).
    const ymcore::MasterClock clk = e.chip(int(rec_->take.chip)).config().chip.clock;
    rec_->take.clockNum = clk.num;
    rec_->take.clockDen = clk.den;
    recState_.store(uint8_t(RecorderState::Rolling), std::memory_order_release);
}

// End of the take (audio thread, or message thread with the audio thread stopped): handed back to the message
// thread. recOut_ is free: armRecorder does not start as long as a take has not been collected.
void Driver::finishTake() noexcept {
    if (!rec_) return;
    rec_->count = rolling_ ? slot_->engine.stopCapture() : 0;
    rolling_ = false;
    recFrames_.store(rec_->count, std::memory_order_relaxed);
    recOut_.store(rec_, std::memory_order_release);
    rec_ = nullptr;
    recState_.store(uint8_t(RecorderState::Idle), std::memory_order_release);
}

// Audio thread, at the start of a block: the newest snapshot posted by publish() becomes the current one, and the
// previous one is retired for the message thread to delete (service, collect).
void Driver::takeSnapshot() noexcept {
    if (!snapshots_.canRetire()) return;  // the message thread has not destroyed the previous ones yet: later
    Snapshot* s = snapshots_.take();
    if (!s) return;
    Snapshot* old = snapshot_;
    snapshot_ = s;
    extrasDirty_ = true;
    applySnapshotData();   // the engine now reads the patterns of the new copy
    snapshots_.retire(old);
}

// Audio thread: points the engine at the data of the current snapshot (kit, Digidrum and DMA settings, samples,
// patterns, instruments), on each new snapshot and when a new engine comes in. No copy, no allocation.
void Driver::applySnapshotData() noexcept {
    // Kit: only when it changed. setKit recomputes the kit on this thread (a few hundred microseconds, a known
    // limit).
    EngineSlot& s = *slot_;
    if (s.kitVersion != snapshot_->kitVersion) {
        s.engine.setKit(snapshot_->state.kit);
        s.kitVersion = snapshot_->kitVersion;
    }
    for (int i = 0; i < kDigidrumSlotsMax; ++i)
        s.engine.setDigidrumSlot(i, digidrumEngineSlot(snapshot_->state.digiSlots[size_t(i)]));
    s.engine.setDma(snapshot_->state.dma);
    applySamples();
    s.engine.setSequence(&snapshot_->seq);
    s.engine.setInstruments(&std::as_const(snapshot_->instruments).array());  // read only: never a copy here
    s.engine.setAudition(&snapshot_->audition);
    if (s.patternSerial != snapshot_->patternSerial) {
        s.engine.seqSelectPattern(0, snapshot_->state.seq.current);
        s.patternSerial = snapshot_->patternSerial;
        // The clips that played in the Session view when the project was saved.
        const auto& ss = snapshot_->state.seq.session;
        s.engine.sessionOff(0);
        if (ss.on)
            for (int t = 0; t < kTracks; ++t) s.engine.sessionLaunch(0, t, ss.clips[size_t(t)]);
    }
}

// Each block: publishes in request_ the configuration the parameters want, for service(); keeps a prepared engine
// that matches it in incoming_ (sync then starts the swap) and hands back one that no longer matches. retire() fails
// only when the ring of returned objects is full: the object is then kept and handed back at a later block.
void Driver::requestConfig(const ParamValues& values, bool offline) noexcept {
    const ConfigKey want = configKey(values);
    if (!(want == wantKey_)) {
        wantKey_ = want;
        ++requestSerial_;
    }
    bool active = !(want == slot_->key);
    if (active && offline && action_ == Action::None) {
        // Outside real time: new preparation at once, at the same sample on each render (allocations allowed: the
        // thread has no deadline).
        std::unique_ptr<EngineSlot> fresh = build(want, values, *snapshot_);
        delete incoming_;
        incoming_ = nullptr;
        if (rolling_) finishTake();  // the take stops with its engine
        const Engine::SeqStatus seq = slot_->engine.seqStatus();
        slot_ = std::move(fresh);
        ++swaps_;
        appliedValid_ = false;
        latency_.store(slot_->engine.latencySamples(), std::memory_order_relaxed);
        replayControllers();
        carrySequencer(seq);
        active = false;
    }
    request_.store(uint64_t(requestSerial_) << 32 | uint64_t(active ? 1 : 0) << kActiveBit | packKey(want),
                   std::memory_order_release);
    if (incoming_ && !(incoming_->key == want) && action_ == Action::None && built_.retire(incoming_))
        incoming_ = nullptr;  // request outdated
    if (active && !incoming_ && built_.canRetire()) {
        if (EngineSlot* b = built_.take()) {
            if (b->key == want)
                incoming_ = b;
            else
                built_.retire(b);
        }
    }
}

// The engine reads the samples of the current copy, those that do not fit in the memory of the Atari in a 3-channel
// mode replaced by nothing (silent): each slot whose bytes are not those it already reads is given again (the
// voices playing it stop). Without allocation: the bytes stay those of the copy, kept until the next one is applied.
void Driver::applySamples() noexcept {
    Engine& e = slot_->engine;
    const NonParamState& st = snapshot_->state;
    const SteMemory mem = steMemory(st, appliedMode_, appliedSte_);
    auto same = [](auto now, auto want) { return now.data() == want.data() && now.size() == want.size(); };
    for (int i = 0; i < kDigidrumSlotsMax; ++i) {
        const std::span<const uint8_t> want =
            mem.digiMuted[size_t(i)] ? std::span<const uint8_t>{} : st.digidrums[size_t(i)].span();
        if (!same(e.userSample(i), want)) e.shareUserSample(i, want);
        e.shareDigidrumSource(i, mem.digiMuted[size_t(i)] ? std::span<const int8_t>{}
                                                          : st.digiSlots[size_t(i)].source.span());
    }
    for (int i = 0; i < kDmaSlotsMax; ++i) {
        const std::span<const int8_t> want =
            mem.dmaMuted[size_t(i)] ? std::span<const int8_t>{} : st.dmaSamples[size_t(i)].span();
        if (!same(e.dmaSample(i), want)) e.shareDmaSample(i, want);
    }
}

// Every parameter and track setting applied to the current engine, whatever changed.
void Driver::applyAll(const ParamValues& values) noexcept {
    Engine& e = slot_->engine;
    const Snapshot& s = *snapshot_;
    e.setGlobal(globalFor(values));
    appliedOffline_ = offline_;
    for (int k = 0; k < ymengine::kMaxChips; ++k)  // the tone of each machine
        e.setMachineTone(k, intValue(values, machineParam(k, MachineField::Bass)),
                         intValue(values, machineParam(k, MachineField::Treble)));
    e.setToneGlide(value(values, Global::SteGlide));
    for (int t = 0; t < kTracks; ++t) {
        const TrackParams p = toTrack(values, t, s.state.tracks[size_t(t)]);
        e.setTrack(t, p);
        appliedGen_[size_t(t)] = p.patch.generator;
    }
    appliedMode_ = voiceMode(values);
    appliedSte_ = steMachine(values);
    applySamples();  // the memory of the Atari limits the samples in the 3-channel modes only
    applied_ = values;
    appliedValid_ = true;
    extrasDirty_ = false;
}

// Start of each block, after each CC that changes a parameter, and at the end of a fade: applies what changed since
// applied_. A new mode or machine and a prepared engine first go through a fade (startAction); otherwise only the
// changed globals, the STE tone and the changed tracks are applied (mix only, or the whole track sound).
void Driver::sync(const ParamValues& values) noexcept {
    requestConfig(values, offline_);
    if (action_ != Action::None) return;  // applied at the end of the fade
    if (!appliedValid_) {
        applyAll(values);
        return;
    }
    if (voiceMode(values) != appliedMode_ || steMachine(values) != appliedSte_) {  // mode or machine
        startAction(Action::ModeChange);
        return;
    }
    if (incoming_) {
        startAction(Action::EngineSwap);
        return;
    }
    // Nothing changed since the last block: every comparison below would find nothing, at about 33 000 instructions
    // a block (optimisation review 27/11/2026, OA5).
    if (!extrasDirty_ && offline_ == appliedOffline_ && std::memcmp(values.data(), applied_.data(), sizeof values) == 0)
        return;
    Engine& e = slot_->engine;
    const Snapshot& s = *snapshot_;
    auto changed = [&](int i) { return values[size_t(i)] != applied_[size_t(i)]; };

    bool global = extrasDirty_ || offline_ != appliedOffline_;
    for (int g = 0; g < kGlobalParams && !global; ++g)
        if (isEngineGlobal(g) && changed(g)) global = true;
    // The held notes change destination.
    if (changed(paramIndex(Global::MidiRouting)) || changed(paramIndex(Global::DrumPads))) e.allNotesOff(0);
    if (global) {
        e.setGlobal(globalFor(values));
        appliedOffline_ = offline_;
    }
    // Changed during playback: the shelves glide to the new setting over STE Glide, at once with 0 ms.
    if (changed(paramIndex(Global::SteGlide))) e.setToneGlide(value(values, Global::SteGlide));
    for (int k = 0; k < ymengine::kMaxChips; ++k) {  // of each machine
        const Global b = machineParam(k, MachineField::Bass), tr = machineParam(k, MachineField::Treble);
        if (changed(paramIndex(b)) || changed(paramIndex(tr)))
            e.setMachineTone(k, intValue(values, b), intValue(values, tr), true);
    }

    // Global gate switched on, off or changed while it plays: all tracks take it up.
    const bool gate = changed(paramIndex(Global::GateAll)) ||
                      (value(values, Global::GateAll) >= 0.5f && changed(paramIndex(Global::Gate)));
    bool release = false;
    for (int t = 0; t < kTracks; ++t) {
        bool patch = extrasDirty_ || gate, mix = false;
        for (int f = 0; f < kTrackParams; ++f)
            if (changed(paramIndex(t, Track(f)))) (isMixField(f) ? mix : patch) = true;
        if (patch) {
            const TrackParams p = toTrack(values, t, s.state.tracks[size_t(t)]);
            // New generator: the old timbre must not survive (manPanic of setEffect).
            if (p.patch.generator != appliedGen_[size_t(t)]) release = true;
            appliedGen_[size_t(t)] = p.patch.generator;
            e.setTrack(t, p);
        } else if (mix) {
            e.setTrackMix(0, t, toMix(values, t));
        }
    }
    if (release) e.releaseManual(0);
    applied_ = values;
    extrasDirty_ = false;
}

// The notes are released now; the action completes fadeSamples() later (finishAction), once the fade is heard.
void Driver::startAction(Action a) noexcept {
    slot_->engine.allNotesOff(0);
    fadeLeft_ = fadeSamples();
    action_ = a;
}

// New engine: settings published, and the sequencer continues on the same pattern, playback restarted at the start
// of the pattern in Free run, the Song at its entry and step, paused if it was (in Host sync, the host transport puts
// it back by itself; with MIDI clock, at the next Start or Continue).
void Driver::carrySequencer(const Engine::SeqStatus& seq) noexcept {
    slot_->patternSerial = snapshot_->patternSerial;
    applySnapshotData();
    if (seq.pattern >= 0) slot_->engine.seqSelectPattern(0, seq.pattern);  // -1: Rest entry of the Song
    slot_->engine.sessionOff(0);
    // The clips of the Session view go on, unless the project says the session is off: a project loaded or
    // imported, or the session left in the editor; the Song then plays again.
    if (seq.session && snapshot_->state.seq.session.on)
        for (int t = 0; t < kTracks; ++t) slot_->engine.sessionLaunch(0, t, seq.clip[size_t(t)]);
    if (!seq.playing) return;
    // The Song goes on at its entry, repeat and step instead of starting again, and a pause stays a pause (Indus,
    // 23/11/2026).
    const SeqData& d = snapshot_->seq;
    if (snapshot_->state.global.songMode && !seq.session && seq.songPos >= 0 && seq.songPos < int(d.song.size()) &&
        d.song[size_t(seq.songPos)].kind != SeqSongKind::Loop) {
        // The length of the entry's own pattern, as songLocate reads the step: a Rest or a NoteOff its argument (review
        // 23/11/2026, B3 and B4).
        const SeqSongEntry& en = d.song[size_t(seq.songPos)];
        const int len = en.kind == SeqSongKind::Rest || en.kind == SeqSongKind::NoteOff
                            ? std::clamp(int(en.arg), 1, kSeqSteps)
                            : std::clamp(int(d.patterns[size_t(std::clamp(int(en.pattern), 0, kSeqPatterns - 1))].steps),
                                         1, kSeqSteps);
        // Nothing played yet since the start or a Locate (stepAbs -1): the step shown is the one before the next
        // (review 23/11/2026, B2 of the engine list).
        const int step = seq.stepAbs < 0 ? (seq.step + 1) % len : seq.step;
        slot_->engine.seqLocate(0, seq.songPos, std::max(0, seq.songRep) * len + std::clamp(step, 0, len - 1),
                                seq.songPass);  // the pass of a jump's section too
        slot_->engine.seqPlay(0, 0, true);
    } else {
        slot_->engine.seqPlay(0);
    }
    if (seq.paused) slot_->engine.seqPause(0, true);
}

// A new engine starts from rest: the pitch bend, mod wheel, channel pressure and Program Change received so far are
// sent to it again.
void Driver::replayControllers() noexcept {
    Engine& e = slot_->engine;
    for (int t = 0; t < kTracks; ++t) {
        if (bend_[size_t(t)] != 0) e.pitchBend(0, bend_[size_t(t)], t);
        if (wheel_[size_t(t)] != 0) e.modWheel(0, wheel_[size_t(t)], t);
        if (press_[size_t(t)] != 0) e.channelPressure(0, press_[size_t(t)], t);
        if (program_[size_t(t)] != 0) e.programChange(0, program_[size_t(t)], t);
    }
}

// End of the fade of action_: for an engine swap, the prepared engine takes the place of the current one (the
// controllers, the sequencer's position and an end to a running take carried over), unless the wanted
// configuration changed during the fade; then every parameter is applied again.
void Driver::finishAction(const ParamValues& values) noexcept {
    if (action_ == Action::EngineSwap) {
        if (!incoming_ || !(incoming_->key == wantKey_)) {
            // The request changed during the fade: we keep the current engine (silent), the rest resumes.
            if (incoming_ && built_.retire(incoming_)) incoming_ = nullptr;
        } else {
            if (!built_.canRetire()) {
                fadeLeft_ = 64;  // queue full: new attempt a little later (output already silent)
                return;
            }
            const Engine::SeqStatus seq = slot_->engine.seqStatus();
            if (rolling_) finishTake();  // the take stops with its engine
            built_.retire(slot_.release());
            slot_.reset(incoming_);
            incoming_ = nullptr;
            ++swaps_;
            latency_.store(slot_->engine.latencySamples(), std::memory_order_relaxed);
            replayControllers();
            carrySequencer(seq);
        }
    }
    action_ = Action::None;
    fadeLeft_ = 0;
    appliedValid_ = false;  // everything is applied again (new mode or new engine)
    sync(values);
}

// Event at absolute sample `at` of the block. `track` -1: a note goes where the engine sends the keyboard (focused
// track, or every active track in Layer), a bend, wheel or Program Change to every track. Beyond kQueue events in
// one block, dropped and counted.
void Driver::queue(uint32_t at, uint8_t type, int track, int a, int b, double value) noexcept {
    if (qTail_ >= kQueue) {
        ++droppedMidi_;
        return;
    }
    queue_[qTail_++] = Queued{at, type, int8_t(track), uint16_t(a), uint16_t(b), value};
}

// Renders the segment [pos_, to) of the block: the queued events before `to` go to the engine first, at their offset
// in the segment (the engine counts offsets from the start of its render).
void Driver::renderTo(const Outputs& out, uint32_t to) noexcept {
    if (to <= pos_) return;
    Engine& e = slot_->engine;
    while (qHead_ < qTail_ && queue_[qHead_].at < to) {
        const Queued& q = queue_[qHead_++];
        const uint32_t rel = q.at - pos_;
        switch (q.type) {
        case qNoteOn: e.noteOn(rel, q.a, q.b, q.track, int(q.value)); break;  // value: MPE channel
        case qNoteOff: e.noteOff(rel, q.a, q.track, int(q.value)); break;
        case qBend: e.pitchBend(rel, q.value, q.track); break;
        case qWheel: e.modWheel(rel, q.value, q.track); break;
        case qPressure: e.channelPressure(rel, q.value, q.track); break;
        case qNotePressure: e.notePressure(rel, q.a, q.value, q.track); break;
        case qMpeBend: e.mpeBend(rel, q.a, q.value); break;
        case qMpePressure: e.mpePressure(rel, q.a, q.value); break;
        case qMpeSlide: e.mpeSlide(rel, q.a, q.value); break;
        case qAllOff: e.allNotesOff(rel); break;
        case qManOff: e.releaseManual(rel); break;
        case qClock: e.midiClock(rel); break;
        case qStart: e.midiStart(rel); break;
        case qContinue: e.midiContinue(rel); break;
        case qStop: e.midiStop(rel); break;
        case qSongPos: e.midiSongPosition(rel, int(q.value)); break;
        case qSeqPlay: e.seqPlay(rel, int(q.value), q.a != 0, q.b); break;  // b: bars of count-in // a: from where the Song stopped // the step in value: a holds 8 bits only
        case qSeqStop: e.seqStop(rel); break;
        case qSeqPause: e.seqPause(rel, q.a != 0); break;
        case qListenTable: e.listenTable(rel, q.track, q.a); break;
        case qSamplePreview: {
            const auto packed = uint64_t(q.value);
            e.samplePreview(rel, (q.b & 1) != 0, q.a, uint32_t(packed & 0xffffff), uint32_t(packed >> 24),
                            (q.b & 2) != 0, (q.b & 4) != 0, (q.b & 8) != 0);
            break;
        }
        case qSeqSelect: e.seqSelectPattern(rel, q.a); break;
        case qSeqPreview: e.seqPreview(rel, q.track, q.a, q.value, q.b); break;
        case qSeqSongJump: e.seqSongJump(rel, int(q.value)); break;
        case qSeqPlayFrom: e.seqPlayFrom(rel, int(q.value)); break;
        case qDrumPreview: e.drumPreview(rel, q.a); break;
        case qDigiPreview: q.value > 0 ? e.digidrumStopPreview(rel) : e.digidrumPreview(rel, q.a, q.b != 0); break;
        case qDmaPreview:  // b: the note + 1 (0: the rate), track 1: the Microwire's tone
            q.value > 0 ? e.dmaStopPreview(rel) : e.dmaPreview(rel, q.a, q.b - 1, q.track == 1);
            break;
        case qProgram: e.programChange(rel, q.a, q.track); break;
        case qPadOn: e.drumPad(rel, q.a, q.b, q.track); break;
        case qPadOff: e.drumPadOff(rel, q.a); break;
        case qKeysOff: e.releaseKeys(rel); break;
        case qSeqLoopSteps: e.seqLoopSteps(rel, q.a <= q.b ? q.a : -1, q.b); break;
        case qSeqLocate: {
            const int64_t v = int64_t(q.value);
            e.seqLocate(rel, int(v >> 24), int(v & 0xffffff), q.a);
            break;
        }
        case qSession:
            q.value == 1 ? e.sessionOff(rel) : e.sessionLaunch(rel, q.track, q.b ? -1 : q.a, q.value == 2);
            break;
        case qYmPlay: e.releaseForPlayer(rel); break;
        default: break;
        }
    }
    const uint32_t n = to - pos_;
    // Host sync: host position at the start of this segment of the block (pos_ samples later: pos_ / rate seconds,
    // × bpm / 60 quarter notes).
    Engine::HostTransport t = host_;
    if (t.playing) t.ppq += double(pos_) * std::max(1.0, t.bpm) / 60.0 / double(setup_.sampleRate);
    e.setHostTransport(t);
    e.setFocusScope(focusScope_.load(std::memory_order_relaxed));
    e.render(offsetOutputs(out, pos_), n);
    if (action_ != Action::None) fadeLeft_ -= std::min(fadeLeft_, n);
    pos_ = to;
}

void Driver::finishDueActions(const ParamValues& values, const Outputs& out, uint32_t at) noexcept {
    // Finishes the fades that end at `at` at the latest (before queueing an event placed at `at`).
    while (action_ != Action::None && pos_ + fadeLeft_ <= at) {
        renderTo(out, pos_ + fadeLeft_);
        finishAction(values);
    }
}

// Renders the block up to sample `to`, ending on the way the fades that finish before it.
void Driver::advance(const ParamValues& values, const Outputs& out, uint32_t to) noexcept {
    finishDueActions(values, out, to);
    renderTo(out, to);
}

// A parameter changed by a MIDI CC: clamped to its range, stored in `values` and reported to the host if it changed.
void Driver::setParam(ParamValues& values, int index, float v, ParamListener* listener) noexcept {
    v = clampToSpec(paramSpec(index), v);
    if (values[size_t(index)] == v) return;
    values[size_t(index)] = v;
    if (listener) listener->parameterChangedByMidi(index, v);
}

// The track of a pitch bend or modulation wheel (Indus, 26/11/2026 06:18): the channel's with routing by
// channel; in Omni, the focused track's only, as its notes (they bent every track); in Layer, every track.
static int wheelTrack(const ParamValues& values, int track) noexcept {
    if (track >= 0) return track;
    if (midiRouting(values) == MidiRouting::Layer) return -1;
    return std::clamp(intValue(values, Global::FocusTrack), 1, kTracks) - 1;
}

// Omni: a wheel or a bend held follows the focus to the track now focused, the one left back at rest (review
// of 26/11/2026, it stayed bent until the next move of the wheel).
void Driver::followWheels(const ParamValues& values) noexcept {
    if (midiRouting(values) != MidiRouting::Omni || mpeOn(values)) return;
    const int to = wheelTrack(values, -1);
    if (to < 0) return;
    // No wheel or bend held on another track (optimisation review 27/11/2026, OA17): the 64 tracks unread.
    if (!(wheelsHeld_ & ~(uint64_t(1) << to))) return;
    double w = 0, b = 0;
    bool moved = false;
    for (int t = 0; t < kTracks; ++t)
        if (t != to && (wheel_[size_t(t)] != 0 || bend_[size_t(t)] != 0)) {
            if (wheel_[size_t(t)] != 0) w = wheel_[size_t(t)], queue(0, qWheel, t, 0, 0, 0);
            if (bend_[size_t(t)] != 0) b = bend_[size_t(t)], queue(0, qBend, t, 0, 0, 0);
            wheel_[size_t(t)] = bend_[size_t(t)] = 0;
            moved = true;
        }
    // The others are all at rest now; the track followed holds what they held (review 27/11/2026, R3).
    wheelsHeld_ = (wheelsHeld_ & uint64_t(1) << to) | (moved ? uint64_t(1) << to : 0);
    if (!moved) return;
    if (w != 0 && wheel_[size_t(to)] == 0) {
        queue(0, qWheel, to, 0, 0, w);
        wheel_[size_t(to)] = w;
    }
    if (b != 0 && bend_[size_t(to)] == 0) {
        queue(0, qBend, to, 0, 0, b);
        bend_[size_t(to)] = b;
    }
}

// A host CC: controllers that act on the engine are queued; those of the prototype change a parameter at
// sample `at` (render cut there). True when a parameter changed.
bool Driver::controlChange(ParamValues& values, int cc, int v, int channel, uint32_t at, const Outputs& out,
                           ParamListener* listener) noexcept {
    const bool perChannel = midiRouting(values) == MidiRouting::PerChannel && !mpeOn(values);
    const int track = perChannel ? channel : -1;
    switch (cc) {
    case 1: {  // mod wheel: vibrato or the Wheel target
        const double amount = double(v) / 127.0;
        const int track = wheelTrack(values, perChannel ? channel : -1);
        // Omni: a track the focus left goes back to rest.
        if (!perChannel && track >= 0)
            for (int t = 0; t < kTracks; ++t)
                if (t != track && wheel_[size_t(t)] != 0) {
                    queue(at, qWheel, t, 0, 0, 0);
                    wheel_[size_t(t)] = 0;
                }
        queue(at, qWheel, track, 0, 0, amount);
        for (int t = 0; t < kTracks; ++t)
            if (track < 0 || t == track) wheel_[size_t(t)] = amount;
        wheelsHeld_ |= track < 0 ? ~uint64_t(0) : uint64_t(1) << track;
        return false;
    }
    case 120:
    case 123: queue(at, qAllOff, -1, 0, 0, 0); return false;
    case 82: queue(at, v >= 64 ? qSeqPlay : qSeqStop, -1, 0, 0, 0.0); return false;  // sequencer Play / Stop
    case 121:
        queue(at, qBend, track, 0, 0, 0);
        queue(at, qWheel, track, 0, 0, 0);
        queue(at, qPressure, track, 0, 0, 0);
        for (int t = 0; t < kTracks; ++t)
            if (track < 0 || t == track) bend_[size_t(t)] = wheel_[size_t(t)] = press_[size_t(t)] = 0;
        return false;
    default: break;
    }

    // Controllers of the prototype (onCC): parameters of the focused track, or of the channel's track. The same
    // arithmetic as onCC: most values 0-127 span the slider's range (v / 127 × span, Math.round), switches are on
    // from 64, the shape takes v / 8 and the focused track v / 8 over 16 tracks, v / 4 over the 32 of 32 ch.
    const int t = perChannel ? channel : std::clamp(intValue(values, Global::FocusTrack), 1, kTracks) - 1;
    int index = -1;
    float nv = 0;
    switch (cc) {
    case 70: index = paramIndex(t, Track::Tone), nv = v >= 64 ? 1.0f : 0.0f; break;
    case 71: index = paramIndex(t, Track::Noise), nv = v >= 64 ? 1.0f : 0.0f; break;
    case 72: index = paramIndex(t, Track::NoisePeriod), nv = float(1 + jsRound(double(v) / 127.0 * 30.0)); break;
    case 73: index = paramIndex(t, Track::VolMode), nv = v >= 64 ? 1.0f : 0.0f; break;
    case 74: index = paramIndex(t, Track::EnvPeriod), nv = float(envPeriodFromCc(v)); break;
    case 75: index = paramIndex(t, Track::EnvShape), nv = float(std::min(15, v >> 3)); break;
    case 76: {
        const Generator g = Generator(std::min(4, v / 26));  // CC 76 of the prototype: the five original types
        if (!generatorAllowed(voiceMode(values), steMachine(values), t, g)) return false;  // fixed role
        index = paramIndex(t, Track::Generator);
        nv = float(int(g));
        break;
    }
    case 77: index = paramIndex(t, Track::SidRatio), nv = float(25 + jsRound(double(v) / 127.0 * 775.0)) / 100.0f; break;
    case 78: index = paramIndex(t, Track::SidVmin), nv = float(jsRound(double(v) / 127.0 * 15.0)); break;
    case 80: index = paramIndex(t, Track::ArpOn), nv = v >= 64 ? 1.0f : 0.0f; break;
    case 81: index = paramIndex(t, Track::ArpRate), nv = float(4 + jsRound(double(v) / 127.0 * 196.0)); break;
    case 83: index = paramIndex(Global::FreeTempo), nv = float(60 + jsRound(double(v) / 127.0 * 180.0)); break;
    case 84:
        index = paramIndex(Global::FocusTrack);
        // The 16 tracks of the prototype (value / 8); in 32, 48 and 64 ch, value × tracks / 128.
        nv = float(v * (studioMode(voiceMode(values)) ? studioTracks(voiceMode(values)) : 16) / 128 + 1);
        break;
    case 7: index = paramIndex(Global::Output), nv = float(jsRound(double(v) / 127.0 * 100.0)); break;
    default: return false;  // the others are not assigned
    }

    // The change takes effect at this sample: render up to there, then the setting.
    advance(values, out, at);
    setParam(values, index, nv, listener);
    if (cc == 76 && Generator(int(nv)) == Generator::SyncBuzzer &&
        value(values, t, Track::EnvPeriod) > float(100 * 32))
        // setEffect of the prototype: the Sync Buzzer wants a fast envelope (EP > 100 → 1, i.e. 32 on the chip).
        setParam(values, paramIndex(t, Track::EnvPeriod), 32.0f, listener);
    sync(values);
    return true;
}

// Sorts one event of the block, placed at sample `at`: interface commands, then real-time and system messages, then
// channel messages, routed to the channel's track (per-channel routing) or left to the engine (track -1).
void Driver::midi(ParamValues& values, const MidiEvent& e, uint32_t at, const Outputs& out,
                  ParamListener* listener) noexcept {
    switch (e.command) {  // interface commands
    case UiCommand::None: break;
    // Made a MIDI event by the processor before the block: one reaching here unconverted has no bytes and is
    // dropped below (review of 17/12/2026).
    case UiCommand::ControllerMidi: break;
    case UiCommand::SeqPlay:  // data[2] bit 0: from the Song entry data[0] | data[1] << 8; bit 1: from
                              // where the Song stopped; bits 2-3: bars of count-in
        queue(at, e.data[2] & 1 ? qSeqPlayFrom : qSeqPlay, -1, e.data[2] >> 1 & 1, e.data[2] >> 2 & 3,
              double(e.data[0] | e.data[1] << 8));
        return;
    case UiCommand::SeqStop: queue(at, qSeqStop, -1, 0, 0, 0); return;
    case UiCommand::SeqPause: queue(at, qSeqPause, -1, e.data[0] != 0, 0, 0); return;
    case UiCommand::ListenTable: queue(at, qListenTable, std::min<int>(e.data[0], kTracks - 1), e.data[1], 0, 0); return;
    case UiCommand::SeqSelect: queue(at, qSeqSelect, -1, e.data[0], 0, 0); return;
    case UiCommand::SeqPreview:
        // The instrument named just before by PreviewIns, for this preview only.
        queue(at, qSeqPreview, std::min<int>(e.data[0], kTracks - 1), e.data[1] & 0x7f, previewIns_,
              double(e.data[2] & 0x7f) / 127.0);
        previewIns_ = 0;
        return;
    case UiCommand::PreviewIns: previewIns_ = std::min(e.data[0] | e.data[1] << 8, ymengine::kAuditionIns); return;
    case UiCommand::PreviewFrom: previewFrom_ = e.data[0] | e.data[1] << 8 | e.data[2] << 16; return;
    case UiCommand::PreviewTo: previewTo_ = e.data[0] | e.data[1] << 8 | e.data[2] << 16; return;
    case UiCommand::SamplePreview:
        queue(at, qSamplePreview, -1, e.data[0], e.data[1] & 15,
              double(uint64_t(previewFrom_) | uint64_t(previewTo_) << 24));
        previewFrom_ = previewTo_ = 0;
        return;
    case UiCommand::LocateStep: locateStep_ = e.data[0] | e.data[1] << 8 | e.data[2] << 16; return;
    case UiCommand::SeqLocate:  // 64 bits: entry << 24 | step exact in a double
        // data[2]: the pass of a jump's section.
        queue(at, qSeqLocate, -1, e.data[2], 0, double(int64_t(e.data[0] | e.data[1] << 8) << 24 | int64_t(locateStep_)));
        locateStep_ = 0;
        return;
    case UiCommand::SeqSongJump: queue(at, qSeqSongJump, -1, 0, 0, double(e.data[0] | e.data[1] << 8)); return;
    case UiCommand::DrumPreview: queue(at, qDrumPreview, -1, std::min<int>(e.data[0], kDrumSlots - 1), 0, 0); return;
    case UiCommand::DmaPreview:
        // data[1] bit 0: stop, bit 1: the Microwire's tone; data[2]: the note + 1, 0 at the rate
        queue(at, qDmaPreview, (e.data[1] & 2) ? 1 : -1, std::min<int>(e.data[0], kDmaSlotsMax - 1), e.data[2],
              (e.data[1] & 1) ? 1 : 0);
        return;
    case UiCommand::DigiPreview:
        // c 1: the 8-bit source
        queue(at, qDigiPreview, -1, std::min<int>(e.data[0], kDigidrumSlotsMax - 1), e.data[2] ? 1 : 0,
              e.data[1] ? 1 : 0);
        return;
    case UiCommand::KeysOff:
        keyPads_.fill(0);
        queue(at, qKeysOff, -1, 0, 0, 0);
        return;
    case UiCommand::SeqLoopSteps: queue(at, qSeqLoopSteps, -1, e.data[0], e.data[1], 0); return;
    case UiCommand::DrumPad: {  // a grid's pad: through the Velocity curve, as a pad of the Drum pads channel
        const int pad = std::min<int>(e.data[0], ymengine::kDrumPads - 1);
        if (e.data[1] == 0) queue(at, qPadOff, -1, pad, 0, 0);
        else if (action_ == Action::None && !playerShown())
            queue(at, qPadOn, -1, pad, curvedVelocity(values, e.data[1] & 0x7f), 0);
        return;
    }
    case UiCommand::Session: {  // bit 7 of the third byte: launched with Alt
        const int p = (e.data[1] | (e.data[2] & 0x7f) << 8) - 1;
        queue(at, qSession, e.data[0] >= kTracks ? -1 : e.data[0], std::clamp(p, 0, kSeqPatterns - 1), p < 0 ? 1 : 0,
              e.data[0] == 254 ? 1 : (e.data[2] & 0x80) ? 2 : 0);
        return;
    }
    }
    if (e.size == 0) return;
    const uint8_t st = e.data[0];
    if (st >= 0xf8) {  // real time: clock, Start, Continue, Stop
        if (st == 0xf8) queue(at, qClock, -1, 0, 0, 0);
        else if (st == 0xfa) queue(at, qStart, -1, 0, 0, 0);
        else if (st == 0xfb) queue(at, qContinue, -1, 0, 0, 0);
        else if (st == 0xfc) queue(at, qStop, -1, 0, 0, 0);
        return;
    }
    if (st == 0xf2) {  // Song Position Pointer: sixteenth notes since the start
        if (e.size >= 3) queue(at, qSongPos, -1, 0, 0, double((e.data[2] & 0x7f) << 7 | (e.data[1] & 0x7f)));
        return;
    }
    if (st < 0x80 || st >= 0xf0) return;
    const int ch = st & 0x0f;
    const int d1 = e.size > 1 ? e.data[1] & 0x7f : 0;
    const int d2 = e.size > 2 ? e.data[2] & 0x7f : 0;
    // The Player view: the keys play nothing, the main window's sound not being shown (Indus, 27/12/2026);
    // their releases still end the notes held when the view came.
    if ((st & 0xf0) == 0x90 && d2 > 0 && playerShown()) return;
    // Velocity of a controller's note-on and its pressure through their curves; the on-screen keyboard plays
    // as it is.
    const int vel = e.screen ? d2 : curvedVelocity(values, d2);
    auto pressure = [&values](int raw) { return double(curvedPressure(values, raw)) / 127.0; };
    // MPE: channels 2 to 16 (members) play a note each, with its own bend, pressure and CC74; channel 1 (the
    // master) and the other messages act on all the notes. The notes go where the keyboard plays (focused track or
    // Layer), per channel routing aside.
    const bool mpe = !e.screen && mpeOn(values);
    const int member = mpe ? ch : 0;
    const int track = !e.screen && !mpe && midiRouting(values) == MidiRouting::PerChannel ? ch : -1;
    // Drum pads: the notes of their channel play the Chipdrum sounds and the Digidrum samples, those outside
    // the pads nothing; the pressure of the pads is left out (it would move the vibrato of the melodic tracks).
    if (!e.screen && drumPadChannel(values) == ch + 1) {
        const int pad = drumPadOf(values, ch, d1);
        switch (st & 0xf0) {
        case 0x90:
        case 0x80:
            if (e.size < 3 || pad < 0) return;
            if ((st & 0xf0) == 0x80 || d2 == 0) queue(at, qPadOff, -1, pad, 0, 0);
            else if (action_ == Action::None) queue(at, qPadOn, -1, pad, vel, 0);
            return;
        case 0xa0:
        case 0xd0: return;
        default: break;
        }
    }
    // Drum keys: the keys 36 to 51 (C2 to D#3) that reach a drum track (the channel's track with routing by
    // channel, the focused track otherwise) play the drum pads, as on the Drum pads channel: pads sending on the
    // keyboard's channel, or a host that sends every note on channel 1, play the kit. The release follows the key,
    // even when the focused track has changed in between.
    if (!e.screen && e.size >= 3 && ((st & 0xf0) == 0x90 || (st & 0xf0) == 0x80)) {
        const int pad = d1 - kDrumPadFirstNote;
        if (pad >= 0 && pad < ymengine::kDrumPads) {
            const uint16_t bit = uint16_t(1u << pad);
            uint16_t& keys = keyPads_[size_t(ch)];
            if ((st & 0xf0) == 0x90 && d2 > 0) {
                const int to = track >= 0 ? track : std::clamp(intValue(values, Global::FocusTrack), 1, kTracks) - 1;
                const ymengine::Generator g = effectiveGenerator(values, to);
                if (g == ymengine::Generator::Chipdrum || g == ymengine::Generator::Digidrum) {
                    keys |= bit;
                    if (action_ == Action::None) queue(at, qPadOn, track, pad, vel, 0);
                    return;
                }
                keys &= uint16_t(~bit);
            } else if (keys & bit) {
                keys &= uint16_t(~bit);
                queue(at, qPadOff, track, pad, 0, 0);
                return;
            }
        }
    }
    if (e.screen && (st & 0xf0) == 0xb0) {
        if (d1 == 120) queue(at, qManOff, -1, 0, 0, 0);
        else if (d1 == 123) queue(at, qAllOff, -1, 0, 0, 0);
        return;
    }
    switch (st & 0xf0) {
    case 0x90:
        if (e.size < 3) return;
        if (d2 == 0) {
            queue(at, qNoteOff, track, d1, 0, member);
        } else if (action_ == Action::None) {  // during a transition fade, the notes are ignored
            queue(at, qNoteOn, track, d1, vel, member);
        }
        return;
    case 0x80:
        if (e.size < 3) return;
        queue(at, qNoteOff, track, d1, 0, member);
        return;
    case 0xe0: {
        // Pitch bend: 14 bits (LSB first) centred on 8192, ± Bend Range semitones; kept for a new engine. That of an
        // MPE member, ± MPE Bend Range, bends its notes.
        if (e.size < 3) return;
        const double bent = double((d2 << 7 | d1) - 8192) / 8192.0;
        if (member) {
            queue(at, qMpeBend, -1, member, 0, bent * double(value(values, Global::MpeBendRange)));
            return;
        }
        const double semis = bent * double(value(values, Global::BendRange));
        const int to = wheelTrack(values, track);
        if (track < 0 && to >= 0)  // Omni: a track the focus left goes back to rest
            for (int t = 0; t < kTracks; ++t)
                if (t != to && bend_[size_t(t)] != 0) {
                    queue(at, qBend, t, 0, 0, 0);
                    bend_[size_t(t)] = 0;
                }
        queue(at, qBend, to, 0, 0, semis);
        for (int t = 0; t < kTracks; ++t)
            if (to < 0 || t == to) bend_[size_t(t)] = semis;
        wheelsHeld_ |= to < 0 ? ~uint64_t(0) : uint64_t(1) << to;
        return;
    }
    case 0xb0:
        if (e.size < 3) return;
        if (member && d1 == 74) {  // slide of the notes of a member
            queue(at, qMpeSlide, -1, member, 0, double(d2) / 127.0);
            return;
        }
        if (member && d1 == 121) {  // Reset All Controllers of a member: its bend, pressure and slide
            queue(at, qMpeBend, -1, member, 0, 0);
            queue(at, qMpePressure, -1, member, 0, 0);
            queue(at, qMpeSlide, -1, member, 0, 0.5);
            return;
        }
        controlChange(values, d1, d2, ch, at, out, listener);
        return;
    case 0xd0: {
        // Channel pressure: that of the tracks, kept for a new engine; that of an MPE member, of its notes.
        if (e.size < 2) return;
        const double amount = pressure(d1);
        if (member) {
            queue(at, qMpePressure, -1, member, 0, amount);
            return;
        }
        queue(at, qPressure, track, 0, 0, amount);
        for (int t = 0; t < kTracks; ++t)
            if (track < 0 || t == track) press_[size_t(t)] = amount;
        return;
    }
    case 0xa0:  // polyphonic pressure: of one note (an MPE member has its channel pressure)
        if (e.size < 3 || member) return;
        queue(at, qNotePressure, track, d1, 0, pressure(d2));
        return;
    case 0xc0: {
        // Program Change n: instrument n (1 to 127, the reach of a MIDI byte; those above, up to 255,
        // through the Instruments window and the INS row) on the channel's track (per-channel routing), the
        // focused track (Omni) or all tracks (Layer, which plays them together); 0 gives the track its own sound back.
        // The on-screen keyboard does not send any.
        if (e.size < 2) return;
        // Session view, with its option: the scene of pattern n (1 = A1) on every track, 0 the arrangement
        // again (as 0 gives a track its own sound back).
        if (snapshot_ && snapshot_->seq.sessionProgram) {
            if (d1 == 0) queue(at, qSession, -1, 0, 0, 1);
            else queue(at, qSession, -1, std::min(d1 - 1, kSeqPatterns - 1), 0, 0);
            return;
        }
        if (d1 > kInstruments) return;
        const int to = track >= 0                                      ? track
                       : midiRouting(values) == MidiRouting::Layer ? -1
                                                                   : std::clamp(intValue(values, Global::FocusTrack), 1, kTracks) - 1;
        queue(at, qProgram, to, d1, 0, 0);
        for (int t = 0; t < kTracks; ++t)
            if (to < 0 || t == to) program_[size_t(t)] = uint8_t(d1);
        return;
    }
    default: return;
    }
}

// ------------------------------------------------------------------------------------------------- YM Player

// Message thread: posts a playback of the current tune (an empty slot without a tune). `continues`: the same playback
// on a new chip (output settings changed), which takeYm() resumes where the old one is; otherwise a new playback
// from the start, with a new serial.
void Driver::postYm(bool continues, uint32_t fade, bool keepFade) {
    ymSync();     // a switch to the title queued taken first
    ymUnqueue();  // which another post makes stale
    auto slot = std::make_unique<YmSlot>();
    slot->serial = continues ? ymSerial_ : ++ymSerial_;
    slot->continues = continues;
    slot->fade = fade;
    slot->keepFade = keepFade;
    // A new playback starts at frame 0; a continued one where the current one is.
    ymTarget_ = continues ? ymFramesPlayed() : 0;
    // A slot not taken yet is replaced by this one (Mailbox::post): a continued playback takes over what it asked for
    // (a new start, a seek, a cross-fade), so that a Speed or a chip changed right after a load or a seek does not
    // resume the playback before it.
    if (continues && ymBox_.hasPending()) {
        slot->continues = ymLastPost_.continues;
        slot->seek = ymLastPost_.seek;
        slot->fade = ymLastPost_.fade;
        slot->keepFade = ymLastPost_.keepFade;
    }
    ymLastPost_ = {slot->continues, slot->seek, slot->fade, slot->keepFade};
    slot->post = ++ymPosted_;
    if (ymTune_) {
        if (!continues) ymStream_ = nullptr;  // SNDH: new capture, from the init of the subsong
        slot->playback = std::make_unique<YmPlayback>(ymTune_, ymSubsong_, ymRender_, ymStream_, ymInnerSpeed(), ymVblMilli());
        ymStream_ = slot->playback->stream();
        ymKey_ = ymRenderKey_;
        ymRate_ = setup_.sampleRate;
    } else {
        ymStream_ = nullptr;
        if (ymProject_) slot->project = projectRender();
    }
    ymBox_.collect();
    ymBox_.post(std::move(slot));
}

std::unique_ptr<OfflineRender> Driver::projectRender() const {
    const PlayerProject& p = *ymProject_;
    const auto source = p.song ? OfflineRender::Source::Song : OfflineRender::Source::Pattern;
    // Without its own Soft Clip: the host applies it after its Output (review; ymSoftClips).
    if (!ymPlayerApp_) {
        auto r = std::make_unique<OfflineRender>(source, setup_.sampleRate, p.values, p.extras);
        r->setSoftClip(false);
        return r;
    }
    // The STYM2149 Player: Timer MFP, Quantize to VBL On.
    // The copy of the state on the heap: it weighs over 200 KB, too much for a 1 MB stack (MSVC).
    ParamValues values = p.values;
    const auto extras = std::make_unique<NonParamState>(p.extras);
    values[size_t(paramIndex(Global::Timer))] = 0;
    extras->global.quantizeVbl = true;
    auto r = std::make_unique<OfflineRender>(source, setup_.sampleRate, values, *extras);
    r->setSoftClip(false);
    return r;
}

// Audio thread: the project played by the YM Player asks for the Soft Clip (16 to 64 ch, its Soft clip on), which
// the host applies after its Output (review); a tune never.
bool Driver::ymSoftClips() const noexcept {
    const OfflineRender* r = ymSlot_ ? ymSlot_->project.get() : nullptr;
    return r && r->softClips();
}

uint32_t Driver::takeFade() noexcept {
    // A cross-fade asked for: from the playback heard only.
    const bool heard = ymOn_.load(std::memory_order_acquire) && (ymTune_ || ymProject_);
    const uint32_t fade = heard ? uint32_t(std::lround(ymNextFade_ * setup_.sampleRate)) : 0;
    ymNextFade_ = 0;
    return fade;
}

// Message thread: the next title, built now, to play at the end of the tune heard without a gap (No fade,
// without Loop); dropped by any other post (a load, a seek, a new speed: the view queues it again).
void Driver::ymQueue(std::shared_ptr<const YmTune> tune, int subsong) {
    ymSync();
    ymUnqueue();
    if (!tune || !ymTune_) return;
    auto slot = std::make_unique<YmSlot>();
    slot->serial = ymSerial_ + 1;
    slot->post = ymPosted_ + 1;
    slot->playback = std::make_unique<YmPlayback>(tune, subsong, ymRender_, nullptr, ymInnerSpeed(), ymVblMilli());
    ymQueuedStream_ = slot->playback->stream();
    ymQueuedTune_ = std::move(tune);
    ymQueuedSub_ = subsong;
    ymNextBox_.post(std::move(slot));
}

void Driver::ymUnqueue() noexcept {
    YmSlot* s = ymNextBox_.take();
    if (!s && ymQueuedTune_) {
        // Taken by the audio thread since the last ymSync (review of 24/12/2026, B4): it plays, so it is the tune
        // loaded; its switch counted as seen, whether the audio thread has counted it yet or not.
        adoptQueued();
        ++ymSwitchesSeen_;
        return;
    }
    delete s;  // not taken: the audio thread has not switched to it
    ymQueuedTune_ = nullptr;
    ymQueuedStream_ = nullptr;
}

// Message thread: the audio thread switched to the title queued: it becomes the tune loaded, at its start.
bool Driver::ymSync() {
    const uint32_t n = ymSwitches_.load(std::memory_order_acquire);
    if (n == ymSwitchesSeen_) return false;
    ymSwitchesSeen_ = n;
    if (!ymQueuedTune_) return false;
    adoptQueued();
    return true;
}

void Driver::adoptQueued() noexcept {
    ymProject_ = nullptr;
    ymTune_ = std::move(ymQueuedTune_);
    ymSubsong_ = ymQueuedSub_;
    ymStream_ = std::move(ymQueuedStream_);
    ymSerial_ = ymSerial_ + 1;
    ++ymPosted_;
    ymLastPost_ = {};
    ymTarget_ = 0;
    ymKey_ = ymRenderKey_;
    ymRate_ = setup_.sampleRate;
}

void Driver::ymLoad(std::shared_ptr<const YmTune> tune) {
    ymSync();
    ymUnqueue();
    const uint32_t fade = takeFade();
    ymOn_.store(false, std::memory_order_release);
    ymFailed_.store(false, std::memory_order_relaxed);
    ymEnded_.store(false, std::memory_order_relaxed);
    ymProject_ = nullptr;
    ymTune_ = std::move(tune);
    ymSubsong_ = ymTune_ ? ymTune_->defaultSubsong() : 1;
    resetYmSpeed();
    postYm(false, fade);
}

void Driver::ymLoadProject(std::shared_ptr<const PlayerProject> project) {
    ymSync();
    ymUnqueue();
    const uint32_t fade = takeFade();
    ymOn_.store(false, std::memory_order_release);
    ymFailed_.store(false, std::memory_order_relaxed);
    ymEnded_.store(false, std::memory_order_relaxed);
    ymTune_ = nullptr;
    ymProject_ = std::move(project);
    ymSubsong_ = 1;
    resetYmSpeed();
    postYm(false, fade);
}

// The resamplers of a speed: pass band and stop band under the lower of the two Nyquists; the ratio
// speed / 10000 gives at most 10000 phases (1250 for 119.92 %; 100 for a whole percent).
void Driver::prepareCustomSpeed(YmCustomSpeed& c, uint32_t rate) {
    const uint64_t pct = uint64_t(std::clamp(c.centi, kYmSpeedMin * 100, kYmSpeedMax * 100));
    const double low = double(rate) * double(std::min<uint64_t>(pct, 10000)) / 10000.0;
    ymcore::SincResampler::Design d;
    d.passHz = 0.42 * low;
    d.stopHz = 0.5 * low;
    d.attenDb = 90;
    c.l.prepare(uint64_t(rate) * pct, 10000, rate, d);
    c.r.prepareLike(c.l);
}

void Driver::ymSpeedCenti(int centi, bool follows) {
    // Any speed of the range (Custom; the VBL speeds); one outside kYmSpeeds gets its resamplers for
    // Pitch Follows, prepared here and handed to the audio thread.
    centi = std::clamp(centi, kYmSpeedMin * 100, kYmSpeedMax * 100);
    if (centi == ymSpeedC_ && follows == ymFollows_) return;
    ymCustomBox_.collect();
    const bool listed = centi % 100 == 0 && std::find(kYmSpeeds.begin(), kYmSpeeds.end(), centi / 100) != kYmSpeeds.end();
    if (centi != 10000 && !listed && centi != ymCustomC_) {
        auto c = std::make_unique<YmCustomSpeed>();
        c->centi = centi;
        prepareCustomSpeed(*c, setup_.sampleRate);
        ymCustomBox_.post(std::move(c));
        ymCustomC_ = centi;
    }
    const uint32_t before = ymInnerSpeed();
    ymSpeedC_ = centi;
    ymFollows_ = follows;
    ymSpeedNow_.store(centi, std::memory_order_relaxed);
    ymFollowsNow_.store(follows, std::memory_order_relaxed);
    // A tune: the same playback at the new speed of its frames or of its play (a project reads it at each block).
    if (ymTune_ && ymInnerSpeed() != before) postYm(true);
}

void Driver::ymVbl(int preset) {
    preset = std::clamp(preset, -1, 2);
    if (preset == ymVblPreset_) return;
    ymVblPreset_ = preset;
    ymVblNow_.store(preset, std::memory_order_relaxed);
    if (ymTune_) postYm(true);  // the same playback at the new VBL (a project reads it at each block)
}

// A tune or project loaded, a subsong chosen: 100 %; Pitch stays as it is set.
void Driver::resetYmSpeed() noexcept {
    ymSpeedC_ = 10000;
    ymSpeedNow_.store(10000, std::memory_order_relaxed);
}

void Driver::ymPlay(bool on) {
    if (!ymTune_ && !ymProject_) return;
    // A project played to its end starts again from the beginning.
    if (on && ymEnded_.exchange(false, std::memory_order_acq_rel)) postYm(false);
    if (on) ymPlaySerial_.fetch_add(1, std::memory_order_acq_rel);
    if (!on) ymFadeReset_.store(true, std::memory_order_release);  // a fade out stopped: full again
    ymOn_.store(on, std::memory_order_release);
}

void Driver::ymRewind() {
    if (!ymTune_ && !ymProject_) return;
    ymFailed_.store(false, std::memory_order_relaxed);
    ymEnded_.store(false, std::memory_order_relaxed);
    // a fade in asked for (Begin at the end of a fade out) is taken by the new start instead.
    if (ymFadeInReq_.load(std::memory_order_acquire) == 0) ymFadeReset_.store(true, std::memory_order_release);
    // With the playlist's cross-fade: the start over the playback heard.
    postYm(false, takeFade());
    ymPlay(true);
}

void Driver::ymSubsong(int subsong) {
    ymSync();
    ymUnqueue();
    if (!ymTune_) return;
    ymSubsong_ = std::clamp(subsong, 1, ymTune_->subsongs());
    ymFailed_.store(false, std::memory_order_relaxed);
    resetYmSpeed();
    // The playlist loads a file with a cross-fade, then picks its subsong: that start keeps the cross-fade,
    // the one of the load not taken yet, or the one going on. It used to cut it, depending on whether the audio thread
    // had taken the load first: the cross-fade worked now and then.
    postYm(false, ymBox_.hasPending() ? ymLastPost_.fade : 0, true);
}

void Driver::ymSeek(uint64_t frame) {
    if (!ymTune_) return;
    const uint64_t now = ymFramesPlayed();
    const uint32_t pass = ymTune_->frames(ymSubsong_);
    if (!ymLoop_.load(std::memory_order_relaxed) && pass > 0) frame = std::min<uint64_t>(frame, pass);
    auto slot = std::make_unique<YmSlot>();
    slot->serial = ymSerial_;  // the same playback for the window
    // SNDH forward: the routine running goes on, skipping ahead; otherwise a new player (YM) or a new routine from the
    // init (SNDH backward).
    slot->continues = ymTune_->sndh != nullptr && frame > now && ymStream_ != nullptr;
    if (!slot->continues) ymStream_ = nullptr;
    slot->playback = std::make_unique<YmPlayback>(ymTune_, ymSubsong_, ymRender_, ymStream_, ymInnerSpeed(), ymVblMilli());
    ymStream_ = slot->playback->stream();
    ymKey_ = ymRenderKey_;
    ymRate_ = setup_.sampleRate;
    slot->seek = int64_t(frame);
    ymLastPost_ = {slot->continues, slot->seek, slot->fade, slot->keepFade};
    slot->post = ++ymPosted_;
    ymTarget_ = frame;
    ymFadeReset_.store(true, std::memory_order_release);
    ymFailed_.store(false, std::memory_order_relaxed);
    ymEnded_.store(false, std::memory_order_relaxed);
    ymBox_.collect();
    ymBox_.post(std::move(slot));
}

void Driver::ymLocate(uint32_t frame, int entry, int step, int pass) {
    if (!ymProject_) return;
    ymLocateBase_.store(frame, std::memory_order_relaxed);
    ymLocate_.store(uint64_t(1) << 63 | uint64_t(std::clamp(pass, 0, 255)) << 48 |
                        uint64_t(std::clamp(entry, 0, 65535)) << 24 | uint64_t(std::clamp(step, 0, 0xffffff)),
                    std::memory_order_release);
    ymFadeReset_.store(true, std::memory_order_release);
    ymPlay(true);
}

uint64_t Driver::ymFramesPlayed() const noexcept {
    return ymReached_.load(std::memory_order_acquire) != ymPosted_ ? ymTarget_
                                                                   : ymFrames_.load(std::memory_order_relaxed);
}

void Driver::ymSkip(int d, std::span<const uint32_t> starts) {
    if (d == 0) return;
    if (ymTune_) {
        // A tune: d × 5 seconds, from its start at the earliest.
        const int64_t step = int64_t(d) * kYmSkipSeconds * std::max(ymTune_->frameRate(ymSubsong_), 1);
        ymSeek(uint64_t(std::max<int64_t>(0, int64_t(ymFramesPlayed()) + step)));
        return;
    }
    if (!ymProject_) return;
    // A project played to its end starts again from the beginning first (ymPlay); the step applies to it.
    const int entries = ymEntries_.load(std::memory_order_relaxed);
    const int from = ymEnded_.load(std::memory_order_relaxed) ? 0 : std::max(ymEntry_.load(std::memory_order_relaxed), 0);
    const int to = std::clamp(from + ymSkip_.load(std::memory_order_relaxed) + d, 0, std::max(entries - 1, 0));
    ymSkipBase_.store(size_t(to) < starts.size() ? starts[size_t(to)] : 0, std::memory_order_relaxed);
    ymSkip_.fetch_add(d, std::memory_order_acq_rel);
    ymFadeReset_.store(true, std::memory_order_release);
    ymPlay(true);
}

void Driver::ymClose() {
    ymSync();
    ymUnqueue();
    ymOn_.store(false, std::memory_order_release);
    ymEnded_.store(false, std::memory_order_relaxed);
    ymTune_ = nullptr;
    ymProject_ = nullptr;
    postYm(false);
}

Driver::YmStatus Driver::ymStatus() const noexcept {
    YmStatus s;
    s.position = ymPosition_.load(std::memory_order_relaxed);
    s.frames = ymFrames_.load(std::memory_order_relaxed);
    const uint64_t lo = ymRegsLo_.load(std::memory_order_relaxed), hi = ymRegsHi_.load(std::memory_order_relaxed);
    // Byte r of lo is register r (R0-R7), byte r - 8 of hi register r (R8-R13), as packed by renderYm.
    for (unsigned r = 0; r < 14; ++r) s.regs[r] = uint8_t((r < 8 ? lo >> (8 * r) : hi >> (8 * (r - 8))) & 0xff);
    s.failed = ymFailed_.load(std::memory_order_relaxed);
    s.entry = ymEntry_.load(std::memory_order_relaxed);
    s.entries = ymEntries_.load(std::memory_order_relaxed);
    for (size_t t = 0; t < size_t(kTracks); ++t) {  // as publishYmTracks packs them
        const uint32_t p = ymTracks_[t].load(std::memory_order_relaxed);
        s.tracks[t].slot = int(p & 511u) - 1;
        s.tracks[t].note = int(p >> 9 & 255u) - 1;
        s.tracks[t].level = float(p >> 17) / 4096.0f;
    }
    for (size_t c = 0; c < s.chipChannels.size(); ++c) s.chipChannels[c] = ymChannels_[c].load(std::memory_order_relaxed);
    for (size_t c = 0; c < 3; ++c) s.channels[c] = s.chipChannels[c];
    s.dma = ymDma_.load(std::memory_order_relaxed);
    for (size_t k = 0; k < s.chipDigi.size(); ++k) s.chipDigi[k] = ymDigi_[k].load(std::memory_order_relaxed);
    s.digi = s.chipDigi[0];
    // Every chip's registers; a tune has one, as chip 1's.
    s.chips = std::clamp(ymChips_.load(std::memory_order_relaxed), 1, ymengine::kMaxChips);
    s.chipRegs[0] = s.regs;
    for (size_t k = 1; k < size_t(s.chips); ++k) {
        const uint64_t a = ymChipRegs_[2 * k].load(std::memory_order_relaxed),
                       b = ymChipRegs_[2 * k + 1].load(std::memory_order_relaxed);
        for (unsigned r = 0; r < 14; ++r) s.chipRegs[k][r] = uint8_t((r < 8 ? a >> (8 * r) : b >> (8 * (r - 8))) & 0xff);
    }
    for (size_t t = 0; t < s.trackNow.size(); ++t) {
        const uint64_t v = ymNow_[t].load(std::memory_order_relaxed);
        auto& n = s.trackNow[t];
        n.ins = uint16_t(v & 0xffffu);
        n.gen = int8_t(uint8_t(v >> 16));
        n.note = int8_t(uint8_t(v >> 24));
        n.flags = uint8_t(v >> 32);
    }
    return s;
}

// Audio thread (or prepare, the audio stopped): a slot taken before it replaces the current one. A continued
// playback resumes the current one; a seek goes to its frame; the counters follow, and the seek is reached
// unless an SNDH still reads up to it (renderYm then marks it).
void Driver::beginYm(YmSlot& s) noexcept {
    if (s.continues && s.playback && ymSlot_ && ymSlot_->playback) s.playback->continueFrom(*ymSlot_->playback);
    if (s.seek >= 0 && s.playback) {
        s.playback->seekTo(uint64_t(s.seek));
        ymPosition_.store(s.playback->position(), std::memory_order_relaxed);
        ymFrames_.store(s.playback->framesPlayed(), std::memory_order_relaxed);
    } else if (!s.continues) {
        ymPosition_.store(0, std::memory_order_relaxed);
        ymFrames_.store(0, std::memory_order_relaxed);
    }
    if (!(s.playback && s.playback->seeking())) ymReached_.store(s.post, std::memory_order_release);
}

// Audio thread, start of a block: the playback posted by the message thread replaces the current one, which is
// handed back to be destroyed there.
void Driver::takeYm() noexcept {
    if (!ymBox_.canRetire(2)) return;
    YmSlot* s = ymBox_.take();
    if (!s) return;
    adoptYm(s);
}

// Audio thread: slot s, taken, becomes the current playback (the one before handed back to the message thread).
void Driver::adoptYm(YmSlot* s) noexcept {
    beginYm(*s);
    ymPassStart_ = ymPassBase_ = 0;
    ymProjTune_ = 0;
    ymEntry_.store(s->project ? s->project->songEntry() : -1, std::memory_order_relaxed);
    ymEntries_.store(s->project ? s->project->songEntries() : 0, std::memory_order_relaxed);
    if (!s->continues) {  // its tracks start silent
        ymHeld_.fill(0);
        for (auto& t : ymTracks_) t.store(0, std::memory_order_relaxed);
        ymChanHeld_.fill(0);  // and its channels
        ymDigiHold_.fill(0);  // and their Digidrums
        for (auto& d : ymDigi_) d.store(0, std::memory_order_relaxed);
        ymChips_.store(1, std::memory_order_relaxed);  // a tune: one chip until a project says otherwise
        for (auto& v : ymNow_) v.store(uint64_t(0xffffu) << 16, std::memory_order_relaxed);  // no voice
        for (auto& c : ymChannels_) c.store(0, std::memory_order_relaxed);
        ymDmaHeld_ = 0;  // and its DMA sound
        playerMeters_.clearDma();  // and its oscilloscope
        ymDma_.store(0, std::memory_order_relaxed);
    }
    if (!s->continues && s->seek < 0) {
        // Another load, a new start: full, or from silence when a fade in was asked for.
        const uint32_t in = ymFadeInReq_.exchange(0, std::memory_order_acq_rel);
        ymFadeOutReq_.store(0, std::memory_order_relaxed);
        ymEnv_ = in > 0 ? 0.0f : 1.0f;
        ymEnvStep_ = in > 0 ? 1.0f / float(in) : 0.0f;
    }
    if (s->fade > 0 && ymSlot_ && (ymSlot_->playback || ymSlot_->project)) {
        // Cross-fade: the playback heard goes on under the new one; one still fading stops.
        ymBox_.retire(ymFade_);
        ymFade_ = ymSlot_;
        ymFadePos_ = 0;
        ymFadeLen_ = s->fade;
    } else {
        ymBox_.retire(ymSlot_);
        // Another tune, a new start or the player closed: a cross-fade going on stops (not a seek nor a new chip, nor
        // the subsong picked after a load).
        if (!s->continues && s->seek < 0 && !s->keepFade) {
            ymBox_.retire(ymFade_);
            ymFade_ = nullptr;
        }
    }
    ymSlot_ = s;
    ymBass_ = ymTreble_ = INT32_MIN;
}

// Output of the tune instead of the engine's: output law of the engine in 3 channels, linear: the Master at
// 100 % makes the three channels at their highest level full scale, as on a real ST; the Soft Clip at the very end.
double Driver::tuneGain(const ParamValues& values) const noexcept {
    // The player outputs mixing-table units / 32768: × 32768 / its top makes the three channels at 31 equal to 1.
    return 32768.0 / double(ymcore::tables::kMixTable[32 * 32 * 32 - 1]) * globalFor(values).master;
}

// Audio thread, after the engine's render: the YM Player's sound, when a tune or project plays, replaces the main
// output (speed, VBL, Custom speed resamplers, cross-fade, fade out/in, volume, monitor speaker and meters).
void Driver::renderYm(const ParamValues& values, const Outputs& out, uint32_t n) noexcept {
    // Speed: Pitch Fixed, the rows of a project at the speed (a tune's playback is built at it); Pitch Follows,
    // the whole sound read faster or slower and resampled.
    const int pct = ymSpeedNow_.load(std::memory_order_relaxed);  // hundredths of a percent
    const bool follows = ymFollowsNow_.load(std::memory_order_relaxed);
    const double rows = follows ? 1.0 : double(pct) / 10000.0;
    if (ymSlot_ && ymSlot_->project) ymSlot_->project->setTempoScale(rows);
    if (ymFade_ && ymFade_->project) ymFade_->project->setTempoScale(rows);
    const int vbl = ymVblNow_.load(std::memory_order_relaxed);
    if (ymSlot_ && ymSlot_->project) ymSlot_->project->setVblReplay(vbl);
    if (ymFade_ && ymFade_->project) ymFade_->project->setVblReplay(vbl);
    // A Custom speed's resamplers, the ones posted last.
    if (ymCustomBox_.canRetire())
        if (YmCustomSpeed* c = ymCustomBox_.take()) {
            ymCustomBox_.retire(ymCustom_);
            ymCustom_ = c;
            if (ymSpeedAt_ == int(kYmSpeeds.size())) ymSpeedAt_ = -1;  // new ones, started afresh
        }
    int index = -1;
    if (follows && pct != 10000) {
        for (size_t i = 0; i < kYmSpeeds.size(); ++i)
            if (kYmSpeeds[i] * 100 == pct && ymSpeedL_[i].taps() > 0) index = int(i);
        if (index < 0 && ymCustom_ && ymCustom_->centi == pct && ymCustom_->l.taps() > 0)
            index = int(kYmSpeeds.size());
    }
    bool heard;
    if (index >= 0) {
        heard = renderYmSpeed(values, out, n, index);
    } else {
        ymSpeedAt_ = -1;
        heard = renderYmCurrent(values, out, n);
        if (ymFade_) {
            renderYmFade(values, out, n, heard);
            heard = true;
        }
    }
    // Normalize: the title's gain, gliding to a new one over about 0.3 s (a title just measured).
    const float norm = ymNormalize_.load(std::memory_order_relaxed);
    if (heard && out.left && n > 0 && (norm != 1.0f || ymNormGain_ != 1.0f)) {
        float* right = out.right && out.right != out.left ? out.right : nullptr;
        const float k = 1.0f - std::exp(-1.0f / (0.1f * float(std::max<uint32_t>(setup_.sampleRate, 8000))));
        for (uint32_t i = 0; i < n; ++i) {
            ymNormGain_ += (norm - ymNormGain_) * k;
            out.left[i] *= ymNormGain_;
            if (right) right[i] *= ymNormGain_;
        }
        if (std::fabs(ymNormGain_ - norm) < 1e-4f * norm) ymNormGain_ = norm;
    }
    // Fade out/in: a linear gain after the volume.
    if (ymFadeReset_.exchange(false, std::memory_order_acq_rel)) {
        ymEnv_ = 1.0f;
        ymEnvStep_ = 0.0f;
    }
    if (const uint32_t len = ymFadeOutReq_.exchange(0, std::memory_order_acq_rel); len > 0)
        ymEnvStep_ = -1.0f / float(len);
    if (heard && out.left && n > 0 && (ymEnv_ != 1.0f || ymEnvStep_ != 0.0f)) {
        float* right = out.right && out.right != out.left ? out.right : nullptr;
        for (uint32_t i = 0; i < n; ++i) {
            ymEnv_ = std::clamp(ymEnv_ + ymEnvStep_, 0.0f, 1.0f);
            out.left[i] *= ymEnv_;
            if (right) right[i] *= ymEnv_;
        }
        if (ymEnv_ >= 1.0f && ymEnvStep_ > 0) ymEnvStep_ = 0.0f;
    }
    // The volume and the speaker come after the oscilloscope and the meters have taken the sound (finishYm).
    ymHeard_ = heard;
}

// After the oscilloscope, the spectrum and the meters (Indus, 19/12/2026 10:40, « seul le son doit être
// coupé »): the Player's Volume and Mute, then the speaker of a monitor, on the sound only; they show the title at its
// level whatever the volume.
void Driver::finishYm(const ymengine::Outputs& out, uint32_t n) noexcept {
    const bool heard = std::exchange(ymHeard_, false);
    // Volume: on what the player plays, ramped from the last block's.
    const float target = ymVolume_.load(std::memory_order_relaxed);
    if (heard && out.left && n > 0 && (target != 1.0f || ymGain_ != 1.0f)) {
        float* right = out.right && out.right != out.left ? out.right : nullptr;
        for (uint32_t i = 0; i < n; ++i) {
            const float g = ymGain_ + (target - ymGain_) * float(i + 1) / float(n);
            out.left[i] *= g;
            if (right) right[i] *= g;
        }
    }
    ymGain_ = target;
    // Speaker of a monitor, after the volume: louder, its amplifier saturates more.
    if (heard)
        monitor_.process(MonitorSpeaker::Model(ymMonitor_.load(std::memory_order_relaxed)), out.left, out.right, n);
}

// Pitch Follows: the playback and its cross-fade rendered as many samples ahead as the speed asks, then
// resampled to the block; the time of the tune, its end and its cross-fade counted in those samples. Nothing when
// nothing plays (the engine's output stays).
bool Driver::renderYmSpeed(const ParamValues& values, const Outputs& out, uint32_t n, int index) noexcept {
    const bool custom = index == int(kYmSpeeds.size());
    ymcore::SincResampler& rl = custom ? ymCustom_->l : ymSpeedL_[size_t(index)];
    ymcore::SincResampler& rr = custom ? ymCustom_->r : ymSpeedR_[size_t(index)];
    if (index != ymSpeedAt_) {
        rl.reset();
        rr.reset();
        ymSpeedAt_ = index;
    }
    if (!out.left || n == 0) return false;
    float* right = out.right && out.right != out.left ? out.right : nullptr;
    bool heard = false;
    // Each output pushes the input it needs first (the resampler's ring holds one window and one step): the input
    // rendered as the rest of the block needs it, a buffer at a time.
    uint32_t have = 0, at = 0;
    for (uint32_t i = 0; i < n; ++i) {
        while (rl.inputPushed() < rl.inputNeeded()) {
            if (at == have) {
                const uint64_t need = rl.inputNeededAfter(n - i - 1) - rl.inputPushed();
                const uint32_t m = uint32_t(std::clamp<uint64_t>(need, 1, ymSpeedInL_.size()));
                Outputs o;
                o.left = ymSpeedInL_.data();
                o.right = ymSpeedInR_.data();
                bool h = renderYmCurrent(values, o, m);
                if (ymFade_) {
                    renderYmFade(values, o, m, h);
                    h = true;
                }
                if (!h && !heard) {  // nothing plays: the engine's output stays, the resampler starts again next time
                    ymSpeedAt_ = -1;
                    return false;
                }
                if (!h) {
                    std::fill(o.left, o.left + m, 0.0f);
                    std::fill(o.right, o.right + m, 0.0f);
                }
                heard = true;
                have = m;
                at = 0;
            }
            rl.push(ymSpeedInL_[at]);
            rr.push(ymSpeedInR_[at]);
            ++at;
        }
        const float l = rl.pull(), r = rr.pull();
        if (right) {
            out.left[i] = l;
            right[i] = r;
        } else {
            out.left[i] = 0.5f * (l + r);
        }
    }
    for (float* t : out.track)
        if (t) std::fill(t, t + n, 0.0f);
    for (float* ch : out.chip)
        if (ch) std::fill(ch, ch + n, 0.0f);
    if (out.click) std::fill(out.click, out.click + n, 0.0f);
    return true;
}

void Driver::renderYmFade(const ParamValues& values, const Outputs& out, uint32_t n, bool heard) noexcept {
    if (!out.left || n == 0 || ymFadeL_.empty()) return;
    float* right = out.right ? out.right : out.left;
    if (!heard) {  // the new playback not started yet: the old one alone, over silence
        std::fill(out.left, out.left + n, 0.0f);
        std::fill(right, right + n, 0.0f);
        for (float* t : out.track)
            if (t) std::fill(t, t + n, 0.0f);
        for (float* c : out.chip)
            if (c) std::fill(c, c + n, 0.0f);
        if (out.click) std::fill(out.click, out.click + n, 0.0f);
    }
    YmSlot& f = *ymFade_;
    // Normalize (review, N1): the title fading out keeps its own gain, the one reached when the fade began;
    // the whole output is brought to the new title's after this, so the old one is weighted by their ratio.
    if (ymFadePos_ == 0) ymFadeNorm_ = ymNormGain_;
    const float keep = ymFadeNorm_ / std::max(ymNormGain_, 1e-3f);
    const double gain = tuneGain(values);
    const bool loop = ymLoop_.load(std::memory_order_relaxed);
    constexpr double kQuarter = 1.5707963267948966;  // π / 2
    for (uint32_t done = 0; done < n;) {
        const uint32_t m = std::min<uint32_t>(n - done, uint32_t(ymFadeL_.size()));
        float* fl = ymFadeL_.data();
        float* fr = ymFadeR_.data();
        std::fill(fl, fl + m, 0.0f);
        std::fill(fr, fr + m, 0.0f);
        if (YmPlayback* p = f.playback.get()) {
            // Its end without Loop: silence after it.
            uint32_t k = m;
            if (const uint64_t pass = p->passSamples(); pass > 0 && !loop)
                k = uint32_t(std::min<uint64_t>(
                    m, p->hostSamples(pass > p->samplesPlayed() ? pass - p->samplesPlayed() : 0)));
            if (k > 0) p->render(fl, fr, k, offline_);  // stereo
            std::fill(fr + k, fr + m, 0.0f);
            for (uint32_t i = 0; i < m; ++i) {
                fl[i] = float(double(fl[i]) * gain);
                fr[i] = float(double(fr[i]) * gain);
            }
        } else if (OfflineRender* r = f.project.get()) {
            for (uint32_t got = 0; got < m;) {
                Outputs o;
                o.left = fl + got;
                o.right = fr + got;
                const uint32_t g = r->render(o, m - got);
                if (g == 0) break;
                got += g;
            }
        }
        for (uint32_t i = 0; i < m; ++i) {
            const double t = std::min(1.0, double(ymFadePos_ + done + i) / double(std::max<uint32_t>(ymFadeLen_, 1)));
            const float in = float(std::sin(t * kQuarter)), away = float(std::cos(t * kQuarter));
            const float a = away * keep;
            if (right == out.left) {
                out.left[done + i] = out.left[done + i] * in + (fl[i] + fr[i]) * 0.5f * a;
            } else {
                out.left[done + i] = out.left[done + i] * in + fl[i] * a;
                right[done + i] = right[done + i] * in + fr[i] * a;
            }
        }
        done += m;
    }
    ymFadePos_ += n;
    if (ymFadePos_ >= ymFadeLen_ && ymBox_.retire(ymFade_)) ymFade_ = nullptr;
}

// The current playback (a project's OfflineRender, or a tune's YmPlayback) into `out`, with the STE bass and treble
// of the parameters; false when nothing is heard.
bool Driver::renderYmCurrent(const ParamValues& values, const Outputs& out, uint32_t n) noexcept {
    if (OfflineRender* r = ymSlot_ ? ymSlot_->project.get() : nullptr) {
        // A project starts with its own bass and treble; the setting changed while it plays reaches it, with the
        // glide.
        const int bass = intValue(values, Global::SteBass), treble = intValue(values, Global::SteTreble);
        r->engine().setToneGlide(value(values, Global::SteGlide));
        if (ymBass_ != INT32_MIN && (bass != ymBass_ || treble != ymTreble_)) r->engine().setMachineTone(0, bass, treble, true);
        ymBass_ = bass;
        ymTreble_ = treble;
        return renderYmProject(*r, out, n);
    }
    YmPlayback* p = ymSlot_ ? ymSlot_->playback.get() : nullptr;
    if (!p || !ymOn_.load(std::memory_order_acquire) || n == 0 || !out.left) return false;
    const int bass = intValue(values, Global::SteBass), treble = intValue(values, Global::SteTreble);
    p->setToneGlide(value(values, Global::SteGlide));  // also for the Microwire commands of an SNDH
    if (bass != ymBass_ || treble != ymTreble_) {
        p->setBoardTone(bass, treble, ymBass_ != INT32_MIN);  // a change during playback glides
        ymBass_ = bass;
        ymTreble_ = treble;
    }
    // Without Loop, the end of one pass of the subsong stops playback, silence after it.
    uint32_t m = n;
    bool ended = false;
    if (const uint64_t pass = p->passSamples(); pass > 0 && !ymLoop_.load(std::memory_order_relaxed)) {
        // In the samples that play it (the speed).
        const uint64_t left = p->hostSamples(pass > p->samplesPlayed() ? pass - p->samplesPlayed() : 0);
        m = uint32_t(std::min<uint64_t>(n, left));
        ended = left <= n;
    }
    // Stereo when there are two outputs: an SNDH's STE DMA sound plays its left and right channels.
    float* right = out.right && out.right != out.left ? out.right : nullptr;
    // The DMA sound alone for the Player view's DMA oscilloscope, this playback's only (not a fade's).
    PlayerMeters& pm = playerMeters_;
    pm.tap.mid = pm.dmaMid.data();
    pm.tap.side = pm.dmaSide.data();
    pm.tap.size = uint32_t(kScopeSamples);
    if (pm.dmaPoints != kScopeSamples) pm.clearDma();
    pm.dmaPoints = kScopeSamples;
    p->setDacTap(&pm.tap);
    // The voices cut and the stereo width.
    p->setVoiceMute(ymVoiceMute_.load(std::memory_order_relaxed));
    {
        const float w = float(ymWidth_.load(std::memory_order_relaxed)) / 100.0f;
        p->setPan(ymLayout_.load(std::memory_order_relaxed) == 1 ? std::array<float, 3>{w, -w, 0.0f}
                                                                 : std::array<float, 3>{w, 0.0f, -w});
    }
    if (m > 0) p->render(out.left, right, m, offline_);
    p->setDacTap(nullptr);
    std::fill(out.left + m, out.left + n, 0.0f);
    if (right) std::fill(right + m, right + n, 0.0f);
    // The Mixer's meters: channels A, B and C on tracks 1 to 3, the tune on both outputs.
    std::array<uint8_t, 3> low{}, top{};
    p->takeLevels(low, top);
    const float fall = float(std::exp2(-double(n) / (0.1 * double(setup_.sampleRate))));
    for (int c = 0; c < 3; ++c) meterPlayerChannel(c, c, low[size_t(c)], top[size_t(c)], fall);
    {
        const uint8_t seen = p->takeDigi();
        holdDigi(std::span(&seen, 1), n);
    }
    ymChips_.store(1, std::memory_order_relaxed);
    // The DMA sound of an SNDH on the STE: the span of its DAC levels, 1 for a signed 8-bit sample at full
    // scale (the DAC's ±32 767 range is twice the chip's full scale).
    {
        int16_t dLow = 0, dTop = 0;
        p->takeDacRange(dLow, dTop);
        const float a = dLow <= dTop ? std::min(1.0f, float(int(dTop) - int(dLow)) / 65535.0f) : 0.0f;
        ymDmaHeld_ = std::max(a, ymDmaHeld_ * fall);
        ymDma_.store(ymDmaHeld_, std::memory_order_relaxed);
    }
    playerMeters_.panL.fill(1.0f);
    playerMeters_.panR.fill(1.0f);
    playerMeters_.heard = true;
    // The oscilloscopes of channels A, B and C on tracks 1 to 3 (Indus, 06/12/2026 05:14), the others flat.
    if (pm.scopeFrom != 1) {
        for (auto* rows : {&pm.scope, &pm.side})
            for (auto& r : *rows) r.fill(0.0f);
        pm.scopeFrom = 1;
    }
    static_assert(YmPlayback::kScopePoints == kTrackScopePoints);
    for (size_t c = 0; c < 3; ++c)
        std::copy(p->scopes()[c].begin(), p->scopes()[c].end(), pm.scope[c].begin());
    pm.scopePos = p->scopePos();
    pm.scopes = true;
    const double gain = tuneGain(values);
    pm.dmaGain = float(gain);
    for (float* c : {out.left, right}) {
        if (!c) continue;
        for (uint32_t i = 0; i < n; ++i) c[i] = float(double(c[i]) * gain);  // linear
    }
    for (float* t : out.track)
        if (t) std::fill(t, t + n, 0.0f);
    for (float* c : out.chip)
        if (c) std::fill(c, c + n, 0.0f);
    if (out.click) std::fill(out.click, out.click + n, 0.0f);
    uint64_t lo = 0, hi = 0;
    for (unsigned r = 0; r < 14; ++r) (r < 8 ? lo : hi) |= uint64_t(p->reg(r)) << (8 * (r < 8 ? r : r - 8));
    ymRegsLo_.store(lo, std::memory_order_relaxed);
    ymRegsHi_.store(hi, std::memory_order_relaxed);
    ymPosition_.store(p->position(), std::memory_order_relaxed);
    ymFrames_.store(p->framesPlayed(), std::memory_order_relaxed);
    if (!p->seeking()) ymReached_.store(ymSlot_->post, std::memory_order_release);  // its frame reached
    // SNDH routine crashed, everything it wrote played: playback stops (AtariAudio's SndhRenderer too).
    if (p->finished()) {
        ymFailed_.store(true, std::memory_order_relaxed);
        ymOn_.store(false, std::memory_order_release);
    } else if (ended && switchYm(values, out, m, n)) {
        // The next title queued (Indus, 24/12/2026 09:26, point 1: No fade without a gap): it plays from
        // the sample after this one's last, in the same block.
    } else if (ended) {
        ymEnded_.store(true, std::memory_order_release);
        ymOn_.store(false, std::memory_order_release);
    }
    return true;
}

// Audio thread: at the end of the tune heard, after its `m` samples of the block's `n`, the playback queued by
// ymQueue becomes the current one and renders the rest of the block; false when none is queued (or the retired queue
// is full), and the tune ends as before.
bool Driver::switchYm(const ParamValues& values, const Outputs& out, uint32_t m, uint32_t n) noexcept {
    if (ymSwitching_ || !ymBox_.canRetire(2)) return false;
    YmSlot* s = ymNextBox_.take();
    if (!s) return false;
    adoptYm(s);
    ymSwitches_.fetch_add(1, std::memory_order_acq_rel);
    if (m >= n) return true;
    Outputs o = out;
    o.left = out.left ? out.left + m : nullptr;
    o.right = out.right ? out.right + m : nullptr;
    for (float*& c : o.track)
        if (c) c += m;
    for (float*& c : o.chip)
        if (c) c += m;
    if (o.click) o.click += m;
    ymSwitching_ = true;  // one switch per block
    renderYmCurrent(values, o, n - m);
    ymSwitching_ = false;
    return true;
}

// A project played: the stereo output of its driver, with its own settings; silence after its end, where
// playback stops.
bool Driver::renderYmProject(OfflineRender& r, const Outputs& out, uint32_t n) noexcept {
    if (!ymOn_.load(std::memory_order_acquire) || n == 0 || !out.left) return false;
    r.engine().setVoiceMuteExtra(ymVoiceMute_.load(std::memory_order_relaxed) & 7u);
    r.engine().setPlayerMutes(ymTrackMute_.load(std::memory_order_relaxed),
                              ymChannelMute_.load(std::memory_order_relaxed));
    const double rows =
        ymFollowsNow_.load(std::memory_order_relaxed) ? 1.0 : ymSpeedNow_.load(std::memory_order_relaxed) / 10000.0;
    // Rewind, Fast Forward: from the start of the entry, the position counted again from it.
    if (const int d = ymSkip_.exchange(0, std::memory_order_acq_rel); d != 0 && r.songEntries() > 0) {
        r.songStep(d);
        ymPassStart_ = r.position();
        ymProjTune_ = 0;
        ymPassBase_ = uint64_t(ymSkipBase_.load(std::memory_order_relaxed)) * r.sampleRate() / 50;
    }
    // The position slider: from the step of the entry its mark gives, the position counted from its frame.
    if (const uint64_t l = ymLocate_.exchange(0, std::memory_order_acq_rel); l >> 63 && r.songEntries() > 0) {
        r.songLocate(int(l >> 24 & 0xffff), int(l & 0xffffff), int(l >> 48 & 0xff));
        ymPassStart_ = r.position();
        ymProjTune_ = 0;
        ymPassBase_ = uint64_t(ymLocateBase_.load(std::memory_order_relaxed)) * r.sampleRate() / 50;
    }
    float* right = out.right ? out.right : out.left;
    uint32_t done = 0;
    bool restarted = false;
    while (done < n) {
        Outputs o;
        o.left = out.left + done;
        o.right = right + done;
        const uint32_t got = r.render(o, n - done);
        ymProjTune_ += double(got) * rows;  // its time at 100 % (the rows' speed)
        if (got == 0) {
            // Loop: the end plays the project again from its beginning, once per block at most (a project
            // that renders nothing does not spin).
            if (!ymLoop_.load(std::memory_order_relaxed) || restarted || r.position() == ymPassStart_) break;
            // From its loop point, as a tune plays its own loop (Indus, 12/11/2026 01:00): a module's restart
            // position, a tracker song's repeat step; the start without one.
            r.restartAtLoop();
            ymPassStart_ = r.position();
            ymProjTune_ = 0;
            ymPassBase_ = r.loopEntry() > 0
                              ? uint64_t(ymLoopBase_.load(std::memory_order_relaxed)) * r.sampleRate() / 50
                              : 0;
            restarted = true;
            continue;
        }
        done += got;
    }
    if (done < n) {
        std::fill(out.left + done, out.left + n, 0.0f);
        std::fill(right + done, right + n, 0.0f);
        ymEnded_.store(true, std::memory_order_release);
        ymOn_.store(false, std::memory_order_release);
    }
    for (float* t : out.track)
        if (t) std::fill(t, t + n, 0.0f);
    for (float* c : out.chip)
        if (c) std::fill(c, c + n, 0.0f);
    if (out.click) std::fill(out.click, out.click + n, 0.0f);
    uint64_t lo = 0, hi = 0;
    for (unsigned k = 0; k < 14; ++k) (k < 8 ? lo : hi) |= uint64_t(r.reg(k)) << (8 * (k < 8 ? k : k - 8));
    ymRegsLo_.store(lo, std::memory_order_relaxed);
    ymRegsHi_.store(hi, std::memory_order_relaxed);
    // The other chips' registers (Multi-PSG's VOICES).
    const int chips = std::clamp(r.chips(), 1, ymengine::kMaxChips);
    for (int c = 1; c < chips; ++c) {
        uint64_t a = 0, b = 0;
        for (unsigned k = 0; k < 14; ++k) (k < 8 ? a : b) |= uint64_t(r.reg(c, k)) << (8 * (k < 8 ? k : k - 8));
        ymChipRegs_[size_t(2 * c)].store(a, std::memory_order_relaxed);
        ymChipRegs_[size_t(2 * c + 1)].store(b, std::memory_order_relaxed);
    }
    ymChips_.store(chips, std::memory_order_relaxed);
    // What each track plays now (16 to 64 channels' VOICES): read only there.
    if (ymengine::chipsOf(r.engine().global().mode) == 0) {
        std::array<ymengine::Engine::TrackNow, kTracks> now;
        r.engine().trackNow(now);
        for (size_t t = 0; t < now.size(); ++t)
            ymNow_[t].store(uint64_t(now[t].ins) | uint64_t(uint8_t(now[t].gen)) << 16 |
                                uint64_t(uint8_t(now[t].note)) << 24 | uint64_t(now[t].flags) << 32,
                            std::memory_order_relaxed);
    }
    const uint64_t frames = (uint64_t(ymProjTune_) + ymPassBase_) * 50 / r.sampleRate();
    ymPosition_.store(uint32_t(frames), std::memory_order_relaxed);
    ymFrames_.store(frames, std::memory_order_relaxed);
    ymEntry_.store(r.songEntry(), std::memory_order_relaxed);
    publishYmTracks(r, n);
    return true;
}

// A channel of the YM Player's chip in the meter of `track`: the difference between its highest and lowest
// levels since the last publication, as one channel alone sounds them (1 = index 31), so that a channel held at a
// fixed level with its tone and noise off, which is silent, shows none; held for VOICES (channel c of chip 1).
void Driver::meterPlayerChannel(int track, int c, uint8_t low, uint8_t top, float fall) noexcept {
    float a = 0;
    if (low <= top) {
        const double full = ymcore::tables::kMixTable[31];
        a = float((double(ymcore::tables::kMixTable[top & 31u]) - ymcore::tables::kMixTable[low & 31u]) / full);
        if (track >= 0 && track < kTracks) {
            playerMeters_.peak[size_t(track)] = std::max(playerMeters_.peak[size_t(track)], a);
            playerMeters_.peakR[size_t(track)] = std::max(playerMeters_.peakR[size_t(track)], a);
        }
    }
    if (c < 0 || c >= kYmChannels) return;
    ymChanHeld_[size_t(c)] = std::max(a, ymChanHeld_[size_t(c)] * fall);
    ymChannels_[size_t(c)].store(ymChanHeld_[size_t(c)], std::memory_order_relaxed);
}

// The channels of chip 1 that play a sample, each held 200 ms after the last window that saw one, so that
// VOICES does not flicker between the hits.
void Driver::holdDigi(std::span<const uint8_t> seen, uint32_t n) noexcept {
    const uint32_t hold = std::max<uint32_t>(1, uint32_t(setup_.sampleRate / 5));
    for (size_t k = 0; k < seen.size() && k < ymDigi_.size(); ++k) {
        uint8_t on = 0;
        for (size_t c = 0; c < 3; ++c) {
            uint32_t& h = ymDigiHold_[3 * k + c];
            h = (seen[k] >> c & 1u) ? hold : h - std::min(h, n);
            if (h > 0) on |= uint8_t(1u << c);
        }
        ymDigi_[k].store(on, std::memory_order_relaxed);
    }
}

// The tracks of the project played (Indus, 05/11/2026 10:56), packed for ymStatus: bits 0-8 the slot + 1, bits
// 9-16 the note + 1 (0: none), bits 17-31 the level × 4096.
void Driver::publishYmTracks(OfflineRender& r, uint32_t n) noexcept {
    ymengine::Engine& e = r.engine();
    std::array<float, kTracks> peak{}, peakR{};
    e.takePeaks(peak, peakR);
    // The Mixer's meters: the project's tracks on theirs, with their panning; the channels of its chips too,
    // where the YM plays a module on the ST without notes on them (channel c of chip k: track 4k + c).
    for (size_t t = 0; t < size_t(kTracks); ++t) {
        playerMeters_.peak[t] = std::max(playerMeters_.peak[t], peak[t]);
        playerMeters_.peakR[t] = std::max(playerMeters_.peakR[t], peakR[t]);
    }
    // Its tracks' oscilloscopes on theirs (Indus, 06/12/2026 05:14).
    e.copyScopes(playerMeters_.scope, playerMeters_.side, playerMeters_.scopePos);
    playerMeters_.scopeFrom = 2;
    playerMeters_.scopes = true;
    ymengine::Engine::ChipLevels low{}, top{};
    e.takeChipLevels(low, top);
    const float chanFall = float(std::exp2(-double(n) / (0.1 * double(r.sampleRate()))));
    // The Mixer's meters: chips 1 and 2 on tracks 4k + c; VOICES: every chip.
    for (int c = 0; c < kYmChannels; ++c)
        meterPlayerChannel(c < 6 ? 4 * (c / 3) + c % 3 : -1, c, low[size_t(c)], top[size_t(c)], chanFall);
    {
        std::array<uint8_t, ymengine::kMaxChips> seen{};
        e.takeChipDigi(seen);
        holdDigi(seen, n);
    }
    e.trackPans(playerMeters_.panL, playerMeters_.panR);
    playerMeters_.heard = true;
    // The DMA oscilloscope of the Player view: its DMA tracks summed, as the Mixer draws them.
    {
        PlayerMeters& pm = playerMeters_;
        const std::span<float> mid(pm.dmaMid.data(), size_t(kTrackScopePoints)),
            side(pm.dmaSide.data(), size_t(kTrackScopePoints));
        std::fill(mid.begin(), mid.end(), 0.0f);
        std::fill(side.begin(), side.end(), 0.0f);
        const ymengine::VoiceMode mode = voiceMode(r.values());
        const int ste = steMachine(r.values());
        const uint64_t only = ymDmaScope_.load(std::memory_order_relaxed);  // Multi-PSG: the PSG shown's
        for (int t = 0; t < kTracks; ++t)
            if (ymengine::trackRole(mode, ste, t).dma() && (!only || (only >> t & 1u))) e.addTrackScope(t, mid, side);
        pm.dmaPoints = kTrackScopePoints;
    }
    std::array<int, kTracks> slot, note;
    slot.fill(-1);
    note.fill(-1);
    std::array<uint64_t, kTracks> age{};
    for (int i = 0; i < ymengine::Engine::kVoices; ++i) {
        const ymengine::Engine::DmaInfo v = e.dmaVoice(i);
        if (!v.on || v.track < 0 || v.track >= kTracks) continue;
        const size_t t = size_t(v.track);
        if (slot[t] >= 0 && v.age < age[t]) continue;  // the newest voice of the track
        slot[t] = v.slot;
        note[t] = v.note;
        age[t] = v.age;
    }
    // A sample at full scale peaks at 0.5 in the meters (DmaBank::kScale); the level held falls by half in 100 ms.
    const float fall = float(std::exp2(-double(n) / (0.1 * double(r.sampleRate()))));
    for (size_t t = 0; t < size_t(kTracks); ++t) {
        ymHeld_[t] = std::max(std::max(peak[t], peakR[t]) * 2.0f, ymHeld_[t] * fall);
        const uint32_t level = uint32_t(std::lround(std::clamp(ymHeld_[t], 0.0f, 7.99f) * 4096.0f));
        const uint32_t packed = uint32_t(std::clamp(slot[t] + 1, 0, 511)) | uint32_t(std::clamp(note[t] + 1, 0, 255)) << 9 |
                                level << 17;
        ymTracks_[t].store(packed, std::memory_order_relaxed);
    }
}

void Driver::process(ParamValues& values, std::span<const MidiEvent> midiIn, const Outputs& out, uint32_t n,
                     bool offline, ParamListener* listener) noexcept {
    if (!slot_) {  // not prepared yet: silence
        auto clear = [n](float* p) {
            if (p) std::fill(p, p + n, 0.0f);
        };
        clear(out.left);
        clear(out.right);
        for (float* p : out.track) clear(p);
        for (float* p : out.chip) clear(p);
        clear(out.click);
        return;
    }
    // The block is rendered in segments: each event is queued at its sample, and the render is cut where a CC changes
    // a parameter (controlChange) or a fade ends (finishDueActions), so that each change applies at its sample.
    offline_ = offline;
    pos_ = 0;
    qHead_ = qTail_ = 0;
    takeSnapshot();
    applyAutomation(values);
    sync(values);
    // The curves of each step that starts in the block, at its start.
    live_ = &values;
    slot_->engine.setStepHook(&Driver::stepHook, this);
    runRecorder(values);
    takeYm();
    followWheels(values);
    // Start of the YM Player (ymplay): killTag('man') and killTag('seq') of the prototype, at the start of the block.
    if (const uint32_t serial = ymPlaySerial_.load(std::memory_order_acquire); serial != ymPlaySeen_) {
        ymPlaySeen_ = serial;
        if (ymOn_.load(std::memory_order_acquire)) queue(0, qYmPlay, -1, 0, 0, 0);
    }
    for (const MidiEvent& e : midiIn) {
        if (n == 0) break;
        // Never before what is already rendered (a CC may have moved pos_), never past the block.
        const uint32_t at = std::clamp(e.offset, pos_, n - 1);
        finishDueActions(values, out, at);
        midi(values, e, at, out, listener);
    }
    advance(values, out, n);
    // Fade finished exactly at the end of the block: switch now rather than at the next block.
    if (action_ != Action::None && fadeLeft_ == 0) finishAction(values);
    live_ = nullptr;
    ymLater_ = ymApart_.load(std::memory_order_relaxed);
    if (!ymLater_) renderYm(values, out, n);
}

void Driver::renderYmApart(const ParamValues& values, const ymengine::Outputs& out, uint32_t n) noexcept {
    if (!slot_ || !ymLater_) return;
    ymLater_ = false;
    // What the box plays leaves the meters as they were: the Mixer's, the Tracker's and the other windows' levels
    // stay the project's (Indus, 27/11/2026 04:04).
    playerQuiet_ = playerMeters_;
    renderYm(values, out, n);
    finishYm(out, n);
    playerMeters_ = playerQuiet_;
}

}  // namespace stym::plugin
