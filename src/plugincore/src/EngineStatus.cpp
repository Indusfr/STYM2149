// STYM2149 — plugincore: engine status for the interface
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of EngineStatus.h: the loudness meter (ITU-R BS.1770) and EngineStatusTap, which captures the output
// after each block and publishes an EngineStatus about 30 times a second. Audio thread, without allocation, except
// prepare().
#include "plugincore/EngineStatus.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "plugincore/Mapping.h"

namespace stym::plugin {

// Audio thread stopped (StymProcessor::prepareToPlay): a publication every sampleRate / 30 samples, the editor's frame
// rate.
void EngineStatusTap::prepare(uint32_t sampleRate) noexcept {
    period_ = std::max<uint32_t>(1, sampleRate / 30);
    rate_ = sampleRate;
    liveRate_.store(sampleRate, std::memory_order_relaxed);
    liveBlock_.store(0, std::memory_order_relaxed);
    elapsed_ = 0;
    ring_.fill(0);
    sideRing_.fill(0);
    ringPos_ = 0;
    outPeak_.fill(0);
    loudness_.prepare(sampleRate);
}

// ------------------------------------------------------------------------------------------- loudness

void LoudnessMeter::prepare(uint32_t sampleRate) noexcept {
    const double fs = double(std::max<uint32_t>(sampleRate, 8000));
    constexpr double kPi = 3.14159265358979323846;
    // Stage 1, the head's high shelf (+4 dB above about 1.7 kHz); stage 2, the high pass of about 38 Hz.
    {
        // f0, gain, Q (and the 0.4996... exponent of vb): the analog prototype of BS.1770's K-weighting filters, as the
        // open-source meters (libebur128) derive them, so that the standard's 48 kHz coefficients come out exactly at
        // 48 kHz and are redesigned for any other rate by the bilinear transform.
        const double f0 = 1681.974450955533, g = 3.999843853973347, q = 0.7071752369554196;
        const double k = std::tan(kPi * f0 / fs), vh = std::pow(10.0, g / 20), vb = std::pow(vh, 0.4996667741545416);
        const double a0 = 1 + k / q + k * k;
        shelf_ = {(vh + vb * k / q + k * k) / a0, 2 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                  2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0};
    }
    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double k = std::tan(kPi * f0 / fs), a0 = 1 + k / q + k * k;
        pass_ = {1, -2, 1, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0};
    }
    zl_.fill(0);
    zr_.fill(0);
    blockLen_ = std::max<uint32_t>(1, uint32_t(fs / 10));
    inBlock_ = 0;
    acc_ = 0;
    ring_.fill(0);
    ringPos_ = filled_ = 0;
    hist_.fill(0);
    histE_.fill(0);
}

void LoudnessMeter::add(const float* left, const float* right, uint32_t n) noexcept {
    for (uint32_t i = 0; i < n; ++i) {
        const double l = pass_.run(shelf_.run(left[i], zl_[0], zl_[1]), zl_[2], zl_[3]);
        const double r = pass_.run(shelf_.run(right[i], zr_[0], zr_[1]), zr_[2], zr_[3]);
        acc_ += l * l + r * r;
        if (++inBlock_ < blockLen_) continue;
        ring_[size_t(ringPos_)] = acc_ / double(blockLen_);
        ringPos_ = (ringPos_ + 1) % kRing;
        filled_ = std::min(filled_ + 1, kRing);
        inBlock_ = 0;
        acc_ = 0;
        // A 400 ms block (75 % overlap) once 4 blocks of 100 ms are there: into the histogram above -70 LUFS.
        if (filled_ >= 4) {
            const double ms = sum(4) / 4;
            const float lu = loudness(ms);
            if (lu >= -70.0f) {
                const size_t b = size_t(std::clamp(int((lu + 70.0f) * 10.0f), 0, kBins - 1));
                hist_[b]++;
                histE_[b] += ms;
            }
        }
    }
}

double LoudnessMeter::sum(int blocks) const noexcept {
    double s = 0;
    for (int k = 1; k <= std::min(blocks, filled_); ++k) s += ring_[size_t((ringPos_ - k + kRing) % kRing)];
    return s;
}

float LoudnessMeter::loudness(double meanSquare) noexcept {
    if (!(meanSquare > 1e-12)) return kLufsSilent;
    return float(-0.691 + 10 * std::log10(meanSquare));
}

float LoudnessMeter::integrated() const noexcept {
    // The blocks above -70 LUFS give the relative gate, 10 LU under their loudness; the blocks above both give the
    // result.
    double e = 0, c = 0;
    for (int b = 0; b < kBins; ++b) {
        e += histE_[size_t(b)];
        c += hist_[size_t(b)];
    }
    if (c == 0) return kLufsSilent;
    const float gate = loudness(e / c) - 10.0f;
    e = c = 0;
    for (int b = std::max(0, int((gate + 70.0f) * 10.0f)); b < kBins; ++b) {
        e += histE_[size_t(b)];
        c += hist_[size_t(b)];
    }
    return c == 0 ? kLufsSilent : loudness(e / c);
}

void LoudnessMeter::merge(const LoudnessMeter& other) noexcept {
    for (int b = 0; b < kBins; ++b) {
        hist_[size_t(b)] += other.hist_[size_t(b)];
        histE_[size_t(b)] += other.histE_[size_t(b)];
    }
}

void LoudnessMeter::resetIntegrated() noexcept {
    hist_.fill(0);
    histE_.fill(0);
}

void EngineStatusTap::capture(ymengine::Engine& engine, const ParamValues& values, const float* left,
                           const float* right, uint32_t n, PlayerMeters* player) noexcept {
    for (uint32_t i = 0; i < n; ++i) {
        ring_[ringPos_] = 0.5f * (left[i] + right[i]);
        sideRing_[ringPos_] = 0.5f * (right[i] - left[i]);
        ringPos_ = (ringPos_ + 1) % kScopeSamples;
        outPeak_[0] = std::max(outPeak_[0], std::fabs(left[i]));
        outPeak_[1] = std::max(outPeak_[1], std::fabs(right[i]));
    }
    loudness_.add(left, right, n);
    // The live ring.
    const uint64_t w = liveWritten_.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < n; ++i) {
        const size_t k = size_t((w + i) & (kLiveRing - 1));
        liveMid_[k].store(0.5f * (left[i] + right[i]), std::memory_order_relaxed);
        liveSide_[k].store(0.5f * (right[i] - left[i]), std::memory_order_relaxed);
    }
    liveWritten_.store(w + n, std::memory_order_release);
    if (n > liveBlock_.load(std::memory_order_relaxed)) liveBlock_.store(n, std::memory_order_relaxed);
    // Publication when a period has passed, the remainder carried over; a block longer than a period still publishes
    // only once.
    elapsed_ += n;
    if (elapsed_ < period_) return;
    elapsed_ %= period_;
    publish(engine, values, player);
}

void EngineStatusTap::publish(ymengine::Engine& engine, const ParamValues& values, PlayerMeters* player) noexcept {
    EngineStatus& t = buffer_.back();
    t.serial = ++serial_;

    // The right side of a stereo track has its own fader, mute and solo with Link off.
    auto on = [&](int k, Track f) { return value(values, k, f) >= 0.5f; };
    auto apart = [&](int k) { return engine.trackStereo(k) && !on(k, Track::Link); };
    bool solo = false;
    for (int k = 0; k < kTracks; ++k) solo = solo || on(k, Track::Solo) || (on(k, Track::SoloR) && apart(k));
    auto side = [&](int k, Track level, Track mute, Track soloed) {
        return value(values, k, level) > 0 && !on(k, mute) && (!solo || on(k, soloed));
    };
    // A switched-off track sounds only when it is played live (the focused track, or routing by channel): its
    // LED lights as well, since the LED shows what is heard.
    auto audible = [&](int k) {
        return side(k, Track::Level, Track::Mute, Track::Solo) ||
               (apart(k) && side(k, Track::LevelR, Track::MuteR, Track::SoloR));
    };
    const int focus = std::clamp(intValue(values, Global::FocusTrack), 1, kTracks) - 1;

    // One pass over the voices: LEDs of the audible tracks, the most recent attack (Note readout) and the voices whose
    // envelope is drawn.
    t.active.fill(false);
    int newest = -1, drawnCount = 0;
    uint64_t newestAge = 0;
    std::array<std::pair<uint64_t, int>, ymengine::Engine::kVoices> drawn;  // age and index
    for (int i = 0; i < ymengine::Engine::kVoices; ++i) {
        const auto v = engine.voice(i);
        if (!v.on) continue;
        if (v.track >= 0 && v.track < kTracks && audible(v.track)) t.active[size_t(v.track)] = true;
        if (newest < 0 || v.age > newestAge) {
            newest = i;
            newestAge = v.age;
        }
        // The curve follows each note of the track, not their echo repeats, which restart an envelope at
        // each repeat (ninth DAW test, item 113).
        const bool own = v.tag != ymengine::VoiceTag::Echo;
        if (v.track == focus && own && !v.fading) drawn[size_t(drawnCount++)] = {v.age, i};
    }
    if (newest >= 0 && newestAge + 1 != lastAge_) {  // lastAge_: rank + 1 (0: no note seen)
        lastAge_ = newestAge + 1;
        ++noteSerial_;
        notePeriod_ = engine.voice(newest).notePeriod;
    }
    t.noteSerial = noteSerial_;
    t.notePeriod = notePeriod_;
    t.noteSounding = newest >= 0;
    // The newest kEnvPoints, newest first. Several points are polyphony: a monophonic track (Voicing Monophonic, or
    // any track of the 3-channel modes, one voice per channel) shows its newest note alone, though the one before may
    // still end its release (Indus, 24/10/2026 14:51).
    const bool mono = !studioMode(voiceMode(values)) || intValue(values, focus, Track::Voicing) == 1;
    const int shown = std::min(drawnCount, mono ? 1 : kEnvPoints);
    std::partial_sort(drawn.begin(), drawn.begin() + shown, drawn.begin() + drawnCount,
                      [](const auto& a, const auto& b) { return a.first > b.first; });
    t.envCount = uint8_t(shown);
    for (int k = 0; k < kEnvPoints; ++k) {
        EnvPoint& e = t.env[size_t(k)];
        e = {};
        if (k >= shown) continue;
        const auto v = engine.voice(drawn[size_t(k)].second);
        // Stage 0 (no ADSR running) shows as a sustain at full level.
        e.stage = int8_t(v.adsrStage ? v.adsrStage : 3);
        e.level = v.adsrStage ? float(v.adsrNow) : 1.0f;
    }
    t.seq = engine.seqStatus();
    t.arpStep = int8_t(engine.arpStep());
    // The table of the focused track's newest note.
    t.ornStep = t.ornNoiseStep = t.ornVolStep = -1;
    t.ornRelease = false;
    t.ornIns = 0;
    t.ornBank = 0;
    t.ornBankStep = -1;
    if (drawnCount > 0) {
        int best = drawn[0].second;
        for (int k = 1; k < drawnCount; ++k)
            if (engine.voice(drawn[size_t(k)].second).age > engine.voice(best).age) best = drawn[size_t(k)].second;
        const auto v = engine.voice(best);
        t.ornStep = int16_t(v.ornStep);
        t.ornNoiseStep = int16_t(v.ornNoiseStep);
        t.ornVolStep = int16_t(v.ornVolStep);
        t.ornRelease = v.ornRelease;
        t.ornIns = uint16_t(v.ins);
        t.ornBank = uint8_t(v.bankTable);
        t.ornBankStep = int16_t(v.bankStep);
    }
    // The rings start at their write position: copied in two parts, oldest sample first.
    const auto split = ring_.begin() + ringPos_;
    std::copy(split, ring_.end(), t.scope.begin());
    std::copy(ring_.begin(), split, t.scope.begin() + (ring_.end() - split));
    std::copy(sideRing_.begin() + ringPos_, sideRing_.end(), t.scopeSide.begin());
    std::copy(sideRing_.begin(), sideRing_.begin() + ringPos_, t.scopeSide.begin() + (ring_.end() - split));
    t.outPeak = outPeak_;
    outPeak_.fill(0);
    if (lufsReset_.exchange(false, std::memory_order_acq_rel)) loudness_.resetIntegrated();
    t.lufsM = loudness_.momentary();
    t.lufsS = loudness_.shortTerm();
    t.lufsI = loudness_.integrated();
    engine.takeMeters(meters_);
    t.peak = meters_.peak;
    t.peakR = meters_.peakR;
    t.panL = meters_.panL;
    t.panR = meters_.panR;
    bool playerScopes = false;
    if (player) {  // what the YM/MOD Player plays takes the engine's place in the outputs
        playerScopes = player->heard && player->scopes;
        if (player->heard) {
            t.peak = player->peak;
            t.peakR = player->peakR;
            t.panL = player->panL;
            t.panR = player->panR;
        }
        // The DMA sound alone.
        t.dmaPoints = player->dmaPoints;
        if (player->dmaPoints == kScopeSamples) {
            const size_t at = player->tap.pos % size_t(kScopeSamples), rest = size_t(kScopeSamples) - at;
            for (size_t i = 0; i < size_t(kScopeSamples); ++i) {
                const size_t k = i < rest ? at + i : i - rest;
                t.dmaScope[i] = player->dmaMid[k] * player->dmaGain;
                t.dmaSide[i] = player->dmaSide[k] * player->dmaGain;
            }
        } else if (player->dmaPoints > 0) {
            std::copy_n(player->dmaMid.begin(), player->dmaPoints, t.dmaScope.begin());
            std::copy_n(player->dmaSide.begin(), player->dmaPoints, t.dmaSide.begin());
        }
        player->reset();
    }
    t.reduction = meters_.reduction;  // compressor gain reduction meters
    t.masterReduction = meters_.masterReduction;
    t.fxIn = meters_.fxIn;  // Track FX in/out peaks
    t.fxOut = meters_.fxOut;
    t.fxCells = meters_.fxCells;
    t.masterIn = meters_.masterIn;  // Master FX meters
    t.sampleRate = rate_;
    t.masterOut = meters_.masterOut;
    t.limiterReduction = meters_.limiterReduction;
    t.bandReduction = meters_.bandReduction;
    // The tracks' oscilloscopes: those of what the Player plays while it is heard, the engine's otherwise.
    const bool fromPlayer = playerScopes;
    const size_t pos = fromPlayer ? player->scopePos : meters_.scopePos;
    auto oldestFirst = [pos](const auto& from, auto& to) {
        std::copy(from.begin() + std::ptrdiff_t(pos), from.end(), to.begin());
        std::copy(from.begin(), from.begin() + std::ptrdiff_t(pos), to.end() - std::ptrdiff_t(pos));
    };
    for (int k = 0; k < kTracks; ++k) {
        oldestFirst(fromPlayer ? player->scope[size_t(k)] : meters_.scope[size_t(k)], t.trackScope[size_t(k)]);
        oldestFirst(fromPlayer ? player->side[size_t(k)] : meters_.side[size_t(k)], t.trackSide[size_t(k)]);
    }
    t.trackFullOf = int8_t(engine.focusScope(t.trackFull.data(), kScopeSamples));
    t.dmaSlots = engine.dmaPlayingSlots();
    t.digiPreview = int16_t(engine.digidrumPreviewSlot());
    t.dmaPreview = int16_t(engine.dmaPreviewSlot());
    t.digiPreviewFrame = engine.digidrumPreviewFrame();
    t.dmaPreviewFrame = engine.dmaPreviewFrame();
    for (int k = 0; k < kTracks; ++k) t.program[size_t(k)] = uint8_t(engine.program(k));
    t.manualCut = engine.manualCuts();
    buffer_.publish();
}

// ------------------------------------------------------------------------------------------- Live ring
void EngineStatusTap::readLive(uint64_t end, float* mid, float* side, uint32_t n) const noexcept {
    for (uint32_t i = 0; i < n; ++i) {
        const uint64_t at = end - n + i;  // (wraps below 0 when end < n: zeros)
        if (end < n && i < n - end) {
            mid[i] = side[i] = 0;
            continue;
        }
        const size_t k = size_t(at & (kLiveRing - 1));
        mid[i] = liveMid_[k].load(std::memory_order_relaxed);
        side[i] = liveSide_[k].load(std::memory_order_relaxed);
    }
}

bool LiveScope::update(const EngineStatusTap& tap, double nowMs, EngineStatus& t, bool refill) noexcept {
    const uint64_t w = tap.liveWritten();
    const uint32_t rate = tap.liveRate();
    const double dt = std::clamp(nowMs - atMs_, 0.0, 1000.0);
    atMs_ = nowMs;
    if (rate == 0 || w == 0) return false;
    if (dt <= 0 && head_ >= 0) {  // the same instant (a frame drawn again): the same trace
        if (refill) tap.readLive(end_, t.scope.data(), t.scopeSide.data(), uint32_t(kScopeSamples));
        return false;
    }
    // One block of the host behind, and 10 ms: the samples the head reads are always written.
    const double target = double(w) - double(tap.liveBlock()) - rate * 0.010;
    if (head_ < 0 || std::fabs(target - head_) > rate * 0.15) {
        head_ = target;  // the start, a stop, a jump: at once
    } else {
        head_ += dt * rate / 1000.0;
        head_ += (target - head_) * 0.05;
    }
    head_ = std::clamp(head_, 0.0, double(w));
    const uint64_t end = uint64_t(head_);
    const bool moved = end != end_;
    end_ = end;
    if (moved || refill) tap.readLive(end, t.scope.data(), t.scopeSide.data(), uint32_t(kScopeSamples));
    return moved;
}

}  // namespace stym::plugin
