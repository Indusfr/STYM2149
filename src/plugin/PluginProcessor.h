// STYM2149 — plugin: JUCE audio processor (MIDI instrument)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// JUCE wrapper of the JUCE-free core (plugincore): host parameters built from the table, output buses, MIDI, state.
// Threads:
// - audio: processBlock reads the parameters (atomics) and the host transport (Host sync), converts the MIDI and
//   calls Driver::process;
// - message (timer): notifies the host of parameters changed by a CC, prepares the requested engines, announces the
//   latency;
// - any other thread (state, preparation): under controlLock_, which the audio thread never takes.
// The editor (message thread) reads and changes the non-automatable state under controlLock_, sends the screen's
// notes through a lock-free queue and reads the engine status that the audio thread publishes (triple buffer).
// The host can create and destroy the plugin outside the JUCE message thread (LV2 on Linux: the host's thread, a
// message thread of the plugin's own): the timer is a separate object, detached on destruction (ServiceTimer).
// clap_properties (clap-juce-extensions) says whether the instance is a CLAP: after a state is read back, only the
// CLAP must ask the host to read the parameter values again.
// Quick map of the threads of the public functions below: AUDIO THREAD = processBlock only (and parameterChangedByMidi,
// which the Driver calls from inside it); everything else is message thread (editor, timer) or a host thread, as each
// comment says. The functions marked noexcept that touch a FIFO or an atomic are the lock-free ones; those that take
// controlLock_ may block briefly but are never called by the audio thread.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <clap-juce-extensions/clap-juce-extensions.h>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#include "plugincore/Driver.h"
#include "plugincore/MidiLearn.h"
#include "plugincore/MidiMonitor.h"
#include "plugincore/Offline.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/Host.h"
#include "pluginui/Session.h"

// STYM2149 Synth: its target defines STYM_SYNTH_APP=1, the others leave it at 0.
#ifndef STYM_SYNTH_APP
#define STYM_SYNTH_APP 0
#endif

namespace stym::plugin {

class ServiceTimer;  // the 30 Hz message-thread timer (PluginProcessor.cpp)

// The AudioProcessor of every format (VST3, AU, CLAP, LV2, standalone). Owns the Driver (which owns the engine), the
// lock-free queues to and from the editor, the non-automatable state and the editor session. Created and destroyed by
// the host, possibly off JUCE's message thread (see above).
class StymProcessor final : public juce::AudioProcessor,
                            public clap_juce_extensions::clap_properties,
                            private ParamListener {
public:
    // Output buses: main stereo, then one mono output per track and per chip, disabled by default. Bus
    // indices: 0 main, 1-64 tracks, 65-80 chips (1-16 and 17-18 earlier).
    static constexpr int kTrackBusFirst = 1;
    static constexpr int kChipBusFirst = kTrackBusFirst + kTracks;
    static constexpr int kBusCount = kChipBusFirst + ymengine::kMaxChips;  // a mono bus per chip

    StymProcessor();
    ~StymProcessor() override;

    // JUCE overrides asked by the host on any thread: name, MIDI capabilities, tail (2 s, the longest ADSR release).
    const juce::String getName() const override;
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;

    // Host thread: only the layout of makeBuses.
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    // Host thread, audio stopped; allocates.
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    // AUDIO THREAD: no allocation, no lock, no system call. Reads parameters and MIDI, renders through Driver::process,
    // publishes the engine status.
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using juce::AudioProcessor::processBlock;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;  // message thread: a new StymEditor
    // The controllers with the plugin's window closed (Indus, 12/12/2026 22:36, « Contrôleurs actifs éditeur
    // fermé (plugin dans un DAW) »): when the host closes the window and a controller is chosen (a grid, other
    // controllers, a Mackie surface) with Settings > Controllers > Window closed: on, an editor of the processor's own,
    // never shown, runs them (their ports, the Session, the lights, the scripts) until the host opens the window again;
    // not in the standalone application. Message thread.
    void editorClosed(bool background);
    void stopBackground();
    bool backgroundRunning() const noexcept { return background_ != nullptr; }
    // Makes the editor run in the background (tests: one with their preferences); by default a StymEditor.
    std::function<juce::AudioProcessorEditor*()> backgroundEditor;

    // Programs of the host: Init, then the factory sounds (FactoryPatches.h). Choosing one loads its sound into
    // the focused track, on the message thread (serviceMessageThread) whatever thread the host calls from; the program
    // chosen is kept with the state, so that a host that sets it again after reading the state loads nothing.
    int getNumPrograms() override;
    int getCurrentProgram() override { return program_.load(std::memory_order_acquire); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}
    // The editor loaded program `index` into the focused track itself (Patches window, Edit > Previous / Next sound,
    // Init sound): the host shows it, without loading it again. Message thread.
    void programLoaded(int index);

    // Host state (plugincore/State.h): any host thread, under controlLock_; setStateInformation also notifies the
    // parameters and publishes a new snapshot.
    void getStateInformation(juce::MemoryBlock& dest) override;
    void setStateInformation(const void* data, int size) override;
    // A state already decoded (on the heap): what setStateInformation does once it is read.
    void applyState(const DecodeResult& r);

    // Plain values of all the parameters (any thread).
    ParamValues currentValues() const;
    // Work of the message thread (called by the timer; public for the tests).
    void serviceMessageThread();
    juce::RangedAudioParameter& parameter(int index) const { return *params_[size_t(index)]; }
    const Driver& driver() const { return driver_; }  // read-only view for the editor and the tests

    // Editor, message thread.
    // Non-automatable state: version number (changes on every modification, state read back included), copy,
    // modification (brought back into the ranges, then published to the audio thread).
    uint64_t extrasVersion() const noexcept { return extrasVersion_.load(std::memory_order_acquire); }
    uint64_t stateLoads() const noexcept { return stateLoads_.load(std::memory_order_acquire); }
    NonParamState extras() const;
    // Reads the state where it is, under the lock, without a copy of its hundreds of kilobytes: for one slot
    // or one track.
    void readExtras(const std::function<void(const NonParamState&)>& read) const;
    void editExtras(const std::function<void(NonParamState&)>& edit);
    // Message thread: the player switched to pattern idx. The state's current pattern and bank shown follow it
    // in place, without the copy, the sanitizing and the snapshot of editExtras (16 to 21 ms on each pattern of a Song
    // played, measured 21/11/2026): the audio thread does not read them during playback (Driver::applySnapshotData
    // selects state.seq.current only for a new project, fillSequence ignores them), so nothing is published. False,
    // nothing done, if idx is not a pattern in use (applied would create it: the snapshot must then carry it).
    bool followPattern(int idx);
    // On-screen playing (MidiEvent::screen), played at the start of the next block. A single writer (the editor).
    void pushScreenMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept;
    // A pad of a grid played on a MIDI input thread: `kind` 0x100 a note as from the keyboard, 0x200 a drum
    // pad; velocity 0 a release; `ms` its time (juce::Time::getMillisecondCounterHiRes). Placed in the next block at
    // one block's delay from its time, so that the pads keep their spacing (no jitter of the interface's frames).
    // Several writers (one MIDI thread a port), one at a time.
    void pushGridPad(int kind, int target, int velocity, double ms) noexcept;
    // Sequencer command (Play, Stop, pattern, preview of a step), through the same queue as on-screen playing.
    void pushSeqCommand(UiCommand command, uint8_t a = 0, uint8_t b = 0, uint8_t c = 0) noexcept;
    // Two commands that only make sense together (an instrument, then the note that previews it): both are queued, or
    // neither when the queue has room for only one. Returns false when they were dropped.
    bool pushSeqCommandPair(const std::array<uint8_t, 4>& first, const std::array<uint8_t, 4>& second) noexcept;
    // The same for three (a sample's frames, then its preview).
    bool pushSeqCommands(std::initializer_list<std::array<uint8_t, 4>> commands) noexcept;
    // A MIDI input of the standalone application is gone: the keys held are released, in the engine and on
    // the editor's keyboard (a CC 123 among the host notes).
    void releaseMidiKeys() noexcept { pushSeqCommand(UiCommand::KeysOff); }
    // Note on and off received from the host (not those of the screen), CC 120 and 123 included, for the editor:
    // false when none is left. A single reader. Full queue (editor closed): the following ones are lost; the editor
    // empties it when it opens.
    bool popHostNote(std::array<uint8_t, 3>& message) noexcept;
    void dropHostNotes() noexcept;  // empties the queue (editor opening)
    // MIDI monitor: every message received from the host but the MIDI clock and active sensing, a SysEx as its
    // first data bytes and its length; a single reader, the same queue rules as the host notes. `sysEx`: its
    // bytes, the first kSysExKept, empty when they found no room; allocates (the editor's thread).
    bool popMonitorMidi(MonitorMessage& message, std::vector<uint8_t>& sysEx);
    void dropMonitorMidi() noexcept;  // empties the queue (editor opening)
    // MIDI learn: map from the preferences (JSON text of midiMap), read when the plugin is created so that
    // the learned CCs and notes are caught even with the editor closed; keys and armed control given by the editor;
    // caught messages, for the editor (a single reader, full queue: the following ones are lost, the editor empties it
    // when it opens).
    void setMidiMap(std::string_view json);  // message thread (or the creation of the plugin); allocates
    // Editor open or closed: while it is closed, the learned sliders that write a host parameter move it here
    // (serviceMessageThread), with the user's map (its JSON text, the one the editor last saved) and the project's.
    void setEditorOpen(bool open, std::string_view globalMap = {});
    bool editorOpen() const noexcept { return editorOpen_; }
    void setMidiCapture(const MidiKeys& keys, bool armed) noexcept { capture_.set(keys, armed); }
    void disarmMidiLearn() noexcept { capture_.disarm(); }
    bool popLearnMidi(std::array<uint8_t, 3>& message) noexcept;
    void dropLearnMidi() noexcept;  // empties the queue (editor opening)
    // Register recorder, editor: arming on a chip, stop (Driver), take kept with the project (header and
    // number of frames), clearing. A take finished by the audio thread is collected by the message thread's timer; a
    // take without frames does not replace the previous one.
    bool armRecorder(int chip);  // message thread; false when the driver cannot arm (no frames buffer)
    void disarmRecorder() { driver_.disarmRecorder(); }
    // Summary of the kept take for the Recorder window: number of frames, replay tick rate (Hz) and chip (0 or 1).
    struct TakeInfo {
        uint32_t frames = 0, frameHz = 50;
        int chip = 0;
    };
    TakeInfo takeInfo() const;
    RegisterTake recordedTake() const;  // copy of the kept take (export)
    void clearTake();  // message thread; forgets the kept take
    // YM Player, message thread: file read then loaded, stopped (alert of the refusal, empty if it is
    // loaded), project played instead, playback, back to the start, subsong, closing.
    // Error text of the refusal; empty when loaded.
    std::string loadYm(std::span<const uint8_t> bytes, std::string fileName);
    // The next tune queued without a gap, and dropped; ymSync: a switch to it taken by the message thread.
    bool queueYm(std::span<const uint8_t> bytes, std::string fileName, int subsong);
    void unqueueYm();
    void syncYm();
    // `length`: the one its file holds, taken instead of measuring.
    void playProject(const ParamValues& values, const NonParamState& extras, bool song, std::string name,
                     PlayerFileTags tags = {}, const ProjectLength* length = nullptr);
    // The YM Player commands below: message thread. Most take controlLock_ (the driver's message side shares state with
    // prepare and the loads); those marked as atomics do not.
    void ymPlay(bool on);  // play or pause
    void ymApart(bool on);  // Listen of the subsong box, kept out of the displays
    void ymBorrow(bool on);  // the music of the Information box (Host::ymBorrow)
    void ymRewind();  // back to the start of the subsong
    void ymSubsong(int subsong);  // 1-based
    void ymClose();  // unloads the tune or project and stops its measure
    void ymLoop(bool on);  // Loop and Rewind / Fast Forward
    void ymSkip(int d);  // Rewind (d < 0) or Fast Forward (d > 0) by d entries
    void ymCrossfade(double seconds);  // the next load
    // Atomics, from the sample rate that prepare sets under controlLock_.
    void ymFadeOut(double seconds) {
        const std::lock_guard<std::mutex> lock(controlLock_);
        driver_.ymFadeOut(seconds);
    }
    void ymFadeIn(double seconds) {
        const std::lock_guard<std::mutex> lock(controlLock_);
        driver_.ymFadeIn(seconds);
    }
    void ymVolume(float gain) noexcept { driver_.ymVolume(gain); }  // an atomic
    void ymNormalize(float gain) noexcept { driver_.ymNormalize(gain); }  // an atomic
    // Normalize, message thread: the loudness of the title the YM Player holds (its tune and subsong, or its
    // project), measured on a worker of its own (measureTuneLoudness / measureProjectLoudness, 120 s); one at a time,
    // another title's measure cancelled. loudnessOf: 0 none, 1 measuring, 2 measured (`out` set), for what plays now.
    void measureLoudness();
    int loudnessOf(Loudness& out) const;
    void ymMonitor(int model) noexcept { driver_.ymMonitor(model); }  // an atomic
    void ymComputer(int computer) noexcept { driver_.ymComputer(computer); }  // an atomic
    void ymVoiceMute(uint8_t mask) noexcept { driver_.ymVoiceMute(mask); }  // Player voice mutes
    void ymTrackMutes(uint64_t tracks, uint64_t channels) noexcept { driver_.ymTrackMutes(tracks, channels); }
    void ymDmaScopeTracks(uint64_t tracks) noexcept { driver_.ymDmaScopeTracks(tracks); }
    void focusScope(int track) noexcept { driver_.focusScope(track); }
    // Player stereo width
    void ymStereo(int percent, int layout) noexcept { driver_.ymStereo(percent, layout); }
    // Message thread, under controlLock_: postYm shares the YM mailbox with prepare and the loads.
    void ymVbl(int preset) {
        const std::lock_guard<std::mutex> lock(controlLock_);
        driver_.ymVbl(preset);
    }
    void ymSpeedCenti(int centi, bool follows);  // hundredths of a percent
    void ymSeek(uint32_t frame);  // position slider of the YM PLAYER window
    // Length of the project played, measured on a thread of its own after playProject (measureProject):
    // frames of one pass at 50 Hz, 0 while it is unknown or for another project.
    uint32_t projectFrames(const Driver::PlayerProject* project) const;
    // Export of the YM PLAYER window: the tune or project loaded, with a copy of the current settings.
    pluginui::Host::YmExportJob ymExportJob();
    // Whole project replaced from the editor (File > Load > Project): parameters changed by gestures,
    // non-automatable state taken like a state read back; the recorder's take is kept.
    void loadProject(const ParamValues& values, const NonParamState& extras);
    // Default sequencer clock: Host sync in a host, Free run in Standalone.
    ymengine::SeqClock defaultSeqClock() const noexcept;
    // Engine status: true if a new one arrived since the previous call (read in engineStatus()). One reader.
    bool updateEngineStatus() noexcept { return engineStatus_.update(); }
    const EngineStatus& engineStatus() const noexcept { return engineStatus_.latest(); }
    const EngineStatusTap& statusTap() const noexcept { return engineStatus_; }  // its live ring
    void resetLoudness() noexcept { engineStatus_.resetLoudness(); }  // the Mixer's LUFS
    // Editor state (tools, view, undo, open windows): survives the closing of the plugin window, is not saved with
    // the project (pluginui/Session.h).
    pluginui::EditorSession& editorSession() noexcept { return session_; }

private:
    static BusesProperties makeBuses();
    void parameterChangedByMidi(int index, float plainValue) noexcept override;
    // Under controlLock_. On the heap: a Snapshot weighs over 100 KB, too much for a host thread's stack.
    std::unique_ptr<Snapshot> makeSnapshot() const;
    // Non-automatable state read back (host state, preset): everything is rebuilt, the engine takes the current
    // pattern again; take: the recorder's take read back (nullptr: kept).
    void applyExtras(const NonParamState& extras, const RegisterTake* take, bool hasSequencer);
    void collectTake();             // message thread: takes a finished take from the driver into take_
    uint64_t enabledTrackOutputs() const;  // bit t: the host enabled track t's output bus

    std::array<juce::RangedAudioParameter*, kParamCount> params_{};  // JUCE owns the parameters; indexed like the table
    Driver driver_;  // the core: engine, snapshots, mailboxes (plugincore/Driver.h)
    std::shared_ptr<ServiceTimer> serviceTimer_;  // shared so that ~StymProcessor can hand it to the message thread

    // Length of the project played: the measuring thread (one at a time; a new project cancels it) and its
    // result, for the project it measured.
    void measureProject(std::shared_ptr<const Driver::PlayerProject> project);
    // The same worker measures a tune's subsong whose tags give no length (measureTuneLength, stored in the
    // tune); nothing for a tune whose length is known.
    void measureTune(std::shared_ptr<const YmTune> tune, int subsong);
    void stopMeasure();
    std::thread measure_;  // the length worker, joined by stopMeasure
    std::atomic<bool> measureCancel_{false};  // asks the length worker to stop
    // Normalize's loudness worker and its result, for the title it measured (tune or project, and subsong).
    void stopLoudness();
    std::thread loud_;
    std::atomic<bool> loudCancel_{false};
    mutable std::mutex loudLock_;
    // The title measured, held (not only its address, which a title loaded later could take: review).
    std::shared_ptr<const void> loudWhat_;
    int loudSubsong_ = 0, loudState_ = 0;
    Loudness loudness_;
    // What the YM Player held when the Information box borrowed it.
    struct Borrowed {
        bool on = false;
        std::shared_ptr<const YmTune> tune;
        std::shared_ptr<const Driver::PlayerProject> project;
        int subsong = 1;
        uint64_t frame = 0;
        bool loop = false, follows = false;
        int speedCenti = 10000;
    };
    Borrowed borrowed_;  // message thread
    mutable std::mutex lengthLock_;  // guards measured_ and length_ (worker → message thread)
    std::shared_ptr<const Driver::PlayerProject> measured_;  // the project length_ belongs to
    ProjectLength length_;  // its measured length

    // Audio thread.
    ParamValues values_{};      // plain values of the block, read from the host parameters at its start
    // The last normalised value read from each host parameter (its bits; NaN bits at first: none yet) and its plain
    // value, clamped: a parameter that has not moved is not converted again at each block.
    std::array<uint32_t, kParamCount> lastNorm_ = [] {
        std::array<uint32_t, kParamCount> a{};
        a.fill(0x7fc00001u);  // a NaN that getValue() does not return
        return a;
    }();
    std::array<float, kParamCount> lastPlain_{};
    std::vector<MidiEvent> midi_;  // events of the block: 4096 reserved by the constructor, never grown
    uint64_t preparedOutputs_ = 0;  // track outputs enabled at prepareToPlay (bit t = track t); the others stay silent
    std::vector<float> click_;  // metronome of the block, as long as the longest block announced
    float outputGain_ = 1.0f;   // Output of the main window at the end of the last block, ramped from it

    std::unique_ptr<juce::AudioProcessorEditor> background_;
    bool backgroundWanted_ = false;
    bool backgroundSkip_ = false;  // its own destruction: no other one after it
    bool controllersWanted() const;
    // The pads played on the MIDI threads, to the audio thread.
    struct GridPadEvent {
        uint16_t kind = 0;
        uint8_t target = 0, velocity = 0;
        double ms = 0;
    };
    std::mutex gridWrite_;  // the writers, never the audio thread
    juce::AbstractFifo gridFifo_{256};
    std::array<GridPadEvent, 256> gridBuffer_{};
    // On-screen playing, from the editor to the audio thread.
    juce::AbstractFifo screenFifo_{256};
    std::array<std::array<uint8_t, 4>, 256> screenBuffer_{};  // command (UiCommand), then 3 bytes
    EngineStatusTap engineStatus_;  // audio thread → editor (triple buffer)
    // Host notes, from the audio thread to the editor.
    juce::AbstractFifo hostNoteFifo_{256};
    std::array<std::array<uint8_t, 3>, 256> hostNoteBuffer_{};
    // MIDI monitor, from the audio thread to the editor.
    juce::AbstractFifo monitorFifo_{256};
    std::array<MonitorMessage, 256> monitorBuffer_{};
    // The bytes of the SysEx of the monitor, in order, beside the messages: monitorKept_ the count each
    // message has in monitorBytes_ (0: none). Written before their message, read after it.
    std::array<uint16_t, 256> monitorKept_{};
    juce::AbstractFifo monitorByteFifo_{65536};
    std::array<uint8_t, 65536> monitorBytes_{};
    // MIDI learn: messages caught for the editor (neither engine nor host notes).
    MidiCapture capture_;
    // MIDI learn with the editor closed, on the message thread: the user's map (JSON), the map in use (the
    // user's and the project's merged), what each binding remembers, the decoder of NRPNs and 14-bit CCs, the project
    // map it was built with.
    void rebuildClosedMap();
    void applyClosedMidi(const std::array<uint8_t, 3>& message);
    std::string globalMap_;
    MidiMap closedMap_;
    // The map with the editor closed and what it was built from: set by createPluginFilter on any host thread while the
    // service timer may already read it on the message thread (bug review 26/11/2026).
    std::recursive_mutex closedLock_;
    std::vector<MidiFollow> closedFollow_;
    MidiDecoder closedDecoder_;
    std::string closedProject_;
    uint8_t closedFirst_ = 0;
    uint64_t closedExtras_ = 0;
    bool editorOpen_ = false;
    juce::AbstractFifo learnFifo_{256};
    std::array<std::array<uint8_t, 3>, 256> learnBuffer_{};

    // Parameters changed by a CC, to pass on to the host through the message thread.
    juce::AbstractFifo notifyFifo_{1024};
    std::array<int, 1024> notifyBuffer_{};  // parameter indices

    // Non-automatable settings (state) and their versions, under controlLock_. The versions travel in each Snapshot:
    // the audio thread redoes the costly parts (Chipdrum kit, current pattern) only when theirs changes; it compares
    // the buffers of the samples. extrasVersion_ tells the editor, without the lock, that the state changed.
    mutable std::mutex controlLock_;
    NonParamState extras_;  // the non-automatable state; the audio thread only sees snapshots of it
    uint64_t kitVersion_ = 1;  // bumped when the Chipdrum kit changes (the audio thread then rebuilds it)
    uint64_t patternSerial_ = 1;  // the engine takes the state's current pattern (preparation, state read back)
    std::atomic<uint64_t> extrasVersion_{1};
    std::atomic<uint64_t> stateLoads_{0};  // states applied by applyState
    // Program shown by the host and program asked for by it, loaded by the next serviceMessageThread (-1: none).
    std::atomic<int> program_{0}, pendingProgram_{-1};
    void applyProgram(int index);  // message thread: loads program index into the focused track
    RegisterTake take_;  // last take of the recorder, under controlLock_

    pluginui::EditorSession session_;  // message thread

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StymProcessor)
};

}  // namespace stym::plugin
