// STYM2149 — ymio: the model of the 68000 replay routine STYMREPL
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. The .SYR format and STYMREPL are under the MIT licence.
//
// Each function follows a routine of STYMREPL.S, with its integer operations: 16 × 16 multiplications, 32 / 16
// divisions, arithmetic shifts. The engine function it reproduces is named beside it.
#include "ymio/ReplayModel.h"

#include <algorithm>
#include <climits>

#include "ymengine/Params.h"
#include "ymio/Syr.h"

namespace stym::ymio {

static int32_t gateTime(uint32_t g15, int32_t d, uint16_t sample16) noexcept;
// d × x / q rounded down (the routine: d / q by two DIVU, times x, plus (d mod q) × x / q).
static int32_t divOffset(int32_t d, int x, int q) noexcept {
    const uint32_t a = uint32_t(d) / uint32_t(q), r = uint32_t(d) % uint32_t(q);
    return int32_t(a * uint32_t(x) + r * uint32_t(x) / uint32_t(q));
}


uint16_t ReplayModel::u16(size_t at) const noexcept { return at + 1 < m_.size() ? uint16_t(m_[at] << 8 | m_[at + 1]) : 0; }

bool ReplayModel::init(int song, bool onePass, int timers) noexcept {
    if (m_.size() < kSyrHeaderSize || m_[0] != 'S' || m_[1] != 'Y' || m_[2] != 'R' || m_[3] != kSyrVersion) return false;
    const int songs = u16(8);
    if (song < 1 || song > songs) return false;
    song_ = u16(size_t(u16(10)) + 2 * size_t(song - 1));
    vblHz_ = u16(6);
    frN_ = u8(70);  // Frames played
    frM_ = u8(71);
    if (!frN_ || frN_ >= frM_) frN_ = frM_ = 0;
    frAcc_ = frN_ ? u8(72) : 0;
    last_ = {};
    spt_ = u16(20);
    sample16_ = u16(22);
    trackMask_ = u16(26);
    factors_ = u16(28);
    periods_ = u16(14);
    bases_ = u16(16);
    atten_ = u16(18);
    rtgAtten_ = (u16(4) & 128) ? uint16_t(atten_ + 3 * 256) : 0;
    slides_ = rtgAtten_ ? uint16_t(rtgAtten_ + 3 * 256) : 0;
    sounds_ = u16(12);
    items_ = u16(song_ + 28);
    loopItem_ = u16(song_ + 30);
    speed_ = u8(song_ + 1);
    cmdBpm_ = entryBpm_ = 0;
    echoes_ = {};
    echoSerial_ = 0;
    {
        const uint32_t k = u32(song_ + 20), st = std::max<uint32_t>(1, u32(song_ + 24));
        songTempo_ = int((k + st / 2) / st);
    }
    onePass_ = onePass;
    timers_ = timers;
    ended_ = started_ = false;
    item_ = 0;
    step_ = -1;
    stepAcc_ = 0;
    stamp_ = 0;
    rowNotes_ = 0;
    ticks_ = 0;
    lanes_ = {};
    for (int t = 0; t < kSyrTracks; ++t) {
        Lane& L = lanes_[size_t(t)];
        L.ownLen = (u16(4) & 32) ? u16(58 + 2 * size_t(t)) : 0;
        if ((u16(4) & 64) && u8(64 + 2 * size_t(t)) && u8(65 + 2 * size_t(t))) {  // 
            L.divP = u8(64 + 2 * size_t(t));
            L.divQ = u8(65 + 2 * size_t(t));
        }
    }
    voices_ = {};
    held_ = {};
    heldMask_ = 0;
    cache_ = {};
    regs_ = {};
    phys13_ = 0;
    pend13_ = false;
    regs_[7] = 0x3f;  // the routine's init: the mixer off, the volumes at 0
    r13w_ = false;
    sync_ = -1;
    drums_ = u16(48);
    digiCh_ = std::min<int>(u8(50), 2);
    lastCh_ = drumCh_ = -1;
    drumLife_ = 0;
    dma_ = (u16(4) & 2) ? u16(52) : 0;
    // Sample Mix YM: timer A plays the mix; without it the routine refuses the module.
    ymMix_ = dma_ && (u16(4) & 8) && u16(56);
    if ((u16(4) & 8) && !(ymMix_ && (timers & 1))) return false;
    tone_ = (u16(4) & 4) != 0;
    bass_ = tone_ ? u8(54) : 6;
    treble_ = tone_ ? u8(55) : 6;
    lmc_ = {40, 20, 20, 1};  // (the TOS setting, as the routine sends it with flag bit 4)
    tracks_ = std::clamp<int>(u16(24), kSyrDrumTrack + 1, kSyrStreams);
    dmaV_ = {};
    dmaSeen_ = {};
    dmaBuf_ = {};
    dmaLen_ = 0;
    dmaAcc_ = 0;
    dmaLow_ = dmaHigh_ = dmaBusiest_ = 0;
    for (int v = 0; dma_ && v < kSyrDmaVolumes; ++v) {
        const int g = u16(size_t(dma_) + 170 + 2 * size_t(v));
        for (int x = -128; x < 128; ++x) dmaVt_[size_t(v)][size_t(x & 255)] = int8_t((x * g + 16384) >> 15);
    }
    return items_ > 0 && loopItem_ < items_;
}

// ------------------------------------------------------------------------------------------------------ Pitch
// Tone period of a pitch in 1/256 semitone (tonePeriodFor(noteHz(...))): the note's exact period, or its 12.4 period
// times 2^(-f/3072) for a fraction f.
uint16_t ReplayModel::period(int32_t pitch) const noexcept {
    int n = pitch >> 8, f = pitch & 255;
    if (n < 0) n = 0, f = 0;
    if (n > 127) n = 127, f = 0;
    if (f == 0) return u16(periods_ + 2 * size_t(n));
    const uint32_t x = uint32_t(u16(bases_ + 2 * size_t(n))) * u16(factors_ + 24 + 2 * size_t(f));
    const uint32_t tp = (x + (1u << 19)) >> 20;
    return uint16_t(std::clamp<uint32_t>(tp, 1, 4095));
}

// The MFP setting of the voice's timer: the sound's own, the one of its note played plain, or the one of its pitch
// moved by `s` (Fxx, the table, the vibrato) in the module's table of timer pitches (startTimer(), retuneTimer()).
uint16_t ReplayModel::timerOf(const Voice& v, int32_t s) const noexcept {
    if (const uint16_t own = u16(v.snd + 112)) return own;
    const int32_t bend = v.pCur - v.p1;  // the slide in progress
    if (s + bend == 0 && v.fine == 0) return u16(size_t(u16(v.snd + 110)) + 2 * size_t(v.note));
    return syrTimer(m_, int32_t(v.note) * 256 + v.fine + bend + s + int16_t(u16(v.snd + 114)));
}

// The envelope period played (envOut): the ENV row's semitones, then the EPR row's offset.
uint16_t ReplayModel::envOut(const Voice& v) const noexcept {
    uint32_t ep = v.envPeriod;
    if (v.envSemis) {
        const int q = (v.envSemis + 48) / 12;
        const int oct = q - 4, r = v.envSemis + 48 - 12 * q;
        uint32_t y = r ? ep * u16(factors_ + 2 * size_t(r)) : ep << 16;
        if (oct >= 0) {
            ep = ((y >> oct) + 0x8000) >> 16;
        } else {
            // (y << k + 0x8000) >> 16 without overflow: the whole part shifted, the fraction's carry added.
            const int k = -oct;
            ep = std::min<uint32_t>(((y >> 16) << k) + ((((y & 0xffff) << k) + 0x8000) >> 16), 65535);
        }
        if (!v.envD) ep = std::clamp<uint32_t>(ep, 1, 65535);
    }
    if (v.envD) {
        int32_t row = int32_t(ep) + v.envD;
        if (row < 1) row = 1;
        return uint16_t(std::min<int32_t>(row, 65535));
    }
    return uint16_t(ep);
}

// The sound's noise period, moved by the LFO's noise steps less the noise slide (kept in quarter steps, rounded
// here), clamped to 1..31 when it moves.
uint8_t ReplayModel::noiseOut(const Voice& v) const noexcept {
    const int d = v.lfoNoise - ((v.slNoiseQ + 2) >> 2);
    return d ? uint8_t(std::clamp(v.noisePeriod + d, 1, 31)) : v.noisePeriod;
}

// The host samples (header +20: spt_ per tick) since a release `age` ticks ago (16.16), capped at 255: the steps a
// release fade has taken.
int ReplayModel::fadeStepsAt(uint32_t age) const noexcept {
    const uint32_t hi = age >> 16;
    if (hi >= 256) return 255;
    const uint32_t n = hi * spt_ + (((age & 0xffff) * spt_) >> 16);
    return int(std::min<uint32_t>(n, 255));
}

// wanted(): the registers that the voice of a channel asks for.
ReplayModel::Wanted ReplayModel::wanted(const Voice& v) const noexcept {
    Wanted w;
    if (v.state == Off) return w;
    w.tone = v.tpEff ? v.tpEff : v.tp;
    w.noise = noiseOut(v);
    w.envPeriod = envOut(v);
    w.toneOn = v.toneOn;
    w.noiseOn = v.noiseOn || v.ornNoiseOn || v.atkNoiseOn;
    w.volume = v.envVol ? 0x10 : v.vol4;
    // YM Pad: under the envelope, the tone on at period 0, unless a MIX row leaves the tone off.
    if (v.pad && v.envVol && !(v.mixOv && !v.toneOn) && !(v.state == Fade && v.fadeLen <= kSyrHardFade)) {
        w.toneOn = true;
        w.tone = 0;
    }
    if (v.state == Fade && !(w.volume & 0x10)) w.volume = uint8_t((w.volume * (64 - fadeSteps(v)) + 32) >> 6);
    // A voice cut (CUT, Cxx: a fade of 8 host samples) is silent from the tick of its cut, the envelope's too
    // (a replay writes volume 0 there).
    if (v.state == Fade && v.fadeLen <= kSyrHardFade) w.volume = 0;
    return w;
}

// The envelope volume a MIX row or an SRC step asks of the voice: always for a Sync Buzzer; a SID on the envelope
// plays it on the high steps of its wave.
bool ReplayModel::envOf(const Voice& v, bool row) const noexcept {
    return v.gen == kSyrGenBuzz ? true : row;
}

// envOwnerOf(): a Sync Buzzer first, otherwise the most recent voice at envelope volume that is not fading.
int ReplayModel::envOwner() const noexcept {
    int best = -1;
    for (int ch = 0; ch < 3; ++ch) {
        const Voice& v = voices_[size_t(ch)];
        if (!usesEnv(v) || v.state == Fade) continue;
        const auto key = [](const Voice& x) { return x.age | (x.gen == kSyrGenBuzz ? 0x80000000u : 0u); };
        if (best < 0 || key(v) > key(voices_[size_t(best)])) best = ch;  // a Sync Buzzer first
    }
    return best;
}

void ReplayModel::write(int reg, uint8_t value) noexcept {
    regs_[size_t(reg)] = value;
    if (reg == 13) r13w_ = true;
}

// applyChip(): the registers of channel ch brought to what its voice wants; only the changes are written.
void ReplayModel::applyChip(int ch) noexcept {
    Voice& v = voices_[size_t(ch)];
    Cache& cc = cache_;
    const Wanted w = wanted(v);
    if (w.tone != cc.tone[size_t(ch)] && v.state != Off) {
        write(2 * ch, uint8_t(w.tone & 0xff));
        write(2 * ch + 1, uint8_t(w.tone >> 8));
        cc.tone[size_t(ch)] = w.tone;
    }
    const bool noiseStarted = w.noiseOn && (!cc.noiseOn[size_t(ch)] || v.restart);
    if (noiseStarted) cc.noiseOwner = ch;
    cc.noiseOn[size_t(ch)] = w.noiseOn;
    if (!w.noiseOn && cc.noiseOwner == ch) {
        cc.noiseOwner = -1;
        for (int o = 0; o < 3; ++o)
            if (o != ch && cc.noiseOn[size_t(o)] &&
                (cc.noiseOwner < 0 || voices_[size_t(o)].age > voices_[size_t(cc.noiseOwner)].age))
                cc.noiseOwner = o;
    }
    if (cc.noiseOwner >= 0) {
        const uint8_t np = cc.noiseOwner == ch ? w.noise : wanted(voices_[size_t(cc.noiseOwner)]).noise;
        if (np != cc.r6) {
            write(6, np);
            cc.r6 = np;
        }
    }
    uint8_t r7 = cc.r7;
    r7 = uint8_t((r7 & ~(1u << ch)) | (w.toneOn ? 0u : 1u << ch));
    r7 = uint8_t((r7 & ~(8u << ch)) | (w.noiseOn ? 0u : 8u << ch));
    if (r7 != cc.r7) {
        write(7, r7);
        cc.r7 = r7;
    }
    // The volume of a SID or Digidrum voice belongs to its interrupt: the play writes it when the timer starts
    // (tick()).
    const bool owned = v.state != Off && (v.gen == kSyrGenSid || v.gen == kSyrGenDrum);
    if (w.volume != cc.volume[size_t(ch)] && !owned) {
        write(8 + ch, w.volume);
        cc.volume[size_t(ch)] = w.volume;
    }
    const int owner = envOwner();
    if (owner >= 0) {
        const Voice& o = voices_[size_t(owner)];
        const uint16_t ep = envOut(o);
        if (ep != cc.envPeriod) {
            write(11, uint8_t(ep & 0xff));
            write(12, uint8_t(ep >> 8));
            cc.envPeriod = ep;
        }
        const bool changed = owner != cc.envOwner;
        cc.envOwner = owner;
        if ((owner == ch && (v.restart || v.envRetrig)) || (changed && o.shape != cc.shape)) {
            write(13, o.shape);
            cc.shape = o.shape;
        }
    } else {
        cc.envOwner = -1;
    }
    v.restart = v.envRetrig = false;
}

// applyEnvAfterEnd(): a voice has fallen silent, R11-R13 go to the remaining envelope voice.
void ReplayModel::envAfterEnd() noexcept {
    const int owner = envOwner();
    if (owner < 0) {
        cache_.envOwner = -1;
        return;
    }
    if (owner != cache_.envOwner) applyChip(owner);
}

void ReplayModel::touch(int ch) noexcept {
    const bool wasEnv = cache_.envOwner == ch;
    applyChip(ch);
    if (voices_[size_t(ch)].state == Off && wasEnv) envAfterEnd();
}

void ReplayModel::voiceOff(int ch) noexcept {
    if (ch == drumCh_) drumCh_ = -1;
    if ((heldMask_ >> ch) & 1) {  // the hit is over: the note it took the channel from plays on
        heldMask_ = uint8_t(heldMask_ & ~(1 << ch));
        voices_[size_t(ch)] = held_[size_t(ch)];
        if (voices_[size_t(ch)].gen) voices_[size_t(ch)].fxStart = true;  // its timer starts again
        touch(ch);
        return;
    }
    voices_[size_t(ch)].state = Off;
    applyChip(ch);
    envAfterEnd();
}

// ----------------------------------------------------------------------------------------------- Sequencer
void ReplayModel::loadItem(bool first) noexcept {
    const size_t at = song_ + kSyrSongSize + size_t(item_) * kSyrItemSize;
    pattern_ = u16(at);
    const int bpm = u16(at + 2);
    const int flags = u16(at + 4);
    if (flags & 2) cmdBpm_ = flags >> 8;  // after a jump back, the BPM rows' tempo before it
    if (const int sp = (flags >> 3) & 31; sp) speed_ = sp;  // and in Ticks the speed of the Sxx before it
    if (bpm) cmdBpm_ = 0;
    entryBpm_ = bpm;
    if ((flags & 1) && !first) {  // NoteOff entry (songNoteOff): the notes released, the tracks at rest
        for (int ch = 0; ch < 3; ++ch)
            if (voices_[size_t(ch)].state == On && !voices_[size_t(ch)].echo) {
                release(ch, kSyrRelFade, uint32_t(-stepAcc_));
                touch(ch);
            }
        for (int k = 0; k < kSyrDmaTracks; ++k) dmaRelease(k);
        for (Lane& L : lanes_) {
            L.gateOn = L.cutOn = L.retrigOn = L.rtgOn = false;
            L.dlyOn = L.fineLate = L.shapeLate = false;  // (clearLane(): no step delayed to come)
            L.tiedHold = false;
            L.vibOff = L.modOff = false;
            L.modTab = 0;
            L.vibStart = 0;
            L.arpSw = false;  // clearLanes(): no arpeggiator, its note gone
            L.arpNote = -1;
            L.last = -1;
            L.volSpeed = L.noiseSpeed = 0;
            L.fine = 0;
            L.shape = 0;
        }
    }
    steps_ = std::max<int>(1, u16(pattern_));
    for (int t = 0; t < tracks_; ++t) {
        Lane& L = lanes_[size_t(t)];
        L.start = L.ptr = u16(pattern_ + 4 + 2 * size_t(t));
        L.emptyLeft = 0;
    }
}

ReplayModel::Fields ReplayModel::decode(int t) noexcept {
    Fields f;
    Lane& L = lanes_[size_t(t)];
    if (!((trackMask_ >> t) & 1u) || L.start == 0) return f;
    if (L.emptyLeft > 0) {
        --L.emptyLeft;
        return f;
    }
    for (;;) {
        const uint8_t c = u8(L.ptr++);
        if (c < 0x80) {
            f.note = c;
            continue;
        }
        switch (c) {
        case kSyrIns: f.ins = u8(L.ptr++); break;
        case kSyrVol: f.vol = u8(L.ptr++); break;
        case kSyrTie: f.tie = true; break;
        case kSyrGat:
            f.gat = u16(L.ptr);
            L.ptr = uint16_t(L.ptr + 2);
            break;
        case kSyrSrc: f.src = u8(L.ptr++); break;
        case kSyrSpeed: f.speed = u8(L.ptr++); break;
        case kSyrVib: f.vib = u8(L.ptr++); break;
        case kSyrMod: f.mod = u8(L.ptr++); break;
        case kSyrShape: f.shape = u8(L.ptr++); break;
        case kSyrRetrig: f.retrig = u8(L.ptr++); break;
        case kSyrSync: f.sync = u8(L.ptr++); break;
        case kSyrFine:
            f.hasFine = true;
            f.fine = int16_t(u16(L.ptr));
            L.ptr = uint16_t(L.ptr + 2);
            break;
        case kSyrVolSlide: f.volSlide = u8(L.ptr++); break;
        case kSyrNoiseSlide: f.noiseSlide = u8(L.ptr++); break;
        case kSyrCut: f.cut = u8(L.ptr++); break;
        case kSyrRtg: f.rtg = u8(L.ptr++); break;
        case kSyrArp: f.arp = u8(L.ptr++); break;
        case kSyrDelay: f.delay = u8(L.ptr++); break;
        case kSyrVolMode: L.att = int8_t(u8(L.ptr++)) - t; break;  // vxx: from the step read, as the routine's decode
        case kSyrSld: {
            const uint8_t b = u8(L.ptr++);
            f.sld = (b & 0x80) != 0;
            f.slc = b & 0x7f;
            f.sldK = u8(L.ptr++);
            const uint8_t n = u8(L.ptr++);
            f.sldTgt = n < 128 ? n : -1;
            break;
        }
        case kSyrBass: f.bass = u8(L.ptr++); break;
        case kSyrTreble: f.treble = u8(L.ptr++); break;
        case kSyrLmcMaster:
        case kSyrLmcLeft:
        case kSyrLmcRight:
        case kSyrLmcMix: f.lmc[size_t(c - kSyrLmcMaster)] = u8(L.ptr++); break;
        case kSyrEndLong: L.emptyLeft = u8(L.ptr++); return f;
        default:
            if (c >= kSyrEnd) {
                L.emptyLeft = c - kSyrEnd;
                return f;
            }
            return f;  // unknown code: the step ends
        }
    }
}

void ReplayModel::polyStep(bool loaded) noexcept {
    for (int t = 0; t < kSyrTracks; ++t) {
        Lane& L = lanes_[size_t(t)];
        if (L.ownLen <= 0) continue;
        if (L.divQ) {  // at a division of its own: its step moves on as it plays (divStep)
            if (loaded)
                for (int k = 0; k < L.pos; ++k) (void)decode(t);
            continue;
        }
        L.pos = L.pos + 1 >= L.ownLen ? 0 : L.pos + 1;
        if (loaded) {
            for (int k = 0; k < L.pos; ++k) (void)decode(t);  // the stream read up to the step
        } else if (L.pos == 0) {
            L.ptr = L.start;
            L.emptyLeft = 0;
        }
    }
}

// The body of seqTick() for track t (the Song's step, or a step of its own division), the step lasting d.
void ReplayModel::trackStep(int t, const Fields& x, int32_t d) noexcept {
    Lane& L = lanes_[size_t(t)];
    Voice& v = voices_[size_t(t)];
    // (a step that waits for its Dxx is played before the next row: its tick is within its own)
    const int32_t keep = stepDuration_;
    stepDuration_ = d;
    // Dxx: the step of the row plays at tick xx, the rest of the row being its length; a tick
    // beyond the row is ignored. Its Fxx and its Exx wait for it.
    const bool late = x.delay > 0 && (int32_t(x.delay) << 16) < d;
    // A Digidrum on the track's channel: the track gives up its step, its commands reach no voice (its Cxx leaves
    // the hit).
    const bool drum = t == drumCh_;
    // The note the hit keeps: a tied step goes on with it, its GAT ending it; any other drops it.
    if (drum && ((heldMask_ >> t) & 1)) {
        if (x.note >= 0 || !x.tie) heldMask_ = uint8_t(heldMask_ & ~(1 << t));
        else if (x.gat >= 0 && !late) {
            L.gateOn = true;
            L.gateAcc = stepAcc_ + gateTime(uint32_t(x.gat), d, sample16_);
        }
    }
    // laneSwitches(): a new lane starts with the vibrato and the table of the track.
    if (int(L.start) != L.last) {
        L.vibOff = L.modOff = false;
        L.modTab = 0;
        L.vibStart = 0;
        L.arpSw = false;  // no arpeggiator
        L.last = L.start;
    }
    if (x.vib >= 0) {
        L.vibOff = x.vib == 0;
        L.vibStart = x.vib > 1 ? x.vib - 1 : 0;  // the step a chip vibrato starts the notes on
        // On the step of a note whose sound has a cycle on Free run: the cycle on step xx now.
        if (x.vib > 0 && x.note >= 0) {
            const size_t snd = u16(sounds_ + 2 + 2 * size_t(x.ins >= 0 ? x.ins : u16(36 + 2 * size_t(t))));
            if (const size_t cv = chipOf(snd); cv && (u8(cv + 1) & 2)) L.vibOrigin = ticks_ - uint32_t(x.vib - 1);
        }
    }
    if (x.arp >= 0) L.arpSw = x.arp != 0;
    if (x.mod >= 0) {
        L.modOff = x.mod == 0;
        L.modTab = std::max(x.mod - 1, 0);  // (for the notes attacked from here)
    }
    // laneLineCmds(): slides, fine tune, shape.
    if (x.volSlide >= 0) L.volSpeed = (x.volSlide >> 4) - (x.volSlide & 15);
    if (x.noiseSlide >= 0) L.noiseSpeed = (x.noiseSlide >> 4) - (x.noiseSlide & 15);
    if (x.hasFine) {
        L.fine = x.fine;
        L.fineLate = late;
        if (!late) bendFine(t);
    }
    if (x.shape >= 8 && x.shape <= 15) {
        L.shape = x.shape;
        L.shapeLate = late;
        if (!late) applyShape(t);
    }
    if (late) {
        L.dlyOn = true;
        L.dlyAcc = stepAcc_ + (int32_t(x.delay) << 16) - sample16_;
        L.dlyRest = d - (int32_t(x.delay) << 16);
        L.dlyWhole = d;
        L.dlyF = x;
    } else {
        L.rtgOn = false;  // a step ends the RTG of the one before
        if (drum) L.gateOn = false;
        else laneStep(t, x);
    }
    // laneCmd(): Cxx, Zxx, Rxx.
    L.cutOn = L.retrigOn = false;
    if (!drum && (L.volSpeed || L.noiseSpeed) && v.state != Off && !v.echo && !v.vblOn) {  // wakeVbl()
        v.vblOn = true;
        v.frame = 0;
    }
    if (x.cut >= 0) {
        if (x.cut == 0) {
            // Not the hit of the Digidrum track that took the channel.
            if ((v.state == On || v.state == Release) && v.gen != kSyrGenDrum && !v.echo) {
                cut(t, uint32_t(-stepAcc_));
                touch(t);
            }
            L.gateOn = false;
            L.tiedHold = L.slidePend = false;
            L.rtgOn = false;  // cutLine(): the hits of RTG left too
            L.arpNote = -1;
        } else if ((int32_t(x.cut) << 16) < d) {
            L.cutOn = true;
            L.cutAcc = stepAcc_ + (int32_t(x.cut) << 16) - sample16_;
        }
    }
    if (x.sync >= 0) sync_ = x.sync;
    if (x.retrig >= 0) {
        if (x.retrig == 0) {
            if (!drum && v.state != Off && !v.echo) {
                v.envRetrig = true;
                touch(t);
            }
        } else if ((int32_t(x.retrig) << 16) < d) {
            L.retrigOn = true;
            L.retrigAcc = stepAcc_ + (int32_t(x.retrig) << 16) - sample16_;
        }
    }
    stepDuration_ = keep;
}

// bendFine(): the Fxx of the track on its sounding voice. A Digidrum on the track's channel: it reaches no voice.
void ReplayModel::bendFine(int t) noexcept {
    Lane& L = lanes_[size_t(t)];
    Voice& v = voices_[size_t(t)];
    L.fineLate = false;
    if (t == drumCh_ || v.state == Off || v.echo || v.fine == L.fine) return;
    v.fine = L.fine;
    v.pCur = v.p1 = int32_t(v.note) * 256 + int16_t(u16(v.snd + 8)) + v.fine;
    v.glide = 0;
    v.tp = period(v.pCur);
    if (v.gen) v.setting = timerOf(v, 0);
    touch(t);
}

// applyShape(): the Exx of the track on its sounding voice, whose envelope restarts.
void ReplayModel::applyShape(int t) noexcept {
    Lane& L = lanes_[size_t(t)];
    Voice& v = voices_[size_t(t)];
    L.shapeLate = false;
    if (t == drumCh_ || v.state == Off || v.echo) return;
    v.shape = uint8_t(L.shape);
    v.envRetrig = true;
    touch(t);
}

// The step of a row delayed by Dxx, at its tick (stepAcc_), lasting `rest`: its Fxx and Exx, then its note.
void ReplayModel::lateStep(int t, int32_t rest) noexcept {
    Lane& L = lanes_[size_t(t)];
    L.dlyOn = false;
    const int32_t keep = stepDuration_;
    stepDuration_ = rest;
    if (L.fineLate) bendFine(t);
    if (L.shapeLate) applyShape(t);
    L.rtgOn = false;  // a step ends the RTG of the one before
    // A note that attacks late takes the channel back from the Digidrum that plays on it: in the tune it comes
    // after the hit, which it cuts.
    if (t == drumCh_ && L.dlyF.note >= 0) drumCh_ = -1;
    if (t == drumCh_) L.gateOn = false;
    else laneStep(t, L.dlyF);
    stepDuration_ = keep;
}

void ReplayModel::divStep(int t) noexcept {
    Lane& L = lanes_[size_t(t)];
    if (L.ownLen > 0) {  // with its own length: k modulo it, the stream back at its start at 0
        if (L.pos == 0) {
            L.ptr = L.start;
            L.emptyLeft = 0;
        }
        L.pos = L.pos + 1 >= L.ownLen ? 0 : L.pos + 1;
    }
    const Fields x = decode(t);
    trackStep(t, x, divOffset(L.subD, L.divP, L.divQ));
}

// seqTick(): one step of all the tracks.
void ReplayModel::step() noexcept {
    if (!started_) {
        started_ = true;
        step_ = 0;
        item_ = 0;
        loadItem(true);
    } else if (++step_ >= steps_) {
        step_ = 0;
        ++item_;
        if (onePass_ && item_ == loopItem_) {  // the end of the Song played once
            ended_ = true;
            return;
        }
        if (item_ >= items_) item_ = loopItem_;
        loadItem(false);
        polyStep(true);
    } else {
        polyStep(false);
    }
    drumEnds(stepAcc_);
    std::array<Fields, kSyrStreams> f;
    for (int t = 0; t < tracks_; ++t)
        if (t >= kSyrTracks || !lanes_[size_t(t)].divQ) f[size_t(t)] = decode(t);  // (a divided track: as it plays)
    const bool ticks = u8(song_) == 0;
    int32_t d;
    if (ticks) {
        for (int t = 0; t < tracks_; ++t)  // Sxx: the last track wins
            if (f[size_t(t)].speed > 0) speed_ = std::min(f[size_t(t)].speed, 31);
        const int glen = std::max<int>(1, u8(song_ + 2));
        d = int32_t(speed_ + u8(song_ + 4 + size_t(step_ % glen))) << 16;
    } else {
        if (const uint16_t row = u16(pattern_ + 2); row) {
            const int b = u8(size_t(row) + size_t(step_));
            if (b >= 32) cmdBpm_ = b;
        }
        const int bpm = cmdBpm_ ? cmdBpm_ : entryBpm_;
        d = bpm ? int32_t(u32(song_ + 20) / uint32_t(bpm)) : int32_t(u32(song_ + 24));
    }
    stepDuration_ = d;
    // The tracks of the channels whose fields of the row hold a note: active, not at a division of their own.
    rowNotes_ = 0;
    for (int t = 0; t < kSyrTracks; ++t)
        if (((trackMask_ >> t) & 1u) && !lanes_[size_t(t)].divQ && f[size_t(t)].note >= 0) rowNotes_ |= 1 << t;
    for (int t = 0; t < kSyrTracks; ++t) {
        if (!((trackMask_ >> t) & 1u)) continue;
        Lane& L = lanes_[size_t(t)];
        if (!L.divQ) {
            trackStep(t, f[size_t(t)], d);
            continue;
        }
        // A division of its own: its steps that start within this one, at divC / divQ of it and every
        // divP / divQ after; the first at once when it starts with it, the others counted down.
        L.subBase = stepAcc_;
        L.subD = d;
        L.subU = L.divC;
        L.subOn = false;
        int c = L.divC;
        while (c < L.divQ) c += L.divP;
        L.divC = c - L.divQ;
        if (L.subU >= L.divQ) continue;
        if (L.subU == 0) {
            divStep(t);
            L.subU += L.divP;
        }
        if (L.subU < L.divQ) {
            L.subOn = true;
            L.subAcc = L.subBase + divOffset(d, L.subU, L.divQ) - sample16_;
        }
    }
    if ((trackMask_ >> kSyrDrumTrack) & 1u) drumStep(f[size_t(kSyrDrumTrack)], d);
    for (int k = 0; dma_ && k < kSyrDmaTracks; ++k)
        if ((trackMask_ >> (kSyrDmaTrack0 + k)) & 1u) dmaStep(k, f[size_t(kSyrDmaTrack0 + k)], d);
    if (tone_) {  // bxx, txx: from this step on
        if (f[size_t(kSyrToneTrack)].bass >= 0) bass_ = std::min(f[size_t(kSyrToneTrack)].bass, 12);
        if (f[size_t(kSyrToneTrack)].treble >= 0) treble_ = std::min(f[size_t(kSyrToneTrack)].treble, 12);
        for (size_t k = 0; k < lmc_.size(); ++k)
            if (f[size_t(kSyrToneTrack)].lmc[k] >= 0) lmc_[k] = f[size_t(kSyrToneTrack)].lmc[k];
    }
    stepAcc_ += d;
}
// The step of a DMA track. Its voice changes from one tick's buffer to the next only: the gate and the Cxx of the
// step before, when they come before this step, are played here, the others after the events of the tick.
void ReplayModel::dmaStep(int k, const Fields& f, int32_t d) noexcept {
    Lane& L = lanes_[size_t(kSyrDmaTrack0 + k)];
    DmaVoice& v = dmaV_[size_t(k)];
    if (L.gateOn && L.gateAcc < stepAcc_) {
        L.gateOn = false;
        dmaRelease(k);
    }
    if (L.cutOn && L.cutAcc < stepAcc_) {
        v.on = false;
        L.gateOn = false;
        L.tiedHold = false;
    }
    L.cutOn = false;
    L.rtgOn = false;  // a step ends the RTG of the one before
    if (f.sync >= 0) sync_ = f.sync;
    // Dxx: the note, the tie or the release of the step at tick xx; its Cxx counts from the row.
    if (f.delay > 0 && (int32_t(f.delay) << 16) < d) {
        L.dlyOn = true;
        L.dlyAcc = stepAcc_ + (int32_t(f.delay) << 16) - sample16_;
        L.dlyRest = d - (int32_t(f.delay) << 16);
        L.dlyF = f;
    } else {
        L.dlyOn = false;
        dmaNote(k, f);
    }
    if (f.cut == 0) {
        v.on = false;
        L.gateOn = false;
        L.tiedHold = false;
        L.rtgOn = false;
    } else if (f.cut > 0 && (int32_t(f.cut) << 16) < d) {
        L.cutOn = true;
        L.cutAcc = stepAcc_ + (int32_t(f.cut) << 16) - sample16_;
    }
}
// The step of a DMA track delayed by Dxx, at its tick (stepAcc_), lasting `rest`: the gate and the Cxx that come
// before it first, as at a step.
void ReplayModel::dmaLate(int k) noexcept {
    Lane& L = lanes_[size_t(kSyrDmaTrack0 + k)];
    DmaVoice& v = dmaV_[size_t(k)];
    L.dlyOn = false;
    if (L.gateOn && L.gateAcc < stepAcc_) {
        L.gateOn = false;
        dmaRelease(k);
    }
    if (L.cutOn && L.cutAcc < stepAcc_) {
        L.cutOn = false;
        v.on = false;
        L.gateOn = false;
        L.tiedHold = false;
    }
    const int32_t keep = stepDuration_;
    stepDuration_ = L.dlyRest;
    dmaNote(k, L.dlyF);
    stepDuration_ = keep;
}
// The note, the tie or the release of a step of DMA track k, at stepAcc_, the step lasting stepDuration_.
void ReplayModel::dmaNote(int k, const Fields& f) noexcept {
    Lane& L = lanes_[size_t(kSyrDmaTrack0 + k)];
    DmaVoice& v = dmaV_[size_t(k)];
    if (f.note >= 0) {
        L.ins = f.ins >= 0 ? f.ins : u16(size_t(dma_) + 10 + 2 * size_t(k));
        dmaAttack(k, f.note, f.vol);
        // RTG: the note struck again every step / hits, at the volume table of its hits (the high nibble).
        L.rtgOn = f.rtg > 0;
        if (L.rtgOn) {
            const int hits = std::min(f.rtg, 3) + 1;
            L.rtgLeft = hits - 1;
            L.rtgPeriod = std::max<int32_t>(1, stepDuration_ / hits);
            L.rtgAcc = stepAcc_ + L.rtgPeriod - sample16_;
            L.rtgNote = f.note;
            L.rtgVol = f.vol;
        }
        L.tiedHold = f.tie;
        L.gateOn = !f.tie;
        const uint32_t g = f.gat >= 0 ? uint32_t(f.gat) : u16(size_t(dma_) + 26 + 2 * size_t(k));
        L.gateAcc = stepAcc_ + gateTime(g, stepDuration_, sample16_);
    } else if (f.tie && L.tiedHold && v.on) {
        if (f.gat >= 0) {
            L.gateOn = true;
            L.gateAcc = stepAcc_ + gateTime(uint32_t(f.gat), stepDuration_, sample16_);
        }
        v.vol = u8(size_t(dma_) + 42 + 16 * size_t(k) + size_t(f.vol)) & 15;
    } else {
        L.tiedHold = false;
        dmaRelease(k);
        L.gateOn = false;
    }
}
// A note on DMA track k: the voice takes the track's sound (block +202, kSyrDmaSoundSize bytes each), its step for
// the note from the sound's step table (+10) and its level from the track's volume table (block +42); a sound with no
// samples (+4 is 0) leaves the voice off.
void ReplayModel::dmaAttack(int k, int note, int vol) noexcept {
    DmaVoice& v = dmaV_[size_t(k)];
    v.snd = uint16_t(size_t(dma_) + kSyrDmaSounds + kSyrDmaSoundSize * size_t(lanes_[size_t(kSyrDmaTrack0 + k)].ins));
    v.on = u32(v.snd + 4) != 0;
    v.pos = 0;
    v.frac = 0;
    v.step = u32(size_t(u16(v.snd + 10)) + 4 * size_t(note));
    v.vol = u8(size_t(dma_) + 42 + 16 * size_t(k) + size_t(vol)) & 15;
}
// The release of a note: a looped sound stops, a sound without loop plays to its end.
void ReplayModel::dmaRelease(int k) noexcept {
    DmaVoice& v = dmaV_[size_t(k)];
    if (v.on && (u16(v.snd + 8) & 1)) v.on = false;
}
// The buffer of the tick: the voices added one after the other, each from where the tick before left it.
void ReplayModel::dmaMixTick(bool played) noexcept {
    for (int k = 0; played && k < kSyrDmaTracks; ++k) {
        Lane& L = lanes_[size_t(kSyrDmaTrack0 + k)];
        DmaVoice& v = dmaV_[size_t(k)];
        if (L.gateOn && L.gateAcc <= 0) {
            L.gateOn = false;
            dmaRelease(k);
        }
        if (L.cutOn && L.cutAcc <= 0) {
            L.cutOn = false;
            v.on = false;
            L.gateOn = false;
            L.tiedHold = false;
            L.rtgOn = false;  // 
        }
    }
    dmaAcc_ += u32(size_t(dma_) + 2);
    dmaLen_ = std::min<size_t>(2 * size_t(dmaAcc_ >> 16), dmaBuf_.size());
    dmaAcc_ &= 0xffff;
    std::array<int, kSyrDmaBuffer> sum{};
    int sounding = 0;
    for (int k = 0; k < kSyrDmaTracks; ++k) {
        DmaVoice& v = dmaV_[size_t(k)];
        if (v.on) {
            const uint32_t length = u32(v.snd + 4);
            if (v.pos >= length) {
                if (u16(v.snd + 8) & 1) v.pos %= length;
                else v.on = false;
            }
        }
        dmaSeen_[size_t(k)] = v;
        if (!v.on) continue;
        ++sounding;
        const size_t data = size_t(u32(v.snd)) + v.pos;
        const auto& vt = dmaVt_[size_t(v.vol & 15)];
        uint32_t p = v.frac;
        for (size_t i = 0; i < dmaLen_; ++i) {
            sum[i] += vt[u8(data + (p >> 16))];
            p += v.step;
        }
        v.pos += p >> 16;
        v.frac = uint16_t(p & 0xffff);
    }
    dmaBusiest_ = std::max(dmaBusiest_, sounding);
    for (size_t i = 0; i < dmaLen_; ++i) {
        dmaLow_ = std::min(dmaLow_, sum[i]);
        dmaHigh_ = std::max(dmaHigh_, sum[i]);
        dmaBuf_[i] = int8_t(sum[i] & 0xff);
    }
}

// laneStep() of the Digidrum track: Hxx, a CUT alone, a hit (laneTrigger() and setupVoice() of a Digidrum).
void ReplayModel::drumStep(const Fields& f, int32_t d) noexcept {
    if (f.src > 0) digiCh_ = std::min(f.src - 1, 2);
    if (f.sync >= 0) sync_ = f.sync;
    Lane& L = lanes_[size_t(kSyrDrumTrack)];
    // Dxx: the hit, or the CUT, of the step at tick xx.
    if (f.delay > 0 && (int32_t(f.delay) << 16) < d) {
        L.dlyOn = true;
        L.dlyAcc = stepAcc_ + (int32_t(f.delay) << 16) - sample16_;
        L.dlyRest = d - (int32_t(f.delay) << 16);
        L.dlyWhole = d;
        L.dlyF = f;
        // C00 with a hit that waits (cutLine(), what the import writes): the hit that plays stops at the start of
        // the row.
        if (f.note >= 0 && f.cut == 0 && lastCh_ >= 0 && voices_[size_t(lastCh_)].gen == kSyrGenDrum &&
            voices_[size_t(lastCh_)].state == On) {
            cut(lastCh_, uint32_t(-stepAcc_));
            touch(lastCh_);
        }
    } else {
        L.dlyOn = false;
        drumHit(f, d, d);
    }
}

// The hit or the CUT of a step of the Digidrum track, at stepAcc_: the step lasts d from there (the rest of its row
// after a Dxx), the steps a hit is held over after it `whole`.
void ReplayModel::drumHit(const Fields& f, int32_t d, int32_t whole) noexcept {
    const auto lives = [&](int ch) {
        return ch >= 0 && voices_[size_t(ch)].gen == kSyrGenDrum && voices_[size_t(ch)].state == On;
    };
    if (f.note < 0) {
        if (f.cut >= 0 && lives(lastCh_)) {
            release(lastCh_, kSyrRelFade, uint32_t(-stepAcc_));
            touch(lastCh_);
        }
        return;
    }
    const size_t rec = size_t(drums_) + 2 + size_t(f.note) * kSyrDrumSize;
    // An Hxx on the hit's line wins over the sample's own channel.
    const int ch = f.src <= 0 && u8(rec + 16) < 3 ? u8(rec + 16) : digiCh_;
    if (!drums_ || f.note >= u16(drums_) || !((timers_ >> ch) & 1)) return;  // no timer for the channel: no hit
    // Digidrum priority Note: the track of the channel holds a note in this row, which plays.
    if ((u8(51) & 1) && ((rowNotes_ >> ch) & 1)) return;
    if (lastCh_ != ch && lives(lastCh_)) {  // the hit that plays on another channel stops there
        cut(lastCh_, uint32_t(-stepAcc_));
        touch(lastCh_);
    }
    echoRelease(ch, stepAcc_);
    Voice& v = voices_[size_t(ch)];
    // A hit that takes the channel of a note held by a track keeps that note, given back at the hit's end; a hit
    // after a hit keeps the note the first one took. In Ticks only.
    if (u8(song_) == 0 && v.state == On && !v.echo && v.gen != kSyrGenDrum) {
        held_[size_t(ch)] = v;
        heldMask_ = uint8_t(heldMask_ | 1 << ch);
    } else if (!(v.gen == kSyrGenDrum && v.state != Off)) {
        heldMask_ = uint8_t(heldMask_ & ~(1 << ch));
    }
    v = Voice{};
    v.state = On;
    v.age = ++stamp_;
    v.gen = kSyrGenDrum;
    v.snd = uint16_t(rec);
    v.note = f.note;
    v.tp = u16(rec + 10);
    v.vol4 = u8(u32(rec)) & 15;  // the first value: in the volume register when the timer starts
    v.setting = u16(rec + 8);
    v.fxStart = true;
    v.late = uint16_t(-stepAcc_);
    lanes_[size_t(ch)].gateOn = false;  // the gate of the note it replaces has nothing left to release
    touch(ch);
    lastCh_ = drumCh_ = ch;
    drumLife_ = int32_t(std::min<int64_t>(int64_t(stepAcc_) + u32(rec + 12), INT32_MAX));
    // The hit is cut at the end of its steps: a quarter of a tick before, with Ticks, and one host sample
    // early as every countdown.
    // A held hit goes on until the next one when that one waits for a Dxx: its ticks in the high byte of
    // the hold, counted when they fit in a step.
    const int hold = f.gat > 0 ? std::max(f.gat & 0xff, 1) : 1;
    const int32_t ext = f.gat > 0 && (int32_t(f.gat >> 8) << 16) < whole ? int32_t(f.gat >> 8) << 16 : 0;
    const int64_t t = std::max<int64_t>(
        std::min<int64_t>(int64_t(hold) * whole, 0x3fffffff) - (whole - d) + ext - (u8(song_) == 0 ? 0x4000 : 0), sample16_);
    Lane& L = lanes_[size_t(kSyrDrumTrack)];
    L.gateOn = true;
    L.gateAcc = stepAcc_ + int32_t(t) - sample16_;
}

// The Digidrum voice of the track's last hit, at time `at` (16.16 ticks from the current tick, 0 or before): over
// when its sample is, or the fade that cut it.
void ReplayModel::drumEnds(int32_t at) noexcept {
    if (drumCh_ < 0) return;
    const Voice& v = voices_[size_t(drumCh_)];
    bool over = drumLife_ <= at;
    if (!over && v.state == Fade) {
        const int64_t age = int64_t(v.relAge) + at;
        over = age >= 0 && fadeStepsAt(uint32_t(age)) >= v.fadeLen;
    }
    if (over) voiceOff(drumCh_);
}

// gate × the step, less one host sample (the countdown of the engine reaches zero one sample early).
static int32_t gateTime(uint32_t g15, int32_t d, uint16_t sample16) noexcept {
    const uint32_t hi = uint32_t(d) >> 16, lo = uint32_t(d) & 0xffff;
    int32_t x = int32_t(((hi * g15) << 1) + ((lo * g15) >> 15));
    if (x < sample16) x = sample16;
    return x - sample16;
}

// laneStep() of a melodic track.
void ReplayModel::laneStep(int t, const Fields& f) noexcept {
    Lane& L = lanes_[size_t(t)];
    Voice& v = voices_[size_t(t)];
    const bool sounding = v.state == On && !v.echo;
    // (ties, slides and a note reached by a slide keep the sounding note's instrument)
    if (f.note >= 0 && !(L.slidePend && sounding)) L.ins = f.ins >= 0 ? f.ins : u16(36 + 2 * size_t(t));
    auto relevel = [&] {  // VOL of a held step
        const size_t snd = u16(sounds_ + 2 + 2 * size_t(L.ins));
        const uint8_t b = u8(size_t(atten_ + (t + L.att) * 256) + size_t(u8(snd + 2)) * 16 + size_t(f.vol));
        const uint8_t vb = b & 15, sub = b >> 4;  // (the steps VOL takes off: Subtracted)
        if (vb != v.volBase || sub != v.vsub) {
            v.volBase = vb;
            v.vsub = sub;
            if (!v.vblOn) v.vol4 = uint8_t(std::max(0, vb - sub));
        }
        touch(t);
    };
    if (f.note < 0) {
        if (L.slidePend && (f.sld || f.tie) && sounding) {  // SLD/TIE: the slid note goes on
            if (f.slc > 0 && v.glide > 0 && f.slc != v.curve) reshape(t, f.slc);
            mixDef(t, f.src);
            relevel();
            return;
        }
        if (f.tie && L.tiedHold && sounding) {
            mixDef(t, f.src);
            // heldStep(): GAT on the last tied step, VOL.
            if (f.gat >= 0) {
                L.gateOn = true;
                L.gateAcc = stepAcc_ + gateTime(uint32_t(f.gat), stepDuration_, sample16_);
            }
            relevel();
            // The track arpeggio on the held note: it starts there, or Jxx 0 stops it, the note at its pitch.
            L.arpVol = f.vol;
            if (L.arpSw && arpOf(t)) {
                if (L.arpNote < 0) arpArm(t, L.held, f.vol, f.src);
            } else if (L.arpNote >= 0 && f.arp == 0) {
                L.arpNote = -1;
                L.arpSet = false;
                if (v.state != Off) retune(t, L.held);
            }
            // RTG on the held step: the held note struck again at once, then at its level × 0.92.
            if (f.rtg > 0) {
                const int note = v.note;
                attack(t, note, f.vol);
                applyMix(t, f.src);
                armRtg(t, f, note);
            }
            return;
        }
        L.tiedHold = L.slidePend = false;
        if (v.state == On && !v.echo) {
            release(t, kSyrRelFade, uint32_t(-stepAcc_));
            touch(t);
        }
        L.gateOn = false;
        L.arpNote = -1;  // (the arpeggio follows the release)
        return;
    }
    L.held = f.note;
    if (L.slidePend && sounding) {
        // The note before carried SLD: the slide already goes to this one; another note: a short catch-up.
        if (int32_t(v.note) * 256 + v.fine != int32_t(f.note) * 256) {
            const uint32_t g = f.gat >= 0 ? uint32_t(f.gat) : u16(30 + 2 * size_t(t));
            // (0.85 × the shorter of the gate and the step, in whole ticks: (x / 16 × 17 / 20 + 2048) / 4096)
            const uint32_t x = uint32_t(std::min(gateTime(g, stepDuration_, sample16_), stepDuration_));
            const uint32_t y = (x >> 4) * 17 / 20;
            slideTo(t, f.note, int(std::max<uint32_t>(1, (y + 2048) >> 12)));
        } else {
            holdGlide(t);
        }
        v.slcOv = std::max(f.slc, 0);
        if (f.sld) armSlide(t, f);
        mixDef(t, f.src);
    } else if (L.arpSw && arpOf(t)) {  // the step played by the track arpeggio
        if (v.state == On && !v.echo) {  // the note before released first
            release(t, kSyrRelFade, uint32_t(-stepAcc_));
            touch(t);
        }
        arpArm(t, f.note, f.vol, f.src);
    } else {
        L.arpNote = -1;
        L.arpRun = L.arpSet = false;
        attack(t, f.note, f.vol);
        applyMix(t, f.src);
        v.slcOv = std::max(f.slc, 0);
        if (f.sld) armSlide(t, f);
        if (f.rtg > 0) armRtg(t, f, f.note);
    }
    L.slidePend = f.sld;
    L.tiedHold = f.tie || f.sld;
    if (L.tiedHold) {
        L.gateOn = false;
    } else {
        L.gateOn = true;
        // An arpeggio step fills the whole step.
        const uint32_t g = L.arpNote >= 0 ? 32768u : f.gat >= 0 ? uint32_t(f.gat) : u16(30 + 2 * size_t(t));
        L.gateAcc = stepAcc_ + gateTime(g, stepDuration_, sample16_);
    }
}

// ------------------------------------------------------------------------------- Track arpeggio
uint16_t ReplayModel::arpOf(int t) const noexcept {
    const size_t snd = u16(sounds_ + 2 + 2 * size_t(lanes_[size_t(t)].ins));
    return rtgAtten_ ? u16(snd + 134) : 0;
}

// Synced: k / bpm, the remainders carried from one step to the next (rem), so that the steps of the arpeggio fall
// where the steps of the Song do. The remainder added whole, as STYMREPL's arpper does (it was clamped to
// bpm - 1 here, which differed from the routine after a tempo change); on 32 bits as there.
int32_t ReplayModel::arpPeriod(uint16_t tab, uint32_t& rem) const noexcept {
    const uint32_t k = u32(size_t(tab) + 4);
    if (!(u8(tab) & 1)) return int32_t(std::max<uint32_t>(1, k));
    const uint32_t bpm = std::max<uint32_t>(1, uint32_t(cmdBpm_ ? cmdBpm_ : entryBpm_ ? entryBpm_ : songTempo_));
    const uint64_t n = uint32_t(k + rem);
    rem = uint32_t(n % bpm);
    return int32_t(std::max<uint64_t>(1, n / bpm));
}

// The arpeggio starts on the note: its first step at once (the engine's phase at 1), the next ones a step of it
// apart, the first of them a sample sooner (the phase counted from the sample of the step).
void ReplayModel::arpArm(int t, int note, int vol, int src) noexcept {
    Lane& L = lanes_[size_t(t)];
    L.arpTab = arpOf(t);
    L.arpNote = note;
    L.arpVol = vol;
    L.arpSrc = src;
    L.arpStep = 0;
    L.arpRun = true;
    L.arpRem = 0;
    arpTick(t);
    L.arpAcc = stepAcc_ + arpPeriod(L.arpTab, L.arpRem) - sample16_;
}

// laneArpTick() and laneArpNote(): the next note of the turn on the step's note, a fresh attack that carries on the
// envelope and the frames of the note before; on the release of the last note, its pitch alone.
void ReplayModel::arpTick(int t) noexcept {
    Lane& L = lanes_[size_t(t)];
    Voice& v = voices_[size_t(t)];
    const bool rel = L.arpNote < 0 && v.state == Release && !v.echo;
    if (L.arpNote < 0 && !(rel && L.arpSet)) return;
    const size_t tab = L.arpTab;
    const int p = std::max<int>(1, u8(tab + 1)), q = std::max<int>(1, u8(tab + 2));
    const int off = s8(tab + 8 + size_t(L.arpStep % p));
    const int vol = u8(tab + 8 + size_t(p) + size_t(L.arpStep % q));
    ++L.arpStep;
    const int root = L.arpNote >= 0 ? L.arpNote : L.arpRoot;
    L.arpRoot = root;
    L.arpSet = true;
    const int note = std::clamp(root + off, 0, 127);
    if (rel) {
        retune(t, note);
        return;
    }
    const Voice was = v;
    const bool carry = was.state == On && !was.echo && was.vblOn;
    if (vol == 0) {  // a silent step: the note before cut
        if ((v.state == On || v.state == Release) && !v.echo) {
            cut(t, uint32_t(-stepAcc_));
            touch(t);
        }
        return;
    }
    attack(t, note, L.arpVol);
    applyMix(t, L.arpSrc);
    if (carry && v.vblOn && v.snd == was.snd) {
        v.frame = was.frame;
        v.adsrLevel = was.adsrLevel;
        v.ornPos = was.ornPos;
        v.ornFrm = was.ornFrm;
        if (v.bankStart == was.bankStart) {  // the same table of the bank goes on too
            v.bank = was.bank;
            v.bankFrm = was.bankFrm;
        }
        v.vibPhase = was.vibPhase;
        v.lfoAt = was.lfoAt;
        v.late = was.late;  // (the envelope's time from the first note's attack)
        touch(t);
    }
}

void ReplayModel::retune(int ch, int note) noexcept {
    Voice& v = voices_[size_t(ch)];
    v.note = note;
    v.pCur = v.p1 = int32_t(note) * 256 + int16_t(u16(v.snd + 8)) + v.fine;
    v.glide = 0;
    v.tp = period(v.pCur);
    if (v.gen) v.setting = timerOf(v, 0);
    touch(ch);
}

void ReplayModel::mixDef(int t, int src) noexcept {
    Voice& v = voices_[size_t(t)];
    if (src) {
        applyMix(t, src);
    } else if (!v.mixOv) {
        v.toneOn = (v.flags & kSyrTone) != 0;
        v.noiseOn = (v.flags & kSyrNoise) != 0;
        v.envVol = v.baseEnv;
        touch(t);
    }
}

// ------------------------------------------------------------------------------------------- Slides
// armSlide(): towards the target note, over its k steps at the length of this one, unless it is the note already.
void ReplayModel::armSlide(int t, const Fields& f) noexcept {
    const Voice& v = voices_[size_t(t)];
    if (f.sldTgt < 0 || int32_t(f.sldTgt) * 256 == int32_t(v.note) * 256 + v.fine) return;
    const int64_t x = int64_t(stepDuration_) * std::max(1, f.sldK);
    slideTo(t, f.sldTgt, int(std::max<int64_t>(1, (x + 32768) >> 16)));
}

// slideTo(): from the pitch of now to the note, in `steps` steps one tick apart; the first one tick after the
// step, or after the last step of a slide stopped (glidePhase).
void ReplayModel::slideTo(int t, int note, int steps) noexcept {
    Voice& v = voices_[size_t(t)];
    stopGlide(t);
    v.note = note;
    v.fine = 0;
    v.p0 = v.pCur;
    v.p1 = int32_t(note) * 256 + int16_t(u16(v.snd + 8));
    v.glide = v.glideN = steps;
    v.gq = 0;
    v.gdq = steps > 1 ? uint32_t((uint64_t(1) << 32) / uint32_t(steps)) : 0;
    v.curve = std::min(v.slcOv, 13);
    if (const uint16_t tuned = u16(v.snd + 116); tuned && v.gen) v.envPeriod = u16(size_t(tuned) + 2 * size_t(note));
    v.glAcc = std::max(stepAcc_, stepAcc_ - v.glCarry + 65536);
    v.glCarry = 0;
}

// stopGlide(): the share of a step begun since the last one is kept for the next slide.
void ReplayModel::stopGlide(int t) noexcept {
    Voice& v = voices_[size_t(t)];
    if (v.glide > 0) v.glCarry = std::clamp(stepAcc_ - (v.glAcc - 65536), 0, 65536);
    v.glide = 0;
}

void ReplayModel::holdGlide(int t) noexcept {
    Voice& v = voices_[size_t(t)];
    stopGlide(t);
    if (v.pCur != v.p1) {
        v.pCur = v.p1;
        v.tp = period(v.pCur);
        if (v.gen) v.setting = timerOf(v, 0);
    }
    touch(t);
}

// reshapeSlide(): a CRV in the middle of a slide, the same target from the pitch of now in the steps left.
void ReplayModel::reshape(int t, int curve) noexcept {
    Voice& v = voices_[size_t(t)];
    v.p0 = v.pCur;
    v.glideN = v.glide;
    v.gq = 0;
    v.gdq = v.glide > 1 ? uint32_t((uint64_t(1) << 32) / uint32_t(v.glide)) : 0;
    v.curve = std::min(curve, 13);
}

// The profile at the voice's position, in 1/16384 of the interval (Linear and the like: in 1/65536, as < 0).
int32_t ReplayModel::slideShape(const Voice& v) const noexcept {
    const uint32_t t16 = v.gq >> 16;
    switch (v.curve) {
    case 4: {  // Stepped: six plateaus, the last one on the target
        const int k = std::min(5, (v.glideN - v.glide) * 6 / v.glideN);
        return int32_t((k * 16384 + 2) / 5);
    }
    default:
        if (const uint16_t tab = slides_ ? u16(size_t(slides_) + 2 * size_t(v.curve)) : 0) {
            const size_t at = size_t(tab) + 2 * size_t(t16 >> 7);
            const int32_t a = int16_t(u16(at)), b = int16_t(u16(at + 2));
            return a + (((b - a) * int32_t(t16 & 127)) >> 7);
        }
        return -1 - int32_t(t16);  // Linear, Chromatic, Scale-locked (Random walk: Linear)
    }
}

// log2(x) of x > 0 in 1/16384 octave: the place of its top bit, then the 16 bits below it in the module's table of
// log2(1 + i / 512) (513 s16, the Period curve's), interpolated.
int32_t ReplayModel::log2Of(uint32_t x) const noexcept {
    int32_t e = 31;
    while (!(x & 0x80000000u)) x <<= 1, --e;
    const uint32_t m = (x >> 15) & 0xffff;
    const size_t at = size_t(u16(size_t(slides_) + 26)) + 2 * size_t(m >> 7);
    const int32_t a = int16_t(u16(at)), b = int16_t(u16(at + 2));
    return e * 16384 + a + (((b - a) * int32_t(m & 127)) >> 7);
}

// The tone period of a pitch in 12.4, unrounded: the 12.4 period of its semitone times 2^(-f/3072) (period()'s
// before its rounding to a whole period).
uint32_t ReplayModel::period16(int32_t pitch) const noexcept {
    int n = pitch >> 8, f = pitch & 255;
    if (n < 0) n = 0, f = 0;
    if (n > 127) n = 127, f = 0;
    const uint32_t b = u16(bases_ + 2 * size_t(n));
    if (f == 0) return b;
    return (b * u16(factors_ + 24 + 2 * size_t(f)) + 32768) >> 16;
}

// The Period curve: the tone period linear from the start's to the target's (12.4), P0 + (P1 - P0) x t
// (16.16), back to a pitch, the start's moved by log2(P0 / P) x 3072.
int32_t ReplayModel::periodSlide(const Voice& v) const noexcept {
    const uint32_t p0 = period16(v.p0), p1 = period16(v.p1), t16 = v.gq >> 16;
    const uint32_t x = p1 >= p0 ? (p0 << 16) + (p1 - p0) * t16 : (p0 << 16) - (p0 - p1) * t16;
    const int32_t d = log2Of(p0 << 16) - log2Of(x);
    return v.p0 + ((d * 3 + 8) >> 4);
}

// The steps of the slides due by `limit` (16.16 ticks from the current tick), voice by voice: a slide only meets
// the steps of its track (they stop it, change its curve or start another), so the countdowns of the tracks may
// come before or after it.
void ReplayModel::glides(int32_t limit) noexcept {
    for (int t = 0; t < 3; ++t) {
        Voice& v = voices_[size_t(t)];
        while (v.glide > 0 && v.state != Off && v.glAcc <= limit) {
            const int32_t keep = stepAcc_;
            stepAcc_ = v.glAcc;
            glideStep(t);
            stepAcc_ = keep;
        }
    }
}

// glideStep(): one step of the slide, the pitch on the curve, quantised for Chromatic and Scale-locked, the last
// one on the target (except Custom).
void ReplayModel::glideStep(int t) noexcept {
    Voice& v = voices_[size_t(t)];
    --v.glide;
    v.gq += v.gdq;
    const int32_t dp = v.p1 - v.p0;
    int32_t p = v.p1;
    if (v.glide > 0 || v.curve == 12) {
        const int32_t sh = v.glide > 0 ? slideShape(v) : 0;
        if (v.glide == 0) p = v.p0 + ((dp * int32_t(int16_t(u16(size_t(u16(size_t(slides_) + 24)) + 1024))) + 8192) >> 14);
        else if (v.curve == 13) p = periodSlide(v);
        else if (sh < 0) p = v.p0 + ((dp * (-1 - sh) + 32768) >> 16);
        else p = v.p0 + ((dp * sh + 8192) >> 14);
        if (v.curve == 7 || v.curve == 8) {  // the nearest note, or the nearest degree of the scale
            int n = (p + 128) >> 8;
            if (v.curve == 8) n += s8(size_t(slides_) + 28 + size_t(std::clamp(n, 0, 127)));
            p = n * 256;
        }
    }
    v.pCur = p;
    v.tp = period(p);
    if (v.gen) v.setting = timerOf(v, 0);
    if (v.glide > 0) v.glAcc += 65536;
    else v.glCarry = 0;
    touch(t);
}

// RTG: rtg + 1 hits in the step, the first at its start, the others every step / (rtg + 1).
void ReplayModel::armRtg(int t, const Fields& f, int note) noexcept {
    Lane& L = lanes_[size_t(t)];
    const int hits = std::min(f.rtg, 3) + 1;
    L.rtgLeft = hits - 1;
    L.rtgPeriod = std::max<int32_t>(1, stepDuration_ / hits);
    L.rtgAcc = stepAcc_ + L.rtgPeriod - sample16_;
    L.rtgNote = note;
    L.rtgVol = f.vol;
    L.rtgSrc = f.src;
    L.rtgOn = rtgAtten_ != 0;
}

// setupVoice() of a Chip Voice in Authentic 3ch.
void ReplayModel::attack(int t, int note, int vol, bool rtg) noexcept {
    const Lane& L = lanes_[size_t(t)];
    const size_t snd = u16(sounds_ + 2 + 2 * size_t(L.ins));
    echoRelease(t, stepAcc_);
    // (the table of the bank the track's last Mxx names, 0 for one the module does not hold)
    const uint16_t tab = L.modTab > 0 && L.modTab <= u8(73) ? u16(kSyrHeaderSize + 2 * size_t(L.modTab - 1)) : 0;
    setup(t, snd, note, u8(size_t((rtg ? rtgAtten_ : atten_) + (t + L.att) * 256) + size_t(u8(snd + 2)) * 16 + size_t(vol)),
          L.fine, L.shape, true, tab);
    if (!rtg) echoAttack(t, snd, note, vol);  // (the hits of RTG after the first: none, reported)
}

// The voice of channel ch at its attack: sound snd, its 4-bit volume, the fine tune and the shape of the lane's
// commands; lane: the CMD row's slides reach it (not a repeat of the echo).
void ReplayModel::setup(int ch, size_t snd, int note, uint8_t volBase, int fine, int shape, bool lane,
                        uint16_t tab) noexcept {
    const Lane& L = lanes_[size_t(ch)];
    Voice& v = voices_[size_t(ch)];
    const uint8_t fl = u8(snd);
    v = Voice{};
    v.snd = uint16_t(snd);
    v.flags = fl;
    v.state = On;
    v.age = ++stamp_;
    v.note = note;
    v.fine = fine;
    v.volBase = volBase & 15;  // the 4-bit volume, and in the high nibble the steps VOL takes off
    v.vsub = volBase >> 4;
    v.vol4 = uint8_t(std::max(0, v.volBase - v.vsub));
    v.toneOn = v.baseTone = (fl & kSyrTone) != 0;
    v.noiseOn = v.baseNoise = (fl & kSyrNoise) != 0;
    v.envVol = v.baseEnv = (fl & kSyrEnv) != 0;  // (never for a SID sound, always for a Sync Buzzer)
    v.pad = u8(snd + 39) != 0;  // (the sound's flag in the voice's image, O_PAD)
    v.gen = (timers_ >> ch) & 1 ? u8(snd + 108) : 0;
    if (v.gen) {
        v.fxStart = true;
        v.setting = timerOf(v, 0);
    }
    v.noisePeriod = v.baseNoisePeriod = u8(snd + 1);
    v.envPeriod = u16(snd + 4);
    if (const uint16_t tuned = u16(snd + 116); tuned && v.gen)  // a tuned Sync Buzzer: the period of its note
        v.envPeriod = u16(size_t(tuned) + 2 * size_t(note));
    v.shape = shape ? uint8_t(shape) : u8(snd + 3);
    v.atkNoiseOn = u8(snd + 16) > 0;
    v.restart = true;
    v.pCur = v.p1 = int32_t(note) * 256 + int16_t(u16(snd + 8)) + v.fine;
    v.tp = period(v.pCur);
    const bool table = (fl & kSyrTable) && !L.modOff;
    v.lfo = u16(snd + 124);
    v.vblOn = table || (fl & kSyrAdsr) || u16(snd + 10) > 0 || (lane && (L.volSpeed || L.noiseSpeed)) ||
              u8(snd + 16) > 0 || v.lfo || chipOf(snd);
    v.echo = !lane;
    v.chipIx = lane ? L.vibStart : 0;  // (a repeat of the echo from the cycle's first step)
    // Free run (bit 1 of the cycle's flags): the step the track's cycle has reached at this call; a repeat of
    // the echo, the cycle from the first call.
    if (const size_t cv = chipOf(snd); cv && (u8(cv + 1) & 2))
        v.chipIx = int((ticks_ - (lane ? L.vibOrigin : 0)) % u8(cv));
    v.late = uint16_t(-stepAcc_);
    // Its table of the bank: from its first step; a drum has none.
    if (tab && u8(snd + 108) != kSyrGenDrum) v.bankStart = v.bank = tab;
    touch(ch);
}

// ------------------------------------------------------------------------------------------- Echo
// echoAttack(): a note whose sound has its echo schedules its repeats, one period of the tempo of now apart; all
// the slots taken, the oldest note gives up its repeats (those playing are released).
void ReplayModel::echoAttack(int t, size_t snd, int note, int vol) noexcept {
    const int reps = u8(snd + 126);
    if (!reps || !slides_) return;
    Echo* e = nullptr;
    for (Echo& f : echoes_)
        if (!f.id) {
            e = &f;
            break;
        }
    if (!e) {
        e = &echoes_[0];
        for (Echo& f : echoes_)
            if (f.start < e->start) e = &f;
        for (int k = e->nextOff; k < e->nextOn; ++k) echoStop(*e, k, stepAcc_);
    }
    *e = Echo{};
    if (++echoSerial_ == 0) ++echoSerial_;
    e->id = echoSerial_;
    e->src = t + lanes_[size_t(t)].att;  // the table of the note's Step volume (vxx, 6 below the track's)
    e->dst = u8(snd + 132) < 3 ? u8(snd + 132) : t;
    // (a note without instrument: the target track's own sound, at the volume of the note's)
    const bool own = lanes_[size_t(t)].ins == u16(36 + 2 * size_t(t));
    e->snd = own && e->dst != t ? u16(sounds_ + 2 + 2 * size_t(u16(36 + 2 * size_t(e->dst)))) : uint16_t(snd);
    e->sv = u8(snd + 2);
    e->note = note;
    e->vol = vol;
    e->tab = voices_[size_t(t)].bankStart;  // its repeats play the note's table
    e->start = stepAcc_;
    const uint32_t bpm = uint32_t(cmdBpm_ ? cmdBpm_ : entryBpm_ ? entryBpm_ : songTempo_);
    e->period = int32_t(std::max<uint32_t>(1, u32(snd + 128) / std::max<uint32_t>(1, bpm)));
    e->repeats = reps;
    e->drop = u8(snd + 127);
    voices_[size_t(t)].echoId = e->id;
}

// echoRelease(): the note of channel ch is released, cut or replaced at `at`: its repeats will be released as far
// from theirs.
void ReplayModel::echoRelease(int ch, int32_t at) noexcept {
    Voice& v = voices_[size_t(ch)];
    if (!v.echoId || v.echo) return;
    for (Echo& e : echoes_)
        if (e.id == v.echoId && !e.ended) {
            e.ended = true;
            e.end = std::max(e.start, at);
        }
    v.echoId = 0;
}

// echoPlay(): repeat k on the channel of its track, unless that plays a note of its own; k × drop steps lower.
void ReplayModel::echoPlay(Echo& e, int k, int32_t at) noexcept {
    const Voice& w = voices_[size_t(e.dst)];
    if (w.state == On && !w.echo) return;
    const int j = std::min(k * e.drop, 14);
    const uint16_t tab = j ? u16(size_t(slides_) + 156 + 2 * size_t(j)) : atten_;
    const int32_t keep = stepAcc_;
    stepAcc_ = at;
    echoRelease(e.dst, at);
    setup(e.dst, e.snd, e.note, u8(size_t(tab + e.src * 256) + size_t(e.sv) * 16 + size_t(e.vol)), 0, 0,
          false, e.tab);
    Voice& v = voices_[size_t(e.dst)];
    v.echoId = e.id;
    v.echoRep = k;
    stepAcc_ = keep;
}

// echoStop(): the release of repeat k, on the voice that still plays it.
void ReplayModel::echoStop(const Echo& e, int k, int32_t at) noexcept {
    for (int ch = 0; ch < 3; ++ch) {
        Voice& v = voices_[size_t(ch)];
        if (v.state == Off || !v.echo || v.echoId != e.id || v.echoRep != k) continue;
        release(ch, kSyrRelFade, uint32_t(-at));
        touch(ch);
    }
}

// The earliest attack or release of a repeat (INT32_MAX: none); slot: the first with one by kEchoTie after it (the
// engine's sample, whose events it plays in the order of its slots), on: its attack if that comes by then, otherwise
// its release.
int32_t ReplayModel::echoNext(int& slot, bool& on) const noexcept {
    int32_t best = INT32_MAX;
    slot = -1;
    auto attackAt = [](const Echo& e) { return e.nextOn <= e.repeats ? e.start + e.nextOn * e.period : INT32_MAX; };
    auto releaseAt = [](const Echo& e) {
        return e.ended && e.nextOff < e.nextOn ? e.end + e.nextOff * e.period : INT32_MAX;
    };
    for (const Echo& e : echoes_)
        if (e.id) best = std::min({best, attackAt(e), releaseAt(e)});
    if (best == INT32_MAX) return best;
    for (int i = 0; i < kEchoSlots; ++i) {
        const Echo& e = echoes_[size_t(i)];
        if (!e.id) continue;
        const int32_t a = attackAt(e), r = releaseAt(e);
        if (std::min(a, r) <= best + kEchoTie) {
            slot = i;
            on = a <= best + kEchoTie;
            break;
        }
    }
    return best;
}

// applyMix(): the SRC row of the step.
void ReplayModel::applyMix(int ch, int m) noexcept {
    if (!m) return;
    Voice& v = voices_[size_t(ch)];
    const int bits = m == 8 ? 0 : m >= 4 ? m - 4 : m;
    v.toneOn = (bits & 1) != 0;
    v.noiseOn = (bits & 2) != 0;
    v.envVol = envOf(v, (m >= 4 && m < 8) || v.baseEnv);
    touch(ch);
}

// adsrAt(): the level of a held voice's ADSR `age` ticks (16.16) before the current tick: between the voice's last
// frame and its next one, on a straight line (the next one's level from there on).
uint16_t ReplayModel::adsrNow(const Voice& v, uint32_t age) const noexcept {
    const int32_t phi = 65536 - int32_t(age) + int32_t(v.late);
    if (v.frame == 0 || phi <= 0) return v.adsrLevel;
    const size_t tab = u16(v.snd + 20);
    const int n = u16(tab);
    const int32_t next = u16(tab + 2 + 2 * size_t(std::min(v.frame, n - 1)));
    if (phi >= 65536) return uint16_t(next);
    // With no decay, the attack's top falls between the last two frames: the attack's rise up to it, then the sustain
    // (bug review 26/11/2026, a line between the two frames played up to 4 volume steps off).
    if (v.frame == n - 1) {
        const size_t jump = tab + 2 + 2 * size_t(n);
        if (const int32_t at = u16(jump)) {
            if (phi >= at) return uint16_t(next);
            return uint16_t(std::min<int64_t>(32768, int64_t(v.adsrLevel) + ((int64_t(phi) * u16(jump + 2)) >> 16)));
        }
    }
    const int32_t diff = std::clamp<int32_t>(next - int32_t(v.adsrLevel), -32767, 32767);
    return uint16_t(int32_t(v.adsrLevel) + ((diff * (phi >> 1)) >> 15));
}

// relVoice(): the release of the ADSR, otherwise a fade, `age` ticks (16.16) before the current tick.
void ReplayModel::release(int ch, int fadeLen, uint32_t age) noexcept {
    echoRelease(ch, -int32_t(age));
    Voice& v = voices_[size_t(ch)];
    if (v.state != On) return;
    v.relAge = age;
    if (v.flags & kSyrRelease) {
        v.state = Release;
        v.relLevel = adsrNow(v, age);
    } else {
        v.state = Fade;
        v.fadeLen = fadeLen;
    }
}

// hardFade(): the ADSR frozen at its level `age` ticks (16.16) before the current tick, a fade of 8 steps.
void ReplayModel::cut(int ch, uint32_t age) noexcept {
    echoRelease(ch, -int32_t(age));
    Voice& v = voices_[size_t(ch)];
    v.frozen = (v.flags & kSyrAdsr) != 0;
    if (v.frozen && v.state == On) v.adsrLevel = adsrNow(v, age);
    v.relAge = age;
    v.state = Fade;
    v.fadeLen = kSyrHardFade;
}

// vblEvent(): one VBL frame of the voice.
void ReplayModel::frame(int ch) noexcept {
    Voice& v = voices_[size_t(ch)];
    const Lane& L = lanes_[size_t(ch)];
    const size_t snd = v.snd;
    if (v.frame > 0 && !v.echo) {  // slideFrame()
        if (L.volSpeed) v.slVolQ = std::clamp(v.slVolQ + L.volSpeed, -60, 60);
        if (L.noiseSpeed) v.slNoiseQ = std::clamp(v.slNoiseQ + L.noiseSpeed, -124, 124);
    }
    const bool wantOrn = (v.flags & kSyrTable) && !L.modOff;
    int delta = 0, ov = 15;
    int32_t s = 0;  // pitch of the frame, 1/256 semitone
    bool fix = false;
    uint16_t tmr = 0;  // TMR row: the own timer of the sound as the step sets it
    v.envSemis = v.envD = 0;
    if (wantOrn) {
        const int len = u8(snd + 6);
        const size_t rec = u16(snd + 18) + size_t(std::min(v.ornPos, len - 1)) * kSyrTableStep;
        v.envSemis = int16_t(u16(rec + 4));
        v.envD = int16_t(u16(rec + 6));
        s = int16_t(u16(rec + 2));
        tmr = u16(rec + 14);
        v.ornNoiseOn = (u8(rec + 9) & 0x80) != 0;
        if ((v.flags & kSyrRows) || v.mixOv || v.npOv) {  // rowsAt()
            const int mix = u8(rec + 13);
            if (mix) {
                const int mode = std::min(mix, 8) - 1;
                v.toneOn = (mode & 1) != 0;
                v.noiseOn = (mode & 2) != 0;
                v.envVol = envOf(v, (mode & 4) != 0);
                v.mixOv = true;
            } else if (v.mixOv) {
                v.toneOn = v.baseTone;
                v.noiseOn = v.baseNoise;
                v.envVol = v.baseEnv;
                v.mixOv = false;
            }
            const int np = u8(rec + 12);
            if (np) {
                v.noisePeriod = uint8_t(np);
                v.npOv = true;
            } else if (v.npOv) {
                v.noisePeriod = v.baseNoisePeriod;
                v.npOv = false;
            }
            delta = int16_t(u16(rec + 10));
            fix = (u8(rec + 9) & 1) != 0;
        }
        ov = u8(rec + 8);
        if (++v.ornFrm >= u8(snd + 7)) {
            v.ornFrm = 0;
            // The step's link (Syr.h): +1 step, 0 at a held last step, back to the loop point at the end of a looped
            // table (its loop point, not its first step), as the routine follows it.
            v.ornPos += int16_t(u16(rec)) / int(kSyrTableStep);
        }
        // A table of the bank: its pitch, PER and FIX in place of the sound's, at its own step (every
        // sound of a module with the bank has a table).
        if (v.bank) {
            s = int16_t(u16(v.bank + 2));
            delta = int16_t(u16(v.bank + 4));
            fix = (u8(v.bank + 6) & 1) != 0;
            if (++v.bankFrm >= u8(v.bank + 7)) {
                v.bankFrm = 0;
                v.bank = uint16_t(v.bank + int16_t(u16(v.bank)));
            }
        }
    }
    uint32_t a = 32768;
    const bool adsr = (v.flags & kSyrAdsr) != 0;
    if (adsr) {
        const size_t tab = u16(snd + 20);
        const int n = u16(tab);
        const uint16_t level = u16(tab + 2 + 2 * size_t(std::min(v.frame, n - 1)));
        if (v.frozen) {
            a = v.adsrLevel;
        } else if (v.state == Release && int32_t(v.relAge) - int32_t(v.late) >= 0) {
            const uint32_t age = uint32_t(int32_t(v.relAge) - int32_t(v.late));
            const uint32_t inv = u16(snd + 26);
            const uint32_t drop = (age >> 16) * inv + (((age & 0xffff) * inv) >> 16);  // age × 2^31 / release >> 16
            a = age >= u32(snd + 22) || drop >= 32768 ? 0 : (uint32_t(v.relLevel) * (32768 - drop)) >> 15;
        } else {
            a = level;
        }
        v.adsrLevel = uint16_t(a);
    }
    if (wantOrn || adsr) {
        v.vol4 = ymengine::authenticVolume(v.volBase, ov, a);  // the table of STYMREPL
    } else {
        v.vol4 = v.volBase;
    }
    v.vol4 = uint8_t(std::max(0, v.vol4 - v.vsub));  // Subtracted step volume, after the table
    // The LFO's frame (lfoFrame()): its volume before the slide's, its noise, its pitch with the vibrato's.
    int32_t lfoPitch = 0;
    bool lfoMod = false;
    if (v.lfo) {
        const size_t e = size_t(v.lfo) + 4 + 4 * size_t(v.lfoAt);
        if (const int dv = int8_t(u8(e))) v.vol4 = uint8_t(std::clamp(v.vol4 + dv, 0, 15));
        v.lfoNoise = int8_t(u8(e + 1));
        lfoMod = (u8(v.lfo) & 4) != 0;
        if (lfoMod) lfoPitch = int16_t(u16(e + 2));
        const int n = u16(size_t(v.lfo) + 2);
        if (++v.lfoAt >= n) v.lfoAt = n - u16(size_t(v.lfo) + 4 + 4 * size_t(n));
    }
    if (v.slVolQ) v.vol4 = uint8_t(std::clamp(v.vol4 + ((v.slVolQ + 2) >> 2), 0, 15));
    if (const int an = u8(snd + 16)) v.atkNoiseOn = v.frame < an;
    const uint16_t depth = u16(snd + 10);
    const bool vib = depth > 0 && !L.vibOff && v.frame >= u16(snd + 14);
    if (vib) {
        v.vibPhase = uint16_t(v.vibPhase + u16(snd + 12));
        const int32_t sine = int16_t(u16(factors_ + 24 + 512 + 2 * size_t(v.vibPhase >> 8)));
        s += (sine * int32_t(depth)) >> 14;
    }
    s += lfoPitch;
    // Chip vibrato: the units of this frame's step of the cycle (its steps go on under V00), doubled at each
    // octave below note 72 when the cycle says so, by the semitone the frame plays.
    int chip = 0;
    if (const size_t cv = chipOf(snd)) {
        const int n = u8(cv);
        v.chipIx %= n;
        const int d = int8_t(u8(cv + 2 + size_t(v.chipIx)));
        ++v.chipIx;
        if (d && !L.vibOff) {
            chip = d;
            if (u8(cv + 1) & 1) {
                const int32_t base = fix ? int32_t(u8(snd + 17)) * 256 + int16_t(u16(snd + 8)) : v.pCur;
                const int left = std::min(72 - int((base + s + 128) >> 8), 60);
                for (int k = left; k > 0; k -= 12) chip *= 2;
            }
        }
    }
    const bool mod = wantOrn || vib || lfoMod || chip != 0;
    // The period of the pitch played, read in the table of periods (C1): the note's (its slide's, or the
    // fixed note's) moved by s; no move: the note's own period.
    if (mod && (delta || fix || chip)) {
        const uint16_t tp0 = fix ? period(int32_t(u8(snd + 17)) * 256 + int16_t(u16(snd + 8)) + s)
                                 : s ? period(v.pCur + s) : v.tp;
        const int tp = int(tp0) + delta + chip;
        v.tpEff = uint16_t(std::clamp(tp, 1, 4095));
    } else {
        v.tpEff = mod ? (s ? period(v.pCur + s) : v.tp) : 0;
    }
    if (v.gen && (mod || v.wasMod)) v.setting = timerOf(v, mod ? s : 0);  // the timer follows the table and the vibrato
    if (v.gen && tmr && u16(snd + 112)) v.setting = tmr;
    v.wasMod = mod;
    ++v.frame;
}

// --------------------------------------------------------------------------------------------------- Tick
// One call of the play routine. Frames played: a call the routine does not play leaves the chip as it is.
ymengine::RegisterFrame ReplayModel::tick() noexcept {
    if (frN_) {
        frAcc_ += frN_;
        if (frAcc_ < frM_) {
            // (the buffer of the DMA tracks is mixed all the same: their sounds play on, their gates and Cxx wait)
            if (dma_) dmaMixTick(false);
            ymengine::RegisterFrame held = last_;
            held.r13 = false;
            held.sync = -1;
            for (auto& e : held.fx) e.restart = false;
            return held;
        }
        frAcc_ -= frM_;
    }
    return last_ = played();
}

ymengine::RegisterFrame ReplayModel::played() noexcept {
    r13w_ = false;
    sync_ = -1;
    // The events due at this tick, earliest first: the step before the countdowns at the same time, the tracks in
    // their order, and in a track Rxx, the gate, then Cxx (laneSample()).
    for (;;) {
        int kind = -1, track = -1;
        int32_t best = 1;
        if (!ended_ && stepAcc_ <= 0) {
            kind = 0;
            best = stepAcc_;
        }
        for (int t = 0; t < kSyrTracks; ++t) {
            const Lane& L = lanes_[size_t(t)];
            if (L.rtgOn && L.rtgAcc <= 0 && L.rtgAcc < best) kind = 6, track = t, best = L.rtgAcc;  // 
            if (L.retrigOn && L.retrigAcc <= 0 && L.retrigAcc < best) kind = 1, track = t, best = L.retrigAcc;
            if (L.gateOn && L.gateAcc <= 0 && L.gateAcc < best) kind = 2, track = t, best = L.gateAcc;
            // (the gate first, then the arpeggio, then Cxx: laneSample())
            if (L.arpRun && L.arpAcc <= 0 && L.arpAcc < best) kind = 8, track = t, best = L.arpAcc;  // 
            if (L.cutOn && L.cutAcc <= 0 && L.cutAcc < best) kind = 3, track = t, best = L.cutAcc;
            if (L.subOn && L.subAcc <= 0 && L.subAcc < best) kind = 5, track = t, best = L.subAcc;  // 
            if (L.dlyOn && L.dlyAcc <= 0 && L.dlyAcc < best) kind = 9, track = t, best = L.dlyAcc;  // 
        }
        // The end of the steps of the Digidrum track's hit: before the step, after the countdowns of the tracks
        // due in the tick (none of them changes what it does).
        if (const Lane& D = lanes_[size_t(kSyrDrumTrack)]; track < 0 && D.gateOn && D.gateAcc <= 0 && D.gateAcc < best)
            kind = 4, best = D.gateAcc;
        // The step of a DMA track that waits for its Dxx: before the next step (the routine plays it at
        // the end of the tick, or before that step is read: its voice is heard from the next buffer on).
        for (int t = kSyrDmaTrack0; t < kSyrDmaTrack0 + kSyrDmaTracks; ++t) {
            const Lane& D = lanes_[size_t(t)];
            if (D.dlyOn && D.dlyAcc <= 0 && D.dlyAcc < best) kind = 9, track = t, best = D.dlyAcc;
            if (D.rtgOn && D.rtgAcc <= 0 && D.rtgAcc < best) kind = 10, track = t, best = D.rtgAcc;  // 
        }
        // The repeats of the echo: after the sequencer's events of the same time. Their times, from
        // periods rounded down, come a little early where the engine's (rounded up to its samples) fall on the
        // step's: the sequencer's within kEchoTie after them go first.
        int eslot = -1;
        bool eon = false;
        if (const int32_t ea = echoNext(eslot, eon); eslot >= 0 && ea <= 0 && (kind < 0 || ea + kEchoTie < best))
            kind = 7, best = ea;
        // The step of the Digidrum track that waits for its Dxx, when it comes before the step: after the
        // countdowns of the tracks, the end of the hit before it and the repeats of the echo due in the tick.
        if (const Lane& D = lanes_[size_t(kSyrDrumTrack)]; kind <= 0 && D.dlyOn && D.dlyAcc <= 0 && D.dlyAcc < best)
            kind = 9, track = kSyrDrumTrack, best = D.dlyAcc;
        if (kind < 0) break;
        if (kind == 7) {
            Echo& e = echoes_[size_t(eslot)];
            if (eon) echoPlay(e, e.nextOn++, best);
            else echoStop(e, e.nextOff++, best);
            if (e.nextOff > e.repeats) e.id = 0;
            continue;
        }
        if (kind == 0) {
            glides(stepAcc_);  // the steps of the slides due by then first
            step();
            if (ended_) stepAcc_ = INT32_MAX;
            continue;
        }
        if (kind == 4) {
            // The end of the hit's steps (laneCount()): the hit released; with BPM, the note that took its channel
            // back as well.
            lanes_[size_t(kSyrDrumTrack)].gateOn = false;
            if (lastCh_ < 0) continue;
            const Voice& w = voices_[size_t(lastCh_)];
            if (w.state == On && !w.echo && (w.gen == kSyrGenDrum || u8(song_) != 0)) {
                release(lastCh_, kSyrRelFade, uint32_t(-best));
                touch(lastCh_);
            }
            continue;
        }
        if (kind == 10) {  // a hit of RTG on a DMA track: the sound from its start, at the hits' volume
            Lane& D = lanes_[size_t(track)];
            const int k = track - kSyrDmaTrack0;
            if (D.cutOn && D.cutAcc <= best) {  // (its Cxx came first: the voice is over)
                D.rtgOn = false;
                continue;
            }
            if (D.gateOn && D.gateAcc < best) {  // (its gate came first: released, then struck again)
                D.gateOn = false;
                dmaRelease(k);
            }
            dmaAttack(k, D.rtgNote, D.rtgVol);
            dmaV_[size_t(k)].vol = u8(size_t(dma_) + 42 + 16 * size_t(k) + size_t(D.rtgVol)) >> 4;
            if (--D.rtgLeft > 0) D.rtgAcc += D.rtgPeriod;
            else D.rtgOn = false;
            continue;
        }
        if (kind == 9) {  // the step of a row delayed by Dxx, at its tick
            const int32_t keep = stepAcc_;
            stepAcc_ = best;
            if (track < kSyrTracks) {
                lateStep(track, lanes_[size_t(track)].dlyRest);
            } else if (track == kSyrDrumTrack) {
                Lane& D = lanes_[size_t(track)];
                D.dlyOn = false;
                const Fields f = D.dlyF;
                drumHit(f, D.dlyRest, D.dlyWhole);
            } else {
                dmaLate(track - kSyrDmaTrack0);
            }
            stepAcc_ = keep;
            continue;
        }
        Lane& L = lanes_[size_t(track)];
        Voice& v = voices_[size_t(track)];
        if (kind == 8) {  // a step of the track arpeggio, at its time
            const int32_t keep = stepAcc_;
            stepAcc_ = best;
            arpTick(track);
            stepAcc_ = keep;
            L.arpAcc += arpPeriod(L.arpTab, L.arpRem);
            if (L.arpNote < 0 && v.state != Release) L.arpRun = false;  // nothing left to follow
            continue;
        }
        if (kind == 6) {  // a hit of RTG, at its time
            const int32_t keep = stepAcc_;
            stepAcc_ = best;
            attack(track, L.rtgNote, L.rtgVol, true);
            applyMix(track, L.rtgSrc);
            stepAcc_ = keep;
            if (--L.rtgLeft > 0) L.rtgAcc += L.rtgPeriod;
            else L.rtgOn = false;
            continue;
        }
        if (kind == 5) {  // a step of a track at a division of its own, at its time
            const int32_t keep = stepAcc_;
            stepAcc_ = best;
            divStep(track);
            stepAcc_ = keep;
            L.subU += L.divP;
            if (L.subU < L.divQ) L.subAcc = L.subBase + divOffset(L.subD, L.subU, L.divQ) - sample16_;
            else L.subOn = false;
            continue;
        }
        if (kind == 1) {
            L.retrigOn = false;
            if (v.state != Off && !v.echo) {
                v.envRetrig = true;
                touch(track);
            }
        } else if (kind == 2) {
            L.gateOn = false;
            L.arpNote = -1;  // 
            if (track == drumCh_) {  // a hit on the channel: the note it keeps ends, the hit plays on
                heldMask_ = uint8_t(heldMask_ & ~(1 << track));
            } else if (v.state == On && !v.echo) {
                release(track, kSyrRelFade, uint32_t(-best));
                touch(track);
            }
        } else {
            L.cutOn = false;
            if ((v.state == On || v.state == Release) && v.gen != kSyrGenDrum && !v.echo) {
                cut(track, uint32_t(-best));
                touch(track);
            }
            L.gateOn = false;
            L.tiedHold = L.slidePend = false;
            L.rtgOn = false;
            L.arpNote = -1;
        }
    }
    glides(0);
    // Releases and fades over, a Digidrum at the end of its sample.
    drumEnds(0);
    for (int ch = 0; ch < 3; ++ch) {
        const Voice& v = voices_[size_t(ch)];
        // A release from level 0 is over at once, as in the engine (bug review 26/11/2026).
        if ((v.state == Fade && fadeSteps(v) >= v.fadeLen) ||
            (v.state == Release && (v.relLevel == 0 || v.relAge >= u32(v.snd + 22))))
            voiceOff(ch);
    }
    // The VBL frames of the voices, A to C.
    for (int ch = 0; ch < 3; ++ch) {
        Voice& v = voices_[size_t(ch)];
        if (((heldMask_ >> ch) & 1) && held_[size_t(ch)].vblOn) {  // the held note's table goes on
            std::swap(v, held_[size_t(ch)]);
            frame(ch);
            std::swap(v, held_[size_t(ch)]);
        }
        if (v.state != Off && v.vblOn) frame(ch);
        applyChip(ch);
    }
    ymengine::RegisterFrame out;
    for (size_t r = 0; r < out.reg.size() && r < regs_.size(); ++r) out.reg[r] = regs_[r];
    bool env = false;
    for (int ch = 0; ch < 3; ++ch) env = env || (regs_[size_t(8 + ch)] & 0x10) != 0;
    bool r13 = r13w_ || (ticks_ == 0 && env);
    out.sync = int16_t(sync_);
    // The timers, as the play leaves them. A SID starts with its level in the volume register, which is its
    // interrupt's from there on (it switches between the level and 0). A Sync Buzzer starts with its shape in R13,
    // which its interrupt writes again and again: the play writes R13 for no other voice while one lives.
    bool buzz = false;
    int buzzStart = -1;
    for (int ch = 0; ch < 3; ++ch) {
        Voice& v = voices_[size_t(ch)];
        if (v.state == Off || !v.gen || (v.state == Fade && v.fadeLen <= kSyrHardFade)) continue;
        ymengine::RegisterFrame::Effect& e = out.fx[size_t(ch)];
        e.on = true;
        e.gen = ymengine::Generator(v.gen);
        e.value = v.gen == kSyrGenSid ? (v.envVol ? uint8_t(0x10) : v.vol4) : v.gen == kSyrGenDrum ? u8(size_t(v.snd) + 17) : uint8_t(v.shape & 15);
        if (v.gen == kSyrGenFm) {  // its steps: the interrupt has the tone registers, the frame the note's period
            const size_t fm = u16(size_t(v.snd) + 118);
            e.value = u8(fm);
            e.semis = u8(fm + 1) != 0;
            for (size_t i = 0; i < e.value && i < e.wave.size(); ++i) e.wave[i] = u8(fm + 2 + i);
        }
        e.timer.prescaler = uint8_t(v.setting >> 8);
        e.timer.data = uint16_t(v.setting & 0xff ? v.setting & 0xff : 256);
        e.restart = v.fxStart;
        if (v.gen == kSyrGenBuzz) {
            buzz = true;
            if (v.fxStart) buzzStart = ch;
        } else if (v.fxStart && v.gen != kSyrGenFm) {
            const uint8_t level = v.gen == kSyrGenSid && v.envVol ? 0x10 : v.vol4;  // 
            regs_[size_t(8 + ch)] = level;
            cache_.volume[size_t(ch)] = 0xff;  // unknown from there on
            out.reg[size_t(8 + ch)] = level;
        }
        v.fxStart = false;
    }
    // (a write that a living Sync Buzzer holds back goes to the chip once no Sync Buzzer lives)
    pend13_ = pend13_ || r13;
    out.r13 = buzzStart >= 0 || (pend13_ && !buzz);
    if (buzzStart >= 0) phys13_ = uint8_t(voices_[size_t(buzzStart)].shape & 15);
    else if (out.r13) phys13_ = regs_[13];
    if (out.r13) pend13_ = false;
    out.reg[13] = phys13_;
    out.bass = int8_t(2 * bass_ - 12);
    out.treble = int8_t(2 * treble_ - 12);
    out.lmcMaster = uint8_t(lmc_[0]);
    out.lmcLeft = uint8_t(lmc_[1]);
    out.lmcRight = uint8_t(lmc_[2]);
    out.lmcMix = uint8_t(lmc_[3]);
    if (dma_) dmaMixTick();
    // Time moves on by one tick.
    if (!ended_) stepAcc_ -= 65536;
    for (Echo& e : echoes_)
        if (e.id) {
            if ((e.start >> 16) > -16384) e.start -= 65536;  // (as the routine: a note held for ever, no earlier)
            if (e.ended) e.end -= 65536;
        }
    for (Lane& L : lanes_) {
        if (L.gateOn) L.gateAcc -= 65536;
        if (L.cutOn) L.cutAcc -= 65536;
        if (L.retrigOn) L.retrigAcc -= 65536;
        if (L.rtgOn) L.rtgAcc -= 65536;  // 
        if (L.arpRun) L.arpAcc -= 65536;  // 
        if (L.subOn) {
            L.subAcc -= 65536;
            L.subBase -= 65536;
        }
        if (L.dlyOn) L.dlyAcc -= 65536;  // 
    }
    if (drumCh_ >= 0) drumLife_ -= 65536;
    for (Voice& v : voices_)
        if (v.glide > 0) v.glAcc -= 65536;  // 
    for (Voice& v : voices_)
        if (v.state == Release || v.state == Fade) v.relAge = v.relAge > 0xffffffffu - 65536 ? 0xffffffffu : v.relAge + 65536;
    ++ticks_;
    return out;
}

}  // namespace stym::ymio
