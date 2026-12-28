// STYM2149 — ymseq: the pattern read and written as a tracker (Tracker window)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The Tracker window shows the steps of the current pattern as lines and the tracks as columns: per track a note, its
// instrument (INS), its volume (VOL) and effect columns holding the commands of the step (letter and two hexadecimal
// digits). It edits the same Lane as the Piano Roll, with no data of its own.
//
// Note length (Indus, 11/11/2026): in the Tracker a note lasts until the next note of the track or until a note
// end, shown "===". The model has no note end: a note holds its following steps through the TIE (HLD) row, ties on
// every step of the note (LaneEditor::noteLenAt). So:
//   - a held step (TIE, no note) shows nothing; the first step after a note's last step that has no note shows "===";
//   - a note typed on a held step shortens the note sounding there just before it, and the new one holds to where the
//     old one ended; a note typed on an empty step or a "===" holds until the next note (or the end of the track);
//   - "===" typed on a held step ends the note sounding there; on a note it removes that note;
//   - a note removed (Delete) gives its steps to the note before it, which holds through them; a "===" removed lets
//     the note before it hold until the next note.
// Percussion tracks have no note end: a hit is written on one step, "===" only shortens a hit that a TIE holds.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ymseq/Edit.h"

namespace stym::ymseq {

// What the note column of a line shows.
enum class TrackerNote : uint8_t {
    Empty,  // nothing sounds, or the track is shorter
    Note,   // a note (root) starts here
    Held,   // a note started earlier still sounds (TIE)
    Off     // the first step after a note: "===" (melodic tracks)
};
// Note column of step s for a track of `length` steps.
TrackerNote trackerNoteAt(const Lane& l, int s, int length, bool drum) noexcept;
// Step s holds chord voices (voices 2 to 8).
bool trackerChord(const Lane& l, int s) noexcept;
// Short names of the rows without a letter that hold a value at step s (the "*" mark of the line, its tooltip lists
// them): SRC, GEN, ARP, SLD, CRV, GAT, PAN, RTG, CND, TON, SLT, and OCT on a percussion track.
std::vector<std::string_view> trackerOtherRows(const Lane& l, int s, bool drum);

// Piano Roll rows without a letter shown as columns of their own (Indus, 12/11/2026 09:21-09:22), in the
// Piano Roll's order (kSeqLaneOrder). A track shows the ones it unfolds (TrackSeq::rowColumns, one bit per row);
// OCT is a column on percussion tracks only (on the others it is the octave of the note). ARP has none: its Jxx is an
// effect command.
enum class TrackerRow : uint8_t { Slt, Oct, Ton, Gen, Src, Sld, Crv, Cnd, Rtg, Gat, Pan };
inline constexpr int kTrackerRows = 11;  // number of TrackerRow values
// Effect columns of a track in the Tracker, 1 to 8 (8).
inline constexpr int kTrackerFxMax = 8, kTrackerFxDefault = 2;
std::string_view trackerRowName(TrackerRow r) noexcept;  // "SLT", "OCT"...
Row trackerRowModel(TrackerRow r) noexcept;              // the Lane row it shows
bool trackerRowOn(TrackerRow r, bool drum) noexcept;     // the track can show it
bool trackerRowSigned(TrackerRow r) noexcept;            // TON, OCT and PAN: a sign typed with -
// The row holds a value at step s.
bool trackerRowSet(const Lane& l, TrackerRow r, int s) noexcept;
// Three characters, in the Piano Roll's notation: "..." empty; GEN CV SID SB CD FM, SRC T N TN E TE NE
// TNE OFF, SLD On, CRV LIN EXP..., CND 1:2 2:2 1:4 4:4 25 50 75, RTG its hits 2 to 4, GAT in % (decimal), SLT 1 to 8,
// TON and OCT signed ("+12", "-3"), PAN C, L1 to L10, R1 to R10; padded with spaces.
std::string trackerRowText(const Lane& l, TrackerRow r, int s);
// A hexadecimal digit typed: the value (GAT: its two decimal digits, the low one shifted in; RTG: hits 1 to 4), its sign kept,
// brought within the row's range. srcOff: Off is allowed in SRC (a SID Voice).
void trackerRowDigit(Lane& l, TrackerRow r, int s, int d, bool srcOff) noexcept;
// - typed on a signed row: its sign changed (PAN 0 stays the centre).
void trackerRowNegate(Lane& l, TrackerRow r, int s) noexcept;

// Kinds of command an effect column shows and takes: every kind but the retired Xyz and Pxy and Txx, which lives in the
// BPM column of the pattern.
bool trackerCmdKind(ymengine::SeqCmd k) noexcept;
// Kind of the letter typed first in an effect cell (lower-case b and t: STE bass and treble), None when that letter
// is no command the Tracker takes.
ymengine::SeqCmd trackerCmdOf(char32_t letter) noexcept;
// Values a command of kind k takes, its two hexadecimal digits (Indus, 13/11/2026 23:22): Exx 08 to 0F, Fxx and
// dxx 00 to C8, Ixx and Wxx 00 to 64, Kxx and Qxx 00 to 0C, Hxx 00 to 02, bxx and txx 00 to 0C, gxx 00 to 28, lxx and
// rxx 00 to 14, mxx 00 to 03, sxx and uxx 00 to 1E; the others 00 to FF.
std::pair<int, int> trackerCmdRange(ymengine::SeqCmd k) noexcept;
// A hexadecimal digit d typed on the high (or low) digit of cmd: false, cmd unchanged, when no value of its kind
// starts with it (has it); the high digit brings the value within the kind's range.
bool trackerCmdDigit(uint16_t& cmd, bool high, int d) noexcept;
// The commands of step s in the order of their kinds, as the effect columns show them. `skip`: a kind left out, shown
// in a column of its own (Hxx in the Digidrum track's CH column).
std::vector<uint16_t> trackerCmds(const Lane& l, int s, ymengine::SeqCmd skip = ymengine::SeqCmd::None);
// Most commands on one step of the first n steps (Expand), `skip` left out.
int trackerCmdsUsed(const Lane& l, int n, ymengine::SeqCmd skip = ymengine::SeqCmd::None);
// ^I: from step s1 to s2, the values set at both ends go from one to the other in a straight line on the steps
// between: VOL, each command kind, TON, OCT, RTG, GAT and PAN. False when nothing changes.
// `drum`: a percussion track, whose OCT is a shift of the hit, not an octave code.
bool trackerInterpolate(Lane& l, int s1, int s2, bool drum = false);
// Text of a command: its letter and its parameter in two hexadecimal digits ("V34", "b06").
std::string trackerCmdText(uint16_t cmd);
// Effect column `column` (0 first) of step s set to cmd (0: emptied). The column's command is replaced; a command of
// a kind the step already holds in another column takes its place there.
// `skip`: the kind trackerCmds leaves out, never in an effect column.
void trackerSetCmd(Lane& l, int s, int column, uint16_t cmd, ymengine::SeqCmd skip = ymengine::SeqCmd::None) noexcept;

// Editing; `ed` edits `l`. Row: relative to the track's octave (LaneEditor), or percussion row 0-7.
void trackerWriteNote(LaneEditor& ed, Lane& l, int s, int row) noexcept;
// "===" at s: false when there is nothing to end there.
bool trackerWriteOff(LaneEditor& ed, Lane& l, int s) noexcept;
// Delete on the note column: the note or the "===" of step s removed; false when there was neither.
bool trackerClearNote(LaneEditor& ed, Lane& l, int s) noexcept;
// Insert: an empty step at s, the steps after it moved one down within the track (the last one lost); inside a note,
// the new step continues it. Backspace: step s removed, the steps after it moved one up (an empty step at the end).
void trackerInsertStep(LaneEditor& ed, Lane& l, int s) noexcept;
void trackerDeleteStep(LaneEditor& ed, Lane& l, int s) noexcept;
// Chord voices (Indus 11/11/2026 16:31): voice v (2 to 8) of a polyphonic track in a note column of its own,
// with the same rules as the root (a voice note lasts until the next note of its column or a "==="), its length
// written in its duration row (vdur, 0 or 1: one step).
int trackerVoiceStart(const Lane& l, int v, int s) noexcept;  // step of the voice note sounding at s, -1: none
// For voice v, the same as trackerNoteAt, trackerWriteNote, trackerWriteOff and trackerClearNote for the root.
TrackerNote trackerVoiceAt(const Lane& l, int v, int s, int length) noexcept;
void trackerWriteVoice(LaneEditor& ed, Lane& l, int s, int v, int row) noexcept;
bool trackerVoiceOff(LaneEditor& ed, Lane& l, int s, int v) noexcept;
bool trackerClearVoice(LaneEditor& ed, Lane& l, int s, int v) noexcept;
// Highest chord voice written in the first n steps, as a count of voice columns (0 to kExtraVoices; 0 to 5 before).
int trackerVoicesUsed(const Lane& l, int n) noexcept;

// Alt+G / Alt+S: lines a to b of the block twice as far apart (line a + k goes to a + 2k, what goes past b is
// lost, the holds follow) or twice as close (line a + 2k goes to a + k, the odd lines are lost, the end emptied).
// False when nothing changes.
bool trackerSpread(LaneEditor& ed, Lane& l, int a, int b, bool expand) noexcept;
// Alt+H: each note of lines a to b gets its VOL moved by -2 to +2 (1 to 15) and, where it has no Dxx yet, a
// delay of 0 to 2 ticks drawn. `seed`: the draw. False when nothing changes.
bool trackerHumanize(Lane& l, int a, int b, uint32_t seed) noexcept;

// Ties that no note holds any more (after steps moved, pasted or cleared) taken away within the first n steps.
void trackerTidyTies(Lane& l, int n) noexcept;

// Find and replace (Indus, 15/11/2026 20:53): a value of one column, as the Tracker writes it.
//   Note  "C4", "C#4", "C-4", "Sol#4" (English or Latin names, any case): that note; "C", "Sol#": that note in any
//         octave (a replacement without an octave keeps the octave of the note it replaces)
//   Ins   one to three hexadecimal digits, 1 to FFF
//   Vol   one hexadecimal digit, 0 to F
//   Cmd   a command's letter and its two digits ("A37", "b06"); the letter alone, or followed by ".." or "??": any
//         value (a replacement with the letter alone keeps the value, brought within the new kind's range)
enum class TrackerFindKind : uint8_t { Note, Ins, Vol, Cmd };
struct TrackerMatch {
    TrackerFindKind kind = TrackerFindKind::Note;
    int value = -1;          // Note: MIDI note, or pitch class 0-11 with anyOctave; Ins, Vol; Cmd: kind (SeqCmd)
    bool anyOctave = false;  // Note: match the pitch class in any octave
    int param = -1;          // Cmd: parameter, -1 any
};
// The text parsed; nullopt when it is no value of that column.
std::optional<TrackerMatch> trackerParseMatch(TrackerFindKind kind, std::string_view text);
// Step s holds the value (a note: the root or a chord voice; VOL: on a line with a note or a VOL written). Percussion
// tracks have no notes to find.
bool trackerMatches(const Lane& l, int s, int trackOctave, bool drum, const TrackerMatch& m) noexcept;
// Steps a to b: each value found replaced by `with` (nullopt: emptied, a note left as it is); the count replaced. A note
// that would leave the range of the notes (B0 to C9), or a command of the same kind as one the line already holds in
// another column, stays as it is. `ctx` edits the track (Snap is not applied).
int trackerReplace(Lane& l, EditContext ctx, int a, int b, const TrackerMatch& find,
                   const std::optional<TrackerMatch>& with);

// Fade: over lines a to b, every line where a note sounds (started or held) gets a VOL from the level that
// sounds there times a ramp, 1 to 0 (out) or 0 to 1 (in), rounded. False when nothing changes.
bool trackerFade(Lane& l, int a, int b, bool in, int length) noexcept;
// VOL of the block in %: each VOL of lines a to b on a line with a note or a VOL written, times percent / 100,
// rounded and kept within 0 to 15.
bool trackerScaleVol(Lane& l, int a, int b, int percent) noexcept;
// Reverse (Alt+R): lines a to b played backwards. A note keeps its length and its held lines (its line and the
// lines after it move together, the note's start at the end of where it lay); a line where no note starts moves
// alone. A note held from before a ends at a. False when nothing changes.
bool trackerReverse(LaneEditor& ed, Lane& l, int a, int b) noexcept;

}  // namespace stym::ymseq
