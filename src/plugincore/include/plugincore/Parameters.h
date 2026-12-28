// STYM2149 — plugincore: automatable parameters of the plugin (STYM2149_SPEC.md §7)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Parameter table, independent of JUCE: stable ids (never renamed after publication), names, ranges,
// defaults of the prototype (mkCh, GLOB and sliders). Values travel "in plain units" (units of the table: %, ms, Hz,
// choice index), in an array indexed by paramIndex().
//
// Sequencer parameters: free tempo, swing, gate of each track and global gate; the notes, patterns and tables
// are not parameters (§7).
#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "ymengine/Params.h"

namespace stym::plugin {

using ymengine::kTracks;

// Kind of value, which decides how the processor builds the host parameter (makeParameter) and how clampToSpec
// rounds it: Float on its step, Int on whole steps, Bool 0 or 1, Choice an index into ParamSpec::choices.
enum class ParamKind : uint8_t { Float, Int, Bool, Choice };
// Mapping of the normalised position t ∈ [0, 1]: linear, or geometric v = min × (max / min)^t.
enum class ParamScale : uint8_t { Linear, Log };

// Global settings.
enum class Global : uint16_t {
    Master,       // main level, 0-100 % (GLOB.master × 100)
    VoiceMode,    // 16 ch / Authentic 3ch / Multi-PSG 2 / 32 ch / 48 ch / 64 ch / Multi-PSG 3-16
    ChipClock,    // chip clock: Custom (ChipClockHz, 16 to 64 ch only) or a preset of ChipConfig.h
    OutputChain,  // output chain Raw / ST / STE
    Resampling,   // conversion to the host rate: sinc, AtariAudio averaging, Retro
    SteBass,      // bass of the LMC1992, -12 to +12 dB in steps of 2
    SteTreble,    // treble of the LMC1992
    VblRate,      // replay tick: 50 / 60 / 70 / 100 / 200 Hz, or Custom (VblHz)
    SoftClip,     // tanh saturation of the output
    Timer,        // effect timers: MFP 68901 or continuous
    FocusTrack,   // track played from the keyboard (1 to kTracks)
    MidiRouting,  // Omni (focused track) / Layer / per channel
    Velocity,     // accent / 4-bit volume / ignored
    BendRange,    // pitch bend range, semitones
    WheelDepth,   // vibrato of the mod wheel at full, cents
    ArpClock,     // arpeggio clock: internal / MIDI clock
    FreeTempo,    // sequencer tempo in Free run, 60-240 BPM
    Swing,        // sequencer swing, 50-75 %
    Gate,         // global gate, 5-95 % of the step (Indus's request)
    GateAll,      // global gate played by all tracks instead of their own
    Computer,     // ST / STE machine: STE DMA sound; that of chip 1 in Multi-PSG
    ChipClockHz,  // frequency of the Custom chip clock, played in 16 to 64 ch only (fourth DAW test)
    ArpSync,      // arpeggio cadence: Rate in Hz, or a division of the tempo (sixth DAW test)
    Master2,      // with MasterLink off, 0-100 %: the right output (seventh DAW test; no Master per chip)
    MasterPan,    // balance of the outputs, -100 (left only) to +100 (right only)
    MasterLink,   // Master sets both; off: Master the left output, Master2 the right one
    // Audio delay, fed by the Send of each track; 16 to 64 ch only (eighth DAW test).
    DelayOn,        // on/off
    DelaySync,      // time in ms, or a division of the tempo
    DelayDivision,  // kDelayDivisionBeats
    DelayTime,      // 10-2000 ms
    DelayFeedback,  // 0-90 %
    DelayHiCut,     // low-pass of each repeat, 500-20000 Hz
    DelayLevel,     // level of the echoes, 0-100 %
    DelayPingPong,  // echoes alternately left and right (stereo outputs)
    A4Hz,           // frequency of A4, from which every note is tuned (Tuning A4)
    // MIDI expression: what the bend, the wheel and the aftertouch drive; MPE in 16 to 64 ch (lower zone:
    // channel 1 the master, 2 to 16 a note each), with the bend range of its notes and what their CC74 drives.
    BendTarget,     // Pitch / Volume / Envelope
    WheelTarget,    // Off / Vibrato / Volume / Envelope / LFO
    Aftertouch,     // the targets of the wheel, for the channel and polyphonic pressure
    Mpe,            // MPE on/off (16 to 64 ch)
    MpeBendRange,   // semitones
    MpeSlide,       // Volume / Envelope / Vibrato
    DrumPads,       // MIDI channel of the drum pads: Off or 1-16, 10 by default
    // Curves of the velocity and of the aftertouch of a MIDI controller: Linear / Soft / Hard / S-curve.
    VelocityCurve,
    AftertouchCurve,
    MasterMono,  // the stereo outputs mixed to mono, one Master fader (Indus, 30/10/2026 03:49-03:55)
    // Master effects of the main output, 16 to 64 ch (Indus, 02/11/2026 12:45):
    // ymengine::MasterFxParams, the blocks in their order.
    FxFilter,          // Off / LP12 / LP24 / BP12 / HP12 / Notch / Comb
    FxCutoff,          // 20-20000 Hz
    FxResonance,       // 0-100 %
    FxPhaser,          // on/off (likewise FxFlanger, FxTape, FxChorus, FxReverb, FxComp)
    FxPhaserRate,      // 0.02-10 Hz
    FxPhaserDepth,     // 0-100 %
    FxPhaserFeedback,  // -100-100 %
    FxPhaserMix,       // 0-100 %
    FxFlanger,
    FxFlangerRate,     // 0.02-10 Hz
    FxFlangerDepth,    // 0-100 %
    FxFlangerFeedback, // -100-100 %
    FxFlangerMix,      // 0-100 %
    FxTape,
    FxDrive,        // 0-100 %
    FxWow,          // wow and flutter, 0-100 %
    FxChorus,
    FxChorusMode,   // Free / Slow / Fast / Slow+Fast / Ensemble
    FxChorusRate,   // 0.1-5 Hz
    FxChorusDepth,  // 0-100 %
    FxChorusMix,    // 0-100 %
    FxReverb,
    FxReverbSize,   // 0-100 %
    FxReverbDamp,   // 0-100 %
    FxReverbMix,    // 0-100 %
    FxComp,
    FxThreshold,    // -40-0 dB
    FxRatio,        // 1-20
    FxAttack,       // 0.1-100 ms
    FxRelease,      // 10-2000 ms
    FxMakeup,       // 0-24 dB
    // Sync of the Phaser, the Flanger and the Chorus (Indus, 04/11/2026 01:42): one cycle per division of the
    // tempo instead of the rate, 4/1 to 1/64 (the divisions of the LFO).
    FxPhaserSync,
    FxPhaserDiv,
    FxFlangerSync,
    FxFlangerDiv,
    FxChorusSync,
    FxChorusDiv,
    VblHz,  // replay tick of the Custom VBL rate, 1-400 Hz (Indus, 04/11/2026 03:19)
    // Drive, the first insert (Indus, 04/11/2026 02:23).
    FxDist,       // Off / Saturation / Overdrive / Distortion / Fuzz
    FxDistDrive,  // 0-100 %
    FxDistTone,   // 0-100 %
    FxDistMix,    // 0-100 %
    // The chain of the inserts (Indus, 05/11/2026 13:46-14:11): the Mix of the Compressor, a Bypass of the
    // inserts that keeps their settings, and their order: each place one of the nine effects (kFxChainMaster; six, the
    // inserts, earlier).
    FxCompMix,  // 0-100 %
    FxBypass,
    FxChain1,
    FxChain2,
    FxChain3,
    FxChain4,
    FxChain5,
    FxChain6,
    // The Chorus, the Reverb and the Delay of the send bus in the chain too (Indus, 05/11/2026 20:32).
    FxChain7,
    FxChain8,
    FxChain9,
    // Glide of the STE bass and treble changed during playback, 0 (at once, as on the STE) to 100 ms (Indus,
    // 07/11/2026 11:05).
    SteGlide,
    // One machine per chip of Multi-PSG (Indus, 08/11/2026 14:23 and 14:25): chips 2 to 16 each with the
    // settings that chip 1 takes from Computer, Chip Clock, Output Chain, STE Bass and STE Treble (machineParam).
    MachineFirst,
    MachineLast = MachineFirst + 15 * 5 - 1,
    // The strip of each PSG in the Mixer of Multi-PSG, before the Master (Indus, 09/11/2026 02:56-02:57):
    // Level, Level 2, Pan, Link, Mute and Solo of chips 1 to 16 (psgParam): an STE in stereo, its left and right
    // sides and their balance, as the Master's.
    PsgFirst,
    PsgLast = PsgFirst + 16 * 7 - 1,
    // One DMA channel per STE: its one DMA track; with Sample Mix, chip 1's eight sample tracks, mixed by
    // the 68000 and played by the YM (ST or STE, its voices A, B, C taken) or by the DMA (STE) (Indus, 11/11/2026
    // 05:48-06:00): Off / YM / DMA.
    SampleMix,
    // Master FX additions (Indus, 16/11/2026 20:16): the mastering stage (EQ, Multiband, Width, Limiter), the
    // return of the send buses, the Reverb's pre-delay, the second send bus (its Reverb) and Compare.
    // Mastering EQ (on/off): a low cut, a low shelf, two peaking mids (Hz, ±dB, Q) and a high shelf.
    MEq,
    MEqLowCut,
    MEqLowCutHz,
    MEqLowHz,
    MEqLowGain,
    MEqMid1Hz,
    MEqMid1Gain,
    MEqMid1Q,
    MEqMid2Hz,
    MEqMid2Gain,
    MEqMid2Q,
    MEqHighHz,
    MEqHighGain,
    // Multiband compressor (on/off): the two crossovers (Hz), then threshold (dB), ratio and gain (dB) of the low,
    // mid and high bands, and the attack and release shared by the three.
    MMulti,
    MMultiLow,
    MMultiHigh,
    MBand1Thr,
    MBand1Ratio,
    MBand1Gain,
    MBand2Thr,
    MBand2Ratio,
    MBand2Gain,
    MBand3Thr,
    MBand3Ratio,
    MBand3Gain,
    MMultiAttack,
    MMultiRelease,
    // Stereo width (on/off, 0-200 %), bass made mono below a frequency (on/off, Hz), limiter (on/off, ceiling in
    // dBTP, lookahead and release in ms).
    MWidth,
    MWidthAmount,
    MMonoBass,
    MMonoBassHz,
    MLimiter,
    MLimitCeiling,
    MLimitLook,
    MLimitRelease,
    // Return of the send buses (level in dB, low and high cuts in Hz), the Reverb's pre-delay (ms), the ducking of
    // the return by the dry signal (depth in dB, release in ms), the Reverb of the second send bus (on/off, size,
    // damping, mix, pre-delay) and Compare (A/B: the dry mix against the effects, at equal loudness).
    ReturnLevel,
    ReturnLowCut,
    ReturnHighCut,
    ReverbPreDelay,
    DuckDepth,
    DuckRelease,
    ReverbB,
    ReverbBSize,
    ReverbBDamp,
    ReverbBMix,
    ReverbBPre,
    FxCompare,
    Output,  // level of the application's outputs, after everything
    Count
};

// The settings of a machine, in the order of a block of MachineFirst.
enum class MachineField : uint8_t { Computer, Clock, Chain, Bass, Treble, Count };
inline constexpr int kMachineFields = int(MachineField::Count);
static_assert(int(Global::MachineLast) - int(Global::MachineFirst) + 1 == (ymengine::kMaxChips - 1) * kMachineFields);
// The parameter of a machine's setting: chip 0 (machine 1) the globals, chips 1 to 15 their block.
constexpr Global machineParam(int chip, MachineField f) noexcept {
    if (chip <= 0) {
        switch (f) {
        case MachineField::Computer: return Global::Computer;
        case MachineField::Clock: return Global::ChipClock;
        case MachineField::Chain: return Global::OutputChain;
        case MachineField::Bass: return Global::SteBass;
        default: return Global::SteTreble;
        }
    }
    return Global(int(Global::MachineFirst) + (chip - 1) * kMachineFields + int(f));
}
// The machine and the setting of a parameter of a block (chip 1 to 15), or chip -1.
constexpr std::pair<int, MachineField> machineOf(Global g) noexcept {
    if (g < Global::MachineFirst || g > Global::MachineLast) return {-1, MachineField::Computer};
    const int i = int(g) - int(Global::MachineFirst);
    return {1 + i / kMachineFields, MachineField(i % kMachineFields)};
}

// The strip of a PSG, in the order of a block of PsgFirst.
// Out (Indus, 15/11/2026 22:35): the side of the stereo Master it goes to, 0 both, 1 left, 2 right.
enum class PsgField : uint8_t { Level, Level2, Pan, Link, Mute, Solo, Out, Count };
inline constexpr int kPsgFields = int(PsgField::Count);
static_assert(int(Global::PsgLast) - int(Global::PsgFirst) + 1 == ymengine::kMaxChips * kPsgFields);
// The parameter of field `f` of the strip of PSG `chip` (0 to 15).
constexpr Global psgParam(int chip, PsgField f) noexcept {
    return Global(int(Global::PsgFirst) + chip * kPsgFields + int(f));
}
// The chip and the field of a PSG strip's parameter, or chip -1.
constexpr std::pair<int, PsgField> psgOf(Global g) noexcept {
    if (g < Global::PsgFirst || g > Global::PsgLast) return {-1, PsgField::Level};
    const int i = int(g) - int(Global::PsgFirst);
    return {i / kPsgFields, PsgField(i % kPsgFields)};
}

// Settings of each track. On, Level, Pan, Mute, Solo and Send form the mixer strip (applied without rebuilding the
// track's sound, Driver.cpp); the others are the track's sound. A new field goes just before Count, here as in
// Global (docs/ARCHITECTURE.md §8).
enum class Track : uint8_t {
    // Mixer strip: On, Level (0-100 %), Pan (-100 to +100), Mute, Solo.
    On, Level, Pan, Mute, Solo,
    // The chip: Tone and Noise of the mixer (R7), Noise Period (1-31, R6), Volume (0-15), Vol Mode (4-bit volume or
    // Envelope), Env Period (1-65535, R11-R12, log scale) and Env Shape (0-15, R13).
    Tone, Noise, NoisePeriod, Volume, VolMode, EnvPeriod, EnvShape,
    // Generator (Chip Voice, SID Voice, Digidrum, Sync Buzzer, Chipdrum, DMA, FM Voice), the timer's ratio to the
    // note (0.25-8) and the SID's lowest volume (0-15).
    Generator, SidRatio, SidVmin,
    // Vibrato depth (0-200 cents) and rate (1-20 Hz); ADSR in ms (0-2000) and % (Sustain); ADSR Mode (Smooth or Chip);
    // Voicing (Polyphonic or Monophonic).
    VibDepth, VibRate, Attack, Decay, Sustain, Release, AdsrMode, Voicing,
    // Arpeggio on/off and rate (4-200 Hz).
    ArpOn, ArpRate,
    Gate,  // length of a one-step note, 5-95 % of the step (Gate slider of the prototype, CH[].gate)
    VibOn,  // vibrato On/Off (sixth DAW test)
    Send,   // send to the delay, 0-100 %, after the fader and the pan (eighth DAW test)
    // Right side of a stereo DMA sample, then of every DMA track (the other generators are
    // mono): its fader (without Link), mute and solo; Link: Level for both sides.
    LevelR, MuteR, SoloR, Link,
    Mono,  // one fader, mute and solo for both sides, those of a stereo DMA sample mixed
    SendPre,  // the Send taken before the fader instead of after it (Mixer, Indus 16/11/2026)
    SendB,    // the Send to the second send bus, after the track's effects and fader (Master FX)
    Count
};

// Settings of the Mixer alone (pan, mute, solo, send, the right side of a stereo track, Mono): neither in patches
// nor in the undo step of a channel, not copied with a track. The Level is the track's (patches, Copy).
constexpr bool mixerOnly(Track f) noexcept {
    switch (f) {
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

// The ninth effect of a CHAIN frame (Indus, 05/11/2026 20:32), which the engine's chain does not play: the
// Echo of TRACK FX (notes of the chip, before every effect), the Delay of MASTER FX (on the send bus).
inline constexpr uint8_t kFxChainNinth = ymengine::kFxBlocks;
// The choices of the FxChain places of MASTER FX, as ymengine::FxBlock numbers: the inserts Drive, Filter, Phaser,
// Flanger, Tape and Compressor, then the Chorus, the Reverb and the Delay of the send bus, the default
// order.
inline constexpr std::array<uint8_t, 9> kFxChainMaster = {7, 0, 1, 2, 3, 6, 4, 5, kFxChainNinth};
inline constexpr int kFxChainPlaces = int(kFxChainMaster.size());
// The default choice of each place (indices of kFxChainMaster): Drive, Filter, Phaser, Flanger, Tape, Chorus, Reverb,
// Compressor, Delay, the order of TRACK FX with the Delay in the place of the Echo.
inline constexpr std::array<uint8_t, kFxChainMaster.size()> kFxChainMasterDefault = {0, 1, 2, 3, 4, 6, 7, 5, 8};
// The engine's order of MASTER FX's chain from the effects of its places: the inserts in their order (each once: the
// first place of one met twice); the Chorus and the Reverb, which play on the send bus whatever their place, just
// before the Compressor as in the default order; the Delay left out.
constexpr ymengine::FxOrder masterChainOrder(const std::array<uint8_t, kFxChainMaster.size()>& places) noexcept {
    ymengine::FxOrder order{};
    size_t n = 0;
    for (const uint8_t b : places) {
        if (b == uint8_t(ymengine::FxBlock::Chorus) || b == uint8_t(ymengine::FxBlock::Reverb) ||
            b >= ymengine::kFxBlocks)
            continue;
        if (b == uint8_t(ymengine::FxBlock::Comp) && n + 2 < order.size()) {
            order[n++] = uint8_t(ymengine::FxBlock::Chorus);
            order[n++] = uint8_t(ymengine::FxBlock::Reverb);
        }
        if (n < order.size()) order[n++] = b;
    }
    for (; n < order.size(); ++n) order[n] = uint8_t(ymengine::kFxBlocks);  // none: fxOrder adds what is missing
    return ymengine::fxOrder(order);
}
static_assert(masterChainOrder(kFxChainMaster) == ymengine::kFxOrderDefault);
static_assert(masterChainOrder({7, 0, 1, 2, 3, 4, 5, 6, kFxChainNinth}) == ymengine::kFxOrderDefault);

// Custom chip clock: the YM Player's range; the default is the 2 MHz entry it replaces.
// The ChipClock choices (kClocks of Parameters.cpp): Custom, Atari ST, Atari STE, then the AY clocks of the ZX
// Spectrum and the Amstrad CPC.
inline constexpr int kClockCustom = 0, kClockAtariSt = 1, kClockAtariSte = 2, kFirstAyClock = 3, kClockChoices = 5;
// The Atari clock of a Computer: ST, Atari ST; STE, Atari STE.
constexpr int atariClockOf(bool ste) noexcept { return ste ? kClockAtariSte : kClockAtariSt; }
inline constexpr int kCustomClockMinHz = 100'000, kCustomClockMaxHz = 8'000'000, kCustomClockDefaultHz = 2'000'000;

inline constexpr int kGlobalParams = int(Global::Count);
inline constexpr int kTrackParams = int(Track::Count);
inline constexpr int kParamCount = kGlobalParams + kTracks * kTrackParams;

// Position of a parameter in ParamValues and in the host's list: the globals first, then the kTrackParams fields of
// track 0 (0-based track), of track 1, and so on.
constexpr int paramIndex(Global g) noexcept { return int(g); }
constexpr int paramIndex(int track, Track t) noexcept { return kGlobalParams + track * kTrackParams + int(t); }

// Description of one parameter (an entry of paramSpecs()), immutable once built; read from any thread.
struct ParamSpec {
    std::string id;     // stable id
    std::string name;   // name shown by the host (English, like the interface of the prototype)
    std::string group;  // "Global" or "Track n"
    ParamKind kind = ParamKind::Float;
    float min = 0, max = 1, step = 0, def = 0;  // range, step (0: continuous) and default, in plain units
    ParamScale scale = ParamScale::Linear;
    std::string_view unit;                       // unit shown by the host ("%", "ms", "Hz"...), may be empty
    std::span<const std::string_view> choices;   // labels of a Choice, in index order (static arrays)
    int version = 1;    // version in which the id appeared (JUCE ParameterID, needed by the AU)
    bool automatable = true;
    int track = -1;     // -1: global
    int field = 0;      // Global or Track
};

// Complete table (built once, stateless afterwards).
const std::array<ParamSpec, kParamCount>& paramSpecs();
inline const ParamSpec& paramSpec(int index) { return paramSpecs()[size_t(index)]; }

// The parameters an automation curve drives in Authentic 3ch and Multi-PSG: what the 68000 replay routine
// plays a step at a time (the inventory of 16/11/2026): the volume, the gate, the vibrato, the noise period, the
// envelope.
inline bool authenticCurveParam(int index) {
    if (index < 0 || index >= kParamCount) return false;
    const ParamSpec& s = paramSpec(index);
    if (s.track < 0) return false;
    switch (Track(s.field)) {
        case Track::Volume: case Track::Gate: case Track::VibDepth: case Track::VibRate: case Track::NoisePeriod:
        case Track::EnvPeriod: case Track::EnvShape: return true;
        default: return false;
    }
}
// Index of an id, -1 if it is unknown.
int findParam(std::string_view id);

// Plain values of all parameters.
using ParamValues = std::array<float, kParamCount>;
// The default of every parameter (ParamSpec::def).
ParamValues defaultValues();
// Value clamped to the range and brought to the step (integers, choices, booleans, step of floats).
float clampToSpec(const ParamSpec& s, float v) noexcept;
// Normalised position ↔ plain value (without step).
float toNormalized(const ParamSpec& s, float v) noexcept;
float fromNormalized(const ParamSpec& s, float t) noexcept;

// Divisions of the arpeggio in half pulses of the MIDI clock (48 per quarter note) per step, and their
// labels: 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32, Tick, 1/32T, 1/64. The division chosen in the Arpeggiator window is a
// setting of the project, kept in the state (GlobalParams::arpDivision, in half pulses), no longer a host parameter
// (Indus, 08/11/2026).
inline constexpr std::array<uint8_t, 9> kArpDivisionTicks = {48, 24, 16, 12, 8, 6, 2, 4, 3};
inline constexpr std::array<std::string_view, 9> kArpDivisionLabels = {"1/4",  "1/8",  "1/8T",  "1/16", "1/16T",
                                                                       "1/32", "Tick", "1/32T", "1/64"};
// The entry of kArpDivisionTicks of a division in half pulses; 1/16 (3) for a value outside the table.
constexpr int arpDivisionIndex(int ticks) noexcept {
    for (int i = 0; i < int(kArpDivisionTicks.size()); ++i)
        if (kArpDivisionTicks[size_t(i)] == ticks) return i;
    return 3;
}
// The same choices in musical order, as the menus show them.
inline constexpr std::array<int, 9> kArpDivisionOrder = {0, 1, 2, 3, 4, 5, 7, 8, 6};
inline constexpr int kArpDivisionTick = 6;  // one MIDI clock pulse: not offered with Sync
// Replay tick: VBL frames of the ST (prototype), then 100 and 200 Hz (rates of TTrak and maxYMiser).
// Their names: 50, 60 and 70 Hz; the rates played, in frames per 1000 s: those of the ST, 50 Hz PAL, 59.96 Hz NTSC
// and 71.2 Hz in monochrome (Indus, 06/11/2026 03:47).
inline constexpr std::array<uint32_t, 5> kVblRates = {50, 60, 70, 100, 200};
inline constexpr std::array<uint32_t, 5> kVblMilliRates = {50000, 59960, 71200, 100000, 200000};
// The Custom choice of the VBL rate, after the presets, and the range of its rate (Indus, 04/11/2026 03:19):
// up to 1000 Hz, the ceiling of the engine and of the SNDH reader, so that an SNDH at 960 Hz plays at its rate
// (Indus, 08/11/2026 04:27).
inline constexpr int kVblCustom = int(kVblRates.size());
inline constexpr int kVblMinHz = 1, kVblMaxHz = 1000;
// The VBL choice that plays `hz` exactly: its preset, otherwise Custom.
constexpr int vblChoiceFor(uint32_t hz) noexcept {
    for (size_t i = 0; i < kVblRates.size(); ++i)
        if (kVblMilliRates[i] == hz * 1000) return int(i);  // a file at 60 Hz plays 60 Hz (Custom), not 59.96
    return kVblCustom;
}

}  // namespace stym::plugin
