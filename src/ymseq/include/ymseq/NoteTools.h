// STYM2149 — ymseq: Piano Roll tools on a set of notes (legato, fixed length, retrograde, inversion, stretch,
// duplicate, repeat, arpeggio from a chord, transposition by degree, chord names)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Each tool takes the notes it acts on as RectNote (absolute steps, rows relative to the track's octave, v = 1 for a
// root, 2 and up for a chord voice) and gives back the notes to write in their place; LaneEditor::replaceNotes then
// writes them, all or nothing. Notes that start on the same step make a chord: they move together.
#pragma once
#include <string>
#include <vector>

#include "ymseq/Edit.h"

namespace stym::ymseq {

// Each chord held up to the start of the next one; the last keeps its length.
std::vector<RectNote> legato(std::vector<RectNote> notes);
// Every note `len` steps long (1 at least).
std::vector<RectNote> fixedLength(std::vector<RectNote> notes, int len);
// The notes played backwards over the span they take.
std::vector<RectNote> retrograde(std::vector<RectNote> notes);
// The pitches mirrored between the lowest and the highest.
std::vector<RectNote> invert(std::vector<RectNote> notes);
// Starts and lengths times num / den from the first start (lengths 1 at least).
std::vector<RectNote> stretch(std::vector<RectNote> notes, int num, int den);
// The notes copied just after the span they take (the copies only).
std::vector<RectNote> duplicateAfter(const std::vector<RectNote>& notes);
// Copies of `clip` (steps from 0) one after the other from step `at` while they fit before `length`.
std::vector<RectNote> repeatToEnd(const std::vector<RectNote>& clip, int at, int length);
// Each chord written as an arpeggio over its length, lowest note first; single notes unchanged.
std::vector<RectNote> arpeggiate(std::vector<RectNote> notes);
// Row one degree of the scale up (dir 1) or down (-1); a semitone without a scale. octBase: the absolute note of row 0.
int degreeRow(int row, int dir, int scale, int root, int octBase) noexcept;

// Chord name of absolute notes sounding together ("C", "Am7", "G7/B"); empty for fewer than two pitch classes or a
// set it does not know. With a scale (index of kScales, 0 none), the degree of its root follows when it is in the
// scale ("Am7 vi"): capitals for a major or augmented chord, small letters for the others.
std::string chordName(const std::vector<int>& absNotes, int scale = 0, int root = 0);

// The notes sorted by step and pitch; on each step the root it had stays its root (v = 1), otherwise the lowest note,
// and the others are its chord voices (v = 2 and up).
void numberVoices(std::vector<RectNote>& notes);

}  // namespace stym::ymseq
