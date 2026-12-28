// STYM2149 — pluginui: finding which MIDI port a controller is on
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 12/12/2026 21:26 (Paris), about his Yamaha 01X turned into a Mackie Control surface and plugged into a mio XL,
// whose port bears the mio's name: « Ce n'est pas très évident et ergonomique »; 21:27, his pick « Les trois »:
//   probe   the Mackie Control query (F0 00 00 66 14 00 F7) sent on every free port; a surface answers with a SysEx of
//           Mackie's (F0 00 00 66 ...), whatever its port's name: Automatic opens it (SurfaceLink);
//   detect  Settings > Controllers, Detect in the menu of Grid controller or Mackie surface: the free ports listened to,
//           the first one whose pad is pressed or fader moved takes the role;
//   roles   the PORTS frame of the tab, a row per port (ControllerSettings.cpp).
// The ports are opened through the host (Host::openScout), outside the grid's and the surface's; one scout at a time,
// a detection stopping a probe.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace stym::pluginui {

class MainWindow;

class PortScout {
public:
    enum class Role { None, Grid, Surface };
    explicit PortScout(MainWindow& main) : m_(main) {}
    ~PortScout() { stop(); }
    PortScout(const PortScout&) = delete;
    PortScout& operator=(const PortScout&) = delete;

    // The query sent on `ports`, their answers read for kProbeMs.
    void probe(const std::vector<std::string>& ports);
    bool probing() const noexcept { return mode_ == Mode::Probe; }
    // Ports that answered as a Mackie Control surface (since the last probe), and whether `port` is one of them.
    const std::vector<std::string>& surfaces() const noexcept { return surfaces_; }
    bool answered(const std::string& port) const;
    // The ports listed last by a probe (to probe again only when they change).
    const std::vector<std::string>& probed() const noexcept { return probed_; }

    // The free ports listened to for kDetectMs: the first pad, key, knob or fader gives its port `role`.
    void detect(Role role);
    Role detecting() const noexcept { return mode_ == Mode::Detect ? role_ : Role::None; }
    int secondsLeft() const;  // of the detection
    void stop();             // the ports closed, nothing given

    void tick();  // reads the ports; the end of a probe or a detection

    static constexpr double kProbeMs = 700, kDetectMs = 10000;
    static bool mackieAnswer(const std::vector<uint8_t>& m);  // F0 00 00 66 <device> <command other than the query>
    static bool gesture(const std::vector<uint8_t>& m);       // a note on, a control change or a pitch bend

private:
    enum class Mode { Idle, Probe, Detect };
    void found(const std::string& port);  // a detection's port given its role

    MainWindow& m_;
    Mode mode_ = Mode::Idle;
    Role role_ = Role::None;
    double until_ = 0;  // end of the probe or the detection (MainWindow::nowMs_)
    int shown_ = 0;     // the seconds left that Settings shows
    std::vector<std::string> surfaces_, probed_;
};

}  // namespace stym::pluginui
