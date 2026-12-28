// STYM2149 — plugin: the MIDI port of the grid controller of the Session view
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of GridPort.h: the grid controller's MIDI input and output, opened by name with JUCE. Message thread,
// except handleIncomingMidiMessage (JUCE's MIDI thread).
#include "GridPort.h"

#include <algorithm>
#include <cmath>

namespace stym {

// Lists the MIDI devices that exist both as an input and as an output with the same name (a grid needs both: pads in,
// lights out).
std::vector<std::string> GridPort::ports() {
    // Every MIDI input (Indus, 10/12/2026 02:31, the list is that of the inputs turned on in Audio/MIDI
    // settings, StymEditor::enabledPorts), with an output to light its pads or not.
    std::vector<std::string> out;
    for (const auto& i : juce::MidiInput::getAvailableDevices()) out.push_back(i.name.toStdString());
    return out;
}

// The output of an input's device: the same name, or on Windows the "MIDIOUTn (...)" of a "MIDIINn (...)"; none: the
// pads are read but not lit.
static juce::String outputOf(const juce::String& in) {
    const auto outs = juce::MidiOutput::getAvailableDevices();
    for (const auto& o : outs)
        if (o.name == in) return o.identifier;
    if (in.startsWith("MIDIIN")) {
        const juce::String name = "MIDIOUT" + in.substring(6);
        for (const auto& o : outs)
            if (o.name == name) return o.identifier;
    }
    return {};
}

// Opens the input and output of the same name by their JUCE identifiers; on failure everything opened is closed again.
bool GridPort::open(const std::string& name, juce::AudioDeviceManager* manager) {
    close();
    if (name.empty()) return false;
    const juce::String n(name);
    juce::String inId, outId;
    for (const auto& i : juce::MidiInput::getAvailableDevices())
        if (i.name == n) inId = i.identifier;
    outId = outputOf(n);
    if (inId.isEmpty()) return false;
    if (manager && manager->isMidiInputDeviceEnabled(inId)) {  // its pads must not play the instrument
        manager->setMidiInputDeviceEnabled(inId, false);
        manager_ = manager;
        managerInput_ = inId;
    }
    in_ = juce::MidiInput::openDevice(inId, this);
    if (outId.isNotEmpty()) out_ = juce::MidiOutput::openDevice(outId);
    if (!in_ || (outId.isNotEmpty() && !out_)) {
        close();
        return false;
    }
    in_->start();
    name_ = name;
    return true;
}

// Stops and closes both sides, turns the standalone's input back on, and drops the messages not yet read.
void GridPort::close() {
    stopTimer();
    {
        const std::lock_guard<std::mutex> g(lock_);
        period_ = 0;
    }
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
    monitor_.clear();
    directHeld_.fill(0);  // the input stopped: no MIDI thread any more (the interface released its notes)
}

bool GridPort::read(std::vector<uint8_t>& message) {
    const std::lock_guard<std::mutex> g(lock_);
    if (queue_.empty()) return false;
    message = std::move(queue_.front().first);
    played_ = queue_.front().second;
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
    // The note repeat's timer started by a pad pressed, once the lock is released (O1 of the review of 13/12/2026).
    struct StartAfter {
        GridPort& p;
        bool on = false;
        ~StartAfter() {
            if (on && !p.isTimerRunning()) p.startTimer(1);
        }
    } after{*this};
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
    if (msg[0] != 0xF8 && msg[0] != 0xFE && monitor_.size() < 256)  // the monitor
        monitor_.emplace_back(plugin::monitorMessage(msg.data(), int(msg.size())),
                              msg[0] == 0xF0 ? std::vector<uint8_t>(msg.begin(), msg.begin() + std::ptrdiff_t(std::min(
                                                                                     msg.size(), size_t(plugin::kSysExKept))))
                                             : std::vector<uint8_t>());
    // A pad of the keyboard or drum modes played at once; its release plays the release of what its press
    // played, whatever the table says since.
    int16_t played = -1;
    if (sink_ && msg.size() == 3 && (st == 0x80 || st == 0x90)) {
        const int k = msg[1] & 0x7F;
        if (!release) {
            int16_t v = int16_t(direct_[size_t(k)].load(std::memory_order_relaxed) - 1);
            if (v >= 0 && (v & 0xF00) == kDirectKey) v = (msg[0] & 0x0F) == 0 ? int16_t(kDirectNote | (v & 0xFF)) : -1;
            if (v >= 0) {
                if (const int h = directHeld_[size_t(k)] - 1; h >= 0) sink_(h & 0xF00, h & 0xFF, 0, now);
                directHeld_[size_t(k)] = int16_t(v + 1);
                sink_(v & 0xF00, v & 0xFF, msg[2], now);
                played = v;
                repeatAt_[size_t(k)] = nextBeat(now);  // note repeat
                repeatVel_[size_t(k)] = msg[2];
                repeatSt_[size_t(k)] = msg[0];
                after.on = period_ > 0;
            }
        } else if (directHeld_[size_t(k)] > 0) {
            played = int16_t(directHeld_[size_t(k)] - 1);
            directHeld_[size_t(k)] = 0;
            sink_(played & 0xF00, played & 0xFF, 0, now);
        }
    }
    // The pressure of a pad held: to the note it plays, never queued.
    if (sink_ && msg.size() == 3 && st == 0xA0) {
        const int k = msg[1] & 0x7F;
        if (const int h = directHeld_[size_t(k)] - 1; h >= 0) {
            if ((h & 0xF00) == kDirectNote) sink_(kDirectPressure, h & 0xFF, msg[2], now);
            if (period_ > 0) repeatVel_[size_t(k)] = uint8_t(std::max(1, int(msg[2])));
            return;
        }
    }
    if (sink_ && msg.size() == 2 && st == 0xD0) {
        bool held = false;
        for (size_t k = 0; k < directHeld_.size() && !held; ++k) held = directHeld_[k] > 0 && ((directHeld_[k] - 1) & 0xF00) == kDirectNote;
        if (held) {
            sink_(kDirectChannel, msg[1] & 0x7F, 0, now);
            return;
        }
    }
    if (queue_.size() < 1024) queue_.emplace_back(std::move(msg), played);
}

double GridPort::nextBeat(double now) const {
    if (period_ <= 0) return 0;
    if (anchor_ < 0) return now + period_;
    const double k = std::floor((now - anchor_) / period_) + 1;
    double at = anchor_ + k * period_;
    if (at - now < period_ * 0.25) at += period_;  // a press just before a strike: the one after
    return at;
}

void GridPort::setRepeat(double periodMs, double phase, double beatMs) {
    const double now = juce::Time::getMillisecondCounterHiRes();
    bool start = false, stop = false;
    {
        const std::lock_guard<std::mutex> g(lock_);
        const double p = periodMs > 0.5 ? periodMs : 0;
        if (p != period_) {
            start = p > 0 && period_ <= 0;
            stop = p <= 0 && period_ > 0;
            period_ = p;
            for (size_t k = 0; k < repeatAt_.size(); ++k)
                if (directHeld_[k] > 0) repeatAt_[k] = 0;  // from their next beat
        }
        // The beat's time from where it is now; moved only when it drifted more than 4 ms (the strikes stay even).
        const double a = phase >= 0 && beatMs > 0 ? now - phase * beatMs : -1;
        if ((a < 0) != (anchor_ < 0) || (a >= 0 && std::abs(std::remainder(a - anchor_, std::max(1.0, period_))) > 4))
            anchor_ = a;
        bool held = false;
        for (size_t k = 0; k < repeatAt_.size(); ++k)
            if (directHeld_[k] > 0) {
                held = true;
                if (repeatAt_[k] <= 0) repeatAt_[k] = nextBeat(now);
            }
        // The timer only while a pad is held (O1 of the review of 13/12/2026): started by the press, stopped here.
        start = start && held;
        stop = stop || (period_ > 0 && !held);
    }
    if (start && !isTimerRunning()) startTimer(1);
    if (stop && isTimerRunning()) stopTimer();
}

// The timer's thread: each pad held whose strike is due struck again (released then pressed), at its time.
void GridPort::hiResTimerCallback() {
    const double now = juce::Time::getMillisecondCounterHiRes();
    const std::lock_guard<std::mutex> g(lock_);
    if (!sink_ || period_ <= 0) return;
    for (size_t k = 0; k < directHeld_.size(); ++k) {
        const int h = directHeld_[k] - 1;
        if (h < 0 || repeatAt_[k] <= 0) continue;
        for (int n = 0; repeatAt_[k] <= now && n < 4; ++n) {
            const double at = repeatAt_[k];
            const uint8_t vel = uint8_t(std::max<int>(1, repeatVel_[k]));
            sink_(h & 0xF00, h & 0xFF, 0, at);
            sink_(h & 0xF00, h & 0xFF, vel, at);
            // For the interface too, as the pad played again: recorded with Rec, lit (B1 of the review of 13/12/2026).
            if (queue_.size() + 2 <= 1024) {
                const uint8_t st = repeatSt_[k];
                queue_.emplace_back(std::vector<uint8_t>{uint8_t(0x80 | (st & 0x0F)), uint8_t(k), 0}, int16_t(h));
                queue_.emplace_back(std::vector<uint8_t>{st, uint8_t(k), vel}, int16_t(h));
            }
            repeatAt_[k] += period_;
        }
        if (repeatAt_[k] <= now) repeatAt_[k] = nextBeat(now);  // a pause of the thread: no burst
    }
}

void GridPort::setDirect(const std::array<int16_t, 128>& table) {
    for (size_t i = 0; i < table.size(); ++i)
        direct_[i].store(int16_t(table[i] < 0 ? 0 : table[i] + 1), std::memory_order_relaxed);
}

bool GridPort::monitored(plugin::MonitorMessage& message, std::vector<uint8_t>& sysEx) {
    const std::lock_guard<std::mutex> g(lock_);
    if (monitor_.empty()) return false;
    message = monitor_.front().first;
    sysEx = std::move(monitor_.front().second);
    monitor_.pop_front();
    return true;
}

}  // namespace stym
