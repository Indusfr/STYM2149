// STYM2149 — pluginui: MASTER FX and TRACK FX windows (the seven effects of the main output and of a track;
// in frames; the send bus of the Master; the Delay and the Echo)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// One class, FxWindow, serves four windows: MASTER FX, TRACK FX and a step window of each (see the header). The window
// is driven by three constant tables below: kBlockSpecs (one entry per effect frame: its switch, its host parameter
// for MASTER FX, its FxParams flag for TRACK FX, its rows), kRowSpecs (one entry per slider row: host parameter or
// FxParams/TrackFx field, range, unit) and kSyncSpecs (the effects with a tempo Sync). MASTER FX writes host parameters
// (MainWindow::set); TRACK FX and the step windows edit a ymengine::TrackFx (fxBased(), editFx). The MASTER FX
// Mastering page lives in MasteringPanel.
#include "pluginui/MasterFxWindow.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Look.h"
#include "gemui/Alert.h"
#include "plugincore/Json.h"
#include "plugincore/Mapping.h"
#include "plugincore/Patches.h"
#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"
#include "pluginui/MasteringPanel.h"

namespace stym::pluginui {

using gemui::MenuItem;
using gemui::Rect;
using plugin::Global;
using ymengine::FxParams;
using ymengine::TrackFx;

namespace {

// Layout, in pixels.
constexpr double kSliderW = 129;  // like the sliders of the Arpeggiator
constexpr double kGap = 8, kRowMargin = 6, kPad = 8;  // between items, below each row, padding of the content (px)
constexpr double kSyncGap = 6;  // between On/Off and Sync, like the buttons of a row of the main window
constexpr double kSyncLabGap = 16;  // from an effect's check box to the name of its Sync check box
// The frames, like those of the Settings window.
constexpr double kFrameInset = 6;  // from a frame's sides to its rows
constexpr double kTop = 26;        // from a frame's top to its first row (the legend's line, then the rule)
constexpr double kBottom = 10;     // from the last row to the frame's bottom rule
constexpr double kColGap = 12;     // between two columns
constexpr double kFrameGap = 8;    // between two frames of a column
constexpr const char* kMasterOffWhy = "Master FX: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";
constexpr const char* kMonoTip = "Mono: the output mixed to mono, to check how it sounds (Master Mono of the Mixer)";
constexpr const char* kAbTip =
    "A/B: the mix without Master FX, at the same loudness, to compare; again: back to Master FX";
constexpr const char* kMasterPresetsTip =
    "Presets of Master FX: the whole of it or one effect; copy and paste the whole of it";
constexpr const char* kMasterInTip = "Level before Master FX (the mix of the tracks)";
constexpr const char* kMasterOutTip = "Level after Master FX: the output";
constexpr const char* kTrackOffWhy = "Track FX: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";
// MASTER FX: the Chorus and the Reverb play on the send bus, fed by the Send of each track in the Mixer; their Mix is
// the level they add (Indus, 03/11/2026 19:37). TRACK FX keeps all seven as inserts.
constexpr const char* kSendChorusTip = "Chorus on the send bus: a shimmering copy of what the tracks send (Send in the "
                                       "Mixer)";
constexpr const char* kSendReverbTip = "Reverb on the send bus: the room around what the tracks send (Send in the Mixer)";
constexpr const char* kSendChorusMixTip = "Level of the chorus added to the tracks that send to it";
constexpr const char* kSendReverbMixTip = "Level of the reverb added to the tracks that send to it";
constexpr const char* kSendTip = "Send of the focused track to the chorus, the reverb and the delay, the same as in the "
                                 "Mixer";
constexpr int kDelayBlock = 7;                    // MASTER FX: the Delay of the send bus
constexpr int kDriveBlock = 8;                    // the Drive, the first insert
// TRACK FX only: Gate, EQ, Bitcrusher, the track's Delay and Width, ymengine::FxBlock 8 to 12.
constexpr int kGateBlock = 9, kEqBlock = 10, kCrushBlock = 11, kTDelayBlock = 12, kWidthBlock = 13;
constexpr int kSendFrame = FxWindow::kBlocks;      // in the columns below: the SEND frame of MASTER FX
constexpr int kEchoFrame = FxWindow::kBlocks + 1;  // and the ECHO frame of TRACK FX
// The Echo and the Delay, from the Effects window.
constexpr const char* kEchoTip =
    "Echo: play each note of this sound again, quieter each time; Authentic 3 ch plays the repeats on the chip";
constexpr const char* kEchoBuzzTip =
    "Echo: none for Sync Buzzer in 3 ch, a repeat would restart the shared hardware envelope at full level";
constexpr const char* kDelayTip = "Delay: echoes of the sound of every track, as much as its Send in the Mixer";

// Frames in three columns, of about the same height. TRACK FX in the order of the sound, the Drive first,
// the Echo last; MASTER FX its inserts in that order, the Send of the focused track, then the send bus: the
// Chorus, the Reverb and the Delay. A step window has neither the Echo nor the Delay.
// TRACK FX in four columns.
const std::vector<std::vector<int>> kTrackColumns = {
    {kDriveBlock, 0, kGateBlock}, {1, 2, 3, kCrushBlock}, {4, 5, 6}, {kEqBlock, kTDelayBlock, kWidthBlock, kEchoFrame}};
const std::vector<std::vector<int>> kStepTrackColumns = {
    {kDriveBlock, 0, kGateBlock}, {1, 2, 3, kCrushBlock}, {4, 5, 6}, {kEqBlock, kTDelayBlock, kWidthBlock}};
const std::vector<std::vector<int>> kMasterColumns = {{kDriveBlock, 0, 1}, {2, 3, 6, kSendFrame}, {4, 5, kDelayBlock}};
const std::vector<std::vector<int>> kStepMasterColumns = {{kDriveBlock, 0, 1}, {2, 3, 6, kSendFrame}, {4, 5}};
// Legends of the frames, in the order of the blocks.
constexpr std::array<const char*, FxWindow::kBlocks> kLegends = {
    "FILTER", "PHASER", "FLANGER", "TAPE", "CHORUS", "REVERB", "COMPRESSOR", "DELAY", "DRIVE",
    "GATE",   "EQ",     "BITCRUSHER", "DELAY", "WIDTH"};

// Names in the order of ymengine::FilterType and ymengine::ChorusMode.
constexpr std::array<const char*, ymengine::kFilterTypes> kFilters = {"Off",  "LP12",  "LP24", "BP12",
                                                                      "HP12", "Notch", "Comb"};
constexpr std::array<const char*, ymengine::kFilterTypes> kFilterTips = {
    "Filter off",
    "LP12: low-pass, 12 dB per octave",
    "LP24: low-pass, 24 dB per octave, steeper",
    "BP12: band-pass around the cutoff",
    "HP12: high-pass, 12 dB per octave",
    "Notch: removes a band around the cutoff",
    "Comb: a peak at each harmonic of the cutoff, Resonance its strength"};
// Names in the order of ymengine::DriveType.
constexpr std::array<const char*, ymengine::kDriveTypes> kDrives = {"Off", "Saturation", "Overdrive", "Distortion",
                                                                    "Fuzz"};
constexpr std::array<const char*, ymengine::kDriveTypes> kDriveTips = {
    "Drive off",
    "Saturation: a soft, warm rounding of the peaks",
    "Overdrive: a gentle, uneven crunch, like a valve amplifier pushed",
    "Distortion: the peaks cut, a hard and bright edge",
    "Fuzz: cut hard and unevenly, a thick and buzzing sound"};
constexpr std::array<const char*, ymengine::kChorusModes> kModes = {"Free", "Slow", "Fast", "Slow+Fast", "Ensemble"};
constexpr std::array<const char*, ymengine::kChorusModes> kModeTips = {
    "Free: Rate and Depth as set",
    "Slow: a slow, gentle movement",
    "Fast: a quicker movement",
    "Slow+Fast: both movements at once",
    "Ensemble: three voices with a slow and a fast wobble, like a string ensemble"};

// The chain: this window's block of an effect of the engine (ymengine::FxBlock: the Drive is 7 there; the
// ninth effect, the Delay of MASTER FX).
constexpr int windowBlock(uint8_t b) {
    return b == uint8_t(ymengine::FxBlock::Drive) ? kDriveBlock
           : b == plugin::kFxChainNinth           ? kDelayBlock
           : b > uint8_t(ymengine::FxBlock::Drive) ? int(b) + 1
                                                   : int(b);
}
// And back: the ymengine::FxBlock of a block of this window (-1: the Delay of MASTER FX, not one).
constexpr int engineBlock(int b) {
    return b == kDriveBlock ? int(ymengine::FxBlock::Drive) : b == kDelayBlock ? -1 : b > kDriveBlock ? b - 1 : b;
}
static_assert(windowBlock(uint8_t(ymengine::FxBlock::Width)) == kWidthBlock && engineBlock(kGateBlock) == 8);
constexpr const char* kPlaceTip = "Effect played at this place of the chain; one placed elsewhere swaps with it";
// The effects whose place changes nothing in the sound: the Echo, notes of the chip, and the send bus.
constexpr const char* kEchoPlaceTip = "Echo: its repeats are notes of the chip, played before every effect: its place "
                                      "changes nothing in the sound; one placed elsewhere swaps with it";
constexpr const char* kSendPlaceTip = "Effect of the send bus, fed by the Send of each track, beside the inserts: its "
                                      "place changes nothing in the sound; one placed elsewhere swaps with it";
// an effect switched off, its menu and its B/S greyed.
constexpr const char* kPlaceOffTip = "Effect switched off: tick its box to choose it or use B and S; its place can "
                                     "still be dragged onto another";
constexpr const char* kPlaceOnTip = "Switches this effect on or off, as the first row of its frame does";
constexpr const char* kBypassTip = "Bypass: the sound goes around the whole chain, every setting kept";
constexpr const char* kMasterBypassTip =
    "Bypass: the sound goes around the inserts, every setting kept; the send bus plays on";
constexpr const char* kDefaultTip = "Default order: Drive, Filter, Phaser, Flanger, Tape, Chorus, Reverb, Compressor, "
                                    "Gate, EQ, Bitcrusher, Delay, Width";
constexpr const char* kEchoDefaultTip = "Default order: Drive, Filter, Phaser, Flanger, Tape, Chorus, Reverb, "
                                        "Compressor, Gate, EQ, Bitcrusher, Delay, Width, Echo";
constexpr const char* kPlaceBTip = "Bypass this effect alone: it stays on, every setting kept, but is not heard";
constexpr const char* kPlaceSTip = "Solo: hear this effect alone in the chain, the others bypassed (not saved)";
constexpr const char* kPresetsTip = "Presets and clipboard of the whole chain; those of an effect are in its place's "
                                    "menu";
constexpr const char* kCompactTip = "Compact: fold away the frames of the effects that are off";
constexpr const char* kInTip = "Level of the track's sound before its effects";
constexpr const char* kOutTip = "Level of the track's sound after its effects";
constexpr const char* kKeyTip = "Key of the compressor: its own sound, or that of another track (sidechain, ducking)";
constexpr const char* kTPingTip = "Ping-pong: the echoes go from one side to the other";
constexpr const char* kMasterDefaultTip =
    "Default order: Drive, Filter, Phaser, Flanger, Tape, Chorus, Reverb, Compressor, Delay";
constexpr double kPlaceGap = 16;  // between two places of the CHAIN frame

// An effect frame: what its first row switches and where its rows are. Indexed by the window's block number (0 the
// Filter ... 13 the Width, see kLegends), which differs from ymengine::FxBlock (windowBlock, engineBlock).
struct BlockSpec {
    const char* name;
    const char* id;  // id of its On/Off (or type) button, without the window's prefix
    Global on;                // its host parameter (MASTER FX)
    bool FxParams::* flag;    // its field (TRACK FX); the Filter: its type
    const char* tip;
    int first, count;         // its rows in kRowSpecs
};
constexpr BlockSpec kBlockSpecs[FxWindow::kBlocks] = {
    {"Filter", "fxFilter", Global::FxFilter, nullptr, "Filter: its type", 0, 8},
    {"Phaser", "fxPhaser", Global::FxPhaser, &FxParams::phaser, "Phaser: notches swept up and down the sound", 8, 4},
    {"Flanger", "fxFlanger", Global::FxFlanger, &FxParams::flanger, "Flanger: a short swept delay, a jet-like sweep",
     12, 4},
    {"Tape", "fxTape", Global::FxTape, &FxParams::tape,
     "Tape: warm saturation and softer treble, like a tape recording", 16, 2},
    {"Chorus", "fxChorus", Global::FxChorus, &FxParams::chorus, "Chorus: a wider, shimmering copy of the sound", 18,
     3},
    {"Reverb", "fxReverb", Global::FxReverb, &FxParams::reverb, "Reverb: the room around the sound", 21, 3},
    {"Compressor", "fxComp", Global::FxComp, &FxParams::comp, "Compressor: evens out the level of the output", 24,
     6},
    {"Delay", "fxDelay", Global::DelayOn, nullptr, kDelayTip, 30, 4},  // MASTER FX only
    {"Drive", "fxDist", Global::FxDist, nullptr, "Drive: its type", 34, 3},
    // TRACK FX only.
    {"Gate", "fxGate", Global::Count, &FxParams::gate, "Gate: the sound falls silent below its threshold", 37, 4},
    {"EQ", "fxEq", Global::Count, &FxParams::eq, "EQ: a low shelf, a middle band and a high shelf", 41, 7},
    {"Bitcrusher", "fxCrush", Global::Count, &FxParams::crusher, "Bitcrusher: fewer bits and a lower sample rate",
     48, 3},
    {"Delay", "fxTrackDelay", Global::Count, &FxParams::delay, "Delay: echoes of this track's sound alone", 51, 3},
    {"Width", "fxWidth", Global::Count, &FxParams::width, "Width: a narrower or wider stereo image, and the Haas effect",
     54, 2},
};
// The Mix of the Filter and of the Tape, rows after the others, shown last in their frame.
constexpr int kFilterMixRow = 56, kTapeMixRow = 57;

// The divisions of the LFO (kLfoDivisionTicks), and those of the Delay and the Echo (kDelayDivisionBeats).
constexpr std::array<const char*, ymengine::kLfoDivisions> kDivNames = {
    "4/1", "2/1", "1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64"};
constexpr std::array<const char*, ymengine::kDelayDivisions> kDelayDivNames = {
    "1/2", "1/4D", "1/4", "1/4T", "1/8D", "1/8", "1/8T", "1/16D", "1/16", "1/16T", "1/32"};
constexpr const char* kSyncTip =
    "Sync to the tempo: one sweep per division, at the host's tempo in a DAW, the sequencer's otherwise; off: Rate in "
    "Hz";
constexpr const char* kDivTip = "Sweep: a division of the tempo";
constexpr const char* kDelaySyncTip = "Sync to the tempo: one echo per Division, at the host's tempo in a DAW, the "
                                      "sequencer's otherwise; off: Time in ms";
constexpr const char* kDelayDivTip = "Delay time: a division of the tempo";

// Sync of the Phaser, the Flanger and the Chorus and of the Delay: its block, its Rate (Time) row, its
// ids, its host parameters (MASTER FX), its fields (TRACK FX; none for the Delay), its divisions and its tips.
struct SyncSpec {
    int block, rateRow;
    const char *id, *divId;
    Global on, div;
    bool FxParams::* flag;
    uint8_t FxParams::* division;
    const char* const* names;
    int count;
    const char *tip, *divTip;
};
constexpr SyncSpec kSyncSpecs[] = {
    {1, 8, "fxPhaserSync", "fxPhaserDiv", Global::FxPhaserSync, Global::FxPhaserDiv, &FxParams::phaserSync,
     &FxParams::phaserDiv, kDivNames.data(), ymengine::kLfoDivisions, kSyncTip, kDivTip},
    {2, 12, "fxFlangerSync", "fxFlangerDiv", Global::FxFlangerSync, Global::FxFlangerDiv, &FxParams::flangerSync,
     &FxParams::flangerDiv, kDivNames.data(), ymengine::kLfoDivisions, kSyncTip, kDivTip},
    {4, 18, "fxChorusSync", "fxChorusDiv", Global::FxChorusSync, Global::FxChorusDiv, &FxParams::chorusSync,
     &FxParams::chorusDiv, kDivNames.data(), ymengine::kLfoDivisions, kSyncTip, kDivTip},
    {kDelayBlock, 30, "fxDelaySync", "fxDelayDiv", Global::DelaySync, Global::DelayDivision, nullptr, nullptr,
     kDelayDivNames.data(), ymengine::kDelayDivisions, kDelaySyncTip, kDelayDivTip},
    {kTDelayBlock, 51, "fxTrackDelaySync", "fxTrackDelayDiv", Global::Count, Global::Count, &FxParams::delaySync,
     &FxParams::delayDiv, kDelayDivNames.data(), ymengine::kDelayDivisions, kDelaySyncTip, kDelayDivTip},
};
// The Sync whose Rate row is `row`, or of block `b`; -1 if none.
int syncOfRow(int row) {
    for (int s = 0; s < int(std::size(kSyncSpecs)); ++s)
        if (kSyncSpecs[s].rateRow == row) return s;
    return -1;
}
int syncOfBlock(int b) {
    for (int s = 0; s < int(std::size(kSyncSpecs)); ++s)
        if (kSyncSpecs[s].block == b) return s;
    return -1;
}

// A slider row. MASTER FX rows take range and scale from the host parameter's ParamSpec; TRACK FX-only rows (g ==
// kNone) carry their own range here.
struct RowSpec {
    const char* label;
    const char* id;
    Global g;               // its host parameter (MASTER FX) and its range; Count: TRACK FX only, the range below
    double FxParams::* fx;  // its field (TRACK FX), or
    double TrackFx::* env;  // that of the envelope of a track's filter
    double scale;           // value shown = field × scale
    double min, max, step;  // range of a TRACK FX row only
    bool log;
    const char* tip;
    int decimals;
    const char* unit;  // after the number, with its space when it has one
    int chars;         // width of the field in characters (its longest text)
};
constexpr Global kNone = Global::Count;
constexpr RowSpec kRowSpecs[FxWindow::kRows] = {
    // Filter.
    {"Cutoff", "fxCutoff", Global::FxCutoff, &FxParams::cutoffHz, nullptr, 1, 0, 0, 0, false,
     "Cutoff frequency of the filter", 0, " Hz", 8},
    {"Resonance", "fxResonance", Global::FxResonance, &FxParams::resonance, nullptr, 100, 0, 0, 0, false,
     "Resonance: the peak at the cutoff (Comb: the strength of its peaks)", 0, " %", 5},
    {"Env", "fxEnv", kNone, nullptr, &TrackFx::envOct, 1, -ymengine::kFxEnvOctMax, ymengine::kFxEnvOctMax, 0.1, false,
     "Envelope amount: octaves added to the cutoff at the top of the envelope (negative: down)", 1, " oct", 8},
    {"Attack", "fxEnvA", kNone, nullptr, &TrackFx::envAttackMs, 1, 1, ymengine::kFxEnvMsMax, 1, true,
     "Attack of the filter envelope: from each note of the track up to its top", 0, " ms", 7},
    {"Decay", "fxEnvD", kNone, nullptr, &TrackFx::envDecayMs, 1, 1, ymengine::kFxEnvMsMax, 1, true,
     "Decay of the filter envelope: from its top down to Sustain", 0, " ms", 7},
    {"Sustain", "fxEnvS", kNone, nullptr, &TrackFx::envSustain, 100, 0, 100, 1, false,
     "Sustain: the level of the filter envelope while the track holds a note", 0, " %", 5},
    {"Release", "fxEnvR", kNone, nullptr, &TrackFx::envReleaseMs, 1, 1, ymengine::kFxEnvMsMax, 1, true,
     "Release of the filter envelope once the track holds no note", 0, " ms", 7},
    {"Key track", "fxKey", kNone, nullptr, &TrackFx::keyTrack, 100, 0, 100, 1, false,
     "Key tracking: the cutoff follows the note played (100 %: an octave per octave, the cutoff set at C4)", 0, " %",
     5},
    // Phaser.
    {"Rate", "fxPhaserRate", Global::FxPhaserRate, &FxParams::phaserRate, nullptr, 1, 0, 0, 0, false,
     "Speed of the phaser sweep", 2, " Hz", 8},
    {"Depth", "fxPhaserDepth", Global::FxPhaserDepth, &FxParams::phaserDepth, nullptr, 100, 0, 0, 0, false,
     "Depth of the phaser sweep: up to 6 octaves above 200 Hz", 0, " %", 5},
    {"Feedback", "fxPhaserFeedback", Global::FxPhaserFeedback, &FxParams::phaserFeedback, nullptr, 100, 0, 0, 0,
     false, "Feedback of the phaser: deeper notches (negative: the notches in between)", 0, " %", 6},
    {"Mix", "fxPhaserMix", Global::FxPhaserMix, &FxParams::phaserMix, nullptr, 100, 0, 0, 0, false,
     "Level of the phaser against the dry sound", 0, " %", 5},
    // Flanger.
    {"Rate", "fxFlangerRate", Global::FxFlangerRate, &FxParams::flangerRate, nullptr, 1, 0, 0, 0, false,
     "Speed of the flanger sweep", 2, " Hz", 8},
    {"Depth", "fxFlangerDepth", Global::FxFlangerDepth, &FxParams::flangerDepth, nullptr, 100, 0, 0, 0, false,
     "Depth of the flanger sweep: a delay of 0.3 up to 7 ms", 0, " %", 5},
    {"Feedback", "fxFlangerFeedback", Global::FxFlangerFeedback, &FxParams::flangerFeedback, nullptr, 100, 0, 0, 0,
     false, "Feedback of the flanger: a stronger, more metallic sweep (negative: hollower)", 0, " %", 6},
    {"Mix", "fxFlangerMix", Global::FxFlangerMix, &FxParams::flangerMix, nullptr, 100, 0, 0, 0, false,
     "Level of the flanger against the dry sound", 0, " %", 5},
    // Tape.
    {"Drive", "fxDrive", Global::FxDrive, &FxParams::drive, nullptr, 100, 0, 0, 0, false,
     "Drive: how hard the sound hits the tape", 0, " %", 5},
    {"Wow", "fxWow", Global::FxWow, &FxParams::wow, nullptr, 100, 0, 0, 0, false,
     "Wow and flutter: the slow and fast wobble of the tape speed", 0, " %", 5},
    // Chorus.
    {"Rate", "fxChorusRate", Global::FxChorusRate, &FxParams::chorusRate, nullptr, 1, 0, 0, 0, false,
     "Speed of the chorus movement", 2, " Hz", 7},
    {"Depth", "fxChorusDepth", Global::FxChorusDepth, &FxParams::chorusDepth, nullptr, 100, 0, 0, 0, false,
     "Depth of the chorus movement", 0, " %", 5},
    {"Mix", "fxChorusMix", Global::FxChorusMix, &FxParams::chorusMix, nullptr, 100, 0, 0, 0, false,
     "Level of the chorus against the dry sound", 0, " %", 5},
    // Reverb.
    {"Size", "fxReverbSize", Global::FxReverbSize, &FxParams::reverbSize, nullptr, 100, 0, 0, 0, false,
     "Size of the room: how long the reverb lasts", 0, " %", 5},
    {"Damping", "fxReverbDamp", Global::FxReverbDamp, &FxParams::reverbDamp, nullptr, 100, 0, 0, 0, false,
     "Damping: how quickly the treble of the reverb fades", 0, " %", 5},
    {"Mix", "fxReverbMix", Global::FxReverbMix, &FxParams::reverbMix, nullptr, 100, 0, 0, 0, false,
     "Level of the reverb against the dry sound", 0, " %", 5},
    // Compressor.
    {"Threshold", "fxThreshold", Global::FxThreshold, &FxParams::thresholdDb, nullptr, 1, 0, 0, 0, false,
     "Level above which the compressor works", 0, " dB", 6},
    {"Ratio", "fxRatio", Global::FxRatio, &FxParams::ratio, nullptr, 1, 0, 0, 0, false,
     "How much the level above the threshold is reduced", 1, ":1", 6},
    {"Attack", "fxAttack", Global::FxAttack, &FxParams::attackMs, nullptr, 1, 0, 0, 0, false,
     "How quickly the compressor reacts", 1, " ms", 8},
    {"Release", "fxRelease", Global::FxRelease, &FxParams::releaseMs, nullptr, 1, 0, 0, 0, false,
     "How quickly the compressor lets go", 0, " ms", 7},
    {"Makeup", "fxMakeup", Global::FxMakeup, &FxParams::makeupDb, nullptr, 1, 0, 0, 0, false,
     "Gain added after the compressor", 0, " dB", 5},
    {"Mix", "fxCompMix", Global::FxCompMix, &FxParams::compMix, nullptr, 100, 0, 0, 0, false,
     "Level of the compressed sound against the dry sound: below 100 %, parallel compression", 0, " %", 5},
    // Delay (MASTER FX): host parameters, Time and Hi cut logarithmic.
    {"Time", "fxDelayTime", Global::DelayTime, nullptr, nullptr, 1, 0, 0, 0, false, "Delay time in milliseconds", 0,
     " ms", 7},
    {"Feedback", "fxDelayFeedback", Global::DelayFeedback, nullptr, nullptr, 1, 0, 0, 0, false,
     "Feedback: how much of each echo comes back in the next one", 0, " %", 5},
    {"Hi cut", "fxDelayHiCut", Global::DelayHiCut, nullptr, nullptr, 1, 0, 0, 0, false,
     "Hi cut: each echo loses the treble above this frequency", 0, " Hz", 8},
    {"Level", "fxDelayLevel", Global::DelayLevel, nullptr, nullptr, 1, 0, 0, 0, false, "Level of the echoes in the mix",
     0, " %", 5},
    // Drive.
    {"Drive", "fxDistDrive", Global::FxDistDrive, &FxParams::driveAmount, nullptr, 100, 0, 0, 0, false,
     "Drive: how hard the sound is pushed into the curve; the level stays the same", 0, " %", 5},
    {"Tone", "fxDistTone", Global::FxDistTone, &FxParams::driveTone, nullptr, 100, 0, 0, 0, false,
     "Tone: darker to the left, brighter to the right (a low-pass from 1 kHz to 18 kHz)", 0, " %", 5},
    {"Mix", "fxDistMix", Global::FxDistMix, &FxParams::driveMix, nullptr, 100, 0, 0, 0, false,
     "Level of the driven sound against the dry sound", 0, " %", 5},
    // Gate.
    {"Threshold", "fxGateThreshold", Global::Count, &FxParams::gateThresholdDb, nullptr, 1, -80, 0, 1, false,
     "Level below which the gate closes", 0, " dB", 6},
    {"Range", "fxGateRange", Global::Count, &FxParams::gateRangeDb, nullptr, 1, 0, 80, 1, false,
     "How far the level falls while the gate is closed (80 dB: silence)", 0, " dB", 5},
    {"Attack", "fxGateAttack", Global::Count, &FxParams::gateAttackMs, nullptr, 1, 0.1, 500, 0.1, true,
     "How quickly the gate opens", 1, " ms", 8},
    {"Release", "fxGateRelease", Global::Count, &FxParams::gateReleaseMs, nullptr, 1, 1, 5000, 1, true,
     "How quickly the gate closes", 0, " ms", 7},
    // EQ.
    {"Low", "fxEqLowHz", Global::Count, &FxParams::eqLowHz, nullptr, 1, 30, 600, 1, true,
     "Frequency of the low shelf", 0, " Hz", 6},
    {"Low gain", "fxEqLow", Global::Count, &FxParams::eqLowDb, nullptr, 1, -15, 15, 0.5, false,
     "Gain of the low shelf", 1, " dB", 7},
    {"Mid", "fxEqMidHz", Global::Count, &FxParams::eqMidHz, nullptr, 1, 150, 8000, 1, true,
     "Centre of the middle band", 0, " Hz", 7},
    {"Mid gain", "fxEqMid", Global::Count, &FxParams::eqMidDb, nullptr, 1, -15, 15, 0.5, false,
     "Gain of the middle band", 1, " dB", 7},
    {"Mid Q", "fxEqQ", Global::Count, &FxParams::eqMidQ, nullptr, 1, 0.3, 8, 0.1, true,
     "Width of the middle band: the higher, the narrower", 1, "", 4},
    {"High", "fxEqHighHz", Global::Count, &FxParams::eqHighHz, nullptr, 1, 1500, 16000, 1, true,
     "Frequency of the high shelf", 0, " Hz", 8},
    {"High gain", "fxEqHigh", Global::Count, &FxParams::eqHighDb, nullptr, 1, -15, 15, 0.5, false,
     "Gain of the high shelf", 1, " dB", 7},
    // Bitcrusher.
    {"Bits", "fxCrushBits", Global::Count, &FxParams::crushBits, nullptr, 1, 1, 16, 1, false,
     "Bits kept: the fewer, the rougher and noisier", 0, "", 2},
    {"Down", "fxCrushDown", Global::Count, &FxParams::crushDown, nullptr, 1, 1, 64, 1, false,
     "Each sample held this many times: a lower sample rate and its aliasing", 0, "x", 3},
    {"Mix", "fxCrushMix", Global::Count, &FxParams::crushMix, nullptr, 100, 0, 100, 1, false,
     "Level of the crushed sound against the dry sound", 0, " %", 5},
    // Delay of the track.
    {"Time", "fxTrackDelayTime", Global::Count, &FxParams::delayMs, nullptr, 1, 1, 1000, 1, true,
     "Delay time in milliseconds", 0, " ms", 7},
    {"Feedback", "fxTrackDelayFeedback", Global::Count, &FxParams::delayFeedback, nullptr, 100, 0, 95, 1, false,
     "Feedback: how much of each echo comes back in the next one", 0, " %", 5},
    {"Mix", "fxTrackDelayMix", Global::Count, &FxParams::delayMix, nullptr, 100, 0, 100, 1, false,
     "Level of the echoes against the dry sound", 0, " %", 5},
    // Width.
    {"Width", "fxWidthAmount", Global::Count, &FxParams::widthAmount, nullptr, 100, 0, 200, 1, false,
     "Stereo width: 0 % mono, 100 % as it is, 200 % twice as wide", 0, " %", 5},
    {"Haas", "fxHaas", Global::Count, &FxParams::haasMs, nullptr, 1, 0, 30, 0.5, false,
     "Haas: the right side that many ms after the left, a wider image (0: off)", 1, " ms", 7},
    // The Mix of the Filter and of the Tape.
    {"Mix", "fxFilterMix", Global::Count, &FxParams::filterMix, nullptr, 100, 0, 100, 1, false,
     "Level of the filtered sound against the dry sound", 0, " %", 5},
    {"Mix", "fxTapeMix", Global::Count, &FxParams::tapeMix, nullptr, 100, 0, 100, 1, false,
     "Level of the tape sound against the dry sound", 0, " %", 5},
};
constexpr int kChorusRate = 18, kChorusDepth = 19;
static_assert(std::size(kSyncSpecs) == size_t(FxWindow::kSyncs));
static_assert(kSyncSpecs[0].rateRow == 8 && kSyncSpecs[1].rateRow == 12 && kSyncSpecs[2].rateRow == kChorusRate);
static_assert(kBlockSpecs[kDelayBlock].first == kSyncSpecs[3].rateRow &&
              kBlockSpecs[kDelayBlock].first + kBlockSpecs[kDelayBlock].count == kBlockSpecs[kDriveBlock].first &&
              kBlockSpecs[kDriveBlock].first + kBlockSpecs[kDriveBlock].count == kBlockSpecs[kGateBlock].first);
static_assert(kBlockSpecs[kWidthBlock].first + kBlockSpecs[kWidthBlock].count == kFilterMixRow &&
              kTapeMixRow + 1 == FxWindow::kRows && kBlockSpecs[kTDelayBlock].first == kSyncSpecs[4].rateRow);

const plugin::ParamSpec& spec(Global g) { return plugin::paramSpec(plugin::paramIndex(g)); }  // a host parameter's spec

// Range of a row in the unit shown.
struct Range {
    double min, max, step;
    bool log;
};
Range rangeOf(int row) {
    const RowSpec& r = kRowSpecs[row];
    if (r.g == kNone) return {r.min, r.max, r.step, r.log};
    const plugin::ParamSpec& s = spec(r.g);
    return {double(s.min), double(s.max), double(s.step), s.scale == plugin::ParamScale::Log};
}

// A value on the step of its range, within it.
double snap(const Range& r, double v) {
    v = std::clamp(std::isfinite(v) ? v : r.min, r.min, r.max);
    if (r.step > 0) v = r.min + std::round((v - r.min) / r.step) * r.step;
    return std::clamp(v, r.min, r.max);
}
// Slider position to value: linear rows use the value itself as position; logarithmic rows map 0..kLogPositions to
// min..max geometrically (equal ratios per position).
double ofPosition(const Range& r, double pos) {
    if (!r.log) return snap(r, pos);
    const double t = std::clamp(pos, 0.0, double(FxWindow::kLogPositions)) / FxWindow::kLogPositions;
    return snap(r, r.min * std::pow(r.max / r.min, t));
}
// Value to slider position, the inverse of ofPosition.
double toPosition(const Range& r, double v) {
    if (!r.log) return snap(r, v);
    v = std::clamp(std::isfinite(v) ? v : r.min, r.min, r.max);
    const double t = std::log(v / r.min) / std::log(r.max / r.min);
    return std::clamp(std::round(t * FxWindow::kLogPositions), 0.0, double(FxWindow::kLogPositions));
}
// The effect a row belongs to.
int blockOf(int row) {
    if (row == kFilterMixRow) return 0;
    if (row == kTapeMixRow) return 3;
    for (int b = 0; b < FxWindow::kBlocks; ++b)
        if (row >= kBlockSpecs[b].first && row < kBlockSpecs[b].first + kBlockSpecs[b].count) return b;
    return 0;
}
// The row of a host parameter, -1 if none.
int rowOf(Global g) {
    for (int r = 0; r < FxWindow::kRows; ++r)
        if (kRowSpecs[r].g == g) return r;
    return -1;
}

}  // namespace

// ------------------------------------------------------------------------------------------- meter

// The status gives the reduction as a negative gain in dB; the meter keeps its magnitude.
void ReductionMeter::push(double reductionDb) {
    const double now = std::clamp(std::isfinite(reductionDb) ? -reductionDb : 0.0, 0.0, kRangeDb);
    level_ = std::max(now, level_ - 1.5);  // falls by 45 dB a second at 30 statuses a second
    if (level_ >= hold_) {
        hold_ = level_;
        holdAge_ = 0;
    } else if (++holdAge_ >= 30) {
        hold_ = level_;
        holdAge_ = 0;
    }
    repaint();
}

void ReductionMeter::setNeedle(bool on) {
    if (on == needle_) return;
    needle_ = on;
    repaint();
}

void ReductionMeter::place(const gemui::Box& b) {
    setBox(needle_ ? gemui::Box{b.x, b.y, std::min(b.w, double(kNeedleW)), double(kNeedleH)} : b);
}

double ReductionMeter::sweep(double db) noexcept {
    return std::sqrt(std::clamp(std::isfinite(db) ? db : 0.0, 0.0, kRangeDb) / kRangeDb);
}

void ReductionMeter::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Left && onClick) onClick();
}

// The needle meter: 0 dB at the right end of the arc, kRangeDb at the left; red past 6 dB in Color.
void ReductionMeter::paintNeedle(gemui::Painter& p) const {
    std::array<DialMark, kMarks.size()> marks;
    for (size_t k = 0; k < kMarks.size(); ++k) {
        const int db = kMarks[k];
        marks[k] = {1 - sweep(db), db ? "-" + std::to_string(db) : "0", db ? 0.0 : 0.5};
    }
    paintNeedleDial(p, bounds(), marks, 0, 1 - sweep(6), 1 - sweep(level_), 1 - sweep(hold_), hold_ > level_ + 0.5);
}

// The bar: black from the right edge, as wide as the reduction over kRangeDb; the hold a 2 px line.
void ReductionMeter::paint(gemui::Painter& p) {
    const Rect r = bounds();
    p.fill(r, gemui::colors::kWhite);
    p.frame(r, 2, gemui::colors::kBlack);
    if (needle_) {
        paintNeedle(p);
        return;
    }
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    // In Color (Indus, 20/11/2026 17:13): on dark grey as the In and Out levels, from the right edge yellow up
    // to 6 dB of reduction, orange up to 12 dB, red beyond; the hold in the colour of its depth.
    if (gemui::falconLook()) {
        p.fill(in, gemui::rgb(0x30, 0x30, 0x30));
        const auto x = [&](double db) { return std::clamp(int(double(in.w) * db / kRangeDb + 0.5), 0, in.w); };
        const auto colourAt = [](double db) {
            return db <= 6 ? gemui::rgb(0xF0, 0xD0, 0x20) : db <= 12 ? gemui::rgb(0xF0, 0x98, 0x20)
                                                                    : gemui::rgb(0xE0, 0x20, 0x20);
        };
        const int n = x(level_);
        for (const auto [a, b] : {std::pair{0.0, 6.0}, {6.0, 12.0}, {12.0, kRangeDb}}) {
            const int x0 = x(a), x1 = std::min(n, x(b));
            if (x1 > x0) p.fill({in.right() - x1, in.y, x1 - x0, in.h}, colourAt(b));
        }
        if (hold_ > level_ + 0.5) p.fill({in.right() - std::max(2, x(hold_)), in.y, 2, in.h}, colourAt(hold_));
        return;
    }
    const int w = std::clamp(int(double(in.w) * level_ / kRangeDb + 0.5), 0, in.w);
    p.fill({in.x + in.w - w, in.y, w, in.h}, gemui::colors::kBlack);
    if (hold_ > level_ + 0.5) {
        const int x = in.x + in.w - std::clamp(int(double(in.w) * hold_ / kRangeDb + 0.5), 2, in.w);
        p.fill({x, in.y, 2, in.h}, gemui::colors::kBlack);
    }
}

// ------------------------------------------------------------------------------------------- level

// Peak to dB above -kRangeDb, with the same fall (1.5 dB a call) and one-second hold as ReductionMeter; repaints only
// when something moves.
void LevelBar::push(double peak) {
    const double db = peak > 0 && std::isfinite(peak) ? 20 * std::log10(peak) : -kRangeDb;
    const double now = std::clamp(db + kRangeDb, 0.0, kRangeDb);
    const double last = level_;
    level_ = std::max(now, level_ - 1.5);  // falls by 45 dB a second at 30 statuses a second
    if (level_ >= hold_) {
        hold_ = level_;
        holdAge_ = 0;
    } else if (++holdAge_ >= 30) {
        hold_ = level_;
        holdAge_ = 0;
    }
    if (level_ != last || holdAge_ == 0) repaint();
}

void LevelBar::paint(gemui::Painter& p) {
    const Rect r = bounds();
    // In Color, the colours of the Mixer's and the Tracker's meters (Indus, 20/11/2026 17:04): green, yellow
    // past 70 %, red past 90 %, the held peak; full scale (0 dB) as a clip.
    if (gemui::falconLook()) {
        p.frame(r, 2, gemui::colors::kBlack);
        const double fill = std::clamp(level_ / kRangeDb * 100, 0.0, 100.0);
        const double hold = hold_ > level_ + 0.5 ? std::clamp(hold_ / kRangeDb * 100, 0.0, 100.0) : 0.0;
        paintColourLevel(p, r.inset(2), fill, hold, level_ >= kRangeDb - 0.05, false);
        return;
    }
    p.fill(r, gemui::colors::kWhite);
    p.frame(r, 2, gemui::colors::kBlack);
    const Rect in{r.x + 2, r.y + 2, r.w - 4, r.h - 4};
    const int w = std::clamp(int(double(in.w) * level_ / kRangeDb + 0.5), 0, in.w);
    p.fill({in.x, in.y, w, in.h}, gemui::colors::kBlack);
    if (hold_ > level_ + 0.5) {
        const int x = in.x + std::clamp(int(double(in.w) * hold_ / kRangeDb + 0.5), 2, in.w) - 2;
        p.fill({x, in.y, 2, in.h}, gemui::colors::kBlack);
    }
}

// ------------------------------------------------------------------------------------------- values

double FxWindow::valueOfPosition(Global g, double pos) noexcept {
    const int r = rowOf(g);
    return r < 0 ? 0.0 : ofPosition(rangeOf(r), pos);
}

double FxWindow::positionOfValue(Global g, double v) noexcept {
    const int r = rowOf(g);
    return r < 0 ? 0.0 : toPosition(rangeOf(r), v);
}

double FxWindow::rowPosition(int row, double v) const noexcept { return toPosition(rangeOf(row), v); }
double FxWindow::rowOfPosition(int row, double pos) const noexcept { return ofPosition(rangeOf(row), pos); }

// What an fxBased window shows: a step window's copy of the cell's effects, otherwise the focused track's patch.
const TrackFx& FxWindow::fxShown() const noexcept {
    return step_ ? shown_ : m_.extras_.tracks[size_t(m_.cur_)].patch.fx;
}

// A setting of the focused track's effects: one undo step of the track (armed by the press, MainWindow::pressed),
// percussion tracks included (their sound goes through the effects of their track too).
void FxWindow::editTrack(const std::function<void(TrackFx&)>& fn) {
    if (m_.mode3()) return;  // greyed out in 3ch and 2x3ch
    const int t = m_.cur_;
    m_.host_.editExtras([t, &fn](plugin::NonParamState& s) { fn(s.tracks[size_t(t)].patch.fx); });
    m_.pullExtras();
    m_.pushCur();
}

// A step window: one new slot per click, typed value or drag, the moves of a drag changing the slot made by
// its first (SeqWindow::editStepFx); the window closes when the cell no longer holds its Insert (Send).
void FxWindow::editFx(const std::function<void(TrackFx&)>& fn) {
    if (!step_) return editTrack(fn);
    if (m_.mode3()) return;
    const bool fresh = stepFresh_ && m_.dragging_ != nullptr;
    if (!m_.seq_.editStepFx(cell_.pattern, cell_.track, cell_.step, !track_, !fresh, fn)) {
        close();
        return;
    }
    stepFresh_ = m_.dragging_ != nullptr;
}

// Reads into shown_ the effects the cell plays: the slot its FxSet (MasterSet) command points to, or, without one,
// the track's own effects (the MASTER FX parameters). False when the cell is out of range or lost its command.
bool FxWindow::pullStep() {
    using ymengine::SeqCmd;
    const ymseq::Project& p = m_.extras_.seq;
    if (cell_.pattern < 0 || cell_.pattern >= ymseq::kPatterns || cell_.track < 0 || cell_.track >= ymseq::kTracks ||
        cell_.step < 0 || cell_.step >= ymseq::kSteps || !p.used[size_t(cell_.pattern)])
        return false;
    const ymseq::Lane& l = p.patterns[size_t(cell_.pattern)].lane(cell_.track);
    if (!l.cmdAt(track_ ? SeqCmd::Insert : SeqCmd::Send, cell_.step)) return false;
    const size_t slot = size_t(ymengine::seqCmdParam(l.cmdAt(track_ ? SeqCmd::FxSet : SeqCmd::MasterSet, cell_.step)));
    if (track_) {
        shown_ = slot > 0 && slot <= p.stepFx.size() ? p.stepFx[slot - 1] : m_.extras_.tracks[size_t(cell_.track)].patch.fx;
    } else {
        shown_ = TrackFx{};
        shown_.fx = slot > 0 && slot <= p.stepMaster.size() ? p.stepMaster[slot - 1]
                                                            : plugin::toGlobal(m_.values_, ymengine::GlobalParams{}).fx;
    }
    return true;
}

// MASTER FX: the focused track's Send parameter; its step window: the value of the cell's Send command.
int FxWindow::sendValue() const {
    if (!step_) return m_.iv(m_.cur_, plugin::Track::Send);
    const ymseq::Lane& l = m_.extras_.seq.patterns[size_t(std::clamp(cell_.pattern, 0, ymseq::kPatterns - 1))].lane(
        std::clamp(cell_.track, 0, ymseq::kTracks - 1));
    return ymengine::seqCmdParam(l.cmdAt(ymengine::SeqCmd::Send, std::clamp(cell_.step, 0, ymseq::kSteps - 1)));
}

void FxWindow::openStep(int pattern, int track, int step) {
    const bool same = isOpen() && cell_.pattern == pattern;
    cell_ = {pattern, track, step};
    stepFresh_ = false;
    if (!pullStep()) return;
    if (!same) {
        okCancel_.end();  // Cancel goes back to the pattern as it was
        cancelCells_.clear();
    }
    okCancel_.begin(m_);
    // Cancel puts back every cell shown meanwhile, not only the last one (review 22/11/2026, R64).
    if (std::none_of(cancelCells_.begin(), cancelCells_.end(),
                     [&](const Cell& c) { return c.track == track && c.step == step; }))
        cancelCells_.push_back(cell_);
    open();
    refresh();
    m_.syncWindowButtons();
}

// MASTER FX reads the host parameter; the others the FxParams field (or the filter envelope's TrackFx field) × scale.
double FxWindow::rowValue(int row) const noexcept {
    const RowSpec& r = kRowSpecs[row];
    if (!fxBased()) return double(plugin::value(m_.values_, r.g));
    if (r.fx) return fxShown().fx.*r.fx * r.scale;
    return fxShown().*r.env * r.scale;
}

void FxWindow::setRow(int row, double v) {
    const RowSpec& r = kRowSpecs[row];
    v = snap(rangeOf(row), v);
    if (!fxBased()) {
        m_.set(r.g, float(v));
        return;
    }
    editFx([&r, v](TrackFx& t) {
        if (r.fx) t.fx.*r.fx = v / r.scale;
        else t.*r.env = v / r.scale;
    });
}

bool FxWindow::blockOn(int b) const noexcept {
    const BlockSpec& s = kBlockSpecs[b];
    if (b == kDelayBlock) return !fxBased() && m_.iv(s.on) != 0;  // MASTER FX only
    if (!fxBased()) return s.on != Global::Count && m_.iv(s.on) != 0;  // TRACK FX's own blocks: off
    if (!s.flag)
        return b == kDriveBlock ? fxShown().fx.driveType != ymengine::DriveType::Off
                                : fxShown().fx.filter != ymengine::FilterType::Off;
    return fxShown().fx.*s.flag;
}

// Which frames this kind of window has at all (frameShown adds Compact).
bool FxWindow::blockShown(int b) const noexcept {
    if (b >= kGateBlock) return track_;  // TRACK FX and its step windows
    return b != kDelayBlock || !fxBased();
}

std::vector<int> FxWindow::blockRows(int b) const {
    std::vector<int> rows;
    for (int r = kBlockSpecs[b].first; r < kBlockSpecs[b].first + kBlockSpecs[b].count; ++r) rows.push_back(r);
    if (b == 0) rows.push_back(kFilterMixRow);
    if (b == 3) rows.push_back(kTapeMixRow);
    return rows;
}

bool FxWindow::compact() const noexcept {
    return !step_ && m_.host_.prefOn(track_ ? "fxCompact" : "masterFxCompact", false);
}

// A frame of the columns: shown, and while Compact, only if its effect is on (the Echo too).
bool FxWindow::frameShown(int f) const noexcept {
    if (f == kSendFrame) return !track_;
    if (f == kEchoFrame) return echoShown() && (!compact() || echo().on);
    if (!blockShown(f)) return false;
    return !compact() || blockOn(f);
}

// The rows without a host parameter exist in TRACK FX only (the filter's envelope, the effects, the Mixes).
bool FxWindow::rowShown(int row) const noexcept {
    return blockShown(blockOf(row)) && (track_ || kRowSpecs[row].g != kNone);
}

// The chorus's Rate and Depth are set by its mode unless it is Free.
bool FxWindow::rowFixed(int row) const noexcept {
    if (row != kChorusRate && row != kChorusDepth) return false;
    const int mode = fxBased() ? int(fxShown().fx.chorusMode) : m_.iv(Global::FxChorusMode);
    return mode != int(ymengine::ChorusMode::Free);
}

std::string FxWindow::text(int row, double v) const {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.*f", kRowSpecs[row].decimals, v);
    std::string s = buf;
    if (s == "-0" || s == "-0.0") s = s.substr(1);
    return s + kRowSpecs[row].unit;
}

// ------------------------------------------------------------------------------------------- widgets

// Each kind of window opens a little lower and to the right of MASTER FX, so that they do not cover each other.
FxWindow::FxWindow(MainWindow& main, bool track, bool step)
    : m_(main), track_(track), step_(step), pre_(std::string(step ? "s" : "") + (track ? "t" : "")) {
    if (masterTop()) mastering_ = std::make_unique<MasteringPanel>(main);
    build();
    wire();
    const double off = (track ? 30 : 0) + (step ? 60 : 0);
    place({kX + off, kY + off, 200, 90});  // layout() sets the size
}

FxWindow::~FxWindow() = default;

// Creates every widget once; refresh() and layout() show, hide and place them for the current state.
void FxWindow::build() {
    setTitle(track_ ? "TRACK FX" : "MASTER FX");
    for (int b = 0; b < kBlocks; ++b) {
        // MASTER FX: its inserts and its send bus told apart in the legends.
        frames_[size_t(b)].setLegend(kLegends[size_t(b)]);
        if (!track_) frames_[size_t(b)].setHint(sendBlock(b) ? "(send bus)" : "(insert)");
        names_[size_t(b)].setText(b == 0 || b == kDriveBlock ? "Type" : kBlockSpecs[b].name);
        on_[size_t(b)].setText("Off");
        on_[size_t(b)].setTip(kBlockSpecs[b].tip);
        on_[size_t(b)].setId(pre_ + kBlockSpecs[b].id);
    }
    // The switches of the effects as GEM check boxes rather than On/Off buttons (Indus, 15/11/2026 15:20): the
    // blocks, Ping-pong and the places of CHAIN; the Filter and the Drive keep their type's pop-up.
    for (int b = 0; b < kBlocks; ++b)
        if (b != 0 && b != kDriveBlock) on_[size_t(b)].setCheckLook(true);
    ping_.setCheckLook(true);
    for (int i = 0; i < 2; ++i) {
        typeOn_[size_t(i)].setCheckLook(true);
        typeOn_[size_t(i)].setId(pre_ + (i == 0 ? "fxFilterOn" : "fxDriveOn"));
        typeOn_[size_t(i)].setTip(i == 0 ? "Filter on or off; its type below" : "Drive on or off; its type below");
    }
    on_[0].setPopup(true);  // the type of the filter, a GEM pop-up button
    on_[kDriveBlock].setPopup(true);  // that of the Drive
    for (int k = 0; k < kSyncs; ++k) {
        sync_[size_t(k)].setText("Off");
        sync_[size_t(k)].setCheckLook(true);
        sync_[size_t(k)].setTip(kSyncSpecs[k].tip);
        sync_[size_t(k)].setId(pre_ + kSyncSpecs[k].id);
        syncLab_[size_t(k)].bind(sync_[size_t(k)]);
        div_[size_t(k)].setPopup(true);
        div_[size_t(k)].setTip(kSyncSpecs[k].divTip);
        div_[size_t(k)].setId(pre_ + kSyncSpecs[k].divId);
    }
    ping_.setId(pre_ + "fxDelayPing");
    ping_.setTip("Ping-pong: the echoes go from one side to the other");
    tping_.setCheckLook(true);
    tping_.setId(pre_ + "fxTrackDelayPing");
    tping_.setTip(kTPingTip);
    key_.setPopup(true);
    key_.setId(pre_ + "fxSideChain");
    key_.setTip(kKeyTip);
    mode_.setPopup(true);
    mode_.setId(pre_ + "fxChorusMode");
    for (int r = 0; r < kRows; ++r) {
        const RowSpec& rs = kRowSpecs[r];
        Row& row = rows_[size_t(r)];
        row.label.setText(rs.label);
        const Range rg = rangeOf(r);
        if (rg.log) row.slider.setRange(0, kLogPositions, 1);
        else row.slider.setRange(rg.min, rg.max, rg.step > 0 ? rg.step : std::pow(10.0, -rs.decimals));
        row.slider.setTip(rs.tip);
        row.slider.setId(pre_ + rs.id);
        row.field.setMinChars(rs.chars);
        row.field.setUnit(rs.unit);
    }
    labGr_.setText("Reduction");
    gr_.setTip("Gain reduction of the compressor: the further left the bar or the needle goes, the more it lowers the "
               "level\nA click shows the other one, the bar or the needle (also Settings > Reduction meter)");
    // The frames first, under their rows.
    for (gemui::GroupBox& f : frames_) add(f);
    if (!track_) {  // the Send of the focused track
        add(sendFs_);
        send_.label.setText("Send");
        send_.slider.setRange(0, 100, 1);
        send_.slider.setTip(kSendTip);
        send_.slider.setId(pre_ + "fxSend");
        if (step_) sendFs_.setHint("(this step)");
        send_.field.setMinChars(5);
        send_.field.setUnit(" %");
        add(send_.label);
        add(send_.slider);
        add(send_.field);
    }
    for (int b = 0; b < kBlocks; ++b) {
        if (b == 0 || b == kDriveBlock) {
            add(labTypeOn_[b == 0 ? 0 : 1]);
            add(typeOn_[b == 0 ? 0 : 1]);
        }
        add(names_[size_t(b)]);
        add(on_[size_t(b)]);
        if (const int k = syncOfBlock(b); k >= 0) {
            add(syncLab_[size_t(k)]);
            add(sync_[size_t(k)]);
            add(div_[size_t(k)]);
        }
        if (b == 4) {
            add(labMode_);
            add(mode_);
        }
        if (b == kDelayBlock) {
            add(labPing_);
            add(ping_);
        }
        if (b == kTDelayBlock) {
            add(labTPing_);
            add(tping_);
            labTPing_.setVisible(blockShown(b));
            tping_.setVisible(blockShown(b));
        }
        if (b == 6 && track_) {  // the key of the Compressor
            add(labKey_);
            add(key_);
        }
        // The Delay: MASTER FX only, not for a step.
        // the blocks of TRACK FX only, not in MASTER FX.
        if (!blockShown(b)) {
            for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&frames_[size_t(b)], &names_[size_t(b)],
                                                                          &on_[size_t(b)]})
                w->setVisible(false);
            if (const int k = syncOfBlock(b); k >= 0) {
                sync_[size_t(k)].setVisible(false);
                syncLab_[size_t(k)].setVisible(false);
            }
            if (b == kDelayBlock) {
                labPing_.setVisible(false);
                ping_.setVisible(false);
            }
        }
        for (const int r : blockRows(b)) {
            Row& row = rows_[size_t(r)];
            add(row.label);
            add(row.slider);
            add(row.field);
            // The envelope of a track's filter: TRACK FX only.
            for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&row.label, &row.slider, &row.field})
                w->setVisible(rowShown(r));
        }
    }
    add(labGr_);
    add(gr_);
    add(grText_);
    if (echoShown()) {  // TRACK FX's Echo, the old Effects window's
        add(echoFs_);
        echoOn_.setId(pre_ + "fxEcho");
        echoOn_.setCheckLook(true);
        echoDiv_.setId(pre_ + "fxEchoDiv");
        echoTo_.setId(pre_ + "fxEchoTo");
        echoRep_.slider.setId(pre_ + "fxEchoRep");
        echoDrop_.slider.setId(pre_ + "fxEchoDrop");
        echoDiv_.setPopup(true);
        echoTo_.setPopup(true);
        echoDiv_.setTip("Time between two repeats: a division of the tempo");
        echoTo_.setTip(
            "Track that plays the repeats. In 3 ch, a channel only takes a repeat while it plays no note of its own");
        echoRep_.label.setText("Repeats");
        echoRep_.slider.setRange(1, ymengine::kEchoRepeatsMax, 1);
        echoRep_.slider.setTip("Number of repeats of each note");
        echoRep_.field.setMinChars(1);
        echoDrop_.label.setText("Drop");
        echoDrop_.slider.setRange(0, ymengine::kEchoDropMax, 1);
        echoDrop_.slider.setTip("Volume steps lost at each repeat (0: every repeat at the level of the note)");
        echoDrop_.field.setMinChars(2);
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
                 &labEcho_, &echoOn_, &labEchoDiv_, &echoDiv_, &labEchoTo_, &echoTo_, &echoRep_.label,
                 &echoRep_.slider, &echoRep_.field, &echoDrop_.label, &echoDrop_.slider, &echoDrop_.field})
            add(*w);
    }
    // The CHAIN frame: its places, then Bypass and Default; in MASTER FX, the send bus in it too.
    add(chainFs_);
    for (int k = 0; k < kPlaces; ++k) {
        const std::string n = std::to_string(k + 1);
        placeNum_[size_t(k)].setText(n);
        place_[size_t(k)].setPopup(true);
        place_[size_t(k)].setId(pre_ + "fxChain" + n);
        placeOn_[size_t(k)].setText("Off");
        placeOn_[size_t(k)].setCheckLook(true);
        placeOn_[size_t(k)].setId(pre_ + "fxChainOn" + n);
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&placeNum_[size_t(k)], &place_[size_t(k)],
                                                                      &placeOn_[size_t(k)]}) {
            add(*w);
            w->setVisible(k < places());
        }
        // the bypass and the solo of each effect, TRACK FX only.
        placeB_[size_t(k)].setText("B");
        placeS_[size_t(k)].setText("S");
        placeB_[size_t(k)].setId(pre_ + "fxChainB" + n);
        placeS_[size_t(k)].setId(pre_ + "fxChainS" + n);
        placeB_[size_t(k)].setTip(kPlaceBTip);
        placeS_[size_t(k)].setTip(kPlaceSTip);
        for (gemui::Button* b : {&placeB_[size_t(k)], &placeS_[size_t(k)]}) {
            add(*b);
            b->setVisible(track_ && k < places());
        }
    }
    bypass_.setId(pre_ + "fxBypass");
    bypass_.setCheckLook(true);
    labBypass_.bind(bypass_);
    default_.setId(pre_ + "fxChainDefault");
    add(labBypass_);
    add(bypass_);
    add(default_);
    // Presets (TRACK FX and its step windows), Compact, the In and Out levels and the note (TRACK FX).
    presets_.setPopup(true);
    presets_.setId(pre_ + "fxPresets");
    presets_.setTip(kPresetsTip);
    compact_.setCheckLook(true);
    compact_.setId(pre_ + "fxCompact");
    compact_.setTip(kCompactTip);
    labCompact_.setTip(kCompactTip);
    in_.setTip(kInTip);
    out_.setTip(kOutTip);
    labIn_.setTip(kInTip);
    labOut_.setTip(kOutTip);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&presets_}) {
        add(*w);
        w->setVisible(track_ || masterTop());
    }
    for (gemui::Widget* w :
         std::initializer_list<gemui::Widget*>{&labCompact_, &compact_, &labIn_, &in_, &labOut_, &out_, &chainNote_}) {
        add(*w);
        w->setVisible(!step_ && (track_ || w != &chainNote_));
    }
    // (MASTER FX): the pages Effects and Mastering, Mono and A/B in a bar at the top, with the In and Out levels,
    // Presets and Compact; the Mastering page.
    if (masterTop()) {
        static constexpr const char* kPageIds[2] = {"fxPageEffects", "fxPageMastering"};
        static constexpr const char* kPageTips[2] = {
            "The effects of Master FX and their chain",
            "The mastering stage: EQ, Multiband, Width, Limiter; the returns of the send buses, Send B and the analyser"};
        for (int k = 0; k < 2; ++k) {
            pageBtn_[size_t(k)].setId(kPageIds[k]);
            pageBtn_[size_t(k)].setTip(kPageTips[k]);
            add(pageBtn_[size_t(k)]);
        }
        // Mono and A/B are states that stay on: check boxes with their names at the left, as Compact (Indus,
        // 23/11/2026; the rule).
        mono_.setId("fxMono");
        mono_.setTip(kMonoTip);
        mono_.setCheckLook(true);
        ab_.setId("fxAB");
        ab_.setTip(kAbTip);
        ab_.setCheckLook(true);
        labMono_.setId("fxMonoLabel");
        labAb_.setId("fxABLabel");
        labMono_.bind(mono_);
        labAb_.bind(ab_);
        add(labMono_);
        add(mono_);
        add(labAb_);
        add(ab_);
        presets_.setTip(kMasterPresetsTip);
        in_.setTip(kMasterInTip);
        labIn_.setTip(kMasterInTip);
        out_.setTip(kMasterOutTip);
        labOut_.setTip(kMasterOutTip);
        mastering_->addTo(*this);
    } else {
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&pageBtn_[0], &pageBtn_[1], &labMono_, &mono_,
                                                                       &labAb_, &ab_}) {
            add(*w);
            w->setVisible(false);
        }
    }
}

// The page is a host preference, so it is the same in every editor instance and after a reopening.
int FxWindow::page() const noexcept {
    return masterTop() && m_.host_.prefOn("masterFxPage", false) ? 1 : 0;
}

void FxWindow::setPage(int page) {
    if (!masterTop() || page == this->page()) return;
    m_.host_.setPreference("masterFxPage", page == 1 ? "1" : "0");
    refresh();
}

void FxWindow::showChain(bool on) {
    chainFs_.setVisible(on);
    for (int k = 0; k < kPlaces; ++k) {
        const bool here = on && k < places();
        placeNum_[size_t(k)].setVisible(here);
        place_[size_t(k)].setVisible(here);
        placeOn_[size_t(k)].setVisible(here);
        // MASTER FX too (Indus, 20/11/2026); none for the Echo or the Delay.
        const bool block = here && chainOrder()[size_t(k)] < ymengine::kFxBlocks;
        placeB_[size_t(k)].setVisible(block);
        placeS_[size_t(k)].setVisible(block);
    }
    bypass_.setVisible(on);
    labBypass_.setVisible(on);
    default_.setVisible(on);
}

// ------------------------------------------------------------------------------------------- chain

// TRACK FX kPlaces, MASTER FX plugin::kFxChainPlaces; a step window one fewer (no Echo, no Delay).
int FxWindow::places() const noexcept {
    const int n = track_ ? kPlaces : plugin::kFxChainPlaces;  // MASTER FX keeps its nine
    return step_ ? n - 1 : n;
}

FxWindow::ChainOrder FxWindow::defaultChain() const noexcept {
    // Drive, Filter, Phaser, Flanger, Tape, Chorus, Reverb, Compressor, (TRACK FX: Gate, EQ, Bitcrusher, Delay,
    // Width,) then the Echo or the Delay.
    ChainOrder o{};
    o.fill(plugin::kFxChainNinth);
    const int blocks = track_ ? ymengine::kFxBlocks : ymengine::kFxBlocksMaster;
    std::copy(ymengine::kFxOrderDefault.begin(), ymengine::kFxOrderDefault.begin() + blocks, o.begin());
    return o;
}

// The effect at each place, read from the TrackFx order (fxBased) or from the host parameters of MASTER FX's chain.
FxWindow::ChainOrder FxWindow::chainOrder() const noexcept {
    ChainOrder o = defaultChain();
    if (fxBased()) {
        // TRACK FX and the step windows: the blocks of the order of the sound (or of the cell); in TRACK FX, the Echo
        // at its place. A step window has neither the Echo nor the Delay: its last entry stays unused.
        const ymengine::FxOrder blocks = ymengine::fxOrder(fxShown().fx.order);
        const size_t echo = step_ ? size_t(kPlaces - 1) : std::min<size_t>(fxShown().echoPlace, kPlaces - 1);
        size_t n = 0;
        for (size_t k = 0; k < o.size(); ++k) o[k] = k == echo ? plugin::kFxChainNinth : blocks[n++];
        return o;
    }
    // MASTER FX: its nine places, host parameters. An effect met twice (a project saved with the six places
    // of an earlier version) keeps its first place; the places left take the effects missing, in the default order.
    constexpr int kMaster = plugin::kFxChainPlaces;
    std::array<bool, kMaster> seen{};
    std::array<int, kMaster> pick{};
    for (int k = 0; k < kMaster; ++k) {
        const int c = std::clamp(m_.iv(Global(int(Global::FxChain1) + k)), 0, kMaster - 1);
        pick[size_t(k)] = seen[size_t(c)] ? -1 : c;
        seen[size_t(c)] = true;
    }
    size_t d = 0;
    for (int k = 0; k < kMaster; ++k) {
        if (pick[size_t(k)] < 0) {
            while (seen[plugin::kFxChainMasterDefault[d]]) ++d;
            pick[size_t(k)] = plugin::kFxChainMasterDefault[d];
            seen[size_t(pick[size_t(k)])] = true;
        }
        o[size_t(k)] = plugin::kFxChainMaster[size_t(pick[size_t(k)])];
    }
    return o;
}

// Writes a new order of the places: into the TrackFx edited, or into MASTER FX's chain parameters.
void FxWindow::setChain(const ChainOrder& order) {
    if (m_.mode3()) return;
    if (fxBased()) {
        // The blocks in their order; in TRACK FX, the place of the Echo. A MASTER FX step window keeps the
        // places of its Chorus and Reverb in the cell's order: they play on the send bus whatever their place.
        const bool echo = !step_;
        editFx([&order, echo](TrackFx& t) {
            ymengine::FxOrder blocks;
            blocks.fill(uint8_t(ymengine::kFxBlocks));
            size_t n = 0;
            for (size_t k = 0; k < order.size(); ++k) {
                if (order[k] == plugin::kFxChainNinth) {
                    if (echo) t.echoPlace = uint8_t(k);
                } else if (n < blocks.size()) {
                    blocks[n++] = order[k];
                }
            }
            t.fx.order = ymengine::fxOrder(blocks);
        });
        return;
    }
    for (int k = 0; k < plugin::kFxChainPlaces; ++k) {
        const auto at = std::find(plugin::kFxChainMaster.begin(), plugin::kFxChainMaster.end(), order[size_t(k)]);
        const int c = at == plugin::kFxChainMaster.end() ? k : int(at - plugin::kFxChainMaster.begin());
        const Global g = Global(int(Global::FxChain1) + k);
        if (m_.iv(g) != c) m_.set(g, float(c));
    }
}

int FxWindow::placeAt(gemui::Point p) const {
    for (int k = 0; k < places(); ++k) {
        const gemui::Button& b = place_[size_t(k)];
        if (b.visible() && b.enabled() && b.bounds().contains(p)) return k;
    }
    return -1;
}

// The place a drop would swap with, in reverse video (its button on).
void FxWindow::markDrop(int place) {
    if (place == dropPlace_) return;
    if (dropPlace_ >= 0) place_[size_t(dropPlace_)].setOn(false);
    dropPlace_ = place;
    if (place >= 0) place_[size_t(place)].setOn(true);
}

// The outline of the place dragged, dotted one pixel in two as GEM drags an object, at the pointer.
void FxWindow::paintOver(gemui::Painter& p) {
    gemui::FloatWindow::paintOver(p);
    if (mastering_ && mastering_->shown()) mastering_->paintOver(p);  // a stage dragged
    if (dragPlace_ < 0) return;
    const gemui::Rect b = place_[size_t(dragPlace_)].bounds();
    const gemui::Rect r{dragAt_.x - dragGrab_.x, dragAt_.y - dragGrab_.y, b.w, b.h};
    const gemui::Color ink = gemui::colors::kBlack;
    for (int x = r.x; x < r.right(); ++x)
        for (const int y : {r.y, r.y + 1, r.bottom() - 2, r.bottom() - 1})
            if ((x + y) % 2 == 0) p.pixel(x, y, ink);
    for (int y = r.y + 2; y < r.bottom() - 2; ++y)
        for (const int x : {r.x, r.x + 1, r.right() - 2, r.right() - 1})
            if ((x + y) % 2 == 0) p.pixel(x, y, ink);
}

std::string FxWindow::chainName(uint8_t e) const {
    if (e == plugin::kFxChainNinth && track_) return "Echo";
    return kBlockSpecs[windowBlock(e)].name;
}

bool FxWindow::chainOn(uint8_t e) const noexcept {
    if (e == plugin::kFxChainNinth && track_) return echo().on;
    return blockOn(windowBlock(e));
}

void FxWindow::switchChain(uint8_t e) {
    if (e == plugin::kFxChainNinth && track_) echoOn_.onClick();  // in every mode, as its frame
    else switchBlock(windowBlock(e));
}

// The pop-up of a place: every effect of the chain (picking one swaps it with this place's), then in TRACK FX the
// clipboard and presets of this place's effect.
void FxWindow::placeMenu(int place) {
    const ChainOrder now = chainOrder(), choices = defaultChain();
    std::vector<MenuItem> items;
    int cur = 0;
    for (int k = 0; k < places(); ++k) {
        const uint8_t e = choices[size_t(k)];
        if (e == now[size_t(place)]) cur = int(items.size());
        MenuItem it;
        it.label = chainName(e);
        it.pick = [this, place, e] {
            ChainOrder o = chainOrder();
            const auto end = o.begin() + places();
            const auto at = std::find(o.begin(), end, e);
            if (at == end || *at == o[size_t(place)]) return;
            std::swap(*at, o[size_t(place)]);
            setChain(o);
        };
        items.push_back(std::move(it));
    }
    // the effect of this place, its clipboard and presets (TRACK FX).
    const uint8_t e = now[size_t(place)];
    if (track_ && e < ymengine::kFxBlocks) {
        const std::string name = chainName(e);
        auto item = [](std::string label, std::function<void()> pick, bool off = false) {
            MenuItem it;
            it.label = std::move(label);
            it.pick = std::move(pick);
            it.disabled = off;
            return it;
        };
        items.push_back(MenuItem::separatorItem());
        items.push_back(item("Copy " + name, [this, e] { copyFx(e); }));
        items.push_back(item("Paste " + name, [this] { pasteFx(); },
                             plugin::fxPresetBlock(m_.host_.session().fxClip) != int(e)));
        items.push_back(item("Save " + name + " preset...", [this, e, name] {
            prompt("Name of the " + name + " preset:", [this, e](const std::string& n) { savePreset(e, n); });
        }));
        MenuItem del;
        del.label = "Delete preset";
        for (const auto& [n, block] : presets()) {
            if (block != int(e)) continue;
            MenuItem it = item(n, [this, n, block] { loadPreset(n, block); });
            it.raw = true;
            items.push_back(it);
            MenuItem d = item(n, [this, n, block] { deletePreset(n, block); });
            d.raw = true;
            del.sub.push_back(std::move(d));
        }
        if (!del.sub.empty()) items.push_back(std::move(del));
    }
    gemui::Button& btn = place_[size_t(place)];
    if (track_ && !step_) m_.trackPopup(btn, std::move(items), cur);
    else m_.popup(btn, std::move(items), cur);
}

// The first row of an effect's frame from its place: On/Off, or the Filter and the Drive Off and back to their type.
void FxWindow::switchBlock(int b) {
    if (m_.mode3()) return;
    if (b == 0 || b == kDriveBlock) {
        const bool filter = b == 0, on = blockOn(b);
        if (on) {
            if (filter) lastFilter_ = fxBased() ? fxShown().fx.filter : ymengine::FilterType(m_.iv(Global::FxFilter));
            else lastDrive_ = fxBased() ? fxShown().fx.driveType : ymengine::DriveType(m_.iv(Global::FxDist));
        }
        const int type = on ? 0 : filter ? int(lastFilter_) : int(lastDrive_);
        if (!fxBased()) m_.set(filter ? Global::FxFilter : Global::FxDist, float(type));
        else if (filter) editFx([type](TrackFx& t) { t.fx.filter = ymengine::FilterType(type); });
        else editFx([type](TrackFx& t) { t.fx.driveType = ymengine::DriveType(type); });
        return;
    }
    on_[size_t(b)].onClick();
}

// -------------------------------------------------------------------------------------------

void FxWindow::setBypass(int block, bool on) {
    if (m_.mode3() || block < 0 || block >= ymengine::kFxBlocks) return;
    const auto bit = uint16_t(1u << block);
    const auto apply = [bit, on](ymengine::FxParams& f) {
        f.bypassMask = on ? uint16_t(f.bypassMask | bit) : uint16_t(f.bypassMask & ~bit);
    };
    if (fxBased()) {
        editFx([&apply](TrackFx& t) { apply(t.fx); });
        return;
    }
    // MASTER FX: its effects are host parameters but their bypass is not; saved with the state.
    m_.host_.editExtras([&apply](plugin::NonParamState& s) { apply(s.global.fx); });
    m_.pullExtras();
    m_.refresh();
}

// The effects whose bypass and solo the places show: the focused track's, the cell's, or MASTER FX's.
const ymengine::FxParams& FxWindow::chainFx() const noexcept {
    if (step_) return shown_.fx;
    return track_ ? m_.extras_.tracks[size_t(m_.cur_)].patch.fx.fx : m_.extras_.global.fx;
}

// The solo: a setting of the moment, never saved, without an undo step of the track (a step window's goes with its
// slot like its other settings).
void FxWindow::setSolo(int block) {
    if (m_.mode3()) return;
    const auto solo = uint8_t(block >= 0 && block < ymengine::kFxBlocks ? block : ymengine::kFxNoSolo);
    if (step_) {
        editFx([solo](TrackFx& t) { t.fx.solo = solo; });
        return;
    }
    if (!track_) {  // MASTER FX
        m_.host_.editExtras([solo](plugin::NonParamState& s) { s.global.fx.solo = solo; });
        m_.pullExtras();
        m_.refresh();
        return;
    }
    const int t = m_.cur_;
    m_.host_.editExtras([t, solo](plugin::NonParamState& s) { s.tracks[size_t(t)].patch.fx.fx.solo = solo; });
    m_.pullExtras();
    m_.refresh();
}

std::string FxWindow::keyName() const {
    const int k = fxShown().fx.sideChain;
    if (k < 0 || k >= m_.voices()) return "Own";
    return m_.trackName(k);
}

// The Compressor's key (sidechain): its own sound or any other track (the track itself, or the cell's, left out).
void FxWindow::keyMenu() {
    const int self = step_ ? cell_.track : m_.cur_;
    std::vector<MenuItem> items;
    int cur = 0;
    for (int k = -1; k < m_.voices(); ++k) {
        if (k == self) continue;
        if (k == fxShown().fx.sideChain) cur = int(items.size());
        MenuItem it;
        it.label = k < 0 ? "Own" : m_.trackName(k);
        it.raw = k >= 0;
        it.pick = [this, k] { editFx([k](TrackFx& t) { t.fx.sideChain = int8_t(k); }); };
        items.push_back(std::move(it));
    }
    if (track_ && !step_) m_.trackPopup(key_, std::move(items), cur);
    else m_.popup(key_, std::move(items), cur);
}

// A one-line text prompt (a preset's name); `ok` gets the text typed when OK is pressed.
void FxWindow::prompt(const std::string& message, std::function<void(const std::string&)> ok) {
    gemui::Alert::Spec spec;
    spec.lines = {{message}};
    spec.promptButtons();
    spec.inputChars = 30;
    spec.inputMax = 40;
    gemui::Alert::open(m_.desk_, std::move(spec), [ok = std::move(ok)](int button, const std::string& t) {
        if (button == gemui::Alert::kPromptOk && !t.empty()) ok(t);
    });
}

namespace {
// The presets (preference "fxPresets"): a JSON array of objects, each the text of plugin::fxPresetText and its "name".
std::vector<plugin::json::Value> readPresets(const Host& host, bool master = false) {
    std::vector<plugin::json::Value> out;
    const std::optional<plugin::json::Value> v =
        plugin::json::parse(host.preference(master ? "masterFxPresets" : "fxPresets", "[]"));
    if (!v || !v->isArray()) return out;
    for (const plugin::json::Value& x : v->items())
        if (x.isObject() && x.find("name") && x.find("name")->isString()) out.push_back(x);
    return out;
}
void writePresets(Host& host, const std::vector<plugin::json::Value>& list, bool master = false) {
    plugin::json::Value a = plugin::json::Value::array();
    for (const plugin::json::Value& x : list) a.push(x);
    host.setPreference(master ? "masterFxPresets" : "fxPresets", plugin::json::dump(a));
}
}  // namespace

// Presets are host preferences ("fxPresets", "masterFxPresets"): a JSON array of objects, each a preset's text plus
// its "name"; shared by every project.
std::vector<std::pair<std::string, int>> FxWindow::presets() const {
    std::vector<std::pair<std::string, int>> out;
    if (!track_) {  // MASTER FX: the group of each
        for (const plugin::json::Value& x : readPresets(m_.host_, true))
            out.emplace_back(x.find("name")->string(), MasteringPanel::presetGroup(plugin::json::dump(x)));
        return out;
    }
    for (const plugin::json::Value& x : readPresets(m_.host_))
        out.emplace_back(x.find("name")->string(), plugin::fxPresetBlock(plugin::json::dump(x)));
    return out;
}

void FxWindow::copyFx(int block) {
    if (!track_) {
        masterClip_ = MasteringPanel::presetText(m_.values_, block);
        return;
    }
    m_.host_.session().fxClip = plugin::fxPresetText(fxShown(), block);
}

bool FxWindow::pasteFx() {
    if (!track_) return !masterClip_.empty() && mastering_ && mastering_->applyPreset(masterClip_);
    const std::string clip = m_.host_.session().fxClip;
    if (clip.empty() || m_.mode3() || !track_) return false;
    editFx([&clip](TrackFx& t) { plugin::applyFxPreset(clip, t); });
    return true;
}

// Saves under `name`, replacing a preset of the same name.
void FxWindow::savePreset(int block, const std::string& name) {
    std::optional<plugin::json::Value> x = plugin::json::parse(
        track_ ? plugin::fxPresetText(fxShown(), block) : MasteringPanel::presetText(m_.values_, block));
    if (!x) return;
    x->set("name", plugin::json::Value(name));
    std::vector<plugin::json::Value> list = readPresets(m_.host_, !track_);
    const int b = presetBlock(plugin::json::dump(*x));  // another effect's preset of that name stays (77)
    const auto same = std::find_if(list.begin(), list.end(),
                                   [&](const auto& v) { return v.find("name")->string() == name && presetBlock(plugin::json::dump(v)) == b; });
    if (same != list.end()) *same = *x;  // a name saved again: replaced in place
    else list.push_back(*x);
    writePresets(m_.host_, list, !track_);
}

// Applies the preset of that name: to MASTER FX through its MasteringPanel, to TRACK FX as one edit of the track.
int FxWindow::presetBlock(const std::string& text) const {
    return track_ ? plugin::fxPresetBlock(text) : MasteringPanel::presetGroup(text);
}

bool FxWindow::loadPreset(const std::string& name, int block) {
    for (plugin::json::Value x : readPresets(m_.host_, !track_)) {
        if (x.find("name")->string() != name || (block != kAnyBlock && presetBlock(plugin::json::dump(x)) != block)) continue;
        x.erase("name");
        const std::string text = plugin::json::dump(x);
        if (!track_) return mastering_ && mastering_->applyPreset(text);
        if (m_.mode3() || !track_) return false;
        editFx([&text](TrackFx& t) { plugin::applyFxPreset(text, t); });
        return true;
    }
    return false;
}

void FxWindow::deletePreset(const std::string& name, int block) {
    std::vector<plugin::json::Value> list = readPresets(m_.host_, !track_);
    bool done = false;  // the first of that name and block only
    std::erase_if(list, [&](const auto& v) {
        if (done || v.find("name")->string() != name || (block != kAnyBlock && presetBlock(plugin::json::dump(v)) != block)) return false;
        return done = true;
    });
    writePresets(m_.host_, list, !track_);
}

// The presets and the clipboard of the whole chain.
void FxWindow::presetsMenu() {
    std::vector<MenuItem> items;
    auto item = [](std::string label, std::function<void()> pick, bool off = false) {
        MenuItem it;
        it.label = std::move(label);
        it.pick = std::move(pick);
        it.disabled = off;
        return it;
    };
    if (!track_) {  // MASTER FX: the whole of it, and each effect in a submenu
        items.push_back(item("Copy Master FX", [this] { copyFx(-1); }));
        items.push_back(item("Paste Master FX", [this] { pasteFx(); }, masterClip_.empty()));
        items.push_back(MenuItem::separatorItem());
        items.push_back(item("Save Master FX preset...", [this] {
            prompt("Name of the Master FX preset:", [this](const std::string& n) { savePreset(-1, n); });
        }));
        MenuItem one;
        one.label = "Save effect preset";
        for (int g = 0; g < MasteringPanel::groups(); ++g) {
            const std::string name(MasteringPanel::groupName(g));
            one.sub.push_back(item(name, [this, g, name] {
                prompt("Name of the " + name + " preset:", [this, g](const std::string& n) { savePreset(g, n); });
            }));
        }
        items.push_back(std::move(one));
        MenuItem del;
        del.label = "Delete preset";
        const auto list = presets();
        bool first = true;
        for (const auto& [name, group] : list) {
            if (group == -2) continue;
            if (first) items.push_back(MenuItem::separatorItem());
            first = false;
            // An effect's preset shows its effect after its name.
            MenuItem it = item(group < 0 ? name : name + " (" + std::string(MasteringPanel::groupName(group)) + ")",
                               [this, n = name, group] { loadPreset(n, group); });
            it.raw = true;
            items.push_back(it);
            MenuItem d = item(name, [this, n = name, group] { deletePreset(n, group); });
            d.raw = true;
            del.sub.push_back(std::move(d));
        }
        if (del.sub.empty()) del.disabled = true;
        items.push_back(MenuItem::separatorItem());
        items.push_back(std::move(del));
        m_.popup(presets_, std::move(items), gemui::kNoMarks);
        return;
    }
    items.push_back(item("Copy chain", [this] { copyFx(-1); }));
    const std::string& clip = m_.host_.session().fxClip;
    items.push_back(item("Paste chain", [this] { pasteFx(); }, plugin::fxPresetBlock(clip) != -1));
    items.push_back(MenuItem::separatorItem());
    items.push_back(item("Save chain preset...", [this] {
        prompt("Name of the chain preset:", [this](const std::string& n) { savePreset(-1, n); });
    }));
    MenuItem del;
    del.label = "Delete preset";
    for (const auto& [name, block] : presets()) {
        if (block != -1) continue;
        MenuItem it = item(name, [this, n = name] { loadPreset(n, -1); });
        it.raw = true;
        items.push_back(it);
        MenuItem d = item(name, [this, n = name] { deletePreset(n, -1); });
        d.raw = true;
        del.sub.push_back(std::move(d));
    }
    if (del.sub.empty()) del.disabled = true;
    items.push_back(MenuItem::separatorItem());
    items.push_back(std::move(del));
    if (track_ && !step_) m_.trackPopup(presets_, std::move(items), gemui::kNoMarks);
    else m_.popup(presets_, std::move(items), gemui::kNoMarks);
}

// The type shown by the Filter's and the Drive's Type: theirs while on, the one their check box brings back while off.
int FxWindow::shownFilter() const noexcept {
    const int t = std::clamp(fxBased() ? int(fxShown().fx.filter) : m_.iv(Global::FxFilter), 0,
                             ymengine::kFilterTypes - 1);
    return t != 0 ? t : int(lastFilter_);
}

int FxWindow::shownDrive() const noexcept {
    const int t = std::clamp(fxBased() ? int(fxShown().fx.driveType) : m_.iv(Global::FxDist), 0,
                             ymengine::kDriveTypes - 1);
    return t != 0 ? t : int(lastDrive_);
}

bool FxWindow::bypassed() const noexcept {
    return fxBased() ? fxShown().fx.bypass : m_.iv(Global::FxBypass) != 0;
}

// The pop-up of the filter's type (the button of its frame's first row).
void FxWindow::filterMenu() {
    std::vector<MenuItem> items;
    // Without Off, the check box above switching it; a type picked while off is kept for the switch.
    for (int k = 1; k < ymengine::kFilterTypes; ++k) {
        MenuItem it;
        it.label = kFilters[size_t(k)];
        it.pick = [this, k] {
            if (!blockOn(0)) {
                lastFilter_ = ymengine::FilterType(k);
                m_.refresh();
            } else if (!fxBased()) m_.set(Global::FxFilter, float(k));
            else editFx([k](TrackFx& t) { t.fx.filter = ymengine::FilterType(k); });
        };
        items.push_back(std::move(it));
    }
    const int cur = shownFilter() - 1;
    if (track_ && !step_) m_.trackPopup(on_[0], std::move(items), cur);
    else m_.popup(on_[0], std::move(items), cur);
}

// The pop-up of the Drive's type.
void FxWindow::driveMenu() {
    std::vector<MenuItem> items;
    for (int k = 1; k < ymengine::kDriveTypes; ++k) {  // without Off
        MenuItem it;
        it.label = kDrives[size_t(k)];
        it.pick = [this, k] {
            if (!blockOn(kDriveBlock)) {
                lastDrive_ = ymengine::DriveType(k);
                m_.refresh();
            } else if (!fxBased()) m_.set(Global::FxDist, float(k));
            else editFx([k](TrackFx& t) { t.fx.driveType = ymengine::DriveType(k); });
        };
        items.push_back(std::move(it));
    }
    gemui::Button& btn = on_[kDriveBlock];
    const int cur = shownDrive() - 1;
    if (track_ && !step_) m_.trackPopup(btn, std::move(items), cur);
    else m_.popup(btn, std::move(items), cur);
}

// The pop-up of the chorus's mode.
void FxWindow::chorusMenu() {
    std::vector<MenuItem> items;
    for (int k = 0; k < ymengine::kChorusModes; ++k) {
        MenuItem it;
        it.label = kModes[size_t(k)];
        it.pick = [this, k] {
            if (!fxBased()) m_.set(Global::FxChorusMode, float(k));
            else editFx([k](TrackFx& t) { t.fx.chorusMode = ymengine::ChorusMode(k); });
        };
        items.push_back(std::move(it));
    }
    const int cur = fxBased() ? int(fxShown().fx.chorusMode) : m_.iv(Global::FxChorusMode);
    if (track_ && !step_) m_.trackPopup(mode_, std::move(items), cur);
    else m_.popup(mode_, std::move(items), cur);
}

bool FxWindow::syncOn(int s) const noexcept {
    const SyncSpec& k = kSyncSpecs[s];
    if (!k.flag) return !fxBased() && m_.iv(k.on) != 0;  // the Delay's: MASTER FX only
    if (fxBased()) return fxShown().fx.*k.flag;
    return k.on != Global::Count && m_.iv(k.on) != 0;  // the track's Delay: TRACK FX only
}

int FxWindow::syncDiv(int s) const noexcept {
    const SyncSpec& k = kSyncSpecs[s];
    const int d = fxBased() && k.division ? int(fxShown().fx.*k.division) : k.div == Global::Count ? 0 : m_.iv(k.div);
    return std::clamp(d, 0, k.count - 1);
}

bool FxWindow::syncUsable(int s) const noexcept {
    return !m_.mode3() && blockOn(kSyncSpecs[s].block) && !rowFixed(kSyncSpecs[s].rateRow);
}

// The pop-up of a Sync's tempo division (index into kLfoDivisionTicks or kDelayDivisionBeats).
void FxWindow::divMenu(int s) {
    const SyncSpec& k = kSyncSpecs[s];
    std::vector<MenuItem> items;
    for (int d = 0; d < k.count; ++d) {
        MenuItem it;
        it.label = k.names[d];
        it.pick = [this, &k, d] {
            if (!fxBased()) {
                if (k.div != Global::Count) m_.set(k.div, float(d));
            }
            else if (k.division) editFx([&k, d](TrackFx& t) { t.fx.*k.division = uint8_t(d); });
        };
        items.push_back(std::move(it));
    }
    gemui::Button& b = div_[size_t(s)];
    if (track_ && !step_) m_.trackPopup(b, std::move(items), syncDiv(s));
    else m_.popup(b, std::move(items), syncDiv(s));
}

// Connects every control. In MASTER FX a change is a host parameter (MainWindow::set, inside a gesture for sliders);
// elsewhere it goes through editFx (one undo step of the track, or a new slot of the cell).
void FxWindow::wire() {
    onClose = [this] { m_.syncWindowButtons(); };
    // OK and Cancel (Indus, 18/11/2026, point 9). MASTER FX puts back its parameters and the Send of the tracks
    // it showed; TRACK FX the effects, the echo and the Send of the tracks it showed; a cell's window, its pattern.
    okCancel_.build(*this, pre_ + "fx",
                    track_ || step_
                        ? "Cancel: put back the effects as they were when the window opened, then close it"
                        : "Cancel: put back the master effects as they were when the window opened, then close it",
                    {},  // OK: the snapshot forgotten, the window closed (its onClose syncs the window buttons)
                    [this] {
                        const OkCancel& oc = okCancel_;
                        const bool master = !track_ && !step_, cell = step_, insert = track_;
                        const int pattern = cell_.pattern;
                        std::vector<Cell> cells = cancelCells_;  // R64
                        if (std::none_of(cells.begin(), cells.end(), [this](const Cell& c) {
                                return c.pattern == cell_.pattern && c.track == cell_.track && c.step == cell_.step;
                            }))
                            cells.push_back(cell_);
                        cancelCells_.clear();
                        const EditorSession* ses = &m_.host_.session();
                        okCancel_.putBack(
                            m_, {[&oc, master, cell](int i) {
                                     if (cell) return false;
                                     if (master && masterFxParam(i)) return true;
                                     for (int t = 0; t < plugin::kTracks; ++t)
                                         if (oc.touched(t) && (i == plugin::paramIndex(t, plugin::Track::Send) ||
                                                               i == plugin::paramIndex(t, plugin::Track::SendB)))
                                             return true;
                                     return false;
                                 },
                                 [&oc, master, cell, pattern, insert, &cells, ses](plugin::NonParamState& now,
                                                                                   const plugin::NonParamState& before) {
                                     if (cell) {
                                         // Only the cells' own commands come back, their FxSet (MasterSet) and Insert
                                         // (Send): the notes recorded meanwhile in its pattern stay.
                                         using ymengine::SeqCmd;
                                         if (pattern < 0 || size_t(pattern) >= now.seq.patterns.size() ||
                                             size_t(pattern) >= before.seq.patterns.size())
                                             return;
                                         const SeqCmd setK = insert ? SeqCmd::FxSet : SeqCmd::MasterSet;
                                         const SeqCmd onK = insert ? SeqCmd::Insert : SeqCmd::Send;
                                         ymseq::Pattern& pat = now.seq.patterns[size_t(pattern)];
                                         for (const Cell& at : cells) {
                                             if (at.pattern != pattern || at.track < 0 || at.track >= ymseq::kTracks ||
                                                 at.step < 0 || at.step >= ymseq::kSteps)
                                                 continue;
                                             const ymseq::Lane& was =
                                                 before.seq.patterns[size_t(pattern)].lane(at.track);
                                             for (const SeqCmd k : {setK, onK}) {
                                                 const uint16_t c = was.cmdAt(k, at.step);
                                                 if (c == pat.lane(at.track).cmdAt(k, at.step)) continue;
                                                 if (c) pat.edit(at.track).setCmd(at.step, c);
                                                 else pat.edit(at.track).clearCmd(k, at.step);
                                             }
                                         }
                                         pat.compact();
                                         // The slots the window added for the cell, at the end, dropped while no cell
                                         // points to them (in the project, an undo step or a clipboard).
                                         std::bitset<256> used;
                                         const auto lane = [&](const ymseq::Lane& l) {
                                             for (int s = 0; s < ymseq::kSteps; ++s)
                                                 if (const uint16_t c = l.cmdAt(setK, s))
                                                     used.set(size_t(ymengine::seqCmdParam(c)));
                                         };
                                         const auto mark = [&](const ymseq::Pattern& p) {
                                             for (const auto& lp : p.lanes)
                                                 if (lp) lane(*lp);
                                         };
                                         for (const ymseq::Pattern& p : now.seq.patterns) mark(p);
                                         ses->undo.forEach([&](const UndoEntry& e) {
                                             mark(e.pattern);
                                             for (const ymseq::Pattern& p : e.patterns) mark(p);
                                             // The patterns a Cancel step keeps (review 22/11/2026, R14).
                                             if (e.cancel)
                                                 for (const auto& cp : e.cancel->patterns) mark(cp.second);
                                         });
                                         if (ses->patClip) mark(*ses->patClip);
                                         if (ses->blockClip) lane(ses->blockClip->data);
                                         if (ses->rowClip) lane(ses->rowClip->second);
                                         const auto drop = [&used](auto& slots, size_t kept) {
                                             while (slots.size() > kept && slots.size() < used.size() &&
                                                    !used[slots.size()])
                                                 slots.pop_back();
                                         };
                                         if (insert) drop(now.seq.stepFx, before.seq.stepFx.size());
                                         else drop(now.seq.stepMaster, before.seq.stepMaster.size());
                                         return;
                                     }
                                     if (master) {
                                         now.global.fx = before.global.fx;
                                         // The order of the mastering stages dragged (review 22/11/2026, R31).
                                         now.global.strip.order = before.global.strip.order;
                                         return;
                                     }
                                     for (int t = 0; t < plugin::kTracks; ++t)
                                         if (oc.touched(t)) {
                                             now.tracks[size_t(t)].patch.fx = before.tracks[size_t(t)].patch.fx;
                                             now.tracks[size_t(t)].patch.echo = before.tracks[size_t(t)].patch.echo;
                                         }
                                 }});
                        close();
                    });
    gr_.onClick = [this] {  // the bar or the needle, in every effects window
        m_.host_.setPreference("reductionMeter", gr_.needle() ? "bar" : "needle");
        m_.refresh();
    };
    on_[0].onClick = [this] {
        if (!m_.mode3()) filterMenu();
    };
    typeOn_[0].onClick = [this] { switchBlock(0); };
    typeOn_[1].onClick = [this] { switchBlock(kDriveBlock); };
    // The CHAIN frame.
    for (int k = 0; k < kPlaces; ++k) {
        place_[size_t(k)].onClick = [this, k] {  // not while its effect is off
            if (!m_.mode3() && k < places() && chainOn(chainOrder()[size_t(k)])) placeMenu(k);
        };
        placeOn_[size_t(k)].onClick = [this, k] {
            if (k < places()) switchChain(chainOrder()[size_t(k)]);
        };
        // dragged onto another place, the two effects swap (one change of the order, as the menu's).
        gemui::Button& b = place_[size_t(k)];
        b.onDragMove = [this, k](gemui::Point at) {
            if (m_.mode3() || k >= places()) return;
            if (dragPlace_ != k) {
                dragPlace_ = k;
                const gemui::Rect r = place_[size_t(k)].bounds();
                dragGrab_ = {std::clamp(at.x - r.x, 0, r.w), std::clamp(at.y - r.y, 0, r.h)};
            }
            dragAt_ = at;
            const int t = placeAt(at);
            markDrop(t == k ? -1 : t);
            repaint();
        };
        b.onDragDrop = [this, k](gemui::Point at) {
            if (dragPlace_ != k) return;
            const int t = placeAt(at);
            if (t < 0 || t == k || t >= places()) return;
            ChainOrder o = chainOrder();
            std::swap(o[size_t(k)], o[size_t(t)]);
            setChain(o);
        };
        b.onDragEnd = [this] {
            markDrop(-1);
            dragPlace_ = -1;
            repaint();
        };
    }
    bypass_.onClick = [this] {
        if (m_.mode3()) return;
        if (!fxBased()) m_.set(Global::FxBypass, bypassed() ? 0.0f : 1.0f);
        else editFx([](TrackFx& t) { t.fx.bypass = !t.fx.bypass; });
    };
    default_.onClick = [this] {
        const ChainOrder o = defaultChain();
        if (o != chainOrder()) setChain(o);
    };
    // the bypass and the solo of a place's effect, Presets, Compact, the track's Ping-pong and the key.
    for (int k = 0; k < kPlaces; ++k) {
        placeB_[size_t(k)].onClick = [this, k] {
            if (m_.mode3() || k >= places()) return;
            const uint8_t e = chainOrder()[size_t(k)];
            if (e >= ymengine::kFxBlocks) return;
            setBypass(e, !(chainFx().bypassMask >> e & 1u));
        };
        placeS_[size_t(k)].onClick = [this, k] {
            if (m_.mode3() || k >= places()) return;
            const uint8_t e = chainOrder()[size_t(k)];
            if (e >= ymengine::kFxBlocks) return;
            setSolo(chainFx().solo == e ? ymengine::kFxNoSolo : e);
        };
    }
    presets_.onClick = [this] {
        if ((track_ || masterTop()) && !m_.mode3()) presetsMenu();
    };
    compact_.onClick = [this] {
        m_.host_.setPreference(track_ ? "fxCompact" : "masterFxCompact", compact() ? "0" : "1");
        m_.refresh();
    };
    // the pages, Mono and A/B of MASTER FX.
    for (int k = 0; k < 2; ++k) pageBtn_[size_t(k)].onClick = [this, k] { setPage(k); };
    mono_.onClick = [this] { m_.set(Global::MasterMono, m_.iv(Global::MasterMono) != 0 ? 0.0f : 1.0f); };
    ab_.onClick = [this] {
        if (!m_.mode3()) m_.set(Global::FxCompare, m_.iv(Global::FxCompare) != 0 ? 0.0f : 1.0f);
    };
    tping_.onClick = [this] {
        if (!m_.mode3() && blockOn(kTDelayBlock)) editFx([](TrackFx& t) { t.fx.delayPing = !t.fx.delayPing; });
    };
    key_.onClick = [this] {
        if (key_.enabled()) keyMenu();
    };
    on_[kDriveBlock].onClick = [this] {
        if (!m_.mode3()) driveMenu();
    };
    for (int b = 1; b < kBlocks; ++b) {
        if (b == kDriveBlock) continue;  // its pop-up, above
        const BlockSpec& s = kBlockSpecs[b];
        on_[size_t(b)].onClick = [this, &s] {
            if (!fxBased()) {
                if (s.on != Global::Count) m_.set(s.on, m_.iv(s.on) != 0 ? 0.0f : 1.0f);
            }
            else if (s.flag) editFx([&s](TrackFx& t) { t.fx.*s.flag = !(t.fx.*s.flag); });
        };
    }
    // The mode of a chorus that is on (refresh() greys it out otherwise).
    mode_.onClick = [this] {
        if (mode_.enabled()) chorusMenu();
    };
    // Sync and its division, where the effect can set them.
    for (int k = 0; k < kSyncs; ++k) {
        const SyncSpec& sp = kSyncSpecs[k];
        sync_[size_t(k)].onClick = [this, k, &sp] {
            if (!syncUsable(k)) return;
            if (!fxBased()) {
                if (sp.on != Global::Count) m_.set(sp.on, syncOn(k) ? 0.0f : 1.0f);
            } else if (sp.flag) editFx([&sp](TrackFx& t) { t.fx.*sp.flag = !(t.fx.*sp.flag); });
        };
        div_[size_t(k)].onClick = [this, k] {
            if (syncUsable(k)) divMenu(k);
        };
    }
    for (int r = 0; r < kRows; ++r) {
        Row& row = rows_[size_t(r)];
        if (!fxBased()) {
            const Global g = kRowSpecs[r].g;
            if (g != kNone) m_.bindSlider(row.slider, [this, r](double pos) { setRow(r, rowOfPosition(r, pos)); });
        } else {
            // Like the LFO: every move applies, one undo step per gesture; refresh() leaves a held slider alone.
            row.slider.onGestureStart = [this, &row] {
                m_.dragging_ = &row.slider;
                stepFresh_ = false;  // a step window: the first move of the drag makes its slot
            };
            row.slider.onGestureEnd = [this] {
                m_.dragging_ = nullptr;
                refresh();
            };
            row.slider.onChange = [this, r](double pos) { setRow(r, rowOfPosition(r, pos)); };
        }
        // A typed value, refused where the slider is greyed out: 3ch and 2x3ch, its effect off, a chorus mode that
        // sets it.
        row.field.onCommit = [this, r](const std::string& t) {
            size_t used = 0;
            const double raw = gemui::readDecimal(t, &used);
            if (used == 0 || !std::isfinite(raw) || !rows_[size_t(r)].slider.enabled()) return false;
            setRow(r, raw);
            return true;
        };
    }
    if (!track_ && !step_) {
        // The focused track's Send: one undo step per drag or typed value, like the Mixer's.
        m_.bindSlider(send_.slider, [this](double v) {
            setSend(v, sendArmed_);
            sendArmed_ = false;
        });
        send_.slider.onGestureStart = [this, start = send_.slider.onGestureStart] {
            sendArmed_ = true;
            start();
        };
    } else if (!track_) {
        // That of the cell: one undo step of its pattern per drag.
        send_.slider.onGestureStart = [this] {
            m_.dragging_ = &send_.slider;
            sendArmed_ = true;
        };
        send_.slider.onGestureEnd = [this] {
            m_.dragging_ = nullptr;
            refresh();
        };
        send_.slider.onChange = [this](double v) {
            setSend(v, sendArmed_);
            sendArmed_ = false;
        };
    }
    // Ping-pong of the Delay, where the Delay is on.
    ping_.onClick = [this] {
        if (!m_.mode3() && blockOn(kDelayBlock))
            m_.set(Global::DelayPingPong, m_.iv(Global::DelayPingPong) != 0 ? 0.0f : 1.0f);
    };
    if (echoShown()) wireEcho();
    if (!track_) {
        send_.field.onCommit = [this](const std::string& t) {
            size_t used = 0;
            const double raw = gemui::readDecimal(t, &used);
            if (used == 0 || !std::isfinite(raw) || !send_.slider.enabled()) return false;
            const double v = std::clamp(std::round(raw), 0.0, 100.0);
            if (v != sendValue()) setSend(v, true);
            return true;
        };
    }
}

// ------------------------------------------------------------------------------------------- state

// MASTER FX's SEND frame: the focused track's Send parameter (with a mixer undo step when `undo`), or the cell's Send.
void FxWindow::setSend(double v, bool undo) {
    if (m_.mode3()) return;
    if (step_) {  // the Send of the cell
        if (!m_.seq_.setStepSend(cell_.pattern, cell_.track, cell_.step, int(std::lround(v)), undo)) close();
        return;
    }
    if (undo) {
        UndoEntry e;
        e.kind = UndoEntry::Kind::Mix;
        m_.host_.session().undo.push(m_.undoEntryLike(e));
    }
    m_.set(plugin::paramIndex(m_.cur_, plugin::Track::Send), float(v));
}

bool FxWindow::sendBlock(int b) const noexcept { return !track_ && (b == 4 || b == 5 || b == kDelayBlock); }

// ------------------------------------------------------------------------------------------- echo

bool FxWindow::buzzer3() const noexcept {
    return m_.mode3() && plugin::effectiveGenerator(m_.values_, m_.cur_) == ymengine::Generator::SyncBuzzer;
}
const ymengine::TrackEcho& FxWindow::echo() const noexcept { return m_.extras_.tracks[size_t(m_.cur_)].patch.echo; }

void FxWindow::editEcho(const std::function<void(ymengine::TrackEcho&)>& fn) {
    // In every voice mode, a percussion track too: the whole patch of the track, unlike editTrack.
    const int t = m_.cur_;
    m_.host_.editExtras([t, &fn](plugin::NonParamState& s) { fn(s.tracks[size_t(t)].patch.echo); });
    m_.pullExtras();
    m_.pushCur();  // the undo step prepared by the press in this window (MainWindow::pressed), once per gesture
}

std::string FxWindow::echoTarget(int target) const {
    if (target < 0 || target >= m_.voices()) return "Same track";
    return m_.trackName(target);
}

// TRACK FX's Echo: On/Off, Division and To pop-ups, Repeats and Drop sliders, all fields of the track's TrackEcho.
void FxWindow::wireEcho() {
    using ymengine::TrackEcho;
    echoOn_.onClick = [this] {
        if (!buzzer3()) editEcho([](TrackEcho& x) { x.on = !x.on; });
    };
    echoDiv_.onClick = [this] {
        if (!echoDiv_.enabled()) return;
        std::vector<MenuItem> items;
        for (int k = 0; k < ymengine::kDelayDivisions; ++k) {
            MenuItem it;
            it.label = kDelayDivNames[size_t(k)];
            it.pick = [this, k] { editEcho([k](TrackEcho& x) { x.division = uint8_t(k); }); };
            items.push_back(std::move(it));
        }
        m_.trackPopup(echoDiv_, std::move(items), std::min<int>(echo().division, ymengine::kDelayDivisions - 1));
    };
    // To: "Same track" (target -1), then each track of the mode; the checked item is therefore target + 1.
    echoTo_.onClick = [this] {
        if (!echoTo_.enabled()) return;
        std::vector<MenuItem> items;
        for (int t = -1; t < m_.voices(); ++t) {
            MenuItem it;
            it.label = echoTarget(t);
            it.pick = [this, t] { editEcho([t](TrackEcho& x) { x.target = int8_t(t); }); };
            items.push_back(std::move(it));
        }
        const int t = echo().target;
        m_.trackPopup(echoTo_, std::move(items), t >= 0 && t < m_.voices() ? t + 1 : 0);
    };
    // Repeats and Drop: every move applies, one undo step per gesture; refresh() leaves a held slider alone.
    for (gemui::Slider* sl : {&echoRep_.slider, &echoDrop_.slider}) {
        sl->onGestureStart = [this, sl] { m_.dragging_ = sl; };
        sl->onGestureEnd = [this] {
            m_.dragging_ = nullptr;
            refresh();
        };
    }
    auto setRepeats = [this](double v) {
        const auto n = uint8_t(std::clamp(int(std::lround(v)), 1, ymengine::kEchoRepeatsMax));
        if (n != echo().repeats) editEcho([n](TrackEcho& x) { x.repeats = n; });
    };
    auto setDrop = [this](double v) {
        const auto n = uint8_t(std::clamp(int(std::lround(v)), 0, ymengine::kEchoDropMax));
        if (n != echo().drop) editEcho([n](TrackEcho& x) { x.drop = n; });
    };
    echoRep_.slider.onChange = setRepeats;
    echoDrop_.slider.onChange = setDrop;
    auto commit = [](Row& row, std::function<void(double)> set) {
        return [&row, set = std::move(set)](const std::string& t) {
            size_t used = 0;
            const double raw = gemui::readDecimal(t, &used);
            if (used == 0 || !std::isfinite(raw) || !row.slider.enabled()) return false;
            set(raw);
            return true;
        };
    };
    echoRep_.field.onCommit = commit(echoRep_, setRepeats);
    echoDrop_.field.onCommit = commit(echoDrop_, setDrop);
}

void FxWindow::show() {
    okCancel_.begin(m_);
    open();
    refresh();
    m_.syncWindowButtons();
}

// Brings every control in line with what the window edits (parameters, the track's patch or the cell), greys out
// what cannot be used, then lays out (frames can fold away in Compact).
void FxWindow::refresh() {
    if (track_ && !step_) setTitle("TRACK FX - " + m_.trackName(m_.cur_));  // also while closed: right as soon as it opens
    if (!isOpen()) return;
    if (!step_) okCancel_.touch(m_.cur_);
    gr_.setNeedle(m_.host_.preference("reductionMeter", "bar") == "needle");
    if (step_) {  // the cell's: gone with its Insert (Send)
        if (!pullStep()) {
            close();
            return;
        }
        setTitle(std::string(track_ ? "TRACK FX - " : "MASTER FX - ") + m_.trackName(cell_.track) + " - step " +
                 std::to_string(cell_.step + 1));
    }
    // 3ch and 2x3ch play what a real ST plays: no effect there (Indus 03/11/2026 02:01). Everything greyed
    // out with the reason, the settings kept for 16 to 64 ch.
    const bool off = m_.mode3();
    const char* const kOffWhy = track_ ? kTrackOffWhy : kMasterOffWhy;
    for (int b = 0; b < kBlocks; ++b) {
        gemui::Button& btn = on_[size_t(b)];
        // The filter's type is a pop-up button: on a white ground whatever the type, as the other pop-up buttons
        // (Indus, 04/11/2026 01:37); the On/Off buttons of the other blocks are lit when on.
        btn.setOn(b != 0 && b != kDriveBlock && blockOn(b));
        if (b == 0) {
            const int type = shownFilter();  // the type the check box switches on while off
            btn.setText(kFilters[size_t(type)]);
            btn.setTip(off ? kOffWhy : kFilterTips[size_t(type)]);
        } else if (b == kDriveBlock) {  // a pop-up button like the filter's
            const int type = shownDrive();
            btn.setText(kDrives[size_t(type)]);
            btn.setTip(off ? kOffWhy : kDriveTips[size_t(type)]);
        } else {
            btn.setText(blockOn(b) ? "On" : "Off");
            btn.setTip(off      ? kOffWhy
                       : b == 4 && sendBlock(b) ? kSendChorusTip
                       : b == 5 && sendBlock(b) ? kSendReverbTip
                                                : kBlockSpecs[b].tip);
        }
        // The Filter's and the Drive's Type greyed while their check box is off (Indus, 23/11/2026 09:03, points 10
        // and 13).
        btn.setEnabled(!off && ((b != 0 && b != kDriveBlock) || blockOn(b)));
        names_[size_t(b)].setDim(off || ((b == 0 || b == kDriveBlock) && !blockOn(b)));
        if (b == 0 || b == kDriveBlock) {
            gemui::Button& on = typeOn_[b == 0 ? 0 : 1];
            on.setOn(blockOn(b));
            on.setEnabled(!off);
            if (off) on.setTip(kOffWhy);
            labTypeOn_[b == 0 ? 0 : 1].setDim(off);
        }
    }
    // The settings of an effect that is off: shown, greyed out, like those of Vibrato.
    const bool chorus = !off && blockOn(4);
    const int mode =
        std::clamp(fxBased() ? int(fxShown().fx.chorusMode) : m_.iv(Global::FxChorusMode), 0, ymengine::kChorusModes - 1);
    mode_.setText(kModes[size_t(mode)]);
    mode_.setTip(off ? kOffWhy : kModeTips[size_t(mode)]);
    mode_.setEnabled(chorus);
    labMode_.setDim(!chorus);
    // Sync: lit when on, greyed out with the Rate it replaces; while on, the division in place of the slider
    // and its value.
    for (int k = 0; k < kSyncs; ++k) {
        const bool on = syncOn(k), usable = syncUsable(k);
        const char* why = off ? kOffWhy : rowFixed(kSyncSpecs[k].rateRow) ? "Set by the chorus mode: Free to set it"
                                                                           : nullptr;
        sync_[size_t(k)].setOn(on);
        sync_[size_t(k)].setText(on ? "On" : "Off");
        sync_[size_t(k)].setEnabled(usable);
        sync_[size_t(k)].setTip(why ? why : kSyncSpecs[k].tip);
        syncLab_[size_t(k)].setDim(!usable);
        syncLab_[size_t(k)].setTip(sync_[size_t(k)].tip());
        div_[size_t(k)].setText(kSyncSpecs[k].names[syncDiv(k)]);
        div_[size_t(k)].setEnabled(usable);
        div_[size_t(k)].setTip(why ? why : kSyncSpecs[k].divTip);
        div_[size_t(k)].setVisible(on);
        Row& rate = rows_[size_t(kSyncSpecs[k].rateRow)];
        rate.slider.setVisible(!on);
        rate.field.setVisible(!on);
    }
    for (int r = 0; r < kRows; ++r) {
        if (!rowShown(r)) continue;  // the Delay's of a TRACK FX or a step window: nothing to read
        Row& row = rows_[size_t(r)];
        const bool fixed = rowFixed(r), live = !off && blockOn(blockOf(r)) && !fixed;
        const char* tip = kRowSpecs[r].tip;
        if (!track_ && std::string_view(kRowSpecs[r].id) == "fxChorusMix") tip = kSendChorusMixTip;
        if (!track_ && std::string_view(kRowSpecs[r].id) == "fxReverbMix") tip = kSendReverbMixTip;
        row.slider.setEnabled(live);
        row.slider.setTip(off ? kOffWhy : fixed ? "Set by the chorus mode: Free to set it" : tip);
        row.label.setDim(!live);
        row.field.setDim(!live);
        const double v = rowValue(r);
        if (m_.dragging_ != &row.slider) row.slider.setValue(rowPosition(r, v));
        if (!row.field.editing()) row.field.setText(text(r, v));
    }
    const bool comp = !off && blockOn(6);
    labGr_.setDim(!comp);
    grText_.setDim(!comp);
    // Ping-pong of the Delay: lit when on, greyed out with the Delay.
    const bool delay = !off && blockOn(kDelayBlock), pong = m_.iv(Global::DelayPingPong) != 0;
    ping_.setOn(pong);
    ping_.setText(pong ? "On" : "Off");
    ping_.setEnabled(delay);
    ping_.setTip(off ? kOffWhy : "Ping-pong: the echoes go from one side to the other");
    labPing_.setDim(!delay);
    if (track_) {  // the track's Ping-pong, the key of the Compressor
        const bool tdelay = !off && blockOn(kTDelayBlock), tpong = fxShown().fx.delayPing;
        tping_.setOn(tpong);
        tping_.setText(tpong ? "On" : "Off");
        tping_.setEnabled(tdelay);
        tping_.setTip(off ? kOffWhy : kTPingTip);
        labTPing_.setDim(!tdelay);
        const bool keyed = !off && blockOn(6);
        key_.setText(keyName());
        key_.setEnabled(keyed);
        key_.setTip(off ? kOffWhy : kKeyTip);
        labKey_.setDim(!keyed);
    }
    if (echoShown()) {
        // The Echo: in every voice mode, but a Sync Buzzer in 3 channels has none; its
        // settings greyed out while it is off, like those of the effects.
        const ymengine::TrackEcho& x = echo();
        const bool ok = !buzzer3(), live = ok && x.on;
        echoOn_.setOn(x.on);
        echoOn_.setText(x.on ? "On" : "Off");
        echoOn_.setEnabled(ok);
        echoOn_.setTip(ok ? kEchoTip : kEchoBuzzTip);
        labEcho_.setDim(!ok);
        echoDiv_.setText(kDelayDivNames[size_t(std::min<int>(x.division, ymengine::kDelayDivisions - 1))]);
        echoTo_.setText(echoTarget(x.target));
        for (gemui::Button* b : {&echoDiv_, &echoTo_}) b->setEnabled(live);
        for (gemui::Label* l : {&labEchoDiv_, &labEchoTo_}) l->setDim(!live);
        const std::pair<Row*, int> rows[] = {{&echoRep_, x.repeats}, {&echoDrop_, x.drop}};
        for (const auto& [row, v] : rows) {
            row->slider.setEnabled(live);
            row->label.setDim(!live);
            row->field.setDim(!live);
            if (m_.dragging_ != &row->slider) row->slider.setValue(v);
            if (!row->field.editing()) row->field.setText(std::to_string(v));
        }
        if (!ok) {
            for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&echoDiv_, &echoTo_, &echoRep_.slider,
                                                                          &echoDrop_.slider})
                w->setTip(kEchoBuzzTip);
        } else {
            echoDiv_.setTip("Time between two repeats: a division of the tempo");
            echoTo_.setTip("Track that plays the repeats. In 3 ch, a channel only takes a repeat while it plays no "
                           "note of its own");
            echoRep_.slider.setTip("Number of repeats of each note");
            echoDrop_.slider.setTip("Volume steps lost at each repeat (0: every repeat at the level of the note)");
        }
    }
    // The CHAIN frame: each place the name of its effect and that effect's On/Off, lit when on; the tip of
    // an effect whose place changes nothing says so.
    const ChainOrder order = chainOrder();
    for (int k = 0; k < places(); ++k) {
        const uint8_t e = order[size_t(k)];
        const bool on = chainOn(e);
        const bool echoPlace = track_ && e == plugin::kFxChainNinth;
        const bool sendPlace = !track_ && (e == plugin::kFxChainNinth || e == uint8_t(ymengine::FxBlock::Chorus) ||
                                           e == uint8_t(ymengine::FxBlock::Reverb));
        place_[size_t(k)].setText(chainName(e));
        place_[size_t(k)].setEnabled(!off);
        // An effect switched off: its menu greyed and closed, its place still dragged (Indus, 22/11/2026 15:08).
        place_[size_t(k)].setLookOff(!off && !on);
        place_[size_t(k)].setTip(off   ? kOffWhy
                                 : !on ? kPlaceOffTip
                                 : echoPlace ? kEchoPlaceTip
                                 : sendPlace ? kSendPlaceTip
                                             : kPlaceTip);
        placeOn_[size_t(k)].setText(on ? "On" : "Off");
        placeOn_[size_t(k)].setOn(on);
        // The Echo's On/Off works in every mode, as its frame, but for a Sync Buzzer in 3 channels.
        const bool live = !off || (echoPlace && !buzzer3());
        placeOn_[size_t(k)].setEnabled(live);
        placeOn_[size_t(k)].setTip(live ? kPlaceOnTip : kOffWhy);
        placeNum_[size_t(k)].setDim(off);
        {  // the bypass and the solo of the effect (not the Echo, nor MASTER FX's Delay)
            const bool block = e < ymengine::kFxBlocks;
            const ymengine::FxParams& f = chainFx();
            placeB_[size_t(k)].setVisible(block);
            placeS_[size_t(k)].setVisible(block);
            placeB_[size_t(k)].setOn(block && (f.bypassMask >> e & 1u) != 0);
            placeS_[size_t(k)].setOn(block && f.solo == e);
            for (gemui::Button* b : {&placeB_[size_t(k)], &placeS_[size_t(k)]}) {
                b->setEnabled(!off && on);  // greyed with the effect off
                b->setTip(off   ? kOffWhy
                          : !on ? kPlaceOffTip
                          : b == &placeB_[size_t(k)] ? kPlaceBTip
                                                     : kPlaceSTip);
            }
        }
    }
    if (track_) {
        presets_.setEnabled(!off);
        presets_.setTip(off ? kOffWhy : kPresetsTip);
        compact_.setOn(compact());
        compact_.setText("Compact");
    }
    if (track_ && !step_) {
        // The chain's note: the effects on, those bypassed, the solo; an FX cell playing its own effects.
        const ymengine::FxParams& f = fxShown().fx;
        int on = 0, by = 0;
        for (int b = 0; b < ymengine::kFxBlocks; ++b) {
            if (!ymengine::fxBlockOn(f, ymengine::FxBlock(b))) continue;
            ++on;
            by += (f.bypassMask >> b & 1u) ? 1 : 0;
        }
        std::string note = "Effects on: " + std::to_string(on);
        if (by > 0) note += ", bypassed: " + std::to_string(by);
        if (f.solo < ymengine::kFxBlocks) note += ", solo: " + chainName(f.solo);
        if (cellNow_) note += " - an FX cell plays now";
        chainNote_.setText(note);
        chainNote_.setTip(cellNow_ ? "An FX cell of the Piano Roll plays its own effects on this track now, in place "
                                     "of these"
                                   : "The effects of the chain: on, bypassed one by one, the solo");
        chainNote_.setDim(off);
    }
    bypass_.setOn(bypassed());
    bypass_.setText(bypassed() ? "On" : "Off");
    bypass_.setEnabled(!off);
    bypass_.setTip(off ? kOffWhy : track_ ? kBypassTip : kMasterBypassTip);
    labBypass_.setDim(off);
    labBypass_.setTip(bypass_.tip());
    default_.setEnabled(!off);
    default_.setTip(off ? kOffWhy : step_ ? kDefaultTip : track_ ? kEchoDefaultTip : kMasterDefaultTip);
    if (masterTop()) {
        const int pg = page();
        for (int k = 0; k < 2; ++k) pageBtn_[size_t(k)].setOn(k == pg);
        mono_.setOn(m_.iv(Global::MasterMono) != 0);
        ab_.setOn(m_.iv(Global::FxCompare) != 0);
        ab_.setEnabled(!off);
        ab_.setTip(off ? kOffWhy : kAbTip);
        labMono_.follow();
        labAb_.follow();
        presets_.setEnabled(!off);
        presets_.setTip(off ? kOffWhy : kMasterPresetsTip);
        compact_.setOn(compact());
        if (mastering_->shown() != (pg == 1)) mastering_->setShown(pg == 1);
        mastering_->refresh();
    }
    if (!track_) {  // the focused track's Send
        if (m_.dragging_ != &send_.slider) send_.slider.setValue(sendValue());
        if (!send_.field.editing())
            send_.field.setText(std::to_string(int(std::lround(send_.slider.value()))) + " %");
        send_.slider.setEnabled(!off);
        send_.slider.setTip(off ? kOffWhy : kSendTip);
        send_.label.setDim(off);
        send_.field.setDim(off);
    }
    layout();
}

// MASTER FX's In/Out bars, and the Mastering page's meters while it is shown.
void FxWindow::refreshMaster(const plugin::EngineStatus& t) {
    if (!masterTop() || !isOpen()) return;
    const bool off = m_.mode3();
    in_.push(off ? 0.0 : t.masterIn);
    out_.push(off ? 0.0 : t.masterOut);
    if (page() == 1) mastering_->refreshStatus(t);
}

void FxWindow::refreshLevels(double in, double out, bool cell) {
    if (!track_ || step_ || !isOpen()) return;
    const bool off = m_.mode3();
    in_.push(off ? 0.0 : in);
    out_.push(off ? 0.0 : out);
    if (cell != cellNow_) {
        cellNow_ = cell;
        refresh();
    }
}

// The compressor's meter and its value in dB; 0 while the compressor (block 6) is off or in 3-channel modes.
void FxWindow::refreshMeter(double reductionDb) {
    if (!isOpen()) return;
    gr_.push(blockOn(6) && !m_.mode3() ? reductionDb : 0.0);
    char buf[24];
    // The decimal point whatever the locale.
    std::snprintf(buf, sizeof buf, "%s", gemui::formatDecimal("%.1f dB", -gr_.level()).c_str());
    std::string s = buf;
    if (s == "-0.0 dB") s = "0.0 dB";
    if (s != grText_.text()) grText_.setText(s);
}

// ------------------------------------------------------------------------------------------- layout

// Three columns of frames like those of the main window and of Settings: in each frame its rows, the first one
// switching the effect on (the Filter: its type); every frame as wide, the labels, sliders and values lined up from one
// frame to the next; the columns end together.
// The widgets of frame f (a block, kSendFrame or kEchoFrame) shown as their settings want them, or all hidden
// (Compact folds the frames of the effects that are off).
void FxWindow::showFrame(int f, bool on) {
    std::vector<gemui::Widget*> ws;
    if (f == kSendFrame) {
        if (track_) return;
        ws = {&sendFs_, &send_.label, &send_.slider, &send_.field};
    } else if (f == kEchoFrame) {
        if (!echoShown()) return;
        ws = {&echoFs_,       &labEcho_,       &echoOn_,         &labEchoDiv_,     &echoDiv_,
              &labEchoTo_,    &echoTo_,        &echoRep_.label,  &echoRep_.slider, &echoRep_.field,
              &echoDrop_.label, &echoDrop_.slider, &echoDrop_.field};
    } else {
        if (!blockShown(f)) return;  // hidden since build
        ws = {&frames_[size_t(f)], &names_[size_t(f)], &on_[size_t(f)]};
        if (f == 0 || f == kDriveBlock) {
            ws.push_back(&labTypeOn_[f == 0 ? 0 : 1]);
            ws.push_back(&typeOn_[f == 0 ? 0 : 1]);
        }
        if (f == 4) ws.insert(ws.end(), {&labMode_, &mode_});
        if (f == kDelayBlock) ws.insert(ws.end(), {&labPing_, &ping_});
        if (f == kTDelayBlock) ws.insert(ws.end(), {&labTPing_, &tping_});
        if (f == 6) {
            ws.insert(ws.end(), {&labGr_, &gr_, &grText_});
            if (track_) ws.insert(ws.end(), {&labKey_, &key_});
        }
        const int k = syncOfBlock(f);
        if (k >= 0) ws.insert(ws.end(), {&syncLab_[size_t(k)], &sync_[size_t(k)]});
        for (const int r : blockRows(f)) {
            if (!rowShown(r)) continue;
            Row& row = rows_[size_t(r)];
            const bool rate = k >= 0 && kSyncSpecs[k].rateRow == r && syncOn(k);
            row.label.setVisible(on);
            row.slider.setVisible(on && !rate);
            row.field.setVisible(on && !rate);
        }
        if (k >= 0) div_[size_t(k)].setVisible(on && syncOn(k));
    }
    for (gemui::Widget* w : ws) w->setVisible(on);
}

// Measures the widest label, button and value to size the frames equally, stacks the frames of each column, makes
// the columns end together, puts the CHAIN frame under them (and MASTER FX's bar above), then resizes the window.
void FxWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x0 = ox + 14;
    double y0 = oy + 32 + kPad;  // below the frame (6) and the title bar (26)
    // MASTER FX: a bar at the top, the pages at the left, the In and Out levels, then Mono, A/B, Presets and
    // Compact at the right; its least width, its height.
    const double barH = double(pageBtn_[0].naturalHeight());
    constexpr double kBarLevelW = 90;
    double barW = 0;
    if (masterTop()) {
        barW = pageBtn_[0].naturalWidth() + kSyncGap + pageBtn_[1].naturalWidth() + kPlaceGap;
        barW += labIn_.naturalWidth() + kSyncGap + kBarLevelW + kGap + labOut_.naturalWidth() + kSyncGap + kBarLevelW;
        barW += kPlaceGap + labMono_.naturalWidth() + kSyncGap + mono_.naturalWidth() + kPlaceGap +
                labAb_.naturalWidth() + kSyncGap + ab_.naturalWidth() + kPlaceGap + presets_.naturalWidth() +
                kPlaceGap + labCompact_.naturalWidth() + kSyncGap + compact_.naturalWidth();
        y0 += barH + kFrameGap;
    }
    auto topBar = [&](double width) {
        if (!masterTop()) return;
        const double y = y0 - barH - kFrameGap;
        double x = x0;
        for (gemui::Button& b : pageBtn_) {
            b.setBox({x, y, b.naturalWidth(), barH});
            x += b.naturalWidth() + kSyncGap;
        }
        x += kPlaceGap - kSyncGap;
        for (auto [lab, bar] : {std::pair<gemui::Label*, LevelBar*>{&labIn_, &in_}, {&labOut_, &out_}}) {
            const double lw = lab->naturalWidth();
            lab->setBox({x, y + (barH - 16) / 2, lw, 16});
            x += lw + kSyncGap;
            bar->setBox({x, y + (barH - 12) / 2, kBarLevelW, 12});
            x += kBarLevelW + kGap;
        }
        double r = x0 + width;
        const double cw = compact_.naturalWidth(), lw = labCompact_.naturalWidth();
        compact_.setBox({r - cw, y, cw, barH});
        labCompact_.setBox({r - cw - kSyncGap - lw, y + (barH - 16) / 2, lw, 16});
        r -= cw + kSyncGap + lw + kPlaceGap;
        r -= presets_.naturalWidth();
        presets_.setBox({r, y, presets_.naturalWidth(), barH});
        r -= kPlaceGap;
        for (auto [b, lab] : {std::pair<gemui::Button*, SwitchLabel*>{&ab_, &labAb_}, {&mono_, &labMono_}}) {
            const double bw = b->naturalWidth(), lw = lab->naturalWidth();
            b->setBox({r - bw, y, bw, barH});
            lab->setBox({r - bw - kSyncGap - lw, y + (barH - 16) / 2, lw, 16});
            r -= bw + kSyncGap + lw + kPlaceGap;
        }
    };
    if (masterTop() && page() == 1) {  // the Mastering page: the effects and the chain folded away
        for (int f = 0; f <= kEchoFrame; ++f) showFrame(f, false);
        showChain(false);
        const auto [contentW, h] = mastering_->layout(x0, y0, barW, compact());
        topBar(contentW);
        const double by = okCancel_.layout(x0, x0 + contentW, y0 + h + kPad, 24);  // OK and Cancel
        const double w = contentW + 2 * kPad + 12, hh = by + kPad + 6 - oy;
        if (std::abs(hh - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, hh});
        repaint();
        return;
    }
    if (masterTop()) showChain(true);
    double labW = std::max(labMode_.naturalWidth(), labGr_.naturalWidth()), valW = grText_.naturalWidth(), btnW = 0;
    for (const gemui::Label& l : names_) labW = std::max(labW, l.naturalWidth());
    for (const gemui::Label& l : labTypeOn_) labW = std::max(labW, l.naturalWidth());
    for (int r = 0; r < kRows; ++r) {
        if (!rowShown(r)) continue;
        labW = std::max(labW, rows_[size_t(r)].label.naturalWidth());
        valW = std::max(valW, rows_[size_t(r)].field.naturalWidth());
    }
    if (!track_) {
        labW = std::max({labW, send_.label.naturalWidth(), labPing_.naturalWidth()});
        valW = std::max(valW, send_.field.naturalWidth());
        btnW = std::max(btnW, ping_.naturalWidth());
    } else {
        labW = std::max({labW, labTPing_.naturalWidth(), labKey_.naturalWidth()});
        btnW = std::max({btnW, tping_.naturalWidth(), key_.naturalWidth()});
    }
    if (echoShown()) {
        for (const gemui::Label* l : {&labEcho_, &labEchoDiv_, &labEchoTo_, &echoRep_.label, &echoDrop_.label})
            labW = std::max(labW, l->naturalWidth());
        valW = std::max({valW, echoRep_.field.naturalWidth(), echoDrop_.field.naturalWidth()});
        for (const gemui::Button* b : {&echoOn_, &echoDiv_, &echoTo_}) btnW = std::max(btnW, b->naturalWidth());
    }
    for (const gemui::Button& b : on_) btnW = std::max(btnW, b.naturalWidth());
    btnW = std::max(btnW, mode_.naturalWidth());
    for (int k = 0; k < kSyncs; ++k) {  // On/Off then Sync; the division
        if (!blockShown(kSyncSpecs[k].block)) continue;
        btnW = std::max(btnW, on_[size_t(kSyncSpecs[k].block)].naturalWidth() + kSyncLabGap +
                                  syncLab_[size_t(k)].naturalWidth() + kSyncGap + sync_[size_t(k)].naturalWidth());
        btnW = std::max(btnW, div_[size_t(k)].naturalWidth());
    }
    double frameW = kFrameInset + std::max(labW + kGap + kSliderW + kGap + valW, labW + kGap + btnW) + kFrameInset;
    for (const gemui::GroupBox& f : frames_) frameW = std::max(frameW, f.legendWidth() + 2 * kFrameInset);
    // The CHAIN frame: four places to a row (number, effect, On/Off), five with nine places, Bypass
    // and Default at the right; the columns as wide as it needs. TRACK FX: five to a row, B and S after
    // On/Off, Presets and Compact under Default, then the In and Out levels and the note.
    const int perRow = track_ || places() > 8 ? 5 : 4;
    double numW = 0, popW = 0, onW = 0;
    for (int k = 0; k < places(); ++k) numW = std::max(numW, placeNum_[size_t(k)].naturalWidth());
    for (const BlockSpec& b : kBlockSpecs) popW = std::max(popW, place_[0].widthFor(b.name));
    popW = std::max(popW, place_[0].widthFor("Echo"));
    for (const char* t : {"On", "Off"}) onW = std::max(onW, placeOn_[0].widthFor(t));
    double endW = std::max(labBypass_.naturalWidth() + kSyncGap + bypass_.naturalWidth(), default_.naturalWidth());
    if (track_) endW = std::max({endW, presets_.naturalWidth(), compact_.naturalWidth()});
    const double bsW = std::max(placeB_[0].naturalWidth(), placeS_[0].naturalWidth());
    const double placeW = numW + kSyncGap + popW + kSyncGap + onW + 2 * (2 + bsW);
    const double chainW = 2 * kFrameInset + perRow * (placeW + kPlaceGap) + endW;
    // The columns: in Compact, those of the effects on only, an empty column left out.
    std::vector<std::vector<int>> columns;
    for (const std::vector<int>& c : track_ ? (step_ ? kStepTrackColumns : kTrackColumns)
                                            : (step_ ? kStepMasterColumns : kMasterColumns)) {
        std::vector<int> kept;
        for (const int f : c)
            if (frameShown(f)) kept.push_back(f);
        if (!kept.empty()) columns.push_back(std::move(kept));
    }
    const size_t ncol = std::max<size_t>(columns.size(), 1);
    frameW = std::max(frameW, (std::max(chainW, chainFs_.legendWidth() + 2 * kFrameInset) - double(ncol - 1) * kColGap) /
                                  double(ncol));
    if (!track_) frameW = std::max(frameW, sendFs_.legendWidth() + 2 * kFrameInset);
    frameW = std::max(frameW, (barW - double(ncol - 1) * kColGap) / double(ncol));
    if (echoShown()) frameW = std::max(frameW, echoFs_.legendWidth() + 2 * kFrameInset);
    frameW = std::ceil(frameW);  // whole pixels: every frame as wide wherever its column falls
    const double rowW = frameW - 2 * kFrameInset;

    // A row of a label and a button at its natural width.
    auto buttonRow = [&](double x, double y, gemui::Widget& label, gemui::Button& btn) {
        std::vector<FlexItem> items = {{&label, labW, 16}, {&btn, btn.naturalWidth(), double(btn.naturalHeight())}};
        return flexRow(x, y, rowW, items);
    };
    // A row of a label, a slider that takes the width left and a value of a fixed width.
    auto sliderRow = [&](double x, double y, gemui::Widget& label, gemui::Widget& middle, gemui::Widget& value,
                         double w, double h = 16) {
        FlexItem slider{&middle, 0, h};
        slider.grow = 1;
        std::vector<FlexItem> items = {{&label, labW, 16}, slider, {nullptr, valW, 16}};
        const double rowH = flexRow(x, y, rowW, items);
        value.setBox({items[2].box.x, items[2].box.y, w, 16});
        return rowH;
    };
    // The rows of a frame from y; returns the y below the last one.
    auto rowsOf = [&](int f, double x, double y) {
        if (f == kSendFrame) return y + sliderRow(x, y, send_.label, send_.slider, send_.field,
                                                  send_.field.naturalWidth()) + kRowMargin;
        if (f == kEchoFrame) {
            y += buttonRow(x, y, labEcho_, echoOn_) + kRowMargin;
            y += buttonRow(x, y, labEchoDiv_, echoDiv_) + kRowMargin;
            y += buttonRow(x, y, labEchoTo_, echoTo_) + kRowMargin;
            for (Row* row : {&echoRep_, &echoDrop_})
                y += sliderRow(x, y, row->label, row->slider, row->field, row->field.naturalWidth()) + kRowMargin;
            return y;
        }
        if (f == 0 || f == kDriveBlock)  // the check box above Type
            y += buttonRow(x, y, labTypeOn_[f == 0 ? 0 : 1], typeOn_[f == 0 ? 0 : 1]) + kRowMargin;
        if (const int k = syncOfBlock(f); k >= 0) {  // On/Off then Sync
            gemui::Button &on = on_[size_t(f)], &sync = sync_[size_t(k)];
            SwitchLabel& sl = syncLab_[size_t(k)];
            std::vector<FlexItem> items = {{&names_[size_t(f)], labW, 16},
                                           {&on, on.naturalWidth(), double(on.naturalHeight())},
                                           {&sl, sl.naturalWidth(), 16, kSyncLabGap - kSyncGap},
                                           {&sync, sync.naturalWidth(), double(sync.naturalHeight())}};
            y += flexRow(x, y, rowW, items, kSyncGap) + kRowMargin;
        } else {
            y += buttonRow(x, y, names_[size_t(f)], on_[size_t(f)]) + kRowMargin;
        }
        if (f == 4) y += buttonRow(x, y, labMode_, mode_) + kRowMargin;  // the mode of the chorus first
        if (f == kDelayBlock) y += buttonRow(x, y, labPing_, ping_) + kRowMargin;  // Ping-pong first
        if (f == kTDelayBlock) y += buttonRow(x, y, labTPing_, tping_) + kRowMargin;
        for (const int r : blockRows(f)) {
            if (!rowShown(r)) continue;
            Row& row = rows_[size_t(r)];
            if (const int k = syncOfRow(r); k >= 0 && syncOn(k)) {  // the division in place of Rate
                y += buttonRow(x, y, row.label, div_[size_t(k)]) + kRowMargin;
                continue;
            }
            y += sliderRow(x, y, row.label, row.slider, row.field, row.field.naturalWidth()) + kRowMargin;
        }
        if (f == 6 && track_) y += buttonRow(x, y, labKey_, key_) + kRowMargin;
        if (f == 6) {  // the needle meter taller, its label and value level with its middle
            y += sliderRow(x, y, labGr_, gr_, grText_, grText_.naturalWidth(),
                           gr_.needle() ? ReductionMeter::kNeedleH : 16) + kRowMargin;
            gr_.place(gr_.box());  // the needle as wide in every column
        }
        return y;
    };
    auto frameOf = [&](int f) -> gemui::GroupBox& {
        return f == kSendFrame ? sendFs_ : f == kEchoFrame ? echoFs_ : frames_[size_t(f)];
    };

    // The widgets of each frame shown or folded away (Compact).
    for (int f = 0; f <= kEchoFrame; ++f) showFrame(f, frameShown(f));
    double bottom = y0;
    std::vector<int> lasts;
    for (size_t c = 0; c < columns.size(); ++c) {
        const double x = x0 + double(c) * (frameW + kColGap);
        double y = y0;
        for (const int f : columns[c]) {
            const double top = y;
            const double h = rowsOf(f, x + kFrameInset, top + kTop) - kRowMargin + kBottom - top;
            frameOf(f).setBox({x, top, frameW, h});
            y = top + h + kFrameGap;
        }
        bottom = std::max(bottom, y - kFrameGap);
        lasts.push_back(columns[c].back());  // never empty: an empty column is left out
    }
    // The columns end together: the last frame of the shorter ones grows down to the tallest one's bottom.
    for (const int f : lasts) {
        const gemui::Box b = frameOf(f).box();
        frameOf(f).setBox({b.x, b.y, b.w, bottom - b.y});
    }

    const double contentW = double(ncol) * frameW + double(ncol - 1) * kColGap;
    // The CHAIN frame under the columns, as wide as they are.
    {
        const double top = bottom + kFrameGap, h = double(place_[0].naturalHeight());
        const int rows = (places() + perRow - 1) / perRow;
        for (int r = 0; r < rows; ++r) {
            const double y = top + kTop + r * (h + kRowMargin);
            double x = x0 + kFrameInset;
            for (int k = r * perRow; k < std::min(places(), (r + 1) * perRow); ++k) {
                placeNum_[size_t(k)].setBox({x, y + (h - 16) / 2, numW, 16});
                x += numW + kSyncGap;
                place_[size_t(k)].setBox({x, y, popW, h});
                x += popW + kSyncGap;
                placeOn_[size_t(k)].setBox({x, y, onW, h});
                x += onW;
                {  // MASTER FX too
                    placeB_[size_t(k)].setBox({x + 2, y, bsW, h});
                    placeS_[size_t(k)].setBox({x + 4 + bsW, y, bsW, h});
                    x += 2 * (2 + bsW);
                }
                x += kPlaceGap;
            }
        }
        std::vector<gemui::Button*> ends = {&bypass_, &default_};
        if (track_) ends.push_back(&presets_);
        if (track_ && !step_) ends.push_back(&compact_);
        for (size_t r = 0; r < ends.size(); ++r)
            ends[r]->setBox({x0 + contentW - kFrameInset - endW, top + kTop + double(r) * (h + kRowMargin), endW, h});
        // A check box at the right of its row of the end column, its name before it: Compact, Bypass,
        // as tall as its row or as its own box.
        const auto endSwitch = [&](gemui::Button& box, gemui::Label& name, double boxH) {
            const gemui::Rect c = box.bounds();
            const double bw = box.naturalWidth(), lw = name.naturalWidth();
            box.setBox({x0 + contentW - kFrameInset - bw, double(c.y) + std::round((h - boxH) / 2), bw, boxH});
            name.setBox({x0 + contentW - kFrameInset - bw - kSyncGap - lw, double(c.y) + (h - 16) / 2, lw, 16});
        };
        endSwitch(bypass_, labBypass_, double(bypass_.naturalHeight()));
        if (track_ && !step_) endSwitch(compact_, labCompact_, h);
        const int lines = std::max(rows, int(ends.size()));
        double chainH = kTop + lines * (h + kRowMargin) - kRowMargin + kBottom;
        if (track_ && !step_) {  // the In and Out levels, then the note
            const double y = top + kTop + lines * (h + kRowMargin);
            double x = x0 + kFrameInset;
            for (auto [lab, bar] : {std::pair<gemui::Label*, LevelBar*>{&labIn_, &in_}, {&labOut_, &out_}}) {
                const double lw = lab->naturalWidth();
                lab->setBox({x, y, lw, 16});
                x += lw + kSyncGap;
                bar->setBox({x, y + 2, 120, 12});
                x += 120 + kPlaceGap;
            }
            chainNote_.setBox({x, y, std::max(0.0, x0 + contentW - kFrameInset - x), 16});
            chainH += 16 + kRowMargin;
        }
        chainFs_.setBox({x0, top, contentW, chainH});
        bottom = top + chainH;
    }
    topBar(contentW);
    bottom = okCancel_.layout(x0, x0 + contentW, bottom + kPad, 24);  // OK and Cancel

    // Window: content, padding of 8, border and margin of .gwin (6 on each side).
    const double w = contentW + 2 * kPad + 12;
    const double h = bottom + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    // No repaint of the whole window here: what moved or changed repaints itself (setBox, setText...).
}

// Only ids that start with this window's prefix (pre_) are its own; the rest of the id is looked up without it.
std::optional<Rect> FxWindow::rectOf(std::string_view id) const {
    if (!isOpen() || !id.starts_with(pre_)) return std::nullopt;
    id.remove_prefix(pre_.size());
    if (id == "fxWin") return bounds();
    auto shown = [](const gemui::Widget& w) { return w.visible() ? std::optional<Rect>(w.bounds()) : std::nullopt; };
    for (int b = 0; b < kBlocks; ++b) {
        if (id == kBlockSpecs[b].id) return shown(on_[size_t(b)]);
        if (id == std::string(kBlockSpecs[b].id) + "Box") return shown(frames_[size_t(b)]);
    }
    if (id == "fxChorusMode") return shown(mode_);
    if (id == "fxChainBox") return shown(chainFs_);
    if (id == "fxBypass") return shown(bypass_);
    if (id == "fxChainDefault") return shown(default_);
    for (int k = 0; k < places(); ++k) {
        if (id == "fxChain" + std::to_string(k + 1)) return shown(place_[size_t(k)]);
        if (id == "fxChainOn" + std::to_string(k + 1)) return shown(placeOn_[size_t(k)]);
        if (id == "fxChainB" + std::to_string(k + 1)) return shown(placeB_[size_t(k)]);
        if (id == "fxChainS" + std::to_string(k + 1)) return shown(placeS_[size_t(k)]);
    }
    if (track_) {
        const std::pair<std::string_view, const gemui::Widget*> more[] = {
            {"fxPresets", &presets_}, {"fxCompact", &compact_},         {"fxIn", &in_},
            {"fxOut", &out_},         {"fxChainNote", &chainNote_},     {"fxTrackDelayPing", &tping_},
            {"fxSideChain", &key_}};
        for (const auto& [name, w] : more)
            if (id == name) return shown(*w);
    }
    for (int k = 0; k < kSyncs; ++k) {
        if (id == kSyncSpecs[k].id) return shown(sync_[size_t(k)]);
        if (id == kSyncSpecs[k].divId) return shown(div_[size_t(k)]);
    }
    if (id == "fxCancel") return shown(okCancel_.cancelButton());
    if (id == "fxOk") return shown(okCancel_.okButton());
    if (id == "fxGr") return shown(gr_);
    if (id == "fxGrLabel") return shown(labGr_);
    if (id == "fxGrValue") return shown(grText_);
    if (!track_ && id == "fxDelayPing") return shown(ping_);
    if (echoShown()) {
        const std::pair<std::string_view, const gemui::Widget*> echo[] = {
            {"fxEcho", &echoOn_},          {"fxEchoBox", &echoFs_},          {"fxEchoDiv", &echoDiv_},
            {"fxEchoTo", &echoTo_},        {"fxEchoRep", &echoRep_.slider},  {"fxEchoRepv", &echoRep_.field},
            {"fxEchoDrop", &echoDrop_.slider}, {"fxEchoDropv", &echoDrop_.field}};
        for (const auto& [name, w] : echo)
            if (id == name) return shown(*w);
    }
    if (!track_ && id == "fxSend") return shown(send_.slider);
    if (!track_ && id == "fxSendv") return shown(send_.field);
    if (!track_ && id == "fxSendBox") return shown(sendFs_);
    for (int r = 0; r < kRows; ++r) {
        if (id == kRowSpecs[r].id) return shown(rows_[size_t(r)].slider);
        if (id == std::string(kRowSpecs[r].id) + "v") return shown(rows_[size_t(r)].field);
    }
    if (masterTop()) {
        const std::pair<std::string_view, const gemui::Widget*> more[] = {
            {"fxPresets", &presets_}, {"fxCompact", &compact_},       {"fxIn", &in_},     {"fxOut", &out_},
            {"fxMono", &mono_},       {"fxAB", &ab_},                 {"fxPageEffects", &pageBtn_[0]},
            {"fxPageMastering", &pageBtn_[1]}};
        for (const auto& [name, w] : more)
            if (id == name) return shown(*w);
        return mastering_->rectOf(id);
    }
    return std::nullopt;
}

const gemui::Slider* FxWindow::slider(std::string_view id) const noexcept {
    if (!track_ && id == "fxSend") return &send_.slider;
    if (echoShown() && id == "fxEchoRep") return &echoRep_.slider;
    if (echoShown() && id == "fxEchoDrop") return &echoDrop_.slider;
    for (int r = 0; r < kRows; ++r)
        if (id == kRowSpecs[r].id) return &rows_[size_t(r)].slider;
    return mastering_ ? mastering_->slider(id) : nullptr;
}

const gemui::ValueField* FxWindow::field(std::string_view id) const noexcept {
    if (!track_ && id == "fxSendv") return &send_.field;
    if (echoShown() && id == "fxEchoRepv") return &echoRep_.field;
    if (echoShown() && id == "fxEchoDropv") return &echoDrop_.field;
    for (int r = 0; r < kRows; ++r)
        if (id == std::string(kRowSpecs[r].id) + "v") return &rows_[size_t(r)].field;
    return mastering_ ? mastering_->field(id) : nullptr;
}

const gemui::Button* FxWindow::button(std::string_view id) const noexcept {
    for (int b = 0; b < kBlocks; ++b)
        if (id == kBlockSpecs[b].id) return &on_[size_t(b)];
    if (id == "fxFilterOn") return &typeOn_[0];
    if (id == "fxDriveOn") return &typeOn_[1];
    if (id == "fxChorusMode") return &mode_;
    if (id == "fxBypass") return &bypass_;
    if (id == "fxChainDefault") return &default_;
    for (int k = 0; k < places(); ++k) {
        if (id == "fxChain" + std::to_string(k + 1)) return &place_[size_t(k)];
        if (id == "fxChainOn" + std::to_string(k + 1)) return &placeOn_[size_t(k)];
        if (id == "fxChainB" + std::to_string(k + 1)) return &placeB_[size_t(k)];
        if (id == "fxChainS" + std::to_string(k + 1)) return &placeS_[size_t(k)];
    }
    if (track_ && id == "fxPresets") return &presets_;
    if (track_ && id == "fxCompact") return &compact_;
    if (track_ && id == "fxTrackDelayPing") return &tping_;
    if (track_ && id == "fxSideChain") return &key_;
    for (int k = 0; k < kSyncs; ++k) {
        if (id == kSyncSpecs[k].id) return &sync_[size_t(k)];
        if (id == kSyncSpecs[k].divId) return &div_[size_t(k)];
    }
    if (!track_ && id == "fxDelayPing") return &ping_;
    if (echoShown() && id == "fxEcho") return &echoOn_;
    if (echoShown() && id == "fxEchoDiv") return &echoDiv_;
    if (echoShown() && id == "fxEchoTo") return &echoTo_;
    if (masterTop()) {
        if (id == "fxPresets") return &presets_;
        if (id == "fxCompact") return &compact_;
        if (id == "fxMono") return &mono_;
        if (id == "fxAB") return &ab_;
        if (id == "fxPageEffects") return &pageBtn_[0];
        if (id == "fxPageMastering") return &pageBtn_[1];
        return mastering_->button(id);
    }
    return nullptr;
}

const gemui::GroupBox* FxWindow::frame(std::string_view id) const noexcept {
    if (!track_ && id == "fxSend") return &sendFs_;
    if (echoShown() && id == "fxEcho") return &echoFs_;
    if (id == "fxChain") return &chainFs_;
    for (int b = 0; b < kBlocks; ++b)
        if (id == kBlockSpecs[b].id) return &frames_[size_t(b)];
    return nullptr;
}

}  // namespace stym::pluginui
