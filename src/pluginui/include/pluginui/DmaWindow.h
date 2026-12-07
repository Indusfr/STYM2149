// STYM2149 — pluginui: DMA window, sample bank of the STE's DMA sound: samples by pages of eight
// (rate, mono or stereo, part played, root note, loop, name), memory of the Atari, loading, preview and tools
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A STYM2149 window (the prototype has none; a maxYMiser feature). The DMA sound plays with the STE
// machine (Computer): elsewhere, a button switches to it. The tracks of the DMA type play these samples (DMA tracks in
// 3-channel mode, DMA type in 32-channel mode); the track chooses its own in the GENERATOR frame. Here: the slots,
// eight to a page turned by the arrows (127 by default, up to 255 set in Settings, as long as the memory
// allows; the chosen one is edited, one past the memory crossed out), in the 3-channel modes the memory the
// samples take out of that of the Atari chosen in Settings with its gauge, the name of the chosen one
// (the file loaded, or typed in its field), its drawing (a click loads a file, a file dropped on it too),
// Load, Play, Clear, the part played (Start, End), rate (resampled with Resample on), Mono or Stereo, Loop, root
// note, fine tune and the tools: those of the Digidrums (Normalize, Reverse, Fade out) with Sign and Gain
// (±3 dB), on the left, right or both channels of a stereo sample. Banks: save the samples under a name,
// load them again, delete them, in a library shared by every project (Host::dmaLibrary), as the Digidrums window does.
// Loading a file into a slot that holds a sample asks first. Loading a file or a bank could not be undone
// earlier (see below: it is now one undo step); the other settings are each one undo step (one per gesture for a
// slider).
//
// (Indus, 16/11/2026 20:28), on the model of the Digidrums window's: Start, End, Loop start and Loop end
// dragged on the drawing, zoomed by the wheel or the + and - buttons, a handle stopping on the nearest zero crossing
// with Zero on (preference "dmaSnapZero"); a loop of its own inside the part (0: the part's edge); Tone plays the
// preview through the bass and treble of the Microwire (preference "dmaPreviewTone"); with the window in front, the
// keys that play notes play the chosen sample at their pitch from its root note; More: Fade in, Low-pass, High-pass,
// Invert phase, Swap L and R, Trim to Start-End, Cut silence; Advised resamples to the advised rate; the Slot menu:
// Copy, Paste, Duplicate, Move before or after, Delete unused, Compact, Fit memory, Export WAV, Export raw bytes; a
// slot button dragged onto another swaps them; the tracks and instruments that name a slot follow it. List shows
// every slot (number, name, length, rate, format, bytes, use) sorted by a click on a column head (preferences
// "dmaList", "dmaListSort"). Load takes several files into the slots that follow. Loading a file or a bank is one undo
// step. The gauge shows each slot's bytes, the Digidrums' first, the chosen one in grey.
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "plugincore/DmaBanks.h"
#include "plugincore/DmaSample.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/DigidrumWindow.h"  // DigiSlotButton, DigiList
#include "pluginui/Widgets.h"
#include "ymengine/Dma.h"

namespace stym::pluginui {

class MainWindow;

// Owned by MainWindow, used on the message thread. It keeps no copy of the bank: it reads MainWindow's
// non-automatable state (dma for the settings of the slots, dmaSamples for their bytes, dmaNames for their
// names) and writes it through Host::editExtras, pushing an UndoEntry of kind Dma first.
class DmaWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 160, kY = 180;  // top-left corner before the user moves the window (logical pixels)

    explicit DmaWindow(MainWindow& main);

    // Opens the window in front of the others.
    void show();
    void showSlot(int slot);  // opened on a slot (button of the GENERATOR frame); clamped to count()
    // Reads the chosen slot again from MainWindow's state and lays the window out (called by MainWindow::refresh
    // after each change); nothing while the window is closed.
    void refresh();
    int slot() const noexcept { return sel_; }  // edited slot (interface state)
    int count() const noexcept;                 // slots of the project (plugin::slotCount)
    // Slot previewed by the engine (EngineStatus::dmaPreview): Play lit while the chosen slot loops.
    void refreshEngineStatus(const plugin::EngineStatus& t);

    // Rectangle of an element (captures, tests): "dmaWin", "dmaUseSte", "dmaSlot0" to "dmaSlot7" (the page shown),
    // "dmaPrev", "dmaNext", "dmaMemory" (its text) and "dmaGauge" (3-channel modes), "dmaName" (the
    // name field), "dmaWave",
    // "dmaLoad", "dmaPlay", "dmaClear", "dmaStart", "dmaEnd", "dmaStartV", "dmaEndV" (typed values), "dmaRate0" to
    // "dmaRate3", "dmaResample", "dmaMono", "dmaStereo", "dmaLoop", "dmaRoot", "dmaRootV" (its typed value),
    // "dmaFine", "dmaFineV", "dmaNormalize", "dmaReverse", "dmaFade", "dmaSign", "dmaGainDown", "dmaGainUp",
    // "dmaChanL", "dmaChanR", "dmaBanks".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Slider (tests): "dmaRoot", "dmaFine", "dmaStart", "dmaEnd".
    const gemui::Slider* slider(std::string_view id) const noexcept;
    std::string status() const { return status_.text(); }  // the line on the machine and the tracks (tests)
    bool playLit() const noexcept { return play_.on(); }  // a looping preview of the chosen slot plays
    // Button k of the page of slots shown and the memory line, empty when hidden (tests).
    const gemui::Button& slotButton(int k) const noexcept { return slots_[size_t(k)]; }
    std::string memoryLine() const { return memText_.visible() ? memText_.text() : std::string(); }
    // The name field and the drawing a file is dropped on.
    const gemui::TextField& nameField() const noexcept { return name_; }
    bool isWave(const gemui::Widget& w) const noexcept { return isOpen() && &w == &wave_; }
    std::string rootText() const { return rootv_.text(); }
    std::string fineText() const { return finev_.text(); }  // "+12 ct"
    std::string startText() const { return startv_.text(); }  // Start and End in frames
    std::string endText() const { return endv_.text(); }
    // Short name of rate k (index of ymengine::kDmaRateHz, clamped to 0-3): "6.3k" to "50k".
    static std::string rateName(int k);

    // Named banks, read again from the library at each call. Saving under an existing name replaces that bank;
    // loading replaces the samples (one undo step); an unreadable library is never overwritten.
    const std::vector<plugin::DmaBank>& banks();
    void saveBank(const std::string& name);
    void loadBank(const std::string& name);
    void deleteBank(const std::string& name);

    // The drawing and the list (tests).
    const DmaWave& wave() const noexcept { return wave_; }
    DmaWave& wave() noexcept { return wave_; }
    const DigiList& list() const noexcept { return listView_; }
    bool listShown() const;
    void setListShown(bool on);
    // Loop start and Loop end of the chosen slot (frames; 0: the part's edge), one undo step each.
    void setLoopStart(uint32_t v, bool push = true);
    void setLoopEnd(uint32_t v, bool push = true);
    // The tools of More (one undo step each), on the channels chosen with L and R: "fadein", "invert", "lowpass" and
    // "highpass" (cutoff `hz`); on the whole sample: "swap" (stereo), "trim", "silence".
    void moreTool(std::string_view name, double hz = 0);
    int advisedRate() const;  // index of the advised rate of the chosen slot (plugin::dmaAdvisedRate)
    void setAdvisedRate();    // resampled to it, whatever the Resample button says; one undo step with the bytes
    // The slots: the clipboard, Duplicate (into the first empty slot after it, chosen), two slots swapped (the tracks
    // and instruments that name them follow), the unused ones emptied, the used ones packed to the front in their order,
    // rates lowered one step at a time (the largest sample first) until the samples fit the memory; one undo step each.
    void copySlot();
    void pasteSlot();
    void duplicateSlot();
    void swapSlots(int a, int b);
    std::vector<int> autoSlots() const;  // per track, the slot its rank plays (permuteSlots), -1 none
    void deleteUnused();
    void compact();
    void fitMemory();
    // Tracks (DMA generator) and used instruments (DMA) that play slot k; a track or an instrument without a slot of
    // its own (the one of its rank) counts for each of the first eight.
    int usage(int k) const;
    // Export of the chosen slot: a WAV file (mono or stereo, 8-bit), or its bytes as they are (.raw, .spl).
    void exportSample(bool raw);
    // Load: several files into the slots that follow the chosen one.
    void loadSamples();
    // Several slots in one step (pushes the undo step of every slot first; nothing when nothing changes).
    // `then` runs after the change is applied, never when the memory question is cancelled.
    void editAll(const std::function<void(plugin::NonParamState&)>& fn, std::function<void()> then = {});
    // A key of the keyboard that plays notes, with the window in front: the chosen sample at that note (its release
    // stops a looping one). previewNote: the same from a note number (tests).
    bool key(const gemui::KeyEvent& e);
    void keyUp(const gemui::KeyEvent& e);
    void previewNote(int note);
    bool toneOn() const;  // the preview through the Microwire's bass and treble (preference "dmaPreviewTone")

private:
    void build();   // creates and styles the widgets once
    void wire();    // connects them to edit, editBytes, setRate, the tools and the menus
    void layout();  // the status line, the slot row, the slot and sample columns, the list; resizes the window
    bool ste() const noexcept;  // the STE machine is chosen: the DMA sound exists
    const ymengine::DmaParams& params() const noexcept;  // every slot's settings (NonParamState::dma)
    const plugin::SharedSamples<int8_t>& bytes() const noexcept;  // sample of the chosen slot
    uint32_t frames() const noexcept;                   // its frames (one stereo frame: two bytes)
    // Setting of the chosen slot: one undo step (without the bytes) when it changes something and `push` is set (the
    // first change of a slider gesture). The Root slider does not come through here: its own handler makes one step
    // per gesture.
    void edit(const std::function<void(ymengine::DmaSlot&)>& fn, bool push = true);
    // Start, End or Fine slider: one undo step per gesture, `set` writing the value into the slot.
    void bindSlider(gemui::Slider& s, bool& armed, std::function<void(ymengine::DmaSlot&, double)> set);
    // Bytes of the chosen slot (tools, Clear, switch mono ↔ stereo): one step that keeps them.
    void editBytes(const std::function<void(ymengine::DmaSlot&, std::vector<int8_t>&)>& fn);
    void pushUndo(int slot);  // Dma step: settings, and bytes of `slot` (-1: without bytes)
    void setStereo(bool stereo);  // the bytes converted: each byte doubled, or each pair averaged; one undo step
    // Rate k of the chosen slot: with Resample on, the bytes resampled to it, Start and End following.
    void setRate(int k);
    void commitName();  // the name typed, into the slot it was typed for (nameSlot_): one undo step
    // Tool on the chosen slot's bytes, on the channels chosen with L and R; Reverse mirrors Start and End when
    // every frame turns round (mono, or both channels); Gain steps in a row start from the bytes before them.
    void tool(plugin::DmaTool t, double db = 0);
    void loadLibrary();   // reads Host::dmaLibrary into banks_, or marks it unreadable
    void storeLibrary();  // writes banks_ back, unless the file was unreadable (an alert then)
    void banksMenu();     // Save..., the banks to load, Delete (BankMenu.h)
    // Alert for a destructive action: Cancel first, as the default (gemConfirm); `ok` runs on the other button.
    void confirm(const std::string& line, const std::string& button, std::function<void()> ok);

    MainWindow& m_;
    int sel_ = 0;              // edited slot, 0 to count() - 1
    int previewing_ = -1;      // slot previewed by the engine, -1: none
    bool looping() const noexcept;  // the chosen slot's preview plays with Loop on: Play stops it
    void stopPreview();             // sends the engine the command that stops the preview
    bool rootArmed_ = false;   // set by the press on the Root slider, cleared by the change that pushes the undo step
    bool startArmed_ = false, endArmed_ = false, fineArmed_ = false;  // the same for Start, End and Fine
    gemui::Label status_{"", 14};      // machine and the tracks that can play the bank
    gemui::Button useSte_{"Use STE"};  // shown on the ST machine only
    gemui::Label hint_{"8-bit signed samples, within the memory of the Atari. A DMA track plays one of them, tuned "
                       "from its root note.",
                       12},
        hint2_{"3 ch: the DMA track follows the YM tracks. 16 to 64 ch: any track can use the DMA type.", 12};
    Rule sep_;

    // Laid out like the Digidrums window: the slot column on the left, the sample column on the right.
    gemui::Label labSlot_{"Slot", 14};
    gemui::Button prev_{"<"}, next_{">"};  // pages of eight: the choice moves by eight
    std::array<DigiSlotButton, 8> slots_;
    std::vector<gemui::Button*> slotPtrs() {
        std::vector<gemui::Button*> v;
        for (auto& b : slots_) v.push_back(&b);
        return v;
    }
    // Memory of the Atari: the bytes the samples take and the gauge, in the 3-channel modes.
    gemui::Label labMemory_{"Memory", 14}, memText_{"", 14};
    MemoryGauge gauge_;
    gemui::Label labName_{"Name", 14};
    NameField name_;    // typed in place
    int nameSlot_ = 0;  // slot whose name the field shows
    DmaWave wave_;
    gemui::Button load_{"Load"}, play_{"Play"}, clear_{"Clear"};
    gemui::Label labStart_{"Start", 14}, labEnd_{"End", 14};
    gemui::ValueField startv_, endv_;  // typed too, in frames
    gemui::Slider start_, end_;
    gemui::Label labRate_{"Rate", 14};
    std::array<gemui::Button, ymengine::kDmaRates> rates_;
    // A new rate resamples the sample: preference "dmaResample", off by default.
    gemui::Button resample_{"Resample"};
    gemui::Label labFormat_{"Format", 14};
    gemui::Button loop_{"Loop"};
    gemui::Button format_{"Mono"};  // menu: Mono, Stereo
    SwitchLabel labResampleX_{"Resample"}, labLoopX_{"Loop"}, labZeroX_{"Zero"};
    gemui::Label labRoot_{"Root", 14};
    gemui::ValueField rootv_;  // typed too (sixth DAW test, item 66)
    gemui::Slider root_;
    gemui::Label labFine_{"Fine", 14};  // fine tune of the slot in cents
    gemui::ValueField finev_;
    gemui::Slider fine_;
    gemui::Label labSample_{"Sample", 14};  // over the drawing, Load, Play and Clear on its line
    gemui::Label labTools_{"Tools", 14};
    gemui::Button normalize_{"Normalize"}, reverse_{"Reverse"}, fade_{"Fade out"}, sign_{"Sign"},
        gainDown_{"-3 dB"}, gainUp_{"+3 dB"};
    // Channels the tools work on in stereo: bit 0 left, bit 1 right, at least one lit. Interface state, not
    // saved; L and R are greyed for a mono or empty sample.
    gemui::Button chanL_{"L"}, chanR_{"R"};
    unsigned toolCh_ = 3;
    gemui::Button banksBtn_{"Banks"};  // under Fine, as in the Digidrums window
    std::vector<plugin::DmaBank> banks_;  // the library as last read (loadLibrary)
    bool unreadable_ = false;  // the library file exists but could not be read
    plugin::GainRun gainRun_;  // -3 dB and +3 dB in a row, from the bytes before them

    gemui::Button slotBtn_{"Slot"}, listBtn_{"List"}, advised_{"Advised"}, more_{"More"}, tone_{"Tone"};
    gemui::Label labView_{"View", 14};
    gemui::Button zoomOut_{"-"}, zoomIn_{"+"}, zoomAll_{"All"}, zero_{"Zero"};
    gemui::Label labLoopStart_{"Loop start", 14}, labLoopEnd_{"Loop end", 14};
    gemui::ValueField loopStartV_, loopEndV_;
    gemui::Button wholeLoop_{"Whole"};
    DigiList listView_{true};  // with the Format column
    // The slot clipboard (Slot > Copy): settings, bytes and name.
    struct Clip {
        ymengine::DmaSlot slot;
        plugin::SharedSamples<int8_t> bytes;
        std::string name;
    };
    std::optional<Clip> clip_;
    bool handleArmed_ = false;  // a handle drag started: its first move pushes the undo step
    int heldKey_ = -1;  // offset of the key playing the preview (key), -1: none
    bool snapZero() const;  // preference "dmaSnapZero" (on by default)
    // A handle of the drawing moved to frame v: snapped with Zero, Start / End kept apart, or the loop's ends.
    void dragHandle(int handle, uint32_t v);
    void slotMenu();  // Copy, Paste, Duplicate, Move, Delete unused, Compact, Fit memory, the exports
    void moreMenu();  // Fade in, Low-pass, High-pass, Invert, Swap L and R, Trim, Cut silence
    std::vector<DigiList::Row> listRows() const;  // every slot, sorted by the "dmaListSort" preference
    void preview(int note);  // the chosen slot, at a note (-1: its rate), through the Microwire with Tone on
};

}  // namespace stym::pluginui
