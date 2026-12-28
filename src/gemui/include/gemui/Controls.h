// STYM2149 — gemui: GEM controls (text, button, slider, editable value, frame, window)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Each control reproduces a CSS rule of the prototype (STYM2149_SPEC.md §6.4), quoted at the top of its class. The
// sizes are those of the prototype at 100 %; the layout (position of each control) is up to the caller, the natural
// sizes are given by naturalWidth() / naturalHeight().
// The callbacks (onClick, onChange...) run on the UI thread, during an event or a timer of the desktop, or from
// click() / input() that stand for the user's action; the setters never call them.
#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "gemui/Color.h"
#include "gemui/Font.h"
#include "gemui/Widget.h"

namespace stym::gemui {

// Opacities of the prototype.
inline constexpr double kOpacityButtonOff = 0.35;  // .btn:disabled
inline constexpr double kOpacityTabOff = 0.3;      // .chtabs .btn.dis, .btn.dis
inline constexpr double kOpacitySliderOff = 0.3;   // input[type=range]:disabled, .val.dis
inline constexpr double kOpacityLabelOff = 0.35;   // label.dis, .hint.dis
inline constexpr double kOpacityInert = 0.4;       // .inert (content not applicable)

// Text on one line (label, .hint, .readout). The box is the line: the text starts from its top-left corner (left
// alignment), from its centre or from its right edge.
class Label : public Widget {
public:
    enum class Align : uint8_t { Left, Center, Right };

    Label() = default;
    explicit Label(std::string text, int px = 16) : text_(std::move(text)), px_(px) {}

    // Setters repaint; the text is English, translated when measured and drawn (Language.h) unless setRaw.
    void setText(std::string t);
    const std::string& text() const noexcept { return text_; }
    void setPx(int px);
    int px() const noexcept { return px_; }
    // Font of a small text (Font.h): 6×6 where the 8×8 does not fit in the prototype's space.
    void setFace(Face f);
    void setColor(Color c);
    void setAlign(Align a);
    // label.dis: grey #8A8A8A at 35 % opacity.
    void setDim(bool dim);
    bool dim() const noexcept { return dim_; }
    // Opacity of the whole label (multiplied by 0.35 when dim).
    void setOpacity(double a);
    // The text is a name the user gave (a sample, a file): measured and drawn as it is, never translated.
    void setRaw(bool raw);

    // Width of the text, in layout pixels; height: the font size.
    double naturalWidth() const noexcept;
    int naturalHeight() const noexcept { return px_; }

    void paint(Painter& p) override;
    double opacity() const noexcept override;

private:
    std::string text_;
    int px_ = 16;
    Face face_ = Face::kSystem;
    Color color_ = colors::kBlack;
    Align align_ = Align::Left;
    bool dim_ = false;
    bool raw_ = false;
    double opacity_ = 1;
};

// .btn: white background, 2 px border, 14 px text, 3 px / 10 px padding; .on and :active in reverse video;
// .dflt (default button): 4 px border, 1 px / 8 px padding; track tab (.chtabs .btn): 2 px / 7 px padding,
// .sel: 4 px green bottom rule. An icon can follow the text (#shapeSel: 8 px gap). In the GEM look, the
// prototype's sizes with the borders of GEM, drawn inside the box: 1 px, 2 px for a button that closes its box (EXIT),
// 3 px for the default one; a pop-up button has the 2 px shadow of GEM; a disabled button keeps its border, its
// text dotted.
class Button : public Widget {
public:
    enum class Style : uint8_t { Normal, Default, Tab };

    Button() = default;
    explicit Button(std::string text, Style s = Style::Normal) : text_(std::move(text)), style_(s) {}

    void setText(std::string t);
    const std::string& text() const noexcept { return text_; }
    // Normal, Default (the dialog's default button, thicker border) or Tab (a track tab, green rule while selected).
    void setStyle(Style s);
    Style style() const noexcept { return style_; }
    void setPx(int px);
    int px() const noexcept { return px_; }
    // Font of a small text (Font.h): 6×6 in the prototype's narrow spaces.
    void setFace(Face f);
    // Reverse video (.on): a toggle that is on, the current choice of a group.
    void setOn(bool on);
    bool on() const noexcept { return on_; }
    void setSelected(bool sel);  // tab: green rule
    bool selected() const noexcept { return sel_; }
    // Icon after the text (not owned: a static bitmap; nullptr: none), drawn in the text's ink.
    void setIcon(const Bitmap* icon);
    const Bitmap* icon() const noexcept { return icon_; }
    // The icon's colour in the Color look (0: the text's), as the red dot of a record button.
    void setIconColor(Color c) {
        if (c == iconColor_) return;
        iconColor_ = c;
        repaint();
    }
    // Opacity when the button is disabled: 0.35 and the browser's grey text (<button disabled>) by default; another
    // opacity (the prototype's .dis class, 0.3 for the tabs) keeps the text black.
    void setDisabledOpacity(double a) {
        offOpacity_ = a;
        classOff_ = true;
    }
    // Button that closes its box (GEM's EXIT: the buttons of an alert, OK of a dialog): 2 px border in the GEM look,
    // like every button (the default one: 3 px).
    void setExit(bool e);
    // Button that opens a pop-up of choices: 2 px border and a 2 px shadow below and to the right in the GEM
    // look.
    void setPopup(bool p);
    bool popup() const noexcept { return popup_; }
    // A switch drawn as GEM's check box: the square crossed while on, at the left of the box, centred
    // vertically; no text, no frame.
    void setCheckLook(bool c);
    bool checkLook() const noexcept { return check_; }
    // A choice drawn as TOS 4's radio button (Indus, 02/12/2026): a round button at the left of the box,
    // centred vertically, a black dot while on, then the text; no frame.
    void setRadioLook(bool r);
    bool radioLook() const noexcept { return radio_; }
    // Green dotted border (.btn.pend): setting pending.
    void setPending(bool p);
    bool pending() const noexcept { return pending_; }
    // Crossed by an X from corner to corner of its inner box: a sample past the memory of the Atari, silent.
    void setCrossed(bool c);
    bool crossed() const noexcept { return crossed_; }
    // A 4x4 square in the top right corner of the inner box, in the ink of the text (white in reverse video): a sample
    // slot that holds a sample (Indus, 08/11/2026 03:51).
    void setMarked(bool m);
    bool marked() const noexcept { return marked_; }
    // Greyed like a disabled button while it keeps its tooltip and its right click: an empty sample slot, which the
    // left click does not choose but whose number a menu can still change.
    void setGreyed(bool g);
    bool greyed() const noexcept { return greyed_; }
    // Drawn greyed like a disabled button, its clicks kept: a menu whose choice acts on nothing now but which still
    // opens to pick another (Indus, 05/11/2026 20:38).
    void setLookOff(bool off);
    bool lookOff() const noexcept { return lookOff_; }
    // Padding and minimum width (border included) of a prototype class: .tools .btn (5 px / 8 px, 30 px),
    // .tbar .btn (2 px / 6 px, 26 px), .tbar.big .btn (7 px / 14 px, 46 px), bank buttons (6 px / 11 px).
    void setPadding(int padY, int padX);
    // Pixels taken off the left and right padding (0 by default, down to 2 px of padding): a row of names too long for
    // its room in the 8×16 font at 16 px.
    void setPadCut(int cut);
    void setMinWidth(double w);
    // A colour face in the Color look (a track's colour): the face filled with it instead of the grey, and a
    // 3 px band of it at the bottom while selected; none in Mono.
    void setTint(bool on, Color c = {});
    // The text is a name the user gave (a patch, a track): measured and drawn as it is, never translated.
    void setRaw(bool raw);
    bool raw() const noexcept { return raw_; }
    // A text wider than the box is cut and ends with "..." (Indus, 14/12/2026 02:33): a port's or a
    // controller's long name in Settings; the menu keeps it whole.
    void setElide(bool on);
    // Part of the text, bytes [from, to), drawn grey as a disabled button's text; from == to: none. Not
    // drawn when the text is cut (setElide).
    void setDimPart(size_t from, size_t to);
    std::pair<size_t, size_t> dimPart() const noexcept { return {dimFrom_, dimTo_}; }
    bool elide() const noexcept { return elide_; }
    // Cut, a raw text (a name as the system gives it) heads its tooltip whole.
    std::string tipAt(Point p) const override;

    // Content, padding and borders (at least the minimum width); the height counts the 4 px green rule of a selected
    // tab instead of its bottom border.
    double naturalWidth() const noexcept;
    int naturalHeight() const noexcept;
    // naturalWidth() the button would have with `text` instead of its own (a layout that keeps the width of the
    // longest of several texts the button shows in turn).
    double widthFor(std::string_view text) const noexcept;

    // Press and release over the button (the release outside it cancels the click).
    std::function<void()> onClick;
    std::function<void(Point)> onContext;  // right click
    // A double click, after the onClick of each of its two clicks (enabled button only).
    std::function<void()> onDoubleClick;
    // The modifiers of the last double click, for onDoubleClick (Ctrl+double click on a Tracker track).
    const Modifiers& doubleClickMods() const noexcept { return dblMods_; }
    // Click without the mouse (the prototype's el.click(), MIDI learn): onClick if the button is enabled.
    void click();
    // Dragged (the places of a Chain swapped, Indus, 20/11/2026): with onDragDrop set, a press moved 4 px or
    // more is a drag and no longer a click: onDragMove at each move, then onDragDrop at the release, and onDragEnd
    // after it or when the drag is cancelled.
    std::function<void(Point)> onDragMove;
    std::function<void(Point)> onDragDrop;
    std::function<void()> onDragEnd;
    bool dragging() const noexcept { return dragging_; }

    void paint(Painter& p) override;
    // The GEM look dots the text alone (paint): the border stays.
    double opacity() const noexcept override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    void mouseCancel() override;
    void mouseDoubleClick(const MouseEvent& e) override;
    Pointer pointer() const noexcept override { return greyed_ ? Pointer::Arrow : Pointer::Hand; }

private:
    static constexpr int kGemShadow = 2;  // GEM shadow of a pop-up button
    Point downAt_;           // where the press began (a drag past 4 px, onDragDrop)
    bool dragging_ = false;
    Modifiers dblMods_;
    int border() const noexcept;       // the prototype's, which sets the size
    int drawnBorder() const noexcept;  // the one drawn: GEM's in the GEM look
    int lineHeight() const noexcept;
    // How much taller the line box is than the plain GEM font's (a character outside the font, Font::lineBox).
    Font::LineBox fallbackGrowth() const noexcept;
    int padX() const noexcept;
    int padY() const noexcept;
    double contentWidth(std::string_view text) const noexcept;

    std::string text_;
    Style style_ = Style::Normal;
    int px_ = 14;
    Face face_ = Face::kSystem;
    bool on_ = false, sel_ = false, pressed_ = false, pending_ = false, crossed_ = false, greyed_ = false;
    bool lookOff_ = false, marked_ = false;
    bool exit_ = false, popup_ = false, check_ = false, radio_ = false;
    int padCut_ = 0;  // setPadCut
    static constexpr int kRadio = 14, kRadioGap = 6;  // the round button's diameter, the gap to the text
    const Bitmap* icon_ = nullptr;
    Color iconColor_ = 0;
    double offOpacity_ = kOpacityButtonOff;
    bool tinted_ = false;
    Color tint_{};
    bool classOff_ = false;  // setDisabledOpacity called: the disabled text stays black
    bool raw_ = false;
    bool elide_ = false;
    size_t dimFrom_ = 0, dimTo_ = 0;
    int padY_ = -1, padX_ = -1;  // < 0: those of the style
    double minWidth_ = 0;
};

// GEM check box (Indus, 12/11/2026 19:30): a 16 px white square framed in 1 px, crossed corner to corner when
// checked, then its text 8 px to the right, as the check rows of the alerts (Alert::Spec::checks). A click on
// the square or on the text toggles it; disabled, square and text are drawn in the grey of a greyed-out label.
class CheckBox : public Widget {
public:
    // The square alone (CheckBox, the check rows of an alert, the device lists): white, framed in 1 px,
    // crossed corner to corner when on.
    static void paintSquare(Painter& p, const Rect& sq, bool on, Color ink);

    CheckBox() = default;
    explicit CheckBox(std::string text) : text_(std::move(text)) {}

    void setText(std::string t);
    const std::string& text() const noexcept { return text_; }
    void setChecked(bool c);
    bool checked() const noexcept { return checked_; }

    double naturalWidth() const noexcept;
    int naturalHeight() const noexcept { return kBox; }

    // A click toggles it, then calls onChange with the new state.
    std::function<void(bool)> onChange;
    // Click without the mouse (tests): toggles it if enabled.
    void click();

    void paint(Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const MouseEvent& e) override;

    static constexpr int kBox = 16, kGap = 8;

private:
    std::string text_;
    bool checked_ = false;
};

// Arrow cell of the scroll bars (::-webkit-scrollbar-button): white, 2 px rules on the sides `rules` names,
// the prototype's 8 × 10 glyph centred inside them, pointing the way `arrow` names. ScrollPane, ScrollBar,
// horizontal Slider.
enum class Arrow : uint8_t { Up, Down, Left, Right };
// Which sides of an arrow cell get a 2 px black rule (a side shared with a neighbour's rule is left out).
struct ArrowRules {
    bool top = true, left = true, bottom = true, right = true;
};
void paintArrowCell(Painter& p, const Rect& cell, Arrow arrow, ArrowRules rules = {});

// input[type=range]: 16 px track, 4×4 checkerboard (1 px dots at (1,1) and (3,3)) under a 2 px inner rule; 16 px
// square white thumb with a 2 px border. A press on the track brings the thumb's centre there, a press on the thumb
// grabs it where it is. Vertical: the prototype's track rotated by -90° (.trwrap), minimum at the bottom,
// checkerboard rotated with it.
// Horizontal: an arrow cell at each end, drawn like the scroll bars' (16 px, sharing its inner rule with the
// track): a press moves the value by one step, again after 250 ms and every 50 ms while held, in one gesture.
class Slider : public Widget {
public:
    static constexpr int kThumb = 16;
    static constexpr int kArrow = 16, kArrowInset = 14;  // arrow cell; track from its inner rule
    static constexpr double kRepeatDelayMs = 250, kRepeatMs = 50;

    ~Slider() override;

    void setVertical(bool v);
    bool vertical() const noexcept { return vertical_; }
    void setRange(double min, double max, double step);
    double min() const noexcept { return min_; }
    double step() const noexcept { return step_; }
    double max() const noexcept { return max_; }
    void setValue(double v);  // no callback; clamped and snapped like input()
    double value() const noexcept { return value_; }
    // Value from elsewhere (the prototype's el.value then input event, MIDI learn): clamped and snapped to the step,
    // set, then onChange, without a gesture.
    void input(double v);

    // Thumb as long as the track divided by the number of values (min to max by step), as a GEM slider shows one item
    // of a list (the subsong of an SNDH import, Indus, 04/11/2026 07:56); never shorter than kThumb. Off by
    // default: the 16 px square.
    void setProportional(bool on);
    // Arrows at the ends of a horizontal slider: on by default; off for the Mixer's pans.
    void setArrows(bool on);
    bool arrows() const noexcept { return arrows_ && !vertical_; }
    // Arrow cell (tests, layout): left (false) or right (true); empty without arrows.
    Rect arrowRect(bool right) const noexcept;

    // onChange: each new value during a drag or an arrow press. The gesture brackets a whole press, from the press to
    // the release, arrow repeats included (one undo step in the editor).
    std::function<void(double)> onChange;
    std::function<void()> onGestureStart, onGestureEnd;
    std::function<void(Point)> onContext;  // right click
    // The value an arrow goes to from `value` (dir -1 or +1), in place of one step (the tempo sliders, whose step of
    // 0.01 BPM an arrow could not show); clamped and snapped as any value.
    std::function<double(double value, int dir)> arrowTo;

    void paint(Painter& p) override;
    double opacity() const noexcept override { return enabled() ? 1.0 : kOpacitySliderOff; }
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    void mouseCancel() override;
    // The wheel over the slider (Indus, 18/12/2026 03:13): a notch up raises the value by one step (that of the
    // arrows, arrowTo included), Shift by ten, Ctrl by the slider's own step (the finest); the notches of one turn are
    // one gesture, ended kWheelGestureMs after the last. Off with setWheel(false).
    bool mouseWheel(const WheelEvent& e) override;
    void setWheel(bool on) { wheel_ = on; }
    static constexpr double kWheelGestureMs = 400;
    Pointer pointer() const noexcept override { return Pointer::Hand; }

    // Thumb (tests, layout); a ScrollBar's is its own.
    virtual Rect thumbRect() const noexcept;

protected:
    // v clamped to [min, max] and rounded to min + a whole number of steps, never above max (input[type=range]).
    double clampStep(double v) const noexcept;

private:
    int thumbPos() const noexcept;      // left edge (top when vertical) of the thumb
    int thumbLength() const noexcept;   // along the track: kThumb, or the share of one value (setProportional)
    void setFromPos(int pos);           // pointer x (y when vertical)
    double trackStart() const noexcept; // x (y when vertical) and length of the thumb's run
    double trackLength() const noexcept;
    void arrowStep();                   // one step towards the pressed arrow, while the pointer is on it
    void armRepeat(double ms);

    double min_ = 0, max_ = 100, step_ = 1, value_ = 0;
    bool vertical_ = false;
    bool arrows_ = true;
    bool proportional_ = false;
    bool dragging_ = false;
    int grab_ = kThumb / 2;  // offset of the pointer in the thumb during a drag (its centre after a press on the track)
    int arrowDir_ = 0;  // pressed arrow: -1 left, +1 right
    Point pointer_;  // last pointer position during an arrow press (no step while it is off the arrow)
    uint32_t repeat_ = 0;  // Desktop::TimerId
    bool wheel_ = true;
    bool wheeling_ = false;     // a wheel gesture open (onGestureStart sent)
    uint32_t wheelEnd_ = 0;     // Desktop::TimerId that closes it
    std::shared_ptr<char> alive_;  // expires with the slider: its timer then does nothing
};

// First number of a typed value (sign, digits, a point or a comma before the decimals), as a ValueField starts its
// input; nothing when the text holds none.
std::optional<double> typedNumber(std::string_view text);

// strtod and printf follow the C locale of the process, which a host may have set to one with a decimal comma: strtod
// then stops at a '.', and a value shown with a ',' no longer reads back. These two take '.' or ',' as the decimal
// point and write '.', whatever the locale.
// Number at the start of `text` (strtod syntax); `used`: characters read, 0 when there is no number.
double readDecimal(std::string_view text, size_t* used = nullptr);
// One double formatted by `format` (printf syntax).
std::string formatDecimal(const char* format, double v);

// .val.editable: right-aligned value, free positions marked with underscores (one per character, 7 px of line and
// 1 px of gap, 2 px high, 1 px above the bottom); hover in reverse video; a click opens the input: the mask ("999.9",
// "9.99") shows its free positions as "_" and places the digits on either side of the point (the prototype's
// maskEdit); without a mask, the whole value is typed again. Enter confirms, Escape cancels, a click elsewhere
// confirms.
class ValueField : public Widget {
public:
    ValueField() = default;

    void setText(std::string t);
    const std::string& text() const noexcept { return text_; }
    void setPx(int px);
    // Minimum width in characters (min-width in ch) and left padding in characters (#susv).
    void setMinChars(int n);
    void setPadChars(int n);
    // Input mask: '9' marks a digit position, '.' the decimal point; the other characters are shown as they are, a
    // unit after the last digit ("999.99 Hz") staying in place while the value is typed.
    // A different mask while the value is being typed cancels the input (laid out for the old mask's positions).
    void setMask(std::string mask);
    // Without a mask: the input starts from the whole text (a note name such as C#4), not from its first number.
    void setWholeText(bool w) { wholeText_ = w; }
    // Without a mask: unit that ends the text (" Hz", " ct") and is not typed; like a mask's, the pointer leaves it in
    // normal video (Indus, 26/10/2026 15:25; every unit of the interface, 26/10/2026 20:41-20:44).
    void setUnit(std::string u);
    const std::string& unit() const noexcept { return unit_; }
    // Font of a small value (Font.h): the Mixer's, in the 6×6 font.
    void setFace(Face f);
    // Value centred in the field, without the dashes (the Mixer's, under their slider): reverse video over
    // the field on hover, the input centred too.
    void setCentered(bool c);
    void setEditable(bool e);
    // .val.dis: 30 % opacity, no input.
    void setDim(bool d);
    bool dim() const noexcept { return dim_; }
    bool editing() const noexcept { return editing_; }
    // What the field shows: while it is typed into, the input (with a mask, the mask with the digits typed and "_"
    // at the free positions); otherwise its text.
    std::string shownText() const;

    double naturalWidth() const noexcept;

    // Typed text (read through the mask); false = rejected, the old value comes back.
    std::function<bool(const std::string&)> onCommit;

    void paint(Painter& p) override;
    double opacity() const noexcept override { return dim_ ? kOpacitySliderOff : 1.0; }
    bool acceptsMouse() const noexcept override { return editable_ && !dim_; }
    void mouseEnter() override;
    void mouseExit() override;
    void mouseDown(const MouseEvent& e) override;
    bool keyDown(const KeyEvent& e) override;
    void focusLost() override;
    void focusDropped() override;
    Pointer pointer() const noexcept override { return Pointer::Hand; }
    std::string tipAt(Point) const override;

    // Opens the input (as a click does) and takes the keyboard focus; endEdit closes it, and with apply passes the
    // typed text, trimmed, to onCommit.
    void beginEdit();
    void endEdit(bool apply);

private:
    double charWidth() const noexcept;
    // Mask with the typed digits in place and "_" at the free positions.
    std::string maskDisplay() const;
    // Typed value read through the mask: integer digits ("0" when none), then the decimals if any were typed.
    std::string maskRead() const;
    // Character position of the text cursor, from the input's left edge.
    int caretChar() const;

    std::string text_;
    int px_ = 16;
    int minChars_ = 0, padChars_ = 0;
    std::string mask_, unit_;
    bool wholeText_ = false;
    Face face_ = Face::kSystem;
    bool centered_ = false;
    bool editable_ = true, dim_ = false, hover_ = false;

    // Input in progress.
    bool editing_ = false;
    std::string ent_, dec_;  // mask: digits on either side of the point
    bool afterDot_ = false;
    std::string free_;       // no mask: retyped text
    bool selected_ = false;  // no mask: the old value is selected
    int cols_ = 0;           // width of the input in characters (the mask's length, or the field's width)
};

// The prototype's <input type="text"> of the boxes (Pan, Gate, Track length): inherited font, right-aligned text, no
// border; background of the input[type=text] rule: underscores one character wide (minus 1 px) repeated from the
// left, 1 px from the bottom, the first ones covered over the length of the text (--typed). The field takes the
// focus on click; it then shows a fixed text cursor after the last character. Typing at the end of the text only:
// printable characters and backspace.
class TextField : public Widget {
public:
    void setText(std::string t);  // no callback
    const std::string& text() const noexcept { return text_; }
    void setPx(int px);
    int px() const noexcept { return px_; }
    // Text from the left edge, over the first underscores, as a GEM name field draws it (instrument name);
    // right-aligned by default, as the prototype's inputs.
    void setLeftAligned(bool on);
    // Tab left to the box that holds the field (the fields of an alert); kept by the field otherwise.
    void setPassesTab(bool on) noexcept { passTab_ = on; }
    // The longest text, in characters (0: no limit).
    void setMaxChars(int n) noexcept { max_ = n; }
    // The field focused by its box (opened, Tab). A text already there is selected (Indus, 25/11/2026 22:12):
    // the first character typed replaces it, Backspace clears it. A click focuses the field with the cursor after its
    // text, as before (a name edited in its window), and drops the selection of a focused one.
    void takeFocus();
    bool selected() const noexcept { return selected_; }
    // Height of the line (the font's line-height: normal).
    double naturalHeight() const noexcept;

    std::function<void()> onChange;  // oninput
    std::function<void()> onEnter;   // Enter

    void paint(Painter& p) override;
    // Disabled by its own flag: dim as a label.dis (the Player's export).
    double opacity() const noexcept override { return enabledFlag() ? 1.0 : kOpacityLabelOff; }
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const MouseEvent& e) override;
    bool keyDown(const KeyEvent& e) override;
    void focusLost() override;
    void focusDropped() override { focusLost(); }  // the text cursor goes with the focus
    Pointer pointer() const noexcept override { return Pointer::Arrow; }

private:
    std::string text_;
    int px_ = 16;
    bool focused_ = false;
    bool selected_ = false;  // the whole text, replaced by what is typed
    bool left_ = false;
    bool passTab_ = false;
    int max_ = 0;
};

// fieldset + legend: 2 px border, legend 12 px from the edge (border and padding of the frame; 10 px for
// #adsrCurveFs), padding 0 6 px, 1 px letter spacing, followed by a 12 px note (.hint, #222). The top rule runs
// through the middle of the legend (7 px below the top of the box).
class GroupBox : public Widget {
public:
    static constexpr int kLegendHeight = 16;  // the legend's line (16 px text)

    explicit GroupBox(std::string legend = {}, std::string hint = {}) : legend_(std::move(legend)), hint_(std::move(hint)) {}

    void setLegend(std::string l);
    void setHint(std::string h);
    // The note's font: 6x6 (Face::kSmall, by default) or 8x8 (Face::kSystem: the Player's playlist length).
    void setHintFace(Face f);
    const std::string& legend() const noexcept { return legend_; }
    const std::string& hint() const noexcept { return hint_; }
    void setOpacity(double a);
    // Gap between the frame's edge and the legend's box (border + left padding of the fieldset).
    void setLegendInset(int px);
    // Width of the legend's box: legend and note with their 1 px letter spacing, and 6 px of padding on each side.
    double legendWidth() const noexcept;
    // Positions of the legend and of the note (tooltips, layout).
    Box legendBox() const noexcept;

    void paint(Painter& p) override;
    double opacity() const noexcept override { return opacity_; }

private:
    std::string legend_, hint_;
    Face hintFace_ = Face::kSmall;
    double opacity_ = 1;
    int inset_ = 12;
};

// .gemwin / .gwin / .alert: 2 px black border, 2 px white rule then 2 px black rule inside, white background. GEM look:
// the OUTLINED box of GEM's dialogs, a 1 px outline, 2 px of white, a 2 px border.
// A window stops the mouse: what it covers receives neither mouse nor tooltip.
class WindowFrame : public Widget {
public:
    static constexpr int kInset = 6;  // border + rules: the content starts 6 px from the edge
    void paint(Painter& p) override;
    bool blocksMouse() const noexcept override { return true; }
    // Filled white: opaque over its whole box.
    bool covers(const Rect& r) const noexcept override { return opacity() >= 1 && bounds().intersect(r) == r; }
};

// .titlebar: 26 px (2 px bottom rule included); 24 px close box on the left and full-screen box on the right (GEM
// glyphs E005 and E007 of the 8×8 font, square, at twice their size), hatched central area (2×2
// squares on a 4×4 grid), title centred on a white background (12 px padding). Pointers of the prototype: hand on the
// close box, move on a movable bar.
class TitleBar : public Widget {
public:
    static constexpr int kHeight = 26;
    static constexpr int kBox = 24;

    void setTitle(std::string t);
    const std::string& title() const noexcept { return title_; }
    // Which boxes the bar shows: close box at the left, full box at the right.
    void setBoxes(bool close, bool full);

    // Release over the close box or the full box (pressed and released on the same box).
    std::function<void()> onClose, onFull;
    // Movable bar: a press outside the boxes grabs the window (onGrab), then each move gives the pointer's position
    // (onDrag), and the release or a cancel ends the move (onDrop).
    void setMovable(bool m) noexcept { movable_ = m; }
    std::function<void(Point)> onGrab, onDrag;
    std::function<void()> onDrop;
    // A double click outside the boxes (the Piano Roll's clip name); none: nothing.
    std::function<void()> onDoubleClick;

    void paint(Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const MouseEvent& e) override;
    void mouseDoubleClick(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    void mouseCancel() override {  // a move in progress stops where it is
        const bool moving = pressed_ == 3;
        pressed_ = 0;
        if (moving && onDrop) onDrop();
    }
    Pointer pointerAt(Point p) const noexcept override;
    std::string tipAt(Point p) const override;
    // Tooltips of the two boxes; elsewhere on the bar, the bar's own tip().
    void setCloseTip(std::string t) { closeTip_ = std::move(t); }
    void setFullTip(std::string t) { fullTip_ = std::move(t); }

private:
    Rect closeRect() const noexcept;
    Rect fullRect() const noexcept;

    std::string title_;
    bool close_ = true, full_ = true, movable_ = false;
    int pressed_ = 0;  // 1: close, 2: full screen, 3: move (the boxes act on a release over the box pressed)
    std::string closeTip_, fullTip_;
};

// GEM's size box: a square in the bottom-right corner of a resizable window, in its frame and margin; a press
// grabs it (onGrab), each move gives the pointer's position (onDrag).
//
// With scroll bars on the window's edges (Indus, 14/11/2026 10:06), the size box is GEM's: the cell where the
// bars cross, as big as their arrow cells, ruled like them, with the AES's size character (U+E006 of the system font).
class SizeBox : public Widget {
public:
    // As big as the title bar's close and full boxes (Indus, 20/11/2026 03:40).
    static constexpr int kSize = TitleBar::kBox;
    void setCell(bool on) noexcept { cell_ = on; }
    bool cell() const noexcept { return cell_; }
    void paint(Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    void mouseCancel() override {
        pressed_ = false;
        repaint();
    }
    Pointer pointerAt(Point) const noexcept override { return Pointer::ResizeDiag; }
    std::function<void(Point)> onGrab, onDrag;
    std::function<void()> onRelease;

private:
    bool pressed_ = false;
    bool cell_ = false;
};

// The prototype's .gwin: floating window, WindowFrame's frame and a title bar with a close box only, moved by its bar
// (left and top edges never negative, mkWinDrag; the top edge never above Desktop::workTop either). It never
// overflows the right and bottom edges of the desktop either: moved, placed or opened, it stays inside.
// Hidden when created; open() shows it in front of the other windows, where it was left.
class FloatWindow : public WindowFrame {
public:
    FloatWindow();

    TitleBar& titleBar() noexcept { return bar_; }
    void setTitle(std::string t) { bar_.setTitle(std::move(t)); }
    // Position and size, frame included; the title bar follows. Moved, with its content, to stay on the desktop.
    void place(const Box& b);
    // Moves the window, with its content, so that it is on the desktop: right and bottom edges inside it; the
    // left edge never negative and the top never above the work area win for a window larger than the desktop.
    void keepOnDesktop();
    void fitOnDesktop();  // shrunk to a smaller desktop, then kept on it
    // Top-left corner of the content: inside the frame, below the title bar.
    Point contentOrigin() const noexcept {
        return {bounds().x + kInset, bounds().y + kInset + TitleBar::kHeight};
    }

    // Shows the window in front of its siblings (kept on the desktop); close() hides it then calls onClose.
    void open();
    void close();  // hides the window then calls onClose
    // Closed by the user (its close box, Escape): close(), unless the window asks first (Settings).
    virtual void requestClose() { close(); }
    bool isOpen() const noexcept { return visible(); }
    std::function<void()> onClose;
    // Escape closes the frontmost open window that accepts it (the prototype's CLOSERS: neither the curve nor the
    // computer keyboard).
    bool closesOnEscape = true;

    // Frontmost open window among the children of `parent` (only those that Escape closes if `escapeOnly`), nullptr
    // if none.
    static FloatWindow* topmost(const Widget& parent, bool escapeOnly = false) noexcept;

    // Resizable window (Indus, 14/11/2026 00:30): GEM's size box in the bottom-right corner, and the full box
    // of the title bar, which gives the window the whole work area of the desktop and, clicked again, its size and
    // place before. Neither makes the window smaller than its minimum (minWidth, minHeight: its size earlier,
    // which the window gives) nor takes it past the desktop's right and bottom edges. The window lays itself out at
    // the size asked (onResize), then calls placeSizeBox.
    void setResizable(bool on);
    bool resizable() const noexcept { return resizable_; }
    std::function<void(int w, int h)> onResize;
    // The size box in the corner, in front of the content (after each layout).
    void placeSizeBox();
    // Full box: the work area of the desktop, or back to the box before.
    void toggleFull();
    bool full() const noexcept { return full_; }
    virtual int minWidth() const { return bounds().w; }
    virtual int minHeight() const { return bounds().h; }
    // Never wider than this, by the size box or the full box (the Mixer: all its strips shown).
    virtual int maxWidth() const { return 1 << 30; }
    SizeBox& sizeBox() noexcept { return sizer_; }
    // GEM's scroll bars on the window's edges (Indus, 14/11/2026 10:06): `thickness` > 0 keeps a column of that
    // width on the right, from under the title bar, and a row of that height at the bottom, for the window's vertical
    // and horizontal bars; the size box is the cell where they cross. The window lays its content out beside them.
    void setEdgeBars(int thickness);
    Rect edgeVBar() const noexcept;  // the right column, above the size box
    Rect edgeHBar() const noexcept;  // the bottom row, left of the size box

private:
    Point onDesktop(int x, int y) const noexcept;  // top-left corner (x, y) brought inside the desktop
    void resizeTo(int w, int h);                   // within the minimum and the desktop, then onResize

    TitleBar bar_;
    SizeBox sizer_;
    Point grab_;  // pointer offset in the window when its bar was grabbed
    Point from_, want_;  // the window's place when its bar was grabbed, and where the pointer puts it
    Point sizeGrab_;  // the window's size minus the pointer's position when the size box was grabbed
    bool resizable_ = false, full_ = false;
    int edge_ = 0;  // setEdgeBars
    Box before_;  // box before the full box
};

// GEM desktop icon (ICONBLK of the AES): a 32 × 32 picture, its mask in white then its data in black, a character
// in it (the drive letter), above its name in the 6×6 font on a white box 72 × 8 px. The whole icon is drawn twice as
// big, each pixel a 2 × 2 square: the picture and its letter (Indus, 01/11/2026 22:08), the name and its box
// (02/11/2026 04:31).
// Decorative (ninth DAW test, item 102): a click or a double click does nothing unless the owner says (onClick,
// onDoubleClick); a press held and moved drags its dotted outline, which the root paints above the windows
// (paintDrag), and the release puts the icon there, inside limits().
class DeskIcon : public Widget {
public:
    static constexpr int kZoom = 2, kPicture = 32 * kZoom, kW = 72 * kZoom, kNameH = 8 * kZoom, kH = kPicture + kNameH;
    // Cells of the grid: the icon and 8 px of the ST between two icons, across and down, at kZoom (Indus, 03/11/2026
    // 07:57, measured on a capture of the TOS desktop in high resolution: names 72 px wide, 80 px apart).
    static constexpr int kGap = 8 * kZoom, kCellW = kW + kGap, kCellH = kH + kGap;

    // `data` and `mask`: 32 × 32, drawn at kZoom.
    void setPicture(const Bitmap* data, const Bitmap* mask) noexcept;
    // The colour look: the colour of each pixel of the mask that the picture leaves (x, y in the picture);
    // white without it, and in the ST's look.
    void setTint(std::function<Color(int, int)> tint) { tint_ = std::move(tint); }
    // Character drawn in the picture (0: none) in the AES's SMALL font (6×6), as gr_gicon draws ib_char, its cell's
    // top-left corner at (x, y) of the 32 × 32 picture, at kZoom like the picture.
    void setLetter(char c, int x, int y) noexcept;
    // raw: a name the user gave (a project's file), drawn as it is, not translated.
    void setName(std::string name, bool raw = false);
    const std::string& name() const noexcept { return name_; }
    // Selected, as the GEM desktop shows it: the picture and the name in reverse video (the shown project).
    void setSelected(bool on);
    bool selected() const noexcept { return selected_; }
    // Area the icon stays in (the desktop below the menu bar).
    void setLimits(const Rect& r) noexcept { limits_ = r; }
    // Invisible grid of cells kCellW × kCellH from `origin`, as on a GEM desktop: the icon lands at the top-left corner
    // of the nearest cell whose icon lies inside limits(), and its outline moves from cell to cell.
    void setGrid(Point origin) noexcept {
        grid_ = origin;
        gridOn_ = true;
    }
    // Top-left corner of the cell nearest to `topLeft` (inside limits()); `topLeft` itself, kept inside limits(),
    // without a grid.
    Point snapped(Point topLeft) const noexcept;
    // Top-left corner after a drag (the icon is already there).
    std::function<void(Point)> onMoved;
    // A drop place may be refused (another icon's cell): the icon stays where it was.
    std::function<bool(Point)> canLand;
    // A press released without a move.
    std::function<void()> onClick;
    // A double click (a shortcut of the Player's desktop opens its file), after the onClick of its clicks.
    std::function<void()> onDoubleClick;
    // While dragged: the pointer (a drop place under it may be shown); onDragEnd once the drag ends, dropped
    // or not.
    std::function<void(Point)> onDragOver;
    std::function<void()> onDragEnd;
    // Dropped with the pointer at `pointer`: true when the owner took the drop (on another icon: a floppy disk, the
    // trash), the icon then staying at its place.
    std::function<bool(Point)> onDrop;

    bool dragging() const noexcept { return drag_; }
    // Outline being dragged: where the icon would land.
    Rect dragRect() const noexcept;
    void paintDrag(Painter& p) const;

    void paint(Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    bool hit(Point p) const noexcept override;
    void mouseDown(const MouseEvent& e) override;
    void mouseDrag(const MouseEvent& e) override;
    void mouseUp(const MouseEvent& e) override;
    void mouseDoubleClick(const MouseEvent& e) override;
    void mouseCancel() override;

private:
    // Top-left corner where the icon lands for a pointer position: same grab offset, kept inside limits().
    Point landing(Point pointer) const noexcept;
    void repaintDrag() noexcept;

    const Bitmap* data_ = nullptr;
    const Bitmap* mask_ = nullptr;
    std::function<Color(int, int)> tint_;
    char letter_ = 0;
    Point letterAt_;
    std::string name_;
    bool rawName_ = false, selected_ = false;
    Rect limits_;
    Point grab_, at_;  // pointer in the icon at the press; landing place of the drag
    Point grid_, pressAt_;
    bool gridOn_ = false;
    bool pressed_ = false, drag_ = false, wandered_ = false;
};

}  // namespace stym::gemui
