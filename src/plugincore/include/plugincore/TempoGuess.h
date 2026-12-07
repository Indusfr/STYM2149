// STYM2149 — plugincore: tempo, resolution and time signature of an imported tune
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The import of a register tune (YM, SNDH, SC68) finds the length of its steps (guessRegisterGrid), not the beat they
// make: the patterns were cut in sixteenth notes and bars of 4/4 whatever the tune played. Here (Indus, 15/11/2026
// 11:36, option B of the decision card), five estimators vote on the length of a beat in frames:
// - Grid: the step that guessRegisterGrid finds, four to the beat (what the import assumed so far);
// - Accents: the periodicity of the tune's attacks, drums weighted 3 and bass notes 2 (registerAccents), by a comb on
//   their autocorrelation;
// - Repeats: what repeats in the frames (registerAccents' state), for the bar and the length of the tune's patterns
//   (it votes on the signature, not on the beat);
// - QmDsp: qm-dsp's TempoTrackV2 (Davies & Plumbley) on the audio render, and its DownBeat for the first beat of the
//   bars;
// - MiniBpm: MiniBPM's estimate on the same audio.
// The votes that are a whole or simple ratio apart (×2, ×3, ×3/2...) support each other in part; the beat kept is the
// hypothesis with the most support, times a prior on the tempo (around 120 BPM) and on how it falls on the grid
// (a whole number of steps to the beat). Below kTempoConfidenceMin, the guess is not used: the import keeps 1/16 and
// 4/4 as before.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "plugincore/RegisterImport.h"

namespace stym::plugin {

struct YmTune;

// The five estimators of the file comment, in vote order.
enum class TempoEstimator : uint8_t { Grid, Accents, Repeats, QmDsp, MiniBpm };
inline constexpr int kTempoEstimators = 5;
// Short name for the bench and the logs ("Grid", "Accents"...).
std::string_view tempoEstimatorName(TempoEstimator e) noexcept;

// Confidence (0-100) below which the import does not use the guess.
inline constexpr int kTempoConfidenceMin = 60;

// One vote: a length of the beat, in frames of the tune, and its weight (the estimator's, times how sure it is).
struct TempoVote {
    TempoEstimator from = TempoEstimator::Grid;
    double framesPerBeat = 0;
    double weight = 0;
};

// A reading of the tune: its beat in frames, the steps of the grid in it, the resolution and signature that follow.
struct TempoReading {
    double framesPerBeat = 0;
    double bpm = 0;          // quarter notes per minute
    int stepsPerBeat = 4;    // steps of the grid in a beat (the signature's beat: a dotted quarter in 6/8)
    int resolution = 2;      // ymseq::kResolutions index (steps per quarter note)
    int sigNum = 4, sigDen = 4;
    int barSteps = 16;       // steps in a bar
    double score = 0;        // its share of the support (0-1)
};

// Result of guessTempo: the best reading, its alternatives, the confidence and the details of the vote.
struct TempoGuess {
    TempoReading best;
    std::vector<TempoReading> alternatives;  // the next readings, best first (half or double time, another bar)
    int confidence = 0;      // 0-100
    // Confident enough for the import to apply it.
    bool use() const noexcept { return confidence >= kTempoConfidenceMin; }
    RegisterGrid grid;       // the grid of the import: the notes' own, or the beat kept cut into stepsPerBeat steps
    int downbeatStep = 0;    // step of the grid (0 to barSteps - 1) where the bars start
    int patternSteps = 0;    // length of the tune's own patterns in steps, found by its repeats (0: none)
    std::vector<TempoVote> votes;  // every vote cast, for the bench
    // Each estimator's own reading, for the bench (0: it did not vote): beat in frames, beats in a bar.
    std::array<double, kTempoEstimators> beatOf{};
    std::array<int, kTempoEstimators> barOf{};
};

// Mono audio of a tune from its first frame, for the estimators that listen.
struct TempoAudio {
    std::vector<float> samples;  // mono, -1 to 1
    double rate = 44100;  // samples per second
};
// The first `seconds` of a subsong played as the YM Player plays it (any format it reads), at 44.1 kHz. Allocates;
// message thread or a worker.
TempoAudio renderTempoAudio(const std::shared_ptr<const YmTune>& tune, int subsong, double seconds);
// Seconds rendered for the guess.
inline constexpr double kTempoAudioSeconds = 90;

// The guess: `grid` as guessRegisterGrid found it; `audio` (optional) for QmDsp and MiniBpm.
// Pure computation on the frames and audio given (qm-dsp's tracker runs for seconds on 90 s of audio): message thread
// during an import, or a worker; allocates.
TempoGuess guessTempo(const RegisterTune& t, const RegisterGrid& grid, const TempoAudio* audio = nullptr);

}  // namespace stym::plugin
