// STYM2149 — pluginui: MIDI map window, the learned bindings and how each one moves its control
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Options > MIDI map (Indus, 18/11/2026, « Tu fais tout »): a row per binding of the map shown (the user's, shared by
// every project, or the project's own), with its message, its channel, its control, the part of the control's travel
// it covers and its direction, the takeover of an absolute knob, the encoder of a relative one, a button toggled or
// held, the feedback, and a button to learn it again or to remove it. Above: MIDI learn, several controls on one
// message, the map shown and learned into, the map that comes first, the presets of controllers, the commands to learn,
// the port the values go back to.
//
// By window or by controller (Indus, 27/12/2026): « Map by » Window lists the controls of one window, the
// learned ones and those of the controllers' files, with the port each one is heard on; Controller lists what one
// controller does, with the window of each control. A binding keeps the port it was learned on (a controller's own,
// or any port). The lines of a controller's file are grey and read only: a double-click copies one into the map
// shown, which then replaces it; a line replaced by a learned binding sits under it, red in Color, framed in
// monochrome. A click on a control's text frames the control for 2 s.
#pragma once
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "pluginui/OkCancel.h"
#include "plugincore/MidiLearn.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// A text of the window's rows that answers the mouse: a click, a double-click, the right button.
class MapLabel : public gemui::Label {
public:
    using gemui::Label::Label;
    std::function<void()> onClick, onDouble, onRight;
    bool acceptsMouse() const noexcept override { return onClick || onDouble || onRight; }
    // Only the press carries the real button (Widget.h): the release of a right click is not a click.
    void mouseDown(const gemui::MouseEvent& e) override {
        right_ = e.button == gemui::MouseButton::Right;
        if (right_ && onRight) onRight();
    }
    void mouseUp(const gemui::MouseEvent& e) override {
        if (!right_ && onClick && bounds().contains(e.pos)) onClick();
        right_ = false;
    }
    void mouseDoubleClick(const gemui::MouseEvent&) override {
        if (onDouble) onDouble();
    }

private:
    bool right_ = false;
};

class MidiMapWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 120, kY = 90;  // top-left corner before the user moves it
    static constexpr int kRows = 12;         // bindings per page

    explicit MidiMapWindow(MainWindow& main);

    void show();
    void refresh();  // reads the maps again (MainWindow::refresh, after each learn); nothing while closed
    // The project replaced (MainWindow::projectReplaced): the maps kept for Cancel are forgotten (the
    // project's belonged to the project gone) and the window, open, closes without putting anything back.
    void projectReplaced();

    void setPage(int p);
    int page() const noexcept { return page_; }

    // Controls (tests, captures): by row on the page.
    struct Row {
        gemui::Button key;   // the message: a click learns it again
        gemui::Button ch;    // channel: Any, 1 to 16
        MapLabel control{"", 16};  // a click frames the control
        gemui::Button port;        // by window: the port heard, Any or one
        MapLabel place{"", 16};    // by window, a controller's line: its port; by controller: the control's window
        // A line of a controller's file: its texts, grey (red or framed when a binding replaces it).
        MapLabel fKey{"", 16}, fCh{"", 16}, fRange{"", 16}, fTake{"", 16}, fEnc{"", 16}, fMode{"", 16};
        gemui::ValueField lo, hi;  // percent of the control's travel
        gemui::CheckBox inv;
        gemui::Button take;  // takeover (sliders)
        gemui::Button enc;   // encoder (CCs)
        gemui::Button mode;  // Toggle or Held (buttons)
        gemui::CheckBox fb;
        gemui::Button del{"X"};
    };
    Row& row(int r) noexcept { return rows_[size_t(r)]; }
    // A line of the list: a binding of the map shown (own: its index), or a line of a controller's file
    // (own -1, port: the controller's), replaced or not by a learned binding (by: what replaces it).
    struct Line {
        int own = -1;
        plugin::MidiBinding b;
        std::string port, by;
        int over = -1;  // the line of the binding that replaces it, when listed just above
    };
    const std::vector<Line>& lines() const noexcept { return lines_; }
    int lineAt(int r) const noexcept { return page_ * kRows + r; }
    // Map by: the window or the controller's port shown ("" any port), as the preferences keep them.
    bool byController() const;
    std::string windowShown() const;
    std::string portShown() const;
    std::vector<std::string> learnedPorts() const;
    void byListMenu();  // the Window or controller menu, under its button (public for the tests)
    void setByController(bool on);
    void setWindowShown(const std::string& name);
    void setPortShown(const std::string& port);
    void editLine(int line);     // a controller's line copied into the map shown, which replaces it
    void restoreLine(int line);  // the learned binding of the line removed, the controller's line back
    void copyToGlobal();         // every line of the controller shown into the user's map
    gemui::Button& copyButton() noexcept { return copy_; }
    // Show all (Indus, 27/12/2026 09:28): every control of the list framed at once while it is on.
    bool showingAll() const noexcept { return showAll_.checked(); }
    void setShowAll(bool on);
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

    // Names of the commands that can be learned ("cmd:..." ids) and their labels.
    static const std::vector<std::pair<std::string, std::string>>& commands();
    // Text of a control's id in the window and the tips ("Menu Edit > Undo", "Play/Stop", "ef").
    static std::string controlText(std::string_view id);

private:
    void build();
    void layout();
    int bindingAt(int r) const noexcept {
        const int l = lineAt(r);
        return l < int(lines_.size()) ? lines_[size_t(l)].own : -1;
    }
    void buildLines();
    void portMenu(int i, gemui::Widget& anchor);
    void lineMenu(int line, gemui::Widget& anchor);
    std::string portName(const std::string& port) const;  // the controller's name on a port, or the port's
    void paintOver(gemui::Painter& p) override;
    // The binding of a row, edited in the map shown (saved, the map in use rebuilt).
    void edit(int i, const std::function<void(plugin::MidiBinding&)>& change);
    // A menu of binding i acts only while i still names the binding it opened on (same key and control): a binding
    // learned or removed meanwhile does not shift it onto another one (review 22/11/2026, R62).
    void onlyOnBinding(int i, std::vector<gemui::MenuItem>& items) const;
    void chMenu(int i, gemui::Widget& anchor);
    void takeMenu(int i, gemui::Widget& anchor);
    void encMenu(int i, gemui::Widget& anchor);
    void modeMenu(int i, gemui::Widget& anchor);
    void mapMenu();
    void firstMenu();
    void presetsMenu();
    void commandMenu();

    MainWindow& m_;
    int page_ = 0;
    gemui::Button learn_{"MIDI learn"}, clear_{"Clear"};
    gemui::CheckBox stack_{"Several controls per message"};
    gemui::CheckBox marks_{"Marks"};
    gemui::CheckBox learnCh_{"Learn the channel"};
    gemui::Label labMap_{"Map"}, labFirst_{"First"};
    gemui::Button map_, first_, presets_{"Presets"}, command_{"Command"};
    gemui::Label labBy_{"Map by"};
    gemui::Button byWin_{"Window"}, byCtl_{"Controller"}, byList_, copy_{"Copy to Global"};
    gemui::CheckBox showAll_{"Show all"};  // a state, a check box (Indus, 27/12/2026 15:42)
    gemui::Label portLab_{"", 12}, note_{"Grey: from a controller's file, read only (double-click to change it)", 12};
    gemui::Label hPlace_{"Port", 12};
    std::vector<Line> lines_;
    gemui::Label hKey_{"Message", 12}, hCh_{"Ch", 12}, hControl_{"Control", 12}, hRange_{"Range %", 12},
        hInv_{"Inv", 12}, hTake_{"Takeover", 12}, hEnc_{"Encoder", 12}, hMode_{"Button", 12}, hFb_{"Back", 12};
    std::array<Row, kRows> rows_;
    gemui::Button prev_{"<"}, next_{">"};
    gemui::Label pageLab_;
    gemui::Label empty_{"Nothing learned yet: MIDI learn, then click a control and move a knob", 12};
    OkCancel okCancel_;
    struct Before {
        plugin::MidiMap user, project;
        uint8_t first = 0;
    };
    std::optional<Before> before_;  // the maps when the window opened (Cancel)
};

}  // namespace stym::pluginui
