// STYM2149 — pluginui: the Mixer on a Mackie Control surface
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The original request quoted below, in English: "The mixer could be driven by default by controllers compatible
// with the Mackie Control protocol".
// Indus, 19/11/2026 16:29 (Paris): « Le mixer pourrait être piloté par défaut par les contrôleurs compatibles avec le
// protocole Mackie Control ». A surface on its own MIDI port (Options > Control surface; automatic by default: the
// first port whose name looks like one, plugin::mcu::looksLikeSurface) drives the Mixer, open or closed:
//   8 strips on 8 tracks from the first of the bank (Bank < > by 8, Channel < > by 1, Left/Right as Bank);
//   fader: the track's fader (mixFad), the 9th the Master; V-Pot: its pan (pressed: centred), where it has one;
//   M, S: the track's Mute and Solo; Select: the current track; Up/Down: the previous or next track;
//   Play, Stop, Record; Rewind and Forward: the previous or next pattern; Undo.
// Back to the surface: the motorised faders, the LEDs, the V-Pot rings, the meters and the display (the tracks'
// names on the first line, the faders' values on the second). Only what changed is sent.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "plugincore/EngineStatus.h"

namespace stym::gemui {
class Slider;
}  // namespace stym::gemui

namespace stym::pluginui {

class MainWindow;

class SurfaceLink {
public:
    explicit SurfaceLink(MainWindow& main) : m_(main) {}
    ~SurfaceLink() { close(); }
    SurfaceLink(const SurfaceLink&) = delete;
    SurfaceLink& operator=(const SurfaceLink&) = delete;

    // The port chosen: preference "surfacePort": "" automatic, "-" none, otherwise its name.
    std::string choice() const;
    void setChoice(const std::string& choice);  // saved, then the port opened again
    const std::string& port() const noexcept { return port_; }  // the port open ("" none)
    // Every tick: opens the port chosen (automatic: tried again every 2 s), reads the surface, sends what changed.
    void tick();
    void status(const plugin::EngineStatus& t);  // the tracks' peaks, for the meters
    int firstTrack() const noexcept { return first_; }
    void close();

private:
    void open(const std::string& port);
    void apply(const std::vector<uint8_t>& message);
    void press(int button);
    void setFirst(int first);
    void feedback();
    int tracks() const;
    void send(const std::vector<uint8_t>& m);
    gemui::Slider* slider(const std::string& id) const;  // a Mixer slider by its id (null: none, or no range)

    MainWindow& m_;
    std::string port_;
    double triedAt_ = -1e9;   // the last automatic search
    int first_ = 0;           // the track of the first strip
    std::array<bool, 9> touched_{};
    std::array<double, 9> movedAt_{-1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9};  // a fader moved by hand: no motor for 300 ms
    // What the surface shows (-1 or empty: to send again).
    std::array<int, 9> fader_{};
    std::array<int, 8> ring_{};
    std::array<int, 128> led_{};
    std::array<float, 8> peak_{};
    std::array<int, 8> meter_{};
    double meterAt_ = 0;
    std::string line1_, line2_;
    void forget();  // everything sent again
};

}  // namespace stym::pluginui
