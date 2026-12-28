// STYM2149 — pluginui: the Controllers tab of the Settings window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 12/12/2026 20:45: « la sélection et la configuration des contrôleurs dans le menu et dans la fenêtre Session
// font doublons »; 20:46 his pick « Fenêtre Controllers unique », then 21:01 « Onglet Controllers de Settings ». Every
// choice about a controller in Settings > Controllers, laid out and cancelled as the other tabs:
//   GRID      Grid controller (the port of the grid: the Session, the Piano Roll, the Sequencer, a keyboard), Controller
//             file (Automatic, None or a file; its menu reads the files again, opens the folder, copies the factory
//             file in use), Script (its state; its menu its log), Rows, Columns and First note (a grid whose file does
//             not give them), Last column: scenes and Top row: navigation (greyed where the controller's buttons do
//             it), Lights (every pad and button lit 2 s);
//   MIXER     Mackie surface (from Options > Control surface), LED feedback (from the MIDI map window);
//   KEYBOARD  Launch keys and the C they start from (from Options > Launch keys).
// The Session keeps what serves while playing (Pads: patterns or drums) and an entry that opens the
// tab; Options keeps MIDI learn and MIDI map, about every control and not one controller.
#include <algorithm>
#include <cstdio>

#include "plugincore/Controllers.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::MenuItem;

namespace {
// The C the Launch keys' white keys start from, and its note.
constexpr std::pair<const char*, const char*> kLaunchFrom[] = {
    {"From C1", "24"}, {"From C2", "36"}, {"From C3", "48"}, {"From C4", "60"}};
constexpr const char* kChromatic = "C2 to G2 patterns, G#2 to B2 banks";
constexpr const char* kWhiteKeys = "White keys patterns, black keys banks";

// The index of a PORTS row by its id ("setPort1" is 0), -1 for another row.
int portRow(std::string_view id) {
    if (id.size() != 8 || id.substr(0, 7) != "setPort" || id[7] < '1' || id[7] > '8') return -1;
    return id[7] - '1';
}

// The WINDOWS frame: a row per window, its key in the preferences "ctrlWin:<port>".
constexpr std::pair<const char*, const char*> kWinRows[] = {{"setWinMain", "main"},
                                                            {"setWinSession", "session"},
                                                            {"setWinTracker", "tracker"},
                                                            {"setWinSequencer", "sequencer"},
                                                            {"setWinPianoRoll", "pianoroll"},
                                                            {"setWinMixer", "mixer"}};
const char* winOf(std::string_view id) {
    for (const auto& [row, key] : kWinRows)
        if (id == row) return key;
    return nullptr;
}

MenuItem entry(std::string label, std::function<void()> pick, bool raw = false) {
    MenuItem e;
    e.label = std::move(label);
    e.pick = std::move(pick);
    e.raw = raw;
    return e;
}
}  // namespace

void MainWindow::openControllers() {
    settings_.show();
    settings_.showTab(settings_.tabOf("setCtrlPort"));
}

std::vector<MenuItem> MainWindow::controllerItemsOf(std::string_view id, int& checked) {
    SessionWindow& s = session_;
    checked = -1;
    std::vector<MenuItem> v;
    if (id == "setCtrlPort") {  // the controllers set here; Detect gives a port pressed the role Controller
        const std::vector<std::string> ports = s.settablePorts();
        const std::string now = editedController();
        for (const std::string& p : ports) {
            if (p == now) checked = int(v.size());
            v.push_back(entry(p, [this, p] {
                ctrlEdited_ = p;
                settings_.refresh();
            }, true));
        }
        if (ports.empty()) {
            MenuItem none = entry("No controller: give a port the role Controller in PORTS", {});
            none.disabled = true;
            v.push_back(std::move(none));
        }
        v.push_back(MenuItem::separatorItem());
        v.push_back(entry("Detect: press a pad...", [this] { scout_.detect(PortScout::Role::Grid); }));
        return v;
    }
    if (const int port = portRow(id); port >= 0) {  // a port's role
        const std::vector<MidiPortRow>& rows = midiPortRows();
        if (port >= int(rows.size())) return v;
        const MidiPortRow& p = rows[size_t(port)];
        const std::string now = portRole(p);
        // In a host, the host lends its ports to the instrument: no Off there.
        // Controller: the port with its file, beside the others (several at once).
        // Screen: the port of a keyboard's screen, offered where its file says so.
        const plugin::ControllerDef* file = plugin::controllerForPort(controllers(), p.name);
        for (const char* role : {"Keyboard", "Controller", "Mackie surface", "Mackie extender", "Screen", "Off"}) {
            if (p.id.empty() && std::string_view(role) == "Off") continue;
            if (std::string_view(role) == "Screen" && !(file && file->screen) && now != role) continue;
            if (now == role) checked = int(v.size());
            v.push_back(entry(role, [this, name = p.name, r = std::string(role)] { setPortRole(name, r); }));
        }
        return v;
    }
    // A window's own controller (Indus, 16/12/2026 11:11, « la liste des fonctions sur lesquelles on définit
    // le contrôleur »): None, then the ports with the Controller role; one controller a window, several windows a
    // controller; then whether a pad or a button of it brings its window in front.
    if (const char* win = winOf(id)) {
        const std::string mine = windowController(win);
        checked = gemui::kNoMarks;
        MenuItem none = entry("Any controller", [this, w = std::string(win)] {
            setWindowController(w, "");
            host_.setPreference("ctrlWinOff:" + w, "");
        });
        none.marked = mine.empty();
        v.push_back(std::move(none));
        // No controller at all on this window (Indus, 16/12/2026 14:44): the controllers that follow the window in
        // front stay on the window they were on.
        MenuItem off = entry("None", [this, w = std::string(win)] {
            setWindowController(w, "");
            host_.setPreference("ctrlWinOff:" + w, "1");
        });
        off.marked = mine.empty() && host_.preference("ctrlWinOff:" + std::string(win), "") == "1";
        if (off.marked) v.back().marked = false;
        v.push_back(std::move(off));
        bool any = false;
        for (const MidiPortRow& p : midiPortRows()) {
            // The keyboards too (Indus, 23/12/2026 11:35, « Les "Keyboard" devraient pouvoir gérer la
            // fenêtre principale, le piano roll, le tracker, ... »).
            const std::string r = portRole(p);
            if (r != "Controller" && r != "Keyboard") continue;
            if (!any) v.push_back(MenuItem::separatorItem());
            any = true;
            MenuItem e = entry(p.name, [this, w = std::string(win), name = p.name] { setWindowController(w, name); }, true);
            e.marked = p.name == mine;
            // A keyboard in a host (review): the DAW plays it on the track already.
            if (r == "Keyboard" && !host_.standalone()) {
                e.disabled = true;
                e.why = "In a DAW, the keyboard plays on the track: give it a window in the standalone application";
            }
            v.push_back(std::move(e));
        }
        v.push_back(MenuItem::separatorItem());
        MenuItem raise = entry("Comes in front on a pad or button", [this, mine] {
            session_.setRaises(mine, !session_.raises(mine));
        });
        raise.marked = !mine.empty() && session_.raises(mine);
        // The main window stays under the other windows: nothing to bring in front.
        raise.disabled = mine.empty() || std::string_view(win) == "main";
        raise.why = mine.empty() ? "No controller of its own" : "The main window stays under the other windows";
        if (std::string_view(win) == "main") raise.marked = false;
        v.push_back(std::move(raise));
        return v;
    }
    if (id == "setCtrlSurfaceXt") {  // its extender: automatic, none or a port
        const std::string chosen = surfaceXt_.choice();
        v.push_back(entry("Automatic (Extender)", [this] { surfaceXt_.setChoice(""); }));
        v.push_back(entry("None", [this] { surfaceXt_.setChoice("-"); }));
        checked = chosen.empty() ? 0 : chosen == "-" ? 1 : -1;
        host_.selectSurface(1);
        const std::vector<std::string> ports = host_.surfacePorts();
        host_.selectSurface(0);
        if (!ports.empty()) v.push_back(MenuItem::separatorItem());
        for (const std::string& p : ports) {
            if (p == surface_.port()) continue;
            if (chosen == p) checked = gemui::nextPickIndex(v);
            v.push_back(entry(p, [this, p] { surfaceXt_.setChoice(p); }, true));
        }
        return v;
    }
    // The file in two parts (Indus, 17/12/2026 21:47, « Une Brand avec les marques et une Model avec les
    // modèles »): Automatic, None and the brands, then what the Session's menu did with the files; the models of the
    // brand.
    if (id == "setCtrlFile") {
        const std::string brand = controllerBrand();
        const std::string want = s.gridPort().empty() ? std::string() : host_.preference("ctrl:" + s.gridPort(), "");
        for (const plugin::ControllerDef& d : controllers()) {
            if (brandOf(d) != brand) continue;
            if (want == d.id) checked = gemui::nextPickIndex(v);
            v.push_back(entry(d.name + (d.factory() ? "" : " *"), [this, &s, id = d.id] {
                ctrlBrand_.clear();
                s.setControllerFile(id);
            }, true));
        }
        return v;
    }
    if (id == "setCtrlBrand") {
        const std::string want = s.gridPort().empty() ? std::string() : host_.preference("ctrl:" + s.gridPort(), "");
        const plugin::ControllerDef* match = s.gridPort().empty() ? nullptr : s.fileForPort(s.gridPort());
        MenuItem automatic = entry(match ? langs_.translate("Automatic") + ": " + brandOf(*match) : "Automatic", [this, &s] {
            ctrlBrand_.clear();
            s.setControllerFile("");
        }, match != nullptr);
        if (want.empty()) checked = 0;
        v.push_back(std::move(automatic));
        v.push_back(entry("None", [this, &s] {
            ctrlBrand_.clear();
            s.setControllerFile("-");
        }));
        if (want == "-") checked = 1;
        v.push_back(MenuItem::separatorItem());
        const std::string now = want.empty() || want == "-" ? std::string() : controllerBrand();
        std::vector<std::string> brands;
        for (const plugin::ControllerDef& d : controllers())
            if (std::find(brands.begin(), brands.end(), brandOf(d)) == brands.end()) brands.push_back(brandOf(d));
        for (const std::string& b : brands) {
            if (b == now) checked = gemui::nextPickIndex(v);
            // A brand of one model: that model at once; otherwise the Model row to choose from.
            v.push_back(entry(b, [this, &s, b] {
                const plugin::ControllerDef* only = nullptr;
                int n = 0;
                for (const plugin::ControllerDef& d : controllers())
                    if (brandOf(d) == b && n++ == 0) only = &d;
                if (const plugin::ControllerDef* cur = s.controllerDef(); cur && brandOf(*cur) == b &&
                    host_.preference("ctrl:" + s.gridPort(), "") == cur->id) {
                    ctrlBrand_.clear();
                } else if (n == 1) {
                    ctrlBrand_.clear();
                    s.setControllerFile(only->id);
                } else {
                    ctrlBrand_ = b;
                    ctrlBrandPort_ = s.gridPort();
                }
            }, b != "Other"));
        }
        return v;
    }
    if (id == "setCtrlFiles") {  // out of the Brand menu, for the developers
        v.push_back(entry("Reload controller files", [this] { reloadControllers(); }));
        MenuItem open = entry("Open the controllers folder", [this] { openControllersFolder(); });
        open.disabled = host_.controllersFolder().empty();
        open.why = "No folder of controllers here";
        v.push_back(std::move(open));
        const plugin::ControllerDef* def = s.controllerDef();
        MenuItem copy = entry("Copy this file to my folder", [&s] { s.copyControllerFile(); });
        copy.disabled = !def || !def->factory() || host_.controllersFolder().empty();
        copy.why = "No factory file in use";
        v.push_back(std::move(copy));
        // One file to exchange.
        v.push_back(MenuItem::separatorItem());
        MenuItem out = entry("Export controller...", [this] { exportController(); });
        out.disabled = !def;
        out.why = "No controller file in use";
        v.push_back(std::move(out));
        MenuItem in = entry("Import controller...", [this] { chooseControllerToImport(); });
        in.disabled = host_.controllersFolder().empty();
        in.why = "No folder of controllers here";
        v.push_back(std::move(in));
        return v;
    }
    if (id == "setCtrlProject") {  // the ports and roles saved with the project, given back at its opening
        v.push_back(entry("Off", [this] { host_.setPreference("ctrlProject", "0"); }));
        v.push_back(entry("On", [this] { host_.setPreference("ctrlProject", "1"); }));
        checked = host_.preference("ctrlProject", "1") != "0" ? 1 : 0;
        return v;
    }
    if (id == "setCtrlStatus") {  // the details of the file's test
        const plugin::ControllerDef* d = s.controllerDef();
        const std::string t = d ? d->statusDetails() : std::string();
        MenuItem e = t.empty() ? entry("Written from the maker's guide, not tried on the device", {})
                               : entry(t, {}, true);
        e.disabled = true;
        v.push_back(std::move(e));
        return v;
    }
    if (id == "setCtrlScript") {
        v.push_back(entry("Script log...", [&s] { s.showControllerLog(); }));  // its name
        return v;
    }
    if (id == "setCtrlRows") return s.sizeItems(true, checked);
    if (id == "setCtrlCols") return s.sizeItems(false, checked);
    if (id == "setCtrlNote") {
        v.push_back(entry("Note of the bottom left pad...", [&s] { s.firstNoteBox(); }));
        return v;
    }
    if (id == "setCtrlScenes" || id == "setCtrlNav") {  // On and Off: a check box
        const bool scenes = id == "setCtrlScenes";
        const bool on = scenes ? s.gridScenes() : s.gridNav();
        v.push_back(entry("Off", [&s, scenes] {
            s.setControllerOptions(scenes ? false : s.gridScenes(), scenes ? s.gridNav() : false);
        }));
        v.push_back(entry("On", [&s, scenes] {
            s.setControllerOptions(scenes ? true : s.gridScenes(), scenes ? s.gridNav() : true);
        }));
        checked = on ? 1 : 0;
        return v;
    }
    if (id == "setCtrlTest") {
        v.push_back(entry("Test the lights (2 s)", [&s] { s.testLights(); }));
        // The check assistant: its report to send, and the file of an unknown grid; in the DEVELOPER frame
        // now, with the test of the lights.
        v.push_back(entry("Check pad by pad...", [&s] { s.startCheck(false); }));
        v.push_back(entry("Learn a new grid...", [&s] { s.startCheck(true); }));
        v.push_back(entry("Learn a keyboard...", [&s] { s.startKeyboardLearn(); }));
        return v;
    }
    if (id == "setCtrlScale") {  // the scales, then the root
        const int k = s.scale(), root = s.scaleRoot();
        for (int i = 0; i < SessionWindow::kScales; ++i)
            v.push_back(entry(SessionWindow::scaleName(i), [this, i] { session_.setScale(i, session_.scaleRoot()); }));
        checked = k;
        v.push_back(MenuItem::separatorItem());
        MenuItem r;
        r.label = "Root";
        r.subMarks = true;
        r.subCur = root;
        static constexpr const char* kNotes[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        for (int n = 0; n < 12; ++n) r.sub.push_back(entry(kNotes[n], [this, n] { session_.setScale(session_.scale(), n); }, true));
        v.push_back(std::move(r));
        return v;
    }
    if (id == "setCtrlRepeat") {
        v.push_back(entry("Off", [this] { session_.setRepeat(0); }));
        for (int r = 1; r <= SessionWindow::kRepeatRates; ++r)
            v.push_back(entry(SessionWindow::repeatName(r), [this, r] { session_.setRepeat(r); }, true));
        checked = s.repeatRate();
        return v;
    }
    if (id == "setCtrlSession") {  // the pads turned a quarter, as the window's Layout by default
        const auto set = [this](int o) { session_.setOrientation(o, session_.trackerVertical()); };
        v.push_back(entry("As the window", [set] { set(-1); }));
        v.push_back(entry("Vertical", [set] { set(0); }));
        v.push_back(entry("Horizontal", [set] { set(1); }));
        checked = s.sessionOrient() + 1;
        return v;
    }
    if (id == "setCtrlTracker") {  // the pads turned a quarter
        const auto set = [this](bool vertical) { session_.setOrientation(session_.sessionOrient(), vertical); };
        v.push_back(entry("Vertical", [set] { set(true); }));
        v.push_back(entry("Horizontal", [set] { set(false); }));
        checked = s.trackerVertical() ? 0 : 1;
        return v;
    }
    if (id == "setCtrlDev") {  // the DEVELOPER frame grows or shrinks
        const auto set = [this](const char* on) {
            host_.setPreference("ctrlDev", on);
            settings_.showTab(settings_.tab());
        };
        v.push_back(entry("Off", [set] { set("0"); }));
        v.push_back(entry("On", [set] { set("1"); }));
        checked = host_.preference("ctrlDev", "0") == "1" ? 1 : 0;
        return v;
    }
    if (id == "setCtrlJoin") {
        const auto set = [this](const char* on) {
            host_.setPreference("ctrlJoin", on);
            session_.refresh();
        };
        v.push_back(entry("Off", [set] { set("0"); }));
        v.push_back(entry("On", [set] { set("1"); }));
        checked = host_.preference("ctrlJoin", "1") == "1" ? 1 : 0;
        return v;
    }
    if (id == "setCtrlClosed") {
        v.push_back(entry("Off", [this] { host_.setPreference("ctrlClosed", "0"); }));
        v.push_back(entry("On", [this] { host_.setPreference("ctrlClosed", "1"); }));
        checked = host_.preference("ctrlClosed", "1") == "1" ? 1 : 0;
        return v;
    }
    if (id == "setCtrlSurface") {  // the Mixer on a Mackie Control surface: automatic, none or a port
        const std::string chosen = surface_.choice();
        v.push_back(entry("Automatic (Mackie Control)", [this] { surface_.setChoice(""); }));
        v.push_back(entry("None", [this] { surface_.setChoice("-"); }));
        checked = chosen.empty() ? 0 : chosen == "-" ? 1 : -1;
        const std::vector<std::string> ports = host_.surfacePorts();
        if (!ports.empty()) v.push_back(MenuItem::separatorItem());
        for (const std::string& p : ports) {
            if (chosen == p) checked = gemui::nextPickIndex(v);
            v.push_back(entry(p, [this, p] { surface_.setChoice(p); }, true));
        }
        v.push_back(MenuItem::separatorItem());
        v.push_back(entry("Detect: move a fader...", [this] { scout_.detect(PortScout::Role::Surface); }));
        return v;
    }
    if (id == "setCtrlFeedback") {  // the values of the MIDI map sent back
        const std::vector<std::string> ports = host_.feedbackPorts();
        const std::string cur = host_.preference("midiFeedbackPort", "");
        v.push_back(entry("None", [this] { setFeedbackPort(""); }));
        checked = cur.empty() ? 0 : -1;
        for (const std::string& p : ports) {
            if (p == cur) checked = int(v.size());
            v.push_back(entry(p, [this, p] { setFeedbackPort(p); }, true));
        }
        if (ports.empty()) {
            MenuItem none = entry("No MIDI output", nullptr);
            none.disabled = true;
            none.why = "No MIDI output on this computer";
            v.push_back(std::move(none));
        }
        return v;
    }
    if (id == "setLaunchKeys") {  // chromatic from C2, or white keys patterns and black keys banks
        const auto set = [this](const char* value) {
            host_.setPreference("launchKeys", value);
            pushCapture();
        };
        v.push_back(entry(kChromatic, [set] { set(""); }));
        v.push_back(entry(kWhiteKeys, [set] { set("keys"); }));
        checked = host_.preference("launchKeys", "") == "keys" ? 1 : 0;
        return v;
    }
    if (id == "setKnobPage") {
        // A page chosen here is every controller's, and no longer follows the windows.
        for (int k = 0; k < knobPages(); ++k)
            v.push_back(entry(knobPageName(k), [this, k] {
                if (knobFollow()) setKnobFollow(false);
                setKnobPage(k);
            }));
        v.push_back(MenuItem::separatorItem());
        v.push_back(entry("Follow the window", [this] { setKnobFollow(true); }));
        checked = knobFollow() ? int(v.size()) - 1 : knobPage();
        return v;
    }
    if (id == "setLaunchFrom") {
        const std::string first = host_.preference("launchFirst", "36");
        for (const auto& [label, note] : kLaunchFrom) {
            if (first == note) checked = int(v.size());
            v.push_back(entry(label, [this, n = std::string(note)] {
                host_.setPreference("launchFirst", n);
                pushCapture();
            }));
        }
        return v;
    }
    return v;
}

// The text of a button whose menu has no entry checked for the value (the file's name, the script's state, the
// numbers); "" for the others, whose checked entry is shown.
std::string MainWindow::controllerValueOf(std::string_view id) const {
    const SessionWindow& s = session_;
    const bool off = s.gridPort().empty();
    // Listening for a pad or a fader: the seconds left.
    if (id == "setCtrlPort" && scout_.detecting() == PortScout::Role::Grid)
        return "Press a pad... " + std::to_string(scout_.secondsLeft()) + " s";
    if (id == "setCtrlSurface" && scout_.detecting() == PortScout::Role::Surface)
        return "Move a fader... " + std::to_string(scout_.secondsLeft()) + " s";
    if (const int port = portRow(id); port >= 0) {
        const std::vector<MidiPortRow>& rows = midiPortRows();
        if (port >= int(rows.size())) return {};
        const std::string role = portRole(rows[size_t(port)]);
        // Its role alone: a controller may serve several windows, which the WINDOWS frame shows (Indus, 26/12/2026
        // 13:38, in the place's names after it).
        return role;
    }
    if (const char* win = winOf(id)) {
        const std::string mine = windowController(win);
        if (!mine.empty()) return mine;
        return host_.preference("ctrlWinOff:" + std::string(win), "") == "1" ? std::string("None") : std::string("Any controller");
    }
    if (id == "setCtrlPort") {
        const std::string e = editedController();
        return e.empty() ? std::string("None") : e;
    }
    // A port chosen by its name, even unplugged or turned off for now (its menu lists the ports there).
    if (id == "setCtrlSurface") {
        const std::string c = surface_.choice();
        return c.empty() || c == "-" ? std::string() : c;
    }
    if (id == "setCtrlSurfaceXt") {
        const std::string c = surfaceXt_.choice();
        return c.empty() || c == "-" ? std::string() : c;
    }
    if (id == "setCtrlBrand") {
        const std::string want = off ? std::string("-") : host_.preference("ctrl:" + s.gridPort(), "");
        if (want == "-") return "None";
        if (brandPending()) return ctrlBrand_;
        if (want.empty()) return "Automatic";
        const plugin::ControllerDef* d = s.controllerDef();
        return d ? brandOf(*d) : std::string("Automatic");
    }
    if (id == "setCtrlFile") {
        if (brandPending()) return "Choose a model";
        if (const plugin::ControllerDef* d = s.controllerDef()) return d->name + (d->factory() ? "" : " *");
        return "None";
    }
    if (id == "setCtrlStatus") {
        const plugin::ControllerDef* d = s.controllerDef();
        return d ? plugin::ControllerDef::statusWord(d->status.level) : "None";
    }
    if (id == "setCtrlScript") {
        const plugin::ControllerScript* sc = s.controllerScript();
        return !sc ? "None" : sc->failed() ? "Error" : "Running";
    }
    if (id == "setCtrlRows") return std::to_string(s.controllerLayout().rows);
    if (id == "setCtrlCols") return std::to_string(s.controllerLayout().cols);
    if (id == "setCtrlNote") return std::to_string(s.controllerLayout().firstNote);
    if (id == "setCtrlTest") return "Lights, pad by pad...";
    if (id == "setCtrlFiles") return "Reload, export...";
    return {};
}

bool MainWindow::controllerEnabledOf(std::string_view id) const {
    const SessionWindow& s = session_;
    const bool port = !s.gridPort().empty();
    const plugin::ControllerDef* def = s.controllerDef();
    const plugin::GridLayout& g = s.controllerLayout();
    if (id == "setCtrlBrand" || id == "setCtrlTest") return port;
    if (id == "setCtrlFile") return port && !controllerBrand().empty();
    if (id == "setCtrlScript") return s.controllerScript() || !controllerErrors().empty();
    if (id == "setCtrlStatus") return def != nullptr;
    if (id == "setCtrlRows" || id == "setCtrlCols" || id == "setCtrlNote") return port && !(def && def->grid);
    if (id == "setCtrlScenes") return port && g.buttons.scenes.empty();  // the controller's own buttons
    if (id == "setCtrlNav") return port && !g.buttons.any();
    if (id == "setCtrlSession" || id == "setCtrlTracker") return s.orientable();
    if (id == "setLaunchFrom") return host_.preference("launchKeys", "") == "keys";
    if (id == "setCtrlClosed") return !host_.standalone();  // the application's window is never closed alone
    return true;
}

// A row's value as Cancel notes it, and puts it back as its menu would set it.
std::string MainWindow::controllerSavedOf(std::string_view id) const {
    const SessionWindow& s = session_;
    const plugin::GridLayout& g = s.controllerLayout();
    if (id == "setCtrlPort") return {};  // a choice of what to show; Detect's role is the port's row
    if (id == "setCtrlFile") return s.gridPort().empty() ? std::string() : host_.preference("ctrl:" + s.gridPort(), "");
    if (id == "setCtrlBrand") return {};  // the file itself is the Model row's
    if (id == "setCtrlRows") return std::to_string(g.rows);
    if (id == "setCtrlCols") return std::to_string(g.cols);
    if (id == "setCtrlNote") return std::to_string(g.firstNote);
    if (id == "setCtrlScenes") return s.gridScenes() ? "1" : "0";
    if (id == "setCtrlNav") return s.gridNav() ? "1" : "0";
    if (id == "setCtrlSurface") return surface_.choice();
    if (id == "setCtrlSurfaceXt") return surfaceXt_.choice();
    if (const int port = portRow(id); port >= 0) {
        const std::vector<MidiPortRow>& rows = midiPortRows();
        return port < int(rows.size()) ? rows[size_t(port)].name + "\n" + portRole(rows[size_t(port)]) : std::string();
    }
    if (const char* win = winOf(id)) {  // its controller and whether it comes in front
        const std::string mine = windowController(win);
        // Then None (review).
        return mine + "\n" + (mine.empty() || session_.raises(mine) ? "1" : "0") + "\n" +
               host_.preference("ctrlWinOff:" + std::string(win), "");
    }
    if (id == "setCtrlFeedback") return host_.preference("midiFeedbackPort", "");
    if (id == "setLaunchKeys") return host_.preference("launchKeys", "");
    if (id == "setLaunchFrom") return host_.preference("launchFirst", "36");
    if (id == "setCtrlClosed") return host_.preference("ctrlClosed", "1");
    if (id == "setKnobPage") return knobFollow() ? std::string("follow") : std::to_string(knobPage());
    if (id == "setCtrlScale") return std::to_string(s.scale()) + "," + std::to_string(s.scaleRoot());
    if (id == "setCtrlRepeat") return std::to_string(s.repeatRate());
    if (id == "setCtrlJoin") return host_.preference("ctrlJoin", "1");
    if (id == "setCtrlDev") return host_.preference("ctrlDev", "0");
    if (id == "setCtrlProject") return host_.preference("ctrlProject", "1") != "0" ? "1" : "0";
    if (id == "setCtrlSession" || id == "setCtrlTracker")
        return std::to_string(s.sessionOrient()) + "," + (s.trackerVertical() ? "1" : "0");
    return {};  // the script and the test change nothing
}

void MainWindow::controllerRestoreOf(std::string_view id, const std::string& value) {
    SessionWindow& s = session_;
    int n = 0;
    const bool number = std::sscanf(value.c_str(), "%d", &n) == 1;
    if (id == "setCtrlFile") {
        ctrlBrand_.clear();
        s.setControllerFile(value);
    } else if ((id == "setCtrlRows" || id == "setCtrlCols" || id == "setCtrlNote") && number) {
        plugin::GridLayout g = s.controllerLayout();
        (id == "setCtrlRows" ? g.rows : id == "setCtrlCols" ? g.cols : g.firstNote) = n;
        s.setLayout(g);
    } else if (id == "setCtrlScenes") {
        s.setControllerOptions(value == "1", s.gridNav());
    } else if (id == "setCtrlNav") {
        s.setControllerOptions(s.gridScenes(), value == "1");
    } else if (id == "setCtrlSurface") {
        surface_.setChoice(value);
    } else if (id == "setCtrlSurfaceXt") {
        surfaceXt_.setChoice(value);
    } else if (id == "setCtrlFeedback") {
        setFeedbackPort(value);
    } else if (const char* win = winOf(id)) {
        const size_t nl = value.find('\n');
        const std::string port = value.substr(0, nl);
        setWindowController(win, port);
        if (!port.empty() && nl != std::string::npos) session_.setRaises(port, value.substr(nl + 1, 1) != "0");
        const size_t nl2 = nl == std::string::npos ? nl : value.find('\n', nl + 1);
        host_.setPreference("ctrlWinOff:" + std::string(win), nl2 == std::string::npos ? "" : value.substr(nl2 + 1));
    } else if (portRow(id) >= 0) {  // the port's name, then its role
        if (const size_t nl = value.find('\n'); nl != std::string::npos)
            setPortRole(value.substr(0, nl), value.substr(nl + 1));
    } else if (id == "setCtrlClosed") {
        host_.setPreference("ctrlClosed", value);
    } else if (id == "setCtrlScale") {
        int k = 0, root = 0;
        if (std::sscanf(value.c_str(), "%d,%d", &k, &root) == 2 && (k != s.scale() || root != s.scaleRoot()))
            s.setScale(k, root);
    } else if (id == "setCtrlRepeat" && number) {
        if (n != s.repeatRate()) s.setRepeat(n);
    } else if (id == "setCtrlJoin") {
        host_.setPreference("ctrlJoin", value);
    } else if (id == "setCtrlDev") {
        host_.setPreference("ctrlDev", value);
    } else if (id == "setCtrlProject") {
        host_.setPreference("ctrlProject", value);
    } else if (id == "setCtrlSession" || id == "setCtrlTracker") {
        int a = 0, b = 0;
        if (std::sscanf(value.c_str(), "%d,%d", &a, &b) == 2) s.setOrientation(a, b == 1);
    } else if (id == "setKnobPage") {
        if (value == "follow") {
            if (!knobFollow()) setKnobFollow(true);
        } else if (number) {
            if (knobFollow()) setKnobFollow(false);
            if (n != knobPage()) setKnobPage(n);
        }
    } else if (id == "setLaunchKeys" || id == "setLaunchFrom") {
        host_.setPreference(id == "setLaunchKeys" ? "launchKeys" : "launchFirst", value);
        pushCapture();
    }
}

}  // namespace stym::pluginui

namespace stym::pluginui {

// The PORTS frame (Indus, 12/12/2026 21:27): the MIDI inputs turned on in Audio/MIDI settings in the
// standalone application (those turned off are not listed: Indus, 13/12/2026 20:42), or as the host lends them.
const std::vector<MainWindow::MidiPortRow>& MainWindow::midiPortRows() const {
    if (nowMs_ - portRowsAt_ < 500 && nowMs_ >= portRowsAt_) return portRows_;
    portRowsAt_ = nowMs_;
    portRows_.clear();
    const Host::AudioDevices d = host_.audioDevices();
    if (!d.midi.empty()) {
        for (const auto& m : d.midi) {
            // A port that a grid, a controller or a surface holds has its input off while they read it: still listed.
            const bool held = session_.gridPort() == m.name || session_.isController(m.name) ||
                              surface_.port() == m.name || surface_.choice() == m.name ||
                              surfaceXt_.port() == m.name || surfaceXt_.choice() == m.name;
            if (m.on || held) portRows_.push_back({m.name, m.id, m.on});
        }
    } else {
        for (const std::string& p : host_.gridPorts()) portRows_.push_back({p, {}, true});
    }
    return portRows_;
}

int MainWindow::controllerPorts() const { return int(midiPortRows().size()); }

std::string MainWindow::controllerLabel(std::string_view id) const {
    const int port = portRow(id);
    const std::vector<MidiPortRow>& rows = midiPortRows();
    if (port < 0 || port >= int(rows.size())) return {};
    std::string name = rows[size_t(port)].name;
    if (name.size() > 24) name = name.substr(0, 23) + "~";  // a long name cut, the whole of it in the menu's title
    return name;
}

// What a port does now: the grid's, the surface's (chosen, or found by Automatic), otherwise the instrument's while its
// input is on.
std::string MainWindow::portRole(const MidiPortRow& p) const {
    if (session_.isScreen(p.name)) return "Screen";
    if (session_.isKeyboard(p.name)) return "Keyboard";  // given a window
    if (session_.isController(p.name)) return "Controller";
    if (surface_.port() == p.name || surface_.choice() == p.name) return "Mackie surface";
    if (surfaceXt_.port() == p.name || surfaceXt_.choice() == p.name) return "Mackie extender";
    return p.on ? "Keyboard" : "Off";
}

// Gives a port its role: taken from the grid or the surface that had it, its input turned on or off (the
// standalone's); the grid's or the surface's own port opened on it.
void MainWindow::setPortRole(const std::string& port, const std::string& role) {
    std::string id;
    for (const MidiPortRow& p : midiPortRows())
        if (p.name == port) id = p.id;
    // The extra controllers' ports, one a line.
    // The role Screen: closed for any other role, kept from opening again by itself ("ctrlScreen:<port>").
    if (session_.isScreen(port)) session_.closeExtra(port);
    if (session_.isKeyboard(port) && role != "Keyboard") session_.closeExtra(port);
    if (const plugin::ControllerDef* f = plugin::controllerForPort(controllers(), port); f && f->screen)
        host_.setPreference("ctrlScreen:" + port, role == "Screen" ? "" : "0");
    const auto extras = [this](const std::string& drop, const std::string& add) {
        std::string v;
        for (const std::string& p : session_.extraPorts())
            if (p != drop) v += (v.empty() ? "" : "\n") + p;
        const auto has = session_.extraPorts();
        if (!add.empty() && std::find(has.begin(), has.end(), add) == has.end()) v += (v.empty() ? "" : "\n") + add;
        host_.setPreference("ctrlPorts", v);
    };
    if (role != "Controller" && session_.gridPort() == port) {
        session_.openController("");
        host_.setPreference("gridPort", "");
        host_.setPreference("gridAuto", "0");  // not opened again by itself
    }
    // No longer a controller: no window of its own either (review).
    // A keyboard keeps it.
    if (role != "Controller" && role != "Keyboard" && !session_.dedication(port).empty()) session_.setDedication(port, "");
    if (role != "Controller" && session_.isController(port) && session_.gridPort() != port && !session_.isKeyboard(port)) {
        session_.closeExtra(port);
        extras(port, "");
    }
    if (role != "Mackie surface" && (surface_.port() == port || surface_.choice() == port)) surface_.setChoice("-");
    if (role != "Mackie extender" && (surfaceXt_.port() == port || surfaceXt_.choice() == port)) surfaceXt_.setChoice("-");
    if (scout_.detecting() != PortScout::Role::None) scout_.stop();
    // The input on for every role but Off: the grid and the surface take the ports turned on.
    if (!id.empty()) host_.setMidiInput(id, role != "Off");
    portRowsAt_ = -1e9;
    if (role == "Controller" && !session_.isController(port)) {
        if (session_.gridPort().empty()) {  // the first controller
            if (session_.openController(port)) host_.setPreference("gridPort", port);
        } else if (session_.openExtra(port)) {  // another beside it
            extras("", port);
        }
    } else if (role == "Mackie surface" && surface_.choice() != port) {
        surface_.setChoice(port);
    } else if (role == "Mackie extender" && surfaceXt_.choice() != port) {
        surfaceXt_.setChoice(port);
    } else if (role == "Screen") {
        session_.openScreen(port);
    } else if (role == "Keyboard" && !session_.dedication(port).empty()) {
        session_.syncExtras();  // its window kept
    }
    portRowsAt_ = -1e9;
}

// The brand of a file: its vendor, "Other" without one.
std::string MainWindow::brandOf(const plugin::ControllerDef& d) { return d.vendor.empty() ? std::string("Other") : d.vendor; }

// A brand picked without its model yet, for the grid's port; Settings closed, it is forgotten and the rows
// show the file in use again (review: settingsClosed).
bool MainWindow::brandPending() const { return !ctrlBrand_.empty() && ctrlBrandPort_ == session_.gridPort(); }

void MainWindow::settingsClosed() { ctrlBrand_.clear(); }

// The brand whose models the Model row lists: the one just picked, otherwise the file's in use; "" for none.
std::string MainWindow::controllerBrand() const {
    if (brandPending()) return ctrlBrand_;
    const plugin::ControllerDef* d = session_.controllerDef();
    return d ? brandOf(*d) : std::string();
}

// The controller port dedicated to a window ("session"...), "" for none: the first port with the Controller
// role whose preference "ctrlWin:<port>" names it.
std::string MainWindow::windowController(const std::string& window) const {
    for (const MidiPortRow& p : midiPortRows())
        if (SessionWindow::dedicatedTo(session_.dedication(p.name), window))
            if (const std::string r = portRole(p); r == "Controller" || r == "Keyboard") return p.name;
    return {};
}

// One controller a window, several windows a controller (Indus, 17/12/2026 21:39, « Cela ne devrait pas être
// limité »): the window taken from the port that had it, added to the port's own.
void MainWindow::setWindowController(const std::string& window, const std::string& port) {
    const auto without = [&window](const std::string& list) {
        std::string out;
        for (size_t a = 0; a < list.size();) {
            size_t b = list.find(',', a);
            if (b == std::string::npos) b = list.size();
            if (const std::string k = list.substr(a, b - a); !k.empty() && k != window) out += (out.empty() ? "" : ",") + k;
            a = b + 1;
        }
        return out;
    };
    for (const MidiPortRow& p : midiPortRows())
        if (const std::string d = session_.dedication(p.name); p.name != port && SessionWindow::dedicatedTo(d, window))
            session_.setDedication(p.name, without(d));
    if (!port.empty()) {
        const std::string d = session_.dedication(port);
        if (!SessionWindow::dedicatedTo(d, window)) session_.setDedication(port, d.empty() ? window : d + "," + window);
        host_.setPreference("ctrlWinOff:" + window, "");
    }
    session_.syncExtras();  // a keyboard given a window opened at once, one without any closed
    session_.lightGrid();
}

std::string MainWindow::controllerSetup() const {
    std::string out;
    std::vector<std::string> here;
    for (const MidiPortRow& p : midiPortRows()) {
        out += p.name + '\t' + portRole(p) + '\t' + host_.preference("ctrl:" + p.name, "") + '\t' +
               session_.dedication(p.name) + '\t' + (session_.raises(p.name) ? "1" : "0") + '\n';
        here.push_back(p.name);
    }
    // The windows set to None (review): a line without port.
    std::string offs;
    for (const auto& [row, key] : kWinRows)
        if (host_.preference("ctrlWinOff:" + std::string(key), "") == "1") offs += (offs.empty() ? "" : ",") + std::string(key);
    if (!offs.empty()) out += "\tOff\t" + offs + '\n';
    // The ports of the project not plugged in now: kept as they were.
    const std::string& was = host_.extras().controllers;
    for (size_t a = 0; a < was.size();) {
        size_t b = was.find('\n', a);
        if (b == std::string::npos) b = was.size();
        const std::string line = was.substr(a, b - a);
        if (const std::string port = line.substr(0, line.find('\t'));
            !port.empty() && std::find(here.begin(), here.end(), port) == here.end())
            out += line + '\n';
        a = b + 1;
    }
    return out;
}

void MainWindow::applyControllerSetup(const std::string& setup) {
    if (setup.empty() || host_.preference("ctrlProject", "1") == "0") return;
    const std::vector<MidiPortRow> rows = midiPortRows();  // once (review of #79, O1)
    bool sawOff = false;
    for (size_t a = 0; a < setup.size();) {
        size_t b = setup.find('\n', a);
        if (b == std::string::npos) b = setup.size();
        const std::string line = setup.substr(a, b - a);
        a = b + 1;
        const size_t t1 = line.find('\t'), t2 = t1 == std::string::npos ? t1 : line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;
        if (t1 == 0) {  // the windows set to None (B4)
            sawOff = true;
            const std::string list = "," + line.substr(t2 + 1) + ",";
            for (const auto& [row, key] : kWinRows)
                host_.setPreference("ctrlWinOff:" + std::string(key),
                                    list.find("," + std::string(key) + ",") != std::string::npos ? "1" : "");
            continue;
        }
        // Port, role, file, then the window it is dedicated to and whether it brings it in front.
        const size_t t3 = line.find('\t', t2 + 1), t4 = t3 == std::string::npos ? t3 : line.find('\t', t3 + 1);
        const std::string port = line.substr(0, t1), role = line.substr(t1 + 1, t2 - t1 - 1),
                          file = line.substr(t2 + 1, t3 == std::string::npos ? std::string::npos : t3 - t2 - 1);
        if (t3 != std::string::npos) {
            const std::string ded = line.substr(t3 + 1, t4 == std::string::npos ? std::string::npos : t4 - t3 - 1);
            if (session_.dedication(port) != ded) session_.setDedication(port, ded);
            if (t4 != std::string::npos) session_.setRaises(port, line.substr(t4 + 1) != "0");
        }
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const MidiPortRow& p) { return p.name == port; });
        if (row == rows.end()) continue;  // not plugged in
        const bool fileChanged = host_.preference("ctrl:" + port, "") != file;
        if (fileChanged) host_.setPreference("ctrl:" + port, file);
        if (portRole(*row) != role) setPortRole(port, role);
        else if (fileChanged && session_.gridPort() == port) session_.openController(port);
        else if (fileChanged && session_.isController(port)) {
            session_.closeExtra(port);
            session_.openExtra(port);
        }
    }
    if (!sawOff)  // none set to None in the project
        for (const auto& [row, key] : kWinRows) host_.setPreference("ctrlWinOff:" + std::string(key), "");
    settings_.refresh();
}

// ------------------------------------------------------------------- Settings of (Indus, 26/12/2026 13:38)

namespace {
// The rows that show and set one controller: those of GRID and DEVELOPER, but its choice itself, the check box and
// the options of all the controllers.
constexpr std::string_view kPerController[] = {"setCtrlBrand", "setCtrlFile",  "setCtrlStatus", "setCtrlScript",
                                               "setCtrlRows",  "setCtrlCols",  "setCtrlNote",   "setCtrlScenes",
                                               "setCtrlNav",   "setCtrlTest",  "setCtrlSession", "setCtrlTracker",
                                               "setCtrlScale", "setCtrlRepeat", "setCtrlFiles"};
}  // namespace

bool MainWindow::perController(std::string_view id) {
    return std::find(std::begin(kPerController), std::end(kPerController), id) != std::end(kPerController);
}

// The controller whose settings are shown: the one chosen while it runs, else the first one.
std::string MainWindow::editedController() const {
    const std::vector<std::string> ports = session_.settablePorts();
    if (std::find(ports.begin(), ports.end(), ctrlEdited_) != ports.end()) return ctrlEdited_;
    return ports.empty() ? std::string() : ports.front();
}

// Every row of the controller shown read with one swap of the Session's controller, not three a row (O1).
void MainWindow::controllerReadAll(bool begin) {
    if (!begin) {
        if (ctrlRead_.depth > 0 && --ctrlRead_.depth == 0) ctrlRead_ = {};
        return;
    }
    if (ctrlRead_.depth++ > 0) return;
    ctrlRead_.port = editedController();
    onController(ctrlRead_.port, [&] {
        for (std::string_view id : kPerController) {
            const std::string k(id);
            ctrlRead_.value[k] = controllerValueOf(id);
            ctrlRead_.enabled[k] = controllerEnabledOf(id);
            int checked = -1;
            std::vector<MenuItem> v = controllerItemsOf(id, checked);
            ctrlRead_.items[k] = {std::move(v), checked};
        }
    });
}

std::vector<MenuItem> MainWindow::controllerItems(std::string_view id, int& checked) {
    if (!perController(id)) return controllerItemsOf(id, checked);
    std::string port;
    std::vector<MenuItem> v;
    if (const auto it = ctrlRead_.items.find(id); ctrlRead_.depth > 0 && it != ctrlRead_.items.end()) {
        port = ctrlRead_.port;
        v = it->second.first;
        checked = it->second.second;
    } else {
        port = editedController();
        onController(port, [&] { v = controllerItemsOf(id, checked); });
    }
    // Picked later: on the same controller.
    const std::function<void(std::vector<MenuItem>&)> wrap = [&](std::vector<MenuItem>& items) {
        for (MenuItem& e : items) {
            if (e.pick) e.pick = [this, port, f = std::move(e.pick)] { session_.asController(port, f); };
            wrap(e.sub);
        }
    };
    wrap(v);
    return v;
}

std::string MainWindow::controllerValue(std::string_view id) const {
    if (!perController(id)) return controllerValueOf(id);
    if (const auto it = ctrlRead_.value.find(id); ctrlRead_.depth > 0 && it != ctrlRead_.value.end()) return it->second;
    std::string out;
    onController(editedController(), [&] { out = controllerValueOf(id); });
    return out;
}

bool MainWindow::controllerEnabled(std::string_view id) const {
    if (!perController(id)) return controllerEnabledOf(id);
    if (const auto it = ctrlRead_.enabled.find(id); ctrlRead_.depth > 0 && it != ctrlRead_.enabled.end()) return it->second;
    bool out = false;
    onController(editedController(), [&] { out = controllerEnabledOf(id); });
    return out;
}

// Noted for every controller set here, each with its port (B1 of review: Cancel puts back the one changed after
// another was picked in Settings of too): "port\x1fvalue\x1e" each.
std::string MainWindow::controllerSaved(std::string_view id) const {
    if (!perController(id)) return controllerSavedOf(id);
    std::string out;
    for (const std::string& p : session_.settablePorts())
        onController(p, [&] { out += p + '\x1f' + controllerSavedOf(id) + '\x1e'; });
    return out;
}

// Put back on each controller noted that still runs, never on another one (B2 of review).
void MainWindow::controllerRestore(std::string_view id, const std::string& value) {
    if (!perController(id)) return controllerRestoreOf(id, value);
    size_t a = 0;
    while (a < value.size()) {
        size_t b = value.find('\x1e', a);
        if (b == std::string::npos) b = value.size();
        const std::string entry = value.substr(a, b - a);
        a = b + 1;
        const size_t at = entry.find('\x1f');
        if (at == std::string::npos) continue;
        const std::string port = entry.substr(0, at), v = entry.substr(at + 1);
        if (!session_.isController(port)) continue;
        session_.asController(port, [&] {
            if (controllerSavedOf(id) != v) controllerRestoreOf(id, v);
        });
    }
}

}  // namespace stym::pluginui
