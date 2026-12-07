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
        gemui::Label control{"", 16};
        gemui::ValueField lo, hi;  // percent of the control's travel
        gemui::CheckBox inv;
        gemui::Button take;  // takeover (sliders)
        gemui::Button enc;   // encoder (CCs)
        gemui::Button mode;  // Toggle or Held (buttons)
        gemui::CheckBox fb;
        gemui::Button del{"X"};
    };
    Row& row(int r) noexcept { return rows_[size_t(r)]; }
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

    // Names of the commands that can be learned ("cmd:..." ids) and their labels.
    static const std::vector<std::pair<std::string, std::string>>& commands();
    // Text of a control's id in the window and the tips ("Menu Edit > Undo", "Play/Stop", "ef").
    static std::string controlText(std::string_view id);

private:
    void build();
    void layout();
    int bindingAt(int r) const noexcept { return page_ * kRows + r; }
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
    void feedbackMenu();

    MainWindow& m_;
    int page_ = 0;
    gemui::Button learn_{"MIDI learn"}, clear_{"Clear"};
    gemui::CheckBox stack_{"Several controls per message"};
    gemui::CheckBox marks_{"Marks"};
    gemui::CheckBox learnCh_{"Learn the channel"};
    gemui::Label labMap_{"Map"}, labFirst_{"First"}, labFeedback_{"Feedback"};
    gemui::Button map_, first_, presets_{"Presets"}, command_{"Command"}, feedback_;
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
