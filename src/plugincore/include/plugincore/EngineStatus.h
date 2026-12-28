// STYM2149 — plugincore: engine status for the interface (voice LEDs, note, followed envelope, oscilloscope)
// (formerly named "telemetry": these measurements go from the audio thread to the editor and stay on the machine, §10)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The prototype ran its engine in a Web Audio processor (an AudioWorklet) that posted messages named "st", "tp" and
// "pa" to its page; EngineStatus carries the same information from the audio thread to the editor, and the list below
// names the message each field replaces.
// Takes over the messages from the audio processor of the prototype to its page:
// - "st" (20 times per second): one LED per track that has an audible voice (non-zero level, neither muted nor
//   excluded by a solo; a switched-off track sounds only when played live); envelope of the most recent voice
//   of the focused track that is not fading (stage and level; without ADSR: sustain at full);
// - "tp": period of the last attacked note ("Note" readout and register monitor), and whether a voice still sounds
//   (the readout goes back to "-" when none does);
// - the Web Audio analyser (2048 samples): here the last samples of the main output, (left + right) / 2, like the
//   mono mix of the analyser, and half their difference;
// - the sequencer ("st" and "pa" messages: step played, pattern switched): playback, MIDI clock received,
//   pattern played and pending, step, Song entry, tempo; step played in the arpeggio table ("st": astep);
// - the meters and oscilloscopes of the Mixer ("st": pk, opk, scope): peak of each track (Engine::takeMeters)
//   and of the left and right outputs since the previous publication, last 128 points of the oscilloscope of each
//   track; the DMA slots played; the instrument chosen by Program Change for each track.
// The audio thread captures after each block and publishes at 30 Hz (the editor's rate) through a triple buffer.
#pragma once
#include <atomic>
#include <array>
#include <bitset>
#include <cstdint>

#include "plugincore/Parameters.h"
#include "plugincore/TripleBuffer.h"
#include "ymengine/Engine.h"
#include "ymio/Sndh.h"

namespace stym::plugin {

// Samples of the main output's oscilloscope (the size of the Web Audio analyser)
inline constexpr int kScopeSamples = 2048;
// Points of each track's oscilloscope in the Mixer.
inline constexpr int kTrackScopePoints = ymengine::Engine::kScopePoints;
inline constexpr int kEnvPoints = 16;  // ADSR points published at most

// ADSR position of one sounding voice.
struct EnvPoint {
    int8_t stage = -1;  // -1: none; 1 attack, 2 decay, 3 sustain, 4 release
    float level = 0;    // ADSR level of the voice at the end of the block (1: full)
    bool operator==(const EnvPoint&) const = default;
};

// One publication, about 30 per second: written by the audio thread into the triple buffer, read by the editor.
struct EngineStatus {
    uint64_t serial = 0;                 // publication number
    std::array<bool, kTracks> active{};  // voice LEDs
    uint64_t noteSerial = 0;             // changes at each new attacked note
    uint16_t notePeriod = 0;             // period of that note (TP)
    bool noteSounding = false;           // a voice sounds; none: the Note readout shows "-"
    // ADSR of each voice sounding on the focused track, its echo repeats left out, the newest first; envCount of
    // them, the rest at their default (one point per note on the curve; the newest alone on a monophonic
    // track).
    std::array<EnvPoint, kEnvPoints> env{};
    uint8_t envCount = 0;  // valid entries of env
    std::array<float, kScopeSamples> scope{};  // from oldest to most recent
    // Half the difference of the right and left outputs around scope (their mean), in the same order: left =
    // scope − scopeSide, right = scope + scopeSide; zero for a mono output (the oscilloscope's left and right halves,
    // Indus, 29/10/2026 10:54).
    std::array<float, kScopeSamples> scopeSide{};
    ymengine::Engine::SeqStatus seq;     // sequencer
    int8_t arpStep = -1;                 // step of the arpeggio table played (Arpeggiator window: astep), -1 otherwise
    // Steps of the focused track's Modulation table that its newest note plays: the table's, NSE's and
    // VOL's (the same unless they run on their own), -1 without one; and whether its release part plays.
    int16_t ornStep = -1, ornNoiseStep = -1, ornVolStep = -1;
    bool ornRelease = false;
    // What that note plays: its instrument (0: the track's sound), the pitch table of the bank (0: none) and
    // its step (-1: none). The window draws the playhead only on the table it shows.
    uint16_t ornIns = 0;
    uint8_t ornBank = 0;
    int16_t ornBankStep = -1;
    std::array<float, kTracks> peak{};   // peak of each track (1 = a single channel at the highest level)
    std::array<float, 2> outPeak{};      // peak of the left and right outputs (after the main volume)
    std::array<std::array<float, kTrackScopePoints>, kTracks> trackScope{};  // from oldest to most recent
    // A stereo DMA sample: peak is its left side's, peakR its right side's (the same as peak for the other
    // voices); trackSide, half the difference of the right and left sides around trackScope (their mean), in the
    // same order: left = trackScope − trackSide, right = trackScope + trackSide.
    std::array<float, kTracks> peakR{};
    std::array<std::array<float, kTrackScopePoints>, kTracks> trackSide{};
    // The track that Driver::focusScope asked for at the host rate (-1: none), its last kScopeSamples samples
    // oldest first, at sampleRate: the spectrum analyser's whole range when its source is that track.
    int8_t trackFullOf = -1;
    std::array<float, kScopeSamples> trackFull{};
    // Gains of each track's panning (left, right; constant power, cos and sin of (pan + 1) × π/4): the Mixer shows a
    // panned track's left and right outputs, its peaks and oscilloscope multiplied by them.
    std::array<float, kTracks> panL{}, panR{};
    // Deepest gain reduction of the compressor of each track's effects and of the Master effects since the previous
    // publication, in dB (0 or less).
    std::array<float, kTracks> reduction{};
    float masterReduction = 0;  // the Master effects' compressor, dB (0 or less)
    // peaks before and after each track's effects since the previous publication, and the tracks whose
    // effects an FX cell of the Piano Roll plays now (bit = track).
    std::array<float, kTracks> fxIn{}, fxOut{};
    uint64_t fxCells = 0;  // bit n: track n's effects are played by an FX cell now
    // peaks before and after Master FX (its inserts, the returns and the mastering stage) and the deepest gain
    // reduction of the final limiter and of the three bands of the multiband compressor since the previous
    // publication (dB, 0 or less).
    float masterIn = 0, masterOut = 0, limiterReduction = 0;
    std::array<float, ymengine::kMultiBands> bandReduction{};
    uint32_t sampleRate = 0;  // of scope and scopeSide: the output's (Master FX's analyser); 0 before prepare
    // STE DMA sound: bank slots played by a voice or by the preview (bit k: slot k).
    std::bitset<ymengine::kDmaSlotsMax> dmaSlots;
    // Slots previewed by the Play buttons of the Digidrums and DMA windows (-1: none); a looping preview lights
    // its Play button, whose click stops it.
    int16_t digiPreview = -1, dmaPreview = -1;
    double digiPreviewFrame = -1, dmaPreviewFrame = -1;  // the frame they play (the SAMPLE EDITOR)
    std::array<uint8_t, kTracks> program{};  // instrument chosen by Program Change (0: the track's sound)
    // Notes played live that the sequencer cut (Engine::manualCuts): a counter per MIDI note; when one moves,
    // the interface lets go of that key.
    std::array<uint8_t, 128> manualCut{};
    // The STE's DMA sound alone of what the YM/MOD Player plays (Indus, 12/11/2026 00:50), oldest first: an
    // SNDH's, kScopeSamples samples as `scope` (dmaPoints = kScopeSamples); a project's DMA tracks summed, the Mixer's
    // kTrackScopePoints points at 6 kHz (dmaPoints = kTrackScopePoints); dmaPoints 0: none.
    std::array<float, kScopeSamples> dmaScope{}, dmaSide{};
    int dmaPoints = 0;
    // Loudness of the main output (EBU R128 / ITU-R BS.1770, the Master's LUFS of the Mixer): momentary
    // (400 ms), short-term (3 s) and integrated since the last reset (gated), in LUFS; kLufsSilent below -70 LUFS.
    float lufsM = -200, lufsS = -200, lufsI = -200;
};
inline constexpr float kLufsSilent = -200;  // LUFS value shown for silence (below -70 LUFS)

// Loudness after ITU-R BS.1770-4 (EBU R128): K-weighting (a high shelf and a high pass, the coefficients of the
// standard at 48 kHz designed again for the rate), mean squares of 100 ms blocks; momentary over the last 4,
// short-term over the last 30, integrated over every 400 ms block since the reset with the absolute gate (-70 LUFS)
// and the relative one (-10 LU), kept as a histogram of 0.1 LU steps (each step its count and its energy). Audio
// thread.
class LoudnessMeter {
public:
    // Audio thread stopped: designs the K-weighting filters for the rate and clears the history.
    void prepare(uint32_t sampleRate) noexcept;
    // Audio thread: n samples of the output (right may equal left)
    void add(const float* left, const float* right, uint32_t n) noexcept;
    // Loudness in LUFS (kLufsSilent for silence): momentary over 400 ms, short-term over 3 s.
    float momentary() const noexcept { return loudness(sum(4) / 4); }
    float shortTerm() const noexcept { return loudness(sum(30) / 30); }
    float integrated() const noexcept;
    void resetIntegrated() noexcept;  // clears the integrated history (histogram)
    // Adds another meter's integrated history to this one's (an album's loudness).
    void merge(const LoudnessMeter& other) noexcept;

private:
    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double run(double x, double& z1, double& z2) const noexcept {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    static float loudness(double meanSquare) noexcept;
    double sum(int blocks) const noexcept;
    static constexpr int kRing = 30, kBins = 750;  // 3 s of 100 ms blocks; -70 to +5 LUFS in 0.1 LU
    Biquad shelf_, pass_;  // K-weighting: the high shelf, then the high pass
    std::array<double, 4> zl_{}, zr_{};  // filter states of the left and right channels (two biquads, two each)
    uint32_t blockLen_ = 4800, inBlock_ = 0;  // samples per 100 ms block, samples in the current one
    double acc_ = 0;  // sum of squares of the current block
    std::array<double, kRing> ring_{};  // mean squares of the last 30 blocks
    int ringPos_ = 0, filled_ = 0;  // next slot of ring_, valid blocks in it
    std::array<uint32_t, kBins> hist_{};  // integrated: count of 400 ms blocks per 0.1 LU bin
    std::array<double, kBins> histE_{};  // integrated: their summed energy per bin
};

// The tracks' peaks and pans of what the YM/MOD Player plays (Indus, 05/11/2026 20:20), gathered by the Driver
// on the audio thread since the previous publication; while it is heard, they take the place of the engine's in the
// Mixer's meters. A tune's channels A, B and C are tracks 1 to 3; a project's tracks keep their numbers.
struct PlayerMeters {
    std::array<float, kTracks> peak{}, peakR{}, panL{}, panR{};
    bool heard = false;  // the Player was heard since the last publication
    // The tracks' oscilloscopes of what it plays (Indus, 06/12/2026 05:14), as the engine's (ymengine::Engine::
    // TrackMeters scope, side and scopePos): a tune's channels A, B and C on tracks 1 to 3, a project's tracks on
    // theirs. Written at each render while it plays; `scopes` false: none (the engine's stay).
    std::array<std::array<float, kTrackScopePoints>, kTracks> scope{}, side{};
    uint32_t scopePos = 0;
    bool scopes = false;
    int scopeFrom = 0;  // what wrote them last: 1 a tune (tracks 1 to 3 only), 2 a project
    // The STE's DMA sound alone, kept from one publication to the next: a tune's as its SndhPlayer adds it
    // (`tap`, a ring over dmaMid and dmaSide, × dmaGain, the tune's output law), or a project's DMA tracks summed
    // (dmaMid and dmaSide's first kTrackScopePoints points, oldest first). dmaPoints as EngineStatus's.
    std::array<float, kScopeSamples> dmaMid{}, dmaSide{};
    ymio::DacTap tap;
    float dmaGain = 1;
    int dmaPoints = 0;
    // Clears the DMA oscilloscope (a new tune). reset(): the peaks, after each publication.
    void clearDma() noexcept {
        dmaMid.fill(0);
        dmaSide.fill(0);
        tap.pos = 0;
    }
    void reset() noexcept {
        peak.fill(0);
        peakR.fill(0);
        heard = false;
        scopes = false;
    }
};

// Owned by the processor: capture() on the audio thread, update() and latest() on the editor's thread.
class EngineStatusTap {
public:
    // Audio thread stopped: one publication every sampleRate / 30 samples; scope and peaks cleared.
    void prepare(uint32_t sampleRate) noexcept;

    // Audio thread, after rendering a block: `left` and `right` are the main output. Reads the engine meters (and
    // resets its peaks) at each publication; those of `player` instead of the peaks while it was heard (then resets
    // it).
    void capture(ymengine::Engine& engine, const ParamValues& values, const float* left, const float* right,
                 uint32_t n, PlayerMeters* player = nullptr) noexcept;

    // Reading thread: true if a new engine status has arrived (read in latest()).
    bool update() noexcept { return buffer_.update(); }
    const EngineStatus& latest() const noexcept { return buffer_.front(); }

    // The live output for the oscilloscope (Indus, 04/12/2026 21:55, « En plugin, l'affichage de
    // l'oscilloscope n'est [pas] fluide »). A status comes at the end of a block of the host, every 1/30 s at best:
    // with blocks of 1024 samples or more, some frames of the editor got none and others skipped one. Every sample
    // of the main output also goes to this ring (mid and side, as EngineStatus::scope), which the editor reads at the
    // pace of its clock (LiveScope). One writer, the audio thread; one reader, the editor's thread.
    static constexpr uint32_t kLiveRing = 1u << 15;
    uint64_t liveWritten() const noexcept { return liveWritten_.load(std::memory_order_acquire); }  // samples so far
    uint32_t liveBlock() const noexcept { return liveBlock_.load(std::memory_order_relaxed); }  // longest block
    uint32_t liveRate() const noexcept { return liveRate_.load(std::memory_order_relaxed); }
    // Samples [end − n, end) of the ring into mid and side (n ≤ kScopeSamples, end ≤ liveWritten()); zeros before
    // the first sample.
    void readLive(uint64_t end, float* mid, float* side, uint32_t n) const noexcept;

private:
    // Fills buffer_.back() and publishes it; called by capture() every period_ samples.
    void publish(ymengine::Engine& engine, const ParamValues& values, PlayerMeters* player) noexcept;

    TripleBuffer<EngineStatus> buffer_;
    std::array<float, kScopeSamples> ring_{};  // last samples of the mono mix; ringPos_ is the oldest
    std::array<float, kScopeSamples> sideRing_{};  // (right − left) / 2 of the same samples
    uint32_t ringPos_ = 0;
    uint32_t period_ = 1600, elapsed_ = 0;     // samples between publications, samples since the last one
    uint32_t rate_ = 0;                        // the output's sample rate
    // Publication count; note count; attack rank + 1 of the newest note seen (0: none).
    uint64_t serial_ = 0, noteSerial_ = 0, lastAge_ = 0;
    uint16_t notePeriod_ = 0;  // period of the last attacked note
    std::array<float, 2> outPeak_{};  // left and right output peaks since the last publication
    ymengine::Engine::TrackMeters meters_;  // scratch for Engine::takeMeters (no allocation)
    LoudnessMeter loudness_;  // the Master's LUFS in the Mixer

public:
    // Message thread: the integrated loudness starts again (a click on the Master's LUFS), at the next publication.
    void resetLoudness() noexcept { lufsReset_.store(true, std::memory_order_release); }

private:
    std::atomic<bool> lufsReset_{false};  // set by resetLoudness, taken by the audio thread
    std::array<std::atomic<float>, kLiveRing> liveMid_{}, liveSide_{};
    std::atomic<uint64_t> liveWritten_{0};
    std::atomic<uint32_t> liveBlock_{0}, liveRate_{0};
};

// The editor's side of the live ring: a read head that moves on with the clock, the output's rate, kept
// one block (and 10 ms) behind what the audio thread has written, the gap closed little by little; scope and
// scopeSide of a status rewritten from it at each frame.
class LiveScope {
public:
    // At a frame (`nowMs`, the editor's clock): true if the window moved, then written to t.scope and t.scopeSide.
    // Moves the head to nowMs; true when the trace moved. refill: t is a new status, the trace written into it anyway.
    bool update(const EngineStatusTap& tap, double nowMs, EngineStatus& t, bool refill = false) noexcept;

private:
    double head_ = -1, atMs_ = 0;
    uint64_t end_ = 0;
};

}  // namespace stym::plugin
