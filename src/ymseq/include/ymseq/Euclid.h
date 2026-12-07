// STYM2149 — ymseq: Euclidean generator (Bjorklund's algorithm, rotation, accents)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Port of the prototype's "Euclidean generator" box: pattern of S steps (2-64) and K hits, shifted by R steps,
// accents spread over the hits by a second Euclidean figure. The pattern repeats over the whole track.
// (Indus, 16/11/2026 20:20): up to four layers, each its own figure and note; the figure inverted or mirrored;
// probability, random velocity and an accent curve; the length of the notes and swing; a sequence of notes or a chord
// that turns from hit to hit; the rests filled with a second note.
#pragma once
#include <cstdint>
#include <vector>

#include "ymseq/Edit.h"

namespace stym::ymseq {

inline constexpr int kEuclidMinSteps = 2, kEuclidMaxSteps = 64, kEuclidLayers = 4;  // range of S; layers at most

// Maximally even distribution of K hits over N steps (the prototype's bjorklund, same concatenation order).
// Returns N cells, 1 = hit, the first cell always a hit when K > 0.
std::vector<int> bjorklund(int pulses, int steps);

// Figure shown by the generator and written by euclidApply, with the values as euclidFigure clamped them: S = steps,
// K = pulses, R = rotate.
struct EuclidFigure {
    int steps = 16, pulses = 4, rotate = 0;
    std::vector<int> hits;     // S cells, 1 = hit
    std::vector<int> accents;  // empty without accents, otherwise S cells
};
// Current pattern (figure()): S limited to 2-64, K to S, R modulo S, accents limited to the hits. invert: the hits
// become the rests and the rests the hits (before the rotation); mirror: the figure read backwards (after it).
EuclidFigure euclidFigure(int steps, int pulses, int rotate, int accents, bool invert = false, bool mirror = false);

// What the generator writes: a pitch (melodic track), an instrument (Chipdrum) or a slot (Digidrum, 0 = the track's
// own, EditContext::digidrumSlot; 1-8 = slot). the slot becomes the row played (the prototype wrote row 0 and
// the slot in SLT, which playback ignores); SLT is still written as in the prototype.
enum class EuclidTarget { Melodic, Chipdrum, Digidrum };

// One layer of the generator: its figure and what its hits write (`value`, as for euclidApply below).
struct EuclidLayer {
    int steps = 16, pulses = 4, rotate = 0, accents = 0;  // S, K, R and the number of accents
    bool invert = false, mirror = false;
    int value = 0;
    // The layer's figure, its rotation moved by `shift` more steps.
    EuclidFigure figure(int shift = 0) const {
        return euclidFigure(steps, pulses, rotate + shift, accents, invert, mirror);
    }
};

// Length of the notes written (melodic tracks): one step, held up to the next hit, or a number of steps (at most up
// to the next hit).
enum class EuclidLength { Step, ToNext, Steps };
// Accent curve: VOL of an accented hit 15, of the others 7 (strong), 10 (medium, as before) or 12 (soft).
enum class EuclidAccent { Strong, Medium, Soft };
int euclidVolume(EuclidAccent curve, bool accent) noexcept;  // the VOL above
// CND of a hit for a probability in percent: 100 → 0 (always), 75 → 7, 50 → 6, 25 → 5.
int euclidCondition(int probability) noexcept;

// Options of an Apply with layers; the defaults write as the single-figure Apply does.
struct EuclidOptions {
    int probability = 100;  // 100, 75, 50 or 25 %: the CND of each hit
    int velRandom = 0;      // 0-8: each hit's VOL lowered at random by up to that much
    EuclidAccent accent = EuclidAccent::Medium;
    EuclidLength length = EuclidLength::Step;
    int lengthSteps = 2;    // EuclidLength::Steps
    int swing = 0;          // ticks (Dxx) the hits of the odd steps start late, 0: none
    // Melodic tracks: rows written in turn by the hits of the first layer (empty: its value); chord: all of them on
    // each hit, the chord turning by one inversion from hit to hit (the notes that wrap round an octave higher).
    std::vector<int> notes;
    bool chord = false;
    bool fill = false;      // the rests (no hit and no note held over) get fillValue, at the VOL of an unaccented hit
    int fillValue = 0;      // written as a layer's value
    int shift = 0;          // added to every layer's rotation (Apply to several tracks, each shifted further)
    uint32_t seed = 1;      // of the random velocity
};

// Apply with layers and options: the first layer writes the root of a step; a later layer whose hit falls on a step
// already written adds its value as a chord voice (melodic, polyphonic tracks), otherwise the first layer's note
// stays. The other rules are those of euclidApply below.
void euclidApply(LaneEditor& editor, Lane& lane, const std::vector<EuclidLayer>& layers, EuclidTarget target,
                 const EuclidOptions& options, bool merge);
// The question of euclidReplacesNotes below, for the layered Apply.
bool euclidReplacesNotes(const Lane& lane, const EditContext& ctx, const std::vector<EuclidLayer>& layers,
                         EuclidTarget target, const EuclidOptions& options, bool merge);
// What the layers play on a track of n steps, as Apply writes it: a mask per step, bit i when layer i hits there and
// bit 8 + i when that hit is accented (the preview, Listen).
std::vector<int> euclidHits(const std::vector<EuclidLayer>& layers, int n, int shift = 0);

// Apply: without Merge, the track (current length) is first emptied of its notes, ties and chord voices (and of SLT
// for Digidrum); then each hit writes the note, VOL = 15 on an accent and 10 otherwise when the figure has accents
// (without accents VOL is not written: 15 after the emptying, kept with Merge).
// `value`: the row of the pitch (melodic, relative to the track's octave, Snap applied), the instrument row (Chipdrum)
// or the slot (Digidrum, see EuclidTarget). `editor` works on `lane`, with the length of the track.
void euclidApply(LaneEditor& editor, Lane& lane, const EuclidFigure& f, EuclidTarget target, int value, bool merge);
// True if Apply would take away or change a note already written in the track (its pitch, octave, hold or a chord
// voice): Apply then asks first (twelfth DAW test, item 155).
bool euclidReplacesNotes(const Lane& lane, const EditContext& ctx, const EuclidFigure& f, EuclidTarget target,
                         int value, bool merge);

}  // namespace stym::ymseq
