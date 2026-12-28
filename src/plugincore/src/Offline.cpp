// STYM2149 — plugincore: offline render of the exports (STYM2149_SPEC.md §8)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Offline.h: OfflineRender (a second Driver playing a copy of the project) and measureProject.
#include "plugincore/Offline.h"

#include <algorithm>
#include <array>

#include "plugincore/Driver.h"
#include "plugincore/Mapping.h"
#include "ymengine/SoftLimit.h"

namespace stym::plugin {

using ymengine::Engine;

namespace {
// Log of a chunk: a few hundred entries at most (arpeggios at 200 Hz on 32 tracks and their chords); the capacity is
// reserved once, the engine does not write beyond it.
constexpr size_t kLogCapacity = size_t(1) << 16;
}  // namespace

OfflineRender::OfflineRender(Source source, uint32_t sampleRate, const ParamValues& values,
                             const NonParamState& extras, uint64_t trackOutputs)
    : driver_(std::make_unique<Driver>()),
      snapshot_(std::make_unique<Snapshot>()),
      values_(values),
      rate_(std::max<uint32_t>(8000, sampleRate)) {
    // The project copied, with the forced settings of the file comment of Offline.h.
    Snapshot& s = *snapshot_;
    s.state = extras;
    ymengine::GlobalParams& g = s.state.global;
    g.seqClock = ymengine::SeqClock::Internal;
    g.loop = false;
    g.songMode = source == Source::Song;
    g.metronome = false;
    fillSequence(s.state.seq, s.seq);
    s.patternSerial = 1;  // the engine starts from the current pattern (state.seq.current)
    midiClock_ = toGlobal(values_, g).arpClock == ymengine::ArpClock::MidiClock;
    vblOwn_ = std::clamp(intValue(values_, Global::VblRate), 0, kVblCustom);
    driver_->fixSeqClock(ymengine::SeqClock::Internal);  // pulses below for the arpeggio only
    driver_->prepare({rate_, trackOutputs}, values_, s);
    log_.reserve(kLogCapacity);
    midi_.resize(1 + kChunk);
    driver_->engine().setSeqLog(&log_);
    if (g.songMode)
        for (size_t k = 0; k < s.seq.song.size(); ++k)
            if (s.seq.song[k].kind != ymengine::SeqSongKind::Loop) playable_.push_back(int(k));
}

OfflineRender::~OfflineRender() = default;

const NonParamState& OfflineRender::extras() const noexcept { return snapshot_->state; }

uint32_t OfflineRender::latencySamples() const noexcept { return driver_->latencySamples(); }

uint8_t OfflineRender::reg(unsigned r) const noexcept { return driver_->engine().chip(0).chip().readRegister(r); }

uint8_t OfflineRender::reg(int chip, unsigned r) const noexcept {
    return driver_->engine().chip(chip).chip().readRegister(r);
}

int OfflineRender::chips() const noexcept { return std::max(1, ymengine::chipsOf(voiceMode(values()))); }

ymengine::Engine& OfflineRender::engine() noexcept { return driver_->engine(); }

bool OfflineRender::startCapture(std::span<ymengine::RegisterFrame> frames, std::span<ymengine::DmaFrame> dma,
                                 int chip) noexcept {
    if (started_) return false;
    driver_->engine().startCapture(chip, frames, dma);
    return driver_->engine().capturing();
}

uint32_t OfflineRender::capturedFrames() const noexcept { return driver_->engine().capturedFrames(); }
uint32_t OfflineRender::captureHz() const noexcept { return driver_->engine().captureHz(); }
ymcore::MasterClock OfflineRender::chipClock() const noexcept { return driver_->engine().chip(0).config().chip.clock; }

int OfflineRender::songEntry() const noexcept {
    if (playable_.empty()) return -1;
    if (pending_ >= 0) return pending_;
    // The entry played, or before the start the first; a Rest or NoteOff entry counts like a pattern.
    const int pos = started_ ? driver_->engine().seqStatus().songPos : playable_.front();
    const auto it = std::lower_bound(playable_.begin(), playable_.end(), pos);
    return int(std::min<ptrdiff_t>(it - playable_.begin(), ptrdiff_t(playable_.size()) - 1));
}

void OfflineRender::songStep(int d) noexcept {
    if (playable_.empty()) return;
    const int at = songEntry() + d;
    if (at >= int(playable_.size())) return;
    // Started by the engine from that entry (the first chunk then sends no Play); a finished render plays again.
    pending_ = std::max(at, 0);
    driver_->engine().seqPlayFrom(0, playable_[size_t(pending_)]);
    started_ = true;
    finished_ = false;
    stop_ = -1;
}

void OfflineRender::songLocate(int entry, int step, int pass) noexcept {
    if (playable_.empty()) return;
    const auto it = std::lower_bound(playable_.begin(), playable_.end(), entry);
    if (it == playable_.end()) return;
    pending_ = int(it - playable_.begin());
    driver_->engine().seqPlayFrom(0, *it);
    driver_->engine().seqLocate(0, *it, step, pass);
    started_ = true;
    finished_ = false;
    stop_ = -1;
}

void OfflineRender::setTempoScale(double scale) noexcept { driver_->setTempoScale(scale); }

void OfflineRender::setVblReplay(int preset) noexcept {
    if (vblOwn_ < 0 || vblOwn_ > 2) return;  // 100 Hz, 200 Hz, Custom
    values_[size_t(paramIndex(Global::VblRate))] = float(preset >= 0 && preset <= 2 ? preset : vblOwn_);
}

void OfflineRender::restart() noexcept {
    started_ = finished_ = false;
    stop_ = -1;
    pending_ = -1;
}

int OfflineRender::loopEntry() const noexcept {
    if (playable_.empty()) return -1;
    const int restart = int(snapshot_->seq.songRestart);
    const auto it = std::lower_bound(playable_.begin(), playable_.end(), restart);
    return it == playable_.end() ? 0 : int(it - playable_.begin());
}

void OfflineRender::restartAtLoop() noexcept {
    const int at = loopEntry();
    restart();
    if (at <= 0) return;
    // Started by the engine from that entry, as songStep does it.
    pending_ = at;
    driver_->engine().seqPlayFrom(0, playable_[size_t(at)]);
    started_ = true;
}

bool OfflineRender::softClips() const noexcept { return softClipOn(values_); }

void OfflineRender::process(const ymengine::Outputs& out, uint32_t n) {
    log_.clear();
    // midi_ is kept between chunks (12 KB not cleared at each one, optimisation review 22/11/2026, O5): each event
    // used is written whole.
    auto& midi = midi_;
    size_t count = 0;
    // The first chunk starts the sequencer, at its first sample.
    if (!started_) {
        midi[count] = MidiEvent{};
        midi[count].command = UiCommand::SeqPlay;
        ++count;
        started_ = true;
    }
    if (midiClock_) {  // MIDI clock pulses at the tempo played
        const double bpm = std::max(1.0, driver_->engine().seqStatus().bpm > 0 ? driver_->engine().seqStatus().bpm
                                                                               : double(value(values_, Global::FreeTempo)));
        // 24 pulses per quarter note: a pulse every 60 × rate / (bpm × 24) samples, carried over between chunks.
        const double period = 60.0 * rate_ / (bpm * 24);
        while (nextPulse_ < double(position_ + n) && count < midi.size()) {
            MidiEvent& e = midi[count++];
            e = MidiEvent{};
            e.offset = uint32_t(std::max(0.0, nextPulse_ - double(position_)));
            e.size = 1;
            e.data = {0xF8, 0, 0};
            nextPulse_ += period;
        }
    }
    if (muted_) driver_->engine().setOutputMuted(true);  // (at each chunk: the driver may have a new engine)
    driver_->process(values_, std::span<const MidiEvent>(midi.data(), count), out, n, true, nullptr);
    // The Soft Clip, last: a protection beyond −1 dBFS, as the plugin applies it after its Output.
    if (!muted_ && softClip_ && softClipOn(values_)) {  // 16 to 64 ch only
        ymengine::softLimit(out.left, n);
        ymengine::softLimit(out.right, n);
    }
    pending_ = -1;
    // The first stop of the log, kept within the chunk.
    if (stop_ < 0)
        for (const Engine::SeqLogRecord& r : log_)
            if (r.op == '!') {  // the sequencer has stopped
                stop_ = int64_t(std::clamp<uint64_t>(r.sample, position_, position_ + n));
                break;
            }
}

uint32_t OfflineRender::render(const ymengine::Outputs& out, uint32_t n) {
    if (finished_) return 0;
    n = std::min(n, kChunk);
    if (n == 0) return 0;
    process(out, n);
    uint32_t valid = n;
    if (stop_ >= 0) {  // clean cut at the stop sample
        finished_ = true;
        valid = uint32_t(uint64_t(stop_) - position_);
    }
    position_ += valid;
    return valid;
}

uint32_t OfflineRender::renderRaw(const ymengine::Outputs& out, uint32_t n) {
    n = std::min(n, kChunk);
    if (n == 0) return 0;
    process(out, n);
    position_ += n;
    return n;
}

uint32_t OfflineRender::advance(uint32_t n) {
    // The sound dropped is not computed: the resamplers give silence (Engine::setOutputMuted; the exports of the
    // registers took 7 to 8 s on a demo song, those of MIDI up to 69 s; optimisation review, Indus 17/11/2026).
    muted_ = true;
    left_.resize(kChunk);
    right_.resize(kChunk);
    ymengine::Outputs out;
    out.left = left_.data();
    out.right = right_.data();
    return render(out, n);
}

std::optional<ProjectLength> measureProject(const ParamValues& values, const NonParamState& extras, bool song,
                                            const std::atomic<bool>& cancel) {
    constexpr uint32_t kRate = 8000, kFrame = kRate / 50;  // a frame of 50 Hz per call: the entries' starts to the frame
    OfflineRender r(song ? OfflineRender::Source::Song : OfflineRender::Source::Pattern, kRate, values, extras);
    ProjectLength out;
    constexpr uint32_t kNone = UINT32_MAX;
    out.starts.assign(size_t(std::max(r.songEntries(), 0)), kNone);
    const uint64_t cap = uint64_t(kOfflineMaxSeconds) * kRate;
    for (;;) {
        if (cancel.load(std::memory_order_relaxed) || r.position() > cap) return std::nullopt;
        const uint32_t frame = uint32_t(r.position() / kFrame);
        if (const int e = r.songEntry(); e >= 0 && size_t(e) < out.starts.size() && out.starts[size_t(e)] == kNone)
            out.starts[size_t(e)] = frame;
        // A mark each second: the entry, its step over its repeats, the pass.
        if (frame % 50 == 0 && frame / 50 == out.marks.size()) {
            ProjectLength::Mark m;
            if (r.songEntries() > 0) {
                const ymengine::Engine::SeqStatus st = r.engine().seqStatus();
                const auto& es = r.extras().seq.song.entries;
                if (st.playing && st.step >= 0 && st.songPos >= 0 && size_t(st.songPos) < es.size()) {
                    const auto& e = es[size_t(st.songPos)];
                    const int pat = std::clamp(e.pat, 0, ymseq::kPatterns - 1);
                    const int steps = e.kind == ymseq::SongKind::Pattern
                                          ? std::max(1, r.extras().seq.patterns[size_t(pat)].steps)
                                          : std::max(1, e.arg);
                    m = {st.songPos, std::max(0, st.songRep) * steps + st.step, std::max(0, st.songPass)};
                }
            }
            out.marks.push_back(m);
        }
        if (r.advance(kFrame) == 0) break;
    }
    out.frames = uint32_t(r.position() * 50 / kRate);
    // An entry never reached (past a stop): from the one before it.
    for (size_t i = 0; i < out.starts.size(); ++i)
        if (out.starts[i] == kNone) out.starts[i] = i > 0 ? out.starts[i - 1] : 0;
    if (const int l = r.loopEntry(); l > 0 && size_t(l) < out.starts.size()) out.loopFrame = out.starts[size_t(l)];
    out.vblRate = intValue(values, Global::VblRate);  // the cadence it was measured at (review)
    out.vblHz = intValue(values, Global::VblHz);
    return out;
}

}  // namespace stym::plugin
