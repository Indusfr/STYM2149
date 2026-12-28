// STYM2149 — pluginui: finding which MIDI port a controller is on
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of PortScout.h. Message thread.
#include "pluginui/PortScout.h"

#include <algorithm>
#include <cmath>

#include "pluginui/MainWindow.h"

namespace stym::pluginui {

// The Mackie Control's "device query" to a main unit (Logic Control / MCU, device 0x14): a surface answers with its
// "host connection query" (command 0x01, its serial number and a challenge), an emulation often with another SysEx of
// Mackie's. The query itself, sent back by a loopback port, is no answer (and GridPort drops it as an echo).
bool PortScout::mackieAnswer(const std::vector<uint8_t>& m) {
    return m.size() >= 7 && m[0] == 0xF0 && m[1] == 0x00 && m[2] == 0x00 && m[3] == 0x66 && m[4] >= 0x10 &&
           m[4] <= 0x17 && m[5] != 0x00;
}

// What a hand on a controller sends: a key or pad struck, a knob or fader turned, a fader moved on a Mackie surface
// (pitch bend); not the clock, the active sensing, a release or SysEx, which some ports send by themselves.
bool PortScout::gesture(const std::vector<uint8_t>& m) {
    if (m.size() < 3) return false;
    const int st = m[0] & 0xF0;
    return (st == 0x90 && m[2] > 0) || st == 0xB0 || st == 0xE0;
}

bool PortScout::answered(const std::string& port) const {
    return std::find(surfaces_.begin(), surfaces_.end(), port) != surfaces_.end();
}

void PortScout::probe(const std::vector<std::string>& ports) {
    stop();
    probed_ = ports;
    surfaces_.clear();
    if (ports.empty()) return;
    m_.host_.openScout(ports);
    for (const std::string& p : ports) m_.host_.sendScout(p, {0xF0, 0x00, 0x00, 0x66, 0x14, 0x00, 0xF7});
    mode_ = Mode::Probe;
    until_ = m_.nowMs_ + kProbeMs;
}

void PortScout::detect(Role role) {
    stop();
    // The ports the instrument may read (the inputs turned on), but the grid's and the surface's.
    std::vector<std::string> ports;
    for (const std::string& p : m_.host_.gridPorts())
        if (p != m_.session_.gridPort() && p != m_.surface_.port()) ports.push_back(p);
    m_.host_.openScout(ports);
    mode_ = Mode::Detect;
    role_ = role;
    until_ = m_.nowMs_ + kDetectMs;
    shown_ = secondsLeft();
}

int PortScout::secondsLeft() const {
    return mode_ == Mode::Detect ? std::max(0, int(std::ceil((until_ - m_.nowMs_) / 1000))) : 0;
}

void PortScout::stop() {
    if (mode_ == Mode::Idle) return;
    m_.host_.closeScout();
    mode_ = Mode::Idle;
    role_ = Role::None;
}

void PortScout::tick() {
    if (mode_ == Mode::Idle) return;
    std::string port;
    std::vector<uint8_t> msg;
    for (int i = 0; i < 1024 && m_.host_.scoutMessage(port, msg); ++i) {
        if (mode_ == Mode::Probe) {
            if (mackieAnswer(msg) && !answered(port)) surfaces_.push_back(port);
        } else if (gesture(msg)) {
            found(port);
            return;
        }
    }
    if (m_.nowMs_ >= until_ || m_.nowMs_ < until_ - std::max(kProbeMs, kDetectMs)) {
        const bool detecting = mode_ == Mode::Detect;
        stop();
        if (detecting) m_.settings_.refresh();  // the row shows its port again
    } else if (mode_ == Mode::Detect && secondsLeft() != shown_) {
        shown_ = secondsLeft();
        m_.settings_.refresh();  // the seconds left
    }
}

void PortScout::found(const std::string& port) {
    const Role role = role_;
    stop();  // the port closed first, so that the grid or the surface can open it
    if (role == Role::Grid) {
        // The port pressed given the role Controller, beside the others, and its settings shown.
        if (!m_.session_.isController(port)) m_.setPortRole(port, "Controller");
        m_.ctrlEdited_ = port;
    } else if (role == Role::Surface) {
        m_.surface_.setChoice(port);
    }
    m_.settings_.refresh();
}

}  // namespace stym::pluginui
