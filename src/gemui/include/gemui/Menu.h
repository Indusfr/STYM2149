// STYM2149 — gemui: GEM menu bar and drop-down menus
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Follows the prototype's openGemMenu / openGemSub:
// - .gemmenu: white background, 2 px border; 14 px entries, 3 px / 14 px padding; hover in reverse video; 2 px
//   separator with 3 px on either side; unavailable entry at 35 % with its reason as a tooltip;
// - check mark "✓" (or non-breaking space) before each entry when the menu has a current entry; ^X shortcut aligned
//   right (at least 32 px after the label, 8 px from the edge); submenu marked by the 8×8 GEM arrow;
// - cascading submenus on hover, straddling the border of the parent menu;
// - closes 260 ms after the pointer leaves (220 ms for a submenu), or on a press elsewhere;
// - a menu of the bar opens when its title is hovered, and the title stays in reverse video;
// - long list in columns (chordCols, .gemmenu.cols): flex-direction:column and flex-wrap:wrap within a height of
//   max(120, desktop height - 120) px, frame included; each column as wide as its widest entry;
// - a list taller than the desktop otherwise (Indus, 25/12/2026 16:20-16:58, History in the Player's Mini
//   view): cut at the desktop's edge, 4 px in, with a GEM vertical scroll bar inside its right frame; the arrows, the
//   track, the thumb and the wheel move it by entries.
// On the keyboard, the menu only takes Escape (it closes): the other keys go to the page, as in the prototype.
// The menus are popups owned by the desktop: a MenuList lives from open() until it closes, and its entries are copies
// (MenuItem::pick is called after the menu is destroyed, so it may open another menu or a box).
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "gemui/Desktop.h"
#include "gemui/Painter.h"
#include "gemui/Widget.h"

namespace stym::gemui {

// One entry: a label and its action (pick), a separator, or a submenu (sub not empty).
struct MenuItem {
    std::string label;
    std::string key;                // shortcut shown on the right (^X)
    bool separator = false;
    bool disabled = false;
    std::string why;                // reason for an unavailable entry (tooltip)
    std::string tip;                // tooltip of an available entry
    const Bitmap* icon = nullptr;   // icon before the label (envelope shapes)
    // The icon's box filled with this colour and framed with the text's (a track colour).
    bool swatch = false;
    Color swatchColor{};
    // Action of the entry, on the UI thread, called after the menu closed (it may open another menu or a box).
    std::function<void()> pick;
    bool raw = false;  // label shown as it is, not translated (a name the user gave, a language's own name)
    // Check mark of the entry in a menu opened without a checked index (a menu of the bar): when one entry of the
    // menu is marked, every entry of it takes the mark's column, the marked ones "✓ " (the generators of the Edit
    // menu).
    bool marked = false;
    // Entry switched on and off by a pick, marked while it is on (Options > Oscilloscope): the mark's column is
    // kept even when no entry of the menu is marked, so that the labels do not move.
    bool checkable = false;
    // Text after the label in the 8x8 font (the * of a factory sound that the 3-channel modes do not play whole,
    // Indus, 11/11/2026 18:03); measured with the label.
    std::string small;
    // Submenu: entries and checked entry (subMarks: check marks shown; -1: none checked).
    std::vector<MenuItem> sub;
    bool subMarks = false;
    int subCur = -1;

    static MenuItem separatorItem() {
        MenuItem m;
        m.separator = true;
        return m;
    }
    // The checked index MenuList takes (a count of the plain entries: separators and submenus left out) of entry
    // `item` of `items`; -1 stays -1 (Indus, 25/11/2026 04:36: an entry checked after a rule was marked one too low).
    static int pickIndex(const std::vector<MenuItem>& items, int item) {
        if (item < 0 || item >= int(items.size())) return item;
        int pick = 0;
        for (int i = 0; i < item; ++i)
            if (!items[size_t(i)].separator && items[size_t(i)].sub.empty()) ++pick;
        return pick;
    }
};

// Makes every entry of `items`, submenus included, act only while `still()` holds when it is picked: a menu left open
// while its target changes under it (another track or pattern, an undo, a state set by the host) then does nothing.
void pickOnlyWhile(std::vector<MenuItem>& items, const std::function<bool()>& still);

// No check marks (kNoMarks), or index of the checked entry among the plain entries (no separators or submenus).
inline constexpr int kNoMarks = -2;

// Index that the next entry pushed into `items` will have among the plain entries (no separators or submenus): the
// value of subCur or of a checked index for it (a separator before it would otherwise move the mark down a line).
inline int nextPickIndex(const std::vector<MenuItem>& items) noexcept {
    int n = 0;
    for (const MenuItem& m : items) n += !m.separator && m.sub.empty();
    return n;
}


class MenuScroll;

// A drop-down menu or a submenu. Built and shown by open() (a submenu by its parent on hover); the desktop owns it.
class MenuList : public Widget {
public:
    // Built by open() / openOver() (and by a parent menu for its submenus); not meant to be made directly.
    MenuList(std::vector<MenuItem> items, int checked);
    ~MenuList() override;

    // Opens a menu below an anchor box (layout position, fractional like the button's: the menu's text starts from
    // the exact position). Below the menu bar, the menu overlaps the bar's rule (y = bottom of the bar - 2); below a
    // button, its frame lies on the button's bottom rule (2 px), above it on its top rule, with no gap (GEM). It stays
    // inside the desktop (4 px margin).
    // columns (the prototype's chordCols): entries in as many columns as needed to fit within kColumnsMargin px less
    // than the desktop height (at least kColumnsMin px).
    // checked: index of the checked entry among the plain entries, or a negative value for no check marks. Any menu
    // already open is closed first.
    // overAnchor: the menu of a GEM pop-up button: in the GEM look, the checked entry opens over the button,
    // their left edges together, and the menu is at least as wide as the button.
    static MenuList& open(Desktop& d, std::vector<MenuItem> items, int checked, const Box& anchor, bool fromBar,
                          bool columns = false, bool overAnchor = false);
    static constexpr int kColumnsMargin = 120, kColumnsMin = 120;
    // Opens a menu below an anchor box over the popups already open, which stay open: picking an entry or leaving the
    // menu closes the menu alone (a menu of a box such as the Euclidean generator).
    static MenuList& openOver(Desktop& d, std::vector<MenuItem> items, int checked, const Box& anchor);

    // Called when the top-level menu closes (bar title to put back in normal video).
    std::function<void()> onClosed;

    // Delayed closing of the whole cascade (260 ms after the pointer leaves), cancelled when the pointer comes back
    // over a menu or over the bar's titles.
    void armClose();
    void cancelClose();

    // Bottom of the menu from entry `item` (following rows and frame), over its whole width; empty beyond.
    Rect rowsFrom(int item) const noexcept;
    // Entries and checked entry (screenshots, tests).
    const std::vector<MenuItem>& items() const noexcept { return items_; }
    int checked() const noexcept { return checked_; }
    // Rectangle of an entry (index in items()); empty if it does not exist (tests). Scrolled out of sight: where it
    // would be, outside the list.
    Rect itemRect(int item) const noexcept;
    // A list cut at the desktop's edge: its scroll bar, the first entry shown, the entries shown at once;
    // scrollTo shows entries from `first` (clamped).
    static constexpr int kScrollW = 16;
    bool scrolls() const noexcept { return bar_ != nullptr; }
    int firstShown() const noexcept { return top_; }
    int shownRows() const noexcept { return shown_; }
    int maxFirst() const noexcept { return maxTop_; }
    void scrollTo(int first);
    Rect scrollBarRect() const noexcept;

    void paint(Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseEnter() override;
    void mouseExit() override;
    void mouseMove(const MouseEvent& e) override;
    void mouseDown(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    std::string tipAt(Point p) const override;
    bool mouseWheel(const WheelEvent& e) override;

private:
    friend class MenuScroll;
    // An entry laid out: its rectangle (on the desktop once the menu is placed), its index in items_ and its index
    // among the plain entries.
    struct Row {
        Rect r;
        int item;
        int pickIndex;  // -1: separator or submenu
        int colX = 0;   // column: left edge from inside the frame, and width
        int colW = 0;
    };
    struct Size {
        int w, h;
    };

    int contentWidth(const Row& row) const noexcept;
    void layoutRows();
    // Arranges the entries in columns of at most maxH px (a column always takes at least one entry); returns the size
    // of the menu, frame included. The rectangles of the entries are relative to the inside of the frame.
    Size arrange(int maxH);
    void widen(Size& size, int minW) noexcept;
    // Cuts the list to maxH px, frame included, when it is taller: the scroll bar's room added to the width.
    void cut(Size& size, int maxH);
    // Once the rows are on the desktop: the scroll bar placed and the rows from top_.
    void startScroll();
    void placeRows();
    void countShown();
    void paintGem(Painter& p);
    int rowAt(Point p) const noexcept;
    std::string shownLabel(const Row& row) const;
    void openSub(int row);
    void closeSub();
    void armSubClose();
    void cancelSubClose();
    MenuList* root() noexcept;
    void activate(int row);
    void closeAll();
    static MenuList& place(Desktop& d, std::vector<MenuItem> items, int checked, const Box& anchor, bool fromBar,
                           bool columns, bool overAnchor);

    std::vector<MenuItem> items_;
    std::vector<Row> rows_;
    int checked_ = kNoMarks;
    bool flagMarks_ = false;          // an entry is marked (MenuItem::marked): the mark's column for every entry
    int hover_ = -1, down_ = -1;     // rows hovered and pressed (a click: press and release on the same row)
    MenuList* parentMenu_ = nullptr;  // menu this submenu comes from; nullptr for the top-level menu
    MenuList* sub_ = nullptr;         // open submenu (owned by the desktop), its row shown in reverse video
    int subRow_ = -1;
    Desktop::TimerId closeTimer_ = 0, subTimer_ = 0;  // closing of the cascade (top-level menu), of the submenu
    Desktop* desk_ = nullptr;
    bool over_ = false;  // opened over other popups (openOver)
    bool shadow_ = false;  // GEM shadow of a pop-up
    // Cut list: rows' offsets from the first, the height of the list inside the frame, its top on the
    // desktop, the first row shown, the rows shown, the last first row.
    std::vector<int> offset_;
    int listH_ = 0, listY_ = 0, top_ = 0, shown_ = 0, maxTop_ = 0;
    bool cut_ = false;
    std::unique_ptr<MenuScroll> bar_;
};

// .menubar: white background, 2 px bottom rule, 8 px padding; titles (4 px / 10 px padding) on the left, indicators
// (CHIP:, MIDI:) on the right. A title opens its menu on hover or on click; an indicator is clicked.
class MenuBar : public Widget {
public:
    // The prototype's height (26 px, rule included), which places the windows; GEM's (19 px: a line of the 8×16 font,
    // a pixel above and below, the 1 px rule).
    static constexpr int kHeight = 26, kGemHeight = 19;
    // Height of the bar in the current look.
    static int height() noexcept;

    MenuBar() = default;
    ~MenuBar() override;

    // Titles, from left to right (text, or an icon such as the Fuji logo).
    int addTitle(std::string text, const Bitmap* icon = nullptr);
    // Title shown right after `after` in the bar, its number kept (Projects between File and Generators).
    void placeTitleAfter(int title, int after);
    // Indicators, from left to right, aligned to the right edge. Titles and indicators share the same numbering (order
    // of addition).
    int addIndicator(std::string text);
    // New text, in reverse video when `inverse` (the prototype's #chipTxt.warn); the entries are laid out again.
    void setIndicator(int index, std::string text, bool inverse);
    void setIndicatorTip(int index, std::string tip);
    // Places the titles from the left and the indicators from the right; to call again after setBounds.
    void layout();

    // Entries of a title's menu (built on opening).
    std::function<std::vector<MenuItem>(int title)> onTitle;
    // Click on an indicator (its number, shared with the titles).
    std::function<void(int entry)> onIndicator;
    // A title left out of the bar or put back (the Player view's titles): hidden, it takes no room, keeps its
    // number and does not open. An indicator too (the target format's).
    void setTitleShown(int title, bool shown);
    bool titleShown(int title) const noexcept { return !entries_[size_t(title)].hidden; }
    int titleCount() const noexcept { return int(entries_.size()); }  // titles and indicators

    // Rectangle of a title or of an indicator (numbering by addition); empty for a hidden title.
    Rect entryRect(int index) const noexcept { return entries_[size_t(index)].r; }

    // Opens the menu of a title below it (onTitle gives its entries), closing any other menu.
    void openTitle(int title);

    void paint(Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseMove(const MouseEvent& e) override;
    void mouseExit() override;
    void mouseDown(const MouseEvent& e) override;
    std::string tipAt(Point p) const override;
    Pointer pointer() const noexcept override { return Pointer::Arrow; }

private:
    struct Entry {
        std::string text;
        const Bitmap* icon = nullptr;
        bool indicator = false;
        bool inverse = false;
        bool hidden = false;  // a title left out (setTitleShown)
        std::string tip;
        Rect r;
    };
    int entryAt(Point p) const noexcept;

    std::vector<Entry> entries_;
    std::vector<int> order_;  // the titles from left to right (placeTitleAfter)
    int open_ = -1;  // entry whose menu is open
    MenuList* menu_ = nullptr;  // that menu (owned by the desktop; set back to nullptr when it closes)
};

}  // namespace stym::gemui
