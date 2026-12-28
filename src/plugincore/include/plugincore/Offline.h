// STYM2149 — plugincore: offline render of the exports (STYM2149_SPEC.md §8)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A second instance of the driver (Driver), never the audio thread's, plays the project copied at the time of the
// export: the current pattern once, or the Song from its first entry to its end (tempo of each block, swing,
// groove, Ticks mode, Loop jumps unrolled, stop at the last entry). Settings forced for this: internal clock (Free
// run, at the free tempo of the project), loop off, Song mode according to the source; the driver mutes the
// metronome outside real time. With the arpeggio on the MIDI clock, pulses are produced at the tempo played
// (24 per quarter note), for lack of an external clock.
// The render stops dead at the sample where the sequencer stops; the audio exports add the resampling delay
// to it (renderRaw), so that the file starts and ends with the music. The sequencer log (Engine::SeqLogRecord) of
// each rendered chunk is kept for the exports that read it (MIDI).
// To be used from a single thread, the export job's (allocations at construction, and in the first advance()).
// Exception: the YM Player's File > Play of a project builds an OfflineRender on the message thread and hands
// it to the audio thread (Driver::ymLoadProject), which then calls render(), songStep(), restart(), restartAtLoop(),
// setTempoScale() and setVblReplay() without allocating (the log is reserved at construction); the message thread
// destroys it after it is retired.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "ymengine/Engine.h"

namespace stym::plugin {

// Defined in Driver.h and State.h; held by pointer so that this header stays light.
class Driver;
struct Snapshot;
struct MidiEvent;

// Maximum length rendered by an export: one hour (a longer Song is cut, and the export reports it).
inline constexpr double kOfflineMaxSeconds = 3600;

// One export render: owns its driver and the snapshot it plays (see above).
class OfflineRender {
public:
    enum class Source : uint8_t { Pattern, Song };  // the current pattern once, or the whole Song
    static constexpr uint32_t kChunk = 1024;  // maximum samples rendered per call

    // `trackOutputs`: separate track outputs to prepare (bit n = track n), as in Driver::Setup; a rate below 8000 Hz
    // is raised to 8000 Hz.
    OfflineRender(Source source, uint32_t sampleRate, const ParamValues& values, const NonParamState& extras,
                  uint64_t trackOutputs = 0);
    ~OfflineRender();
    OfflineRender(const OfflineRender&) = delete;
    OfflineRender& operator=(const OfflineRender&) = delete;

    // Renders at most min(n, kChunk) samples into `out`; returns the number of valid samples (0: finished). The
    // chunk where the sequencer stops is cut at that sample.
    uint32_t render(const ymengine::Outputs& out, uint32_t n);
    // Like render(), without keeping the sound (exports that only read the log).
    uint32_t advance(uint32_t n);
    // Raw render, to compensate the resampling delay (audio exports): min(n, kChunk) samples, without a cut; the
    // sequencer stop is only noted (stopSample). A compensated output is then the interval
    // [latencySamples(), stopSample() + latencySamples()) of the raw render. Do not mix with render() in one render.
    uint32_t renderRaw(const ymengine::Outputs& out, uint32_t n);
    // Sample (since the start) where the sequencer stopped, -1 while it plays.
    int64_t stopSample() const noexcept { return stop_; }
    bool finished() const noexcept { return finished_; }  // the sequencer stopped and the last chunk was rendered
    uint64_t position() const noexcept { return position_; }  // samples rendered since the start
    uint32_t sampleRate() const noexcept { return rate_; }  // Hz, after the 8000 Hz floor
    // Register r (0 to 13) of the first chip after the last render (register monitor of the YM Player).
    uint8_t reg(unsigned r) const noexcept;
    // Register r of chip `chip` (0 the first), and the chips of the project's mode, 1 outside the Authentic modes
    // (Multi-PSG's VOICES in the Player view).
    uint8_t reg(int chip, unsigned r) const noexcept;
    int chips() const noexcept;
    // The engine that plays, between two renders (the DMA tracks in the YM/MOD Player's VOICES).
    ymengine::Engine& engine() noexcept;
    uint32_t latencySamples() const noexcept;  // resampling delay of the output chain, in samples
    // Capture of the registers of the chip in 3-channel mode (register exports): one frame per replay tick
    // from the start (Engine::startCapture), written into `frames` which the caller keeps alive, with the DMA sound
    // of the STE machine in `dma` if it is not empty; `chip` k: chip k + 1 of the Authentic modes. To be called
    // before the first render; false in the studio modes.
    bool startCapture(std::span<ymengine::RegisterFrame> frames, std::span<ymengine::DmaFrame> dma = {},
                      int chip = 0) noexcept;
    uint32_t capturedFrames() const noexcept;  // frames written so far by the capture
    uint32_t captureHz() const noexcept;  // replay rate of the captured frames, in Hz
    ymcore::MasterClock chipClock() const noexcept;  // the clock the chip runs at (num / den Hz)
    // YM Player. Song played: playable entries (jumps left out), and the one played, counted from 0 (-1:
    // the current pattern played, without a Song).
    int songEntries() const noexcept { return int(playable_.size()); }
    int songEntry() const noexcept;
    // Rewind and Fast Forward: playback from the start of the playable entry `d` entries after the one played (before
    // it if d < 0), the first at the most, nothing past the last. A Song played only.
    void songStep(int d) noexcept;
    // The Player's position slider (Indus, 24/12/2026 09:01): playback from step `step` (counted over its
    // repeats) of Song entry `entry`, at pass `pass` of the jump around it (Engine::seqLocate). A Song played only.
    void songLocate(int entry, int step, int pass) noexcept;
    // Loop: after the end, plays again from the start (the first entry of the Song, or the pattern).
    void restart() noexcept;
    // Loop from its loop point (Indus, 12/11/2026 01:00): after the end, plays again from the Song's restart
    // entry (a module's restart position, a tracker song's repeat step), as a tune plays its own loop; from the start
    // without one, or for a pattern. loopEntry: that entry among songEntries (0: the start; -1: no Song).
    void restartAtLoop() noexcept;
    int loopEntry() const noexcept;
    // Speed of the rows (the YM/MOD Player's Speed with Pitch Fixed): 1 at their tempo.
    void setTempoScale(double scale) noexcept;
    // VBL replay of the Player: a project at one of the VBLs of the ST (VBL frequency 50, 59.96 or 71.2 Hz)
    // plays at the VBL `preset` (0 to 2) instead, from the next render; -1: its own. 100 Hz, 200 Hz and Custom keep
    // theirs, as a replay on a timer.
    void setVblReplay(int preset) noexcept;
    // Sequencer log of the last chunk (samples counted since the start).
    std::span<const ymengine::Engine::SeqLogRecord> log() const noexcept { return log_; }
    // Settings played (after the forced settings).
    const ParamValues& values() const noexcept { return values_; }
    const NonParamState& extras() const noexcept;  // the state played (after the forced settings)
    // The Soft Clip at the end of each chunk (16 to 64 ch), on by default; off for the project the YM Player
    // plays, whose host applies it after its Output (review).
    void setSoftClip(bool on) noexcept { softClip_ = on; }
    bool softClips() const noexcept;  // the project's Soft Clip would apply (16 to 64 ch, Soft clip on)

private:
    // Renders one chunk through the driver, generating MIDI clock pulses when midiClock_ is set.
    void process(const ymengine::Outputs& out, uint32_t n);

    std::unique_ptr<Driver> driver_;  // the second driver, owned
    std::unique_ptr<Snapshot> snapshot_;  // the copy of the project it plays
    ParamValues values_{};
    int vblOwn_ = 0;  // the project's VBL frequency
    uint32_t rate_ = 48000;  // Hz
    uint64_t position_ = 0;  // samples rendered since the start
    // started_: Play sent; midiClock_: the arpeggio follows the MIDI clock, so pulses are produced here.
    bool started_ = false, finished_ = false, midiClock_ = false;
    bool softClip_ = true;  // setSoftClip
    bool muted_ = false;  // advance() called: the engine's sound muted (Engine::setOutputMuted)
    int64_t stop_ = -1;  // sample where the sequencer stopped, -1 while it plays
    double nextPulse_ = 0;  // next MIDI clock pulse (sample)
    std::vector<int> playable_;  // playable entries of the Song played (empty: a pattern played)
    int pending_ = -1;           // songStep() target not yet taken by the engine (ordinal in playable_)
    std::vector<ymengine::Engine::SeqLogRecord> log_;  // reserved at construction (no allocation while rendering)
    std::vector<float> left_, right_;  // advance(): sound rendered and dropped
    std::vector<MidiEvent> midi_;  // process(): 1 + kChunk events of a chunk, the first `count` written (O5)
};

// Length of a project as the YM Player plays it (Indus, 04/11/2026 20:53, a tracker module played): its Song
// from the first entry to its end, Loop jumps unrolled, or its current pattern once, rendered without keeping the sound
// at 8 kHz (about a hundred times faster than real time), off the audio thread. `frames`: one pass in frames of 50 Hz;
// `starts`: the frame where each playable entry of the Song (songEntries) is first reached. Nothing if `cancel` is set
// meanwhile or if the project lasts more than kOfflineMaxSeconds. ProjectLength: State.h (kept in the files).
// Called on the length worker thread (StymProcessor::measureProject); allocates. `song`: the Song (true) or the current
// pattern; `cancel` is polled between chunks.
std::optional<ProjectLength> measureProject(const ParamValues& values, const NonParamState& extras, bool song,
                                            const std::atomic<bool>& cancel);

}  // namespace stym::plugin
