// STYM2149 — pluginui: Instruments window, the project's instruments (127 by default, up to 4096)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A STYM2149 window (the prototype has no instruments), in the style of the Patches window: the project's slots
// numbered from 1 (127, 32 until then; in decimal earlier, $01 to $7F before; the count set in Settings,
// never fewer than the last one used), 16 rows by 2 columns to a page (3 or 4 columns when the window is made
// wider), the arrows under them turning the pages. Click: an instrument loads into the focused track, an empty
// slot receives the sound of the focused track (name asked); right click: Store channel, Load into channel, Rename,
// Copy, Paste, Duplicate, Swap with, Save to Patches, Load from Patches, Clear. Melodic steps play an instrument
// through the INS row of the Piano Roll.
// Additions (Indus, 16/11/2026, the 12 points retained): Alt+click plays the slot without loading it; the
// focused track's instrument drawn pressed, and Write INS gives it to the notes typed in the Tracker and drawn in the
// Piano Roll; the steps that use each slot (bottom right of its button), Remove unused, Compact; Copy, Paste,
// Duplicate, Swap, a slot dragged onto another (Ctrl: copied); every change one undo step; the bank exported to and
// imported from a file; a number typed to go to a slot, the wheel, Page Up/Down, Home/End; type-ahead on the names and
// Used only; the generator (CV, SID, DR, BZ, CD, DMA, FM) and a * when Authentic 3ch does not play the whole sound
// at the top right of each button; the keyboard (arrows, Enter, F2, Delete, Ctrl+C/V/D); a double click opens
// the Modulation window on the instrument loaded.
// Opening: Generators > Instruments (Edit earlier), Ctrl+T, or the last entry of the INS row's menu.
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "plugincore/Instruments.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// One slot of the page: a button with the generator's abbreviation at its top right and the number of steps
// that use it at its bottom right, in the small font; Alt+click and a drag onto another slot are its own.
class InsSlot : public gemui::Button {
public:
    // The generator's abbreviation (top right, "SID*") and the use count (bottom right); empty strings draw nothing.
    void setTag(std::string tag, std::string uses);
    const std::string& tag() const noexcept { return tag_; }
    const std::string& uses() const noexcept { return uses_; }
    // The height of every slot, whatever its label: that of the "—" of an empty slot, a character outside the GEM font
    // that makes its line taller; a slot's own label would make a page of names thinner (Indus, 05/12/2026 05:44).
    int rowHeight() const noexcept;
    // Its number and name, shortened from the end to the room its width leaves beside the tags once placed (the
    // 8×16 font at 16 px); fit() again after setBox.
    void setLabel(std::string full);
    void fit();
    const std::string& label() const noexcept { return full_; }
    std::function<void()> onAlt;                              // Alt+click
    std::function<void(gemui::Point, bool copy)> onDrop;      // released after a drag (copy: Ctrl held)

    void paint(gemui::Painter& p) override;
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    gemui::Pointer pointer() const noexcept override;

private:
    std::string tag_, uses_, full_;
    gemui::Point down_{};  // where the left button went down; a move of 5 px from it starts a drag
    bool held_ = false, dragging_ = false, copy_ = false;  // copy_: Ctrl was held when the drag started
};

// Owned by MainWindow, used on the message thread. The instruments live in the project, in MainWindow's
// non-automatable state (instruments); every change of a slot is one undo step (Instr), Load into channel one
// of the focused track.
class InstrumentsWindow : public gemui::FloatWindow {
public:
    // Top-left corner before the user moves the window, and its width with two columns (logical pixels).
    static constexpr int kX = 200, kY = 120, kWidth = 400;

    explicit InstrumentsWindow(MainWindow& main);

    // Opens the window in front of the others.
    void show();
    // Slot labels from the state (called by MainWindow::refresh); nothing while the window is closed.
    void refresh();

    // Slots to a page with two columns: 1-32, 33-64... (in decimal); 16 rows, and 3 or 4 columns in a
    // wider window: 48 or 64.
    static constexpr int kPageSlots = 32, kRows = 16, kMaxColumns = 4, kMaxPageSlots = kRows * kMaxColumns;
    // Slots of the project (plugin::slotCount) and the pages they fill (those shown: Used only).
    int count() const noexcept;
    int columns() const noexcept { return columns_; }
    int pageSlots() const noexcept { return columns_ * kRows; }
    int pages() const noexcept;
    // Page shown (0 to pages() - 1); show() opens on that of the focused track's instrument.
    int page() const noexcept { return page_; }
    void setPage(int page);

    // Rectangle of an element (captures, tests): "insWin", "insHint", "insSlot0" to "insSlot63" (the buttons of the
    // page), "insPrev", "insPage", "insNext", "insHex", "insUsed", "insWrite", "insClean", "insBank".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Text of button i of the page, its tag and its count of steps (tests).
    std::string slotText(int i) const { return slots_[size_t(i)].text(); }
    std::string slotTag(int i) const { return slots_[size_t(i)].tag(); }
    std::string slotUses(int i) const { return slots_[size_t(i)].uses(); }
    bool slotPressed(int i) const { return slots_[size_t(i)].on(); }
    // Slot of button i of the page (0-based), -1 when it shows none.
    int slotAt(int i) const noexcept;
    // The slot under the keyboard cursor (-1: none).
    int cursor() const noexcept;

    // Actions on slot k (0 to count() - 1), also those of the menu.
    void storeChannel(int k);   // name asked, then the sound of the focused track
    // The instrument becomes the focused track's sound: its host parameters in gestures, its patch, one undo step.
    // track: another track than the focused one (the Digidrum part of a merged column of the Tracker).
    void loadIntoChannel(int k, int track = -1);
    void rename(int k);         // name asked; an empty or unchanged name changes nothing
    void clear(int k);          // the slot emptied; the steps that name it keep the number and play the track's sound
    void saveToPatches(int k);  // appended to the Patches library (a file of the user, not the project)
    void loadFromPatches(int k);  // menu of the library's patches
    // A patch of the library into the first empty slot (the Patches window's Send to Instruments), one undo
    // step; the slot (0-based), -1 when every slot is taken.
    int storeEntry(const plugin::PatchEntry& e);
    void audition(int k);          // the slot played on the focused track, which keeps its sound
    void copy(int k);
    void paste(int k);             // the slot copied, into k
    void duplicate(int k);         // into the first empty slot after k (then from the start)
    void swap(int a, int b);       // the steps and tracks that use either follow
    void move(int from, int to, bool copy);  // a drag: swap, or a copy with Ctrl
    void removeUnused();           // the slots no step and no track uses, emptied
    void compact();                // the used slots to 1, 2, 3..., the steps and tracks following
    void exportBank();  // every instrument and its slot to a .json file chosen in a save dialog
    void importBankText(const std::string& text);  // the file read (tests)
    void openSound(int k);         // double click: loaded, the Modulation window opened
    void goTo(int k);              // the page of slot k, the cursor on it
    // The next (by 1) or previous (by -1) used instrument that the focused track can play, loaded into it from the last
    // one loaded so (or the cursor): FL Studio's Preset buttons, on the FLkey. The slot, -1 none.
    int stepLoaded(int by);
    // Keys while the window is in front (MainWindow::keyDown); true if used.
    bool key(const gemui::KeyEvent& e);

    bool mouseWheel(const gemui::WheelEvent& e) override;
    int minWidth() const override { return kWidth + kBarW; }

private:
    int stepped_ = -1;  // the last instrument stepPreset loaded
    void build();   // creates the widgets; the window is resizable (3 or 4 columns when wider)
    void wire();    // connects the slots (click, double click, right click, Alt+click, drop) and the bottom row
    // Places the note, the slots column by column, the page row and the bottom row; the height follows, the width is
    // the one the user gave (userW_).
    void layout();
    void slotMenu(int k);                       // right click on slot k
    const plugin::Instrument& at(int k) const;  // slot k as MainWindow last read it
    // One undo step (Instr) of the slots `slots` (renumber: also the patterns and the tracks), then fn on the state.
    void edit(std::vector<int> slots, bool renumber, const std::function<void(plugin::NonParamState&)>& fn);
    // Name prompt (Cancel, OK) of kInstrumentNameMax characters, `text` proposed; `ok` gets the text on OK.
    void prompt(const std::string& message, const std::string& text, std::function<void(const std::string&)> ok,
                int chars = int(plugin::kInstrumentNameMax));
    void typeSlot();                              // a click on the page's numbers: a slot to go to
    void search(char32_t c);                      // type-ahead on the names
    void moveCursor(int by);                      // within the slots shown
    void shownSlots(std::vector<int>& out) const; // every slot, or the used ones (Used only)
    std::string number(int k) const;              // number of slot k (0-based), as the Hexadecimal box shows it

    MainWindow& m_;
    Paragraph hint_{"Click: load into the focused channel, or store it in an empty slot. Alt+click: listen. Drag: move "
                    "(Ctrl: copy). Right click for actions."};
    Rule sep_;
    std::array<InsSlot, kMaxPageSlots> slots_;  // button i: shown_[page_ * pageSlots() + i]
    gemui::Button prev_{"<"}, next_{">"};
    gemui::Button pageLab_;               // "1-32": the slots of the page; a click types a slot to go to
    gemui::CheckBox hex_{"Hexadecimal"};  // numbers in hexadecimal, 001 to FFF as in the Tracker
    gemui::CheckBox used_{"Used only"};   // the used slots alone
    gemui::CheckBox write_{"Write INS"};  // the notes typed or drawn take the track's instrument
    gemui::Button clean_{"Clean up"}, bank_{"Bank"};
    // GEM's bars on the window's edges (Indus, 02/12/2026 21:04): the horizontal one the pages, the first at
    // the left, as < and >; the vertical one full and greyed (Indus, 04/12/2026 04:47).
    static constexpr int kBarW = gemui::TitleBar::kBox;
    gemui::ScrollBar vbar_, hbar_;
    std::vector<int> shown_;    // the slots listed, in order
    std::vector<int> use_;      // steps that use each slot (plugin::instrumentUse)
    // Page shown; columns of slots (2 to kMaxColumns, from the width); the width the user gave (preference "insWidth").
    int page_ = 0, columns_ = 2, userW_ = kWidth;
    std::string typed_;         // type-ahead
    double typedAt_ = -1e9;     // when its last letter was typed (ms)
};

}  // namespace stym::pluginui
