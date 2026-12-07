// STYM2149 — plugin: the MIDI port of the grid controller of the Session view
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of GridPort.h: the grid controller's MIDI input and output, opened by name with JUCE. Message thread,
// except handleIncomingMidiMessage (JUCE's MIDI thread).
#include "GridPort.h"

namespace stym {

// Lists the MIDI devices that exist both as an input and as an output with the same name (a grid needs both: pads in,
// lights out).
std::vector<std::string> GridPort::ports() {
    std::vector<std::string> out;
    const auto outs = juce::MidiOutput::getAvailableDevices();
    for (const auto& i : juce::MidiInput::getAvailableDevices())
        for (const auto& o : outs)
            if (o.name == i.name) {
                out.push_back(i.name.toStdString());
                break;
            }
    return out;
}

// Opens the input and output of the same name by their JUCE identifiers; on failure everything opened is closed again.
bool GridPort::open(const std::string& name, juce::AudioDeviceManager* manager) {
    close();
    if (name.empty()) return false;
    const juce::String n(name);
    juce::String inId, outId;
    for (const auto& i : juce::MidiInput::getAvailableDevices())
        if (i.name == n) inId = i.identifier;
    for (const auto& o : juce::MidiOutput::getAvailableDevices())
        if (o.name == n) outId = o.identifier;
    if (inId.isEmpty() || outId.isEmpty()) return false;
    if (manager && manager->isMidiInputDeviceEnabled(inId)) {  // its pads must not play the instrument
        manager->setMidiInputDeviceEnabled(inId, false);
        manager_ = manager;
        managerInput_ = inId;
    }
    in_ = juce::MidiInput::openDevice(inId, this);
    out_ = juce::MidiOutput::openDevice(outId);
    if (!in_ || !out_) {
        close();
        return false;
    }
    in_->start();
    name_ = name;
    return true;
}

// Stops and closes both sides, turns the standalone's input back on, and drops the messages not yet read.
void GridPort::close() {
    if (in_) in_->stop();
    in_.reset();
    out_.reset();
    if (manager_ && managerInput_.isNotEmpty()) manager_->setMidiInputDeviceEnabled(managerInput_, true);
    manager_ = nullptr;
    managerInput_.clear();
    name_.clear();
    const std::lock_guard<std::mutex> g(lock_);
    queue_.clear();
    sent_.clear();
}

bool GridPort::read(std::vector<uint8_t>& message) {
    const std::lock_guard<std::mutex> g(lock_);
    if (queue_.empty()) return false;
    message = std::move(queue_.front());
    queue_.pop_front();
    return true;
}

void GridPort::send(const std::vector<uint8_t>& message) {
    if (!out_ || message.empty()) return;
    {
        // Kept a moment, to recognise its echo.
        const std::lock_guard<std::mutex> g(lock_);
        if (sent_.size() >= 1024) sent_.pop_front();
        sent_.emplace_back(juce::Time::getMillisecondCounterHiRes(), message);
    }
    out_->sendMessageNow(juce::MidiMessage(message.data(), int(message.size())));
}

// JUCE's MIDI input thread: queues the pads', buttons' and SysEx messages for the message thread; the queue is capped at
// 1024 so that a flood while the editor does not read cannot grow without bound.
void GridPort::handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& m) {
    // Pads, buttons and SysEx up to 512 bytes (a controller's own messages for its script).
    if (m.getRawDataSize() > 512 || (!m.isSysEx() && m.getRawDataSize() > 3)) return;
    const auto* d = m.getRawData();
    std::vector<uint8_t> msg(d, d + m.getRawDataSize());
    if (msg.empty()) return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    const std::lock_guard<std::mutex> g(lock_);
    while (!sent_.empty() && now - sent_.front().first > echoMs_) sent_.pop_front();
    // A light sent back by a loopback port: not a pad pressed. A release is never one: a pad lit off (a clip
    // waiting blinks off) and a pad released are the same message on a Launchpad, and a release of a pad not held
    // does nothing (review of 19/11/2026).
    const int st = msg[0] & 0xF0;
    const bool release = st == 0x80 || (st == 0x90 && msg.size() >= 3 && msg[2] == 0);
    for (auto it = sent_.begin(); !release && it != sent_.end(); ++it)
        if (it->second == msg) {
            sent_.erase(it);
            return;
        }
    if (queue_.size() < 1024) queue_.push_back(std::move(msg));
}

}  // namespace stym
