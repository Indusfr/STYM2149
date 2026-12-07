// STYM2149 — pluginui: settings of the sound a step chooses, opened by a right click on a GEN, SRC or ENV cell of the
// Piano Roll (24/10/2026)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A STYM2149 window. The cell only chooses a generator, a source or a shape: the settings it brings into play are those
// of the focused track, so the window shows the main window's GENERATOR, SOURCE or ENVELOPE settings that the cell
// uses, and drives the main window's own controls (same callbacks, same undo steps, same values on both sides).
// GEN: SID Voice (Timer ratio, SID min vol, SID wave, the menu of its forms and its Steps, Period with Sine or Bounce,
// Width with Square) or Sync Buzzer (Tuning, N, D, Fine, YM Pad, Presets, its steps); Chip Voice has none, a line says
// so. FM Voice: Timer ratio, the FM wave with the menu of its scales, its Steps and the legend of their
// multiples. An empty GEN cell: the generator the step plays.
// SRC: as the SOURCE frame, the Noise title over Period and Attack, a rule, Volume, then Level; Period, Attack and
// Volume greyed when the cell's source does not use them. ENV: Env freq and EP.
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "pluginui/OkCancel.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// Owned by MainWindow, used on the message thread. Opened from a GEN, SRC or ENV cell of the Piano Roll. It holds no
// value of its own: each control mirrors a control of the main window (SliderRow::src, ButtonItem::src), forwards its
// callbacks to it, and refresh copies the main window's values, ranges, texts and greying back. The controls are made
// anew at each openFor (build) and laid out by a list of line functions (lines_).
class StepSoundWindow : public gemui::FloatWindow {
public:
    enum class Kind { Generator, Source, Envelope };
    static constexpr int kX = 330, kY = 140;  // top-left corner before the user moves the window (logical pixels)

    explicit StepSoundWindow(MainWindow& main);
    ~StepSoundWindow() override;

    // Opens the window in front for step `step` (from 0) of the focused track: GEN (value: the cell's generator, a
    // ymengine::Generator, or -1 for an empty cell), SRC (the cell's source, 0 to 7 as the SRC menu numbers them) or
    // ENV (value unused).
    void openFor(Kind kind, int step, int value);
    // Follows the main window's controls (called by MainWindow::refresh).
    void refresh();
    // The project replaced (SeqWindow::projectReplaced): closes without its Cancel, the snapshot forgotten.
    void forget();

    Kind kind() const noexcept { return kind_; }
    int generator() const noexcept { return gen_; }  // GEN: the generator shown
    // Controls (tests, captures), by id: "ratio", "vmin", "waveSteps", "wavePeriod", "waveWidth", "buzN", "buzD",
    // "buzFine", "buzzLen", "np", "atk", "vol", "level", "ef" (sliders, their fields with a "v" after the id; "ep" the EP
    // field); buttons "waveForm" (the menu of the SID wave's forms), "buzTuned", "buzPad", "buzPresets", "buzzStep0"
    // to "buzzStep7";
    // "stepWin" the window, "stepWave" the SID wave, "stepNone" the line of Chip Voice, "stepRule" the rule of SRC.
    // FM Voice: "fmSteps" (slider) and "fmScale" (the menu of the scales); "stepWave" is then the FM wave.
    gemui::Slider* slider(std::string_view id) noexcept;
    gemui::ValueField* field(std::string_view id) noexcept;
    gemui::Button* button(std::string_view id) noexcept;
    const gemui::Label* label(std::string_view id) const noexcept;  // the label of a slider row
    std::optional<gemui::Rect> rectOf(std::string_view id) const;  // none for a control hidden

private:
    // A slider row of the main window, shown again: label (left or above), slider, a text before the field ("x"), the
    // field and its unit.
    struct SliderRow {
        std::string id;
        gemui::Label label, pre, unit;
        gemui::Slider slider;
        gemui::ValueField field;
        // The main window's controls it mirrors (owned by MainWindow); src null for the EP row (a field only).
        gemui::Slider* src = nullptr;
        gemui::ValueField* srcField = nullptr;
        gemui::Label* srcLabel = nullptr;
        bool above = false;       // the label on a line of its own
        bool held = false;        // a gesture of this slider is in progress
        double labelW = 0;        // labels of a column lined up
        bool ownDim = false;      // greyed by the cell, whatever the main window shows
        bool ownDimmed = false;  // with ownDim: greyed now (set by build from the cell's source)
        const SliderRow* alignTo = nullptr;  // its slider ends where that row's does (SID Voice)
        std::function<bool()> showWith;  // shown only while it says so
    };
    // A button of the main window shown again: its text, icon, lit and enabled states copied at refresh.
    struct ButtonItem {
        std::string id;
        gemui::Button button;
        gemui::Button* src = nullptr;  // the main window's button
    };
    // The value field of a row: its width in characters, padding characters and typing mask (gemui::ValueField).
    struct FieldSpec {
        int minChars = 2, pad = 0;
        std::string mask;
    };

    void clear();  // removes and destroys every control made by build
    // Makes a row mirroring the main window's slider `src` (its range, tooltip, gesture and undo callbacks) and field.
    SliderRow& addSlider(std::string id, const char* label, gemui::Slider& src, gemui::ValueField& srcField,
                         gemui::Label* srcLabel, FieldSpec spec, bool above);
    // Makes a button mirroring `src`; its click calls src's, or `click` (given this window's button, so that a menu
    // opens under it).
    ButtonItem& addButton(std::string id, gemui::Button& src, std::function<void(gemui::Button&)> click = {});
    gemui::Label& addHeading(const char* text);
    // The name of a check box, which a click on toggles it.
    SwitchLabel& addSwitch(const char* text, gemui::Button& box);
    void build();  // the controls of kind_ (and of the generator for GEN), with one line function each in lines_
    // Runs the line functions top to bottom, then fits the window to them (its width: rowW_).
    void layout();
    std::string titleText() const;  // "GENERATOR - 3 [SID Voice]", "SOURCE - 3", "ENVELOPE - 3"

    MainWindow& m_;
    Kind kind_ = Kind::Generator;
    // The cell opened (openFor), the generator shown, and the track focused then (another one closes the window).
    int step_ = 0, value_ = 0, gen_ = 0, track_ = 0;
    double rowW_ = 0;  // width of the rows: that of a main window frame, more for a long title (layout)
    std::vector<std::unique_ptr<SliderRow>> rows_;
    std::vector<std::unique_ptr<ButtonItem>> buttons_;
    std::vector<std::unique_ptr<gemui::Label>> headings_;
    std::vector<std::unique_ptr<SwitchLabel>> switches_;
    SidWaveGrid wave_;
    gemui::Label none_{"Chip Voice: no settings of its own"};
    Paragraph fmLegend_;  // the multiples of the FM wave's steps
    Rule srcRule_;        // SRC: between Attack and Volume
    gemui::Label hint_{"", 12};
    // Layout, top to bottom: each places its controls at (x, y), the row's top left, and returns the height it took.
    std::vector<std::function<double(double x, double y)>> lines_;
    OkCancel okCancel_;
    int snapTrack_ = -1;  // the track of the snapshot
    std::array<bool, 3> kinds_{};  // the kinds of cell (Kind) shown since the snapshot: what Cancel puts back
};

}  // namespace stym::pluginui
