// STYM2149 — plugincore: engine driver for the plugin (audio thread), without JUCE
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Receives at each block the parameter values, the MIDI events and the outputs, and drives the engine:
// - parameters: compared with the last applied ones, applied at the start of the block (track sound through
//   setTrack, mixer through setTrackMix, STE bass and treble through setBoardTone);
// - MIDI: Omni / Layer / per-channel routing, controllers of the prototype (CC 70-84, 7), mod wheel, pitch bend,
//   MIDI clock (Start, Stop, Continue and Song Position Pointer for the sequencer). A CC that changes a
//   parameter cuts the render at its sample and notifies the host. The DMA tracks follow the same
//   routing as the other tracks (their dedicated MIDI channel was dropped);
// - sequencer: commands from the interface (Play, Stop, pattern choice, preview of a step, kit audition), host
//   transport (Host sync) given at each render segment, patterns and Song published with the non-automatable
//   settings;
// - voice mode change: panic fade, then the new mode (the voices do not survive the change);
// - clock, chain or resampling change: the engine must be prepared again (allocations). The audio thread requests
//   it, the message thread prepares it (service()), the audio thread fades then switches over. Outside real time
//   (offline render), the preparation is done at once, at the same sample on each render;
// - non-automatable settings: frozen copies published by the message thread (publish());
// - register recorder: take armed by the message thread, started and stopped by the audio thread at the
//   start of a block according to playback, handed back to the message thread;
// - YM Player: playback prepared by the message thread (YmPlayback, or for a project a second
//   driver, OfflineRender), played by the audio thread instead of the engine output, which keeps running
//   without being heard.
// Audio thread: process() does not allocate, lock or free anything (Mailbox), except outside real time.
#pragma once
#include <algorithm>
#include <cmath>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "plugincore/EngineStatus.h"
#include "plugincore/Mailbox.h"
#include "plugincore/MonitorSpeaker.h"
#include "plugincore/Mapping.h"
#include "plugincore/Parameters.h"
#include "plugincore/Recorder.h"
#include "plugincore/State.h"
#include "plugincore/YmTune.h"
#include "ymcore/SincResampler.h"
#include "ymengine/Engine.h"

namespace stym::plugin {

class OfflineRender;

// Commands from the interface to the sequencer, played in their place among the events (data: see each command).
enum class UiCommand : uint8_t {
    None,
    SeqPlay,     // Play (no effect in Host sync); data[0] | data[1] << 8: 0, or the step + 1 to start from;
                 // data[2] bit 0: from the Song entry data[0] | data[1] << 8 instead, in Song mode
    SeqStop,     // Stop (no effect in Host sync)
    SeqSelect,   // data[0]: pattern (when stopped at once, when playing at the end of the loop)
    SeqPreview,  // preview of a grid note: data[0] track, data[1] note, data[2] accent (0-127)
    SeqSongJump, // jump to a Song entry: data[0] | data[1] << 8
    DrumPreview, // audition of an instrument of the Chipdrum kit (Audition): data[0] slot (0-7)
    DmaPreview,  // preview of a slot of the DMA bank: data[0] slot, data[1] bit 0: stop, bit 1:
                 // through the Microwire's bass and treble; data[2] the note + 1, 0 at the slot's rate
    DigiPreview, // preview of a Digidrum slot (editor): data[0] slot (0-7), data[1] 1: stop
    KeysOff,     // a MIDI input is gone (standalone): the keys it held are released
    SeqLoopSteps,  // steps played in a loop: data[0] first, data[1] last (data[0] > data[1]: no loop)
    Session,       // Session view: data[0] track (255 all, 254 back to the arrangement), data[1] | data[2] << 8
                   // the pattern + 1 launched at the next loop (0: the track stops); bit 7 of data[2]: launched with
                   // Alt, its curves the other way
    PreviewIns,    // the next SeqPreview plays instrument data[0] | data[1] << 8 (1 to 4096; 0 the track's sound):
                   // Alt+click in the Instruments window
    LocateStep,    // the step of the next SeqLocate, data[0] | data[1] << 8 | data[2] << 16: counted over the
                   // entry's repeats, up to 65535 × 256, on 24 bits
    SeqLocate,     // playback taken to Song entry data[0] | data[1] << 8, at the step of LocateStep, data[2]
                   // the pass of a jump's section it is in
    DrumPad,       // drum pad data[0] (0-15) hit at velocity data[1], released at 0, as on the Drum pads channel: a
                   // grid's pads
    SeqPause,      // data[0] 1: pause the playback (the notes cut, the position kept), 0: take it up
    PreviewFrom,   // first frame of the next SamplePreview, data[0] | data[1] << 8 | data[2] << 16
    PreviewTo,     // the frame after its last one, the same way
    SamplePreview, // frames PreviewFrom to PreviewTo of slot data[0]; data[1] bit 0 DMA (otherwise a Digidrum), bit 1
                   // in a loop, bit 2 a Digidrum's 8-bit source, bit 3 from 200 ms before its end (the SAMPLE
                   // EDITOR's Listen)
    ListenTable,   // the notes played on track data[0] take pitch table data[1] of the bank, 0: none (the Modulation
                   // window's Listen)
    ControllerMidi,  // data: a MIDI message of a controller's port played as a keyboard, as from a MIDI input (its
                     // channel, MPE, curves; Indus, 14/12/2026 01:30); the processor makes it a MIDI event
};

// One event of a block, given to process() in time order: a host MIDI message, a note or CC from the editor
// (`screen`), or an interface command (`command`). The processor builds them on the audio thread.
struct MidiEvent {
    uint32_t offset = 0;  // sample in the block
    uint8_t size = 0;     // 1 to 3 bytes (longer messages, SysEx included, are ignored)
    std::array<uint8_t, 3> data{};
    // Event from the interface (on-screen keyboard and pads): the notes go to the track played from the keyboard
    // (focused track, or all active tracks in Layer) whatever the MIDI routing; CC 120 cuts manual play (manOff of
    // the prototype, generator change), CC 123 is the panic (Esc).
    bool screen = false;
    UiCommand command = UiCommand::None;  // interface command (data: its arguments), otherwise a MIDI message
};

// Non-automatable settings seen by the audio thread: frozen copy and version of the kit (the number changes when the
// kit changes, so that it is computed again only then). The samples need no version: the engine reads the bytes of the
// copy (SharedSamples), and a sample changed is a new buffer.
struct Snapshot {
    NonParamState state;
    uint64_t kitVersion = 0;
    // Patterns and Song played (fillSequence of state.seq); the engine reads them while this copy is the current one.
    ymengine::SeqData seq;
    // Changes when the engine must take state.seq.current as its pattern (state reloaded, preparation).
    uint64_t patternSerial = 0;
    // Instruments played: filled by the driver from state.instruments when it receives the copy. On the heap
    // (4096 instruments).
    // Not allocated until the driver fills it (copyOf, which gives it its own): until then it reads as default
    // instruments, without the 4096 of them zero-filled at each snapshot made (optimisation review 27/11/2026, OA16).
    using Instruments = HeapArray<ymengine::Instrument, ymengine::kInstruments>;
    Instruments instruments{Instruments::kDeferred};
    ymengine::Instrument audition;  // state.audition as the engine plays it
    // The Song's time line for its automation curves, filled by the driver with the instruments: the step
    // where each entry starts (its first repeat) and its length in steps, as the Sequencer window draws them.
    // autoStart on 64 bits: 256 steps × 65535 repeats per entry overflow an int after about 128 entries (review
    // 22/11/2026, R43).
    std::vector<int64_t> autoStart;
    std::vector<int> autoLen;
    // Session: where each pattern's first Song entry starts on that time line, -1 a pattern the Song does not
    // play: a clip plays the curves from there.
    std::array<int64_t, ymseq::kPatterns> patternStart{};
};

// Parameter changes coming from MIDI (CCs of the prototype), to pass on to the host. Called on the audio thread.
class ParamListener {
public:
    virtual ~ParamListener() = default;
    // `index`: paramIndex of the parameter; `plainValue`: its new value in table units, already clamped. Must not
    // block or allocate (called from process()); the processor queues it for the message thread.
    virtual void parameterChangedByMidi(int index, float plainValue) noexcept = 0;
};

// One per plugin instance, owned by the processor; OfflineRender owns a second one for the exports. Each function
// below says on which thread it runs.
class Driver {
public:
    // Settings of prepare(): host rate (Hz) and separate outputs.
    struct Setup {
        uint32_t sampleRate = 48000;
        uint64_t trackOutputs = 0;  // separate outputs prepared (bit n = track n)
    };

    Driver();
    ~Driver();
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    // Before prepare: sequencer clock forced, whatever the Clock selector (offline render: Free run, with no MIDI
    // clock to follow).
    void fixSeqClock(ymengine::SeqClock clock) noexcept { fixedSeqClock_ = clock; }
    // Speed of the sequencer's rows (Engine::setTempoScale), kept for the engines built later. The thread that
    // renders.
    void setTempoScale(double scale) noexcept;
    // Message thread, audio thread stopped: prepares the engine (allocations) and applies all the settings.
    void prepare(const Setup& setup, const ParamValues& values, const Snapshot& snapshot);
    // Message thread: prepare() has run. The engine slot itself belongs to the audio thread, which replaces it on
    // an engine swap, so this flag is read instead.
    bool prepared() const noexcept { return prepared_.load(std::memory_order_acquire); }
    // Message thread: new copy of the non-automatable settings, taken at the start of a coming block.
    void publish(const Snapshot& snapshot);
    // Audio thread, before process(): host transport at the start of the block (Host sync).
    void setHostTransport(const ymengine::Engine::HostTransport& t) noexcept { host_ = t; }
    // Message thread, regularly: prepares the engine requested by the audio thread and destroys the returned objects.
    void service(const ParamValues& values);
    // Any thread: resampling delay of the current engine, to report to the host.
    uint32_t latencySamples() const noexcept { return latency_.load(std::memory_order_relaxed); }

    // Audio thread. `values` is updated by the CCs that change a parameter (listener notified). `offline`: render
    // outside real time (AudioProcessor::isNonRealtime).
    void process(ParamValues& values, std::span<const MidiEvent> midi, const ymengine::Outputs& out, uint32_t n,
                 bool offline, ParamListener* listener) noexcept;

    // Register recorder. Message thread: arms a take on chip `chip` (0 to 15 in the Authentic modes;
    // buffer of kRecorderMaxFrames frames allocated here); false if a take is already armed, running or not yet
    // collected. The audio thread starts it at the start of the first block where the host plays (or the sequencer,
    // without host transport), in an Authentic mode that has this chip, and stops it at the start of the block where playback
    // stopped, when the buffer is full, when the mode or the engine changes, or on disarmRecorder(): one take per
    // arming.
    bool armRecorder(int chip);
    // Message thread: a take not yet seen by the audio thread is dropped at once; otherwise the audio thread stops it
    // at its next block and hands it back (takeRecording).
    void disarmRecorder();
    // Message thread: finished take, nullptr otherwise (disarmed before starting: without frames).
    std::unique_ptr<RegisterTake> takeRecording();
    // Armed: waiting for playback to start; Rolling: frames being captured.
    enum class RecorderState : uint8_t { Idle, Armed, Rolling };
    // Any thread: recorder state, chip and frames of the armed or running take.
    RecorderState recorderState() const noexcept { return RecorderState(recState_.load(std::memory_order_acquire)); }
    int recorderChip() const noexcept { return recChip_.load(std::memory_order_relaxed); }
    uint32_t recordedFrames() const noexcept { return recFrames_.load(std::memory_order_relaxed); }

    // YM Player. Message thread: tune loaded (stopped, at the default subsong), play and stop
    // (playback resumes where it stopped), back to the start with playback (Rewind), subsong of an SNDH (back to its
    // start), close. Like the prototype (ymplay), each start of playback releases manual play and the sequencer
    // notes; during playback, the main output is the tune's (separate outputs silent). A change of chain, resampling
    // or rate prepares a new chip that resumes playback where it is.
    void ymLoad(std::shared_ptr<const YmTune> tune);
    // Without a gap (Indus, 24/12/2026 09:26): the next title (a tune and its subsong) built now and queued;
    // when the tune heard ends (without Loop), it plays from the next sample, in the same block, and becomes the tune
    // loaded (ymSync, by the message thread's next call). Dropped by ymUnqueue and by any other post (a load, a seek,
    // a subsong, a speed). ymSwitches: how many times the audio thread switched so (the host's count of loads).
    void ymQueue(std::shared_ptr<const YmTune> tune, int subsong);
    void ymUnqueue() noexcept;
    bool ymSync();  // true: the switch taken now
    void adoptQueued() noexcept;  // the title queued as the tune loaded (ymSync, ymUnqueue)
    bool ymQueued() const noexcept { return ymQueuedTune_ != nullptr; }
    uint32_t ymSwitches() const noexcept { return ymSwitches_.load(std::memory_order_acquire); }
    // A project played in place of a tune: a second driver (OfflineRender) plays it from the start of its Song
    // (`song`) or of its current pattern, in stereo with its own settings, and stops at the end, where Play starts it
    // again; the project of this driver is untouched. Position counted in frames of 1/50 s, length unknown.
    struct PlayerProject {
        ParamValues values = defaultValues();
        NonParamState extras;
        bool song = false;
        std::string name;  // name line of the YM PLAYER window
        PlayerFileTags tags;  // for the tags of its export
        std::optional<ProjectLength> length;  // the one its file holds, kept when it is given back (O1)
    };
    void ymLoadProject(std::shared_ptr<const PlayerProject> project);
    // Cross-fade of the playlist (Indus, 04/11/2026 20:33), message thread: the next ymLoad, ymLoadProject or
    // ymRewind fades over `seconds` from the playback heard, if one plays (it goes on under the new one, its
    // gain going down as the new one's goes up, on equal-power curves); 0: none.
    void ymCrossfade(double seconds) noexcept { ymNextFade_ = std::max(0.0, seconds); }
    // Fade out/in of the playlist (Indus, 12/11/2026 00:52), any thread: what plays now fades out to silence
    // over `seconds` (ymFadeOut); the next playback loaded fades in from silence over `seconds` (ymFadeIn). Linear
    // gains after the volume; a stop, a rewind, a seek, a step or another load without ymFadeIn bring the gain back to
    // 1. Not on the exports.
    void ymFadeOut(double seconds) noexcept {
        ymFadeOutReq_.store(std::max<uint32_t>(1, uint32_t(std::lround(std::max(0.0, seconds) * setup_.sampleRate))),
                            std::memory_order_release);
    }
    // The frame (of 50 Hz) where the project played first reaches its loop point (ProjectLength::loopFrame),
    // any thread, once measured: the position shown after Loop takes it back there.
    void ymProjectLoopFrame(uint32_t frame) noexcept { ymLoopBase_.store(frame, std::memory_order_relaxed); }
    void ymFadeIn(double seconds) noexcept {
        ymFadeInReq_.store(std::max<uint32_t>(1, uint32_t(std::lround(std::max(0.0, seconds) * setup_.sampleRate))),
                           std::memory_order_release);
    }
    // Volume of the player's playback (Indus, 04/11/2026 21:15), any thread: a gain from 0 to 1 on what the
    // player plays, not on its exports; changes ramp over a block.
    // Audio thread, after the oscilloscope and the meters have taken the block: the YM Player's Volume, Mute
    // and monitor speaker on the sound of the block that process() rendered.
    void finishYm(const ymengine::Outputs& out, uint32_t n) noexcept;
    void ymVolume(float gain) noexcept { ymVolume_.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_relaxed); }
    // Normalize of the Player (Indus, 18/12/2026 15:25), any thread: the gain of the title played (1/16 to 4,
    // -24 to +12 dB), after the volume; a new one glides to it over about 0.3 s. Not on its exports.
    void ymNormalize(float gain) noexcept {
        ymNormalize_.store(std::clamp(gain, 0.0625f, 4.0f), std::memory_order_relaxed);
    }
    // Speaker of the player's playback (Indus, 06/11/2026 03:33), any thread: a MonitorSpeaker::Model, Direct
    // or the speaker of a 12- or 14-inch Atari monitor, after the volume; not on its exports.
    void ymMonitor(int model) noexcept { ymMonitor_.store(model, std::memory_order_relaxed); }
    // The Player view's own Computer (Indus, 23/12/2026 11:06), any thread: 0 ST, 1 STE, in the place of the
    // project's for the player's chip (its chain and clock), -1 the project's; read by service().
    void ymComputer(int computer) noexcept { ymComputer_.store(computer, std::memory_order_relaxed); }
    // The parameters the player's chip is set from: `values` with the Player view's Computer.
    ParamValues playerValues(const ParamValues& values) const noexcept;
    // The voices of the player's playback cut (Indus, 16/11/2026 22:59), any thread: bit 0 A, 1 B, 2 C (each
    // PSG's of a project), bit 3 the STE's DMA sound of an SNDH; not on its exports.
    void ymVoiceMute(uint8_t mask) noexcept { ymVoiceMute_.store(uint8_t(mask & 15u), std::memory_order_relaxed); }
    // What the Player view cuts of a project played, any thread: bit t of `tracks` track t, bit 3k + c of
    // `channels` channel c of chip k (Multi-PSG and 16 to 64 channels; Engine::setPlayerMutes).
    void ymTrackMutes(uint64_t tracks, uint64_t channels) noexcept {
        ymTrackMute_.store(tracks, std::memory_order_relaxed);
        ymChannelMute_.store(channels, std::memory_order_relaxed);
    }
    // The DMA tracks of a project the Player view's oscilloscope shows alone: bit t track t, 0 every DMA
    // track; Multi-PSG, those of the PSG shown. Any thread.
    void ymDmaScopeTracks(uint64_t tracks) noexcept { ymDmaScope_.store(tracks, std::memory_order_relaxed); }
    // The track whose sound the engine keeps at the host rate for the spectrum analyser, -1 none: any thread
    // (Engine::setFocusScope, EngineStatus::trackFull).
    void focusScope(int track) noexcept { focusScope_.store(track, std::memory_order_relaxed); }
    // Stereo width of the YM voices of a tune played, any thread: `percent` 0 (mono, as an ST) to 100, the
    // voices A, B and C from left to right (`layout` 0, ABC) or A, C, B (1, ACB); not on its exports nor a project.
    void ymStereo(int percent, int layout) noexcept {
        ymWidth_.store(std::clamp(percent, 0, 100), std::memory_order_relaxed);
        ymLayout_.store(layout == 1 ? 1 : 0, std::memory_order_relaxed);
    }
    // VBL replay of the player (Indus, 06/11/2026 03:47-03:55), message thread: what plays at a VBL of the ST
    // (a dump at 50, 60 or 70 Hz, an SNDH called at the VBL, a project at a VBL frequency of the ST) plays at the VBL
    // `preset` (0 50 Hz PAL, 1 59.96 Hz NTSC, 2 71.2 Hz Monochrome) as its routine would on that machine; -1: at its
    // own rate. Not the exports.
    void ymVbl(int preset);
    // The STYM2149 Player (Indus, 06/11/2026 03:47), message thread, before a project is loaded: its projects
    // play with Timer MFP and Quantize to VBL On, as an Atari's replay routine, whatever they keep.
    void ymPlayerApp(bool on) noexcept { ymPlayerApp_ = on; }
    // Speed of the player's playback (Indus, 05/11/2026 13:40-13:41), message thread: one of kYmSpeeds, in
    // percent (another value takes the nearest). `follows` (Pitch Follows): the whole sound goes faster or slower, the
    // pitch with it, as a turntable (the output resampled); otherwise (Pitch Fixed) only the tempo changes: the frames
    // of a YM dump, the calls of an SNDH's play (from the next 0.5 s, captured ahead) and the rows of a project come
    // faster or slower, the notes keep their pitch. Not the exports. A tune or project loaded and a subsong chosen
    // start again at 100 %.
    void ymSpeed(int percent, bool follows) { ymSpeedCenti(percent * 100, follows); }
    // The same in hundredths of a percent (10000: 100 %), for the VBL speeds of the Player (Indus, 06/11/2026 10:18,
    // 119.92 % and 142.4 %).
    void ymSpeedCenti(int centi, bool follows);
    // Message thread: the speed set (in percent, rounded; in hundredths of a percent) and Pitch Follows.
    int ymSpeedPercent() const noexcept { return (ymSpeedC_ + 50) / 100; }
    int ymSpeedCenti() const noexcept { return ymSpeedC_; }
    bool ymPitchFollows() const noexcept { return ymFollows_; }
    // Message thread: Play (true) or Stop, Rewind, subsong of an SNDH (1-based) and Close, as described above ymLoad.
    void ymPlay(bool on);
    void ymRewind();
    void ymSubsong(int subsong);
    void ymClose();
    // Loop, any thread: off, a tune stops at the end of one pass (an SNDH of unknown length plays on) and a
    // project at its end, where Play starts again from the beginning; on, the tune plays its own loop and the project
    // starts again from its beginning. Off by default.
    void ymLoop(bool on) noexcept { ymLoop_.store(on, std::memory_order_relaxed); }
    // Listen of the subsong box: the YM Player's sound kept out of what process() renders, added by
    // renderYmApart() after the oscilloscope and the meters took the output, as the metronome.
    void ymApart(bool on) noexcept { ymApart_.store(on, std::memory_order_relaxed); }
    // The project shown in the Player view: the notes it is sent play nothing. Audio thread (its snapshot).
    bool playerShown() const noexcept { return snapshot_ && snapshot_->state.view == kViewPlayer; }
    // Audio thread, after process(): the YM Player added to `out` when it was kept apart.
    void renderYmApart(const ParamValues& values, const ymengine::Outputs& out, uint32_t n) noexcept;
    bool ymLooping() const noexcept { return ymLoop_.load(std::memory_order_relaxed); }  // any thread: ymLoop's state
    // Rewind and Fast Forward, message thread: a project played as a Song goes to the start of the previous
    // (d < 0) or next entry and plays; nothing for a pattern. A tune moves d × 5 seconds (ymSeek from the frame
    // played, or from the frame of a seek not reached yet), no further back than its start and, without Loop, no
    // further than its end, where it stops.
    // `starts`: the frame where each playable entry of the project's Song starts (measureProject), so that the
    // position is counted from the start of the Song after a step; empty, from the start of the entry.
    void ymSkip(int d, std::span<const uint32_t> starts = {});
    static constexpr int kYmSkipSeconds = 5;
    // Seek of a tune, message thread: playback goes on from frame `frame` counted from the start of the
    // subsong (a YM dump beyond one pass: its loop), playing or stopped as it was. A YM dump: a new player started at
    // that frame. An SNDH: forward, the routine running skips ahead (YmPlayback::seekTo); backward, a new routine
    // from the init reads up to the frame, silent meanwhile.
    void ymSeek(uint64_t frame);
    // The position slider on a project played as a Song (Indus, 24/12/2026 09:01), message thread: playback
    // from step `step` of Song entry `entry` at pass `pass` (a mark of measureProject), the position counted from
    // `frame` (50 Hz frames of the pass).
    void ymLocate(uint32_t frame, int entry, int step, int pass);
    // Message thread: frames played since the start of the subsong, or the frame a seek posted goes to.
    uint64_t ymFramesPlayed() const noexcept;
    // Message thread: tune loaded (nullptr: none) and subsong.
    std::shared_ptr<const YmTune> ymTune() const noexcept { return ymTune_; }
    std::shared_ptr<const PlayerProject> ymProject() const noexcept { return ymProject_; }
    int ymSubsong() const noexcept { return ymSubsong_; }
    // Any thread: playback running (also false after a crashed SNDH routine stopped), position, registers.
    bool ymPlaying() const noexcept { return ymOn_.load(std::memory_order_acquire); }
    bool ymSoftClips() const noexcept;  // audio thread: the project played asks for the Soft Clip (B4)
    // Any thread: playback stopped at the end of the tune or project, without Loop (until it plays again).
    bool ymEnded() const noexcept { return ymEnded_.load(std::memory_order_acquire); }
    // Snapshot of the player for the YM Player window, read from atomics.
    struct YmStatus {
        uint32_t position = 0;  // frame in the tune (0 = first)
        uint64_t frames = 0;    // frames played since the start
        std::array<uint8_t, 14> regs{};  // R0 to R13 of the player's chip at the end of the last block
        bool failed = false;    // SNDH routine crashed
        int entry = -1, entries = 0;  // a project played as a Song: entry played and playable entries
        // Each track of a project played (Indus, 05/11/2026 10:56): the sample (DMA slot, -1: none) and the
        // note (-1: none) of its newest DMA voice, and its level, the track's peak held and falling by half every
        // 100 ms (1: a sample at full scale).
        struct Track {
            int slot = -1, note = -1;
            float level = 0;
        };
        std::array<Track, kTracks> tracks{};
        // Channels A, B and C of the chip played (Indus, 05/11/2026 20:24): the difference between the highest
        // and the lowest level each sounded (1 = one channel alone at index 31), held and falling by half every
        // 100 ms; 0 for a channel held at a fixed level with its tone and noise off, which is silent.
        std::array<float, 3> channels{};
        // The STE's DMA sound of the tune played (Indus, 11/11/2026 05:24): the difference between its highest
        // and lowest DAC level (1 = full scale of a signed 8-bit sample), held and falling as the channels; 0 for a YM
        // dump or a project (its DMA tracks have their own levels in `tracks`).
        float dma = 0;
        // Channels A, B and C of chip 1 playing a sample (Indus, 12/11/2026 03:05): bit c, held 200 ms after
        // the last window that saw one (a tune: YmPlayback::takeDigi, the volume registers written). VOICES' D
        // and its striped level.
        uint8_t digi = 0;
        // Every chip of a project played (Multi-PSG's VOICES): `chips` of them, chip 1 the first; their
        // registers, their channels (chip k's channel c at 3k + c) and those playing a sample (chip k's byte).
        int chips = 1;
        std::array<std::array<uint8_t, 14>, ymengine::kMaxChips> chipRegs{};
        std::array<float, 3 * ymengine::kMaxChips> chipChannels{};
        std::array<uint8_t, ymengine::kMaxChips> chipDigi{};
        // What each track of a project in 16 to 64 channels plays now: instrument, generator, note, T N E.
        std::array<ymengine::Engine::TrackNow, kTracks> trackNow{};
    };
    YmStatus ymStatus() const noexcept;
    // Audio thread: the tracks' meters of what the YM/MOD Player played since EngineStatusTap last read them.
    PlayerMeters& playerMeters() noexcept { return playerMeters_; }

    // Observation (tests). The engine belongs to the audio thread: read it only while process() does not run.
    const ymengine::Engine& engine() const noexcept { return slot_->engine; }
    ymengine::Engine& engine() noexcept { return slot_->engine; }
    ConfigKey engineKey() const noexcept { return slot_->key; }
    bool fading() const noexcept { return action_ != Action::None; }
    // Length of the fade before a mode change or an engine swap, in samples.
    uint32_t fadeSamples() const noexcept;
    uint64_t engineSwaps() const noexcept { return swaps_; }

private:
    // An engine, the configuration it was prepared for, and the versions of the kit and pattern selection already
    // given to it: compared with those of the Snapshot so that only what changed is applied again.
    struct EngineSlot {
        ymengine::Engine engine;
        ConfigKey key;
        uint64_t kitVersion = 0;
        uint64_t patternSerial = 0;
    };
    // Transition in progress: a fade of fadeLeft_ samples, after which the new mode or machine is applied
    // (ModeChange) or the prepared engine incoming_ takes the place of the current one (EngineSwap).
    enum class Action : uint8_t { None, ModeChange, EngineSwap };

    // The functions below are described in Driver.cpp, above each definition. Thread: build (message thread, or the
    // audio thread offline) and copyOf (message thread) allocate; the noexcept ones run on the audio thread.
    std::unique_ptr<EngineSlot> build(const ConfigKey& key, const ParamValues& values, const Snapshot& snap) const;
    static std::unique_ptr<Snapshot> copyOf(const Snapshot& snapshot);  // with the engine instruments filled in
    void takeSnapshot() noexcept;  // block start: the newest snapshot published becomes current
    void applyAutomation(ParamValues& values) noexcept;  // the Song's curves
    // In Session, from the engine's status read once (O4).
    bool sessionCurves(ParamValues& values, ymengine::Engine& e, const ymengine::Engine::SeqStatus& st,
                       bool atStep) noexcept;
    // At each step of the sequencer, within the render (Engine::setStepHook): in Authentic 3ch and Multi-PSG, the
    // curves' values of that step set before it plays, in the values of the block being processed.
    static void stepHook(void* self, ymengine::Engine& e) noexcept;
    void automateStep(ymengine::Engine& e) noexcept;
    ParamValues* live_ = nullptr;  // the values of the block being processed, for stepHook; null outside process()
    void applySnapshotData() noexcept;  // the engine pointed at the current snapshot's data
    void applySamples() noexcept;       // the samples that fit in the Atari's memory given to the engine
    void requestConfig(const ParamValues& values, bool offline) noexcept;  // the engine wanted, asked of service()
    void sync(const ParamValues& values) noexcept;  // applies what changed since applied_
    void applyAll(const ParamValues& values) noexcept;  // applies everything
    void startAction(Action a) noexcept;  // starts the fade of a mode change or engine swap
    void finishAction(const ParamValues& values) noexcept;  // at the end of that fade
    void renderTo(const ymengine::Outputs& out, uint32_t to) noexcept;  // renders [pos_, to) with its queued events
    void advance(const ParamValues& values, const ymengine::Outputs& out, uint32_t to) noexcept;
    void finishDueActions(const ParamValues& values, const ymengine::Outputs& out, uint32_t at) noexcept;
    // One event of the block: an interface command, a MIDI message routed to its track or a CC of the prototype.
    void midi(ParamValues& values, const MidiEvent& e, uint32_t at, const ymengine::Outputs& out,
              ParamListener* listener) noexcept;
    bool controlChange(ParamValues& values, int cc, int v, int channel, uint32_t at, const ymengine::Outputs& out,
                       ParamListener* listener) noexcept;
    void setParam(ParamValues& values, int index, float v, ParamListener* listener) noexcept;
    void queue(uint32_t at, uint8_t type, int track, int a, int b, double value) noexcept;  // into queue_ (kQueue max)
    void replayControllers() noexcept;  // bend, wheel, pressure and Program Change sent again to a new engine
    ymengine::GlobalParams globalFor(const ParamValues& values) const noexcept;  // no metronome offline
    void carrySequencer(const ymengine::Engine::SeqStatus& seq) noexcept;  // a new engine goes on where the old was
    void runRecorder(const ParamValues& values) noexcept;  // block start: arms, starts or stops the take
    void finishTake() noexcept;  // the take handed back to the message thread (recOut_)
    // keepFade: a new start that leaves a cross-fade going on (a subsong chosen right after a load).
    void postYm(bool continues, uint32_t fade = 0, bool keepFade = false);
    uint32_t takeFade() noexcept;  // the cross-fade asked for by ymCrossfade, in samples, if a playback is heard
    void takeYm() noexcept;  // block start: the playback posted by the message thread becomes current
    void renderYm(const ParamValues& values, const ymengine::Outputs& out, uint32_t n) noexcept;
    bool renderYmProject(OfflineRender& r, const ymengine::Outputs& out, uint32_t n) noexcept;  // false: silent
    void publishYmTracks(OfflineRender& r, uint32_t n) noexcept;  // its tracks after n samples
    // A chip channel's sound: the Mixer's meter of `track` (playerMeters_) and, for c >= 0, VOICES' level
    // of channel c, held with `fall`.
    void meterPlayerChannel(int track, int c, uint8_t low, uint8_t top, float fall) noexcept;
    // the channels seen playing a sample, held (chip k's byte in `seen`).
    void holdDigi(std::span<const uint8_t> seen, uint32_t n) noexcept;
    std::unique_ptr<OfflineRender> projectRender() const;  // message thread: driver of ymProject_ at the host rate

    Setup setup_;
    // Audio thread.
    std::unique_ptr<EngineSlot> slot_;
    EngineSlot* incoming_ = nullptr;     // prepared engine, waiting to be switched in
    Snapshot* snapshot_ = nullptr;       // current copy (handed back to the message thread when replaced)
    ParamValues applied_{};              // values last applied to the engine; sync() applies the differences
    bool appliedValid_ = false;          // false: sync() applies everything again (new engine, new mode)
    bool extrasDirty_ = false;           // new snapshot: global and track settings applied again
    ymengine::VoiceMode appliedMode_ = ymengine::VoiceMode::Studio16;
    int appliedSte_ = 0;  // STE machines
    std::array<ymengine::Generator, kTracks> appliedGen_{};  // generator of each track; a change releases manual play
    Action action_ = Action::None;
    uint32_t fadeLeft_ = 0;              // samples left in the fade of action_
    uint32_t pos_ = 0;                   // start of the current render segment in the block
    ConfigKey wantKey_{};                // configuration wanted by the parameters
    uint32_t requestSerial_ = 0;         // + 1 each time wantKey_ changes (high half of request_)
    std::array<double, kTracks> bend_{}, wheel_{}, press_{};  // to replay on a new engine
    // The tracks whose wheel_ or bend_ may be other than 0 (bit t: track t, set where they are written), so that
    // followWheels reads the 64 tracks only when one is held off the focus (OA17).
    uint64_t wheelsHeld_ = 0;
    void followWheels(const ParamValues& values) noexcept;  // Omni: the wheels held follow the focus
    int locateStep_ = 0;  // step of the next SeqLocate (UiCommand::LocateStep)
    int previewIns_ = 0;  // instrument of the next SeqPreview (UiCommand::PreviewIns)
    int previewFrom_ = 0, previewTo_ = 0;  // frames of the next SamplePreview
    std::array<uint8_t, kTracks> program_{};        // Program Change of each track, replayed likewise
    std::array<uint16_t, 16> keyPads_{};            // keys 36 to 51 of each channel held as drum pads
    uint64_t swaps_ = 0;
    // Render outside real time in this block, and the value the global settings were last applied with (the
    // metronome depends on it, globalFor).
    bool offline_ = false, appliedOffline_ = false;
    std::optional<ymengine::SeqClock> fixedSeqClock_;
    ymengine::Engine::HostTransport host_{};
    // MIDI events waiting for the render that contains them (absolute positions in the block): a CC that changes a
    // parameter cuts the render at its position, the events at that position go into the next segment.
    struct Queued {
        uint32_t at;
        uint8_t type;
        int8_t track;
        // 16 bits: a preview's instrument goes up to ymengine::kAuditionIns (4097), and a Session's pattern up to
        // kSeqPatterns - 1 (review 22/11/2026, R1).
        uint16_t a, b;
        double value;
    };
    static constexpr uint32_t kQueue = 2048;
    std::array<Queued, kQueue> queue_{};
    uint32_t qHead_ = 0, qTail_ = 0;  // next event to play, end of the queue; both reset at each block
    uint64_t droppedMidi_ = 0;        // events lost because a block queued more than kQueue

    // Register recorder: buffer of a take (frames of the maximum size, header of the take).
    struct RecBuffer {
        std::vector<ymengine::RegisterFrame> frames;
        RegisterTake take;  // header, without frames
        uint32_t count = 0;  // frames captured
    };
    RecBuffer* rec_ = nullptr;  // audio thread: take armed or running
    bool rolling_ = false;      // rec_ is capturing

    // Between the threads.
    std::atomic<RecBuffer*> recIn_{nullptr};   // armed take (message → audio)
    std::atomic<RecBuffer*> recOut_{nullptr};  // finished take (audio → message)
    std::atomic<bool> recStop_{false};         // stop asked by disarmRecorder, seen at the next block
    std::atomic<uint8_t> recState_{0};         // RecorderState
    std::atomic<int> recChip_{0};
    std::atomic<uint32_t> recFrames_{0};
    Mailbox<Snapshot> snapshots_;
    // YM Player: current playback (null playback: no tune), replaced by the message thread.
    struct YmSlot {
        std::unique_ptr<YmPlayback> playback;
        std::unique_ptr<OfflineRender> project;  // a project played instead
        bool continues = false;  // resumes the previous playback (output settings changed)
        uint32_t serial = 0;     // number of the playback (loading, back to the start, subsong)
        int64_t seek = -1;       // frame to go to, -1: none
        uint32_t post = 0;       // ymPosted_ when posted: reached once taken and no longer seeking
        uint32_t fade = 0;       // cross-fade from the playback heard, in samples, 0: none
        bool keepFade = false;   // a new start that does not stop the cross-fade going on
    };
    // The playback that fades out under the new one, audio thread: rendered on its own, then retired.
    void renderYmFade(const ParamValues& values, const ymengine::Outputs& out, uint32_t n, bool heard) noexcept;
    bool renderYmCurrent(const ParamValues& values, const ymengine::Outputs& out, uint32_t n) noexcept;
    double tuneGain(const ParamValues& values) const noexcept;  // output law of a tune (mono, mixing-table units)
    YmSlot* ymFade_ = nullptr;  // audio thread
    uint32_t ymFadePos_ = 0, ymFadeLen_ = 0;
    std::vector<float> ymFadeL_, ymFadeR_;  // its sound, a chunk at a time (allocated by prepare)
    double ymNextFade_ = 0;                 // message thread: seconds of the next load's cross-fade
    std::atomic<float> ymVolume_{1.0f};
    std::atomic<float> ymNormalize_{1.0f};
    // Fade out/in: the requests in samples (0: none), a reset asked for, and the gain and its step per sample
    // (audio thread).
    std::atomic<uint32_t> ymFadeOutReq_{0}, ymFadeInReq_{0};
    std::atomic<bool> ymFadeReset_{false};
    std::atomic<uint32_t> ymLoopBase_{0};  // the project's loop frame, where Loop takes the position back
    float ymEnv_ = 1.0f, ymEnvStep_ = 0.0f;
    std::atomic<int> ymMonitor_{0};
    std::atomic<int> ymComputer_{-1};
    std::atomic<uint8_t> ymVoiceMute_{0};       // ymVoiceMute's mask
    std::atomic<uint64_t> ymTrackMute_{0}, ymChannelMute_{0};  // ymTrackMutes
    std::atomic<uint64_t> ymDmaScope_{0};  // ymDmaScopeTracks
    std::atomic<int> focusScope_{-1};       // focusScope
    std::atomic<int> ymWidth_{0}, ymLayout_{0};  // ymStereo's width (%) and layout
    MonitorSpeaker monitor_;  // audio thread
    float ymGain_ = 1.0f;  // audio thread: the volume applied at the end of the last block
    float ymNormGain_ = 1.0f;  // audio thread: Normalize's gain reached
    float ymFadeNorm_ = 1.0f;  // audio thread: the gain of the title the cross-fade takes away (review, N1)
    // Speed: the message thread's, the audio thread's copy, and the speed the playbacks are built at (100 with
    // Pitch Follows, which resamples their output instead).
    int ymSpeedC_ = 10000;  // hundredths of a percent
    int ymCustomC_ = 0;     // message thread: the Custom speed whose resamplers were posted last
    bool ymFollows_ = false;
    std::atomic<int> ymSpeedNow_{10000};  // hundredths of a percent
    std::atomic<bool> ymFollowsNow_{false};
    uint32_t ymInnerSpeed() const noexcept { return ymFollows_ ? 10000 : uint32_t(ymSpeedC_); }
    uint32_t ymVblMilli() const noexcept { return ymVblPreset_ >= 0 ? kVblMilliRates[size_t(ymVblPreset_)] : 0; }
    int ymVblPreset_ = -1;               // message thread
    bool ymPlayerApp_ = false;           // message thread
    std::atomic<int> ymVblNow_{-1};      // the same for the audio thread (projects)
    void resetYmSpeed() noexcept;  // message thread: back to 100 % (a load, a subsong)
    // Pitch Follows: one resampler pair per speed of kYmSpeeds but 100 % (prepared by prepare), the one in use (-1:
    // none) and the player's sound at the speed, a buffer at a time.
    std::array<ymcore::SincResampler, kYmSpeeds.size()> ymSpeedL_, ymSpeedR_;
    int ymSpeedAt_ = -1;
    // A speed typed in Custom: its resampler pair, prepared by the message thread and handed to the audio
    // thread (ymCustom_, index kYmSpeeds.size() in ymSpeedAt_).
    struct YmCustomSpeed {
        int centi = 10000;  // hundredths of a percent
        ymcore::SincResampler l, r;
    };
    static void prepareCustomSpeed(YmCustomSpeed& c, uint32_t rate);
    Mailbox<YmCustomSpeed, 8> ymCustomBox_;
    YmCustomSpeed* ymCustom_ = nullptr;
    std::array<float, 1024> ymSpeedInL_{}, ymSpeedInR_{};
    bool renderYmSpeed(const ParamValues& values, const ymengine::Outputs& out, uint32_t n, int index) noexcept;
    double tempoScale_ = 1.0;  // setTempoScale
    double ymProjTune_ = 0;    // audio thread: the project's time since its pass started, in samples at 100 %
    void beginYm(YmSlot& s) noexcept;  // a slot taken replaces the current playback (seek and counters)
    void adoptYm(YmSlot* s) noexcept;  // a slot taken becomes the current playback
    bool switchYm(const ParamValues& values, const ymengine::Outputs& out, uint32_t m, uint32_t n) noexcept;
    Mailbox<YmSlot> ymNextBox_;  // the title queued, retired into ymBox_ once current
    std::atomic<uint32_t> ymSwitches_{0};
    bool ymSwitching_ = false;  // audio thread: the queued title renders the rest of the block
    // Message thread: the title queued, and the switches already taken into ymTune_.
    std::shared_ptr<const YmTune> ymQueuedTune_;
    std::shared_ptr<ymio::SndhStream> ymQueuedStream_;
    int ymQueuedSub_ = 1;
    uint32_t ymSwitchesSeen_ = 0;
    YmSlot* ymSlot_ = nullptr;  // audio thread
    uint32_t ymPlaySeen_ = 0;   // last ymPlaySerial_ handled by the audio thread
    int ymBass_ = INT32_MIN, ymTreble_ = INT32_MIN;  // STE tone given to the player's chip (INT32_MIN: not yet)
    Mailbox<YmSlot> ymBox_;
    std::atomic<bool> ymOn_{false};
    std::atomic<bool> ymApart_{false};
    bool ymHeard_ = false;  // audio thread: process() rendered the YM Player's sound, finishYm to apply
    bool ymLater_ = false;  // audio thread: this block's YM Player left to renderYmApart
    PlayerMeters playerQuiet_;  // audio thread: the meters kept while renderYmApart plays
    std::atomic<uint32_t> ymPlaySerial_{0};  // + 1 at each start of playback
    std::atomic<uint32_t> ymPosition_{0};
    // Frames played, then registers R0-R7 and R8-R13 packed one byte each, so that ymStatus() reads them lock-free.
    std::atomic<uint64_t> ymFrames_{0}, ymRegsLo_{0}, ymRegsHi_{0};
    std::atomic<bool> ymFailed_{false};
    std::atomic<bool> ymEnded_{false};  // the tune or project played has reached its end
    std::atomic<bool> ymLoop_{false};
    std::atomic<int> ymSkip_{0};        // entries to move by, taken by the audio thread
    std::atomic<uint32_t> ymSkipBase_{0};  // frame of the Song where the entry stepped to starts
    // ymLocate: bit 63 set while one waits for the audio thread, the pass (8 bits) from bit 48, the entry
    // (16 bits) from bit 24, the step (24 bits); its frame in ymLocateBase_.
    std::atomic<uint64_t> ymLocate_{0};
    std::atomic<uint32_t> ymLocateBase_{0};
    // Seeks: slots posted by the message thread, and the last one the audio thread has reached (taken, the
    // routine of an SNDH at its frame); while they differ, the frame played is the one posted (ymTarget_).
    uint32_t ymPosted_ = 0;
    uint64_t ymTarget_ = 0;
    // What the last slot posted asked for (message thread), taken over by a continued slot that replaces it untaken.
    struct YmPost {
        bool continues = false;
        int64_t seek = -1;
        uint32_t fade = 0;
        bool keepFade = false;
    };
    YmPost ymLastPost_{};
    std::atomic<uint32_t> ymReached_{0};
    std::atomic<int> ymEntry_{-1}, ymEntries_{0};
    // The tracks of the project played, packed as publishYmTracks writes them; the levels held (audio thread).
    std::array<std::atomic<uint32_t>, kTracks> ymTracks_{};
    std::array<float, kTracks> ymHeld_{};
    PlayerMeters playerMeters_;  // audio thread
    // Every chip's channels (Multi-PSG's VOICES): chip k's channel c at 3k + c.
    static constexpr int kYmChannels = 3 * ymengine::kMaxChips;
    std::array<float, kYmChannels> ymChanHeld_{};  // audio thread: VOICES' levels of the channels, held
    std::array<uint32_t, kYmChannels> ymDigiHold_{};  // audio thread: samples left of each channel's Digidrum mark
    std::array<std::atomic<uint8_t>, ymengine::kMaxChips> ymDigi_{};
    // R0-R13 of each chip of a project played, packed as ymRegsLo_ and ymRegsHi_; ymChips_ of them.
    std::array<std::atomic<uint64_t>, 2 * ymengine::kMaxChips> ymChipRegs_{};
    std::atomic<int> ymChips_{1};
    // Engine::trackNow of a project played, each packed: ins | gen << 16 | note << 24 | flags << 32.
    std::array<std::atomic<uint64_t>, kTracks> ymNow_{};
    float ymDmaHeld_ = 0;                // audio thread: the DMA meter, held
    std::atomic<float> ymDma_{0};
    std::array<std::atomic<float>, kYmChannels> ymChannels_{};
    uint64_t ymPassStart_ = 0;           // audio thread: sample of the project render where the current pass started
    uint64_t ymPassBase_ = 0;            // audio thread: frames of the Song before it (a step to an entry)
    // Message thread.
    std::shared_ptr<const YmTune> ymTune_;
    std::shared_ptr<const PlayerProject> ymProject_;
    int ymSubsong_ = 1;
    std::shared_ptr<ymio::SndhStream> ymStream_;
    ConfigKey ymKey_{};    // configuration and host rate the current playback was built with (compared by service())
    uint32_t ymRate_ = 0;
    uint32_t ymSerial_ = 0;  // number of the last playback posted
    ymcore::RenderConfig ymRender_{};  // output settings of the project (engineConfig), reread by service()
    ConfigKey ymRenderKey_{};
    Mailbox<EngineSlot> built_;          // prepared engines (message → audio), handed back when replaced
    std::atomic<uint64_t> request_{0};   // serial << 32 | active << 31 | key
    std::atomic<uint32_t> latency_{0};
    std::atomic<bool> prepared_{false};
    // Message thread.
    std::unique_ptr<Snapshot> latest_;  // last published settings, from which service() builds new engines
    uint64_t builtFor_ = 0;             // request_ word already answered by service()
};

}  // namespace stym::plugin
