// STYM2149 — pluginui: what the main window asks of its host (JUCE editor, capture tool, tests)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The window knows neither JUCE nor the processor: it reads and writes the plain parameter values (Parameters.h),
// reads and changes the non-automatable state, sends the screen's notes and the sequencer commands, reads the engine
// status and keeps its editor state at the host (Session.h). Everything happens on the message thread.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/AudioExport.h"
#include "plugincore/MidiLearn.h"
#include "plugincore/MidiMonitor.h"
#include "plugincore/State.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/Session.h"
#include "ymio/ByteSink.h"

namespace stym::pluginui {

// Implemented by the plugin editor (StymEditor, PluginEditor.h), the capture tool (FakeHost, tools/gemshot) and the
// test hosts (tests/gemui); MainWindow keeps a reference to it for its whole life. Every host provides the pure
// virtual functions; the others have a default for a host without files or engine, which does nothing.
class Host {
public:
    virtual ~Host() = default;

    // Parameters, as plain values. A setting from the interface is a gesture: begin, one or more values, end.
    // index: plugin::paramIndex (0 to kParamCount - 1, Parameters.h); plain: the value in the unit and range of its
    // ParamSpec.
    virtual float param(int index) const = 0;           // current plain value, as the host holds it
    virtual void beginGesture(int index) = 0;           // the user starts changing it (host undo, automation write)
    virtual void setParam(int index, float plain) = 0;  // new value, inside a gesture; clamped to its spec
    virtual void endGesture(int index) = 0;             // the user lets go of the control

    // Non-automatable state: version number (changes on every modification, state read back included), reading,
    // modification (the host publishes the result to the audio thread).
    // MainWindow::tick compares extrasVersion() with the one it last saw and reads extras() again only when it moved.
    // extras() returns a copy (it may allocate: message thread only). editExtras calls `edit` once, synchronously, on
    // a copy of the state, then sanitizes and publishes it; `edit` must not call back into the Host (the plugin holds
    // its control lock meanwhile).
    virtual uint64_t extrasVersion() const = 0;
    virtual plugin::NonParamState extras() const = 0;
    // Counts the states the host restored (a DAW's project or preset): the editor forgets its windows' Cancel
    // snapshots when it moves.
    virtual uint64_t stateLoads() const { return 0; }
    virtual void editExtras(const std::function<void(plugin::NonParamState&)>& edit) = 0;
    // The player switched to pattern idx during playback (ymseq::Project::applied): the state follows it without
    // being published again to the audio thread, which already plays it (the plugin: StymProcessor::followPattern).
    // Returns false when the state could not follow that way (a pattern not created yet): the caller then edits it
    // with editExtras.
    virtual bool followPattern(int /*idx*/) { return false; }
    // Programs: the editor loaded program `program` (Init, a factory sound) into the focused track. The
    // plugin keeps it in the state and has the host show it; a host without programs (tests) keeps it in the state.
    virtual void programLoaded(int program) {
        editExtras([program](plugin::NonParamState& s) { s.program = uint16_t(program); });
    }

    // On-screen playing (plugin::MidiEvent::screen): note on/off, CC 120 (manual playing cut), CC 123 (panic).
    // Raw MIDI bytes (status with its channel, two data bytes); pushed into a fixed FIFO for the audio thread, dropped
    // when it is full.
    virtual void screenMidi(uint8_t status, uint8_t data1, uint8_t data2) = 0;
    // A message of a controller's port played as a keyboard (the Exquis's Notes, a controller without a grid): to the
    // engine as from a MIDI input, its channel kept (MPE: its notes' bend, pressure and slide).
    virtual void controllerMidi(uint8_t status, uint8_t data1, uint8_t data2) { screenMidi(status, data1, data2); }
    // Note on and off received from the host (MIDI, not on-screen playing), CC 120 and 123 (all cut), in order of
    // arrival: true and `message` filled while some are left (lit keys, recording into the sequencer, like press and
    // release in the prototype).
    virtual bool hostNote(std::array<uint8_t, 3>& message) = 0;
    // MIDI monitor (Options > MIDI monitor): every message received from the host, learned ones included, in
    // order of arrival, but the MIDI clock and active sensing; a SysEx as its first data bytes and its length.
    // true and `message` filled while some are left. A host without MIDI (tests) has none. `sysEx`: a SysEx's bytes,
    // F0 and F7 included, its first plugin::kSysExKept at most; empty for any other message, or when they could
    // not be kept (a queue full).
    virtual bool monitorMidi(plugin::MonitorMessage& /*message*/, std::vector<uint8_t>& /*sysEx*/) { return false; }
    // MIDI learn: learned CCs and notes, which the host keeps for the interface instead of the engine,
    // and armed control (the next CC or the next note played is taken for it, once). The caught messages come back
    // through learnMidi, in order of arrival: true and `message` filled while some are left.
    // setMidiCapture replaces the whole set of learned keys (the host copies it for the audio thread); armed: catch
    // the next CC or note once. learnMidi is polled from MainWindow::tick until it returns false.
    virtual void setMidiCapture(const plugin::MidiKeys& keys, bool armed) = 0;
    virtual bool learnMidi(std::array<uint8_t, 3>& message) = 0;
    // The messages of each MIDI input with the name of its port (the standalone application; a plugin gets its
    // inputs merged by the host): true and `port`, `message` filled while some are left, polled from MainWindow::tick.
    // portsTagged: the host gives them, so that what is learned keeps the port of a Keyboard input too.
    virtual bool portMidi(std::string& /*port*/, std::array<uint8_t, 3>& /*message*/) { return false; }
    virtual bool portsTagged() const { return false; }

    // Sequencer, through the same queue as on-screen playing (Driver.h, UiCommand): Play, Stop (no effect in Host
    // sync), choice of a pattern (a; when stopped at once, when playing at the end of the loop), preview of a grid
    // note (a track, b note, c accent 0-127), jump to a Song entry (a, 0 to 65535), audition of a Chipdrum kit
    // instrument (a slot 0-7, Audition button of the Drum Kit window), preview of a DMA track sample (a slot 0-7, Play
    // button of the DMA window), preview of a Digidrum slot (a slot 0-7, Play button of the Digidrums editor);
    // for these two, b 1 stops the preview.
    // Play: a = the step + 1 to start from (0: the start); with b = 1, a is the Song entry to play from;
    // with b = 2, the Song goes on from where the last Stop left it.
    // LoopSteps: a first step, b last step played in a loop outside the Song; a < 0: no loop.
    // Session: a track (-1 all: a scene), b pattern launched at the next loop (-1: the track stops);
    // a = -2: back to the arrangement; c = 1: launched with Alt, the clip's curves the other way.
    enum class SeqCommand : uint8_t {
        Play, Stop, Select, Preview, SongJump, DrumPreview, DmaPreview, DigiPreview, LoopSteps, Session,
        InsPreview,  // a track, b note, c instrument (1 to 4096) played instead of the track's sound; c >> 16:
                     // the velocity (0: 127)
        Locate,      // a Song entry, b its step counted over its repeats, c its pass
        Pad,         // drum pad a (0-15: the Chipdrums 1-8, the Digidrums 1-8) hit at velocity b (0: released),
                     // played as on the Drum pads channel
        Pause,       // a 1 pauses the playback (notes cut, position kept), 0 takes it up
        SamplePreview,  // frames b to c (excluded, up to 2^24) of slot a & 255, a >> 8 bit 0 DMA (otherwise a
                        // Digidrum), bit 1 in a loop, bit 2 a Digidrum's 8-bit source, bit 3 from 200 ms before c (the
                        // joint); the SAMPLE EDITOR's Listen
        ListenTable     // the notes played on track a take pitch table b of the bank (0: none again); the
                        // Modulation window's Listen with a table of the bank shown
    };
    // Queued for the audio thread like screenMidi (never blocks; dropped when the queue is full). The meaning of a, b
    // and c depends on the command, as listed above.
    virtual void seqCommand(SeqCommand command, int a = 0, int b = 0, int c = 0) = 0;

    // Grid controller of the Session view: the MIDI ports that have an input and an output of the same name,
    // the one opened ("" closes it; false if it cannot be opened), the messages read from it (true and `message`
    // filled while some are left; its notes do not reach the instrument) and the messages sent to it (lights, SysEx).
    // None without MIDI devices (in a host that lends none, the tests).
    virtual std::vector<std::string> gridPorts() { return {}; }
    // Every MIDI port, its input turned on or not (a keyboard's screen).
    virtual std::vector<std::string> allGridPorts() { return gridPorts(); }
    virtual bool openGridPort(const std::string& port) { return port.empty(); }
    virtual bool gridMessage(std::vector<uint8_t>& /*message*/) { return false; }
    virtual void sendGrid(const std::vector<uint8_t>& /*message*/) {}
    // The pads the grid's port plays itself on its MIDI thread, by the note a pad sends: 0x100 | note (a note
    // as from the keyboard), 0x200 | pad (a drum pad), -1 the interface's; and what the message last read by
    // gridMessage played that way (-1: nothing, the interface plays it).
    virtual void setGridDirect(const std::array<int16_t, 128>& /*table*/) {}
    // Note repeat on those pads: every periodMs (0: off), on the beat (phase 0 to 1 now, -1 stopped; beatMs).
    virtual void setGridRepeat(double /*periodMs*/, double /*phase*/, double /*beatMs*/) {}
    // Several controllers: the grid functions above act on the port `id` selected (0: the first
    // controller's; another id: an extra controller's own port, made on its first use).
    virtual void selectGrid(int /*id*/) {}
    virtual int gridPlayed() { return -1; }
    // Shift held on the computer's keyboard now (Shift + a grid pad edits the clip), false without one.
    virtual bool shiftHeld() { return false; }
    // Mackie Control surface of the Mixer: a port of its own, as the grid's (an input and an output of the
    // same name, its messages kept from the instrument), with a short echo filter.
    virtual std::vector<std::string> surfacePorts() { return {}; }
    virtual bool openSurfacePort(const std::string& port) { return port.empty(); }
    virtual bool surfaceMessage(std::vector<uint8_t>& /*message*/) { return false; }
    virtual void sendSurface(const std::vector<uint8_t>& /*message*/) {}
    // Its extender: the surface functions above act on the port of `unit` selected (0 the surface, 1 the
    // extender).
    virtual void selectSurface(int /*unit*/) {}
    // Port scout (Indus, 12/12/2026 21:27): the ports named opened together for a moment, outside the grid's and
    // the surface's (an input and its output of the same name, the standalone's input turned off meanwhile, as a grid's),
    // to find a Mackie Control surface by its answer to the protocol's query, or the port of a pad pressed or a fader
    // moved. scoutMessage: the oldest message of any of them and its port (false: none). Nothing without MIDI devices.
    virtual void openScout(const std::vector<std::string>& /*ports*/) {}
    virtual bool scoutMessage(std::string& /*port*/, std::vector<uint8_t>& /*message*/) { return false; }
    virtual void sendScout(const std::string& /*port*/, const std::vector<uint8_t>& /*message*/) {}
    virtual void closeScout() {}
    // MIDI learn feedback: the MIDI outputs, the one opened for the values sent back to the controller (""
    // closes it; false if it cannot be opened), and a message sent on it at once. None without MIDI devices.
    virtual std::vector<std::string> feedbackPorts() { return {}; }
    virtual bool openFeedbackPort(const std::string& port) { return port.empty(); }
    virtual void sendFeedback(const std::vector<uint8_t>& /*message*/) {}
    // The integrated loudness of the Master starts again (the Mixer's LUFS).
    virtual void resetLoudness() {}

    // Last published engine status, nullptr if nothing new since the previous call. The pointer stays valid until the
    // next call (it points into the host's triple buffer); copy what must be kept.
    virtual const plugin::EngineStatus* engineStatus() = 0;

    // Editor state kept while the plugin lives (tools, view, undo, open windows).
    virtual EditorSession& session() = 0;

    // Context.
    virtual bool standalone() const = 0;  // true in the standalone application, false in a plugin host or a test
    // Number of this copy of the standalone application, shown after STYM2149 in the main window's title from
    // 2 on; 1 in a host.
    virtual int copyNumber() const { return 1; }
    // STYM2149 Synth (Indus, 14/11/2026): the instrument of its own, built with STYM_SYNTH_APP, whose main
    // window is the Synth view of STYM2149 and nothing else: no Studio or Player view, no Step Sequencer, Tracker, Song
    // or Mixer.
    virtual bool synthApp() const { return false; }
    virtual std::string midiStatus() const = 0;  // text of the "MIDI:" indicator
    virtual std::string version() const = 0;  // "1.2.3 build N (commit)", for the Information box
    virtual void quit() = 0;                     // standalone application only
    // Full screen of the standalone application (Indus, 13/11/2026 23:42): whether the host offers it, whether
    // it is on, the switch (kept as the "fullScreen" preference), and the desktop that fills the screen while it is on
    // (its width and height, 0 0 out of it): as many columns and rows as the screen holds at a whole zoom.
    virtual bool canFullScreen() const { return false; }
    virtual bool fullScreen() const { return false; }
    // Options > Always on top of the Player (Indus, 25/12/2026 10:27): the standalone application's window kept
    // over the other windows; a plugin's window is the host's (false, greyed).
    virtual bool canStayOnTop() const { return false; }
    virtual void setOnTop(bool /*on*/) {}
    virtual void setFullScreen(bool /*on*/) {}
    virtual std::array<int, 2> fullScreenDesk() const { return {0, 0}; }
    // The desktop that full screen would show at Options > Zoom `percent`, on the screen of the window (Indus,
    // 26/12/2026 19:04, a zoom whose desktop cannot hold the main window greyed); 0 0 out of full screen.
    virtual std::array<int, 2> fullScreenDeskAt(int /*percent*/) const { return {0, 0}; }
    // The standalone window's place on the screen, "x,y" ("" unknown, and in full screen), and the window moved there
    // (Indus, 23/12/2026 16:58, full screen left, the window back where it was).
    virtual std::string windowPlace() const { return {}; }
    virtual void setWindowPlace(const std::string& /*place*/) {}
    // The tallest desktop that the editor's window shows whole on its screen at its zoom, 0 where unknown (Indus,
    // 06/12/2026 18:43): the compact view grows no taller for a window, which is cut with a scroll bar instead.
    virtual int screenDeskHeight() const { return 0; }
    // Options > Zoom (Indus, 20/11/2026 16:21 and 17:05): the zoom of the mode shown, in percent, 0 where the
    // host cannot zoom. In a window, the editor's size (100 %: the desktop at 5/8 of its pixels); in full
    // screen, the desktop's pixels larger or smaller than the automatic zoom (100 %), the desktop filling the screen
    // with fewer or more columns. Each mode keeps its own ("zoom" and "fullZoom" preferences).
    virtual int zoom() const { return 0; }
    virtual void setZoom(int /*percent*/) {}
    // Audio and MIDI settings of the standalone application (Options > Audio/MIDI settings menu); a plugin has
    // none: the host chooses.
    virtual bool hasAudioSettings() const = 0;
    // The devices of the standalone application, which the GEM window Audio/MIDI settings shows and changes in place of
    // JUCE's dialogue, with the same rows (Indus, 07/11/2026 11:13). A host without devices (a plugin, the
    // tests) has none: an empty AudioDevices.
    struct AudioDevices {
        std::vector<std::string> types;  // the audio device types (Windows Audio, ASIO...); a row only when > 1
        int type = -1;  // index into types, -1 when none is chosen
        // The type opens one device for its inputs and outputs (ASIO): the row is named Device, not Output.
        bool oneDevice = false;
        std::vector<std::string> outputs;
        int output = -1;     // -1: << none >>
        bool open = false;   // a device is open: the rows of its channels, rate and buffer
        std::vector<std::string> pairs;  // the output channels, two by two ("Output 1 + 2")
        std::vector<bool> pairOn;  // one per entry of pairs: that pair is enabled
        std::vector<int> rates;  // Hz
        int rate = 0;  // the current rate in Hz (one of rates), 0 when no device is open
        std::vector<int> buffers;  // samples
        int buffer = 0;  // the current buffer size in samples (one of buffers)
        bool controlPanel = false;  // the device has its own control panel (ASIO): Control Panel and Reset Device
        struct Midi {
            std::string name, id;  // name shown; id: the device identifier given back to setMidiInput
            bool on = false;       // the input is enabled
            bool operator==(const Midi&) const = default;
        };
        std::vector<Midi> midi;  // the MIDI inputs
        bool bluetooth = false;  // Bluetooth MIDI pairing is available (macOS, iOS, Android)
        bool operator==(const AudioDevices&) const = default;
    };
    virtual AudioDevices audioDevices() const { return {}; }
    // Changes on every change of the devices (one chosen, one plugged or unplugged): the window reads them again.
    virtual uint64_t audioDevicesVersion() const { return 0; }
    // The devices of the type scanned again (the window opens, as JUCE's does).
    virtual void scanAudioDevices() {}
    // The changes, as JUCE's dialogue makes them; the text of the error when the device cannot be opened, empty
    // otherwise. output -1: none.
    virtual std::string setAudioType(int /*type*/) { return {}; }
    virtual std::string setAudioOutput(int /*output*/) { return {}; }
    virtual std::string setAudioRate(int /*hz*/) { return {}; }
    virtual std::string setAudioBuffer(int /*samples*/) { return {}; }
    virtual std::string flipAudioPair(int /*pair*/) { return {}; }  // enables or disables output pair `pair`
    virtual void playTestSound() {}           // JUCE's test tone on the open device
    virtual void showAudioControlPanel() {}   // the driver's own panel (when AudioDevices::controlPanel)
    virtual void resetAudioDevice() {}        // closes and reopens the device (ASIO's Reset Device)
    virtual void setMidiInput(const std::string& /*id*/, bool /*on*/) {}  // id: AudioDevices::Midi::id
    virtual void pairBluetoothMidi() {}       // the system's Bluetooth MIDI pairing dialogue
    // Sample files: the audio formats the host decodes, as the filters of a file dialog ("*.wav;*.aiff").
    virtual std::string audioFilePatterns() const { return "*.wav;*.aif;*.aiff"; }
    // Loads an audio file into a Digidrum slot, chosen in the Digidrums window or dropped on its drawing: the
    // host converts the sample (4-bit values and 8-bit source at the slot's rate, name taken from the file, the whole
    // sample played) and hands it to MainWindow::applySampleLoad; an alert when the file cannot be decoded. A
    // host without files (tests) does nothing.
    virtual void loadDigidrum(int /*slot*/, const std::string& /*path*/) {}
    // The same for a slot of the DMA sound: audio file resampled at the slot's rate, mono or stereo
    // depending on its setting, or raw file (.raw, .spl, .sam) taken byte for byte.
    virtual void loadDmaSample(int /*slot*/, const std::string& /*path*/) {}

    // Register recorder: state (take armed or rolling, its chip and its frames), take kept with the
    // project (frames, replay tick, chip), arming on a chip and stop, clearing of the kept take. A host without an
    // engine (tests) records nothing.
    struct Recorder {
        enum class State : uint8_t { Idle, Armed, Rolling };
        State state = State::Idle;
        int chip = 0;             // chip armed or recorded: 0 to 15
        uint32_t frames = 0;      // frames recorded by the take in progress
        uint32_t takeFrames = 0;  // kept take: 0, none
        uint32_t takeHz = 50;     // replay tick of the kept take, in frames per second
        int takeChip = 0;         // chip of the kept take
        bool operator==(const Recorder&) const = default;
    };
    virtual Recorder recorder() const { return {}; }  // polled by the Recorder window and the Player view
    virtual void armRecorder(int /*chip*/) {}  // arms a take on chip 0 to 15; it rolls when playback starts
    virtual void disarmRecorder() {}           // stops the take (it becomes the kept one) or disarms
    virtual void clearRecording() {}           // forgets the kept take
    // Copy of the kept take (export of the Recorder window); empty if there is none.
    virtual plugin::RegisterTake recordedTake() const { return {}; }

    // YM Player: tune read from File > Play, played in place of the engine output.
    // loadYm returns the alert of a refused file (empty: loaded, stopped). A host without an engine (tests) loads
    // nothing. ymPlayer() is a snapshot of the player's state, polled by the windows at every tick.
    struct YmPlayer {
        bool loaded = false, playing = false, sndh = false;
        bool project = false;    // a project played, not a tune
        std::string name;        // name line (#ymName)
        std::string title, author, file;  // of the tune: its tags, the file's name (a project: its name)
        plugin::PlayerFileTags tags;      // a project's: what its file told, for the name of its export
        int subsong = 1, subsongs = 1;  // subsong played, 1-based, and how many the tune has
        uint32_t loads = 0;  // tunes and projects loaded so far: a new count, a new title, even the same file
        uint32_t position = 0;   // frame in the tune (0 = first)
        uint32_t frames = 0;     // frames of one pass (0: unknown)
        // The length of a tune whose tags give none: 1 being measured, 2 measured (frames set, its loop going
        // back to `loopFrame`), 3 no loop found; 0 otherwise (known from its tags, or a project).
        int measure = 0;
        // The frame its loop goes back to: a YM dump's loop frame, an SNDH's measured loop; 0 otherwise.
        uint32_t loopFrame = 0;
        uint64_t played = 0;     // frames played since the start (Driver::YmStatus::frames), the passes of Per title
        // Normalize: the loudness of what plays, asked by ymMeasureLoudness: 0 not measured, 1 being measured,
        // 2 measured (`lufs`, integrated, and `peak`, linear).
        int loudness = 0;
        float lufs = -200, peak = 0;
        int rate = 50;           // frames per second
        std::array<uint8_t, 14> regs{};  // R0 to R13 of the player's chip after the last block played
        // What channels A, B and C sound, held (Driver::YmStatus::channels): VOICES' level of a channel with
        // its tone and noise off, whose volume plays samples (a module on the ST).
        std::array<float, 3> channels{};
        // The STE's DMA sound (Indus, 11/11/2026 05:24): an SNDH's DAC (Driver::YmStatus::dma), a project's
        // loudest DMA track; 1 for a sample at full scale. VOICES' DMA row on the STE.
        float dmaLevel = 0;
        // Channels A, B and C playing a sample (Driver::YmStatus::digi): bit c set when channel c plays a
        // digi; the VOICES box shows a D for it.
        uint8_t digi = 0;
        // The tune or project plays the STE's DMA sound (Indus, 12/11/2026 00:49): an SNDH whose routine starts
        // the DMA (plugin::YmTune::steDma), a project on an STE with a DMA sample (projectPlaysDma). The Player and the
        // Player view switch Computer to STE and grey out ST while it is loaded.
        bool steDma = false;
        bool loop = false;       // Loop: the tune plays its loop, the project starts again at its end
        int entry = -1, entries = 0;  // a project played as a Song: entry played and playable entries
        double clock = 2000000;       // Hz of the player's chip (the notes of the Player view's voices)
        bool ended = false;           // stopped at its end, without Loop (the Player view's playlist goes on)
        // Speed of the playback in percent and Pitch Follows (Indus, 05/11/2026 13:40-13:41).
        int speed = 100;
        int speedCenti = 10000;  // the same in hundredths of a percent
        bool follows = false;
        // A project whose every track switched on plays DMA (the channels of a module on the STE, Indus, 05/11/2026
        // 10:56): its DMA tracks in order (plugin::dmaOnlyTracks), each with its number as shown (DMA 1 to 8
        // in 3 channels, the track's number in 16 to 64), its level (1: a sample at full scale), the sample it plays
        // (DMA slot, -1: none) and its name, and its note (-1: none). Empty otherwise, and when the YM plays them
        // (an ST).
        struct DmaTrack {
            int number = 1;            // the track's number as shown
            float level = 0;           // 0 to 1 (1: a sample at full scale)
            int slot = -1, note = -1;  // DMA slot and MIDI note playing, -1: none
            std::string name;          // the sample's name
            bool operator==(const DmaTrack&) const = default;
        };
        std::vector<DmaTrack> dma;  // see above; empty unless the project plays only DMA tracks on an STE
        // A project's voice mode (Indus, 27/11/2026), as plugin::voiceMode gives it (ymengine::VoiceMode); -1
        // a tune. VOICES shows a project in Multi-PSG one PSG at a time, and one in 16 to 64 channels as meters.
        int voiceMode = -1;
        // Multi-PSG: each PSG's registers, what its channels sound (as `channels`), its channels playing a sample
        // (as `digi`), its DMA level on an STE (as `dmaLevel`, -1 an ST), its DMA tracks (bit t) and its clock.
        struct Psg {
            std::array<uint8_t, 14> regs{};
            std::array<float, 3> channels{};
            uint8_t digi = 0;
            float dmaLevel = -1;
            uint64_t dmaTracks = 0;
            double clock = 2000000;
            bool operator==(const Psg&) const = default;
        };
        std::vector<Psg> psgs;  // Multi-PSG only, one per PSG
        // 16 to 64 channels: the tracks shown (the mode's) and those whose DMA plays in stereo (bit t: L and R).
        int tracks = 0;
        uint64_t stereoTracks = 0;
        // What each of those tracks plays now (instrument, generator, note, T N E or a sample), read at each poll:
        // commands may change a track's instrument and generator during a song.
        std::vector<ymengine::Engine::TrackNow> now;
        bool operator==(const YmPlayer&) const = default;
    };
    // bytes: the whole file (YM, LHA-packed YM, SNDH, ICE-packed SNDH...); fileName: its name, for the format and the
    // name line. Builds the playback on the message thread and hands it to the audio thread.
    virtual std::string loadYm(std::string_view /*bytes*/, const std::string& /*fileName*/) { return "Unsupported file"; }
    // Without a gap (Indus, 24/12/2026 09:26): a YM dump or an SNDH (`subsong` of it) queued to play from the
    // sample after the end of the tune heard (without Loop), which counts as a load (YmPlayer::loads) once it plays;
    // false when the host cannot (nothing queued). ymUnqueue drops it; a load, a seek or a subsong drop it too.
    virtual bool ymQueue(std::string_view /*bytes*/, const std::string& /*fileName*/, int /*subsong*/) { return false; }
    virtual void ymUnqueue() {}
    // A project played in the YM Player instead of a tune (File > Play, a maxYMiser, YM-Tracker, XM or MOD song
    // converted, or a STYM2149 file): a second engine plays it from the start of its Song (`song`) or of its current
    // pattern, then stops; the plugin's project is untouched. `name`: the name line; `tags`: what the file tells of
    // itself, for the tags of the export; `length`: the one its file holds, not measured again.
    // Returns the alert of a refusal (empty: loaded, stopped).
    virtual std::string playProject(const plugin::ParamValues& /*values*/, const plugin::NonParamState& /*extras*/,
                                    bool /*song*/, const std::string& /*name*/, const plugin::PlayerFileTags& /*tags*/,
                                    const plugin::ProjectLength* /*length*/ = nullptr) {
        return "Unsupported file";
    }
    virtual YmPlayer ymPlayer() const { return {}; }
    virtual void ymPlay(bool /*on*/) {}  // play (true) or pause (false) what is loaded, from the current position
    // Listen of the subsong box: the YM Player's sound left out of the main window's oscilloscope and meters.
    virtual void ymApart(bool /*on*/) {}
    // Music of the Information box: on keeps aside what the YM Player holds (tune or project, subsong,
    // position, Loop, speed) while the box plays the demo songs in it; off closes what it plays and gives the kept
    // one back, stopped where it was.
    virtual void ymBorrow(bool /*on*/) {}
    virtual void ymRewind() {}                  // back to the start of the current subsong, and plays
    virtual void ymSubsong(int /*subsong*/) {}  // 1-based; restarts at the subsong's first frame
    virtual void ymClose() {}                   // unloads: the engine's output is heard again
    // Cross-fade of the Player view's playlist: the next tune or project loaded fades in over `seconds` from
    // the playback heard; volume of the playback, 0 to 1, never applied to an export.
    virtual void ymCrossfade(double /*seconds*/) {}
    // Fade out/in of the playlist: what plays fades out over `seconds`; the next tune or project loaded fades
    // in over `seconds` (plugin::Driver::ymFadeOut, ymFadeIn).
    virtual void ymFadeOut(double /*seconds*/) {}
    virtual void ymFadeIn(double /*seconds*/) {}
    virtual void ymVolume(float /*gain*/) {}  // linear gain 0 to 1, ramped by the driver
    // Normalize: the gain of the title played (linear, 1/16 to 4), glided by the driver; the loudness of the
    // title played measured on a worker (YmPlayer::loudness).
    virtual void ymNormalize(float /*gain*/) {}
    virtual void ymMeasureLoudness() {}
    // Speaker of the playback: a plugin::MonitorSpeaker::Model (0 Direct, 1 or 2 a 12- or 14-inch
    // monitor), never applied to an export.
    virtual void ymMonitor(int /*model*/) {}
    // The Player view's own Computer for the player's chip: 0 ST, 1 STE, -1 the project's.
    virtual void ymComputer(int /*computer*/) {}
    // The voices cut and the stereo width of the playback (the Player view): plugin::Driver::ymVoiceMute and
    // ymStereo; never applied to an export.
    virtual void ymVoiceMute(uint8_t /*mask*/) {}
    // What the Player view cuts of a project in Multi-PSG and 16 to 64 channels: bit t of `tracks` track t,
    // bit 3k + c of `channels` channel c of PSG k (plugin::Driver::ymTrackMutes).
    virtual void ymTrackMutes(uint64_t /*tracks*/, uint64_t /*channels*/) {}
    // The DMA tracks the oscilloscope shows alone (0 every DMA track): plugin::Driver::ymDmaScopeTracks.
    virtual void ymDmaScopeTracks(uint64_t /*tracks*/) {}
    // The track whose sound the engine keeps at the output's rate for the spectrum analyser (-1 none):
    // plugin::Driver::focusScope, EngineStatus::trackFull.
    virtual void focusScope(int /*track*/) {}
    virtual void ymStereo(int /*percent*/, int /*layout*/) {}
    // VBL replay of the playback: plugin::Driver::ymVbl, 0 to 2 a VBL of the ST, -1 the tune's own rate.
    virtual void ymVbl(int /*preset*/) {}
    // Speed of the playback: one of plugin::kYmSpeeds or, typed in Custom, any of plugin::kYmSpeedMin to
    // kYmSpeedMax, and Pitch Follows (the pitch with the speed) or Fixed; see plugin::Driver::ymSpeed.
    virtual void ymSpeed(int /*percent*/, bool /*follows*/) {}
    // The same in hundredths of a percent (10000: 100 %), for the VBL speeds of the Speed menu (Indus, 06/11/2026
    // 10:18, 59.96 Hz 119.92 %, 71.2 Hz 142.4 %); see plugin::Driver::ymSpeedCenti.
    virtual void ymSpeedCenti(int centi, bool follows) { ymSpeed((centi + 50) / 100, follows); }
    // Loop and Rewind / Fast Forward of the YM PLAYER window (5 seconds of a tune): see
    // plugin::Driver::ymLoop and ymSkip; its position slider: ymSeek, a frame of the tune.
    virtual void ymLoop(bool /*on*/) {}
    virtual void ymSkip(int /*d*/) {}
    virtual void ymSeek(uint32_t /*frame*/) {}
    // Export of the window: a job that renders what the player holds (the tune at its subsong with the
    // plugin's output settings, or the project) into a file, run by the export worker; built on the message thread
    // with a copy of what it needs. Empty when nothing is loaded (or a host without an engine).
    using YmExportJob = std::function<std::optional<plugin::AudioExport>(const plugin::PlayerExportSettings&,
                                                                         ymio::ByteSink&, const std::atomic<bool>&)>;
    virtual YmExportJob ymExportJob() const { return {}; }

    // User preferences (shared by every instance: window size, tooltips, note names...).
    // Plain string key/value pairs; preference returns `fallback` for a key never set; setPreference stores the value
    // in the shared preferences file.
    virtual std::string preference(std::string_view key, std::string_view fallback) const = 0;
    virtual void setPreference(std::string_view key, std::string_view value) = 0;
    // A preference taken out: `fallback` again for preference (a Preset's settings left at their default).
    virtual void removePreference(std::string_view /*key*/) {}
    // An on/off preference (optimisation review 27/11/2026, OU21): on by default, anything but "0" is on; off by
    // default, "1" alone is on.
    bool prefOn(std::string_view key, bool on) const {
        return on ? preference(key, "1") != "0" : preference(key, "0") == "1";
    }
    // The user's language (ISO 639 code: "fr", "fr-FR"): language of the tooltips as long as the user has not chosen
    // one.
    virtual std::string systemLanguage() const { return "en"; }
    // Tooltip languages: the .po files of the user's Languages folder, next to the preferences file, then
    // those installed with STYM2149 (French, German, Spanish, Portuguese, Italian), each folder by name. A host without
    // files has none: English only.
    struct TextFile {
        std::string name;  // "nl.po"; for openLanguagesFolder, a name in the folder ("template.pot")
        std::string text;  // the whole file, UTF-8
        bool installed = false;  // from the folder the installer fills, not the user's
    };
    virtual std::vector<TextFile> languageFiles() const { return {}; }
    // Folder of the languages installed with STYM2149, as the read-me of the user's folder names it (empty: unknown).
    virtual std::string installedLanguagesFolder() const { return {}; }
    // Settings > Languages folder: creates the user's folder if needed, writes the given files
    // into it (template, read-me) and shows it in the system's file browser. False if the folder cannot be made.
    virtual bool openLanguagesFolder(const std::vector<TextFile>& /*files*/) { return false; }
    // Layout of the system keyboard, "qwerty", "azerty" or "qwertz": the one Auto plays and draws in Settings >
    // Keyboard layout.
    virtual std::string keyboardLayout() const { return "qwerty"; }
    // Settings > Renderer: whether the system offers a choice of how the window reaches the screen, the
    // preference "renderer" being "software" (default), "direct2d" (Windows) or "opengl" (where the build has it);
    // rendererOffers tells which.
    virtual bool rendererChoice() const { return false; }
    virtual bool rendererOffers(const std::string& value) const { return value == "software"; }
    // Whole project replaced (File > Load > Project): parameter values and non-automatable state, like a state
    // read back (the current pattern becomes the engine's); the recorder's take is kept. By default: each parameter
    // changed by a gesture, then the non-automatable state replaced.
    virtual void loadProject(const plugin::ParamValues& values, const plugin::NonParamState& extras) {
        for (int i = 0; i < plugin::kParamCount; ++i) {
            if (param(i) == values[size_t(i)]) continue;
            beginGesture(i);
            setParam(i, values[size_t(i)]);
            endGesture(i);
        }
        editExtras([&extras](plugin::NonParamState& s) { s = extras; });
    }
    // Non-automatable state of a new project (File > New): the defaults, with the sequencer clock the plugin
    // starts with (Host sync in a host, Free run in the standalone application).
    virtual plugin::NonParamState newExtras() const { return {}; }
    // Configuration of the standalone application (Indus, 01/11/2026 18:25): the whole state the application
    // reopens at its start (parameters, non-automatable state and the recorder's take, as a host saves them), which
    // Quit no longer keeps. configuration() gives the bytes of a configuration file; loadConfiguration puts the state
    // of such a file in place and returns "" (the reason otherwise: unreadable, newer, another kind);
    // keepConfiguration remembers `path` as this copy's configuration file and `bytes` as the state reopened at the
    // next start; configurationFile() is that file ("" before the first Save or Load). A plugin in a host has none:
    // the host keeps the state with its project.
    virtual std::string configuration() const { return {}; }
    virtual std::string loadConfiguration(std::string_view /*bytes*/) { return "No configuration here"; }
    virtual void keepConfiguration(const std::string& /*path*/, std::string_view /*bytes*/) {}
    virtual std::string configurationFile() const { return {}; }
    // The folder of the automatic saves (Indus, 18/11/2026 14:09): the standalone application's, created if
    // needed; "" where there is none (a plugin in a host, whose project the host saves).
    virtual std::string autosaveFolder() const { return {}; }
    // The user's controllers: a folder per controller (controller.json, controller.lua), created if needed;
    // "" where there is none. makeFolder: a folder created (true if it is there).
    virtual std::string controllersFolder() const { return {}; }
    virtual bool makeFolder(const std::string& /*path*/) { return false; }

    // Text put on the system's clipboard (the MIDI monitor's Copy); nothing in a host without one (tests).
    virtual void copyText(const std::string& /*text*/) {}

    // Files: asynchronous native dialogs (STYM2149_SPEC.md §8: FileChooser, never from the audio thread), then
    // reading or writing of a whole file. Absolute paths in UTF-8. The callback comes on the message thread with the
    // chosen file, and not at all if the user cancels or if the editor is closed in the meantime. A host without files
    // (tests) opens nothing.
    struct FileDialog {
        std::string title;     // "Load project", "Save pattern as"
        std::string patterns;  // filters separated by ";" ("*.json")
        std::string path;      // suggested file (the last one of this kind), otherwise:
        std::string name;      // suggested name, in the last chosen folder (at first, the documents folder)
    };
    virtual void chooseFileToOpen(const FileDialog& /*dialog*/, std::function<void(const std::string& path)> /*done*/) {}
    virtual void chooseFileToSave(const FileDialog& /*dialog*/, std::function<void(const std::string& path)> /*done*/) {}
    // Several files, or a folder when `folder` is set (the Player view's Add...): the paths chosen. By default,
    // one file through chooseFileToOpen and no folder.
    virtual void choosePaths(const FileDialog& dialog, bool folder,
                             std::function<void(const std::vector<std::string>& paths)> done) {
        if (!folder) chooseFileToOpen(dialog, [done = std::move(done)](const std::string& path) { done({path}); });
    }
    // Content of a file (nullopt if it cannot be read or exceeds maxBytes); writing (replaces the file).
    virtual std::optional<std::string> readFile(const std::string& /*path*/, size_t /*maxBytes*/) const {
        return std::nullopt;
    }
    virtual bool writeFile(const std::string& /*path*/, std::string_view /*bytes*/) { return false; }
    // The first `maxBytes` bytes of a file, and bytes written over a file at `offset`, the rest kept (the album's
    // ReplayGain of Record all, review, O1). By default through readFile and writeFile, the whole file.
    virtual std::optional<std::string> readFileHead(const std::string& path, size_t maxBytes) const {
        std::optional<std::string> all = readFile(path, size_t(-1));
        if (all && all->size() > maxBytes) all->resize(maxBytes);
        return all;
    }
    virtual bool patchFile(const std::string& path, uint64_t offset, std::string_view bytes) {
        std::optional<std::string> all = readFile(path, size_t(-1));
        if (!all || offset + bytes.size() > all->size()) return false;
        std::copy(bytes.begin(), bytes.end(), all->begin() + ptrdiff_t(offset));
        return writeFile(path, *all);
    }
    // The files of a folder, not those of its subfolders, as full paths sorted by name (the Player view's playlist);
    // empty if it cannot be read.
    virtual std::vector<std::string> filesInFolder(const std::string& /*folder*/) const { return {}; }
    // The folders of a folder, as full paths sorted by name, hidden ones and links left out (a link back up would
    // never end): the Player view's playlist goes down into them (Indus, 05/11/2026 16:02). Empty if it cannot
    // be read; by default, none.
    virtual std::vector<std::string> foldersInFolder(const std::string& /*folder*/) const { return {}; }
    // A file that is there (the playlist's Remove missing files); by default, one that can be read.
    virtual bool fileExists(const std::string& path) const { return readFile(path, size_t(-1)).has_value(); }
    // The file shown in the system's file manager (the playlist's Show in folder).
    virtual void revealFile(const std::string& /*path*/) {}
    // An installed document (docs/MANUAL.pdf, docs/CONTROLLERS.fr.pdf...) found and opened in the system's viewer
    // (Fuji > Manual, Controllers manual: Indus, 11/12/2026 16:33); by default, none installed.
    virtual bool hasDocument(const std::string& /*name*/) const { return false; }
    virtual bool openDocument(const std::string& /*name*/) { return false; }
    // Files dragged out of the window to the system's file manager or another application (the playlist's lines),
    // during a drag of the mouse; false: not done here (no system drag).
    virtual bool dragFilesOut(const std::vector<std::string>& /*paths*/) { return false; }
    // File written in pieces (WAV and stem exports): a provisional copy, which replaces the file only at its commit();
    // abandoned if it is destroyed before. It can be filled from the export's worker thread. nullptr if the file
    // cannot be created.
    virtual std::unique_ptr<ymio::ByteSink> createFile(const std::string& /*path*/) { return nullptr; }
    // Host sample rate ("Host" choice of the WAV dialog); 0 if unknown.
    virtual uint32_t hostSampleRate() const { return 0; }

    // Patches library: JSON text of the file shared by every project, next to the preferences file (empty if
    // it does not exist); writing replaces it.
    virtual std::string patchLibrary() const = 0;
    virtual void setPatchLibrary(const std::string& json) = 0;
    // Digidrum banks: same principle, a separate file. A host without files (tests) has none.
    virtual std::string digidrumLibrary() const { return {}; }
    virtual void setDigidrumLibrary(const std::string& /*json*/) {}
    // DMA banks: same principle, a third file.
    virtual std::string dmaLibrary() const { return {}; }
    virtual void setDmaLibrary(const std::string& /*json*/) {}
};

// The titles the Player's History keeps (Indus, 25/12/2026 16:22-16:58): Settings > PLAYER > History size,
// 50 by default, 1 to 2000 (kept in the preferences file, a line each).
inline constexpr int kHistoryDefault = 50, kHistoryMin = 1, kHistoryMax = 2000;
inline int historySize(const Host& h) {
    const std::string v = h.preference("playerHistorySize", "50");
    int n = 0;
    for (const char c : v) {
        if (c < '0' || c > '9') return kHistoryDefault;
        n = std::min(n * 10 + (c - '0'), kHistoryMax);
    }
    return v.empty() ? kHistoryDefault : std::clamp(n, kHistoryMin, kHistoryMax);
}

}  // namespace stym::pluginui
