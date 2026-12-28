// STYM2149 — gemui: GEM alert and prompt boxes
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The prototype's .alert (#msgWin, #confirmWin, #promptWin): double frame like a window, 24 px / 32 px margins, text
// centred on lines of 1.6 × 16 px (paragraph followed by 16 px), buttons centred 18 px below the text (the two
// margins collapse), 14 px apart, the default button with a 4 px border; prompt box: buttons just below the field's
// paragraph, one space apart. The box is centred at 38 % of the desktop height, over a 25 % black veil (Desktop).
// Enter activates the default button, Escape the cancel button.
// Keyboard (gemConfirm, gemPrompt): Tab and Shift+Tab move the focus from one button to the next (the field is part
// of the cycle in a prompt box); the browser's focus ring, rounded corners on the button's border, only shows after
// a Tab (:focus-visible). Confirmation: Enter and Escape cancel, whatever has the focus; prompt box: Enter activates
// the button that has the focus, OK from the field.
// Picture (STYM2149, Information box): an image centred above the text, each pixel drawn as a square of
// `pictureScale` pixels (transparent pixels, alpha 0, left out), followed by the 16 px of a paragraph. An animated
// picture (the demo of the Information box) is opaque, drawn whole as an image and repainted alone at each frame.
// Choice rows (STYM2149, WAV dialogue of the File menu): below the text, one row per setting, its label
// followed by radio buttons (.btn, the chosen option in reverse video, .on), one space apart; 10 px between the rows;
// the labels form a column, the block is centred.
// Slider row (STYM2149, the subsong of an SNDH import): below the choice rows, its label, a slider and its
// value, centred; Left and Right move it by one. An action button acts without closing the box (no EXIT border):
// the Listen button of that box, lit while it plays.
// Image (STYM2149): GEM's form_alert puts one of three images at the left of the text, the note (!), the
// question (?) and the stop sign, drawn by Indus (32 × 32, AlertIcons.cpp), each pixel a 2 × 2 square like the desktop
// icons, 16 px before the text, in the middle of the box's height; the text is then aligned left beside it.
// Check rows (STYM2149, Replay BIN export): below the slider row, one GEM check box per setting (16 px, the
// cross of the CROSSED state while on, as in the Audio/MIDI window) followed by its label, the block centred
// and its rows aligned left; a row disabled (DISABLED state) is drawn in grey and does not switch.
// Field rows (STYM2149, SNDH headers): below the check rows, a label column then a GEM text field per row
// (TextField, the text from the left), 10 px between the rows; a click or Tab moves from one field to the next, Enter
// activates the default button.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Desktop.h"
#include "gemui/Scroll.h"

namespace stym::gemui {

// The images of GEM's alerts (form_alert): ! (note), ? (question), the stop sign; None: no image.
enum class AlertIcon : uint8_t { None, Note, Question, Stop };

// A modal box owned by the desktop: open() lays it out and hands it to Desktop::openModal; a button, Enter or Escape
// closes it (the box is destroyed), then its callback receives the result.
class Alert : public WindowFrame {
public:
    struct Line {
        std::string text;  // empty: blank line (<br><br>)
        int px = 16;       // 12: note (.hint)
        Color color = colors::kBlack;
    };
    // A choice row: its label and its options, one of them picked (selected: the one picked at opening).
    struct Choice {
        std::string label;
        std::vector<std::string> options;
        int selected = 0;
        // A GEM pop-up button showing the option picked, its menu holding the options, rather than a row of buttons
        // (Indus, 06/12/2026 04:52): option(row, 0) is that button.
        bool popup = false;
        // An editable text after the label (Indus, 26/12/2026 11:14, the channels' names of the MIDI import):
        // `fieldChars` characters wide (0: none), `fieldMax` typed at most (0: as wide), `text` its content, then
        // `after`, drawn before the options. Result::choiceTexts holds the texts.
        int fieldChars = 0, fieldMax = 0;
        std::string text, after;
    };
    // Everything the box shows, filled by the caller; the box keeps its own copy (the typed text goes into it).
    struct Spec {
        std::vector<Line> lines;
        std::vector<Choice> choices;
        std::function<void(size_t row, int index)> onPick;  // each option picked in a choice row
        // Slider row (empty label: none): whole values from sliderMin to sliderMax, sliderValue at opening, then the
        // one picked, which Done receives as its text; sliderText: the value as shown after the slider (the number by
        // default); onSlide: each new value.
        std::string sliderLabel;
        int sliderMin = 1, sliderMax = 1, sliderValue = 1, sliderWidth = 240;
        std::function<std::string(int)> sliderText;
        std::function<void(int)> onSlide;
        // More slider rows (Indus, 07/12/2026 04:29, the Song's exports as the Player's), under the one above:
        // the label right-aligned, the slider, its value (`text`, the number by default). Rows of the same `line`
        // share it, each shown while the choice row `choice` has `option` picked (-1: always); Result::sliders
        // holds their values.
        struct SliderRow {
            std::string label;
            int min = 0, max = 1, value = 0, width = 240;
            std::function<std::string(int)> text;
            int line = -1;  // -1: a line of its own
            int choice = -1, option = -1;
        };
        std::vector<SliderRow> sliders;
        // Action button (-1: none): pressed (or Enter while it has the focus), it calls `action` with the text (typed,
        // or the slider's value) and stays lit when `action` returns true; the box stays open.
        int actionButton = -1;
        std::function<bool(const std::string& text)> action;
        bool actionOn = false;  // the action button lit at the opening
        // Polled about five times a second: the action button lit while it returns true (a Listen that stops at the end of
        // the tune lets the button go, Indus 27/11/2026 04:05); empty: lit only by `action`.
        std::function<bool()> actionLit;
        // Its drawing in place of its label (nullptr: the label), off and lit, and its tooltip (the Mute of the
        // Information box, Indus 16/11/2026 07:57: a speaker, barred while muted).
        const Bitmap* actionIcon = nullptr;
        const Bitmap* actionIconOn = nullptr;
        std::string actionTip;
        // A button out of the row (-1: none): alone at the bottom right of the box, on the row's line (the Mute of the
        // Information box).
        int cornerButton = -1;
        std::vector<std::string> buttons{"OK"};  // from left to right; their index is the result
        int defaultButton = 0;  // Enter
        int escapeButton = 0;   // Escape
        bool markDefault = true;  // 4 px border on the default button (the prototype's #infoOk has none)
        // max-width of the box, border and margins included (the prototype's box-sizing:border-box; 0: none). The box
        // never exceeds half of the desktop either.
        int maxWidth = 520;
        // Input field (#promptInput): free positions shown as underscores.
        bool input = false;
        std::string inputText;
        int inputChars = 30;  // width of the field in characters
        int inputMax = 0;     // maximum length of the text (0: inputChars; < 0: none, a longer text shows its end)
        // Picture above the text (0xAARRGGBB, pictureW × pictureH, row by row; nullptr: none).
        const Color* picture = nullptr;
        int pictureW = 0, pictureH = 0, pictureScale = 1;
        // Animated picture: called at each tick of the desktop with its time (milliseconds), returns true when
        // `picture` holds a new image.
        std::function<bool(double nowMs)> animate;
        // Title bar (empty: none, GEM's alerts have none): a window's bar with this title and a close box at the left,
        // which closes the box as Escape does; the box is moved by it (Indus, 20/11/2026 16:06, the
        // Information box).
        std::string title;
        // Button that has the keyboard focus on opening (-1: none, or the input field).
        int focusButton = -1;
        // Image at the left of the text.
        AlertIcon icon = AlertIcon::None;
        // Enter activates the button that has the focus (browser button, #promptWin), otherwise always defaultButton.
        bool enterOnFocus = false;
        // The popups already open (a box such as the Euclidean generator) stay open under the veil.
        bool overPopups = false;
        // Check rows: its label, on at opening, switchable; onCheck: each switch (row, new state).
        struct Check {
            std::string label;
            bool on = false;
            bool enabled = true;
        };
        std::vector<Check> checks;
        std::function<void(size_t row, bool on)> onCheck;
        // Field rows: its label, the text at opening, the width in characters, the longest text (0: chars).
        struct Field {
            std::string label;
            std::string text;
            int chars = 30;
            int max = 0;
        };
        std::vector<Field> fields;
        // Read-only rows (STYM2149, a playlist title's Information, Indus 24/12/2026 11:51): under the lines,
        // a column of labels aligned right, then each value from the left, as it is (not translated), wrapped to the
        // box's width (a word longer than a line cut); 20 px lines.
        struct Pair {
            std::string label, value;
        };
        std::vector<Pair> pairs;
        // Tabs (STYM2149, the subsongs of an import): under `lines`, a row of radio buttons, one per tab (the
        // one shown with its dot; in reverse video before), the rows wrapping to the box's width), a rule, then the lines of that tab; the box
        // keeps the size of its tallest and widest tab.
        // picks: the option of each choice row while the tab is shown, its own (empty: those of `choices`); the
        // choice rows, under the tab's lines, then follow the tab (the grid of each subsong).
        struct Tab {
            std::string label;
            std::vector<Line> lines;
            std::vector<int> picks;
        };
        std::vector<Tab> tabs;
        int tab = 0;
        // A long list (Indus, 18/11/2026 05:49, the Chip conformity box): the lines after the first `scrollFrom`
        // shown `scrollLines` at a time (0: all), with a vertical scroll bar at their right and the wheel.
        size_t scrollFrom = 0;
        int scrollLines = 0;
        // The first `scrollChoices` choice rows shown `choiceRows` at a time (0: all), with a vertical scroll bar at
        // their right and the wheel (Indus, 26/12/2026 11:15, the 16 channels of a MIDI file).
        size_t scrollChoices = 0;
        int choiceRows = 0;

        // Confirmation of a destructive action (#confirmWin, gemConfirm): Cancel, the default button, which has the
        // focus, then the action's button (kConfirmOk); Enter and Escape cancel.
        void confirmButtons(std::string ok = "OK") {
            buttons = {"Cancel", std::move(ok)};
            defaultButton = escapeButton = focusButton = 0;
            markDefault = true;
            enterOnFocus = false;
        }
        // Prompt box (#promptWin, gemPrompt): Cancel then OK (kPromptOk), neither of them marked; Enter confirms from
        // the field, Escape cancels.
        void promptButtons() {
            buttons = {"Cancel", "OK"};
            defaultButton = 1;
            escapeButton = 0;
            focusButton = -1;
            markDefault = false;
            enterOnFocus = true;
            input = true;
        }
    };
    static constexpr int kConfirmOk = 1, kPromptOk = 1;
    // Chosen button and typed text.
    using Done = std::function<void(int button, const std::string& input)>;
    // Chosen button and the option picked in each choice row.
    using Picked = std::function<void(int button, const std::vector<int>& picks)>;
    // Everything the box ends with: the button, the picks, the check rows and the fields' texts.
    struct Result {
        int button = 0;
        std::vector<int> picks;
        std::vector<bool> checks;
        std::vector<std::string> fields;
        std::vector<std::vector<int>> tabPicks;  // the picks of each tab, empty without tabs
        std::vector<int> sliders;                 // the values of Spec::sliders
        std::vector<std::string> choiceTexts;     // each choice row's text (Choice::fieldChars; empty: none)
    };
    using Filled = std::function<void(const Result&)>;

    // Opens the box on d and returns it (valid until it closes). The callback runs once the box is destroyed, so it
    // may open another one.
    static Alert& open(Desktop& d, Spec spec, Done done = {});
    static Alert& open(Desktop& d, Spec spec, Picked picked);
    static Alert& open(Desktop& d, Spec spec, Filled filled);

    // Made by open(), which lays the box out and gives it to the desktop; not meant to be shown otherwise.
    Alert(Spec spec, Done done);
    ~Alert() override;

    // Choice rows: the button of an option (tests, screenshots) and the picked options.
    Button* option(size_t row, size_t index) noexcept {
        return row < options_.size() && index < options_[row].size() ? options_[row][index].get() : nullptr;
    }
    const std::vector<int>& picks() const noexcept { return picks_; }
    // Picks option `index` of a choice row, as a click on it or on its entry in a pop-up row's menu (tests).
    void choose(size_t row, int index) { pick(row, index); }
    // The options of a choice row (tests), whether shown as buttons or in a pop-up menu.
    size_t optionCount(size_t row) const noexcept {
        return row < spec_.choices.size() ? spec_.choices[row].options.size() : 0;
    }
    std::string optionText(size_t row, size_t index) const {
        return index < optionCount(row) ? spec_.choices[row].options[index] : std::string();
    }
    // Check rows: state, a click on row i (nothing when it is disabled), a new state set by the caller (no
    // onCheck), the row's place (tests, captures).
    bool checked(size_t i) const noexcept;
    void flipCheck(size_t i);
    void setCheck(size_t i, bool on, bool enabled);
    std::optional<Rect> checkRect(size_t i) const;
    // Field rows: the field of row i (nullptr: none).
    TextField* field(size_t i) noexcept;
    // Slider row (tests): the slider, nullptr without one.
    Slider* slider() noexcept { return slider_.get(); }
    // Buttons (tests), the button that has the focus (-1: none or the field) and whether the focus ring shows.
    const Button& button(size_t i) const noexcept { return *buttons_[i]; }
    size_t buttonCount() const noexcept { return buttons_.size(); }
    // A button greyed or enabled again while the box is open (Indus, 16/11/2026 08:57: the Replay BIN's Export without
    // a timer the Songs need); a greyed button does nothing, by a click or by its key.
    void setButtonEnabled(size_t i, bool on);
    // A button's tooltip (English, translated by the desktop): why it is greyed.
    void setButtonTip(size_t i, std::string tip);
    int focusedButton() const noexcept { return focus_; }
    bool focusRing() const noexcept { return ring_ && focus_ >= 0; }
    // Tabs: the one shown, another one shown (the box laid out again), the button of tab i (tests).
    int tab() const noexcept { return tab_; }
    void showTab(int i);
    Button* tabButton(size_t i) noexcept { return i < tabButtons_.size() ? tabButtons_[i].get() : nullptr; }
    // New lines in the place of the text, the box laid out again (a progress box: Record all of the Player view).
    void setLines(std::vector<Line> lines);
    // Text of the box, one line per line of the spec (tests).
    std::string text() const {
        std::string t;
        for (size_t i = 0; i < spec_.lines.size(); ++i) t += (i ? "\n" : "") + spec_.lines[i].text;
        if (tab_ < int(spec_.tabs.size()))
            for (const Line& l : spec_.tabs[size_t(tab_)].lines) t += "\n" + l.text;
        for (const Spec::Pair& p : spec_.pairs) t += (t.empty() ? "" : "\n") + p.label + " " + p.value;
        return t;
    }

    // The scrolled lines (Spec::scrollLines): the first shown, another first line (the box laid out again), and the
    // scroll bar (nullptr when every line fits).
    int scroll() const noexcept { return scroll_; }
    void scrollTo(int first);
    ScrollBar* scrollBar() noexcept { return bar_ && bar_->visible() ? bar_.get() : nullptr; }
    // The scrolled choice rows (Spec::choiceRows): the first shown, another first row, their scroll bar
    // (nullptr when every row fits) and the field of row r (nullptr: none).
    int choiceScroll() const noexcept { return choiceScroll_; }
    void scrollChoicesTo(int first);
    ScrollBar* choiceBar() noexcept { return choiceBar_ && choiceBar_->visible() ? choiceBar_.get() : nullptr; }
    TextField* choiceField(size_t r) noexcept { return r < choiceFields_.size() ? choiceFields_[r].get() : nullptr; }

    void paint(Painter& p) override;
    void paintOver(Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    // Moved by dragging it anywhere outside its buttons and fields (Indus, 20/11/2026 01:37, « La fenêtre
    // d'information devrait être déplaçable »), as TOS's flying dialogs; kept on the desktop, under the menu bar.
    void mouseDown(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    Point moved() const noexcept { return moved_; }  // from the centred place (tests)
    TitleBar* titleBar() noexcept { return titleBar_.get(); }  // Spec::title, nullptr without
    bool mouseWheel(const WheelEvent& e) override;
    // An animated picture (Spec::animate): the desktop then repaints only the box at each frame, the windows under the
    // veil waiting until it closes.
    bool animated() const noexcept override { return static_cast<bool>(spec_.animate); }
    bool keyDown(const KeyEvent& e) override;
    void desktopResized() override;  // centred again for the new size

    static constexpr double kLineHeight = 25.6;  // 1.6 × 16 px

private:
    Point moved_{};          // the drag's offset from the centred place
    Point grab_{};           // the pointer at the last drag step
    bool grabbing_ = false;  // a drag under way
    // Sizes and places the box and its buttons for the desktop (centred horizontally, its centre at 38 % of the
    // desktop's height).
    void layout(const Desktop& d);
    // What the three open() share: laid out, shown, animated, typing into the first field when it has one.
    static Alert& show(Desktop& d, std::unique_ptr<Alert> a);
    // Closes the box, then reports `button` (and the typed text or the picks).
    void finish(int button);
    // A button pressed: the action button acts, any other closes the box.
    void press(int button);
    // The text Done receives: typed, or the slider's value.
    std::string result() const;
    // The slider's value as shown after it.
    std::string sliderText(int v) const { return spec_.sliderText ? spec_.sliderText(v) : std::to_string(v); }
    void pick(size_t row, int index);
    void showPick(size_t row);
    void moveFocus(int dir);  // Tab (+1) or Shift+Tab (-1)
    Rect pictureRect() const noexcept;  // where the picture is drawn, empty without one
    Rect iconRect() const noexcept;     // where the image is drawn, empty without one
    void nextFrame();                   // asks the animated picture for a new image, then waits for the next tick

    class CheckRow;
    void focusField(int dir);  // Tab in a box with fields: the next field (+1) or the previous one (-1)

    Spec spec_;
    std::unique_ptr<ScrollBar> bar_;  // Spec::scrollLines
    std::unique_ptr<ScrollBar> choiceBar_;  // Spec::choiceRows
    int choiceScroll_ = 0, choiceScrollMax_ = 0;
    int choiceFocus_ = -1;  // the choice row whose field last had the focus, given back once in sight (T1)
    std::vector<std::unique_ptr<TextField>> choiceFields_;  // Choice::fieldChars, nullptr for a row without
    std::vector<double> choiceSlot_;  // each choice row's place among the rows shown (-1: scrolled out)
    // The choice rows shown, scrolled ones hidden, and the place of row r.
    bool choiceShown(size_t r) const noexcept { return r < choiceSlot_.size() && choiceSlot_[r] >= 0; }
    std::unique_ptr<TitleBar> titleBar_;  // Spec::title
    int scroll_ = 0, scrollMax_ = 0;
    Done done_;
    Picked picked_;
    Filled filled_;
    std::vector<std::unique_ptr<CheckRow>> checkRows_;
    std::vector<std::unique_ptr<TextField>> fields_;
    double checksTop_ = 0, checksX_ = 0, fieldsTop_ = 0, fieldsX_ = 0, fieldLabelW_ = 0;
    double pairsTop_ = 0, pairsX_ = 0, pairLabelW_ = 0;
    std::vector<std::vector<std::string>> pairLines_;      // each value's lines, wrapped
    std::vector<std::vector<std::unique_ptr<Button>>> options_;  // option buttons of each choice row
    std::vector<int> picks_;
    std::vector<std::vector<int>> tabPicks_;  // the picks of each tab, those of the tab shown in picks_
    std::unique_ptr<Slider> slider_;
    double sliderTop_ = 0, sliderX_ = 0, sliderLabelW_ = 0;
    // Spec::sliders: their widgets, the line of each, the lines' count, the block's top and left, the labels' width.
    std::vector<std::unique_ptr<Slider>> rows_;
    std::vector<int> rowLine_;
    int rowLines_ = 0;
    double rowsTop_ = 0, rowsX_ = 0, rowsLabelW_ = 0, rowsSliderW_ = 0;
    void syncSliders();  // each row shown while its choice row has its option picked
    double iconW_ = 0;      // the image and its gap, before the content (0: none)
    // Choice rows: top of the first row, width of the labels' column and its left edge, height of a row (an option
    // button's).
    double choicesTop_ = 0, labelWidth_ = 0, choicesX_ = 0;
    int optionH_ = 0;
    // Tabs: their buttons, the one shown, the lines of `lines` among wrapped_, the top of the tab rows (from
    // textTop_) and their height with the rule.
    std::vector<std::unique_ptr<Button>> tabButtons_;
    int tab_ = 0;
    size_t headLines_ = 0;
    double tabsTop_ = 0, tabsH_ = 0;
    std::vector<Line> wrapped_;     // spec_.lines after wrapping, one entry per line drawn
    std::vector<double> lineTops_;  // top of each line of wrapped_ from textTop_, then the bottom of the last one
    int padY_ = 24;                 // margin above and below the blocks: 16 px in a box too tall
    std::vector<std::unique_ptr<Button>> buttons_;
    double pictureTop_ = 0, textTop_ = 0, inputTop_ = 0;  // top of each block, from the top of the desktop
    int focus_ = -1;
    bool ring_ = false;  // focus ring shown: set by the first Tab
    Desktop::TimerId frame_ = 0;  // next frame of the animated picture
    Desktop::TimerId lit_ = 0;    // poll of Spec::actionLit
    void syncAction();            // the action button lit as Spec::actionLit says
};

}  // namespace stym::gemui
