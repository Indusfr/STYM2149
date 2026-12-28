// STYM2149 — plugincore: parameter table
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Ranges, steps and defaults of the sliders and menus of the prototype (mkCh, GLOB, CLK, SOUND, ENVELOPE, VIBRATO,
// ADSR, GENERATOR, ARPEGGIO panels, Options menu); labels of its menus (MODE_NAMES, VM_NAMES, FXNAMES, ADSR_MODES,
// CLKMODES).
#include "plugincore/Parameters.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "ymcore/BoardFilters.h"
#include "ymengine/Pitch.h"

namespace stym::plugin {
namespace {

using namespace std::string_view_literals;

// 32 ch last, added after the published three: the values of the others stay. Authentic N chips:
// the Dual chip became Multi-PSG 2, 3 to 16 chips after 64 ch.
constexpr std::array kVoiceModes = {"16 ch"sv,           "Authentic 3ch"sv,    "Multi-PSG 2"sv,  "32 ch"sv,
                                    "48 ch"sv,           "64 ch"sv,            "Multi-PSG 3"sv,  "Multi-PSG 4"sv,
                                    "Multi-PSG 5"sv, "Multi-PSG 6"sv,  "Multi-PSG 7"sv,  "Multi-PSG 8"sv,
                                    "Multi-PSG 9"sv, "Multi-PSG 10"sv, "Multi-PSG 11"sv, "Multi-PSG 12"sv,
                                    "Multi-PSG 13"sv, "Multi-PSG 14"sv, "Multi-PSG 15"sv,
                                    "Multi-PSG 16"sv};
static_assert(kVoiceModes.size() == size_t(ymengine::kVoiceModeCount));
// Custom clock in 16 to 64 ch, the clocks of the Atari ST and of the Atari STE (Indus, 11/11/2026 11:45,
// in place of the 2 MHz), plus the AY ones of the ZX Spectrum and the Amstrad CPC, put back at
// Indus's request. The default follows Computer: ST, Atari ST; STE, Atari STE.
constexpr std::array kClocks = {"Custom"sv, "Atari ST 2.0053 MHz"sv, "Atari STE 2.0027 MHz"sv,
                                "ZX Spectrum 1.7734 MHz"sv, "Amstrad CPC 1 MHz"sv};
constexpr std::array kChains = {"Raw"sv, "ST"sv, "STE"sv};
constexpr std::array kResampling = {"Sinc"sv, "Box (AtariAudio)"sv, "Retro"sv};
constexpr std::array kVblNames = {"50 Hz (PAL)"sv, "59.96 Hz (NTSC)"sv, "71.2 Hz (Monochrome)"sv, "100 Hz"sv, "200 Hz"sv,
                                  "Custom"sv};  // after the presets, so that saved projects keep theirs
constexpr std::array kTimers = {"MFP"sv, "Free"sv};
constexpr std::array kRoutings = {"Omni"sv, "Layer"sv, "Per channel"sv};
constexpr std::array kVelocities = {"Accent"sv, "Vol 4-bit"sv, "Off"sv};
// MIDI expression: ymengine::BendTarget, ExpressTarget and SlideTarget, in their order.
constexpr std::array kBendTargets = {"Pitch"sv, "Volume"sv, "Envelope"sv};
constexpr std::array kExpressTargets = {"Off"sv, "Vibrato"sv, "Volume"sv, "Envelope"sv, "LFO"sv};
constexpr std::array kSlideTargets = {"Volume"sv, "Envelope"sv, "Vibrato"sv, "Pitch"sv};  // Pitch
// Drum pads: Off, then the 16 MIDI channels.
constexpr std::array kDrumChannels = {"Off"sv,        "Channel 1"sv,  "Channel 2"sv,  "Channel 3"sv,  "Channel 4"sv,
                                      "Channel 5"sv,  "Channel 6"sv,  "Channel 7"sv,  "Channel 8"sv,  "Channel 9"sv,
                                      "Channel 10"sv, "Channel 11"sv, "Channel 12"sv, "Channel 13"sv, "Channel 14"sv,
                                      "Channel 15"sv, "Channel 16"sv};
// Velocity and aftertouch curves, plugin::Curve in its order.
constexpr std::array kCurves = {"Linear"sv, "Soft"sv, "Hard"sv, "S-curve"sv};
constexpr std::array kArpClocks = {"Internal"sv, "MIDI ext"sv};
constexpr std::array kArpSyncs = {"Rate"sv, "Tempo"sv};
constexpr std::array kDelaySyncs = {"Time"sv, "Tempo"sv};
constexpr std::array kDelayDivisions = {"1/2"sv, "1/4D"sv, "1/4"sv,  "1/4T"sv,  "1/8D"sv, "1/8"sv,
                                        "1/8T"sv, "1/16D"sv, "1/16"sv, "1/16T"sv, "1/32"sv};  // kDelayDivisionBeats
constexpr std::array kVolModes = {"Vol 4-bit"sv, "Envelope"sv};
// Effects: ymengine::FilterType and ChorusMode in their order.
constexpr std::array kFxFilters = {"Off"sv, "LP12"sv, "LP24"sv, "BP12"sv, "HP12"sv, "Notch"sv, "Comb"sv};
constexpr std::array kChorusModes = {"Free"sv, "Slow"sv, "Fast"sv, "Slow+Fast"sv, "Ensemble"sv};
static_assert(kFxFilters.size() == size_t(ymengine::kFilterTypes));
// The kinds of the Drive insert of MASTER FX, ymengine's in their order.
constexpr std::array kDriveTypes = {"Off"sv, "Saturation"sv, "Overdrive"sv, "Distortion"sv, "Fuzz"sv};
static_assert(kDriveTypes.size() == size_t(ymengine::kDriveTypes));
// The inserts of MASTER FX for the places of its chain, in the order of kFxChainInserts.
constexpr std::array kChainEffects = {"Drive"sv, "Filter"sv,     "Phaser"sv, "Flanger"sv, "Tape"sv,
                                      "Compressor"sv, "Chorus"sv, "Reverb"sv, "Delay"sv};
static_assert(kChainEffects.size() == kFxChainMaster.size());
static_assert(kChorusModes.size() == size_t(ymengine::kChorusModes));
// Divisions of the Sync of the Phaser, the Flanger and the Chorus: those of the LFO (kLfoDivisionTicks).
constexpr std::array kSyncDivisions = {"4/1"sv,  "2/1"sv, "1/1"sv,   "1/2"sv,  "1/4"sv,   "1/8"sv,
                                       "1/8T"sv, "1/16"sv, "1/16T"sv, "1/32"sv, "1/32T"sv, "1/64"sv};
static_assert(kSyncDivisions.size() == size_t(ymengine::kLfoDivisions));
// Sample Mix: chip 1's sample tracks mixed by the 68000 and played by the YM or the DMA, or not mixed.
constexpr std::array kSampleMixes = {"Off"sv, "YM"sv, "DMA"sv};
// The side of the stereo Master a PSG's strip goes to.
constexpr std::array kPsgOuts = {"Both"sv, "Left"sv, "Right"sv};
// FXNAMES of the prototype, then DMA (STE DMA sound) and FM Voice.
constexpr std::array kGenerators = {"Chip Voice"sv, "SID Voice"sv, "Digidrum"sv, "Sync Buzzer"sv, "Chipdrum"sv, "DMA"sv,
                                    "FM Voice"sv};
static_assert(kGenerators.size() == size_t(ymengine::kGenerators));
// ST or STE, of each machine in Multi-PSG.
constexpr std::array kComputers = {"ST"sv, "STE"sv};
constexpr std::array kAdsrModes = {"Smooth"sv, "Chip"sv};
constexpr std::array kVoicings = {"Polyphonic"sv, "Monophonic"sv};

static_assert(kVblNames.size() == kVblRates.size() + 1);
static_assert(kDelayDivisions.size() == ymengine::kDelayDivisionBeats.size());

// Builders of the table: num for a number, flag for an on/off, choice for a menu. The id and name given here are
// those of a global, or the bare field of a track, which buildSpecs prefixes with the track number.
ParamSpec num(std::string id, std::string name, ParamKind kind, float min, float max, float step, float def,
              std::string_view unit = {}, ParamScale scale = ParamScale::Linear) {
    ParamSpec s;
    s.id = std::move(id);
    s.name = std::move(name);
    s.kind = kind;
    s.min = min;
    s.max = max;
    s.step = step;
    s.def = def;
    s.unit = unit;
    s.scale = scale;
    return s;
}

// Parameter that appeared after the first publication (version of its ParameterID).
ParamSpec since(ParamSpec s, int version) {
    s.version = version;
    return s;
}

ParamSpec flag(std::string id, std::string name, bool def) {
    return num(std::move(id), std::move(name), ParamKind::Bool, 0, 1, 1, def ? 1.0f : 0.0f);
}

template <size_t N>
ParamSpec choice(std::string id, std::string name, const std::array<std::string_view, N>& names, int def) {
    ParamSpec s = num(std::move(id), std::move(name), ParamKind::Choice, 0, float(N - 1), 1, float(def));
    s.choices = std::span<const std::string_view>(names.data(), N);
    return s;
}

ParamSpec globalSpec(Global g);

// The settings of machines 2 to 16: those of machine 1 under "mNN_<id>", "Mn <name>".
ParamSpec machineSpec(int chip, MachineField f) {
    ParamSpec s = globalSpec(machineParam(0, f));
    const std::string num2 = (chip + 1 < 10 ? "0" : "") + std::to_string(chip + 1);
    s.id = "m" + num2 + "_" + s.id;
    s.name = "M" + std::to_string(chip + 1) + " " + s.name;
    s.version = 14;
    return s;
}

// The strip of each PSG of Multi-PSG: "psgNN_level", "PSG n Level"; Mute and Solo.
ParamSpec psgSpec(int chip, PsgField f) {
    const std::string num2 = (chip + 1 < 10 ? "0" : "") + std::to_string(chip + 1);
    const std::string id = "psg" + num2 + "_", name = "PSG " + std::to_string(chip + 1) + " ";
    ParamSpec s;
    switch (f) {
    case PsgField::Level: s = num(id + "level", name + "Level", ParamKind::Int, 0, 100, 1, 100, "%"); break;
    case PsgField::Level2: s = num(id + "level2", name + "Level 2", ParamKind::Int, 0, 100, 1, 100, "%"); break;
    case PsgField::Pan: s = num(id + "pan", name + "Pan", ParamKind::Int, -100, 100, 1, 0); break;
    case PsgField::Link: s = flag(id + "link", name + "Link", true); break;
    case PsgField::Mute: s = flag(id + "mute", name + "Mute", false); break;
    case PsgField::Out: return since(choice(id + "out", name + "Out", kPsgOuts, 0), 16);
    default: s = flag(id + "solo", name + "Solo", false); break;
    }
    return since(s, 14);
}

// The spec of a global (the blocks of the machines and PSG strips built from theirs), id and name not yet prefixed.
ParamSpec globalSpec(Global g) {
    if (const auto [chip, f] = machineOf(g); chip > 0) return machineSpec(chip, f);
    if (const auto [chip, f] = psgOf(g); chip >= 0) return psgSpec(chip, f);
    switch (g) {
    // Master: level of the mix, linear: at 100 %, the three voices of a YM at their highest level are full scale.
    case Global::Master: return num("master", "Master", ParamKind::Int, 0, 100, 1, 100, "%");
    case Global::VoiceMode: return choice("voiceMode", "Voice Mode", kVoiceModes, 0);
    case Global::ChipClock: return choice("chipClock", "Chip Clock", kClocks, 1);  // Atari ST, Computer ST
    case Global::OutputChain: return choice("outputChain", "Output Chain", kChains, 0);
    case Global::Resampling: return choice("resampling", "Resampling", kResampling, 0);
    case Global::SteBass: return num("steBass", "STE Bass", ParamKind::Int, -12, 12, 2, 0, "dB");
    case Global::SteTreble: return num("steTreble", "STE Treble", ParamKind::Int, -12, 12, 2, 0, "dB");
    case Global::VblRate: return choice("vblRate", "VBL Rate", kVblNames, 0);
    case Global::SoftClip: return flag("softClip", "Soft Clip", true);
    case Global::Timer: return choice("timer", "Timer", kTimers, 0);
    case Global::FocusTrack: return num("focusTrack", "Focus Track", ParamKind::Int, 1, kTracks, 1, 1);
    case Global::MidiRouting: return choice("midiRouting", "MIDI Routing", kRoutings, 0);
    case Global::Velocity: return choice("velocity", "Velocity", kVelocities, 0);
    case Global::BendRange: return num("bendRange", "Bend Range", ParamKind::Int, 0, 24, 1, 2, "st");
    case Global::WheelDepth: return num("wheelDepth", "Wheel Depth", ParamKind::Int, 0, 200, 1, 50, "ct");
    case Global::ArpClock: return choice("arpClock", "Clock", kArpClocks, 0);  // arpeggio and sequencer
    // Sequencer: BPM (60-240, step 0.01) and Swing (50-75) sliders of the prototype.
    case Global::FreeTempo: return since(num("freeTempo", "Free Tempo", ParamKind::Float, 60, 240, 0.01f, 120, "BPM"), 2);
    case Global::Swing: return since(num("swing", "Swing", ParamKind::Int, 50, 75, 1, 50, "%"), 2);
    // Global gate: absent from the prototype (its GLOB.gate is unused), under its reserved id.
    case Global::Gate: return since(num("gate", "Gate", ParamKind::Int, 5, 95, 1, 50, "%"), 2);
    case Global::GateAll: return since(flag("gateAll", "Gate All", false), 2);
    // Machine (Indus's table of 16/10/2026): ST, the prototype's, or STE with the DMA sound.
    case Global::Computer: return since(choice("computer", "Computer", kComputers, 0), 3);
    // Custom chip clock (fourth DAW test), set in a dialogue of the Chip clock menu.
    case Global::ChipClockHz:
        return since(num("chipClockHz", "Chip Clock Hz", ParamKind::Int, float(kCustomClockMinHz),
                         float(kCustomClockMaxHz), 1, float(kCustomClockDefaultHz), "Hz"),
                     4);
    // Arpeggios at their Rate, or synced to the tempo with the division of the Arpeggiator window (sixth DAW test).
    case Global::ArpSync: return since(choice("arpSync", "Arp Sync", kArpSyncs, 0), 4);
    // Second Master, balance, link: left and right levels of the stereo outputs, chips 1 and 2 in 2x3 ch (seventh
    // DAW test).
    case Global::Master2: return since(num("master2", "Master 2", ParamKind::Int, 0, 100, 1, 100, "%"), 5);
    case Global::MasterPan: return since(num("masterPan", "Master Pan", ParamKind::Int, -100, 100, 1, 0), 5);
    case Global::MasterLink: return since(flag("masterLink", "Master Link", true), 5);
    // Audio delay (eighth DAW test): 1/8D at the tempo, 35 % of feedback, repeats darkened from 6 kHz.
    case Global::DelayOn: return since(flag("delayOn", "Delay On", false), 6);
    case Global::DelaySync: return since(choice("delaySync", "Delay Sync", kDelaySyncs, 1), 6);
    case Global::DelayDivision: return since(choice("delayDivision", "Delay Division", kDelayDivisions, 4), 6);
    case Global::DelayTime:
        return since(num("delayTime", "Delay Time", ParamKind::Int, float(ymengine::kDelayMinMs),
                         float(ymengine::kDelayMaxMs), 1, 375, "ms", ParamScale::Log),
                     6);
    case Global::DelayFeedback:
        return since(num("delayFeedback", "Delay Feedback", ParamKind::Int, 0,
                         float(ymengine::kDelayFeedbackMax * 100), 1, 35, "%"),
                     6);
    case Global::DelayHiCut:
        return since(num("delayHiCut", "Delay Hi Cut", ParamKind::Int, float(ymengine::kDelayHiCutMin),
                         float(ymengine::kDelayHiCutMax), 1, 6000, "Hz", ParamScale::Log),
                     6);
    case Global::DelayLevel: return since(num("delayLevel", "Delay Level", ParamKind::Int, 0, 100, 1, 100, "%"), 6);
    case Global::DelayPingPong: return since(flag("delayPingPong", "Delay Ping-Pong", false), 6);
    // Frequency of A4 for every note (Indus, 25/10/2026 19:29): 350 to 480 Hz, 440 by default.
    case Global::A4Hz:
        return since(num("a4Hz", "Tuning A4", ParamKind::Float, float(ymengine::kA4MinHz), float(ymengine::kA4MaxHz),
                         0.01f, float(ymengine::kA4Hz), "Hz"),
                     7);
    // MIDI expression (Indus, 25/10/2026 19:50-20:51): the bend on the pitch, the wheel and the aftertouch on
    // the vibrato, MPE off with notes bent by ±48 semitones (the MPE default) and CC74 on the volume.
    case Global::BendTarget: return since(choice("bendTarget", "Bend Target", kBendTargets, 0), 8);
    case Global::WheelTarget: return since(choice("wheelTarget", "Wheel Target", kExpressTargets, 1), 8);
    case Global::Aftertouch: return since(choice("aftertouch", "Aftertouch", kExpressTargets, 1), 8);
    case Global::Mpe: return since(flag("mpe", "MPE", false), 8);
    case Global::MpeBendRange:
        return since(num("mpeBendRange", "MPE Bend Range", ParamKind::Int, 0, 96, 1, 48, "st"), 8);
    case Global::MpeSlide: return since(choice("mpeSlide", "MPE Slide", kSlideTargets, 0), 8);
    // Drum pads (Indus, 27/10/2026 20:47): channel 10, the GM drum channel, where a pad controller in drum mode
    // sends its pads.
    case Global::DrumPads: return since(choice("drumPads", "Drum Pads", kDrumChannels, 10), 10);
    // Curves of a controller's velocity and aftertouch (Indus, 28/10/2026 10:03-10:05), each its own setting;
    // Linear, as before, by default.
    case Global::VelocityCurve: return since(choice("velocityCurve", "Velocity Curve", kCurves, 0), 11);
    case Global::AftertouchCurve: return since(choice("aftertouchCurve", "Aftertouch Curve", kCurves, 0), 11);
    case Global::MasterMono: return since(flag("masterMono", "Master Mono", false), 12);
    // Master effects (Indus, 02/11/2026 12:45), each off by default. Attack on steps of 0.01 ms: on steps of
    // 0.1 from its minimum, its default of 10 ms would not come back exactly from the host's normalised value.
    case Global::FxFilter: return since(choice("fxFilter", "FX Filter", kFxFilters, 0), 13);
    case Global::FxCutoff:
        return since(num("fxCutoff", "FX Cutoff", ParamKind::Int, float(ymengine::kFxCutoffMin),
                         float(ymengine::kFxCutoffMax), 1, 2000, "Hz", ParamScale::Log),
                     13);
    case Global::FxResonance: return since(num("fxResonance", "FX Resonance", ParamKind::Int, 0, 100, 1, 20, "%"), 13);
    case Global::FxPhaser: return since(flag("fxPhaser", "FX Phaser", false), 13);
    case Global::FxPhaserRate:
        return since(num("fxPhaserRate", "FX Phaser Rate", ParamKind::Float, float(ymengine::kFxSweepRateMin),
                         float(ymengine::kFxSweepRateMax), 0.01f, 0.5f, "Hz", ParamScale::Log),
                     13);
    case Global::FxPhaserDepth:
        return since(num("fxPhaserDepth", "FX Phaser Depth", ParamKind::Int, 0, 100, 1, 70, "%"), 13);
    case Global::FxPhaserFeedback:
        return since(num("fxPhaserFeedback", "FX Phaser Feedback", ParamKind::Int, -100, 100, 1, 50, "%"), 13);
    case Global::FxPhaserMix: return since(num("fxPhaserMix", "FX Phaser Mix", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxFlanger: return since(flag("fxFlanger", "FX Flanger", false), 13);
    case Global::FxFlangerRate:
        return since(num("fxFlangerRate", "FX Flanger Rate", ParamKind::Float, float(ymengine::kFxSweepRateMin),
                         float(ymengine::kFxSweepRateMax), 0.01f, 0.3f, "Hz", ParamScale::Log),
                     13);
    case Global::FxFlangerDepth:
        return since(num("fxFlangerDepth", "FX Flanger Depth", ParamKind::Int, 0, 100, 1, 60, "%"), 13);
    case Global::FxFlangerFeedback:
        return since(num("fxFlangerFeedback", "FX Flanger Feedback", ParamKind::Int, -100, 100, 1, 50, "%"), 13);
    case Global::FxFlangerMix:
        return since(num("fxFlangerMix", "FX Flanger Mix", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxTape: return since(flag("fxTape", "FX Tape", false), 13);
    case Global::FxDrive: return since(num("fxDrive", "FX Tape Drive", ParamKind::Int, 0, 100, 1, 30, "%"), 13);
    case Global::FxWow: return since(num("fxWow", "FX Tape Wow", ParamKind::Int, 0, 100, 1, 0, "%"), 13);
    case Global::FxChorus: return since(flag("fxChorus", "FX Chorus", false), 13);
    case Global::FxChorusMode: return since(choice("fxChorusMode", "FX Chorus Mode", kChorusModes, 0), 13);
    case Global::FxChorusRate:
        return since(num("fxChorusRate", "FX Chorus Rate", ParamKind::Float, float(ymengine::kFxChorusRateMin),
                         float(ymengine::kFxChorusRateMax), 0.01f, 0.8f, "Hz"),
                     13);
    case Global::FxChorusDepth:
        return since(num("fxChorusDepth", "FX Chorus Depth", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxChorusMix: return since(num("fxChorusMix", "FX Chorus Mix", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxReverb: return since(flag("fxReverb", "FX Reverb", false), 13);
    case Global::FxReverbSize:
        return since(num("fxReverbSize", "FX Reverb Size", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxReverbDamp:
        return since(num("fxReverbDamp", "FX Reverb Damping", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxReverbMix: return since(num("fxReverbMix", "FX Reverb Mix", ParamKind::Int, 0, 100, 1, 25, "%"), 13);
    case Global::FxComp: return since(flag("fxComp", "FX Compressor", false), 13);
    case Global::FxThreshold:
        return since(num("fxThreshold", "FX Threshold", ParamKind::Int, float(ymengine::kFxThresholdMin),
                         float(ymengine::kFxThresholdMax), 1, -12, "dB"),
                     13);
    case Global::FxRatio:
        return since(num("fxRatio", "FX Ratio", ParamKind::Float, float(ymengine::kFxRatioMin),
                         float(ymengine::kFxRatioMax), 0.1f, 4, ":1"),
                     13);
    case Global::FxAttack:
        return since(num("fxAttack", "FX Attack", ParamKind::Float, float(ymengine::kFxAttackMin),
                         float(ymengine::kFxAttackMax), 0.01f, 10, "ms", ParamScale::Log),
                     13);
    case Global::FxRelease:
        return since(num("fxRelease", "FX Release", ParamKind::Int, float(ymengine::kFxReleaseMin),
                         float(ymengine::kFxReleaseMax), 1, 150, "ms", ParamScale::Log),
                     13);
    case Global::FxMakeup:
        return since(num("fxMakeup", "FX Makeup", ParamKind::Int, 0, float(ymengine::kFxMakeupMax), 1, 0, "dB"), 13);
    // Unpublished like the other effects: the same version.
    case Global::FxPhaserSync: return since(flag("fxPhaserSync", "FX Phaser Sync", false), 13);
    case Global::FxPhaserDiv:
        return since(choice("fxPhaserDiv", "FX Phaser Division", kSyncDivisions, ymengine::kFxSyncDivDefault), 13);
    case Global::FxFlangerSync: return since(flag("fxFlangerSync", "FX Flanger Sync", false), 13);
    case Global::FxFlangerDiv:
        return since(choice("fxFlangerDiv", "FX Flanger Division", kSyncDivisions, ymengine::kFxSyncDivDefault), 13);
    case Global::FxChorusSync: return since(flag("fxChorusSync", "FX Chorus Sync", false), 13);
    case Global::FxChorusDiv:
        return since(choice("fxChorusDiv", "FX Chorus Division", kSyncDivisions, ymengine::kFxSyncDivDefault), 13);
    // Rate of the Custom VBL, typed in the Settings window; to the hundredth of a hertz.
    case Global::VblHz:
        return since(num("vblHz", "VBL Hz", ParamKind::Float, float(kVblMinHz), float(kVblMaxHz), 0.01f, 50, "Hz"),
                     13);
    case Global::FxDist: return since(choice("fxDist", "FX Drive", kDriveTypes, 0), 13);
    case Global::FxDistDrive:
        return since(num("fxDistDrive", "FX Drive Amount", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxDistTone: return since(num("fxDistTone", "FX Drive Tone", ParamKind::Int, 0, 100, 1, 50, "%"), 13);
    case Global::FxDistMix: return since(num("fxDistMix", "FX Drive Mix", ParamKind::Int, 0, 100, 1, 100, "%"), 13);
    // The chain: the Mix of the Compressor, the Bypass and the order of the effects, the default order first
    // (the nine).
    case Global::FxCompMix:
        return since(num("fxCompMix", "FX Compressor Mix", ParamKind::Int, 0, 100, 1, 100, "%"), 13);
    case Global::FxBypass: return since(flag("fxBypass", "FX Bypass", false), 13);
    case Global::FxChain1:
    case Global::FxChain2:
    case Global::FxChain3:
    case Global::FxChain4:
    case Global::FxChain5:
    case Global::FxChain6:
    case Global::FxChain7:
    case Global::FxChain8:
    case Global::FxChain9: {
        const int k = int(g) - int(Global::FxChain1);
        ParamSpec s = since(choice("fxChain" + std::to_string(k + 1), "FX Chain " + std::to_string(k + 1),
                                   kChainEffects, kFxChainMasterDefault[size_t(k)]),
                            13);
        s.automatable = false;  // an order, set by the CHAIN frame
        return s;
    }
    case Global::SteGlide:
        return since(num("steGlide", "STE Glide", ParamKind::Int, 0, float(ymcore::kToneGlideMsMax), 1, 0, "ms"), 13);
    case Global::SampleMix: return since(choice("sampleMix", "Sample Mix", kSampleMixes, 0), 15);
    // Master FX additions: the mastering EQ, the multiband compressor, width and mono bass, the limiter,
    // the return of the send buses and its ducking, the Reverb's pre-delay, the second send bus's Reverb, Compare.
    case Global::MEq: return since(flag("mEq", "Master EQ", false), 18);
    case Global::MEqLowCut: return since(flag("mEqLowCut", "Master EQ Low Cut", false), 18);
    case Global::MEqLowCutHz:
        return since(num("mEqLowCutHz", "Master EQ Low Cut Freq", ParamKind::Int, float(ymengine::kMasterLowCutMin), float(ymengine::kMasterLowCutMax), 1, 30, "Hz", ParamScale::Log), 18);
    case Global::MEqLowHz:
        return since(num("mEqLowHz", "Master EQ Low Freq", ParamKind::Int, float(ymengine::kMasterLowMin), float(ymengine::kMasterLowMax), 1, 100, "Hz", ParamScale::Log), 18);
    case Global::MEqLowGain:
        return since(num("mEqLowGain", "Master EQ Low Gain", ParamKind::Float, float(-ymengine::kMasterEqDbMax), float(ymengine::kMasterEqDbMax), 0.5f, 0, "dB"), 18);
    case Global::MEqMid1Hz:
        return since(num("mEqMid1Hz", "Master EQ Mid 1 Freq", ParamKind::Int, float(ymengine::kMasterMidMin), float(ymengine::kMasterMidMax), 1, 400, "Hz", ParamScale::Log), 18);
    case Global::MEqMid1Gain:
        return since(num("mEqMid1Gain", "Master EQ Mid 1 Gain", ParamKind::Float, float(-ymengine::kMasterEqDbMax), float(ymengine::kMasterEqDbMax), 0.5f, 0, "dB"), 18);
    case Global::MEqMid1Q:
        return since(num("mEqMid1Q", "Master EQ Mid 1 Q", ParamKind::Float, float(ymengine::kMasterQMin), float(ymengine::kMasterQMax), 0.1f, 1, ""), 18);
    case Global::MEqMid2Hz:
        return since(num("mEqMid2Hz", "Master EQ Mid 2 Freq", ParamKind::Int, float(ymengine::kMasterMidMin), float(ymengine::kMasterMidMax), 1, 3000, "Hz", ParamScale::Log), 18);
    case Global::MEqMid2Gain:
        return since(num("mEqMid2Gain", "Master EQ Mid 2 Gain", ParamKind::Float, float(-ymengine::kMasterEqDbMax), float(ymengine::kMasterEqDbMax), 0.5f, 0, "dB"), 18);
    case Global::MEqMid2Q:
        return since(num("mEqMid2Q", "Master EQ Mid 2 Q", ParamKind::Float, float(ymengine::kMasterQMin), float(ymengine::kMasterQMax), 0.1f, 1, ""), 18);
    case Global::MEqHighHz:
        return since(num("mEqHighHz", "Master EQ High Freq", ParamKind::Int, float(ymengine::kMasterHighMin), float(ymengine::kMasterHighMax), 1, 8000, "Hz", ParamScale::Log), 18);
    case Global::MEqHighGain:
        return since(num("mEqHighGain", "Master EQ High Gain", ParamKind::Float, float(-ymengine::kMasterEqDbMax), float(ymengine::kMasterEqDbMax), 0.5f, 0, "dB"), 18);
    case Global::MMulti: return since(flag("mMulti", "Master Multiband", false), 18);
    case Global::MMultiLow:
        return since(num("mMultiLow", "Master Multiband Low/Mid", ParamKind::Int, float(ymengine::kMultiLowMin), float(ymengine::kMultiLowMax), 1, 200, "Hz", ParamScale::Log), 18);
    case Global::MMultiHigh:
        return since(num("mMultiHigh", "Master Multiband Mid/High", ParamKind::Int, float(ymengine::kMultiHighMin), float(ymengine::kMultiHighMax), 1, 3000, "Hz", ParamScale::Log), 18);
    case Global::MBand1Thr:
        return since(num("mBand1Thr", "Master Low Band Threshold", ParamKind::Int, float(ymengine::kFxThresholdMin), float(ymengine::kFxThresholdMax), 1, -18, "dB"), 18);
    case Global::MBand1Ratio:
        return since(num("mBand1Ratio", "Master Low Band Ratio", ParamKind::Float, float(ymengine::kFxRatioMin), float(ymengine::kFxRatioMax), 0.1f, 2, ":1"), 18);
    case Global::MBand1Gain:
        return since(num("mBand1Gain", "Master Low Band Gain", ParamKind::Float, float(-ymengine::kMultiGainMax), float(ymengine::kMultiGainMax), 0.5f, 0, "dB"), 18);
    case Global::MBand2Thr:
        return since(num("mBand2Thr", "Master Mid Band Threshold", ParamKind::Int, float(ymengine::kFxThresholdMin), float(ymengine::kFxThresholdMax), 1, -18, "dB"), 18);
    case Global::MBand2Ratio:
        return since(num("mBand2Ratio", "Master Mid Band Ratio", ParamKind::Float, float(ymengine::kFxRatioMin), float(ymengine::kFxRatioMax), 0.1f, 2, ":1"), 18);
    case Global::MBand2Gain:
        return since(num("mBand2Gain", "Master Mid Band Gain", ParamKind::Float, float(-ymengine::kMultiGainMax), float(ymengine::kMultiGainMax), 0.5f, 0, "dB"), 18);
    case Global::MBand3Thr:
        return since(num("mBand3Thr", "Master High Band Threshold", ParamKind::Int, float(ymengine::kFxThresholdMin), float(ymengine::kFxThresholdMax), 1, -18, "dB"), 18);
    case Global::MBand3Ratio:
        return since(num("mBand3Ratio", "Master High Band Ratio", ParamKind::Float, float(ymengine::kFxRatioMin), float(ymengine::kFxRatioMax), 0.1f, 2, ":1"), 18);
    case Global::MBand3Gain:
        return since(num("mBand3Gain", "Master High Band Gain", ParamKind::Float, float(-ymengine::kMultiGainMax), float(ymengine::kMultiGainMax), 0.5f, 0, "dB"), 18);
    case Global::MMultiAttack:
        return since(num("mMultiAttack", "Master Multiband Attack", ParamKind::Float, float(ymengine::kFxAttackMin), float(ymengine::kFxAttackMax), 0.01f, 10, "ms", ParamScale::Log), 18);
    case Global::MMultiRelease:
        return since(num("mMultiRelease", "Master Multiband Release", ParamKind::Int, float(ymengine::kFxReleaseMin), float(ymengine::kFxReleaseMax), 1, 150, "ms", ParamScale::Log), 18);
    case Global::MWidth: return since(flag("mWidth", "Master Width", false), 18);
    case Global::MWidthAmount:
        return since(num("mWidthAmount", "Master Width Amount", ParamKind::Int, float(0), float(200), 1, 100, "%"), 18);
    case Global::MMonoBass: return since(flag("mMonoBass", "Master Mono Bass", false), 18);
    case Global::MMonoBassHz:
        return since(num("mMonoBassHz", "Master Mono Bass Freq", ParamKind::Int, float(ymengine::kMonoBassMin), float(ymengine::kMonoBassMax), 1, 120, "Hz", ParamScale::Log), 18);
    case Global::MLimiter: return since(flag("mLimiter", "Master Limiter", false), 18);
    case Global::MLimitCeiling:
        return since(num("mLimitCeiling", "Master Limiter Ceiling", ParamKind::Float, float(ymengine::kLimitCeilingMin), float(0), 0.1f, -0.3, "dB"), 18);
    case Global::MLimitLook:
        return since(num("mLimitLook", "Master Limiter Lookahead", ParamKind::Float, float(ymengine::kLimitLookMin), float(ymengine::kLimitLookMax), 0.1f, 2, "ms"), 18);
    case Global::MLimitRelease:
        return since(num("mLimitRelease", "Master Limiter Release", ParamKind::Int, float(ymengine::kLimitReleaseMin), float(ymengine::kLimitReleaseMax), 1, 100, "ms", ParamScale::Log), 18);
    case Global::ReturnLevel:
        return since(num("returnLevel", "Return Level", ParamKind::Float, float(ymengine::kReturnDbMin), float(ymengine::kReturnDbMax), 0.5f, 0, "dB"), 18);
    case Global::ReturnLowCut:
        return since(num("returnLowCut", "Return Low Cut", ParamKind::Int, float(ymengine::kReturnLowCutMin), float(ymengine::kReturnLowCutMax), 1, 20, "Hz", ParamScale::Log), 18);
    case Global::ReturnHighCut:
        return since(num("returnHighCut", "Return High Cut", ParamKind::Int, float(ymengine::kReturnHighCutMin), float(ymengine::kReturnHighCutMax), 1, 20000, "Hz", ParamScale::Log), 18);
    case Global::ReverbPreDelay:
        return since(num("reverbPreDelay", "FX Reverb Pre-delay", ParamKind::Int, float(0), float(ymengine::kPreDelayMaxMs), 1, 0, "ms"), 18);
    case Global::DuckDepth:
        return since(num("duckDepth", "Return Ducking", ParamKind::Float, float(0), float(ymengine::kDuckDbMax), 0.5f, 0, "dB"), 18);
    case Global::DuckRelease:
        return since(num("duckRelease", "Return Ducking Release", ParamKind::Int, float(10), float(2000), 1, 250, "ms", ParamScale::Log), 18);
    case Global::ReverbB: return since(flag("reverbB", "Send B Reverb", false), 18);
    case Global::ReverbBSize:
        return since(num("reverbBSize", "Send B Reverb Size", ParamKind::Int, float(0), float(100), 1, 80, "%"), 18);
    case Global::ReverbBDamp:
        return since(num("reverbBDamp", "Send B Reverb Damping", ParamKind::Int, float(0), float(100), 1, 50, "%"), 18);
    case Global::ReverbBMix:
        return since(num("reverbBMix", "Send B Reverb Mix", ParamKind::Int, float(0), float(100), 1, 30, "%"), 18);
    case Global::ReverbBPre:
        return since(num("reverbBPre", "Send B Reverb Pre-delay", ParamKind::Int, float(0), float(ymengine::kPreDelayMaxMs), 1, 20, "ms"), 18);
    case Global::FxCompare: return since(flag("fxCompare", "FX Compare", false), 18);
    // Output of the application (main window): after Master FX and the metronome, before the Soft clip, 70 % = 0 dB.
    case Global::Output: return since(num("output", "Output", ParamKind::Int, 0, 100, 1, 70, "%"), 19);
    case Global::MachineFirst:
    case Global::MachineLast:
    case Global::PsgFirst:
    case Global::PsgLast:
    case Global::Count: break;
    }
    return {};
}

// The spec of field `f` of track `t` (0-based), with the bare id and name that buildSpecs prefixes.
ParamSpec trackSpec(Track f, int t) {
    switch (f) {
    case Track::On: return flag("on", "On", t == 0);  // the prototype enables only track 1 at the start
    case Track::Level: return num("level", "Level", ParamKind::Int, 0, 100, 1, 75, "%");
    case Track::Pan: return num("pan", "Pan", ParamKind::Int, -100, 100, 1, 0);
    case Track::Mute: return flag("mute", "Mute", false);
    case Track::Solo: return flag("solo", "Solo", false);
    case Track::Tone: return flag("tone", "Tone", true);
    case Track::Noise: return flag("noise", "Noise", false);
    case Track::NoisePeriod: return num("noisePeriod", "Noise Period", ParamKind::Int, 1, 31, 1, 8);
    case Track::Volume: return num("volume", "Volume", ParamKind::Int, 0, 15, 1, 13);
    case Track::VolMode: return choice("volMode", "Vol Mode", kVolModes, 0);
    // Chip period (R11-R12). Default: EP 400 of the prototype × 32. Geometric scale, like the "Env freq"
    // slider of the prototype (EP = 65535^(1 - ef / 4000)).
    case Track::EnvPeriod:
        return num("envPeriod", "Env Period", ParamKind::Int, 1, 65535, 1, 12800, {}, ParamScale::Log);
    case Track::EnvShape: return num("envShape", "Env Shape", ParamKind::Int, 0, 15, 1, 8);
    case Track::Generator: return choice("generator", "Generator", kGenerators, 0);
    case Track::SidRatio: return num("sidRatio", "Timer Ratio", ParamKind::Float, 0.25f, 8, 0.01f, 1, "x");
    case Track::SidVmin: return num("sidVmin", "SID Min Vol", ParamKind::Int, 0, 15, 1, 0);
    case Track::VibDepth: return num("vibDepth", "Vibrato Depth", ParamKind::Int, 0, 200, 1, 0, "ct");
    case Track::VibRate: return num("vibRate", "Vibrato Rate", ParamKind::Float, 1, 20, 0.5f, 6, "Hz");
    // Attack and Decay up to 2 000 ms like Release, the 100 VBL ticks of the Chip ADSR at 50 Hz (Indus, 25/10/2026
    // 18:30; 1 280 ms for a few minutes, and 1 000 ms before, as in the prototype).
    case Track::Attack: return num("attack", "Attack", ParamKind::Int, 0, 2000, 1, 0, "ms");
    case Track::Decay: return num("decay", "Decay", ParamKind::Int, 0, 2000, 1, 0, "ms");
    case Track::Sustain: return num("sustain", "Sustain", ParamKind::Int, 0, 100, 1, 100, "%");
    case Track::Release: return num("release", "Release", ParamKind::Int, 0, 2000, 1, 0, "ms");
    case Track::AdsrMode: return choice("adsrMode", "ADSR Mode", kAdsrModes, 0);
    case Track::Voicing: return choice("voicing", "Voicing", kVoicings, 0);
    case Track::ArpOn: return flag("arpOn", "Arp On", false);
    case Track::ArpRate: return num("arpRate", "Arp Rate", ParamKind::Int, 4, 200, 1, 50, "Hz");
    case Track::Gate: return since(num("gate", "Gate", ParamKind::Int, 5, 95, 1, 50, "%"), 2);  // Gate slider
    // VIBRATO frame; Off by default (Indus, 30/10/2026 03:57).
    case Track::VibOn: return since(flag("vibOn", "Vibrato On", false), 4);
    case Track::Send: return since(num("send", "Send", ParamKind::Int, 0, 100, 1, 0, "%"), 6);  // Mixer
    // Right side of a stereo DMA sample (Mixer).
    case Track::LevelR: return since(num("levelR", "Level R", ParamKind::Int, 0, 100, 1, 75, "%"), 9);
    case Track::MuteR: return since(flag("muteR", "Mute R", false), 9);
    case Track::SoloR: return since(flag("soloR", "Solo R", false), 9);
    case Track::Link: return since(flag("link", "Link", true), 9);
    case Track::Mono: return since(flag("mono", "Mono", false), 12);  // Mixer
    case Track::SendPre: return since(flag("sendPre", "Send Pre", false), 17);  // Mixer
    case Track::SendB: return since(num("sendB", "Send B", ParamKind::Int, 0, 100, 1, 0, "%"), 18);
    case Track::Count: break;
    }
    return {};
}

// The MIDI input settings: configuration of the user's controllers, not automatable.
bool isMidiSetting(Global g) {
    switch (g) {
    case Global::MidiRouting:
    case Global::Velocity:
    case Global::BendRange:
    case Global::WheelDepth:
    case Global::ArpClock:
    case Global::BendTarget:
    case Global::WheelTarget:
    case Global::Aftertouch:
    case Global::Mpe:
    case Global::MpeBendRange:
    case Global::MpeSlide:
    case Global::DrumPads:
    case Global::VelocityCurve:
    case Global::AftertouchCurve: return true;
    default: return false;
    }
}

// The whole table in paramIndex order. Each track repeats trackSpec under its own id "tNN_<field>" (t01 to t64),
// name "Tn <name>" and group "Track n".
std::array<ParamSpec, kParamCount> buildSpecs() {
    std::array<ParamSpec, kParamCount> specs;
    for (int g = 0; g < kGlobalParams; ++g) {
        ParamSpec s = globalSpec(Global(g));
        s.group = "Global";
        s.field = g;
        // MIDI settings: a matter of configuration, not of automation. Custom clock: typed in a dialogue, each
        // value builds a new engine. Tuning A4 and the Custom VBL rate: settings of the project, typed in the
        // Settings window.
        s.automatable = !isMidiSetting(Global(g)) && Global(g) != Global::ChipClockHz && Global(g) != Global::A4Hz &&
                        Global(g) != Global::VblHz;
        specs[size_t(paramIndex(Global(g)))] = std::move(s);
    }
    for (int t = 0; t < kTracks; ++t) {
        const std::string num2 = (t + 1 < 10 ? "0" : "") + std::to_string(t + 1);
        for (int f = 0; f < kTrackParams; ++f) {
            ParamSpec s = trackSpec(Track(f), t);
            s.id = "t" + num2 + "_" + s.id;
            s.name = "T" + std::to_string(t + 1) + " " + s.name;
            s.group = "Track " + std::to_string(t + 1);
            s.track = t;
            s.field = f;
            if (t >= 16) s.version = std::max(s.version, 12);  // tracks 17 to 32
            if (t >= 32) s.version = std::max(s.version, 13);  // tracks 33 to 64, unpublished
            specs[size_t(paramIndex(t, Track(f)))] = std::move(s);
        }
    }
    return specs;
}

}  // namespace

const std::array<ParamSpec, kParamCount>& paramSpecs() {
    static const std::array<ParamSpec, kParamCount> specs = buildSpecs();
    return specs;
}

int findParam(std::string_view id) {
    // Built on first use; the keys view the ids of the static table, which live as long as the program.
    static const std::unordered_map<std::string_view, int> index = [] {
        std::unordered_map<std::string_view, int> m;
        const auto& specs = paramSpecs();
        for (int i = 0; i < kParamCount; ++i) m.emplace(specs[size_t(i)].id, i);
        return m;
    }();
    const auto it = index.find(id);
    return it == index.end() ? -1 : it->second;
}

ParamValues defaultValues() {
    ParamValues v{};
    const auto& specs = paramSpecs();
    for (int i = 0; i < kParamCount; ++i) v[size_t(i)] = specs[size_t(i)].def;
    return v;
}

float clampToSpec(const ParamSpec& s, float v) noexcept {
    if (!std::isfinite(v)) return s.def;
    if (v < s.min) v = s.min;
    if (v > s.max) v = s.max;
    switch (s.kind) {
    case ParamKind::Bool: return v >= 0.5f ? 1.0f : 0.0f;
    case ParamKind::Int:
    case ParamKind::Choice:
    case ParamKind::Float:
        // The steps are counted from min (STE bass and treble: -12, -10... +12), not from 0.
        if (s.step > 0) {
            // In double, the step taken as the decimal it stands for (0.1f is 0.1): a value on a step, such as the
            // default -0.3 with steps of 0.1 from -12, reads back the same float (idempotent).
            const double step = std::round(double(s.step) * 1e6) / 1e6;
            v = float(double(s.min) + std::round((double(v) - s.min) / step) * step);
            if (v > s.max) v = s.max;
        }
        return v;
    }
    return v;
}

float toNormalized(const ParamSpec& s, float v) noexcept {
    if (s.max <= s.min) return 0;
    float t = 0;
    // Log scale: the inverse of v = min × (max / min)^t (fromNormalized); min is never 0 on such a range.
    if (s.scale == ParamScale::Log)
        t = float(std::log(double(v) / double(s.min)) / std::log(double(s.max) / double(s.min)));
    else
        t = (v - s.min) / (s.max - s.min);
    if (!(t > 0)) return 0;  // NaN included
    return t > 1 ? 1 : t;
}

float fromNormalized(const ParamSpec& s, float t) noexcept {
    if (!(t > 0)) t = 0;
    if (t > 1) t = 1;
    if (s.scale == ParamScale::Log)
        return float(double(s.min) * std::pow(double(s.max) / double(s.min), double(t)));
    return s.min + t * (s.max - s.min);
}

}  // namespace stym::plugin
