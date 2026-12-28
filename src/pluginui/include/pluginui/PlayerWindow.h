// STYM2149 — pluginui: the window of the STYM2149 Player application
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The STYM2149 Player is the Player view of STYM2149 on its own: a standalone application that plays YM, SNDH,
// maxYMiser, TTrak, YM-Tracker, XM, MOD, S3M and OKT files, without the instrument. Its desktop is the compact one of
// the Player view: as wide as the Settings window, as tall as the menu bar, the main window and a margin around it.
// The main window holds the Player view (PlayerView: PLAYER, PLAYLIST, VOICES, EXPORT), the oscilloscope and the
// register monitor, then the volume. The menus are those of the Player view: the Fuji (Information, Shortcuts), File
// (Play..., Playlist, Quit), Edit (Undo, Redo, Select all), Windows and Options (Audio settings, Settings...).
//
// Like MainWindow, it reads everything from its host (Host.h) at each tick() and keeps of its own only the screen
// state. Everything happens on the message thread.
#pragma once
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Desktop.h"
#include "gemui/Menu.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/Mapping.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "pluginui/BackgroundJob.h"
#include "pluginui/DeskShortcuts.h"
#include "pluginui/DeskSize.h"
#include "pluginui/HelpWindow.h"
#include "pluginui/Host.h"
#include "pluginui/Languages.h"
#include "pluginui/PlayerView.h"
#include "pluginui/AudioSettingsWindow.h"
#include "pluginui/SettingsWindow.h"
#include "pluginui/TunePlayback.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class InfoDemo;
class InfoMusic;

// The root widget of the Player application: owns the desktop, the menu bar, the main window and its floating windows.
// The host (the JUCE editor of the Player build, or a test host) creates it, forwards input to the desktop and calls
// tick() at frameRate(). It is a PlayerHost for its PlayerView and TunePlayback, and a SettingsOwner for its Settings
// window, with the Player's subset of the rows.
class PlayerWindow : public gemui::Widget, public SettingsOwner {
public:
    // The main window: 980 px wide (the instrument's), a margin from the edges of the desktop and the menu bar; in the
    // compact view, stretched to the desktop's edges right under the menu bar.
    static constexpr int kWinW = 980, kPad = 10;
    // The desktop: 1000 px wide, the width of the Settings window; its height follows the main window's.
    static constexpr int kDeskW = 1000;
    static_assert(kDeskW % 8 == 0 && kDeskW >= kWinW + 2 * kPad);

    explicit PlayerWindow(Host& host);  // `host` must outlive the window
    ~PlayerWindow() override;

    gemui::Desktop& desktop() noexcept { return desk_; }
    // The desktop's size in pixels (before the host's zoom): the host sizes its window from them after each tick.
    int deskWidth() const noexcept { return deskW_; }
    int deskHeight() const noexcept { return deskH_; }

    // Message thread, at the editor's rate: reads the parameters, the non-automatable state and the engine status
    // again, polls the player, advances the desktop's timers (menus, tooltips).
    void tick(double nowMs);
    // Frames a second the host asks for: 60, every animation at the screen's refresh (50 for the demo of the
    // Information box and 30 otherwise before).
    int frameRate() const noexcept { return 60; }

    // Files dropped on the window: the files the player plays go to the end of the playlist, those of a folder too;
    // the first of them plays when no tune plays. False when none of them is a tune.
    bool dropFiles(const std::vector<std::string>& paths, std::optional<gemui::Point> at = std::nullopt);
    // Files given by the system: the command line, a double click on an associated file (tunes, playlists,
    // .stym): as dropped.
    bool openArguments(const std::vector<std::string>& paths) { return dropFiles(paths); }
    void setModifiers(const gemui::Modifiers&) {}  // the same interface as MainWindow's; nothing uses them here
    // The system asks the application to quit (its window's close box): the Quit box, once.
    void requestQuit();
    // A sample decoded by the host for the instrument's windows: the Player has none.
    void applySampleLoad(std::function<void(plugin::NonParamState&)>) {}

    // The text of the demo's scroller in the Information box.
    static std::string_view demoText() noexcept;

    // Window commands, also used by the tests.
    void openMenu(int title);  // 0 Fuji, 1 File, 2 Edit, 3 Windows, 4 Options
    void showInfo();           // the Information box (Fuji menu), its demo and its music
    PlayerView& playerView() noexcept { return view_; }
    SettingsWindow& settingsWindow() noexcept { return settings_; }
    AudioSettingsWindow& audioSettingsWindow() noexcept { return audio_; }  // Options > Audio settings
    const Scope& scope() const noexcept { return scope_; }
    const RegisterMonitor& registerMonitor() const noexcept { return regs_; }
    // The shortcuts of the desktop, for the tests and the capture tool.
    DeskShortcuts& deskShortcuts() noexcept { return shortcuts_; }
    const std::string& title() const noexcept { return title_.title(); }
    // Box of a part (captures, tests): "playerWin", "menuBar", the Player view's ids, "scope", "regs".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

    // gemui::Widget
    void paint(gemui::Painter& p) override;
    void paintOver(gemui::Painter& p) override;  // outline of a desktop icon being dragged, above the windows
    bool keyDown(const gemui::KeyEvent& e) override;  // the menus' shortcuts, then the Player view's keys

    // PlayerHost (PlayerHost.h): what the Player view and TunePlayback ask of the window that holds them.
    gemui::Desktop& playerDesk() noexcept override { return desk_; }
    void popup(gemui::Widget& anchor, std::vector<gemui::MenuItem> items, int checked, bool columns = false) override;
    void showMessage(std::string_view text, gemui::AlertIcon icon = gemui::AlertIcon::Stop) override;
    void refreshRegisters() override;
    void playFile() override { tunes_.playFile(); }
    void playPath(const std::string& path, bool start = false) override { tunes_.playPath(path, start); }
    void layout() override;
    void fitDesk() override;
    gemui::Point wantedDesk() const;  // the desktop's size for the view (and, in Mini, the windows and boxes open)
    gemui::Point mainOffset() const noexcept { return off_; }  // tests
    void exportPlayer(const plugin::PlayerExportSettings& settings, const std::string& name) override {
        tunes_.exportPlayer(settings, name);
    }
    bool startJob(BackgroundJob::Work work, std::function<void()> done) override;
    bool exporting() const noexcept override { return job_.running(); }
    void cancelJob() override { job_.cancel(); }

    // SettingsOwner: the Settings window shows the Player view's rows only (player() is true).
    const plugin::ParamValues& values() const noexcept override { return values_; }
    const plugin::NonParamState& extras() const noexcept override { return extras_; }
    void pullExtras() override;                 // extras_ read again from the host
    void set(int index, float plain) override;  // a parameter changed by the Settings window, as one gesture
    using SettingsOwner::set;  // set(Global, value)
    float pv(plugin::Global g) const noexcept override { return values_[size_t(plugin::paramIndex(g))]; }
    int iv(plugin::Global g) const noexcept override { return plugin::intValue(values_, g); }
    bool mode3() const noexcept override { return !ymengine::studioMode(plugin::voiceMode(values_)); }
    bool ste() const noexcept override { return plugin::steMachine(values_); }
    bool player() const noexcept override { return true; }
    // The Compact button: the desktop as small as the main window, or the full one of Settings > Desktop columns/rows.
    bool compactPlayer() const override;
    void setComputer(int machine) override;  // the Computer parameter: 0 ST, 1 STE
    void steTuneLoaded() override { setComputer(1); }  // a DMA tune loaded: Computer on STE
    void replayModule() override { tunes_.replayModule(); }
    // A change that may make the samples exceed the Atari's memory: asks first when it does, then apply().
    void confirmMemory(const std::function<void(plugin::NonParamState&)>& change,
                       std::function<void()> apply) override;
    void customClock() override {}      // no Chip clock row
    void customVbl() override {}        // no VBL frequency row
    void customFrames() override {}     // nor Frames played
    void customMidiLines() override {}  // no MIDI monitor
    int midiLines() const override { return 500; }
    std::string clockState() const override { return {}; }
    void refresh() override;  // every part of the window from values_ and extras_ (after a setting changed)
    void syncWindowButtons() override {}  // no window buttons
    const Languages& languages() const noexcept override { return langs_; }
    const std::string& uiLanguage() const noexcept override { return langs_.ui(); }
    const std::string& tipLanguage() const noexcept override { return langs_.tip(); }
    void setUiLanguage(std::string_view id) override;  // menus and windows translated again, then laid out
    void setTipLanguage(std::string_view id) override { langs_.setTip(host_, id); }
    void scanTipLanguages() override { langs_.scan(host_); }
    void applyTipLanguage() override { langs_.applyTip(); }
    void openLanguagesFolder() override;  // Settings > Languages folder, through the host

private:
    void build();             // the constructor: the desktop, the main window and its children
    void buildMenus();        // the menu bar, built again when the language changes
    void relayoutLanguage();  // after a change of language: menus rebuilt, the windows laid out again
    void confirmQuit();       // the Quit box (Quit asked, close box); quits through Host::quit
    // The desktop's icons, A, B and the trash, as on the instrument's desktop (Indus, 06/11/2026 03:00): shown on the
    // full desktop only, on its grid of cells, where they were dragged (preference "deskIconPlaces").
    void buildDeskIcons();
    void placeDeskIcons();
    std::array<gemui::Point, 3> deskHomes() const;  // where the icons sit before any drag
    void refreshScope(const plugin::EngineStatus& t);  // the oscilloscope (and spectrum) from a new engine status
    bool scopeShown() const;                           // Settings: the oscilloscope shown under the view
    bool regsShown() const override;                   // Settings: the register monitor shown
    std::vector<gemui::FloatWindow*> floatWindows() noexcept { return {&settings_, &audio_, &help_}; }

    int deskW_ = kDeskW, deskH_ = 480;
    // The main window moved by its title bar on the full desktop (Indus, 06/11/2026 08:03), as the instrument's:
    // grab_, where the bar was taken in the window; off_, the window's offset from its centred place.
    gemui::Point grab_{}, off_{};
    gemui::Point from_{}, want_{};  // place at the grab, place under the pointer
    void moveMainTo(int x, int y);
    gemui::Desktop desk_{kDeskW, 480};
    Languages langs_;
    plugin::ParamValues values_{};
    plugin::NonParamState extras_;
    uint64_t extrasVersion_ = ~uint64_t(0);  // version of extras_ last read (~0: none yet)
    bool first_ = true;                      // the first tick refreshes everything
    double lastRegs_ = -1e9;                 // register monitor: every 120 ms
    bool seqPlaying_ = false;                // the sequencer plays, as the last status said (InfoMusic)
    double nowMs_ = 0;                       // time of the current tick
    bool quitAsked_ = false;                 // the Quit box is open
    std::weak_ptr<InfoDemo> demo_;           // the demo of the Information box, while the box is open
    std::shared_ptr<InfoMusic> music_;  // its music, the demo songs in turn

    gemui::MenuBar menu_;
    std::array<gemui::DeskIcon, 3> deskIcons_;  // under the main window
    // The tunes and playlists dropped on the full desktop, outside the main window, under the windows.
    DeskShortcuts shortcuts_{host_};
    bool onFreeDesk(gemui::Point at) const;  // no window, no icon but a shortcut, no menu there
    gemui::WindowFrame frame_;
    gemui::TitleBar title_;
    Scope scope_;
    RegisterMonitor regs_;
    BackgroundJob job_;  // exports and conversions (worker thread)
    PlayerView view_{*this};
    SettingsWindow settings_{*this};
    AudioSettingsWindow audio_{*this, false};  // no MIDI rows: the Player has no MIDI input
    HelpWindow help_{HelpWindow::playerTabs()};
    TunePlayback tunes_{*this,
                        {[this] { view_.poll(); },
                         [this](BackgroundJob::Work w, std::function<void()> d) {
                             return startJob(std::move(w), std::move(d));
                         },
                         [this] { return job_.running(); }}};
};

}  // namespace stym::pluginui
