// STYM2149 — ymengine: internal state of the voice engine (shared by Engine.cpp and Sequencer.cpp)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Transcription of the worklet of the prototype (YMProc: setupVoice, applyPitch, trigger, allocVoice, relVoice,
// killTag, arpTick, slideTo, process) on an exact time base: everything that touches a voice is dated in cycles of
// the master clock (VBL frames, slide steps, timer interrupts, ADSR stages, fade steps), instead of the host
// sample.
//
// Everything here runs on the thread that renders (the audio thread in the plugin), without allocation or lock;
// only the constructor and Engine::prepare allocate. Three time units meet: the host sample (events, sequencer
// countdowns), the master cycle (c: the internal events of the voices, register writes) and the internal step
// (t = c / 8, the rate at which a YM channel changes its output).
// - Events: the Engine API queues them (push); render() applies each one at its sample, after rendering the voices
//   up to there (at(), eventCycle()).
// - Voices: a fixed array (Engine::kVoices); each voice keeps its sound frozen at the attack and the cycle of its next
//   internal event (slide step, VBL frame, timer interrupt, end of ADSR stage, fade step: Voice::nextEvent).
// - 32-channel mode: each voice runs its VirtualChannel; every change of its output level is written onto the left
//   and right buses as a step (dL, dR) at its internal step, with a change of slope (sL, sR) during a smooth ADSR
//   ramp. integrateBus sums the steps into one value per internal step (bufL, bufR), which the output chain
//   (TickStreamOutput) resamples to the host rate: all the voices go through a single resampler per side.
// - 3-channel modes: the voices of a chip write its registers (applyChip, only what changes), dated at their cycle,
//   with the rules of the shared noise and envelope registers; ChipRenderer emulates and resamples the chip.
// The sequencer (Sequencer.cpp) and the echo of the notes drive the voices through the same functions as the
// keyboard (setupVoice, relVoice, touch).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

#include "ymcore/DigiDetect.h"
#include "ymcore/TickStreamOutput.h"
#include "DmaBank.h"
#include "FxChain.h"
#include "MasterStrip.h"
#include "StereoDelay.h"
#include "ymcore/Ym2149.h"
#include "ymengine/Engine.h"
#include "ymengine/Mfp68901.h"
#include "ymengine/Pitch.h"
#include "ymengine/Sequence.h"
#include "ymengine/VirtualChannel.h"

namespace stym::ymengine {

namespace detail {
inline constexpr uint64_t kNever = UINT64_MAX;  // cycle of an internal event that is not scheduled
inline constexpr double kDrumRate = 7800;      // base rate of the sampled drums (drumRate)
inline constexpr uint64_t kFadeRate = 48000;   // one fade step = one sample of the prototype, counted at 48 kHz

inline double jsRound(double x) noexcept { return std::floor(x + 0.5); }  // JavaScript Math.round

// ceil(t × num / den) and floor(t × num / den) without overflow as long as den × num fits in 64 bits.
inline uint64_t mulDivCeil(uint64_t t, uint64_t num, uint64_t den) noexcept {
    const uint64_t q = t / den, r = t % den;
    return q * num + (r * num + den - 1) / den;
}
inline uint64_t mulDivFloor(uint64_t t, uint64_t num, uint64_t den) noexcept {
    const uint64_t q = t / den, r = t % den;
    return q * num + (r * num) / den;
}
inline uint64_t ceilCycles(double x) noexcept { return x <= 0 ? 0 : uint64_t(std::ceil(x)); }

// Drum generators: a hit plays to its end, without ADSR or modulation.
inline bool isDrum(Generator g) noexcept { return g == Generator::Digidrum || g == Generator::Chipdrum; }

// xorshift64* for the draws specific to the plugin (seed of the Random walk slides outside the sequencer, analog
// pitch, Random LFO); the interrupt jitter has its own generator (IrqJitter).
struct Rng64 {
    uint64_t s = 0x9E3779B97F4A7C15ull;
    uint64_t next() noexcept {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1Dull;
    }
};

// Kinds of the events queued by the Engine API (one per public event function).
enum class EventType : uint8_t {
    NoteOn, NoteOff, Bend, Wheel, AllOff, ManualOff, PlayerStart, MidiClock, MidiStart, Mix,
    MuteExtra,            // the voices cut by the Player view (setVoiceMuteExtra): a the mask
    PlayerMutes,          // what the Player view cuts (setPlayerMutes): playerTracksAsk, playerChannelsAsk
    MidiStop, MidiContinue, MidiSongPosition, SeqPlay, SeqStop, SeqQueue, SeqPreview, SeqSongJump, DrumPreview,
    SeqPlayFrom,          // playback from a Song entry (YM Player)
    DigiPreview, DigiStop,  // preview of a Digidrum slot
    DmaPreview, DmaStop,  // preview of a DMA slot
    Program,              // Program Change
    Pressure, NotePressure, MpeBend, MpePressure, MpeSlide,  // MIDI expression
    DrumPad, DrumPadOff,                                      // drum pads
    KeysOff,                                                  // the MIDI controller is gone
    SeqLoopSteps,                                             // steps played in a loop
    SessionLaunch, SessionOff,                                // the Session view's clips
    SeqLocate,                                                // a step of a Song entry
    SeqPause,                                                 // a 1: pause, 0: resume
    SamplePreview,  // a slot, b bit 0 DMA, bit 1 loop, bit 2 the 8-bit source, bit 3 the joint; value from + to × 2^26
    ListenTable,    // a track, b the pitch table of the bank its played notes take, 0: none
};
// Event of the next render (Impl::push). a, b and value carry its arguments (note and velocity, pattern, slot, Program
// Change, MPE channel; semitones of a bend, cents of the wheel, accent of a preview, pressure, MPE channel of a note);
// mix: settings of a Mix event.
// Listen to the joint of the SAMPLE EDITOR: the preview starts this long before the loop's end.
inline constexpr double kJointMs = 200;

struct Event {
    uint32_t offset = 0;  // sample of the block
    uint32_t order = 0;   // rank of arrival: keeps the order of the events at the same sample
    EventType type = EventType::NoteOn;
    int16_t a = 0, b = 0;
    int16_t track = -1;  // target track (notes, bend, wheel); -1: keyboard playing or all the tracks
    double value = 0;
    TrackMix mix{};
};

// Wanted state of a chip channel (registers of one channel).
struct Wanted {
    uint16_t tone = 0;   // tone period, 0 to 4095
    uint8_t noise = 0;   // noise period (R6)
    bool toneOn = false, noiseOn = false;
    uint8_t volume = 0;  // 5 bits, bit 4 = envelope
    uint16_t envPeriod = 0;
};

// One voice (Impl::voices, Engine::kVoices of them): the sound frozen at its attack (setupVoice), its pitch, the
// cycles of its internal events, and in 32-channel mode its contribution to the buses. A voice is reused by the next
// note; `on` false: silent and free.
struct Voice {
    bool on = false;
    VoiceTag tag = VoiceTag::Manual;
    int track = -1;
    int note = -1;     // MIDI note (whole part; the fraction is in `fine`)
    uint64_t age = 0;  // rank of the attack (Impl::stamp)
    int chip = 0, channel = 0;  // 3-channel: chip and channel

    // Sound frozen at the attack. volBase: 4-bit volume of the note; vol4: that of the current frame (table, Chip
    // ADSR, LFO); shape: R13; slot: Digidrum or Chipdrum slot, or DMA slot.
    Generator gen = Generator::Chip;
    bool toneOn = true, noiseOn = false, envVolume = false;
    uint8_t noisePeriod = 8, volBase = 13, vol4 = 13, shape = 8, sidMin = 0, slot = 0;
    // Subtracted volume: the steps that the VOL of its step takes off each frame's 4-bit volume, floor 0.
    uint8_t volSub = 0;
    double frameVs = 1;  // volume factor of the last frame (table volume / 15 times the Chip ADSR; 1 without them)
    // The integers of the last frame's volume outside the studio: its VOL step and ADSR level, 0 when the
    // frame played the bare volume; setLevel keeps them for a new level (non-regression review 27/11/2026, N3).
    uint8_t frameTab = 0;
    uint32_t frameAuthLevel = 0;
    uint16_t envPeriod = 12800;
    double sidRatio = 1, vibCents = 0, vibHz = 6;
    // Timer waves: programmable SID wave (0 steps: square) and Sync Buzzer shapes, position in each; R13 shape
    // of the track (step at 0, other generators). Square of the menu: sqSteps interrupts per period (0: the
    // prototype's square, toggled at each one), high over the first sqHigh.
    std::array<uint8_t, kSidWaveSteps> sidWave{};
    std::array<uint8_t, kBuzzSteps> buzz{};
    uint8_t sidWaveLen = 0, wavePos = 0, buzzLen = 0, buzzPos = 0, trackShape = 8;
    // Buzzer FM: the semitones of each step above the envelope period, and those of the step playing.
    std::array<uint8_t, kBuzzSteps> buzzSemi{};
    uint8_t envSemi = 0;
    // Sync square: a Chip Voice whose timer turns its tone edge over; syncHit: an interrupt to apply.
    bool syncSq = false, syncHit = false;
    uint8_t sqSteps = 0, sqHigh = 1;
    // FM Voice: indices in kFmMultiples, or semitones above the note (fmSemis), one step per interrupt
    // over fmLen steps (wavePos).
    std::array<uint8_t, kSidWaveSteps> fmWave{};
    uint8_t fmLen = 1;
    bool fmSemis = false;
    // Buzzer: tuned envelope (ratio to the frequency of the note, fine tune included; 0: period of the
    // track), YM Pad.
    double envTune = 0;
    bool ymPad = false;
    bool ornOn = false, ornLoop = true;
    uint8_t ornLen = 8, ornRate = 1;
    // loop point, start of the release part (0: none), and the NSE and VOL rows' own length and speed (0:
    // the table's; a row with either runs on its own position, ornRowPos).
    uint8_t ornLoopAt = 0, ornRelAt = 0;
    std::array<uint8_t, 2> ornRowLen{}, ornRowRate{};
    std::array<int8_t, kOrnamentSteps> ornPitch{};
    std::array<uint8_t, kOrnamentSteps> ornNoise{};
    std::array<uint8_t, kOrnamentSteps> ornVol{};
    double accent = 1;     // 32-channel: velocity, audio gain
    double digiLevel = 1;  // 3-channel: accent of the digidrums
    std::array<uint8_t, 16> digiMap{};  // 3-channel, digiLevel < 1: sample value → attenuated value
    double drumTr = 1;     // pitch factor of a drum hit from the OCT and TON rows

    // ADSR: affine value per stage, aRef at cycle aT, slope per cycle. adsrChip: it scales the 4-bit volume at each VBL
    // frame (Chip ADSR, always in 3-channel mode except for DMA); otherwise it is a smooth gain on the buses.
    bool adsrOn = false, adsrChip = false;
    uint8_t stage = 0;
    double aRef = 1, aSlope = 0;
    uint64_t aT = 0, stageEnd = kNever;
    double atk = 0, dcy = 0, rel = 0, sus = 1;  // durations in cycles
    // Authentic 3ch and Multi-PSG: the Chip ADSR's level of the last frame and the release's start, in
    // 1/32768, as STYMREPL has them.
    uint32_t frameLevel = 32768, relLevel = 0;

    // Pitch. fine: fraction of a semitone (track arpeggio on a slid base). fCur, fTarget, f0: current pitch, target
    // and start of the slide, in Hz. tp: tone period of the note and its slide; tpEff: the period of the frame (table,
    // vibrato), 0 for tp. timerHz: frequency asked of the effect timer.
    double fine = 0;
    double fCur = 440, fTarget = 440, f0 = 440;
    uint16_t tp = 284, tpEff = 0;
    double timerHz = 0;

    // Slide: glide steps left out of glideN, at glideMilli steps per 1000 s; step k is dated glideStart + ⌈k × clock /
    // glideMilli × 1000⌉ (glideIndex: steps done).
    uint32_t glide = 0, glideN = 0, glideMilli = 0, glideIndex = 0;  // glideMilli: steps per 1000 s
    SlideCurve curve = SlideCurve::Linear;
    uint8_t slcOv = 0;  // curve of the CRV row for the next slide of the sequencer
    uint32_t seed = 1;
    uint64_t glideStart = 0, nextGlide = kNever;
    // Fraction of a slide step begun when a slide is interrupted: the next slide of the voice resumes it
    // (vblP of the prototype, which only restarts from zero when a note is triggered).
    double glidePhase = 0;

    // VBL frames (modulation, or Chipdrum frames in 3-channel mode): frame k at vblStart + ⌈k × clock × 1000 / vblMilli⌉, no
    // drift. vibPhase: phase of the vibrato (0 to 1); ornPos, ornFrm: step of the table and frame within it.
    bool vblOn = false;
    uint32_t vblMilli = 50000;  // frames per 1000 s (59.96 Hz NTSC: 59960)
    uint64_t vblStart = 0, vblIndex = 0, nextVbl = kNever;
    // The replay tick of frame 0 since the Play (Impl::tickNow): where a chip vibrato on Free run is.
    uint64_t tick0 = 0;
    // The replay routine's clock: the position of frame 0 and of the release in 16.16 ticks, as STYMREPL
    // counts them (the step's start plus its gate), for the age of the ADSR's release; -1 where the sequencer gave
    // none (the cycles then).
    int64_t pos16Base = -1, pos16Rel = -1;
    // A frame put off to its sequencer tick: its own cycle and the one it waits for; the end of an ADSR
    // stage in between waits for the frame, at its own cycle (stageAt).
    uint64_t vblNominal = 0, vblWait = kNever, stageAt = kNever;
    double vblHz() const noexcept { return double(vblMilli) / 1000.0; }
    double vibPhase = 0;
    int ornPos = 0, ornFrm = 0;
    // the positions of the NSE (0) and VOL (1) rows that run on their own; the release part playing (the
    // note released), and the fade of the voice waiting for its end (ornRelFade: its length in steps, 0: none).
    std::array<int, 2> ornRowPos{}, ornRowFrm{};
    bool ornRel = false, ornRelEnd = false;
    int ornRelFade = 0;
    // Table and vibrato before the last frame, chained instrument that sounds (0: none): what the next note of an
    // arpeggio takes over (ModCarry).
    int ornPrevPos = 0, ornPrevFrm = 0;
    std::array<int, 2> ornRowPrevPos{}, ornRowPrevFrm{};
    double vibPrev = 0;
    // The pitch table of the bank that the note plays: its number, taken at the attack from the Mxx in
    // force on its track (xx - 1; 0: none, the sound's own rows), its step and the frame within it, on their own from
    // the attack; and before the last frame (ModCarry).
    uint8_t bankTab = 0;
    int bankPos = 0, bankFrm = 0, bankPrevPos = 0, bankPrevFrm = 0;
    // LFOs (two): settings, phase (0 to 1) and value of the Random shape, also before the last
    // frame (ModCarry); what they add at this frame: noise period steps, factors of the envelope period and of the SID
    // ratio, pan, cents of the cutoff of the track's filter.
    struct Lfo {
        TrackLfo set;
        double phase = 0, rand = 0, prev = 0, randPrev = 0;
    };
    std::array<Lfo, kLfos> lfo{};
    int lfoNoise = 0;
    double lfoEnv = 1, lfoRatio = 1, lfoPan = 0, lfoCut = 0;
    std::array<double, kLfos> lfoFx{};  // percent of the Track FX setting each LFO moves
    // Panning of the PAN row kept by a sequencer note that Stop or a jump of the host released (NaN: that of its
    // track), so that a stereo song does not fold to the centre during the releases.
    double panHeld = std::numeric_limits<double>::quiet_NaN();
    uint16_t linked = 0;  // chained instrument that sounds (1 to 4096), 0: none
    uint16_t ins = 0;     // instrument of the note (1 to 4096), 0: the track's sound (VOICES of the Player)
    // Effects of the CMD row: what the slides added since the attack (4-bit volume steps, semitones of the
    // envelope frequency, noise period steps upwards) with the factor of the envelope period, and the fine tune of the
    // track in semitones (Fxx).
    double slVol = 0, slEnv = 0, slNoise = 0, slEnvK = 1, cmdFine = 0;
    int cmdSdp = 0;         // sxx of its track, added to the SDP row
    double cmdCentsB = 0;   // dxx of its track, added to the Timer B detune
    double envRowK = 1;  // ENV row of the table at this frame: factor of the envelope period
    double ownHz = 0;    // own rate of the timer, interrupts per second; 0: it follows the note
    int tmrRow = 0;      // TMR row of the table at this frame: cents on the own rate
    int sdpRow = 0;      // SDP row of the table at this frame: the SID's low levels moved
    int bfmRow = 0;      // BFM row of the table at this frame: the buzzer FM's semitones moved
    int envRowD = 0;     // EPR row of the table at this frame: offset of the envelope period after ENV
    // MIDI expression: MPE member channel of the note (0: none), its own bend in semitones, its pressure (0 to
    // 1, polyphonic aftertouch or MPE), its MPE slide (CC74, 0 to 1, 0.5 neutral) and the factor of the envelope
    // period that the wheel, the pressure and the slide give (Envelope targets).
    uint8_t mpeCh = 0;
    double mpeBend = 0, press = 0, slide = 0.5, exprEnvK = 1;
    bool ornNoiseOn = false;
    // Articulation of the sound: pitch sweep (semitones away at the attack, seconds to come back to the note),
    // noise on the first atkNoise replay ticks (atkNoiseOn while it lasts), seconds without vibrato after the attack.
    double sweepSemis = 0, sweepSec = 0;
    uint8_t atkNoise = 0;
    bool atkNoiseOn = false;
    double vibDelaySec = 0;
    // Instrument sequences: rows, pitch settings, sound of the note that the GEN, MIX and NP rows
    // replace for the duration of a step.
    SeqRows rows;
    bool rowsOn = false;
    uint8_t fixedNote = 60;
    ChipVibrato chipVib;   // the sound's chip vibrato, and the step of its cycle the note started on (Vxx)
    uint8_t chipVibStart = 0;
    uint16_t link = 0;
    uint16_t matrix = kPitchMatrixDefault;
    bool hardSync = false;
    double detune = 0, analog = 0;  // semitones: detune of the track, analog draw of the note
    Generator baseGen = Generator::Chip;
    bool baseTone = true, baseNoise = false, baseEnv = false;
    uint8_t baseNoisePeriod = 8;
    uint16_t baseEnvPeriod = 12800;
    bool genOv = false, mixOv = false, npOv = false;  // current step replaced by GEN, MIX, NP
    bool chainNext = false;  // last step of a table in Hold played: the chained instrument takes the next frame
    uint16_t envEff = 0;  // envelope period driven by the pitch (matrix, Buzzer target), 0: envPeriod
    bool wasMod = false;  // pitch modulated at the previous frame (the wheel can come back to zero)
    const ChipDrumFrame* frames = nullptr;  // register drum (Chipdrum in 3-channel mode): its frames in the kit
    int frameCount = 0, framePos = 0;

    // Effect timer (mode frozen at the attack). Mfp: the quantised setting and the timer model; Free: next
    // interrupt and period in fractional cycles. nextIrq: cycle of the next interrupt. sidHigh: the SID square is on
    // its high volume; dpos: position in the sample of a drum (sample; sampleLen: its length, or the End of a
    // Digidrum).
    bool timerOn = false;
    bool fxStart = false;  // timer started since the last frame of the recorder (RegisterFrame::Effect::restart)
    TimerMode timerMode = TimerMode::Mfp;
    MfpTimer mfp;
    MfpSetting mfpSet{};
    double freeNext = 0, freePeriod = 0;
    uint64_t nextIrq = kNever;
    // Timer B of the Sync Buzzer: on, its shape, its rate moved from the first timer's by centsB; next
    // interrupt and period in fractional cycles (always Free: the first timer's rate, MFP or not, times the ratio).
    bool timerB = false;
    uint8_t shapeB = 0xE, shapeA = 0;  // shapeA: the last shape of the first timer
    double centsB = 0;
    double freeNextB = 0, freePeriodB = 0;
    uint64_t nextIrqB = kNever;
    bool sidHigh = true;
    uint32_t dpos = 0;
    const uint8_t* sample = nullptr;
    uint32_t sampleLen = 0;
    // Sustain loop of a Digidrum: from loopStart to loopEnd (its Start and End) while the note is held.
    bool looping = false;
    uint32_t loopStart = 0, loopEnd = 0;
    // DMA voice: 8-bit sample of the bank, read step (frequency of the note / that of the root note),
    // next frame and duration of a frame in internal steps, left and right values of the frame played
    // (±DmaBank::kScale), gain of the volume tables and of the Chip ADSR (VBL frames).
    const int8_t* pcm = nullptr;
    uint32_t pcmFrames = 0;
    bool pcmStereo = false, pcmLoop = false;
    double pcmPos = 0, pcmStep = 1, pcmRootHz = 261.6255653005986, pcmNext = 0, pcmPeriod = 1;
    double pcmL = 0, pcmR = 0, pcmGain = 1;
    uint32_t pcmStart = 0;   // first frame read at the attack (Start, then Oxx); pcmFrames: its End
    // Loop of the sample with Loop on: pcmStart to pcmFrames, or the slot's own Loop start and Loop end.
    uint32_t pcmLoopFrom = 0, pcmLoopTo = 0;
    uint64_t dmaSerial = 0;  // rank of the start of the DMA voice (DmaFrame of the recorder: the most recent)

    // Fade: fadeLen steps of 1 / 48 000 s, the amplitude fadeAmt losing 1/64 per step; a CUT with Fade takes
    // steps of 1 / 12 800 s (fadeRate).
    int fadeLen = 0, fadeStep = 0;
    double fadeAmt = 1;
    bool faded = false;  // a fade step since the last meters: its fast volume steps are no Digidrum
    uint64_t fadeStart = 0, nextFade = kNever, fadeRate = kFadeRate;

    // To pass to the channel: envelope restart (R13), tone reset (32-channel); envRetrig: rewrite of R13 alone
    // (Rxx command).
    bool restart = false, toneRestart = false, envRetrig = false;

    // Buses of the 32-channel mode: contribution cL + sL × (t − busT) at step t. cM and sM: mono contribution to the
    // separate output of track busTrack.
    double cL = 0, cR = 0, sL = 0, sR = 0, cM = 0, sM = 0;
    // Mixer meter: contribution seen by the oscilloscope of track meterTrack; cMeterD: half the difference of the
    // right and left sides, a stereo DMA sample's alone.
    double cMeter = 0, cMeterD = 0;
    int8_t meterTrack = -1;
    // Its share of the focused track's bus: cMeter's while it plays on that track, 0 otherwise.
    double cF = 0;
    uint64_t busT = 0;
    int busTrack = -1;
    int8_t tap = -1;  // track whose effects bus carries cL, cR, sL and sR; -1: the left and right buses
    // Sub-oscillator (16 to 64 channels): octaves below the tone (0: none), its 4-bit volume.
    uint8_t subOct = 0, subVol = 0;
    uint8_t idx = 0;      // 5-bit output index of the channel (level in tab1)
    double gainBase = 0;  // accent × drum gain × fade × mixer (without ADSR or panning)
    double gainR = 0;     // gainBase of the right side: that of a stereo DMA sample has its own fader
    double kL = 0, kR = 0;  // gainBase and gainR × panning of each bus
    double gS = 0;  // send of the delay: the contribution on the send buses is that of the buses × gS
    // Echo of the notes: entry of the note in the echoes (0: none), rank of the repeat that the voice plays.
    uint32_t echoId = 0;
    uint8_t echoRep = 0;

    bool fading() const noexcept { return fadeLen > 0; }
    bool smoothAdsr() const noexcept { return adsrOn && !adsrChip; }
    // Cycle of the next internal event of the voice (kNever: none).
    uint64_t nextEvent() const noexcept {
        return std::min({nextGlide, nextVbl, nextIrq, nextIrqB, stageEnd, nextFade});
    }
};

// Note whose echo is on: what its repeats play, the samples of its attack and of its release (kNever while it
// is held), the time between two repeats, the next repeat to attack and the next to release.
// src, dst: track of the note and of its repeats; ins: its instrument (0: the sound of the track); gen, vol, note,
// level, drumTr: the other arguments of its attack (setupVoice); voice: the voice that plays it. Times in samples.
struct EchoNote {
    uint32_t id = 0;  // 0: free
    int src = 0, dst = 0, ins = 0, gen = -1, vol = 0, voice = 0, slot = -1;  // slot: that of a drum pad
    double note = 0, level = 1, drumTr = 1;
    uint64_t start = 0, end = kNever;
    double period = 1;
    int repeats = 0, drop = 0, nextOn = 1, nextOff = 1;
    uint8_t tab = 0;  // the pitch table of the bank its note started with, which its repeats play; 0: none
    uint8_t sub = 0;  // the steps its note's VOL took off (Subtracted volume), which its repeats keep
};

// Registers last written to a chip of the 3-channel modes (applyChip writes only what changes) and the owners of the
// shared registers. r7: mixer, bit ch = tone off, bit 3 + ch = noise off (0x3f: all off, as at reset).
struct ChipCache {
    uint16_t tone[3] = {};
    uint8_t volume[3] = {};
    uint8_t r7 = 0x3f;
    uint8_t r6 = 0;
    bool noiseOn[3] = {};
    int noiseOwner = -1;  // channel whose noise period is in R6
    int envOwner = -1;    // channel that drives R11-R13
    uint16_t envPeriod = 0;
    uint8_t shape = 0xff;  // last R13 written (0xff: none yet)
    uint32_t mute = 0;     // channels muted by mute or solo (bit per channel)
};

// Keyboard arpeggio: idx position in the list of notes (dir: direction in UpDown), cur: step of the table shown
// (arpStep), lastSrc: held note of the last step (replayed while the last note is released), phase: fraction of a
// step at the Hz cadence, clockTicks: half pulses counted, fresh: a key pressed (or a MIDI note) since the
// last step, which starts a note of its own.
// A step of an arpeggio being played: its ratchet notes, from `start` (a fraction of the step, the swing)
// one `(1 - start) / count` apart, each held for `gate` of its share. next: the notes started; open: the last one sounds
// and has its gate to come.
struct ArpSched {
    bool active = false, open = false;
    int count = 1, next = 0;
    double start = 0, gate = 1;
    double note = 0;
    int vel = 0;
    double at(int k) const noexcept { return start + k * (1 - start) / count; }
    double offAt(int k) const noexcept { return at(k) + gate * (1 - start) / count; }
    // An event of the step is due at `phase`.
    bool due(double phase) const noexcept {
        if (!active) return false;
        if (open && gate < 1 && next > 0 && offAt(next - 1) <= phase + 1e-9) return true;
        return next < count && at(next) <= phase + 1e-9;
    }
};

struct ArpState {
    int idx = -1, dir = 1, cur = -1;
    int lastSrc = -1;
    bool fresh = false;
    int track = -1;  // track of the held notes: -1 for keyboard playing, otherwise the targeted focused track
    double phase = 0;
    int clockTicks = 0;
    // steps played since the arpeggio started (the per-step rows: modulo the length; Swing: the odd ones),
    // the step being played, the keys down (Latch: the notes held without them, `latched`).
    int steps = -1;
    ArpSched sched;
    std::array<bool, 128> down{};
    bool latched = false;
};

// Curve of a Buzzer or Noise slide (Kxx, Qxx; 32-channel mode): from cycle start, over len cycles (the steps to
// the next command of its kind), the offset of the notes goes along the shape of the CRV row by `total` in all (the
// distance the speed covers there in a straight line); 0: Linear, the speed per frame.
struct SlideCurveRun {
    int curve = 0;
    uint64_t start = 0, len = 1;
    double total = 0;
    uint32_t seed = 1;  // Random walk
};

// Sequencer track during playback (channel fields of the worklet: offIn, cutIn, rt, arp*, polyLeft…). The
// countdowns are in host samples, as in the prototype.
struct LaneState {
    // Countdowns of the gate (offIn) and of CUT (cutIn); tiedHold: the note is held by TIE or SLD; slidePend: the
    // note carries SLD, the next note of the track is reached by a slide.
    int64_t offIn = 0, cutIn = 0;
    // The gate's position in the routine's 16.16 ticks, -1: none known; the next RTG hit's, and their period.
    int64_t offPos16 = -1, rtPos16 = -1, rtPer16 = 0;
    bool tiedHold = false, slidePend = false;
    bool lateStep = false;  // the step plays late (Dxx)
    uint8_t volNow = 15;    // the VOL in force: the note's, or the last one set on a held step since
    uint8_t volSub = 0;     // Subtracted volume: 15 - that VOL for the notes of the track, 0 when scaled
    int8_t volMode = -1;    // vxx: kVolModeScaled or kVolModeSubtracted from its row on; -1 the track's own
    // RTG retriggers (the sound of the step, level of the step × 0.92).
    int rtLeft = 0;
    int64_t rtPeriod = 0, rtClk = 0;
    double rtNote = 0, rtLevel = 1, rtDrumTr = 1;
    int rtGen = -1;
    uint8_t rtMix = 0;
    // Instruments (INS row): that of the sounding note (ties, slides), of the RTG retriggers, of the arpeggio.
    int ins = 0, rtIns = 0, arpIns = 0;
    // Digidrum track: the Digidrum instrument that the INS row of the hit's step names, whose eight pads replace the
    // track's for the hit and its retriggers; 0: the track's pads.
    int digiKit = 0;
    bool digiSlide = false;  // SLD on the Digidrum hit that plays: the next one from its pad retunes it
    // FX and SND rows: the Insert and the Send of the track in %, from the step of their Ixx and Wxx on; -1:
    // those of the track. The effects of those cells: slot of SeqData::stepFx and stepMaster, 0: none.
    int insert = -1, send = -1;
    int fxSlot = 0, masterSlot = 0;
    // Note of the last attack, that the held steps strike again (RTG) or arpeggiate (ARP).
    double heldNote = 0;
    // Commands of the row (CMD row): countdown of Rxx; vibrato held by V00 until the next Vxx (VIB
    // row); LFO and modulation table held by L00 and M00, arpeggiator run by J01 (LFO, MOD and ARP rows,
    // twelfth DAW test, items 142 to 144).
    bool vibOff = false, lfoOff = false, modOff = false, arp = false;
    // Mxx beyond 01: the pitch table of the bank that the notes attacked from its row on play, xx - 1; 0:
    // the sound's own rows.
    uint8_t modTab = 0;
    uint8_t vibStart = 0;  // Vxx beyond 01: the step of its cycle a chip vibrato starts the notes on, xx - 1
    // A chip vibrato on Free run: the replay tick where the track's cycle is on its first step (the Play, then
    // what the last Vxx made it: step xx at the tick of its row).
    int64_t vibOrigin = 0;
    // Pattern track the switches were last read in: another one (a new pattern, Play) takes the state of its last
    // switch before the step (laneSwitches). Compared, never read.
    const SeqLane* switchLane = nullptr;
    int64_t envIn = 0;
    // Step effects: speeds of the slides (Axy, Bxy, Nxy: x - y per tick), fine tune in semitones (Fxx) and
    // envelope shape (Exx, 0: that of the sound), each until the next command of its kind; DMA offset of the row in
    // frames (Oxx); countdowns of the delayed step (Dxx, with the rest of the row after it) and of the cut (Cxx).
    int volSpeed = 0, envSpeed = 0, noiseSpeed = 0;
    SlideCurveRun envCurve, noiseCurve;  // Kxx, Qxx
    // Gxx: the level of the step glides from vgFrom to vgTo, that of the next step, over vgLen cycles from
    // cycle vgStart (the step).
    bool vg = false;
    double vgFrom = 1, vgTo = 1;
    uint8_t vgSubFrom = 0, vgSubTo = 0;  // Subtracted volume: the steps taken off glide instead
    uint8_t vgVolFrom = 15, vgVolTo = 15;  // and the VOL they come from, which glides (bug review 04/12/2026, B4)
    uint64_t vgStart = 0, vgLen = 1;
    double fine = 0;
    int sidDepth = 0;    // sxx: the SID depth of the track's notes moved by -15 to +15
    double centsB = 0;   // dxx: the Timer B of its Sync Buzzers detuned by -100 to +100 cents
    uint8_t shape = 0;
    uint32_t offset = 0;
    int64_t delayIn = 0, cutCmdIn = 0;
    // A track whose steps have a division of their own (polymetry 2): the step of its lane it plays (-1: none
    // yet), and its steps to come within the step of the Song, each a countdown in samples, its step and its length.
    int ownStep = -1;
    int64_t ownPass = 0;  // the loop of its own steps that ownStep belongs to (CND)
    struct Sub {
        int64_t in = 0;
        int step = 0;
        double dur = 0;
        int64_t pass = 0;
    };
    static constexpr int kSubs = 16;  // a step of 1/64 in a Song at 1/4
    std::array<Sub, kSubs> sub{};
    bool drumOver = false;  // Ticks: the hit held to the end of the pattern goes on into the next one
    double delayRest = 0, delayStep = 0;  // Dxx: the rest of the row after the delay, and the whole row
    // The late step in the routine's clock: its tick in 16.16 (-1: none, as stepPos16) and the ticks of the
    // row left to it, for the gate and the release of its note.
    int64_t delayPos16 = -1;
    int delayTicks = 0;
    bool fineLate = false;  // Fxx of a row delayed by Dxx: it bends the notes that sound at the delayed step
    bool shapeLate = false;  // Exx of a row delayed by Dxx: the notes that sound take it at the delayed step
    // Chord voices: steps left and gate of the voices of a step.
    std::array<int, kSeqChordVoices> polyLeft{};
    std::array<int64_t, kSeqChordVoices> polyOff{};
    int64_t polyDone = -1, rowSerial = 0;  // the last row whose chord voices played; rows of the track
    uint64_t noteRow = 0;  // the Song's row (Impl::songRow) whose step of the track holds a note
    // uxx: a chord voice of the step started later, its countdown in samples (0: none) and what it plays.
    struct Strum {
        int64_t in = 0;
        double note = -1, level = 1, drumTr = 1;
        int mix = 0, ins = 0, dur = 1;
        int64_t gateHold = 0;
    };
    std::array<Strum, kSeqChordVoices> strum{};
    // Track arpeggio: arpNote, root of the step (-1: none); arpIdx and arpDir, position in the list; arpClkT, half
    // pulses counted; arpFx, arpLvl, arpMix: generator, level and SRC of the step; arpHold: suspended on the root (ARP
    // 0 on a tied step); arpLastN: last root played (arpLastSet), kept for the release.
    int arpNote = -1, arpIdx = -1, arpDir = 1, arpClkT = 0, arpFx = -1;
    double arpPhase = 0, arpLvl = 1;
    int arpSteps = -1;   // steps of the arpeggio since it started (per-step rows, Swing)
    ArpSched arpSch;     // the step being played (ratchet, gate, swing)
    bool arpGated = false;  // its note let go by its gate, or silent (volume 0)
    uint8_t arpMix = 0;
    bool arpHold = false;
    bool arpLastSet = false;
    double arpLastN = 0;
    // Slide of the root under the arpeggio (ARP + SLD): interval in semitones, steps in all and left, curve, current
    // offset, steps per second and phase of the next step.
    int arpGl = 0, arpGlN = 0, arpGlLeft = 0, arpGlCv = 0;
    double arpGlNow = 0, arpGlHz = 0, arpGlP = 0;
    uint32_t rand = 1;  // draws of the Random arpeggio, reseeded at each step
};

// Transport and position of the sequencer.
struct SeqState {
    bool on = false;
    // Length of the pattern played, its current step, and steps since the start of the playback (-1 before the first).
    int len = 16, step = 15;
    int64_t stepAbs = -1;
    // Internal clock: phase advanced per sample, in steps (BPM) or in ticks (Ticks); dur: length of the current step.
    // phaseLow: what the sums of the phase lost to rounding (compensated sum).
    double phase = 1, dur = 1, phaseLow = 0;
    // The start of the current step in ticks since the Play (Ticks timing), and whether a step has started.
    uint64_t tickPos = 0;
    bool tickFirst = true;
    // The ticks the call in progress adds to the phase once the tracks have counted the frame down (Quantize to VBL),
    // and the cycle of the first step: where the replay tick of now is read (Impl::tickNow).
    double lead = 0;
    uint64_t startC = 0;
    // Count-in before a recording: beats of the metronome left before the first step, the beats of a bar,
    // and the samples left before the next beat.
    int countLeft = 0, countTotal = 0, countBar = 4;
    // Pause: the internal clock held, the notes cut, the position kept until Play or Pause again.
    bool paused = false;
    double countWait = 0;
    int pattern = 0, queued = -1;  // pattern played (≥ kSeqRestPattern: a Rest or NoteOff entry), queued (-1: none)
    // Song: entry played, repeats of it done, entry queued (-1: none).
    int songPos = 0, songRep = 0, songQueued = -1;
    int songPass = 0;  // its pass through the section of a jump (SeqStatus::songPass)
    // Extended Song: the queued entry is the one after the end (restart); current jump and jumps done.
    bool songWraps = false;
    bool songBack = false;  // the queued entry is reached by a jump back or the loop of the Song
    // Where the last Stop left the Song: entry, its repeat and the step played; Play takes it up.
    bool resumeOk = false;
    int resumePos = 0, resumeRep = 0, resumeStep = 0;
    // The jump in progress where Play takes the Song up: its entry and the jumps it had taken; -1: none, the
    // Song's jumps from zero.
    int resumeLoopAt = -1, resumeLoopCount = 0;
    // A resumed Play whose first step has not played yet: seq.step is the step before the resume point, so a Stop
    // keeps the point instead of moving it back a step (count-in, review 22/11/2026, R33).
    bool resumeHeld = false;
    int loopAt = -1, loopCount = 0;
    // Where the Song's entry played started (absolute steps), for the tracks whose loop starts again there
    // (SeqRestart); entrySeen: the entry it is of (-1: none yet).
    int64_t entryFrom = 0;
    int entrySeen = -1;
    // Steps played in a loop outside the Song: from `loopFrom` to `loopTo`; -1: none (a Stop ends it).
    int loopFrom = -1, loopTo = -1;
    // Session view: each track plays its clip, a pattern's lane looped on that pattern's length from the
    // step it was launched at (clipFrom, absolute), instead of the pattern or the Song; -1: stopped. clipNext: the
    // clip launched for the next start of the pattern played (-1: stop the track; kNoClip: nothing).
    static constexpr int16_t kNoClip = -2;
    bool session = false;
    std::array<int16_t, kTracks> clip = filledClips(-1), clipNext = filledClips(kNoClip);
    std::array<int64_t, kTracks> clipFrom{};
    std::array<uint16_t, kTracks> clipLoops{};  // loops of each clip since it started (follow actions)
    // The step each clip was launched at: a clip launched Legato on its loop's start counts no loop there.
    std::array<int64_t, kTracks> clipSetAt{};
    uint64_t clipFlip = 0, clipNextFlip = 0;    // launched with Alt: the curves the other way, bit = track
    uint32_t followRng = 0x2149u;               // the random follow actions
    static constexpr std::array<int16_t, kTracks> filledClips(int16_t v) noexcept {
        std::array<int16_t, kTracks> a{};
        for (int16_t& x : a) x = v;
        return a;
    }
    // MIDI clock: external transport (Start/Stop/Continue), pulses counted, smoothed duration of a pulse.
    bool run = false;
    int clockCount = 10;  // half pulses counted in the current step
    // Ticks: current speed, that of the song at start, changed by Sxx.
    int speed = 6;
    // The Song entry's own TK set the speed on the line about to play (songArm, songOnWrap): the TK curve does not
    // take that line from it (S-1).
    bool entrySpeed = false;
    // BPM cadence: tempo set by the last Txx, 0: none (that of the Song entry or of the song).
    int cmdBpm = 0;
    double spt = 1000;       // MIDI clock: smoothed samples per pulse
    uint64_t lastClock = 0;  // sample of the last pulse
    // Host sync: end of the playback without loop reached going forward (absolute step); the sequencer is silent as
    // long as the host plays beyond it, and starts again if the host goes back. -1: none.
    int64_t parkedAt = -1;
};

// Metronome (metroBeep of the prototype): sine of 1 760 Hz (first beat) or 880 Hz, gain 0.4 or 0.24 decaying
// exponentially towards 0.0001 in 45 ms, stopped at 50 ms; added to the main output, outside the chip and outside
// the master volume (the prototype played it straight to the audio output).
struct Click {
    bool on = false;
    double phase = 0, inc = 0, gain = 0, mul = 1;  // sine phase and step; gain, multiplied by mul at each sample
    uint32_t t = 0, ramp = 0, len = 0;             // samples played, of decay, in all
};
}  // namespace detail
using namespace detail;

// State of an engine, owned by Engine (impl_) and used only from its rendering thread. The functions follow the
// order of a note's life: ADSR, pitch, timer, fade, attack (setupVoice), internal events, channel state, 32-channel
// buses, 3-channel chips, recorder, mixer, allocation and playing, echo, keyboard arpeggio, events, render.
struct Engine::Impl {
    EngineConfig config{};
    bool prepared = false;
    // Bass and treble of the STE chain playing now: config.render.board's, or those of a command of the
    // sequencer from its step until Play or a new setting.
    // One machine per chip: the bass and treble playing now on each chip's outputs (its YM, its tracks, the
    // DMA sound of its STE), and those of its setting, which Play brings back. Chip 0 has every output in 16 to 64 ch.
    std::array<int, kMaxChips> toneBass{}, toneTreble{}, setBass{}, setTreble{};
    // The LMC1992 commands of each machine (gxx, lxx, rxx, mxx): master, left and right volumes and mix, as
    // their data (the TOS setting: 0 dB, the YM with the DMA sound); Play starts from it.
    struct Lmc {
        int master = kLmcMasterMax, left = kLmcSideMax, right = kLmcSideMax, mix = kLmcMixYm;
        bool operator==(const Lmc&) const = default;
    };
    std::array<Lmc, kMaxChips> lmc{};
    // The LMC1992 plays on a machine that is an STE with Output chain STE, in the 3-channel modes.
    bool lmcOn(int k) const noexcept {
        return !studio() && k >= 0 && k < kMaxChips && chainOf(k) == ymcore::BoardChain::STE &&
               chipIsSte(global.mode, global.ste, k);
    }
    // Gains of machine k's LMC1992 on its left and right side, for its YM (the mix) or its DMA sound; 1 without it.
    std::pair<float, float> lmcGains(int k, bool ym) const noexcept {
        if (!lmcOn(k)) return {1.0f, 1.0f};
        const Lmc& c = lmc[size_t(k)];
        if (ym && c.mix != kLmcMixYm) return {0.0f, 0.0f};
        const double m = lmcGain(lmcMasterDb(c.master));
        return {float(m * lmcGain(lmcSideDb(c.left))), float(m * lmcGain(lmcSideDb(c.right)))};
    }
    double toneGlideMs = 0;  // glide of a change during playback
    // Every output that has the board chain (the STE bass and treble): main, tracks, chips, shadows, send, taps.
    template <class F>
    void forEachBoard(F&& f) noexcept {
        f(outL);
        f(outR);
        for (int t = 0; t < kTracks; ++t)
            if (trackOut(t)) f(outT[size_t(t)]);
        f(outF);
        for (auto& c : chips) f(c);
        for (int t = 0; t < kShadows; ++t)
            if (trackOut(t)) f(shadow[size_t(t)]);
        for (SteBus& b : steBus) {  // the DMA bus of each STE machine of Multi-PSG
            f(b.outL);
            f(b.outR);
        }
        f(outSL);
        f(outSR);
        for (Tap& p : taps) {  // the buses of the tracks whose effects are on
            f(p.outL);
            f(p.outR);
        }
    }
    // chip < 0: every chip.
    void applyBoardTone(int chip, int bassDb, int trebleDb, bool glide) noexcept;
    // Every output that has the board chain, with the chip whose machine it belongs to.
    template <class F>
    void forEachBoardOwned(F&& f) noexcept {
        const bool one = studio();
        auto chipOf = [&](int t) { return one ? 0 : std::max(0, trackRole(global.mode, global.ste, t).chip); };
        f(outL, one ? 0 : dmaBusChip(0));
        f(outR, one ? 0 : dmaBusChip(0));
        for (int r = 1; r < kMaxSte; ++r) {
            f(steBus[size_t(r - 1)].outL, dmaBusChip(r));
            f(steBus[size_t(r - 1)].outR, dmaBusChip(r));
        }
        for (int t = 0; t < kTracks; ++t)
            if (trackOut(t)) f(outT[size_t(t)], chipOf(t));
        f(outF, one ? 0 : dmaBusChip(0));
        for (int k = 0; k < kMaxChips; ++k) f(chips[size_t(k)], one ? 0 : k);
        for (int t = 0; t < kShadows; ++t)
            if (trackOut(t)) f(shadow[size_t(t)], chipOf(t));
        f(outSL, 0);
        f(outSR, 0);
        for (Tap& p : taps) {
            f(p.outL, 0);
            f(p.outR, 0);
        }
    }
    // The tone of each chip on its outputs again, after a change of mode or machine moves the tracks.
    void refreshTones() noexcept {
        if (!prepared) return;
        forEachBoardOwned([&](auto& o, int k) { o.setBoardTone(toneBass[size_t(k)], toneTreble[size_t(k)], false); });
    }
    GlobalParams global{};
    // The VBL played, in frames per 1000 s: vblMilliHz, or the whole vblHz without it.
    uint32_t vblMilli() const noexcept {
        return std::max<uint32_t>(1, global.vblMilliHz ? global.vblMilliHz : global.vblHz * 1000);
    }
    double vblHzD() const noexcept { return double(vblMilli()) / 1000.0; }  // the same in Hz
    // seqSample's step of the internal clock per sample before dt and the tempo scale, (vblHz or BPM / 60 × steps per
    // beat) / host rate, and its ticksTiming(): kept while nothing that changes them has run (seqIncStale: a render's
    // start, an event, a step, the other clocks; OA11).
    double seqIncQ = 0;
    bool seqIncTicks = false, seqIncStale = true;
    double tempoScale = 1.0;  // Engine::setTempoScale
    Engine::StepHook stepHook = nullptr;  // Engine::setStepHook
    void* stepUser = nullptr;      // the hook's user pointer, passed back to it
    Engine* stepEngine = nullptr;  // the Engine that owns this Impl, passed to the hook
    double curveBpm = 0;      // Engine::setTempoCurve, 0: none
    // Engine::setSpeedCurve, 0: none; curveSpeedSet: the value it last set (a change sets the speed, the rows'
    // Sxx then go on changing it), 0 at each Play.
    int curveSpeed = 0, curveSpeedSet = 0;
    std::array<TrackParams, kTracks> tracks{};  // Engine::setTrack
    KitParams kitParams = kKitBanks[0].kit;     // Engine::setKit; `kit` below is its rendering
    // Preview of an instrument of the kit (dprev of the worklet): slot (-1: nothing) and position at 7 800 Hz.
    int previewSlot = -1;
    double previewPos = 0;
    // The note of a SeqPreview (the Arpeggiator's steps, a drum of the Piano Roll) let go after kPreviewMs while the
    // sequencer is stopped (Indus, 18/11/2026 06:37): whether a note is pending, and the samples left
    // on each track (0: none), a preview on another track no longer taking the first one's.
    static constexpr int kPreviewMs = 240;
    bool previewPending = false;
    std::array<int64_t, kTracks> previewLeft{};
    DrumKit kit;
    // Digidrum samples: 4-bit values read where their owner keeps them (Engine::shareUserSample), or the copy
    // userOwn kept by setUserSample.
    std::array<std::span<const uint8_t>, kDigidrumSlotsMax> user{};
    std::array<std::span<const int8_t>, kDigidrumSlotsMax> userSource{};  // the 8-bit sources, for the preview
    std::array<std::vector<uint8_t>, kDigidrumSlotsMax> userOwn{};  // copies made by setUserSample (allocating)
    std::array<DigidrumSlot, kDigidrumSlotsMax> digiSlots{};  // rate, root note, fine tune, loop
    // Preview of a Digidrum slot (editor): slot (-1: nothing), position and step per output sample; looping: the
    // slot's Loop was on during the preview, which stops when Loop goes off.
    int digiPreviewSlot = -1;
    double digiPreviewPos = 0, digiPreviewInc = 0;
    bool digiPreviewLooping = false;
    bool digiPreviewSource = false;  // the 8-bit source played instead of the 4-bit values
    bool digiRanged = false, digiRangeLoop = false;  // frames of the SAMPLE EDITOR's preview
    SampleSpan digiRange{};

    std::array<Voice, kVoices> voices{};
    // 3-channel modes: the note held (TIE) on a channel that a Digidrum hit took, given back at the hit's end.
    std::array<Voice, kVoices> held{};
    std::array<bool, kVoices> heldOn{};
    std::array<VirtualChannel, kVoices> vch{};  // channel of each voice (32-channel mode)
    std::array<uint8_t, 128> manualCut{};       // live notes cut by the sequencer, per MIDI note
    uint64_t stamp = 0;                         // attacks so far (Voice::age)
    uint64_t songRow = 0;                       // rows of the Song played, from 1
    std::array<double, kTracks> bend{};   // pitch bend of each track, in semitones
    std::array<uint8_t, kTracks> program{};  // instrument chosen by Program Change (0: the sound of the track)
    std::array<double, kTracks> wheel{};  // wheel of each track, 0 to 1
    std::array<double, kTracks> press{};  // channel pressure of each track, 0 to 1
    // MPE member channels 1 to 15: the last bend, pressure and slide of each, which its next notes start with.
    static constexpr int kMpeChannels = 16;
    struct MpeChannel {
        double bend = 0, press = 0, slide = 0.5;
    };
    std::array<MpeChannel, kMpeChannels> mpe{};
    int mpeNoteCh = 0;  // MPE channel of the note being attacked (setupVoice)
    // Drum pad being attacked: the generator and the slot it imposes on trigger and setupVoice, or -1.
    int padGen = -1, padSlot = -1;
    uint8_t echoTab = 0;  // echoPlay: the pitch table of the bank of the repeat being set up, its note's
    uint8_t echoSub = 0;  // echoPlay: the steps its note's VOL took off
    int previewSub = -1;  // SeqPreview: the steps of the note previewed, -1 out of it

    // Live mixer. panStep: panning of the PAN row of the current step (NaN: that of the mixer); panNow: the panning
    // that panL and panR give, from which the LFO moves a voice.
    std::array<double, kTracks> live{}, panL{}, panR{}, panStep{}, panNow{};
    std::array<double, kTracks> liveR{};  // the right side of a stereo DMA sample, otherwise live
    std::array<double, kTracks> sendNow{};  // send of each track to the delay
    // Insert and Send of the FX and SND rows of the current step, 0 to 1 (NaN: those of the track).
    std::array<double, kTracks> stepInsert{}, stepSend{};
    // Effects of the FX cell of each track and of the SND cells: slot (1 to kStepFxSlots) of the sequence's
    // tables, 0 none; that of the SND cells, the last track's that has one.
    std::array<int, kTracks> fxSlotNow{};
    int masterSlotNow = 0;

    // Arpeggio played on the keyboard: notes held (velocity per note, list in the order of pressing). heldSrc: track
    // whose channel holds the note (per-channel routing), -1 for the keyboard of the focused track (Omni, Layer).
    ArpState arp;
    std::array<int, 128> heldVel{};
    std::array<uint8_t, 128> heldList{};
    std::array<int8_t, 128> heldSrc{};
    int heldCount = 0;
    bool arpWasEnabled = false;
    ProtoXorshift arpRng;  // Random keyboard arpeggio, the prototype's generator
    Rng64 rng;             // the plugin's own draws
    IrqJitter jitter;    // delay added to the timer writes (GlobalParams::irqJitterCpuCycles)
    MfpClockMap mfpMap;  // MFP cycles <-> master cycles at the clock of chip 0

    // Events of the next block, queued by push() and sorted by sample in render(); dropped: those past kMaxEvents.
    std::array<Event, kMaxEvents> events{};
    uint32_t eventCount = 0, eventOrder = 0;
    uint64_t dropped = 0;

    // Time.
    uint64_t samples = 0;  // samples rendered since the reset
    uint64_t base = 0;     // sample where the time base of the current mode starts (outputs reset)
    uint64_t genPos = 0;   // 32-channel: next internal step to compute

    // 32-channel mode: buses and output.
    std::array<double, 128> tab1{};  // level of one channel alone per 5-bit index, 1 = index 31
    // The same plus a sub-oscillator at each 4-bit volume while index bit 5 is set.
    std::array<std::array<double, 64>, 16> subTab{};
    // Steps (dL, dR) and changes of slope (sL, sR) written by the voices, indexed by internal step from genPos; the
    // integrated buses (bufL, bufR) from step bufBase, not yet consumed by the output chain; vL, vR: value of the
    // last integrated step; sigL, sigR: slope in progress.
    std::vector<double> dL, dR, sL, sR;
    std::vector<float> bufL, bufR;
    uint64_t bufBase = 0;
    double vL = 0, vR = 0, sigL = 0, sigR = 0;
    bool slopeWritten = false;  // a slope has been written in sL / sR since the last render
    ymcore::TickStreamOutput outL, outR;
    // Separate outputs of the tracks (32-channel): one mono bus per prepared track, with the same step / slope /
    // integrated buffer / resampler layout as the main buses above.
    uint64_t trackMask = 0;  // EngineConfig::trackOutputs: bit t, track t has a separate output
    std::array<std::vector<double>, kTracks> dT, sT;
    std::array<std::vector<float>, kTracks> bufT;
    std::array<double, kTracks> vT{}, sigT{};
    std::array<bool, kTracks> wroteT{};
    std::array<ymcore::TickStreamOutput, kTracks> outT;
    // The focused track at the host rate (Engine::setFocusScope): its voices' steps (cMeter's, without the
    // ADSR slopes) on a bus of its own in 16 to 64 channels and for the DMA tracks in 3 channels, resampled as the
    // main one; the chip channels it plays in 3 channels, from the chip's levels. focusRing: its last samples.
    int focusTrack = -1;
    std::vector<double> dF;
    std::vector<float> bufF, focusHost, scratchF;
    double vF = 0;
    bool wroteF = false;
    ymcore::TickStreamOutput outF;
    std::array<float, Engine::kFocusSamples> focusRing{};
    uint32_t focusPos = 0;  // the oldest sample of focusRing
    // The voice's share of the focus bus from step index i (from genPos) on: cm while it plays on the focused track.
    void focusUpdate(Voice& v, size_t i, double cm) noexcept {
        const bool on = v.track == focusTrack && focusTrack >= 0;
        if (!on && v.cF == 0) return;
        const double want = on ? cm : 0;
        if (want == v.cF) return;
        dF[i] += want - v.cF;
        v.cF = want;
        wroteF = true;
    }
    // Bus of the focused track: the steps of [w, w + count) integrated (silent without a voice on the track).
    void integrateFocus(size_t w, uint64_t count, uint64_t onTracks) noexcept {
        if (focusTrack < 0) return;
        float* b = bufF.data() + w;
        double v = vF;
        if (!wroteF && v == 0) {
            std::fill(b, b + count, 0.0f);
            return;
        }
        for (size_t i = 0; i < count; ++i) {
            v += dF[i];
            b[i] = float(v);
            dF[i] = 0;
        }
        wroteF = false;
        if (!((onTracks >> focusTrack) & 1u)) v = 0;  // no voice left on the track: exact zero
        vF = v;
    }
    // n samples of the focus at the host rate (focusHost) into focusRing.
    void focusKeep(uint32_t n) noexcept {
        for (uint32_t i = 0; i < n; ++i) {
            focusRing[focusPos] = focusHost[i];
            focusPos = (focusPos + 1) % uint32_t(focusRing.size());
        }
    }
    // The focus bus and its share in every voice cleared, joined in silence to the main one (a new track, a reset).
    void clearFocus() noexcept {
        std::fill(dF.begin(), dF.end(), 0.0);
        std::fill(bufF.begin(), bufF.end(), 0.0f);
        for (Voice& v : voices) v.cF = 0;
        vF = 0;
        wroteF = false;
        focusRing.fill(0);
        if (!dF.empty()) outF.joinSilent(outL);
    }
    std::vector<float> scratch;  // output prepared but not wanted in this render
    // Audio delay, live in 16 to 64 channels while it is on: send buses beside the left and right ones, with
    // the same steps × the send of the track of each voice and the same output chain, joined in silence when the delay
    // goes live; their output at the host rate (sendL, sendR), the echoes added to the mix before the Master.
    bool sendLive = false;
    bool delayLive = false;  // the delay on, on the send buses (the Chorus and Reverb of the send bus may be)
    std::vector<double> dSL, dSR, sSL, sSR;
    std::vector<float> bufSL, bufSR;
    double vSL = 0, vSR = 0, sigSL = 0, sigSR = 0;
    ymcore::TickStreamOutput outSL, outSR;
    std::vector<float> sendL, sendR;
    detail::StereoDelay delay;
    // Master effects of the main output, 16 to 64 channels: Filter, Phaser, Flanger, Tape and
    // Compressor as inserts; the Chorus and the Reverb on the send bus, fed by the Send of each track.
    detail::FxChain fx;
    detail::FxChain sendFx;
    std::vector<float> busL, busR;  // one effect of the send bus at a time
    // the mastering stage after the chain; the second send bus (its Reverb, fed by the Send B of the tracks
    // after their own effects: every track that sends to it on a bus of its own, as for its effects); the returns of
    // the send buses gathered (retL, retR), cut, set to their level and ducked under the dry mix before they join it;
    // Compare (the main output without MASTER FX at its loudness with it: the mean squares of both, cmpDry and cmpWet);
    // the peaks before and after MASTER FX.
    detail::MasterStrip strip;
    detail::FxChain sendFxB;
    bool outputMuted = false;  // Engine::setOutputMuted
    // Every resampler of the outputs muted or not (Engine::setOutputMuted), again at each render: the buses swap theirs.
    void applyOutputMuted() noexcept {
        const bool m = outputMuted;
        for (auto& c : chips) c.setMuted(m);
        for (auto& c : shadow) c.setMuted(m);
        for (auto* o : {&outL, &outR, &outSL, &outSR, &outF}) o->setMuted(m);
        for (auto& o : outT) o.setMuted(m);
        for (auto& t : taps) {
            t.outL.setMuted(m);
            t.outR.setMuted(m);
        }
        for (auto& b : steBus) {
            b.outL.setMuted(m);
            b.outR.setMuted(m);
        }
    }
    bool sendsCleared = false;  // both send buses cleared outside the studio modes (updateSendLive)
    bool busBLive = false;  // Send B's bus is running (its Reverb on, or its tail not yet faded)
    // Host-rate buffers: Send B's input, the gathered returns, and the dry copy kept for Compare.
    std::vector<float> sendBL, sendBR, retL, retR, cmpL, cmpR;
    std::array<detail::MasterBiquad, 2> retF{};  // the low cut and the high cut of the returns
    double duckEnv = 0;  // ducking envelope of the returns, follows the dry mix's level
    double cmpDry = 0, cmpWet = 0, cmpGain = 1, cmpAmt = 0;
    float masterInPeak = 0, masterOutPeak = 0;  // TrackMeters::masterIn and masterOut until the next read
    // Settings of Send B's chain: only its Reverb, from MasterStripParams.
    MasterFxParams busBParams() const noexcept {
        MasterFxParams p;
        p.reverb = global.strip.reverbB;
        p.reverbSize = global.strip.reverbBSize;
        p.reverbDamp = global.strip.reverbBDamp;
        p.reverbMix = global.strip.reverbBMix;
        return p;
    }
    // The returns gathered in retL and retR joined to the mix: their cuts, their level and the ducking.
    void returnMix(float* left, float* right, uint32_t n) noexcept {
        const MasterStripParams& s = global.strip;
        const double rate = double(hostRate());
        const bool lowCut = s.returnLowHz > kReturnLowCutMin + 0.5, highCut = s.returnHighHz < kReturnHighCutMax - 0.5;
        // design() sets the coefficients alone: the state of the filters goes on.
        using K = detail::MasterBiquad::Kind;
        constexpr double q = detail::MasterStrip::kButterQ;
        if (lowCut) retF[0].design(K::HighPass, rate, std::min(s.returnLowHz, kReturnLowCutMax), q, 0);
        else retF[0].clear();
        if (highCut) retF[1].design(K::LowPass, rate, std::max(s.returnHighHz, kReturnHighCutMin), q, 0);
        else retF[1].clear();
        const double level = std::pow(10.0, std::clamp(s.returnDb, kReturnDbMin, kReturnDbMax) / 20);
        const double duck = std::clamp(s.duckDb, 0.0, kDuckDbMax);
        const double att = std::exp(-1 / (0.005 * rate));
        const double rel = std::exp(-1 / (std::clamp(s.duckReleaseMs, 10.0, 2000.0) / 1000 * rate));
        for (uint32_t i = 0; i < n; ++i) {
            double g = level;
            if (duck > 0) {  // the dry mix's peak: full ducking at 0 dBFS, none 40 dB below
                const double pk = std::max(std::fabs(double(left[i])), std::fabs(double(right[i])));
                duckEnv = pk + (duckEnv - pk) * (pk > duckEnv ? att : rel);
                const double db = 20 * std::log10(duckEnv + 1e-9);
                g *= std::pow(10.0, -duck * std::clamp((db + 40) / 40, 0.0, 1.0) / 20);
            }
            double x[2] = {double(retL[i]), double(retR[i])};
            for (int c = 0; c < 2; ++c) {
                if (lowCut) x[c] = retF[0].run(c, x[c]);
                if (highCut) x[c] = retF[1].run(c, x[c]);
            }
            left[i] += float(x[0] * g);
            right[i] += float(x[1] * g);
        }
    }
    // MASTER FX on n samples of the main output: the chain, then the mastering stage; Compare heard in
    // place of them at their loudness; the peaks before and after.
    void masterOut(float* left, float* right, uint32_t n) noexcept {
        const bool cmp = global.strip.compare;
        for (uint32_t i0 = 0; i0 < n; i0 += kChunk) {
            const uint32_t k = std::min<uint32_t>(kChunk, n - i0);
            float* const l = left + i0;
            float* const r = right + i0;
            float pin = 0;
            for (uint32_t i = 0; i < k; ++i) pin = std::max({pin, std::fabs(l[i]), std::fabs(r[i])});
            masterInPeak = std::max(masterInPeak, pin);
            const bool compare = cmp || cmpAmt > 0;
            if (compare) {
                std::copy(l, l + k, cmpL.data());
                std::copy(r, r + k, cmpR.data());
            }
            if (fx.live()) fx.process(l, r, k);
            if (strip.live()) strip.process(l, r, k);
            if (compare) {
                double dry = 0, wet = 0;
                for (uint32_t i = 0; i < k; ++i) {
                    dry += double(cmpL[i]) * cmpL[i] + double(cmpR[i]) * cmpR[i];
                    wet += double(l[i]) * l[i] + double(r[i]) * r[i];
                }
                // Mean squares over about 400 ms, then the gain that brings the dry sound to the loudness of the wet.
                const double c = std::exp(-double(k) / (0.4 * double(hostRate())));
                cmpDry = dry / k + (cmpDry - dry / k) * c;
                cmpWet = wet / k + (cmpWet - wet / k) * c;
                const double want = cmpDry > 1e-10 ? std::clamp(std::sqrt(cmpWet / cmpDry), 0.0625, 16.0) : 1.0;
                const double fade = double(k) / (0.010 * double(hostRate()));
                const double from = cmpGain, fromAmt = cmpAmt;
                cmpGain = want + (cmpGain - want) * c;
                cmpAmt = cmp ? std::min(1.0, cmpAmt + fade) : std::max(0.0, cmpAmt - fade);
                for (uint32_t i = 0; i < k; ++i) {
                    const double f = double(i + 1) / k;
                    const double g = from + (cmpGain - from) * f, a = fromAmt + (cmpAmt - fromAmt) * f;
                    l[i] = float(l[i] + (cmpL[i] * g - l[i]) * a);
                    r[i] = float(r[i] + (cmpR[i] * g - r[i]) * a);
                }
            }
            monoOut(l, r, k);
            float pout = 0;
            for (uint32_t i = 0; i < k; ++i) pout = std::max({pout, std::fabs(l[i]), std::fabs(r[i])});
            masterOutPeak = std::max(masterOutPeak, pout);
        }
    }
    // The Master's settings as inserts on the main output, and those of its send bus.
    // The Master's settings: those of an SND cell with effects of its own while it plays, else MASTER FX.
    const MasterFxParams& masterFx() const noexcept {
        if (masterSlotNow > 0 && seqData && size_t(masterSlotNow) <= seqData->stepMaster.size())
            return seqData->stepMaster[size_t(masterSlotNow - 1)];
        return global.fx;
    }
    MasterFxParams masterInserts() const noexcept {
        MasterFxParams p = masterFx();
        p.chorus = p.reverb = false;
        return p;
    }
    MasterFxParams sendBus() const noexcept {
        MasterFxParams p = masterFx();
        p.filter = FilterType::Off;
        p.driveType = DriveType::Off;  // the send bus has no Drive either
        p.phaser = p.flanger = p.tape = p.comp = false;
        p.bypass = false;  // the Bypass of the CHAIN frame is that of the inserts
        return p;
    }
    // Effects of the tracks, 16 to 64 channels: the voices of a track whose effects are on go onto a bus of
    // their own instead of the left and right ones (the same steps, chain and output), whose output passes the
    // effects of the track's sound before it joins the mix and the send of the delay. A voice moves from bus to bus
    // by its contribution at that step: the output chains being the same (but for the C10 of the ST board), the sum
    // does not jump. When the effects are off and have faded out, the voices go back to the left and right buses and
    // the bus plays out its tail (drained) before it stops.
    struct Tap {
        std::vector<double> dL, dR, sL, sR;
        std::vector<float> bufL, bufR;
        double vL = 0, vR = 0, sigL = 0, sigR = 0;
        ymcore::TickStreamOutput outL, outR;
    };
    // Filter of a track moved by its sound: envelope (0 to 1; stage 0 idle, 1 attack, 2 decay and sustain,
    // 3 release), note of the last attack (key tracking) and its voice (LFO Cutoff), octaves at the end of the
    // last render.
    struct TapMod {
        double env = 0, note = 60, last = 0;
        double ins = 1;  // the Insert reached at the end of the last render
        uint8_t stage = 0;
        int voice = -1;
        bool fxMoved = false;  // its chain moved by an LFO at the last render
    };
    std::array<Tap, kTracks> taps;
    std::array<detail::FxChain, kTracks> trackFx;
    std::array<TapMod, kTracks> tapMod{};
    uint64_t tapMask = 0;   // buses live (rendered)
    uint64_t tapRoute = 0;  // buses that the voices of their track go to (live and not drained)
    std::vector<float> tapL, tapR;  // output of one bus at the host rate
    std::vector<float> dryL, dryR;  // the bus before its effects, for the Insert
    // The lines of the Flanger, the Tape, the Chorus and the Reverb of the tracks' chains (FxChain::kLentBlocks, in
    // that order): a set of each per track, lent to a track while its block plays (bit j of used: set j lent; slot: the
    // set each track holds, -1 none), back once it has faded out, as the Delay's below. Every chain owned its own,
    // about 130 KB at 48 kHz, cleared at prepare (optimisation review 27/11/2026, OA15); the pool is allocated without
    // being written, and a set is cleared when lent: only the sets ever lent take memory (pages never touched stay
    // unmapped), and as there is one per track a block always has its lines.
    static constexpr int kLinePool = kTracks;
    struct LinePool {
        std::unique_ptr<float[]> mem;
        size_t size = 0;  // floats of one set
        uint64_t used = 0;
        std::array<int8_t, kTracks> slot = [] {
            std::array<int8_t, kTracks> a{};
            a.fill(-1);
            return a;
        }();
    };
    std::array<LinePool, 4> linePools;
    // The delay lines of the tracks' Delay blocks: kDelayPool pairs of rings of delayRing samples, lent to a
    // track while its Delay plays (bit j of delayUsed: pair j lent), back once it has faded out.
    static constexpr int kDelayPool = 16;
    std::vector<float> delayPool;
    uint32_t delayRing = 0, delayUsed = 0;
    std::array<int8_t, kTracks> delaySlot = [] {
        std::array<int8_t, kTracks> a{};
        a.fill(-1);
        return a;
    }();
    // Keys of the compressors (point 5): tracks whose sound keys another's, their peaks (kChunk per track) rendered
    // before the others in each slice.
    uint64_t keySources = 0, keyReady = 0;
    std::vector<float> keyBuf;

    // 3-channel modes.
    std::array<ymcore::ChipRenderer, kMaxChips> chips;
    std::array<ChipCache, kMaxChips> cache{};
    std::vector<float> chipBuf;
    // Right side minus left side of the PSG strips of the YM: added to the right output where it is stereo.
    std::vector<float> ymSide;
    std::vector<float> chipSide;  // a chip's side with the YM voices in stereo
    // Separate outputs of the tracks (3-channel): one copy of the chip per track, which receives the same writes
    // except the volume of the channels of the other tracks, held at 0 (the track plays alone on the chip).
    static constexpr int kShadows = 4 * kMaxChips;  // tracks 1 to 64: four per chip
    std::array<ymcore::ChipRenderer, kShadows> shadow;
    std::array<uint32_t, kShadows> shadowMute{};
    std::array<std::array<uint8_t, 3>, kShadows> shadowVol{};  // volumes written to each copy
    double gain3 = 1;  // chip output (kMixTable / 32768) → unit of tab1
    // Unit → output at the Master's 100 %: the three channels of a YM at their highest level are full scale, as on a
    // real ST (1.2 before, the prototype's).
    double masterUnit = 0.53;
    // The ST trackers' replay (GlobalParams::ymMix): the next tick of the mix, counted from the start of the
    // time base, and whether R7 has been written since that start.
    uint64_t ymMixK = 0;
    bool ymMixR7 = false;
    std::vector<WriteRecord>* log = nullptr;
    // Register recorder: registers written to each chip (mirror of chipWrite), R13 written since
    // the last frame, and the take in progress (chip -1: none).
    std::array<std::array<uint8_t, 14>, kMaxChips> regs{};
    std::array<bool, kMaxChips> r13Written{};
    struct Capture {
        RegisterFrame* frames = nullptr;
        DmaFrame* dma = nullptr;  // STE DMA sound, frame by frame (or none)
        DmaTracksFrame* dmaTracks = nullptr;  // the same track by track, and the start of each one's voice
        std::array<uint64_t, kSteMixTracks> trackSerial{};
        uint32_t capacity = 0, count = 0, milli = 50000;  // milli: frames per 1000 s
        int chip = -1;
        uint64_t start = 0, next = 0;  // cycle of the start, cycle of the next frame
        uint64_t slack = 0;            // cycles of one sample: a write that late still belongs to the frame
        uint64_t dmaSerial = 0;        // start of the DMA voice that took the channel last (0: none)
        int16_t sync = -1;             // Zxx of the sequencer since the last frame (-1: none)
    } cap;
    uint64_t dmaSerials = 0;  // starts of the DMA voices
    std::vector<uint16_t> chipLevels;  // 5-bit levels of the channels of the rendered chip, per sample (meters)

    // STE DMA sound: sample bank, DMA voices (Generator::Dma) with the STE machine. 32-channel:
    // voices like the others on the buses. 3-channel: the voices of the DMA tracks (dmaVoice0() and following) go
    // through the buses of the 32-channel mode (same chain as the chips: the sum afterwards equals the sum before,
    // the filters being linear), rendered by pcmHostL and pcmHostR and added to the chips.
    DmaBank dmaBank;
    std::vector<float> pcmHostL, pcmHostR;
    // The two low-pass filters of the STE between the DMA DAC and the LMC1992, with Output chain STE: the
    // switched one at 40 % of the rate of the DMA voice started last (one DMA channel on the STE), the fixed 16 kHz one.
    ymcore::SteDmaFilter dmaLpL, dmaLpR;
    // Each further STE of Multi-PSG, a machine of its own (Indus, 08/11/2026 14:21): the buses of its DMA
    // voices like the left and right ones, their output chain (its bass and treble) and its own filters; STE 1 keeps
    // the main buses and dmaLpL, dmaLpR. swapBus puts the buses of an STE in place of the main ones while its voices
    // render and integrate, the voices writing to dL, dR, sL and sR.
    struct SteBus {
        std::vector<double> dL, dR, sL, sR;
        std::vector<float> bufL, bufR, hostL, hostR;
        double vL = 0, vR = 0, sigL = 0, sigR = 0;
        bool slopeWritten = false;
        ymcore::TickStreamOutput outL, outR;
        ymcore::SteDmaFilter lpL, lpR;
    };
    std::array<SteBus, kMaxSte - 1> steBus;
    void swapBus(SteBus& b) noexcept {
        using std::swap;
        swap(dL, b.dL);
        swap(dR, b.dR);
        swap(sL, b.sL);
        swap(sR, b.sR);
        swap(bufL, b.bufL);
        swap(bufR, b.bufR);
        swap(vL, b.vL);
        swap(vR, b.vR);
        swap(sigL, b.sigL);
        swap(sigR, b.sigR);
        swap(slopeWritten, b.slopeWritten);
        swap(outL, b.outL);
        swap(outR, b.outR);
    }
    // STE whose DMA sound has buses of its own: one in Authentic 3ch, one per STE in Multi-PSG.
    int dmaBuses() const noexcept { return studio() ? 0 : std::max(1, popCount(dmaChipMask(global.mode, global.ste))); }
    // DMA voices of the bus r: those of its STE, all of them with one bus.
    int dmaBusVoice0(int r) const noexcept {
        return dmaVoice0() + (dmaBuses() > 1 ? chipFirstDma(global.mode, global.ste, dmaBusChip(r)) : 0);
    }
    // Chip of the STE of bus r (its machine's tone).
    int dmaBusChip(int r) const noexcept { return std::max(0, steChip(global.mode, global.ste, r)); }
    int dmaBusVoices(int r) const noexcept {
        return dmaBuses() > 1 ? chipDmaTracks(global.mode, global.ste, dmaBusChip(r)) : dmaTracks();
    }
    // The DMA sound of each STE through its filters (Output chain STE), then the further STE added to STE 1's.
    void filterDma(uint32_t n) noexcept {
        for (int r = 0; r < dmaBuses(); ++r) {
            const bool ste = chainOf(dmaBusChip(r)) == ymcore::BoardChain::STE;  // its machine's
            ymcore::SteDmaFilter& lpL = r ? steBus[size_t(r - 1)].lpL : dmaLpL;
            ymcore::SteDmaFilter& lpR = r ? steBus[size_t(r - 1)].lpR : dmaLpR;
            float* hl = r ? steBus[size_t(r - 1)].hostL.data() : pcmHostL.data();
            float* hr = r ? steBus[size_t(r - 1)].hostR.data() : pcmHostR.data();
            if (ste) {
                const Voice* last = nullptr;
                for (int i = dmaBusVoice0(r); i < dmaBusVoice0(r) + dmaBusVoices(r); ++i) {
                    const Voice& v = voices[size_t(i)];
                    if (v.on && v.gen == Generator::Dma && (!last || v.dmaSerial > last->dmaSerial)) last = &v;
                }
                if (last) {
                    const double hz = kDmaRateHz[size_t(std::min<int>(dmaBank.slot(last->slot).rate, kDmaRates - 1))];
                    lpL.setRate(hz);
                    lpR.setRate(hz);
                }
                for (uint32_t i = 0; i < n; ++i) {
                    hl[i] = float(lpL.process(hl[i]));
                    hr[i] = float(lpR.process(hr[i]));
                }
            }
            // The PSG strip of its STE: its left and right sides; then its LMC1992.
            const size_t gk = size_t(dmaBusChip(r));
            const auto [ll, lr] = lmcGains(int(gk), false);
            if (const float gl = global.chipGain[gk] * ll, gr = global.chipGainR[gk] * lr; gl != 1.0f || gr != 1.0f)
                for (uint32_t i = 0; i < n; ++i) {
                    hl[i] *= gl;
                    hr[i] *= gr;
                }
            if (r)
                for (uint32_t i = 0; i < n; ++i) {
                    pcmHostL[i] += hl[i];
                    pcmHostR[i] += hr[i];
                }
        }
    }

    // Mixer meters (takeMeters): peak of a voice per track, oscilloscope of the sum of the voices of the track
    // (kScopeRate points per second, meterIndex: next point since the start of the time base). A stereo DMA sample:
    // meterPeak holds the peaks of the left side, meterPeakR those of the right one (the same for the other
    // voices), meterScopeD half the difference of the right and left sides, around meterScope (their mean).
    std::array<float, kTracks> meterPeak{}, meterPeakR{};
    // Lowest and highest 5-bit level of each channel of the chips (3 per chip) since Engine::takeChipLevels, after the
    // chip's mixer: what the YM plays of a module on the ST shows in the meters of the YM/MOD Player.
    // Every chip's (the Player view's VOICES in Multi-PSG), chip k's channel c at 3k + c.
    std::array<uint8_t, 3 * kMaxChips> chanLow = [] {
        std::array<uint8_t, 3 * kMaxChips> a{};
        a.fill(31);
        return a;
    }();
    std::array<uint8_t, 3 * kMaxChips> chanTop{};
    std::array<ymcore::DigiDetect, kMaxChips> chipDigi;  // each chip's channels that play a sample
    // The chips after the first fed only once takeChipDigi reads them, that is in the Player's engine.
    bool chipDigiAll = false;
    std::array<std::array<float, kScopePoints>, kTracks> meterScope{}, meterScopeD{};
    uint32_t meterPos = 0;  // place of the next point in meterScope
    // The rows of meterScope and meterScopeD that may hold a point other than 0 (bit t: track t), and the points each
    // has had cleared since its last write: once kScopePoints, the whole row is 0 again and its bit goes. flushChips
    // clears the rows of its mask only (2 x 64 rows at each render; optimisation review 27/11/2026, OA6).
    uint64_t scopeDirty = 0;
    std::array<uint32_t, kTracks> scopeCleared{};
    void scopeWritten(int tr) noexcept {
        scopeDirty |= uint64_t(1) << tr;
        scopeCleared[size_t(tr)] = 0;
    }
    uint64_t meterIndex = 0;
    // 32-channel: steps of the voices per bucket (bucket j: seen from point meterIndex + j), level at the last point.
    // meterDD, meterLevelD: the same for the half differences of stereo samples, on the tracks where meterSide is set.
    std::array<std::vector<double>, kTracks> meterD, meterDD;
    std::array<double, kTracks> meterLevel{}, meterLevelD{};
    std::array<bool, kTracks> meterSide{};
    double meterTickInv = 1;  // 1 / meterTickStep()
    // 32-channel: first step of each bucket for the current render (meterBucket(t) = j ⇔ bucketStart[j] ≤ t <
    // bucketStart[j + 1]), last element without end. The loops of the voices so advance their bucket by comparison.
    std::vector<uint64_t> bucketStart;
    // 3-channel: samples of the points of the current render, levels of the channels of the rendered chip.
    std::vector<uint32_t> meterAt;
    uint32_t chipLevelCount = 0;

    // Sequencer.
    const SeqData* seqData = nullptr;
    int songFirst = -1;  // first playable entry of the Song (not a jump), -1: none
    const InstrumentBank* instruments = nullptr;
    const Instrument* audition = nullptr;         // instrument kAuditionIns
    // The pitch table of the bank that the notes played on a track take (keyboard, MIDI; the Modulation window's
    // Listen), 0: none. What the sequencer plays takes the table of its Mxx.
    std::array<uint8_t, kTracks> listenTab{};
    SeqState seq;
    std::array<LaneState, kTracks> lanes{};
    // ST channel of the Digidrum track of each chip set by its control line (Hxx), -1: that of the settings;
    // and the channel each track's Digidrum note took (that of its sample), -1: that of the Digidrum track.
    std::array<int8_t, kMaxChips> digiCmd = filledDigiCmd();
    // The Song's row (songRow) whose line holds an Hxx of each chip: its hits take that channel, a sample's own
    // channel given way (Indus, 23/12/2026 18:42, « la valeur saisie dans CH [est] prioritaire sur celle
    // définie dans la conf digidrum »); 0 none.
    std::array<uint64_t, kMaxChips> digiHxxRow{};
    static constexpr std::array<int8_t, kMaxChips> filledDigiCmd() {
        std::array<int8_t, kMaxChips> a{};
        for (auto& c : a) c = -1;
        return a;
    }
    std::array<int8_t, kTracks> laneDigiCh = filledLaneDigiCh();
    static constexpr std::array<int8_t, kTracks> filledLaneDigiCh() {
        std::array<int8_t, kTracks> a{};
        a.fill(-1);
        return a;
    }
    // Countdowns of the tracks driven by deadline: laneSample only runs at the sample where the first
    // countdown reaches zero (laneDue), with the samples elapsed since its last run (laneLag); at each sample as
    // soon as a track arpeggiates. Any other read or write of the tracks first catches them up (lanesCatchUp): the
    // result is that of a run at each sample. laneArps: the tracks that arpeggiate run alone at each sample, the others
    // at their deadline (optimisation review, Indus 17/11/2026: the 32 tracks ran at each sample).
    int64_t laneLag = 0, laneDue = 0;
    uint64_t laneArps = 0;
    std::vector<SeqLogRecord>* seqLog = nullptr;
    uint32_t extraMute = 0, extraMuteAsked = 0;  // setVoiceMuteExtra
    // setPlayerMutes: the tracks and the chips' channels the Player view cuts, and those asked.
    uint64_t playerTracks = 0, playerChannels = 0, playerTracksAsk = 0, playerChannelsAsk = 0;
    bool playerOut(int track) const noexcept { return track >= 0 && track < 64 && (playerTracks >> track & 1u) != 0; }
    int lentRanks = kSeqChordVoices;  // chord voices lent to another rank or to a tail (setLentChordRanks)
    // Host sync: transport of the block, last half pulse (48 per quarter note) derived from its position.
    static constexpr int64_t kNoPulse = std::numeric_limits<int64_t>::min();
    HostTransport host{};
    int64_t hostPulse = kNoPulse;
    // MIDI clock: samples until the half pulse between two clocks (0: none), at half the smoothed clock period: for
    // the arpeggios of odd division and the sequencer at 1/64.
    double halfPulseIn = 0;
    bool clockChanged = false;  // sequencer clock changed: stop at the next block
    // Quantize to VBL: first sample (since the reset) that the sequencer has not yet taken into account.
    uint64_t qFrom = 0;
    // Metronome: current beep and starts in the block (sample, first beat).
    Click click;
    std::array<std::pair<uint32_t, bool>, 8> clickAt{};
    int clickCount = 0;
    // Render in progress: the sequencer computes the voices up to the current sample before acting (at()).
    const Outputs* rOut = nullptr;
    uint32_t rSeg = 0, rI = 0;
    uint64_t rStart = 0;  // sample (since the reset) of the start of the block
    // Echo of the notes: notes whose repeats are not over, next sample where one of them acts.
    static constexpr int kEchoNotes = 128;
    static constexpr uint64_t kEchoPoll = 64;  // samples between two looks at the notes still held
    std::array<EchoNote, kEchoNotes> echoes{};
    uint32_t echoSerial = 0;
    uint64_t echoDue = kNever;

    // ------------------------------------------------------------------------------------------------------
    bool studio() const noexcept { return studioMode(global.mode); }
    // Frequency of A4 from which the notes are tuned (Tuning A4), kept within its range.
    double a4() const noexcept { return std::isnan(global.a4Hz) ? kA4Hz : std::clamp(global.a4Hz, kA4MinHz, kA4MaxHz); }
    // The square's tone period of a pitch on voice v: the tune's table of notes when it has one.
    uint16_t squareTp(const Voice& v, double hz) const noexcept {
        return tonePeriodFor(hz, clockOf(v), global.noteTable, a4());
    }
    int chipCount() const noexcept { return std::max(1, chipsOf(global.mode)); }  // 1 to 16
    ymcore::MasterClock clock() const noexcept { return config.render.chip.clock; }
    // The machine of chip k: its render configuration (clock, chain), its clock, the ratio of its cycles to
    // those of the time base (chip 0's).
    ymcore::RenderConfig rcOf(int k) const noexcept {
        ymcore::RenderConfig rc = config.render;
        if (config.perMachine && k > 0 && k < kMaxChips) {
            rc.chip.clock = config.machines[size_t(k)].clock;
            rc.board.chain = config.machines[size_t(k)].chain;
        }
        return rc;
    }
    std::array<ymcore::MasterClock, kMaxChips> chipClk{};
    std::array<uint64_t, kMaxChips> cycNum{}, cycDen{};
    void prepareMachines() noexcept {
        const ymcore::MasterClock c0 = clock();
        for (int k = 0; k < kMaxChips; ++k) {
            chipClk[size_t(k)] = rcOf(k).chip.clock;
            cycNum[size_t(k)] = chipClk[size_t(k)].num * c0.den;
            cycDen[size_t(k)] = uint64_t(chipClk[size_t(k)].den) * c0.num;
        }
    }
    // A cycle of the time base in chip k's own cycles.
    uint64_t chipCycle(int k, uint64_t c) const noexcept {
        const size_t i = size_t(k);
        return cycNum[i] == cycDen[i] ? c : mulDivFloor(c, cycNum[i], cycDen[i]);
    }
    // The clock that tunes a voice: that of its chip's machine for the YM voices of the Authentic modes.
    ymcore::MasterClock clockOf(const Voice& v) const noexcept {
        if (!config.perMachine || studio()) return clock();
        const ptrdiff_t i = &v - voices.data();
        return i >= 0 && i < 3 * chipCount() ? chipClk[size_t(i / 3)] : clock();
    }
    ymcore::BoardChain chainOf(int k) const noexcept { return rcOf(k).board.chain; }
    uint32_t hostRate() const noexcept { return config.render.hostRate; }
    // Tracks played: 16, 32, 48 or 64 in the studio modes; in 3-channel mode, four per chip, then the eight DMA tracks
    // with the STE machine.
    int trackCount() const noexcept {
        return studio() ? studioTracks(global.mode) : authenticTracks(global.mode, global.ste);
    }
    // Role of a track in the Authentic modes: its chip and its place in the chip's block of tracks.
    TrackRole role(int track) const noexcept { return trackRole(global.mode, global.ste, track); }
    // DMA tracks in 3-channel mode (STE machines): the eight that follow the YM tracks of each STE, one voice
    // each (dmaVoice0() + 8 × chip + rank).
    int dmaTracks() const noexcept { return dmaTracksOf(global.mode, global.ste); }
    bool dmaTrack(int track) const noexcept { return !studio() && role(track).dma(); }
    // The DMA tracks mixed and played by chip 1, as on an ST.
    bool ymMixOn() const noexcept { return global.ymMix > 0 && steMixOf(global.mode, global.ste); }
    // Their voices: after the three voices of each chip, eight per STE: 3N + 8S <= 64 - N.
    int dmaVoice0() const noexcept { return 3 * chipCount(); }
    // Sample played by default (dmaSlot -1): the rank of the DMA track in 3-channel mode, that of the track modulo 8
    // in 32-channel mode.
    int dmaAutoSlot(int track) const noexcept { return studio() ? track & 7 : std::max(0, role(track).dmaRank()); }
    double dmaTickHz() const noexcept { return clock().hz() / 8.0; }
    // Steps of the buses at cycle c, never before those already computed (in 3-channel mode, the buses of the DMA
    // voices run ahead of the chip by the time of their output).
    uint64_t busTick(uint64_t c) const noexcept { return std::max(c / 8, genPos); }
    int chipOfTrack(int track) const noexcept { return std::clamp(role(track).chip, 0, chipCount() - 1); }
    bool trackOut(int track) const noexcept { return track >= 0 && ((trackMask >> track) & 1u) != 0; }
    static bool hasBus(int track) noexcept { return track >= 0 && track < kTracks; }
    // Bend of a voice in semitones: the wheel of its track (when it drives the pitch), plus the fine tune of the
    // CMD row. An MPE note adds the bend of its channel.
    double pitchBendOf(int track) const noexcept {
        return track >= 0 && global.bendTarget == BendTarget::Pitch ? bend[size_t(track)] : 0.0;
    }
    double bendOf(const Voice& v) const noexcept {
        return pitchBendOf(v.track) + v.cmdFine + v.mpeBend + slidePitch(v);
    }
    // The MPE slide's pitch, in semitones: the Bend range either way.
    double slidePitch(const Voice& v) const noexcept { return slideOf(v, SlideTarget::Pitch) * global.bendRange; }
    // MIDI expression of a voice: the wheel of its track; its pressure, the higher of its channel's and its
    // own; what the two give to target t (the higher of those that drive it); whether the wheel, the pressure or the
    // MPE slide moves it, so that it needs its VBL frames. Drums have none.
    double wheelOf(const Voice& v) const noexcept { return v.track >= 0 ? wheel[size_t(v.track)] : 0.0; }
    double pressureOf(const Voice& v) const noexcept {
        return std::max(v.track >= 0 ? press[size_t(v.track)] : 0.0, v.press);
    }
    double expressOf(const Voice& v, ExpressTarget t) const noexcept {
        if (isDrum(v.gen)) return 0;
        return std::max(global.wheelTarget == t ? wheelOf(v) : 0.0, global.aftertouch == t ? pressureOf(v) : 0.0);
    }
    bool expressive(const Voice& v) const noexcept {
        if (isDrum(v.gen)) return false;
        return (global.wheelTarget != ExpressTarget::Off && wheelOf(v) > 0) ||
               (global.aftertouch != ExpressTarget::Off && pressureOf(v) > 0) || v.slide != 0.5 ||
               (global.bendTarget != BendTarget::Pitch && v.track >= 0 && bend[size_t(v.track)] != 0);
    }
    // Bend of the track of a voice when it drives target t, in semitones.
    double bendFor(const Voice& v, BendTarget t) const noexcept {
        return global.bendTarget == t && v.track >= 0 && !isDrum(v.gen) ? bend[size_t(v.track)] : 0.0;
    }
    // MPE slide of a voice, -1 to 1 (0 in the middle), for what GlobalParams::mpeSlide says it drives.
    double slideOf(const Voice& v, SlideTarget t) const noexcept {
        return global.mpeSlide == t && !isDrum(v.gen) ? std::clamp(v.slide * 2 - 1, -1.0, 1.0) : 0.0;
    }
    // Envelope targets, in octaves: up to one higher (half the period) at the top of the wheel or the pressure; the
    // slide one either way; the bend by its semitones.
    double exprEnvFactor(const Voice& v) const noexcept {
        const double s = expressOf(v, ExpressTarget::Envelope) + slideOf(v, SlideTarget::Envelope) +
                         bendFor(v, BendTarget::Envelope) / 12;
        return s != 0 ? std::pow(2.0, -s) : 1.0;
    }
    // LFO target: its depth from none at rest to the depth of the track at the top.
    double exprLfoAmount(const Voice& v) const noexcept {
        const bool driven = global.wheelTarget == ExpressTarget::Lfo || global.aftertouch == ExpressTarget::Lfo;
        return driven ? expressOf(v, ExpressTarget::Lfo) : 1.0;
    }

    // First internal step of host sample s of the time base, by the rule of ChipRenderer::cycleAtSample (exact ratio
    // in Raw; ceil(s × clk8 / host rate), clk8 the whole steps per second, in RawBox and Retro).
    uint64_t tickAtSample(uint64_t s) const noexcept {
        const ymcore::MasterClock clk = clock();
        if (config.render.mode == ymcore::OutputMode::Raw) return mulDivCeil(s, clk.num, uint64_t(clk.den) * 8 * hostRate());
        return mulDivCeil(s, (clk.num / clk.den) / 8, hostRate());
    }
    // Cycles from the start of a cadence of hz events per second to its event k: ⌈k × clock / hz⌉, without drift.
    uint64_t periodCycles(uint64_t k, uint64_t hz) const noexcept {
        return mulDivCeil(k, clock().num, uint64_t(clock().den) * hz);
    }
    // The same for a cadence given in events per 1000 s (a VBL of 59.96 Hz: 59960); exact as periodCycles for whole
    // rates.
    uint64_t periodCyclesMilli(uint64_t k, uint64_t milli) const noexcept {
        return mulDivCeil(k * 1000, clock().num, uint64_t(clock().den) * std::max<uint64_t>(1, milli));
    }

    // ---------------------------------------------------------------------------------------------- ADSR
    // Level (0 to 1) at cycle c: a straight line in the attack, decay and release, which stops at the level that
    // ends the stage; constant when frozen (0) or in the sustain (3). Stages: 1 attack, 2 decay, 4 release.
    // The Chip ADSR level at frame cycle c in 1/32768 as STYMREPL works it out: the release from its level
    // in 1/32768, by the share of its time gone in 16.16 ticks times the inverse of its length (relVoice); otherwise
    // `a`, rounded up as the export's table.
    uint32_t authenticAdsr(const Voice& v, uint64_t c, double a) const noexcept {
        if (v.stage != 4 || v.rel <= 0) return authenticLevel(a);
        const double perCycle = v.vblHz() / clock().hz() * 65536;  // 16.16 ticks per cycle
        const uint32_t rel16 = uint32_t(std::clamp<double>(std::llround(v.rel * perCycle), 1.0, double(0xffff0000u)));
        const uint32_t inv = uint32_t(std::clamp<double>(std::llround(2147483648.0 / rel16), 1.0, 65535.0));
        uint32_t age = uint32_t(std::min<double>(std::llround(double(c - v.aT) * perCycle), double(0xffffffffu)));
        // The routine's own age: the frame's position less the release's, in 16.16 ticks.
        if (v.pos16Rel >= 0 && v.vblIndex > 0)
            age = uint32_t(std::clamp<int64_t>(v.pos16Base + int64_t(v.vblIndex - 1) * 65536 - v.pos16Rel, 0,
                                               0xffffffffll));
        const uint32_t drop = (age >> 16) * inv + (((age & 0xffff) * inv) >> 16);
        if (age >= rel16 || drop >= 32768) return 0;
        return (v.relLevel * (32768 - drop)) >> 15;
    }
    // The level STYMREPL releases from at cycle c (adsrNow): on a line between the last frame's level and the next
    // one's, the next one's from there on; with no decay and the attack's top between the two, the attack's rise up
    // to it, then the sustain.
    uint32_t authenticNow(const Voice& v, uint64_t c) const noexcept {
        if (v.vblIndex == 0 || !v.vblOn) return authenticLevel(adsrAt(v, c));
        // The next frame at its own cycle when it waits for its tick.
        const uint64_t prev = v.vblStart + periodCyclesMilli(v.vblIndex - 1, v.vblMilli),
                       next = v.vblWait != kNever && v.vblWait == v.nextVbl && v.vblNominal < v.nextVbl ? v.vblNominal : v.nextVbl;
        if (next <= prev || c <= prev) return v.frameLevel;
        const double f = double(next - prev);
        // The stages up to the next frame, as the export's table chains them.
        int s = v.stage;
        double aRef = v.aRef, aSlope = v.aSlope;
        uint64_t aT = v.aT, end = v.stageEnd, top = kNever;
        // The attack's top already passed since the last frame (or on it), with no decay: the sustain since then.
        if (s == 3 && v.dcy <= 0 && v.sus < 1 && v.atk > 0 && (aT > prev || (aT == prev && v.frameLevel >= 32768)))
            top = aT;
        while (end != kNever && end < next) {
            if (s == 1) {
                if (v.dcy <= 0 && v.sus < 1) top = end;
                if (v.dcy > 0 && v.sus < 1) {
                    s = 2, aRef = 1, aT = end, aSlope = -(1 - v.sus) / v.dcy;
                    end = end + ceilCycles((1 - v.sus) * v.dcy / (1 - v.sus));
                } else {
                    s = 3, aRef = v.sus, end = kNever;
                }
            } else {
                s = 3, aRef = v.sus, end = kNever;
            }
        }
        double an = s == 3 || s == 0 ? aRef : aRef + aSlope * double(next - aT);
        if (s == 1) an = std::min(an, 1.0);
        else if (s == 2) an = std::max(an, v.sus);
        const int32_t nextL = int32_t(authenticLevel(an));
        int32_t phi = int32_t(std::min<double>(65536, std::llround(double(c - prev) * 65536 / f)));
        // The routine's share of the frame gone: the release's position past the last frame's, when the
        // last frame the voice played is the one before it there too.
        if (v.pos16Rel >= 0) {
            const int64_t past = v.pos16Rel - (v.pos16Base + int64_t(v.vblIndex - 1) * 65536);
            // The routine plays a voice's frames on the ticks from the one its attack falls on (the next one for a
            // late attack, RTG) after the tick's step: up to the release, it has played one frame fewer than the
            // voice when the voice's last frame came before the release's tick. Its next frame is then the voice's
            // last one, past already.
            const auto tickUp = [](int64_t p) { return (p + 0xffff) >> 16; };
            if (tickUp(v.pos16Rel) - tickUp(v.pos16Base) < int64_t(v.vblIndex)) return v.frameLevel;
            if (past > 0 && past <= 65536) phi = int32_t(past);
        }
        if (phi >= 65536) return uint32_t(nextL);
        if (top != kNever && v.atk > 0) {
            const int32_t jump = int32_t(std::clamp(std::ceil(double(top - prev) * 65536 / f), 1.0, 65535.0));
            const int64_t rise = int64_t(std::clamp(std::round(32768 * f / v.atk), 1.0, 65535.0));
            if (phi >= jump) return uint32_t(nextL);
            return uint32_t(std::min<int64_t>(32768, int64_t(v.frameLevel) + ((int64_t(phi) * rise) >> 16)));
        }
        const int32_t diff = std::clamp<int32_t>(nextL - int32_t(v.frameLevel), -32767, 32767);
        return uint32_t(int32_t(v.frameLevel) + ((diff * (phi >> 1)) >> 15));
    }
    double adsrAt(const Voice& v, uint64_t c) const noexcept {
        if (v.stage == 0 || v.stage == 3) return v.aRef;
        double a = v.aRef + v.aSlope * double(c - v.aT);
        if (v.stage == 1) a = std::min(a, 1.0);
        else if (v.stage == 2) a = std::max(a, v.sus);
        else a = std::max(a, 0.0);
        return a;
    }
    // Entry into a stage with value a at cycle c (chains the zero-duration stages).
    void enterStage(Voice& v, uint8_t s, double a, uint64_t c) noexcept {
        v.stageAt = kNever;  // a stage end put off to a frame belongs to the stage left (review 27/11/2026)
        for (;;) {
            v.stage = s;
            v.aRef = a;
            v.aT = c;
            v.aSlope = 0;
            v.stageEnd = kNever;
            if (s == 1) {
                if (a >= 1 || v.atk <= 0) {
                    s = 2;
                    a = 1;
                    continue;
                }
                v.aSlope = 1 / v.atk;
                v.stageEnd = c + ceilCycles((1 - a) * v.atk);
                return;
            }
            if (s == 2) {
                if (v.dcy <= 0 || a <= v.sus) {
                    s = 3;
                    a = v.sus;
                    continue;
                }
                v.aSlope = -(1 - v.sus) / v.dcy;
                v.stageEnd = c + ceilCycles((a - v.sus) * v.dcy / (1 - v.sus));
                return;
            }
            if (s == 4) {
                v.aSlope = a > 0 ? -a / v.rel : 0;
                v.stageEnd = a > 0 ? c + ceilCycles(v.rel) : c;
                return;
            }
            return;  // 0 (frozen) or 3 (sustain)
        }
    }

    // The kit rebuilt (a new VBL rate, a new kit) while register drums play: they read the slot's new frames
    // from the same point of the hit in time, no longer the old count over the new table (a hit cut short or
    // stretched). The 4-bit samples keep their lengths: their voices read on.
    void rebuildKit() noexcept {
        std::array<int, kDrumSlots> before{};
        for (int k = 0; k < kDrumSlots; ++k) before[size_t(k)] = int(kit.frames(k).size());
        kit.build(kitParams, vblMilli(), config.render.chip.clock);
        auto remap = [&](Voice& v) {
            if (!v.frames || v.slot >= kDrumSlots) return;
            const auto fr = kit.frames(v.slot);
            const int was = std::max(1, before[v.slot]), now = int(fr.size());
            v.framePos = std::min(now, int(std::lround(double(v.framePos) * now / was)));
            v.frames = fr.data();
            v.frameCount = now;
        };
        // A sampled hit reads on, within the slot's new length (a release changed changes it).
        auto clampSample = [&](Voice& v) {
            if (v.gen != Generator::Chipdrum || v.frames || !v.sample || v.slot >= kDrumSlots) return;
            v.sample = kit.sample(v.slot).data();
            v.sampleLen = std::min<uint32_t>(v.sampleLen, uint32_t(kit.sample(v.slot).size()));
        };
        for (Voice& v : voices) clampSample(v);
        for (Voice& v : held) clampSample(v);
        for (Voice& v : voices) remap(v);
        for (Voice& v : held) remap(v);
    }

    // --------------------------------------------------------------------------------------------- Pitch
    // Pitch of the note in Hz (bend, detune and analog draw included), without slide: sets the tone period and the
    // rate of the generator (timer frequency, read step of a DMA sample). Returns the frequency.
    double applyPitch(Voice& v) noexcept {
        const double f = noteHz(double(v.note) + v.fine + bendOf(v) + v.detune + v.analog, a4());
        v.tp = squareTp(v, f);
        switch (v.gen) {
        case Generator::Sid:
        case Generator::Fm:
        case Generator::SyncBuzzer: v.timerHz = pitchedTimerHz(v, f); break;
        case Generator::Digidrum: {  // pitch of the note, transposed by OCT and TON of the step
            // Rate, root note and fine tune of the slot (defaults: 7 800 Hz for C4).
            // The Tuning A4 moves it like the other notes: the slot's rate plays its root note at A4 = 440 Hz.
            const DigidrumSlot& d = digiSlots[v.slot];
            v.timerHz = d.rateHz * std::pow(2.0, (double(v.note) + v.fine - d.root + d.cents / 100) / 12.0) *
                        (a4() / kA4Hz);
            if (v.drumTr != 1) v.timerHz *= v.drumTr;
            break;
        }
        case Generator::Chipdrum: v.timerHz = kDrumRate * v.drumTr; break;
        case Generator::Dma: v.pcmStep = f / v.pcmRootHz; break;  // resampled stream
        case Generator::Chip:
            if (v.syncSq) v.timerHz = pitchedTimerHz(v, f);  // sync square: its timer follows the note
            break;
        }
        return f;
    }

    // -------------------------------------------------------------------------------------------- Timer
    uint64_t mfpFloor(uint64_t cycle) const noexcept {
        // MFP cycle in progress at master cycle `cycle` (the setting writes are dated there).
        return mulDivFloor(cycle, uint64_t(kMfpClockHz) * clock().den, clock().num);
    }
    // Effect timer of the generators played by interrupts (SID, Sync Buzzer, Digidrum, sampled Chipdrum), started at
    // cycle c. Mfp: the quantised setting is written at the MFP cycle in progress, each interrupt is converted to the
    // master cycle that follows it, plus the jitter. Free: period clock / timerHz in fractional cycles, at least 8
    // (one internal step).
    void startTimer(Voice& v, uint64_t c) noexcept {
        v.timerOn = (v.gen != Generator::Chip || v.syncSq) && v.gen != Generator::Dma && !v.frames;
        v.syncHit = false;
        v.nextIrq = v.nextIrqB = kNever;
        v.freePeriodB = 0;
        v.shapeA = v.shape;
        v.timerMode = global.timer;
        if (!v.timerOn) return;
        v.fxStart = true;
        if (v.timerMode == TimerMode::Mfp) {
            v.mfp.reset();
            v.mfpSet = mfpQuantize(v.timerHz);
            v.mfp.write(mfpFloor(c), v.mfpSet);
            if (v.mfp.running()) v.nextIrq = mfpMap.toMaster(v.mfp.nextFire()) + jitter.next();
        } else {
            v.freePeriod = v.timerHz > 0 ? std::max(8.0, clock().hz() / v.timerHz) : 0;
            v.freeNext = double(c) + v.freePeriod;
            if (v.freePeriod > 0) v.nextIrq = ceilCycles(v.freeNext);
        }
        retuneTimerB(v, c);
    }
    // Timer B of the Sync Buzzer: the rate of the first timer × 2^(centsB / 1200), started with it; a new rate
    // keeps the fraction of its period in progress.
    void retuneTimerB(Voice& v, uint64_t c) noexcept {
        const double hz = v.timerB && v.gen == Generator::SyncBuzzer ? timerActualHz(v) : 0;
        const double period = hz > 0 ? std::max(8.0, clock().hz() / (hz * std::exp2((v.centsB + v.cmdCentsB) / 1200))) : 0;
        if (period <= 0) {
            v.freePeriodB = 0;
            v.nextIrqB = kNever;
            return;
        }
        if (v.freePeriodB > 0) v.freeNextB = double(c) + (v.freeNextB - double(c)) / v.freePeriodB * period;
        else v.freeNextB = double(c) + period;
        v.freePeriodB = period;
        v.nextIrqB = std::max(c, ceilCycles(v.freeNextB));
    }
    // Its interrupt: the envelope restarted with its shape.
    void timerBEvent(Voice& v, uint64_t c) noexcept {
        v.shape = v.shapeB;
        v.restart = true;
        v.freeNextB += v.freePeriodB;
        v.nextIrqB = std::max(c + 1, ceilCycles(v.freeNextB));
    }
    // New timerHz during the note (slide, vibrato, bend). Mfp: written only if the quantised setting changes, the
    // timer keeping its count (MfpTimer::write). Free: the fraction of the period in progress is kept.
    void retuneTimer(Voice& v, uint64_t c) noexcept {
        if (!v.timerOn) return;
        if (v.timerMode == TimerMode::Mfp) {
            const MfpSetting s = mfpQuantize(v.timerHz);
            if (s == v.mfpSet) return;
            const uint64_t before = v.mfp.nextFire();
            v.mfpSet = s;
            v.mfp.write(mfpFloor(c), s);
            if (!v.mfp.running()) v.nextIrq = kNever;
            else if (v.mfp.nextFire() != before || v.nextIrq == kNever) v.nextIrq = std::max(c, mfpMap.toMaster(v.mfp.nextFire()) + jitter.next());
        } else {
            const double period = v.timerHz > 0 ? std::max(8.0, clock().hz() / v.timerHz) : 0;
            if (period <= 0) {
                v.freePeriod = 0;
                v.nextIrq = kNever;
            } else {
                if (v.freePeriod > 0) v.freeNext = double(c) + (v.freeNext - double(c)) / v.freePeriod * period;
                else v.freeNext = double(c) + period;
                v.freePeriod = period;
                v.nextIrq = std::max(c, ceilCycles(v.freeNext));
            }
        }
        retuneTimerB(v, c);  // the Sync Buzzer's Timer B follows Timer A's new rate
    }
    // Rate of the running timer: that of the MFP setting, or clock / period in Free mode; 0 when it is off.
    double timerActualHz(const Voice& v) const noexcept {
        if (!v.timerOn) return 0;
        if (v.timerMode == TimerMode::Mfp) return v.mfpSet.hz();
        return v.freePeriod > 0 ? clock().hz() / v.freePeriod : 0;
    }

    // -------------------------------------------------------------------------------------------- Fade
    // Fade of len steps (1 to 64) of 1 / rate s (1 / 48 000 s but for a CUT with Fade); the voice stops at the last
    // one.
    void startFade(Voice& v, int len, uint64_t c, uint64_t rate = kFadeRate) noexcept {
        v.fadeLen = std::clamp(len, 1, 64);
        v.faded = true;
        v.fadeStep = 0;
        v.fadeAmt = 1;
        v.fadeStart = c;
        v.fadeRate = rate;
        v.nextFade = c + periodCycles(1, rate);
    }
    // Release of a Chipdrum hit: its instrument's REL in ms, 0 for a one-shot and for the other generators.
    double drumRelMs(const Voice& v) const noexcept {
        return v.gen == Generator::Chipdrum && v.slot < kDrumSlots ? kitParams.inst[v.slot].rel : 0.0;
    }
    // The hit let go fades out in its 64 steps over REL ms.
    void drumRelease(Voice& v, uint64_t c) noexcept {
        if (v.fading()) return;
        const double ms = drumRelMs(v);
        startFade(v, 64, c, uint64_t(std::max(1.0, std::round(64000.0 / std::max(ms, 1.0)))));
    }
    // Choke: a Closed Hat hit lets the Open Hats still ringing on its own track go (review: not
    // those of the other tracks, nor of the other chips in Multi-PSG).
    void chokeOpenHats(const Voice& by, uint64_t c) noexcept {
        if (!kitParams.choke || by.gen != Generator::Chipdrum || by.slot != uint8_t(DrumSlot::ClosedHat)) return;
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = voices[size_t(i)];
            if (&v == &by || !v.on || v.fading() || v.gen != Generator::Chipdrum || v.slot != uint8_t(DrumSlot::OpenHat) ||
                v.track != by.track)
                continue;
            if (drumRelMs(v) > 0) drumRelease(v, c);
            else startFade(v, 32, c);
            touch(i, c);
        }
    }
    // Release of the note: the release stage of its ADSR, otherwise a fade of fadeLen steps.
    void relVoice(Voice& v, int fadeLen, uint64_t c) noexcept {
        echoRelease(v);
        if (v.gen == Generator::Dma && !v.pcmLoop) return;  // a DMA sample without loop plays to the end
        if (drumRelMs(v) > 0) {  // a Chipdrum hit with a release
            drumRelease(v, c);
            return;
        }
        // The release part of the table: from its first step, once.
        const bool relPart = !v.ornRel && v.ornRelAt && v.vblOn && !v.frames && !isDrum(v.gen) && ornActive(v) &&
                             !v.fading();
        if (relPart) {
            v.ornRel = true;
            v.ornPos = v.ornRelAt;
            v.ornFrm = 0;
        }
        if (v.adsrOn && v.rel > 0) {
            if (v.stage != 4) {
                v.pos16Rel = relPos16 >= 0 && v.pos16Base >= 0 ? relPos16 : -1;
                if (!studio()) v.relLevel = authenticNow(v, c);
                enterStage(v, 4, adsrAt(v, c), c);
            }
        } else if (!v.fading()) {
            if (relPart) {
                // Without an ADSR release, the voice fades once the release part has played (vblEvent).
                v.stage = 4;
                v.stageEnd = kNever;
                v.ornRelFade = fadeLen;
            } else if (!v.ornRelFade) {
                startFade(v, fadeLen, c);
            }
        }
    }
    // Hard cut (hard killTag, allOff, manOff): the ADSR freezes, fade of len steps.
    void hardFade(Voice& v, int len, uint64_t c, uint64_t rate = kFadeRate) noexcept {
        echoRelease(v);
        enterStage(v, 0, adsrAt(v, c), c);
        startFade(v, len, c, rate);
    }
    // A CUT fades out: Fade on, in 16 to 64 channels, in cutFadeMs (5 ms by default).
    bool softCut() const noexcept { return global.cutFade && studio(); }
    // Rate of its 64 steps to silence: 64 steps in cutFadeMs.
    uint64_t cutFadeRate() const noexcept {
        return 64000 / uint64_t(std::clamp<int>(global.cutFadeMs, 1, kCutFadeMsMax));
    }

    // -------------------------------------------------------------------------------------------- Setup
    // 3-channel: the 4-bit volume whose level is the nearest, in decibels, to that of `vol` × `level`. A
    // track level or a velocity thus lowers the chip as much as the audio gain lowers a voice in 32-channel mode,
    // where the prototype scaled the 4-bit index (a logarithmic DAC: 10 dB quieter at the default settings).
    int attenuated(int vol, double level) const noexcept {
        vol = std::clamp(vol, 0, 15);
        if (level >= 1) return vol;
        if (level <= 0 || vol == 0) return 0;
        const double want = std::log(tab1[size_t(2 * vol + 1)] * level);
        int best = 0;  // volume 0 is silent: never the nearest to a level above 0
        double err = HUGE_VAL;
        for (int k = 1; k <= vol; ++k)
            if (const double e = std::fabs(std::log(tab1[size_t(2 * k + 1)]) - want); e < err) {
                err = e;
                best = k;
            }
        return best;
    }
    // A note played live that still sounds (not released, not fading) on voice v, which a sequencer, chord or echo
    // note is about to take (Indus, 25/10/2026 19:41): a key held, or held by Latch, before Play sits on the
    // voice of a track that the sequencer reserves once it plays. In 16 to 64 channels the note moves to a free voice
    // of the pool and goes on sounding, as a note played during playback would; otherwise (3-channel modes, pool full)
    // it is cut, and manualCut counts it so that the interface lets its key go.
    void displaceManual(Voice& v, uint64_t c) noexcept {
        if (!v.on || v.tag != VoiceTag::Manual || v.fading() || v.stage == 4) return;
        const int from = int(&v - voices.data());
        if (studio())
            for (int i = kLaneVoices + kChordVoices; i < kVoices; ++i) {
                if (voices[size_t(i)].on) continue;
                voices[size_t(i)] = v;
                vch[size_t(i)] = vch[size_t(from)];
                v.echoId = 0;  // its echo follows the note to its new voice
                // The buses hold the moved note's share, now the new voice's: the voice taken starts from nothing, or
                // its next update would take that share off a second time (a DC offset; as the chord tails).
                v.cL = v.cR = v.sL = v.sR = v.cM = v.sM = v.cMeter = v.cMeterD = v.cF = 0;
                touch(i, c);
                return;
            }
        if (v.note >= 0 && v.note < 128) ++manualCut[size_t(v.note)];
    }
    // gen ≥ 0: generator imposed by the FX row of the step; drumTr: transposition of the drums of the step;
    // note: fraction of a semitone possible (track arpeggio on a slid base); patch: sound of an instrument
    // (INS row) instead of that of the track.
    void setupVoice(Voice& v, double note, int vol, VoiceTag tag, int track, double level, uint64_t c, int gen = -1,
                    double drumTr = 1, const TrackPatch* patch = nullptr) noexcept {
        const TrackPatch& src = patch ? *patch : tracks[size_t(std::clamp(track, 0, kTracks - 1))].patch;
        const bool m3 = !studio();
        if (tag != VoiceTag::Manual) displaceManual(v, c);
        echoRelease(v);  // the note that the voice played ends here
        const int vol0 = vol;
        // Subtracted volume: the steps of its step's VOL (the lane's), its note's for a repeat of the echo;
        // the level then lowers the sound's volume without VOL, which those steps take off frame after frame.
        const uint8_t sub = !m3                     ? 0
                            : tag == VoiceTag::Echo  ? echoSub
                            : previewSub >= 0        ? uint8_t(previewSub)
                            : seqVoice(tag, track)   ? lanes[size_t(track)].volSub
                                                     : 0;
        if (m3 && level < 1) vol = attenuated(vol, subLevel(level, sub));
        v.on = true;
        v.note = int(std::floor(note));
        v.fine = note - std::floor(note);
        v.slcOv = 0;
        v.tag = tag;
        v.track = track;
        // The pitch table of the bank: the one of the track's Mxx for what the sequencer plays, the one of
        // its note for a repeat of the echo, the one listened to for a note played (listenTab); from its first step.
        v.bankTab = tag == VoiceTag::Echo ? echoTab
                    : seqVoice(tag, track) ? (seq.on ? lanes[size_t(track)].modTab : 0)
                                           : listenTab[size_t(track)];
        v.bankPos = v.bankFrm = v.bankPrevPos = v.bankPrevFrm = 0;
        v.panHeld = std::numeric_limits<double>::quiet_NaN();
        v.age = stamp++;
        if (!m3 && hasBus(track)) {  // the filter of the track starts again
            TapMod& tm = tapMod[size_t(track)];
            tm.stage = 1;
            tm.note = note;
            tm.voice = int(&v - voices.data());
        }
        // CMD row of the track: the slides start again from the note's own values; the fine tune, the
        // envelope shape and the DMA offset of the track's commands apply from the attack.
        const LaneState* lane = seqVoice(tag, track) ? &lanes[size_t(track)] : nullptr;
        v.slVol = v.slEnv = v.slNoise = 0;
        v.slEnvK = 1;
        v.envRowK = 1;
        v.envRowD = 0;
        v.tmrRow = 0;
        v.sdpRow = 0;
        v.bfmRow = 0;
        v.cmdFine = lane ? lane->fine : 0;
        v.chipVibStart = lane ? lane->vibStart : 0;  // Vxx
        v.cmdSdp = lane ? lane->sidDepth : 0;      // sxx: SID depth offset of the track
        v.cmdCentsB = lane ? lane->centsB : 0;     // dxx: Timer B detune of the track, cents
        // An MPE note starts with the bend, pressure and slide of its channel.
        v.mpeCh = tag == VoiceTag::Manual ? uint8_t(mpeNoteCh) : 0;
        v.mpeBend = v.mpeCh ? mpe[v.mpeCh].bend : 0;
        v.press = v.mpeCh ? mpe[v.mpeCh].press : 0;
        v.slide = v.mpeCh ? mpe[v.mpeCh].slide : 0.5;
        v.exprEnvK = 1;  // set by the frames of an expressive voice
        v.fadeLen = v.fadeStep = 0;
        v.fadeAmt = 1;
        v.nextFade = kNever;
        v.accent = m3 ? 1 : level;
        v.digiLevel = m3 ? level : 1;
        if (v.digiLevel < 1)
            for (int k = 0; k < 16; ++k) v.digiMap[size_t(k)] = uint8_t(attenuated(k, v.digiLevel));
        v.toneOn = src.toneOn;
        v.noiseOn = src.noiseOn;
        v.noisePeriod = uint8_t(std::clamp<int>(src.noisePeriod, 0, 31));
        v.envVolume = src.envelopeVolume;
        v.volBase = v.vol4 = uint8_t(std::clamp(vol, 0, 15));
        v.volSub = sub;
        v.vol4 = uint8_t(std::max(0, int(v.vol4) - int(v.volSub)));
        v.frameVs = 1;
        v.frameAuthLevel = 0;
        v.envPeriod = src.envPeriod;
        v.shape = uint8_t(src.envShape & 15);
        v.gen = gen >= 0 ? Generator(gen) : src.generator;
        // DMA sound: STE machine only; in 3-channel mode, the DMA tracks only play it, the others never.
        if (m3 && dmaTrack(track)) v.gen = Generator::Dma;
        else if (v.gen == Generator::Dma && (m3 || !global.ste)) {
            const Generator own = tracks[size_t(std::clamp(track, 0, kTracks - 1))].patch.generator;
            v.gen = own == Generator::Dma ? Generator::Chip : own;
        }
        if (v.gen == Generator::Dma) {
            v.accent = level;  // audio gain in both modes (no 4-bit volume)
            v.digiLevel = 1;
            v.toneOn = v.noiseOn = v.envVolume = false;
        }
        // Generator settings, vibrato, table (ornament), LFO and instrument sequences of the sound.
        v.sidMin = uint8_t(std::min<int>(src.sidMinVolume, 15));
        v.sidRatio = src.sidRatio > 0 ? src.sidRatio : 1;
        v.ownHz = ownTimerHz(src.timerHz);
        v.vibCents = src.vibratoOn ? src.vibratoCents : 0;
        v.vibHz = src.vibratoHz > 0 ? src.vibratoHz : 6;
        v.vibDelaySec = double(std::min<int>(src.vibDelayMs, kVibDelayMsMax)) / 1000;
        v.sweepSemis = std::clamp<int>(src.sweepSemis, -kSweepSemisMax, kSweepSemisMax);
        v.sweepSec = double(std::clamp<int>(src.sweepMs, 1, kSweepMsMax)) / 1000;
        // Noise of the attack: the DMA sound has no mixer.
        v.atkNoise = uint8_t(v.gen == Generator::Dma ? 0 : std::min<int>(src.attackNoise, kAttackNoiseMax));
        v.atkNoiseOn = v.atkNoise > 0;
        loadTable(v, src);
        v.vibPhase = 0;
        v.ornPrevPos = v.ornPrevFrm = 0;
        v.ornRowPrevPos = v.ornRowPrevFrm = {};
        v.vibPrev = 0;
        startLfo(v, src, c);
        v.linked = 0;
        v.tpEff = 0;
        v.sidHigh = true;
        v.wavePos = 0;
        v.dpos = 0;
        loadSequences(v, src);
        if (lane && lane->shape) v.trackShape = v.shape = lane->shape;  // Exx
        primeBuzz(v);
        // Analog: a uniform draw within ±analogCents (53 random bits), in semitones.
        v.analog = src.analogCents > 0 ? (double(rng.next() >> 11) * 0x1.0p-53 * 2 - 1) * std::min(src.analogCents, double(kAnalogMaxCents)) / 100 : 0;
        // The sound of the note, which the GEN, MIX and NP rows replace step by step (rowsAt).
        v.baseGen = v.gen;
        v.baseTone = v.toneOn;
        v.baseNoise = v.noiseOn;
        v.baseEnv = v.envVolume;
        v.baseNoisePeriod = v.noisePeriod;
        v.baseEnvPeriod = v.envPeriod;
        v.genOv = v.mixOv = v.npOv = v.chainNext = false;
        v.envEff = 0;
        if (v.gen == Generator::SyncBuzzer) {  // pure buzzer: envelope alone
            v.envVolume = true;
            v.toneOn = v.noiseOn = false;
            // The EP set is played, above 3200 too: the prototype's "EP > 100 → 1" (× 32) is gone, picking Sync Buzzer
            // in the editor setting EP to 32 instead (Indus, 11/11/2026 03:46).
        }
        // Slot: the grid row for the sequencer hits, chord voices included; a Digidrum plays the sample chosen
        // for its row or pad.
        const bool seqHit = tag == VoiceTag::Sequencer || tag == VoiceTag::Chord;
        const int row = (v.note % 12 + 12) % 12 % 8;  // pitch class of the note, folded onto the eight slots
        const int pad = padSlot >= 0                              ? padSlot
                        : v.gen == Generator::Digidrum && !seqHit ? (src.digidrumSlot & 7)
                                                                  : row;
        v.slot = v.gen == Generator::Digidrum
                     ? uint8_t(std::min<int>(digiPadsOf(src, tag, track)[size_t(pad & 7)], kDigidrumSlotsMax - 1))
                     : uint8_t(pad);
        v.drumTr = drumTr;
        // Chipdrum: VBL frames written to the registers in 3-channel mode, a 4-bit sample in 32-channel mode; Digidrum:
        // the user sample of the slot.
        v.frames = nullptr;
        v.frameCount = v.framePos = 0;
        if (v.gen == Generator::Chipdrum && m3) {
            const auto fr = kit.frames(v.slot);
            v.frames = fr.data();
            v.frameCount = int(fr.size());
            v.envVolume = false;
        }
        v.sample = nullptr;
        v.sampleLen = 0;
        if (v.gen == Generator::Chipdrum && !m3) {
            const auto s = kit.sample(v.slot);
            v.sample = s.data();
            v.sampleLen = uint32_t(s.size());
        } else if (v.gen == Generator::Digidrum) {
            v.sample = user[v.slot].data();
            v.sampleLen = uint32_t(user[v.slot].size());
        }
        chokeOpenHats(v, c);  // a Closed Hat lets the Open Hat go
        // Digidrum: the part from Start to End, its sustain loop replaying it while the note is held.
        v.looping = false;
        if (v.gen == Generator::Digidrum) {
            const DigidrumSlot& ds = digiSlots[v.slot];
            const SampleSpan part = sampleSpan(ds.start, ds.end, v.sampleLen);
            v.sampleLen = part.end;
            v.dpos = part.start;
            v.looping = ds.loop && part.size() > 0;
            const SampleSpan lp = loopSpan(part, ds.loopStart, ds.loopEnd);  // the slot's own loop
            v.loopStart = lp.start;
            v.loopEnd = lp.end;
        }
        // DMA voice: sample of the track or of the instrument (-1: the one of the rank of the track), first
        // frame at the step of the attack: its part from Start to End, the Oxx offset counted from Start.
        v.pcm = nullptr;
        v.pcmFrames = 0;
        if (v.gen == Generator::Dma) {
            const int k = src.dmaSlot >= 0 ? std::min<int>(src.dmaSlot, kDmaSlotsMax - 1) : dmaAutoSlot(track);
            const DmaSlot& d = dmaBank.slot(k);
            v.slot = uint8_t(k);
            v.pcm = dmaBank.data(k);
            const SampleSpan part = dmaBank.part(k);
            v.pcmFrames = part.end;
            v.pcmStereo = d.stereo;
            v.pcmLoop = d.loop;
            // At A4 = 440 Hz: the Tuning A4 moves the sample too; Fine plays it higher at its root.
            v.pcmRootHz = noteHz(double(d.root)) * std::pow(2.0, -d.cents / 1200);
            v.pcmPeriod = dmaTickHz() / kDmaRateHz[d.rate];  // internal steps per frame of the stream
            v.pcmNext = double(c) / 8.0;
            v.pcmStart = part.start + (lane ? lane->offset : 0);  // Start, then Oxx
            v.pcmPos = double(v.pcmStart);
            // A loop of its own: Loop start to Loop end inside the part; otherwise from the start read to End.
            const SampleSpan lp = d.loopStart || d.loopEnd ? loopSpan(part, d.loopStart, d.loopEnd)
                                                           : SampleSpan{v.pcmStart, part.end};
            v.pcmLoopFrom = lp.start;
            v.pcmLoopTo = lp.end;
            v.pcmL = v.pcmR = 0;
            v.pcmGain = 1;
            v.dmaSerial = ++dmaSerials;
        }
        // ADSR (0/0/100/0: transparent). A drum hit plays to its end with its own shape (kit instrument or sample):
        // the ADSR of the track does not apply to it, in any mode (the interface greys it out).
        const double hz = clock().hz();  // durations converted from ms to master cycles
        v.atk = std::max(0.0, src.attackMs) / 1000 * hz;
        v.dcy = std::max(0.0, src.decayMs) / 1000 * hz;
        v.sus = std::clamp(src.sustainPct, 0.0, 100.0) / 100;
        v.rel = std::max(0.0, src.releaseMs) / 1000 * hz;
        v.adsrOn = !isDrum(v.gen) && (v.atk > 0 || v.dcy > 0 || v.sus < 1 || v.rel > 0);
        v.adsrChip = (m3 && v.gen != Generator::Dma) || src.adsrChip;  // DMA has no 4-bit volume
        if (v.adsrOn) enterStage(v, 1, v.atk > 0 ? 0 : 1, c);
        else {
            v.stage = 1;
            v.aRef = 1;
            v.aSlope = 0;
            v.aT = c;
            v.stageEnd = kNever;
        }
        // Envelope restarted, tone at the start of a high half-period.
        v.restart = true;
        v.toneRestart = true;
        // Sub-oscillator: 16 to 64 channels, for the generators that play the square of the tone.
        const bool square = v.gen == Generator::Chip || v.gen == Generator::Sid || v.gen == Generator::Fm;
        v.subOct = !m3 && square ? uint8_t(std::min<int>(src.subOct, kSubOctMax)) : 0;
        v.subVol = uint8_t(std::min<int>(src.subVolume, 15));
        if (!m3) vch[size_t(&v - voices.data())].setSub(v.subOct);
        const double f = applyPitch(v);
        v.fCur = v.fTarget = v.f0 = f;
        tuneEnv(v, f);
        v.glide = v.glideN = 0;
        v.nextGlide = kNever;
        v.glidePhase = 0;
        // VBL frames: at the attack, then every clock / VBL cycles.
        // The envelope driven by the pitch (matrix) also follows a slide: VBL frames.
        const bool modulated = ornActive(v) || bankTable(v) || (v.adsrOn && v.adsrChip) || v.vibCents > 0 ||
                               buzzerFollows(v) || lfoActive(v) || laneSliding(v) || expressive(v) ||
                               v.sweepSemis != 0 || v.atkNoise > 0 ||  // articulation
                               v.chipVib.active();                      // chip vibrato
        v.wasMod = false;
        v.vblOn = v.frames != nullptr || (modulated && !isDrum(v.gen));
        v.vblMilli = vblMilli();
        v.vblStart = c;
        v.vblIndex = 0;
        v.nextVbl = v.vblOn ? c : kNever;
        v.tick0 = tickNow(c);
        chipVibFree(v);
        v.pos16Base = v.pos16Rel = -1;  // the sequencer sets it for the attack of a step
        startTimer(v, c);
        // Digidrum without a sample: silence (the prototype cuts the voice).
        if (v.gen == Generator::Digidrum && v.sampleLen == 0) v.on = false;
        if (v.gen == Generator::Dma && v.pcmStart >= v.pcmFrames) v.on = false;  // empty slot, or offset past End
        // The 68000's mix played by the YM: its voices A, B, C play the mix alone, chip 1's tracks
        // A, B, C and Digi stay silent.
        if (m3 && ymMixOn() && track >= 0 && role(track).chip == 0 && !role(track).dma()) v.on = false;
        // A note whose sound has its echo on schedules its repeats (the repeats themselves have none).
        v.echoId = 0;
        v.echoRep = 0;
        if (v.on && tag != VoiceTag::Echo && src.echo.on)
            echoAttack(v, src, patch, track, note, vol0, level, gen, drumTr, c);
    }

    // Exact duration of a slide step, in cycles.
    double glidePeriod(const Voice& v) const noexcept {
        return double(clock().num) * 1000.0 / (double(clock().den) * std::max<uint32_t>(1, v.glideMilli));
    }
    // Interruption of a slide in progress: the fraction of a step begun is kept for the next one.
    // A step of the slide due within the host sample is played before it stops: which of the two comes first would
    // otherwise hang on how the cycles of that sample fall (the replay routine plays the slide's step first).
    bool glideDueNow(const Voice& v, uint64_t c) const noexcept {
        return v.glide > 0 && v.nextGlide != kNever && v.nextGlide >= c && v.nextGlide <= c + 8 * tickAtSample(1);
    }
    // Ends a Mono legato glide at cycle c (a step due now is played first), keeping in glidePhase how far into its
    // current step it was, so that a slide taking over starts from there.
    void stopGlide(Voice& v, uint64_t c) noexcept {
        if (glideDueNow(v, c)) glideStep(v, c);
        if (v.glide > 0 && v.nextGlide != kNever) {
            const uint64_t last = v.glideStart + periodCyclesMilli(v.glideIndex, v.glideMilli);
            v.glidePhase = c > last ? std::min(1.0, double(c - last) / glidePeriod(v)) : 0.0;
        }
        v.glide = 0;
        v.nextGlide = kNever;
    }

    // New pitch without a new attack (arpeggio during a release, Land, Hold): the slide stops; hard sync restarts the
    // square and the timer.
    void retune(Voice& v, double note, uint64_t c) noexcept {
        v.note = int(std::floor(note));
        v.fine = note - std::floor(note);
        const double f = applyPitch(v);
        v.fCur = v.fTarget = f;
        tuneEnv(v, f);
        stopGlide(v, c);
        v.tpEff = 0;
        if (v.hardSync) syncRestart(v, c);
        else retuneTimer(v, c);
    }

    // Pitch bend changed by `semis` semitones on a sounding voice. The start, the course and the target of a slide in
    // progress are bent alike, so the voice keeps its place in the slide (the prototype jumped to the bent target note
    // until the next slide step); the target pitch that the sequence frames read is bent too.
    void bendVoice(Voice& v, double semis, uint64_t c) noexcept {
        const double k = std::pow(2.0, semis / 12);
        v.f0 *= k;
        v.fCur *= k;
        v.fTarget *= k;
        if (v.glide > 0) {
            v.tp = squareTp(v, slideHz(v, PitchTarget::Square));
            if (pitchedTimer(v)) v.timerHz = pitchedTimerHz(v, slideHz(v, PitchTarget::Timer));
            else if (v.gen == Generator::Dma) v.pcmStep = slideHz(v, PitchTarget::Timer) / v.pcmRootHz;
            tuneEnv(v, v.fTarget);
        } else {
            tuneEnv(v, applyPitch(v));
        }
        retuneTimer(v, c);
    }

    // As below, with a fresh seed drawn from the engine's generator.
    void slideTo(Voice& v, int note, double stepSamples, uint64_t c) noexcept {
        slideTo(v, note, stepSamples, c, uint32_t(rng.next() >> 32));
    }
    // Slide to note in stepSamples host samples, curve of the CRV row (slcOv), draw seed (Random walk).
    void slideTo(Voice& v, int note, double stepSamples, uint64_t c, uint32_t seed) noexcept {
        stopGlide(v, c);
        const double f = noteHz(double(note) + bendOf(v) + v.detune + v.analog, a4());
        v.note = note;
        v.fine = 0;
        // Slide steps at 16 × VBL in 32-channel mode, at the VBL rate in 3-channel mode; upd: their number.
        const uint32_t vbl = vblMilli();
        v.glideMilli = studio() ? vbl * 16 : vbl;
        const double upd = std::max(1.0, jsRound(stepSamples * (double(v.glideMilli) / 1000.0) / hostRate()));
        v.f0 = v.fCur;
        v.fTarget = f;
        tuneEnv(v, f);
        v.glideN = v.glide = uint32_t(upd);
        v.curve = SlideCurve(std::min<int>(v.slcOv, kSlideCurves - 1));
        v.seed = seed;
        // The first step comes earlier if the previous slide of the voice had begun its own.
        const uint64_t carried = uint64_t(std::llround(v.glidePhase * glidePeriod(v)));
        v.glidePhase = 0;
        v.glideStart = c - std::min(c, carried);
        v.glideIndex = 0;
        v.nextGlide = std::max(c, v.glideStart + periodCyclesMilli(1, v.glideMilli));
        // The slide starts from the current pitch (the prototype keeps the period of the target note until the
        // first slide step).
        v.tp = squareTp(v, slideHz(v, PitchTarget::Square));
    }

    // ----------------------------------------------------------------------------------- Internal events
    // One slide step: position t on the curve, pitch interpolated in ratio from f0 to fTarget (linearly if one of them
    // is not positive), quantised for Chromatic and Scale-locked; the last step lands on the target, except with the
    // Custom curve, whose last point may lie elsewhere.
    void glideStep(Voice& v, uint64_t c) noexcept {
        --v.glide;
        ++v.glideIndex;
        const double t = v.glideN ? 1.0 - double(v.glide) / double(v.glideN) : 1.0;
        const double sh = slideShape(t, v.curve, v.seed, global.slideTable);
        if (v.curve == SlideCurve::Period && v.f0 > 0 && v.fTarget > 0)  // linear in the period, 1 / f
            v.fCur = 1.0 / ((1 - sh) / v.f0 + sh / v.fTarget);
        else
            v.fCur = (v.f0 > 0 && v.fTarget > 0) ? v.f0 * std::pow(v.fTarget / v.f0, sh) : v.f0 + (v.fTarget - v.f0) * sh;
        v.fCur = slideQuantize(v.fCur, v.curve, global.scaleMask, global.scaleRoot, a4());
        if (v.glide == 0 && v.curve != SlideCurve::Custom) v.fCur = v.fTarget;
        v.tp = squareTp(v, slideHz(v, PitchTarget::Square));
        if (pitchedTimer(v)) v.timerHz = pitchedTimerHz(v, slideHz(v, PitchTarget::Timer));
        else if (v.gen == Generator::Dma) v.pcmStep = slideHz(v, PitchTarget::Timer) / v.pcmRootHz;
        retuneTimer(v, c);
        v.nextGlide = v.glide > 0 ? v.glideStart + periodCyclesMilli(v.glideIndex + 1, v.glideMilli) : kNever;
        if (v.glide == 0) v.glidePhase = 0;
    }

    // One VBL frame of the voice (replay tick). A register drum plays its next frame. Otherwise, the modulation of the
    // frame: chained instrument, step of the table (pitch, noise, volume, sequence rows), Chip ADSR, LFO and vibrato,
    // then the period, timer and envelope period that result (matrixPitch when the pitch is modulated and the
    // matrix is not the default one or a PER or FIX step plays).
    // A voice without modulation receives its VBL frames from now on (a vibrato starts at phase 0): the wheel, and the
    // MIDI expression. Drums have none.
    void startFrames(Voice& v, uint64_t c) const noexcept {
        if (v.vblOn || v.frames || isDrum(v.gen) || v.track < 0) return;
        v.vblOn = true;
        v.vblMilli = vblMilli();
        v.vblStart = c;
        v.vblIndex = 0;
        v.nextVbl = c;
        v.tick0 = tickNow(c);
        v.pos16Base = v.pos16Rel = -1;
    }
    // A chip vibrato on Free run: the step of the cycle the voice's frame 0 plays, from the track's origin. A
    // note played on the keyboard has no track: the cycle from the Play (its first step when nothing plays).
    void chipVibFree(Voice& v) const noexcept {
        if (!v.chipVib.free || v.chipVib.length == 0) return;
        const int64_t origin = seqVoice(v.tag, v.track) ? lanes[size_t(v.track)].vibOrigin : 0;
        const int64_t n = v.chipVib.length, r = (int64_t(v.tick0) - origin) % n;
        v.chipVibStart = uint8_t(r < 0 ? r + n : r);
    }
    // A frame moved by the MIDI expression. Volume: the wheel and the pressure raise the 4-bit volume towards
    // 15; the MPE slide and the bend (its whole Bend range) raise it towards 15 above the middle and lower it towards 0
    // below; the gain of a DMA voice alike, without 4-bit steps. Envelope: the factor of the envelope period.
    void express(Voice& v) const noexcept {
        if (isDrum(v.gen)) return;
        v.exprEnvK = exprEnvFactor(v);
        const double p = expressOf(v, ExpressTarget::Volume);
        const double b = global.bendRange > 0 ? bendFor(v, BendTarget::Volume) / global.bendRange : 0.0;
        const double s = std::clamp(slideOf(v, SlideTarget::Volume) + b, -1.0, 1.0);
        if (p <= 0 && s == 0) return;
        double vol = v.vol4, gain = v.pcmGain;
        vol += (15 - vol) * p;
        gain += (1 - gain) * p;
        if (s > 0) {
            vol += (15 - vol) * s;
            gain += (1 - gain) * s;
        } else {
            vol *= 1 + s;
            gain *= 1 + s;
        }
        v.vol4 = uint8_t(std::clamp(jsRound(vol), 0.0, 15.0));
        v.pcmGain = std::clamp(gain, 0.0, 1.0);
    }

    // One replay tick (VBL frame) of a voice at cycle c: schedules the next one, then advances what runs frame by
    // frame (register drum frames, Modulation table, LFOs, ADSR in Chip mode, slides of the commands...).
    void vblEvent(Voice& v, uint64_t c) noexcept {
        // A frame put off to its tick reads the ADSR at its own cycle, or where the tick's step set its stage.
        const uint64_t cAdsr = c == v.vblWait && v.vblNominal < c ? std::clamp(v.aT, v.vblNominal, c) : c;
        ++v.vblIndex;
        v.nextVbl = v.vblStart + periodCyclesMilli(v.vblIndex, v.vblMilli);
        // STYMREPL plays a voice's frame k on tick k from its step's, after the steps of that tick: a frame
        // that would fall in the sample before the sequencer's tick waits for it, so that it reads the step's
        // commands (Axx, Dxx...). Only on a step's tick, at the sequencer's own rate.
        if (!studio() && v.pos16Base >= 0 && !(v.pos16Base & 0xffff) && tickAnchorT >= 0 && v.vblMilli == vblMilli()) {
            const double inc = vblHzD() / double(std::max<uint32_t>(1, hostRate()));
            const int64_t k = (v.pos16Base >> 16) + int64_t(v.vblIndex) - tickAnchorT;
            const int64_t at = int64_t(tickAnchorS) + int64_t(std::ceil((double(k) - tickAnchorPh - 1e-9) / inc));
            // Within a sample of the frame only: after a Locate, a Stop and Play, a Pause or a restart the anchor is
            // another clock's, and a voice still sounding must not wait for a tick that will not come (review
            // 27/11/2026).
            const uint64_t t = at >= 0 ? chips[0].cycleAtSample(uint64_t(at)) : 0;
            // A sample's length, the next one's at the first sample (review 27/11/2026 11:49, Q1).
            const uint64_t sampleC = at > 0    ? t - chips[0].cycleAtSample(uint64_t(at - 1))
                                     : at == 0 ? chips[0].cycleAtSample(1) - t
                                               : 0;
            if (t > v.nextVbl && t - v.nextVbl <= sampleC) {
                v.vblNominal = v.nextVbl;
                v.nextVbl = v.vblWait = t;
            }
        }
        if (v.frames) {  // register drum (3-channel)
            if (v.framePos >= v.frameCount) {
                v.on = false;
                return;
            }
            const ChipDrumFrame& fr = v.frames[v.framePos++];
            v.toneOn = fr.tone;
            v.noiseOn = fr.noise;
            v.noisePeriod = fr.noisePeriod ? fr.noisePeriod : 1;
            // Level and velocity of the hit lower the frame's 4-bit volume like any 3-channel note.
            v.vol4 = v.volBase = v.digiLevel < 1 ? v.digiMap[size_t(fr.volume & 15)] : fr.volume;
            v.frameVs = 1;
            v.frameAuthLevel = 0;
            if (fr.tonePeriod)
                v.tp = v.drumTr != 1 ? uint16_t(std::clamp(jsRound(fr.tonePeriod / v.drumTr), 1.0, 4095.0)) : fr.tonePeriod;
            return;
        }
        if (v.chainNext) {
            v.chainNext = false;
            relink(v, c);
        }
        if (v.vblIndex > 1) slideFrame(v, c);  // not at the attack's frame, as the slides of trackers (tick 0)
        // State before this frame, which an arpeggio note attacked at the same cycle takes over (grabMod).
        v.ornPrevPos = v.ornPos;
        v.ornPrevFrm = v.ornFrm;
        v.ornRowPrevPos = v.ornRowPos;
        v.ornRowPrevFrm = v.ornRowFrm;
        v.vibPrev = v.vibPhase;
        for (Voice::Lfo& l : v.lfo) {
            l.prev = l.phase;
            l.randPrev = l.rand;
        }
        const bool wantOrn = ornActive(v), wantVol = wantOrn;
        const PitchTable* const bank = bankTable(v);  // the pitch table of the bank
        v.bankPrevPos = v.bankPos;
        v.bankPrevFrm = v.bankFrm;
        const bool chipEnv = v.adsrOn && v.adsrChip;
        // Articulation, from the time of this frame since the attack's: the noise of the first ticks, the
        // sweep's distance left (straight line in semitones), the vibrato's delay.
        const double since = double(v.vblIndex - 1) / v.vblHz();
        if (v.atkNoise) v.atkNoiseOn = v.vblIndex <= v.atkNoise;
        const double sweep = v.sweepSemis != 0 && since < v.sweepSec ? v.sweepSemis * (1 - since / v.sweepSec) : 0.0;
        double semis = 0;
        int delta = 0;  // PER row
        bool fix = false;
        const int op = std::min(v.ornPos, int(v.ornLen) - 1);
        // ENV row: the envelope period of the step, n semitones higher (shorter) than the sound's.
        const int envSemis = wantOrn ? v.rows.env[size_t(op)] : 0;
        v.envRowK = envSemis ? std::pow(2.0, -envSemis / 12.0) : 1.0;
        v.envRowD = wantOrn ? v.rows.envPer[size_t(op)] : 0;  // EPR
        v.tmrRow = wantOrn ? v.rows.timer[size_t(op)] : 0;    // TMR
        v.sdpRow = wantOrn ? v.rows.sidDepth[size_t(op)] : 0; // SDP
        v.bfmRow = wantOrn ? v.rows.buzzFm[size_t(op)] : 0;   // BFM
        if (wantOrn) {
            semis = v.ornPitch[size_t(op)];
            v.ornNoiseOn = v.ornNoise[size_t(rowStep(v, 0, op))] != 0;
            if (v.rowsOn || v.genOv || v.mixOv || v.npOv) {
                rowsAt(v, op, c);
                delta = v.rows.period[size_t(op)];
                fix = v.rows.fix[size_t(op)] != 0;
            }
        }
        if (bank) {  // its ARP, PER and FIX in place of the sound's, at its own step
            const size_t bp = size_t(std::min<int>(v.bankPos, bank->length - 1));
            semis = bank->pitch[bp];
            delta = bank->period[bp];
            fix = bank->fix[bp] != 0;
            if (++v.bankFrm >= std::max<int>(bank->rate, 1)) {
                v.bankFrm = 0;
                if (++v.bankPos >= bank->length)
                    v.bankPos = bank->loop ? std::min<int>(bank->loopStart, bank->length - 1) : bank->length - 1;
            }
        }
        double vs = 1;  // volume factor of the frame: table volume / 15, times the Chip ADSR
        // The VOL row's step of this frame, read before the rows move on (non-regression review 27/11/2026, N1).
        const int volStep = wantVol ? std::min<int>(v.ornVol[size_t(rowStep(v, 1, op))], 15) : 15;
        if (wantVol) vs = double(volStep) / 15;
        // The release part played to its end, or the table switched off during it: the fade starts.
        if (v.ornRelFade && (!wantOrn || v.ornRelEnd)) {
            const int len = v.ornRelFade;
            v.ornRelFade = 0;
            startFade(v, len, c);
        }
        if (wantOrn || wantVol) {  // next step of the table every ornRate frames
            if (++v.ornFrm >= v.ornRate) {
                v.ornFrm = 0;
                // Held, the note plays up to the release part, looping from the loop point or holding its
                // last step; released, the release part to the end, held there, then the voice fades.
                const int end = !v.ornRel && v.ornRelAt ? v.ornRelAt : v.ornLen;
                if (++v.ornPos >= end) {
                    if (v.ornRel) {
                        v.ornPos = v.ornLen - 1;
                        v.ornRelEnd = true;  // its last step has just started: the fade comes at the next frame
                    } else {
                        v.chainNext = !v.ornLoop && v.link != 0 && !v.ornRelAt;  // end in Hold: chained instrument
                        v.ornPos = v.ornLoop ? v.ornLoopAt : end - 1;
                    }
                }
            }
            for (int r = 0; r < 2; ++r) {  // the NSE and VOL rows that run on their own
                if (!ownRow(v, r)) continue;
                const size_t u = size_t(r);
                const int rate = v.ornRowRate[u] ? v.ornRowRate[u] : v.ornRate;
                const int len = v.ornRowLen[u] ? v.ornRowLen[u] : v.ornLen;
                if (++v.ornRowFrm[u] >= rate) {
                    v.ornRowFrm[u] = 0;
                    if (++v.ornRowPos[u] >= len) v.ornRowPos[u] = v.ornLoop ? 0 : len - 1;
                }
            }
        }
        const double adsr = chipEnv ? adsrAt(v, cAdsr) : 1.0;
        vs *= adsr;
        v.frameVs = (wantVol || chipEnv) ? vs : 1.0;
        if (!(wantVol || chipEnv)) {
            v.vol4 = v.volBase;
            v.frameAuthLevel = 0;
        }
        else if (!studio()) {  // the replay routine's integers
            v.frameTab = uint8_t(volStep);
            v.frameAuthLevel = chipEnv ? (v.frameLevel = authenticAdsr(v, cAdsr, adsr)) : 32768u;
            v.vol4 = authenticVolume(v.volBase, volStep, v.frameAuthLevel);
        }
        else
            v.vol4 = uint8_t(std::clamp(jsRound(v.volBase * vs), 0.0, 15.0));
        v.vol4 = uint8_t(std::max(0, int(v.vol4) - int(v.volSub)));  // Subtracted volume, after the table
        v.pcmGain = (wantVol || chipEnv) ? std::clamp(vs, 0.0, 1.0) : 1.0;  // DMA voice: gain without 4-bit steps
        const double lfoSemis = lfoFrame(v);  // after the volume of the frame, which it moves
        if (v.slVol != 0) {                   // volume slide of the CMD row
            v.vol4 = uint8_t(std::clamp(jsRound(v.vol4 + v.slVol), 0.0, 15.0));
            v.pcmGain = std::clamp(v.pcmGain + v.slVol / 15, 0.0, 1.0);
        }
        express(v);  // wheel, pressure and MPE slide
        bool lfoPitch = false;
        for (int j = 0; j < kLfos; ++j) {
            const LfoTarget t = v.lfo[size_t(j)].set.target;
            lfoPitch |= lfoOn(v, j) && (t == LfoTarget::Pitch || t == LfoTarget::SidRatio);
        }
        // Vibrato of the track (unless a V00 of its lane holds it), plus that of the wheel, the pressure or the
        // MPE slide (from the middle up), up to the Wheel depth: the deepest plays (no effect on the drums).
        const double own = laneHolds(v, &LaneState::vibOff) || since < v.vibDelaySec ? 0.0 : v.vibCents;
        const double expr = std::max(expressOf(v, ExpressTarget::Vibrato), slideOf(v, SlideTarget::Vibrato));
        const double cents = own + std::max(0.0, expr) * global.expressCents;
        double vib = lfoSemis + sweep;  // the LFO's pitch and the sweep go with the vibrato
        if (cents > 0) {
            v.vibPhase = std::fmod(v.vibPhase + v.vibHz / v.vblHz(), 1.0);
            vib += std::sin(v.vibPhase * 6.283185307179586) * cents / 100;
        }
        // Chip vibrato: the period units of this frame's step of the cycle, counted from the step the note
        // started on; held by V00 like the vibrato in cents, and not on the drums.
        int chip = 0;
        if (v.chipVib.active() && !isDrum(v.gen) && !laneHolds(v, &LaneState::vibOff))
            chip = v.chipVib.delta[size_t((v.chipVibStart + v.vblIndex - 1) % v.chipVib.length)];
        const bool mod = wantOrn || bank || cents > 0 || lfoPitch || sweep != 0 || chip != 0;
        if (mod && (v.matrix != kPitchMatrixDefault || delta != 0 || fix || chip != 0)) {
            matrixPitch(v, semis, vib, delta, fix, c, chip);
            v.wasMod = true;
        } else {  // no modulation, or the default matrix: the square and the timer move together
            semis += vib;
            v.tpEff = mod ? uint16_t(std::clamp(studio() ? jsRound(v.tp * std::pow(2.0, -semis / 12)) : framePeriod(v, semis),
                                                1.0, 4095.0))
                          : 0;
            if (mod || v.wasMod) {  // the timer follows: buzzer and SID vibrate (and come back when the wheel drops)
                const double fm = slideHz(v, PitchTarget::Timer) * std::pow(2.0, semis / 12);
                if (pitchedTimer(v)) v.timerHz = pitchedTimerHz(v, fm);
                else if (v.gen == Generator::Dma) v.pcmStep = fm / v.pcmRootHz;
                retuneTimer(v, c);
            }
            v.wasMod = mod;
            v.envEff = buzzerFollows(v) ? buzzerPeriod(v, 0, 0, false) : 0;
        }
    }

    // --------------------------------------------------------------------------- CMD row slides
    // A voice that the sequencer plays (its track's commands apply to it).
    static bool seqVoice(VoiceTag tag, int track) noexcept {
        return (tag == VoiceTag::Sequencer || tag == VoiceTag::Chord) && track >= 0 && track < kTracks;
    }
    // Its track has a slide in progress (Axy, Bxy or Nxy with a speed, a Gxx glide): the voice needs its VBL frames.
    bool laneSliding(const Voice& v) const noexcept {
        if (!seqVoice(v.tag, v.track) || isDrum(v.gen)) return false;
        const LaneState& L = lanes[size_t(v.track)];
        return L.volSpeed || L.envSpeed || L.noiseSpeed || L.vg;
    }
    // One frame of the slides of the track: the offsets of the note move by the speeds (x - y per tick). Bounded:
    // 4-bit volume ±15 steps, envelope ±8 octaves, noise period ±31. A Gxx glide sets the level that the step has
    // reached at cycle c, on a straight line to that of the next step.
    void slideFrame(Voice& v, uint64_t c) noexcept {
        if (!seqVoice(v.tag, v.track) || isDrum(v.gen)) return;
        constexpr double kMaxSemis = 96;
        const LaneState& L = lanes[size_t(v.track)];
        if (L.vg) {
            const double t = std::min(1.0, double(c - std::min(c, L.vgStart)) / double(L.vgLen));
            if (L.vgSubFrom != 0 || L.vgSubTo != 0) {
                // Subtracted: the VOL glides, its level and its steps from the same whole VOL, so that the
                // track's level stays and the steps fall one by one (bug review 04/12/2026, B4).
                const int vol = int(std::lround(L.vgVolFrom + (int(L.vgVolTo) - int(L.vgVolFrom)) * t));
                setLevel(v, v.track, L.ins, seqLevel(v.track, vol), seqSub(v.track, vol));
            } else
                setLevel(v, v.track, L.ins, L.vgFrom + (L.vgTo - L.vgFrom) * t, 0);
        }
        if (L.volSpeed) v.slVol = std::clamp(v.slVol + L.volSpeed * kVolSlideUnit, -15.0, 15.0);
        if (L.noiseSpeed) {
            const double d = L.noiseCurve.curve ? curveStep(L.noiseCurve, v, c) : L.noiseSpeed * kNoiseSlideUnit;
            v.slNoise = std::clamp(v.slNoise + d, -31.0, 31.0);
        }
        if (L.envSpeed) {
            const double d = L.envCurve.curve ? curveStep(L.envCurve, v, c) : L.envSpeed * kPitchSlideUnit;
            v.slEnv = std::clamp(v.slEnv + d, -kMaxSemis, kMaxSemis);
            v.slEnvK = std::pow(2.0, -v.slEnv / 12);  // higher frequency, shorter period
        }
    }

    // What a curved slide moves in the frame of the voice at cycle c: the share of its distance that the shape adds over
    // that frame. As the straight slide adds its speed from the frame at the start of the row, the frame before
    // the next command lands on the end of the curve.
    double curveStep(const SlideCurveRun& r, const Voice& v, uint64_t c) const noexcept {
        const auto at = [&](uint64_t x) {
            const double t = std::clamp(double(int64_t(x) - int64_t(r.start)) / double(r.len), 0.0, 1.0);
            return slideShape(t, SlideCurve(r.curve), r.seed, global.slideTable);
        };
        return r.total * (at(c + periodCyclesMilli(1, v.vblMilli)) - at(c));
    }

    // A V00, L00 or M00 of the voice's lane holds its vibrato, LFO or table while the sequencer plays; a voice without a
    // track (preview) has no lane.
    bool laneHolds(const Voice& v, bool LaneState::*flag) const noexcept {
        return seq.on && v.track >= 0 && v.track < kTracks && lanes[size_t(v.track)].*flag;
    }
    // ------------------------------------------------------------------------------------------ LFO
    // LFO j active on a voice: on, with a depth; the drums have none. An L00 of its lane holds both while the
    // sequencer plays (item 142).
    bool lfoOn(const Voice& v, int j) const noexcept {
        const TrackLfo& l = v.lfo[size_t(j)].set;
        return l.on && l.depth > 0 && !isDrum(v.gen) && !laneHolds(v, &LaneState::lfoOff);
    }
    bool lfoActive(const Voice& v) const noexcept { return lfoOn(v, 0) || lfoOn(v, 1); }
    // Modulation table of a voice: on, with steps, unless an M00 of its lane holds it (item 143).
    bool ornActive(const Voice& v) const noexcept {
        return v.ornOn && v.ornLen > 0 && !laneHolds(v, &LaneState::modOff);
    }
    // The pitch table of the bank that the note took at its attack (the Mxx of its track, M02 to MFF), whose
    // ARP, PER and FIX rows play in place of the sound's: none on M01, for a table that is empty or beyond the bank,
    // for what the sequencer does not play (keyboard, previews) or a drum, and while an M00 of the lane holds the
    // tables.
    const PitchTable* bankTable(const Voice& v) const noexcept {
        if (!v.bankTab || !seqData || isDrum(v.gen) || size_t(v.bankTab) > seqData->pitchTables.size()) return nullptr;
        const PitchTable& t = seqData->pitchTables[size_t(v.bankTab) - 1];
        return t.length && !laneHolds(v, &LaneState::modOff) ? &t : nullptr;
    }
    // Uniform draw in [−1, 1) from the top 53 bits of the generator.
    double lfoDraw() noexcept { return double(rng.next() >> 11) * 0x1.0p-53 * 2 - 1; }
    // Cadence in Hz: its rate, or one cycle per division of the tempo.
    double lfoHz(const TrackLfo& l) const noexcept {
        return l.sync ? seqBpm() * kLfoPpq / 60 / kLfoDivisionTicks[std::min<size_t>(l.division, kLfoDivisions - 1)]
                      : std::clamp(l.hz, kLfoMinHz, kLfoMaxHz);
    }
    // At the attack: the settings of the sound, its start phase, the first value of the Random shape (drawn
    // only for it, so that the other random draws stay the same). Retrig Off: the phase and the value of the
    // free LFO of the track, which started at that phase.
    void startLfo(Voice& v, const TrackPatch& p, uint64_t c) noexcept {
        v.lfo[0].set = p.lfo;
        v.lfo[1].set = p.lfo2;
        v.lfoNoise = 0;
        v.lfoEnv = v.lfoRatio = 1;
        v.lfoPan = v.lfoCut = 0;
        for (int j = 0; j < kLfos; ++j) {
            Voice::Lfo& l = v.lfo[size_t(j)];
            if (l.set.on && !l.set.retrig && hasBus(v.track) && !isDrum(v.gen)) {
                const LfoRun& r = lfoRunAt(v.track, j, l.set, c);
                l.phase = l.prev = wrapTurn(r.phase + startPhase(l.set));
                l.rand = l.randPrev = r.rand;
                continue;
            }
            l.phase = l.prev = startPhase(l.set);
            l.rand = l.randPrev = l.set.on && l.set.shape == LfoShape::Random ? lfoDraw() : 0;
        }
    }
    static double wrapTurn(double x) noexcept { return x - std::floor(x); }
    static double startPhase(const TrackLfo& l) noexcept { return std::isfinite(l.phase) ? wrapTurn(l.phase) : 0; }
    // Free LFO of a track (Retrig Off): brought up to cycle c at its cadence since its last note; synced to
    // the tempo while the host plays in Host sync, on the host's beat grid. A new Random value at each of its cycles.
    // It starts again with the time base and with the sequencer (seqStart), so that a playback sounds the same.
    struct LfoRun {
        double phase = 0, rand = 0;
        uint64_t at = 0;    // cycle of the last update
        int64_t turn = 0;   // number of the LFO cycle
        bool drawn = false; // rand drawn for the Random shape
    };
    std::array<std::array<LfoRun, kLfos>, kTracks> lfoRuns{};
    const LfoRun& lfoRunAt(int track, int j, const TrackLfo& l, uint64_t c) noexcept {
        LfoRun& r = lfoRuns[size_t(track)][size_t(j)];
        int64_t turn = r.turn;
        if (l.sync && global.seqClock == SeqClock::Host && host.playing && rOut) {
            const double q =
                hostPpqAt(c) * kLfoPpq / kLfoDivisionTicks[std::min<size_t>(l.division, kLfoDivisions - 1)];
            turn = int64_t(std::floor(q));
            r.phase = q - std::floor(q);
        } else if (c > r.at) {
            const double x = r.phase + double(c - r.at) * double(clock().den) / double(clock().num) * lfoHz(l);
            turn += int64_t(std::floor(x));
            r.phase = x - std::floor(x);
        }
        r.at = c;
        if (l.shape == LfoShape::Random && (!r.drawn || turn != r.turn)) {
            r.rand = lfoDraw();
            r.drawn = true;
        }
        r.turn = turn;
        return r;
    }
    // Free-running LFOs (Retrig Off) restart at phase 0 from cycle c (start of playback).
    void restartLfoRuns(uint64_t c) noexcept {
        for (auto& t : lfoRuns)
            for (LfoRun& r : t) r = LfoRun{0, 0, c, 0, false};
    }
    // Position of the host in quarter notes at cycle c of the block being rendered.
    double hostPpqAt(uint64_t c) const noexcept {
        const double secs = double(c) * double(clock().den) / double(clock().num) -
                            double(rStart - base) / double(hostRate());
        return host.ppq + secs * std::max(1.0, host.bpm) / 60;
    }
    // Frame of the LFOs: the value of each (-1 to 1) at the phase of the frame, times its depth, put on its target (two
    // on one target add up); then the phase of the next frame, at its rate or at the tempo. Returns the
    // semitones that they add to the vibrato (Pitch). LFO 2 on LFO 1 goes first: its value, in percent, moves
    // the rate and the depth of LFO 1 at this frame (never below 0).
    double lfoFrame(Voice& v) noexcept {
        v.lfoNoise = 0;
        v.lfoEnv = v.lfoRatio = 1;
        v.lfoPan = v.lfoCut = 0;
        v.lfoFx.fill(0);
        if (!lfoActive(v)) return 0;
        double semis = 0, vol = 0, noise = 0, env = 0, ratio = 0;
        bool volOn = false;
        double rateK = 1, depthK = 1;  // of LFO 1
        const LfoTarget second = v.lfo[1].set.target;
        if (lfoOn(v, 1) && lfoTargetLfo(second))
            (second == LfoTarget::Lfo1Rate ? rateK : depthK) = std::max(0.0, 1 + lfoValue(v, v.lfo[1]) / 100);
        for (int j = 0; j < kLfos; ++j) {
            if (!lfoOn(v, j) || lfoTargetLfo(v.lfo[size_t(j)].set.target)) continue;  // LFO 2 on LFO 1: above
            const double d = j == 0 ? lfoValue(v, v.lfo[0], rateK, depthK) : lfoValue(v, v.lfo[1]);
            switch (v.lfo[size_t(j)].set.target) {
            case LfoTarget::Volume:
                vol += d;
                volOn = true;
                break;
            case LfoTarget::NoisePeriod: noise += d; break;
            case LfoTarget::EnvPeriod: env += d; break;
            case LfoTarget::SidRatio: ratio += d; break;
            case LfoTarget::Pitch: semis += d / 100; break;
            case LfoTarget::Pan: v.lfoPan += d / 100; break;
            case LfoTarget::Cutoff: v.lfoCut += d; break;
            case LfoTarget::TrackFx:  // the cutoff through its own path, 100 % = 4 octaves; the rest at the mix
                if (v.lfo[size_t(j)].set.fxParam == kFxModCutoff) v.lfoCut += d * 48;
                else v.lfoFx[size_t(j)] = d;
                break;
            case LfoTarget::Lfo1Rate:
            case LfoTarget::Lfo1Depth: break;
            }
        }
        if (volOn) {
            v.vol4 = uint8_t(std::clamp(jsRound(v.vol4 + vol), 0.0, 15.0));
            v.pcmGain = std::clamp(v.pcmGain + vol / 15, 0.0, 1.0);
        }
        v.lfoNoise = int(jsRound(noise));
        if (env != 0) v.lfoEnv = std::pow(2.0, -env / 1200);
        if (ratio != 0) v.lfoRatio = std::pow(2.0, ratio / 1200);
        return semis;
    }
    // The offset of one LFO at this frame, in the unit of its target, and its phase moved on to the next frame; rateK
    // and depthK: its rate and its depth moved by LFO 2 (LFO 1).
    double lfoValue(const Voice& v, Voice::Lfo& l, double rateK = 1, double depthK = 1) noexcept {
        const double p = l.phase;
        double x = l.rand;
        switch (l.set.shape) {
        case LfoShape::Triangle: x = p < 0.25 ? 4 * p : p < 0.75 ? 2 - 4 * p : 4 * p - 4; break;
        case LfoShape::Sine: x = std::sin(p * 6.283185307179586); break;
        case LfoShape::Square: x = p < 0.5 ? 1 : -1; break;
        case LfoShape::SawUp: x = 2 * p - 1; break;
        case LfoShape::SawDown: x = 1 - 2 * p; break;
        case LfoShape::Random: break;
        }
        l.phase += lfoHz(l.set) * rateK / v.vblHz();
        if (l.phase >= 1) {
            l.phase -= std::floor(l.phase);
            if (l.set.shape == LfoShape::Random) l.rand = lfoDraw();
        }
        // Unit of the offset per target: volume and noise steps, cents (envelope period, SID ratio, pitch, cutoff),
        // % of pan.
        const size_t t = std::min<size_t>(size_t(l.set.target), kLfoTargets - 1);
        // exprLfoAmount: the wheel or pressure when they drive the LFO depth.
        return x * std::min(l.set.depth, double(kLfoDepthMax[t])) * depthK * exprLfoAmount(v);
    }

    // --------------------------------------------------------------------- Instrument sequences
    // Rows and pitch settings of a sound (at the attack, or chained instrument).
    static void loadSequences(Voice& v, const TrackPatch& p) noexcept {
        v.rows = p.rows;
        v.rowsOn = !p.rows.empty();
        v.chipVib = p.chipVib;
        v.fixedNote = uint8_t(std::min<int>(p.fixedNote, 127));
        v.link = uint16_t(std::min<int>(p.link, kInstruments));
        v.matrix = uint16_t(p.pitchMatrix & kPitchMatrixAll);
        v.hardSync = p.hardSync;
        v.detune = std::clamp(p.detuneCents, -double(kDetuneMaxCents), double(kDetuneMaxCents)) / 100;
        v.sidWave = p.sidWave;
        // By the form of the SID wave: the bars of Sine, Bounce and Custom, the Square's steps, Base neither.
        const uint8_t n = uint8_t(std::clamp<int>(p.sidWaveLen, 2, kSidWaveSteps));
        const bool bars = sineForm(p.sidForm) || p.sidForm == SidForm::Custom;
        v.sidWaveLen = bars ? n : 0;
        v.sqSteps = p.sidForm == SidForm::Square ? n : 0;
        v.sqHigh = uint8_t(std::clamp<int>(p.sidWidth, 1, n - 1));
        v.buzz = p.buzzShapes;
        v.buzzLen = uint8_t(std::min<int>(p.buzzLen, kBuzzSteps));
        for (size_t i = 0; i < v.buzzSemi.size(); ++i) v.buzzSemi[i] = uint8_t(std::min<int>(p.buzzSemis[i], kFmSemitoneMax));
        v.syncSq = p.syncSquare;
        v.timerB = p.buzzB;  // Sync Buzzer's Timer B
        v.shapeB = uint8_t(p.buzzBShape & 15);
        v.centsB = std::clamp(double(p.buzzBCents), -kBuzzBCentsMax, kBuzzBCentsMax);
        v.fmSemis = p.fmScale == FmScale::Semitones;  // the wave of its scale
        for (size_t i = 0; i < v.fmWave.size(); ++i)
            v.fmWave[i] = v.fmSemis ? uint8_t(std::min<int>(p.fmSemi[i], kFmSemitoneMax))
                                    : uint8_t(std::min<int>(p.fmWave[i], kFmMultipleCount - 1));
        v.fmLen = uint8_t(std::clamp<int>(p.fmWaveLen, 1, kSidWaveSteps));
        v.trackShape = uint8_t(p.envShape & 15);
        v.envTune = p.envTuned ? double(std::clamp<int>(p.envRatioN, 1, kEnvRatioMax)) /
                                     std::clamp<int>(p.envRatioD, 1, kEnvRatioMax) *
                                     std::pow(2.0, std::clamp(p.envFineCents, -double(kEnvFineMax), double(kEnvFineMax)) / 1200)
                               : 0;
        v.ymPad = p.ymPad;
    }
    // Tuned envelope: the period follows the note of frequency hz (attack, new note, slide, bend). A Sync
    // Buzzer setting: another generator, a GEN row or a chained instrument included, keeps the period of the
    // track, which baseEnvPeriod holds.
    void tuneEnv(Voice& v, double hz) const noexcept {
        if (v.envTune <= 0 || v.gen != Generator::SyncBuzzer) return;
        const uint16_t ep = tunedEnvPeriod(hz * v.envTune * buzzRate(v), v.trackShape, clockOf(v));
        if (ep) v.envPeriod = ep;
    }
    // Envelope period played: the one driven by the pitch (matrix), otherwise that of the voice; moved by the ENV row
    // of the table, by the LFO, by the envelope slide of the CMD row and by the MPE slide.
    // The step of a Sync Buzzer then brings it its semitones up.
    static uint16_t envOut(const Voice& v) noexcept {
        const uint16_t ep = v.envEff ? v.envEff : v.envPeriod;
        uint16_t out;
        if (v.envRowD) {  // EPR: the period of the ENV row, then the offset, then the other factors
            const double row = std::max(1.0, (v.envRowK == 1 ? double(ep) : jsRound(ep * v.envRowK)) + v.envRowD);
            const double m = v.lfoEnv * v.slEnvK * v.exprEnvK;
            out = uint16_t(std::clamp(m == 1 ? row : jsRound(row * m), 1.0, 65535.0));
        } else {
            const double k = v.envRowK * v.lfoEnv * v.slEnvK * v.exprEnvK;
            out = k == 1 ? ep : uint16_t(std::clamp(jsRound(ep * k), 1.0, 65535.0));
        }
        // (the step's semitones moved by the BFM row)
        if (v.envSemi && v.gen == Generator::SyncBuzzer)
            out = std::max<uint16_t>(
                1, fmSemitonePeriod(out, v.bfmRow ? std::clamp(v.envSemi + v.bfmRow, 0, kFmSemitoneMax) : v.envSemi));
        return out;
    }
    // Noise period played: that of the voice, moved by the LFO and by the noise slide of the CMD row (up: shorter).
    static uint8_t noiseOut(const Voice& v) noexcept {
        const int d = v.lfoNoise - int(jsRound(v.slNoise));
        return d ? uint8_t(std::clamp(v.noisePeriod + d, 1, 31)) : v.noisePeriod;
    }
    // SID timer: interrupts in one period of the note, so that ratio 1 plays the note (Indus, 25/10/2026 17:39;
    // the prototype played an octave lower): two for the square wave (high, then low), n for a programmable wave
    // of n steps and for the Square of the menu. The LFO moves the ratio.
    static double sidSteps(const Voice& v) noexcept {
        return v.sidWaveLen ? double(v.sidWaveLen) : v.sqSteps ? double(v.sqSteps) : 2.0;
    }
    static double sidRate(const Voice& v) noexcept { return v.sidRatio * v.lfoRatio * sidSteps(v); }
    // Stepped Sync Buzzer: the n steps fit in one period of the note, so the timer goes n times faster.
    static double buzzRate(const Voice& v) noexcept { return v.buzzLen ? double(v.buzzLen) : 1.0; }
    // FM Voice: like the SID wave, its steps fit in one period of the note at Timer Ratio 1.
    static double fmRate(const Voice& v) noexcept { return v.sidRatio * v.lfoRatio * double(v.fmLen); }
    // Generators whose timer follows the pitch of the note, and the timer frequency per Hz of the note.
    static constexpr bool pitchedTimer(Generator g) noexcept {
        return g == Generator::Sid || g == Generator::SyncBuzzer || g == Generator::Fm;
    }
    // A Chip Voice with the sync square: its timer follows the note like the SID's, one interrupt per period
    // of the note at Timer Ratio 1.
    static bool syncChip(const Voice& v) noexcept { return v.gen == Generator::Chip && v.syncSq; }
    static bool pitchedTimer(const Voice& v) noexcept { return pitchedTimer(v.gen) || syncChip(v); }
    // Interrupts per period of the note for the voice's timer generator (its ratio, steps and LFO included).
    static double timerRate(const Voice& v) noexcept {
        return v.gen == Generator::Sid ? sidRate(v)
               : v.gen == Generator::Fm ? fmRate(v)
               : syncChip(v)            ? v.sidRatio * v.lfoRatio
                                        : buzzRate(v);
    }
    // Interrupts per second of a pitched timer whose note plays at f Hz; with its own rate, that rate moved
    // by the TMR row of the table and the LFO's Timer Ratio, whatever the note, the table's pitch, slides and vibrato.
    static double pitchedTimerHz(const Voice& v, double f) noexcept {
        if (v.ownHz > 0) return v.ownHz * (v.tmrRow ? std::pow(2.0, v.tmrRow / 1200.0) : 1.0) * v.lfoRatio;
        return f * timerRate(v);
    }
    // Tone period of an FM step: the note's period divided by the multiple of the step, or brought the step's
    // semitones up as maxYMiser does.
    static uint16_t fmPeriod(uint16_t tp, uint8_t step, bool semis) noexcept {
        if (semis) return fmSemitonePeriod(tp, step);
        const double k = kFmMultiples[std::min<size_t>(step, kFmMultiples.size() - 1)];
        return uint16_t(std::clamp(jsRound(double(tp) / k), 1.0, 4095.0));
    }
    // Stepped Sync Buzzer: the restart of the attack writes the first step, each interrupt the next one; a
    // Hold step writes none, false: the envelope runs on.
    // Its semitones play from that step on, a Hold step's too.
    static bool nextBuzz(Voice& v) noexcept {
        const uint8_t s = v.buzz[v.buzzPos];
        v.envSemi = v.buzzSemi[v.buzzPos];
        if (++v.buzzPos >= v.buzzLen) v.buzzPos = 0;
        if (s == kBuzzHold) return false;
        v.shape = s ? uint8_t(s & 15) : v.trackShape;
        return true;
    }
    // Attack: a stepped Sync Buzzer starts again from its first step.
    static void primeBuzz(Voice& v) noexcept {
        v.buzzPos = 0;
        v.envSemi = 0;
        if (v.gen == Generator::SyncBuzzer && v.buzzLen) nextBuzz(v);
    }
    bool follows(const Voice& v, PitchSource s, PitchTarget t) const noexcept { return (v.matrix & pitchBit(s, t)) != 0; }
    // Base pitch of a target: the slide in progress, or the target note if the target does not follow the slide.
    double slideHz(const Voice& v, PitchTarget t) const noexcept { return follows(v, PitchSource::Slide, t) ? v.fCur : v.fTarget; }
    // The envelope period follows the pitch: the table, the slide or the vibrato drives the Buzzer target.
    static bool buzzerFollows(const Voice& v) noexcept {
        return (v.matrix & (pitchBit(PitchSource::Table, PitchTarget::Buzzer) | pitchBit(PitchSource::Slide, PitchTarget::Buzzer) |
                            pitchBit(PitchSource::Vibrato, PitchTarget::Buzzer))) != 0;
    }
    // Frequency of the FIX steps: the sound's fixed note, detuned like the note.
    double fixedHz(const Voice& v) const noexcept {
        return noteHz(double(v.fixedNote) + v.detune + v.analog, a4());
    }
    // Envelope period driven by the pitch: that of the track at the pitch of the note, scaled.
    uint16_t buzzerPeriod(const Voice& v, double semis, double vib, bool fix) const noexcept {
        const double s = (follows(v, PitchSource::Table, PitchTarget::Buzzer) ? semis : 0) +
                         (follows(v, PitchSource::Vibrato, PitchTarget::Buzzer) ? vib : 0);
        const double from = fix && follows(v, PitchSource::Table, PitchTarget::Buzzer) ? fixedHz(v) : slideHz(v, PitchTarget::Buzzer);
        const double f = from * std::pow(2.0, s / 12);
        if (f <= 0 || v.fTarget <= 0) return 0;
        return uint16_t(std::clamp(jsRound(v.envPeriod * v.fTarget / f), 1.0, 65535.0));
    }
    // Authentic 3ch and Multi-PSG (C1, Indus 26/11/2026 21:56 « Faire C1 partout »): the period of a frame is
    // that of the pitch it plays, the note's (its slide's) moved by `semis`, as STYMREPL reads it in its table of
    // periods, not the note's period scaled and rounded again; no move: the note's own period.
    double framePeriod(const Voice& v, double semis) const noexcept {
        if (semis == 0) return double(v.tp);
        return double(squareTp(v, slideHz(v, PitchTarget::Square) * std::pow(2.0, semis / 12)));
    }
    // Pitch of a frame according to the matrix: square (period), timer (SID, Sync Buzzer), envelope.
    // `chip`: the units of the chip vibrato at this frame, on the square whatever the matrix says.
    void matrixPitch(Voice& v, double semis, double vib, int delta, bool fix, uint64_t c, int chip = 0) noexcept {
        const bool tabSq = follows(v, PitchSource::Table, PitchTarget::Square);
        const double sSq = (tabSq ? semis : 0) + (follows(v, PitchSource::Vibrato, PitchTarget::Square) ? vib : 0);
        if (chip && v.chipVib.octave) {  // doubled at each octave below C5, by the semitone the frame plays
            const double hz = (fix && tabSq ? fixedHz(v) : slideHz(v, PitchTarget::Square)) * std::pow(2.0, sSq / 12);
            if (hz > 0) chip *= chipVibratoUnit(int(std::lround(69 + 12 * std::log2(hz / a4()))));
        }
        double tp;
        if (!studio()) {  // the period of the pitch played, as STYMREPL reads it in its table (C1)
            tp = fix && tabSq ? double(squareTp(v, fixedHz(v) * std::pow(2.0, sSq / 12)))
                              : framePeriod(v, sSq);
        } else {
            const double tp0 = fix && tabSq ? double(squareTp(v, fixedHz(v))) : double(v.tp);
            tp = jsRound(tp0 * std::pow(2.0, -sSq / 12));
        }
        if (tabSq) tp += delta;
        tp += chip;
        v.tpEff = uint16_t(std::clamp(tp, 1.0, 4095.0));
        if (pitchedTimer(v) || v.gen == Generator::Dma) {
            const bool tabTm = follows(v, PitchSource::Table, PitchTarget::Timer);
            const double sTm = (tabTm ? semis : 0) + (follows(v, PitchSource::Vibrato, PitchTarget::Timer) ? vib : 0);
            double fm = (fix && tabTm ? fixedHz(v) : slideHz(v, PitchTarget::Timer)) * std::pow(2.0, sTm / 12);
            if (tabTm && delta != 0) {  // period offset turned into a frequency ratio
                const double t0 = tonePeriodFor(fm, clockOf(v));
                fm *= t0 / std::clamp(t0 + delta, 1.0, 4095.0);
            }
            if (v.gen == Generator::Dma) {
                v.pcmStep = fm / v.pcmRootHz;
            } else {
                v.timerHz = pitchedTimerHz(v, fm);
                retuneTimer(v, c);
            }
        }
        v.envEff = buzzerFollows(v) ? buzzerPeriod(v, semis, vib, fix) : 0;
    }
    // Steps of the GEN, MIX and NP rows: the sound of the note comes back when the row is at 0.
    void rowsAt(Voice& v, int op, uint64_t c) noexcept {
        const uint8_t g = v.rows.gen[size_t(op)];
        if ((g || v.genOv) && v.gen != Generator::Dma) {  // a DMA voice keeps its sample
            static constexpr Generator kGen[kSeqGens] = {Generator::Chip, Generator::Chip, Generator::Sid,
                                                         Generator::SyncBuzzer, Generator::Fm};
            const Generator want = g ? kGen[std::min<int>(g, kSeqGens - 1)] : v.baseGen;
            if (want != v.gen) switchGen(v, want, c);
            v.genOv = g != 0;
        }
        const uint8_t m = v.rows.mix[size_t(op)];
        if (m) {
            const int mode = std::min<int>(m, kChannelModes) - 1;
            v.toneOn = (mode & 1) != 0;
            v.noiseOn = (mode & 2) != 0;
            v.envVolume = (mode & 4) != 0;
            v.mixOv = true;
        } else if (v.mixOv) {
            restoreMix(v);
            v.mixOv = false;
        }
        const uint8_t n = v.rows.noise[size_t(op)];
        if (n) {
            v.noisePeriod = uint8_t(std::min<int>(n, 31));
            v.npOv = true;
        } else if (v.npOv) {
            v.noisePeriod = v.baseNoisePeriod;
            v.npOv = false;
        }
    }
    // Mixer of the sound of the note (the Sync Buzzer keeps the envelope alone).
    static void restoreMix(Voice& v) noexcept {
        if (v.gen == Generator::SyncBuzzer) {
            v.envVolume = true;
            v.toneOn = v.noiseOn = false;
        } else {
            v.toneOn = v.baseTone;
            v.noiseOn = v.baseNoise;
            v.envVolume = v.baseEnv;
        }
    }
    // Melodic generator changed during a note (GEN row, chained instrument), like liveFx.
    void switchGen(Voice& v, Generator g, uint64_t c) noexcept {
        v.gen = g;
        v.envPeriod = v.baseEnvPeriod;
        restoreMix(v);
        tuneEnv(v, v.fTarget);
        v.sidHigh = true;
        v.wavePos = 0;
        v.shape = v.trackShape;
        primeBuzz(v);
        const double f = slideHz(v, PitchTarget::Timer);
        v.timerHz = pitchedTimer(v) ? pitchedTimerHz(v, f) : 0;
        startTimer(v, c);
    }
    // Hard sync: square (32-channel) and timer restarted.
    void syncRestart(Voice& v, uint64_t c) noexcept {
        v.toneRestart = true;
        v.sidHigh = true;
        v.wavePos = 0;
        startTimer(v, c);
    }
    // The table of a sound (Modulation window), its positions at the start.
    static void loadTable(Voice& v, const TrackPatch& p) noexcept {
        v.ornOn = p.ornamentOn;
        v.ornLen = std::min<uint8_t>(std::max<uint8_t>(p.ornamentLength, 1), kOrnamentSteps);
        v.ornLoop = p.ornamentLoop;
        v.ornRate = p.ornamentRate ? p.ornamentRate : 1;
        v.ornPitch = p.ornamentPitch;
        v.ornNoise = p.ornamentNoise;
        v.ornVol = p.ornamentVolume;
        v.ornRelAt = p.ornamentRelease < v.ornLen ? p.ornamentRelease : 0;
        // The loop point lies before the release part (or the end).
        const int sustainEnd = v.ornRelAt ? v.ornRelAt : v.ornLen;
        v.ornLoopAt = uint8_t(std::min<int>(p.ornamentLoopStart, sustainEnd - 1));
        v.ornRowLen = {uint8_t(std::min<int>(p.ornamentNoiseLen, kOrnamentSteps)),
                       uint8_t(std::min<int>(p.ornamentVolLen, kOrnamentSteps))};
        v.ornRowRate = {uint8_t(std::min<int>(p.ornamentNoiseRate, 4)), uint8_t(std::min<int>(p.ornamentVolRate, 4))};
        v.ornNoiseOn = false;
        v.ornPos = v.ornFrm = 0;
        v.ornRowPos = v.ornRowFrm = {};
        v.ornRel = v.ornRelEnd = false;
        v.ornRelFade = 0;
    }
    // A row with a length or a speed of its own.
    static bool ownRow(const Voice& v, int r) noexcept { return v.ornRowLen[size_t(r)] || v.ornRowRate[size_t(r)]; }
    // The step of row r (0 NSE, 1 VOL) at this frame, that of the table `op` unless it runs on its own.
    static int rowStep(const Voice& v, int r, int op) noexcept {
        if (!ownRow(v, r)) return op;
        const int len = v.ornRowLen[size_t(r)] ? v.ornRowLen[size_t(r)] : v.ornLen;
        return std::min(v.ornRowPos[size_t(r)], len - 1);
    }

    // End of a table in Hold: the sound of the chained instrument takes over (table, rows, mixer, melodic
    // generator, noise, envelope, SID, vibrato, LFO, pitch settings); volume, level, ADSR and panning stay those of
    // the note.
    void relink(Voice& v, uint64_t c) noexcept {
        const Instrument* x = instrument(v.link);
        if (!x || isDrum(v.gen)) return;
        v.linked = v.link;
        const TrackPatch& p = x->patch;
        const bool keepGen = isDrum(p.generator) || p.generator == Generator::Dma || v.gen == Generator::Dma;
        loadTable(v, p);
        loadSequences(v, p);
        v.vibCents = p.vibratoOn ? p.vibratoCents : 0;
        v.vibHz = p.vibratoHz > 0 ? p.vibratoHz : 6;
        v.lfo[0].set = p.lfo;  // their phases go on
        v.lfo[1].set = p.lfo2;
        v.sidRatio = p.sidRatio > 0 ? p.sidRatio : 1;
        v.ownHz = ownTimerHz(p.timerHz);
        v.sidMin = uint8_t(std::min<int>(p.sidMinVolume, 15));
        v.shape = uint8_t(p.envShape & 15);
        v.baseTone = p.toneOn;
        v.baseNoise = p.noiseOn;
        v.baseEnv = p.envelopeVolume;
        v.baseNoisePeriod = v.noisePeriod = uint8_t(std::clamp<int>(p.noisePeriod, 0, 31));
        v.baseEnvPeriod = p.envPeriod;
        v.genOv = v.mixOv = v.npOv = false;
        // A drum or DMA generator leaves the voice its own, a DMA voice keeps its own.
        v.baseGen = keepGen ? v.gen : p.generator;
        if (v.baseGen != v.gen) switchGen(v, v.baseGen, c);
        else {
            v.envPeriod = v.baseEnvPeriod;
            restoreMix(v);
            v.wavePos = 0;
            primeBuzz(v);
        }
        v.fTarget = noteHz(double(v.note) + v.fine + bendOf(v) + v.detune + v.analog, a4());
        tuneEnv(v, v.fTarget);
        if (v.glide == 0) {
            v.fCur = v.fTarget;
            v.tp = squareTp(v, v.fCur);
        }
        v.tpEff = 0;
    }

    // Interrupt of the effect timer: the SID square toggles (or its wave steps), the Sync Buzzer restarts its envelope
    // (next shape of its steps), a drum moves to its next sample value; then the next interrupt is dated.
    void timerEvent(Voice& v, uint64_t c) noexcept {
        switch (v.gen) {
        case Generator::Sid:
            if (v.sidWaveLen) {
                if (++v.wavePos >= v.sidWaveLen) v.wavePos = 0;
            } else if (!v.sqSteps) v.sidHigh = !v.sidHigh;
            else {  // the Square of the menu: high over the first sqHigh of its sqSteps interrupts
                if (++v.wavePos >= v.sqSteps) v.wavePos = 0;
                v.sidHigh = v.wavePos < v.sqHigh;
            }
            break;
        case Generator::SyncBuzzer:
            if (!v.buzzLen || nextBuzz(v)) {
                if (!v.buzzLen && v.timerB) v.shape = v.trackShape;  // (after one of Timer B)
                v.shapeA = v.shape;
                v.restart = true;
            }
            break;
        case Generator::Fm:
            if (++v.wavePos >= v.fmLen) v.wavePos = 0;
            break;
        case Generator::Digidrum:
        case Generator::Chipdrum:
            if (v.looping && v.dpos + 1 >= v.loopEnd) {  // sustain loop
                v.dpos = v.loopStart;
                break;
            }
            if (++v.dpos >= v.sampleLen) {
                v.on = false;
                return;
            }
            break;
        case Generator::Chip: v.syncHit = v.syncSq; break;  // the sync square
        case Generator::Dma: break;
        }
        if (v.timerMode == TimerMode::Mfp) {
            v.mfp.acknowledge();
            v.nextIrq = std::max(c + 1, mfpMap.toMaster(v.mfp.nextFire()) + jitter.next());
        } else {
            v.freeNext += v.freePeriod;
            v.nextIrq = std::max(c + 1, ceilCycles(v.freeNext));
        }
    }

    // End of an ADSR stage: attack → decay → sustain; the end of the release silences the voice.
    void stageEvent(Voice& v, uint64_t c) noexcept {
        if (v.stage == 1) enterStage(v, 2, 1, c);
        else if (v.stage == 2) enterStage(v, 3, v.sus, c);
        else if (v.stage == 4) {
            v.aRef = 0;
            v.on = false;
        } else v.stageEnd = kNever;
    }

    // One step of the fade: the amplitude falls by 1/64 per step whatever the length, and the voice stops at step
    // fadeLen.
    void fadeEvent(Voice& v, uint64_t c) noexcept {
        (void)c;
        v.faded = true;
        if (++v.fadeStep >= v.fadeLen) {
            v.on = false;
            return;
        }
        v.fadeAmt = 1.0 - double(v.fadeStep) / 64.0;
        v.nextFade = v.fadeStart + periodCycles(uint64_t(v.fadeStep) + 1, v.fadeRate);
    }

    // All the internal events of the voice dated at cycle c, in the order of the prototype (slide, VBL frame,
    // timer, ADSR, fade).
    void processDue(Voice& v, uint64_t c) noexcept {
        if (v.nextGlide == c) glideStep(v, c);
        if (v.nextVbl == c) vblEvent(v, c);
        if (v.on && v.nextIrq == c) timerEvent(v, c);
        if (v.on && v.nextIrqB == c) timerBEvent(v, c);  // Sync Buzzer's Timer B
        if (v.on && v.stageEnd == c) {
            // The end of an attack or a decay at or after the frame's own cycle waits for the frame put off to its
            // tick, which reads the stage as it was there.
            if ((v.stage == 1 || v.stage == 2) && v.vblWait != kNever && v.vblWait == v.nextVbl && v.nextVbl > c && v.vblNominal <= c) {
                if (v.stageAt == kNever) v.stageAt = c;  // two frames put off in a row: the first end kept
                v.stageEnd = v.nextVbl;
            } else {
                stageEvent(v, v.stageAt != kNever && v.stageAt < c ? v.stageAt : c);
                v.stageAt = kNever;
            }
        }
        if (v.on && v.nextFade == c) fadeEvent(v, c);
    }

    // ------------------------------------------------------------------------------- State of the channel
    // Registers of the voice's channel at this moment, in both modes. A sampled drum plays its current 4-bit value as
    // the volume, tone and noise off; a SID voice the volume of its square or wave step; otherwise the volume of the
    // frame, or the envelope (0x10).
    // The volume a sampled drum plays: its current 4-bit value, through the level map below Digi Level 1.
    static uint8_t sampledVolume(const Voice& v) noexcept {
        int sv = v.dpos < v.sampleLen ? v.sample[v.dpos] : 0;
        if (v.digiLevel < 1) sv = v.digiMap[size_t(std::clamp(sv, 0, 15))];
        return uint8_t(std::clamp(sv, 0, 15));
    }
    // 3-channel: the fade goes through the 4-bit volume (the envelope volume stays until the end).
    uint8_t fadedVolume(const Voice& v, uint8_t volume) const noexcept {
        return !studio() && v.fading() && !(volume & 0x10) ? uint8_t(jsRound(volume * v.fadeAmt)) : volume;
    }
    Wanted wanted(const Voice& v) const noexcept {
        Wanted w;
        if (!v.on) return w;
        w.tone = v.tpEff ? v.tpEff : v.tp;
        w.noise = noiseOut(v);
        w.envPeriod = envOut(v);
        const bool sampled = isDrum(v.gen) && !v.frames;
        if (sampled) {
            w.volume = sampledVolume(v);
        } else {
            if (v.gen == Generator::Fm) w.tone = fmPeriod(w.tone, v.fmWave[v.wavePos], v.fmSemis);
            w.toneOn = v.toneOn;
            w.noiseOn = v.noiseOn || v.ornNoiseOn || v.atkNoiseOn;
            // Wave: its step lowered by what the volume of the note lacks to 15, down to 0, as an Atari routine
            // plays it (Indus, 04/11/2026 03:24; scaled by the volume until then).
            // The SDP row moves the steps below 15, and the Base form's low volume, within 0 and the note's.
            // On the envelope (Mode Envelope, or a MIX step with it), the steps at 15 play the envelope.
            if (v.gen == Generator::Sid) {
                // sxx of the track adds to the SDP row.
                const int sdp = std::clamp(v.sdpRow + v.cmdSdp, -kSidDepthMax, kSidDepthMax);
                int level = v.sidWaveLen ? std::min<int>(v.sidWave[v.wavePos], 15) : v.sidHigh ? 15 : -1;
                if (sdp && level >= 0 && level < 15) level = std::clamp(level + sdp, 0, 15);
                if (level == 15 && v.envVolume) w.volume = 0x10;
                else if (level >= 0) w.volume = uint8_t(std::max(0, level - (15 - v.vol4)));
                // The low phase never above the note's volume, SDP or not: a soft note keeps its wave.
                else w.volume = uint8_t(std::clamp(int(v.sidMin) + sdp, 0, int(v.vol4)));
            } else {
                w.volume = v.envVolume ? 0x10 : v.vol4;
            }
            // YM Pad: under the envelope, the tone at period 0 chops the channel at the pace of the inner loop;
            // a Sync Buzzer setting. A SID Voice's: its wave on a square at period 0, where the tone
            // is on. A MIX step without the tone turns the Sync Buzzer's pad off (Indus, 10/11/2026).
            if (v.ymPad && v.gen == Generator::SyncBuzzer && (w.volume & 0x10) && !(v.mixOv && !v.toneOn)) {
                w.toneOn = true;
                w.tone = 0;
            } else if (v.ymPad && v.gen == Generator::Sid && w.toneOn) {
                w.tone = 0;
            }
        }
        w.volume = fadedVolume(v, w.volume);
        return w;
    }
    // The voice plays the envelope (candidate to drive the shared R11-R13 in 3-channel mode).
    bool usesEnvelope(const Voice& v) const noexcept {
        if (!v.on || (isDrum(v.gen) && !v.frames)) return false;
        // A Sync Buzzer whose MIX step leaves the envelope out leaves it to the others (Jedi's Nothing Is More
        // 4: the buzzer of voice B on the square for four frames, voice A's envelope at period 9 meanwhile); a SID
        // plays it on the steps at 15 of its wave.
        return v.envVolume;  // a SID on the envelope too
    }

    // --------------------------------------------------------------------------------- 32-channel buses
    double drumGain(const Voice& v) const noexcept {
        if (v.frames) return 1;
        // A Digidrum is a chip channel playing its 4-bit values, as in 3 channels (no gain). The Chipdrum sample is
        // brought to the level of the register drums of the 3-channel mode (kick, snare, clap, toms).
        return v.gen == Generator::Chipdrum ? 1.8 : 1.0;
    }
    // Gains of the voice on the buses: gainBase, then × the constant-power panning of its track (cos and sin of
    // (pan + 1) × π/4), or of the PAN row it kept (panHeld); a voice without a track is centred (√½).
    void refreshGain(Voice& v) noexcept {
        const double lv = v.track >= 0 ? live[size_t(v.track)] : 1.0;
        const double gain = v.accent * drumGain(v) * v.fadeAmt;
        v.gainBase = gain * lv;
        // The right side of a stereo track: its own fader, mute and solo; liveR is live elsewhere.
        v.gainR = v.track >= 0 ? gain * liveR[size_t(v.track)] : v.gainBase;
        // Mixed for the YM: the ST is mono, the voices centred. A DMA track in Mono too (Indus, 09/11/2026
        // 08:26): its sample centred whatever the pan, a side alone no longer heard on one side.
        if (v.gen == Generator::Dma && (ymMixOn() || (v.track >= 0 && tracks[size_t(v.track)].mix.mono))) {
            v.kL = v.gainBase * 0.7071067811865476;
            v.kR = v.gainR * 0.7071067811865476;
            return;
        }
        if (v.track >= 0 && (v.lfoPan != 0 || !std::isnan(v.panHeld))) {  // LFO, same law as refreshLive
            const double pan = std::isnan(v.panHeld) ? panNow[size_t(v.track)] : v.panHeld;
            const double ang = (std::clamp(pan + v.lfoPan, -1.0, 1.0) + 1) * 0.7853981633974483;
            v.kL = v.gainBase * std::cos(ang);
            v.kR = v.gainR * std::sin(ang);
            return;
        }
        v.kL = v.gainBase * (v.track >= 0 ? panL[size_t(v.track)] : 0.7071067811865476);
        v.kR = v.gainR * (v.track >= 0 ? panR[size_t(v.track)] : 0.7071067811865476);
    }
    // Left and right levels of the output of the voice: the table of one channel alone, or the frame of a DMA voice.
    double levelL(const Voice& v) const noexcept { return v.gen == Generator::Dma ? v.pcmL * v.pcmGain : tabOf(v)[v.idx]; }
    double levelR(const Voice& v) const noexcept { return v.gen == Generator::Dma ? v.pcmR * v.pcmGain : tabOf(v)[v.idx]; }
    // Level of each output index of the voice's channel: the table of one channel alone, plus its sub-oscillator's
    // volume at index bit 5.
    const double* tabOf(const Voice& v) const noexcept { return v.subOct ? subTab[v.subVol].data() : tab1.data(); }
    // Smooth ADSR ramp in progress (attack, decay, release).
    static bool adsrRamp(const Voice& v) noexcept {
        return v.on && v.smoothAdsr() && (v.stage == 1 || v.stage == 2 || v.stage == 4);
    }
    // Send of the track of the voice to the delay.
    // A voice on the bus of its track's effects sends nothing: that bus sends after the effects.
    double sendOf(const Voice& v) const noexcept {
        return hasBus(v.track) && v.tap < 0 ? sendNow[size_t(v.track)] : 0.0;
    }
    // Effects of track k: those of its FX cell with effects of its own while it plays, else its sound's.
    const TrackFx& fxOf(int k) const noexcept {
        const int s = fxSlotNow[size_t(k)];
        if (s > 0 && seqData && size_t(s) <= seqData->stepFx.size()) return seqData->stepFx[size_t(s - 1)];
        return tracks[size_t(k)].patch.fx;
    }
    // Insert of track k, 0 to 1: that of its sound, or that of the FX row of the step.
    double insertOf(int k) const noexcept {
        const double v = std::isnan(stepInsert[size_t(k)]) ? tracks[size_t(k)].patch.fx.mix : stepInsert[size_t(k)];
        return std::clamp(v, 0.0, 1.0);
    }
    // Steps and slopes of a bus: the left and right ones (tap -1), or those of a track's effects.
    struct BusRef {
        double *dL, *dR, *sL, *sR;
    };
    BusRef busOf(int tap) noexcept {
        if (tap < 0) return {dL.data(), dR.data(), sL.data(), sR.data()};
        Tap& p = taps[size_t(tap)];
        return {p.dL.data(), p.dR.data(), p.sL.data(), p.sR.data()};
    }
    // Bus that the voice should be on: that of its track's effects while they are routed.
    int tapOf(const Voice& v) const noexcept {
        return hasBus(v.track) && (tapRoute >> v.track & 1u) ? v.track : -1;
    }
    // The voice goes onto the bus of tapOf at step t: its contribution there and its slope leave the old bus for the
    // new one, and its send to the delay follows. Called before cL, cR, sL, sR and busT are updated.
    void reroute(Voice& v, uint64_t t) noexcept {
        const int to = tapOf(v);
        if (to == v.tap) return;
        const size_t i = size_t(t - genPos);
        const double dt = double(t - v.busT);
        const double cl = v.cL + v.sL * dt, cr = v.cR + v.sR * dt;
        if (cl != 0 || cr != 0 || v.sL != 0 || v.sR != 0) {
            const BusRef a = busOf(v.tap), b = busOf(to);
            a.dL[i] -= cl;
            a.dR[i] -= cr;
            a.sL[i] -= v.sL;
            a.sR[i] -= v.sR;
            b.dL[i] += cl;
            b.dR[i] += cr;
            b.sL[i] += v.sL;
            b.sR[i] += v.sR;
            if (v.sL != 0 || v.sR != 0) slopeWritten = true;
        }
        v.tap = int8_t(to);
        if (sendLive) sendUpdate(v, i, dt, cl, cr, v.sL, v.sR);
    }
    // Send buses: the voice goes from its contribution × gS to the new one (cl, cr, slopes sl, sr) × its send. Called
    // before cL, cR, sL, sR and busT are updated.
    void sendUpdate(Voice& v, size_t i, double dt, double cl, double cr, double sl, double sr) noexcept {
        const double g = sendOf(v), o = v.gS;
        dSL[i] += cl * g - (v.cL + v.sL * dt) * o;
        dSR[i] += cr * g - (v.cR + v.sR * dt) * o;
        sSL[i] += sl * g - v.sL * o;
        sSR[i] += sr * g - v.sR * o;
        v.gS = g;
    }
    // The delay goes live: the contribution of the voice from now on, × its send.
    void sendJoin(Voice& v) noexcept {
        v.gS = sendOf(v);
        if (v.gS == 0 || (v.cL == 0 && v.cR == 0 && v.sL == 0 && v.sR == 0)) return;
        const uint64_t t = std::max(genPos, v.busT);
        const size_t i = size_t(t - genPos);
        const double dt = double(t - v.busT);
        dSL[i] += (v.cL + v.sL * dt) * v.gS;
        dSR[i] += (v.cR + v.sR * dt) * v.gS;
        sSL[i] += v.sL * v.gS;
        sSR[i] += v.sR * v.gS;
        if (v.sL != 0 || v.sR != 0) slopeWritten = true;
    }
    // New contribution of the voice from step t on: the difference with what it gave at t (cL + sL × (t − busT)) is
    // added as a step at t, the change of its slope likewise; integrateBus turns these differences back into the sum
    // of the voices. The meters, the separate output of the track and the send buses follow.
    void busUpdate(Voice& v, uint64_t t) noexcept {
        const size_t i = size_t(t - genPos);
        if (v.tap != tapOf(v)) reroute(v, t);  // a voice that changes track
        const BusRef b = busOf(v.tap);
        // DMA voice: the smooth ADSR is taken at each frame, in steps without slope, as the software mixing of an
        // STE player would do; runPcm therefore updates the voice at each frame of a ramp.
        const bool sloped = v.gen != Generator::Dma && adsrRamp(v);
        if (!sloped && v.sL == 0 && v.sR == 0 && v.sM == 0) {
            // Constant level between two changes (usual case): one step on each bus.
            double cl = 0, cr = 0, lv = 0, ld = 0;
            if (v.on) {
                const double a = v.smoothAdsr() ? adsrAt(v, t * 8) : 1.0;  // aRef outside the ramps
                const double ll = levelL(v) * a, lr = levelR(v) * a;
                if (v.gainR == v.gainBase) {
                    lv = (ll + lr) * 0.5 * v.gainBase;
                    ld = (lr - ll) * 0.5 * v.gainBase;
                } else {  // each side of a stereo sample at its own level
                    lv = (ll * v.gainBase + lr * v.gainR) * 0.5;
                    ld = (lr * v.gainR - ll * v.gainBase) * 0.5;
                }
                cl = ll * v.kL;
                cr = lr * v.kR;
            }
            meterUpdate(v, t, lv, ld);
            focusUpdate(v, i, lv);
            if (trackMask) monoUpdate(v, i, t, lv, 0);
            if (sendLive) {
                const double g = sendOf(v);
                dSL[i] += cl * g - v.cL * v.gS;
                dSR[i] += cr * g - v.cR * v.gS;
                v.gS = g;
            }
            b.dL[i] += cl - v.cL;
            b.dR[i] += cr - v.cR;
            v.cL = cl;
            v.cR = cr;
            v.busT = t;
            return;
        }
        // Smooth ADSR ramp, or a slope to cancel: level and slope per internal step (da: ADSR slope × 8 cycles).
        slopeWritten = true;
        double cl = 0, cr = 0, sl = 0, sr = 0, cm = 0, sm = 0, dm = 0;
        if (v.on) {
            const double ll = levelL(v), lr = levelR(v), lv = (ll + lr) * 0.5;
            double a = 1, da = 0;
            if (v.smoothAdsr()) {
                a = adsrAt(v, t * 8);
                if (sloped) da = v.aSlope * 8;
            }
            cl = ll * a * v.kL;
            cr = lr * a * v.kR;
            sl = ll * da * v.kL;
            sr = lr * da * v.kR;
            if (v.gainR == v.gainBase) {
                cm = lv * a * v.gainBase;
                sm = lv * da * v.gainBase;
                dm = (lr - ll) * 0.5 * a * v.gainBase;
            } else {  // each side of a stereo sample at its own level
                const double mid = (ll * v.gainBase + lr * v.gainR) * 0.5;
                cm = mid * a;
                sm = mid * da;
                dm = (lr * v.gainR - ll * v.gainBase) * 0.5 * a;
            }
        }
        meterUpdate(v, t, cm, dm);
        focusUpdate(v, i, cm);
        if (trackMask) monoUpdate(v, i, t, cm, sm);
        const double dt = double(t - v.busT);
        if (sendLive) sendUpdate(v, i, dt, cl, cr, sl, sr);
        b.dL[i] += cl - (v.cL + v.sL * dt);
        b.dR[i] += cr - (v.cR + v.sR * dt);
        b.sL[i] += sl - v.sL;
        b.sR[i] += sr - v.sR;
        v.cL = cl;
        v.cR = cr;
        v.sL = sl;
        v.sR = sr;
        v.busT = t;
    }
    // Separate output of the track (32-channel): the same contribution, without panning, on the bus of the track.
    // Called by busUpdate before busT is updated. A voice that changes track leaves the old bus.
    void monoUpdate(Voice& v, size_t i, uint64_t t, double cm, double sm) noexcept {
        const double dt = double(t - v.busT);
        if (v.busTrack != v.track) {
            if (trackOut(v.busTrack)) {
                const size_t o = size_t(v.busTrack);
                dT[o][i] -= v.cM + v.sM * dt;
                sT[o][i] -= v.sM;
                wroteT[o] = true;
            }
            v.cM = v.sM = 0;
            v.busTrack = v.track;
        }
        if (!trackOut(v.track)) return;
        const size_t o = size_t(v.track);
        dT[o][i] += cm - (v.cM + v.sM * dt);
        sT[o][i] += sm - v.sM;
        if (sm != 0) slopeWritten = true;
        v.cM = cm;
        v.sM = sm;
        wroteT[o] = true;
    }
    // Sampled drum: tone and noise off, fixed volume between two interrupts. The output of a YM channel set up
    // this way is the index (volume × 2) | 1, without going through the virtual channel.
    static bool sampledVoice(const Voice& v) noexcept { return isDrum(v.gen) && !v.frames; }

    // Pushes the state of the voice into its virtual channel and onto the bus, before step t.
    void applyStudio(int index, uint64_t t) noexcept {
        Voice& v = voices[size_t(index)];
        VirtualChannel& ch = vch[size_t(index)];
        if (v.on && v.gen == Generator::Dma) {
            ch.invalidate();  // DMA voice: the current frame (runPcm), without a virtual channel
        } else if (v.on && sampledVoice(v)) {
            // Its volume alone, not the whole of wanted(): one call per timer interrupt of the drum, several kHz
            // (optimisation review 27/11/2026, OA4).
            v.idx = uint8_t((fadedVolume(v, sampledVolume(v)) << 1) | 1);
            ch.invalidate();  // the channel will take its index again at the next voice that uses it
        } else if (v.on) {
            const Wanted w = wanted(v);
            ch.setTonePeriod(w.tone);
            ch.setNoisePeriod(w.noise);
            ch.setMixer(w.toneOn, w.noiseOn);
            ch.setVolume(w.volume);
            ch.setEnvPeriod(w.envPeriod);
            if (v.restart || v.envRetrig) ch.writeShape(v.shape);
            if (v.toneRestart) ch.restartTone();
            else if (v.syncHit) ch.syncTone();  // sync square: the timer restarted the tone
        } else {
            ch.invalidate();
            v.idx = 0;
        }
        v.restart = v.toneRestart = v.envRetrig = v.syncHit = false;
        refreshGain(v);
        busUpdate(v, t);
    }
    // Renders a voice over internal steps [from, to): between two of its internal events its output runs (virtual
    // channel, DMA frames, or nothing for a sampled drum, constant in between); an event at cycle ev applies at step
    // ⌈ev / 8⌉ (processDue, then applyStudio).
    void renderStudioVoice(int index, uint64_t from, uint64_t to) noexcept {
        Voice& v = voices[size_t(index)];
        VirtualChannel& ch = vch[size_t(index)];
        uint64_t t = from;
        auto run = [&](uint64_t a, uint64_t b) {
            if (v.gen == Generator::Dma) {
                runPcm(v, a, b);
                return;
            }
            if (sampledVoice(v)) return;  // constant output between two events
            if (chipFast(v)) {
                runChipFast(v, ch, a, b);
                return;
            }
            ch.run(b - a, [&](uint64_t off, uint8_t idx) {
                v.idx = idx;
                busUpdate(v, a + off);
            });
        };
        while (v.on) {
            const uint64_t ev = v.nextEvent();
            const uint64_t evTick = ev == kNever ? kNever : (ev + 7) >> 3;
            if (evTick >= to) {
                run(t, to);
                return;
            }
            if (evTick > t) {
                run(t, evTick);
                t = evTick;
                if (!v.on) return;  // end of a DMA sample
            }
            processDue(v, ev);
            applyStudio(index, t);
        }
    }
    // Usual case of a chip voice (oscilloscope on its track, no separate output): busUpdate in local variables,
    // constant gains over [a, b) (they only change at the events of the voice). Outside a smooth ADSR ramp
    // (no slope left), one step per change; during a ramp, the step and the slope of busUpdate. The two levels
    // of a channel are equal, (l + l) / 2 is l: the result is that of busUpdate to the bit.
    bool chipFast(const Voice& v) const noexcept {
        if (trackMask || !hasBus(v.track) || v.meterTrack != v.track || !sendSteady(v) || v.tap != tapOf(v))
            return false;
        return adsrRamp(v) || (v.sL == 0 && v.sR == 0 && v.sM == 0);
    }
    // The send of the voice to the delay does not change: the fast paths add its steps × gS.
    bool sendSteady(const Voice& v) const noexcept { return !sendLive || v.gS == sendOf(v); }
    // The fast path announced above chipFast.
    void runChipFast(Voice& v, VirtualChannel& ch, uint64_t a, uint64_t b) noexcept {
        const size_t o = size_t(v.track);
        const BusRef bus = busOf(v.tap);  // the left and right buses, or its track's effects
        double* const dl = bus.dL;
        double* const dr = bus.dR;
        double* const md = meterD[o].data();
        const double* const tab = tabOf(v);  // with the sub-oscillator
        const uint64_t at0 = a - genPos;
        const double kL = v.kL, kR = v.kR, gb = v.gainBase;
        // Send buses, with the steps of the voice × g.
        const double g = sendLive ? v.gS : 0.0;
        double* const dsl = dSL.data();
        double* const dsr = dSR.data();
        double cL = v.cL, cR = v.cR, cMeter = v.cMeter;
        float peak = 0;
        uint64_t busT = v.busT;
        uint8_t last = v.idx;
        const uint64_t* const bs = bucketStart.data();
        size_t bucket = 0;
        // The focused track's bus: a voice on it, or leaving it.
        const bool focus = (int(o) == focusTrack && focusTrack >= 0) || v.cF != 0;
        auto meter = [&](uint64_t t, double cm) {
            peak = std::max(peak, float(cm));
            while (t >= bs[bucket + 1]) ++bucket;  // meterBucket(t)
            if (cm != cMeter) {
                md[bucket] += cm - cMeter;
                cMeter = cm;
            }
            if (focus) focusUpdate(v, size_t(t - genPos), cm);
        };
        if (!adsrRamp(v)) {
            const double env = v.smoothAdsr() ? v.aRef : 1.0;  // adsrAt outside the ramps
            ch.run(b - a, [&](uint64_t off, uint8_t idx) {
                last = idx;
                const uint64_t t = a + off;
                const double l = tab[idx] * env;
                meter(t, l * gb);
                const double cl = l * kL, cr = l * kR;
                const size_t i = size_t(at0 + off);
                dl[i] += cl - cL;
                dr[i] += cr - cR;
                if (g != 0) {
                    dsl[i] += cl * g - cL * g;
                    dsr[i] += cr * g - cR * g;
                }
                cL = cl;
                cR = cr;
                busT = t;
            });
        } else {
            double* const sl = bus.sL;
            double* const sr = bus.sR;
            double* const ssl = sSL.data();
            double* const ssr = sSR.data();
            const uint8_t stage = v.stage;
            const double aRef = v.aRef, aSlope = v.aSlope, sus = v.sus, da = v.aSlope * 8;
            const uint64_t aT = v.aT;
            double sLv = v.sL, sRv = v.sR;
            bool wrote = false;
            ch.run(b - a, [&](uint64_t off, uint8_t idx) {
                last = idx;
                wrote = true;
                const uint64_t t = a + off;
                const double l = tab[idx];
                // adsrAt(v, 8t) of a ramp
                double env = aRef + aSlope * double(t * 8 - aT);
                if (stage == 1) env = std::min(env, 1.0);
                else if (stage == 2) env = std::max(env, sus);
                else env = std::max(env, 0.0);
                const double cl = l * env * kL, cr = l * env * kR;
                const double nl = l * da * kL, nr = l * da * kR;
                meter(t, l * env * gb);
                const double dt = double(t - busT);
                const size_t i = size_t(at0 + off);
                dl[i] += cl - (cL + sLv * dt);
                dr[i] += cr - (cR + sRv * dt);
                sl[i] += nl - sLv;
                sr[i] += nr - sRv;
                if (g != 0) {
                    dsl[i] += cl * g - (cL + sLv * dt) * g;
                    dsr[i] += cr * g - (cR + sRv * dt) * g;
                    ssl[i] += nl * g - sLv * g;
                    ssr[i] += nr * g - sRv * g;
                }
                cL = cl;
                cR = cr;
                sLv = nl;
                sRv = nr;
                busT = t;
            });
            if (wrote) slopeWritten = true;
            v.sL = sLv;
            v.sR = sRv;
        }
        v.idx = last;
        v.cL = cL;
        v.cR = cR;
        v.cMeter = cMeter;
        v.busT = busT;
        meterPeak[o] = std::max(meterPeak[o], peak);
        meterPeakR[o] = std::max(meterPeakR[o], peak);
    }
    // DMA voice: frames of the sample in steps [a, b), one step on the buses at each frame (at the step
    // that follows the start of the frame: a frame that starts in the last step waits for the next render). The
    // smooth ADSR is taken at the frame there, without slope (busUpdate). Without std::ceil (slow without SSE4.1):
    // ceil(x) < b is equivalent to x ≤ b − 1, and ceilTick computes it by truncation.
    void runPcm(Voice& v, uint64_t a, uint64_t b) noexcept {
        const double last = double(b - 1);
        const bool fast =
            !trackMask && hasBus(v.track) && v.meterTrack == v.track && sendSteady(v) && v.tap == tapOf(v);
        while (v.on && v.pcmNext <= last) {
            if (fast && v.sL == 0 && v.sR == 0 && v.sM == 0) {
                runPcmFast(v, a, last);
                return;
            }
            const uint64_t t = std::max(a, ceilTick(v.pcmNext));
            v.pcmNext += v.pcmPeriod;
            pcmFrame(v, pcmSum(v));
            busUpdate(v, t);
        }
    }
    // Usual case of runPcm (voice without slope, oscilloscope on its track, no separate output): same computations
    // as pcmFrame and busUpdate, the state of the voice in local variables. The ADSR stage does not change in
    // [a, b): its ends are events of the voice (renderStudioVoice).
    void runPcmFast(Voice& v, uint64_t a, double last) noexcept {
        const size_t o = size_t(v.track);
        const BusRef bus = busOf(v.tap);  // the main buses, or its track's effects bus
        double* const dl = bus.dL;
        double* const dr = bus.dR;
        double* const md = meterD[o].data();
        double* const mdd = meterDD[o].data();
        const uint64_t g0 = genPos;
        const uint64_t* const bs = bucketStart.data();
        size_t bucket = 0;
        const int8_t* const pcm = v.pcm;
        const double frames = double(v.pcmFrames), period = v.pcmPeriod, step = v.pcmStep;
        const uint32_t lastFrame = v.pcmFrames == 0 ? 0 : v.pcmFrames - 1;
        const bool loop = v.pcmLoop && v.pcmFrames > 0 && v.pcmLoopTo > v.pcmLoopFrom;
        // The loop: from the start read (Oxx) to End, or the slot's own.
        const double from = double(v.pcmLoopFrom), to = loop ? double(v.pcmLoopTo) : frames, span = to - from;
        constexpr double kScale = DmaBank::kScale / 128.0;
        const double gain = v.pcmGain, kL = v.kL, kR = v.kR, gb = v.gainBase, gr = v.gainR;
        const double g = sendLive ? v.gS : 0.0;  // send of the delay
        double* const dsl = dSL.data();
        double* const dsr = dSR.data();
        // Smooth ADSR (adsrAt): aRef + aSlope × (8t − aT), clamped according to the stage; 1 without smooth ADSR.
        constexpr double kInf = std::numeric_limits<double>::infinity();
        const bool smooth = v.smoothAdsr();
        const bool ramp = smooth && (v.stage == 1 || v.stage == 2 || v.stage == 4);
        const double aRef = smooth ? v.aRef : 1.0, aSlope = ramp ? v.aSlope : 0.0;
        const uint64_t aT = v.aT;
        const double lo = !ramp ? -kInf : v.stage == 2 ? v.sus : v.stage == 4 ? 0.0 : -kInf;
        const double hi = ramp && v.stage == 1 ? 1.0 : kInf;
        double next = v.pcmNext, pos = v.pcmPos, cL = v.cL, cR = v.cR, cMeter = v.cMeter, l = v.pcmL, r = v.pcmR;
        double cMeterD = v.cMeterD;
        float peakL = 0, peakR = 0;
        uint64_t t = v.busT;
        bool ended = false;
        // Sides: a stereo sample, or a track whose right side has its own level; sum: a stereo sample
        // on a track in Mono, its channels mixed.
        const bool sum = pcmSum(v), sides = (v.pcmStereo && !sum) || gb != gr;
        const bool focus = (int(o) == focusTrack && focusTrack >= 0) || v.cF != 0;
        // A mono sample after a stereo one: the half difference of the stereo one leaves the track.
        if (!sides && cMeterD != 0) {
            mdd[meterBucket(a)] -= cMeterD;
            cMeterD = 0;
            meterSide[o] = true;
        }
        if (sides) meterSide[o] = true;
        // One loop per case (ADSR ramp, stereo sample, sides). In mono, r = l: (l + l) / 2 is l, the level of the
        // oscilloscope is the same to the bit.
        auto play = [&](auto rampTag, auto stereoTag, auto sidesTag) {
            constexpr bool kRamp = decltype(rampTag)::value, kStereo = decltype(stereoTag)::value;
            constexpr bool kSides = decltype(sidesTag)::value;
            while (next <= last) {
                t = std::max(a, ceilTick(next));
                next += period;
                if (pos >= to) {
                    if (!loop) {
                        ended = true;
                        break;
                    }
                    pos = from + std::fmod(pos - from, span);
                }
                const uint32_t k = std::min(uint32_t(pos), lastFrame);
                if constexpr (kStereo) {
                    l = pcm[2 * k] * kScale;
                    r = pcm[2 * k + 1] * kScale;
                    if (sum) l = r = (l + r) * 0.5;
                } else {
                    l = r = pcm[k] * kScale;
                }
                pos += step;
                double env = aRef;
                if constexpr (kRamp) env = std::min(std::max(aRef + aSlope * double(int64_t(t * 8 - aT)), lo), hi);
                const double ll = l * gain * env;
                const double lr = kStereo ? r * gain * env : ll;
                const double cm = kSides ? (ll * gb + lr * gr) * 0.5 : ll * gb;  // gr: the right side's
                while (t >= bs[bucket + 1]) ++bucket;  // meterBucket(t)
                md[bucket] += cm - cMeter;
                cMeter = cm;
                if (focus) focusUpdate(v, size_t(t - g0), cm);
                if constexpr (kSides) {  // each side its peak, their half difference around the mean
                    peakL = std::max(peakL, float(ll * gb));
                    peakR = std::max(peakR, float(lr * gr));
                    const double dm = (lr * gr - ll * gb) * 0.5;
                    mdd[bucket] += dm - cMeterD;
                    cMeterD = dm;
                } else {
                    peakL = std::max(peakL, float(cm));
                }
                const double cl = ll * kL, cr = lr * kR;
                const size_t i = size_t(t - g0);
                dl[i] += cl - cL;
                dr[i] += cr - cR;
                if (g != 0) {
                    dsl[i] += cl * g - cL * g;
                    dsr[i] += cr * g - cR * g;
                }
                cL = cl;
                cR = cr;
            }
        };
        using Yes = std::true_type;
        using No = std::false_type;
        if (sides) {
            if (ramp && v.pcmStereo) play(Yes{}, Yes{}, Yes{});
            else if (ramp) play(Yes{}, No{}, Yes{});
            else if (v.pcmStereo) play(No{}, Yes{}, Yes{});
            else play(No{}, No{}, Yes{});
        } else if (ramp && v.pcmStereo) {
            play(Yes{}, Yes{}, No{});
        } else if (ramp) {
            play(Yes{}, No{}, No{});
        } else if (v.pcmStereo) {
            play(No{}, Yes{}, No{});
        } else {
            play(No{}, No{}, No{});
        }
        v.pcmNext = next;
        v.pcmPos = pos;
        v.pcmL = l;
        v.pcmR = r;
        v.cL = cL;
        v.cR = cR;
        v.cMeter = cMeter;
        v.cMeterD = cMeterD;
        v.busT = t;
        meterPeak[o] = std::max(meterPeak[o], peakL);
        meterPeakR[o] = std::max(meterPeakR[o], sides ? peakR : peakL);
        if (ended) {  // end of the sample without loop (pcmFrame)
            v.on = false;
            v.pcmL = v.pcmR = 0;
            busUpdate(v, t);
        }
    }
    // Ceiling of a position that is positive or zero (signed conversions: one instruction each on x86-64).
    static uint64_t ceilTick(double x) noexcept {
        const int64_t i = int64_t(x);
        return uint64_t(i + (double(i) < x ? 1 : 0));
    }
    // Next frame: byte nearest (truncation) to the position, which advances by the read step; at the end, the
    // loop resumes at the start (while the voice sounds), otherwise the voice stops. The start is the first frame
    // read at the attack (Start, then Oxx), as the STE reloads its frame start address; the end is End.
    // A stereo sample on a track in Mono: both sides play the mean of the frame's two channels.
    bool pcmSum(const Voice& v) const noexcept {
        return v.pcmStereo && v.track >= 0 && tracks[size_t(v.track)].mix.mono;
    }
    // Reads the frame at the DMA voice's position into pcmL / pcmR (both sides averaged when `sum`), wrapping into
    // its loop or ending the voice at the end of the part.
    static void pcmFrame(Voice& v, bool sum) noexcept {
        const bool loop = v.pcmLoop && v.pcmLoopTo > v.pcmLoopFrom;
        if (v.pcmPos >= double(loop ? v.pcmLoopTo : v.pcmFrames)) {
            if (!loop || v.pcmFrames <= v.pcmStart) {
                v.on = false;
                v.pcmL = v.pcmR = 0;
                return;
            }
            const double from = double(v.pcmLoopFrom);
            v.pcmPos = from + std::fmod(v.pcmPos - from, double(v.pcmLoopTo) - from);
        }
        const uint32_t k = std::min(uint32_t(v.pcmPos), v.pcmFrames - 1);
        const int a = v.pcmStereo ? v.pcm[2 * k] : v.pcm[k];
        const int b = v.pcmStereo ? v.pcm[2 * k + 1] : a;
        v.pcmL = a * (DmaBank::kScale / 128.0);
        v.pcmR = b * (DmaBank::kScale / 128.0);
        if (sum) v.pcmL = v.pcmR = (v.pcmL + v.pcmR) * 0.5;  // as runPcmFast
        v.pcmPos += v.pcmStep;
    }

    // ----------------------------------------------------------------------------------- 3-channel chips
    // Register write to chip k at a master cycle, mirrored into regs (recorder), into the copies of the separate
    // outputs (the volume of another track's channel held at 0) and into the write log.
    void chipWrite(int k, uint64_t cycle, uint8_t reg, uint8_t value) noexcept {
        chips[size_t(k)].write(chipCycle(k, cycle), reg, value);
        if (reg < 14) {
            regs[size_t(k)][reg] = value;
            if (reg == 13) r13Written[size_t(k)] = true;
        }
        for (int j = 0; j < 4; ++j) {  // copies for the separate outputs of the tracks of this chip
            const int tr = chipTrack(global.mode, global.ste, k, j);
            if (!trackOut(tr)) continue;
            if (reg >= 8 && reg <= 10) {
                const int ch = reg - 8;
                const uint8_t own = chipVoice(k, ch).track == tr ? value : 0;
                if (own == shadowVol[size_t(tr)][size_t(ch)]) continue;
                shadowVol[size_t(tr)][size_t(ch)] = own;
                shadow[size_t(tr)].write(chipCycle(k, cycle), reg, own);
            } else {
                shadow[size_t(tr)].write(chipCycle(k, cycle), reg, value);
            }
        }
        if (log && log->size() < log->capacity()) log->push_back({uint8_t(k), cycle, reg, value});
    }
    Voice& chipVoice(int k, int ch) noexcept { return voices[size_t(k * 3 + ch)]; }

    // Channel that drives R11-R13: a Sync Buzzer first, otherwise the most recent voice at envelope volume.
    int envOwnerOf(int k) const noexcept {
        int best = -1;
        uint64_t bestAge = 0;
        bool bestBuzz = false;
        for (int ch = 0; ch < 3; ++ch) {
            const Voice& v = voices[size_t(k * 3 + ch)];
            if (!usesEnvelope(v) || v.fading()) continue;
            const bool buzz = v.gen == Generator::SyncBuzzer;
            if (best < 0 || (buzz && !bestBuzz) || (buzz == bestBuzz && v.age > bestAge)) {
                best = ch;
                bestAge = v.age;
                bestBuzz = buzz;
            }
        }
        return best;
    }

    // Brings the registers of channel ch of chip k to what its voice wants at cycle c: period, noise period
    // R6, mixer R7, volume, then the shared envelope R11-R13. Only the values that change are written.
    void applyChip(int k, int ch, uint64_t c) noexcept {
        Voice& v = chipVoice(k, ch);
        ChipCache& cc = cache[size_t(k)];
        const Wanted w = wanted(v);
        if (w.tone != cc.tone[ch] && v.on) {
            chipWrite(k, c, uint8_t(2 * ch), uint8_t(w.tone & 0xff));
            chipWrite(k, c, uint8_t(2 * ch + 1), uint8_t(w.tone >> 8));
            cc.tone[ch] = w.tone;
        }
        // The sync square's interrupt: the tone edge turned over, its count started again, as the Atari's
        // square-sync does.
        if (v.syncHit && v.on) chipWrite(k, c, uint8_t(ymcore::Ym2149::kToneEdgeReset), uint8_t(ch));
        // Noise: R6 follows the voice that switched its noise on last; when it switches it off, it goes back to the
        // most recent of the channels whose noise stays on.
        const bool noiseStarted = w.noiseOn && (!cc.noiseOn[ch] || v.restart);
        if (noiseStarted) cc.noiseOwner = ch;
        cc.noiseOn[ch] = w.noiseOn;
        if (!w.noiseOn && cc.noiseOwner == ch) {
            cc.noiseOwner = -1;
            for (int o = 0; o < 3; ++o)
                if (o != ch && cc.noiseOn[o] && (cc.noiseOwner < 0 || chipVoice(k, o).age > chipVoice(k, cc.noiseOwner).age))
                    cc.noiseOwner = o;
        }
        if (cc.noiseOwner >= 0) {
            const uint8_t np = cc.noiseOwner == ch ? w.noise : wanted(chipVoice(k, cc.noiseOwner)).noise;
            if (np != cc.r6) {
                chipWrite(k, c, 6, np);
                cc.r6 = np;
            }
        }
        uint8_t r7 = cc.r7;  // bit ch: tone off, bit 3 + ch: noise off
        r7 = uint8_t((r7 & ~(1u << ch)) | (w.toneOn ? 0u : 1u << ch));
        r7 = uint8_t((r7 & ~(8u << ch)) | (w.noiseOn ? 0u : 8u << ch));
        if (r7 != cc.r7) {
            chipWrite(k, c, 7, r7);
            cc.r7 = r7;
        }
        if (w.volume != cc.volume[ch]) {
            chipWrite(k, c, uint8_t(8 + ch), w.volume);
            cc.volume[ch] = w.volume;
        }
        // Shared envelope.
        const int owner = envOwnerOf(k);
        if (owner >= 0) {
            const Voice& o = chipVoice(k, owner);
            const uint16_t ep = envOut(o);  // matrix (Buzzer target) and tuned envelope included
            if (ep != cc.envPeriod) {
                chipWrite(k, c, 11, uint8_t(ep & 0xff));
                chipWrite(k, c, 12, uint8_t(ep >> 8));
                cc.envPeriod = ep;
            }
            // R13 restarts the envelope: written when the owner restarts its note (or Rxx), or when the owner changes
            // to a voice of another shape.
            const bool ownerChanged = owner != cc.envOwner;
            cc.envOwner = owner;
            if ((owner == ch && (v.restart || v.envRetrig)) || (ownerChanged && o.shape != cc.shape)) {
                chipWrite(k, c, 13, o.shape);
                cc.shape = o.shape;
            }
        } else {
            cc.envOwner = -1;
        }
        v.restart = v.toneRestart = v.envRetrig = v.syncHit = false;
    }

    // Runs the internal events of the three voices of chip k that fall before `end`, earliest first, and writes the
    // registers each one changes at its own cycle. Recorder frames due before an event are taken first.
    void advanceChip(int k, uint64_t end) noexcept {
        for (;;) {
            int best = -1;
            uint64_t when = end;
            for (int ch = 0; ch < 3; ++ch) {
                const Voice& v = chipVoice(k, ch);
                if (!v.on) continue;
                const uint64_t e = v.nextEvent();
                if (e < when) {
                    when = e;
                    best = ch;
                }
            }
            // A tick of the ST trackers' mix, on chip 1, after the voice events of its cycle.
            if (k == 0 && ymMixOn()) {
                const uint64_t tick = periodCycles(ymMixK, global.ymMixHz);
                if (tick < when) {
                    if (k == cap.chip) captureUntil(tick);
                    ymMixTick(tick);
                    continue;
                }
            }
            if (best < 0) return;
            if (k == cap.chip) captureUntil(when);  // frames before these events, on the state before them
            Voice& v = chipVoice(k, best);
            const bool wasOn = v.on;
            processDue(v, when);
            if (wasOn && !v.on && heldOn[size_t(k * 3 + best)]) {
                // The hit is over: the note it took the channel from plays on where its table has got to.
                v = held[size_t(k * 3 + best)];
                heldOn[size_t(k * 3 + best)] = false;
                while (v.on && v.nextEvent() < when) processDue(v, v.nextEvent());
                touch(k * 3 + best, when);
                updateMutes(when);  // its track's mute and solo on the channel again (bug review 26/11/2026)
            }
            applyChip(k, best, when);
            if (wasOn && !v.on) applyEnvAfterEnd(k, when);
        }
    }
    // A tick of the ST trackers' replay at cycle c: the mix of the DMA tracks at that instant (their buses,
    // the voices centred: refreshGain), as a level around 0, each channel adding its byte × 64 / ymMix at full volume
    // as in WizzCat's Replay ST (MVOL); then the volumes of the three channels that play it in the table chosen
    // (ymTableVolumes, clipped at its ends), the tone and the noise off.
    void ymMixTick(uint64_t c) noexcept {
        ++ymMixK;
        ChipCache& cc = cache[0];
        if (!ymMixR7 || (cc.r7 & 0x3f) != 0x3f) {
            cc.r7 = uint8_t(cc.r7 | 0x3f);
            chipWrite(0, c, 7, cc.r7);
            ymMixR7 = true;
        }
        double mix = 0;
        if (genPos > bufBase) {
            const uint64_t t = std::clamp<uint64_t>(c >> 3, bufBase, genPos - 1);
            const size_t w = size_t(t - bufBase);
            mix = (double(bufL[w]) + double(bufR[w])) * 0.5;
        }
        // One channel at full scale: a byte at ±128 is ±kScale on each side, centred (× √½).
        constexpr double kFull = DmaBank::kScale * 0.7071067811865476;
        const double x = mix / kFull * 128.0 * 64.0 / double(global.ymMix);  // the bytes' sum, scaled
        const std::array<uint8_t, 3> v = ymTableVolumes(global.ymTable, x);  // through the chosen ST table
        for (int ch = 0; ch < 3; ++ch) {
            if (v[size_t(ch)] == cc.volume[ch]) continue;
            chipWrite(0, c, uint8_t(8 + ch), v[size_t(ch)]);
            cc.volume[ch] = v[size_t(ch)];
        }
    }
    // A voice has fallen silent: R11-R13 go to the remaining envelope voice.
    void applyEnvAfterEnd(int k, uint64_t c) noexcept {
        ChipCache& cc = cache[size_t(k)];
        const int owner = envOwnerOf(k);
        if (owner < 0 || owner == cc.envOwner) {
            if (owner < 0) cc.envOwner = -1;
            return;
        }
        applyChip(k, owner, c);
    }

    // --------------------------------------------------------------------------- Register recorder
    // Frames whose cycle comes before c. A write dated at the cycle of a frame is included in it: frames only go out
    // once time has moved past them (a later voice event, end of a render slice).
    void captureUntil(uint64_t c) noexcept {
        // A frame goes out once time has moved a sample past it: a step whose tick falls between two samples plays at
        // the sample after it, a fraction of a sample after its frame, and belongs to it (49 Hz at 48 kHz,
        // Argarak's vombot, notes a frame late).
        while (cap.chip >= 0 && cap.next + cap.slack < c) captureFrame();
    }
    // Records the next frame: the registers of the recorded chip, a muted channel at volume 0, the timer effect of
    // each channel, whether R13 was written since the previous frame (on the first frame: whether a channel uses the
    // envelope), the pending Sync command and the DMA state. Frame n is due at start + periodCycles(n, hz).
    void captureFrame() noexcept {
        const size_t k = size_t(cap.chip);
        RegisterFrame& f = cap.frames[cap.count];
        f.reg = regs[k];
        const uint32_t mute = cache[k].mute;
        bool env = false;
        for (int ch = 0; ch < 3; ++ch) {
            Voice& v = chipVoice(cap.chip, ch);
            // A voice cut at this frame (CUT, Cxx: 8 steps of 1 / 48 000 s) is silent in it, as a replay
            // that writes volume 0 at that frame.
            const bool cut = v.on && v.fading() && v.fadeLen <= 8 && !softCut();
            const bool muted = ((mute >> ch) & 1u) != 0 || cut;
            if (muted) f.reg[size_t(8 + ch)] = 0;
            env = env || (f.reg[size_t(8 + ch)] & 0x10) != 0;
            f.fx[size_t(ch)] = muted ? RegisterFrame::Effect{} : captureEffect(v);
            if (f.fx[size_t(ch)].gen == Generator::Fm) {  // the note's period, the steps divide it
                const uint16_t tp = uint16_t(std::clamp<int>(v.tpEff ? v.tpEff : v.tp, 1, 4095));
                f.reg[size_t(2 * ch)] = uint8_t(tp & 0xff);
                f.reg[size_t(2 * ch + 1)] = uint8_t(tp >> 8);
            }
            f.fx[size_t(ch)].restart = f.fx[size_t(ch)].on && (v.fxStart || cap.count == 0);
            v.fxStart = false;
        }
        f.r13 = r13Written[k] || (cap.count == 0 && env);
        r13Written[k] = false;
        f.sync = cap.sync;
        cap.sync = -1;
        const bool steTone = chainOf(studio() ? 0 : int(k)) == ymcore::BoardChain::STE;  // the STE chain
        f.bass = int8_t(steTone ? ymcore::lmc1992Step(toneBass[size_t(studio() ? 0 : k)]) : 0);
        f.treble = int8_t(steTone ? ymcore::lmc1992Step(toneTreble[size_t(studio() ? 0 : k)]) : 0);
        if (lmcOn(int(k))) {  // the machine plays the LMC1992's volumes and mix: record them
            const Lmc& c = lmc[size_t(k)];
            f.lmcMaster = uint8_t(c.master);
            f.lmcLeft = uint8_t(c.left);
            f.lmcRight = uint8_t(c.right);
            f.lmcMix = uint8_t(c.mix);
        }
        if (cap.dma) cap.dma[cap.count] = captureDma();
        if (cap.dmaTracks) cap.dmaTracks[cap.count] = captureDmaTracks();
        ++cap.count;
        cap.next = cap.start + periodCyclesMilli(cap.count, cap.milli);
        if (cap.count >= cap.capacity) cap.chip = -1;  // full: the take stops
    }
    // The DMA voices of the captured chip's STE, track by track: those heard, as captureDma() counts them.
    DmaTracksFrame captureDmaTracks() noexcept {
        DmaTracksFrame f;
        // (the sample tracks of the chip: its DMA track, or the eight of Sample Mix, on an ST too)
        if (studio() || chipDmaTracks(global.mode, global.ste, cap.chip) == 0) return f;
        const bool anySolo = soloed();
        const int v0 = dmaVoice0() + chipFirstDma(global.mode, global.ste, cap.chip);
        for (int i = 0; i < chipDmaTracks(global.mode, global.ste, cap.chip); ++i) {
            const Voice& v = voices[size_t(v0 + i)];
            if (!v.on || v.gen != Generator::Dma) continue;
            if (v.track >= 0 && !heard(v.track, false, anySolo) && !(v.pcmStereo && heard(v.track, true, anySolo)))
                continue;
            DmaFrame& d = f.track[size_t(i)];
            d.on = true;
            d.voices = 1;
            d.restart = v.dmaSerial != cap.trackSerial[size_t(i)];
            cap.trackSerial[size_t(i)] = v.dmaSerial;
            d.slot = v.slot;
            d.start = v.pcmStart;
            d.step = float(v.pcmStep);
            d.gain = float(v.pcmGain);
            d.level = float(v.accent * v.fadeAmt);
        }
        return f;
    }
    // Only one DMA channel: the DMA voice started most recently takes it at its attack and keeps it until
    // its end, the older voices still playing do not come back to it. Voices of muted tracks (or outside solo):
    // silenced.
    DmaFrame captureDma() noexcept {
        DmaFrame d;
        // The STE of the captured chip: its eight DMA voices; a chip without one has no DMA sound.
        if (studio() || !chipIsSte(global.mode, global.ste, cap.chip)) return d;
        const bool anySolo = soloed();
        const Voice* newest = nullptr;
        const Voice* owner = nullptr;
        const int v0 = dmaVoice0() + chipFirstDma(global.mode, global.ste, cap.chip);
        for (int i = v0; i < v0 + chipDmaTracks(global.mode, global.ste, cap.chip); ++i) {
            const Voice& v = voices[size_t(i)];
            if (!v.on || v.gen != Generator::Dma) continue;
            // A stereo sample is heard while one of its sides is.
            if (v.track >= 0 && !heard(v.track, false, anySolo) && !(v.pcmStereo && heard(v.track, true, anySolo)))
                continue;
            ++d.voices;
            if (!newest || v.dmaSerial > newest->dmaSerial) newest = &v;
            if (v.dmaSerial == cap.dmaSerial) owner = &v;
        }
        if (newest && newest->dmaSerial > cap.dmaSerial) {
            owner = newest;
            d.restart = true;
            cap.dmaSerial = newest->dmaSerial;
        }
        if (!owner) return d;  // cap.dmaSerial stays: only a voice started later takes the channel back
        d.on = true;
        d.restart = d.restart || cap.count == 0;
        d.slot = owner->slot;
        d.start = owner->pcmStart;
        d.step = float(owner->pcmStep);
        d.gain = float(owner->pcmGain);
        return d;
    }
    // The timer effect of a chip voice for a recorder frame (RegisterFrame::fx): what the register exports replay.
    RegisterFrame::Effect captureEffect(const Voice& v) const noexcept {
        RegisterFrame::Effect e;
        if (!v.on || !v.timerOn || v.gen == Generator::Chip) return e;  // the sync square: not in the exports
        e.on = true;
        e.gen = v.gen;
        // A SID on the envelope plays it on its high steps: the exports' interrupt writes $10 there.
        e.value = v.gen == Generator::Sid          ? (v.envVolume ? uint8_t(0x10) : v.vol4)
                  : v.gen == Generator::SyncBuzzer ? uint8_t((v.timerB ? v.shapeA : v.shape) & 15)
                  : v.gen == Generator::Fm         ? v.fmLen
                                                   : v.slot;
        if (v.gen == Generator::Fm) {
            e.semis = v.fmSemis;
            for (size_t i = 0; i < v.fmLen; ++i) e.wave[i] = v.fmWave[i];
        }
        // The exports play the SID as its square wave, two interrupts per period: a wave of steps or the Square of the
        // menu gives the timer of the square at the same pitch, not its own, which is sidSteps() / 2 times faster.
        const double steps = v.gen == Generator::Sid ? sidSteps(v) / 2 : 1.0;
        e.timer = v.timerMode == TimerMode::Mfp && steps == 1 ? v.mfpSet : mfpQuantize(timerActualHz(v) / steps);
        if (v.freePeriodB > 0) {  // the Sync Buzzer's Timer B runs: its shape and rate
            e.shapeB = v.shapeB;
            e.hzB = clock().hz() / v.freePeriodB;
        }
        return e;
    }

    // Mute and solo in 3-channel mode, at cycle c: the channel mask of each chip (setVoiceMute) and, for each track
    // with its own output, the copy chip that plays it.
    void updateMutes(uint64_t c) noexcept {
        const bool anySolo = soloed();
        for (int k = 0; k < chipCount(); ++k) {
            // The Player view's cuts: the chip's channels, whatever track plays them.
            uint32_t mask = extraMute | uint32_t(k < 21 ? playerChannels >> (3 * k) & 7u : 0u);
            for (int ch = 0; ch < 3; ++ch) {
                const Voice& v = chipVoice(k, ch);
                if (v.track < 0) continue;
                const TrackMix& m = tracks[size_t(v.track)].mix;
                if (m.mute || (anySolo && !m.solo) || playerOut(v.track)) mask |= 1u << ch;
            }
            if (mask != cache[size_t(k)].mute) {
                chips[size_t(k)].chip().setVoiceMute(mask);
                cache[size_t(k)].mute = mask;
            }
            // Copy of a track: a channel that moves to another track is set to volume 0 in it; the muted track (or
            // outside solo) is cut entirely.
            for (int j = 0; j < 4; ++j) {
                const int tr = chipTrack(global.mode, global.ste, k, j);
                if (!trackOut(tr)) continue;
                for (int ch = 0; ch < 3; ++ch) {
                    const uint8_t want = chipVoice(k, ch).track == tr ? cache[size_t(k)].volume[ch] : 0;
                    if (want != shadowVol[size_t(tr)][size_t(ch)]) {
                        shadowVol[size_t(tr)][size_t(ch)] = want;
                        shadow[size_t(tr)].write(chipCycle(k, c), uint8_t(8 + ch), want);
                    }
                }
                const TrackMix& m = tracks[size_t(tr)].mix;
                const uint32_t own = (m.mute || (anySolo && !m.solo) || playerOut(tr)) ? 7u : 0u;
                if (own != shadowMute[size_t(tr)]) {
                    shadow[size_t(tr)].chip().setVoiceMute(own);
                    shadowMute[size_t(tr)] = own;
                }
            }
        }
    }

    // --------------------------------------------------------------------------------------- Live mixer
    // A solo is on (that of either side of a stereo track apart): the other tracks fall silent.
    bool soloed() const noexcept {
        bool any = false;
        for (int i = 0; i < kTracks; ++i) {
            const TrackMix& m = tracks[size_t(i)].mix;
            any |= m.solo || (m.soloR && sidesApart(i));
        }
        return any;
    }
    // The voices of generator g playing slot k stop at once (its sample was replaced): they leave the buses,
    // and none keeps reading the bytes given before.
    void stopSlot(Generator g, int k) noexcept {
        if (!prepared) return;
        const uint64_t c = eventCycle();
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = voices[size_t(i)];
            if (!v.on || v.gen != g || v.slot != k) continue;
            v.on = false;
            v.pcmL = v.pcmR = 0;
            touch(i, c);
        }
    }
    // The right side of the track has its own fader, mute and solo: a DMA track playing a stereo sample at first,
    // then any DMA track, unless Mono. The other generators are mono: one fader, mute and
    // solo for both sides of their pan (Indus, 31/10/2026 16:56).
    bool trackStereo(int track) const noexcept {
        const TrackParams& t = tracks[size_t(track)];
        return !t.mix.mono && t.patch.generator == Generator::Dma;
    }
    // The right side of a stereo track at its own level, mute and solo: Link off. Linked, Volume, M and S act on both
    // sides (for a stereo sample, M and S were each side's whatever Link).
    bool sidesApart(int track) const noexcept { return trackStereo(track) && !tracks[size_t(track)].mix.link; }
    // A side of the track is heard: not muted, and in the solo if there is one. `right`: the right side of a stereo
    // track apart, the left side (or both) elsewhere.
    bool heard(int track, bool right, bool anySolo) const noexcept {
        if (playerOut(track)) return false;  // cut by the Player view
        const TrackMix& m = tracks[size_t(track)].mix;
        if (right && sidesApart(track)) return !m.muteR && (!anySolo || m.soloR);
        return !m.mute && (!anySolo || m.solo);
    }
    // Level, panning and send of each track: level 0 for a muted track or one outside the solo; the PAN row of the
    // step takes precedence over the mixer; constant-power gains cos and sin of the angle (pan + 1) × π/4.
    void refreshLive() noexcept {
        const bool anySolo = soloed();
        for (int i = 0; i < kTracks; ++i) {
            const TrackMix& m = tracks[size_t(i)].mix;
            live[size_t(i)] = heard(i, false, anySolo) ? std::clamp(m.level, 0.0, 1.0) : 0.0;
            liveR[size_t(i)] = !sidesApart(i)         ? live[size_t(i)]
                               : heard(i, true, anySolo) ? std::clamp(m.levelR, 0.0, 1.0)
                                                         : 0.0;
            const double pan = std::isnan(panStep[size_t(i)]) ? m.pan : panStep[size_t(i)];
            panNow[size_t(i)] = std::clamp(pan, -1.0, 1.0);
            const double ang = (panNow[size_t(i)] + 1) * 0.7853981633974483;
            panL[size_t(i)] = std::cos(ang);
            panR[size_t(i)] = std::sin(ang);
            sendNow[size_t(i)] = std::clamp(std::isnan(stepSend[size_t(i)]) ? m.send : stepSend[size_t(i)], 0.0, 1.0);
            // Before the fader: the voices' contributions hold the level, which the send divides out (down
            // to 1 %, its contributions being nothing at 0).
            if (m.sendPre)
                sendNow[size_t(i)] = live[size_t(i)] > 0 ? sendNow[size_t(i)] / std::max(live[size_t(i)], 0.01) : 0.0;
        }
    }
    // The mixer changed at cycle c: the voices that sound take their new level and panning (3 channels: the mutes of
    // the chip channels, the DMA voices).
    void remix(uint64_t c) noexcept {
        if (studio()) {
            for (int i = 0; i < kVoices; ++i)
                if (voices[size_t(i)].on) touch(i, c);
        } else {
            updateMutes(c);
            for (int i = dmaVoice0(); i < dmaVoice0() + dmaTracks(); ++i)
                if (voices[size_t(i)].on) touch(i, c);
        }
    }

    // ----------------------------------------------------------------------------- Allocation, playing
    // Applies the modified voice outside its render (event at cycle c).
    void touch(int index, uint64_t c) noexcept {
        if (studio() || voices[size_t(index)].gen == Generator::Dma) applyStudio(index, busTick(c));
        else {
            const Voice& v = voices[size_t(index)];
            const bool wasEnv = cache[size_t(v.chip)].envOwner == v.channel;
            applyChip(v.chip, v.channel, c);
            if (!v.on && wasEnv) applyEnvAfterEnd(v.chip, c);
        }
    }

    // Instrument of a note played live (Program Change): 0 for a drum track.
    int liveIns(int track) const noexcept {
        return isDrum(tracks[size_t(track)].patch.generator) ? 0 : program[size_t(track)];
    }
    // Generator of a key played live on a track: that of the instrument chosen by Program Change, or the track's.
    Generator liveGenerator(int track) const noexcept {
        const int gen = laneGen(track, liveIns(track), -1);
        return gen >= 0 ? Generator(gen) : tracks[size_t(track)].patch.generator;
    }
    static bool inChipRange(int note) noexcept { return note >= kPlayLow && note <= kPlayHigh; }
    // Track of a drum pad playing `want`: the focused track when it plays that sound, switched on or
    // off like the keys, else the first active track with that sound, else the first active drum track, else
    // the first track with that sound (3 channels: the Digidrum track), else the focused track (track 1 when it is a
    // DMA track of the 3-channel modes).
    int padTrack(Generator want) const noexcept {
        const int max = trackCount();
        const int focus = std::clamp(global.focusTrack, 0, max - 1);
        if (tracks[size_t(focus)].patch.generator == want) return focus;
        int drum = -1, any = -1;
        for (int i = 0; i < max; ++i) {
            const TrackParams& tp = tracks[size_t(i)];
            const bool on = tp.mix.enabled;
            if (on && tp.patch.generator == want) return i;
            if (on && drum < 0 && isDrum(tp.patch.generator)) drum = i;
            if (any < 0 && tp.patch.generator == want) any = i;
        }
        if (drum >= 0) return drum;
        if (any >= 0) return any;
        return dmaTrack(focus) ? 0 : focus;
    }
    // Instrument of a step (INS row): nullptr for the sound of the track (0, empty slot, no table).
    const Instrument* instrument(int ins) const noexcept {
        if (ins == kAuditionIns) return audition && audition->used ? audition : nullptr;
        if (ins <= 0 || ins > kInstruments || !instruments) return nullptr;
        const Instrument& x = (*instruments)[size_t(ins - 1)];
        return x.used ? &x : nullptr;
    }
    const TrackPatch& lanePatch(int track, int ins) const noexcept {
        const Instrument* x = instrument(ins);
        return x ? x->patch : tracks[size_t(track)].patch;
    }
    const TrackArp& laneArp(int track, int ins) const noexcept {
        const Instrument* x = instrument(ins);
        return x ? x->arp : tracks[size_t(track)].arp;
    }
    // Generator of a sequencer note: that of the GEN row (gen ≥ 0), otherwise that of the instrument, otherwise
    // that of the track (-1). In 3-channel mode, a Digidrum instrument leaves the track its generator: only the
    // Digidrum track plays samples, and it is a drum track, without an INS row.
    int laneGen(int track, int ins, int gen) const noexcept {
        if (gen >= 0) return gen;
        const Instrument* x = instrument(ins);
        if (!x) return -1;
        if (!studio() && x->patch.generator == Generator::Digidrum) return int(tracks[size_t(track)].patch.generator);
        return int(x->patch.generator);
    }

    // Voice of a sequencer track (laneVoice): the voice of the track in 32-channel mode; in 3-channel mode, each chip
    // carries A, B, C then the Digidrum track, which takes the designated channel, like any track set to Digidrum.
    int laneVoice(int track) const noexcept {
        if (studio()) return track;
        const TrackRole r = role(track);
        // A sample track: the DMA voices follow the chips' voices, chip by chip.
        if (r.dma()) return dmaVoice0() + chipFirstDma(global.mode, global.ste, r.chip) + r.dmaRank();
        const int k = chipOfTrack(track), rank = r.slot;
        if (!laneDigi(track)) return k * 3 + std::min(2, rank);
        const int own = laneDigiCh[size_t(track)];
        return k * 3 + (own >= 0 ? own : digiTrackChannel(k));
    }
    // The track plays Digidrum samples on the chip: the chip's Digidrum track, or any track set to Digidrum.
    bool laneDigi(int track) const noexcept {
        return role(track).digi() || tracks[size_t(track)].patch.generator == Generator::Digidrum;
    }
    // ST channel of the Digidrum track of chip k: that of its control line (Hxx), or of the settings.
    int digiTrackChannel(int k) const noexcept {
        const size_t c = size_t(std::clamp(k, 0, kMaxChips - 1));
        const int cmd = digiCmd[c];
        return cmd >= 0 ? std::min(2, cmd) : std::min(2, int(global.digidrumChannel[c]));
    }
    // ST channel of a Digidrum note of chip k that plays sample `slot`: the sample's own, or the track's; a
    // hit of the sequencer on a line with an Hxx of the chip, that Hxx.
    int digiChannelOf(int k, int slot, bool seqHit = false) const noexcept {
        const int own = digiSlots[size_t(std::clamp(slot, 0, kDigidrumSlotsMax - 1))].channel;
        if (seqHit && songRow != 0 && digiHxxRow[size_t(std::clamp(k, 0, kMaxChips - 1))] == songRow)
            return digiTrackChannel(k);
        return own < kDigidrumChannelTrack ? own : digiTrackChannel(k);
    }
    // Sample a Digidrum note plays (as setupVoice picks it): the pad given, the key's pad on the keyboard, the pitch
    // class of the note folded onto the eight pads (`pads`: src's, or those of the step's instrument) for the
    // sequencer.
    static int digiSlotOf(const TrackPatch& src, double note, int givenPad, bool seqHit,
                          const std::array<uint8_t, kDigidrumPads>* pads = nullptr) noexcept {
        const int n = int(std::floor(note));
        const int pad = givenPad >= 0 ? givenPad : !seqHit ? (src.digidrumSlot & 7) : (n % 12 + 12) % 12 % 8;
        return std::min<int>((pads ? *pads : src.digiPads)[size_t(pad & 7)], kDigidrumSlotsMax - 1);
    }
    // The pads a Digidrum note plays: those of the Digidrum instrument named by the INS row of a sequencer hit on a
    // Digidrum track (LaneState::digiKit), otherwise src's.
    const std::array<uint8_t, kDigidrumPads>& digiPadsOf(const TrackPatch& src, VoiceTag tag, int track) const noexcept {
        if (seqVoice(tag, track))
            if (const Instrument* x = instrument(lanes[size_t(track)].digiKit))
                if (x->patch.generator == Generator::Digidrum) return x->patch.digiPads;
        return src.digiPads;
    }
    // Voice reserved for the sequencer during playback: that of an active track (allocVoice of the prototype; in
    // dual chip, each channel is related to the tracks of its chip).
    bool reservedVoice(int index) const noexcept {
        if (!seq.on) return false;
        if (studio()) return index < trackCount() && tracks[size_t(index)].mix.enabled;
        const int k = index / 3;
        for (int j = 0; j < 4 && k < chipCount(); ++j)
            if (const int t = chipTrack(global.mode, global.ste, k, j);
                tracks[size_t(t)].mix.enabled && laneVoice(t) == index)
                return true;
        return false;
    }

    // Keyboard playing: free unreserved channel, then (32-channel) free voices of the manual playing, otherwise the
    // oldest of the unreserved voices, otherwise the oldest of all (voice stealing if everything is reserved).
    int allocVoice(int track) noexcept {
        int first = 0, count = kLaneVoices;
        if (!studio()) {
            first = chipOfTrack(track) * 3;
            count = 3;
        }
        int old = -1, oldAny = -1, echo = -1;
        auto repeat = [&](int i) {  // a repeat of the echo gives way before a note
            const Voice& v = voices[size_t(i)];
            if (v.tag == VoiceTag::Echo && (echo < 0 || v.age < voices[size_t(echo)].age)) echo = i;
        };
        for (int i = first; i < first + count; ++i) {
            const Voice& v = voices[size_t(i)];
            if (oldAny < 0 || v.age < voices[size_t(oldAny)].age) oldAny = i;
            if (reservedVoice(i)) continue;
            if (!v.on) return i;
            repeat(i);
            if (old < 0 || v.age < voices[size_t(old)].age) old = i;
        }
        if (studio())
            for (int i = kLaneVoices + kChordVoices; i < kVoices; ++i) {
                if (!voices[size_t(i)].on) return i;
                repeat(i);
            }
        return echo >= 0 ? echo : old >= 0 ? old : oldAny;
    }

    // Note played live (keyboard, MIDI or keyboard arpeggio) at cycle c, one voice on each track that plays it: the
    // focused track, switched on or off, since it is the track being edited and the one the ADSR curve follows (the
    // prototype sent the keys of a switched-off focused track to every active track, which played track 1's square
    // while another track's sound was being set up: Indus, 01/11/2026 18:06-18:13); with Layer, every active
    // track besides. `only` ≥ 0: this track alone (routing by channel), active or not.
    void trigger(int note, int velocity, VoiceTag tag, uint64_t c, int only = -1) noexcept {
        const double velLvl = global.velocity == VelocityMode::Off ? 1.0 : std::clamp(double(velocity) / 127, 0.05, 1.0);
        const int max = trackCount();
        if (only >= max) return;
        std::array<int, kTracks> layers{};
        int nl = 0;
        const int focus = global.focusTrack;
        const bool focused = focus >= 0 && focus < max;
        if (only >= 0) {
            layers[size_t(nl++)] = only;
        } else {
            if (focused) layers[size_t(nl++)] = focus;
            if (global.layer || !focused)
                for (int i = 0; i < max; ++i)
                    if (i != focus && tracks[size_t(i)].mix.enabled) layers[size_t(nl++)] = i;
        }
        if (nl == 0) layers[size_t(nl++)] = std::clamp(focus, 0, max - 1);  // no active track: focused track
        // Out of the chip's range (B0 to C9), a key sounds on the drum tracks alone, as on the on-screen keyboard.
        if (tag == VoiceTag::Manual && !inChipRange(note)) {
            int kept = 0;
            for (int l = 0; l < nl; ++l)
                if (isDrum(liveGenerator(layers[size_t(l)]))) layers[size_t(kept++)] = layers[size_t(l)];
            if ((nl = kept) == 0) return;
        }

        // 3-channel, or monophonic track: the previous notes of the track are released, and the new one glides from the
        // held one (Glide). In the 3-channel modes every melodic YM track is monophonic and glides (Indus,
        // 03/11/2026 21:33-21:34): the chip's tone period slides at the VBL rate, as the SLD row does; the
        // percussion and DMA tracks start each note again.
        std::array<int, kTracks> glideFrom{};
        glideFrom.fill(-1);
        for (int l = 0; l < nl; ++l) {
            const int ci = layers[size_t(l)];
            const bool mono = lanePatch(ci, liveIns(ci)).mono;
            if (studio() && !mono) continue;
            int prev = -1;
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.track != ci || v.tag != tag || v.note == note) continue;
                if (prev < 0 || v.age > voices[size_t(prev)].age) prev = i;
                relVoice(v, 64, c);
                touch(i, c);
            }
            // 3-channel modes: the keys and the MIDI notes glide, unless Glide is 0 (each note starting again as
            // before); the keyboard arpeggio steps from note to note.
            const bool glides = studio() ? mono
                                         : tag == VoiceTag::Manual && lanePatch(ci, liveIns(ci)).glideMs > 0 &&
                                               !isDrum(liveGenerator(ci)) && !dmaTrack(ci);
            if (prev >= 0 && glides) glideFrom[size_t(l)] = prev;
        }
        for (int l = 0; l < nl; ++l) {
            const int ci = layers[size_t(l)];
            const TrackParams& tp = tracks[size_t(ci)];
            // Instrument chosen by Program Change: sound, volume and generator, like a step whose INS row
            // names it (laneTrigger); role, level and panning stay those of the track.
            const int ins = padGen >= 0 ? 0 : liveIns(ci);  // a drum pad plays the track's own settings
            const Instrument* x = instrument(ins);
            const TrackPatch& src = x ? x->patch : tp.patch;
            const int gen = padGen >= 0 ? padGen : laneGen(ci, ins, -1);
            const Generator g = gen >= 0 ? Generator(gen) : tp.patch.generator;
            int index;
            const bool dma3 = dmaTrack(ci);
            if (dma3) {
                index = laneVoice(ci);  // DMA track: its voice
            } else if (!studio() && g == Generator::Digidrum) {
                const int k = chipOfTrack(ci);
                index = k * 3 + digiChannelOf(k,
                                              digiSlotOf(src, note, padSlot,
                                                         tag == VoiceTag::Sequencer || tag == VoiceTag::Chord),
                                              tag == VoiceTag::Sequencer);
            } else {
                index = allocVoice(ci);
            }
            Voice& v = voices[size_t(index)];
            if (!studio() && !dma3) {
                v.chip = index / 3;
                v.channel = index % 3;
            }
            // Velocity: audio gain in 32-channel mode (accent), 4-bit volume in 3-channel mode with the level of the
            // track (prototype), or 4-bit volume everywhere; the 4-bit volume is the nearest level in decibels. A DMA voice has no 4-bit volume: audio gain, the level
            // of the track coming from the mixer.
            const bool dma = dma3 || (studio() && global.ste && g == Generator::Dma);
            int vol = src.volume;
            double level = studio() || dma ? velLvl : std::clamp(tp.mix.level, 0.0, 1.0) * velLvl;
            if (studio() && global.velocity == VelocityMode::Volume && !dma) {
                vol = attenuated(vol, velLvl);
                level = 1;
            }
            // Legato: the pitch the held note had reached, read first, the new note taking its voice in the 3-channel
            // modes.
            const int from = glideFrom[size_t(l)];
            const bool held = from >= 0 && voices[size_t(from)].on;
            const double fromHz = held ? voices[size_t(from)].fCur : 0.0;
            setupVoice(v, note, vol, tag, ci, level, c, gen, 1, x ? &x->patch : nullptr);
            v.ins = uint16_t(x ? ins : 0);
            if (held) {
                if (from != index) {  // the held note stops, the new one starts from its pitch
                    Voice& f = voices[size_t(from)];
                    f.on = false;
                    touch(from, c);
                }
                if (fromHz > 0) v.fCur = fromHz;
                slideTo(v, note, std::max(1.0, std::floor(hostRate() * src.glideMs / 1000.0)), c);  // Glide
            }
            touch(index, c);
        }
        if (!studio()) updateMutes(c);
    }

    // Stops every voice of one tag: its release (relVoice, a fade of 32 steps without an ADSR release), or with `hard`
    // a fade of 8 steps that also cuts the voices already in their release stage.
    void killTag(VoiceTag tag, bool hard, uint64_t c) noexcept {
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = voices[size_t(i)];
            if (!v.on || v.tag != tag || v.fading() || (!hard && v.stage == 4)) continue;
            if (hard) hardFade(v, 8, c);
            else relVoice(v, 32, c);
            touch(i, c);
        }
    }

    // ------------------------------------------------------------------------------------- Echo of the notes
    // A note whose sound has its echo on is played again `repeats` times, one division of the tempo apart: repeat k
    // starts k periods after the note and is released k periods after it, with the sound, the generator and the
    // drum transposition of the note, at the level of `k × drop` steps of the 4-bit volume lower, on the target track.
    // 3 channels: the repeat takes the channel of the note (that of the target track if there is one) only if it plays
    // no note of its own (off, an earlier repeat, or a note being released); otherwise it is skipped, and a new note
    // always takes a channel back from a repeat. 16 to 64 channels: a free voice of the pool, otherwise the oldest
    // repeat.
    uint64_t hostNow() const noexcept { return rOut ? rStart + rI : samples; }
    // Host sample of repeat k: k periods after `from` (the attack or the release of the note), rounded up.
    static uint64_t echoAt(uint64_t from, const EchoNote& e, int k) noexcept {
        return from + uint64_t(std::ceil(double(k) * e.period));
    }
    void echoAttack(Voice& v, const TrackPatch& src, const TrackPatch* patch, int track, double note, int vol,
                    double level, int gen, double drumTr, uint64_t c) noexcept {
        const TrackEcho& x = src.echo;
        // A Sync Buzzer in 3 channels has no echo (ninth DAW test, item 115): its level is the hardware
        // envelope that the channels share, which a repeat would restart at full level, whatever its Drop.
        if (!studio() && (gen >= 0 ? Generator(gen) : src.generator) == Generator::SyncBuzzer) return;
        const int drop = std::clamp<int>(x.drop, 0, kEchoDropMax);
        // A repeat 15 steps down or more would be silent: the repeats stop before.
        const int repeats = std::min(std::clamp<int>(x.repeats, 1, kEchoRepeatsMax), drop > 0 ? 14 / drop : 99);
        if (repeats <= 0) return;
        EchoNote* e = nullptr;
        for (EchoNote& f : echoes)
            if (!f.id) {
                e = &f;
                break;
            }
        if (!e) {  // all taken: the oldest note gives up its repeats (those playing are released)
            e = &*std::min_element(echoes.begin(), echoes.end(),
                                   [](const EchoNote& a, const EchoNote& b) { return a.start < b.start; });
            echoCut(*e, c);
        }
        *e = EchoNote{};
        if (++echoSerial == 0) ++echoSerial;
        e->id = echoSerial;
        e->src = track;
        e->dst = x.target >= 0 && x.target < trackCount() ? int(x.target) : track;
        if (patch && instruments) {  // instrument of the note: its sound is looked up again at each repeat
            // Its place in the bank from the address, checked, instead of a walk over the 4096 instruments on the
            // audio thread.
            const auto first = reinterpret_cast<uintptr_t>(&(*instruments)[0].patch);
            const auto at = reinterpret_cast<uintptr_t>(patch);
            if (at >= first) {
                const uintptr_t k = (at - first) / sizeof(Instrument);
                if (k < uintptr_t(kInstruments) && &(*instruments)[size_t(k)].patch == patch) e->ins = int(k) + 1;
            }
        }
        e->gen = gen;
        e->slot = padSlot;
        e->tab = v.bankTab;
        e->sub = v.volSub;
        e->vol = vol;
        e->voice = int(&v - voices.data());
        e->note = note;
        e->level = level;
        e->drumTr = drumTr;
        e->start = hostNow();
        const double beats = kDelayDivisionBeats[std::min<size_t>(x.division, kDelayDivisionBeats.size() - 1)];
        e->period = std::max(1.0, 60 / seqBpm() * beats * hostRate());
        e->repeats = repeats;
        e->drop = drop;
        v.echoId = e->id;
        echoDue = std::min(echoDue, e->start + kEchoPoll);
    }
    // The note of the voice is released, cut or replaced: its repeats will be released as far from theirs.
    void echoRelease(Voice& v) noexcept {
        if (!v.echoId || v.tag == VoiceTag::Echo) return;
        for (EchoNote& e : echoes)
            if (e.id == v.echoId && e.end == kNever) e.end = std::max(e.start, hostNow());
        v.echoId = 0;
    }
    // Attack of repeat k at cycle c, on the voice chosen by the rules above. Its gain is the level of 4-bit volume
    // 15 − k × drop relative to volume 15 (`down`), so the repeat sounds k × drop volume steps lower.
    void echoPlay(const EchoNote& e, int k, uint64_t c) noexcept {
        const Instrument* x = instrument(e.ins);
        const TrackPatch& src = x ? x->patch : tracks[size_t(e.src)].patch;
        const Generator g = e.gen >= 0 ? Generator(e.gen) : src.generator;
        int vi = -1;
        if (studio()) {
            int old = -1;
            for (int i = kLaneVoices + kChordVoices; i < kVoices && vi < 0; ++i) {
                const Voice& v = voices[size_t(i)];
                if (!v.on) vi = i;
                else if (v.tag == VoiceTag::Echo && (old < 0 || v.age < voices[size_t(old)].age)) old = i;
            }
            if (vi < 0) vi = old;
            if (vi < 0) return;
        } else {
            // The channel of the note (keyboard: the one it was given), or that of the target track.
            const int chip = chipOfTrack(e.dst);
            if (e.dst == e.src && e.voice < dmaVoice0() + dmaTracks()) vi = e.voice;
            else if (!dmaTrack(e.dst) && g == Generator::Digidrum)
                vi = chip * 3 + digiChannelOf(chip, digiSlotOf(x ? x->patch : tracks[size_t(e.dst)].patch, e.note, e.slot,
                                                               false));
            else vi = laneVoice(e.dst);
            const Voice& v = voices[size_t(vi)];
            if (v.on && v.tag != VoiceTag::Echo && !v.fading() && v.stage != 4) return;  // a note of its own
        }
        Voice& v = voices[size_t(vi)];
        if (!studio() && !dmaTrack(e.dst)) {
            v.chip = vi / 3;
            v.channel = vi % 3;
        }
        const double down = tab1[size_t(2 * (15 - k * e.drop) + 1)] / tab1[31];
        padSlot = e.slot;
        echoTab = e.tab;
        echoSub = e.sub;
        setupVoice(v, e.note, e.vol, VoiceTag::Echo, e.dst, e.level * down, c, e.gen, e.drumTr,
                   x ? &x->patch : nullptr);
        v.ins = uint16_t(x ? e.ins : 0);
        padSlot = -1;
        echoTab = 0;
        echoSub = 0;
        v.echoId = e.id;
        v.echoRep = uint8_t(k);
        touch(vi, c);
        if (!studio()) updateMutes(c);
    }
    // Release of repeat k, on whichever voice still plays it.
    void echoStop(const EchoNote& e, int k, uint64_t c) noexcept {
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = voices[size_t(i)];
            if (!v.on || v.tag != VoiceTag::Echo || v.echoId != e.id || v.echoRep != k) continue;
            relVoice(v, 32, c);
            touch(i, c);
        }
    }
    // The repeats of the note stop: those playing are released.
    void echoCut(EchoNote& e, uint64_t c) noexcept {
        for (int k = e.nextOff; k < e.nextOn; ++k) echoStop(e, k, c);
        e.id = 0;
    }
    // Forgets every pending echo (panic, YM Player start, reset); the voices already sounding are left alone.
    void echoClear() noexcept {
        echoes.fill(EchoNote{});
        echoDue = kNever;
    }
    // At the sample echoDue of the render: attacks and releases due, end of the notes that stopped by themselves (end
    // of a drum, of a fade) or that another note replaced.
    void echoRun() noexcept {
        const uint64_t now = hostNow();
        bool caught = false;
        uint64_t c = 0;
        auto cycle = [&] {
            if (!caught) {
                lanesCatchUp();
                c = at();
                caught = true;
            }
            return c;
        };
        uint64_t due = kNever;
        for (EchoNote& e : echoes) {
            if (!e.id) continue;
            if (e.end == kNever) {
                const Voice& s = voices[size_t(e.voice)];
                if (!s.on || s.echoId != e.id || s.tag == VoiceTag::Echo) e.end = std::max(e.start, now);
            }
            while (e.nextOn <= e.repeats && echoAt(e.start, e, e.nextOn) <= now) echoPlay(e, e.nextOn++, cycle());
            while (e.end != kNever && e.nextOff < e.nextOn && echoAt(e.end, e, e.nextOff) <= now)
                echoStop(e, e.nextOff++, cycle());
            if (e.nextOff > e.repeats) {
                e.id = 0;
                continue;
            }
            if (e.nextOn <= e.repeats) due = std::min(due, echoAt(e.start, e, e.nextOn));
            if (e.end == kNever) due = std::min(due, now + kEchoPoll);
            else if (e.nextOff < e.nextOn) due = std::min(due, echoAt(e.end, e, e.nextOff));
        }
        echoDue = due;
    }

    // Modulation carried from one note of an arpeggio to the next, like the envelope (grabEnv / putEnv): the
    // table, the vibrato, the LFO, the cadence of the frames and the chained instrument go on instead of
    // restarting at each note (at 50 Hz, the rate of the frames, the table stayed on its first step). The first frame
    // of the new note, at once, plays the step that sounded with the new pitch.
    struct ModCarry {
        bool on = false, chain = false;
        int track = -1, pos = 0, frm = 0;
        std::array<int, 2> rowPos{}, rowFrm{};  // NSE and VOL rows running on their own: step and frame
        uint8_t bankTab = 0;  // the pitch table of the bank and where it is
        int bankPos = 0, bankFrm = 0;
        double vib = 0;
        std::array<double, kLfos> lfo{}, lfoRand{};
        uint64_t vblStart = 0, vblIndex = 0, tick0 = 0;
        uint32_t vblMilli = 50000;
        uint16_t linked = 0;
    };
    // Modulation of the outgoing note at cycle c; none (on = false) for a note released or fading, without VBL
    // frames, or a drum.
    static ModCarry grabMod(const Voice& v, uint64_t c) noexcept {
        ModCarry m;
        if (!v.on || v.fading() || v.stage == 4 || !v.vblOn || v.frames || isDrum(v.gen)) return m;
        const bool due = v.nextVbl <= c;  // frame of cycle c not played yet: the new note plays it
        if (!due && v.vblIndex == 0) return m;  // VBL rate just changed: the table restarts
        m.on = true;
        m.track = v.track;
        m.vblStart = v.vblStart;
        m.tick0 = v.tick0;
        m.vblMilli = v.vblMilli;
        m.linked = v.linked;
        m.chain = due && v.chainNext;
        m.pos = due ? v.ornPos : v.ornPrevPos;  // otherwise the new note plays the last frame again
        m.frm = due ? v.ornFrm : v.ornPrevFrm;
        m.rowPos = due ? v.ornRowPos : v.ornRowPrevPos;
        m.rowFrm = due ? v.ornRowFrm : v.ornRowPrevFrm;
        m.bankTab = v.bankTab;
        m.bankPos = due ? v.bankPos : v.bankPrevPos;
        m.bankFrm = due ? v.bankFrm : v.bankPrevFrm;
        m.vib = due ? v.vibPhase : v.vibPrev;
        for (size_t j = 0; j < size_t(kLfos); ++j) {
            m.lfo[j] = due ? v.lfo[j].phase : v.lfo[j].prev;
            m.lfoRand[j] = due ? v.lfo[j].rand : v.lfo[j].randPrev;
        }
        m.vblIndex = due ? v.vblIndex : v.vblIndex - 1;
        return m;
    }
    // Hands it to the new note if it is on the same track; its next frame is due at once (cycle c).
    bool putMod(Voice& v, const ModCarry& m, uint64_t c) noexcept {
        if (!m.on || !v.on || v.track != m.track || !v.vblOn || v.frames || isDrum(v.gen)) return false;
        if (m.linked) {
            v.link = m.linked;
            relink(v, c);
        }
        v.ornPos = m.pos;
        v.ornFrm = m.frm;
        v.ornRowPos = m.rowPos;
        v.ornRowFrm = m.rowFrm;
        if (v.bankTab == m.bankTab) {  // the same table of the bank: where it is
            v.bankPos = m.bankPos;
            v.bankFrm = m.bankFrm;
        }
        v.vibPhase = m.vib;
        for (size_t j = 0; j < size_t(kLfos); ++j) {
            v.lfo[j].phase = m.lfo[j];
            v.lfo[j].rand = m.lfoRand[j];
        }
        v.chainNext = m.chain;
        v.vblMilli = m.vblMilli;
        v.vblStart = m.vblStart;
        v.vblIndex = m.vblIndex;
        v.nextVbl = c;
        v.tick0 = m.tick0;  // its frames are the outgoing note's: a cycle on Free run where they are
        chipVibFree(v);
        return true;
    }

    // --------------------------------------------------------------------------------- Keyboard arpeggio
    // Arpeggio of the focused track, or of the instrument chosen by Program Change.
    bool arpEnabled() const noexcept {
        const int f = std::clamp(global.focusTrack, 0, kTracks - 1);
        return arpSettings().on && !isDrum(tracks[size_t(f)].patch.generator);
    }
    const TrackArp& arpSettings() const noexcept {
        const int f = std::clamp(global.focusTrack, 0, kTracks - 1);
        return laneArp(f, liveIns(f));
    }
    // A keyboard arpeggio note is still in its ADSR release (not yet fading out).
    bool arpReleasing() const noexcept {
        for (const Voice& v : voices)
            if (v.on && v.tag == VoiceTag::Arp && v.stage == 4 && !v.fading()) return true;
        return false;
    }
    // Polyphonic arpeggio (24/10/2026): the arpeggio is one note per key pressed (or MIDI note), not one per
    // step (Indus, 20:33): its envelope runs on from step to step (the prototype's grabEnv / putEnv), and each key
    // pressed starts a note of its own from the attack. In 16 to 64 channels, on a track whose Voicing is Polyphonic,
    // the note before then goes on to its release while the new one plays; keys up, the last note walks on through the
    // arpeggio during its release (19:32), the notes before it ending theirs at their pitch. Otherwise (Monophonic,
    // 3-channel modes) the note before is cut.
    bool arpPoly() const noexcept {
        const int f = std::clamp(global.focusTrack, 0, kTracks - 1);
        return studio() && !lanePatch(f, liveIns(f)).mono;
    }
    // Arpeggios played on the half pulses (48 per quarter note, arpPulse): those of the MIDI clock, or of the
    // host's position when synced to the tempo while it plays in Host sync. Otherwise a phase at the cadence
    // of arpRate.
    bool arpOnPulses() const noexcept {
        return global.arpClock == ArpClock::MidiClock ||
               (global.arpClock == ArpClock::Tempo && global.seqClock == SeqClock::Host && host.playing);
    }
    // Cadence in Hz of an arpeggio: its Rate, or synced to the tempo, one step per division.
    double arpRate(double rateHz) const noexcept {
        if (global.arpClock != ArpClock::Tempo) return rateHz;
        return seqBpm() * 48 / 60 / std::max<int>(1, global.arpDivision);
    }
    // One step of the keyboard arpeggio at cycle c. Table: the last held note plus the offset of the next step.
    // Other modes: the held notes (sorted by pitch, except Order) over 1 to 4 octaves (above, below or around them),
    // walked in the order of the mode (arpOrder). Keys up and the last note in its release: the step only
    // retunes it (in a polyphonic arpeggio, arpPoly, the newest note only). Otherwise the step is set out (arpSched:
    // its swing, ratchet, gate and volume) and its first note played when the step begins.
    void arpTick(uint64_t c) noexcept {
        const TrackArp& a = arpSettings();
        if (!a.latch && arp.latched) {  // Latch off: the notes without their key leave
            int w = 0;
            for (int i = 0; i < heldCount; ++i)
                if (arp.down[heldList[size_t(i)]]) heldList[size_t(w++)] = heldList[size_t(i)];
            heldCount = w;
            arp.latched = false;
            if (heldCount == 0) {
                killTag(VoiceTag::Arp, false, c);
                arp.sched.active = false;
            }
        }
        const bool rel = heldCount == 0 && arpReleasing();
        std::array<int, 128> held{};
        int nh = 0;
        if (heldCount > 0)
            for (int i = 0; i < heldCount; ++i) held[size_t(nh++)] = heldList[size_t(i)];
        else if (rel && arp.lastSrc >= 0)
            held[size_t(nh++)] = arp.lastSrc;
        if (nh == 0) return;
        if (arp.idx < 0) arp.steps = -1;  // the arpeggio starts again
        ++arp.steps;
        const int len = std::clamp<int>(a.length, 1, kArpSteps);
        int n = 0, srcNote = 0;
        if (a.mode == ArpMode::Table) {
            arp.idx = (arp.idx + 1) % len;
            arp.cur = arp.idx;
            srcNote = held[size_t(nh - 1)];
            n = srcNote + a.table[size_t(arp.idx)];
        } else {
            std::array<int, 128> sorted{};
            for (int i = 0; i < nh; ++i) sorted[size_t(i)] = held[size_t(i)];
            if (a.mode != ArpMode::Order)  // insertion sort (stable, without allocation, order of pressing on a tie)
                for (int i = 1; i < nh; ++i) {
                    const int x = sorted[size_t(i)];
                    int j = i;
                    for (; j > 0 && sorted[size_t(j - 1)] > x; --j) sorted[size_t(j)] = sorted[size_t(j - 1)];
                    sorted[size_t(j)] = x;
                }
            const int oct = std::clamp<int>(a.octaves, 1, kArpOctavesMax);
            const int k = arpOrder(a.mode, nh * oct, arp.idx, arp.dir, [this] { return arpRng.next(); });
            n = sorted[size_t(k % nh)] + 12 * arpOctaveShift(a.octDir, oct, k / nh);
            srcNote = sorted[size_t(k % nh)];
            arp.cur = arp.steps % len;
        }
        arp.lastSrc = srcNote;
        if (rel) {  // release: only the pitch changes
            arp.sched.active = false;
            uint64_t last = 0;  // polyphonic: the newest note, the others keep their pitch
            if (arpPoly())
                for (const Voice& v : voices)
                    if (v.on && v.tag == VoiceTag::Arp && v.stage == 4 && !v.fading()) last = std::max(last, v.age);
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (v.on && v.tag == VoiceTag::Arp && v.stage == 4 && !v.fading() && v.age >= last) {
                    retune(v, n, c);
                    touch(i, c);
                }
            }
            return;
        }
        const int step = arp.cur;
        const int vel = heldVel[size_t(std::clamp(srcNote, 0, 127))];
        ArpSched& sc = arp.sched;
        // The step before ends where this one starts: a note still before its gate is let go on time.
        if (sc.active && sc.open) arpGateOff(c);
        sc.active = true;
        sc.open = false;
        sc.next = 0;
        sc.count = std::clamp<int>(a.ratchet[size_t(step)], 1, kArpRatchetMax);
        sc.gate = std::clamp<int>(a.gate[size_t(step)], kArpGateMin, 100) / 100.0;
        sc.start = arpSwing(a, arp.steps);
        sc.note = n;
        const int vol = std::min<int>(a.vol[size_t(step)], 15);
        sc.vel = vol == 0 ? 0 : std::max(1, (vel > 0 ? vel : 100) * vol / 15);
    }

    // Swing of step `steps`: the odd steps (the 2nd, the 4th...) start `swing` % of a step late, while the
    // arpeggio follows the tempo or the MIDI clock.
    double arpSwing(const TrackArp& a, int steps) const noexcept {
        if (global.arpClock == ArpClock::Hz || steps % 2 == 0) return 0;
        return std::min<int>(a.swing, kArpSwingMax) / 100.0;
    }

    // The keyboard arpeggio's notes still before their gate are let go.
    void arpGateOff(uint64_t c) noexcept {
        arp.sched.open = false;
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = voices[size_t(i)];
            if (!v.on || v.tag != VoiceTag::Arp || v.fading() || v.stage == 4) continue;
            relVoice(v, 32, c);
            touch(i, c);
        }
    }

    // The events of the keyboard arpeggio's step due at `phase` (0 to 1 of the step): its notes (the first
    // carries the envelope of the step before, as before; a ratchet note starts from the attack) and their gates.
    void arpRun(double phase, uint64_t c) noexcept {
        ArpSched& sc = arp.sched;
        while (sc.active) {
            if (sc.open && sc.gate < 1 && sc.next > 0 && sc.offAt(sc.next - 1) <= phase + 1e-9) {
                arpGateOff(c);
                continue;
            }
            if (sc.next >= sc.count || sc.at(sc.next) > phase + 1e-9) break;
            arpNoteOn(sc.next++ == 0, c);
            sc.open = sc.vel > 0;
            if (sc.next >= sc.count && (sc.gate >= 1 || sc.vel == 0)) sc.active = false;
        }
        if (sc.active && sc.next >= sc.count && !sc.open) sc.active = false;
    }

    // A note of the keyboard arpeggio's step (arpSched): the first of the step (`first`) carries the envelope and the
    // modulation of the note before (grabEnv / putEnv) until a key is pressed: a new note, from the attack.
    // The note before is cut (a fade of 8 steps); in a polyphonic arpeggio, the notes before in their
    // release end it, and the note of the keys pressed before goes on to its release when a key is pressed. Volume 0:
    // the step is silent.
    void arpNoteOn(bool first, uint64_t c) noexcept {
        const ArpSched& sc = arp.sched;
        const bool poly = arpPoly();
        const bool fresh = first && std::exchange(arp.fresh, false);
        bool haveEnv = false;
        uint8_t envStage = 0;
        double envVal = 0;
        ModCarry mod;
        if (first && !fresh)
            for (const Voice& v : voices)
                if (v.on && v.tag == VoiceTag::Arp && !v.fading() && v.stage != 4) {
                    if (v.adsrOn) {
                        haveEnv = true;
                        envStage = v.stage;
                        envVal = adsrAt(v, c);
                    }
                    mod = grabMod(v, c);
                    break;
                }
        if (poly && fresh) killTag(VoiceTag::Arp, false, c);
        else if (poly)
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.tag != VoiceTag::Arp || v.fading() || v.stage == 4) continue;
                hardFade(v, 8, c);
                touch(i, c);
            }
        else killTag(VoiceTag::Arp, true, c);
        if (sc.vel == 0) return;
        const uint64_t born = stamp;  // the voices of this step: those attacked from now on
        trigger(int(sc.note), sc.vel, VoiceTag::Arp, c, arp.track);
        if (haveEnv || mod.on)
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.tag != VoiceTag::Arp || v.fading() || v.age < born) continue;
                bool put = false;
                if (haveEnv && v.adsrOn && envStage != 4) {
                    enterStage(v, envStage, envVal, c);
                    put = true;
                }
                put |= putMod(v, mod, c);
                if (put) touch(i, c);
            }
    }

    // -------------------------------------------------------------------------------------------- Events
    // One queued event (notes, controllers, transport, previews, mixer), applied at cycle c of the sample it arrived
    // on; the render loop has already flushed the audio before that sample.
    void applyEvent(const Event& e, uint64_t c) noexcept {
        switch (e.type) {
        case EventType::NoteOn: {
            const int note = e.a, vel = e.b, only = e.track;
            mpeNoteCh = int(e.value);  // MPE member channel, for the voices this note attacks now
            if (only >= 0 && only != std::clamp(global.focusTrack, 0, kTracks - 1)) {
                trigger(note, vel, VoiceTag::Manual, c, only);  // routing by channel: track not focused, no arpeggio
                mpeNoteCh = 0;
                break;
            }
            if (arpEnabled() && !inChipRange(note)) {  // the arpeggio plays a melodic track: out of its range
                mpeNoteCh = 0;
                break;
            }
            // Latch: the first key pressed while none is down starts a new chord.
            if (arpEnabled() && arpSettings().latch && arp.latched &&
                std::none_of(arp.down.begin(), arp.down.end(), [](bool d) { return d; })) {
                heldCount = 0;
                arp.latched = false;
            }
            arp.down[size_t(note)] = true;
            bool already = false;
            for (int i = 0; i < heldCount; ++i) already |= heldList[size_t(i)] == note;
            heldVel[size_t(note)] = vel;
            heldSrc[size_t(note)] = int8_t(only);
            arp.track = only;
            if (arpEnabled()) {
                mpeNoteCh = 0;        // the arpeggio's notes have no MPE channel
                if (already) return;  // already held: the arpeggio does not change
                // The arpeggio restarts from the beginning when a note is added; without Key sync, it keeps
                // its place (and its first note when nothing was held).
                if (arpSettings().keySync || heldCount == 0) arp.idx = -1;
                arp.fresh = true;     // a note of its own, from the attack
            } else {
                trigger(note, vel, VoiceTag::Manual, c, only);  // MIDI: a note already held is played again
                mpeNoteCh = 0;
            }
            if (!already && heldCount < 128) heldList[size_t(heldCount++)] = uint8_t(note);
            break;
        }
        case EventType::NoteOff: {
            const int note = e.a, only = e.track, ch = int(e.value);  // ch: MPE member channel, its note only
            // The key leaves the arpeggio when the channel that holds it releases it, even if another track has been
            // focused since (otherwise it would stay held for good).
            if (only < 0 || only == heldSrc[size_t(note)]) arp.down[size_t(note)] = false;
            if (arpEnabled() && arpSettings().latch && (only < 0 || only == heldSrc[size_t(note)])) {
                arp.latched = true;  // Latch: the note stays in the arpeggio
            } else if (only < 0 || only == heldSrc[size_t(note)]) {
                int w = 0;
                for (int i = 0; i < heldCount; ++i)
                    if (heldList[size_t(i)] != note) heldList[size_t(w++)] = heldList[size_t(i)];
                heldCount = w;
                if (arpEnabled() && heldCount == 0) {
                    killTag(VoiceTag::Arp, false, c);
                    arp.sched.active = false;
                }
            }
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (ch && v.mpeCh != ch) continue;
                // Digidrum in sustain loop: the loop stops, the sample plays to the end.
                if (v.on && v.looping && v.note == note && v.tag == VoiceTag::Manual && (only < 0 || v.track == only))
                    v.looping = false;
                // A drum plays to its end, unless a Chipdrum hit has a release.
                if (!v.on || v.note != note || v.tag != VoiceTag::Manual || v.fading() ||
                    (isDrum(v.gen) && drumRelMs(v) <= 0))
                    continue;
                if (only >= 0 && v.track != only) continue;
                if (v.stage != 4) relVoice(v, 64, c);
                touch(i, c);
            }
            break;
        }
        case EventType::DrumPad: {  // a drum pad of a MIDI controller
            const int k = e.a % kDrumSlots;
            padGen = int(e.a < kDrumSlots ? Generator::Chipdrum : Generator::Digidrum);
            padSlot = k;
            trigger(kPadNote + k, e.b, VoiceTag::Manual, c, e.track >= 0 ? int(e.track) : padTrack(Generator(padGen)));
            padGen = padSlot = -1;
            break;
        }
        case EventType::DrumPadOff:  // the sustain loop of a Digidrum ends, the sample plays to its end
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.tag != VoiceTag::Manual || v.note != kPadNote + e.a % kDrumSlots) continue;
                if (v.looping && v.gen == Generator::Digidrum && e.a >= kDrumSlots) v.looping = false;
                // A Chipdrum pad let go: the hit's release.
                if (e.a < kDrumSlots && drumRelMs(v) > 0 && !v.fading()) {
                    drumRelease(v, c);
                    touch(i, c);
                }
            }
            break;
        case EventType::Program:
            for (int t = 0; t < kTracks; ++t)
                if (e.track < 0 || e.track == t) program[size_t(t)] = uint8_t(e.a);
            break;
        case EventType::Bend: {
            const std::array<double, kTracks> was = bend;
            for (int t = 0; t < kTracks; ++t)
                if (e.track < 0 || e.track == t) bend[size_t(t)] = e.value;
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || (e.track >= 0 && v.track != e.track)) continue;
                if (global.bendTarget != BendTarget::Pitch) {  // volume or envelope: at the next frame
                    if (expressive(v)) startFrames(v, c);
                    continue;
                }
                bendVoice(v, v.track >= 0 ? bend[size_t(v.track)] - was[size_t(v.track)] : 0.0, c);
                touch(i, c);
            }
            break;
        }
        case EventType::Wheel:
            for (int t = 0; t < kTracks; ++t)
                if (e.track < 0 || e.track == t) wheel[size_t(t)] = std::max(0.0, e.value);
            for (Voice& v : voices)
                if (v.on && (e.track < 0 || v.track == e.track) && expressive(v)) startFrames(v, c);
            break;
        // MIDI expression, at the next VBL frame of the voices it moves.
        case EventType::Pressure:
            for (int t = 0; t < kTracks; ++t)
                if (e.track < 0 || e.track == t) press[size_t(t)] = e.value;
            for (Voice& v : voices)
                if (v.on && (e.track < 0 || v.track == e.track) && expressive(v)) startFrames(v, c);
            break;
        case EventType::NotePressure:
            for (Voice& v : voices) {
                if (!v.on || v.note != e.a || v.tag != VoiceTag::Manual || v.mpeCh) continue;
                if (e.track >= 0 && v.track != e.track) continue;
                v.press = e.value;
                if (expressive(v)) startFrames(v, c);
            }
            break;
        case EventType::MpeBend:
        case EventType::MpePressure:
        case EventType::MpeSlide: {
            MpeChannel& ch = mpe[size_t(std::clamp<int>(e.a, 1, kMpeChannels - 1))];
            if (e.type == EventType::MpeBend) ch.bend = e.value;
            else if (e.type == EventType::MpePressure) ch.press = e.value;
            else ch.slide = e.value;
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.mpeCh != e.a) continue;
                if (e.type == EventType::MpeBend) {
                    const double d = ch.bend - v.mpeBend;
                    v.mpeBend = ch.bend;
                    bendVoice(v, d, c);
                    touch(i, c);
                } else {
                    v.press = ch.press;
                    const double was = slidePitch(v);
                    v.slide = ch.slide;
                    if (const double d = slidePitch(v) - was; d != 0) {  // the slide on the pitch
                        bendVoice(v, d, c);
                        touch(i, c);
                    }
                    if (expressive(v)) startFrames(v, c);
                }
            }
            break;
        }
        case EventType::AllOff:
            heldCount = 0;  // panic: no held note any more (the arpeggio stops)
            arp.down.fill(false);
            arp.latched = arp.sched.active = false;
            dmaBank.stopPreview();
            digiPreviewSlot = -1;
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.fading()) continue;
                hardFade(v, 64, c);
                touch(i, c);
            }
            echoClear();
            break;
        // The MIDI controller is gone: every key held is let go, as by its note off. The held notes leave the
        // arpeggio, the manual voices go on to their release, a Digidrum's sustain loop stops.
        case EventType::KeysOff:
            heldCount = 0;
            arp.down.fill(false);
            arp.latched = arp.sched.active = false;
            if (arpEnabled()) killTag(VoiceTag::Arp, false, c);
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.tag != VoiceTag::Manual) continue;
                v.looping = false;
                if (v.fading() || (isDrum(v.gen) && drumRelMs(v) <= 0) || v.stage == 4) continue;
                relVoice(v, 64, c);
                touch(i, c);
            }
            break;
        case EventType::PlayerStart:  // ymplay: killTag('man'), killTag('seq')
            killTag(VoiceTag::Manual, false, c);
            killTag(VoiceTag::Chord, false, c);
            killTag(VoiceTag::Sequencer, false, c);
            killTag(VoiceTag::Echo, false, c);
            echoClear();
            break;
        case EventType::ManualOff:
            for (int i = 0; i < kVoices; ++i) {
                Voice& v = voices[size_t(i)];
                if (!v.on || v.tag != VoiceTag::Manual || v.fading()) continue;
                hardFade(v, 16, c);
                touch(i, c);
            }
            break;
        case EventType::MidiClock:  // in Host sync, the clock comes from the host transport
            if (global.seqClock == SeqClock::Host) break;
            // An odd division (1/64) also counts the half pulse between two clocks, as the sequencer at
            // 1/64; the others count two half pulses per clock, so their arpeggios fall on the clocks as in
            // the prototype.
            if (halfPulseIn > 0) halfPulse(c);  // half pulse not played yet (faster clock): never lost
            arpPulse(c, kNoPulse, true, arpHalves() ? 1 : 2);
            seqMidiClock(c);  // sequencer step
            halfPulseIn = arpHalves() || seqHalves() ? seq.spt / 2 : 0;
            break;
        // MIDI Start, Stop and Continue play and stop the sequencer whatever its clock but Host sync, where the host
        // transport decides (Indus, 28/10/2026 02:10). Free run has no pause: Start and Continue play from the
        // beginning, Start again while playing too. MIDI ext: Start also switches Play on; Stop pauses on the clock,
        // Continue goes on from there.
        case EventType::MidiStart:
            if (global.seqClock == SeqClock::Host) break;
            halfPulseIn = 0;
            arp.clockTicks = std::max<int>(1, global.arpDivision) - 1;
            arp.idx = -1;
            if (global.seqClock == SeqClock::Internal) {
                seqHalt(c);
                seqStart(c);
                break;
            }
            if (!seq.on) seqStart(c);
            seqMidiStart();
            break;
        case EventType::MidiStop:
            halfPulseIn = 0;
            if (global.seqClock == SeqClock::Internal) seqHalt(c);
            else seqMidiStop(c);
            break;
        case EventType::MidiContinue:
            if (global.seqClock == SeqClock::Internal) {
                seqStart(c);  // nothing while playing
            } else if (global.seqClock == SeqClock::Midi) {
                if (!seq.on) seqStart(c);
                seq.run = true;
            }
            break;
        case EventType::MidiSongPosition: seqSongPosition(e.a); break;
        case EventType::SeqPlay:  // Host sync: the host transport decides
            if (seq.on && seq.paused) {  // Play during a pause takes the playback up where it was
                seq.paused = false;
                break;
            }
            if (global.seqClock != SeqClock::Host) {
                const bool was = seq.on;
                seqStart(c, -1, e.a, (e.b & 1) != 0);
                // A count-in of e.b >> 1 bars before the first step, the internal clock only.
                if (!was && seq.on && global.seqClock == SeqClock::Internal) countInStart(std::clamp(e.b >> 1, 0, 2));
            }
            break;
        case EventType::SeqStop:
            if (global.seqClock != SeqClock::Host) seqHalt(c);
            break;
        case EventType::ListenTable: listenTab[size_t(std::clamp<int>(e.a, 0, kTracks - 1))] = uint8_t(e.b); break;
        case EventType::SeqPause:  // the internal clock only: an external one decides alone
            if (e.a == 0) {
                seq.paused = false;
            } else if (seq.on && !seq.paused && global.seqClock == SeqClock::Internal) {
                lanesCatchUp();
                seq.paused = true;
                heldOn.fill(false);
                killTag(VoiceTag::Sequencer, false, c);
                killTag(VoiceTag::Chord, false, c);
                clearLanes(true);
            }
            break;
        case EventType::SeqLoopSteps:
            seq.loopFrom = e.a >= 0 && e.b >= e.a ? e.a : -1;
            seq.loopTo = e.b;
            break;
        case EventType::SeqQueue: selectPattern(e.a); break;
        case EventType::SessionLaunch: sessionLaunch(e.track, e.a, c, e.b != 0); break;
        case EventType::SessionOff: sessionOff(); break;
        case EventType::SeqSongJump: songJump(e.a); break;
        case EventType::SeqLocate: songLocate(uint16_t(e.a), int(e.value), c, e.b); break;  // entry on 16 bits
        case EventType::SeqPlayFrom:  // a restart, not a stop: the halt is not logged
            // From the Session view too: the Song takes the playback back.
            if (global.seqClock != SeqClock::Host && seq.session && global.songMode) sessionOff();
            if (global.seqClock != SeqClock::Host && songActive()) {
                seqHalt(c, false);
                seqStart(c, e.a);
            }
            break;
        case EventType::SeqPreview:
            if (e.track >= 0 && e.track < trackCount()) {
                // its own steps, the lane's left to the notes the sequencer plays (bug review 04/12/2026)
                previewSub = seqSub(e.track, e.value * 15);
                laneTrigger(e.track, e.a, seqLevel(e.track, e.value * 15), -1, 1, e.b, c);
                previewSub = -1;
                previewPending = true;
                previewLeft[size_t(e.track)] = std::max<int64_t>(1, int64_t(hostRate()) * kPreviewMs / 1000);
            }
            break;
        case EventType::DigiPreview: {
            const int k = std::clamp<int>(e.a, 0, kDigidrumSlotsMax - 1);
            const DigidrumSlot& d = digiSlots[size_t(k)];
            // Start to End.
            const SampleSpan part = sampleSpan(d.start, d.end, uint32_t(user[size_t(k)].size()));
            digiPreviewSlot = part.size() ? k : -1;
            digiPreviewPos = part.start;
            digiPreviewLooping = d.loop;
            digiPreviewSource = e.b != 0;
            digiPreviewInc = d.rateHz * std::pow(2.0, d.cents / 1200) / double(hostRate());
            digiRanged = false;
            break;
        }
        case EventType::SamplePreview: {  // frames [from, to) of a slot, once or in a loop
            const auto packed = uint64_t(e.value);
            const auto from = uint32_t(packed & ((uint64_t(1) << 26) - 1)), to = uint32_t(packed >> 26);
            const bool loop = (e.b & 2) != 0;
            // The joint (bit 3): it starts this long before `to`, then loops from `from`.
            const double jointSec = (e.b & 8) ? kJointMs / 1000 : 0;
            if (e.b & 1) {
                dmaBank.setPreviewTone(false, 0, 0, double(hostRate()));
                const int k = std::clamp<int>(e.a, 0, kDmaSlotsMax - 1);
                dmaBank.previewRange(k, from, to, loop, uint32_t(std::lround(jointSec * dmaBank.previewRate(k))));
                break;
            }
            const int k = std::clamp<int>(e.a, 0, kDigidrumSlotsMax - 1);
            const DigidrumSlot& d = digiSlots[size_t(k)];
            const auto n = uint32_t(user[size_t(k)].size());
            const uint32_t end = std::min(to, n);  // the joint from the clamped end, as DmaBank::previewRange (R36)
            if (from >= end) break;
            digiPreviewSlot = k;
            const auto back = uint32_t(std::lround(jointSec * d.rateHz));
            digiPreviewPos = back ? std::max(from, end > back ? end - back : 0) : from;
            digiPreviewLooping = false;
            digiPreviewSource = (e.b & 4) != 0;
            digiPreviewInc = d.rateHz * std::pow(2.0, d.cents / 1200) / double(hostRate());
            digiRanged = true;
            digiRangeLoop = loop;
            digiRange = {from, end};
            break;
        }
        case EventType::DrumPreview:
            previewSlot = std::clamp<int>(e.a, 0, kDrumSlots - 1);
            previewPos = 0;
            break;
        case EventType::DigiStop: digiPreviewSlot = -1; break;
        case EventType::DmaStop: dmaBank.stopPreview(); break;
        case EventType::DmaPreview: {
            // At a note of the keyboard: its distance to the root note; the Microwire's shelves.
            const double ratio = e.b >= 0 ? std::pow(2.0, (e.b - int(dmaBank.slot(e.a).root)) / 12.0) : 1.0;
            dmaBank.setPreviewTone(e.value > 0, toneBass[0], toneTreble[0], double(hostRate()));
            dmaBank.preview(e.a, ratio);
            break;
        }
        case EventType::Mix: {
            const int t = std::clamp<int>(e.a, 0, kTracks - 1);
            const bool off = tracks[size_t(t)].mix.enabled && !e.mix.enabled;
            tracks[size_t(t)].mix = e.mix;
            refreshLive();
            if (off) laneOff(t, c);  // track switched off: its sequencer notes stop
            remix(c);
            break;
        }
        case EventType::MuteExtra:
            extraMute = uint32_t(e.a) & 7u;
            remix(c);
            break;
        case EventType::PlayerMutes:
            playerTracks = playerTracksAsk;
            playerChannels = playerChannelsAsk;
            refreshLive();
            remix(c);
            break;
        }
    }

    // ------------------------------------------------------------------------------------------ Render
    // Master cycle at which the events received at the current sample apply (everything before is already
    // computed).
    uint64_t eventCycle() const noexcept {
        if (studio()) return 8 * std::max(tickAtSample(samples - base), genPos);
        return chips[0].cycleAtSample(samples - base);
    }
    // Cycle of the current sample of the render (rI), without running the render up to there.
    uint64_t pendingCycle() const noexcept {
        const uint64_t at = samples - base + (rOut && rI > rSeg ? rI - rSeg : 0);
        if (studio()) return 8 * std::max(tickAtSample(at), genPos);
        return chips[0].cycleAtSample(at);
    }

    // Levels of the stereo outputs (seventh DAW test): Master and Master 2, then the balance, which lowers the
    // opposite side only (the centre keeps both at their level).
    double masterLeft() const noexcept { return global.master * (global.masterPan > 0 ? 1 - global.masterPan : 1); }
    double masterRight() const noexcept { return global.master2 * (global.masterPan < 0 ? 1 + global.masterPan : 1); }

    // Master Mono: each stereo output carries the mean of the two, before the Masters and the balance.
    void monoOut(float* left, float* right, uint32_t n) const noexcept {
        if (!global.masterMono) return;
        for (uint32_t i = 0; i < n; ++i) left[i] = right[i] = (left[i] + right[i]) * 0.5f;
    }

    // Output law of a buffer, in place: x × g, linear like a real ST; the Soft Clip moved to the very
    // end of the outputs (SoftLimit.h), after the Output of the main window.
    void output(float* x, uint32_t n, double g) const noexcept {
        for (uint32_t i = 0; i < n; ++i) x[i] = float(double(x[i]) * g);
    }

    // The SeqPreview's notes let go at their end, unless the sequencer started meanwhile (its steps then
    // rule the track); `dt` samples elapsed. Each track its own countdown. The voices are rendered up to the
    // current sample (at()) only when a note is let go: at() at every sample of the countdown rendered them one sample
    // at a time, four to six times the CPU for 240 ms after each preview (optimisation review).
    void previewRun(int64_t dt) noexcept {
        if (!previewPending) return;
        bool pending = false;
        for (int i = 0; i < kTracks; ++i) {
            int64_t& left = previewLeft[size_t(i)];
            if (left <= 0) continue;
            if ((left -= dt) > 0) {
                pending = true;
                continue;
            }
            left = 0;
            if (seq.on && !seq.paused) continue;  // a Pause lets the preview go (review 22/11/2026, R2)
            // Rendered up to this sample before the voice is read: a sound ending meanwhile is seen ended.
            const uint64_t c = at();
            const int vi = laneVoice(i);
            Voice& v = voices[size_t(vi)];
            if (!v.on || v.tag != VoiceTag::Sequencer || v.track != i || v.fading() || v.stage == 4) continue;
            relVoice(v, 64, c);
            touch(vi, c);
        }
        if (!pending) previewPending = false;
    }

    // Preview of the kit (dprev of the worklet): the 4-bit sample of the instrument (32-channel render, 7 800 Hz),
    // read without interpolation, added to the mix before the output law, (s - 7.5) / 7.5 × 0.55, without panning,
    // in both modes. scale: unit of the mix it enters (1 in 32-channel mode; in 3-channel mode, √2 / gain3, because
    // the prototype adds the preview to mix, which its law multiplies by √2, whereas the chip, centred, only
    // receives cos π/4 × √2 = 1 of it).
    void mixDrumPreview(float* left, float* right, uint32_t n, double scale) noexcept {
        if (previewSlot < 0) return;
        const auto s = kit.sample(previewSlot);
        const double inc = double(DrumKit::kSampleRate) / double(hostRate());
        for (uint32_t i = 0; i < n; ++i) {
            const size_t k = size_t(previewPos);
            if (k >= s.size()) {
                previewSlot = -1;
                return;
            }
            const float v = float((double(s[k]) - 7.5) / 7.5 * 0.55 * scale);
            left[i] += v;
            if (right) right[i] += v;
            previewPos += inc;
        }
    }

    // Preview of a Digidrum slot (editor): like the preview of the kit, but through the level table of the
    // chip (one channel alone, tab1 at level 2n + 1), scaled as levels 0 to 15 over ±0.55, to hear the 4-bit
    // conversion as the chip renders it. It centres on the level of silence (the slot's rest value), not halfway
    // between levels 0 and 15: a sample that starts or ends silent starts or ends at 0, without a click. From
    // Start to End, read again at each block. With the slot's Loop on, the part repeats until the preview is
    // stopped or Loop goes off; otherwise it plays once.
    void mixDigiPreview(float* left, float* right, uint32_t n, double scale) noexcept {
        if (digiPreviewSlot < 0) return;
        const size_t slot = size_t(digiPreviewSlot);
        const DigidrumSlot& d = digiSlots[slot];
        if (digiRanged) {
            digiRange.end = std::min(digiRange.end, uint32_t(user[slot].size()));  // shortened meanwhile
            if (digiRange.start >= digiRange.end) {
                digiPreviewSlot = -1;
                return;
            }
        } else if (d.loop) digiPreviewLooping = true;
        else if (digiPreviewLooping) {
            digiPreviewSlot = -1;
            return;
        }
        const uint8_t* s = user[slot].data();
        // The 8-bit source, when asked and as long as the values it gave.
        const int8_t* src =
            digiPreviewSource && userSource[slot].size() == user[slot].size() ? userSource[slot].data() : nullptr;
        const SampleSpan part = digiRanged ? digiRange : sampleSpan(d.start, d.end, uint32_t(user[slot].size()));
        // The slot's own loop, or the editor's frames.
        const SampleSpan lp = digiRanged ? digiRange : loopSpan(part, d.loopStart, d.loopEnd);
        const bool loops = digiRanged ? digiRangeLoop : d.loop;
        const double half = (tab1[31] - tab1[1]) / 2, mid = tab1[size_t(2 * std::min<int>(d.rest, 15) + 1)];
        for (uint32_t i = 0; i < n; ++i) {
            auto k = uint32_t(digiPreviewPos);
            if (k >= lp.end && loops && lp.size()) {
                digiPreviewPos = lp.start + std::fmod(digiPreviewPos - lp.end, double(lp.size()));
                k = uint32_t(digiPreviewPos);
            }
            if (k >= part.end) {
                digiPreviewSlot = -1;
                return;
            }
            const float v = src ? float(src[k] / 128.0 * 0.55 * scale)
                                : float((tab1[size_t(2 * std::min<int>(s[k], 15) + 1)] - mid) / half * 0.55 * scale);
            left[i] += v;
            if (right) right[i] += v;
            digiPreviewPos += digiPreviewInc;
        }
    }

    // 32-channel render of the n samples at offset a of the block: the voices write their steps up to the internal
    // step that the resampler needs, the buses are integrated and resampled, then come the delay, the previews and
    // the output law. The chip outputs stay silent in this mode.
    void flushStudio(const Outputs& out, uint32_t a, uint32_t n) noexcept {
        float* left = out.left + a;
        float* right = out.right + a;
        const uint64_t endTick = tickAtSample(samples - base + n);
        const uint64_t target = std::max({endTick, outL.ticksNeeded(n), genPos});
        const uint64_t count = target - genPos;
        if (count > 0) {
            buildBuckets();
            for (int i = 0; i < kVoices; ++i)
                if (voices[size_t(i)].on) renderStudioVoice(i, genPos, target);
            const size_t w = size_t(genPos - bufBase);
            bool any = false;
            uint64_t onTracks = 0;
            for (const Voice& v : voices) {
                any |= v.on;
                if (v.on && v.track >= 0) onTracks |= uint64_t(1) << v.track;
            }
            if (trackMask) integrateTracks(w, count, onTracks);
            integrateFocus(w, count, onTracks);
            meterStudio(count, onTracks);
            if (sendLive) integrateSend(w, count, any);
            if (tapMask) integrateTaps(w, count);
            integrateBus(w, count, any);
            genPos = target;
        }
        outL.render(bufL.data(), bufBase, left, n);
        outR.render(bufR.data(), bufBase, right, n);
        if (sendLive) {
            outSL.render(bufSL.data(), bufBase, sendL.data(), n);
            outSR.render(bufSR.data(), bufBase, sendR.data(), n);
        }
        if (busBLive) {  // Send B, from the buses of the tracks
            std::fill(sendBL.begin(), sendBL.begin() + n, 0.0f);
            std::fill(sendBR.begin(), sendBR.begin() + n, 0.0f);
        }
        if (tapMask) mixTaps(left, right, n);  // the effects of the tracks, their sends after them
        if (sendLive || busBLive) {  // the returns gathered, then joined to the mix
            std::fill(retL.begin(), retL.begin() + n, 0.0f);
            std::fill(retR.begin(), retR.begin() + n, 0.0f);
        }
        // Sound not kept (setOutputMuted): the send buses, the delay and the returns are not run (O1).
        if (sendLive && !outputMuted) {  // the send bus, then the echoes of the sends, before the Master like the mix
            sendFx.setBpm(seqBpm());  // the Sync of the Chorus
            sendFx.setPreDelay(global.strip.preDelayMs);  // the Reverb's pre-delay
            sendFx.processSends(sendL.data(), sendR.data(), retL.data(), retR.data(), n, busL.data(), busR.data());
            if (delayLive) {
                setDelay();
                delay.process(sendL.data(), sendR.data(), retL.data(), retR.data(), n);
            }
        }
        if (busBLive && !outputMuted) {
            sendFxB.setPreDelay(global.strip.reverbBPreMs);
            sendFxB.processSends(sendBL.data(), sendBR.data(), retL.data(), retR.data(), n, busL.data(), busR.data());
        }
        if ((sendLive || busBLive) && !outputMuted) returnMix(left, right, n);
        mixDrumPreview(left, right, n, 1.0);
        mixDigiPreview(left, right, n, 1.0);
        dmaBank.mixPreview(left, right, n, double(hostRate()), 1.0);
        // Output: mix × Master × masterUnit × √2, panning included (linear); a level per side:
        // Master on the left, the second Master on the right.
        const double g = masterUnit * 1.4142135623730951;
        monoOut(left, right, n);
        output(left, n, masterLeft() * g);
        output(right, n, masterRight() * g);
        // Separate outputs: same law, centred (cos π/4 × √2 = 1).
        for (int tr = 0; tr < kTracks; ++tr) renderTrackOut(out, a, n, tr);
        if (focusTrack >= 0) {  // the focused track
            outF.render(bufF.data(), bufBase, focusHost.data(), n);
            focusKeep(n);
        }
        for (float* c : out.chip)
            if (c) std::fill(c + a, c + a + n, 0.0f);
        dropConsumed();
    }

    // Send buses of the delay: the same integration. Before integrateBus, which clears slopeWritten.
    void integrateSend(size_t w, uint64_t count, bool any) noexcept {
        if (slopeWritten || sigSL != 0 || sigSR != 0) {
            for (size_t i = 0; i < count; ++i) {
                vSL += sigSL + dSL[i];
                sigSL += sSL[i];
                vSR += sigSR + dSR[i];
                sigSR += sSR[i];
                bufSL[w + i] = float(vSL);
                bufSR[w + i] = float(vSR);
                dSL[i] = dSR[i] = sSL[i] = sSR[i] = 0;
            }
        } else {
            for (size_t i = 0; i < count; ++i) {
                vSL += dSL[i];
                vSR += dSR[i];
                bufSL[w + i] = float(vSL);
                bufSR[w + i] = float(vSR);
                dSL[i] = dSR[i] = 0;
            }
        }
        if (!any) vSL = vSR = sigSL = sigSR = 0;
    }
    // Buses of the tracks' effects: the same integration, each from an exact zero once none of its voices
    // plays. Before integrateBus, which clears slopeWritten.
    void integrateTaps(size_t w, uint64_t count) noexcept {
        uint64_t on = 0;
        for (const Voice& v : voices)
            if (v.on && v.tap >= 0) on |= uint64_t(1) << v.tap;
        for (int k = 0; k < kTracks; ++k) {
            if (!(tapMask >> k & 1u)) continue;
            Tap& p = taps[size_t(k)];
            double* const dl = p.dL.data();
            double* const dr = p.dR.data();
            double* const sl = p.sL.data();
            double* const sr = p.sR.data();
            float* const bl = p.bufL.data() + w;
            float* const br = p.bufR.data() + w;
            for (size_t i = 0; i < count; ++i) {
                p.vL += p.sigL + dl[i];
                p.sigL += sl[i];
                p.vR += p.sigR + dr[i];
                p.sigR += sr[i];
                bl[i] = float(p.vL);
                br[i] = float(p.vR);
                dl[i] = dr[i] = sl[i] = sr[i] = 0;
            }
            if (!(on >> k & 1u)) p.vL = p.vR = p.sigL = p.sigR = 0;
        }
    }
    // Left and right buses: integration of the steps and slopes of steps [genPos, genPos + count), written at w.
    void integrateBus(size_t w, uint64_t count, bool any) noexcept {
        if (slopeWritten || sigL != 0 || sigR != 0) {
            for (size_t i = 0; i < count; ++i) {
                vL += sigL + dL[i];
                sigL += sL[i];
                vR += sigR + dR[i];
                sigR += sR[i];
                bufL[w + i] = float(vL);
                bufR[w + i] = float(vR);
                dL[i] = dR[i] = sL[i] = sR[i] = 0;
            }
        } else {  // steps alone (no smooth ADSR in progress): sL and sR are zero
            for (size_t i = 0; i < count; ++i) {
                vL += dL[i];
                vR += dR[i];
                bufL[w + i] = float(vL);
                bufR[w + i] = float(vR);
                dL[i] = dR[i] = 0;
            }
        }
        slopeWritten = false;
        if (!any) vL = vR = sigL = sigR = 0;  // everything is silent: the bus starts again from an exact zero
    }
    // Separate output of a track rendered from its bus (32-channel, and DMA tracks in 3-channel): same law, centred.
    void renderTrackOut(const Outputs& out, uint32_t a, uint32_t n, int tr) noexcept {
        float* o = out.track[size_t(tr)] ? out.track[size_t(tr)] + a : nullptr;
        if (!trackOut(tr)) {
            if (o) std::fill(o, o + n, 0.0f);
            return;
        }
        outT[size_t(tr)].render(bufT[size_t(tr)].data(), bufBase, o ? o : scratch.data(), n);
        if (o) output(o, n, global.master * masterUnit);
    }
    // The unconsumed steps of the buses move to the head of the buffers.
    void dropConsumed() noexcept {
        const uint64_t consumed = outL.ticksConsumed();
        const size_t keep = size_t(genPos - consumed), drop = size_t(consumed - bufBase);
        if (drop > 0) {
            std::copy(bufL.begin() + std::ptrdiff_t(drop), bufL.begin() + std::ptrdiff_t(drop + keep), bufL.begin());
            std::copy(bufR.begin() + std::ptrdiff_t(drop), bufR.begin() + std::ptrdiff_t(drop + keep), bufR.begin());
            if (sendLive) {
                std::copy(bufSL.begin() + std::ptrdiff_t(drop), bufSL.begin() + std::ptrdiff_t(drop + keep),
                          bufSL.begin());
                std::copy(bufSR.begin() + std::ptrdiff_t(drop), bufSR.begin() + std::ptrdiff_t(drop + keep),
                          bufSR.begin());
            }
            for (int r = 1; r < dmaBuses(); ++r)  // the other STE machines' DMA buses, likewise
                for (auto* b : {&steBus[size_t(r - 1)].bufL, &steBus[size_t(r - 1)].bufR})
                    std::copy(b->begin() + std::ptrdiff_t(drop), b->begin() + std::ptrdiff_t(drop + keep), b->begin());
            if (focusTrack >= 0)
                std::copy(bufF.begin() + std::ptrdiff_t(drop), bufF.begin() + std::ptrdiff_t(drop + keep), bufF.begin());
            for (int tr = 0; tr < kTracks; ++tr)
                if (trackOut(tr)) {
                    auto& b = bufT[size_t(tr)];
                    std::copy(b.begin() + std::ptrdiff_t(drop), b.begin() + std::ptrdiff_t(drop + keep), b.begin());
                }
            for (int k = 0; k < kTracks; ++k)
                if (tapMask >> k & 1u)
                    for (auto* b : {&taps[size_t(k)].bufL, &taps[size_t(k)].bufR})
                        std::copy(b->begin() + std::ptrdiff_t(drop), b->begin() + std::ptrdiff_t(drop + keep),
                                  b->begin());
            bufBase = consumed;
        }
    }

    // Buses of the separate outputs (32-channel): integration of the steps and slopes, like the left and right buses.
    void integrateTracks(size_t w, uint64_t count, uint64_t onTracks) noexcept {
        for (int tr = 0; tr < kTracks; ++tr) {
            if (!trackOut(tr)) continue;
            const size_t t = size_t(tr);
            float* b = bufT[t].data() + w;
            double v = vT[t], sig = sigT[t];
            if (!wroteT[t] && v == 0 && sig == 0) {
                std::fill(b, b + count, 0.0f);
                continue;
            }
            double* d = dT[t].data();
            double* sl = sT[t].data();
            for (size_t i = 0; i < count; ++i) {
                v += sig + d[i];
                sig += sl[i];
                b[i] = float(v);
                d[i] = sl[i] = 0;
            }
            wroteT[t] = false;
            if (!((onTracks >> tr) & 1u)) v = sig = 0;  // no voice left on the track: exact zero
            vT[t] = v;
            sigT[t] = sig;
        }
    }

    // Points of the Mixer oscilloscope: kScopeRate per second (8 samples at 48 kHz, decimation of the
    // prototype), point n at position n × step, counted in internal steps (32-channel) or in samples (3-channel)
    // since the start of the time base, and taken at the first whole step (or sample) that follows it.
    double meterTickStep() const noexcept { return clock().hz() / 8.0 / kScopeRate; }
    double meterSampleStep() const noexcept { return double(hostRate()) / kScopeRate; }
    // Number of points taken before position `end` (excluded) that have not been taken yet.
    size_t meterPointsBefore(uint64_t end, double step) const noexcept {
        const double last = std::floor((double(end) - 1) / step);  // last point n such that ceil(n × step) < end
        return last < double(meterIndex) ? 0 : size_t(last - double(meterIndex)) + 1;
    }
    // 32-channel: bucket of the first point that sees a step at step t (ceil(n × step) ≥ t).
    // Without std::floor (slow without SSE4.1): for t ≥ 1, the integer part of a positive number; t = 0 falls in
    // bucket 0.
    size_t meterBucket(uint64_t t) const noexcept {
        if (t == 0) return 0;
        const uint64_t n = uint64_t(double(t - 1) * meterTickInv) + 1;
        return n <= meterIndex ? 0 : std::min(size_t(n - meterIndex), meterD[0].size() - 1);
    }
    // Starts of the buckets (bucketStart) for the current meterIndex, from meterBucket itself: an estimate, then
    // the adjustment to the smallest step that gives the bucket.
    void buildBuckets() noexcept {
        const size_t last = meterD[0].size() - 1;
        const double step = meterTickStep();
        bucketStart[0] = 0;
        for (size_t j = 1; j <= last; ++j) {
            const uint64_t prev = bucketStart[j - 1];
            uint64_t t = std::max(prev + 1, uint64_t(double(meterIndex + j - 1) * step) + 1);
            while (t > prev + 1 && meterBucket(t - 1) >= j) --t;
            while (meterBucket(t) < j) ++t;
            bucketStart[j] = t;
        }
        bucketStart[last + 1] = std::numeric_limits<uint64_t>::max();
    }
    // 32-channel: peak of the voice and step of its contribution (without panning) in the oscilloscope bucket of
    // its track; the smooth ADSR slopes are only seen at the updates of the voice. A voice that changes track
    // leaves the old one. dm: half the difference of the right and left sides, 0 but for a stereo sample;
    // the left side's peak in meterPeak, the right one's in meterPeakR.
    void meterUpdate(Voice& v, uint64_t t, double cm, double dm = 0) noexcept {
        if (v.meterTrack != v.track) {
            if (hasBus(v.meterTrack)) {
                meterD[size_t(v.meterTrack)][meterBucket(t)] -= v.cMeter;
                if (v.cMeterD != 0) meterDD[size_t(v.meterTrack)][meterBucket(t)] -= v.cMeterD;
            }
            v.cMeter = v.cMeterD = 0;
            v.meterTrack = int8_t(v.track);
        }
        if (!hasBus(v.track)) return;
        const size_t o = size_t(v.track);
        meterPeak[o] = std::max(meterPeak[o], float(cm - dm));
        meterPeakR[o] = std::max(meterPeakR[o], float(cm + dm));
        if (cm != v.cMeter) {
            meterD[o][meterBucket(t)] += cm - v.cMeter;
            v.cMeter = cm;
        }
        if (dm != v.cMeterD) {
            meterDD[o][meterBucket(t)] += dm - v.cMeterD;
            v.cMeterD = dm;
            meterSide[o] = true;
        }
    }
    // 32-channel, after computing steps [genPos, genPos + count): oscilloscope points of these steps, following
    // buckets moved to the head.
    void meterStudio(uint64_t count, uint64_t onTracks) noexcept {
        const size_t points = std::min(meterPointsBefore(genPos + count, meterTickStep()), meterD[0].size() - 1);
        // The tracks of the mode only: those beyond play nothing, and a change of mode clears every meter
        // (restartTimeline).
        const int n = trackCount();
        for (int tr = 0; tr < n; ++tr) meterTrackPoints(tr, points, ((onTracks >> tr) & 1u) != 0);
        meterIndex += points;
        meterPos = uint32_t((meterPos + points) % kScopePoints);
    }
    // Points [meterIndex, meterIndex + points) of the oscilloscope of a track driven by the buses: its buckets
    // integrated, the following ones moved to the head.
    void meterTrackPoints(int tr, size_t points, bool on) noexcept {
        const size_t t = size_t(tr);
        auto& d = meterD[t];
        auto& scope = meterScope[t];
        if (points) scopeWritten(tr);
        double level = meterLevel[t];
        for (size_t j = 0; j < points; ++j) {
            level += d[j];
            scope[(meterPos + j) % kScopePoints] = float(level);
        }
        std::copy(d.begin() + std::ptrdiff_t(points), d.end(), d.begin());
        std::fill(d.end() - std::ptrdiff_t(points), d.end(), 0.0);
        // No voice left on the track and no step to come: exact zero (no rounding residue).
        if (!on && std::all_of(d.begin(), d.end(), [](double x) { return x == 0; })) level = 0;
        meterLevel[t] = level;
        // Half differences of stereo samples: integrated the same way on a track where one played, until
        // they are back to zero; zero elsewhere.
        auto& side = meterScopeD[t];
        if (!meterSide[t]) {
            for (size_t j = 0; j < points; ++j) side[(meterPos + j) % kScopePoints] = 0;
            return;
        }
        auto& dd = meterDD[t];
        double ld = meterLevelD[t];
        for (size_t j = 0; j < points; ++j) {
            ld += dd[j];
            side[(meterPos + j) % kScopePoints] = float(ld);
        }
        std::copy(dd.begin() + std::ptrdiff_t(points), dd.end(), dd.begin());
        std::fill(dd.end() - std::ptrdiff_t(points), dd.end(), 0.0);
        if (std::all_of(dd.begin(), dd.end(), [](double x) { return x == 0; })) {
            if (!on) ld = 0;
            meterSide[t] = ld != 0;
        }
        meterLevelD[t] = ld;
    }
    // 3-channel, STE machine: voices of the DMA tracks on the buses up to the end of the n samples (and the
    // steps the output chain asks ahead); the tracks whose voice sounds.
    uint64_t renderPcm3(uint32_t n) noexcept {
        const uint64_t endTick = tickAtSample(samples - base + n);
        const uint64_t target = std::max({endTick, outL.ticksNeeded(n), genPos});
        const uint64_t count = target - genPos;
        uint64_t onTracks = 0;
        if (count > 0) {
            buildBuckets();
            const size_t w = size_t(genPos - bufBase);
            // Each STE on its own buses.
            for (int r = 0; r < dmaBuses(); ++r) {
                if (r) swapBus(steBus[size_t(r - 1)]);
                bool any = false;
                for (int i = dmaBusVoice0(r); i < dmaBusVoice0(r) + dmaBusVoices(r); ++i) {
                    if (voices[size_t(i)].on) renderStudioVoice(i, genPos, target);
                    const Voice& v = voices[size_t(i)];
                    any |= v.on;
                    if (v.on && v.track >= 0) onTracks |= uint64_t(1) << v.track;
                }
                integrateBus(w, count, any);
                if (r) swapBus(steBus[size_t(r - 1)]);
            }
            if (trackMask) integrateTracks(w, count, onTracks);
            integrateFocus(w, count, onTracks);
            genPos = target;
        }
        return onTracks;
    }
    // Their buses rendered into pcmHostL and pcmHostR (unit of the buses of the 32-channel mode), with the points of
    // their oscilloscopes (those of the chip) and their separate outputs.
    void flushPcm3(const Outputs& out, uint32_t a, uint32_t n, size_t points, uint64_t onTracks) noexcept {
        for (int tr = 0; tr < trackCount(); ++tr)
            if (dmaTrack(tr)) meterTrackPoints(tr, points, ((onTracks >> tr) & 1u) != 0);
        outL.render(bufL.data(), bufBase, pcmHostL.data(), n);
        outR.render(bufR.data(), bufBase, pcmHostR.data(), n);
        for (int r = 1; r < dmaBuses(); ++r) {  // the DMA buses of the other STE machines
            SteBus& b = steBus[size_t(r - 1)];
            b.outL.render(b.bufL.data(), bufBase, b.hostL.data(), n);
            b.outR.render(b.bufR.data(), bufBase, b.hostR.data(), n);
        }
        for (int tr = 0; tr < trackCount(); ++tr)
            if (dmaTrack(tr)) renderTrackOut(out, a, n, tr);
        // A DMA track focused: its bus added to the chip channels' levels that flushChips put there.
        if (focusTrack >= 0) {
            outF.render(bufF.data(), bufBase, scratchF.data(), n);
            for (uint32_t i = 0; i < n; ++i) focusHost[i] += scratchF[i];
        }
        dropConsumed();
    }

    // Meters in 3-channel mode: level of each channel of the rendered chip (table of one channel alone), carried by
    // the track of the last note of the channel; oscilloscope: sum of the channels of the track.
    void meterChip(int k, size_t points) noexcept {
        // The chip's levels to its sample detector, which flags its channels playing a Digidrum for the meters
        // (every chip).
        // A note's fade (its release, a cut) steps its volume down within a millisecond: its channel is spared
        // (Jade Lancer showed Digidrums, Indus 03/12/2026).
        uint8_t faded = 0;
        for (int ch = 0; ch < 3; ++ch) {
            Voice& v = chipVoice(k, ch);
            if (v.faded) faded |= uint8_t(1u << ch);
            v.faded = false;
        }
        if (chipLevelCount > 0 && k < kMaxChips && (k == 0 || chipDigiAll))
            chipDigi[size_t(k)].feed(chipLevels.data(), chipLevelCount, faded);
        for (int ch = 0; ch < 3; ++ch) {
            const unsigned shift = unsigned(5 * ch);
            unsigned top = 0, low = 31;
            for (uint32_t i = 0; i < chipLevelCount; ++i) {
                const unsigned l = (chipLevels[i] >> shift) & 31u;
                top = std::max(top, l);
                low = std::min(low, l);
            }
            const size_t c = size_t(3 * k + ch);
            if (chipLevelCount > 0 && c < chanTop.size()) {
                chanTop[c] = std::max(chanTop[c], uint8_t(top));
                chanLow[c] = std::min(chanLow[c], uint8_t(low));
            }
            const int tr = chipVoice(k, ch).track;
            if (!hasBus(tr)) continue;
            meterPeak[size_t(tr)] = std::max(meterPeak[size_t(tr)], float(tab1[top]));
            meterPeakR[size_t(tr)] = meterPeak[size_t(tr)];
            auto& scope = meterScope[size_t(tr)];
            if (points) scopeWritten(tr);
            for (size_t j = 0; j < points; ++j)
                scope[(meterPos + j) % kScopePoints] += float(tab1[(chipLevels[meterAt[j]] >> shift) & 31u]);
        }
    }

    // The focused track's chip channels of chip k at the host rate, before its render: the chip brings their
    // levels to the host rate as its output (ChipRenderer::setFocus), into scratchF; focusChip adds them.
    void focusChipBefore(int k) noexcept {
        uint8_t mask = 0;
        if (focusTrack >= 0)
            for (int ch = 0; ch < 3; ++ch)
                if (chipVoice(k, ch).track == focusTrack) mask |= uint8_t(1u << ch);
        chips[size_t(k)].setFocus(mask);
        chips[size_t(k)].setFocusOut(mask ? scratchF.data() : nullptr);
    }
    // ... and after it, added to focusHost in the unit of tab1.
    void focusChip(int k, uint32_t n) noexcept {
        ymcore::ChipRenderer& c = chips[size_t(k)];
        c.setFocusOut(nullptr);
        if (!c.focusOn()) return;
        const float g = float(gain3);
        for (uint32_t i = 0; i < n; ++i) focusHost[i] += scratchF[i] * g;
    }

    // ------------------------------------------------------------------------------------- Delay
    // Live in 16 to 64 channels while it is on; the 3-channel modes have the echo of the notes instead.
    bool delayWanted() const noexcept { return global.delay.on && studio(); }
    // At the start of a render: the send buses join the left and right ones in silence when the delay or an effect of
    // the send bus goes live, until the delay is off and the Chorus and the Reverb have faded out.
    void updateSendLive() noexcept {
        // Outside the studio modes, once both buses are cleared and off, every call below leaves them as they are
        // (two MasterFxParams built and scanned at each render; optimisation review 27/11/2026, OA7).
        if (!studio() && sendsCleared && !delayLive && !sendLive && !busBLive) return;
        const bool d = delayWanted();
        if (d != delayLive) {
            delayLive = d;
            delay.reset();
        }
        sendFx.set(studio() ? sendBus() : MasterFxParams{});
        // The second send bus: live while its Reverb is on or fading out.
        sendFxB.set(studio() ? busBParams() : MasterFxParams{});
        // Outside the studio modes, both buses silent, cleared once: nothing plays them until a studio mode is back
        // (they were cleared at every render, 10 % of a song's render in Authentic 3ch; optimisation review,
        // Indus 17/11/2026).
        if (studio()) {
            sendsCleared = false;
        } else if (!sendsCleared) {
            sendFx.clearAll();
            sendFxB.clearAll();
            sendsCleared = true;
        }
        if (const bool b = sendFxB.live(); b != busBLive) {
            busBLive = b;
            if (!b) sendFxB.clearAll();
        }
        const bool want = d || sendFx.live();
        if (want == sendLive) return;
        sendLive = want;
        if (!want) {
            sendFx.clearAll();
            return;
        }
        std::fill(dSL.begin(), dSL.end(), 0.0);
        std::fill(dSR.begin(), dSR.end(), 0.0);
        std::fill(sSL.begin(), sSL.end(), 0.0);
        std::fill(sSR.begin(), sSR.end(), 0.0);
        std::fill(bufSL.begin(), bufSL.end(), 0.0f);
        std::fill(bufSR.begin(), bufSR.end(), 0.0f);
        vSL = vSR = sigSL = sigSR = 0;
        outSL.joinSilent(outL);
        outSR.joinSilent(outR);
        for (Voice& v : voices) sendJoin(v);
    }
    // ------------------------------------------------------------------------- Effects of the tracks
    // At the start of a render: the buses of the tracks whose effects are on (or still fading out) join in silence;
    // the voices go onto the bus of their track, or back to the left and right buses once its effects are off.
    void updateTaps() noexcept {
        if (!studio()) {
            if (tapMask) dropTaps();
            return;
        }
        uint64_t route = 0, keys = 0;
        for (int k = 0; k < kTracks; ++k) {
            detail::FxChain& f = trackFx[size_t(k)];
            const FxParams& fp = fxOf(k).fx;
            // A track sending to the second bus on a bus of its own too, its chain idle or not.
            const bool toB = busBLive && tracks[size_t(k)].mix.sendB > 0;
            // A chain found silent with these very settings: set() would change nothing and it is silent still
            // (about 750 instructions a track at each render otherwise; optimisation review 27/11/2026, OA9).
            if (!toB && f.quietWith(fp)) continue;
            f.set(fp);
            const bool playing = f.live();
            if (!playing) {
                f.markQuiet();
                // Silent: its lent lines go back to their pools now, not at the next dropTaps (review 27/11/2026, Q6).
                returnDelay(k);
                returnLines(k);
            }
            if (!playing && !toB) continue;
            route |= uint64_t(1) << k;
            // A compressor keyed by another track: that track's sound on a bus of its own too.
            if (f.live() && fp.comp && fp.sideChain >= 0 && fp.sideChain < kTracks && fp.sideChain != k)
                keys |= uint64_t(1) << fp.sideChain;
            lendDelay(k, fp);
            lendLines(k, fp);
        }
        keySources = keys;
        route |= keys;
        for (int k = 0; k < kTracks; ++k) {
            if (!((route & ~tapMask) >> k & 1u)) continue;
            Tap& p = taps[size_t(k)];
            for (auto* d : {&p.dL, &p.dR, &p.sL, &p.sR}) std::fill(d->begin(), d->end(), 0.0);
            for (auto* b : {&p.bufL, &p.bufR}) std::fill(b->begin(), b->end(), 0.0f);
            p.vL = p.vR = p.sigL = p.sigR = 0;
            p.outL.joinSilent(outL);
            p.outR.joinSilent(outR);
            tapMod[size_t(k)].last = tapCutoff(k, 0);
            tapMod[size_t(k)].ins = insertOf(k);
        }
        tapMask |= route;
        if (route == tapRoute) return;
        tapRoute = route;
        for (Voice& v : voices)
            if (v.tap != tapOf(v)) reroute(v, std::max(genPos, v.busT));
    }
    // Silence at once: no bus of the tracks' effects, every voice on the left and right buses (reset, change of mode).
    void dropTaps() noexcept {
        for (int k = 0; k < kTracks; ++k) {
            Tap& p = taps[size_t(k)];
            if (tapMask >> k & 1u)
                for (auto* d : {&p.dL, &p.dR, &p.sL, &p.sR}) std::fill(d->begin(), d->end(), 0.0);
            p.vL = p.vR = p.sigL = p.sigR = 0;
            trackFx[size_t(k)].clearAll();
            returnDelay(k);
            returnLines(k);
            tapMod[size_t(k)] = TapMod{};
        }
        for (Voice& v : voices) v.tap = -1;
        tapMask = tapRoute = keySources = 0;
    }
    // A pair of delay lines for track k's Delay block when it plays and has none (none free: it lets the sound
    // through until one is); its pair back once the block has faded out.
    void lendDelay(int k, const FxParams& fp) noexcept {
        detail::FxChain& f = trackFx[size_t(k)];
        if (f.hasDelayLines()) {
            if (!fxBlockHeard(fp, FxBlock::Delay) && f.delayIdle()) returnDelay(k);
            return;
        }
        if (!fxBlockHeard(fp, FxBlock::Delay) || delayRing == 0) return;
        for (int j = 0; j < kDelayPool; ++j) {
            if (delayUsed >> j & 1u) continue;
            delayUsed |= 1u << j;
            delaySlot[size_t(k)] = int8_t(j);
            float* l = delayPool.data() + size_t(2 * j) * delayRing;
            std::fill(l, l + 2 * size_t(delayRing), 0.0f);
            f.setDelayLines(l, l + delayRing, delayRing - 1);
            return;
        }
    }
    // A set of lines for each of track k's Flanger, Tape, Chorus and Reverb that plays and has none (linePools); a set
    // back once its block has faded out (OA15).
    void lendLines(int k, const FxParams& fp) noexcept {
        detail::FxChain& f = trackFx[size_t(k)];
        for (size_t i = 0; i < linePools.size(); ++i) {
            const int b = detail::FxChain::kLentBlocks[i];
            LinePool& pool = linePools[i];
            const bool heard = fxBlockHeard(fp, FxBlock(b));
            if (f.hasLines(b)) {
                if (!heard && f.linesIdle(b)) returnLines(k, i);
                continue;
            }
            if (!heard || !pool.mem || ~pool.used == 0) continue;
            const int j = std::countr_zero(~pool.used);
            pool.used |= uint64_t(1) << j;
            pool.slot[size_t(k)] = int8_t(j);
            float* m = pool.mem.get() + size_t(j) * pool.size;
            std::fill(m, m + pool.size, 0.0f);
            f.setLines(b, m);
        }
    }
    // Gives track k's set of lines of block kLentBlocks[i] back to its pool.
    void returnLines(int k, size_t i) noexcept {
        LinePool& pool = linePools[i];
        const int j = pool.slot[size_t(k)];
        if (j < 0) return;
        trackFx[size_t(k)].setLines(detail::FxChain::kLentBlocks[i], nullptr);
        pool.used &= ~(uint64_t(1) << j);
        pool.slot[size_t(k)] = -1;
    }
    void returnLines(int k) noexcept {
        for (size_t i = 0; i < linePools.size(); ++i) returnLines(k, i);
    }
    // Gives track k's delay lines back to the shared pool (delayPool) once its Delay block is off and silent.
    void returnDelay(int k) noexcept {
        const int j = delaySlot[size_t(k)];
        if (j < 0) return;
        trackFx[size_t(k)].setDelayLines(nullptr, nullptr, 0);
        delayUsed &= ~(1u << j);
        delaySlot[size_t(k)] = -1;
    }
    // The settings of track k's effects for this render: its own, moved by the LFOs of its last note that target
    // Track FX; back to its own when none does.
    void modulateFx(int k) noexcept {
        TapMod& tm = tapMod[size_t(k)];
        bool any = false;
        if (tm.voice >= 0) {
            const Voice& v = voices[size_t(tm.voice)];
            if (v.on && v.track == k)
                for (int j = 0; j < kLfos; ++j) any |= v.lfoFx[size_t(j)] != 0;
            if (any) {
                FxParams f = fxOf(k).fx;
                for (int j = 0; j < kLfos; ++j)
                    if (v.lfoFx[size_t(j)] != 0) applyFxMod(f, v.lfo[size_t(j)].set.fxParam, v.lfoFx[size_t(j)]);
                trackFx[size_t(k)].set(f);
            }
        }
        // No longer moved: its own settings at once (otherwise they come at the start of each render, as before).
        if (!any && tm.fxMoved) trackFx[size_t(k)].set(fxOf(k).fx);
        tm.fxMoved = any;
    }
    // Octaves added to the cutoff of track k's filter after n more samples: its envelope, brought forward
    // by n samples, times its amount, the note of its last attack (key tracking around C4) and the LFO of that note
    // (Cutoff target).
    double tapCutoff(int k, uint32_t n) noexcept {
        TapMod& tm = tapMod[size_t(k)];
        const TrackFx& f = fxOf(k);
        bool held = false;
        for (const Voice& v : voices)
            if (v.on && v.track == k && !v.fading() && v.stage != 4) {
                held = true;
                break;
            }
        if (tm.stage != 0 && tm.stage != 3 && !held) tm.stage = 3;
        double dt = double(n) / double(hostRate());
        auto rate = [](double ms) { return 1000.0 / std::clamp(ms, 1.0, double(kFxEnvMsMax)); };
        const double sus = std::clamp(f.envSustain, 0.0, 1.0);
        while (dt > 0 && tm.stage != 0) {
            if (tm.stage == 1) {  // attack: up to 1 in Attack ms
                const double need = (1 - tm.env) / rate(f.envAttackMs);
                if (dt < need) {
                    tm.env += dt * rate(f.envAttackMs);
                    dt = 0;
                } else {
                    tm.env = 1;
                    dt -= need;
                    tm.stage = 2;
                }
            } else if (tm.stage == 2) {  // decay: down to the sustain in Decay ms (from 1), then held
                const double r = rate(f.envDecayMs) * (1 - sus);
                tm.env = r > 0 ? std::max(sus, tm.env - dt * r) : sus;
                dt = 0;
            } else {  // release: down to 0 in Release ms (from 1)
                tm.env = std::max(0.0, tm.env - dt * rate(f.envReleaseMs));
                if (tm.env == 0) tm.stage = 0;
                dt = 0;
            }
        }
        double oct = std::clamp(f.envOct, -kFxEnvOctMax, kFxEnvOctMax) * tm.env;
        oct += std::clamp(f.keyTrack, 0.0, 1.0) * (tm.note - 60) / 12;
        if (tm.voice >= 0) {
            const Voice& v = voices[size_t(tm.voice)];
            if (v.on && v.track == k) oct += v.lfoCut / 1200;
        }
        return oct;
    }
    // The buses of the tracks' effects rendered, through the effects of their track, into the mix and the sends of
    // the delay (after the effects); a drained bus stops once its tail has died out. The Insert mixes the bus
    // before and after its effects, moved in a straight line over the render when it changes.
    void mixTaps(float* left, float* right, uint32_t n) noexcept {
        // The tracks that key a compressor first, their sound before its effects kept as peaks.
        keyReady = 0;
        const uint64_t first = tapMask & keySources;
        for (int k = 0; k < kTracks; ++k)
            if (first >> k & 1u) mixTap(k, left, right, n);
        for (int k = 0; k < kTracks; ++k)
            if ((tapMask & ~first) >> k & 1u) mixTap(k, left, right, n);
    }
    // One track's effects bus for n host samples: resampled, through its chain, mixed by its Insert into the mix
    // and the sends (see mixTaps).
    void mixTap(int k, float* left, float* right, uint32_t n) noexcept {
        float* const l = tapL.data();
        float* const r = tapR.data();
        {
            Tap& p = taps[size_t(k)];
            p.outL.render(p.bufL.data(), bufBase, l, n);
            p.outR.render(p.bufR.data(), bufBase, r, n);
            if (keySources >> k & 1u) {
                float* key = keyBuf.data() + size_t(k) * kChunk;
                for (uint32_t i = 0; i < n; ++i) key[i] = std::max(std::fabs(l[i]), std::fabs(r[i]));
                keyReady |= uint64_t(1) << k;
            }
            if (outputMuted) {
                // Sound not kept (setOutputMuted): the bus gives silence, its effects are not run, only its drain
                // follows as below (a silent bus no longer routed stops) (optimisation review 22/11/2026, O1).
                const bool idle = p.vL == 0 && p.vR == 0 && p.sigL == 0 && p.sigR == 0;
                if (!(tapRoute >> k & 1u) && idle) {
                    tapMask &= ~(uint64_t(1) << k);
                    trackFx[size_t(k)].clearAll();
                    returnDelay(k);
                    returnLines(k);
                }
                return;
            }
            const int8_t sc = fxOf(k).fx.sideChain;
            if (sc >= 0 && sc < kTracks && sc != k)
                trackFx[size_t(k)].setKey(keyReady >> sc & 1u ? keyBuf.data() + size_t(sc) * kChunk : nullptr);
            TapMod& tm = tapMod[size_t(k)];
            const double from = tm.last;
            tm.last = tapCutoff(k, n);
            const double ins = insertOf(k);
            const bool dry = ins < 1 || tm.ins < 1;
            if (dry) {
                std::copy(l, l + n, dryL.data());
                std::copy(r, r + n, dryR.data());
            }
            trackFx[size_t(k)].setBpm(seqBpm());  // the Sync of the Phaser, the Flanger and the Chorus
            modulateFx(k);
            trackFx[size_t(k)].process(l, r, n, from, tm.last);
            if (dry) {
                const double step = (ins - tm.ins) / double(n);
                for (uint32_t i = 0; i < n; ++i) {
                    const float w = float(tm.ins + step * double(i + 1));
                    l[i] = dryL[i] + (l[i] - dryL[i]) * w;
                    r[i] = dryR[i] + (r[i] - dryR[i]) * w;
                }
            }
            tm.ins = ins;
            const float s = sendLive ? float(sendNow[size_t(k)]) : 0.0f;
            float peak = 0;
            for (uint32_t i = 0; i < n; ++i) {
                left[i] += l[i];
                right[i] += r[i];
                peak = std::max({peak, std::fabs(l[i]), std::fabs(r[i])});
            }
            if (s != 0)
                for (uint32_t i = 0; i < n; ++i) {
                    sendL[i] += l[i] * s;
                    sendR[i] += r[i] * s;
                }
            if (busBLive)  // Send B
                if (const auto b = float(std::clamp(tracks[size_t(k)].mix.sendB, 0.0, 1.0)); b != 0)
                    for (uint32_t i = 0; i < n; ++i) {
                        sendBL[i] += l[i] * b;
                        sendBR[i] += r[i] * b;
                    }
            const bool idle = p.vL == 0 && p.vR == 0 && p.sigL == 0 && p.sigR == 0;
            if (!(tapRoute >> k & 1u) && idle && peak < 1e-7f) {
                tapMask &= ~(uint64_t(1) << k);
                trackFx[size_t(k)].clearAll();
                returnDelay(k);
                returnLines(k);
            }
        }
    }

    // Time of the echoes in ms: a division of the tempo (that of the host in Host sync), or the time set.
    double delayMs() const noexcept {
        const DelayParams& d = global.delay;
        if (!d.sync) return d.timeMs;
        return 60000.0 / seqBpm() * kDelayDivisionBeats[std::min<size_t>(d.division, kDelayDivisions - 1)];
    }
    // Passes the current delay settings (time from the tempo or in ms) to the stereo delay.
    void setDelay() noexcept {
        const DelayParams& d = global.delay;
        delay.set(delayMs(), d.feedback, d.hiCutHz, d.level, d.pingPong);
    }
    // 3-channel render of the n samples at offset a of the block: the voice events of each chip up to the end of the
    // slice, then the chips, the copies of the separate track outputs, the DMA tracks of the STE and the previews.
    void flushChips(const Outputs& out, uint32_t a, uint32_t n) noexcept {
        float* left = out.left + a;
        float* right = out.right + a;
        const uint64_t end = chips[0].cycleAtSample(samples - base + n);
        const int nc = chipCount();
        // Mixed for the YM: the DMA tracks on their buses first, the mix of each tick read from them.
        const bool mixYm = ymMixOn();
        const uint64_t pcmTracks = mixYm ? renderPcm3(n) : 0;
        for (int k = 0; k < nc; ++k) advanceChip(k, end);
        captureUntil(end);
        if (outputMuted) {
            flushChipsMuted(out, a, n, mixYm, pcmTracks);
            return;
        }
        // Mono output of the prototype in 3-channel mode: voices centred (cos π/4 × √2 = 1). Levels: the whole
        // mix at Master (with the STE, Master on the left and Master 2 on the right), whatever the number of chips:
        // Multi-PSG has no Master per chip, 2 PSG included (Indus, 08/11/2026 13:20). A chip's or a track's own
        // output takes Master.
        const double g = gain3 * global.master * masterUnit;
        std::fill(left, left + n, 0.0f);
        // Meters: oscilloscope points in these samples, reset before the sum of the channels.
        const uint64_t from = samples - base;
        const double step = meterSampleStep();
        const size_t points = std::min(meterPointsBefore(from + n, step), meterAt.size());
        for (size_t j = 0; j < points; ++j)
            meterAt[j] = uint32_t(std::ceil(double(meterIndex + j) * step) - double(from));
        chipLevelCount = n;
        clearScopes(points);
        if (focusTrack >= 0) std::fill(focusHost.begin(), focusHost.begin() + std::ptrdiff_t(n), 0.0f);
        bool sided = false;  // a PSG strip whose right side differs from its left
        const bool ymStereoAny = global.ymStereoAny();
        for (int k = 0; k < kMaxChips; ++k) {
            float* o = out.chip[size_t(k)] ? out.chip[size_t(k)] + a : nullptr;
            if (k >= nc) {
                if (o) std::fill(o, o + n, 0.0f);
                continue;
            }
            focusChipBefore(k);
            // The YM voices in stereo: ABC or ACB, their side (−1 right to 1 left) rendered with the chip.
            const bool ymStereo = global.ymStereo[size_t(k)] != 0;  // this PSG's own setting
            const float w = ymStereo ? float(std::min<int>(global.ymWidth[size_t(k)], 100)) / 100.0f : 0.0f;
            chips[size_t(k)].setPan(global.ymStereo[size_t(k)] == 2 ? std::array<float, 3>{w, -w, 0.0f}
                                                         : std::array<float, 3>{w, 0.0f, -w});
            chips[size_t(k)].setSideOut(ymStereo ? chipSide.data() : nullptr);
            chips[size_t(k)].render(chipBuf.data(), n, chipLevels.data());
            chips[size_t(k)].setSideOut(nullptr);
            meterChip(k, points);
            focusChip(k, n);
            // Its PSG strip, on the mix (each side its own with stereo outputs) and on its own output; then
            // its machine's LMC1992.
            const auto [ll, lr] = lmcGains(k, true);
            const bool stereoOut = global.ste && !mixYm;
            const float cg = global.chipGain[size_t(k)] * (stereoOut ? ll : 0.5f * (ll + lr)),
                        cr = global.chipGainR[size_t(k)] * (stereoOut ? lr : 0.5f * (ll + lr));
            // Multi-PSG plays on a stereo Master, each PSG on the side its strip sends it to. With the YM
            // voices in stereo, left = cg × (mono + side), right = cr × (mono − side).
            if (ymStereo) {
                if (!sided) std::fill(ymSide.begin(), ymSide.begin() + std::ptrdiff_t(n), 0.0f);
                sided = true;
                for (uint32_t i = 0; i < n; ++i) ymSide[i] += chipBuf[i] * (cr - cg) - (cr + cg) * chipSide[i];
            } else if (cr != cg && (stereoOut || nc > 1)) {
                if (!sided) std::fill(ymSide.begin(), ymSide.begin() + std::ptrdiff_t(n), 0.0f);
                sided = true;
                for (uint32_t i = 0; i < n; ++i) ymSide[i] += chipBuf[i] * (cr - cg);
            }
            if (cg != 1.0f)
                for (uint32_t i = 0; i < n; ++i) chipBuf[i] *= cg;
            for (uint32_t i = 0; i < n; ++i) left[i] += chipBuf[i];
            if (ymStereo)
                for (uint32_t i = 0; i < n; ++i) left[i] += cg * chipSide[i];
            if (o) {
                std::copy(chipBuf.begin(), chipBuf.begin() + std::ptrdiff_t(n), o);
                output(o, n, gain3 * global.master * masterUnit);
            }
        }
        for (int tr = 0; tr < kTracks; ++tr) {
            float* o = out.track[size_t(tr)] ? out.track[size_t(tr)] + a : nullptr;
            if (!role(tr).ym() || !trackOut(tr)) {
                if (o) std::fill(o, o + n, 0.0f);
                continue;
            }
            shadow[size_t(tr)].render(o ? o : scratch.data(), n);
            if (o) output(o, n, gain3 * global.master * masterUnit);
        }
        // STE machine: the buses of the DMA tracks are added to the chip, the output becomes stereo; mixed for
        // the YM, the chip has played them and the output stays mono.
        const bool pcmOut = global.ste && !mixYm;
        if (global.ste) flushPcm3(out, a, n, points, mixYm ? pcmTracks : renderPcm3(n));
        if (focusTrack >= 0) focusKeep(n);
        const bool stereoMaster = pcmOut || nc > 1 || ymStereoAny;  // Multi-PSG: always stereo
        meterIndex += points;
        meterPos = uint32_t((meterPos + points) % kScopePoints);
        // Unit of the buses (32-channel) in that of the chips.
        const double chipUnit = std::sqrt(2.0) / gain3;
        mixDrumPreview(left, nullptr, n, chipUnit);
        mixDigiPreview(left, nullptr, n, chipUnit);
        if (stereoMaster) {
            std::copy(left, left + n, right);
            if (sided)
                for (uint32_t i = 0; i < n; ++i) right[i] += ymSide[i];
            if (pcmOut) {
                filterDma(n);
                for (uint32_t i = 0; i < n; ++i) {
                    left[i] += float(pcmHostL[i] * chipUnit);
                    right[i] += float(pcmHostR[i] * chipUnit);
                }
            }
            dmaBank.mixPreview(left, right, n, double(hostRate()), chipUnit);
            // Stereo: a level per side.
            monoOut(left, right, n);
            output(left, n, gain3 * masterLeft() * masterUnit);
            output(right, n, gain3 * masterRight() * masterUnit);
        } else {
            dmaBank.mixPreview(left, nullptr, n, double(hostRate()), chipUnit);
            output(left, n, g);
            std::copy(left, left + n, right);
        }
    }

    // Oscilloscope points [meterPos, meterPos + points) set to 0 before the sum of the channels, in the rows that may
    // hold something (scopeDirty, OA6): the others are 0 already.
    void clearScopes(size_t points) noexcept {
        for (uint64_t m = scopeDirty; m; m &= m - 1) {
            const int t = std::countr_zero(m);
            for (auto* scopes : {&meterScope, &meterScopeD}) {
                auto& scope = (*scopes)[size_t(t)];
                for (size_t j = 0; j < points; ++j) scope[(meterPos + j) % kScopePoints] = 0;
            }
            uint32_t& cleared = scopeCleared[size_t(t)];
            cleared = uint32_t(std::min<size_t>(cleared + points, kScopePoints));
            if (cleared >= kScopePoints) scopeDirty &= ~(uint64_t(1) << t);
        }
    }
    // flushChips while the sound is not kept (setOutputMuted): the chips, the track shadows, the DMA buses and the
    // previews move on as they would, their sound being silence, and the outputs are 0. No meter, no mix, no
    // filterDma (the STE low-pass on zeros) and no output law (optimisation review 27/11/2026, OA3). The meters' time
    // base moves on, their points cleared; the low-passes of the DMA sound start again from silence when the sound is
    // kept again (Engine::setOutputMuted), as the other filters do.
    void flushChipsMuted(const Outputs& out, uint32_t a, uint32_t n, bool mixYm, uint64_t pcmTracks) noexcept {
        float* left = out.left + a;
        float* right = out.right + a;
        const int nc = chipCount();
        for (int k = 0; k < kMaxChips; ++k) {
            float* o = out.chip[size_t(k)] ? out.chip[size_t(k)] + a : nullptr;
            if (k < nc) {
                // No focus while nothing is heard: it starts again in time with the output at the next render that
                // asks for it (setFocus), instead of being resampled for nothing (optimisation review 04/12/2026).
                chips[size_t(k)].setFocus(0);
                chips[size_t(k)].render(chipBuf.data(), n, nullptr);
            }
            if (o) std::fill(o, o + n, 0.0f);
        }
        for (int tr = 0; tr < kTracks; ++tr) {
            float* o = out.track[size_t(tr)] ? out.track[size_t(tr)] + a : nullptr;
            if (role(tr).ym() && trackOut(tr)) shadow[size_t(tr)].render(o ? o : scratch.data(), n);
            if (o) std::fill(o, o + n, 0.0f);
        }
        const uint64_t from = samples - base;
        const size_t points = std::min(meterPointsBefore(from + n, meterSampleStep()), meterAt.size());
        // The DMA meters' buckets moved on with the time base, then every scope point cleared (review 27/11/2026, Q5).
        if (global.ste) flushPcm3(out, a, n, points, mixYm ? pcmTracks : renderPcm3(n));
        clearScopes(points);
        meterIndex += points;
        meterPos = uint32_t((meterPos + points) % kScopePoints);
        // The previews keep their place (their sound dropped with the rest: they only add, the outputs cleared after).
        const double chipUnit = std::sqrt(2.0) / gain3;
        mixDrumPreview(left, nullptr, n, chipUnit);
        mixDigiPreview(left, nullptr, n, chipUnit);
        dmaBank.mixPreview(left, right, n, double(hostRate()), chipUnit);
        std::fill(left, left + n, 0.0f);
        std::fill(right, right + n, 0.0f);
    }

    // Renders samples [a, b) of the block in the current mode and adds them to the sample count.
    void flush(const Outputs& out, uint32_t a, uint32_t b) noexcept {
        if (b <= a) return;
        if (studio()) flushStudio(out, a, b - a);
        else flushChips(out, a, b - a);
        // Master effects on the main output, then Master Mono again: the phaser and the flanger spread it.
        // None in 3ch and 2x3ch, which a real ST can play (Indus, 03/11/2026): their settings stay, off. The
        // Chorus and the Reverb play on the send bus.
        fx.set(studio() ? masterInserts() : MasterFxParams{});
        strip.set(studio() ? global.strip : MasterStripParams{});  // the mastering stage, studio modes only
        if (!studio()) {
            cmpAmt = 0;
            cmpGain = 1;
        }
        if (outputMuted) {
            // Sound not kept (setOutputMuted): no MASTER FX, no meters (optimisation review 22/11/2026, O1).
        } else if ((fx.live() || strip.live() || (studio() && (global.strip.compare || cmpAmt > 0))) && out.left &&
            out.right) {
            fx.setBpm(seqBpm());  // the Sync of the Phaser and the Flanger
            masterOut(out.left + a, out.right + a, b - a);
        } else if (out.left && out.right) {
            float pk = 0;
            for (uint32_t i = a; i < b; ++i) pk = std::max({pk, std::fabs(out.left[i]), std::fabs(out.right[i])});
            masterInPeak = std::max(masterInPeak, pk);
            masterOutPeak = std::max(masterOutPeak, pk);
        }
        samples += b - a;
    }

    // Silence at once, without a fade (reset, change of mode): the voices, the buses and their slopes, the meters,
    // the previews and the echoes. The chips and the time base are restarted separately (restartTimeline), always
    // right after it.
    void killAll() noexcept {
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = voices[size_t(i)];
            v = Voice{};
            vch[size_t(i)].invalidate();
        }
        heldOn.fill(false);  // the notes a Digidrum hit keeps go too: they would come back alone
        vL = vR = sigL = sigR = 0;
        digiPreviewSlot = -1;
        slopeWritten = false;
        std::fill(dL.begin(), dL.end(), 0.0);
        std::fill(dR.begin(), dR.end(), 0.0);
        std::fill(sL.begin(), sL.end(), 0.0);
        std::fill(sR.begin(), sR.end(), 0.0);
        for (SteBus& b : steBus) {  // the DMA bus of each STE machine
            b.vL = b.vR = b.sigL = b.sigR = 0;
            b.slopeWritten = false;
            for (auto* d : {&b.dL, &b.dR, &b.sL, &b.sR}) std::fill(d->begin(), d->end(), 0.0);
        }
        vSL = vSR = sigSL = sigSR = 0;
        std::fill(dSL.begin(), dSL.end(), 0.0);
        std::fill(dSR.begin(), dSR.end(), 0.0);
        std::fill(sSL.begin(), sSL.end(), 0.0);
        std::fill(sSR.begin(), sSR.end(), 0.0);
        for (size_t t = 0; t < size_t(kTracks); ++t) {
            std::fill(dT[t].begin(), dT[t].end(), 0.0);
            std::fill(sT[t].begin(), sT[t].end(), 0.0);
            vT[t] = sigT[t] = 0;
            wroteT[t] = false;
        }
        meterPeak.fill(0);
        meterPeakR.fill(0);
        for (auto& scope : meterScope) scope.fill(0);
        for (auto& scope : meterScopeD) scope.fill(0);
        scopeDirty = 0;
        std::fill(dF.begin(), dF.end(), 0.0);
        vF = 0;
        wroteF = false;
        dmaBank.stopPreview();
        echoClear();
        // The buckets and levels of the meters, the master effects and the tracks' buses: restartTimeline, which
        // always follows (Engine::reset, a change of mode), clears them; they were cleared twice (optimisation review
        // 27/11/2026, OA13).
    }

    // New time base: chips, buses and outputs start again from zero (reset, change of mode or machine).
    void restartTimeline() noexcept {
        for (int k = 0; k < kMaxChips; ++k) {
            chips[size_t(k)].reset();
            cache[size_t(k)] = ChipCache{};
            regs[size_t(k)].fill(0);
            regs[size_t(k)][7] = 0x3f;  // as the chip after its reset (Ym2149::reset): every tone and noise off
            r13Written[size_t(k)] = false;
        }
        cap.chip = -1;  // a take stops with the time base
        digiCmd = filledDigiCmd();
        digiHxxRow = {};
        laneDigiCh = filledLaneDigiCh();
        outL.reset();
        outR.reset();
        for (SteBus& b : steBus) {  // the DMA bus of each STE machine
            b.outL.reset();
            b.outR.reset();
            b.lpL.reset();
            b.lpR.reset();
        }
        for (int t = 0; t < kTracks; ++t)
            if (trackOut(t)) outT[size_t(t)].reset();
        outF.reset();
        for (int t = 0; t < kShadows; ++t)
            if (trackOut(t)) shadow[size_t(t)].reset();
        shadowMute.fill(0);
        for (auto& sv : shadowVol) sv.fill(0);
        // The delay starts again at the next render (updateSendLive), without its echoes.
        sendLive = delayLive = false;
        delay.reset();
        fx.reset();  // without their tails
        sendFx.clearAll();  // the send bus too
        sendFxB.clearAll();  // and the second send bus, Send B
        busBLive = false;
        strip.reset();
        for (detail::MasterBiquad& f : retF) f.clear();
        duckEnv = 0;
        dropTaps();  // the effects of the tracks too
        genPos = bufBase = 0;
        base = samples;
        ymMixK = 0;  // the ST replay's tick count restarts with the time base
        ymMixR7 = false;
        restartLfoRuns(0);  // the cycles start again
        meterIndex = 0;
        for (auto& d : meterD) std::fill(d.begin(), d.end(), 0.0);
        for (auto& d : meterDD) std::fill(d.begin(), d.end(), 0.0);
        meterLevel.fill(0);
        meterLevelD.fill(0);
        meterSide.fill(false);
    }

    // -------------------------------------------------------------------- Sequencer (Sequencer.cpp)
    uint64_t at() noexcept;  // cycle of the current sample, voices computed up to there
    void seqLogPush(char op, int voice, int a = 0, int b = 0, double x = 0, double y = 0, double z = 0, int track = -1,
                    double bpm = 0, int entry = -1) noexcept;
    const SeqLane& seqLane(int track) const noexcept;
    const SeqLane& nextSeqLane(int track, const SeqLane& l) const noexcept;
    int patternSteps(int pattern) const noexcept;
    int trackLen(int track) const noexcept;
    int trackStep(int track) const noexcept;
    int64_t trackBase(int track) const noexcept;
    int clipStart(int track) const noexcept;
    // Session view: a clip launched on a track (-1: all of them, a scene; pattern -1: stopped), the clips
    // queued applied at the start of the pattern played, the arrangement back.
    void sessionLaunch(int track, int pattern, uint64_t c, bool flip = false) noexcept;
    void sessionApply(uint64_t c, bool legatoOnly = false) noexcept;
    void sessionStep(uint64_t c, bool wrap) noexcept;  // each step of the session: quantization, follow actions
    void sessionSet(int track, int pattern, bool legato, uint64_t c, bool flip = false) noexcept;
    int sessionFollow(int track, int from) noexcept;
    void sessionOff() noexcept;
    int64_t sessionEntryFrom(int track) const noexcept;  // where a track's clip clock starts as the session begins
    // The division of the track's steps: a step of the track lasts p / q steps of the Song; false when it
    // has none (the Song's).
    bool trackDiv(int track, int& p, int& q) const noexcept;
    void rowOf(int i, double stepSamp, uint64_t c) noexcept;     // the step of a track: switches, commands, notes
    void divRow(int i, double stepSamp, uint64_t c) noexcept;    // the steps of a divided track in the Song's step
    double seqNote(const SeqLane& l, int track, int voice, int s) const noexcept;
    double seqBpm() const noexcept;
    double stepsPerBeat() const noexcept;
    int halfPulsesPerStep() const noexcept;
    // Ticks: cadence in ticks, duration of row `step` in ticks, and in half MIDI pulses.
    bool ticksTiming() const noexcept;
    uint64_t tickNow(uint64_t c) const noexcept;
    // The routine's clock: the start of the step that rowOf plays in 16.16 ticks (-1: not the Ticks timing
    // of the internal clock at its own speed), and the release's position while a gate releases its voice.
    int64_t stepPos16 = -1, relPos16 = -1;
    int lateTicks = 0;  // the ticks of a step played late by Dxx (0: the row's)
    // The sample of the last row's tick (render samples, as cycleAtSample counts them), its tick and the phase past it
    // there (-1: none, not the Ticks timing of the internal clock at its own speed): from it, the sample of any tick
    // at the same rate.
    int64_t tickAnchorT = -1;
    uint64_t tickAnchorS = 0;
    double tickAnchorPh = 0;
    // Frames played: the routine that plays framesPlayed of every framesOf VBL frames holds the others. The
    // engine holds its replay too: once a tick followed by frames not played is played, the tracks' countdowns, the
    // sequencer's clock and the frames of the voices wait as many frames (the render goes on: the chip, its timers
    // and the samples sound on), which dates every tick at the VBL frame the routine plays it in.
    // phase, low: the frame gone by since the frames of the tick in progress (a compensated sum, as the sequencer's);
    // tick: that tick since the Play; done: its hold looked at; c0: the cycle of tick 0 (kNever: the next sample
    // counted); heldC: the cycles held since; left: samples of the hold in progress; frozen: the sequencer waits too
    // (internal clock; the host's and the MIDI clock's rows keep their time); from: the sample after the last one
    // counted; held: frames held since the engine started (their samples and cycles: no drift); live: counting
    // since the render before.
    struct FrameClock {
        double phase = 0, low = 0;
        uint64_t tick = 0, left = 0, from = 0, held = 0, c0 = kNever, heldC = 0;
        bool done = false, frozen = false, live = false;
    } frameClk;
    bool framesHeld() const noexcept { return global.timing == SeqTiming::Ticks && global.framesOn(); }
    void frameClockRun(uint64_t g) noexcept;
    void frameHold(uint64_t frames) noexcept;
    // The routine's gate time (gateTime of ReplayModel): the step's d (16.16 ticks) times the gate (1/32768), less a
    // sample of the capture (48 kHz) in 16.16 ticks.
    int32_t sample16() const noexcept { return int32_t(std::lround(65536.0 * double(vblMilli()) / 1000 / 48000)); }
    int64_t gatePos16(double gate, int ticks) const noexcept {
        const uint32_t g15 = uint32_t(std::clamp<long>(std::lround(gate * 32768), 0, 65535));
        const uint32_t d = uint32_t(ticks) << 16, hi = d >> 16, lo = d & 0xffff;
        const int32_t s16 = sample16();
        int32_t x = int32_t(((hi * g15) << 1) + ((lo * g15) >> 15));
        if (x < s16) x = s16;
        return x - s16;
    }
    int lineTicks(int step) const noexcept;
    int lineHalves(int step) const noexcept;
    double swingFactor(int step) const noexcept;
    // The Player's Speed in the internal clock (tempoScale; 1 otherwise), and xx ticks in samples at that speed.
    double rowScale() const noexcept { return global.seqClock == SeqClock::Internal ? tempoScale : 1.0; }
    double tickSamples(int xx) const noexcept;
    double swingAmount() const noexcept;
    double stepPpq(int64_t k) const noexcept;
    int64_t stepAt(double ppq) const noexcept;
    uint32_t seqHash(int64_t stepAbs, int a, uint32_t salt) const noexcept;
    bool cndPass(int cv, int64_t cycle, int track) const noexcept;
    int64_t cndCycle(int track, int len) const noexcept;
    void lateRowNow(int i, uint64_t c) noexcept;
    double seqLevel(int track, double vol) const noexcept;
    // Subtracted volume: the steps a VOL takes off the notes of the track (0 where VOL stays scaled).
    uint8_t seqSub(int track, double vol) const noexcept;
    bool volSubtracts(int track) const noexcept;
    // A level that holds VOL (track level x VOL / 15) without it, when `sub` steps of VOL are taken off.
    static double subLevel(double level, uint8_t sub) noexcept {
        if (sub == 0) return level;
        if (sub >= 15) return 1;  // VOL 0: every step taken off
        const double l = level * 15.0 / (15 - sub);
        return std::fabs(l - std::round(l * 1e9) / 1e9) < 1e-12 ? std::round(l * 1e9) / 1e9 : l;
    }
    void resetSeq() noexcept;
    // from: Song entry where playback starts (-1: the first); logged: the stop is logged ('!').
    void seqStart(uint64_t c, int from = -1, int fromStep = 0, bool resume = false) noexcept;
    void seqHalt(uint64_t c, bool logged = true) noexcept;
    void clearLanes(bool full) noexcept;
    void laneOff(int i, uint64_t c) noexcept;
    void selectPattern(int pattern) noexcept;
    void applyQueue() noexcept;
    void songArm() noexcept;
    void songQueue(int pos) noexcept;
    bool songOnPattern(uint64_t c) noexcept;
    // Extended Song.
    bool songActive() const noexcept;
    int songEntryPattern(int entry) const noexcept;
    int songEntrySteps(int entry) const noexcept;
    int songLoopTarget(int entry) const noexcept;
    int songPassOf(int entry) const noexcept;
    int songNext(int from, bool& wrapped) noexcept;
    void songQueueNext(int from) noexcept;
    void songLoopReset() noexcept;
    int songTempoAt(int entry, int step) const noexcept;
    int songSpeedAt(int entry, int step) const noexcept;
    int restFallback() const noexcept;
    void songNoteOff(uint64_t c) noexcept;
    void songOnWrap() noexcept;
    void songJump(int entry) noexcept;
    void songLocate(int entry, int step, uint64_t c, int pass = 0) noexcept;  // pass
    void songResumeLoop(int entry, int pass) noexcept;
    void seqTick(uint64_t c) noexcept;
    void seqSample(uint32_t dt) noexcept;
    void countInStart(int bars) noexcept;
    void countInSample(uint32_t dt) noexcept;
    double countBeatSamples() const noexcept;
    void hostClock(uint32_t dt) noexcept;
    void hostLocate(int64_t k, double ppq, double pps) noexcept;
    bool locateTo(int64_t last) noexcept;
    void metroTick() noexcept;
    void renderClicks(const Outputs& out, uint32_t n) noexcept;
    void laneStep(int i, double stepSamp, uint64_t c) noexcept;
    void heldStep(int i, const SeqLane& l, size_t s, double level, double stepSamp, bool arpOn, uint64_t c) noexcept;
    void relevel(int vi, int track, int ins, double level, uint64_t c) noexcept;
    // sub: the steps of a Subtracted VOL; -1: those of the track's lane.
    void setLevel(Voice& v, int track, int ins, double level, int sub = -1) noexcept;
    // Commands of the row (CMD row): Sxx before the duration of the row, Rxx after its notes.
    uint16_t lineCmd(int i, SeqCmd k) const noexcept;
    void laneSwitches(int i, uint64_t at) noexcept;
    void seqSpeedCmd() noexcept;
    void seqTempoCmd() noexcept;
    void laneCmd(int i, double stepSamp, uint64_t c) noexcept;
    void laneLineCmds(int i, double stepSamp, uint64_t c, bool late = false) noexcept;
    void bendFine(int i, uint64_t c) noexcept;  // the notes of track i that sound take its fine tune (Fxx)
    void applyShape(int i, uint64_t c) noexcept;  // the notes of track i that sound take its shape (Exx)
    void armSlideCurve(int i, SeqCmd kind, double perFrame, double stepSamp, uint64_t c) noexcept;
    void cutLine(int i, uint64_t c) noexcept;
    void wakeVbl(Voice& v, uint64_t c) const noexcept;
    template <class F> void forLaneVoices(int i, F&& f) noexcept;
    void retrigEnv(int i, uint64_t c) noexcept;
    void laneSample(int i, uint32_t dt) noexcept;
    void laneCount(int i, uint32_t dt) noexcept;
    void lanesCatchUp() noexcept;
    int64_t lanesDue(uint64_t& arps) const noexcept;  // arps: the tracks that run at each sample
    void laneTrigger(int i, double note, double level, int gen, double drumTr, int ins, uint64_t c) noexcept;
    bool digiYields(int i, double note) const noexcept;  // Digidrum priority Note
    void killLane(int vi, bool hard, uint64_t c, bool cut = false) noexcept;
    void laneArpGateOff(int i, uint64_t c) noexcept;            // track arpeggio's note let go at its gate
    void laneArpRun(int i, double phase, uint64_t c) noexcept;
    void laneArpNote(int i, bool first, uint64_t c) noexcept;
    bool laneTail(int i, uint64_t c) noexcept;
    void drumChordsRelease(int i, uint64_t c) noexcept;  // Chipdrum hits with a release on chord voices
    void applyMix(int vi, int m, uint64_t c) noexcept;
    void applyMixDef(int vi, int track, int ins, int m, uint64_t c) noexcept;
    void liveFx(int vi, int track, int ins, int fxv, uint64_t c) noexcept;
    bool polyAny(const SeqLane& l, int st) const noexcept;
    void polyAge(int i, uint64_t c) noexcept;
    void polyTrigger(int i, const SeqLane& l, int st, double level, int mix, int64_t gateHold, double drumTr, int ins,
                     uint64_t c) noexcept;
    void hardPoly(int i, uint64_t c, bool cut = false) noexcept;
    void polyStart(int i, int k, double note, double level, int mix, int64_t gateHold, double drumTr, int ins, int dur,
                   uint64_t c) noexcept;
    int slideTarget(int i, const SeqLane& l, int st, int& k) const noexcept;
    void armSlide(int vi, int i, const SeqLane& l, int st, double stepSamp, uint64_t c) noexcept;
    void armArpSlide(int i, const SeqLane& l, int st, double stepSamp) noexcept;
    void reshapeSlide(int vi, int cv) noexcept;
    void holdGlide(int vi, bool snap, uint64_t c) noexcept;
    void laneArpTick(int i, uint64_t c) noexcept;
    void setStepPan(int i, double pan, uint64_t c) noexcept;
    void setStepMix(int i, double insert, double send, uint64_t c) noexcept;
    void dropStepPans(uint64_t c) noexcept;
    void arpPulse(uint64_t c, int64_t pulse = kNoPulse, bool lanesToo = true, int weight = 1) noexcept;
    // Half pulses that the clock delivers: all of them for an odd division (1/64), whole clocks otherwise.
    bool arpHalves() const noexcept { return global.arpDivision % 2 != 0; }
    // Likewise for the sequencer on the MIDI clock: all of them at the 1/64 resolution, a step lasting a pulse and a
    // half; clockWeight: half pulses a clock stands for.
    bool seqHalves() const noexcept;
    int clockWeight() const noexcept { return seqHalves() ? 1 : 2; }
    void halfPulse(uint64_t c) noexcept;
    void seqMidiClock(uint64_t c) noexcept;
    void seqMidiPulse(uint64_t c, int weight) noexcept;
    void seqMidiStart() noexcept;
    void seqMidiStop(uint64_t c) noexcept;
    void seqSongPosition(int sixteenths) noexcept;

    // Event to apply at the next render(); nullptr (and counter) beyond kMaxEvents.
    Event* push(uint32_t offset, EventType type, int a, int b, double value) noexcept {
        if (eventCount >= kMaxEvents) {
            ++dropped;
            return nullptr;
        }
        Event& e = events[eventCount++];
        e = Event{};
        e.offset = offset;
        e.order = eventOrder++;
        e.type = type;
        e.a = int16_t(a);
        e.b = int16_t(b);
        e.value = value;
        return &e;
    }
};

}  // namespace stym::ymengine
