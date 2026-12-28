// STYM2149 — ymseq: editing of a pattern track (notes, ties, chord voices, selections)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Functions of the prototype's page that modify the track of the current channel (writeNoteAt, writeFigure,
// stretchNote, setNoteLen, splitNote, joinNote, chord voices, rectSel, rotateLane, transposeLane…), same rules and
// same limits. They do not take an undo step: the caller does it (ymseq/Undo.h), at the same moment as the prototype.
// The "rows" (row, off) are relative to the track's octave: 0 = C of seqOct.
#pragma once
#include <algorithm>
#include <optional>
#include <vector>

#include "ymseq/Pattern.h"

namespace stym::ymseq {

// What the prototype's functions read outside the track.
struct EditContext {
    int length = kDefaultSteps;  // steps of the track: its own length, else the pattern's (CH[cur].plen || GLOB.steps)
    int trackOctave = 3;         // octave of the track, row 0 = its C (CH[cur].seqOct)
    bool drum = false;           // Digidrum or Chipdrum generator: rows = instruments
    bool mono = false;           // Voicing Monophonic
    bool threeVoice = false;     // 3-channel modes: no chord
    int figure = 0;              // input figure: the length a new note takes (FIGS of the prototype)
    int resolution = 2;          // index of ymengine::kStepsPerBeat (GLOB.reso)
    int chord = -1;              // input chord, index of ymengine::kChords (CHORDS), -1 = Off
    int scale = 0, scaleRoot = 0;  // scale and tonic of Snap (see ymseq/Tables.h)
    bool snap = false;           // new notes brought to the nearest degree of the scale
    int digidrumSlot = 0;        // Digidrum slot of the track ("Chan" of the Euclidean generator)
    int polyMax = kPolyMax;      // voices a step takes: 8; the comparison with the prototype gives its 6
};

// Chord voice that covers a step.
struct VoiceHit {
    int start = 0;  // step where the voice starts
    int voice = 0;  // 2..8
};

// Copied note (noteClip).
struct NoteClip {
    int row = 0, len = 1;  // row of the note and its length in steps (hold included); the other fields: its rows
    int vol = 15, mix = 0, fx = 0, slide = 0, slc = 0;
    int ins = 0;  // INS: follows the note like GEN
};

// Note of a rectangular selection (rectNotes): relative step possible (clipboard). A chord voice keeps only its pitch
// and its duration: VOL, SLD and CRV belong to the step's root.
struct RectNote {
    int s = 0, row = 0, len = 1;
    int vol = 15, slide = 0, slc = 0;
    int v = 1;  // 1 = root, 2..kPolyMax = chord voice (2..6 earlier)
    bool hit = false;  // a percussion hit, its OCT and TON moved with it (bug review 26/11/2026)
    int oct = 0, ton = 0;
};
struct RectBounds {
    int a = 0, b = 0, r1 = 0, r2 = 0;  // steps a..b, rows r1..r2 (bounds included)
};

// Note picked one by one (noteSel): step and voice (1 = root, 2..kPolyMax = chord voices).
struct SelKey {
    int s = 0, v = 1;
    bool operator==(const SelKey&) const = default;
};
// Note of a note-by-note selection (selNotes): step, voice, row.
struct SelNote {
    int s = 0, v = 1, row = 0;
};

// Copied block of steps (blockClip): all the rows (chord voices included) or a single one.
struct BlockClip {
    int n = 0;               // steps copied
    std::optional<Row> row;  // single row, or all
    Lane data;               // steps 0..n-1
};

// Start of the note held at step c of a lane (0-255): c for a root, the step of the root whose ties reach c, -1
// otherwise. LaneEditor::noteStart within the length of the track.
int noteStartOf(const Lane& lane, int c) noexcept;

// The editing rules of one track, with the context of the current channel. Short-lived, on the message thread: the
// Piano Roll builds one for each change (SeqWindow::editLane, on the lane that Pattern::edit returns inside
// Host::editExtras) or to read a track. It keeps a reference to the lane and a copy of the context. Steps (s, c, a, at)
// are indices in the track (0-255); rows are relative to the track's octave, or percussion rows 0-7.
class LaneEditor {
public:
    LaneEditor(Lane& lane, const EditContext& ctx) noexcept : l_(lane), c_(ctx) {}

    const EditContext& context() const noexcept { return c_; }
    Lane& lane() noexcept { return l_; }
    // Voices per step in use (root included, 1 to kPolyMax) and the track's length (1 to kSteps), both clamped.
    int polyMax() const noexcept { return std::clamp(c_.polyMax, 1, kPolyMax); }
    int length() const noexcept { return std::clamp(c_.length, 1, kSteps); }

    // ---- notes and rows
    int relNote(int s) const noexcept;                   // row of the root of step s
    int snapRow(int row) const noexcept;                 // row brought to the nearest degree by Snap
    void writeNoteAt(int s, int row) noexcept;           // writes the root (Snap included)
    void writeVoiceAt(int s, int row, int v) noexcept;   // writes voice v (without Snap)
    int noteStart(int c) const noexcept;                 // start of the note held at c, -1 otherwise
    int figLenAt(int c) const noexcept;                  // steps held from c up to the next note; 1 if c is not tied
    void clearFigure(int c) noexcept;                    // removes the hold from c (ties up to the next note)
    void stretchNote(int c, int to) noexcept;            // holds the note at c up to step `to`, not over a note
    void writeFigure(int c) noexcept;                    // gives the note at c the length of the input figure
    bool slideRunsAt(int a) const noexcept;              // an earlier note's slide (SLD) still runs at step a
    int noteLenAt(int s) const noexcept;                 // length of the note at s in steps, its hold included
    // Length of the note at s brought to n steps (within the track). A note met on the way stops it, except in
    // polyphonic mode, where that note becomes a chord voice and the note goes on.
    void setNoteLen(int s, int n) noexcept;
    int setNoteStart(int s, int ns) noexcept;            // new start, -1 if nothing changes
    bool splitNote(int s, int at) noexcept;              // two notes, the second from step `at`
    int nextNoteAfter(int s) const noexcept;             // first note after the end of the note at s, -1 if none
    bool canJoin(int s) const noexcept { return s >= 0 && nextNoteAfter(s) >= 0; }
    bool joinNote(int s) noexcept;                       // the note at s held to the end of the next note
    void eraseAt(int c) noexcept;                        // step emptied (except chord voices and free rows)
    bool stepBusyAt(int c, int row) const noexcept;      // a root (held or not) or a chord voice on `row` at c
    bool stepHeldAt(int c, int row) const noexcept;      // that note started before c and still holds there
    bool eraseNoteAt(int c, int row) noexcept;           // removes that note, whole; false if there is none

    // ---- chord voices
    int voiceDur(int s, int v) const noexcept;           // duration of chord voice v in steps (at least 1)
    std::optional<int> voiceRow(int s, int v) const noexcept;  // row of voice v (1-polyMax); nothing if it is empty
    int voiceAt(int s, int row) const noexcept;          // voice (1-polyMax) that holds this row, 0 otherwise
    int voiceCount(int s) const noexcept;                // voices written at s, the root included
    // Chord voice on `row` that starts at s or before and still sounds at s.
    std::optional<VoiceHit> voiceStartCovering(int s, int row) const noexcept;
    bool stepBusy(int s) const noexcept;                 // a note starts at s or covers it (hold, chord voice)
    int freeVoice(int s) const noexcept;                 // first empty chord voice (2-polyMax) of step s, 0 if none
    // A chord voice on `row` at s in the first free voice, as long as the input figure (its number, 0 when none is
    // free); Snap included.
    int addVoiceAt(int s, int row) noexcept;
    void delVoiceAt(int s, int v) noexcept;              // chord voice v of step s emptied
    // Voices of the input chord (EditContext::chord) stacked on the root at `row`; none on a percussion, monophonic
    // or 3-channel track. Returns the number of voices added.
    int writeChord(int s, int row) noexcept;
    bool demoteMain(int s) noexcept;                     // the root at s becomes a chord voice of the same length
    bool promoteVoice(int c, const VoiceHit& hit) noexcept;  // mono: the greyed voice becomes the root
    // Handles of a chord voice: right edge (duration, true if it changes) and left edge (new start, the end does not
    // move; nothing if the row is already taken at the new start).
    bool setVoiceLen(int s, int v, int n) noexcept;
    std::optional<VoiceHit> setVoiceStart(int s, int v, int row, int ns) noexcept;
    // Note to preview for the root of step s (previewNote): absolute note, or percussion row; -1 if none.
    int previewNote(int s) const noexcept;

    // ---- note clipboard: the root at s with its length and the rows that follow it; a paste writes it at step s on
    // `row` (Snap included) and is refused outside the track; cut removes the note and leaves its rows.
    NoteClip copyNoteAt(int s) const noexcept;
    void cutNoteAt(int s) noexcept;
    // false: refused (outside the track), nothing written.
    bool pasteNoteAt(int s, int row, const NoteClip& clip) noexcept;

    // ---- moving a note or a voice (moveNoteTo, moveVoiceTo)
    // State of a drag, kept by the grid from press to release; moveNoteTo updates it at each step of the drag.
    struct Moving {
        int from = 0, row = 0, len = 1;  // where the note is now (start step, row) and its length in steps
        bool moved = false, drum = false;  // moved at least once; percussion hit
        int voice = 0;  // 0 = root, 2..kPolyMax = chord voice
        int grab = 0;   // step under the pointer at the press, counted from the note's start (used by the grid)
        // Values of the rows that follow a moved root (kNoteRows) that its start covers, given back when it leaves.
        std::array<int, 8> under{15, 0, 0, 0, 0, 0, 0, 0};
    };
    // One step of the drag: towards step c2 (the note kept whole inside the track) and row row2 (Snap included).
    void moveNoteTo(Moving& m, int c2, int row2) noexcept;

    // ---- rectangular selection
    std::vector<RectNote> rectNotes(const RectBounds& r) const;  // roots and chord voices wholly in the box
    void rectClear(const RectBounds& r) noexcept;                 // removes them
    bool rectMove(RectBounds& r, int ds, int dr);         // false: outside the pattern, nothing is done
    // Writes the clip with its steps counted from r.a; a note that would not fit in the track is left out.
    void rectPaste(const RectBounds& r, const std::vector<RectNote>& clip) noexcept;

    // ---- note-by-note selection: true if the selection took the gesture (even if refused at a limit)
    std::vector<SelNote> resolve(const std::vector<SelKey>& keys) const;  // notes still present, by step
    bool transposeSel(const std::vector<SelKey>& keys, int semis);
    bool shiftSel(std::vector<SelKey>& keys, int dir);                     // the keys follow the notes
    // Drag of the picked notes by ds steps and dr semitones, all or nothing like rectMove (twelfth DAW test, item
    // 147); false (nothing done) if refused. The keys follow the notes.
    bool moveSel(std::vector<SelKey>& keys, int ds, int dr);
    // The notes `src` taken away and `dst` written in their place (the Piano Roll tools): all or nothing,
    // false (the track unchanged) when a note of dst leaves the track or the playable range or lands on a note left
    // in place. A root keeps the rows that follow it (VOL, SLD, CRV); dst is written in the order numberVoices gives.
    bool replaceNotes(const std::vector<RectNote>& src, std::vector<RectNote> dst);
    // The notes of the track, as rectNotes gives them: roots with their hold, chord voices.
    std::vector<RectNote> allNotes() const;
    // The picked notes as notes of a box (moveSel).
    std::vector<RectNote> selNotes(const std::vector<SelKey>& keys) const;

    // ---- whole track
    // The track's steps rotated by one step (dir -1 left, +1 right) within its length, the rows of kRotatedRows
    // (rotateLane without a selection; with one, shiftSel is used instead).
    void rotate(int dir) noexcept;
    // Every note moved by semis semitones (Snap applied); refused if a note would leave the range, and on a
    // percussion track (transposeLane).
    bool transpose(int semis) noexcept;
    void clear() noexcept;                               // every step of the track emptied (clearLane)
    bool hasNotes() const noexcept;                      // a note within the track's length (laneHasNotes)
    // Block of steps a..b (clamped to the 256 steps), all the rows or a single one; paste from step `at`, cut at the
    // track's length.
    BlockClip blockCopy(int a, int b, std::optional<Row> row) const noexcept;
    void blockClear(int a, int b, std::optional<Row> row) noexcept;
    void blockPaste(int at, const BlockClip& clip) noexcept;
    // Mix paste (Tracker): the clip goes only into what is empty. A note (its octave, hold and chord voices)
    // onto a line without a note (a held line is empty on screen: the note cuts the hold); every other row where it
    // has its empty value.
    void blockMix(int at, const BlockClip& clip) noexcept;

    // ---- recording (stepRecord, recordNote)
    // MIDI note (0-127, Snap applied; percussion: pitch class folded onto the rows 0-7) written at step s, the
    // velocity (0-127) giving VOL 1-15.
    // subtracted: the track's VOL takes steps off, the velocity recorded as such (bug review 04/12/2026)
    void recordAt(int s, int note, int velocity, bool subtracted = false) noexcept;
    // The same note added to step s as a chord voice of one step (keys held together while recording). Returns
    // the voice that holds that pitch at s (1-polyMax: the one already there, or the voice written), 0 when the step
    // has no free voice.
    int recordVoiceAt(int s, int note) noexcept;

private:
    int transposedRow(int row, int semis) const noexcept;  // row + semis under Snap (snapTransposed)
    void clearNotes(const std::vector<RectNote>& notes) noexcept;  // those notes removed (roots and chord voices)
    // Notes taken away then written back ds steps and dr semitones further (rectMove, moveSel), in `dst`; all or
    // nothing: false, the track unchanged, outside the pattern or the range, or on a note in the way.
    bool moveNotes(const std::vector<RectNote>& src, int ds, int dr, std::vector<RectNote>& dst);

    Lane& l_;
    EditContext c_;
};

// Step s of a grid whose steps are multiplied by num / den, rounded half up: a resolution change that keeps
// the time of the notes (1/16 to 1/8: num 1, den 2).
inline int fitStep(int s, int num, int den) noexcept { return (2 * s * num + den) / (2 * den); }

// The track at a resolution num / den times finer, the notes keeping their time: the root at step s moves to
// fitStep(s) with the rows of its step and ends at fitStep of its end (one step at least, before the next note); a
// chord voice the same. When two notes land on the same step, the first one stays and the other is dropped with its
// step; the rows of the steps without a root then move the same way, into the cells still empty, and a held step that no
// step of the source reaches takes the VOL, SRC, GEN and PAN of the step before. What lands beyond the 256
// steps is dropped.
Lane fitLane(const Lane& src, int num, int den);

// ---- variations of a block of the Piano Roll (Indus, 12/11/2026 18:53)
// Steps a to b repeated after it up to the end of the track, every row (chord voices included); false if nothing
// follows the block.
bool blockRepeat(LaneEditor& ed, int a, int b) noexcept;
// Mutation: each note of steps a to b, one time in four, moves one degree of the Scale up or down (a semitone without a
// scale; a percussion track: the next or previous instrument row), or its VOL changes by 1 to 3. `seed`: the draw.
// False if no note changed.
bool blockMutate(LaneEditor& ed, int a, int b, uint32_t seed) noexcept;
// Random notes on steps a to b: each step, with `density` % of chance, gets a note of the Scale within the octave of
// the track (a percussion track: one of its 8 rows), one step long; the other steps are emptied. `seed`: the draw.
void blockRandom(LaneEditor& ed, int a, int b, int density, uint32_t seed) noexcept;

// Rows that follow a root moved in the grid, as with Copy and Paste (VOL, SRC, GEN, INS, SLD, CRV); a drum hit also
// takes its OCT and TON. Order of Moving::under.
inline constexpr std::array<Row, 8> kNoteRows = {Row::Vol,   Row::Mix, Row::Fx,  Row::Ins,
                                                 Row::Slide, Row::Slc, Row::Oct, Row::Ton};
inline constexpr int kDrumNoteRows = 8, kMelodicNoteRows = 6;  // entries of kNoteRows used: all, or without OCT, TON

// Rows copied by the track rotation (rotateLane): not PAN, RTG, CND, CRV, TON nor the chord voices. INS rotates
// with GEN, the CMD rows with their line (Gxx with VOL, Kxx and Qxx with their slides),
// except the retired Xyz and Pxy; the BPM row belongs to the pattern (twelfth DAW test,
// item 150).
inline constexpr std::array<Row, 41> kRotatedRows = {
    Row::Pat, Row::Tie, Row::Slide, Row::Afl, Row::Vol, Row::Mix, Row::Fx, Row::Slt, Row::Cut, Row::Oct, Row::Gat,
    Row::Ins, Row::CmdSpeed, Row::CmdRetrig, Row::CmdSync, Row::CmdVibrato, Row::CmdVolSlide,
    Row::CmdDelay, Row::CmdCut, Row::CmdEnvSlide, Row::CmdNoiseSlide, Row::CmdShape, Row::CmdOffset, Row::CmdFine,
    Row::CmdLfo, Row::CmdMod, Row::CmdArpeggiator, Row::CmdVolGlide, Row::CmdEnvCurve, Row::CmdNoiseCurve,
    Row::CmdDigiChannel, Row::CmdSteBass, Row::CmdSteTreble, Row::CmdLmcMaster, Row::CmdLmcLeft, Row::CmdLmcRight,
    Row::CmdLmcMix, Row::CmdSidDepth, Row::CmdTimerBDetune, Row::CmdStrum, Row::CmdVolMode};

}  // namespace stym::ymseq
