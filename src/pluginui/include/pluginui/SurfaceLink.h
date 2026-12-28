// STYM2149 — pluginui: the Mixer on a Mackie Control surface
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The original request quoted below, in English: "The mixer could be driven by default by controllers compatible
// with the Mackie Control protocol".
// Indus, 19/11/2026 16:29 (Paris): « Le mixer pourrait être piloté par défaut par les contrôleurs compatibles avec le
// protocole Mackie Control ». A surface on its own MIDI port (Settings > Controllers > Mackie surface; automatic by default: the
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

// The extender (Indus, 13/12/2026 00:25, lot 4): a Mackie Control XT (X-Touch Extender, iCON Platform X+...)
// on a port of its own (Settings > Controllers > Mackie extender; automatic: the first port whose name says
// extender, plugin::mcu::looksLikeExtender), its 8 strips the 8 tracks after the surface's, its display the device
// 0x15; Bank then moves both by 16.
// The V-Pots' modes, by the surface's Assign buttons, shared by the extender: Pan (Pan/Surround, as before),
// Send (the tracks' Send to the delay), Track FX (Plug-In: the 8 knobs of the Track FX page on the current track),
// Sound (Track), Envelope (EQ) and Knobs (Instrument: the knobs' page of the surface; Instrument again: the
// next page). The display's first line names the tracks, or the parameters in the last four; the second shows the
// faders' values in Pan, the V-Pots' in the others (Name/Value: the other one). The Assign buttons lit by mode.
class SurfaceLink {
public:
    enum class VPot : uint8_t { Pan, Send, TrackFx, Sound, Envelope, Knobs };
    explicit SurfaceLink(MainWindow& main, int unit = 0) : unit_(unit), m_(main) {}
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
    void setBank(int first) { setFirst(first); }  // the bank of the Mixer's other controllers too
    void close();
    VPot vpot() const noexcept { return vpot_; }
    void setVpot(VPot v);
    bool extender() const noexcept { return unit_ == 1; }
    int unit() const noexcept { return unit_; }
    bool altDown() const noexcept { return alt_; }  // the surface's Alt held
    int bankStep() const;  // 8, or 16 with an extender open
    void sync();           // the extender's strips after the surface's again

private:
    gemui::Slider* vpotSlider(int strip, int track) const;  // what a V-Pot turns in the mode (null: nothing)
    std::string vpotName(int strip, int track) const;        // its name on the display's first line
    VPot mode() const;  // the extender's is the surface's
    bool pageMode() const { const VPot v = mode(); return v == VPot::TrackFx || v == VPot::Sound || v == VPot::Envelope || v == VPot::Knobs; }
    int unit_ = 0;
    VPot vpot_ = VPot::Pan;
    bool flipValues_ = false;  // Name/Value: the other values on the second line
    // (Indus, 16/12/2026 11:29, « Tu fais tout les points »): Flip (the faders and the V-Pots swapped),
    // SMPTE/Beats (the time display), the modifiers held, Zoom (the arrows move the cursor of the window in front),
    // Scrub (the jog wheel through the Song's entries), Rewind / Forward held (patterns stepped every 150 ms).
    bool flip_ = false, smpte_ = false, zoom_ = false, scrub_ = false;
    bool shift_ = false, option_ = false, control_ = false, alt_ = false;
    int windHeld_ = 0;          // -1 Rewind held, 1 Forward held
    double windAt_ = 0;
    double playMs_ = -1;        // when the playback started (SMPTE)
    std::array<int, 10> time_{};
    std::array<int, 2> assign_{};
    void release(int button);
    bool flipped() const;       // the surface's Flip (the extender follows it)
    void open(const std::string& port);
    void apply(const std::vector<uint8_t>& message);
    void press(int button);
    void wind();  // Rewind / Forward held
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
