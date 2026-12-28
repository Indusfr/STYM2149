// STYM2149 — pluginui: Drum Kit window (#kitWin of the prototype), the eight instruments of the Chipdrum generator
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Choice of the instrument (Kick to Tom 2), its settings (one slider and one value to type per setting, ranges from
// KITSPEC), Audition (preview of the instrument), Reset (factory values of the instrument), Kits (one of the 13
// factory banks) and the kit name (identical bank, otherwise Custom). The kit is shared by every track; it concerns
// only the Chipdrum: on another track, a note says so and the content is inert (.inert, 40 %). Positions and sizes:
// the prototype's CSS boxes at 100 % (window at 190, 150, as wide as its content).
//
// The kit lives in the non-automatable state (NonParamState::kit) and is recomputed live, even while playing. A
// slider drag, a typed value, Reset and Kits each make one undo step of the kit (pushKitUndo).
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "gemui/Controls.h"
#include "pluginui/OkCancel.h"
#include "pluginui/Widgets.h"
#include "ymengine/DrumKit.h"

namespace stym::pluginui {

class MainWindow;

// Kit name (kitLabel): the first identical factory bank, otherwise "Custom".
std::string kitLabel(const ymengine::KitParams& kit);

// Owned by MainWindow, used on the message thread. The instrument shown is EditorSession::kitInst, kept while the
// plugin instance lives.
class KitWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 190, kY = 150;  // #kitWin: left 190, top 150
    static constexpr int kMaxRows = 6;        // kick and toms: four settings, the release and the level

    explicit KitWindow(MainWindow& main);

    // Opens the window in front of the others (openKit).
    void show();
    // Reads the kit and the focused track's generator again (called by MainWindow::refresh); nothing while closed.
    void refresh();

    // Settings of the shown instrument: number (5 or 6), sliders and values (tests).
    int rows() const noexcept;
    const gemui::Slider& slider(int row) const { return rows_[size_t(row)].slider; }
    const gemui::ValueField& valueField(int row) const { return rows_[size_t(row)].value; }

    // Rectangle of an element by the prototype's id (captures, tests): "kitWin", "kitOff", "kitBody", "kitPlay",
    // "kitReset", "kitBank", "kitName", "kitChoke", and "kitInst0" to "kitInst7" for the instrument buttons.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

    // The same kit in the GENERATOR frame of a Chipdrum track (Indus, 04/11/2026 01:45), through these.
    // Name of instrument k (Kick to Tom 2); the instrument shown, here and in the frame (EditorSession::kitInst).
    static std::string_view instName(int k);
    static int rowsOf(int k);                         // settings of instrument k (5 or 6)
    static std::string_view rowLabel(int k, int row);  // label of its setting `row`
    int inst() const noexcept;  // 0 to ymengine::kDrumSlots - 1
    void selectInst(int k);     // shows instrument k here and in the frame (a session value, no undo step)
    // Setting `row` of the instrument shown: its label, its tooltip, its range and its value.
    struct RowView {
        std::string label, tip;
        int min = 0, max = 0, value = 0;
    };
    RowView rowView(int row) const;
    // Setting `row` of the instrument shown set to v, clamped to its range; no change, no undo step.
    void setField(int row, int v, bool undo);
    // Choke: shown with the Open Hat and the Closed Hat; one undo step.
    static bool chokeOf(int k) noexcept;
    void setChoke(bool on);
    const gemui::CheckBox& chokeBox() const { return choke_; }
    void audition();             // plays the instrument shown once (Audition)
    void resetInst();            // its factory values (Reset)
    void kitMenu(gemui::Button& anchor);  // the factory kits, in a menu under `anchor` (Kits)

private:
    struct Row {
        gemui::Label label;
        gemui::Slider slider;
        gemui::ValueField value;
        bool armed = false;  // drag started: the first movement makes the undo step
    };

    void build();   // creates the widgets: the note and its rule, then the body (instruments, rows, bottom row)
    void wire();    // connects the instrument buttons, the rows (one undo step per gesture) and the bottom buttons
    void layout();  // places everything in the prototype's CSS boxes and fits the window to its widest row
    bool chipdrum() const noexcept;  // the focused track plays the Chipdrum generator
    // Changes the kit in the state; undo: one undo step before (pushKitUndo).
    void editKit(bool undo, const std::function<void(ymengine::KitParams&)>& fn);

    MainWindow& m_;
    // Shown above the body on a track that is not a Chipdrum.
    Paragraph off_{"This track is not a Chipdrum. Switch its generator to Chipdrum (Ctrl+C) to edit the kit."};
    Rule offRule_;
    Layer body_;  // everything below the note: at 40 % and inert on a track that is not a Chipdrum
    std::array<gemui::Button, ymengine::kDrumSlots> inst_;  // Kick to Tom 2, the one shown lit
    std::array<Row, kMaxRows> rows_;  // the settings of the instrument shown; rows beyond rows() hidden
    gemui::CheckBox choke_{"Choke: the Closed Hat cuts the Open Hat"};
    Rule sep_;
    gemui::Button play_{"Audition"}, reset_{"Reset"}, bank_{"Kits"};
    gemui::Label hint_{"Rebuilds live while playing.", 12};
    gemui::Label name_{"", 12};  // "Kit: " and the kit's name (kitLabel)
    OkCancel okCancel_;
};

}  // namespace stym::pluginui
