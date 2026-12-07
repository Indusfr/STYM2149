// STYM2149 — pluginui: SHORTCUTS help window (#helpWin of the prototype)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Opened by ^/ (or ^?) and the Fuji menu entry Shortcuts (openHelp): a floating window at (120, 70), 560 px wide in the
// prototype and 640 px since its tabs (kW), with the title SHORTCUTS, close box only. Its body (.mixbody,
// padding 8) is at most 70 % of the desktop's height (max-height 70vh) and scrolls with its own scroll bar; the scroll
// position is kept when the window is closed and reopened, as in the prototype. The text is the prototype's HELP list
// (buildHelp), drawn as the page lays it out: per section, a heading (h4: letter spacing 1 px, 2 px rule under its
// line, margins 10 px above and 4 px below, none above the first) then a two-column table (rows of one 16 px line per
// text line plus 1 px above and below; first column 160 px wide, padding included, or as wide as its longest key plus
// its 10 px padding; second column wrapped at spaces and after a hyphen between letters). STYM2149 adds the shortcuts
// the prototype's list lacks after its rows, and says "metronome" for M, which the list called "mute".
#pragma once
#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Scroll.h"
#include "pluginui/Shortcuts.h"

namespace stym::pluginui {

// Owned by MainWindow, used on the message thread. Its text is constant: it is laid out by the constructor, and again
// when the interface language changes (relayout).
class HelpWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 120, kY = 70, kW = 640;  // #helpWin: left 120, top 70; 640 wide with its tabs
    static constexpr int kMaxTabs = 9, kTabGap = 6;  // tab buttons made; gap above and below their row (px)

    struct Row {
        std::string_view key, text;  // first column (never wrapped), second column (wrapped)
    };
    struct Section {
        std::string_view title;     // heading, in English (translated when laid out)
        std::span<const Row> rows;  // static tables of HelpWindow.cpp
    };
    // Tabs as in Settings: each a name and its sections.
    struct Tab {
        std::string_view label;
        std::span<const Section> sections;
    };
    // General, Transport, Piano Roll, Tracker, Song, Mixer, Player; in the STYM2149 Player application, Player and File.
    static std::span<const Tab> tabs() noexcept;
    static std::span<const Tab> playerTabs() noexcept;

    // Text laid out in a body whose content box (inside the padding) is `width` px wide: positions from the top
    // left corner of the body's scrolled content (padding included), content size padding included.
    struct Line {
        std::string text;      // in the interface language
        double x = 0, y = 0;   // top left of the line's 16 px box
        bool heading = false;  // drawn with the h4 letter spacing
    };
    // Each section in a GEM frame (Indus, 02/12/2026): its heading as the frame's legend, its table inside.
    struct Frame {
        std::string title;       // the legend, in the interface language
        double x, y, w, h;       // the frame's box (its legend's line at the top)
    };
    struct Layout {
        std::vector<Line> lines;  // a heading's line: where its frame's legend is (not drawn as a line)
        std::vector<Frame> frames;
        double width = 0, height = 0;
    };
    // Pure function (no window needed; tests call it): every heading and cell translated, measured with the GEM font
    // and wrapped. The first column is shared by all `sections` so that the tab's tables line up.
    // `keys`: the letters of the Ctrl shortcuts that the user changed, nullptr for those by default.
    static Layout layOut(double width, std::span<const Section> sections, const ShortcutKeys* keys = nullptr);
    // The letters the window shows, its owner's (laid out again by relayout); nullptr: those by default.
    void setShortcutKeys(const ShortcutKeys* keys) noexcept { keys_ = keys; }

    explicit HelpWindow(std::span<const Tab> tabs = HelpWindow::tabs());

    // openHelp: opens the window in front of the others, where it was left.
    void show();
    // Laid out again in the interface language just chosen.
    void relayout();
    // The tab shown, the first when the window is made.
    void showTab(int tab);
    int tab() const noexcept { return tab_; }
    int tabCount() const noexcept { return int(tabs_.size()); }
    gemui::ScrollPane& body() noexcept { return pane_; }
    const Layout& layout() const noexcept { return text_.layout(); }
    // Box of a part (captures, tests): "helpWin", "helpBody", "helpOk", "helpTab0" to "helpTab8"; "helpFmRow" (the FM Voice row,
    // nothing while scrolled out of the body) and "helpGenKeys" (the keys of the Generator section).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

private:
    // Scrolled content: headings, rules and table text, drawn from the layout.
    class Text : public gemui::Widget {
    public:
        void setLayout(Layout l) { layout_ = std::move(l); }
        const Layout& layout() const noexcept { return layout_; }
        void paint(gemui::Painter& p) override;

    private:
        Layout layout_;
    };

    void build();  // the tab buttons (those beyond tabs_ hidden), the pane and its text, then the first layout
    std::span<const Tab> tabs_;  // static: tabs() or playerTabs()
    std::array<gemui::Button, kMaxTabs> tabBtns_;  // TOS 4's radio buttons, centred (as Settings')
    gemui::Button ok_{"OK", gemui::Button::Style::Default};  // closes the window (Indus, 02/12/2026)
    int tab_ = 0;
    const ShortcutKeys* keys_ = nullptr;

    gemui::ScrollPane pane_;  // the body, scrolled; keeps its position while the window is closed
    Text text_;
    bool laidOut_ = false;  // false until the first relayout: it places the window at (kX, kY), later ones where it is
};

}  // namespace stym::pluginui
