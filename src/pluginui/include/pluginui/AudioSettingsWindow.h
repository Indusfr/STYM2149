// STYM2149 — pluginui: Audio/MIDI settings window of the standalone applications, drawn in GEM (Indus, 07/11/2026
// 11:13)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Opened by Options > Audio/MIDI settings (STYM2149) and Options > Audio settings (STYM2149 Player) in place of JUCE's
// dialogue, whose rows it keeps in the same order and the same places: the labels right-aligned in a column, the
// controls after them. Audio device type (when there are several), Output (Device for a type that opens one device for
// both ways, ASIO) and its Test button, Active output channels (a list of the pairs, each with its check box), Sample
// rate, Audio buffer size, Control Panel and Reset Device (a device that has its own panel), then Active MIDI inputs (a
// list of the inputs with their check boxes) and Bluetooth MIDI where the system pairs such devices. The Player has
// neither the MIDI rows nor an audio input. A menu button shows its value, its menu the choices with the current one
// checked, like the Settings window's. A choice applies at once, as in JUCE's dialogue; OK, the default button centred at
// the bottom, Enter, the close box or Escape close the window. The device that cannot be opened says so in a
// GEM box. The window follows the devices
// plugged or unplugged while it is open (Host::audioDevicesVersion).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "gemui/Scroll.h"
#include "pluginui/Host.h"

namespace stym::pluginui {

class SettingsOwner;

// A list whose rows each have a GEM check box, a cross in it while on (the CROSSED state of GEM objects): JUCE's lists
// of channels and of MIDI inputs. A click on a row switches it. The rows that do not fit scroll. Their names are the
// system's: never translated.
class CheckList : public gemui::Widget {
public:
    static constexpr int kRowH = 18;  // height of a row (logical pixels): the 16 px check box and 1 px above and below

    CheckList();
    ~CheckList() override;
    CheckList(const CheckList&) = delete;
    CheckList& operator=(const CheckList&) = delete;

    // The rows (names and states); `empty`: the text shown in grey when there are none.
    void setRows(const std::vector<std::string>& names, const std::vector<bool>& on);
    void setEmptyText(std::string t) { empty_ = std::move(t); }
    size_t rows() const noexcept { return rows_.size(); }
    bool rowOn(size_t i) const noexcept { return i < rows_.size() && rows_[i]->on; }
    std::string rowName(size_t i) const { return i < rows_.size() ? rows_[i]->name : std::string(); }
    // Height for `visible` rows, frame included.
    static int heightFor(int visible) noexcept { return visible * kRowH + 4; }
    // Places the rows in the box (called after setBox and setRows).
    void layout();
    // Row i clicked (tests, and the mouse): calls onFlip, nothing while the list is disabled. The list does not change
    // the row's state itself: the owner asks the host, then sets the rows again from what the host reports.
    void flip(size_t i);
    std::function<void(size_t row)> onFlip;
    std::optional<gemui::Rect> rowRect(size_t i) const;

    void paint(gemui::Painter& p) override;

private:
    // One row, a child of the scroll pane; a left press calls `pressed` (flip of its index).
    struct Row : gemui::Widget {
        std::string name;
        bool on = false;
        std::function<void()> pressed;
        bool acceptsMouse() const noexcept override { return true; }
        void mouseDown(const gemui::MouseEvent& e) override {
            if (e.button == gemui::MouseButton::Left && pressed) pressed();
        }
        void paint(gemui::Painter& p) override;
    };
    gemui::ScrollPane pane_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::string empty_;
};

// Owned by the SettingsOwner (MainWindow or PlayerWindow), used on the message thread; opened only where the host owns
// the audio device (Host::hasAudioSettings: the standalone application). It holds no setting: each pick goes to the
// host at once (Host::setAudioType, setAudioOutput...), and the rows are read back from Host::audioDevices.
class AudioSettingsWindow : public gemui::FloatWindow {
public:
    // JUCE's dialogue is 500 px wide, its labels end at 35 % and its controls take the next 60 %: the same proportions
    // on 600 px, for the 8-pixel characters of the GEM font (wider than JUCE's).
    static constexpr int kW = 600;

    // `midi`: the MIDI rows (STYM2149; not the Player).
    AudioSettingsWindow(SettingsOwner& owner, bool midi);

    // Opens the window, centred on the desktop the first time, the devices scanned again.
    void show();
    // At each tick of the owner: the devices read again when the host says they changed.
    void poll();
    // The rows shown again from the host's devices.
    void refresh();
    // Enter with the window in front of the others and no menu open: OK. True when the key was used.
    bool dialogKey(const gemui::KeyEvent& e);

    // Ids of the controls (tests, captures): "audioWin", "audioType", "audioOutput", "audioTest", "audioPairs",
    // "audioRate", "audioBuffer", "audioPanel", "audioReset", "audioMidi", "audioBluetooth", "audioOk". Nothing for a row not
    // shown.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    const gemui::Button* button(std::string_view id) const noexcept;
    CheckList& pairsList() noexcept { return pairs_; }
    CheckList& midiList() noexcept { return midi_; }
    const std::string& shownLabel(std::string_view id) const noexcept;
    // The entries of a menu button's menu and the checked one, as its click opens them.
    std::vector<gemui::MenuItem> items(std::string_view id, int& checked);

    // "512 samples (10.7 ms)", JUCE's text of a buffer size at a rate.
    static std::string bufferText(int samples, int rateHz);
    static std::string rateText(int hz);
    static constexpr const char* kNone = "<< none >>";
    // Shortened with "..." to fit `w` pixels of 16 px text (a long device name).
    static std::string fit(const std::string& text, double w);

private:
    void build();   // creates the labels, buttons and lists
    void wire();    // the menu buttons open items(); the other buttons and the lists call the host
    void layout();  // JUCE's rows, those that apply to the device shown; the window's height follows
    void report(const std::string& error);  // the GEM box of a device that cannot be opened

    SettingsOwner& m_;
    const bool midiRows_;
    Host::AudioDevices d_;          // the devices and settings as last read from the host
    uint64_t seen_ = ~uint64_t(0);  // Host::audioDevicesVersion at that read (~0: never read)
    bool placed_ = false;           // centred once; later openings keep the place the user left
    gemui::Label labType_{"Audio device type:"}, labOutput_{"Output:"}, labPairs_{"Active output channels:"},
        labRate_{"Sample rate:"}, labBuffer_{"Audio buffer size:"}, labMidi_{"Active MIDI inputs:"};
    gemui::Button type_, output_, test_{"Test"}, rate_, buffer_, panel_{"Control Panel"}, reset_{"Reset Device"},
        bluetooth_{"Bluetooth MIDI"};
    // OK, the default button with its thick border, closes the window (Indus, 07/11/2026 13:16).
    gemui::Button ok_{"OK", gemui::Button::Style::Default};
    CheckList pairs_, midi_;
};

}  // namespace stym::pluginui
