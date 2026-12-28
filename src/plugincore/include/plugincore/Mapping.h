// STYM2149 — plugincore: from the plugin parameters to the engine settings
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The fields that the parameters do not carry (ornament, arpeggio mode and table, Digidrum slot, channel stolen by the
// Digidrum track, scale and curve of the slides) come from the non-automatable state (State.h): the functions
// toGlobal() and toTrack() start from these base settings and write into them the fields carried by the parameters.
// Threads: the noexcept functions only read their arguments (no allocation, no lock) and are called on the audio thread
// by the Driver at each block (Driver::sync), as well as on the message thread by the editor; the functions that return
// a std::string or a std::vector allocate and are for the message thread only. Names such as fxAllowed, ch3Saved,
// setClkMode, onCC or efToHz below are those of the prototype's functions that the code reproduces.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "plugincore/Parameters.h"
#include "ymcore/ChipConfig.h"
#include "ymengine/Dma.h"
#include "ymengine/Params.h"

namespace stym::plugin {

// MIDI Routing choice: Omni, every channel plays the focused track; Layer, all active tracks; PerChannel,
// channel n plays track n.
enum class MidiRouting : uint8_t { Omni, Layer, PerChannel };

// Plain value of a parameter; intValue rounds it (integers, choices, booleans).
inline float value(const ParamValues& v, Global g) noexcept { return v[size_t(paramIndex(g))]; }
inline float value(const ParamValues& v, int track, Track f) noexcept { return v[size_t(paramIndex(track, f))]; }
inline int intValue(const ParamValues& v, Global g) noexcept { return int(std::lround(value(v, g))); }
inline int intValue(const ParamValues& v, int track, Track f) noexcept {
    return int(std::lround(value(v, track, f)));
}

// Voices mode chosen by the voiceMode parameter.
ymengine::VoiceMode voiceMode(const ParamValues& v) noexcept;
// The ChipClock choice chip k plays: in the Authentic modes (Authentic 3ch, Multi-PSG), the Atari clock of its machine,
// whatever the setting says, the others being impossible there (Indus, 11/11/2026 11:45); in 16 to 64 ch,
// the setting (chip 0's), Custom included.
int clockPlayed(const ParamValues& v, int chip) noexcept;
// Computer of a machine set: its Chip clock follows, Atari ST for an ST and Atari STE for an STE, when it is an
// Atari clock or the mode an Authentic one; a ZX Spectrum, Amstrad CPC or Custom clock of 16 to 64 ch kept.
void clockFollowsComputer(ParamValues& v, int chip) noexcept;
// Clock of the chosen chip (ChipClock, clockPlayed): the Custom clock plays ChipClockHz in 16 to 64 ch.
ymcore::MasterClock chipClock(const ParamValues& v) noexcept;
// The clock of chip k's machine in Multi-PSG, clockPlayed; chip 0 chipClock.
ymcore::MasterClock machineClock(const ParamValues& v, int chip) noexcept;
// Frequency of the Custom clock (ChipClockHz, clamped), whatever the mode.
uint32_t customClockHz(const ParamValues& v) noexcept;
// Replay tick played (VBL Rate): its preset, or VblHz for Custom.
// Rounded to the hertz (files and exports: 50, 60, 71...); vblMilliHz: in frames per 1000 s, as played.
uint32_t vblHz(const ParamValues& v) noexcept;
uint32_t vblMilliHz(const ParamValues& v) noexcept;
// A Custom rate as the interface shows it: to the hundredth, without trailing zeros ("50", "50.08", "62.5").
std::string vblHzText(double hz);
// Number of chips of the mode: 1 to 16 in the Authentic modes, 0 in 16 to 64 channels.
int chipCount(ymengine::VoiceMode mode) noexcept;
// Name of a voice mode, as the Voices menu has it: "16 ch", "Authentic 3ch", "Multi-PSG 2"... "Multi-PSG 16".
std::string voiceModeName(ymengine::VoiceMode mode);
MidiRouting midiRouting(const ParamValues& v) noexcept;  // the midiRouting parameter
// Drum pads: the pad (0 to 15) that a note of a MIDI channel (0 to 15) plays, -1 for none. On the Drum Pads
// channel, notes 36 to 51, the two rows of eight of a GM pad bank: 36 to 43 the Chipdrum sounds, 44 to 51 the Digidrum
// samples. None with the channel Off, or with MPE on (its notes use every channel).
inline constexpr int kDrumPadFirstNote = 36;
// Record button (Indus, 28/10/2026 02:12): CC 117 on channel 16, the Record button of a Novation Launchkey in
// DAW mode; a press (value 64 or more) switches the sequencer's Rec on or off, the release (0) does nothing.
inline constexpr int kRecordCcChannel = 15, kRecordCc = 117;
inline constexpr bool isRecordCc(uint8_t status, uint8_t cc) noexcept {
    return status == (0xB0 | kRecordCcChannel) && cc == kRecordCc;
}
int drumPadChannel(const ParamValues& v) noexcept;  // 1 to 16; 0: off
// The pad (0 to 15) of a note, -1 for none (see above).
int drumPadOf(const ParamValues& v, int channel, int note) noexcept;
// Curves of the velocity and of the aftertouch of a MIDI controller (Indus, 28/10/2026 10:03-10:05), each its
// own setting: Linear leaves the value; Soft lifts the light touches (square root), Hard lowers them (square), S-curve
// flattens both ends (smoothstep). 0 and 127 stay where they are. They apply to what a controller plays and records,
// not to the on-screen keyboard nor to an imported MIDI file.
enum class Curve : uint8_t { Linear, Soft, Hard, SCurve };
int curved(Curve c, int value) noexcept;  // 0 to 127
// A note-on's velocity (1 to 127) through the Velocity curve, 1 at the least; a pressure (0 to 127) through the
// Aftertouch curve.
int curvedVelocity(const ParamValues& v, int velocity) noexcept;
int curvedPressure(const ParamValues& v, int pressure) noexcept;

// STE machines (Computer parameters): STE DMA sound; in Multi-PSG, the mask of the chips whose machine is
// an STE (bit k: chip k, its Computer setting, machineParam), as many as the 64 tracks leave room for
// (ymengine::steMaskOf); 0 or 1 in Authentic 3ch and in 16 to 64 ch. Used as a flag: an STE machine.
int steMachine(const ParamValues& v) noexcept;
// Sample Mix: chip 1's eight sample tracks mixed by the 68000, played by the YM or by the DMA (an STE).
enum class SampleMix : uint8_t { Off, Ym, Dma };
SampleMix sampleMix(const ParamValues& v) noexcept;
// The number of STE among them.
int steCount(const ParamValues& v) noexcept;
// DMA tracks in the Authentic modes: eight per STE after the tracks of the chips (5 to 12 in Authentic 3ch; with two
// STE among 4 chips, 17 to 32), as many STE as the 64 tracks leave room for (none from 15 chips).
// dmaTrackCount: 0 in 16 to 64 ch; `ste` 1 by default (one STE).
int dmaTrackCount(ymengine::VoiceMode mode, int ste = 1) noexcept;
bool dmaTrack(ymengine::VoiceMode mode, int ste, int track) noexcept;
// Tracks played: 16 to 64 in the studio modes (as many as the mode's channels); in 3 channels, four per chip, plus
// eight DMA tracks per STE.
int trackCount(ymengine::VoiceMode mode, int ste) noexcept;
int trackCount(const ParamValues& v) noexcept;
// Name of a track of an Authentic mode: A, B, C, Digi, DMA1 to DMA8 with one chip; A1, B1, C1, Digi1, DMA1-1 to
// DMA8-1, A2... with several; `full`: Voice A, Digidrum, DMA track 1 (STE)... ; "" in the studio
// modes or beyond the tracks of the mode.
std::string authenticTrackName(ymengine::VoiceMode mode, int ste, int track, bool full = false);

// Fixed roles of the tracks in 3 channels (fxAllowed of the prototype): the fourth track of each chip is the Digidrum
// track and plays only samples; a DMA track plays only DMA; a hardware channel plays neither. The DMA type requires
// the STE machine (Indus's table of 16/10/2026).
bool generatorAllowed(ymengine::VoiceMode mode, int ste, int track, ymengine::Generator g) noexcept;
// Generator played: the parameter's, or the imposed role (Digidrum for the Digidrum track, DMA for a DMA track, Chip
// Voice instead of a Digidrum on a hardware channel or of a DMA without the STE machine). The parameter is not
// modified: going back to 32 channels finds the user's setting again, as the prototype does (ch3Saved).
ymengine::Generator effectiveGenerator(const ParamValues& v, int track) noexcept;
// The tracks of a project whose sound is DMA alone (Indus, 05/11/2026 10:56, the channels of a module on the
// STE), in order, when every track switched on plays DMA: in 3 channels the eight DMA tracks, switched on or not; in
// 16 to 64 channels those switched on. Empty otherwise.
std::vector<int> dmaOnlyTracks(const ParamValues& v);
// Gate played by a track, in % of the step: the global gate when Gate All is on, otherwise the track's.
// The GAT of a step keeps priority in the engine; a drum track has no gate.
int trackGate(const ParamValues& v, int track) noexcept;

// Sequencer clock: "MIDI ext" on the Clock selector (arpClock parameter) makes the arpeggio and the sequencer follow
// the MIDI clock, like setClkMode of the prototype; "Internal" leaves the state's (Host sync in a host, Free
// run in Standalone).
ymengine::SeqClock seqClockOf(const ParamValues& v, ymengine::SeqClock base) noexcept;
// Engine settings: a copy of `base` (the non-automatable state) with the fields carried by the parameters written
// over it. toMix gives the mixer strip of a track alone (on, level, pan, mute, solo, send).
ymengine::GlobalParams toGlobal(const ParamValues& v, const ymengine::GlobalParams& base) noexcept;
// The Soft clip heard: the setting on, in 16 to 64 ch only; Authentic 3ch and Multi-PSG play as real
// machines, without one (Indus, 18/12/2026 03:45).
bool softClipOn(const ParamValues& v) noexcept;
ymengine::TrackParams toTrack(const ParamValues& v, int track, const ymengine::TrackParams& base) noexcept;
ymengine::TrackMix toMix(const ParamValues& v, int track) noexcept;

// Settings that require a new preparation of the engine (allocations): clock, chain, resampling.
struct ConfigKey {
    uint8_t clock = 0, chain = 0, resampling = 0;  // indexes of the ChipClock, OutputChain and Resampling choices
    uint32_t hz = 0;  // frequency of the Custom clock (clock 0); 0 with the other clocks
    // The machines of Multi-PSG when one differs from machine 1 in clock or chain: their ChipClock and
    // OutputChain choices (chip 0 left at 0), the mode and the STE mask that place their tracks; all 0 otherwise.
    std::array<uint8_t, ymengine::kMaxChips> machineClock{}, machineChain{};
    uint8_t layoutMode = 0;  // Multi-PSG: the mode that places the machines' tracks (0 otherwise)
    int layoutSte = 0;       // Multi-PSG: the STE mask that places them (0 otherwise)
    uint8_t mix = 0;  // ymcore::MixModel of the chips: Settings > YM mixing, a preference
    bool operator==(const ConfigKey&) const = default;
};
// Settings > YM mixing: a preference of the user, the same for every engine of the process, read by
// configKey; 0 Measured (default), 1 Model (Hatari). The editor and the creation of the plugin set it.
void setYmMixing(int model) noexcept;
int ymMixing() noexcept;  // the value setYmMixing stored (relaxed atomic; any thread)
// Configuration wanted by the parameters (Driver compares it with that of its engine).
ConfigKey configKey(const ParamValues& v) noexcept;
// The Output chain a chip plays (index of the OutputChain choices: Raw, ST, STE): in the Authentic modes, locked on
// its machine, ST or STE; in 16 to 64 ch, Raw or machine 1's chain, as the setting says Raw or not.
int outputChainOf(const ParamValues& v, int chip) noexcept;
// The YM Player's, as in 16 to 64 ch: Raw, or machine 1's, ST or STE; playerKey, configKey with it.
int playerOutputChain(const ParamValues& v) noexcept;
ConfigKey playerKey(const ParamValues& v) noexcept;
// Preparation of an engine for `key`: chip clock, host rate (Hz), output mode (sinc above clk/8), board chain
// with the STE bass and treble, and the separate outputs (bit n = track n).
ymengine::EngineConfig engineConfig(const ConfigKey& key, const ParamValues& v, uint32_t hostRate,
                                    uint64_t trackOutputs) noexcept;

// Controllers of the prototype (onCC): parameter value produced by a CC, in plain units.
// Envelope period of CC 74: position ef = round(v / 127 × 4000) of the "Env freq" slider, EP of the prototype
// = round(65535^(1 - ef / 4000)) clamped to 1-65535 (calculation of the prototype, efToHz), then chip EP = EP × 32.
uint32_t envPeriodFromCc(int v) noexcept;

}  // namespace stym::plugin
