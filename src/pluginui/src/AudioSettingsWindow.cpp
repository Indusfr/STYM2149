// STYM2149 — pluginui: Audio/MIDI settings window drawn in GEM
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/AudioSettingsWindow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "gemui/Controls.h"
#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Menu.h"
#include "pluginui/SettingsWindow.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Font;
using gemui::Label;
using gemui::MenuItem;
using gemui::Rect;
namespace colors = gemui::colors;

namespace {

// JUCE's AudioDeviceSelectorComponent at its item height of 24 px: the controls start at 35 % of the width and take
// 60 % of it, a quarter of the item between two rows of the device, three quarters after the type, and 15 px above the
// first row. The GEM rows are the height of a button.
constexpr double kLabelCol = 0.35, kControlCol = 0.60;
constexpr double kTopGap = 15, kSpace = 6;  // 15 px above the first row; 6 px, a quarter of JUCE's 24 px item
constexpr double kLabelGap = 8;  // between a label's right edge and its control
constexpr int kPairsRows = 4;    // JUCE: lists of channels at most 100 px high (4 rows of 22 px)
constexpr int kMidiRows = 8;     // JUCE: the MIDI inputs on at most 8 items

constexpr const char* kTypeTip = "The audio system the application plays through";
constexpr const char* kOutputTip = "The audio device the application plays on";
constexpr const char* kTestTip = "Plays a test tone";
constexpr const char* kPairsTip = "The output channels the application plays on, two by two";
constexpr const char* kRateTip = "The sample rate of the device";
constexpr const char* kBufferTip = "The size of the device's audio buffer: smaller plays sooner, larger is safer";
constexpr const char* kPanelTip = "Opens the device's own control panel";
constexpr const char* kResetTip =
    "Resets the audio interface - sometimes needed after changing a device's properties in its custom control panel";
constexpr const char* kMidiTip = "The MIDI inputs the application listens to";
constexpr const char* kBluetoothTip = "Scan for bluetooth MIDI devices";
constexpr const char* kOkTip = "Close the window: the settings are already applied";

}  // namespace

// ------------------------------------------------------------------------------------------- CheckList

CheckList::CheckList() {
    pane_.setBarSize(16);
    pane_.setClosed(true);
    add(pane_);
}

CheckList::~CheckList() = default;

// The row widgets are kept and reused (only their count changes), so that the pane keeps its scroll position.
void CheckList::setRows(const std::vector<std::string>& names, const std::vector<bool>& on) {
    while (rows_.size() > names.size()) rows_.pop_back();
    while (rows_.size() < names.size()) {
        auto r = std::make_unique<Row>();
        const size_t i = rows_.size();
        r->pressed = [this, i] { flip(i); };
        pane_.add(*r);
        rows_.push_back(std::move(r));
    }
    for (size_t i = 0; i < names.size(); ++i) {
        Row& r = *rows_[i];
        const bool v = i < on.size() && on[i];
        if (r.name != names[i] || r.on != v) {
            r.name = names[i];
            r.on = v;
            r.repaint();
        }
    }
    layout();
    repaint();
}

// The pane inside the 1 px outline; its vertical bar takes room only when the rows overflow.
void CheckList::layout() {
    const Rect b = bounds();
    pane_.setBounds({b.x + 1, b.y + 1, std::max(0, b.w - 2), std::max(0, b.h - 2)});
    const int contentH = int(rows_.size()) * kRowH + 2;
    const int w = pane_.bounds().w - (contentH > pane_.bounds().h ? pane_.barSize() : 0);
    pane_.setContentSize(w, contentH);
    pane_.scrollTo(pane_.scroll());  // brought back inside what overflows now
    const gemui::Point o = pane_.contentOrigin();
    for (size_t i = 0; i < rows_.size(); ++i) rows_[i]->setBounds({o.x, o.y + 1 + int(i) * kRowH, w, kRowH});
}

void CheckList::flip(size_t i) {
    if (i >= rows_.size() || !enabled()) return;
    if (onFlip) onFlip(i);
}

std::optional<Rect> CheckList::rowRect(size_t i) const {
    if (i >= rows_.size()) return std::nullopt;
    return rows_[i]->bounds();
}

// White, a 1 px black outline (JUCE's list outline); with no rows, the grey text in the upper half, as JUCE draws it.
void CheckList::paint(gemui::Painter& p) {
    const Rect b = bounds();
    p.fill(b, colors::kWhite);
    p.frame(b, 1, colors::kBlack);
    if (rows_.empty() && !empty_.empty()) {
        const double w = Font::width(empty_, 16);
        p.text(empty_, b.x + (b.w - w) / 2, b.y + (b.h / 2 - 16) / 2.0 + 1, 16, colors::kGreyDisabled);
    }
}

// The check box (16 px, a 1 px border, the cross of GEM's CROSSED state while on) then the name, never translated.
void CheckList::Row::paint(gemui::Painter& p) {
    const Rect r = bounds();
    const Rect box{r.x + 3, r.y + 1, 16, 16};
    gemui::CheckBox::paintSquare(p, box, on, colors::kBlack);
    const gemui::RawText raw;
    p.text(name, box.right() + 6, r.y + 1, 16, colors::kBlack);
}

// ------------------------------------------------------------------------------------------- the window

// Hidden until show, which centres it the first time.
AudioSettingsWindow::AudioSettingsWindow(SettingsOwner& owner, bool midi) : m_(owner), midiRows_(midi) {
    build();
    wire();
    place({160, 70, double(kW) + 12, 300});  // provisional size: layout() sets the real one at the first refresh
}

void AudioSettingsWindow::build() {
    setTitle(midiRows_ ? "AUDIO/MIDI SETTINGS" : "AUDIO SETTINGS");
    for (Label* l : {&labType_, &labOutput_, &labPairs_, &labRate_, &labBuffer_, &labMidi_}) {
        l->setAlign(Label::Align::Right);
        add(*l);
    }
    for (Button* b : {&type_, &output_, &rate_, &buffer_}) {
        b->setPopup(true);  // a GEM pop-up button, with its shadow
        b->setRaw(b != &buffer_);  // the system's names and numbers; the buffer's text is translated
        add(*b);
    }
    type_.setTip(kTypeTip);
    output_.setTip(kOutputTip);
    rate_.setTip(kRateTip);
    buffer_.setTip(kBufferTip);
    test_.setTip(kTestTip);
    panel_.setTip(kPanelTip);
    reset_.setTip(kResetTip);
    bluetooth_.setTip(kBluetoothTip);
    ok_.setTip(kOkTip);
    for (Button* b : {&test_, &panel_, &reset_, &bluetooth_, &ok_}) add(*b);
    pairs_.setTip(kPairsTip);
    pairs_.setEmptyText("(no audio output channels found)");
    midi_.setTip(kMidiTip);
    midi_.setEmptyText("(No MIDI inputs available)");
    add(pairs_);
    add(midi_);
}

void AudioSettingsWindow::wire() {
    for (const char* id : {"audioType", "audioOutput", "audioRate", "audioBuffer"}) {
        Button* b = const_cast<Button*>(button(id));
        b->onClick = [this, b, id] {
            int checked = -1;
            std::vector<MenuItem> list = items(id, checked);
            if (!list.empty()) m_.popup(*b, std::move(list), checked);
        };
    }
    test_.onClick = [this] { m_.host_.playTestSound(); };
    panel_.onClick = [this] { m_.host_.showAudioControlPanel(); };
    reset_.onClick = [this] { m_.host_.resetAudioDevice(); };
    bluetooth_.onClick = [this] { m_.host_.pairBluetoothMidi(); };
    ok_.onClick = [this] { close(); };
    // The rows shown again after the press that switched one, which may remove its row (a device gone meanwhile).
    pairs_.onFlip = [this](size_t i) {
        report(m_.host_.flipAudioPair(int(i)));
        m_.playerDesk().after(0, [this] { refresh(); });
    };
    // The Session's grid follows the inputs (Indus, 10/12/2026 02:08): the grid's input, shown on with
    // "(Session)", turned off releases the grid; another turned on takes the grid's place (SettingsOwner::gridFollowInput).
    midi_.onFlip = [this](size_t i) {
        if (i >= d_.midi.size()) return;
        const Host::AudioDevices::Midi m = d_.midi[i];
        const bool grid = !m.name.empty() && m.name == m_.gridMidiPort();
        const bool on = !(m.on || grid);
        if (grid) m_.gridFollowInput(m.name, false);  // closing the grid turns its input on again: off after
        m_.host_.setMidiInput(m.id, on);
        if (on) m_.gridFollowInput(m.name, true);
        m_.playerDesk().after(0, [this] { refresh(); });
    };
}

std::string AudioSettingsWindow::rateText(int hz) { return std::to_string(hz) + " Hz"; }

// The latency of one buffer in milliseconds, to one decimal.
std::string AudioSettingsWindow::bufferText(int samples, int rateHz) {
    const double rate = rateHz > 0 ? rateHz : 48000.0;  // JUCE's rate when the device gives none
    char ms[32];
    // The decimal point whatever the locale.
    std::snprintf(ms, sizeof ms, "%s", gemui::formatDecimal("%.1f", samples * 1000.0 / rate).c_str());
    return std::to_string(samples) + " samples (" + ms + " ms)";
}

std::string AudioSettingsWindow::fit(const std::string& text, double w) {
    const gemui::RawText raw;
    if (Font::width(text, 16) <= w) return text;
    std::string t = text;
    while (!t.empty()) {
        // Back by one UTF-8 character.
        size_t n = t.size() - 1;
        while (n > 0 && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
        t.resize(n);
        if (Font::width(t + "...", 16) <= w) return t + "...";
    }
    return "...";
}

// Each entry applies its value through the host at once, reports an error in a GEM box, and reads the rows again.
std::vector<MenuItem> AudioSettingsWindow::items(std::string_view id, int& checked) {
    std::vector<MenuItem> out;
    checked = -1;
    auto entry = [&out](std::string label, bool raw, std::function<void()> pick) {
        MenuItem m;
        m.label = std::move(label);
        m.raw = raw;
        m.pick = std::move(pick);
        out.push_back(std::move(m));
    };
    if (id == "audioType") {
        for (size_t i = 0; i < d_.types.size(); ++i)
            entry(d_.types[i], true, [this, i] {
                report(m_.host_.setAudioType(int(i)));
                refresh();
            });
        checked = d_.type;
    } else if (id == "audioOutput") {
        // The devices, then none, as JUCE lists them.
        for (size_t i = 0; i < d_.outputs.size(); ++i)
            entry(d_.outputs[i], true, [this, i] {
                report(m_.host_.setAudioOutput(int(i)));
                refresh();
            });
        entry(kNone, false, [this] {
            report(m_.host_.setAudioOutput(-1));
            refresh();
        });
        checked = d_.output >= 0 ? d_.output : int(d_.outputs.size());
    } else if (id == "audioRate") {
        for (size_t i = 0; i < d_.rates.size(); ++i) {
            const int hz = d_.rates[i];
            if (hz == d_.rate) checked = int(i);
            entry(rateText(hz), true, [this, hz] {
                report(m_.host_.setAudioRate(hz));
                refresh();
            });
        }
    } else if (id == "audioBuffer") {
        for (size_t i = 0; i < d_.buffers.size(); ++i) {
            const int n = d_.buffers[i];
            if (n == d_.buffer) checked = int(i);
            entry(bufferText(n, d_.rate), false, [this, n] {
                report(m_.host_.setAudioBuffer(n));
                refresh();
            });
        }
    }
    return out;
}

void AudioSettingsWindow::report(const std::string& error) {
    if (error.empty()) return;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Error when trying to open audio device!"}, {""}, {error, 12, colors::kHint}};
    gemui::Alert::open(m_.playerDesk(), std::move(spec));
}

// The host scans the devices again first (a device plugged in while the window was closed).
void AudioSettingsWindow::show() {
    m_.host_.scanAudioDevices();
    const bool first = !placed_;
    open();
    seen_ = ~uint64_t(0);
    refresh();
    if (first) {
        // Centred on the desktop the first time, as JUCE centres its dialogue; then where it was left.
        placed_ = true;
        const gemui::Desktop& d = m_.playerDesk();
        const Rect b = bounds();
        const int top = d.workTop();
        place({double(std::max(0, (d.width() - b.w) / 2)), double(std::max(top, top + (d.height() - top - b.h) / 2)),
               double(b.w), double(b.h)});
        layout();
    }
}

// Enter is OK only for the frontmost window, while no menu or modal box takes the keyboard.
bool AudioSettingsWindow::dialogKey(const gemui::KeyEvent& e) {
    if (e.key != gemui::Key::Enter || !isOpen() || m_.playerDesk().hasPopups() || m_.playerDesk().hasModal()) return false;
    if (!parent() || gemui::FloatWindow::topmost(*parent()) != this) return false;
    close();
    return true;
}

// Cheap at each tick: a version number compared; the devices are read only when it changed.
void AudioSettingsWindow::poll() {
    if (!isOpen() || m_.host_.audioDevicesVersion() == seen_) return;
    refresh();
}

void AudioSettingsWindow::refresh() {
    if (!isOpen()) return;
    seen_ = m_.host_.audioDevicesVersion();
    d_ = m_.host_.audioDevices();
    labOutput_.setText(d_.oneDevice ? "Device:" : "Output:");
    type_.setText(d_.type >= 0 && d_.type < int(d_.types.size()) ? d_.types[size_t(d_.type)] : std::string());
    rate_.setText(d_.rate > 0 ? rateText(d_.rate) : std::string());
    buffer_.setText(d_.buffer > 0 ? bufferText(d_.buffer, d_.rate) : std::string());
    test_.setEnabled(d_.output >= 0);
    pairs_.setRows(d_.pairs, d_.pairOn);
    std::vector<std::string> names;
    std::vector<bool> on;
    const std::string grid = midiRows_ ? m_.gridMidiPort() : std::string();
    for (const Host::AudioDevices::Midi& m : d_.midi) {
        const bool held = !grid.empty() && m.name == grid;  // the Session's grid controller
        names.push_back(held ? m.name + " (Session)" : m.name);
        on.push_back(m.on || held);
    }
    midi_.setRows(names, on);
    layout();
}

// ------------------------------------------------------------------------------------------- layout

// JUCE's places: the labels end at 35 % of the width, right-aligned, the controls take the next 60 %; a list's label
// on the list's middle line, that of the MIDI inputs on its first row.
void AudioSettingsWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x0 = ox + 6;  // inside the frame (6)
    // JUCE's proportions on kW; the column of the labels wider when one of them (translated) needs it.
    double labW = 0;
    for (const Label* l : {&labType_, &labOutput_, &labPairs_, &labRate_, &labBuffer_, &labMidi_})
        labW = std::max(labW, l->naturalWidth());
    const double lc = std::max(std::round(kW * kLabelCol), std::ceil(labW) + 4 + kLabelGap);
    const double cx = x0 + lc, cw = std::round(kW * kControlCol);
    const double w = lc + cw + std::round(kW * (1 - kLabelCol - kControlCol));
    const double rowH = type_.naturalHeight();
    double y = oy + 6 + gemui::TitleBar::kHeight + kTopGap;
    auto label = [&](Label& l, double top, double h) {
        l.setVisible(true);
        l.setBox({x0 + 4, top + (h - 16) / 2, cx - kLabelGap - x0 - 4, 16});
    };
    auto hide = [](std::initializer_list<gemui::Widget*> ws) {
        for (gemui::Widget* v : ws) v->setVisible(false);
    };
    auto popupText = [&](Button& b, double bw) {
        // The text that fits the button (its 1 px border, padding and shadow), a long device name shortened.
        const double room = bw - b.widthFor("") - 4;
        if (!b.text().empty()) b.setText(fit(b.text(), room));
    };

    // Audio device type, when there are several.
    const bool types = d_.types.size() > 1;
    if (types) {
        label(labType_, y, rowH);
        type_.setVisible(true);
        type_.setBox({cx, y, cw, rowH});
        popupText(type_, cw);
        y += rowH + 3 * kSpace;
    } else {
        hide({&labType_, &type_});
    }

    // Output (or Device) and Test.
    label(labOutput_, y, rowH);
    const double tw = std::ceil(test_.naturalWidth());
    output_.setVisible(true);
    test_.setVisible(true);
    test_.setBox({cx + cw - tw, y, tw, rowH});
    output_.setBox({cx, y, cw - tw - kSpace, rowH});
    output_.setText(d_.output >= 0 && d_.output < int(d_.outputs.size()) ? d_.outputs[size_t(d_.output)]
                                                                          : gemui::uiString(kNone));
    popupText(output_, cw - tw - kSpace);
    y += rowH + kSpace;

    // The rows of an open device.
    const bool open = d_.open;
    if (open && !d_.pairs.empty()) {
        const int shown = std::clamp(int(d_.pairs.size()), 2, kPairsRows);
        const double lh = CheckList::heightFor(shown);
        pairs_.setVisible(true);
        pairs_.setBox({cx, y, cw, lh});
        pairs_.layout();
        label(labPairs_, y, lh);
        y += lh + kSpace;
    } else {
        hide({&labPairs_, &pairs_});
    }
    y += 2 * kSpace;
    if (open) {
        label(labRate_, y, rowH);
        rate_.setVisible(true);
        rate_.setBox({cx, y, cw, rowH});
        y += rowH + kSpace;
        label(labBuffer_, y, rowH);
        buffer_.setVisible(true);
        buffer_.setBox({cx, y, cw, rowH});
        y += rowH + kSpace;
    } else {
        hide({&labRate_, &rate_, &labBuffer_, &buffer_});
    }
    y += kSpace;
    if (open && d_.controlPanel) {
        const double pw = std::ceil(panel_.naturalWidth()), rw = std::ceil(reset_.naturalWidth());
        panel_.setVisible(true);
        reset_.setVisible(true);
        panel_.setBox({cx, y, pw, rowH});
        reset_.setBox({cx + pw + kSpace, y, rw, rowH});
        y += rowH + kSpace;
    } else {
        hide({&panel_, &reset_});
    }

    // MIDI inputs and Bluetooth MIDI (not the Player).
    if (midiRows_) {
        y += kSpace;
        const int shown = std::clamp(int(d_.midi.size()), 2, kMidiRows);
        const double lh = CheckList::heightFor(shown);
        midi_.setVisible(true);
        midi_.setBox({cx, y, cw, lh});
        midi_.layout();
        labMidi_.setVisible(true);
        labMidi_.setBox({x0 + 4, y + 1 + (CheckList::kRowH - 16) / 2.0, cx - kLabelGap - x0 - 4, 16});
        y += lh + kSpace;
        if (d_.bluetooth) {
            bluetooth_.setVisible(true);
            bluetooth_.setBox({cx, y, cw, rowH});
            y += rowH + kSpace;
        } else {
            bluetooth_.setVisible(false);
        }
    } else {
        hide({&labMidi_, &midi_, &bluetooth_});
    }
    // OK centred at the bottom (Indus, 07/11/2026 13:17).
    y += kSpace;
    const double okw = std::ceil(std::max(ok_.naturalWidth(), 72.0)), okh = ok_.naturalHeight();
    ok_.setBox({std::round(x0 + (w - okw) / 2), y, okw, okh});
    y += okh + kSpace + 4;

    const double h = y + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w + 12 - box().w) > 0.01) place({ox, oy, w + 12, h});
    repaint();
}

// ------------------------------------------------------------------------------------------- tests

std::optional<Rect> AudioSettingsWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "audioWin") return bounds();
    if (id == "audioPairs") return pairs_.visible() ? std::optional<Rect>(pairs_.bounds()) : std::nullopt;
    if (id == "audioMidi") return midi_.visible() ? std::optional<Rect>(midi_.bounds()) : std::nullopt;
    if (const Button* b = button(id); b && b->visible()) return b->bounds();
    return std::nullopt;
}

const Button* AudioSettingsWindow::button(std::string_view id) const noexcept {
    if (id == "audioType") return &type_;
    if (id == "audioOutput") return &output_;
    if (id == "audioTest") return &test_;
    if (id == "audioRate") return &rate_;
    if (id == "audioBuffer") return &buffer_;
    if (id == "audioPanel") return &panel_;
    if (id == "audioReset") return &reset_;
    if (id == "audioBluetooth") return &bluetooth_;
    if (id == "audioOk") return &ok_;
    return nullptr;
}

const std::string& AudioSettingsWindow::shownLabel(std::string_view id) const noexcept {
    static const std::string none;
    if (id == "audioType") return labType_.text();
    if (id == "audioOutput") return labOutput_.text();
    if (id == "audioPairs") return labPairs_.text();
    if (id == "audioRate") return labRate_.text();
    if (id == "audioBuffer") return labBuffer_.text();
    if (id == "audioMidi") return labMidi_.text();
    return none;
}

}  // namespace stym::pluginui
