// STYM2149 — pluginui: the Mixer on a Mackie Control surface
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of SurfaceLink.h.
#include "pluginui/SurfaceLink.h"

#include <algorithm>
#include <cmath>

#include "gemui/Controls.h"
#include "plugincore/MackieControl.h"
#include "pluginui/Host.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

namespace mcu = plugin::mcu;

namespace {
double normal(const gemui::Slider& s) { return (s.value() - s.min()) / (s.max() - s.min()); }
std::string faderId(int strip, int track) { return strip == mcu::kMaster ? "mixMaster" : "mixFad" + std::to_string(track); }
}  // namespace

gemui::Slider* SurfaceLink::slider(const std::string& id) const {
    auto* s = dynamic_cast<gemui::Slider*>(m_.findById(id));
    return s && s->max() != s->min() ? s : nullptr;
}

std::string SurfaceLink::choice() const { return m_.host_.preference("surfacePort", ""); }

void SurfaceLink::setChoice(const std::string& choice) {
    m_.host_.setPreference("surfacePort", choice);
    close();
    triedAt_ = -1e9;
    tick();
}

int SurfaceLink::tracks() const { return std::max(1, m_.voices()); }

void SurfaceLink::send(const std::vector<uint8_t>& m) { m_.host_.sendSurface(m); }

void SurfaceLink::forget() {
    fader_.fill(-1);
    ring_.fill(-1);
    led_.fill(-1);
    meter_.fill(-1);
    line1_.clear();
    line2_.clear();
}

void SurfaceLink::open(const std::string& port) {
    if (port.empty() || !m_.host_.openSurfacePort(port)) return;
    port_ = port;
    touched_.fill(false);
    movedAt_.fill(-1e9);
    forget();
    feedback();
}

// Faders down, LEDs and rings off, the display cleared: the surface left as found.
void SurfaceLink::close() {
    if (port_.empty()) return;
    for (int i = 0; i <= mcu::kMaster; ++i) send(mcu::fader(i, 0));
    for (int i = 0; i < mcu::kStrips; ++i) send({0xB0, uint8_t(48 + i), 0});
    for (int b = 0; b < 128; ++b)
        if (led_[size_t(b)] > 0) send(mcu::led(b, false));
    send(mcu::display(0, std::string(size_t(2 * mcu::kDisplayWidth), ' ')));
    m_.host_.openSurfacePort("");
    port_.clear();
}

void SurfaceLink::status(const plugin::EngineStatus& t) {
    for (int i = 0; i < mcu::kStrips; ++i) {
        const int track = first_ + i;
        const float p = track < tracks() && track < int(t.peak.size()) ? std::max(t.peak[size_t(track)], t.peakR[size_t(track)]) : 0.f;
        peak_[size_t(i)] = std::max(peak_[size_t(i)], p);
    }
}

void SurfaceLink::tick() {
    const std::string want = choice();
    if (want == "-") {
        close();
        return;
    }
    if (port_.empty()) {
        if (!want.empty()) {
            if (m_.nowMs_ - triedAt_ >= 2000 || m_.nowMs_ < triedAt_) {
                triedAt_ = m_.nowMs_;
                const auto ports = m_.host_.surfacePorts();
                if (std::find(ports.begin(), ports.end(), want) != ports.end()) open(want);
            }
        } else if (m_.nowMs_ - triedAt_ >= 2000 || m_.nowMs_ < triedAt_) {
            // Automatic: the first port that looks like a surface and is not the Session's grid.
            triedAt_ = m_.nowMs_;
            for (const std::string& p : m_.host_.surfacePorts())
                if (mcu::looksLikeSurface(p) && p != m_.session_.gridPort()) {
                    open(p);
                    break;
                }
        }
        if (port_.empty()) return;
    } else if (!want.empty() && want != port_) {
        close();
        open(want);
        if (port_.empty()) return;
    } else if (m_.nowMs_ - triedAt_ >= 2000 || m_.nowMs_ < triedAt_) {
        // Unplugged: closed without a word to it, looked for again.
        triedAt_ = m_.nowMs_;
        const auto ports = m_.host_.surfacePorts();
        if (std::find(ports.begin(), ports.end(), port_) == ports.end()) {
            m_.host_.openSurfacePort("");
            port_.clear();
            return;
        }
    }
    std::vector<uint8_t> msg;
    for (int i = 0; i < 256 && m_.host_.surfaceMessage(msg); ++i) apply(msg);
    feedback();
}

void SurfaceLink::setFirst(int first) {
    first_ = std::clamp(first, 0, std::max(0, tracks() - 1));
    for (int i = 0; i < mcu::kStrips; ++i) {
        fader_[size_t(i)] = -1;
        ring_[size_t(i)] = -1;
        peak_[size_t(i)] = 0;
    }
}

void SurfaceLink::apply(const std::vector<uint8_t>& message) {
    const auto e = mcu::decode(message.data(), message.size());
    if (!e) return;
    using K = mcu::Event::Kind;
    switch (e->kind) {
    case K::Fader: {
        const int track = first_ + e->index;
        if (e->index != mcu::kMaster && track >= tracks()) {
            fader_[size_t(e->index)] = -1;  // a strip without a track: back down
            return;
        }
        if (gemui::Slider* s = slider(faderId(e->index, track)); s && s->enabled()) {
            s->input(s->min() + double(e->value) / mcu::kFaderMax * (s->max() - s->min()));
            movedAt_[size_t(e->index)] = m_.nowMs_;
            fader_[size_t(e->index)] = e->value;
        }
        return;
    }
    case K::Touch:
        touched_[size_t(e->index)] = e->value != 0;
        if (!e->value) fader_[size_t(e->index)] = -1;  // released: where the value is
        return;
    case K::VPot: {
        const int track = first_ + e->index;
        if (track >= tracks()) return;
        if (gemui::Slider* s = slider("mixPan" + std::to_string(track)); s && s->enabled())
            s->input(std::clamp(s->value() + e->value * (s->max() - s->min()) / 100.0, s->min(), s->max()));
        return;
    }
    case K::Jog:
        if (e->value) m_.runMidiCommand(e->value > 0 ? "cmd:nextPattern" : "cmd:prevPattern");
        return;
    case K::Button:
        if (e->value) press(e->index);
        return;
    }
}

void SurfaceLink::press(int b) {
    if (b >= mcu::kSolo && b < mcu::kSolo + mcu::kStrips) {
        if (first_ + b - mcu::kSolo < tracks()) m_.mix_.toggle(first_ + b - mcu::kSolo, plugin::Track::Solo);
    } else if (b >= mcu::kMute && b < mcu::kMute + mcu::kStrips) {
        if (first_ + b - mcu::kMute < tracks()) m_.mix_.toggle(first_ + b - mcu::kMute, plugin::Track::Mute);
    } else if (b >= mcu::kSelect && b < mcu::kSelect + mcu::kStrips) {
        if (first_ + b - mcu::kSelect < tracks()) m_.focusTrack(first_ + b - mcu::kSelect);
    } else if (b >= mcu::kVPot && b < mcu::kVPot + mcu::kStrips) {
        const int track = first_ + b - mcu::kVPot;
        if (gemui::Slider* s = track < tracks() ? slider("mixPan" + std::to_string(track)) : nullptr;
            s && s->enabled())
            s->input((s->min() + s->max()) / 2);
    } else {
        switch (b) {
        case mcu::kBankLeft:
        case mcu::kLeft: setFirst(first_ - mcu::kStrips); break;
        case mcu::kBankRight:
        case mcu::kRight:
            if (first_ + mcu::kStrips < tracks()) setFirst(first_ + mcu::kStrips);
            break;
        case mcu::kChannelLeft: setFirst(first_ - 1); break;
        case mcu::kChannelRight: setFirst(first_ + 1); break;
        case mcu::kUp: m_.focusTrack(std::max(0, m_.cur_ - 1)); break;
        case mcu::kDown: m_.focusTrack(std::min(tracks() - 1, m_.cur_ + 1)); break;
        case mcu::kPlay:
            if (!m_.seq_.playing()) m_.seq_.togglePlay();
            break;
        case mcu::kStop: m_.host_.seqCommand(Host::SeqCommand::Stop); break;
        case mcu::kRecord: m_.seq_.toggleRecord(); break;
        case mcu::kRewind: m_.runMidiCommand("cmd:prevPattern"); break;
        case mcu::kForward: m_.runMidiCommand("cmd:nextPattern"); break;
        case mcu::kUndo: m_.runMidiCommand("cmd:undo"); break;
        default: break;
        }
    }
}

void SurfaceLink::feedback() {
    if (port_.empty()) return;
    const int n = tracks();
    if (first_ >= n) setFirst(n - 1);
    std::string names, values;
    for (int i = 0; i <= mcu::kMaster; ++i) {
        const int track = first_ + i;
        const bool here = i == mcu::kMaster || track < n;
        gemui::Slider* f = here ? slider(faderId(i, track)) : nullptr;
        // The motor: not while the fader is held or just moved by hand.
        const int pos = f ? int(std::lround(normal(*f) * mcu::kFaderMax)) : 0;
        const bool hand = touched_[size_t(i)] || m_.nowMs_ - movedAt_[size_t(i)] < 300;
        if (!hand && pos != fader_[size_t(i)]) {
            fader_[size_t(i)] = pos;
            send(mcu::fader(i, pos));
        }
        if (i == mcu::kMaster) break;
        gemui::Slider* pan = here ? slider("mixPan" + std::to_string(track)) : nullptr;
        const bool panned = pan && pan->enabled() && pan->visible();
        const int r = panned ? int(std::lround(normal(*pan) * 10)) : -2;
        if (r != ring_[size_t(i)]) {
            ring_[size_t(i)] = r;
            send(panned ? mcu::ring(i, r / 10.0, false) : std::vector<uint8_t>{0xB0, uint8_t(48 + i), 0});
        }
        names += mcu::cell(here ? m_.trackName(track) : "");
        values += mcu::cell(f ? std::to_string(int(std::lround(f->value()))) : "");
        const auto lit = [this](int b, bool on) {
            if (led_[size_t(b)] != int(on)) {
                led_[size_t(b)] = int(on);
                send(mcu::led(b, on));
            }
        };
        lit(mcu::kMute + i, here && m_.iv(track, plugin::Track::Mute) != 0);
        lit(mcu::kSolo + i, here && m_.iv(track, plugin::Track::Solo) != 0);
        lit(mcu::kSelect + i, here && track == m_.cur_);
        lit(mcu::kRec + i, false);
    }
    const auto lit = [this](int b, bool on) {
        if (led_[size_t(b)] != int(on)) {
            led_[size_t(b)] = int(on);
            send(mcu::led(b, on));
        }
    };
    lit(mcu::kPlay, m_.seq_.playing());
    lit(mcu::kStop, !m_.seq_.playing());
    lit(mcu::kRecord, m_.seq_.recording());
    if (names != line1_) {
        line1_ = names;
        send(mcu::display(0, names));
    }
    if (values != line2_) {
        line2_ = values;
        send(mcu::display(mcu::kDisplayWidth, values));
    }
    // The meters: 10 times a second, their highest peak since.
    if (m_.nowMs_ - meterAt_ >= 100 || m_.nowMs_ < meterAt_) {
        meterAt_ = m_.nowMs_;
        for (int i = 0; i < mcu::kStrips; ++i) {
            const std::vector<uint8_t> msg = mcu::meter(i, first_ + i < n ? peak_[size_t(i)] : 0);
            const int level = msg[1] & 0x0F;
            if (level > 0 || meter_[size_t(i)] != 0) send(msg);
            meter_[size_t(i)] = level;
            peak_[size_t(i)] = 0;
        }
    }
}

}  // namespace stym::pluginui
