// STYM2149 — pluginui: Patches window (#libWin of the prototype), library of track sounds
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Save current (the sound of the focused track, under a name asked for), one button per patch (click: loaded into
// the focused track; right click: Load, Rename, Overwrite, Delete), Import and Export (files). Positions
// and sizes: the prototype's CSS boxes at 100 % (window at 160, 160, 360 px wide; 400).
// Additions (Indus, 16/11/2026, the 14 points retained): Alt+click plays a patch without loading it; the
// patch last loaded into the focused track drawn pressed, with a * once the sound has changed since; < and > load the
// patch before or after it; Compare plays the sound the track had before (A/B); a category per patch and a filter;
// favourites (a star) and Favourites only; type-ahead on the names; Sort by name, category, generator or date, and a
// patch dragged onto another moves there; 12 rows to a column and pages; Duplicate, and Ctrl+Z (the window in front)
// takes back the last change of the library (Delete among them); the generator's abbreviation and the * at
// the top right of each button; Send to Instruments (the first empty slot); Import merges or replaces, Export writes
// all, the patches shown or those selected (Ctrl+click); the window made wider gives 3 or 4 columns.
//
// The library is shared by every project (Host::patchLibrary, plugincore/Patches.h): read again when the window
// opens, rewritten at each change. Loading a patch is one undo step of the track.
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Scroll.h"
#include "plugincore/Patches.h"
#include "pluginui/InstrumentsWindow.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// A patch's button: an Instruments slot (tag at the top right, Alt+click, drag) with a star at the bottom
// right for a favourite, and Ctrl+click its own (selection).
class PatchSlot : public InsSlot {
public:
    void setFavourite(bool on);  // a 7 × 7 star at the bottom right
    bool favourite() const noexcept { return fav_; }
    void setSelected(bool on);   // a 1 px frame inside the button (selected for Export)
    bool selected() const noexcept { return sel_; }
    std::function<void()> onSelect;  // Ctrl+click

    void paint(gemui::Painter& p) override;
    void mouseDown(const gemui::MouseEvent& e) override;

private:
    bool fav_ = false, sel_ = false;
};

// Owned by MainWindow, used on the message thread. It keeps the library as last read (lib_) and writes it back whole
// after each change; Save current, Rename, Overwrite and Delete change the library, not the project (no undo step of
// the project: the window's own, Ctrl+Z).
class PatchesWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 160, kY = 160, kWidth = 400;  // #libWin: left 160, top 160, width 360 (400)
    // Buttons to a column, columns (2 in kWidth, up to 4 in a wider window), buttons to a page at most.
    static constexpr int kRows = 12, kMaxColumns = 4, kMaxPageSlots = kRows * kMaxColumns;
    static constexpr size_t kUndoMax = 32;  // changes of the library that Ctrl+Z takes back

    explicit PatchesWindow(MainWindow& main);

    // Opens the window in front of the others and reads the library again (openLib).
    void show();
    // The page's buttons from lib_, then the layout; nothing while closed.
    void refresh();

    const std::vector<plugin::PatchEntry>& library() const noexcept { return lib_; }
    // For the Instruments window: library read again from the file; entry added at the end and file
    // rewritten (an unreadable file is not overwritten, an alert says so).
    const std::vector<plugin::PatchEntry>& reload();
    void append(plugin::PatchEntry e);
    // Import button: the patches of a library file, after the question Merge (added at the end) or Replace;
    // the prototype's alert if it is refused. importMerge / importReplace without the question (tests).
    void importText(const std::string& text);
    void importMerge(const std::string& text);
    void importReplace(const std::string& text);
    // Export: the whole library, the patches shown (category, Favourites only) or those selected.
    enum class ExportSet { All, Shown, Selected };
    std::string exportText(ExportSet set) const;

    // Rectangle of an element by the prototype's id (captures, tests): "libWin", "libSave", "libImport",
    // "libExport", "libFactory", "libHint" (the empty library's note), "libNote", and "libPatch0", "libPatch1"... for
    // the buttons of the page; "libPrevPatch", "libNextPatch", "libCompare", "libCat", "libFav", "libSort",
    // "libPagePrev", "libPage", "libPageNext".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

    // also the menus' (tests). k: index in the library.
    int columns() const noexcept { return columns_; }
    int pageSlots() const noexcept { return columns_ * kRows; }
    int pages() const noexcept;
    int page() const noexcept { return page_; }
    void setPage(int page);
    const std::vector<int>& shown() const noexcept { return shown_; }  // the patches listed, in order
    int slotAt(int i) const noexcept;                                    // patch of button i of the page, -1: none
    const PatchSlot& slot(int i) const { return slots_[size_t(i)]; }
    int current() const;            // the patch loaded into the focused track (-1: none)
    bool modified() const;          // its sound changed since
    bool comparing() const;         // Compare on: the sound before
    int cursor() const noexcept;    // the patch under the keyboard cursor (-1: none)
    void loadInto(int k);           // libApply on the focused track
    void audition(int k);           // played on the focused track, which keeps its sound
    void step(int by);              // < and >: the patch before or after the current one among those shown
    void compare();                 // A/B
    void rename(int k, const std::string& name);
    void remove(int k);
    void duplicate(int k);
    void setCategory(int k, const std::string& category);
    void toggleFavourite(int k);
    void move(int from, int to);    // a drag: the patch moved to the place of `to`
    enum class Sort { Name, Category, Generator, Date };
    void sort(Sort by);
    void sendToInstruments(int k);
    void select(int k);             // Ctrl+click: selected or not
    bool selected(int k) const;
    void showCategory(std::optional<std::string> category);  // the filter (nullopt: all)
    void setFavouritesOnly(bool on);
    std::vector<std::string> categories() const;  // those of the library, sorted
    // Each patch's generator, then * when Authentic 3ch does not play it whole, as on its button.
    const std::vector<std::string>& generatorTags() const noexcept { return tags_; }
    bool undo();                    // Ctrl+Z: the library before its last change; false: nothing to take back
    size_t undoSize() const noexcept { return undo_.size(); }
    void goTo(int k);               // the page of patch k, the cursor on it
    // Keys while the window is in front (MainWindow::keyDown); true if used.
    bool key(const gemui::KeyEvent& e);

    bool mouseWheel(const gemui::WheelEvent& e) override;
    int minWidth() const override { return kWidth + kBarW; }

private:
    void build();
    void wire();
    void layout();
    void load();   // reads the library file again
    void store();  // writes it (saveLib)
    // Library read again, then fn on it, one step of the window's undo, written; nothing if the file is unreadable.
    void change(const std::function<void(std::vector<plugin::PatchEntry>&)>& fn);
    bool stillAt(int k, const std::string& name);  // library read again: patch k still named `name`
    void patchMenu(int k);                         // right click on a patch
    void categoryMenu();                           // the filter
    void sortMenu();    // By name, category, generator or date (sort)
    void exportMenu();  // All, shown or selected patches, each to a file chosen in a save dialog
    // gemPrompt: a name prompt (Cancel, OK), `text` proposed; `ok` gets the text on OK.
    void prompt(const std::string& message, const std::string& text, std::function<void(const std::string&)> ok);
    void search(char32_t c);    // type-ahead
    void moveCursor(int by);    // within the patches shown
    void filter();              // shown_ from lib_ and the filter
    void tags();                // tags_ from lib_
    void applyEntry(const plugin::PatchEntry& e);  // into the focused track, one undo step of the track
    PatchSlot* buttonOf(int k);  // the page's button of patch k (nullptr: not on the page)

    MainWindow& m_;
    gemui::Button save_{"Save current"}, import_{"Import"}, export_{"Export"};
    gemui::Button factory_{"Factory"};  // the factory sounds, by category (Indus, 02/11/2026 11:56)
    Paragraph hint_{"Click = load into focused channel. Alt+click: listen. Ctrl+click: select. Drag: move. Right click "
                    "for actions."};
    // the patch before and after, Compare, the category shown, Favourites only, Sort.
    gemui::Button prevPatch_{"<"}, nextPatch_{">"}, compare_{"Compare"}, cat_, sort_{"Sort"};
    gemui::CheckBox fav_{"Favourites"};
    Rule sep_;
    Paragraph empty_{"Library is empty. Save current stores the focused channel sound."};
    std::array<PatchSlot, kMaxPageSlots> slots_;  // button i: shown_[page_ * pageSlots() + i]
    gemui::Button pagePrev_{"<"}, pageNext_{">"}, pageLab_;
    // GEM's bars on the window's edges, the size box where they cross (Indus, 23/11/2026, point 6): the
    // vertical one turns the pages; the horizontal one is greyed, the columns always fitting the width.
    static constexpr int kBarW = gemui::TitleBar::kBox;
    gemui::ScrollBar vbar_, hbar_;
    std::vector<plugin::PatchEntry> lib_;
    // Generator's abbreviation of each patch, and a * when Authentic 3ch cannot play the whole sound.
    std::vector<std::string> tags_;
    std::vector<int> shown_;         // indices in lib_ of the patches listed (category filter, Favourites only)
    std::vector<bool> sel_;          // selected patches (Ctrl+click), as long as lib_
    std::vector<std::vector<plugin::PatchEntry>> undo_;  // the library before each change, kUndoMax at most
    bool unreadable_ = false;  // file present but unreadable: never rewritten
    // Page shown; columns of buttons (2 to kMaxColumns, from the width); the width the user gave ("libWidth"), the
    // vertical bar's excluded.
    int page_ = 0, columns_ = 2, userW_ = kWidth;
    std::string typed_;      // type-ahead
    double typedAt_ = -1e9;  // when its last letter was typed (ms)
};

}  // namespace stym::pluginui
