// STYM2149 — ymio: maxYMiser songs played tick by tick
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// What maxYMiser's replay routine does at each of its calls, for the three YM channels, written from how gwEm's
// routine behaves (github.com/gwEm303/maxYMiser_replay, read as a reference and run in the emulated Atari to compare;
// none of its code or data is reused here) and from the manual of maxYMiser 1.67. The note, square, buzzer and
// semitone tables are the standard formulas (2 MHz clock, A4 = 440 Hz on note 69).
//
// Each tick:
// - at the first tick of a row, the rows of channels A, B and C are read: an instrument number other than the
//   current one copies the instrument (an effect that changes the instrument forgets which one it is, so the next
//   number copies it again); any instrument number restarts the sequences, keeping the portamento under 'P'; a note
//   (2 and up) becomes the current note ('P' glides from the old one), note 1 cuts the channel; the volume column
//   attenuates ($0 loudest); then the two effects;
// - the eight sequences of each channel step every `speed` ticks of the instrument: volume, arpeggio (semitones),
//   vibrato (period units), mixer (square, noise, buzzer shape, timer effect), noise period, fixed frequency, pulse
//   width (and the timer waveform, read whole by the timer effects); a sequence whose end loops on itself stops there;
// - volume = volume sequence − volume column − instrument volume, nothing below 1; a channel with a buzzer plays the
//   envelope; the mixer of the chip, the noise period (of the last channel using noise), the buzzer period and shape
//   (of the last channel using the buzzer), the square periods (note + arpeggio + transpose + detune + portamento +
//   vibrato, or a fixed frequency);
// - the timer effects (SID, sync buzzer, digidrum, pulse width, square FM, buzzer FM, sync square) take their timer
//   when the timer mask allows it; one that the MFP cannot play silences its channel;
// - the registers are written, except those that a timer effect drives (the volume of a SID, digidrum or pulse
//   width channel, the square period of an FM or sync square channel, the buzzer of a buzzer FM channel); the buzzer
//   shape is written when it changes or when the instrument asks for a start sync;
// - the song moves on: `speed` ticks per row, 64 rows per step (a pattern break ends the step after its row), steps
//   whose pattern is $FD skipped (looping patterns of the jam mode), the song restarting at its repeat step. A song
//   saved in jam mode plays as the routine plays it when asked (setJamMode): a looping pattern sends the song back to
//   the step after the previous one, or to the start.
// Not played: the STe DMA column, the pattern-play mode of the editor, MIDI.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "ymio/MaxYm.h"

namespace stym::ymio {

// Timer effect of a channel: the low nibble of its mixer value.
enum class MaxYmTimer : uint8_t {
    None = 0,
    SyncSquare = 0x1,
    Sid = 0x5,
    PulseWidth = 0x9,
    SyncBuzzer = 0xB,
    SyncBuzzerFm = 0xC,
    Digidrum = 0xD,
    BuzzerFm = 0xE,
    SquareFm = 0xF,
};

// What one call of the routine did on one YM channel (A, B or C), for the import and the player's timer effects.
struct MaxYmChannelTick {
    uint8_t note = 0;        // current note (0: none)
    bool attack = false;     // a row starts a note: a note, or an instrument number that restarts the current one
    bool cut = false;        // a row cuts the channel (note off, or the song's $FE)
    uint8_t instrument = 0;  // instrument whose settings the channel holds (0: none or changed by an effect)
    uint8_t volume = 0;      // volume computed by the routine (bit 4: envelope), before any timer effect
    uint8_t timer = 0;       // MaxYmTimer of the mixer (0 when the timer mask takes it away)
    bool timerRuns = false;  // the timer effect plays (not silenced by its frequency)
    uint16_t timerPeriod = 0;   // its frequency, in tone period units at 2 MHz
    uint8_t timerSequence = 0;  // its waveform: SID volumes, sync buzzer shapes, FM steps
    // SID, sync buzzer and square FM that play: the steps of the waveform (SID 1-16, sync buzzer and FM 1-8) and their
    // words (SID: the volume taken off the channel's at that step; sync buzzer: the R13 shape in the low byte; FM: the
    // semitones above the note in bits 0-6 of the low byte), one step per interrupt. SID, sync buzzer, square
    // FM and digidrum that play: the MFP setting written (prescaler 1-7 of 4, 10, 16, 50, 64, 100, 200; data 1-256): a
    // SID of n steps runs n interrupts per period of its note, a sync buzzer and an FM two, a digidrum one per sample.
    uint8_t timerSteps = 0;  // steps of timerWave used
    std::array<uint16_t, 16> timerWave{};
    uint8_t timerPrescaler = 0;  // MFP prescaler index (1-7)
    uint16_t timerData = 0;  // MFP data register value (1-256)
    uint8_t digidrum = 0;       // Digidrum: sample 1-8 and its MFP rate
    uint8_t digidrumRate = 0;
    bool digidrumStart = false;  // the digidrum starts at this tick
    bool startSync = false;      // the square was restarted (period 2 written first)
};

// Everything one call of the routine produced: the registers and, per channel, the notes and timer effects.
struct MaxYmTick {
    int step = 0, row = 0;  // song step and row of this tick
    bool rowStart = false;  // the rows were read at this tick
    uint8_t speed = 6;      // ticks per row after the rows of this tick
    std::array<uint8_t, 14> reg{};     // R0-R13 as the chip holds them after the writes of the routine
    std::array<uint8_t, 13> buffer{};  // R0-R12 as the routine computed them (written or not)
    uint16_t written = 0;              // registers written (bit r)
    bool shapeWritten = false;         // R13 written: the envelope restarts
    int buzzerChannel = -1;            // channel whose buzzer the routine sets up (0-2), -1: none
    std::array<MaxYmChannelTick, 3> ch{};
    uint8_t sync = 0;  // demo sync byte ('Z')
    // 'U' (STe microwire) at this tick, as the LMC1992 data the routine (gwEm's replay, read as the
    // reference) sends; -1 unchanged. U00-U0C: the bass 0 to 12 (2·data − 12 dB); U10-U1C: the treble 0 to 12;
    // U80-UA0: the master volume 8 to 40 (2·data − 80 dB, -64 to 0 dB); UC0-UE0: the pan, both side volumes 0 to 20
    // (2·data − 40 dB): UC0-UCF the left at 20 and the right at 4 to 19, UD0-UE0 the right at 20 and the left at 20
    // down to 4. The other values do nothing.
    int8_t steBass = -1, steTreble = -1;
    int8_t lmcMaster = -1, lmcLeft = -1, lmcRight = -1;
};

// A software model of maxYMiser's replay routine (see the file comment): one tick() per routine call (one VBL at 50
// Hz in maxYMiser). Pure computation on its own copy of the song: no allocation in tick(), no shared state; used by
// the maxYMiser import (one pass over the song) and by the YM/MOD Player.
class MaxYmPlayer {
public:
    // The song and voiceset are copied; the playback starts at step 0 as the routine's init does.
    MaxYmPlayer(const MysSong& song, const MyvVoiceset& voices);

    // One call of the routine.
    MaxYmTick tick();

    // Jam mode (the editor's live mode, saved with the song): off by default, the song plays as the editor plays
    // it outside that mode.
    void setJamMode(bool on) noexcept { jam_ = on; }
    bool savedInJamMode() const noexcept { return song_.header[39] != 0; }  // editor header byte 39

    int step() const noexcept { return step_; }  // song step being played
    int row() const noexcept { return row_; }  // row of that step (0-63)
    // Times the song went back since the start (to its repeat step, or sent back by a looping pattern in jam mode):
    // 0 during the first pass.
    int loops() const noexcept { return loops_; }

private:
    struct Voice {
        std::array<uint8_t, 48> rec{};  // the instrument as the effects left it (bytes 16-63 of its record)
        int8_t noiseTranspose = 0;  // 'O': added to the noise sequence's values
        uint8_t seqTick = 0;  // ticks into the current sequence step
        bool synced = false;  // start sync done
        uint8_t volumeColumn = 0;  // attenuation of the row's volume column
        int16_t portaRate = 0, portaAcc = 0;  // portamento ('P') speed and offset so far
        std::array<uint8_t, 2> extraArp{};  // semitones of the 'X' arpeggio effect (two nibbles)
        uint8_t extraArpStep = 0;
        bool digidrumStarted = false;
        int8_t transpose = 0;
        std::array<uint8_t, 7> pos{};  // positions of the volume, arpeggio, vibrato, mixer, noise, fixed, PWM sequences
        bool pulseSet = false;         // '9' set the pulse width: its slide no longer counts
        uint16_t vol = 0, mix = 0, noise = 0, fix = 0;  // current values of the sequences
        int16_t arp = 0, vib = 0;
        uint8_t pwm = 0;
        uint8_t done = 0;  // sequences that stopped (bit 0 volume ... bit 6 pulse width)
        int16_t slideRate = 0, slideAcc = 0;  // pitch slide effect speed and offset
        int8_t pwmSlideRate = 0;  // kept by the row reads
        int16_t pwmSlideAcc = 0;
        uint8_t instrument = 0;
        uint8_t note = 0;  // current note (0: none)
        // Fresh state of a row with an instrument (rec and what follows it is cleared up to the slide).
        void restart() noexcept;
        void cut() noexcept;  // note off: everything up to the slide, the instrument forgotten
    };

    // Steps of one call, in tick() order: the rows (readRow, then the two effect columns), the sequences, the volume
    // and periods, the timer effects, the slides, then the song's position (nextStep).
    uint16_t sequenceWord(uint8_t n, int at) const noexcept;
    void readRow(int c, uint8_t pattern, int row, MaxYmChannelTick& o);
    void effect(int c, uint8_t fx, uint8_t param, bool muted);
    void sequences(Voice& v);
    uint8_t volume(Voice& v) const noexcept;
    uint16_t squarePeriod(Voice& v, int bit, bool square);
    uint16_t buzzerPeriod(Voice& v) const noexcept;
    void timers(int c, MaxYmTick& t);
    void slides(Voice& v) noexcept;
    void nextStep();

    MysSong song_;
    MyvVoiceset voices_;
    std::array<Voice, 3> v_{};
    std::array<uint8_t, 4> patterns_{};  // patterns of the current step: A, B, C, DMA
    int step_ = 0, next_ = 1, row_ = 0, counter_ = 0, speed_ = 6, loops_ = 0;
    uint8_t timerMask_ = 7, mutes_ = 0;  // header bytes 36 and 37 ('Y' changes the mask)
    bool midiClock_ = false, jam_ = false;  // midiClock_: header byte 31 bit 0, 'S' ignored
    std::array<uint8_t, 13> buf_{};  // registers as computed (R0-R12)
    std::array<uint16_t, 3> toneWord_{};  // last square period word per channel
    uint16_t buzzWord_ = 0;
    std::array<uint8_t, 14> chip_{};  // R0-R13 as the chip holds them
    std::array<uint8_t, 3> timerKind_{};   // effect that the timer of each channel plays between two calls (0: stopped)
    std::array<int16_t, 3> timerShape_{};  // shape that a sync buzzer timer leaves in R13 (-1: it changes along its steps)
    int chipShape_ = 0;                    // R13 as the chip holds it, the timers' writes included (-1: unknown)
    uint32_t d2_ = 0;  // what the sequences leave in a stopped sequence's position (see sequences())
    uint8_t sync_ = 0;  // last 'Z' value
    int8_t steBass_ = -1, steTreble_ = -1;  // 'U' of the rows of this tick
    int8_t lmcMaster_ = -1, lmcLeft_ = -1, lmcRight_ = -1;  // 
};

// Ticks of one pass of a song: from the start until it goes back to its repeat step (or a looping pattern
// sends it back), as MaxYmPlayer plays it; 0 when that takes more than `maxTicks`.
uint32_t maxYmSongTicks(const MysSong& song, const MyvVoiceset& voices, uint32_t maxTicks);

// The note tables of the routine: square period of note n (0-127) at 2 MHz, buzzer period, and the semitone factors
// (32 × 2^(i/12)) used to scale portamentos.
uint16_t maxYmSquarePeriod(int n) noexcept;
uint16_t maxYmBuzzerPeriod(int n) noexcept;
uint16_t maxYmSemitoneScale(int i) noexcept;
// Rate (Hz) of the interrupts that the routine sets for a timer effect of `steps` steps at `period` (tone period units
// at 2 MHz): `steps` interrupts per period, rounded to the MFP's prescalers and data; 0 when it cannot play it (the
// effect is then silenced). A sync buzzer counts 2 steps.
double maxYmTimerHz(uint16_t period, int steps) noexcept;

}  // namespace stym::ymio
