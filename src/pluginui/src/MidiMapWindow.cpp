// STYM2149 — pluginui: MIDI map window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/MidiMapWindow.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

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
    feedback_.setPopup(true);
    feedback_.setId("midiFeedback");
    feedback_.setTip("The MIDI output the values go back to (LEDs, rings, motorised faders)");
    feedback_.onClick = [this] { feedbackMenu(); };
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&learn_, &clear_, &stack_, &marks_, &learnCh_, &labMap_, &map_,
                                                                   &labFirst_, &first_, &presets_, &command_,
                                                                   &labFeedback_, &feedback_})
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
        w.fb.setTip("Checked: the control's value goes back to the controller on the Feedback output");
        w.fb.onChange = [this, r](bool on) { edit(bindingAt(r), [on](plugin::MidiBinding& b) { b.feedback = on; }); };
        w.del.setId("midiDel" + n);
        w.del.setTip("Remove this binding");
        w.del.onClick = [this, r] {
            const int i = bindingAt(r);
            m_.editMidiMap([i](plugin::MidiMap& map) {
                if (i < int(map.size())) map.erase(map.begin() + i);
            });
        };
        for (gemui::Widget* x : std::initializer_list<gemui::Widget*>{&w.key, &w.ch, &w.control, &w.lo, &w.hi, &w.inv,
                                                                       &w.take, &w.enc, &w.mode, &w.fb, &w.del})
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
    const int n = int(m_.shownMidiMap().size());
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

void MidiMapWindow::feedbackMenu() {
    const std::vector<std::string> ports = m_.host_.feedbackPorts();
    const std::string cur = m_.host_.preference("midiFeedbackPort", "");
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem none;
    none.label = "None";
    none.pick = [this] { m_.setFeedbackPort(""); };
    items.push_back(std::move(none));
    int checked = cur.empty() ? 0 : -1;
    for (const std::string& p : ports) {
        if (p == cur) checked = int(items.size());
        gemui::MenuItem m;
        m.label = p;
        m.raw = true;
        m.pick = [this, p] { m_.setFeedbackPort(p); };
        items.push_back(std::move(m));
    }
    if (ports.empty()) {
        gemui::MenuItem m;
        m.label = "No MIDI output";
        m.disabled = true;
        m.why = "No MIDI output on this computer";
        items.push_back(std::move(m));
    }
    m_.popup(feedback_, std::move(items), checked);
}

// ---------------------------------------------------------------------------------------- refresh, layout

void MidiMapWindow::refresh() {
    if (!isOpen()) return;
    const plugin::MidiMap& map = m_.shownMidiMap();
    const int n = int(map.size());
    page_ = std::clamp(page_, 0, std::max(0, (n - 1) / kRows));
    learn_.setOn(m_.midiLearn());
    stack_.setChecked(m_.host_.prefOn("midiStack", false));
    marks_.setChecked(m_.host_.prefOn("midiMarks", false));
    learnCh_.setChecked(m_.host_.prefOn("midiLearnChannel", false));
    map_.setText(m_.midiProjectShown() ? "Project" : "Global");
    first_.setText(m_.midiFirst() ? "Project" : "Global");
    const std::string port = m_.host_.preference("midiFeedbackPort", "");
    feedback_.setRaw(!port.empty());
    feedback_.setText(port.empty() ? std::string("None") : port);
    const std::optional<int> relearn = m_.relearning();
    for (int r = 0; r < kRows; ++r) {
        Row& w = rows_[size_t(r)];
        const int i = bindingAt(r);
        const bool shown = i < n;
        for (gemui::Widget* x : std::initializer_list<gemui::Widget*>{&w.key, &w.ch, &w.control, &w.lo, &w.hi, &w.inv,
                                                                       &w.take, &w.enc, &w.mode, &w.fb, &w.del})
            x->setVisible(shown);
        if (!shown) continue;
        const plugin::MidiBinding& b = map[size_t(i)];
        w.key.setText(relearn && *relearn == i ? std::string("...") : plugin::midiKeyText(b.key));
        w.key.setOn(relearn && *relearn == i);
        w.ch.setRaw(b.channel > 0);
        w.ch.setText(b.channel == 0 ? std::string("Any") : std::to_string(b.channel));
        w.control.setText(controlText(b.id));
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
    const int pages = std::max(1, (n + kRows - 1) / kRows);
    pageLab_.setText(std::to_string(page_ + 1) + " / " + std::to_string(pages));
    pageLab_.setRaw(true);
    prev_.setEnabled(page_ > 0);
    next_.setEnabled(page_ + 1 < pages);
    empty_.setVisible(n == 0);
    layout();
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
    x += command_.naturalWidth() + 2 * kPad;
    right = std::max(right, x - 2 * kPad);
    y += bh + kGap;
    x = label(labFeedback_, x0);
    const double fw = std::clamp(feedback_.naturalWidth(), feedback_.widthFor("None"), 260.0);
    feedback_.setBox({x, y, fw, bh});
    x += fw + 2 * kPad;
    learnCh_.setBox({x, y + std::round((bh - gemui::CheckBox::kBox) / 2), learnCh_.naturalWidth(),
                     double(gemui::CheckBox::kBox)});
    right = std::max(right, x + learnCh_.naturalWidth());
    y += bh + kGap + 2;
    // Columns of the rows.
    const double adv = gemui::Font::advance(16);
    // Each column at least as wide as its 8x8 title.
    double kw = std::max(rows_[0].key.widthFor("NRPN 16383"), hKey_.naturalWidth());
    const double cKey = x0, cCh = cKey + kw + 4;
    const double chW = std::max(rows_[0].ch.widthFor("Any"), hCh_.naturalWidth()), cCtl = cCh + chW + kPad;
    double ctlW = std::max(120.0, hControl_.naturalWidth());
    const plugin::MidiMap& map = m_.shownMidiMap();
    for (int r = 0; r < kRows; ++r)
        if (bindingAt(r) < int(map.size()))
            ctlW = std::max(ctlW, std::min(240.0, gemui::Font::width(controlText(map[size_t(bindingAt(r))].id), 16)));
    const double cLo = cCtl + ctlW + kPad, fW = 3 * adv + 4, cHi = cLo + fW + 4;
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
        if (!w.key.visible()) continue;
        const double ty = y + std::round((rh - 16) / 2);
        w.key.setBox({cKey, y, kw, rh});
        w.ch.setBox({cCh, y, chW, rh});
        w.control.setBox({cCtl, ty, ctlW, 16});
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
