// STYM2149 — pluginui: the Mixer on a Mackie Control surface
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of SurfaceLink.h.
#include "pluginui/SurfaceLink.h"

#include <algorithm>
#include <cstdio>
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

std::string SurfaceLink::choice() const { return m_.host_.preference(unit_ ? "surfaceXtPort" : "surfacePort", ""); }

void SurfaceLink::setChoice(const std::string& choice) {
    m_.host_.setPreference(unit_ ? "surfaceXtPort" : "surfacePort", choice);
    close();
    triedAt_ = -1e9;
    tick();
}

int SurfaceLink::tracks() const { return std::max(1, m_.voices()); }

void SurfaceLink::send(const std::vector<uint8_t>& m) {
    m_.host_.selectSurface(unit_);
    m_.host_.sendSurface(m);
    m_.host_.selectSurface(0);
}

SurfaceLink::VPot SurfaceLink::mode() const { return unit_ ? m_.surface_.vpot_ : vpot_; }

void SurfaceLink::setVpot(VPot v) {
    if (unit_) {
        m_.surface_.setVpot(v);
        return;
    }
    if (v == VPot::Knobs && vpot_ == VPot::Knobs) {  // Instrument again: the next page of the surface's own
        const std::string was = m_.knobOwner_;
        m_.knobOwner_ = port_;
        m_.setKnobPage((m_.knobPage() + 1) % MainWindow::knobPages());
        m_.knobOwner_ = was;
    }
    vpot_ = v;
    for (SurfaceLink* s : {&m_.surface_, &m_.surfaceXt_}) {
        s->ring_.fill(-1);
        s->line1_.clear();
        s->line2_.clear();
    }
}

int SurfaceLink::bankStep() const {
    return mcu::kStrips * (m_.surfaceXt_.port().empty() ? 1 : 2);
}

void SurfaceLink::sync() {
    if (unit_) setFirst(m_.surface_.first_ + mcu::kStrips);
}

// The V-Pot of a strip in the mode: the pan or the Send of its track; in the pages, knob `strip` of the page on the
// current track (the extender's: their pans).
gemui::Slider* SurfaceLink::vpotSlider(int strip, int track) const {
    const VPot v = mode();
    if (v == VPot::Pan || (unit_ && pageMode())) return track < tracks() ? slider("mixPan" + std::to_string(track)) : nullptr;
    if (v == VPot::Send) return track < tracks() ? slider("mixSend" + std::to_string(track)) : nullptr;
    const int page = v == VPot::Sound ? 0 : v == VPot::Envelope ? 1 : v == VPot::TrackFx ? 4 : -1;
    std::string id;
    {
        const std::string was = m_.knobOwner_;
        m_.knobOwner_ = port_;  // the surface's own page
        id = MainWindow::knobId(page >= 0 ? page : m_.knobPage(), strip);
        m_.knobOwner_ = was;
    }
    if (id.empty()) return nullptr;
    if (const size_t at = id.find('@'); at != std::string::npos)  // the bank's strips (the Mixer and Pan pages)
        id = id.substr(0, at) + std::to_string(first_ + std::atoi(id.c_str() + at + 1));
    return slider(id);
}

std::string SurfaceLink::vpotName(int strip, int track) const {
    if (!pageMode() || unit_) return track < tracks() ? m_.trackName(track) : std::string();
    const VPot v = mode();
    int page = v == VPot::Sound ? 0 : v == VPot::Envelope ? 1 : v == VPot::TrackFx ? 4 : -1;
    if (page < 0) {
        const std::string was = m_.knobOwner_;
        m_.knobOwner_ = port_;
        page = m_.knobPage();
        m_.knobOwner_ = was;
    }
    return m_.langs_.translate(MainWindow::knobLabel(page, strip));
}

void SurfaceLink::forget() {
    // The modifiers let go with the surface (review).
    shift_ = option_ = control_ = alt_ = false;
    windHeld_ = 0;
    fader_.fill(-1);
    ring_.fill(-1);
    led_.fill(-1);
    meter_.fill(-1);
    time_.fill(-1);
    assign_.fill(-1);
    line1_.clear();
    line2_.clear();
}

bool SurfaceLink::flipped() const { return unit_ ? m_.surface_.flip_ : flip_; }

void SurfaceLink::open(const std::string& port) {
    if (port.empty()) return;
    m_.host_.selectSurface(unit_);
    const bool ok = m_.host_.openSurfacePort(port);
    m_.host_.selectSurface(0);
    if (!ok) return;
    port_ = port;
    if (unit_) sync();
    else m_.surfaceXt_.sync();
    touched_.fill(false);
    movedAt_.fill(-1e9);
    forget();
    send(mcu::backlight(15, unit_ ? mcu::kExtenderId : mcu::kSurfaceId));  // lit 15 minutes
    feedback();
}

// Faders down, LEDs and rings off, the display cleared: the surface left as found.
void SurfaceLink::close() {
    if (port_.empty()) return;
    for (int i = 0; i <= mcu::kMaster; ++i) send(mcu::fader(i, 0));
    for (int i = 0; i < mcu::kStrips; ++i) send({0xB0, uint8_t(48 + i), 0});
    for (int b = 0; b < 128; ++b)
        if (led_[size_t(b)] > 0) send(mcu::led(b, false));
    send(mcu::display(0, std::string(size_t(2 * mcu::kDisplayWidth), ' '), unit_ ? mcu::kExtenderId : mcu::kSurfaceId));
    m_.host_.selectSurface(unit_);
    m_.host_.openSurfacePort("");
    m_.host_.selectSurface(0);
    port_.clear();
    shift_ = option_ = control_ = alt_ = false;  // nothing held once closed
    windHeld_ = 0;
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
    // The extender: only by its name (automatic) or chosen; the surface's port is never one.
    if (unit_ && port_.empty()) {
        if (m_.nowMs_ - triedAt_ < 2000 && m_.nowMs_ >= triedAt_) return;
        triedAt_ = m_.nowMs_;
        m_.host_.selectSurface(1);
        const auto ports = m_.host_.surfacePorts();
        m_.host_.selectSurface(0);
        for (const std::string& p : ports) {
            if (p == m_.surface_.port() || p == m_.session_.gridPort()) continue;
            if (want.empty() ? mcu::looksLikeExtender(p) : p == want) {
                open(p);
                break;
            }
        }
        if (port_.empty()) return;
    }
    if (port_.empty()) {
        if (!want.empty()) {
            if (m_.nowMs_ - triedAt_ >= 2000 || m_.nowMs_ < triedAt_) {
                triedAt_ = m_.nowMs_;
                const auto ports = m_.host_.surfacePorts();
                if (std::find(ports.begin(), ports.end(), want) != ports.end()) open(want);
            }
        } else if (m_.nowMs_ - triedAt_ >= 2000 || m_.nowMs_ < triedAt_) {
            // Automatic: the first port that looks like a surface by its name, or answered the Mackie Control query,
            // and is not the Session's grid.
            triedAt_ = m_.nowMs_;
            const auto ports = m_.host_.surfacePorts();
            for (const std::string& p : ports)
                if ((mcu::looksLikeSurface(p) || m_.scout_.answered(p)) && p != m_.session_.gridPort() &&
                    p != m_.surfaceXt_.port() && !mcu::looksLikeExtender(p)) {
                    open(p);
                    break;
                }
            // None by its name: the query sent on the other ports, again only when they change (Indus's Yamaha 01X
            // as a Mackie Control on a port of his mio XL, 12/12/2026 21:26).
            if (port_.empty() && !m_.scout_.probing() && m_.scout_.detecting() == PortScout::Role::None) {
                std::vector<std::string> others;
                for (const std::string& p : ports)
                    if (p != m_.session_.gridPort() && p != m_.surfaceXt_.port()) others.push_back(p);
                if (others != m_.scout_.probed()) m_.scout_.probe(others);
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
        m_.host_.selectSurface(unit_);
        const auto ports = m_.host_.surfacePorts();
        const bool gone = std::find(ports.begin(), ports.end(), port_) == ports.end();
        if (gone) m_.host_.openSurfacePort("");
        m_.host_.selectSurface(0);
        if (gone) {
            port_.clear();
            if (!unit_) m_.surfaceXt_.sync();
            return;
        }
    }
    // Its own knobs' page while it runs.
    const std::string was = m_.knobOwner_;
    m_.knobOwner_ = port_;
    std::vector<uint8_t> msg;
    for (int i = 0; i < 256; ++i) {
        m_.host_.selectSurface(unit_);
        const bool got = m_.host_.surfaceMessage(msg);
        m_.host_.selectSurface(0);
        if (!got) break;
        // What was learned on its port, or a control armed, comes before the Mackie protocol (Indus, 27/12/2026),
        // as with a controller's file.
        if (!msg.empty() && msg.size() <= 3) {
            std::array<uint8_t, 3> m3{};
            std::copy(msg.begin(), msg.end(), m3.begin());
            // A fader's touch comes before its move: not what a control armed learns (review).
            const int st = m3[0] & 0xF0;
            const bool touch = (st == 0x90 || st == 0x80) && m3[1] >= mcu::kTouch && m3[1] <= mcu::kTouch + 8;
            if (!(touch && m_.learn_ && m_.learnTarget_) && m_.takeLearned(m3, port_)) continue;
        }
        apply(msg);
    }
    feedback();
    m_.knobOwner_ = was;
}

void SurfaceLink::setFirst(int first) {
    if (unit_ && first != m_.surface_.first_ + mcu::kStrips) {  // a bank asked on the extender: the surface's
        m_.surface_.setFirst(first - mcu::kStrips);
        return;
    }
    first_ = unit_ ? std::max(0, first) : std::clamp(first, 0, std::max(0, tracks() - 1));
    for (int i = 0; i < mcu::kStrips; ++i) {
        fader_[size_t(i)] = -1;
        ring_[size_t(i)] = -1;
        peak_[size_t(i)] = 0;
    }
    if (!unit_) m_.surfaceXt_.sync();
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
        if (e->index == mcu::kMaster && unit_) return;  // no Master on an extender
        // Flip: the fader moves what the V-Pot turns.
        gemui::Slider* target = flipped() && e->index != mcu::kMaster ? vpotSlider(e->index, track) : slider(faderId(e->index, track));
        if (gemui::Slider* s = target; s && s->enabled()) {
            m_.controlInput(*s, s->min() + double(e->value) / mcu::kFaderMax * (s->max() - s->min()));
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
        gemui::Slider* s = flipped() ? (track < tracks() ? slider(faderId(e->index, track)) : nullptr) : vpotSlider(e->index, track);
        if (!s || !s->enabled()) return;
        // A step of 1 % of the range; a slider of a few values (a choice, a switch): one value a turn.
        const double range = s->max() - s->min();
        const double by = range <= 16 ? (e->value > 0 ? 1.0 : -1.0) : e->value * range / 100.0;
        m_.controlInput(*s, std::clamp(s->value() + by, s->min(), s->max()));  // recorded
        if (pageMode() && !unit_) m_.showParam(vpotName(e->index, track), std::to_string(int(std::lround(s->value()))));
        return;
    }
    case K::Jog:
        // Scrub: the Song's entries, played from; otherwise the pattern.
        if (const int entries = int(m_.song_.song().entries.size()); (unit_ ? m_.surface_.scrub_ : scrub_) &&
                                                                      m_.extras_.global.songMode && entries > 0) {
            const int at = std::max(0, m_.seq_.songPos());
            m_.seq_.playFromEntry(std::clamp(at + (e->value > 0 ? 1 : -1), 0, entries - 1));
        } else if (e->value) m_.runMidiCommand(e->value > 0 ? "cmd:nextPattern" : "cmd:prevPattern");
        return;
    case K::Button:
        if (e->value) press(e->index);
        else release(e->index);
        return;
    }
}

void SurfaceLink::release(int b) {
    SurfaceLink& u = unit_ ? m_.surface_ : *this;  // the modifiers are the surface's
    if (b == mcu::kShift) u.shift_ = false;
    else if (b == mcu::kOption) u.option_ = false;
    else if (b == mcu::kControl) u.control_ = false;
    else if (b == mcu::kAlt) u.alt_ = false;  // read by SessionWindow::altHeld
    else if (b == mcu::kRewind || b == mcu::kForward) windHeld_ = 0;
}

// Rewind / Forward held: the previous or next pattern every 150 ms after the first.
void SurfaceLink::wind() {
    if (windHeld_ == 0 || m_.nowMs_ - windAt_ < 150) return;
    windAt_ = m_.nowMs_;
    m_.runMidiCommand(windHeld_ > 0 ? "cmd:nextPattern" : "cmd:prevPattern");
}

void SurfaceLink::press(int b) {
    SurfaceLink& u = unit_ ? m_.surface_ : *this;
    if (b >= mcu::kSolo && b < mcu::kSolo + mcu::kStrips) {
        const int t = first_ + b - mcu::kSolo;
        if (u.option_) {  // Option + Solo: every solo off
            for (int k = 0; k < tracks(); ++k)
                if (m_.iv(k, plugin::Track::Solo) != 0) m_.mix_.toggle(k, plugin::Track::Solo);
        } else if (t < tracks() && u.control_) {  // Control + Solo: this track's alone
            for (int k = 0; k < tracks(); ++k)
                if ((m_.iv(k, plugin::Track::Solo) != 0) != (k == t)) m_.mix_.toggle(k, plugin::Track::Solo);
        } else if (t < tracks()) m_.mix_.toggle(t, plugin::Track::Solo);
    } else if (b >= mcu::kMute && b < mcu::kMute + mcu::kStrips) {
        const int t = first_ + b - mcu::kMute;
        if (u.option_) {  // Option + Mute: every track heard
            for (int k = 0; k < tracks(); ++k)
                if (m_.iv(k, plugin::Track::Mute) != 0) m_.mix_.toggle(k, plugin::Track::Mute);
        } else if (t < tracks()) m_.mix_.toggle(t, plugin::Track::Mute);
    } else if (b >= mcu::kRec && b < mcu::kRec + mcu::kStrips) {
        // Rec: the track the notes record into (STYM2149's arm, as the Session's Arm); the current one
        // again: the Rec of the window in front.
        const int t = first_ + b - mcu::kRec;
        if (t >= tracks()) return;
        if (t == m_.cur_) m_.sessionWindow().toggleRecFront();
        else m_.focusTrack(t);
    } else if (b >= mcu::kF1 && b < mcu::kF1 + 8) {
        static constexpr const char* kWin[] = {"cmd:modeSession", "cmd:modeTracker", "cmd:modeSequencer", "cmd:modePianoRoll",
                                               "cmd:mixerWindow", "cmd:instruments", "cmd:prevWindow", "cmd:nextWindow"};
        m_.runMidiCommand(kWin[b - mcu::kF1]);
    } else if (b >= mcu::kView && b < mcu::kView + 8) {
        // The Global View's buttons, as printed: MIDI Tracks the Tracker, Inputs the Piano Roll, Audio Tracks the
        // Sequencer, Audio Inst. the Instruments, Aux the Session, Busses and Outputs the Mixer, User the next window.
        static constexpr const char* kWin[] = {"cmd:modeTracker", "cmd:modePianoRoll", "cmd:modeSequencer", "cmd:instruments",
                                               "cmd:modeSession", "cmd:mixerWindow", "cmd:mixerWindow", "cmd:nextWindow"};
        m_.runMidiCommand(kWin[b - mcu::kView]);
    } else if (b == mcu::kShift) u.shift_ = true;
    else if (b == mcu::kOption) u.option_ = true;
    else if (b == mcu::kControl) u.control_ = true;
    else if (b == mcu::kAlt) u.alt_ = true;
    else if (b == mcu::kFlip) u.flip_ = !u.flip_;
    else if (b == mcu::kSmpteBeats) u.smpte_ = !u.smpte_;
    else if (b == mcu::kZoom) u.zoom_ = !u.zoom_;
    else if (b == mcu::kScrub) u.scrub_ = !u.scrub_;
    else if (b == mcu::kCycle) m_.runMidiCommand("cmd:loop");
    else if (b == mcu::kClick) m_.runMidiCommand("cmd:metronome");
    else if (b == mcu::kSave) m_.runMidiCommand("cmd:save");
    else if (b == mcu::kMarker) m_.runMidiCommand("cmd:newScene");
    else if (b == mcu::kNudge) m_.runMidiCommand("cmd:quantize");
    else if (b == mcu::kWrite || b == mcu::kTouchMode || b == mcu::kLatch) {
        // The automation written: the Rec of the window in front, on.
        if (!m_.sessionWindow().recFrontOn()) m_.sessionWindow().toggleRecFront();
    } else if (b == mcu::kRead) {
        if (m_.sessionWindow().recFrontOn()) m_.sessionWindow().toggleRecFront();
    } else if (b == mcu::kEnter) m_.runMidiCommand("cmd:wheelPush");
    else if (b == mcu::kCancel) m_.runMidiCommand("cmd:stop");
    else if (u.zoom_ && b >= mcu::kUp && b <= mcu::kRight) {  // Zoom: the cursor of the window in front
        static constexpr const char* kCur[] = {"cmd:cursorUp", "cmd:cursorDown", "cmd:cursorLeft", "cmd:cursorRight"};
        m_.runMidiCommand(kCur[b - mcu::kUp]);
    } else if (b >= mcu::kSelect && b < mcu::kSelect + mcu::kStrips) {
        if (first_ + b - mcu::kSelect < tracks()) m_.focusTrack(first_ + b - mcu::kSelect);
    } else if (b >= mcu::kVPot && b < mcu::kVPot + mcu::kStrips) {
        // Pressed: the pan centred; the Send to 0; the pages nothing.
        const int track = first_ + b - mcu::kVPot;
        const VPot v = mode();
        if (v != VPot::Pan && v != VPot::Send && !unit_) return;
        if (gemui::Slider* s = vpotSlider(b - mcu::kVPot, track); s && s->enabled())
            m_.controlInput(*s, v == VPot::Send ? s->min() : (s->min() + s->max()) / 2);
    } else if (b >= mcu::kAssignTrack && b <= mcu::kAssignInstrument) {  // the V-Pots' mode
        static constexpr VPot kModes[] = {VPot::Sound, VPot::Send, VPot::Pan, VPot::TrackFx, VPot::Envelope, VPot::Knobs};
        setVpot(kModes[b - mcu::kAssignTrack]);
    } else if (b == mcu::kNameValue) {
        flipValues_ = !flipValues_;
        line2_.clear();
        if (unit_) m_.surface_.line2_.clear();
        else m_.surfaceXt_.line2_.clear();
    } else {
        const int base = unit_ ? m_.surface_.first_ : first_;
        switch (b) {
        case mcu::kBankLeft:
        case mcu::kLeft: m_.surface_.setFirst(base - bankStep()); break;
        case mcu::kBankRight:
        case mcu::kRight:
            if (base + bankStep() < tracks()) m_.surface_.setFirst(base + bankStep());
            break;
        case mcu::kChannelLeft: m_.surface_.setFirst(base - 1); break;
        case mcu::kChannelRight: m_.surface_.setFirst(base + 1); break;
        case mcu::kUp: m_.focusTrack(std::max(0, m_.cur_ - 1)); break;
        case mcu::kDown: m_.focusTrack(std::min(tracks() - 1, m_.cur_ + 1)); break;
        case mcu::kPlay:
            if (!m_.seq_.playing()) m_.seq_.togglePlay();
            break;
        case mcu::kStop: m_.host_.seqCommand(Host::SeqCommand::Stop); break;
        case mcu::kRecord: m_.sessionWindow().toggleRecFront(); break;  // the window in front's
        case mcu::kRewind:
        case mcu::kForward:
            if (shift_) {  // Shift: the first pattern of the bank, the last one used
                const ymseq::Project& pr = m_.seq_.proj();
                const int bank = pr.current / ymseq::kBankSize * ymseq::kBankSize;
                int to = bank;
                if (b == mcu::kForward)
                    for (int k = 0; k < ymseq::kBankSize; ++k)
                        if (pr.used[size_t(bank + k)]) to = bank + k;
                m_.seq_.pickPattern(to - bank);
            } else {
                m_.runMidiCommand(b == mcu::kRewind ? "cmd:prevPattern" : "cmd:nextPattern");
                windHeld_ = b == mcu::kRewind ? -1 : 1;  // held: on (wind)
                windAt_ = m_.nowMs_ + 250;
            }
            break;
        case mcu::kUndo: m_.runMidiCommand(shift_ ? "cmd:redo" : "cmd:undo"); break;
        default: break;
        }
    }
}

void SurfaceLink::feedback() {
    if (port_.empty()) return;
    const int n = tracks();
    if (!unit_ && first_ >= n) setFirst(n - 1);
    std::string names, values;
    for (int i = 0; i <= mcu::kMaster; ++i) {
        if (i == mcu::kMaster && unit_) break;  // no Master on an extender
        const int track = first_ + i;
        const bool here = i == mcu::kMaster || track < n;
        gemui::Slider* f = here ? slider(faderId(i, track)) : nullptr;
        // Flip (review): the motor shows what the fader moves, the V-Pot's; the ring the volume.
        const bool flip = flipped() && i != mcu::kMaster;
        gemui::Slider* const vol = f;
        if (flip) f = here || (pageMode() && !unit_) ? vpotSlider(i, track) : nullptr;
        if (flip && f && !f->enabled()) f = nullptr;
        // The motor: not while the fader is held or just moved by hand.
        const int pos = f ? int(std::lround(normal(*f) * mcu::kFaderMax)) : 0;
        const bool hand = touched_[size_t(i)] || m_.nowMs_ - movedAt_[size_t(i)] < 300;
        if (!hand && pos != fader_[size_t(i)]) {
            fader_[size_t(i)] = pos;
            send(mcu::fader(i, pos));
        }
        if (i == mcu::kMaster) break;
        // The V-Pot's ring: a dot for a pan, a bar from the left for the others.
        const VPot v = mode();
        const bool dot = !flip && (v == VPot::Pan || (unit_ && pageMode()));
        gemui::Slider* pot = flip ? vol : here || (pageMode() && !unit_) ? vpotSlider(i, track) : nullptr;
        // A track that plays nothing: its ring dark; the V-Pot still turns it.
        const bool used = !here || pageMode() || m_.trackUsed(track);
        const bool shown = used && pot && pot->enabled() && (pot->visible() || !dot);
        const int r = shown ? int(std::lround(normal(*pot) * 10)) + (dot ? 0 : 100) : -2;
        if (r != ring_[size_t(i)]) {
            ring_[size_t(i)] = r;
            send(shown ? mcu::ring(i, (r % 100) / 10.0, !dot) : std::vector<uint8_t>{0xB0, uint8_t(48 + i), 0});
        }
        names += mcu::cell(here || (pageMode() && !unit_) ? vpotName(i, track) : "");
        // The second line: the faders' values in Pan, the V-Pots' in the other modes; Name/Value the other ones.
        const bool potValues = (v != VPot::Pan) != (unit_ ? m_.surface_.flipValues_ : flipValues_);
        const gemui::Slider* shownValue = potValues ? (shown ? pot : nullptr) : f;
        values += mcu::cell(shownValue ? std::to_string(int(std::lround(shownValue->value()))) : "");
        const auto lit = [this](int b, bool on) {
            if (led_[size_t(b)] != int(on)) {
                led_[size_t(b)] = int(on);
                send(mcu::led(b, on));
            }
        };
        lit(mcu::kMute + i, here && used && m_.iv(track, plugin::Track::Mute) != 0);
        lit(mcu::kSolo + i, here && used && m_.iv(track, plugin::Track::Solo) != 0);
        lit(mcu::kSelect + i, here && used && track == m_.cur_);
        lit(mcu::kRec + i, here && track == m_.cur_ && m_.sessionWindow().recFrontOn());
    }
    const auto lit = [this](int b, bool on) {
        if (led_[size_t(b)] != int(on)) {
            led_[size_t(b)] = int(on);
            send(mcu::led(b, on));
        }
    };
    if (!unit_) {
        lit(mcu::kPlay, m_.seq_.playing());
        lit(mcu::kStop, !m_.seq_.playing());
        lit(mcu::kRecord, m_.sessionWindow().recFrontOn());
        static constexpr VPot kModes[] = {VPot::Sound, VPot::Send, VPot::Pan, VPot::TrackFx, VPot::Envelope, VPot::Knobs};
        for (int k = 0; k < 6; ++k) lit(mcu::kAssignTrack + k, vpot_ == kModes[k]);
        // the switches and the states they show.
        lit(mcu::kFlip, flip_);
        lit(mcu::kZoom, zoom_);
        lit(mcu::kScrub, scrub_);
        lit(mcu::kSmpteLed, smpte_);
        lit(mcu::kBeatsLed, !smpte_);
        lit(mcu::kCycle, m_.extras_.global.loop);
        lit(mcu::kClick, m_.extras_.global.metronome);
        lit(mcu::kWrite, m_.sessionWindow().recFrontOn());
        lit(mcu::kRead, !m_.sessionWindow().recFrontOn());
        bool anySolo = false;
        for (int k = 0; k < n && !anySolo; ++k) anySolo = m_.iv(k, plugin::Track::Solo) != 0;
        lit(mcu::kRudeSolo, anySolo);
        lit(mcu::kShift, shift_);
        lit(mcu::kOption, option_);
        lit(mcu::kControl, control_);
        lit(mcu::kAlt, alt_);
        // The Assignment display: the V-Pots' mode (Flip: "FL").
        static constexpr const char* kAssign[] = {"PN", "SE", "FX", "SN", "EN", "KN"};
        const std::string a = flip_ ? "FL" : kAssign[int(vpot_)];
        for (const auto& msg : mcu::assignDisplay(a, assign_)) send(msg);
        // The time display: Beats, the pattern, its bar, beat and step; SMPTE the time played (hours, minutes,
        // seconds, frames at 30 a second).
        const bool playing = m_.seq_.playing();
        if (playing && playMs_ < 0) playMs_ = m_.nowMs_;
        if (!playing) playMs_ = -1;
        char buf[24];
        if (smpte_) {
            const long ms = playMs_ < 0 ? 0 : long(m_.nowMs_ - playMs_);
            std::snprintf(buf, sizeof buf, "%3ld.%02ld.%02ld.%02ld ", ms / 3600000 % 1000, ms / 60000 % 60, ms / 1000 % 60,
                          ms % 1000 * 30 / 1000);
        } else {
            // The bar and beat of the signature and resolution chosen (review).
            const int st = std::max(0, m_.seq_.grid().playStep());
            const int bar = std::max(1, m_.seq_.barSteps()), beat = std::clamp(m_.seq_.beatSteps(), 1, bar);
            std::snprintf(buf, sizeof buf, "%3d.%02d.%02d.%03d", m_.seq_.proj().current % 1000 + 1, st / bar % 100 + 1,
                          st % bar / beat % 100 + 1, st % beat % 1000 + 1);
        }
        for (const auto& msg : mcu::timeDisplay(buf, time_)) send(msg);
        wind();
    }
    const int device = unit_ ? mcu::kExtenderId : mcu::kSurfaceId;
    if (names != line1_) {
        line1_ = names;
        send(mcu::display(0, names, device));
    }
    if (values != line2_) {
        line2_ = values;
        send(mcu::display(mcu::kDisplayWidth, values, device));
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
