// STYM2149 — pluginui: MIDI map window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/MidiMapWindow.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>

#include "gemui/Language.h"
#include "gemui/Menu.h"
#include "plugincore/Json.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Rect;

namespace {
constexpr double kPad = 8, kGap = 6;
constexpr const char* kTakeLabels[plugin::kMidiTakeovers] = {"Jump", "Pickup", "Scale"};
constexpr const char* kEncLabels[plugin::kMidiEncoders] = {"Absolute", "64 +/-", "2's comp.", "Sign"};

std::string percent(double v) { return std::to_string(int(std::lround(v * 100))); }

// The keys whose value can be relative (a 7-bit CC).
bool ccKey(std::string_view key) {
    int n = 0;
    return plugin::midiKeyKind(key, n) == 0;
}

}  // namespace

const std::vector<std::pair<std::string, std::string>>& MidiMapWindow::commands() {
    static const std::vector<std::pair<std::string, std::string>> c = {
        {"cmd:playStop", "Play/Stop"},           {"cmd:stop", "Stop"},
        {"cmd:record", "Record"},                {"cmd:nextPattern", "Next pattern"},
        {"cmd:prevPattern", "Previous pattern"}, {"cmd:nextTrack", "Next track"},
        {"cmd:prevTrack", "Previous track"},     {"cmd:undo", "Undo"},
        {"cmd:redo", "Redo"},                    {"cmd:panic", "Panic"},
        {"cmd:sessionLeft", "Session frame left"}, {"cmd:sessionRight", "Session frame right"},
        {"cmd:sessionUp", "Session frame up"},     {"cmd:sessionDown", "Session frame down"},
        {"cmd:mixBankLeft", "Mixer bank left"},   {"cmd:mixBankRight", "Mixer bank right"},
        {"cmd:frameWheel", "Wheel: red frame (Shift: rows)"},
        {"cmd:mixTrackLeft", "Mixer bank: one track left"},
        {"cmd:mixTrackRight", "Mixer bank: one track right"},
        {"cmd:mixModeMute", "Track buttons: mute"}, {"cmd:mixModeSolo", "Track buttons: solo"},
        {"cmd:mixModeArm", "Track buttons: arm"},   {"cmd:mixModeSelect", "Track buttons: select"},
        // the edition, without the mouse.
        {"cmd:cursorUp", "Cursor up"},             {"cmd:cursorDown", "Cursor down"},
        {"cmd:cursorLeft", "Cursor left"},         {"cmd:cursorRight", "Cursor right"},
        {"cmd:cursorPageUp", "Cursor page up"},    {"cmd:cursorPageDown", "Cursor page down"},
        {"cmd:stepRecord", "Step record"},         {"cmd:capture", "Capture MIDI"},
        {"cmd:nextWindow", "Next window"},         {"cmd:prevWindow", "Previous window"},
        {"cmd:metronome", "Metronome"},            {"cmd:loop", "Loop"},
        {"cmd:tapTempo", "Tap tempo"},             {"cmd:tempoUp", "Tempo +1"},
        {"cmd:tempoDown", "Tempo -1"},             {"cmd:quantize", "Quantize the clip"},
        {"cmd:duplicate", "Duplicate"},
        {"cmd:knobPage", "Knobs: next page"},     {"cmd:knobPagePrev", "Knobs: previous page"},
        {"cmd:noteRepeat", "Note repeat"},        {"cmd:noteRepeatRate", "Note repeat: next rate"},
        {"cmd:modeTracker", "Grid: Tracker"},     {"cmd:modePianoRoll", "Grid: Piano Roll / keyboard"},
        {"cmd:modeDrums", "Grid: drums 4 x 4"},   {"cmd:modeSession", "Grid: Session"},
        {"cmd:modeSequencer", "Grid: Sequencer"}, {"cmd:songMode", "Song mode"},
        {"cmd:instruments", "Instruments window"},
        {"cmd:modeKeys", "Grid: note mode"},      {"cmd:mixerWindow", "Mixer window"},
        {"cmd:modeChords", "Grid: chords"},       {"cmd:fixedLength", "Fixed length on/off"},
        {"cmd:fixedLengthNext", "Fixed length: next"},
        {"cmd:nextProject", "Next project"},      {"cmd:prevProject", "Previous project"},
        {"cmd:save", "Save"},
        {"cmd:emptyPattern", "New pattern"},      {"cmd:clonePattern", "Clone pattern"},
        {"cmd:nextInstrument", "Next instrument"}, {"cmd:prevInstrument", "Previous instrument"},
        {"cmd:pause", "Pause"},                   {"cmd:bankPrev", "Previous bank"},
        {"cmd:bankNext", "Next bank"},
    };
    return c;
}

std::string MidiMapWindow::controlText(std::string_view id) {
    if (id.substr(0, 4) == "cmd:")
        for (const auto& [k, label] : commands())
            if (k == id) return label;
    if (id.substr(0, 5) == "menu:") {
        // "menu:<title>/<entry>[/<entry>]": the entries joined by " > ".
        std::string s(id.substr(5));
        const size_t slash = s.find('/');
        std::string out = "Menu";
        if (slash == std::string::npos) return out;
        s = s.substr(slash + 1);
        size_t p = 0;
        while ((p = s.find('/')) != std::string::npos) {
            out += " " + s.substr(0, p) + " >";
            s = s.substr(p + 1);
        }
        return out + " " + s;
    }
    return std::string(id);
}

MidiMapWindow::MidiMapWindow(MainWindow& main) : m_(main) {
    build();
    place({double(kX), double(kY), 600, 400});
}

void MidiMapWindow::build() {
    setTitle("MIDI MAP");
    learn_.setId("midiLearnBtn");
    learn_.setTip("MIDI learn: click a control (or pick a menu entry), then move a knob or press a pad");
    learn_.onClick = [this] { m_.setMidiLearn(!m_.midiLearn()); };
    clear_.setId("midiMapClear");
    clear_.setTip("Remove every binding of the map shown");
    clear_.onClick = [this] { m_.clearMidiMap(); };
    stack_.setId("midiStack");
    stack_.setTip("Checked: a message learned again adds its control (a macro) instead of replacing the other one");
    stack_.onChange = [this](bool on) { m_.host_.setPreference("midiStack", on ? "1" : "0"); };
    marks_.setId("midiMarks");
    marks_.setTip("Checked: the learned controls keep their mark outside MIDI learn too");
    marks_.onChange = [this](bool on) {
        m_.host_.setPreference("midiMarks", on ? "1" : "0");
        m_.repaint();
    };
    learnCh_.setId("midiLearnCh");
    learnCh_.setTip("Checked: a binding learned keeps the channel it was heard on; otherwise it hears every channel");
    learnCh_.onChange = [this](bool on) { m_.host_.setPreference("midiLearnChannel", on ? "1" : "0"); };
    map_.setPopup(true);
    map_.setId("midiMapShown");
    map_.setTip("The map shown and learned into: yours, shared by every project, or this project's own");
    map_.onClick = [this] { mapMenu(); };
    first_.setPopup(true);
    first_.setId("midiFirst");
    first_.setTip("The map that wins when both have the same message and channel (kept with the project)");
    first_.onClick = [this] { firstMenu(); };
    presets_.setPopup(true);
    presets_.setId("midiPresets");
    presets_.setTip("Presets of controllers: load one into the map shown, or keep the map shown as one");
    presets_.onClick = [this] { presetsMenu(); };
    command_.setPopup(true);
    command_.setId("midiCommand");
    command_.setTip("Learn a command (Play/Stop, Record, next pattern...): pick it, then press a pad");
    command_.onClick = [this] { commandMenu(); };
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&learn_, &clear_, &stack_, &marks_, &learnCh_, &labMap_, &map_,
                                                                   &labFirst_, &first_, &presets_, &command_})
        add(*w);
    // Map by (Indus, 27/12/2026 08:56): Window or Controller, and the one shown.
    byWin_.setRadioLook(true);
    byWin_.setId("midiByWindow");
    byWin_.setTip("The controls of one window, with the port each one is heard on");
    byWin_.onClick = [this] { setByController(false); };
    byCtl_.setRadioLook(true);
    byCtl_.setId("midiByController");
    byCtl_.setTip("What one controller does, with the window of each control");
    byCtl_.onClick = [this] { setByController(true); };
    byList_.setPopup(true);
    byList_.setRaw(true);
    byList_.setElide(true);
    byList_.setId("midiByList");
    byList_.setTip("The window or the controller shown");
    byList_.onClick = [this] { byListMenu(); };
    showAll_.setId("midiShowAll");
    showAll_.setTip("Every control of the list framed in green at once, its windows opened (the controllers' lines "
                    "dotted)");
    showAll_.onChange = [this](bool on) { setShowAll(on); };
    copy_.setId("midiCopyGlobal");
    copy_.setTip("Every line of the controller shown copied into your map (Global), where you can change them");
    copy_.onClick = [this] { copyToGlobal(); };
    portLab_.setId("midiPortShown");
    portLab_.setRaw(false);  // "Port: {1}" translated
    note_.setId("midiNote");
    note_.setDim(true);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labBy_, &byWin_, &byCtl_, &byList_, &showAll_, &copy_, &portLab_,
                                                                   &note_, &hPlace_})
        add(*w);
    for (gemui::Label* l : {&hKey_, &hCh_, &hControl_, &hRange_, &hInv_, &hTake_, &hEnc_, &hMode_, &hFb_}) {
        add(*l);  // in the 8x8 font (Indus, 19/11/2026 06:19), no longer the small one
    }
    for (int r = 0; r < kRows; ++r) {
        Row& w = rows_[size_t(r)];
        const std::string n = std::to_string(r);
        w.key.setId("midiKey" + n);
        w.key.setRaw(true);
        w.key.setTip("The message: click, then move a knob or press a pad to learn it again");
        w.key.onClick = [this, r] { m_.relearnBinding(bindingAt(r)); };
        w.ch.setPopup(true);
        w.ch.setId("midiCh" + n);
        w.ch.setTip("The channel heard: any, or one of 1 to 16");
        w.ch.onClick = [this, r] { chMenu(bindingAt(r), rows_[size_t(r)].ch); };
        w.control.setId("midiControl" + n);
        w.control.setRaw(true);
        w.control.setTip("Click: the control framed in green, its window opened");
        w.control.onClick = [this, r] {
            const int l = lineAt(r);
            if (l < int(lines_.size())) m_.showMidiTarget(lines_[size_t(l)].b.id);
        };
        w.control.onDouble = [this, r] {
            const int l = lineAt(r);
            if (l < int(lines_.size()) && lines_[size_t(l)].own < 0) editLine(l);
        };
        w.control.onRight = [this, r] { lineMenu(lineAt(r), rows_[size_t(r)].control); };
        w.port.setPopup(true);
        w.port.setRaw(true);
        w.port.setElide(true);
        w.port.setId("midiPort" + n);
        w.port.setTip("The port heard: any, or a controller's own port (Settings > Controllers)");
        w.port.onClick = [this, r] { portMenu(bindingAt(r), rows_[size_t(r)].port); };
        w.place.setId("midiPlace" + n);
        w.place.setRaw(true);
        int f = 0;
        for (MapLabel* l : {&w.fKey, &w.fCh, &w.fRange, &w.fTake, &w.fEnc, &w.fMode}) {
            l->setId("midiFile" + std::to_string(f++) + "_" + n);
            l->setRaw(true);
        }
        for (MapLabel* l : {&w.fKey, &w.fCh, &w.fRange, &w.fTake, &w.fEnc, &w.fMode, &w.place}) {
            l->onDouble = [this, r] {
                const int k = lineAt(r);
                if (k < int(lines_.size()) && lines_[size_t(k)].own < 0) editLine(k);
            };
            l->onRight = [this, r, l] { lineMenu(lineAt(r), *l); };
        }
        w.lo.setId("midiLo" + n);
        w.lo.setMinChars(3);
        w.lo.setTip("Where the control is when the knob is at its minimum, in percent of its travel");
        w.lo.onCommit = [this, r](const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (!v) return false;
            edit(bindingAt(r), [&](plugin::MidiBinding& b) { b.lo = std::clamp(*v / 100.0, 0.0, 1.0); });
            return true;
        };
        w.hi.setId("midiHi" + n);
        w.hi.setMinChars(3);
        w.hi.setTip("Where the control is when the knob is at its maximum, in percent of its travel");
        w.hi.onCommit = [this, r](const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (!v) return false;
            edit(bindingAt(r), [&](plugin::MidiBinding& b) { b.hi = std::clamp(*v / 100.0, 0.0, 1.0); });
            return true;
        };
        w.inv.setId("midiInv" + n);
        w.inv.setTip("Checked: the control goes down when the knob goes up");
        w.inv.onChange = [this, r](bool on) { edit(bindingAt(r), [on](plugin::MidiBinding& b) { b.invert = on; }); };
        w.take.setPopup(true);
        w.take.setId("midiTake" + n);
        w.take.setTip("When the control moved elsewhere: jump to the knob, wait until the knob reaches it (pickup), "
                      "or move the rest of the way in proportion (scale)");
        w.take.onClick = [this, r] { takeMenu(bindingAt(r), rows_[size_t(r)].take); };
        w.enc.setPopup(true);
        w.enc.setId("midiEnc" + n);
        w.enc.setTip("An absolute knob, or a relative encoder: 64 +/- (63/65), two's complement (127/1), sign and value");
        w.enc.onClick = [this, r] { encMenu(bindingAt(r), rows_[size_t(r)].enc); };
        w.mode.setPopup(true);
        w.mode.setId("midiMode" + n);
        w.mode.setTip("Toggle: a press acts once; Held: the press and the release both act, so a pad works while held");
        w.mode.onClick = [this, r] { modeMenu(bindingAt(r), rows_[size_t(r)].mode); };
        w.fb.setId("midiFb" + n);
        w.fb.setTip("Checked: the control's value goes back to the controller on the LED feedback port (Settings > "
                    "Controllers)");
        w.fb.onChange = [this, r](bool on) { edit(bindingAt(r), [on](plugin::MidiBinding& b) { b.feedback = on; }); };
        w.del.setId("midiDel" + n);
        w.del.setTip("Remove this binding");
        w.del.onClick = [this, r] {
            const int i = bindingAt(r);
            m_.editMidiMap([i](plugin::MidiMap& map) {
                if (i < int(map.size())) map.erase(map.begin() + i);
            });
        };
        for (gemui::Widget* x : std::initializer_list<gemui::Widget*>{
                 &w.key, &w.ch, &w.control, &w.port, &w.place, &w.lo, &w.hi, &w.inv, &w.take, &w.enc, &w.mode, &w.fb,
                 &w.del, &w.fKey, &w.fCh, &w.fRange, &w.fTake, &w.fEnc, &w.fMode})
            add(*x);
    }
    prev_.setId("midiPrev");
    prev_.setTip("The bindings before");
    prev_.onClick = [this] { setPage(page_ - 1); };
    next_.setId("midiNext");
    next_.setTip("The bindings after");
    next_.onClick = [this] { setPage(page_ + 1); };
    empty_.setId("midiEmpty");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&prev_, &pageLab_, &next_, &empty_}) add(*w);    // OK and Cancel (Indus, 18/11/2026, point 9): Cancel puts back both maps (the user's and the project's)
    // and the one that comes first, as they were when the window opened.
    okCancel_.build(*this, "midiMap",
                    "Cancel: put back the MIDI maps as they were when the window opened (bindings learned meanwhile "
                    "included), then close it",
                    [this] {
                        before_.reset();
                        close();
                    },
                    [this] {
                        if (before_) {
                            if (m_.learn_) m_.setMidiLearn(false);
                            m_.midiMap_ = before_->user;
                            m_.saveMidiMap(false);
                            m_.projMidi_ = before_->project;
                            m_.saveMidiMap(true);
                            if (m_.extras_.midiFirst != before_->first) {
                                m_.host_.editExtras([f = before_->first](plugin::NonParamState& s) { s.midiFirst = f; });
                                m_.pullExtras();
                            }
                            m_.rebuildMidi();
                        }
                        before_.reset();
                        close();
                    });
}

void MidiMapWindow::show() {
    if (!isOpen() || !before_) before_ = Before{m_.midiMap_, m_.projMidi_, m_.extras_.midiFirst};
    open();
    refresh();
}

void MidiMapWindow::projectReplaced() {
    before_.reset();
    okCancel_.end();
    if (isOpen()) close();
}

void MidiMapWindow::setPage(int p) {
    const int n = int(lines_.size());
    page_ = std::clamp(p, 0, std::max(0, (n - 1) / kRows));
    refresh();
}

void MidiMapWindow::edit(int i, const std::function<void(plugin::MidiBinding&)>& change) {
    m_.editMidiMap([&](plugin::MidiMap& map) {
        if (i >= 0 && i < int(map.size())) change(map[size_t(i)]);
    });
}

// ---------------------------------------------------------------------------------------- menus

void MidiMapWindow::onlyOnBinding(int i, std::vector<gemui::MenuItem>& items) const {
    const plugin::MidiMap& map = m_.shownMidiMap();
    if (i < 0 || i >= int(map.size())) return;
    gemui::pickOnlyWhile(items, [this, i, key = map[size_t(i)].key, id = map[size_t(i)].id] {
        const plugin::MidiMap& now = m_.shownMidiMap();
        return i < int(now.size()) && now[size_t(i)].key == key && now[size_t(i)].id == id;
    });
}

void MidiMapWindow::chMenu(int i, gemui::Widget& anchor) {
    const plugin::MidiMap& map = m_.shownMidiMap();
    if (i >= int(map.size())) return;
    std::vector<gemui::MenuItem> items;
    for (int c = 0; c <= 16; ++c) {
        gemui::MenuItem m;
        m.label = c == 0 ? std::string("Any") : std::to_string(c);
        m.raw = c > 0;
        m.pick = [this, i, c] { edit(i, [c](plugin::MidiBinding& b) { b.channel = c; }); };
        items.push_back(std::move(m));
    }
    onlyOnBinding(i, items);
    m_.popup(anchor, std::move(items), map[size_t(i)].channel);
}

void MidiMapWindow::takeMenu(int i, gemui::Widget& anchor) {
    const plugin::MidiMap& map = m_.shownMidiMap();
    if (i >= int(map.size())) return;
    std::vector<gemui::MenuItem> items;
    for (int k = 0; k < plugin::kMidiTakeovers; ++k) {
        gemui::MenuItem m;
        m.label = kTakeLabels[k];
        m.pick = [this, i, k] { edit(i, [k](plugin::MidiBinding& b) { b.takeover = plugin::MidiTakeover(k); }); };
        items.push_back(std::move(m));
    }
    onlyOnBinding(i, items);
    m_.popup(anchor, std::move(items), int(map[size_t(i)].takeover));
}

void MidiMapWindow::encMenu(int i, gemui::Widget& anchor) {
    const plugin::MidiMap& map = m_.shownMidiMap();
    if (i >= int(map.size())) return;
    std::vector<gemui::MenuItem> items;
    for (int k = 0; k < plugin::kMidiEncoders; ++k) {
        gemui::MenuItem m;
        m.label = kEncLabels[k];
        m.pick = [this, i, k] { edit(i, [k](plugin::MidiBinding& b) { b.encoder = plugin::MidiEncoder(k); }); };
        items.push_back(std::move(m));
    }
    onlyOnBinding(i, items);
    m_.popup(anchor, std::move(items), int(map[size_t(i)].encoder));
}

void MidiMapWindow::modeMenu(int i, gemui::Widget& anchor) {
    const plugin::MidiMap& map = m_.shownMidiMap();
    if (i >= int(map.size())) return;
    std::vector<gemui::MenuItem> items;
    for (int k = 0; k < 2; ++k) {
        gemui::MenuItem m;
        m.label = k ? "Held" : "Toggle";
        m.pick = [this, i, k] { edit(i, [k](plugin::MidiBinding& b) { b.momentary = k == 1; }); };
        items.push_back(std::move(m));
    }
    onlyOnBinding(i, items);
    m_.popup(anchor, std::move(items), map[size_t(i)].momentary ? 1 : 0);
}

void MidiMapWindow::mapMenu() {
    std::vector<gemui::MenuItem> items;
    for (int k = 0; k < 2; ++k) {
        gemui::MenuItem m;
        m.label = k ? "Project" : "Global";
        m.pick = [this, k] {
            m_.setMidiProjectShown(k == 1);
            page_ = 0;
            refresh();
        };
        items.push_back(std::move(m));
    }
    m_.popup(map_, std::move(items), m_.midiProjectShown() ? 1 : 0);
}

void MidiMapWindow::firstMenu() {
    std::vector<gemui::MenuItem> items;
    for (int k = 0; k < 2; ++k) {
        gemui::MenuItem m;
        m.label = k ? "Project" : "Global";
        m.pick = [this, k] { m_.setMidiFirst(k); };
        items.push_back(std::move(m));
    }
    m_.popup(first_, std::move(items), m_.midiFirst());
}

void MidiMapWindow::presetsMenu() {
    // The user's presets: a JSON object of maps, kept in the preferences.
    const auto saved = plugin::json::parse(m_.host_.preference("midiPresets", "{}"));
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem keep;
    keep.label = "Keep the map shown as a preset...";
    keep.disabled = m_.shownMidiMap().empty();
    keep.why = "Nothing learned in the map shown";
    keep.pick = [this] { m_.saveMidiPreset(); };
    items.push_back(std::move(keep));
    items.push_back(gemui::MenuItem::separatorItem());
    // The controllers' maps: the factory's and the user's files (MainWindow::controllers), each with a map.
    for (const plugin::ControllerDef& d : m_.controllers()) {
        if (d.map.empty()) continue;
        gemui::MenuItem m;
        m.label = d.vendor.empty() ? d.name : d.vendor + " " + d.name;
        m.raw = true;
        m.pick = [this, map = d.map] { m_.editMidiMap([&](plugin::MidiMap& shown) { shown = map; }); };
        items.push_back(std::move(m));
    }
    if (saved && saved->isObject() && !saved->members().empty()) {
        items.push_back(gemui::MenuItem::separatorItem());
        gemui::MenuItem del;
        del.label = "Delete";
        for (const auto& [name, value] : saved->members()) {
            const plugin::MidiMap map = plugin::parseMidiMap(plugin::json::dump(value));
            gemui::MenuItem m;
            m.label = name;
            m.raw = true;
            m.pick = [this, map] { m_.editMidiMap([&](plugin::MidiMap& shown) { shown = map; }); };
            items.push_back(std::move(m));
            gemui::MenuItem d;
            d.label = name;
            d.raw = true;
            d.pick = [this, name = name] { m_.deleteMidiPreset(name); };
            del.sub.push_back(std::move(d));
        }
        items.push_back(gemui::MenuItem::separatorItem());
        items.push_back(std::move(del));
    }
    m_.popup(presets_, std::move(items), -1);
}

void MidiMapWindow::commandMenu() {
    std::vector<gemui::MenuItem> items;
    for (const auto& [id, label] : commands()) {
        gemui::MenuItem m;
        m.label = label;
        m.pick = [this, id = id] { m_.armMidiLearn(id, false); };
        items.push_back(std::move(m));
    }
    m_.popup(command_, std::move(items), -1);
}

// ---------------------------------------------------------------------------------------- map by

namespace {
constexpr const char* kAnyPort = "*any*";  // the preference of the controller shown: any port
}  // namespace

bool MidiMapWindow::byController() const { return m_.host_.preference("midiMapBy", "window") == "controller"; }

std::string MidiMapWindow::windowShown() const { return m_.host_.preference("midiMapWindow", "Main"); }

// The ports the map shown has bindings learned on, in their order (Indus, 27/12/2026 15:50): a port that is
// no controller (the Launchkey Mini MK4's MIDI port, its keys and knobs, beside its DAW port) listed too.
std::vector<std::string> MidiMapWindow::learnedPorts() const {
    std::vector<std::string> out;
    for (const plugin::MidiBinding& b : m_.shownMidiMap())
        if (!b.port.empty() && std::find(out.begin(), out.end(), b.port) == out.end()) out.push_back(b.port);
    return out;
}

// The controller shown: the one kept, if still open, otherwise the first one open, otherwise any port.
std::string MidiMapWindow::portShown() const {
    const std::string kept = m_.host_.preference("midiMapPort", "");
    if (kept == kAnyPort) return {};
    const std::vector<SessionWindow::InUse> open = m_.session_.controllersInUse();
    const auto surface = [this](const std::string& p) {
        return !p.empty() && (m_.surface_.port() == p || m_.surfaceXt_.port() == p);
    };
    const std::vector<std::string> learned = learnedPorts();
    if (!kept.empty() && (surface(kept) ||
                          std::any_of(open.begin(), open.end(), [&kept](const auto& u) { return u.port == kept; }) ||
                          std::find(learned.begin(), learned.end(), kept) != learned.end()))
        return kept;
    if (!open.empty()) return open.front().port;
    if (surface(m_.surface_.port())) return m_.surface_.port();
    return {};
}

void MidiMapWindow::setShowAll(bool on) {
    showAll_.setChecked(on);
    if (on) {  // the windows of the controls listed opened
        std::vector<std::string> done;
        for (const Line& l : lines_) {
            const std::string w = m_.midiWindowOf(l.b.id);
            if (std::find(done.begin(), done.end(), w) != done.end()) continue;
            done.push_back(w);
            m_.openMidiWindow(l.b.id);
        }
    }
    m_.repaint();
}

void MidiMapWindow::setByController(bool on) {
    m_.host_.setPreference("midiMapBy", on ? "controller" : "window");
    page_ = 0;
    refresh();
}

void MidiMapWindow::setWindowShown(const std::string& name) {
    m_.host_.setPreference("midiMapWindow", name);
    page_ = 0;
    refresh();
}

void MidiMapWindow::setPortShown(const std::string& port) {
    m_.host_.setPreference("midiMapPort", port.empty() ? std::string(kAnyPort) : port);
    page_ = 0;
    refresh();
}

std::string MidiMapWindow::portName(const std::string& port) const {
    if (port.empty()) return "Any";
    for (const SessionWindow::InUse& u : m_.session_.controllersInUse())
        if (u.port == port && !u.name.empty()) return u.name;
    if (m_.surface_.port() == port) return "Mackie surface";
    if (m_.surfaceXt_.port() == port) return "Mackie extender";
    return port;
}

// The lines shown: the learned bindings of the window or of the controller, each followed by the controller's lines
// it replaces, then the other lines of the controllers' files.
void MidiMapWindow::buildLines() {
    lines_.clear();
    const plugin::MidiMap& map = m_.shownMidiMap();
    const bool byCtl = byController();
    const std::string win = windowShown(), port = portShown();
    for (size_t i = 0; i < map.size(); ++i) {
        const plugin::MidiBinding& b = map[i];
        if (byCtl ? b.port != port : m_.midiWindowOf(b.id) != win) continue;
        Line l;
        l.own = int(i);
        l.b = b;
        l.port = b.port;
        lines_.push_back(std::move(l));
    }
    std::vector<Line> file;
    std::vector<plugin::MidiBinding> overBy;
    for (const SessionWindow::InUse& u : m_.session_.controllersInUse()) {
        if (!u.map || (byCtl && u.port != port)) continue;
        for (const plugin::MidiBinding& fb : *u.map) {
            if (!byCtl && m_.midiWindowOf(fb.id) != win) continue;
            Line l;
            l.b = fb;
            l.port = u.port;
            // What was learned wins on that port: the first binding of the map in use that hears its message.
            plugin::MidiBinding over;
            for (const plugin::MidiBinding& o : m_.midiActive_)
                if (o.key == fb.key && (o.channel == 0 || fb.channel == 0 || o.channel == fb.channel) &&
                    (o.port.empty() || o.port == u.port)) {
                    over = o;
                    l.by = "Replaced by " + plugin::midiKeyText(o.key) + " -> " + controlText(o.id) + " (" +
                           m_.midiWindowOf(o.id) + ")";
                    break;
                }
            file.push_back(std::move(l));
            overBy.push_back(std::move(over));
        }
    }
    // Each replaced line under the binding that replaces it, when that one is listed.
    std::vector<Line> out;
    std::vector<bool> placed(file.size(), false);
    for (const Line& own : lines_) {
        out.push_back(own);
        const int at = int(out.size()) - 1;
        for (size_t k = 0; k < file.size(); ++k) {
            const plugin::MidiBinding& o = overBy[k];
            if (placed[k] || file[k].by.empty() || o.key != own.b.key || o.channel != own.b.channel ||
                o.port != own.b.port || o.id != own.b.id)
                continue;
            placed[k] = true;
            out.push_back(file[k]);
            out.back().over = at;
        }
    }
    for (size_t k = 0; k < file.size(); ++k)
        if (!placed[k]) out.push_back(std::move(file[k]));
    lines_ = std::move(out);
}

void MidiMapWindow::byListMenu() {
    std::vector<gemui::MenuItem> items;
    int checked = -1;
    if (!byController()) {
        const std::string win = windowShown();
        // Main first, a greyed line, the windows in the alphabetical order of their names as shown (interface
        // language, case and accents aside), then Commands and Other after their own lines (Indus, 27/12/2026 15:38).
        std::vector<std::string> names;
        for (const std::string& n : MainWindow::midiWindowNames())
            if (n != "Main" && n != "Commands" && n != "Other") names.push_back(n);
        std::stable_sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
            return windowSortKey(gemui::uiText(a)) < windowSortKey(gemui::uiText(b));
        });
        names.insert(names.begin(), "Main");
        names.push_back("Commands");
        names.push_back("Other");
        // The number of MIDI controls of each window at its right, where a shortcut goes; nothing without one
        // (Indus, 27/12/2026 15:39): the map shown and the lines of the controllers' files in use.
        std::map<std::string, int> count;
        for (const plugin::MidiBinding& b : m_.shownMidiMap()) ++count[m_.midiWindowOf(b.id)];
        for (const SessionWindow::InUse& u : m_.session_.controllersInUse())
            if (u.map)
                for (const plugin::MidiBinding& fb : *u.map) ++count[m_.midiWindowOf(fb.id)];
        for (const std::string& n : names) {
            if (n != "Main" && (n == names[1] || n == "Commands" || n == "Other"))
                items.push_back(gemui::MenuItem::separatorItem());
            gemui::MenuItem m;
            m.label = n;
            if (const auto c = count.find(n); c != count.end()) m.key = std::to_string(c->second);
            m.pick = [this, n] { setWindowShown(n); };
            if (n == win) checked = int(items.size());
            items.push_back(std::move(m));
        }
    } else {
        const std::string port = portShown();
        std::vector<std::string> ports;
        for (const SessionWindow::InUse& u : m_.session_.controllersInUse()) ports.push_back(u.port);
        for (const std::string& p : {m_.surface_.port(), m_.surfaceXt_.port()})
            if (!p.empty() && std::find(ports.begin(), ports.end(), p) == ports.end()) ports.push_back(p);
        for (const std::string& p : learnedPorts())
            if (std::find(ports.begin(), ports.end(), p) == ports.end()) ports.push_back(p);
        for (const std::string& p : ports) {
            gemui::MenuItem m;
            m.label = portName(p);
            m.raw = true;
            m.pick = [this, p] { setPortShown(p); };
            if (p == port) checked = int(items.size());
            items.push_back(std::move(m));
        }
        if (!items.empty()) items.push_back(gemui::MenuItem::separatorItem());
        gemui::MenuItem any;
        any.label = "Any";
        any.tip = "The bindings heard on every port";
        any.pick = [this] { setPortShown({}); };
        if (port.empty()) checked = int(items.size());
        items.push_back(std::move(any));
    }
    m_.popup(byList_, std::move(items), checked);
}

// The port of a learned binding: any, or a port the editor reads itself (a controller's, a Mackie surface's); the
// others reach it merged with every MIDI input and cannot be told apart.
void MidiMapWindow::portMenu(int i, gemui::Widget& anchor) {
    const plugin::MidiMap& map = m_.shownMidiMap();
    if (i < 0 || i >= int(map.size())) return;
    std::vector<gemui::MenuItem> items;
    int checked = 0;
    gemui::MenuItem any;
    any.label = "Any";
    any.pick = [this, i] { edit(i, [](plugin::MidiBinding& b) { b.port.clear(); }); };
    items.push_back(std::move(any));
    items.push_back(gemui::MenuItem::separatorItem());
    std::vector<std::string> seen;
    const auto entry = [&](const std::string& name, std::string small, std::string why) {
        seen.push_back(name);
        gemui::MenuItem m;
        m.label = name;
        m.raw = true;
        m.small = std::move(small);
        m.disabled = !why.empty();
        m.why = std::move(why);
        if (!m.disabled) m.pick = [this, i, name] { edit(i, [&name](plugin::MidiBinding& b) { b.port = name; }); };
        if (map[size_t(i)].port == name) checked = int(items.size());
        items.push_back(std::move(m));
    };
    for (const MainWindow::MidiPortRow& p : m_.midiPortRows()) {
        if (m_.session_.isController(p.name)) entry(p.name, "(" + portName(p.name) + ")", {});
        else if (m_.surface_.port() == p.name) entry(p.name, "(Mackie surface)", {});
        else if (m_.surfaceXt_.port() == p.name) entry(p.name, "(Mackie extender)", {});
        else if (m_.host_.portsTagged() && m_.portRole(p) == "Keyboard")
            entry(p.name, "(Keyboard)", {});  // the standalone application tells its inputs apart
        else
            entry(p.name, "(" + m_.portRole(p) + ")",
                  "Merged with the other MIDI inputs: give it the Controller role in Settings > Controllers to tell it "
                  "apart");
    }
    for (const auto& d : m_.host_.audioDevices().midi)
        if (!d.on && std::find(seen.begin(), seen.end(), d.name) == seen.end())
            entry(d.name, "(Off)", "Turned off in Audio/MIDI settings");
    // A port learned that is not there now: kept, shown.
    if (const std::string& p = map[size_t(i)].port; !p.empty() && std::find(seen.begin(), seen.end(), p) == seen.end())
        entry(p, "(not connected)", {});
    onlyOnBinding(i, items);
    m_.popup(anchor, std::move(items), checked);
}

void MidiMapWindow::lineMenu(int line, gemui::Widget& anchor) {
    if (line < 0 || line >= int(lines_.size())) return;
    const Line& l = lines_[size_t(line)];
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem show;
    show.label = "Show the control";
    show.pick = [this, id = l.b.id] { m_.showMidiTarget(id); };
    show.disabled = l.b.id.rfind("cmd:", 0) == 0 || l.b.id.rfind("menu:", 0) == 0;
    show.why = "A command: nothing to show";
    items.push_back(std::move(show));
    if (l.own < 0) {
        gemui::MenuItem e;
        e.label = "Edit this control";
        e.tip = "A copy of this line in the map shown, where you can change it; it then replaces this one";
        e.pick = [this, line] { editLine(line); };
        items.push_back(std::move(e));
    } else {
        const bool replaces = std::any_of(lines_.begin(), lines_.end(), [line](const Line& o) { return o.over == line; });
        gemui::MenuItem r;
        r.label = "Restore the controller's line";
        r.disabled = !replaces;
        r.why = "It replaces no line of a controller here";
        r.pick = [this, line] { restoreLine(line); };
        items.push_back(std::move(r));
        gemui::MenuItem del;
        del.label = "Remove this binding";
        del.pick = [this, i = l.own] {
            m_.editMidiMap([i](plugin::MidiMap& map) {
                if (i < int(map.size())) map.erase(map.begin() + i);
            });
        };
        items.push_back(std::move(del));
    }
    m_.popup(anchor, std::move(items), -1);
}

void MidiMapWindow::editLine(int line) {
    if (line < 0 || line >= int(lines_.size()) || lines_[size_t(line)].own >= 0) return;
    plugin::MidiBinding c = lines_[size_t(line)].b;
    c.port = lines_[size_t(line)].port;
    c.param = -1;
    m_.editMidiMap([&c](plugin::MidiMap& map) {
        const auto same = std::find_if(map.begin(), map.end(), [&c](const plugin::MidiBinding& o) {
            return o.key == c.key && o.channel == c.channel && o.port == c.port && o.id == c.id;
        });
        if (same != map.end()) *same = c;
        else map.push_back(c);
    });
    refresh();
}

void MidiMapWindow::restoreLine(int line) {
    if (line < 0 || line >= int(lines_.size())) return;
    const int i = lines_[size_t(line)].own;
    if (i < 0) return;
    m_.editMidiMap([i](plugin::MidiMap& map) {
        if (i < int(map.size())) map.erase(map.begin() + i);
    });
    refresh();
}

void MidiMapWindow::copyToGlobal() {
    const std::string port = portShown();
    const plugin::MidiMap* from = nullptr;
    for (const SessionWindow::InUse& u : m_.session_.controllersInUse())
        if (u.port == port) from = u.map;
    if (!byController() || !from) return;
    m_.dropRelearn();
    for (plugin::MidiBinding c : *from) {
        c.port = port;
        c.param = -1;
        const auto same = std::find_if(m_.midiMap_.begin(), m_.midiMap_.end(), [&c](const plugin::MidiBinding& o) {
            return o.key == c.key && o.channel == c.channel && o.port == c.port && o.id == c.id;
        });
        if (same != m_.midiMap_.end()) *same = c;
        else m_.midiMap_.push_back(c);
    }
    m_.saveMidiMap(false);
    m_.rebuildMidi();
    refresh();
}

// A replaced line: red in Color; in monochrome framed 2 px; a bracket from the binding that replaces it.
void MidiMapWindow::paintOver(gemui::Painter& p) {
    gemui::FloatWindow::paintOver(p);
    if (!isOpen()) return;
    const bool color = gemui::falconLook();
    const gemui::Color ink = color ? gemui::rgb(0xCC, 0x00, 0x00) : gemui::colors::kBlack;
    for (int r = 0; r < kRows; ++r) {
        const int l = lineAt(r);
        if (l >= int(lines_.size()) || lines_[size_t(l)].by.empty() || !rows_[size_t(r)].fKey.visible()) continue;
        const gemui::Rect k = rows_[size_t(r)].fKey.bounds(), e = rows_[size_t(r)].fRange.bounds();
        if (!color) p.frame({k.x - 6, k.y - 4, e.x + e.w - k.x + 12, k.h + 8}, 2, gemui::colors::kBlack);
        const int over = lines_[size_t(l)].over;
        if (over < lineAt(0) || over >= l) continue;
        const gemui::Rect a = rows_[size_t(over - lineAt(0))].key.bounds();
        const int x = a.x - 8, y0 = a.y + a.h / 2, y1 = k.y + k.h / 2;
        p.fill({x, y0, 2, y1 - y0 + 2}, ink);
        p.fill({x, y0, 6, 2}, ink);
        p.fill({x, y1, 6, 2}, ink);
    }
}

// ---------------------------------------------------------------------------------------- refresh, layout

void MidiMapWindow::refresh() {
    if (!isOpen()) return;
    buildLines();
    const plugin::MidiMap& map = m_.shownMidiMap();
    const int n = int(lines_.size());
    page_ = std::clamp(page_, 0, std::max(0, (n - 1) / kRows));
    learn_.setOn(m_.midiLearn());
    stack_.setChecked(m_.host_.prefOn("midiStack", false));
    marks_.setChecked(m_.host_.prefOn("midiMarks", false));
    learnCh_.setChecked(m_.host_.prefOn("midiLearnChannel", false));
    map_.setText(m_.midiProjectShown() ? "Project" : "Global");
    first_.setText(m_.midiFirst() ? "Project" : "Global");
    const bool byCtl = byController();
    byWin_.setOn(!byCtl);
    byCtl_.setOn(byCtl);
    const std::string port = portShown();
    byList_.setRaw(byCtl);
    byList_.setText(byCtl ? portName(port) : windowShown());
    hPlace_.setText(byCtl ? "Window" : "Port");
    bool ctlMap = false;
    for (const SessionWindow::InUse& u : m_.session_.controllersInUse())
        if (u.port == port && u.map) ctlMap = true;
    copy_.setEnabled(byCtl && ctlMap);
    copy_.setTip(!byCtl   ? "Map by Controller: every line of the controller shown copied into your map (Global)"
                 : ctlMap ? "Every line of the controller shown copied into your map (Global), where you can change them"
                          : "This controller's file maps nothing");
    portLab_.setVisible(byCtl && !port.empty());
    portLab_.setText("Port: " + port);
    const bool anyFile = std::any_of(lines_.begin(), lines_.end(), [](const Line& l) { return l.own < 0; });
    note_.setVisible(anyFile);
    const bool color = gemui::falconLook();
    const gemui::Color red = gemui::rgb(0xCC, 0x00, 0x00);
    const std::optional<int> relearn = m_.relearning();
    for (int r = 0; r < kRows; ++r) {
        Row& w = rows_[size_t(r)];
        const int li = lineAt(r);
        const bool shown = li < n;
        const bool own = shown && lines_[size_t(li)].own >= 0;
        for (gemui::Widget* x : std::initializer_list<gemui::Widget*>{&w.key, &w.ch, &w.lo, &w.hi, &w.inv, &w.take,
                                                                       &w.enc, &w.mode, &w.fb, &w.del})
            x->setVisible(own);
        w.port.setVisible(own && !byCtl);
        w.place.setVisible(shown && (byCtl || !own));
        w.control.setVisible(shown);
        for (MapLabel* x : {&w.fKey, &w.fCh, &w.fRange, &w.fTake, &w.fEnc, &w.fMode}) x->setVisible(shown && !own);
        if (!shown) continue;
        const Line& l = lines_[size_t(li)];
        const plugin::MidiBinding& b = l.b;
        w.control.setText(controlText(b.id));
        w.place.setText(byCtl ? m_.midiWindowOf(b.id) : portName(l.port));
        w.place.setRaw(!byCtl);
        if (!own) {
            // A controller's line: grey; replaced, red in Color and black framed in monochrome (paintOver).
            const bool replaced = !l.by.empty();
            w.fKey.setText(plugin::midiKeyText(b.key));
            w.fCh.setText(b.channel == 0 ? std::string("Any") : std::to_string(b.channel));
            w.fRange.setText(replaced ? l.by : b.range ? percent(b.lo) + ".." + percent(b.hi) : std::string());
            w.fRange.setRaw(!replaced);  // "Replaced by {1} -> {2} ({3})" translated
            w.fTake.setText(b.range && b.encoder == plugin::MidiEncoder::Absolute ? kTakeLabels[int(b.takeover)] : "");
            w.fEnc.setText(b.range && ccKey(b.key) ? kEncLabels[int(b.encoder)] : "");
            w.fMode.setText(b.range ? "" : b.momentary ? "Held" : "Toggle");
            w.fTake.setVisible(!replaced);
            w.fEnc.setVisible(!replaced);
            w.fMode.setVisible(!replaced);
            for (MapLabel* x : {&w.fKey, &w.fCh, &w.fRange, &w.fTake, &w.fEnc, &w.fMode, &w.control, &w.place}) {
                x->setDim(!replaced);
                x->setColor(replaced && color ? red : gemui::colors::kBlack);
            }
            continue;
        }
        w.control.setDim(false);
        w.control.setColor(gemui::colors::kBlack);
        w.place.setDim(false);
        w.place.setColor(gemui::colors::kBlack);
        const int i = l.own;
        w.key.setText(relearn && *relearn == i ? std::string("...") : plugin::midiKeyText(b.key));
        w.key.setOn(relearn && *relearn == i);
        w.ch.setRaw(b.channel > 0);
        w.ch.setText(b.channel == 0 ? std::string("Any") : std::to_string(b.channel));
        w.port.setRaw(!b.port.empty());
        w.port.setText(b.port.empty() ? std::string("Any") : b.port);
        if (!w.lo.editing()) w.lo.setText(percent(b.lo));
        if (!w.hi.editing()) w.hi.setText(percent(b.hi));
        w.lo.setDim(!b.range);
        w.hi.setDim(!b.range);
        w.inv.setChecked(b.invert);
        w.inv.setEnabled(b.range);
        w.take.setText(kTakeLabels[int(b.takeover)]);
        w.take.setEnabled(b.range && b.encoder == plugin::MidiEncoder::Absolute);
        w.enc.setText(kEncLabels[int(b.encoder)]);
        w.enc.setEnabled(ccKey(b.key));
        w.mode.setText(b.momentary ? "Held" : "Toggle");
        w.mode.setEnabled(!b.range);
        w.fb.setChecked(b.feedback);
    }
    (void)map;
    const int pages = std::max(1, (n + kRows - 1) / kRows);
    pageLab_.setText(std::to_string(page_ + 1) + "/" + std::to_string(pages));
    pageLab_.setRaw(true);
    prev_.setEnabled(page_ > 0);
    next_.setEnabled(page_ + 1 < pages);
    empty_.setVisible(n == 0);
    layout();
    repaint();  // the brackets and frames of paintOver
}

void MidiMapWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x0 = ox + 14;
    double y = oy + 32 + kPad;
    const double bh = learn_.naturalHeight();
    const auto label = [&](gemui::Label& l, double x) {
        l.setBox({x, y + std::round((bh - 16) / 2), l.naturalWidth(), 16});
        return x + l.naturalWidth() + kPad;
    };
    double x = x0;
    learn_.setBox({x, y, learn_.naturalWidth(), bh});
    x += learn_.naturalWidth() + kPad;
    clear_.setBox({x, y, clear_.naturalWidth(), bh});
    x += clear_.naturalWidth() + 2 * kPad;
    const double cy = y + std::round((bh - gemui::CheckBox::kBox) / 2);
    stack_.setBox({x, cy, stack_.naturalWidth(), double(gemui::CheckBox::kBox)});
    x += stack_.naturalWidth() + 2 * kPad;
    marks_.setBox({x, cy, marks_.naturalWidth(), double(gemui::CheckBox::kBox)});
    double right = x + marks_.naturalWidth();
    y += bh + kGap;
    x = label(labMap_, x0);
    const double mw = std::max(map_.widthFor("Global"), map_.widthFor("Project"));
    map_.setBox({x, y, mw, bh});
    x += mw + 2 * kPad;
    x = label(labFirst_, x);
    first_.setBox({x, y, mw, bh});
    x += mw + 2 * kPad;
    presets_.setBox({x, y, presets_.naturalWidth(), bh});
    x += presets_.naturalWidth() + kPad;
    command_.setBox({x, y, command_.naturalWidth(), bh});
    x += command_.naturalWidth() + kPad;
    copy_.setBox({x, y, copy_.naturalWidth(), bh});
    x += copy_.naturalWidth() + 2 * kPad;
    right = std::max(right, x - 2 * kPad);
    y += bh + kGap;
    x = x0;  // the LED feedback port moved to Settings > Controllers
    learnCh_.setBox({x, y + std::round((bh - gemui::CheckBox::kBox) / 2), learnCh_.naturalWidth(),
                     double(gemui::CheckBox::kBox)});
    x += learnCh_.naturalWidth() + 3 * kPad;
    x = label(labBy_, x);  // Map by
    for (gemui::Button* r : {&byWin_, &byCtl_}) {
        r->setBox({x, y, r->naturalWidth(), bh});
        x += r->naturalWidth() + kPad;
    }
    double lw = 0;
    for (const std::string& n : MainWindow::midiWindowNames()) lw = std::max(lw, byList_.widthFor(n));
    lw = std::max(lw, byList_.widthFor("Launch Control XL 3"));
    for (const SessionWindow::InUse& u : m_.session_.controllersInUse())  // the controllers' names whole, 32 at most
        lw = std::max(lw, std::min(byList_.widthFor(std::string(32, 'M')), byList_.widthFor(portName(u.port))));
    byList_.setBox({x, y, lw, bh});
    x += lw + kPad;
    showAll_.setBox({x, y + (bh - gemui::CheckBox::kBox) / 2, showAll_.naturalWidth(), double(gemui::CheckBox::kBox)});
    right = std::max(right, x + showAll_.naturalWidth());
    y += bh + kGap + 2;
    // Columns of the rows.
    const double adv = gemui::Font::advance(16);
    // Each column at least as wide as its 8x8 title.
    double kw = std::max(rows_[0].key.widthFor("NRPN 16383"), hKey_.naturalWidth());
    const double cKey = x0, cCh = cKey + kw + 4;
    const double chW = std::max(rows_[0].ch.widthFor("Any"), hCh_.naturalWidth()), cCtl = cCh + chW + kPad;
    double ctlW = std::max(120.0, hControl_.naturalWidth());
    // The Port or Window column, as wide as its texts on the page, 8 to 20 characters.
    double plW = std::max(rows_[0].port.widthFor("Any"), 8 * adv);
    for (int r = 0; r < kRows; ++r)
        if (const int l = lineAt(r); l < int(lines_.size())) {
            ctlW = std::max(ctlW, std::min(240.0, gemui::Font::width(controlText(lines_[size_t(l)].b.id), 16)));
            plW = std::max(plW, std::min(rows_[0].port.widthFor(std::string(20, 'M')),
                                         rows_[0].port.widthFor(rows_[size_t(r)].place.text().empty()
                                                                    ? rows_[size_t(r)].port.text()
                                                                    : rows_[size_t(r)].place.text())));
        }
    const double cPlace = cCtl + ctlW + kPad;
    const double cLo = cPlace + plW + kPad, fW = 3 * adv + 4, cHi = cLo + fW + 4;
    const double cInv = std::max(cHi + fW, cLo + hRange_.naturalWidth()) + kPad;
    const double cTake = cInv + std::max(double(gemui::CheckBox::kBox), hInv_.naturalWidth()) + kPad;
    double tW = hTake_.naturalWidth();
    for (const char* s : kTakeLabels) tW = std::max(tW, rows_[0].take.widthFor(s));
    const double cEnc = cTake + tW + 4;
    double eW = hEnc_.naturalWidth();
    for (const char* s : kEncLabels) eW = std::max(eW, rows_[0].enc.widthFor(s));
    const double cMode = cEnc + eW + 4;
    const double moW = std::max({rows_[0].mode.widthFor("Toggle"), rows_[0].mode.widthFor("Held"), hMode_.naturalWidth()});
    const double cFb = cMode + moW + kPad;
    const double cDel = cFb + std::max(double(gemui::CheckBox::kBox), hFb_.naturalWidth()) + kPad;
    const double dW = rows_[0].del.naturalWidth();
    hKey_.setBox({cKey, y, hKey_.naturalWidth(), 12});
    hCh_.setBox({cCh, y, hCh_.naturalWidth(), 12});
    hControl_.setBox({cCtl, y, hControl_.naturalWidth(), 12});
    hPlace_.setBox({cPlace, y, hPlace_.naturalWidth(), 12});
    hRange_.setBox({cLo, y, hRange_.naturalWidth(), 12});
    hInv_.setBox({cInv, y, hInv_.naturalWidth(), 12});
    hTake_.setBox({cTake, y, hTake_.naturalWidth(), 12});
    hEnc_.setBox({cEnc, y, hEnc_.naturalWidth(), 12});
    hMode_.setBox({cMode, y, hMode_.naturalWidth(), 12});
    hFb_.setBox({cFb, y, hFb_.naturalWidth(), 12});
    y += 12 + 4;
    const double rh = bh;
    if (empty_.visible()) {
        empty_.setBox({x0, y, empty_.naturalWidth(), 12});
        y += 12 + kGap;
    }
    for (int r = 0; r < kRows; ++r) {
        Row& w = rows_[size_t(r)];
        if (!w.control.visible()) continue;
        const double ty = y + std::round((rh - 16) / 2);
        w.control.setBox({cCtl, ty, ctlW, 16});
        w.place.setBox({cPlace, ty, plW, 16});
        w.port.setBox({cPlace, y, plW, rh});
        if (w.fKey.visible()) {  // a controller's line
            w.fKey.setBox({cKey + 4, ty, kw - 4, 16});
            w.fCh.setBox({cCh + 4, ty, chW - 4, 16});
            const bool replaced = !w.fTake.visible();
            w.fRange.setBox({cLo, ty, replaced ? std::max(cFb - cLo, w.fRange.naturalWidth()) : cTake - cLo, 16});
            w.fTake.setBox({cTake + 4, ty, tW - 4, 16});
            w.fEnc.setBox({cEnc + 4, ty, eW - 4, 16});
            w.fMode.setBox({cMode + 4, ty, moW - 4, 16});
            y += rh + 2;
            continue;
        }
        w.key.setBox({cKey, y, kw, rh});
        w.ch.setBox({cCh, y, chW, rh});
        w.lo.setBox({cLo, ty, fW, 16});
        w.hi.setBox({cHi, ty, fW, 16});
        w.inv.setBox({cInv, ty, double(gemui::CheckBox::kBox), 16});
        w.take.setBox({cTake, y, tW, rh});
        w.enc.setBox({cEnc, y, eW, rh});
        w.mode.setBox({cMode, y, moW, rh});
        w.fb.setBox({cFb, ty, double(gemui::CheckBox::kBox), 16});
        w.del.setBox({cDel, y, dW, rh});
        y += rh + 2;
    }
    right = std::max({right, cDel + dW, empty_.visible() ? x0 + empty_.naturalWidth() : 0.0});
    y += kGap;
    prev_.setBox({x0, y, prev_.naturalWidth(), bh});
    double px = x0 + prev_.naturalWidth() + kPad;
    const double plw = gemui::Font::width("99 / 99", 16);
    pageLab_.setBox({px, y + std::round((bh - 16) / 2), plw, 16});
    px += plw + kPad;
    next_.setBox({px, y, next_.naturalWidth(), bh});
    px += next_.naturalWidth() + 2 * kPad;
    const double ly = y + std::round((bh - 12) / 2);
    if (portLab_.visible()) {
        portLab_.setBox({px, ly, portLab_.naturalWidth(), 12});
        px += portLab_.naturalWidth() + 3 * kPad;
    }
    if (note_.visible()) {
        note_.setBox({px, ly, note_.naturalWidth(), 12});
        right = std::max(right, px + note_.naturalWidth());
    }
    y += bh;
    y = okCancel_.layout(x0, right, y + kPad + 4, bh);  // OK and Cancel
    const double w = right - ox + kPad + 6;
    const double h = y + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    // No repaint of the whole window here: what moved or changed repaints itself (setBox, setText...).
}

std::optional<Rect> MidiMapWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "midiMapWin") return bounds();
    std::optional<Rect> out;
    std::function<void(const gemui::Widget&)> find = [&](const gemui::Widget& w) {
        if (out) return;
        if (w.id() == id && w.visible()) out = w.bounds();
        for (const gemui::Widget* c : w.children()) find(*c);
    };
    for (const gemui::Widget* c : children()) find(*c);
    return out;
}

}  // namespace stym::pluginui
