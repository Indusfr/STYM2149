// STYM2149 — pluginui: Digidrums editor: slots by pages of eight, memory of the Atari, name, waveform,
// loading (also by a file dropped on it), preview, rate (resampled or not), root note, fine tune, part played (Start,
// End) and its sustain loop, 4-bit conversion, tools, named banks and the channel that a stereo file loads
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A STYM2149 window (the prototype has only the slot buttons and the drawing in the track's frame; a maxYMiser feature).
// Across the top: the slots, eight to a page turned by the arrows (127 by default, up to
// 255 set in Settings, as long as the memory allows; the chosen one is edited, one past the memory
// crossed out), then, in the 3-channel modes
// only, the memory the samples take out of that of the Atari chosen in Settings with its gauge. Slot
// column: name (16 characters, typed in its field), playback rate at the root note (2000 to 20000 Hz, presets
// 7800, 8000 and 11025 Hz) and Resample under it, root note, fine tune (±100 cents). Sample column: drawing
// of the 4-bit values (a click loads a file, a file dropped on it too), Load, Play, Clear, the part played
// (Start, End) and its
// sustain loop (Loop), 4-bit conversion (Linear or YM levels) and tools on the 8-bit source (Normalize, Reverse, Fade
// out, Sign, -3 dB, +3 dB; the same as the DMA window's). Banks: save the slots under a name, load one
// again, delete one (a library shared by every project, Host::digidrumLibrary). Stereo: what Load takes from a stereo
// file, its left or right channel or both mixed (a menu; an option of the window kept in the preferences, Indus,
// 29/10/2026 01:41-01:43). Loading a file into a slot that holds a sample asks first. Each setting is one
// undo step (one per gesture for a slider, the resampling of a rate included).
//
// (Indus, 16/11/2026 20:26): Start, End, Loop start and Loop end dragged on the drawing, zoomed by the wheel or
// the + and - buttons, a handle stopping on the nearest zero crossing with Zero on (preference "digiSnapZero"); a loop
// of its own inside the part (Loop start, Loop end; 0 is the part's edge); 8-bit draws and plays the source instead of
// the 4-bit values (preference "digiShowSource"); More: Fade in, Low-pass, High-pass, Compress, Dither, Trim to
// Start-End, Cut silence; Advised sets the advised rate (resampled); the Slot menu: Copy, Paste, Duplicate, Move
// before or after, Delete unused, Compact, Fit memory, Export WAV (8-bit source or 4-bit render); a slot button
// dragged onto another swaps them; the pads of the tracks and instruments follow every slot that moves. List shows
// every slot (number, name, length, rate, bytes, use) sorted by a click on a column head (preferences "digiList",
// "digiListSort"). Load takes several files into the slots that follow. Loading a file or a bank is one undo step.
// The gauge shows each slot's bytes, the chosen one in grey.
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "plugincore/Digidrum.h"
#include "plugincore/DigidrumBanks.h"
#include "plugincore/DmaSample.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/Widgets.h"
#include "ymengine/Params.h"

namespace stym::pluginui {

class MainWindow;

// A slot button that can be dragged onto another: onDrop(point) when it is released outside itself.
class DigiSlotButton : public gemui::Button {
public:
    std::function<void(gemui::Point)> onDrop;  // the release point, on the desktop; the click does not fire then
    void mouseUp(const gemui::MouseEvent& e) override;
};

// Every slot of the project as a list: number, name, length in seconds, rate, bytes and the number of tracks
// and instruments that play it; a click on a row chooses the slot, on a column head sorts by it (again: the other
// way); the wheel scrolls. The DMA window's list has a Format column too (Mono or Stereo), after Rate.
class DigiList : public gemui::Widget {
public:
    // Lines shown, line and header heights in pixels; the widget's height (2 px of frame).
    static constexpr int kRows = 10, kRowH = 16, kHeadH = 18;
    static constexpr int kHeight = kHeadH + kRows * kRowH + 2;
    // One slot, as the owning window computes it (DigidrumWindow::listRows, DmaWindow's).
    struct Row {
        int slot = 0;
        std::string name;
        uint32_t values = 0;  // values or frames
        double rate = 0;      // Hz; the length shown is values / rate
        uint64_t bytes = 0;   // bytes taken out of the Atari's memory
        int used = 0;         // tracks and instruments that play it
        bool muted = false;   // past the memory of the Atari
        bool stereo = false;  // the Format column
        bool operator==(const Row&) const = default;
    };
    explicit DigiList(bool format = false) : format_(format) {}  // format: the DMA window's Format column
    // The sort keys of the columns, in their order: "num", "name", "len", "rate", ("fmt",) "bytes", "used".
    std::vector<std::string_view> keys() const;
    int width() const noexcept;  // the width the columns need
    // Rows in the order shown, the chosen slot, the sort ("name", "-name"...).
    void set(std::vector<Row> rows, int chosen, std::string sort);  // repaints only on a change; keeps the scroll
    std::function<void(int slot)> onPick;                // a click on a row
    std::function<void(const std::string& key)> onSort;  // a click on a column head: its key (keys())
    const std::vector<Row>& rows() const noexcept { return rows_; }
    int top() const noexcept { return top_; }  // first row shown (the wheel scrolls by 3)
    gemui::Rect headRect(int col) const noexcept;
    gemui::Rect rowRect(int line) const noexcept;  // line shown, 0 to kRows - 1

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseUp(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;

private:
    int colX(int c) const noexcept;  // left edge of column c on the desktop (c = number of columns: the right end)
    bool format_;
    std::vector<Row> rows_;
    int chosen_ = -1, top_ = 0;
    std::string sort_ = "num";
};

// Owned by MainWindow, used on the message thread. It keeps no copy of the slots: it reads them from MainWindow's
// non-automatable state (digiSlots for the settings and source, digidrums for the 4-bit values played) and writes
// them through Host::editExtras, pushing an UndoEntry of kind Digi first.
class DigidrumWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 200, kY = 150;  // top-left corner before the user moves the window (logical pixels)

    explicit DigidrumWindow(MainWindow& main);

    // Opens the window in front of the others.
    void show();
    // Reads the chosen slot again from MainWindow's state and lays the window out (called by MainWindow::refresh
    // after each change); nothing while the window is closed.
    void refresh();

    // Slots of the project (plugin::slotCount) and the edited one (0 to count() - 1, kept by the editor
    // session).
    int count() const noexcept;
    int slot() const noexcept;
    void selectSlot(int k);  // clamped; refreshes the window
    // Slot previewed by the engine (EngineStatus::digiPreview): Play lit while the chosen slot loops.
    void refreshEngineStatus(const plugin::EngineStatus& t);

    // Banks: the library read again, a bank saved (same name: replaced), loaded again or deleted. Load and Delete
    // name the bank: the file can change between the menu and the confirmation (another instance).
    const std::vector<plugin::DigidrumBank>& banks();
    void saveBank(const std::string& name);
    void loadBank(const std::string& name);
    void deleteBank(const std::string& name);

    // Rectangle of an element (captures, tests): "digWin", "digSlot0" to "digSlot7" (the page shown), "digPrev",
    // "digNext", "digMemory" (its text) and "digGauge" (3-channel modes), "digName" (the name field), "digBanks",
    // "digWave", "digLoad", "digPlay", "digClear", "digRate", "digPreset0" to "digPreset2", "digResample", "digRoot",
    // "digFine",
    // "digLoop", "digStart", "digEnd", "digLinear", "digYm", "digNormalize", "digReverse", "digFade", "digSign",
    // "digGainDown", "digGainUp", "digStereo"; the typed values "digRateV", "digRootV", "digFineV", "digStartV",
    // "digEndV".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Slider (tests): "digRate", "digRoot", "digFine", "digStart", "digEnd".
    const gemui::Slider* slider(std::string_view id) const noexcept;
    std::string valueText(std::string_view id) const;  // text to the right of a slider (same names)
    bool playLit() const noexcept { return play_.on(); }  // a looping preview of the chosen slot plays
    // Button k of the page of slots shown and the memory line, empty when hidden (tests).
    const gemui::Button& slotButton(int k) const noexcept { return slots_[size_t(k)]; }
    std::string memoryLine() const { return memText_.visible() ? memText_.text() : std::string(); }
    // The name field and the drawing a file is dropped on.
    const gemui::TextField& nameField() const noexcept { return name_; }
    bool isWave(const gemui::Widget& w) const noexcept { return isOpen() && &w == &wave_; }

    // The drawing and the list (tests).
    const DigiWave& wave() const noexcept { return wave_; }
    DigiWave& wave() noexcept { return wave_; }
    const DigiList& list() const noexcept { return listView_; }
    bool listShown() const;
    void setListShown(bool on);
    // Loop start and Loop end of the chosen slot (values; 0: the part's edge), one undo step each.
    void setLoopStart(uint32_t v, bool push = true);
    void setLoopEnd(uint32_t v, bool push = true);
    // The tools of More (one undo step each): "fadein", "lowpass" and "highpass" (cutoff `hz`), "compress", "dither",
    // "trim", "silence".
    void tool(std::string_view name, double hz = 0);
    void setAdvisedRate();      // the advised rate, resampled whatever the Resample preference says
    double advisedRate() const;  // that of the chosen slot
    // The slots: the clipboard, Duplicate (into the first empty slot after it, chosen), two slots swapped (the pads
    // follow), the unused ones emptied, the used ones packed to the front in their order (the pads follow), every
    // rate lowered so that the samples fit the memory of the Atari; one undo step each.
    void copySlot();
    void pasteSlot();
    void duplicateSlot();
    void swapSlots(int a, int b);
    void deleteUnused();
    void compact();
    void fitMemory();
    // Tracks (Digidrum generator) and used instruments (Digidrum) whose pads play slot k.
    int usage(int k) const;
    // Export WAV of the chosen slot: its 8-bit source, or its 4-bit values as the chip renders them (`render`).
    void exportWav(bool render);
    // Load: several files into the slots that follow the chosen one.
    void loadSamples();
    // Several slots in one step (pushes the undo step of every slot first; nothing when nothing changes).
    // `then` runs after the change is applied, never when the memory question is cancelled.
    void editAll(const std::function<void(plugin::NonParamState&)>& fn, std::function<void()> then = {});

private:
    void build();   // creates and styles the widgets once
    void wire();    // connects them to edit, editBytes, setRate and the menus
    void layout();  // places the slot row, the two columns and the list; resizes the window
    const plugin::DigidrumSlotState& state() const noexcept;  // the chosen slot's settings and 8-bit source
    const plugin::SharedSamples<uint8_t>& nibbles() const noexcept;  // 4-bit values of the chosen slot
    // Setting of the slot (rate, note, tuning, loop, name): one step without the bytes, except during the gesture of
    // a slider already pushed (`push` false). Nothing changed: no step.
    void edit(const std::function<void(plugin::DigidrumSlotState&)>& fn, bool push = true);
    // Source and values (conversion, tools, Clear): one step that keeps them; the values are computed again from the
    // source (derived from the values for an older slot), the loop brought back within the new length.
    void editBytes(const std::function<void(plugin::DigidrumSlotState&, std::vector<int8_t>&)>& fn);
    void pushUndo(bool bytes);  // an UndoEntry of kind Digi for the chosen slot, with its bytes when `bytes`
    // Slider bound to a setting: one step at the first movement of each gesture.
    void bindSlider(gemui::Slider& s, bool& armed,
                    std::function<void(plugin::DigidrumSlotState&, double)> set);
    void banksMenu();  // Save..., the banks to load, Delete (BankMenu.h)
    // The name typed: into the slot it was typed for (nameSlot_), one undo step when it changes the name.
    void commitName();
    // Rate of the chosen slot in Hz: with Resample on, the source resampled to it from the slot as rateFrom_
    // holds it (the slot when the gesture or the change began), Start and End following; one undo step when `push`.
    void setRate(double hz, bool push);
    bool resampling() const;  // the "digiResample" preference
    plugin::DigiStereo stereoChoice() const;  // the Stereo preference
    void loadLibrary();   // reads Host::digidrumLibrary into banks_, or marks it unreadable
    void storeLibrary();  // writes banks_ back, unless the file was unreadable (an alert then)
    void confirm(const std::string& line, const std::string& button, std::function<void()> ok);  // alert, then ok

    MainWindow& m_;
    std::vector<plugin::DigidrumBank> banks_;  // the library as last read (loadLibrary)
    bool unreadable_ = false;                  // library file present but unreadable: never rewritten

    gemui::Label hint_{"4-bit samples played by the timer of a Digidrum track, at the rate below from the root note.",
                       12},
        hint2_{"Start to End is played; Loop repeats it while the note is held. The 8-bit source is kept.", 12};
    Rule sep_;

    // Slots, eight to a page: the arrows move the choice by eight.
    gemui::Label labSlot_{"Slot", 14};
    gemui::Button prev_{"<"}, next_{">"};
    std::array<DigiSlotButton, 8> slots_;
    std::vector<gemui::Button*> slotPtrs() {
        std::vector<gemui::Button*> v;
        for (auto& b : slots_) v.push_back(&b);
        return v;
    }
    // Memory of the Atari: the bytes the samples take and the gauge, in the 3-channel modes.
    gemui::Label labMemory_{"Memory", 14}, memText_{"", 14};
    MemoryGauge gauge_;

    // Slot column.
    gemui::Label labName_{"Name", 14};
    NameField name_;   // typed in place
    int nameSlot_ = 0;  // slot whose name the field shows
    // The values right of the sliders are typed too (sixth DAW test, item 66).
    gemui::Label labRate_{"Rate", 14};
    gemui::ValueField ratev_;
    gemui::Slider rate_;
    std::array<gemui::Button, 3> presets_;
    // A new rate resamples the source: preference "digiResample", off by default, as in the DMA window.
    gemui::Button resample_{"Resample"};
    std::optional<plugin::DigidrumSlotState> rateFrom_;  // the slot before the rate gesture, its source filled
    gemui::Label labRoot_{"Root", 14};
    gemui::ValueField rootv_;
    gemui::Slider root_;
    gemui::Label labFine_{"Fine", 14};
    gemui::ValueField finev_;
    gemui::Slider fine_;
    gemui::Label labStereo_{"Stereo", 14};
    gemui::Button stereo_;  // menu: Left, Right, Mix
    gemui::Button banksBtn_{"Banks"};
    // the Slot menu, the list, the advised rate.
    gemui::Button slotBtn_{"Slot"}, listBtn_{"List"}, advised_{"Advised"};
    DigiList listView_;
    // The slot clipboard (Slot > Copy): settings with their source, and the 4-bit values.
    std::optional<std::pair<plugin::DigidrumSlotState, plugin::SharedSamples<uint8_t>>> clip_;
    void slotMenu();
    void moreMenu();
    std::vector<DigiList::Row> listRows() const;  // every slot, sorted by the "digiListSort" preference
    // The handles of the drawing: Start, End, Loop start, Loop end set from a dragged value.
    void dragHandle(int handle, uint32_t v);
    bool handleArmed_ = false;  // a handle drag started: its first move pushes the undo step
    bool snapZero() const;      // preference "digiSnapZero" (on by default)
    bool showSource() const;    // preference "digiShowSource"
    // Set by the press on a slider, cleared by its first change, which pushes the gesture's undo step.
    bool rateArmed_ = false, rootArmed_ = false, fineArmed_ = false, startArmed_ = false, endArmed_ = false;
    int previewing_ = -1;  // slot previewed by the engine, -1: none
    bool looping() const noexcept;  // the chosen slot's preview plays with Loop on: Play stops it
    void stopPreview();  // sends the engine the command that stops the preview

    // Sample column.
    gemui::Label labSample_{"Sample", 14};
    DigiWave wave_;
    gemui::Button load_{"Load"}, play_{"Play"}, clear_{"Clear"};
    gemui::Button loop_{"Loop"};
    gemui::Label labStart_{"Start", 14}, labEnd_{"End", 14};
    gemui::ValueField startv_, endv_;
    gemui::Slider start_, end_;
    gemui::Label labConvert_{"4-bit", 14};
    gemui::Button convert_{"Linear"};  // menu: Linear, YM levels
    SwitchLabel labResampleX_{"Resample"}, labLoopX_{"Loop"}, labZeroX_{"Zero"}, labSourceX_{"8-bit"};
    gemui::Label labTools_{"Tools", 14};
    gemui::Button normalize_{"Normalize"}, reverse_{"Reverse"}, fade_{"Fade out"}, sign_{"Sign"},
        gainDown_{"-3 dB"}, gainUp_{"+3 dB"}, more_{"More"};
    // the view of the drawing and the loop of its own.
    gemui::Label labView_{"View", 14};
    gemui::Button zoomOut_{"-"}, zoomIn_{"+"}, zoomAll_{"All"}, zero_{"Zero"}, source8_{"8-bit"};
    gemui::Label labLoopStart_{"Loop start", 14}, labLoopEnd_{"Loop end", 14};
    gemui::ValueField loopStartV_, loopEndV_;
    gemui::Button wholeLoop_{"Whole"};
    plugin::GainRun gainRun_;  // -3 dB and +3 dB in a row, from the source before them
    void gain(double db);      // one -3 dB or +3 dB press, applied through gainRun_ (one undo step)
};

}  // namespace stym::pluginui
