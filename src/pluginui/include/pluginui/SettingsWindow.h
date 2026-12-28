// STYM2149 — pluginui: Settings window, the settings of the sound engine, of MIDI and of the interface (Indus,
// 25/10/2026 19:33)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A STYM2149 addition (the prototype has none), opened by Options > Settings. It gathers what the Options menu held in
// submenus: Sound engine (Computer, Chip clock, Output chain, Resampling, STE bass and treble, Soft clip, Timer,
// Quantize to VBL), with the Tuning of A4 after the clock and the RAM of the Atari after Computer (from the
// Digidrums and DMA windows, Indus, 30/10/2026 02:49), its MIDI entries (MIDI routing, Velocity, Bend
// range, Wheel depth), with the MIDI expression (the targets of the bend, the wheel and the aftertouch, MPE, its
// bend range and the target of its CC74), and Pixels, Renderer, Note names, Keyboard layout, the Interface language
// (Indus, 28/10/2026 03:06) and Tooltips (On / Off, Tooltip language and the Languages folder). The Clock of the
// SYSTEM frame, Internal or MIDI ext, opens the MIDI frame, with the state of the MIDI clock under it while it follows
// one (Indus, 29/10/2026 19:46). Three frames side by side: SOUND ENGINE, MIDI and INTERFACE. Each setting is a
// label and a menu button that shows its value; the menu lists the values with the current one checked, and greys out
// those that do not apply, as the submenus did. Tuning A4 is a value typed in Hz. Under the
// frames, Cancel, the default button with its bold border, and OK (Indus, 25/10/2026 21:50): a setting applies
// as soon as it is picked, so that it is heard; OK keeps the changes and closes the window, Cancel puts back the
// settings changed in the window since it opened, then closes it, as the close box and Escape do. When a setting then
// differs from its value at the opening, Cancel first asks in a GEM box whether the changes may be lost (Indus,
// 26/10/2026 03:51). The VBL frequency left the Options menu for SOUND ENGINE, before Quantize to VBL (Indus,
// 26/10/2026 04:03).
// Since the rows are no longer three frames side by side but tabs of two frames each (Atari, Engine, MIDI,
// Interface; in the Player view Atari, Player, Interface): see tabs() and showTab below.
#pragma once
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "plugincore/TargetFormat.h"
#include "pluginui/Languages.h"
#include "pluginui/PlayerHost.h"
#include "pluginui/TunePlayback.h"

namespace stym::pluginui {

// What the Settings window asks of the window that owns it: the main window of the instrument (MainWindow) or the
// window of the STYM2149 Player (PlayerWindow, which shows the Player view's rows only, so that the others are never
// asked). Parameters and the non-automatable state read and set, the languages, the window buttons, the alerts.
class SettingsOwner : public PlayerHost {
public:
    using PlayerHost::PlayerHost;

    virtual const plugin::ParamValues& values() const noexcept = 0;
    virtual const plugin::NonParamState& extras() const noexcept = 0;
    virtual void pullExtras() = 0;  // reads the non-automatable state again at once (after a modification)
    virtual void set(int index, float plain) = 0;
    void set(plugin::Global g, float plain) { set(plugin::paramIndex(g), plain); }
    virtual float pv(plugin::Global g) const noexcept = 0;
    virtual int iv(plugin::Global g) const noexcept = 0;
    virtual bool mode3() const noexcept = 0;
    virtual bool ste() const noexcept = 0;
    virtual bool player() const noexcept = 0;  // the Player view's rows only
    // The compact Player view, which has no desktop: its size greyed.
    virtual bool compactPlayer() const = 0;
    virtual void setComputer(int machine) = 0;  // 0 ST, 1 STE, of the machine chosen (machine())
    // The Player (view) holds a tune or a project with the STE's DMA sound: Computer's ST greyed out.
    bool steTune() const { return player() && host_.ymPlayer().steDma; }
    // The tracker the project is written for: what it cannot export is greyed out; None by default.
    virtual plugin::TargetFormat target() const noexcept { return plugin::TargetFormat::None; }
    // The MIDI input the Session's grid controller holds ("" none), and the grid following Audio/MIDI settings
    // (Indus, 10/12/2026 02:08): an input turned on there becomes the grid's port in place of the one it held
    // (given back to the instrument), the grid's own input turned off there releases the grid. The Player: no grid.
    virtual std::string gridMidiPort() const { return {}; }
    virtual void gridFollowInput(const std::string& /*name*/, bool /*on*/) {}
    // One machine per chip of Multi-PSG: their count (1 outside Multi-PSG), the one the machine rows of the
    // window set (that of the focused track's chip, until another is chosen), and the choice.
    virtual int machines() const { return 1; }
    virtual int machine() const { return 0; }
    virtual void setMachine(int) {}
    // The Computer of a machine set (the notes cut, the memory asked as setComputer does).
    virtual void setMachineComputer(int chip, int ste) {
        if (chip == 0) setComputer(ste);
    }
    // The parameter of a setting of the machine chosen; the machine an STE.
    plugin::Global machineParam(plugin::MachineField f) const noexcept { return plugin::machineParam(machine(), f); }
    bool machineSte() const noexcept;
    // The Output chain the machine chosen plays (0 Raw, 1 ST, 2 STE): locked on its machine in the Authentic modes,
    // Raw or the machine's in 16 to 64 ch and the Player view.
    bool chainLocked() const noexcept { return !player() && mode3(); }
    int chainPlayed() const noexcept;
    virtual void replayModule() = 0;             // a module held plays again on the machine and table now set
    ymengine::YmTable stTable() const { return pluginui::stTable(host_); }
    // A change of the state that holds samples, asked first when some would go past the memory of the Atari.
    virtual void confirmMemory(const std::function<void(plugin::NonParamState&)>& change,
                               std::function<void()> apply) = 0;
    virtual void customClock() = 0;
    virtual void customVbl() = 0;
    virtual void customFrames() = 0;  // Settings > Frames played > n of m
    virtual void customMidiLines() = 0;
    virtual int midiLines() const = 0;
    // State of the MIDI clock with Clock MIDI ext: one of kClockStates, empty with Clock Internal.
    static constexpr std::array<const char*, 3> kClockStates = {"waiting for clock...", "STOP", "SYNC"};
    virtual std::string clockState() const = 0;
    virtual void refresh() = 0;            // the window shows everything again
    virtual void syncWindowButtons() = 0;  // the buttons of the windows lit as they are open
    virtual void settingsClosed() {}  // the window closed, by OK or Cancel (a brand without its model forgotten)
    // Languages.
    virtual const Languages& languages() const noexcept = 0;
    virtual const std::string& uiLanguage() const noexcept = 0;
    virtual const std::string& tipLanguage() const noexcept = 0;
    virtual void setUiLanguage(std::string_view id) = 0;
    virtual void setTipLanguage(std::string_view id) = 0;
    virtual void scanTipLanguages() = 0;
    virtual void applyTipLanguage() = 0;
    virtual void openLanguagesFolder() = 0;
    // The Controllers tab (Indus, 12/12/2026 20:46-21:01), by the id of its row ("setCtrlPort"...): the entries
    // of its menu and the checked one, the text its button shows ("" the checked entry's), whether it applies, its value
    // as Cancel notes it and puts it back. The main window has controllers; the Player none.
    virtual std::vector<gemui::MenuItem> controllerItems(std::string_view /*id*/, int& checked) {
        checked = -1;
        return {};
    }
    virtual std::string controllerValue(std::string_view /*id*/) const { return {}; }
    // The main window's width (0 unknown): Settings no wider for its controllers' names.
    virtual double mainWindowWidth() const { return 0; }
    virtual bool controllerEnabled(std::string_view /*id*/) const { return true; }
    virtual std::string controllerSaved(std::string_view /*id*/) const { return {}; }
    virtual void controllerRestore(std::string_view /*id*/, const std::string& /*value*/) {}
    // A row of one controller among several: put back after the ports' roles (review).
    virtual bool controllerRowOfOne(std::string_view /*id*/) const { return false; }
    // Around a refresh: the rows of the controller shown read in one go (review, O1).
    virtual void controllerReadAll(bool /*begin*/) {}
    // The PORTS frame of the tab (Indus, 12/12/2026 21:27): how many MIDI ports it lists (8 at most) and the
    // name of the one a row ("setPort1"...) shows.
    virtual int controllerPorts() const { return 0; }
    virtual std::string controllerLabel(std::string_view /*id*/) const { return {}; }

    // Chip clocks of the ZX Spectrum and the Amstrad CPC after the two Atari ones; Free timer, after
    // the MFP.
    static constexpr int kFirstAyClock = plugin::kFirstAyClock, kTimerFree = 1;
    // Custom chip clock in MHz with four decimals (fifth DAW test): "2.0000", to the nearest 100 Hz.
    static std::string clockMHz(uint32_t hz);
    // Frames played as typed: "0" for every frame, "13/16" for 13 of 16 VBL frames, "13/16/3" where the
    // count of the frames does not start at m - 1 (framesStart()). framesFromText reads it back, any separator
    // between the numbers: n of m from 1 of 2 to 63 of 64, reduced where no start is typed; n at or above m, or 0:
    // every frame; false, and nothing changed, for anything else.
    static std::string framesText(const ymengine::GlobalParams& g);
    static bool framesFromText(std::string_view text, ymengine::GlobalParams& g);
    // Values of a global parameter as menu entries (Settings window), from its description in the parameter table:
    // the choices of a Choice, Off/On for a Bool, otherwise every `stride` steps from min to max with the unit;
    // picking one sets the parameter. `checked` gets the entry of the current value, -1 if none.
    std::vector<gemui::MenuItem> paramItems(plugin::Global g, int stride, int& checked);

protected:
    ~SettingsOwner() = default;
};

// Owned by its SettingsOwner, used on the message thread. The host parameters are set through SettingsOwner::set,
// Quantize to VBL through the non-automatable state, the others are preferences of the editor (Host::setPreference).
class SettingsWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 160, kY = 70;  // top-left corner before the user moves the window (logical pixels)
    static std::vector<std::string> presetKeys();  // the preferences a Preset carries

    explicit SettingsWindow(SettingsOwner& main);

    // Opens the window in front of the others; opened, it starts noting the settings it changes.
    void show();
    // OK: the changes kept, the window closed. Cancel (the close box and Escape too): the settings changed in the
    // window since it opened put back as they were, the window closed; a GEM box asks first when one of them differs
    // from its value at the opening.
    void ok();
    void cancel();
    // Another project in place: the settings noted belong to the old one, Cancel no longer puts them back (bug
    // review 26/11/2026, 48).
    void projectReplaced() noexcept { saved_ = {}; }
    void requestClose() override { cancel(); }
    // A setting changed in the window differs from its value at the opening.
    bool changed() const;
    // Enter with the window in front of the others, Tuning A4 not being typed: Cancel, the default button. True when
    // the key was used.
    bool dialogKey(const gemui::KeyEvent& e);
    // Shows the values again (called by SettingsOwner::refresh, and after a preference is picked).
    void refresh();
    // The state of the MIDI clock under Clock (SettingsOwner::clockState): "waiting for clock...", SYNC or STOP with
    // MIDI ext, nothing with Internal. Called when the engine status changes it.
    void refreshClock();

    // Ids of the settings with a menu button, in the order of the rows (Row): "setComputer", "setRam",
    // "setClock", "setChain", "setResampling", "setBass", "setTreble", "setGlide", "setSoftClip", "setYmMixing",
    // "setTimer", "setVbl", "setQuantize", "setInsSlots", "setDigiSlots", "setDmaSlots",
    // "setMidiClock", "setRouting", "setVelocity", "setVelocityCurve", "setBendTarget", "setBend",
    // "setWheelTarget", "setWheel", "setAftertouch", "setAftertouchCurve", "setMpe", "setMpeBend", "setMpeSlide",
    // "setDrumPads", "setPixels", "setRenderer", "setNoteNames", "setTrackerLines", "setTrackerFont", "setTrackerVu",
    // "setTrackerOrder", "setTrackerAuto", "setLayout", "setMidiLines", "setInfoDemo", "setReduction",
    // "setDesktop", "setLook", "setDeskColumns", "setDeskRows", "setUiLanguage", "setTips", "setLanguage" (the tooltip
    // language). Not "setA4" (a typed field), nor "setDuration", "setDefaultLength", "setStTable",
    // "setSpeaker" and "setVblReplay", which the Player view alone shows, nor "setMachine" (Multi-PSG).
    // "setNoteTable", after "setA4" in the rows: Imported or Equal, greyed without a table of notes.
    // "setFramesPlayed", after "setVbl": All frames, or n of m typed in a prompt box; greyed outside the Ticks
    // timing.
    // In the Player view (Indus, 05/11/2026 02:29) the window shows only what the player uses: in SOUND ENGINE
    // Computer (04:52, ST or STE, which greys STE bass and treble out and draws the oscilloscope in mono or
    // stereo), Output chain, Resampling, STE bass and treble and Soft clip (the YM Player plays with them); a PLAYER
    // frame under it with Duration, the lengths of the playlist as m:ss or ss (02:32), and ST table, the volume
    // table through which the YM plays a module on the ST (12:51-12:56; greyed on the STE); in INTERFACE Pixels,
    // Renderer, Information demo, Desktop, Interface language, Tooltips and Tooltip language (Note names left out,
    // 05:14). No MIDI frame.
    static std::vector<std::string_view> menuIds();
    // The ids the window shows now (menuIds, or those of the Player view with "setDuration" and "setStTable").
    std::vector<std::string_view> shownIds() const;
    // Label of a setting by its id ("Chip clock"); "setA4" is the Tuning A4 field.
    static std::string_view labelOf(std::string_view id) noexcept;
    // Rectangle of a control (captures, tests): "settingsWin", the ids above, "setA4", "setFolder", "setClockState"
    // (the state of the MIDI clock, while shown), the tab buttons "setTab0" to "setTab5" and the frames of the tab
    // shown "setFrame0" to "setFrame7" (the named frames "setEngine", "setMidi", "setInterface" and
    // "setPlayer" went with the tabs), and the buttons "setCancel" and "setOk". Nothing for a row the tab does not
    // show.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Menu button of a setting (tests): its click opens the menu of the values, under it; also "setFolder",
    // "setCancel" and "setOk".
    const gemui::Button* button(std::string_view id) const noexcept;
    const gemui::ValueField& tuningField() const noexcept { return a4v_; }
    std::string clockState() const { return clockState_.visible() ? clockState_.text() : std::string(); }
    // Label shown in front of a setting ("Tuning La4" with the Latin note names); empty for an unknown id.
    const std::string& shownLabel(std::string_view id) const noexcept;
    // The entries of a setting's menu and the checked one (-1: none), as its button opens them.
    std::vector<gemui::MenuItem> items(std::string_view id, int& checked);

    // Tuning A4 typed in Hz: a number, a comma read as a point, rounded to 0.01 Hz and brought back to 350 to 480 Hz;
    // nullopt when nothing usable is typed.
    static std::optional<double> parseA4(const std::string& text);

    // Tabs (Indus, 13/11/2026 23:45; option B, 14/11/2026 00:01): Atari, Engine, MIDI and Interface, two
    // frames each; in the Player view Atari, Player and Interface. The tab shown (kept by view as a preference), the
    // number of tabs, the tab of a setting's id (-1: none).
    void showTab(int tab);
    int tab() const noexcept { return tab_; }
    int tabCount() const;
    int tabOf(std::string_view id) const;

private:
    // Every setting of the window, one label and one menu button each (kA4: a typed field), in the order of kSpecs
    // (SettingsWindow.cpp); the comments name the group a row belonged to before the tabs.
    enum Row : int {
        kComputer, kRam, kClock, kA4, kChain, kResampling, kBass, kTreble, kGlide, kSoftClip, kYmMixing, kTimer, kVbl,  // ENGINE
        kQuantize, kInsSlots, kDigiSlots, kDmaSlots,
        kMidiClock, kRouting, kVelocity, kVelocityCurve, kBendTarget, kBend, kWheelTarget, kWheel, kAftertouch,  // MIDI
        kAftertouchCurve, kMpe, kMpeBend, kMpeSlide, kDrumPads,
        kPixels, kRenderer, kNoteNames, kTrackerLines, kTrackerFont, kTrackerVu, kSessionVu, kSeqVu, kMixerVu, kMixerStrips,
        kTrackerLevel,
        kSessionLevel, kSeqLevel, kTrackerOrder, kTrackerAuto, kSeqOrder, kTrackerSamples, kLayout, kMidiLines, kMidiMarks, kCountIn, kAutosave,
        kInfoDemo, kReduction,
        kLook,  // INTERFACE (Color mode)
        kDeskColumns, kDeskRows, kUiLanguage, kTips, kLanguage,
        kTrackerPlayLine,  // TRACKER: the line played in monochrome
        kDuration, kDefaultLength, kLoudness, kPeakTarget, kStTable, kSpeaker, kVblReplay, kOnTop, kHistory,  // PLAYER (On top, History), the Player view only
                                                                    // ()
        kMachine,  // ENGINE in Multi-PSG: the machine that the rows of the machine set
        kNoteTable,  // MACHINE, under Tuning A4: the tune's table of notes played or not
        kFramesPlayed,  // REPLAY, under VBL frequency: every frame, or n of m VBL frames
        kStepVolume,  // REPLAY, under Frames played: VOL takes its steps off the volume, or scales it
        kDigiPriority,  // REPLAY, under Step volume: a Digidrum hit or the note of its channel first
        kCtrlPort, kCtrlBrand, kCtrlFile, kCtrlStatus, kCtrlScript, kCtrlRows, kCtrlCols, kCtrlNote, kCtrlScenes, kCtrlNav, kCtrlTest, kCtrlClosed,  // GRID
        kCtrlScale, kCtrlRepeat, kCtrlJoin,  // GRID: the keyboard's scale, note repeat, two grids joined (43, 47)
        kCtrlSession, kCtrlTracker,  // GRID: the pads of the Session and of the Tracker vertical or horizontal
        kCtrlDev, kCtrlFiles, kCtrlProject,  // DEVELOPER: shown on demand, with the file's status, script and checks
        kCtrlSurface, kCtrlSurfaceXt, kCtrlFeedback,  // MIXER (the extender)
        kLaunchKeys, kLaunchFrom, kKnobPage,  // KEYBOARD (the Controllers tab; the knobs' page)
        kPort0, kPortLast = kPort0 + 7,  // PORTS: each MIDI port and what it does
        kWin0, kWinLast = kWin0 + 5,     // WINDOWS: the controller of each window
        kKey0,     // KEYS: the letters of the Ctrl shortcuts, one per Shortcut
        kKeyLast = kKey0 + 14,
        kRows
    };

    // One frame of a tab: its legend ("MACHINE") and its rows (Row values) from the top.
    struct TabFrame {
        const char* legend;
        std::vector<int> rows;
        bool folder = false;  // the Languages folder button under its last row
    };
    // A tab: its button's label and its columns of frames, left to right.
    struct TabSpec {
        const char* label;
        std::vector<std::vector<TabFrame>> columns;
    };
    std::vector<TabSpec> tabs() const;  // those of plan_, none for the frames side by side

    void build();   // creates the labels, buttons, the A4 field and the tab pool
    void wire();    // each button opens its row's menu (notedItems); A4, the folder, Cancel and OK
    // Lays out every tab (the window takes the size of the largest), then the tab shown, then Cancel and OK.
    void layout();
    std::vector<int> engineRows() const, uiRows() const;  // those of the view
    // The rows of the Keys tab: their preference ("key." and the Shortcut's id) and its letter by default.
    static bool keyRow(int row) noexcept { return row >= kKey0 && row <= kKeyLast; }
    static bool ctrlRow(int row) noexcept { return row >= kCtrlPort && row <= kWinLast; }
    static std::string keyPref(int row);
    static const std::array<std::pair<int, const char*>, 37>& prefRows();
    static std::string keyDefault(int row);
    void customHistory();  // History size > Custom...: the number typed in a prompt box
    static int rowOf(std::string_view id) noexcept;       // Row of a setting's id, -1 for an unknown id
    // The values of a row as menu entries, the current one `checked`, those that do not apply greyed with the reason.
    std::vector<gemui::MenuItem> rowItems(int row, int& checked);
    std::string valueText(int row);  // the text its button shows: the checked entry's label
    // The widest text the button of a row can show, so that the buttons keep their width (the language names are
    // read again at each refresh).
    double buttonWidth(int row);
    void preferenceSet();  // after a preference is picked: the main window and this one shown again
    // The entries of a row's menu, each pick noting first the value the row had.
    std::vector<gemui::MenuItem> notedItems(int row, int& checked);
    static bool onOffRow(const std::vector<gemui::MenuItem>& list) noexcept;
    // Value of a row before the window first changed it since it opened: its host parameters (index and
    // plain value), or the text of its preference (the languages included) or of the RAM, or Quantize to VBL /
    // Tooltips.
    struct Saved {
        std::vector<std::pair<int, float>> params;
        std::string text;
        bool flag = false;
    };
    void remember(int row);  // notes a row's value before its first change since the opening (saved_)
    void putBack();  // the rows noted, as they were
    bool differs(int row) const;  // a row noted no longer has its value at the opening

    SettingsOwner& m_;
    // The frames and tab buttons of a tab plan, a pool drawn under the rows.
    static constexpr int kTabFrames = 8, kTabs = 6;
    std::array<gemui::GroupBox, kTabFrames> tabFs_;
    std::array<gemui::Button, kTabs> tabBtns_;
    int tab_ = 0;
    std::array<gemui::Label, kRows> labs_;  // one label and one button per Row, shown by the tab plan
    std::array<gemui::Button, kRows> btns_;  // kA4 has the field a4v_ instead; its button stays out of the window
    gemui::ValueField a4v_;
    gemui::Label clockState_;  // under Clock with MIDI ext
    gemui::Button folder_{"Languages folder..."};
    gemui::Button cancel_{"Cancel", gemui::Button::Style::Default}, ok_{"OK"};
    std::array<std::optional<Saved>, kRows> saved_;  // per row, its value at the opening, once the window changed it
    bool keep_ = false;  // set by OK: the close that follows keeps the changes
};

}  // namespace stym::pluginui
