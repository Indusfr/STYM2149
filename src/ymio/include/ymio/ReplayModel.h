// STYM2149 — ymio: the model of the 68000 replay routine STYMREPL
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. The .SYR format and STYMREPL are under the MIT licence.
//
// ReplayModel plays a .SYR module tick by tick with the integer arithmetic of the routine: the routine must write the
// same registers at each tick (level A, tests under Musashi), and the model must play the Song as the engine does in
// Authentic 3ch (level B: notes, volumes, mixer, R13 and noise exact; tone periods within one, with a vibrato or a
// fractional pitch).
//
// A tick: the events of the sequencer due at it, in their order in time (the steps, then the gates, cuts and
// envelope retriggers of the tracks), the voices whose release or fade ends, then the VBL frame of each channel's
// voice (A, B, C), each change of a voice bringing the chip registers to what it wants as the engine's applyChip does.
// A Digidrum hit takes the voice of its channel until its sample or its steps end: the melodic track of the channel
// gives up its steps meanwhile, and the volume register is the timer interrupt's.
// Times are 16.16 ticks counted from the current tick; a step due at a tick later than its time is that much late,
// and its countdowns with it.
#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "ymengine/Engine.h"
#include "ymio/Syr.h"

namespace stym::ymio {

// A C++ twin of STYMREPL's play routine, used by the export (to check a module and report what differs from the
// engine) and by the tests. No allocation and no shared state: it can run on any thread, one instance per thread.
class ReplayModel {
public:
    // The module is read in place: it must outlive the model.
    explicit ReplayModel(std::span<const uint8_t> module) noexcept : m_(module) {}
    // Starts song n (1 to the module's songs). `onePass`: the order list stops at its end (ended() becomes true)
    // instead of going back to its restart point, as the capture of the engine plays a Song once.
    // `timers`: the MFP timers the routine may use (init's D1: bits 0 to 2 for those of channels A to C); a SID
    // voice plays as a plain square on a channel without its timer, a Digidrum hit is not played there.
    bool init(int song, bool onePass = false, int timers = 7) noexcept;
    // One tick: the registers after it, whether R13 was written in it, and the Zxx value of a step of the tick.
    ymengine::RegisterFrame tick() noexcept;
    bool ended() const noexcept { return ended_; }  // onePass: the order list has reached its end
    // The echo: the routine's slots (ESLOTS; the engine has 128), the notes whose repeats are to come. With
    // more, the oldest gives up the last of its own.
    static constexpr int kEchoSlots = 32;
    size_t echoNotes() const noexcept {
        size_t n = 0;
        for (const Echo& e : echoes_) n += e.id != 0;
        return n;
    }
    const std::array<uint8_t, 16>& regs() const noexcept { return regs_; }  // R0-R15 after the last tick

    // The DMA tracks of the STE (a module with the block at +52): the voice of each track as the last tick mixed
    // it (its position before that tick), the buffer of that tick as the routine fills it, and the lowest and
    // highest sums of the tracks since init (the buffer keeps their low 8 bits).
    struct DmaVoice {
        bool on = false;
        uint16_t snd = 0;  // its sound's record
        uint32_t pos = 0;  // samples from the first one played
        uint16_t frac = 0;
        uint32_t step = 0;  // 16.16
        uint8_t vol = 0;    // its volume table
    };
    const std::array<DmaVoice, kSyrDmaTracks>& dmaVoices() const noexcept { return dmaSeen_; }
    std::span<const int8_t> dmaMix() const noexcept { return {dmaBuf_.data(), dmaLen_}; }
    int dmaLow() const noexcept { return dmaLow_; }  // lowest sum of the DMA tracks since init
    int dmaHigh() const noexcept { return dmaHigh_; }  // highest sum of the DMA tracks since init
    // The most voices a tick has mixed since init, and the samples of the last tick's buffer times its voices.
    int dmaBusiest() const noexcept { return dmaBusiest_; }
    // Sample Mix YM: the mix goes to channels A, B and C through the module's table at +56, the volumes
    // of a byte of the mix (timer A plays one byte at each of its interrupts, between the ticks).
    bool ymMix() const noexcept { return ymMix_; }  // the module plays Sample Mix YM (flag bit 3)
    std::array<uint8_t, 3> ymVolumes(uint8_t b) const noexcept {
        const size_t at = size_t(u16(56)) + 16 * size_t(b);
        return {u8(at + 2), u8(at + 6), u8(at + 10)};
    }

private:
    // The fields of one step of a stream, as decoded from its codes (-1: field absent).
    struct Fields {
        int note = -1, ins = -1, vol = 15, gat = -1, src = 0;
        bool tie = false;
        int speed = 0, vib = -1, mod = -1, shape = -1, retrig = -1, sync = -1, volSlide = -1, noiseSlide = -1,
            cut = -1;
        bool hasFine = false;
        int fine = 0;
        int rtg = 0;  // RTG: rtg + 1 hits in the step
        int arp = -1;  // Jxx: the track arpeggio on or off
        int delay = 0;  // Dxx: the step plays at tick xx of its row
        // SLD: the slide row on, the curve (CRV; -1: none), the steps to the target note and that note.
        bool sld = false;
        int slc = -1, sldK = 1, sldTgt = -1;
        int bass = -1, treble = -1;  // the stream of the STE's bass and treble
        std::array<int, 4> lmc = {-1, -1, -1, -1};  // and of its master, left, right and mix
    };
    // The reading state of one stream (track) of the current pattern.
    struct Lane {
        uint16_t start = 0, ptr = 0;  // offsets of the stream and of the next byte to read
        int emptyLeft = 0;  // empty steps still to play from the last end code
        int ownLen = 0, pos = 0;  // a length of its own (polymetry) and the step it plays in it
        // A division of its own (polymetry 2): a step lasts divP / divQ steps of the Song; divC: where its
        // next step starts in the Song's next step, in 1/divQ of it. Its steps within the Song's step: the next one
        // at subU / divQ of it (subAcc), the Song's step having started at subBase, lasting subD.
        int divP = 0, divQ = 0, divC = 0, subU = 0;
        bool subOn = false;
        int32_t subAcc = 0, subBase = 0, subD = 0;
        int last = -1;  // stream of the last step (the switches reset when it changes)
        bool vibOff = false, modOff = false, tiedHold = false;
        int modTab = 0;  // the table of the bank the track's last Mxx names (0: none)
        int att = 0;  // vxx: 0, the tables of the track's Step volume; -6, those of the other one
        int vibStart = 0;  // Vxx beyond 01: the step of its cycle a chip vibrato starts the notes on
        // A cycle on Free run: the call where the track's cycle is on its first step (the last Vxx's step
        // less xx - 1).
        uint32_t vibOrigin = 0;
        int volSpeed = 0, noiseSpeed = 0, fine = 0, shape = 0, ins = 0;
        bool gateOn = false, cutOn = false, retrigOn = false;
        int32_t gateAcc = 0, cutAcc = 0, retrigAcc = 0;
        // RTG: the hits left, the next one's time, their spacing, and what they strike again.
        bool rtgOn = false;
        int32_t rtgAcc = 0, rtgPeriod = 0;
        int rtgLeft = 0, rtgNote = 0, rtgVol = 15, rtgSrc = 0;
        bool slidePend = false;  // the note carries SLD: the next one is reached by the slide
        // The track arpeggio: Jxx on; the note it plays on (-1: none), whether a note was played (its
        // release follows it), the arpeggio of the sound, its steps (the next one at arpAcc), the step's VOL and SRC.
        bool arpSw = false, arpRun = false, arpSet = false;
        int arpNote = -1, arpRoot = 0, arpVol = 15, arpSrc = 0, arpStep = 0, held = 0;
        uint16_t arpTab = 0;
        int32_t arpAcc = 0;
        uint32_t arpRem = 0;  // (synced: the remainder of k / bpm)
        // Dxx: the step of the row waits for its tick (dlyAcc), with its fields; it lasts the rest of the
        // row then (dlyRest; dlyWhole: the whole row). Its Fxx and its Exx wait with it.
        bool dlyOn = false, fineLate = false, shapeLate = false;
        int32_t dlyAcc = 0, dlyRest = 0, dlyWhole = 0;
        Fields dlyF;
    };
    enum State : uint8_t { Off, On, Release, Fade };  // a voice: silent, held, releasing (ADSR), fading out
    // The voice of one channel (A, B, C), as the engine's Voice in Authentic 3ch.
    struct Voice {
        State state = Off;
        uint16_t snd = 0;
        uint8_t flags = 0;
        int note = 0;
        int32_t fine = 0;  // cmdFine of the voice, 1/256 semitone
        uint16_t tp = 0, tpEff = 0;  // tone period of the note; the one written after the frame
        uint8_t volBase = 0, vol4 = 0;  // volume before the frame; 4-bit volume written
        uint8_t vsub = 0;  // the steps VOL takes off each frame (Subtracted, the tables' high nibble)
        bool toneOn = false, noiseOn = false, envVol = false, baseTone = false, baseNoise = false, baseEnv = false;
        uint8_t noisePeriod = 0, baseNoisePeriod = 0;
        bool mixOv = false, npOv = false, ornNoiseOn = false, atkNoiseOn = false;
        bool pad = false;  // YM Pad of a Sync Buzzer: the tone on at period 0 under the envelope
        uint16_t envPeriod = 0;
        uint8_t shape = 0;
        int ornPos = 0, ornFrm = 0;  // table step being played; frames left on it
        // The table of the bank taken at the attack: its first step (0: none), the step of the next frame
        // and the frames played on it.
        uint16_t bankStart = 0, bank = 0;
        int bankFrm = 0;
        int frame = 0;
        bool vblOn = false;
        uint16_t vibPhase = 0;
        int chipIx = 0;  // the step of the chip vibrato's cycle the next frame plays
        int slVolQ = 0, slNoiseQ = 0;
        // The LFO: its table (0: none), the frame of the next VBL frame, the noise steps of the last.
        uint16_t lfo = 0;
        int lfoAt = 0, lfoNoise = 0;
        int envSemis = 0, envD = 0;
        uint16_t adsrLevel = 32768, relLevel = 32768;
        bool frozen = false;
        uint16_t late = 0;
        uint32_t relAge = 0;  // 16.16 ticks since the release (or the cut)
        int fadeLen = 0;
        bool restart = false, envRetrig = false;
        uint32_t age = 0;  // attack serial (stamp_): orders the voices, the latest owns noise and envelope
        // The MFP timer of the voice's generator: the setting asked for, whether it starts again at the end of the
        // tick, whether the last frame moved it away from the note's.
        uint8_t gen = 0;
        uint16_t setting = 0;
        bool fxStart = false, wasMod = false;
        // The slide: steps left out of glideN, the position on the curve (t × 2^32) and its step, the
        // curve, the pitches (1/256 semitone) at the start, the target and now, the next step's time (16.16), the
        // share of a step begun that a slide stopped carries over, and the curve the step's CRV gives.
        int glide = 0, glideN = 0, curve = 0, slcOv = 0;
        uint32_t gq = 0, gdq = 0;
        int32_t p0 = 0, p1 = 0, pCur = 0;
        int32_t glAcc = 0, glCarry = 0;
        // Echo: a repeat (the commands of its track's lane do not reach it), which one; the echo of the
        // note (its serial, 0: none).
        bool echo = false;
        int echoRep = 0;
        uint16_t echoId = 0;
    };
    // The repeats of a note (EchoNote): its serial (0: a free slot), its track and the channel of its repeats, its
    // sound, note and VOL, its start, its end (none: held), the period, the next repeat to start and to release.
    struct Echo {
        uint16_t id = 0;
        int src = 0, dst = 0, note = 0, vol = 0, sv = 0, repeats = 0, drop = 0, nextOn = 1, nextOff = 1;
        uint16_t snd = 0;
        uint16_t tab = 0;  // the table of the bank its note plays
        int32_t start = 0, end = 0, period = 1;
        bool ended = false;
    };
    static constexpr int32_t kEchoTie = 16;  // (16.16 ticks: a quarter of a sample)
    // The registers as last written, so that only what changes is written (as the routine does).
    struct Cache {
        std::array<uint16_t, 3> tone{};
        std::array<uint8_t, 3> volume{};
        uint8_t r7 = 0x3f, r6 = 0;
        std::array<bool, 3> noiseOn{};
        int noiseOwner = -1, envOwner = -1;
        uint16_t envPeriod = 0;
        uint8_t shape = 0xff;
    };
    // What a voice wants from its channel's registers at this frame.
    struct Wanted {
        uint16_t tone = 0;
        uint8_t noise = 0;
        bool toneOn = false, noiseOn = false;
        uint8_t volume = 0;
        uint16_t envPeriod = 0;
    };

    uint8_t u8(size_t at) const noexcept { return at < m_.size() ? m_[at] : 0; }
    uint16_t u16(size_t at) const noexcept;
    uint32_t u32(size_t at) const noexcept { return uint32_t(u16(at)) << 16 | u16(at + 2); }
    int8_t s8(size_t at) const noexcept { return int8_t(u8(at)); }

    // Loads the order list's current item (its pattern and BPM) into the lanes; `first`: at init.
    void loadItem(bool first) noexcept;
    // The tracks with a length of their own: their step moved on modulo it, the stream back at its start at 0, or
    // read up to the step when a new item was loaded (loaded).
    void polyStep(bool loaded) noexcept;
    Fields decode(int t) noexcept;  // reads the next step of stream t
    void step() noexcept;  // one step of the Song: every track's
    // What a step of track t does (seqTick() of one track), the step lasting d.
    void trackStep(int t, const Fields& x, int32_t d) noexcept;
    // A step of track t at a division of its own: its stream read on, the step played, lasting d × p / q.
    void divStep(int t) noexcept;
    void laneStep(int t, const Fields& f) noexcept;  // a step's note, tie or release on the voice of track t
    void bendFine(int t) noexcept;    // Fxx on the sounding voice of track t
    void applyShape(int t) noexcept;  // Exx on it
    void lateStep(int t, int32_t rest) noexcept;  // the step of a row delayed by Dxx, at its tick
    void drumStep(const Fields& f, int32_t d) noexcept;  // a step of the Digidrum track
    void drumHit(const Fields& f, int32_t d, int32_t whole) noexcept;  // its hit or its CUT, at the step or late
    void drumEnds(int32_t at) noexcept;  // frees the hit's voice if it is over at `at`
    void dmaStep(int k, const Fields& f, int32_t d) noexcept;  // a step of DMA track k
    void dmaNote(int k, const Fields& f) noexcept;  // its note, tie or release, at the step or late
    void dmaLate(int k) noexcept;                   // its step delayed by Dxx, at its tick
    void dmaAttack(int k, int note, int vol) noexcept;
    void dmaRelease(int k) noexcept;
    void dmaMixTick(bool played = true) noexcept;  // fills the tick's DMA buffer
    void attack(int t, int note, int vol, bool rtg = false) noexcept;  // a note of track t starts its voice
    // Loads a sound into the voice of ch.
    void setup(int ch, size_t snd, int note, uint8_t volBase, int fine, int shape, bool lane,
               uint16_t tab = 0) noexcept;
    void echoAttack(int t, size_t snd, int note, int vol) noexcept;  // the repeats of the note scheduled
    void echoRelease(int ch, int32_t at) noexcept;  // the note of the channel ends: its repeats will too
    void echoPlay(Echo& e, int k, int32_t at) noexcept;  // starts repeat k of e at `at`
    void echoStop(const Echo& e, int k, int32_t at) noexcept;  // releases repeat k of e at `at`
    int32_t echoNext(int& slot, bool& on) const noexcept;  // the earliest event of the repeats
    void armRtg(int t, const Fields& f, int note) noexcept;  // schedules the RTG hits of the step
    uint16_t arpOf(int t) const noexcept;  // the arpeggio of the sound of track t's notes (0: none)
    int32_t arpPeriod(uint16_t tab, uint32_t& rem) const noexcept;  // a step of an arpeggio, 16.16 ticks
    void arpTick(int t) noexcept;  // a step of the track arpeggio of t, at stepAcc_
    void arpArm(int t, int note, int vol, int src) noexcept;  // the track arpeggio of t starts on `note`
    void retune(int ch, int note) noexcept;  // the voice of ch at another note, its envelope going on
    void mixDef(int t, int src) noexcept;  // applyMixDef(): the SRC row of a held step, or the sound's mixer back
    void armSlide(int t, const Fields& f) noexcept;  // reads the step's SLD
    void slideTo(int t, int note, int steps) noexcept;  // starts a slide to `note` over `steps`
    void stopGlide(int t) noexcept;
    void holdGlide(int t) noexcept;  // the slide stopped, the note on its target
    void reshape(int t, int curve) noexcept;  // a CRV change during a slide
    void glideStep(int t) noexcept;  // one step of the slide
    void glides(int32_t limit) noexcept;  // the slide steps due before `limit`
    int32_t slideShape(const Voice& v) const noexcept;  // the curve's value at the slide's position
    uint32_t period16(int32_t pitch) const noexcept;  // the tone period in 12.4, unrounded
    int32_t log2Of(uint32_t x) const noexcept;           // log2 in 1/16384 octave
    int32_t periodSlide(const Voice& v) const noexcept;  // the pitch of the Period curve at the slide's position
    void applyMix(int ch, int m) noexcept;  // an Mxx or SRC mixer change
    void release(int ch, int fadeLen, uint32_t age) noexcept;  // relVoice: the ADSR's release, otherwise a fade
    void cut(int ch, uint32_t age) noexcept;     // hardFade of 8 steps
    uint16_t adsrNow(const Voice& v, uint32_t age) const noexcept;  // adsrAt: the ADSR's level at an event
    void frame(int ch) noexcept;  // the VBL frame of the voice of ch
    uint16_t period(int32_t pitch) const noexcept;  // pitch in 1/256 semitone → tone period
    // The chip vibrato of a sound (Syr.h, +136; 0: none, or a cycle without steps): in the modules of the STYF
    // routines alone, whose sounds have it.
    size_t chipOf(size_t snd) const noexcept {
        const size_t cv = (u16(4) & 0x80) ? u16(snd + 136) : 0;
        return cv && u8(cv) ? cv : 0;
    }
    uint16_t timerOf(const Voice& v, int32_t s) const noexcept;  // the voice's MFP setting
    uint16_t envOut(const Voice& v) const noexcept;  // envelope period the voice wants
    uint8_t noiseOut(const Voice& v) const noexcept;  // noise period the voice wants
    Wanted wanted(const Voice& v) const noexcept;
    bool usesEnv(const Voice& v) const noexcept { return v.state != Off && v.envVol; }
    bool envOf(const Voice& v, bool row) const noexcept;
    int envOwner() const noexcept;  // channel whose voice owns the envelope (-1: none)
    void applyChip(int ch) noexcept;  // the registers to what the voice of ch wants
    void touch(int ch) noexcept;  // applyChip(ch), then the envelope handed on if the voice ended
    void envAfterEnd() noexcept;
    void write(int reg, uint8_t value) noexcept;  // sets regs_[reg]; a write of R13 is noted (r13w_)
    int fadeSteps(const Voice& v) const noexcept { return fadeStepsAt(v.relAge); }
    int fadeStepsAt(uint32_t age) const noexcept;
    void voiceOff(int ch) noexcept;  // the voice of ch silent

    std::span<const uint8_t> m_;
    size_t song_ = 0;
    bool onePass_ = false, ended_ = false, started_ = false;
    int timers_ = 7;
    uint16_t vblHz_ = 50, spt_ = 960, sample16_ = 68, trackMask_ = 0;  // header +6, +20, +22, +26
    // Frames played: header +70 and +71 (0: every call), the count of the calls, the frame of the last call
    // played.
    int frN_ = 0, frM_ = 0, frAcc_ = 0;
    ymengine::RegisterFrame last_;
    ymengine::RegisterFrame played() noexcept;
    uint16_t factors_ = 0, periods_ = 0, bases_ = 0, atten_ = 0, sounds_ = 0;  // offsets of the header's tables
    uint16_t rtgAtten_ = 0;  // the levels of the RTG hits after the first (flag bit 7)
    uint16_t slides_ = 0;    // the slides' block (flag bit 7)
    std::array<Echo, kEchoSlots> echoes_{};
    uint16_t echoSerial_ = 0;
    int songTempo_ = 120;
    int items_ = 0, loopItem_ = 0, item_ = 0;  // order list: length, restart, current
    uint16_t pattern_ = 0;
    int steps_ = 1, step_ = -1;  // steps of the pattern; step playing
    int speed_ = 6, cmdBpm_ = 0, entryBpm_ = 0;
    int32_t stepAcc_ = 0, stepDuration_ = 0;  // 16.16 ticks to the next step; a step's length
    uint32_t stamp_ = 0;
    int rowNotes_ = 0;  // bit t: track t holds a note in this row (Digidrum priority Note)
    // The Digidrum track after the melodic ones (its stream, and its hit's hold as the gate), then the DMA tracks.
    std::array<Lane, kSyrStreams> lanes_{};  // (and the stream of the STE's bass and treble)
    bool tone_ = false;
    int bass_ = 6, treble_ = 6;  // the data of the LMC1992
    std::array<int, 4> lmc_ = {40, 20, 20, 1};  // master, left, right, mix (gxx, lxx, rxx, mxx)
    int tracks_ = kSyrDrumTrack + 1;
    std::array<Voice, 3> voices_{};
    // Ticks: the note held on a channel that a Digidrum hit took, given back at the hit's end (bit ch of
    // heldMask_).
    std::array<Voice, 3> held_{};
    uint8_t heldMask_ = 0;
    Cache cache_{};
    std::array<uint8_t, 16> regs_{};
    bool r13w_ = false, pend13_ = false;
    uint8_t phys13_ = 0;  // R13 as the play wrote it last (regs_[13]: as the engine has it)
    int sync_ = -1;
    uint32_t ticks_ = 0;  // ticks since init (V_TICK: where a chip vibrato on Free run is)
    // Digidrum: the table of the hits, the track's channel, the channel of its last hit and, while that hit's
    // voice lives, its channel again and the time left to its sample (16.16 ticks from the current tick).
    uint16_t drums_ = 0;
    int digiCh_ = 2, lastCh_ = -1, drumCh_ = -1;
    int32_t drumLife_ = 0;
    // DMA tracks: the block, the voices, the volume tables, the running sum of the words per tick.
    uint16_t dma_ = 0;
    bool ymMix_ = false;
    std::array<DmaVoice, kSyrDmaTracks> dmaV_{}, dmaSeen_{};
    std::array<std::array<int8_t, 256>, kSyrDmaVolumes> dmaVt_{};
    std::array<int8_t, kSyrDmaBuffer> dmaBuf_{};
    size_t dmaLen_ = 0;
    uint32_t dmaAcc_ = 0;
    int dmaLow_ = 0, dmaHigh_ = 0, dmaBusiest_ = 0;
};

}  // namespace stym::ymio
