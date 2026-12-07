// STYM2149 — pluginui: the SAMPLE EDITOR, one window for the DMA samples and the Digidrums
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 22/11/2026 19:39 (« L'édition actuelle n'est pas au niveau de qualité du reste de l'application »), 19:45
// (« Tout » : the 14 proposals), 20:25 (mock-up B: « beaucoup plus lisible et accessible »), 20:26 (an entry of the
// desktop's menu). A click on the drawing of the DMA or Digidrums window, Generators > Samples > Sample editor (^O)
// or the slot menu at the top of the window opens a slot here.
//
// Mock-up B: on the left, the tools (Undo, Redo, Cut, Copy, Paste, Delete, Silence, Trim, Pencil, the zoom), the
// overview of the whole sample with the frame of what the drawing shows (dragged to move it), the time ruler (ms,
// frames or steps of the sequencer), the drawing on two lanes (a Digidrum's 8-bit source above, the 4-bit values the
// machine plays below; a stereo DMA sample's left and right) or overlaid, the status line (cursor, selection, peak) and
// Listen (Play, Selection, From cursor, Stop, Loop); on the right, the frames INFO (name, rate, format, bytes,
// duration, the share of the Atari's memory), PART AND LOOP (Start, End, Loop, Zero, the loop's frames, Listen to the
// joint), PROCESS (the tools on the selection, or on the whole sample without one) and FILE (Import, Export, Advised).
// GEM's scroll bars on the window's edges and its size box; the full box gives it the desktop.
//
// The drawing: a press and a drag select frames (Shift extends the selection, a double click selects everything), the
// cursor at the press; Start, End, Loop start and Loop end are dragged by their handles (Zero: to the nearest zero
// crossing); the wheel zooms around the pointer, Shift+wheel scrolls; with the Pencil, at a zoom where a frame takes
// two pixels or more, a drag redraws the frames. The window keeps an undo history of its own (Undo, Redo, ^Z, ^Y),
// and each change is also one step of the project's undo.
#pragma once
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Scroll.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/SampleEdit.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;
class SampleEditorWindow;

// The slot edited: a DMA sample or a Digidrum.
struct SampleSlotRef {
    bool dma = false;
    int slot = 0;
    bool operator==(const SampleSlotRef&) const = default;
};

// The part played and its loop, in frames (0: the edge, as in DmaSlot and DigidrumSlot).
struct SamplePartState {
    uint32_t start = 0, end = 0;
    bool loop = false;
    uint32_t loopStart = 0, loopEnd = 0;
    bool operator==(const SamplePartState&) const = default;
};

// What the editor shows of a slot.
struct SampleDoc {
    SampleSlotRef ref;
    plugin::SampleBuf buf;          // the bytes: a DMA sample, or a Digidrum's 8-bit source
    std::vector<uint8_t> nibbles;   // a Digidrum's 4-bit values (the machine's lane)
    SamplePartState part;
    double rateHz = 0;
    std::string name;
    bool operator==(const SampleDoc&) const = default;
};

// The drawing (lanes, selection, cursor, play head, handles), the overview and the ruler, sharing the editor's view.
class SampleWaveView : public gemui::Widget {
public:
    explicit SampleWaveView(SampleEditorWindow& w) : w_(w) {}
    enum Handle : int { kNone = -1, kStart, kEnd, kLoopStart, kLoopEnd };
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;  // a gesture cut short ends as a release would end it (review 22/11/2026, R9)
    void mouseDoubleClick(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;
    double frameAt(int x) const noexcept;  // the frame under x (fractional), in the view
    int xOf(double frame) const noexcept;
    int handleAt(int x) const noexcept;    // within 4 px, kNone otherwise
    int laneValueAt(int y, int* lane) const noexcept;  // the byte under y and its lane (the pencil)

private:
    enum class Drag : uint8_t { None, Select, Handle, Pencil };
    SampleEditorWindow& w_;
    Drag drag_ = Drag::None;
    int handle_ = kNone;
    double anchor_ = 0;  // the selection's other end
    int penLane_ = 0;
    uint32_t penFrame_ = 0;
    int penValue_ = 0;
};

class SampleOverview : public gemui::Widget {
public:
    explicit SampleOverview(SampleEditorWindow& w) : w_(w) {}
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    gemui::Pointer pointer() const noexcept override { return gemui::Pointer::Move; }

private:
    SampleEditorWindow& w_;
    double grab_ = 0;  // the pointer's frame minus the view's first one, at the press
};

class SampleRuler : public gemui::Widget {
public:
    explicit SampleRuler(SampleEditorWindow& w) : w_(w) {}
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;  // the cursor there

private:
    SampleEditorWindow& w_;
};

class SampleEditorWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 40, kY = 60;
    static constexpr int kW = 1120, kH = 600;    // smallest size, frame included
    static constexpr int kColW = 300;            // the right column of frames
    enum class Lanes : uint8_t { Two, Overlaid, Source, Machine };
    enum class Units : uint8_t { Ms, Frames, Steps };

    explicit SampleEditorWindow(MainWindow& main);

    // Opens the window on a slot (the last one edited without `ref`), in front.
    void show(std::optional<SampleSlotRef> ref = std::nullopt);
    // Reads the slot again from MainWindow's state (after every change), nothing while closed.
    void refresh();
    // The play head of the preview (EngineStatus::dmaPreviewFrame, digiPreviewFrame).
    void refreshEngineStatus(const plugin::EngineStatus& t);
    // The keys with the window in front: ^Z ^Y ^X ^C ^V, Delete, Space (play or stop), Home, End.
    bool key(const gemui::KeyEvent& e);
    // A file dropped on the drawing: loaded into the slot.
    bool isWave(const gemui::Widget& w) const noexcept { return isOpen() && &w == &wave_; }

    // State (tests, the drawing).
    const SampleDoc& doc() const noexcept { return doc_; }
    SampleSlotRef slotRef() const noexcept { return doc_.ref; }
    double viewStart() const noexcept { return v0_; }
    double viewEnd() const noexcept { return v1_; }
    std::optional<plugin::FrameRange> selection() const noexcept;  // empty selections are none
    uint32_t cursor() const noexcept { return cursor_; }
    Lanes lanes() const noexcept { return lanes_; }
    Units units() const noexcept { return units_; }
    bool pencil() const noexcept { return pencil_; }
    bool snapZero() const;
    size_t undoSize() const noexcept { return undo_.size(); }
    size_t redoSize() const noexcept { return redo_.size(); }
    static bool hasClipboard() noexcept;
    static void clearClipboard() noexcept;  // (screenshots: the same Paste whatever ran before)

    // Actions (buttons, keys, tests).
    void select(uint32_t a, uint32_t b);  // [a, b), a == b: none (the cursor there)
    void selectAll();
    void setCursor(uint32_t f);
    void zoom(double factor, double at);  // below 1: in
    void zoomTo(double a, double b);
    void scrollTo(double first);
    void zoomSelection();
    void zoomAll();
    void cut();
    void copy();
    void paste();
    void erase();  // Delete
    void silence();
    void insertSilence(uint32_t frames);
    void trim();
    void undo();
    void redo();
    void setPencil(bool on);
    void setLanes(Lanes l);
    void setUnits(Units u);
    void setPart(const SamplePartState& p, bool push = true);  // one step of both undo histories
    void listen(int what);  // 0 the part (Play), 1 the selection, 2 from the cursor
    void stopListening();
    // Another project shown (File > Load, a tab, New...): the editor's own Undo and Redo, which name the old
    // project's slots, forgotten with its preview and a gesture in progress (non-regression 23/11/2026, N3).
    void projectReplaced();
    void listenJoint();     // 200 ms around the loop's joint, in a loop
    // The tools of PROCESS (on the selection, or everything): "normalize", "gain" (value: dB), "fadein", "fadeout"
    // (value 1: the curve), "reverse", "silence", "dc", "lowpass", "highpass" (value: Hz), "resample" (value: Hz).
    void process(std::string_view tool, double value = 0);
    // The pencil's edit: frames drawn while a drag lasts, one undo step at its release.
    void penBegin();
    void penDraw(uint32_t f0, int v0, uint32_t f1, int v1, int lane);
    void penEnd();
    void handleDrag(int handle, double frame);  // a handle dragged (Zero applied); handleDone ends the step
    void handleDone();

    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    int minWidth() const override { return kW; }
    int minHeight() const override { return kH; }

private:
    friend class SampleWaveView;
    friend class SampleOverview;
    friend class SampleRuler;

    void build();
    void wire();
    void layout();
    void readDoc();      // doc_ from MainWindow's state
    void updateLabels(); // INFO, the fields, the status line, the buttons
    plugin::FrameRange target() const noexcept;  // the selection, or the whole sample
    // The bytes changed by `fn` (with the part, which follows the frames inserted or removed); one step of each undo,
    // then `then` (not when the memory box is cancelled).
    void editBuf(const std::function<void(plugin::SampleBuf&, SamplePartState&)>& fn, std::function<void()> then = {});
    void commit(const SampleDoc& d, bool pushOwn);  // into the project, one project undo step
    // `d` as one step of each undo (`before` on the editor's), after the memory check of the Atari, then `then`.
    void commitStep(const SampleDoc& before, const SampleDoc& d, std::function<void()> then = {});
    void pushOwn();  // the editor's undo step: the document as it is now
    void clampView();
    void slotMenu();
    void exportMenu();
    void processDialog(std::string_view tool);
    void importFile();
    double framesPerStep() const;  // the ruler in steps

    MainWindow& m_;
    SampleDoc doc_;
    SampleSlotRef last_;
    double v0_ = 0, v1_ = 0;  // frames shown
    uint32_t selA_ = 0, selB_ = 0, cursor_ = 0;
    double head_ = -1;  // play head, -1 none
    bool listening_ = false;
    Lanes lanes_ = Lanes::Two;
    Units units_ = Units::Ms;
    bool pencil_ = false;
    bool penActive_ = false, handleActive_ = false;
    SampleDoc penStart_;
    std::vector<SampleDoc> undo_, redo_;
    int userW_ = kW, userH_ = kH;

    // Left column.
    gemui::Button slotBtn_, load_{"Load"};
    // The row of tools, the zoom and Listen: icons with their tooltips (Indus, 26/11/2026 06:33).
    gemui::Button undoBtn_, redoBtn_, cut_, copy_, paste_, delete_, silence_, trim_, pencilBtn_;
    gemui::Label labZoom_{"Zoom", 14};
    gemui::Button zoomOut_, zoomIn_, zoomSel_, zoomAll_;
    SampleOverview overview_{*this};
    SampleRuler ruler_{*this};
    SampleWaveView wave_{*this};
    gemui::Label status_{"", 8};
    gemui::Label labShow_{"Show", 14}, labRuler_{"Ruler", 14};
    gemui::Button showBtn_, unitsBtn_;
    gemui::Label labListen_{"Listen", 14};
    gemui::Button play_, playSel_, playCursor_, stop_;
    SwitchLabel labLoopListen_{"Loop"};
    gemui::Button loopListen_{"Loop"};
    // Right column.
    gemui::GroupBox info_{"INFO"}, partBox_{"PART AND LOOP"}, processBox_{"PROCESS"}, fileBox_{"FILE"};
    gemui::Label infoName_{"", 14}, infoRate_{"", 14}, infoFormat_{"", 14}, infoBytes_{"", 14}, labMem_{"", 14};
    MemoryGauge gauge_;
    gemui::Label labStart_{"Start", 14}, labEnd_{"End", 14}, labFrom_{"From", 14}, labTo_{"To", 14};
    gemui::ValueField startv_, endv_, fromv_, tov_;
    SwitchLabel labLoop_{"Loop"}, labZero_{"Zero"};
    gemui::Button loop_{"Loop"}, zero_{"Zero"}, joint_{"Listen to the joint"};
    std::vector<std::unique_ptr<gemui::Button>> tools_;
    gemui::Button import_{"Import"}, export_{"Export"}, advised_{"Advised"};
    gemui::ScrollBar hbar_, vbar_;
};

}  // namespace stym::pluginui
