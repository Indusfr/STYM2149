// STYM2149 — ymengine: voice engine
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// API of the engine; the state and the render are in EngineImpl.h, the playback of the tracks in Sequencer.cpp.
#include <limits>

#include "EngineImpl.h"

namespace stym::ymengine {

// ======================================================================================================
// The ST trackers' volume table: 256 levels from the three channels at volume 0 to the three at 15, evenly
// spaced in the chip's measured mixing table (where the channels do not add linearly), each played by the volumes
// whose mix comes nearest; computed once.
const std::array<std::array<uint8_t, 3>, 256>& ymMixTable() noexcept {
    static const std::array<std::array<uint8_t, 3>, 256> table = [] {
        std::array<std::array<uint8_t, 3>, 256> t{};
        auto mixOf = [](int a, int b, int c) {  // fixed volume v → level 2v + 1 (Ym2149)
            return double(ymcore::tables::kMixTable[size_t((2 * a + 1) | (2 * b + 1) << 5 | (2 * c + 1) << 10)]);
        };
        const double low = mixOf(0, 0, 0), high = mixOf(15, 15, 15);
        for (int i = 0; i < 256; ++i) {
            const double want = low + (high - low) * i / 255.0;
            double err = std::numeric_limits<double>::infinity();
            for (int a = 15; a >= 0; --a)
                for (int b = a; b >= 0; --b)
                    for (int c = b; c >= 0; --c)
                        if (const double e = std::fabs(mixOf(a, b, c) - want); e < err) {
                            err = e;
                            t[size_t(i)] = {uint8_t(a), uint8_t(b), uint8_t(c)};
                        }
        }
        return t;
    }();
    return table;
}

Engine::Engine() : impl_(std::make_unique<Impl>()) {
    impl_->tracks[0].mix.enabled = true;  // the prototype activates track 1
    impl_->panStep.fill(std::numeric_limits<double>::quiet_NaN());
    impl_->stepInsert.fill(std::numeric_limits<double>::quiet_NaN());  // NaN: no FX/SND step value, the track's
    impl_->stepSend.fill(std::numeric_limits<double>::quiet_NaN());
    impl_->refreshLive();
}

Engine::~Engine() = default;

void Engine::prepare(const EngineConfig& config) {
    Impl& m = *impl_;
    m.config = config;
    const ymcore::RenderConfig& rc = config.render;
    // Level of one channel alone (the mixing table of the model, channels B and C at 0), normalised to index 31.
    const uint16_t* mix = ymcore::tables::mixTable(rc.chip.mix);
    const double top = mix[31];
    for (int i = 0; i < 32; ++i) m.tab1[size_t(i)] = mix[i] / top;
    for (size_t vol = 0; vol < m.subTab.size(); ++vol)  // sub-oscillator
        for (size_t k = 0; k < 64; ++k) m.subTab[vol][k] = m.tab1[k & 31] + ((k & 32) ? m.tab1[2 * vol + 1] : 0.0);
    // A chip renders its mixing table / 32768 (ChipRenderer::render): gain3 brings it to the unit of tab1.
    m.gain3 = 32768.0 / top;
    m.masterUnit = top / double(mix[32 * 32 * 32 - 1]);  // three channels at 31: 1
    (void)ymMixTable();  // computed here rather than on the audio thread
    // 32-channel mode: buses and outputs.
    // One sinc table for every bus of the engine (the same configuration): computed once, shared by the
    // others (TickStreamOutput::prepareLike), or a reactivation of 64 tracks computes it 68 times.
    m.outL.prepare(rc);
    m.outR.prepareLike(m.outL);
    // Internal steps of one render slice (kChunk samples), with a margin for the steps that the output chain asks
    // ahead (TickStreamOutput::ticksNeeded); the bus buffers hold twice as much, unread steps kept at their head.
    const double step = rc.chip.clock.hz() / 8 / rc.hostRate;
    const size_t cap = size_t(std::ceil(step * kChunk)) + 4 * size_t(std::ceil(step)) + 64;
    m.dL.assign(cap, 0);
    m.dR.assign(cap, 0);
    m.sL.assign(cap, 0);
    m.sR.assign(cap, 0);
    m.bufL.assign(2 * cap, 0);
    m.bufR.assign(2 * cap, 0);
    // Delay: send buses with the same chain, their output, the lines.
    m.outSL.prepareLike(m.outL);
    m.outSR.prepareLike(m.outL);
    m.dSL.assign(cap, 0);
    m.dSR.assign(cap, 0);
    m.sSL.assign(cap, 0);
    m.sSR.assign(cap, 0);
    m.bufSL.assign(2 * cap, 0);
    m.bufSR.assign(2 * cap, 0);
    m.sendL.assign(kChunk, 0);
    m.sendR.assign(kChunk, 0);
    m.delay.prepare(rc.hostRate);
    m.fx.prepare(rc.hostRate);
    m.sendFx.allowPreDelay();  // the send bus's Reverb has a pre-delay line
    m.sendFx.prepare(rc.hostRate);  // the send bus
    m.sendFxB.allowPreDelay();
    m.sendFxB.prepare(rc.hostRate);
    m.strip.prepare(rc.hostRate);
    for (auto* b : {&m.sendBL, &m.sendBR, &m.retL, &m.retR, &m.cmpL, &m.cmpR}) b->assign(kChunk, 0);
    m.busL.assign(kChunk, 0);
    m.busR.assign(kChunk, 0);
    // Effects of the tracks: a bus like the left and right ones per track (the resampler's table shared),
    // their chains of effects.
    for (Impl::Tap& p : m.taps) {
        p.outL.prepareLike(m.outL);
        p.outR.prepareLike(m.outR);
        for (auto* d : {&p.dL, &p.dR, &p.sL, &p.sR}) d->assign(cap, 0);
        for (auto* b : {&p.bufL, &p.bufR}) b->assign(2 * cap, 0);
    }
    for (auto& f : m.trackFx) {
        f.borrowLines();  // their Flanger, Tape, Chorus and Reverb lines lent from linePools (OA15)
        f.prepare(rc.hostRate);
    }
    for (size_t i = 0; i < m.linePools.size(); ++i) {
        Impl::LinePool& pool = m.linePools[i];
        pool.size = m.trackFx[0].linesSize(detail::FxChain::kLentBlocks[i]);
        pool.mem.reset(new float[size_t(Impl::kLinePool) * pool.size]);  // not written: each set cleared when lent
        pool.used = 0;
        pool.slot.fill(-1);
    }
    m.tapL.assign(kChunk, 0);
    m.dryL.assign(kChunk, 0);
    m.dryR.assign(kChunk, 0);
    m.tapR.assign(kChunk, 0);
    // the delay lines of the tracks (kFxDelayMaxMs and a little more, a power of 2) and the compressors' keys.
    m.delayRing = 1;
    // At most kFxLineRateMax: above it, the longest delay shrinks (FxChain clamps the time to the ring).
    const double lineRate = std::min(double(rc.hostRate), kFxLineRateMax);
    while (m.delayRing < uint32_t(lineRate * kFxDelayMaxMs / 1000) + 8) m.delayRing <<= 1;
    m.delayPool.assign(size_t(2 * Impl::kDelayPool) * m.delayRing, 0);
    for (int k = 0; k < kTracks; ++k) m.returnDelay(k);
    m.keyBuf.assign(size_t(kTracks) * kChunk, 0);
    // Separate outputs: mono bus (32-channel) and chip copies (3-channel) of the requested tracks only.
    m.trackMask = config.trackOutputs;
    for (int t = 0; t < kTracks; ++t) {
        const bool on = m.trackOut(t);
        m.dT[size_t(t)].assign(on ? cap : 0, 0);
        m.sT[size_t(t)].assign(on ? cap : 0, 0);
        m.bufT[size_t(t)].assign(on ? 2 * cap : 0, 0);
        if (on) m.outT[size_t(t)].prepareLike(m.outL);
        if (on && t < Impl::kShadows) m.shadow[size_t(t)].prepare(rc);
    }
    m.scratch.assign(m.trackMask ? kChunk : 0, 0);
    // DMA voices in 3-channel mode: output of the buses before they are added to the chips.
    m.pcmHostL.assign(kChunk, 0);
    m.pcmHostR.assign(kChunk, 0);
    for (auto* f : {&m.dmaLpL, &m.dmaLpR}) {
        f->prepare(rc.hostRate);
        f->setRate(kDmaRateHz[2]);  // until a DMA voice starts
    }
    // The buses of the further STE, like the main ones.
    for (Impl::SteBus& b : m.steBus) {
        b.outL.prepareLike(m.outL);
        b.outR.prepareLike(m.outL);
        for (auto* d : {&b.dL, &b.dR, &b.sL, &b.sR}) d->assign(cap, 0);
        for (auto* v : {&b.bufL, &b.bufR}) v->assign(2 * cap, 0);
        b.hostL.assign(kChunk, 0);
        b.hostR.assign(kChunk, 0);
        for (auto* f : {&b.lpL, &b.lpR}) {
            f->prepare(rc.hostRate);
            f->setRate(kDmaRateHz[2]);
        }
    }
    // 3-channel modes.
    // Each chip on its machine's clock and chain.
    m.prepareMachines();
    for (int k = 0; k < kMaxChips; ++k) {
        ymcore::RenderConfig rc = m.rcOf(k);
        rc.side = true;  // the YM voices in stereo: worked out only while a pan is set
        m.chips[size_t(k)].prepare(rc);
    }
    if (config.perMachine) {  // the outputs of the layout of the configuration on their machine's chain
        const VoiceMode lm = config.layoutMode;
        const int ls = config.layoutSte;
        const int c0 = std::max(0, steChip(lm, ls, 0));
        m.outL.rechain(m.chainOf(c0));
        m.outR.rechain(m.chainOf(c0));
        for (int r = 1; r < kMaxSte; ++r)
            if (const int c = steChip(lm, ls, r); c >= 0) {
                m.steBus[size_t(r - 1)].outL.rechain(m.chainOf(c));
                m.steBus[size_t(r - 1)].outR.rechain(m.chainOf(c));
            }
        for (int t = 0; t < kTracks; ++t) {
            const TrackRole role = trackRole(lm, ls, t);
            if (!m.trackOut(t) || role.chip <= 0) continue;
            if (role.dma()) m.outT[size_t(t)].rechain(m.chainOf(role.chip));
            else if (t < Impl::kShadows) m.shadow[size_t(t)].prepare(m.rcOf(role.chip));
        }
    }
    // The focused track at the host rate: its bus as the main one's, after the main one's chain is set.
    m.dF.assign(cap, 0);
    m.bufF.assign(2 * cap, 0);
    m.outF.prepareLike(m.outL);
    m.focusHost.assign(kChunk, 0);
    m.scratchF.assign(kChunk, 0);
    m.clearFocus();
    m.chipBuf.assign(kChunk, 0);
    m.ymSide.assign(kChunk, 0);
    m.chipSide.assign(kChunk, 0);
    m.chipLevels.assign(kChunk, 0);
    // Mixer meters: buckets of the steps of a render and of those computed ahead (32-channel), points of a render
    // (3-channel).
    for (auto& d : m.meterD) d.assign(size_t(std::ceil(2.0 * double(cap) / m.meterTickStep())) + 3, 0);
    for (auto& d : m.meterDD) d.assign(m.meterD[0].size(), 0);
    m.meterTickInv = 1.0 / m.meterTickStep();
    m.bucketStart.assign(m.meterD[0].size() + 1, 0);
    m.meterAt.assign(size_t(std::ceil(kChunk / m.meterSampleStep())) + 2, 0);
    m.mfpMap = MfpClockMap(rc.chip.clock);
    m.kit.build(m.kitParams, m.vblMilli(), rc.chip.clock);
    // The tone of the setting on chip 0, kept on the others.
    m.toneBass[0] = m.setBass[0] = rc.board.bassDb;
    m.toneTreble[0] = m.setTreble[0] = rc.board.trebleDb;
    m.prepared = true;
    m.forEachBoard([&](auto& o) { o.setToneGlide(m.toneGlideMs); });
    m.refreshTones();
    reset();
}

void Engine::reset() noexcept {
    Impl& m = *impl_;
    m.killAll();
    m.dmaLpL.reset();
    m.dmaLpR.reset();
    for (Impl::SteBus& b : m.steBus) {
        b.lpL.reset();
        b.lpR.reset();
    }
    for (int i = 0; i < kVoices; ++i) m.vch[size_t(i)].reset(m.config.render.chip.noise, true);
    m.samples = 0;
    m.qFrom = 0;
    m.restartTimeline();
    m.eventCount = 0;
    m.extraMuteAsked = m.extraMute;  // a MuteExtra dropped with the events is asked again (R34)
    m.heldCount = 0;
    m.arp = ArpState{};
    m.arpRng = ProtoXorshift{};
    // Draws of the plugin from the seed of the configuration (a zero state would stay zero); the jitter has its own
    // sequence, from the same seed.
    m.rng.s = m.config.seed ? m.config.seed * 0x9E3779B97F4A7C15ull : 0x9E3779B97F4A7C15ull;
    m.jitter.configure(cpuCyclesToYmMaster(m.global.irqJitterCpuCycles), m.config.seed + 0x51u);
    m.stamp = 0;
    m.bend.fill(0);
    m.wheel.fill(0);
    m.press.fill(0);
    m.mpe.fill({});
    m.program.fill(0);
    m.arpWasEnabled = m.arpEnabled();
    m.resetSeq();
    m.refreshLive();
}

void Engine::setTempoScale(double scale) noexcept { impl_->tempoScale = std::clamp(scale, 0.25, 4.0); }
void Engine::setTempoCurve(double bpm) noexcept { impl_->curveBpm = bpm > 0 ? std::clamp(bpm, 1.0, 999.0) : 0.0; }
void Engine::setSpeedCurve(int ticks) noexcept { impl_->curveSpeed = ticks > 0 ? std::min(ticks, kSpeedMax) : 0; }

void Engine::setGlobal(const GlobalParams& given) noexcept {
    Impl& m = *impl_;
    // An STE of the 3-channel modes has one DMA track; eight that the 68000 mixes with DMA Mix (kSteMix), or
    // when mixed for the YM.
    GlobalParams g = given;
    if (g.ymMix > 0) g.ste |= kSteMix;
    if (!steMixFits(g.mode)) g.ste &= ~kSteMix;  // (studio modes; no room for its eight tracks from 15 PSGs on)
    // The machine changes the tracks played (DMA tracks in 3-channel mode): like a change of mode.
    // Mixed for the YM or not: the DMA tracks change their output.
    const bool modeChanged = g.mode != m.global.mode || g.ste != m.global.ste || (g.ymMix > 0) != (m.global.ymMix > 0);
    const uint32_t vblWas = m.vblMilli();
    const uint32_t vblNow = g.vblMilliHz ? std::clamp<uint32_t>(g.vblMilliHz, 1, 1000000)
                                         : std::clamp<uint32_t>(g.vblHz, 1, 1000) * 1000;
    const bool vblChanged = vblNow != vblWas;
    const bool jitterChanged = g.irqJitterCpuCycles != m.global.irqJitterCpuCycles;
    // Sequencer clock changed during playback: stop at the next block (the new clock starts again).
    if (g.seqClock != m.global.seqClock) m.clockChanged = true;
    if (!g.sequencer && m.global.sequencer) m.clockChanged = true;  // Synth view: the playback stops
    if (g.speed != m.global.speed) m.seq.speed = std::clamp<int>(g.speed, 1, kSpeedMax);  // Ticks: replaces Sxx
    if (g.tempo != m.global.tempo) m.seq.cmdBpm = 0;  // BPM: replaces Txx
    const BendTarget bentWas = m.global.bendTarget;
    m.global = g;
    m.global.vblHz = std::clamp<uint32_t>(g.vblHz, 1, 1000);
    // The cadence played (59.96 Hz NTSC, 71.2 Hz Mono); a GlobalParams without it plays its whole vblHz.
    m.global.vblMilliHz = vblNow;
    m.global.ymMixHz = std::clamp(g.ymMixHz, kYmMixHzMin, kYmMixHzMax);
    if (uint8_t(g.ymTable) >= kYmTableCount) m.global.ymTable = YmTable::Computed;  // unknown ST table
    if (modeChanged && m.prepared) {
        // The voices do not survive a change of mode (the voice → channel mapping changes).
        m.killAll();
        m.restartTimeline();
        m.refreshTones();  // the tracks of each machine moved
    }
    if (vblChanged) {
        if (m.prepared) m.rebuildKit();
        for (Voice& v : m.voices)
            if (v.on && v.vblOn) {  // new cadence from the next frame on
                v.vblStart = v.nextVbl;
                v.vblIndex = 0;
                v.vblMilli = m.vblMilli();
                v.pos16Base = v.pos16Rel = -1;
            }
    }
    if (jitterChanged) m.jitter.configure(cpuCyclesToYmMaster(g.irqJitterCpuCycles), m.config.seed + 0x51u);
    if (m.prepared) {
        // MIDI expression: the sounding notes follow a new target of the bend (their pitch let go of or taken
        // up again) and start their frames for a new target of the wheel or the pressure.
        const uint64_t c = m.eventCycle();
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = m.voices[size_t(i)];
            if (!v.on) continue;
            if (bentWas != g.bendTarget && v.track >= 0) {
                const double b = m.bend[size_t(v.track)];
                const double d = (g.bendTarget == BendTarget::Pitch ? b : 0) - (bentWas == BendTarget::Pitch ? b : 0);
                if (d != 0) {
                    m.bendVoice(v, d, c);
                    m.touch(i, c);
                }
            }
            if (m.expressive(v)) m.startFrames(v, c);
        }
    }
    m.refreshLive();
}

const GlobalParams& Engine::global() const noexcept { return impl_->global; }

void Engine::setTrack(int track, const TrackParams& t) noexcept {
    if (track < 0 || track >= kTracks) return;
    Impl& m = *impl_;
    const bool off = m.tracks[size_t(track)].mix.enabled && !t.mix.enabled;
    m.tracks[size_t(track)] = t;
    m.refreshLive();
    if (off && m.prepared) m.laneOff(track, m.eventCycle());  // track switched off: its sequencer notes stop
}

const TrackParams& Engine::track(int track) const noexcept {
    return impl_->tracks[size_t(std::clamp(track, 0, kTracks - 1))];
}

void Engine::setTrackMix(uint32_t offset, int track, const TrackMix& mix) noexcept {
    if (track < 0 || track >= kTracks) return;
    if (Event* e = impl_->push(offset, EventType::Mix, track, 0, 0)) e->mix = mix;
}

void Engine::setKit(const KitParams& kit) noexcept {
    Impl& m = *impl_;
    m.kitParams = kit;
    m.rebuildKit();
}

const KitParams& Engine::kit() const noexcept { return impl_->kitParams; }

void Engine::setUserSample(int slot, std::span<const uint8_t> nibbles) {
    if (slot < 0 || slot >= kDigidrumSlotsMax) return;
    std::vector<uint8_t>& own = impl_->userOwn[size_t(slot)];
    own.resize(nibbles.size());
    for (size_t i = 0; i < own.size(); ++i) own[i] = uint8_t(std::min<int>(nibbles[i], 15));
    shareUserSample(slot, own);
}

void Engine::shareUserSample(int slot, std::span<const uint8_t> nibbles) noexcept {
    if (slot < 0 || slot >= kDigidrumSlotsMax) return;
    Impl& m = *impl_;
    m.user[size_t(slot)] = nibbles.first(std::min<size_t>(nibbles.size(), UINT32_MAX));
    m.stopSlot(Generator::Digidrum, slot);  // their values have changed
}

void Engine::shareDigidrumSource(int slot, std::span<const int8_t> source) noexcept {
    if (slot < 0 || slot >= kDigidrumSlotsMax) return;
    impl_->userSource[size_t(slot)] = source.first(std::min<size_t>(source.size(), UINT32_MAX));
}

std::span<const uint8_t> Engine::userSample(int slot) const noexcept {
    return slot >= 0 && slot < kDigidrumSlotsMax ? impl_->user[size_t(slot)] : std::span<const uint8_t>{};
}

void Engine::setDigidrumSlot(int slot, const DigidrumSlot& s) noexcept {
    if (slot < 0 || slot >= kDigidrumSlotsMax) return;
    DigidrumSlot d = s;
    d.rateHz = std::isfinite(s.rateHz) ? std::clamp(s.rateHz, kDigidrumRateMin, kDigidrumRateMax) : kDigidrumRate;
    d.root = uint8_t(std::min<int>(s.root, 127));
    d.cents = std::isfinite(s.cents) ? std::clamp(s.cents, -kDigidrumCentsMax, kDigidrumCentsMax) : 0.0;
    d.start = d.end > 0 ? std::min(s.start, d.end) : s.start;  // End 0: to the end of the sample
    d.rest = uint8_t(std::min<int>(s.rest, 15));
    d.channel = uint8_t(std::min<int>(s.channel, kDigidrumChannelTrack));
    impl_->digiSlots[size_t(slot)] = d;
}

const DigidrumSlot& Engine::digidrumSlot(int slot) const noexcept {
    return impl_->digiSlots[size_t(std::clamp(slot, 0, kDigidrumSlotsMax - 1))];
}

// The right side's mixer no longer depends on the sample: a slot going from mono to stereo changes nothing
// there.
void Engine::setDma(const DmaParams& p) noexcept { impl_->dmaBank.setParams(p); }
const DmaParams& Engine::dma() const noexcept { return impl_->dmaBank.params(); }
void Engine::setDmaSample(int slot, std::span<const int8_t> bytes) {
    if (slot < 0 || slot >= kDmaSlotsMax) return;
    impl_->dmaBank.setSample(slot, bytes);
    impl_->stopSlot(Generator::Dma, slot);  // their bytes have changed
}
void Engine::shareDmaSample(int slot, std::span<const int8_t> bytes) noexcept {
    if (slot < 0 || slot >= kDmaSlotsMax) return;
    impl_->dmaBank.share(slot, bytes);
    impl_->stopSlot(Generator::Dma, slot);
}
std::span<const int8_t> Engine::dmaSample(int slot) const noexcept { return impl_->dmaBank.bytes(slot); }

void Engine::noteOn(uint32_t offset, int note, int velocity, int track, int channel) noexcept {
    if (note < 0 || note > 127 || track >= kTracks) return;
    if (velocity <= 0) {
        noteOff(offset, note, track, channel);
        return;
    }
    const double ch = std::clamp(channel, 0, Impl::kMpeChannels - 1);  // MPE member channel in value
    if (Event* e = impl_->push(offset, EventType::NoteOn, note, std::min(velocity, 127), ch))
        e->track = int16_t(std::max(track, -1));
}
void Engine::noteOff(uint32_t offset, int note, int track, int channel) noexcept {
    if (note < 0 || note > 127 || track >= kTracks) return;
    const double ch = std::clamp(channel, 0, Impl::kMpeChannels - 1);
    if (Event* e = impl_->push(offset, EventType::NoteOff, note, 0, ch)) e->track = int16_t(std::max(track, -1));
}
void Engine::drumPad(uint32_t offset, int pad, int velocity, int track) noexcept {
    if (pad < 0 || pad >= kDrumPads || track >= kTracks) return;
    if (velocity <= 0) {
        drumPadOff(offset, pad);
        return;
    }
    if (Event* e = impl_->push(offset, EventType::DrumPad, pad, std::min(velocity, 127), 0))
        e->track = int16_t(std::max(track, -1));
}
void Engine::drumPadOff(uint32_t offset, int pad) noexcept {
    if (pad >= 0 && pad < kDrumPads) impl_->push(offset, EventType::DrumPadOff, pad, 0, 0);
}
void Engine::pitchBend(uint32_t offset, double semitones, int track) noexcept {
    if (track >= kTracks) return;
    if (Event* e = impl_->push(offset, EventType::Bend, 0, 0, semitones)) e->track = int16_t(std::max(track, -1));
}
void Engine::modWheel(uint32_t offset, double amount, int track) noexcept {
    if (track >= kTracks) return;
    if (Event* e = impl_->push(offset, EventType::Wheel, 0, 0, std::clamp(amount, 0.0, 1.0)))
        e->track = int16_t(std::max(track, -1));
}
void Engine::channelPressure(uint32_t offset, double amount, int track) noexcept {
    if (track >= kTracks) return;
    if (Event* e = impl_->push(offset, EventType::Pressure, 0, 0, std::clamp(amount, 0.0, 1.0)))
        e->track = int16_t(std::max(track, -1));
}
void Engine::notePressure(uint32_t offset, int note, double amount, int track) noexcept {
    if (note < 0 || note > 127 || track >= kTracks) return;
    if (Event* e = impl_->push(offset, EventType::NotePressure, note, 0, std::clamp(amount, 0.0, 1.0)))
        e->track = int16_t(std::max(track, -1));
}
void Engine::mpeBend(uint32_t offset, int channel, double semitones) noexcept {
    if (channel < 1 || channel >= Impl::kMpeChannels) return;
    impl_->push(offset, EventType::MpeBend, channel, 0, std::clamp(semitones, -96.0, 96.0));
}
void Engine::mpePressure(uint32_t offset, int channel, double amount) noexcept {
    if (channel < 1 || channel >= Impl::kMpeChannels) return;
    impl_->push(offset, EventType::MpePressure, channel, 0, std::clamp(amount, 0.0, 1.0));
}
void Engine::mpeSlide(uint32_t offset, int channel, double amount) noexcept {
    if (channel < 1 || channel >= Impl::kMpeChannels) return;
    impl_->push(offset, EventType::MpeSlide, channel, 0, std::clamp(amount, 0.0, 1.0));
}
void Engine::programChange(uint32_t offset, int program, int track) noexcept {
    if (program < 0 || program > kInstruments || track >= kTracks) return;
    if (Event* e = impl_->push(offset, EventType::Program, program, 0, 0)) e->track = int16_t(std::max(track, -1));
}
void Engine::allNotesOff(uint32_t offset) noexcept { impl_->push(offset, EventType::AllOff, 0, 0, 0); }
void Engine::releaseManual(uint32_t offset) noexcept { impl_->push(offset, EventType::ManualOff, 0, 0, 0); }
void Engine::releaseKeys(uint32_t offset) noexcept { impl_->push(offset, EventType::KeysOff, 0, 0, 0); }
void Engine::releaseForPlayer(uint32_t offset) noexcept { impl_->push(offset, EventType::PlayerStart, 0, 0, 0); }
void Engine::midiClock(uint32_t offset) noexcept { impl_->push(offset, EventType::MidiClock, 0, 0, 0); }
void Engine::midiStart(uint32_t offset) noexcept { impl_->push(offset, EventType::MidiStart, 0, 0, 0); }
void Engine::midiStop(uint32_t offset) noexcept { impl_->push(offset, EventType::MidiStop, 0, 0, 0); }
void Engine::midiContinue(uint32_t offset) noexcept { impl_->push(offset, EventType::MidiContinue, 0, 0, 0); }
void Engine::midiSongPosition(uint32_t offset, int sixteenths) noexcept {
    impl_->push(offset, EventType::MidiSongPosition, std::clamp(sixteenths, 0, 16383), 0, 0);
}

void Engine::setInstruments(const InstrumentBank* bank) noexcept { impl_->instruments = bank; }
void Engine::setAudition(const Instrument* ins) noexcept { impl_->audition = ins; }

void Engine::setSequence(const SeqData* data) noexcept {
    Impl& m = *impl_;
    m.seqData = data;
    m.songFirst = -1;
    if (data)
        for (size_t i = 0; i < data->song.size(); ++i)
            if (data->song[i].kind != SeqSongKind::Loop) {
                m.songFirst = int(i);
                break;
            }
    // Host sync: the position comes from the host; patterns or Song changed, the sequencer is put back on the step
    // played (beyond the end of a playback without loop: stopped until the host comes back).
    if (m.global.seqClock == SeqClock::Host && m.seq.on) {
        if (!m.locateTo(m.seq.stepAbs)) {
            const int64_t at = m.seq.stepAbs;
            m.seqHalt(m.eventCycle());
            m.seq.parkedAt = std::max<int64_t>(0, at);
        }
        return;
    }
    // Length of the pattern played changed: the current step is kept (seq message of the prototype).
    const int len = m.patternSteps(m.seq.pattern);
    if (len == m.seq.len) return;
    if (m.seq.on && m.seq.stepAbs >= 0) {
        const int64_t st = m.seq.stepAbs % m.seq.len, cyc = m.seq.stepAbs / m.seq.len;
        m.seq.stepAbs = cyc * len + std::min<int64_t>(st, len - 1);
        m.seq.step = int(m.seq.stepAbs % len);
    } else if (!m.seq.on) {
        m.seq.step = len - 1;
    }
    m.seq.len = len;
}
void Engine::seqPlay(uint32_t offset, int fromStep, bool resume, int countIn) noexcept {
    impl_->push(offset, EventType::SeqPlay, std::clamp(fromStep, 0, kSeqSteps),
                (resume ? 1 : 0) | std::clamp(countIn, 0, 2) << 1, 0);
}
void Engine::seqStop(uint32_t offset) noexcept { impl_->push(offset, EventType::SeqStop, 0, 0, 0); }
void Engine::listenTable(uint32_t offset, int track, int table) noexcept {
    impl_->push(offset, EventType::ListenTable, std::clamp(track, 0, kTracks - 1), std::clamp(table, 0, kPitchTables), 0);
}
void Engine::seqPause(uint32_t offset, bool pause) noexcept {
    impl_->push(offset, EventType::SeqPause, pause ? 1 : 0, 0, 0);
}
void Engine::seqLoopSteps(uint32_t offset, int from, int to) noexcept {
    impl_->push(offset, EventType::SeqLoopSteps, std::clamp(from, -1, kSeqSteps - 1), std::clamp(to, -1, kSeqSteps - 1), 0);
}
void Engine::sessionLaunch(uint32_t offset, int track, int pattern, bool flip) noexcept {
    if (Event* e = impl_->push(offset, EventType::SessionLaunch, std::clamp(pattern, -1, kSeqPatterns - 1), flip ? 1 : 0, 0))
        e->track = int16_t(std::clamp(track, -1, kTracks - 1));
}
void Engine::sessionOff(uint32_t offset) noexcept { impl_->push(offset, EventType::SessionOff, 0, 0, 0); }
void Engine::seqSelectPattern(uint32_t offset, int pattern) noexcept {
    impl_->push(offset, EventType::SeqQueue, std::clamp(pattern, 0, kSeqPatterns - 1), 0, 0);
}
void Engine::seqSongJump(uint32_t offset, int entry) noexcept {
    impl_->push(offset, EventType::SeqSongJump, std::max(entry, 0), 0, 0);
}
void Engine::seqPlayFrom(uint32_t offset, int entry) noexcept {
    impl_->push(offset, EventType::SeqPlayFrom, std::max(entry, 0), 0, 0);
}
void Engine::seqLocate(uint32_t offset, int entry, int step, int pass) noexcept {
    // The entry on 16 bits without sign, read back as uint16_t (the event's int16_t made it negative from 32768 on).
    impl_->push(offset, EventType::SeqLocate, std::clamp(entry, 0, 65535), std::clamp(pass, 0, 255),
                double(std::max(step, 0)));
}
void Engine::seqPreview(uint32_t offset, int track, int note, double accent, int instrument) noexcept {
    if (track < 0 || track >= kTracks || note < 0 || note > 127) return;
    // An instrument of the project (1 to kInstruments) plays the note instead of the track's sound: the Instruments
    // window's Alt+click; kAuditionIns, the sound of the Patches window's Alt+click.
    const int ins = instrument > 0 && instrument <= kAuditionIns ? instrument : 0;
    if (Event* e = impl_->push(offset, EventType::SeqPreview, note, int16_t(ins), std::clamp(accent, 0.0, 1.0)))
        e->track = int16_t(track);
}

void Engine::drumPreview(uint32_t offset, int slot) noexcept {
    if (slot < 0 || slot >= kDrumSlots) return;
    impl_->push(offset, EventType::DrumPreview, slot, 0, 0);
}

void Engine::digidrumPreview(uint32_t offset, int slot, bool source) noexcept {
    if (slot < 0 || slot >= kDigidrumSlotsMax) return;
    impl_->push(offset, EventType::DigiPreview, slot, source ? 1 : 0, 0);
}
void Engine::digidrumStopPreview(uint32_t offset) noexcept { impl_->push(offset, EventType::DigiStop, 0, 0, 0); }

void Engine::dmaPreview(uint32_t offset, int slot, int note, bool tone) noexcept {
    if (slot >= 0 && slot < kDmaSlotsMax)
        impl_->push(offset, EventType::DmaPreview, slot, int16_t(std::clamp(note, -1, 127)), tone ? 1.0 : 0.0);
}
void Engine::dmaStopPreview(uint32_t offset) noexcept { impl_->push(offset, EventType::DmaStop, 0, 0, 0); }
void Engine::samplePreview(uint32_t offset, bool dma, int slot, uint32_t from, uint32_t to, bool loop, bool source,
                           bool joint) noexcept {
    constexpr uint32_t kMax = (uint32_t(1) << 26) - 1;
    if (slot < 0 || slot >= (dma ? kDmaSlotsMax : kDigidrumSlotsMax) || from >= to) return;
    const int16_t flags = int16_t((dma ? 1 : 0) | (loop ? 2 : 0) | (source ? 4 : 0) | (joint ? 8 : 0));
    impl_->push(offset, EventType::SamplePreview, slot, flags,
                double(std::min(from, kMax)) + double(std::min(to, kMax)) * double(uint64_t(1) << 26));
}

int Engine::arpStep() const noexcept {
    const Impl& m = *impl_;
    return m.arpEnabled() && m.heldCount > 0 ? m.arp.cur : -1;  // every mode
}

void Engine::setStepHook(StepHook hook, void* user) noexcept {
    impl_->stepHook = hook;
    impl_->stepUser = user;
    impl_->stepEngine = this;
}

Engine::SeqStatus Engine::seqStatus() const noexcept {
    const Impl& m = *impl_;
    SeqStatus st;
    st.playing = m.seq.on;
    st.clockRunning = m.seq.run;
    st.paused = m.seq.on && m.seq.paused;
    // Rest or NoteOff entry of the Song: no pattern.
    st.pattern = m.seq.pattern < kSeqPatterns ? m.seq.pattern : -1;
    st.queued = m.seq.queued < kSeqPatterns ? m.seq.queued : -1;
    st.step = m.seq.on && m.seq.countLeft == 0 ? m.seq.step : -1;  // none during the count-in
    st.stepAbs = m.seq.stepAbs;
    st.countIn = m.seq.on ? m.seq.countLeft : 0;  // beats of the count-in left
    // How far into the step, for the smooth scrolling of the Centered views.
    st.stepFrac = m.seq.on && m.seq.dur > 0 ? std::clamp(m.seq.phase / m.seq.dur, 0.0, 1.0) : 0.0;
    st.songPos = m.seq.songPos;
    st.songRep = m.seq.songRep;
    st.songPass = m.seq.songPass;
    st.songQueued = m.seq.songQueued;
    st.songWraps = m.seq.songWraps;
    st.resumePos = m.seq.resumeOk ? m.seq.resumePos : -1;  // S-6
    st.resumeRep = m.seq.resumeRep;
    st.resumeStep = m.seq.resumeStep;
    st.session = m.seq.session;  // the Session view's clips
    st.clip = m.seq.clip;
    st.clipNext = m.seq.clipNext;
    st.clipFlip = m.seq.clipFlip;
    st.clipNextFlip = m.seq.clipNextFlip;
    if (m.seq.session && m.seq.on)
        for (int t = 0; t < kTracks; ++t)
            if (m.seq.clip[size_t(t)] >= 0) {
                st.clipStep[size_t(t)] = int16_t(m.trackStep(t));
                st.clipLen[size_t(t)] = int16_t(m.trackLen(t));
            }
    // Each track's step in its loop (polymetry): its own length, division, phase and restart point included.
    st.trackStep.fill(-1);
    if (m.seq.on && m.seq.stepAbs >= 0)
        for (int t = 0; t < kTracks; ++t) {
            st.trackStep[size_t(t)] = int16_t(m.trackStep(t));
            st.trackLen[size_t(t)] = int16_t(m.trackLen(t));
        }
    st.bpm = m.seqBpm();
    st.speed = m.ticksTiming() ? std::clamp(m.seq.speed, 1, kSpeedMax) : 0;
    st.externalBpm = m.seq.spt > 0 ? 60.0 * m.hostRate() / (m.seq.spt * 24) : 0;  // spt: samples per MIDI clock pulse
    return st;
}

void Engine::setSeqLog(std::vector<SeqLogRecord>* log) noexcept { impl_->seqLog = log; }
void Engine::setLentChordRanks(int n) noexcept { impl_->lentRanks = std::clamp(n, 1, kSeqChordVoices); }
void Engine::setVoiceMuteExtra(uint32_t mask) noexcept {
    if ((mask & 7u) == impl_->extraMuteAsked) return;
    // Kept only once queued: a dropped event is asked again (review 22/11/2026, R34).
    if (impl_->push(0, EventType::MuteExtra, int(mask & 7u), 0, 0)) impl_->extraMuteAsked = mask & 7u;
}

void Engine::setFocusScope(int track) noexcept {
    Impl& m = *impl_;
    const int t = track >= 0 && track < kTracks ? track : -1;
    if (t == m.focusTrack) return;
    m.focusTrack = t;
    if (m.prepared) m.clearFocus();
}

int Engine::focusScope(float* out, int n) const noexcept {
    const Impl& m = *impl_;
    n = std::clamp(n, 0, kFocusSamples);
    const uint32_t size = uint32_t(kFocusSamples);
    for (int i = 0; i < n; ++i) out[i] = m.focusRing[(m.focusPos + size - uint32_t(n) + uint32_t(i)) % size];
    return m.focusTrack;
}

void Engine::copyScopes(std::array<std::array<float, kScopePoints>, kTracks>& scope,
                        std::array<std::array<float, kScopePoints>, kTracks>& side, uint32_t& pos) const noexcept {
    const Impl& m = *impl_;
    scope = m.meterScope;
    side = m.meterScopeD;
    pos = m.meterPos;
}

void Engine::takeMeters(TrackMeters& out) noexcept {
    Impl& m = *impl_;
    out.peak = m.meterPeak;
    out.peakR = m.meterPeakR;
    for (size_t k = 0; k < size_t(kTracks); ++k) {  // pan gains, for the stereo meters of the Mixer
        out.panL[k] = float(m.panL[k]);
        out.panR[k] = float(m.panR[k]);
    }
    out.scope = m.meterScope;
    out.side = m.meterScopeD;
    out.scopePos = m.meterPos;
    // Gain reductions of the compressors: those of the tracks while their effects bus plays.
    for (size_t k = 0; k < size_t(kTracks); ++k)
        out.reduction[k] = (m.tapMask >> k & 1u) ? float(m.trackFx[k].takeReductionDb()) : 0.0f;
    out.fxCells = 0;
    for (size_t k = 0; k < size_t(kTracks); ++k) {  // In/Out peaks of the Track FX and the FX cells playing
        out.fxIn[k] = out.fxOut[k] = 0;
        if (m.tapMask >> k & 1u) m.trackFx[k].takeLevels(out.fxIn[k], out.fxOut[k]);
        if (m.fxSlotNow[k] > 0) out.fxCells |= uint64_t(1) << k;
    }
    out.masterReduction = float(m.fx.takeReductionDb());
    // MASTER FX In/Out peaks and the mastering stage's gain reductions.
    out.masterIn = m.masterInPeak;
    out.masterOut = m.masterOutPeak;
    m.masterInPeak = m.masterOutPeak = 0;
    out.limiterReduction = float(m.strip.takeLimiterDb());
    for (int b = 0; b < kMultiBands; ++b) out.bandReduction[size_t(b)] = float(m.strip.takeBandDb(b));
    m.meterPeak.fill(0);
    m.meterPeakR.fill(0);
}

void Engine::addTrackScope(int t, std::span<float> scope, std::span<float> side) const noexcept {
    const Impl& m = *impl_;
    if (t < 0 || t >= kTracks) return;
    const auto& s = m.meterScope[size_t(t)];
    const auto& d = m.meterScopeD[size_t(t)];
    const size_t n = std::min({scope.size(), side.size(), size_t(kScopePoints)});
    for (size_t i = 0; i < n; ++i) {
        const size_t k = (m.meterPos + i) % size_t(kScopePoints);
        scope[i] += s[k];
        side[i] += d[k];
    }
}

void Engine::takePeaks(std::array<float, kTracks>& peak, std::array<float, kTracks>& peakR) noexcept {
    Impl& m = *impl_;
    peak = m.meterPeak;
    peakR = m.meterPeakR;
    m.meterPeak.fill(0);
    m.meterPeakR.fill(0);
}

void Engine::takeChipLevels(ChipLevels& low, ChipLevels& top) noexcept {
    Impl& m = *impl_;
    low = m.chanLow;
    top = m.chanTop;
    m.chanLow.fill(31);
    m.chanTop.fill(0);
}

void Engine::takeChipDigi(std::array<uint8_t, kMaxChips>& seen) noexcept {
    impl_->chipDigiAll = true;  // the other chips fed from now on
    for (size_t k = 0; k < seen.size(); ++k) seen[k] = impl_->chipDigi[k].take();
}

void Engine::setPlayerMutes(uint64_t tracks, uint64_t channels) noexcept {
    Impl& m = *impl_;
    if (tracks == m.playerTracksAsk && channels == m.playerChannelsAsk) return;
    const uint64_t oldTracks = m.playerTracksAsk, oldChannels = m.playerChannelsAsk;
    m.playerTracksAsk = tracks;
    m.playerChannelsAsk = channels;
    // Kept only once queued: a dropped event is asked again (as setVoiceMuteExtra, R34).
    if (!m.push(0, EventType::PlayerMutes, 0, 0, 0)) {
        m.playerTracksAsk = oldTracks;
        m.playerChannelsAsk = oldChannels;
    }
}

void Engine::trackNow(std::array<TrackNow, kTracks>& out) const noexcept {
    const Impl& m = *impl_;
    out.fill({});
    // Per track: the newest voice, one fading out only when none other sounds.
    std::array<int, kTracks> best;
    best.fill(-1);
    for (int i = 0; i < int(m.voices.size()); ++i) {
        const Voice& v = m.voices[size_t(i)];
        if (!v.on || v.track < 0 || v.track >= kTracks) continue;
        int& b = best[size_t(v.track)];
        if (b < 0) {
            b = i;
            continue;
        }
        const Voice& o = m.voices[size_t(b)];
        if (o.fading() != v.fading() ? o.fading() : v.age > o.age) b = i;
    }
    for (int t = 0; t < kTracks; ++t) {
        if (best[size_t(t)] < 0) continue;
        const Voice& v = m.voices[size_t(best[size_t(t)])];
        TrackNow& n = out[size_t(t)];
        n.ins = v.linked ? v.linked : v.ins;
        n.gen = int8_t(v.gen);
        n.note = int8_t(std::clamp(v.note, -1, 127));
        const bool sample = v.gen == Generator::Digidrum || v.gen == Generator::Dma;
        if (sample) n.flags = kNowSample;
        else
            n.flags = uint8_t((v.toneOn ? kNowTone : 0) | (v.noiseOn ? kNowNoise : 0) |
                              (v.envVolume ? kNowEnvelope : 0));
    }
}

void Engine::trackPans(std::array<float, kTracks>& left, std::array<float, kTracks>& right) const noexcept {
    const Impl& m = *impl_;
    for (size_t k = 0; k < size_t(kTracks); ++k) {
        left[k] = float(m.panL[k]);
        right[k] = float(m.panR[k]);
    }
}

void Engine::setHostTransport(const HostTransport& t) noexcept { impl_->host = t; }

void Engine::render(float* left, float* right, uint32_t n) noexcept {
    Outputs out;
    out.left = left;
    out.right = right;
    render(out, n);
}

void Engine::render(const Outputs& out, uint32_t n) noexcept {
    Impl& m = *impl_;
    if (!m.prepared) {
        std::fill(out.left, out.left + n, 0.0f);
        std::fill(out.right, out.right + n, 0.0f);
        for (float* t : out.track)
            if (t) std::fill(t, t + n, 0.0f);
        for (float* c : out.chip)
            if (c) std::fill(c, c + n, 0.0f);
        m.eventCount = 0;
        m.extraMuteAsked = m.extraMute;  // (R34)
        return;
    }
    // Events sorted by position, order of arrival kept (insertion sort: they arrive almost sorted).
    for (uint32_t i = 1; i < m.eventCount; ++i) {
        const Event e = m.events[i];
        uint32_t j = i;
        while (j > 0 && (m.events[j - 1].offset > e.offset ||
                         (m.events[j - 1].offset == e.offset && m.events[j - 1].order > e.order))) {
            m.events[j] = m.events[j - 1];
            --j;
        }
        m.events[j] = e;
    }
    // The arpeggio has just been switched off (setting of the focused track): its notes are released.
    const bool arpOn = m.arpEnabled();
    uint32_t ev = 0;
    m.rOut = &out;
    m.rSeg = m.rI = 0;
    m.rStart = m.samples;
    if (m.arpWasEnabled && !arpOn) {
        m.killTag(VoiceTag::Arp, false, m.eventCycle());
        m.arp.cur = -1;
    }
    m.arpWasEnabled = arpOn;
    m.updateSendLive();  // delay switched on or off, change of mode
    m.updateTaps();      // effects of the tracks switched on or off
    if (m.outputMuted) m.applyOutputMuted();  // (the buses of the tracks just joined too)
    if (m.clockChanged) {  // sequencer clock changed: playback stops, the new clock starts again
        m.clockChanged = false;
        m.seqHalt(m.at());
        m.seq.parkedAt = -1;
        m.hostPulse = Impl::kNoPulse;
        m.halfPulseIn = 0;
    }
    const TrackArp& arpSet = m.arpSettings();
    const double arpInc = std::clamp(m.arpRate(arpSet.rateHz), 0.0, 1000.0) / m.hostRate();
    // Quantize to VBL: events, arpeggio and sequencer taken into account at the first sample of each frame
    // only (g·vbl mod fs < vbl), with the time elapsed since the previous boundary.
    const bool quant = m.global.quantizeVbl;
    const bool held = m.framesHeld();
    if (held && !m.frameClk.live) {  // the clock of the frames starts counting here
        m.frameClk.from = m.samples;
        m.frameClk.phase = m.frameClk.low = 0;
        m.frameClk.tick = 0;
        m.frameClk.c0 = kNever;
        m.frameClk.done = true;  // (no hold before its first whole frame)
    }
    m.frameClk.live = held;
    // In frames per 1000 s: the boundary where (g·vblMilli) mod (fs·1000) < vblMilli.
    const uint64_t vbl = m.vblMilli(), sr = uint64_t(std::max<uint32_t>(1, m.hostRate())) * 1000;
    // One pass per sample: events due, keyboard arpeggio, sequencer, echoes; the voices are rendered in slices of
    // kChunk samples at most (flush), or earlier when the sequencer needs them up to the current sample (at()).
    m.seqIncStale = true;  // the settings may have changed since the last render
    for (uint32_t i = 0; i < n; ++i) {
        m.rI = i;
        const uint64_t g = m.rStart + i;
        if (m.frameClk.left > 0) {  // a frame the replay routine does not play: the replay waits
            --m.frameClk.left;
            m.frameClk.from = g + 1;
            if (m.frameClk.frozen) m.qFrom = g + 1;
            if (i + 1 - m.rSeg >= kChunk) {
                m.flush(out, m.rSeg, i + 1);
                m.rSeg = i + 1;
            }
            continue;
        }
        if (quant && (g * vbl) % sr >= vbl) {
            if (i + 1 - m.rSeg >= kChunk) {
                m.flush(out, m.rSeg, i + 1);
                m.rSeg = i + 1;
            }
            continue;
        }
        // Samples since the last sample taken into account (1 without Quantize to VBL), one second at most.
        const uint32_t dt = uint32_t(std::clamp<uint64_t>(g + 1 - std::min(m.qFrom, g), 1, sr));
        m.qFrom = g + 1;
        if (ev < m.eventCount && m.events[ev].offset <= i) {
            m.lanesCatchUp();
            const uint64_t c = m.at();
            while (ev < m.eventCount && m.events[ev].offset <= i) m.applyEvent(m.events[ev++], c);
            m.seqIncStale = true;  // (an event can start the sequencer, locate it, change its tempo)
        }
        if (m.previewPending) m.previewRun(int64_t(dt));  // a SeqPreview's note let go
        // Arpeggio at internal cadence (Rate, or the tempo outside the host's playback): the phase advances at
        // each sample while a note is held or while the last note of the arpeggio is being released (arpTick of the
        // prototype).
        // The notes of the step (ratchet) and their gates on their phase.
        if (m.arpEnabled() && !m.arpOnPulses() && (m.heldCount > 0 || m.arpReleasing())) {
            const double next = m.arp.phase + arpInc * dt;
            if (next >= 1) {
                const uint64_t c = m.at();
                m.arp.phase = next;
                while (m.arp.phase >= 1) {
                    m.arp.phase -= 1;
                    m.arpTick(c);
                    m.arpRun(m.arp.phase >= 1 ? 1 : m.arp.phase, c);
                }
            } else {
                m.arp.phase = next;
                if (m.arp.sched.due(next)) m.arpRun(next, m.at());
            }
        }
        // Sequencer: clock (internal or host), gates, cuts, retriggers, arpeggios of the tracks.
        m.seqSample(dt);
        if (g >= m.echoDue) m.echoRun();  // repeats of the notes
        if (held) m.frameClockRun(g);
        if (i + 1 - m.rSeg >= kChunk) {
            m.flush(out, m.rSeg, i + 1);
            m.rSeg = i + 1;
        }
    }
    m.lanesCatchUp();  // tracks up to date between two renders (settings, snapshots)
    m.flush(out, m.rSeg, n);
    m.renderClicks(out, n);
    m.rOut = nullptr;
    m.rI = 0;
    // Quantize to VBL: the events of the block that arrive after its last frame boundary wait for the next one
    // (start of the next block). Beyond the block: ignored.
    uint32_t kept = 0;
    if (quant || held)  // (and those that arrive in a frame held)
        for (; ev < m.eventCount; ++ev)
            if (m.events[ev].offset < n) {
                m.events[kept] = m.events[ev];
                m.events[kept++].offset = 0;
            }
    m.eventCount = kept;
}

void Engine::setBoardTone(int bassDb, int trebleDb, bool glide) noexcept {
    Impl& m = *impl_;
    m.config.render.board.bassDb = bassDb;
    m.config.render.board.trebleDb = trebleDb;
    m.setBass.fill(bassDb);
    m.setTreble.fill(trebleDb);
    m.applyBoardTone(-1, bassDb, trebleDb, glide);
}

// The bass and treble of one machine: chip k's YM, tracks and STE.
void Engine::setMachineTone(int chip, int bassDb, int trebleDb, bool glide) noexcept {
    Impl& m = *impl_;
    if (chip < 0 || chip >= kMaxChips) return;
    if (chip == 0) {
        m.config.render.board.bassDb = bassDb;
        m.config.render.board.trebleDb = trebleDb;
    }
    m.setBass[size_t(chip)] = bassDb;
    m.setTreble[size_t(chip)] = trebleDb;
    m.applyBoardTone(chip, bassDb, trebleDb, glide);
}

// Bass and treble on every output of a chip's machine (chip < 0: of every chip) that has the board chain: the
// setting, or a bxx/txx command of the sequencer that holds until the next one, Play or a new setting.
void Engine::Impl::applyBoardTone(int chip, int bassDb, int trebleDb, bool glide) noexcept {
    for (int k = 0; k < kMaxChips; ++k)
        if (chip < 0 || k == chip) {
            toneBass[size_t(k)] = bassDb;
            toneTreble[size_t(k)] = trebleDb;
        }
    if (!prepared) return;
    forEachBoardOwned([&](auto& o, int k) {
        if (chip < 0 || k == chip) o.setBoardTone(bassDb, trebleDb, glide);
    });
}

void Engine::setToneGlide(double ms) noexcept {
    Impl& m = *impl_;
    m.toneGlideMs = std::clamp(ms, 0.0, double(ymcore::kToneGlideMsMax));
    if (m.prepared) m.forEachBoard([&](auto& o) { o.setToneGlide(m.toneGlideMs); });
}

int Engine::boardBass(int chip) const noexcept { return impl_->toneBass[size_t(std::clamp(chip, 0, kMaxChips - 1))]; }
int Engine::boardTreble(int chip) const noexcept {
    return impl_->toneTreble[size_t(std::clamp(chip, 0, kMaxChips - 1))];
}

std::array<int, 4> Engine::lmcSetting(int chip) const noexcept {
    const auto& c = impl_->lmc[size_t(std::clamp(chip, 0, kMaxChips - 1))];
    return {c.master, c.left, c.right, c.mix};
}
std::array<float, 4> Engine::lmcGains(int chip) const noexcept {
    const int k = std::clamp(chip, 0, kMaxChips - 1);
    const auto [yl, yr] = impl_->lmcGains(k, true);
    const auto [dl, dr] = impl_->lmcGains(k, false);
    return {yl, yr, dl, dr};
}

uint32_t Engine::latencySamples() const noexcept {
    const Impl& m = *impl_;
    return m.studio() ? m.outL.latencySamples() : m.chips[0].latencySamples();
}

const std::array<uint8_t, 128>& Engine::manualCuts() const noexcept { return impl_->manualCut; }

Engine::VoiceInfo Engine::voice(int index) const noexcept {
    const Impl& m = *impl_;
    VoiceInfo info;
    if (index < 0 || index >= kVoices) return info;
    const Voice& v = m.voices[size_t(index)];
    info.on = v.on;
    info.tag = v.tag;
    info.track = v.track;
    info.note = v.note;
    info.age = v.age;
    info.notePeriod = v.tp;
    info.tonePeriod = v.tpEff ? v.tpEff : v.tp;
    info.volume = v.vol4;
    info.accent = v.accent;
    info.noise = v.noiseOn || v.ornNoiseOn || v.atkNoiseOn;
    info.gen = v.gen;
    info.slot = v.slot;
    info.tone = v.toneOn;
    info.envelope = v.envVolume;
    info.noisePeriod = Impl::noiseOut(v);
    info.envPeriod = Impl::envOut(v);
    info.lfoPan = v.lfoPan;
    info.timerHz = v.timerOn ? v.timerHz : 0;
    info.timerActualHz = m.timerActualHz(v);
    info.adsrStage = v.adsrOn ? v.stage : 0;
    info.adsrLevel = v.adsrOn ? v.aRef : 1;
    info.adsrNow = v.adsrOn ? m.adsrAt(v, std::max(m.eventCycle(), v.aT)) : 1;
    info.fading = v.fading();
    if (v.on && m.ornActive(v) && v.vblIndex > 0) {  // the steps of the last frame played
        const int op = std::min(v.ornPrevPos, int(v.ornLen) - 1);
        info.ornStep = op;
        for (int r = 0; r < 2; ++r) {
            const size_t u = size_t(r);
            const int len = v.ornRowLen[u] ? v.ornRowLen[u] : v.ornLen;
            (r ? info.ornVolStep : info.ornNoiseStep) = Impl::ownRow(v, r) ? std::min(v.ornRowPrevPos[u], len - 1) : op;
        }
        info.ornRelease = v.ornRel;
    }
    info.ins = v.linked ? v.linked : v.ins;
    if (const PitchTable* t = v.on ? m.bankTable(v) : nullptr) {
        info.bankTable = v.bankTab;
        if (v.vblIndex > 0) info.bankStep = std::clamp(v.bankPrevPos, 0, std::max(1, int(t->length)) - 1);
    }
    return info;
}

Engine::DmaInfo Engine::dmaVoice(int index) const noexcept {
    DmaInfo info;
    if (index < 0 || index >= kVoices) return info;
    const Voice& v = impl_->voices[size_t(index)];
    if (v.gen != Generator::Dma) return info;
    info.on = v.on;
    info.slot = v.slot;
    info.position = v.pcmPos;
    info.step = v.pcmStep;
    info.track = v.track;
    info.note = v.note;
    info.age = v.age;
    return info;
}
int Engine::dmaPreviewSlot() const noexcept { return impl_->dmaBank.previewSlot(); }
int Engine::digidrumPreviewSlot() const noexcept { return impl_->digiPreviewSlot; }
double Engine::dmaPreviewFrame() const noexcept {
    return impl_->dmaBank.previewSlot() >= 0 ? impl_->dmaBank.previewFrame() : -1;
}
double Engine::digidrumPreviewFrame() const noexcept {
    return impl_->digiPreviewSlot >= 0 ? impl_->digiPreviewPos : -1;
}
int Engine::program(int track) const noexcept {
    return track >= 0 && track < kTracks ? impl_->program[size_t(track)] : 0;
}
bool Engine::trackStereo(int track) const noexcept {
    return track >= 0 && track < kTracks && impl_->trackStereo(track);
}
std::bitset<kDmaSlotsMax> Engine::dmaPlayingSlots() const noexcept {
    const Impl& m = *impl_;
    std::bitset<kDmaSlotsMax> playing;
    if (m.dmaBank.previewSlot() >= 0) playing.set(size_t(m.dmaBank.previewSlot()));
    for (const Voice& v : m.voices)
        if (v.on && v.gen == Generator::Dma && v.slot < kDmaSlotsMax) playing.set(v.slot);
    return playing;
}

int Engine::activeVoices() const noexcept {
    int n = 0;
    for (const Voice& v : impl_->voices) n += v.on;
    return n;
}

uint64_t Engine::droppedEvents() const noexcept { return impl_->dropped; }
uint64_t Engine::samplesRendered() const noexcept { return impl_->samples; }
const ymcore::ChipRenderer& Engine::chip(int index) const noexcept { return impl_->chips[size_t(std::clamp(index, 0, kMaxChips - 1))]; }
void Engine::setWriteLog(std::vector<WriteRecord>* log) noexcept { impl_->log = log; }

// The first frame is due at the current cycle; the frames are taken as the chip renders (Impl::captureUntil).
void Engine::startCapture(int chip, std::span<RegisterFrame> frames, std::span<DmaFrame> dma,
                          std::span<DmaTracksFrame> dmaTracks) noexcept {
    Impl& m = *impl_;
    m.cap.chip = -1;
    m.cap.count = 0;
    if (m.studio() || chip < 0 || chip >= m.chipCount() || frames.empty()) return;
    m.cap.frames = frames.data();
    m.cap.dma = dma.empty() ? nullptr : dma.data();
    m.cap.dmaSerial = 0;
    m.cap.sync = -1;
    m.cap.dmaTracks = dmaTracks.empty() ? nullptr : dmaTracks.data();
    m.cap.trackSerial.fill(0);
    size_t room = dma.empty() ? frames.size() : std::min(frames.size(), dma.size());
    if (!dmaTracks.empty()) room = std::min(room, dmaTracks.size());
    m.cap.capacity = uint32_t(std::min<size_t>(room, UINT32_MAX));
    m.cap.milli = m.vblMilli();
    m.cap.start = m.cap.next = m.eventCycle();
    // Less than one sample: the first sample at or after the frame, never the one after.
    m.cap.slack = m.studio() ? 0 : m.chips[0].cycleAtSample(1001) - m.chips[0].cycleAtSample(1000) - 1;
    m.r13Written[size_t(chip)] = false;
    m.cap.chip = chip;
}

void Engine::setOutputMuted(bool muted) noexcept {
    Impl& m = *impl_;
    // The sound kept again: the effects, which did not run while muted, start again from silence, as the chips and
    // the buses do (their setMuted) (optimisation review 22/11/2026, O1).
    if (m.outputMuted && !muted) {
        m.fx.reset();
        m.sendFx.clearAll();
        m.sendFxB.clearAll();
        m.strip.reset();
        m.delay.reset();
        for (detail::FxChain& f : m.trackFx) f.reset();
        for (detail::MasterBiquad& f : m.retF) f.clear();
        m.duckEnv = 0;
        // The modulation of the tracks' buses (filter envelope, cutoff, Insert) and Compare's loudness match did not
        // run either: from silence too, the cutoff and the Insert where a bus joining starts them (updateTaps)
        // (non-regression 23/11/2026, N9).
        for (int k = 0; k < kTracks; ++k) {
            Impl::TapMod& tm = m.tapMod[size_t(k)];
            tm.env = 0;
            tm.stage = 0;
            tm.last = m.tapCutoff(k, 0);
            tm.ins = m.insertOf(k);
        }
        m.cmpDry = m.cmpWet = 0;
        m.cmpGain = 1;
        m.cmpAmt = 0;
        m.masterInPeak = m.masterOutPeak = 0;
        // The low-passes of the STE's DMA sound, not run while muted in 3-channel mode (flushChipsMuted, optimisation
        // review 27/11/2026, OA3).
        m.dmaLpL.reset();
        m.dmaLpR.reset();
        for (Impl::SteBus& b : m.steBus) {
            b.lpL.reset();
            b.lpR.reset();
        }
    }
    m.outputMuted = muted;
    m.applyOutputMuted();
}

uint32_t Engine::stopCapture() noexcept {
    impl_->cap.chip = -1;
    return impl_->cap.count;
}

bool Engine::capturing() const noexcept { return impl_->cap.chip >= 0; }
uint32_t Engine::capturedFrames() const noexcept { return impl_->cap.count; }
uint32_t Engine::captureHz() const noexcept { return (impl_->cap.milli + 500) / 1000; }
uint32_t Engine::captureMilliHz() const noexcept { return impl_->cap.milli; }

}  // namespace stym::ymengine
