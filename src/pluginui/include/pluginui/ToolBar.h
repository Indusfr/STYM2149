// STYM2149 — pluginui: the toolbar of the Piano Roll, the Tracker, the Sequencer and the Song window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 26/11/2026 04:20-05:37: an optional row of buttons with the actions of the window's own menu (its right click
// or Tools), shown by a "Toolbar" check box of the window (off by default). As the window's row of tools: buttons of
// 35 x 29 px with a 15 x 15 icon, 3 px apart, 10 px between the groups (25 x 21, 2 px apart in the Song window); a
// GEM pop-up button for an action with choices (Repeat, Export). Each button asks its window, as the bar is refreshed
// and when it is clicked, what the action does now: greyed with the reason in its tooltip when it cannot act.
// Indus, 24/12/2026 02:52: a check box at the right end of the bar's first line, for a setting changed while
// working (Merge Digi in the Tracker and the Session).
#pragma once
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "gemui/Widget.h"

namespace stym::pluginui {

class ToolBar : public gemui::Widget {
public:
    struct Tool {
        const gemui::Bitmap* icon = nullptr;  // none: a pop-up button named `text`
        std::string text;                     // the pop-up button's name
        std::string tip;                      // what it does (its keyboard shortcut included)
        // The action as it stands: `disabled` and `why` grey the button, `pick` acts, `sub` (a pop-up) its choices.
        std::function<gemui::MenuItem()> item;
    };
    // Opens the choices of a pop-up button under it (the window's own menus).
    std::function<void(gemui::Widget& anchor, std::vector<gemui::MenuItem> items)> popup;
    // The check box at the right: its state and, while it cannot change, why (empty: it can) asked at each
    // refresh; a click calls `change` with the new state.
    struct Check {
        std::string text, tip;
        std::function<bool()> state;
        std::function<std::string()> why;
        std::function<void(bool)> change;
    };
    void setCheck(Check c);
    gemui::CheckBox& check() noexcept { return check_; }
    // Room left free at the right of the first line, before the check box, for the window's own controls (the
    // Tracker's Audition); where it starts, after place().
    void setReserve(double w) noexcept { reserve_ = w; }
    double reserveX() const noexcept { return reserveX_; }
    // Called around a refresh: what the buttons share built once for all of them.
    std::function<void()> beforeRefresh, afterRefresh;

    explicit ToolBar(bool small = false) : small_(small) {}
    // The groups of buttons, built once.
    void setGroups(std::vector<std::vector<Tool>> groups);
    // Lays the buttons out from (x, y) in a width w, a group that does not fit going whole to the next line; returns the
    // height taken (0 hidden).
    double place(double x, double y, double w);
    // Each button greyed or not and its tooltip, from its action as it stands.
    void refresh();
    // Its buttons (tests, captures).
    gemui::Button& button(size_t i) { return buttons_[i]; }
    size_t size() const noexcept { return buttons_.size(); }
    // The button whose tooltip begins with `tip` (tests); nullptr: none.
    gemui::Button* find(std::string_view tip);

private:
    bool small_;
    std::vector<std::vector<Tool>> groups_;
    std::vector<const Tool*> tools_;    // in the order of buttons_
    std::deque<gemui::Button> buttons_;  // stable addresses
    Check checkSpec_;
    double reserve_ = 0, reserveX_ = 0;
    gemui::CheckBox check_;
    void click(size_t i);
};

}  // namespace stym::pluginui
