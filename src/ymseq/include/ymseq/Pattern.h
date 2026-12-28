// STYM2149 — ymseq: sequencer patterns (tracks, rows per step, chord voices)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The prototype's schema (LANEKEYS, POLYKEYS, snapPattern): a pattern has a length (1 to 256 steps) and one track
// (lane) per channel, each with its rows of 256 steps:
//   pat   note relative (0-12) to the track's octave, or percussion row (0-7); -1 = nothing
//   oct   octave of the note: 0 = the track's octave (seqOct), -1 = octave 0, 1-9 = octave; percussion: OCT -3..+3
//   tie   tie (HLD); slide (SLD); afl (ARP); vol 0-15 (default 15); mix (SRC) 0-3; slt (SLT) 0-8;
//   cut; fx (GEN) 0-5 (5: FM Voice); gat (GAT) 0-100 %; pnr (PAN) 0 or v·10+101 (v from -10 to +10);
//   rtg (RTG) 0-3; cnd (CND) 0-7; slc (CRV) 0-12; ton (TON) -12..+12
//   ins (INS) 0 = the track's sound, 1-4096 = project instrument (1-32 then, 4096)
//   cmd (CMD) effect commands of the line, one row per kind (Xyz, Sxx, Rxx, Zxx, Txx, Vxx; Axy, Pxy, Dxx,
//       Cxx, Bxy, Nxy, Exx, Oxx, Fxx, a step can hold one of each), letter × 256 + xx (ymengine::seqCmd);
//       0 = none. The letter counts as its index in ymengine::kSeqCmdLetters (1 = X to 21 = Q at first; now
//       up to 35 = u), not as its character code. Xyz and Pxy are retired (their rows stay empty);
//       Vxx, Txx, Exx, Dxx and Cxx are edited in rows of their own (VIB, BPM, ENV, DLY, CUT),
//       Gxx with VOL, Kxx and Qxx with the Bxy and Nxy of the Commands box
//   pat2-pat8, oct2-oct8, dur2-dur8: chord voices 2 to 8 (duration in steps, 0 = one step; 2 to 6 earlier)
// Empty tracks are not stored: a shared track (shared_ptr<const Lane>) is only copied when it is modified, which
// makes undo snapshots and publishing to the audio thread cheap. The rows are those of ymengine::SeqLane (what the
// engine plays); Lane adds the editing functions to it.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "ymengine/Sequence.h"

namespace stym::ymseq {

inline constexpr int kTracks = 64;  // 16, then 32, in earlier versions
inline constexpr int kSteps = 256;       // steps of a pattern at most (NSTEP of the prototype)
inline constexpr int kPolyMax = 8;       // voices per step (root + 7): POLYMAX was 6 (Indus, 11/11/2026 17:43)
inline constexpr int kExtraVoices = kPolyMax - 1;  // chord voices per step (rows pat2 to pat8)
inline constexpr int kPatterns = 256;    // 32 banks × 8 (4 banks earlier)
inline constexpr int kPatternNameMax = 16;  // characters of a pattern's name
inline constexpr int kDefaultSteps = 16;  // length of a new pattern
inline constexpr int kPlayLow = ymengine::kPlayLow;   // PLAY_LO: B0, 12-bit period saturated below
inline constexpr int kMapHigh = ymengine::kPlayHigh;  // MAP_HI: C9
inline constexpr int kPanCenter = 101;   // pnr = v·10 + 101
static_assert(kSteps == ymengine::kSeqSteps && kExtraVoices == ymengine::kSeqChordVoices &&
              kPatterns == ymengine::kSeqPatterns && kTracks == ymengine::kTracks);

// Rows per step (stable identifiers: order of LANEKEYS, then the later rows; used by the state and the
// clipboards).
// The twenty-one CMD rows follow the kinds of ymengine::SeqCmd, Arp to NoiseCurve (twelfth DAW test,
// items 142 to 144). Afl, the ARP flags of the prototype, is read from older states and files only, and
// turned into Jxx (migrateArpFlags).
enum class Row : uint8_t {
    Pat, Tie, Slide, Afl, Vol, Mix, Slt, Cut, Fx, Oct, Gat, Pnr, Rtg, Cnd, Slc, Ton, Ins,
    CmdArp, CmdSpeed, CmdRetrig, CmdSync, CmdTempo, CmdVibrato,
    CmdVolSlide, CmdPitchSlide, CmdDelay, CmdCut, CmdEnvSlide, CmdNoiseSlide, CmdShape, CmdOffset, CmdFine,
    CmdLfo, CmdMod, CmdArpeggiator, CmdVolGlide, CmdEnvCurve, CmdNoiseCurve,
    CmdInsert, CmdSend, CmdFxSet, CmdMasterSet,  // FX and SND, the effects of their cells
    CmdDigiChannel,                              // Hxx
    CmdSteBass, CmdSteTreble,                    // bxx and txx
    CmdLmcMaster, CmdLmcLeft, CmdLmcRight, CmdLmcMix,  // gxx, lxx, rxx and mxx
    CmdSidDepth, CmdTimerBDetune,                      // sxx and dxx
    CmdStrum,                                          // uxx
    CmdVolMode                                         // vxx
};
inline constexpr int kProtoRows = 16;  // rows of the prototype (LANEKEYS)
inline constexpr int kRowCount = 53;  // number of Row values
// CMD row of a kind of command, kind of a CMD row (None: another row).
inline constexpr Row cmdRow(ymengine::SeqCmd k) noexcept { return Row(int(Row::CmdArp) + int(k) - 1); }
inline constexpr bool isCmdRow(Row r) noexcept { return r >= Row::CmdArp && r <= Row::CmdVolMode; }
inline constexpr ymengine::SeqCmd cmdKind(Row r) noexcept {
    return isCmdRow(r) ? ymengine::SeqCmd(int(r) - int(Row::CmdArp) + 1) : ymengine::SeqCmd::None;
}
static_assert(int(Row::CmdVolMode) - int(Row::CmdArp) + 1 == ymengine::kSeqCmdKinds &&
              int(Row::CmdVolMode) + 1 == kRowCount);
// The CMD row on screen: the kinds of the Commands box together, Row::CmdArp (retired) standing for them in the block
// and row operations; the rows of Vxx, Txx, Exx, Dxx and Cxx are rows of their own (VIB, BPM, ENV, DLY, CUT).
inline constexpr bool isCmdBoxRow(Row r) noexcept { return isCmdRow(r) && !ymengine::seqCmdOwnRow(cmdKind(r)); }
// The ENV row shows Exx and Rxx (twelfth DAW test, item 146), the VOL row the volume and its Gxx, the FX and
// SND rows their Ixx and Wxx with the effects of the cell, Yxx and Uxx: their block and row operations carry
// the two.
inline constexpr Row rowPartner(Row r) noexcept {
    switch (r) {
    case Row::CmdShape: return Row::CmdRetrig;
    case Row::Vol: return Row::CmdVolGlide;
    case Row::CmdInsert: return Row::CmdFxSet;
    case Row::CmdSend: return Row::CmdMasterSet;
    default: return r;
    }
}
// INS: 1 to kInstruments (4096; 255 earlier, 127 earlier).
inline constexpr int kInstrumentMax = ymengine::kInstruments;

// One track of a pattern. Once stored in a Pattern it is shared and treated as immutable (LanePtr): it is changed only
// through Pattern::edit, which copies it first when anything else (undo step, copy published to the audio thread)
// still holds it. LaneEditor (Edit.h) holds the editing rules of the grid.
struct Lane : ymengine::SeqLane {
    bool operator==(const Lane&) const = default;

    // Value of a row (pat, oct and ton signed; cmd from 0 to ymengine::kSeqCmdMax; the others from 0 to 255) and its
    // empty value. A command written in a CMD row goes to the row of its kind (a command read from an older state or
    // file, when one row held every kind); 0 or a command of kind None empties the row.
    int get(Row r, int s) const noexcept;
    void set(Row r, int s, int v) noexcept;
    static int emptyValue(Row r) noexcept { return r == Row::Pat ? -1 : r == Row::Vol ? 15 : 0; }
    // Empties step s of all the rows (chord voices included).
    void clearStep(int s) noexcept;
    // Steps n to to - 1 repeat steps 0 to n - 1, every row (chord voices included): the track plays its n steps again
    // in a longer pattern (MIDI import).
    void repeat(int n, int to) noexcept;
    // Step s takes every row of step ss of src (chord voices included).
    void copyStep(int s, const Lane& src, int ss) noexcept;
    // Commands of the CMD row at step s (the kinds of the Commands box): taken from step ss of src, or emptied.
    void copyBoxCmds(int s, const Lane& src, int ss) noexcept;
    void clearBoxCmds(int s) noexcept;
    bool empty() const noexcept;  // every row of every step at its empty value (such a track is not stored)
    // Step holding a note (root or chord voice) among the first n.
    bool hasNotes(int n = kSteps) const noexcept;

    // Pitch row (vp) and octave code (vo) of voice v at step s (1 = root, 2..kPolyMax = chord voices). No bounds
    // check: v must be 1 to kPolyMax, s 0 to kSteps - 1.
    int16_t& vp(int v, int s) noexcept { return v == 1 ? pat[size_t(s)] : vpat[size_t(v - 2)][size_t(s)]; }
    int16_t vp(int v, int s) const noexcept { return v == 1 ? pat[size_t(s)] : vpat[size_t(v - 2)][size_t(s)]; }
    int8_t& vo(int v, int s) noexcept { return v == 1 ? oct[size_t(s)] : voct[size_t(v - 2)][size_t(s)]; }
    int8_t vo(int v, int s) const noexcept { return v == 1 ? oct[size_t(s)] : voct[size_t(v - 2)][size_t(s)]; }
};

using LanePtr = std::shared_ptr<const Lane>;

// Shared empty track (never modified).
const LanePtr& emptyLane();

// A pattern: its length and its kTracks tracks. Copying one copies kTracks pointers, not the steps (undo steps,
// clipboard, publishing). Edited on the message thread only.
struct Pattern {
    int steps = kDefaultSteps;          // 1 to 256
    std::array<LanePtr, kTracks> lanes;  // nullptr = empty track
    // BPM row, shared by the tracks (twelfth DAW test, item 150; ymengine::SeqPattern::bpm): 0 or 32 to 255.
    std::array<uint8_t, kSteps> bpm{};
    // Name and colour of the pattern, shown by its buttons and by its entries in the Song: the colour is an
    // index of the track palette (pluginui::trackColor), 0 none (its entries then take that of its tracks).
    std::string name{};
    uint8_t color = 0;
    // Follow action of its clips in the Session view: after followAfter loops (0: never), followAction
    // (ymengine::SeqFollow).
    uint8_t followAfter = 0, followAction = 0;

    // A note, a command or a BPM in it: the small square of its button, a controller's used pattern.
    bool occupied() const noexcept;
    const Lane& lane(int track) const noexcept;  // read only; the shared empty track for a null one
    // Track to modify: copied if it is shared (or created if it is empty).
    Lane& edit(int track);
    // Sets the tracks that have become empty back to nullptr.
    void compact() noexcept;
    // Same length and same steps (a null track equals an empty one); shared tracks are not compared step by step.
    bool sameContent(const Pattern& o) const noexcept;
    // Moves the Txx that the tracks hold (CMD and BPM rows before the twelfth DAW test) to the BPM row of the pattern,
    // at their step; the highest track wins, as in the engine. False if there was none.
    bool migrateTempo();
};

// Turns the ARP flags of a track (Afl, armed step by step before the twelfth DAW test, item 144) into Jxx switches: J01
// where a run of flags starts, J00 at the step after it and at step 0 when it is not flagged, so that each loop starts
// as before. Such a J00 waits for the end of a note tied from the run or from the end of the loop, whose arpeggio the
// flags left running (J00 stops it). The flags are emptied. False if there was none.
bool migrateArpFlags(ymengine::SeqLane& l);
// The other way, for the files of the prototype: the track with its Jxx written as ARP flags when the flags give them
// back exactly (migrateArpFlags), so that the prototype plays them; otherwise the track as it is.
Lane withArpFlags(const Lane& l);

using PatternPtr = std::shared_ptr<const Pattern>;

// Stored octave → played octave (octOf): -1 = octave 0, 0 = the track's octave.
inline int octaveOf(int stored, int trackOctave) noexcept { return stored == -1 ? 0 : (stored ? stored : trackOctave); }
// Played octave → stored value (octCode).
inline int octaveCode(int octave, int trackOctave) noexcept {
    if (octave == trackOctave) return 0;
    return octave == 0 ? -1 : octave;
}
// Absolute note of voice v at step s (chanPayload, polyAbs), MIDI numbering ((octave + 1) × 12 + note, 60 = C4);
// -1 if none.
int absoluteNote(const Lane& l, int v, int s, int trackOctave) noexcept;

// Labels of the banks and of the patterns (A1 … f8 with 32 banks of 8; A1 … D8 at first).
char bankLetter(int pattern) noexcept;  // letter of the bank of a pattern
char bankName(int bank) noexcept;  // letter of bank b (A to Z, then a to f)
// The pattern a label names ("B3", spaces around it allowed); -1 when it names none.
int patternFromLabel(std::string_view label) noexcept;

}  // namespace stym::ymseq
