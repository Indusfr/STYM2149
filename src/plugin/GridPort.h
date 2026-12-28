// STYM2149 — plugin: the MIDI port of the grid controller of the Session view
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A grid controller (plugincore/GridController.h) is opened by the editor on its own: the input and the output of the
// same name, outside the device manager, so that its pads never play the instrument (the standalone application's
// input of that name is turned off while it is open, and back on after). Its messages are queued on the MIDI thread
// and read on the message thread (MainWindow::tick).
#pragma once
#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <juce_audio_devices/juce_audio_devices.h>

#include "plugincore/MidiMonitor.h"

namespace stym {

// Owned by the editor (StymEditor). Every public function is for the message thread; handleIncomingMidiMessage runs on
// JUCE's MIDI input thread and only appends to queue_ under lock_ (never the audio thread, so the mutex is fine here).
class GridPort final : private juce::MidiInputCallback, private juce::HighResolutionTimer {
public:
    // echoMs: how long a message sent is kept to drop its echo (a Mackie Control surface: short, so that a button
    // pressed again soon after its LED was lit is not taken for an echo).
    explicit GridPort(double echoMs = kEchoMs) : echoMs_(echoMs) {}
    ~GridPort() override {
        stopTimer();
        close();
    }

    // Names that have both an input and an output.
    static std::vector<std::string> ports();
    // Opens `name` (closing the one open first); false when either side cannot be opened. `manager`: the standalone
    // application's device manager, whose input of that name is turned off while it is open (nullptr in a host).
    bool open(const std::string& name, juce::AudioDeviceManager* manager);
    void close();
    bool isOpen() const noexcept { return in_ != nullptr; }
    // Name of the port open (empty: closed).
    const std::string& name() const noexcept { return name_; }
    // The standalone's input this port turned off while open, to turn back on at close (empty: none); the
    // user turning it off in Audio/MIDI settings meanwhile: left off at close.
    const juce::String& takenInput() const noexcept { return managerInput_; }
    void leaveInputOff() noexcept {
        manager_ = nullptr;
        managerInput_.clear();
    }

    // read(): takes the oldest message received (false: none); send(): writes a raw message to the grid's output at
    // once.
    bool read(std::vector<uint8_t>& message);
    void send(const std::vector<uint8_t>& message);
    // The MIDI monitor (Indus, 13/12/2026 22:13, « Le midi moniteur n'affiche plus rien »): the port is taken
    // from the standalone's inputs, so what it receives is kept here for the monitor too (256 at most, the MIDI clock
    // and active sensing left out, as the processor's); monitored() takes the oldest (false: none).
    // `sysEx`: a SysEx's bytes, its first plugin::kSysExKept; empty for any other message.
    bool monitored(plugin::MonitorMessage& message, std::vector<uint8_t>& sysEx);

    // The pads played at once, on the MIDI thread (Indus, 12/12/2026 22:36, the notes of the keyboard and drum
    // modes go to the engine straight away, with their time, instead of waiting for the interface's next frame): by
    // the note a pad sends, kDirectNote | note (a note played as from the keyboard), kDirectDrum | pad (a drum pad), or
    // -1 (the interface's). Set by the interface whenever it changes (message thread); `sink` gets each press and
    // release (kind, target, velocity 0 for a release, time in ms) on the MIDI thread. A press played so is still
    // queued for the interface (its lights, its recording), read() telling it through played().
    // kDirectKey | note: a key of a controller without a grid, played as kDirectNote on channel 1 only; on another
    // channel it is left to the interface, which keeps its channel (MPE, routing by channel; review of 23/12/2026).
    static constexpr int16_t kDirectNote = 0x100, kDirectDrum = 0x200, kDirectKey = 0x500;
    using DirectSink = std::function<void(int kind, int target, int velocity, double ms)>;
    void setDirectSink(DirectSink sink) { sink_ = std::move(sink); }  // before open()
    void setDirect(const std::array<int16_t, 128>& table);
    // What the message last read played (kDirectNote | note, kDirectDrum | pad), -1: nothing.
    int played() const noexcept { return played_; }
    // The pressure of a pad held (Indus, 13/12/2026 00:25, lot 4): its polyphonic aftertouch to the note it
    // plays (kDirectPressure | note), the channel pressure while a note of the keyboard is held (kDirectChannel |
    // value), to the sink as the pads; not queued for the interface.
    static constexpr int16_t kDirectPressure = 0x300, kDirectChannel = 0x400;
    // Note repeat: a pad of the keyboard or the drums held is struck again every `periodMs` (0: off), on the
    // beat: `phase` is where the beat is now (0 to 1, -1: stopped, the repeats from the press), `beatMs` its length.
    // A timer of 1 ms on its own thread strikes them with their time, as the pads; while repeating, the pad's pressure
    // sets the velocity of the next strikes.
    void setRepeat(double periodMs, double phase, double beatMs);

private:
    void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& m) override;
    void hiResTimerCallback() override;
    double nextBeat(double now) const;  // the first strike of a pad pressed at `now` (under lock_)
    double period_ = 0, anchor_ = -1;   // under lock_: the period, a time of a beat (-1: from the press)
    std::array<double, 128> repeatAt_{};  // MIDI and timer threads, under lock_: the next strike of each note held
    std::array<uint8_t, 128> repeatVel_{};
    std::array<uint8_t, 128> repeatSt_{};  // the status byte of each pad's press, to queue its repeats as presses

    std::unique_ptr<juce::MidiInput> in_;  // the grid's input (null: closed)
    std::unique_ptr<juce::MidiOutput> out_;  // the grid's output, for the lights
    juce::AudioDeviceManager* manager_ = nullptr;  // standalone device manager whose input was turned off (not owned)
    juce::String managerInput_;  // the device manager's input turned off, to turn back on
    std::string name_;  // port open
    std::mutex lock_;  // guards queue_ and sent_ between the MIDI thread and the message thread
    std::deque<std::pair<std::vector<uint8_t>, int16_t>> queue_;  // messages received and what they played, oldest
                                                                   // first (1024 at most; more are dropped)
    std::array<std::atomic<int16_t>, 128> direct_{};  // by note (0: none; stored as value + 1)
    std::array<int16_t, 128> directHeld_{};  // MIDI thread: what each note held played (+1; 0 none)
    DirectSink sink_;
    int played_ = -1;
    // The lights sent in the last kEchoMs (time in ms, message), 1024 at most: a port that sends back what it receives
    // (a virtual loopback port, such as Indus's "Daw2Mackie") would otherwise press the pads with its own lights and
    // start the playback again after a Stop. A message received that matches one of them is dropped.
    static constexpr double kEchoMs = 1000;
    double echoMs_ = kEchoMs;
    std::deque<std::pair<double, std::vector<uint8_t>>> sent_;
    std::deque<std::pair<plugin::MonitorMessage, std::vector<uint8_t>>> monitor_;  // under lock_
};

}  // namespace stym
