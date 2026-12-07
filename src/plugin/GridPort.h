// STYM2149 — plugin: the MIDI port of the grid controller of the Session view
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A grid controller (plugincore/GridController.h) is opened by the editor on its own: the input and the output of the
// same name, outside the device manager, so that its pads never play the instrument (the standalone application's
// input of that name is turned off while it is open, and back on after). Its messages are queued on the MIDI thread
// and read on the message thread (MainWindow::tick).
#pragma once
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <juce_audio_devices/juce_audio_devices.h>

namespace stym {

// Owned by the editor (StymEditor). Every public function is for the message thread; handleIncomingMidiMessage runs on
// JUCE's MIDI input thread and only appends to queue_ under lock_ (never the audio thread, so the mutex is fine here).
class GridPort final : private juce::MidiInputCallback {
public:
    // echoMs: how long a message sent is kept to drop its echo (a Mackie Control surface: short, so that a button
    // pressed again soon after its LED was lit is not taken for an echo).
    explicit GridPort(double echoMs = kEchoMs) : echoMs_(echoMs) {}
    ~GridPort() override { close(); }

    // Names that have both an input and an output.
    static std::vector<std::string> ports();
    // Opens `name` (closing the one open first); false when either side cannot be opened. `manager`: the standalone
    // application's device manager, whose input of that name is turned off while it is open (nullptr in a host).
    bool open(const std::string& name, juce::AudioDeviceManager* manager);
    void close();
    bool isOpen() const noexcept { return in_ != nullptr; }
    // Name of the port open (empty: closed).
    const std::string& name() const noexcept { return name_; }

    // read(): takes the oldest message received (false: none); send(): writes a raw message to the grid's output at
    // once.
    bool read(std::vector<uint8_t>& message);
    void send(const std::vector<uint8_t>& message);

private:
    void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& m) override;

    std::unique_ptr<juce::MidiInput> in_;  // the grid's input (null: closed)
    std::unique_ptr<juce::MidiOutput> out_;  // the grid's output, for the lights
    juce::AudioDeviceManager* manager_ = nullptr;  // standalone device manager whose input was turned off (not owned)
    juce::String managerInput_;  // the device manager's input turned off, to turn back on
    std::string name_;  // port open
    std::mutex lock_;  // guards queue_ and sent_ between the MIDI thread and the message thread
    std::deque<std::vector<uint8_t>> queue_;  // messages received, oldest first (1024 at most; more are dropped)
    // The lights sent in the last kEchoMs (time in ms, message), 1024 at most: a port that sends back what it receives
    // (a virtual loopback port, such as Indus's "Daw2Mackie") would otherwise press the pads with its own lights and
    // start the playback again after a Stop. A message received that matches one of them is dropped.
    static constexpr double kEchoMs = 1000;
    double echoMs_ = kEchoMs;
    std::deque<std::pair<double, std::vector<uint8_t>>> sent_;
};

}  // namespace stym
