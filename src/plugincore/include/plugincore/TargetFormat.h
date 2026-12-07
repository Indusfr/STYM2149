// STYM2149 — plugincore: the target format of a project, the tracker it is written for (Indus, 10/11/2026)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A project can be written for one tracker, maxYMiser, TTrak, YM-Tracker or Arkos Tracker (Options > Target format),
// so that its Song exports to it without surprise. The rules below are those of the four exports (MaxYmExport.h,
// TTrakExport.h, YmtExport.h, ArkosExport.h), no others:
// - maxYMiser: Authentic 3ch; an STE plays its bass and treble (microwire) but not its DMA tracks; the ST's 2 MHz
//   clock; MFP timer; replay rate up to 255 Hz; Digidrums played once (no loop).
// - TTrak: Authentic 3ch, an Atari ST at 2 MHz, MFP timer, replay at 50, 100, 150 or 200 Hz, Digidrums played once,
//   no STE bass and treble.
// - YM-Tracker: Authentic 3ch or Multi-PSG 2, Atari ST machines at 2 MHz, replay up to 100 Hz, A4 at 440 Hz, no swing,
//   no FM Voice and no Chipdrum, Digidrums played once; its export writes the steps of the sequencer, so that the rows
//   CND, RTG and SRC, the chord notes, twelve commands (Pxx, Bxx, Nxx, Oxx, Fxx, Lxx, Gxx, Kxx, Qxx, Zxx, bxx, txx),
//   the LFO, the Echo, Detune and Analog, YM Pad, Hard sync, Link, the fine tune of a tuned buzzer and the rows NP,
//   MIX, GEN, FIX, ENV, EPR and TMR of the Modulation tables (and its noise steps) have no place in it.
// - Arkos Tracker: Authentic 3ch and Multi-PSG 2 to 16 (not 16 to 64 ch, which it plays four tracks at a time as
//   Authentic 3ch); Atari ST machines, every clock (its periods brought to 2 MHz); no FM Voice and no Sync Buzzer.
// A setting the target cannot export is greyed out in the interface with the reason (targetWhy...); one already in
// place stays and is listed (targetIssues) until it is changed, or set back by removeTargetIssues, which never
// changes the Voices mode. Counts the exports cut (instruments, samples, positions, rows) are not rules: the export
// itself, run without a file (checkTargetExport), says what it would not play as heard.
#pragma once
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "ymengine/Params.h"
#include "ymengine/Sequence.h"
#include "ymseq/Pattern.h"

namespace stym::plugin {

enum class TargetFormat : uint8_t { None, MaxYm, TTrak, YmTracker, Arkos };  // None: no target, every setting allowed
inline constexpr int kTargetFormats = 5;

// Everything here runs on the message thread (menus, alerts) or the export worker (checkTargetExport), and allocates.
// The target of a project (NonParamState::target), None for a value out of range.
TargetFormat targetOf(const NonParamState& s) noexcept;
// Its name, as the Target format menu lists it ("None", "maxYMiser", "TTrak", "YM-Tracker", "Arkos Tracker"), and the
// tag of the menu bar's indicator ("MYM", "TTRK", "YMT", "AKS"; "" for None).
std::string_view targetName(TargetFormat t) noexcept;
std::string_view targetTag(TargetFormat t) noexcept;

// What a target cannot export beyond the settings of the parameters: the features of a track's or an instrument's
// sound (YM-Tracker) and the loop of a Digidrum sample.
enum class TargetFeature : uint8_t {
    Lfo, Echo, Detune, YmPad, HardSync, Link, BuzzerFine, TableRows, TableNoise, DigidrumLoop, Count
};
inline constexpr int kTargetFeatures = int(TargetFeature::Count);
std::string_view targetFeatureName(TargetFeature f) noexcept;  // "LFO", "Echo", "Detune and Analog"...

// Why `t` cannot export a setting, the reason a greyed-out entry shows; "" when it can.
std::string targetWhyMode(TargetFormat t, ymengine::VoiceMode mode);
std::string targetWhySte(TargetFormat t);       // Computer STE
std::string targetWhyDma(TargetFormat t);       // notes on the DMA tracks of an STE (maxYMiser keeps the STE)
std::string targetWhySteTone(TargetFormat t);   // STE Bass and Treble, bxx and txx
std::string targetWhyClock(TargetFormat t, int clockChoice);  // a ChipClock choice played (clockPlayed)
std::string targetWhyTimerFree(TargetFormat t);
std::string targetWhyVbl(TargetFormat t, double hz);
std::string targetWhyA4(TargetFormat t, double hz);
std::string targetWhySwing(TargetFormat t);
std::string targetWhyGenerator(TargetFormat t, ymengine::Generator g);
std::string targetWhyCommand(TargetFormat t, ymengine::SeqCmd k);
std::string targetWhyRow(TargetFormat t, ymseq::Row r);  // CND, RTG, SRC (Row::Mix)
std::string targetWhyFeature(TargetFormat t, TargetFeature f);

// The settings in place that `t` cannot export, one line each (the alert of the indicator); empty for None.
std::vector<std::string> targetIssues(const ParamValues& v, const NonParamState& s, TargetFormat t);
// Those settings set back to what `t` exports (Remove in the alert of a change of target): the Computer to ST, the
// clock to the Atari ST's, the timer to MFP, the replay rate to the nearest allowed, A4 to 440 Hz, the swing to 50 %,
// the generator to Chip Voice, the commands, rows and chord notes emptied, the features off, the notes of the DMA
// tracks emptied. The Voices mode is never changed (it moves tracks): it stays in the list.
void removeTargetIssues(ParamValues& v, NonParamState& s, TargetFormat t);

// The export of `t` run without writing a file: its refusal, or what it would not play as heard; nullopt if `cancel`
// becomes true (or for None).
struct TargetCheck {
    std::string error;  // refusal of the export (empty: it accepts)
    std::vector<std::string> remarks;  // what it would not play as heard
};
// Runs the whole export in memory (an offline render): call it from a worker thread, never the audio thread.
std::optional<TargetCheck> checkTargetExport(const ParamValues& v, const NonParamState& s, TargetFormat t,
                                             const std::atomic<bool>* cancel = nullptr);

}  // namespace stym::plugin
