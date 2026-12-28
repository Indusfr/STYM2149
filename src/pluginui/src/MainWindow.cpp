// STYM2149 — pluginui: GEM main window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype functions quoted in comments (refreshUI, syncTabs, focusCh, setEffect, setMode3,
// refreshAdsrScale, refreshAdsrEnable, buildPads, press / release, chanMenu, chipIssues, menus of the GEM bar). The
// functions that come with later versions keep their buttons and menu entries in place, which explains them.
//
// Map of the file (the File menu, its dialogues and its exports are in FileMenu.cpp):
// - Widgets. MainWindow is the root widget of the gemui::Desktop desk_, which covers the whole editor (kWidth ×
//   kHeight logical pixels). Its children, from back to front: the desktop icons, the menu bar, the main window
//   (frame_: title bar, track tabs, the SOURCE, ENVELOPE, PITCH, ADSR, GENERATOR, ADSR ENVELOPE, INSTRUMENT and SYSTEM
//   frames, window buttons, oscilloscope, register monitor, keyboard or pads), then the floating windows and the MIDI
//   learn banner. The floating windows are members built with a reference to this window; as friends, they read its copies
//   of the state and call its private functions. Only the oscilloscopes of the tracks are created on demand (scopes_).
// - Data flow. The host (Host.h) holds the truth. tick(), called by the host on the message thread (30 times a second
//   in the plugin), copies the parameter values into values_ and, when its version changes, the non-automatable state
//   into extras_, then calls refresh() if anything changed. A control writes a parameter through set() (one host
//   gesture), which updates values_ at once, or the state through Host::editExtras, after which pullExtras() reads it
//   back when the screen must follow without waiting for the next tick.
// - refresh() pushes values_ and extras_ into every control of the main window (texts, values, greyed controls and
//   their tooltips), then calls layout() and the refresh() of each floating window. layoutHome() places the rows of the
//   frames like the prototype's CSS (placeRow below); layout() runs it at the home place of the window and carries the
//   result to where the user dragged it.
// - Menus. buildMenus() installs a callback that builds the entries of a menu title each time it opens, so that greyed
//   entries and check marks follow the current state; the pop-up menus of the controls are built on click (popup()).
// - Keyboard. The desktop passes to keyDown() the keys that no dialogue box or focused widget takes: shortcuts in the
//   order of the prototype's keydown handler, then the keys that play, handed to the Computer Keyboard window (which
//   also receives every key release, keyUp()).
// - Undo. The history lives in the EditorSession (Session.h). This file builds and applies the steps that are neither
//   a pattern nor the Song (undoEntryLike, applyUndoEntry: track, mixer, kit, samples, imports); armCur and pushCur
//   make one step per gesture on the focused track. The session also keeps the places of the windows while the editor
//   is closed (saveWindows, restoreWindows).
#include "pluginui/MainWindow.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <random>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "plugincore/FactoryPatches.h"
#include "plugincore/Freeze.h"
#include "plugincore/Json.h"
#include "plugincore/Mapping.h"
#include "plugincore/TargetFormat.h"
#include "plugincore/XmImport.h"
#include "pluginui/AppIcon.h"
#include "pluginui/BuzzerPresets.h"
#include "pluginui/IconData.h"
#include "pluginui/InfoDemo.h"
#include "pluginui/InfoMusic.h"
#include "pluginui/Widgets.h"
#include "ymengine/Pitch.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Box;
using gemui::Button;
using gemui::Label;
using gemui::MenuItem;
using gemui::Rect;
using plugin::Global;
using plugin::paramIndex;
using plugin::Track;
using ymengine::Generator;
namespace colors = gemui::colors;

namespace {

// A value made on the heap: a NonParamState (over 200 KB) returned by the host must not be a temporary on the stack,
// whose frames pile up in the inlined callers past the 1 MB of the main thread on Windows.
template <class F>
auto onHeap(F&& make) {
    using T = std::decay_t<decltype(make())>;
    return std::unique_ptr<T>(new T(make()));
}

// Forms of the SID wave, in the order of ymengine::SidForm (24/10/2026), and in that of its menu: Bounce after
// Sine.
constexpr std::array<const char*, ymengine::kSidForms> kSidFormNames = {"Base", "Square", "Sine", "Custom", "Bounce"};
constexpr std::array<ymengine::SidForm, ymengine::kSidForms> kSidFormMenu = {
    ymengine::SidForm::Base, ymengine::SidForm::Square, ymengine::SidForm::Sine, ymengine::SidForm::Bounce,
    ymengine::SidForm::Custom};

// Prototype names; the Source menu adds the envelope (fifth DAW test, item 48): entry = tone + 2 × noise − 1
// + 3 × envelope, Env alone being entry 3.
constexpr std::array<const char*, 7> kSrcNames = {"Tone",    "Noise",    "Tone+Noise",    "Env",
                                                  "Tone+Env", "Noise+Env", "Tone+Noise+Env"};
// The following name tables are indexed by the value of their parameter: Track::VolMode, Global::VoiceMode
// (ymengine::VoiceMode), Track::AdsrMode and Track::Generator
// (ymengine::Generator).
constexpr std::array<const char*, 2> kVmNames = {"Vol 4-bit", "Envelope"};
// The tip of a Sync Buzzer step in R13, after "Sync Buzzer step n": what the hidden title over the steps told (bug review).
constexpr const char* kStepShapeTip = ": envelope shape (R13) written at each restart. Trk: the track's shape. Hld: no "
                                      "restart, the envelope runs on. Right click: the track's shape";
constexpr double kTbSliderCents = 100;  // the Timer B Detune slider, +-100 cents (typed: an octave)
// Name of a Computer value: ST, STE, then 2 STE to 5 STE in Multi-PSG.
// Name of a Voice Mode value (plugin::voiceModeName).
std::string modeName(int value) {
    return plugin::voiceModeName(ymengine::VoiceMode(std::clamp(value, 0, ymengine::kVoiceModeCount - 1)));
}
// Order of the Voices menu: 3ch, 2x3ch, 16 ch, 32 ch (Indus, 30/10/2026 02:21), then 48 ch and 64 ch;
// Multi-PSG 3 to 16 after 2x3ch.
const std::vector<int>& modeOrder() {
    static const std::vector<int> order = [] {
        std::vector<int> o;
        for (int n = 1; n <= ymengine::kMaxChips; ++n) o.push_back(int(ymengine::authenticMode(n)));
        for (const int v : {0, 3, 4, 5}) o.push_back(v);
        return o;
    }();
    return order;
}
constexpr std::array<const char*, 2> kAdsrModes = {"Smooth", "Chip"};
constexpr std::array<const char*, 7> kFxNames = {"Chip Voice", "SID Voice", "Digidrum", "Sync Buzzer",
                                                "Chipdrum",   "DMA",       "FM Voice"};
// Melodic (FM Voice after Sync Buzzer), drums, then the STE DMA.
constexpr std::array<int, 7> kFxOrder = {0, 1, 3, 6, 4, 2, 5};
constexpr size_t kFxDrumsAt = 4, kFxDmaAt = 6;  // separators of the menu
// Per generator code; DMA took ^D from the demo pattern (eighth DAW test, item 100); FM Voice Shift+^F (Indus,
// 01/11/2026 12:51); ^F alone opened the Effects window, gone into the FX windows.
constexpr std::array<char, 7> kFxKeys = {'V', 'S', 'I', 'U', 'C', 'D', 'F'};
// Register monitor: generator of the track (the prototype said NOISE DRUM for the Chipdrum).
// Chip Voice named like the others (ninth DAW test, item 105): the prototype showed "-".
constexpr std::array<const char*, 7> kFxShort = {"CHIP VOICE", "SID VOICE", "DIGIDRUM", "SYNC BUZZER",
                                                 "CHIPDRUM",   "DMA",       "FM VOICE"};
constexpr std::array<const char*, 8> kDrumFull = {"Kick",     "Snare",      "Clap",  "Hat",
                                                  "Open Hat", "Closed Hat", "Tom 1", "Tom 2"};  // Chipdrum kit slots
// Names of the tracks in 3-channel mode: per chip, its three YM voices then its Digidrum track (1: Authentic 3ch,
// 2: Multi-PSG 2, chip 1 on tracks 1 to 4 and chip 2 on tracks 5 to 8).
// Launch: by default the MIDI keys C2 to G2 pick the patterns 1 to 8, G#2 to B2 the banks A to D.
constexpr int kLaunchFirst = plugin::kDrumPadFirstNote, kLaunchKeys = ymseq::kBankSize + ymseq::kBankGroup;
// Launch target of a control learnt by MIDI learn: the Patterns buttons 1 to 8 are 0 to 7, the Banks buttons A to D
// 8 to 11; -1 for any other control.
int launchTarget(std::string_view id) {
    if (id.size() == 7 && id.substr(0, 6) == "seqPat" && id[6] >= '1' && id[6] <= '8') return id[6] - '1';
    if (id.size() == 8 && id.substr(0, 7) == "seqBank" && id[7] >= 'A' && id[7] <= 'D')
        return ymseq::kBankSize + id[7] - 'A';
    return -1;
}
constexpr std::array<const char*, 12> kNotesEn = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
constexpr std::array<const char*, 12> kNotesLat = {"Do",  "Do#", "Re",   "Re#", "Mi",  "Fa",
                                                   "Fa#", "Sol", "Sol#", "La",  "La#", "Si"};

// Line of the MIDI monitor for a message received from the host: channel 1 to 16, kind and values as they
// came (CC number, program 0 to 127), the note in the chosen naming (C4 = 60), the pitch bend from the centre. A SysEx
// takes two lines: its length, then its first data bytes in hexadecimal, ".." when more follow.
std::string midiLine(const plugin::MonitorMessage& m, bool latin) {
    const int st = m[0] & 0xF0, d1 = m[1] & 0x7F, d2 = m[2] & 0x7F;
    char b[40];
    if (m[0] == 0xF0) {
        const int length = plugin::sysExLength(m), data = std::max(0, length - 2);
        std::string s = "SysEx " + std::to_string(length) + " bytes";
        if (data > 0) {
            s += "\n ";
            for (int i = 0; i < std::min(data, plugin::kSysExShown); ++i) {
                std::snprintf(b, sizeof b, " %02X", unsigned(m[size_t(1 + i)]));
                s += b;
            }
            if (data > plugin::kSysExShown) s += "..";
        }
        return s;
    }
    if (m[0] >= 0xF0) {
        switch (m[0]) {
        case 0xF1: return "MTC quarter frame";
        case 0xF2: return "Song position " + std::to_string(d1 | d2 << 7);
        case 0xF3: return "Song select " + std::to_string(d1);
        case 0xF6: return "Tune request";
        case 0xFA: return "Start";
        case 0xFB: return "Continue";
        case 0xFC: return "Stop";
        case 0xFF: return "Reset";
        default: std::snprintf(b, sizeof b, "System %02X", unsigned(m[0])); return b;
        }
    }
    const auto& names = latin ? kNotesLat : kNotesEn;
    const std::string note = std::string(names[size_t(d1 % 12)]) + std::to_string(d1 / 12 - 1);
    std::snprintf(b, sizeof b, "Ch%-2d ", (m[0] & 15) + 1);
    std::string s = b;
    switch (st) {
    case 0x80: return s + "Note off " + note + " " + std::to_string(d2);
    case 0x90: return s + (d2 ? "Note on " : "Note off ") + note + " " + std::to_string(d2);
    case 0xA0: return s + "Poly AT " + note + " " + std::to_string(d2);
    case 0xB0: return s + "CC " + std::to_string(d1) + " " + std::to_string(d2);
    case 0xC0: return s + "Program " + std::to_string(d1);
    case 0xD0: return s + "Pressure " + std::to_string(d1);
    default: std::snprintf(b, sizeof b, "Pitch bend %+d", (d1 | d2 << 7) - 8192); return s + b;
    }
}

// Parameters of a channel undo step (chanUndoEntry: patch, level, gate; neither the activation nor the mixer) and of a
// mixer undo step (mixUndoEntry: level, pan, mute, solo and send of each track, its right side and Mono).
bool chanField(Track f) noexcept { return f != Track::On && !plugin::mixerOnly(f); }
constexpr std::array<Track, 11> kMixFields = {Track::Level,  Track::Pan,   Track::Mute,  Track::Solo, Track::Send,
                                              Track::LevelR, Track::MuteR, Track::SoloR, Track::Link, Track::Mono,
                                              Track::SendPre};

constexpr int kPlayLo = 23, kPlayHi = 120;  // PLAY_LO, MAP_HI: B0 to C9
constexpr int kPolyMax = ymseq::kPolyMax;  // voices of a polyphonic track (named in the Voicing tooltip)
constexpr double kRowW = 204.5;             // usable width of a frame (228.5 - 2 × 12)
constexpr int kHelpLine = 32;               // help line of the prototype under the buttons, and its margin
constexpr double kPitchRows = MainWindow::kPitchGrowth;  // the PITCH frame's Glide, Sweep and Time rows
// Bottom of the four columns of frames.
constexpr double kColumnBottom = 122 + 400 + kPitchRows;
// The INSTRUMENT frame at the bottom of the GENERATOR column (Indus, 05/11/2026 20:21): GENERATOR shorter by
// it and its 10 px gap.
constexpr double kInsRoom = MainWindow::kInstrumentFrame + 10;
// The second column (Indus, 05/11/2026 20:23): ADSR ENVELOPE half as tall again as it was with INSTRUMENT
// under it, its bottom that of the column; ENVELOPE and ADSR take the rest, their rows kRowSpread px further
// apart and their bottom margin as much larger (ADSR's what is left).
constexpr double kCurveH = 1.5 * (102 + kPitchRows - kInsRoom);
constexpr double kCurveY = kColumnBottom - kCurveH;
constexpr double kRowSpread = 7;
constexpr double kEnvH = 118 + 3 * kRowSpread;
constexpr double kAdsrY = 122 + kEnvH + 10, kAdsrH = kCurveY - 10 - kAdsrY;
static_assert(kAdsrH >= 160 + 4 * kRowSpread);
// X coordinates: from the left edge of the main window (kWx + 18 = inner edge of its frames).
// Y coordinates: from the top of the desktop, the window being at its home place (kWinY); layout() carries both to
// where the window was dragged.
constexpr int kWx = MainWindow::kWinX;

// Frequency typed in MHz: digits with one decimal point or comma, four decimals kept (the fifth rounds); other
// characters are ignored. Nothing typed: nullopt. Hz, not clamped.
std::optional<long long> parseMHz(const std::string& text) {
    long long whole = 0, frac = 0;
    int decimals = 0, roundUp = 0;
    bool any = false, point = false;
    for (const char c : text) {
        if (c == '.' || c == ',') {
            point = true;
            continue;
        }
        if (c < '0' || c > '9') continue;
        any = true;
        // The whole part saturates at 1000 MHz, far above any clock, so that a long string of digits cannot overflow.
        if (!point) whole = std::min<long long>(whole * 10 + (c - '0'), 1000);
        else if (decimals < 4) {
            frac = frac * 10 + (c - '0');
            ++decimals;
        } else if (decimals++ == 4)
            roundUp = c >= '5';
    }
    if (!any) return std::nullopt;
    for (; decimals < 4; ++decimals) frac *= 10;
    // In 100 Hz units (1 MHz = 10 000 of them), then in Hz.
    return (whole * 10000 + frac + roundUp) * 100;
}

std::string fmt(const char* f, double v) { return gemui::formatDecimal(f, v); }
// A multiple of the FM wave: 0.5, 1, 1.5, 2...
std::string fmMultiple(int index) {
    const double m = ymengine::kFmMultiples[size_t(std::clamp(index, 0, ymengine::kFmMultipleCount - 1))];
    return fmt(m == std::floor(m) ? "%.0f" : "%.1f", m);
}
// The scales of the FM wave, in the order of ymengine::FmScale.
constexpr std::array<const char*, ymengine::kFmScales> kFmScaleNames = {"Ratios", "Semitones"};
// The sub-oscillator: off, one or two octaves under the note.
// The octaves of the sub-oscillator, its menu after its check box: subOct 1 and 2.
constexpr std::array<const char*, ymengine::kSubOctMax> kSubNames = {"-1 oct", "-2 oct"};
constexpr const char* kMasterFxOffWhy =
    "Master FX: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";
constexpr const char* kSubWhy = "Sub osc: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";

// ` "name"` after a slot number, nothing for a sample without a name.
std::string quotedName(const std::string& name) { return name.empty() ? std::string() : " \"" + name + "\""; }

// Item of a flex row of the prototype (.row: gap 8 px, items centred vertically).
struct Item {
    gemui::Widget* w;
    double width;        // < 0: takes the remaining space (slider)
    double height = 16;
    double marginTop = 0;  // .hint: margin-top 6 px
    double gap = 8;        // gap before the item (0 in the value + unit groups)
};

// Places a row and returns its height. The items keep their width; the one of negative width (one per row: the
// slider) takes what the others and the gaps leave of `width`. Each item is centred vertically in the height of the
// tallest, below its top margin. Unlike flexRow (Layout.h), the row never wraps.
double placeRow(double x, double y, std::vector<Item> items, double width = kRowW) {
    double fixed = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].width >= 0) fixed += items[i].width;
        if (i) fixed += items[i].gap;
    }
    double h = 0;
    for (Item& it : items) {
        if (it.width < 0) it.width = std::max(0.0, width - fixed);
        h = std::max(h, it.height + it.marginTop);
    }
    double cx = x;
    for (size_t i = 0; i < items.size(); ++i) {
        Item& it = items[i];
        if (i) cx += it.gap;
        const double top = y + (h - it.height - it.marginTop) / 2 + it.marginTop;
        it.w->setBox({cx, top, it.width, it.height});
        cx += it.width;
    }
    return h;
}

// Items of the usual kinds, at their natural size; minWidth lines up the sliders of a column behind labels of
// different widths.
Item label(Label& l, double minWidth = 0) { return {&l, std::max(minWidth, l.naturalWidth()), double(l.px())}; }
Item hintItem(Label& l) { return {&l, l.naturalWidth(), 12, 6}; }
Item button(Button& b) { return {&b, b.naturalWidth(), double(b.naturalHeight())}; }
Item value(gemui::ValueField& v, double gap = 8) { return {&v, v.naturalWidth(), 16, 0, gap}; }
Item unit(Label& l) { return {&l, l.naturalWidth(), 16, 0, 0}; }
Item slider(gemui::Slider& s) { return {&s, -1, 16}; }

void hintStyle(Label& l) { l.setColor(colors::kHint); }
// .hint of a frame, next to a button: 6×6 font, the 8×8 one would overflow the frame ("audio gain").
void frameHintStyle(Label& l) {
    hintStyle(l);
    l.setFace(gemui::Face::kSmall);
}

// div.hint across the width of the frame: 12 px lines; returns the height.
double placeParagraph(Paragraph& p, double x, double y) {
    // The line count depends on the width of the box: set the width first, then the height.
    p.setBox({x, y, kRowW, 12});
    const double h = 12.0 * p.lineCount();
    p.setBox({x, y, kRowW, h});
    return h;
}

int roundInt(double v) { return int(std::floor(v + 0.5)); }  // halves upwards, like Math.round in JavaScript

}  // namespace

// ------------------------------------------------------------------------------------------- construction
// The constructor and destructor, build() (the widget tree and the fixed places), bindSlider and wireControls()
// (every control's callbacks).

// The widgets exist as members; the constructor adds them to the tree, places the fixed ones, connects them, then
// reads the host once (tick) before putting the floating windows back where the session left them.
MainWindow::MainWindow(Host& host) : SettingsOwner(host) {
    // The desktop's size from Settings > Desktop columns and rows.
    deskW_ = widthFor(preferredColumns(host_));
    deskH_ = heightFor(preferredRows(host_));
    desk_.resize(deskW_, deskH_);
    setBounds({0, 0, deskW_, deskH_});
    desk_.setRoot(this);
    desk_.onPress = [this](gemui::Widget* w) { pressed(w); };
    // The languages of the files, then the interface language, before the widgets measure their texts: the
    // chosen one, otherwise English, the base language of the interface.
    langs_.scan(host_);
    langs_.chooseUi(host_);
    keys_.load(host_);  // the letters of the shortcuts, before the menus and the Shortcuts window show them
    help_.setShortcutKeys(&keys_);
    help_.relayout();
    build();
    buildMenus();
    wireControls();
    desk_.setTooltips(host_.prefOn("tooltips", true));
    // Tooltip language: the chosen one, otherwise the system's if the menu has it (its file installed
    // or added), otherwise English.
    langs_.chooseTip(host_);
    desk_.translateTip = [this](const std::string& tip) { return langs_.translate(tip); };
    // MIDI learn: map from the preferences (read again at each opening: another instance may have changed it), handed
    // back to the host; presses taken in learn mode.
    midiMap_ = plugin::parseMidiMap(host_.preference("midiMap", "[]"));
    projMidiText_ = extras_.midiMap;
    projMidi_ = plugin::parseMidiMap(projMidiText_);
    rebuildMidi();
    controllers_ = plugin::factoryControllers();  // the user's read at the first tick
    // The feedback port of MIDI learn, opened again; its learned controls named in their tooltips.
    if (const std::string port = host_.preference("midiFeedbackPort", ""); !port.empty() && host_.openFeedbackPort(port))
        feedbackPort_ = port;
    desk_.tipSuffix = [this](const gemui::Widget& w) { return midiTip(w); };
    desk_.interceptPress = [this](gemui::Widget* w) { return learnPress(w); };
    tick(0);
    // Laid out at its home place on the default desktop: centred on a wider one, unless the session puts it
    // back where it was.
    if (centredX() != kWinX) moveMainTo(centredX(), kWinY);
    restoreWindows();
}

MainWindow::~MainWindow() {
    finishLengths();  // a file just saved gets its length
    // The controller script's on_exit first, while every window it may reach still exists: the members are destroyed
    // in reverse order, the Polymetry and Timer B windows before session_ (review 22/11/2026, R30). The lights off
    // before it, as when the port closes (non-regression 23/11/2026, N2).
    session_.shutController();
    // Closed normally: no recovery offered at the next start.
    if (autosaveStarted_) host_.setPreference(autosaveCleanKey(), "1");
    // Editor closed: the places of the windows go to the session, a grid note still previewed is released (its timer
    // dies with the desktop), and the desktop lets go of this widget and its callbacks before the members go.
    saveWindows();
    if (music_) music_->stop();  // the YM Player given back
    if (previewN_ >= 0) host_.screenMidi(0x80, uint8_t(previewN_), 0);
    orn_.listen(false);  // the Modulation window's Listen note
    desk_.closePopups();
    desk_.onPress = nullptr;
    desk_.interceptPress = nullptr;
    desk_.setRoot(nullptr);
}

void MainWindow::build() {
    // GEM desktop (ninth DAW test, items 101 and 102): its icons, then the menu bar across its top; the windows stay
    // below the bar (Desktop::workTop).
    monoDesk_ = monoDesktop();
    applyLook();
    buildDeskIcons();
    // The icons of the open projects, under the menu bar and the windows; shown with two or more.
    for (int i = 0; i < kMaxProjects; ++i) {
        gemui::DeskIcon& ic = projectIcons_[size_t(i)];
        add(ic);
        ic.setVisible(false);
        ic.setPicture(&icons::kProject.bitmap(), &icons::kProjectMask.bitmap());
        ic.setTip("Open project: click to show it (Projects menu)");
        ic.onClick = [this, i] { switchProject(i); };
        ic.canLand = [this, i](gemui::Point to) { return deskCellFree(to, &projectIcons_[size_t(i)]); };
        // Dragged like the floppy disks (Indus, 20/11/2026): a floppy disk or the trash under the pointer
        // shown in reverse video, the drop there saving or closing the project.
        ic.onDragOver = [this](gemui::Point pt) { markDropPlace(deskIconAt(pt)); };
        ic.onDragEnd = [this] { markDropPlace(-1); };
        ic.onDrop = [this, i](gemui::Point pt) { return dropProject(i, pt); };
    }
    // The shortcuts of the Player view's desktop, above the projects' icons and under the windows.
    shortcuts_.build(*this);
    shortcuts_.ownerCellFree = [this](gemui::Point at, bool window) {
        return deskCellFree(at, nullptr, false, window);
    };
    shortcuts_.ownerIconAt = [this](gemui::Point pt) { return deskIconAt(pt); };
    shortcuts_.markOwnerIcon = [this](int k) { markDropPlace(k); };
    shortcuts_.overPlaylist = [this](gemui::Point pt) {
        const std::optional<gemui::Rect> r = playerView_.rectOf("pvList");
        return player() && frame_.visible() && r && r->contains(pt);
    };
    shortcuts_.addToPlaylist = [this](const std::string& path) { dropFiles({path}); };  // as dropped on the window
    shortcuts_.playTune = [this](const std::string& path) { playPath(path, true); };
    shortcuts_.loadPlaylist = [this](const std::string& path) { playerView_.loadPlaylist(path); };
    add(menu_);
    // The bar's height in the current look (GEM's, 19 px); the windows keep their places (kWinY).
    menu_.setBounds({0, 0, deskW_, gemui::MenuBar::height()});
    desk_.setWorkTop(gemui::MenuBar::height());
    add(frame_);
    frame_.add(title_);
    title_.setBounds({kWx + 6, kWinY + 6, 968, gemui::TitleBar::kHeight});
    // The copy's number from 2 on, as the system's window: "STYM2149 (2)"; the view after it.
    const int copy = host_.copyNumber();
    // STYM2149 Synth: its own name, as its system window and its Information box.
    const std::string name = host_.synthApp() ? "STYM2149 Synth" : "STYM2149";
    baseTitle_ = copy > 1 ? name + " (" + std::to_string(copy) + ")" : name;
    syncTitle();
    menu_.addTitle("", &icons::kFuji.bitmap());
    menu_.addTitle("File");
    // Generators before Edit, Options before Windows (Indus, 15/11/2026 12:28-12:29).
    menu_.addTitle("Generators");  // the generators of the focused track (Indus, 05/11/2026 13:55)
    menu_.addTitle("Edit");
    menu_.addTitle("Options");     // before Windows (Indus, 15/11/2026 12:29)
    menu_.addTitle("Windows");  // the open windows, to switch between them
    // The open projects (Indus, 20/11/2026 03:21-03:22): between File and Generators, numbered 6 so that the
    // others keep theirs; in the standalone application only.
    menu_.addTitle("Projects");
    menu_.placeTitleAfter(kProjectsMenu, 1);
    targetIndicator_ = menu_.addIndicator("MYM: OK");  // shown with a target format
    menu_.setTitleShown(targetIndicator_, false);
    chipIndicator_ = menu_.addIndicator("CHIP: OK");
    midiIndicator_ = menu_.addIndicator("MIDI: -");
    menu_.setIndicatorTip(chipIndicator_, "Chip conformity");
    menu_.layout();
    syncTitle();  // Generators left out of the Player view's bar

    for (int i = 0; i < plugin::kTracks; ++i) {
        Button& b = tabs_[size_t(i)];
        b.setStyle(Button::Style::Tab);
        b.setDisabledOpacity(gemui::kOpacityTabOff);
        frame_.add(b);
    }
    allOn_.setTip("Enable every track");
    allOff_.setTip("Disable every track");
    tabPrev_.setTip("Tabs of the tracks before\n8 tracks before\nRight click: 16 tracks before");
    tabNext_.setTip("Tabs of the tracks after\n8 tracks after\nRight click: 16 tracks after");
    tabPrev_.setId("tabPrev");
    tabNext_.setId("tabNext");
    frame_.add(allOn_);
    frame_.add(allOff_);
    frame_.add(tabPrev_);
    frame_.add(tabNext_);
    // Sound row of the Synth view, in the place of the tabs.
    soundPrev_.setTip("Previous sound (the host's programs: Init, then the factory sounds)");
    soundNext_.setTip("Next sound (the host's programs: Init, then the factory sounds)");
    soundName_.setTip("Factory sounds by category: load one");
    soundInit_.setTip("Init: the sound of a new track");
    soundRandom_.setTip("Random: a new playable sound");
    soundName_.setPopup(true);
    soundName_.setRaw(true);  // names of sounds, not translated
    soundPrev_.setId("soundPrev");
    soundNext_.setId("soundNext");
    soundName_.setId("soundName");
    soundInit_.setId("soundInit");
    soundRandom_.setId("soundRandom");
    fxBtn_.setId("openMasterFxBtn");
    fxBtn_.setTip("Master FX: filter, phaser, flanger, tape, chorus, reverb and compressor of the output (Ctrl+U)");
    arrBtn_.setId("openArrangeBtn");
    arrBtn_.setTip("Sequencer: the Song on a time line, its tracks and their curves (Ctrl+H)");
    songBtn_.setId("openSongBtn");
    songBtn_.setTip("Open the Song window and chain patterns");
    sessionBtn_.setId("openSessionBtn");
    sessionBtn_.setTip("Session: the clips of the tracks on a grid (Ctrl+W)");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labSound_, &soundPrev_, &soundNext_, &soundName_,
                                                                  &soundInit_, &soundRandom_, &fxBtn_, &arrBtn_, &songBtn_, &sessionBtn_})
        frame_.add(*w);

    // Frames (sixth DAW test, item 70): SOURCE then VIBRATO (PITCH); ENVELOPE, ADSR, ADSR ENVELOPE;
    // GENERATOR then INSTRUMENT; SYSTEM. Each column ends kPitchRows px under the bottom of the prototype's
    // frames.
    // Four columns 228.5 px wide and 10 px apart, from kWx + 18; the first frame of each starts at y = 122. Here
    // the frames get their boxes and the controls their ranges and tooltips; layoutHome() places the rows inside.
    // SOURCE.
    frame_.add(srcFs_);
    srcFs_.setBox({kWx + 18, 122, 228.5, 258});  // 16 px less for the Delay row of VIBRATO
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &labSrc_, &srcSel_, &labPoly_, &polySel_, &labNoise_, &labNp_, &np_, &npv_, &labAtkNoise_, &atkNoise_,
             &atkNoisev_, &labVol_, &vol_, &volv_, &labVm_, &vmSel_, &labLevel_, &level_, &levelv_, &srcSeps_[0],
             &srcSeps_[1]})
        srcFs_.add(*w);
    np_.setRange(1, 31, 1);  // tips set by refresh
    npv_.setMinChars(2);
    npv_.setPadChars(1);  // Volume's width: the slider ends with Volume's (twelfth DAW test, item 160)
    atkNoise_.setRange(0, ymengine::kAttackNoiseMax, 1);
    atkNoisev_.setMinChars(2);
    atkNoisev_.setPadChars(1);  // Volume's width too
    atkNoisev_.setMask("99");
    vol_.setRange(0, 15, 1);
    volv_.setMinChars(2);
    volv_.setPadChars(1);  // the width of Level's value: both sliders as wide (ninth DAW test, item 104)
    level_.setRange(0, 100, 1);
    level_.setTip("Channel level in the mix");
    levelv_.setMinChars(3);

    // ENVELOPE.
    frame_.add(envFs_);
    // Without the space above Shape R13 (item 57); taller, its rows evenly further apart.
    envFs_.setBox({kWx + 256.5, 122, 228.5, kEnvH});
    for (gemui::Widget* w :
         std::initializer_list<gemui::Widget*>{&labEf_, &ef_, &efv_, &efUnit_, &labEp_, &epv_, &shapeLab_, &shapeSel_})
        envFs_.add(*w);
    ef_.setRange(0, 4000, 1);
    ef_.setTip("Envelope frequency: the shape repeat rate");
    efv_.setMinChars(4);  // "_0.6" beside EP
    efv_.setMask("999.9");
    epv_.setMinChars(8);
    shapeSel_.setTip("Hardware envelope shape (register R13)");

    // VIBRATO.
    frame_.add(vibFs_);
    vibFs_.setBox({kWx + 18, 390, 228.5, 132 + kPitchRows});
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &labVibOn_, &vibOn_, &labDepth_, &vibDepth_, &vibDepthv_, &depthUnit_, &labRate_, &vibRate_, &vibRatev_,
             &rateUnit_, &labDelay_, &vibDelay_, &vibDelayv_, &delayUnit_, &labGlide_, &glide_, &glidev_, &glideUnit_,
             &labSweep_, &sweep_, &sweepv_, &sweepUnit_, &labTime_, &sweepTime_, &sweepTimev_, &timeUnit_, &vibSep_})
        vibFs_.add(*w);  // tips set by refresh
    vibDepth_.setRange(0, 200, 1);
    vibDepthv_.setMinChars(3);
    vibDepthv_.setPadChars(1);  // the width of Rate's value: both sliders as wide (ninth DAW test, item 103)
    vibDepthv_.setMask("999");
    vibRate_.setRange(1, 20, 0.5);
    vibRatev_.setMinChars(4);
    vibRatev_.setMask("99.9");
    vibDelay_.setRange(0, ymengine::kVibDelayMsMax, 1);
    vibDelayv_.setMinChars(4);  // "2000"
    vibDelayv_.setMask("9999");
    glide_.setRange(0, ymengine::kGlideMsMax, 1);
    glidev_.setMinChars(4);
    glidev_.setMask("9999");
    sweep_.setRange(-ymengine::kSweepSemisMax, ymengine::kSweepSemisMax, 1);
    sweepv_.setMinChars(4);  // signed: typed without a mask
    sweepTime_.setRange(1, ymengine::kSweepMsMax, 1);
    sweepTimev_.setMinChars(4);
    sweepTimev_.setMask("9999");

    // ADSR.
    frame_.add(adsrFs_);
    adsrFs_.setBox({kWx + 256.5, kAdsrY, 228.5, kAdsrH});  // taller
    for (size_t k = 0; k < 4; ++k) {
        adsrFs_.add(adsrLab_[k]);
        adsrFs_.add(adsr_[k]);
        adsrFs_.add(adsrv_[k]);
        adsrFs_.add(adsrUnit_[k]);
    }
    adsrFs_.add(adsrModeLab_);
    adsrFs_.add(adsrMode_);
    adsrFs_.add(adsrHint_);
    frameHintStyle(adsrHint_);

    // GENERATOR.
    frame_.add(genFs_);
    // Down to the INSTRUMENT frame under it (Indus, 05/11/2026 20:21), which ends with the other columns.
    genFs_.setBox({kWx + 495, 122, 228.5, 400 + kPitchRows - kInsRoom});
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &labType_, &fxSel_, &genSep_, &labRatio_, &ratio_, &ratioX_, &ratiov_, &labOwnHz_, &ownHzv_, &labSyncSq_,
             &syncSq_, &labVmin_,
             &vmin_, &vminv_,
             &labKitInst_, &kitInstSel_, &kitPlay_, &kitReset_, &kitBank_, &kitName_, &kitChoke_, &labSlot_, &labDigiCh_, &digiChSel_, &digiChHint_, &digiEdit_, &drumWave_,
             &digiHint_, &labDmaSlot_, &dmaEdit_, &dmaWave_, &dmaHint_})
        genFs_.add(*w);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &labSidWave_, &waveForm_, &sidWave_, &labWaveSteps_, &waveSteps_, &waveStepsv_, &labWavePeriod_,
             &wavePeriod_, &wavePeriodv_, &labWaveWidth_, &waveWidth_, &waveWidthv_, &labFmWave_, &fmWave_,
             &fmScale_, &labFmSteps_, &fmSteps_, &fmStepsv_, &fmHint_,
             &labBuzTune_, &buzTuned_, &labBuzN_, &buzN_, &buzNv_, &labBuzD_, &buzD_, &buzDv_, &labBuzFine_, &buzFine_,
             &buzFinev_, &labBuzPad_, &buzPad_, &buzPresets_, &labBuzTb_, &buzTbOn_, &buzTbShape_, &labBuzTbDet_,
             &buzTbDet_, &buzTbDetv_, &buzzView_, &labBuzzLen_, &buzzLen_, &buzzLenv_,
             &subSep_, &labSub_, &subOn_, &subSel_, &labSubVol_, &subVol_, &subVolv_})
        genFs_.add(*w);
    for (Button& b : buzzStep_) genFs_.add(b);
    for (KitRow& r : kitRows_)
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&r.label, &r.slider, &r.value}) genFs_.add(*w);
    for (Button& b : slots_) genFs_.add(b);
    genFs_.add(digiPrev_);
    genFs_.add(digiNext_);
    for (Button& b : dmaSlots_) genFs_.add(b);
    genFs_.add(dmaPrev_);
    genFs_.add(dmaNext_);
    insOpen_.setTip("Open the Instruments window (Ctrl+T)");
    insNum_.setTip("Instrument of this track: the one last loaded into it or stored from it. Pick another to load it "
                   "into the track; --: the track plays its own sound");
    insName_.setPx(12);  // the 8x8 font
    insName_.setLeftAligned(true);
    insName_.setTip("Name of the track's instrument: type it and press Enter to rename the instrument. Without one, the "
                    "track's sound is stored in the first free slot under this name");
    fxSel_.setTip("Sound generator of this channel: Chip Voice, SID Voice, Sync Buzzer, FM Voice, Chipdrum, Digidrum "
                  "or the DMA sound of the STE");
    // 2 px under the Type button, as SOURCE's rule under Voicing (Indus, 23/11/2026 13:39; y 190 before).
    genSep_.setBox({kWx + 497, 180, 224.5, 2});
    ratio_.setRange(25, 800, 1);
    ratio_.setTip("Timer rate of the SID Voice, the FM Voice or the sync square as a multiple of the note's "
                  "frequency: 1 plays the note, 2 one octave higher");
    // Sync square.
    const std::string syncTip = "Sync square: the timer turns the square over and starts it again at each interrupt, "
                                "as the Atari's square-sync; Timer ratio or Own sets its rate, the note the square's";
    syncSq_.setTip(syncTip);
    syncSq_.setCheckLook(true);  // a check box after Sync square (Indus, 19/11/2026 05:30)
    labSyncSq_.setTip(syncTip);
    ratiov_.setMinChars(4);
    ratiov_.setMask("9.99");
    ownHzv_.setMinChars(5);
    ownHzv_.setMask("99999");
    ownHzv_.setUnit("Hz");
    const std::string ownTip = "Own rate of the timer: that many interrupts a second whatever the note, the TMR row of "
                               "the table moving it in cents; empty: the timer follows the note";
    labOwnHz_.setTip(ownTip);
    ownHzv_.setTip(ownTip);
    vmin_.setRange(0, 15, 1);
    vmin_.setTip("Floor of the software envelope: the level the sound never falls below");
    vminv_.setMinChars(2);
    // As wide as "x" and the ratio's field together: the slider ends with Timer ratio's (thirteenth DAW test, item 163).
    vminv_.setPadChars(3);
    // SID wave and Sync Buzzer steps, formerly in the Timer Wave window.
    static_assert(SidWaveGrid::kSteps == ymengine::kSidWaveSteps);
    // Steps from 2 (the square of Base has 2).
    waveSteps_.setRange(2, ymengine::kSidWaveSteps, 1);
    waveStepsv_.setMinChars(2);
    waveStepsv_.setMask("99");
    waveStepsv_.setPadChars(3);  // like SID min vol: the slider ends with Timer ratio's
    waveSteps_.setTip("Steps of the SID wave, one per timer interrupt: those of a period of the Square, or the bars "
                      "played of Sine, Bounce and Custom. Base has none");
    waveForm_.setTip("Form of the SID wave: Base, the plain square; Square, a square of Steps steps, the note volume "
                     "over Width of them; Sine, a sine of Period bars; Bounce, a sine of the chip's level, which the "
                     "bars show as a bounce; Custom, the bars drawn with the mouse");
    // As wide as its widest form, so that it keeps its size from one form to the other.
    double formW = 0;
    for (const char* name : kSidFormNames) {
        waveForm_.setText(name);
        formW = std::max(formW, waveForm_.naturalWidth());
    }
    waveForm_.setMinWidth(formW);
    // FM wave: 16 bars of the multiples 0 to 7 of kFmMultiples, the value under each bar; in semitones,
    // 1 px per semitone, the bar full from 45 on, the value in two hexadecimal digits on two rows; Steps 1 to
    // 16.
    fmWave_.setScale(ymengine::kFmMultipleCount - 1, 5, true);
    fmWave_.tipFor = [this](int step, int v) {
        const std::string head = "Step " + std::to_string(step + 1) + ": ";
        const std::string how = ". Drag to draw, wheel to adjust, right click for a slider.";
        if (fmSemitones())
            return head + "+" + std::to_string(v) + (v == 1 ? " semitone" : " semitones") + " above the note" + how;
        return head + "x" + fmMultiple(v) + " the note's frequency" + how;
    };
    fmScale_.setTip("Scale of the FM wave: Ratios, multiples of the note's frequency as TTrak's FM timers; Semitones, "
                    "0 to 127 semitones above the note as maxYMiser's square FM, which plays two steps per period of "
                    "the note (Timer ratio x Steps = 2). Each scale keeps its own wave.");
    double scaleW = 0;
    for (const char* name : kFmScaleNames) {
        fmScale_.setText(name);
        scaleW = std::max(scaleW, fmScale_.naturalWidth());
    }
    fmScale_.setMinWidth(scaleW);
    // Sub-oscillator: its menu as wide as its widest entry; its volume as the 4-bit volume of the chip.
    subSel_.setPopup(true);
    double subW = 0;
    for (const char* name : kSubNames) {
        subSel_.setText(name);
        subW = std::max(subW, subSel_.naturalWidth());
    }
    subSel_.setMinWidth(subW);
    subSel_.setText(kSubNames[0]);
    subOn_.setCheckLook(true);  // a check box as Sync square's
    subVol_.setRange(0, 15, 1);
    subVolv_.setMinChars(2);
    subVolv_.setPadChars(1);
    subVolv_.setMask("99");
    fmSteps_.setRange(1, ymengine::kSidWaveSteps, 1);
    fmStepsv_.setMinChars(2);
    fmStepsv_.setMask("99");
    fmStepsv_.setPadChars(3);  // like the SID wave's Steps
    fmSteps_.setTip("Steps of the FM wave, one per timer interrupt: each step plays the note's period divided by "
                    "its multiple (Ratios) or the note raised by its semitones (Semitones)");
    fmHint_.setText("0 x0.5  1 x1  2 x1.5  3 x2\n4 x3  5 x4  6 x5  7 x6");
    // Period of the sine in bars, 8 by default (24/10/2026; formerly a Phase slider): like Steps, its
    // field as wide as Timer ratio's.
    wavePeriod_.setRange(ymengine::kSidWavePeriodMin, ymengine::kSidWaveSteps, 1);
    wavePeriodv_.setMinChars(2);
    wavePeriodv_.setMask("99");
    wavePeriodv_.setPadChars(3);
    wavePeriod_.setTip("Period of the Sine-SID in bars (8 by default): the bars of one cycle of the sine. Sine and "
                       "Bounce only");
    // Width of the Square in steps, up to Steps - 1 (refresh), 4 of the 8 Steps (half and half) by default (24/10/2026).
    waveWidth_.setRange(1, ymengine::kSidWidthMax, 1);
    waveWidthv_.setMinChars(2);
    waveWidthv_.setMask("99");
    waveWidthv_.setPadChars(3);
    waveWidth_.setTip("Width of the Square: the note volume over Width of its Steps, SID min vol over the rest (half "
                      "and half by default). Square only");
    labSidWave_.setTip("SID wave: one volume per timer interrupt, lowered by what the note volume lacks to 15, as on "
                       "the Atari; the timer runs Steps/2 times faster, so the pitch stays.");
    buzzLen_.setRange(0, ymengine::kBuzzSteps, 1);
    buzzLenv_.setMinChars(2);  // up to 16 steps
    buzzLenv_.setMask("99");
    buzzLen_.setTip("Steps of the Sync Buzzer, one per restart (0: the track's shape every time)");
    buzzView_.setPopup(true);
    buzzView_.setTip("What the steps show and edit: R13, their envelope shapes; EP, their envelope period in "
                     "semitones above the track's (buzzer FM), a Hld step's too");
    for (int k = 0; k < ymengine::kBuzzSteps; ++k) {
        buzzStep_[size_t(k)].setPadding(2, 4);
        buzzStep_[size_t(k)].setTip("Sync Buzzer step " + std::to_string(k + 1) + kStepShapeTip);
    }
    // Sync Buzzer: the controls of the Buzzer window, with its tips.
    buzTuned_.setTip("Tuned envelope: the envelope period follows the note (Env freq is then unused)");
    buzTuned_.setCheckLook(true);  // a check box after Tuning (Indus, 19/11/2026 05:13)
    vibOn_.setCheckLook(true);     // a check box after Vibrato (05:14)
    buzN_.setRange(1, ymengine::kEnvRatioMax, 1);
    buzD_.setRange(1, ymengine::kEnvRatioMax, 1);
    buzFine_.setRange(-ymengine::kEnvFineMax, ymengine::kEnvFineMax, 1);
    // Typed values (sixth DAW test, item 66), as wide as "+100c" so that the three sliders line up.
    for (gemui::ValueField* f : {&buzNv_, &buzDv_}) {
        f->setMinChars(2);
        f->setPadChars(3);
        f->setMask("99");
    }
    buzFinev_.setMinChars(5);  // signed: typed without a mask
    buzFinev_.setUnit("c");    // out of the reverse video
    buzN_.setTip("N: the envelope plays the note x N / D");
    buzD_.setTip("D: the envelope plays the note x N / D");
    buzFine_.setTip("Fine tune of the envelope, in cents");
    buzPad_.setTip("YM Pad: the tone runs at period 0 under the envelope or the SID wave, about -6 dB");
    buzPresets_.setTip("Sync Buzzer presets: shape, tuning (N / D) and YM Pad in one click");
    // Check boxes after their names, Presets a menu (Indus, 23/11/2026 09:03, points 1 to 3).
    buzPad_.setCheckLook(true);
    labBuzPad_.bind(buzPad_);
    labBuzPad_.setTip(buzPad_.tip());
    buzPresets_.setPopup(true);
    // Timer B in the frame (points 4 and 5), the controls of the former Timer B window.
    buzTbOn_.setCheckLook(true);
    buzTbOn_.setTip("Timer B of the Sync Buzzer: a second timer that restarts the envelope with its own shape");
    labBuzTb_.bind(buzTbOn_);
    labBuzTb_.setTip(buzTbOn_.tip());
    buzTbShape_.setPopup(true);
    buzTbShape_.setTip("Timer B: the envelope shape that its interrupts write to R13");
    // The slider over the few cents that drift (bug review: over -1200 to +1200 its 70 px left
    // about 35 cents a pixel in French and German); up to an octave either way typed in the field.
    buzTbDet_.setRange(-kTbSliderCents, kTbSliderCents, 0.1);
    buzTbDet_.setTip("Timer B: its rate off the first timer's, in cents (a few cents: a slow drift between the two); "
                     "-1200 to +1200 typed");
    labBuzTbDet_.setTip(buzTbDet_.tip());
    buzTbDetv_.setMinChars(5);  // "-99.9", "+1200": signed, typed without a mask
    buzTbDetv_.setUnit("c");
    // The kit in the frame: the drum's menu as wide as its widest entry, the tips of the Drum Kit window.
    kitInstSel_.setPopup(true);
    double drumW = 0;
    for (int k = 0; k < ymengine::kDrumSlots; ++k) {
        kitInstSel_.setText(std::string(KitWindow::instName(k)));
        drumW = std::max(drumW, kitInstSel_.naturalWidth());
    }
    kitInstSel_.setMinWidth(drumW);
    kitInstSel_.setText(std::string(KitWindow::instName(0)));
    kitInstSel_.setTip("Drum of the kit to edit. Each answers to its own note on a Chipdrum track (Ctrl+K: the Drum Kit "
                       "window)");
    for (KitRow& r : kitRows_) r.value.setTip("Click to type a value");
    kitPlay_.setTip("Preview this drum");
    kitReset_.setTip("Restore the factory values for this drum");
    kitBank_.setTip("Switch drum kit");
    hintStyle(kitName_);  // the name of the kit in the 8x8 font (Indus, 30/10/2026 03:03)
    // Pads as wide as the widest number they can show, with a narrow padding so that four of them still fit beside
    // their label; the text and tip follow the Digidrum chosen (refresh).
    for (Button& b : slots_) b.setPadding(-1, 3);
    digiPrev_.setPadding(-1, 3);
    digiNext_.setPadding(-1, 3);
    for (Button& b : dmaSlots_) b.setPadding(-1, 3);
    dmaPrev_.setPadding(-1, 3);
    dmaNext_.setPadding(-1, 3);
    const double padW = slots_[0].widthFor("255");
    for (Button& b : slots_) b.setMinWidth(padW);
    digiChSel_.setTip("ST voice used by the Digidrum track in 3 ch mode; a Digidrum can have its own (right click on its pad)");
    digiChHint_.setText("3ch: the drum takes over this channel");
    digiEdit_.setTip("Digidrums window: load the samples, set their rate, root note, tuning and loop");
    digiPrev_.setTip("The pads play the eight Digidrums before");
    digiNext_.setTip("The pads play the eight Digidrums after");
    // an empty slot plays nothing (the prototype announced a built-in DrumNoise kit).
    // the rate is that of the slot (7 800 Hz by default), set in the Digidrum editor. the drawing no
    // longer loads a file, the Digidrum samples button opens the editor on the slot.
    digiHint_.setText("4-bit samples at the slot rate.");
    // DMA type: one of the eight samples of the bank, tuned from its root note.
    for (Button& b : dmaSlots_) b.setMinWidth(padW);
    dmaPrev_.setTip("The eight samples before");
    dmaNext_.setTip("The eight samples after");
    dmaEdit_.setTip("DMA window: load the samples, set their rate, format, root note and loop");

    // ADSR curve, under ADSR, down to the bottom of the column: half as tall again as it was with the
    // INSTRUMENT frame under it, that frame gone to the GENERATOR column (Indus, 05/11/2026 20:23).
    frame_.add(curveFs_);
    curveFs_.setBox({kWx + 256.5, kCurveY, 228.5, kCurveH});
    curveFs_.setLegendInset(10);
    curveFs_.add(curve_);
    curve_.setBox({kWx + 266.5, kCurveY + 22, 208.5, kCurveH - 28});

    // INSTRUMENT: the track's instrument, in a frame of its own under GENERATOR (Indus, 05/11/2026
    // 20:21; under ADSR ENVELOPE before); its bottom, that of the other columns.
    frame_.add(insFs_);
    insFs_.setBox({kWx + 495, kColumnBottom - MainWindow::kInstrumentFrame, 228.5, MainWindow::kInstrumentFrame});
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&insOpen_, &insNum_, &insName_}) insFs_.add(*w);

    // SYSTEM.
    frame_.add(sysFs_);
    sysFs_.setBox({kWx + 733.5, 122, 228.5, 400 + kPitchRows});
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &labVoices_, &modeSel_, &labComputer_, &compSel_, &labMaster_, &master_, &masterv_, &labLeds_, &leds_, &labNote_, &tpread_, &labMidi_, &midiClear_,
             &midiLog_})
        sysFs_.add(*w);
    // Clear (Indus, 28/10/2026 10:20): greyed out while the monitor is empty.
    midiClear_.setPadding(2, 6);
    midiClear_.setTip("Clear the MIDI monitor: every line it keeps goes, after a confirmation");
    midiClear_.onClick = [this] { clearMidiLog(); };
    midiClear_.setEnabled(false);
    midiLog_.setTip("MIDI messages received: channel, message and values, the most recent at the bottom\n"
                    "A SysEx: its length, then its first bytes; a message that comes again is counted under it\n"
                    "Click or drag to select lines, Ctrl+C copies them; right click: Copy, Select all, Export as text");
    // Selection, copy and export (Indus, 19/11/2026 16:38).
    midiLog_.onCopy = [this] { host_.copyText(midiLog_.text(false, false)); };
    midiLog_.onMenu = [this](gemui::Point at) { midiLogMenu(at); };
    // Its scroll bar: back through the lines kept (Settings > MIDI monitor).
    midiLog_.bar().setTip("MIDI monitor: scroll back through the lines kept (Settings > MIDI monitor), with the arrows, "
                          "a click beside the thumb or the wheel");
    modeSel_.setTip(
        "16 to 64 ch: sixteen to sixty-four channels with panning and polyphony. Authentic 3ch: one real YM; "
        "Multi-PSG: 2 to 16, three voices each, mono");
    // Machine (STYM2149 row): the STE adds the DMA sound. A menu button since the thirteenth DAW test
    // (item 164); its tooltip, the lines of the former ST and STE buttons.
    compSel_.setTip("Computer: Atari ST, the YM alone\nComputer: Atari STE, the YM plus the DMA sound: one DMA track "
                    "in 3 ch, the DMA type on any track in 16 to 64 ch");
    master_.setRange(0, 100, 1);
    // Output (Indus, 09/11/2026 02:59; Master before): the level of what STYM2149 sends to the host or the
    // sound card. Its own parameter, after everything; the Master of the Mixer is the level of the YM mix.
    master_.setTip("Output level of STYM2149: what goes to the sound card or the host, after everything (70: 0 dB)");
    masterv_.setMinChars(3);

    // Window buttons.
    static constexpr std::array<const char*, 7> kWinTips = {
        "Mixer: levels, panning, mute and solo for every channel (Ctrl+M)",
        "Arpeggiator: play a chord one note at a time (Ctrl+B)",
        "Modulation: per-tick table for pitch, noise and volume (Ctrl+R)",
        "Track FX: the effects of the focused track's sound and the echo of its notes (Ctrl+J)",
        "Piano Roll: write patterns and chain them into a song (Ctrl+E)",
        "Tracker: the pattern as lines and columns, typed from the keyboard (Ctrl+L)",
        "Patches: save and recall channel settings (Ctrl+P)"};
    // Centred in the window, over the width of the oscilloscope (fifth DAW test, item 49); the prototype
    // put them at its left edge.
    double total = 6.0 * double(winBtns_.size() - 1);
    for (const Button& b : winBtns_) total += b.naturalWidth();
    double x = kWx + 18 + std::round((944 - total) / 2);
    for (size_t i = 0; i < winBtns_.size(); ++i) {
        Button& b = winBtns_[i];
        b.setTip(kWinTips[i]);
        frame_.add(b);
        const double w = b.naturalWidth();
        b.setBox({x, 532 + kPitchRows, w, double(b.naturalHeight())});
        x += w + 6;
    }

    // Oscilloscope, register monitor, then the keyboard or the pads in the same place (one of them is shown, according
    // to the generator), placed by layoutHome: the oscilloscope can be hidden.
    frame_.add(scope_);
    frame_.add(spectrum_);
    spectrum_.setTip("Spectrum of the output, 20 Hz to 20 kHz, 0 to -90 dB; dotted lines at 100 Hz, 1 kHz, 10 kHz, "
                     "-30 and -60 dB (Options > Spectrum analyser)");  // the Player's
    frame_.add(scopeSrc_);
    frame_.add(scopeMerge_);
    frame_.add(labScopeSrc_);
    frame_.add(labScopeMerge_);
    scopeSrc_.setId("scopeSrc");
    scopeMerge_.setId("scopeMerge");
    scopeSrc_.setCheckLook(true);
    scopeMerge_.setCheckLook(true);
    scopeSrc_.setTip("Main: the oscilloscope and the spectrum show the main output (checked) or the focused track");
    scopeMerge_.setTip("Merge: one trace of left and right (checked); unchecked, a stereo source in two halves, left and "
                       "right");
    scopeSrc_.onClick = [this] {
        host_.setPreference("scopeSource", scopeTrack() ? "main" : "track");
        refreshScope();
    };
    scopeMerge_.onClick = [this] {
        host_.setPreference("scopeMerge", scopeMerged() ? "0" : "1");
        refreshScope();
    };
    frame_.add(regs_);
    frame_.add(kbd_);
    frame_.add(pads_);

    latchBtn_.setTip("Latch: keys stay held until you press them again");
    layerBtn_.setTip("Play every enabled track instead of the focused one");
    octDown_.setTip("Move the virtual keyboard one octave down (key Z)");
    octUp_.setTip("Move the virtual keyboard one octave up (key X)");
    octv_.setTip("Octaves shown on the virtual keyboard");
    kbdMap_.setTip("Open the computer keyboard: play with the keys or click them. Typing only plays while this "
                   "window is open.");
    // No help line of shortcuts under the buttons (sixth DAW test, item 69).
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labLatch_, &latchBtn_, &labLayer_, &layerBtn_,
                                                                  &octDown_, &octUp_, &octv_, &kbdMap_})
        frame_.add(*w);
    // Latch and Layer check boxes after their names (Indus, 22/11/2026), as under the Tracker's keys.
    for (auto [l, b] : {std::pair{&labLatch_, &latchBtn_}, std::pair{&labLayer_, &layerBtn_}}) {
        b->setCheckLook(true);
        l->bind(*b);
    }
    labLatch_.setId("kbLatchName");
    labLayer_.setId("kbLayerName");
    // The Player view's frames, hidden in the other views.
    playerView_.addTo(frame_);

    // Floating windows, in front of the main window.
    add(seq_);
    add(tracker_);
    add(arrange_);
    add(song_);
    add(mix_);
    add(arp_);
    add(orn_);
    add(kit_);
    add(lib_);
    add(ins_);
    add(dma_);
    add(digi_);
    add(sampleEd_);
    add(recWin_);
    add(ymWin_);
    add(curveWin_);
    add(kbdWin_);
    add(masterFx_);
    add(trackFx_);
    add(stepTrackFx_);  // TRACK FX / MASTER FX of one Piano Roll cell
    add(stepMasterFx_);
    add(settings_);
    add(audio_);
    add(stepWin_);
    add(poly_);
    add(midiWin_);
    add(session_);
    add(help_);
    add(badge_);  // #learnBadge, in front of the windows
    add(knobBadge_);  // a knob's name and value, 1 s
    knobBadge_.setVisible(false);

    // Prototype ids of the sliders and buttons that MIDI learn can learn. The learned map (preferences) stores
    // these ids, so they must not change.
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
            {&srcSel_, "srcSel"}, {&polySel_, "polySel"}, {&vmSel_, "vmSel"}, {&np_, "np"}, {&vol_, "vol"},
            {&level_, "chLevel"}, {&ef_, "ef"}, {&shapeSel_, "shapeSel"}, {&vibDepth_, "vibDepth"},
            {&vibOn_, "vibOn"}, {&vibRate_, "vibRate"}, {&vibDelay_, "vibDelay"}, {&atkNoise_, "atkNoise"}, {&subOn_, "subOn"}, {&subSel_, "subSel"}, {&subVol_, "subVol"}, {&glide_, "glide"}, {&sweep_, "sweep"},
            {&sweepTime_, "sweepTime"}, {&adsr_[0], "atk"}, {&adsr_[1], "dcy"}, {&adsr_[2], "sus"},
            {&adsr_[3], "rel"},
            {&adsrMode_, "adsrMode"}, {&fxSel_, "fxSel"}, {&ratio_, "ratio"}, {&vmin_, "vmin"},
            {&kitInstSel_, "genKitInst"}, {&kitPlay_, "genKitPlay"}, {&kitReset_, "genKitReset"},
            {&kitBank_, "genKitBank"}, {&digiChSel_, "digiChSel"}, {&modeSel_, "modeSel"},
            {&master_, "master"}, {&winBtns_[0], "openMixBtn"}, {&winBtns_[1], "openArpBtn"},
            {&winBtns_[2], "openOrnBtn"}, {&winBtns_[3], "openFxBtn"}, {&winBtns_[4], "openSeqBtn"},
            {&winBtns_[5], "openTrackerBtn"}, {&winBtns_[6], "openLibBtn"}, {&latchBtn_, "kbLatch"}, {&layerBtn_, "kbLayer"}, {&octDown_, "octDown"},
            {&octUp_, "octUp"},
            {&kbdMap_, "kbdMapBtn"}, {&midiClear_, "midiClear"}})
        w->setId(id);
    // Direct entry fields, by prototype id (tests): MIDI learn learns only the sliders and the buttons.
    for (const auto& [f, id] : std::initializer_list<std::pair<gemui::ValueField*, const char*>>{
            {&efv_, "efv"}, {&epv_, "epv"}, {&adsrv_[0], "atkv"}, {&adsrv_[1], "dcyv"}, {&adsrv_[2], "susv"},
            {&adsrv_[3], "relv"}, {&buzNv_, "genNv"}, {&buzDv_, "genDv"}, {&buzFinev_, "genFinev"}, {&ownHzv_, "genOwnHz"},
            {&waveStepsv_, "waveStepsv"}, {&wavePeriodv_, "wavePeriodv"}, {&waveWidthv_, "waveWidthv"},
            {&buzzLenv_, "buzzStepsv"}, {&vibDelayv_, "vibDelayv"}, {&atkNoisev_, "atkNoisev"}, {&subVolv_, "subVolv"}, {&glidev_, "glidev"},
            {&sweepv_, "sweepv"}, {&sweepTimev_, "sweepTimev"}, {&buzTbDetv_, "genTimerBDetv"}})
        f->setId(id);
}

// A slider held with the mouse is a host gesture that lasts until it is released: while dragging_ is set, set() opens
// a gesture at the first value of each parameter it writes and leaves it open, and refresh() does not move the slider
// under the pointer.
void MainWindow::bindSlider(gemui::Slider& s, std::function<void(double)> apply) {
    s.onGestureStart = [this, &s] { dragging_ = &s; };
    s.onChange = std::move(apply);
    s.onGestureEnd = [this] {
        // One gesture per parameter touched during the drag, opened at its first value (set()).
        for (int i : gestures_) host_.endGesture(i);
        gestures_.clear();
        dragging_ = nullptr;
        refresh();
    };
}

void MainWindow::endHeldGestures() {
    for (int i : gestures_) host_.endGesture(i);
    gestures_.clear();
    holdGestures_ = false;
    refresh();
}

// Callbacks of the controls. The pattern repeats: a slider writes its parameter through bindSlider, the value field
// beside it (onCommit) parses the typed text, clamps it to the slider's range and returns false to refuse it, and a
// selector button opens a pop-up menu built at the click from the current values.
void MainWindow::wireControls() {
    title_.onClose = [this] {
        if (host_.standalone()) confirmQuit();
    };
    title_.setCloseTip(!host_.standalone() ? "Close the plugin window from the host"
                       : host_.synthApp()   ? "Quit STYM2149 Synth"
                                            : "Quit STYM2149");
    // STYM2149 Synth: one view; its full box switches the compact view, as the STYM2149 Player's.
    // The full box, at the right of the title bar, switches between the Synth and Studio views like Options > View
    // (Indus, 03/11/2026 20:59); in the Player view, the compact view on and off as Compact does, as in the
    // STYM2149 Player (Indus, 11/11/2026 04:05). Its tip follows the view (layout).
    title_.onFull = [this] {
        if (host_.synthApp()) {
            toggleCompactSynth();
            return;
        }
        if (player() && PlayerPanel::viewOf(host_) == 2)
            playerView_.miniBack();  // Mini: the view it came from
        else if (player())
            playerView_.toggleCompact();
        else
            setView(!synth());
    };
    // Moved by its title bar like the other windows (third DAW test, item 25).
    title_.setMovable(true);
    // By whole screen pixels while dragged, under the pointer at the release (Desktop::moveStep).
    title_.onGrab = [this](gemui::Point p) {
        grab_ = {p.x - frame_.bounds().x, p.y - frame_.bounds().y};
        mainFrom_ = mainWant_ = {frame_.bounds().x, frame_.bounds().y};
    };
    title_.onDrag = [this](gemui::Point p) {
        mainWant_ = {p.x - grab_.x, p.y - grab_.y};
        const gemui::Point at = desk_.stepFrom(mainFrom_, mainWant_);
        moveMainTo(at.x, at.y);
    };
    title_.onDrop = [this] {
        moveMainTo(mainWant_.x, mainWant_.y);
        desk_.dropped(frame_);  // copied to the nearest screen pixel while dragged: drawn exactly
    };

    for (int i = 0; i < plugin::kTracks; ++i) {
        tabs_[size_t(i)].onClick = [this, i] { tabClicked(i); };
        tabs_[size_t(i)].onContext = [this, i](gemui::Point p) { tabMenu(i, p); };
    }
    allOn_.onClick = [this] { setAllEnabled(true); };
    allOff_.onClick = [this] { setAllEnabled(false); };
    // The tabs that do not fit: eight tracks further each way, from the start of a group of 8 (1, 9, 17...;
    // Indus, 09/11/2026 02:36; one tab before), 16 with the right button.
    tabPrev_.onClick = [this] {
        tabFirst_ = std::max(0, (tabFirst_ - 1) / 8 * 8);
        refresh();
    };
    tabNext_.onClick = [this] {
        tabFirst_ = (tabFirst_ / 8 + 1) * 8;  // limited by layoutHome
        refresh();
    };
    // Right click (Indus, 07/11/2026 05:11): 16 tracks further, from the start of a group of 16 (1, 17, 33,
    // 49), the last tabs against < and > at the end (layoutHome).
    tabPrev_.onContext = [this](gemui::Point) {
        if (!tabPrev_.enabled()) return;
        tabFirst_ = std::max(0, (tabFirst_ - 1) / 16 * 16);
        refresh();
    };
    tabNext_.onContext = [this](gemui::Point) {
        if (!tabNext_.enabled()) return;
        tabFirst_ = (tabFirst_ / 16 + 1) * 16;  // limited by layoutHome
        refresh();
    };

    // SOURCE.
    srcSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    srcSel_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = 0; i < int(kSrcNames.size()); ++i) {
            MenuItem m;
            m.label = kSrcNames[size_t(i)];
            m.pick = [this, i] {  // one undo step for the three settings
                const int bits = i < 3 ? i + 1 : i - 3;  // tone + 2 × noise
                set(Track::Tone, float(bits & 1));
                set(Track::Noise, float(bits >> 1));
                set(Track::VolMode, i < 3 ? 0.0f : 1.0f);
            };
            items.push_back(std::move(m));
        }
        // Off: no square, no noise, fixed volume (Indus, 03/11/2026). A Chip Voice would be silent; a SID Voice plays
        // the volume wave of its timer alone, a pulse whose width is that of its SID wave (factory sounds Pulse 25,
        // SID Square...). Last, so that the other entries keep their places.
        MenuItem off;
        off.label = "Off";
        // Only a SID Voice sounds without square and noise (Indus, 03/11/2026 01:04): greyed out elsewhere.
        off.disabled = generator() != int(Generator::Sid) || drumTrack();
        if (off.disabled)
            off.why = kSrcOffWhy;
        off.pick = [this] {
            set(Track::Tone, 0.0f);
            set(Track::Noise, 0.0f);
            set(Track::VolMode, 0.0f);
        };
        items.push_back(std::move(off));
        const int cur = srcIndex();
        trackPopup(srcSel_, std::move(items), cur < 0 ? int(kSrcNames.size()) : cur);
    };
    polySel_.setPopup(true);  // a GEM pop-up button, with its shadow
    polySel_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = 0; i < 2; ++i) {
            MenuItem m;
            m.label = i ? "Monophonic" : "Polyphonic";
            m.pick = [this, i] { set(Track::Voicing, float(i)); };
            items.push_back(std::move(m));
        }
        trackPopup(polySel_, std::move(items), iv(Track::Voicing));
    };
    bindSlider(np_, [this](double v) {
        set(Track::NoisePeriod, float(v));
        if (mode3())  // 3 channels: a single noise generator
            for (int t = 0; t < plugin::kTracks; ++t)
                if (t != cur_) set(paramIndex(t, Track::NoisePeriod), float(v));
    });
    npv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        np_.onChange(std::clamp(std::round(v), 1.0, 31.0));
        return true;
    };
    // Attack noise: a setting of the sound, one undo step per gesture like the vibrato delay.
    bindSlider(atkNoise_, [this](double v) {
        const auto n = uint8_t(std::clamp(std::lround(v), 0L, long(ymengine::kAttackNoiseMax)));
        if (n != extras_.tracks[size_t(cur_)].patch.attackNoise)
            editPatch([n](ymengine::TrackPatch& p) { p.attackNoise = n; });
    });
    atkNoisev_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        atkNoise_.input(std::clamp(std::round(v), 0.0, double(ymengine::kAttackNoiseMax)));
        return true;
    };
    bindSlider(vol_, [this](double v) { set(Track::Volume, float(v)); });
    volv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        set(Track::Volume, float(std::clamp(std::round(v), 0.0, 15.0)));
        return true;
    };
    vmSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    vmSel_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = 0; i < 2; ++i) {
            MenuItem m;
            m.label = kVmNames[size_t(i)];
            m.pick = [this, i] {
                set(Track::VolMode, float(i));
                // Vol 4-bit without square or noise would be a constant level: the square comes back.
                if (i == 0 && iv(Track::Tone) == 0 && iv(Track::Noise) == 0) set(Track::Tone, 1.0f);
            };
            items.push_back(std::move(m));
        }
        trackPopup(vmSel_, std::move(items), iv(Track::VolMode));
    };
    bindSlider(level_, [this](double v) { set(Track::Level, float(v)); });
    levelv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        set(Track::Level, float(std::clamp(std::round(v), 0.0, 100.0)));
        return true;
    };

    // ENVELOPE: geometric slider over the whole period range of the chip, EP = 65535^(1 - ef / 4000).
    bindSlider(ef_, [this](double v) {
        const double ep = std::pow(65535.0, 1 - v / 4000);
        set(Track::EnvPeriod, float(std::clamp(std::round(ep), 1.0, 65535.0)));
    });
    // Env freq typed in Hz: the envelope cycle lasts 256 × EP clock periods, so EP = clock / (256 × f).
    efv_.onCommit = [this](const std::string& s) {
        const double f = gemui::readDecimal(s);
        if (!std::isfinite(f) || f <= 0) return false;
        const double clk = plugin::chipClock(values_).hz();
        set(Track::EnvPeriod, float(std::clamp(std::round(clk / (256 * f)), 1.0, 65535.0)));
        return true;
    };
    // EP typed in decimal, or in hexadecimal after a "$" as the field shows it ("12800 ($3200)").
    epv_.onCommit = [this](const std::string& s) {
        char* end = nullptr;
        const long v = !s.empty() && s[0] == '$' ? std::strtol(s.c_str() + 1, &end, 16) : std::strtol(s.c_str(), &end, 10);
        if (end == s.c_str() || (s[0] == '$' && end == s.c_str() + 1)) return false;
        set(Track::EnvPeriod, float(std::clamp<long>(v, 1, 65535)));
        return true;
    };
    shapeSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    shapeSel_.onClick = [this] {
        // Shapes 8 to F only (third DAW test, item 22): 0 to 3 play as 9 and 4 to 7 as F. A value below 8 (YM
        // import, MIDI CC) stays as it is and the menu marks the shape it plays as.
        std::vector<MenuItem> items;
        for (int i = 8; i < 16; ++i) {
            MenuItem m;
            m.label = std::string(1, "0123456789ABCDEF"[i]);
            m.icon = &icons::kShapes[size_t(i)].bitmap();
            m.pick = [this, i] { set(Track::EnvShape, float(i)); };
            items.push_back(std::move(m));
        }
        const int shape = std::clamp(iv(Track::EnvShape), 0, 15);
        trackPopup(shapeSel_, std::move(items), shape >= 8 ? shape - 8 : shape < 4 ? 9 - 8 : 15 - 8);
    };

    // VIBRATO.
    vibOn_.onClick = [this] { set(Track::VibOn, iv(Track::VibOn) ? 0.0f : 1.0f); };
    bindSlider(vibDepth_, [this](double v) { set(Track::VibDepth, float(v)); });
    vibDepthv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        set(Track::VibDepth, float(std::clamp(std::round(v), 0.0, 200.0)));
        return true;
    };
    bindSlider(vibRate_, [this](double v) { set(Track::VibRate, float(v)); });
    vibRatev_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        set(Track::VibRate, float(std::clamp(std::round(v * 2) / 2, 1.0, 20.0)));
        return true;
    };
    // Delay: a setting of the sound (not a host parameter), one undo step per gesture like those of Sync Buzzer.
    bindSlider(vibDelay_, [this](double v) {
        const auto ms = uint16_t(std::clamp(std::lround(v), 0L, long(ymengine::kVibDelayMsMax)));
        if (ms != extras_.tracks[size_t(cur_)].patch.vibDelayMs)
            editPatch([ms](ymengine::TrackPatch& p) { p.vibDelayMs = ms; });
    });
    vibDelayv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        vibDelay_.input(std::clamp(std::round(v), 0.0, double(ymengine::kVibDelayMsMax)));
        return true;
    };
    // Glide, Sweep and Time, in the PITCH frame since the Articulation window went: settings of the
    // sound, one undo step per gesture.
    auto patchSlider = [this](gemui::Slider& sl, gemui::ValueField& f, int lo, int hi,
                              std::function<int(const ymengine::TrackPatch&)> get,
                              std::function<void(ymengine::TrackPatch&, int)> put) {
        bindSlider(sl, [this, lo, hi, get, put](double v) {
            const int n = std::clamp(int(std::lround(v)), lo, hi);
            if (n != get(extras_.tracks[size_t(cur_)].patch)) editPatch([&put, n](ymengine::TrackPatch& p) { put(p, n); });
        });
        f.onCommit = [&sl, lo, hi](const std::string& s) {
            const double v = gemui::readDecimal(s);
            if (s.empty() || !std::isfinite(v)) return false;
            sl.input(std::clamp(std::round(v), double(lo), double(hi)));
            return true;
        };
    };
    patchSlider(glide_, glidev_, 0, ymengine::kGlideMsMax, [](const ymengine::TrackPatch& p) { return int(p.glideMs); },
                [](ymengine::TrackPatch& p, int v) { p.glideMs = uint16_t(v); });
    patchSlider(sweep_, sweepv_, -ymengine::kSweepSemisMax, ymengine::kSweepSemisMax,
                [](const ymengine::TrackPatch& p) { return int(p.sweepSemis); },
                [](ymengine::TrackPatch& p, int v) { p.sweepSemis = int8_t(v); });
    patchSlider(sweepTime_, sweepTimev_, 1, ymengine::kSweepMsMax,
                [](const ymengine::TrackPatch& p) { return int(p.sweepMs); },
                [](ymengine::TrackPatch& p, int v) { p.sweepMs = uint16_t(v); });

    // ADSR: sliders in the unit of the mode (ms and % in Smooth, VBL ticks and level 0-15 in Chip).
    static constexpr std::array<Track, 4> kAdsrParams = {Track::Attack, Track::Decay, Track::Sustain, Track::Release};
    for (size_t k = 0; k < 4; ++k) {
        // The parameters stay in ms and % whatever the mode; in Chip, the shown value is converted back: level 0-15
        // to %, ticks to ms at the VBL rate.
        auto store = [this, k](double shown) {
            if (!adsrChip()) return shown;
            return k == 2 ? std::round(shown / 15 * 100) : std::round(shown * msPerTick());
        };
        bindSlider(adsr_[k], [this, k, store](double v) { set(kAdsrParams[k], float(store(v))); });
        adsrv_[k].onCommit = [this, k, store](const std::string& s) {
            const double n = gemui::readDecimal(s);
            if (s.empty() || !std::isfinite(n)) return false;
            const double shown = std::clamp(std::round(n), adsr_[k].min(), adsr_[k].max());
            set(kAdsrParams[k], float(store(shown)));
            return true;
        };
    }
    adsrMode_.setPopup(true);  // a GEM pop-up button, with its shadow
    adsrMode_.onClick = [this] {
        if (mode3()) return;  // 3 channels: Chip forced
        std::vector<MenuItem> items;
        for (int i = 0; i < 2; ++i) {
            MenuItem m;
            m.label = kAdsrModes[size_t(i)];
            m.pick = [this, i] { set(Track::AdsrMode, float(i)); };
            items.push_back(std::move(m));
        }
        trackPopup(adsrMode_, std::move(items), iv(Track::AdsrMode));
    };

    // GENERATOR.
    fxSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    fxSel_.onClick = [this] {
        int checked = -1;
        std::vector<MenuItem> items = generatorItems(checked);
        trackPopup(fxSel_, std::move(items), checked);
    };
    bindSlider(ratio_, [this](double v) { set(Track::SidRatio, float(v / 100)); });
    ratiov_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        set(Track::SidRatio, float(std::clamp(std::round(v * 100), 25.0, 800.0) / 100));
        return true;
    };
    // Own rate: typed in Hz, 20 to 50 000; empty or 0, none.
    ownHzv_.onCommit = [this](const std::string& s) {
        const double v = s.empty() ? 0.0 : gemui::readDecimal(s);
        if (!std::isfinite(v)) return false;
        editPatch([v](ymengine::TrackPatch& p) { p.timerHz = v <= 0 ? 0.0 : std::clamp(v, ymengine::kTimerHzMin, ymengine::kTimerHzMax); });
        return true;
    };
    bindSlider(vmin_, [this](double v) { set(Track::SidVmin, float(v)); });
    vminv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        set(Track::SidVmin, float(std::clamp(std::round(v), 0.0, 15.0)));
        return true;
    };
    insOpen_.onClick = [this] { ins_.show(); };
    wireInstrument(insNum_, insName_, insNameTrack_);
    // The kit in the frame, through the Drum Kit window: the same undo steps (one per drag, typed value,
    // Reset and Kits) and the same drum shown.
    kitInstSel_.onClick = [this] { kitInstMenu(); };
    for (int i = 0; i < KitWindow::kMaxRows; ++i) {
        KitRow& r = kitRows_[size_t(i)];
        r.slider.onGestureStart = [this, i] {
            kitRows_[size_t(i)].armed = true;
            dragging_ = &kitRows_[size_t(i)].slider;
        };
        r.slider.onGestureEnd = [this, i] {
            kitRows_[size_t(i)].armed = false;
            dragging_ = nullptr;
            refresh();
        };
        r.slider.onChange = [this, i](double v) {
            KitRow& row = kitRows_[size_t(i)];
            const bool undo = row.armed;
            row.armed = false;
            kit_.setField(i, int(std::lround(v)), undo);
        };
        r.value.onCommit = [this, i](const std::string& t) {
            size_t used = 0;
            const double raw = gemui::readDecimal(t, &used);
            if (used == 0 || !std::isfinite(raw)) return false;
            const KitWindow::RowView v = kit_.rowView(i);
            kit_.setField(i, std::clamp(int(std::lround(raw)), v.min, v.max), true);
            return true;
        };
    }
    kitChoke_.setTip(std::string(kit_.chokeBox().tip()));
    kitChoke_.onChange = [this](bool on) { kit_.setChoke(on); };
    kitPlay_.onClick = [this] { kit_.audition(); };
    kitReset_.onClick = [this] { kit_.resetInst(); };
    kitBank_.onClick = [this] { kit_.kitMenu(kitBank_); };
    for (int k = 0; k < ymengine::kDigidrumPads; ++k) {
        slots_[size_t(k)].onClick = [this, k] { selectSlot(k); };
        slots_[size_t(k)].onContext = [this, k](gemui::Point) { digiPadMenu(k, slots_[size_t(k)]); };
    digiPrev_.onClick = [this] { setDigiPage(digiPageOf(cur_) - 1); };
    digiNext_.onClick = [this] { setDigiPage(digiPageOf(cur_) + 1); };
    }
    // ST channel that the Digidrum track of the focused track's chip takes over (tracks 1-4: chip 1, 5-8: chip 2).
    digiChSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    digiChSel_.onClick = [this] {
        const int chip = std::clamp(ymengine::trackRole(plugin::voiceMode(values_), steMask(), cur_).chip, 0, chips() - 1);
        std::vector<MenuItem> items;
        for (int i = 0; i < 3; ++i) {
            MenuItem m;
            m.label = std::string(1, char('A' + i)) + (chips() > 1 ? std::to_string(chip + 1) : std::string());
            m.pick = [this, chip, i] {
                host_.editExtras([chip, i](plugin::NonParamState& s) { s.global.digidrumChannel[size_t(chip)] = uint8_t(i); });
            };
            items.push_back(std::move(m));
        }
        popup(digiChSel_, std::move(items), extras_.global.digidrumChannel[size_t(chip)]);
    };
    digiEdit_.onClick = [this] {
        digi_.selectSlot(digiPad(cur_, extras_.tracks[size_t(cur_)].patch.digidrumSlot));
        digi_.show();
    };
    for (int k = 0; k < kDmaPageSlots; ++k)
        dmaSlots_[size_t(k)].onClick = [this, k] { selectDmaSlot(dmaPage_ * kDmaPageSlots + k); };
    // The pages of eight samples: the arrows turn them; the track keeps its sample until one is clicked.
    dmaPrev_.onClick = [this] {
        dmaPage_ = std::max(0, dmaPage_ - 1);
        refresh();
    };
    dmaNext_.onClick = [this] {
        dmaPage_ = std::min((slotCount(plugin::SlotKind::Dma) - 1) / kDmaPageSlots, dmaPage_ + 1);
        refresh();
    };
    dmaEdit_.onClick = [this] { dma_.showSlot(dmaSlot(cur_)); };
    // Sync Buzzer (third DAW test, item 28): the settings of the former Buzzer window, one undo step
    // each.
    buzTuned_.onClick = [this] { editPatch([](ymengine::TrackPatch& p) { p.envTuned = !p.envTuned; }); };
    buzPad_.onClick = [this] { editPatch([](ymengine::TrackPatch& p) { p.ymPad = !p.ymPad; }); };
    bindSlider(buzN_, [this](double v) { editPatch([v](ymengine::TrackPatch& p) { p.envRatioN = uint8_t(v); }); });
    bindSlider(buzD_, [this](double v) { editPatch([v](ymengine::TrackPatch& p) { p.envRatioD = uint8_t(v); }); });
    bindSlider(buzFine_, [this](double v) { editPatch([v](ymengine::TrackPatch& p) { p.envFineCents = v; }); });
    // Their values typed (sixth DAW test, item 66), like the Steps of the SID wave and of the Sync Buzzer.
    auto typeInto = [](gemui::Slider& sl) {
        return [&sl](const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (!v) return false;
            sl.input(*v);
            return true;
        };
    };
    buzNv_.onCommit = typeInto(buzN_);
    buzDv_.onCommit = typeInto(buzD_);
    buzFinev_.onCommit = typeInto(buzFine_);
    waveStepsv_.onCommit = typeInto(waveSteps_);
    wavePeriodv_.onCommit = typeInto(wavePeriod_);
    waveWidthv_.onCommit = typeInto(waveWidth_);
    buzzLenv_.onCommit = typeInto(buzzLen_);
    fmStepsv_.onCommit = typeInto(fmSteps_);
    // SID wave and Sync Buzzer steps of the former Timer Wave window (sixth DAW test, items 52 to 54 and 80):
    // one undo step per setting or gesture.
    // Sine lit, or Bounce: a bar moved shifts the sine to the phase that brings it nearest
    // (24/10/2026), the other bars following.
    sidWave_.onSet = [this](int step, int v) {
        editPatch([step, v](ymengine::TrackPatch& p) {
            if (!ymengine::sineForm(p.sidForm)) {
                p.sidWave[size_t(step)] = uint8_t(v);
                return;
            }
            const bool bounce = p.sidForm == WaveForm::Bounce;
            p.sidWavePhase =
                uint8_t(ymengine::sineSidWavePhase(p.sidWave, p.sidWavePhase, p.sidWavePeriod, step, v, bounce));
            p.sidWave = ymengine::sineSidWaveAt(p.sidWave, p.sidWavePhase, p.sidWavePeriod, bounce);
        });
    };
    sidWave_.onWheel = [this](int step, int v) {
        armCur();  // one undo step per wheel notch, like a key
        // Sine lit, or Bounce: the next volume the sine can give the bar that way, so that each notch moves it.
        const ymengine::TrackPatch& tp = extras_.tracks[size_t(cur_)].patch;
        if (ymengine::sineForm(tp.sidForm)) {
            const bool bounce = tp.sidForm == WaveForm::Bounce;
            const int now = tp.sidWave[size_t(step)], dir = v > now ? 1 : -1;
            for (int t = v; t >= 0 && t <= 15; t += dir) {
                const int ph =
                    ymengine::sineSidWavePhase(tp.sidWave, tp.sidWavePhase, tp.sidWavePeriod, step, t, bounce);
                if ((ymengine::sineSidWaveAt(tp.sidWave, ph, tp.sidWavePeriod, bounce)[size_t(step)] - now) * dir > 0) {
                    v = t;
                    break;
                }
            }
        }
        sidWave_.onSet(step, v);
    };
    sidWave_.onMenu = [this](int step, const Rect& cell) {
        // The slider of the Modulation window's cells (seventh DAW test, item 84): 0 to 15, typed or dragged,
        // back to 0 on a right click on it (what a right click on the step did before); each move applies.
        desk_.closePopups();
        SliderPopupSpec spec;
        spec.value = extras_.tracks[size_t(cur_)].patch.sidWave[size_t(step)];
        spec.reset = 0;
        spec.set = [this, step](int v) { sidWave_.onSet(step, v); };
        desk_.openPopup(makeSliderPopup(std::move(spec), cell, desk_.width(), desk_.height()));
    };
    // Steps: the steps of a period of the Square, the bars played of Sine, Bounce and Custom; Base has none
    // (greyed).
    bindSlider(waveSteps_, [this](double v) {
        const int n = std::clamp(int(v), 2, ymengine::kSidWaveSteps);
        editPatch([n](ymengine::TrackPatch& p) {
            if (p.sidForm != WaveForm::Base) p.sidWaveLen = uint8_t(n);
        });
    });
    waveForm_.setPopup(true);  // a GEM pop-up button, with its shadow
    waveForm_.onClick = [this] { waveFormMenu(waveForm_); };
    fmScale_.setPopup(true);  // a GEM pop-up button, with its shadow
    fmScale_.onClick = [this] { fmScaleMenu(fmScale_); };
    // Sub-oscillator: settings of the sound, one undo step each; nothing in 3ch and 2x3ch.
    subSel_.onClick = [this] {
        if (!mode3() && extras_.tracks[size_t(cur_)].patch.subOct > 0) subMenu();
    };
    // The box: ticked, the octave last chosen on the track (-1 oct the first time); unticked, Off.
    subOn_.onClick = [this] {
        if (mode3()) return;
        const int oct = extras_.tracks[size_t(cur_)].patch.subOct;
        if (oct > 0) subLast_[size_t(cur_)] = uint8_t(oct);
        const int to = oct > 0 ? 0 : std::clamp<int>(subLast_[size_t(cur_)], 1, ymengine::kSubOctMax);
        editPatch([to](ymengine::TrackPatch& p) { p.subOct = uint8_t(to); });
    };
    bindSlider(subVol_, [this](double v) {
        const auto n = uint8_t(std::clamp(std::lround(v), 0L, 15L));
        if (!mode3() && n != extras_.tracks[size_t(cur_)].patch.subVolume)
            editPatch([n](ymengine::TrackPatch& p) { p.subVolume = n; });
    });
    subVolv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v) || !subVol_.enabled()) return false;
        subVol_.input(std::clamp(std::round(v), 0.0, 15.0));
        return true;
    };
    // Period: the sine redrawn between its volumes, only with Sine or Bounce (the slider shown then).
    bindSlider(wavePeriod_, [this](double v) {
        editPatch([v](ymengine::TrackPatch& p) {
            p.sidWavePeriod = uint8_t(v);
            if (ymengine::sineForm(p.sidForm))
                p.sidWave = ymengine::sineSidWaveAt(p.sidWave, p.sidWavePhase, p.sidWavePeriod,
                                                    p.sidForm == WaveForm::Bounce);
        });
    });
    // Width: the Square's, shown with it.
    bindSlider(waveWidth_, [this](double v) {
        editPatch([v](ymengine::TrackPatch& p) { p.sidWidth = uint8_t(v); });
    });
    bindSlider(buzzLen_, [this](double v) { editPatch([v](ymengine::TrackPatch& p) { p.buzzLen = uint8_t(v); }); });
    // FM wave: a bar is the multiple of its step, or its semitones in the Semitones scale, one undo
    // step per gesture like the SID wave.
    fmWave_.onSet = [this](int step, int v) {
        editPatch([step, v](ymengine::TrackPatch& p) {
            (p.fmScale == ymengine::FmScale::Semitones ? p.fmSemi : p.fmWave)[size_t(step)] = uint8_t(v);
        });
    };
    fmWave_.onWheel = [this](int step, int v) {
        armCur();  // one undo step per wheel notch
        fmWave_.onSet(step, v);
    };
    fmWave_.onMenu = [this](int step, const Rect& cell) {
        desk_.closePopups();
        SliderPopupSpec spec;
        const ymengine::TrackPatch& p = extras_.tracks[size_t(cur_)].patch;
        const bool semis = fmSemitones();
        spec.max = semis ? ymengine::kFmSemitoneMax : ymengine::kFmMultipleCount - 1;
        spec.value = (semis ? p.fmSemi : p.fmWave)[size_t(step)];
        spec.reset = semis ? 0 : ymengine::kFmNote;  // back to the note's own frequency
        spec.set = [this, step](int v) { fmWave_.onSet(step, v); };
        desk_.openPopup(makeSliderPopup(std::move(spec), cell, desk_.width(), desk_.height()));
    };
    bindSlider(fmSteps_, [this](double v) {
        const int n = std::clamp(int(v), 1, ymengine::kSidWaveSteps);
        editPatch([n](ymengine::TrackPatch& p) { p.fmWaveLen = uint8_t(n); });
    });
    for (int k = 0; k < ymengine::kBuzzSteps; ++k) {
        buzzStep_[size_t(k)].setPopup(true);  // a GEM pop-up button, with its shadow
        buzzStep_[size_t(k)].onClick = [this, k] {
            if (!buzzEp_) {
                buzzStepMenu(k, buzzStep_[size_t(k)]);
                return;
            }
            // EP: the step's semitones above the track's envelope period, 0 on a right click.
            desk_.closePopups();
            SliderPopupSpec spec;
            spec.max = ymengine::kFmSemitoneMax;
            spec.value = extras_.tracks[size_t(cur_)].patch.buzzSemis[size_t(k)];
            spec.reset = 0;
            spec.set = [this, k](int v) {
                editPatch([k, v](ymengine::TrackPatch& p) { p.buzzSemis[size_t(k)] = uint8_t(v); });
            };
            desk_.openPopup(makeSliderPopup(std::move(spec), buzzStep_[size_t(k)].bounds(), desk_.width(),
                                            desk_.height()));
        };
        buzzStep_[size_t(k)].onContext = [this, k](gemui::Point) {
            editPatch([this, k](ymengine::TrackPatch& p) { (buzzEp_ ? p.buzzSemis : p.buzzShapes)[size_t(k)] = 0; });
        };
    }
    buzzView_.onClick = [this] {
        buzzEp_ = !buzzEp_;
        refresh();
    };
    syncSq_.onClick = [this] { editPatch([](ymengine::TrackPatch& p) { p.syncSquare = !p.syncSquare; }); };
    buzPresets_.onClick = [this] { buzPresetsMenu(buzPresets_); };
    // Timer B (in the frame): on or off, its shape, its detune rounded to 0.1 cent (bindSlider:
    // one undo step for the whole drag; a typed value goes through the slider, clamped).
    buzTbOn_.onClick = [this] { editPatch([](ymengine::TrackPatch& p) { p.buzzB = !p.buzzB; }); };
    buzTbShape_.onClick = [this] { buzTbShapeMenu(buzTbShape_); };
    bindSlider(buzTbDet_, [this](double v) {
        const float c = float(std::round(v * 10) / 10);
        editPatch([c](ymengine::TrackPatch& p) { p.buzzBCents = c; });
    });
    buzTbDetv_.onCommit = [this](const std::string& t) {
        const auto v = gemui::typedNumber(t);
        if (!v) return false;
        // Past the slider's ends too (item 2 of the review): clamped to an octave, rounded to 0.1 cent.
        const float c = float(std::round(std::clamp(*v, -ymengine::kBuzzBCentsMax, ymengine::kBuzzBCentsMax) * 10) / 10);
        editPatch([c](ymengine::TrackPatch& p) { p.buzzBCents = c; });
        return true;
    };

    // SYSTEM.
    modeSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    modeSel_.onClick = [this] {
        const int cur = iv(Global::VoiceMode);
        auto entry = [this, cur](int i) {
            MenuItem m;
            m.label = modeName(i);
            m.marked = i == cur;
            if (std::string w = plugin::targetWhyMode(target(), ymengine::VoiceMode(i)); !w.empty()) {
                m.disabled = true;  // the target format cannot export it
                m.why = std::move(w);
            }
            m.pick = [this, i] {
                if (i == iv(Global::VoiceMode)) return;
                // A 3-channel mode limits the samples to the memory of the Atari: asked first when some would go
                // silent.
                confirmMemory(extras_, ymengine::VoiceMode(i), ste(), [this, i] {
                    if (i == iv(Global::VoiceMode)) return;
                    set(Global::VoiceMode, float(i));
                    // MPE acts in 16 to 64 ch only: a 3-voice mode turns it Off, its Settings button greyed.
                    if (!ymengine::studioMode(ymengine::VoiceMode(i)) && iv(Global::Mpe) != 0) set(Global::Mpe, 0.0f);
                    panic();  // the prototype cuts everything on a mode change
                    // Only a track the new mode lacks hands the focus over to the first one (the DMA tracks of the
                    // STE stay, as on a change of Computer).
                    if (cur_ >= voices()) focusTrack(0);
                });
            };
            return m;
        };
        // Synth view (Indus, 09/11/2026 03:06): only track 1 plays, so Authentic YM (one real YM, Authentic 3ch)
        // or Extended YM (16 ch; names); the project's exact mode stays while the choice keeps its side.
        if (synth()) {
            const bool studio = ymengine::studioMode(ymengine::VoiceMode(cur));
            MenuItem a = entry(int(ymengine::VoiceMode::Authentic3)), st = entry(int(ymengine::VoiceMode::Studio16));
            a.label = "Authentic YM";
            a.marked = !studio;
            if (!studio) a.pick = {};
            st.label = "Extended YM";
            st.marked = studio;
            if (studio) st.pick = {};
            std::vector<MenuItem> two;
            two.push_back(std::move(a));
            two.push_back(std::move(st));
            popup(modeSel_, std::move(two), gemui::kNoMarks);
            return;
        }
        // Authentic 3ch, then the number of PSGs of Multi-PSG in a submenu (Indus, 09/11/2026 02:25), then
        // 16 to 64 ch. The current mode is marked, the Multi-PSG entry too when one of its counts is.
        std::vector<MenuItem> items;
        MenuItem multi;
        multi.label = "Multi-PSG";
        multi.subMarks = true;
        for (const int i : modeOrder()) {
            const int chips = ymengine::chipsOf(ymengine::VoiceMode(i));
            if (ymengine::studioMode(ymengine::VoiceMode(i)) || chips < 2) {
                items.push_back(entry(i));
                if (!ymengine::studioMode(ymengine::VoiceMode(i))) items.push_back(MenuItem{});  // Multi-PSG's place
                continue;
            }
            MenuItem m = entry(i);
            m.label = std::to_string(chips) + " PSG";
            m.raw = true;  // a number and the chip's name, the same in every language
            if (m.marked) {
                multi.subCur = int(multi.sub.size());
                multi.marked = true;
            }
            m.marked = false;
            multi.sub.push_back(std::move(m));
        }
        if (!multi.sub.empty() &&
            std::all_of(multi.sub.begin(), multi.sub.end(), [](const MenuItem& m) { return m.disabled; })) {
            multi.disabled = true;  // the target format plays none of them
            multi.why = multi.sub.front().why;
        }
        for (MenuItem& m : items)
            if (m.label.empty()) m = std::move(multi);
        // The machine is set in the Computer row and the Settings window, no longer here (24/10/2026).
        popup(modeSel_, std::move(items), gemui::kNoMarks);
    };
    compSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    compSel_.onClick = [this] {
        std::vector<MenuItem> items;
        // ST, STE: in Multi-PSG, the machine of the focused track's PSG, an STE while the 64 tracks hold its
        // DMA track.
        const bool ste = machineSte();
        for (int i = 0; i < 2; ++i) {
            MenuItem m;
            m.label = i ? "STE" : "ST";
            m.pick = [this, i] { setComputer(i); };
            if (i && !ste && steCount() >= ymengine::maxSteCount(plugin::voiceMode(values_), steMask())) {
                m.disabled = true;
                m.why = "No room for another STE: its DMA track would go past track 64";
            } else if (std::string w = plugin::targetWhySte(target()); i && !w.empty()) {
                m.disabled = true;  // the target format cannot export it
                m.why = std::move(w);
            } else if (!i && steTune()) {
                m.disabled = true;  // a tune of the STE's DMA sound in the Player view
                m.why = "The tune loaded plays the STE DMA sound";
            }
            items.push_back(std::move(m));
        }
        // Sample Mix: chip 1's eight sample tracks mixed by the 68000, played by the YM or the DMA.
        items.push_back(MenuItem::separatorItem());
        MenuItem mix;
        mix.label = "Sample Mix";
        mix.subMarks = true;
        mix.subCur = int(plugin::sampleMix(values_));
        static constexpr std::array<const char*, 3> kMixes = {"Off", "YM", "DMA"};
        for (int i = 0; i < 3; ++i) {
            MenuItem e;
            e.label = kMixes[size_t(i)];
            e.pick = [this, i] { setSampleMix(i); };
            if (i == 2 && iv(Global::Computer) == 0) {
                e.disabled = true;
                e.why = "Sample Mix DMA: machine 1 must be an STE";
            }
            mix.sub.push_back(std::move(e));
        }
        if (!mode3()) {
            mix.disabled = true;
            mix.why = "Sample Mix: Authentic 3ch and Multi-PSG only; 16 to 64 ch mix every track";
            mix.sub.clear();
        }
        else if (!ymengine::steMixFits(plugin::voiceMode(values_))) {
            mix.disabled = true;
            mix.why = "Sample Mix: no room for its eight tracks from 15 PSGs on";
            mix.sub.clear();
        }
        items.push_back(std::move(mix));
        popup(compSel_, std::move(items), ste ? 1 : 0);
    };
    bindSlider(master_, [this](double v) { set(Global::Output, float(v)); });
    masterv_.onCommit = [this](const std::string& s) {
        const double v = gemui::readDecimal(s);
        if (s.empty() || !std::isfinite(v)) return false;
        set(Global::Output, float(std::clamp(std::round(v), 0.0, 100.0)));
        return true;
    };

    // Floating windows: Mixer, Arpeggiator, Modulation, Track FX, Piano Roll and Patches.
    winBtns_[0].onClick = [this] { toggleWindow(mix_, [this] { mix_.show(); }); };
    winBtns_[1].onClick = [this] { toggleWindow(arp_, [this] { arp_.show(); }); };
    winBtns_[2].onClick = [this] { toggleWindow(orn_, [this] { orn_.show(); }); };  // openOrn
    winBtns_[3].onClick = [this] { toggleWindow(trackFx_, [this] { trackFx_.show(); }); };  // the Effects window's place
    winBtns_[4].onClick = [this] { toggleWindow(seq_, [this] { seq_.show(); }); };
    winBtns_[5].onClick = [this] { toggleWindow(tracker_, [this] { tracker_.show(); }); };  // the Tracker window
    winBtns_[6].onClick = [this] { toggleWindow(lib_, [this] { lib_.show(); }); };  // openLib
    fxBtn_.onClick = [this] { toggleWindow(masterFx_, [this] { masterFx_.show(); }); };
    arrBtn_.onClick = [this] { toggleWindow(arrange_, [this] { arrange_.show(); }); };
    songBtn_.onClick = [this] { toggleWindow(song_, [this] { openSong(); }); };
    sessionBtn_.onClick = [this] { toggleWindow(session_, [this] { session_.show(); }); };
    soundPrev_.onClick = [this] { stepProgram(-1); };
    soundNext_.onClick = [this] { stepProgram(1); };
    soundName_.onClick = [this] { trackPopup(soundName_, factoryItems(), -1); };
    soundInit_.onClick = [this] { initSound(); };
    soundRandom_.onClick = [this] { randomizeSound(); };
    kbdMap_.onClick = [this] { kbdWin_.show(); };  // openKbdWin

    // Keyboard and pads.
    kbd_.onPress = [this](int note) { press(note, 127, true); };
    kbd_.onRelease = [this](int note) { release(note); };
    // Menu under the key (or the pad) clicked, like closest('.wk, .bk, .pad') in the prototype.
    kbd_.onContext = [this](gemui::Point p) { trackMenu(kbd_.keyBoxAt(p)); };
    kbd_.onBend = [this](int v) { wheelBend(v); };  // the keyboard's pitch bend wheel
    kbd_.onMod = [this](int v) { wheelMod(v); };
    pads_.onPress = [this](int pad) { pressPad(pad); };
    pads_.onRelease = [this](int pad) { release(kPadNote + pad); };
    pads_.onContext = [this](gemui::Point p) { trackMenu(pads_.padBoxAt(p)); };
    latchBtn_.onClick = [this] {
        latch_ = !latch_;
        latchBtn_.setOn(latch_);
        if (!latch_) releaseAll();
    };
    layerBtn_.onClick = [this] {
        const bool layer = plugin::midiRouting(values_) == plugin::MidiRouting::Layer;
        set(Global::MidiRouting, float(layer ? plugin::MidiRouting::Omni : plugin::MidiRouting::Layer));
        manPanic();
    };
    // Piano octave (0 to 6): Oct + brings an octave of 7 to 9 chosen on the computer keyboard back to 6, like the
    // prototype.
    octDown_.onClick = [this] { setBaseOctave(std::max(0, baseOct_ - 1)); };
    octUp_.onClick = [this] { setBaseOctave(std::min(6, baseOct_ + 1)); };

    menu_.onIndicator = [this](int entry) {
        if (entry == chipIndicator_) showChipAlert();
        if (entry == targetIndicator_) showTargetAlert();
    };
}

// ---------------------------------------------------------------------------------------------- menus
// The menu bar's menus (built at each opening, so that their marks and greyed entries follow the state), the
// pop-up menus of the controls, and the language switches.

// The menus of the bar: Fuji (0), File (1), Edit (2), Options (3). Their entries are built again at each opening, from
// the state of that moment: an entry that cannot act is greyed out with its reason (MenuItem::why, shown as its
// tooltip), and a submenu of choices marks the current one (subCur).
void MainWindow::buildMenus() {
    menu_.onTitle = [this](int title) -> std::vector<MenuItem> {
        std::vector<MenuItem> items;
        menuExtra_ = -1;
        menuNew_ = -1;
        // Helpers: a plain entry; an entry that only says its feature is not available yet (notAvailable), and a
        // submenu of such entries. The callers replace the `pick` of the entries that work.
        auto item = [](std::string label, std::string key = {}) {
            MenuItem m;
            m.label = std::move(label);
            m.key = std::move(key);
            return m;
        };
        auto later = [this](std::string label, std::string what, std::string key = {}) {
            MenuItem m;
            m.label = std::move(label);
            m.key = std::move(key);
            m.pick = [this, what] { notAvailable(what); };
            return m;
        };
        auto subOf = [&](std::string label, std::vector<std::string> names, std::string what) {
            MenuItem m;
            m.label = std::move(label);
            for (std::string& n : names) m.sub.push_back(later(std::move(n), what));
            return m;
        };
        switch (title) {
        case 0: {  // Fuji
            MenuItem info = item("Information");
            info.pick = [this] { showInfo(); };
            items.push_back(std::move(info));
            items.push_back(MenuItem::separatorItem());  // Indus, 08/11/2026 09:32
            MenuItem keys = item("Shortcuts", "^?");
            keys.pick = [this] { help_.show(); };  // openHelp
            items.push_back(std::move(keys));
            // The PDF manuals (Indus, 11/12/2026 16:33): in French for a French interface, in English otherwise.
            const bool fr = uiLanguage().rfind("fr", 0) == 0;
            for (const auto& [label, base] : {std::pair<const char*, const char*>{"Manual", "MANUAL"},
                                              {"Controllers manual", "CONTROLLERS"}}) {
                const std::string file = std::string(base) + (fr ? ".fr.pdf" : ".pdf");
                MenuItem doc = item(label);
                doc.disabled = !host_.hasDocument(file);
                doc.why = "Not installed with this copy";
                doc.pick = [this, file] {
                    if (!host_.openDocument(file)) showMessage("Cannot open " + file);
                };
                items.push_back(std::move(doc));
            }
            break;
        }
        case 1: {  // File
            // Configuration (Indus, 01/11/2026 18:25) and Quit, at the bottom of both menus.
            auto configAndQuit = [&] {
                // Configuration (Indus, 01/11/2026 18:25): the state the standalone application reopens at its
                // start, which Quit no longer keeps; above Quit, the other entry of the standalone application alone. A
                // host keeps the state with its project: no entry there.
                if (host_.standalone()) {
                    MenuItem config = item("Configuration");
                    for (const char* n : {"Load", "Save", "Save as"}) config.sub.push_back(item(n));
                    config.sub[0].pick = [this] { loadConfiguration(); };
                    config.sub[1].pick = [this] { saveConfiguration(false); };
                    config.sub[2].pick = [this] { saveConfiguration(true); };
                    items.push_back(std::move(config));
                }
                MenuItem quit = item("Quit", "^Q");
                if (host_.standalone()) {
                    quit.pick = [this] { confirmQuit(); };
                } else {
                    quit.disabled = true;
                    quit.why = "The host closes the plugin";
                }
                items.push_back(std::move(quit));
            };
            // The Player view (Indus, 05/11/2026 02:14): Play..., the playlist, the configuration and Quit.
            if (player()) {
                MenuItem play = item("Play...");
                play.pick = [this] { playFile(); };
                items.push_back(std::move(play));
                items.push_back(MenuItem::separatorItem());
                items.push_back(playerView_.playlistMenu());
                items.push_back(MenuItem::separatorItem());
                configAndQuit();
                break;
            }
            // Files of the prototype, binary: Project, Preset, Pattern, Song, Drum kit submenus.
            // STYM2149 Synth: Project, Preset and Drum kit only, the patterns and the Song being the Studio's.
            const bool synthApp = host_.synthApp();
            auto files = [&](std::string label, std::function<void(plugin::FileKind)> act) {
                MenuItem m;
                m.label = std::move(label);
                using plugin::FileKind;
                // Project: the .stym; Preset: the sounds, the banks and Settings.
                static constexpr std::array<std::pair<FileKind, const char*>, 5> kKinds = {
                    {{FileKind::Project, "Project"},
                     {FileKind::Preset, "Preset"},
                     {FileKind::Pattern, "Pattern"},
                     {FileKind::Song, "Song"},
                     {FileKind::Kit, "Drum kit"}}};
                for (const auto& [k, n] : kKinds) {
                    if (synthApp && (k == plugin::FileKind::Pattern || k == plugin::FileKind::Song)) continue;
                    MenuItem e = item(n);
                    e.pick = [act, k] { act(k); };
                    m.sub.push_back(std::move(e));
                }
                return m;
            };
            // New: the only STYM2149 entry above Load (rectOf "menuNew").
            menuNew_ = int(items.size());
            MenuItem fresh = item("New", keys_.text(Shortcut::New));
            fresh.pick = [this] { newProject(); };
            items.push_back(std::move(fresh));
            items.push_back(files("Load", [this](plugin::FileKind k) { loadFile(k); }));
            items.push_back(files("Save", [this](plugin::FileKind k) { saveFile(k, false); }));
            items.push_back(files("Save as", [this](plugin::FileKind k) { saveFile(k, true); }));
            items.push_back(MenuItem::separatorItem());
            // STYM2149 Synth: no Play..., Import, Export or Demo pattern, which belong to the Player view and
            // to the Studio's patterns and Song; the Recorder stays, which takes what is played.
            if (synthApp) {
                MenuItem rec = item("Recorder");
                rec.pick = [this] { recWin_.show(); };
                items.push_back(std::move(rec));
                items.push_back(MenuItem::separatorItem());
                configAndQuit();
                break;
            }
            // Play...: one dialogue for every format that plays, recognised by its content; the file plays in
            // the YM Player, the project untouched.
            MenuItem play = item("Play...");
            play.pick = [this] { playFile(); };
            items.push_back(std::move(play));
            // Three entries (Indus, 29/10/2026 21:40). Tracker song: every tracker format, told by the
            // content of the file: XM, MOD, S3M and OKT modules taken by the XM import,
            // maxYMiser songs into patterns, instruments and digidrums, YM-Tracker songs from their rows.
            // SNDH / YM file: the tune converted into patterns (Play opens it in the YM Player). No JSON entry:
            // STYM2149 has not been released, so no JSON file of it needs reading (Indus, 29/10/2026 14:20).
            // Replay BIN (Indus, 16/11/2026 09:20): a Replay BIN or .SYR module of STYM2149, back into a project.
            MenuItem import = subOf("Import", {"MIDI file", "Tracker song", "SNDH / SC68 / YM file", "Replay BIN"},
                                    "Importing files");
            import.sub[0].pick = [this] { importMidi(); };
            import.sub[1].pick = [this] { importTracker(); };
            import.sub[2].pick = [this] { importRegisters(); };
            import.sub[3].pick = [this] { importReplayBin(); };
            items.push_back(std::move(import));
            items.push_back(MenuItem::separatorItem());
            // One Export entry (Indus, 08/11/2026 04:12): Pattern and Song, the former Export pattern and Export
            // song, one level down. MIDI track (Indus, 08/11/2026 04:13): the focused track alone, after MIDI.
            MenuItem pattern = subOf("Pattern", {"MIDI", "MIDI track", "WAV", "Stems (ZIP)"}, "Exporting patterns");
            pattern.sub[0].pick = [this] { exportMidi(false); };
            pattern.sub[1].pick = [this] { exportMidi(false, true); };
            pattern.sub[2].pick = [this] { exportAudio(false, false); };
            pattern.sub[3].pick = [this] { exportAudio(true, false); };
            // regSub of the prototype, YM6 added: register formats in Authentic 3ch only.
            // maxYMiser: the song and its voiceset, played by its routine on the three channels of one chip;
            // YM-Tracker: the song as its rows, on the three channels of one chip too; TTrak: the
            // module that its routine plays as heard, on the three channels of one chip; Arkos Tracker (Indus,
            // 08/11/2026 09:31-09:36): the Arkos Tracker 3 song that its player plays as heard, after TTrak,
            // in every voice mode, one PSG per chip or per group of four tracks (Indus, 08/11/2026 12:25-13:24).
            // SC68: the SNDH in an SC68 file, after it.
            MenuItem song = subOf("Song", {"VBL dump", "YM3", "YM6", "SNDH", "SC68", "maxYMiser", "YM-Tracker", "TTrak",
                                           "Arkos Tracker"},
                                  "Exporting songs");
            const plugin::RegisterFormat regs[5] = {plugin::RegisterFormat::Vbl, plugin::RegisterFormat::Ym3,
                                                    plugin::RegisterFormat::Ym6, plugin::RegisterFormat::Sndh,
                                                    plugin::RegisterFormat::Sc68};
            for (size_t k = 0; k < 5; ++k) {
                MenuItem& m = song.sub[k];
                m.pick = [this, f = regs[k]] { exportRegisters(f); };
                if (plugin::voiceMode(values_) != ymengine::VoiceMode::Authentic3) {
                    m.disabled = true;
                    m.why = "Register dumps carry three YM voices: switch to Authentic 3ch";
                }
            }
            song.sub[5].pick = [this] { exportMaxYm(); };
            song.sub[6].pick = [this] { exportYmt(); };
            song.sub[7].pick = [this] { exportTtrak(); };
            song.sub[8].pick = [this] { exportArkos(); };
            if (plugin::voiceMode(values_) != ymengine::VoiceMode::Authentic3) {
                song.sub[5].disabled = true;
                song.sub[5].why = "maxYMiser plays the three channels of one chip: switch to Authentic 3ch";
                song.sub[6].disabled = true;
                song.sub[6].why = "YM-Tracker plays the three channels of one chip: switch to Authentic 3ch";
                song.sub[7].disabled = true;
                song.sub[7].why = "TTrak plays the three channels of one chip: switch to Authentic 3ch";
            }
            song.sub.push_back(MenuItem::separatorItem());
            for (const char* n : {"MIDI", "MIDI track", "WAV", "MP3", "FLAC", "Stems (ZIP)"})
                song.sub.push_back(later(n, "Exporting songs"));
            // Entries 10 to 15: after the five register formats (0 to 4), maxYMiser (5), YM-Tracker (6), TTrak (7),
            // Arkos Tracker (8) and the separator (9). MP3 and FLAC (Indus, 25/11/2026 22:51).
            song.sub[10].pick = [this] { exportMidi(true); };
            song.sub[11].pick = [this] { exportMidi(true, true); };
            song.sub[12].pick = [this] { exportAudio(false, true); };
            song.sub[13].pick = [this] { exportSongCompressed(plugin::PlayerFormat::Mp3); };
            song.sub[14].pick = [this] { exportSongCompressed(plugin::PlayerFormat::Flac); };
            song.sub[15].pick = [this] { exportAudio(true, true); };
            // Replay BIN (Indus, 12/11/2026 01:29): the 68000 routine and its module, after the SNDH and the
            // SC68; then a separator between the register formats and the trackers (Indus, 08/11/2026 09:34),
            // both inserted once every entry has its action, so that the indices above stay those of the list.
            MenuItem bin = item("Replay BIN");
            bin.pick = [this] { exportReplayBin(); };
            // Multi-PSG: one Atari per PSG, kept in step by MIDI; the studio modes have no chip of their own.
            if (ymengine::chipsOf(plugin::voiceMode(values_)) == 0) {
                bin.disabled = true;
                bin.why = "STYMREPL plays the chips of Authentic 3ch or Multi-PSG: switch to one of them";
            }
            song.sub.insert(song.sub.begin() + 5, std::move(bin));
            song.sub.insert(song.sub.begin() + 6, MenuItem::separatorItem());
            // No Song, nothing to export (Indus, 27/10/2026 21:14): the entry is greyed and opens no submenu.
            if (extras_.seq.song.entries.empty()) {
                song.disabled = true;
                song.why = "The Song is empty: add entries in the Song window";
            }
            MenuItem exports = item("Export");
            exports.sub.push_back(std::move(pattern));
            exports.sub.push_back(std::move(song));
            items.push_back(std::move(exports));
            // Register recorder: under the exports, which it prepares (YM6 and SNDH export); the only
            // STYM2149 entry in this menu.
            MenuItem rec = item("Recorder");
            rec.pick = [this] { recWin_.show(); };
            items.push_back(std::move(rec));
            items.push_back(MenuItem::separatorItem());
            // Demo songs: in place of Demo pattern, whose ^D went to the DMA generator.
            // Two songs of each kind, pop then techno: their titles kept as written; the Authentic ones with
            // the machine they play on (Indus, 24/11/2026 16:51: Frost Moon a pure ST tune), then Binary Star, the
            // Multi-PSG 2 tune of an STE and an ST (Indus, 24/11/2026); the Extended ones with their 16 channels (Indus,
            // 27/11/2026: the menu "Extended YM"). Jade Lancer first, the Authentic ones named with their machine and
            // what plays (Indus, 03/12/2026).
            MenuItem demos = item("Demo songs");
            MenuItem authentic = item("Authentic YM"), extended = item("Extended YM");
            using plugin::DemoSong;
            for (const auto& [group, songs] :
                 {std::pair{&authentic, std::vector{DemoSong::JadeLancer, DemoSong::FrostMoon, DemoSong::RedQuartz,
                                                    DemoSong::BinaryStar}},
                  std::pair{&extended, std::vector{DemoSong::NeonTide, DemoSong::PulseEngine}}})
                for (const DemoSong d : songs) {
                    const char* machine = d == DemoSong::JadeLancer   ? " (ST / YM)"
                                          : d == DemoSong::FrostMoon  ? " (ST / YM+Digidrum)"
                                          : d == DemoSong::RedQuartz  ? " (STE / YM+Digidrum+DMA)"
                                          : d == DemoSong::BinaryStar ? " (Multi-PSG)"
                                                                      : " (16ch)";
                    MenuItem song = item(std::string(plugin::demoSongTitle(d)) + machine);
                    song.pick = [this, d] { demoSong(d); };
                    group->sub.push_back(std::move(song));
                }
            demos.sub.push_back(std::move(authentic));
            demos.sub.push_back(std::move(extended));
            items.push_back(std::move(demos));
            items.push_back(MenuItem::separatorItem());
            configAndQuit();
            break;
        }
        case 3: {  // Edit (after Generators)
            if (player()) {  // the Player view: Undo and Redo only, of its playlist
                MenuItem undo = item("Undo", "^Z"), redo = item("Redo", "^Y");
                undo.pick = [this] { playerView_.undo(); };
                redo.pick = [this] { playerView_.redo(); };
                undo.disabled = !playerView_.canUndo();
                redo.disabled = !playerView_.canRedo();
                undo.why = "No change of the playlist to undo";
                redo.why = "No change of the playlist to redo";
                items.push_back(std::move(undo));
                items.push_back(std::move(redo));
                // Select all (Indus, 05/11/2026 05:12): every line of the playlist.
                items.push_back(MenuItem::separatorItem());
                MenuItem all = item("Select all", "^A");
                all.pick = [this] { playerView_.selectAll(); };
                all.disabled = playerView_.playlist().empty();
                all.why = "The playlist is empty";
                items.push_back(std::move(all));
                break;
            }
            const bool drum = drumTrack();
            // The Synth view has no sequencer, Song or Mixer: greyed out, with the way back.
            // STYM2149 Synth has no Studio view: the entries are left out there, after the
            // Player view's example.
            auto studioOnly = [this, &items](MenuItem m) {
                if (host_.synthApp()) return;
                if (synth()) {
                    m.disabled = true;
                    m.why = "Studio view only (Options > View)";
                }
                items.push_back(std::move(m));
            };
            MenuItem seq = item("Piano Roll", keys_.text(Shortcut::PianoRoll));
            seq.pick = [this] { seq_.show(); };
            studioOnly(std::move(seq));
            MenuItem trk = item("Tracker", keys_.text(Shortcut::Tracker));  // the Tracker window, Studio views only
            trk.pick = [this] { tracker_.show(); };
            studioOnly(std::move(trk));
            MenuItem arr = item("Sequencer", keys_.text(Shortcut::Sequencer));  // the Song on a time line (named so)
            arr.pick = [this] { arrange_.show(); };
            studioOnly(std::move(arr));
            MenuItem ses = item("Session", keys_.text(Shortcut::Session));  // the clips of the tracks on a grid, ^W
            ses.pick = [this] { session_.show(); };
            studioOnly(std::move(ses));
            MenuItem arp = item("Arpeggiator", keys_.text(Shortcut::Arpeggiator));
            arp.pick = [this] { arp_.show(); };
            if (drum) {
                arp.disabled = true;
                arp.why = "Not used by percussion tracks";
            }
            items.push_back(std::move(arp));
            MenuItem mix = item("Mixer", keys_.text(Shortcut::Mixer));
            mix.pick = [this] { mix_.show(); };
            studioOnly(std::move(mix));
            MenuItem song = item("Song", keys_.text(Shortcut::Song));
            song.pick = [this] { openSong(); };
            studioOnly(std::move(song));
            MenuItem mod = item("Modulation", keys_.text(Shortcut::Modulation));
            mod.pick = [this] { orn_.show(); };
            if (drum) {
                mod.disabled = true;
                mod.why = "Not used by percussion tracks";
            }
            items.push_back(std::move(mod));
            // Effects went into Track FX and Master FX (Indus, 04/11/2026 01:50). A rule
            // between Modulation and them (Indus, 05/11/2026 14:01).
            items.push_back(MenuItem::separatorItem());
            // Patches, Instruments and Samples went to the Generators menu; Drum kit (the GENERATOR frame of a
            // Chipdrum track holds its settings; its window opens with ^K) and Sound (the Patches window's
            // Factory button and the Synth view's SOUND row load the sounds) left the menu (Indus, 05/11/2026
            // 13:55-14:00).
            // Master FX (Indus, 02/11/2026 12:45): the effects of the main output, every mode.
            MenuItem mfx = item("Master FX", keys_.text(Shortcut::MasterFx));
            mfx.pick = [this] { masterFx_.show(); };
            mfx.disabled = mode3();  // no master effects in Authentic 3ch and Multi-PSG
            if (mfx.disabled) mfx.why = kMasterFxOffWhy;
            items.push_back(std::move(mfx));
            // Track FX (Indus, 03/11/2026 01:43): the effects of the focused track, after Master FX.
            MenuItem tfx = item("Track FX", keys_.text(Shortcut::TrackFx));
            tfx.pick = [this] { trackFx_.show(); };
            items.push_back(std::move(tfx));
            // The generators went to a menu of their own.
            items.push_back(MenuItem::separatorItem());
            MenuItem undo = item("Undo", "^Z"), redo = item("Redo", "^Y");
            undo.pick = [this] { seq_.undo(); };
            redo.pick = [this] { seq_.redo(); };
            items.push_back(std::move(undo));
            items.push_back(std::move(redo));
            break;
        }
        case 2: {
            // Generators (Indus, 05/11/2026 13:55): those of the focused track, as the GENERATOR button chooses
            // them, with their Shift + ^ keys, in Edit before: Chip Voice, SID Voice, Sync Buzzer, FM Voice,
            // then Chipdrum and Digidrum, then DMA (an STE); the current one is marked. Not in the Player view.
            int current = -1;
            items = generatorItems(current);
            for (size_t k = 0, plain = 0; k < items.size(); ++k)
                if (!items[k].separator && int(plain++) == current) items[k].marked = true;
            if (!ste()) {
                // The ST has no DMA sound: the entry stays in its place, greyed, so that the menu keeps the order
                // asked for (the GENERATOR button leaves it out).
                items.push_back(MenuItem::separatorItem());
                MenuItem dma = item(kFxNames[size_t(Generator::Dma)]);
                dma.disabled = true;
                dma.why = "STE only: set Computer to STE";
                items.push_back(std::move(dma));
            }
            gemui::pickOnlyWhile(items, stillFocused());
            // Then the windows of the sounds, from the Edit menu: Instruments, Samples, Patches. They are
            // STYM2149's, not the prototype's (rectOf "menuExtra").
            menuExtra_ = int(items.size());
            items.push_back(MenuItem::separatorItem());
            MenuItem ins = item("Instruments", keys_.text(Shortcut::Instruments));  // the window of the project's instruments
            ins.pick = [this] { ins_.show(); };
            items.push_back(std::move(ins));
            // Samples: Digidrum editor and STE DMA track, under one entry so that the menu does not
            // grow.
            MenuItem samples = item("Samples");
            MenuItem digi = item("Digidrums");
            digi.pick = [this] { digi_.show(); };
            samples.sub.push_back(std::move(digi));
            MenuItem dma = item("DMA (STE)");
            dma.pick = [this] { dma_.show(); };
            if (!ste()) {  // fourth DAW test, item 36, like the STE output chain
                dma.disabled = true;
                dma.why = "STE only: set Computer to STE";
            }
            samples.sub.push_back(std::move(dma));
            // The SAMPLE EDITOR (Indus, 22/11/2026 20:26): the slot edited last, either kind.
            MenuItem sed = item("Sample editor", keys_.text(Shortcut::SampleEditor));
            sed.pick = [this] { sampleEd_.show(); };
            samples.sub.push_back(std::move(sed));
            items.push_back(std::move(samples));
            MenuItem lib = item("Patches", keys_.text(Shortcut::Patches));
            lib.pick = [this] { lib_.show(); };
            items.push_back(std::move(lib));
            break;
        }
        case 5: {  // Windows (Indus, 04/11/2026 07:24), last
            // The open windows, the main one first, then the others in the alphabetical order of their titles in the
            // interface language (Indus, 02/12/2026), the track oscilloscopes last by track: a pick brings one
            // in front; the one in front is marked.
            const gemui::Widget* front = nullptr;
            for (const gemui::Widget* w : children())
                if (w->visible() && (w == &frame_ || dynamic_cast<const gemui::FloatWindow*>(w))) front = w;
            MenuItem main = item(title_.title());
            main.pick = [this] { frame_.toFront(); };
            main.marked = front == &frame_;
            items.push_back(std::move(main));
            // A separator between it and the others (Indus, 05/11/2026 09:24), when there are others.
            bool first = true;
            std::vector<gemui::FloatWindow*> shown = floatWindows();
            size_t named = 0;  // the windows before the oscilloscopes
            while (named < shown.size() &&
                   std::none_of(scopes_.begin(), scopes_.end(), [&](const auto& s) { return s.get() == shown[named]; }))
                ++named;
            sortWindowsMenu(shown, named);
            for (gemui::FloatWindow* f : shown) {
                // The Player view: Settings and Audio/MIDI settings.
                if (!f->isOpen() || (player() && f != &settings_ && f != &audio_)) continue;
                if (std::exchange(first, false)) items.push_back(MenuItem::separatorItem());
                MenuItem w = item(f->titleBar().title());
                w.pick = [f] { f->open(); };
                w.marked = front == f;
                items.push_back(std::move(w));
            }
            break;
        }
        case kProjectsMenu: {  // Projects, shown between File and Generators
            // A new project, the shown one closed; then the open projects, the shown one marked; then the next and the
            // previous one.
            MenuItem fresh = item("New project");
            fresh.pick = [this] { newTab(); };
            if (projectCount() >= kMaxProjects) {
                fresh.disabled = true;
                fresh.why = "16 projects open at most";
            }
            items.push_back(std::move(fresh));
            MenuItem close = item("Close project");
            close.pick = [this] { closeTab(); };
            const int n = projectCount();
            if (n <= 1) {
                close.disabled = true;
                close.why = "A single project is open";
            }
            items.push_back(std::move(close));
            // The shown project's header.
            MenuItem info = item("Project info...");
            info.pick = [this] { projectInfoBox(); };
            items.push_back(std::move(info));
            items.push_back(MenuItem::separatorItem());
            for (int i = 0; i < n; ++i) {
                MenuItem p = item(std::to_string(i + 1) + " " + projectName(i));
                p.raw = true;  // a file's name
                p.marked = i == projectIndex();
                p.pick = [this, i] { switchProject(i); };
                items.push_back(std::move(p));
            }
            items.push_back(MenuItem::separatorItem());
            MenuItem next = item("Next project"), prev = item("Previous project");
            next.pick = [this] { switchProject((projectIndex() + 1) % projectCount()); };
            prev.pick = [this] { switchProject((projectIndex() + projectCount() - 1) % projectCount()); };
            if (n <= 1) {
                next.disabled = prev.disabled = true;
                next.why = prev.why = "A single project is open";
            }
            items.push_back(std::move(next));
            items.push_back(std::move(prev));
            break;
        }
        case 4: {  // Options
            // The Zoom entry, removed (the size followed the window), is back (Indus, 20/11/2026 16:21 and
            // 17:05): 50 to 200 % in steps of 25, the window resized, or in full screen the desktop's pixels.
            // One entry for the prototype's Audio output and MIDI input: the standalone application sets both in the
            // same window (second DAW test, item 16).
            MenuItem devices = item("Audio/MIDI settings");
            if (host_.hasAudioSettings()) {
                devices.pick = [this] { audio_.show(); };  // drawn in GEM, JUCE's rows
            } else {
                devices.disabled = true;
                devices.why = "The host chooses the audio output and sends MIDI to the plugin";
            }
            items.push_back(std::move(devices));
            // Not in the Player's Mini view, which full screen leaves (Indus, 25/12/2026 10:21): never a zoom.
            if (const int now = host_.zoom(); now > 0 && !(player() && playerView_.mini())) {
                MenuItem zoom = item("Zoom");
                zoom.subMarks = true;
                zoom.subCur = -1;
                for (int p = 50; p <= 200; p += 25) {
                    MenuItem z = item(std::to_string(p) + " %");
                    z.raw = true;
                    if (p == now) zoom.subCur = int(zoom.sub.size());
                    z.pick = [this, p] { setZoom(p); };
                    // Too large: its desktop cannot hold the main window (Indus, 26/12/2026 19:04).
                    if (!zoomFits(p)) {
                        z.disabled = true;
                        z.why = "Too large for this screen";
                    }
                    zoom.sub.push_back(std::move(z));
                }
                // Out of full screen, greyed (Indus, 21/11/2026 04:10).
                if (!host_.fullScreen()) {
                    zoom.disabled = true;
                    zoom.why = "The zoom is chosen in full screen only";
                }
                items.push_back(std::move(zoom));
            }
            items.push_back(MenuItem::separatorItem());
            // The Player view: Audio/MIDI settings, View and Settings only, then Oscilloscope and Register
            // monitor as in Synth and Studio (Indus, 05/11/2026 17:37).
            const bool pv = player();
            // Always on top (Indus, 25/12/2026 10:27-10:46): under Audio/MIDI settings, between two lines; in
            // Mini only (15:54).
            if (pv && playerView_.mini()) {
                items.push_back(playerView_.onTopItem());
                items.push_back(MenuItem::separatorItem());
            }
            // Parts of the main window shown or hidden, a preference each, shown by default: the oscilloscope (twelfth
            // DAW test, item 149), the register monitor (Indus, 25/10/2026 21:53) and the Note line of
            // SYSTEM, its TP and Hz (26/10/2026 04:05). A check mark in front while shown, none while hidden,
            // and a pick switches it, without a submenu (Indus, 29/10/2026 18:31). One preference for the
            // three views: the Player view shows or hides the same oscilloscope and register monitor.
            auto shownEntry = [this, &item](const char* label, bool shown, const char* key) {
                MenuItem m = item(label);
                m.checkable = true;
                m.marked = shown;
                m.pick = [this, key, shown] {
                    host_.setPreference(key, shown ? "0" : "1");
                    this->layout();
                };
                return m;
            };
            if (pv && PlayerPanel::viewOf(host_) == 2) {
                // Mini (Indus, 24/12/2026 09:51, mock-up E): Audio settings, the views and Settings only.
            } else if (pv) {
                items.push_back(shownEntry("Oscilloscope", scopeShown(), "mainScope"));
                items.push_back(shownEntry("Spectrum analyser", PlayerView::spectrumShown(host_), "playerSpectrum"));
                items.push_back(shownEntry("Register monitor", regsShown(), "mainRegs"));
                items.push_back(MenuItem::separatorItem());
            } else {
                // MIDI learn: MIDI always comes from the host (or the inputs of the standalone application), the
                // entries are never greyed out (midiOff of the prototype: without Web MIDI access).
                MenuItem learn = item(learn_ ? "Stop MIDI learn" : "MIDI learn"), clear = item("Clear MIDI map");
                learn.pick = [this] { setMidiLearn(!learn_); };
                clear.pick = [this] { clearMidiMap(); };
                // The MIDI map window: the bindings, one per row.
                MenuItem map = item("MIDI map");
                map.pick = [this] { openMidiMap(); };
                items.push_back(std::move(learn));
                items.push_back(std::move(map));
                items.push_back(std::move(clear));
                // Every choice about a controller in one window (Indus, 12/12/2026 20:46): its grid, its file,
                // the Mackie surface, the LED feedback and the Launch keys, no longer in this menu nor the Session's.
                MenuItem ctl = item("Controllers...");
                ctl.pick = [this] { openControllers(); };
                items.push_back(std::move(ctl));
                items.push_back(MenuItem::separatorItem());
                items.push_back(shownEntry("Oscilloscope", scopeShown(), "mainScope"));
                items.push_back(shownEntry("Spectrum analyser", spectrumShown(), "mainSpectrum"));
                items.push_back(shownEntry("Register monitor", regsShown(), "mainRegs"));
                items.push_back(shownEntry("Note monitor", noteShown(), "mainNote"));
                // the MIDI monitor under Note
                items.push_back(shownEntry("MIDI monitor", midiShown(), "mainMidi"));
                // the piano of the main window
                items.push_back(shownEntry("Keyboard", keysShown(), "mainKeys"));
                // Full screen: F11 only, its menu entry gone since the maximise button of the window does
                // the same (Indus, 15/11/2026 12:47).
                // Sound engine, Keyboard layout, Note names, Renderer, Pixels and Tooltips
                // left the menu for the Settings window (Indus, 25/10/2026 19:33), then
                // VBL frequency (26/10/2026 04:03), then Information demo (29/10/2026 10:54).
                menuExtra_ = int(items.size());
                items.push_back(MenuItem::separatorItem());
            }
            // View (Indus, 02/11/2026 10:43-10:57): Synth or Studio, the one shown checked, above
            // Settings so that the entries before keep their places; then Player (Indus, 04/11/2026 08:19-08:21).
            // The compact Synth view, above View; the Player view's too, no longer a check box in its window
            // (Indus, 19/12/2026 18:10, one way in both).
            // The Player view: Player view > Normal, Compact or Mini, without the keys of the Player.
            if (pv) {
                items.push_back(playerView_.viewMenu("Player view", false));
            } else if (synth()) {
                MenuItem compact = item("Compact view");
                compact.checkable = true;
                compact.marked = pv ? compactPlayer() : compactSynth();
                compact.pick = [this, pv] {
                    if (pv) playerView_.toggleCompact();
                    else toggleCompactSynth();
                };
                items.push_back(std::move(compact));
            }
            // STYM2149 Synth: one view, no entry.
            if (!host_.synthApp()) {
                MenuItem view = item("View");
                // Studio, Synth, Player (Indus, 22/11/2026 18:24).
                view.sub.push_back(item("Studio"));
                view.sub.push_back(item("Synth"));
                view.sub.push_back(item("Player"));
                view.sub[0].pick = [this] { chooseView(plugin::kViewStudio); };
                view.sub[1].pick = [this] { chooseView(plugin::kViewSynth); };
                view.sub[2].pick = [this] { chooseView(plugin::kViewPlayer); };
                view.subMarks = true;
                view.subCur = player() ? 2 : synth() ? 1 : 0;
                items.push_back(std::move(view));
            }
            // Target format: the tracker the Studio view's Song is written for.
            if (!pv && !synth()) {
                MenuItem tf = item("Target format");
                for (int k = 0; k < plugin::kTargetFormats; ++k) {
                    MenuItem e = item(std::string(plugin::targetName(plugin::TargetFormat(k))).c_str());
                    e.pick = [this, k] { chooseTarget(plugin::TargetFormat(k)); };
                    tf.sub.push_back(std::move(e));
                }
                tf.subMarks = true;
                tf.subCur = int(plugin::targetOf(extras_));
                items.push_back(std::move(tf));
            }
            MenuItem settings = item("Settings...");
            settings.pick = [this] { settings_.show(); };
            items.push_back(std::move(settings));
            break;
        }
        default: break;
        }
        return items;
    };
    // MIDI learn: in learn mode, a menu entry arms itself rather than acting; runMidiCommand builds the menus
    // as they are.
    menuBuild_ = std::move(menu_.onTitle);
    menu_.onTitle = [this](int title) {
        std::vector<MenuItem> items = menuBuild_(title);
        if (learn_) learnMenus(items, "menu:" + std::to_string(title));
        return items;
    };
}

// Pop-up menu of a control, opened under it. `checked`: the entry marked, -1 for none, gemui::kNoMarks for a menu
// without marks. The anchor is remembered for rectOf("shapeMenu").
void MainWindow::popup(gemui::Widget& anchor, std::vector<MenuItem> items, int checked, bool columns) {
    popupAnchor_ = &anchor;
    const auto* button = dynamic_cast<const gemui::Button*>(&anchor);  // a GEM pop-up button
    // A long list, such as the 48 or 64 tracks, wraps into columns rather than leave the desktop.
    columns = columns || items.size() > 32;
    gemui::MenuList::open(desk_, std::move(items), checked, anchor.box(), false, columns, button && button->popup());
}

// The host can focus another track while the menu is open (Focus Track automated, MIDI CC 84, a state set again): the
// entries would then write into that track.
void MainWindow::trackPopup(gemui::Widget& anchor, std::vector<MenuItem> items, int checked, bool columns) {
    gemui::pickOnlyWhile(items, stillFocused());
    popup(anchor, std::move(items), checked, columns);
}

std::function<bool()> MainWindow::stillFocused() const {
    return [this, t = cur_] { return cur_ == t; };
}

void MainWindow::openMenu(int title) { menu_.openTitle(title); }

// The fixed windows in the Windows menu's order, then the track oscilloscopes created so far.
std::vector<gemui::FloatWindow*> MainWindow::floatWindows() noexcept {
    std::vector<gemui::FloatWindow*> out = {&seq_,      &tracker_, &arrange_, &session_, &song_,    &mix_,     &arp_,  &orn_,   &lib_,
                                            &kit_,      &masterFx_, &trackFx_, &ins_,  &digi_,  &dma_,  &sampleEd_,
                                            &recWin_,   &ymWin_,   &curveWin_, &kbdWin_, &settings_, &audio_, &help_};
    // The Polymetry window and the Euclidean generator, left out of the Windows menu until then (Indus, 02/12/2026);
    // the generator exists only once opened.
    out.push_back(&poly_);
    if (gemui::FloatWindow* e = seq_.euclidWindow()) out.push_back(e);
    for (const auto& w : scopes_)
        if (w) out.push_back(w.get());
    return out;
}

void MainWindow::setTipLanguage(std::string_view id) { langs_.setTip(host_, id); }

void MainWindow::setUiLanguage(std::string_view id) {
    langs_.setUi(host_, id);
    relayoutLanguage();
}

// Every text measured again in the new language: the menu bar, the help window, the main window and the floating
// windows (refresh lays them out), the open menus closed; then everything repainted.
void MainWindow::relayoutLanguage() {
    desk_.closePopups();
    menu_.layout();
    help_.relayout();
    refresh();
    desk_.invalidateAll();
}

void MainWindow::openLanguagesFolder() {
    if (!Languages::openFolder(host_)) showMessage("The Languages folder cannot be opened");
}

// ------------------------------------------------------------------------------------------- reading from the host
// Small getters over values_ and extras_ (the copies of the host's state), the preferences that show or hide parts
// of the window, set() (one parameter = one host gesture) and tick().

// Small readers of the copies values_ and extras_: pv gives a value in the units of the parameter table, iv the same
// as an integer (index of a choice); the Track forms read the focused track (cur_).
int MainWindow::iv(Global g) const noexcept { return plugin::intValue(values_, g); }
std::string MainWindow::clockState() const {
    if (iv(Global::ArpClock) != 1) return {};
    return kClockStates[size_t(clockRun_ < 0 ? 0 : clockRun_ ? 2 : 1)];
}

ymengine::SeqClock MainWindow::seqClock() const noexcept {
    return plugin::seqClockOf(values_, extras_.global.seqClock);
}
int MainWindow::iv(Track f) const noexcept { return plugin::intValue(values_, cur_, f); }
int MainWindow::iv(int track, Track f) const noexcept { return plugin::intValue(values_, track, f); }
bool MainWindow::mode3() const noexcept { return !ymengine::studioMode(plugin::voiceMode(values_)); }  // 3ch, 2x3ch
// LEDs shown: those of the studio mode; in the Authentic modes, 16, or the tracks rounded up to 32, 48 or 64 from
// 5 chips.
int MainWindow::ledsShown() const noexcept {
    const int studio = studioTracks();
    return studio > 0 ? studio : std::max(16, (voices() + 15) / 16 * 16);
}
int MainWindow::studioTracks() const noexcept {
    const auto m = plugin::voiceMode(values_);
    return ymengine::studioMode(m) ? ymengine::studioTracks(m) : 0;
}
// The SOURCE controls drawn greyed (opacity < 1) now, for the visual tests.
std::vector<const gemui::Widget*> MainWindow::greyedSource() const {
    std::vector<const gemui::Widget*> out;
    for (const gemui::Widget* w : std::initializer_list<const gemui::Widget*>{
             &labSrc_, &srcSel_, &labNoise_, &labNp_, &np_, &npv_, &labAtkNoise_, &atkNoise_, &atkNoisev_, &labVol_,
             &vol_, &volv_, &labVm_, &vmSel_})
        if (w->opacity() < 1) out.push_back(w);
    return out;
}
// The shown controls greyed inside a dimmed frame (ADSR, ADSR ENVELOPE, PITCH, ENVELOPE), for the visual tests.
std::vector<const gemui::Widget*> MainWindow::greyedInert() const {
    std::vector<const gemui::Widget*> out;
    for (const gemui::Widget* f : std::initializer_list<const gemui::Widget*>{&adsrFs_, &curveFs_, &vibFs_, &envFs_})
        if (f->opacity() < 1)
            for (const gemui::Widget* w : f->children())
                if (w->showing() && w->opacity() < 1) out.push_back(w);
    return out;
}
int MainWindow::srcIndex() const noexcept {
    // Inverse of the Source menu's mapping (kSrcNames): tone + 2 × noise - 1 with the fixed volume, + 3 with the
    // envelope; neither tone nor noise with the fixed volume gives -1 (Off).
    const int bits = (iv(Track::Tone) != 0 ? 1 : 0) | (iv(Track::Noise) != 0 ? 2 : 0);
    if (iv(Track::VolMode) != 0) return bits + 3;
    return bits - 1;
}
int MainWindow::chips() const noexcept { return std::max(1, plugin::chipCount(plugin::voiceMode(values_))); }
int MainWindow::voices() const noexcept { return plugin::trackCount(values_); }
bool MainWindow::ste() const noexcept {
    if (const int c = playerComputer(); c >= 0) return c > 0;  // the Player view's own
    return plugin::steMachine(values_) > 0;
}

const plugin::ParamValues& MainWindow::values() const noexcept {
    const int c = playerComputer();
    if (c < 0) return values_;
    viewValues_ = values_;
    viewValues_[size_t(plugin::paramIndex(Global::Computer))] = float(c);
    plugin::clockFollowsComputer(viewValues_, 0);
    return viewValues_;
}
int MainWindow::steCount() const noexcept { return plugin::steCount(values_); }
int MainWindow::steMask() const noexcept { return plugin::steMachine(values_); }

int MainWindow::machines() const { return std::max(1, ymengine::chipsOf(plugin::voiceMode(values_))); }

int MainWindow::machine() const {
    // The Player view plays machine 1's settings (playerValues, playerOutputChain): its rows set those, whatever track
    // of a Multi-PSG project is current (Indus, 24/12/2026 03:25, Raw picked in Output chain did nothing, the
    // chain of PSG 2 written).
    if (machines() <= 1 || player()) return 0;
    if (machine_ >= 0 && machineTrack_ == cur_) return std::min(machine_, machines() - 1);
    const ymengine::TrackRole r = ymengine::trackRole(plugin::voiceMode(values_), plugin::steMachine(values_), cur_);
    return std::max(0, r.chip);
}

void MainWindow::setMachine(int chip) {
    machine_ = std::clamp(chip, 0, ymengine::kMaxChips - 1);
    machineTrack_ = cur_;
}
bool MainWindow::scopeShown() const { return host_.prefOn("mainScope", true); }
bool MainWindow::spectrumShown() const { return host_.prefOn("mainSpectrum", false); }
bool MainWindow::regsShown() const { return host_.prefOn("mainRegs", true); }
bool MainWindow::keysShown() const { return host_.prefOn("mainKeys", true); }  // shown by default
// The Player view has neither Main / Track nor Merge (Indus, 04/11/2026 20:29): the main output, mono when
// Computer is ST and in two halves, left and right, when it is STE (20:30).
bool MainWindow::scopeTrack() const { return !player() && host_.preference("scopeSource", "main") == "track"; }
bool MainWindow::scopeMerged() const { return !player() && host_.prefOn("scopeMerge", false); }
// Whether the oscilloscope's source can carry two channels (Merge is offered only then); the Player view follows the
// machine of the tune (STE: stereo DMA).
// The YM voices in ABC or ACB make it stereo on the ST too (Indus, 06/12/2026 05:24): the Player view's
// Stereo, the Mixer's YM button in the Studio.
bool MainWindow::scopeStereo() const {
    if (player()) return ste() || playerView_.stereoOut().first > 0;
    // As the Mixer draws them: the main output is mono on the ST in 3 channels (its YM in Mono), a track is stereo
    // only when it plays a stereo DMA sample.
    if (!scopeTrack()) return mix_.stereoOut();
    return plugin::effectiveGenerator(values_, cur_) == ymengine::Generator::Dma &&
           extras_.dma.slots[size_t(dmaSlot(cur_))].stereo;
}

// Source and Merge buttons from the preferences, then the trace redrawn from the last engine status (scopeFeed_).
void MainWindow::refreshScope() {
    const bool track = scopeTrack(), merged = scopeMerged();
    if (scopeSrc_.text() != (track ? "Track" : "Main")) scopeSrc_.setText(track ? "Track" : "Main");
    scopeSrc_.setOn(!track);  // checked: the main output
    scopeMerge_.setOn(merged);
    // Merge greyed for a mono source, nothing to merge (Indus, 29/10/2026 13:59). A stereo source is drawn in two
    // halves whatever it plays, unless Merge is on (Indus, 29/10/2026 20:03).
    const bool stereo = scopeStereo();
    if (scopeMerge_.enabledFlag() != stereo) scopeMerge_.setEnabled(stereo);
    labScopeMerge_.setDim(!stereo);
    scope_.setMerge(merged);
    scope_.setStereo(stereo);
    if (!scopeFeed_) return;
    const plugin::EngineStatus& t = *scopeFeed_;
    if (track)  // the track's oscilloscope of the Mixer: 128 points at 6 kHz, no trigger
        scope_.setSamples(t.trackScope[size_t(cur_)], t.trackSide[size_t(cur_)], Scope::kTrackGain, false);
    else if (player())  // the Player view: the main output, or the DMA sound alone
        playerView_.feedScope(scope_, t);
    else
        scope_.setSamples(t.scope, t.scopeSide, Scope::kMainGain, true);
}
bool MainWindow::noteShown() const { return host_.prefOn("mainNote", true); }
bool MainWindow::midiShown() const { return host_.prefOn("mainMidi", true); }
bool MainWindow::infoDemoShown() const { return host_.prefOn("infoDemo", true); }

bool MainWindow::monoDesktop() const { return !colorMode(host_); }

// Settings > Look (Indus, 15/11/2026 12:23): the ST's GEM (the default) or the colour GEM of the Falcon.
bool MainWindow::applyLook() {
    return applyLookPreference(host_);
}

int MainWindow::midiLines() const {
    // One of the choices or a Custom number; anything else, the default.
    const std::string v = host_.preference("midiLines", std::to_string(MidiLog::kKeptDefault));
    int n = 0;
    const auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
    if (ec != std::errc() || end != v.data() + v.size() || n < MidiLog::kKeptMin || n > MidiLog::kKeptMax)
        return MidiLog::kKeptDefault;
    return n;
}
bool MainWindow::dmaTrack(int track) const noexcept {
    return plugin::dmaTrack(plugin::voiceMode(values_), steMask(), track);
}
bool MainWindow::velocitySubtracts(int track) const noexcept {
    const Generator g = plugin::effectiveGenerator(values_, track);
    return ymengine::stepVolSubtracts(extras_.global.volSubtract, extras_.seq.tracks[size_t(track)].stepVol) &&
           mode3() && !dmaTrack(track) && g != Generator::Digidrum && g != Generator::Chipdrum;
}
int MainWindow::velocityVol(int track, int velocity) const noexcept {
    return ymengine::velocityVol(velocity, velocitySubtracts(track));
}
int MainWindow::dmaSlot(int track) const noexcept {
    // Slot played by a DMA track: its own, otherwise its rank.
    const int own = extras_.tracks[size_t(std::clamp(track, 0, plugin::kTracks - 1))].patch.dmaSlot;
    if (own >= 0) return std::min(own, ymengine::kDmaSlotsMax - 1);
    return mode3() ? std::max(0, ymengine::trackRole(plugin::voiceMode(values_), steMask(), track).dmaRank()) & 7
                   : track & 7;
}
int MainWindow::digiPad(int track, int pad) const noexcept {
    const auto& pads = extras_.tracks[size_t(std::clamp(track, 0, plugin::kTracks - 1))].patch.digiPads;
    return pads[size_t(std::clamp(pad, 0, ymengine::kDigidrumPads - 1))];
}
int MainWindow::generator() const noexcept { return int(plugin::effectiveGenerator(values_, cur_)); }
bool MainWindow::drumTrack() const noexcept {
    const int g = generator();
    return g == int(Generator::Digidrum) || g == int(Generator::Chipdrum);
}
std::string MainWindow::keyLayout() const {
    const std::string l = host_.preference("kbdLayout", "auto");
    if (l == "qwerty" || l == "azerty" || l == "qwertz") return l;
    const std::string sys = host_.keyboardLayout();
    return sys == "azerty" || sys == "qwertz" ? sys : "qwerty";
}
bool MainWindow::chipdrumTrack() const noexcept { return generator() == int(Generator::Chipdrum); }
bool MainWindow::adsrChip() const noexcept {
    return (mode3() && generator() != int(Generator::Dma)) || iv(Track::AdsrMode) == 1;  // DMA: ADSR of the track
}
double MainWindow::msPerTick() const noexcept {
    // Length of one replay tick in ms at the chosen rate (Settings > VBL frequency), on average where the
    // replay plays n of m VBL frames (Settings > Frames played).
    return 1e6 / (double(plugin::vblMilliHz(values_)) * extras().global.framesRatio());
}

// Writes one parameter (plain value, index of the parameter table). Outside a slider drag, the value is a whole
// gesture of its own; during a drag, the gesture of each parameter stays open until bindSlider's onGestureEnd closes
// them all. The copy values_ takes back the value the host now holds, then the screen follows at once.
void MainWindow::set(int index, float plain) {
    if (probe_.on) {  // a slider moved by MIDI learn: the parameter it writes
        ++probe_.count;
        probe_.index = index;
        probe_.plain = plain;
    }
    if (dragging_ || holdGestures_) {
        if (std::find(gestures_.begin(), gestures_.end(), index) == gestures_.end()) {
            gestures_.push_back(index);
            host_.beginGesture(index);
        }
        host_.setParam(index, plain);
    } else {
        host_.beginGesture(index);
        host_.setParam(index, plain);
        host_.endGesture(index);
    }
    values_[size_t(index)] = host_.param(index);
    // Setting of the focused track: one undo step (pushCur of the prototype's handlers).
    if (index >= plugin::kGlobalParams) {
        const int rel = index - plugin::kGlobalParams;
        if (rel / plugin::kTrackParams == cur_ && chanField(Track(rel % plugin::kTrackParams))) pushCur();
        if (chanField(Track(rel % plugin::kTrackParams)) && !holdSync_) syncInstrument(rel / plugin::kTrackParams, index);
    }
    refresh();
}

// Called by the host at its frame rate (StymEditor: 30 Hz) on the message thread, with a time in ms. Nothing notifies
// the window: each tick compares every parameter with its copy, whatever changed it (host automation, a MIDI CC...),
// and the non-automatable state by its version number. Then it drains the host's queues of notes and learned MIDI
// messages (at most 256 each per tick), refreshes the register monitor every 120 ms (the prototype's interval),
// collects a finished export and runs the desktop's timers.
void MainWindow::tick(double nowMs) {
    nowMs_ = nowMs;
    sendPlayerComputer();  // the view's Computer, when the view changes
    if (knobBadge_.visible() && nowMs >= knobBadgeUntil_) knobBadge_.setVisible(false);
    tickKnobFollow();
    if ((!autoTake_.empty() || autoTakeUndo_) && !(seq_.recording() && seq_.playing())) {  // the take over
        autoTake_.clear();
        autoTakeUndo_ = false;
    }
    tickAutosave(nowMs);
    // The compact view grows for a larger window opened on it, and back.
    // A window opened low on it (its place from the full view) is brought up whole.
    // The room for a window: the Modulation window cut to it, or whole again.
    if (const int room = windowRoom(); !first_ && room != roomSeen_) {
        roomSeen_ = room;
        if (orn_.isOpen()) orn_.fitRoom();
    }
    if (!first_ && compactDesk_ && !host_.fullScreen()) {
        if (const gemui::Point d = wantedDesk(); d.x != deskW_ || d.y != deskH_) fitDesk();
        for (gemui::Widget* c : children())
            if (auto* f = dynamic_cast<gemui::FloatWindow*>(c); f && f->visible()) f->keepOnDesktop();
    }
    // A state restored by the host (a DAW's project or preset): the open windows' Cancel would bring back the old one.
    if (const uint64_t loads = host_.stateLoads(); loads != stateLoadsSeen_) {
        if (!first_) {
            // A state restored by the host: its undo would write the old project into this one (review 26/11, 47).
            host_.session().undo.clear();
            projectReplaced();
        }
        stateLoadsSeen_ = loads;
    }
    // Interface language changed by another editor of the process: its choice, and the windows laid out in it.
    if (langs_.followUi(host_)) relayoutLanguage();
    bool changed = first_;
    // The Song's automation curves while it plays (Indus, 26/11/2026 05:52): the windows show each parameter
    // at the value played; the host keeps its own, which the undo steps hold (undoEntryLike reads the host).
    const plugin::EngineStatus* status = host_.engineStatus();  // read once: it is taken from the host's queue
    if (status) playedSeq_ = status->seq;
    curvesShown(automated_);
    size_t a = 0;
    for (int i = 0; i < plugin::kParamCount; ++i) {
        float v = host_.param(i);
        while (a < automated_.size() && automated_[a].first < i) ++a;
        if (a < automated_.size() && automated_[a].first == i) v = automated_[a].second;
        if (v != values_[size_t(i)]) {
            values_[size_t(i)] = v;
            changed = true;
        }
    }
    if (host_.extrasVersion() != extrasVersion_) {
        extrasVersion_ = host_.extrasVersion();
        extras_ = std::move(*onHeap([&] { return host_.extras(); }));
        changed = true;
    }
    const std::string midi = "MIDI: " + host_.midiStatus();
    if (midi != midiText_) {
        midiText_ = midi;
        menu_.setIndicator(midiIndicator_, midi, false);
    }
    if (changed) {
        first_ = false;
        refresh();
        // The project's MIDI map: another project loaded, an undo.
        if (extras_.midiMap != projMidiText_ || midiFirstSeen_ != extras_.midiFirst) {
            midiFirstSeen_ = extras_.midiFirst;
            rebuildMidi();
        }
    }
    if (status) refreshEngineStatus(*status);
    syncWindowButtons();  // a window closed or opened by its own box, a key or a menu
    // The user's controllers read again when one of their files changed, looked at every 2 s.
    if (nowMs_ - controllersAt_ >= 2000 || nowMs_ < controllersAt_) {
        controllersAt_ = nowMs_;
        std::string seen;
        const std::vector<ControllerFiles> files = readControllerFiles(seen);
        // Parsed only when a file changed (OU15): the same texts give the same controllers and errors.
        if (seen != controllersSeen_) {
            std::vector<std::pair<std::string, std::string>> errors;
            std::vector<plugin::ControllerDef> user = parseControllerFiles(files, errors);
            controllersSeen_ = std::move(seen);
            controllerErrors_ = std::move(errors);
            controllers_ = plugin::mergeControllers(std::move(user));
            session_.controllersChanged();
        }
    }
    session_.tickGrid();  // the grid controller of the Session view
    scout_.tick();        // the ports scouted
    // The grid's frame moved: the lights of its strips ("@f") sent again for their new tracks.
    if (const int ft = session_.frameTrack(0); ft != frameTrackSeen_) {
        frameTrackSeen_ = ft;
        for (plugin::MidiFollow& f : midiFollow_) f.sent = -1;
    }
    surface_.tick();      // the Mixer's Mackie Control surface
    surfaceXt_.tick();    // its extender
    std::array<uint8_t, 3> note{};
    for (int i = 0; i < 256 && host_.hostNote(note); ++i) hostNote(note);
    hostLiveTick();  // the host's notes shown live, after the step played was read
    std::string notePort;
    for (int i = 0; i < 256 && host_.portMidi(notePort, note); ++i) portMessage(note, notePort);
    for (int i = 0; i < 256 && host_.learnMidi(note); ++i) learnMessage(note);
    // MIDI learn: the capture closed again once the LSB of a CC just learned had its chance, the values sent
    // back to the controller.
    if (learnSettle_ > 0 && --learnSettle_ == 0) pushCapture();
    sendMidiFeedback();
    if (!midiShow_.empty() && nowMs_ >= midiShowUntil_) {  // the MIDI map's frame gone after its 2 s
        midiShow_.clear();
        repaint();
    }
    // MIDI monitor: kept while hidden, shown again as it is.
    const bool latin = host_.prefOn("noteNames", false);
    plugin::MonitorMessage message{};
    const double stamp =
        std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::vector<uint8_t> sysEx;  // a SysEx's bytes kept whole
    for (int i = 0; i < 256 && host_.monitorMidi(message, sysEx); ++i)
        midiLog_.push(midiLine(message, latin), stamp, sysEx, message[0] == 0xF0 ? plugin::sysExLength(message) : 0);
    midiClear_.setEnabled(!midiLog_.empty());
    if (nowMs - lastRegs_ >= 120) {
        lastRegs_ = nowMs;
        refreshRegisters();
    }
    kbdWin_.followLayout();
    recWin_.poll();
    audio_.poll();  // the devices plugged or unplugged
    ymWin_.poll();
    playerView_.poll();
    // The YM voices of a tune played in stereo (Indus, 06/12/2026 05:03): in the Player view, its Stereo;
    // in the Studio, the Mixer's YM Mono/ABC/ACB of the Master, or of the first PSG.
    {
        std::pair<int, int> st{0, 0};
        if (playerView_.active()) st = playerView_.stereoOut();
        else if (!ymengine::studioMode(ymengine::VoiceMode(iv(plugin::Global::VoiceMode))) &&
                 extras_.global.ymStereo[0] != 0)
            st = {int(extras_.global.ymWidth[0]), extras_.global.ymStereo[0] == 2 ? 1 : 0};
        if (st != ymStereoSent_) {
            ymStereoSent_ = st;
            host_.ymStereo(st.first, st.second);
        }
    }
    if (job_.poll()) desk_.setBusy(job_.running());
    lengthJob_.poll();  // a saved file's length
    tickTarget(nowMs);  // export finished: its alert is open, or the next job runs
    desk_.tick(nowMs);
}

// ------------------------------------------------------------------------------------------- update
// refresh(): the state pushed into every control; layout() and layoutHome(): the places of the rows; the live
// engine status, the register monitor and the chip conformity alert.

// Instrument of a track: the slot + 1 it last loaded or stored, 0 none (or the slot was cleared since).
int MainWindow::trackInstrument(int track) const {
    const int n = extras_.trackInstruments[size_t(std::clamp(track, 0, plugin::kTracks - 1))];
    return n >= 1 && n <= plugin::kInstruments && extras_.instruments[size_t(n - 1)].used ? n : 0;
}

void MainWindow::syncInstrument(int track, int index) {
    const int n = trackInstrument(track);
    if (!n) return;
    const plugin::Instrument& was = extras_.instruments[size_t(n - 1)];
    // One setting moved: that setting alone, the track's others not always the instrument's (Indus, 26/12/2026
    // 19:24: Frost Moon's track A pushed up in the Mixer, its Hat took the track's flat volume table and beeped on).
    plugin::Instrument now = index >= 0 ? plugin::instrumentWithSetting(was, Track((index - plugin::kGlobalParams) % plugin::kTrackParams), values_[size_t(index)])
                                        : plugin::captureInstrument(was.name, projectValues(), extras_, track);
    now.name = was.name;
    // The Level is the mix's, not the sound's: the instrument keeps its own (Indus, 27/11/2026 12:52).
    now.level = was.level;
    if (now == was) return;
    host_.editExtras([n, &now](plugin::NonParamState& s) { s.instruments[size_t(n - 1)] = std::move(now); });
    pullExtras();
}

int MainWindow::writeIns(int track) const {
    return host_.prefOn("insWrite", false) ? trackInstrument(track) : 0;
}

void MainWindow::wireInstrument(gemui::Button& num, NameField& name, const int& nameTrack) {
    num.onClick = [this, &num] { instrumentMenu(num); };
    name.onChange = [&name] {  // 16 characters at most, as the Instruments window takes them
        if (name.text().size() > plugin::kInstrumentNameMax)
            name.setText(name.text().substr(0, plugin::kInstrumentNameMax));
    };
    name.onEnter = [this] { desk_.setKeyFocus(nullptr); };  // the field left: onCommit
    name.onCommit = [this, &name, &nameTrack] { commitInstrumentName(name, nameTrack); };
}

void MainWindow::showInstrumentNumber(gemui::Button& num, int track) const {
    // The track's instrument: its number, or -- when the track has none (or its slot was cleared). track -1: the
    // focused one.
    const int n = trackInstrument(track >= 0 ? track : cur_);
    num.setText(n ? std::to_string(n) : "--");  // in decimal, 1 to 127
    num.setRaw(true);
}

void MainWindow::showInstrument(gemui::Button& num, gemui::TextField& name, int& nameTrack) const {
    // The number, and the name unless it is being typed.
    showInstrumentNumber(num);
    const int n = trackInstrument(cur_);
    if (desk_.keyFocus() != &name) {
        const plugin::Instrument* ins = n ? &extras_.instruments[size_t(n - 1)] : nullptr;
        name.setText(ins ? plugin::instrumentLabel(*ins, n - 1) : "");
        nameTrack = cur_;
    }
}

// the family of a generator, the instruments a track can load: 0 the YM voices (Chip, Sync Buzzer, SID, FM), 1
// the Chipdrums, 2 the Digidrums, 3 the DMA.
int MainWindow::generatorFamily(ymengine::Generator g) {
    switch (g) {
    case ymengine::Generator::Chipdrum: return 1;
    case ymengine::Generator::Digidrum: return 2;
    case ymengine::Generator::Dma: return 3;
    default: return 0;
    }
}

void MainWindow::instrumentMenu(gemui::Button& anchor, int track) {
    // The slots in use (127 slots, up to 255; the empty ones left out): one picked loads into the
    // track (Load into channel, one undo step), the track's one marked; then the Instruments window.
    // an instrument of another family than the track's generator is greyed (YM voices: Chip, Sync, SID, FM;
    // Chipdrums; Digidrums; DMA), its tooltip naming what the track plays.
    // (Indus, 25/11/2026 09:12, items 10 and 11): the track is the one the window edits, -1 the focused one:
    // the Piano Roll's, the Tracker's column, or the Digidrum track merged into it when the cursor is on a hit.
    const int t = track >= 0 && track < plugin::kTracks ? track : cur_;
    std::vector<MenuItem> items;
    const int cur = trackInstrument(t);
    const int family = generatorFamily(plugin::effectiveGenerator(values_, t));
    static constexpr std::array<const char*, 4> kFamilyWhy = {
        "This track plays Chip, Sync, SID and FM instruments", "This track plays Chipdrum instruments",
        "This track plays Digidrum instruments", "This track plays DMA instruments"};
    int checked = -1;
    for (int k = 0; k < plugin::kInstruments; ++k) {
        const plugin::Instrument& ins = extras_.instruments[size_t(k)];
        if (!ins.used) continue;
        if (k + 1 == cur) checked = int(items.size());
        MenuItem m;
        m.label = std::to_string(k + 1) + " " + plugin::instrumentLabel(ins, k);
        m.raw = !ins.name.empty();  // a name the user gave
        if (generatorFamily(ins.patch.generator) != family) {
            m.disabled = true;
            m.why = kFamilyWhy[size_t(family)];
        }
        m.pick = [this, k, t] { ins_.loadIntoChannel(k, t); };
        items.push_back(std::move(m));
    }
    if (items.empty()) {
        MenuItem m;
        m.label = "No instrument yet";
        m.disabled = true;
        m.why = "Type a name here, or click an empty slot of the Instruments window";
        items.push_back(std::move(m));
    }
    items.push_back(MenuItem::separatorItem());
    MenuItem open;
    open.label = "Instruments...";
    open.pick = [this] { ins_.show(); };
    items.push_back(std::move(open));
    trackPopup(anchor, std::move(items), checked, true);
}

void MainWindow::commitInstrumentName(const gemui::TextField& field, int track) {
    // The name typed in the GENERATOR frame or the Modulation window renames the track's instrument;
    // without one, the track's sound is stored in the first free slot under this name, which becomes the track's
    // instrument. An empty name, or the one shown, changes nothing.
    const std::string name = plugin::cleanInstrumentName(field.text());
    const int t = track, n = trackInstrument(t);
    if (!name.empty() && n) {
        if (name != plugin::instrumentLabel(extras_.instruments[size_t(n - 1)], n - 1))
            host_.editExtras([n, &name](plugin::NonParamState& s) { s.instruments[size_t(n - 1)].name = name; });
    } else if (!name.empty()) {
        // The first free slot among those of the project.
        const int count = slotCount(plugin::SlotKind::Instruments);
        int k = 0;
        while (k < count && extras_.instruments[size_t(k)].used) ++k;
        if (k == count) {
            showMessage("The " + std::to_string(count) +
                        " instruments are in use: clear one in the Instruments window, or raise their number in "
                        "Settings.");
        } else {
            plugin::Instrument ins = plugin::captureInstrument(name, projectValues(), extras_, t);
            host_.editExtras([k, t, &ins](plugin::NonParamState& s) {
                s.instruments[size_t(k)] = std::move(ins);
                s.trackInstruments[size_t(t)] = uint16_t(k + 1);
            });
        }
    }
    pullExtras();  // the field shows the name kept
}

// Name of a track in its tab: in 3-channel mode, the chip's voice or DMA1 to DMA8 (beyond: the number of an unused
// tab); in 16 to 64 ch, the name the user gave it, otherwise its number.
std::vector<MenuItem> MainWindow::trackItems() {
    std::vector<MenuItem> items;
    for (int t = 0; t < voices(); ++t) {
        MenuItem e;
        const int g = std::clamp(int(plugin::effectiveGenerator(values_, t)), 0, int(kFxNames.size()) - 1);
        e.label = trackName(t) + " [" + kFxNames[size_t(g)] + "]";
        e.raw = true;
        e.pick = [this, t] { focusTrack(t); };
        items.push_back(std::move(e));
    }
    return items;
}

std::string MainWindow::projectTitled(const std::string& name, const std::string& rest, int width) const {
    std::string title = extras_.tags.title;
    while (!title.empty() && (title.back() == ' ' || static_cast<unsigned char>(title.back()) < 0x20)) title.pop_back();
    size_t lead = 0;
    while (lead < title.size() && (title[lead] == ' ' || static_cast<unsigned char>(title[lead]) < 0x20)) ++lead;
    title.erase(0, lead);
    if (title.empty()) return name + rest;
    const double room = double(width) - 2 * gemui::TitleBar::kBox - 32;
    auto fits = [&](const std::string& t) { return gemui::Font::width(name + " - " + t + rest, 16) <= room; };
    if (!fits(title)) {
        // Cut on a character's first byte, never inside a UTF-8 sequence.
        while (!title.empty() && !fits(title + "...")) {
            title.pop_back();
            while (!title.empty() && (static_cast<unsigned char>(title.back()) & 0xC0) == 0x80) title.pop_back();
            if (!title.empty() && static_cast<unsigned char>(title.back()) >= 0xC0) title.pop_back();
        }
        while (!title.empty() && title.back() == ' ') title.pop_back();
        if (title.empty()) return name + rest;
        title += "...";
    }
    return name + " - " + title + rest;
}

// Short name of a track: the chip voice in the 3-channel modes (A1, Digi1, DMA1-1...), otherwise the user's name or
// the track's number.
std::string MainWindow::trackName(int i) const {
    if (mode3()) {
        // A1... Digi1, DMA1-1...
        const std::string n = plugin::authenticTrackName(plugin::voiceMode(values_), steMask(), i);
        return n.empty() ? std::to_string(i + 1) : n;
    }
    const std::string& n = extras_.trackNames[size_t(i)];
    return n.empty() ? std::to_string(i + 1) : n;
}

bool MainWindow::trackNamed(int i) const { return !mode3() && !extras_.trackNames[size_t(i)].empty(); }

bool MainWindow::trackTint(int track, gemui::Color& c) const {
    if (track < 0 || track >= plugin::kTracks || !gemui::falconLook()) return false;
    const int k = extras_.trackColors[size_t(track)];
    if (k == 0) return false;
    c = trackColor(k);
    return true;
}

void MainWindow::setTrackColor(int track, int index) {
    if (track < 0 || track >= plugin::kTracks) return;
    const auto k = uint8_t(std::clamp(index, 0, plugin::kTrackColors));
    if (extras_.trackColors[size_t(track)] == k) return;
    host_.editExtras([track, k](plugin::NonParamState& s) { s.trackColors[size_t(track)] = k; });
}

gemui::MenuItem MainWindow::trackColorItem(int track) {
    const int cur = extras_.trackColors[size_t(std::clamp(track, 0, plugin::kTracks - 1))];
    return colorMenu(cur, [this, track](int k) { setTrackColor(track, k); });
}

std::vector<gemui::MenuItem> MainWindow::stepVolItems(int track) {
    // Indus, 04/12/2026 11:22-11:37: the Subtracted or Scaled step volume of a track, that of the project
    // (Settings > Engine > REPLAY) by default.
    track = std::clamp(track, 0, plugin::kTracks - 1);
    const int cur = extras_.seq.tracks[size_t(track)].stepVol;
    const Generator g = plugin::effectiveGenerator(values_, track);
    std::string why;
    if (!mode3()) why = "Authentic 3ch and Multi-PSG only (VOL is a gain in 16 to 64 ch)";
    else if (dmaTrack(track) || g == Generator::Digidrum || g == Generator::Chipdrum)
        why = "Not on the drum and DMA tracks: their VOL always scales the sound";
    std::vector<gemui::MenuItem> items;
    const std::string project = extras_.global.volSubtract ? "Subtracted" : "Scaled";
    for (int k = 0; k < ymengine::kStepVols; ++k) {
        gemui::MenuItem m;
        m.label = k == 0 ? "Step volume: Project (" + project + ")"
                         : k == 1 ? std::string("Step volume: Subtracted") : std::string("Step volume: Scaled");
        m.checkable = true;
        m.marked = cur == k;
        m.tip = k == 0   ? "The step volume of Settings > Engine > REPLAY"
                : k == 1 ? "Each step of VOL below 15 takes a step off every frame of the track's notes: a quiet note "
                           "ends sooner, as the Atari replay routines play it"
                         : "VOL lowers the whole sound of the track's notes in decibels, its tail kept";
        if (!why.empty()) {
            m.disabled = true;
            m.why = why;
        }
        m.pick = [this, track, k] {
            host_.editExtras([track, k](plugin::NonParamState& s) {
                s.seq.tracks[size_t(track)].stepVol = k;
                s.tracks[size_t(track)].seq.stepVol = k;
            });
        };
        items.push_back(std::move(m));
    }
    return items;
}

gemui::MenuItem MainWindow::colorMenu(int cur, const std::function<void(int)>& pick) {
    // The box of a swatch: 16 x 10 (its bits are not drawn, MenuItem::swatch).
    static const uint8_t kBits[20] = {};
    static const gemui::Bitmap kSwatch{16, 10, kBits};
    MenuItem col;
    col.label = "Color";
    for (int k = 0; k <= plugin::kTrackColors; ++k) {
        MenuItem e;
        e.label = trackColorName(k);
        if (k > 0) {
            e.icon = &kSwatch;
            e.swatch = true;
            e.swatchColor = trackColor(k);
        }
        e.pick = [pick, k] { pick(k); };
        col.sub.push_back(std::move(e));
        if (k == 0) col.sub.push_back(MenuItem::separatorItem());
    }
    col.subMarks = true;
    col.subCur = cur;
    return col;
}

bool MainWindow::patternTint(int pattern, gemui::Color& c) const {
    if (pattern < 0 || pattern >= ymseq::kPatterns || !gemui::falconLook()) return false;
    const ymseq::Pattern& p = extras_.seq.patterns[size_t(pattern)];
    if (p.color > 0 && p.color <= plugin::kTrackColors) {
        c = trackColor(p.color);
        return true;
    }
    for (int t = 0; t < plugin::kTracks; ++t)
        if (p.lanes[size_t(t)] && !p.lane(t).empty() && trackTint(t, c)) return true;
    return false;
}

std::string MainWindow::scopeName(int i) const {
    // scopeName: name of the channel in 3-channel mode, otherwise name of the track or "TRACK n"; the Master's.
    if (i == kMasterScope) return "MASTER";
    if (mode3()) return i < voices() ? trackName(i) : std::to_string(i + 1);
    const std::string& n = extras_.trackNames[size_t(i)];
    return n.empty() ? "TRACK " + std::to_string(i + 1) : n;
}

// Sample Mix to the YM: chip 1's voices A, B, C play the 68000's mix, its tracks A, B, C and Digi silent.
bool MainWindow::mixSilenced(int i) const noexcept {
    if (!mode3() || plugin::sampleMix(values_) != plugin::SampleMix::Ym ||
        !ymengine::steMixFits(plugin::voiceMode(values_)))
        return false;
    const ymengine::TrackRole r = ymengine::trackRole(plugin::voiceMode(values_), steMask(), i);
    return r.chip == 0 && !r.dma();
}

// Tooltip of a track tab: why the track is silent or unused, otherwise its name and what the clicks do.
std::string MainWindow::tabTip(int i) const {
    if (mixSilenced(i)) return "Sample Mix YM: the YM's three voices play the mix of the sample tracks";
    if (mode3() && i >= voices())
        return std::string("Unused in 3 ch mode: the YM has three voices plus the Digidrum track") +
               (ste() ? "" : ". Computer STE adds a DMA track");
    const std::string& n = extras_.trackNames[size_t(i)];
    std::string head;
    if (mode3()) head = plugin::authenticTrackName(plugin::voiceMode(values_), steMask(), i, true);
    else head = "Track " + std::to_string(i + 1);
    if (!n.empty()) head += " - " + n;
    return head + "\nClick: edit this track. Click again: mute or unmute it.\nRight click: copy, paste or rename.";
}

// Brings every control of the main window in line with values_ and extras_, then the layout and the floating windows.
// Called after every change (several times in a row when one action sets several parameters). Two rules run through
// it: a slider held by the mouse (keep) and a value field being typed into (editing) are left alone; a control the
// current sound does not use is greyed out, and its tooltip says why. The focused track is a host parameter
// (Global::FocusTrack, 1 to 16).
void MainWindow::refresh() {
    // The MIDI marks switched on or off (Settings or the MIDI map): drawn over every window, all repainted.
    if (const bool marks = host_.prefOn("midiMarks", false); marks != marksShown_) {
        marksShown_ = marks;
        repaint();
    }
    if (playerView_.active() && !player()) leavePlayerView();
    cur_ = std::clamp(iv(Global::FocusTrack), 1, plugin::kTracks) - 1;
    // Another track focused while an instrument name is typed: the name goes to the track it was typed for
    // (the field left: commitInstrumentName, whose pullExtras refreshes everything).
    if ((desk_.keyFocus() == &insName_ && insNameTrack_ != cur_) || orn_.instrumentNameStale()) {
        desk_.setKeyFocus(nullptr);
        return;
    }
    midiLog_.setKept(midiLines());  // Settings > MIDI monitor
    {  // Settings > Keys: the letters of the shortcuts, the Shortcuts window laid out again when one changed
        ShortcutKeys k;
        k.load(host_);
        if (!(k == keys_)) {
            keys_ = k;
            help_.relayout();
        }
    }
    if (monoDesktop() != monoDesk_) {  // Settings > Desktop: the whole desktop again
        monoDesk_ = !monoDesk_;
        repaint();
    }
    if (applyLook()) repaint();  // Settings > Look: everything again
    syncTitle();  // the view in the title
    // Settings > Desktop columns and Desktop rows, the compact Player view.
    if (player() && !playerView_.active()) hidePlayerWindows();
    fitDesk();
    if (!player() && !playerWindows_.empty()) showPlayerWindows();  // Synth or Studio again
    const bool m3 = mode3();
    const int gen = generator();
    const bool drum = drumTrack();
    const auto& patch = extras_.tracks[size_t(cur_)].patch;
    auto keep = [this](const gemui::Slider& s) { return dragging_ == &s; };

    // LED without a channel at 25 % (setMode3 of the prototype); as many as the tracks in 32, 48 and 64 ch.
    leds_.setAvailable(voices(), ledsShown());

    // Windows not applicable to a drum track (refreshSeqGrid of the prototype).
    winBtns_[1].setEnabled(!drum);
    winBtns_[1].setTip(drum ? "Percussion tracks do not use the arpeggiator"
                            : "Arpeggiator: play a chord one note at a time (Ctrl+B)");
    winBtns_[2].setEnabled(!drum);
    winBtns_[2].setTip(drum ? "Percussion tracks do not use modulation tables"
                            : "Modulation: per-tick table for pitch, noise and volume (Ctrl+R)");
    // Master FX greyed in Authentic 3ch and Multi-PSG, which play no effect of the output (Indus, 09/11/2026 03:14);
    // its window closes.
    fxBtn_.setEnabled(!mode3());
    fxBtn_.setTip(mode3() ? kMasterFxOffWhy
                          : "Master FX: filter, phaser, flanger, tape, chorus, reverb and compressor of the output (Ctrl+U)");
    if (mode3() && masterFx_.isOpen()) masterFx_.close();
    // The small square of the slots that hold a sample on the buttons of what is on (Indus, 12/11/2026 02:52):
    // the focused track's arpeggio, its Modulation table (the table on, or a row written), its Track FX (an
    // effect not bypassed, or the echo of its notes), the effects of the output, the Sync Buzzer's Timer B; the Step
    // Sequencer's while it plays (SeqWindow::refreshTransport).
    winBtns_[1].setMarked(!drum && iv(cur_, Track::ArpOn) != 0);
    winBtns_[2].setMarked(!drum && (patch.ornamentOn || !patch.rows.empty()));
    winBtns_[3].setMarked((patch.fx.fx.any() && !patch.fx.fx.bypass) || patch.echo.on);
    fxBtn_.setMarked(!mode3() && extras_.global.fx.any() && !extras_.global.fx.bypass);

    // Tabs (syncTabs, retabs).
    for (int j = 0; j < plugin::kTracks; ++j) {
        Button& b = tabs_[size_t(j)];
        b.setText(trackName(j));
        b.setRaw(trackNamed(j));
        b.setTip(tabTip(j));
        b.setOn(iv(j, Track::On) != 0);
        b.setSelected(j == cur_);
        b.setEnabled(!m3 || (j < voices() && !mixSilenced(j)));
        // In Color, the track's colour (Indus, 18/11/2026 06:04).
        gemui::Color tint = 0;
        const bool tinted = trackTint(j, tint);
        b.setTint(tinted, tint);
    }

    // SOURCE.
    srcSel_.setText(srcIndex() < 0 ? "Off" : kSrcNames[size_t(srcIndex())]);
    const bool mono = iv(Track::Voicing) == 1;
    // 3ch and 2x3ch: the YM tracks are monophonic, whatever their Voicing (Indus, 03/11/2026 21:34): the button
    // shows it, greyed out; their own setting comes back in 16 to 64 ch.
    polySel_.setText(mono || (m3 && !drum && !dmaTrack(cur_)) ? "Monophonic" : "Polyphonic");
    polySel_.setEnabled(!m3);
    labPoly_.setDim(m3);
    const std::string polyTip =
        drum ? (mono ? "Monophonic: a new hit chokes the one still ringing, like a closed hi-hat"
                     : "Polyphonic: hits ring on together, up to " + std::to_string(kPolyMax) + " at once")
        : m3 ? "Authentic 3 ch: one voice per channel, always monophonic"
        : mono ? "Monophonic: one note at a time. Holding a new key glides to it instead of retriggering."
               : "Polyphonic: chords in the grid and under your fingers, up to " + std::to_string(kPolyMax) +
                     " voices";
    polySel_.setTip(polyTip);
    if (!keep(np_)) np_.setValue(iv(Track::NoisePeriod));
    if (!npv_.editing()) npv_.setText(std::to_string(iv(Track::NoisePeriod)));
    if (!keep(vol_)) vol_.setValue(iv(Track::Volume));
    if (!volv_.editing()) volv_.setText(std::to_string(iv(Track::Volume)));
    vmSel_.setText(kVmNames[size_t(std::clamp(iv(Track::VolMode), 0, 1))]);
    // What the sound does not use is greyed out, with the reason in its tip (sixth DAW test, items 55, 63 and 64):
    // without noise, the noise period is not heard; a Sync Buzzer plays the hardware envelope
    // alone (no square, no noise, no fixed volume). A SID Voice on the envelope plays it on its steps at 15 (Indus,
    // 11/11/2026 03:13, which lifts the greying).
    const bool sbSrc = gen == int(Generator::SyncBuzzer) && !drum;
    // A DMA track plays its sample, a percussion track its own sounds (Drum Kit frames or 4-bit samples): the square,
    // the noise, the fixed volume and the envelope of the track are not used (thirteenth DAW test, items 169 and 170).
    // Voicing and Level still act.
    const bool dma = gen == int(Generator::Dma);
    const bool ownSound = dma || drum;
    static const std::string kDmaWhy = "A DMA track plays its sample: no square, no noise, no 4-bit volume, no "
                                       "envelope";
    static const std::string kDrumWhy = "Percussion tracks play their own sounds (Drum Kit or sample): no source, no "
                                        "fixed volume, no envelope";
    const std::string& ownWhy = dma ? kDmaWhy : kDrumWhy;
    const bool srcOff = sbSrc || ownSound;
    // The noise of the source; Attack adds noise only to a source without it, on the noise period: Period
    // is used by either.
    const bool srcNoise = !srcOff && iv(Track::Noise) != 0;
    const int atkTicks = extras_.tracks[size_t(cur_)].patch.attackNoise;
    const bool atkUsed = !ownSound && !srcNoise;
    const bool noiseUsed = srcNoise || (atkUsed && atkTicks > 0);
    static const std::string kSbWhy = "Sync Buzzer plays the hardware envelope alone: no square, no noise, no fixed "
                                      "volume";
    const std::string& offWhy = ownSound ? ownWhy : kSbWhy;
    srcSel_.setEnabled(!srcOff);
    labSrc_.setDim(srcOff);
    const std::string srcTip =
        "Sound source of this channel: square wave, noise, both or neither, with the fixed volume or the envelope";
    srcSel_.setTip(srcOff ? offWhy : srcTip);
    labSrc_.setTip(srcOff ? offWhy : srcTip);
    np_.setEnabled(noiseUsed);
    labNp_.setDim(!noiseUsed);
    npv_.setDim(!noiseUsed);
    np_.setTip(noiseUsed ? "Noise period: low is bright, high is rumbling"
               : srcOff  ? offWhy
                         : "Noise period: no noise in this channel's source");
    // Attack noise: noise mixed in on the first replay ticks of each note; a DMA or percussion track has
    // none, and a source that plays noise already gets nothing from it: greyed (Indus, 04/11/2026 01:32).
    atkNoise_.setEnabled(atkUsed);
    labAtkNoise_.setDim(!atkUsed);
    atkNoisev_.setDim(!atkUsed);
    atkNoise_.setTip(ownSound   ? ownWhy
                     : srcNoise ? "Attack noise: the source plays noise already, the attack adds none"
                                : "Attack noise: noise added on the first replay ticks of each note (0: none), for "
                                  "plucks and percussive attacks");
    if (dragging_ != &atkNoise_) atkNoise_.setValue(atkTicks);
    if (!atkNoisev_.editing()) atkNoisev_.setText(std::to_string(atkTicks));
    vol_.setEnabled(!srcOff);
    labVol_.setDim(srcOff);
    volv_.setDim(srcOff);
    vol_.setTip(srcOff ? offWhy : "Fixed 4-bit volume, as on the chip");
    vmSel_.setEnabled(!srcOff);
    labVm_.setDim(srcOff);
    vmSel_.setTip(srcOff ? offWhy : "Volume source: fixed level or hardware envelope");
    if (!keep(level_)) level_.setValue(iv(Track::Level));
    if (!levelv_.editing()) levelv_.setText(std::to_string(iv(Track::Level)));

    // ENVELOPE (showEnv): period of the chip and cycle frequency clk / (256 × EP).
    envFs_.setHint(m3 ? "(shared)" : "(per channel)");
    const int ep = std::clamp(iv(Track::EnvPeriod), 1, 65535);
    const double clk = plugin::chipClock(values_).hz();
    // Slider position: inverse of EP = 65535^(1 - ef / 4000) (wireControls), so ef = 4000 × (1 - ln EP / ln 65535).
    if (!keep(ef_)) ef_.setValue(std::round(4000 * (1 - std::log(double(ep)) / std::log(65535.0))));
    if (!efv_.editing()) {
        efv_.setText(fmt("%.1f", clk / (256.0 * ep)));
        placeEnvHz();  // right-aligned: its width follows its text
    }
    // How long one ramp of the shape lasts, 256 × EP clock periods, in the tooltip of Env freq and of its value
    // (Indus, 02/11/2026 10:17): a one-shot shape plays it once, a repeated one at each cycle.
    const std::string rampTip =
        "Envelope frequency: the shape repeat rate. One ramp lasts " + fmt("%.1f", 256000.0 * ep / clk) + " ms";
    ef_.setTip(rampTip);
    efv_.setTip(rampTip);
    char epText[24];
    std::snprintf(epText, sizeof epText, "%d ($%04X)", ep, unsigned(ep));
    if (!epv_.editing()) epv_.setText(epText);
    // Tuned envelope, a Sync Buzzer setting: the period follows the note, Env freq and EP are no
    // longer used; their labels and unit are greyed out with them (fourth DAW test, item 34).
    const ymengine::TrackPatch& tp = extras_.tracks[size_t(cur_)].patch;
    const bool tunedEnv = tp.envTuned && gen == int(Generator::SyncBuzzer) && !drum;
    for (Label* l : {&labEf_, &efUnit_, &labEp_}) l->setDim(tunedEnv);
    efv_.setDim(tunedEnv);
    epv_.setDim(tunedEnv);
    if (tunedEnv) epv_.setText("tuned x" + std::to_string(tp.envRatioN) + "/" + std::to_string(tp.envRatioD));
    const int shape = std::clamp(iv(Track::EnvShape), 0, 15);
    shapeSel_.setText(std::string(1, "0123456789ABCDEF"[shape]));
    shapeSel_.setIcon(&icons::kShapes[size_t(shape)].bitmap());
    // R13 ignored otherwise; a SID Voice on the envelope plays it too.
    const bool shapeUsed = !ownSound && (iv(Track::VolMode) == 1 || gen == int(Generator::SyncBuzzer));
    shapeSel_.setEnabled(shapeUsed);
    shapeLab_.setDim(!shapeUsed);
    // ENVELOPE of a DMA or percussion track: dimmed with its title and content, as ADSR on a drum track.
    ef_.setEnabled(!tunedEnv && !ownSound);
    envFs_.setOpacity(ownSound ? gemui::kOpacityInert : 1.0);
    envFs_.setInert(ownSound);

    // VIBRATO: Off greys Depth and Rate out, like Tuning greys Env freq out. Percussion plays no vibrato (no
    // VBL frames): the frame is dimmed like ADSR.
    const bool vibOn = iv(Track::VibOn) != 0;
    vibOn_.setOn(vibOn);
    vibOn_.setText(vibOn ? "On" : "Off");
    vibOn_.setEnabled(!drum);
    vibFs_.setOpacity(drum ? gemui::kOpacityInert : 1.0);
    vibFs_.setInert(drum);
    for (gemui::Slider* s : {&vibDepth_, &vibRate_, &vibDelay_}) s->setEnabled(vibOn && !drum);
    for (Label* l : {&labDepth_, &depthUnit_, &labRate_, &rateUnit_, &labDelay_, &delayUnit_}) l->setDim(!vibOn);
    vibDepthv_.setDim(!vibOn);
    vibRatev_.setDim(!vibOn);
    vibDelayv_.setDim(!vibOn);
    constexpr const char* kVibDrum = "Percussion tracks do not use the vibrato";
    vibOn_.setTip(drum ? kVibDrum
                       : "Vibrato of this track On or Off (the VIB row of the Piano Roll switches it from a step "
                         "on)");
    vibDepth_.setTip(drum ? kVibDrum : "Vibrato depth in cents");
    vibRate_.setTip(drum ? kVibDrum : "Vibrato speed in Hz");
    vibDelay_.setTip(drum ? kVibDrum : "Vibrato delay: the vibrato starts this long after the note");
    if (!keep(vibDepth_)) vibDepth_.setValue(iv(Track::VibDepth));
    if (!vibDepthv_.editing()) vibDepthv_.setText(std::to_string(iv(Track::VibDepth)));
    if (!keep(vibRate_)) vibRate_.setValue(pv(Track::VibRate));
    if (!vibRatev_.editing()) vibRatev_.setText(fmt("%.1f", pv(Track::VibRate)));
    if (!keep(vibDelay_)) vibDelay_.setValue(tp.vibDelayMs);
    if (!vibDelayv_.editing()) vibDelayv_.setText(std::to_string(tp.vibDelayMs));
    // Glide, Sweep, Time: whatever the vibrato; each greyed out with the reason it does nothing.
    {
        static const std::string kNoDrum = "Not used by percussion tracks";
        // The YM tracks of the 3-channel modes glide too, all of them monophonic (Indus, 03/11/2026 21:33-21:34);
        // the DMA tracks there start each note again.
        const std::string glideWhy = drum                                ? kNoDrum
                                     : mode3() && dmaTrack(cur_)         ? "Glide: the YM tracks only in 3 ch"
                                     : !mode3() && iv(Track::Voicing) != 1 ? "Glide: Mono tracks only (Voicing: Monophonic)"
                                                                         : "";
        const std::string timeWhy = drum ? kNoDrum : tp.sweepSemis == 0 ? "Time: set a Sweep first" : "";
        const auto state = [](gemui::Slider& sl, gemui::ValueField& f, std::initializer_list<Label*> labels,
                              const std::string& why, const char* tip) {
            sl.setEnabled(why.empty());
            sl.setTip(why.empty() ? std::string(tip) : why);
            f.setDim(!why.empty());
            for (Label* l : labels) l->setDim(!why.empty());
        };
        state(glide_, glidev_, {&labGlide_, &glideUnit_}, glideWhy,
              "Glide: time of the slide from the held note to the next one on a Mono track");
        state(sweep_, sweepv_, {&labSweep_, &sweepUnit_}, drum ? kNoDrum : "",
              "Sweep: the note starts this many semitones away and slides to its pitch");
        state(sweepTime_, sweepTimev_, {&labTime_, &timeUnit_}, timeWhy, "Time of the sweep, one step per replay tick");
        if (!keep(glide_)) glide_.setValue(tp.glideMs);
        if (!glidev_.editing()) glidev_.setText(std::to_string(tp.glideMs));
        if (!keep(sweep_)) sweep_.setValue(tp.sweepSemis);
        if (!sweepv_.editing()) sweepv_.setText((tp.sweepSemis > 0 ? "+" : "") + std::to_string(tp.sweepSemis));
        if (!keep(sweepTime_)) sweepTime_.setValue(tp.sweepMs);
        if (!sweepTimev_.editing()) sweepTimev_.setText(std::to_string(tp.sweepMs));
    }

    // ADSR (refreshAdsrScale, refreshAdsrEnable).
    const bool chip = adsrChip();
    const double tick = msPerTick();
    static constexpr std::array<Track, 4> kAdsrParams = {Track::Attack, Track::Decay, Track::Sustain, Track::Release};
    const int refCols = chip ? 3 : 4;  // positions of the time maximum: 100 or 2000
    for (size_t k = 0; k < 4; ++k) {
        // Ranges shown: Smooth, A, D and R 0-2000 ms, S 0-100 %; Chip, A, D and R 0-100 ticks, the 2000 ms of Smooth
        // at 50 Hz, S 0-15 (Indus, 25/10/2026 18:30; the prototype stopped A and D at 1000 ms and 64 ticks, R at
        // 64 ticks). The stored ms and % are converted to the shown unit, the inverse of `store` in wireControls.
        const bool sus = k == 2;
        const int max = chip ? (sus ? 15 : 100) : (sus ? 100 : 2000);
        const double stored = pv(kAdsrParams[k]);
        const int shown = !chip ? roundInt(stored) : sus ? roundInt(stored / 100 * 15) : roundInt(stored / tick);
        adsr_[k].setRange(0, max, 1);
        if (!keep(adsr_[k])) adsr_[k].setValue(shown);
        const int cols = int(std::to_string(max).size());
        adsrv_[k].setMinChars(cols);
        adsrv_[k].setMask(std::string(size_t(cols), '9'));
        const std::string u = chip ? (sus ? "" : "tk") : (sus ? "%" : "ms");
        adsrUnit_[k].setText(u);
        // The missing positions (paddingLeft of the prototype), and for Sustain the shorter unit: the four sliders
        // stay as wide.
        adsrv_[k].setPadChars((refCols - cols) + (sus ? 2 - int(u.size()) : 0));
        if (!adsrv_[k].editing()) adsrv_[k].setText(std::to_string(shown));
    }
    adsrMode_.setText(kAdsrModes[chip ? 1 : 0]);
    // ADSR not applicable (the frame takes no click): Sync Buzzer in Chip mode and the percussion in every mode, each
    // hit playing to its end with its own shape (the engine ignores the ADSR of a drum). The ADSR and ADSR
    // ENVELOPE frames are dimmed with their titles and content (third DAW test, item 21); the prototype dimmed
    // only the ADSR frame of a Sync Buzzer.
    const bool buzzer = gen == int(Generator::SyncBuzzer) && chip;
    const bool inert = buzzer || drum;
    const bool lockMode = m3 && gen != int(Generator::Dma);  // 3 channels: ADSR of the chip, except for a DMA track
    adsrMode_.setEnabled(!lockMode && !drum);
    adsrModeLab_.setDim(lockMode);
    adsrHint_.setOpacity(lockMode ? gemui::kOpacityLabelOff : 1.0);
    // Sync Buzzer: "envelope only", the prototype's "buzzer: envelope only" ran past the frame into ADSR ENVELOPE.
    adsrHint_.setText(drum ? "drums: off" : buzzer ? "envelope only" : chip ? "4-bit reg" : "audio gain");
    adsrFs_.setOpacity(inert ? gemui::kOpacityInert : 1.0);
    curveFs_.setOpacity(inert ? gemui::kOpacityInert : 1.0);
    const std::string inertWhy = drum ? "Percussion tracks do not use the ADSR: each hit plays to its end with its own "
                                        "shape (Drum Kit or sample)"
                                      : "Sync Buzzer takes its level from the hardware envelope: the 4-bit volume "
                                        "register is ignored, so a chip ADSR has nothing to write to";
    adsrMode_.setTip(inert ? inertWhy
                           : "Envelope shape: Smooth for a continuous curve, Chip for 4-bit steps at VBL rate");
    static constexpr std::array<const char*, 4> kAdsrTips = {
        "Attack: time to reach full level after the note starts",
        "Decay: time to fall from full level down to the sustain level", "Sustain: level held while the note lasts",
        "Release: time to fade out once the note ends"};
    for (size_t k = 0; k < 4; ++k) {
        adsr_[k].setEnabled(!inert);
        adsr_[k].setTip(inert ? inertWhy : kAdsrTips[k]);
        adsrLab_[k].setTip(adsr_[k].tip());  // the initial alone: its tip names it
    }
    adsrFs_.setInert(inert);
    AdsrCurve::Shape cs;
    cs.attackMs = pv(Track::Attack);
    cs.decayMs = pv(Track::Decay);
    cs.sustain = pv(Track::Sustain) / 100.0;
    cs.releaseMs = pv(Track::Release);
    cs.chip = chip;
    cs.off = inert;
    curve_.setShape(cs);
    const std::string curveTip =
        std::string("Time runs left to right. A, D and R are durations, S is the level held while the key is down") +
        (chip ? ". Steps: one register write per VBL tick" : "");
    curveFs_.setTip(drum     ? "Percussion tracks do not use the ADSR, this shape is not used"
                    : buzzer ? "Sync Buzzer: the hardware envelope takes over, this shape is not used"
                             : curveTip);

    // GENERATOR.
    fxSel_.setText(kFxNames[size_t(gen)]);
    showInstrument(insNum_, insName_, insNameTrack_);
    if (!keep(ratio_)) ratio_.setValue(std::round(pv(Track::SidRatio) * 100));
    if (!ratiov_.editing()) ratiov_.setText(fmt("%.2f", pv(Track::SidRatio)));
    if (!ownHzv_.editing()) ownHzv_.setText(tp.timerHz > 0 ? std::to_string(std::lround(tp.timerHz)) : std::string());
    ratio_.setEnabled(!(tp.timerHz > 0));  // an own rate leaves the ratio out
    for (Label* l : {&labRatio_, &ratioX_}) l->setDim(tp.timerHz > 0);  // with its label and value
    ratiov_.setDim(tp.timerHz > 0);
    syncSq_.setOn(tp.syncSquare);
    syncSq_.setText(tp.syncSquare ? "On" : "Off");
    if (!keep(vmin_)) vmin_.setValue(iv(Track::SidVmin));
    if (!vminv_.editing()) vminv_.setText(std::to_string(iv(Track::SidVmin)));
    // Sync Buzzer: settings of the Buzzer window; N, D and Fine apply to a tuned envelope.
    buzTuned_.setOn(tp.envTuned);
    buzTuned_.setText(tp.envTuned ? "On" : "Off");  // after the Tuning label (fourth DAW test, item 35)
    if (!keep(buzN_)) buzN_.setValue(tp.envRatioN);
    if (!keep(buzD_)) buzD_.setValue(tp.envRatioD);
    if (!keep(buzFine_)) buzFine_.setValue(tp.envFineCents);
    if (!buzNv_.editing()) buzNv_.setText(std::to_string(tp.envRatioN));
    if (!buzDv_.editing()) buzDv_.setText(std::to_string(tp.envRatioD));
    const int fineCents = int(std::lround(tp.envFineCents));
    if (!buzFinev_.editing()) buzFinev_.setText((fineCents > 0 ? "+" : "") + std::to_string(fineCents) + "c");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&buzN_, &buzD_, &buzFine_})
        w->setEnabled(tp.envTuned);
    for (Label* l : {&labBuzN_, &labBuzD_, &labBuzFine_}) l->setDim(!tp.envTuned);
    for (gemui::ValueField* f : {&buzNv_, &buzDv_, &buzFinev_}) f->setDim(!tp.envTuned);
    buzPad_.setOn(tp.ymPad);
    buzPad_.setText(tp.ymPad ? "On" : "Off");
    // Timer B: its shape and detune greyed while it is off.
    buzTbOn_.setOn(tp.buzzB);
    buzTbOn_.setText(tp.buzzB ? "On" : "Off");
    {
        const int tbShape = tp.buzzBShape & 15;
        buzTbShape_.setText(std::string(1, "0123456789ABCDEF"[tbShape]));
        buzTbShape_.setIcon(&icons::kShapes[size_t(tbShape)].bitmap());
    }
    if (!keep(buzTbDet_)) buzTbDet_.setValue(tp.buzzBCents);
    if (!buzTbDetv_.editing())  // a tenth under 100 cents, whole cents past it (5 characters)
        buzTbDetv_.setText(gemui::formatDecimal(std::abs(tp.buzzBCents) < 99.95f ? "%+.1fc" : "%+.0fc", tp.buzzBCents));
    buzTbShape_.setEnabled(tp.buzzB);
    buzTbDet_.setEnabled(tp.buzzB);
    buzTbDetv_.setDim(!tp.buzzB);
    labBuzTbDet_.setDim(!tp.buzzB);
    // SID wave and Sync Buzzer steps: beyond the length of the wave or of the steps, faded.
    SidWaveGrid::State wave;
    wave.wave = tp.sidWave;
    // The form of the menu. Base and Square (24/10/2026): the bars show the square played, the note's
    // volume (15) over the first half or the first Width of its Steps, SID min vol over the others, inert; the
    // bars drawn before are kept for Custom. Base has two steps, the halves of its period, its bars and Steps hidden.
    const WaveForm form = waveFormOf(tp);
    const bool square = form == WaveForm::Base || form == WaveForm::Square;
    wave.length = form == WaveForm::Base ? 2 : std::min<int>(tp.sidWaveLen, ymengine::kSidWaveSteps);
    wave.square = square;
    const int width = std::clamp<int>(tp.sidWidth, 1, std::max(1, wave.length - 1));
    if (square) {
        const uint8_t low = uint8_t(std::clamp(iv(Track::SidVmin), 0, 15));
        const int high = form == WaveForm::Base ? 1 : width;
        for (int k = 0; k < ymengine::kSidWaveSteps; ++k) wave.wave[size_t(k)] = k < high ? 15 : low;
    }
    sidWave_.setState(wave);
    if (!keep(waveSteps_)) waveSteps_.setValue(wave.length);
    if (!waveStepsv_.editing()) waveStepsv_.setText(std::to_string(wave.length));
    waveForm_.setText(kSidFormNames[size_t(form)]);
    // Period and Width: each shown only with its form (layoutHome), its value kept for the next time.
    // Width counts steps of the Square, up to Steps - 1: alone at 2 Steps, greyed.
    if (!keep(wavePeriod_)) wavePeriod_.setValue(tp.sidWavePeriod);
    if (!wavePeriodv_.editing()) wavePeriodv_.setText(std::to_string(tp.sidWavePeriod));
    waveWidth_.setRange(1, std::max(2, wave.length - 1), 1);
    if (!keep(waveWidth_)) waveWidth_.setValue(width);
    if (!waveWidthv_.editing()) waveWidthv_.setText(std::to_string(width));
    waveWidth_.setEnabled(wave.length > 2);
    labWaveWidth_.setDim(wave.length <= 2);
    waveWidthv_.setDim(wave.length <= 2);
    // FM wave: the bars beyond Steps faded; the wave of its scale.
    const bool semis = tp.fmScale == ymengine::FmScale::Semitones;
    SidWaveGrid::State fm;
    fm.wave = semis ? tp.fmSemi : tp.fmWave;
    if (semis) fmWave_.setScale(ymengine::kFmSemitoneMax, 1, false);
    else fmWave_.setScale(ymengine::kFmMultipleCount - 1, 5, true);
    fmScale_.setText(kFmScaleNames[size_t(tp.fmScale)]);
    fmHint_.setText(semis ? "Semitones above the note:\n7 fifth  12 octave  19 x3  24 x4"
                          : "0 x0.5  1 x1  2 x1.5  3 x2\n4 x3  5 x4  6 x5  7 x6");
    fm.length = std::clamp<int>(tp.fmWaveLen, 1, ymengine::kSidWaveSteps);
    fmWave_.setState(fm);
    if (!keep(fmSteps_)) fmSteps_.setValue(fm.length);
    if (!fmStepsv_.editing()) fmStepsv_.setText(std::to_string(fm.length));
    // Sub-oscillator: greyed in 3ch and 2x3ch with the reason, its volume greyed while it is Off.
    {
        const bool off = mode3();
        const int oct = std::min<int>(tp.subOct, ymengine::kSubOctMax);
        if (oct > 0) subLast_[size_t(cur_)] = uint8_t(oct);
        // The box ticked while it plays; the octave shown greyed while it is Off: the one the box gives back.
        const int shown = oct > 0 ? oct : std::clamp<int>(subLast_[size_t(cur_)], 1, ymengine::kSubOctMax);
        subOn_.setOn(oct > 0);
        subOn_.setText(oct > 0 ? "On" : "Off");
        subOn_.setEnabled(!off);
        subSel_.setText(kSubNames[size_t(shown - 1)]);
        subSel_.setEnabled(!off && oct > 0);
        labSub_.setDim(off);
        const char* subTip = "Sub osc: a square one or two octaves under the note, mixed with the sound, for a fuller "
                             "bass";
        subOn_.setTip(off ? kSubWhy : subTip);
        subSel_.setTip(off ? kSubWhy : oct ? subTip : "Sub osc: tick the box to hear the sub-oscillator");
        const bool volOn = !off && oct > 0;
        subVol_.setEnabled(volOn);
        labSubVol_.setDim(!volOn);
        subVolv_.setDim(!volOn);
        subVol_.setTip(off   ? kSubWhy
                       : oct ? "Sub vol: the 4-bit volume of the sub-oscillator"
                             : "Sub vol: the sub-oscillator is Off");
        if (!keep(subVol_)) subVol_.setValue(tp.subVolume);
        if (!subVolv_.editing()) subVolv_.setText(std::to_string(tp.subVolume));
    }
    const int buzzN = std::min<int>(tp.buzzLen, ymengine::kBuzzSteps);
    if (!keep(buzzLen_)) buzzLen_.setValue(buzzN);
    if (!buzzLenv_.editing()) buzzLenv_.setText(std::to_string(buzzN));  // 0: the track's shape (tip)
    buzzView_.setText(buzzEp_ ? "EP" : "R13");
    for (int k = 0; k < ymengine::kBuzzSteps; ++k) {
        // The shape's icon alone (four buttons across the frame), "Trk" for the track's shape.
        Button& b = buzzStep_[size_t(k)];
        // "Hld" for a step without a restart.
        const bool hold = tp.buzzShapes[size_t(k)] == ymengine::kBuzzHold;
        const int s = hold ? 0 : tp.buzzShapes[size_t(k)] & 15;
        const std::string n = std::to_string(k + 1);
        if (buzzEp_) {  // the semitones of its envelope period, "+0" the track's
            b.setText("+" + std::to_string(tp.buzzSemis[size_t(k)]));
            b.setIcon(nullptr);
            b.setTip("Sync Buzzer step " + n + ": its envelope period in semitones above the track's. Right click: 0");
        } else {
            b.setText(hold ? "Hld" : s ? "" : "Trk");
            b.setIcon(s ? &icons::kShapes[size_t(s)].bitmap() : nullptr);
            b.setTip("Sync Buzzer step " + n + kStepShapeTip);
        }
        b.setEnabled(k < buzzN);
    }
    // Kit name (kitLabel): identical factory bank, otherwise Custom.
    kitName_.setText("Kit: " + kitLabel(extras_.kit));
    kitChoke_.setChecked(extras_.kit.choke);
    // The drum shown and its settings, as the Drum Kit window shows them.
    kitInstSel_.setText(std::string(KitWindow::instName(kit_.inst())));
    for (int i = 0; i < KitWindow::rowsOf(kit_.inst()); ++i) {
        KitRow& r = kitRows_[size_t(i)];
        const KitWindow::RowView v = kit_.rowView(i);
        r.label.setText(v.label);
        r.label.setTip(v.tip);
        r.slider.setTip(v.tip);
        r.slider.setRange(v.min, v.max, 1);
        // Field of three characters: the value right-aligned, its dashes on the columns of the range.
        const int cols = int(std::max(std::to_string(v.min).size(), std::to_string(v.max).size()));
        r.value.setMinChars(cols);
        r.value.setPadChars(3 - cols);
        if (dragging_ != &r.slider) r.slider.setValue(v.value);
        if (!r.value.editing()) r.value.setText(std::to_string(v.value));
    }
    // The pads: each shows the Digidrum it plays, crossed when that one is past the memory of the Atari.
    const plugin::SteMemory mem = memory();
    const int pad = std::clamp(int(patch.digidrumSlot), 0, ymengine::kDigidrumPads - 1);
    for (int k = 0; k < ymengine::kDigidrumPads; ++k) {
        const int d = digiPad(cur_, k);
        Button& b = slots_[size_t(k)];
        b.setText(std::to_string(d + 1));
        b.setOn(k == pad);
        b.setCrossed(mem.digiMuted[size_t(d)]);
        // An empty Digidrum greys its pad (Indus, 30/10/2026 02:07): no left click, the right click still gives
        // the pad another Digidrum.
        const bool empty = extras_.digidrums[size_t(d)].empty();
        b.setGreyed(empty);
        const std::string& nm = extras_.digiSlots[size_t(d)].name;
        b.setTip("Pad " + std::to_string(k + 1) + ": Digidrum " + std::to_string(d + 1) + quotedName(nm) +
                 (empty                         ? ", empty"
                  : mem.digiMuted[size_t(d)] ? ", silent: past the memory of the Atari"
                                             : "") +
                 (empty ? std::string(".") : ". Click: the keyboard plays it.") +
                 " Right click: the Digidrum this pad plays. In the sequencer, row " + std::to_string(k + 1) +
                 " plays it.");
    }
    const int digiPage = digiPageOf(cur_);
    digiPrev_.setEnabled(digiPage > 0);
    digiNext_.setEnabled(digiPage < digiPages() - 1);
    const int slot = digiPad(cur_, pad);
    const plugin::DigidrumSlotState& ds0 = extras_.digiSlots[size_t(slot)];
    drumWave_.setSample(slot, extras_.digidrums[size_t(slot)], ds0.play.rateHz, ds0.name);
    if (gen == int(Generator::Dma)) {
        const int ds = dmaSlot(cur_);
        // The page follows the sample of the track when it or the track changes; the arrows turn it in between.
        const int dmaCount = slotCount(plugin::SlotKind::Dma);  // the slots of the project
        if (ds != dmaSeen_ || cur_ != dmaSeenTrack_) {
            dmaPage_ = ds / kDmaPageSlots;
            dmaSeen_ = ds;
            dmaSeenTrack_ = cur_;
        }
        dmaPage_ = std::min(dmaPage_, (dmaCount - 1) / kDmaPageSlots);
        for (int i = 0; i < kDmaPageSlots; ++i) {
            const int k = dmaPage_ * kDmaPageSlots + i;
            Button& b = dmaSlots_[size_t(i)];
            b.setVisible(k < dmaCount);
            if (k >= dmaCount) continue;
            const size_t n = extras_.dmaSamples[size_t(k)].size();
            const std::string& nm = extras_.dmaNames[size_t(k)];
            b.setText(std::to_string(k + 1));
            b.setOn(k == ds);
            b.setCrossed(mem.dmaMuted[size_t(k)]);
            // An empty sample greys its button: the track does not choose it.
            b.setGreyed(n == 0);
            b.setTip(n == 0 ? "DMA sample " + std::to_string(k + 1) + quotedName(nm) +
                                  ": empty. Load it in the DMA window (DMA samples)."
                            : "DMA sample " + std::to_string(k + 1) + quotedName(nm) + ": " + std::to_string(n) +
                                  " bytes" + (mem.dmaMuted[size_t(k)] ? ", silent: past the memory of the Atari" : "") +
                                  ". This track plays it, tuned from its root note.");
        }
        dmaPrev_.setEnabled(dmaPage_ > 0);
        dmaNext_.setEnabled(dmaPage_ < (dmaCount - 1) / kDmaPageSlots);
        const ymengine::DmaSlot& sl = extras_.dma.slots[size_t(ds)];
        const auto& smp = extras_.dmaSamples[size_t(ds)];
        const auto frames = uint32_t(smp.size() / (sl.stereo ? 2 : 1));
        const ymengine::SampleSpan part = ymengine::sampleSpan(sl.start, sl.end, frames);
        dmaWave_.setSample(ds, smp, ymengine::kDmaRateHz[sl.rate], sl.stereo, sl.loop, part.start, part.end,
                           extras_.dmaNames[size_t(ds)]);
        const bool latin = host_.prefOn("noteNames", false);
        const auto names = latin ? ymseq::NoteNames::Latin : ymseq::NoteNames::English;
        dmaHint_.setText(extras_.dmaSamples[size_t(ds)].empty()
                             ? "Sample " + std::to_string(ds + 1) + " is empty: load it in the DMA window."
                             : "Sample " + std::to_string(ds + 1) + quotedName(extras_.dmaNames[size_t(ds)]) + ": " +
                                   DmaWindow::rateName(sl.rate) + "Hz, " +
                                   (sl.stereo ? "stereo" : "mono") + ", root " + ymseq::absNoteName(sl.root, names) +
                                   (sl.loop ? ", loop." : ", one shot."));
    }
    const int digiChip = std::clamp(ymengine::trackRole(plugin::voiceMode(values_), steMask(), cur_).chip, 0, chips() - 1);
    const int digiCh = std::clamp(int(extras_.global.digidrumChannel[size_t(digiChip)]), 0, 2);
    digiChSel_.setText(std::string(1, char('A' + digiCh)) + (chips() > 1 ? std::to_string(digiChip + 1) : ""));

    // Pads (buildPads): the eight Chipdrum instruments, or the Digidrums of the eight pads of the track (an empty one
    // dimmed).
    if (drum) {
        std::array<std::string, 8> labels, tips;
        std::array<bool, 8> empty{};
        for (int i = 0; i < 8; ++i) {
            const bool cd = gen == int(Generator::Chipdrum);
            const int d = digiPad(cur_, i);
            const std::string n = std::to_string(d + 1);
            // A Digidrum pad: the name of its sample when it has one (Indus, 22/11/2026 20:49).
            const std::string& sn = extras_.digiSlots[size_t(d)].name;
            labels[size_t(i)] = cd ? kDrumFull[size_t(i)] : sn.empty() ? "Slot " + n : sn;
            empty[size_t(i)] = !cd && extras_.digidrums[size_t(d)].empty();
            tips[size_t(i)] = cd ? std::string(kDrumFull[size_t(i)]) +
                                       ": play it. Shape it in the Drum Kit window (Ctrl+K)."
                                 : "Pad " + std::to_string(i + 1) + ": Digidrum " + n +
                                       quotedName(extras_.digiSlots[size_t(d)].name) +
                                       ": play it and select it for editing." +
                                       (empty[size_t(i)] ? " No sample loaded yet." : "");
        }
        pads_.setLabels(labels);
        pads_.setTips(tips);
        pads_.setEmpty(empty);
    }

    // SYSTEM.
    // Synth view: Authentic YM or Extended YM.
    modeSel_.setText(!synth() ? modeName(iv(Global::VoiceMode))
                     : ymengine::studioMode(ymengine::VoiceMode(iv(Global::VoiceMode))) ? "Extended YM" : "Authentic YM");
    // The machine of the focused track's PSG in Multi-PSG.
    compSel_.setText(machineSte() ? "STE" : "ST");
    // setClkMode: waiting for the clock, then SYNC or STOP at each publication of the engine state; the state
    // is shown in Settings > MIDI since Clock went there.
    if (const bool midiClock = iv(Global::ArpClock) == 1; midiClock != midiClockShown_) {
        midiClockShown_ = midiClock;
        clockRun_ = -1;
    }
    if (!keep(master_)) master_.setValue(iv(Global::Output));
    if (!masterv_.editing()) masterv_.setText(std::to_string(iv(Global::Output)));

    // Keyboard.
    const bool latin = host_.prefOn("noteNames", false);
    std::array<std::string, 12> names;
    for (size_t i = 0; i < 12; ++i) names[i] = latin ? kNotesLat[i] : kNotesEn[i];
    kbd_.setNoteNames(names);
    playerView_.setNoteNames(names);
    layerBtn_.setOn(plugin::midiRouting(values_) == plugin::MidiRouting::Layer);
    latchBtn_.setOn(latch_);
    labLatch_.follow();
    labLayer_.follow();
    const int kbOct = std::min(baseOct_, 6);
    // The four octaves drawn, between - and + (Indus, 15/11/2026 22:45).
    octv_.setText(gemui::uiString("Octave") + " " + std::to_string(kbOct) + "-" + std::to_string(kbOct + 3));
    octv_.setRaw(true);

    // Then everything that depends on the same state: CHIP indicator, register monitor, layout (the rows follow the
    // texts and the generator) and the floating windows.
    refreshChip();
    refreshTarget();
    refreshRegisters();
    refreshScope();  // Track follows the focused track
    layout();
    seq_.refresh();
    tracker_.refresh();
    arrange_.refresh();
    session_.refresh();
    song_.syncMode();
    song_.refresh();
    mix_.refresh();
    arp_.refresh();
    orn_.refresh();
    kit_.refresh();
    lib_.refresh();
    ins_.refresh();
    dma_.refresh();
    digi_.refresh();
    sampleEd_.refresh();
    recWin_.refresh();
    curveWin_.refresh();
    kbdWin_.refresh();
    masterFx_.refresh();
    trackFx_.refresh();
    stepTrackFx_.refresh();
    stepMasterFx_.refresh();
    settings_.refresh();
    stepWin_.refresh();
    poly_.refresh();
    midiWin_.refresh();
    for (int i = 0; i <= kMasterScope; ++i)
        if (scopes_[size_t(i)]) scopes_[size_t(i)]->setName(scopeName(i));  // refreshScopeTitle
}

void MainWindow::moveMainTo(int x, int y) {
    // Like the floating windows: left edge never negative and top edge below the menu bar, right and bottom edges
    // never past the desktop's.
    const gemui::Rect f = frame_.bounds();
    x = std::max(0, std::min(x, deskW_ - f.w));
    y = std::max(gemui::MenuBar::height(), std::min(y, deskH_ - f.h));
    const int dx = x - frame_.bounds().x, dy = y - frame_.bounds().y;
    if (dx == 0 && dy == 0) return;
    frame_.moveBy(dx, dy);
    off_ = {off_.x + dx, off_.y + dy};
}

// Lays the main window out at its home place (layoutHome) and carries it to where the user moved it.
void MainWindow::layout() {
    title_.setFullTip(player()            ? "Switch the compact view on or off; from Mini, back to the view before "
                                            "(Options > Player view)"
                      : host_.synthApp() ? "Switch the compact view on or off (Options > Compact view)"
                                         : "Switch between the Synth and Studio views (Options > View)");
    unstretchMain();  // laid out at its own size, stretched again by fitDesk
    // Moved main window: the layout is made at the window's home place, then carried by the offset; the
    // areas to repaint are those of the moved window.
    const gemui::Point off = off_;
    const bool moved = off.x != 0 || off.y != 0;
    // The frame goes back home without repainting (translate); while it is there, each area the layout invalidates is
    // shifted by the offset, so that what gets repainted is where the window really is.
    if (moved) {
        frame_.translate(-off.x, -off.y);
        desk_.setInvalidateShift(off);
    }
    layoutHome();
    if (moved) {
        desk_.setInvalidateShift({});
        frame_.translate(off.x, off.y);
    }
    // The compact Player view follows the main window's height.
    if (!first_ && (player() || synth() || compactDesk_)) fitDesk();  // the compact Synth view too
    if (shortcuts_.shown() != shortcutsWanted()) layoutShortcuts();  // the view of a state read back
}

void MainWindow::placeEnvHz() {
    // At its natural width, which follows its text: "12800 ($3200)" and "_0.6" fit side by side.
    const gemui::Box e = epv_.box();
    const double right = labEp_.box().x + kRowW, uw = efUnit_.naturalWidth(), vw = efv_.naturalWidth();
    efUnit_.setBox({right - uw, e.y, uw, 16});
    efv_.setBox({right - uw - vw, e.y, vw, 16});
}

// Layout of the main window at its home place, redone at each refresh() and when a text of the SYSTEM frame changes:
// the widths follow the texts (track names, values, units) and the GENERATOR frame shows only the controls of the
// focused track's generator. Rows start at the inner edge of their frame, frame x + 12 (sx, ex, gx, yx below), and at
// y = 152 in the frames of the top row (30 px under their top edge, 122).
void MainWindow::layoutHome() {
    if (player()) return layoutPlayerView();  // the Player view lays out its own content
    const bool m3 = mode3();
    const int gen = generator();
    const bool drum = drumTrack();

    // Tabs: gap 3 px, All on / All off aligned to the right. Only the tracks of the Voices mode have a tab: the 4 of
    // Authentic 3ch, the 8 of Multi-PSG 2... (Indus, 10/11/2026 23:19, no greyed tab beyond them, in the
    // place's 16); in 32 ch, the tabs that do not fit before All on
    // scroll: < and > before All on, the focused track's tab brought into view when the focus changes, no space left
    // after the last tab.
    const double offW = allOff_.naturalWidth(), onW = allOn_.naturalWidth();
    const double onX = kWx + 962 - offW - 3 - onW;
    allOff_.setBox({kWx + 962 - offW, 88, offW, 24});
    allOn_.setBox({onX, 88, onW, 24});
    const int tabCount = voices();
    const double left = kWx + 18;
    for (Button& b : tabs_) b.setPadCut(0);
    double total = -3;
    for (int j = 0; j < tabCount; ++j) total += tabs_[size_t(j)].naturalWidth() + 3;
    const bool scroll = left + total > onX - 3;
    // Scrolling, the 22 tabs keep their room with the numbers in the 8×16 font at 16 px: 1 px less padding on either
    // side.
    if (scroll)
        for (Button& b : tabs_) b.setPadCut(1);
    const double prevW = tabPrev_.naturalWidth(), nextW = tabNext_.naturalWidth();
    const double right = scroll ? onX - 6 - nextW - 3 - prevW - 3 : onX - 3;
    // Last tab that fits from `first`: 22 at most when they scroll, the room left to < and > (Indus, 07/11/2026
    // 05:14).
    constexpr int kMaxTabs = 22;
    auto lastFit = [&](int first) {
        double x = left;
        int k = first;
        while (k < tabCount && (!scroll || k < first + kMaxTabs) && x + tabs_[size_t(k)].naturalWidth() <= right)
            x += tabs_[size_t(k++)].naturalWidth() + 3;
        return std::max(first, k - 1);
    };
    if (!scroll) tabFirst_ = 0;
    tabFirst_ = std::clamp(tabFirst_, 0, tabCount - 1);
    if (scroll && cur_ != tabRevealed_ && cur_ < tabCount) {
        if (cur_ < tabFirst_) tabFirst_ = cur_;
        while (cur_ > lastFit(tabFirst_)) ++tabFirst_;
    }
    tabRevealed_ = cur_;
    while (tabFirst_ > 0 && lastFit(tabFirst_ - 1) == tabCount - 1) --tabFirst_;
    while (tabFirst_ > 0 && lastFit(tabFirst_) < tabFirst_) --tabFirst_;
    const int last = lastFit(tabFirst_);
    double x = left;
    for (int j = 0; j < plugin::kTracks; ++j) {
        Button& b = tabs_[size_t(j)];
        const bool on = j >= tabFirst_ && j <= last;
        b.setVisible(on);
        if (!on) continue;
        const double w = b.naturalWidth();
        b.setBox({x, 88, w, 24});
        x += w + 3;
    }
    tabPrev_.setVisible(scroll);
    tabNext_.setVisible(scroll);
    // < and > at a fixed place, 6 px before All on, whatever tabs are shown (Indus, 09/11/2026 03:12; centred
    // between the last tab and All on before, which moved them with the widths of the tabs).
    const double arrows = prevW + 3 + nextW;
    const double ax = onX - 6 - arrows;
    tabPrev_.setBox({ax, 88, prevW, 24});
    tabNext_.setBox({ax + prevW + 3, 88, nextW, 24});
    tabPrev_.setEnabled(tabFirst_ > 0);
    tabNext_.setEnabled(last < tabCount - 1);
    // Synth view: the sound row in the place of the tabs, All on and All off; the window buttons of the
    // Studio windows hidden, the row centred again. Master FX after Track FX in both views (Indus, 04/11/2026 03:36).
    const bool syn = synth();
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labSound_, &soundPrev_, &soundNext_, &soundName_,
                                                                  &soundInit_, &soundRandom_})
        w->setVisible(syn);
    fxBtn_.setVisible(true);
    allOn_.setVisible(!syn);
    allOff_.setVisible(!syn);
    if (syn) {
        for (Button& b : tabs_) b.setVisible(false);
        for (Button* b : {&allOn_, &allOff_, &tabPrev_, &tabNext_}) b->setVisible(false);
        soundName_.setText(soundName());
        // The name's button as wide as the longest program name, so that the row does not move from sound to sound.
        double nameW = soundName_.naturalWidth();
        for (int p = 0; p < plugin::programCount(); ++p) {
            Button probe{plugin::programName(p) + " *"};
            probe.setRaw(true);  // measured as drawn: names of sounds, not translated
            nameW = std::max(nameW, probe.naturalWidth());
        }
        double sx0 = kWx + 18;
        const double lw = labSound_.naturalWidth();
        labSound_.setBox({sx0, 92, lw, 16});
        sx0 += lw + 12;
        for (Button* b : {&soundPrev_, &soundNext_, &soundName_, &soundInit_, &soundRandom_}) {
            const double w = b == &soundName_ ? nameW : b->naturalWidth();
            b->setBox({sx0, 88, w, 24});
            sx0 += w + (b == &soundNext_ ? 8 : 6);
        }
    }
    {
        // In the order of the sound's path (Indus, 22/11/2026, card « A : chemin du son »): the sound
        // (Patches, Arpeggiator, Modulation), the notes (Piano Roll, Tracker, Session, Sequencer, Song), the mix
        // (Track FX, Mixer, Master FX); the Synth view keeps its own (no notes, no Mixer).
        const std::vector<std::vector<Button*>> groups =
            syn ? std::vector<std::vector<Button*>>{{&winBtns_[6], &winBtns_[1], &winBtns_[2]}, {&winBtns_[3], &fxBtn_}}
                : std::vector<std::vector<Button*>>{{&winBtns_[6], &winBtns_[1], &winBtns_[2]},
                                                    {&winBtns_[4], &winBtns_[5], &sessionBtn_, &arrBtn_, &songBtn_},
                                                    {&winBtns_[3], &winBtns_[0], &fxBtn_}};
        for (Button* b : {&winBtns_[0], &winBtns_[4], &winBtns_[5], &arrBtn_, &songBtn_, &sessionBtn_})
            b->setVisible(!syn);  // Studio only
        for (Button* b : {&winBtns_[1], &winBtns_[2], &winBtns_[3], &winBtns_[6], &fxBtn_}) b->setVisible(true);
        // 6 px apart, 8 more between two groups; narrower gaps, down to 2 px and no more between the groups, when the
        // names are long (German).
        double namesW = 0;
        size_t count = 0;
        for (const auto& g : groups)
            for (Button* b : g) {
                b->setPadCut(0);  // their own padding first
                namesW += b->naturalWidth();
                ++count;
            }
        // Still too wide at 2 px apart (French and German in the 8×16 font at 16 px): the padding on either
        // side of each name narrowed, down to 2 px.
        if (const double over = namesW + 2.0 * double(count - 1) - 944; over > 0) {
            const int cut = std::min(6, int(std::ceil(over / (2.0 * double(count)))));
            namesW = 0;
            for (const auto& g : groups)
                for (Button* b : g) {
                    b->setPadCut(cut);
                    namesW += b->naturalWidth();
                }
        }
        const double between = double(groups.size() - 1);
        const double room = 944 - namesW;
        const double gap = std::clamp((room - 8 * between) / double(count - 1), 2.0, 6.0);
        const double extra = std::clamp((room - gap * double(count - 1)) / std::max(1.0, between), 0.0, 8.0);
        const double rowW = namesW + gap * double(count - 1) + extra * between;
        double bx = kWx + 18 + std::round((944 - rowW) / 2);
        for (size_t g = 0; g < groups.size(); ++g) {
            if (g) bx += extra;
            for (Button* b : groups[g]) {
                const double w = b->naturalWidth();
                b->setBox({std::round(bx), 532 + kPitchRows, w, double(b->naturalHeight())});
                bx += w + gap;
            }
        }
    }

    // SOURCE (frame as a flex column: 12 px between the rows).
    double y = 152;
    const double sx = kWx + 30;
    // Volume and Level as in ADSR: one label column, one value column, sliders as wide (item 104). The Source,
    // Voicing and Mode buttons start with these sliders (twelfth DAW test, item 159).
    // 8 px between the rows since the Attack noise row, 12 before.
    constexpr double kSrcGap = 8;
    // A rule across the frame, like that of GENERATOR, 4 px under the row above it and over the row under it: between
    // Voicing and Noise period, between Attack noise and Volume (Indus, 03/11/2026 21:26).
    const auto rule = [&y](gemui::Widget& r) {
        r.setBox({kWx + 20, y - kSrcGap + 4, 224.5, 2});
        y += 4 + 2 + 4 - kSrcGap;
    };
    y += placeRow(sx, y, {label(labSrc_, 58), button(srcSel_)}) + kSrcGap;
    y += placeRow(sx, y, {label(labPoly_, 58), button(polySel_)}) + kSrcGap;
    rule(srcSeps_[0]);
    // The Noise title over Period and Attack, both in the label column of Volume and Level: their four sliders as wide
    // as each other (Indus, 04/11/2026 01:29).
    y += placeRow(sx, y, {label(labNoise_)}) + kSrcGap;
    y += placeRow(sx, y, {label(labNp_, 58), slider(np_), value(npv_)}) + kSrcGap;
    y += placeRow(sx, y, {label(labAtkNoise_, 58), slider(atkNoise_), value(atkNoisev_)}) + kSrcGap;
    rule(srcSeps_[1]);
    y += placeRow(sx, y, {label(labVol_, 58), slider(vol_), value(volv_)}) + kSrcGap;
    y += placeRow(sx, y, {label(labVm_, 58), button(vmSel_)}) + kSrcGap;
    placeRow(sx, y, {label(labLevel_, 58), slider(level_), value(levelv_)});

    // ENVELOPE (frame as a block: collapsed margins, 6 px; kRowSpread more since the frame is taller).
    const double ex = kWx + 268.5;
    y = 152;
    // The slider over the whole row, its value on the row of EP = (eighth DAW test, item 95).
    y += placeRow(ex, y, {label(labEf_, 64), slider(ef_)}) + 6 + kRowSpread;
    // Shape R13 under EP = as the other rows, without the prototype's 10 px space (sixth DAW test, item 57).
    y += placeRow(ex, y, {label(labEp_), value(epv_)}) + 6 + kRowSpread;
    placeEnvHz();
    placeRow(ex, y, {label(shapeLab_, 72), button(shapeSel_)});

    // PITCH (VIBRATO earlier), under SOURCE: On/Off, Depth, Rate, Delay, Glide, Sweep, Time.
    y = 420;
    y += placeRow(sx, y, {label(labVibOn_, 58), button(vibOn_)}) + 6;
    // Depth and Rate: a label column as wide as "Depth", not the 58 px of the On/Off row, for wider sliders, both as
    // wide (twelfth DAW test, item 158).
    double vw = 0;
    for (const Label* l : {&labDepth_, &labRate_, &labDelay_, &labGlide_, &labSweep_, &labTime_})
        vw = std::max(vw, l->naturalWidth());
    y += placeRow(sx, y, {label(labDepth_, vw), slider(vibDepth_), value(vibDepthv_), unit(depthUnit_)}) + 6;
    y += placeRow(sx, y, {label(labRate_, vw), slider(vibRate_), value(vibRatev_), unit(rateUnit_)}) + 6;
    y += placeRow(sx, y, {label(labDelay_, vw), slider(vibDelay_), value(vibDelayv_), unit(delayUnit_)}) + 6;
    // A rule across the frame between Delay and Glide, 4 px from each, like those of SOURCE (Indus, 03/11/2026 21:28);
    // kPitchGrowth counts its 4 px.
    vibSep_.setBox({kWx + 20, y - 6 + 4, 224.5, 2});
    y += 4 + 2 + 4 - 6;
    y += placeRow(sx, y, {label(labGlide_, vw), slider(glide_), value(glidev_), unit(glideUnit_)}) + 6;
    y += placeRow(sx, y, {label(labSweep_, vw), slider(sweep_), value(sweepv_), unit(sweepUnit_)}) + 6;
    placeRow(sx, y, {label(labTime_, vw), slider(sweepTime_), value(sweepTimev_), unit(timeUnit_)});

    // ADSR, under ENVELOPE, its rows kRowSpread px further apart since it is taller.
    y = kAdsrY + 30;
    for (size_t k = 0; k < 4; ++k)
        y += placeRow(ex, y, {label(adsrLab_[k]), slider(adsr_[k]), value(adsrv_[k]), unit(adsrUnit_[k])}) + 6 +
             kRowSpread;
    placeRow(ex, y, {label(adsrModeLab_, 58), button(adsrMode_), hintItem(adsrHint_)});

    // GENERATOR.
    const double gx = kWx + 507;
    placeRow(gx, 152, {label(labType_), button(fxSel_)});
    const bool sid = gen == int(Generator::Sid), digi = gen == int(Generator::Digidrum),
               cdrum = gen == int(Generator::Chipdrum), pcm = gen == int(Generator::Dma);
    const bool sync = gen == int(Generator::SyncBuzzer), fm = gen == int(Generator::Fm);
    // A Chip Voice: its sync square, its Timer ratio and Own shown while it is on.
    const bool chipV = gen == int(Generator::Chip);
    const bool chipTimer = chipV && extras_.tracks[size_t(cur_)].patch.syncSquare;
    genSep_.setVisible(sid || digi || cdrum || pcm || sync || fm || chipV);
    labDmaSlot_.setVisible(pcm);
    for (int i = 0; i < kDmaPageSlots; ++i)  // the last page ends at the project's count
        dmaSlots_[size_t(i)].setVisible(pcm && dmaPage_ * kDmaPageSlots + i < slotCount(plugin::SlotKind::Dma));
    dmaPrev_.setVisible(pcm);
    dmaNext_.setVisible(pcm);
    dmaEdit_.setVisible(pcm);
    dmaWave_.setVisible(pcm);
    dmaHint_.setVisible(pcm);
    // Timer ratio: the SID Voice's and the FM Voice's; SID min vol, the SID Voice's.
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labRatio_, &ratio_, &ratioX_, &ratiov_})
        w->setVisible(sid || fm || chipTimer);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labSyncSq_, &syncSq_}) w->setVisible(chipV);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labVmin_, &vmin_, &vminv_}) w->setVisible(sid);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labOwnHz_, &ownHzv_})
        w->setVisible(sid || fm || sync || chipTimer);
    // Own rate at the right end of a row placed from y.
    auto placeOwnHz = [&](double top) {
        const double w = labOwnHz_.naturalWidth() + 8 + ownHzv_.naturalWidth();
        placeRow(gx + kRowW - w, top, {label(labOwnHz_), value(ownHzv_)}, w);
    };
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labFmWave_, &fmScale_, &fmWave_, &labFmSteps_,
                                                                  &fmSteps_, &fmStepsv_, &fmHint_})
        w->setVisible(fm);
    // The bars and Steps hidden with Base, the plain square (Indus, 24/10/2026 20:30); Period only with Sine
    // (and Bounce), Width only with Square (16:19; the menu's forms).
    const WaveForm form = waveForm();
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labSidWave_, &waveForm_}) w->setVisible(sid);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&sidWave_, &labWaveSteps_, &waveSteps_, &waveStepsv_})
        w->setVisible(sid && form != WaveForm::Base);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labWavePeriod_, &wavePeriod_, &wavePeriodv_})
        w->setVisible(sid && ymengine::sineForm(form));
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labWaveWidth_, &waveWidth_, &waveWidthv_})
        w->setVisible(sid && form == WaveForm::Square);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labBuzzLen_, &buzzLen_, &buzzLenv_})
        w->setVisible(sync);
    buzzView_.setVisible(sync);
    for (Button& b : buzzStep_) b.setVisible(sync);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labBuzTune_, &buzTuned_, &labBuzN_, &buzN_, &buzNv_,
                                                                  &labBuzD_, &buzD_, &buzDv_, &labBuzFine_, &buzFine_,
                                                                  &buzFinev_, &buzPresets_, &labBuzTb_, &buzTbOn_,
                                                                  &buzTbShape_, &labBuzTbDet_, &buzTbDet_, &buzTbDetv_})
        w->setVisible(sync);
    buzPad_.setVisible(sync || sid);  // the SID's wave on a square at period 0 too
    labBuzPad_.setVisible(sync || sid);
    // The sub-oscillator: the generators that play a square.
    const bool squareGen = gen == int(Generator::Chip) || sid || fm;
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labSub_, &subOn_, &subSel_, &labSubVol_, &subVol_,
                                                                  &subVolv_})
        w->setVisible(squareGen);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labKitInst_, &kitInstSel_, &kitPlay_, &kitReset_,
                                                                  &kitBank_, &kitName_})
        w->setVisible(cdrum);
    const int kitRows = KitWindow::rowsOf(kit_.inst());
    for (int i = 0; i < KitWindow::kMaxRows; ++i)
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&kitRows_[size_t(i)].label,
                                                                      &kitRows_[size_t(i)].slider,
                                                                      &kitRows_[size_t(i)].value})
            w->setVisible(cdrum && i < kitRows);
    kitChoke_.setVisible(cdrum && KitWindow::chokeOf(kit_.inst()));
    labSlot_.setVisible(digi);
    for (Button& b : slots_) b.setVisible(digi);
    digiPrev_.setVisible(digi);
    digiNext_.setVisible(digi);
    digiEdit_.setVisible(digi);
    drumWave_.setVisible(digi);
    digiHint_.setVisible(digi);
    labDigiCh_.setVisible(digi && m3);
    digiChSel_.setVisible(digi && m3);
    digiChHint_.setVisible(digi && m3);
    // First row of every generator's settings, 2 px under the rule of Type (y 180), the SID Voice's and the others'
    // lined up (Indus, 11/11/2026 18:39-18:45; 208 before; 198 under the rule at y 190 earlier).
    constexpr double kGenTop = 182;
    if (chipV) {
        // The sync square: its switch, then Timer ratio and Own as the SID Voice's.
        y = kGenTop;
        y += placeRow(gx, y, {label(labSyncSq_), button(syncSq_)}) + 8;
        placeOwnHz(y);
        y += placeRow(gx, y, {label(labRatio_)}) + 6;
        placeRow(gx, y, {slider(ratio_), {&ratioX_, ratioX_.naturalWidth()}, value(ratiov_, 0)});
    }
    if (sid) {
        // From Timer ratio to Width, 14 px higher (Indus, 11/11/2026 18:39): 8 px under the rule of Type and 8 px
        // over SID wave, so that Width (Square) ends above the rule of Sub osc.
        y = kGenTop;
        placeOwnHz(y);
        y += placeRow(gx, y, {label(labRatio_)}) + 6;
        y += placeRow(gx, y, {slider(ratio_), {&ratioX_, ratioX_.naturalWidth()}, value(ratiov_, 0)}) + 6;
        // YM Pad, a check box after its name at the right of SID min vol's row, as Own on Timer ratio's
        // (a button at the right of the SID wave row before, where its name leaves no room).
        const double padW = buzPad_.naturalWidth(), padH = double(buzPad_.naturalHeight());
        const double vminH = placeRow(gx, y, {label(labVmin_)});
        buzPad_.setBox({gx + kRowW - padW, y + std::round((vminH - padH) / 2), padW, padH});
        labBuzPad_.setBox({gx + kRowW - padW - 8 - labBuzPad_.naturalWidth(), y, labBuzPad_.naturalWidth(), 16});
        y += vminH + 6;
        y += placeRow(gx, y, {slider(vmin_), value(vminv_)}) + 8;
        // The SID wave of the former Timer Wave window, centred (sixth DAW test, items 53 and 80), the
        // menu of its forms after its name (24/10/2026).
        y += placeRow(gx, y, {label(labSidWave_), button(waveForm_)});
        y += 6;
        sidWave_.setBox({gx + std::round((kRowW - SidWaveGrid::kWidth) / 2), y, double(SidWaveGrid::kWidth),
                         double(SidWaveGrid::kHeight)});
        y += SidWaveGrid::kHeight + 8;
        // Steps on the line of its label (Indus, 24/10/2026 17:42; above it before), then right under it
        // (17:43), in the same place, the period of the sine or the width of the square, the one of
        // the form chosen; the three sliders lined up after the widest label.
        const double lw = std::max({labWaveSteps_.naturalWidth(), labWavePeriod_.naturalWidth(),
                                    labWaveWidth_.naturalWidth()});
        y += placeRow(gx, y, {label(labWaveSteps_, lw), slider(waveSteps_), value(waveStepsv_)}) + 6;
        placeRow(gx, y, {label(labWavePeriod_, lw), slider(wavePeriod_), value(wavePeriodv_)});
        placeRow(gx, y, {label(labWaveWidth_, lw), slider(waveWidth_), value(waveWidthv_)});
    }
    if (fm) {
        // As the SID Voice's: Timer ratio, then the wave centred and its Steps; the multiples under them.
        y = kGenTop;
        placeOwnHz(y);
        y += placeRow(gx, y, {label(labRatio_)}) + 6;
        y += placeRow(gx, y, {slider(ratio_), {&ratioX_, ratioX_.naturalWidth()}, value(ratiov_, 0)}) + 12;
        y += placeRow(gx, y, {label(labFmWave_), button(fmScale_)}) + 6;  // the menu of its scales
        // Two rows of values in Semitones.
        fmWave_.setBox({gx + std::round((kRowW - SidWaveGrid::kWidth) / 2), y, double(SidWaveGrid::kWidth),
                        double(fmWave_.height())});
        y += fmWave_.height() + 8;
        y += placeRow(gx, y, {label(labFmSteps_), slider(fmSteps_), value(fmStepsv_)}) + 6;
        placeParagraph(fmHint_, gx, y);
    }
    if (sync) {
        // The Buzzer window's settings (third DAW test, item 28): sliders aligned after the widest label.
        const double lw = labBuzTune_.naturalWidth();
        y = kGenTop;
        placeOwnHz(y);
        y += placeRow(gx, y, {label(labBuzTune_, lw), button(buzTuned_)}) + 6;
        y += placeRow(gx, y, {label(labBuzN_, lw), slider(buzN_), value(buzNv_)}) + 6;
        y += placeRow(gx, y, {label(labBuzD_, lw), slider(buzD_), value(buzDv_)}) + 6;
        y += placeRow(gx, y, {label(labBuzFine_, lw), slider(buzFine_), value(buzFinev_)}) + 8;
        // YM Pad, a check box after its name, at the left; Presets, a menu, at the right (Indus, 23/11/2026 09:03,
        // points 2 and 3; three buttons centred in the frame before).
        buzPresets_.setPadding(-1, -1);
        const double presetsH = double(buzPresets_.naturalHeight());
        // A check box after its name, a menu as tall as Presets at the right of the row (one placement).
        const auto switchMenuRow = [&](Label& name, Button& box, Button& menu) {
            const double rowH = placeRow(gx, y, {label(name), button(box)});
            const double menuW = menu.naturalWidth();
            menu.setBox({gx + kRowW - menuW, y + std::round((rowH - presetsH) / 2), menuW, presetsH});
            y += rowH + 8;
        };
        switchMenuRow(labBuzPad_, buzPad_, buzPresets_);
        // Timer B, its R13 shape at the right, as tall as Presets; its detune under it (Indus, 23/11/2026 10:30-10:45,
        // points 4 and 5, mock-up B; in the Timer B window before).
        switchMenuRow(labBuzTb_, buzTbOn_, buzTbShape_);
        y += placeRow(gx, y, {label(labBuzTbDet_), slider(buzTbDet_), value(buzTbDetv_)}) + 8;
        // Its steps, from the former Timer Wave window (sixth DAW test, items 54 and 80): four buttons
        // across the frame, the shape's icon alone, 4 px lower and 3 px apart since Timer B joined the frame.
        const double bw = std::floor((kRowW - 3 * 4) / 4), bh = icons::kShapes[0].bitmap().h + 4;
        constexpr double kStepGap = 3;
        const double bx = gx + std::round((kRowW - (4 * bw + 3 * 4)) / 2);
        for (int k = 0; k < ymengine::kBuzzSteps; ++k)
            buzzStep_[size_t(k)].setBox({bx + (k % 4) * (bw + kStepGap), y + (k / 4) * (bh + kStepGap), bw, bh});
        constexpr int kStepRows = (ymengine::kBuzzSteps + 3) / 4;  // four rows of four
        y += kStepRows * bh + (kStepRows - 1) * kStepGap + 8;
        // The R13 / EP menu of what they show at the end of the Steps row, in place of its unit.
        placeRow(gx, y, {label(labBuzzLen_), slider(buzzLen_), value(buzzLenv_), button(buzzView_)});
    }
    if (cdrum) {
        // The Drum Kit window's content: the drum's menu, its settings lined up after the widest label of all
        // the drums (the sliders keep their width from one drum to the next), the three buttons centred, the kit's
        // name under them.
        double lw = labKitInst_.naturalWidth();
        for (int k = 0; k < ymengine::kDrumSlots; ++k)
            for (int i = 0; i < KitWindow::rowsOf(k); ++i)
                lw = std::max(lw, gemui::Font::width(KitWindow::rowLabel(k, i), kitRows_[0].label.px()));
        y = kGenTop;
        y += placeRow(gx, y, {label(labKitInst_, lw), button(kitInstSel_)}) + 8;
        for (int i = 0; i < kitRows; ++i) {
            KitRow& r = kitRows_[size_t(i)];
            y += placeRow(gx, y, {label(r.label, lw), slider(r.slider), value(r.value)}) + 6;
        }
        if (KitWindow::chokeOf(kit_.inst())) {
            kitChoke_.setBox({gx, y, kitChoke_.naturalWidth(), double(kitChoke_.naturalHeight())});
            y += kitChoke_.naturalHeight() + 6;
        }
        y += 6;
        const double btnW = kitPlay_.naturalWidth() + kitReset_.naturalWidth() + kitBank_.naturalWidth() + 2 * 8;
        y += placeRow(gx + std::round((kRowW - btnW) / 2), y, {button(kitPlay_), button(kitReset_), button(kitBank_)});
        placeRow(gx, y, {hintItem(kitName_)});
    }
    // The eight pads, or the eight samples of a page: "Slots" above them (Indus, 09/11/2026 02:42; beside
    // them when it left room before), then a 4-column grid (4 px gaps) with the arrows that turn the pages
    // on its left and right, centred on the height of its two rows (Indus, 09/11/2026 02:39; on
    // their own row under it before), the whole centred in the frame. Returns the grid's width; y goes below it.
    auto padGrid = [&](gemui::Label& lab, std::span<Button> bs, Button& prev, Button& next) {
        const int rows = int(bs.size() + 3) / 4;
        const double slotW = bs[0].naturalWidth(), slotH = bs[0].naturalHeight();
        const double gridW = 4 * slotW + 3 * 4, gridH = rows * slotH + (rows - 1) * 4;
        const double aw = prev.naturalWidth(), ah = prev.naturalHeight(), rowW = aw + 4 + gridW + 4 + aw;
        const double rowX = gx + std::round((kRowW - rowW) / 2);
        lab.setBox({gx, kGenTop, lab.naturalWidth(), 16});
        const double top = kGenTop + 16 + 6;
        const double gridX = rowX + aw + 4, arrowY = top + std::round((gridH - ah) / 2);
        prev.setBox({rowX, arrowY, aw, ah});
        next.setBox({gridX + gridW + 4, arrowY, aw, ah});
        for (size_t k = 0; k < bs.size(); ++k)
            bs[k].setBox({gridX + double(k % 4) * (slotW + 4), top + double(k / 4) * (slotH + 4), slotW, slotH});
        y = top + gridH + 16;  // 16 px to ST channel or the drawing of the sample (Indus, 09/11/2026 02:43)
        return gridW;
    };
    // The samples button under the drawing of the sample, as wide as the grid of the slots (wider when its text in the
    // interface language needs it) and centred in the frame (Indus, 08/11/2026 03:35); the note under it.
    auto samplesButton = [&](Button& b, double gridW) {
        // As wide as the grid: a name a little wider (the 8×16 font at 16 px) narrows its padding first.
        b.setPadCut(0);
        if (const double over = b.naturalWidth() - gridW; over > 0 && over <= 12) b.setPadCut(int(std::ceil(over / 2)));
        const double h = b.naturalHeight(), w = std::min(kRowW, std::max(gridW, b.naturalWidth()));
        b.setBox({gx + std::round((kRowW - w) / 2), y, w, h});
        y += h + 6;
    };
    if (digi) {
        const double gridW = padGrid(labSlot_, slots_, digiPrev_, digiNext_);
        if (m3) {
            // Wrapped row: "ST channel" and the button, then the note across the width of the frame.
            const double h1 = placeRow(gx, y, {label(labDigiCh_), button(digiChSel_)});
            y += h1 + 8 + 6;
            y += placeParagraph(digiChHint_, gx, y) + 6;
        }
        drumWave_.setBox({gx, y, kRowW, 48});
        y += 48 + 6;
        samplesButton(digiEdit_, gridW);
        placeParagraph(digiHint_, gx, y);
    }
    if (pcm) {
        // Same grid and margins as the Digidrum pads.
        const double gridW = padGrid(labDmaSlot_, dmaSlots_, dmaPrev_, dmaNext_);  // pages of eight samples
        // Drawing of the sample, as the Digidrum frame shows its slot (item 20).
        dmaWave_.setBox({gx, y, kRowW, 48});
        y += 48 + 6;
        samplesButton(dmaEdit_, gridW);
        placeParagraph(dmaHint_, gx, y);
    }

    // The sub-oscillator at the bottom of the frame, 12 px above its edge: Sub osc and its menu, then
    // Sub vol, their controls lined up after the wider label; a rule across the frame just above them (Indus,
    // 05/11/2026 17:29), 8 px over Sub osc as the instrument's was over its row.
    subSep_.setVisible(squareGen);
    if (squareGen) {
        const double lw = std::max(labSub_.naturalWidth(), labSubVol_.naturalWidth());
        const double rowH = std::max(16.0, double(subSel_.naturalHeight()));
        double sy = genFs_.box().bottom() - 12 - 16 - 6 - rowH;
        subSep_.setBox({kWx + 497, sy - 8 - 2, 224.5, 2});
        sy += placeRow(gx, sy, {label(labSub_, lw), button(subOn_), button(subSel_)}) + 6;
        placeRow(gx, sy, {label(labSubVol_, lw), slider(subVol_), value(subVolv_)});
    }

    // INSTRUMENT: the Instruments button and the number, then the name across the frame, the first row 30 px
    // under the frame's top edge as in the other frames; under GENERATOR, at its left margin.
    const double ix = gx;
    insNum_.setMinWidth(Button{"$00"}.naturalWidth());
    insNum_.setPopup(true);  // a GEM pop-up: a click opens the list of instruments (Indus, 22/11/2026)
    const double insY = insFs_.box().y + 30;
    placeRow(ix, insY, {button(insOpen_), button(insNum_)});
    // The name field: one underscore per character it takes (16), as a GEM name template.
    const double nameW = std::round(gemui::Font::advance(insName_.px())) * plugin::kInstrumentNameMax;
    insName_.setBox({ix, insY + insOpen_.naturalHeight() + 6, nameW, insName_.naturalHeight()});

    // SYSTEM.
    const double yx = kWx + 745.5;
    y = 152;
    // Voices and Computer: their buttons start together, after the widest label (thirteenth DAW test, item 161).
    const double sw = std::max(labVoices_.naturalWidth(), labComputer_.naturalWidth());
    y += placeRow(yx, y, {label(labVoices_, sw), button(modeSel_)}) + 12;
    // Computer row under Voices (Indus's choice), in the place of the prototype's Clock row, which went to
    // Settings > MIDI (Indus, 29/10/2026 19:46): the following rows keep the prototype's places.
    y += placeRow(yx, y, {label(labComputer_, sw), button(compSel_)}) + 12;
    y += placeRow(yx, y, {label(labMaster_), slider(master_), value(masterv_)}) + 12;
    y += placeRow(yx, y, {label(labLeds_), {&leds_, 126, 28}}) + 12;
    const double noteH = placeRow(yx, y, {label(labNote_), label(tpread_)}) + 12;
    // Options > Note monitor: hidden, the SYSTEM frame keeps its size, nothing moves but the MIDI monitor.
    const bool note = noteShown();
    labNote_.setVisible(note);
    tpread_.setVisible(note);
    // MIDI monitor under Note (Indus, 28/10/2026 00:13), in Note's place when Note is hidden: its label, then its
    // box of whole lines down to the bottom of the frame, 12 px above its line at least.
    if (note) y += noteH;
    // Clear on the label's line, against the right edge of the box.
    y += placeRow(yx, y, {{&labMidi_, -1, double(labMidi_.px())}, button(midiClear_)}) + 6;
    const double lines = std::floor((122 + 400 + kPitchRows - 12 - y - 8) / MidiLog::kLine);
    midiLog_.place({yx, y, kRowW, lines * MidiLog::kLine + 8});
    const bool midi = midiShown();
    labMidi_.setVisible(midi);
    midiClear_.setVisible(midi);
    midiLog_.setVisible(midi);

    // Oscilloscope (Options > Oscilloscope, twelfth DAW test, item 149) and register monitor (Options >
    // Register monitor): hidden, what follows moves up by its height and its margin; keyboard or pads, bottom
    // row, height of the window.
    const bool scope = scopeShown(), regs = regsShown(), spec = spectrumShown();
    const double up = scope || spec ? 0 : 100, below = up + (regs ? 0 : 50);
    // Its two buttons on either side, Merge at its left and Main/Track at its right, as wide as the widest text and
    // in the middle of its height: the oscilloscope is centred in the window (Indus, 29/10/2026 13:59).
    // Each a title over its check box, the column as wide as the wider title.
    const double sbw = std::max(labScopeSrc_.naturalWidth(), labScopeMerge_.naturalWidth());
    const double sbh = 16 + 4 + gemui::CheckBox::kBox;
    scope_.setVisible(scope);
    const double low = kPitchRows;  // under the frames
    // The spectrum analyser: beside the oscilloscope, each over half of its place, or alone in it.
    const double areaX = kWx + 18 + sbw + 8, areaW = 944 - 2 * (sbw + 8);
    const double scopeW = spec ? std::floor((areaW - 8) / 2) : areaW;
    scope_.place({areaX, 566 + low, scopeW, 90});
    scope_.setSplitEdges(0, 0);  // the halves of its canvas
    spectrum_.setVisible(spec);
    if (spec) {
        const double sx = scope ? areaX + scopeW + 8 : areaX;
        spectrum_.setBox({sx, 566 + low, areaX + areaW - sx, 90});
    }
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&scopeSrc_, &scopeMerge_, &labScopeSrc_, &labScopeMerge_})
        w->setVisible(scope || spec);
    const auto column = [&](gemui::Label& l, Button& b, double x) {
        const double y = 566 + low + std::round((90 - sbh) / 2);
        l.setBox({x + std::round((sbw - l.naturalWidth()) / 2), y, l.naturalWidth(), 16});
        const double kb = gemui::CheckBox::kBox;
        b.setBox({x + std::round((sbw - kb) / 2), y + 20, kb, kb});
    };
    column(labScopeMerge_, scopeMerge_, kWx + 18);
    column(labScopeSrc_, scopeSrc_, kWx + 18 + 944 - sbw);
    regs_.setVisible(regs);
    regs_.setBox({kWx + 18, 666 + low - up, 944, 40});
    kbd_.setBox({kWx + 18, 716 + low - below, 944, 110});
    // The wheels as wide as those of the Tracker and the Piano Roll (Indus, 15/11/2026 12:33): their keys are
    // 1/28 of a keyboard of 1266 px at the windows' minimum width, 44 px (the wheel 28 px, 8 px on each side).
    kbd_.setWheelSlot(kWheelSlot);
    pads_.setBox({kWx + 18, 714 + low - below, 944, 56});
    // Options > Keyboard (Indus, 13/11/2026 22:05): hidden, the keyboard or the pads and their row go, the
    // window ending as far under what is left as under that row.
    const bool keys = keysShown();
    kbd_.setVisible(!drum && keys);
    pads_.setVisible(drum && keys);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labLatch_, &latchBtn_, &labLayer_, &layerBtn_,
                                                                  &octDown_, &octUp_, &octv_, &kbdMap_})
        w->setVisible(keys);
    // 6 px under the pads (714 + 56) or the keyboard (716 + 110): the window is shorter for a percussion track.
    const double y0 = !keys ? 676 + low - below : (drum ? 776 : 832) + low - below;
    double bx = kWx + 18;
    // [-] Octave 2-5 [+] (Indus, 15/11/2026 22:45), 18 px after Layer.
    // Latch and Layer: each its name then its check box, Layer 12 px further.
    for (gemui::Widget* b : std::initializer_list<gemui::Widget*>{&labLatch_, &latchBtn_, &labLayer_, &layerBtn_,
                                                                  &octDown_, &octv_, &octUp_}) {
        if (b == &octDown_) bx += 18;  // margin-left
        if (b == &labLayer_) bx += 12;
        const auto* l = dynamic_cast<const gemui::Label*>(b);
        const bool name = b == &labLatch_ || b == &labLayer_, box = b == &latchBtn_ || b == &layerBtn_;
        const double w = l     ? l->naturalWidth()
                         : box ? static_cast<Button*>(b)->naturalWidth()
                               : std::max(24.0, static_cast<Button*>(b)->naturalWidth());
        b->setBox({bx, y0 + (l ? 10 : 6), w, l ? 16.0 : 24.0});
        bx += w + (name ? 8 : 6);
    }
    const double mapW = kbdMap_.naturalWidth();
    kbdMap_.setBox({kWx + 962 - mapW, y0 + 6, mapW, 24});
    // Without the prototype's help line, the window ends kHelpLine px higher: same margin under the buttons
    // as the prototype under that line.
    frame_.setBox({kWx, kWinY, kWinW, y0 + 88 - kHelpLine - kWinY});
}

// The Player view (Indus, 04/11/2026 08:19-08:21): its frames in the place of the tabs and of the instrument's
// frames, the oscilloscope and the register monitor under them as Options shows them, nothing else of the window. The
// widgets of the other views it hides are kept (playerHidden_) and shown again when it is left (leavePlayerView), the
// next layout hiding those their view does not show.
void MainWindow::layoutPlayerView() {
    if (!playerView_.active()) {
        ymWin_.hide();  // its controls are the view's; the tune plays on
        hidePlayerWindows();
        playerView_.setActive(true);
    }
    // Mini: a narrower window.
    const bool mini = PlayerPanel::viewOf(host_) == 2;
    const int winW = mini ? PlayerPanel::kMiniWinW : kWinW, contentW = winW - 36;
    double y = playerView_.layout(kWx + 18, 88, contentW);
    const bool scope = scopeShown(), regs = regsShown() && !playerView_.mini();  // Mini: neither
    // The oscilloscope over the whole width, without Merge and Main / Track: the player's output, mono on the
    // ST, left and right on the STE; the spectrum analyser at its right.
    y = playerView_.placeScope(scope_, scope, kWx + 18, y, contentW);
    regs_.setVisible(regs);
    if (regs) {
        y += 10;
        regs_.setBox({kWx + 18, y, double(contentW), 40});
        y += 40;
    }
    // The volume at the bottom of the window (Indus, 05/11/2026 02:19), Compact at its right.
    y = playerView_.layoutVolume(kWx + 18, y + 12, contentW);
    for (gemui::Widget* w : frame_.children()) {
        if (!w->visible() || w == &title_ || w == &scope_ || w == &regs_ || playerView_.owns(w))
            continue;
        w->setVisible(false);
        if (std::find(playerHidden_.begin(), playerHidden_.end(), w) == playerHidden_.end()) playerHidden_.push_back(w);
    }
    frame_.setBox({kWx, kWinY, double(winW), y + 18 - kWinY});
}

void MainWindow::leavePlayerView() {
    playerView_.setActive(false);
    for (gemui::Widget* w : playerHidden_) w->setVisible(true);
    playerHidden_.clear();
    if (host_.ymPlayer().loaded) ymWin_.show();  // the tune left playing, in its window again
}

void MainWindow::hidePlayerWindows() {
    // The other open windows hidden, in their stacking order (Indus, 05/11/2026 02:03), before the desktop
    // becomes compact: they keep their places.
    bool any = false;
    for (gemui::Widget* w : children())
        if (auto* f = dynamic_cast<gemui::FloatWindow*>(w); f && f != &ymWin_ && f->visible()) {
            f->setVisible(false);
            any = true;
            if (std::find(playerWindows_.begin(), playerWindows_.end(), f) == playerWindows_.end())
                playerWindows_.push_back(f);
        }
    if (any) syncWindowButtons();
}

void MainWindow::showPlayerWindows() {
    // After the desktop took its size again (fitDesk): the windows at their places, in their order, the one in front
    // last.
    std::vector<gemui::FloatWindow*> shown;
    shown.swap(playerWindows_);
    for (gemui::FloatWindow* f : shown) {
        if (f->visible()) continue;
        if (f == &settings_) {  // as it was left: its changes still undone by Cancel
            settings_.open();
            settings_.refresh();
        } else {
            showWindow(f);
        }
    }
    syncWindowButtons();
}

// Live data published by the audio thread (EngineStatus, read through Host::engineStatus only when something new
// came): voice LEDs, period of the last note attacked, ADSR position of each note sounding, oscilloscope, instruments
// chosen by Program Change, MIDI clock state, then the same for the floating windows that show live data.
void MainWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    static_assert(VoiceLeds::kCount == plugin::kTracks);
    // Listen of the subsong box is kept out of this status by the host: what the project
    // plays still shows.
    leds_.setState(t.active, voices(), ledsShown());
    surface_.status(t);  // the surface's meters
    surfaceXt_.status(t);
    // Note: TP and the tone frequency clock / (16 × TP).
    if (t.noteSerial != noteSerial_ && t.notePeriod > 0) {
        noteSerial_ = t.noteSerial;
        lastTp_ = t.notePeriod;
        const double clk = plugin::chipClock(values_).hz();
        const double was = tpread_.naturalWidth();
        tpread_.setText("TP=" + std::to_string(t.notePeriod) + " -> " +
                        fmt("%.2f Hz", clk / (16.0 * t.notePeriod)));
        // Laid out again only when its width changed (optimisation review 27/11/2026, OU6): nothing follows it on its
        // row, and setText repaints it.
        if (tpread_.naturalWidth() != was) layout();
    }
    // No voice sounds any more, its release ended: "Note -", as at launch (Indus, 26/10/2026 04:00-04:02).
    if (!t.noteSounding && tpread_.text() != "-") {
        const double was = tpread_.naturalWidth();
        tpread_.setText("-");
        if (tpread_.naturalWidth() != was) layout();
    }
    // A note held on screen, Latch or not, whose voice the sequencer took no longer sounds: its key lets go (Indus,
    // 25/10/2026 19:41). In 16 to 64 channels the engine moves such a note to a free voice instead.
    for (int n = 0; n < 128; ++n)
        if (t.manualCut[size_t(n)] != manualCut_[size_t(n)]) {
            manualCut_[size_t(n)] = t.manualCut[size_t(n)];
            forceRelease(n);
        }
    std::array<AdsrCurve::LivePoint, plugin::kEnvPoints> live;  // one per note sounding on the track
    const int points = std::min<int>(t.envCount, plugin::kEnvPoints);
    for (int k = 0; k < points; ++k) live[size_t(k)] = {t.env[size_t(k)].stage, t.env[size_t(k)].level};
    curve_.setLive(std::span(live.data(), size_t(points)));
    if (!scopeFeed_) scopeFeed_ = std::make_unique<plugin::EngineStatus>();
    *scopeFeed_ = t;
    refreshScope();
    playerView_.feedMeters(t);  // VOICES' meters in 16 to 64 channels
    // The spectrum of the main output: left and right where the output is stereo, as the oscilloscope's Main.
    // Main and Merge too (Indus, 19/11/2026 05:29): the focused track, one view of left and right. Its sound
    // at the output's rate, which the engine keeps while it is asked for (Indus, 02/12/2026: « quand Main est
    // désactivé, il manque environ 1/3 du spectre (la partie la plus aigüe) »); its 128 points at 6 kHz, up
    // to 3 kHz, until it comes.
    const int full = spectrum_.visible() && !player() && scopeTrack() ? cur_ : -1;
    if (full != focusScope_) {
        focusScope_ = full;
        host_.focusScope(full);
    }
    if (spectrum_.visible() && !player()) {
        const bool kept = scopeTrack() && t.trackFullOf == cur_ && t.sampleRate > 0;  // kept mono
        spectrum_.setStereo(!kept && scopeStereo() && !scopeMerged());
        if (kept) {
            spectrum_.push(std::span<const float>(t.trackFull), t.sampleRate);
        } else if (scopeTrack()) {
            spectrum_.push(t.trackScope[size_t(cur_)], t.trackSide[size_t(cur_)], uint32_t(ymengine::Engine::kScopeRate));
        } else {
            spectrum_.push(t.scope, t.scopeSide, t.sampleRate);
        }
    }
    if (t.program != program_) {
        program_ = t.program;
        refreshRegisters();
    }
    // SYNC / STOP (st.run of the prototype): MIDI clock received running (Start, Continue) or stopped.
    if (midiClockShown_ && int(t.seq.clockRunning) != clockRun_) {
        clockRun_ = int(t.seq.clockRunning);
        settings_.refreshClock();
    }
    seq_.refreshEngineStatus(t);
    tracker_.refreshEngineStatus(t);
    arrange_.refreshEngineStatus(t);
    session_.refreshEngineStatus(t);
    poly_.refreshEngineStatus(t);
    winBtns_[5].setMarked(t.seq.playing);  // Tracker: the slots' small square while the pattern plays
    song_.refreshEngineStatus(t);
    mix_.refreshEngineStatus(t);
    arp_.refreshEngineStatus(t);
    orn_.refreshEngineStatus(t);  // the steps of the Modulation table played
    digi_.refreshEngineStatus(t);
    dma_.refreshEngineStatus(t);
    sampleEd_.refreshEngineStatus(t);  // its play head
    masterFx_.refreshMeter(t.masterReduction);  // the compressors' gain reduction
    trackFx_.refreshMeter(t.reduction[size_t(cur_)]);
    stepMasterFx_.refreshMeter(t.masterReduction);  // the per-cell MASTER FX window
    stepTrackFx_.refreshMeter(t.reduction[size_t(std::clamp(stepTrackFx_.cell().track, 0, plugin::kTracks - 1))]);
    // In/Out meters, chain light
    trackFx_.refreshLevels(t.fxIn[size_t(cur_)], t.fxOut[size_t(cur_)], (t.fxCells >> cur_ & 1u) != 0);
    masterFx_.refreshMaster(t);  // its meters, reductions and analyser
    // drawBigScope; each side after the pan: mean ∓ half difference, times the pan's gain (1 without gains).
    for (int i = 0; i < plugin::kTracks; ++i) {
        if (!scopes_[size_t(i)] || !scopes_[size_t(i)]->isOpen()) continue;
        const auto& mean = t.trackScope[size_t(i)];
        const auto& side = t.trackSide[size_t(i)];
        // A mono track, one oscilloscope of its sound; a stereo one, its two sides (Indus, 02/12/2026).
        const bool stereo = mix_.trackStereo(i);
        scopes_[size_t(i)]->setStereo(stereo);
        if (!stereo) {
            scopes_[size_t(i)]->setPoints(mean);
            continue;
        }
        // The pan where the Mixer has one: 16 to 64 channels, a DMA track of the 3-channel modes (the ST's chip
        // channels are not panned; review 23/11/2026, B14).
        const bool gains = (t.panL[size_t(i)] != 0 || t.panR[size_t(i)] != 0) && (!mode3() || dmaTrack(i));
        const float gl = gains ? t.panL[size_t(i)] : 1.0f, gr = gains ? t.panR[size_t(i)] : 1.0f;
        std::array<float, plugin::kTrackScopePoints> left{}, right{};
        for (size_t j = 0; j < left.size(); ++j) {
            left[j] = (mean[j] - side[j]) * gl;
            right[j] = (mean[j] + side[j]) * gr;
        }
        scopes_[size_t(i)]->setPoints(left, right);
    }
    // The Master's: the main output, as its oscilloscope in the Mixer.
    if (ScopeWindow* m = scopes_[size_t(kMasterScope)].get(); m && m->isOpen()) {
        const bool stereo = mix_.masterStereo();
        m->setStereo(stereo);
        MixerWindow::ScopePoints l{}, r{};
        MixerWindow::masterPoints(t, stereo, l, r);
        if (stereo) m->setPoints(l, r);
        else m->setPoints(l);
    }
}

void MainWindow::refreshRegisters() {
    // The Player view: the computer at the right (Indus, 05/11/2026 05:21).
    regs_.setComputer(player() ? (ste() ? "STE" : "ST") : "");
    // YM Player playing: the monitor follows the registers of the tune, channel A ("The register strip and scope
    // follow", note of #ymWin; the prototype's monitor stayed on the focused track); in the Player view too.
    // The Player view: the channel chosen in VOICES (Indus, 05/11/2026 10:51).
    const int c = player() ? playerView_.regChannel() : 0;
    regs_.setChannel(c);
    const bool window = ymWin_.isOpen() && ymWin_.playing(), view = playerView_.active();
    if (window || view) {
        const Host::YmPlayer y = host_.ymPlayer();
        if (y.playing || (view && y.loaded)) {  // the view: stopped too, at the last frame played
            const size_t k = size_t(c);
            // Multi-PSG: the PSG shown in VOICES, its number after the channel's letter, its computer.
            const VoiceMeters& vm = playerView_.meters();
            const bool psg = view && vm.psgMode();
            const std::array<uint8_t, 14>& r = psg ? vm.shownRegs() : y.regs;
            regs_.setValues({r[2 * k], r[2 * k + 1], r[6], r[7], r[8 + k], r[11], r[12], r[13]});
            const std::string no = psg ? std::to_string(vm.psg() + 1) : std::string();
            if (psg) regs_.setComputer(vm.shownSte() ? "STE" : "ST");
            regs_.setInfo(std::string("CH ") + char('A' + c) + no + " / YM/MOD PLAYER");
            return;
        }
    }
    regs_.setChannel(0);  // a track: as written for channel A
    // Registers of the focused track (setInterval of 120 ms in the prototype).
    // As written for channel A: R0/R1 the 12-bit tone period of the last note attacked, R6 the noise period, R7 the
    // mixer (a cleared bit enables: tone bit 0, noise bit 3; bits 6 and 7 left at 0), R8 the volume (bit 4: envelope
    // mode, bits 0-3: fixed level), R11/R12 the 16-bit envelope period, R13 the shape.
    const bool tone = iv(Track::Tone) != 0, noise = iv(Track::Noise) != 0;
    const int ep = std::clamp(iv(Track::EnvPeriod), 1, 65535);
    const std::array<uint8_t, 8> v = {uint8_t(lastTp_ & 0xFF),
                                      uint8_t((lastTp_ >> 8) & 0x0F),
                                      uint8_t(iv(Track::NoisePeriod)),
                                      uint8_t(~((tone ? 1 : 0) | (noise ? 8 : 0)) & 0x3F),
                                      uint8_t((iv(Track::VolMode) << 4) | iv(Track::Volume)),
                                      uint8_t(ep & 0xFF),
                                      uint8_t((ep >> 8) & 0xFF),
                                      uint8_t(iv(Track::EnvShape))};
    regs_.setValues(v);
    std::string ch;
    if (mode3()) {
        ch = dmaTrack(cur_) ? std::string() : plugin::authenticTrackName(plugin::voiceMode(values_), steMask(), cur_, true);
        if (ch.empty()) ch = "?";
        if (ch.rfind("Voice ", 0) == 0) ch = ch.substr(6);
    } else {
        ch = std::to_string(cur_ + 1);
    }
    // Instrument chosen by Program Change: it replaces the sound of the track, its name replaces the generator.
    std::string sound = kFxShort[size_t(generator())];
    if (const int pc = program_[size_t(cur_)]; pc > 0 && !drumTrack()) {
        sound = "INS " + std::to_string(pc);  // in decimal
    }
    regs_.setInfo("CH " + ch + " / " + sound +
                  (mode3() ? " / 3CH AUTH (shared env+noise)" : " / " + std::to_string(studioTracks()) + "CH"));
}

std::vector<std::string> MainWindow::chipIssues() const {
    // chipIssues: what a register dump (VBL, YM3, YM6, SNDH) would not render, according to the current pattern and the
    // settings of the tracks that have notes in it. Digidrum, DMA and dual chip lines according to the register exports.
    std::vector<std::string> out;
    const ymseq::Pattern& pat = extras_.seq.cur();
    const bool m3 = mode3();
    auto plural = [](int n, const char* word) { return std::to_string(n) + " " + word + (n > 1 ? "s" : ""); };
    std::vector<int> live;
    for (int i = 0; i < plugin::kTracks; ++i) {
        const ymseq::Lane& l = pat.lane(i);
        if (iv(i, Track::On) && std::any_of(l.pat.begin(), l.pat.end(), [](int16_t v) { return v >= 0; }))
            live.push_back(i);
    }

    // Number of channels.
    if (!m3 && live.size() > 3)
        out.push_back(std::to_string(live.size()) + " tracks with notes \u2014 a YM2149 has three voices (A, B, C)");
    if (m3 && chips() > 1)
        out.push_back(modeName(iv(Global::VoiceMode)) + ": VBL, YM and SNDH exports need Authentic 3ch (one chip)");

    // Machine: the ZX Spectrum and Amstrad CPC clocks and the Custom clock, 16 to 64 ch only.
    const auto& clocks = plugin::paramSpec(paramIndex(Global::ChipClock)).choices;
    const int clock = plugin::clockPlayed(values_, 0);
    if (clock >= plugin::kFirstAyClock)
        out.push_back("Chip clock " + std::string(clocks[size_t(clock)]) +
                      " is not an Atari clock (Atari ST or Atari STE)");
    if (clock == plugin::kClockCustom)
        out.push_back("Chip clock Custom " + clockMHz(uint32_t(plugin::chipClock(values_).num)) +
                      " MHz is not an Atari clock (Atari ST or Atari STE)");

    // Chords: the chip has only one note per channel.
    for (int i : live) {
        const ymseq::Lane& l = pat.lane(i);
        int poly = 0;
        for (int s = 0; s < ymseq::kSteps; ++s) {
            int n = 0;
            for (int v = 1; v <= ymseq::kPolyMax; ++v) n += l.vp(v, s) >= 0 ? 1 : 0;
            poly += n > 1 ? 1 : 0;
        }
        if (poly)
            out.push_back(trackName(i) + ": " + plural(poly, "step") +
                          " with a chord \u2014 one YM voice plays one note at a time");
    }

    // Representable pitches: TP fits in 12 bits (at the chosen clock; 2 MHz in the prototype).
    const double tpClock = plugin::chipClock(values_).hz() / 16.0;
    const double a4 = double(pv(Global::A4Hz));
    for (int i : live) {
        const ymseq::Lane& l = pat.lane(i);
        const int trackOct = extras_.seq.tracks[size_t(i)].octave;
        int low = 0, high = 0;
        for (int s = 0; s < ymseq::kSteps; ++s) {
            if (l.pat[size_t(s)] < 0) continue;
            // MIDI note of the step (C4 = 60), its equal-tempered frequency (from the Tuning A4), then TP =
            // clock / (16 × f).
            const int abs = (ymseq::octaveOf(l.oct[size_t(s)], trackOct) + 1) * 12 + l.pat[size_t(s)];
            const double f = ymengine::noteHz(abs, a4);
            const double tp = std::floor(tpClock / f + 0.5);
            low += tp > 4095 ? 1 : 0;
            high += tp < 1 ? 1 : 0;
        }
        if (low) out.push_back(trackName(i) + ": " + plural(low, "note") + " below the chip range (period would exceed 4095)");
        if (high) out.push_back(trackName(i) + ": " + plural(high, "note") + " above the chip range");
    }

    // What cannot be written to the registers.
    bool timed = false;  // a live track plays a timer effect
    for (int i : live) {
        const int g = int(plugin::effectiveGenerator(values_, i));
        const bool drumGen = g == int(Generator::Chipdrum) || g == int(Generator::Digidrum);  // ADSR not used
        const bool adsr = !drumGen && (iv(i, Track::Attack) || iv(i, Track::Decay) || iv(i, Track::Release) ||
                                       iv(i, Track::Sustain) < 100);
        // Effective mode, like adsrChip(): Authentic and dual chip force the Chip ADSR outside the DMA tracks.
        const bool adsrChip = (m3 && g != int(Generator::Dma)) || iv(i, Track::AdsrMode) == 1;
        // Timer effects that the exports write with MFP settings (captureEffect of the engine): SID, Sync Buzzer,
        // Digidrum and FM Voice. The Chipdrum is played from registers there.
        timed = timed || g == int(Generator::Sid) || g == int(Generator::SyncBuzzer) || g == int(Generator::Digidrum) ||
                g == int(Generator::Fm);
        if (adsr && !adsrChip && !m3) out.push_back(trackName(i) + ": ADSR in Smooth mode (audio gain, not in registers)");
        if (g == int(Generator::SyncBuzzer) && adsr && !adsrChip)
            out.push_back(trackName(i) + ": ADSR on a Sync Buzzer \u2014 the hardware envelope drives the level");
        if (g == int(Generator::Digidrum))
            out.push_back(trackName(i) + ": Digidrum replays its sample in YM6 and SNDH only (silent in VBL and YM3)");
        if (g == int(Generator::Dma)) out.push_back(trackName(i) + ": DMA sound of the STE, carried by SNDH only");
        // FM Voice: no effect of the YM formats rewrites the tone period, which keeps the note there.
        if (g == int(Generator::Fm))
            out.push_back(trackName(i) + ": FM Voice plays its wave in SNDH only (the note alone in VBL, YM3 and YM6)");
        if (g == int(Generator::Chipdrum) && !m3)
            out.push_back(trackName(i) +
                          ": Chipdrum uses sample tables here (Authentic 3ch synthesises it from registers)");
        // The prototype's limit, a timer at 4 times the note: ratio 2 since ratio 1 plays the note.
        const float ratio = values_[size_t(paramIndex(i, Track::SidRatio))];
        if (g == int(Generator::Sid) && ratio > 2)
            out.push_back(trackName(i) + ": SID ratio x" + fmt("%.2f", ratio) +
                          " needs a timer faster than most ST replayers run");
        // FM Voice: Steps interrupts per period of the note at ratio 1; the same limit, four per period.
        const int fmSteps = extras_.tracks[size_t(i)].patch.fmWaveLen;
        if (g == int(Generator::Fm) && ratio * float(fmSteps) > 4)
            out.push_back(trackName(i) + ": FM Voice of " + plural(fmSteps, "step") + " at ratio x" +
                          fmt("%.2f", ratio) + " needs a timer faster than most ST replayers run");
    }
    // Free timer (greyed out in Authentic 3ch): the exports round its rates to the MFP's, like an ST or STE.
    if (timed && iv(Global::Timer) == kTimerFree)
        out.push_back("Timer Free: exact timer rates, which the MFP of an ST or STE rounds");

    // A single DMA channel on the STE: the SNDH plays the most recent DMA note.
    const auto dmaLive = std::count_if(live.begin(), live.end(), [&](int i) {
        return plugin::effectiveGenerator(values_, i) == Generator::Dma;
    });
    if (dmaLive > 1)
        out.push_back(std::to_string(dmaLive) +
                      " DMA tracks with notes \u2014 the STE has one DMA channel, the SNDH plays the latest note");

    // Rates: everything plays in VBL frames.
    const int vbl = int(plugin::vblHz(values_));
    const double stepHz = double(pv(Global::FreeTempo)) / 60.0 * 4.0;  // BPM, four steps per beat
    if (stepHz > vbl)
        out.push_back("Tempo: " + fmt("%.1f", stepHz) + " steps/s exceeds the " + std::to_string(vbl) +
                      " Hz VBL rate \u2014 steps would be dropped");
    for (int i : live) {
        if (iv(i, Track::ArpOn) && iv(i, Track::ArpRate) > vbl)
            out.push_back(trackName(i) + ": arpeggio at " + std::to_string(iv(i, Track::ArpRate)) +
                          " Hz is faster than the VBL rate");
        const ymengine::TrackPatch& patch = extras_.tracks[size_t(i)].patch;
        if (patch.ornamentOn && patch.ornamentRate > 4)
            out.push_back(trackName(i) + ": modulation table runs faster than one step per VBL");
        if (iv(i, Track::VibDepth) > 0 && !m3)
            out.push_back(trackName(i) + ": vibrato is smooth here; on hardware it steps at the VBL rate");
    }

    // Glissando: the curves are not register writes.
    for (int i : live) {
        const auto& slc = pat.lane(i).slc;
        if (std::any_of(slc.begin(), slc.end(), [](uint8_t v) { return v > 1; }))
            out.push_back(trackName(i) + ": slide curves other than Linear are interpolated, not written per VBL");
    }

    // Mixing settings ignored by a register dump.
    if (!m3) {
        auto any = [&](auto pred) { return std::any_of(live.begin(), live.end(), pred); };
        if (any([&](int i) { return iv(i, Track::Pan) != 0; })) out.push_back("Mixer pan is ignored (the ST is mono)");
        if (any([&](int i) {
                const auto& pnr = pat.lane(i).pnr;
                return std::any_of(pnr.begin(), pnr.end(), [](uint8_t v) { return v != 0; });
            }))
            out.push_back("Per-step PAN row is ignored (the ST is mono)");
        if (any([&](int i) { return iv(i, Track::Level) < 100; }))
            out.push_back("Mixer levels are ignored (only the 4-bit volume is written)");
        // 100: the default of Master (Parameters.cpp).
        if (iv(Global::Master) != 100) out.push_back("Master level is a playback gain, not a register value");
        if (iv(Global::MasterPan) != 0 || (iv(Global::MasterLink) == 0 && iv(Global::Master2) != iv(Global::Master)))
            // the two Masters of the Mixer
            out.push_back("Master L / R and balance are ignored (the ST is mono)");
    }
    return out;
}

void MainWindow::refreshChip() {
    const size_t n = chipIssues().size();
    menu_.setIndicator(chipIndicator_, n ? "CHIP: " + std::to_string(n) : "CHIP: OK", n > 0);
}

// Click on the CHIP indicator: the alert listing what chipIssues() finds the register exports cannot reproduce.
void MainWindow::showChipAlert() {
    const auto issues = chipIssues();
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    spec.lines.push_back({"Chip conformity"});
    spec.lines.push_back({""});
    if (issues.empty()) {
        spec.lines.push_back({"Everything in this pattern can be written to YM registers."});
        spec.lines.push_back({"VBL, YM3, YM6 and SNDH exports will match what you hear."});
    } else {
        spec.lines.push_back({"These may sound different in VBL, YM3, YM6 or SNDH exports:"});
        for (const std::string& s : issues) spec.lines.push_back({"• " + s});
        // Many lines (the demo song Pulse Engine): 12 at a time, with a scroll bar (Indus, 18/11/2026 05:49).
        spec.scrollFrom = 3;
        spec.scrollLines = 12;
    }
    gemui::Alert::open(desk_, std::move(spec));
}

// ------------------------------------------------------------------------------------------- target format
// Options > Target format: the tracker a project is written for, its indicator in the menu bar and the
// silent export that checks it in the background.

plugin::TargetFormat MainWindow::target() const noexcept {
    return synth() || player() ? plugin::TargetFormat::None : plugin::targetOf(extras_);
}

// Options > Target format: sets the target; when settings already in place cannot be exported to it, a box asks
// whether they stay (greyed out) or are removed.
void MainWindow::chooseTarget(plugin::TargetFormat t) {
    if (t == plugin::targetOf(extras_)) return;
    // Remove: the settings the target cannot export set back to what it exports, the state's in one edit, the
    // parameters each through the host.
    auto apply = [this, t](bool remove) {
        if (!remove) {
            host_.editExtras([t](plugin::NonParamState& s) { s.target = uint8_t(t); });
            pullExtras();
            return;
        }
        const plugin::ParamValues before = values_;
        host_.editExtras([before, t](plugin::NonParamState& s) {
            plugin::ParamValues v = before;
            plugin::removeTargetIssues(v, s, t);
            s.target = uint8_t(t);
        });
        plugin::ParamValues v = before;
        {
            auto scratch = std::make_unique<plugin::NonParamState>(extras_);
            plugin::removeTargetIssues(v, *scratch, t);
        }
        for (int i = 0; i < plugin::kParamCount; ++i)
            if (v[size_t(i)] != before[size_t(i)]) set(i, v[size_t(i)]);
        panic();
        pullExtras();
        if (cur_ >= voices()) focusTrack(0);
    };
    const std::vector<std::string> issues = plugin::targetIssues(values_, extras_, t);
    if (issues.empty()) return apply(false);
    const std::string name(plugin::targetName(t));
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines.push_back({"Target format: " + name});
    spec.lines.push_back({""});
    spec.lines.push_back({"These settings of the project cannot be exported to " + name + ":"});
    constexpr size_t kShown = 16;
    for (size_t i = 0; i < issues.size() && i < kShown; ++i) spec.lines.push_back({"• " + issues[i]});
    if (issues.size() > kShown) spec.lines.push_back({"... and " + std::to_string(issues.size() - kShown) + " more"});
    spec.lines.push_back({""});
    spec.lines.push_back({"Keep them, greyed out, or remove them?"});
    if (std::any_of(issues.begin(), issues.end(), [](const std::string& s) { return s.rfind("Voices: ", 0) == 0; }))
        spec.lines.push_back({"The Voices mode is never changed: choose another one in Voices."});
    spec.buttons = {"Cancel", "Keep", "Remove"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    gemui::Alert::open(desk_, std::move(spec), [apply](int b, const std::string&) {
        if (b == 1) apply(false);
        if (b == 2) apply(true);
    });
}

// The target format's indicator in the menu bar: hidden without a target, otherwise "TAG: OK" or the number of issues
// (settings it cannot export, plus the remarks of the last background check), in reverse video when there are any.
void MainWindow::refreshTarget() {
    if (targetIndicator_ < 0) return;
    const plugin::TargetFormat t = target();
    menu_.setTitleShown(targetIndicator_, t != plugin::TargetFormat::None);
    if (t == plugin::TargetFormat::None) return;
    size_t n = plugin::targetIssues(values_, extras_, t).size();
    if (check_ && checkTarget_ == t) n += check_->remarks.size() + (check_->error.empty() ? 0 : 1);
    const std::string tag(plugin::targetTag(t));
    menu_.setIndicator(targetIndicator_, n ? tag + ": " + std::to_string(n) : tag + ": OK", n > 0);
    menu_.setIndicatorTip(targetIndicator_, "Target format");
}

// Called at each tick: collects a finished background check, and starts a new one (checkJob_, a silent export to the
// target) one second after the parameters, the state or the target last changed.
void MainWindow::tickTarget(double nowMs) {
    if (checkJob_.poll()) refreshTarget();
    const plugin::TargetFormat t = target();
    if (t == plugin::TargetFormat::None) {
        checkDue_ = -1;
        return;
    }
    // A change of the parameters, of the state or of the target: the check runs again a second after the last one.
    const uint64_t version = host_.extrasVersion();
    if (t != checkTarget_ || version != checkVersion_ || values_ != checkValues_) {
        if (t != checkTarget_) check_.reset();
        checkTarget_ = t;
        checkVersion_ = version;
        checkValues_ = values_;
        checkDue_ = nowMs + 1000;
        refreshTarget();
    }
    if (checkDue_ < 0 || nowMs < checkDue_ || checkJob_.running()) return;
    checkDue_ = -1;
    auto out = std::make_shared<std::optional<plugin::TargetCheck>>();
    auto extras = std::make_shared<plugin::NonParamState>(extras_);
    checkJob_.start(
        [v = values_, extras, t, out](const std::atomic<bool>& cancel) {
            *out = plugin::checkTargetExport(v, *extras, t, &cancel);
        },
        [this, out, t] {
            if (*out && t == checkTarget_) check_ = **out;
            refreshTarget();
        });
}

// Click on the target format's indicator: what the target cannot export, and what the last check reported.
void MainWindow::showTargetAlert() {
    const plugin::TargetFormat t = target();
    if (t == plugin::TargetFormat::None) return;
    const std::string name(plugin::targetName(t));
    const std::vector<std::string> issues = plugin::targetIssues(values_, extras_, t);
    const bool checked = check_ && checkTarget_ == t && checkDue_ < 0 && !checkJob_.running();
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    spec.lines.push_back({"Target format: " + name});
    spec.lines.push_back({""});
    if (!issues.empty()) {
        spec.lines.push_back({"These settings of the project cannot be exported to " + name + ":"});
        for (const std::string& s : issues) spec.lines.push_back({"• " + s});
    }
    if (checked && !check_->error.empty()) {
        if (!issues.empty()) spec.lines.push_back({""});
        spec.lines.push_back({check_->error});
    } else if (checked && !check_->remarks.empty()) {
        if (!issues.empty()) spec.lines.push_back({""});
        spec.lines.push_back({"Not as heard:"});
        for (const std::string& r : check_->remarks) spec.lines.push_back({"• " + r});
    } else if (!checked) {
        if (!issues.empty()) spec.lines.push_back({""});
        spec.lines.push_back({"Checking the export..."});
    } else if (issues.empty()) {
        spec.lines.push_back({"The Song exports to " + name + " as you hear it."});
    }
    gemui::Alert::open(desk_, std::move(spec));
}

// ------------------------------------------------------------------------------------------------ actions
// What the controls of the main window do: generator, tabs and track menus, notes played on screen, from the host
// or by the sequencer, panic, machines and memory of the samples, Digidrum pads, SID/FM/Sync Buzzer menus.

// What the controls, the menus and the keys do: generator and track choices, track clipboard, notes played on screen
// (piano, pads, Computer Keyboard) and from the host, panic.

std::vector<MenuItem> MainWindow::generatorItems(int& checked) {
    const ymengine::VoiceMode mode = plugin::voiceMode(values_);
    // In 3-channel mode, the fourth track of each chip (4, and 8 in Multi-PSG 2) is its Digidrum track.
    const bool digi = mode3() && ymengine::trackRole(mode, steMask(), cur_).digi();
    const bool dmaTr = dmaTrack(cur_);
    std::vector<MenuItem> items;
    checked = -1;
    for (size_t k = 0; k < kFxOrder.size(); ++k) {
        const int fx = kFxOrder[k];
        if (fx == int(Generator::Dma) && !ste()) continue;  // the DMA type exists only with the STE machine
        if (k == kFxDrumsAt || k == kFxDmaAt) items.push_back(MenuItem::separatorItem());  // before the drums, the DMA
        MenuItem m;
        m.label = kFxNames[size_t(fx)];
        // ↑: the Shift arrow of the Atari character set.
        if (kFxKeys[size_t(fx)]) m.key = std::string("\u2191^") + kFxKeys[size_t(fx)];
        if (!plugin::generatorAllowed(mode, steMask(), cur_, Generator(fx))) {
            m.disabled = true;
            if (digi) m.why = "The Digidrum track plays samples only";
            else if (dmaTr) m.why = "This DMA track plays the DMA sound of the STE only";
            else if (fx == int(Generator::Dma)) m.why = "In 3 ch mode, the DMA tracks play the DMA sound";
            else m.why = "Samples are played by the Digidrum track, not by a hardware voice";
        } else if (std::string w = plugin::targetWhyGenerator(target(), Generator(fx)); !w.empty()) {
            m.disabled = true;  // the target format cannot export it
            m.why = std::move(w);
        }
        m.pick = [this, fx] { pickGenerator(fx); };
        if (fx == generator()) checked = int(k);
        items.push_back(std::move(m));
    }
    return items;
}

// Generator g for the focused track, unless the track's role (3-channel modes) or the target format forbids it;
// setEffect of the prototype.
void MainWindow::pickGenerator(int g) {
    if (g < 0 || g >= ymengine::kGenerators) return;
    if (!plugin::generatorAllowed(plugin::voiceMode(values_), steMask(), cur_, Generator(g))) return;  // fixed role
    if (!plugin::targetWhyGenerator(target(), Generator(g)).empty()) return;  // the target format has none
    if (g != iv(Track::Generator)) manPanic();  // the old timbre must not survive
    set(Track::Generator, float(g));
    // Source Off (no square, no noise) only sounds on a SID Voice: another generator takes Tone back instead of
    // staying silent (Indus, 03/11/2026 21:53).
    if (g != int(Generator::Sid) && srcIndex() < 0) set(Track::Tone, 1.0f);
    // Sync Buzzer: the envelope must crawl between two restarts of the timer (prototype EP > 100 → 1, × 32). The
    // engine plays the EP set, above 3200 too: only this pick sets it.
    if (g == int(Generator::SyncBuzzer) && iv(Track::EnvPeriod) > 3200) set(Track::EnvPeriod, 32);
}

void MainWindow::toggleTrackMix(int track, bool solo) {
    const plugin::Track f = solo ? plugin::Track::Solo : plugin::Track::Mute;
    set(plugin::paramIndex(track, f), iv(track, f) ? 0.0f : 1.0f);  // the mixer's parameter
}

void MainWindow::focusTrack(int track) {
    track = std::clamp(track, 0, plugin::kTracks - 1);
    if (track == cur_) return;
    set(Global::FocusTrack, float(track + 1));
}

void MainWindow::tabClicked(int track) {
    // First click: editing. Click on the tab already chosen: track active or not.
    if (track == cur_) set(paramIndex(track, Track::On), iv(track, Track::On) ? 0.0f : 1.0f);
    else focusTrack(track);
}

// Right click on a track tab: Copy settings, Paste settings, Rename (not in the 3-channel modes, whose tracks are
// named after the chip's voices).
void MainWindow::tabMenu(int track, gemui::Point) {
    std::vector<MenuItem> items(4);
    items[0].label = "Copy settings";
    items[0].pick = [this, track] { copyTrack(track); };
    items[1].label = "Paste settings";
    items[1].pick = [this, track] { pasteTrack(track); };
    items[2].separator = true;
    items[3].label = "Rename...";
    if (mode3()) {
        items[3].disabled = true;
        items[3].why = "In the 3-channel modes each track is a voice of the chip and keeps its name (A1, B1, C1, Digi, DMA)";
    }
    items[3].pick = [this, track] { renameTrack(track); };
    popup(tabs_[size_t(track)], std::move(items), -1);
}

void MainWindow::setAllEnabled(bool on) {
    for (int i = 0; i < voices(); ++i) set(paramIndex(i, Track::On), on ? 1.0f : 0.0f);
}

void MainWindow::copyTrack(int track) {
    // chanCopy: patch, arpeggio and level (neither the activation, nor the pan, nor Mute / Solo).
    // Every parameter of the track is copied (pasteTrack skips the ones above), with its non-automatable part kept in
    // tracks[0] of an otherwise default state.
    // The host's values, not those of a curve the Song plays (bug review 26/11/2026, 73).
    std::array<float, plugin::kTrackParams> v{};
    for (int f = 0; f < plugin::kTrackParams; ++f) v[size_t(f)] = host_.param(paramIndex(track, Track(f)));
    clipboard_ = v;
    plugin::NonParamState s;
    s.tracks[0] = extras_.tracks[size_t(track)];
    clipboardExtras_ = std::move(s);
}

// Paste settings: the copied track's parameters (but On and the Mixer's) through host gestures, then its patch and
// arpeggio through the state.
void MainWindow::pasteTrack(int track) {
    if (!clipboard_ || !clipboardExtras_) return;
    for (int f = 0; f < plugin::kTrackParams; ++f) {
        const Track t = Track(f);
        if (t == Track::On || plugin::mixerOnly(t)) continue;
        holdSync_ = true;  // the instrument takes the whole sound once, below (review 27/11/2026)
        set(paramIndex(track, t), (*clipboard_)[size_t(f)]);
        holdSync_ = false;
    }
    const ymengine::TrackParams src = clipboardExtras_->tracks[0];
    host_.editExtras([track, src](plugin::NonParamState& s) {
        s.tracks[size_t(track)].patch = src.patch;
        s.tracks[size_t(track)].arp = src.arp;
    });
    pullExtras();
    syncInstrument(track);
}

// Rename...: a prompt box for the track's name (blank: back to its number).
void MainWindow::renameTrack(int track) {
    if (mode3()) return;  // 3 channels: channels named by the chip
    gemui::Alert::Spec spec;
    spec.lines = {{"Track name, 8 chars (blank = number):"}};
    spec.promptButtons();
    spec.inputText = extras_.trackNames[size_t(track)];
    spec.inputChars = 10;
    spec.inputMax = int(plugin::kTrackNameMax);
    gemui::Alert::open(desk_, std::move(spec), [this, track](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        const std::string name = plugin::cleanTrackName(text);
        host_.editExtras([track, name](plugin::NonParamState& s) { s.trackNames[size_t(track)] = name; });
    });
}

void MainWindow::trackMenu(const gemui::Box& anchor) {
    // chanMenu: choose the track played by the keyboard.
    std::vector<MenuItem> items;
    for (int i = 0; i < voices(); ++i) {
        std::string nm;
        if (dmaTrack(i)) nm = trackName(i);  // STE DMA tracks in 3-channel mode: DMA1 to DMA8, like their tabs
        else if (mode3()) nm = chips() == 1 && i == 3 ? "Digi" : plugin::authenticTrackName(plugin::voiceMode(values_), steMask(), i, true);
        else nm = extras_.trackNames[size_t(i)].empty() ? "Channel " + std::to_string(i + 1)
                                                        : extras_.trackNames[size_t(i)];
        MenuItem m;
        // One space before the type: the prototype writes two, which the browser collapses to one (white-space:nowrap).
        m.label = nm + " [" + kFxNames[size_t(plugin::effectiveGenerator(values_, i))] + "]";
        m.disabled = iv(i, Track::On) == 0;
        m.pick = [this, i] { focusTrack(i); };
        items.push_back(std::move(m));
    }
    gemui::MenuList::open(desk_, std::move(items), cur_, anchor, false);
}

// Note played on screen (MIDI note number; mouse: from the piano, otherwise the Computer Keyboard or a pad): sent to
// the engine as a screen note on, recorded by the sequencer when it records, and lit on the piano, the pads and the
// keyboard drawing. held_ lists these notes until their release.
void MainWindow::press(int note, int velocity, bool mouse, bool sounded) {
    const bool drumNow = drumTrack();
    if (!drumNow && (note < kPlayLo || note > kPlayHi)) return;  // out of the YM's range
    if (held_.count(note)) {
        if (latch_) forceRelease(note);  // Latch: a new press releases
        return;
    }
    if (!drumNow) lastNote_ = note;  // the note the grid's Tracker lines write (P-C2)
    seq_.noteForRec();  // Rec waiting for a note (F-C4)
    if (latch_ && mouse)  // Latch with the mouse: one note at a time
        for (auto it = held_.begin(); it != held_.end();) {
            const int n = it->first;
            const bool m = it->second.mouse;
            ++it;
            if (m) forceRelease(n);
        }
    held_[note] = {mouse};
    seq_.recordNote(note, velocity);
    if (!sounded) host_.screenMidi(0x90, uint8_t(note), uint8_t(velocity));
    kbd_.setHeld(note, true);
    // a key as pad
    if (drumNow && note >= kPadNote && note < kPadNote + 8) pads_.setHeld(note - kPadNote, true);
    kbdWin_.light(note, true);  // tklNote
}

void MainWindow::pressPad(int pad) {
    if (generator() == int(Generator::Digidrum)) selectSlot(pad);  // the pad chooses the slot
    press(kPadNote + pad, 118, false);
}

// Release whatever the Latch: note off to the engine; the key goes dark unless the host or the sequencer still lights
// it.
void MainWindow::forceRelease(int note, bool sounded) {
    if (!held_.erase(note)) return;
    if (!sounded) host_.screenMidi(0x80, uint8_t(note), 0);
    if (hostHeld_[size_t(note)]) return;  // still held by the host
    seq_.recordRelease(note);
    if (!seqLit(note)) kbd_.setHeld(note, false);
    const int pad = note - kPadNote;
    if (pad >= 0 && pad < 8) unlightPad(pad);
    kbdWin_.light(note, false);
}

bool MainWindow::seqLit(int note) const {
    return std::find(seqLitKeys_.begin(), seqLitKeys_.end(), note) != seqLitKeys_.end();
}

void MainWindow::seqKbdLight(int step) {
    std::vector<int> keys, pads;
    const bool drum = drumTrack();
    if (step >= 0 && step < ymseq::kSteps) {
        const ymseq::Lane& l = extras_.seq.cur().lane(cur_);
        const bool held = l.pat[size_t(step)] < 0 && l.tie[size_t(step)];
        if (drum && held && !seqLitPads_.empty()) return;  // held: the pads stay
        const int trackOct = extras_.seq.tracks[size_t(cur_)].octave;
        auto noteOf = [&](int v, int k) { return (ymseq::octaveOf(l.vo(v, k), trackOct) + 1) * 12 + l.vp(v, k); };
        // Only what the engine plays: the root, plus the chord voices that the grid does not grey out.
        const int played = seq_.chordsPlay() ? ymseq::kPolyMax : 1;
        if (drum) {
            for (int v = 1; v <= played; ++v)
                if (l.vp(v, step) >= 0) pads.push_back(l.vp(v, step) % 8);
        } else {
            // The root of the step, or the one a tie holds.
            if (l.pat[size_t(step)] >= 0) keys.push_back(noteOf(1, step));
            else if (held && seqRootKey_ >= 0) keys.push_back(seqRootKey_);
            seqRootKey_ = keys.empty() ? -1 : keys.front();
            // Deviation: every chord voice that sounds at this step, started here or earlier and still within
            // its steps. The prototype lit only the voices starting at the step and kept the keys of a held root, so
            // a voice started under a held note never lit and went dark with the root.
            for (int v = 2; v <= played; ++v)
                for (int k = 0; k <= step; ++k) {
                    if (l.vp(v, k) < 0 || k + std::max(1, int(l.vdur[size_t(v - 2)][size_t(k)])) <= step) continue;
                    const int n = noteOf(v, k);
                    if (std::find(keys.begin(), keys.end(), n) == keys.end()) keys.push_back(n);
                }
        }
    }
    // litSwap: switches off the outgoing ones (except a note held on screen or by the host), lights the incoming ones.
    auto swap = [](std::vector<int>& lit, const std::vector<int>& next, const auto& set) {
        for (int n : lit)
            if (std::find(next.begin(), next.end(), n) == next.end()) set(n, false);
        for (int n : next) set(n, true);
        lit = next;
    };
    auto key = [this](int n, bool on) {
        if (!on && (held_.count(n) || (n >= 0 && n < 128 && hostHeld_[size_t(n)]))) return;
        kbd_.setHeld(n, on);
    };
    auto pad = [this](int n, bool on) {
        // Still held on the Computer Keyboard or on the controller.
        if (!on && (held_.count(kPadNote + n) || (hostPads_ & (0x101u << n)))) return;
        pads_.setHeld(n, on);
    };
    if (step < 0) {  // seqKbdClear
        seqRootKey_ = -1;
        swap(seqLitKeys_, {}, key);
        swap(seqLitPads_, {}, pad);
        kbdWin_.lightSeq({});
        return;
    }
    if (drum) {
        swap(seqLitPads_, pads, pad);
        kbdWin_.lightSeqPads(pads);
        return;
    }
    swap(seqLitKeys_, keys, key);
    kbdWin_.lightSeq(keys);  // tklNotes: the drawing follows playback
}

// Drum pads: a pad lights its pad on screen and records into the sequencer, at the row of its sound, when
// the focused track plays its kind of sound (Chipdrum for notes 36 to 43, Digidrum for 44 to 51); the keys stay
// dark. Also a grid's pad on the drums.
void MainWindow::padHit(int which, bool down, int velocity) {
    const int k = which % ymengine::kDrumSlots;
    const uint16_t bit = uint16_t(1u << which);
    if (down) {
        const Generator want = which < ymengine::kDrumSlots ? Generator::Chipdrum : Generator::Digidrum;
        if (generator() != int(want) || (hostPads_ & bit)) return;
        hostPads_ |= bit;
        if (held_.count(kPadNote + k)) return;  // held on screen
        seq_.recordNote(kPadNote + k, velocity);
        pads_.setHeld(k, true);
    } else if (hostPads_ & bit) {
        hostPads_ &= uint16_t(~bit);
        if (!held_.count(kPadNote + k)) seq_.recordRelease(kPadNote + k);
        unlightPad(k);
    }
}

void MainWindow::hostNote(const std::array<uint8_t, 3>& m) {
    // onMIDI of the prototype (press, release), without sending the note back to the engine, which has already played
    // it: keys lit and recording into the sequencer. Only the notes of the focused track count (with routing by
    // channel, those of its channel).
    const int status = m[0] & 0xF0, note = m[1] & 0x7F, vel = m[2] & 0x7F;
    // The velocity recorded, through the Velocity curve as the engine played it.
    const int played = status == 0x90 ? plugin::curvedVelocity(values_, vel) : vel;
    auto unlight = [this](int n) {
        hostHeld_[size_t(n)] = false;
        if (held_.count(n)) return;  // still held on screen
        seq_.recordRelease(n);
        if (!seqLit(n)) kbd_.setHeld(n, false);
        kbdWin_.light(n, false);
    };
    if (plugin::isRecordCc(m[0], m[1])) {  // the Record button of the controller: a press switches Rec
        if (vel >= 64) session_.toggleRecFront();  // the Rec of the window in front
        return;
    }
    // The pitch bend and the modulation of a keyboard (Indus, 23/12/2026 11:14-11:15, « Les commandes MIDI
    // arrivent bien dans le moniteur de l'application mais n'agissent pas sur les molettes »): every wheel shown moves
    // with them, as with the screen's; not an MPE member's bend, which bends its note alone.
    if (status == 0xE0 || (status == 0xB0 && note == 1)) {
        followWheel(m);
        return;
    }
    if (status == 0xB0) {  // CC 120 and 123: everything is cut
        for (int n = 0; n < 128; ++n)
            if (hostHeld_[size_t(n)]) unlight(n);
        for (int t = 0; t < ymseq::kTracks; ++t)
            for (int n = 0; n < 128; ++n)
                if (hostLive_[size_t(t)][size_t(n)]) hostLiveNote(t, n, false, 0);
        hostPads_ = 0;
        hostKeyPads_.fill(0);
        for (int k = 0; k < ymengine::kDrumSlots; ++k) unlightPad(k);
        return;
    }
    // Drum pads, padHit.
    const bool on = status == 0x90 && vel > 0;
    const int pad = plugin::drumPadOf(values_, m[0] & 0x0F, note);
    if (pad >= 0) {
        padHit(pad, on, played);
        return;
    }
    const bool mine = plugin::midiRouting(values_) != plugin::MidiRouting::PerChannel || (m[0] & 0x0F) == cur_;
    // Drum keys: on a focused drum track, the keys 36 to 51 are its pads, as those of the Drum pads channel;
    // the release follows the key, as in the driver.
    if (const int key = note - plugin::kDrumPadFirstNote; key >= 0 && key < ymengine::kDrumPads) {
        uint16_t& keys = hostKeyPads_[size_t(m[0] & 0x0F)];
        const uint16_t bit = uint16_t(1u << key);
        if (on && mine && drumTrack()) {
            keys |= bit;
            padHit(key, true, played);
            return;
        }
        if (on) {
            keys &= uint16_t(~bit);
        } else if (keys & bit) {
            keys &= uint16_t(~bit);
            padHit(key, false, 0);
            return;
        }
    }
    // Shown live on the track the channel reaches, whichever is focused.
    if (const int lt = hostTrackOf(m[0] & 0x0F); lt >= 0) hostLiveNote(lt, note, on, played);
    if (on) {
        if (!mine) return;
        if (!drumTrack() && (note < kPlayLo || note > kPlayHi)) return;  // out of the YM's range
        if (hostHeld_[size_t(note)]) return;
        hostHeld_[size_t(note)] = true;
        if (held_.count(note)) return;  // already held on screen: neither written nor relit (prototype press)
        // Capture host: written while the sequencer plays, as with Rec, without arming it.
        seq_.hostRec_ = hostCapture_;
        seq_.recordNote(note, played);
        seq_.hostRec_ = false;
        if (!drumTrack()) followOctave(note);
        kbd_.setHeld(note, true);
        kbdWin_.light(note, true);
        return;
    }
    if (hostHeld_[size_t(note)]) unlight(note);
}

// The track a channel's notes reach: with routing by channel, the track of that number (the first 16); else
// the focused one.
int MainWindow::hostTrackOf(int channel) const {
    if (plugin::midiRouting(values_) != plugin::MidiRouting::PerChannel) return cur_;
    return channel >= 0 && channel < ymseq::kTracks ? channel : -1;
}

// A note of the host, on or off, on track t (Indus, 04/12/2026 23:02, « Les deux »): held for the Tracker's
// HOST line; on the focused track while the sequencer plays, a span from the step played for the Piano Roll.
void MainWindow::hostLiveNote(int t, int note, bool on, int velocity) {
    if (t < 0 || t >= ymseq::kTracks || note < 0 || note > 127) return;
    uint8_t& v = hostLive_[size_t(t)][size_t(note)];
    const bool was = v != 0;
    v = on ? uint8_t(std::clamp(velocity, 1, 127)) : 0;
    const bool first = !hostSeen_;
    hostSeen_ = true;
    if (t == cur_) {
        if (hostSpanTrack_ != cur_) {
            hostSpans_.clear();
            hostSpanTrack_ = cur_;
        }
        if (on && !was && seq_.playing() && seq_.recStep_ >= 0) {
            HostSpan h;
            h.note = note;
            h.pattern = seq_.proj().current;
            h.start = h.end = seq_.recStep_;
            hostSpans_.push_back(h);
        } else if (!on) {
            for (HostSpan& h : hostSpans_)
                if (h.held && h.note == note) {
                    h.held = false;
                    h.offMs = nowMs_;
                }
        }
    }
    if (first) tracker_.layout();  // the HOST line now shown
    hostLiveChanged();
}

// At each frame: the spans held follow the step played; those released fade kHostFadeMs after; another track
// focused, they go.
void MainWindow::hostLiveTick() {
    if (hostSpans_.empty()) return;
    bool changed = false;
    if (hostSpanTrack_ != cur_) {
        hostSpans_.clear();
        changed = true;
    } else {
        const int s = seq_.playing() ? seq_.recStep_ : -1;
        for (HostSpan& h : hostSpans_)
            if (h.held && s >= 0 && h.end != s) {
                h.end = s;
                changed = true;
            }
        changed |= std::erase_if(hostSpans_, [this](const HostSpan& h) {
                       return !h.held && nowMs_ - h.offMs >= kHostFadeMs;
                   }) > 0;
    }
    if (changed) hostLiveChanged();
}

void MainWindow::hostLiveChanged() {
    seq_.hostChanged();
    tracker_.hostChanged();
}

void MainWindow::setHostCapture(bool on) {
    hostCapture_ = on;
    seq_.capture_.setOn(on);
    tracker_.capture_.setOn(on);
}

// A pad goes dark unless the screen, the controller or the sequencer still holds it.
void MainWindow::unlightPad(int k) {
    if (held_.count(kPadNote + k) || (hostPads_ & (0x101u << k))) return;
    if (std::find(seqLitPads_.begin(), seqLitPads_.end(), k) == seqLitPads_.end()) pads_.setHeld(k, false);
}

// The wheels of the on-screen keyboards, sent as screen MIDI as a keyboard's would be: pitch bend and CC 1;
// every keyboard shows the wheel where it stands.
void MainWindow::wheelBend(int v) {
    const int u = std::clamp(v + 8192, 0, 16383);
    host_.screenMidi(0xE0, uint8_t(u & 0x7F), uint8_t(u >> 7));
    // Every pitch bend wheel shown moves with the one played, as the modulation wheels do (Indus, 20/11/2026 02:12):
    // the main window's, the Piano Roll's and the Tracker's.
    kbd_.setBend(v);
    seq_.keysBend(v);
    tracker_.keysBend(v);
}

void MainWindow::followWheel(const std::array<uint8_t, 3>& m) {
    const int status = m[0] & 0xF0, ch = m[0] & 0x0F;
    const bool mpe = values_[size_t(plugin::paramIndex(Global::Mpe))] >= 0.5f &&
                     ymengine::studioMode(plugin::voiceMode(values_));
    const bool mine = mpe || plugin::midiRouting(values_) != plugin::MidiRouting::PerChannel || ch == cur_;
    if (!mine) return;
    if (status == 0xE0) {
        if (mpe && ch != 0) return;  // a member's
        const int v = ((m[2] & 0x7F) << 7 | (m[1] & 0x7F)) - 8192;
        kbd_.setBend(v);
        seq_.keysBend(v);
        tracker_.keysBend(v);
    } else {
        const int v = m[2] & 0x7F;
        kbd_.setMod(v);
        seq_.keysMod(v);
        tracker_.keysMod(v);
    }
}

void MainWindow::wheelMod(int v) {
    host_.screenMidi(0xB0, 1, uint8_t(std::clamp(v, 0, 127)));
    kbd_.setMod(v);
    seq_.keysMod(v);
    tracker_.keysMod(v);
}

void MainWindow::release(int note, bool sounded) {
    if (latch_) return;  // Latch: the note holds after release (never played on the MIDI thread then)
    forceRelease(note, sounded);
}

void MainWindow::releaseAll() {
    while (!held_.empty()) forceRelease(held_.begin()->first);
}

// Two levels of silence, sent as screen MIDI: manPanic cuts what is played by hand (CC 120), panic cuts every voice of
// the engine (CC 123, Host::screenMidi). Both forget the held keys.
void MainWindow::manPanic() {
    // Silence of the on-screen playing and of the host notes (manOff) and state of the keys.
    for (const auto& [note, h] : held_) {
        kbd_.setHeld(note, false);
        seq_.recordRelease(note);
    }
    held_.clear();
    for (int n = 0; n < 128; ++n)
        if (std::exchange(hostHeld_[size_t(n)], false)) {
            kbd_.setHeld(n, false);
            seq_.recordRelease(n);
        }
    hostPads_ = 0;
    hostKeyPads_.fill(0);
    pads_.clearHeld();
    host_.screenMidi(0xB0, 120, 0);
}

// Everything held on screen forgotten and All Notes Off (CC 123) sent through the host.
void MainWindow::panic() {
    held_.clear();
    hostHeld_.fill(false);
    hostPads_ = 0;
    hostKeyPads_.fill(0);
    kbd_.clearHeld();
    pads_.clearHeld();
    host_.screenMidi(0xB0, 123, 0);
    orn_.notesCut();  // the Modulation window's Listen note is cut too (review 22/11/2026, R69)
}

void MainWindow::selectDmaSlot(int slot) {
    const int track = cur_;
    host_.editExtras(
        [track, slot](plugin::NonParamState& s) { s.tracks[size_t(track)].patch.dmaSlot = int16_t(slot); });
}

void MainWindow::setComputer(int machine) { setMachineComputer(this->machine(), machine); }

void MainWindow::setSampleMix(int mix) {
    if (mix == iv(Global::SampleMix)) return;
    set(Global::SampleMix, float(mix));
    panic();
    if (cur_ >= voices() || mixSilenced(cur_)) focusTrack(mixSilenced(0) ? 4 : 0);
}

void MainWindow::setMachineComputer(int chip, int machine) {
    // Changing machine cuts the notes like a mode change; in 3-channel mode, a DMA track that is left hands
    // control back to the first track. The STE counts the DMA samples in the memory: asked first when some would go
    // silent. In Multi-PSG, the machine of a PSG.
    const Global g = plugin::machineParam(chip, plugin::MachineField::Computer);
    if (machine == iv(g)) return;
    confirmMemory(extras_, plugin::voiceMode(values_), machine > 0 || ste(), [this, g, chip, machine] {
        if (machine == iv(g)) return;
        set(g, float(machine));
        // Its Chip clock follows: Atari ST for an ST, Atari STE for an STE.
        plugin::ParamValues next = values_;
        plugin::clockFollowsComputer(next, chip);
        const Global clock = plugin::machineParam(chip, plugin::MachineField::Clock);
        if (const float c = next[size_t(paramIndex(clock))]; c != values_[size_t(paramIndex(clock))]) set(clock, c);
        panic();
        if (cur_ >= voices()) focusTrack(0);
        // A module the player holds plays again from its start on that machine: mixed by the YM on the ST, on the DMA
        // on the STE.
        replayModule();
    });
}

plugin::SteMemory MainWindow::memory() const noexcept {
    return plugin::steMemory(extras_, plugin::voiceMode(values_), ste());
}

namespace {

// Bytes in KB, rounded up (a sample of a few bytes still takes some).
std::string kb(uint64_t bytes) { return std::to_string((bytes + 1023) / 1024) + " KB"; }

}  // namespace

// The samples past the memory of the Atari go silent (Indus, 29/10/2026 16:06): a change that silences more of
// them than now asks first, Cancel by default; "Proceed" makes it. A change that silences none, or fewer, is made at
// once.
void MainWindow::confirmMemory(const plugin::NonParamState& next, ymengine::VoiceMode mode, bool ste,
                               std::function<void()> apply) {
    const plugin::SteMemory now = memory();
    const plugin::SteMemory after = plugin::steMemory(next, mode, ste);
    if (!after.over() || after.total - after.used <= now.total - now.used) {
        apply();
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    spec.lines = {{"The samples take " + kb(after.total) + ","},
                  {"more than the " + kb(after.budget) + " the memory of the Atari leaves them."},
                  {"Those past it will be silent and crossed out,"},
                  {"from the last, until the memory is enough again."}};
    spec.confirmButtons("Proceed");  // Cancel, the safest choice, by default
    gemui::Alert::open(desk_, std::move(spec), [apply = std::move(apply)](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) apply();
    });
}

void MainWindow::confirmMemory(const std::function<void(plugin::NonParamState&)>& change, std::function<void()> apply) {
    // On the heap: over 250 KB (review 22/11/2026, R17).
    const auto next = std::make_unique<plugin::NonParamState>(extras_);
    change(*next);
    confirmMemory(*next, plugin::voiceMode(values_), ste(), std::move(apply));
}

void MainWindow::applySampleLoad(std::function<void(plugin::NonParamState&)> fn) {
    confirmMemory(fn, [this, fn] {
        // One undo step: the Digidrum slot the load replaces, or all of them when it changes several; the
        // DMA slot it replaces.
        // On the heap: over 250 KB (review 22/11/2026, R17).
        const auto heap = std::make_unique<plugin::NonParamState>(extras_);
        plugin::NonParamState& next = *heap;
        fn(next);
        std::vector<int> digis;
        for (int k = 0; k < ymengine::kDigidrumSlotsMax; ++k)
            if (!(next.digiSlots[size_t(k)] == extras_.digiSlots[size_t(k)]) ||
                !(next.digidrums[size_t(k)] == extras_.digidrums[size_t(k)]))
                digis.push_back(k);
        if (!digis.empty()) {
            UndoEntry e;
            e.kind = UndoEntry::Kind::Digi;
            e.index = digis.size() == 1 ? digis.front() : -1;
            e.digiBytes = true;
            host_.session().undo.push(undoEntryLike(e));
        }
        for (int k = 0; k < ymengine::kDmaSlotsMax; ++k)
            if (!(next.dmaSamples[size_t(k)] == extras_.dmaSamples[size_t(k)])) {
                UndoEntry e;
                e.kind = UndoEntry::Kind::Dma;
                e.index = k;
                host_.session().undo.push(undoEntryLike(e));
                break;
            }
        host_.editExtras(fn);
        pullExtras();
    });
}

std::string MainWindow::memoryText() const {
    const plugin::SteMemory m = memory();
    return kb(m.total) + " of " + kb(m.budget);
}

// Right click on a Digidrum pad: the Digidrums loaded, by number and name, the one it plays checked (also when
// empty), then Number... for any of the project's slots (127 by default, up to 255).
void MainWindow::digiPadMenu(int pad, gemui::Widget& anchor) {
    if (generator() != int(Generator::Digidrum)) return;
    const int cur = digiPad(cur_, pad);
    std::vector<MenuItem> items;
    int checked = -1;
    for (int d = 0; d < ymengine::kDigidrumSlotsMax; ++d) {
        if (extras_.digidrums[size_t(d)].empty() && d != cur) continue;
        if (d == cur) checked = int(items.size());
        MenuItem m;
        m.label = "Digidrum " + std::to_string(d + 1) + quotedName(extras_.digiSlots[size_t(d)].name);
        m.raw = !extras_.digiSlots[size_t(d)].name.empty();
        m.pick = [this, pad, d] { setDigiPad(pad, d); };
        items.push_back(std::move(m));
    }
    items.push_back(MenuItem::separatorItem());
    MenuItem num;
    num.label = "Number...";
    num.pick = [this, pad, cur] {
        gemui::Alert::Spec spec;
        spec.lines = {{"Digidrum of pad " + std::to_string(pad + 1)},
                      {"(1 to " + std::to_string(slotCount(plugin::SlotKind::Digidrums)) + "):"}};
        spec.promptButtons();
        spec.inputText = std::to_string(cur + 1);
        spec.inputChars = 5;
        spec.inputMax = 3;
        const int track = cur_;
        gemui::Alert::open(desk_, std::move(spec), [this, pad, track](int button, const std::string& text) {
            if (button != gemui::Alert::kPromptOk || track != cur_) return;
            int n = 0;
            const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
            if (ec != std::errc() || end != text.data() + text.size()) return;
            setDigiPad(pad, std::clamp(n, 1, slotCount(plugin::SlotKind::Digidrums)) - 1);
        });
    };
    items.push_back(std::move(num));
    // ST channel of the pad's Digidrum in the 3-channel modes (Indus, 07/11/2026 05:53): that of the Digidrum
    // track (ST Channel), or A, B or C of its own.
    if (mode3()) {
        items.push_back(MenuItem::separatorItem());
        MenuItem ch;
        ch.label = "ST channel";
        ch.subMarks = true;
        const int own = extras_.digiSlots[size_t(cur)].play.channel;
        // The mark counts the entries, not the rule between them (B-10): with the separator counted, A
        // marked B, B marked C and C marked nothing.
        ch.subCur = own < ymengine::kDigidrumChannelTrack ? -1 : 0;
        const int chip = std::clamp(ymengine::trackRole(plugin::voiceMode(values_), steMask(), cur_).chip, 0, chips() - 1);
        const auto letter = [this, chip](int c) {
            return std::string(1, char('A' + c)) + (chips() > 1 ? std::to_string(chip + 1) : std::string());
        };
        MenuItem track;
        track.label = "Digidrum track";
        track.pick = [this, cur] { setDigiChannel(cur, ymengine::kDigidrumChannelTrack); };
        ch.sub.push_back(std::move(track));
        ch.sub.push_back(MenuItem::separatorItem());
        for (int c = 0; c < 3; ++c) {
            MenuItem m;
            m.label = letter(c);
            m.raw = true;
            m.pick = [this, cur, c] { setDigiChannel(cur, c); };
            if (own == c) ch.subCur = gemui::nextPickIndex(ch.sub);
            ch.sub.push_back(std::move(m));
        }
        items.push_back(std::move(ch));
    }
    trackPopup(anchor, std::move(items), checked);
}

void MainWindow::setDigiChannel(int slot, int channel) {
    const size_t k = size_t(std::clamp(slot, 0, ymengine::kDigidrumSlotsMax - 1));
    if (extras_.digiSlots[k].play.channel == channel) return;
    UndoEntry e;
    e.kind = UndoEntry::Kind::Digi;
    e.index = int(k);
    host_.session().undo.push(undoEntryLike(e));
    host_.editExtras([k, channel](plugin::NonParamState& s) { s.digiSlots[k].play.channel = uint8_t(channel); });
    pullExtras();
}

int MainWindow::slotCount(plugin::SlotKind kind) const noexcept { return plugin::slotCount(extras_, kind); }

int MainWindow::digiPages() const noexcept {
    return (slotCount(plugin::SlotKind::Digidrums) + ymengine::kDigidrumPads - 1) / ymengine::kDigidrumPads;
}

int MainWindow::digiPageStart(int page) const noexcept {
    const int last = std::max(0, slotCount(plugin::SlotKind::Digidrums) - ymengine::kDigidrumPads);
    return std::min(std::max(page, 0) * ymengine::kDigidrumPads, last);
}

int MainWindow::digiPageOf(int track) const noexcept {
    const int kDigiPages = digiPages();
    for (int p = 0; p < kDigiPages; ++p) {
        bool all = true;
        for (int k = 0; k < ymengine::kDigidrumPads && all; ++k) all = digiPad(track, k) == digiPageStart(p) + k;
        if (all) return p;
    }
    return std::min(digiPad(track, 0) / ymengine::kDigidrumPads, kDigiPages - 1);
}

// The arrows of the pads: the eight pads play the eight Digidrums of the page, one undo step of the track.
void MainWindow::setDigiPage(int page) {
    const int t = cur_, start = digiPageStart(std::clamp(page, 0, digiPages() - 1));
    armCur();
    host_.editExtras([t, start](plugin::NonParamState& s) {
        auto& pads = s.tracks[size_t(t)].patch.digiPads;
        for (int k = 0; k < ymengine::kDigidrumPads; ++k) pads[size_t(k)] = uint8_t(start + k);
    });
    pullExtras();
    pushCur();
}

// The Digidrum of a pad: one undo step of the track (the patch holds it), as a setting of the GENERATOR frame.
void MainWindow::setDigiPad(int pad, int slot) {
    const int t = cur_;
    if (digiPad(t, pad) == slot) return;
    armCur();
    host_.editExtras([t, pad, slot](plugin::NonParamState& s) {
        s.tracks[size_t(t)].patch.digiPads[size_t(pad)] = uint8_t(slot);
    });
    pullExtras();
    pushCur();
}

void MainWindow::editPatch(const std::function<void(ymengine::TrackPatch&)>& fn) {
    if (drumTrack()) return;
    const int t = cur_;
    host_.editExtras([t, &fn](plugin::NonParamState& s) { fn(s.tracks[size_t(t)].patch); });
    // Read back before pushCur: it compares the armed step with extras_, which must already hold the edit.
    pullExtras();
    pushCur();
    syncInstrument(t);  // the instrument its steps play
}

// Timer B's shape (in the frame): the eight distinct shapes of R13 (0 to 7 repeat 9 and F), as the
// steps of the Sync Buzzer; a shape under 8 read from a patch is listed after them.
void MainWindow::buzTbShapeMenu(gemui::Button& anchor) {
    const int cur = extras_.tracks[size_t(cur_)].patch.buzzBShape & 15;
    std::vector<gemui::MenuItem> items;
    int checked = 0;
    const auto add = [&](int v) {
        if (v == cur) checked = int(items.size());
        gemui::MenuItem m;
        m.label = std::string(1, "0123456789ABCDEF"[v]);
        m.icon = &icons::kShapes[size_t(v)].bitmap();
        m.pick = [this, v] { editPatch([v](ymengine::TrackPatch& p) { p.buzzBShape = uint8_t(v); }); };
        items.push_back(std::move(m));
    };
    for (int v = 8; v < 16; ++v) add(v);
    if (cur < 8) add(cur);
    trackPopup(anchor, std::move(items), checked);
}

void MainWindow::buzPresetsMenu(gemui::Widget& anchor) {
    std::vector<MenuItem> items;
    for (int k = 0; k < int(kBuzzerPresets.size()); ++k) {
        MenuItem m;
        m.label = kBuzzerPresets[size_t(k)].name;
        m.pick = [this, k] { applyBuzzerPreset(k); };
        items.push_back(std::move(m));
    }
    trackPopup(anchor, std::move(items), gemui::kNoMarks);
}

MainWindow::WaveForm MainWindow::waveFormOf(const ymengine::TrackPatch& p) noexcept { return p.sidForm; }

MainWindow::WaveForm MainWindow::waveForm() const noexcept { return waveFormOf(extras_.tracks[size_t(cur_)].patch); }

void MainWindow::waveFormMenu(gemui::Widget& anchor) {
    std::vector<MenuItem> items;
    int checked = 0;
    for (const WaveForm f : kSidFormMenu) {
        if (f == waveForm()) checked = int(items.size());
        MenuItem m;
        m.label = kSidFormNames[size_t(f)];
        m.pick = [this, f] { setWaveForm(f); };
        items.push_back(std::move(m));
    }
    trackPopup(anchor, std::move(items), checked);
}

// The scales of the FM wave: each keeps its own wave, Steps is shared; one undo step.
void MainWindow::fmScaleMenu(gemui::Widget& anchor) {
    std::vector<MenuItem> items;
    for (int k = 0; k < ymengine::kFmScales; ++k) {
        MenuItem m;
        m.label = kFmScaleNames[size_t(k)];
        m.pick = [this, k] {
            if (int(extras_.tracks[size_t(cur_)].patch.fmScale) == k) return;
            editPatch([k](ymengine::TrackPatch& p) { p.fmScale = ymengine::fmScaleOf(k); });
        };
        items.push_back(std::move(m));
    }
    trackPopup(anchor, std::move(items), fmSemitones() ? 1 : 0);
}

// The drum shown in the frame and in the Drum Kit window: not a setting of the track, it follows no focus.
void MainWindow::kitInstMenu() {
    std::vector<MenuItem> items;
    for (int k = 0; k < ymengine::kDrumSlots; ++k) {
        MenuItem m;
        m.label = std::string(KitWindow::instName(k));
        m.pick = [this, k] { kit_.selectInst(k); };
        items.push_back(std::move(m));
    }
    popup(kitInstSel_, std::move(items), kit_.inst());
}

void MainWindow::subMenu() {
    std::vector<MenuItem> items;
    for (int k = 1; k <= ymengine::kSubOctMax; ++k) {  // -1 oct, -2 oct; Off is the box
        MenuItem m;
        m.label = kSubNames[size_t(k - 1)];
        m.pick = [this, k] {
            if (extras_.tracks[size_t(cur_)].patch.subOct == k) return;
            editPatch([k](ymengine::TrackPatch& p) { p.subOct = uint8_t(k); });
        };
        items.push_back(std::move(m));
    }
    trackPopup(subSel_, std::move(items),
               std::clamp<int>(extras_.tracks[size_t(cur_)].patch.subOct, 1, ymengine::kSubOctMax) - 1);
}

bool MainWindow::fmSemitones() const noexcept {
    return extras_.tracks[size_t(cur_)].patch.fmScale == ymengine::FmScale::Semitones;
}

// A form of the SID wave menu (24/10/2026), one undo step; each form keeps the Steps, Period and Width of the
// others. Sine and Bounce: the sine at the phase and period of the track, between volumes 3 and 15;
// from Base, as many Steps as its Period, one cycle in a period of the note, which plays the note (16 Steps
// before). Custom: the bars drawn; bars all at 0 from Base or Square take the square played then, to draw from.
void MainWindow::setWaveForm(WaveForm f) {
    const WaveForm was = waveForm();
    if (f == was) return;
    const uint8_t low = uint8_t(std::clamp(iv(Track::SidVmin), 0, 15));
    editPatch([f, was, low](ymengine::TrackPatch& p) {
        p.sidForm = f;
        const int n = std::clamp<int>(p.sidWaveLen, 2, ymengine::kSidWaveSteps);
        if (ymengine::sineForm(f)) {
            p.sidWave = ymengine::sineSidWave(3, 15, p.sidWavePhase, p.sidWavePeriod, f == WaveForm::Bounce);
            if (was == WaveForm::Base)
                p.sidWaveLen = uint8_t(std::clamp<int>(p.sidWavePeriod, 2, ymengine::kSidWaveSteps));
        } else if (f == WaveForm::Custom && !ymengine::sineForm(was) &&
                   std::all_of(p.sidWave.begin(), p.sidWave.end(), [](uint8_t v) { return v == 0; })) {
            const int high = was == WaveForm::Square ? std::clamp<int>(p.sidWidth, 1, n - 1) : n / 2;
            for (int k = 0; k < ymengine::kSidWaveSteps; ++k) p.sidWave[size_t(k)] = k < high ? 15 : k < n ? low : 0;
        }
    });
}

void MainWindow::buzzStepMenu(int step, gemui::Widget& anchor) {
    // The shape of the track, then the eight distinct shapes of R13 (0 to 7 repeat 9 and F), then Hold.
    static constexpr const char* kHex = "0123456789ABCDEF";
    const int cur = extras_.tracks[size_t(cur_)].patch.buzzShapes[size_t(step)];
    const int track = std::clamp(iv(Track::EnvShape), 0, 15);
    std::vector<MenuItem> items;
    int checked = 0;
    auto add = [&](std::string label, int v, int icon) {
        if (v == cur) checked = int(items.size());
        MenuItem m;
        m.label = std::move(label);
        m.icon = icon >= 0 ? &icons::kShapes[size_t(icon)].bitmap() : nullptr;
        m.pick = [this, step, v] {
            editPatch([step, v](ymengine::TrackPatch& p) { p.buzzShapes[size_t(step)] = uint8_t(v); });
        };
        items.push_back(std::move(m));
    };
    add(std::string("Track (") + kHex[track] + ")", 0, track);
    for (int s = 8; s < 16; ++s) add(std::string(1, kHex[s]), s, s);
    if (cur > 0 && cur < 8) add(std::string(1, kHex[cur]), cur, cur);  // value from an old state or a patch
    add("Hold (no restart)", ymengine::kBuzzHold, -1);  // keeps the shape running
    trackPopup(anchor, std::move(items), checked);
}

void MainWindow::applyBuzzerPreset(int k) {
    // A single undo step: the first setting pushes the previous state (armed when the button is pressed). The track
    // stays a Sync Buzzer, its volume mode, tone and noise untouched.
    if (drumTrack() || generator() != int(Generator::SyncBuzzer)) return;
    const BuzzerPreset& p = kBuzzerPresets[size_t(k)];
    set(Track::EnvShape, float(p.shape));
    editPatch([&p](ymengine::TrackPatch& t) {
        t.envTuned = true;
        t.envRatioN = uint8_t(p.n);
        t.envRatioD = uint8_t(p.d);
        t.envFineCents = 0;
        t.ymPad = p.pad;
    });
}

void MainWindow::selectSlot(int slot) {
    const int track = cur_;
    host_.editExtras([track, slot](plugin::NonParamState& s) {
        s.tracks[size_t(track)].patch.digidrumSlot = uint8_t(slot);
    });
}

void MainWindow::showMessage(std::string_view text, gemui::AlertIcon icon) {
    gemui::Alert::Spec spec;
    spec.lines = {{std::string(text)}};
    spec.icon = icon;
    gemui::Alert::open(desk_, std::move(spec));
}

void MainWindow::notAvailable(std::string_view what) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    spec.lines = {{std::string(what) + ":"}, {"not available in this version yet."}};
    gemui::Alert::open(desk_, std::move(spec));
}

// ------------------------------------------------------------------------------------------ floating windows
// Opening of the floating windows, the undo steps of a track and of the mix, programs and factory sounds, views
// (Synth, Studio, Player), and the places of the windows saved into and restored from the session.

// Services the floating windows share through the main window: state read back, undo steps that are not patterns or
// the Song, and the places of the windows in the editor session.

void MainWindow::followPattern(int idx) {
    // The copy is the host's state as last read (no other change since): it can change the same way.
    const bool inStep = host_.extrasVersion() == extrasVersion_;
    if (inStep && host_.followPattern(idx)) {
        // One version more: this change alone. Any other change meanwhile (another thread): the whole state read again.
        if (host_.extrasVersion() != extrasVersion_ + 1) {
            pullExtras();
            return;
        }
        extras_.seq.applied(idx);
        extrasVersion_ = host_.extrasVersion();
        refresh();
        return;
    }
    host_.editExtras([idx](plugin::NonParamState& s) { s.seq.applied(idx); });
    pullExtras();
}

void MainWindow::pullExtras() {
    extrasVersion_ = host_.extrasVersion();
    extras_ = std::move(*onHeap([&] { return host_.extras(); }));
    refresh();
}

// The window buttons of the main window and their windows, in the order of winBtns_, then Master FX, Sequencer, Song
// and Session.
std::vector<std::pair<Button*, gemui::FloatWindow*>> MainWindow::windowButtons() {
    return {{&winBtns_[0], &mix_},  {&winBtns_[1], &arp_},       {&winBtns_[2], &orn_},  {&winBtns_[3], &trackFx_},
            {&winBtns_[4], &seq_},  {&winBtns_[5], &tracker_},   {&winBtns_[6], &lib_},  {&fxBtn_, &masterFx_},
            {&arrBtn_, &arrange_},  {&songBtn_, &song_},         {&sessionBtn_, &session_}};
}

void MainWindow::syncWindowButtons() {
    // A window open, its button stays pressed until the window closes (Indus, 20/11/2026 02:36); the
    // prototype's syncWinBtns showed no state.
    for (const auto& [b, win] : windowButtons()) b->setOn(win->isOpen());
    // The buttons inside the Piano Roll, the Tracker and the Sequencer that open another window, pressed while it is
    // open, as Song (Indus, 22/11/2026 15:20 and 15:31); a click opens it or brings it to the front.
    const bool euclid = seq_.euclidWin_ && seq_.euclidWin_->isOpen();
    for (gemui::Button* b : {&seq_.euclid_, &tracker_.euclid_}) b->setOn(euclid);
    for (gemui::Button* b : {&seq_.insOpen_, &tracker_.insOpen_}) b->setOn(ins_.isOpen());
    for (gemui::Button* b : {&seq_.plen_, &tracker_.plen_}) b->setOn(poly_.isOpen());
    for (gemui::Button* b : {&kbdMap_, &seq_.keys_.kbdMap, &tracker_.keys_.kbdMap}) b->setOn(kbdWin_.isOpen());
    seq_.toTracker_.setOn(tracker_.isOpen());
    // DMA samples and Digidrum samples in the GENERATOR frame, as Song (Indus, 22/11/2026 19:22).
    dmaEdit_.setOn(dma_.isOpen());
    digiEdit_.setOn(digi_.isOpen());
    tracker_.toPiano_.setOn(seq_.isOpen());
    arrange_.syncOpenButtons();
}

// A click on the button of a window: opens it, or closes it when it is open.
void MainWindow::toggleWindow(gemui::FloatWindow& win, const std::function<void()>& show) {
    if (win.isOpen()) win.close();
    else show();
    syncWindowButtons();
}

void MainWindow::openSong() { song_.show(); }

void MainWindow::openScope(int track) {
    // openScope: already open, to the front; otherwise one more window, offset by 24 px per open scope.
    if (track < 0 || track > kMasterScope) return;
    auto& w = scopes_[size_t(track)];
    if (w && w->isOpen()) {
        w->open();
        return;
    }
    int n = 0;
    for (const auto& o : scopes_) n += o && o->isOpen();
    if (!w) {
        w = std::make_unique<ScopeWindow>(track);
        add(*w);
    }
    w->setName(scopeName(track));
    // One oscilloscope for a mono track, or a Master mixed to mono.
    w->setStereo(track == kMasterScope ? mix_.masterStereo() : mix_.trackStereo(track));
    w->openAt(n);
}
void MainWindow::openCurve() { curveWin_.show(); }

void MainWindow::songStep(int dir) {
    // songStep: previous or next entry, only in Song mode with a written Song; this mode is switched on from the Song
    // window.
    if (!extras_.global.songMode || extras_.seq.song.empty()) return;
    const auto& entries = extras_.seq.song.entries;
    const int n = int(entries.size());
    // Jumps are not played: the arrow skips them.
    int i = song_.songPos_;
    for (int k = 0; k < n; ++k) {
        i = ((i + dir) % n + n) % n;  // wraps around at both ends
        if (entries[size_t(i)].kind != ymseq::SongKind::Loop) break;
    }
    song_.jump(i);
}

void MainWindow::previewNote(int note, int velocity) {
    // previewNote: the previous note cut, a note of 240 ms at most, velocity 110 (the Euclid's Listen, its hit's).
    if (note < 0 || note > 127) return;
    if (previewN_ >= 0) host_.screenMidi(0x80, uint8_t(previewN_), 0);
    host_.screenMidi(0x90, uint8_t(note), uint8_t(std::clamp(velocity, 1, 127)));
    previewN_ = note;
    // The note off comes from a desktop timer, run by tick(): "at most" 240 ms, as a new preview cuts it first.
    desk_.cancel(previewTimer_);
    previewTimer_ = desk_.after(240, [this] {
        previewTimer_ = 0;
        if (previewN_ >= 0) host_.screenMidi(0x80, uint8_t(previewN_), 0);
        previewN_ = -1;
    });
}

// The parameters the Song's curves set at the place played (Driver::applyAutomation): in the 16 to 64 channel modes the
// curve as drawn, in Authentic 3ch and Multi-PSG a value per step on the parameters the replay routine plays; sorted by
// index. Empty when the Song does not play.
void MainWindow::curvesShown(std::vector<std::pair<int, float>>& out) const {
    out.clear();
    const auto& song = extras_.seq.song;
    const auto& st = playedSeq_;
    if (song.automation.empty() || !st.playing) return;
    if (st.session) {  // the clips' curves, as Driver::sessionCurves plays them (review of 26/11/2026)
        sessionCurvesShown(out);
        return;
    }
    if (!extras_.global.songMode) return;
    if (st.songPos < 0 || st.songPos >= song.size()) return;
    int64_t start = 0;
    int len = 0;
    for (int i = 0; i <= st.songPos; ++i) {
        const ymseq::SongEntry& e = song.entries[size_t(i)];
        len = extras_.seq.entrySteps(e);
        if (i < st.songPos) start += int64_t(len) * ymseq::Project::entryRepeats(e);
    }
    const bool studio = ymengine::studioMode(plugin::voiceMode(values_));
    double x = double(start) + double(std::max(0, st.songRep)) * len + std::max(0, st.step);
    if (studio) x += std::clamp(st.stepFrac, 0.0, 1.0);
    for (const ymseq::AutoLane& l : song.automation) {
        if (l.points.empty() || l.param < 0 || l.param >= plugin::kParamCount) continue;
        if (!studio && !plugin::authenticCurveParam(l.param)) continue;
        const plugin::ParamSpec& spec = plugin::paramSpec(l.param);
        const bool stepped = spec.kind == plugin::ParamKind::Bool || spec.kind == plugin::ParamKind::Choice;
        out.emplace_back(l.param, plugin::clampToSpec(spec, l.valueAt(x, stepped)));
    }
    std::sort(out.begin(), out.end());
}

// The host's values, those of the project, without the curves played.
plugin::ParamValues MainWindow::projectValues() const {
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
    return v;
}

// In the Session: each track's clip at its place in the first Song entry of its pattern, when its
// trigger plays the curves (the other way after an Alt+click); the tempo, TK and global curves stay out.
void MainWindow::sessionCurvesShown(std::vector<std::pair<int, float>>& out) const {
    const ymseq::Project& pr = extras_.seq;
    const auto& st = playedSeq_;
    std::array<int64_t, ymseq::kPatterns> from;
    from.fill(-1);
    int64_t at = 0;
    for (const ymseq::SongEntry& e : pr.song.entries) {
        if (e.kind == ymseq::SongKind::Pattern && e.pat >= 0 && e.pat < ymseq::kPatterns && from[size_t(e.pat)] < 0)
            from[size_t(e.pat)] = at;
        at += int64_t(pr.entrySteps(e)) * ymseq::Project::entryRepeats(e);
    }
    const bool studio = ymengine::studioMode(plugin::voiceMode(values_));
    for (const ymseq::AutoLane& l : pr.song.automation) {
        if (l.points.empty() || l.param < 0 || l.param >= plugin::kParamCount) continue;
        if (!studio && !plugin::authenticCurveParam(l.param)) continue;
        const plugin::ParamSpec& spec = plugin::paramSpec(l.param);
        const int t = spec.track;
        if (t < 0 || t >= plugin::kTracks) continue;
        const int clip = st.clip[size_t(t)];
        if (clip < 0 || clip >= ymseq::kPatterns || from[size_t(clip)] < 0) continue;
        if (pr.session.playsCurves(t, clip) == bool(st.clipFlip >> t & 1)) continue;
        double x = double(from[size_t(clip)]) + std::max(0, int(st.clipStep[size_t(t)]));
        if (studio) x += std::clamp(st.stepFrac, 0.0, 1.0);
        const bool stepped = spec.kind == plugin::ParamKind::Bool || spec.kind == plugin::ParamKind::Choice;
        out.emplace_back(l.param, plugin::clampToSpec(spec, l.valueAt(x, stepped)));
    }
    std::sort(out.begin(), out.end());
}

// Undo step of the same kind and target as `e` (track, sample slot, number of patterns...), holding the state as it
// is now. Used to keep the state before an edit, by Undo and Redo to keep the state they are about to replace (the
// step of the other direction, SeqWindow::entryLike), and by pushCur to see whether anything changed.
UndoEntry MainWindow::undoEntryLike(const UndoEntry& e) const {
    if (e.kind == UndoEntry::Kind::Mix && e.index == UndoEntry::kCancelStep) return cancelEntryLike(e);
    UndoEntry u;
    u.kind = e.kind;
    // The parameters go into `params` in a fixed order, which applyUndoEntry rebuilds to know which parameter each
    // value belongs to.
    if (e.kind == UndoEntry::Kind::Track) {
        u.index = e.index;
        for (int f = 0; f < plugin::kTrackParams; ++f)
            if (chanField(Track(f))) u.params.push_back(host_.param(paramIndex(e.index, Track(f))));
        u.arp = extras_.tracks[size_t(e.index)].arp;
        u.orn = TrackOrnament::of(extras_.tracks[size_t(e.index)].patch);
        u.instrument = extras_.trackInstruments[size_t(e.index)];
        if (e.pitchBank)  // the Modulation window edits a table of the bank
            u.pitchBank = std::make_shared<const std::vector<ymseq::PitchSlot>>(extras_.seq.pitchBank);
    } else if (e.kind == UndoEntry::Kind::Mix) {
        for (int t = 0; t < plugin::kTracks; ++t)
            for (Track f : kMixFields) u.params.push_back(host_.param(paramIndex(t, f)));
    } else if (e.kind == UndoEntry::Kind::Kit) {
        u.kit = extras_.kit;
    } else if (e.kind == UndoEntry::Kind::Dma) {
        u.index = e.index;
        u.dma = std::make_shared<const ymengine::DmaParams>(extras_.dma);
        u.dmaNames.assign(extras_.dmaNames.begin(), extras_.dmaNames.end());
        if (e.index >= 0 && e.index < ymengine::kDmaSlotsMax) u.dmaBytes = extras_.dmaSamples[size_t(e.index)];
        if (e.index == -2) {  // every slot and the tracks and instruments that name one
            u.dmaSamples.assign(extras_.dmaSamples.begin(), extras_.dmaSamples.end());
            for (const auto& t : extras_.tracks) u.dmaSlotAll.push_back(t.patch.dmaSlot);
            for (const auto& i : extras_.instruments) u.dmaSlotAll.push_back(i.patch.dmaSlot);
        }
    } else if (e.kind == UndoEntry::Kind::Digi && e.index < 0) {
        // Every slot and the pads that name them.
        u.index = -1;
        u.digiBytes = true;
        u.digiSlots.assign(extras_.digiSlots.begin(), extras_.digiSlots.end());
        u.digidrums.assign(extras_.digidrums.begin(), extras_.digidrums.end());
        for (const auto& t : extras_.tracks) u.digiPadsAll.push_back(t.patch.digiPads);
        for (const auto& i : extras_.instruments) u.digiPadsAll.push_back(i.patch.digiPads);
    } else if (e.kind == UndoEntry::Kind::Digi) {
        const int k = std::clamp(e.index, 0, ymengine::kDigidrumSlotsMax - 1);
        u.index = k;
        u.digiBytes = e.digiBytes;
        u.digi = extras_.digiSlots[size_t(k)];
        if (e.digiBytes) u.digiNibbles = extras_.digidrums[size_t(k)];
        else u.digi.source.clear();  // settings only: the source stays the current one
    } else if (e.kind == UndoEntry::Kind::Instr) {
        // Instruments window: the slots it changes; a renumbering also every pattern and the tracks.
        u.index = e.index;
        u.insSlots = e.insSlots;
        for (int k : e.insSlots)
            u.instruments.push_back(k >= 0 && k < plugin::kInstruments ? extras_.instruments[size_t(k)] : plugin::Instrument{});
        if (e.index == 1) {
            u.patterns.assign(extras_.seq.patterns.begin(), extras_.seq.patterns.end());
            u.trackIns = extras_.trackInstruments;
        }
    } else if (e.kind == UndoEntry::Kind::Grid) {
        // Resolution change that fitted the notes: every pattern, the Song, the tracks' own lengths and the
        // rate.
        const ymseq::Project& p = extras_.seq;
        u.index = extras_.global.resolution;
        u.timing = extras_.global.timing;
        u.patterns.assign(p.patterns.begin(), p.patterns.end());
        u.used = p.used;
        u.songs = p.allSongs();  // every Song: the resolution fits them all
        u.current = p.songIndex;
        for (int t = 0; t < ymseq::kTracks; ++t) u.lengths[size_t(t)] = p.tracks[size_t(t)].length;
        u.polymetry = e.polymetry;  // the Polymetry window's step: also the divisions, phases and restarts
        if (e.polymetry)
            for (int t = 0; t < ymseq::kTracks; ++t) {
                const ymseq::TrackSeq& ts = p.tracks[size_t(t)];
                u.divisions[size_t(t)] = ts.division;
                u.phases[size_t(t)] = ts.phase;
                u.restarts[size_t(t)] = ts.restart;
            }
    } else if (e.kind == UndoEntry::Kind::Import) {
        // MIDI import: patterns replaced, Song, current pattern, tracks (On, Generator, own length) and free tempo; XM
        // import: also instruments, DMA slots, machine, VBL rate and sequencer rate; YM, SNDH or maxYMiser import:
        // also instruments, sequencer rate and groove, voice mode, MPE, VBL rate, Tuning A4 and the
        // levels of the tracks, and the Digidrum slots and channels when the song has digidrums.
        u.index = std::clamp(e.index, 0, ymseq::kPatterns);
        u.patterns.assign(extras_.seq.patterns.begin(), extras_.seq.patterns.begin() + u.index);
        u.used = extras_.seq.used;
        u.current = extras_.seq.current;
        u.song = extras_.seq.song;
        u.songs = extras_.seq.allSongs();  // every Song: an import of several subsongs replaces them
        u.songAt = extras_.seq.songIndex;
        for (int t = 0; t < ymseq::kTracks; ++t) u.lengths[size_t(t)] = extras_.seq.tracks[size_t(t)].length;
        u.trackColors = extras_.trackColors;
        u.trackNames = extras_.trackNames;
        for (int t = 0; t < plugin::kTracks; ++t) {
            u.params.push_back(host_.param(paramIndex(t, Track::On)));
            u.params.push_back(host_.param(paramIndex(t, Track::Generator)));
        }
        u.params.push_back(host_.param(paramIndex(Global::FreeTempo)));
        if (e.xm || e.registers) {  // the frames played and the table of notes
            u.framesPlayed = extras_.global.framesPlayed;
            u.framesOf = extras_.global.framesOf;
            u.framesPhase = extras_.global.framesPhase;
            u.volSubtract = extras_.global.volSubtract;
            u.digiNoteFirst = extras_.global.digiNoteFirst;
            u.noteTable = std::make_shared<const ymengine::NoteTable>(extras_.global.noteTable);
            u.pitchBank = std::make_shared<const std::vector<ymseq::PitchSlot>>(extras_.seq.pitchBank);
        }
        if (e.xm) {
            u.xm = true;
            u.slots = std::clamp(e.slots, 0, int(extras_.instruments.size()));
            u.instruments.assign(extras_.instruments.begin(), extras_.instruments.begin() + u.slots);
            u.dma = std::make_shared<const ymengine::DmaParams>(extras_.dma);
            // The DMA slots are fewer than the instruments (kDmaSlotsMax, 255): a freeze into instrument 300 keeps
            // `slots` instruments but only the DMA slots that exist.
            // An import unloads the slots the module does not fill: all of them kept.
            const size_t dmaN = e.freeze ? std::min(size_t(u.slots), extras_.dmaSamples.size()) : extras_.dmaSamples.size();
            u.dmaSamples.assign(extras_.dmaSamples.begin(), extras_.dmaSamples.begin() + ptrdiff_t(dmaN));
            u.dmaNames.assign(extras_.dmaNames.begin(), extras_.dmaNames.end());
            u.timing = extras_.global.timing;
            u.speed = extras_.global.speed;
            u.params.push_back(host_.param(paramIndex(Global::Computer)));
            u.params.push_back(host_.param(paramIndex(Global::VblRate)));
            u.params.push_back(host_.param(paramIndex(Global::VoiceMode)));  // 32 ch chosen
            u.params.push_back(host_.param(paramIndex(Global::VblHz)));      // a Custom VBL rate
            u.params.push_back(host_.param(paramIndex(Global::ChipClock)));  // the STE's clock
            if (e.digis) {  // the Digidrums an import unloads
                u.digis = true;
                u.digiSlots.assign(extras_.digiSlots.begin(), extras_.digiSlots.end());
                u.digidrums.assign(extras_.digidrums.begin(), extras_.digidrums.end());
                u.digidrumChannel = extras_.global.digidrumChannel;
            }
            if (e.freeze) {  // the tracks muted by a freeze
                u.freeze = true;
                for (int t = 0; t < plugin::kTracks; ++t) {
                    u.params.push_back(host_.param(paramIndex(t, Track::Mute)));
                    u.params.push_back(host_.param(paramIndex(t, Track::MuteR)));
                }
            }
        }
        if (e.registers) {
            u.registers = true;
            u.slots = std::clamp(e.slots, 0, int(extras_.instruments.size()));
            u.instruments.assign(extras_.instruments.begin(), extras_.instruments.begin() + u.slots);
            u.timing = extras_.global.timing;
            u.speed = extras_.global.speed;
            u.grooveLength = extras_.global.grooveLength;
            u.groove = extras_.global.groove;
            // The resolution, signature, arpeggio clock, divisions and tags the import may change (review 22/11/2026,
            // R5, R6, R65).
            u.resolution = extras_.global.resolution;
            u.sigNum = extras_.global.sigNum;
            u.sigDen = extras_.global.sigDen;
            u.arpClock = extras_.global.arpClock;
            u.arpDivision = extras_.global.arpDivision;
            for (int t = 0; t < ymseq::kTracks; ++t) u.divisions[size_t(t)] = extras_.seq.tracks[size_t(t)].division;
            u.tags = extras_.tags;
            for (int idx : registerImportParams()) u.params.push_back(host_.param(idx));
            if (e.digis) {
                u.digis = true;
                u.digiSlots.assign(extras_.digiSlots.begin(), extras_.digiSlots.end());
                u.digidrums.assign(extras_.digidrums.begin(), extras_.digidrums.end());
                u.digidrumChannel = extras_.global.digidrumChannel;
            }
            if (e.dmaSlots > 0) {  // the DMA sound of an SNDH
                u.dmaSlots = std::min({e.dmaSlots, ymengine::kDmaSlotsMax, int(extras_.dmaSamples.size())});
                u.dma = std::make_shared<const ymengine::DmaParams>(extras_.dma);
                u.dmaSamples.assign(extras_.dmaSamples.begin(), extras_.dmaSamples.begin() + u.dmaSlots);
                u.dmaNames.assign(extras_.dmaNames.begin(), extras_.dmaNames.end());
            }
        }
    }
    return u;
}

void MainWindow::applyUndoEntry(const UndoEntry& e) {
    // applyUndoEntry (chan, mix, kit): each parameter comes back through a host gesture, the arpeggio, the Modulation
    // table and the kit through the state.
    if (e.kind == UndoEntry::Kind::Mix && e.index == UndoEntry::kCancelStep) {  // a Cancel
        applyCancelEntry(e);
        return;
    }
    // Kit: the Chipdrum kit's eight instruments.
    if (e.kind == UndoEntry::Kind::Kit) {
        const ymengine::KitParams kit = e.kit;
        host_.editExtras([&kit](plugin::NonParamState& s) { s.kit = kit; });
        pullExtras();
        return;
    }
    // Dma: the samples' settings and names, the bytes of slot `index`; index -2, every slot and the DMA sample of every
    // track and instrument.
    if (e.kind == UndoEntry::Kind::Dma) {
        const UndoEntry d = e;
        host_.editExtras([&d](plugin::NonParamState& s) {
            if (d.dma) s.dma = *d.dma;
            std::copy_n(d.dmaNames.begin(), std::min(d.dmaNames.size(), s.dmaNames.size()), s.dmaNames.begin());
            if (d.index >= 0 && d.index < ymengine::kDmaSlotsMax) s.dmaSamples[size_t(d.index)] = d.dmaBytes;
            if (d.index == -2) {
                for (size_t k = 0; k < d.dmaSamples.size() && k < s.dmaSamples.size(); ++k)
                    s.dmaSamples[k] = d.dmaSamples[k];
                size_t i = 0;
                for (auto& t : s.tracks)
                    if (i < d.dmaSlotAll.size()) t.patch.dmaSlot = d.dmaSlotAll[i++];
                for (auto& x : s.instruments)
                    if (i < d.dmaSlotAll.size()) x.patch.dmaSlot = d.dmaSlotAll[i++];
            }
        });
        pullExtras();
        return;
    }
    // Digi with index -1: every Digidrum slot and the pads of every track and instrument.
    if (e.kind == UndoEntry::Kind::Digi && e.index < 0) {
        const UndoEntry d = e;
        host_.editExtras([&d](plugin::NonParamState& s) {
            for (size_t k = 0; k < d.digiSlots.size() && k < s.digiSlots.size(); ++k) s.digiSlots[k] = d.digiSlots[k];
            for (size_t k = 0; k < d.digidrums.size() && k < s.digidrums.size(); ++k) s.digidrums[k] = d.digidrums[k];
            size_t i = 0;
            for (auto& t : s.tracks)
                if (i < d.digiPadsAll.size()) t.patch.digiPads = d.digiPadsAll[i++];
            for (auto& x : s.instruments)
                if (i < d.digiPadsAll.size()) x.patch.digiPads = d.digiPadsAll[i++];
        });
        pullExtras();
        return;
    }
    if (e.kind == UndoEntry::Kind::Digi) {
        // Settings only: the source and the played values stay; otherwise the whole slot comes back.
        const UndoEntry d = e;
        host_.editExtras([&d](plugin::NonParamState& s) {
            const size_t k = size_t(std::clamp(d.index, 0, ymengine::kDigidrumSlotsMax - 1));
            plugin::DigidrumSlotState slot = d.digi;
            if (d.digiBytes) {
                s.digidrums[k] = d.digiNibbles;
            } else {
                // A load (not undoable) may have changed the sample since: loop brought back within its length.
                slot.source = s.digiSlots[k].source;
                const auto len = uint32_t(s.digidrums[k].size());
                slot.play.end = std::min(slot.play.end, len);
                slot.play.start = std::min(slot.play.start, slot.play.end);
            }
            s.digiSlots[k] = std::move(slot);
        });
        pullExtras();
        return;
    }
    // Instr: the instrument slots kept; index 1 (a renumbering) also every pattern and the tracks' instruments.
    if (e.kind == UndoEntry::Kind::Instr) {
        const UndoEntry d = e;
        host_.editExtras([&d](plugin::NonParamState& s) {
            for (size_t i = 0; i < d.insSlots.size() && i < d.instruments.size(); ++i)
                if (d.insSlots[i] >= 0 && d.insSlots[i] < plugin::kInstruments)
                    s.instruments[size_t(d.insSlots[i])] = d.instruments[i];
            if (d.index != 1) return;
            for (size_t k = 0; k < d.patterns.size() && k < size_t(ymseq::kPatterns); ++k)
                s.seq.patterns[k] = d.patterns[k];
            s.trackInstruments = d.trackIns;
        });
        pullExtras();
        return;
    }
    // Grid: every pattern, the Songs, the tracks' lengths, the resolution (index) and the timing.
    if (e.kind == UndoEntry::Kind::Grid) {
        const UndoEntry d = e;
        host_.editExtras([&d](plugin::NonParamState& s) {
            for (size_t k = 0; k < d.patterns.size() && k < size_t(ymseq::kPatterns); ++k)
                s.seq.patterns[k] = d.patterns[k];
            s.seq.used = d.used;
            s.seq.setSongs(d.songs, d.current);
            for (int t = 0; t < ymseq::kTracks; ++t) s.seq.tracks[size_t(t)].length = d.lengths[size_t(t)];
            if (d.polymetry)  // the Polymetry window's step, the engine's copies with them
                for (int t = 0; t < ymseq::kTracks; ++t) {
                    ymseq::TrackSeq& ts = s.seq.tracks[size_t(t)];
                    ts.division = d.divisions[size_t(t)];
                    ts.phase = d.phases[size_t(t)];
                    ts.restart = d.restarts[size_t(t)];
                    ymengine::TrackSeq& es = s.tracks[size_t(t)].seq;
                    es.length = ts.length;
                    es.division = ts.division;
                    es.phase = ts.phase;
                    es.restart = ts.restart;
                }
            s.global.resolution = uint8_t(std::clamp(d.index, 0, ymseq::kResolutionCount - 1));
            s.global.timing = d.timing;
        });
        pullExtras();
        return;
    }
    // Parameter steps: the indices in the order undoEntryLike stored the values, then one host gesture per value that
    // differs.
    std::vector<int> indices;
    if (e.kind == UndoEntry::Kind::Import) {
        // The previous current pattern comes back like a pattern choice (while playing, at the end of the loop).
        const UndoEntry d = e;
        const bool play = seq_.playing();
        bool changed = false;
        host_.editExtras([&d, play, &changed](plugin::NonParamState& s) {
            for (size_t k = 0; k < d.patterns.size(); ++k) s.seq.patterns[k] = d.patterns[k];
            s.seq.used = d.used;
            if (!d.songs.empty()) s.seq.setSongs(d.songs, d.songAt);
            else s.seq.song = d.song;
            for (int t = 0; t < ymseq::kTracks; ++t) s.seq.tracks[size_t(t)].length = d.lengths[size_t(t)];
            s.trackColors = d.trackColors;
            s.trackNames = d.trackNames;
            s.seq.viewBank = d.current / ymseq::kBankSize;
            changed = s.seq.select(d.current, play);
            if (!d.xm && !d.registers) return;
            for (size_t k = 0; k < d.instruments.size() && k < s.instruments.size(); ++k) s.instruments[k] = d.instruments[k];
            s.global.timing = d.timing;
            s.global.speed = d.speed;
            s.global.framesPlayed = d.framesPlayed;
            s.global.framesOf = d.framesOf;
            s.global.framesPhase = d.framesPhase;
            s.global.volSubtract = d.volSubtract;
            s.global.digiNoteFirst = d.digiNoteFirst;
            if (d.noteTable) s.global.noteTable = *d.noteTable;
            if (d.pitchBank) s.seq.pitchBank = *d.pitchBank;
            if (d.registers) {
                s.global.grooveLength = d.grooveLength;
                s.global.groove = d.groove;
                s.global.resolution = d.resolution;  // review 22/11/2026, R5, R6, R65
                s.global.sigNum = d.sigNum;
                s.global.sigDen = d.sigDen;
                s.global.arpClock = d.arpClock;
                s.global.arpDivision = d.arpDivision;
                for (int t = 0; t < ymseq::kTracks; ++t) {
                    s.seq.tracks[size_t(t)].division = d.divisions[size_t(t)];
                    if (t < plugin::kTracks) s.tracks[size_t(t)].seq.division = d.divisions[size_t(t)];
                }
                s.tags = d.tags;
                if (d.digis) {
                    std::copy_n(d.digiSlots.begin(), std::min(d.digiSlots.size(), s.digiSlots.size()),
                                s.digiSlots.begin());
                    std::copy_n(d.digidrums.begin(), std::min(d.digidrums.size(), s.digidrums.size()),
                                s.digidrums.begin());
                    s.global.digidrumChannel = d.digidrumChannel;
                }
                if (d.dmaSlots > 0) {
                    if (d.dma) s.dma = *d.dma;
                    for (size_t k = 0; k < d.dmaSamples.size() && k < s.dmaSamples.size(); ++k)
                        s.dmaSamples[k] = d.dmaSamples[k];
                    std::copy_n(d.dmaNames.begin(), std::min(d.dmaNames.size(), s.dmaNames.size()),
                                s.dmaNames.begin());
                }
                return;
            }
            if (d.dma) s.dma = *d.dma;
            for (size_t k = 0; k < d.dmaSamples.size() && k < s.dmaSamples.size(); ++k)
                s.dmaSamples[k] = d.dmaSamples[k];
            std::copy_n(d.dmaNames.begin(), std::min(d.dmaNames.size(), s.dmaNames.size()), s.dmaNames.begin());
            if (d.digis) {  // the Digidrums a module import unloaded
                std::copy_n(d.digiSlots.begin(), std::min(d.digiSlots.size(), s.digiSlots.size()), s.digiSlots.begin());
                std::copy_n(d.digidrums.begin(), std::min(d.digidrums.size(), s.digidrums.size()), s.digidrums.begin());
                s.global.digidrumChannel = d.digidrumChannel;
            }
        });
        if (changed) host_.seqCommand(Host::SeqCommand::Select, e.current);
        for (int t = 0; t < plugin::kTracks; ++t) {
            indices.push_back(paramIndex(t, Track::On));
            indices.push_back(paramIndex(t, Track::Generator));
        }
        indices.push_back(paramIndex(Global::FreeTempo));
        if (e.xm) {
            indices.push_back(paramIndex(Global::Computer));
            indices.push_back(paramIndex(Global::VblRate));
            indices.push_back(paramIndex(Global::VoiceMode));
            indices.push_back(paramIndex(Global::VblHz));
            indices.push_back(paramIndex(Global::ChipClock));
            if (e.freeze)
                for (int t = 0; t < plugin::kTracks; ++t) {
                    indices.push_back(paramIndex(t, Track::Mute));
                    indices.push_back(paramIndex(t, Track::MuteR));
                }
        }
        if (e.registers)
            for (int idx : registerImportParams()) indices.push_back(idx);
    } else if (e.kind == UndoEntry::Kind::Track) {
        for (int f = 0; f < plugin::kTrackParams; ++f)
            if (chanField(Track(f))) indices.push_back(paramIndex(e.index, Track(f)));
    } else if (e.kind == UndoEntry::Kind::Mix) {
        for (int t = 0; t < plugin::kTracks; ++t)
            for (Track f : kMixFields) indices.push_back(paramIndex(t, f));
    } else {
        return;
    }
    // One host gesture per parameter whose value differs (the host's automation sees a normal edit).
    uint64_t sounds = 0;  // the tracks whose sound settings came back (non-regression review 27/11/2026, N-UI1)
    for (size_t i = 0; i < indices.size() && i < e.params.size(); ++i) {
        const int idx = indices[i];
        if (host_.param(idx) == e.params[i]) continue;
        host_.beginGesture(idx);
        host_.setParam(idx, e.params[i]);
        host_.endGesture(idx);
        values_[size_t(idx)] = host_.param(idx);
        if (idx >= plugin::kGlobalParams) {
            const int rel = idx - plugin::kGlobalParams;
            if (chanField(Track(rel % plugin::kTrackParams))) sounds |= uint64_t(1) << (rel / plugin::kTrackParams);
        }
    }
    // Track: then its instrument, arpeggio and Modulation table through the state.
    if (e.kind == UndoEntry::Kind::Track) {
        const int t = e.index;
        const ymengine::TrackArp arp = e.arp;
        const TrackOrnament orn = e.orn;
        const uint16_t instrument = e.instrument;
        host_.editExtras([t, &arp, &orn, instrument, &e](plugin::NonParamState& s) {
            if (e.pitchBank) s.seq.pitchBank = *e.pitchBank;
            s.trackInstruments[size_t(t)] = instrument;
            ymengine::TrackArp& a = s.tracks[size_t(t)].arp;
            a.track = arp.track;
            a.land = arp.land;
            a.mode = arp.mode;
            a.octaves = arp.octaves;
            a.table = arp.table;
            a.length = arp.length;
            a.octDir = arp.octDir;  // Up, Down or Both
            a.latch = arp.latch;
            a.keySync = arp.keySync;
            a.swing = arp.swing;
            a.vol = arp.vol;
            a.gate = arp.gate;
            a.ratchet = arp.ratchet;
            orn.applyTo(s.tracks[size_t(t)].patch);
        });
        pullExtras();
        syncInstrument(t);  // its instrument back with it
        sounds &= ~(uint64_t(1) << t);
    }
    pullExtras();
    // The other kinds (Mix...): the instruments of the tracks whose settings came back, with them (N-UI1).
    for (uint64_t m = sounds; m; m &= m - 1) syncInstrument(std::countr_zero(m));
    if (e.kind == UndoEntry::Kind::Import && e.registers) layoutProjectIcons();  // the tags: its name (R65)
}

// Keeps the focused track's state as it is before the edit that may follow (curSnap_).
void MainWindow::armCur() {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Track;
    e.index = cur_;
    if (modTable()) e.pitchBank = std::make_shared<const std::vector<ymseq::PitchSlot>>();  // with the bank
    curSnap_ = undoEntryLike(e);
}

int MainWindow::modTable() const noexcept {
    const int k = host_.session().ornTable;
    return k > 0 && size_t(k) <= extras_.seq.pitchBank.size() && extras_.seq.pitchBank[size_t(k) - 1].table.length ? k : 0;
}

std::string MainWindow::pitchTableLabel(int k) const {
    const auto& bank = extras_.seq.pitchBank;
    if (k <= 0 || size_t(k) > bank.size() || !bank[size_t(k) - 1].table.length) return {};
    const std::string& name = bank[size_t(k) - 1].name;
    return name.empty() ? std::to_string(k) : std::to_string(k) + " " + name;
}

const ymengine::TrackPatch& MainWindow::modPatch() const noexcept {
    const ymengine::TrackPatch& own = extras_.tracks[size_t(cur_)].patch;
    const int k = modTable();
    if (!k) return own;
    const ymengine::PitchTable& t = extras_.seq.pitchBank[size_t(k) - 1].table;
    modPatch_ = own;
    modPatch_.ornamentOn = true;
    modPatch_.ornamentLength = t.length;
    modPatch_.ornamentLoop = t.loop;
    modPatch_.ornamentLoopStart = t.loopStart;
    modPatch_.ornamentRelease = 0;
    modPatch_.ornamentRate = t.rate;
    modPatch_.ornamentPitch = t.pitch;
    modPatch_.rows.period = t.period;
    modPatch_.rows.fix = t.fix;
    modPatch_.ornamentRange = uint8_t(std::clamp(host_.session().ornTableRange, 0, 255));
    return modPatch_;
}

void MainWindow::editModPatch(const std::function<void(ymengine::TrackPatch&)>& fn) {
    const int t = cur_, k = modTable();
    if (!k) {
        host_.editExtras([t, &fn](plugin::NonParamState& s) { fn(s.tracks[size_t(t)].patch); });
    } else {
        ymengine::TrackPatch q = modPatch();
        fn(q);
        host_.session().ornTableRange = q.ornamentRange;
        host_.editExtras([k, &q](plugin::NonParamState& s) {
            if (size_t(k) > s.seq.pitchBank.size()) return;
            ymengine::PitchTable& b = s.seq.pitchBank[size_t(k) - 1].table;
            b.length = uint8_t(std::clamp<int>(q.ornamentLength, 1, ymengine::kOrnamentSteps));
            b.loop = q.ornamentLoop;
            b.loopStart = uint8_t(std::min<int>(q.ornamentLoopStart, b.length - 1));
            b.rate = uint8_t(std::clamp<int>(q.ornamentRate, 1, ymengine::kPitchTableRateMax));
            b.pitch = q.ornamentPitch;
            b.period = q.rows.period;
            b.fix = q.rows.fix;
        });
    }
    pullExtras();
    pushCur();
    if (!k) syncInstrument(t);  // the instrument its steps play (review 27/11/2026)
}

void MainWindow::editBank(const std::function<void(std::vector<ymseq::PitchSlot>&)>& fn) {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Track;
    e.index = cur_;
    e.pitchBank = std::make_shared<const std::vector<ymseq::PitchSlot>>();
    UndoEntry before = undoEntryLike(e);
    host_.editExtras([&fn](plugin::NonParamState& s) {
        fn(s.seq.pitchBank);
        if (s.seq.pitchBank.size() > size_t(ymengine::kPitchTables)) s.seq.pitchBank.resize(size_t(ymengine::kPitchTables));
    });
    pullExtras();
    curSnap_.reset();
    if (!(undoEntryLike(before) == before)) host_.session().undo.push(std::move(before));
}

void MainWindow::pushCur() {
    // One undo step per gesture: the first setting that changes the track pushes the previous state; the next ones of
    // the same gesture (held slider, menu that sets several parameters) find nothing left to push. The undo step of
    // another track (tab changed since) is forgotten.
    if (!curSnap_) return;
    if (curSnap_->index != cur_) {
        curSnap_.reset();
        return;
    }
    if (undoEntryLike(*curSnap_) == *curSnap_) return;  // nothing changed: the undo step stays ready
    host_.session().undo.push(std::move(*curSnap_));
    curSnap_.reset();
}

void MainWindow::applyPatchEntry(const plugin::PatchEntry& e, int program) {
    // libApply on the focused track: one undo step of the track (the prototype made none).
    const int t = cur_;
    const plugin::PatchChange c = plugin::patchChange(e, extras_, t);
    // armCur takes the track as it is; pushCur at the end pushes it once. Each host parameter that differs is set in
    // a host gesture of its own, and values_ is read back from the host; the rest of the patch goes into the
    // non-automatable state of the track.
    armCur();
    for (const auto& [i, v] : c.params) {
        if (host_.param(i) == v) continue;
        host_.beginGesture(i);
        host_.setParam(i, v);
        host_.endGesture(i);
        values_[size_t(i)] = host_.param(i);
    }
    host_.editExtras([&](plugin::NonParamState& s) { s.tracks[size_t(t)] = c.track; });
    if (program >= 0) host_.programLoaded(program);
    pullExtras();
    pushCur();
    syncInstrument(t);
}

// The SOUND < and > buttons: the previous or next program, wrapping, skipping the factory sounds the 3-channel modes
// cannot play whole when the menus leave them out.
void MainWindow::stepProgram(int delta) {
    const int n = plugin::programCount();
    int next = ((int(extras_.program) + delta) % n + n) % n;
    // Real YM only: over the sounds that the menus leave out (Init stays).
    if (factoryAuthenticOnly())
        for (int guard = 0; guard < n && next > 0 && !plugin::factoryAuthentic(size_t(next - 1)); ++guard)
            next = ((next + (delta < 0 ? -1 : 1)) % n + n) % n;
    applyPatchEntry(plugin::programEntry(next), next);
}

// STYM2149 Synth: always the Synth view, never the Player view.
bool MainWindow::synth() const noexcept {
    return host_.synthApp() || plugin::synthView(extras_, host_.standalone());
}

bool MainWindow::player() const noexcept { return !host_.synthApp() && extras_.view == plugin::kViewPlayer; }

// A tune or a project with the STE's DMA sound loaded (Indus, 12/11/2026 00:49): in the Player view, Computer on
// STE (the first PSG's in Multi-PSG, the one the player's chip is); the Synth and Studio views leave it as it is.
// The Player view's STE, its own Computer: the project's left as it is.
void MainWindow::steTuneLoaded() {
    if (player()) setPlayerComputer(1);
}

int MainWindow::playerComputer() const noexcept {
    if (!player()) return -1;
    return std::clamp(std::atoi(host_.preference("playerComputer", "0").c_str()), 0, 1);
}

// Indus, 23/12/2026 11:06 (« Le mode computer devrait être indépendant dans chaque vue »), 👍 on the proposal: the
// Player view plays on a Computer of its own, the Studio and Synth views share the project's.
void MainWindow::setPlayerComputer(int computer) {
    computer = std::clamp(computer, 0, 1);
    if (host_.preference("playerComputer", "0") == std::to_string(computer)) return;
    host_.setPreference("playerComputer", std::to_string(computer));
    sendPlayerComputer();
}

// The player's chip on the Computer of the view; a module played again on it, mixed by the YM on the ST, on
// the DMA on the STE.
void MainWindow::sendPlayerComputer() {
    const int want = playerComputer();
    if (want == computerSent_) return;
    const bool first = computerSent_ == -2;
    computerSent_ = want;
    host_.ymComputer(want);
    if (first) return;
    replayModule();
    refreshScope();  // stereo on the STE
    if (player()) refreshRegisters();  // the computer at the right
}

void MainWindow::syncTitle() {
    // STYM2149 Synth has one view: its name alone.
    std::string t = host_.synthApp() ? baseTitle_
                                     : baseTitle_ + (player() ? " [Player]" : synth() ? " [Synth]" : " [Studio]");
    // The shown project's name after it, with several open or a file of its own.
    if (!player() && (projectCount() > 1 || !projectTitle_.empty()))
        t += " - " + (projectCount() > 1 ? std::to_string(projectIndex() + 1) + " " : "") + projectName(projectIndex());
    if (t != title_.title()) title_.setTitle(t);
    // The Player view has no generators: its bar leaves the title out.
    if (menu_.titleCount() > 3) menu_.setTitleShown(2, !player());  // Generators
    if (menu_.titleCount() > kProjectsMenu) menu_.setTitleShown(kProjectsMenu, host_.standalone() && !player());
    // CHIP and MIDI are of no use to the Player (Indus, 27/11/2026): left out of its bar.
    for (const int k : {chipIndicator_, midiIndicator_})
        if (k >= 0) menu_.setTitleShown(k, !player());
}

void MainWindow::setView(bool synth) { chooseView(synth ? plugin::kViewSynth : plugin::kViewStudio); }

// Options > View: Synth, Studio or Player, stored in the project (NonParamState::view); the Studio windows are closed
// or reopened with it.
void MainWindow::chooseView(uint8_t view) {
    if (host_.synthApp()) view = plugin::kViewSynth;  // STYM2149 Synth: its one view
    const uint8_t shown = player() ? plugin::kViewPlayer : synth() ? plugin::kViewSynth : plugin::kViewStudio;
    if (view == shown && extras_.view != plugin::kViewAuto) return;
    host_.editExtras([view](plugin::NonParamState& s) { s.view = view; });
    if (view == plugin::kViewSynth) {
        // One sound: the Studio windows close, and the first track takes the focus (the keyboard and the host's
        // MIDI play it). The ones that were open are kept, in their stacking order, to be opened again at their
        // places when the Studio view comes back (Indus, 08/11/2026 03:44).
        for (gemui::Widget* c : children())
            if (auto* f = dynamic_cast<gemui::FloatWindow*>(c); f && studioWindow(f) && f->isOpen())
                rememberStudioWindow(f);
        // Session too (Indus, 22/11/2026 17:35, it stayed in front of the Synth view).
        for (gemui::FloatWindow* w :
             std::initializer_list<gemui::FloatWindow*>{&seq_, &tracker_, &arrange_, &session_, &song_, &mix_})
            if (w->isOpen()) w->close();
        if (cur_ != 0) focusTrack(0);
    }
    pullExtras();
    if (!synth() && !player()) reopenStudioWindows();  // Studio again
    // The Player view shown with a tune of the STE's DMA sound loaded in the Studio: Computer on STE too.
    if (player() && host_.ymPlayer().steDma) steTuneLoaded();
    layoutProjectIcons();  // hidden in the Player view
    syncWindowButtons();
}

bool MainWindow::studioWindow(const gemui::FloatWindow* f) const noexcept {
    return f == &seq_ || f == &tracker_ || f == &arrange_ || f == &session_ || f == &song_ || f == &mix_;
}

void MainWindow::rememberStudioWindow(gemui::FloatWindow* f) {
    if (std::find(synthClosed_.begin(), synthClosed_.end(), f) == synthClosed_.end()) synthClosed_.push_back(f);
}

void MainWindow::reopenStudioWindows() {
    // The Studio windows the Synth view closed, at the places they were left, the one in front last.
    std::vector<gemui::FloatWindow*> shown;
    shown.swap(synthClosed_);
    for (gemui::FloatWindow* f : shown)
        if (!f->isOpen()) showWindow(f);
}

std::string MainWindow::soundName() const {
    const int p = int(extras_.program);
    // The sound as the program left it: its name; changed since, or chosen elsewhere (patch, instrument), its name
    // followed by " *".
    const plugin::PatchChange c = plugin::patchChange(plugin::programEntry(p), extras_, cur_);
    const ymengine::TrackPatch& now = extras_.tracks[size_t(cur_)].patch;
    bool same = c.track.patch == now;
    for (const auto& [i, v] : c.params) same = same && values_[size_t(i)] == v;
    return plugin::programName(p) + (same ? "" : " *");
}

// The factory sounds in submenus by generator (melodic ones only), the current program checked.
std::vector<gemui::MenuItem> MainWindow::factoryItems() {
    const auto& all = plugin::factoryPatches();
    const int current = int(extras_.program) - 1;
    // Generator of a factory sound: the melodic ones only, in the order of the Edit menu.
    static constexpr std::array<int, 4> kGens = {int(Generator::Chip), int(Generator::Sid),
                                                 int(Generator::SyncBuzzer), int(Generator::Fm)};
    auto genOf = [](const plugin::PatchEntry& e) {
        const plugin::json::Value* p = e.isObject() ? e.find("patch") : nullptr;
        const plugin::json::Value* g = p && p->isObject() ? p->find("effect") : nullptr;
        return g && g->isNumber() ? int(g->number()) : 0;
    };
    // Real YM only (Indus, 11/11/2026 18:03): the sounds that the 3-channel modes do not play whole left
    // out; otherwise marked with a * in the 8x8 font.
    const bool only3 = factoryAuthenticOnly();
    std::vector<MenuItem> items;
    for (const std::string& cat : plugin::factoryCategories()) {
        MenuItem c;
        c.label = cat;
        c.raw = true;  // categories and names of sounds, not translated
        c.subMarks = true;
        // The sounds of a category by generator (Indus, 11/11/2026 16:49, 1024 sounds, a submenu per
        // generator so that each fits the desktop), each in alphabetical order, case aside (03/11/2026 21:15);
        // the program list of the host keeps the order of the bank, whose numbers projects and hosts keep.
        for (const int g : kGens) {
            std::vector<size_t> order;
            for (size_t k = 0; k < all.size(); ++k)
                if (plugin::patchCategory(all[k]) == cat && genOf(all[k]) == g && (!only3 || plugin::factoryAuthentic(k)))
                    order.push_back(k);
            if (order.empty()) continue;
            std::stable_sort(order.begin(), order.end(), [&all](size_t a, size_t b) {
                const std::string x = plugin::patchName(all[a]), y = plugin::patchName(all[b]);
                return std::lexicographical_compare(x.begin(), x.end(), y.begin(), y.end(), [](char u, char v) {
                    return std::tolower(static_cast<unsigned char>(u)) < std::tolower(static_cast<unsigned char>(v));
                });
            });
            MenuItem gi;
            gi.label = kFxNames[size_t(g)];  // translated, as in the Edit menu
            gi.subMarks = true;
            for (const size_t k : order) {
                MenuItem m;
                m.label = plugin::patchName(all[k]);
                m.raw = true;
                if (!plugin::factoryAuthentic(k)) m.small = "*";
                m.pick = [this, k] { applyPatchEntry(plugin::factoryPatches()[k], int(k) + 1); };
                if (int(k) == current) gi.subCur = int(gi.sub.size());
                gi.sub.push_back(std::move(m));
            }
            if (gi.subCur >= 0) c.subCur = int(c.sub.size());
            c.sub.push_back(std::move(gi));
        }
        if (!c.sub.empty()) items.push_back(std::move(c));
    }
    // User (Indus, 22/12/2026 22:18): the sounds of the patch library, between the factory ones and Real YM
    // only, each side a rule: a submenu per category of the library (Favourites first, No category last), the
    // sounds in alphabetical order, case aside, as the factory ones; a category longer than the desktop holds split
    // by generator as theirs. Each sound with its generator and the *; Real YM only filters them too.
    items.push_back(MenuItem::separatorItem());
    items.push_back(userItem(only3));
    items.push_back(MenuItem::separatorItem());
    MenuItem f;
    f.label = "Real YM only";
    f.checkable = true;
    f.marked = only3;
    f.pick = [this, only3] { host_.setPreference(kFactoryAuthenticPref, only3 ? "0" : "1"); };
    items.push_back(std::move(f));
    return items;
}

MenuItem MainWindow::userItem(bool only3) {
    const std::vector<plugin::PatchEntry>& lib = lib_.reload();
    // The tags the Patches window keeps for its buttons (review, O2: each sound was converted again).
    const std::vector<std::string>& tags = lib_.generatorTags();
    MenuItem u;
    u.label = "User";
    u.tip = "The sounds saved in the Patches window, by category";
    u.subMarks = true;
    // The sounds of `ks`, sorted, as entries (the generator after the name, as on the Patches window's buttons).
    const auto sounds = [this, &lib, &tags](std::vector<int> ks) {
        std::stable_sort(ks.begin(), ks.end(), [&lib](int a, int b) {
            const std::string x = plugin::patchName(lib[size_t(a)]), y = plugin::patchName(lib[size_t(b)]);
            return std::lexicographical_compare(x.begin(), x.end(), y.begin(), y.end(), [](char p, char q) {
                return std::tolower(static_cast<unsigned char>(p)) < std::tolower(static_cast<unsigned char>(q));
            });
        });
        std::vector<MenuItem> out;
        for (const int k : ks) {
            const plugin::PatchEntry& e = lib[size_t(k)];
            MenuItem m;
            m.label = plugin::patchName(e);
            m.raw = true;
            m.small = k < int(tags.size()) ? " " + tags[size_t(k)] : std::string();
            // The library read again at the pick (another instance may have changed it): the same sound or nothing.
            m.pick = [this, k, name = m.label] {
                const std::vector<plugin::PatchEntry>& now = lib_.reload();
                if (k < int(now.size()) && plugin::patchName(now[size_t(k)]) == name) lib_.loadInto(k);
            };
            out.push_back(std::move(m));
        }
        return out;
    };
    // A category's entry: its sounds, or a submenu per generator when they would not fit the desktop.
    const auto category = [&](std::string label, bool raw, const std::vector<int>& ks) {
        MenuItem c;
        c.label = std::move(label);
        c.raw = raw;
        if (int(ks.size()) <= kUserMenuRows) {
            c.sub = sounds(ks);
            return c;
        }
        static constexpr std::array<ymengine::Generator, 7> kGens = {
            ymengine::Generator::Chip,     ymengine::Generator::Sid, ymengine::Generator::SyncBuzzer,
            ymengine::Generator::Fm,       ymengine::Generator::Chipdrum, ymengine::Generator::Digidrum,
            ymengine::Generator::Dma};
        for (const ymengine::Generator g : kGens) {
            std::vector<int> of;
            for (const int k : ks)
                if (plugin::instrumentFromEntry(lib[size_t(k)]).patch.generator == g) of.push_back(k);
            if (of.empty()) continue;
            MenuItem gi;
            gi.label = kFxNames[size_t(g)];  // translated, as in the Edit menu
            gi.sub = sounds(of);
            c.sub.push_back(std::move(gi));
        }
        return c;
    };
    std::vector<int> fav, none;
    for (int k = 0; k < int(lib.size()); ++k) {
        const plugin::PatchEntry& e = lib[size_t(k)];
        if (only3 && !plugin::authenticPatch(e)) continue;
        if (plugin::patchFavourite(e)) fav.push_back(k);
        if (plugin::patchCategory(e).empty()) none.push_back(k);
    }
    // The categories in the Patches window's order, case aside (Indus, 22/12/2026 22:46, review).
    const std::vector<std::string> cats = lib_.categories();
    if (!fav.empty()) u.sub.push_back(category("Favourites", false, fav));
    for (const std::string& c : cats) {
        std::vector<int> ks;
        for (int k = 0; k < int(lib.size()); ++k)
            if (plugin::patchCategory(lib[size_t(k)]) == c && (!only3 || plugin::authenticPatch(lib[size_t(k)])))
                ks.push_back(k);
        if (!ks.empty()) u.sub.push_back(category(c, true, ks));  // all its sounds left out by Real YM only: none
    }
    if (!none.empty()) u.sub.push_back(category("No category", false, none));
    if (u.sub.empty()) {
        u.disabled = true;
        u.why = lib.empty() ? "Save a sound in the Patches window first"
                            : "No sound of the library plays whole on a real YM (Real YM only)";
    }
    return u;
}

bool MainWindow::factoryAuthenticOnly() const { return host_.prefOn(kFactoryAuthenticPref, false); }

// SOUND > Init: after a confirmation, the focused track gets the sound of a new track (program 0).
void MainWindow::initSound() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Initialize the sound of track " + std::to_string(cur_ + 1) + "?"},
                  {"Its settings go back to those of a new track."}};
    spec.confirmButtons();
    const int t = cur_;
    gemui::Alert::open(desk_, std::move(spec), [this, t](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk && t == cur_) applyPatchEntry(plugin::programEntry(0), 0);
    });
}

// SOUND > Random: after a confirmation, a random sound for the focused track (undoable).
void MainWindow::randomizeSound() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Replace the sound of track " + std::to_string(cur_ + 1) + " with a random one?"},
                  {"Undo brings the current sound back."}};
    spec.confirmButtons();
    const int t = cur_;
    gemui::Alert::open(desk_, std::move(spec), [this, t](int button, const std::string&) {
        if (button != gemui::Alert::kConfirmOk || t != cur_) return;
        // A new draw at each pick: the clock, and a count for two picks within its resolution.
        static uint64_t picks = 0;
        const auto now = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
        applyPatchEntry(plugin::randomPatch(now ^ (++picks * 0x9E3779B97F4A7C15ull)));
    });
}

void MainWindow::pressed(gemui::Widget* w) {
    // pointerdown listener of the prototype: a press in the main window or the Arpeggiator (and the Modulation and
    // Track FX windows of STYM2149) prepares an undo step of the track; a press elsewhere on the desktop (other windows,
    // background) forgets it; the menus and the dialogue boxes keep the one of the control that opened them.
    for (gemui::Widget* p = w; p; p = p->parent()) {
        if (p == &frame_ || p == &arp_ || p == &orn_ || p == &stepWin_ || p == &trackFx_) {
            armCur();
            return;
        }
        if (p == this) {
            curSnap_.reset();
            return;
        }
    }
    if (!w && !desk_.hasPopups() && !desk_.hasModal()) curSnap_.reset();
}

void MainWindow::saveWindows() {
    // Places, state and order of the floating windows, kept by the plugin as long as it lives (Session.h).
    EditorSession& s = host_.session();
    int order = 0;
    const std::pair<const gemui::Widget*, const char*> fixed[] = {
        {&seq_, "seq"}, {&tracker_, "tracker"}, {&arrange_, "arrange"}, {&session_, "session"}, {&song_, "song"}, {&mix_, "mix"}, {&arp_, "arp"}, {&orn_, "orn"},
        {&kit_, "kit"}, {&lib_, "lib"}, {&ins_, "ins"},
        {&dma_, "dma"}, {&digi_, "digi"}, {&sampleEd_, "sampleEd"}, {&recWin_, "rec"}, {&ymWin_, "ym"},
        {&curveWin_, "curve"},
        {&kbdWin_, "kbd"}, {&masterFx_, "masterFx"}, {&trackFx_, "trackFx"}, {&settings_, "settings"}, {&help_, "help"},
        {&poly_, "poly"}, {&midiWin_, "midiMap"}};  // Polymetry and MIDI map too (review 22/11/2026, R54)
    // The children are in stacking order (the last one in front): numbering them in that order gives the rank that
    // restoreWindows sorts on.
    for (gemui::Widget* w : children()) {
        std::string name;
        for (const auto& [f, n] : fixed)
            if (w == f) name = n;
        for (int i = 0; i < plugin::kTracks; ++i)
            if (w == scopes_[size_t(i)].get()) name = "scope" + std::to_string(i);
        if (w == scopes_[size_t(kMasterScope)].get()) name = "scopeMaster";
        if (name.empty()) continue;
        WindowPlace& p = s.windows[name];
        p.at = {w->bounds().x, w->bounds().y};
        // A window the Player view hid counts as open: restoreWindows keeps it for Synth or Studio.
        p.open = w->visible() || std::find(playerWindows_.begin(), playerWindows_.end(), w) != playerWindows_.end();
        p.order = ++order;
    }
    WindowPlace& main = s.windows["main"];  // the main window is movable too
    main.at = mainPlace();
    main.open = true;
}

// Editor reopened: every window known to the session goes back to its place, then the open ones are shown from the
// lowest rank up, so that the last one shown, the one that was in front, is in front again. The windows' own show()
// is used where it has one, as it also refreshes the window (and the YM Player shows only with a tune loaded).
void MainWindow::restoreWindows() {
    EditorSession& s = host_.session();
    // The editor closed while Listen played a subsong: the box is gone, its tune with it.
    if (s.listening) {
        if (host_.ymPlayer().loaded) host_.ymClose();
        s.listening = false;
        host_.ymApart(false);
    }
    if (const auto it = s.windows.find("main"); it != s.windows.end()) moveMainTo(it->second.at.x, it->second.at.y);
    std::vector<std::pair<int, gemui::FloatWindow*>> open;
    auto restore = [&](const char* name, gemui::FloatWindow& f) {
        const auto it = s.windows.find(name);
        if (it == s.windows.end()) return;
        f.moveBy(it->second.at.x - f.bounds().x, it->second.at.y - f.bounds().y);
        if (it->second.open) open.emplace_back(it->second.order, &f);
    };
    restore("seq", seq_);
    restore("tracker", tracker_);
    restore("arrange", arrange_);
    restore("song", song_);
    restore("mix", mix_);
    restore("arp", arp_);
    restore("orn", orn_);
    restore("kit", kit_);
    restore("lib", lib_);
    restore("ins", ins_);
    restore("dma", dma_);
    restore("digi", digi_);
    restore("sampleEd", sampleEd_);
    restore("rec", recWin_);
    restore("ym", ymWin_);
    restore("curve", curveWin_);
    restore("session", session_);
    restore("kbd", kbdWin_);
    restore("masterFx", masterFx_);
    restore("trackFx", trackFx_);
    restore("settings", settings_);
    restore("help", help_);
    restore("poly", poly_);  // R54
    restore("midiMap", midiWin_);
    // Scopes: only those that were open (a closed window is forgotten, closeScope).
    for (int i = 0; i <= kMasterScope; ++i) {
        const std::string key = i == kMasterScope ? std::string("scopeMaster") : "scope" + std::to_string(i);
        const auto it = s.windows.find(key);
        if (it == s.windows.end() || !it->second.open) continue;
        auto& w = scopes_[size_t(i)];
        w = std::make_unique<ScopeWindow>(i);
        add(*w);
        w->setName(scopeName(i));
        // Opened at its default place then closed: restore() then moves it to the place kept, and the loop below opens
        // it again in its rank.
        w->openAt(0);
        w->close();
        restore(key.c_str(), *w);
    }
    std::sort(open.begin(), open.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [order, f] : open) {
        // In the Player view, kept for Synth or Studio.
        if (player() && f != &ymWin_) {
            if (std::find(playerWindows_.begin(), playerWindows_.end(), f) == playerWindows_.end())
                playerWindows_.push_back(f);
            continue;
        }
        showWindow(f);
    }
}

void MainWindow::showWindow(gemui::FloatWindow* f) {
    if (studioWindow(f) && synth()) {  // Studio windows, opened again with the Studio view
        rememberStudioWindow(f);
        return;
    }
    if (f == &seq_) seq_.show();
    else if (f == &tracker_) tracker_.show();
    else if (f == &arrange_) arrange_.show();
    else if (f == &session_) session_.show();
    else if (f == &song_) song_.show();
    else if (f == &mix_) mix_.show();
    else if (f == &arp_) arp_.show();
    else if (f == &orn_) orn_.show();
    else if (f == &kit_) kit_.show();
    else if (f == &lib_) lib_.show();
    else if (f == &ins_) ins_.show();
    else if (f == &dma_) dma_.show();
    else if (f == &sampleEd_) sampleEd_.show();
    else if (f == &digi_) digi_.show();
    else if (f == &recWin_) recWin_.show();
    else if (f == &ymWin_) {
        if (!player()) ymWin_.show();  // only if a tune is still loaded; the Player view shows it itself
    }
    else if (f == &curveWin_) curveWin_.show();
    else if (f == &kbdWin_) kbdWin_.show();
    else if (f == &masterFx_) masterFx_.show();
    else if (f == &trackFx_) trackFx_.show();
    else if (f == &settings_) settings_.show();
    else if (f == &poly_) poly_.show();  // R54
    else if (f == &midiWin_) midiWin_.show();
    else f->open();
}

// ------------------------------------------------------------------------------------------ new project
// File > New: what counts as an edited project, the confirmation, and the reset of every setting.

bool MainWindow::projectEdited(bool ignoreView) const {
    // The focused track is not a setting; a parameter that went through the host's normalised value can be off by a
    // rounding error.
    const plugin::ParamValues defaults = plugin::defaultValues();
    for (int i = 0; i < plugin::kParamCount; ++i) {
        const plugin::ParamSpec& spec = plugin::paramSpec(i);
        if (i != plugin::paramIndex(Global::FocusTrack) &&
            std::abs(host_.param(i) - defaults[size_t(i)]) > 1e-4f * (spec.max - spec.min))
            return true;
    }
    // The non-automatable states are compared by their encoded form (State.h), after sanitize() on both: every field
    // that the plugin state saves counts.
    // Same parameter values: the non-automatable states compared. On the heap.
    const auto now = std::make_unique<plugin::PluginState>();
    const auto blank = std::make_unique<plugin::PluginState>();
    now->extras = std::move(*onHeap([&] { return host_.extras(); }));
    blank->extras = std::move(*onHeap([&] { return host_.newExtras(); }));
    plugin::sanitize(now->extras);
    plugin::sanitize(blank->extras);
    if (ignoreView) blank->extras.view = now->extras.view;
    return plugin::encodeState(*now) != plugin::encodeState(*blank);
}

void MainWindow::newProject() {
    // Anything a new project would not have (a setting, a pattern, the Song, an instrument, a sample, the recorder's
    // take, a tune in the YM Player): confirm before losing it.
    const Host::Recorder rec = host_.recorder();
    const bool used = projectEdited() || rec.takeFrames > 0 || rec.state != Host::Recorder::State::Idle ||
                      host_.ymPlayer().loaded;
    if (!used) {
        doNew();
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"New project?"}, {"Unsaved work will be lost."}};  // like Quit
    spec.confirmButtons();  // the safest choice
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) doNew();
    });
}

void MainWindow::doNew() {
    // Like File > Load > Project with the defaults; the recorder's take, the YM Player's tune, the undo history and the
    // files that Save rewrites go too. The preferences (Patches library, Digidrum banks, MIDI map, window size...) stay.
    // The sequencer stops and Rec is disarmed (sixth DAW test, item 51); in Host sync the host plays it.
    panic();
    if (seqClock() != ymengine::SeqClock::Host) host_.seqCommand(Host::SeqCommand::Stop);
    host_.session().record = false;
    if (host_.recorder().state != Host::Recorder::State::Idle) host_.disarmRecorder();
    host_.clearRecording();
    if (host_.ymPlayer().loaded) host_.ymClose();
    host_.loadProject(plugin::defaultValues(), *onHeap([&] { return host_.newExtras(); }));
    EditorSession& s = host_.session();
    s.undo.clear();
    s.files = {};
    projectTitle_.clear();
    layoutProjectIcons();
    for (int i = 0; i < plugin::kParamCount; ++i) values_[size_t(i)] = host_.param(i);
    pullExtras();
    projectReplaced();
}

// ----------------------------------------------------------------------------------------- open projects
// Several projects in the standalone application: stashing, switching, the tabs at the bottom.

// Several projects open in the standalone application (Indus, 10/11/2026 05:24). A project waiting in its tab
// keeps its parameters, its non-automatable state, its undo history and the files Save rewrites; the recorder's take,
// the YM Player's tune and the preferences belong to the application.
std::string MainWindow::projectName(int i) const {
    // The title of its header, else the project file last loaded or saved, otherwise "Project n".
    const bool shown = i == projectIndex_ || projects_.empty();
    const std::string& titled = shown ? extras_.tags.title : projects_[size_t(i)].extras.tags.title;
    if (!titled.empty()) return titled;
    const std::string& path = shown ? projectTitle_ : projects_[size_t(i)].title;
    if (!path.empty()) {
        // A title (a demo song's, an imported tune's) as it is; a file's name without its extension.
        if (path.find_first_of("/\\") == std::string::npos) return path;
        std::string name = path.substr(path.find_last_of("/\\") + 1);
        if (const size_t dot = name.find_last_of('.'); dot != std::string::npos && dot > 0) name.resize(dot);
        return name;
    }
    const int number = projects_.empty() ? 1 : projects_[size_t(i)].number;
    return langs_.translate("Project") + " " + std::to_string(number);
}

void MainWindow::stashProject() {
    if (projects_.empty()) projects_.resize(1);
    OpenProject& p = projects_[size_t(projectIndex_)];
    for (int i = 0; i < plugin::kParamCount; ++i) p.values[size_t(i)] = host_.param(i);
    p.extras = std::move(*onHeap([&] { return host_.extras(); }));
    EditorSession& s = host_.session();
    p.undo = std::move(s.undo);
    s.undo.clear();
    p.patchLoads = std::move(s.patchLoads);  // R16
    s.patchLoads = {};
    p.files = s.files;
    p.title = projectTitle_;
}

void MainWindow::showProject(int i) {
    // As File > New: the sequencer stops, the notes are released, Rec is disarmed.
    panic();
    if (seqClock() != ymengine::SeqClock::Host) host_.seqCommand(Host::SeqCommand::Stop);
    host_.session().record = false;
    if (host_.recorder().state != Host::Recorder::State::Idle) host_.disarmRecorder();
    OpenProject& p = projects_[size_t(i)];
    projectIndex_ = i;
    host_.loadProject(p.values, p.extras);
    EditorSession& s = host_.session();
    s.undo = std::move(p.undo);
    p.undo.clear();
    s.files = p.files;
    projectTitle_ = p.title;
    p.extras = std::move(*std::make_unique<plugin::NonParamState>());  // the host holds it while shown (heap)
    for (int k = 0; k < plugin::kParamCount; ++k) values_[size_t(k)] = host_.param(k);
    pullExtras();
    layoutProjectIcons();
    projectReplaced();  // New tab, a tab clicked, Close tab
    // Its patches last loaded come back with it (projectReplaced forgot those of the project replaced, R16).
    s.patchLoads = std::move(p.patchLoads);
    p.patchLoads = {};
}

// (review item 3): a window with OK and Cancel kept the snapshot of the project shown when it opened; its
// Cancel would have put that project's parts into the one that replaced it. Every place that replaces the shown
// project calls this: the windows close without their Cancel (the close box keeps the changes, here those of a
// project gone or stashed in its tab), their snapshots forgotten.
void MainWindow::projectReplaced() {
    ++projectGen_;
    OkCancel::forgetAll(*this);
    curSnap_.reset();  // the focused track's step of the old project (review 22/11/2026, R15)
    // The patch last loaded into each track: Compare would put the old project's sound into this one (review
    // 22/11/2026, R16).
    host_.session().patchLoads = {};
    midiWin_.projectReplaced();
    // Its own Undo would write the old project's samples into this one (non-regression 23/11/2026, N3).
    sampleEd_.projectReplaced();
    dropRelearn();  // a row of a map that may be another one now
    seq_.projectReplaced();  // Euclid, Polymetry and the sequencer's windows with OK and Cancel
    // Settings' Cancel would write the old project's settings into this one (bug review 26/11/2026, 48).
    settings_.projectReplaced();
    applyControllerSetup(host_.extras().controllers);  // its controllers' ports and roles
}

void MainWindow::newTab() {
    if (!host_.standalone() || projectCount() >= kMaxProjects) return;
    stashProject();
    // Made in place in the list: an OpenProject holds a NonParamState (over 200 KB), too much for the stack of the
    // main thread on Windows with the frames above.
    OpenProject& fresh = projects_.emplace_back();
    fresh.values = plugin::defaultValues();
    fresh.extras = std::move(*onHeap([&] { return host_.newExtras(); }));
    fresh.number = ++projectNumbers_;
    showProject(int(projects_.size()) - 1);
}

void MainWindow::switchProject(int i) {
    if (i == projectIndex_ || i < 0 || i >= projectCount()) return;
    stashProject();
    showProject(i);
}

void MainWindow::closeTab(bool confirm) {
    if (projectCount() <= 1) return;
    auto close = [this] {
        if (projectCount() <= 1) return;
        const int gone = projectIndex_;
        projects_.erase(projects_.begin() + gone);
        projectIndex_ = -1;  // nothing to stash: the shown project is gone
        const int next = std::min(gone, int(projects_.size()) - 1);
        showProject(next);
        if (projects_.size() == 1) {  // one project left: no tabs
            projects_.clear();
            projectIndex_ = 0;
            layoutProjectIcons();
        }
    };
    // As File > New: a project that differs from a new one is closed after a confirmation.
    if (!confirm && !projectEdited()) {
        close();
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Close this project?"}, {"Unsaved work will be lost."}};
    spec.confirmButtons();
    gemui::Alert::open(desk_, std::move(spec), [close](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) close();
    });
}

// The header of the shown project (Indus, 20/11/2026 03:37): its title, author(s), year, group, comment,
// ripper and converter, written at the head of its file; also the headers of the SNDH, SC68 and YM6 exports. OK keeps
// them, Cancel nothing.
void MainWindow::projectInfoBox() {
    const plugin::TuneTags g = host_.extras().tags;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    spec.lines = {{"Project info"},
                  {g.writer.empty() ? std::string("Written at the head of the project file.")
                                    : "Written at the head of the project file (read from STYM2149 " + g.writer + ").",
                   12}};
    spec.fields = {{"Title", g.title, 32, 64},       {"Author(s)", g.composer, 32, 64}, {"Year", g.year, 32, 16},
                   {"Group", g.group, 32, 64},       {"Comment", g.comment, 32, 255},  {"Ripper", g.ripper, 32, 64},
                   {"Converter", g.converter, 32, 64}};
    spec.buttons = {"Cancel", "OK"};
    spec.defaultButton = 0;  // Cancel (Indus, 23/12/2026 17:29)
    spec.escapeButton = 0;
    spec.maxWidth = 760;
    gemui::Alert::open(desk_, std::move(spec), [this](const gemui::Alert::Result& r) {
        if (r.button != 1 || r.fields.size() < 7) return;
        const std::vector<std::string> f = r.fields;
        host_.editExtras([&f](plugin::NonParamState& s) {
            plugin::TuneTags& t = s.tags;
            t.title = f[0];
            t.composer = f[1];
            t.year = f[2];
            t.group = f[3];
            t.comment = f[4];
            t.ripper = f[5];
            t.converter = f[6];
        });
        pullExtras();
        layoutProjectIcons();  // its name, the title
    });
}

void MainWindow::layoutProjectIcons() {
    // One icon per project when there are two or more (Indus, 20/11/2026 03:21), as the GEM desktop shows its
    // files: in the free cells of the two columns at the left of the main window, row after row below the floppy
    // disks, then in the other free cells; the shown project selected (reverse video). The title says its name too.
    const int n = projects_.size() > 1 ? int(projects_.size()) : 0;
    const gemui::Rect area = deskArea();
    const int top = gemui::MenuBar::height();
    constexpr int kCellW = gemui::DeskIcon::kCellW, kCellH = gemui::DeskIcon::kCellH;
    const int rows = std::max(1, (deskH_ - top - gemui::DeskIcon::kH) / kCellH + 1);
    const int cols = std::max(1, (deskW_ - gemui::DeskIcon::kW) / kCellW + 1);
    std::vector<gemui::Point> cells;
    for (const bool left : {true, false})
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c)
                if ((c < 2) == left) cells.push_back({c * kCellW, top + r * kCellH});
    size_t next = 0;
    for (int i = 0; i < kMaxProjects; ++i) {
        gemui::DeskIcon& ic = projectIcons_[size_t(i)];
        // Not in the Player view, which plays its playlist and never shows a project (Indus, 22/11/2026).
        const bool shown = i < n && !compactDesk_ && !player();
        if (!shown) {
            ic.setVisible(false);
            continue;
        }
        // A project's name, cut to the 12 characters of a GEM file name.
        std::string name = projectName(i);
        if (name.size() > 12) name.resize(12);
        ic.setName(name, true);
        ic.setSelected(i == projectIndex_);
        ic.setLimits(area);
        ic.setGrid({0, top});
        // Kept where it is when it was shown already and its cell is still free; otherwise the next free cell.
        const gemui::Point at{ic.bounds().x, ic.bounds().y};
        if (!(ic.visible() && ic.bounds().w > 0 && area.intersect(ic.bounds()) == ic.bounds() && deskCellFree(at, &ic))) {
            ic.setVisible(false);
            while (next < cells.size() && !deskCellFree(cells[next], &ic)) ++next;
            const gemui::Point to = next < cells.size() ? cells[next] : gemui::Point{0, top};
            ic.setBounds({to.x, to.y, gemui::DeskIcon::kW, gemui::DeskIcon::kH});
        }
        ic.setVisible(true);
    }
    layoutShortcuts();
    syncTitle();
    repaint();
}

bool MainWindow::shortcutsWanted() const { return player() && !compactDesk_ && !host_.synthApp(); }

void MainWindow::layoutShortcuts() { shortcuts_.layout(shortcutsWanted(), deskArea()); }

bool MainWindow::onFreeDesk(gemui::Point at) const {
    if (!deskArea().contains(at)) return false;
    if (const gemui::Widget* t = desk_.widgetAt(at); t && !shortcuts_.owns(t)) return false;
    if (frame_.visible() && frame_.bounds().contains(at)) return false;
    for (const gemui::Widget* w : children())
        if (auto* f = dynamic_cast<const gemui::FloatWindow*>(w); f && f->visible() && f->bounds().contains(at))
            return false;
    return true;
}

int MainWindow::deskIconAt(gemui::Point pointer) const {
    for (size_t k = 0; k < deskIcons_.size(); ++k)
        if (deskIcons_[k].showing() && deskIcons_[k].hit(pointer)) return int(k);
    return -1;
}

void MainWindow::markDropPlace(int k) {
    for (size_t j = 0; j < deskIcons_.size(); ++j) deskIcons_[j].setSelected(int(j) == k);
}

bool MainWindow::dropProject(int i, gemui::Point pointer) {
    const int k = deskIconAt(pointer);
    if (k < 0 || i < 0 || i >= projectCount()) return false;
    switchProject(i);  // the project dropped becomes the shown one, the one saved or closed
    if (k < 2) saveFile(plugin::FileKind::Project, false);  // Save, or Save as when it has no file yet
    else closeTab(true);  // the trash: closed after a confirmation, unchanged or not
    return true;
}

// No other desktop icon (the floppy disks, the trash, a project's, a shortcut's unless `shortcuts` is false) has its
// top-left corner at `at`, nor does the main window's box hold that cell (unless `window` is false).
bool MainWindow::deskCellFree(gemui::Point at, const gemui::DeskIcon* self, bool shortcuts, bool window) const {
    const gemui::Rect cell{at.x, at.y, gemui::DeskIcon::kW, gemui::DeskIcon::kH};
    if (shortcuts && shortcuts_.holds(at, self)) return false;  // a tune's or a playlist's
    for (const gemui::DeskIcon& d : deskIcons_)
        if (d.bounds().x == at.x && d.bounds().y == at.y) return false;
    for (const gemui::DeskIcon& d : projectIcons_)
        if (&d != self && d.visible() && d.bounds().x == at.x && d.bounds().y == at.y) return false;
    return !window || !frame_.visible() || frame_.bounds().intersect(cell).empty();
}

// ----------------------------------------------------------------------------------------- demo songs
// File > Demo songs; then (below) window cycling, Quit, the Information box and its demo, the prompts of
// Settings, the octave of the keys and rectOf() (control boxes for tests and the capture tool).

void MainWindow::demoSong(plugin::DemoSong which) {
    const bool tab = host_.standalone() && projectCount() < kMaxProjects;
    if (tab || !projectEdited()) {
        loadDemoSong(which);
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Load the demo song?"}, {"Unsaved work will be lost."}};  // like New
    spec.confirmButtons();  // the safest choice
    gemui::Alert::open(desk_, std::move(spec), [this, which](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) loadDemoSong(which);
    });
}

void MainWindow::loadDemoSong(plugin::DemoSong which) {
    // A project with work in it keeps its tab (standalone); then as File > Load > Project: the notes released, the
    // sequencer stopped, Rec disarmed, the undo history and the files that Save rewrites gone with the old project.
    const std::unique_ptr<plugin::DemoProject> song = plugin::demoSong(which);  // on the heap
    const plugin::DemoProject& d = *song;
    // Its file unreadable: said, and the project left as it is (it was an empty one under the demo's title).
    if (!d.ok) {
        showMessage("The file could not be read.", gemui::AlertIcon::Stop);
        return;
    }
    if (host_.standalone() && projectCount() < kMaxProjects && projectEdited()) newTab();
    panic();
    if (seqClock() != ymengine::SeqClock::Host) host_.seqCommand(Host::SeqCommand::Stop);
    host_.session().record = false;
    if (host_.recorder().state != Host::Recorder::State::Idle) host_.disarmRecorder();
    host_.loadProject(d.values, d.extras);
    EditorSession& s = host_.session();
    s.undo.clear();
    s.files = {};
    projectTitle_ = d.title;  // the tab's name; Save asks where
    layoutProjectIcons();
    for (int i = 0; i < plugin::kParamCount; ++i) values_[size_t(i)] = host_.param(i);
    pullExtras();
    projectReplaced();
}

// ------------------------------------------------- window cycling, Quit, Information box, prompts, octave, rectOf

// The main window takes its turn with the floating windows; with a single window open, the key goes to the host.
bool MainWindow::cycleWindows(bool back) {
    desk_.closePopups();
    std::vector<gemui::Widget*> open;  // back to front
    for (gemui::Widget* c : children())
        if (c->visible() && (c == &frame_ || dynamic_cast<gemui::FloatWindow*>(c))) open.push_back(c);
    if (open.size() < 2) return false;
    if (back)
        for (size_t i = 0; i + 1 < open.size(); ++i) open[i]->toFront();
    else
        open.front()->toFront();
    return true;
}

void MainWindow::requestQuit() {
    if (host_.standalone() && !quitAsked_) confirmQuit();
}

// File > Quit and the application's close box: a confirmation box, then the notes stopped and the host asked to quit.
void MainWindow::confirmQuit() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{host_.synthApp() ? "Quit STYM2149 Synth?" : "Quit STYM2149?"}, {"Unsaved work will be lost."}};
    spec.confirmButtons();  // the safest choice
    quitAsked_ = true;
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string&) {
        quitAsked_ = false;
        if (button != gemui::Alert::kConfirmOk) return;
        panic();
        host_.quit();
    });
}

namespace {

// The scroller of the Information box's demo.
// Indus's text (29/10/2026 04:03; SECTOR ONE and EQUINOX on 29/10/2026 10:54; the features of the plugin
// brought up to date on 01/11/2026, then on 05/11/2026 with the comma, colon, hyphen and square brackets the
// font gained), as Indus sent it last on 06/11/2026 12:40 (the greetings
// in a new order), blanks included (notes/demo-scroll.txt in the project's files).
// Brought up to date 11/11/2026 (Indus 16:18-17:48): Multi-PSG, the STE Microwire, effects, the Tracker, chords of 8
// notes, several songs and projects, target formats, the SNDH archive and STYMREPL (notes/demo-scroll-v2/ v3); version 4
// checked by Indus on 12/11/2026 (notes/demo-scroll-v3/STYM2149-demo-v4.txt): Tracker, Multi-PSG, Microwire, Replay BIN; version 5
// put in by Indus on 13/11/2026 14:46 (notes/demo-scroll-v5/STYM2149-demo-v5.txt): SC68, the Tracker's input;
// version 6, Indus's go of 15/11/2026 20:13 (notes/demo-scroll-v6/STYM2149-demo-v6.txt): the one installer
// with Synth and Player, the Sequencer window, the demo songs, the Color look and F11, the tempo found by the import.
// Version 7, Indus's go of 17/11/2026 08:27 (notes/demo-scroll-v7/STYM2149-demo-v7.txt): the effects and
// the mastering, the Arpeggiator and Euclid, automation, polymetry, the Session view, the four demo songs, what
// STYMREPL plays now, the Replay BIN loaded back, Multi-PSG by MIDI, the Player's additions.
// Version 8, Indus's go of 18/11/2026 17:20 (notes/demo-scroll-v8/STYM2149-demo-v8.txt): count-in, freeze,
// MIDI learn's feedback, shortcuts, OK and Cancel, autosaves, PT3 and VGM, STYMREPL's arpeggios.
// Version 9, Indus's go of 20/11/2026 21:27 (notes/demo-scroll-v9/STYM2149-demo-v9-court.txt): shortened by
// half, the credits and greetings kept as they were.
// Version 10, Indus's OK of 24/11/2026 18:35 (notes/demo-scroll-v10/STYM2149-demo-v10.txt): the five demo
// songs, the SAMPLE EDITOR and the Mixer.
// Version 11, Indus's OK of 03/12/2026 01:43 (notes/demo-scroll-v11/STYM2149-demo-v11.txt): shortened by a
// third, the six demo songs, the sequencer's clips.
// Indus, 05/12/2026 15:44: Quartet among the formats loaded.
// Indus's agreement of 23/12/2026 04:56: the Session's named clips and the controllers ready to play.
constexpr std::string_view kDemoText =
    "YO! INDUS [A.K.A. MEGADETH] OF PRISM PROUDLY PRESENTS...                    STYM2149 !!!                    TH"
    "E YM2149 SOUNDCHIP REBORN AS A PLUGIN FOR WINDOWS, MACOSX AND LINUX: VST2, VST3, AU, CLAP, LV2 AND STANDALONE,"
    " WITH SYNTH AND PLAYER IN ONE INSTALLER...                    AUTHENTIC 3 CHANNELS, MULTI-PSG UP TO 16 YMS OR "
    "64 CHANNELS: BUZZER, SYNC BUZZER, SID, FM, CHIPDRUMS, DIGIDRUMS AND STE DMA, CYCLE EXACT LIKE A REAL PAL ST OR"
    " STE.                    TRACK EFFECTS, MASTERING, A SAMPLE EDITOR AND A MIXER WITH NEEDLE VU METERS.         "
    "           PIANO ROLL, TRACKER, ARPEGGIATOR AND EUCLIDEAN RHYTHMS, A SEQUENCER WITH CLIPS, AUTOMATION AND POLY"
    "METRY, AND A SESSION VIEW WITH NAMED CLIPS.                    47 CONTROLLERS READY TO PLAY: LAUNCHPAD, PUSH, "
    "APC, FIRE, EXQUIS, MASCHINE, LAUNCHKEY, LAUNCH CONTROL XL, NANOKONTROL... OR MACKIE CONTROL, MIDI LEARN, MPE, "
    "OR ANY CONTROLLER IN A JSON OR LUA FILE.                    GEM DESKTOP IN SIX LANGUAGES, IN THE BLACK AND WHI"
    "TE OF THE ST OR THE GREY OF THE FALCON.                    LOADS AND SAVES MAXYMISER, TTRAK, YM-TRACKER, ARKOS"
    " TRACKER, MIDI, YM, SNDH AND SC68, AND LOADS PT3, VGM, XM, MOD, S3M, OKT AND QUARTET!                    SIX D"
    "EMO SONGS INSIDE, FROM PURE YM ON THE ST TO AN ST AND AN STE IN MULTI-PSG.                    AND YOUR SONG PL"
    "AYS ON A REAL ST OR STE WITH STYMREPL, THE FREE 68000 REPLAY ROUTINE, EVEN ON SEVERAL STS KEPT IN STEP BY MIDI"
    "!                    ON THE ST THE SAMPLES PLAY THROUGH THE VOLUME TABLES OF WIZZCAT [DELTA FORCE], TERENCE [P"
    "RISM], DNT CREW AND HEXTRACKER, ON THE STE THROUGH THE DMA.                    EXPORT TO WAV, FLAC AND MP3, AN"
    "D THE PLAYER WITH PLAYLISTS, CROSS-FADES AND A-B LOOPS!                    CODED BY PASCAL 'INDUS' NOWAK WITH "
    "THE HELP OF CLAUDE.                    RESPECT TO LEONARD OF OXYGENE, GWEM, SLIPPYEX AND THE EMUTOS TEAM.     "
    "               GREETINGS TO ALL ATARI ST MUSICIANS AND SCENERS AROUND THE WORLD AND ESPECIALLY MY FRIENDS FROM"
    " OVERLANDERS, NOEXTRA, THE REPLICANTS, HEMOROIDS, SECTOR ONE, UNLIMITED MATRICKS [ULM], MJJ PROD, YES CREW, MP"
    "S, DUNE, ELITE ...                    AND ALL MY RETIRED SCENERS FRIENDS FROM PRISM, THE PENDRAGONS, MYSTERY A"
    "ND DESTINY [MAD], X-FACTOR, OVERLANDERS, LEGACY, ST CONNEXION, EQUINOX, THE FIREHAWKS, THE BLACK CATS, THE BUS"
    "HWAKERS, PARADIZE, DNT CREW AND EVERYBODY I FORGOT ...                    KEEP THE ATARI ST AND THE 8 MHZ SPIR"
    "IT ALIVE!!!                                        ";

// The demo of STYM2149 Synth's Information box: Indus's go of 15/11/2026 on Claude's text
// (notes/demo-scroll-synth/STYM2149-Synth-demo-v1.txt in the project's files): the instrument only, no sequencer,
// Tracker, Player or import, the same credits, greetings and end as STYM2149's. Version 2, Indus's go of 15/11/2026
// 20:13 (notes/demo-scroll-v6/STYM2149-Synth-demo-v2.txt): the GEM desktop's sentence.
// Version 3, Indus's go of 17/11/2026 08:27 (notes/demo-scroll-v7/STYM2149-Synth-demo-v3.txt): the
// Patches window, the Modulation tables, the Arpeggiator, the effects and the mastering, the emulators.
// Version 4, Indus's go of 18/11/2026 17:20 (notes/demo-scroll-v8/STYM2149-Synth-demo-v4.txt): MIDI learn's
// feedback, shortcuts, OK and Cancel, autosaves.
// Version 5, Indus's go of 20/11/2026 21:27 (notes/demo-scroll-v9/STYM2149-Synth-demo-v5-court.txt):
// shortened, the credits and greetings kept as they were.
// Version 6, Indus's OK of 24/11/2026 18:35 (notes/demo-scroll-v10/STYM2149-Synth-demo-v6.txt): the
// SAMPLE EDITOR.
constexpr std::string_view kSynthDemoText =
    "YO! INDUS [A.K.A. MEGADETH] OF PRISM PROUDLY PRESENTS...                    STYM2149 SYNTH !!!                "
    "    THE YM2149 SOUNDCHIP REBORN AS AN INSTRUMENT FOR WINDOWS, MACOSX AND LINUX: VST2, VST3, AU, CLAP, LV2 AND "
    "STANDALONE...                    JUST PLUG IN YOUR MIDI KEYBOARD AND PLAY: ONE SOUND, NO SEQUENCER, NO FUSS.  "
    "                  1024 FACTORY SOUNDS, OR INIT AND RANDOM TO MAKE YOUR OWN.                    AUTHENTIC ON ON"
    "E REAL YM, OR STUDIO WITH CHORDS OF UP TO 6 NOTES.                    BUZZER, SYNC BUZZER, SID, FM, CHIPDRUMS,"
    " DIGIDRUMS AND STE DMA, ALL CYCLE EXACT LIKE A REAL PAL ST OR STE.                    FILTER, SUB-OSCILLATOR, "
    "TWO LFOS, MODULATION TABLES AND AN ARPEGGIATOR LOCKED TO YOUR TEMPO.                    TRACK EFFECTS AND A MA"
    "STERING STAGE WITH AN EQ CURVE DRAWN WITH THE MOUSE.                    A SAMPLE EDITOR FOR YOUR DIGIDRUMS AND"
    " DMA SAMPLES, WAV, FLAC OR MP3 IN AND OUT.                    MPE, AFTERTOUCH AND MIDI LEARN, OR YOUR KEYBOARD"
    "'S KNOBS MAPPED BY A JSON OR LUA FILE.                    YOUR SOUNDS OPEN IN STYM2149 TOO, AND THE SONG YOU W"
    "RITE THERE PLAYS ON A REAL ST OR STE!                    GEM DESKTOP IN SIX LANGUAGES, IN THE BLACK AND WHITE "
    "OF THE ST OR THE GREY OF THE FALCON, ZOOM FROM 50 TO 200 PERCENT AND FULL SCREEN WITH F11.                    "
    "CODED BY PASCAL 'INDUS' NOWAK WITH THE HELP OF CLAUDE.                    RESPECT TO LEONARD OF OXYGENE, GWEM,"
    " SLIPPYEX AND THE EMUTOS TEAM.                    GREETINGS TO ALL ATARI ST MUSICIANS AND SCENERS AROUND THE W"
    "ORLD AND ESPECIALLY MY FRIENDS FROM OVERLANDERS, NOEXTRA, THE REPLICANTS, HEMOROIDS, SECTOR ONE, UNLIMITED MAT"
    "RICKS [ULM], MJJ PROD, YES CREW, MPS, DUNE, ELITE ...                    AND ALL MY RETIRED SCENERS FRIENDS FR"
    "OM PRISM, THE PENDRAGONS, MYSTERY AND DESTINY [MAD], X-FACTOR, OVERLANDERS, LEGACY, ST CONNEXION, EQUINOX, THE"
    " FIREHAWKS, THE BLACK CATS, THE BUSHWAKERS, PARADIZE, DNT CREW AND EVERYBODY I FORGOT ...                    K"
    "EEP THE ATARI ST AND THE 8 MHZ SPIRIT ALIVE!!!                                        ";

}  // namespace

std::string_view MainWindow::demoText() noexcept { return kDemoText; }
std::string_view MainWindow::synthDemoText() noexcept { return kSynthDemoText; }

// Fuji menu > Information: credits, version and licences, with the demo (picture and music) when it is on.
void MainWindow::showInfo() {
    gemui::Alert::Spec spec;
    spec.buttons = {"Close"};  // Indus, 20/11/2026 05:07: Close, not OK
    spec.title = "Information";  // a title bar with a close box (Indus, 20/11/2026 16:06)
    spec.lines = {{host_.synthApp() ? "STYM2149 Synth" : "STYM2149"},
                  {""},
                  {"Programming: Pascal 'Indus' Nowak (with Claude's help)"},  // the author's credit line
                  {"YM2149F emulator - GEM edition"},
                  {"Version: " + host_.version()},
                  {"Copyright (c) 2026 Indus / PRISM"},
                  {""},
                  // Notes in the 8×8 font: lines of 55 characters at most, the width of the alert.
                  {"Free software under the GNU Affero General Public", 12, colors::kHint},
                  {"License v3: you may share and modify it under its", 12, colors::kHint},
                  {"terms (see LICENSE).", 12, colors::kHint},
                  {""},
                  // Credits required by THIRD_PARTY.md.
                  {"Emulation after AtariAudio by Leonard/Oxygene", 12, colors::kHint},
                  {"(Arnaud Carr\u00e9) and ym2149-rs by slippyex (MIT).", 12, colors::kHint},
                  {"SNDH played by AtariAudio's machine and the Musashi", 12, colors::kHint},
                  {"68000 emulator by Karl Stenerud (MIT); ICE unpacking", 12, colors::kHint},
                  {"after Hans Wessels (public domain).", 12, colors::kHint},
                  {"SC68 replays from sc68 by Benjamin Gerard (GPL).", 12, colors::kHint},  // sc68's replays
                  {"Tempo guess with qm-dsp (Centre for Digital Music,", 12, colors::kHint},  // tempo vote
                  {"Queen Mary University of London) and MiniBPM", 12, colors::kHint},
                  {"(Particular Programs), GPL.", 12, colors::kHint},
                  {"Controller scripts run by Lua (PUC-Rio, MIT).", 12, colors::kHint},
                  {"LHA decompression after pylzh by Hirofumi Ukawa", 12, colors::kHint},
                  {"(Apache-2.0). Fonts and icons from EmuTOS (GPL).", 12, colors::kHint},
                  // the Player's MP3 export
                  {"MP3 encoding by LAME (LGPL), www.mp3dev.org.", 12, colors::kHint},
                  {"Built with JUCE (AGPLv3). Licences: see the", 12, colors::kHint},
                  {"licenses folder and THIRD_PARTY.md.", 12, colors::kHint}};
    // Above the text, the demo after ST BLIX (Indus, 29/10/2026 04:20): a strip of the ST's low resolution,
    // each pixel doubled, 50 VBLs a second from the opening, the draws seeded by the time; Options > Information
    // demo Off shows the application icon instead, each pixel doubled. OK is the default button, Enter closes
    // the box, so it gets the bold border of GEM's default button (the prototype's #infoOk had none).
    if (infoDemoShown()) {
        auto demo = std::make_shared<InfoDemo>(uint32_t(std::llround(nowMs_)),
                                                 // Synth's text
                                                 host_.synthApp() ? kSynthDemoText : kDemoText);
        demo_ = demo;
        demo->setMono(!gemui::falconLook() && !gemui::prototypeLook());
        spec.picture = demo->pixels();
        spec.pictureW = InfoDemo::kW;
        spec.pictureH = InfoDemo::kH;
        // The demo songs in turn while nothing else plays.
        // Their order drawn at each opening; Mute at the bottom right.
        music_ = InfoMusic::attach(
            spec, host_, true, std::random_device{}(),
            [demo, start = desk_.now()](double now) {
                // Mono follows the look chosen while the box is open: no colour left from the Color look.
                const bool mono = !gemui::falconLook() && !gemui::prototypeLook(), look = mono != demo->mono();
                if (look) demo->setMono(mono);
                return demo->follow(now - start) || look;  // new frame when the demo's time moved
            },
            [this] { return playedSeq_.playing; });  // the status this window read (74)
    } else {
        const icons::AppIcon& icon = host_.synthApp() ? icons::synthApp() : icons::app();  // Synth's own icon
        spec.picture = icon.px;
        spec.pictureW = icon.w;
        spec.pictureH = icon.h;
    }
    spec.pictureScale = 2;
    spec.maxWidth = 0;
    gemui::Alert::open(desk_, std::move(spec), [music = std::weak_ptr<InfoMusic>(music_)](int, const std::string&) {
        if (const auto m = music.lock()) m->stop();  // the YM Player given back
    });
}

void MainWindow::customClock() {
    if (mode3()) return;  // 16 to 64 ch only
    gemui::Alert::Spec spec;
    // In MHz, ##.#### (fifth DAW test): 100 Hz steps, the parameter stays in Hz.
    const std::string range = "(" + clockMHz(plugin::kCustomClockMinHz) + " to " +
                              clockMHz(plugin::kCustomClockMaxHz) + "):";
    spec.lines = {{"Custom chip clock in MHz"}, {range}};
    spec.promptButtons();
    spec.inputText = clockMHz(plugin::customClockHz(values_));
    spec.inputChars = 10;
    spec.inputMax = 7;
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        // Nothing typed: nothing changes. Out of range: clamped.
        const auto typed = parseMHz(text);
        if (!typed) return;
        const long long hz = std::clamp<long long>(*typed, plugin::kCustomClockMinHz, plugin::kCustomClockMaxHz);
        set(Global::ChipClockHz, float(hz));
        set(Global::ChipClock, 0);
    });
}

void MainWindow::customVbl() {
    // Any replay tick from 1 to 1000 Hz (Indus, 04/11/2026 03:19; 1000 Hz): the rate first, then the Custom choice.
    gemui::Alert::Spec spec;
    spec.lines = {{"Custom VBL rate in Hz"},
                  {"(" + std::to_string(plugin::kVblMinHz) + " to " + std::to_string(plugin::kVblMaxHz) + "):"}};
    spec.promptButtons();
    spec.inputText = plugin::vblHzText(pv(Global::VblHz));
    spec.inputChars = 10;
    spec.inputMax = 7;
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        // To the hundredth, a point or a comma before it. Nothing typed (no digit), or anything but digits and
        // one separator: nothing changes. Out of range: clamped.
        std::string whole, part;
        bool point = false;
        for (const char c : text)
            if (c >= '0' && c <= '9') (point ? part : whole) += c;
            else if ((c == '.' || c == ',') && !point) point = true;
            else if (c != ' ') return;
        if (whole.empty() && part.empty()) return;
        double hz = whole.empty() ? 0 : whole.size() > 6 ? plugin::kVblMaxHz : double(std::stoll(whole));
        // The decimals from their digits, not std::stod, which reads the point of the C locale only (a
        // host in a locale with a decimal comma read "0.5" as 0).
        double scale = 0.1;
        for (const char d : part.substr(0, 6)) {
            hz += (d - '0') * scale;
            scale /= 10;
        }
        hz = std::round(std::clamp<double>(hz, plugin::kVblMinHz, plugin::kVblMaxHz) * 100) / 100;
        set(Global::VblHz, float(hz));
        set(Global::VblRate, float(plugin::kVblCustom));
    });
}

void MainWindow::customFrames() {
    // Frames played: n of m typed as "13/16", a third number where the count of the frames starts.
    gemui::Alert::Spec spec;
    spec.lines = {{"Frames played of every group of VBL frames"},
                  {"(13/16: 13 of every 16; 1/2 to 63/64; 0: all frames):"}};
    spec.promptButtons();
    const std::string now = framesText(extras().global);
    spec.inputText = now == "0" ? std::string() : now;
    spec.inputChars = 10;
    spec.inputMax = 8;
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        ymengine::GlobalParams g = extras().global;
        if (!framesFromText(text, g)) return;  // nothing typed, or not n of m: nothing changes
        host_.editExtras([g](plugin::NonParamState& s) {
            s.global.framesPlayed = g.framesPlayed;
            s.global.framesOf = g.framesOf;
            s.global.framesPhase = g.framesPhase;
        });
        pullExtras();
        refresh();
    });
}

void MainWindow::customMidiLines() {
    gemui::Alert::Spec spec;
    spec.lines = {{"Lines the MIDI monitor keeps"},
                  {"(" + std::to_string(MidiLog::kKeptMin) + " to " + std::to_string(MidiLog::kKeptMax) + "):"}};
    spec.promptButtons();
    spec.inputText = std::to_string(midiLines());
    spec.inputChars = 10;
    spec.inputMax = 7;
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        // Nothing typed (no digit): nothing changes. Out of range: clamped. The spaces of "100 000" are left out.
        std::string digits;
        for (const char c : text)
            if (c >= '0' && c <= '9') digits += c;
            else if (c != ' ') return;
        if (digits.empty()) return;
        const long long n = digits.size() > 9 ? MidiLog::kKeptMax : std::stoll(digits);
        host_.setPreference("midiLines",
                            std::to_string(std::clamp<long long>(n, MidiLog::kKeptMin, MidiLog::kKeptMax)));
        refresh();  // the monitor keeps as many, the Settings window shows it
    });
}

// Right click on the MIDI monitor: Copy (the lines selected), Select all, Export as text... (every line,
// after the time it came) and Clear....
void MainWindow::midiLogMenu(gemui::Point at) {
    std::vector<gemui::MenuItem> items(5);
    items[0].label = "Copy";
    items[0].key = "^C";
    items[0].disabled = !midiLog_.hasSelection();
    items[0].pick = [this] { host_.copyText(midiLog_.text(false, false)); };
    items[1].label = "Select all";
    items[1].key = "^A";
    items[1].disabled = midiLog_.empty();
    items[1].pick = [this] { midiLog_.selectAll(); };
    items[2].label = "Export as text...";
    items[2].disabled = midiLog_.empty();
    items[2].pick = [this] {
        Host::FileDialog d;
        d.title = "Export the MIDI monitor";
        d.patterns = "*.txt";
        d.name = "MIDI monitor.txt";
        host_.chooseFileToSave(d, [this](const std::string& path) {
            std::string file = path;
            std::string ext = file.size() >= 4 ? file.substr(file.size() - 4) : std::string();
            for (char& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (ext != ".txt") file += ".txt";  // ".TXT" kept as it is (review of 19/11/2026)
            if (!host_.writeFile(file, midiLog_.text(true, true))) {
                gemui::Alert::Spec spec;
                spec.icon = gemui::AlertIcon::Stop;
                spec.lines = {{"The text could not be written."}};
                gemui::Alert::open(desk_, std::move(spec), [](int, const std::string&) {});
            }
        });
    };
    items[3].separator = true;
    items[4].label = "Clear...";
    items[4].disabled = midiLog_.empty();
    items[4].pick = [this] { clearMidiLog(); };
    gemui::MenuList::open(desk_, std::move(items), -1, gemui::Box{double(at.x), double(at.y), 0, 0}, false);
}

void MainWindow::clearMidiLog() {
    if (midiLog_.empty()) return;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Clear the MIDI monitor?"}, {"The lines it keeps will be lost."}};
    spec.confirmButtons("Clear");  // Cancel, the safest choice, by default
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string&) {
        if (button != gemui::Alert::kConfirmOk) return;
        midiLog_.clear();
        midiClear_.setEnabled(false);
    });
}

void MainWindow::setBaseOctave(int oct, bool retune) {
    // buildKbd, buildTkl, retuneHeld.
    // The Computer Keyboard reaches octaves 0 to 9; the piano shows four octaves from at most octave 6 (C6 to B9).
    baseOct_ = std::clamp(oct, 0, 9);
    kbd_.setBaseOctave(std::min(baseOct_, 6));
    if (retune) kbdWin_.retune();
    refresh();
}

// The piano follows the notes of a MIDI keyboard (Indus, 27/10/2026 21:06): a note left or right of its four
// octaves moves them, as little as shows it; the Computer Keyboard's octave, the same, follows without retuning its
// held keys.
void MainWindow::followOctave(int note) {
    const int shown = kbd_.baseOctave(), oct = note / 12 - 1;
    if (oct < shown) setBaseOctave(oct, false);
    else if (oct > shown + 3) setBaseOctave(oct - 3, false);
}

void MainWindow::lightKey(int note, bool on) { kbd_.setHeld(note, on); }

// Box of a control or of a zone by name, for the interface tests, the visual comparison with the prototype's captures
// and the capture tool: mostly the prototype's element ids, plus names of zones that STYM2149 changed. The main
// window's names first, then each floating window's rectOf, then any control with that id (findById).
std::optional<Rect> MainWindow::rectOf(std::string_view id) const {
    if (id.substr(0, 11) == "projectIcon") {  // the icons of the open projects, from 0
        const int i = std::atoi(std::string(id.substr(11)).c_str());
        if (i >= 0 && i < kMaxProjects && projectIcons_[size_t(i)].visible()) return projectIcons_[size_t(i)].bounds();
        return std::nullopt;
    }
    if (id.substr(0, 12) == "deskShortcut") return shortcuts_.rectOf(id);  // the Player view's shortcuts
    struct Named {
        const char* id;
        const gemui::Widget* w;
    };
    const Named named[] = {{"srcSel", &srcSel_},   {"polySel", &polySel_}, {"vmSel", &vmSel_},
                           {"mainTitle", &title_}, {"mainFrame", &frame_}, {"srcSep1", &srcSeps_[0]},
                           {"srcSep2", &srcSeps_[1]},
                           {"vibSep", &vibSep_},
                           {"shapeSel", &shapeSel_}, {"fxSel", &fxSel_},   {"adsrMode", &adsrMode_},
                           {"modeSel", &modeSel_}, {"digiChSel", &digiChSel_},
                           {"digiEdit", &digiEdit_}, {"drumwave", &drumWave_}, {"digiHint", &digiHint_}, {"kbd", &kbd_},
                           {"pads", &pads_},       {"openMixBtn", &winBtns_[0]}, {"openArpBtn", &winBtns_[1]}, {"openOrnBtn", &winBtns_[2]},
                           {"openFxBtn", &winBtns_[3]}, {"openSeqBtn", &winBtns_[4]}, {"openTrackerBtn", &winBtns_[5]}, {"openLibBtn", &winBtns_[6]}, {"openMasterFxBtn", &fxBtn_}, {"openArrangeBtn", &arrBtn_}, {"openSongBtn", &songBtn_}, {"openSessionBtn", &sessionBtn_},
                           {"soundPrev", &soundPrev_}, {"soundNext", &soundNext_}, {"soundName", &soundName_},
                           {"soundInit", &soundInit_}, {"soundRandom", &soundRandom_},
                           {"genKitInst", &kitInstSel_},    {"genKitPlay", &kitPlay_},
                           {"genKitReset", &kitReset_},     {"genKitBank", &kitBank_},
                           {"genKitName", &kitName_}, {"genKitChoke", &kitChoke_},       {"genKitInstLabel", &labKitInst_},
                           {"compSel", &compSel_},
                           {"dmaEdit", &dmaEdit_}, {"genDmaWave", &dmaWave_}, {"dmaHint", &dmaHint_},
                           {"adsrFrame", &adsrFs_}, {"curveFrame", &curveFs_}, {"adsrHint", &adsrHint_},
                           {"envFrame", &envFs_}, {"vibFrame", &vibFs_}, {"vibOn", &vibOn_},
                           {"scope", &scope_}, {"spectrum", &spectrum_}, {"scopeSrc", &scopeSrc_}, {"scopeMerge", &scopeMerge_},
                           {"genSep", &genSep_}, {"genTuned", &buzTuned_}, {"genSyncSq", &syncSq_}, {"genRatio", &ratio_},
                           {"buzzView", &buzzView_},
                           {"genSubSep", &subSep_}, {"insFrame", &insFs_}, {"genInsOpen", &insOpen_},
                           {"genInsNum", &insNum_}, {"genInsName", &insName_},
                           {"waveGrid", &sidWave_}, {"waveSteps", &waveSteps_}, {"waveForm", &waveForm_},
                           {"wavePeriod", &wavePeriod_}, {"waveWidth", &waveWidth_},
                           {"fmGrid", &fmWave_}, {"fmSteps", &fmSteps_}, {"fmHint", &fmHint_}, {"fmScale", &fmScale_},
                           {"buzzSteps", &buzzLen_},
                           {"subOn", &subOn_}, {"subSel", &subSel_}, {"subVol", &subVol_}, {"subVolv", &subVolv_},
                           {"genN", &buzN_}, {"genD", &buzD_}, {"genFine", &buzFine_}, {"genPad", &buzPad_},
                           {"genPresets", &buzPresets_}, {"genTimerB", &buzTbOn_},
                           {"genTimerBShape", &buzTbShape_}, {"genTimerBDet", &buzTbDet_}, {"genTimerBDetv", &buzTbDetv_},
                           {"regs", &regs_},       {"kbdMapBtn", &kbdMap_}, {"octDown", &octDown_},
                           {"octUp", &octUp_},     {"allOn", &allOn_},     {"allOff", &allOff_},
                           {"tabPrev", &tabPrev_}, {"tabNext", &tabNext_}, {"leds", &leds_}};
    for (const Named& n : named)
        if (id == n.id) return n.w->showing() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    // Rows of the Sync Buzzer settings in the GENERATOR frame: "genBuzzer0" Tuning, 1 to 3 N, D and Fine, 4
    // YM Pad and Presets (its steps below, "buzz0" to "buzz7", "buzzSteps").
    if (id.size() == 10 && id.substr(0, 9) == "genBuzzer" && id[9] >= '0' && id[9] <= '4') {
        if (!buzTuned_.showing()) return std::nullopt;
        using Row = std::initializer_list<const gemui::Widget*>;
        const std::array<Row, 5> rows = {Row{&labBuzTune_, &buzTuned_}, Row{&labBuzN_, &buzN_, &buzNv_},
                                         Row{&labBuzD_, &buzD_, &buzDv_}, Row{&labBuzFine_, &buzFine_, &buzFinev_},
                                         Row{&buzPad_, &buzPresets_}};
        const Row& row = rows[size_t(id[9] - '0')];
        Rect r = (*row.begin())->bounds();
        for (const gemui::Widget* w : row) r = r.unite(w->bounds());
        return r;
    }
    // Tabs "tab0" to "tab31", the eight DMA samples of the page shown and the Digidrum pads of the GENERATOR frame
    // "genDma0" to "genDma7" (the arrows "genDmaPrev" and "genDmaNext") and "genSlot0" to "genSlot7"
    // (the arrows "genDigiPrev" and "genDigiNext"), the frame itself "genFrame" (tests).
    auto number = [&](std::string_view prefix, int n) -> int {
        if (id.size() <= prefix.size() || id.substr(0, prefix.size()) != prefix) return -1;
        int k = 0;
        for (char c : id.substr(prefix.size())) {
            if (c < '0' || c > '9') return -1;
            k = k * 10 + (c - '0');
        }
        return k < n ? k : -1;
    };
    if (const int k = number("buzz", ymengine::kBuzzSteps); k >= 0)
        return buzzStep_[size_t(k)].showing() ? std::optional<Rect>(buzzStep_[size_t(k)].bounds()) : std::nullopt;
    // The kit's settings in the GENERATOR frame: "genKitSlider0" to 5 and their fields "genKitValue0" to 5.
    for (const bool field : {false, true})
        if (const int k = number(field ? "genKitValue" : "genKitSlider", KitWindow::kMaxRows); k >= 0) {
            const gemui::Widget& w = field ? static_cast<const gemui::Widget&>(kitRows_[size_t(k)].value)
                                           : static_cast<const gemui::Widget&>(kitRows_[size_t(k)].slider);
            return w.showing() ? std::optional<Rect>(w.bounds()) : std::nullopt;
        }
    if (const int k = number("tab", plugin::kTracks); k >= 0)
        return tabs_[size_t(k)].showing() ? std::optional<Rect>(tabs_[size_t(k)].bounds()) : std::nullopt;
    if (id == "genDmaPrev" || id == "genDmaNext") {
        const Button& b = id == "genDmaPrev" ? dmaPrev_ : dmaNext_;
        return b.showing() ? std::optional<Rect>(b.bounds()) : std::nullopt;
    }
    if (id == "genDigiPrev" || id == "genDigiNext") {
        const Button& b = id == "genDigiPrev" ? digiPrev_ : digiNext_;
        return b.showing() ? std::optional<Rect>(b.bounds()) : std::nullopt;
    }
    if (const int k = number("genDma", int(dmaSlots_.size())); k >= 0)
        return dmaSlots_[size_t(k)].showing() ? std::optional<Rect>(dmaSlots_[size_t(k)].bounds()) : std::nullopt;
    if (const int k = number("genSlot", ymengine::kDigidrumPads); k >= 0)
        return slots_[size_t(k)].showing() ? std::optional<Rect>(slots_[size_t(k)].bounds()) : std::nullopt;
    if (id == "genFrame") return genFs_.bounds();
    // Computer row, across the inner width of the SYSTEM frame, the row and the gap that follows it: in the
    // place of the prototype's Clock row since Clock went to Settings, not compared with the captures.
    if (id == "computerRow") {
        const Rect f = sysFs_.bounds(), c = compSel_.bounds();
        return Rect{f.x + 3, c.y, f.w - 6, c.h + 12};
    }
    // Menu bar: the six titles, numbered in that order by the bar, then the indicators (the target format's first).
    static constexpr std::array<const char*, 6> kBar = {"mFuji",    "mFile",    "mEdit",
                                                        "mGenerators", "mWindows", "mOptions"};
    for (size_t i = 0; i < kBar.size(); ++i)
        if (id == kBar[i]) return menu_.entryRect(int(i));
    if (id == "targetTxt") return menu_.entryRect(targetIndicator_);
    if (id == "chipTxt") return menu_.entryRect(chipIndicator_);
    if (id == "miditxt") return menu_.entryRect(midiIndicator_);
    if (auto r = seq_.rectOf(id)) return r;
    if (auto r = mix_.rectOf(id)) return r;
    if (auto r = arp_.rectOf(id)) return r;
    if (auto r = orn_.rectOf(id)) return r;
    if (auto r = kit_.rectOf(id)) return r;
    if (auto r = lib_.rectOf(id)) return r;
    if (auto r = ins_.rectOf(id)) return r;
    if (auto r = dma_.rectOf(id)) return r;
    if (auto r = sampleEd_.rectOf(id)) return r;
    if (auto r = recWin_.rectOf(id)) return r;
    if (auto r = ymWin_.rectOf(id)) return r;
    if (auto r = playerView_.rectOf(id)) return r;
    if (auto r = digi_.rectOf(id)) return r;
    if (auto r = curveWin_.rectOf(id)) return r;
    if (auto r = kbdWin_.rectOf(id)) return r;
    if (auto r = masterFx_.rectOf(id)) return r;
    if (auto r = trackFx_.rectOf(id)) return r;
    if (auto r = stepTrackFx_.rectOf(id)) return r;
    if (auto r = stepMasterFx_.rectOf(id)) return r;
    if (auto r = settings_.rectOf(id)) return r;
    if (auto r = audio_.rectOf(id)) return r;  // the GEM Audio/MIDI settings window
    if (auto r = stepWin_.rectOf(id)) return r;
    if (auto r = poly_.rectOf(id)) return r;
    if (auto r = midiWin_.rectOf(id)) return r;
    if (auto r = help_.rectOf(id)) return r;
    if (id == "learnBadge") return badge_.visible() ? std::optional<Rect>(badge_.bounds()) : std::nullopt;
    // Menu of a control open under it, its frame on the control's bottom rule.
    if (id == "anchoredMenu") {
        const auto* m = dynamic_cast<const gemui::MenuList*>(desk_.topPopup());
        if (!m || !popupAnchor_ || m->bounds().y != popupAnchor_->bounds().bottom() - 2) return std::nullopt;
        return m->bounds();
    }
    // Shape R13 menu open, eight shapes where the prototype listed sixteen, and the place of the eight rows it
    // no longer has, under it.
    if (id == "shapeMenu" || id == "shapeMenuGone") {
        const auto* m = dynamic_cast<const gemui::MenuList*>(desk_.topPopup());
        if (!m || popupAnchor_ != &shapeSel_ || m->items().size() != 8) return std::nullopt;
        const Rect b = m->bounds();
        if (id == "shapeMenu") return b;
        // Eight more rows of the height of one (distance between the tops of rows 0 and 1).
        return Rect{b.x, b.bottom(), b.w, 8 * (m->rowsFrom(1).y - m->rowsFrom(0).y)};
    }
    // ADSR frames dimmed where the prototype left them as they are: ADSR of a drum track (the prototype dimmed
    // only that of a Sync Buzzer), ADSR ENVELOPE of either ("adsrInert", "curveInert", further down).
    // Window buttons, centred: their row.
    if (id == "winButtons") {
        // From the first shown to the last shown, whatever their order.
        std::optional<Rect> row;
        for (const Button* b : {&winBtns_[0], &winBtns_[1], &winBtns_[2], &winBtns_[3], &winBtns_[4], &winBtns_[5],
                                &winBtns_[6], &fxBtn_, &arrBtn_, &songBtn_, &sessionBtn_})
            if (b->visible()) row = row ? row->unite(b->bounds()) : b->bounds();
        return row;
    }
    // Rows whose sliders got the width of their neighbours' (ninth DAW test, items 103, 104 and 106),
    // from the label to the unit; the info cell of the register monitor (item 105).
    if (id == "volRow") return labVol_.bounds().unite(volv_.bounds());
    if (id == "levelRow") return labLevel_.bounds().unite(levelv_.bounds());
    if (id == "vibRows") return labDepth_.bounds().unite(rateUnit_.bounds());
    // Rows aligned on the sliders of Volume and Level (twelfth DAW test, items 159 and 160).
    if (id == "srcRow") return labSrc_.bounds().unite(srcSel_.bounds());
    if (id == "polyRow") return labPoly_.bounds().unite(polySel_.bounds());
    if (id == "vmRow") return labVm_.bounds().unite(vmSel_.bounds());
    if (id == "npRow") return np_.bounds().unite(npv_.bounds());
    if (id == "npLabel") return labNp_.bounds();
    if (id == "noiseLabel") return labNoise_.bounds();
    // The SOURCE rows, from Source to Level, 8 px apart since the Attack noise row.
    if (id == "srcRows") return labSrc_.bounds().unite(levelv_.bounds());
    if (id == "atkNoiseRow") return labAtkNoise_.bounds().unite(atkNoisev_.bounds());
    if (id == "atkNoiseLabel") return labAtkNoise_.bounds();
    if (id == "vibDelayRow") return labDelay_.bounds().unite(delayUnit_.bounds());
    // Voices row, its button after the Computer label (thirteenth DAW test, item 161).
    if (id == "voicesRow") return labVoices_.bounds().unite(modeSel_.bounds());
    if (id == "adsrRows") return adsrLab_.front().bounds().unite(adsrUnit_.back().bounds());
    if (id == "noteRow")
        return labNote_.visible() ? std::optional<Rect>(labNote_.bounds().unite(tpread_.bounds())) : std::nullopt;
    if (id == "midiRow" || id == "midiLog") {
        if (!midiLog_.visible()) return std::nullopt;
        return id == "midiLog" ? midiLog_.bounds()
                               : labMidi_.bounds().unite(midiClear_.bounds()).unite(midiLog_.bounds());
    }
    if (id == "regInfo") return regs_.showing() ? std::optional<Rect>(regs_.infoRect()) : std::nullopt;
    if (id == "srcFrame") return srcFs_.bounds();
    if (id == "sysFrame") return sysFs_.bounds();
    if (id == "mainBottom" || id == "mainGone") {
        // Bottom margin and border of the window, kHelpLine px higher than in the prototype, and the place of
        // the prototype's help line that the desktop now shows.
        const Rect f = frame_.bounds();
        if (id == "mainBottom") return Rect{f.x, f.bottom() - 26, f.w, 26};
        return Rect{f.x, f.bottom(), f.w, kHelpLine};
    }
    if (id == "adsrInert")
        return adsrFs_.opacity() < 1 && drumTrack() ? std::optional<Rect>(adsrFs_.bounds()) : std::nullopt;
    if (id == "curveInert") return curveFs_.opacity() < 1 ? std::optional<Rect>(curveFs_.bounds()) : std::nullopt;
    if (id == "vibInert") return vibFs_.opacity() < 1 ? std::optional<Rect>(vibFs_.bounds()) : std::nullopt;
    if (id == "envInert") return envFs_.opacity() < 1 ? std::optional<Rect>(envFs_.bounds()) : std::nullopt;
    if (id == "menuExtra") {  // STYM2149 entries under those of the prototype, menu open
        const auto* m = dynamic_cast<const gemui::MenuList*>(desk_.topPopup());
        if (!m || menuExtra_ < 0) return std::nullopt;
        const Rect r = m->rowsFrom(menuExtra_);
        return r.w > 0 ? std::optional<Rect>(r) : std::nullopt;
    }
    if (id == "menuNew") {
        // New, STYM2149 entry above those of the prototype (File menu), in the open menu.
        const auto* m = dynamic_cast<const gemui::MenuList*>(desk_.firstPopup());
        if (!m || menuNew_ < 0) return std::nullopt;
        const Rect from = m->rowsFrom(menuNew_), below = m->rowsFrom(menuNew_ + 1);
        if (from.w <= 0 || below.w <= 0) return std::nullopt;
        return Rect{from.x, from.y, from.w, below.y - from.y};
    }
    if (id.substr(0, 5) == "scWin") {
        const std::string num(id.substr(5));
        const int i = num.empty() || num.size() > 2 ? -1 : std::atoi(num.c_str());
        if (i >= 0 && i <= kMasterScope && scopes_[size_t(i)] && scopes_[size_t(i)]->isOpen())
            return scopes_[size_t(i)]->bounds();
        return std::nullopt;
    }
    if (auto r = song_.rectOf(id)) return r;
    if (auto r = tracker_.rectOf(id)) return r;
    if (auto r = arrange_.rectOf(id)) return r;
    if (auto r = session_.rectOf(id)) return r;
    // Other controls that MIDI learn can learn (sliders of the main window...).
    if (const gemui::Widget* w = findById(id)) return w->showing() ? std::optional<Rect>(w->bounds()) : std::nullopt;
    return std::nullopt;
}

// ------------------------------------------------------------------------------------------- MIDI learn
// Options > MIDI learn: arming a control by a press, binding the next CC or note to it, and applying the map.

// MIDI learn works on the controls, not on the parameters: a binding links a MIDI key (a CC or a note,
// plugin::midiKey) to the prototype id of a slider or a button, and a message moves the slider or clicks the button as
// the mouse would. The map is a user preference ("midiMap"), shared by every instance in hosts; each copy of the
// standalone application has its own. The host keeps the learned keys for the editor instead of the engine
// (pushCapture) and hands them back through Host::learnMidi, read at each tick.

void MainWindow::setMidiLearn(bool on) {
    // setLearn: the armed control is forgotten.
    learn_ = on;
    learnTarget_.reset();
    learnSettle_ = 0;
    if (on) badge_.show("MIDI learn: click a slider or button, then move a control...", deskH_);
    else badge_.setVisible(false);
    pushCapture();
    midiWin_.refresh();
    repaint();  // the marks of the learned controls
}

void MainWindow::clearMidiMap() {
    editMidiMap([](plugin::MidiMap& map) { map.clear(); });
    if (learn_) badge_.show("MIDI learn: map cleared", deskH_);
}

// ------------------------------------------------------------------------------------------- the maps
// The user's map is a preference ("midiMap"); the project's is kept in the state (NonParamState::midiMap, its JSON
// text) with the map that comes first. midiActive_ merges them; each binding of it has its MidiFollow.

bool MainWindow::midiProjectShown() const { return host_.preference("midiMapShown", "global") == "project"; }

void MainWindow::setMidiProjectShown(bool on) {
    host_.setPreference("midiMapShown", on ? "project" : "global");
    dropRelearn();  // its row belongs to the map no longer shown
    midiWin_.refresh();
}

// A binding being learned again (relearnBinding) forgotten, its row changed or gone; MIDI learn stays on.
void MainWindow::dropRelearn() {
    if (!learnTarget_ || learnTarget_->relearn < 0) return;
    learnTarget_.reset();
    pushCapture();
}

void MainWindow::setMidiFirst(int first) {
    host_.editExtras([first](plugin::NonParamState& s) { s.midiFirst = first ? 1 : 0; });
    extras_.midiFirst = first ? 1 : 0;
    rebuildMidi();
}

void MainWindow::saveMidiMap(bool project) {
    if (!project) {
        host_.setPreference("midiMap", plugin::dumpMidiMap(midiMap_));
        return;
    }
    projMidiText_ = projMidi_.empty() ? std::string() : plugin::dumpMidiMap(projMidi_);
    host_.editExtras([text = projMidiText_](plugin::NonParamState& s) { s.midiMap = text; });
    extras_.midiMap = projMidiText_;
}

void MainWindow::editMidiMap(const std::function<void(plugin::MidiMap&)>& edit) {
    const bool project = midiProjectShown();
    dropRelearn();  // a row deleted, Clear, a preset: the indices move
    edit(project ? projMidi_ : midiMap_);
    saveMidiMap(project);
    rebuildMidi();
}

void MainWindow::rebuildMidi() {
    // The project's map read again when its text changed (a project loaded, an undo).
    if (extras_.midiMap != projMidiText_) {
        projMidiText_ = extras_.midiMap;
        projMidi_ = plugin::parseMidiMap(projMidiText_);
    }
    midiActive_ = extras_.midiFirst ? plugin::mergeMidiMaps(projMidi_, midiMap_)
                                    : plugin::mergeMidiMaps(midiMap_, projMidi_);
    midiFollow_.assign(midiActive_.size(), plugin::MidiFollow{});
    portKeys_.clear();
    ownKeys_.clear();
    pushCapture();
    midiWin_.refresh();
    repaint();
}

void MainWindow::relearnBinding(int index) {
    if (index < 0 || index >= int(shownMidiMap().size())) return;
    const plugin::MidiBinding& b = shownMidiMap()[size_t(index)];
    if (!learn_) setMidiLearn(true);
    learnTarget_ = LearnTarget{b.id, b.range, index, midiProjectShown(), b};  // the map and the binding
    badge_.show("MIDI learn: [" + MidiMapWindow::controlText(b.id) + "] waits for its new message", deskH_);
    pushCapture();
    midiWin_.refresh();
}

std::optional<int> MainWindow::relearning() const {
    if (learn_ && learnTarget_ && learnTarget_->relearn >= 0) return learnTarget_->relearn;
    return std::nullopt;
}

void MainWindow::armMidiLearn(const std::string& id, bool range) {
    if (!learn_) setMidiLearn(true);
    learnTarget_ = LearnTarget{id, range};
    badge_.show("MIDI learn: [" + MidiMapWindow::controlText(id) + "] armed - move a knob or press a pad", deskH_);
    pushCapture();
    repaint();
}

void MainWindow::saveMidiPreset() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Keep the map shown as a preset"}};
    spec.fields.push_back({"Name", "", 24, 32});
    spec.buttons = {"Cancel", "Keep"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    gemui::Alert::open(desk_, std::move(spec), [this](const gemui::Alert::Result& r) {
        if (r.button != 1 || r.fields.empty() || r.fields[0].empty()) return;
        auto v = plugin::json::parse(host_.preference("midiPresets", "{}"));
        plugin::json::Value o = v && v->isObject() ? *v : plugin::json::Value::object();
        auto map = plugin::json::parse(plugin::dumpMidiMap(shownMidiMap()));
        o.set(r.fields[0], map ? *map : plugin::json::Value::array());
        host_.setPreference("midiPresets", plugin::json::dump(o));
    });
}

void MainWindow::deleteMidiPreset(const std::string& name) {
    auto v = plugin::json::parse(host_.preference("midiPresets", "{}"));
    if (!v || !v->isObject()) return;
    plugin::json::Value o = *v;
    o.erase(name);
    host_.setPreference("midiPresets", plugin::json::dump(o));
}

void MainWindow::setFeedbackPort(const std::string& port) {
    if (!host_.openFeedbackPort(port)) {
        showMessage("Cannot open " + port);
        return;
    }
    feedbackPort_ = port;
    host_.setPreference("midiFeedbackPort", port);
    for (plugin::MidiFollow& f : midiFollow_) f.sent = -1;  // every value sent again
    midiWin_.refresh();
}

void MainWindow::openMidiMap() { midiWin_.show(); }

// ------------------------------------------------------------------------------------------- learning

// The default Launch keys: C2 to G2 the patterns 1 to 8 of the bank shown, G#2 to B2 the banks A to D of the
// group shown. Or (Indus, 19/11/2026 19:00) for any keyboard, from the C chosen (C1 to C4): its 8 white keys
// up to the next C the patterns 1 to 8 of the bank shown, its 10 black keys over two octaves the banks A to J.
std::vector<std::pair<int, int>> MainWindow::launchKeys() const {
    std::vector<std::pair<int, int>> keys;
    if (host_.preference("launchKeys", "") != "keys") {
        for (int t = 0; t < kLaunchKeys; ++t) keys.emplace_back(kLaunchFirst + t, t);
        return keys;
    }
    int first = 36;
    if (const std::string f = host_.preference("launchFirst", "36"); f == "24" || f == "48" || f == "60")
        first = std::stoi(f);
    for (int i = 0; i < ymseq::kBankSize; ++i) keys.emplace_back(first + std::array{0, 2, 4, 5, 7, 9, 11, 12}[size_t(i)], i);
    const std::array black{1, 3, 6, 8, 10, 13, 15, 18, 20, 22};
    for (size_t b = 0; b < black.size(); ++b) keys.emplace_back(first + black[b], kLaunchBank + int(b));
    return keys;
}

void MainWindow::pushCapture() {
    // Launch: the keys learnt for the Banks and Patterns buttons come to the editor only while Launch is on,
    // with the default key (C2 to B2) of each button that has none; off, they play.
    const bool launch = host_.session().launch;
    plugin::MidiMap map;
    std::array<bool, kLaunchKeys> learnt{};
    for (const plugin::MidiBinding& b : midiActive_) {
        const int t = launchTarget(b.id);
        if (t >= 0) learnt[size_t(t)] = true;
        if (t >= 0 && !launch) continue;
        map.push_back(b);
        // Learned on a Keyboard input: its message comes in the host's stream too, kept from the engine
        // there (heard on its own port alone, portMessage), not played as a note as well (review of 27/12/2026,
        // B5).
        const std::string& p = map.back().port;
        if (!p.empty() && host_.portsTagged() && !session_.isController(p) && surface_.port() != p && surfaceXt_.port() != p)
            map.back().port.clear();
    }
    plugin::MidiKeys keys = plugin::midiKeys(map);
    if (launch)
        for (const auto& [note, t] : launchKeys())
            if (t >= kLaunchBank || !learnt[size_t(t)])
                for (auto& ch : keys.notes) ch.set(size_t(note));
    host_.setMidiCapture(keys, learnTarget_.has_value() || learnSettle_ > 0);
}

bool MainWindow::learnPress(gemui::Widget* w) {
    // Capturing pointerdown listener of the prototype: in learn mode, a press on a slider or a button (the closest to
    // the point touched) that has an id arms it. The press stops there: the control does not act (the click of a button
    // still went through in the prototype). The MIDI map window's own controls act.
    if (!learn_) return false;
    for (gemui::Widget* p = w; p; p = p->parent())
        if (p == &midiWin_) return false;
    for (gemui::Widget* p = w; p; p = p->parent()) {
        const bool range = dynamic_cast<gemui::Slider*>(p) != nullptr;
        if (!range && !dynamic_cast<gemui::Button*>(p)) continue;
        if (p->id().empty()) return false;
        learnTarget_ = LearnTarget{p->id(), range};
        badge_.show("MIDI learn: [" + p->id() + "] armed - move a knob or press a pad", deskH_);
        pushCapture();
        repaint();
        return true;
    }
    return false;
}

void MainWindow::disarmLearn() {
    const std::string id = learnTarget_->id;
    learnTarget_.reset();
    badge_.show("MIDI learn: [" + MidiMapWindow::controlText(id) + "] disarmed - click another control or exit via Options",
                deskH_);
    pushCapture();
    midiWin_.refresh();
    repaint();
}

// Learn mode: the menus' entries arm their "menu:<title>/<entry>" id instead of acting.
void MainWindow::learnMenus(std::vector<gemui::MenuItem>& items, const std::string& path) {
    for (gemui::MenuItem& m : items) {
        // The entries of MIDI learn itself keep acting.
        if (m.separator || m.label == "MIDI learn" || m.label == "Stop MIDI learn" || m.label == "MIDI map" ||
            m.label == "Clear MIDI map")
            continue;
        const std::string p = path + "/" + m.label;
        if (!m.sub.empty()) {
            learnMenus(m.sub, p);
            continue;
        }
        if (!m.pick) continue;
        m.pick = [this, p] { armMidiLearn(p, false); };
    }
}

// The message that the armed control learns: the CC (a CC 0-31 becomes a 14-bit one when its LSB follows), the NRPN
// (its four messages), the note, pitch bend, pressure or Program Change (one program for a button).
void MainWindow::learnFrom(const std::array<uint8_t, 3>& m, const std::vector<plugin::LearnEvent>& events,
                           const std::string& port) {
    const int st = m[0] & 0xF0, n = m[1] & 0x7F, ch = (m[0] & 0x0F) + 1;
    std::optional<std::string> key;
    if (st == 0xB0) {
        if (n == 98 || n == 99 || n == 100 || n == 101) return;  // an NRPN or RPN being chosen: its data decide
        for (const plugin::LearnEvent& e : events)
            if (e.key.rfind("NRPN", 0) == 0) key = e.key;
        if (!key && (n == 96 || n == 97) && decoderOf(port).nrpnPending(ch)) return;
        if (!key) key = plugin::midiKey(m);
    } else {
        if ((st == 0x90 && m[2] == 0) || st == 0x80) return;  // a release
        key = plugin::midiKey(m, learnTarget_->range);
    }
    if (!key) return;
    // A relearn writes into the map of its binding, at its row, if the binding is still there as it was:
    // otherwise (the other map shown, the row deleted or changed, another project's map) nothing is learned.
    const bool relearn = learnTarget_->relearn >= 0;
    const bool project = relearn ? learnTarget_->project : midiProjectShown();
    plugin::MidiMap& map = project ? projMidi_ : midiMap_;
    const int channel = host_.prefOn("midiLearnChannel", false) ? ch : 0;
    int index = -1;
    if (relearn) {
        const int at = learnTarget_->relearn;
        const plugin::MidiBinding& was = learnTarget_->binding;
        auto same = [&was](const plugin::MidiBinding& b) {  // its identity: message, channel, control
            return b.key == was.key && b.channel == was.channel && b.id == was.id && b.range == was.range;
        };
        if (project != midiProjectShown() || at >= int(map.size()) || !same(map[size_t(at)])) {
            disarmLearn();
            return;
        }
        index = at;
        map[size_t(index)].key = *key;
        map[size_t(index)].channel = channel;
        map[size_t(index)].port = port;
    } else {
        // The port it came from kept (Indus, 27/12/2026): a controller's own port, "" the host's stream.
        plugin::bindMidi(map, *key, learnTarget_->id, learnTarget_->range, channel,
                         host_.prefOn("midiStack", false), port);
        for (size_t i = 0; i < map.size(); ++i)
            if (map[i].key == *key && map[i].channel == channel && map[i].port == port && map[i].id == learnTarget_->id)
                index = int(i);
    }
    saveMidiMap(project);
    badge_.show("MIDI learn: " + plugin::midiKeyText(*key) + " -> [" + MidiMapWindow::controlText(learnTarget_->id) +
                    "] - click another control or exit via Options",
                deskH_);
    lastLearn_ = LastLearn{*key, channel, index, project};
    int k = 0;
    learnSettle_ = plugin::midiKeyKind(*key, k) == 0 && k < 32 ? 8 : 0;  // the LSB that may follow (8 ticks)
    learnTarget_.reset();
    rebuildMidi();
}

// A MIDI message caught by the host: learned by the armed control, otherwise the Launch keys of the sequencer,
// then the bindings of the map in use (applyMidiEvent).
plugin::MidiDecoder& MainWindow::decoderOf(const std::string& port) {
    return port.empty() ? midiDecoder_ : portDecoders_[port];
}

bool MainWindow::takeLearned(const std::array<uint8_t, 3>& m, const std::string& port) {
    if (m[0] < 0x80 || m[0] >= 0xF0) return false;
    if (!(learn_ && learnTarget_)) {
        auto it = portKeys_.find(port);
        if (it == portKeys_.end()) it = portKeys_.emplace(port, plugin::midiKeys(midiActive_, port)).first;
        if (!it->second.hears(m)) return false;
    }
    learnMessage(m, port);
    return true;
}

void MainWindow::portMessage(const std::array<uint8_t, 3>& m, const std::string& port) {
    if (port.empty() || m[0] < 0x80 || m[0] >= 0xF0 || session_.isController(port) || surface_.port() == port ||
        surfaceXt_.port() == port)
        return;
    if (learn_ && learnTarget_) {
        learnMessage(m, port);
        return;
    }
    auto it = ownKeys_.find(port);
    if (it == ownKeys_.end()) {
        plugin::MidiMap own;
        for (const plugin::MidiBinding& b : midiActive_)
            if (b.port == port) own.push_back(b);
        it = ownKeys_.emplace(port, plugin::midiKeys(own, port)).first;
    }
    if (!it->second.hears(m)) return;
    portOnly_ = true;
    learnMessage(m, port);
    portOnly_ = false;
}

void MainWindow::learnMessage(const std::array<uint8_t, 3>& m, const std::string& port) {
    // The host gives each input with its port: learned there, not from its merged stream as well.
    if (port.empty() && learn_ && learnTarget_ && host_.portsTagged()) return;
    std::vector<plugin::LearnEvent> events = decoderOf(port).decode(m);
    for (plugin::LearnEvent& e : events) e.port = port;
    const int st = m[0] & 0xF0;
    const bool noteOff = st == 0x80 || (st == 0x90 && m[2] == 0);
    if (learn_ && learnTarget_) {
        learnFrom(m, events, port);
        return;
    }
    // A CC 0-31 just learned whose LSB (CC + 32) follows on its channel: a 14-bit CC.
    if (learnSettle_ > 0 && st == 0xB0 && lastLearn_.index >= 0) {
        int k = 0;
        const int ch = (m[0] & 0x0F) + 1;
        plugin::MidiMap& map = lastLearn_.project ? projMidi_ : midiMap_;
        if (plugin::midiKeyKind(lastLearn_.key, k) == 0 && m[1] == k + 32 &&
            (lastLearn_.channel == 0 || lastLearn_.channel == ch) && lastLearn_.index < int(map.size()) &&
            map[size_t(lastLearn_.index)].key == lastLearn_.key) {
            map[size_t(lastLearn_.index)].key = "CC14_" + std::to_string(k);
            saveMidiMap(lastLearn_.project);
            badge_.show("MIDI learn: " + plugin::midiKeyText(map[size_t(lastLearn_.index)].key) + " -> [" +
                            MidiMapWindow::controlText(map[size_t(lastLearn_.index)].id) + "] (14-bit)",
                        deskH_);
            learnSettle_ = 0;
            lastLearn_ = {};
            rebuildMidi();
            return;
        }
    }
    // Launch: a key learnt for a Banks or Patterns button acts only while Launch is on. Without a key learnt
    // for it, a button takes its default one: C2 to G2 pick the pattern 1 to 8 of the bank shown, G#2 to B2 the bank
    // A to D, as the keys 1 to 8 and Shift+1 to 4 do; the release does nothing. A key learnt for a control keeps it.
    const bool launchOn = host_.session().launch;
    const int ch = (m[0] & 0x0F) + 1;
    if (const auto key = plugin::midiKey(m); key && (st == 0x90 || st == 0x80)) {
        if (const plugin::MidiBinding* b = plugin::findMidi(midiActive_, *key, ch)) {
            if (launchTarget(b->id) >= 0 && !launchOn) {
                pushCapture();
                return;
            }
        } else if (launchOn) {
            const auto keys = launchKeys();
            const auto it = std::find_if(keys.begin(), keys.end(), [&m](const auto& k) { return k.first == m[1]; });
            const int t = it == keys.end() ? -1 : it->second;
            if (t >= 0 && (t >= kLaunchBank ||
                           std::none_of(midiActive_.begin(), midiActive_.end(), [t](const plugin::MidiBinding& other) {
                               return launchTarget(other.id) == t;
                           }))) {
                if (!noteOff) {
                    if (t >= kLaunchBank) seq_.showBank(t - kLaunchBank);
                    else if (t < ymseq::kBankSize) seq_.pickPattern(t);
                    else seq_.pickBank(t - ymseq::kBankSize);
                }
                return;
            }
        }
    }
    bool known = false;
    for (const plugin::LearnEvent& e : events) known = applyMidiEvent(e) || known;
    // Key taken by the host for a control disarmed since: it again receives only the learnt keys.
    if (!known && learnSettle_ == 0) pushCapture();
}

bool MainWindow::applyMidiMap(const std::string& key, int value) {
    plugin::LearnEvent e;
    e.key = key;
    e.value = value / 127.0;
    e.raw = key.rfind("CC", 0) == 0 ? value : -1;
    e.off = key.rfind("Note", 0) == 0 && value == 0;
    return applyMidiEvent(e);
}

// applyMidiMap of the prototype, grown: a slider at the controller's value through its range and direction,
// with its takeover, or moved by the steps of an encoder; a button clicked on the press (and the release when held);
// a menu entry or a command run on the press. A slider that writes one host parameter, one to one, gives its index to
// the binding, for the processor while the editor is closed.
bool MainWindow::applyMidiEvent(const plugin::LearnEvent& e) { return applyBindings(midiActive_, midiFollow_, e, true); }

namespace {
// A slider's value as the bubble shows it: whole, or with two decimals at most.
std::string sliderText(const gemui::Slider& s) {
    const double v = s.value();
    char buf[32];
    if (std::abs(v - std::round(v)) < 1e-6) std::snprintf(buf, sizeof buf, "%ld", std::lround(v));
    else std::snprintf(buf, sizeof buf, "%.2f", v);
    return buf;
}
}  // namespace

bool MainWindow::applyBindings(plugin::MidiMap& map, std::vector<plugin::MidiFollow>& follow,
                               const plugin::LearnEvent& e, bool keepParam) {
    const std::vector<int> found = plugin::findAllMidi(map, e.key, e.channel, e.port);
    if (found.empty()) return false;
    if (follow.size() < map.size()) follow.resize(map.size());
    for (const int i : found) {
        plugin::MidiBinding& b = map[size_t(i)];
        if (portOnly_ && b.port.empty()) continue;  // heard in the host's stream already
        plugin::MidiFollow& f = follow[size_t(i)];
        if (bankLight(b.id)) {  // the bank's buttons and modes
            if (plugin::midiButton(b, f, e)) bankPress(b.id);
            continue;
        }
        // A wheel that moves the red frame (Indus, 14/12/2026 02:38, the Fire's Select): a column a notch,
        // a row with Shift (shiftedCommand).
        if (b.id == "cmd:frameWheel") {
            int step = e.step != 0 ? e.step
                       : b.encoder != plugin::MidiEncoder::Absolute && e.raw >= 0
                           ? plugin::midiEncoderStep(b.encoder, e.raw)
                           : 0;
            // Learned on an absolute knob (review 14/12/2026, N1): a step each way it turns from its last value.
            if (b.encoder == plugin::MidiEncoder::Absolute && e.step == 0) {
                if (f.last >= 0 && e.value != f.last) step = e.value > f.last ? 1 : -1;
                f.last = e.value;
            }
            for (int k = 0; k < std::min(std::abs(step), 8); ++k) runMidiCommand(step > 0 ? "cmd:frameRight" : "cmd:frameLeft");
            continue;
        }
        // The Fire's knob touched or let go: its value kept on the screen while it is (E3).
        if (b.id.rfind("cmd:knobTouch@", 0) == 0 && b.id.size() == 15)
            session_.knobTouched(b.id[14] - '0', !e.off && e.value > 0);  // the knob itself, ALT or not
        if (b.id.rfind("cmd:", 0) == 0 || b.id.rfind("menu:", 0) == 0) {
            if (plugin::midiButton(b, f, e)) runMidiCommand(b.id);
            continue;
        }
        // ALT + knob 1 to 4 of a controller that has only those: knob 5 to 8 of the page (E1).
        std::string altId;
        if (b.id.size() == 6 && b.id.rfind("knob@", 0) == 0 && b.id[5] >= '0' && b.id[5] <= '3' && session_.altKnobs())
            altId = "knob@" + std::to_string(b.id[5] - '0' + 4);
        const std::string& id = altId.empty() ? b.id : altId;
        gemui::Widget* w = findById(id);
        if (!w) continue;  // target missing
        if (b.range) {
            auto* s = dynamic_cast<gemui::Slider*>(w);
            if (!s || s->max() == s->min()) continue;
            const double cur = (s->value() - s->min()) / (s->max() - s->min());
            std::optional<double> t;
            if (e.step != 0) t = plugin::midiRelative(b, f, cur, e.step);
            else if (b.encoder != plugin::MidiEncoder::Absolute && e.raw >= 0)
                t = plugin::midiRelative(b, f, cur, plugin::midiEncoderStep(b.encoder, e.raw));
            else t = plugin::midiAbsolute(b, f, cur, e.value);
            if (!t) continue;
            const int param = controlInput(*s, s->min() + *t * (s->max() - s->min()));  // recorded
            // Where the slider landed (snapped to its step), as the binding will see it next time.
            f.landed = (s->value() - s->min()) / (s->max() - s->min());
            // A knob of a page or a strip of the bank: what it moved, in the bubble.
            if (id.find('@') != std::string::npos) showParam(paramName(id), sliderText(*s));
            if (!keepParam || !altId.empty()) continue;
            if (param != b.param || (param >= 0 && (b.smin != s->min() || b.smax != s->max()))) {
                b.param = param;
                b.smin = s->min();
                b.smax = s->max();
                // Kept in the map it came from (the project's first when both have it).
                for (bool project : {extras_.midiFirst != 0, extras_.midiFirst == 0}) {
                    plugin::MidiMap& src = project ? projMidi_ : midiMap_;
                    auto it = std::find_if(src.begin(), src.end(), [&](const plugin::MidiBinding& o) {
                        return o.key == b.key && o.channel == b.channel && o.id == b.id;
                    });
                    if (it == src.end()) continue;
                    it->param = b.param;
                    it->smin = b.smin;
                    it->smax = b.smax;
                    saveMidiMap(project);
                    break;
                }
            }
        } else if (auto* btn = dynamic_cast<gemui::Button*>(w)) {
            if (plugin::midiButton(b, f, e)) btn->click();
        }
    }
    return true;
}

int MainWindow::controlInput(gemui::Slider& s, double v) {
    probe_ = ParamProbe{true};
    s.input(v);
    probe_.on = false;
    const bool one = probe_.count == 1 &&
                     std::abs(double(probe_.plain) - s.value()) <= 1e-4 * std::max(1.0, s.max() - s.min());
    const int param = one ? probe_.index : -1;
    if (param >= 0) recordMove(param, probe_.plain);
    return param;
}

// The take: the step of the Song's time line played, as the Driver reads the curves (the entries one after
// the other, each repeat after the one before).
void MainWindow::recordMove(int param, float value) {
    const ymengine::Engine::SeqStatus& st = playedSeq_;
    const ymseq::Project& pr = extras_.seq;
    if (!seq_.recording() || !seq_.playing() || !extras_.global.songMode || st.session || !st.playing ||
        st.songPos < 0 || st.songPos >= pr.song.size() || param < 0 || param >= plugin::kParamCount)
        return;
    if (!ymengine::studioMode(ymengine::VoiceMode(iv(Global::VoiceMode))) && !plugin::authenticCurveParam(param)) return;
    int64_t at = 0;
    for (int k = 0; k < st.songPos; ++k) {
        const ymseq::SongEntry& e = pr.song.entries[size_t(k)];
        at += int64_t(pr.entrySteps(e)) * ymseq::Project::entryRepeats(e);
    }
    const ymseq::SongEntry& en = pr.song.entries[size_t(st.songPos)];
    at += int64_t(std::max(0, st.songRep)) * pr.entrySteps(en) + std::max(0, st.step);
    const int step = int(std::clamp<int64_t>(at, 0, 1 << 30));
    const bool had = pr.song.lane(param) != nullptr;
    if (!had && int(pr.song.automation.size()) >= ymseq::kAutoLanesMax) return;
    if (had && pr.song.lane(param)->points.size() >= size_t(ymseq::kAutoPointsMax)) return;
    const auto it = autoTake_.find(param);
    const int last = it == autoTake_.end() ? -1 : it->second;
    const auto write = [&](ymseq::Song& g) {
        ymseq::AutoLane& l = g.ensureLane(param);
        // The points this take passed over since its last one, replaced by the knob's (as a pen drawing over them).
        if (last >= 0 && step > last)
            std::erase_if(l.points, [&](const ymseq::AutoPoint& q) { return q.step > last && q.step < step; });
        l.set(step, value);
    };
    if (!autoTakeUndo_) {  // one undo step a take
        autoTakeUndo_ = true;
        song_.edit(write);
    } else {
        seq_.edit([&](plugin::NonParamState& s) { write(s.seq.song); });
    }
    autoTake_[param] = step;
    // A new curve shown under its track.
    if (!had)
        if (const int t = plugin::paramSpec(param).track; t >= 0 && t < ymseq::kTracks)
            seq_.edit([t](plugin::NonParamState& s) { s.seq.tracks[size_t(t)].autoHidden = false; });
    arrange_.refresh();
}

// ------------------------------------------------------------------------------------------- controllers

// Each folder of the user's: its controller.json and the script it names (64 KB and 1 MB at most).
std::vector<plugin::ControllerDef> MainWindow::readUserControllers(
    std::string& seen, std::vector<std::pair<std::string, std::string>>& errors) {
    return parseControllerFiles(readControllerFiles(seen), errors);
}

std::vector<MainWindow::ControllerFiles> MainWindow::readControllerFiles(std::string& seen) {
    std::vector<ControllerFiles> out;
    const std::string root = host_.controllersFolder();
    if (root.empty()) {
        controllerScripts_.clear();
        return out;
    }
    std::map<std::string, std::pair<std::string, std::string>, std::less<>> scripts;
    for (const std::string& folder : host_.foldersInFolder(root)) {
        const auto json = host_.readFile(folder + "/controller.json", 1u << 20);
        seen += folder + '\n' + (json ? *json : std::string("-")) + '\n';
        if (!json) continue;  // not a controller's folder
        // The script's name: the one found the last time when the JSON is the same (empty: none, or it does not parse).
        std::string name;
        if (const auto it = controllerScripts_.find(folder); it != controllerScripts_.end() && it->second.first == *json) {
            name = it->second.second;
        } else {
            std::string error;
            if (const auto d = plugin::parseController(*json, error)) name = d->scriptName;
        }
        ControllerFiles f{folder, *json, std::nullopt};
        if (!name.empty()) {
            f.script = host_.readFile(folder + "/" + name, 1u << 20);
            seen += f.script ? *f.script : std::string("-");
        }
        scripts[folder] = {*json, name};
        out.push_back(std::move(f));
    }
    controllerScripts_ = std::move(scripts);
    return out;
}

std::vector<plugin::ControllerDef> MainWindow::parseControllerFiles(
    const std::vector<ControllerFiles>& files, std::vector<std::pair<std::string, std::string>>& errors) {
    std::vector<plugin::ControllerDef> out;
    for (const ControllerFiles& f : files) {
        std::string error;
        auto d = plugin::parseController(f.json, error);
        if (d) d = plugin::readController(f.folder, f.json, f.script, error);
        if (!d) {
            errors.emplace_back(f.folder, error);
            continue;
        }
        out.push_back(std::move(*d));
    }
    return out;
}

int MainWindow::currentPattern() const { return seq_.proj().current; }

bool MainWindow::patternOccupied(int p) const {
    const ymseq::Project& pr = seq_.proj();
    return p >= 0 && p < ymseq::kPatterns && pr.used.test(size_t(p)) && pr.patterns[size_t(p)].occupied();
}

bool MainWindow::trackUsed(int t) const {
    if (t < 0 || t >= std::min(voices(), plugin::kTracks) || iv(t, Track::On) == 0) return false;
    if (notesAt_ != extrasVersion_ || notesOf_.size() != size_t(plugin::kTracks)) {
        notesAt_ = extrasVersion_;
        notesOf_.assign(size_t(plugin::kTracks), -1);
    }
    int8_t& n = notesOf_[size_t(t)];
    if (n < 0) {
        const ymseq::Project& pr = seq_.proj();
        n = 0;
        for (int p = 0; p < ymseq::kPatterns && !n; ++p) {
            const auto& pt = pr.patterns[size_t(p)];
            // A null lane is the shared empty one (SessionWindow::cellOf).
            if (pr.used.test(size_t(p)) && pt.lanes[size_t(t)] && pt.lane(t).hasNotes(std::max(1, pt.steps))) n = 1;
        }
    }
    return n == 1;
}

void MainWindow::reloadControllers() {
    controllersSeen_.clear();
    controllerErrors_.clear();
    std::vector<plugin::ControllerDef> user = readUserControllers(controllersSeen_, controllerErrors_);
    controllers_ = plugin::mergeControllers(std::move(user));
    controllersAt_ = nowMs_;
    session_.controllersChanged();
}

void MainWindow::openControllersFolder() {
    const std::string root = host_.controllersFolder();
    if (root.empty()) return;
    // A file inside it, so that the folder itself opens (revealFile shows a file in its folder).
    const auto files = host_.filesInFolder(root);
    const auto folders = host_.foldersInFolder(root);
    host_.revealFile(!folders.empty() ? folders.front() : !files.empty() ? files.front() : root);
}

void MainWindow::exportController() {
    const plugin::ControllerDef* d = session_.controllerDef();
    if (!d) return;
    gemui::Alert::Spec spec;
    spec.lines = {{"Export controller"}};
    spec.fields = {{"Name", d->name, 32, 64}, {"Author", host_.preference("ctrlAuthor", ""), 32, 64}};
    spec.buttons = {"Cancel", "OK"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    gemui::Alert::open(desk_, std::move(spec), [this, def = *d](const gemui::Alert::Result& r) {
        if (r.button != 1 || r.fields.size() < 2) return;
        const std::string name = r.fields[0].empty() ? def.name : r.fields[0];
        host_.setPreference("ctrlAuthor", r.fields[1]);
        const std::string bytes = plugin::packController(def, name, r.fields[1]);
        Host::FileDialog dialog{"Export controller", "*.stymctl", "", def.id + ".stymctl"};
        host_.chooseFileToSave(dialog, [this, bytes](const std::string& chosen) {
            const std::string path = plugin::ensureExtension(chosen, {".stymctl"});
            if (!host_.writeFile(path, bytes)) showMessage("The controller could not be written");
        });
    });
}

void MainWindow::chooseControllerToImport() {
    Host::FileDialog dialog{"Import controller", "*.stymctl", "", ""};
    host_.chooseFileToOpen(dialog, [this](const std::string& path) { importController(path); });
}

void MainWindow::importController(const std::string& path) {
    const std::string root = host_.controllersFolder();
    if (root.empty()) return showMessage("No folder of controllers here");
    const auto text = host_.readFile(path, 1 << 20);
    std::string error;
    const auto pack = text ? plugin::unpackController(*text, error) : std::nullopt;
    if (!pack) return showMessage(text ? error : "The file could not be read");
    const auto install = [this, root](const plugin::ControllerPack& p) {
        const std::string folder = root + "/" + p.id;
        if (!host_.makeFolder(folder) || !host_.writeFile(folder + "/controller.json", p.json) ||
            (!p.lua.empty() && !host_.writeFile(folder + "/" + (p.scriptName.empty() ? std::string("controller.lua") : p.scriptName), p.lua)))
            return showMessage("The controller could not be written");
        reloadControllers();
        settings_.refresh();
        showMessage("Controller installed: " + p.name, gemui::AlertIcon::Note);
    };
    if (!plugin::controllerById(controllers_, pack->id)) return install(*pack);
    // Its id already there: replace it (the factory one stays under the user's), or keep both.
    gemui::Alert::Spec spec;
    spec.lines = {{"A controller of this id is already there:"}, {pack->id}};
    spec.buttons = {"Cancel", "Replace", "Keep both"};
    spec.defaultButton = spec.escapeButton = 0;
    spec.icon = gemui::AlertIcon::Question;
    gemui::Alert::open(desk_, std::move(spec), [this, p = *pack, install](int button, const std::string&) mutable {
        if (button == 0) return;
        if (button == 2) plugin::renameControllerPack(p, controllers_);
        install(p);
    });
}

std::string MainWindow::copyControllerToUser(const std::string& id) {
    const plugin::ControllerDef* d = plugin::controllerById(controllers_, id);
    const std::string root = host_.controllersFolder();
    if (!d || root.empty()) return {};
    const std::string folder = root + "/" + d->id;
    if (!host_.makeFolder(folder) || !host_.writeFile(folder + "/controller.json", d->json)) return {};
    if (!d->scriptName.empty() && !host_.writeFile(folder + "/" + d->scriptName, d->script)) return {};
    reloadControllers();
    return folder;
}

bool MainWindow::runMidiCommand(const std::string& id) {
    if (id.rfind("menu:", 0) == 0) {
        // "menu:<title>/<entry>[/<entry>...]": the entry found in the menu as it is built now.
        std::string rest = id.substr(5);
        size_t slash = rest.find('/');
        if (slash == std::string::npos || !menuBuild_) return false;
        int title = -1;
        if (const auto [end, ec] = std::from_chars(rest.data(), rest.data() + slash, title); ec != std::errc())
            return false;
        std::vector<gemui::MenuItem> items = menuBuild_(title);
        rest = rest.substr(slash + 1);
        for (;;) {
            slash = rest.find('/');
            const std::string label = rest.substr(0, slash);
            auto it = std::find_if(items.begin(), items.end(),
                                   [&](const gemui::MenuItem& m) { return !m.separator && m.label == label; });
            if (it == items.end()) return false;
            if (slash == std::string::npos) {
                if (it->disabled || !it->pick) return false;
                it->pick();
                return true;
            }
            std::vector<gemui::MenuItem> sub = std::move(it->sub);
            items = std::move(sub);
            rest = rest.substr(slash + 1);
        }
    }
    // Shift + a key: its second function, as printed on the Fire.
    if (const std::string_view sh = session_.shiftedCommand(id); !sh.empty()) return runMidiCommand(std::string(sh));
    const ymseq::Project& pr = seq_.proj();
    const int slot = pr.current % ymseq::kBankSize;
    if (id == "cmd:frameRight" || id == "cmd:frameLeft") {
        const int by = id == "cmd:frameRight" ? 1 : -1;
        // The scale's page open: the scale, with Shift the root (F-A2, as FL's layout selection).
        if (session_.scalePage()) {
            session_.stepScale(by, false);
            return true;
        }
        // The Instruments window open: the instrument chosen and heard (F-A6, as FL's browser).
        if (ins_.isOpen() && ins_.count() > 0) {
            const int k = std::clamp(std::max(ins_.cursor(), by > 0 ? -1 : 0) + by, 0, ins_.count() - 1);
            ins_.goTo(k);
            ins_.audition(k);
            return true;
        }
        return runMidiCommand(by > 0 ? "cmd:sessionRight" : "cmd:sessionLeft");  // the wheel
    }
    if (id == "cmd:playStop") seq_.togglePlay();
    else if (id == "cmd:stop") host_.seqCommand(Host::SeqCommand::Stop);
    else if (id == "cmd:pause") seq_.togglePause();  // Shift + Play on the Launchkey
    else if (id == "cmd:bankPrev" || id == "cmd:bankNext") {  // Shift + up / down on the Launchkey
        constexpr int banks = ymseq::kPatterns / ymseq::kBankSize;
        seq_.showBank((pr.current / ymseq::kBankSize + (id == "cmd:bankNext" ? 1 : banks - 1)) % banks);
    }
    else if (id == "cmd:record") session_.toggleRecFront();
    else if (id == "cmd:nextPattern") seq_.pickPattern((slot + 1) % ymseq::kBankSize);
    else if (id == "cmd:prevPattern") seq_.pickPattern((slot + ymseq::kBankSize - 1) % ymseq::kBankSize);
    else if (id == "cmd:nextTrack") focusTrack(std::min(cur_ + 1, voices() - 1));
    else if (id == "cmd:prevTrack") focusTrack(std::max(cur_ - 1, 0));
    else if (id == "cmd:undo") return runMidiCommand("menu:3/Undo");
    else if (id == "cmd:redo") return runMidiCommand("menu:3/Redo");
    else if (id == "cmd:emptyPattern") seq_.pickEmptyPattern();  // FL Studio's new pattern (the FLkey)
    else if (id == "cmd:clonePattern") seq_.clonePattern();
    else if (id == "cmd:nextInstrument" || id == "cmd:prevInstrument") {  // FL Studio's Preset buttons
        const int k = ins_.stepLoaded(id == "cmd:nextInstrument" ? 1 : -1);
        if (k >= 0) showParam(langs_.translate("Instrument"), std::to_string(k + 1) + " " + extras_.instruments[size_t(k)].name);
    }
    else if (id == "cmd:save") saveFile(plugin::FileKind::Project, false);  // as ^S: Save as when no file yet
    else if (id == "cmd:panic") panic();
    // The frame of the grid controller in the Session (Indus, 10/12/2026 02:17): a track to the left or
    // right, a bank up or down, as Ctrl+arrows and the navigation pads; the Launchpad Pro MK3's arrows.
    // The frame first, the grid at its edges, by half the controller's pads.
    else if (id == "cmd:sessionLeft") session_.stepCtrl(-1, 0);
    else if (id == "cmd:sessionRight") session_.stepCtrl(1, 0);
    else if (id == "cmd:sessionUp") session_.stepCtrl(0, -1);
    else if (id == "cmd:sessionDown") session_.stepCtrl(0, 1);
    else if (bankPress(id)) return true;  // the Mixer's bank and the modes of its buttons
    else if (id == "cmd:knobPage" || id == "cmd:knobPagePrev") {
        setKnobPage((knobPage() + (id == "cmd:knobPage" ? 1 : knobPages() - 1)) % knobPages());
    } else return editCommand(id);
    return true;
}

// The edition commands (Indus, 12/12/2026 23:06, lot 3, P11).
bool MainWindow::editCommand(std::string_view id) {
    using gemui::Key;
    const auto key = [this](Key k, bool ctrl = false, char32_t ch = 0) {
        gemui::KeyEvent e;
        e.key = k;
        e.ch = ch;
        e.code = ch ? int(std::toupper(int(ch))) : 0;
        e.mods.ctrl = ctrl;
        keyDown(e);
    };
    // The cursor of the window in front, as its keys: the Tracker's, the Piano Roll's, the Sequencer's, the Session's.
    if (id == "cmd:cursorUp") key(Key::Up);
    else if (id == "cmd:cursorDown") key(Key::Down);
    else if (id == "cmd:cursorLeft") key(Key::Left);
    else if (id == "cmd:cursorRight") key(Key::Right);
    else if (id == "cmd:cursorPageUp") key(Key::PageUp);
    else if (id == "cmd:cursorPageDown") key(Key::PageDown);
    else if (id == "cmd:stepRecord") seq_.toggleStepRec();  // Step of the Piano Roll, Edit of the Tracker
    else if (id == "cmd:nextWindow") cycleWindows(false);   // as Tab and Shift+Tab
    else if (id == "cmd:prevWindow") cycleWindows(true);
    else if (id == "cmd:metronome") seq_.toggleMetro();
    else if (id == "cmd:loop") seq_.toggleLoop();
    else if (id == "cmd:tapTempo") seq_.tapTempo(nowMs_);
    else if (id == "cmd:tempoUp" || id == "cmd:tempoDown") {
        const double bpm = seq_.tempoArrow(seq_.tempo(), id == "cmd:tempoUp" ? 1 : -1);
        seq_.setTempo(bpm);
        // Its decimals kept: in Ticks the tempos the ticks play may be a tenth apart.
        showParam(langs_.translate("Tempo"), tempoText(bpm) + " BPM");
    } else if (id == "cmd:quantize") session_.quantizeCell(cur_, currentPattern());  // the current clip
    else if (id == "cmd:duplicate") {
        // The Session in front: the current clip below; another window: Ctrl+D there (the Piano Roll's selection).
        if (session_.isOpen() && gemui::FloatWindow::topmost(*this) == &session_)
            session_.duplicateCell(cur_, currentPattern());
        else key(Key::Character, true, U'd');
    } else if (id == "cmd:capture") seq_.capture();
    else if (id == "cmd:noteRepeat") session_.toggleRepeat();
    else if (id == "cmd:fixedLength") session_.toggleFixed();
    else if (id == "cmd:fixedLengthNext") session_.nextFixed();
    // The Fire's buttons as in FL Studio (Indus, 13/12/2026 11:12): STEP, NOTE, DRUM, PERFORM bring their
    // window in front (the grid follows it), PATTERN/SONG the Song mode, BROWSER the instruments.
    else if (const std::string_view m = SessionWindow::modeOfCommand(id); !m.empty()) session_.gridMode(m);
    else if (id == "cmd:songMode") {
        seq_.edit([](plugin::NonParamState& s) { s.global.songMode = !s.global.songMode; });
        syncWindowButtons();
        session_.lightGrid();
    } else if (id == "cmd:instruments") {
        if (ins_.isOpen()) ins_.close();
        else ins_.show();
        session_.lightGrid();
    } else if (id == "cmd:mixerWindow") {  // the FLkey's Mixer button
        if (mix_.isOpen()) mix_.close();
        else mix_.show();
        session_.lightGrid();
    }
    // A Launchpad Pro MK3's Projects button: the next project open (Indus, 13/12/2026 21:58), as Projects >
    // Next project; Shift+Projects (Save) saves the current one (cmd:save).
    else if (id == "cmd:nextProject" || id == "cmd:prevProject") {
        const int n = projectCount();
        if (n > 1) switchProject((projectIndex() + (id == "cmd:nextProject" ? 1 : n - 1)) % n);
        session_.lightGrid();
    }
    else if (id == "cmd:noteRepeatRate") session_.setRepeat(session_.repeatChoice() % SessionWindow::kRepeatRates + 1);
    // Review of the controllers (Indus, 16/12/2026 08:35).
    else if (id.substr(0, 14) == "cmd:knobTouch@") {  // a knob touched (the Fire, F-A1): its setting and value shown
        // ALT held: knob 5 to 8 of the page (E1).
        const std::string knob = "knob@" + std::to_string(std::atoi(std::string(id.substr(14)).c_str()) +
                                                          (session_.altKnobs() ? 4 : 0));
        std::string target = knobTarget(knob);
        if (target.find('@') != std::string::npos) target = bankId(target);
        if (const auto* sl = dynamic_cast<const gemui::Slider*>(findById(target)))
            showParam(paramName(knob), sliderText(*sl));  // as a knob turned shows it (S1)
    }
    else if (id == "cmd:newScene") {  // a new scene after the frame's first row, the clips playing copied (E-C4)
        session_.newScene(session_.ctrlPattern0(), true);
        session_.lightGrid();
    }
    else if (id == "cmd:recordClips") seq_.toggleRecord();  // the clips' Rec, as the Pro MK3's Shift + Record (L-A3)
    else if (id == "cmd:scalePage") session_.toggleScalePage();  // P-A6: the scales on the grid
    else if (id == "cmd:scaleRootNext") session_.stepScale(1, true);
    else if (id == "cmd:snap") {  // the Fire's Shift + NOTE (F-C4)
        seq_.toggleSnap();
        showParam(langs_.translate("Snap"), langs_.translate(seq_.snapOn() ? "On" : "Off"));
    } else if (id == "cmd:recWait") {  // the Fire's Shift + PLAY: Rec waits for the first note
        const bool on = host_.preference("recWait", "0") != "1";
        host_.setPreference("recWait", on ? "1" : "0");
        showParam(langs_.translate("Wait for input"), langs_.translate(on ? "On" : "Off"));
    } else if (id == "cmd:countIn") {  // the Fire's Shift + STOP: one bar of count-in, or none
        const bool on = host_.preference("countIn", "0") == "0";
        host_.setPreference("countIn", on ? "1" : "0");
        showParam(langs_.translate("Count-in"), langs_.translate(on ? "1 bar" : "Off"));
    } else if (id == "cmd:accent") {  // the Fire's Shift + STEP: a hard pad writes the loudest VOL
        session_.toggleAccent();
        showParam(langs_.translate("Accent"), langs_.translate(session_.accent() ? "On" : "Off"));
    } else if (id == "cmd:patternUp" || id == "cmd:patternDown") {
        // The Fire's PATTERN ▲ ▼ (F-C1): the frame's rows in the Session (PERFORM), the pattern elsewhere.
        const bool down = id == "cmd:patternDown";
        if (session_.isOpen() && gemui::FloatWindow::topmost(*this) == &session_ && !session_.seqGrid())
            session_.stepCtrl(0, down ? 1 : -1);
        else if (down && session_.altHeld()) seq_.pickEmptyPattern();  // ALT + ▼: the first empty pattern
        else seq_.stepPattern(down ? 1 : -1);
    } else if (id == "cmd:wheelPush") {
        // The Fire's wheel pushed (F-A2, F-A6): the instrument chosen loaded into the current track with Instruments
        // open; the scale's page in NOTE and DRUM (the keyboard); the scene of the frame's top row in PERFORM; with
        // Shift, Stop all.
        if (ins_.isOpen() && ins_.cursor() >= 0) ins_.loadIntoChannel(ins_.cursor());
        else if (session_.btnHeldShift()) session_.launch(-1, -1);
        else if (session_.keysShown() || session_.scalePage()) session_.toggleScalePage();
        else session_.launchFrameScene();
    } else return false;
    return true;
}

// ------------------------------------------------------------------------------------------- knobs' pages

namespace {
struct KnobPageSpec {
    const char* name;
    std::array<const char*, 8> ids, labels;
};
// Indus, 12/12/2026 23:06 (lot 3, P10): the 8 knobs of a keyboard on the sound (the factory files' 8 before), its
// envelope, the bank's volumes and pans (the Mixer's bank of 8), the focused track's Send and Track FX, the
// modulation (the LFOs of the Modulation window, the chip vibrato).
constexpr KnobPageSpec kKnobPages[] = {
    {"Sound",
     {"vol", "ef", "np", "vibDepth", "vibRate", "chLevel", "atkNoise", "glide"},
     {"Volume", "Envelope freq", "Noise period", "Vibrato depth", "Vibrato rate", "Level", "Attack noise", "Glide"}},
    {"Envelope",
     {"atk", "dcy", "sus", "rel", "sweep", "sweepTime", "vibDelay", "subVol"},
     {"Attack", "Decay", "Sustain", "Release", "Sweep", "Sweep time", "Vibrato delay", "Sub volume"}},
    {"Mixer",
     {"mixFad@0", "mixFad@1", "mixFad@2", "mixFad@3", "mixFad@4", "mixFad@5", "mixFad@6", "mixFad@7"},
     {"Volume", "Volume", "Volume", "Volume", "Volume", "Volume", "Volume", "Volume"}},
    {"Pan",
     {"mixPan@0", "mixPan@1", "mixPan@2", "mixPan@3", "mixPan@4", "mixPan@5", "mixPan@6", "mixPan@7"},
     {"Pan", "Pan", "Pan", "Pan", "Pan", "Pan", "Pan", "Pan"}},
    {"Track FX",
     {"fxSend", "tfxCutoff", "tfxResonance", "tfxEnv", "tfxDrive", "tfxTrackDelayTime", "tfxTrackDelayFeedback",
      "tfxTrackDelayMix"},
     {"Send", "Cutoff", "Resonance", "Filter env", "Drive", "Delay time", "Delay feedback", "Delay mix"}},
    {"Modulation",
     {"lfoRate", "lfoDepth", "lfo2Rate", "lfo2Depth", "ornLen", "vibDepth", "vibRate", "vibDelay"},
     {"LFO 1 rate", "LFO 1 depth", "LFO 2 rate", "LFO 2 depth", "Table length", "Vibrato depth", "Vibrato rate",
      "Vibrato delay"}},
};

// The knob of "knob@n" (-1 none).
int knobIndex(std::string_view id) {
    if (id.substr(0, 5) != "knob@" || id.size() != 6 || id[5] < '0' || id[5] > '7') return -1;
    return id[5] - '0';
}

}  // namespace

int MainWindow::knobPages() noexcept { return int(std::size(kKnobPages)); }

const char* MainWindow::knobPageName(int page) noexcept {
    return page >= 0 && page < knobPages() ? kKnobPages[page].name : "";
}

int MainWindow::knobPage() const {
    if (const int own = ownKnobPage(knobOwner_); own >= 0) return own;  // the controller's own
    if (!knobOwner_.empty() && session_.onMain(knobOwner_)) return 0;  // the main window's: Sound
    if (knobFollow()) return followPage_;  // the window in front's
    return std::clamp(std::atoi(host_.preference("knobPage", "0").c_str()), 0, knobPages() - 1);
}

std::map<std::string, int>& MainWindow::ownPages() const {
    if (!ownPages_) {
        ownPages_.emplace();
        const std::string v = host_.preference("ctrlKnobPages", "");
        size_t a = 0;
        while (a < v.size()) {
            size_t b = v.find('\n', a);
            if (b == std::string::npos) b = v.size();
            const std::string line = v.substr(a, b - a);
            if (const size_t tab = line.rfind('\t'); tab != std::string::npos && tab > 0) {
                const int page = std::atoi(line.c_str() + tab + 1);
                if (page >= 0 && page < knobPages()) (*ownPages_)[line.substr(0, tab)] = page;
            }
            a = b + 1;
        }
    }
    return *ownPages_;
}

void MainWindow::saveOwnPages() {
    std::string v;
    for (const auto& [port, page] : ownPages()) v += (v.empty() ? "" : "\n") + port + "\t" + std::to_string(page);
    host_.setPreference("ctrlKnobPages", v);
}

int MainWindow::ownKnobPage(const std::string& port) const {
    if (port.empty()) return -1;
    const auto& m = ownPages();
    const auto it = m.find(port);
    return it == m.end() ? -1 : it->second;
}

void MainWindow::setKnobPage(int page) {
    if (page < 0 || page >= knobPages()) return;
    if (!knobOwner_.empty()) {  // a controller's own command: its page alone
        ownPages()[knobOwner_] = page;
        saveOwnPages();
    } else if (knobFollow()) {  // a keyboard's, following the windows: until the next window
        followPage_ = page;
    } else {  // Settings, a keyboard's map: every controller's
        host_.setPreference("knobPage", std::to_string(page));
        ownPages().clear();
        saveOwnPages();
    }
    for (plugin::MidiFollow& f : midiFollow_) f.sent = -1;  // the rings and LEDs of the new page
    session_.knobsChanged();
    showParam(langs_.translate("Knobs"), langs_.translate(kKnobPages[page].name));
}

void MainWindow::setKnobFollow(bool on) {
    host_.setPreference("knobFollow", on ? "1" : "0");
    ownPages().clear();
    saveOwnPages();
    followFront_ = -1;  // the page of the window in front at the next tick
    if (!on) setKnobPage(knobPage());
}

// Mixer for the Mixer and the Session, Track FX for its window, Modulation for its window, Sound otherwise.
int MainWindow::frontKnobPage() const {
    const gemui::FloatWindow* top = gemui::FloatWindow::topmost(*this);
    if (top == &mix_ || top == &session_) return 2;
    if (top == &trackFx_) return 4;
    if (top == &orn_) return 5;
    return 0;
}

void MainWindow::tickKnobFollow() {
    if (!knobFollow()) return;
    const int page = frontKnobPage();
    if (page == followFront_) return;
    const bool first = followFront_ < 0;
    followFront_ = page;
    followPage_ = page;
    if (!ownPages().empty()) {
        ownPages().clear();
        saveOwnPages();
    }
    for (plugin::MidiFollow& f : midiFollow_) f.sent = -1;
    session_.knobsChanged();
    // The controllers' screens and scripts told, not the bubble at every click on a window.
    if (!first) session_.showParam(langs_.translate("Knobs"), langs_.translate(kKnobPages[page].name));
}

const char* MainWindow::knobId(int page, int k) noexcept {
    return page >= 0 && page < knobPages() && k >= 0 && k < 8 ? kKnobPages[page].ids[size_t(k)] : "";
}

const char* MainWindow::knobLabel(int page, int k) noexcept {
    return page >= 0 && page < knobPages() && k >= 0 && k < 8 ? kKnobPages[page].labels[size_t(k)] : "";
}

std::string MainWindow::knobTarget(std::string_view id) const {
    const int k = knobIndex(id);
    return k < 0 ? std::string() : std::string(kKnobPages[knobPage()].ids[size_t(k)]);
}

std::string MainWindow::tempoText(double bpm) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", bpm);
    std::string t = buf;
    while (t.back() == '0') t.pop_back();
    if (t.back() == '.') t.pop_back();
    return t;
}

std::string MainWindow::drumPadLabel(int pad) const {
    if (pad < 0 || pad >= 2 * ymengine::kDrumSlots) return {};
    if (pad < ymengine::kDrumSlots) return langs_.translate(kDrumFull[size_t(pad)]);
    const int d = digiPad(cur_, pad - ymengine::kDrumSlots);
    const std::string& sn = extras_.digiSlots[size_t(d)].name;
    return sn.empty() ? "Slot " + std::to_string(d + 1) : sn;
}

std::string MainWindow::paramName(std::string_view id) const {
    std::string label;
    std::string target(id);
    if (const int k = knobIndex(id); k >= 0) {
        label = langs_.translate(kKnobPages[knobPage()].labels[size_t(k)]);
        target = knobTarget(id);
    }
    std::string prefix;
    const int t = bankTrack(target, prefix);
    if (label.empty() && bankId(target).compare(0, 9, "mixMaster") == 0) label = langs_.translate("Master");
    if (label.empty()) {
        if (prefix == "mixFad") label = langs_.translate("Volume");
        else if (prefix == "mixPan") label = langs_.translate("Pan");
        else if (prefix == "mixSend") label = langs_.translate("Send");  // the id itself was shown
        else if (prefix == "mixSendB") label = langs_.translate("Send B");
        else if (prefix == "mixIns") label = langs_.translate("Insert");
        else label = target;
    }
    return t >= 0 ? label + " " + std::to_string(t + 1) : label;
}

void MainWindow::showParam(const std::string& name, const std::string& value) {
    knobBadge_.show(name + ": " + value, deskH_);
    knobBadgeUntil_ = nowMs_ + 1000;
    session_.showParam(name, value);  // the controllers' screens and scripts
}

// ------------------------------------------------------------------------------------------- feedback, marks, tips

// Every tick while a port is open: the value of each learned control that changed, sent back on its message (a CC,
// both halves of a 14-bit CC, the four messages of an NRPN, a note lit or not, pitch bend), on its channel (1 for any).
void MainWindow::sendMidiFeedback() {
    if (feedbackPort_.empty()) return;
    sendMapFeedback(midiActive_, midiFollow_, [this](const std::vector<uint8_t>& m) { host_.sendFeedback(m); });
}

// The feedback of a map, sent by `send`: the MIDI map's on the feedback port, a controller's on its own.
void MainWindow::sendMapFeedback(const plugin::MidiMap& map, std::vector<plugin::MidiFollow>& follow,
                                 const std::function<void(const std::vector<uint8_t>&)>& send) {
    for (size_t i = 0; i < map.size() && i < follow.size(); ++i) {
        const plugin::MidiBinding& b = map[i];
        plugin::MidiFollow& f = follow[i];
        if (!b.feedback) continue;
        int n = 0;
        const int kind = plugin::midiKeyKind(b.key, n);
        if (kind != 0 && kind != 1 && kind != 2 && kind != 6 && kind != 7) continue;
        const std::optional<bool> lit = bankLight(b.id);  // the bank's buttons and modes
        const gemui::Widget* w = lit ? nullptr : findById(b.id);
        if (!w && !lit) continue;
        double v = 0;
        if (lit) {
            v = *lit ? 1 : 0;
        } else if (const auto* s = dynamic_cast<const gemui::Slider*>(w)) {
            if (s->max() == s->min()) continue;
            v = plugin::travelToMidi(b, (s->value() - s->min()) / (s->max() - s->min()));
        } else if (const auto* btn = dynamic_cast<const gemui::Button*>(w)) {
            v = btn->on() ? 1 : 0;
        } else {
            continue;
        }
        const bool fine = kind == 2 || kind == 6 || kind == 7;
        const int code = int(std::lround(v * (fine ? 16383 : 127)));
        if (code == f.sent) continue;
        f.sent = code;
        const uint8_t c = uint8_t(std::max(0, b.channel - 1));
        const auto cc = [&](int num, int val) { send({uint8_t(0xB0 | c), uint8_t(num), uint8_t(val & 0x7F)}); };
        switch (kind) {
        case 0: cc(n, code); break;
        case 1: send({uint8_t(0x90 | c), uint8_t(n), uint8_t(code ? 127 : 0)}); break;
        case 2: send({uint8_t(0xE0 | c), uint8_t(code & 0x7F), uint8_t(code >> 7)}); break;
        case 6:
            cc(n, code >> 7);
            cc(n + 32, code & 0x7F);
            break;
        case 7:
            cc(99, n >> 7);
            cc(98, n & 0x7F);
            cc(6, code >> 7);
            cc(38, code & 0x7F);
            break;
        default: break;
        }
    }
}

// The learned controls marked by a small triangle at their top right corner while MIDI learn is on, or always when
// asked (MIDI map > Marks); the armed one framed.
void MainWindow::paintMidiMarks(gemui::Painter& p) {
    const bool color = gemui::falconLook();
    const gemui::Color ink = color ? gemui::rgb(0x00, 0xA0, 0x40) : gemui::colors::kBlack;
    // Hidden behind a window above the control's own (the mark would float over that window).
    const auto covered = [this](const gemui::Widget& w, gemui::Point pt) {
        const gemui::Widget* top = &w;
        while (top->parent() && top->parent() != this) top = top->parent();
        const auto& kids = children();
        auto it = std::find(kids.begin(), kids.end(), top);
        if (it == kids.end()) return false;
        for (++it; it != kids.end(); ++it)
            if ((*it)->showing() && (*it)->bounds().contains(pt) && *it != &badge_) return true;
        return false;
    };
    // A frame 2 px around the control, or dotted (step: one pixel in `step`), 1 px.
    const auto frameAround = [&](const gemui::Widget& w, int step) {
        const gemui::Rect r = w.bounds();
        const gemui::Rect f{r.x - 2, r.y - 2, r.w + 4, r.h + 4};
        if (step == 0) {
            p.frame(f, 2, ink);
            return;
        }
        for (int x = f.x; x < f.x + f.w; x += step) {
            p.pixel(x, f.y, ink);
            p.pixel(x, f.y + f.h - 1, ink);
        }
        for (int y = f.y; y < f.y + f.h; y += step) {
            p.pixel(f.x, y, ink);
            p.pixel(f.x + f.w - 1, y, ink);
        }
    };
    // The control a click in the MIDI map points at, and Show all; hidden as the marks behind a window in
    // front of the control (review, E1).
    const auto seen = [&](const gemui::Widget& w) { return !covered(w, {w.bounds().x + w.bounds().w - 1, w.bounds().y}); };
    if (!midiShow_.empty())
        if (const gemui::Widget* w = findById(midiShow_); w && w->showing() && seen(*w)) frameAround(*w, 0);
    if (midiWin_.isOpen() && midiWin_.showingAll())
        for (const MidiMapWindow::Line& l : midiWin_.lines())
            if (const gemui::Widget* w = findById(l.b.id); w && w->showing() && seen(*w))
                frameAround(*w, l.own >= 0 ? 0 : 2);
    if (!learn_ && host_.preference("midiMarks", "0") != "1") return;
    // A green frame 2 px around the control in Color, dotted black in monochrome (Indus, 18/11/2026 13:36,
    // « le vert (E) en 1px »; 20/11/2026: 2 px thick in Color, 1 px was too thin). The controllers'
    // lines dotted (Indus, 27/12/2026): one pixel in two in Color, in four in monochrome.
    for (const plugin::MidiBinding& b : midiActive_) {
        const gemui::Widget* w = findById(b.id);
        if (!w || !w->showing() || !seen(*w)) continue;
        frameAround(*w, color ? 0 : 2);
    }
    for (const SessionWindow::InUse& u : session_.controllersInUse()) {
        if (!u.map) continue;
        for (const plugin::MidiBinding& b : *u.map) {
            const gemui::Widget* w = findById(b.id);
            if (!w || !w->showing() || !seen(*w)) continue;
            frameAround(*w, color ? 2 : 4);
        }
    }
    if (learn_ && learnTarget_)
        if (const gemui::Widget* w = findById(learnTarget_->id);
            w && w->showing() && !covered(*w, {w->bounds().x, w->bounds().y})) {
            // The armed control: in Color the same 2 px frame, around it.
            const gemui::Rect r = w->bounds();
            if (color) p.frame({r.x - 2, r.y - 2, r.w + 4, r.h + 4}, 2, ink);
            else p.frame(r, 1, ink);
        }
}

const std::vector<std::string>& MainWindow::midiWindowNames() {
    static const std::vector<std::string> n = {"Main",        "Mixer",       "Tracker",   "Piano Roll", "Session",
                                               "Sequencer",   "Song",        "Master FX", "Track FX",   "Arpeggiator",
                                               "Modulation",  "Drum Kit",    "Patches",   "Digidrums",  "DMA - STE",
                                               "Sample Editor", "Slide Curve", "Computer Keyboard", "Polymetry",
                                               "Commands",    "Other"};
    return n;
}

namespace {
// The windows whose controls the MIDI map lists, with their names.
struct MidiRoot {
    const gemui::Widget* root;
    const char* name;
};
}  // namespace

std::string MainWindow::midiWindowOf(std::string_view id) const {
    if (id.substr(0, 4) == "cmd:" || id.substr(0, 5) == "menu:") return "Commands";
    const gemui::Widget* w = findById(id);
    if (!w) return id.substr(0, 3) == "mix" ? "Mixer" : "Other";  // a strip of the bank past the tracks
    const MidiRoot roots[] = {
        {&frame_, "Main"},          {&song_, "Song"},
        {&seq_, "Piano Roll"},      {&arrange_, "Sequencer"},
        {&tracker_, "Tracker"},     {&session_, "Session"},
        {&mix_, "Mixer"},           {&arp_, "Arpeggiator"},
        {&orn_, "Modulation"},      {&kit_, "Drum Kit"},
        {&lib_, "Patches"},         {&curveWin_, "Slide Curve"},
        {&kbdWin_, "Computer Keyboard"}, {&dma_, "DMA - STE"},
        {&digi_, "Digidrums"},      {&sampleEd_, "Sample Editor"},
        {&masterFx_, "Master FX"},  {&trackFx_, "Track FX"},
        {&stepTrackFx_, "Track FX"}, {&stepMasterFx_, "Master FX"},
        {&poly_, "Polymetry"},
    };
    for (const gemui::Widget* p = w; p; p = p->parent())
        for (const MidiRoot& r : roots)
            if (r.root == p) return r.name;
    return "Other";
}

void MainWindow::openMidiWindow(const std::string& id) {
    gemui::Widget* w = findById(id);
    if (!w || w->showing()) return;
    // Its window opened if it was closed (the main window is always there).
    for (gemui::Widget* p = w->parent(); p; p = p->parent())
        if (auto* f = dynamic_cast<gemui::FloatWindow*>(p); f && f != &midiWin_) {
            if (!f->isOpen()) showWindow(f);
            break;
        }
}

void MainWindow::showMidiTarget(const std::string& id) {
    if (!findById(id)) return;
    openMidiWindow(id);
    midiShow_ = id;
    midiShowUntil_ = nowMs_ + 2000;
    repaint();
}

std::string MainWindow::midiTip(const gemui::Widget& w) const {
    if (w.id().empty()) return {};
    std::string out;
    for (const plugin::MidiBinding& b : midiActive_) {
        if (b.id != w.id()) continue;
        out += out.empty() ? "\nMIDI: " : ", ";
        out += plugin::midiKeyText(b.key);
        if (b.channel) out += " ch " + std::to_string(b.channel);
    }
    return out;
}

int MainWindow::bankTrack(std::string_view id, std::string& prefix) const {
    const size_t at = id.find('@');
    if (at == std::string_view::npos || id.substr(0, 3) != "mix") return -1;
    int n = -1;
    const char* b = id.data() + at + 1;
    // "@fn": column n of the grid's frame; "@n": strip n of the Mixer's bank; "@c": the current
    // track (the generic keyboard's fader).
    if (id.substr(at + 1) == "c") {
        prefix.assign(id.substr(0, at));
        return cur_ >= 0 && cur_ < voices() ? cur_ : -1;
    }
    const bool frame = b < id.data() + id.size() && *b == 'f';
    if (frame) ++b;
    if (const auto [end, ec] = std::from_chars(b, id.data() + id.size(), n); ec != std::errc() || end != id.data() + id.size() ||
                                                                       n < 0 || n >= 64)
        return -1;
    prefix.assign(id.substr(0, at));
    // The controller's own bank: its tracks before its Master fader(s).
    if (const int w = frame ? 0 : session_.ownBankWidth(); w > 0 && n >= w) return -1;
    const int t = frame ? session_.frameTrack(n) : surface_.firstTrack() + n;
    return t >= 0 && t < voices() ? t : -1;
}

std::string MainWindow::bankId(std::string_view id) const {
    std::string prefix;
    const int t = bankTrack(id, prefix);
    if (t >= 0) return prefix + std::to_string(t);
    // The rightmost fader(s) the Master's (Indus, 13/12/2026 23:55, « S'il n'y a pas de slider dédié pour le
    // master sur un contrôleur, il faut que ce soit toujours le plus à droite qui gère le master en mono ou les 2 les
    // plus à droite pour un master en Stéréo »).
    const size_t at = id.find('@');
    if (prefix != "mixFad" || at == std::string_view::npos || id.substr(at + 1, 1) == "f" || id.substr(at + 1) == "c")
        return {};
    const int w = session_.ownBankWidth(), mc = session_.ownMasterCols();
    const int n = std::atoi(std::string(id.substr(at + 1)).c_str());
    if (w <= 0 || mc <= 0 || n < w || n >= w + mc) return {};
    // Linked, the left one alone, the side a mono Master plays (Indus, 27/12/2026 21:05): the right one free.
    if (n > w && iv(plugin::Global::MasterLink) != 0) return {};
    return n == w ? "mixMaster" : "mixMaster2";
}

bool MainWindow::bankPress(std::string_view id) {
    // By the controller's own bank, or by 8; by one track (the Launch Control XL 3's Page).
    const int by = session_.ownBankWidth() > 0 ? session_.ownBankWidth() : 8;
    if (id == "cmd:mixBankLeft") moveMixBank(-by);
    else if (id == "cmd:mixBankRight") moveMixBank(by);
    else if (id == "cmd:mixTrackLeft") moveMixBank(-1);
    else if (id == "cmd:mixTrackRight") moveMixBank(1);
    else if (id == "cmd:mixModeMute") mixMode_ = MixMode::Mute;
    else if (id == "cmd:mixModeSolo") mixMode_ = MixMode::Solo;
    else if (id == "cmd:mixModeArm") mixMode_ = MixMode::Arm;
    else if (id == "cmd:mixModeSelect") mixMode_ = MixMode::Select;
    else {
        std::string prefix;
        const int t = bankTrack(id, prefix);
        if (prefix != "mixTrk" && prefix != "mixArm" && prefix != "mixSel") return false;
        if (t < 0) return true;
        if (prefix == "mixTrk" && (mixMode_ == MixMode::Mute || mixMode_ == MixMode::Solo))
            mix_.toggle(t, mixMode_ == MixMode::Mute ? plugin::Track::Mute : plugin::Track::Solo);
        else focusTrack(t);  // Arm: the track the notes played record into, as the Session's Arm
        return true;
    }
    for (plugin::MidiFollow& f : midiFollow_) f.sent = -1;  // the lights of the new bank or mode
    return true;
}

std::optional<bool> MainWindow::bankLight(std::string_view id) const {
    if (id == "cmd:mixModeMute") return mixMode_ == MixMode::Mute;
    if (id == "cmd:mixModeSolo") return mixMode_ == MixMode::Solo;
    if (id == "cmd:mixModeArm") return mixMode_ == MixMode::Arm;
    if (id == "cmd:mixModeSelect") return mixMode_ == MixMode::Select;
    std::string prefix;
    const int t = bankTrack(id, prefix);
    if (prefix != "mixTrk" && prefix != "mixArm" && prefix != "mixSel") return std::nullopt;
    if (t < 0) return false;
    if (prefix == "mixTrk" && mixMode_ == MixMode::Mute) return iv(t, plugin::Track::Mute) == 0;  // lit when heard
    if (prefix == "mixTrk" && mixMode_ == MixMode::Solo) return iv(t, plugin::Track::Solo) != 0;
    return t == cur_;
}

void MainWindow::moveMixBank(int by) {
    const int first = std::clamp(surface_.firstTrack() + by, 0, std::max(0, voices() - 1));
    surface_.setBank(first);
    const int w = session_.mixFrame().first;
    mix_.reveal(std::min(first + std::max(w, 1) - 1, voices() - 1));
    mix_.reveal(first);
    mix_.repaint();
}

void MainWindow::setTempo(double bpm) { seq_.setTempo(bpm); }

gemui::Widget* MainWindow::findById(std::string_view id) const {
    if (id.substr(0, 5) == "knob@") return findById(knobTarget(id));  // a knob of the page
    // A strip of the controllers' bank: the control of its track.
    if (id.find('@') != std::string_view::npos) {
        const std::string r = bankId(id);
        return r.empty() ? nullptr : findById(r);
    }
    // First element of the page that carries this id ($() of the prototype): the main window, then the floating windows
    // in page order (the Song before the Piano Roll: trPlay, trRec, trLoop).
    // An index of the whole walk, made again when a widget tree changed: the first of each id is kept.
    if (id.empty()) return nullptr;
    if (idGeneration_ != gemui::Widget::treeGeneration()) {
        idIndex_.clear();
        std::function<void(const gemui::Widget&)> walk = [&](const gemui::Widget& w) {
            if (!w.id().empty()) idIndex_.try_emplace(w.id(), const_cast<gemui::Widget*>(&w));
            for (const gemui::Widget* c : w.children()) walk(*c);
        };
        for (const gemui::Widget* root : std::initializer_list<const gemui::Widget*>{
                 &frame_, &song_, &seq_, &mix_, &arp_, &orn_, &kit_, &lib_, &curveWin_, &kbdWin_, &dma_,
                 &digi_, &sampleEd_, &masterFx_, &trackFx_, &stepTrackFx_, &stepMasterFx_, &session_, &poly_,
                 &tracker_})  // the Tracker last
            walk(*root);
        idGeneration_ = gemui::Widget::treeGeneration();
    }
    const auto it = idIndex_.find(id);
    return it == idIndex_.end() ? nullptr : it->second;
}

// ------------------------------------------------------------------------------------------ drawing, keyboard
// The desktop's background and icons, its size (compact views, full screen, Settings > Desktop), and keyDown(): the
// shortcuts, then the keys that play.

void MainWindow::paint(gemui::Painter& p) {
    // The captures of the HTML prototype (gemshot) keep its green desktop, whatever the Color mode.
    const bool mono = monoDesk_ && !gemui::prototypeLook();
    p.tile(bounds(), mono ? gemui::tiles::desktopMono() : gemui::tiles::desktop(), {0, 0});
}

// Drawn after the children: the outline of a desktop icon being dragged stays visible over the windows.
void MainWindow::paintOver(gemui::Painter& p) {
    for (const gemui::DeskIcon& i : deskIcons_) i.paintDrag(p);
    for (const gemui::DeskIcon& i : projectIcons_) i.paintDrag(p);  // the project icons' outline too
    shortcuts_.paintDrag(p);  // and the shortcuts'
    paintMidiMarks(p);
}

// On an invisible grid of cells (thirteenth DAW test, item 167), each an icon and the gap of 16 px between two
// icons, from the top-left corner of the desktop below the menu bar, as on the TOS desktop (Indus, 03/11/2026 07:57):
// A and B side by side in the first row (A above B until the desktop grew), the trash in the last
// cell at the bottom right (tenth DAW test, item 124), the gap of a cell from the right edge and 21 px from the bottom
// one on the default desktop (its height is rounded up to a multiple of 8).
gemui::Rect MainWindow::deskArea() const {
    const int top = gemui::MenuBar::height();
    return {0, top, deskW_, deskH_ - top};
}

// Home cells of the three desktop icons: A and B in the first row from the left, the trash in the last cell.
std::array<gemui::Point, 3> MainWindow::deskHomes() const {
    constexpr int kCellW = gemui::DeskIcon::kCellW, kCellH = gemui::DeskIcon::kCellH;
    static_assert(kCellW + gemui::DeskIcon::kW <= kWinX,
                  "A and B fit side by side at the left of the main window on the default desktop");
    static_assert(kWidth / kCellW == kDefaultColumns && (kHeight - gemui::MenuBar::kGemHeight) / kCellH == kDefaultRows,
                  "the default desktop is kDefaultColumns cells across and kDefaultRows down");
    const int top = gemui::MenuBar::height();
    const int lastRow = (deskH_ - top - gemui::DeskIcon::kH) / kCellH;
    const int lastCol = (deskW_ - gemui::DeskIcon::kW) / kCellW;
    return {{{0, top}, {kCellW, top}, {lastCol * kCellW, top + lastRow * kCellH}}};
}

void MainWindow::saveDeskIcons() {
    std::string v;
    for (const gemui::DeskIcon& d : deskIcons_)
        v += (v.empty() ? "" : ",") + std::to_string(d.bounds().x) + "," + std::to_string(d.bounds().y);
    host_.setPreference("deskIconPlaces", v);
}

void MainWindow::buildDeskIcons() {
    // At their home places (deskHomes), or where they were dragged.
    const int top = gemui::MenuBar::height();
    const gemui::Point grid{0, top};
    const std::array<gemui::Point, 3> home = deskHomes();
    std::array<gemui::Point, 3> at = home;
    // "deskIconPlaces" preference: "xA,yA,xB,yB,xT,yT" in desktop pixels; anything else keeps the home places, and a
    // place outside the area below the menu bar is brought back inside it. The places saved before are not read, so
    // that every desktop starts again with A at the top left and B at its right (Indus, 03/11/2026 21:08): those
    // of the former grid ("deskIcons", cells of the icon's size from the main window's top) and those of the test
    // builds ("desktopIcons").
    // Read with from_chars: a number too large for an int in a settings file edited by hand is refused (sscanf's %d
    // made it undefined behaviour).
    std::array<int, 6> xy{};
    const std::string pref = host_.preference("deskIconPlaces", "");
    const char* p = pref.data();
    const char* const end = p + pref.size();
    bool ok = true;
    for (size_t k = 0; ok && k < xy.size(); ++k) {
        if (k > 0) ok = p < end && *p++ == ',';
        while (ok && p < end && *p == ' ') ++p;
        const auto [next, ec] = std::from_chars(p, end, xy[k]);
        ok = ok && ec == std::errc();
        p = next;
    }
    // The places of the preference are brought to their nearest cell (free places in older versions); two icons in one cell:
    // the home places.
    const gemui::Rect area = deskArea();
    for (size_t k = 0; ok && k < at.size(); ++k) {
        gemui::DeskIcon& i = deskIcons_[k];
        i.setLimits(area);
        i.setGrid(grid);
        at[k] = i.snapped({xy[2 * k], xy[2 * k + 1]});
    }
    if (at[0] == at[1] || at[0] == at[2] || at[1] == at[2]) at = home;
    for (size_t k = 0; k < deskIcons_.size(); ++k) {
        gemui::DeskIcon& i = deskIcons_[k];
        add(i);
        i.setBounds({at[k].x, at[k].y, gemui::DeskIcon::kW, gemui::DeskIcon::kH});
        i.setLimits(area);
        i.setGrid(grid);
        // A cell that another icon holds refuses the drop, a project's icon too (review 22/11/2026, R67).
        i.canLand = [this, k](gemui::Point to) {
            for (size_t j = 0; j < deskIcons_.size(); ++j)
                if (j != k && deskIcons_[j].bounds().x == to.x && deskIcons_[j].bounds().y == to.y) return false;
            for (const gemui::DeskIcon& d : projectIcons_)
                if (d.visible() && d.bounds().x == to.x && d.bounds().y == to.y) return false;
            return !shortcuts_.holds(to);  // nor a shortcut's
        };
        if (k < 2) {
            i.setPicture(&icons::kFloppy.bitmap(), &icons::kFloppyMask.bitmap());
            i.setLetter(char('A' + k), icons::kFloppyLetterX, icons::kFloppyLetterY);
            // Colour icons later, from Indus (15/11/2026 16:41): monochrome on white for now (setTint).
        } else {
            i.setPicture(&icons::kTrash.bitmap(), &icons::kTrashMask.bitmap());
            // A click on the trash is File > New, with its confirmation (thirteenth DAW test, item 168).
            i.onClick = [this] { newProject(); };
        }
        i.onMoved = [this](gemui::Point) { saveDeskIcons(); };
    }
    nameDeskIcons();
}

bool MainWindow::compactPlayer() const { return (player() && PlayerPanel::compactOn(host_)) || compactSynth(); }

// The Session's grid follows Audio/MIDI settings (Indus, 10/12/2026 02:08, his pick of the two). An input turned
// on there while the grid holds another port takes the grid's place, if it is a grid controller (one of the
// controllers' files, with a grid); the port the grid held is given back to the instrument (GridPort::close turns its
// input on again). The grid's own input turned off there releases the grid, its input left off. No grid open: the
// input is the instrument's, as before (a keyboard with an output does not become a grid).
void MainWindow::gridFollowInput(const std::string& name, bool on) {
    const std::string held = session_.gridPort();
    if (held.empty() || name.empty()) return;
    if (!on) {
        if (name != held) return;
        session_.openController("");
        host_.setPreference("gridPort", "");
        return;
    }
    if (name == held) return;
    const auto ports = host_.gridPorts();
    if (std::find(ports.begin(), ports.end(), name) == ports.end()) return;
    // A grid controller only (a file of controllers.json with a grid): a keyboard turned on stays the instrument's.
    if (const plugin::ControllerDef* c = plugin::controllerForPort(controllers(), name); !c || !c->grid) return;
    if (session_.openController(name)) host_.setPreference("gridPort", name);
}

bool MainWindow::compactSynth() const {
    return synth() && !player() && host_.preference(kSynthCompactPref, host_.synthApp() ? "1" : "0") == "1";
}

void MainWindow::toggleCompactSynth() {
    if (!compactSynth() && host_.fullScreen()) host_.setFullScreen(false);  // as the Player view's Compact
    host_.setPreference(kSynthCompactPref, compactSynth() ? "0" : "1");
    fitDesk();
}

gemui::Point MainWindow::wantedDesk() const {
    if (!compactPlayer()) {
        // Full screen: the desktop the host measured on the screen.
        if (const std::array<int, 2> f = host_.fullScreenDesk(); host_.fullScreen() && f[0] > 0 && f[1] > 0)
            return {f[0], f[1]};
        return {widthFor(preferredColumns(host_)), heightFor(preferredRows(host_))};
    }
    // The main window and a margin under the menu bar, the height a multiple of 8 as the others.
    int h = gemui::MenuBar::height() + (stretched_ ? natFrame_.h : frame_.bounds().h);
    // A window larger than that open on it (Master FX, Track FX, Modulation...): the desktop grows to hold it while
    // it is open, compact again once it closes (Indus, 04/12/2026 21:58-22:00).
    const bool mini = player() && PlayerPanel::viewOf(host_) == 2;
    int w = mini ? PlayerPanel::kMiniDeskW : kCompactW;
    bool open = false;
    if (mini) {
        // Mini: a box or a window open on the strip (review of 24/12/2026, B2 and B3), the room it needs while it is
        // open (Indus, 25/12/2026 18:25; the screen's height at most, below).
        PlayerPanel::miniRoom(*this, desk_, w, h, open);
    } else {
        for (const gemui::Widget* c : children())
            if (const auto* f = dynamic_cast<const gemui::FloatWindow*>(c); f && f->visible()) {
                w = std::max(w, (f->bounds().w + 7) / 8 * 8);
                h = std::max(h, gemui::MenuBar::height() + f->bounds().h);
            }
    }
    h = (h + 7) / 8 * 8;
    // No taller than the screen holds (Indus, 06/12/2026 18:43): a window taller than that is cut, with a
    // scroll bar (the Modulation window with its LFO and every row went past the screen).
    if (const int screen = host_.screenDeskHeight() / 8 * 8; screen > 0) {
        const int main = (gemui::MenuBar::height() + (stretched_ ? natFrame_.h : frame_.bounds().h) + 7) / 8 * 8;
        h = std::min(h, std::max(screen, main));
    }
    return {w, h};
}

int MainWindow::windowRoom() const {
    if (!compactDesk_) return deskH_ - gemui::MenuBar::height();
    const int screen = host_.screenDeskHeight() / 8 * 8;
    return screen > 0 ? std::max(deskH_, screen) - gemui::MenuBar::height() : 1 << 20;
}

// Full screen left (Indus, 23/12/2026 16:58, 👍 on the proposal): the compact view it came from back, and the
// window where it was; kept in the settings ("fullFrom": player, synth or none; "fullPlace": "x,y"), so that a full
// screen kept from the last session goes back there too.
void MainWindow::toggleFullScreen() {
    const bool on = !host_.fullScreen();
    if (on && host_.canFullScreen()) {
        // Not when the last session's full screen comes back (its "fullScreen" still on): what it came from is kept.
        if (host_.preference("fullScreen", "0") != "1") {
            host_.setPreference("fullFrom", compactSynth()                         ? "synth"
                                            : PlayerPanel::viewOf(host_) == 2 ? "mini"  // review 24/12, B1
                                            : compactPlayer()                  ? "player"
                                                                               : "");
            host_.setPreference("fullPlace", host_.windowPlace());
        }
        // Full screen from the compact view: the full view first (the compact one keeps its small window).
        if (compactPlayer()) {
            if (compactSynth()) host_.setPreference(kSynthCompactPref, "0");
            else playerView_.toggleCompact();
        }
    }
    const bool was = host_.fullScreen();
    host_.setFullScreen(on);
    if (was && !host_.fullScreen()) {
        const std::string from = host_.preference("fullFrom", "");
        host_.setPreference("fullFrom", "");
        if (from == "synth" && synth() && !player()) host_.setPreference(kSynthCompactPref, "1");
        if (from == "player" && player() && !PlayerPanel::compactOn(host_)) host_.setPreference("playerCompact", "1");
        if (from == "mini" && player()) {
            // Mini again (review of 24/12/2026), its full box still going back to the view it came from.
            const std::string before = host_.preference("playerMiniFrom", "1");
            playerView_.setViewOf(2);
            host_.setPreference("playerMiniFrom", before);
            if (const std::string place = host_.preference("fullPlace", ""); !place.empty()) host_.setWindowPlace(place);
            return;
        }
        fitDesk();
        if (const std::string place = host_.preference("fullPlace", ""); !place.empty()) host_.setWindowPlace(place);
        return;
    }
    fitDesk();  // the host's desktop on the screen, or the one of Settings again
}

// Options > Zoom: the host's zoom of the mode shown; in full screen the desktop fills the screen again.
void MainWindow::setZoom(int percent) {
    host_.setZoom(percent);
    if (host_.fullScreen()) fitDesk();
}

bool MainWindow::zoomFits(int percent) const {
    const std::array<int, 2> d = host_.fullScreenDeskAt(percent);
    if (d[0] <= 0 || d[1] <= 0) return true;
    const gemui::Rect& f = stretched_ ? natFrame_ : frame_.bounds();
    return d[0] >= f.w && d[1] >= gemui::MenuBar::height() + f.h;
}

// The zoom chosen no longer held on this screen (another screen, a smaller resolution): the largest that is.
void MainWindow::fitZoom() {
    if (!host_.fullScreen() || compactPlayer()) return;
    const int now = host_.zoom();
    if (now <= 0 || zoomFits(now)) return;
    for (int p = std::min(now, 200) / 25 * 25; p >= 50; p -= 25)
        if (p < now && zoomFits(p)) {
            setZoom(p);
            return;
        }
}

void MainWindow::fitDesk() {
    // Full screen shows the full view, as F11 from the compact one: the Player view (compact by default)
    // or the compact Synth view chosen in full screen stayed a small desktop in the corner of the screen, its window
    // not movable (Indus, 19/11/2026 21:49).
    if (host_.fullScreen() && compactPlayer()) {
        host_.setPreference("fullFrom", compactSynth()                         ? "synth"
                                        : PlayerPanel::viewOf(host_) == 2 ? "mini"
                                                                           : "player");  // back to it after
        if (!compactSynth()) {
            playerView_.toggleCompact();  // compact off, full screen kept; it fits the desktop again
            return;
        }
        host_.setPreference(kSynthCompactPref, "0");
    }
    unstretchMain();
    if (const gemui::Point d = wantedDesk(); d.x != deskW_ || d.y != deskH_ || compactPlayer() != compactDesk_)
        resizeDesktop(d.x, d.y);
    if (compactDesk_) {
        moveMainTo((deskW_ - frame_.bounds().w) / 2, gemui::MenuBar::height());  // the Mini window narrower
        stretchMain();
        if (player() && PlayerPanel::viewOf(host_) == 2) PlayerPanel::centreOnMini(*this, deskW_, deskH_);
    }
    settings_.refresh();  // Desktop columns and rows greyed in the compact Player view
    fitZoom();
}

// No band of desktop around the main window in the compact Player view: the frame from the left edge to the
// right one and from the menu bar to the bottom (the desktop's height rounded to 8 px), the title bar as wide
// as the frame; the content keeps its places.
void MainWindow::stretchMain() {
    if (stretched_) return;
    natFrame_ = frame_.bounds();
    natTitle_ = title_.bounds();
    stretched_ = true;
    const int top = gemui::MenuBar::height();
    frame_.setBounds({0, top, deskW_, deskH_ - top});
    title_.setBounds({gemui::WindowFrame::kInset, natTitle_.y, deskW_ - 2 * gemui::WindowFrame::kInset, natTitle_.h});
    repaint();
}

void MainWindow::unstretchMain() {
    if (!stretched_) return;
    stretched_ = false;
    frame_.setBounds(natFrame_);
    title_.setBounds(natTitle_);
    repaint();
}

void MainWindow::resizeDesktop(int width, int height) {
    unstretchMain();
    const bool centred = mainPlace().x == centredX();
    const bool wasCompact = compactDesk_;
    compactDesk_ = compactPlayer();
    const std::array<gemui::Point, 3> oldHome = deskHomes();
    deskW_ = width;
    deskH_ = height;
    desk_.resize(width, height);
    layoutProjectIcons();  // at the bottom of the desktop
    setBounds({0, 0, width, height});
    menu_.setBounds({0, 0, width, gemui::MenuBar::height()});
    menu_.layout();
    // The main window: centred again if it was, otherwise kept on the desktop; in the compact Player view,
    // centred under the menu bar, and back at its home height after it.
    const gemui::Point at = mainPlace();
    if (compactDesk_) moveMainTo(centredX(), gemui::MenuBar::height());
    else if (wasCompact) moveMainTo(centredX(), kWinY);
    else moveMainTo(centred ? centredX() : at.x, at.y);
    for (gemui::DeskIcon& i : deskIcons_) i.setVisible(!compactDesk_);
    if (compactDesk_ || wasCompact) {  // the icons kept where they were on the desktop
        // The open windows kept on it; those the Player view hid keep their places.
        for (gemui::Widget* w : children())
            if (auto* f = dynamic_cast<gemui::FloatWindow*>(w); f && f->visible()) f->fitOnDesktop();
        help_.relayout();
        if (badge_.visible()) badge_.show(badge_.text(), deskH_);
        layoutShortcuts();
        repaint();
        return;
    }
    // The icons: an icon in the last column or row of the old desktop moves to that of the new one, then each is
    // brought to its nearest cell inside; two in one cell, the home places.
    const std::array<gemui::Point, 3> home = deskHomes();
    const gemui::Rect area = deskArea();
    std::array<gemui::Point, 3> to{};
    for (size_t k = 0; k < deskIcons_.size(); ++k) {
        gemui::DeskIcon& i = deskIcons_[k];
        gemui::Point p{i.bounds().x, i.bounds().y};
        if (p.x == oldHome[2].x) p.x = home[2].x;
        if (p.y == oldHome[2].y) p.y = home[2].y;
        i.setLimits(area);
        to[k] = i.snapped(p);
    }
    if (to[0] == to[1] || to[0] == to[2] || to[1] == to[2]) to = home;
    for (size_t k = 0; k < deskIcons_.size(); ++k)
        deskIcons_[k].setBounds({to[k].x, to[k].y, gemui::DeskIcon::kW, gemui::DeskIcon::kH});
    saveDeskIcons();
    // The floating windows stay on the desktop; the help window's height follows the desktop's.
    for (gemui::Widget* w : children())
        if (auto* f = dynamic_cast<gemui::FloatWindow*>(w)) f->fitOnDesktop();
    help_.relayout();
    if (badge_.visible()) badge_.show(badge_.text(), deskH_);
    layoutShortcuts();  // around the icons at their new places
    repaint();
}

void MainWindow::nameDeskIcons() {
    // Names of TOS (ninth DAW test, item 102), drawn in the interface language.
    for (size_t k = 0; k < deskIcons_.size(); ++k) deskIcons_[k].setName(k < 2 ? "FLOPPY DISK" : "TRASH");
}

// Keys that no dialogue box or focused widget took (Desktop::keyDown). Returns true when the key is used; StymEditor
// returns the result to JUCE, so that a key the editor does not use can reach the host.
bool MainWindow::keyDown(const gemui::KeyEvent& e) {
    // Order of the prototype's keydown handler.
    // c: the key in upper case, from the host's key code when it gives one (KeyEvent::code: the character the key
    // bears without Shift), so that Shift+1 still reads as 1; otherwise from the character typed.
    const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
    if (e.repeat) {
        // Auto-repeat: only the arrows, Delete and Backspace, grid open (REPEATABLE); the other repeated keys have no
        // effect (and do not go to the host).
        const bool repeatable = e.key == gemui::Key::Left || e.key == gemui::Key::Right || e.key == gemui::Key::Up ||
                                e.key == gemui::Key::Down || e.key == gemui::Key::Delete ||
                                e.key == gemui::Key::Backspace;
        if (!(repeatable && (seq_.isOpen() || tracker_.isOpen() || player())))  // the Player view's playlist too
            return e.key == gemui::Key::Character || e.key == gemui::Key::Escape || e.key == gemui::Key::Enter ||
                   repeatable;
    }
    armCur();  // a key prepares an undo step of the track, like a press
    // F11: full screen on or off, in every view.
    if (e.key == gemui::Key::Function && e.code == 11 && host_.canFullScreen()) {
        desk_.closePopups();
        toggleFullScreen();
        return true;
    }
    if (session_.checkKey(e)) return true;  // the check assistant: Space, Escape
    if (settings_.dialogKey(e)) return true;  // Enter: Cancel, the default button of Settings in front
    if (audio_.dialogKey(e)) return true;  // Enter: OK of Audio/MIDI settings in front
    // The Player view (Indus, 05/11/2026 02:24): the keys of its playlist and of its player first.
    if (player() && playerView_.key(e)) {
        desk_.closePopups();
        return true;
    }
    // A key that changes the Song, the current pattern or the focused track closes an open menu or value popup, as a
    // click elsewhere does: its entries were built for what the key changes (entry indices, track, pattern).
    if (song_.songKey(e)) {  // arrangement from the keyboard
        desk_.closePopups();
        return true;
    }
    // Space (Indus, 12/11/2026 18:24): the pattern, or the Song with its window in front; Shift: the pattern
    // from the cursor of the Tracker or the Piano Roll in front; Ctrl: the Song. Space again stops.
    if (!player() && e.key == gemui::Key::Character && e.ch == U' ' && !e.mods.alt) {
        // The Euclid box open: Space plays or stops its figure.
        if (!e.mods.ctrl && !e.mods.shift && seq_.euclidListenKey()) return true;
        const gemui::FloatWindow* top = gemui::FloatWindow::topmost(*this);
        int from = 0;
        if (e.mods.shift && top == &tracker_ && tracker_.isOpen()) from = tracker_.cursorRow() + 1;
        else if (e.mods.shift && top == &seq_ && seq_.isOpen()) from = host_.session().curStep + 1;
        desk_.closePopups();
        // Ctrl+Space with a selection in the Piano Roll in front: its steps in a loop.
        if (e.mods.ctrl && !e.mods.shift && top == &seq_ && seq_.isOpen() && seq_.playSelection()) return true;
        seq_.playKey(e.mods.ctrl || (!e.mods.shift && top == &song_ && song_.isOpen()), from,
                     e.mods.shift || e.mods.ctrl);
        return true;
    }
    // Tracker in front: its keys first. Its VOL slider open (right click): the digits and Enter are the
    // slider's, not values typed into the grid under it, which wrote each digit on a line of its own and closed it
    // (Indus, 02/12/2026).
    if (!player() && tracker_.isOpen() && gemui::FloatWindow::topmost(*this) == &tracker_ && desk_.topPopup() &&
        sliderPopupKey(*desk_.topPopup(), e))
        return true;
    if (!player() && tracker_.isOpen() && gemui::FloatWindow::topmost(*this) == &tracker_ && tracker_.key(e)) {
        desk_.closePopups();
        return true;
    }
    // The Sequencer window in front: its selection, the arrows, the clipboard of the Song.
    if (!player() && arrange_.isOpen() && gemui::FloatWindow::topmost(*this) == &arrange_ && arrange_.key(e)) {
        desk_.closePopups();
        return true;
    }
    // The Instruments window in front: its cursor, Enter, F2, Delete, Ctrl+C/V/D, the names typed.
    if (!player() && ins_.isOpen() && gemui::FloatWindow::topmost(*this) == &ins_ && ins_.key(e)) {
        desk_.closePopups();
        return true;
    }
    // The Patches window in front: its cursor, Enter, F2, Delete, Ctrl+D, Ctrl+Z (the library's last
    // change), the names typed.
    if (!player() && lib_.isOpen() && gemui::FloatWindow::topmost(*this) == &lib_ && lib_.key(e)) {
        desk_.closePopups();
        return true;
    }
    // The SAMPLE EDITOR in front: its clipboard, undo, Delete, Space, Home and End.
    if (!player() && sampleEd_.isOpen() && gemui::FloatWindow::topmost(*this) == &sampleEd_ && sampleEd_.key(e)) {
        desk_.closePopups();
        return true;
    }
    // The Session window in front: its cell selected, the scenes.
    if (!player() && session_.isOpen() && gemui::FloatWindow::topmost(*this) == &session_ && session_.key(e)) {
        desk_.closePopups();
        return true;
    }
    // The Modulation window in front: its selection's keys and its tracker view.
    if (!player() && orn_.frontKey(e)) {
        desk_.closePopups();
        return true;
    }
    // Piano Roll in front: the keys that act on the note under the cursor, or on the rectangular selection.
    const bool seqOpen = seq_.isOpen();
    const bool seqTop = seqOpen && gemui::FloatWindow::topmost(*this) == &seq_;
    if (seqTop && seq_.clipKey(e)) return true;  // ^A ^C ^X ^V
    if (seqTop && seq_.shortcutKey(e)) return true;  // Alt+Q/A, ^Up, ^Down
    if (seqTop && !seq_.hasRect() && !drumTrack() && seq_.noteKey(e)) return true;
    if (seqTop && seq_.hasRect() && seq_.rectKey(e)) return true;
    // Ctrl shortcuts: undo and redo, the windows (one the focused track does not use stays closed, like its greyed
    // menu entry), the generators (Shift + kFxKeys), Shortcuts, New and Quit; all but undo and redo close an
    // open menu first.
    if (e.mods.ctrl) {
        // Shift + ^ (Indus, 28/10/2026 02:08): ^C and ^V copy and paste in the grid. Before the windows:
        // Shift+^F picks FM Voice.
        for (int g = 0; g < ymengine::kGenerators && e.mods.shift && !player(); ++g)
            if (kFxKeys[size_t(g)] && c == kFxKeys[size_t(g)]) {
                desk_.closePopups();
                pickGenerator(g);
                return true;
            }
        // The letters the user gave the shortcuts (Settings > Keys): `d` is the letter by default of the
        // shortcut of `c`; a letter by default whose shortcut went to another letter does nothing.
        int d = c;
        if (const std::optional<Shortcut> s = keys_.of(char(c))) {
            d = shortcutSpecs()[size_t(*s)].key;
        } else {
            for (const ShortcutSpec& s : shortcutSpecs())
                if (s.key == c) d = 0;
        }
        // The Player view (Indus, 05/11/2026 02:14): the keys of the entries its menus hide do nothing.
        if (player() && (d == 'E' || d == 'M' || d == 'G' || d == 'P' || d == 'U' || d == 'J' || d == 'T' ||
                         d == 'K' || d == 'B' || d == 'R' || d == 'N' || d == 'H' || d == 'W'))
            return true;
        switch (d) {
        case 'Z':  // the Player view: its playlist
            if (e.mods.shift) player() ? playerView_.redo() : seq_.redo();
            else player() ? playerView_.undo() : seq_.undo();
            return true;
        case 'Y':
            player() ? playerView_.redo() : seq_.redo();
            return true;
        case 'E':
            desk_.closePopups();
            if (!synth()) seq_.show();  // the Synth view has no sequencer
            return true;
        case 'L':  // Tracker
            desk_.closePopups();
            if (!synth()) tracker_.show();
            return true;
        case 'H':  // Arrange
            desk_.closePopups();
            if (!synth()) arrange_.show();
            return true;
        case 'W':  // Session (Indus, 18/11/2026 07:18)
            desk_.closePopups();
            if (!synth()) session_.show();
            return true;
        case 'M':
            desk_.closePopups();
            if (!synth()) mix_.show();
            return true;
        case 'G':
            desk_.closePopups();
            if (!synth()) openSong();
            return true;
        case 'P': desk_.closePopups(); lib_.show(); return true;
        case 'U':  // Master FX, not in Authentic 3ch and Multi-PSG
            desk_.closePopups();
            if (!mode3()) masterFx_.show();
            return true;
        case 'J': desk_.closePopups(); trackFx_.show(); return true;   // Track FX
        case 'O': desk_.closePopups(); sampleEd_.show(); return true;  // SAMPLE EDITOR
        case 'T': desk_.closePopups(); ins_.show(); return true;
        case 'K':
            desk_.closePopups();
            if (chipdrumTrack()) kit_.show();  // as the Edit > Drum kit entry did (gone)
            return true;
        case 'B':
            desk_.closePopups();
            if (!drumTrack()) arp_.show();  // not applicable to drums
            return true;
        case 'R':
            desk_.closePopups();
            if (!drumTrack()) orn_.show();  // not applicable to drums
            return true;
        default: break;
        }
        switch (d) {
        case '/':
        case '?':
            desk_.closePopups();
            help_.show();  // openHelp
            return true;
        case 'N':
            desk_.closePopups();
            newProject();
            return true;
        case 'Q':
            desk_.closePopups();
            if (host_.standalone()) confirmQuit();
            return host_.standalone();
        default: return false;
        }
    }
    if (e.key == gemui::Key::Tab && !e.mods.ctrl && !e.mods.alt) return cycleWindows(e.mods.shift);
    if (e.key == gemui::Key::Escape) {
        // Menu open, otherwise the control armed by MIDI learn (Indus, 28/10/2026 10:25, disarmed, learn stays
        // on for another), otherwise the top window (one that Escape closes), otherwise panic (prototype).
        if (desk_.hasPopups()) desk_.closePopups();
        else if (learn_ && learnTarget_) disarmLearn();
        else if (gemui::FloatWindow* w = gemui::FloatWindow::topmost(*this, true)) w->requestClose();
        else if (host_.fullScreen()) toggleFullScreen();  // back to a window
        else panic();
        return true;
    }
    if (player()) return false;  // the keys of the other views do nothing there
    if (e.key == gemui::Key::Character && c >= '0' && c <= '9') {
        // Digits: Shift+1-4 chooses the bank, 1-8 the pattern (the physical key when the host gives it).
        const int n = c - '0';
        desk_.closePopups();
        if (e.mods.shift) {
            if (n >= 1 && n <= 4) seq_.pickBank(n - 1);
        } else if (n >= 1 && n <= 8) {
            seq_.pickPattern(n - 1);
        }
        return true;
    }
    if (arp_.tableKey(e)) return true;  // arpeggio table: window in front
    if (orn_.tableKey(e)) return true;  // Modulation table: window in front
    if (e.key == gemui::Key::Left || e.key == gemui::Key::Right) {
        // Grid open: the cursor; otherwise (or Shift): the channel.
        if (seqOpen && !e.mods.shift && seq_.cursorKey(e)) return true;
        const int n = voices();
        desk_.closePopups();
        focusTrack((cur_ + (e.key == gemui::Key::Right ? 1 : n - 1)) % n);
        return true;
    }
    if (seqOpen) {
        switch (e.key) {
        case gemui::Key::Up:
        case gemui::Key::Down:
        case gemui::Key::Enter:
        case gemui::Key::Delete:
        case gemui::Key::Backspace:
            if (seq_.cursorKey(e)) return true;
            break;
        default: break;
        }
    }
    // The DMA window in front: the keys that play notes play its chosen sample at their pitch.
    if (!player() && dma_.isOpen() && gemui::FloatWindow::topmost(*this) == &dma_ && dma_.key(e)) return true;
    // Numeric keypad (keyboard window open: direct octave), M, Z, X, then the keys that play (window open only),
    // according to the chosen layout.
    const KbdAction a = kbdAction(e, keyLayout());
    switch (a.kind) {
    case KbdAction::Kind::Numpad:
        if (!kbdWin_.isOpen()) return false;
        setBaseOctave(a.value);
        return true;
    case KbdAction::Kind::Metro: seq_.toggleMetro(); return true;
    case KbdAction::Kind::OctDown: setBaseOctave(std::max(0, baseOct_ - 1)); return true;
    case KbdAction::Kind::OctUp: setBaseOctave(std::min(9, baseOct_ + 1)); return true;
    case KbdAction::Kind::Note:
        if (!kbdWin_.isOpen()) return false;
        kbdWin_.notePressed(a.value);
        return true;
    case KbdAction::Kind::None: break;
    }
    return false;
}

void MainWindow::keyUp(const gemui::KeyEvent& e) {  // keyup
    kbdWin_.keyReleased(e);
    dma_.keyUp(e);  // the DMA window's preview at a note
}

void MainWindow::setModifiers(const gemui::Modifiers& m) { seq_.setAlt(m.alt); }

}  // namespace stym::pluginui

namespace stym::pluginui {

namespace {

// The number that names the content of a Cancel step, in two halves exact in a float.
uint64_t nextCancelId() {
    static uint64_t n = 0;  // message thread only
    return ++n;
}

void appendCancelId(std::vector<float>& params, uint64_t id) {
    params.push_back(float(id & 0xFFFFFFu));
    params.push_back(float((id >> 24) & 0xFFFFFFu));
}

// The parts of the non-automatable state of two Cancel steps (their parameters are compared through `params`).
bool sameCancelParts(const UndoEntry::CancelParts& a, const UndoEntry::CancelParts& b) {
    if (a.patches != b.patches || a.arps != b.arps || a.instruments != b.instruments || a.fx != b.fx ||
        a.slide != b.slide || a.arpDivision != b.arpDivision || a.kit != b.kit || a.stageOrder != b.stageOrder ||
        a.pitchBank != b.pitchBank || a.patterns.size() != b.patterns.size())
        return false;
    for (size_t i = 0; i < a.patterns.size(); ++i)
        if (a.patterns[i].first != b.patterns[i].first || !a.patterns[i].second.sameContent(b.patterns[i].second))
            return false;
    return true;
}

}  // namespace

// Cancel of a window with OK and Cancel (Indus, 18/11/2026, point 9). Then (Indus, 18/11/2026, the
// owner's choice on review item 15): Cancel pushes one undo step holding the state as it was just before it, so that
// Undo after a Cancel brings the cancelled changes back as a whole and never lands on one of the intermediate states
// the window's edits left in the history. The step holds what Cancel changed: the parameters whose value it set back,
// and the parts of the non-automatable state the windows put back (patches and arpeggios of the tracks, instruments,
// patterns, master effects, slide curve, arpeggio division, drum kit) that differ after it.
void MainWindow::putBack(const EditSnapshot& s, const PutBack& what) {
    if (!s.taken()) return;
    auto parts = std::make_shared<UndoEntry::CancelParts>();
    UndoEntry step;
    step.kind = UndoEntry::Kind::Mix;
    step.index = UndoEntry::kCancelStep;
    // The parameters Cancel sets back, and its part of the state worked out on a copy first: the step is pushed
    // before anything changes, so that what it holds (the step effects of an FX cell's pattern) is still referenced
    // by the history when the window's put back runs.
    std::vector<std::pair<int, float>> params;
    if (what.param)
        for (int i = 0; i < plugin::kParamCount; ++i) {
            const float back = (*s.values)[size_t(i)], now = host_.param(i);
            if (now == back || !what.param(i)) continue;
            params.emplace_back(i, back);
            parts->params.push_back(i);
            step.params.push_back(now);
        }
    if (what.extras) {
        // The state before Cancel is extras_ itself, unchanged until the put back below (no copy of it).
        const plugin::NonParamState& was = extras_;
        const auto post = std::make_unique<plugin::NonParamState>(extras_);
        what.extras(*post, *s.extras);
        const plugin::NonParamState& now = *post;
        for (int t = 0; t < plugin::kTracks; ++t) {
            if (!(was.tracks[size_t(t)].patch == now.tracks[size_t(t)].patch))
                parts->patches.emplace_back(t, was.tracks[size_t(t)].patch);
            if (!(was.tracks[size_t(t)].arp == now.tracks[size_t(t)].arp))
                parts->arps.emplace_back(t, was.tracks[size_t(t)].arp);
        }
        for (size_t k = 0; k < was.instruments.size() && k < now.instruments.size(); ++k)
            if (!(was.instruments[k] == now.instruments[k])) parts->instruments.emplace_back(int(k), was.instruments[k]);
        for (size_t k = 0; k < was.seq.patterns.size() && k < now.seq.patterns.size(); ++k)
            if (!was.seq.patterns[k].sameContent(now.seq.patterns[k]))
                parts->patterns.emplace_back(int(k), was.seq.patterns[k]);
        if (!(was.global.fx == now.global.fx)) parts->fx = was.global.fx;
        if (was.global.slideTable != now.global.slideTable) parts->slide = was.global.slideTable;
        if (was.global.arpDivision != now.global.arpDivision) parts->arpDivision = was.global.arpDivision;
        if (!(was.kit == now.kit)) parts->kit = was.kit;
        if (was.global.strip.order != now.global.strip.order) parts->stageOrder = was.global.strip.order;  // R31
        if (!(was.seq.pitchBank == now.seq.pitchBank)) parts->pitchBank = was.seq.pitchBank;
    }
    const bool changed = !parts->params.empty() || !parts->patches.empty() || !parts->arps.empty() ||
                         !parts->instruments.empty() || !parts->patterns.empty() || parts->fx || parts->slide ||
                         parts->arpDivision || parts->kit || parts->stageOrder || parts->pitchBank;
    if (changed) {
        appendCancelId(step.params, nextCancelId());
        step.cancel = std::move(parts);
        host_.session().undo.push(std::move(step));
    }
    // The parameters through host gestures, without set(): its pushCur would add a step of the focused track.
    for (const auto& [i, back] : params) {
        host_.beginGesture(i);
        host_.setParam(i, back);
        host_.endGesture(i);
        values_[size_t(i)] = host_.param(i);
    }
    if (what.extras) {
        const plugin::NonParamState& before = *s.extras;
        host_.editExtras([&](plugin::NonParamState& now) { what.extras(now, before); });
        pullExtras();
    }
    refresh();
}

// The Cancel step of the same parts as `e`, holding them as they are now: Undo keeps it on the Redo side, and
// it equals `e` (same content number) when nothing differs.
UndoEntry MainWindow::cancelEntryLike(const UndoEntry& e) const {
    UndoEntry u;
    u.kind = UndoEntry::Kind::Mix;
    u.index = UndoEntry::kCancelStep;
    if (!e.cancel) return u;
    const UndoEntry::CancelParts& c = *e.cancel;
    auto parts = std::make_shared<UndoEntry::CancelParts>();
    parts->params = c.params;
    for (const int i : c.params) u.params.push_back(host_.param(i));  // the project's, not the curves'
    for (const auto& p : c.patches) parts->patches.emplace_back(p.first, extras_.tracks[size_t(p.first)].patch);
    for (const auto& a : c.arps) parts->arps.emplace_back(a.first, extras_.tracks[size_t(a.first)].arp);
    for (const auto& i : c.instruments) parts->instruments.emplace_back(i.first, extras_.instruments[size_t(i.first)]);
    for (const auto& p : c.patterns) parts->patterns.emplace_back(p.first, extras_.seq.patterns[size_t(p.first)]);
    if (c.fx) parts->fx = extras_.global.fx;
    if (c.slide) parts->slide = extras_.global.slideTable;
    if (c.arpDivision) parts->arpDivision = extras_.global.arpDivision;
    if (c.kit) parts->kit = extras_.kit;
    if (c.stageOrder) parts->stageOrder = extras_.global.strip.order;
    if (c.pitchBank) parts->pitchBank = extras_.seq.pitchBank;
    if (sameCancelParts(*parts, c) && e.params.size() >= 2) {
        u.params.insert(u.params.end(), e.params.end() - 2, e.params.end());
        u.cancel = e.cancel;
    } else {
        appendCancelId(u.params, nextCancelId());
        u.cancel = std::move(parts);
    }
    return u;
}

void MainWindow::applyCancelEntry(const UndoEntry& e) {
    if (!e.cancel) return;
    const std::shared_ptr<const UndoEntry::CancelParts> c = e.cancel;
    for (size_t i = 0; i < c->params.size() && i < e.params.size(); ++i) {
        const int idx = c->params[i];
        if (host_.param(idx) == e.params[i]) continue;
        host_.beginGesture(idx);
        host_.setParam(idx, e.params[i]);
        host_.endGesture(idx);
        values_[size_t(idx)] = host_.param(idx);
    }
    host_.editExtras([&c](plugin::NonParamState& s) {
        for (const auto& p : c->patches) s.tracks[size_t(p.first)].patch = p.second;
        for (const auto& a : c->arps) s.tracks[size_t(a.first)].arp = a.second;
        for (const auto& i : c->instruments) s.instruments[size_t(i.first)] = i.second;
        for (const auto& p : c->patterns) s.seq.patterns[size_t(p.first)] = p.second;
        if (c->fx) s.global.fx = *c->fx;
        if (c->slide) s.global.slideTable = *c->slide;
        if (c->arpDivision) s.global.arpDivision = *c->arpDivision;
        if (c->kit) s.kit = *c->kit;
        if (c->stageOrder) s.global.strip.order = *c->stageOrder;
        if (c->pitchBank) s.seq.pitchBank = *c->pitchBank;
    });
    pullExtras();
    refresh();
}

}  // namespace stym::pluginui

namespace stym::pluginui {

// Freeze (Indus, 18/11/2026, point 5): the plan first (where the sample goes, or the alert that says why
// not), the render on the worker thread, then the plan again on the state as it is (it may have changed meanwhile),
// the memory of the Atari checked, and one undo step for the pattern, the slot, the instrument and the parameters.
void MainWindow::freezeTrack(int track) {
    auto refuse = [this, track](const std::string& why) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"Track " + std::to_string(track + 1) + " not frozen"}, {""}, {why}};
        gemui::Alert::open(desk_, std::move(spec));
    };
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    if (const plugin::FreezePlan p = plugin::planFreeze(values_, extras_, track); !p.error.empty()) {
        refuse(p.error);
        return;
    }
    auto v = std::make_shared<const plugin::ParamValues>(values_);
    auto x = std::make_shared<const plugin::NonParamState>(extras_);
    auto out = std::make_shared<std::optional<plugin::TrackRender>>();
    const auto rate = uint32_t(std::lround(ymengine::kDmaRateHz[size_t(plugin::kFreezeRate)]));
    // What was rendered: the pattern, the project (a tab, a project loaded) and the track's part of it. The
    // render goes nowhere else: Song playback may move the current pattern meanwhile, the user change the notes,
    // choose another pattern or another tab.
    const int pattern = extras_.seq.current;
    const uint64_t project = projectGen_;
    auto lane = std::make_shared<const ymseq::Lane>(extras_.seq.cur().lane(track));
    const int steps = extras_.seq.cur().steps;
    auto same = [this, pattern, project, lane, steps, track] {
        return projectGen_ == project && extras_.seq.current == pattern && extras_.seq.cur().steps == steps &&
               extras_.seq.cur().lane(track) == *lane;
    };
    static constexpr const char* kMoved = "The pattern changed while the track was being rendered.";
    startJob([v, x, out, track, rate](const std::atomic<bool>& cancel) {
                 *out = plugin::renderTrackPattern(*v, *x, track, rate, &cancel);
             },
             [this, out, track, refuse, same] {
                 if (!*out) return;  // cancelled
                 if (!same()) {
                     refuse(kMoved);
                     return;
                 }
                 const plugin::FreezePlan p = plugin::planFreeze(values_, extras_, track);
                 if (!p.error.empty()) {
                     refuse(p.error);
                     return;
                 }
                 auto r = std::make_shared<const plugin::TrackRender>(std::move(**out));
                 const auto next = std::make_unique<plugin::NonParamState>(extras_);  // R17: on the heap
                 plugin::applyFreeze(p, track, *r, *next);
                 confirmMemory(*next, plugin::voiceMode(values_), steMask() != 0, [this, p, r, track, refuse, same] {
                     // The memory box may have waited: the same check again, then the plan is still this state's.
                     if (!same()) {
                         refuse(kMoved);
                         return;
                     }
                     if (const plugin::FreezePlan q = plugin::planFreeze(values_, extras_, track);
                         !q.error.empty() || q.target != p.target || q.slot != p.slot || q.instrument != p.instrument) {
                         refuse(q.error.empty() ? kMoved : q.error);
                         return;
                     }
                     UndoEntry e;
                     e.kind = UndoEntry::Kind::Import;
                     e.index = extras_.seq.current + 1;
                     e.xm = true;
                     e.freeze = true;
                     e.slots = std::max(p.instrument, p.slot) + 1;
                     host_.session().undo.push(undoEntryLike(e));
                     host_.editExtras([&](plugin::NonParamState& s) { plugin::applyFreeze(p, track, *r, s); });
                     pullExtras();
                     auto gesture = [this](int idx, float val) {
                         if (host_.param(idx) == val) return;
                         host_.beginGesture(idx);
                         host_.setParam(idx, val);
                         host_.endGesture(idx);
                         values_[size_t(idx)] = host_.param(idx);
                     };
                     gesture(paramIndex(track, Track::Mute), 1.0f);
                     gesture(paramIndex(track, Track::MuteR), 1.0f);
                     if (p.switchOn) {
                         gesture(paramIndex(p.target, Track::On), 1.0f);
                         gesture(paramIndex(p.target, Track::Generator), float(int(ymengine::Generator::Dma)));
                     }
                     refresh();
                     gemui::Alert::Spec spec;
                     spec.icon = gemui::AlertIcon::Note;
                     spec.lines = {{"Track " + std::to_string(track + 1) + " frozen"},
                                   {""},
                                   {"Its part of the pattern plays as DMA sample " + std::to_string(p.slot + 1)},
                                   {"on track " + std::to_string(p.target + 1) + ", instrument " +
                                    std::to_string(p.instrument + 1) + "; the track is muted."},
                                   {"Undo puts everything back."}};
                     gemui::Alert::open(desk_, std::move(spec));
                 });
             });
}

// Drag and drop of Song entries between the windows that show the Song (Indus, 22/12/2026 03:26-03:29).
int MainWindow::songDragOver(gemui::Point at, const gemui::Widget* source) {
    // The window under the pointer, the one in front there.
    const gemui::Widget* under = nullptr;
    for (const gemui::Widget* w = desk_.widgetAt(at); w; w = w->parent())
        if (w == &song_ || w == &arrange_ || w == &tracker_ || w == &seq_ || w == &session_) {
            under = w;
            break;
        }
    if (under == source) under = nullptr;  // its own drag
    int drop = -1;
    if (under == &song_) drop = song_.dropIndexAt(at);
    else if (under == &arrange_) drop = arrange_.songDropAt(at);
    else if (under == &tracker_) drop = tracker_.order_.dropAt(at);
    else if (under == &seq_) drop = seq_.order_.dropAt(at);
    else if (under == &session_) drop = session_.songList_.dropAt(at);
    if (under && drop >= 0) const_cast<gemui::Widget*>(under)->toFront();
    song_.showDrop(under == &song_ ? drop : -1);
    arrange_.showSongDrop(under == &arrange_ ? drop : -1);
    tracker_.order_.showDrop(under == &tracker_ ? drop : -1);
    seq_.order_.showDrop(under == &seq_ ? drop : -1);
    session_.songList_.showDrop(under == &session_ ? drop : -1);
    return drop;
}

void MainWindow::songEntryMenu(int line, gemui::Box anchor, std::function<void()> jump) {
    using gemui::MenuItem;
    const int n = extras_.seq.song.size();
    if (line < 0 || line > n) return;
    std::vector<MenuItem> list;
    if (line == n) {  // after the last entry
        list = arrange_.insertItems(n - 1);
    } else {
        MenuItem j;
        j.label = "Jump to it";
        j.key = "Click";
        j.pick = std::move(jump);
        list.push_back(std::move(j));
        // New pattern, then the patterns to insert before or after it.
        for (MenuItem& it : arrange_.newPatternItems(line)) list.push_back(std::move(it));
        list.push_back(MenuItem::separatorItem());
        // The entry clicked alone: a selection left in the Song window would make its actions take other entries too
        // (review of 08/12/2026).
        song_.selectOnly(line);
        for (MenuItem& it : song_.entryItems(line)) list.push_back(std::move(it));
    }
    // The picks act only on the Song the menu was opened on (its indices would name other entries after a change).
    gemui::pickOnlyWhile(list, [this, snap = std::make_shared<const ymseq::Song>(extras_.seq.song)] {
        return extras_.seq.song == *snap;
    });
    gemui::MenuList::open(desk_, std::move(list), -1, anchor, false, line == n);
}

void MainWindow::newPatternAfterSelection() {
    const int n = extras_.seq.song.size();
    const ymseq::SongSel sel = extras_.seq.song.normalize(song_.selection());
    arrange_.newPattern(sel.empty() ? n - 1 : sel.back());
}

}  // namespace stym::pluginui
